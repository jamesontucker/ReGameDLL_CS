/*
*
*   Loner-Strike additions to the CZ bots: trick jumps (bot_ls_jumps).
*
*   A map's jump links (maps/<map>.jmp, next to its .nav: the nav pack's, found offline by jumpfind.py
*   over the map's own hulls, or in the game by gm_botnav's finder) are running, duck, long and count
*   jumps from a takeoff in one area to a landing in another that the nav has no walk between. With
*   bot_ls_jumps 1 a bot's own path search may take one (a GO_JUMP step) at a cost on top of the walk,
*   so a jump is taken only where it saves real distance; the path gets the takeoff and the landing as
*   its points, and the bot jumps it the way gm_botnav's routes do: onto the line behind the takeoff,
*   the run-up at the link's speed, the jump at the edge, the duck in the air, a little air steering,
*   and a check where it came down. A miss is a new path from wherever it landed; three misses and the
*   link is out for that bot this map, and one nobody makes is out for everyone.
*
*   By skill (gm_people's 0-3, or the profile's): the good ones (2 and 3) know every link, the weaker
*   only the ones they've seen someone take; kinds up to skill + 1 (1 running, 2 duck, 3 long, 4 count);
*   below the best a takeoff now and then a little off - never where a miss could kill; a jump over a
*   deadly fall only for the best, and dear even for them - for anyone only when it's the one way off
*   where it stands. The weaker a bot, the dearer a jump against a walk.
*
*   Not in the modes whose plugins move bots themselves (Hide and Seek, Base Builder, Jailbreak,
*   Deathrun, races, practice, surf/kreedz maps), nor for zombies in Zombie Plague and Zombie Escape
*   (gm_zchase routes them over jumps): there gm_botnav keeps the say. Hostage escorts don't jump,
*   nor anyone at another gravity than the links were flown at (800; a player's own gravity).
*
*   Each link is flown again here, over this game's hulls, a few a frame (doors, breakables, a nav
*   the file wasn't made for): only links that land from the takeoff and from 4 units either side
*   are taken; the weaker bots only those that also forgive a takeoff a little off in yaw and speed.
*
*   bot_ls_jumps 1 jumps by real keys and view through pm_shared, as a person does (a prestrafe for the
*   best, airmove's curve); 2 sets the run-up's and the flight's velocity instead (the fallback, capped at
*   what the bot's weapon lets it run, 1.104x that for a prestrafe).
*
*   bot_ls_jumps_log 1: a line each 30 s with jumps taken/made/missed, deaths after a miss and stuck
*   bot-seconds (both arms of an A/B, the feature on or off); 2: also every jump and where bots are
*   stuck; 3: also each flight, a tenth of a second at a time.
*
*/

#include "precompiled.h"
#include <vector>

cvar_t cv_bot_ls_jumps = { "bot_ls_jumps", "0", 0, 0.0f, nullptr };	// 0 off, 1 real keys, 2 set velocity (fallback)
cvar_t cv_bot_ls_jumps_log = { "bot_ls_jumps_log", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_jumps_sides = { "bot_ls_jumps_sides", "3", 0, 3.0f, nullptr };	// (tests: which teams take them, 1 T, 2 CT, 3 both)
cvar_t cv_bot_ls_jumps_test = { "bot_ls_jumps_test", "0", 0, 0.0f, nullptr };	// (tests: 1 = only long and count jumps, taken whenever they shorten the way - the prestrafe test; 2 = every kind so)

extern int g_lsNavLoads;
extern cvar_t cv_ls_plan_mode;	// (cs_bot_ls_plans.cpp: the game mode's id)
bool LsDrOn();
bool LsDraceOn();
bool LsRaceOn();
bool LsPracOn();
bool LsSjOn();
bool LsZeOn();

bool g_lsJumpSearch = false;	// (nav_area.h: the search going on is a bot's own path, jump links allowed)

namespace LsJump
{

const float JUMP_V = 268.3f;			// a jump's speed up (pm_shared: sqrt(2 * 800 * 45))
const float DEADLY = 400.0f;			// (at 800: a miss falling this far is one nobody takes casually - gm_botnav's DEADLY_DROP, ~50 hp)
const float MIN_SAVE = 200.0f;
const float MIN_SAVE_ANY = 120.0f;
const float NEAR_PLAN = 700.0f;			// a path takes a link only this near the bot (2D)		// however much the time matters, a jump saves at least this much
const float SPEED_MARGIN = 8.0f;		// a takeoff this much over the least speed the link lands at
// (a prestrafe: strafing while turning the view on the ground lifts a player past his maxspeed - pm_shared's ground acceleration
// (sv_accelerate 5) against its friction (4) settles at about 276 with a 250 weapon. The best only, with room to run it up)
const float PRESTRAFE = 1.104f;
const float PRE_RUN = 100.0f;			// a jump saves at least this much walk (from area middle to area middle), or it's no shortcut			// a miss falling less than this can't kill: only there a weaker bot's takeoff wobbles
const int MAX_LINKS = 2048;

struct Link
{
	CNavArea *a, *b;
	int kind;							// 1 running, 2 duck, 3 long, 4 count
	Vector o, l;						// takeoff origin (standing), landing origin
	float yaw, speed, run, miss;		// miss: the worst fall a miss takes (the file's, or the floor under the flight)
	bool duck;
	int ok, bad;						// made and missed this map, everyone's
	unsigned long long seen;			// who has seen it taken (a bit per player index)
	float save;							// the walk it saves (9999: no walk at all)
	float vmin;							// the least takeoff speed it lands at (from the takeoff and 4 either side)
	int perch;							// (low gravity) how much its landing sees, of a sample of the map (-1 not worked out)
	int planned[2];						// (tests) paths made over it, by T and by CT
	int streak = 0;						// misses in a row, anyone's (a make resets it)
	float streakAt = 0.0f;				// when the first of them was
	bool dead = false;					// missed 3 in a row within 5 minutes: not taken again this map
	bool checked, good, robust, found = false;	// (found: by the low-gravity finder, here)			// flown over this game's own hulls (Check): only a good one is taken; robust: it forgives a
										// takeoff a little off (the weaker bots' only)
};

static std::vector<Link> s_links;
static std::vector<std::vector<int>> s_from;	// by area id: the links out of it
static int s_for = -1;							// the nav load they're for (-1 none read)
static size_t s_checkAt = 0;					// (the next link to check)
static float s_checkGravity = 800.0f;			// (the gravity they were checked at)
static int s_findFor = -1;						// (the low-gravity finder's nav load)
static int s_checkedGood = 0, s_checkedBad = 0, s_checkedRobust = 0, s_checkedDeadly = 0, s_checkedSaves = 0;
static unsigned char s_fails[MAX_CLIENTS + 1][MAX_LINKS];

// (APPROACH: its brain walks it to the run-up; LINEUP: onto the line, by velocity; RUN: the run-up; AIR: the flight)
enum { NONE, APPROACH, LINEUP, RUN, AIR, DONE };
enum { R_NONE, R_MADE, R_MISSED, R_ABORT, R_BAD, R_GAVEUP };

struct Bot
{
	int phase = NONE, link = -1, pathIdx = -1, result = R_NONE;
	float startAt = 0.0f, airAt = 0.0f, duckAt = 0.0f, keepAt = 0.0f, traceAt = 0.0f;
	int coolLink = -1;
	float coolUntil = 0.0f;
	bool switched = false;				// the knife out for this jump (its gun back after)
	bool pre = false;					// prestrafing this run-up (the view swings round into the jump)
	float preSide = 1.0f, preYaw = 0.0f;
};
static Bot s_bot[MAX_CLIENTS + 1];
// What a bot is up to, for what the walk a jump saves is worth (rule: jump when the time matters)
enum { SIT_IDLE, SIT_QUIET, SIT_NORMAL, SIT_URGENT, SIT_CHASE, SIT_ESCAPE, SIT_COUNT };
static const char *const s_sitName[SIT_COUNT] = { "idle", "quiet", "normal", "urgent", "chase", "escape" };
// (the saving is worth this many times itself: a jump needs MIN_SAVE of worth, so idle 333+ of walk, quiet 571+, urgent 111+)
static const float s_sitValue[SIT_COUNT] = { 0.6f, 0.35f, 1.0f, 1.8f, 1.8f, 2.2f };
static int s_sitTook[SIT_COUNT], s_switched = 0, s_overSpeed = 0, s_pre = 0, s_planned = 0, s_dropped = 0;
static int s_airShots = 0, s_groundShots = 0, s_perches = 0, s_letGo = 0, s_deadLinks = 0;
// (each player: its own jumps - from where, when - and a bot's last miss, for the deaths after one)
struct Track
{
	Vector pjFrom;
	float pjAt = 0.0f, missAt = -99.0f, stuckFor = 0.0f, stuckLogAt = -99.0f, settleUntil = 0.0f;
	int lastButtons = 0;
	bool pjAir = false, missDeathNoted = true;
};
static Track s_track[MAX_CLIENTS + 1];

// The search going on (g_lsJumpSearch): whose, and whether a deadly fall is all right (stranded)
static CCSBot *s_searchBot = nullptr;
static int s_planTeam = 0;					// (tests: the last search's side, for the paths it makes)
static std::vector<LsJumpEdge> s_edges;

// The numbers (bot_ls_jumps_log)
static int s_took[5], s_made[5], s_missed[5], s_aborted = 0, s_gaveUp = 0, s_missDeaths = 0, s_seenPeople = 0;
static float s_stuck[3];
static float s_logAt = 0.0f, s_lastFrame = 0.0f;
static int s_statsFor = -1;

// The server's gravity (the links are flown at it: Scoutz & Knivez's 210 flies them 3.8 times as high)
static float Gravity() { return Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity")); }

static bool LogOn(int level) { return cv_bot_ls_jumps_log.value >= float(level); }

static bool ModeIs(const char *id)
{
	return cv_ls_plan_mode.string && !Q_stricmp(cv_ls_plan_mode.string, id);
}

// Modes whose plugins (gm_botnav, the mode's own) or whose brain code move the bots themselves
static bool ModeOk()
{
	if (cv_bot_ls_jumps.value <= 0.0f || TheNavAreaList.empty())
		return false;
	if (LsHnsOn() || ModeIs("hns_chase") || ModeIs("basebuilder") || ModeIs("jailbreak") || ModeIs("deathrun") || ModeIs("deathrace")
		|| ModeIs("kreedz") || ModeIs("race"))
		return false;
	if (LsDrOn() || LsDraceOn() || LsRaceOn() || LsPracOn() || LsSjOn())
		return false;
	const char *map = STRING(gpGlobals->mapname);
	if (!map || !Q_strnicmp(map, "surf_", 5) || !Q_strnicmp(map, "kz_", 3) || !Q_strnicmp(map, "bhop_", 5) || !Q_strnicmp(map, "deathrun_", 9)
		|| !Q_strnicmp(map, "dr_", 3) || !Q_strnicmp(map, "hns_", 4) || !Q_strnicmp(map, "bb_", 3) || !Q_strnicmp(map, "jail_", 5) || !Q_strnicmp(map, "jb_", 3))
		return false;
	return true;
}

static float Dist2D(const Vector &a, const Vector &b) { return (a - b).Make2D().Length(); }

// Inside an area's box seen from above, give or take
static float BoxGap(const CNavArea *area, const Vector &p)
{
	const Extent *e = area->GetExtent();
	float dx = Q_max(0.0f, Q_max(e->lo.x - p.x, p.x - e->hi.x));
	float dy = Q_max(0.0f, Q_max(e->lo.y - p.y, p.y - e->hi.y));
	return sqrtf(dx * dx + dy * dy);
}

// The deepest floor under a link's flight below its takeoff's feet (2000: nothing within 1000)
static float Under(const Link &k)
{
	float deep = 0.0f;
	for (int i = 1; i < 8; i++)
	{
		float f = float(i) / 8.0f;
		Vector p(k.o.x + (k.l.x - k.o.x) * f, k.o.y + (k.l.y - k.o.y) * f, k.o.z);
		TraceResult tr;
		UTIL_TraceLine(p, p - Vector(0, 0, 1036.0f), ignore_monsters, nullptr, &tr);
		deep = Q_max(deep, tr.flFraction >= 1.0f ? 2000.0f : tr.flFraction * 1036.0f - 36.0f);
	}
	return deep;
}

// A link flown over this game's own hulls, as gm_botnav's finder flies them (0.02 s steps, ducked from 0.1 s on a duck jump):
// the map's doors, breakables and walls as they are here - the offline finder takes doors and breakables out (Hide and Seek
// does), and a nav the file wasn't made for can line a link up wrong. And its run-up: clear and floored behind the takeoff,
// as long as it can be up to the file's (the speed is set on the line, the run-up's length is for the look of it)
static bool RunUp(Link &k)
{
	Vector2D d(cosf(k.yaw * float(M_PI / 180.0)), sinf(k.yaw * float(M_PI / 180.0)));
	TraceResult tr;
	UTIL_TraceHull(k.o, k.o, ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return false;
	float run = 0.0f;
	for (float r = k.run + 8.0f; r >= 16.0f; r -= 8.0f)
	{
		Vector st(k.o.x - d.x * r, k.o.y - d.y * r, k.o.z);
		UTIL_TraceHull(k.o, st, ignore_monsters, human_hull, nullptr, &tr);
		if (tr.flFraction < 1.0f || tr.fAllSolid)
			continue;
		bool floored = true;
		for (float t = 16.0f; t <= r && floored; t += 16.0f)
		{
			Vector q(k.o.x - d.x * t, k.o.y - d.y * t, k.o.z - 36.0f + 2.0f);
			TraceResult f;
			UTIL_TraceLine(q, q - Vector(0, 0, 22.0f), ignore_monsters, nullptr, &f);
			floored = f.flFraction < 1.0f;
		}
		if (floored)
		{
			run = r - 8.0f;
			break;
		}
	}
	if (run < 8.0f)
		return false;
	k.run = Q_max(16.0f, run);
	return true;
}

// The walk a link saves: the nav's shortest walk from its area's middle to the other's, less the way over the jump (9999: no walk)
static float Saves(Link &k)
{
	ShortestPathCost cost;
	float walk = NavAreaTravelDistance(k.a, k.b, cost);
	if (walk < 0.0f)
		return 9999.0f;
	return walk - ((k.o - *k.a->GetCenter()).Length() + (k.l - k.o).Length() + (*k.b->GetCenter() - k.l).Length());
}

// The flight from the takeoff, side the given units off the line, the yaw and speed off by as much
static bool Fly(const Link &k, float side, float dyaw, float dspeed, Vector *at = nullptr)
{
	float half = 0.5f * Gravity();
	float yaw = (k.yaw + dyaw) * float(M_PI / 180.0);
	Vector2D d(cosf(yaw), sinf(yaw));
	TraceResult tr;
	// (from where a body stands - the file's takeoff is a unit over it - and gravity half before the move, half after, as pm_shared)
	Vector o(k.o.x - d.y * side, k.o.y + d.x * side, k.o.z - 1.0f), v(d.x * (k.speed + dspeed), d.y * (k.speed + dspeed), JUMP_V);
	UTIL_TraceHull(o, o, ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return false;
	bool ducked = false;
	for (float t = 0.0f; t < 4.0f; t += 0.02f)
	{
		if (k.duck && !ducked && t >= 0.1f)
			ducked = true;
		v.z -= half * 0.02f;
		Vector e = o + v * 0.02f;
		UTIL_TraceHull(o, e, ignore_monsters, ducked ? head_hull : human_hull, nullptr, &tr);
		if (tr.fAllSolid)
			return false;
		o = tr.vecEndPos;
		v.z -= half * 0.02f;
		if (tr.flFraction < 1.0f)
		{
			if (tr.vecPlaneNormal.z >= 0.7f && v.z <= 0.0f)
			{
				float feet = o.z - (ducked ? 18.0f : 36.0f);
				const Extent *x = k.b->GetExtent();
				bool in = o.x > x->lo.x - 8.0f && o.x < x->hi.x + 8.0f && o.y > x->lo.y - 8.0f && o.y < x->hi.y + 8.0f && Q_fabs(feet - k.b->GetZ(&o)) < 24.0f;
				// (in the margin, outside the box itself: only with nothing solid between it and the area - scoutzdeaglez's links 118
				// and 214 "landed" 3 outside area 247's box against a wall, the area behind it; at 210 the bots came down 26-46 short)
				if (in && (o.x < x->lo.x || o.x > x->hi.x || o.y < x->lo.y || o.y > x->hi.y))
				{
					Vector inside(Q_max(x->lo.x + 1.0f, Q_min(x->hi.x - 1.0f, o.x)), Q_max(x->lo.y + 1.0f, Q_min(x->hi.y - 1.0f, o.y)), o.z + 2.0f);
					TraceResult tw;
					UTIL_TraceHull(o + Vector(0.0f, 0.0f, 2.0f), inside, ignore_monsters, ducked ? head_hull : human_hull, nullptr, &tw);
					in = !tw.fStartSolid && tw.flFraction >= 1.0f;
				}
				if (at)
					*at = o;
				// (on the far area - its box, 8 over: half a body still on its floor - and nowhere else: "within 48 of the landing"
				// also took a flight that came down short on a level floor, and the least speed came out under what the jump needs -
				// zm_deko2's count jump 35 had 184 where it needs about 280)
				return in;
			}
			float back = DotProduct(v, tr.vecPlaneNormal);
			v = v - tr.vecPlaneNormal * back;
		}
	}
	return false;
}

// What a fall of this height does at this gravity (pm's fall speed past 580 hurts, 1024 kills)
static float FallDamage(float h)
{
	if (h <= 0.0f)
		return 0.0f;
	return Q_max(0.0f, (sqrtf(2.0f * Gravity() * h) - 580.0f) * (100.0f / (1024.0f - 580.0f)));
}

// A miss over a fall that kills, or hurts badly (40+: what DEADLY's 400 does at 800), or no floor at all
static bool Deadly(const Link &k, float health)
{
	if (k.miss >= 1500.0f)
		return true;
	float dmg = FallDamage(k.miss);
	return dmg >= 40.0f || dmg >= health;
}

// maps/<map>.jmp, read through the game's file system as the .nav is (the mod's maps, then Condition Zero's fallback)
static void Load()
{
	s_links.clear();
	s_from.clear();
	s_for = g_lsNavLoads;
	Q_memset(s_fails, 0, sizeof(s_fails));
	for (Bot &b : s_bot)
		b = Bot();
	for (Track &t : s_track)
		t = Track();
	const char *map = STRING(gpGlobals->mapname);
	if (!map || !*map)
		return;
	char rel[160];
	Q_snprintf(rel, sizeof(rel), "maps/%s.jmp", map);
	int len = 0;
	unsigned int maxId = 0;
	for (CNavArea *area : TheNavAreaList)
		maxId = Q_max(maxId, area->GetID());
	s_from.resize(maxId + 1);
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	if (!data)
	{
		if (LogOn(1))
			UTIL_LogPrintf("[jumps] %s: no jump links (no maps/%s.jmp)\n", map, map);
		return;
	}
	int lines = 0, skipped = 0;
	const char *p = (const char *)data, *end = p + len;
	while (p < end && int(s_links.size()) < MAX_LINKS)
	{
		const char *nl = p;
		while (nl < end && *nl != '\n')
			nl++;
		char line[256];
		int n = Q_min(int(nl - p), int(sizeof(line)) - 1);
		Q_memcpy(line, p, n);
		line[n] = '\0';
		p = nl + 1;
		if (!line[0] || line[0] == '#' || line[0] == '\r')
			continue;
		lines++;
		unsigned int ia, ib;
		int kind, duck, wins;
		float ox, oy, oz, yaw, speed, run, miss, lx, ly, lz;
		if (sscanf(line, "%u %u %d %f %f %f %f %f %d %f %d %f %f %f %f", &ia, &ib, &kind, &ox, &oy, &oz, &yaw, &speed, &duck, &run, &wins, &miss, &lx, &ly, &lz) != 15)
		{
			skipped++;
			continue;
		}
		CNavArea *A = TheNavAreaGrid.GetNavAreaByID(ia), *B = TheNavAreaGrid.GetNavAreaByID(ib);
		Link k;
		k.a = A;
		k.b = B;
		// (a file from anywhere is read as numbers in a player's reach: a kind 1-4, a run-up's speed and length)
		k.kind = Q_max(1, Q_min(4, kind));
		k.o = Vector(ox, oy, oz);
		k.l = Vector(lx, ly, lz);
		k.yaw = yaw;
		k.speed = Q_max(100.0f, Q_min(300.0f, speed));
		k.duck = duck != 0;
		k.run = Q_max(16.0f, Q_min(200.0f, run));
		k.ok = k.bad = 0;
		k.seen = 0;
		k.checked = k.good = k.robust = false;
		k.save = 0.0f;
		k.vmin = k.speed;
		k.perch = -1;
		k.planned[0] = k.planned[1] = 0;
		// (for this nav: the takeoff in its own area at its floor, the landing by the other's - a nav the file wasn't made on
		// has other areas under those ids)
		if (!A || !B || A == B || BoxGap(A, k.o) > 24.0f || BoxGap(B, k.l) > 24.0f || Q_fabs(A->GetZ(&k.o) + 37.0f - k.o.z) > 30.0f
			|| A->IsConnected(B, NUM_DIRECTIONS))
		{
			skipped++;
			continue;
		}
		// (one link a pair: the file's first)
		bool dup = false;
		for (int j : s_from[A->GetID()])
			if (s_links[j].b == B)
				dup = true;
		if (dup)
		{
			skipped++;
			continue;
		}
		// (what's under its flight, from the takeoff: a miss over a deep drop kills, whatever the finder's tries said)
		k.miss = Q_max(miss, Under(k));
		s_from[A->GetID()].push_back(int(s_links.size()));
		s_links.push_back(k);
	}
	FREE_FILE(data);
	s_checkAt = 0;
	s_checkedGood = s_checkedBad = s_checkedRobust = s_checkedDeadly = s_checkedSaves = 0;
	s_checkGravity = Gravity();
	s_findFor = -1;
	if (LogOn(1))
	{
		int kinds[5] = {}, deadly = 0;
		for (const Link &k : s_links)
		{
			kinds[k.kind]++;
			deadly += Deadly(k, 100.0f);
		}
		UTIL_LogPrintf("[jumps] %s: %d jump links from maps/%s.jmp (%d lines, %d not for this nav; kinds %d %d %d %d; %d over a deadly fall)\n", map, int(s_links.size()), map, lines, skipped,
			kinds[1], kinds[2], kinds[3], kinds[4], deadly);
	}
}

static bool Ready()
{
	if (!ModeOk())
		return false;
	// (read a few seconds into the map: its mode's settings are in by then, and the log is open for what's read)
	if (s_for != g_lsNavLoads && gpGlobals->time > 5.0f)
		Load();
	if (s_for != g_lsNavLoads)
		return false;
	// (low gravity: the jumps found here too, file or not)
	return !s_links.empty() || Gravity() < 700.0f;
}

static int LinkBetween(const CNavArea *A, const CNavArea *B)
{
	if (!A || !B || s_for != g_lsNavLoads || A->GetID() >= s_from.size())
		return -1;
	for (int j : s_from[A->GetID()])
		if (s_links[j].b == B)
			return j;
	return -1;
}



} // namespace LsJump

using namespace LsJump;

// What it's up to (Ctx, the situations above): running for it, after someone, short of time, keeping quiet, nothing on yet
int CCSBot::LsJumpSituation()
{
	TaskType task = GetTask();
	const char *st = m_state ? m_state->GetName() : "";
	CCSBotManager *mgr = TheCSBots();
	if (IsEscapingFromBomb() || task == ESCAPE_FROM_BOMB || (LsZpOn() && LsZpSide(entindex()) == LS_ZP_HUMAN && GetTimeSinceLastSawEnemy() < 4.0f))
		return SIT_ESCAPE;
	if (task == MOVE_TO_LAST_KNOWN_ENEMY_POSITION || (!Q_strcmp(st, "Hunt") && GetTimeSinceLastSawEnemy() < 6.0f))
		return SIT_CHASE;
	bool planted = mgr && mgr->IsBombPlanted();
	if (IsHurrying() || (planted && (m_iTeam == CT || mgr->GetBombTimeLeft() < 15.0f)) || task == DEFUSE_BOMB || task == FIND_TICKING_BOMB)
		return SIT_URGENT;
	// (walking, lurking, holding or setting up, looking into a noise, the bomb in hand with the other side about: a jump's
	// landing is heard)
	if (!IsRunning() || LsLurksOtherSite() || !Q_strcmp(st, "Hide") || !Q_strcmp(st, "InvestigateNoise") || task == HOLD_POSITION || task == SNIPING
		|| task == MOVE_TO_SNIPER_SPOT || (IsCarryingBomb() && GetTimeSinceLastSawEnemy() < 20.0f))
		return SIT_QUIET;
	if (mgr && mgr->GetElapsedRoundTime() < 20.0f && GetTimeSinceLastSawEnemy() > mgr->GetElapsedRoundTime())
		return SIT_IDLE;
	return SIT_NORMAL;
}

// How fast it can run with what it holds (knife: with the knife out instead), never past sv_maxspeed: the weapon's own speed
// (a scoped AWP's, a shield's), under a mode's own speed for the bot where that's lower
float CCSBot::LsJumpReach(bool knife, bool prestrafe)
{
	float item = m_pActiveItem ? m_pActiveItem->GetMaxSpeed() : 250.0f;
	float ms = item;
	if (pev->maxspeed > 50.0f)
		ms = Q_min(ms, pev->maxspeed);
	if (knife)
	{
		if (HasShield())
			return 0.0f;
		// (a mode's speed for the bot scales the knife's as it does the gun's)
		ms = KNIFE_MAX_SPEED * (pev->maxspeed > 50.0f && item > 1.0f ? Q_min(1.0f, pev->maxspeed / item) : 1.0f);
	}
	if (prestrafe)
		ms *= PRESTRAFE;
	return Q_min(ms, CVAR_GET_FLOAT("sv_maxspeed"));
}

// It would pull the knife for a jump now: a habit some have (the better ones more, rarely the new), and only with nothing
// going on - no enemy seen or heard lately, not hit lately, not holding an angle, not reloading, planting or defusing
bool CCSBot::LsJumpSafeSwitch()
{
	int tier = LsJumpTier();
	if (LsTrait(0xb9) >= (tier >= 2 ? 0.5f : tier == 1 ? 0.25f : 0.1f))
		return false;
	if (IsAttacking() || IsActiveWeaponReloading() || IsDefusingBomb() || IsAtHidingSpot() || HasShield() || IsUsingKnife())
		return false;
	const char *st = m_state ? m_state->GetName() : "";
	if (!Q_strcmp(st, "Hide") || !Q_strcmp(st, "PlantBomb") || !Q_strcmp(st, "DefuseBomb") || !Q_strcmp(st, "Attack"))
		return false;
	if (GetTimeSinceLastSawEnemy() < 8.0f || GetTimeSinceAttacked() < 8.0f || (m_noiseTimestamp > 0.0f && gpGlobals->time - m_noiseTimestamp < 6.0f))
		return false;
	return true;
}

// Where it knows or can guess enemies are: where it last saw one (12 s), where it heard one (6 s); for a CT after the plant,
// the bomb (its planters hold round it - a retake's hop in their sight is a CT in the air in front of them)
int CCSBot::LsJumpThreats(const CNavArea **out)
{
	int n = 0;
	if (m_iTeam == CT && TheCSBots() && TheCSBots()->IsBombPlanted())
	{
		const Vector *bomb = GetGameState()->GetBombPosition();
		if (bomb)
			out[n++] = TheNavAreaGrid.GetNearestNavArea(bomb);
	}
	if (GetTimeSinceLastSawEnemy() < 12.0f)
		out[n++] = TheNavAreaGrid.GetNearestNavArea(&m_lastEnemyPosition);
	if (m_noiseTimestamp > 0.0f && gpGlobals->time - m_noiseTimestamp < 6.0f && GetNoisePosition())
		out[n++] = TheNavAreaGrid.GetNearestNavArea(GetNoisePosition());
	return n;
}

// The bot's skill as gm_people's four (0 newbie .. 3 pro); without it, its profile's
int CCSBot::LsJumpTier() const
{
	if (m_lsSkillTrait >= 0)
		return Q_min(3, m_lsSkillTrait);
	float s = GetProfile()->GetSkill();
	return s < 0.35f ? 0 : s < 0.6f ? 1 : s < 0.85f ? 2 : 3;
}

// This bot takes jump links (the mode, its side, what it's doing)
bool CCSBot::LsJumpsOn()
{
	if (!Ready())
		return false;
	if (!(int(cv_bot_ls_jumps_sides.value) & (m_iTeam == TERRORIST ? 1 : m_iTeam == CT ? 2 : 0)))
		return false;
	// (zombie modes: the humans; zombies are gm_zchase's)
	if (LsZpOn() && LsZpSide(entindex()) != LS_ZP_HUMAN)
		return false;
	// (hostages don't follow a jump)
	if (GetHostageEscortCount() > 0)
		return false;
	// (nor a body on its own gravity - a Warcraft 3 race's, a superhero's)
	if (pev->gravity != 0.0f && Q_fabs(pev->gravity - 1.0f) > 0.01f)
		return false;
	return true;
}

// Whether bot idx may take link j now (a search's question): -1 not, else its extra cost over the walk

// A search's (or a takeoff's) view of the bot: what saved time is worth to it now, what its legs can do with what it holds,
// whether it would pull the knife for a jump, where it knows enemies are
struct Ctx
{
	int sit = SIT_NORMAL, tier = 0, threatN = 0;
	float value = 1.0f, taste = 1.0f, reach = 250.0f, knifeReach = 0.0f, reachPre = 250.0f, knifeReachPre = 0.0f;
	bool canSwitch = false, deadlyOk = false;
	const CNavArea *threat[3] = {};
};

static Ctx MakeCtx(CCSBot *bot, bool deadlyOk)
{
	Ctx c;
	c.sit = bot->LsJumpSituation();
	// (a rusher's time is worth more to it, a careful one's less; the same bot the same way all match)
	c.value = s_sitValue[c.sit] * (0.75f + 0.5f * bot->LsAggro());
	// (low gravity: hopping about is how the mode is played - no keeping quiet on the ground for it)
	if (Gravity() < 700.0f)
		c.value = Q_max(c.value, 1.0f);
	c.tier = bot->LsJumpTier();
	c.taste = 0.6f + 0.8f * bot->LsTrait(0xb7);
	c.reach = bot->LsJumpReach(false, false);
	c.knifeReach = bot->LsJumpReach(true, false);
	// (real keys - bot_ls_jumps 2 - have no prestrafe yet)
	bool pre = c.tier >= 3;
	c.reachPre = pre ? bot->LsJumpReach(false, true) : c.reach;
	c.knifeReachPre = pre ? bot->LsJumpReach(true, true) : c.knifeReach;
	c.canSwitch = c.knifeReach > c.reach + 1.0f && bot->LsJumpSafeSwitch();
	c.deadlyOk = deadlyOk;
	// (not into a watched spot - except running for its life)
	if (c.sit != SIT_ESCAPE)
		c.threatN = bot->LsJumpThreats(c.threat);
	return c;
}

static Ctx s_searchCtx;

// A run-up this bot prestrafes: the best, with room for it
static bool PreOk(const Link &k, int tier)
{
	return tier >= 3 && k.run >= PRE_RUN;
}

// The landing a known enemy could see (the map's sightlines, else a line from where he was)
static bool Exposed(const Link &k, const Ctx &c)
{
	for (int i = 0; i < c.threatN; i++)
	{
		const CNavArea *e = c.threat[i];
		if (!e)
			continue;
		if (LsSightReady())
		{
			if (LsSees(e, k.b) || LsSees(k.b, e))
				return true;
			continue;
		}
		TraceResult tr;
		UTIL_TraceLine(*e->GetCenter() + Vector(0, 0, 60.0f), k.l, ignore_monsters, nullptr, &tr);
		if (tr.flFraction >= 1.0f)
			return true;
	}
	return false;
}

static int Perch(Link &k);

static float Usable(CCSBot *bot, int idx, int j, const Ctx &c)
{
	const Link &k = s_links[j];
	int tier = c.tier;
	bool deadlyOk = c.deadlyOk;
	float taste = c.taste;
	// (let go of a moment ago - a fight, a new way: not again for a while)
	if (s_bot[idx].coolLink == j && gpGlobals->time < s_bot[idx].coolUntil)
		return -1.0f;
	if (!k.good || k.dead || k.kind > tier + 1)
		return -1.0f;
	// (tests, bot_ls_jumps_test 1: only the long and count jumps, at no cost while the legs can make them - so the best take them
	// all the time and the prestrafe gets seen)
	if (cv_bot_ls_jumps_test.value > 0.0f)
	{
		bool pre = PreOk(k, tier);
		if ((k.kind < 3 && cv_bot_ls_jumps_test.value < 1.5f) || s_fails[idx][j] >= 3 || k.vmin + SPEED_MARGIN > (pre ? c.reachPre : c.reach) || Deadly(k, bot->pev->health))
			return -1.0f;
		return 0.0f;
	}
	// (only a real shortcut, worth the time it saves now: hopping a lip the walk goes round just as quickly is no reason to jump
	// - most offline links on de_dust2 saved under a body's width, and taking them anyway shifted the rounds the CTs' way; a
	// rotation, a retake, a chase or a run for it takes a smaller one, a bot holding, lurking or walking quietly only a big one)
	float worth = k.save >= 9000.0f ? 9999.0f : k.save * c.value;
	if (k.save < MIN_SAVE_ANY || worth < MIN_SAVE)
		return -1.0f;
	// (the weaker know only the ones they've seen someone take, and only the ones that forgive a takeoff a little off)
	if (tier < 2 && (!(k.seen & (1ull << idx)) || !k.robust))
		return -1.0f;
	if (s_fails[idx][j] >= 3)
		return -1.0f;					// (missed it three times: not for it)
	if (k.bad >= 6 && k.bad > 2 * k.ok)
		return -1.0f;					// (nobody makes it)
	float extra = (60.0f + 25.0f * k.kind + 30.0f * float(3 - tier) * k.kind) * taste / c.value;
	// (its legs: the takeoff a player makes with what it holds - an AWP's 210, a scoped one's less, a shield's - never more.
	// Too slow for it: the knife out for the run-up if it would (a habit), it's safe and the jump is worth the swap)
	float need = k.vmin + SPEED_MARGIN;
	bool pre = PreOk(k, tier);
	if (need > (pre ? c.reachPre : c.reach))
	{
		if (!c.canSwitch || need > (pre ? c.knifeReachPre : c.knifeReach) || worth < 300.0f)
			return -1.0f;
		extra += 150.0f;
	}
	// (not into a watched spot: in the air nobody shoots straight - a landing a known enemy sees, or where the bot's side keeps
	// dying)
	if (c.sit != SIT_ESCAPE)
	{
		if (Exposed(k, c))
			extra += 500.0f;
		extra += 300.0f * Q_min(1.0f, Q_max(0.0f, k.b->GetDanger(bot->m_iTeam - 1)));
	}
	// (low gravity: up onto a perch that sees a lot - a scout duel's spot - is worth going a little out of the way for)
	if (Gravity() < 700.0f && k.l.z - k.o.z > 48.0f)
		extra = Q_max(0.0f, extra - 4.0f * float(Perch(s_links[j])));
	// (a team doesn't queue over one hop: a teammate on it now and the walk round looks better - de_inferno's Ts queued
	// over one hop by the pit, one at a time into A, and won 49% of rounds against 71% without it; 70% with that link out)
	for (int i = 1; i <= MAX_CLIENTS; i++)
	{
		if (i == idx || s_bot[i].link != j || s_bot[i].phase < APPROACH || s_bot[i].phase > AIR)
			continue;
		CBasePlayer *mate = UTIL_PlayerByIndex(i);
		if (mate && mate->m_iTeam == bot->m_iTeam)
			extra += 250.0f;
	}

	if (Deadly(k, bot->pev->health))
	{
		// (over a fall that kills: the best only, and dear even for them - for anyone, only the one way off where it stands)
		if (!deadlyOk && (tier < 3 || (k.bad > 0 && k.ok < 3 * k.bad)))
			return -1.0f;
		extra += deadlyOk ? 200.0f : 400.0f;
	}
	return extra;
}

// A search is the bot's own path: its jump links in (nav_area.h asks LsJumpEdges)
bool LsJumpSearchBegin(CCSBot *bot, bool deadly)
{
	g_lsJumpSearch = false;
	s_searchBot = nullptr;
	if (!bot || !bot->LsJumpsOn())
		return false;
	s_searchBot = bot;
	s_planTeam = bot->m_iTeam == CT ? 1 : 0;
	// (some like a jump more than others: up to 40% either way - its taste; and what the time is worth now, its legs, its foes)
	s_searchCtx = MakeCtx(bot, deadly);
	g_lsJumpSearch = true;
	return true;
}

void LsJumpSearchEnd()
{
	g_lsJumpSearch = false;
	s_searchBot = nullptr;
}

int LsJumpEdges(const CNavArea *from, const LsJumpEdge **out)
{
	*out = nullptr;
	if (!g_lsJumpSearch || !s_searchBot || !from || s_for != g_lsNavLoads || from->GetID() >= s_from.size())
		return 0;
	const std::vector<int> &list = s_from[from->GetID()];
	if (list.empty())
		return 0;
	s_edges.clear();
	int idx = s_searchBot->entindex();
	for (int j : list)
	{
		// (a hop is decided on near it, as a player does when he gets there: a path that runs over one far off is walked toward it
		// and dropped long before - a new goal, a new path - and only bends the way it goes)
		if ((s_links[j].o - s_searchBot->pev->origin).Make2D().IsLengthGreaterThan(NEAR_PLAN))
			continue;
		float extra = Usable(s_searchBot, idx, j, s_searchCtx);
		if (extra >= 0.0f)
			s_edges.push_back(LsJumpEdge{ s_links[j].b, extra });
	}
	*out = s_edges.empty() ? nullptr : s_edges.data();
	return int(s_edges.size());
}

// A path search that found no way and got nowhere from where the bot stands: stranded (a ledge only a jump gets off)
bool LsJumpStranded(CCSBot *bot, const CNavArea *start, const CNavArea *closest)
{
	return bot && start && (!closest || closest == start || (*closest->GetCenter() - bot->pev->origin).Make2D().IsLengthLessThan(200.0f));
}

// The path's points for a jump step from A to B: the takeoff (on A's floor) and the landing (on B's)
bool LsJumpPoints(const CNavArea *A, const CNavArea *B, Vector *takeoff, Vector *land)
{
	int j = LinkBetween(A, B);
	if (j < 0)
		return false;
	Link &k = s_links[j];
	s_planned++;
	k.planned[s_planTeam]++;
	*takeoff = Vector(k.o.x, k.o.y, A->GetZ(&k.o));
	*land = Vector(k.l.x, k.l.y, B->GetZ(&k.l));
	return true;
}

// Who sees it taken: everyone alive in sight within 1500 knows it from then on
static void Seen(int idx, int j)
{
	CBasePlayer *who = UTIL_PlayerByIndex(idx);
	if (!who)
		return;
	Vector me = who->pev->origin;
	s_links[j].seen |= 1ull << idx;
	for (int i = 1; i <= gpGlobals->maxClients && i <= MAX_CLIENTS; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (i == idx || !p || !p->IsAlive() || (p->pev->origin - me).IsLengthGreaterThan(1500.0f))
			continue;
		TraceResult tr;
		UTIL_TraceLine(p->pev->origin + p->pev->view_ofs, me, ignore_monsters, p->edict(), &tr);
		if (tr.flFraction >= 1.0f)
			s_links[j].seen |= 1ull << i;
	}
}

static void Finish(CBasePlayer *bot, int result)
{
	int idx = bot->entindex();
	Bot &s = s_bot[idx];
	if (s.link < 0 || s.link >= int(s_links.size()))
	{
		s = Bot();
		return;
	}
	Link &k = s_links[s.link];
	if (result == R_MADE || result == R_MISSED)
	{
		if (result == R_MADE)
		{
			k.streak = 0;
			k.ok++;
			s_made[k.kind]++;
			s_track[idx].settleUntil = gpGlobals->time + 0.3f;
		}
		else
		{
			k.bad++;
			s_missed[k.kind]++;
			// (3 misses in a row - anyone's - within 5 minutes: as a player stops trying a jump he keeps missing, not this map)
			if (k.streak == 0 || gpGlobals->time - k.streakAt > 300.0f)
			{
				k.streak = 0;
				k.streakAt = gpGlobals->time;
			}
			if (++k.streak >= 3 && !k.dead)
			{
				k.dead = true;
				s_deadLinks++;
				if (LogOn(1))
					UTIL_LogPrintf("[jumps] link %d (areas %d to %d) missed %d times in a row: not taken again this map\n", s.link, k.a->GetID(), k.b->GetID(), k.streak);
			}
			if (s_fails[idx][s.link] < 255)
				s_fails[idx][s.link]++;
			s_track[idx].missAt = gpGlobals->time;
			s_track[idx].missDeathNoted = false;
		}
		if (LogOn(2))
			UTIL_LogPrintf("[jumps] %s %s link %d kind %d (%d of %d made) at %.0f %.0f %.0f, %s %.2f s, %.0f from the landing %.0f %.0f %.0f (areas %d to %d)\n", STRING(bot->pev->netname),
				result == R_MADE ? "made" : "missed", s.link, k.kind, k.ok, k.ok + k.bad, bot->pev->origin.x, bot->pev->origin.y, bot->pev->origin.z,
				s.airAt > 0.0f ? "flew" : "no jump after", gpGlobals->time - (s.airAt > 0.0f ? s.airAt : s.startAt), Dist2D(bot->pev->origin, k.l), k.l.x, k.l.y, k.l.z,
				k.a->GetID(), k.b->GetID());
	}
	else if (result == R_BAD)
		s_fails[idx][s.link] = 3;		// (not on its level: the same path would bring it back here - not for this bot this map)
	else if (result == R_GAVEUP)
	{
		// (a long while at it and no jump - held up, lined up wrong: counted against it, so it isn't tried all round)
		s_gaveUp++;
		if (s_fails[idx][s.link] < 255)
			s_fails[idx][s.link]++;
		if (LogOn(2))
			UTIL_LogPrintf("[jumps] %s gave up on link %d kind %d at %.0f %.0f %.0f (areas %d to %d)\n", STRING(bot->pev->netname), s.link, k.kind,
				bot->pev->origin.x, bot->pev->origin.y, bot->pev->origin.z, k.a->GetID(), k.b->GetID());
	}
	if (result == R_ABORT || result == R_BAD || result == R_GAVEUP)
	{
		s_aborted++;
		s.coolLink = s.link;
		s.coolUntil = gpGlobals->time + 10.0f;
	}
	if (s.switched && bot->IsBot() && bot->IsAlive())
		static_cast<CCSBot *>(bot)->EquipBestWeapon();
	s.switched = false;
	s.phase = DONE;
	s.result = result;
}

// Another player in the first stretch of a jump's flight from o (that way)
static bool BodyAhead(CBasePlayer *bot, const Vector &o, const Vector2D &d)
{
	TraceResult tr;
	Vector a = o + Vector(0, 0, 4.0f), e(o.x + d.x * 72.0f, o.y + d.y * 72.0f, o.z + 24.0f);
	UTIL_TraceHull(a, e, dont_ignore_monsters, human_hull, bot->edict(), &tr);
	CBaseEntity *hit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
	return hit && hit->IsPlayer() && hit->IsAlive() && hit != bot;
}

// Floor ahead of the way it's going (false: an edge right there)
static bool FloorAhead(CBasePlayer *bot, const Vector &o, const Vector &vel)
{
	Vector2D v = vel.Make2D();
	float sp = v.Length();
	if (sp < 1.0f)
		return true;
	v = v * (1.0f / sp);
	float feet = o.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : 36.0f);
	Vector p(o.x + v.x * 24.0f, o.y + v.y * 24.0f, feet + 18.0f);
	TraceResult tr;
	UTIL_TraceLine(p, p - Vector(0, 0, 18.0f + 64.0f), ignore_monsters, bot->edict(), &tr);
	return tr.flFraction < 1.0f;
}

bool LsJumpFast(CBasePlayer *bot)
{
	int idx = bot->entindex();
	return idx >= 1 && idx <= MAX_CLIENTS && s_bot[idx].phase >= LINEUP && s_bot[idx].phase <= AIR;
}

// (bot_ls_jumps 1, real keys: every move by keys and view through pm_shared, as a person's - the speed is what the engine
// gives the bot with what it holds, past it only by a prestrafe the best make: airmove's ground curve (cs_bot_ls_airmove.cpp
// GroundKeys) - out to one side 24 degrees, then forward and a strafe key together, leaning 30 into the turn, swung round 36
// degrees - before a long or a count jump that needs more than running speed. True: this command is done)
static float YawTo(const Vector &from, float x, float y) { return atan2f(y - from.y, x - from.x) * float(180.0 / M_PI); }

// Low gravity: a flight lasts seconds, and a takeoff a little faster than the link's (a bot runs at full speed, the link may
// want 120) lands hundreds of units long - 15 of 15 logged Scoutz misses were long or wide. A player steers in the air: the
// back key brakes (pm_shared's air accelerate takes the key's full speed against the way it's going) and a strafe key moves it
// sideways up to 30. So, facing the landing: where this flight comes down at the landing's height, and - only when that's off
// the far area - the keys that take away part of the difference to it this frame (a share of it, so it settles instead of
// swinging), nothing inside 6 units.
static void AirSteer(CBasePlayer *bot, const Link &k, float dt, float *forward, float *strafe, unsigned short *buttons)
{
	const Vector &o = bot->pev->origin, &vel = bot->pev->velocity;
	float g = Gravity();
	float feet = o.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : 36.0f), want = k.l.z - 36.0f;
	// (feet + vz t - g t^2 / 2 = want, coming down)
	float a = 0.5f * g, b = -vel.z, c = want - feet, disc = b * b - 4.0f * a * c;
	if (disc <= 0.0f)
		return;
	float t = (-b + sqrtf(disc)) / (2.0f * a);
	if (t < 0.1f)
		return;
	// (only coming down: on the way up a ceiling can still end the climb, and the free flight's landing is then far off -
	// scoutzdeaglez's link 118 under a low ceiling was braked to a crawl for a landing 2.5 s out, hit the ceiling at 0.22 s and
	// came down 26-46 short every time)
	if (vel.z > 0.0f)
		return;
	// (where it comes down, and the nearest spot of the far area with a body's room to it - 16 in from its edges: no keys while it
	// comes down in there anyway; aiming at the landing spot itself braked flights that would have made it, and a ceiling hit then
	// left them short)
	float px = o.x + vel.x * t, py = o.y + vel.y * t;
	const Extent *x = k.b->GetExtent();
	float mx = Q_min(16.0f, 0.5f * (x->hi.x - x->lo.x)), my = Q_min(16.0f, 0.5f * (x->hi.y - x->lo.y));
	float tx = Q_max(x->lo.x + mx, Q_min(x->hi.x - mx, px)), ty = Q_max(x->lo.y + my, Q_min(x->hi.y - my, py));
	float ex = tx - px, ey = ty - py;
	float err = sqrtf(ex * ex + ey * ey);
	if (err < 6.0f)
		return;
	// (and only with nothing in the way of where it comes down: a wall or a lip there takes the flight first)
	{
		TraceResult tw;
		UTIL_TraceHull(o, Vector(px, py, Q_max(want + 37.0f, o.z - 1000.0f)), ignore_monsters, (bot->pev->flags & FL_DUCKING) ? head_hull : human_hull, nullptr, &tw);
		if (tw.fStartSolid || tw.flFraction < 1.0f)
			return;
	}
	// (the change of speed that lands it there, a third of it now; the key's speed that gives that this frame)
	float accel = Q_max(1.0f, CVAR_GET_FLOAT("sv_airaccelerate"));
	float top = Q_max(1.0f, bot->pev->maxspeed);
	float dv = Q_min(err / t, 300.0f) / 3.0f;
	float ws = Q_min(top, dv / (accel * dt));
	if (ws < 1.0f)
		return;
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float fx = cosf(yaw), fy = sinf(yaw);
	float wf = (ex * fx + ey * fy) / err, wr = (ex * fy - ey * fx) / err;		// (HL's right is (sin, -cos))
	*forward = wf * ws;
	*strafe = wr * ws;
	if (wf > 0.3f)
		*buttons |= IN_FORWARD;
	else if (wf < -0.3f)
		*buttons |= IN_BACK;
	if (wr > 0.3f)
		*buttons |= IN_MOVERIGHT;
	else if (wr < -0.3f)
		*buttons |= IN_MOVELEFT;
}

static float NormYaw(float a)
{
	while (a > 180.0f) a -= 360.0f;
	while (a < -180.0f) a += 360.0f;
	return a;
}

// (the view turned toward a yaw at no more than a hand's rate)
static float TurnYaw(float from, float to, float rate, float dt)
{
	float d = NormYaw(to - from), most = rate * dt;
	return NormYaw(from + Q_max(-most, Q_min(most, d)));
}

static bool KeysDrive(CBasePlayer *bot, Bot &s, const Link &k, float now, float dt, float *forward, float *strafe, unsigned short *buttons)
{
	Vector o = bot->pev->origin, vel = bot->pev->velocity;
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	float top = Q_max(1.0f, bot->pev->maxspeed);
	*strafe = 0.0f;
	*buttons &= ~(IN_JUMP | IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_DUCK | IN_ATTACK2);
	if (s.phase == AIR)
	{
		// (no keys in the air but the duck, the view on the landing; the flight is the takeoff's)
		*forward = 0.0f;
		*buttons &= ~IN_ATTACK;
		if (s.duckAt > 0.0f && now >= s.duckAt)
			*buttons |= IN_DUCK;
		bot->pev->v_angle.y = YawTo(o, k.l.x, k.l.y);
		if (Gravity() < 700.0f)
			AirSteer(bot, k, dt, forward, strafe, buttons);
		return false;		// (the landing's check is the common code's)
	}
	if (!ground)
	{
		*forward = 0.0f;
		return true;
	}
	Vector2D d(cosf(k.yaw * float(M_PI / 180.0)), sinf(k.yaw * float(M_PI / 180.0)));
	float rx = o.x - k.o.x, ry = o.y - k.o.y;
	float along = rx * d.x + ry * d.y, lat = -rx * d.y + ry * d.x;
	float run = k.run;
	int mtier = bot->IsBot() ? static_cast<CCSBot *>(bot)->LsJumpTier() : 3;
	bool pre = mtier >= 3 && k.run >= PRE_RUN && k.vmin + SPEED_MARGIN > top;
	if ((Q_fabs(lat) <= 8.0f || (s.phase == RUN && Q_fabs(lat) <= (pre ? 32.0f : 12.0f))) && along >= -run - 24.0f && along <= 8.0f)
	{
		if (s.phase != RUN)
		{
			s.preYaw = bot->pev->v_angle.y;
			s.preSide = bot->IsBot() && static_cast<CCSBot *>(bot)->LsTrait(0xba) < 0.5f ? -1.0f : 1.0f;
		}
		s.phase = RUN;
		float speed0 = vel.Make2D().Length();
		float toMark = -along;
		float heading = speed0 > 20.0f ? atan2f(vel.y, vel.x) * float(180.0 / M_PI) : k.yaw;
		*forward = top;
		*buttons |= IN_FORWARD;
		s.pre = false;
		if (pre && toMark < 165.0f && speed0 > 200.0f)
		{
			// (the prestrafe: airmove's curve)
			s.pre = true;
			float side = s.preSide, off = side * NormYaw(heading - k.yaw);
			if (toMark > 110.0f)
				s.preYaw = TurnYaw(s.preYaw, k.yaw - side * 24.0f, 400.0f, dt);
			else if (off < 36.0f)
			{
				*strafe = -side * top;
				*buttons |= side > 0.0f ? IN_MOVELEFT : IN_MOVERIGHT;
				s.preYaw = TurnYaw(s.preYaw, heading + side * (30.0f - 45.0f), 420.0f, dt);
			}
			else
				s.preYaw = TurnYaw(s.preYaw, heading, 300.0f, dt);
			bot->pev->v_angle.y = s.preYaw;
		}
		else
		{
			// (the run-up: forward, the view on a point ahead on the line - it steers itself onto it)
			float ahead = Q_max(along + 48.0f, 16.0f);
			bot->pev->v_angle.y = YawTo(o, k.o.x + d.x * ahead, k.o.y + d.y * ahead);
			s.preYaw = bot->pev->v_angle.y;
		}
		if (along >= -6.0f)
		{
			float speed = vel.Make2D().Length();
			// (not fast enough for it - a slow gun, a short run - or still winded from the last jump: no jump, another way)
			// (low gravity: seconds in the air turn a few degrees off the line into a landing beside the spot - logged Scoutz misses
			// flew 80 wide after a run-up still closing onto the line at 10-14 degrees. Where this heading comes down, sideways, with
			// what a strafe key can still take back in the air (30 a second): too far off, no jump yet)
			bool wide = false;
			if (Gravity() < 700.0f && speed > 50.0f)
			{
				float dist = (k.l - k.o).Make2D().Length();
				float side = lat + dist * sinf(NormYaw(heading - k.yaw) * float(M_PI / 180.0));
				wide = Q_fabs(side) > 16.0f + 15.0f * dist / speed;
			}
			if (speed < k.vmin + SPEED_MARGIN || bot->pev->fuser2 > 100.0f || BodyAhead(bot, o, d) || wide)
			{
				if (wide && LogOn(2))
					UTIL_LogPrintf("[jumps] %s not on the line for link %d at low gravity (heading %.1f off) - no jump\n", STRING(bot->pev->netname), s.link,
						NormYaw(heading - k.yaw));
				Finish(bot, R_ABORT);
				return true;
			}
			int tier = bot->IsBot() ? static_cast<CCSBot *>(bot)->LsJumpTier() : 3;
			*buttons |= IN_JUMP;
			s.phase = AIR;
			s.airAt = now;
			s.duckAt = k.duck ? now + 0.1f : 0.0f;
			s_took[k.kind]++;
			int sit = bot->IsBot() ? static_cast<CCSBot *>(bot)->LsJumpSituation() : SIT_NORMAL;
			s_sitTook[sit]++;
			s_switched += s.switched;
			s_perches += k.l.z - k.o.z > 48.0f;
			if (speed > top * (s.pre ? PRESTRAFE : 1.0f) + 0.5f)
				s_overSpeed++;
			s_pre += s.pre;
			Seen(bot->entindex(), s.link);
			if (LogOn(2))
				UTIL_LogPrintf("[jumps] %s JUMP link %d kind %d tier %d team %d from %.0f %.0f %.0f at %.0f max %.0f reach %.0f least %.0f %s%s x%.3f keys\n", STRING(bot->pev->netname),
					s.link, k.kind, tier, int(static_cast<CBasePlayer *>(bot)->m_iTeam), o.x, o.y, o.z, speed, bot->pev->maxspeed, top, k.vmin, s_sitName[sit],
					s.switched ? " knife" : "", speed / top);
			if (LogOn(2) && s.pre)
				UTIL_LogPrintf("[jumps] %s prestrafed link %d to %.0f (x%.3f), heading %.0f off the line\n", STRING(bot->pev->netname), s.link, speed, speed / top,
					NormYaw(heading - k.yaw));
		}
		return true;
	}
	// (to the run-up's start, walking it there by keys; not off an edge on the way)
	s.phase = LINEUP;
	float tx = k.o.x - d.x * (run + 8.0f), ty = k.o.y - d.y * (run + 8.0f);
	float l = sqrtf((tx - o.x) * (tx - o.x) + (ty - o.y) * (ty - o.y));
	if (l < 12.0f)
	{
		bot->pev->v_angle.y = k.yaw;
		*forward = top;
		*buttons |= IN_FORWARD;
		return true;
	}
	bot->pev->v_angle.y = YawTo(o, tx, ty);
	Vector2D w(tx - o.x, ty - o.y);
	w = w * (1.0f / l);
	if (!FloorAhead(bot, o, Vector(w.x * 100.0f, w.y * 100.0f, 0.0f)))
	{
		*forward = 0.0f;
		return true;
	}
	*forward = l < 60.0f ? top * 0.5f : top;
	*buttons |= IN_FORWARD;
	return true;
}

// Each command (CBot::ExecuteCommand): on a jump link, the link's own move - gm_botnav's: the velocity set along the line,
// the jump at the takeoff, no keys in the air but the duck
static void DriveInner(CBasePlayer *bot, float msec, float *forward, float *strafe, unsigned short *buttons);

// (low gravity's scouts: a shot only on its feet and settled - the scout's spread is 0.2 in the air against none standing still -
// unless the enemy's right there; counted for the tests, in the air and on the ground)
static bool EnemyClose(CBasePlayer *bot, float range)
{
	if (!bot->IsBot())
		return false;
	CCSBot *me = static_cast<CCSBot *>(bot);
	CBasePlayer *e = me->GetEnemy();
	return e && e->IsAlive() && me->IsEnemyVisible() && (e->pev->origin - bot->pev->origin).IsLengthLessThan(range);
}

void LsJumpDrive(CBasePlayer *bot, float msec, float *forward, float *strafe, unsigned short *buttons)
{
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	DriveInner(bot, msec, forward, strafe, buttons);
	bool scout = bot->m_pActiveItem && bot->m_pActiveItem->m_iId == WEAPON_SCOUT;
	Track &t = s_track[idx];
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	if (scout && (*buttons & IN_ATTACK) && Gravity() < 700.0f && s_for == g_lsNavLoads && !EnemyClose(bot, 150.0f))
	{
		// (just down from one of its jumps: a moment to settle first)
		if (gpGlobals->time < t.settleUntil)
			*buttons &= ~IN_ATTACK;
	}
	if (scout && (*buttons & IN_ATTACK) && !(t.lastButtons & IN_ATTACK))
		(ground ? s_groundShots : s_airShots)++;
	t.lastButtons = *buttons;
}

static void DriveInner(CBasePlayer *bot, float msec, float *forward, float *strafe, unsigned short *buttons)
{
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	Bot &s = s_bot[idx];
	if (s.phase < APPROACH || s.phase > AIR)
		return;
	if (s.link < 0 || s.link >= int(s_links.size()) || s_for != g_lsNavLoads)
	{
		s = Bot();
		return;
	}
	const Link &k = s_links[s.link];
	float now = gpGlobals->time, dt = Q_max(0.001f, msec * 0.001f);
	bool frozen = (bot->pev->flags & FL_FROZEN) || (CSGameRules() && CSGameRules()->IsFreezePeriod());
	if (!bot->IsAlive() || frozen || bot->pev->waterlevel >= 2 || bot->pev->movetype == MOVETYPE_FLY)
	{
		// (shot dead in the air is no miss)
		Finish(bot, s.phase == AIR && bot->IsAlive() ? R_MISSED : R_ABORT);
		return;
	}
	// (the brain's jumps off for this bot now - a human turned zombie in the run-up or the air, gm_zchase/gm_botnav route it from
	// here; or the cvar or the mode switched them off): let go at once - none of its keys from this frame, no miss counted, the
	// moves the other side's
	if (cv_bot_ls_jumps.value <= 0.0f || (bot->IsBot() && !static_cast<CCSBot *>(bot)->LsJumpsOn()))
	{
		if (LogOn(2))
			UTIL_LogPrintf("[jumps] %s let go of link %d (%s): jumps are off for it now\n", STRING(bot->pev->netname), s.link,
				s.phase == AIR ? "in the air" : "before the takeoff");
		s_letGo++;
		Finish(bot, R_ABORT);
		return;
	}
	Vector o = bot->pev->origin, vel = bot->pev->velocity;
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	// (1: real keys, as a person's - the default; 2: the run-up and flight set on the velocity, the fallback)
	bool keys = cv_bot_ls_jumps.value < 1.5f;
	if (keys && s.phase == AIR)
		KeysDrive(bot, s, k, now, dt, forward, strafe, buttons);
	if (s.phase == AIR)
	{
		if (!keys)
			*forward = *strafe = 0.0f;
		// (no shot in the air - nobody hits that way - but at one right there)
		// (keys: the movement keys are KeysDrive's - at low gravity it steers in the air)
		*buttons &= ~(IN_JUMP | (keys ? 0 : IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT) | IN_DUCK | IN_ATTACK2 | (EnemyClose(bot, 150.0f) ? 0 : IN_ATTACK));
		if (s.duckAt > 0.0f && now >= s.duckAt)
			*buttons |= IN_DUCK;
		// (tests, bot_ls_jumps_log 3: the flight, a tenth of a second at a time)
		if (LogOn(3) && now - s.traceAt >= 0.1f)
		{
			s.traceAt = now;
			UTIL_LogPrintf("[jumps] %s flight %.2f at %.0f %.0f %.0f vel %.0f %.0f %.0f ground %d duck %d btn %d\n", STRING(bot->pev->netname), now - s.airAt, o.x, o.y, o.z,
				vel.x, vel.y, vel.z, int(ground), int((bot->pev->flags & FL_DUCKING) != 0), int(*buttons));
		}
		if (ground && now - s.airAt > 0.15f)
		{
			// (landed: on the far area - or level with it, inside its box, 16 over)
			float feet = o.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : 36.0f);
			const Extent *e = k.b->GetExtent();
			// (not "within 80 of the landing on its level": short on a level floor isn't made - gm_botnav counts the same way)
			bool ok = TheNavAreaGrid.GetNavArea(&o) == k.b
				|| (o.x > e->lo.x - 16.0f && o.x < e->hi.x + 16.0f && o.y > e->lo.y - 16.0f && o.y < e->hi.y + 16.0f && Q_fabs(feet - k.b->GetZ(&o)) < 30.0f);
			Finish(bot, ok ? R_MADE : R_MISSED);
			return;
		}
		// (a flight lasts longer the lower the gravity: 2.5 s at 800, 9.5 at Scoutz & Knivez's 210 - there a level hop is in the
		// air 2.55 s, and 9 of 28 "misses" were bots still flying at 2.5 s, some a few units off the landing)
		if (now - s.airAt > 2.5f * Q_max(1.0f, 800.0f / Gravity()))
		{
			Finish(bot, R_MISSED);
			return;
		}
		// (steered a little toward the landing, as a player strafes his jump in - a few degrees a second at the best skill,
		// less below: the takeoff's misses are a jump's misses, the steer only saves a near one)
		float hs = vel.Make2D().Length();
		Vector2D to = (k.l - o).Make2D();
		if (!keys && hs > 50.0f && to.LengthSquared() > 64.0f)
		{
			int tier = bot->IsBot() ? static_cast<CCSBot *>(bot)->LsJumpTier() : 3;
			float want = atan2f(to.y, to.x) * float(180.0 / M_PI), have = atan2f(vel.y, vel.x) * float(180.0 / M_PI), d = want - have;
			while (d > 180.0f) d -= 360.0f;
			while (d < -180.0f) d += 360.0f;
			float most = 8.0f * float(1 + tier) * dt;
			float turn = Q_max(-most, Q_min(most, d));
			float r = (have + turn) * float(M_PI / 180.0);
			bot->pev->velocity.x = cosf(r) * hs;
			bot->pev->velocity.y = sinf(r) * hs;
		}
		return;
	}
	// (one that isn't kept on it - left the path for a fight on the way to the run-up - lets go)
	if ((s.phase == APPROACH || s.phase == LINEUP) && now - s.keepAt > 0.5f)
	{
		Finish(bot, R_ABORT);
		return;
	}
	if (now - s.startAt > 10.0f)
	{
		Finish(bot, R_GAVEUP);
		return;
	}
	// (on its way to the run-up its brain walks it)
	if (s.phase == APPROACH || !ground)
		return;
	if (keys)
	{
		if (s.phase == LINEUP && bot->IsBot() && static_cast<CCSBot *>(bot)->IsEnemyVisible())
		{
			Finish(bot, R_ABORT);
			return;
		}
		if (Q_fabs(o.z - k.o.z) > 30.0f)
		{
			Finish(bot, R_BAD);
			return;
		}
		KeysDrive(bot, s, k, now, dt, forward, strafe, buttons);
		return;
	}
	// (lining up and someone shows up: the fight first; on the run-up it's committed)
	if (s.phase == LINEUP && bot->IsBot() && static_cast<CCSBot *>(bot)->IsEnemyVisible())
	{
		Finish(bot, R_ABORT);
		return;
	}
	// (not on the takeoff's level - a roof over it, a floor under it: the path got here wrong)
	if (Q_fabs(o.z - k.o.z) > 30.0f)
	{
		Finish(bot, R_BAD);
		return;
	}
	*forward = *strafe = 0.0f;
	*buttons &= ~(IN_JUMP | IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_DUCK);
	Vector2D d(cosf(k.yaw * float(M_PI / 180.0)), sinf(k.yaw * float(M_PI / 180.0)));
	float rx = o.x - k.o.x, ry = o.y - k.o.y;
	float along = rx * d.x + ry * d.y, lat = -rx * d.y + ry * d.x;
	float run = k.run;
	Vector nv(0, 0, vel.z);
	if ((Q_fabs(lat) <= 4.0f || (s.phase == RUN && Q_fabs(lat) <= 12.0f)) && along >= -run - 24.0f && along <= 8.0f)
	{
		// (on the line: the run-up at the speed it can run with what it holds - the link's, or less where that still lands - held on
		// the line)
		s.phase = RUN;
		CCSBot *me = bot->IsBot() ? static_cast<CCSBot *>(bot) : nullptr;
		int mtier = me ? me->LsJumpTier() : 3;
		bool pre = PreOk(k, mtier);
		float walk = me ? me->LsJumpReach(false, false) : k.speed;
		float reach = me ? me->LsJumpReach(false, pre) : k.speed;
		float sp = Q_min(k.speed, reach);
		if (sp < k.vmin + SPEED_MARGIN)
		{
			// (a slower gun out since it set off - a pickup, a swap: not this jump)
			Finish(bot, R_ABORT);
			return;
		}
		// (past its running speed only by a prestrafe: built up over the run-up, the view swinging round into the jump - from
		// 25 degrees off on its own side to straight on at the takeoff, as a player's does while he strafes)
		float run1 = sp;
		s.pre = sp > walk + 0.5f;
		if (s.pre)
		{
			float prog = Q_max(0.0f, Q_min(1.0f, (along + run + 24.0f) / (run + 24.0f)));
			run1 = walk + (sp - walk) * prog;
			if (me)
			{
				s.preSide = me->LsTrait(0xba) < 0.5f ? -1.0f : 1.0f;
				bot->pev->v_angle.y = k.yaw + 25.0f * (1.0f - prog) * s.preSide;
				bot->pev->angles.y = bot->pev->v_angle.y;
			}
		}
		nv.x = d.x * run1 + d.y * lat * 12.0f;
		nv.y = d.y * run1 - d.x * lat * 12.0f;
		// (at the takeoff and off the line: back to the run-up's start, not a jump into the frame of a narrow way)
		if (along >= -6.0f && Q_fabs(lat) > 4.0f)
		{
			s.phase = LINEUP;
			nv.x = nv.y = 0.0f;
			bot->pev->velocity = nv;
			return;
		}
		// (someone in the way of the jump: it waits at the takeoff for him to go, as people do)
		if (along >= -6.0f && BodyAhead(bot, o, d))
		{
			nv.x = nv.y = 0.0f;
			bot->pev->velocity = nv;
			return;
		}
		if (along >= -6.0f)
		{
			// (the takeoff - with a miss now and then below the best, never where a miss could kill)
			int tier = bot->IsBot() ? static_cast<CCSBot *>(bot)->LsJumpTier() : 3;
			float yaw = k.yaw, spd = sp;
			if (tier < 3 && FallDamage(k.miss) <= 0.0f)
			{
				float err = float(3 - tier);
				yaw += RANDOM_FLOAT(-1.2f, 1.2f) * err;
				spd += RANDOM_FLOAT(-5.0f, 5.0f) * err;
			}
			// (never faster than its legs - a prestrafe's at most: the error only takes away)
			spd = Q_min(spd, reach);
			float legs = (bot->pev->maxspeed > 50.0f ? Q_min(walk, bot->pev->maxspeed) : walk) * (pre ? PRESTRAFE : 1.0f);
			if (spd > reach + 0.5f || spd > legs + 0.5f)
				s_overSpeed++;
			s_pre += s.pre;
			s_perches += k.l.z - k.o.z > 48.0f;
			int sit = bot->IsBot() ? static_cast<CCSBot *>(bot)->LsJumpSituation() : SIT_NORMAL;
			s_sitTook[sit]++;
			s_switched += s.switched;
			nv.x = cosf(yaw * float(M_PI / 180.0)) * spd;
			nv.y = sinf(yaw * float(M_PI / 180.0)) * spd;
			nv.z = JUMP_V;
			s.phase = AIR;
			s.airAt = now;
			s.duckAt = k.duck ? now + 0.1f : 0.0f;
			s_took[k.kind]++;
			*buttons |= IN_JUMP;		// (the jump's animation; the speed up is set here, pm_shared's jump does nothing in the air)
			Seen(idx, s.link);
			if (LogOn(2))
				UTIL_LogPrintf("[jumps] %s JUMP link %d kind %d tier %d team %d from %.0f %.0f %.0f at %.0f max %.0f reach %.0f least %.0f %s%s x%.3f%s\n",
					STRING(bot->pev->netname), s.link, k.kind, tier, int(static_cast<CBasePlayer *>(bot)->m_iTeam), o.x, o.y, o.z, spd, bot->pev->maxspeed, reach, k.vmin,
					s_sitName[sit], s.switched ? " knife" : "", bot->pev->maxspeed > 50.0f ? spd / bot->pev->maxspeed : 0.0f, s.pre ? " prestrafe" : "");
		}
		bot->pev->velocity = nv;
		return;
	}
	// (to the start of the run-up, then the run-up: at its own pace)
	s.phase = LINEUP;
	float tx = k.o.x - d.x * (run + 8.0f), ty = k.o.y - d.y * (run + 8.0f);
	float ex = tx - o.x, ey = ty - o.y, l = sqrtf(ex * ex + ey * ey);
	float most = Q_max(80.0f, bot->pev->maxspeed);
	if (l < 4.0f)
	{
		nv.x = d.x * Q_min(250.0f, most);
		nv.y = d.y * Q_min(250.0f, most);
	}
	else
	{
		float sp = Q_min(Q_min(250.0f, most), Q_max(80.0f, l * 5.0f));
		nv.x = ex / l * sp;
		nv.y = ey / l * sp;
		// (not off an edge on the way there)
		if (!FloorAhead(bot, o, nv))
			nv.x = nv.y = 0.0f;
	}
	bot->pev->velocity = nv;
}

// In path movement, first thing (UpdatePathMovement): a jump's outcome taken into the path, and while it's on one, nothing
// else moves it. 0 on as usual, 1 on a jump (PROGRESSING), 2 its path is gone (PATH_FAILURE)
int CCSBot::LsJumpPathBusy()
{
	int idx = entindex();
	Bot &s = s_bot[idx];
	if (s.phase == NONE)
		return 0;
	float now = gpGlobals->time;
	// (the path it was on, still this one: the takeoff where it was, for this link)
	bool same = s.link >= 0 && s.link < int(s_links.size()) && s.pathIdx >= 1 && s.pathIdx + 1 < m_pathLength && m_path[s.pathIdx].how == GO_JUMP
		&& m_path[s.pathIdx - 1].area == s_links[s.link].a && m_path[s.pathIdx].area == s_links[s.link].b;
	if (s.phase == DONE)
	{
		int result = s.result;
		int at = s.pathIdx;
		float coolUntil = s.coolUntil;
		int coolLink = s.coolLink;
		s = Bot();
		s.coolLink = coolLink;
		s.coolUntil = coolUntil;
		if (result == R_MADE && same)
		{
			SetPathIndex(Q_min(at + 2, m_pathLength - 1));
			m_goalPosition = m_path[m_pathIndex].pos;
			ResetStuckMonitor();
			return 0;
		}
		if (result == R_ABORT && same)
		{
			// (let go of on the way - a fight, a frozen moment: a new way, this link out for it a while)
			DestroyPath();
			s_dropped++;
			return 2;
		}
		if (result == R_MISSED || result == R_BAD || result == R_GAVEUP)
		{
			// (a miss: a new path from wherever it came down - back onto the mesh)
			DestroyPath();
			LsWhy(result == R_BAD ? "jumps: not on the takeoff's level, another way" : "jumps: missed the jump, a new way");
			return 2;
		}
		return 0;
	}
	// (a new path while it went to the run-up: let go; on the run-up or in the air it's committed)
	if ((s.phase == APPROACH || s.phase == LINEUP) && !same)
	{
		if (s.switched)
			EquipBestWeapon();
		s = Bot();
		return 0;
	}
	s.keepAt = now;
	// (walking to the run-up: its brain's path movement, steered there (LsJumpPathTick) till it's near - then onto the line)
	if (s.phase == APPROACH)
	{
		const Link &k = s_links[s.link];
		Vector2D d(cosf(k.yaw * float(M_PI / 180.0)), sinf(k.yaw * float(M_PI / 180.0)));
		Vector start(k.o.x - d.x * (k.run + 8.0f), k.o.y - d.y * (k.run + 8.0f), k.o.z);
		float rx = pev->origin.x - k.o.x, ry = pev->origin.y - k.o.y;
		float along = rx * d.x + ry * d.y, lat = -rx * d.y + ry * d.x;
		bool onLine = Q_fabs(lat) <= 12.0f && along >= -k.run - 24.0f && along <= 8.0f;
		if (!onLine && Dist2D(pev->origin, start) > 100.0f)
			return 0;
		TraceResult tr;
		UTIL_TraceHull(pev->origin, Vector(start.x, start.y, pev->origin.z), ignore_monsters, human_hull, edict(), &tr);
		if (!onLine && tr.flFraction < 1.0f)
			return 0;
		s.phase = LINEUP;
	}
	m_areaEnteredTimestamp = now;
	ResetStuckMonitor();
	// (eyes where it's going)
	if (s.link >= 0 && s.link < int(s_links.size()))
	{
		Vector eye = s_links[s.link].l + Vector(0, 0, 28.0f);
		SetLookAt("Jump", &eye, PRIORITY_MEDIUM, 0.5f);
	}
	return 1;
}

// The path's point ahead never past a jump's takeoff till it's jumped (after FindPathPoint)
int CCSBot::LsJumpPathClamp(int newIndex, Vector *goal)
{
	if (s_links.empty() || s_for != g_lsNavLoads)
		return newIndex;
	for (int k = Q_max(1, m_pathIndex); k <= newIndex && k < m_pathLength; k++)
	{
		// (a landing: a GO_JUMP point in the same area as the takeoff before it)
		if (k >= 2 && m_path[k].how == GO_JUMP && m_path[k - 1].how == GO_JUMP && m_path[k - 1].area == m_path[k].area && m_path[k - 2].area != m_path[k - 1].area)
		{
			if (k - 1 < m_pathIndex)
				return newIndex;			// (its takeoff behind the path's index already: one it jumped)
			*goal = m_path[k - 1].pos;
			return k - 1;
		}
	}
	return newIndex;
}

// In path movement (after the index moved on): a jump link next, near enough - on it. True: its path is gone (one it
// can't take now)
bool CCSBot::LsJumpPathTick()
{
	if (s_links.empty() || m_pathLength < 3 || s_for != g_lsNavLoads)
		return false;
	int idx = entindex();
	Bot &s = s_bot[idx];
	if (s.phase == APPROACH && s.link >= 0 && s.link < int(s_links.size()))
	{
		// (on its way: the run-up's start is where it walks once it's in the open from here - till then the path's own way)
		const Link &l = s_links[s.link];
		Vector2D d(cosf(l.yaw * float(M_PI / 180.0)), sinf(l.yaw * float(M_PI / 180.0)));
		Vector start(l.o.x - d.x * (l.run + 8.0f), l.o.y - d.y * (l.run + 8.0f), l.o.z);
		TraceResult tr;
		UTIL_TraceHull(pev->origin, Vector(start.x, start.y, pev->origin.z), ignore_monsters, human_hull, edict(), &tr);
		if (tr.flFraction >= 1.0f)
			LsSteer(Vector(start.x, start.y, m_path[Q_min(s.pathIdx, m_pathLength - 1)].pos.z));
		return false;
	}
	if (s.phase != NONE)
		return false;
	for (int k = Q_max(1, m_pathIndex); k < m_pathLength - 1 && k <= m_pathIndex + 3; k++)
	{
		if (m_path[k].how != GO_JUMP || m_path[k - 1].area == m_path[k].area)
			continue;
		if (!LsJumpsOn())
		{
			DestroyPath();
			s_dropped++;
			return true;
		}
		int j = LinkBetween(m_path[k - 1].area, m_path[k].area);
		if (j < 0)
		{
			DestroyPath();
			s_dropped++;
			return true;
		}
		const Link &l = s_links[j];
		Ctx c = MakeCtx(this, true);
		if (Usable(this, idx, j, c) < 0.0f)
		{
			// (out for it since the path was made: missed too often, the time it saves worth less now, a foe watching the landing,
			// a slower gun out)
			DestroyPath();
			s_dropped++;
			LsWhy("jumps: that jump is out, another way");
			return true;
		}
		float now = gpGlobals->time;
		Vector2D d(cosf(l.yaw * float(M_PI / 180.0)), sinf(l.yaw * float(M_PI / 180.0)));
		Vector start(l.o.x - d.x * (l.run + 8.0f), l.o.y - d.y * (l.run + 8.0f), l.o.z);
		if (Dist2D(pev->origin, start) > 300.0f && Dist2D(pev->origin, l.o) > 300.0f)
			return false;
		if (Q_fabs(pev->origin.z - l.o.z) > 60.0f || !(pev->flags & FL_ONGROUND) || IsOnLadder() || pev->waterlevel >= 2)
			return false;
		// (not with a fight on or one just seen: people don't hop about with someone in their face - the walk round, a new path
		// without this link a while; the gun stays out, the jump is taken with whatever it holds)
		// (running for its life it jumps with them right there)
		// (its takeoff: as fast as what it'll hold lets it run, no faster - and that has to land; the knife out for it if that's
		// what it takes, and Usable let it)
		float need = l.vmin + SPEED_MARGIN;
		bool pre = PreOk(l, c.tier);
		bool sw = need > (pre ? c.reachPre : c.reach);
		float sp = Q_min(l.speed, sw ? (pre ? c.knifeReachPre : c.knifeReach) : (pre ? c.reachPre : c.reach));
		if (IsAttacking() || (GetTimeSinceLastSawEnemy() < 3.0f && c.sit != SIT_ESCAPE) || sp < need || !Fly(l, 0.0f, 0.0f, sp - l.speed))
		{
			s.coolLink = j;
			s.coolUntil = now + 10.0f;
			DestroyPath();
			s_dropped++;
			return true;
		}
		s = Bot();
		s.phase = APPROACH;
		s.link = j;
		s.pathIdx = k;
		s.startAt = s.keepAt = now;
		if (sw)
		{
			EquipKnife();
			s.switched = true;
		}
		StandUp();
		LsWhy("jumps: a trick jump ahead");
		return false;
	}
	return false;
}

// (tests: a stuck bot - where, its state, its path near, a jump link on it)
void CCSBot::LsJumpStuckNote(int phase, int link)
{
	int jumpAt = -1;
	for (int k = Q_max(1, m_pathIndex); k < m_pathLength && k <= m_pathIndex + 3; k++)
		if (m_path[k].how == GO_JUMP)
		{
			jumpAt = k - m_pathIndex;
			break;
		}
	UTIL_LogPrintf("[jumps] stuck %s team %d at %.0f %.0f %.0f state %s why '%s' path %d/%d goal %.0f %.0f %.0f jumpahead %d phase %d link %d\n", STRING(pev->netname), int(m_iTeam),
		pev->origin.x, pev->origin.y, pev->origin.z, m_state ? m_state->GetName() : "-", m_lsWhy ? m_lsWhy : "", m_pathIndex, m_pathLength, m_goalPosition.x, m_goalPosition.y,
		m_goalPosition.z, jumpAt, phase, link);
}

// A link flown here: its run-up, its flight from the takeoff and either side (robust: a little off in yaw and speed too), the
// least speed it lands at, and the walk it saves
static void CheckLink(Link &k)
{
	k.checked = true;
	k.save = Saves(k);
	// (the run-up; the flight from the takeoff and from a little either side of it - a bot lines up to a few units; robust: a
	// little off in yaw and speed too, as a weaker bot's takeoff is)
	k.good = RunUp(k) && Fly(k, 0.0f, 0.0f, 0.0f) && Fly(k, -4.0f, 0.0f, 0.0f) && Fly(k, 4.0f, 0.0f, 0.0f);
	k.robust = k.good && Fly(k, 0.0f, -2.5f, -8.0f) && Fly(k, 0.0f, 2.5f, 8.0f) && Fly(k, 0.0f, 0.0f, -12.0f);
	// (the least takeoff speed it lands at, from the takeoff and either side: who can take it with what in hand)
	if (k.good)
	{
		auto lands = [&k](float sp) { return Fly(k, 0.0f, 0.0f, sp - k.speed) && Fly(k, -4.0f, 0.0f, sp - k.speed) && Fly(k, 4.0f, 0.0f, sp - k.speed); };
		float lo = 120.0f, hi = k.speed;
		if (lands(lo))
			hi = lo;
		else
			for (int it = 0; it < 6; it++)
			{
				float mid = 0.5f * (lo + hi);
				(lands(mid) ? hi : lo) = mid;
			}
		k.vmin = hi;
	}
}

// The jumps found here at low gravity (Scoutz & Knivez's 210: crates and roofs out of reach at 800 are perches): pairs of
// areas a jump apart at this gravity - farther and higher than at 800 - with no walk nearly as short, flown over this game's
// hulls from the near area's edge toward the far one (a running jump, else a duck jump), a few hundred pairs a frame
static bool LowG() { return Gravity() < 700.0f; }
static std::vector<CNavArea *> s_areas;
static size_t s_findA = 0, s_findB = 0;
static int s_found = 0;

static void FindStep()
{
	if (!LowG())
		return;
	if (s_findFor != s_for)
	{
		s_findFor = s_for;
		s_findA = s_findB = 0;
		s_found = 0;
		s_areas.assign(TheNavAreaList.begin(), TheNavAreaList.end());
	}
	if (s_findA >= s_areas.size())
		return;
	float g = Gravity();
	float maxUp = JUMP_V * JUMP_V / (2.0f * g) + 18.0f - 8.0f;
	float maxGap = Q_min(700.0f, 250.0f * 2.0f * JUMP_V / g);
	int pairs = 600, searches = 2;
	while (pairs-- > 0 && searches > 0 && s_findA < s_areas.size() && s_links.size() < size_t(MAX_LINKS))
	{
		CNavArea *A = s_areas[s_findA], *B = s_areas[s_findB];
		if (++s_findB >= s_areas.size())
		{
			s_findB = 0;
			s_findA++;
		}
		if (A == B || A->GetID() >= s_from.size())
			continue;
		const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
		float gx = Q_max(0.0f, Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x)), gy = Q_max(0.0f, Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
		float gap = sqrtf(gx * gx + gy * gy);
		float dz = B->GetCenter()->z - A->GetCenter()->z;
		if (gap < 16.0f || gap > maxGap || dz > maxUp || dz < -600.0f || A->IsConnected(B, NUM_DIRECTIONS) || LinkBetween(A, B) >= 0)
			continue;
		// (from the near area's edge nearest the far one, 4 back, toward a point 30% into the far one - jumpfind's way)
		const Vector &ca = *A->GetCenter(), &cb = *B->GetCenter();
		float bx = Q_max(eb->lo.x, Q_min(eb->hi.x, ca.x)), by = Q_max(eb->lo.y, Q_min(eb->hi.y, ca.y));
		float ax = Q_max(ea->lo.x, Q_min(ea->hi.x, bx)), ay = Q_max(ea->lo.y, Q_min(ea->hi.y, by));
		float tx = eb->hi.x - eb->lo.x > 16.0f ? Q_max(eb->lo.x + 8.0f, Q_min(eb->hi.x - 8.0f, bx + (cb.x - bx) * 0.3f)) : cb.x;
		float ty = eb->hi.y - eb->lo.y > 16.0f ? Q_max(eb->lo.y + 8.0f, Q_min(eb->hi.y - 8.0f, by + (cb.y - by) * 0.3f)) : cb.y;
		float yaw = atan2f(ty - ay, tx - ax) * float(180.0 / M_PI);
		ax -= cosf(yaw * float(M_PI / 180.0)) * 4.0f;
		ay -= sinf(yaw * float(M_PI / 180.0)) * 4.0f;
		Link k;
		k.a = A;
		k.b = B;
		Vector at0(ax, ay, 0.0f), tl(tx, ty, 0.0f);
		k.o = Vector(ax, ay, A->GetZ(&at0) + 37.0f);
		k.l = Vector(tx, ty, B->GetZ(&tl) + 36.0f);
		k.yaw = yaw;
		k.speed = 250.0f;
		k.run = 40.0f;
		k.duck = false;
		k.kind = 1;
		k.ok = k.bad = 0;
		k.seen = 0;
		k.save = 0.0f;
		k.vmin = k.speed;
		k.perch = -1;
		k.planned[0] = k.planned[1] = 0;
		k.found = true;
		Vector at;
		bool ok = Fly(k, 0.0f, 0.0f, 0.0f, &at);
		if (!ok)
		{
			k.duck = true;
			k.kind = 2;
			ok = Fly(k, 0.0f, 0.0f, 0.0f, &at);
		}
		if (!ok)
			continue;
		// (a jump the walk goes round about as quickly is no link)
		searches--;
		ShortestPathCost cost;
		float walk = NavAreaTravelDistance(A, B, cost);
		if (walk >= 0.0f && walk < Q_max(400.0f, 3.0f * gap))
			continue;
		k.l = at;
		k.miss = Under(k);
		CheckLink(k);
		if (!k.good)
			continue;
		s_from[A->GetID()].push_back(int(s_links.size()));
		s_links.push_back(k);
		s_found++;
	}
	if (s_findA >= s_areas.size() && LogOn(1))
		UTIL_LogPrintf("[jumps] %s: %d more jump links found here at gravity %.0f\n", STRING(gpGlobals->mapname), s_found, g);
}

// (low gravity) How much a landing sees: of a sample of the map's areas, how many its sightlines reach (.lsv)
static int Perch(Link &k)
{
	if (k.perch >= 0)
		return k.perch;
	if (!LsSightReady())
		return 0;
	int n = 0, seen = 0, step = Q_max(1, int(TheNavAreaList.size() / 48));
	int i = 0;
	for (CNavArea *x : TheNavAreaList)
		if (i++ % step == 0)
		{
			n++;
			seen += LsSees(k.b, x);
		}
	k.perch = seen;
	return seen;
}

// Each frame (CCSBotManager::StartFrame): the links read for a new nav; anyone's own jump along a link (seen by those
// who watched it); the numbers (bot_ls_jumps_log)
void LsJumpStep()
{
	float now = gpGlobals->time;
	float dt = (now > s_lastFrame && now - s_lastFrame < 0.5f) ? now - s_lastFrame : 0.0f;
	s_lastFrame = now;
	bool on = Ready();
	if (LogOn(1))
	{
		if (s_statsFor != g_lsNavLoads)
		{
			s_statsFor = g_lsNavLoads;
			Q_memset(s_took, 0, sizeof(s_took));
			Q_memset(s_made, 0, sizeof(s_made));
			Q_memset(s_missed, 0, sizeof(s_missed));
			s_aborted = s_gaveUp = s_missDeaths = s_seenPeople = 0;
			Q_memset(s_sitTook, 0, sizeof(s_sitTook));
			s_switched = s_overSpeed = s_pre = s_planned = s_dropped = 0;
			s_airShots = s_groundShots = s_perches = s_letGo = s_deadLinks = 0;
			s_stuck[0] = s_stuck[1] = s_stuck[2] = 0.0f;
			s_logAt = now + 30.0f;
		}
		bool frozen = CSGameRules() && CSGameRules()->IsFreezePeriod();
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot())
				continue;
			Track &t = s_track[i];
			if (!p->IsAlive())
			{
				if (!t.missDeathNoted && now - t.missAt < 4.0f)
					s_missDeaths++;
				t.missDeathNoted = true;
				continue;
			}
			if (!frozen && dt > 0.0f && static_cast<CCSBot *>(p)->LsStuck() && (p->m_iTeam == TERRORIST || p->m_iTeam == CT))
			{
				s_stuck[p->m_iTeam] += dt;
				t.stuckFor += dt;
				// (tests, bot_ls_jumps_log 2: each 2 s it's been stuck, where, what it's doing, and whether a jump link was on its mind)
				if (t.stuckFor >= 2.0f && LogOn(2))
				{
					t.stuckFor = 0.0f;
					static_cast<CCSBot *>(p)->LsJumpStuckNote(s_bot[i].phase, s_bot[i].link);
				}
			}
		}
		if (now >= s_logAt)
		{
			s_logAt = now + 30.0f;
			UTIL_LogPrintf("[jumps] stats on %d links %d took %d %d %d %d made %d %d %d %d missed %d %d %d %d aborted %d gaveup %d missdeaths %d seenpeople %d stuck_t %.0f stuck_ct %.0f sit %d %d %d %d %d %d knife %d overspeed %d prestrafe %d planned %d dropped %d airshots %d groundshots %d perches %d found %d gravity %.0f letgo %d dropped_missed %d\n", on ? 1 : 0,
				int(s_links.size()), s_took[1], s_took[2], s_took[3], s_took[4], s_made[1], s_made[2], s_made[3], s_made[4], s_missed[1], s_missed[2], s_missed[3], s_missed[4],
				s_aborted, s_gaveUp, s_missDeaths, s_seenPeople, s_stuck[TERRORIST], s_stuck[CT], s_sitTook[0], s_sitTook[1], s_sitTook[2], s_sitTook[3],
				s_sitTook[4], s_sitTook[5], s_switched, s_overSpeed, s_pre, s_planned, s_dropped, s_airShots, s_groundShots, s_perches, s_found, Gravity(), s_letGo, s_deadLinks);
			// (tests: the links paths go over most, each side's)
			if (LogOn(2) && int(now) % 300 < 30)
				for (int side = 0; side < 2; side++)
				{
					int best[3] = { -1, -1, -1 };
					for (int j = 0; j < int(s_links.size()); j++)
						for (int b = 0; b < 3; b++)
							if (best[b] < 0 || s_links[j].planned[side] > s_links[best[b]].planned[side])
							{
								for (int c = 2; c > b; c--)
									best[c] = best[c - 1];
								best[b] = j;
								break;
							}
					for (int b = 0; b < 3; b++)
						if (best[b] >= 0 && s_links[best[b]].planned[side] > 0)
							UTIL_LogPrintf("[jumps] planned %s link %d %d times, from %.0f %.0f %.0f to %.0f %.0f %.0f (saves %.0f, kind %d)\n", side ? "CT" : "T", best[b],
								s_links[best[b]].planned[side], s_links[best[b]].o.x, s_links[best[b]].o.y, s_links[best[b]].o.z, s_links[best[b]].l.x, s_links[best[b]].l.y,
								s_links[best[b]].l.z, s_links[best[b]].save, s_links[best[b]].kind);
				}
		}
	}
	if (!on)
		return;
	// (the server's gravity changed - a fun mode's Gravity setting: every link flown again, and the finder's run again)
	if (Q_fabs(Gravity() - s_checkGravity) > 1.0f)
	{
		s_checkGravity = Gravity();
		s_checkAt = 0;
		s_checkedGood = s_checkedBad = s_checkedRobust = s_checkedDeadly = s_checkedSaves = 0;
		s_findFor = -1;
		for (Link &k : s_links)
			k.checked = k.good = k.robust = false, k.perch = -1;
	}
	// (the links checked over this game's hulls, a few a frame)
	for (int n = 0; n < 2 && s_checkAt < s_links.size(); n++, s_checkAt++)
	{
		Link &k = s_links[s_checkAt];
		if (k.found)
			continue;		// (found here: checked as it was found)
		CheckLink(k);
		(k.good ? s_checkedGood : s_checkedBad)++;
		s_checkedRobust += k.robust;
		s_checkedDeadly += k.good && Deadly(k, 100.0f);
		s_checkedSaves += k.good && k.save >= MIN_SAVE;
		if (s_checkAt + 1 == s_links.size() && LogOn(1))
			UTIL_LogPrintf("[jumps] %s: %d jump links fly here (%d save %.0f+ of walk, %d forgiving, %d over a deadly fall), %d don't (a door, a breakable, a wall in the way, too tight; no run-up)\n",
				STRING(gpGlobals->mapname), s_checkedGood, s_checkedSaves, MIN_SAVE, s_checkedRobust, s_checkedDeadly, s_checkedBad);
	}
	if (s_checkAt >= s_links.size())
		FindStep();
	// (anyone's own jump - a person's, a bot's brain's: a takeoff and a landing in a link's two areas near its takeoff - seen by
	// those watching, and counted as made)
	for (int i = 1; i <= gpGlobals->maxClients && i <= MAX_CLIENTS; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		Track &s = s_track[i];
		if (!p || !p->IsAlive() || p->pev->movetype == MOVETYPE_FLY || s_bot[i].phase == AIR)
		{
			s.pjAir = false;
			continue;
		}
		bool ground = (p->pev->flags & FL_ONGROUND) != 0;
		if (!s.pjAir)
		{
			if (ground)
			{
				s.pjFrom = p->pev->origin;
				s.pjAt = now;
			}
			else if (p->pev->velocity.z > 150.0f && now - s.pjAt < 0.2f)
			{
				s.pjAir = true;
				s.pjAt = now;
			}
			continue;
		}
		if (!ground)
		{
			if (now - s.pjAt > 3.0f)
				s.pjAir = false;
			continue;
		}
		s.pjAir = false;
		if (now - s.pjAt < 0.2f)
			continue;
		Vector at = p->pev->origin;
		CNavArea *A = TheNavAreaGrid.GetNavArea(&s.pjFrom), *B = TheNavAreaGrid.GetNavArea(&at);
		int j = LinkBetween(A, B);
		if (j < 0 || Dist2D(s.pjFrom, s_links[j].o) > 80.0f)
			continue;
		s_links[j].ok++;
		Seen(i, j);
		if (!p->IsBot())
			s_seenPeople++;
		if (LogOn(2))
			UTIL_LogPrintf("[jumps] %s (%s) took link %d itself, kind %d\n", STRING(p->pev->netname), p->IsBot() ? "a bot" : "a person", j, s_links[j].kind);
	}
}

void LsJumpRegister()
{
	CVAR_REGISTER(&cv_bot_ls_jumps);
	CVAR_REGISTER(&cv_bot_ls_jumps_log);
	CVAR_REGISTER(&cv_bot_ls_jumps_sides);
	CVAR_REGISTER(&cv_bot_ls_jumps_test);
}
