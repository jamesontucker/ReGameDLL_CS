/*
*
*   Loner-Strike additions to the CZ bots: Deathrun. The brain plays it as people do, instead of the
*   plugins steering bots by velocity (gm_botnav) and pressing buttons from anywhere (dr_bot_traps).
*
*   bot_ls_deathrun 1 on a deathrun map (deathrun_* / dr_*; 0, the default: the plugins drive):
*   - runners (CTs) run the course with their own movement: nav paths toward the course end (the
*     place farthest from the CT start), real jumps over gaps the nav links across, ladders, the
*     narrow-footing rules on beams. They leave a moment apart, each at its own pace; the careful
*     ones wait short of a trap while the terrorist stands by its button, and everyone remembers
*     where people died this map. A floor that isn't there yet (a platform away, a trap floor
*     open) is waited for at the edge. At the end, the plain brain takes over: it hunts the
*     terrorist.
*   - the activator (a bot terrorist) walks to the trap buttons and presses them with use while
*     looking at them, the way a player does: it notices runners late or early, has a reaction
*     time, times traps a bit early or late, holds one for a group when it's greedy, lets a lone
*     runner by to save it, hesitates now and then, never uses a spent trap again in the round,
*     keeps ahead of the runners along the buttons, and sometimes gives the traps up to go and
*     fight when the runners are nearly through.
*
*   bot_ls_nav_course (1 deathrun maps, 2 any map, 0 off): nav learning for obstacle courses - door
*   and platform floors are floors, gaps a running jump clears are linked across (and what's past
*   them learned), trigger_teleport destinations are learned too. Learning only: a nav that's
*   already there isn't changed.
*
*   ls_dr: what the brain knows about this map's course and traps (server console).
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>
#include <functional>
#include <set>
#include <map>
#ifdef _WIN32
#include <chrono>
#else
#include <sys/time.h>
#endif

cvar_t cv_bot_ls_deathrun = { "bot_ls_deathrun", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_nav_course = { "bot_ls_nav_course", "1", 0, 1.0f, nullptr };
// (temporary: features since the landing fix switched off by bit, for the deathrun_death bisect - 1 brake, 2 small-block pace, 4 unstack (snipe),
// 8 gate, 16 T-side spot, 32 slant, 64 hole-ahead, 128 crowd run-up, 512 creep walk, 1024 rewired teleports; learner: 4096 edge search
// and its link jumps, 8192 lip-to-lip reach, 16384 half-step landings, 32768 braked landing past a narrow floor, 65536 snapped gap seeds,
// 131072 returning crushers kept solid (opt-in), 262144 slants only from corners, 524288 small floor
// areas only where no area at all under a link's end, 1048576 a link's end area not looked for at its own height,
// 2097152 no lip run-up for edge jumps, 4194304 no hurt check along a jump's arc, 8388608 rising lava/slime not kept off,
// 16777216 a jump's landing below the far area still counts, 33554432 jumps/drops through a shut triggered door not kept off,
// 67108864 a link's edge jump lands only inside the far area, 134217728 the edge search stops at the nearest landing,
// 268435456 a link's edge search in play without the lip reach / tucked flat-out jump, 536870912 the first edge jump found, not the
// shortest, 1073741824 gap links through a standing hurt kept; runtime 2048 no jump onto a low block in the way, 256 areas no body fits
// in kept off (opt-in))
cvar_t cv_bot_ls_drtest = { "bot_ls_drtest", "0", 0, 0.0f, nullptr };
// (bot_ls_drtest2: more of the same, every bit of the first in use - 1 resting crusher areas not avoided, 2 no free seeds in a part-
// blocked area for a link's edge search, 4 no padded-arc pass first, 8 backing up for a run-up off a small block, 16 an edge jump's line
// squared only to 16 like the rest, 32 no brake while told to wait on a floor that ends ahead, 64 a full jump's pace not
// from the far floor's lip, 128 the old course end: 250 units round its middle, the plain brain from there however it's joined,
// 256 runners go into a teleport while someone's still on the spot it puts them, 512 shallow static slime counted deadly,
// 1024 two players wedged in each other unstacked only when their velocity's low, as before - cs_bot_ls_snipe.cpp,
// 2048 a slow runner may walk off a floor into a deadly drop, 4096 (OPT-IN) past a gap area's edge the floor's real lip is the takeoff
// and a run-up blocked goes on to that lip (death 79% -> 48% through its opening with it, temple no better),
// 8192 (OPT-IN) one runner at a time at a gap's edge, 16384 no going for it after standing at a gap for a few seconds,
// 32768 a hop down on a small block always brakes, no hopping on over the next hole, 65536 long waits stand still (no milling
// about), 131072 the edge guard holds for ever, 262144 a hop come at too fast isn't taken at the lip, 524288 the edge guard
// holds a runner whose hop was armed within the last second, 1048576 a runner stood on another's head isn't unstacked -
// cs_bot_ls_snipe.cpp, 2097152 a hole ahead only looked for inside the area it's on, never in a broken trap floor next,
// 4194304 a hole ahead always waits its look-it-over pause, even on the move, 8388608 a full jump off a small block wants
// a full run's pace, 16777216 no watchdog over a runner with no headway for 12 s, 33554432 the edge guard lets a stray jump
// (the stock bot's stuck wiggle) go over a deadly edge)
cvar_t cv_bot_ls_drtest2 = { "bot_ls_drtest2", "0", 0, 0.0f, nullptr };
// (bot_ls_drtest3: more of the same, a bit a fix - 1 a hole ahead is only looked for short of a next path point that has floor (temple's
// strip: that point sits in its third hole, 200 on), 2 a jump at a gap ahead must land in an area nearer the end, never further along
// the one it's on, 4 a hop onto still floor goes at any pace in its leeway, even short of the far floor's lip, 8 a full jump off a
// small block finds it small only with no floor 44 behind (not 64), 16 a jump at a gap ahead is judged at the usual six paces only,
// 32 waited at a hole too long, it goes on with no jump of its own rather than the best one there is, 64 a runner inside a brush
// (a trap's door shut on it) isn't put beside it - cs_bot_ls_snipe.cpp, 128 a runner stranded off the nav with no headway for 12 s
// doesn't type kill, 256 Zombie Escape runs deathrun's gap code, not cut9's own (cs_bot_ls_deathrun_ze9.inl))
// (bot_ls_drtest3, Death Race OPT-INs from the tracks, c12: 65536 tight lanes steered every frame on their line, 131072 and slowed to 85 under
// 4 of room (lane jams in body-wide lanes with them on), 262144 a duck-jump too slow at its takeoff backs off 90 for a run-up, 524288 the
// duck-jump queue and run-up/run-in, 1048576 a thin wall's hop judged by its traced flight with the run-up - all off by default)
cvar_t cv_bot_ls_drtest3 = { "bot_ls_drtest3", "0", 0, 0.0f, nullptr };
// (bot_ls_drwatch "x y z r": with the trace on, every door, wall and breakable round that spot into the trace as "#ent" lines
// whenever its box or state changes, and each trap press - to see when a door really opens against the runners)
cvar_t cv_bot_ls_drwatch = { "bot_ls_drwatch", "", 0, 0.0f, nullptr };
// (bot_ls_drframes "x0 y0 x1 y1": with the trace on, every frame of a runner inside that box into the trace as a "#fr" line - where,
// how fast, the keys it went out with, what the gap code has armed, the holds, brakes and the edge guard - to see a jump go wrong)
cvar_t cv_bot_ls_drframes = { "bot_ls_drframes", "", 0, 0.0f, nullptr };
// (bot_ls_dr_linkms: ms a frame for the gap links' edge search worked out ahead, 0 none ahead; bot_ls_dr_linkms_wait: while a runner
// waits at one not worked out yet)
cvar_t cv_bot_ls_dr_linkms = { "bot_ls_dr_linkms", "0.5", 0, 0.5f, nullptr };		// ms a frame for the edge search ahead
cvar_t cv_bot_ls_dr_linkms_wait = { "bot_ls_dr_linkms_wait", "3", 0, 3.0f, nullptr };	// ...while a runner waits on one
// (bot_ls_drcmd "x0 y0 x1 y1 ...", up to three boxes: Death Race tests - every command a runner inside that box sends, as a "drc" line: where, how fast, water,
// the keys after each drive, its lane and look - to see a swimmer's drift a command at a time)
cvar_t cv_bot_ls_drcmd = { "bot_ls_drcmd", "", 0, 0.0f, nullptr };
void LsTraceLine(const char *line);	// (cs_bot_ls.cpp)
static inline bool DrOff(int bit) { return (int(cv_bot_ls_drtest.value) & bit) != 0; }
static inline bool Dr2Off(int bit) { return (int(cv_bot_ls_drtest2.value) & bit) != 0; }
static inline bool Dr3Off(int bit) { return (int(cv_bot_ls_drtest3.value) & bit) != 0; }

// A crusher the map sends that comes back to where it waits: resting on a path_corner that waits for the next trigger, it rolls
// its round and stops there again - deathrun_death's two spinning crushers on the west ledge. There nearly all the time: a
// fixture to get round (a jump past it), not floor to walk through. One that rolls on for good once sent (dojo's logs) is out
// of the way after
static bool LsCrusherReturns(CBaseEntity *pTrain)
{
	if (!DrOff(131072))
		return false;	// (opt-in for now, drtest 131072: kept solid, deathrun_death's course ends at the ledge - the way past crusher 2 is a
				// walk along the east lip with ~2 units of floor under the body, which no grid node or gap jump finds)
	Vector mid = (pTrain->pev->absmin + pTrain->pev->absmax) * 0.5f;
	for (CBaseEntity *pC = nullptr; (pC = UTIL_FindEntityByClassname(pC, "path_corner")) != nullptr;)
		if ((pC->pev->spawnflags & SF_CORNER_WAITFORTRIG) && (pC->pev->origin - mid).Make2D().IsLengthLessThan(4.0f) && Q_fabs(pC->pev->origin.z - mid.z) < 8.0f)
			return true;
	return false;
}


CNavNode *LsIoSeedSearch(std::vector<int> &seeded);
void LsBodyFlood(std::vector<Vector> &cells, std::vector<int> &parent, std::vector<char> &crouch, int maxCells, const Vector *from);	// (cs_bot_ls_ze.cpp)
bool LsBodyFloodMove(const Vector &from, const Vector &to, Vector *out, bool *crouch);
extern bool (*g_lsBodyFloodStop)(const Vector &feet);
extern bool g_lsBodyFloodSlant;
bool IsIntersectingBox(const Vector &start, const Vector &end, const Vector &boxMin, const Vector &boxMax);	// (cs_bot.cpp)
unsigned int LsRideLinkSig();	// (cs_bot_ls_ride.cpp: the ride links as they stand, 0 none)
bool LsRideLink(const CNavArea *area, const CNavArea *fromArea);
int LsRideLinkGeom(std::vector<std::pair<CNavArea *, CNavArea *>> *pairs, std::vector<Vector> *geom);
bool LsRideBusy(CBasePlayer *bot);
extern cvar_t cv_bot_ls_nav_drop;	// (cs_bot_ls_mapio.cpp: teleport destinations, bot_ls_mapio)

// A deathrun map by its name (the plugins' own test: "deathrun" anywhere, or a dr_ prefix)
// A nav area no body fits in, standing or ducked, anywhere across it - inside the world or a fixed wall: starwars' channel past the laser
// has areas generated up the sides of rocks (their floors read as slopes into solid rock); the course and paths went through them and
// runners pressed into the rock till the slime came up. Opt-in (drtest 256): with it starwars has no way west past the rock at all
// (func_wall rock floor to above head height across the channel, x -112..-72) - the real way on there is unknown
static bool AreaNoStand(const CNavArea *area);
static bool AreaNoBody(const CNavArea *area)
{
	const Extent *e = area->GetExtent();
	// (every 8 units across it, the edges a unit in; ducked, its feet at the area's floor or up to 12 over it)
	for (float x = e->lo.x + 1.0f; x <= e->hi.x - 1.0f + 0.01f; x += Q_max(1.0f, Q_min(8.0f, e->hi.x - e->lo.x - 2.0f)))
		for (float y = e->lo.y + 1.0f; y <= e->hi.y - 1.0f + 0.01f; y += Q_max(1.0f, Q_min(8.0f, e->hi.y - e->lo.y - 2.0f)))
		{
			Vector p(x, y, 0.0f);
			float z = area->GetZ(&p);
			for (float up : { 18.5f, 22.0f, 26.0f, 30.0f })
			{
				TraceResult tr;
				Vector at(p.x, p.y, z + up);
				UTIL_TraceHull(at, at, ignore_monsters, head_hull, nullptr, &tr);
				if (!tr.fStartSolid && !tr.fAllSolid)
					return false;
				// (a door, train or anything that moves isn't the rock: room there some time)
				if (tr.pHit && !FNullEnt(tr.pHit) && tr.pHit != INDEXENT(0) && !FClassnameIs(VARS(tr.pHit), "func_wall"))
					return false;
			}
			// (Death Race: a block standing up to a duck-jump over the area's floor, with no room for a body under it, is a floor too -
			// room for a ducked body on it is room in the area. calle's channel ends in blocks 28 and 56 over its floor under a low
			// ceiling, one area laid flat across them: read as no room, it was kept off, and the course stopped short of the wall past it)
			if (LsDraceOn())
			{
				TraceResult up;
				UTIL_TraceLine(Vector(p.x, p.y, z + 1.0f), Vector(p.x, p.y, z + 31.0f), ignore_monsters, nullptr, &up);
				float under = up.fStartSolid ? 0.0f : up.flFraction * 30.0f;
				TraceResult dn;
				UTIL_TraceLine(Vector(p.x, p.y, z + 31.0f), Vector(p.x, p.y, z + StepHeight), ignore_monsters, nullptr, &dn);
				if (under < 30.0f && !dn.fStartSolid && dn.flFraction < 1.0f && dn.vecPlaneNormal.z > 0.7f)
				{
					float gz = dn.vecEndPos.z;
					for (float up2 : { 18.5f, 22.0f })
					{
						TraceResult tr;
						Vector at(p.x, p.y, gz + up2);
						UTIL_TraceHull(at, at, ignore_monsters, head_hull, nullptr, &tr);
						if (!tr.fStartSolid && !tr.fAllSolid)
							return false;
					}
				}
			}
		}
	return true;
}

// (Death Race) a nav area a standing body fits nowhere in - only ducked: the floor under jailbreak_b2's floating staircase, under
// the cells' bunks. A way only for want of another: the course and the paths go round by standing room where there is some
static bool AreaNoStand(const CNavArea *area)
{
	const Extent *e = area->GetExtent();
	for (float x = e->lo.x + 1.0f; x <= e->hi.x - 1.0f + 0.01f; x += Q_max(1.0f, Q_min(8.0f, e->hi.x - e->lo.x - 2.0f)))
		for (float y = e->lo.y + 1.0f; y <= e->hi.y - 1.0f + 0.01f; y += Q_max(1.0f, Q_min(8.0f, e->hi.y - e->lo.y - 2.0f)))
		{
			Vector p(x, y, 0.0f);
			float z = area->GetZ(&p);
			for (float up : { 36.5f, 40.0f, 44.0f })
			{
				TraceResult tr;
				Vector at(p.x, p.y, z + up);
				UTIL_TraceHull(at, at, ignore_monsters, human_hull, nullptr, &tr);
				if (!tr.fStartSolid && !tr.fAllSolid)
					return false;
				if (tr.pHit && !FNullEnt(tr.pHit) && tr.pHit != INDEXENT(0) && !FClassnameIs(VARS(tr.pHit), "func_wall"))
					return false;
			}
		}
	return true;
}

static bool LsDrMapName()
{
	const char *map = STRING(gpGlobals->mapname);
	if (!map)
		return false;
	if (!Q_strnicmp(map, "dr_", 3))
		return true;
	for (const char *p = map; *p; p++)
		if (!Q_strnicmp(p, "deathrun", 8))
			return true;
	return false;
}

bool LsNavCourse()
{
	float v = cv_bot_ls_nav_course.value;
	// (and with the map I/O on - the Fun mode: fun maps are built from teleports and doors too; and Death Race's
	// deathrace_ maps, obstacle courses of crates)
	return v >= 2.0f || (v >= 1.0f && (LsDrMapName() || LsIoLearn() || LsDraceMap()));
}

bool LsZeOn();	// (cs_bot_ls_ze.cpp)

// B is a few level steps' walk from A
bool LsNavStroll(CNavArea *A, CNavArea *B)
{
	std::vector<std::pair<CNavArea *, int>> queue(1, std::make_pair(A, 0));
	std::set<CNavArea *> seen;
	seen.insert(A);
	for (size_t q = 0; q < queue.size(); q++)
	{
		CNavArea *C = queue[q].first;
		if (queue[q].second >= 14)
			break;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < C->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *D = C->GetAdjacentArea((NavDirType)dir, k);
				if (!D || seen.count(D))
					continue;
				Vector c1, c2;
				C->GetClosestPointOnArea(D->GetCenter(), &c1);
				D->GetClosestPointOnArea(&c1, &c2);
				if (Q_fabs(c2.z - c1.z) > 26.0f)
					continue;
				if (D == B)
					return true;
				seen.insert(D);
				queue.push_back(std::make_pair(D, queue[q].second + 1));
			}
	}
	return false;
}
// The runner's jumps over the nav's gap links (LsDrPathTick, LsDrDrive): deathrun, and Zombie Escape's humans
// on a nav its repairs indexed (a platformer's way across: ze_mario_tower_lg)
static bool LsDrJumps();

bool LsDrOn()
{
	// (Death Race's runners are deathrun runners with the finish button for the course's end: bot_ls_deathrace)
	return (cv_bot_ls_deathrun.value > 0.0f && LsDrMapName() && !TheNavAreaList.empty()) || LsDraceOn();
}

// (Zombie Escape on cut9's own gap code, cs_bot_ls_deathrun_ze9.inl: deathrun's grew past it and held Zombie Escape's humans at gaps
// while the zombies came - Jurassic 0 of 30 rounds with 3+ humans out against cut9's 45%; drtest3 256: on deathrun's code instead)
static bool LsZe9Mode()
{
	return LsZeOn() && !LsDrOn() && !(int(cv_bot_ls_drtest3.value) & 256);
}
static void Z9LsZeNavRepair();
static void Z9LsDrMapStart();
static void Z9LsDrDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons);
static bool Z9LsDrDeadlySpot(const Vector &floor);
static void Z9LsDrHurtsRead();

// ---- nav learning for obstacle courses --------------------------------------------------------

// A door that's a floor: a trap floor that slides or swings away, a bridge that drops (the
// ground search walks through doors - a door's top edge isn't somewhere to stand - so a course
// built on them was a pit to it). Wide both ways (a door standing up is a few units thick), and
// the trace met its top
static bool s_lsCourseLearning = false;	// (learning a nav right now, with course learning on)

static bool LsFloorTop(const TraceResult &result)
{
	if (!result.pHit || result.vecPlaneNormal.z < 0.7f)
		return false;
	entvars_t *pevHit = VARS(result.pHit);
	// (Death Race's crates are never floors: they break when touched, a death crate kills)
	if (LsDraceCrateEnt(pevHit))
		return false;
	// (and a breakable floor of any stuff: deathrun's floors that crumble when the trap's pressed)
	if (!FClassnameIs(pevHit, "func_door") && !FClassnameIs(pevHit, "func_door_rotating") && !FClassnameIs(pevHit, "func_breakable"))
		return false;
	Vector size = pevHit->absmax - pevHit->absmin;
	if (size.x < 40.0f || size.y < 40.0f)
		return false;
	// (a turning door's box is the whole sphere it can turn through: any top-facing face of it is its floor)
	if (FClassnameIs(pevHit, "func_door_rotating"))
		return true;
	return result.vecEndPos.z >= pevHit->absmax.z - 4.0f;
}

bool LsCourseLearning()
{
	return s_lsCourseLearning;
}

// (for the learner's ground search only: in play the ground search is the stock one)
bool LsMoverFloor(const TraceResult &result)
{
	return s_lsCourseLearning && LsFloorTop(result);
}

static bool LsDrSeparated(const CNavArea *a, const CNavArea *b);

extern cvar_t cv_bot_ls_learn_dbg;	// (cs_bot_learn.cpp: tests)

bool LsDrSlipDue(int idx, CCSBot *me);

namespace LsDr
{

struct Box { Vector lo, hi; int ent = 0; };	// (ent: a trigger_hurt's edict, for Death Race's exact test of its brush)

// A trigger_hurt that's always on and kills (or near enough): a pit's floor, a laser grid that
// never stops. Switched ones (a name, or starting off) are traps, not the map
static void DeadlyHurts(std::vector<Box> &out)
{
	out.clear();
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
	{
		if (pEnt->pev->dmg < 50.0f || (pEnt->pev->spawnflags & 2) || !FStringNull(pEnt->pev->targetname))
			continue;
		// (its own box: absmin/absmax are padded a unit all round, and on a floor a unit decides)
		Box b;
		b.lo = pEnt->pev->origin + pEnt->pev->mins;
		b.hi = pEnt->pev->origin + pEnt->pev->maxs;
		b.ent = pEnt->entindex();
		out.push_back(b);
	}
	// (and lava or slime that's always there: the engine burns a player in it every frame - jigsaw2's pit under its walkway
	// of dropping floors is a lava func_water, its floor read as plain ground: the course ran down into it from the first
	// pillar and up again onto a floor 192 above, and runners waited "for the door" on the pillar till it dropped)
	pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "func_water")) != nullptr)
	{
		if ((pEnt->pev->skin != CONTENTS_LAVA && pEnt->pev->skin != CONTENTS_SLIME) || !FStringNull(pEnt->pev->targetname))
			continue;
		// (slime too shallow to come up to the middle of a body - feet only - burns, it doesn't kill: run through, it's a way.
		// deathrun_crash_egypt's 15-deep strip is its course's way north - runners crossed it at a run for about 60 health
		// and the course with it in counted as deadly ended at a dead end, 0 of 12 lives past it; drtest2 512 off)
		if (pEnt->pev->skin == CONTENTS_SLIME && pEnt->pev->maxs.z - pEnt->pev->mins.z < 36.0f && !Dr2Off(512))
			continue;
		Box b;
		b.lo = pEnt->pev->origin + pEnt->pev->mins;
		b.hi = pEnt->pev->origin + pEnt->pev->maxs;
		out.push_back(b);
	}
}

// A player standing on this floor spot is in one (feet to head overlapping the trigger, as the
// engine tests it: both boxes padded a unit, so a floor 2 units over a deadly trigger still touches it)
// (one standing up off the floor - a laser across a corridor - is touched by the body beside it too, half a body's width
// out: deathrun_starwars' channel has a 100-damage laser with a gap beside it narrower than a body, and the course ran
// through the gap; a whole round's runners died on it)
static bool DeadlyAt(const std::vector<Box> &boxes, const Vector &floor)
{
	for (const Box &b : boxes)
	{
		// (standing: from about the floor up into the body - not a pit's slab, whose top is the floor or under it; starwars'
		// laser starts a unit above its floor)
		float pad = (b.lo.z >= floor.z - 2.0f && b.hi.z > floor.z + StepHeight) ? 16.0f : 0.0f;
		// (Death Race: a floor over the hurt's top by any amount is clear of it - the engine tests a brush trigger against the body's
		// hull exactly: seaside's shore stands at -210 over a 1000-damage sea whose hurt tops out at -212; read as deadly within 2, the
		// shore's dry strips at the dock were cut off from each other and the course stopped there)
		float top = LsDraceOn() ? b.hi.z - 0.5f : b.hi.z + 2.0f;
		if (floor.x >= b.lo.x - pad && floor.x <= b.hi.x + pad && floor.y >= b.lo.y - pad && floor.y <= b.hi.y + pad && floor.z <= top
			&& floor.z + HumanHeight >= b.lo.z - 2.0f)
		{
			// (Death Race: inside the hurt's box is not inside its brush - the body's hull tested against the trigger's own model, as the
			// engine touches it. seaside's 1000-damage sea is one trigger whose box spans the whole bay; a bot stood 1.8 under its top at
			// -40 2184 unhurt (S5): the shallows by the dock are no hurt at all, only the deep water is)
			if (LsDraceOn() && b.ent > 0)
			{
				edict_t *e = INDEXENT(b.ent);
				if (e && !e->free && e->v.modelindex)
				{
					TraceResult tr;
					Vector at(floor.x, floor.y, floor.z + HalfHumanHeight + 0.5f);
					TRACE_MODEL(at, at, human_hull, e, &tr);
					if (!tr.fStartSolid && !tr.fAllSolid)
						continue;
				}
			}
			return true;
		}
	}
	return false;
}

static bool DraceBlastByDrop(const Vector &mid);

// (Death Race) floors that break at a touch or under a body - a func_breakable with the touch or pressure flag that isn't a crate,
// flat and wide enough to stand on: toronto's slab in its big room's corner by the column (-1344..-1248, 1024..1120) breaks when a
// body lands on it or an HE goes off near it, and then the corner is a hole over the pit (T25's column cluster came after a runner
// took the speed crate standing on it; Q1's after "floor gone"). People keep off such a floor: a floor that isn't to be trusted
static std::vector<int> s_touchFloors;
static float s_touchFloorsAt = -99.0f;
static const std::vector<int> &DraceTouchFloors()
{
	if (gpGlobals->time >= s_touchFloorsAt && gpGlobals->time - s_touchFloorsAt < 5.0f)
		return s_touchFloors;
	s_touchFloorsAt = gpGlobals->time;
	s_touchFloors.clear();
	if (!LsDraceOn())
		return s_touchFloors;
	for (CBaseEntity *pB = nullptr; (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
	{
		if (pB->pev->takedamage == DAMAGE_NO || LsDraceCrateEnt(pB->pev) || !(pB->pev->spawnflags & (SF_BREAK_TOUCH | SF_BREAK_PRESSURE))
			|| (pB->pev->spawnflags & SF_BREAK_TRIGGER_ONLY))
			continue;
		Vector bsz = pB->pev->absmax - pB->pev->absmin;
		if (bsz.z > 48.0f || bsz.x < 32.0f || bsz.y < 32.0f)
			continue;
		s_touchFloors.push_back(pB->entindex());
	}
	return s_touchFloors;
}

static bool DraceTouchFloorLive(int ei, Vector *lo = nullptr, Vector *hi = nullptr)
{
	edict_t *e = INDEXENT(ei);
	if (!e || e->free || e->v.solid != SOLID_BSP || (e->v.effects & EF_NODRAW))
		return false;
	if (lo)
		*lo = e->v.absmin;
	if (hi)
		*hi = e->v.absmax;
	return true;
}

// (a standing spot, its floor at z: on one of them - any of a body's hull over it, pad past its sides)
static bool DraceOnTouchFloor(float x, float y, float z, float pad)
{
	Vector lo, hi;
	for (int ei : DraceTouchFloors())
		if (DraceTouchFloorLive(ei, &lo, &hi) && x > lo.x - pad && x < hi.x + pad && y > lo.y - pad && y < hi.y + pad && z > lo.z - 4.0f && z < hi.z + 4.0f)
			return true;
	return false;
}

// (the share of an area's floor over a live one - the path's cost: round it when there's a way)
static float DraceTouchFloorShare(const CNavArea *A)
{
	if (!A || !LsDraceOn())
		return 0.0f;
	const Extent *e = A->GetExtent();
	float sx = Q_max(1.0f, e->hi.x - e->lo.x), sy = Q_max(1.0f, e->hi.y - e->lo.y), share = 0.0f;
	Vector lo, hi;
	for (int ei : DraceTouchFloors())
	{
		if (!DraceTouchFloorLive(ei, &lo, &hi) || e->hi.z < lo.z - 8.0f || e->lo.z > hi.z + 8.0f)
			continue;
		float ox = Q_max(0.0f, Q_min(e->hi.x, hi.x) - Q_max(e->lo.x, lo.x)), oy = Q_max(0.0f, Q_min(e->hi.y, hi.y) - Q_max(e->lo.y, lo.y));
		share += ox * oy / (sx * sy);
	}
	return Q_min(1.0f, share);
}

// (an HE going off at mid would break one: a hole in somebody's way)
static bool DraceBlastBreaksFloor(const Vector &mid)
{
	Vector lo, hi;
	for (int ei : DraceTouchFloors())
	{
		if (!DraceTouchFloorLive(ei, &lo, &hi))
			continue;
		Vector c(Q_max(lo.x, Q_min(mid.x, hi.x)), Q_max(lo.y, Q_min(mid.y, hi.y)), Q_max(lo.z, Q_min(mid.z, hi.z)));
		if ((c - mid).IsLengthLessThan(360.0f))
			return true;
	}
	return false;
}

static bool InBoxes(const std::vector<Box> &boxes, const Vector &p, float pad = 0.0f)
{
	for (const Box &b : boxes)
		if (p.x >= b.lo.x - pad && p.x <= b.hi.x + pad && p.y >= b.lo.y - pad && p.y <= b.hi.y + pad && p.z >= b.lo.z - pad && p.z <= b.hi.z + pad)
			return true;
	return false;
}

// ---- learning --------------------------------------------------------------------------------

struct Link { Vector from, to; int dir; };
static std::vector<unsigned char> s_slid;		// nodes looked down a slope from (each way)
static int s_slideSeeds = 0;
static std::vector<Vector> s_body;				// where a player's body gets (LsBodyFlood), from what, crouched
static std::vector<int> s_bodyFrom;
static std::vector<char> s_bodyCrouch;
static size_t s_bodyAt = 0;
static bool s_bodyDone = false;
static int s_bodySeeds = 0;
static std::vector<Link> s_learnLinks;			// gaps found while learning (linked when the areas are made)
static std::vector<unsigned char> s_scanned;	// node id -> directions looked across for a gap
static std::vector<unsigned int> s_scannedSlant;	// ...and the slants between them
static std::vector<unsigned char> s_scannedEdge;	// ...and jumps off its floor's edges (a small floor's)
static int s_edgeSeeds = 0, s_edgeScans = 0;
static std::vector<Box> s_learnHurts;
static std::vector<int> s_teleSeeded;			// trigger_teleports whose destination has been seeded
static std::vector<int> s_pushSeeded;			// (Death Race) trigger_pushes whose landing has been seeded

// Where a push sends a player who walks into it at from (feet on the floor): the push's field carries it while it's in it (as
// the game does - its velocity plus the push), the push's speed stays with it as it leaves (the engine's momentum), then it
// falls; landing: the floor it comes down on (a wall on the way slides it). False: nowhere (no floor in 4 s, the push lets it
// down where it started - a conveyor on the floor - or it's switched off)
static bool PushFlight(CBaseEntity *pPush, const Vector &from, Vector *land)
{
	if (!pPush || pPush->pev->solid == SOLID_NOT || pPush->pev->speed <= 0.0f)
		return false;
	Vector lo = pPush->pev->absmin, hi = pPush->pev->absmax;
	Vector push = pPush->pev->movedir * pPush->pev->speed;
	bool once = (pPush->pev->spawnflags & SF_TRIGGER_PUSH_ONCE) != 0;
	Vector p(from.x, from.y, from.z + HalfHumanHeight + 1.0f);
	Vector2D walk = push.Make2D().IsLengthGreaterThan(1.0f) ? push.Make2D().Normalize() * 120.0f : Vector2D(0, 0);
	Vector v(walk.x, walk.y, 0.0f);
	bool was = false, gotOnce = false;
	const float dt = 0.01f;
	for (float t = 0.0f; t < 4.0f; t += dt)
	{
		bool in = p.x + 16.0f > lo.x && p.x - 16.0f < hi.x && p.y + 16.0f > lo.y && p.y - 16.0f < hi.y && p.z + HalfHumanHeight > lo.z && p.z - HalfHumanHeight < hi.z;
		Vector eff = v;
		if (once)
		{
			if (in && !gotOnce)
			{
				v = v + push;
				gotOnce = true;
			}
			eff = v;
		}
		else if (in)
			eff = v + push;
		else if (was)
		{
			v = v + push * (1.0f + dt * 0.5f);
			eff = v;
		}
		was = in && !once;
		v.z -= 800.0f * dt;
		Vector np = p + eff * dt;
		TraceResult tr;
		UTIL_TraceHull(p, np, ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid)
			return false;
		if (tr.flFraction < 1.0f)
		{
			if (tr.vecPlaneNormal.z >= 0.7f && eff.z <= 0.0f)
			{
				Vector feet(tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z - HalfHumanHeight);
				if ((feet - from).Make2D().IsLengthLessThan(64.0f) && Q_fabs(feet.z - from.z) < StepHeight)
					return false;	// (back down where it started: a floor push)
				if (in)
				{
					// (on a floor inside the push: carried along it - on)
					p = tr.vecEndPos + Vector(0, 0, 1.0f);
					v.z = 0.0f;
					continue;
				}
				*land = feet;
				return true;
			}
			// (a wall or a ceiling: along it)
			p = tr.vecEndPos;
			float into = DotProduct(v, tr.vecPlaneNormal);
			if (into < 0.0f)
				v = v - tr.vecPlaneNormal * into;
			continue;
		}
		p = np;
	}
	return false;
}
static std::vector<int> s_ioSeeded;			// teleport destinations seeded for the map I/O (bot_ls_mapio)
static int s_gapSeeds = 0, s_teleSeeds = 0;
static size_t s_draceSeedAt = 0;	// (Death Race: the death crate sides looked at for a seed)
static int s_draceSeeds = 0;

// The ground under a point, by a trace down from it (doors that are floors count)
static bool GroundBelow(const Vector &from, float depth, float *z, Vector *normal, edict_t **hit = nullptr)
{
	TraceResult tr;
	Vector to = from - Vector(0, 0, depth);
	edict_t *ignore = nullptr;
	Vector start = from;
	bool fromTop = false;
	for (int tries = 0; tries < 4; tries++)
	{
		UTIL_TraceLine(start, to, ignore_monsters, dont_ignore_glass, ignore, &tr);
		// (Death Race: a point inside a crate isn't over a hole - the trace starts in the crate; look past it to the floor.
		// simple's runners stood 10 s and more before a freeze crate, holding for "a hole ahead")
		if (tr.fStartSolid && tr.pHit && tr.pHit != ignore && !FNullEnt(tr.pHit) && LsDraceOn() && LsDraceCrateOf(tr.pHit) >= 0)
		{
			ignore = tr.pHit;
			continue;
		}
		// (Death Race: a crate set into the floor - seaside's mines are plates sunk in its sand, a func_wall: under the plate's top is
		// inside the sand, and the look on from there started in it: "a hole ahead" beside every mine, runners stood by #21 for 10 s and
		// more, a real stuck a round, F9. The floor round it from the top, the crate looked through; drtest3 512 off)
		if (tr.fStartSolid && !fromTop && ignore && start != from && LsDraceOn() && !Dr3Off(512) && LsDraceCrateOf(ignore) >= 0)
		{
			fromTop = true;
			start = from;
			continue;
		}
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			return false;
		if (tr.pHit && IsEntityWalkable(VARS(tr.pHit), WALK_THRU_DOORS | WALK_THRU_BREAKABLES) && !LsFloorTop(tr))
		{
			ignore = tr.pHit;
			start = tr.vecEndPos - Vector(0, 0, 1.0f);
			continue;
		}
		*z = tr.vecEndPos.z;
		*normal = tr.vecPlaneNormal;
		if (hit)
			*hit = tr.pHit;
		return true;
	}
	return false;
}

// A running jump from a node's edge one way: the nearest grid point it lands on, if any.
// The jump: 240 units/s along (a knife or pistol run, a little short of 250), 268 up (45 units
// high), feet tucked 18 more for a landing higher up (a duck-jump); a hull that fits all the way;
// a floor to land on that's flat enough, not a deadly trigger, not a fall that hurts much
static bool GapJumpVec(const Vector &p, Vector2D d, bool runup, Vector *land, Vector *landNormal, bool say);
static bool s_jumpRelaxed = false;	// (a runner with no other way: the full running jump's landing isn't checked)
static float s_jumpSpeed = 0.0f;		// (a hop at this speed along rather than a full running jump: 0 = full)
// (the takeoff given is the floor's very edge - or a little past it, the body's side still on the floor: no half step out, no
// look further along for where the floor ends, landings looked for every 8 units; the edge search round small floors)
static bool s_takeoffExact = false;
// (landings nearer than this aren't looked at: the edge search looking past a nearer floor it doesn't want - starwars' slime dip
// is walkable floor 48 down between the rims, every jump across "landed" in it first and the far rim was never looked at)
static float s_gapMinL = 0.0f;
static bool s_linkSay = false;	// (ls_dr link: every landing the edge search weighs near the far area, and why not)
// (a link's edge search in play: a runner that takes off from the very lip lands with its front over the far one, feet tucked,
// at a flat-out run - starwars' slime dip is 200 lip to lip, a duck-jump at 250 covers 215; drtest 268435456 off)
static bool s_lipReach = false;
static bool s_gapDuck = false;	// (the jump GapJumpVec last found is a duck-jump)
static float s_arcPad = 0.0f;	// (the arc wants this much room either side as well)
// (the paces a gap's judged at, in turn: a full running jump; a hop at walking pace where a full run carries past the
// landing - temple's small blocks; then a short run, where a hop falls short and a full run carries past: jigsaw2's
// walkway pillars, 120 units apart and 56 across)
static const float s_jumpPaces[] = { 0.0f, 150.0f, 130.0f, 110.0f, 180.0f, 210.0f };

static bool GapJumpAt(const Vector &p, int dir, bool runup, Vector *land, Vector *landNormal, bool say)
{
	Vector2D d;
	DirectionToVector2D((NavDirType)dir, &d);
	return GapJumpVec(p, d, runup, land, landNormal, say);
}

// The same check any way along the ground (d: a unit vector)
static bool GapJumpVec(const Vector &p, Vector2D d, bool runup, Vector *land, Vector *landNormal, bool say)
{

	// room to stand where it takes off, and a step behind it to run up from
	TraceResult tr;
	Vector stand(p.x, p.y, p.z + HalfHumanHeight + 1.0f);
	UTIL_TraceHull(stand, stand, ignore_monsters, human_hull, nullptr, &tr);
	// (room either side as well when the arc wants it: a takeoff 3 units off resting crusher 2's corner was taken 3 units further over,
	// and the jump came off it bent 20 degrees into the lava)
	if (s_arcPad > 0.0f && !tr.fStartSolid && !tr.fAllSolid)
	{
		Vector side(-d.y * s_arcPad, d.x * s_arcPad, 0.0f);
		for (int sgn = -1; sgn <= 1 && !tr.fStartSolid && !tr.fAllSolid; sgn += 2)
			UTIL_TraceHull(stand + side * float(sgn), stand + side * float(sgn), ignore_monsters, human_hull, nullptr, &tr);
	}
	if (tr.fStartSolid || tr.fAllSolid)
	{
		if (say)
			CONSOLE_ECHO("  no room to stand at the takeoff (%s '%s')\n", tr.pHit ? STRING(tr.pHit->v.classname) : "-", tr.pHit ? STRING(tr.pHit->v.targetname) : "");
		return false;
	}
	// (a full running jump wants its run-up; a hop at walking pace is had from a step or two - pillar to pillar, as on
	// jigsaw2's walkway of drop-away floors, where the learner found no run-up on the 64-unit pillars and stopped)
	if (!runup && s_jumpSpeed <= 0.0f)
	{
		if (say)
			CONSOLE_ECHO("  no step behind to run up from\n");
		return false;
	}

	const float vh = s_jumpSpeed > 0.0f ? s_jumpSpeed : 240.0f, vz = 268.0f, g = 800.0f;
	// (learning: the jump is taken from where the floor really ends ahead, not half a step out from the node - a node sits up
	// to a step short of a small platform's edge; deathrun_death's pit has stepping platforms 156 apart, made only from their
	// very edge at a full run, and judged from the node the jump fell short and the course stopped at the pit)
	float edgeOut = s_takeoffExact ? 0.0f : 0.5f * GenerationStepSize;
	if (s_lsCourseLearning && !s_takeoffExact)
	{
		// (out to four steps: a small floor reached by a seed has that one node, the floor runs on past it with no nodes - the
		// jump on from deathrun_death's block goes from its far end)
		for (float k = 2.0f; k <= 4.0f * GenerationStepSize; k += 2.0f)
		{
			float ez;
			Vector en;
			if (!GroundBelow(Vector(p.x + d.x * k, p.y + d.y * k, p.z + 24.0f), 24.0f + StepHeight, &ez, &en) || Q_fabs(ez - p.z) > StepHeight)
				break;
			edgeOut = Q_max(edgeOut, k);
		}
	}
	const float Lstep = s_takeoffExact ? 8.0f : ((s_lsCourseLearning && !DrOff(16384)) ? 0.5f * GenerationStepSize : GenerationStepSize);
	for (float L = s_takeoffExact ? 24.0f : 2.0f * GenerationStepSize; L <= 9.0f * GenerationStepSize + edgeOut + 0.1f; L += Lstep)
	{
		if (L < edgeOut + 16.0f || L < s_gapMinL)
			continue;	// (still its own floor)
		Vector col(p.x + d.x * L, p.y + d.y * L, p.z + 64.0f);
		float gz;
		Vector n;
		if (!GroundBelow(col, 64.0f + 200.0f, &gz, &n) || n.z < 0.7f)
		{
			if (say)
			{
				TraceResult dt;
				UTIL_TraceLine(col, col - Vector(0, 0, 264.0f), ignore_monsters, dont_ignore_glass, nullptr, &dt);
				CONSOLE_ECHO("  %.0f: no floor (a line from %.0f %.0f %.0f: start solid %d, frac %.2f, hit %s '%s' at z %.0f, normal %.2f)\n", L, col.x, col.y, col.z,
					int(dt.fStartSolid), dt.flFraction, dt.pHit ? STRING(dt.pHit->v.classname) : "-", dt.pHit ? STRING(dt.pHit->v.targetname) : "", dt.vecEndPos.z, dt.vecPlaneNormal.z);
			}
			continue;
		}
		float dz = gz - p.z;
		// (a step it could just walk onto isn't a gap: the learner would have walked it)
		if (L <= 2.0f * GenerationStepSize + 0.1f && Q_fabs(dz) < StepHeight)
		{
			float midZ;
			Vector midN;
			Vector mid(p.x + d.x * GenerationStepSize, p.y + d.y * GenerationStepSize, p.z + 32.0f);
			if (GroundBelow(mid, 32.0f + 60.0f, &midZ, &midN) && !DeadlyAt(s_learnHurts, Vector(mid.x, mid.y, midZ)))
			{
				if (say)
					CONSOLE_ECHO("  %.0f: floor in between (walkable)\n", L);
				continue;
			}
		}
		// flight: takes off at the node's edge (half a step out), lands a little way in
		// (learning: off the very lip, the body's side still on the floor, and down with its front over the far one - a person's
		// reach across a gap is a body's width more than middle to middle: deathrun_death's diamond island to the ledge by the
		// south wall is 160 edge to edge; the runtime takes these from the lip, LsDrLinkJump)
		float flight = L - edgeOut + 8.0f - (((s_lsCourseLearning && !s_takeoffExact && !DrOff(8192)) || s_lipReach) ? 22.0f : 0.0f);
		float t = flight / vh;
		float zAt = vz * t - 0.5f * g * t * t;
		bool duck = false;
		if (zAt < dz + 2.0f)
		{
			if (zAt + 18.0f < dz + 2.0f)
			{
				if (say)
					CONSOLE_ECHO("  %.0f: too high (%.0f up)\n", L, dz);
				continue;
			}
			duck = true;
		}
		if (dz < -180.0f)
			continue;
		// where a full running jump really comes down at that height (it doesn't stop at the near
		// edge: a jump onto a small block overshoots it) - floor there too: about that height, or a
		// little lower (it lands on a lip or a step and drops onto the floor behind: dojo's walkways
		// have a raised edge), or a wall it's stopped by (it comes down at the wall's foot) - not a hole
		{
			float disc = vz * vz - 2.0f * g * (dz - (duck ? 18.0f : 0.0f));
			float tDown = disc > 0.0f ? (vz + sqrtf(disc)) / g : t;
			float reach = edgeOut + vh * tDown;
			bool solid = true;
			// (learning: a landing a little short on the far floor is held by the body's width - 8 short is room enough)
			// (a lip-reach edge jump in play likewise: it's judged from the very lip, its landing the body's front over the far one)
			bool held = s_lsCourseLearning || s_lipReach;
			for (float off = held ? -8.0f : -16.0f; off <= 16.0f && solid; off += (held ? 12.0f : 16.0f))
			{
				float rz;
				Vector rn;
				Vector rc(p.x + d.x * (reach + off), p.y + d.y * (reach + off), gz + 40.0f);
				if (UTIL_PointContents(rc) == CONTENTS_SOLID)
					continue;	// (a wall there: it's stopped short of it)
				if (!GroundBelow(rc, 40.0f + 120.0f, &rz, &rn) || rz > gz + 20.0f || rz < gz - 120.0f || DeadlyAt(s_learnHurts, Vector(rc.x, rc.y, rz)))
					solid = false;
			}
			if (!solid && s_jumpRelaxed)
				solid = true;	// (no other way: the near-edge landing will do, a person would try it)
			// (learning: a little past a narrow floor is braked off in the air, as people do - deathrun_death's west room has a
			// ledge 28 deep 112 across the lava from the last: a hop falls short of it, any run carries a little past)
			if (!solid && s_lsCourseLearning && reach - L < 40.0f && !DrOff(32768))
				solid = true;
			if (!solid)
			{
				if (say)
					CONSOLE_ECHO("  %.0f: a full jump comes down %.0f out, and there's no floor there\n", L, reach);
				continue;
			}
		}
		// the landing has room for a standing player, and isn't deadly
		Vector at(col.x, col.y, gz + HalfHumanHeight + 1.0f);
		UTIL_TraceHull(at, at, ignore_monsters, human_hull, nullptr, &tr);
		// (a lip-reach jump in play may come down ducked under a low lintel - the feet tucked all the way, as people jump into a low
		// doorway: deathrun_death's landing past crusher 2 is just inside one)
		if ((tr.fStartSolid || tr.fAllSolid) && s_lipReach)
		{
			Vector low(col.x, col.y, gz + 18.0f + 1.0f);
			UTIL_TraceHull(low, low, ignore_monsters, head_hull, nullptr, &tr);
			if (!tr.fStartSolid && !tr.fAllSolid)
				duck = true;
		}
		if (tr.fStartSolid || tr.fAllSolid)
		{
			if (say)
				CONSOLE_ECHO("  %.0f: no room to land (floor %.0f)\n", L, gz);
			continue;
		}
		if (DeadlyAt(s_learnHurts, Vector(col.x, col.y, gz)))
		{
			if (say)
				CONSOLE_ECHO("  %.0f: deadly landing\n", L);
			continue;
		}
		// the arc, in short straight pieces, with the hull it has in the air (tucked: the short one)
		bool clear = true;
		// (the hull's centre is 37 above the feet either way: standing, or tucked 18 up in the short hull)
		const float centre = HalfHumanHeight + 1.0f;
		Vector prev(p.x + d.x * edgeOut, p.y + d.y * edgeOut, p.z + centre);
		const int pieces = 6;
		for (int k = 1; k <= pieces && clear; k++)
		{
			float tk = t * float(k) / float(pieces);
			float zk = vz * tk - 0.5f * g * tk * tk;
			if (k == pieces)
				zk = Q_max(zk, dz);
			Vector cur(p.x + d.x * (edgeOut + vh * tk), p.y + d.y * (edgeOut + vh * tk), p.z + zk + centre);
			UTIL_TraceHull(prev, cur, ignore_monsters, duck ? head_hull : human_hull, nullptr, &tr);
			// (with room either side too, when asked: a jump grazing something in the air is pushed off its line - deathrun_death's jump
			// past resting crusher 2 cleared it by 3 units on paper, and the runners slid off its corner into the lava)
			if (s_arcPad > 0.0f && !tr.fStartSolid && tr.flFraction >= 1.0f)
			{
				Vector side(-d.y * s_arcPad, d.x * s_arcPad, 0.0f);
				for (int sgn = -1; sgn <= 1 && !tr.fStartSolid && tr.flFraction >= 1.0f; sgn += 2)
					UTIL_TraceHull(prev + side * float(sgn), cur + side * float(sgn), ignore_monsters, duck ? head_hull : human_hull, nullptr, &tr);
			}
			// (through a hurt standing up off the floor - a laser across the way: deathrun_starwars' 100-damage laser had a gap link
			// straight through it and runners died in the air by the dozen; drtest 4194304 off)
			bool hurtArc = false;
			if (!DrOff(4194304))
				for (int h = 1; h <= 2 && !hurtArc; h++)
				{
					Vector q = prev + (cur - prev) * (0.5f * h);
					q.z -= centre;
					for (const Box &bx : s_learnHurts)
						if (bx.hi.z - bx.lo.z > StepHeight && bx.lo.z > p.z + dz - 120.0f && q.x >= bx.lo.x - 16.0f && q.x <= bx.hi.x + 16.0f
							&& q.y >= bx.lo.y - 16.0f && q.y <= bx.hi.y + 16.0f && q.z <= bx.hi.z && q.z + HumanHeight >= bx.lo.z)
						{
							hurtArc = true;
							break;
						}
				}
			if (hurtArc)
			{
				clear = false;
				if (say)
					CONSOLE_ECHO("  %.0f: the arc goes through a hurt at piece %d\n", L, k);
			}
			else if (tr.fStartSolid || tr.flFraction < 1.0f)
			{
				clear = false;
				if (say)
					CONSOLE_ECHO("  %.0f: the arc hits %s at piece %d (%.0f %.0f %.0f)\n", L, tr.pHit ? STRING(tr.pHit->v.classname) : "?", k, tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z);
			}
			prev = cur;
		}
		if (!clear)
			continue;
		*land = Vector(col.x, col.y, gz);
		*landNormal = n;
		s_gapDuck = duck;
		if (say)
			CONSOLE_ECHO("  %.0f: lands at %.0f %.0f %.0f%s\n", L, col.x, col.y, gz, duck ? " (duck-jump)" : "");
		return true;
	}
	return false;
}

// A straight run-up behind a takeoff spot: floor two steps back at about its height, nothing deadly, room to run
static bool RunupBehind(const Vector &p, const Vector2D &d)
{
	for (float k = 1.0f; k <= 2.0f; k += 1.0f)
	{
		float gz;
		Vector n;
		Vector q(p.x - d.x * k * GenerationStepSize, p.y - d.y * k * GenerationStepSize, p.z + 24.0f);
		if (!GroundBelow(q, 24.0f + 30.0f, &gz, &n) || n.z < 0.7f || Q_fabs(gz - p.z) > StepHeight || DeadlyAt(s_learnHurts, Vector(q.x, q.y, gz)))
		{
			// (an edge jump's run-up along the lip, the body half over the drop and its feet on the edge - a person runs a narrow
			// ledge so: deathrun_death's jump round the crusher at the end of the west ledge goes off its east lip from a run along it)
			if (!s_takeoffExact || DrOff(2097152))
				return false;
			TraceResult hd;
			Vector hs(q.x, q.y, p.z + HalfHumanHeight + StepHeight);
			UTIL_TraceHull(hs, hs - Vector(0, 0, StepHeight + 30.0f), ignore_monsters, human_hull, nullptr, &hd);
			if (hd.fStartSolid || hd.flFraction >= 1.0f || hd.vecPlaneNormal.z < 0.7f || Q_fabs(hd.vecEndPos.z - HalfHumanHeight - p.z) > StepHeight + 2.0f
				|| DeadlyAt(s_learnHurts, Vector(q.x, q.y, p.z)))
				return false;
		}
	}
	TraceResult tr;
	Vector a(p.x - d.x * 2.0f * GenerationStepSize, p.y - d.y * 2.0f * GenerationStepSize, p.z + HalfHumanHeight + StepHeight), b(p.x, p.y, p.z + HalfHumanHeight + StepHeight);
	UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tr);
	return !tr.fStartSolid && tr.flFraction >= 1.0f;
}

// (bot_ls_drwatch "x y z r": the learner's look across gaps from nodes round there, said in the console)
static bool LearnWatch(const Vector &p)
{
	Vector c;
	float rad = 0.0f;
	return cv_bot_ls_drwatch.string[0] && sscanf(cv_bot_ls_drwatch.string, "%f %f %f %f", &c.x, &c.y, &c.z, &rad) == 4 && (p - c).IsLengthLessThan(rad);
}

static bool GapJump(const CNavNode *node, int dir, Vector *land, Vector *landNormal)
{
	// (a run-up: two steps behind it, straight)
	const CNavNode *back = node->GetConnectedNode(OppositeDirection((NavDirType)dir));
	bool runup = back && back->GetConnectedNode(OppositeDirection((NavDirType)dir)) != nullptr;
	bool say = LearnWatch(*node->GetPosition());
	// (a full running jump, or a hop at walking pace where a full one carries past the landing - a
	// ledge or a lip just across, lava beyond: the runner hops it the same way)
	for (float pace : s_jumpPaces)
	{
		s_jumpSpeed = pace;
		if (say)
			CONSOLE_ECHO("learn gap from node %.0f %.0f %.0f dir %d runup %d pace %.0f:\n", node->GetPosition()->x, node->GetPosition()->y, node->GetPosition()->z, dir, runup ? 1 : 0, pace);
		bool ok = GapJumpAt(*node->GetPosition(), dir, runup, land, landNormal, say);
		s_jumpSpeed = 0.0f;
		if (ok)
			return true;
	}
	// (or a strafe or a long jump's: bot_ls_airmove, cs_bot_ls_airmove.cpp - the link's only for those who make it)
	Vector far;
	Vector2D d;
	DirectionToVector2D((NavDirType)dir, &d);
	const Vector &p = *node->GetPosition();
	if (runup && LsAirLongGap(p, d, &far))
	{
		float L = GenerationStepSize * ceilf(((far - p).Make2D().Length() - 8.0f) / GenerationStepSize);
		float gz;
		Vector n, col(p.x + d.x * L, p.y + d.y * L, far.z + 24.0f);
		if (GroundBelow(col, 48.0f, &gz, &n) && n.z >= 0.7f && Q_fabs(gz - far.z) < 18.0f && !DeadlyAt(s_learnHurts, Vector(col.x, col.y, gz)))
		{
			*land = Vector(col.x, col.y, gz);
			*landNormal = n;
			return true;
		}
	}
	return false;
}

// A seed on the walk's own grid where that's the same floor: one off it grows a second grid beside the first, the areas come
// out in slivers and the links find no area - deathrun_death's whole pit room was lost so
static void SnapSeed(Vector *land, Vector *n)
{
	Vector at = *land;
	float bestD = 1e9f;
	for (int gx = 0; gx < 2; gx++)
		for (int gy = 0; gy < 2; gy++)
		{
			Vector g((floorf(at.x / GenerationStepSize) + gx) * GenerationStepSize, (floorf(at.y / GenerationStepSize) + gy) * GenerationStepSize, at.z);
			float gz;
			Vector gn;
			float dd = (g - at).Make2D().Length();
			if (dd < bestD && GroundBelow(g + Vector(0, 0, StepHeight), 2.0f * StepHeight, &gz, &gn) && gn.z >= 0.7f && Q_fabs(gz - at.z) < 2.0f
				&& !DeadlyAt(s_learnHurts, Vector(g.x, g.y, gz)))
			{
				bestD = dd;
				*land = Vector(g.x, g.y, gz);
				*n = gn;
			}
		}
}

// A landing worth judging somewhere along d from p, whatever the pace: a floor not too far down nor too high, not deadly
static bool AnyLandingAlong(const Vector &p, const Vector2D &d)
{
	for (float L = 24.0f; L <= 9.0f * GenerationStepSize + 0.1f; L += 8.0f)
	{
		float gz;
		Vector n;
		Vector col(p.x + d.x * L, p.y + d.y * L, p.z + 64.0f);
		if (!GroundBelow(col, 64.0f + 200.0f, &gz, &n) || n.z < 0.7f)
			continue;
		float dz = gz - p.z;
		if (dz < -180.0f || dz > 64.0f || DeadlyAt(s_learnHurts, Vector(col.x, col.y, gz)))
			continue;
		return true;
	}
	return false;
}

struct EdgeJump { Vector takeoff, land, n; Vector2D d; float pace; bool tuck; };

// Jumps off a small floor from its edges: from p0 out each of 16 ways to where the floor ends (the body's middle still on it, up
// to four steps), and from 14 past that (the body's side still on it - a person takes off from the very lip); from each, every
// 11.25 degrees but back across the floor, every pace. accept() picks the landings wanted; each one found goes to found(), which
// says whether to look on
static void EdgeJumps(const Vector &p0, const std::function<bool(const Vector &)> &accept, const std::function<bool(const EdgeJump &)> &found, bool say, bool smallOnly = false)
{
	struct Spot { Vector t; unsigned int dirs; };
	std::vector<Spot> spots;
	int far = 0;
	for (int i = 0; i < 16; i++)
	{
		float a = float(i) * float(M_PI) / 8.0f;
		Vector2D u(cosf(a), sinf(a));
		float last = 0.0f, lz = p0.z;
		for (float k = 4.0f; k <= 4.0f * GenerationStepSize; k += 4.0f)
		{
			float z;
			Vector n;
			Vector q(p0.x + u.x * k, p0.y + u.y * k, p0.z + 24.0f);
			if (!GroundBelow(q, 24.0f + StepHeight, &z, &n) || n.z < 0.7f || Q_fabs(z - p0.z) > StepHeight || DeadlyAt(s_learnHurts, Vector(q.x, q.y, z)))
				break;
			last = k;
			lz = z;
		}
		if (last >= 4.0f * GenerationStepSize)
			far++;
		// (the ways out of this spot: every 11.25 degrees not back across the floor)
		unsigned int dirs = 0;
		for (int j = 0; j < 32; j++)
		{
			float b = float(j) * float(M_PI) / 16.0f;
			if (cosf(b) * u.x + sinf(b) * u.y >= 0.0f)
				dirs |= 1u << j;
		}
		// (in play, a lip-reach search also from 2 units further out still, the body's side just on the lip: deathrun_death's way past
		// resting crusher 2 goes from the ledge's very edge, its corner a hand's width off the line)
		for (int over = 0; over < (s_lipReach ? 3 : 2); over++)
		{
			float out = over == 0 ? 0.0f : (over == 1 ? 14.0f : 17.0f);
			Vector t(p0.x + u.x * (last + out), p0.y + u.y * (last + out), lz);
			bool had = false;
			for (Spot &sp : spots)
				if ((sp.t - t).Make2D().IsLengthLessThan(2.0f))
				{
					sp.dirs |= dirs;
					had = true;
				}
			if (!had)
				spots.push_back(Spot{ t, dirs });
		}
	}
	// (learning: only a small floor's - a big one's edges are the grid's own, looked across from its nodes; a floor running on four
	// steps or more five ways out of sixteen is no small floor)
	if (smallOnly && far >= 5)
		return;
	for (const Spot &sp : spots)
	{
		if (UTIL_PointContents(sp.t + Vector(0, 0, HalfHumanHeight)) == CONTENTS_SOLID)
			continue;
		for (int j = 0; j < 32; j++)
		{
			if (!(sp.dirs & (1u << j)))
				continue;
			float b = float(j) * float(M_PI) / 16.0f;
			Vector2D d(cosf(b), sinf(b));
			if (!AnyLandingAlong(sp.t, d))
				continue;
			if (s_linkSay)
			{
				Vector l0, n0;
				s_takeoffExact = true;
				s_jumpSpeed = 250.0f;
				bool ok0 = GapJumpVec(sp.t, d, true, &l0, &n0, false);
				s_jumpSpeed = 0.0f;
				s_takeoffExact = false;
				CONSOLE_ECHO("  spot %.0f %.0f %.0f dir %.0f: %s %.0f %.0f %.0f\n", sp.t.x, sp.t.y, sp.t.z, float(j) * 11.25f, ok0 ? "lands" : "no landing", l0.x, l0.y, l0.z);
			}
			s_takeoffExact = true;
			bool runup = RunupBehind(sp.t, d);
			s_takeoffExact = false;
			if (say)
				CONSOLE_ECHO("learn edge jump from %.0f %.0f %.0f at %.1f deg runup %d:\n", sp.t.x, sp.t.y, sp.t.z, float(j) * 11.25f, runup ? 1 : 0);
			static const float lipPaces[] = { 250.0f };
			for (int pi = 0; pi < int(sizeof(s_jumpPaces) / sizeof(s_jumpPaces[0])) + (s_lipReach ? 1 : 0); pi++)
			{
				float pace = pi < int(sizeof(s_jumpPaces) / sizeof(s_jumpPaces[0])) ? s_jumpPaces[pi] : lipPaces[0];
				Vector land, n;
				s_jumpSpeed = pace;
				s_takeoffExact = true;
				bool ok = GapJumpVec(sp.t, d, runup, &land, &n, say);
				// (past a nearer landing it doesn't want, on along the same line: drtest 134217728 off)
				for (int further = 0; ok && !accept(land) && further < 24 && !DrOff(134217728); further++)
				{
					s_gapMinL = DotProduct((land - sp.t).Make2D(), d) + 8.0f;
					ok = GapJumpVec(sp.t, d, runup, &land, &n, say);
				}
				s_gapMinL = 0.0f;
				s_jumpSpeed = 0.0f;
				s_takeoffExact = false;
				if (!ok || !accept(land))
					continue;
				EdgeJump e{ sp.t, land, n, d, pace, s_gapDuck };
				if (!found(e))
					return;
				break;
			}
		}
	}
}

// A gap link's jump as the edge search finds it, where the jump the areas' edges give isn't made at any pace: from the lip of a
// small floor, at a slant round what stands in the way (deathrun_death's block onto the ledge past the crusher's foot). Worked
// out once a link and nav; none: the areas' own jump, as before
struct LinkJump { int from, to; bool has; Vector takeoff, land; Vector2D d; float pace; bool tuck; float retryAt = 0.0f; };	// (retryAt: Death Race, a "none"
// found while a door by the link stood shut - looked at again from then on)
static std::vector<LinkJump> s_linkJumps;	// the runtime's answer per link (its own jump's check, then the edge search's)
static std::vector<LinkJump> s_edgeDone;	// the edge search's per link, done ahead or asked for
// (Death Race: the gap links with no jump at all - neither the areas' own made at any pace nor one the edge search found: dear in the
// path, LsDrLinkCost (with LinkJumpRisk; drtest3 4194304 off both). Left as they were, the runtime armed the areas' edges anyway and runners
// went off at a jump nobody makes)
static std::set<std::pair<int, int>> s_noJump;
static int s_linkJumpsFor = -1;

// (the edge search a piece at a time, never inside a bot's think: LsDrLinkStep runs it under a frame budget - the links runners
// are waiting at first, then every other gap link of the nav from the start. Run whole in one think, a new link stalled the
// server 2.5-4.5 s - Zombie Escape's Jurassic, which ran it too (cut10b: 1 escape in 10 against cut9's 6))
struct LinkSpot { Vector t; unsigned int dirs; };
struct LinkJob
{
	const CNavArea *A = nullptr, *B = nullptr;
	int stage = 0;					// 0 its seeds, 1 the search, 2 done
	bool wanted = false;			// a runner is at it
	float wantedAt = 0.0f;
	std::vector<Vector> seeds;
	int pass = 0, seed = 0, seedsTried = 0;
	bool spotsMade = false;
	std::vector<LinkSpot> spots;
	int spot = 0, dir = 0, pace = -1;	// (pace -1: that way not looked along yet)
	std::vector<LinkSpot> looked;	// (Death Race: this pass's spots and the ways out of them looked along already, from any seed)
	bool runup = false;
	LinkJump lj;
	double ms = 0.0;
	int frames = 0;
	float startedAt = 0.0f;
};
static std::vector<LinkJob> s_linkJobs;
static std::vector<std::pair<const CNavArea *, const CNavArea *>> s_linkAhead;	// every gap link, to work out ahead
static size_t s_linkAheadNext = 0;
static bool s_linkAheadBuilt = false;

static double DrNowMs()
{
#ifdef _WIN32
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
#else
	timeval tv;
	gettimeofday(&tv, nullptr);
	return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0;
#endif
}

static void LinkCacheFresh()
{
	if (s_linkJumpsFor == g_lsNavLoads)
		return;
	s_linkJumps.clear();
	s_edgeDone.clear();
	s_noJump.clear();
	s_linkJobs.clear();
	s_linkAhead.clear();
	s_linkAheadNext = 0;
	s_linkAheadBuilt = false;
	s_linkJumpsFor = g_lsNavLoads;
}

static const LinkJump *FindLink(const std::vector<LinkJump> &v, int from, int to)
{
	for (const LinkJump &l : v)
		if (l.from == from && l.to == to)
			return &l;
	return nullptr;
}

static LinkJob *FindJob(int from, int to)
{
	for (LinkJob &j : s_linkJobs)
		if (j.lj.from == from && j.lj.to == to)
			return &j;
	return nullptr;
}

// (Death Race: how near a link's known jump - the edge search's or a hurt hop's, exact from its lip - is to the most a running jump
// carries at a run (250, its lip reach, its tuck): the path's extra for a jump with little to spare. A person takes the easy jump
// when there is one - seaside's finish dock: from its root the edge search's jump to the platform is 184 (21 to spare), and V2/W1's
// runners who took it came down short in the 100-damage water; from the dock's end it's 100)
static float LinkJumpRisk(const CNavArea *A, const CNavArea *B, bool overDeath)
{
	const LinkJump *l = FindLink(s_linkJumps, A->GetID(), B->GetID());
	if (!l || !l->has)
	{
		const LinkJump *e = FindLink(s_edgeDone, A->GetID(), B->GetID());
		if (e && e->has)
			l = e;
	}
	float len, dz;
	if (l && l->has)
	{
		len = (l->land - l->takeoff).Make2D().Length();
		dz = l->land.z - l->takeoff.z - (l->tuck ? 18.0f : 0.0f);
	}
	else if (overDeath)
	{
		// (not worked out yet, or the areas' own: from the areas' nearest points, tucked - over a hurt or a hole only; a jump onto floor
		// below risks nothing much. seaside's dock root has a dozen gap links to the platform 200 on, most never searched before a
		// runner took one, W2)
		Vector bc = *B->GetCenter(), pa, pb;
		A->GetClosestPointOnArea(&bc, &pa);
		B->GetClosestPointOnArea(&pa, &pb);
		len = (pb - pa).Make2D().Length();
		dz = pb.z - pa.z - 18.0f;
	}
	else
		return 0.0f;
	float disc = 268.3f * 268.3f - 1600.0f * dz;
	float reach = disc > 0.0f ? 250.0f * (268.3f + sqrtf(disc)) / 800.0f + 22.0f : 0.0f;
	float spare = reach - len;
	return spare < 60.0f ? Q_min(5000.0f, 3.0f * (60.0f - spare) * (60.0f - spare)) : 0.0f;
}

// The jump the areas' own edges give, at any pace (cheap: six jump checks) - made, no edge search wanted
static bool LinkOwnJump(const CNavArea *A, const CNavArea *B, const Vector &takeoff, const Vector2D &d, float *paceMade = nullptr)
{
	for (float sp : s_jumpPaces)
	{
		Vector l2, n2;
		s_jumpSpeed = sp;
		Vector p(takeoff.x - d.x * 12.0f, takeoff.y - d.y * 12.0f, 0.0f);
		p.z = A->GetZ(&p);
		bool made = GapJumpVec(p, d, true, &l2, &n2, false);
		s_jumpSpeed = 0.0f;
		// (a landing down below the far area isn't it - starwars' slime dip: a hop at 150 came down in the dip, 48 under the
		// far rim, and counted as made; the edge search's stone-to-stone jump was never looked for; drtest 16777216 off)
		if (made && !DrOff(16777216))
		{
			Vector c;
			B->GetClosestPointOnArea(&l2, &c);
			if (l2.z < c.z - StepHeight)
				made = false;
		}
		// (Death Race: a landing on the far area, or floor at its height just short of it - not on a floor on the way. seaside's finish
		// dock: area 2354 at the dock's root has a gap link to the platform (1223) 200 on, and a hop at 130 from its edge came down on the
		// dock's own planks 48 on - "made", so the runtime armed a 224 jump at walking pace from the dock's root; the runners hopped onto
		// the planks, walked on at the platform and off the dock's end into the 100-damage water, most of V2's other deaths)
		if (made && LsDraceOn())
		{
			Vector at = l2 + Vector(0, 0, 8.0f), c;
			B->GetClosestPointOnArea(&l2, &c);
			if (TheNavAreaGrid.GetNavArea(&at) != B && !((l2 - c).Make2D().IsLengthLessThan(40.0f) && Q_fabs(l2.z - c.z) < StepHeight))
				made = false;
		}
		if (made)
		{
			if (paceMade)
				*paceMade = sp;
			return true;
		}
	}
	return false;
}

static LinkJob &NewJob(const CNavArea *A, const CNavArea *B)
{
	LinkJob j;
	j.A = A;
	j.B = B;
	j.lj.from = A->GetID();
	j.lj.to = B->GetID();
	j.lj.has = false;
	j.lj.pace = 0.0f;
	j.lj.tuck = false;
	j.startedAt = gpGlobals->time;
	s_linkJobs.push_back(j);
	return s_linkJobs.back();
}

// The edge search's landing wanted: on the far area at its height, or floor at its height just short of it the nav left out
static bool LinkAccept(const LinkJob &j, const Vector &land)
{
	Vector at = land + Vector(0, 0, 8.0f);
	CNavArea *got = TheNavAreaGrid.GetNavArea(&at);
	if (s_linkSay)
	{
		Vector cc;
		j.B->GetClosestPointOnArea(&land, &cc);
		if ((land - cc).Make2D().IsLengthLessThan(120.0f))
			CONSOLE_ECHO("  land %.0f %.0f %.0f: area #%d, %.0f from #%d (dz %.0f)%s\n", land.x, land.y, land.z, got ? got->GetID() : -1,
				(land - cc).Make2D().Length(), j.B->GetID(), land.z - cc.z, DeadlyAt(s_learnHurts, land) ? " deadly" : "");
	}
	if (got == j.B && Q_fabs(j.B->GetZ(&at) - land.z) < StepHeight + 8.0f)
		return true;
	// (or floor at the far area's height just short of it, that the nav left out - starwars' slime dip is crossed
	// stone to stone, two small blocks either side the 25-grid areas don't cover; drtest 67108864 off)
	if (DrOff(67108864) || DeadlyAt(s_learnHurts, land))
		return false;
	Vector c;
	j.B->GetClosestPointOnArea(&land, &c);
	return (land - c).Make2D().IsLengthLessThan(40.0f) && Q_fabs(land.z - c.z) < StepHeight;
}

// (Death Race: a door - func_door or func_door_rotating - not open all the way within 64 of the box round the two areas)
static bool DraceDoorShutBy(const CNavArea *A, const CNavArea *B)
{
	const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
	Vector lo(Q_min(ea->lo.x, eb->lo.x) - 64.0f, Q_min(ea->lo.y, eb->lo.y) - 64.0f, Q_min(Q_min(ea->lo.z, ea->hi.z), Q_min(eb->lo.z, eb->hi.z)) - 64.0f);
	Vector hi(Q_max(ea->hi.x, eb->hi.x) + 64.0f, Q_max(ea->hi.y, eb->hi.y) + 64.0f, Q_max(Q_max(ea->lo.z, ea->hi.z), Q_max(eb->lo.z, eb->hi.z)) + 128.0f);
	for (const char *cls : { "func_door", "func_door_rotating" })
		for (CBaseEntity *pD = nullptr; (pD = UTIL_FindEntityByClassname(pD, cls)) != nullptr;)
			if (static_cast<CBaseToggle *>(pD)->m_toggle_state != TS_AT_TOP && pD->pev->absmax.x >= lo.x && pD->pev->absmin.x <= hi.x
				&& pD->pev->absmax.y >= lo.y && pD->pev->absmin.y <= hi.y && pD->pev->absmax.z >= lo.z && pD->pev->absmin.z <= hi.z)
				return true;
	return false;
}

static void LinkJobFinish(LinkJob &j)
{
	j.stage = 2;
	// (in the log too with the trace on: how long each link's search took and over how many frames)
	if (cv_bot_ls_trace.value > 0.0f && !s_linkSay)
		UTIL_LogPrintf("ls_dr link #%d -> #%d: %s, edge search %.0f ms over %d frames, %.1f s%s\n", j.lj.from, j.lj.to, j.lj.has ? "edge jump" : "none",
			j.ms, j.frames, gpGlobals->time - j.startedAt, j.wanted ? ", a runner waited" : "");
	if (cv_bot_ls_trace.value > 0.0f || cv_bot_ls_drwatch.string[0] || s_linkSay)
		CONSOLE_ECHO("Loner-Strike: deathrun link #%d -> #%d: %s %.0f %.0f %.0f -> %.0f %.0f %.0f pace %.0f%s (edge search %.0f ms over %d frames, %.1f s)\n",
			j.lj.from, j.lj.to, j.lj.has ? "edge jump" : "no edge jump either", j.lj.takeoff.x, j.lj.takeoff.y, j.lj.takeoff.z,
			j.lj.land.x, j.lj.land.y, j.lj.land.z, j.lj.pace, j.lj.tuck ? " tucked" : "", j.ms, j.frames, gpGlobals->time - j.startedAt);
	// (Death Race: no jump found while a door by the link is shut - its arc may meet the door, not the jump: seaside's start, the links out
	// through its start door were searched during the 15 s countdown and came out "none" for the rest of the map once the search ran fast,
	// W2. Looked at again 5 s on, and no dear "no jump" in the path meanwhile)
	if (!j.lj.has && LsDraceOn() && DraceDoorShutBy(j.A, j.B))
		j.lj.retryAt = gpGlobals->time + 5.0f;
	s_edgeDone.push_back(j.lj);
	if (!j.lj.has && j.lj.retryAt <= 0.0f)
		s_noJump.insert(std::make_pair(j.lj.from, j.lj.to));
}

// (the end of a seed: the next one, the next pass, or done - the nearest four seeds all looked at for the shortest: starwars'
// narrowest crossing is off the seed nearest the far area)
static void LinkSeedDone(LinkJob &j)
{
	j.spotsMade = false;
	j.spots.clear();
	if (j.lj.has && (j.seedsTried >= 4 || DrOff(536870912)))
	{
		LinkJobFinish(j);
		return;
	}
	if (++j.seed < int(j.seeds.size()))
		return;
	// (first with room either side of the arc, then - none - without; drtest2 4 off)
	if (++j.pass < 2 && !j.lj.has)
	{
		j.seed = 0;
		j.seedsTried = 0;
		j.looked.clear();
		return;
	}
	LinkJobFinish(j);
}

// One piece of a link's edge search - its seeds, a seed's takeoff spots, one way out of a spot, or one pace along it; the same
// search, in the same order, the whole one ran
static void LinkJobPiece(LinkJob &j)
{
	const CNavArea *A = j.A, *B = j.B;
	if (j.stage == 0)
	{
		// (from the area's middle, its corners and its edges' middles, a little way in; the nearest to the far area first)
		const Extent *e = A->GetExtent();
		float in = 12.0f;
		float xs[3] = { e->lo.x + in, 0.5f * (e->lo.x + e->hi.x), e->hi.x - in }, ys[3] = { e->lo.y + in, 0.5f * (e->lo.y + e->hi.y), e->hi.y - in };
		for (float x : xs)
			for (float y : ys)
			{
				Vector q(x, y, 0.0f);
				q.z = A->GetZ(&q);
				j.seeds.push_back(q);
			}
		// (and every 8 units across it where a body stands, when something stands in part of it - deathrun_death's resting crusher 2
		// fills most of the ledge's last area, every seed above was inside it; only its free end is a takeoff; drtest2 2 off)
		if (!Dr2Off(2))
		{
			auto inSolid = [](const Vector &q) -> bool {
				TraceResult st;
				Vector at(q.x, q.y, q.z + HalfHumanHeight + 1.0f);
				UTIL_TraceHull(at, at, ignore_monsters, human_hull, nullptr, &st);
				return st.fStartSolid || st.fAllSolid;
			};
			bool blocked = false;
			for (const Vector &q : j.seeds)
				blocked = blocked || inSolid(q);
			if (blocked)
			{
				j.seeds.erase(std::remove_if(j.seeds.begin(), j.seeds.end(), inSolid), j.seeds.end());
				for (float x = e->lo.x + 4.0f; x <= e->hi.x - 4.0f + 0.01f; x += 8.0f)
					for (float y = e->lo.y + 4.0f; y <= e->hi.y - 4.0f + 0.01f; y += 8.0f)
					{
						Vector q(x, y, 0.0f);
						q.z = A->GetZ(&q);
						if (!inSolid(q))
							j.seeds.push_back(q);
					}
			}
		}
		Vector bc = *B->GetCenter();
		std::sort(j.seeds.begin(), j.seeds.end(), [&](const Vector &a, const Vector &b) { return (a - bc).Make2D().LengthSquared() < (b - bc).Make2D().LengthSquared(); });
		// (no more than the nine it always had, nearest first: the 8-unit seeds of a big area part blocked by a door ran the edge search
		// hundreds of times in one frame - jigsaw2's server stalled at its first door and runners stood still)
		if (j.seeds.size() > 9)
			j.seeds.resize(9);
		j.pass = Dr2Off(4) ? 1 : 0;
		j.seed = 0;
		j.seedsTried = 0;
		j.stage = 1;
		if (j.seeds.empty())
			LinkJobFinish(j);
		return;
	}
	if (j.stage != 1)
		return;
	s_lipReach = !DrOff(268435456);
	s_arcPad = j.pass == 0 ? 6.0f : 0.0f;
	if (!j.spotsMade)
	{
		// (a seed: its takeoff spots - out each of 16 ways to where the floor ends, the body's middle still on it, up to four steps,
		// and from 14 past that, the body's side still on it; in play also from 17, the side just on the lip)
		const Vector &q = j.seeds[j.seed];
		float gz;
		Vector gn;
		if (!GroundBelow(q + Vector(0, 0, 24.0f), 24.0f + StepHeight, &gz, &gn))
		{
			s_lipReach = false;
			s_arcPad = 0.0f;
			if (++j.seed >= int(j.seeds.size()))
			{
				j.seed--;
				LinkSeedDone(j);
			}
			return;
		}
		j.seedsTried++;
		Vector p0(q.x, q.y, gz);
		for (int i = 0; i < 16; i++)
		{
			float a = float(i) * float(M_PI) / 8.0f;
			Vector2D u(cosf(a), sinf(a));
			float last = 0.0f, lz = p0.z;
			for (float k = 4.0f; k <= 4.0f * GenerationStepSize; k += 4.0f)
			{
				float z;
				Vector n;
				Vector qq(p0.x + u.x * k, p0.y + u.y * k, p0.z + 24.0f);
				if (!GroundBelow(qq, 24.0f + StepHeight, &z, &n) || n.z < 0.7f || Q_fabs(z - p0.z) > StepHeight || DeadlyAt(s_learnHurts, Vector(qq.x, qq.y, z)))
					break;
				last = k;
				lz = z;
			}
			unsigned int dirs = 0;
			for (int jj = 0; jj < 32; jj++)
			{
				float b = float(jj) * float(M_PI) / 16.0f;
				if (cosf(b) * u.x + sinf(b) * u.y >= 0.0f)
					dirs |= 1u << jj;
			}
			for (int over = 0; over < (s_lipReach ? 3 : 2); over++)
			{
				float out = over == 0 ? 0.0f : (over == 1 ? 14.0f : 17.0f);
				Vector t(p0.x + u.x * (last + out), p0.y + u.y * (last + out), lz);
				bool had = false;
				for (LinkSpot &sp : j.spots)
					if ((sp.t - t).Make2D().IsLengthLessThan(2.0f))
					{
						sp.dirs |= dirs;
						had = true;
					}
				if (!had)
					j.spots.push_back(LinkSpot{ t, dirs });
			}
		}
		// (Death Race: a spot another seed's walk out already gave, the ways out of it already looked along not again - the same spot, way
		// and pace come to the same jump; seaside's many small areas had its edge searches at 5-10 s of the server's time, runners "sizing up
		// the jump" 15 s at a time, W1)
		if (LsDraceOn() && !Dr3Off(8388608))
		{
			std::vector<LinkSpot> fresh;
			for (LinkSpot sp : j.spots)
			{
				bool seen = false;
				for (LinkSpot &lk : j.looked)
					if ((lk.t - sp.t).Make2D().IsLengthLessThan(2.0f) && Q_fabs(lk.t.z - sp.t.z) < 1.0f)
					{
						unsigned int had = lk.dirs;
						lk.dirs |= sp.dirs;
						sp.dirs &= ~had;
						seen = true;
						break;
					}
				if (!seen)
					j.looked.push_back(sp);
				if (sp.dirs)
					fresh.push_back(sp);
			}
			j.spots.swap(fresh);
		}
		j.spotsMade = true;
		j.spot = 0;
		j.dir = 0;
		j.pace = -1;
		s_lipReach = false;
		s_arcPad = 0.0f;
		return;
	}
	// (the next way out to look along)
	while (j.spot < int(j.spots.size()))
	{
		const LinkSpot &sp = j.spots[j.spot];
		if (j.dir >= 32 || (j.dir == 0 && j.pace < 0 && UTIL_PointContents(sp.t + Vector(0, 0, HalfHumanHeight)) == CONTENTS_SOLID))
		{
			j.spot++;
			j.dir = 0;
			j.pace = -1;
			continue;
		}
		if (j.pace < 0 && !(sp.dirs & (1u << j.dir)))
		{
			j.dir++;
			continue;
		}
		break;
	}
	if (j.spot >= int(j.spots.size()))
	{
		s_lipReach = false;
		s_arcPad = 0.0f;
		LinkSeedDone(j);
		return;
	}
	const LinkSpot &sp = j.spots[j.spot];
	float b = float(j.dir) * float(M_PI) / 16.0f;
	Vector2D d(cosf(b), sinf(b));
	if (j.pace < 0)
	{
		// (Death Race: a way whose jumps can't come down on the far area or within 40 of it - the landings looked at lie 24-225 along it:
		// on, unlooked; most of the 32 ways out of a spot point away from it; drtest3 8388608 off, with the spots below)
		if (LsDraceOn() && !Dr3Off(8388608))
		{
			const Extent *eb = B->GetExtent();
			bool near = false;
			for (float L = 24.0f; L <= 9.0f * GenerationStepSize + 8.1f && !near; L += 8.0f)
			{
				float px = sp.t.x + d.x * L, py = sp.t.y + d.y * L;
				float ox = Q_max(0.0f, Q_max(eb->lo.x - px, px - eb->hi.x)), oy = Q_max(0.0f, Q_max(eb->lo.y - py, py - eb->hi.y));
				near = ox * ox + oy * oy < 48.0f * 48.0f;
			}
			if (!near)
			{
				j.dir++;
				s_lipReach = false;
				s_arcPad = 0.0f;
				return;
			}
		}
		// (a way with no landing along it at all: on; else its run-up, then the paces)
		if (!AnyLandingAlong(sp.t, d))
			j.dir++;
		else
		{
			s_takeoffExact = true;
			j.runup = RunupBehind(sp.t, d);
			s_takeoffExact = false;
			j.pace = 0;
		}
		s_lipReach = false;
		s_arcPad = 0.0f;
		return;
	}
	// (one pace along it, and past a nearer landing it doesn't want on along the same line; drtest 134217728 off)
	const int paces = int(sizeof(s_jumpPaces) / sizeof(s_jumpPaces[0])) + (s_lipReach ? 1 : 0);
	float pace = j.pace < int(sizeof(s_jumpPaces) / sizeof(s_jumpPaces[0])) ? s_jumpPaces[j.pace] : 250.0f;
	Vector land, n;
	s_jumpSpeed = pace;
	s_takeoffExact = true;
	bool ok = GapJumpVec(sp.t, d, j.runup, &land, &n, false);
	for (int further = 0; ok && !LinkAccept(j, land) && further < 24 && !DrOff(134217728); further++)
	{
		s_gapMinL = DotProduct((land - sp.t).Make2D(), d) + 8.0f;
		ok = GapJumpVec(sp.t, d, j.runup, &land, &n, false);
	}
	s_gapMinL = 0.0f;
	s_jumpSpeed = 0.0f;
	s_takeoffExact = false;
	bool tuck = s_gapDuck;
	s_lipReach = false;
	s_arcPad = 0.0f;
	if (ok && LinkAccept(j, land))
	{
		// (the shortest of them all, not the first found: the most room for a miss - starwars' dip is crossed stone to stone at its
		// narrowest, 140 there, 190 the first one found further along; drtest 536870912 off)
		float len = (land - sp.t).Make2D().Length();
		if (!j.lj.has || len < (j.lj.land - j.lj.takeoff).Make2D().Length())
		{
			j.lj.has = true;
			j.lj.takeoff = sp.t;
			j.lj.land = land;
			j.lj.d = d;
			j.lj.pace = pace;
			j.lj.tuck = tuck;
			if (DrOff(536870912))
			{
				LinkSeedDone(j);
				return;
			}
		}
		j.dir++;
		j.pace = -1;
		return;
	}
	if (++j.pace >= paces)
	{
		j.dir++;
		j.pace = -1;
	}
}

// The runtime's jump for a gap link: the areas' own if it's made at any pace (null), else the edge search's - worked out ahead, or
// asked for now and *pending set till LsDrLinkStep has it (the runner holds short of it meanwhile, *waited says how long)
static const LinkJump *LsDrLinkJump(const CNavArea *A, const CNavArea *B, const Vector &takeoff, const Vector2D &d, const std::vector<Box> &hurts, bool *pending = nullptr, float *waited = nullptr)
{
	LinkCacheFresh();
	if (pending)
		*pending = false;
	if (const LinkJump *l = FindLink(s_linkJumps, A->GetID(), B->GetID()))
	{
		if (!(l->retryAt > 0.0f && gpGlobals->time > l->retryAt))
			return l->has ? l : nullptr;
		// (a "none" found while a door by it was shut: looked at again)
		auto same = [&](const LinkJump &x) { return x.from == A->GetID() && x.to == B->GetID(); };
		s_linkJumps.erase(std::remove_if(s_linkJumps.begin(), s_linkJumps.end(), same), s_linkJumps.end());
		s_edgeDone.erase(std::remove_if(s_edgeDone.begin(), s_edgeDone.end(), same), s_edgeDone.end());
	}
	s_learnHurts = hurts;
	LinkJump lj;
	lj.from = A->GetID();
	lj.to = B->GetID();
	lj.has = false;
	lj.pace = 0.0f;
	lj.tuck = false;
	float paceMade = 0.0f;
	if (LinkOwnJump(A, B, takeoff, d, &paceMade) || s_linkJumps.size() >= 512)
	{
		if (s_linkSay)
			CONSOLE_ECHO("  the areas' own jump%s (pace %.0f)\n", s_linkJumps.size() >= 512 ? " (512 links known: no more searched)" : " is made", paceMade);
		s_linkJumps.push_back(lj);
		return nullptr;
	}
	if (const LinkJump *e = FindLink(s_edgeDone, A->GetID(), B->GetID()))
	{
		s_linkJumps.push_back(*e);
		return s_linkJumps.back().has ? &s_linkJumps.back() : nullptr;
	}
	LinkJob *job = FindJob(A->GetID(), B->GetID());
	if (!job)
		job = &NewJob(A, B);
	if (!job->wanted)
	{
		job->wanted = true;
		job->wantedAt = gpGlobals->time;
	}
	if (pending)
		*pending = true;
	if (waited)
		*waited = gpGlobals->time - job->wantedAt;
	return nullptr;
}

} // namespace LsDr

// (doors where a round's restart sends them - every round from the first one on starts with each func_door back at its first
// position; the learner runs at map load, before any restart: deathrun_death's pit platforms stood 122 up there, where nobody
// ever sees them, and the course stopped at the pit's edge. Put back when the learning's done)
// (by handle: a door removed meanwhile - or a new map's entities - is never touched through a stale pointer)
static std::vector<std::pair<EntityHandle<CBaseEntity>, Vector>> s_learnDoorsMoved;
static void LearnDoorsBack();
// (kept at rest through the whole learning, not only set there at its start: the learning bot, walked through every spot,
// sets things off - deathrun_death's pit platforms rose to their crushing height partway through, the learner looked across
// the pit with them up and the course stopped at its edge)
static void LearnDoorsKeep(bool first)
{
	int kept = 0;
	for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_door")) != nullptr;)
	{
		CBaseToggle *pT = static_cast<CBaseToggle *>(pEnt);
		if (first && LsDr::LearnWatch((pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f))
			CONSOLE_ECHO("learn door '%s' box %.0f %.0f %.0f .. %.0f %.0f %.0f origin z %.0f pos1 z %.0f pos2 z %.0f vel %.0f state %d\n", STRING(pEnt->pev->targetname),
				pEnt->pev->absmin.x, pEnt->pev->absmin.y, pEnt->pev->absmin.z, pEnt->pev->absmax.x, pEnt->pev->absmax.y, pEnt->pev->absmax.z,
				pEnt->pev->origin.z, pT->m_vecPosition1.z, pT->m_vecPosition2.z, pEnt->pev->velocity.Length(), pT->m_toggle_state);
		if ((pEnt->pev->origin - pT->m_vecPosition1).IsLengthLessThan(1.0f) && pEnt->pev->velocity.IsLengthLessThan(1.0f))
			continue;
		bool known = false;
		for (auto &m : s_learnDoorsMoved)
			if ((CBaseEntity *)m.first == pEnt)
				known = true;
		// (the place to put it back: where it stood still when first found; one found moving is left at rest after)
		if (!known)
			s_learnDoorsMoved.push_back(std::make_pair(EntityHandle<CBaseEntity>(pEnt), pEnt->pev->velocity.IsLengthLessThan(1.0f) ? pEnt->pev->origin : pT->m_vecPosition1));
		pEnt->pev->velocity = g_vecZero;
		pEnt->pev->nextthink = 0.0f;	// (its move stopped: it doesn't carry on to the far end)
		pT->m_toggle_state = TS_AT_BOTTOM;
		UTIL_SetOrigin(pEnt->pev, pT->m_vecPosition1);
		kept++;
	}
	if (kept && (first || cv_bot_ls_trace.value > 0.0f))
		CONSOLE_ECHO("Loner-Strike: course learning: %d doors kept where a round starts them\n", kept);
}

static void LearnDoorsToRest()
{
	LearnDoorsBack();	// (a learning before that never finished: its doors back first)
	LearnDoorsKeep(true);
}

static void LearnDoorsBack()
{
	for (auto &m : s_learnDoorsMoved)
	{
		CBaseEntity *pEnt = m.first;
		if (pEnt && !(pEnt->pev->flags & FL_KILLME) && FClassnameIs(pEnt->pev, "func_door") && pEnt->pev->velocity.IsLengthLessThan(1.0f))
			UTIL_SetOrigin(pEnt->pev, m.second);
	}
	s_learnDoorsMoved.clear();
}

static float s_learnTestBackAt = 0.0f;	// (ls_dr learntest 1: when to put the doors back)
void LsDrLearnTestStep()
{
	if (s_learnTestBackAt > 0.0f && gpGlobals->time >= s_learnTestBackAt)
	{
		s_learnTestBackAt = 0.0f;
		size_t n = s_learnDoorsMoved.size();
		LearnDoorsBack();
		CONSOLE_ECHO("ls_dr learntest: %d doors put back (the removed one skipped)\n", int(n));
	}
}

// A new map: a learning cut off by it leaves nothing to put back (its doors went with the old map)
void LsDrLearnForget()
{
	s_learnDoorsMoved.clear();
	s_lsCourseLearning = false;
	s_learnTestBackAt = 0.0f;
}

void LsCourseLearnStart()
{
	using namespace LsDr;
	s_learnLinks.clear();
	s_scanned.clear();
	s_scannedSlant.clear();
	s_scannedEdge.clear();
	s_edgeSeeds = s_edgeScans = 0;
	s_teleSeeded.clear();
	s_pushSeeded.clear();
	s_ioSeeded.clear();
	s_gapSeeds = s_teleSeeds = s_slideSeeds = s_bodySeeds = 0;
	s_slid.clear();
	s_bodyDone = false;
	s_body.clear();
	s_bodyAt = 0;
	s_lsCourseLearning = LsNavCourse();
	if (s_lsCourseLearning && LsDrMapName())
		LearnDoorsToRest();
	s_draceSeedAt = 0;
	s_draceSeeds = 0;
	if (s_lsCourseLearning)
	{
		DeadlyHurts(s_learnHurts);
		LsDraceLearnStart();	// (Death Race: the crates - cs_bot_ls_deathrace.cpp)
	}
	// (the gates the map opens - a door a button opens, a wall a trigger breaks, a wall that toggles away - opened
	// for the learning, so the floor past them is learned too: ze_nuke_v1's lower world lies past a wall its button
	// breaks, and was never learned. Not floors that break (slabs): their hole would be learned for the floor)
	if (s_lsCourseLearning)
	{
		int opened = 0;
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_breakable")) != nullptr;)
		{
			Vector sz = pEnt->pev->absmax - pEnt->pev->absmin;
			if (pEnt->pev->solid == SOLID_NOT || Q_min(sz.x, sz.y) > sz.z || LsDraceDeathEnt(pEnt->pev))
				continue;
			// (nor a block whose top is a floor along with the floor beside it - a walkway's piece, however deep it goes:
			// jigsaw2's second walkway floor is a breakable block 192 tall, broken for the learning, and the walkway was learned
			// with a hole in it)
			{
				const Vector &lo = pEnt->pev->absmin, &hi = pEnt->pev->absmax;
				Vector mid = (lo + hi) * 0.5f;
				Vector side[4] = { Vector(lo.x - 16.0f, mid.y, hi.z + 24.0f), Vector(hi.x + 16.0f, mid.y, hi.z + 24.0f),
					Vector(mid.x, lo.y - 16.0f, hi.z + 24.0f), Vector(mid.x, hi.y + 16.0f, hi.z + 24.0f) };
				bool floorTop = false;
				for (const Vector &q : side)
				{
					float gz;
					Vector gn;
					if (GroundBelow(q, 48.0f, &gz, &gn) && gn.z >= 0.7f && Q_fabs(gz - hi.z) <= StepHeight)
						floorTop = true;
				}
				if (floorTop)
					continue;
			}
			pEnt->Use(nullptr, nullptr, USE_TOGGLE, 0.0f);
			if (pEnt->pev->solid != SOLID_NOT && pEnt->pev->takedamage != DAMAGE_NO)
				pEnt->TakeDamage(VARS(INDEXENT(0)), VARS(INDEXENT(0)), 100000.0f, DMG_GENERIC);
			opened++;
		}
		for (const char *cls : { "func_door", "func_door_rotating" })
			for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
				if (!FStringNull(pEnt->pev->targetname))
				{
					// (not a floor that drops away when the map sends it - a door that opens downward, its top stood on:
					// jigsaw2's walkway is eight of them, let fall one after another once the round starts; opened for the
					// learning, the walkway was learned as holes and the course stopped on it)
					CBaseToggle *pT = static_cast<CBaseToggle *>(pEnt);
					Vector mv = pT->m_vecPosition2 - pT->m_vecPosition1;
					if (FClassnameIs(pEnt->pev, "func_door") && mv.z < 0.0f && -mv.z > 0.7f * mv.Length())
						continue;
					static_cast<CBaseToggle *>(pEnt)->m_flWait = -1.0f;	// (stays open while it learns)
					pEnt->Use(nullptr, nullptr, USE_ON, 0.0f);
					opened++;
				}
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_wall_toggle")) != nullptr;)
			if (pEnt->pev->solid != SOLID_NOT)
			{
				pEnt->Use(nullptr, nullptr, USE_OFF, 0.0f);
				opened++;
			}
		// (a crusher the map sends - a named train that kills what it rolls into - out of the way where it waits: dojo's log
		// rests across the far end of its strips until the terrorist rolls it, and the floor under it was never learned)
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_train")) != nullptr;)
			if (!FStringNull(pEnt->pev->targetname) && pEnt->pev->dmg >= 100.0f && pEnt->pev->solid != SOLID_NOT
				&& pEnt->pev->velocity.IsLengthLessThan(1.0f) && !LsCrusherReturns(pEnt))
			{
				pEnt->pev->solid = SOLID_NOT;
				UTIL_SetOrigin(pEnt->pev, pEnt->pev->origin);
				opened++;
			}
		if (opened)
			CONSOLE_ECHO("Loner-Strike nav learning: %d gates the map opens opened first\n", opened);
	}
}

// The search ran out: more to learn past a gap a running jump clears, or where a teleport goes
CNavNode *LsCourseSeedSearch()
{
	using namespace LsDr;
	if (!LsNavCourse())
		return nullptr;
	if (LsDrMapName())
		LearnDoorsKeep(false);

	// where each trigger_teleport sends you (once each)
	CBaseEntity *pTele = nullptr;
	while ((pTele = UTIL_FindEntityByClassname(pTele, "trigger_teleport")) != nullptr)
	{
		int idx = pTele->entindex();
		if (std::find(s_teleSeeded.begin(), s_teleSeeded.end(), idx) != s_teleSeeded.end())
			continue;
		s_teleSeeded.push_back(idx);
		if (FStringNull(pTele->pev->target))
			continue;
		CBaseEntity *pDest = UTIL_FindEntityByTargetname(nullptr, STRING(pTele->pev->target));
		if (!pDest)
			continue;
		Vector pos = pDest->pev->origin;
		pos.x = floorf(pos.x / GenerationStepSize + 0.5f) * GenerationStepSize;
		pos.y = floorf(pos.y / GenerationStepSize + 0.5f) * GenerationStepSize;
		float gz;
		Vector n;
		if (!GroundBelow(pos + Vector(0, 0, 8.0f), 400.0f, &gz, &n) || n.z < 0.7f)
			continue;
		pos.z = gz;
		if (CNavNode::GetNode(&pos) || TheNavAreaGrid.GetNavArea(&pos, HumanHeight))
			continue;
		s_teleSeeds++;
		return new CNavNode(&pos, &n, nullptr);
	}

	// (and where a teleport can be rewired to send you - deathrun_starwars' next stage is behind one that points
	// nowhere at the start)
	for (CBaseEntity *pC = nullptr; (pC = UTIL_FindEntityByClassname(pC, "trigger_changetarget")) != nullptr;)
	{
		int idx = 100000 + pC->entindex();
		if (std::find(s_teleSeeded.begin(), s_teleSeeded.end(), idx) != s_teleSeeded.end())
			continue;
		s_teleSeeded.push_back(idx);
		if (FStringNull(pC->pev->target))
			continue;
		CBaseEntity *pT = UTIL_FindEntityByTargetname(nullptr, STRING(pC->pev->target));
		string_t nt = string_t(QString::qstring_t(static_cast<CTriggerChangeTarget *>(pC)->LsNewTarget()));
		if (!pT || !FClassnameIs(pT->pev, "trigger_teleport") || FStringNull(nt))
			continue;
		CBaseEntity *pDest = UTIL_FindEntityByTargetname(nullptr, STRING(nt));
		if (!pDest)
			continue;
		Vector pos = pDest->pev->origin;
		pos.x = floorf(pos.x / GenerationStepSize + 0.5f) * GenerationStepSize;
		pos.y = floorf(pos.y / GenerationStepSize + 0.5f) * GenerationStepSize;
		float gz;
		Vector n;
		if (!GroundBelow(pos + Vector(0, 0, 8.0f), 400.0f, &gz, &n) || n.z < 0.7f)
			continue;
		pos.z = gz;
		if (CNavNode::GetNode(&pos) || TheNavAreaGrid.GetNavArea(&pos, HumanHeight))
			continue;
		s_teleSeeds++;
		return new CNavNode(&pos, &n, nullptr);
	}

	// (Death Race: where each push sends you - a launch pad's landing, the floor a push throws you onto - once each)
	if (LsDraceMap())
	{
		for (CBaseEntity *pPush = nullptr; (pPush = UTIL_FindEntityByClassname(pPush, "trigger_push")) != nullptr;)
		{
			int idx = pPush->entindex();
			if (std::find(s_pushSeeded.begin(), s_pushSeeded.end(), idx) != s_pushSeeded.end())
				continue;
			s_pushSeeded.push_back(idx);
			Vector c = (pPush->pev->absmin + pPush->pev->absmax) * 0.5f, land;
			float gz;
			Vector n;
			if (!GroundBelow(Vector(c.x, c.y, pPush->pev->absmax.z), pPush->pev->absmax.z - pPush->pev->absmin.z + 120.0f, &gz, &n))
				continue;
			if (!PushFlight(pPush, Vector(c.x, c.y, gz), &land))
				continue;
			Vector pos(floorf(land.x / GenerationStepSize + 0.5f) * GenerationStepSize, floorf(land.y / GenerationStepSize + 0.5f) * GenerationStepSize, land.z);
			if (!GroundBelow(pos + Vector(0, 0, 30.0f), 80.0f, &gz, &n) || n.z < 0.7f)
				continue;
			pos.z = gz;
			if (DeadlyAt(s_learnHurts, pos) || LsDraceNoNode(pos) || CNavNode::GetNode(&pos) || TheNavAreaGrid.GetNavArea(&pos, HumanHeight))
				continue;
			s_teleSeeds++;
			return new CNavNode(&pos, &n, nullptr);
		}
	}

	// (Death Race: the floor at the top of each ladder - calle's ladder climbs onto a plank the nav's walk never got onto,
	// so the ladder had no top and the course stopped at its foot - once each)
	if (LsDraceMap())
	{
		for (CBaseEntity *pL = nullptr; (pL = UTIL_FindEntityByClassname(pL, "func_ladder")) != nullptr;)
		{
			int idx = 200000 + pL->entindex();
			if (std::find(s_pushSeeded.begin(), s_pushSeeded.end(), idx) != s_pushSeeded.end())
				continue;
			s_pushSeeded.push_back(idx);
			Vector lo = pL->pev->absmin, hi = pL->pev->absmax, c = (lo + hi) * 0.5f;
			// (off its top every way - calle's ladder ends below the end of the plank, not in front of it; and off its foot: calle's
			// plank ladder goes down onto a bridge the walk never got along, its hatch to the channel with no floor learned round it)
			for (float o = 16.0f; o <= 48.0f; o += 8.0f)
			{
				CNavNode *made = nullptr;
				for (int way = 0; way < 8 && !made; way++)
				{
					bool foot = way >= 4;
					Vector q = c;
					(way % 4 < 2 ? q.x : q.y) += (way % 2 ? -1.0f : 1.0f) * (o + 0.5f * (way % 4 < 2 ? hi.x - lo.x : hi.y - lo.y));
					q.z = (foot ? lo.z : hi.z) + 40.0f;
					float gz;
					Vector n;
					if (!GroundBelow(q, 100.0f, &gz, &n) || n.z < 0.7f || gz < (foot ? lo.z : hi.z) - 40.0f)
						continue;
					Vector pos(floorf(q.x / GenerationStepSize + 0.5f) * GenerationStepSize, floorf(q.y / GenerationStepSize + 0.5f) * GenerationStepSize, gz);
					if (!GroundBelow(pos + Vector(0, 0, 30.0f), 60.0f, &gz, &n) || n.z < 0.7f)
						pos = Vector(q.x, q.y, gz);
					else
						pos.z = gz;
					TraceResult tr;
					Vector body(pos.x, pos.y, pos.z + HalfHumanHeight + 2.0f);
					UTIL_TraceHull(body, body, ignore_monsters, human_hull, nullptr, &tr);
					if (tr.fStartSolid || DeadlyAt(s_learnHurts, pos) || LsDraceNoNode(pos) || CNavNode::GetNode(&pos) || TheNavAreaGrid.GetNavArea(&pos, HumanHeight))
						continue;
					made = new CNavNode(&pos, &n, nullptr);
				}
				if (made)
				{
					s_teleSeeds++;
					return made;
				}
			}
		}
	}

	// (Death Race: the floor beside each place a lift stops - jailbreak_b2's elevator, a func_door, takes the runners 424 down
	// to the walkway over the finish channel; the walk was never down there, and the nav had no floor round the channel's way
	// in - once each)
	if (LsDraceMap())
	{
		const char *liftClasses[] = { "func_door", "func_plat" };
		for (const char *cls : liftClasses)
			for (CBaseEntity *pE = nullptr; (pE = UTIL_FindEntityByClassname(pE, cls)) != nullptr;)
			{
				int idx = 300000 + pE->entindex();
				if (std::find(s_pushSeeded.begin(), s_pushSeeded.end(), idx) != s_pushSeeded.end())
					continue;
				s_pushSeeded.push_back(idx);
				CBaseToggle *pT = static_cast<CBaseToggle *>(pE);
				Vector size = pE->pev->absmax - pE->pev->absmin, move = pT->m_vecPosition2 - pT->m_vecPosition1;
				// (a flat floor that moves mostly up and down, as the ride code reads a lift)
				if (size.z > 24.0f || size.x < 64.0f || size.y < 64.0f || Q_fabs(move.z) < 64.0f || move.Make2D().Length() > Q_fabs(move.z) * 0.25f)
					continue;
				for (int stop = 0; stop < 2; stop++)
				{
					Vector shift = (stop ? pT->m_vecPosition2 : pT->m_vecPosition1) - pE->pev->origin;
					Vector lo = pE->pev->absmin + shift, hi = pE->pev->absmax + shift, c = (lo + hi) * 0.5f;
					for (int way = 0; way < 4; way++)
						for (float o = 24.0f; o <= 64.0f; o += 20.0f)
						{
							Vector q = c;
							(way < 2 ? q.x : q.y) += (way % 2 ? -1.0f : 1.0f) * (o + 0.5f * (way < 2 ? size.x : size.y));
							q.z = hi.z + 30.0f;
							float gz;
							Vector n;
							if (!GroundBelow(q, 70.0f, &gz, &n) || n.z < 0.7f || Q_fabs(gz - hi.z) > 20.0f)
								continue;
							Vector pos(floorf(q.x / GenerationStepSize + 0.5f) * GenerationStepSize, floorf(q.y / GenerationStepSize + 0.5f) * GenerationStepSize, gz);
							if (!GroundBelow(pos + Vector(0, 0, 30.0f), 60.0f, &gz, &n) || n.z < 0.7f)
								continue;
							pos.z = gz;
							TraceResult tr;
							Vector body(pos.x, pos.y, pos.z + HalfHumanHeight + 2.0f);
							UTIL_TraceHull(body, body, ignore_monsters, human_hull, nullptr, &tr);
							if (tr.fStartSolid || DeadlyAt(s_learnHurts, pos) || LsDraceNoNode(pos) || CNavNode::GetNode(&pos) || TheNavAreaGrid.GetNavArea(&pos, HumanHeight))
								continue;
							s_teleSeeds++;
							// (the rest of this lift's spots on the next calls: not marked seeded till they're all looked at)
							s_pushSeeded.pop_back();
							return new CNavNode(&pos, &n, nullptr);
						}
				}
			}
	}

	// (the map I/O on: every place a teleport can be rewired to send you, as well)
	if (CNavNode *pIo = LsIoSeedSearch(s_ioSeeded))
	{
		s_teleSeeds++;
		return pIo;
	}

	// down a slope too steep to stand on: off an edge onto one, a player slides to where it levels out (a
	// canyon side, a chute, a bank into water - ze_jurassicpark4's spawn is left down one): where that lands,
	// lower, on floor or in water, is learned too and linked from the edge, one way
	for (CNavNode *node = CNavNode::GetFirst(); node; node = node->GetNext())
	{
		unsigned int id = node->GetID();
		if (id >= s_slid.size())
			s_slid.resize(id + 1024, 0);
		if (s_slid[id] == 0x0f)
			continue;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			if (s_slid[id] & (1 << dir))
				continue;
			s_slid[id] |= (1 << dir);
			if (node->GetConnectedNode((NavDirType)dir))
				continue;
			Vector2D dv;
			DirectionToVector2D((NavDirType)dir, &dv);
			const Vector *at = node->GetPosition();
			if (DeadlyAt(s_learnHurts, *at))
				continue;
			// (the next step that way: a steep slope going down, not a wall)
			Vector p(at->x + dv.x * GenerationStepSize, at->y + dv.y * GenerationStepSize, at->z + StepHeight);
			TraceResult tr;
			UTIL_TraceHull(Vector(at->x, at->y, at->z + HalfHumanHeight + 2.0f), Vector(p.x, p.y, at->z + HalfHumanHeight + 2.0f), ignore_monsters, human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.flFraction < 1.0f)
				continue;
			float gz;
			Vector n;
			if (!GroundBelow(p, 2000.0f, &gz, &n) || n.z >= 0.7f || gz > at->z - StepHeight)
				continue;
			// (down it, 16 units at a time, till the ground levels out)
			bool landed = false;
			for (int k = 0; k < 80; k++)
			{
				p.x += dv.x * 16.0f;
				p.y += dv.y * 16.0f;
				p.z = gz + StepHeight;
				float g2;
				Vector n2;
				if (!GroundBelow(p, 400.0f, &g2, &n2) || g2 > gz + 4.0f)
					break;	// (a wall, or up again: no landing this way)
				gz = g2;
				if (n2.z >= 0.7f)
				{
					n = n2;
					landed = true;
					break;
				}
			}
			if (!landed)
				continue;
			Vector land(floorf(p.x / GenerationStepSize + 0.5f) * GenerationStepSize, floorf(p.y / GenerationStepSize + 0.5f) * GenerationStepSize, gz);
			float lz;
			Vector ln;
			if (!GroundBelow(Vector(land.x, land.y, gz + StepHeight), 2.0f * StepHeight, &lz, &ln) || ln.z < 0.7f)
				continue;
			land.z = lz;
			bool water = POINT_CONTENTS(land + Vector(0, 0, 8)) == CONTENTS_WATER;
			if ((at->z - land.z > LsNavDrop() && !water) || DeadlyAt(s_learnHurts, land))
				continue;
			Link link;
			link.from = *at;
			link.to = land;
			link.dir = dir;
			if (CNavNode::GetNode(&land) || TheNavAreaGrid.GetNavArea(&land, HumanHeight))
			{
				s_learnLinks.push_back(link);
				continue;
			}
			s_learnLinks.push_back(link);
			s_slideSeeds++;
			return new CNavNode(&land, &ln, nullptr);
		}
	}

	// across gaps: every node with no way on (or a big step down) one way gets a look across
	for (CNavNode *node = CNavNode::GetFirst(); node; node = node->GetNext())
	{
		unsigned int id = node->GetID();
		if (id >= s_scanned.size())
			s_scanned.resize(id + 1024, 0);
		if (s_scanned[id] == 0x0f && id < s_scannedSlant.size() && s_scannedSlant[id] == 0x0fffffff && (DrOff(4096) || (id < s_scannedEdge.size() && s_scannedEdge[id])))
			continue;
		// (and the four slants from a corner with no way on either side of it: deathrun_death's way past its pit platforms is a
		// jump off the second one's corner onto a block off to the side - looked at only straight ahead, the course ended there)
		auto noWay = [&](int dir) -> bool {
			const CNavNode *a = node->GetConnectedNode((NavDirType)dir);
			return !a || a->GetPosition()->z <= node->GetPosition()->z - 60.0f || DeadlyAt(s_learnHurts, *a->GetPosition());
		};
		if (id >= s_scannedSlant.size())
			s_scannedSlant.resize(id + 1024, 0);
		// (a node with no way on two or more ways - a small platform's corner - looks every 11.25 degrees, others every 22.5: a small
		// block off to the side is missed between the coarser slants - deathrun_death's past its second pit platform was)
		int noWays = 0;
		for (int dd = 0; dd < NUM_DIRECTIONS; dd++)
			noWays += noWay(dd) ? 1 : 0;
		for (int slant = 0; slant < 28; slant++)
		{
			// (every 11.25 degrees but the four straight ways: 1-7 between east and south, 9-15, 17-23, 25-31)
			int step = slant + 1 + slant / 7;
			if (noWays < 2 && (step & 1))
				continue;	// (the finer ones only from a corner)
			unsigned int bit = 1u << slant;
			if (s_scannedSlant[id] & bit)
				continue;
			s_scannedSlant[id] |= bit;
			float ang = float(step) * float(M_PI) / 16.0f;	// (0 = east, +y = south)
			Vector2D d(cosf(ang), sinf(ang));
			// (the straight way it leans most toward has no way on)
			int dom = Q_fabs(d.x) >= Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
			if (!noWay(dom) || DeadlyAt(s_learnHurts, *node->GetPosition()))
				continue;
			// (drtest 262144: only from a corner - no way on both straight ways the slant lies between)
			if (DrOff(262144) && (!noWay(d.x > 0 ? EAST : WEST) || !noWay(d.y > 0 ? SOUTH : NORTH)))
				continue;
			const Vector &p = *node->GetPosition();
			bool runup = RunupBehind(p, d);
			Vector land, n;
			bool ok = false;
			for (float pace : s_jumpPaces)
			{
				s_jumpSpeed = pace;
				ok = GapJumpVec(p, d, runup, &land, &n, LearnWatch(p));
				s_jumpSpeed = 0.0f;
				if (ok)
					break;
			}
			if (!ok)
				continue;
			Link link;
			link.from = p;
			link.to = land;
			link.dir = dom;
			if (CNavNode::GetNode(&land) || TheNavAreaGrid.GetNavArea(&land, HumanHeight))
			{
				s_learnLinks.push_back(link);
				continue;
			}
			s_learnLinks.push_back(link);
			// (the seed on the walk's grid too, as the straight ones: off it a second grid grows beside the first)
			if (!DrOff(65536))
			{
				SnapSeed(&land, &n);
				if (CNavNode::GetNode(&land) || TheNavAreaGrid.GetNavArea(&land, HumanHeight))
					continue;
			}
			s_gapSeeds++;
			return new CNavNode(&land, &n, nullptr);
		}
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			if (s_scanned[id] & (1 << dir))
				continue;
			s_scanned[id] |= (1 << dir);
			// (a step onto deadly floor - lava, a hurt pit level with the walkway - is no way on either:
			// on such maps the walkways' edges only ever led into it, and no jump was looked for)
			const CNavNode *adj = node->GetConnectedNode((NavDirType)dir);
			if (LearnWatch(*node->GetPosition()))
				CONSOLE_ECHO("learn node %.0f %.0f %.0f dir %d: next node %s%s\n", node->GetPosition()->x, node->GetPosition()->y, node->GetPosition()->z, dir,
					adj ? "there" : "none", adj && !(adj->GetPosition()->z > node->GetPosition()->z - 60.0f && !DeadlyAt(s_learnHurts, *adj->GetPosition())) ? " (a drop or deadly)" : "");
			if (adj && adj->GetPosition()->z > node->GetPosition()->z - 60.0f && !DeadlyAt(s_learnHurts, *adj->GetPosition()))
				continue;
			if (DeadlyAt(s_learnHurts, *node->GetPosition()))
				continue;
			Vector land, n;
			if (!GapJump(node, dir, &land, &n))
				continue;
			Link link;
			link.from = *node->GetPosition();
			link.to = land;
			link.dir = dir;
			const CNavNode *there = CNavNode::GetNode(&land);
			if (there)
			{
				// (already learned: just the link, unless it's the next node along anyway)
				if (there != adj)
					s_learnLinks.push_back(link);
				continue;
			}
			if (TheNavAreaGrid.GetNavArea(&land, HumanHeight))
				continue;
			s_learnLinks.push_back(link);
			s_gapSeeds++;
			if (!DrOff(65536))
			{
				SnapSeed(&land, &n);
				if (CNavNode::GetNode(&land))
					continue;
			}
			return new CNavNode(&land, &n, nullptr);
		}
		// (small floors - no way on two or more ways: a block, a platform's corner - jumped from their edges every 11.25 degrees,
		// from the very lip: deathrun_death's block past its pit platforms has one node, and the jump on goes off its far corner,
		// past the spinning crusher's foot, onto the ledge - from the node every way fell short or met the crusher)
		// (and at least one of them open - a drop or something deadly, not a wall; at most 3000 small floors a map: crash_egypt's
		// walls and pillars made thousands of corners and its learning ran for many minutes)
		int openWays = 0;
		for (int dd = 0; dd < NUM_DIRECTIONS && noWays >= 2; dd++)
		{
			if (!noWay(dd))
				continue;
			Vector2D u;
			DirectionToVector2D((NavDirType)dd, &u);
			const Vector &np = *node->GetPosition();
			if (UTIL_PointContents(Vector(np.x + u.x * 20.0f, np.y + u.y * 20.0f, np.z + HalfHumanHeight)) != CONTENTS_SOLID)
				openWays++;
		}
		if (noWays >= 2 && openWays >= 1 && s_edgeScans < 3000 && !DeadlyAt(s_learnHurts, *node->GetPosition()) && !DrOff(4096))
		{
			if (id >= s_scannedEdge.size())
				s_scannedEdge.resize(id + 1024, 0);
			if (!s_scannedEdge[id])
			{
				s_edgeScans++;
				const Vector p0 = *node->GetPosition();
				CNavNode *made = nullptr;
				EdgeJumps(p0, [&](const Vector &land) -> bool {
					return (land - p0).Make2D().IsLengthGreaterThan(40.0f);
				}, [&](const EdgeJump &e) -> bool {
					Link link;
					link.from = p0;
					link.to = e.land;
					link.dir = Q_fabs(e.d.x) >= Q_fabs(e.d.y) ? (e.d.x > 0 ? EAST : WEST) : (e.d.y > 0 ? SOUTH : NORTH);
					s_learnLinks.push_back(link);
					Vector seed = e.land, sn = e.n;
					SnapSeed(&seed, &sn);
					if (CNavNode::GetNode(&seed) || TheNavAreaGrid.GetNavArea(&seed, HumanHeight))
						return true;
					s_gapSeeds++;
					s_edgeSeeds++;
					made = new CNavNode(&seed, &sn, nullptr);
					return false;
				}, LearnWatch(p0), true);
				if (made)
					return made;	// (looked at again next time round: more may lie past this one)
				s_scannedEdge[id] = 1;
			}
		}
	}

	// (Death Race: the floor round every death crate, each side - a wall of them with the course past it is learned
	// past it too; LsDrCrateLinks links the two sides, a way once the crates are shot)
	if (LsDraceMap())
	{
		for (; s_draceSeedAt < size_t(LsDraceLearnBoxes()) * 4; s_draceSeedAt++)
		{
			Vector lo, hi;
			LsDraceLearnBox(int(s_draceSeedAt / 4), &lo, &hi);
			Vector mid = (lo + hi) * 0.5f, p = mid;
			const float off = 16.0f + 4.0f + GenerationStepSize * 0.5f + 2.0f;
			switch (s_draceSeedAt % 4)
			{
			case 0: p.x = hi.x + off; break;
			case 1: p.x = lo.x - off; break;
			case 2: p.y = hi.y + off; break;
			default: p.y = lo.y - off; break;
			}
			p.x = floorf(p.x / GenerationStepSize + 0.5f) * GenerationStepSize;
			p.y = floorf(p.y / GenerationStepSize + 0.5f) * GenerationStepSize;
			float gz;
			Vector n;
			if (!GroundBelow(Vector(p.x, p.y, lo.z + 40.0f), 240.0f, &gz, &n) || n.z < 0.7f || Q_fabs(gz - lo.z) > 64.0f)
				continue;
			p.z = gz;
			if (LsDraceNoNode(p) || DeadlyAt(s_learnHurts, p))
				continue;
			TraceResult tr;
			Vector stand(p.x, p.y, p.z + HalfHumanHeight + 1.0f);
			UTIL_TraceHull(stand, stand, ignore_monsters, human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.fAllSolid)
				continue;
			if (CNavNode::GetNode(&p) || TheNavAreaGrid.GetNavArea(&p, HumanHeight))
				continue;
			s_draceSeeds++;
			s_draceSeedAt++;
			return new CNavNode(&p, &n, nullptr);
		}
	}

	// (Zombie Escape learning, bot_ls_nav_drop set: where a player's body gets from the spawns - a flood with the
	// player's own hull, ladders climbed, what the map opens counted open - and the nav's walk didn't, a seed, linked
	// from the spot it was reached from (both ways when the way back is a move too). The catch-all for what the walk
	// misses: grates, clip ramps, steps over sills, gaps the gap search doesn't try.
	// Deathrun courses too, the flood stopping at deadly floor: deathrun_dojo's way on from its first lava strips is
	// a jump up round a wall's end onto a narrow walkway that runs off at a slant - the walk's grid never stood on it)
	bool drCourse = LsDrMapName() && cv_bot_ls_nav_course.value >= 1.0f;
	if (cv_bot_ls_nav_drop.value > 0.0f || drCourse)
	{
		if (!s_bodyDone)
		{
			s_bodyDone = true;
			if (drCourse)
			{
				g_lsBodyFloodStop = [](const Vector &feet) -> bool { return DeadlyAt(s_learnHurts, feet); };
				g_lsBodyFloodSlant = true;
			}
			LsBodyFlood(s_body, s_bodyFrom, s_bodyCrouch, 90000, nullptr);
			g_lsBodyFloodStop = nullptr;
			g_lsBodyFloodSlant = false;
			s_bodyAt = 0;
		}
		// (the nodes there are, by grid spot)
		std::set<long long> have;
		auto key = [](float x, float y) -> long long {
			return ((long long)(floorf(x / GenerationStepSize + 0.5f) + 4000) << 20) | (long long)(floorf(y / GenerationStepSize + 0.5f) + 4000);
		};
		std::multimap<long long, float> nodeZ;
		for (CNavNode *node = CNavNode::GetFirst(); node; node = node->GetNext())
			nodeZ.insert(std::make_pair(key(node->GetPosition()->x, node->GetPosition()->y), node->GetPosition()->z));
		auto covered = [&](const Vector &feet) -> bool {
			auto range = nodeZ.equal_range(key(feet.x, feet.y));
			for (auto it = range.first; it != range.second; ++it)
				if (Q_fabs(it->second - feet.z) < 30.0f)
					return true;
			return false;
		};
		auto feetOf = [&](int i) -> Vector {
			return s_body[i] - Vector(0, 0, s_bodyCrouch[i] ? 18.0f : HalfHumanHeight);
		};
		for (; s_bodyAt < s_body.size(); s_bodyAt++)
		{
			int i = int(s_bodyAt);
			Vector feet = feetOf(i);
			if (covered(feet) || DeadlyAt(s_learnHurts, feet))
				continue;
			int from = s_bodyFrom[i];
			if (from >= 0 && !covered(feetOf(from)))
				continue;	// (its way in isn't learned yet: later, from there)
			Vector n(0, 0, 1);
			TraceResult tr;
			UTIL_TraceLine(feet + Vector(0, 0, 8), feet - Vector(0, 0, 32), ignore_monsters, nullptr, &tr);
			if (tr.flFraction < 1.0f)
				n = tr.vecPlaneNormal;
			if (from >= 0)
			{
				Vector a = feetOf(from), d = feet - a;
				int dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
				Link link;
				link.from = a;
				link.to = feet;
				link.dir = dir;
				s_learnLinks.push_back(link);
				Vector back;
				bool cr;
				if (LsBodyFloodMove(s_body[i], s_body[from], &back, &cr))
				{
					link.from = feet;
					link.to = a;
					link.dir = OppositeDirection((NavDirType)dir);
					s_learnLinks.push_back(link);
				}
			}
			s_bodySeeds++;
			s_bodyAt++;
			return new CNavNode(&feet, &n, nullptr);
		}
	}
	return nullptr;
}

// The areas are made: the gaps found link the areas on both sides (one way: the jump back is
// found on its own, if there is one)
// A floor too small or too oddly turned for the grid's areas - two by two nodes 25 apart, all on it - gets one of its own,
// as big a square as fits on it (8 to 25 across), centred on its middle: jigsaw2's second pillar is a square turned on its
// corner, 40 a side - the jump onto it was found, its nodes were made, but no 2x2 of them was all on it, so no area, and the
// link went to the nearest area instead: the lava pit's floor beside it. The course ended at the first pillar
static CNavArea *LsSmallFloorArea(const Vector &at)
{
	using namespace LsDr;
	float z0;
	Vector n;
	if (!GroundBelow(at + Vector(0, 0, 24.0f), 48.0f, &z0, &n) || n.z < 0.7f || DeadlyAt(s_learnHurts, Vector(at.x, at.y, z0)))
		return nullptr;
	auto floorAt = [&](float x, float y) -> bool {
		float z;
		Vector nn;
		return GroundBelow(Vector(x, y, z0 + 24.0f), 40.0f, &z, &nn) && nn.z >= 0.7f && Q_fabs(z - z0) < 2.0f && !DeadlyAt(s_learnHurts, Vector(x, y, z));
	};
	// (its middle: the floor's run through the spot each way, a unit at a time, out to 48)
	float c[2] = { at.x, at.y };
	for (int axis = 0; axis < 2; axis++)
	{
		float lo = 0.0f, hi = 0.0f;
		for (float k = 1.0f; k <= 48.0f; k += 1.0f)
		{
			if (!floorAt(axis == 0 ? at.x - k : at.x, axis == 1 ? at.y - k : at.y))
				break;
			lo = k;
		}
		for (float k = 1.0f; k <= 48.0f; k += 1.0f)
		{
			if (!floorAt(axis == 0 ? at.x + k : at.x, axis == 1 ? at.y + k : at.y))
				break;
			hi = k;
		}
		c[axis] += 0.5f * (hi - lo);
	}
	for (float side = 25.0f; side >= 8.0f; side -= 1.0f)
	{
		float h = 0.5f * side;
		for (float ox = -3.0f; ox <= 3.0f; ox += 1.0f)
			for (float oy = -3.0f; oy <= 3.0f; oy += 1.0f)
			{
				float x = c[0] + ox, y = c[1] + oy;
				bool ok = true;
				for (int i = -1; i <= 1 && ok; i++)
					for (int j = -1; j <= 1 && ok; j++)
						ok = floorAt(x + i * h, y + j * h);
				if (!ok)
					continue;
				// (an area already on it - made for another link's end a moment ago, or the grid's own reaching onto part of it: that one)
				for (int i = -1; i <= 1; i++)
					for (int j = -1; j <= 1; j++)
					{
						Vector q(x + i * h, y + j * h, z0 + 8.0f);
						if (CNavArea *had = TheNavAreaGrid.GetNavArea(&q))
							if (Q_fabs(had->GetZ(&q) - z0) < StepHeight)
								return had;
					}
				Vector nw(x - h, y - h, z0), se(x + h, y + h, z0);
				CNavArea *area = new CNavArea(&nw, &se);
				TheNavAreaList.push_back(area);
				TheNavAreaGrid.AddNavArea(area);
				return area;
			}
	}
	return nullptr;
}

bool LsNavLinkTooHigh(const CNavArea *A, const CNavArea *B);	// (cs_bot_learn.cpp)
void LsNavLinkCarriersRead();
void LsCourseLinkAreas()
{
	using namespace LsDr;
	bool was = s_lsCourseLearning;
	s_lsCourseLearning = false;
	if (!was)
		return;
	int made = 0, noArea = 0, same = 0, already = 0, small = 0, tooHigh = 0;
	struct DoorsBack { ~DoorsBack() { LearnDoorsBack(); } } doorsBack;	// (after the links are made: they're judged with the doors at rest too)
	// (first the floors the links reach that the grid's areas missed: an area of their own)
	DeadlyHurts(s_learnHurts);
	for (const Link &l : s_learnLinks)
	{
		Vector2D d;
		DirectionToVector2D((NavDirType)l.dir, &d);
		Vector ends[2] = { l.from + Vector(-d.x * 6.0f, -d.y * 6.0f, 8.0f), l.to + Vector(d.x * 6.0f, d.y * 6.0f, 8.0f) };
		for (const Vector &e : ends)
		{
			// (an area under it doesn't count - the pit's floor 112 below deathrun_death's block took its link)
			CNavArea *under = TheNavAreaGrid.GetNavArea(&e);
			bool have = under && (DrOff(524288) || Q_fabs(under->GetZ(&e) - (e.z - 8.0f)) < StepHeight + 8.0f);
			if (!have && small < 64)
			{
				size_t before = TheNavAreaList.size();
				if (LsSmallFloorArea(e - Vector(0, 0, 8.0f)) && TheNavAreaList.size() > before)
					small++;
			}
		}
	}
	if (small)
		CONSOLE_ECHO("Loner-Strike: course learning: %d small floors given an area of their own\n", small);
	// (the area at a link's end: one whose floor there is the end's own height. Not the floor under a crate's edge or a ledge
	// (the grid's look-up takes the highest area beneath the point, up to 120 down), and never the nearest area at any height:
	// before, the start was never checked and a missing end fell back on the nearest area wherever it was - a body's step
	// along a crate top became a link from the floor under it up onto the crate, a gap jump between two ledges one from the
	// pit's floor up to the far ledge. zm_deko2 learned 1560 links up 70-880 units nobody climbs, ze_mario_tower_lg 159, and
	// the bots took them as the short way and stood under the wall. No area at that height: no link)
	auto endArea = [](const Vector &probe) -> CNavArea * {
		const float feet = probe.z - 8.0f;
		CNavArea *at = TheNavAreaGrid.GetNavArea(&probe);
		if (at && Q_fabs(at->GetZ(&probe) - feet) <= StepHeight + 8.0f)
			return at;
		CNavArea *near = nullptr;
		float best = 48.0f;
		for (CNavArea *c : TheNavAreaList)
		{
			Vector cp;
			c->GetClosestPointOnArea(&probe, &cp);
			if (Q_fabs(cp.z - feet) > StepHeight + 8.0f)
				continue;
			float dd = (cp - probe).Make2D().Length();
			if (dd < best)
			{
				best = dd;
				near = c;
			}
		}
		return near;
	};
	LsNavLinkCarriersRead();	// (ladders, teleports, pushes and lifts: what carries a body up a course link)
	for (const Link &l : s_learnLinks)
	{
		// (looked up a little way in from each end: a node on an area's edge can fall in the grid
		// cell next to it)
		Vector2D d;
		DirectionToVector2D((NavDirType)l.dir, &d);
		Vector a = l.from + Vector(-d.x * 6.0f, -d.y * 6.0f, 8.0f), b = l.to + Vector(d.x * 6.0f, d.y * 6.0f, 8.0f);
		CNavArea *from = endArea(a);
		CNavArea *to = endArea(b);
		// (an end with no area at its height - a body spot on a crate top or a step the grid made no area on, a swimmer: the area
		// the grid gives there, as before, but then only for a link a body makes between those two areas as they stand - no
		// higher than a crouch-jump unless something carries the body up, no deeper than the learner's drop, and no further
		// apart than the move itself and a step or two.
		// zm_deko2's floor-to-crate links and ze_mario_tower_lg's 896-up ones were these ends taken at any height)
		bool loose = false;
		if (!from)
		{
			from = TheNavAreaGrid.GetNavArea(&a);
			if (!from)
				from = TheNavAreaGrid.GetNearestNavArea(&a);
			loose = true;
		}
		if (!to)
		{
			to = TheNavAreaGrid.GetNavArea(&b);
			if (!to)
				to = TheNavAreaGrid.GetNearestNavArea(&b);
			loose = true;
		}
		if (from && to && loose && from != to)
		{
			Vector pa, pb;
			from->GetClosestPointOnArea(to->GetCenter(), &pa);
			to->GetClosestPointOnArea(&pa, &pb);
			float move = (l.to - l.from).Make2D().Length();
			float fromLo = from->GetCorner(NORTH_WEST)->z, toHi = to->GetCorner(NORTH_WEST)->z;
			for (int c = 1; c < NUM_CORNERS; c++)
			{
				fromLo = Q_min(fromLo, from->GetCorner((NavCornerType)c)->z);
				toHi = Q_max(toHi, to->GetCorner((NavCornerType)c)->z);
			}
			// (up: what the check below lets through - a crouch-jump, or something that carries the body: out of water onto a
			// ledge with a face to climb against (ze_blackmesa_cave's pool, under a grate), a ladder, a teleport)
			if (fromLo - toHi > LsNavDropTo(pb) || (pb - pa).Make2D().IsLengthGreaterThan(move + 48.0f))
				from = nullptr;
		}
		if (!from || !to)
		{
			noArea++;
			continue;
		}
		if (from == to)
		{
			same++;
			continue;
		}
		if (from->IsConnected(to, NUM_DIRECTIONS))
		{
			already++;
			continue;
		}
		// (and the two areas no higher apart than the move: each end's area is within a step of the end, so a body's
		// crouch-jump onto a ledge could still come out a link onto an area 22 over the spot it landed on - zm_ice_attack3's
		// crate tops. A link no part of the far area is a crouch-jump from only where a ladder, a teleport, a push or a lift
		// takes the body up: the body flood's climbs up ladders, foot to top)
		if (LsNavLinkTooHigh(from, to))
		{
			tooHigh++;
			continue;
		}
		from->ConnectTo(to, (NavDirType)l.dir);
		made++;
	}
	CONSOLE_ECHO("Loner-Strike: course learning: %d places past gaps, %d down slopes, %d where a body gets, %d teleport destinations, %d gaps found, %d linked (%d no area that makes the move, %d same area, %d already linked, %d up more than a crouch-jump); %d nodes looked across (%d past small floors' edges)\n",
		s_gapSeeds, s_slideSeeds, s_bodySeeds, s_teleSeeds, int(s_learnLinks.size()), made, noArea, same, already, tooHigh, int(std::count_if(s_scanned.begin(), s_scanned.end(), [](unsigned char c) { return c != 0; })), s_edgeSeeds);
	if (LsDraceMap())
		CONSOLE_ECHO("Loner-Strike: course learning: %d places beside death crates\n", s_draceSeeds);
	s_learnLinks.clear();
	s_scanned.clear();
	s_scannedSlant.clear();
	s_scannedEdge.clear();
}

// ---- the course, the traps and what's been learned this map ------------------------------------

namespace LsDr
{

const int MAX_PARTS = 48;	// (starwars' start button sets off a dozen things before its door: at 12 the door was left out)

struct Trap
{
	EntityHandle<CBaseEntity> button;
	Vector btn;							// the button's middle
	Vector spot;						// where the activator stands to press it (on the nav)
	int spotIdx = -1;					// ...its area
	bool reachT = false;				// the terrorist's side of the map gets there
	Box parts[MAX_PARTS];				// what it moves, breaks or switches on (and where a door goes)
	int partCount = 0;
	Vector mid;							// the middle of all that
	float progress = -1.0f;				// how far along the course it is (walking from the CT start)
	bool usedThisRound = false;
	int kills = 0;						// runners it got this map
};

struct Tele { int from, to; Vector at; Vector dest; bool hasDest = false; };	// (dest: where the trigger puts you first)

// A door between two learned floors (nav generation doesn't connect through a closed door): linked,
// and the button that opens it (a trap whose wiring moves it), if a runner can get to that button
struct DoorLink { int from, to; EntityHandle<CBaseEntity> door; Vector at; int trap = -1; int trapT = -1; };	// (trapT: an opener only the terrorist gets to)

struct Death { Vector at; int count; bool trap; float when; };

static char s_map[64] = "";
static int s_navLoads = -1;
static const void *s_navFront = nullptr;
static size_t s_navSize = 0;
static bool s_ready = false;

static std::vector<CNavArea *> s_areas;
static std::vector<int> s_idx;				// area id -> index (-1 none)
static std::vector<std::vector<int>> s_out;	// index -> areas it leads to
static std::vector<float> s_prog;			// walking distance from the CT start (-1 unreached)
static std::vector<float> s_progT;			// ...from the T start
static std::vector<float> s_toEnd;			// to the course end
static std::vector<int> s_next;				// the next area toward the end
static std::vector<char> s_deadly;
struct BreakFloor { EntityHandle<CBaseEntity> ent; Vector lo, hi; };	// (Death Race) a floor that breaks under damage, over a lower floor
static std::vector<BreakFloor> s_breakFloors;
// (Death Race) a leap through a godmode crate hung over death crates: from a floor's edge (takeoff) at the crate (aim), and
// with the godmode on, down onto whatever is under it (land) - through the death crates, and a floor that breaks there
// (floor: s_breakFloors, -1 none). calle's godmode crate hangs off the end of its plank over the hatch in its bridge deck,
// the deck all death crates round the hatch: the way into its channel
struct GodLeap { int from, to, crate, floor; Vector takeoff, aim, land; bool drop = false; };	// (drop: the same edge's jump down
// through the floor once it's broken and the crate gone - the ones after the godmode crate's taker, at the hole it broke)
static std::vector<GodLeap> s_godLeaps;
static std::vector<char> s_duckOnly;		// (Death Race) index -> no standing room anywhere in it (AreaNoStand)
static std::vector<char> s_slimeFloor;	// (Death Race) index -> its floor lies under slime or lava
// (lava or slime that rises on a timer - a named func_water door: the floors it can reach, and how deep it gets over each)
struct Rising { EntityHandle<CBaseEntity> ent; Vector lo, hi; };
static std::vector<Rising> s_floods;
static std::vector<float> s_floodDepth;		// index -> how far over the area's floor the water can rise (0 none)
static std::vector<int> s_floodBy;			// ...by which of s_floods
static std::vector<Box> s_hurts;
static std::vector<Trap> s_traps;
static std::vector<Tele> s_teles;
static std::vector<DoorLink> s_doorLinks;
static Vector s_endLook;					// (runners waiting at the course end look there)
static std::set<std::pair<unsigned int, unsigned int>> s_crouchLinks;	// (area pairs walked crouched)
static std::set<std::pair<unsigned int, unsigned int>> s_crouchMade;	// (the ones linked in the nav here, this nav load's: a build again on it finds them linked)
static int s_crouchMadeFor = -1;
static int s_pressOwner[160];			// (the runner a door's button is left to, by trap, and when it last was)
static float s_pressOwnerAt[160];
static std::set<std::pair<unsigned int, unsigned int>> s_runJumps;	// (area pairs a running jump links: not strafe-only)

// Death Race (bot_ls_deathrace): the finish buttons (the course ends at the one it reaches first), the gates
// across the course (a door, a wall the map breaks or switches away: the start's countdown), and the walls
// of death crates the nav goes up to on both sides (a way through once they're shot)
struct Finish { EntityHandle<CBaseEntity> btn; Vector spot; int idx = -1; bool reached = false; bool surf = false; Vector2D uphill = Vector2D(0, 0); bool leap = false; Vector2D leapDir = Vector2D(0, 0); float leapRun = 0.0f; };	// (leap: pressed in the air from a running jump off spot, along leapDir, with leapRun of run-up behind it)	// (surf: pressed from the top of a steep ramp, climbed from its foot at spot, uphill that way)
struct Gate { EntityHandle<CBaseEntity> ent; Vector a, b, mid; int from = -1; float prog = -1.0f, toEnd = -1.0f; int trap = -1; };
struct CrateLink
{
	int from, to;
	std::vector<int> crates;
	Vector at;
	bool hurdle = false;		// low enough to duck-jump over (from the floor: a crouch-jump clears 63)
	int axis = 0;				// the way across: 0 x, 1 y
	float lo = 0.0f, hi = 0.0f;	// the crates crossed, along that way
	float latLo = 0.0f, latHi = 0.0f, floorZ = 0.0f;
	Vector a, b;				// its line, floor to floor (walked straight once the crates are gone)
	int floorAll = -1;			// (Death Race) floor all along that line (-1 not looked yet): else it's a gap with crates on its far side
	float top = 0.0f;			// (its crates' top)
	bool wall = false;			// (Death Race) a thin wall duck-jumped over, no crates (DraceWallHurdles): always standing
	bool crawl = false;			// (Death Race) under a low lintel: only a ducked body gets through once it's open
	int ride = -1;				// (Death Race) a ride's wall (s_rideWalls): death crates on the walk onto a mover, or in the shaft it goes down
};
struct Squeeze { int from, to; std::vector<Vector> pts; float room = 0.0f; bool beam = false, dive = false, swim = false; };	// (beam: a walk over slime; dive: down through deep water to a hole in its floor)	// a way through death crates the nav's grid has no room for (room: the least clearance along it)
static std::vector<Squeeze> s_squeezes;
static std::vector<char> s_crateFloor;	// (Death Race: index -> an area down in a pool with death crates under its surface)
static int s_sqGen = 0;	// (bumped each time the lanes are made again)
static std::vector<float> s_sqMoveAt;	// (Death Race: when a runner last went on a point along each lane)
static int s_sqMoveGen = -1;
static float &SqMoveAt(int sq)
{
	if (s_sqMoveGen != s_sqGen || s_sqMoveAt.size() != s_squeezes.size())
	{
		s_sqMoveGen = s_sqGen;
		s_sqMoveAt.assign(s_squeezes.size(), -99.0f);
	}
	static float s_none = -99.0f;
	if (sq < 0 || size_t(sq) >= s_sqMoveAt.size())
		return s_none;
	return s_sqMoveAt[sq];
}
// (a runner on along a lane: that lane, and the others through the same mouth the same way, are moving)
static void SqMoved(int sq, float now)
{
	SqMoveAt(sq) = now;
	if (sq < 0 || size_t(sq) >= s_squeezes.size() || s_squeezes[sq].pts.size() < 2)
		return;
	const Squeeze &q = s_squeezes[sq];
	for (size_t k = 0; k < s_squeezes.size(); k++)
	{
		const Squeeze &q2 = s_squeezes[k];
		if (int(k) != sq && q2.pts.size() >= 2 && (q2.pts[0] - q.pts[0]).Make2D().IsLengthLessThan(24.0f)
			&& DotProduct((q2.pts.back() - q2.pts[0]).Make2D(), (q.pts.back() - q.pts[0]).Make2D()) > 0.0f)
			s_sqMoveAt[k] = now;
	}
}
struct PushLink { int from, to; Vector at, land; };	// a push that throws you from one floor onto another (walked into at at)
static std::vector<PushLink> s_pushes;
struct LadderLink { int from, to; Vector foot, top, lo, hi; };	// (Death Race) a func_ladder the nav has no ladder for: foot area to top area
static std::vector<LadderLink> s_ladders;
static std::vector<Finish> s_finish;
static int s_finishPick = -1;
static std::vector<Gate> s_gates;
static std::vector<CrateLink> s_crateLinks;
static std::vector<std::vector<int>> s_crateLinkOut;	// index -> its crate links
// (Death Race) a ride's wall: death crates a rider meets - on the walk from where it's boarded onto the mover (jailbreak_b2's lift
// has one in its doorway; the strips beside it are a hull's width exactly, and a body only fits there to a hair's breadth, with
// nothing to slide along into it), and in what it sweeps (thirteen in that lift's shaft, in turns at its four corners: no spot on
// it clear of them all the way down, a rider standing still or ducked, moving about or not). Opened as any wall is - shot, an HE,
// someone going in: on the walk, into the crate; in the shaft, riding down at the spot with the fewest under it, the first it
// meets broken by its death (J11: the one rider down met the first, under the lift's floor). Ridden once a spot on it is clear the
// whole way, one rider a spot
struct RideWall
{
	int link = -1;					// its crate link (s_crateLinks)
	const CNavArea *from = nullptr, *to = nullptr;
	Vector board, lo, hi, delta;	// where it's boarded; the mover's box there (z: the floor stood on); how far it goes from there
	Vector wait;					// where to wait for it: back from where it's boarded, clear of the walk's crates
	std::vector<int> walk;			// death crates on the walk onto it (no way round them for a body)
	bool noRound = false;			// (no way round on its own straight walk - the walk's crates of the others boarded at its stop are its too)
	std::vector<int> sweep;			// death crates anywhere in what it sweeps
	std::vector<Vector2D> spots;	// clear spots on it now, all the way (offsets from its middle), a rider each
	Vector2D sacSpot;				// no clear spot: the one with the fewest under it
	bool hasSac = false;
	float spotsAt = -99.0f;
};
static std::vector<RideWall> s_rideWalls;
static std::vector<std::pair<Vector, Vector>> s_rideWalks;	// (Death Race) every ride link's walk on: where it's boarded to the mover's near side

// (a death crate of a wall still standing that blocks the way even crouched - one from 40 over the floor up is ducked
// under: a sacrifice at simple's four-high wall breaks the bottom row and the hole under the next is crouched through)
// (the wall's own floor: its lowest crate's base - a row standing on a strip has the strip as its floor)
// (Death Race: a wall a runner on a gravity crate duck-jumps: at 0.7 gravity the jump's 64 up, ducked in the air 18 more -
// one crate high and one thick. toronto's start has a gravity crate in the pocket before its last wall: grabbed, jumped,
// nobody walks into it)
static bool DraceGravityHurdle(const CrateLink &l, const CBasePlayer *p)
{
	return l.ride < 0 && !l.crawl && p && p->pev->gravity > 0.05f && p->pev->gravity < 0.8f && l.top - l.floorZ <= 66.0f && l.hi - l.lo <= 66.0f;
}
static float WallBase(const CrateLink &l)
{
	float base = 1e9f;
	for (int c : l.crates)
	{
		Vector lo, hi;
		LsDraceCrateBox(c, &lo, &hi);
		base = Q_min(base, lo.z);
	}
	return base < 1e8f ? base : l.floorZ;
}
// (every live death crate of it blocks: ducking under one left standing over a hole - simple's four-high wall with
// its bottom row shot - had the runners stuck at the hole, 30 a round; it's shot or broken whole)
static bool WallBlocks(const CrateLink &l, int c)
{
	(void)l;
	return LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c);
}
// (and one low enough to have to duck under)
static bool WallLow(const CrateLink &l)
{
	float base = WallBase(l);
	for (int c : l.crates)
		if (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c))
		{
			Vector lo, hi;
			LsDraceCrateBox(c, &lo, &hi);
			if (lo.z < base + HumanHeight + 4.0f)
				return true;
		}
	return false;
}

// (a wall of death crates still standing: someone dies to open it, or a gun or an HE is spent on it - a long way round
// is taken first, as a person does: at 2500 toronto's runners took two death crates at its maze's bottom row, a sacrifice
// each, over the freeze-crate lane at the top a thousand units round)
static const float DRACE_WALL_COST = 6000.0f;
static int CrateLinkOf(int i, int j)
{
	if (i < 0 || size_t(i) >= s_crateLinkOut.size())
		return -1;
	for (int k : s_crateLinkOut[i])
		if (s_crateLinks[k].to == j)
			return k;
	return -1;
}

// (over low death crates: a jump, a little dearer than the floor; through a wall of them still standing: only with no
// other way; through one shot open: a doorway)
// (Death Race) a jump up costs more than the walk: people take the stairs to a floor over a jump onto its side - jailbreak_b2's
// course went onto its staircase's third step from the floor beside it, over the stringer, and the runners piled up there;
// the bottom step is 150 units round. Up more than a step: a little and a little more for every unit of it
static int Index(const CNavArea *area);
static float DraceClimbExtra(const CNavArea *A, const CNavArea *B)
{
	if (!LsDraceOn() || !A || !B)
		return 0.0f;
	// (the real floors there, not the areas' planes: a staircase's area slopes from its bottom step to its top, and the side
	// of its third step read 20 up from the floor beside it, not 32 - cached a link a nav)
	static std::map<std::pair<const CNavArea *, const CNavArea *>, float> s_rise;
	static int s_riseFor = -1;
	if (s_riseFor != g_lsNavLoads)
	{
		s_riseFor = g_lsNavLoads;
		s_rise.clear();
	}
	auto key = std::make_pair(A, B);
	auto it = s_rise.find(key);
	float rise;
	Vector cb = *B->GetCenter(), pa, pb;
	A->GetClosestPointOnArea(&cb, &pa);
	B->GetClosestPointOnArea(&pa, &pb);
	if (it != s_rise.end())
		rise = it->second;
	else
	{
		float za = pa.z, zb = pb.z, gz;
		Vector gn;
		Vector2D d = (pb - pa).Make2D();
		float dl = d.Length();
		// (touching areas: their closest points are one point - the way from one's middle to the other's)
		if (dl <= 1.0f)
		{
			d = (cb - *A->GetCenter()).Make2D();
			dl = d.Length();
		}
		d = dl > 1.0f ? d / dl : Vector2D(0, 0);
		// (a little into each: the edge itself can be the step's lip)
		if (GroundBelow(Vector(pa.x - d.x * 4.0f, pa.y - d.y * 4.0f, pa.z + 30.0f), 60.0f, &gz, &gn))
			za = gz;
		if (GroundBelow(Vector(pb.x + d.x * 12.0f, pb.y + d.y * 12.0f, pb.z + 60.0f), 90.0f, &gz, &gn))
			zb = gz;
		rise = Q_max(zb - za, pb.z - pa.z);
		s_rise[key] = rise;
	}
	// (a low passage crawled through ducked: a way only for want of a standing one - jailbreak_b2's runners crawled under its
	// floating staircase and stuck there under the third step)
	float crawl = s_crouchLinks.count(std::make_pair(A->GetID(), B->GetID())) ? 400.0f + 2.0f * (pb - pa).Length() : 0.0f;
	if (rise <= StepHeight + 2.0f || LsDraceWater(pa + Vector(0, 0, 4.0f)))
		return crawl;	// (out of water: the swim up's its own)
	// (a ladder's climb is its own: climbed, not jumped)
	const NavLadderList *up = A->GetLadderList(LADDER_UP);
	for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
	{
		const CNavLadder *l = *it;
		if (l->m_topForwardArea == B || l->m_topLeftArea == B || l->m_topRightArea == B || l->m_topBehindArea == B)
			return 0.0f;
	}
	if (LsRideLink(B, A))
		return 0.0f;
	int ia = Index(A), ib = Index(B);
	for (const LadderLink &ll : s_ladders)
		if (ll.from == ia && ll.to == ib)
			return 0.0f;
	for (const PushLink &pl : s_pushes)
		if (pl.from == ia && pl.to == ib)
			return 0.0f;
	for (const Tele &tl : s_teles)
		if (tl.from == ia && tl.to == ib)
			return 0.0f;
	// (past a plain jump's 40 or so a duck-jump, easily missed: a long way round first - jailbreak_b2's floor up 48 over its
	// staircase's stringer onto the third step, where the runners crouched against the stringer)
	return crawl + 150.0f + 4.0f * rise + (rise > 40.0f ? 600.0f : 0.0f);
}

static float CrateLinkExtra(int i, int j)
{
	// (Death Race: into slime or lava only with no other way - underground's course ran from its start floor down
	// into the slime pool under the landing, not onto the landing; abo's pool has no other way and stays the course)
	if (j >= 0 && size_t(j) < s_areas.size() && ::LsDraceAreaWet(s_areas[j]) && !(i >= 0 && size_t(i) < s_areas.size() && ::LsDraceAreaWet(s_areas[i])))
		return 3000.0f;
	float climb = (i >= 0 && j >= 0 && size_t(i) < s_areas.size() && size_t(j) < s_areas.size()) ? DraceClimbExtra(s_areas[i], s_areas[j]) : 0.0f;
	// (down into a pool with death crates under its surface, not along a swim lane: the course goes along a lane - toronto's
	// went to the pool floor's areas among its crates, and the runners jumped in for them)
	if (j >= 0 && size_t(j) < s_crateFloor.size() && s_crateFloor[j] && !(i >= 0 && size_t(i) < s_crateFloor.size() && s_crateFloor[i]))
	{
		bool lane = false;
		for (const Squeeze &q : s_squeezes)
			lane = lane || (q.from == i && q.to == j);
		if (!lane)
			return 3000.0f;
	}
	int k = CrateLinkOf(i, j);
	if (k < 0)
		return climb;
	const CrateLink &l = s_crateLinks[k];
	if (l.hurdle)
		return 300.0f;
	for (int c : l.crates)
		if (WallBlocks(l, c))
			return DRACE_WALL_COST;
	return 0.0f;
}

// Death Race: how many walls of death crates are open now (the course's way to the end is worked out again when
// that changes - a wall shot open, the crates back for a new round)
static int DraceOpenWalls()
{
	int open = 0;
	for (const CrateLink &l : s_crateLinks)
	{
		if (l.hurdle)
			continue;
		bool live = false;
		for (int c : l.crates)
			live = live || WallBlocks(l, c);
		open += live ? 0 : 1;
	}
	return open;
}
static int s_openWalls = 0;

// A ledge a jump climbs from A onto B (touching areas): 0 if it does, else which check fails
// (1 not side by side, 2 not 20-56 up, 3 already linked, 4 deadly on top, 5 no room on top, 6 the way up blocked);
// dir: the way across. Used at map start and by "ls_dr ledge".
static int LedgeClimb(CNavArea *A, CNavArea *B, Vector *dirOut, Vector *landOut)
{
	const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
	float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	if (dx > 4.0f || dy > 4.0f || (dx > 0.5f && dy > 0.5f))
		return 1;
	Vector ca = *A->GetCenter(), cb = *B->GetCenter();
	Vector pa, pb;
	A->GetClosestPointOnArea(&cb, &pa);
	B->GetClosestPointOnArea(&pa, &pb);
	float rise = pb.z - pa.z;
	if (rise < 20.0f || rise > 56.0f)
		return 2;
	if (A->IsConnected(B, NUM_DIRECTIONS))
		return 3;
	if (DeadlyAt(s_hurts, cb))
		return 4;
	Vector dir2 = (pb - pa).Make2D().IsLengthLessThan(1.0f) ? (cb - ca) : (pb - pa);
	dir2.z = 0.0f;
	dir2 = dir2.Normalize();
	Vector land = pb + dir2 * 24.0f;
	land.z = B->GetZ(&land);
	// (a duck-jump goes up tucked: the crouched hull, so a low corridor over the ledge is fine)
	TraceResult tr;
	Vector up(pa.x, pa.y, pb.z + HalfHumanHeight * 0.5f + 2.0f), top(land.x, land.y, land.z + HalfHumanHeight * 0.5f + 2.0f);
	UTIL_TraceHull(top, top, ignore_monsters, head_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return 5;
	UTIL_TraceHull(up, top, ignore_monsters, head_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.flFraction < 1.0f)
		return 6;
	if (dirOut)
		*dirOut = dir2;
	if (landOut)
		*landOut = land;
	return 0;
}

// A walkable seam A -> B the nav left unlinked: side by side, level within a step where they meet,
// and a standing player gets across (no wall between) - starwars' start corridor, ramps whose
// centres are 48 apart but meet level
static bool SeamWalk(CNavArea *A, CNavArea *B)
{
	const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
	float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	if (dx > 2.0f || dy > 2.0f || A->IsConnected(B, NUM_DIRECTIONS))
		return false;
	// (a shared stretch of edge, or only a corner - a hole in the nav beside them leaves the way on
	// diagonal: the hull trace below decides whether a player gets across)
	Vector cb = *B->GetCenter(), pa, pb;
	A->GetClosestPointOnArea(&cb, &pa);
	B->GetClosestPointOnArea(&pa, &pb);
	if (Q_fabs(pb.z - pa.z) > StepHeight || DeadlyAt(s_hurts, cb))
		return false;
	Vector d = (cb - *A->GetCenter());
	d.z = 0.0f;
	d = d.Normalize();
	// (just above the floor - a low corridor has little room over a standing player - and the step's
	// height higher at the low end)
	Vector from = pa - d * 16.0f, to = pb + d * 16.0f;
	float za = A->GetZ(&from), zb = B->GetZ(&to), top = Q_max(za, zb);
	from.z = top + HalfHumanHeight + 2.0f;
	to.z = top + HalfHumanHeight + 2.0f;
	TraceResult tr;
	UTIL_TraceHull(from, to, ignore_monsters, human_hull, nullptr, &tr);
	return !tr.fStartSolid && tr.flFraction >= 1.0f;
}

// Is the door of this link in the way right now (a hull between the two floors hits it)
static bool DoorShut(const DoorLink &dl)
{
	CBaseEntity *pDoor = dl.door;
	if (!pDoor || dl.from < 0 || dl.to < 0 || size_t(dl.from) >= s_areas.size() || size_t(dl.to) >= s_areas.size())
		return false;
	Vector a = *s_areas[dl.from]->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
	Vector b = *s_areas[dl.to]->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
	TraceResult tr;
	UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tr);
	// (Death Race: past crates on the way - they break at a touch: jailbreak_b2's top touch door has a freeze crate in front of it,
	// the door never read shut, nobody walked into it, and every runner queued there the round long)
	for (int k = 0; k < 3 && LsDraceOn() && tr.flFraction < 1.0f && !tr.fStartSolid && tr.pHit && !FNullEnt(tr.pHit) && LsDraceCrateEnt(VARS(tr.pHit)); k++)
	{
		Vector from = tr.vecEndPos;
		edict_t *ign = tr.pHit;
		UTIL_TraceHull(from, b, ignore_monsters, human_hull, ign, &tr);
	}
	return tr.flFraction < 1.0f && tr.pHit == pDoor->edict();
}

// The way through a door as it is now, from the side a spot is on: a body's room through its opening, standing or else
// ducked, wherever across it that is - a door of several pieces opens part by part (deathrun_starwars' start door: its
// middle rises at 80, its top at 65, its sides sink at 33; a runner fits through the middle ducked half a second after it
// starts, standing in a second - read shut till one piece was all the way up, the runners waited till the floor dropped).
// Once a frame a door and side: where through (on the far side), and whether ducked
// (a piece of the same door: by its name, and next to it - a map can give one name to doors far apart: jigsaw2 has two
// 'door1's, one at the walkway and one 4000 units off, and the two read as one opening that never came open)
static bool DoorPieceOf(CBaseEntity *pDoor, CBaseEntity *p)
{
	if (p == pDoor)
		return true;
	if (!FClassnameIs(p->pev, "func_door") && !FClassnameIs(p->pev, "func_door_rotating"))
		return false;
	const Vector &a0 = pDoor->pev->absmin, &a1 = pDoor->pev->absmax, &b0 = p->pev->absmin, &b1 = p->pev->absmax;
	for (int k = 0; k < 3; k++)
		if (b0[k] > a1[k] + 128.0f || a0[k] > b1[k] + 128.0f)
			return false;
	return true;
}

// (this frame's answer per link: a slot holds one link at a time - two doors 64 apart share it - and the room
// it found, so a second runner at the same door this frame gets that door's own)
struct DoorGapSeen { float at = -1.0f; int link = -1, side = 0; bool open = false, duck = false; float room = -1.0f; Vector through; };
static DoorGapSeen s_doorGap[64];
static float s_doorGapRoom = 64.0f;	// (Death Race) room each side of the last DoorGap's way through (its free run's half width)
static bool DoorGap(int link, const Vector &from, Vector *through, bool *duck)
{
	if (link < 0 || size_t(link) >= s_doorLinks.size())
		return false;
	const DoorLink &dl = s_doorLinks[link];
	CBaseEntity *pDoor = dl.door;
	if (!pDoor)
		return false;
	// (the opening: every piece by its name, where it sits shut)
	Vector lo(9e9f, 9e9f, 9e9f), hi(-9e9f, -9e9f, -9e9f);
	auto add = [&](CBaseEntity *p) {
		Vector shift(0, 0, 0);
		if (FClassnameIs(p->pev, "func_door"))
			shift = p->pev->origin - static_cast<CBaseToggle *>(p)->m_vecPosition1;
		for (int k = 0; k < 3; k++)
		{
			lo[k] = Q_min(lo[k], p->pev->absmin[k] - shift[k]);
			hi[k] = Q_max(hi[k], p->pev->absmax[k] - shift[k]);
		}
	};
	if (!FStringNull(pDoor->pev->targetname))
	{
		for (CBaseEntity *p = nullptr; (p = UTIL_FindEntityByTargetname(p, STRING(pDoor->pev->targetname))) != nullptr;)
			if (DoorPieceOf(pDoor, p))
				add(p);
	}
	else
		add(pDoor);
	Vector size = hi - lo, mid = (lo + hi) * 0.5f;
	int ax = size.x < size.y ? 0 : 1, wx = 1 - ax;
	int side = from[ax] < mid[ax] ? -1 : 1;
	DoorGapSeen &seen = s_doorGap[link & 63];
	if (seen.at == gpGlobals->time && seen.link == link && seen.side == side)
	{
		*through = seen.through;
		*duck = seen.duck;
		if (seen.room >= 0.0f)
			s_doorGapRoom = seen.room;
		return seen.open;
	}
	seen.at = gpGlobals->time;
	seen.link = link;
	seen.room = -1.0f;
	seen.side = side;
	seen.open = false;
	seen.duck = false;
	float half = size[ax] * 0.5f;
	// (the floor on this side, in front of it)
	Vector near = mid;
	near[ax] = mid[ax] + side * (half + 24.0f);
	near.z = lo.z + 40.0f;
	float fz;
	Vector fn;
	if (!GroundBelow(near, 120.0f, &fz, &fn))
		return false;
	Vector best;
	int found = 0;	// (2 standing, 1 ducked)
	// (Death Race: the middle of the widest free run across it, not its first free spot - jailbreak_b2's second touch door opens onto
	// a 48-wide gap between death crates: the first free spot had the hull touching the crate on one side)
	if (LsDraceOn())
	{
		for (int ducked = 0; ducked <= 1 && !found; ducked++)
		{
			float runLo = 0.0f, bestLo = 0.0f, bestHi = -1.0f;
			bool in = false;
			for (float w = lo[wx] + 16.0f; w <= hi[wx] - 16.0f + 0.1f + 4.0f; w += 4.0f)
			{
				bool clear = false;
				if (w <= hi[wx] - 16.0f + 0.1f)
				{
					Vector a, b;
					a[ax] = mid[ax] + side * (half + 20.0f);
					b[ax] = mid[ax] - side * (half + 20.0f);
					a[wx] = b[wx] = w;
					// (a step over the floor: a body steps over a sunk door's lip - jailbreak_b2's second touch door sinks 125 of its 128 and
					// stands 3 proud of the floor open; traced at the floor it read shut for good, b95)
					a.z = b.z = fz + (ducked ? 19.0f : 37.0f) + StepHeight;
					TraceResult tr;
					UTIL_TraceHull(a, b, ignore_monsters, ducked ? head_hull : human_hull, nullptr, &tr);
					clear = !tr.fStartSolid && !tr.fAllSolid && tr.flFraction >= 1.0f;
				}
				if (clear && !in)
				{
					in = true;
					runLo = w;
				}
				else if (!clear && in)
				{
					in = false;
					if (w - 4.0f - runLo > bestHi - bestLo)
					{
						bestLo = runLo;
						bestHi = w - 4.0f;
					}
				}
			}
			if (bestHi >= bestLo)
			{
				s_doorGapRoom = seen.room = (bestHi - bestLo) * 0.5f;
				best[wx] = (bestLo + bestHi) * 0.5f;
				best[ax] = mid[ax] - side * (half + 32.0f);
				best.z = fz + HalfHumanHeight;
				found = ducked ? 1 : 2;
			}
		}
	}
	for (float w = lo[wx] + 16.0f; w <= hi[wx] - 16.0f + 0.1f && found < 2 && !LsDraceOn(); w += 8.0f)
	{
		for (int ducked = 0; ducked <= 1 && found < 2; ducked++)
		{
			if (ducked && found >= 1)
				break;
			Vector a, b;
			a[ax] = mid[ax] + side * (half + 20.0f);
			b[ax] = mid[ax] - side * (half + 20.0f);
			a[wx] = b[wx] = w;
			a.z = b.z = fz + (ducked ? 19.0f : 37.0f);
			TraceResult tr;
			UTIL_TraceHull(a, b, ignore_monsters, ducked ? head_hull : human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.0f)
				continue;
			best = b;
			best[ax] = mid[ax] - side * (half + 32.0f);
			best.z = fz + HalfHumanHeight;
			found = ducked ? 1 : 2;
		}
	}
	if (!found)
		return false;
	seen.open = true;
	seen.duck = found == 1;
	seen.through = best;
	*through = best;
	*duck = seen.duck;
	return true;
}

// (Death Race) across a door, the middle of the widest free run of standing room past it, clear of death crates (*room: the room each
// side); false if none. jailbreak_b2's second touch door opens onto a 48-wide gap between death crates
static bool DraceDoorRun(CBaseEntity *pDoor, const Vector &from, float fz, float *at, float *room)
{
	Vector lo = pDoor->pev->absmin, hi = pDoor->pev->absmax;
	if (FClassnameIs(pDoor->pev, "func_door"))
	{
		Vector shift = pDoor->pev->origin - static_cast<CBaseToggle *>(pDoor)->m_vecPosition1;
		lo = lo - shift;
		hi = hi - shift;
	}
	Vector size = hi - lo, mid = (lo + hi) * 0.5f;
	int ax = size.x < size.y ? 0 : 1, wx = 1 - ax;
	float side = from[ax] < mid[ax] ? -1.0f : 1.0f, half = size[ax] * 0.5f;
	float runLo = 0.0f, bestLo = 0.0f, bestHi = -1.0f;
	bool in = false;
	for (float w = lo[wx] + 16.0f; w <= hi[wx] - 16.0f + 4.1f; w += 4.0f)
	{
		bool clear = false;
		if (w <= hi[wx] - 16.0f + 0.1f)
		{
			Vector far = mid;
			far[ax] = mid[ax] - side * (half + 20.0f);
			far[wx] = w;
			far.z = fz + HalfHumanHeight + 1.0f;
			clear = !LsDraceNearDeath(Vector(far.x, far.y, fz), 0.5f);
			if (clear)
			{
				TraceResult ct;
				UTIL_TraceHull(far, far, ignore_monsters, human_hull, pDoor->edict(), &ct);
				clear = !ct.fStartSolid && !ct.fAllSolid;
			}
		}
		if (clear && !in)
		{
			in = true;
			runLo = w;
		}
		else if (!clear && in)
		{
			in = false;
			if (w - 4.0f - runLo > bestHi - bestLo)
			{
				bestLo = runLo;
				bestHi = w - 4.0f;
			}
		}
	}
	if (bestHi < bestLo)
		return false;
	*at = (bestLo + bestHi) * 0.5f;
	*room = (bestHi - bestLo) * 0.5f;
	return true;
}

// The spot to wait at for a door: right in front of its opening's middle, on this side
static Vector DoorWaitSpot(int link, const Vector &from)
{
	const DoorLink &dl = s_doorLinks[link];
	CBaseEntity *pDoor = dl.door;
	Vector lo = pDoor->pev->absmin, hi = pDoor->pev->absmax;
	if (!FStringNull(pDoor->pev->targetname))
		for (CBaseEntity *p = nullptr; (p = UTIL_FindEntityByTargetname(p, STRING(pDoor->pev->targetname))) != nullptr;)
			if (DoorPieceOf(pDoor, p))
				for (int k = 0; k < 3; k++)
				{
					lo[k] = Q_min(lo[k], p->pev->absmin[k]);
					hi[k] = Q_max(hi[k], p->pev->absmax[k]);
				}
	Vector size = hi - lo, mid = (lo + hi) * 0.5f;
	int ax = size.x < size.y ? 0 : 1;
	int side = from[ax] < mid[ax] ? -1 : 1;
	Vector spot = mid;
	spot[ax] = mid[ax] + side * (size[ax] * 0.5f + 36.0f);
	float fz;
	Vector fn;
	spot.z = GroundBelow(Vector(spot.x, spot.y, from.z), 160.0f, &fz, &fn) ? fz + HalfHumanHeight : from.z;
	// (Death Race: across from the room past it - from the door's middle, the way through went into a death crate beside the gap)
	float at, room;
	if (LsDraceOn() && DraceDoorRun(pDoor, from, spot.z - HalfHumanHeight, &at, &room))
		spot[1 - ax] = at;
	return spot;
}

// (Death Race) through the door already: on the course's far side of its plane by more than a body - jailbreak_b2's runners
// ducked through the touch door at the top of its tower as it came down, and waited for it from the far side, the round out
static bool DracePastDoor(int link, const Vector &o)
{
	if (link < 0 || size_t(link) >= s_doorLinks.size())
		return false;
	const DoorLink &dl = s_doorLinks[link];
	CBaseEntity *pDoor = dl.door;
	if (!pDoor || dl.from < 0 || dl.to < 0 || size_t(dl.from) >= s_toEnd.size() || size_t(dl.to) >= s_toEnd.size())
		return false;
	float ef = s_toEnd[dl.from], et = s_toEnd[dl.to];
	if (ef < 0.0f || et < 0.0f || ef == et)
		return false;
	int fwd = et < ef ? dl.to : dl.from;
	Vector lo = pDoor->pev->absmin, hi = pDoor->pev->absmax;
	if (FClassnameIs(pDoor->pev, "func_door"))
	{
		Vector shift = pDoor->pev->origin - static_cast<CBaseToggle *>(pDoor)->m_vecPosition1;
		lo = lo - shift;
		hi = hi - shift;
	}
	Vector size = hi - lo, mid = (lo + hi) * 0.5f;
	int ax = size.x < size.y ? 0 : 1;
	float sign = (*s_areas[fwd]->GetCenter())[ax] < mid[ax] ? -1.0f : 1.0f;
	return (o[ax] - mid[ax]) * sign > size[ax] * 0.5f + 24.0f && Q_fabs(o.z - HalfHumanHeight - lo.z) < 48.0f;
}

static std::vector<Death> s_deaths;
static int s_endIdx = -1, s_startIdx = -1, s_tStartIdx = -1;
static Vector s_end;
static float s_course = 0.0f;
static float s_lastPressAt = -99.0f;		// a trap button went down (anyone)
static float s_roundStart = -1.0f;

static int Index(const CNavArea *area)
{
	// (only for the nav it was read from: on a new map's first frames, before the read, the old one's areas are gone -
	// a ZE map's upkeep asked about its links 2 s after ze_jurassicpark4 loaded and read freed memory)
	if (!area || s_navLoads != g_lsNavLoads)
		return -1;
	unsigned int id = area->GetID();
	return id < s_idx.size() ? s_idx[id] : -1;
}

static float Dist(int a, int b)
{
	return (*s_areas[a]->GetCenter() - *s_areas[b]->GetCenter()).Length();
}

static CNavArea *AreaAt(const Vector &pos, float below = 400.0f)
{
	CNavArea *area = TheNavAreaGrid.GetNavArea(&pos, below);
	if (!area)
		area = TheNavAreaGrid.GetNearestNavArea(&pos);
	return area;
}

// Dijkstra from one area (forward, or over the links backwards), deadly areas left out
static void Flood(int from, bool backwards, std::vector<float> &dist, std::vector<int> *parent, bool slimeCost = false)
{
	size_t n = s_areas.size();
	dist.assign(n, -1.0f);
	if (parent)
		parent->assign(n, -1);
	if (from < 0)
		return;
	std::vector<std::vector<int>> in;
	if (backwards)
	{
		in.resize(n);
		for (size_t i = 0; i < n; i++)
			for (int j : s_out[i])
				in[j].push_back(int(i));
	}
	const std::vector<std::vector<int>> &adj = backwards ? in : s_out;
	typedef std::pair<float, int> QI;
	std::vector<QI> heap;
	dist[from] = 0.0f;
	heap.push_back(QI(0.0f, from));
	while (!heap.empty())
	{
		std::pop_heap(heap.begin(), heap.end(), std::greater<QI>());
		QI top = heap.back();
		heap.pop_back();
		int i = top.second;
		if (top.first > dist[i])
			continue;
		for (int j : adj[i])
		{
			if (s_deadly[j])
				continue;
			// (Death Race: through a wall of death crates only when there's no other way)
			int into = backwards ? i : j;
			// (Death Race: and over a floor under slime or lava only when there's no other way - the runners' own path cost has it
			// 21 times dearer (LsDraceAreaCost), and the course didn't: abo's second pool's course ran through the slime on its floor
			// beside the two beams over it, and its long trench before the finish beams along the bottom past the bank, X9)
			// (the way to the end only: the distance from the start stays the walk's - the furthest area and the progress along the course
			// are measured with it, and with the slime's cost in it abo's furthest area became a slime trench's floor, X10)
			float mul = (size_t(into) < s_duckOnly.size() && s_duckOnly[into] ? 4.0f : 1.0f) * (slimeCost && size_t(into) < s_slimeFloor.size() && s_slimeFloor[into] ? 21.0f : 1.0f);
			float nd = top.first + Dist(i, j) * mul + CrateLinkExtra(backwards ? j : i, backwards ? i : j);
			if (dist[j] < 0.0f || nd < dist[j])
			{
				dist[j] = nd;
				if (parent)
					(*parent)[j] = i;
				heap.push_back(QI(nd, j));
				std::push_heap(heap.begin(), heap.end(), std::greater<QI>());
			}
		}
	}
}

static void AddBox(Trap &t, const Vector &lo, const Vector &hi)
{
	if (t.partCount >= MAX_PARTS)
		return;
	t.parts[t.partCount].lo = lo;
	t.parts[t.partCount].hi = hi;
	t.partCount++;
}

// What a button's target sets off, through multi_managers and relays (as dr_bot_traps does it)
static void Resolve(Trap &t, const char *name, int depth)
{
	if (!name || !name[0] || depth > 4 || t.partCount >= MAX_PARTS)
		return;
	CBaseEntity *pEnt = nullptr;
	int guard = 0;
	while ((pEnt = UTIL_FindEntityByTargetname(pEnt, name)) != nullptr && guard++ < 32)
	{
		if (FClassnameIs(pEnt->pev, "func_button") || FClassnameIs(pEnt->pev, "func_rot_button") || pEnt->IsPlayer())
			continue;
		if (FClassnameIs(pEnt->pev, "multi_manager"))
		{
			CMultiManager *pMM = static_cast<CMultiManager *>(pEnt);
			for (int i = 0; i < pMM->m_cTargets && i < MAX_MM_TARGETS; i++)
			{
				const char *one = STRING(pMM->m_iTargetName[i]);
				if (one && one[0] && Q_strcmp(one, name))
					Resolve(t, one, depth + 1);
			}
			continue;
		}
		const char *model = STRING(pEnt->pev->model);
		if (model && model[0] == '*')
		{
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
			AddBox(t, lo, hi);
			// (a train: the way it rolls too, corner to corner, as wide as it is - dojo's log sweeps its strip)
			if (FClassnameIs(pEnt->pev, "func_train") && !FStringNull(pEnt->pev->target))
			{
				Vector half = (hi - lo) * 0.5f, at = (lo + hi) * 0.5f;
				CBaseEntity *pC = UTIL_FindEntityByTargetname(nullptr, STRING(pEnt->pev->target));
				for (int k = 0; pC && k < 8 && t.partCount < MAX_PARTS; k++)
				{
					Vector to = pC->pev->origin;
					Vector a(Q_min(at.x, to.x), Q_min(at.y, to.y), Q_min(at.z, to.z)), b(Q_max(at.x, to.x), Q_max(at.y, to.y), Q_max(at.z, to.z));
					AddBox(t, a - half, b + half);
					at = to;
					if (FStringNull(pC->pev->target) || (pC->pev->spawnflags & SF_CORNER_WAITFORTRIG))
						break;
					pC = UTIL_FindEntityByTargetname(nullptr, STRING(pC->pev->target));
				}
			}
			// (a door: where it goes too)
			if (FClassnameIs(pEnt->pev, "func_door") || FClassnameIs(pEnt->pev, "func_water"))
			{
				CBaseToggle *pDoor = static_cast<CBaseToggle *>(pEnt);
				Vector move = pDoor->m_vecPosition2 - pDoor->m_vecPosition1;
				if (move.Length() > 8.0f && move.Length() < 2048.0f)
					AddBox(t, lo + move, hi + move);
			}
		}
		const char *target = STRING(pEnt->pev->target);
		if (target && target[0] && Q_strcmp(target, name)
			&& (FClassnameIs(pEnt->pev, "trigger_relay") || FClassnameIs(pEnt->pev, "multisource") || FClassnameIs(pEnt->pev, "env_render")))
			Resolve(t, target, depth + 1);
	}
}

static bool InTrap(const Trap &t, const Vector &p, float pad)
{
	for (int i = 0; i < t.partCount; i++)
	{
		const Box &b = t.parts[i];
		if (p.x >= b.lo.x - pad && p.x <= b.hi.x + pad && p.y >= b.lo.y - pad && p.y <= b.hi.y + pad
			&& p.z >= b.lo.z - pad - 72.0f && p.z <= b.hi.z + pad + 72.0f)
			return true;
	}
	return false;
}

// (a death down under a trap - the floor it opened, the pit or lava below it: over its parts, down to 600 under them)
static bool UnderTrap(const Trap &t, const Vector &p, float pad)
{
	for (int i = 0; i < t.partCount; i++)
	{
		const Box &b = t.parts[i];
		if (p.x >= b.lo.x - pad && p.x <= b.hi.x + pad && p.y >= b.lo.y - pad && p.y <= b.hi.y + pad && p.z >= b.lo.z - 600.0f && p.z <= b.hi.z + 100.0f)
			return true;
	}
	return false;
}

static bool s_btnDown[160];
static int s_lastPressTrap = -1;
static void ResetBots();

// The nav's areas, indexed, with where each leads (s_areas, s_idx, s_out)
static size_t IndexNav()
{
	unsigned int maxId = 0;
	for (CNavArea *area : TheNavAreaList)
	{
		maxId = Q_max(maxId, area->GetID());
		s_areas.push_back(area);
	}
	size_t n = s_areas.size();
	if (!n)
		return 0;
	s_idx.assign(maxId + 1, -1);
	for (size_t i = 0; i < n; i++)
		s_idx[s_areas[i]->GetID()] = int(i);
	s_out.assign(n, std::vector<int>());
	for (size_t i = 0; i < n; i++)
	{
		CNavArea *area = s_areas[i];
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < area->GetAdjacentCount((NavDirType)dir); k++)
			{
				int j = Index(area->GetAdjacentArea((NavDirType)dir, k));
				if (j >= 0)
					s_out[i].push_back(j);
			}
		const NavLadderList *up = area->GetLadderList(LADDER_UP);
		for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
		{
			const CNavLadder *l = *it;
			CNavArea *tops[4] = { l->m_topForwardArea, l->m_topLeftArea, l->m_topRightArea, l->m_topBehindArea };
			for (int k = 0; k < 4; k++)
				if (Index(tops[k]) >= 0)
					s_out[i].push_back(Index(tops[k]));
		}
		const NavLadderList *down = area->GetLadderList(LADDER_DOWN);
		for (NavLadderList::const_iterator it = down->begin(); it != down->end(); it++)
			if (Index((*it)->m_bottomArea) >= 0)
				s_out[i].push_back(Index((*it)->m_bottomArea));
	}
	return n;
}

// Links the nav generation left out: ledges a jump climbs, walkable seams, gaps a running jump clears
// A low passage from an area's edge on to another area, ducked (a body can't stand somewhere along it): where it comes out
static bool LsDrCrawl(const Vector &p, const Vector2D &dv, const CNavArea *area, CNavArea **out, bool say)
{
	float fz = p.z;
	bool low = false;
	*out = nullptr;
	for (float a = 8.0f; a <= 128.0f; a += 8.0f)
	{
		Vector q(p.x + dv.x * a, p.y + dv.y * a, fz + 30.0f);
		float gz;
		Vector gn;
		if (UTIL_PointContents(q) == CONTENTS_SOLID)
		{
			if (say) CONSOLE_ECHO("  %.0f: solid at %.0f %.0f %.0f\n", a, q.x, q.y, q.z);
			return false;
		}
		if (!GroundBelow(q, 80.0f, &gz, &gn) || gn.z < 0.7f || Q_fabs(gz - fz) > StepHeight || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
		{
			if (say) CONSOLE_ECHO("  %.0f: no floor / step / deadly (floor was %.0f)\n", a, fz);
			return false;
		}
		fz = gz;
		TraceResult tr;
		Vector body(q.x, q.y, gz + HalfHumanHeight + 1.0f), duck(q.x, q.y, gz + 18.0f + 1.0f);
		UTIL_TraceHull(body, body, ignore_monsters, human_hull, nullptr, &tr);
		bool lowHere = tr.fStartSolid;
		if (lowHere)
		{
			low = true;
			UTIL_TraceHull(duck, duck, ignore_monsters, head_hull, nullptr, &tr);
			if (tr.fStartSolid)
			{
				if (say) CONSOLE_ECHO("  %.0f: no room even ducked (floor %.0f, %s)\n", a, gz, tr.pHit ? STRING(tr.pHit->v.classname) : "-");
				return false;
			}
		}
		if (say) CONSOLE_ECHO("  %.0f: floor %.0f%s\n", a, gz, lowHere ? " (low)" : "");
		Vector at(q.x, q.y, gz + 8.0f);
		CNavArea *b = TheNavAreaGrid.GetNavArea(&at);
		if (b && b != area && Q_fabs(b->GetZ(&at) - gz) < StepHeight)
		{
			*out = b;
			if (say) CONSOLE_ECHO("  -> area #%d%s\n", b->GetID(), low ? " (a crawl)" : " (no low spot: not a crawl)");
			return low;
		}
	}
	return false;
}

static void RepairLinks(size_t n, const char *who)
{
	// ledges a jump climbs: touching areas the next one 20-56 units up (over a step, within a duck-jump),
	// the arc's hull clear - nav generation leaves them unlinked and the course stopped below them
	// (starwars' start corridor: a channel, then a 36-48 unit ledge)
	{
		int made = 0, seams = 0;
		for (size_t i = 0; i < n; i++)
		{
			CNavArea *A = s_areas[i];
			const Extent *ea = A->GetExtent();
			if (DeadlyAt(s_hurts, *A->GetCenter()))
				continue;
			for (size_t j = 0; j < n; j++)
			{
				if (i == j)
					continue;
				CNavArea *B = s_areas[j];
				const Extent *eb = B->GetExtent();
				float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
				if (dx > 4.0f || dy > 4.0f)
					continue;	// (touching: side by side, or corner to corner for a seam)
				Vector dir2;
				if (LedgeClimb(A, B, &dir2, nullptr) != 0)
				{
					if (SeamWalk(A, B))
					{
						Vector d = *B->GetCenter() - *A->GetCenter();
						A->ConnectTo(B, Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH));
						s_out[i].push_back(int(j));
						seams++;
					}
					continue;
				}
				// (Zombie Escape: a ramp's side - walked up, not jumped at)
				if (LsZeOn() && LsNavStroll(A, B))
					continue;
				NavDirType dir = Q_fabs(dir2.x) > Q_fabs(dir2.y) ? (dir2.x > 0 ? EAST : WEST) : (dir2.y > 0 ? SOUTH : NORTH);
				A->ConnectTo(B, dir);
				s_out[i].push_back(int(j));
				made++;
			}
		}
		if (made || seams)
			CONSOLE_ECHO("Loner-Strike deathrun: %d ledges a jump climbs and %d walkable seams linked\n", made, seams);
	}

	// gaps a running jump clears, linked on this nav too (a nav learned without course learning -
	// or by hand - has none): from every edge of every area, every step along it, the jump check
	// the learner uses; a landing on another area not linked yet gets a one-way link
	{
		s_learnHurts = s_hurts;
		int made = 0;
		for (size_t i = 0; i < n && made < 2000; i++)
		{
			CNavArea *area = s_areas[i];
			if (DeadlyAt(s_hurts, *area->GetCenter()))
				continue;
			const Extent *e = area->GetExtent();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				bool ns = dir == NORTH || dir == SOUTH;
				// (a run-up: the area's depth that way - or, on a narrow lip at the gap's edge, the floor behind it: dojo's
				// strips have a 25-unit lip at the pit, the takeoff for its 175-unit duck-jump; from the strip itself, a lip
				// further back, it's 200 and only a strafe jump's)
				float depth = ns ? e->hi.y - e->lo.y : e->hi.x - e->lo.x;
				bool narrow = depth < 2.0f * GenerationStepSize - 1.0f;
				float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
				CNavArea *lastTo = nullptr;
				for (float t = from + 0.5f * GenerationStepSize; t < to; t += GenerationStepSize)
				{
					Vector p;
					p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x) - (dir == EAST ? 1.0f : -1.0f) * 0.5f * GenerationStepSize;
					p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) - (dir == SOUTH ? 1.0f : -1.0f) * 0.5f * GenerationStepSize : t;
					p.z = area->GetZ(&p);
					Vector land, nrm;
					// (floor just past the edge: no gap here)
					Vector2D dv;
					DirectionToVector2D((NavDirType)dir, &dv);
					float gz;
					Vector past(p.x + dv.x * GenerationStepSize, p.y + dv.y * GenerationStepSize, p.z + 24.0f);
					if (GroundBelow(past, 84.0f, &gz, &nrm) && !DeadlyAt(s_hurts, Vector(past.x, past.y, gz)))
						continue;
					// (from the floor itself: an area's height can sit a few units off it - dojo's lip reads 4 below its top, and
					// the jump check found no room to stand there)
					{
						float fz;
						Vector fn;
						if (GroundBelow(Vector(p.x, p.y, p.z + 40.0f), 80.0f, &fz, &fn))
							p.z = fz;
					}
					// (every pace the learner judges at - a hop from a narrow pillar wants no run-up; a full jump does, from the
					// floor behind a narrow lip)
					bool runup = !narrow || RunupBehind(p, dv), jumped = false;
					for (float sp : s_jumpPaces)
					{
						s_jumpSpeed = sp;
						jumped = GapJumpAt(p, dir, runup, &land, &nrm, false);
						s_jumpSpeed = 0.0f;
						if (jumped)
							break;
					}
					if (!jumped)
						continue;
					// (the landing's checked out to where a running jump really comes down: a near-edge landing just short of
					// the far area's first step is on it a moment later)
					CNavArea *dest = nullptr;
					for (float on = 0.0f; on <= GenerationStepSize + 0.1f && !dest; on += 0.5f * GenerationStepSize)
					{
						Vector at(land.x + dv.x * on, land.y + dv.y * on, land.z + 8.0f);
						dest = TheNavAreaGrid.GetNavArea(&at);
						if (dest && Q_fabs(dest->GetZ(&at) - land.z) > StepHeight)
							dest = nullptr;
					}
					if (dest && dest != area && area->IsConnected(dest, NUM_DIRECTIONS))
						s_runJumps.insert(std::make_pair(area->GetID(), dest->GetID()));	// (a learned link a running jump makes too)
					if (!dest || dest == area || dest == lastTo || area->IsConnected(dest, NUM_DIRECTIONS) || DeadlyAt(s_hurts, *dest->GetCenter()))
						continue;
					// (only across a real gap: the areas don't touch)
					const Extent *f = dest->GetExtent();
					float sep = Q_max(Q_max(f->lo.x - e->hi.x, e->lo.x - f->hi.x), Q_max(f->lo.y - e->hi.y, e->lo.y - f->hi.y));
					if (sep <= 10.0f)
						continue;
					area->ConnectTo(dest, (NavDirType)dir);
					int j = Index(dest);
					if (j >= 0)
						s_out[i].push_back(j);
					s_runJumps.insert(std::make_pair(area->GetID(), dest->GetID()));
					lastTo = dest;
					made++;
				}
			}
		}
		if (made)
			CONSOLE_ECHO("Loner-Strike deathrun: %d gap links made on this nav\n", made);
	}

	// drops a player lives through: into water, which takes the fall (no fall damage landing in it), down through a
	// floor that breaks when it's landed on - deathrun_starwars' way on is a pane at the end of its channel, a shaft behind
	// it through a glass floor into a pool 750 units down; the course stopped at the pane
	{
		std::vector<Box> pools;
		for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr;)
			if (pW->pev->skin == CONTENTS_WATER && pW->pev->dmg <= 0.0f)
			{
				Box b;
				b.lo = pW->pev->absmin;
				b.hi = pW->pev->absmax;
				pools.push_back(b);
			}
		int made = 0;
		for (size_t i = 0; i < n && !pools.empty() && made < 200; i++)
		{
			CNavArea *area = s_areas[i];
			if (DeadlyAt(s_hurts, *area->GetCenter()))
				continue;
			const Extent *e = area->GetExtent();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				bool ns = dir == NORTH || dir == SOUTH;
				Vector2D dv;
				DirectionToVector2D((NavDirType)dir, &dv);
				float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
				CNavArea *lastTo = nullptr;
				for (float t = from + 0.5f * GenerationStepSize; t < to; t += GenerationStepSize)
				{
					Vector p;
					p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x);
					p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) : t;
					p.z = area->GetZ(&p);
					// (the shaft's middle, a step past the edge: open, no floor near)
					Vector q(p.x + dv.x * GenerationStepSize, p.y + dv.y * GenerationStepSize, p.z + HalfHumanHeight);
					float gz;
					Vector nrm;
					if (GroundBelow(q, HalfHumanHeight + 84.0f, &gz, &nrm))
						continue;
					if (UTIL_PointContents(q) == CONTENTS_SOLID)
						continue;
					TraceResult tr;
					// (down, through what breaks when landed on)
					Vector start = q, down(q.x, q.y, q.z - 4096.0f);
					edict_t *ignore = nullptr;
					bool hit = false;
					for (int tries = 0; tries < 4 && !hit; tries++)
					{
						UTIL_TraceLine(start, down, ignore_monsters, dont_ignore_glass, ignore, &tr);
						if (tr.fStartSolid || tr.flFraction >= 1.0f)
							break;
						CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
						if (pHit && FClassnameIs(pHit->pev, "func_breakable") && pHit->pev->takedamage != DAMAGE_NO
							&& (pHit->pev->spawnflags & (SF_BREAK_TOUCH | SF_BREAK_PRESSURE)))
						{
							ignore = tr.pHit;
							start = tr.vecEndPos - Vector(0, 0, 1.0f);
							continue;
						}
						hit = true;
					}
					if (!hit || tr.vecPlaneNormal.z < 0.7f)
						continue;
					Vector land = tr.vecEndPos;
					if (p.z - land.z <= DeathDrop || DeadlyAt(s_hurts, land))
						continue;	// (a short drop: the nav's own; a deadly floor: no)
					bool wet = false;
					for (const Box &b : pools)
						if (land.x > b.lo.x && land.x < b.hi.x && land.y > b.lo.y && land.y < b.hi.y && land.z + 1.0f < b.hi.z && land.z + 8.0f > b.lo.z)
							wet = true;
					if (!wet)
						continue;
					Vector at = land + Vector(0, 0, 8.0f);
					CNavArea *dest = TheNavAreaGrid.GetNavArea(&at);
					if (!dest || dest == area || dest == lastTo || area->IsConnected(dest, NUM_DIRECTIONS) || DeadlyAt(s_hurts, *dest->GetCenter())
						|| Q_fabs(dest->GetZ(&at) - land.z) > StepHeight)
						continue;
					area->ConnectTo(dest, (NavDirType)dir);
					int j = Index(dest);
					if (j >= 0)
						s_out[i].push_back(j);
					lastTo = dest;
					made++;
				}
			}
		}
		if (made)
			CONSOLE_ECHO("Loner-Strike deathrun: %d drops into water linked\n", made);
	}

	// (deathrun's: its runners duck through, LsDrDrive)
	if (!Q_strcmp(who, "deathrun"))
	// low passages walked crouched where the nav has no floor learned - a gap between two areas a body gets through only
	// ducking: dojo's way on from under its log is a 50-unit crawl under the log's housing (ceiling ~44 over the floor)
	// up onto the ledge beyond; the learner left it out, the course stopped under the log
	{
		if (s_crouchMadeFor != g_lsNavLoads)
		{
			s_crouchMade.clear();
			s_crouchMadeFor = g_lsNavLoads;
		}
		s_crouchLinks.insert(s_crouchMade.begin(), s_crouchMade.end());
		int made = 0;
		for (size_t i = 0; i < n && made < 200; i++)
		{
			CNavArea *area = s_areas[i];
			if (DeadlyAt(s_hurts, *area->GetCenter()))
				continue;
			const Extent *e = area->GetExtent();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				bool ns = dir == NORTH || dir == SOUTH;
				Vector2D dv;
				DirectionToVector2D((NavDirType)dir, &dv);
				float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
				CNavArea *lastTo = nullptr;
				for (float t = from + 0.5f * GenerationStepSize; t < to; t += GenerationStepSize)
				{
					Vector p;
					p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x) - dv.x * 4.0f;
					p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) - dv.y * 4.0f : t;
					p.z = area->GetZ(&p);
					CNavArea *dest = nullptr;
					bool ok = LsDrCrawl(p, dv, area, &dest, false);
					if (!ok || !dest || dest == lastTo || area->IsConnected(dest, NUM_DIRECTIONS) || DeadlyAt(s_hurts, *dest->GetCenter()))
						continue;
					area->ConnectTo(dest, (NavDirType)dir);
					int j = Index(dest);
					if (j >= 0)
						s_out[i].push_back(j);
					s_crouchLinks.insert(std::make_pair(area->GetID(), dest->GetID()));
					s_crouchMade.insert(std::make_pair(area->GetID(), dest->GetID()));
					lastTo = dest;
					made++;
				}
			}
		}
		if (made)
			CONSOLE_ECHO("Loner-Strike deathrun: %d low passages linked (crouched)\n", made);
	}

	// wider ones, a strafe or a long jump's (cs_bot_ls_airmove.cpp): for the bots who can make them
	LsAirLinksClear();
	{
		// (built again on the same nav - Death Race, once the rides' links are read: the ones made last time are linked
		// already, kept as they were by LsAirLinksClear, and out of the course's own links unless they were course links)
		std::vector<LsAirMadeLink> kept;
		LsAirLinksMade(&kept);
		for (const LsAirMadeLink &m : kept)
		{
			int a = (m.from >= 0 && size_t(m.from) < s_idx.size()) ? s_idx[m.from] : -1;
			int b = (m.to >= 0 && size_t(m.to) < s_idx.size()) ? s_idx[m.to] : -1;
			if (a >= 0 && b >= 0 && !m.course)
				s_out[a].erase(std::remove(s_out[a].begin(), s_out[a].end(), b), s_out[a].end());
		}
		int made = 0;
		for (size_t i = 0; i < n && made < 400; i++)
		{
			CNavArea *area = s_areas[i];
			if (DeadlyAt(s_hurts, *area->GetCenter()))
				continue;
			const Extent *e = area->GetExtent();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				bool ns = dir == NORTH || dir == SOUTH;
				Vector2D dv;
				DirectionToVector2D((NavDirType)dir, &dv);
				float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
				CNavArea *lastTo = nullptr;
				for (float t = from + 0.5f * GenerationStepSize; t < to; t += GenerationStepSize)
				{
					Vector p, land;
					p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x) - dv.x * 12.0f;
					p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) - dv.y * 12.0f : t;
					p.z = area->GetZ(&p);
					if (!LsAirLongGap(p, dv, &land))
						continue;
					Vector at = land + Vector(0, 0, 8.0f);
					CNavArea *dest = TheNavAreaGrid.GetNavArea(&at);
					if (!dest || dest == area || dest == lastTo || DeadlyAt(s_hurts, *dest->GetCenter()) || Q_fabs(dest->GetZ(&at) - land.z) > 24.0f)
						continue;
					if (s_runJumps.count(std::make_pair(area->GetID(), dest->GetID())))
					{
						lastTo = dest;
						continue;	// (a running jump makes it from somewhere along this edge: everybody's, not a strafe jump's -
									// dojo's runners were turned back from the crossing out of their building as "can't make that jump")
					}
					if (area->IsConnected(dest, NUM_DIRECTIONS))
					{
						// (linked already - learned with the strafe jumps on: still only for those who make it)
						if (LsDrSeparated(area, dest) && (land - p).Make2D().Length() > 210.0f && !LsAirLongHas(area->GetID(), dest->GetID()))
							LsAirLongAdd(area->GetID(), dest->GetID(), p, dv);
						lastTo = dest;
						continue;
					}
					// (in the course's own links, s_out, only when an average runner makes it: then the map's built for that
					// jump and the course goes on past it - dojo's stops short of it without, its runners going back and forth)
					area->ConnectTo(dest, (NavDirType)dir);
					if (LsAirLongAdd(area->GetID(), dest->GetID(), p, dv, true) == 2)
					{
						int j = Index(dest);
						if (j >= 0)
							s_out[i].push_back(j);
					}
					lastTo = dest;
					made++;
				}
			}
		}
		if (made)
			CONSOLE_ECHO("Loner-Strike: %d links only a strafe jump makes\n", made);
	}
}

// (the course is judged as the map is once its crushers have rolled: a crushing train the map sends is out of the way
// while it's worked out - dojo's log rests on the floor it rolls off, and the jump from there read "no room to stand")
struct TrainsAside
{
	std::vector<CBaseEntity *> moved;
	TrainsAside()
	{
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_train")) != nullptr;)
			if (!FStringNull(pEnt->pev->targetname) && pEnt->pev->dmg >= 100.0f && pEnt->pev->solid == SOLID_BSP && pEnt->pev->velocity.IsLengthLessThan(1.0f)
				&& !LsCrusherReturns(pEnt))
			{
				pEnt->pev->solid = SOLID_NOT;
				UTIL_SetOrigin(pEnt->pev, pEnt->pev->origin);
				moved.push_back(pEnt);
			}
	}
	~TrainsAside()
	{
		for (CBaseEntity *pEnt : moved)
		{
			pEnt->pev->solid = SOLID_BSP;
			UTIL_SetOrigin(pEnt->pev, pEnt->pev->origin);
		}
	}
};
// Death Race: the two sides of a wall of death crates (the nav stops short of them on both sides) linked across,
// both ways - a way once they're shot (a hull from one floor to the other meets crates and nothing else)
// (out from a wall of death crates along an axis to the first nav area, over floor all the way: a corridor the nav has
// no areas in - one a hull just fits, which its 25-unit grid misses - up to a wall of them; dustrun's bottom corridor
// ends at two death crates no area is next to. nullptr: none, or the floor gives out)
static CNavArea *DraceAreaOut(Vector p, int axis, float sgn, Vector *at)
{
	for (float ext = 0.0f; ext <= 640.0f; ext += 16.0f)
	{
		Vector q(p.x + (axis == 0 ? sgn * ext : 0.0f), p.y + (axis == 1 ? sgn * ext : 0.0f), p.z);
		float z = 0.0f;
		Vector n(0, 0, 0);
		// (down to a jump's height under the crates' base: a floor the row stands above - badday's)
		if (!GroundBelow(q + Vector(0, 0, 24.0f), 24.0f + 40.0f + 60.0f, &z, &n) || n.z < 0.7f || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
		{
			if (cv_bot_ls_trace.value >= 2.0f)
				CONSOLE_ECHO("ls_drace wall: out from %.0f %.0f %.0f: floor gives out at %.0f %.0f (%.0f out)\n", p.x, p.y, p.z, q.x, q.y, ext);
			return nullptr;
		}
		Vector f(q.x, q.y, z + 20.0f);
		CNavArea *X = TheNavAreaGrid.GetNavArea(&f, 60.0f);
		if (X)
		{
			*at = f;
			return X;
		}
	}
	return nullptr;
}

static void DraceCrateLinks(size_t n)
{
	int crates = LsDraceCrateCount();
	// (walls of any crates: death crates shot or sacrificed open; the others - toronto's maze of freeze crates stands
	// between its course and its finish - break at the touch and are walked through, a freeze and all. One pass: a
	// death-walls-first pass lost toronto its way to the finish, and simple's dip then was the sacrifice cap)
	for (int c = 0; c < crates && s_crateLinks.size() < 800; c++)
	{
		if (!LsDraceCrateLive(c))
			continue;
		Vector lo, hi;
		LsDraceCrateBox(c, &lo, &hi);
		Vector mid = (lo + hi) * 0.5f;
		for (int axis = 0; axis < 2; axis++)
		{
			float off = (hi[axis] - lo[axis]) * 0.5f + 16.0f + 4.0f + 16.0f;
			Vector a = mid, b = mid;
			a[axis] -= off;
			b[axis] += off;
			a.z = b.z = lo.z + 40.0f;
			CNavArea *A = TheNavAreaGrid.GetNavArea(&a, 100.0f), *B = TheNavAreaGrid.GetNavArea(&b, 100.0f);
			// (no area right by it: on out along the way to one, past more crates in the row too)
			if (!A)
			{
				LsDraceCratesSolid(false);
				A = DraceAreaOut(a, axis, -1.0f, &a);
				LsDraceCratesSolid(true);
			}
			if (!B)
			{
				LsDraceCratesSolid(false);
				B = DraceAreaOut(b, axis, 1.0f, &b);
				LsDraceCratesSolid(true);
			}
			bool dbg = cv_bot_ls_trace.value >= 2.0f;
			if (dbg)
				CONSOLE_ECHO("ls_drace wall: crate %d axis %d: %s %.0f %.0f / %s %.0f %.0f\n", c, axis, A ? "area" : "none", a.x, a.y, B ? "area" : "none", b.x, b.y);
			if (!A || !B || A == B || A->IsConnected(B, NUM_DIRECTIONS))
				continue;
			int ia = Index(A), ib = Index(B);
			float za = A->GetZ(&a), zb = B->GetZ(&b);
			if (dbg)
				CONSOLE_ECHO("ls_drace wall: crate %d: areas %d %d at z %.0f %.0f%s\n", c, A->GetID(), B->GetID(), za, zb, (ia < 0 || ib < 0 || s_deadly[ia] || s_deadly[ib]) ? " (deadly)" : "");
			// (the floors each side against the crates' own base, not each other: a row standing on a strip between
			// two floors - badday's on a z 112 strip between 64 and 128 - is crossed with a jump up onto the strip
			// and a step off it. Each side within a jump below the base or a step above it)
			auto sideOk = [&](float z) { return z - lo.z >= -58.0f && z - lo.z <= 20.0f; };	// (the box is padded a unit or two)
			bool level = Q_fabs(za - zb) <= 18.0f;
			if (ia < 0 || ib < 0 || (!level && !(sideOk(za) && sideOk(zb))) || s_deadly[ia] || s_deadly[ib])
			{
				if (dbg)
					CONSOLE_ECHO("ls_drace wall: crate %d: not linked - base %.0f, level %d, sides %d %d\n", c, lo.z, level ? 1 : 0, sideOk(za) ? 1 : 0, sideOk(zb) ? 1 : 0);
				continue;
			}
			// (only crates between, one of them a death crate: the crates out of the way for the one trace, then the
			// ones the hull goes through)
			float hz = level ? 0.0f : Q_max(Q_max(za, zb), lo.z) + HalfHumanHeight + 2.0f;
			Vector from(a.x, a.y, level ? za + HalfHumanHeight + 2.0f : hz), to(b.x, b.y, level ? zb + HalfHumanHeight + 2.0f : hz);
			std::vector<int> through;
			bool death = false;
			for (int k = 0; k < crates; k++)
			{
				Vector klo, khi;
				LsDraceCrateBox(k, &klo, &khi);
				// (the ones the hull meets, or passes within a few units of: a crate a column's width aside isn't in the way)
				if (LsDraceCrateLive(k) && IsIntersectingBox(from, to, klo - Vector(12, 12, HalfHumanHeight), khi + Vector(12, 12, HalfHumanHeight)))
				{
					through.push_back(k);
					death = death || LsDraceCrateKind(k) == LSC_DEATH;
				}
			}
			LsDraceCratesSolid(false);
			TraceResult tr;
			UTIL_TraceHull(from, to, ignore_monsters, human_hull, nullptr, &tr);
			bool clear = !tr.fStartSolid && tr.flFraction >= 1.0f;
			// (a low hole - room for a ducked body only: badday's two death crates stand in a hole 62 high in a thin wall, the gap
			// between them a hull's width exactly; once one's gone, crawled through)
			bool crawl = false;
			if (!clear && level)
			{
				Vector dfrom(a.x, a.y, za + 18.0f + 2.0f), dto(b.x, b.y, zb + 18.0f + 2.0f);
				UTIL_TraceHull(dfrom, dto, ignore_monsters, head_hull, nullptr, &tr);
				crawl = clear = !tr.fStartSolid && tr.flFraction >= 1.0f;
			}
			LsDraceCratesSolid(true);
			if (dbg)
				CONSOLE_ECHO("ls_drace wall: crate %d: trace %s %.2f, %d crates through, death %d\n", c, tr.fStartSolid ? "start solid" : "frac", tr.flFraction, int(through.size()), death ? 1 : 0);
			if (!clear || through.empty())
				continue;
			NavDirType ab = axis == 0 ? EAST : SOUTH, ba = axis == 0 ? WEST : NORTH;
			A->ConnectTo(B, ab);
			B->ConnectTo(A, ba);
			s_out[ia].push_back(ib);
			s_out[ib].push_back(ia);
			CrateLink l;
			l.crates = through;
			l.at = mid;
			// (low and thin enough to duck-jump: 47 over the floor at most, 64 across)
			l.axis = axis;
			l.floorZ = Q_min(za, zb);
			l.lo = 1e9f; l.hi = -1e9f; l.latLo = 1e9f; l.latHi = -1e9f;
			float top = -1e9f;
			for (int k : through)
			{
				// (the death crates' own extent and height: the others in the row break at a touch - calle's row of gravity crates
				// beside the death crates at its deck read as a wall 96 deep, no jump; over the death crates alone it's a hurdle)
				if (death && LsDraceCrateKind(k) != LSC_DEATH)
					continue;
				Vector klo, khi;
				LsDraceCrateBox(k, &klo, &khi);
				l.lo = Q_min(l.lo, klo[axis]);
				l.hi = Q_max(l.hi, khi[axis]);
				l.latLo = Q_min(l.latLo, klo[1 - axis]);
				l.latHi = Q_max(l.latHi, khi[1 - axis]);
				top = Q_max(top, khi.z);
			}
			l.hurdle = !crawl && top - l.floorZ <= 47.0f && l.hi - l.lo <= 64.0f;
			l.crawl = crawl;
			l.top = top;
			l.a = Vector(a.x, a.y, za);
			l.b = Vector(b.x, b.y, zb);
			// (Death Race: the line walked once the crates are gone, with floor under the body by the crates - across its width, not its
			// middle only. toronto's big room hole runs down the middle column from the top walkway through a death crate hanging
			// half over the pit; through the crate's middle, its line was the column's very edge, and the edge guard held the runners
			// walking it, five real stucks in N9's first round. Moved across within the crates' span to where there's floor)
			if (LsDraceOn() && level && !crawl)
			{
				LsDraceCratesSolid(false);
				auto lineFloor = [&](float off) -> bool {
					Vector2D ab2 = (l.b - l.a).Make2D();
					float len2 = ab2.Length();
					if (len2 < 1.0f)
						return true;
					// (the stretch by the crates only: the line's ends lie out where its areas were found, off past corners)
					float u0 = (l.lo - 48.0f) - l.a[axis], u1 = (l.hi + 48.0f) - l.a[axis];
					float sgn2 = (l.b[axis] - l.a[axis]) >= 0.0f ? 1.0f : -1.0f;
					float t0 = Q_max(0.0f, Q_min(sgn2 * u0, sgn2 * u1)), t1 = Q_min(len2, Q_max(sgn2 * u0, sgn2 * u1));
					for (float t = t0; t <= t1 + 0.01f; t += 8.0f)
						for (float s : { -12.0f, 0.0f, 12.0f })
						{
							Vector p = l.a + (l.b - l.a) * (Q_min(t, len2) / len2);
							p[1 - axis] += off + s;
							float gz;
							Vector gn;
							if (!GroundBelow(Vector(p.x, p.y, p.z + 20.0f), 20.0f + 24.0f, &gz, &gn) || gn.z < 0.7f || DeadlyAt(s_hurts, Vector(p.x, p.y, gz)))
								return false;
						}
					return true;
				};
				if (!lineFloor(0.0f))
				{
					float shift = 0.0f;
					bool found = false;
					for (float off = 4.0f; off <= 40.0f && !found; off += 4.0f)
						for (float sg : { 1.0f, -1.0f })
						{
							float lat = l.a[1 - axis] + sg * off;
							if (found || lat - 16.0f < l.latLo - 1.0f || lat + 16.0f > l.latHi + 1.0f || !lineFloor(sg * off))
								continue;
							shift = sg * off;
							found = true;
						}
					if (found)
					{
						l.a[1 - axis] += shift;
						l.b[1 - axis] += shift;
					}
					if (dbg)
						CONSOLE_ECHO("ls_drace wall: crate %d: its line has no floor by the crates - %s %.0f\n", c, found ? "moved across" : "no line with floor, kept", shift);
				}
				LsDraceCratesSolid(true);
			}
			l.from = ia; l.to = ib;
			s_crateLinkOut[ia].push_back(int(s_crateLinks.size()));
			s_crateLinks.push_back(l);
			l.from = ib; l.to = ia;
			std::swap(l.a, l.b);
			s_crateLinkOut[ib].push_back(int(s_crateLinks.size()));
			s_crateLinks.push_back(l);
		}
	}
	(void)n;
}

// Death Race: ways through death crates the nav's grid has no room for - a gap a hull just fits, a maze of them.
// Each field of death crates (ones near each other) gets a fine grid (8 units): a spot is free where a player stands
// on the floor clear of every death crate by a margin; from each area round or in the field, a flood over the free
// spots to the other areas it reaches that the nav doesn't join to it: linked, walked along the flood's way
// (straightened where a straight line stays clear) - LsDrPathTick, point by point
static const float DRACE_CELL = 8.0f;
static const float DRACE_CLEAR = 16.0f + 2.5f;	// (a hull's half and a small margin from a death crate: a lane a careful player takes)

static bool DraceClear2D(const std::vector<int> &field, const Vector &p)
{
	for (int k : field)
	{
		Vector lo, hi;
		LsDraceCrateBox(k, &lo, &hi);
		if (lo.z > p.z + HumanHeight || hi.z < p.z + 1.0f)
			continue;
		// (the hull is square: clear when either axis is apart by the clearance - not the straight-line distance)
		float cx = Q_max(lo.x, Q_min(p.x, hi.x)), cy = Q_max(lo.y, Q_min(p.y, hi.y));
		if (Q_max(Q_fabs(p.x - cx), Q_fabs(p.y - cy)) < DRACE_CLEAR)
			return false;
	}
	return true;
}

// One spot of a field's grid: -2 no room (no floor, a wall, a death crate within the margin, deadly), -1 room and no area,
// else the area it's in; gz its floor
static int DraceCell(const std::vector<int> &field, float x, float y, float floorZ, float *gz)
{
	Vector p(x, y, floorZ + 40.0f);
	TraceResult tr;
	UTIL_TraceLine(p, p - Vector(0, 0, 90.0f), ignore_monsters, nullptr, &tr);
	if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f || (tr.pHit && LsDraceCrateEnt(VARS(tr.pHit))))
		return -2;
	Vector feet = tr.vecEndPos;
	if (!DraceClear2D(field, feet) || DeadlyAt(s_hurts, feet))
		return -3;
	Vector body(feet.x, feet.y, feet.z + HalfHumanHeight + 1.0f);
	UTIL_TraceHull(body, body, ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return -4;
	*gz = feet.z;
	CNavArea *A = TheNavAreaGrid.GetNavArea(&body, 60.0f);
	int ia = A ? Index(A) : -1;
	if (A && Q_fabs(A->GetZ(&feet) - feet.z) > 18.0f)
		ia = -1;
	return (ia >= 0 && !s_deadly[ia]) ? ia : -1;
}

// A spot of the grid, moved inside its cell when the middle is too near a death crate: a gap a hull just fits (calle's
// bars stand 42 from the wall - a 5 unit window for a hull's middle) falls between the 8 unit grid's middles; the
// spot keeps where in its cell it found the room (*px, *py)
static int DraceCellNudged(const std::vector<int> &field, float x, float y, float floorZ, float *gz, float *px, float *py)
{
	*px = x;
	*py = y;
	int v = DraceCell(field, x, y, floorZ, gz);
	if (v != -3)
		return v;
	static const float off[][2] = { { 2, 0 }, { -2, 0 }, { 0, 2 }, { 0, -2 }, { 2, 2 }, { -2, 2 }, { 2, -2 }, { -2, -2 },
		{ 4, 0 }, { -4, 0 }, { 0, 4 }, { 0, -4 }, { 4, 2 }, { -4, 2 }, { 4, -2 }, { -4, -2 }, { 2, 4 }, { -2, 4 }, { 2, -4 }, { -2, -4 } };
	for (const auto &o : off)
	{
		v = DraceCell(field, x + o[0], y + o[1], floorZ, gz);
		if (v >= -1)
		{
			*px = x + o[0];
			*py = y + o[1];
			return v;
		}
	}
	return -3;
}

// (Death Race, a ride's wall) a standing body at x y on the mover, carried along with it from feet z: does it meet the box on the
// way? (its middle moved along the ride, against the box grown by the hull; only touching it isn't meeting it)
static bool RideSweepHits(float x, float y, float feet, const Vector &delta, const Vector &blo, const Vector &bhi)
{
	Vector p0(x, y, feet + HalfHumanHeight);
	Vector lo = blo - Vector(16.0f, 16.0f, HalfHumanHeight), hi = bhi + Vector(16.0f, 16.0f, HalfHumanHeight);
	float t0 = 0.0f, t1 = 1.0f;
	for (int k = 0; k < 3; k++)
	{
		if (Q_fabs(delta[k]) < 0.001f)
		{
			if (p0[k] <= lo[k] || p0[k] >= hi[k])
				return false;
			continue;
		}
		float a = (lo[k] - p0[k]) / delta[k], b = (hi[k] - p0[k]) / delta[k];
		if (a > b)
			std::swap(a, b);
		t0 = Q_max(t0, a);
		t1 = Q_min(t1, b);
		if (t0 >= t1)
			return false;
	}
	return true;
}

// The spots on the mover clear of its death crates the whole ride (all of them standing: assumeLive), a rider each, the roomiest
// first; with none, the one the fewest of them are in the way of (*sac, its crates in *sacCrates, the first met first)
static void RideWallSpots(const RideWall &W, bool assumeLive, std::vector<Vector2D> *spots, Vector2D *sac, std::vector<int> *sacCrates)
{
	spots->clear();
	if (sacCrates)
		sacCrates->clear();
	Vector mid = (W.lo + W.hi) * 0.5f;
	struct Cand { Vector2D at; float room; int hits; };
	std::vector<Cand> cands;
	for (float x = W.lo.x + 16.0f; x <= W.hi.x - 16.0f + 0.01f; x += 4.0f)
		for (float y = W.lo.y + 16.0f; y <= W.hi.y - 16.0f + 0.01f; y += 4.0f)
		{
			// (room: from the mover's edges and the crates it passes by - a rider stands within a few units of its spot)
			float room = Q_min(Q_min(x - W.lo.x, W.hi.x - x), Q_min(y - W.lo.y, W.hi.y - y)) - 16.0f;
			int hits = 0;
			for (int k : W.sweep)
			{
				if (!assumeLive && !LsDraceCrateLive(k))
					continue;
				Vector clo, chi;
				LsDraceCrateBox(k, &clo, &chi);
				if (RideSweepHits(x, y, W.lo.z, W.delta, clo, chi))
				{
					hits++;
					continue;
				}
				float gx = Q_max(clo.x - (x + 16.0f), (x - 16.0f) - chi.x), gy = Q_max(clo.y - (y + 16.0f), (y - 16.0f) - chi.y);
				room = Q_min(room, Q_max(gx, gy));
			}
			cands.push_back({ Vector2D(x - mid.x, y - mid.y), room, hits });
		}
	std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) { return a.hits != b.hits ? a.hits < b.hits : a.room > b.room; });
	for (const Cand &c : cands)
	{
		if (c.hits > 0 || c.room < 6.0f)
			continue;
		bool apart = true;
		for (const Vector2D &o : *spots)
			apart = apart && Q_max(Q_fabs(o.x - c.at.x), Q_fabs(o.y - c.at.y)) >= 34.0f;
		if (apart)
			spots->push_back(c.at);
	}
	if (sac && !cands.empty())
	{
		*sac = cands[0].at;
		if (sacCrates)
		{
			std::vector<std::pair<float, int>> met;
			for (int k : W.sweep)
			{
				if (!assumeLive && !LsDraceCrateLive(k))
					continue;
				Vector clo, chi;
				LsDraceCrateBox(k, &clo, &chi);
				if (RideSweepHits(mid.x + sac->x, mid.y + sac->y, W.lo.z, W.delta, clo, chi))
					met.push_back(std::make_pair(-(W.delta.z <= 0.0f ? chi.z : -clo.z), k));	// (down: the highest first)
			}
			std::sort(met.begin(), met.end());
			for (const auto &m : met)
				sacCrates->push_back(m.second);
		}
	}
}

// (the wall's crates as they stand: the walk's, then - no clear spot on it - the ones under the spot with the fewest)
// (Death Race) the mover gone from the stop it's boarded at: no floor where its top stands there - the shaft open under its doorway
static bool RideAwayFromStop(const RideWall &W)
{
	Vector c((W.lo.x + W.hi.x) * 0.5f, (W.lo.y + W.hi.y) * 0.5f, W.lo.z + 40.0f);
	float gz;
	Vector gn;
	return !GroundBelow(c, 40.0f + 48.0f, &gz, &gn);
}
static void RideWallRefresh(RideWall &W, bool force = false)
{
	float now = gpGlobals->time;
	if (!force && now - W.spotsAt < 0.25f && W.spotsAt <= now)
		return;
	W.spotsAt = now;
	std::vector<int> col;
	RideWallSpots(W, false, &W.spots, &W.sacSpot, &col);
	W.hasSac = W.spots.empty() && !col.empty();
	if (W.link < 0 || size_t(W.link) >= s_crateLinks.size())
		return;
	CrateLink &L = s_crateLinks[W.link];
	L.crates = W.walk;
	if (W.spots.empty())
		L.crates.insert(L.crates.end(), col.begin(), col.end());
}

static bool RideWalkCrate(int w, int c)
{
	return w >= 0 && size_t(w) < s_rideWalls.size() && std::find(s_rideWalls[w].walk.begin(), s_rideWalls[w].walk.end(), c) != s_rideWalls[w].walk.end();
}

// Death Race: the rides' walls (RideWall), once the rides are read - each a crate link on the ride's own link, so the wall's wait,
// shots, HE and sacrifices work on it as on any other
static int DraceRideWalls()
{
	s_rideWalls.clear();
	s_rideWalks.clear();
	std::vector<std::pair<CNavArea *, CNavArea *>> pairs;
	std::vector<Vector> g;
	int n = LsRideLinkGeom(&pairs, &g);
	int crates = LsDraceCrateCount();
	bool dbg = cv_bot_ls_trace.value >= 2.0f;
	for (int k = 0; k < n && s_crateLinks.size() < 800; k++)
	{
		RideWall W;
		W.from = pairs[k].first;
		W.to = pairs[k].second;
		W.board = g[k * 5];
		W.lo = g[k * 5 + 1];
		W.hi = g[k * 5 + 2];
		W.delta = g[k * 5 + 4];
		int ia = Index(W.from), ib = Index(W.to);
		{
			Vector t0(Q_max(W.lo.x + 20.0f, Q_min(W.board.x, W.hi.x - 20.0f)), Q_max(W.lo.y + 20.0f, Q_min(W.board.y, W.hi.y - 20.0f)), W.lo.z);
			s_rideWalks.push_back(std::make_pair(W.board, t0));
		}
		if (ia < 0 || ib < 0 || CrateLinkOf(ia, ib) >= 0)
			continue;
		// what it sweeps: the mover's top, a body's height over it, along the ride
		Vector slo = W.lo, shi = W.hi;
		shi.z = W.lo.z + HumanHeight;
		for (int a = 0; a < 3; a++)
		{
			slo[a] = Q_min(slo[a], slo[a] + W.delta[a]);
			shi[a] = Q_max(shi[a], shi[a] + W.delta[a]);
		}
		for (int c = 0; c < crates; c++)
		{
			if (LsDraceCrateKind(c) != LSC_DEATH)
				continue;
			Vector clo, chi;
			LsDraceCrateBox(c, &clo, &chi);
			if (clo.x < shi.x && chi.x > slo.x && clo.y < shi.y && chi.y > slo.y && clo.z < shi.z && chi.z > slo.z)
				W.sweep.push_back(c);
		}
		// the walk onto it: from where it's boarded to the near side of its top; a way round the crates on it for a body - a line beside
		// it, clear of them by a careful margin and of the walls (doors aside: they're open when it's boarded) - or they're in the way
		float feet = W.board.z;
		Vector tgt(Q_max(W.lo.x + 20.0f, Q_min(W.board.x, W.hi.x - 20.0f)), Q_max(W.lo.y + 20.0f, Q_min(W.board.y, W.hi.y - 20.0f)), W.lo.z);
		Vector2D dir = (tgt - W.board).Make2D();
		float len = dir.Length();
		dir = len > 1.0f ? dir / len : Vector2D(1, 0);
		Vector2D perp(-dir.y, dir.x);
		auto clearOf = [&](float x, float y, float z) {
			float c = 64.0f;
			for (int kc = 0; kc < crates; kc++)
			{
				if (LsDraceCrateKind(kc) != LSC_DEATH)
					continue;
				Vector clo, chi;
				LsDraceCrateBox(kc, &clo, &chi);
				if (clo.z >= z + HumanHeight || chi.z <= z + 1.0f)
					continue;
				float cx = Q_max(clo.x, Q_min(x, chi.x)), cy = Q_max(clo.y, Q_min(y, chi.y));
				c = Q_min(c, Q_max(Q_fabs(x - cx), Q_fabs(y - cy)));
			}
			return c;
		};
		auto hullClear = [&](const Vector &a, const Vector &b) {
			edict_t *ign = nullptr;
			Vector from = a;
			LsDraceCratesSolid(false);
			bool ok = false;
			for (int t = 0; t < 6; t++)
			{
				TraceResult tr;
				UTIL_TraceHull(from, b, ignore_monsters, human_hull, ign, &tr);
				if (tr.fStartSolid && !ign)
					break;
				if (tr.flFraction >= 1.0f)
				{
					ok = true;
					break;
				}
				// (a door or a breakable on the way: past it)
				if (!tr.pHit || FNullEnt(tr.pHit) || tr.pHit == INDEXENT(0) || !(FClassnameIs(VARS(tr.pHit), "func_door") || FClassnameIs(VARS(tr.pHit), "func_door_rotating")
					|| FClassnameIs(VARS(tr.pHit), "func_breakable")))
					break;
				ign = tr.pHit;
				from = tr.vecEndPos;
			}
			LsDraceCratesSolid(true);
			return ok;
		};
		bool round = false;
		for (float o = -56.0f; o <= 56.0f && !round; o += 4.0f)
		{
			Vector a(W.board.x + perp.x * o, W.board.y + perp.y * o, feet + HalfHumanHeight + 1.0f), b(tgt.x + perp.x * o, tgt.y + perp.y * o, W.lo.z + HalfHumanHeight + 1.0f);
			bool clear = true;
			for (float t = 0.0f; t <= len && clear; t += 4.0f)
				clear = clearOf(a.x + dir.x * t, a.y + dir.y * t, feet) >= DRACE_CLEAR;
			round = clear && hullClear(a, b);
		}
		if (!round)
			for (int c = 0; c < crates; c++)
			{
				if (LsDraceCrateKind(c) != LSC_DEATH)
					continue;
				Vector clo, chi;
				LsDraceCrateBox(c, &clo, &chi);
				if (clo.z >= feet + HumanHeight || chi.z <= feet + 1.0f)
					continue;
				bool on = false;
				for (float t = 0.0f; t <= len && !on; t += 4.0f)
				{
					float x = W.board.x + dir.x * t, y = W.board.y + dir.y * t;
					float cx = Q_max(clo.x, Q_min(x, chi.x)), cy = Q_max(clo.y, Q_min(y, chi.y));
					on = Q_max(Q_fabs(x - cx), Q_fabs(y - cy)) < 17.0f;
				}
				if (on)
					W.walk.push_back(c);
			}
		W.noRound = !round;
		// (no way round and nothing on its own line: the same stop's other walks' crates are looked at after - its way in is
		// theirs, jailbreak_b2's areas either side of the lift's doorway)
		std::vector<Vector2D> all;
		RideWallSpots(W, true, &all, nullptr, nullptr);
		if (dbg)
			CONSOLE_ECHO("ls_drace ride wall: link %d -> %d, %d on the walk (way round %d), %d in the sweep, %d spots clear with all of them standing\n",
				W.from->GetID(), W.to->GetID(), int(W.walk.size()), round ? 1 : 0, int(W.sweep.size()), int(all.size()));
		if (W.walk.empty() && !all.empty() && !W.noRound)
			continue;
		// where to wait: back from where it's boarded, clear of the walk's crates by a body and a little
		W.wait = W.board;
		for (float t = 0.0f; t <= 160.0f; t += 4.0f)
		{
			Vector q(W.board.x - dir.x * t, W.board.y - dir.y * t, feet);
			float gz;
			Vector gn;
			if (!GroundBelow(Vector(q.x, q.y, feet + 30.0f), 60.0f, &gz, &gn) || gn.z < 0.7f)
				break;
			W.wait = Vector(q.x, q.y, gz);
			if (clearOf(q.x, q.y, gz) >= 16.0f + 12.0f)
				break;
		}
		CrateLink l;
		l.from = ia;
		l.to = ib;
		l.ride = int(s_rideWalls.size());
		l.a = W.wait;
		l.b = tgt;
		l.axis = Q_fabs(dir.x) >= Q_fabs(dir.y) ? 0 : 1;
		l.floorZ = feet;
		l.floorAll = 1;
		l.hurdle = false;
		l.lo = 1e9f; l.hi = -1e9f; l.latLo = 1e9f; l.latHi = -1e9f;
		float top = -1e9f;
		std::vector<int> any = W.walk;
		any.insert(any.end(), W.sweep.begin(), W.sweep.end());
		for (int c : any)
		{
			Vector clo, chi;
			LsDraceCrateBox(c, &clo, &chi);
			l.lo = Q_min(l.lo, clo[l.axis]);
			l.hi = Q_max(l.hi, chi[l.axis]);
			l.latLo = Q_min(l.latLo, clo[1 - l.axis]);
			l.latHi = Q_max(l.latHi, chi[1 - l.axis]);
			top = Q_max(top, chi.z);
		}
		l.top = top;
		if (!any.empty())
		{
			Vector clo, chi;
			LsDraceCrateBox(any[0], &clo, &chi);
			l.at = (clo + chi) * 0.5f;
		}
		else
			l.at = tgt;
		l.crates = any;
		W.link = int(s_crateLinks.size());
		s_crateLinkOut[ia].push_back(W.link);
		s_crateLinks.push_back(l);
		s_rideWalls.push_back(W);
		RideWallRefresh(s_rideWalls.back(), true);
	}
	// (a walk with no way round of its own: the crates on the walks of the others boarded at the same stop - same mover box - are on its)
	for (RideWall &W : s_rideWalls)
	{
		if (!W.noRound)
			continue;
		for (const RideWall &O : s_rideWalls)
			if (&O != &W && (O.lo - W.lo).Length() < 1.0f && (O.hi - W.hi).Length() < 1.0f)
				for (int c : O.walk)
					if (std::find(W.walk.begin(), W.walk.end(), c) == W.walk.end())
						W.walk.push_back(c);
		RideWallRefresh(W, true);
	}
	// (and a wall with nothing on its walk and a clear spot after all: none)
	for (RideWall &W : s_rideWalls)
	{
		std::vector<Vector2D> all;
		RideWallSpots(W, true, &all, nullptr, nullptr);
		if (W.walk.empty() && !all.empty() && W.link >= 0 && size_t(W.link) < s_crateLinks.size())
			s_crateLinks[W.link].crates.clear();
	}
	return int(s_rideWalls.size());
}

// Death Race: a thin wall between two areas the nav left apart, its top within a duck-jump of the near floor and room over it for a
// ducked body, the far floor no higher: duck-jumped over, as a hurdle with no crates (CrateLink.wall). calle's channel ends at a wall
// a few units thick, its top 52 over the plateau before it and 44 under the ceiling, the floor past it 28 under the plateau: a
// standing body fits nowhere there, the learner never stepped across it, and the course stopped at it
static int DraceWallHurdles(size_t n)
{
	int made = 0;
	// (tests: bot_ls_learn_dbg "wh <from area id> <to area id>" - each check of that pair printed)
	int dbgA = -1, dbgB = -1;
	if (!Q_strncmp(cv_bot_ls_learn_dbg.string, "wh ", 3))
		sscanf(cv_bot_ls_learn_dbg.string + 3, "%d %d", &dbgA, &dbgB);
	for (size_t i = 0; i < n && dbgA >= 0; i++)
		if (int(s_areas[i]->GetID()) == dbgA || int(s_areas[i]->GetID()) == dbgB)
			CONSOLE_ECHO("ls_drace wh dbg area #%d: index %d, deadly %d\n", s_areas[i]->GetID(), int(i), int(s_deadly[i]));
	LsDraceCratesSolid(false);
	for (size_t i = 0; i < n && s_crateLinks.size() < 800; i++)
	{
		if (s_deadly[i])
			continue;
		CNavArea *A = s_areas[i];
		const Extent *ea = A->GetExtent();
		for (size_t j = 0; j < n; j++)
		{
			if (j == i || s_deadly[j])
				continue;
			CNavArea *B = s_areas[j];
			const Extent *eb = B->GetExtent();
			float sx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), sy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
			float sep = Q_max(sx, sy);
			bool dbg = int(A->GetID()) == dbgA && int(B->GetID()) == dbgB;
			if (dbg)
				CONSOLE_ECHO("ls_drace wh dbg #%d -> #%d: sep %.0f (%.0f %.0f), connected %d, crate link %d\n", dbgA, dbgB, sep, sx, sy, int(A->IsConnected(B, NUM_DIRECTIONS)), CrateLinkOf(int(i), int(j)));
			if (sep < 2.0f || sep > 48.0f || Q_min(sx, sy) > -16.0f || A->IsConnected(B, NUM_DIRECTIONS) || CrateLinkOf(int(i), int(j)) >= 0)
				continue;
			int ax = sx > sy ? 0 : 1, lat = 1 - ax;
			float sign = ax == 0 ? (eb->lo.x >= ea->hi.x - 0.5f ? 1.0f : -1.0f) : (eb->lo.y >= ea->hi.y - 0.5f ? 1.0f : -1.0f);
			float edgeA = ax == 0 ? (sign > 0 ? ea->hi.x : ea->lo.x) : (sign > 0 ? ea->hi.y : ea->lo.y);
			float edgeB = ax == 0 ? (sign > 0 ? eb->lo.x : eb->hi.x) : (sign > 0 ? eb->lo.y : eb->hi.y);
			float lo = Q_max(ea->lo[lat], eb->lo[lat]) + 16.0f, hi = Q_min(ea->hi[lat], eb->hi[lat]) - 16.0f;
			if (hi < lo)
			{
				float m = 0.5f * (lo + hi);
				lo = hi = m;
			}
			float runLo = 0.0f, bestLo = 0.0f, bestHi = -1.0f, bestTop = 0.0f, topSum = 0.0f;
			float fzA = 0.0f, fzB = 0.0f;
			bool in = false;
			int inN = 0;
			for (float t = lo; t <= hi + 4.1f; t += 4.0f)
			{
				bool ok = false;
				float top = 0.0f;
				if (t <= hi + 0.1f)
				{
					Vector pa, pb, mid;
					pa[ax] = edgeA - sign * 4.0f; pa[lat] = t;
					pb[ax] = edgeB + sign * 4.0f; pb[lat] = t;
					pa.z = A->GetZ(&pa);
					pb.z = B->GetZ(&pb);
					float gz;
					Vector gn;
					if (GroundBelow(Vector(pa.x, pa.y, pa.z + 30.0f), 50.0f, &gz, &gn))
						pa.z = gz;
					if (GroundBelow(Vector(pb.x, pb.y, pb.z + 30.0f), 50.0f, &gz, &gn))
						pb.z = gz;
					mid = (pa + pb) * 0.5f;
					// (blocked straight across, standing and ducked: not the plain walk's)
					TraceResult tr;
					UTIL_TraceHull(Vector(pa.x, pa.y, pa.z + 18.0f + 1.0f + StepHeight), Vector(pb.x, pb.y, pa.z + 18.0f + 1.0f + StepHeight), ignore_monsters, head_hull, nullptr, &tr);
					bool blocked = tr.fStartSolid || tr.flFraction < 1.0f;
					// (the wall's top: down from a ducked body's reach over the near floor)
					TraceResult wt;
					Vector wtop(mid.x, mid.y, pa.z + 56.0f + 1.0f);
					UTIL_TraceLine(wtop, Vector(mid.x, mid.y, pa.z - 1.0f), ignore_monsters, nullptr, &wt);
					if (dbg)
						CONSOLE_ECHO("ls_drace wh dbg t %.1f: pa %.1f %.1f %.1f pb %.1f %.1f %.1f blocked %d top trace start %d frac %.2f z %.1f nz %.2f\n", t, pa.x, pa.y, pa.z, pb.x, pb.y, pb.z,
							int(blocked), int(wt.fStartSolid), wt.flFraction, wt.vecEndPos.z, wt.vecPlaneNormal.z);
					if (blocked && !wt.fStartSolid && wt.flFraction < 1.0f && wt.vecPlaneNormal.z > 0.7f)
					{
						top = wt.vecEndPos.z;
						if (top - pa.z > StepHeight + 2.0f && top - pa.z <= 56.0f && pb.z <= pa.z + 2.0f && pb.z < top - StepHeight && pa.z - pb.z <= 64.0f)	// (not over a railing down into a pit)
						{
							// (a ducked body over the top from the near side to the far, and room for it to come down past the wall)
							Vector o1(pa.x, pa.y, top + 18.0f + 1.0f), o2(pb.x + (ax == 0 ? sign * 12.0f : 0.0f), pb.y + (ax == 1 ? sign * 12.0f : 0.0f), top + 18.0f + 1.0f);
							UTIL_TraceHull(o1, o2, ignore_monsters, head_hull, nullptr, &tr);
							ok = !tr.fStartSolid && !tr.fAllSolid && tr.flFraction >= 1.0f;
							if (dbg)
								CONSOLE_ECHO("ls_drace wh dbg   over: start %d all %d frac %.2f end %.1f %.1f %.1f\n", int(tr.fStartSolid), int(tr.fAllSolid), tr.flFraction, tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z);
							if (ok)
							{
								UTIL_TraceHull(o2, Vector(o2.x, o2.y, pb.z + 18.0f + 1.0f), ignore_monsters, head_hull, nullptr, &tr);
								ok = !tr.fStartSolid && tr.flFraction >= 1.0f && !DeadlyAt(s_hurts, pb);
								if (dbg)
									CONSOLE_ECHO("ls_drace wh dbg   down: start %d frac %.2f deadly %d\n", int(tr.fStartSolid), tr.flFraction, int(DeadlyAt(s_hurts, pb)));
							}
							if (ok)
							{
								fzA = pa.z;
								fzB = pb.z;
							}
						}
					}
				}
				if (ok && !in)
				{
					in = true;
					runLo = t;
					topSum = 0.0f;
					inN = 0;
				}
				if (ok)
				{
					topSum += top;
					inN++;
				}
				if (!ok && in)
				{
					in = false;
					if (t - 4.0f - runLo > bestHi - bestLo)
					{
						bestLo = runLo;
						bestHi = t - 4.0f;
						bestTop = topSum / Q_max(1, inN);
					}
				}
			}
			if (bestHi < bestLo)
				continue;
			float tm = 0.5f * (bestLo + bestHi);
			CrateLink l;
			l.from = int(i);
			l.to = int(j);
			l.wall = true;
			l.hurdle = true;
			l.axis = ax;
			l.lo = Q_min(edgeA, edgeB) + 1.0f;
			l.hi = Q_max(edgeA, edgeB) - 1.0f;
			l.latLo = bestLo - 16.0f;
			l.latHi = bestHi + 16.0f;
			l.floorZ = fzA;
			l.top = bestTop;
			l.floorAll = 1;
			Vector a, b;
			a[ax] = edgeA - sign * 4.0f; a[lat] = tm; a.z = fzA;
			b[ax] = edgeB + sign * 4.0f; b[lat] = tm; b.z = fzB;
			l.a = a;
			l.b = b;
			l.at = (a + b) * 0.5f;
			NavDirType dir = ax == 0 ? (sign > 0 ? EAST : WEST) : (sign > 0 ? SOUTH : NORTH);
			A->ConnectTo(B, dir);
			s_out[i].push_back(int(j));
			s_crateLinkOut[i].push_back(int(s_crateLinks.size()));
			s_crateLinks.push_back(l);
			made++;
			if (cv_bot_ls_trace.value >= 2.0f)
				CONSOLE_ECHO("ls_drace wall hurdle: #%d -> #%d, top %.0f over %.0f, down to %.0f, across %.0f..%.0f\n", A->GetID(), B->GetID(), bestTop, fzA, fzB, bestLo, bestHi);
		}
	}
	LsDraceCratesSolid(true);
	return made;
}

static int DraceSqueezes()
{
	ResetBots();	// (the runners' lane indices are into the old list)
	int crates = LsDraceCrateCount();
	// (the fields: death crates within 96 units of each other, at about the same height)
	std::vector<int> deaths, group;
	for (int c = 0; c < crates; c++)
		if (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c))
			deaths.push_back(c);
	group.assign(deaths.size(), -1);
	int groups = 0;
	for (size_t a = 0; a < deaths.size(); a++)
	{
		if (group[a] >= 0)
			continue;
		group[a] = groups;
		std::vector<size_t> stack(1, a);
		while (!stack.empty())
		{
			size_t x = stack.back();
			stack.pop_back();
			Vector xl, xh;
			LsDraceCrateBox(deaths[x], &xl, &xh);
			for (size_t b = 0; b < deaths.size(); b++)
			{
				if (group[b] >= 0)
					continue;
				Vector yl, yh;
				LsDraceCrateBox(deaths[b], &yl, &yh);
				if (yl.x > xh.x + 96.0f || yh.x < xl.x - 96.0f || yl.y > xh.y + 96.0f || yh.y < xl.y - 96.0f || Q_fabs(yl.z - xl.z) > 64.0f)
					continue;
				group[b] = groups;
				stack.push_back(b);
			}
		}
		groups++;
	}
	int made = 0;
	// (every crate out of the way while the fields are looked at: the others break at a touch - a lane goes through
	// them - and the death crates are kept clear of by distance, DraceClear2D)
	LsDraceCratesSolid(false);
	for (int g = 0; g < groups && s_squeezes.size() < 600; g++)
	{
		std::vector<int> field;
		Vector lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
		for (size_t a = 0; a < deaths.size(); a++)
			if (group[a] == g)
			{
				field.push_back(deaths[a]);
				Vector l, h;
				LsDraceCrateBox(deaths[a], &l, &h);
				for (int k = 0; k < 3; k++)
				{
					lo[k] = Q_min(lo[k], l[k]);
					hi[k] = Q_max(hi[k], h[k]);
				}
			}
		lo.x -= 96.0f; lo.y -= 96.0f; hi.x += 96.0f; hi.y += 96.0f;
		int nx = int((hi.x - lo.x) / DRACE_CELL) + 1, ny = int((hi.y - lo.y) / DRACE_CELL) + 1;
		if (nx * ny > 60000)
			continue;
		float floorZ = lo.z;
		// the spots: free (the floor there, standing room, clear of the field's death crates), and whose area
		std::vector<float> gz(nx * ny, 0.0f), gx(nx * ny, 0.0f), gy(nx * ny, 0.0f);
		std::vector<int> area(nx * ny, -2);	// -2 not free, -1 free and no area, else the area's index
		for (int y = 0; y < ny; y++)
			for (int x = 0; x < nx; x++)
			{
				int k = y * nx + x;
				area[k] = DraceCellNudged(field, lo.x + x * DRACE_CELL, lo.y + y * DRACE_CELL, floorZ, &gz[k], &gx[k], &gy[k]);
			}
		// each area's flood over the free spots to the other areas it reaches
		std::vector<int> areas;
		for (int v : area)
			if (v >= 0 && std::find(areas.begin(), areas.end(), v) == areas.end())
				areas.push_back(v);
		std::vector<int> from(nx * ny);
		for (int ia : areas)
		{
			std::fill(from.begin(), from.end(), -2);
			std::vector<int> queue;
			for (int k = 0; k < nx * ny; k++)
				if (area[k] == ia)
				{
					from[k] = -1;
					queue.push_back(k);
				}
			std::vector<int> found;
			for (size_t q = 0; q < queue.size(); q++)
			{
				int k = queue[q], x = k % nx, y = k / nx;
				static const int dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
				for (int d = 0; d < 8; d++)
				{
					int x2 = x + dx[d], y2 = y + dy[d];
					if (x2 < 0 || y2 < 0 || x2 >= nx || y2 >= ny)
						continue;
					int k2 = y2 * nx + x2;
					if (area[k2] < -1 || from[k2] != -2 || Q_fabs(gz[k2] - gz[k]) > StepHeight)
						continue;
					// (a diagonal step only past two free spots: not round a crate's corner)
					if (d >= 4 && (area[y * nx + x2] < -1 || area[y2 * nx + x] < -1))
						continue;
					from[k2] = k;
					int ib = area[k2];
					if (ib >= 0 && ib != ia)
					{
						if (std::find(found.begin(), found.end(), ib) == found.end() && !s_areas[ia]->IsConnected(s_areas[ib], NUM_DIRECTIONS))
						{
							found.push_back(ib);
							// (the way back to ia's spots, then straightened)
							std::vector<Vector> way;
							for (int c = k2; c >= 0; c = from[c])
								way.push_back(Vector(gx[c], gy[c], gz[c]));
							std::reverse(way.begin(), way.end());
							Squeeze sq;
							sq.from = ia;
							sq.to = ib;
							size_t at = 0;
							sq.pts.push_back(way[0]);
							while (at + 1 < way.size())
							{
								size_t far = at + 1;
								for (size_t t = way.size() - 1; t > at + 1; t--)
								{
									bool ok = Q_fabs(way[t].z - way[at].z) <= StepHeight;
									for (float f = 0.0f; ok && f <= 1.0f; f += 4.0f / Q_max(4.0f, (way[t] - way[at]).Length()))
									{
										Vector p = way[at] + (way[t] - way[at]) * f;
										ok = DraceClear2D(field, p);
										int cx = int((p.x - lo.x) / DRACE_CELL + 0.5f), cy = int((p.y - lo.y) / DRACE_CELL + 0.5f);
										// (its cell, or one next to it when the spots were moved inside their cells: the
										// clearance itself is DraceClear2D's)
										bool cell = false;
										for (int ey = -1; ey <= 1 && ok && !cell; ey++)
											for (int ex = -1; ex <= 1 && !cell; ex++)
											{
												int qx = cx + ex, qy = cy + ey;
												if ((ex || ey) && gx.size() && qx >= 0 && qy >= 0 && qx < nx && qy < ny && area[qy * nx + qx] >= -1
													&& (gx[qy * nx + qx] != lo.x + qx * DRACE_CELL || gy[qy * nx + qx] != lo.y + qy * DRACE_CELL))
													cell = true;	// (a moved spot next to it)
												else if (!ex && !ey && qx >= 0 && qy >= 0 && qx < nx && qy < ny && area[qy * nx + qx] >= -1)
													cell = true;
											}
										ok = ok && cell;
									}
									if (ok)
									{
										far = t;
										break;
									}
								}
								sq.pts.push_back(way[far]);
								at = far;
							}
							// (down the middle: every 16 units along it, each point moved across the way to where it's
							// furthest from the crates either side - the straightened line hugged one side, half a unit
							// off a crate's touch at calle's diagonal gaps, and runners a few units off it died there)
							if (sq.pts.size() >= 2)
							{
								std::vector<Vector> fine;
								for (size_t t = 0; t + 1 < sq.pts.size(); t++)
								{
									Vector d = sq.pts[t + 1] - sq.pts[t];
									int parts = Q_max(1, int(d.Make2D().Length() / 16.0f + 0.999f));
									for (int k = 0; k < parts; k++)
										fine.push_back(sq.pts[t] + d * (float(k) / float(parts)));
								}
								fine.push_back(sq.pts.back());
								auto clearance = [&field](const Vector &p) {
									float c = 64.0f;
									for (int kc : field)
									{
										Vector klo, khi;
										LsDraceCrateBox(kc, &klo, &khi);
										if (klo.z > p.z + HumanHeight || khi.z < p.z + 1.0f)
											continue;
										float cx = Q_max(klo.x, Q_min(p.x, khi.x)), cy = Q_max(klo.y, Q_min(p.y, khi.y));
										c = Q_min(c, Q_max(Q_fabs(p.x - cx), Q_fabs(p.y - cy)));
									}
									return c;
								};
								for (size_t t = 1; t + 1 < fine.size(); t++)
								{
									Vector2D d = (fine[t + 1] - fine[t - 1]).Make2D();
									if (d.Length() < 1.0f)
										continue;
									d = d.Normalize();
									Vector2D perp(-d.y, d.x);
									Vector best = fine[t];
									float bestC = clearance(best);
									if (bestC >= 40.0f)
										continue;	// (plenty of room: as it is)
									for (float o = -8.0f; o <= 8.0f; o += 1.0f)
									{
										Vector q(fine[t].x + perp.x * o, fine[t].y + perp.y * o, fine[t].z);
										float c = clearance(q);
										if (c <= bestC + 0.25f)
											continue;
										TraceResult ht;
										Vector body(q.x, q.y, q.z + HalfHumanHeight + 1.0f);
										UTIL_TraceHull(body, body, ignore_monsters, human_hull, nullptr, &ht);
										if (ht.fStartSolid || ht.fAllSolid)
											continue;
										float gz2;
										Vector gn2;
										if (!GroundBelow(q + Vector(0, 0, 20.0f), 20.0f + StepHeight, &gz2, &gn2) || gn2.z < 0.7f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz2)))
											continue;
										best = q;
										bestC = c;
									}
									fine[t] = best;
								}
								sq.pts = fine;
							}
							// (the room along it: the least clearance from a death crate, past the hull)
							sq.room = 64.0f;
							for (size_t t = 0; t + 1 < sq.pts.size(); t++)
								for (float f = 0.0f; f <= 1.0f; f += 4.0f / Q_max(4.0f, (sq.pts[t + 1] - sq.pts[t]).Length()))
								{
									Vector p = sq.pts[t] + (sq.pts[t + 1] - sq.pts[t]) * f;
									for (int kc : field)
									{
										Vector klo, khi;
										LsDraceCrateBox(kc, &klo, &khi);
										if (klo.z > p.z + HumanHeight || khi.z < p.z + 1.0f)
											continue;
										float cx = Q_max(klo.x, Q_min(p.x, khi.x)), cy = Q_max(klo.y, Q_min(p.y, khi.y));
										sq.room = Q_min(sq.room, Q_max(Q_fabs(p.x - cx), Q_fabs(p.y - cy)) - 16.0f);
									}
								}
							if (sq.pts.size() >= 2)
							{
								NavDirType dir = Q_fabs(sq.pts.back().x - sq.pts[0].x) > Q_fabs(sq.pts.back().y - sq.pts[0].y) ? (sq.pts.back().x > sq.pts[0].x ? EAST : WEST) : (sq.pts.back().y > sq.pts[0].y ? SOUTH : NORTH);
								s_areas[ia]->ConnectTo(s_areas[ib], dir);
								s_out[ia].push_back(ib);
								s_squeezes.push_back(sq);
								made++;
							}
						}
						continue;	// (not on through another area's spots: that area's own flood goes on from there)
					}
					queue.push_back(k2);
				}
			}
		}
	}
	LsDraceCratesSolid(true);
	return made;
}

// Death Race: narrow walks up to a finish the nav has no areas on - abo's finish room is reached from the room under it by two
// 16-wide beams rising 180 at 32 degrees, and the nav's 25-unit grid made no areas on them: the course ended in the room below,
// the finish room cut off. Round each finish button, a fine grid (8 units) of spots where a standing hull has floor (the highest
// floor between the low room and the button); from the areas well below the button, a flood over those spots to the areas by the
// button that no nav link reaches: linked as a lane (s_squeezes, a beam), walked point by point down the middle of the walk
static int DraceFinishWalks()
{
	int made = 0;
	int nb = LsDraceWinButtons();
	for (int b = 0; b < nb && s_squeezes.size() < 600; b++)
	{
		CBaseEntity *pBtn = LsDraceWinButton(b);
		if (!pBtn)
			continue;
		Vector bc = (pBtn->pev->absmin + pBtn->pev->absmax) * 0.5f;
		// (by the button: areas within 400 and up to 240 under it; well below: areas within 800 and 60 or more under the lowest of those)
		std::vector<int> nearB, lowA;
		float nearLo = 1e9f;
		for (size_t i = 0; i < s_areas.size(); i++)
		{
			const CNavArea *A = s_areas[i];
			Vector c = *A->GetCenter();
			if ((c - bc).Make2D().IsLengthLessThan(400.0f) && c.z < bc.z && c.z > bc.z - 240.0f && !s_deadly[i])
			{
				nearB.push_back(int(i));
				nearLo = Q_min(nearLo, c.z);
			}
		}
		if (nearB.empty())
			continue;
		for (size_t i = 0; i < s_areas.size(); i++)
		{
			Vector c = *s_areas[i]->GetCenter();
			if ((c - bc).Make2D().IsLengthLessThan(800.0f) && c.z < nearLo - 60.0f && c.z > nearLo - 400.0f && !s_deadly[i])
				lowA.push_back(int(i));
		}
		if (lowA.empty())
			continue;
		// (already joined by the nav, a few links round: nothing to do)
		{
			std::vector<char> seen(s_areas.size(), 0);
			std::vector<int> q(lowA.begin(), lowA.end());
			for (int v : q)
				seen[v] = 1;
			bool joined = false;
			for (size_t h = 0; h < q.size() && !joined && q.size() < 4000; h++)
				for (int w : s_out[q[h]])
				{
					if (w < 0 || size_t(w) >= seen.size() || seen[w])
						continue;
					if ((s_areas[w]->GetCenter()->Make2D() - bc.Make2D()).IsLengthGreaterThan(1200.0f))
						continue;
					seen[w] = 1;
					if (std::find(nearB.begin(), nearB.end(), w) != nearB.end())
					{
						joined = true;
						break;
					}
					q.push_back(w);
				}
			if (joined)
				continue;
		}
		Vector lo(bc.x - 800.0f, bc.y - 800.0f, nearLo - 400.0f), hi(bc.x + 800.0f, bc.y + 800.0f, bc.z);
		int nx = int((hi.x - lo.x) / DRACE_CELL) + 1, ny = int((hi.y - lo.y) / DRACE_CELL) + 1;
		LsDraceCratesSolid(false);
		// (a spot: a standing hull's highest floor there between the low areas and the button, tried from a few heights - a ceiling
		// over the low room starts a trace from the button's height in solid)
		auto stand = [&](float x, float y, float *feet) -> bool {
			for (float top = bc.z + 40.0f; top > lo.z + 40.0f; top -= 64.0f)
			{
				Vector c(x, y, top + HalfHumanHeight);
				TraceResult tr;
				UTIL_TraceHull(c, Vector(x, y, lo.z + HalfHumanHeight), ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.fAllSolid)
					continue;
				if (tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
					return false;
				if (tr.pHit && !FNullEnt(tr.pHit) && VARS(tr.pHit)->solid == SOLID_BSP && !FClassnameIs(VARS(tr.pHit), "worldspawn")
					&& !FClassnameIs(VARS(tr.pHit), "func_wall") && !FClassnameIs(VARS(tr.pHit), "func_illusionary"))
					return false;	// (a door, a mover: not a walk)
				*feet = tr.vecEndPos.z - HalfHumanHeight;
				int w = LsDraceWater(Vector(x, y, *feet + 2.0f));
				return w != CONTENTS_SLIME && w != CONTENTS_LAVA && !DeadlyAt(s_hurts, Vector(x, y, *feet));
			}
			return false;
		};
		std::vector<float> gz(nx * ny, 0.0f);
		std::vector<int> area(nx * ny, -2);
		std::vector<char> role(nx * ny, 0);	// (1 a low area's spot, 2 a spot by the button)
		for (int y = 0; y < ny; y++)
			for (int x = 0; x < nx; x++)
			{
				int k = y * nx + x;
				float px = lo.x + x * DRACE_CELL, py = lo.y + y * DRACE_CELL;
				if (!stand(px, py, &gz[k]))
					continue;
				Vector body(px, py, gz[k] + HalfHumanHeight + 1.0f);
				CNavArea *A = TheNavAreaGrid.GetNavArea(&body, 60.0f);
				int ia = A ? Index(A) : -1;
				if (A && Q_fabs(A->GetZ(&body) - gz[k]) > 18.0f)
					ia = -1;
				area[k] = ia >= 0 ? ia : -1;
				if (ia >= 0 && std::find(lowA.begin(), lowA.end(), ia) != lowA.end())
					role[k] = 1;
				else if (ia >= 0 && std::find(nearB.begin(), nearB.end(), ia) != nearB.end())
					role[k] = 2;
			}
		LsDraceCratesSolid(true);
		std::vector<int> from(nx * ny, -2), queue;
		for (int k = 0; k < nx * ny; k++)
			if (role[k] == 1)
			{
				from[k] = -1;
				queue.push_back(k);
			}
		int hit = -1;
		for (size_t q = 0; q < queue.size() && hit < 0; q++)
		{
			int k = queue[q], x = k % nx, y = k / nx;
			static const int dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
			for (int d = 0; d < 8 && hit < 0; d++)
			{
				int x2 = x + dx[d], y2 = y + dy[d];
				if (x2 < 0 || y2 < 0 || x2 >= nx || y2 >= ny)
					continue;
				int k2 = y2 * nx + x2;
				if (area[k2] < -1 || from[k2] != -2 || Q_fabs(gz[k2] - gz[k]) > StepHeight)
					continue;
				if (d >= 4 && (area[y * nx + x2] < -1 || area[y2 * nx + x] < -1))
					continue;
				from[k2] = k;
				if (role[k2] == 2)
					hit = k2;
				else
					queue.push_back(k2);
			}
		}
		if (hit < 0)
		{
			if (cv_bot_ls_trace.value >= 2.0f)
				CONSOLE_ECHO("ls_drace finish walk: button %d - no walk up from %d low areas to %d by it\n", b, int(lowA.size()), int(nearB.size()));
			continue;
		}
		std::vector<Vector> way;
		int ia = -1, ib = area[hit];
		for (int c = hit; c >= 0; c = from[c])
		{
			way.push_back(Vector(lo.x + (c % nx) * DRACE_CELL, lo.y + (c / nx) * DRACE_CELL, gz[c]));
			if (from[c] == -1)
				ia = area[c];
		}
		std::reverse(way.begin(), way.end());
		if (ia < 0 || ib < 0 || ia == ib || way.size() < 3)
			continue;
		// (every 16 units along it, each point moved across to the middle of the room a standing hull has there)
		Squeeze sq;
		sq.from = ia;
		sq.to = ib;
		std::vector<Vector> fine;
		for (size_t t = 0; t < way.size(); t += 2)
			fine.push_back(way[t]);
		if ((fine.back() - way.back()).Length() > 1.0f)
			fine.push_back(way.back());
		sq.room = 64.0f;
		LsDraceCratesSolid(false);
		for (size_t t = 1; t + 1 < fine.size(); t++)
		{
			Vector2D dd = (fine[t + 1] - fine[t - 1]).Make2D();
			if (dd.Length() < 1.0f)
				continue;
			dd = dd.Normalize();
			Vector2D perp(-dd.y, dd.x);
			float f0 = fine[t].z, lo2 = 0.0f, hi2 = 0.0f, ff;
			for (float o = -2.0f; o >= -64.0f; o -= 2.0f)
			{
				if (!stand(fine[t].x + perp.x * o, fine[t].y + perp.y * o, &ff) || Q_fabs(ff - f0) > StepHeight)
					break;
				lo2 = o;
			}
			for (float o = 2.0f; o <= 64.0f; o += 2.0f)
			{
				if (!stand(fine[t].x + perp.x * o, fine[t].y + perp.y * o, &ff) || Q_fabs(ff - f0) > StepHeight)
					break;
				hi2 = o;
			}
			float mid = (lo2 + hi2) * 0.5f;
			if (stand(fine[t].x + perp.x * mid, fine[t].y + perp.y * mid, &ff))
				fine[t] = Vector(fine[t].x + perp.x * mid, fine[t].y + perp.y * mid, ff);
			sq.room = Q_min(sq.room, (hi2 - lo2) * 0.5f);
		}
		LsDraceCratesSolid(true);
		sq.pts = fine;
		sq.beam = true;
		NavDirType dir = Q_fabs(sq.pts.back().x - sq.pts[0].x) > Q_fabs(sq.pts.back().y - sq.pts[0].y) ? (sq.pts.back().x > sq.pts[0].x ? EAST : WEST) : (sq.pts.back().y > sq.pts[0].y ? SOUTH : NORTH);
		s_areas[ia]->ConnectTo(s_areas[ib], dir);
		s_out[ia].push_back(ib);
		s_squeezes.push_back(sq);
		made++;
		CONSOLE_ECHO("Loner-Strike Death Race: a walk up to finish button %d - area %d -> %d, %d points, %.0f up, room %.0f\n", b, s_areas[ia]->GetID(), s_areas[ib]->GetID(),
			int(sq.pts.size()), sq.pts.back().z - sq.pts[0].z, sq.room);
	}
	return made;
}

// Death Race: beams and narrow walks across slime or lava the nav has no areas on - abo's second pool is crossed by two
// diagonal beams, and the nav's square areas only covered the pool's floor under the slime: the course ran into the slime
// and runners tried to jump 288 across it. Each pool gets a fine grid (8 units) of spots where a standing hull has dry
// floor; from each area round it, a flood over those spots to the areas across the pool the nav doesn't join to it: linked
// as a lane (s_squeezes), walked point by point down the middle of the walk
static int DraceSlimeBeams()
{
	int made = 0;
	for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr && s_squeezes.size() < 600;)
	{
		Vector wlo = pW->pev->absmin, whi = pW->pev->absmax;
		int kind = LsDraceWater(Vector((wlo.x + whi.x) * 0.5f, (wlo.y + whi.y) * 0.5f, whi.z - 2.0f));
		if (kind != CONTENTS_SLIME && kind != CONTENTS_LAVA)
			continue;
		Vector lo(wlo.x - 96.0f, wlo.y - 96.0f, wlo.z), hi(whi.x + 96.0f, whi.y + 96.0f, whi.z);
		int nx = int((hi.x - lo.x) / DRACE_CELL) + 1, ny = int((hi.y - lo.y) / DRACE_CELL) + 1;
		if (nx * ny > 40000)
			continue;
		// (a spot: a standing hull's floor there, dry, no higher than 160 over the pool's top)
		auto stand = [&](float x, float y, float *feet) -> bool {
			Vector c(x, y, whi.z + 160.0f + HalfHumanHeight);
			TraceResult tr;
			UTIL_TraceHull(c, Vector(x, y, wlo.z - 4.0f + HalfHumanHeight), ignore_monsters, human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
				return false;
			if (tr.pHit && !FNullEnt(tr.pHit) && (LsDraceCrateEnt(VARS(tr.pHit)) || (VARS(tr.pHit)->solid == SOLID_BSP && !FClassnameIs(VARS(tr.pHit), "worldspawn")
				&& !FClassnameIs(VARS(tr.pHit), "func_wall") && !FClassnameIs(VARS(tr.pHit), "func_illusionary"))))
				return false;	// (a crate, a door: not a walk)
			*feet = tr.vecEndPos.z - HalfHumanHeight;
			int w = LsDraceWater(Vector(x, y, *feet + 2.0f));
			return w != CONTENTS_SLIME && w != CONTENTS_LAVA && !DeadlyAt(s_hurts, Vector(x, y, *feet));
		};
		std::vector<float> gz(nx * ny, 0.0f);
		std::vector<int> area(nx * ny, -2);
		int overPool = 0;
		for (int y = 0; y < ny; y++)
			for (int x = 0; x < nx; x++)
			{
				int k = y * nx + x;
				float px = lo.x + x * DRACE_CELL, py = lo.y + y * DRACE_CELL;
				if (!stand(px, py, &gz[k]))
					continue;
				Vector body(px, py, gz[k] + HalfHumanHeight + 1.0f);
				CNavArea *A = TheNavAreaGrid.GetNavArea(&body, 60.0f);
				int ia = A ? Index(A) : -1;
				if (A && Q_fabs(A->GetZ(&body) - gz[k]) > 18.0f)
					ia = -1;
				area[k] = (ia >= 0 && !s_deadly[ia]) ? ia : -1;
				if (px > wlo.x && px < whi.x && py > wlo.y && py < whi.y && area[k] == -1)
					overPool++;
			}
		if (!overPool)
			continue;	// (no walk over it)
		std::vector<int> areas;
		for (int v : area)
			if (v >= 0 && std::find(areas.begin(), areas.end(), v) == areas.end())
				areas.push_back(v);
		std::vector<int> from(nx * ny);
		auto cellFree = [&](const Vector &p) -> bool {
			int cx = int((p.x - lo.x) / DRACE_CELL + 0.5f), cy = int((p.y - lo.y) / DRACE_CELL + 0.5f);
			return cx >= 0 && cy >= 0 && cx < nx && cy < ny && area[cy * nx + cx] >= -1 && Q_fabs(gz[cy * nx + cx] - p.z) <= StepHeight;
		};
		for (int ia : areas)
		{
			std::fill(from.begin(), from.end(), -2);
			std::vector<int> queue;
			for (int k = 0; k < nx * ny; k++)
				if (area[k] == ia)
				{
					from[k] = -1;
					queue.push_back(k);
				}
			std::vector<int> found;
			int crossed = 0;	// (the nearest two across, from each area: the flood goes on along the far rim to every area there)
			for (size_t q = 0; q < queue.size() && crossed < 2; q++)
			{
				int k = queue[q], x = k % nx, y = k / nx;
				static const int dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
				for (int d = 0; d < 8; d++)
				{
					int x2 = x + dx[d], y2 = y + dy[d];
					if (x2 < 0 || y2 < 0 || x2 >= nx || y2 >= ny)
						continue;
					int k2 = y2 * nx + x2;
					if (area[k2] < -1 || from[k2] != -2 || Q_fabs(gz[k2] - gz[k]) > StepHeight)
						continue;
					if (d >= 4 && (area[y * nx + x2] < -1 || area[y2 * nx + x] < -1))
						continue;
					from[k2] = k;
					int ib = area[k2];
					if (ib >= 0 && ib != ia)
					{
						if (std::find(found.begin(), found.end(), ib) == found.end() && !s_areas[ia]->IsConnected(s_areas[ib], NUM_DIRECTIONS))
						{
							found.push_back(ib);	// (tried: once a pair)
							std::vector<Vector> way;
							bool crosses = false;
							for (int c = k2; c >= 0; c = from[c])
							{
								float px = lo.x + (c % nx) * DRACE_CELL, py = lo.y + (c / nx) * DRACE_CELL;
								way.push_back(Vector(px, py, gz[c]));
								if (px > wlo.x && px < whi.x && py > wlo.y && py < whi.y && area[c] == -1)
									crosses = true;
							}
							std::reverse(way.begin(), way.end());
							if (!crosses || way.size() < 3)
								continue;	// (round the rim, not over the pool: the nav has those)
							// (straightened where a straight line stays on the walk)
							Squeeze sq;
							sq.from = ia;
							sq.to = ib;
							sq.pts.push_back(way[0]);
							size_t at = 0;
							while (at + 1 < way.size())
							{
								size_t far = at + 1;
								for (size_t t = way.size() - 1; t > at + 1; t--)
								{
									bool ok = Q_fabs(way[t].z - way[at].z) <= StepHeight;
									for (float f = 0.0f; ok && f <= 1.0f; f += 4.0f / Q_max(4.0f, (way[t] - way[at]).Length()))
										ok = cellFree(way[at] + (way[t] - way[at]) * f);
									if (ok)
									{
										far = t;
										break;
									}
								}
								sq.pts.push_back(way[far]);
								at = far;
							}
							// (down the middle of the walk: every 16 units, each point moved across to the middle of the room
							// a standing hull has there - the room either side is the lane's)
							std::vector<Vector> fine;
							for (size_t t = 0; t + 1 < sq.pts.size(); t++)
							{
								Vector dd = sq.pts[t + 1] - sq.pts[t];
								int parts = Q_max(1, int(dd.Make2D().Length() / 16.0f + 0.999f));
								for (int pk = 0; pk < parts; pk++)
									fine.push_back(sq.pts[t] + dd * (float(pk) / float(parts)));
							}
							fine.push_back(sq.pts.back());
							sq.room = 64.0f;
							for (size_t t = 1; t + 1 < fine.size(); t++)
							{
								Vector2D dd = (fine[t + 1] - fine[t - 1]).Make2D();
								if (dd.Length() < 1.0f)
									continue;
								dd = dd.Normalize();
								Vector2D perp(-dd.y, dd.x);
								float f0;
								if (!stand(fine[t].x, fine[t].y, &f0))
									continue;
								float lo2 = 0.0f, hi2 = 0.0f;
								for (float o = -2.0f; o >= -64.0f; o -= 2.0f)
								{
									float ff;
									if (!stand(fine[t].x + perp.x * o, fine[t].y + perp.y * o, &ff) || Q_fabs(ff - f0) > StepHeight)
										break;
									lo2 = o;
								}
								for (float o = 2.0f; o <= 64.0f; o += 2.0f)
								{
									float ff;
									if (!stand(fine[t].x + perp.x * o, fine[t].y + perp.y * o, &ff) || Q_fabs(ff - f0) > StepHeight)
										break;
									hi2 = o;
								}
								float mid = (lo2 + hi2) * 0.5f;
								float ff;
								Vector q(fine[t].x + perp.x * mid, fine[t].y + perp.y * mid, f0);
								if (stand(q.x, q.y, &ff))
									fine[t] = Vector(q.x, q.y, ff);
								if (fine[t].x > wlo.x && fine[t].x < whi.x && fine[t].y > wlo.y && fine[t].y < whi.y)
									sq.room = Q_min(sq.room, (hi2 - lo2) * 0.5f);
							}
							sq.pts = fine;
							sq.beam = true;
							// (a walk over the pool, not along its rim: somewhere on it the liquid lies on both sides of it)
							int bothSides = 0;
							for (size_t t = 1; t + 1 < fine.size(); t++)
							{
								Vector2D dd = (fine[t + 1] - fine[t - 1]).Make2D();
								if (dd.Length() < 1.0f)
									continue;
								dd = dd.Normalize();
								int wl = LsDraceWater(Vector(fine[t].x - dd.y * 48.0f, fine[t].y + dd.x * 48.0f, whi.z - 2.0f));
								int wr = LsDraceWater(Vector(fine[t].x + dd.y * 48.0f, fine[t].y - dd.x * 48.0f, whi.z - 2.0f));
								if ((wl == CONTENTS_SLIME || wl == CONTENTS_LAVA) && (wr == CONTENTS_SLIME || wr == CONTENTS_LAVA))
									bothSides++;
							}
							if (bothSides < 2)
								continue;
							if (sq.pts.size() >= 2)
							{
								NavDirType dir = Q_fabs(sq.pts.back().x - sq.pts[0].x) > Q_fabs(sq.pts.back().y - sq.pts[0].y) ? (sq.pts.back().x > sq.pts[0].x ? EAST : WEST) : (sq.pts.back().y > sq.pts[0].y ? SOUTH : NORTH);
								s_areas[ia]->ConnectTo(s_areas[ib], dir);
								s_out[ia].push_back(ib);
								s_squeezes.push_back(sq);
								made++;
								crossed++;
								if (cv_bot_ls_trace.value >= 2.0f)
									CONSOLE_ECHO("ls_drace beam: area %d -> %d over the pool at %.0f %.0f, %d points, room %.0f\n", s_areas[ia]->GetID(), s_areas[ib]->GetID(),
										(wlo.x + whi.x) * 0.5f, (wlo.y + whi.y) * 0.5f, int(sq.pts.size()), sq.room);
							}
						}
						continue;
					}
					queue.push_back(k2);
				}
			}
		}
	}
	return made;
}

// Death Race: down through deep water - abo's water pool has an 80-unit hole in its floor, and the floor under it is where the
// course goes on: the nav has no areas in the water, so the course ended on the ledge above it. Each func_water of water (not
// slime or lava) at least 64 deep: the holes in its floor a hull drops through to a floor with an area at most 400 below (a
// fall of that does about 40), and the areas round the pool a runner gets into the water from - its edge at the surface, or
// above it by up to 300 (landing in water hurts nothing). Linked as a lane: to the water, over the hole at the surface, then
// no keys - a body sinks in water - down through it (LsDrPathTick; LsDraceDrive doesn't swim it up)
static int DraceWaterDives()
{
	int made = 0;
	for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr && s_squeezes.size() < 640;)
	{
		Vector wlo = pW->pev->absmin, whi = pW->pev->absmax;
		if (whi.z - wlo.z < 64.0f)
			continue;
		Vector wmid((wlo.x + whi.x) * 0.5f, (wlo.y + whi.y) * 0.5f, whi.z - 2.0f);
		if (LsDraceWater(wmid) != CONTENTS_WATER)
			continue;
		// (the holes: spots whose floor is far under the pool's bottom, with room for a hull, grouped)
		struct Hole { float x = 0, y = 0, n = 0, floor = 0; int area = -1; };
		std::vector<Hole> holes;
		int why[6] = {};
		for (float y = wlo.y + 16.0f; y < whi.y - 8.0f; y += 16.0f)
			for (float x = wlo.x + 16.0f; x < whi.x - 8.0f; x += 16.0f)
			{
				TraceResult tr;
				Vector top(x, y, wlo.z + 24.0f);
				// (crates in the shaft break as a body falls onto them - abo's hole has a frost crate in it and a random one at its
				// foot: looked past; a death crate there is no way down)
				edict_t *ign = nullptr;
				bool deathIn = false;
				for (int tries = 0; tries < 4; tries++)
				{
					UTIL_TraceHull(top, Vector(x, y, wlo.z - 460.0f), ignore_monsters, human_hull, ign, &tr);
					int ck = (tr.pHit && !FNullEnt(tr.pHit) && tr.flFraction < 1.0f) ? LsDraceCrateOf(tr.pHit) : -1;
					if (ck < 0)
						break;
					if (LsDraceCrateKind(ck) == LSC_DEATH)
					{
						deathIn = true;
						break;
					}
					ign = tr.pHit;
					top = tr.vecEndPos - Vector(0, 0, 1.0f);
				}
				if (deathIn)
					continue;
				if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
				{
					why[0]++;
					continue;
				}
				float floor = tr.vecEndPos.z - HalfHumanHeight;
				if (floor > wlo.z - 96.0f || floor < wlo.z - 400.0f || DeadlyAt(s_hurts, Vector(x, y, floor)))
				{
					why[1]++;
					continue;
				}
				int w = LsDraceWater(Vector(x, y, floor + 2.0f));
				if (w == CONTENTS_SLIME || w == CONTENTS_LAVA)
					continue;
				Vector body(x, y, floor + HalfHumanHeight + 1.0f);
				CNavArea *A = TheNavAreaGrid.GetNavArea(&body, 60.0f);
				int ia = A ? Index(A) : -1;
				if (ia < 0 || s_deadly[ia] || Q_fabs(A->GetZ(&body) - floor) > 18.0f)
				{
					why[2]++;
					continue;
				}
				Hole *h = nullptr;
				for (Hole &o : holes)
					if (Q_fabs(o.x / o.n - x) < 64.0f && Q_fabs(o.y / o.n - y) < 64.0f && Q_fabs(o.floor - floor) < 40.0f)
					{
						h = &o;
						break;
					}
				if (!h)
				{
					holes.push_back(Hole());
					h = &holes.back();
					h->floor = floor;
					h->area = ia;
				}
				h->x += x;
				h->y += y;
				h->n += 1.0f;
			}
		if (cv_bot_ls_trace.value >= 2.0f)
			CONSOLE_ECHO("ls_drace dive: water %.0f %.0f %.0f .. %.0f %.0f %.0f, %d holes (no floor %d, floor height %d, no area %d)\n", wlo.x, wlo.y, wlo.z, whi.x, whi.y, whi.z, int(holes.size()), why[0], why[1], why[2]);
		if (holes.empty())
			continue;
		// (the ways in: areas by the pool, at its surface or above it)
		for (size_t ia = 0; ia < s_areas.size(); ia++)
		{
			CNavArea *E = s_areas[ia];
			if (s_deadly[ia])
				continue;
			const Extent *ex = E->GetExtent();
			float gx = Q_max(0.0f, Q_max(wlo.x - ex->hi.x, ex->lo.x - whi.x)), gy = Q_max(0.0f, Q_max(wlo.y - ex->hi.y, ex->lo.y - whi.y));
			if (gx > 40.0f || gy > 40.0f || (gx <= 0.0f && gy <= 0.0f))
				continue;	// (by it, not over it)
			Vector c = *E->GetCenter();
			if (c.z < whi.z - 24.0f || c.z > whi.z + 300.0f)
				continue;
			for (const Hole &h : holes)
			{
				Vector hc(h.x / h.n, h.y / h.n, wlo.z);
				int ib = h.area;
				if (ib == int(ia) || E->IsConnected(s_areas[ib], NUM_DIRECTIONS))
					continue;
				// (into the water from the area's edge nearest the hole: the edge point, then a step out over the water)
				Vector edge;
				E->GetClosestPointOnArea(&hc, &edge);
				Vector2D out = (hc - edge).Make2D();
				if (out.Length() < 1.0f)
					continue;
				out = out.Normalize();
				Vector over(edge.x + out.x * 40.0f, edge.y + out.y * 40.0f, whi.z - 8.0f);
				if (LsDraceWater(over) != CONTENTS_WATER)
				{
					// (the step out over the water isn't over it: further out, a little)
					over = Vector(edge.x + out.x * 72.0f, edge.y + out.y * 72.0f, whi.z - 8.0f);
					if (LsDraceWater(over) != CONTENTS_WATER)
					{
						if (cv_bot_ls_trace.value >= 2.0f)
							CONSOLE_ECHO("ls_drace dive: area %d, no water out from its edge %.0f %.0f\n", E->GetID(), edge.x, edge.y);
						continue;
					}
				}
				// (nothing in the way at the surface from there to over the hole)
				TraceResult tr;
				Vector surf(hc.x, hc.y, whi.z - 8.0f);
				UTIL_TraceHull(over, surf, ignore_monsters, head_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
				{
					if (cv_bot_ls_trace.value >= 2.0f)
						CONSOLE_ECHO("ls_drace dive: area %d, the swim to the hole blocked (%s %.2f)\n", E->GetID(), tr.fStartSolid ? "start solid" : "hit", tr.flFraction);
					continue;
				}
				Squeeze sq;
				sq.from = int(ia);
				sq.to = ib;
				sq.dive = true;
				sq.room = 64.0f;
				sq.pts.push_back(edge);
				sq.pts.push_back(over);
				sq.pts.push_back(surf);
				sq.pts.push_back(Vector(hc.x, hc.y, h.floor));
				NavDirType dir = Q_fabs(hc.x - edge.x) > Q_fabs(hc.y - edge.y) ? (hc.x > edge.x ? EAST : WEST) : (hc.y > edge.y ? SOUTH : NORTH);
				E->ConnectTo(s_areas[ib], dir);
				s_out[ia].push_back(ib);
				s_squeezes.push_back(sq);
				made++;
				if (cv_bot_ls_trace.value >= 2.0f)
					CONSOLE_ECHO("ls_drace dive: area %d -> %d through the hole at %.0f %.0f (floor %.0f), %d spots\n", E->GetID(), s_areas[ib]->GetID(), hc.x, hc.y, h.floor, int(h.n));
			}
		}
	}
	return made;
}

// Death Race: swims across a pool with death crates under its surface - toronto's pool has six in a 2x3 grid, their tops 16
// under the water: a body swimming over one touches it, so a pool like that is swum along its gaps, as a careful player
// does. A grid (8 units) over the pool of spots where a hull floats clear of every death crate in it by a margin; from each
// area on the pool's bank, a flood over them to the other bank areas within a water jump of the surface the nav doesn't join
// to it: linked, a lane like DraceSqueezes' (walked off the bank into the water, swum along it, out with a water jump)
static int DraceSwimLanes()
{
	int made = 0;
	int crates = LsDraceCrateCount();
	// (the live death crates first: out of the way, "live" reads false)
	std::vector<int> deaths;
	for (int c = 0; c < crates; c++)
		if (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c))
			deaths.push_back(c);
	LsDraceCratesSolid(false);
	for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr && s_squeezes.size() < 640;)
	{
		Vector wlo = pW->pev->absmin, whi = pW->pev->absmax;
		if (whi.z - wlo.z < 40.0f)
			continue;
		float surf = whi.z;
		int wk = LsDraceWater(Vector((wlo.x + whi.x) * 0.5f, (wlo.y + whi.y) * 0.5f, surf - 4.0f));
		if (cv_bot_ls_trace.value >= 2.0f)
			CONSOLE_ECHO("ls_drace swim: func_water %.0f %.0f %.0f .. %.0f %.0f %.0f contents %d\n", wlo.x, wlo.y, wlo.z, whi.x, whi.y, whi.z, wk);
		if (wk != CONTENTS_WATER)
			continue;
		// (the death crates a floating body meets: in the pool, their tops up near the surface)
		std::vector<int> in;
		for (int c : deaths)
		{
			Vector lo, hi;
			LsDraceCrateBox(c, &lo, &hi);
			if (hi.x < wlo.x || lo.x > whi.x || hi.y < wlo.y || lo.y > whi.y || hi.z < surf - 90.0f || lo.z > surf + 8.0f)
				continue;
			in.push_back(c);
		}
		if (cv_bot_ls_trace.value >= 2.0f)
			CONSOLE_ECHO("ls_drace swim: %d death crates in it (of %d crates)\n", int(in.size()), crates);
		if (in.empty())
			continue;
		// (its floor's areas: under the surface, inside it)
		s_crateFloor.resize(s_areas.size(), 0);
		for (size_t ia = 0; ia < s_areas.size(); ia++)
		{
			Vector c = *s_areas[ia]->GetCenter();
			if (c.x > wlo.x && c.x < whi.x && c.y > wlo.y && c.y < whi.y && c.z < surf - 8.0f && c.z > wlo.z - 24.0f)
				s_crateFloor[ia] = 1;
		}
		const float cell = 8.0f, clear = 16.0f + 3.0f;
		int nx = int((whi.x - wlo.x) / cell), ny = int((whi.y - wlo.y) / cell);
		if (nx < 2 || ny < 2 || nx * ny > 40000)
			continue;
		auto clearOf = [&](float x, float y) {
			float c = 999.0f;
			for (int k : in)
			{
				Vector lo, hi;
				LsDraceCrateBox(k, &lo, &hi);
				float cx = Q_max(lo.x, Q_min(x, hi.x)), cy = Q_max(lo.y, Q_min(y, hi.y));
				c = Q_min(c, Q_max(Q_fabs(x - cx), Q_fabs(y - cy)));
			}
			return c;
		};
		std::vector<char> freeAt(nx * ny, 0);
		std::vector<float> clr(nx * ny, -1.0f);	// (each spot's clearance from the crates; -1 no swimming there)
		for (int j = 0; j < ny; j++)
			for (int i = 0; i < nx; i++)
			{
				float x = wlo.x + (i + 0.5f) * cell, y = wlo.y + (j + 0.5f) * cell;
				float cl = clearOf(x, y);
				if (cl < clear || LsDraceWater(Vector(x, y, surf - 8.0f)) != CONTENTS_WATER)
					continue;
				TraceResult tr;
				Vector body(x, y, surf - 18.0f);
				UTIL_TraceHull(body, body, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.fAllSolid)
					continue;
				clr[j * nx + i] = cl;
			}
		auto cellOf = [&](float x, float y) {
			int i = int((x - wlo.x) / cell), j = int((y - wlo.y) / cell);
			return (i < 0 || j < 0 || i >= nx || j >= ny) ? -1 : j * nx + i;
		};
		auto cellPos = [&](int k) { return Vector(wlo.x + (k % nx + 0.5f) * cell, wlo.y + (k / nx + 0.5f) * cell, surf - 18.0f); };
		// (a straight swim between two spots: every spot along it free)
		auto lineFree = [&](const Vector &a, const Vector &b) {
			float len = (b - a).Make2D().Length();
			for (float t = 0.0f; t <= len; t += 4.0f)
			{
				float f = len > 0.0f ? t / len : 0.0f;
				int k = cellOf(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f);
				if (k < 0 || !freeAt[k])
					return false;
			}
			return true;
		};
		// (twice: down the gaps' middles first - spots with room to spare - then any spot a hull fits)
		std::set<std::pair<int, int>> linked;
		// (only down the middles: a body in water drifts - toronto's swimmers on a lane with 11 of room came 12 off it into a
		// crate; a gap 64 across has 13 either side of its middle line, and a pool without a way with 7 of room gets no swim)
		for (float thr : { clear + 10.0f, clear + 8.0f, clear + 6.0f, clear + 4.0f })	// (the widest way there is first: the crates' boxes are padded a unit or two)
		{
		for (int k = 0; k < nx * ny; k++)
			freeAt[k] = clr[k] >= thr ? 1 : 0;
		// (the banks: areas beside the pool, not over it, from just under the surface to a water jump over it; each one's spots:
		// free ones within 40 of it, near the pool's side)
		struct Bank { int area; std::vector<int> cells; };
		std::vector<Bank> banks;
		for (size_t ia = 0; ia < s_areas.size(); ia++)
		{
			CNavArea *E = s_areas[ia];
			if (s_deadly[ia])
				continue;
			const Extent *ex = E->GetExtent();
			float gx = Q_max(0.0f, Q_max(wlo.x - ex->hi.x, ex->lo.x - whi.x)), gy = Q_max(0.0f, Q_max(wlo.y - ex->hi.y, ex->lo.y - whi.y));
			if (gx > 40.0f || gy > 40.0f || (gx <= 0.0f && gy <= 0.0f))
				continue;
			float z = Q_min(ex->lo.z, ex->hi.z);
			if (z < surf - 8.0f || z > surf + 28.0f)
				continue;
			Bank b;
			b.area = int(ia);
			for (int k = 0; k < nx * ny; k++)
			{
				if (!freeAt[k])
					continue;
				Vector p = cellPos(k);
				float dx = Q_max(0.0f, Q_max(ex->lo.x - p.x, p.x - ex->hi.x)), dy = Q_max(0.0f, Q_max(ex->lo.y - p.y, p.y - ex->hi.y));
				if (dx <= 40.0f && dy <= 40.0f)
					b.cells.push_back(k);
			}
			if (!b.cells.empty())
				banks.push_back(b);
		}
		if (cv_bot_ls_trace.value >= 2.0f)
		{
			int nf = 0;
			for (char f : freeAt)
				nf += f;
			CONSOLE_ECHO("ls_drace swim: water %.0f %.0f %.0f .. %.0f %.0f %.0f, %d death crates, %d of %d spots free, %d banks\n", wlo.x, wlo.y, wlo.z, whi.x, whi.y, whi.z, int(in.size()), nf, nx * ny, int(banks.size()));
			for (const Bank &b : banks)
				CONSOLE_ECHO("ls_drace swim:   bank area %d, %d spots\n", s_areas[b.area]->GetID(), int(b.cells.size()));
		}
		for (const Bank &A : banks)
		{
			// (a flood from all its spots)
			std::vector<int> par(nx * ny, -2);
			std::vector<int> queue;
			for (int k : A.cells)
			{
				par[k] = -1;
				queue.push_back(k);
			}
			for (size_t qi = 0; qi < queue.size(); qi++)
			{
				int k = queue[qi], i = k % nx, j = k / nx;
				static const int dd[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
				for (const auto &d : dd)
				{
					int i2 = i + d[0], j2 = j + d[1];
					if (i2 < 0 || j2 < 0 || i2 >= nx || j2 >= ny)
						continue;
					int k2 = j2 * nx + i2;
					if (!freeAt[k2] || par[k2] != -2)
						continue;
					// (no corner cut between two spots that aren't free)
					if (d[0] && d[1] && (!freeAt[j * nx + i2] || !freeAt[j2 * nx + i]))
						continue;
					par[k2] = k;
					queue.push_back(k2);
				}
			}
			for (const Bank &B : banks)
			{
				if (&A == &B || s_areas[A.area]->IsConnected(s_areas[B.area], NUM_DIRECTIONS) || linked.count(std::make_pair(A.area, B.area)))
					continue;
				// (to the far bank's spot nearest its area, of those the flood reached)
				const Extent *bx = s_areas[B.area]->GetExtent();
				int end = -1;
				float endD = 1e9f;
				for (int k : B.cells)
				{
					if (par[k] == -2)
						continue;
					Vector p = cellPos(k);
					float d = Q_max(0.0f, Q_max(bx->lo.x - p.x, p.x - bx->hi.x)) + Q_max(0.0f, Q_max(bx->lo.y - p.y, p.y - bx->hi.y));
					if (d < endD)
					{
						endD = d;
						end = k;
					}
				}
				if (end < 0)
					continue;
				std::vector<Vector> way;
				for (int k = end; k >= 0; k = par[k])
					way.push_back(cellPos(k));
				std::reverse(way.begin(), way.end());
				// (in off the near bank's nearest point, out onto the far one's: both a step from the water)
				Vector from, to;
				{
					Vector w0 = way.front(), w1 = way.back();
					s_areas[A.area]->GetClosestPointOnArea(&w0, &from);
					s_areas[B.area]->GetClosestPointOnArea(&w1, &to);
				}
				// (the drop in and the climb out stay clear of the crates too)
				auto edgeFree = [&](const Vector &a, const Vector &b) {
					float len = (b - a).Make2D().Length();
					for (float t = 0.0f; t <= len; t += 4.0f)
					{
						float f = len > 0.0f ? t / len : 0.0f;
						if (clearOf(a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f) < clear)
							return false;
					}
					return true;
				};
				if (!edgeFree(from, way.front()) || !edgeFree(way.back(), to))
				{
					if (cv_bot_ls_trace.value >= 2.0f)
						CONSOLE_ECHO("ls_drace swim: area %d -> %d, the way in or out passes a death crate\n", s_areas[A.area]->GetID(), s_areas[B.area]->GetID());
					continue;
				}
				Squeeze sq;
				sq.from = A.area;
				sq.to = B.area;
				sq.swim = true;
				sq.pts.push_back(from);
				// (straightened where a straight swim stays on free spots)
				size_t at = 0;
				sq.pts.push_back(way[0]);
				while (at + 1 < way.size())
				{
					size_t far = at + 1;
					for (size_t t = way.size() - 1; t > at + 1; t--)
						if (lineFree(way[at], way[t]))
						{
							far = t;
							break;
						}
					sq.pts.push_back(way[far]);
					at = far;
				}
				sq.pts.push_back(to);
				// (not between two banks a dry walk joins about as short: toronto's west bank areas 323 and 325, a step apart round 324, had
				// a swim through the crates' gaps between them - a runner out on the bank took it back into the pool and died on #62, Q1)
				{
					float swimLen = 0.0f;
					for (size_t t = 1; t < sq.pts.size(); t++)
						swimLen += (sq.pts[t] - sq.pts[t - 1]).Make2D().Length();
					float limit = swimLen * 1.5f + 96.0f;
					auto wetArea = [&](const CNavArea *X) {
						const Vector *c = X->GetCenter();
						return c->x > wlo.x && c->x < whi.x && c->y > wlo.y && c->y < whi.y && c->z < whi.z;
					};
					std::map<const CNavArea *, float> best;
					std::vector<std::pair<float, const CNavArea *>> open;
					best[s_areas[A.area]] = 0.0f;
					open.push_back(std::make_pair(0.0f, s_areas[A.area]));
					bool dry = false;
					while (!open.empty() && !dry)
					{
						size_t m = 0;
						for (size_t t = 1; t < open.size(); t++)
							if (open[t].first < open[m].first)
								m = t;
						std::pair<float, const CNavArea *> cur = open[m];
						open.erase(open.begin() + m);
						if (cur.first > best[cur.second])
							continue;
						if (cur.second == s_areas[B.area])
						{
							dry = true;
							break;
						}
						for (int d = 0; d < NUM_DIRECTIONS; d++)
							for (int k = 0; k < cur.second->GetAdjacentCount((NavDirType)d); k++)
							{
								const CNavArea *X = cur.second->GetAdjacentArea((NavDirType)d, k);
								if (!X || wetArea(X) || Q_fabs(X->GetCenter()->z - cur.second->GetCenter()->z) > JumpCrouchHeight)
									continue;
								float nd = cur.first + (*X->GetCenter() - *cur.second->GetCenter()).Make2D().Length();
								if (nd > limit)
									continue;
								auto it = best.find(X);
								if (it != best.end() && it->second <= nd)
									continue;
								best[X] = nd;
								open.push_back(std::make_pair(nd, X));
							}
					}
					if (dry)
					{
						if (cv_bot_ls_trace.value >= 2.0f)
							CONSOLE_ECHO("ls_drace swim: area %d -> %d, a dry walk joins them\n", s_areas[A.area]->GetID(), s_areas[B.area]->GetID());
						continue;
					}
				}
				sq.room = 64.0f;
				for (size_t t = 1; t + 2 < sq.pts.size(); t++)
				{
					float len = (sq.pts[t + 1] - sq.pts[t]).Make2D().Length();
					for (float u = 0.0f; u <= len; u += 4.0f)
					{
						Vector p = sq.pts[t] + (sq.pts[t + 1] - sq.pts[t]) * (len > 0.0f ? u / len : 0.0f);
						sq.room = Q_min(sq.room, clearOf(p.x, p.y) - 16.0f);
					}
				}
				NavDirType dir = Q_fabs(to.x - from.x) > Q_fabs(to.y - from.y) ? (to.x > from.x ? EAST : WEST) : (to.y > from.y ? SOUTH : NORTH);
				s_areas[A.area]->ConnectTo(s_areas[B.area], dir);
				s_out[A.area].push_back(B.area);
				s_squeezes.push_back(sq);
				made++;
				linked.insert(std::make_pair(A.area, B.area));
				if (cv_bot_ls_trace.value >= 2.0f)
					CONSOLE_ECHO("ls_drace swim: area %d -> %d, %d points, room %.0f\n", s_areas[A.area]->GetID(), s_areas[B.area]->GetID(), int(sq.pts.size()), sq.room);
			}
		}
		}
	}
	LsDraceCratesSolid(true);
	return made;
}

// Death Race: the nav's walking links checked with a body. A link no body gets through anywhere along it - a cell's bars
// (player clip the nav was made through: jailbreak_b2's cells open only at one door each), a ramp's side between two floors
// under it - goes. A gap link with floor all across that a body gets through only off the straight line between the areas -
// past a post beside a wall of death crates - is walked through where it does, as a lane (a squeeze of two points). Drops,
// climbs and real jumps are the gap code's.
// The check of one link: -1 not a walking link, 0 straight across, 1 only off the straight line (*la, *lb, *rm the lane), 2 no body
// (Death Race) a walk up a stair a tread at a time, with the player's hull: along at a step's height over where it stands, then
// down onto the footing (the learner's LsStairWalk, cs_bot_learn.cpp) - jailbreak_b2's floating staircase, two steps between
// two of its areas, read as a 32 climb
static bool DraceStairWalk(const Vector &from, const Vector &to)
{
	Vector cur = from;
	Vector2D d = (to - from).Make2D();
	float len = d.Length();
	if (len < 1.0f || Q_fabs(to.z - from.z) > 4.0f * StepHeight)
		return false;
	d = d / len;
	for (float a = 4.0f; ; a += 4.0f)
	{
		bool last = a >= len;
		Vector2D xy = last ? to.Make2D() : from.Make2D() + d * a;
		TraceResult tr;
		float up = cur.z + StepHeight + 1.0f + HalfHumanHeight;
		UTIL_TraceHull(Vector(cur.x, cur.y, up), Vector(xy.x, xy.y, up), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction < 1.0f)
			return false;
		UTIL_TraceHull(Vector(xy.x, xy.y, up), Vector(xy.x, xy.y, cur.z - StepHeight - 1.0f + HalfHumanHeight), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
			return false;
		cur = Vector(xy.x, xy.y, tr.vecEndPos.z - HalfHumanHeight);
		if (last)
			return Q_fabs(cur.z - to.z) <= StepHeight;
	}
}

static std::vector<std::pair<Vector, Vector>> s_roomBoxes;	// (the live death crates, read before they're made not solid for the traces)
static void DraceRoomRead()
{
	s_roomBoxes.clear();
	for (int k = 0, crates = LsDraceCrateCount(); k < crates; k++)
		if (LsDraceCrateKind(k) == LSC_DEATH && LsDraceCrateLive(k))
		{
			Vector lo, hi;
			LsDraceCrateBox(k, &lo, &hi);
			s_roomBoxes.push_back(std::make_pair(lo, hi));
		}
}

static float DraceRoomAt(const Vector &p)
{
	float c = 64.0f;
	for (const auto &bx : s_roomBoxes)
	{
		const Vector &lo = bx.first, &hi = bx.second;
		if (lo.z > p.z + HumanHeight || hi.z < p.z + 1.0f)
			continue;
		float cx = Q_max(lo.x, Q_min(p.x, hi.x)), cy = Q_max(lo.y, Q_min(p.y, hi.y));
		c = Q_min(c, Q_max(Q_fabs(p.x - cx), Q_fabs(p.y - cy)) - 16.0f);
	}
	return c;
}

static int DraceBodyLink(CNavArea *A, CNavArea *B, Vector *la, Vector *lb, float *rm, bool *separated, bool say)
{
	auto blocks = [](const TraceResult &tr) {
		if (tr.fStartSolid || tr.fAllSolid)
			return true;
		if (tr.flFraction >= 1.0f)
			return false;
		// (a door, a breakable, a crate, a train: there some of the time, not a wall)
		if (tr.pHit && !FNullEnt(tr.pHit) && tr.pHit != INDEXENT(0) && !FClassnameIs(VARS(tr.pHit), "func_wall") && !FClassnameIs(VARS(tr.pHit), "func_illusionary"))
			return false;
		return true;
	};
	const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
	float sx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), sy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	*separated = Q_max(sx, sy) > 2.0f;
	if (Q_max(sx, sy) > 80.0f)
		return -1;	// (a jump's)
	// (Death Race: one over the other - a floor above part of this one, jailbreak_b2's staircase over the floor under it: the climb
	// is only from this one's floor out past the higher one's edge, up and onto it)
	if (sx < -4.0f && sy < -4.0f && LsDraceOn())
	{
		Vector cb = *B->GetCenter(), ca2 = *A->GetCenter();
		float za = A->GetZ(&cb), zb = B->GetZ(&cb);
		if (zb - za <= StepHeight || zb - za > 66.0f)
			return -1;	// (level, or a drop, or higher than any jump: not this check's)
		int tested = 0;
		for (int side = 0; side < 4; side++)
		{
			Vector2D d(side == 0 ? 1.0f : side == 1 ? -1.0f : 0.0f, side == 2 ? 1.0f : side == 3 ? -1.0f : 0.0f);
			float bx = side == 0 ? eb->hi.x : side == 1 ? eb->lo.x : Q_max(Q_max(ea->lo.x, eb->lo.x), Q_min(cb.x, Q_min(ea->hi.x, eb->hi.x)));
			float by = side == 2 ? eb->hi.y : side == 3 ? eb->lo.y : Q_max(Q_max(ea->lo.y, eb->lo.y), Q_min(cb.y, Q_min(ea->hi.y, eb->hi.y)));
			Vector edge(bx, by, 0.0f);
			Vector take(edge.x + d.x * 18.0f, edge.y + d.y * 18.0f, 0.0f), land(edge.x - d.x * 16.0f, edge.y - d.y * 16.0f, 0.0f);
			if (take.x < ea->lo.x || take.x > ea->hi.x || take.y < ea->lo.y || take.y > ea->hi.y)
				continue;	// (that side of it isn't over this one)
			take.z = A->GetZ(&take);
			land.z = B->GetZ(&land);
			float dz = land.z - take.z;
			tested++;
			TraceResult up, across;
			UTIL_TraceHull(Vector(take.x, take.y, take.z + 21.0f), Vector(take.x, take.y, land.z + 23.0f), ignore_monsters, head_hull, nullptr, &up);
			bool cb2 = dz > 63.0f || up.fStartSolid || up.fAllSolid || up.flFraction < 1.0f;
			if (!cb2)
			{
				UTIL_TraceHull(Vector(take.x, take.y, land.z + 23.0f), Vector(land.x, land.y, land.z + 23.0f), ignore_monsters, head_hull, nullptr, &across);
				cb2 = across.fStartSolid || across.flFraction < 1.0f;
			}
			if (say)
				CONSOLE_ECHO("  over: climb %.0f %.0f %.0f -> %.0f %.0f %.0f (up %.0f): %s\n", take.x, take.y, take.z, land.x, land.y, land.z, dz, cb2 ? "BLOCKED" : "through");
			if (!cb2)
				return 0;
		}
		(void)ca2;
		return 2;	// (from under it, or every side's climb blocked)
	}
	bool alongX = sx >= sy;	// (crossed along x: the way across is a range of y)
	float lo = alongX ? Q_max(ea->lo.y, eb->lo.y) : Q_max(ea->lo.x, eb->lo.x);
	float hi = alongX ? Q_min(ea->hi.y, eb->hi.y) : Q_min(ea->hi.x, eb->hi.x);
	// (corner to corner - areas only diagonal to each other: one try, from the corner of one to the corner of the other)
	bool corner = hi - lo < 1.0f;
	float cornerA = 0.0f, cornerB = 0.0f;
	if (corner)
	{
		if (!LsDraceOn())
			return -1;
		float alo = alongX ? ea->lo.y : ea->lo.x, ahi = alongX ? ea->hi.y : ea->hi.x, blo = alongX ? eb->lo.y : eb->lo.x, bhi = alongX ? eb->hi.y : eb->hi.x;
		float m = (Q_max(alo, blo) + Q_min(ahi, bhi)) * 0.5f;
		cornerA = Q_max(alo + 1.0f, Q_min(m, ahi - 1.0f));
		cornerB = Q_max(blo + 1.0f, Q_min(m, bhi - 1.0f));
		lo = hi = m;
	}
	float sgn = alongX ? (eb->lo.x >= ea->hi.x - 0.5f ? 1.0f : -1.0f) : (eb->lo.y >= ea->hi.y - 0.5f ? 1.0f : -1.0f);
	// (from a little inside one to a little inside the other, at the higher floor and a duck's height over it)
	float wa = alongX ? ea->hi.x - ea->lo.x : ea->hi.y - ea->lo.y, wb = alongX ? eb->hi.x - eb->lo.x : eb->hi.y - eb->lo.y;
	float edgeA = alongX ? (sgn > 0 ? ea->hi.x : ea->lo.x) : (sgn > 0 ? ea->hi.y : ea->lo.y);
	float edgeB = alongX ? (sgn > 0 ? eb->lo.x : eb->hi.x) : (sgn > 0 ? eb->lo.y : eb->hi.y);
	float inA = edgeA - sgn * Q_min(24.0f, wa * 0.5f), inB = edgeB + sgn * Q_min(24.0f, wb * 0.5f);
	float mid = (lo + hi) * 0.5f;
	std::vector<float> lat;
	lat.push_back(mid);
	float step = hi - lo < 64.0f ? 4.0f : 8.0f;
	for (float t = lo + 1.0f; !corner && t <= hi - 1.0f + 0.01f; t += step)
		if (Q_fabs(t - mid) > 1.0f)
			lat.push_back(t);
	bool any = false, level = false, climbing = false;
	int blocked = 0, unknown = 0;
	float bestRoom = -1e9f;
	for (size_t li = 0; li < lat.size(); li++)
	{
		float t = lat[li], tA = corner ? cornerA : t, tB = corner ? cornerB : t;
		Vector pa = alongX ? Vector(inA, tA, 0.0f) : Vector(tA, inA, 0.0f), pb = alongX ? Vector(inB, tB, 0.0f) : Vector(tB, inB, 0.0f);
		pa.z = A->GetZ(&pa);
		pb.z = B->GetZ(&pb);
		// (the real floors there, not the areas' planes: a staircase's area slopes over steps that stand above it in places)
		{
			float gz;
			Vector gn;
			if (GroundBelow(Vector(pa.x, pa.y, pa.z + 30.0f), 50.0f, &gz, &gn) && gn.z >= 0.7f)
				pa.z = gz;
			if (GroundBelow(Vector(pb.x, pb.y, pb.z + 30.0f), 50.0f, &gz, &gn) && gn.z >= 0.7f)
				pb.z = gz;
		}
		if (pa.z - pb.z > StepHeight)
		{
			if (li == 0)
				return -1;	// (a drop: the gap code's)
			continue;
		}
		if (pb.z - pa.z > StepHeight && DraceStairWalk(pa, pb))
		{
			if (say)
				CONSOLE_ECHO("  stairs %.0f %.0f %.0f -> %.0f %.0f %.0f: through\n", pa.x, pa.y, pa.z, pb.x, pb.y, pb.z);
			if (li == 0)
				return 0;
			level = true;
			any = true;
			continue;
		}
		if (pb.z - pa.z > 66.0f)
			return -1;	// (higher than any jump: a push's, a ladder's, the learner's own - not this check's: deathrace_simple's launch up out of its pit)
		if (pb.z - pa.z > StepHeight)
		{
			// (a climb: a jump up from the edge - room to rise straight up there to the higher floor, then across onto it; and no
			// higher than a duck-jump makes. jailbreak_b2's tower floor was linked 64 up to its staircase, under the stair's
			// stringer: runners crouched under it the round long)
			if (li > 0 && !climbing)
				continue;
			climbing = true;
			level = true;
			float dz = pb.z - pa.z;
			Vector ta = alongX ? Vector(edgeA - sgn * Q_min(16.0f, wa * 0.5f), tA, pa.z) : Vector(tA, edgeA - sgn * Q_min(16.0f, wa * 0.5f), pa.z);
			Vector lb2 = alongX ? Vector(edgeB + sgn * Q_min(16.0f, wb * 0.5f), tB, pb.z) : Vector(tB, edgeB + sgn * Q_min(16.0f, wb * 0.5f), pb.z);
			{
				float gz;
				Vector gn;
				if (GroundBelow(Vector(ta.x, ta.y, ta.z + 30.0f), 50.0f, &gz, &gn) && gn.z >= 0.7f)
					ta.z = gz;
				if (GroundBelow(Vector(lb2.x, lb2.y, lb2.z + 30.0f), 50.0f, &gz, &gn) && gn.z >= 0.7f)
					lb2.z = gz;
				dz = lb2.z - ta.z;
				if (dz <= StepHeight)
				{
					// (a step after all, on the real floors: walked - the level try below)
					climbing = false;
					goto levelTry;
				}
			}
			TraceResult up, across;
			UTIL_TraceHull(Vector(ta.x, ta.y, ta.z + 21.0f), Vector(ta.x, ta.y, lb2.z + 23.0f), ignore_monsters, head_hull, nullptr, &up);
			if (up.fStartSolid || up.fAllSolid)
			{
				unknown++;
				continue;
			}
			bool cb = dz > 63.0f || blocks(up);
			if (!cb)
			{
				UTIL_TraceHull(Vector(ta.x, ta.y, lb2.z + 23.0f), Vector(lb2.x, lb2.y, lb2.z + 23.0f), ignore_monsters, head_hull, nullptr, &across);
				cb = blocks(across);
			}
			if (say)
				CONSOLE_ECHO("  climb %.0f %.0f %.0f -> %.0f %.0f %.0f (up %.0f): %s\n", ta.x, ta.y, ta.z, lb2.x, lb2.y, lb2.z, dz, cb ? "BLOCKED" : "through");
			if (cb)
				blocked++;
			else
				return 0;
			continue;
		}
		if (climbing)
			continue;
	levelTry:
		level = true;
		float top = Q_max(pa.z, pb.z) + 19.0f + 2.0f;
		TraceResult tr;
		// (from where a body stands in this one - the start moved back toward the far side of it when the edge is too close to a
		// wall - and over a stair's step on the way: at a step's height or two over the higher floor too)
		bool started = false, b = true;
		for (float up : { 0.0f, 9.0f, 18.0f })
		{
			for (float back : { 0.0f, 12.0f, 24.0f, 40.0f })
			{
				if (back > 0.0f && back >= wa - Q_min(24.0f, wa * 0.5f) - 1.0f)
					break;
				Vector st = alongX ? Vector(inA - sgn * back, tA, top + up) : Vector(tA, inA - sgn * back, top + up);
				UTIL_TraceHull(st, Vector(pb.x, pb.y, top + up), ignore_monsters, head_hull, nullptr, &tr);
				if (!tr.fStartSolid && !tr.fAllSolid)
					break;
			}
			if (tr.fStartSolid || tr.fAllSolid)
				continue;
			started = true;
			b = blocks(tr);
			// (stopped inside the other one, past its edge: the body got there - a strip along a wall has room only near its far side)
			if (b)
			{
				float past = alongX ? (tr.vecEndPos.x - edgeB) * sgn : (tr.vecEndPos.y - edgeB) * sgn;
				if (past >= Q_min(4.0f, wb * 0.5f))
				{
					b = false;
					pb = Vector(tr.vecEndPos.x, tr.vecEndPos.y, pb.z);
				}
			}
			if (!b)
				break;
		}
		if (say)
			CONSOLE_ECHO("  %.0f %.0f %.0f -> %.0f %.0f %.0f: %s frac %.2f end %.0f %.0f %.0f hit %s\n", pa.x, pa.y, top, pb.x, pb.y, top, !started ? "no start" : b ? "BLOCKED" : "through",
				tr.flFraction, tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z, tr.pHit && !FNullEnt(tr.pHit) ? STRING(VARS(tr.pHit)->classname) : "-");
		if (!started)
		{
			unknown++;
			continue;
		}
		if (b)
			blocked++;
		if (b)
			continue;
		if (li == 0)
			return 0;
		any = true;
		Vector m = (pa + pb) * 0.5f;
		float r = Q_min(DraceRoomAt(pa), Q_min(DraceRoomAt(m), DraceRoomAt(pb)));
		// (a lane clear of the death crates by the careful margin: through them is the crate links' business)
		if (r >= DRACE_CLEAR - 16.0f && r > bestRoom)
		{
			bestRoom = r;
			*la = pa;
			*lb = pb;
			*rm = Q_min(64.0f, r);
		}
	}
	if (!level)
		return -1;
	if (!any)
		return blocked ? 2 : -1;	// (no start a body stands at anywhere along it: not this check's to judge)
	return bestRoom > -1e8f ? 1 : 0;
}

static int DraceBodyLinks(size_t n, int *lanes)
{
	*lanes = 0;
	int cut = 0;
	DraceRoomRead();
	LsDraceCratesSolid(false);	// (crates aren't walls: they break, or are kept clear of by their own rules)
	for (size_t i = 0; i < n; i++)
	{
		if (s_deadly[i])
			continue;
		CNavArea *A = s_areas[i];
		for (size_t q = 0; q < s_out[i].size(); q++)
		{
			int j = s_out[i][q];
			if (j < 0 || j == int(i) || s_deadly[j])
				continue;
			CNavArea *B = s_areas[j];
			if (!A->IsConnected(B, NUM_DIRECTIONS) || LsRideLink(B, A))
				continue;	// (a ladder's, or a ride)
			bool special = false;
			for (const Tele &tl : s_teles)
				special = special || (tl.from == int(i) && tl.to == j);
			for (const DoorLink &dl : s_doorLinks)
				special = special || (dl.from == int(i) && dl.to == j);
			if (special)
				continue;
			Vector la, lb;
			float rm = 64.0f;
			bool sep = false;
			int v = DraceBodyLink(A, B, &la, &lb, &rm, &sep, false);
			if (v == 2)
			{
				A->Disconnect(B);
				s_out[i].erase(s_out[i].begin() + q);
				q--;
				cut++;
				if (cv_bot_ls_trace.value > 1.0f)
					CONSOLE_ECHO("Loner-Strike Death Race: link #%d -> #%d cut, no body gets through\n", A->GetID(), B->GetID());
				continue;
			}
			// (a lane only for a link across a gap in the nav: between touching areas the plain walk finds its way round)
			if (v == 1 && sep && s_squeezes.size() < 600)
			{
				Squeeze sq;
				sq.from = int(i);
				sq.to = j;
				sq.pts.push_back(la);
				sq.pts.push_back(lb);
				sq.room = rm;
				s_squeezes.push_back(sq);
				(*lanes)++;
				if (cv_bot_ls_trace.value > 1.0f)
					CONSOLE_ECHO("Loner-Strike Death Race: link #%d -> #%d walked off the straight line, %.0f %.0f -> %.0f %.0f (room %.0f)\n", A->GetID(), B->GetID(),
						la.x, la.y, lb.x, lb.y, rm);
			}
		}
	}
	// (a crawl mark on a link a standing body walks: no crawl - jailbreak_b2's runners went ducked from the floor at its staircase's
	// foot, a "low passage" under the stringer, and crawled in under it instead of up onto it)
	int uncrawled = 0;
	for (auto it = s_crouchLinks.begin(); it != s_crouchLinks.end();)
	{
		CNavArea *A = TheNavAreaGrid.GetNavAreaByID(it->first), *B = TheNavAreaGrid.GetNavAreaByID(it->second);
		bool stands = false;
		if (A && B)
		{
			Vector cb = *B->GetCenter(), pa, pb;
			A->GetClosestPointOnArea(&cb, &pa);
			B->GetClosestPointOnArea(&pa, &pb);
			Vector2D d = (pb - pa).Make2D();
			float dl = d.Length();
			d = dl > 1.0f ? d / dl : (cb - *A->GetCenter()).Make2D().Normalize();
			Vector from(pa.x - d.x * 12.0f, pa.y - d.y * 12.0f, pa.z), to(pb.x + d.x * 12.0f, pb.y + d.y * 12.0f, pb.z);
			float gz;
			Vector gn;
			if (GroundBelow(from + Vector(0, 0, 30.0f), 50.0f, &gz, &gn))
				from.z = gz;
			if (GroundBelow(to + Vector(0, 0, 30.0f), 50.0f, &gz, &gn))
				to.z = gz;
			stands = Q_fabs(to.z - from.z) <= StepHeight ? DraceStairWalk(from, Vector(to.x, to.y, from.z + Q_max(-StepHeight, Q_min(StepHeight, to.z - from.z)))) || DraceStairWalk(from, to) : DraceStairWalk(from, to);
		}
		if (stands)
		{
			it = s_crouchLinks.erase(it);
			uncrawled++;
		}
		else
			++it;
	}
	if (uncrawled)
		CONSOLE_ECHO("Loner-Strike Death Race: %d crawl marks taken off links a standing body walks\n", uncrawled);

	// (and the walking links the nav left out between areas a step apart: jailbreak_b2's staircase is floating slabs, 32 deep, and
	// the nav has its second step and its third with 25 units between and no link - the course went up its side instead)
	int added = 0;
	for (size_t i = 0; i < n; i++)
	{
		if (s_deadly[i])
			continue;
		CNavArea *A = s_areas[i];
		const Extent *ea = A->GetExtent();
		for (size_t j = 0; j < n; j++)
		{
			if (j == i || s_deadly[j])
				continue;
			CNavArea *B = s_areas[j];
			const Extent *eb = B->GetExtent();
			float sx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), sy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
			if (Q_max(sx, sy) > 32.0f || Q_max(sx, sy) < 2.0f || Q_min(sx, sy) > -8.0f)
				continue;	// (touching ones the nav judged; a little apart, and side by side by 8 or more)
			if (Q_fabs(Q_min(ea->lo.z, ea->hi.z) - Q_min(eb->lo.z, eb->hi.z)) > 64.0f || A->IsConnected(B, NUM_DIRECTIONS))
				continue;
			Vector cb = *B->GetCenter(), pa, pb;
			A->GetClosestPointOnArea(&cb, &pa);
			B->GetClosestPointOnArea(&pa, &pb);
			if (Q_fabs(pb.z - pa.z) > StepHeight)
				continue;
			Vector la, lb;
			float rm = 64.0f;
			bool sep = false;
			// (or walked off the straight line, as a lane: jailbreak_b2's floor under its first flight - where runners who fall off it land -
			// is joined to the way out only past the stair's foot; without it they ran circles there the round long)
			int bv = DraceBodyLink(A, B, &la, &lb, &rm, &sep, false);
			if (bv != 0 && !(bv == 1 && sep && s_squeezes.size() < 600))
				continue;
			// (and floor all the way across: not a gap the nav was right to leave)
			Vector2D d = (pb - pa).Make2D();
			float dl = d.Length();
			bool floor = true;
			for (float t = 4.0f; t < dl - 2.0f && floor; t += 6.0f)
			{
				Vector q(pa.x + d.x / dl * t, pa.y + d.y / dl * t, Q_max(pa.z, pb.z) + 24.0f);
				float gz;
				Vector gn;
				floor = GroundBelow(q, 24.0f + StepHeight + 8.0f, &gz, &gn) && gn.z >= 0.7f && !DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
			}
			if (!floor)
				continue;
			NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
			A->ConnectTo(B, dir);
			s_out[i].push_back(int(j));
			if (bv == 1)
			{
				Squeeze sq;
				sq.from = int(i);
				sq.to = int(j);
				sq.pts.push_back(la);
				sq.pts.push_back(lb);
				sq.room = rm;
				s_squeezes.push_back(sq);
			}
			added++;
			if (cv_bot_ls_trace.value > 1.0f)
				CONSOLE_ECHO("Loner-Strike Death Race: link #%d -> #%d added, a walk across %.0f\n", A->GetID(), B->GetID(), dl);
		}
	}
	if (added)
		CONSOLE_ECHO("Loner-Strike Death Race: %d walking links the nav left out added\n", added);
	LsDraceCratesSolid(true);
	return cut;
}

// Death Race: pushes as ways - from each floor under a trigger_push (always on) to the floor it throws you onto, one way;
// walked into at its middle (LsDrPathTick), then the push does the rest
static int DracePushLinks(size_t n)
{
	int made = 0;
	for (CBaseEntity *pPush = nullptr; (pPush = UTIL_FindEntityByClassname(pPush, "trigger_push")) != nullptr && s_pushes.size() < 400;)
	{
		if (pPush->pev->solid == SOLID_NOT)
			continue;
		Vector lo = pPush->pev->absmin, hi = pPush->pev->absmax;
		for (size_t i = 0; i < n; i++)
		{
			const Extent *e = s_areas[i]->GetExtent();
			const Vector *c = s_areas[i]->GetCenter();
			if (s_deadly[i] || e->hi.x < lo.x || e->lo.x > hi.x || e->hi.y < lo.y || e->lo.y > hi.y || c->z < lo.z - HumanHeight || c->z > hi.z)
				continue;
			float ox = Q_min(e->hi.x, hi.x) - Q_max(e->lo.x, lo.x), oy = Q_min(e->hi.y, hi.y) - Q_max(e->lo.y, lo.y);
			if (ox < 16.0f || oy < 16.0f)
				continue;
			Vector at((Q_max(e->lo.x, lo.x) + Q_min(e->hi.x, hi.x)) * 0.5f, (Q_max(e->lo.y, lo.y) + Q_min(e->hi.y, hi.y)) * 0.5f, 0.0f);
			at.z = s_areas[i]->GetZ(&at);
			Vector land;
			if (!PushFlight(pPush, at, &land))
				continue;
			CNavArea *B = TheNavAreaGrid.GetNavArea(&land, 120.0f);
			int j = Index(B);
			if (j < 0 || j == int(i) || s_deadly[j] || DeadlyAt(s_hurts, land))
				continue;
			if (!s_areas[i]->IsConnected(B, NUM_DIRECTIONS))
			{
				Vector d = land - at;
				s_areas[i]->ConnectTo(B, Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH));
				s_out[i].push_back(j);
			}
			PushLink pl;
			pl.from = int(i);
			pl.to = j;
			pl.at = at;
			pl.land = land;
			s_pushes.push_back(pl);
			made++;
		}
	}
	return made;
}

// Death Race: the steps the learner's walk leaves unlinked between two floors a grid step apart (its line from one
// node to the next meets the edge): out of a pool onto the edge beside it (swum up, a jump at the wall:
// LsSwimDrive) when that's within a jump of the water's top; up a ledge a jump climbs (20-56 up); off an edge down
// to a floor below (a drop that doesn't hurt much), or into water deep enough (any height). A hull gets each way.
// Death Race: each func_ladder whose foot and top floors the nav doesn't join (its ladder never built: calle's ends
// below the end of a plank the nav's walk never reached) - linked foot to top, climbed by LsDrPathTick
static int DraceLadderLinks(size_t n)
{
	int made = 0;
	for (CBaseEntity *pL = nullptr; (pL = UTIL_FindEntityByClassname(pL, "func_ladder")) != nullptr && s_ladders.size() < 64;)
	{
		Vector lo = pL->pev->absmin, hi = pL->pev->absmax, c = (lo + hi) * 0.5f;
		int foot = -1, top = -1;
		float footD = 1e9f, topD = 1e9f;
		Vector footAt, topAt;
		for (size_t i = 0; i < n; i++)
		{
			if (s_deadly[i])
				continue;
			const Extent *e = s_areas[i]->GetExtent();
			Vector q(Q_max(e->lo.x, Q_min(c.x, e->hi.x)), Q_max(e->lo.y, Q_min(c.y, e->hi.y)), 0.0f);
			q.z = s_areas[i]->GetZ(&q);
			float d2 = Q_max(Q_max(lo.x - q.x, q.x - hi.x), Q_max(lo.y - q.y, q.y - hi.y));
			if (d2 < 72.0f && Q_fabs(q.z - lo.z) < 40.0f && d2 < footD)
			{
				footD = d2;
				foot = int(i);
				footAt = q;
			}
			if (d2 < 72.0f && q.z > hi.z - 56.0f && q.z < hi.z + 40.0f && q.z > lo.z + 60.0f && d2 < topD)
			{
				topD = d2;
				top = int(i);
				topAt = q;
			}
		}
		// (Death Race: a foot with no floor area near it - in a pocket walled by death crates: calle's ladder up from its -472 level stands
		// at the end of a corridor packed with them, 170 from the nearest area. The nearest floor area at the foot's height with a straight
		// floor to it, the crates aside; the crates on that walk are a wall of their own on the ladder's link, opened as any is, b128)
		std::vector<int> footWall;
		Vector wallMouth;
		if (foot < 0 && top >= 0)
		{
			Vector fp(c.x, c.y, lo.z);
			{
				float gz;
				Vector gn;
				LsDraceCratesSolid(false);
				if (GroundBelow(Vector(c.x, c.y, lo.z + 40.0f), 80.0f, &gz, &gn))
					fp.z = gz;
				LsDraceCratesSolid(true);
			}
			// (out from the ladder's wall face: the foot a body stands at)
			for (float push = 0.0f; push <= 40.0f; push += 4.0f)
			{
				bool fits = false;
				for (int dd = 0; dd < 4 && !fits; dd++)
				{
					Vector2D dv = dd == 0 ? Vector2D(1, 0) : dd == 1 ? Vector2D(-1, 0) : dd == 2 ? Vector2D(0, 1) : Vector2D(0, -1);
					Vector q(c.x + dv.x * push, c.y + dv.y * push, fp.z + HalfHumanHeight + 1.0f);
					TraceResult tq;
					LsDraceCratesSolid(false);
					UTIL_TraceHull(q, q, ignore_monsters, human_hull, nullptr, &tq);
					LsDraceCratesSolid(true);
					if (!tq.fStartSolid)
					{
						fits = true;
						fp = Vector(q.x, q.y, fp.z);
					}
				}
				if (fits)
					break;
			}
			float bestD = 400.0f;
			for (size_t i = 0; i < n; i++)
			{
				if (s_deadly[i] || int(i) == top)
					continue;
				Vector q;
				s_areas[i]->GetClosestPointOnArea(&fp, &q);
				float d = (q - fp).Make2D().Length();
				if (d >= bestD || Q_fabs(q.z - fp.z) > 24.0f)
					continue;
				// (a straight walk at the foot's height, the crates aside: no wall, floor all along)
				Vector a(q.x, q.y, q.z + HalfHumanHeight + StepHeight), b(fp.x, fp.y, fp.z + HalfHumanHeight + StepHeight);
				TraceResult tw;
				LsDraceCratesSolid(false);
				UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tw);
				bool ok = !tw.fStartSolid && tw.flFraction >= 1.0f;
				for (float t = 0.0f; ok && t <= d; t += 16.0f)
				{
					Vector s2 = q + (fp - q) * (d > 1.0f ? t / d : 0.0f);
					float gz;
					Vector gn;
					ok = GroundBelow(Vector(s2.x, s2.y, fp.z + 30.0f), 60.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(s2.x, s2.y, gz));
				}
				LsDraceCratesSolid(true);
				if (!ok)
					continue;
				bestD = d;
				foot = int(i);
				footD = 0.0f;
				footAt = q;
			}
			if (foot >= 0)
			{
				// (the crates on that walk, a body's width each side of its line: the side with the fewest)
				Vector2D dir = (fp - footAt).Make2D();
				float len = dir.Length();
				dir = len > 1.0f ? dir / len : Vector2D(1, 0);
				Vector2D perp(-dir.y, dir.x);
				int crates = LsDraceCrateCount();
				std::vector<int> best;
				bool any = false;
				for (float o = -40.0f; o <= 40.0f; o += 8.0f)
				{
					std::vector<int> on;
					for (int k = 0; k < crates; k++)
					{
						if (LsDraceCrateKind(k) != LSC_DEATH)
							continue;
						Vector clo, chi;
						LsDraceCrateBox(k, &clo, &chi);
						if (clo.z >= fp.z + HumanHeight || chi.z <= fp.z + 1.0f)
							continue;
						bool hit = false;
						for (float t = 0.0f; t <= len && !hit; t += 4.0f)
						{
							float x = footAt.x + dir.x * t + perp.x * o, y = footAt.y + dir.y * t + perp.y * o;
							float cx = Q_max(clo.x, Q_min(x, chi.x)), cy = Q_max(clo.y, Q_min(y, chi.y));
							hit = Q_max(Q_fabs(x - cx), Q_fabs(y - cy)) < 17.0f;
						}
						if (hit)
							on.push_back(k);
					}
					// (only lines a body walks: the end at the foot clear of the world)
					Vector e(fp.x + perp.x * o, fp.y + perp.y * o, fp.z + HalfHumanHeight + 1.0f), s0(footAt.x + perp.x * o, footAt.y + perp.y * o, footAt.z + HalfHumanHeight + StepHeight);
					TraceResult te;
					LsDraceCratesSolid(false);
					UTIL_TraceHull(s0, e, ignore_monsters, human_hull, nullptr, &te);
					LsDraceCratesSolid(true);
					if (te.fStartSolid || te.flFraction < 1.0f)
						continue;
					if (!any || on.size() < best.size())
					{
						best = on;
						any = true;
					}
				}
				footWall = best;
				// (the mouth: back from the first crate on the walk, clear of them)
				wallMouth = footAt;
				for (float t = 0.0f; t <= len; t += 4.0f)
				{
					Vector q(footAt.x + dir.x * t, footAt.y + dir.y * t, footAt.z);
					bool near = false;
					for (int k : best)
					{
						Vector clo, chi;
						LsDraceCrateBox(k, &clo, &chi);
						float cx = Q_max(clo.x, Q_min(q.x, chi.x)), cy = Q_max(clo.y, Q_min(q.y, chi.y));
						near = near || Q_max(Q_fabs(q.x - cx), Q_fabs(q.y - cy)) < 16.0f + 28.0f;
					}
					if (near)
						break;
					wallMouth = q;
				}
				footAt = fp;	// (walked to the foot itself)
				CONSOLE_ECHO("Loner-Strike Death Race: ladder at %.0f %.0f %.0f reached from #%u over %.0f units, %d death crates on the walk\n", c.x, c.y, lo.z,
					s_areas[foot]->GetID(), len, int(best.size()));
			}
		}
		if (foot < 0 || top < 0 || foot == top)
			continue;
		// (joined already by a nav link no one walks or jumps - calle's deck to the plank above it, 92 up: the runners stood at the
		// deck's edge under the plank "going for" the jump the round long, the ladder beside them: the ladder's the way)
		bool linked = s_areas[foot]->IsConnected(s_areas[top], NUM_DIRECTIONS);
		if (linked && topAt.z - footAt.z <= JumpCrouchHeight)
			continue;
		LadderLink ll;
		ll.from = foot;
		ll.to = top;
		ll.foot = Vector(Q_max(lo.x, Q_min(footAt.x, hi.x)), Q_max(lo.y, Q_min(footAt.y, hi.y)), footAt.z);
		ll.lo = lo;
		ll.hi = hi;
		Vector2D in = (*s_areas[top]->GetCenter() - topAt).Make2D();
		ll.top = topAt + (in.IsLengthGreaterThan(1.0f) ? Vector(in.x, in.y, 0.0f).Normalize() * 24.0f : Vector(0, 0, 0));
		if (!linked)
		{
			s_areas[foot]->ConnectTo(s_areas[top], NORTH);
			s_out[foot].push_back(top);
		}
		s_ladders.push_back(ll);
		made++;
		if (!footWall.empty() && CrateLinkOf(foot, top) < 0 && size_t(foot) < s_crateLinkOut.size())
		{
			CrateLink l;
			l.from = foot;
			l.to = top;
			l.a = wallMouth;
			l.b = ll.foot;
			Vector2D dv = (l.b - l.a).Make2D();
			l.axis = Q_fabs(dv.x) >= Q_fabs(dv.y) ? 0 : 1;
			l.floorZ = wallMouth.z;
			l.floorAll = 1;
			l.hurdle = false;
			l.lo = 1e9f; l.hi = -1e9f; l.latLo = 1e9f; l.latHi = -1e9f;
			float topZ = -1e9f;
			for (int k : footWall)
			{
				Vector clo, chi;
				LsDraceCrateBox(k, &clo, &chi);
				l.lo = Q_min(l.lo, clo[l.axis]);
				l.hi = Q_max(l.hi, chi[l.axis]);
				l.latLo = Q_min(l.latLo, clo[1 - l.axis]);
				l.latHi = Q_max(l.latHi, chi[1 - l.axis]);
				topZ = Q_max(topZ, chi.z);
			}
			l.top = topZ;
			{
				Vector clo, chi;
				LsDraceCrateBox(footWall[0], &clo, &chi);
				l.at = (clo + chi) * 0.5f;
			}
			l.crates = footWall;
			s_crateLinkOut[foot].push_back(int(s_crateLinks.size()));
			s_crateLinks.push_back(l);
		}
	}
	return made;
}

static int DraceStepLinks(size_t n, int *wet, int *up, int *down)
{
	*wet = *up = *down = 0;
	for (size_t i = 0; i < n; i++)
	{
		CNavArea *A = s_areas[i];
		if (s_deadly[i])
			continue;
		const Extent *ea = A->GetExtent();
		Vector ca = *A->GetCenter();
		bool inWater = LsDraceWater(ca + Vector(0, 0, 4.0f)) != 0;
		float top = inWater ? LsDraceWaterTop(ca + Vector(0, 0, 4.0f)) : ca.z;
		for (size_t j = 0; j < n; j++)
		{
			CNavArea *B = s_areas[j];
			if (B == A || s_deadly[j])
				continue;
			const Extent *eb = B->GetExtent();
			float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
			// (a jump down to a floor well below and out from the edge - dustrun's walkway ends 125 out and 194 over the
			// water channel it drops into: a running jump off the end, as a player takes it)
			if ((dx > 26.0f || dy > 26.0f) && !(dx > 0.5f && dy > 0.5f) && Q_max(dx, dy) <= 150.0f && eb->hi.z < ea->lo.z - 60.0f
				&& eb->hi.z > ea->lo.z - 800.0f && !A->IsConnected(B, NUM_DIRECTIONS))
			{
				Vector cb = *B->GetCenter(), pa, pb;
				A->GetClosestPointOnArea(&cb, &pa);
				B->GetClosestPointOnArea(&pa, &pb);
				float drop = pa.z - pb.z;
				bool wetLanding = LsDraceWater(pb + Vector(0, 0, 4.0f)) == CONTENTS_WATER;
				// (water at the landing's real floor, however shallow: no fall damage landing in it)
				if (!wetLanding)
				{
					float gz;
					Vector gn;
					if (GroundBelow(pb + Vector(0, 0, 24.0f), 24.0f + 40.0f, &gz, &gn))
						wetLanding = LsDraceWater(Vector(pb.x, pb.y, gz + 2.0f)) == CONTENTS_WATER;
				}
				// (or water on the way down that breaks the fall - abo's ramp ends over a pool that hangs over the floor below)
				for (float z = pa.z - 40.0f; !wetLanding && z > pb.z + 40.0f; z -= 16.0f)
				{
					Vector mid((pa.x + pb.x) * 0.5f, (pa.y + pb.y) * 0.5f, z);
					wetLanding = LsDraceWater(mid) == CONTENTS_WATER && LsDraceWater(mid - Vector(0, 0, 48.0f)) == CONTENTS_WATER;
				}
				if (!wetLanding && pa.z - pb.z > 420.0f)
					continue;
				float gap = (pb - pa).Make2D().Length();
				// (a running jump carries about 250 out for every 0.4 s of fall past the first 45 up: far enough, and a fall
				// that doesn't hurt much - into water any height, else 200 at most)
				float tFall = (268.3f + sqrtf(268.3f * 268.3f + 1600.0f * drop)) / 800.0f;
				if (gap > 20.0f && gap < 240.0f * tFall && (wetLanding || drop <= 210.0f) && !s_deadly[j] && !DeadlyAt(s_hurts, pb))
				{
					Vector2D d2 = (pb - pa).Make2D() / gap;
					TraceResult tr;
					// (clear out from the edge at the jump's height, then down onto the landing)
					// (at a jump's height, or, under a low ceiling, run off level)
					// (and from along the edge, not only its corner nearest the landing: toronto's start walkway's area runs into the wall
					// at its corner, the hull there started solid, and the walkway's end got no drop - the runners took a wall of death
					// crates instead)
					Vector from, over;
					Vector2D perp(-d2.y, d2.x);
					static const float shifts[] = { 0.0f, 16.0f, -16.0f, 32.0f, -32.0f, 48.0f, -48.0f, 64.0f, -64.0f };
					for (float sh : shifts)
					{
						Vector pa2(Q_max(ea->lo.x, Q_min(pa.x + perp.x * sh, ea->hi.x)), Q_max(ea->lo.y, Q_min(pa.y + perp.y * sh, ea->hi.y)), pa.z);
						Vector pb2(Q_max(eb->lo.x, Q_min(pb.x + perp.x * sh, eb->hi.x)), Q_max(eb->lo.y, Q_min(pb.y + perp.y * sh, eb->hi.y)), pb.z);
						if (sh != 0.0f && (pa2 - pa).Make2D().Length() < Q_fabs(sh) * 0.5f)
							continue;	// (off the end of the edge)
						from = Vector(pa2.x - d2.x * 4.0f, pa2.y - d2.y * 4.0f, pa.z + HalfHumanHeight + 30.0f);
						over = Vector(pb2.x + d2.x * 16.0f, pb2.y + d2.y * 16.0f, pa.z + HalfHumanHeight + 30.0f);
						UTIL_TraceHull(from, over, ignore_monsters, human_hull, nullptr, &tr);
						if (tr.fStartSolid || tr.flFraction < 1.0f)
						{
							from.z = over.z = pa.z + HalfHumanHeight + 2.0f;
							UTIL_TraceHull(from, over, ignore_monsters, human_hull, nullptr, &tr);
						}
						// (or crouched, off the end of a low passage - dustrun's walkway is a tunnel a standing body doesn't fit: it ends 125
						// short of and 206 over the water channel, and the course stopped there)
						if (tr.fStartSolid || tr.flFraction < 1.0f)
						{
							from.z = over.z = pa.z + 18.0f + 2.0f;
							UTIL_TraceHull(from, over, ignore_monsters, head_hull, nullptr, &tr);
						}
						if (!tr.fStartSolid && tr.flFraction >= 1.0f)
						{
							pb = pb2;
							break;
						}
					}
					if (cv_bot_ls_trace.value >= 2.0f)
						CONSOLE_ECHO("ls_drace drop: %d -> %d, %.0f out %.0f down, trace %s %.2f\n", A->GetID(), B->GetID(), gap, drop, tr.fStartSolid ? "start solid" : "frac", tr.flFraction);
					if (!tr.fStartSolid && tr.flFraction >= 1.0f)
					{
						UTIL_TraceHull(over, Vector(over.x, over.y, pb.z + HalfHumanHeight + 2.0f), ignore_monsters, human_hull, nullptr, &tr);
						if (!tr.fStartSolid && tr.flFraction >= 1.0f)
						{
							NavDirType dir = Q_fabs(d2.x) > Q_fabs(d2.y) ? (d2.x > 0 ? EAST : WEST) : (d2.y > 0 ? SOUTH : NORTH);
							A->ConnectTo(B, dir);
							s_out[i].push_back(int(j));
							*down += 1;
						}
					}
				}
				continue;
			}
			if (dx > 26.0f || dy > 26.0f || (dx > 0.5f && dy > 0.5f))
				continue;
			if (eb->lo.z > ea->hi.z + 600.0f || eb->hi.z < ea->lo.z - 600.0f || A->IsConnected(B, NUM_DIRECTIONS))
				continue;
			Vector cb = *B->GetCenter(), pa, pb;
			A->GetClosestPointOnArea(&cb, &pa);
			B->GetClosestPointOnArea(&pa, &pb);
			float rise = pb.z - pa.z;
			bool bWater = LsDraceWater(pb + Vector(0, 0, 4.0f)) == CONTENTS_WATER;
			// (water at the landing's real floor, however shallow: a landing in water takes no fall damage at all - calle's
			// plank steps off 224 into an 8-deep channel, its area's slope standing above the water's top)
			bool shallowWet = false;
			{
				float gz;
				Vector gn;
				if (GroundBelow(pb + Vector(0, 0, 24.0f), 24.0f + 40.0f, &gz, &gn))
					shallowWet = LsDraceWater(Vector(pb.x, pb.y, gz + 2.0f)) == CONTENTS_WATER;
			}
			int kind = 0;	// 1 out of water, 2 a ledge, 3 a drop
			if (inWater && !bWater && rise >= 20.0f && pb.z <= top + 40.0f)
				kind = 1;
			else if (!inWater && rise > 20.0f && rise <= 56.0f)
				kind = 2;
			else if (rise < -20.0f && ((bWater || shallowWet) ? rise >= -800.0f : rise >= -180.0f))
				kind = 3;
			if (!kind)
				continue;
			Vector d = (pb - pa).Make2D().IsLengthLessThan(1.0f) ? (cb - ca) : (pb - pa);
			d.z = 0.0f;
			d = d.Normalize();
			TraceResult tr;
			if (kind == 3 && (pb - pa).Make2D().IsLengthLessThan(1.0f))
			{
				// (the lower floor runs on under this one's edge - jailbreak_b2's walkway ends over the water channel its finish
				// button is in, the channel's area reaching under it: off whichever edge has the lower floor out past it, the
				// side it reaches furthest past first)
				struct Side { float margin; Vector2D d; Vector at; };
				Side sides[4] = {
					{ eb->hi.x - ea->hi.x, Vector2D(1, 0), Vector(ea->hi.x, Q_max(ea->lo.y, Q_min(ca.y, ea->hi.y)), 0.0f) },
					{ ea->lo.x - eb->lo.x, Vector2D(-1, 0), Vector(ea->lo.x, ca.y, 0.0f) },
					{ eb->hi.y - ea->hi.y, Vector2D(0, 1), Vector(ca.x, ea->hi.y, 0.0f) },
					{ ea->lo.y - eb->lo.y, Vector2D(0, -1), Vector(ca.x, ea->lo.y, 0.0f) } };
				std::sort(sides, sides + 4, [](const Side &a, const Side &b) { return a.margin > b.margin; });
				bool linked = false;
				// (straight down where it stands: a floor that breaks at a touch - jailbreak_b2's glass pane over its finish channel)
				{
					Vector top(ca.x, ca.y, ca.z + HalfHumanHeight + 2.0f), bottom(ca.x, ca.y, B->GetZ(&ca) + HalfHumanHeight + 2.0f);
					UTIL_TraceHull(top, bottom, ignore_monsters, human_hull, nullptr, &tr);
					TraceResult gt;
					UTIL_TraceLine(Vector(ca.x, ca.y, ca.z + 8.0f), Vector(ca.x, ca.y, ca.z - 8.0f), ignore_monsters, nullptr, &gt);
					if (!tr.fStartSolid && tr.flFraction >= 1.0f && gt.flFraction >= 1.0f)
					{
						linked = true;
						if (cv_bot_ls_trace.value >= 2.0f)
							CONSOLE_ECHO("ls_drace step-off: %d -> %d straight down through what breaks, %.0f down\n", A->GetID(), B->GetID(), -rise);
					}
				}
				for (const Side &sd : sides)
				{
					if (linked || sd.margin < 12.0f)
						break;
					Vector e = sd.at;
					e.z = A->GetZ(&e);
					Vector from(e.x - sd.d.x * 2.0f, e.y - sd.d.y * 2.0f, e.z + HalfHumanHeight + 2.0f), over(e.x + sd.d.x * 20.0f, e.y + sd.d.y * 20.0f, e.z + HalfHumanHeight + 2.0f);
					UTIL_TraceHull(from, over, ignore_monsters, human_hull, nullptr, &tr);
					if (tr.fStartSolid || tr.flFraction < 1.0f)
						continue;
					Vector downTo(over.x, over.y, B->GetZ(&over) + HalfHumanHeight + 2.0f);
					UTIL_TraceHull(over, downTo, ignore_monsters, human_hull, nullptr, &tr);
					if (cv_bot_ls_trace.value >= 2.0f)
						CONSOLE_ECHO("ls_drace step-off: %d -> %d off its edge %.0f %.0f, %.0f down, down trace %s %.2f\n", A->GetID(), B->GetID(), sd.d.x, sd.d.y, -rise,
							tr.fStartSolid ? "start solid" : "frac", tr.flFraction);
					if (tr.fStartSolid || tr.flFraction < 1.0f || DeadlyAt(s_hurts, Vector(over.x, over.y, pb.z)))
						continue;
					d = Vector(sd.d.x, sd.d.y, 0.0f);
					linked = true;
					// (walked off there: a lane to the edge and over it - the path's own point for it is straight under its feet)
					if (s_squeezes.size() < 600)
					{
						Squeeze sq;
						sq.from = int(i);
						sq.to = int(j);
						sq.pts.push_back(Vector(e.x - sd.d.x * 24.0f, e.y - sd.d.y * 24.0f, e.z));
						sq.pts.push_back(Vector(e.x + sd.d.x * 24.0f, e.y + sd.d.y * 24.0f, e.z));
						sq.room = 64.0f;
						s_squeezes.push_back(sq);
					}
					break;
				}
				if (!linked)
					continue;
			}
			else if (kind == 3)
			{
				// (off the edge level, then down)
				Vector from(pa.x, pa.y, pa.z + HalfHumanHeight + 2.0f), over(pb.x + d.x * 18.0f, pb.y + d.y * 18.0f, pa.z + HalfHumanHeight + 2.0f);
				UTIL_TraceHull(from, over, ignore_monsters, human_hull, nullptr, &tr);
				if (cv_bot_ls_trace.value >= 2.0f && rise < -100.0f)
					CONSOLE_ECHO("ls_drace step-off: %d -> %d, %.0f down%s, out trace %s %.2f\n", A->GetID(), B->GetID(), -rise, shallowWet || bWater ? " into water" : "",
						tr.fStartSolid ? "start solid" : "frac", tr.flFraction);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					continue;
				UTIL_TraceHull(over, Vector(over.x, over.y, pb.z + HalfHumanHeight + 2.0f), ignore_monsters, human_hull, nullptr, &tr);
				if (cv_bot_ls_trace.value >= 2.0f && rise < -100.0f)
					CONSOLE_ECHO("ls_drace step-off: %d -> %d, down trace %s %.2f\n", A->GetID(), B->GetID(), tr.fStartSolid ? "start solid" : "frac", tr.flFraction);
				if (tr.fStartSolid || tr.flFraction < 1.0f || DeadlyAt(s_hurts, Vector(over.x, over.y, pb.z)))
					continue;
			}
			else
			{
				// (up from where it stands - its water's top - tucked, then over onto the floor)
				// (from a hull's half back off the edge: the wall up to it is right there)
				float base = kind == 1 ? Q_max(top, pa.z) : pa.z;
				Vector foot(pa.x - d.x * 17.0f, pa.y - d.y * 17.0f, 0.0f);
				Vector upAt(foot.x, foot.y, Q_max(base, pb.z) + HalfHumanHeight * 0.5f + 2.0f), land(pb.x + d.x * 20.0f, pb.y + d.y * 20.0f, pb.z + HalfHumanHeight * 0.5f + 2.0f);
				UTIL_TraceHull(Vector(foot.x, foot.y, base + HalfHumanHeight * 0.5f + 2.0f), upAt, ignore_monsters, head_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					continue;
				UTIL_TraceHull(upAt, land, ignore_monsters, head_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					continue;
			}
			NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
			A->ConnectTo(B, dir);
			s_out[i].push_back(int(j));
			(kind == 1 ? *wet : kind == 2 ? *up : *down) += 1;
		}
	}
	return *wet + *up + *down;
}

// Death Race: the course ends at a finish button (Deathrace_Main's "winbut"): the floor in front of the one the
// course gets to soonest. None the nav gets to: the place furthest along, as deathrun's courses end
// Death Race: leaps through godmode crates (GodLeap). A godmode crate with death crates under or round it, a floor's edge in a
// running jump's reach of it, and floor under it a body lands on (through the death crates - the godmode's on by then - and
// a floor that breaks): the edge's area linked to the landing's
// Death Race: a running jump between two floors with a hurting floor (or none) between them, at any angle - the gap links above try
// only the four sides of an area, straight out. seaside's dock shore and the slope west of it are 125 apart across a strip of shallow
// 1000-damage sea, corner to corner (south-west), and nothing linked them: the course stopped at the shore, every runner held at its
// edge (the scout's screens). From the near area's floor nearest the far one (backed onto dry floor), the learner's jump check along
// that line, at its paces; a landing on the far area links it one way
static int DraceHurtHops(size_t n)
{
	int made = 0;
	s_learnHurts = s_hurts;
	LinkCacheFresh();
	// (an area's dry standing spots on a 16 grid: the shore's areas lie half in the shallows)
	auto drySpots = [](const CNavArea *A, std::vector<Vector> *out) {
		const Extent *e = A->GetExtent();
		for (float y = e->lo.y + 8.0f; y < e->hi.y; y += 16.0f)
			for (float x = e->lo.x + 8.0f; x < e->hi.x; x += 16.0f)
			{
				Vector q(x, y, 0.0f);
				q.z = A->GetZ(&q);
				float gz;
				Vector gn;
				if (!GroundBelow(Vector(x, y, q.z + 40.0f), 80.0f, &gz, &gn) || gn.z < 0.7f || Q_fabs(gz - q.z) > StepHeight || DeadlyAt(s_hurts, Vector(x, y, gz)))
					continue;
				out->push_back(Vector(x, y, gz));
			}
	};
	std::vector<std::vector<Vector>> dry(n);
	std::vector<signed char> dryDone(n, 0);
	for (size_t i = 0; i < n && made < 200; i++)
	{
		CNavArea *A = s_areas[i];
		const Extent *ea = A->GetExtent();
		for (size_t j = 0; j < n; j++)
		{
			if (i == j)
				continue;
			CNavArea *B = s_areas[j];
			const Extent *eb = B->GetExtent();
			float dx = Q_max(0.0f, Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x)), dy = Q_max(0.0f, Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
			if (dx * dx + dy * dy > 230.0f * 230.0f || (dx < 8.0f && dy < 8.0f) || A->IsConnected(B, NUM_DIRECTIONS))
				continue;
			if (Q_fabs(B->GetCenter()->z - A->GetCenter()->z) > 120.0f)
				continue;
			for (size_t k : { i, j })
				if (!dryDone[k])
				{
					dryDone[k] = 1;
					drySpots(s_areas[k], &dry[k]);
				}
			if (dry[i].empty() || dry[j].empty())
				continue;
			// (the pairs of spots nearest first, a dozen tries)
			std::vector<std::pair<float, std::pair<int, int>>> pairs;
			for (size_t a = 0; a < dry[i].size(); a++)
				for (size_t b = 0; b < dry[j].size(); b++)
				{
					float dl = (dry[j][b] - dry[i][a]).Make2D().Length();
					float dz = dry[j][b].z - dry[i][a].z;
					if (dl >= 48.0f && dl <= 230.0f && dz <= 20.0f && dz >= -60.0f)
						pairs.push_back(std::make_pair(dl, std::make_pair(int(a), int(b))));
				}
			std::sort(pairs.begin(), pairs.end());
			bool linked = false;
			for (size_t t = 0; t < pairs.size() && t < 12 && !linked; t++)
			{
				const Vector &pa = dry[i][pairs[t].second.first], &pb = dry[j][pairs[t].second.second];
				Vector2D d = (pb - pa).Make2D();
				float dl = pairs[t].first;
				d = d / dl;
				// (only across a hurting floor or none: a walk is the nav's own)
				bool over = false;
				for (float u = 8.0f; u < dl - 8.0f && !over; u += 8.0f)
				{
					float gz;
					Vector gn;
					Vector q(pa.x + d.x * u, pa.y + d.y * u, pa.z + 40.0f);
					over = !GroundBelow(q, 200.0f, &gz, &gn) || DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
				}
				if (!over)
					break;	// (the nearest pair walks it: not a jump)
				Vector land, nrm;
				bool jumped = false;
				s_takeoffExact = true;
				s_lipReach = true;
				float s_jumpSpeedUsed = 0.0f;
				for (float sp : s_jumpPaces)
				{
					s_jumpSpeed = sp;
					jumped = GapJumpVec(pa, d, true, &land, &nrm, false);
					s_jumpSpeedUsed = sp;
					if (jumped)
						break;
				}
				s_jumpSpeed = 0.0f;
				s_takeoffExact = false;
				s_lipReach = false;
				if (!jumped)
					continue;
				float paceUsed = s_jumpSpeedUsed;
				Vector at(land.x, land.y, land.z + 8.0f);
				CNavArea *dest = TheNavAreaGrid.GetNavArea(&at);
				if (dest != B || DeadlyAt(s_hurts, land))
					continue;
				A->ConnectTo(B, Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH));
				s_out[i].push_back(int(j));
				s_runJumps.insert(std::make_pair(A->GetID(), B->GetID()));
				// (the runtime's jump for this link is this one - its takeoff on the dry spot it was found from: left to the edge search, it
				// took off from wherever A's edge was nearest B - seaside's dock end, 224 short of the finish platform - and ran off into the
				// 100-damage water, V1_seaside's 23 deaths)
				if (!FindLink(s_linkJumps, A->GetID(), B->GetID()))
				{
					LinkJump lj;
					lj.from = A->GetID();
					lj.to = B->GetID();
					lj.has = true;
					lj.takeoff = pa;
					lj.land = land;
					lj.d = d;
					lj.pace = paceUsed;
					lj.tuck = true;
					s_linkJumps.push_back(lj);
				}
				made++;
				linked = true;
				if (cv_bot_ls_trace.value >= 2.0f)
					CONSOLE_ECHO("ls_drace hop: area %d -> %d over a hurting floor, %.0f from %.0f %.0f %.0f to %.0f %.0f %.0f\n", A->GetID(), B->GetID(), dl, pa.x, pa.y, pa.z, land.x, land.y, land.z);
			}
		}
	}
	return made;
}

static int DraceGodLeaps(size_t n)
{
	int made = 0;
	int crates = LsDraceCrateCount();
	for (int c = 0; c < crates && s_godLeaps.size() < 32; c++)
	{
		if (LsDraceCrateKind(c) != LSC_GOD || !LsDraceCrateLive(c))
			continue;
		Vector lo, hi;
		LsDraceCrateBox(c, &lo, &hi);
		Vector mid = (lo + hi) * 0.5f;
		// (down from it, the crates and the floors that break out of the way: where a body comes down - through the middle of
		// a floor that breaks there, calle's hatch, the crate hung a little off its middle)
		LsDraceCratesSolid(false);
		for (const BreakFloor &bf : s_breakFloors)
			if (CBaseEntity *pF = bf.ent)
				pF->pev->solid = SOLID_NOT;
		TraceResult tr;
		UTIL_TraceLine(Vector(mid.x, mid.y, lo.z - 1.0f), Vector(mid.x, mid.y, lo.z - 700.0f), ignore_monsters, nullptr, &tr);
		int floor = -1;
		Vector land(mid.x, mid.y, tr.vecEndPos.z);
		if (!tr.fStartSolid && tr.flFraction < 1.0f)
			for (size_t f = 0; f < s_breakFloors.size(); f++)
			{
				const BreakFloor &bf = s_breakFloors[f];
				if (mid.x >= bf.lo.x && mid.x <= bf.hi.x && mid.y >= bf.lo.y && mid.y <= bf.hi.y && bf.hi.z > land.z && bf.hi.z < lo.z)
				{
					floor = int(f);
					land.x = (bf.lo.x + bf.hi.x) * 0.5f;
					land.y = (bf.lo.y + bf.hi.y) * 0.5f;
				}
			}
		bool fits = false;
		if (!tr.fStartSolid && tr.flFraction < 1.0f)
		{
			TraceResult ht;
			UTIL_TraceHull(Vector(land.x, land.y, lo.z - HalfHumanHeight), Vector(land.x, land.y, lo.z - 700.0f), ignore_monsters, human_hull, nullptr, &ht);
			fits = !ht.fStartSolid && ht.flFraction < 1.0f && Q_fabs(ht.vecEndPos.z - HalfHumanHeight - land.z) < 24.0f;
		}
		for (const BreakFloor &bf : s_breakFloors)
			if (CBaseEntity *pF = bf.ent)
				pF->pev->solid = SOLID_BSP;
		LsDraceCratesSolid(true);
		if (cv_bot_ls_trace.value >= 2.0f)
			CONSOLE_ECHO("ls_drace godleap: crate %d at %.0f %.0f %.0f, down to %.0f %.0f %.0f, fits %d, floor %d\n", c, mid.x, mid.y, mid.z, land.x, land.y, land.z, fits ? 1 : 0, floor);
		if (!fits)
			continue;
		// (only where death crates are what's in the way: under it, or round where it comes down)
		bool deaths = false;
		for (float z = land.z; z < lo.z && !deaths; z += 24.0f)
			deaths = LsDraceNearDeath(Vector(mid.x, mid.y, z), 24.0f);
		bool dbg = cv_bot_ls_trace.value >= 2.0f;
		if (!deaths)
		{
			if (dbg)
				CONSOLE_ECHO("ls_drace godleap: crate %d - no death crates under it\n", c);
			continue;
		}
		Vector landUp(land.x, land.y, land.z + 30.0f);
		CNavArea *B = TheNavAreaGrid.GetNavArea(&landUp, 60.0f);
		int ib = B ? Index(B) : -1;
		if (ib < 0 || s_deadly[ib] || Q_fabs(B->GetZ(&land) - land.z) > 24.0f)
		{
			if (dbg)
				CONSOLE_ECHO("ls_drace godleap: crate %d - no area to land in (%d)\n", c, B ? int(B->GetID()) : -1);
			continue;
		}
		// (the edge: the nearest floor a running jump from reaches it - its feet no higher than over it, its head up to its bottom)
		int best = -1;
		float bestD = 1e9f;
		Vector bestT, bestFloor;
		for (size_t i = 0; i < n; i++)
		{
			if (int(i) == ib || s_deadly[i] || s_areas[i]->IsConnected(B, NUM_DIRECTIONS))
				continue;
			Vector t;
			s_areas[i]->GetClosestPointOnArea(&mid, &t);
			float gz;
			Vector gn;
			float cx = Q_max(lo.x, Q_min(t.x, hi.x)), cy = Q_max(lo.y, Q_min(t.y, hi.y));
			float d = Vector2D(t.x - cx, t.y - cy).Length();
			if (d > 150.0f || d >= bestD)
				continue;
			if (!GroundBelow(Vector(t.x, t.y, s_areas[i]->GetZ(&t) + 40.0f), 80.0f, &gz, &gn) || gn.z < 0.7f)
			{
				if (dbg)
					CONSOLE_ECHO("ls_drace godleap: crate %d - #%d no floor at %.0f %.0f\n", c, s_areas[i]->GetID(), t.x, t.y);
				continue;
			}
			if (gz + HumanHeight + 40.0f < lo.z || gz > hi.z + 40.0f || gz < land.z + 40.0f)
			{
				if (dbg)
					CONSOLE_ECHO("ls_drace godleap: crate %d - #%d floor %.0f out of reach\n", c, s_areas[i]->GetID(), gz);
				continue;
			}
			// (where a body stands there: the area's edge can run under a curb - calle's plank has one along each side)
			{
				Vector ctr = *s_areas[i]->GetCenter();
				for (int k = 0; k < 12; k++)
				{
					TraceResult st;
					// (a body set down there from a little over it, onto that floor - a zero-length check missed the plank's rail)
					Vector body(t.x, t.y, gz + HalfHumanHeight + 19.0f);
					UTIL_TraceHull(body, Vector(t.x, t.y, gz + HalfHumanHeight - 4.0f), ignore_monsters, human_hull, nullptr, &st);
					if (!st.fStartSolid && !st.fAllSolid && st.flFraction < 1.0f && Q_fabs(st.vecEndPos.z - HalfHumanHeight - gz) < 3.0f)
						break;
					Vector2D in = (ctr - t).Make2D();
					if (in.Length() < 4.0f)
						break;
					in = in.Normalize() * 4.0f;
					t.x += in.x;
					t.y += in.y;
				}
			}
			// (the way to it open: nothing but the crates between)
			LsDraceCratesSolid(false);
			TraceResult wt;
			Vector a(t.x, t.y, gz + HalfHumanHeight + 40.0f), b(mid.x, mid.y, Q_max(a.z, mid.z));	// (at a jump's height: over a curb)
			UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &wt);
			LsDraceCratesSolid(true);
			if (wt.fStartSolid || wt.flFraction < 1.0f)
			{
				if (dbg)
					CONSOLE_ECHO("ls_drace godleap: crate %d - #%d way blocked (%s %.2f) %.0f %.0f %.0f to %.0f %.0f %.0f, hit %s\n", c, s_areas[i]->GetID(), wt.fStartSolid ? "start solid" : "frac", wt.flFraction,
						a.x, a.y, a.z, b.x, b.y, b.z, wt.pHit ? STRING(VARS(wt.pHit)->classname) : "-");
				continue;
			}
			best = int(i);
			bestD = d;
			bestT = Vector(t.x, t.y, gz);
		}
		if (best < 0)
		{
			if (dbg)
				CONSOLE_ECHO("ls_drace godleap: crate %d - no edge in reach\n", c);
			continue;
		}
		GodLeap g;
		g.from = best;
		g.to = ib;
		g.crate = c;
		g.floor = floor;
		g.takeoff = bestT;
		g.aim = mid;
		g.land = land;
		s_areas[best]->ConnectTo(B, NORTH);
		s_out[best].push_back(ib);
		s_godLeaps.push_back(g);
		made++;
		if (floor >= 0)
		{
			// (and the same edge's jump down through the hole once it's broken: the air keys over it, then straight down - the crate's
			// gone with the first one through, and the rest of calle's runners had no way on from its plank)
			GodLeap d = g;
			d.drop = true;
			d.crate = -1;
			const BreakFloor &bf = s_breakFloors[floor];
			d.aim = Vector((bf.lo.x + bf.hi.x) * 0.5f, (bf.lo.y + bf.hi.y) * 0.5f, bf.hi.z);
			s_godLeaps.push_back(d);
		}
		CONSOLE_ECHO("Loner-Strike Death Race: a leap through the godmode crate at %.0f %.0f %.0f, from #%d (%.0f %.0f %.0f) down to #%d%s\n", mid.x, mid.y, mid.z,
			s_areas[best]->GetID(), bestT.x, bestT.y, bestT.z, B->GetID(), floor >= 0 ? " through a floor it breaks" : "");
	}
	return made;
}

// (a leap's way open now: the godmode crate's while it's there to take; the drop's once the floor under it is broken)
static bool GodLeapLive(const GodLeap &G)
{
	if (!G.drop)
		return LsDraceCrateLive(G.crate);
	if (G.floor < 0 || size_t(G.floor) >= s_breakFloors.size())
		return false;
	CBaseEntity *pF = s_breakFloors[G.floor].ent;
	return !pF || pF->pev->solid == SOLID_NOT || pF->pev->health <= 0.0f;
}

// (a leap's push in the air, the world's way: at the crate; for a drop, at the hole, and held back over it to come down straight -
// the move's air acceleration stops a run in a few commands. Zero: no push)
static Vector2D GodLeapAirWish(const GodLeap &G, const Vector &pos, const Vector &vel, float grav = 800.0f)
{
	Vector2D to = (G.aim - pos).Make2D();
	float d = to.Length();
	float sp = vel.Make2D().Length();
	// (a drop: the pace across that brings it over the hole's middle as the feet come down to it - from the time left to fall that far,
	// the push against what's off: calle's droppers turned their run toward the hole at the same speed, braked their way short and came
	// down 7-20 short on the ring of crates round it, two a round, b129)
	if (G.drop)
	{
		float h = pos.z - (G.aim.z + HalfHumanHeight);
		float disc = vel.z * vel.z + 2.0f * grav * h;
		if (disc < 0.0f || h < -24.0f)
			return sp > 15.0f ? -vel.Make2D() / sp : Vector2D(0, 0);
		float t = Q_max(0.05f, (vel.z + sqrtf(disc)) / grav);
		Vector2D vh = vel.Make2D();
		Vector2D dv = to / t - vh;
		if (!dv.IsLengthGreaterThan(6.0f))
			return Vector2D(0, 0);
		// (the part of it ahead along the way it moves is no push at all - the air keys add nothing past 30 that way: the velocity turned
		// toward where it has to go instead, braked where it's too fast - braked first and turned late, calle's droppers came down 18 west of
		// the hole on its crate ring, b141)
		float vl = vh.Length();
		if (vl > 30.0f)
		{
			Vector2D vn = vh / vl;
			float fwd = DotProduct(dv, vn);
			if (fwd > 0.0f)
			{
				Vector2D perp = dv - vn * fwd;
				return perp.IsLengthGreaterThan(4.0f) ? perp.Normalize() : Vector2D(0, 0);
			}
		}
		return dv.Normalize();
	}
	if (d < 1.0f)
		return Vector2D(0, 0);
	// (the way it moves turned toward the aim, as a person strafes in the air: a push straight at it adds nothing past the move's
	// 30 a command cap once the run is mostly that way already - a run slid along calle's rail kept its line west of the hole)
	float ds = Q_max(sp, 100.0f);
	Vector2D want = to / d * ds - vel.Make2D();
	float wl = want.Length();
	return wl > 1.0f ? want / wl : to / d;
}

static int GodLeapOf(int ia, int ib)
{
	int any = -1;
	for (size_t k = 0; k < s_godLeaps.size(); k++)
		if (s_godLeaps[k].from == ia && s_godLeaps[k].to == ib)
		{
			if (GodLeapLive(s_godLeaps[k]))
				return int(k);
			if (any < 0)
				any = int(k);
		}
	return any;
}

// (Death Race) a steep ramp under a button no floor is near, down to a floor: its foot (*foot) and the way up it (*uphill). badday's two
// winbuts are at the tops of 63-degree ramps rising from its end room's floor - no floor within reach, the nav never got to one
// (Death Race) a finish button no floor has in reach, but a running jump at it does - abo's winbut is 144 over the foot of the 37-degree
// slope under it and 68 out of a standing jump's reach from its lowest spot; people run down the slope and jump at the wall, the use
// pressed in the air at its top. From a spot, along dir at run pace: the flight, the body stopped by the wall and sliding up it,
// and how near the body's middle comes to the button's box (the game's use reach is 64 from it, in front of the eyes)
static float DraceLeapNear(CBaseEntity *pBtn, const Vector &feet, const Vector2D &dir, float pace)
{
	Vector lo = pBtn->pev->absmin, hi = pBtn->pev->absmax;
	Vector o(feet.x, feet.y, feet.z + HalfHumanHeight + 1.0f), prev = o;
	bool wall = false;
	float best = 1e9f;
	for (float t = 0.02f; t <= 1.0f; t += 0.02f)
	{
		Vector next(wall ? prev.x : o.x + dir.x * pace * t, wall ? prev.y : o.y + dir.y * pace * t, o.z + 268.3f * t - 400.0f * t * t);
		TraceResult tr;
		UTIL_TraceHull(prev, next, ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.fAllSolid)
			break;
		if (tr.flFraction < 1.0f)
		{
			if (tr.vecPlaneNormal.z > 0.7f && t > 0.2f)
				break;	// (down again on a floor)
			wall = true;
			next = Vector(tr.vecEndPos.x, tr.vecEndPos.y, next.z);
			UTIL_TraceHull(tr.vecEndPos, next, ignore_monsters, human_hull, nullptr, &tr);
			if (tr.flFraction < 1.0f)
				break;
		}
		Vector q(Q_max(lo.x, Q_min(next.x, hi.x)), Q_max(lo.y, Q_min(next.y, hi.y)), Q_max(lo.z, Q_min(next.z, hi.z)));
		best = Q_min(best, (q - next).Length());
		prev = next;
		if (t > 0.3f && next.z < o.z - 80.0f)
			break;
	}
	return best;
}

static bool DraceLeapTakeoff(CBaseEntity *pBtn, Vector *spot, Vector2D *dir, float *run)
{
	Vector c = pBtn->Center();
	float bestScore = 1e9f;
	bool found = false;
	for (size_t i = 0; i < s_areas.size(); i++)
	{
		if (s_prog[i] < 0.0f || s_deadly[i])
			continue;
		const Extent *e = s_areas[i]->GetExtent();
		if (Q_max(Q_max(e->lo.x - c.x, c.x - e->hi.x), Q_max(e->lo.y - c.y, c.y - e->hi.y)) > 260.0f)
			continue;
		for (float x = e->lo.x + 4.0f; x <= e->hi.x - 4.0f; x += 8.0f)
			for (float y = e->lo.y + 4.0f; y <= e->hi.y - 4.0f; y += 8.0f)
			{
				Vector2D d(c.x - x, c.y - y);
				float dl = d.Length();
				if (dl < 24.0f || dl > 260.0f)
					continue;
				d = d / dl;
				float gz;
				Vector gn;
				if (!GroundBelow(Vector(x, y, s_areas[i]->GetZ(x, y) + 40.0f), 80.0f, &gz, &gn) || gn.z < 0.7f)
					continue;
				Vector feet(x, y, gz);
				if (c.z - gz > 260.0f || c.z < gz)
					continue;
				// (a run-up behind it on the floor: 96 at least)
				float runUp = 0.0f;
				for (float b = 16.0f; b <= 160.0f; b += 16.0f)
				{
					float bz;
					Vector bn;
					Vector bp(x - d.x * b, y - d.y * b, gz + 60.0f + b);
					TraceResult bt;
					UTIL_TraceHull(Vector(x, y, gz + HalfHumanHeight + 2.0f), Vector(bp.x, bp.y, gz + HalfHumanHeight + 2.0f + b * 0.8f), ignore_monsters, human_hull, nullptr, &bt);
					if (bt.flFraction < 1.0f || !GroundBelow(bp, 140.0f + 2.0f * b, &bz, &bn) || bn.z < 0.7f || DeadlyAt(s_hurts, Vector(bp.x, bp.y, bz)))
						break;
					runUp = b;
				}
				if (runUp < 96.0f)
					continue;
				float near = DraceLeapNear(pBtn, feet, d, 240.0f);
				if (near > 52.0f)
					continue;
				// (the nearest the flight comes, then the shortest jump: less to go wrong)
				float score = near + dl * 0.1f;
				if (score < bestScore)
				{
					bestScore = score;
					*spot = feet;
					*dir = d;
					*run = runUp;
					found = true;
				}
			}
	}
	return found;
}

static bool DraceSurfFoot(const Vector &c, Vector *foot, Vector2D *uphill)
{
	static const float rr[4] = { 16.0f, 32.0f, 48.0f, 72.0f };
	for (int ri = 0; ri < 4; ri++)
		for (int a = 0; a < 8; a++)
		{
			float ang = float(a) * float(M_PI) * 0.25f;
			Vector2D d(cosf(ang), sinf(ang));
			Vector p(c.x + d.x * rr[ri], c.y + d.y * rr[ri], c.z - 4.0f);
			TraceResult tr;
			UTIL_TraceLine(p, p - Vector(0, 0, 160.0f), ignore_monsters, nullptr, &tr);
			if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.25f || tr.vecPlaneNormal.z >= 0.7f)
				continue;
			// (down the ramp, along its fall line, till what's under is a floor that holds)
			Vector2D down(tr.vecPlaneNormal.x, tr.vecPlaneNormal.y);
			if (!down.IsLengthGreaterThan(0.1f))
				continue;
			down = down.Normalize();
			Vector q = tr.vecEndPos;
			for (int k = 0; k < 120; k++)
			{
				Vector n2(q.x + down.x * 8.0f, q.y + down.y * 8.0f, q.z + 4.0f);
				TraceResult dt;
				UTIL_TraceLine(n2, n2 - Vector(0, 0, 400.0f), ignore_monsters, nullptr, &dt);
				if (dt.fStartSolid || dt.flFraction >= 1.0f)
					break;
				if (dt.vecPlaneNormal.z >= 0.7f)
				{
					// (a body's room on it, past the ramp's toe)
					Vector f2(dt.vecEndPos.x + down.x * 18.0f, dt.vecEndPos.y + down.y * 18.0f, dt.vecEndPos.z);
					TraceResult ht;
					UTIL_TraceHull(Vector(f2.x, f2.y, f2.z + HalfHumanHeight + 2.0f), Vector(f2.x, f2.y, f2.z + HalfHumanHeight + 2.0f), ignore_monsters, human_hull, nullptr, &ht);
					if (ht.fStartSolid || ht.fAllSolid || DeadlyAt(s_hurts, f2))
						break;
					*foot = f2;
					*uphill = Vector2D(-down.x, -down.y);
					return true;
				}
				q = dt.vecEndPos;
			}
		}
	return false;
}

static void DraceFinish()
{
	s_finish.clear();
	s_finishPick = -1;
	int nb = LsDraceWinButtons();
	float bestProg = 1e9f;
	for (int b = 0; b < nb; b++)
	{
		CBaseEntity *pBtn = LsDraceWinButton(b);
		if (!pBtn)
			continue;
		Vector c = pBtn->Center();
		Finish f;
		f.btn = pBtn;
		float bestD = 1e9f;
		for (size_t i = 0; i < s_areas.size(); i++)
		{
			if (s_prog[i] < 0.0f || s_deadly[i])
				continue;
			Vector p;
			s_areas[i]->GetClosestPointOnArea(&c, &p);
			float up = c.z - p.z;
			// (or in reach at a jump's top - abo's winbut is 146 over the slope under it: people jump and use it there)
			bool jumpReach = false;
			if (up > 110.0f)
			{
				Vector apex(p.x, p.y, p.z + HalfHumanHeight + 44.0f), lo = pBtn->pev->absmin, hi = pBtn->pev->absmax;
				Vector gap(Q_max(Q_max(lo.x - apex.x, 0.0f), apex.x - hi.x), Q_max(Q_max(lo.y - apex.y, 0.0f), apex.y - hi.y), Q_max(Q_max(lo.z - apex.z, 0.0f), apex.z - hi.z));
				jumpReach = gap.Length() <= 62.0f;
			}
			if (up < -24.0f || (up > 110.0f && !jumpReach))
				continue;
			float d = (p - c).Make2D().Length();
			if (d < bestD)
			{
				bestD = d;
				f.idx = int(i);
				f.spot = p;
			}
		}
		f.reached = f.idx >= 0 && bestD <= 100.0f;
		// (no floor in reach: up a steep ramp under it, from its foot - on the course)
		Vector foot;
		Vector2D up;
		if (!f.reached && LsDraceOn() && DraceSurfFoot(c, &foot, &up))
		{
			CNavArea *FA = TheNavAreaGrid.GetNavArea(&foot, 60.0f);
			int fi = FA ? Index(FA) : -1;
			if (fi >= 0 && s_prog[fi] >= 0.0f && !s_deadly[fi])
			{
				f.idx = fi;
				f.spot = foot;
				f.surf = true;
				f.uphill = up;
				f.reached = true;
				CONSOLE_ECHO("Loner-Strike Death Race: finish button %d pressed from the top of a steep ramp, climbed from %.0f %.0f %.0f (up %.2f %.2f)\n", b, foot.x, foot.y, foot.z, up.x, up.y);
			}
			else
				CONSOLE_ECHO("Loner-Strike Death Race: finish button %d over a steep ramp from %.0f %.0f %.0f, its foot not on the course yet\n", b, foot.x, foot.y, foot.z);
		}
		// (no floor in reach, no ramp: a running jump at it, pressed in the air)
		if (!f.reached && LsDraceOn())
		{
			Vector ls;
			Vector2D ld;
			float lr;
			if (DraceLeapTakeoff(pBtn, &ls, &ld, &lr))
			{
				CNavArea *LA = TheNavAreaGrid.GetNavArea(&ls, 60.0f);
				int li = LA ? Index(LA) : -1;
				if (li >= 0 && s_prog[li] >= 0.0f && !s_deadly[li])
				{
					f.idx = li;
					f.spot = ls;
					f.leap = true;
					f.leapDir = ld;
					f.leapRun = lr;
					f.reached = true;
					CONSOLE_ECHO("Loner-Strike Death Race: finish button %d pressed in the air from a running jump off %.0f %.0f %.0f toward %.2f %.2f, %.0f of run-up\n", b, ls.x, ls.y, ls.z, ld.x, ld.y, lr);
				}
			}
		}
		if (f.reached && s_prog[f.idx] < bestProg)
		{
			bestProg = s_prog[f.idx];
			s_finishPick = int(s_finish.size());
		}
		s_finish.push_back(f);
	}
	if (s_finishPick >= 0)
	{
		s_endIdx = s_finish[s_finishPick].idx;
		s_course = s_prog[s_endIdx];
	}
	CONSOLE_ECHO("Loner-Strike Death Race: %d finish buttons, %s\n", nb, s_finishPick >= 0 ? "the course gets to one" : "THE NAV DOESN'T GET TO ONE (the course ends where it gets furthest)");
}

static bool GateShut(const Gate &g)
{
	CBaseEntity *p = g.ent;
	if (!p || p->pev->solid == SOLID_NOT || (p->pev->effects & EF_NODRAW) || p->pev->deadflag != DEAD_NO)
		return false;
	if (!IsIntersectingBox(g.a, g.b, p->pev->absmin - Vector(16, 16, HalfHumanHeight), p->pev->absmax + Vector(16, 16, HalfHumanHeight)))
		return false;
	// (its box is across the way; a hull along the course gets by - a door slid aside, still across its line - or
	// meets it)
	TraceResult tr;
	UTIL_TraceHull(g.a, g.b, ignore_monsters, human_hull, nullptr, &tr);
	if (!tr.fStartSolid && tr.flFraction >= 1.0f)
		return false;
	// (something else first - the world, a crate: that one's own test says; a twin of it - the other half of the same
	// door, as underground's start floor - is it too)
	if (tr.pHit == p->edict())
		return true;
	return tr.pHit && !FNullEnt(tr.pHit) && !FStringNull(VARS(tr.pHit)->targetname) && !FStringNull(p->pev->targetname)
		&& FStrEq(STRING(VARS(tr.pHit)->targetname), STRING(p->pev->targetname));
}

// Death Race: what's shut across the course when the map starts - the start's door or wall, a door later on - and
// the button that opens it, if the course gets to that
static void DraceGates()
{
	s_gates.clear();
	if (s_startIdx < 0 || s_toEnd[s_startIdx] < 0.0f)
		return;
	std::vector<int> chain;
	for (int i = s_startIdx, hops = 0; i >= 0 && hops < 3000; hops++)
	{
		chain.push_back(i);
		if (i == s_endIdx)
			break;
		i = s_next[i];
	}
	const char *classes[] = { "func_door", "func_door_rotating", "func_breakable", "func_wall_toggle" };
	for (const char *cls : classes)
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr && s_gates.size() < 32;)
		{
			if (FStringNull(pEnt->pev->targetname) || LsDraceCrateEnt(pEnt->pev) || pEnt->pev->solid == SOLID_NOT)
				continue;
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
			if (FClassnameIs(pEnt->pev, "func_door"))
			{
				// (where it is when shut)
				Vector shift = static_cast<CBaseToggle *>(pEnt)->m_vecPosition1 - pEnt->pev->origin;
				lo = lo + shift;
				hi = hi + shift;
			}
			// (a floor, a step - but a door that's a floor the course drops through is a gate too: underground's start
			// floor opens under the runners when its button is pressed)
			if (hi.z - lo.z < 40.0f && !FClassnameIs(pEnt->pev, "func_door"))
				continue;
			// (the step of the course that goes through it, not one that only passes its corner: badday's start door got
			// the course's first step past its end - 894 along, its line clear of the door, "open" - when the runners meet it
			// 3000 along; a step crossing its own box first, then within a hull of it)
			int crossK = -1;
			for (int pass = 0; pass < 2 && crossK < 0; pass++)
			{
				Vector pad = pass == 0 ? Vector(0, 0, HalfHumanHeight) : Vector(16, 16, HalfHumanHeight);
				for (size_t k = 0; k + 1 < chain.size() && crossK < 0; k++)
				{
					Vector a = *s_areas[chain[k]]->GetCenter() + Vector(0, 0, HalfHumanHeight), b = *s_areas[chain[k + 1]]->GetCenter() + Vector(0, 0, HalfHumanHeight);
					if (IsIntersectingBox(a, b, lo - pad, hi + pad))
						crossK = int(k);
				}
			}
			for (size_t k = (crossK >= 0 ? size_t(crossK) : chain.size()); k + 1 < chain.size(); k++)
			{
				Vector a = *s_areas[chain[k]]->GetCenter() + Vector(0, 0, HalfHumanHeight), b = *s_areas[chain[k + 1]]->GetCenter() + Vector(0, 0, HalfHumanHeight);
				Gate g;
				g.ent = pEnt;
				g.a = a;
				g.b = b;
				g.mid = (lo + hi) * 0.5f;
				g.from = chain[k];
				g.prog = s_prog[chain[k]];
				g.toEnd = s_toEnd[chain[k]];
				float bestD = 1e9f;
				for (size_t ti = 0; ti < s_traps.size(); ti++)
				{
					const Trap &t = s_traps[ti];
					if (t.spotIdx < 0 || s_prog[t.spotIdx] < 0.0f || !InTrap(t, g.mid, 4.0f))
						continue;
					float d = (t.btn - g.mid).Length();
					if (d < bestD)
					{
						bestD = d;
						g.trap = int(ti);
					}
				}
				s_gates.push_back(g);
				CONSOLE_ECHO("Loner-Strike Death Race: gate %s '%s' at %.0f %.0f %.0f, %.0f units along the course%s\n", cls, STRING(pEnt->pev->targetname), g.mid.x, g.mid.y, g.mid.z,
					g.prog, g.trap >= 0 ? ", opened by a button" : "");
				break;
			}
		}
}

static void Build()
{
	s_ready = false;
	// (indexes into the last nav's tables are no good now)
	ResetBots();
	Q_memset(s_btnDown, 0, sizeof(s_btnDown));
	s_areas.clear();
	s_idx.clear();
	s_out.clear();
	s_traps.clear();
	s_teles.clear();
	s_doorLinks.clear();
	s_runJumps.clear();
	s_crouchLinks.clear();
	s_finish.clear();
	s_finishPick = -1;
	s_gates.clear();
	s_crateLinks.clear();
	s_rideWalls.clear();
	s_crateLinkOut.clear();
	s_squeezes.clear();
	s_sqGen++;
	s_crateFloor.clear();
	s_pushes.clear();
	s_ladders.clear();
	s_breakFloors.clear();
	s_godLeaps.clear();
	s_endIdx = s_startIdx = s_tStartIdx = -1;
	s_course = 0.0f;

	// (Death Race: a link the nav has across a gap that goes through a death crate - a jump the learner judged over
	// a wall of them - is no way: it goes, before Death Race's own ways through and over them are made)
	if (LsDraceOn())
	{
		int cut = 0, crates = LsDraceCrateCount();
		for (CNavArea *A : TheNavAreaList)
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = A->GetAdjacentCount((NavDirType)dir) - 1; k >= 0; k--)
				{
					CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
					if (!B || !LsDrSeparated(A, B) || LsRideLink(B, A))
						continue;
					Vector cb = *B->GetCenter(), pa, pb;
					A->GetClosestPointOnArea(&cb, &pa);
					B->GetClosestPointOnArea(&pa, &pb);
					Vector a(pa.x, pa.y, pa.z + HalfHumanHeight), b(pb.x, pb.y, pb.z + HalfHumanHeight);
					for (int c = 0; c < crates; c++)
					{
						if (LsDraceCrateKind(c) != LSC_DEATH || !LsDraceCrateLive(c))
							continue;
						Vector lo, hi;
						LsDraceCrateBox(c, &lo, &hi);
						if (IsIntersectingBox(a, b, lo - Vector(16, 16, HalfHumanHeight), hi + Vector(16, 16, HalfHumanHeight)))
						{
							A->Disconnect(B);
							cut++;
							break;
						}
					}
				}
		if (cut)
			CONSOLE_ECHO("Loner-Strike Death Race: %d nav links through death crates cut\n", cut);
		// (and a link the nav has up more than a duck-jump goes - out of water aside: bermuda's spawn floor was linked
		// straight up 244 to the course above it, and the runners walked circles under it the round long. Ladders,
		// pushes and teleports are their own links, made below)
		int high = 0;
		for (CNavArea *A : TheNavAreaList)
		{
			if (LsDraceWater(*A->GetCenter() + Vector(0, 0, 4.0f)))
				continue;
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = A->GetAdjacentCount((NavDirType)dir) - 1; k >= 0; k--)
				{
					CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
					if (!B || LsRideLink(B, A))
						continue;	// (a lift's ride up is no climb)
					Vector cb = *B->GetCenter(), pa, pb;
					A->GetClosestPointOnArea(&cb, &pa);
					B->GetClosestPointOnArea(&pa, &pb);
					if (pb.z - pa.z > 66.0f)
					{
						A->Disconnect(B);
						high++;
					}
				}
		}
		if (high)
			CONSOLE_ECHO("Loner-Strike Death Race: %d nav links up more than a jump cut\n", high);
		// (and a nav ladder whose top or foot area is nowhere near its own top or foot - jailbreak_b2's bunk-bed ladders, 68 tall,
		// have tops on the cell block's roof 1150 units off: runners in their cells climbed the bunk for a path over the roof)
		int ladderCut = 0;
		for (CNavLadder *l : TheNavLadderList)
		{
			auto far = [](CNavArea *a, const Vector &at) {
				if (!a)
					return false;
				Vector c;
				a->GetClosestPointOnArea(&at, &c);
				return (c - at).Make2D().IsLengthGreaterThan(80.0f) || Q_fabs(c.z - at.z) > 48.0f;
			};
			CNavArea **tops[4] = { &l->m_topForwardArea, &l->m_topLeftArea, &l->m_topRightArea, &l->m_topBehindArea };
			for (CNavArea **t : tops)
				if (far(*t, l->m_top))
				{
					*t = nullptr;
					ladderCut++;
				}
			if (far(l->m_bottomArea, l->m_bottom))
			{
				l->m_bottomArea = nullptr;
				ladderCut++;
			}
		}
		if (ladderCut)
			CONSOLE_ECHO("Loner-Strike Death Race: %d nav ladder ends far from the ladder cut\n", ladderCut);
	}

	size_t n = IndexNav();
	if (!n)
		return;
	TrainsAside trainsAside;	// (the course is judged as the map is once its crushers have rolled)

	// teleports: from the areas under the trigger to where it sends you (a link in the nav too,
	// so paths go through them)
	// (and everywhere the map can rewire one to send you: deathrun_starwars' teleport out of its water room points
	// nowhere until the first runner down breaks the glass floor, then on to the next stage ten seconds later)
	std::vector<std::pair<CBaseEntity *, string_t>> teleDests;
	for (CBaseEntity *pT = nullptr; (pT = UTIL_FindEntityByClassname(pT, "trigger_teleport")) != nullptr;)
	{
		if (!FStringNull(pT->pev->target))
			teleDests.push_back(std::make_pair(pT, pT->pev->target));
		if (FStringNull(pT->pev->targetname) || DrOff(1024))
			continue;
		for (CBaseEntity *pC = nullptr; (pC = UTIL_FindEntityByClassname(pC, "trigger_changetarget")) != nullptr;)
		{
			string_t nt = string_t(QString::qstring_t(static_cast<CTriggerChangeTarget *>(pC)->LsNewTarget()));
			if (!FStringNull(pC->pev->target) && FStrEq(STRING(pC->pev->target), STRING(pT->pev->targetname)) && !FStringNull(nt) && (FStringNull(pT->pev->target) || !FStrEq(STRING(nt), STRING(pT->pev->target))))
				teleDests.push_back(std::make_pair(pT, nt));
		}
	}
	for (const auto &td : teleDests)
	{
		CBaseEntity *pTele = td.first;
		CBaseEntity *pDest = UTIL_FindEntityByTargetname(nullptr, STRING(td.second));
		if (!pDest)
			continue;
		// (where you end up: a destination over a shaft drops you into the next teleport - followed)
		Vector dest = pDest->pev->origin;
		CNavArea *destArea = nullptr;
		for (int chain = 0; chain < 4 && !destArea; chain++)
		{
			destArea = TheNavAreaGrid.GetNavArea(&dest, 400.0f);
			if (destArea)
				break;
			TraceResult tr;
			UTIL_TraceLine(dest, dest - Vector(0, 0, 8192.0f), ignore_monsters, nullptr, &tr);
			Vector bottom = tr.vecEndPos + Vector(0, 0, 16.0f);
			CBaseEntity *pNext = nullptr, *pFound = nullptr;
			while ((pNext = UTIL_FindEntityByClassname(pNext, "trigger_teleport")) != nullptr)
				if (pNext != pTele && bottom.x >= pNext->pev->absmin.x && bottom.x <= pNext->pev->absmax.x && bottom.y >= pNext->pev->absmin.y
					&& bottom.y <= pNext->pev->absmax.y && bottom.z >= pNext->pev->absmin.z - 32.0f && bottom.z <= pNext->pev->absmax.z && !FStringNull(pNext->pev->target))
					pFound = pNext;
			CBaseEntity *pNextDest = pFound ? UTIL_FindEntityByTargetname(nullptr, STRING(pFound->pev->target)) : nullptr;
			if (!pNextDest)
				break;
			dest = pNextDest->pev->origin;
		}
		int to = Index(destArea);
		if (to < 0)
			continue;
		Vector lo = pTele->pev->absmin, hi = pTele->pev->absmax;
		// (a small one - a doorway's few units, deathrun_dojo's way out of its first room: 8 by 8 inside a doorway the nav
		// stops short of - is walked into from the floor round it: the areas within a body's width of its middle)
		bool tiny = hi.x - lo.x < 32.0f || hi.y - lo.y < 32.0f;
		Vector mid = (lo + hi) * 0.5f;
		int linked = 0;
		for (size_t i = 0; i < n && linked < 16; i++)
		{
			const Extent *e = s_areas[i]->GetExtent();
			const Vector *c = s_areas[i]->GetCenter();
			if (tiny)
			{
				float dx = Q_max(Q_max(e->lo.x - mid.x, 0.0f), mid.x - e->hi.x), dy = Q_max(Q_max(e->lo.y - mid.y, 0.0f), mid.y - e->hi.y);
				if (dx > 40.0f || dy > 40.0f || c->z < lo.z - 72.0f || c->z > hi.z || int(i) == to)
					continue;
				// (and a body gets from there into it: nothing solid between)
				TraceResult tr;
				Vector from(Q_max(e->lo.x, Q_min(e->hi.x, mid.x)), Q_max(e->lo.y, Q_min(e->hi.y, mid.y)), c->z + HalfHumanHeight + 2.0f);
				Vector into(mid.x, mid.y, c->z + HalfHumanHeight + 2.0f);
				UTIL_TraceHull(from, into, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					continue;
				Vector at(mid.x, mid.y, c->z);
				Vector d = *s_areas[to]->GetCenter() - at;
				NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
				s_areas[i]->ConnectTo(s_areas[to], dir);
				s_out[i].push_back(to);
				Tele tl;
				tl.from = int(i);
				tl.to = to;
				tl.at = at;
				tl.dest = pDest->pev->origin;
				tl.hasDest = true;
				s_teles.push_back(tl);
				linked++;
				continue;
			}
			if (e->hi.x < lo.x || e->lo.x > hi.x || e->hi.y < lo.y || e->lo.y > hi.y || c->z < lo.z - 72.0f || c->z > hi.z)
				continue;
			if (int(i) == to)
				continue;
			// (room to walk into it from this area: a sliver along its edge is no way in)
			float ox = Q_min(e->hi.x, hi.x) - Q_max(e->lo.x, lo.x), oy = Q_min(e->hi.y, hi.y) - Q_max(e->lo.y, lo.y);
			if (ox < 24.0f || oy < 24.0f)
				continue;
			// (walked to: the trigger's middle when it's over this area, else the middle of the overlap)
			Vector at((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, c->z);
			if (at.x < e->lo.x || at.x > e->hi.x || at.y < e->lo.y || at.y > e->hi.y)
				at = Vector((Q_max(e->lo.x, lo.x) + Q_min(e->hi.x, hi.x)) * 0.5f, (Q_max(e->lo.y, lo.y) + Q_min(e->hi.y, hi.y)) * 0.5f, c->z);
			Vector d = *s_areas[to]->GetCenter() - at;
			NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
			s_areas[i]->ConnectTo(s_areas[to], dir);
			s_out[i].push_back(to);
			Tele tl;
			tl.from = int(i);
			tl.to = to;
			tl.at = at;
			tl.dest = pDest->pev->origin;
			tl.hasDest = true;
			s_teles.push_back(tl);
			linked++;
		}
	}

	DeadlyHurts(s_hurts);

	// doors in the way: a wall-type func_door / func_door_rotating (taller than a step, thin one way)
	// with learned floor on both sides. Linked both ways; a runner opens it with its button, or waits
	{
		const char *doorClasses[] = { "func_door", "func_door_rotating" };
		for (const char *cls : doorClasses)
		{
			CBaseEntity *pDoor = nullptr;
			while ((pDoor = UTIL_FindEntityByClassname(pDoor, cls)) != nullptr)
			{
				Vector lo = pDoor->pev->absmin, hi = pDoor->pev->absmax, size = hi - lo;
				if (size.z < 48.0f)
					continue;	// (a floor or a step)
				bool thinX = size.x <= 64.0f && size.x < size.y, thinY = size.y <= 64.0f && size.y < size.x;
				if (!thinX && !thinY)
					continue;
				Vector mid = (lo + hi) * 0.5f;
				float half = (thinX ? size.x : size.y) * 0.5f + 24.0f, w = thinX ? size.y : size.x;
				for (float along = 0.0f; along <= 0.61f; along += 0.3f)
				{
					float off = (along == 0.0f ? 0.0f : (along < 0.4f ? -0.3f : 0.3f)) * w;
					Vector a = mid, b = mid;
					if (thinX) { a.x -= half; b.x += half; a.y += off; b.y += off; }
					else { a.y -= half; b.y += half; a.x += off; b.x += off; }
					a.z = b.z = lo.z + 24.0f;
					CNavArea *A = TheNavAreaGrid.GetNavArea(&a), *B = TheNavAreaGrid.GetNavArea(&b);
					// (Death Race: a side the nav stops short of - learned with the door shut, jailbreak_b2's touch door at the top
					// has its far room's floor 100 on: the nearest area on along the way through, a body's walk from the door)
					if (LsDraceOn())
						for (int side = 0; side < 2; side++)
						{
							CNavArea *&S = side ? B : A;
							Vector &p = side ? b : a;
							if (S && Q_fabs(S->GetZ(&p) - (lo.z + 0.0f)) <= 24.0f)
								continue;
							float sg = side ? 1.0f : -1.0f;
							for (float on = 8.0f; on <= 160.0f; on += 8.0f)
							{
								Vector q = p;
								if (thinX) q.x += sg * on; else q.y += sg * on;
								CNavArea *C = TheNavAreaGrid.GetNavArea(&q);
								if (!C || Q_fabs(C->GetZ(&q) - lo.z) > 24.0f)
									continue;
								TraceResult wt;
								Vector from = thinX ? Vector(mid.x, p.y, 0.0f) : Vector(p.x, mid.y, 0.0f), to = q;
								from.z = to.z = lo.z + HalfHumanHeight + 2.0f;
								UTIL_TraceHull(from, to, ignore_monsters, human_hull, pDoor->edict(), &wt);
								if (wt.flFraction >= 1.0f && !wt.fStartSolid)
								{
									S = C;
									p = q;
								}
								break;
							}
						}
					if (!A || !B || A == B || Q_fabs(A->GetZ(&a) - B->GetZ(&b)) > 24.0f)
						continue;
					int ia = Index(A), ib = Index(B);
					if (ia < 0 || ib < 0)
						continue;
					NavDirType ab = thinX ? EAST : SOUTH, ba = thinX ? WEST : NORTH;
					if (!A->IsConnected(B, NUM_DIRECTIONS)) { A->ConnectTo(B, ab); s_out[ia].push_back(ib); }
					if (!B->IsConnected(A, NUM_DIRECTIONS)) { B->ConnectTo(A, ba); s_out[ib].push_back(ia); }
					DoorLink dl;
					dl.door = pDoor;
					dl.at = Vector(mid.x, mid.y, lo.z);
					dl.from = ia; dl.to = ib; s_doorLinks.push_back(dl);
					dl.from = ib; dl.to = ia; s_doorLinks.push_back(dl);
					break;
				}
			}
		}
		if (!s_doorLinks.empty())
			CONSOLE_ECHO("Loner-Strike deathrun: %d doors linked across\n", int(s_doorLinks.size() / 2));
	}

	RepairLinks(n, "deathrun");

	s_deadly.assign(n, 0);
	int noBody = 0;
	for (size_t i = 0; i < n; i++)
	{
		s_deadly[i] = DeadlyAt(s_hurts, *s_areas[i]->GetCenter()) ? 1 : 0;
		// (Death Race: on - jailbreak_b2's cell doors have a sliver of nav between a post and the cell wall, and the course
		// went through it: runners pressed into the post the round long)
		if (!s_deadly[i] && (DrOff(256) || LsDraceOn()) && AreaNoBody(s_areas[i]))
		{
			s_deadly[i] = 1;
			noBody++;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("Loner-Strike deathrun: no body fits in area #%d at %.0f %.0f %.0f\n", s_areas[i]->GetID(), s_areas[i]->GetCenter()->x, s_areas[i]->GetCenter()->y, s_areas[i]->GetCenter()->z);
		}
	}
	if (noBody)
		CONSOLE_ECHO("Loner-Strike deathrun: %d areas no body fits in, kept off\n", noBody);
	s_slimeFloor.assign(n, 0);
	if (LsDraceOn())
	{
		int slimed = 0;
		for (size_t i = 0; i < n; i++)
		{
			int w = LsDraceWater(*s_areas[i]->GetCenter() + Vector(0, 0, 4.0f));
			if (!s_deadly[i] && (w == CONTENTS_SLIME || w == CONTENTS_LAVA))
			{
				s_slimeFloor[i] = 1;
				slimed++;
			}
		}
		if (slimed)
			CONSOLE_ECHO("Loner-Strike Death Race: %d areas under slime or lava, the course over them only for want of another way\n", slimed);
	}
	s_duckOnly.assign(n, 0);
	if (LsDraceOn())
	{
		// (a crouch mark the nav put on an area a standing body fits all across the middle of - jailbreak_b2's floor beside its
		// staircase's stringer, its stairs' bottom steps: the runners crawled the tower's floor ducked, and stuck on every edge -
		// taken off: ducked where the room is low, standing where it isn't)
		int unducked = 0;
		LsDraceCratesSolid(false);	// (a crate beside it isn't a low ceiling: the good crates at jailbreak_b2's stair foot kept its floor ducked)
		for (size_t i = 0; i < n; i++)
		{
			CNavArea *A = s_areas[i];
			if (!(A->GetAttributes() & NAV_CROUCH) || s_deadly[i])
				continue;
			const Extent *e = A->GetExtent();
			float ix = Q_max(0.0f, (e->hi.x - e->lo.x) * 0.5f - 16.0f), iy = Q_max(0.0f, (e->hi.y - e->lo.y) * 0.5f - 16.0f);
			Vector c = *A->GetCenter();
			bool stands = true;
			for (int k = 0; k < 5 && stands; k++)
			{
				Vector p(c.x + (k == 1 ? ix : k == 2 ? -ix : 0.0f), c.y + (k == 3 ? iy : k == 4 ? -iy : 0.0f), 0.0f);
				p.z = A->GetZ(&p);
				// (the real floor there: the area's plane can run under a step - its stair's stringer - that a body stands on)
				{
					float gz;
					Vector gn;
					if (GroundBelow(Vector(p.x, p.y, p.z + 40.0f), 60.0f, &gz, &gn) && gn.z >= 0.7f)
						p.z = gz;
				}
				bool any = false;
				for (float up : { 36.5f, 40.0f, 46.0f })
				{
					TraceResult tr;
					Vector at(p.x, p.y, p.z + up);
					UTIL_TraceHull(at, at, ignore_monsters, human_hull, nullptr, &tr);
					any = any || (!tr.fStartSolid && !tr.fAllSolid);
				}
				stands = any;
			}
			if (stands)
			{
				A->SetAttributes(A->GetAttributes() & ~NAV_CROUCH);
				unducked++;
			}
		}
		LsDraceCratesSolid(true);
		if (unducked)
			CONSOLE_ECHO("Loner-Strike Death Race: %d crouch marks taken off areas with standing room across their middle\n", unducked);
		int duck = 0, cliffed = 0;
		for (size_t i = 0; i < n; i++)
			if (!s_deadly[i] && AreaNoStand(s_areas[i]))
			{
				s_duckOnly[i] = 1;
				duck++;
			}
		// (and an area whose real floor has a step up more than a step inside it - jailbreak_b2's area at its staircase's foot
		// runs from the floor up onto the stair's stringer, 30 over it: the course went through there and the runners, on the
		// floor half, stood under the stringer. A way only for want of another, as a ducked one)
		for (size_t i = 0; i < n; i++)
		{
			if (s_deadly[i] || s_duckOnly[i])
				continue;
			CNavArea *A = s_areas[i];
			const Extent *e = A->GetExtent();
			float w = e->hi.x - e->lo.x, h = e->hi.y - e->lo.y;
			if (w < 9.0f && h < 9.0f)
				continue;
			float sx = Q_max(8.0f, w / 12.0f), sy = Q_max(8.0f, h / 12.0f);
			int nx = int((w - 2.0f) / sx) + 1, ny = int((h - 2.0f) / sy) + 1;
			std::vector<float> fz(nx * ny, -1e9f);
			for (int y = 0; y < ny; y++)
				for (int x = 0; x < nx; x++)
				{
					Vector p(e->lo.x + 1.0f + x * sx, e->lo.y + 1.0f + y * sy, 0.0f);
					p.z = A->GetZ(&p);
					float gz;
					Vector gn;
					if (GroundBelow(Vector(p.x, p.y, p.z + 40.0f), 80.0f, &gz, &gn) && gn.z >= 0.7f)
						fz[y * nx + x] = gz;
				}
			bool cliff = false;
			for (int y = 0; y < ny && !cliff; y++)
				for (int x = 0; x < nx && !cliff; x++)
				{
					float z0 = fz[y * nx + x];
					if (z0 < -1e8f)
						continue;
					if (x + 1 < nx && fz[y * nx + x + 1] > -1e8f && Q_fabs(fz[y * nx + x + 1] - z0) > StepHeight + 2.0f)
						cliff = true;
					if (y + 1 < ny && fz[(y + 1) * nx + x] > -1e8f && Q_fabs(fz[(y + 1) * nx + x] - z0) > StepHeight + 2.0f)
						cliff = true;
				}
			if (cliff)
			{
				s_duckOnly[i] = 2;
				cliffed++;
			}
		}
		if (cliffed)
			CONSOLE_ECHO("Loner-Strike Death Race: %d areas with a step up more than a step inside them, a way only for want of another\n", cliffed);
		if (duck)
			CONSOLE_ECHO("Loner-Strike Death Race: %d areas only a ducked body fits in, a way only for want of another\n", duck);
	}

	// (a rising lava/slime: starwars' start corridor fills with slime 11 s after the button - its dip first, the floors
	// 48 up later; the dip is jumped, not walked down into, and nothing it covers is walked onto while it's up)
	s_floods.clear();
	s_floodDepth.assign(n, 0.0f);
	s_floodBy.assign(n, -1);
	if (!DrOff(8388608))
	{
		CBaseEntity *pW = nullptr;
		while ((pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr)
		{
			if ((pW->pev->skin != CONTENTS_LAVA && pW->pev->skin != CONTENTS_SLIME) || FStringNull(pW->pev->targetname))
				continue;
			CBaseToggle *pT = static_cast<CBaseToggle *>(pW);
			Vector mv = pT->m_vecPosition2 - pT->m_vecPosition1;
			Rising f;
			f.ent = pW;
			f.lo = pW->pev->absmin + Vector(Q_min(0.0f, mv.x), Q_min(0.0f, mv.y), Q_min(0.0f, mv.z));
			f.hi = pW->pev->absmax + Vector(Q_max(0.0f, mv.x), Q_max(0.0f, mv.y), Q_max(0.0f, mv.z));
			s_floods.push_back(f);
		}
		int nf = 0;
		for (size_t i = 0; i < n; i++)
		{
			const Extent *e = s_areas[i]->GetExtent();
			float floor = Q_min(e->lo.z, e->hi.z);
			for (size_t k = 0; k < s_floods.size(); k++)
			{
				const Rising &f = s_floods[k];
				if (e->hi.x <= f.lo.x || e->lo.x >= f.hi.x || e->hi.y <= f.lo.y || e->lo.y >= f.hi.y || floor < f.lo.z - 1.0f || floor >= f.hi.z)
					continue;
				if (f.hi.z - floor > s_floodDepth[i])
				{
					s_floodDepth[i] = f.hi.z - floor;
					s_floodBy[i] = int(k);
				}
			}
			if (s_floodBy[i] >= 0)
				nf++;
		}
		if (!s_floods.empty())
			CONSOLE_ECHO("Loner-Strike deathrun: %d rising lava/slime, %d areas it can cover\n", int(s_floods.size()), nf);
	}

	s_crateLinkOut.assign(n, std::vector<int>());
	if (LsDraceOn())
	{
		int bodyLanes = 0, bodyCut = DraceBodyLinks(n, &bodyLanes);
		if (bodyCut || bodyLanes)
			CONSOLE_ECHO("Loner-Strike Death Race: %d nav links no body gets through cut, %d walked off their straight line\n", bodyCut, bodyLanes);
		int wallHurdles = DraceWallHurdles(n);
		if (wallHurdles)
			CONSOLE_ECHO("Loner-Strike Death Race: %d thin walls linked across with a duck-jump\n", wallHurdles);
		int squeezes = DraceSqueezes();
		if (squeezes)
			CONSOLE_ECHO("Loner-Strike Death Race: %d gaps between death crates linked through\n", squeezes);
		int beams = DraceSlimeBeams();
		if (beams)
			CONSOLE_ECHO("Loner-Strike Death Race: %d walks over slime or lava linked across (the nav had no areas on them)\n", beams);
		int finishWalks = DraceFinishWalks();
		(void)finishWalks;
		int dives = DraceWaterDives();
		if (dives)
			CONSOLE_ECHO("Loner-Strike Death Race: %d ways down through deep water to a hole in its floor\n", dives);
		int swims = DraceSwimLanes();
		if (swims)
			CONSOLE_ECHO("Loner-Strike Death Race: %d swims along the gaps of a pool with death crates under its surface\n", swims);
		DraceCrateLinks(n);
		int rideWalls = DraceRideWalls();
		if (rideWalls)
			CONSOLE_ECHO("Loner-Strike Death Race: %d rides with death crates on their way (a wall each)\n", rideWalls);
		int laddered = DraceLadderLinks(n);
		if (laddered)
			CONSOLE_ECHO("Loner-Strike Death Race: %d ladders linked foot to top (the nav had no ladder for them)\n", laddered);
		int pushed = DracePushLinks(n);
		if (pushed)
			CONSOLE_ECHO("Loner-Strike Death Race: %d push links (launch pads, pushes onto another floor)\n", pushed);
		int wet, up, down;
		// (what breaks at a touch isn't a floor that holds: jailbreak_b2's way down into its finish channel is a hole in the
		// walkway with a touch-glass pane in it - the step-offs are judged as if it's gone)
		std::vector<CBaseEntity *> touchGlass;
		for (CBaseEntity *pB = nullptr; (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
		{
			if (pB->pev->solid != SOLID_BSP || pB->pev->takedamage == DAMAGE_NO || LsDraceCrateEnt(pB->pev) || (pB->pev->spawnflags & SF_BREAK_TRIGGER_ONLY))
				continue;
			Vector bsz = pB->pev->absmax - pB->pev->absmin;
			bool touch = (pB->pev->spawnflags & (SF_BREAK_TOUCH | SF_BREAK_PRESSURE)) != 0;
			// (and a flat one that breaks under damage, set in a floor - calle's hatch in its bridge deck, health 100: shot or knifed
			// open, then dropped through - judged gone, and remembered for the runners to break)
			bool hatch = !touch && bsz.z <= 24.0f && bsz.x >= 40.0f && bsz.y >= 40.0f && pB->pev->health > 0.0f;
			if (!touch && !hatch)
				continue;
			pB->pev->solid = SOLID_NOT;
			touchGlass.push_back(pB);
			if (hatch)
			{
				BreakFloor bf;
				bf.ent = pB;
				bf.lo = pB->pev->absmin;
				bf.hi = pB->pev->absmax;
				s_breakFloors.push_back(bf);
			}
		}
		int stepped = DraceStepLinks(n, &wet, &up, &down);
		int hops = DraceHurtHops(n);
		if (hops)
			CONSOLE_ECHO("Loner-Strike Death Race: %d jumps over a hurting floor linked (any angle)\n", hops);
		for (CBaseEntity *pB : touchGlass)
			pB->pev->solid = SOLID_BSP;
		if (stepped)
			CONSOLE_ECHO("Loner-Strike Death Race: steps linked - %d out of water, %d ledges, %d drops\n", wet, up, down);
		DraceGodLeaps(n);
	}

	CBaseEntity *pStart = UTIL_FindEntityByClassname(nullptr, "info_player_start");
	CBaseEntity *pTStart = UTIL_FindEntityByClassname(nullptr, "info_player_deathmatch");
	if (pStart)
		s_startIdx = Index(AreaAt(pStart->pev->origin, 450.0f));
	if (pTStart)
		s_tStartIdx = Index(AreaAt(pTStart->pev->origin, 450.0f));
	Flood(s_startIdx, false, s_prog, nullptr);
	Flood(s_tStartIdx, false, s_progT, nullptr);
	for (size_t i = 0; i < n; i++)
		if (s_prog[i] > s_course && !s_deadly[i])
		{
			s_course = s_prog[i];
			s_endIdx = int(i);
		}
	if (LsDraceOn())
		DraceFinish();
	if (s_endIdx < 0 || s_course < 400.0f)
	{
		CONSOLE_ECHO("Loner-Strike deathrun: no course on the nav (%d areas reached from the CT start)\n", s_startIdx >= 0 ? 1 : 0);
		return;
	}
	s_end = *s_areas[s_endIdx]->GetCenter();
	if (LsDraceOn() && s_finishPick >= 0)
		s_end = s_finish[s_finishPick].spot;
	// (where runners waiting at the end look: the nearest floor of the terrorist's side, else on along the course)
	s_endLook = s_end + Vector(0, 0, HalfHumanHeight);
	{
		float best = -1.0f;
		for (size_t i = 0; i < n; i++)
			if (s_progT[i] >= 0.0f)
			{
				float d = (*s_areas[i]->GetCenter() - s_end).Length();
				if (best < 0.0f || d < best)
				{
					best = d;
					s_endLook = *s_areas[i]->GetCenter() + Vector(0, 0, HalfHumanHeight);
				}
			}
	}
	Flood(s_endIdx, true, s_toEnd, &s_next, true);

	// the traps
	const char *classes[] = { "func_button", "func_rot_button" };
	for (const char *cls : classes)
	{
		CBaseEntity *pBtn = nullptr;
		while ((pBtn = UTIL_FindEntityByClassname(pBtn, cls)) != nullptr && s_traps.size() < 160)
		{
			if ((pBtn->pev->spawnflags & SF_BUTTON_TOUCH_ONLY) || FStringNull(pBtn->pev->target))
				continue;
			Trap t;
			Resolve(t, STRING(pBtn->pev->target), 0);
			if (!t.partCount)
				continue;
			t.button = pBtn;
			t.btn = pBtn->Center();
			Vector sum(0, 0, 0);
			for (int k = 0; k < t.partCount; k++)
				sum = sum + (t.parts[k].lo + t.parts[k].hi) * 0.5f;
			t.mid = sum / float(t.partCount);
			// where it's pressed from: the floor nearest it
			CNavArea *pressArea = TheNavAreaGrid.GetNearestNavArea(&t.btn, true);
			// (a button set in a wall has two sides: the floor on the terrorist's side of it, in sight of its face, over
			// the nearest floor - dojo's buttons sit in the T platform's rim, a lava strip's ledge just as near outside,
			// and he "couldn't get to" any of its 21)
			{
				CNavArea *bestT = nullptr;
				float bestD = 1e9f;
				for (size_t i = 0; i < s_areas.size(); i++)
				{
					if (s_progT[i] < 0.0f)
						continue;
					CNavArea *A = s_areas[i];
					Vector c;
					A->GetClosestPointOnArea(&t.btn, &c);
					float d = (c - t.btn).Make2D().Length();
					if (d > 120.0f || Q_fabs(c.z + HumanHeight * 0.75f - t.btn.z) > 90.0f || d >= bestD)
						continue;
					TraceResult tr;
					UTIL_TraceLine(c + Vector(0, 0, HumanHeight * 0.75f), t.btn, ignore_monsters, nullptr, &tr);
					// (the line may stop on the wall the button's set in, at its face: that's in sight)
					if (tr.flFraction < 1.0f && tr.pHit != pBtn->edict())
					{
						const Vector &lo = pBtn->pev->absmin, &hi = pBtn->pev->absmax, &e = tr.vecEndPos;
						Vector gap(Q_max(Q_max(lo.x - e.x, 0.0f), e.x - hi.x), Q_max(Q_max(lo.y - e.y, 0.0f), e.y - hi.y), Q_max(Q_max(lo.z - e.z, 0.0f), e.z - hi.z));
						if (gap.Length() > 10.0f)
							continue;
					}
					bestD = d;
					bestT = A;
				}
				if (bestT && !DrOff(16))
					pressArea = bestT;
			}
			// (Death Race: no terrorist's side - the nearest floor the runners get to, in sight of it, over a nearest area they
			// don't: jailbreak_b2's start button stands by the door, and its nearest area straddles the door's line - unreached,
			// the gate read "no button opens it" some builds, and nobody pressed it all round)
			if (LsDraceOn() && (!pressArea || Index(pressArea) < 0 || s_prog[Index(pressArea)] < 0.0f))
			{
				CNavArea *bestC = nullptr;
				float bestD = 1e9f;
				for (size_t i = 0; i < s_areas.size(); i++)
				{
					if (s_prog[i] < 0.0f || s_deadly[i])
						continue;
					CNavArea *A = s_areas[i];
					Vector c;
					A->GetClosestPointOnArea(&t.btn, &c);
					float d = (c - t.btn).Make2D().Length();
					if (d > 120.0f || Q_fabs(c.z + HumanHeight * 0.75f - t.btn.z) > 90.0f || d >= bestD)
						continue;
					TraceResult tr;
					UTIL_TraceLine(c + Vector(0, 0, HumanHeight * 0.75f), t.btn, ignore_monsters, nullptr, &tr);
					if (tr.flFraction < 1.0f && tr.pHit != pBtn->edict())
						continue;
					bestD = d;
					bestC = A;
				}
				if (bestC)
					pressArea = bestC;
			}
			if (pressArea)
			{
				pressArea->GetClosestPointOnArea(&t.btn, &t.spot);
				t.spotIdx = Index(pressArea);
				t.reachT = t.spotIdx >= 0 && s_progT[t.spotIdx] >= 0.0f && (t.spot - t.btn).Make2D().IsLengthLessThan(140.0f);
			}
			// how far along the course: the nearest course area to what it moves
			float best = -1.0f, bestD = 1e9f;
			for (size_t i = 0; i < n; i++)
			{
				if (s_prog[i] < 0.0f)
					continue;
				const Vector *c = s_areas[i]->GetCenter();
				bool in = InTrap(t, *c + Vector(0, 0, 10.0f), 32.0f);
				float d = in ? 0.0f : (*c - t.mid).Length();
				if (d < bestD || (d == bestD && s_prog[i] < best))
				{
					bestD = d;
					best = s_prog[i];
				}
			}
			t.progress = bestD < 600.0f ? best : -1.0f;
			s_traps.push_back(t);
		}
	}
	// each door's opener: a button whose wiring moves it, that runners can get to
	for (DoorLink &dl : s_doorLinks)
	{
		CBaseEntity *pDoor = dl.door;
		if (!pDoor)
			continue;
		Vector dm = (pDoor->pev->absmin + pDoor->pev->absmax) * 0.5f;
		float bestD = 1e9f, bestT = 1e9f;
		for (size_t ti = 0; ti < s_traps.size(); ti++)
		{
			const Trap &t = s_traps[ti];
			if (t.spotIdx < 0 || !InTrap(t, dm, 4.0f))
				continue;
			float d = (t.btn - dl.at).Length();
			if (s_prog[t.spotIdx] < 0.0f)
			{
				// (on the terrorist's side only: his to open - LsDrActivatorTick)
				if (t.reachT && d < bestT)
				{
					bestT = d;
					dl.trapT = int(ti);
				}
				continue;
			}
			if (d < bestD)
			{
				bestD = d;
				dl.trap = int(ti);
			}
		}
	}

	if (LsDraceOn())
	{
		s_openWalls = 0;
		DraceGates();
		CONSOLE_ECHO("Loner-Strike Death Race: %d crates, %d crate links across walls of death crates, %d gates\n", LsDraceCrateCount(), int(s_crateLinks.size() / 2), int(s_gates.size()));
	}

	s_ready = true;
	int reach = 0;
	for (const Trap &t : s_traps)
		reach += t.reachT ? 1 : 0;
	CONSOLE_ECHO("Loner-Strike deathrun: course end %.0f %.0f %.0f, %.0f units from the start; %d traps (%d the terrorist can walk to), %d teleport links, %d deadly areas\n",
		s_end.x, s_end.y, s_end.z, s_course, int(s_traps.size()), reach, int(s_teles.size()), int(std::count(s_deadly.begin(), s_deadly.end(), 1)));
}

static void DeathsLoad();

// Rebuilt when the map or its nav changes
static bool Ready()
{
	if (TheNavAreaList.empty())
		return false;
	const char *map = STRING(gpGlobals->mapname);
	// (Death Race: the rides' links are part of the course - read a few seconds into the map, after the first build)
	static unsigned int s_rideSig = 0;
	unsigned int rideSig = LsDraceOn() ? LsRideLinkSig() : 0;
	if (Q_strcmp(s_map, map) || s_navLoads != g_lsNavLoads || s_navFront != TheNavAreaList.front() || s_navSize != TheNavAreaList.size()
		|| rideSig != s_rideSig)
	{
		if (rideSig != s_rideSig && !Q_strcmp(s_map, map) && s_navLoads == g_lsNavLoads)
			CONSOLE_ECHO("Loner-Strike Death Race: the rides' links read - the course built again with them\n");
		s_rideSig = rideSig;
		bool newMap = Q_strcmp(s_map, map) != 0;
		Q_strlcpy(s_map, map);
		s_navLoads = g_lsNavLoads;
		s_navFront = TheNavAreaList.front();
		s_navSize = TheNavAreaList.size();
		Build();
		// (what was learned here last time, from the file)
		if (newMap)
			DeathsLoad();
	}
	return s_ready;
}

static float Progress(const Vector &pos)
{
	int i = Index(AreaAt(pos, 200.0f));
	return i >= 0 ? s_prog[i] : -1.0f;
}

static bool ButtonReady(const Trap &t)
{
	CBaseEntity *pBtn = t.button;
	if (!pBtn)
		return false;
	CBaseToggle *pToggle = static_cast<CBaseToggle *>(pBtn);
	return pToggle->m_toggle_state == TS_AT_BOTTOM && !pToggle->IsLockedByMaster();
}

// ---- each bot's run, and the activator's round ------------------------------------------------

struct Runner
{
	float roundStart = -1.0f;
	float startAt = 0.0f;			// leaves then
	bool done = false;				// got to the end: the plain brain from here
	bool endHold = false;			// ...or, where the end doesn't join the terrorist's side, waits there
	float edgeNoteAt = -9.0f;		// (trace: held back at an edge)
	float keyFwd = 0.0f, keySide = 0.0f;	// (ls_dr path: the keys the last command went out with)
	unsigned short keyBtn = 0;
	float keyAt = -9.0f;
	int waypoint = -1;				// the area it's walking to now (a stretch of the course at a time)
	float moveState = -1.0f;		// the MoveTo it sent (its state time)
	float airAt = -9.0f;			// a strafe jump ahead (cs_bot_ls_airmove.cpp)
	float holdUntil = 0.0f;			// standing still till then
	Vector holdLook;
	int waitTrap = -1;				// the trap it's waiting at (or waited at: then it goes)
	int passedTrap = -1;
	unsigned char passed[32] = {};	// every trap it's decided on this life (not just the last: with two ahead it waited at each in turn, for ever -
									// deathrun_death's runners stood at the end's pair of traps a quarter of the time)
	bool Passed(int t) const { return t >= 0 && t < 256 && (passed[t >> 3] & (1 << (t & 7))); }
	void Pass(int t) { passedTrap = t; if (t >= 0 && t < 256) passed[t >> 3] |= (unsigned char)(1 << (t & 7)); }
	float floorWaitSince = 0.0f;	// waiting for a floor that isn't there
	float teleWaitSince = 0.0f;		// standing in a teleport that doesn't send it anywhere
	int openDoor = -1;				// a shut door on its way (s_doorLinks): its button, or a wait
	int openPiece = 0;				// (the piece of it in the way: entity index)
	float shotAt = 0.0f;			// (a door button's last shot: a pistol fires once a press)
	float duckUntil = 0.0f;			// (ducked through a low passage till then)
	Vector doorThrough;				// (a door's gap it's going through, and till when)
	int doorLink = -1;
	float doorThroughUntil = 0.0f;
	bool doorDuck = false;
	float doorNoteAt = -9.0f;
	float pressSince = 0.0f;		// at that door's button since
	int gaveUpArea = -1;			// the floor it last gave up on (another way) and when: back at it soon
	float gaveUpAt = -99.0f;		// after means there is no other way
	Vector gaveUpPos;
	float noWayLogAt = -99.0f;
	float noWaySince = -1.0f; int noWayArea = -1;	// (waiting with no other way at that floor since then: capped)
	float noWayTryAt = -99.0f;
	float noWayJumpUntil = 0.0f;		// a no-other-way jump armed: kept armed till then
	float noArmNoteAt = -9.0f;		// (trace: why the gap ahead isn't armed, now and then)
	// a jump across a gap, armed by the path
	bool gapArmed = false;
	Vector takeoff, landing;
	Vector2D gapDir;
	float edge = 0.0f;				// the takeoff edge along gapDir
	float jumpedAt = -9.0f;
	float slowSince = -9.0f;		// (pushing on but hardly moving since then)
	float lowClimbAt = -9.0f;		// (last jump onto a low block in the way)
	Vector2D blockDir = Vector2D(0, 0);	// (Death Race: that jump's way, held through it - the path's next point up there, not along the face)
	float blockUntil = 0.0f;
	float climbJumpAt = -9.0f;		// (Death Race: a jump up onto a ledge the path climbs, pressed then)
	float armedAt = -9.0f;			// (the path armed it then: a jump not re-armed lately is let go)
	bool duckJump = false;
	bool tightLine = false;			// (an edge jump: squared onto its line to a few units, not 16)
	float backUntil = 0.0f;			// backing up for a run-up
	Vector2D backFrom;				// ...from where, when
	float backSetAt = -9.0f;
	float lipRunUntil = 0.0f;		// backing up got nowhere: on to the floor's real lip for the run instead
	float chainUntil = 0.0f;		// down on a small block at a pace that carries over the next hole: straight on and up again
	Vector chainLand;
	Vector2D chainDir;
	float holeGoUntil = 0.0f;		// waited at a hole too long: on along the path, its own jump at the edge
	float holeTryUntil = 0.0f;		// ...or the best jump there is at it, kept armed till then
	float holdStartAt = -1.0f, holdSeenAt = -9.0f;	// (a hold's start: a long one mills about)
	float millUntil = 0.0f, millNext = 0.0f;
	Vector millTo;
	float guardSince = -1.0f, guardSeenAt = -9.0f, guardOffUntil = 0.0f;	// (held at an edge: since when, and let go after too long)
	float deathLipSince = -1.0f, deathLipSeen = -99.0f;	// (Death Race: held now and then at one lip over death crates)
	Vector2D deathLipAt;
	float hopRefusedAt = -9.0f;	// (Death Race: the armed hop last refused by its landing)
	float offLineSince = -1.0f, offLineAt = -9.0f;	// (Death Race: stood off a jump's line with no floor to it - since when)
	float guardHeldAt = -9.0f;		// (bot_ls_drframes: the edge guard held it back this frame)
	float pathTickAt = -9.0f;		// (bot_ls_drframes: the path code last looked then)
	Vector2D guardAt;
	int guardRepaths = 0;
	float wdSince = -1.0f;			// (watchdog: since when no headway on the course, where, and how many new ways tried)
	Vector wdAt;
	int wdTries = 0;
	float goForItUntil = 0.0f;		// stood at a gap with no headway too long: goes for it from the real lip, run-up or not
	float stallSince = -1.0f, stallPatience = 0.0f;	// (since when no headway at this gap, and how long this runner stands that)
	Vector2D stallAt;
	Vector stallLand;
	float stallSeen = -9.0f;		// (last looked at: a wait elsewhere - a trap, a hold - starts the count over)
	bool tele = false;				// walking into a teleport rather than jumping
	float hopSpeed = 0.0f;			// a hop at this pace (small blocks), 0: a full running jump
	bool climb = false;				// a jump up onto a ledge: from right at its foot
	Vector paceFor;					// the learned gap whose pace was worked out, and that pace
	float paceCached = 0.0f;
	bool tuckCached = false;
	float gapHoldAt = -9.0f;		// (held short of a gap by a door across it: the stock jumps stand back then too)		// (the arc needs the feet tucked: a doorway's lintel over the jump)
	Vector lastGround;
	bool lastGroundSet = false;
	bool alive = false;
	float lastNavAt = 0.0f;
	float brakeUntil = 0.0f;		// down from a hop onto a small block: stopping on it
	float edgeHoldUntil = 0.0f;		// a gap's jump refused at its lip with no room behind for a run-up: waiting there, not walking on
	float hopTaken = 0.0f;			// the pace of the jump it's on (0: a full one)
	float capPace = 0.0f, capUntil = 0.0f;	// (Death Race) a hop slowed to land short of death crates past its landing, for that landing
	float hurdleRunAt = -9.0f, hurdleRunUntil = 0.0f;	// (Death Race) backing off for a run at a duck-jump, till
	float hurBackUntil = 0.0f, hurInUntil = 0.0f;	// (Death Race, b160) backing off for a run-up at a duck-jump, then the run in, till
	float hurHeldSince = -9.0f, hurHeldSeen = -9.0f, hurNoYieldUntil = 0.0f;	// (Death Race, b160) held behind one at a duck-jump since then
	Vector capLand;
	bool wasAir = false;
	float landedAt = -9.0f;			// (down on the ground again after being in the air)
	const char *goalBy = "";		// (ls_dr path: what last set its steering, and when)
	float goalByAt = 0.0f;
	// Death Race (bot_ls_deathrace)
	float react = 0.3f;				// off this long after a gate opens
	float holdDist = 200.0f;		// waits this far back from a shut gate
	int gateWait = -1;				// the gate it's waiting at
	float gateSince = 0.0f;
	float goAt = 0.0f;				// the gate opened: off then
	int crateGoal = -1;				// a good crate it's going for
	float crateUntil = 0.0f, crateNextAt = 0.0f;
	EntityHandle<CBaseEntity> pressBtn;	// a button it's pressing (LsDrPostUpdate)
	float pressUntil = 0.0f;
	Vector stepTo;					// stepping there while it holds
	float stepUntil = 0.0f;
	float leapLookAt = -9.0f, leapNoteAt = -9.0f;	// (Death Race) a godmode crate leap's flight last traced
	float leapCtlUntil = -9.0f;		// (Death Race) the godmode leap has its keys: no edge guard, no stray-jump filter
	Vector2D leapDir = Vector2D(0, 0);	// (Death Race) ...and its push, the world's way, eyes on the crate (back-pedalled for a run, then straight in)
	bool leapHold = false;			// (Death Race) ...a zero push is a hold: no jump (breaking the floor under it)
	bool wallHop = false;			// (Death Race) the armed hurdle is a thin wall's: jumped from its lip at any pace (CrateLink.wall)
	float kIn[2] = { 0, 0 }, kDK[2] = { 0, 0 }, kEG[2] = { 0, 0 };	// (tests, trace 3: the keys into LsDrDrive, after its keys, after the edge guard)
	float leapDirUntil = -9.0f;
	float surfUntil = -9.0f, surfNoteAt = -9.0f;	// (Death Race) a surf climb's keys held till (ls_dr surftest; the finish up a steep ramp)
	float finLeapAt = -9.0f, finRunAt = -9.0f, finLeapOff = 0.0f;	// (Death Race) the running jump at a finish button pressed in the air: when it left the ground, when its run began, this try's takeoff error
	float surfErr = 0.0f, surfTryAt = -99.0f;	// (Death Race) this try's aim error up the ramp (degrees), and when it started
	Vector2D surfDir = Vector2D(0, 0);	// ...the way it pushes, in the world
	int surfTest = 0;				// (Death Race, ls_dr surftest) 1: a command a server frame, as a person's game at 100 fps sends; 2: and the
	float surfSway = 0.0f;			// view held on the slope's level line, the push a strafe key; surfSway: the mouse swayed that many degrees
	float surfAt = -9.0f;			// either way and back (a person's pattern on a ramp), from surfAt
	bool surfLoop = false;			// (Death Race) the climb steered each frame: the push turned against the drift along the level line (surfRef: a point on
	Vector2D surfRef = Vector2D(0, 0);	// the ramp's middle line), as a person's fine corrections; surfGain how hard by skill
	float surfGain = 1.0f, surfPhase = 0.0f;
	bool leapWalkOk = false;
	const CNavArea *shiftA = nullptr, *shiftB = nullptr;	// (Death Race) a gap's line moved aside (shiftO) for this link, worked out at shiftAt
	float shiftO = 0.0f, shiftAt = -9.0f;
	const CNavArea *stairA = nullptr, *stairB = nullptr;	// (Death Race) a stair walk's line for this link (stairO aside), worked out at stairAt
	float stairO = 0.0f, stairAt = -9.0f;
	bool stairOk = false;
	float doorRoom = 64.0f, doorRoomUntil = 0.0f;	// (Death Race) through a door onto death crates: the room each side, as a lane's
	int wallLink = -1;				// (Death Race) the crate wall it's held at (s_crateLinks), since wallSince, last seen at wallSeenAt
	float heNoRoomAt = -99.0f;
	float crateWayAt = -99.0f;
	float ladderOffAt = -99.0f;		// (Death Race) last on a ladder		// (Death Race) a hop refused for a death crate on its way down, then: stopped short of that lip, no going for it		// (Death Race) an HE in hand at a wall, no floor behind to back off to its throw
	int rideW = -1, rideSpot = -1;	// (Death Race) the ride's wall it was let onto, and which of its clear spots (RideWall)
	float wallSince = 0.0f, wallSeenAt = -99.0f;
	int godLeap = -1;				// (Death Race) on a leap through a godmode crate (s_godLeaps), since godLeapAt
	float godLeapAt = -9.0f;
	int leapClaim = -1;				// (Death Race) the godmode leap this runner has the plank for (one at a time), since leapClaimAt
	float leapClaimAt = -9.0f;
	float leapClaimSince = -9.0f, leapClaimBanUntil = 0.0f;	// (Death Race) held the plank since; not to claim it again till (wedged short of it)
	float clearSince = 0.0f;		// waiting for death crates in the way to be cleared, since
	float clearLastAt = -9.0f;		// (and last seen waiting so)
	float holeDuckUntil = 0.0f;		// (Death Race) crouched for a hole under crates still standing, till
	float sacrificeUntil = 0.0f;	// (Death Race) walking into a death crate of a wall nobody can open, to open it, till
	int sacLink = -1, sacSeed = -1;	// (Death Race) the wall it was picked for, that round
	float sacNoteAt = -9.0f;	// (trace) the last sacrifice note
	float poolDiveAt = -9.0f;	// (Death Race) swimming for a hole in a pool's floor, last
	float laneHeldSince = 0.0f, laneHeldAt = -9.0f;	// (Death Race) held at a lane for another, since; last held
	float needGravUntil = 0.0f;	// (Death Race) at a wall a gravity crate jumps: one wanted, till
	float needSpeedUntil = 0.0f;	// (Death Race) at a slime jump too far without a speed crate: one wanted, till
	bool sacrificeIn = false;
	float runUpUntil = 0.0f, runUpBackUntil = 0.0f, slimeArmedUntil = 0.0f, slimeNoteAt = -9.0f;	// (Death Race) backing off from slime's lip for a speed crate's full run		// (Death Race) the sacrifice on its last steps, straight in (no margin from the crates then)
	bool slimeJump = false;			// (Death Race) the armed jump is over slime or lava, its edge the hull's own lip (LsDrDriveKeys)
	float slimeEarly = 0.0f, slimeEarlyAt = -9.0f;	// (Death Race) this attempt's misjudged takeoff, units before the lip (weak runners)
	float slimeWaitSince = -1.0f;	// (Death Race) waiting at a slime jump it doesn't trust at its own pace, since
	float slimeGoAt = -9.0f;		// (Death Race) last armed for a slime jump (it keeps to the decision a while)
	int sqMissLink = -1;			// (Death Race) the lane this pass's misjudge roll was for
	float sqMissAt = -1.0f;			// (Death Race) misjudged: how far along that lane (0-1) it cuts toward a crate (-1 not this pass)
	float sqMissUntil = 0.0f;		// (Death Race) cutting toward it now, till (LsDraceDrive gives no berth)
	int slipRound = -1;				// (Death Race) the round its slip was rolled for
	float slipAt = -1.0f;			// (Death Race) this round's one misjudge near death crates: where along the course (0-1), -1 none
	int slipCrate = -1;				// (Death Race) the crate it drifts toward, once the slip has started (LsDraceDrive)
	bool slipDone = false;			// (Death Race) spent for this round
	bool useDown = false;			// use pressed last think (let go this one)
	int sqLink = -1, sqAt = 0;		// a way through death crates it's on, and the point it's making for
	bool hurdle = false;			// the armed jump is over death crates (LsDraceDrive keeps out of it)
	Vector swimAim;					// (Death Race) swimming a lane: making for there, at hopSpeed (LsDrDriveKeys), set then
	float swimAimAt = -9.0f;
	Vector holeSteer;				// (Death Race) round a hole in the nav's floor to the next area: by there (cached)
	float holeAt = -9.0f;			// ...worked out then
	int holeFor = -1;				// ...for that path index's area
	bool holeFound = false;
	Vector holeT;					// ...the next area's floor it goes on to from there
	bool holeLeg2 = false;			// ...on the second leg, to holeT
	Vector lineSpot;				// (Death Race) on a small takeoff block: the spot in line behind its takeoff it walks to (LsDrDriveKeys), set then
	float lineSpotAt = -9.0f;
	const char *holeWhy = "";		// ...what the last look found (ls_dr path)
	float cmdYaw = 0.0f, cmdFwd = 0.0f, cmdSide = 0.0f, cmdAt = -9.0f;	// (ls_dr path: the command as the engine got it, after every drive)
	unsigned short cmdBtn = 0;
	int cmdMsec = 0;
	float stF[8] = {}, stS[8] = {};	// (ls_dr path: the keys after each drive - surf, ride, ZE boost, ZE beam, air, Death Race crates, swim)
	int badCrate[4] = { -1, -1, -1, -1 };	// crates it went for and didn't get to lately
	float badUntil[4] = {};
	int badNext = 0;
};

struct Activator
{
	float roundStart = -1.0f;
	float react = 0.7f, leadLo = 0.2f, leadHi = 0.5f;
	int greed = 30, patience = 50;
	int target = -1;				// the trap it's working
	float pickAt = 0.0f;
	float seenAt = 0.0f;			// noticed runners coming into it then (0 not yet)
	bool saving = false;
	float nextPressAt = 0.0f;
	float pressAt = -1.0f;			// pressing: look at it, use
	float moveState = -1.0f;
	Vector moveTo;
	bool fighting = false;			// gave up the traps for the round
	float decideFightAt = 0.0f;
	int gateDoor = -1;				// a shut door only it can open, runners stood at it (s_doorLinks), since then
	float gateSince = 0.0f, gateAfter = 0.0f;
	bool gate = false;				// working that door's button: pressed when there, not timed as a trap
};

static Runner s_run[MAX_CLIENTS + 1];
static Activator s_act;

static void ResetBots()
{
	for (int i = 0; i <= MAX_CLIENTS; i++)
	{
		s_run[i].waypoint = s_run[i].waitTrap = s_run[i].passedTrap = -1;
		Q_memset(s_run[i].passed, 0, sizeof(s_run[i].passed));
		s_run[i].gapArmed = false;
		// (and every other index into this nav's tables: door links, an area given up on, a teleport walked into)
		s_run[i].openDoor = s_run[i].doorLink = s_run[i].gaveUpArea = -1;
		s_run[i].tele = false;
		s_run[i].lipRunUntil = s_run[i].backUntil = 0.0f;
		s_run[i].done = s_run[i].endHold = false;
		// (Death Race: every index into this build's tables - lanes, gates, crates, presses - goes with them)
		Runner &r = s_run[i];
		r.sqLink = -1;
		r.sqAt = 0;
		r.armedAt = -9.0f;
		r.hurdle = false; r.wallHop = false;
		r.hurBackUntil = r.hurInUntil = r.hurNoYieldUntil = 0.0f;
		r.gateWait = -1;
		r.goAt = 0.0f;
		r.crateGoal = -1;
		r.pressBtn = nullptr;
		r.pressUntil = 0.0f;
		r.stepUntil = 0.0f;
		for (int b = 0; b < 4; b++)
			r.badCrate[b] = -1;
	}
	s_act.target = -1;
}

static float RoundStart()
{
	return CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
}

// Deaths are kept beside the map's knowledge, maps/<map>.lsdr: a text file, a version line then
// "x y z count trap" a line (the next visit's runners know where people fell or were caught)
static const int LSDR_VERSION = 1;

static void DeathsSave()
{
	char gd[64]{}, path[MAX_OSPATH], tmp[MAX_OSPATH];
	GET_GAME_DIR(gd);
	Q_snprintf(path, sizeof(path), "%s/maps/%s.lsdr", gd, s_map);
	Q_snprintf(tmp, sizeof(tmp), "%s.part", path);
	FILE *f = fopen(tmp, "wt");
	if (!f)
		return;
	fprintf(f, "LSDR %d\n", LSDR_VERSION);
	for (const Death &d : s_deaths)
		fprintf(f, "%.0f %.0f %.0f %d %d\n", d.at.x, d.at.y, d.at.z, d.count, d.trap ? 1 : 0);
	bool ok = !ferror(f);
	fclose(f);
	if (!ok)
	{
		remove(tmp);
		return;
	}
	remove(path);
	if (rename(tmp, path) != 0)
		remove(tmp);
}

static void DeathsLoad()
{
	s_deaths.clear();
	char rel[128];
	Q_snprintf(rel, sizeof(rel), "maps/%s.lsdr", s_map);
	int len = 0;
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	if (!data)
		return;
	std::vector<char> text((char *)data, (char *)data + len);
	FREE_FILE(data);
	text.push_back('\0');
	char *line = text.data();
	int version = 0;
	bool first = true;
	while (line && *line)
	{
		char *next = strchr(line, '\n');
		if (next)
			*next++ = '\0';
		if (first)
		{
			first = false;
			if (sscanf(line, "LSDR %d", &version) != 1 || version != LSDR_VERSION)
				return;	// (another version: start over)
		}
		else
		{
			float x, y, z;
			int count, trap;
			if (sscanf(line, "%f %f %f %d %d", &x, &y, &z, &count, &trap) == 5 && s_deaths.size() < 64
				&& Q_fabs(x) < 16384.0f && Q_fabs(y) < 16384.0f && Q_fabs(z) < 16384.0f)
			{
				Death d;
				d.at = Vector(x, y, z);
				d.count = Q_max(1, Q_min(count, 20));
				d.trap = trap != 0;
				d.when = 0.0f;
				s_deaths.push_back(d);
			}
		}
		line = next;
	}
}

// a death this map: where it was standing last; a trap's if a button went down just before
static void NoteDeath(const Vector &at, bool trap)
{
	for (Death &d : s_deaths)
		if ((d.at - at).IsLengthLessThan(120.0f) && d.trap == trap)
		{
			d.count = Q_min(d.count + 1, 20);
			d.when = gpGlobals->time;
			DeathsSave();
			return;
		}
	if (s_deaths.size() >= 64)
		s_deaths.erase(s_deaths.begin());
	Death d;
	d.at = at;
	d.count = 1;
	d.trap = trap;
	d.when = gpGlobals->time;
	s_deaths.push_back(d);
	for (Trap &t : s_traps)
		if (trap && InTrap(t, at, 48.0f))
			t.kills++;
	DeathsSave();
}

static int DeathsNear(const Vector &at, float r, bool *trap)
{
	int n = 0;
	*trap = false;
	for (const Death &d : s_deaths)
		if ((d.at - at).IsLengthLessThan(r))
		{
			n += d.count;
			*trap = *trap || d.trap;
		}
	return n;
}

static CBasePlayer *TheActivator()
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && p->IsAlive() && p->m_iTeam == TERRORIST)
			return p;
	}
	return nullptr;
}

} // namespace LsDr

// Each frame: who died where, and which buttons went down (to tell a trap's death from a fall)
// Zombie Escape (cs_bot_ls_ze.cpp): the same repairs on a ze_ map's nav, once a nav - its way out of the
// spawn is often up crates, a spiral stair or across a gap the generation left unlinked
static bool s_zeIndexed = false;
static int s_zeIndexedFor = -1;		// (the nav load it was indexed for: a new map's nav isn't these tables)
// A new map: nothing read is kept (ServerActivate, before its nav loads)
void LsDrMapStart()
{
	using namespace LsDr;
	LsDrLearnForget();
	s_navLoads = -1;
	s_ready = false;
	s_map[0] = 0;
	s_areas.clear();
	s_idx.clear();
	s_zeIndexed = false;
	s_zeIndexedFor = -1;
	// (the last map's buttons and doors, by handle: a new map's edicts can match one - same slot, same serial; trap indexes
	// the bots hold are checked against the list's size)
	s_traps.clear();
	s_doorLinks.clear();
	Z9LsDrMapStart();	// (Zombie Escape's own tables too)
}

void LsZeNavRepair()
{
	s_zeIndexed = false;
	if (LsZe9Mode())
	{
		Z9LsZeNavRepair();
		return;
	}
	using namespace LsDr;
	if (LsDrOn())
		return;
	s_ready = false;
	s_map[0] = 0;	// (deathrun builds its own when it comes on)
	s_navLoads = g_lsNavLoads;	// (Index answers for this nav)
	s_areas.clear();
	s_idx.clear();
	s_out.clear();
	s_teles.clear();
	s_doorLinks.clear();
	size_t n = IndexNav();
	if (!n)
		return;
	DeadlyHurts(s_hurts);
	RepairLinks(n, "zombie escape");
	s_slimeFloor.assign(n, 0);
	s_deadly.assign(n, 0);
	for (size_t i = 0; i < n; i++)
		s_deadly[i] = DeadlyAt(s_hurts, *s_areas[i]->GetCenter()) ? 1 : 0;
	// (no course here: the course tables sized to this nav, empty - the gap jumps read them, LsDrJumpGap)
	s_prog.assign(n, -1.0f);
	s_progT.assign(n, -1.0f);
	s_toEnd.assign(n, -1.0f);
	s_next.assign(n, -1);
	// (the runner's gap jumps use these tables - LsDrJumps)
	s_zeIndexed = true;
	s_zeIndexedFor = g_lsNavLoads;
}

static bool LsDrJumps()
{
	return (LsDrOn() && (LsDr::s_ready && LsDr::s_navLoads == g_lsNavLoads)) || (LsZeOn() && s_zeIndexed && s_zeIndexedFor == g_lsNavLoads && !LsDrOn());
}

// Every frame on a deathrun nav: the edge search's pieces, under the frame's budget - the oldest link a runner waits at first,
// then the others in turn, then the next gap link of the nav not looked at yet (its own jump checked: made, none wanted)
static void LsDrLinkStep()
{
	using namespace LsDr;
	LinkCacheFresh();
	s_learnHurts = s_hurts;
	if (!s_linkAheadBuilt)
	{
		s_linkAheadBuilt = true;
		for (size_t i = 0; i < s_areas.size() && i < s_out.size(); i++)
			for (int o : s_out[i])
			{
				if (o < 0 || size_t(o) >= s_areas.size() || !LsDrSeparated(s_areas[i], s_areas[o]))
					continue;
				bool tele = false;
				for (const Tele &tl : s_teles)
					tele = tele || (tl.from == int(i) && tl.to == o);
				if (!tele)
					s_linkAhead.push_back(std::make_pair((const CNavArea *)s_areas[i], (const CNavArea *)s_areas[o]));
			}
	}
	bool waiting = false;
	for (const LinkJob &j : s_linkJobs)
		waiting = waiting || j.wanted;
	double t0 = DrNowMs();
	double budget = waiting ? cv_bot_ls_dr_linkms_wait.value : cv_bot_ls_dr_linkms.value;
	if (budget <= 0.0)
		return;
	std::vector<LinkJob *> touched;
	while (DrNowMs() - t0 < budget)
	{
		LinkJob *job = nullptr;
		for (LinkJob &j : s_linkJobs)
			if (j.stage < 2 && j.wanted && (!job || j.wantedAt < job->wantedAt))
				job = &j;
		if (!job)
			for (LinkJob &j : s_linkJobs)
				if (j.stage < 2)
				{
					job = &j;
					break;
				}
		if (!job)
		{
			// (the next gap link ahead: its own jump made - nothing wanted; else its edge search queued)
			if (s_linkAheadNext >= s_linkAhead.size() || s_linkJumps.size() + s_edgeDone.size() >= 512)
				break;
			const CNavArea *A = s_linkAhead[s_linkAheadNext].first, *B = s_linkAhead[s_linkAheadNext].second;
			s_linkAheadNext++;
			if (FindLink(s_linkJumps, A->GetID(), B->GetID()) || FindLink(s_edgeDone, A->GetID(), B->GetID()) || FindJob(A->GetID(), B->GetID()))
				continue;
			Vector cb = *B->GetCenter(), ta;
			A->GetClosestPointOnArea(&cb, &ta);
			Vector2D d = (cb - ta).Make2D();
			if (d.IsLengthLessThan(1.0f))
				continue;
			d.NormalizeInPlace();
			if (!LinkOwnJump(A, B, ta, d))
				NewJob(A, B);
			continue;
		}
		double p0 = DrNowMs();
		s_learnHurts = s_hurts;
		LinkJobPiece(*job);
		job->ms += DrNowMs() - p0;
		if (std::find(touched.begin(), touched.end(), job) == touched.end())
		{
			touched.push_back(job);
			job->frames++;
		}
	}
	s_linkJobs.erase(std::remove_if(s_linkJobs.begin(), s_linkJobs.end(), [](const LinkJob &j) { return j.stage >= 2; }), s_linkJobs.end());
}

void LsDrStep()
{
	LS_PROF("LsDrStep");
	using namespace LsDr;
	LsDrLearnTestStep();
	LsDraceStep();	// (Death Race: crates got, death crate passes, the round's summary - cs_bot_ls_deathrace.cpp)
	if (!LsDrOn() || !Ready())
		return;
	// (the gap links' edge search, a piece at a time under the frame's budget)
	LsDrLinkStep();
	if (LsDraceOn() && !s_crateLinks.empty())
	{
		int open = DraceOpenWalls();
		if (open != s_openWalls)
		{
			s_openWalls = open;
			Flood(s_endIdx, true, s_toEnd, &s_next, true);
		}
	}
	if (cv_bot_ls_drwatch.string[0] && cv_bot_ls_trace.value > 0.0f)
	{
		// (bot_ls_drwatch: the doors round a spot, a line whenever one moves or changes state)
		static float lastBox[2048][7];
		Vector c;
		float rad = 0.0f;
		if (sscanf(cv_bot_ls_drwatch.string, "%f %f %f %f", &c.x, &c.y, &c.z, &rad) == 4)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityInSphere(pEnt, c, rad)) != nullptr)
			{
				int ei = pEnt->entindex();
				if (ei <= 0 || ei >= 2048)
					continue;
				bool door = FClassnameIs(pEnt->pev, "func_door") || FClassnameIs(pEnt->pev, "func_door_rotating");
				if (!door && !FClassnameIs(pEnt->pev, "func_wall_toggle") && !FClassnameIs(pEnt->pev, "func_breakable") && !FClassnameIs(pEnt->pev, "func_water"))
					continue;
				float st = door ? float(static_cast<CBaseToggle *>(pEnt)->m_toggle_state) : float(pEnt->pev->solid);
				float now7[7] = { pEnt->pev->absmin.x, pEnt->pev->absmin.y, pEnt->pev->absmin.z, pEnt->pev->absmax.x, pEnt->pev->absmax.y, pEnt->pev->absmax.z, st };
				bool same = true;
				for (int k = 0; k < 7; k++)
					if (Q_fabs(now7[k] - lastBox[ei][k]) > 0.9f)
						same = false;
				if (same)
					continue;
				for (int k = 0; k < 7; k++)
					lastBox[ei][k] = now7[k];
				char line[200];
				Q_snprintf(line, sizeof(line), "#ent,%.2f,%d,%s,%s,state %.0f solid %d,%.0f %.0f %.0f,%.0f %.0f %.0f", gpGlobals->time, ei, STRING(pEnt->pev->classname),
					STRING(pEnt->pev->targetname), st, pEnt->pev->solid, now7[0], now7[1], now7[2], now7[3], now7[4], now7[5]);
				LsTraceLine(line);
			}
		}
	}
	for (size_t i = 0; i < s_traps.size() && i < 160; i++)
	{
		bool down = !ButtonReady(s_traps[i]);
		if (down && !s_btnDown[i] && cv_bot_ls_drwatch.string[0] && cv_bot_ls_trace.value > 0.0f)
		{
			char line[160];
			Q_snprintf(line, sizeof(line), "#ent,%.2f,press,trap %d,%.0f %.0f %.0f", gpGlobals->time, int(i), s_traps[i].btn.x, s_traps[i].btn.y, s_traps[i].btn.z);
			LsTraceLine(line);
		}
		if (down && !s_btnDown[i])
		{
			s_lastPressAt = gpGlobals->time;
			s_lastPressTrap = int(i);
			if (cv_bot_ls_trace.value > 0.0f)
			{
				// (for measuring the terrorist: a trap gone off, who's in it then and near it, whether he pressed it)
				int in = 0, near = 0;
				bool byT = false;
				for (int c = 1; c <= gpGlobals->maxClients; c++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(c);
					if (!p || !p->IsAlive())
						continue;
					if (p->m_iTeam == CT)
					{
						if (InTrap(s_traps[i], p->pev->origin, 8.0f))
							in++;
						else if ((p->pev->origin - s_traps[i].mid).IsLengthLessThan(500.0f))
							near++;
					}
					else if (p->m_iTeam == TERRORIST && (p->pev->origin - s_traps[i].btn).IsLengthLessThan(120.0f))
						byT = true;
				}
				char line[160];
				Q_snprintf(line, sizeof(line), "#trap,%.2f,%d,pressed,in %d,near %d,byT %d", gpGlobals->time, int(i), in, near, byT ? 1 : 0);
				LsTraceLine(line);
			}
		}
		s_btnDown[i] = down;
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		Runner &r = s_run[i];
		bool alive = p && p->IsAlive() && p->m_iTeam == CT;
		if (alive && (p->pev->flags & FL_ONGROUND) && gpGlobals->time - r.lastNavAt > 0.2f)
		{
			r.lastNavAt = gpGlobals->time;
			r.lastGround = p->pev->origin;
			r.lastGroundSet = true;
		}
		if (r.alive && !alive && p && p->m_iTeam == CT && r.lastGroundSet)
		{
			// (killed by a player: a fight, nothing to learn about the course)
			edict_t *infl = p->pev->dmg_inflictor;
			bool byPlayer = infl && !FNullEnt(infl) && (infl->v.flags & FL_CLIENT) && infl != p->edict();
			// (Death Race: nor a death crate's - walked into on purpose to open a wall, or brushed: the crates are their own
			// cost, LsDraceAreaCost. Noted, toronto's sacrifices at its maze made the corridor beside it a "place people keep
			// dying", and the runners went through the walls of death crates instead)
			bool byCrate = false;
			if (LsDraceOn())
			{
				byCrate = gpGlobals->time < r.sacrificeUntil;
				for (int c = 0; c < LsDraceCrateCount() && !byCrate; c++)
				{
					if (LsDraceCrateKind(c) != LSC_DEATH)
						continue;
					Vector lo, hi;
					LsDraceCrateBox(c, &lo, &hi);
					const Vector &q = r.lastGround;
					float dx = Q_max(0.0f, Q_max(lo.x - q.x, q.x - hi.x)), dy = Q_max(0.0f, Q_max(lo.y - q.y, q.y - hi.y));
					byCrate = dx < 40.0f && dy < 40.0f && q.z + HalfHumanHeight + 8.0f > lo.z && q.z - HalfHumanHeight - 8.0f < hi.z;
				}
			}
			if (!byPlayer && !byCrate)
				NoteDeath(r.lastGround, gpGlobals->time - s_lastPressAt < 5.0f);
			if (p->IsBot() && cv_bot_ls_trace.value > 0.0f)
			{
				// (where it really died - the half-second rows miss a fall - and from where)
				char note[160];
				bool inTrap = s_lastPressTrap >= 0 && size_t(s_lastPressTrap) < s_traps.size() && gpGlobals->time - s_lastPressAt < 6.0f
					&& (UnderTrap(s_traps[s_lastPressTrap], r.lastGround, 32.0f) || UnderTrap(s_traps[s_lastPressTrap], p->pev->origin, 32.0f));
				Q_snprintf(note, sizeof(note), "deathrun: died at %.0f %.0f %.0f from %.0f %.0f %.0f, jumped %.1f s ago, press %.1f s ago%s%s", p->pev->origin.x, p->pev->origin.y,
					p->pev->origin.z, r.lastGround.x, r.lastGround.y, r.lastGround.z, gpGlobals->time - r.jumpedAt, gpGlobals->time - s_lastPressAt, byPlayer ? ", by a player" : "",
					inTrap ? ", in the trap" : "");
				static_cast<CCSBot *>(p)->LsTraceNote(note);
			}
		}
		r.alive = alive;
		if (!alive)
			r.lastGroundSet = false;
	}
}

// A walk through this area: deadly ones never; where people died this map, costlier
bool LsDrCosts()
{
	return LsDrOn() && (LsDr::s_ready && LsDr::s_navLoads == g_lsNavLoads);
}

bool LsDrTeleport(const CNavArea *area, const CNavArea *fromArea)
{
	using namespace LsDr;
	int ia = Index(fromArea), ib = Index(area);
	if (ia < 0 || ib < 0)
		return false;
	for (const Tele &tl : s_teles)
		if (tl.from == ia && tl.to == ib)
			return true;
	return false;
}

// A jump across a gap costs a little more than the walk: people take the floor when there is one
// (Death Race) a gap link past a running jump's reach (with the drop's extra hang time) that has no floor or a hurting one
// anywhere under its line - one jump can't make it; cached per link for the nav
static bool DraceGapTooFar(const CNavArea *fromArea, const CNavArea *area)
{
	using namespace LsDr;
	static std::map<std::pair<const CNavArea *, const CNavArea *>, bool> s_cache;
	static int s_cacheFor = -1;
	static std::vector<Box> s_allHurts;
	if (s_cacheFor != g_lsNavLoads)
	{
		s_cacheFor = g_lsNavLoads;
		s_cache.clear();
		s_allHurts.clear();
		// (every always-on hurt, the weak ones too: toronto's acid has no dmg set and still killed)
		for (CBaseEntity *pH = nullptr; (pH = UTIL_FindEntityByClassname(pH, "trigger_hurt")) != nullptr;)
			if (FStringNull(pH->pev->targetname) && !(pH->pev->spawnflags & 2))
			{
				Box hb;
				hb.lo = pH->pev->origin + pH->pev->mins;
				hb.hi = pH->pev->origin + pH->pev->maxs;
				s_allHurts.push_back(hb);
			}
	}
	auto key = std::make_pair(fromArea, area);
	auto it = s_cache.find(key);
	if (it != s_cache.end())
		return it->second;
	bool tooFar = false;
	Vector bc = *area->GetCenter(), pa, pb;
	fromArea->GetClosestPointOnArea(&bc, &pa);
	area->GetClosestPointOnArea(&pa, &pb);
	float drop = Q_max(0.0f, pa.z - pb.z), vz = 268.0f;
	float reach = 250.0f * (vz + Q_sqrt(vz * vz + 1600.0f * drop)) / 800.0f + 32.0f;
	float len = (pb - pa).Make2D().Length();
	// (from the floors' real lips, not the areas' edges: the nav stops short of an edge - calle's walkway gap is 200 between its areas and
	// 168 lip to lip, inside a running jump's reach, and read too far the course went down among the crates below instead, b133)
	if (len > reach && len > 1.0f && pb.z < pa.z + 40.0f)
	{
		Vector2D u = (pb - pa).Make2D() / len;
		float ga = 0.0f, gb = 0.0f;
		for (float t = 4.0f; t < 64.0f && t < len * 0.5f; t += 4.0f)
		{
			float gz;
			Vector gn;
			Vector q(pa.x + u.x * t, pa.y + u.y * t, pa.z + HalfHumanHeight + 4.0f);
			if (!GroundBelow(q, HalfHumanHeight + StepHeight + 4.0f, &gz, &gn) || Q_fabs(gz - pa.z) > StepHeight)
				break;
			ga = t;
		}
		for (float t = 4.0f; t < 64.0f && t < len * 0.5f; t += 4.0f)
		{
			float gz;
			Vector gn;
			Vector q(pb.x - u.x * t, pb.y - u.y * t, pb.z + HalfHumanHeight + 4.0f);
			if (!GroundBelow(q, HalfHumanHeight + StepHeight + 4.0f, &gz, &gn) || Q_fabs(gz - pb.z) > StepHeight)
				break;
			gb = t;
		}
		// (and the reach to match: from lip to lip a body's centre travels the gap less its width, 32, and wants some leeway - at 250 a
		// flat jump carries the centre 167: a gap over 183 between the floors' edges is past a run's jump. calle's walkway gap, 184, read
		// in reach on b133 and seven runners a round fell into the crate field under it, b145)
		if (LsDraceOn())
		{
			len = Q_max(1.0f, len - ga - gb);
			reach -= 16.0f;
		}
	}
	if (len > reach && pb.z < pa.z + 40.0f)
	{
		float top = Q_max(pa.z, pb.z), low = Q_min(pa.z, pb.z);
		for (float t = 16.0f; t < len - 8.0f && !tooFar; t += 16.0f)
		{
			float f = t / len;
			Vector m(pa.x + (pb.x - pa.x) * f, pa.y + (pb.y - pa.y) * f, top + 8.0f);
			float gz;
			Vector gn;
			bool floor = GroundBelow(m, 8.0f + 24.0f + (top - low), &gz, &gn);
			int w = floor ? LsDraceWater(Vector(m.x, m.y, gz + 4.0f)) : 0;
			bool hurt = false;
			for (const Box &hb : s_allHurts)
				hurt = hurt || (m.x >= hb.lo.x && m.x <= hb.hi.x && m.y >= hb.lo.y && m.y <= hb.hi.y && hb.hi.z > (floor ? gz : m.z - 400.0f) && hb.lo.z < m.z);
			tooFar = !floor || hurt || w == CONTENTS_SLIME || w == CONTENTS_LAVA;
		}
	}
	s_cache[key] = tooFar;
	return tooFar;
}

// (Death Race: anywhere under a jump's line with no floor within a fall that's survived, or a hurt or slime on the floor there)
static bool DraceGapOverDeath(const CNavArea *fromArea, const CNavArea *area)
{
	using namespace LsDr;
	static std::map<std::pair<const CNavArea *, const CNavArea *>, bool> s_cache;
	static int s_cacheFor = -1;
	if (s_cacheFor != g_lsNavLoads)
	{
		s_cacheFor = g_lsNavLoads;
		s_cache.clear();
	}
	auto key = std::make_pair(fromArea, area);
	auto it = s_cache.find(key);
	if (it != s_cache.end())
		return it->second;
	Vector bc = *area->GetCenter(), pa, pb;
	fromArea->GetClosestPointOnArea(&bc, &pa);
	area->GetClosestPointOnArea(&pa, &pb);
	float len = (pb - pa).Make2D().Length(), low = Q_min(pa.z, pb.z);
	bool death = false;
	for (float t = 8.0f; t < len - 4.0f && !death; t += 8.0f)
	{
		float f = t / len;
		Vector m(pa.x + (pb.x - pa.x) * f, pa.y + (pb.y - pa.y) * f, Q_max(pa.z, pb.z) + 8.0f);
		float gz;
		Vector gn;
		// (the hull's width, not its middle only: toronto's link 308 -> 99 runs down its big room's middle column 7 in from the pit's edge)
		Vector2D u = (pb - pa).Make2D() / Q_max(1.0f, len), sd(-u.y, u.x);
		for (float off : { 0.0f, 14.0f, -14.0f })
		{
			Vector m2(m.x + sd.x * off, m.y + sd.y * off, m.z);
			bool floor = GroundBelow(m2, 8.0f + 260.0f + (m.z - low), &gz, &gn);
			int w = floor ? LsDraceWater(Vector(m2.x, m2.y, gz + 4.0f)) : 0;
			death = death || !floor || w == CONTENTS_SLIME || w == CONTENTS_LAVA || DeadlyAt(s_hurts, Vector(m2.x, m2.y, gz));
		}
	}
	s_cache[key] = death;
	return death;
}

// (Death Race) a linked door standing open across a link, the way the path tick reads it (a hull from one area's middle to the
// other's): jailbreak_b2's start doors swing into the tower, a leaf across the way to its staircase
static bool DraceOpenDoorAcross(const CNavArea *fromArea, const CNavArea *area, Vector *roundA = nullptr, Vector *roundB = nullptr)
{
	using namespace LsDr;
	if (!LsDraceOn() || s_doorLinks.empty())
		return false;
	Vector a = *fromArea->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f), b = *area->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
	for (const DoorLink &dl : s_doorLinks)
	{
		CBaseEntity *pDoor = dl.door;
		if (!pDoor || static_cast<CBaseToggle *>(pDoor)->m_toggle_state != TS_AT_TOP)
			continue;
		// (a leaf swung across - not a sliding door slid open: jailbreak_b2's touch door at the top of its tower rises, ducked under;
		// read as a leaf across, its link was no way while it stood open and runners there turned back down the stairs)
		if (!FClassnameIs(pDoor->pev, "func_door_rotating"))
			continue;
		if (!IsIntersectingBox(a, b, pDoor->pev->absmin - Vector(18, 18, 40), pDoor->pev->absmax + Vector(18, 18, 40)))
			continue;
		TraceResult tr;
		UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tr);
		auto isDoor = [pDoor](const TraceResult &t) {
			return t.flFraction < 1.0f && t.pHit && (t.pHit == pDoor->edict() || (!FStringNull(pDoor->pev->targetname) && !FStringNull(t.pHit->v.targetname)
				&& FStrEq(STRING(pDoor->pev->targetname), STRING(t.pHit->v.targetname))));
		};
		if (!isDoor(tr))
			continue;
		// (a way round the leaf across the areas' shared edge, past its end: not blocked - jailbreak_b2's south leaf leaves a strip
		// over the stringer's low end to the floor beside its staircase)
		const Extent *ea = fromArea->GetExtent(), *eb = area->GetExtent();
		float sx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), sy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
		bool alongX = sx >= sy;
		float lo = alongX ? Q_max(ea->lo.y, eb->lo.y) : Q_max(ea->lo.x, eb->lo.x), hi = alongX ? Q_min(ea->hi.y, eb->hi.y) : Q_min(ea->hi.x, eb->hi.x);
		float sgn = alongX ? (eb->lo.x >= ea->hi.x - 0.5f ? 1.0f : -1.0f) : (eb->lo.y >= ea->hi.y - 0.5f ? 1.0f : -1.0f);
		float edgeA = alongX ? (sgn > 0 ? ea->hi.x : ea->lo.x) : (sgn > 0 ? ea->hi.y : ea->lo.y);
		float edgeB = alongX ? (sgn > 0 ? eb->lo.x : eb->hi.x) : (sgn > 0 ? eb->lo.y : eb->hi.y);
		bool round = false;
		for (float t = lo + 1.0f; t <= hi - 1.0f + 0.01f && !round; t += 6.0f)
		{
			Vector pa = alongX ? Vector(edgeA - sgn * 12.0f, t, 0.0f) : Vector(t, edgeA - sgn * 12.0f, 0.0f);
			Vector pb = alongX ? Vector(edgeB + sgn * 12.0f, t, 0.0f) : Vector(t, edgeB + sgn * 12.0f, 0.0f);
			float z = Q_max(fromArea->GetZ(&pa), area->GetZ(&pb)) + HalfHumanHeight + StepHeight + 1.0f;
			TraceResult rt;
			UTIL_TraceHull(Vector(pa.x, pa.y, z), Vector(pb.x, pb.y, z), ignore_monsters, human_hull, nullptr, &rt);
			round = !rt.fStartSolid && !isDoor(rt);
			if (round && roundA && roundB)
			{
				*roundA = Vector(pa.x, pa.y, fromArea->GetZ(&pa));
				*roundB = Vector(pb.x, pb.y, area->GetZ(&pb));
			}
		}
		if (!round)
			return true;
	}
	return false;
}

static float LsDrLinkCostBase(const CNavArea *area, const CNavArea *fromArea);
bool LsDrLaneLink(const CNavArea *from, const CNavArea *to);
float LsDrBeamRoom(int ia, int ib);
// (Death Race: into a pool with death crates under its surface other than along a swim lane - off the bank anywhere, down
// among the crates: dear. toronto's runners jumped in for its floor areas at the old links and met the crates, one a round)
float LsDrLinkCost(const CNavArea *area, const CNavArea *fromArea)
{
	float c = LsDrLinkCostBase(area, fromArea);
	if (c < 0.0f || !LsDraceOn() || !area || !fromArea)
		return c;
	int ia = LsDr::Index(fromArea), ib = LsDr::Index(area);
	if (ib >= 0 && size_t(ib) < LsDr::s_crateFloor.size() && LsDr::s_crateFloor[ib] && !(ia >= 0 && size_t(ia) < LsDr::s_crateFloor.size() && LsDr::s_crateFloor[ia])
		&& !LsDrLaneLink(fromArea, area))
		c += 3000.0f;
	// (a walk over slime or lava with little room on it, dearer the less there is: abo's runners on its second pool's strip took the
	// walks along the slime's very edge, 7 of room past the crate there, to the beams' foot, and slid in - two of them each run, X9/X10.
	// The walks onto the same beams from round the crate's far side have 25-32)
	float br = LsDrBeamRoom(ia, ib);
	if (br >= 0.0f && br < 16.0f)
		c += (16.0f - br) * 150.0f;
	return c;
}

static float LsDrLinkCostBase(const CNavArea *area, const CNavArea *fromArea)
{
	using namespace LsDr;
	if (!fromArea || !area)
		return 0.0f;
	const Extent *ea = fromArea->GetExtent(), *eb = area->GetExtent();
	float sep = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
	if (sep <= 10.0f)
	{
		// (Death Race: a door swung open across the way and staying open - jailbreak_b2's start doors open into the tower, a leaf
		// along the way to its staircase: the runners waited at it for "the door between" to open the round long)
		if (DraceOpenDoorAcross(fromArea, area))
			return -1.0f;
		return DraceClimbExtra(fromArea, area);
	}
	if (DraceOpenDoorAcross(fromArea, area))
		return -1.0f;
	int ia = Index(fromArea), ib = Index(area);
	for (const Tele &tl : s_teles)
		if (tl.from == ia && tl.to == ib)
			return 0.0f;
	if (LsDraceOn() && LsRideLink(area, fromArea))
		return 0.0f;	// (a lift's ride: the ride code's own cost)
	{
		int gl = GodLeapOf(ia, ib);
		if (gl >= 0)
			return GodLeapLive(s_godLeaps[gl]) ? 400.0f : -1.0f;	// (only while its godmode crate is there to take, or its floor broken for the drop)
	}
	for (const PushLink &pl : s_pushes)
		if (pl.from == ia && pl.to == ib)
			return 0.0f;
	for (const LadderLink &ll : s_ladders)
		if (ll.from == ia && ll.to == ib)
		{
			// (its foot behind death crates: a wall's cost while they stand, b128)
			int wk = CrateLinkOf(ia, ib);
			if (wk >= 0)
				for (int c : s_crateLinks[wk].crates)
					if (WallBlocks(s_crateLinks[wk], c))
						return DRACE_WALL_COST;
			return 0.0f;
		}
	// (a jump whose line goes through a hurt standing up off the floor - starwars' 100-damage laser across the channel: the nav's
	// gap link #150 -> #125 jumps straight through it, and with the slime dip crossed 61 runners died on it; drtest 1073741824 off)
	if (!DrOff(1073741824))
	{
		Vector bc = *area->GetCenter(), pa, pb;
		fromArea->GetClosestPointOnArea(&bc, &pa);
		area->GetClosestPointOnArea(&pa, &pb);
		float len = (pb - pa).Make2D().Length();
		for (float t = 0.0f; t <= len; t += 8.0f)
		{
			float f = len > 0.0f ? t / len : 0.0f;
			Vector q(pa.x + (pb.x - pa.x) * f, pa.y + (pb.y - pa.y) * f, Q_max(pa.z, pb.z));
			for (const Box &b : s_hurts)
				if (b.lo.z >= q.z - 2.0f && b.hi.z > q.z + StepHeight && b.lo.z <= q.z + HumanHeight + 2.0f
					&& q.x >= b.lo.x - 16.0f && q.x <= b.hi.x + 16.0f && q.y >= b.lo.y - 16.0f && q.y <= b.hi.y + 16.0f)
					return -1.0f;
		}
	}
	// (a jump or drop through a shut door that only a trigger opens - jigsaw2's puerta3: its south doorway drops into a shaft,
	// open only the rounds its multi_manager fires; runners jumped at the shut door till the floor under them fell. No way
	// while it's shut; drtest 33554432 off)
	if (!DrOff(33554432))
	{
		bool doorLink = false;
		for (const DoorLink &dl : s_doorLinks)
			if (dl.from == ia && dl.to == ib)
				doorLink = true;
		if (!doorLink)
		{
			Vector bc = *area->GetCenter(), pa, pb;
			fromArea->GetClosestPointOnArea(&bc, &pa);
			area->GetClosestPointOnArea(&pa, &pb);
			Vector a(pa.x, pa.y, pa.z + HalfHumanHeight), b(pb.x, pb.y, Q_max(pb.z, pa.z) + HalfHumanHeight);
			TraceResult tr;
			UTIL_TraceLine(a, b, ignore_monsters, nullptr, &tr);
			if (tr.flFraction < 1.0f && tr.pHit && !FNullEnt(tr.pHit))
			{
				CBaseEntity *pDoor = CBaseEntity::Instance(tr.pHit);
				if (pDoor && (FClassnameIs(pDoor->pev, "func_door") || FClassnameIs(pDoor->pev, "func_door_rotating")) && !FStringNull(pDoor->pev->targetname)
					&& static_cast<CBaseToggle *>(pDoor)->m_toggle_state == TS_AT_BOTTOM)
					return -1.0f;
			}
		}
	}
	// (Death Race: through a wall of death crates still standing only with no other way; over low ones, a jump)
	int k = CrateLinkOf(ia, ib);
	if (k >= 0)
	{
		bool live = false;
		for (int c : s_crateLinks[k].crates)
			live = live || (s_crateLinks[k].hurdle ? (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c)) : WallBlocks(s_crateLinks[k], c));
		if (live)
			return s_crateLinks[k].hurdle ? 300.0f + 2.0f * sep : DRACE_WALL_COST + 2.0f * sep;
		return 250.0f + 2.0f * sep;
	}
	// (Death Race: a gap past a running jump's reach with nothing or a hurting pool anywhere under its line - toronto's pads
	// across its acid: the nav joined pads 225 apart, and pad 213 to 209 over pad 211 between them - runners jumped the whole
	// way, came down on 211 and walked off it into the acid, held at an edge and then "went for it". No way: the pads a jump
	// apart are. Worked out once a link a nav. Deathrun's own gaps as they were)
	// (a lane - a swim, a dive, a beam, a squeeze - is its own way, made where a body gets: no jump to judge. toronto's swims
	// across its pool read as a 275 jump over no floor, and no way)
	if (LsDraceOn() && !LsDrLaneLink(fromArea, area) && DraceGapTooFar(fromArea, area))
		return -1.0f;
	// (Death Race: no jump makes it - neither the areas' own nor the edge search's: only with no other way. seaside's finish dock root
	// 2354 -> the platform 1223, 200 on past the dock's planks: the way is along the planks to the dock's end and the jump from there)
	int noJump = (LsDraceOn() && !Dr3Off(4194304) && !LsDrLaneLink(fromArea, area) && s_noJump.count(std::make_pair(fromArea->GetID(), area->GetID()))) ? 1 : 0;
	// (Death Race: a jump over a pit or a hurt is a risk a person takes only when there's no way round - toronto's corner jump from its
	// top walkway into the big room's middle column, over the 700-deep pit, beat the walk round its end; five died on it in M1)
	bool overDeath = LsDraceOn() && !LsDrLaneLink(fromArea, area) && DraceGapOverDeath(fromArea, area);
	float risk = LsDraceOn() && !Dr3Off(4194304) && !LsDrLaneLink(fromArea, area) ? LinkJumpRisk(fromArea, area, overDeath) : 0.0f;
	if (overDeath)
		return 1500.0f + 250.0f + 2.0f * sep + DraceClimbExtra(fromArea, area) + noJump * DRACE_WALL_COST + risk;
	return 250.0f + 2.0f * sep + DraceClimbExtra(fromArea, area) + noJump * DRACE_WALL_COST + risk;
}

float LsDrAreaCost(const CNavArea *area)
{
	using namespace LsDr;
	int i = Index(area);
	if (i < 0)
		return 1.0f;
	if (s_deadly[i])
		return -1.0f;
	if (size_t(i) < s_duckOnly.size() && s_duckOnly[i])
		return 4.0f;	// (Death Race: ducked under something - the long way round standing, where there is one)
	// (a crusher at rest across it - deathrun_death's spinners sit on the west ledge till the terrorist sends them: the gap's landing
	// inside one was waited on for whole rounds while the next area along the ledge was free; looked at once a second; drtest2 1 off)
	if (!Dr2Off(1))
	{
		static std::vector<float> s_occAt;
		static std::vector<char> s_occ;
		static int s_occFor = -1;
		if (s_occFor != s_navLoads || s_occAt.size() != s_areas.size())
		{
			s_occAt.assign(s_areas.size(), -9.0f);
			s_occ.assign(s_areas.size(), 0);
			s_occFor = s_navLoads;
		}
		if (gpGlobals->time - s_occAt[i] > 1.0f || gpGlobals->time < s_occAt[i])
		{
			s_occAt[i] = gpGlobals->time;
			s_occ[i] = 0;
			Vector c = *area->GetCenter();
			TraceResult tr;
			Vector at(c.x, c.y, area->GetZ(&c) + 19.0f);
			UTIL_TraceHull(at, at, ignore_monsters, head_hull, nullptr, &tr);
			if ((tr.fStartSolid || tr.fAllSolid) && tr.pHit && !FNullEnt(tr.pHit) && tr.pHit != INDEXENT(0) && VARS(tr.pHit)->dmg >= 50.0f
				&& VARS(tr.pHit)->velocity.Length() < 1.0f && VARS(tr.pHit)->avelocity.Length() < 1.0f)
				s_occ[i] = 1;
		}
		if (s_occ[i])
			return 20.0f;
	}
	float flood = 1.0f;
	if (size_t(i) < s_floodBy.size() && s_floodBy[i] >= 0 && size_t(s_floodBy[i]) < s_floods.size())
	{
		CBaseEntity *pW = s_floods[s_floodBy[i]].ent;
		const Extent *e = area->GetExtent();
		float floor = Q_min(e->lo.z, e->hi.z);
		if (pW && static_cast<CBaseToggle *>((CBaseEntity *)pW)->m_toggle_state != TS_AT_BOTTOM)
		{
			// (up now, or on its way up: soon over this floor - no way while it is)
			float top = pW->pev->absmax.z + Q_max(0.0f, pW->pev->velocity.z) * 1.5f;
			if (floor < top + 1.0f)
				return -1.0f;
		}
		flood = 1.0f + Q_min(9.0f, s_floodDepth[i] / 6.0f);	// (the deeper it can get over a floor, the sooner: kept off)
	}
	if (s_deaths.empty())
		return flood;
	bool trap;
	int n = DeathsNear(*area->GetCenter(), 100.0f, &trap);
	return flood * (trap ? 1.0f : 1.0f + Q_min(19.0f, 1.5f * float(n)));	// (a place people keep falling: well out of the way)
}

// ---- the bots -----------------------------------------------------------------------------------

using namespace LsDr;

// The deathrun brain has a jump armed for the gap ahead (timed at its edge by LsDrDrive): the stock
// path-following's early gap jumps stand back for it
bool CCSBot::LsDrJumpArmed() const
{
	if (LsZe9Mode())
		return LsZe9JumpArmed();
	int idx = const_cast<CCSBot *>(this)->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Runner &r = s_run[idx];
	if (LsAirJumping(idx) || gpGlobals->time - r.airAt < 0.4f)
		return true;	// (a strafe jump's run-up, or lining up for one)
	if (gpGlobals->time - r.gapHoldAt < 0.4f)
		return true;	// (waiting short of a gap for a door across it: jigsaw2's runners at the edge before puerta2 took the stock
						// look-ahead jump into the lava while the door was still shut)
	return r.gapArmed && !r.tele && gpGlobals->time - r.armedAt < 0.4f;
}

bool CCSBot::LsDrRunner() const
{
	return LsDrOn() && (s_ready && s_navLoads == g_lsNavLoads) && m_iTeam == CT;
}

// Each think, before the state machine. True: it's standing still this think (waiting to leave,
// waiting at a trap, at a button), LsDrPostUpdate keeps it there
bool CCSBot::LsDrTick()
{
	LS_PROF("LsDrTick");
	if (!LsDrOn() || !Ready() || !IsAlive())
		return false;
	if (CSGameRules() && CSGameRules()->IsFreezePeriod())
		return false;
	if (m_iTeam == TERRORIST)
		return LsDrActivatorTick();
	if (m_iTeam != CT)
		return false;

	int idx = entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	Runner &r = s_run[idx];
	float now = gpGlobals->time;
	float rs = RoundStart();

	// a new round or a new life: off in a moment, each at their own pace (the careful later, a
	// few dawdle; a respawn mid-round goes quickly)
	if (r.roundStart != rs || m_lsDrLife != m_iNumSpawns)
	{
		bool midRound = r.roundStart == rs;
		Vector lg = r.lastGround;
		bool lgs = r.lastGroundSet, al = r.alive;
		float lna = r.lastNavAt;
		r = Runner();
		r.lastGround = lg;
		r.lastGroundSet = lgs;
		r.alive = al;
		r.lastNavAt = lna;
		r.roundStart = rs;
		m_lsDrLife = m_iNumSpawns;
		float aggro = LsAggro();
		if (midRound)
			r.startAt = now + RANDOM_FLOAT(0.4f, 1.5f);
		else
		{
			r.startAt = now + RANDOM_FLOAT(0.0f, 1.5f) + 2.0f * (1.0f - aggro) * LsTrait(210);
			if (RANDOM_FLOAT(0.0f, 1.0f) < 0.12f)
				r.startAt += RANDOM_FLOAT(2.0f, 5.0f);	// (looking round, typing, slow off the mark)
		}
		if (LsDraceOn())
		{
			// (Death Race: a shut gate holds them, and each goes when it opens after its own reaction; with
			// no gate, that reaction from the round's start)
			r.react = 0.12f + 0.45f * (1.0f - LsSkill()) + 0.35f * (1.0f - aggro) * LsTrait(0x4d02) + RANDOM_FLOAT(0.0f, 0.12f);
			if (RANDOM_FLOAT(0.0f, 1.0f) < 0.06f)
				r.react += RANDOM_FLOAT(1.0f, 2.5f);	// (slow off the mark)
			r.holdDist = 110.0f + 200.0f * LsTrait(0x4d03) + RANDOM_FLOAT(-20.0f, 20.0f);
			r.startAt = now + (midRound ? RANDOM_FLOAT(0.3f, 0.8f) : RANDOM_FLOAT(0.0f, 0.3f) + (s_gates.empty() ? r.react : 0.0f));
		}
		r.holdUntil = r.startAt;
		r.holdLook = s_end;
		LsWhy("deathrun: start");
	}
	if (r.done)
	{
		// (a course end that doesn't join the terrorist's side - the nav goes no further: waits there, watching his way, and
		// fights him if he comes. The plain brain's hunt from there walked the course back over its gaps after a noise: on
		// deathrun_death 105 of 134 deaths in a run came after the end, temple's runners ran back west into its pits; drtest2 128 off)
		if (!r.endHold)
			return false;
		// (him near enough to fight is the brain's, as on the course; seen far across the pit, he's shot at from here)
		bool fightNow = false;
		if (IsAttacking() || m_isEnemyVisible)
		{
			CBasePlayer *pEnemy = static_cast<CBasePlayer *>(GetEnemy());
			fightNow = !pEnemy || (pEnemy->pev->origin - pev->origin).IsLengthLessThan(600.0f);
		}
		if (fightNow || IsOnLadder() || !LsFree() || !(pev->origin - s_end).Make2D().IsLengthLessThan(400.0f))
			return false;
		r.holdUntil = now + 0.5f;
		r.holdLook = s_endLook;
		LsWhy("deathrun: waits at the end");
		return true;
	}
	if (now < r.startAt)
		return true;
	// (Death Race: on a lift's ride, or on the way to it, waiting for it, getting on and off - the ride code's)
	if (LsDraceOn() && LsRideBusy(this))
	{
		LsWhy("drace: on a ride");
		return true;
	}

	// (a watchdog over every reason at once: no headway on the course for 12 s - not waiting at the end, for a trap or a door
	// on purpose - and it takes another way; after two, it lets go of every hold and guard for a few seconds and tries the
	// way it's on. temple and crash_egypt each had a runner "on the course" in one spot for four minutes; drtest2 16777216 off)
	if (!Dr2Off(16777216) && !LsDraceOn())	// (Death Race: its own waits and gates - kept as tested)
	{
		bool waitingOnPurpose = now < r.holdUntil && (r.waitTrap >= 0 || r.openDoor >= 0);
		bool moved = r.wdSince < 0.0f || (pev->origin - r.wdAt).IsLengthGreaterThan(48.0f);
		if (moved || waitingOnPurpose)
		{
			r.wdSince = now;
			r.wdAt = pev->origin;
			if (moved)
				r.wdTries = 0;
		}
		else if (now - r.wdSince > 12.0f)
		{
			r.wdSince = now;
			// (stranded off the course - no nav floor under it, a trap's sweep threw it somewhere there's no way back from: temple's
			// rotate1 left runners in the slot west of its corridor for 72 s, rounds held up by them - it does what a stranded player
			// does on a deathrun server, types kill; drtest3 128 off)
			if (!Dr3Off(128) && (pev->flags & FL_ONGROUND) && !TheNavAreaGrid.GetNavArea(&pev->origin) && !IsAttacking())
			{
				LsWhy("deathrun: stranded off the course, kill");
				ClientKill(edict());
				return true;
			}
			if (r.wdTries < 2)
			{
				r.wdTries++;
				LsDrAvoidAhead();
				LsWhy("deathrun: no headway, another way");
			}
			else
			{
				r.wdTries = 0;
				r.goForItUntil = r.holeGoUntil = now + 3.0f;
				r.holdUntil = 0.0f;
				r.guardOffUntil = now + 3.0f;
				LsWhy("deathrun: no headway, goes for it");
			}
		}
	}

	// Death Race: gates, the finish button, crates, crate weapons
	if (LsDraceOn() && !IsOnLadder())
	{
		int dr = LsDraceRunTick();
		if (dr >= 0)
			return dr != 0;
	}
	// at the end: the plain brain hunts the terrorist from here. The end's own area, or a short walk from it - not 250 units
	// short across a gap: deathrun_death's end is a pillar (upholo1) 150 over a pit from the one before, and runners counted
	// "done" on that one jumped it with the plain brain's pace and slid off
	bool atEnd = (pev->origin - s_end).Make2D().IsLengthLessThan(250.0f) && Q_fabs(pev->origin.z - s_end.z) < 140.0f;
	if (atEnd && !Dr2Off(128) && m_lastKnownArea)
	{
		int ai = Index(m_lastKnownArea);
		if (ai >= 0 && ai != s_endIdx && size_t(ai) < s_toEnd.size() && s_toEnd[ai] >= 0.0f && s_toEnd[ai] > 100.0f)
			atEnd = false;
	}
	if (atEnd && !LsDraceOn())
	{
		r.done = true;
		r.endHold = !Dr2Off(128) && s_endIdx >= 0 && size_t(s_endIdx) < s_progT.size() && s_progT[s_endIdx] < 0.0f;
		LsWhy("deathrun: end");
		return false;
	}

	// a fight (the terrorist in sight) is the brain's - when he's near enough to fight. One seen far
	// across the course (open maps: from the start, over the pit) doesn't take a runner off the course:
	// the stock hunt walks straight at him, off the edge
	bool fightNear = false;
	if (IsAttacking() || m_isEnemyVisible)
	{
		CBasePlayer *pEnemy = static_cast<CBasePlayer *>(GetEnemy());
		fightNear = !pEnemy || (pEnemy->pev->origin - pev->origin).IsLengthLessThan(600.0f);
	}
	if (fightNear || IsOnLadder() || !LsFree())
		return false;

	// waiting short of a trap (or for the floor ahead)
	CBasePlayer *pAct = TheActivator();
	if (r.waitTrap >= int(s_traps.size()))
		r.waitTrap = -1;
	if (r.waitTrap >= 0)
	{
		Trap &t = s_traps[r.waitTrap];
		bool armed = ButtonReady(t) && pAct && (pAct->pev->origin - t.btn).IsLengthLessThan(320.0f);
		// (it went off: a moment for it to finish, then through)
		if (!ButtonReady(t) && r.holdUntil > now + 1.6f)
			r.holdUntil = now + RANDOM_FLOAT(0.8f, 1.6f);
		if (now >= r.holdUntil || (!armed && ButtonReady(t)))
		{
			r.Pass(r.waitTrap);
			r.waitTrap = -1;
			r.holdUntil = 0.0f;
			LsWhy("deathrun: go");
		}
		else
			return true;
	}
	// a shut door on the way: the button that opens it (one runner at a time: the nearest), else a wait
	if (r.openDoor >= int(s_doorLinks.size()))
		r.openDoor = -1;
	// (Death Race: a door far on along the way isn't the runner's business yet - jailbreak_b2's second touch door, 700 off down the
	// top corridor, had runners in the lanes through its death crates walking at it by turns, out of their lane)
	if (r.openDoor >= 0 && LsDraceOn() && (pev->origin - s_doorLinks[r.openDoor].at).Make2D().IsLengthGreaterThan(250.0f))
		r.openDoor = -1;
	if (r.openDoor >= 0 && LsDraceOn() && DracePastDoor(r.openDoor, pev->origin))
	{
		r.openDoor = -1;
		r.moveState = -1.0f;	// (back on the course)
	}
	if (r.openDoor >= 0)
	{
		const DoorLink &dl = s_doorLinks[r.openDoor];
		// (open when there's room through it for a body, standing or ducked, anywhere across it - not when one piece reads all
		// the way open: by that, starwars' runners waited till the floor in front of it dropped)
		Vector through;
		bool duck = false;
		bool shut = !DoorGap(r.openDoor, pev->origin, &through, &duck);
		if (!shut)
		{
			r.doorLink = r.openDoor;
			r.openDoor = -1;
			r.pressSince = 0.0f;
			r.holdUntil = 0.0f;
			r.moveState = -1.0f;	// (back on the course)
			r.doorThrough = through;
			r.doorThroughUntil = now + 2.0f;
			r.doorDuck = duck;
			if (LsDraceOn() && s_doorGapRoom < 24.0f)
			{
				r.doorRoom = s_doorGapRoom;
				r.doorRoomUntil = now + 2.5f;
			}
			if (cv_bot_ls_trace.value > 0.0f)
			{
				char note[128];
				Q_snprintf(note, sizeof(note), "deathrun: door open%s, through at %.0f %.0f %.0f", duck ? " (ducked)" : "", through.x, through.y, through.z);
				LsTraceNote(note);
			}
			LsWhy("deathrun: door open");
		}
		else
		{
			if (cv_bot_ls_trace.value > 0.0f && r.doorNoteAt + 5.0f < now)
			{
				r.doorNoteAt = now;
				char note[128];
				Q_snprintf(note, sizeof(note), "deathrun: door link %d '%s' at %.0f %.0f (%d links), button trap %d, ready %d, owner %d", r.openDoor,
					dl.door ? STRING(((CBaseEntity *)dl.door)->pev->targetname) : "-", dl.at.x, dl.at.y, int(s_doorLinks.size()), dl.trap,
					dl.trap >= 0 ? int(ButtonReady(s_traps[dl.trap])) : -1, dl.trap >= 0 ? s_pressOwner[dl.trap] : -1);
				LsTraceNote(note);
			}
			bool presser = false;
			if (dl.trap >= 0 && ButtonReady(s_traps[dl.trap]))
			{
				const Trap &t = s_traps[dl.trap];
				// (one runner a button, by name: the one already on its way keeps it while it's alive and at it; else the nearest
				// takes it - by distance alone, two about as near took turns every think, and later several held it at once and
				// all walked off to it: jigsaw2's runners for whole rounds)
				int &owner = s_pressOwner[dl.trap];
				float &ownerAt = s_pressOwnerAt[dl.trap];
				CBasePlayer *pOwner = owner > 0 ? UTIL_PlayerByIndex(owner) : nullptr;
				bool ownerOk = pOwner && pOwner != this && pOwner->IsAlive() && pOwner->m_iTeam == CT && now - ownerAt < 1.0f;
				if (ownerOk)
					presser = false;
				else
				{
					float mine = (pev->origin - t.spot).Length();
					presser = true;
					if (owner != idx)
						for (int c = 1; c <= gpGlobals->maxClients && presser; c++)
						{
							CBasePlayer *p = UTIL_PlayerByIndex(c);
							if (p && p != this && p->IsAlive() && p->m_iTeam == CT && (p->pev->origin - t.spot).Length() < mine - 1.0f)
								presser = false;
						}
					if (presser)
					{
						owner = idx;
						ownerAt = now;
					}
				}
				// (a button that's shot - health on it, deathrun_starwars' start button on its spawn room's wall: shot from
				// wherever it's in sight, as people do from the spawn; walked toward only till it is - the walk to the door
				// first and the shots from out of sight below its dropped floor left every round's door shut)
				CBaseEntity *pShot = presser ? (CBaseEntity *)s_traps[dl.trap].button : nullptr;
				if (pShot && pShot->pev->takedamage != DAMAGE_NO && pShot->pev->health > 0.0f)
				{
					CBaseEntity *pBtn = pShot;
					Vector aim = (pBtn->pev->absmin + pBtn->pev->absmax) * 0.5f;
					Vector eye = pev->origin + pev->view_ofs;
					TraceResult vt;
					UTIL_TraceLine(eye, aim, ignore_monsters, dont_ignore_glass, ENT(pev), &vt);
					bool seen = vt.flFraction >= 1.0f || vt.pHit == pBtn->edict();
					if (seen && (aim - eye).IsLengthLessThan(1600.0f))
					{
						if (IsUsingKnife() || IsUsingGrenade())
							EquipPistol();
						// (held looking at it: the wait's own look turned it away between shots - jigsaw2's runners shot at its
						// button for whole rounds and never hit)
						r.holdLook = aim;
						r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
						SetLookAt("Loner-Strike: door button", &aim, PRIORITY_HIGH, 0.5f, false, 3.0f);
						UTIL_MakeVectors(pev->v_angle);
						// (a press a shot, let go between: held down, a pistol fires once - jigsaw2's runner stood at boton1
						// "shooting" for whole rounds after the first shot went wide)
						if (DotProduct((aim - eye).Normalize(), gpGlobals->v_forward) > 0.985f && !IsUsingKnife() && now - r.shotAt > 0.35f)
						{
							PrimaryAttack();
							r.shotAt = now;
							if (cv_bot_ls_trace.value > 0.0f)
							{
								// (what the shot's line meets: the button, or what's in front of it)
								TraceResult st;
								UTIL_TraceLine(eye, eye + gpGlobals->v_forward * 256.0f, dont_ignore_monsters, dont_ignore_glass, ENT(pev), &st);
								char note[128];
								Q_snprintf(note, sizeof(note), "deathrun: shot at the door's button: hits %s '%s' at %.0f %.0f %.0f; weapon %d clip %d", st.pHit ? STRING(st.pHit->v.classname) : "-",
									st.pHit ? STRING(st.pHit->v.targetname) : "", st.vecEndPos.x, st.vecEndPos.y, st.vecEndPos.z, GetActiveWeapon() ? GetActiveWeapon()->m_iId : -1,
									GetActiveWeapon() ? GetActiveWeapon()->m_iClip : -1);
								LsTraceNote(note);
							}
						}
						LsHoldStill();	// (not ClearMovement: that lets go of the trigger too - the gun never fired)
						LsWhy("deathrun: shoots the door's button");
						return true;
					}
					// (and again whenever the path in hand isn't to it - the course's own path took over and walked the runner back
					// to the door, where it stood "going to the button" for whole rounds)
					{
						Vector sz2 = pBtn->pev->absmax - pBtn->pev->absmin, f2 = aim;
						if (sz2.x < sz2.y)
							f2.x += (pev->origin.x >= aim.x ? 1.0f : -1.0f) * (0.5f * sz2.x + 20.0f);
						else
							f2.y += (pev->origin.y >= aim.y ? 1.0f : -1.0f) * (0.5f * sz2.y + 20.0f);
						if (HasPath() && (GetPathEndpoint() - f2).Make2D().IsLengthGreaterThan(64.0f))
							r.moveState = -1.0f;
					}
					if (r.moveState != m_stateTimestamp || !HasPath())
					{
						// (right up to its face, by the path: where it's seen from, or where walking up clears the way to it - starwars'
						// button sits behind a wall that a trigger in front of it takes away; steered there by hand, the course's own
						// path walked the runner back to the door)
						Vector size = pBtn->pev->absmax - pBtn->pev->absmin, front = aim;
						if (size.x < size.y)
							front.x += (pev->origin.x >= aim.x ? 1.0f : -1.0f) * (0.5f * size.x + 20.0f);
						else
							front.y += (pev->origin.y >= aim.y ? 1.0f : -1.0f) * (0.5f * size.y + 20.0f);
						float fz;
						Vector fn;
						if (GroundBelow(front, 200.0f, &fz, &fn))
							front.z = fz + HalfHumanHeight;
						else
							front = t.spot;
						MoveTo(&front, FASTEST_ROUTE);
						r.moveState = m_stateTimestamp;
					}
					// (the last stretch by hand: the nav can end short of its face - jigsaw2's boton1 sits behind a wall that a trigger
					// right in front of it takes away; the path stopped 78 short and the runner stood there for whole rounds)
					{
						Vector size = pBtn->pev->absmax - pBtn->pev->absmin, front = aim;
						if (size.x < size.y)
							front.x += (pev->origin.x >= aim.x ? 1.0f : -1.0f) * (0.5f * size.x + 20.0f);
						else
							front.y += (pev->origin.y >= aim.y ? 1.0f : -1.0f) * (0.5f * size.y + 20.0f);
						Vector step(front.x, front.y, pev->origin.z);
						float far2 = (step - pev->origin).Make2D().Length();
						if (far2 > 6.0f && far2 < 200.0f && Q_fabs(front.z - pev->origin.z) < 80.0f
							&& (!HasPath() || (GetPathEndpoint() - pev->origin).Make2D().IsLengthLessThan(48.0f)))
							MoveTowardsPosition(&step);
					}
					if (r.pressSince <= 0.0f)
						r.pressSince = now;
					if (LsDraceOn())
						LsDraceHeld(entindex(), "press");	// (the waits line: at a door's button through its countdown - seaside's start, S10)
					LsWhy("deathrun: to the door's button");
					return false;
				}
				if (presser)
				{
					CBaseEntity *pBtn = t.button;
					Vector o = pev->origin, lo = pBtn->pev->absmin, hi = pBtn->pev->absmax;
					Vector gap(Q_max(Q_max(lo.x - o.x, 0.0f), o.x - hi.x), Q_max(Q_max(lo.y - o.y, 0.0f), o.y - hi.y), Q_max(Q_max(lo.z - o.z, 0.0f), o.z - hi.z));
					// (within use reach first; still not gone after a second: right up to it - a trigger in front of
					// a button can be what clears the way to it, as a person walking up would touch it)
					bool closer = r.pressSince > 0.0f && now - r.pressSince > 1.0f;
					if (closer && gap.Length() > 14.0f && gap.Length() <= 120.0f)
					{
						// (from its front: the side its thin face looks to, where a player stands - not beside it)
						Vector size = hi - lo;
						Vector front = t.btn;
						if (size.x < size.y)
							front.x += (o.x >= t.btn.x ? 1.0f : -1.0f) * (0.5f * size.x + 20.0f);
						else
							front.y += (o.y >= t.btn.y ? 1.0f : -1.0f) * (0.5f * size.y + 20.0f);
						TraceResult ft;
						Vector fz(front.x, front.y, pev->origin.z);
						UTIL_TraceHull(fz, fz, ignore_monsters, human_hull, ENT(pev), &ft);
						if (ft.fStartSolid)
						{
							// (the other face, then)
							if (size.x < size.y)
								front.x = t.btn.x - (front.x - t.btn.x);
							else
								front.y = t.btn.y - (front.y - t.btn.y);
						}
						Vector step(front.x, front.y, pev->origin.z);
						if ((step - pev->origin).Make2D().IsLengthGreaterThan(8.0f))
							MoveTowardsPosition(&step);
					}
					if (gap.Length() > 52.0f && !closer)
					{
						if (r.moveState != m_stateTimestamp || !HasPath())
						{
							MoveTo(&t.spot, FASTEST_ROUTE);
							r.moveState = m_stateTimestamp;
						}
						if (LsDraceOn())
						LsDraceHeld(entindex(), "press");	// (the waits line: at a door's button through its countdown - seaside's start, S10)
					LsWhy("deathrun: to the door's button");
						return false;
					}
					SetLookAt("Loner-Strike: door button", &t.btn, PRIORITY_HIGH, 0.5f, false, 3.0f);
					UTIL_MakeVectors(pev->v_angle);
					Vector to = (t.btn - (pev->origin + pev->view_ofs)).Normalize();
					bool aimed = DotProduct(to, gpGlobals->v_forward) > 0.97f;
					if (r.pressSince <= 0.0f)
						r.pressSince = now;
					// (use it; a button that takes damage and hasn't gone after a second of that - shot to
					// press, or something in front of it in the way of use - gets shot)
					if (pBtn->pev->takedamage != DAMAGE_NO && now - r.pressSince > 1.0f)
					{
						if (IsUsingKnife())
							EquipPistol();
						if (aimed)
							PrimaryAttack();
						LsWhy("deathrun: shoots the door's button");
					}
					else
					{
						if (aimed || DotProduct(to, gpGlobals->v_forward) > 0.9f)
							UseEnvironment();
						LsWhy("deathrun: opens the door");
					}
					if (!(closer && gap.Length() > 14.0f && gap.Length() <= 120.0f))
						LsHoldStill();	// (keeps the use key)
					return true;
				}
			}
			// (a door you open with use, no button: walk up to it and use it)
			CBaseEntity *pDoor = dl.door;
			if (!presser && pDoor && (pDoor->pev->spawnflags & SF_DOOR_USE_ONLY) && FStringNull(pDoor->pev->targetname))
			{
				Vector dm = (pDoor->pev->absmin + pDoor->pev->absmax) * 0.5f;
				Vector o = pev->origin, lo = pDoor->pev->absmin, hi = pDoor->pev->absmax;
				Vector gap(Q_max(Q_max(lo.x - o.x, 0.0f), o.x - hi.x), Q_max(Q_max(lo.y - o.y, 0.0f), o.y - hi.y), Q_max(Q_max(lo.z - o.z, 0.0f), o.z - hi.z));
				SetLookAt("Loner-Strike: door", &dm, PRIORITY_HIGH, 0.5f, false, 3.0f);
				if (gap.Length() > 40.0f)
				{
					Vector step(dm.x, dm.y, pev->origin.z);
					MoveTowardsPosition(&step);
				}
				else
				{
					UTIL_MakeVectors(pev->v_angle);
					Vector to = (dm - (pev->origin + pev->view_ofs)).Normalize();
					if (DotProduct(to, gpGlobals->v_forward) > 0.8f)
						UseEnvironment();
				}
				LsWhy("deathrun: opens the door (use)");
				return true;
			}
			// (a door nothing names that isn't use-only opens at a touch: walked into - jailbreak_b2's two at the top of its tower.
			// Waiting in front of it, nobody ever touched it)
			// (shut by its own state too: the hull trace between the link's areas can meet a wall before the door - jailbreak_b2's top
			// touch door read never shut, b87)
			if (LsDraceOn() && !presser && pDoor && !(pDoor->pev->spawnflags & SF_DOOR_USE_ONLY) && FStringNull(pDoor->pev->targetname)
				&& (DoorShut(s_doorLinks[r.openDoor]) || static_cast<CBaseToggle *>(pDoor)->m_toggle_state == TS_AT_BOTTOM))
			{
				Vector lo = pDoor->pev->absmin, hi = pDoor->pev->absmax;
				Vector o = pev->origin;
				Vector near(Q_max(lo.x, Q_min(o.x, hi.x)), Q_max(lo.y, Q_min(o.y, hi.y)), o.z);
				// (at it across from where there's room past it - jailbreak_b2's second touch door opens onto death crates with a
				// 48-wide gap between them: runners making for its nearest point were held off it by their margin from the crates,
				// never touching it - and through that gap with a lane's margin)
				{
					Vector size = hi - lo, mid = (lo + hi) * 0.5f;
					int ax = size.x < size.y ? 0 : 1, wx = 1 - ax;
					float side = o[ax] < mid[ax] ? -1.0f : 1.0f, half = size[ax] * 0.5f;
					float fz = GetFeetZ();
					float runLo = 0.0f, bestLo = 0.0f, bestHi = -1.0f;
					bool in = false;
					for (float w = lo[wx] + 16.0f; w <= hi[wx] - 16.0f + 4.1f; w += 4.0f)
					{
						bool clear = false;
						if (w <= hi[wx] - 16.0f + 0.1f)
						{
							Vector far = mid;
							far[ax] = mid[ax] - side * (half + 20.0f);
							far[wx] = w;
							far.z = fz + HalfHumanHeight + 1.0f;
							clear = !LsDraceNearDeath(Vector(far.x, far.y, fz), 0.5f);
							if (clear)
							{
								TraceResult ct;
								UTIL_TraceHull(far, far, ignore_monsters, human_hull, pDoor->edict(), &ct);
								clear = !ct.fStartSolid && !ct.fAllSolid;
							}
						}
						if (clear && !in)
						{
							in = true;
							runLo = w;
						}
						else if (!clear && in)
						{
							in = false;
							if (w - 4.0f - runLo > bestHi - bestLo)
							{
								bestLo = runLo;
								bestHi = w - 4.0f;
							}
						}
					}
					if (bestHi >= bestLo)
					{
						near[wx] = (bestLo + bestHi) * 0.5f;
						near[ax] = mid[ax] + side * (half + 2.0f);
						float room = (bestHi - bestLo) * 0.5f;
						if (room < 24.0f)
						{
							r.doorRoom = room;
							r.doorRoomUntil = gpGlobals->time + 0.5f;
						}
						// (lined up across from the room first, then straight at the door)
						if (Q_fabs(o[wx] - near[wx]) > 6.0f && (o - near).Make2D().IsLengthLessThan(60.0f))
						{
							Vector line = near;
							line[ax] = mid[ax] + side * (half + 40.0f);
							near = line;
						}
					}
				}
				MoveTowardsPosition(&near);
				LsWhy("deathrun: opens the door (touch)");
				return true;
			}
			// (waits right in front of it, as people do, in the queue there - not wherever it saw the door shut: starwars' runners
			// waited back in its room on floors that drop before the door opens)
			if (!presser)
			{
				Vector spot = DoorWaitSpot(r.openDoor, pev->origin);
				float mine = (spot - pev->origin).Make2D().Length();
				bool queued = mine < 40.0f;
				for (int c = 1; c <= gpGlobals->maxClients && !queued; c++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(c);
					if (p && p != this && p->IsAlive() && p->m_iTeam == CT && (p->pev->origin - pev->origin).Make2D().IsLengthLessThan(44.0f)
						&& (spot - p->pev->origin).Make2D().Length() < mine - 8.0f && p->pev->velocity.Make2D().IsLengthLessThan(60.0f))
						queued = true;	// (one ahead of it in the queue, standing)
				}
				if (!queued && Q_fabs(spot.z - pev->origin.z) < 60.0f)
				{
					if (r.moveState != m_stateTimestamp || !HasPath() || (GetPathEndpoint() - spot).Make2D().IsLengthGreaterThan(32.0f))
					{
						MoveTo(&spot, FASTEST_ROUTE);
						r.moveState = m_stateTimestamp;
					}
					r.holdUntil = 0.0f;
					LsWhy("deathrun: to the door");
					return false;
				}
			}
			r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
			r.holdLook = dl.at;
			// (Death Race's waits line: waiting at a shut door is waiting - seaside's start door shuts again after its countdown, and the
			// runners left behind it read as real stuck, 5 a round, S6)
			if (LsDraceOn())
				LsDraceHeld(entindex(), "door");
			LsWhy("deathrun: waits for the door");
		}
	}

	if (now < r.holdUntil)
		return true;

	// a trap on the path ahead whose button the terrorist is standing by: the careful wait for
	// it to go off (or for him to give up), the bold run it
	if (pAct && HasPath())
	{
		float along = 0.0f;
		Vector prev = pev->origin;
		bool onTrap = false;
		for (size_t ti = 0; ti < s_traps.size() && !onTrap; ti++)
			onTrap = ButtonReady(s_traps[ti]) && InTrap(s_traps[ti], pev->origin, 8.0f);
		for (int k = m_pathIndex; k < m_pathLength && along < 420.0f && !onTrap; k++)
		{
			along += (m_path[k].pos - prev).Length();
			prev = m_path[k].pos;
			for (size_t ti = 0; ti < s_traps.size(); ti++)
			{
				Trap &t = s_traps[ti];
				if (r.Passed(int(ti)) || !ButtonReady(t) || !InTrap(t, m_path[k].pos, 24.0f))
					continue;
				if (!(pAct->pev->origin - t.btn).IsLengthLessThan(260.0f))
					continue;
				// (decided once per trap)
				r.Pass(int(ti));
				bool trapDeath;
				int deaths = DeathsNear(t.mid, 400.0f, &trapDeath);
				float chance = 0.2f + 0.55f * (1.0f - LsAggro()) + (trapDeath ? Q_min(0.3f, 0.1f * float(deaths)) : 0.0f);
				if (along < 60.0f || RANDOM_FLOAT(0.0f, 1.0f) >= chance)
				{
					LsWhy("deathrun: runs the trap");
					break;
				}
				r.waitTrap = int(ti);
				r.holdUntil = now + RANDOM_FLOAT(0.8f, 1.8f + 3.0f * (1.0f - LsAggro()));
				r.holdLook = t.mid;
				LsWhy("deathrun: waits at a trap");
				return true;
			}
			if (r.waitTrap >= 0)
				break;
		}
	}

	// on its way: a stretch of the course at a time (a path over the whole course is longer than
	// a path can be), along the shortest way to the end
	int here = Index(m_lastKnownArea ? m_lastKnownArea : AreaAt(pev->origin));
	int way = here;
	if (here >= 0 && s_toEnd[here] >= 0.0f)
	{
		float walked = 0.0f;
		for (int hops = 0; hops < 80 && s_next[way] >= 0 && walked < 1600.0f; hops++)
		{
			walked += Dist(way, s_next[way]);
			way = s_next[way];
		}
	}
	else
		way = s_endIdx;
	bool headed = IsMovingTo() && Q_fabs(m_stateTimestamp - r.moveState) < 0.05f;
	if (r.waypoint >= int(s_toEnd.size()))
		r.waypoint = -1;
	bool farFromWay = r.waypoint < 0 || way < 0 || (s_toEnd[r.waypoint] >= 0.0f && s_toEnd[way] >= 0.0f && s_toEnd[r.waypoint] - s_toEnd[way] > 500.0f);
	if (way >= 0 && (!headed || farFromWay || (way == s_endIdx && r.waypoint != s_endIdx)))
	{
		r.waypoint = way;
		Vector to = (way == s_endIdx) ? s_end : *s_areas[way]->GetCenter();
		MoveTo(&to, LsAggro() > 0.45f ? FASTEST_ROUTE : SAFEST_ROUTE);
		r.moveState = m_stateTimestamp;
		// (deathrun's a run: nobody walks it)
		Run();
		LsWhy("deathrun: course");
	}
	return false;
}

// ---- Death Race: the runner's own round (bot_ls_deathrace) --------------------------------------

// How far from the finish a player is, along the course (-1 off it)
static float DraceToEnd(CBasePlayer *p)
{
	int i = Index(AreaAt(p->pev->origin, 200.0f));
	return i >= 0 ? s_toEnd[i] : -1.0f;
}

// (the round summary's leaders and trailers)
float LsDraceToEndOf(CBasePlayer *p) { return DraceToEnd(p); }

// A button pressed as a player does it: walked up to (its face), looked at, use. False while it's still on its
// way (a path to spot), true while it's at it (LsDrPostUpdate steps, looks and uses)
// (Death Race) Another runner within r of a spot: an HE at a wall waits for it - toronto's runners waiting at its maze top were killed
// by a mate's HE at the crate beside them, read as death crate deaths (M14, M15)
static bool DraceMateNear(CBasePlayer *me, const Vector &at, float r)
{
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (!p || p == me || !p->IsAlive() || p->m_iTeam != me->m_iTeam)
			continue;
		if ((p->pev->origin - at).IsLengthLessThan(r))
			return true;
	}
	return false;
}

bool CCSBot::LsDracePress(CBaseEntity *pBtn, const Vector &spot)
{
	Runner &r = s_run[entindex()];
	float now = gpGlobals->time;
	Vector c = pBtn->Center(), lo = pBtn->pev->absmin, hi = pBtn->pev->absmax, size = hi - lo, o = pev->origin;
	// (the face: the thin side toward it - not beside it; the other face when that one's in a wall. A square one - a pedestal - any
	// of its four sides, the nearest a body stands at clear of the death crates: jailbreak_b2's start button stands between the
	// door and the end of a wall of them, and its side toward the runners is 10 from a crate - the presser held off it for a minute)
	Vector front = c;
	{
		float sz = spot.z + HalfHumanHeight;
		Vector cand[4];
		int nc = 0;
		bool square = Q_fabs(size.x - size.y) < 8.0f;
		if (square || size.x < size.y)
		{
			cand[nc++] = Vector(c.x + (o.x >= c.x ? 1.0f : -1.0f) * (0.5f * size.x + 22.0f), c.y, sz);
			cand[nc++] = Vector(c.x - (o.x >= c.x ? 1.0f : -1.0f) * (0.5f * size.x + 22.0f), c.y, sz);
		}
		if (square || size.x >= size.y)
		{
			cand[nc++] = Vector(c.x, c.y + (o.y >= c.y ? 1.0f : -1.0f) * (0.5f * size.y + 22.0f), sz);
			cand[nc++] = Vector(c.x, c.y - (o.y >= c.y ? 1.0f : -1.0f) * (0.5f * size.y + 22.0f), sz);
		}
		float best = 1e9f;
		int pick = -1;
		for (int k = 0; k < nc; k++)
		{
			TraceResult ft;
			UTIL_TraceHull(cand[k], cand[k], ignore_monsters, human_hull, ENT(pev), &ft);
			if (ft.fStartSolid || ft.fAllSolid)
				continue;
			bool clear = true;
			for (int ci = 0, crates = LsDraceCrateCount(); ci < crates && clear; ci++)
			{
				if (LsDraceCrateKind(ci) != LSC_DEATH || !LsDraceCrateLive(ci))
					continue;
				Vector clo, chi;
				LsDraceCrateBox(ci, &clo, &chi);
				if (clo.z > cand[k].z + HalfHumanHeight || chi.z < cand[k].z - HalfHumanHeight)
					continue;
				float cx = Q_max(clo.x, Q_min(cand[k].x, chi.x)), cy = Q_max(clo.y, Q_min(cand[k].y, chi.y));
				clear = Q_max(Q_fabs(cand[k].x - cx), Q_fabs(cand[k].y - cy)) >= DRACE_CLEAR;
			}
			// (the near faces first; a clear one beats one by a crate)
			float d = (cand[k] - o).Make2D().Length() + (clear ? 0.0f : 5000.0f);
			if (d < best)
			{
				best = d;
				pick = k;
			}
		}
		if (pick >= 0)
			front = cand[pick];
		else
			front = cand[0];
	}
	front.z = o.z;
	float far = (front - o).Make2D().Length();
	bool around = false;	// (the face round the far side of it: walked to by the path, not straight through the button)
	if (far <= 110.0f && far > 8.0f)
	{
		TraceResult wt;
		UTIL_TraceHull(o, front, ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, ENT(pev), &wt);
		around = wt.flFraction < 1.0f && !(wt.pHit && !FNullEnt(wt.pHit) && LsDraceCrateOf(wt.pHit) >= 0);
	}
	if (far > 110.0f || around || Q_fabs(spot.z + HalfHumanHeight - o.z) > 70.0f)
	{
		bool headed = IsMovingTo() && Q_fabs(m_stateTimestamp - r.moveState) < 0.05f;
		if (!headed)
		{
			// (to the face it presses from: the nav's nearest point to the button can be the other side of it)
			Vector to = Q_fabs(spot.z + HalfHumanHeight - o.z) > 70.0f ? spot : Vector(front.x, front.y, spot.z);
			MoveTo(&to, FASTEST_ROUTE);
			r.moveState = m_stateTimestamp;
			Run();
		}
		r.waypoint = -1;
		return false;
	}
	r.pressBtn = pBtn;
	r.pressUntil = now + 0.3f;
	r.stepTo = front;
	r.stepUntil = far > 8.0f ? now + 0.3f : 0.0f;
	r.holdUntil = now + 0.3f;
	r.holdLook = c;
	r.moveState = -1.0f;
	r.waypoint = -1;
	LsDraceHeld(entindex(), "press");
	return true;
}

// Death Race: a wall of death crates further along the course that only a gun or an HE opens, still standing
// (*near: the course left at the near side of the nearest such wall)
static bool DraceWallAhead(float myToEnd, float *near = nullptr)
{
	// (where it is isn't on the course - simple's spawn pads: any wall still standing counts, so a gun got there is kept
	// for it; runners fresh off the pads spent their uzi on the runners round them and stood out the round at the wall)
	if (myToEnd < 0.0f)
		myToEnd = 1e9f;
	bool any = false;
	float best = -1.0f;
	for (const CrateLink &l : s_crateLinks)
	{
		if (l.hurdle || s_toEnd[l.from] < 0.0f || s_toEnd[l.from] > myToEnd || s_toEnd[l.to] > s_toEnd[l.from])
			continue;
		for (int c : l.crates)
			if (WallBlocks(l, c))
			{
				any = true;
				best = Q_max(best, s_toEnd[l.from]);
				break;
			}
	}
	if (near)
		*near = best;
	return any;
}

// A good crate near the line worth the step: by personality (the greedy take more, from further), less for the
// leader; one it can still use this round, not one by a death crate
// (stalled: seconds it's stood at a wall of death crates with nothing to open it - then only an uzi or an HE, and from
// further the longer it's stood)
static bool DraceFloorPast(const Vector &from, float depth, float *z, bool *death = nullptr);
static Vector DraceCrateApproach(int c, const Vector &from, bool *onFloor = nullptr);
int CCSBot::LsDraceCratePick(float myToEnd, bool leader, float stalled)
{
	int idx = entindex();
	float greed = 0.3f + 0.7f * LsTrait(0x4d04);
	// (natural, no crate for every runner: the better ones read the crates and reach for more of them, and the ones out
	// front meet them first - a runner falling behind may end the round with none. The user's call, 2026-12-12)
	float skill = GetProfile() ? GetProfile()->GetSkill() : 0.5f;
	bool none = false;
	float reach = (120.0f + 300.0f * greed) * (0.6f + 0.7f * skill);
	// (the one out front reaches further for them, racing for the lead with what's on the way: on toronto the back half picked up more
	// than the front, b82, against the user's crate rule)
	if (leader)
		reach *= 1.35f;
	// (a wall of death crates ahead that only a gun or an HE opens, and neither in hand: an uzi or an HE is worth a
	// long way, even back a little)
	float wallNear = -1.0f;
	bool wallAhead = DraceWallAhead(myToEnd, &wallNear);
	bool needGun = stalled > 0.0f || (!LsDraceGunReady(this) && !HasNamedPlayerItem("weapon_hegrenade") && wallAhead);
	float openerReach = 900.0f + 200.0f * stalled, openerBack = 700.0f + 200.0f * stalled;
	// (stalled: the floors it can get to from here without going through a wall still standing - badday's uzi crates
	// up past a wall of their own had its runners off to one, back, and off to the next, the round out)
	std::vector<unsigned char> canReach;
	if (stalled > 0.0f)
	{
		int from = Index(m_lastKnownArea ? m_lastKnownArea : AreaAt(pev->origin));
		if (from >= 0 && size_t(from) < s_out.size())
		{
			canReach.assign(s_out.size(), 0);
			std::vector<int> q(1, from);
			canReach[from] = 1;
			for (size_t h = 0; h < q.size() && q.size() < 4000; h++)
				for (int nb : s_out[q[h]])
				{
					if (nb < 0 || size_t(nb) >= canReach.size() || canReach[nb])
						continue;
					int cl = CrateLinkOf(q[h], nb);
					bool closed = false;
					if (cl >= 0)
						for (int c : s_crateLinks[cl].crates)
							closed = closed || (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c));
					if (closed)
						continue;
					canReach[nb] = 1;
					q.push_back(nb);
				}
		}
	}
	bool god = LsDraceGodLeft(this) > 2.0f;
	Vector eyes = pev->origin + pev->view_ofs;
	float feet = pev->origin.z - HalfHumanHeight;
	int best = -1;
	float bestScore = 1e9f;
	int n = LsDraceCrateCount();
	for (int c = 0; c < n; c++)
	{
		int kind = LsDraceCrateKind(c);
		if (!(kind <= LSC_SMOKE || kind == LSC_RANDOM) || !LsDraceUseLeft(idx, kind) || !LsDraceCrateLive(c))
			continue;
		bool bad = false;
		for (int b = 0; b < 4; b++)
			bad = bad || (s_run[idx].badCrate[b] == c && gpGlobals->time < s_run[idx].badUntil[b]);
		if (bad)
			continue;
		Vector lo, hi;
		LsDraceCrateBox(c, &lo, &hi);
		bool openerKind = needGun && (kind == LSC_UZI || kind == LSC_HE);
		// (on its own floor - an uzi or an HE for a wall from any floor: badday's runners stood out the round at the
		// wall below the spawn field with twenty uzi crates up on it)
		if (!(openerKind && stalled > 0.0f) && (lo.z > feet + 40.0f || lo.z < feet - 40.0f))
			continue;
		Vector mid = (lo + hi) * 0.5f;
		float d = (Vector(Q_max(lo.x, Q_min(pev->origin.x, hi.x)), Q_max(lo.y, Q_min(pev->origin.y, hi.y)), 0.0f) - Vector(pev->origin.x, pev->origin.y, 0.0f)).Length();
		// (Death Race: no floor under a body anywhere it touches the crate - toronto's speed crate hangs off its big room's middle column
		// 32 past the column's end, over the 700-deep pit: runners went to its middle, touched it from the lip and went on into the pit,
		// one a run (P2, known since a104). Left alone, as a person leaves it)
		if (LsDraceOn() && d < reach + 200.0f)
		{
			static std::vector<signed char> s_crateFloor;
			static int s_crateFloorFor = -1;
			if (s_crateFloorFor != g_lsNavLoads || int(s_crateFloor.size()) != n)
			{
				s_crateFloorFor = g_lsNavLoads;
				s_crateFloor.assign(n, -1);
			}
			if (s_crateFloor[c] < 0)
			{
				bool onFloor = true;
				DraceCrateApproach(c, pev->origin, &onFloor);
				s_crateFloor[c] = onFloor ? 1 : 0;
			}
			if (!s_crateFloor[c])
				continue;
		}
		bool opener = (needGun && (kind == LSC_UZI || kind == LSC_HE)) || (kind == LSC_SPEED && gpGlobals->time < s_run[idx].needSpeedUntil)
			|| (kind == LSC_GRAVITY && gpGlobals->time < s_run[idx].needGravUntil);
		if (stalled > 0.0f && !opener)
			continue;
		if (d > (opener ? Q_max(reach, openerReach) : reach))
			continue;
		// (worth it: health and armor only short of 100; a smoke or a shield only to the greedy)
		float want = 1.0f;
		switch (kind)
		{
		case LSC_SPEED: want = gpGlobals->time < s_run[idx].needSpeedUntil ? 0.05f : 0.6f; break;
		case LSC_GOD: want = 0.6f; break;
		case LSC_UZI: want = 1.0f - 0.3f * LsAggro(); break;
		case LSC_HE: want = 0.9f; break;
		// (one with none yet this round takes what's on the way, as a player grabs the first crate he passes)
		case LSC_HP: if (pev->health >= 100.0f && !none) continue; break;
		case LSC_ARMOR: if (pev->armorvalue >= 100.0f && !none) continue; want = 1.1f; break;
		case LSC_SMOKE: case LSC_SHIELD: if (greed < 0.6f && !none) continue; want = 1.4f; break;
		case LSC_RANDOM: want = 0.9f; break;
		default: break;
		}
		// (on the way: not behind it on the course)
		Vector floor(mid.x, mid.y, lo.z + 2.0f);
		int ai = Index(AreaAt(floor + Vector(0, 0, 20.0f), 120.0f));
		// (a speed crate wanted for a slime jump too far without one: as far back as its boost lasts to the lip - 3 s at the 320 cap less
		// the way back. abo's last trench before the finish beams is 213 for the hull, its speed crate 600 back along the course on the
		// floor above: four runners waited at the lip the round long, Y2)
		float backOk = opener ? openerBack : (none ? 220.0f : 60.0f);
		if (kind == LSC_SPEED && gpGlobals->time < s_run[idx].needSpeedUntil)
			backOk = Q_max(backOk, 1100.0f);
		if (ai < 0 || s_toEnd[ai] < 0.0f || (myToEnd >= 0.0f && s_toEnd[ai] > myToEnd + backOk))
			continue;
		if (opener)
		{
			// (one on this side of the wall: past it, it's no use for it - and the way to it is through the wall;
			// simple's stalled runners went for the uzi beyond theirs and turned back at once, over and over)
			if (wallNear >= 0.0f && s_toEnd[ai] < wallNear - 50.0f)
				continue;
			if (!canReach.empty() && (size_t(ai) >= canReach.size() || !canReach[ai]))
				continue;
			want *= 0.25f;
		}
		// (nowhere near a death crate)
		if (!god && LsDraceNearDeath(floor, 0.5f * Q_max(hi.x - lo.x, hi.y - lo.y) + 12.0f))
			continue;
		// (not across slime, lava or a hurting floor from here: a detour for a crate is a walk, not a jump - abo's runner at its slime
		// trough by the second pool went for a frost crate over it and ran off the lip into the slime, Y3)
		if (!god && LsDraceOn())
		{
			Vector2D to2 = mid.Make2D() - pev->origin.Make2D();
			float len = to2.Length();
			bool wet = false;
			for (float t = 16.0f; t < len && !wet; t += 16.0f)
			{
				Vector2D q = pev->origin.Make2D() + to2 * (t / len);
				float gz;
				Vector gn;
				if (!GroundBelow(Vector(q.x, q.y, feet + 40.0f), 240.0f, &gz, &gn))
					continue;
				int w = LsDraceWater(Vector(q.x, q.y, gz + 2.0f));
				wet = w == CONTENTS_SLIME || w == CONTENTS_LAVA || DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
			}
			if (wet)
				continue;
		}
		// (not over slime or lava on the way: abo's runners went for an uzi past its pool, jumped early and burned)
		{
			bool burns = false;
			Vector f0(pev->origin.x, pev->origin.y, GetFeetZ() + 2.0f);
			Vector2D dl = (floor - f0).Make2D();
			float dlen = dl.Length();
			for (float t = 32.0f; t < dlen && !burns; t += 32.0f)
			{
				Vector at(f0.x + dl.x * t / dlen, f0.y + dl.y * t / dlen, f0.z);
				float gz;
				Vector gn;
				if (GroundBelow(at + Vector(0, 0, 30.0f), 200.0f, &gz, &gn))
				{
					int w = LsDraceWater(Vector(at.x, at.y, gz + 2.0f));
					burns = w == CONTENTS_SLIME || w == CONTENTS_LAVA;
					// (nor over a hurting floor, or a drop: toronto's runners on its pads went back for an uzi on the acid's
					// far side, held at the pad's edge or fell in)
					burns = burns || DeadlyAt(s_hurts, Vector(at.x, at.y, gz)) || gz < f0.z - 120.0f;
				}
				else
					burns = true;
			}
			if (burns)
				continue;
		}
		// (seen: nothing but crates between - but an uzi or an HE for a wall ahead it knows is there, as a player knows
		// the map: simple's runners stood out rounds at its wall with one a corner away)
		TraceResult tr;
		UTIL_TraceLine(eyes, mid, ignore_monsters, ENT(pev), &tr);
		if (!opener && tr.flFraction < 1.0f && !(tr.pHit && LsDraceCrateEnt(VARS(tr.pHit)) && !LsDraceDeathEnt(VARS(tr.pHit))))
			continue;
		float score = d * want;
		if (score < bestScore)
		{
			bestScore = score;
			best = c;
		}
	}
	return best;
}

// Death Race, each think: -1 on with the course as deathrun runs it; 0 or 1 what LsDrTick returns
// (Death Race) a standing hull has floor at q (its middle, at about body height): within reach below, not hurting - a point's
// floor runs 16 past where a body can stand at a lip, and runners steered along such lines stood half over toronto's pit
static bool HullFloorAt(const Vector &q, float feetZ, float below)
{
	TraceResult tr;
	Vector c(q.x, q.y, feetZ + HalfHumanHeight + 2.0f);
	UTIL_TraceHull(c, c - Vector(0, 0, below + 2.0f), ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f)
		return false;
	return !DeadlyAt(s_hurts, Vector(q.x, q.y, tr.vecEndPos.z - HalfHumanHeight));
}

// A jump over slime or lava, measured with the player's own hull (Death Race): from a point near the lip along d, the last
// spot a standing hull still has dry floor under it (*lipA, along d from 'from'), and the first spot past the pool where it has
// dry floor again (*landA), with that floor's height against the takeoff's (*dz). A hull stands with half of itself over a
// lip, so the jump is 32 shorter than the lips' own gap - abo's first pit is 193 lip to lip and 161 for the hull, a running
// jump with the feet tucked at a knife's 250. False when there's no such lip or landing
static bool DraceSlimeHull(const Vector &from, const Vector2D &d, edict_t *ignore, float *lipA, float *landA, float *dz)
{
	auto stand = [&](float a, float *feet) -> bool {
		Vector c(from.x + d.x * a, from.y + d.y * a, from.z + HalfHumanHeight + 20.0f);
		TraceResult tr;
		UTIL_TraceHull(c, c - Vector(0, 0, 20.0f + 72.0f), ignore_monsters, human_hull, ignore, &tr);
		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f)
			return false;
		*feet = tr.vecEndPos.z - HalfHumanHeight;
		int w = LsDraceWater(Vector(c.x, c.y, *feet + 2.0f));
		return w != CONTENTS_SLIME && w != CONTENTS_LAVA;
	};
	float f;
	// (the near lip: floor at the takeoff's height, a step either way)
	float lip = -999.0f;
	for (float a = -40.0f; a <= 120.0f; a += 4.0f)
	{
		if (!stand(a, &f) || Q_fabs(f - from.z) > StepHeight)
		{
			if (lip < -900.0f)
				return false;
			for (float b = lip + 1.0f; b < a; b += 1.0f)
				if (stand(b, &f) && Q_fabs(f - from.z) <= StepHeight)
					lip = b;
				else
					break;
			break;
		}
		lip = a;
	}
	if (lip < -900.0f)
		return false;
	// (the landing: dry floor no higher than a step above, at most 64 below)
	for (float a = lip + 8.0f; a <= lip + 440.0f; a += 4.0f)
	{
		if (stand(a, &f) && f <= from.z + StepHeight && f >= from.z - 64.0f)
		{
			float land = a, lf = f;
			for (float b = a - 1.0f; b > a - 4.0f; b -= 1.0f)
				if (stand(b, &f) && f <= from.z + StepHeight && f >= from.z - 64.0f)
					land = b, lf = f;
				else
					break;
			*lipA = lip;
			*landA = land;
			*dz = lf - from.z;
			return true;
		}
	}
	return false;
}

// (Death Race) Where to walk to get a crate: its middle when there's floor under it; when it stands out over a pit, a hurt or slime -
// toronto's big room has a speed crate hanging off its middle column over the 700-deep pit - the nearest spot on floor beside it
// where the body touches it. Walked to the middle, the touch broke it and the runner walked on into the pit, three a round (M2)
static Vector DraceCrateApproach(int c, const Vector &from, bool *onFloor)
{
	using namespace LsDr;
	Vector lo, hi;
	LsDraceCrateBox(c, &lo, &hi);
	Vector mid((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, lo.z + 2.0f);
	auto floorAt = [&](const Vector2D &q) -> bool {
		float gz;
		Vector gn;
		if (!GroundBelow(Vector(q.x, q.y, lo.z + 24.0f), 24.0f + 48.0f, &gz, &gn) || gz < lo.z - 40.0f || gn.z < 0.7f)
			return false;
		int w = LsDraceWater(Vector(q.x, q.y, gz + 2.0f));
		// (nor a floor that breaks at a touch: toronto's speed crate sits on the slab in its column corner - the runner that took it
		// stood on the slab, it broke, and the corner was a hole over the pit for the rest of the round, T25)
		if (w == CONTENTS_SLIME || w == CONTENTS_LAVA || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)) || DraceOnTouchFloor(q.x, q.y, gz, 16.0f))
			return false;
		// (nor a belt carrying toward a drop or a hurt within 96: seaside's beach belt by -500 1450 carries 80 north-west onto the slope
		// into the sea, and runners slowing to take the freeze crate on it were carried over, three in W3; drtest3 268435456 off)
		if (!Dr3Off(268435456))
		{
			TraceResult tr;
			UTIL_TraceLine(Vector(q.x, q.y, gz + 8.0f), Vector(q.x, q.y, gz - 8.0f), ignore_monsters, nullptr, &tr);
			if (tr.pHit && !FNullEnt(tr.pHit) && FClassnameIs(VARS(tr.pHit), "func_conveyor") && VARS(tr.pHit)->speed > 1.0f)
			{
				Vector2D push = VARS(tr.pHit)->movedir.Make2D();
				if (push.IsLengthGreaterThan(0.1f))
				{
					push = push.Normalize();
					for (float k = 32.0f; k <= 96.0f; k += 32.0f)
					{
						float bz;
						Vector bn;
						Vector b(q.x + push.x * k, q.y + push.y * k, gz + 24.0f);
						if (!GroundBelow(b, 24.0f + 48.0f, &bz, &bn) || bn.z < 0.7f || DeadlyAt(s_hurts, Vector(b.x, b.y, bz)))
							return false;
					}
				}
			}
		}
		return true;
	};
	if (onFloor)
		*onFloor = true;
	if (floorAt(mid.Make2D()))
		return mid;
	float best = 1e9f;
	Vector bestAt = mid;
	const float out = 10.0f;	// (the body's middle this far off a face: its hull overlaps, the touch breaks the crate)
	for (int side = 0; side < 4; side++)
	{
		for (float t = 0.0f; t <= 1.001f; t += 0.125f)
		{
			Vector2D q;
			if (side == 0)
				q = Vector2D(lo.x - out, lo.y + (hi.y - lo.y) * t);
			else if (side == 1)
				q = Vector2D(hi.x + out, lo.y + (hi.y - lo.y) * t);
			else if (side == 2)
				q = Vector2D(lo.x + (hi.x - lo.x) * t, lo.y - out);
			else
				q = Vector2D(lo.x + (hi.x - lo.x) * t, hi.y + out);
			// (room for the whole body there: floor under its middle and a hull's half each way along the face)
			Vector2D a = side < 2 ? Vector2D(0, 12) : Vector2D(12, 0);
			if (!floorAt(q) || !floorAt(q + a) || !floorAt(q - a))
				continue;
			float d = (q - from.Make2D()).Length();
			if (d < best)
			{
				best = d;
				bestAt = Vector(q.x, q.y, lo.z + 2.0f);
			}
		}
	}
	// (no spot beside it with floor under a body: out over the pit, not a crate a person goes for)
	if (onFloor && best >= 1e8f)
		*onFloor = false;
	return bestAt;
}

// (cs_bot_ls_ride.cpp, as a ride on the path is begun) Death Race: a ride with death crates on its way (RideWall) - held (-1) while
// they stand, unless this one's gone to open the way by riding into them; else at a clear spot on it (1, *spot from its middle),
// one rider a spot; 0 no such wall
int LsDraceRideSpot(CCSBot *bot, const CNavArea *from, const CNavArea *to, Vector *spot)
{
	using namespace LsDr;
	if (!LsDraceOn() || !bot || bot->m_iTeam != CT || !bot->IsBot())
		return 0;
	int w = -1;
	for (size_t k = 0; k < s_rideWalls.size() && w < 0; k++)
		if (s_rideWalls[k].from == from && s_rideWalls[k].to == to)
			w = int(k);
	if (w < 0)
		return 0;
	RideWall &W = s_rideWalls[w];
	RideWallRefresh(W);
	for (int c : W.walk)
		if (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c))
			return -1;
	int me = bot->entindex();
	Runner &r = s_run[me];
	float now = gpGlobals->time;
	if (W.spots.empty())
	{
		if (W.hasSac && r.sacLink == W.link && now < r.sacrificeUntil)
		{
			*spot = Vector(W.sacSpot.x, W.sacSpot.y, 0.0f);
			r.rideW = w;
			r.rideSpot = -1;
			bot->LsTraceNote(UTIL_VarArgs("drace: rides into the death crates in the way down, at %.0f %.0f on it", W.sacSpot.x, W.sacSpot.y));
			return 1;
		}
		return -1;
	}
	std::vector<char> used(W.spots.size(), 0);
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (c == me || !p || !p->IsAlive() || s_run[c].rideW != w || s_run[c].rideSpot < 0 || size_t(s_run[c].rideSpot) >= used.size() || !LsRideBusy(p))
			continue;
		used[s_run[c].rideSpot] = 1;
	}
	for (size_t k = 0; k < W.spots.size(); k++)
		if (!used[k])
		{
			*spot = Vector(W.spots[k].x, W.spots[k].y, 0.0f);
			r.rideW = w;
			r.rideSpot = int(k);
			bot->LsTraceNote(UTIL_VarArgs("drace: onto the ride at clear spot %d of %d (%.0f %.0f)", int(k), int(W.spots.size()), W.spots[k].x, W.spots[k].y));
			return 1;
		}
	return -1;
}

static bool DraceWalkTo(const Vector &from, const Vector &spot);	// (below: a straight walk with floor all along, none deadly)

int CCSBot::LsDraceRunTick()
{
	int idx = entindex();
	Runner &r = s_run[idx];
	float now = gpGlobals->time;
	int here = Index(m_lastKnownArea ? m_lastKnownArea : AreaAt(pev->origin));
	float myToEnd = here >= 0 ? s_toEnd[here] : -1.0f;

	// (on dry floor past a slime pool's lip where the nav has no area - abo's first pit's far lip is 25 short of its floor's area -
	// the last area known is still the pool's, and the path from it ran the runner back off the lip into the slime it had just
	// jumped: the dry area next to the pool it stands by is where it is)
	// (and out of a pool of water onto its bank the same way - toronto's west bank areas end 7 short of the lip and a body stands on it
	// 9 over the water: the last area known was the pool's floor 160 under the feet, the path from it went back in, and runners out
	// on the lip jumped back in over the next swimmer, P4-P8. LsDraceAreaWet is 1 for slime or an always-on hurt and 2 for lava -
	// this block compared it with CONTENTS_SLIME/LAVA, -4/-5, and never ran)
	if (LsDraceOn() && (pev->flags & FL_ONGROUND) && m_lastKnownArea && !m_currentArea && pev->waterlevel == 0)
	{
		auto pool = [](const CNavArea *A) {
			int aw = LsDraceAreaWet(A);
			if (aw)
				return aw == 2 ? CONTENTS_LAVA : CONTENTS_SLIME;
			return LsDraceWater(*A->GetCenter() + Vector(0, 0, 4.0f)) == CONTENTS_WATER ? CONTENTS_WATER : 0;
		};
		int wetHere = pool(m_lastKnownArea);
		int feetWet = LsDraceWater(Vector(pev->origin.x, pev->origin.y, GetFeetZ() + 2.0f));
		Vector lp;
		m_lastKnownArea->GetClosestPointOnArea(&pev->origin, &lp);
		bool out = wetHere == CONTENTS_WATER ? (feetWet != CONTENTS_WATER && GetFeetZ() > lp.z + 40.0f)
			: (wetHere != 0 && feetWet != CONTENTS_SLIME && feetWet != CONTENTS_LAVA);
		if (out && here >= 0 && size_t(here) < s_out.size())
		{
			CNavArea *best = nullptr;
			float bestD = 64.0f;
			auto consider = [&](CNavArea *B) {
				if (!B || B == m_lastKnownArea || pool(B))
					return;
				Vector cp;
				B->GetClosestPointOnArea(&pev->origin, &cp);
				float d = (cp - pev->origin).Make2D().Length();
				if (d < bestD && Q_fabs(cp.z - GetFeetZ()) < 20.0f)
				{
					bestD = d;
					best = B;
				}
			};
			for (int nb : s_out[here])
				if (nb >= 0 && size_t(nb) < s_areas.size())
					consider(s_areas[nb]);
			// (a pool's floor areas don't link up to its banks - toronto's 383 links only to the floor round it: the dry areas
			// within reach of where it stands, any of them)
			if (!best)
				for (CNavArea *B : s_areas)
				{
					const Extent *eb = B->GetExtent();
					if (eb->lo.x > pev->origin.x + 64.0f || eb->hi.x < pev->origin.x - 64.0f || eb->lo.y > pev->origin.y + 64.0f || eb->hi.y < pev->origin.y - 64.0f)
						continue;
					consider(B);
				}
			if (best)
			{
				if (cv_bot_ls_trace.value > 0.0f && m_lastKnownArea != best)
					LsTraceNote(UTIL_VarArgs("drace: out of the pool on the lip - on area %d, not the pool's %d", best->GetID(), m_lastKnownArea->GetID()));
				bool wasPool = m_lastKnownArea != best;
				m_lastKnownArea = best;
				here = Index(best);
				myToEnd = here >= 0 ? s_toEnd[here] : -1.0f;
				if (wasPool && HasPath() && m_pathIndex < m_pathLength && m_path[m_pathIndex].area && pool(m_path[m_pathIndex].area))
					DestroyPath();
			}
		}
	}

	// (off every area - on a crate, a ledge the nav left out - and the last area known a long way off: the nearest one is where it
	// is. Toronto's runner on the random crate past its last pad still had the third pad as its area, armed for the jump back
	// to it, and stood there backing and stopping the round out)
	// (not part way along a crate link out of it - a hole through a wall of death crates, walked along its own line: simple's hole is
	// 125 long with no area in it, and its runners, made "in" the area past it 19 short of its edge, steered off the hole's line for
	// that area and were held against the hole's side, the queue behind them stuck)
	bool inLink = false;
	if (here >= 0 && size_t(here) < s_crateLinkOut.size())
		for (int k : s_crateLinkOut[here])
		{
			const CrateLink &L = s_crateLinks[k];
			Vector2D ab = (L.b - L.a).Make2D();
			float len = ab.Length();
			if (len < 1.0f)
				continue;
			ab = ab / len;
			Vector2D rel = pev->origin.Make2D() - L.a.Make2D();
			float along = DotProduct(rel, ab), side = Q_fabs(rel.x * ab.y - rel.y * ab.x);
			inLink = inLink || (along > -8.0f && along < len + 8.0f && side < 40.0f);
		}
	if ((pev->flags & FL_ONGROUND) && m_lastKnownArea && !m_currentArea && now - r.jumpedAt > 1.0f && !inLink)
	{
		Vector cp;
		m_lastKnownArea->GetClosestPointOnArea(&pev->origin, &cp);
		if ((cp - pev->origin).Make2D().IsLengthGreaterThan(80.0f) || Q_fabs(cp.z - GetFeetZ()) > 60.0f)
		{
			CNavArea *nearA = TheNavAreaGrid.GetNearestNavArea(&pev->origin, true);
			// (Death Race: the nearest area at the feet' height - over a pool's lip the nearest by the grid was the pool's floor 160 under,
			// refused, and toronto's runners out on its west lip kept the east bank, 300 back, as theirs: the path from there went back
			// into the water, P9)
			if (LsDraceOn())
			{
				Vector np;
				if (nearA)
					nearA->GetClosestPointOnArea(&pev->origin, &np);
				if (!nearA || !(np - pev->origin).Make2D().IsLengthLessThan(64.0f) || Q_fabs(np.z - GetFeetZ()) >= 40.0f)
				{
					float bestD = 48.0f;
					for (CNavArea *B : s_areas)
					{
						const Extent *eb = B->GetExtent();
						if (eb->lo.x > pev->origin.x + 48.0f || eb->hi.x < pev->origin.x - 48.0f || eb->lo.y > pev->origin.y + 48.0f || eb->hi.y < pev->origin.y - 48.0f)
							continue;
						Vector cp;
						B->GetClosestPointOnArea(&pev->origin, &cp);
						float d = (cp - pev->origin).Make2D().Length();
						int bi = Index(B);
						if (d < bestD && Q_fabs(cp.z - GetFeetZ()) < 20.0f && bi >= 0 && size_t(bi) < s_deadly.size() && !s_deadly[bi])
						{
							bestD = d;
							nearA = B;
						}
					}
				}
			}
			if (nearA && nearA != m_lastKnownArea)
			{
				Vector np;
				nearA->GetClosestPointOnArea(&pev->origin, &np);
				if ((np - pev->origin).Make2D().IsLengthLessThan(64.0f) && Q_fabs(np.z - GetFeetZ()) < 40.0f)
				{
					m_lastKnownArea = nearA;
					here = Index(nearA);
					myToEnd = here >= 0 ? s_toEnd[here] : -1.0f;
					DestroyPath();
					r.gapArmed = false;
				}
			}
		}
	}

	// (up again once through a low hole)
	if (r.holeDuckUntil > 0.0f && now > r.holeDuckUntil)
	{
		r.holeDuckUntil = 0.0f;
		StandUp();
	}

	// a leap through a godmode crate (GodLeap): along the floor to its edge, at the crate with a jump, through it, the godmode
	// on, down through the death crates under it onto the floor there - broken first if it's one that breaks
	{
		int gl = -1;
		if (r.godLeap >= 0 && size_t(r.godLeap) < s_godLeaps.size() && now - r.godLeapAt < 14.0f)
			gl = r.godLeap;
		else
			r.godLeap = -1;
		if (gl < 0 && HasPath())
			for (int k = Q_max(1, m_pathIndex - 1); k < m_pathLength && k <= m_pathIndex + 2 && gl < 0; k++)
				gl = GodLeapOf(Index(m_path[k - 1].area), Index(m_path[k].area));
		// (Death Race: a leap anywhere on the path whose takeoff it stands by - a runner out on calle's plank past the takeoff has its path
		// index past the leap's step: the path tick steered it "on to the leap" and nothing here took it, eight runners a round stood on the
		// plank for minutes, b151)
		if (gl < 0 && HasPath() && LsDraceOn())
			for (int k = 1; k < m_pathLength && gl < 0; k++)
			{
				int g2 = GodLeapOf(Index(m_path[k - 1].area), Index(m_path[k].area));
				if (g2 >= 0 && (s_godLeaps[g2].takeoff - pev->origin).Make2D().IsLengthLessThan(300.0f) && Q_fabs(GetFeetZ() - s_godLeaps[g2].takeoff.z) < 40.0f)
					gl = g2;
			}
		if (gl >= 0)
		{
			const GodLeap &G = s_godLeaps[gl];
			// (one at a time: the godmode crate is one crate, and its edge a plank a body wide - calle's ten runners all went out on
			// its plank, the first wanted to back off for a run with nine behind it, and nobody moved the round long, b106-b109. The one
			// nearest the edge on its floor has it; the others wait off that floor till it's gone or given up)
			if (r.godLeap < 0 && GodLeapLive(G))
			{
				bool onFloor = Q_fabs(GetFeetZ() - G.takeoff.z) < 40.0f && (G.takeoff - pev->origin).Make2D().IsLengthLessThan(300.0f) && pev->movetype != MOVETYPE_FLY;
				int holder = -1;
				// (nearest the edge: furthest along toward it, not nearest the takeoff point - on calle's plank, a body wide, one past the
				// takeoff stood in front of the holder at it, each waiting on the other for minutes, b140)
				Vector2D ldir = (G.aim - G.takeoff).Make2D();
				ldir = ldir.IsLengthGreaterThan(1.0f) ? ldir.Normalize() : Vector2D(1, 0);
				float myD = -DotProduct(pev->origin.Make2D() - G.takeoff.Make2D(), ldir);
				for (int c = 1; c <= gpGlobals->maxClients; c++)
				{
					if (c == idx)
						continue;
					CBasePlayer *p = UTIL_PlayerByIndex(c);
					if (!p || !p->IsAlive() || p->m_iTeam != CT)
						continue;
					const Runner &o = s_run[c];
					if ((o.leapClaim == gl && now - o.leapClaimAt < 2.0f) || (o.godLeap == gl && now - o.godLeapAt < 3.0f))
					{
						// (a holder further from the edge than me on its floor, with me on it too, gives way: it may be stuck behind)
						// (one in the air on its leap holds it, however far out it is - calle's second runner leapt as the first flew, b115)
						float od = -DotProduct(p->pev->origin.Make2D() - G.takeoff.Make2D(), ldir);
						bool flying = o.godLeap == gl && now - o.godLeapAt < 3.0f;
						if (flying || !(onFloor && myD + 40.0f < od))
							holder = c;
					}
				}
				// (a holder that gets nowhere near the takeoff gives it up: calle's runner wedged under the plank's south end, its feet at the
				// plank's height, held it for five minutes while six others waited, C158, b159)
				if (r.leapClaim == gl && now - r.leapClaimAt < 2.0f && now - r.leapClaimSince > 8.0f && (G.takeoff - pev->origin).Make2D().IsLengthGreaterThan(60.0f))
				{
					r.leapClaim = -1;
					r.leapClaimBanUntil = now + 12.0f;
				}
				if (holder < 0 && onFloor && now >= r.leapClaimBanUntil)
				{
					if (r.leapClaim != gl || now - r.leapClaimAt > 2.0f)
						r.leapClaimSince = now;
					r.leapClaim = gl;
					r.leapClaimAt = now;
				}
				else if (holder >= 0)
				{
					if (r.leapClaim == gl)
						r.leapClaim = -1;
					// (off its floor: wait where it is, out of the way; on it already: back off the way it came)
					r.holdUntil = now + 0.3f;
					r.holdLook = G.aim;
					r.moveState = -1.0f;
					if (onFloor)
					{
						Vector2D dir = (G.aim - G.takeoff).Make2D();
						dir = dir.IsLengthGreaterThan(1.0f) ? dir.Normalize() : Vector2D(1, 0);
						// (well back from the edge, out of the run-up: the leaper needs 30 to get to a run)
						float back = DotProduct(pev->origin.Make2D() - G.takeoff.Make2D(), dir);
						if (back > -150.0f)
						{
							r.holdUntil = 0.0f;
							LsSteer(Vector(pev->origin.x - dir.x * 60.0f, pev->origin.y - dir.y * 60.0f, pev->origin.z));
						}
					}
					LsDraceHeld(idx);
					LsWhy("drace: waits for the godmode crate's leap ahead");
					return 1;
				}
			}
			// (its own keys at the edge and in the air: no gap of the path's armed, no edge guard holding it back from the edge it runs
			// off on purpose, no filter letting go of its jump over the crates - calle's leaps came down where they left from, b83)
			auto leapKeys = [&]() {
				r.leapCtlUntil = now + 0.3f;
				r.leapHold = false;
				r.brakeUntil = 0.0f;
				r.gapArmed = false;
				r.hopSpeed = 0.0f;
				r.slimeJump = false;
			};
			bool god = LsDraceGodLeft(this) > 0.5f;
			bool ground = (pev->flags & FL_ONGROUND) != 0;
			float feet = GetFeetZ();
			const BreakFloor *bf = G.floor >= 0 && size_t(G.floor) < s_breakFloors.size() ? &s_breakFloors[G.floor] : nullptr;
			CBaseEntity *pF = bf ? (CBaseEntity *)bf->ent : nullptr;
			bool floorLive = pF && pF->pev->solid != SOLID_NOT && pF->pev->health > 0.0f;
			if (r.godLeap >= 0)
			{
				leapKeys();
				if (!ground)
				{
					// (in the air: at the crate till the godmode's on, then down onto where it lands)
					Vector aim = god && !G.drop ? Vector(G.land.x, G.land.y, pev->origin.z) : G.aim;
					LsSteer(Vector(aim.x, aim.y, pev->origin.z));
					// (the push the world's way in the air too, and the eyes kept on where it goes: steered by keys set at a think and
					// turned with a view swinging to a peek, calle's leapers pushed back against their own run and fell short, b106)
					Vector2D to = (aim - pev->origin).Make2D();
					r.leapDir = to.IsLengthGreaterThan(1.0f) ? to.Normalize() : (G.aim - G.takeoff).Make2D().Normalize();
					if (G.drop || !god)
						r.leapDir = GodLeapAirWish(G, pev->origin, pev->velocity, (pev->gravity > 0.0f ? pev->gravity : 1.0f) * (g_psv_gravity ? g_psv_gravity->value : 800.0f));
					r.leapDirUntil = now + 0.2f;
					SetLookAt("Loner-Strike: the godmode crate", god || G.drop ? &G.land : &G.aim, PRIORITY_HIGH, 0.3f);
					LsWhy(G.drop ? "drace: drops through the hole" : god ? "drace: down through the death crates, godmode on" : "drace: leaps at the godmode crate");
					return 1;
				}
				// (down at the floor that breaks, or beside it among the crates: onto it and broken - calle's runner came down a few
				// units off the hatch, on the deck by it)
				Vector bc = bf ? (bf->lo + bf->hi) * 0.5f : Vector(0, 0, 0);
				if (!G.drop && floorLive && feet > bf->hi.z - 12.0f && feet < bf->hi.z + 20.0f && (pev->origin - bc).Make2D().IsLengthLessThan(150.0f))
				{
					r.godLeapAt = Q_max(r.godLeapAt, now - 10.0f);	// (as long as the floor takes, up to a few seconds past the godmode)
					// (held on it by the world's keys: onto its middle, then still - the stock wiggle and view-turned keys walked calle's
					// runner off the hatch and out through the crates while it knifed, b114)
					Vector2D toC = (bc - pev->origin).Make2D();
					r.leapDir = toC.IsLengthGreaterThan(14.0f) ? toC.Normalize() : Vector2D(0, 0);
					r.leapDirUntil = now + 0.2f;
					r.leapHold = true;
					LsDraceBreakFloor(bf->lo, bf->hi);
					return 1;
				}
				if (feet < G.land.z + 40.0f || (feet > G.takeoff.z - 30.0f && now - r.godLeapAt > 1.0f) || now - r.godLeapAt > 12.0f)
				{
					// (down - on the floor under it, or back on the edge it left from, missed: the course on from there)
					LsTraceNote(UTIL_VarArgs("drace: leap through the godmode crate done, %s, feet %.0f", god ? "godmode on" : "no godmode", feet));
					r.godLeap = -1;
					r.moveState = -1.0f;
				}
				else
					return 1;
			}
			else if (!ground && !god && GodLeapLive(G) && (G.takeoff - pev->origin).Make2D().IsLengthLessThan(120.0f) && feet > G.land.z + 40.0f
				&& pev->movetype != MOVETYPE_FLY && now - r.ladderOffAt > 1.0f
				&& DotProduct(pev->velocity.Make2D(), (G.aim - G.takeoff).Make2D().Normalize()) > 100.0f
				&& DotProduct(pev->origin.Make2D() - G.takeoff.Make2D(), (G.aim - G.takeoff).Make2D().Normalize()) > -16.0f
				&& r.leapWalkOk && now - r.leapLookAt < 0.3f)
			{
				// (only off the edge itself, going the crate's way - not hopping off the ladder's top 100 short of it: calle's runners came up
				// its ladder, were read as leaping, came down on the plank and the leap was over, b105)
				// (off the edge at a run, on the way to the crate: in the air for it - only where the run off the edge was read as making it:
				// slid off the plank's end at a run, calle's followers were steered as leapers into the crates under it, b118)
				leapKeys();
				r.godLeap = gl;
				r.godLeapAt = now;
				LsTraceNote(UTIL_VarArgs("drace: off the edge for the godmode crate at %.0f %.0f %.0f, %.0f u/s", pev->origin.x, pev->origin.y, feet, pev->velocity.Length2D()));
				LsSteer(G.aim);
				return 1;
			}
			else if (ground && !god && GodLeapLive(G) && Q_fabs(feet - G.takeoff.z) < 40.0f)
			{
				Vector2D toT = (G.takeoff - pev->origin).Make2D(), dir = (G.aim - G.takeoff).Make2D();
				float dl = dir.Length();
				dir = dl > 1.0f ? dir / dl : Vector2D(1, 0);
				float tl = toT.Length();
				if (tl < 260.0f)
				{
					leapKeys();
					Run();
					r.holdUntil = 0.0f;
					Vector2D v = pev->velocity.Make2D();
					float along = DotProduct(pev->origin.Make2D() - G.takeoff.Make2D(), dir);
					// (where a jump from here goes, at this pace the crate's way, and where running on off the edge goes: a body's
					// flight traced - into the godmode crate, not onto a death crate, not down on the floor short of it)
					const float airAcc = CVAR_GET_FLOAT("sv_airaccelerate");
					int arcWhy = 0;
					Vector arcEnd;
					std::vector<Vector> *arcLog = nullptr;
					auto arc = [&](bool jump) {
						float sp = Q_max(v.Length(), 150.0f);
						// (from the way it really runs - along calle's rail, not already at the aim - and a command on, when the jump goes)
						Vector2D vd = v.IsLengthGreaterThan(50.0f) ? v.Normalize() : dir;
						Vector pos = pev->origin + Vector(vd.x * sp, vd.y * sp, 0.0f) * 0.034f, vel(vd.x * sp, vd.y * sp, jump ? 268.0f : 0.0f);
						{
							TraceResult t0;
							UTIL_TraceHull(pev->origin, pos, ignore_monsters, human_hull, ENT(pev), &t0);
							pos = t0.vecEndPos;
						}
						float g = (pev->gravity > 0.0f ? pev->gravity : 1.0f) * (g_psv_gravity ? g_psv_gravity->value : 800.0f);
						bool air = jump;
						for (int k = 0; k < 64; k++)
						{
							const float dt = 0.025f;
							if (!air)
							{
								float gz;
								Vector gn;
								if (!GroundBelow(pos, HalfHumanHeight + 3.0f, &gz, &gn))
									air = true;
							}
							// (in the air the keys push at the crate, as the leap's own air keys do: the move's air acceleration - its 30 a
							// command cap - turns a run along the plank's rail out to the crate once the feet clear the rail)
							if (air)
							{
								Vector2D wd = GodLeapAirWish(G, pos, vel, g);
								if (wd.IsLengthGreaterThan(0.5f))
								{
									float aa = airAcc;
									float add = 30.0f - (vel.x * wd.x + vel.y * wd.y);
									float acc = Q_min(add, aa * 250.0f * dt);
									if (acc > 0.0f)
									{
										vel.x += wd.x * acc;
										vel.y += wd.y * acc;
									}
								}
							}
							Vector next = pos + vel * dt;
							if (air)
								vel.z -= g * dt;
							TraceResult tr;
							UTIL_TraceHull(pos, next, ignore_monsters, human_hull, ENT(pev), &tr);
							// (a drop's flight with 8 to spare under it: a real one ran 5-10 lower than the traced one and came down on the plank's rail, b156)
							if (G.drop && air && tr.flFraction >= 1.0f && !tr.fStartSolid)
							{
								TraceResult tl;
								UTIL_TraceHull(pos - Vector(0, 0, 8.0f), next - Vector(0, 0, 8.0f), ignore_monsters, human_hull, ENT(pev), &tl);
								if (!tl.fStartSolid && tl.flFraction < 1.0f && tl.vecPlaneNormal.z > 0.7f && (!bf || next.z - HalfHumanHeight > bf->hi.z + 4.0f))
									{ arcWhy = 8; arcEnd = pos; return false; }
							}
							if (tr.fStartSolid)
								{ arcWhy = 1; arcEnd = pos; return false; }
							if (tr.flFraction < 1.0f)
							{
								int hit = tr.pHit ? LsDraceCrateOf(tr.pHit) : -1;
								if (!G.drop && hit == G.crate)
									return true;
								if (air && vel.z < 0.0f && tr.vecPlaneNormal.z > 0.7f && hit < 0)
									{ arcWhy = 2; arcEnd = pos; return false; }	// (down on a floor short of it)
								if (hit >= 0 && LsDraceCrateKind(hit) == LSC_DEATH)
									{ arcWhy = 3; arcEnd = pos; return false; }
								// (a wall or a curb: slid along, as the move does - calle's plank has a rail along its side, and a jump
								// beside it slides along it till the feet are over it; read as a stop, no jump was ever good from the plank)
								if (hit < 0 && Q_fabs(tr.vecPlaneNormal.z) < 0.7f && k < 63)
								{
									// (the rest of this step's move along the wall, as the move's own bump does - not a stop for the step: a
									// jump beside calle's rail read as stuck there till it came down on the plank, b119)
									Vector rem = next - tr.vecEndPos;
									float into = DotProduct(vel, tr.vecPlaneNormal);
									if (into < 0.0f)
										vel = vel - tr.vecPlaneNormal * into;
									float rin = DotProduct(rem, tr.vecPlaneNormal);
									if (rin < 0.0f)
										rem = rem - tr.vecPlaneNormal * rin;
									pos = tr.vecEndPos;
									TraceResult t2;
									UTIL_TraceHull(pos, pos + rem, ignore_monsters, human_hull, ENT(pev), &t2);
									if (!t2.fStartSolid)
									{
										int hit2 = t2.pHit ? LsDraceCrateOf(t2.pHit) : -1;
										if (t2.flFraction < 1.0f && !G.drop && hit2 == G.crate)
											return true;
										if (t2.flFraction < 1.0f && hit2 >= 0 && LsDraceCrateKind(hit2) == LSC_DEATH)
											{ arcWhy = 7; arcEnd = t2.vecEndPos; return false; }
										pos = t2.vecEndPos;
									}
									if (vel.Make2D().IsLengthLessThan(30.0f) && vel.z <= 0.0f)
										{ arcWhy = 4; arcEnd = pos; return false; }
									continue;
								}
								if (air && tr.vecPlaneNormal.z < -0.7f && vel.z > 0.0f)
								{
									pos = tr.vecEndPos;
									vel.z = 0.0f;	// (head on a ceiling)
									continue;
								}
								if (!air)
								{
									pos = tr.vecEndPos;
									continue;
								}
								{ arcWhy = 5; arcEnd = pos; return false; }
							}
							pos = next;
							if (arcLog)
								arcLog->push_back(pos);
							// (a drop: down past the broken floor's underside inside its hole, touching nothing on the way - through)
							if (G.drop && bf && pos.z - HalfHumanHeight < bf->lo.z - 2.0f && pos.x > bf->lo.x + 15.0f && pos.x < bf->hi.x - 15.0f
								&& pos.y > bf->lo.y + 15.0f && pos.y < bf->hi.y - 15.0f)
								return true;
						}
						{ arcWhy = 6; arcEnd = pos; return false; }
					};
					bool going = v.IsLengthGreaterThan(150.0f) && DotProduct(v.Normalize(), dir) > 0.8f;
					// (a drop from near the edge only: from 50-100 back on calle's plank the flight ran long and low over the plank's rail, came down
					// on the rail's end and slid off onto the crate ring - five deaths in C155, b156)
					bool nearEdge = !G.drop || DotProduct(pev->origin.Make2D() - G.takeoff.Make2D(), dir) > -24.0f;
					if (going && nearEdge && now >= r.leapLookAt && (G.takeoff - pev->origin).Make2D().IsLengthLessThan(140.0f))
					{
						r.leapLookAt = now + 0.05f;
						// (good at this pace and at a little less: the jump goes a command later, and a run loses a little at the lip)
						float vFull = v.Length();
						bool good = arc(true);
						if (good)
						{
							Vector2D vKeep = v;
							v = v * 0.9f;
							good = vFull * 0.9f < 150.0f ? false : arc(true);
							v = vKeep;
						}
						if (good)
						{
							r.climbJumpAt = now;
							r.godLeap = gl;
							r.godLeapAt = now;
							// (the jump's own command pushes on along the run - not the run-up's back-pedal still held from its step back: on that
							// command calle's leapers lost half their pace, 192 -> 91, and came down short on the crates under the hole, b143)
							r.stepUntil = 0.0f;
							r.leapDir = v.IsLengthGreaterThan(50.0f) ? v.Normalize() : dir;
							r.leapDirUntil = now + 0.15f;
							LsSteer(G.aim);
							LsTraceNote(UTIL_VarArgs("drace: leaps at the godmode crate from %.0f %.0f %.0f, %.0f u/s", pev->origin.x, pev->origin.y, feet, v.Length()));
							if (cv_bot_ls_trace.value > 1.0f)
							{
								std::vector<Vector> pts;
								arcLog = &pts;
								arc(true);
								arcLog = nullptr;
								char buf[480];
								int n = 0;
								n += Q_snprintf(buf + n, sizeof(buf) - n, "drace: the flight it was judged by (25 ms steps):");
								for (size_t q = 0; q < pts.size() && n < 440; q += 4)
									n += Q_snprintf(buf + n, sizeof(buf) - n, " %.0f %.0f %.0f;", pts[q].x, pts[q].y, pts[q].z);
								LsTraceNote(buf);
							}
							LsWhy("drace: leaps at the godmode crate");
							return 1;
						}
						if (cv_bot_ls_trace.value > 1.0f && now - r.leapNoteAt > 0.5f)
						{
							r.leapNoteAt = now;
							LsTraceNote(UTIL_VarArgs("drace: no leap from %.0f %.0f at %.0f u/s - flight stops (%d) at %.0f %.0f %.0f", pev->origin.x, pev->origin.y, v.Length(), arcWhy, arcEnd.x, arcEnd.y, arcEnd.z));
						}
						r.leapWalkOk = arc(false);
					}
					// (short of the takeoff: on to it; past it with neither a jump nor a run off the edge making it: back for
					// another run at it)
					// (at the edge: the floor ahead the crate's way runs out within a stride - the takeoff point is only the nearest edge to the
					// crate; calle's plank runs on 50 past it, and a runner stopped there with others behind backed off into them all round, b116)
					float floorAhead = 0.0f;
					for (float t = 8.0f; t <= 96.0f; t += 8.0f)
					{
						Vector q(pev->origin.x + dir.x * t, pev->origin.y + dir.y * t, pev->origin.z);
						float gz;
						Vector gn;
						if (!GroundBelow(q, HalfHumanHeight + StepHeight, &gz, &gn) || gz < feet - StepHeight)
							break;
						floorAhead = t;
					}
					// (with room to stop: a think's run and the stop itself - at 250 calle's runners read the edge 3 short of it and slid off)
					float vsp = v.Length();
					bool atEdge = along > -6.0f && floorAhead < 24.0f + vsp * 0.15f + vsp * vsp / 4000.0f;
					// (eyes on the crate the whole time, the push the world's way: back-pedalled for the run, then straight in - turning
					// round twice on calle's plank, runners came to its end at 200 at most, and the flight never reached the crate, b98)
					SetLookAt("Loner-Strike: the godmode crate", &G.aim, PRIORITY_HIGH, 0.3f);
					if (tl > 24.0f && along < -6.0f && now >= r.stepUntil)
					{
						LsSteer(Vector(G.takeoff.x + dir.x * 12.0f, G.takeoff.y + dir.y * 12.0f, pev->origin.z));
						Vector2D in = (Vector2D(G.takeoff.x + dir.x * 12.0f, G.takeoff.y + dir.y * 12.0f) - pev->origin.Make2D());
						r.leapDir = in.IsLengthGreaterThan(1.0f) ? in.Normalize() : dir;
						r.leapDirUntil = now + 0.2f;
					}
					else if (now < r.stepUntil)
					{
						LsSteer(r.stepTo);
						Vector2D back = (r.stepTo - pev->origin).Make2D();
						r.leapDir = back.IsLengthGreaterThan(1.0f) ? back.Normalize() : -dir;
						r.leapDirUntil = now + 0.2f;
					}
					else if (atEdge && !(going && r.leapWalkOk))
					{
						r.stepTo = Vector(G.takeoff.x - dir.x * 60.0f, G.takeoff.y - dir.y * 60.0f, pev->origin.z);	// (a run-up's room: 250 is reached in 30)
						r.stepUntil = now + 0.7f;
						LsSteer(r.stepTo);
						if (cv_bot_ls_trace.value > 0.0f && now - r.leapNoteAt > 2.0f)
						{
							r.leapNoteAt = now;
							LsTraceNote(UTIL_VarArgs("drace: back for a run at the godmode crate, %.0f u/s, along %.0f", v.Length(), along));
						}
					}
					else
					{
						LsSteer(G.aim);
						r.leapDir = dir;
						r.leapDirUntil = now + 0.2f;
					}
					LsWhy("drace: to the edge for the godmode crate");
					return 1;
				}
			}
		}
	}

	// in deep water with a way down through a hole in its floor, and not on it: swum to over the hole, then down. abo's runners
	// who fell in off the ledge (not the dive's own way in) had the ledge, 100 over the water, as their area and swam at the
	// pool's wall under it for the round)
	if (pev->waterlevel >= 2)
	{
		int pick = -1;
		float pickD = 1e9f;
		float meToEnd = DraceToEnd(this);
		for (size_t k = 0; k < s_squeezes.size(); k++)
		{
			const Squeeze &q = s_squeezes[k];
			if (!q.dive || q.pts.size() < 4 || q.to < 0 || size_t(q.to) >= s_toEnd.size() || s_toEnd[q.to] < 0.0f)
				continue;
			if (meToEnd >= 0.0f && s_toEnd[q.to] > meToEnd + 100.0f)
				continue;
			float dz = pev->origin.z - q.pts[2].z, d = (pev->origin - q.pts[2]).Make2D().Length();
			if (dz > 80.0f || dz < -200.0f || d > 700.0f || d >= pickD)
				continue;
			// (the same water: nothing solid between at the surface - unless already over the hole on its way down: abo's hole is a well
			// between four crates on the pool's floor, and a diver sunk to their tops met them on this trace, lost the dive, swam up for
			// air and started again, one runner the whole round, X11)
			bool overIt = d < 40.0f && int(k) == r.sqLink && now - r.poolDiveAt < 1.0f;
			TraceResult wt;
			UTIL_TraceHull(pev->origin, Vector(q.pts[2].x, q.pts[2].y, pev->origin.z), ignore_monsters, head_hull, ENT(pev), &wt);
			if (!overIt && (wt.fStartSolid || wt.flFraction < 1.0f))
				continue;
			pick = int(k);
			pickD = d;
		}
		if (pick >= 0)
		{
			const Squeeze &q = s_squeezes[pick];
			r.sqLink = pick;
			r.poolDiveAt = now;
			r.sqAt = pickD < 20.0f ? 3 : 2;
			r.gapArmed = true;
			r.tele = true;
			r.hopSpeed = 120.0f;
			r.climb = false;
			r.armedAt = now;
			r.jumpedAt = -9.0f;
			r.landing = q.pts[r.sqAt];
			r.holdLook = q.pts[3];
			LsSteer(r.landing);
			// (eyes level on where it swims: in water the forward key goes the way the eyes point, up and down too - looking up at
			// the ledge or down the hole, abo's swimmers went sideways into the pool's wall)
			// (down and across at once: the eyes on a spot over the hole a body's height under the water, then down the hole - at the
			// surface the swimmers bobbed and slid along the wall)
			{
				Vector lk = r.sqAt < 3 ? Vector(q.pts[2].x, q.pts[2].y, Q_max(q.pts[3].z, q.pts[2].z - 80.0f)) : q.pts[3];
				SetLookAt("Loner-Strike: drace swim", &lk, PRIORITY_HIGH, 0.3f);
				r.landing = lk;
			}
			LsWhy(r.sqAt >= 3 ? "drace: dives for the hole" : "drace: swims for the hole");
			return 1;
		}
	}
	// in slime or lava: out of it at a run, on along the course - no waiting, no crate, no fight. abo's toxic pools
	// burn a hundred a second; runners that landed in one stood about in it and every one of them died
	{
		// (the feet where they are - tucked on a jump they're 18 up: read as the standing hull's, a runner tucked over abo's pit
		// "was in the slime" late in its flight, the jump was let go, the feet came down onto the far lip and it fell)
		float feetNow = pev->origin.z - ((pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
		int wet = LsDraceWater(Vector(pev->origin.x, pev->origin.y, feetNow + 2.0f));
		bool onJump = !(pev->flags & FL_ONGROUND) && r.gapArmed && now - r.jumpedAt < 1.5f;
		if ((wet == CONTENTS_SLIME || wet == CONTENTS_LAVA) && !onJump && HasPath() && m_pathIndex < m_pathLength)
		{
			// (to the nearest bit of the first dry floor on the way - not that floor's portal point, which on abo's pool
			// is along the far edge, a long wade sideways)
			Vector to = m_path[m_pathIndex].pos;
			// (the way on is the dry floor next to the pool furthest along the course - not a path still starting from the
			// floor it jumped from: abo's runners landed near the far side and waded back to the near one)
			CNavArea *pool = AreaAt(pev->origin);
			int ip = Index(pool);
			int bestDry = -1;
			if (ip >= 0 && size_t(ip) < s_out.size())
				for (int nb : s_out[ip])
				{
					if (nb < 0 || size_t(nb) >= s_areas.size() || s_toEnd[nb] < 0.0f)
						continue;
					int w = LsDraceWater(*s_areas[nb]->GetCenter() + Vector(0, 0, 4.0f));
					if (w == CONTENTS_SLIME || w == CONTENTS_LAVA)
						continue;
					if (bestDry < 0 || s_toEnd[nb] < s_toEnd[bestDry])
						bestDry = nb;
				}
			if (bestDry >= 0 && (s_toEnd[ip] < 0.0f || s_toEnd[bestDry] < s_toEnd[ip]))
			{
				CNavArea *K = s_areas[bestDry];
				K->GetClosestPointOnArea(&pev->origin, &to);
				Vector2D in = (*K->GetCenter() - to).Make2D();
				if (in.IsLengthGreaterThan(1.0f))
					to = to + Vector(in.x, in.y, 0.0f).Normalize() * 24.0f;
			}
			else
			for (int k = m_pathIndex; k < m_pathLength && k <= m_pathIndex + 4; k++)
			{
				to = m_path[k].pos;
				CNavArea *K = m_path[k].area;
				int w = K ? LsDraceWater(*K->GetCenter() + Vector(0, 0, 4.0f)) : LsDraceWater(to + Vector(0, 0, 2.0f));
				if (w != CONTENTS_SLIME && w != CONTENTS_LAVA)
				{
					if (K)
					{
						K->GetClosestPointOnArea(&pev->origin, &to);
						Vector2D in = (*K->GetCenter() - to).Make2D();
						if (in.IsLengthGreaterThan(1.0f))
							to = to + Vector(in.x, in.y, 0.0f).Normalize() * 24.0f;	// (onto it, past its lip)
					}
					break;
				}
			}
			r.holdUntil = 0.0f;
			r.crateGoal = -1;
			r.gapArmed = false;	// (no jump armed from before: the climb out is below, at the lip)
			Run();
			LsSteer(to);
			// (and out of the pit it's in: abo's pools are 48 below the floor round them - a duck-jump onto the edge
			// ahead, hop after hop till it's up)
			// (a run to the edge, then a duck-jump up it - hopping all the way, crouched between hops, crawled: abo's
			// runners made 80 a second through the pool and burned)
			bool atLip = (to - pev->origin).Make2D().IsLengthLessThan(96.0f) && to.z > GetFeetZ() + StepHeight;
			if (pev->flags & FL_ONGROUND)
			{
				if (IsCrouching())
					StandUp();
				if (atLip)
					Jump(MUST_JUMP);
			}
			else if (atLip && pev->velocity.z < 150.0f)
				Crouch();
			LsWhy("drace: out of the slime");
			return 1;
		}
		// slime or lava next on the way, from dry floor: a running jump over it from its edge, as far as it carries - the
		// rest waded out of at a run (above). abo's first pool is 224 across, 48 down: walked into, nobody lived
		bool crateRun = r.crateGoal >= 0 && r.crateGoal < LsDraceCrateCount() && LsDraceCrateLive(r.crateGoal) && now < r.crateUntil;
		// (a gate still shut near: the gate's own wait and its button first - underground's start floor is a door over
		// the drop, and the slime under the landing read as the next step held them on it)
		for (size_t g = 0; g < s_gates.size() && !crateRun; g++)
			if (GateShut(s_gates[g]) && (pev->origin - s_gates[g].mid).IsLengthLessThan(900.0f))
				crateRun = true;
		// (armed for the slime a moment ago: kept so till it jumps - a step down the ramp to abo's pit off the ground, the
		// next area read, and the nav's own gap code took it over: a stock jump at the wrong pace into the slime)
		if (now < r.slimeArmedUntil && r.gapArmed && !r.tele && !(wet == CONTENTS_SLIME || wet == CONTENTS_LAVA) && now - r.jumpedAt > 0.5f)
		{
			// (and the drive's arming kept fresh: it lets go of a jump not armed in the last 0.35 s, and this branch doesn't arm -
			// the runner was unarmed for a think on its way to the lip and ran off it unjumped)
			r.armedAt = now;
			LsSteer(r.landing);
			LsWhy("drace: on for the slime jump");
			return 1;
		}
		// (with a godmode crate's seconds on, slime and lava are nothing: waded through on the course, no jump - abo's lower
		// pools are laid out for that, a godmode crate before each)
		bool godWade = LsDraceGodLeft(this) > 2.5f;
		if (!crateRun && !godWade && !(wet == CONTENTS_SLIME || wet == CONTENTS_LAVA) && HasPath() && m_pathIndex < m_pathLength && m_lastKnownArea
			&& (pev->flags & FL_ONGROUND))
		{
			// (the first wet area a few steps on, not only the next: abo's pit is reached down a ramp whose areas' middles
			// are just above the slime's top - the next area never read wet, and runners walked down the ramp into it)
			CNavArea *N = nullptr, *P = m_lastKnownArea;
			int kN = -1;
			for (int k = m_pathIndex; k < m_pathLength && k <= m_pathIndex + 3; k++)
			{
				CNavArea *A = m_path[k].area;
				if (!A || A == m_lastKnownArea)
					continue;
				int wA = LsDraceWater(*A->GetCenter() + Vector(0, 0, 4.0f));
				if (wA == CONTENTS_SLIME || wA == CONTENTS_LAVA)
				{
					N = A;
					kN = k;
					break;
				}
				if ((*A->GetCenter() - pev->origin).Make2D().IsLengthGreaterThan(400.0f))
					break;
				P = A;
			}
			// (not where the way over it is a lane - abo's second pool is crossed on its two diagonal beams: runners on a beam had the slime
			// "ahead" and jumped off it into the slime at a walk, X5)
			if (N && P && LsDrLaneLink(P, N))
				N = nullptr;
			if (N && P && r.sqLink >= 0 && size_t(r.sqLink) < s_squeezes.size() && s_squeezes[r.sqLink].beam && now - r.armedAt < 0.5f)
				N = nullptr;
			if (N && P)
			{
				Vector far = *N->GetCenter();
				for (int k = kN; k < m_pathLength && k <= kN + 6; k++)
				{
					far = m_path[k].pos;
					int w = LsDraceWater(far + Vector(0, 0, 2.0f));
					if (w != CONTENTS_SLIME && w != CONTENTS_LAVA)
						break;
				}
				Vector takeoff;
				P->GetClosestPointOnArea(N->GetCenter(), &takeoff);
				Vector2D d = (far - takeoff).Make2D();
				float len = d.Length();
				if (len > 1.0f)
				{
					d = d / len;
					// (the shortest way across, not the line to the path's next point: abo's first pit runs north-south and the far
					// area's middle lies up the pit, so runners jumped 14-24 degrees off square - a tenth of the jump gone - and came
					// down short in the slime at its far wall, 4-6 a round. Turned up to 50 degrees either way, the line whose wet
					// stretch is shortest, landing on dry floor as high as the takeoff)
					{
						auto crossing = [&](const Vector2D &dd, float *dryAt, Vector *dryPt) {
							float wetAt = -1.0f;
							for (float a = 0.0f; a <= 480.0f; a += 4.0f)
							{
								Vector q(takeoff.x + dd.x * a, takeoff.y + dd.y * a, takeoff.z);
								float gz;
								Vector gn;
								if (!GroundBelow(q + Vector(0, 0, 40.0f), 200.0f, &gz, &gn))
									continue;
								int w = LsDraceWater(Vector(q.x, q.y, gz + 2.0f));
								bool wetHere = w == CONTENTS_SLIME || w == CONTENTS_LAVA;
								if (wetHere && wetAt < 0.0f)
								{
									if (a > 220.0f)
										return -1.0f;
									wetAt = a;
								}
								else if (!wetHere && wetAt >= 0.0f && gz > takeoff.z - StepHeight && gn.z >= 0.7f)
								{
									*dryAt = a;
									*dryPt = Vector(q.x, q.y, gz);
									return a - wetAt;
								}
							}
							return -1.0f;
						};
						float dry0 = 0.0f;
						Vector pt0;
						float best = crossing(d, &dry0, &pt0);
						Vector2D bestD = d;
						float bestDry = dry0;
						Vector bestPt = pt0;
						for (float ang = -50.0f; ang <= 50.01f && best > 0.0f; ang += 5.0f)
						{
							if (Q_fabs(ang) < 1.0f)
								continue;
							float rad = ang * float(M_PI) / 180.0f, cs = cosf(rad), sn = sinf(rad);
							Vector2D dd(d.x * cs - d.y * sn, d.x * sn + d.y * cs);
							float dryA = 0.0f;
							Vector pt;
							float c = crossing(dd, &dryA, &pt);
							if (c > 0.0f && c < best - 2.0f)
							{
								best = c;
								bestD = dd;
								bestDry = dryA;
								bestPt = pt;
							}
						}
						if (best > 0.0f && (bestD.x != d.x || bestD.y != d.y))
						{
							d = bestD;
							far = Vector(takeoff.x + d.x * (bestDry + 48.0f), takeoff.y + d.y * (bestDry + 48.0f), bestPt.z);
							float gzF;
							Vector gnF;
							if (!GroundBelow(far + Vector(0, 0, 40.0f), 40.0f + StepHeight, &gzF, &gnF) || gzF < bestPt.z - StepHeight)
								far = bestPt + Vector(d.x * 16.0f, d.y * 16.0f, 0.0f);
						}
					}
					// (a takeoff already in it - the ramp's foot under the slime: back up the ramp to its last dry floor)
					{
						float gz0;
						Vector gn0;
						for (float a = 0.0f; a <= 160.0f; a += 4.0f)
						{
							Vector q(takeoff.x - d.x * a, takeoff.y - d.y * a, takeoff.z + 64.0f);
							if (!GroundBelow(q, 160.0f, &gz0, &gn0))
								continue;
							int w = LsDraceWater(Vector(q.x, q.y, gz0 + 2.0f));
							// (dry and a floor to run on: abo's ramp into its pit is too steep to stand on - a runner leaves
							// the ground at its top, before a takeoff down on the ramp came round, and fell in unjumped)
							if (w != CONTENTS_SLIME && w != CONTENTS_LAVA && gn0.z >= 0.7f)
							{
								if (a > 0.0f)
									takeoff = Vector(q.x, q.y, gz0);
								break;
							}
						}
					}
					// (the real lip: the dry floor runs on past the area's edge - abo's pool's lip is 60 past it, and a jump
					// from the area's edge came down in the slime short of the far side)
					for (float a = 4.0f; a <= 160.0f; a += 4.0f)
					{
						Vector q(takeoff.x + d.x * a, takeoff.y + d.y * a, takeoff.z);
						float gz;
						Vector gn;
						if (!GroundBelow(q + Vector(0, 0, 24.0f), 24.0f + StepHeight, &gz, &gn) || gz < takeoff.z - StepHeight)
							break;
						int w = LsDraceWater(Vector(q.x, q.y, gz + 2.0f));
						if (w == CONTENTS_SLIME || w == CONTENTS_LAVA)
							break;
						if (a >= 20.0f)
							takeoff = Vector(q.x + d.x * 8.0f, q.y + d.y * 8.0f, gz);	// (at the lip: a hull stands with half of it over the drop)
					}
					float toEdge = DotProduct(takeoff.Make2D() - pev->origin.Make2D(), d);
					// (can it be cleared at this runner's pace? the dry floor's lip past it, at the takeoff's height: a level
					// jump carries about two thirds of a second - abo's pit wants 290 or so; at 250 every jump fell short
					// into the slime at its far wall. Without the pace - no speed crate - it waits back from the lip)
					float across = -1.0f;
					for (float a = 24.0f; a <= 420.0f; a += 8.0f)
					{
						Vector q(takeoff.x + d.x * a, takeoff.y + d.y * a, takeoff.z);
						float gz;
						Vector gn;
						if (GroundBelow(q + Vector(0, 0, 40.0f), 40.0f + StepHeight, &gz, &gn) && gz > takeoff.z - StepHeight)
						{
							int w = LsDraceWater(Vector(q.x, q.y, gz + 2.0f));
							if (w != CONTENTS_SLIME && w != CONTENTS_LAVA)
							{
								across = a;
								break;
							}
						}
					}
					// (straight across from where it stands, when the lip runs on beside the takeoff: abo's pit is 500 long, and
					// runners off the speed crate at its end ran slant to the one takeoff by the path, slow along the jump, and
					// came down in the slime. Its own line, if dry floor is at its lip and across at the same width)
					{
						Vector2D side(-d.y, d.x);
						float lat = DotProduct(pev->origin.Make2D() - takeoff.Make2D(), side);
						if (Q_fabs(lat) > 16.0f && Q_fabs(lat) < 400.0f)
						{
							Vector t2(takeoff.x + side.x * lat, takeoff.y + side.y * lat, takeoff.z);
							float gz2;
							Vector gn2;
							bool ok = GroundBelow(t2 + Vector(0, 0, 24.0f), 24.0f + StepHeight, &gz2, &gn2) && Q_fabs(gz2 - takeoff.z) < StepHeight
								&& LsDraceWater(Vector(t2.x, t2.y, gz2 + 2.0f)) != CONTENTS_SLIME && LsDraceWater(Vector(t2.x, t2.y, gz2 + 2.0f)) != CONTENTS_LAVA;
							// (wet just past its lip, and dry floor across within what the path's own takeoff has)
							Vector q1(t2.x + d.x * 24.0f, t2.y + d.y * 24.0f, t2.z);
							int w1 = 0;
							if (ok && GroundBelow(q1 + Vector(0, 0, 24.0f), 120.0f, &gz2, &gn2))
								w1 = LsDraceWater(Vector(q1.x, q1.y, gz2 + 2.0f));
							ok = ok && (w1 == CONTENTS_SLIME || w1 == CONTENTS_LAVA);
							float across2 = -1.0f;
							for (float a = 24.0f; ok && a <= 420.0f; a += 8.0f)
							{
								Vector q(t2.x + d.x * a, t2.y + d.y * a, t2.z);
								if (GroundBelow(q + Vector(0, 0, 40.0f), 40.0f + StepHeight, &gz2, &gn2) && gz2 > t2.z - StepHeight)
								{
									int w = LsDraceWater(Vector(q.x, q.y, gz2 + 2.0f));
									if (w != CONTENTS_SLIME && w != CONTENTS_LAVA)
									{
										across2 = a;
										break;
									}
								}
							}
							if (ok && across2 > 0.0f && (across < 0.0f || across2 <= across + 16.0f))
							{
								takeoff = t2;
								far = Vector(far.x + side.x * lat, far.y + side.y * lat, far.z);
								across = across2;
							}
						}
					}
					toEdge = DotProduct(takeoff.Make2D() - pev->origin.Make2D(), d);
					float paceCan = Q_min(pev->maxspeed, 320.0f);
					// (the jump as the hull makes it: from the last spot it stands on, feet tucked, to the first it stands on
					// across - a running jump's air time with the feet up 18 is 0.73 s on the level. The pace that clears
					// it from a press up to a command's travel short of the lip (bots send 30 a second), and the room a
					// runner wants over that before it trusts its own pace: a top one little, a weak or timid one more - it
					// goes for a speed crate instead, or after a while goes anyway. abo's first pit: 161 for the hull, 183
					// at a knife's 250 - the old lip-to-lip sum wanted 287, a speed crate for every runner, two a round)
					float lipA = 0.0f, landA = 0.0f, hdz = 0.0f;
					bool hull = DraceSlimeHull(takeoff, d, edict(), &lipA, &landA, &hdz);
					float travel = landA - lipA;
					// (a gravity crate's lighter fall carries further: the jump's lift is the same, its fall slower)
					float grav = 800.0f * (pev->gravity > 0.05f ? pev->gravity : 1.0f);
					float tTuck = (268.3f + sqrtf(Q_max(0.0f, 268.3f * 268.3f - 2.0f * grav * (hdz - 18.0f)))) / grav;
					float cmdStep = paceCan * Q_max(0.01f, gpGlobals->frametime) * 1.2f + 0.5f;	// (the press window: a frame's travel and a bit near the lip, LsDrFast)
					float sk = LsSkill(), ag = LsAggro();
					float spare = paceCan * tTuck - travel - cmdStep;
					float want = 4.0f + 22.0f * (1.0f - sk) * (1.0f - 0.5f * ag);
					bool tooFar;
					if (hull)
					{
						takeoff = Vector(takeoff.x + d.x * lipA, takeoff.y + d.y * lipA, takeoff.z);
						toEdge = DotProduct(takeoff.Make2D() - pev->origin.Make2D(), d);
						// (once it's decided to go, it goes: the sums move a few units with where it stands, and abo's runners at
						// spare 10, wanting 9, flipped think by think between the run and the wait - held still on the run-up,
						// at the lip at 190 - or stood stepping to and fro 90 short of it)
						tooFar = spare < (now - r.slimeGoAt < 1.5f ? want - 10.0f : want);
						// (waited a while with no speed crate coming: a runner who can make it on a good jump tries it -
						// the bolder sooner)
						if (tooFar && spare > 0.0f && r.slimeWaitSince > 0.0f && now - r.slimeWaitSince > 5.0f + 15.0f * (1.0f - ag) && now - r.slimeWaitSince < 300.0f)
							tooFar = false;
					}
					else
						tooFar = across > 0.0f && across - 16.0f > 0.66f * paceCan;
					// (no dry floor across at all within a jump's reach - not a jump: the path's own way (X5's runners on abo's beams armed
					// "across -1" and jumped into the slime)
					if (!hull && across < 0.0f)
						goto slimeSkip;
					if (!tooFar)
						r.slimeWaitSince = -1.0f;
					else if (r.slimeWaitSince < 0.0f || now - r.slimeWaitSince > 300.0f)
						r.slimeWaitSince = now;
					if (tooFar)
					{
						// (spread along the lip, back from it - not a crowd on the edge)
						Vector2D side(-d.y, d.x);
						float spread = float((idx * 37) % 7 - 3) * 40.0f;
						Vector spot(takeoff.x - d.x * 200.0f + side.x * spread, takeoff.y - d.y * 200.0f + side.y * spread, takeoff.z);
						float gz;
						Vector gn;
						if (!GroundBelow(spot + Vector(0, 0, 40.0f), 80.0f, &gz, &gn))
							spot = Vector(takeoff.x - d.x * 200.0f, takeoff.y - d.y * 200.0f, takeoff.z);
						r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
						r.holdLook = far;
						if ((pev->origin - spot).Make2D().IsLengthGreaterThan(24.0f))
						{
							r.stepTo = spot;
							r.stepUntil = now + 0.3f;
						}
						// (and goes for a speed crate if there's one on this side)
						r.needSpeedUntil = now + 1.0f;
						if (now >= r.crateNextAt)
						{
							r.crateNextAt = now + 0.8f;
							int c = LsDraceCratePick(myToEnd, false);
							int ck = c >= 0 ? LsDraceCrateKind(c) : -1;
							if (ck == LSC_SPEED || ck == LSC_GOD || ck == LSC_GRAVITY)
							{
								Vector clo, chi;
								LsDraceCrateBox(c, &clo, &chi);
								Vector to = DraceCrateApproach(c, pev->origin);
								MoveTo(&to, FASTEST_ROUTE);
								r.moveState = m_stateTimestamp;
								r.waypoint = -1;
								Run();
								r.crateGoal = c;
								r.crateUntil = now + (to - pev->origin).Length() / 200.0f + 3.0f;
								LsTraceNote(ck == LSC_GOD ? "drace: back for a godmode crate to wade the slime" : ck == LSC_GRAVITY ? "drace: back for a gravity crate to jump the slime" : "drace: back for a speed crate to jump the slime");
								return 0;
							}
						}
						if (cv_bot_ls_trace.value > 0.0f && now - r.slimeNoteAt > 5.0f)
						{
							r.slimeNoteAt = now;
							int c2 = LsDraceCratePick(myToEnd, false);
							LsTraceNote(UTIL_VarArgs("drace: slime wait - spare %.0f want %.0f travel %.0f, crate pick #%d kind %d", spare, want, travel, c2, c2 >= 0 ? LsDraceCrateKind(c2) : -1));
						}
						LsDraceHeld(idx, "slime crate");
						LsWhy("drace: waits at the slime - too far to jump without a speed crate");
						return 1;
					}
					// (one at a time: someone in the pool, or on the run-up nearer the edge - it waits back from the edge,
					// out of the run-up, for its own; abo's crowd at the lip jumped from a standstill and burned)
					bool busy = false;
					for (int c = 1; c <= gpGlobals->maxClients && !busy && toEdge < 360.0f; c++)
					{
						CBasePlayer *p = UTIL_PlayerByIndex(c);
						if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT)
							continue;
						Vector po = p->pev->origin;
						if ((po - takeoff).Make2D().IsLengthGreaterThan(420.0f))
							continue;
						int pw = LsDraceWater(Vector(po.x, po.y, po.z - HalfHumanHeight + 2.0f));
						float theirEdge = DotProduct(takeoff.Make2D() - po.Make2D(), d);
						float lat = Q_fabs((po.x - takeoff.x) * d.y - (po.y - takeoff.y) * d.x);
						if (pw == CONTENTS_SLIME || pw == CONTENTS_LAVA)
							busy = true;	// (in it)
						else if (!(p->pev->flags & FL_ONGROUND) && theirEdge < 40.0f && theirEdge > -300.0f)
							busy = true;	// (in the air over it)
						else if (theirEdge >= -4.0f && theirEdge < toEdge - 8.0f && lat < 96.0f && p->pev->velocity.Make2D().IsLengthGreaterThan(60.0f))
							busy = true;	// (on its run-up, ahead)
					}
					// (a speed crate's pace on: it lasts a few seconds - go now; abo's runner backed off, waited its turn, and its
					// speed was gone before the jump)
					if (busy && pev->maxspeed > 300.0f)
						busy = false;
					if (busy)
					{
						r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
						r.holdLook = far;
						if (toEdge < 200.0f)
						{
							r.stepTo = takeoff - Vector(d.x, d.y, 0.0f) * 230.0f;
							r.stepUntil = now + 0.25f;
						}
						LsDraceHeld(idx, "slime turn");
						LsWhy("drace: waits its turn at the slime");
						return 1;
					}
					// (the pace this one takes - a speed crate's run for abo's pit: jumped at 250 off the crate's spot by the
					// lip, the runner came down in the slime - and the run-up for it: back off first when it stands close)
					float paceNeed = hull ? (travel + cmdStep + 2.0f) / tTuck : across > 0.0f ? (across - 16.0f) / 0.66f + 8.0f : 0.0f;
					float along = DotProduct(pev->velocity.Make2D(), d);
					// (a run at it: standing near the lip, short of a running pace - from a standstill a knife's 250 takes a
					// fifth of a second and 25 units)
					if ((paceNeed > 252.0f ? toEdge < 70.0f : (hull && toEdge < 40.0f)) && along < 120.0f && now >= r.runUpUntil)
					{
						r.runUpUntil = now + 1.5f;
						r.runUpBackUntil = now + 0.6f;
					}
					// (a short run-up: from a standstill a runner is at full pace in a fifth of a second, 40 units)
					if (now < r.runUpBackUntil && toEdge < 110.0f)
					{
						r.holdUntil = Q_max(r.holdUntil, now + 0.15f);
						r.holdLook = far;
						r.stepTo = takeoff - Vector(d.x, d.y, 0.0f) * 120.0f;
						r.stepUntil = now + 0.15f;
						LsWhy("drace: backs off for a run at the slime");
						return 1;
					}
					if (toEdge < 260.0f)
					{
						r.gapArmed = true;
						r.tele = false;
						// (flat out: the full run, knife out - abo's pit is 192 lip to lip, and a 250 run from the very lip
						// just makes the far edge; a speed crate's pace clears it easily)
						r.hopSpeed = Q_max(249.0f, Q_min(paceNeed, 318.0f));
						r.slimeArmedUntil = now + 0.6f;
						r.slimeJump = hull;
						r.slimeGoAt = now;
						// (this attempt's takeoff, judged by eye: a weak runner's may go a little early - the one human miss here)
						if (now - r.slimeEarlyAt > 3.0f)
						{
							r.slimeEarlyAt = now;
							float e = 1.0f - sk;
							// (most take it from the lip; now and then one goes a stride early - weak ones often, top ones hardly)
							r.slimeEarly = RANDOM_FLOAT(0.0f, 1.0f) < (0.03f + 0.55f * e * e) * (0.6f + 0.6f * ag) ? RANDOM_FLOAT(4.0f, 14.0f) : 0.0f;
						}
						// (no wait left over from before the crate: the slide brake short of a lip for a runner told to wait
						// pushed abo's runners back off the lip at 320, the jump key cleared, again and again)
						r.holdUntil = 0.0f;
						r.brakeUntil = 0.0f;
						if (cv_bot_ls_trace.value > 0.0f && now - r.slimeNoteAt > 0.5f)
						{
							r.slimeNoteAt = now;
							char note[200];
							Q_snprintf(note, sizeof(note), "drace: slime jump armed, across %.0f hull %.0f spare %.0f want %.0f early %.0f pace %.0f, maxspeed %.0f, speed %.0f, %.0f to the lip",
								across, hull ? travel : -1.0f, spare, want, r.slimeEarly, r.hopSpeed, pev->maxspeed, pev->velocity.Make2D().Length(), toEdge);
							LsTraceNote(note);
						}
						if (toEdge < 400.0f)
							EquipKnife();
						r.climb = false;
						r.armedAt = now;
						r.takeoff = takeoff;
						r.landing = far;
						r.gapDir = d;
						r.edge = DotProduct(takeoff.Make2D(), d);
						r.duckJump = true;
						r.tightLine = false;
						LsSteer(far);
						LsWhy("drace: jumps the slime");
						return 1;
					}
				}
			}
		slimeSkip:;
		}
	}

	// where it is in the race (the leader detours less; the far behind fight anyone)
	float lead = 1e9f;
	int ahead = 0;	// (runners further on than this one)
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || p->m_iTeam != CT)
			continue;
		float t = DraceToEnd(p);
		if (t >= 0.0f)
			lead = Q_min(lead, t);
		if (t >= 0.0f && myToEnd >= 0.0f && t < myToEnd - 1.0f)
			ahead++;
	}
	bool leader = myToEnd >= 0.0f && myToEnd <= lead + 1.0f;
	bool front = myToEnd >= 0.0f && ahead < 3;	// (among the first three)
	float behind = (myToEnd >= 0.0f && lead < 1e8f) ? myToEnd - lead : 0.0f;

	// the finish: up to the button, look at it, use (any finish button in reach on the way does)
	for (size_t b = 0; b < s_finish.size(); b++)
	{
		const Finish &f = s_finish[b];
		CBaseEntity *pBtn = f.btn;
		if (!pBtn || f.idx < 0)
			continue;
		// (a steep ramp's: from its foot, up it - the push held into the slope, a little off by skill: a weak runner's try slides back
		// and goes again - and the button pressed from up there)
		if (f.surf && (pev->origin - f.spot).Make2D().IsLengthLessThan(320.0f)
			&& (Q_fabs(GetFeetZ() - f.spot.z) < 40.0f || (now < r.surfUntil + 0.5f && GetFeetZ() > f.spot.z - 10.0f)))
		{
			Vector c = pBtn->Center();
			Vector eye = pev->origin + pev->view_ofs;
			float feet = GetFeetZ();
			bool ground = (pev->flags & FL_ONGROUND) != 0;
			Vector2D toFoot = (f.spot - pev->origin).Make2D();
			bool atFoot = ground && feet < f.spot.z + 10.0f;
			if ((c - eye).Length() < 70.0f)
			{
				SetLookAt("Loner-Strike: drace finish", &c, PRIORITY_HIGH, 0.4f, false, 3.0f);
				r.surfDir = f.uphill;
				r.surfUntil = now + 0.2f;
				UTIL_MakeVectors(pev->v_angle);
				if (DotProduct((c - eye).Normalize(), gpGlobals->v_forward) > 0.8f)
					UseEnvironment();
				LsWhy("drace: presses the finish from up the ramp");
				return 1;
			}
			if (atFoot && toFoot.IsLengthGreaterThan(14.0f) && now >= r.surfUntil)
			{
				LsSteer(Vector(f.spot.x, f.spot.y, pev->origin.z));
				LsWhy("drace: to the foot of the ramp to the finish");
				return 1;
			}
			if (atFoot && now - r.surfTryAt > 1.5f)
			{
				// (a new try: steered each frame against its drift (LsDrDriveKeys), with this try's error and its corrections by skill -
				// a top runner's a fraction of a degree off and quick to correct, a weak one's degrees off and slow, sliding back to go again)
				float sk = LsSkill();
				r.surfErr = RANDOM_FLOAT(-1.0f, 1.0f) * (0.2f + 5.0f * (1.0f - sk) * (1.0f - sk));
				r.surfGain = 0.35f + 0.65f * sk;
				r.surfPhase = RANDOM_FLOAT(0.0f, 6.28f);
				r.surfAt = now;
				r.surfTryAt = now;
				LsTraceNote(UTIL_VarArgs("drace: up the ramp to the finish, %.1f degrees off, corrections %.2f", r.surfErr, r.surfGain));
			}
			r.surfLoop = true;
			r.surfTest = 0;
			r.surfRef = f.spot.Make2D();
			r.surfDir = f.uphill;
			r.surfUntil = now + 0.3f;
			SetLookAt("Loner-Strike: drace finish", &c, PRIORITY_HIGH, 0.4f, false, 3.0f);
			r.holdUntil = 0.0f;
			LsWhy("drace: climbs the ramp to the finish");
			return 1;
		}
		// (a running jump at it, the use pressed in the air at the wall: back up the run-up on the jump's line, run at it, jump at the
		// spot - the spot missed by a little by skill, a weak runner's try falling short and going again - and press it at the top)
		if (f.leap && (pev->origin - f.spot).Make2D().IsLengthLessThan(320.0f) && Q_fabs(GetFeetZ() - f.spot.z) < 140.0f)
		{
			Vector c = pBtn->Center();
			Vector eye = pev->origin + pev->view_ofs;
			bool ground = (pev->flags & FL_ONGROUND) != 0;
			SetLookAt("Loner-Strike: drace finish", &c, PRIORITY_HIGH, 0.4f, false, 3.0f);
			if (!ground && now - r.finLeapAt < 1.4f)
			{
				Vector lo = pBtn->pev->absmin, hi = pBtn->pev->absmax, o = pev->origin;
				Vector q(Q_max(lo.x, Q_min(o.x, hi.x)), Q_max(lo.y, Q_min(o.y, hi.y)), Q_max(lo.z, Q_min(o.z, hi.z)));
				LsSteer(Vector(c.x, c.y, o.z));
				r.holdUntil = 0.0f;
				UTIL_MakeVectors(pev->v_angle);
				if ((q - o).Length() < 62.0f && DotProduct((c - eye).Normalize(), gpGlobals->v_forward) > 0.72f)
					UseEnvironment();
				LsWhy("drace: presses the finish in the air");
				return 1;
			}
			if (ground)
			{
				Vector2D rel = (pev->origin - f.spot).Make2D();
				float along = DotProduct(rel, f.leapDir), side = Q_fabs(rel.x * f.leapDir.y - rel.y * f.leapDir.x);
				float back = Q_min(f.leapRun, 128.0f);
				Vector from(f.spot.x - f.leapDir.x * back, f.spot.y - f.leapDir.y * back, f.spot.z);
				bool running = now - r.finRunAt < 3.0f;
				if (running && (along > 24.0f || side > 28.0f))
					running = false, r.finRunAt = -9.0f;	// (off the line or past the spot unjumped: again from the run-up)
				if (!running && (pev->origin - from).Make2D().IsLengthLessThan(20.0f))
				{
					running = true;
					r.finRunAt = now;
					r.finLeapOff = RANDOM_FLOAT(-1.0f, 1.0f) * (4.0f + 20.0f * (1.0f - LsSkill()));
					LsTraceNote(UTIL_VarArgs("drace: a run at the finish, takeoff %.0f off", r.finLeapOff));
				}
				if (!running)
				{
					LsSteer(Vector(from.x, from.y, pev->origin.z));
					r.holdUntil = 0.0f;
					LsWhy("drace: back up for a run at the finish");
					return 1;
				}
				float sp = pev->velocity.Make2D().Length();
				if (along >= -6.0f + r.finLeapOff && sp > 170.0f)
				{
					Jump(MUST_JUMP);
					r.finLeapAt = now;
					r.finRunAt = -9.0f;
					LsTraceNote(UTIL_VarArgs("drace: jumps at the finish at %.0f along, %.0f u/s", along, sp));
				}
				else if (along > 8.0f)
					r.finRunAt = -9.0f;	// (too slow at the spot: back for another run)
				LsSteer(Vector(f.spot.x + f.leapDir.x * 96.0f, f.spot.y + f.leapDir.y * 96.0f, pev->origin.z));
				r.holdUntil = 0.0f;
				Run();
				LsWhy("drace: runs at the finish");
				return 1;
			}
		}
		if (f.surf || f.leap)
			continue;
		if ((pev->origin - f.spot).Make2D().IsLengthLessThan(int(b) == s_finishPick ? 300.0f : 160.0f) && Q_fabs(pev->origin.z - HalfHumanHeight - f.spot.z) < 90.0f
			&& DraceWalkTo(pev->origin, f.spot))
		{
			LsWhy("drace: presses the finish");
			return LsDracePress(pBtn, f.spot) ? 1 : 0;
		}
	}

	// a gate shut ahead: the one nearest its button presses it, the others wait back from it, spread out; when
	// it opens, off after their own reaction
	bool gateAhead = false;
	for (size_t g = 0; g < s_gates.size(); g++)
	{
		const Gate &G = s_gates[g];
		bool pathShut = false;
		// (a gate on a ride's walk on - a lift's doors: the ride code calls the ride and goes through them; pressed here, jailbreak_b2's
		// lift went down empty every twenty seconds and its runners waited at the gate, not at the ride's wall)
		{
			bool byRide = false;
			for (const auto &rw : s_rideWalks)
			{
				Vector2D ab = (rw.second - rw.first).Make2D();
				float len = ab.Length();
				Vector2D rel = G.mid.Make2D() - rw.first.Make2D();
				float u = len > 1.0f ? Q_max(0.0f, Q_min(len, DotProduct(rel, ab / len))) : 0.0f;
				Vector2D cp = rw.first.Make2D() + (len > 1.0f ? ab / len * u : Vector2D(0, 0));
				byRide = byRide || ((G.mid.Make2D() - cp).IsLengthLessThan(96.0f) && Q_fabs(G.mid.z - rw.first.z) < 140.0f);
			}
			if (byRide)
				continue;
		}
		if (cv_bot_ls_trace.value >= 2.0f && (int(now * 2.0f) % 10) == 0 && (pev->origin - G.mid).Make2D().IsLengthLessThan(400.0f))
			CONSOLE_ECHO("ls_drace gate %d: runner %d toEnd %.0f gate toEnd %.0f, %.0f off, shut %d, trap %d ready %d\n", int(g), idx, myToEnd, G.toEnd,
				(pev->origin - G.mid).Make2D().Length(), GateShut(G) ? 1 : 0, G.trap, (G.trap >= 0 && size_t(G.trap) < s_traps.size() && ButtonReady(s_traps[G.trap])) ? 1 : 0);
		if (myToEnd < 0.0f || G.toEnd < 0.0f || myToEnd < G.toEnd - 48.0f)
		{
			// (or its own path runs into it shut, a few steps on, whatever the course's count says - badday's start door
			// stands in one big area the course reads as long past by the time the runners meet it)
			bool onPath = false;
			CBaseEntity *pG = G.ent;
			if (pG && HasPath())
				for (int k = Q_max(1, m_pathIndex); k < m_pathLength && k <= m_pathIndex + 5 && !onPath; k++)
				{
					Vector a = m_path[k - 1].pos + Vector(0, 0, HalfHumanHeight), b = m_path[k].pos + Vector(0, 0, HalfHumanHeight);
					if (k == m_pathIndex)
						a = pev->origin;
					TraceResult tr;
					UTIL_TraceHull(a, b, ignore_monsters, human_hull, edict(), &tr);
					onPath = tr.flFraction < 1.0f && tr.pHit && (tr.pHit == pG->edict() || (!FStringNull(VARS(tr.pHit)->targetname) && !FStringNull(pG->pev->targetname)
						&& FStrEq(STRING(VARS(tr.pHit)->targetname), STRING(pG->pev->targetname))));
				}
			// (a door open and staying so isn't shut, whatever its leaf is across: the way round it is the path's - jailbreak_b2's
			// start doors swing into the tower and stay; runners met the south leaf on their path and waited at the open gate)
			if (onPath && pG && (FClassnameIs(pG->pev, "func_door") || FClassnameIs(pG->pev, "func_door_rotating"))
				&& static_cast<CBaseToggle *>(pG)->m_toggle_state == TS_AT_TOP && static_cast<CBaseToggle *>(pG)->m_flWait < 0.0f)
				onPath = false;
			if (!onPath)
				continue;	// (passed it)
			pathShut = true;
		}
		float d = (pev->origin - G.mid).Make2D().Length();
		if (d > 900.0f || Q_fabs(pev->origin.z - G.mid.z) > 260.0f)
			continue;
		if (!GateShut(G) && !pathShut)
		{
			if (r.gateWait == int(g))
			{
				if (r.goAt <= 0.0f)
					r.goAt = now + r.react;
				if (now < r.goAt)
				{
					r.holdUntil = now + 0.15f;
					r.holdLook = G.mid;
					LsDraceHeld(idx, "gate");
					LsWhy("drace: the gate's opening");
					return 1;
				}
				r.gateWait = -1;
				r.goAt = 0.0f;
				r.gateSince = 0.0f;
				r.moveState = -1.0f;
				LsWhy("drace: go");
			}
			continue;
		}
		gateAhead = true;
		r.goAt = 0.0f;
		if (r.gateWait != int(g))
		{
			r.gateWait = int(g);
			r.gateSince = now;
		}
		if (G.trap >= 0 && size_t(G.trap) < s_traps.size() && ButtonReady(s_traps[G.trap]))
		{
			const Trap &t = s_traps[G.trap];
			float mine = (pev->origin - t.spot).Length();
			bool presser = true;
			for (int c = 1; c <= gpGlobals->maxClients && presser; c++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(c);
				if (p && p != this && p->IsAlive() && p->m_iTeam == CT && (p->pev->origin - t.spot).Length() < mine - 1.0f)
					presser = false;
			}
			CBaseEntity *pBtn = t.button;
			if (presser && pBtn)
			{
				LsWhy("drace: presses the start");
				return LsDracePress(pBtn, t.spot) ? 1 : 0;
			}
		}
		// (a long wait with nothing opening it: closer, a trigger in front of it may be what does)
		float hold = Q_max(40.0f, r.holdDist - Q_max(0.0f, now - r.gateSince - 15.0f) * 20.0f);
		if (d < hold)
		{
			r.holdUntil = now + 0.25f;
			r.holdLook = G.mid;
			r.moveState = -1.0f;
			LsDraceHeld(idx, "gate");
			LsWhy("drace: waits at the gate");
			return 1;
		}
		break;	// (on toward it: the course)
	}
	if (!gateAhead && r.gateWait >= 0 && r.goAt <= 0.0f)
		r.gateWait = -1;

	// crate weapons at runners ahead (while running on) - kept for a wall of death crates ahead that needs them
	if (!DraceWallAhead(myToEnd))
		LsDraceFight(behind, myToEnd, &DraceToEnd);

	// (a duck-jump's death crates with a crate gun in hand: shot first, as a person with an uzi would - calle's channel end has its
	// uzi crate a step before the crate the course jumps, under a low ceiling, and the jump killed runners there, b126)
	if (HasPath() && LsDraceGodLeft(this) <= 3.0f && LsDraceGunReady(this))
	{
		for (int k = Q_max(1, m_pathIndex - 1); k < m_pathLength && k <= m_pathIndex + 4; k++)
		{
			int link = CrateLinkOf(Index(m_path[k - 1].area), Index(m_path[k].area));
			if (link < 0 || !s_crateLinks[link].hurdle || s_crateLinks[link].wall)
				continue;
			const CrateLink &HL = s_crateLinks[link];
			Vector2D ab = (HL.b - HL.a).Make2D();
			float abl = ab.Length();
			if (abl > 1.0f && DotProduct(pev->origin.Make2D() - HL.a.Make2D(), ab / abl) > abl * 0.6f)
				continue;	// (over it already)
			int live = -1;
			float bestD = 1e9f;
			Vector mid;
			for (int c : HL.crates)
			{
				if (LsDraceCrateKind(c) != LSC_DEATH || !LsDraceCrateLive(c))
					continue;
				Vector lo, hi;
				LsDraceCrateBox(c, &lo, &hi);
				Vector m = (lo + hi) * 0.5f;
				float dc = (pev->origin - m).Make2D().Length();
				if (dc < bestD)
				{
					bestD = dc;
					live = c;
					mid = m;
				}
			}
			if (live < 0)
				continue;
			if (bestD > 450.0f || bestD < 56.0f)
				break;	// (too far yet, or too close to shoot it: the jump)
			TraceResult los;
			UTIL_TraceLine(pev->origin + pev->view_ofs, mid, ignore_monsters, ENT(pev), &los);
			int firstHit = (los.pHit && !FNullEnt(los.pHit)) ? LsDraceCrateOf(los.pHit) : -1;
			if (los.flFraction < 1.0f && firstHit < 0)
				break;	// (not seen from here: on up to it)
			int gun = LsDraceGunReady(this);
			CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
			if (!pGun || pGun->m_iId != gun)
			{
				for (CBasePlayerItem *item : m_rgpPlayerItems)
					for (; item; item = item->m_pNext)
						if (item->m_iId == gun)
							SelectItem(STRING(item->pev->classname));
			}
			SetLookAt("Loner-Strike: drace crate", &mid, PRIORITY_HIGH, 0.4f, false, 3.0f);
			UTIL_MakeVectors(pev->v_angle + pev->punchangle);
			Vector to = (mid - (pev->origin + pev->view_ofs)).Normalize();
			if (pGun && pGun->m_iId == gun && pGun->m_iClip > 0 && DotProduct(to, gpGlobals->v_forward) > 0.99f)
			{
				PrimaryAttack();
				LsDraceShotCrate();
			}
			r.holdUntil = now + 0.25f;
			r.holdLook = mid;
			r.moveState = -1.0f;
			LsDraceHeld(idx);
			LsWhy("drace: shoots the death crate it would jump");
			return 1;
		}
	}

	// death crates in the way (a wall of them, the only way): shot from back off, or a wait for someone to
	if (HasPath() && LsDraceGodLeft(this) <= 3.0f)
	{
		// (as far on as 520 along the path, not four steps: toronto's big room wall is seven areas on from the column, and the
		// runners queued there never knew there was a wall - they pushed at the bodies in front for the whole wait, eight "stuck"
		// a round, M6; a wall in sight within 450 is waited for wherever it's seen from)
		float along = 0.0f;
		Vector alongAt = pev->origin;
		for (int k = Q_max(1, m_pathIndex - 1); k < m_pathLength && k <= m_pathIndex + 12; k++)
		{
			if (k >= m_pathIndex)
			{
				along += (m_path[k].pos - alongAt).Make2D().Length();
				alongAt = m_path[k].pos;
				if (along > 520.0f && k > m_pathIndex + 4)
					break;
			}
			int link = CrateLinkOf(Index(m_path[k - 1].area), Index(m_path[k].area));
			if (link < 0 || s_crateLinks[link].hurdle || DraceGravityHurdle(s_crateLinks[link], this))
				continue;
			// (a wall it's already through - the path a step behind still has it: toronto's runner through the hole in its
			// left corridor's wall stood past it "waiting for the crates in the way" for the rest of the round)
			{
				const CrateLink &WL = s_crateLinks[link];
				Vector2D ab = (WL.b - WL.a).Make2D();
				float abl = ab.Length();
				if (abl > 1.0f && DotProduct(pev->origin.Make2D() - WL.a.Make2D(), ab / abl) > abl * 0.6f)
					continue;
			}
			int live = -1;
			if (s_crateLinks[link].ride >= 0)
				RideWallRefresh(s_rideWalls[s_crateLinks[link].ride]);
			for (int c : s_crateLinks[link].crates)
				if (WallBlocks(s_crateLinks[link], c))
				{
					live = c;
					break;
				}
			if (live < 0 && s_crateLinks[link].ride >= 0 && !LsRideBusy(this))
			{
				// (the ride's way clear, a spot on it for each rider, and none free now: its turn waited for where it's boarded - the ride
				// code takes it once one is (LsDraceRideSpot); not walked at down the ride's link)
				const CrateLink &RW = s_crateLinks[link];
				float dm = (pev->origin - RW.a).Make2D().Length();
				if (dm > 200.0f || Q_fabs(GetFeetZ() - RW.a.z) > 60.0f)
					break;
				r.holdUntil = now + 0.25f;
				r.holdLook = RW.b;
				if (dm > 20.0f)
				{
					r.stepTo = Vector(RW.a.x, RW.a.y, pev->origin.z);
					r.stepUntil = now + 0.3f;
				}
				r.moveState = -1.0f;
				LsDraceHeld(idx, "ride turn");
				LsWhy("drace: waits for its turn on the ride");
				return 1;
			}
			if (live < 0)
				break;
			Vector lo, hi;
			LsDraceCrateBox(live, &lo, &hi);
			Vector mid = (lo + hi) * 0.5f;
			float d = (pev->origin - mid).Make2D().Length();
			// (a ride's wall: by where it's boarded; a crate in what the ride sweeps - its shaft, under the lift - isn't seen from the
			// floor, nor shot or blown from there)
			const CrateLink &RW = s_crateLinks[link];
			bool rideCol = RW.ride >= 0 && !RideWalkCrate(RW.ride, live);
			float dMouth = (pev->origin - RW.a).Make2D().Length();
			if (RW.ride >= 0 ? (dMouth > 600.0f || Q_fabs(GetFeetZ() - RW.a.z) > 120.0f) : d > 450.0f)
				break;
			// (seen from here - nothing but crates between: shot from here; not yet: on up to it)
			TraceResult los;
			UTIL_TraceLine(pev->origin + pev->view_ofs, mid, ignore_monsters, ENT(pev), &los);
			// (or close to its mouth on the mouth's floor: a wall down past a ledge is hidden by the ledge itself - toronto's start walkway
			// ends over a lane of death crates; coming up to the edge the runners lost sight of them, the path ran them at the drop, and
			// the edge guard caught them too late at a run: six of nine crate deaths on b98)
			// (b99 also counted a wall as seen within 200 of its mouth, for walls down past a ledge; on simple it held runners at the shut
			// part of its wall who'd have gone on to the open hole - wall waits doubled, a sacrifice a round, b99/b100 - and was taken out:
			// toronto's walkway drop is stopped by judging the drop early, b102)
			bool seen = los.flFraction >= 1.0f || (los.pHit && LsDraceCrateEnt(VARS(los.pHit))) || (RW.ride >= 0 && dMouth < 300.0f);
			// (held at it a moment ago: still held, out of sight a moment or not - jailbreak_b2's landings, met from the flight
			// below: the stair hid the crate as the runner bobbed, and it climbed on toward it and waited by turns)
			bool held = r.wallLink == link && now - r.wallSeenAt < 2.0f;
			if (!seen && d > 110.0f && !held)
				break;
			if (r.clearSince <= 0.0f)
				r.clearSince = now;
			r.clearLastAt = now;
			// (the wall it's held at, and since when - kept through a detour for a crate and back: jailbreak_b2's runners went for
			// the hecrates below the tower's landings and back, each time from nothing, and no one ever counted long enough for
			// the wall's sacrifice)
			{
				bool same = r.wallLink == link;
				if (!same && r.wallLink >= 0 && size_t(r.wallLink) < s_crateLinks.size())
					for (int c1 : s_crateLinks[r.wallLink].crates)
						for (int c2 : s_crateLinks[link].crates)
							same = same || (c1 == c2 && LsDraceCrateKind(c1) == LSC_DEATH);
				if (!same || now - r.wallSeenAt > 25.0f || r.wallSince > now)
				{
					r.wallLink = link;
					r.wallSince = now;
				}
				r.wallSeenAt = now;
			}
			Vector2D away = (pev->origin - mid).Make2D();
			away = away.IsLengthGreaterThan(1.0f) ? away.Normalize() : Vector2D(1, 0);
			int gun = rideCol ? 0 : LsDraceGunReady(this);
			const char *wallWhy = "wall";	// (the hold's reason for the waits line: "wall crowd" behind others at its mouth)
			if (gun)
			{
				CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
				if (!pGun || pGun->m_iId != gun)
				{
					for (CBasePlayerItem *item : m_rgpPlayerItems)
						for (; item; item = item->m_pNext)
							if (item->m_iId == gun)
								SelectItem(STRING(item->pev->classname));
				}
				SetLookAt("Loner-Strike: drace crate", &mid, PRIORITY_HIGH, 0.4f, false, 3.0f);
				UTIL_MakeVectors(pev->v_angle + pev->punchangle);
				Vector to = (mid - (pev->origin + pev->view_ofs)).Normalize();
				// (from any distance clear of it: one hemmed in at the wall by the runners behind it can't back off to
				// 100, and stood there a round with an uzi in hand at simple's wall - a shot crate doesn't hurt)
				// (the shot only at a death crate the line meets first, with a round in the clip: 1458 "shots" a round at
				// toronto's walls, the uzi's three rounds sprayed into whatever stood in front)
				int firstHit = (los.pHit && !FNullEnt(los.pHit)) ? LsDraceCrateOf(los.pHit) : -1;
				// (or a crate of any kind in front of it - a shot breaks it, the next one goes on to the death crate: toronto's left
				// corridor has a random crate between the uzi and the death crate, and its holder stood there "shooting" without a
				// shot the round out)
				bool clearShot = los.flFraction >= 1.0f || (firstHit >= 0 && (LsDraceCrateKind(firstHit) == LSC_DEATH || LsDraceOn()));
				if (d >= 56.0f && clearShot && pGun && pGun->m_iId == gun && pGun->m_iClip > 0 && DotProduct(to, gpGlobals->v_forward) > 0.99f)
				{
					PrimaryAttack();
					LsDraceShotCrate();
				}
				LsWhy("drace: shoots the death crate in the way");
			}
			// (a ride's shaft crates, the mover away from the stop it's boarded at: an HE down the shaft from beside it - jailbreak_b2's lift
			// shaft has death crates at its corners all the way down, out of sight from the floor and no spot on the lift clear of them; the
			// map's answer is a grenade down the empty shaft, b136)
			else if (rideCol && HasNamedPlayerItem("weapon_hegrenade") && dMouth < 260.0f && size_t(RW.ride) < s_rideWalls.size() && RideAwayFromStop(s_rideWalls[RW.ride]))
			{
				const RideWall &W = s_rideWalls[RW.ride];
				Vector tgt((W.lo.x + W.hi.x) * 0.5f, (W.lo.y + W.hi.y) * 0.5f, W.lo.z + Q_min(0.0f, W.delta.z) * 0.6f);
				CBasePlayerWeapon *pNade = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
				if (!pNade || pNade->m_iId != WEAPON_HEGRENADE)
					SelectItem("weapon_hegrenade");
				else
					ThrowGrenade(&tgt);
				LsWhy("drace: an HE down the shaft while the lift is away");
			}
			// (or from where it stands, with no floor behind it to back off onto - jailbreak_b2's first flight: its HE holder stood 115
			// from the landing's crate the round long, neither throwing nor picked to walk in, and the wall never opened)
			else if (!rideCol && HasNamedPlayerItem("weapon_hegrenade") && (d >= 200.0f || (d >= 110.0f && now - r.heNoRoomAt < 1.0f)) && !DraceMateNear(this, mid, 110.0f) && !DraceBlastByDrop(mid) && !DraceBlastBreaksFloor(mid))
			{
				// (no gun: an HE at them, from back off)
				CBasePlayerWeapon *pNade = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
				if (!pNade || pNade->m_iId != WEAPON_HEGRENADE)
					SelectItem("weapon_hegrenade");
				else
					ThrowGrenade(&mid);
				LsWhy("drace: an HE at the death crates in the way");
			}
			else
			{
				// (nothing to open it, and nobody opening it: back for an uzi or an HE, from further the longer the wait -
				// simple's runners stood five minutes at its wall once the guns there were spent)
				float stalled = now - Q_min(r.clearSince, r.wallSince);
				// (one crate high and thick: a gravity crate opens it as well as a gun - jumped over)
				if (RW.ride < 0 && s_crateLinks[link].top - s_crateLinks[link].floorZ <= 66.0f && s_crateLinks[link].hi - s_crateLinks[link].lo <= 66.0f)
					r.needGravUntil = now + 1.5f;
				if ((!rideCol || !HasNamedPlayerItem("weapon_hegrenade")) && stalled > 4.0f && now >= r.crateNextAt)
				{
					r.crateNextAt = now + 1.0f;
					int c = LsDraceCratePick(myToEnd, front, stalled - 4.0f);
					if (c >= 0)
					{
						Vector clo, chi;
						LsDraceCrateBox(c, &clo, &chi);
						Vector to = DraceCrateApproach(c, pev->origin);
						MoveTo(&to, FASTEST_ROUTE);
						r.moveState = m_stateTimestamp;
						r.waypoint = -1;
						Run();
						r.crateGoal = c;
						r.crateUntil = now + (to - pev->origin).Length() / 200.0f + 3.0f;
						r.clearSince = 0.0f;
						LsTraceNote(UTIL_VarArgs("drace: back for a %s to open the wall", LsDraceKindName(LsDraceCrateKind(c))));
						LsWhy("drace: a crate");
						return 0;
					}
				}
				// (no gun, no HE anywhere it can get, and nobody opening it a long while: one of those waiting walks into it -
				// a death crate breaks at the touch that kills, and the rest go through, as a pub's runners settle it.
				// One a round, the same one for all of them to agree on)
				// (one at a time, the whole race: then the wall's chance to open before another - simple's runners at its
				// wide wall picked one each per crate they faced, two or three a round)
				static float s_lastSacrifice = -99.0f;
				static int s_sacrificeRound = -1, s_sacrifices = 0;
				if (s_lastSacrifice > now + 1.0f)
					s_lastSacrifice = -99.0f;	// (a new map: the clock went back)
				int seed = int(CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f);
				static std::map<int, int> s_wallSacs;	// (this round's sacrifices at each wall)
				if (seed != s_sacrificeRound)
				{
					s_sacrificeRound = seed;
					s_sacrifices = 0;
					s_wallSacs.clear();
				}
				// (at most what this wall takes - one for each row of its death crates across the way still standing - not a cap for the
				// round: toronto's maze has several walls, and four a round left its last ones shut; simple's wide wall still gets no more
				// than its rows. A safety cap of ten a round)
				int rows = 0;
				{
					const CrateLink &WL = s_crateLinks[link];
					std::vector<int> at;
					for (int c : WL.crates)
					{
						if (LsDraceCrateKind(c) != LSC_DEATH || !LsDraceCrateLive(c))
							continue;
						Vector clo, chi;
						LsDraceCrateBox(c, &clo, &chi);
						int key = int(clo[WL.axis] / 8.0f);
						if (std::find(at.begin(), at.end(), key) == at.end())
							at.push_back(key);
					}
					rows = int(at.size());
				}
				// (a pick that came back alive - stuck on the way, the wall out of its reach - isn't one of the wall's: toronto's big room wall
				// had its four picks used up by runners that never got to it, and stood shut the round out with four waiting)
				for (int c = 1; c <= gpGlobals->maxClients; c++)
				{
					Runner &o = s_run[c];
					CBasePlayer *op = UTIL_PlayerByIndex(c);
					if (o.sacLink >= 0 && o.sacrificeUntil > 0.0f && now > o.sacrificeUntil + 1.0f && op && op->IsAlive() && o.sacSeed == seed)
					{
						if (s_wallSacs[o.sacLink] > 0)
							s_wallSacs[o.sacLink]--;
						if (s_sacrifices > 0)
							s_sacrifices--;
						o.sacLink = -1;
					}
				}
				bool wallRoom = rows > 0 && s_wallSacs[link] < 4 && s_sacrifices < 10;	// (rows still standing across it, four at the most at one wall)
				if (stalled > 22.0f + 10.0f * (1.0f - LsAggro()) && (r.sacrificeUntil <= RoundStart() || r.sacrificeUntil < now - 30.0f) && now - s_lastSacrifice > 20.0f && wallRoom)
				{
					int pick = -1, pickKey = 1 << 30;
					for (int c = 1; c <= gpGlobals->maxClients; c++)
					{
						CBasePlayer *p = UTIL_PlayerByIndex(c);
						if (!p || !p->IsAlive() || p->m_iTeam != CT || !p->IsBot() || (p->pev->origin - mid).Make2D().IsLengthGreaterThan(600.0f))
							continue;
						const Runner &o = s_run[c];
						// (only one that has waited as long as it waits before going in itself: picked sooner, it didn't ask yet, and the
						// others kept picking it - toronto's walls stood shut a long while. The wait counts through a crate's detour while it's
						// back at the same wall now: jailbreak_b2's runners went for the hecrates below the tower's landings and back, each time
						// from nothing, and none ever waited long enough)
						float waited = o.clearSince > 0.0f ? now - o.clearSince : 0.0f;
						if (o.wallLink >= 0 && size_t(o.wallLink) < s_crateLinks.size() && now - o.wallSeenAt < 4.0f && o.wallSince <= now)
						{
							bool same = o.wallLink == link;
							for (int c1 : s_crateLinks[o.wallLink].crates)
								for (int c2 : s_crateLinks[link].crates)
									same = same || (c1 == c2 && LsDraceCrateKind(c1) == LSC_DEATH);
							if (same)
								waited = Q_max(waited, now - o.wallSince);
						}
						if (waited < Q_max(12.0f, 22.0f + 10.0f * (1.0f - static_cast<CCSBot *>(p)->LsAggro())))
							continue;
						// (not one holding a gun or an HE for it: that one's opening it the other way, and never walks in - picked, it left
						// toronto's left-corridor wall shut the round out with three runners waiting on it)
						// (an HE it can't throw there doesn't count - a blast that would throw someone off a drop or break a floor: toronto's big room
						// wall (#106) is beside the pit, the runner at its mouth held an HE it never threw, was never picked for holding it, and the
						// picks behind it in the lane never got past it: the round ran out, G16a214, and one in four to six rounds before)
						bool heUsable = p->HasNamedPlayerItem("weapon_hegrenade") && (!LsDraceOn() || (!DraceBlastByDrop(mid) && !DraceBlastBreaksFloor(mid)));
						if (!rideCol && (LsDraceGunReady(p) || heUsable))
							continue;
						// (nor one picked before this round that came back alive: it never asks again - picked again and again, toronto's
						// big room wall stood shut five minutes with two runners waiting at it)
						if (o.sacrificeUntil > RoundStart() && o.sacrificeUntil > now - 30.0f)	// (again after half a minute: once each, six runners at toronto's maze all came back and nobody was left to go)
							continue;
						// (Death Race: only one standing at a wall now, its own wall wait running - only that wait starts its walk in. A runner held
						// in the lane on the way kept the wall's wait counting and was picked, and never went: toronto's big room wall (#106) stood
						// shut the round out twice, everyone picking the runner in the lane behind them, F9a201/F9; drtest3 1073741824 off)
						if (LsDraceOn() && !Dr3Off(1073741824) && now - o.wallSeenAt > 1.5f)
							continue;
						// (one waiting at the wall's mouth, on its floor, first: from there the walk in reaches the crate - jailbreak_b2's pick
						// on the flight below the landing never got to it. One further off walks there along the course, picked only when
						// nobody waits at the mouth: toronto's lane queue stands far from its big room's wall)
						bool farMouth;
						{
							// (the mouth of the wall it waits at itself, when it waits at one: so every runner picks the same one - judged against
							// this link's mouth, simple's two holes in one row picked each other's waiter, neither the one picked, and nobody went
							// in for five minutes, a154)
							int ml = (LsDraceOn() && o.wallLink >= 0 && size_t(o.wallLink) < s_crateLinks.size() && now - o.wallSeenAt < 4.0f) ? o.wallLink : link;
							const CrateLink &ML = s_crateLinks[ml];
							float pf = p->pev->origin.z - ((p->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
							farMouth = (p->pev->origin - ML.a).Make2D().IsLengthGreaterThan(220.0f) || Q_fabs(pf - ML.a.z) > 40.0f;
						}
						// (who goes: one out of the race anyway - furthest behind, then the fewest crates and least health -
						// not the leader; the same answer for everyone waiting)
						// (Death Race: the one at the front of the wait - nearest the wall along the course - not the one furthest back: at
						// toronto's big room wall the waiters queue in a one-body lane, and a pick at the back can't get past the bodies in
						// front of it; it stood there till its time ran out, and the next pick was the back one again. At one wall "out of
						// the race anyway" means nothing - they're all stopped there)
						float behindBy = DraceToEnd(p);
						// (Death Race: the front is the one nearest the wall's crates themselves, not the one furthest along the course - at
						// toronto's big room wall (#106) the lane's area reads further along than the corner by the crate where the first
						// waiters stand, the pick was the runner in the lane behind them, it never got past their bodies, and every round
						// there that stalled ran out of time, F9; drtest3 1073741824 off)
						if (LsDraceOn() && !Dr3Off(1073741824))
						{
							float near = 1e9f;
							for (int cc : s_crateLinks[link].crates)
							{
								if (LsDraceCrateKind(cc) != LSC_DEATH || !LsDraceCrateLive(cc))
									continue;
								Vector lo, hi;
								LsDraceCrateBox(cc, &lo, &hi);
								float ox = Q_max(0.0f, Q_max(lo.x - p->pev->origin.x, p->pev->origin.x - hi.x)), oy = Q_max(0.0f, Q_max(lo.y - p->pev->origin.y, p->pev->origin.y - hi.y));
								near = Q_min(near, sqrtf(ox * ox + oy * oy));
							}
							if (near < 1e8f)
								behindBy = near;
						}
						int key = (farMouth ? 1000000000 : 0) + (LsDraceOn() ? int(Q_max(0.0f, behindBy) / 24.0f) : int(-Q_max(0.0f, behindBy) / 50.0f)) * 100000 + LsDracePicks(c) * 10000 + int(p->pev->health) * 10 + (c * 131 + seed * 17) % 10;
						if (key < pickKey)
						{
							pickKey = key;
							pick = c;
						}
					}
					if (cv_bot_ls_trace.value > 0.0f && now - r.sacNoteAt > 5.0f)
					{
						r.sacNoteAt = now;
						LsTraceNote(UTIL_VarArgs("drace: sacrifice pick %d (me %d), link %d rows %d, this wall %d, round %d", pick, idx, link, rows, s_wallSacs[link], s_sacrifices));
					}
					if (pick == idx)
					{
						s_lastSacrifice = now;
						s_sacrifices++;
						s_wallSacs[link]++;
						r.sacLink = link;
						r.sacSeed = seed;
						r.sacrificeUntil = now + (rideCol ? 40.0f : 8.0f);	// (a ride's: the button, the wait, the way down)
						LsTraceNote(rideCol ? "drace: rides into the death crates in the ride's way to open it" : "drace: walks into the wall to open it");
					}
				}
				else if (stalled > 40.0f && cv_bot_ls_trace.value > 0.0f && now - r.sacNoteAt > 10.0f)
				{
					r.sacNoteAt = now;
					LsTraceNote(UTIL_VarArgs("drace: no sacrifice yet - stalled %.0f, mine until %.0f (round %.0f), last %.0f ago, rows %d, this wall %d, round %d", stalled, r.sacrificeUntil, RoundStart(), now - s_lastSacrifice, rows, s_wallSacs[link], s_sacrifices));
				}
				if (now < r.sacrificeUntil && rideCol)
				{
					// (the ride code takes it from here: on at the spot the fewest are under - LsDraceRideSpot)
					r.holdUntil = 0.0f;
					LsWhy("drace: onto the ride to open the way down");
					return 1;
				}
				if (now < r.sacrificeUntil)
				{
					r.holdUntil = 0.0f;
					Run();
					// (into the very crates of this link: to its mouth first, then straight in along its line - a slant
					// from where it stood met the next column's crate and the link's own stayed: four sacrifices, no hole)
					const CrateLink &SL = s_crateLinks[link];
					Vector mouth(SL.a.x, SL.a.y, pev->origin.z);
					r.sacrificeIn = !((pev->origin - mouth).Make2D().IsLengthGreaterThan(20.0f) && (pev->origin - mid).Make2D().Length() > (SL.a - mid).Make2D().Length() - 8.0f);
					// (the walk to the mouth from up to 600 off took all eight seconds once: the eight count from the mouth,
					// twenty at most in all)
					if (!r.sacrificeIn && r.sacrificeUntil - now < 6.0f && now - s_lastSacrifice < 14.0f)
						r.sacrificeUntil = now + 6.0f;
					// (a long way off the mouth: there along the path - the course - not straight at it: toronto's pick 400 off its big room's
					// wall steered straight for it across the pit's corner, was held at the edge and stood there till its time ran out)
					// (closer, but the straight line to the mouth not floor at its own height all the way - jailbreak_b2's pick on the flight
					// under the first landing steered straight for the landing's mouth off the side of the stair, was held at the edge, then
					// fell under the flight: the path's way to it too, the stair walked)
					bool straight = true;
					if (!r.sacrificeIn)
					{
						Vector2D dl = (mouth - pev->origin).Make2D();
						float dlen = dl.Length(), feet = GetFeetZ();
						if (Q_fabs(SL.a.z - feet) > StepHeight + 2.0f)
							straight = false;
						for (float t = 16.0f; t < dlen && straight; t += 16.0f)
						{
							Vector q(pev->origin.x + dl.x / dlen * t, pev->origin.y + dl.y / dlen * t, pev->origin.z);
							float gz;
							Vector gn;
							if (!GroundBelow(q, HalfHumanHeight + StepHeight + 8.0f, &gz, &gn) || gz < feet - StepHeight - 4.0f || !HullFloorAt(q, feet, StepHeight + 8.0f))
								straight = false;
						}
					}
					if (!r.sacrificeIn && ((pev->origin - mouth).Make2D().IsLengthGreaterThan(120.0f) || (!straight && (pev->origin - mouth).Make2D().IsLengthGreaterThan(24.0f))))
					{
						// (a path to the mouth itself, not the course: simple's course goes on through the open hole in its wall, and a pick
						// sent along it never came to the shut part's mouth - picked again and again, a 247 s round on b100)
						Vector m2(SL.a.x, SL.a.y, SL.a.z + 2.0f);
						if (r.moveState != m_stateTimestamp || !HasPath() || (GetPathEndpoint() - m2).Make2D().IsLengthGreaterThan(48.0f))
						{
							MoveTo(&m2, FASTEST_ROUTE);
							r.moveState = m_stateTimestamp;
						}
						Run();
						LsWhy("drace: on to the wall to open it");
						return 0;
					}
					// (a crate standing up on a ledge - badday's start wall stands on a strip 48 over the floor: walked at, the runner met the
					// strip's side and never the crate, the wall shut the round long - jumped up into it, ducked for a high one)
					if (r.sacrificeIn && (pev->flags & FL_ONGROUND) && now - r.climbJumpAt > 1.0f)
					{
						float rise = lo.z - GetFeetZ();
						Vector2D toB = (SL.b - pev->origin).Make2D();
						float tb = toB.Length();
						float gapC = Q_max(Q_max(lo.x - pev->origin.x, pev->origin.x - hi.x), Q_max(lo.y - pev->origin.y, pev->origin.y - hi.y)) - 16.0f;
						if (rise > StepHeight && rise <= 58.0f && gapC < 40.0f && tb > 1.0f)
						{
							r.climbJumpAt = now;
							r.lowClimbAt = now;
							r.blockDir = toB / tb;
							r.blockUntil = now + 0.7f;
							if (rise > 36.0f)
								r.duckUntil = now + 0.8f;
							LsTraceNote(UTIL_VarArgs("drace: jumps up into the death crate %.0f up to open the wall", rise));
						}
					}
					LsSteer(r.sacrificeIn ? Vector(SL.b.x, SL.b.y, pev->origin.z) : mouth);
					LsWhy("drace: walks into the death crate to open the wall");
					return 1;
				}
				LsWhy("drace: waits for the death crates in the way to go");
				// (no gun: up to the wall's mouth to wait, on its floor - not wherever it first saw the crates: jailbreak_b2's runners
				// waited on the flight below the landing, and the one picked to walk in from there never got to the crate)
				const CrateLink &WL = s_crateLinks[link];
				if (WL.ride < 0 && now >= r.sacrificeUntil && ((pev->origin - WL.a).Make2D().IsLengthGreaterThan(150.0f) || Q_fabs(GetFeetZ() - WL.a.z) > 30.0f))
				{
					// (unless the way there is full of others waiting at it: then here, behind them - simple's runners at its wall stood in
					// the crowd neither walking on nor waiting, four "stuck" a round)
					float mineD = (pev->origin - WL.a).Make2D().Length();
					bool crowd = false;
					for (int c = 1; c <= gpGlobals->maxClients && !crowd; c++)
					{
						CBasePlayer *p = UTIL_PlayerByIndex(c);
						crowd = p && p != this && p->IsAlive() && p->m_iTeam == CT && (p->pev->origin - pev->origin).IsLengthLessThan(96.0f)
							&& (p->pev->origin - WL.a).Make2D().Length() < mineD - 8.0f;
					}
					if (!crowd)
					{
						r.holdUntil = 0.0f;
						break;
					}
					wallWhy = "wall crowd";
				}
			}
			// (a ride's wall: waited for where it's boarded, not out on the ride, nor walked at along the ride's link - the path's next
			// step; further off, on along the course to there)
			if (RW.ride >= 0 && (rideCol || !gun))
			{
				if (dMouth > 150.0f)
				{
					r.holdUntil = 0.0f;
					return -1;
				}
				r.holdUntil = now + 0.25f;
				r.holdLook = mid;
				if (dMouth > 20.0f)
				{
					r.stepTo = Vector(RW.a.x, RW.a.y, pev->origin.z);
					r.stepUntil = now + 0.3f;
				}
				r.moveState = -1.0f;
				LsDraceHeld(idx, "ride wall");
				return 1;
			}
			r.holdUntil = now + 0.25f;
			r.holdLook = mid;
			// (too close to shoot it safely, or to wait: back off a little - onto floor about as high, not off a stair's side)
			// (an HE in hand: back to where it's thrown from - it's thrown from 200 out; held at 150 it was never thrown, and toronto's
			// start wall stood shut the round out, its HE holders never picked to walk in either)
			if (d < (gun ? 100.0f : HasNamedPlayerItem("weapon_hegrenade") ? 215.0f : 150.0f))
			{
				Vector back = pev->origin + Vector(away.x, away.y, 0.0f) * 64.0f;
				float bz;
				Vector bn;
				if (!LsDraceOn() || (GroundBelow(back, HalfHumanHeight + 40.0f, &bz, &bn) && Q_fabs(bz - GetFeetZ()) < 40.0f))
				{
					r.stepTo = back;
					r.stepUntil = now + 0.25f;
				}
				else if (!gun && HasNamedPlayerItem("weapon_hegrenade"))
					r.heNoRoomAt = now;
			}
			r.moveState = -1.0f;
			LsDraceHeld(idx, wallWhy);
			return 1;
		}
	}
	// (a moment in a lane's queue or off a step isn't the wait over: dustrun's runners went between the two at its maze's
	// mouth and never counted the 12 s a sacrifice waits for)
	if (now - r.clearLastAt > 3.0f)
		r.clearSince = 0.0f;

	// a good crate near the line
	if (r.crateGoal >= LsDraceCrateCount())
		r.crateGoal = -1;
	if (r.gateWait >= int(s_gates.size()))
		r.gateWait = -1;
	if (r.crateGoal >= 0)
	{
		if (!LsDraceCrateLive(r.crateGoal) || now > r.crateUntil)
		{
			// (still there: no way to it from here - not again for a while)
			if (LsDraceCrateLive(r.crateGoal))
			{
				r.badCrate[r.badNext] = r.crateGoal;
				r.badUntil[r.badNext] = now + 25.0f;
				r.badNext = (r.badNext + 1) % 4;
			}
			r.crateGoal = -1;
			r.moveState = -1.0f;
			r.waypoint = -1;
			r.crateNextAt = now + 0.6f;
		}
		else
			return 0;
	}
	// (on its feet on the floor it knows it's on: a pick made in the air, just over abo's pool, pathed from the pool's
	// area - back to its edge and in again)
	if (now >= r.crateNextAt && r.gateWait < 0 && (pev->flags & FL_ONGROUND) && m_lastKnownArea && m_lastKnownArea->Contains(&pev->origin))
	{
		r.crateNextAt = now + RANDOM_FLOAT(0.3f, 0.5f);
		int c = LsDraceCratePick(myToEnd, front);
		if (c >= 0)
		{
			Vector lo, hi;
			LsDraceCrateBox(c, &lo, &hi);
			Vector to = DraceCrateApproach(c, pev->origin);
			MoveTo(&to, FASTEST_ROUTE);
			r.moveState = m_stateTimestamp;
			r.waypoint = -1;
			Run();
			r.crateGoal = c;
			r.crateUntil = now + (to - pev->origin).Length() / 200.0f + 1.5f;
			LsTraceNote(UTIL_VarArgs("drace: goes for a %s", LsDraceKindName(LsDraceCrateKind(c))));
			LsWhy("drace: a crate");
			return 0;
		}
	}
	return -1;
}

// The terrorist working the traps
bool CCSBot::LsDrActivatorTick()
{
	Activator &a = s_act;
	float now = gpGlobals->time;
	float rs = RoundStart();
	if (a.roundStart != rs)
	{
		a = Activator();
		a.roundStart = rs;
		float skill = LsSkill();
		// (a person's reaction at a trap button: about a fifth to two fifths of a second, slower now and then)
		a.react = RANDOM_FLOAT(0.2f, 0.4f) + (RANDOM_LONG(1, 100) <= 15 ? RANDOM_FLOAT(0.2f, 0.5f) : 0.0f) - 0.05f * skill;
		float centre = RANDOM_FLOAT(0.25f, 0.55f);
		float spread = 0.35f - 0.2f * skill;
		a.leadLo = Q_max(0.05f, centre - spread * 0.5f);
		a.leadHi = centre + spread * 0.5f;
		a.greed = RANDOM_LONG(0, 70);
		a.patience = RANDOM_LONG(25, 80);
		a.nextPressAt = now + 3.0f;
		for (Trap &t : s_traps)
			t.usedThisRound = false;
	}
	// (runners stood at a gate only he can open: back from the fight to open it - temple's runners waited at its
	// second gate while he'd gone to fight)
	if (a.fighting)
		for (const DoorLink &dl : s_doorLinks)
		{
			if (dl.trap >= 0 || dl.trapT < 0 || size_t(dl.trapT) >= s_traps.size() || !DoorShut(dl) || !ButtonReady(s_traps[dl.trapT]))
				continue;
			for (int i = 1; i <= gpGlobals->maxClients && a.fighting; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (p && p->IsAlive() && p->m_iTeam == CT && (p->pev->origin - dl.at).Make2D().IsLengthLessThan(260.0f))
					a.fighting = false;
			}
		}
	if (a.fighting || IsOnLadder())
		return false;
	// (a runner close by, in sight: a fight; one seen across the course doesn't take it off its
	// button - the traps are the job)
	if (IsAttacking() || m_isEnemyVisible)
	{
		CBasePlayer *pEnemy = GetEnemy();
		if (pEnemy && (pEnemy->pev->origin - pev->origin).IsLengthLessThan(350.0f))
			return false;
		StopAttacking();
		IgnoreEnemies(0.5f);
	}

	// the runners
	CBasePlayer *runners[MAX_CLIENTS];
	float prog[MAX_CLIENTS];
	int count = 0;
	float lead = -1.0f, rear = 1e9f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || p->m_iTeam != CT)
			continue;
		runners[count] = p;
		prog[count] = Progress(p->pev->origin);
		lead = Q_max(lead, prog[count]);
		if (prog[count] >= 0.0f)
			rear = Q_min(rear, prog[count]);
		count++;
	}
	if (!count)
		return false;

	// a gate only it can open - a shut door between runners and the rest of the course, its button on its side - with
	// runners stood at it: opened for them after a moment, as the rules of the game have it (the round goes nowhere
	// else). Temple's second gate in the top corridor kept its runners there for whole rounds
	{
		int gateDoor = -1;
		for (size_t k = 0; k < s_doorLinks.size() && gateDoor < 0; k++)
		{
			const DoorLink &dl = s_doorLinks[k];
			int opener = dl.trap >= 0 ? -1 : dl.trapT;	// (one the runners get to, they open)
			if (opener < 0 || size_t(opener) >= s_traps.size() || !DoorShut(dl))
				continue;
			const Trap &t = s_traps[opener];
			if (!t.reachT || !t.button || !ButtonReady(t))
				continue;
			for (int c = 0; c < count && gateDoor < 0; c++)
			{
				CBasePlayer *p = runners[c];
				// (stood by it, not passing: a runner that can get to the button itself opens it)
				if ((p->pev->origin - dl.at).Make2D().IsLengthLessThan(260.0f) && !p->pev->velocity.Make2D().IsLengthGreaterThan(120.0f)
					&& (p->pev->origin - t.spot).IsLengthGreaterThan(200.0f))
					gateDoor = int(k);
			}
		}
		if (gateDoor != a.gateDoor)
		{
			a.gateDoor = gateDoor;
			a.gateSince = now;
			a.gateAfter = RANDOM_FLOAT(1.5f, 4.0f) + 3.0f * float(a.greed) / 70.0f;
		}
		if (gateDoor >= 0 && now - a.gateSince > a.gateAfter && !a.gate && !DrOff(8))
		{
			a.gate = true;
			a.target = s_doorLinks[gateDoor].trapT;
			a.pickAt = now + 30.0f;
			a.seenAt = 0.0f;
			a.saving = false;
			a.pressAt = -1.0f;
			a.fighting = false;
			LsWhy("deathrun: opens the gate for them");
		}
		if (a.gate && (gateDoor < 0 || a.target < 0))
		{
			a.gate = false;
			a.target = -1;
			a.pickAt = now;
		}
	}

	// nearly through, or nothing left ahead of them: now and then it leaves the buttons to fight
	bool anyAhead = false, aheadOfLead = false;
	for (const Trap &t : s_traps)
		if (!t.usedThisRound && t.reachT && t.progress >= 0.0f && t.progress > rear - 100.0f)
		{
			anyAhead = true;
			if (t.progress > lead - 100.0f)
				aheadOfLead = true;
		}
	// ("nearly through" only with no trap of his still ahead of the leader: deathrun_death's last traps sit at its course's
	// very end, and leaving at 85% of the way he left them every round before anyone stepped in - not one press in 13 rounds)
	if (((lead > 0.85f * s_course && !aheadOfLead) || !anyAhead) && now >= a.decideFightAt && !a.gate)
	{
		a.decideFightAt = now + 3.0f;
		if (!anyAhead || RANDOM_FLOAT(0.0f, 1.0f) < 0.25f + 0.5f * LsAggro())
		{
			a.fighting = true;
			a.target = -1;
			LsWhy("deathrun: leaves the traps to fight");
			return false;
		}
	}

	// which trap: the first one coming up that it can get to before the runners do
	if (a.target >= int(s_traps.size()))
		a.target = -1;
	if (a.target < 0 || now >= a.pickAt || s_traps[a.target].usedThisRound)
	{
		a.pickAt = now + 1.0f;
		int best = -1, late = -1;
		float bestProg = 1e9f, bestSpare = -1e9f;
		for (size_t ti = 0; ti < s_traps.size(); ti++)
		{
			const Trap &t = s_traps[ti];
			if (t.usedThisRound || !t.reachT || t.progress < 0.0f || !t.button)
				continue;
			// (runners still to come to it)
			if (t.progress < rear - 100.0f)
				continue;
			float ahead = Q_max(0.0f, t.progress - lead);
			float travel = (pev->origin - t.spot).Length() * 1.3f / 250.0f;
			float spare = ahead / 230.0f - travel;
			bool there = (pev->origin - t.spot).Make2D().IsLengthLessThan(150.0f);
			if ((spare > 0.5f || there) && t.progress < bestProg)
			{
				bestProg = t.progress;
				best = int(ti);
			}
			if (spare > bestSpare)
			{
				bestSpare = spare;
				late = int(ti);
			}
		}
		if (best < 0)
			best = late;
		if (best != a.target)
		{
			a.target = best;
			a.seenAt = 0.0f;
			a.saving = false;
			a.pressAt = -1.0f;
		}
	}
	if (a.target < 0)
		return false;
	Trap &t = s_traps[a.target];

	// to its button
	if ((pev->origin - t.spot).Make2D().IsLengthGreaterThan(48.0f) || Q_fabs(pev->origin.z - HalfHumanHeight - t.spot.z) > 60.0f)
	{
		bool headed = IsMovingTo() && Q_fabs(m_stateTimestamp - a.moveState) < 0.05f && (a.moveTo - t.spot).IsLengthLessThan(8.0f);
		if (!headed)
		{
			a.moveTo = t.spot;
			MoveTo(&t.spot, FASTEST_ROUTE);
			a.moveState = m_stateTimestamp;
			Run();
			LsWhy("deathrun: to a trap button");
		}
		return false;
	}

	// there: watch for runners and press it (dr_bot_traps' activator, as a player)
	if (a.pressAt > 0.0f)
	{
		// (it went: spent for the round; still up after a moment: closer, and again)
		if (!ButtonReady(t))
		{
			t.usedThisRound = true;
			a.pressAt = -1.0f;
			a.target = -1;
			a.seenAt = 0.0f;
			a.nextPressAt = now + 1.5f + RANDOM_FLOAT(0.0f, 1.0f);
			LsWhy("deathrun: pressed");
			return true;
		}
		if (now - a.pressAt > 1.5f)
		{
			a.pressAt = -1.0f;
			t.usedThisRound = true;	// (can't work it from here: given up)
			a.target = -1;
		}
		return true;
	}
	if (!ButtonReady(t))
		return true;
	if (a.gate)
	{
		a.pressAt = now;
		LsWhy("deathrun: opens the gate");
		return true;
	}
	if (now < a.nextPressAt)
		return true;

	const float radius = 48.0f;
	int coming = 0, in = 0;
	bool ctAtButton = false;
	float leadT = RANDOM_FLOAT(a.leadLo, a.leadHi);
	for (int c = 0; c < count; c++)
	{
		CBasePlayer *p = runners[c];
		if ((p->pev->origin - t.btn).IsLengthLessThan(120.0f))
		{
			ctAtButton = true;
			break;
		}
		Vector ahead = p->pev->origin + p->pev->velocity * leadT;
		bool isIn = InTrap(t, ahead, radius);
		bool isNear = isIn || InTrap(t, p->pev->origin, 400.0f);
		coming += isNear ? 1 : 0;
		in += isIn ? 1 : 0;
	}
	if (ctAtButton || !coming)
	{
		a.seenAt = 0.0f;
		a.saving = false;
		return true;
	}
	if (a.seenAt == 0.0f)
	{
		// (not watching every moment: noticed now, or a little late)
		a.seenAt = RANDOM_LONG(1, 100) <= 75 ? now : now + RANDOM_FLOAT(0.8f, 2.0f);
		// (one out in front, plenty behind: a patient one lets him by and saves it for them)
		a.saving = coming == 1 && count - coming >= 2 && RANDOM_LONG(1, 100) <= a.patience;
		return true;
	}
	if (a.saving || now - a.seenAt < a.react || !in)
		return true;
	// (greedy: more on the way, hold it a little longer)
	if (in < coming && now - a.seenAt < 2.5f && RANDOM_LONG(1, 100) <= a.greed)
		return true;
	// (a moment of doubt)
	if (RANDOM_LONG(1, 100) <= 6)
	{
		a.seenAt = now;
		return true;
	}
	// (now and then a press a little early - the runner a step short of it, the trap goes off in front of him - or late)
	if (RANDOM_LONG(1, 100) <= 8)
		a.react += RANDOM_FLOAT(0.3f, 0.6f);
	a.pressAt = now;
	LsWhy("deathrun: presses");
	return true;
}

// After the state machine: a runner waiting, the activator by its button (stepping up to it,
// looking at it, pressing use)
void CCSBot::LsDrPostUpdate()
{
	if (!LsDrOn() || !(s_ready && s_navLoads == g_lsNavLoads) || !IsAlive() || IsAttacking())
		return;
	float now = gpGlobals->time;
	int idx = entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	if (m_iTeam == CT)
	{
		Runner &r = s_run[idx];
		if ((r.done && !r.endHold) || now >= r.holdUntil || m_isEnemyVisible)
			return;
		LsHoldStill();	// (a hold keeps its trigger and use keys: ClearMovement let go of them, door buttons were never shot)
		// (a long wait - a shut gate, the course's end - isn't standing like a post: after 8 s it mills about, a few steps to
		// floor nearby that holds and back, looking round, as people do waiting; temple's runners stood at its second gate for
		// four minutes; drtest2 65536 off)
		if (now - r.holdSeenAt > 0.6f)
			r.holdStartAt = now;
		r.holdSeenAt = now;
		if (!Dr2Off(65536) && now - r.holdStartAt > 8.0f && (pev->flags & FL_ONGROUND))
		{
			if (now >= r.millNext)
			{
				r.millNext = now + RANDOM_FLOAT(3.0f, 6.0f);
				r.millUntil = 0.0f;
				float ang = RANDOM_FLOAT(0.0f, 2.0f * float(M_PI));
				for (int k = 0; k < 6 && r.millUntil <= 0.0f; k++, ang += 1.05f)
				{
					float dist = RANDOM_FLOAT(40.0f, 90.0f);
					Vector to(pev->origin.x + cosf(ang) * dist, pev->origin.y + sinf(ang) * dist, pev->origin.z);
					TraceResult tr;
					UTIL_TraceHull(pev->origin, to, ignore_monsters, human_hull, edict(), &tr);
					if (tr.flFraction < 1.0f || tr.fStartSolid)
						continue;
					bool ok = true;
					for (float f = 0.25f; f <= 1.0f && ok; f += 0.25f)
					{
						float gz;
						Vector gn;
						Vector q = pev->origin + (to - pev->origin) * f;
						ok = GroundBelow(q, HalfHumanHeight + StepHeight + 4.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(q.x, q.y, gz))
							&& gz > pev->origin.z - HalfHumanHeight - StepHeight;
						// (and a body's width either side of the way still floor: not along a lip)
						for (float side : { -20.0f, 20.0f })
						{
							Vector2D dd = (to - pev->origin).Make2D().Normalize();
							Vector qs(q.x - dd.y * side, q.y + dd.x * side, q.z);
							ok = ok && GroundBelow(qs, HalfHumanHeight + StepHeight + 4.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(qs.x, qs.y, gz));
						}
					}
					if (ok)
					{
						r.millTo = to;
						r.millUntil = now + 1.2f;
					}
				}
			}
			if (now < r.millUntil)
			{
				MoveTowardsPosition(&r.millTo);
				ResetStuckMonitor();
				Vector look = r.millTo + Vector(0, 0, HalfHumanHeight);
				SetLookAt("Loner-Strike: deathrun mills about", &look, PRIORITY_MEDIUM, 0.5f);
				return;
			}
		}
		// (waiting on a floor that carries you - a conveyor, a push, a moving platform's edge - isn't
		// standing still: walk against the drift so the wait doesn't end in the pit it carries you to)
		Vector2D drift = pev->basevelocity.Make2D();
		// (a push trigger's shove isn't always in basevelocity when it looks: the creep itself, standing with no keys,
		// is the drift - temple's spawn floor pushes toward the lava at 15, and runners waiting for the strip's trap at
		// its edge crept off it, a third of all deaths there)
		if (!DrOff(512) && !drift.IsLengthGreaterThan(1.0f) && pev->velocity.Make2D().IsLengthGreaterThan(5.0f) && pev->velocity.Make2D().IsLengthLessThan(60.0f))
			drift = pev->velocity.Make2D();
		if (drift.IsLengthGreaterThan(1.0f) && (pev->flags & FL_ONGROUND))
		{
			Vector2D up = -drift.Normalize() * 48.0f;
			Vector against(pev->origin.x + up.x, pev->origin.y + up.y, pev->origin.z);
			MoveTowardsPosition(&against);
		}
		ResetStuckMonitor();
		// (Death Race: a step while it holds - backing off a death crate, up to a button's face)
		if (now < r.stepUntil)
			MoveTowardsPosition(&r.stepTo);
		// (Death Race: a button - the finish, the start - looked at and used, from within reach)
		CBaseEntity *pBtn = r.pressBtn;
		if (now < r.pressUntil && pBtn)
		{
			Vector c = pBtn->Center(), o = pev->origin, lo = pBtn->pev->absmin, hi = pBtn->pev->absmax;
			Vector gap(Q_max(Q_max(lo.x - o.x, 0.0f), o.x - hi.x), Q_max(Q_max(lo.y - o.y, 0.0f), o.y - hi.y), Q_max(Q_max(lo.z - o.z, 0.0f), o.z - hi.z));
			SetLookAt("Loner-Strike: drace button", &c, PRIORITY_HIGH, 0.5f, false, 3.0f);
			UTIL_MakeVectors(pev->v_angle);
			Vector to = (c - (o + pev->view_ofs)).Normalize();
			// (pressed and let go, think by think: a button takes the press, not use held down)
			if (DotProduct(to, gpGlobals->v_forward) > 0.9f && gap.Length() <= 60.0f)
			{
				if (!r.useDown)
					UseEnvironment();
				r.useDown = !r.useDown;
			}
			// (Death Race: right under it and only a jump's height short - abo's winbut sits 146 over the slope below it: a jump, and
			// the use at its top, as people press it)
			else if (LsDraceOn() && (pev->flags & FL_ONGROUND) && lo.z > o.z && Vector2D(gap.x, gap.y).Length() < 48.0f
				&& Vector(gap.x, gap.y, Q_max(0.0f, gap.z - 44.0f)).Length() <= 60.0f && DotProduct(to, gpGlobals->v_forward) > 0.8f)
			{
				Jump(MUST_JUMP);
			}
			return;
		}
		SetLookAt("Loner-Strike: deathrun wait", &r.holdLook, PRIORITY_MEDIUM, 0.5f);
		return;
	}
	if (m_iTeam != TERRORIST || s_act.fighting || s_act.target < 0 || s_act.target >= int(s_traps.size()))
		return;
	Activator &a = s_act;
	Trap &t = s_traps[a.target];
	if ((pev->origin - t.spot).Make2D().IsLengthGreaterThan(48.0f) || Q_fabs(pev->origin.z - HalfHumanHeight - t.spot.z) > 60.0f)
		return;
	CBaseEntity *pBtn = t.button;
	if (!pBtn)
		return;
	ClearMovement();
	ResetStuckMonitor();
	// within use reach: the button's box within 56 units of where it stands
	Vector o = pev->origin, lo = pBtn->pev->absmin, hi = pBtn->pev->absmax;
	Vector gap(Q_max(Q_max(lo.x - o.x, 0.0f), o.x - hi.x), Q_max(Q_max(lo.y - o.y, 0.0f), o.y - hi.y), Q_max(Q_max(lo.z - o.z, 0.0f), o.z - hi.z));
	if (gap.Length() > 52.0f)
	{
		Vector step(t.btn.x, t.btn.y, pev->origin.z);
		MoveTowardsPosition(&step);
	}
	SetLookAt("Loner-Strike: trap button", &t.btn, PRIORITY_HIGH, 0.5f, false, 3.0f);
	if (a.pressAt > 0.0f)
	{
		// (looking at it - within the use cone - then use)
		UTIL_MakeVectors(pev->v_angle);
		Vector to = (t.btn - (pev->origin + pev->view_ofs)).Normalize();
		if (DotProduct(to, gpGlobals->v_forward) > 0.9f && gap.Length() <= 60.0f)
			UseEnvironment();
	}
}

// In path movement: the next stretch crosses a gap (a jump, armed for LsDrDrive), goes through a
// teleport (walk into it), or onto a floor that isn't there now (wait at the edge)
static bool LsDrSeparated(const CNavArea *a, const CNavArea *b)
{
	const Extent *ea = a->GetExtent(), *eb = b->GetExtent();
	float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x);
	float dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	return Q_max(dx, dy) > 10.0f;
}

// The floor there now (the nearest point pulled a little way in - an area's edge can be a block's
// edge - or its middle); stay: still under that point in that many seconds (a platform moving
// along, a train, something turning: where it'll be by then)
static bool LsDrFloorThere(const CNavArea *area, const Vector &nearPos, float stay = 0.0f)
{
	Vector p;
	area->GetClosestPointOnArea(&nearPos, &p);
	const Vector *c = area->GetCenter();
	Vector flat(c->x, c->y, p.z);
	float toMid = (flat - p).Length();
	Vector in = toMid > 0.5f ? p + (flat - p) * (Q_min(12.0f, toMid) / toMid) : p;
	Vector spots[2] = { in, *c };
	for (int k = 0; k < 2; k++)
	{
		float z;
		Vector n;
		edict_t *hit = nullptr;
		if (!GroundBelow(Vector(spots[k].x, spots[k].y, area->GetZ(&spots[k]) + 40.0f), 100.0f, &z, &n, &hit))
		{
			// (the look starts inside a shut door standing in a doorway - starwars' start door: its floor read as gone and
			// runners waited at the door for a floor that was there. The door's its own business)
			{
				TraceResult st;
				Vector at(spots[k].x, spots[k].y, area->GetZ(&spots[k]) + 40.0f);
				UTIL_TraceLine(at, at - Vector(0, 0, 1.0f), ignore_monsters, dont_ignore_glass, nullptr, &st);
				if (st.fStartSolid && st.pHit && (FClassnameIs(VARS(st.pHit), "func_door") || FClassnameIs(VARS(st.pHit), "func_door_rotating")))
					return true;
			}
			// (Zombie Escape: a ramp of player clip, over stairs or on its own - a line goes through it, a body stands on it:
			// ze_dustwood_lb's humans waited at the foot of one for its floor)
			if (LsZeOn())
			{
				TraceResult tr;
				float az = area->GetZ(&spots[k]);
				// (or water under where the floor was: dropped into and swum - ze_armyescape_b10_v2's hatch over the pump room
				// (*26, shot out) has only the pool 92 under it, and the humans stood at its edge waiting for the floor, 5% of
				// their traced time)
				UTIL_TraceLine(Vector(spots[k].x, spots[k].y, az + 8.0f), Vector(spots[k].x, spots[k].y, az - 400.0f), ignore_monsters, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f && POINT_CONTENTS(tr.vecEndPos + Vector(0, 0, 4.0f)) == CONTENTS_WATER)
					return true;
				UTIL_TraceHull(Vector(spots[k].x, spots[k].y, az + 18.0f + 30.0f), Vector(spots[k].x, spots[k].y, az + 18.0f - 30.0f), ignore_monsters, head_hull, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f && (FNullEnt(tr.pHit) || tr.pHit == INDEXENT(0)))
					return true;
			}
			continue;
		}
		if (stay <= 0.0f || !hit || FNullEnt(hit) || hit == INDEXENT(0))
			return true;
		entvars_t *pv = VARS(hit);
		if (pv->avelocity.Length() > 1.0f)
		{
			// (spinning about its own upright axis - a turning pillar, a spinning disc - it's floor near the
			// axis all the time: the circle inside it doesn't move. Tipping or swinging: not to jump onto)
			bool yawOnly = Q_fabs(pv->avelocity.x) < 1.0f && Q_fabs(pv->avelocity.z) < 1.0f;
			float inner = 0.35f * Q_min(pv->size.x, pv->size.y) - 4.0f;	// (size may be its turning box: up to 1.41x)
			if (yawOnly && inner > 8.0f && (spots[k] - pv->origin).Make2D().IsLengthLessThan(inner))
				return true;
			// (further out: floor there at every turn - the same radius, a little more, all the way round on the same thing - is
			// floor all the time: a full square top's corner circle. deathrun_death's turning pillars: the learned landing 44 out
			// on a 96 square read as gone and runners waited on the start platform for good)
			if (yawOnly)
			{
				Vector2D off = (spots[k] - pv->origin).Make2D();
				float rad = off.Length() + 6.0f;
				bool all = rad < 0.75f * Q_max(pv->size.x, pv->size.y);
				for (int a = 0; a < 16 && all; a++)
				{
					float ang = a * float(M_PI) / 8.0f;
					Vector q(pv->origin.x + rad * cosf(ang), pv->origin.y + rad * sinf(ang), area->GetZ(&spots[k]) + 40.0f);
					float qz;
					Vector qn;
					edict_t *qh = nullptr;
					all = GroundBelow(q, 100.0f, &qz, &qn, &qh) && qh == hit && Q_fabs(qz - z) < 4.0f;
				}
				if (all)
					return true;
			}
			continue;
		}
		if (pv->velocity.Length() < 1.0f)
			return true;
		Vector shift = pv->velocity * stay;
		Vector at = spots[k] - shift;
		if (at.x >= pv->absmin.x + 8.0f && at.x <= pv->absmax.x - 8.0f && at.y >= pv->absmin.y + 8.0f && at.y <= pv->absmax.y - 8.0f)
			return true;
	}
	return false;
}

// Floors that come and go (platforms, trap floors, turning stones), per area, by anyone this map:
// when it was last there, when it went, the longest it's been seen gone before it came back, and
// whether it was seen moving. A wait lasts as long as the evidence says it comes back: its own
// cycle (and a bit), 8 s for a floor never seen to move or return - then it's gone: another way
struct FloorLog { float there = -999.0f, goneSince = -1.0f, cycle = 0.0f, walked = -999.0f; bool moves = false, breaks = false; };
static std::vector<FloorLog> s_floorLog;

static void LsDrFloorSeen(const CNavArea *area, bool there, bool moving = false, bool breaks = false)
{
	int i = Index(area);
	if (i < 0)
		return;
	if (s_floorLog.size() != s_areas.size())
		s_floorLog.assign(s_areas.size(), FloorLog());
	FloorLog &f = s_floorLog[i];
	float now = gpGlobals->time;
	if (f.there > now)
		f = FloorLog();	// (a new map: the clock went back)
	f.moves = f.moves || moving;
	f.breaks = f.breaks || breaks;
	if (there)
	{
		if (f.goneSince >= 0.0f && !f.breaks)	// (a breakable's back at the next round: no cycle)
		{
			f.cycle = Q_max(f.cycle, now - f.goneSince);
			f.moves = true;
		}
		f.goneSince = -1.0f;
		f.there = now;
	}
	else if (f.goneSince < 0.0f)
		f.goneSince = now;
}

// (Death Race: a runner stood on this area's floor at its height lately - it's there, whatever the look finds: seaside's area 860 (25 across, in
// the pillar field by 1500 -1360) is floor the look never sees, and runners that came down beside it on 859 "waited for the floor" the round out,
// G16, while the field walked over it)
static void LsDrFloorWalkedMark(CBasePlayer *p, const CNavArea *area)
{
	int i = Index(area);
	if (i < 0 || !(p->pev->flags & FL_ONGROUND) || p->pev->waterlevel >= 2)
		return;
	if (s_floorLog.size() != s_areas.size())
		s_floorLog.assign(s_areas.size(), FloorLog());
	float feet = p->pev->origin.z - ((p->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	if (area->IsOverlapping(&p->pev->origin) && Q_fabs(area->GetZ(&p->pev->origin) - feet) < 10.0f)
		s_floorLog[i].walked = gpGlobals->time;
}

static bool LsDrFloorWalked(const CNavArea *area)
{
	int i = Index(area);
	// (only a floor the look has never found there, that isn't seen to move or break: a floor it sees come and go is the look's business)
	return LsDraceOn() && i >= 0 && size_t(i) < s_floorLog.size() && s_floorLog[i].there < -900.0f && !s_floorLog[i].moves && !s_floorLog[i].breaks
		&& s_floorLog[i].walked <= gpGlobals->time && gpGlobals->time - s_floorLog[i].walked < 30.0f;
}

static float LsDrFloorPatience(const CNavArea *area)
{
	int i = Index(area);
	if (i < 0 || size_t(i) >= s_floorLog.size())
		return 8.0f;
	const FloorLog &f = s_floorLog[i];
	if (f.breaks)
		return 2.0f;	// (a broken floor doesn't come back this round: no waiting for it)
	// (Death Race: a floor never seen there, that doesn't move or break - static floor the look misses at the area's point: no 8 s wait
	// for it to come. seaside's runners at 1500 -1300 waited "for the floor" of area 860 (2047 -> 860) on every arrival, a cluster of
	// real stucks when the field came together, F9; drtest3 256 off)
	if (LsDraceOn() && !Dr3Off(256) && !f.moves && f.there < -900.0f)
		return 2.0f;
	if (f.cycle > 0.0f)
		return Q_min(30.0f, 1.3f * f.cycle + 1.0f);
	return 8.0f;
}

static bool LsDrFloorBroke(const CNavArea *area)
{
	int i = Index(area);
	return i >= 0 && size_t(i) < s_floorLog.size() && s_floorLog[i].breaks;
}

// Is the floor under this area a breakable (a trap floor that, once broken, is gone for the round)
static bool LsDrFloorBreakable(const CNavArea *area)
{
	const Vector *c = area->GetCenter();
	float z;
	Vector n;
	edict_t *hit = nullptr;
	if (!GroundBelow(Vector(c->x, c->y, c->z + 40.0f), 100.0f, &z, &n, &hit) || !hit || FNullEnt(hit) || hit == INDEXENT(0))
		return false;
	return FClassnameIs(VARS(hit), "func_breakable");
}

// Is the floor under this spot a moving thing right now (a train, a turning door)
static bool LsDrFloorMoving(const CNavArea *area)
{
	const Vector *c = area->GetCenter();
	float z;
	Vector n;
	edict_t *hit = nullptr;
	if (!GroundBelow(Vector(c->x, c->y, c->z + 40.0f), 100.0f, &z, &n, &hit) || !hit || FNullEnt(hit) || hit == INDEXENT(0))
		return false;
	return VARS(hit)->velocity.Length() > 1.0f || VARS(hit)->avelocity.Length() > 1.0f;
}

// Floor all along the straight line from a runner toward a point (the jump's landing), up to the gap's edge (along d, at edgeAlong): no hole, no
// deadly floor, no drop on the way
// The door link for a door piece hit on the way: the piece itself, or another of a door by one name - one whose button
// is known first (starwars' four start-door pieces: the one met wasn't the one matched to the button, nobody went to it)
static int LsDrDoorLinkFor(edict_t *hit)
{
	int best = -1;
	for (size_t k = 0; k < s_doorLinks.size(); k++)
	{
		CBaseEntity *pDoor = s_doorLinks[k].door;
		if (!pDoor || !(pDoor->edict() == hit || (!FStringNull(pDoor->pev->targetname) && !FStringNull(hit->v.targetname)
			&& FStrEq(STRING(pDoor->pev->targetname), STRING(hit->v.targetname)) && DoorPieceOf(pDoor, CBaseEntity::Instance(hit)))))
			continue;
		if (s_doorLinks[k].trap >= 0)
			return int(k);
		if (best < 0)
			best = int(k);
	}
	return best;
}

static bool LsDrFloorAlong(const Vector &from, const Vector &to, const Vector2D &d, float edgeAlong)
{
	Vector2D line = (to - from).Make2D();
	float len = line.Length();
	if (len < 1.0f)
		return true;
	line = line / len;
	float feet = from.z - HalfHumanHeight;
	for (float a = 16.0f; a < len; a += 16.0f)
	{
		Vector q(from.x + line.x * a, from.y + line.y * a, from.z);
		if (DotProduct(q.Make2D(), d) > edgeAlong - 8.0f)
			break;	// (at the edge: the jump's own business from there)
		float z;
		Vector n;
		if (!GroundBelow(q, HalfHumanHeight + StepHeight + 24.0f, &z, &n) || z < feet - StepHeight - 4.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
			return false;
	}
	return true;
}

// (trace: why a gap link close ahead isn't armed - a few times a second, to tell a missed arming from a stock jump)
static void LsDrNoArm(CCSBot *bot, Runner &r, const char *why, const CNavArea *A, const CNavArea *B)
{
	float now = gpGlobals->time;
	if (cv_bot_ls_trace.value <= 0.0f || now - r.noArmNoteAt < 0.25f)
		return;
	Vector bp;
	B->GetClosestPointOnArea(&bot->pev->origin, &bp);
	if ((bp - bot->pev->origin).Make2D().IsLengthGreaterThan(260.0f))
		return;
	r.noArmNoteAt = now;
	char note[160];
	Q_snprintf(note, sizeof(note), "deathrun: not armed (%s) link %d -> %d, %.0f u/s", why, A->GetID(), B->GetID(), float(bot->pev->velocity.Length2D()));
	bot->LsTraceNote(note);
}

// (Death Race) Where a standing body holds, as the game holds it: the hull's box over floor anywhere under it (a crate isn't floor -
// it breaks), with the floor within 8 of its middle so it isn't hung on the very edge; no slime, lava or hurt under its middle.
// The point checks round-the-hole used saw toronto's big room corner as no way at all: its column and the floor west of it meet
// only at a corner, and a body crosses there with its box over both - nine runners held at it a round, M6/M7
static bool DraceStandOk(const Vector2D &q, float feetRef, float *gzOut)
{
	TraceResult tr;
	Vector top(q.x, q.y, feetRef + HalfHumanHeight + StepHeight + 2.0f);
	Vector low(q.x, q.y, feetRef + HalfHumanHeight - StepHeight - 6.0f);
	edict_t *ign = nullptr;
	const Vector top0 = top;
	bool fromTop = false;
	for (int tries = 0; tries < 3; tries++)
	{
		UTIL_TraceHull(top, low, ignore_monsters, human_hull, ign, &tr);
		// (a crate set into the floor - seaside's mines sunk in its sand: from under its top the hull starts in the sand; the floor round
		// it from the top, the crate looked through - every spot by a mine read as no floor, and runners rounding "holes" by them stood
		// for minutes, F9; drtest3 512 off)
		if ((tr.fStartSolid || tr.fAllSolid) && ign && !fromTop && !Dr3Off(512))
		{
			fromTop = true;
			top = top0;
			UTIL_TraceHull(top, low, ignore_monsters, human_hull, ign, &tr);
		}
		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
			return false;
		int ck = (tr.pHit && !FNullEnt(tr.pHit)) ? LsDraceCrateOf(tr.pHit) : -1;
		if (ck < 0)
			break;
		ign = tr.pHit;
		top = tr.vecEndPos - Vector(0, 0, 1.0f);
		if (tries == 2)
			return false;
	}
	float gz = tr.vecEndPos.z - HalfHumanHeight;
	static const float offs[9][2] = { { 0, 0 }, { 8, 0 }, { -8, 0 }, { 0, 8 }, { 0, -8 }, { 8, 8 }, { 8, -8 }, { -8, 8 }, { -8, -8 } };
	bool near = false;
	for (const auto &o : offs)
	{
		float pz;
		Vector pn;
		if (GroundBelow(Vector(q.x + o[0], q.y + o[1], gz + StepHeight), StepHeight + 6.0f, &pz, &pn) && pz > gz - 4.0f)
		{
			near = true;
			break;
		}
	}
	if (!near)
		return false;
	int w = LsDraceWater(Vector(q.x, q.y, gz + 2.0f));
	if (w == CONTENTS_SLIME || w == CONTENTS_LAVA || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
		return false;
	if (gzOut)
		*gzOut = gz;
	return true;
}

// (Death Race) a straight walk from a body to a floor spot has floor all along it, none deadly: the finish button pressed by walking up
// to it only so - seaside's button stands on a platform in 100-damage water, 230 from the dock's end; runners on the dock walked
// straight at it off the edge into the water instead of taking the course's jump, four a round, S9
static bool DraceWalkTo(const Vector &from, const Vector &spot)
{
	Vector2D d = (spot - from).Make2D();
	float len = d.Length();
	if (len < 24.0f)
		return true;
	d = d / len;
	float feet = from.z - HalfHumanHeight;
	for (float t = 16.0f; t < len - 8.0f; t += 16.0f)
	{
		float gz;
		if (!DraceStandOk(from.Make2D() + d * t, feet, &gz))
			return false;
		feet = gz;
	}
	return true;
}

// (Death Race: anyone the blast of an HE at mid would reach stands by a deep drop - the blast throws bodies: toronto's big room wall is beside
// its pit, and an HE at it threw two runners into the pit, N6)
namespace LsDr {
static bool DraceBlastByDrop(const Vector &mid)
{
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (!p || !p->IsAlive() || p->m_iTeam != CT || (p->pev->origin - mid).IsLengthGreaterThan(300.0f))
			continue;
		for (int k = 0; k < 8; k++)
		{
			float a = float(k) * float(M_PI) / 4.0f;
			Vector q(p->pev->origin.x + cosf(a) * 40.0f, p->pev->origin.y + sinf(a) * 40.0f, p->pev->origin.z);
			if (UTIL_PointContents(q) == CONTENTS_SOLID)
				continue;
			float z;
			Vector n;
			if (!GroundBelow(q, 200.0f, &z, &n) || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
				return true;
		}
		// (and one close to the blast - its push - at a lip right over death crates lower than its feet: toronto's runner at the start walkway's
		// lip threw an HE at the wall of crates below it, 140 off, and was over the lip onto #40 a second later, F9a207. Only that close and
		// only a real lip: a200 asked it of everyone within 300 and of crates at the feet's own height, and toronto's maze had no HE thrown at
		// all, a201; drtest3 16384 off)
		if (Dr3Off(16384) || (p->pev->origin - mid).IsLengthGreaterThan(160.0f))
			continue;
		float feet = p->pev->origin.z - ((p->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
		for (int k = 0; k < 8; k++)
		{
			float a = float(k) * float(M_PI) / 4.0f;
			Vector q(p->pev->origin.x + cosf(a) * 30.0f, p->pev->origin.y + sinf(a) * 30.0f, p->pev->origin.z);
			if (UTIL_PointContents(q) == CONTENTS_SOLID)
				continue;
			TraceResult tr;
			UTIL_TraceLine(q, q - Vector(0, 0, 200.0f), ignore_monsters, p->edict(), &tr);
			if (tr.fStartSolid || tr.flFraction >= 1.0f || !tr.pHit || FNullEnt(tr.pHit))
				continue;
			int ck = LsDraceCrateOf(tr.pHit);
			if (ck >= 0 && LsDraceCrateKind(ck) == LSC_DEATH && tr.vecEndPos.z < feet - 16.0f)
				return true;
		}
	}
	return false;
}
}	// namespace LsDr

// (Death Race) a floor that breaks under damage - calle's hatch in its bridge deck: onto its middle, ducked, looking down,
// shot with a crate's gun or knifed till it goes
void CCSBot::LsDraceBreakFloor(const Vector &lo, const Vector &hi)
{
	Runner &r = s_run[entindex()];
	float now = gpGlobals->time;
	Vector c((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, hi.z);
	float off = (pev->origin - c).Make2D().Length();
	if (off > 14.0f)
	{
		LsSteer(c);
		r.goalBy = "onto the floor it breaks"; r.goalByAt = now;
		LsWhy("drace: to the floor it breaks");
		return;
	}
	r.duckUntil = now + 0.3f;
	Vector aim(c.x, c.y, lo.z);
	r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
	r.holdLook = aim;
	SetLookAt("Loner-Strike: drace floor", &aim, PRIORITY_HIGH, 0.4f, false, 3.0f);
	int gun = LsDraceGunReady(this);
	if (gun)
	{
		CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
		if (!pGun || pGun->m_iId != gun)
			for (CBasePlayerItem *item : m_rgpPlayerItems)
				for (; item; item = item->m_pNext)
					if (item->m_iId == gun)
						SelectItem(STRING(item->pev->classname));
	}
	else if (!IsUsingKnife())
		EquipKnife();
	UTIL_MakeVectors(pev->v_angle + pev->punchangle);
	Vector to = (aim - (pev->origin + pev->view_ofs)).Normalize();
	if (DotProduct(to, gpGlobals->v_forward) > 0.95f && now - r.shotAt > (IsUsingKnife() ? 0.45f : 0.3f))
	{
		PrimaryAttack();
		r.shotAt = now;
	}
	LsHoldStill();
	LsWhy("drace: breaks the floor to drop through");
}

void CCSBot::LsDrPathTick()
{
	if (LsZe9Mode())
	{
		LsZe9PathTick();
		return;
	}
	int idx = entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	Runner &r = s_run[idx];
	float now = gpGlobals->time;
	r.pathTickAt = now;
	if (LsDraceOn() && m_lastKnownArea)
		LsDrFloorWalkedMark(this, m_lastKnownArea);
	if (!LsDrJumps() || m_pathLength < 2)
	{
		r.gapArmed = false;
		return;
	}
	// (Death Race: on a leap through a godmode crate - LsDraceRunTick's own moves)
	if (r.godLeap >= 0 && now - r.godLeapAt < 14.0f)
	{
		r.gapArmed = false;
		r.sqLink = -1;
		return;
	}
	// (in the air on a jump: keep steering for the landing)
	if (r.gapArmed && !(pev->flags & FL_ONGROUND) && now - r.jumpedAt < 1.5f)
	{
		LsSteer(r.landing);
		r.goalBy = "in the air"; r.goalByAt = now;
		return;
	}
	if (LsAirJumping(idx) && !(pev->flags & FL_ONGROUND))
		return;	// (in the air on a strafe jump)
	// (Death Race: swimming for a hole in a pool's floor - LsDraceRunTick has it: the path's own lane code steered it back to the
	// ledge it fell from and queued it behind the others)
	if (LsDraceOn() && now - r.poolDiveAt < 0.3f)
		return;
	// (Death Race: a slime jump armed this think by the runner code - LsDraceRunTick, before this - stays armed: this path tick
	// let go of it in the same think, every think, so the drive never saw it - abo's runners ran off the lip unjumped or took
	// the stock jump at whatever pace they had, and burned)
	if (r.gapArmed && now < r.slimeArmedUntil && now - r.armedAt < 0.05f && (pev->flags & FL_ONGROUND))
	{
		r.goalBy = "slime jump"; r.goalByAt = now;
		return;
	}
	r.gapArmed = false;
	r.slimeJump = false;
	r.tele = false;
	int sqWas = r.sqLink;
	r.sqLink = -1;	// (set again below while it's on one)
	r.hurdle = false; r.wallHop = false;
	// (through a door's gap it's seen open - straight through where the room is, ducked if that's what there is room for; the
	// path's own point can be behind a piece still shut beside the gap)
	if (now < r.doorThroughUntil)
	{
		Vector2D left = (r.doorThrough - pev->origin).Make2D();
		if (left.IsLengthLessThan(16.0f))
			r.doorThroughUntil = 0.0f;
		else
		{
			// (ducked only while that's still all there's room for: the door goes on opening - standing as soon as it can)
			if (r.doorDuck && r.doorLink >= 0 && left.IsLengthGreaterThan(40.0f))
			{
				Vector t2;
				bool d2 = true;
				if (DoorGap(r.doorLink, pev->origin, &t2, &d2) && !d2)
				{
					r.doorDuck = false;
					r.doorThrough = t2;
				}
			}
			if (r.doorDuck && left.IsLengthLessThan(80.0f))
				r.duckUntil = now + 0.2f;
			LsSteer(r.doorThrough);
			r.goalBy = "through the door"; r.goalByAt = now;
			return;
		}
	}
	// (up against a shut door on the way, whatever pair of areas the path crosses it by: starwars' start door, met crouched
	// in its slot - all twelve runners pushed on it for whole rounds, no door wait, nobody to the button)
	if (!s_doorLinks.empty() && m_pathIndex < m_pathLength)
	{
		Vector2D to = (m_path[m_pathIndex].pos - pev->origin).Make2D();
		float tl = to.Length();
		if (tl > 1.0f)
		{
			to = to / tl;
			TraceResult dt;
			Vector a = pev->origin, b(a.x + to.x * 40.0f, a.y + to.y * 40.0f, a.z);
			UTIL_TraceHull(a, b, ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, ENT(pev), &dt);
			if (dt.flFraction < 1.0f && dt.pHit && (FClassnameIs(VARS(dt.pHit), "func_door") || FClassnameIs(VARS(dt.pHit), "func_door_rotating")))
				for (size_t k = 0; k < s_doorLinks.size(); k++)
				{
					CBaseEntity *pDoor = s_doorLinks[k].door;
					if (pDoor && (pDoor->edict() == dt.pHit || (!FStringNull(pDoor->pev->targetname) && !FStringNull(dt.pHit->v.targetname)
						&& FStrEq(STRING(pDoor->pev->targetname), STRING(dt.pHit->v.targetname)) && DoorPieceOf(pDoor, CBaseEntity::Instance(dt.pHit)))))
					{
						r.openDoor = LsDrDoorLinkFor(dt.pHit);
						r.openPiece = ENTINDEX(dt.pHit);
						return;
					}
				}
		}
	}
	// (Death Race: off the nav, on a lane's line through death crates - the area it last stood in is behind it, the path from there
	// knows nothing of the lane it's half way along: that lane, on from where it is. jailbreak_b2's top-corridor slalom has no nav
	// between its columns of death crates; runners half way through it read as still in the area past it and walked at the
	// touch door 700 off, through the crates)
	int forceSq = -1;
	if (LsDraceOn() && !s_squeezes.empty() && (pev->flags & FL_ONGROUND))
	{
		const CNavArea *cur = m_lastKnownArea;
		bool off = true;
		if (cur)
		{
			const Extent *ce = cur->GetExtent();
			float ox = Q_max(Q_max(ce->lo.x - pev->origin.x, pev->origin.x - ce->hi.x), Q_max(ce->lo.y - pev->origin.y, pev->origin.y - ce->hi.y));
			off = ox > 8.0f || Q_fabs(cur->GetZ(&pev->origin) - GetFeetZ()) > 24.0f;
		}
		if (off)
		{
			float bestTo = 1e9f;
			for (size_t k = 0; k < s_squeezes.size(); k++)
			{
				const Squeeze &q = s_squeezes[k];
				if (q.pts.size() < 2 || q.to < 0 || size_t(q.to) >= s_toEnd.size() || s_toEnd[q.to] < 0.0f || s_toEnd[q.to] >= bestTo)
					continue;
				if (q.from >= 0 && size_t(q.from) < s_toEnd.size() && s_toEnd[q.from] >= 0.0f && s_toEnd[q.to] >= s_toEnd[q.from])
					continue;	// (the way back)
				float dmin = 1e9f;
				for (size_t t = 0; t + 1 < q.pts.size(); t++)
				{
					Vector2D a2 = q.pts[t].Make2D(), ab = q.pts[t + 1].Make2D() - a2;
					float len2 = ab.LengthSquared();
					float u = len2 > 1.0f ? Q_max(0.0f, Q_min(1.0f, DotProduct(pev->origin.Make2D() - a2, ab) / len2)) : 0.0f;
					if (Q_fabs(q.pts[t].z - GetFeetZ()) < 30.0f)
						dmin = Q_min(dmin, (pev->origin.Make2D() - (a2 + ab * u)).Length());
				}
				if (dmin <= 20.0f)
				{
					bestTo = s_toEnd[q.to];
					forceSq = int(k);
				}
			}
		}
	}
	// (not while on a lane's line off the nav, above)
	// (Death Race: the walk to the path's next point crosses no floor - a nav made with crates for floor, its areas reaching out over a pit
	// the crates hang over: toronto's big room joins its middle column to the floor west of it along an edge over the 700-deep pit, and
	// the real way, a strip of floor just north of it, is in no area; the edge guard held nine runners there for minutes (M3). As a person
	// goes round a hole: the nearest floor of the next area, by a spot both legs to it are floor)
	if (LsDraceOn() && forceSq < 0 && (pev->flags & FL_ONGROUND) && m_pathIndex < m_pathLength && m_pathIndex >= 1 && !m_path[m_pathIndex].ladder && m_path[m_pathIndex].how <= GO_WEST
		&& m_path[m_pathIndex - 1].area && m_path[m_pathIndex].area && !LsDrSeparated(m_path[m_pathIndex - 1].area, m_path[m_pathIndex].area)
		&& !LsDrLaneLink(m_path[m_pathIndex - 1].area, m_path[m_pathIndex].area)
		&& (CrateLinkOf(Index(m_path[m_pathIndex - 1].area), Index(m_path[m_pathIndex].area)) < 0
			|| CrateLinkExtra(Index(m_path[m_pathIndex - 1].area), Index(m_path[m_pathIndex].area)) < DRACE_WALL_COST))
	{
		const CNavArea *B = m_path[m_pathIndex].area;
		Vector P = m_path[m_pathIndex].pos;
		auto floorOk = [&](const Vector2D &q, float zRef, float *gzOut) -> bool {
			return DraceStandOk(q, zRef, gzOut);
		};
		// (the hull's whole width: its middle and 14 each side, across the way)
		auto lineOk = [&](const Vector &a, const Vector &b) -> bool {
			Vector2D ab = (b - a).Make2D();
			float len = ab.Length();
			if (len < 1.0f)
				return true;
			Vector2D u = ab / len, sd(-u.y, u.x);
			float feet = a.z - HalfHumanHeight, prevZ = feet;
			// (the hull's sides from 16 out: where it stands is floor already - a runner by the floor's very edge read its own spot as no
			// floor on the way, and round-the-hole picked the same spot 7 off it again and again: toronto's column, M6, a minute)
			(void)sd;
			for (float t = 8.0f; t <= len; t += 8.0f)
			{
				Vector2D q = a.Make2D() + u * t;
				float gzq;
				if (!floorOk(q, prevZ, &gzq))
					return false;
				// (no climbing on the way: a rise of more than a step in 8 isn't walked - toronto's start ramp, its side 36 over the floor
				// beside it, read as "floor on the way" to a spot up on it, and runners stood in its corner, M6)
				if (gzq > prevZ + StepHeight + 2.0f)
					return false;
				// (nor through a death crate: the floor check looks past crates for the floor under them, and seaside's spot round a "hole"
				// lay past a mine on the sand, its leg over the mine - the berth held the runner short of it for minutes, S8)
				if (LsDraceNearDeath(Vector(q.x, q.y, gzq), 4.0f))
					return false;
				prevZ = gzq;
			}
			return true;
		};
		// (the point pulled a little into its area: a path point at an area's edge against a wall or a clip has no room for the body there,
		// and that's no hole - toronto's pool bank has a player clip along its east side 11 past its areas' edge; every point there read as
		// "no floor on the way", and runners rounding "holes" on the open bank met head on in it, a real stuck or two a round, N5-N9)
		auto pulledIn = [&](const Vector &p) -> Vector {
			Vector2D toC = (B->GetCenter()->Make2D() - p.Make2D());
			float lc = toC.Length();
			if (lc < 1.0f)
				return p;
			Vector2D q = p.Make2D() + toC / lc * Q_min(lc, 16.0f);
			return Vector(q.x, q.y, p.z);
		};
		bool fresh = B && r.holeFor == B->GetID() && now - r.holeAt < 0.4f;
		// (at the spot between: on to the next area's floor from it - the leg from there was floor - not worked out again from the spot)
		if (fresh && r.holeFound && !r.holeLeg2 && (r.holeSteer - pev->origin).Make2D().IsLengthLessThan(16.0f))
		{
			r.holeLeg2 = true;
			r.holeSteer = r.holeT;
			r.holeAt = now;
			r.holeWhy = "on from the spot";
		}
		if (fresh && r.holeFound && (r.holeSteer - pev->origin).Make2D().IsLengthLessThan(16.0f))
			fresh = false;	// (there: on from it)
		if (fresh)
		{
			if (r.holeFound)
			{
				LsSteer(r.holeSteer);
				r.goalBy = "round the hole"; r.goalByAt = now;
				return;
			}
		}
		else if (B && Q_fabs(P.z - GetFeetZ()) < 40.0f && P.z < GetFeetZ() + StepHeight + 2.0f && (P - pev->origin).Make2D().IsLengthLessThan(400.0f) && (r.holeAt = now, r.holeFor = B->GetID(), r.holeFound = false, r.holeLeg2 = false, r.holeWhy = "its line is floor", !lineOk(pev->origin, P))
			&& !lineOk(pev->origin, pulledIn(P)))
		{
			// (the next area's floor nearest its point)
			const Extent *eb = B->GetExtent();
			float best = 1e9f, feet = GetFeetZ();
			Vector T = P;
			bool haveT = false;
			for (float x = eb->lo.x + 8.0f; x <= eb->hi.x - 7.9f; x += 8.0f)
				for (float y = eb->lo.y + 8.0f; y <= eb->hi.y - 7.9f; y += 8.0f)
				{
					Vector2D q(x, y);
					float gz;
					if (!floorOk(q, feet, &gz))
						continue;
					float d = (q - P.Make2D()).Length();
					if (d < best)
					{
						best = d;
						T = Vector(x, y, gz + HalfHumanHeight);
						haveT = true;
					}
				}
			Vector steer;
			bool found = false;
			bool leg2 = false;
			r.holeWhy = haveT ? "no way round" : "no floor in the area";
			if (haveT && lineOk(pev->origin, T))
			{
				steer = T;
				found = true;
				leg2 = true;
			}
			else if (haveT)
			{
				// (a spot between: on floor, both legs floor, the shortest way round)
				float bestLen = 1e9f;
				Vector2D mid = (pev->origin.Make2D() + T.Make2D()) * 0.5f;
				for (float rad = 12.0f; rad <= 200.0f; rad += 12.0f)
					for (int k = 0; k < 24; k++)
					{
						float a = float(k) * float(M_PI) / 12.0f;
						Vector2D q = mid + Vector2D(cosf(a), sinf(a)) * rad;
						float gz;
						if (!floorOk(q, feet, &gz))
							continue;
						Vector W(q.x, q.y, gz + HalfHumanHeight);
						float len = (W - pev->origin).Make2D().Length() + (T - W).Make2D().Length();
						if (len < bestLen && lineOk(pev->origin, W) && lineOk(W, T))
						{
							bestLen = len;
							steer = W;
							found = true;
						}
					}
			}
			if (found)
			{
				r.holeFound = true;
				r.holeSteer = steer;
				r.holeT = T;
				r.holeLeg2 = leg2;
				r.holeWhy = leg2 ? "straight to its floor" : "by a spot";
				LsSteer(steer);
				r.goalBy = "round the hole"; r.goalByAt = now;
				if (cv_bot_ls_trace.value > 0.0f && now - r.noArmNoteAt > 1.0f)
				{
					r.noArmNoteAt = now;
					LsTraceNote(UTIL_VarArgs("drace: round a hole to #%d, by %.0f %.0f (its point %.0f %.0f has no floor on the way)", B->GetID(), steer.x, steer.y, P.x, P.y));
				}
				return;
			}
		}
	}
	for (int i = Q_max(1, m_pathIndex - 1); i < m_pathLength && i <= m_pathIndex + 3; i++)
	{
		const ConnectInfo &to = m_path[i];
		const CNavArea *A = m_path[i - 1].area, *B = to.area;
		if (to.ladder || to.how > GO_WEST || A == B)
			continue;
		// (a link it's already across - on its far floor - is behind it: the next ones are looked at. Stopping here left the gap
		// after it unarmed whenever the path's next point ran ahead past it: jigsaw2's runners on the last stretch of floor before
		// the first pillar took the stock look-ahead jump 80 units short of the edge and fell, four in five)
		// (on a floor bigger than its area - jigsaw2's round pillar, 58 across, its area 25: landed off the area, the last area
		// it was over stayed the one it jumped from - by where it really stands: the nearer of the two, on its height)
		bool onA = m_lastKnownArea == A, onB = m_lastKnownArea == B;
		if (pev->flags & FL_ONGROUND)
		{
			Vector pa, pb;
			A->GetClosestPointOnArea(&pev->origin, &pa);
			B->GetClosestPointOnArea(&pev->origin, &pb);
			float dA = (pa - pev->origin).Make2D().Length(), dB = (pb - pev->origin).Make2D().Length();
			float feet = GetFeetZ();
			// (Death Race: standing inside another area's floor, near A only when right by it - toronto's runner on the floor south of
			// its acid, 36 from the bank the first pad's hop starts from, armed that hop from there, ran at the acid's lip on a slant,
			// was refused 8 from it and slid in; two such deaths in P1)
			float nearA = 40.0f;
			if (LsDraceOn() && m_lastKnownArea && m_lastKnownArea != A && m_lastKnownArea != B && m_lastKnownArea->IsOverlapping(&pev->origin)
				&& Q_fabs(m_lastKnownArea->GetZ(&pev->origin) - feet) < StepHeight)
				nearA = 8.0f;
			if (dB < 40.0f && dB <= dA && Q_fabs(pb.z - feet) < StepHeight)
				onB = true, onA = false;
			else if (dA < nearA && dA < dB && Q_fabs(pa.z - feet) < StepHeight)
				onA = true;
		}
		if (onB)
			continue;
		// (Death Race: a godmode crate's leap - the leap code's (LsDraceRunTick), from its takeoff; never armed here as a plain gap: on b86
		// calle's runners stood at the plank's end with a hop "not taken" toward the hatch, and walked off it short of the crate)
		if (LsDraceOn())
		{
			int gl = GodLeapOf(Index(A), Index(B));
			if (gl >= 0)
			{
				const GodLeap &G = s_godLeaps[gl];
				r.gapArmed = false;
				LsSteer(Vector(G.takeoff.x, G.takeoff.y, pev->origin.z));
				LsWhy("drace: on to the godmode crate's leap");
				return;
			}
		}
		// (Death Race: a ladder link - walked into at its foot, then up it looking at its top. First: calle's plank is over its deck,
		// the two areas touching, and the climb and gap code took the link for a ledge to jump)
		{
			int la = Index(A), lb = Index(B);
			for (const LadderLink &ll : s_ladders)
				if (ll.from == la && ll.to == lb)
				{
					if (pev->movetype == MOVETYPE_FLY)
					{
						r.gapArmed = false;
						Vector top = ll.top;
						// (facing the ladder, looking up it, till the feet are at its top; then off onto the floor there - calle's plank
						// is beside the ladder's top, not up its face: steered at the plank all the way, runners slid along the
						// ladder off its end and down again)
						if (GetFeetZ() < ll.hi.z - 6.0f)
						{
							Vector lc((ll.lo.x + ll.hi.x) * 0.5f, (ll.lo.y + ll.hi.y) * 0.5f, pev->origin.z);
							Vector up(lc.x, lc.y, pev->origin.z + 160.0f);
							LsSteer(lc);
							SetLookAt("Loner-Strike: up the ladder", &up, PRIORITY_HIGH, 0.3f);
						}
						else
						{
							LsSteer(top);
							SetLookAt("Loner-Strike: off the ladder", &top, PRIORITY_HIGH, 0.3f);
						}
						LsWhy("drace: up the ladder");
						return;
					}
					// (from its foot's own floor: one still the other side of a wall of death crates from it walked at the foot through them -
					// calle's ladder stands past the death crates at the deck's way in)
					// (its foot behind death crates still standing: the wall's wait, shots, HE or sacrifice - LsDraceRunTick - not walked into, b128)
					{
						int wk = CrateLinkOf(la, lb);
						bool standing = false;
						if (wk >= 0)
							for (int c : s_crateLinks[wk].crates)
								standing = standing || WallBlocks(s_crateLinks[wk], c);
						if (standing)
						{
							if ((pev->origin - s_crateLinks[wk].a).Make2D().IsLengthLessThan(40.0f))
							{
								r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
								r.holdLook = s_crateLinks[wk].at;
								LsDraceHeld(idx);
							}
							else
							{
								r.landing = s_crateLinks[wk].a;
								r.gapArmed = true;
								r.tele = true;
								r.hopSpeed = 0.0f;
								r.climb = false;
								r.armedAt = now;
								r.jumpedAt = -9.0f;
								LsSteer(r.landing);
							}
							LsWhy("drace: waits for the death crates before the ladder");
							return;
						}
					}
					const Extent *fe = A->GetExtent();
					float offA = Q_max(Q_max(fe->lo.x - pev->origin.x, pev->origin.x - fe->hi.x), Q_max(fe->lo.y - pev->origin.y, pev->origin.y - fe->hi.y));
					// (or on the walk from it to a foot behind an opened wall - off the area, on its line)
					bool onWalk = false;
					{
						int wk = CrateLinkOf(la, lb);
						if (wk >= 0)
						{
							const CrateLink &WL = s_crateLinks[wk];
							Vector2D ab = (WL.b - WL.a).Make2D();
							float abl = ab.Length();
							if (abl > 1.0f)
							{
								float t = Q_max(0.0f, Q_min(abl, DotProduct(pev->origin.Make2D() - WL.a.Make2D(), ab / abl)));
								onWalk = (pev->origin.Make2D() - (WL.a.Make2D() + ab / abl * t)).IsLengthLessThan(24.0f) && Q_fabs(GetFeetZ() - WL.floorZ) < 30.0f;
							}
						}
					}
					if ((pev->origin - ll.foot).Make2D().IsLengthLessThan(300.0f) && (onWalk || (offA < 24.0f && Q_fabs(GetFeetZ() - A->GetZ(&pev->origin)) < 40.0f)))
					{
						// (one at a time at a ladder: one on it, or nearer its foot, goes first; the rest wait back from the foot, out of the way.
						// Seven of calle's runners crowded the plank ladder's foot, each pushing into the others, for minutes, P160d, b160)
						{
							float mine = (pev->origin - ll.foot).Make2D().Length();
							bool wait = false;
							for (int c = 1; c <= gpGlobals->maxClients && !wait; c++)
							{
								CBasePlayer *p = UTIL_PlayerByIndex(c);
								if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT)
									continue;
								bool onIt = p->pev->movetype == MOVETYPE_FLY && p->pev->origin.x > ll.lo.x - 40.0f && p->pev->origin.x < ll.hi.x + 40.0f
									&& p->pev->origin.y > ll.lo.y - 40.0f && p->pev->origin.y < ll.hi.y + 40.0f && p->pev->origin.z < ll.hi.z + 40.0f;
								float theirs = (p->pev->origin - ll.foot).Make2D().Length();
								bool nearer = Q_fabs(p->pev->origin.z - pev->origin.z) < 40.0f && theirs < 64.0f && (theirs < mine - 2.0f || (Q_fabs(theirs - mine) <= 2.0f && c < idx));
								// (nearer counts only while it's going for the ladder itself - one stood still by its foot for other reasons held
								// everyone behind it on P161d, b161)
								nearer = nearer && p->pev->velocity.Make2D().IsLengthGreaterThan(20.0f);
								wait = (onIt && pev->movetype != MOVETYPE_FLY) || nearer;
							}
							if (wait && mine < 160.0f)
							{
								r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
								r.holdLook = ll.foot;
								if (mine < 72.0f)
								{
									Vector2D aw = (pev->origin - ll.foot).Make2D();
									aw = aw.IsLengthGreaterThan(1.0f) ? aw.Normalize() : Vector2D(1, 0);
									r.stepTo = Vector(ll.foot.x + aw.x * 90.0f, ll.foot.y + aw.y * 90.0f, pev->origin.z);
									r.stepUntil = now + 0.3f;
								}
								LsDraceHeld(idx);
								LsWhy("drace: waits for the ladder");
								return;
							}
						}
						r.landing = ll.foot;
						r.gapArmed = true;
						r.tele = true;
						r.hopSpeed = 0.0f;
						r.climb = false;
						r.armedAt = now;
						r.jumpedAt = -9.0f;
						LsSteer(ll.foot);
						LsWhy("drace: to the ladder");
						return;
					}
					break;
				}
		}
		// (Death Race: a floor to break and drop through - calle's hatch in its bridge deck: onto it, ducked, looking down, shot or
		// knifed till it goes)
		if (!s_breakFloors.empty() && B->GetCenter()->z < A->GetCenter()->z - 40.0f)
		{
			bool broke = false;
			for (const BreakFloor &bf : s_breakFloors)
			{
				CBaseEntity *pF = bf.ent;
				if (!pF || pF->pev->solid == SOLID_NOT || pF->pev->health <= 0.0f)
					continue;
				const Vector *ac = A->GetCenter();
				if (ac->x < bf.lo.x - 24.0f || ac->x > bf.hi.x + 24.0f || ac->y < bf.lo.y - 24.0f || ac->y > bf.hi.y + 24.0f || Q_fabs(ac->z - bf.hi.z) > 24.0f)
					continue;
				Vector c((bf.lo.x + bf.hi.x) * 0.5f, (bf.lo.y + bf.hi.y) * 0.5f, bf.hi.z);
				if ((pev->origin - c).Make2D().IsLengthGreaterThan(220.0f) || Q_fabs(GetFeetZ() - c.z) > 40.0f)
					continue;
				broke = true;
				LsDraceBreakFloor(bf.lo, bf.hi);
				return;
			}
			if (broke)
				return;
		}
		// (Death Race: a way through death crates - point by point, straight at each)
		if (!s_squeezes.empty())
		{
			int ia = Index(A), ib = Index(B), sq = -1;
			for (size_t k = 0; k < s_squeezes.size(); k++)
				if (s_squeezes[k].from == ia && s_squeezes[k].to == ib)
				{
					sq = int(k);
					break;
				}
			if (forceSq >= 0)
			{
				sq = forceSq;
				forceSq = -1;
			}
			if (sq >= 0)
			{
				const Squeeze &q = s_squeezes[sq];
				if (q.pts.empty())
					continue;
				// (Death Race: out of the water by a swim's far end already - its way out done, not taken up again from its last points under
				// the bank: toronto's swimmers out on its pool's west lip stepped back in and stood over the next one's water jump, P4/P7)
				// (and any lane through the water - toronto's lane 303 -> 25 runs from the east bank through the crates' gaps to a west area
				// whose nearest point is 57 past the lip, so a runner out on the lip was 65-86 from its end, over the 72 above: done once it
				// stands out of the water past the lane's last point under the surface, nearer the lane's end than that point is, P9.
				// At the lane's start the runner is on its first point, the whole wet stretch still ahead)
				if (LsDraceOn() && pev->waterlevel == 0 && (pev->flags & FL_ONGROUND) && q.pts.size() >= 3 && !q.dive)
				{
					int lastWet = -1;
					for (int t = int(q.pts.size()) - 1; t >= 1 && lastWet < 0; t--)
						if (q.pts[t].z < GetFeetZ() - 12.0f && LsDraceWater(q.pts[t] + Vector(0, 0, 2.0f)) == CONTENTS_WATER)
							lastWet = t;
					float endMe = (pev->origin - q.pts.back()).Make2D().Length();
					if (lastWet >= 1 && endMe < (q.pts[lastWet] - q.pts.back()).Make2D().Length() && endMe < 160.0f
						&& (pev->origin - q.pts[0]).Make2D().IsLengthGreaterThan(120.0f))
					{
						r.sqAt = int(q.pts.size());
						continue;
					}
				}
				if (sqWas != sq || r.sqAt < 0 || r.sqAt >= int(q.pts.size()))
				{
					// (back on a lane it was part way along - a door's wait or a crate's detour took a tick: on from where it is on
					// it, not from its start. jailbreak_b2's slalom of death crates across its top corridor: runners half way down it
					// turned back for its start, or, more than 250 from it, dropped the lane and walked into the crates)
					int resume = 0;
					float resumeD = (pev->origin - q.pts[0]).Make2D().Length();
					for (size_t t = 0; t + 1 < q.pts.size(); t++)
					{
						Vector2D a2 = q.pts[t].Make2D(), ab = q.pts[t + 1].Make2D() - a2;
						float len2 = ab.LengthSquared();
						float u = len2 > 1.0f ? Q_max(0.0f, Q_min(1.0f, DotProduct(pev->origin.Make2D() - a2, ab) / len2)) : 1.0f;
						float d = (pev->origin.Make2D() - (a2 + ab * u)).Length();
						if (d < resumeD - 0.5f && Q_fabs(q.pts[t + 1].z - GetFeetZ()) < 40.0f)
						{
							resumeD = d;
							resume = int(t) + 1;
						}
					}
					// (straight on to that point only clear of the death crates: else an earlier one, back to the start)
					for (; resume > 0; resume--)
					{
						Vector2D d2 = (q.pts[resume] - pev->origin).Make2D();
						float dl = d2.Length();
						bool clear = true;
						for (float f = 0.0f; clear && f <= dl; f += 6.0f)
						{
							Vector2D p2 = pev->origin.Make2D() + d2 * (dl > 1.0f ? f / dl : 0.0f);
							clear = !LsDraceNearDeath(Vector(p2.x, p2.y, GetFeetZ()), 1.5f);
						}
						if (clear)
							break;
					}
					// (only one on the lane's line already: one coming at it from the side starts at its start, in the queue - simple's
					// runners joining mid-lane cut in ahead of the ones in it, and the lane held itself up)
					if (resume > 0 && resumeD <= 20.0f)
					{
						r.sqAt = resume;
						goto sqResumed;
					}
					if ((pev->origin - q.pts[0]).Make2D().IsLengthGreaterThan(250.0f) && !((q.dive || q.swim) && pev->waterlevel >= 1))
						continue;	// (further on: not a jump)
					// (Death Race: a lane a step or more on, from an area it isn't at yet - the path walks it there first: toronto's runner at
					// its maze mouth took the top lane two walk links ahead, steered straight at its first point across a death crate's
					// margin and stood held by the berth, the runner behind it held too - M2)
					if (LsDraceOn() && i > m_pathIndex && !onA && !((q.dive || q.swim) && pev->waterlevel >= 1)
						&& (pev->origin - q.pts[0]).Make2D().IsLengthGreaterThan(40.0f))
					{
						Vector pa;
						A->GetClosestPointOnArea(&pev->origin, &pa);
						if ((pa - pev->origin).Make2D().IsLengthGreaterThan(24.0f))
							break;
					}
					// (nor from a ledge over its start: a lane through death crates is walked from its own floor, not dropped into - calle's
					// runners on the ledge over its crate field walked off it for the lane's start below and came down on the crates, three
					// of them skill 0.75 and up, b98)
					if (!q.swim && !q.dive && (pev->flags & FL_ONGROUND) && GetFeetZ() - q.pts[0].z > StepHeight + 8.0f)
						continue;
					// (and its start in reach in a straight line - not through a wall: jailbreak_b2's runners in their cells
					// took the lane past the post in the corridor, 120 off through the cell's bars, and walked into the bars)
					TraceResult st;
					Vector s0(q.pts[0].x, q.pts[0].y, q.pts[0].z + HalfHumanHeight + 1.0f);
					UTIL_TraceHull(pev->origin, Vector(s0.x, s0.y, Q_max(s0.z, pev->origin.z)), ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, ENT(pev), &st);
					if (st.flFraction < 1.0f && !(st.pHit && !FNullEnt(st.pHit) && LsDraceCrateOf(st.pHit) >= 0) && (pev->origin - q.pts[0]).Make2D().IsLengthGreaterThan(32.0f))
						continue;	// (the path on to its start first)
					r.sqAt = 0;
					// (a swim already in the water: on from the point of it nearest, not back to the bank)
					if (q.swim && pev->waterlevel >= 1 && q.pts.size() >= 3)
					{
						float best = 1e9f;
						for (size_t t = 1; t + 1 < q.pts.size(); t++)
						{
							float d = (pev->origin - q.pts[t]).Make2D().Length();
							if (d < best)
							{
								best = d;
								r.sqAt = int(t);
							}
						}
					}
					// (a dive already in the water: on from over the hole - not back to the ledge it came off)
					if (q.dive && pev->waterlevel >= 1 && q.pts.size() >= 4)
						r.sqAt = 2;
					// (Death Race: already along the lane - on its line past its start - on from there, not back to its start: toronto's
					// runner out of the one-body lane by the big room's wall was sent back up it to its first point, head on into the one
					// coming down, and the two stood there for minutes, M14)
					if (LsDraceOn() && !q.swim && !q.dive && q.pts.size() >= 3)
					{
						float best = Q_max(12.0f, q.room + 10.0f);
						for (size_t t = 1; t < q.pts.size(); t++)
						{
							Vector2D a2 = q.pts[t - 1].Make2D(), ab = q.pts[t].Make2D() - a2;
							float len = ab.Length();
							if (len < 1.0f)
								continue;
							Vector2D rel = pev->origin.Make2D() - a2;
							float along = DotProduct(rel, ab / len);
							if (along < 0.0f || along > len || Q_fabs(pev->origin.z - q.pts[t].z - HalfHumanHeight) > 40.0f)
								continue;
							float side = Q_fabs(rel.x * ab.y - rel.y * ab.x) / len;
							if (side < best && (t > 1 || along > 8.0f))
							{
								best = side;
								r.sqAt = int(t);
							}
						}
					}
				}
			sqResumed:
				r.sqLink = sq;
				// (on to the next point when at this one - in a tight lane, nearer, or when past it along its segment)
				float reach = (q.room < 8.0f || q.swim) ? 6.0f : 14.0f;	// (a swim's corners too: a body in water drifts on past a turn)
				while (r.sqAt + 1 < int(q.pts.size()))
				{
					bool at = (pev->origin - q.pts[r.sqAt]).Make2D().IsLengthLessThan(reach);
					if (!at && q.room < 8.0f && r.sqAt > 0)
					{
						Vector2D ab = (q.pts[r.sqAt] - q.pts[r.sqAt - 1]).Make2D();
						float len = ab.Length();
						at = len > 1.0f && DotProduct(pev->origin.Make2D() - q.pts[r.sqAt - 1].Make2D(), ab / len) >= len - 2.0f;
					}
					// (Death Race: round a corner already - on the next segment's line, past its start, the corner close behind - though
					// never within reach of the point: K26's two at toronto's maze top lane, one past the corner still making for it, the
					// other stood on it; each let the other go first for minutes, and the hold-breaker walked the first back into the
					// second)
					if (!at && LsDraceOn() && !q.swim && !q.dive)
					{
						Vector2D bc = (q.pts[r.sqAt + 1] - q.pts[r.sqAt]).Make2D();
						float len = bc.Length();
						if (len > 1.0f)
						{
							Vector2D rel = pev->origin.Make2D() - q.pts[r.sqAt].Make2D();
							float along = DotProduct(rel, bc / len);
							float side = Q_fabs(rel.x * bc.y - rel.y * bc.x) / len;
							at = along > 2.0f && along < len && side < Q_max(10.0f, q.room + 4.0f) && rel.IsLengthLessThan(56.0f);
						}
					}
					if (!at)
						break;
					r.sqAt++;
					if (LsDraceOn())
						SqMoved(sq, now);
				}
				// (one at a time down a lane: one further along it, close, goes first - two in a lane push each other
				// into the crates)
				// (who's further along: the way left to the lane's end, from where each one is - not the point each one's
				// steering for, which runs ahead of one pushed back behind another: two at simple's 64-unit gap waited on
				// each other, the one in front for the one behind it)
				// (ties to the lower index: toronto's two at its maze's top lane each let the other go first for minutes)
				auto left = [&q](const Vector &at, int k) {
					// (on the segment it's walking - into its point k - from where it really is along that segment; a body not in yet
					// (k 0) is the whole lane plus its way to the mouth behind everyone in it: projected onto the whole line, runners still
					// coming to the mouth read as far along it, and simple's field locked up with everyone letting someone go first)
					k = Q_max(0, Q_min(k, int(q.pts.size()) - 1));
					float rest = 0.0f;
					for (size_t u = size_t(k); u + 1 < q.pts.size(); u++)
						rest += (q.pts[u + 1] - q.pts[u]).Make2D().Length();
					if (k == 0)
						return rest + (at - q.pts[0]).Make2D().Length();
					Vector2D a = q.pts[k - 1].Make2D(), ab = q.pts[k].Make2D() - a;
					float l2 = ab.x * ab.x + ab.y * ab.y;
					float f = l2 > 0.01f ? Q_max(0.0f, Q_min(1.0f, DotProduct(at.Make2D() - a, ab) / l2)) : 1.0f;
					return rest + (q.pts[k].Make2D() - (a + ab * f)).Length();
				};
				float mineLeft = left(pev->origin, r.sqAt);
				bool queue = false;
				for (int c = 1; c <= gpGlobals->maxClients && !queue; c++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(c);
					if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT || (p->pev->origin - pev->origin).IsLengthGreaterThan(90.0f))
						continue;
					const Runner &o = s_run[c];
					// (Death Race: one on another lane through the same gap, the same way - simple's first gap has two, from the room north of it to
					// 9 and to 414, one line down the gap for 100 before they part: the two streams didn't wait on each other, met two abreast in its
					// mouth and the berth held both there, the queues behind them standing, a round out of time with 16 runners (c12 PC gate). Who's
					// further along by where each body is on this lane's line; drtest3 4096 off)
					int theirAt = o.sqAt;
					if (o.sqLink != sq && LsDraceOn() && !Dr3Off(4096) && o.sqLink >= 0 && size_t(o.sqLink) < s_squeezes.size() && now - o.armedAt <= 0.4f
						&& !q.swim && !q.dive && q.pts.size() >= 2)
					{
						const Squeeze &q2 = s_squeezes[o.sqLink];
						theirAt = -1;
						if (!q2.swim && !q2.dive && q2.pts.size() >= 2 && (q2.pts[0] - q.pts[0]).Make2D().IsLengthLessThan(24.0f)
							&& DotProduct((q2.pts.back() - q2.pts[0]).Make2D(), (q.pts.back() - q.pts[0]).Make2D()) > 0.0f)
						{
							// (on this lane's line - within 20 of a segment, its height - or still coming to the shared mouth)
							Vector2D at2 = p->pev->origin.Make2D();
							float bestSide = 20.0f;
							for (size_t t = 1; t < q.pts.size(); t++)
							{
								Vector2D a2 = q.pts[t - 1].Make2D(), ab = q.pts[t].Make2D() - a2;
								float l2 = ab.x * ab.x + ab.y * ab.y;
								if (l2 < 1.0f || Q_fabs(p->pev->origin.z - HalfHumanHeight - q.pts[t].z) > 40.0f)
									continue;
								float f = DotProduct(at2 - a2, ab) / l2;
								if (f < 0.0f || f > 1.0f)
									continue;
								float side = (at2 - (a2 + ab * f)).Length();
								if (side < bestSide)
								{
									bestSide = side;
									theirAt = int(t);
								}
							}
							if (theirAt < 0 && o.sqAt == 0)
								theirAt = 0;
						}
						if (theirAt < 0)
							continue;
					}
					else if (o.sqLink != sq || now - o.armedAt > 0.4f || o.sqAt < 0 || o.sqAt >= int(q.pts.size()))
						continue;
					// (nor for one stood waiting at a wall of death crates past the lane: it isn't going - six of toronto's runners queued in
					// its big room's one-body lane behind the one at its mouth, each letting the one ahead go first, the round out)
					if (now - o.clearLastAt < 1.0f)
						continue;
					// (a runner walking in to open a wall doesn't wait on others in the lane: it's the one that has to get there)
					if (LsDraceOn() && now < r.sacrificeUntil)
						continue;
					float theirLeft = left(p->pev->origin, theirAt);
					if (theirLeft < mineLeft - 2.0f || (Q_fabs(theirLeft - mineLeft) <= 2.0f && c < idx))
						queue = true;
				}
				// (tight going - a few units of room - and someone close ahead, on this lane or another through the same
				// crates: a step back till they're on; bodies bumping in dustrun's maze pushed runners into its crates. The
				// lower index goes when two face each other)
				if (!queue && q.room < 10.0f)
				{
					Vector2D fwd = (q.pts[r.sqAt] - pev->origin).Make2D();
					if (fwd.IsLengthGreaterThan(1.0f))
					{
						fwd = fwd.Normalize();
						for (int c = 1; c <= gpGlobals->maxClients && !queue; c++)
						{
							CBasePlayer *p = UTIL_PlayerByIndex(c);
							if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT)
								continue;
							Vector2D rel = (p->pev->origin - pev->origin).Make2D();
							float dist = rel.Length();
							if (dist > 44.0f || dist < 1.0f || Q_fabs(p->pev->origin.z - pev->origin.z) > 40.0f)
								continue;
							if (DotProduct(rel / dist, fwd) < 0.4f)
								continue;
							Vector2D theirFwd = p->pev->velocity.Make2D();
							bool facing = theirFwd.IsLengthGreaterThan(20.0f) && DotProduct(theirFwd.Normalize(), fwd) < -0.4f;
							if (facing && c > idx)
								continue;
							// (one standing there, not on this lane - waiting at a wall past its end: no use yielding to it; dustrun's
							// runners stepped up and back at its maze's mouth for a round, each yielding to a body that wasn't going)
							const Runner &o2 = s_run[c];
							if (o2.sqLink != sq && !theirFwd.IsLengthGreaterThan(30.0f))
								continue;
							// (Death Race: one on this same lane goes by the lane's own order - who has less of it left, ties to the lower
							// index - not by who stands in whose way: M1's three at toronto's big room lane mouth stood either side of its
							// first point, each with another "ahead" toward it, and none moved for five minutes)
							if (LsDraceOn() && o2.sqLink == sq && o2.sqAt >= 0 && o2.sqAt < int(q.pts.size()))
							{
								float theirLeft = left(p->pev->origin, o2.sqAt);
								if (theirLeft > mineLeft + 2.0f || (Q_fabs(theirLeft - mineLeft) <= 2.0f && c > idx))
									continue;
							}
							queue = true;
						}
					}
				}
				// (held long at a lane - a knot of bodies the rules above can't untie: on, a moment, as a person would shoulder through)
				if (queue && q.room < 24.0f)
				{
					if (r.laneHeldSince <= 0.0f || now - r.laneHeldAt > 0.6f)
						r.laneHeldSince = now;
					r.laneHeldAt = now;
					// (Death Race: only a knot - nobody gone on along the lane for 3 s. Broken out of a queue that moves, several at a time went for
					// simple's first gap together with 16 runners and stood there two abreast; drtest3 4096 off with the shared mouth)
					bool knot = !LsDraceOn() || Dr3Off(4096) || now - SqMoveAt(sq) > 3.0f;
					if (!knot)
						r.laneHeldSince = Q_max(r.laneHeldSince, now - (4.0f + 3.0f * float(idx % 3)));	// (its turn to shoulder through comes as the knot forms)
					if (knot && now - r.laneHeldSince > 4.0f + 3.0f * float(idx % 3))
					{
						queue = false;
						if (now - r.laneHeldSince > 6.0f + 3.0f * float(idx % 3))
							r.laneHeldSince = now;
					}
				}
				if (queue && q.room < 24.0f)
				{
					// (held in a lane on the way to a wall it was waiting at: still waiting for it - the sacrifice counts that wait)
					if (now - r.clearLastAt < 3.0f)
						r.clearLastAt = now;
					r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
					r.holdLook = q.pts.back();
					r.armedAt = now;
					LsDraceHeld(idx, "lane");
					LsWhy("drace: lets one through the lane first");
					return;
				}
				r.landing = q.pts[r.sqAt];
				// (now and then a lane misjudged - a weak runner's, a reckless one's, almost never a top player's: a corner cut
				// toward a death crate somewhere along it, and it may be the one that kills him. The user's call, 2026-12-12: some
				// break a death crate - lanes are where the crates are close, the berth code kept every runner off them elsewhere)
				if (!q.beam)
				{
					if (r.sqMissLink != sq)
					{
						r.sqMissLink = sq;
						// (this round's one slip, if it's due by now and not spent: a corner of this lane cut, somewhere along it)
						bool due = LsDrSlipDue(idx, this);
						unsigned int h = unsigned(idx * 2654435761u) ^ unsigned((sq + 1) * 40503u) ^ 0x7f4a7c15u;
						h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
						r.sqMissAt = due ? 0.25f + 0.5f * float((h >> 7) % 1000u) / 1000.0f : -1.0f;
						if (due)
							r.slipDone = true;
					}
					float along = q.pts.size() > 1 ? float(r.sqAt) / float(q.pts.size() - 1) : 0.0f;
					if (r.sqMissAt >= 0.0f && Q_fabs(along - r.sqMissAt) < 0.12f)
					{
						// (toward the nearest live death crate beside the line, far enough to touch it)
						Vector p0 = q.pts[r.sqAt];
						float best = 1e9f;
						Vector2D toward(0, 0);
						for (int c = 0; c < LsDraceCrateCount(); c++)
						{
							if (LsDraceCrateKind(c) != LSC_DEATH || !LsDraceCrateLive(c))
								continue;
							Vector klo, khi;
							LsDraceCrateBox(c, &klo, &khi);
							if (klo.z > p0.z + HumanHeight || khi.z < p0.z + 1.0f)
								continue;
							float cx = Q_max(klo.x, Q_min(p0.x, khi.x)), cy = Q_max(klo.y, Q_min(p0.y, khi.y));
							Vector2D off(cx - p0.x, cy - p0.y);
							float dist = Q_max(Q_fabs(off.x), Q_fabs(off.y));
							if (dist < best && off.IsLengthGreaterThan(0.5f))
							{
								best = dist;
								toward = off.Normalize();
							}
						}
						if (best < 48.0f)
						{
							r.landing = Vector(p0.x + toward.x * (best - 16.0f + 6.0f), p0.y + toward.y * (best - 16.0f + 6.0f), p0.z);
							r.sqMissUntil = now + 0.3f;
							if (cv_bot_ls_trace.value > 0.0f && now - r.slimeNoteAt > 1.0f)
							{
								r.slimeNoteAt = now;
								LsTraceNote("drace: misjudges the lane, cuts toward a death crate");
							}
							LsDraceMisjudgeNote(this, 1000 + sq, "a lane");
						}
					}
				}
				// (a tight one - a few units of room: back onto the line and along it, a little ahead of where it is on it,
				// not straight at the next point from wherever it drifted to - that cut the corner of calle's diagonal
				// gaps into the crate, three runners at its #10)
				if (q.room < 8.0f && r.sqAt > 0 && now >= r.sqMissUntil)
				{
					Vector2D a2 = q.pts[r.sqAt - 1].Make2D(), b2 = q.pts[r.sqAt].Make2D(), ab = b2 - a2;
					float len = ab.Length();
					if (len > 1.0f)
					{
						Vector2D dir = ab / len;
						float along = Q_min(len, Q_max(0.0f, DotProduct(pev->origin.Make2D() - a2, dir)) + 10.0f);
						Vector2D t = a2 + dir * along;
						r.landing = Vector(t.x, t.y, q.pts[r.sqAt].z);
					}
				}
				// (a dive: over the hole, no keys - a body sinks in water - down through it, looking down at it)
				if (q.dive && r.sqAt >= 3)
				{
					r.gapArmed = true;
					r.tele = true;
					r.hopSpeed = 120.0f;
					r.climb = false;
					r.armedAt = now;
					r.jumpedAt = -9.0f;
					r.landing = q.pts[3];
					r.holdLook = q.pts[3];
					LsSteer(r.landing);
					LsWhy("drace: dives for the hole");
					return;
				}
				r.gapArmed = true;
				r.tele = true;
				// (slower between them - the narrower, the slower: a run's momentum carries a hull into one)
				r.hopSpeed = (q.room < 4.0f && Dr3Off(131072)) ? 85.0f : q.room < 8.0f ? 110.0f : q.room < 16.0f ? 140.0f : (r.sqAt > 0 ? 200.0f : 0.0f);
				// (Death Race: a sharp turn coming up in a tight lane, slowed into - at 110 a runner's momentum carried it 10 past the turn
				// of calle's maze, the gaps a crate wide, into crate #139; looked for along the lane's next 48, b126)
				if (LsDraceOn() && !q.swim && q.room < 16.0f && r.sqAt >= 1 && r.sqAt < int(q.pts.size()))
				{
					Vector2D in = (q.pts[r.sqAt] - q.pts[r.sqAt - 1]).Make2D();
					if (in.IsLengthGreaterThan(1.0f))
					{
						in = in.Normalize();
						float ahead = (q.pts[r.sqAt] - pev->origin).Make2D().Length();
						for (size_t u = size_t(r.sqAt); u + 1 < q.pts.size() && ahead < 48.0f; u++)
						{
							Vector2D seg = (q.pts[u + 1] - q.pts[u]).Make2D();
							float sl = seg.Length();
							if (sl < 1.0f)
								continue;
							if (DotProduct(seg / sl, in) < 0.8f)
							{
								r.hopSpeed = Q_min(r.hopSpeed, 50.0f + ahead);
								break;
							}
							ahead += sl;
						}
					}
				}
				// (swimming a pool's gaps among death crates: slow, as a careful swimmer - toronto's runners at a swim's pace drifted
				// past its turns into the crates, two a run)
				// (Death Race: stepped in off the bank at a walk, not run in: toronto's runners came off the east bank at 115-200, sank to
				// the crates' height and swam on into one - or Half-Life's water jump fired at a crate's side and threw them up onto it,
				// P4/P7/P8's pool deaths "from" the bank or the air at 48-52)
				if (LsDraceOn() && q.swim && pev->waterlevel == 0 && r.sqAt >= 1 && r.sqAt < int(q.pts.size())
					&& q.pts[r.sqAt].z < GetFeetZ() - 8.0f && (pev->origin - q.pts[r.sqAt]).Make2D().IsLengthLessThan(96.0f))
					r.hopSpeed = 80.0f;
				if (q.swim && pev->waterlevel >= 1)
				{
					r.hopSpeed = 70.0f;	// (100 overshot toronto's pool turns into a crate's corner, M5)
					// (and slower still coming up to a turn: a body in water carries on past it - toronto's swimmers turning from one of
					// its pool's gaps into the next went 16 past the corner into the crates, three a round)
					if (r.sqAt >= 1 && r.sqAt + 1 < int(q.pts.size()))
					{
						Vector2D in = (q.pts[r.sqAt] - q.pts[r.sqAt - 1]).Make2D(), out = (q.pts[r.sqAt + 1] - q.pts[r.sqAt]).Make2D();
						if (in.IsLengthGreaterThan(1.0f) && out.IsLengthGreaterThan(1.0f) && DotProduct(in.Normalize(), out.Normalize()) < 0.85f
							&& (pev->origin - q.pts[r.sqAt]).Make2D().IsLengthLessThan(64.0f))
							r.hopSpeed = 25.0f;
					}
				}
				// (swimming: back onto the lane's line, not straight at its next point - a point a little way on along the line from where the
				// body is beside it. Aimed at the far point, a swimmer 10 off the line stayed 10 off it, and toronto's pool gaps leave a body 16
				// a side: M3's two crate deaths there were 14 and 15 off the middle of a gap)
				Vector aim = r.landing;
				if (q.swim && pev->waterlevel >= 1 && r.sqAt >= 1 && r.sqAt < int(q.pts.size()))
				{
					Vector2D a = q.pts[r.sqAt - 1].Make2D(), ab = q.pts[r.sqAt].Make2D() - a;
					float len = ab.Length();
					if (len > 1.0f)
					{
						Vector2D u = ab / len;
						float along = Q_max(0.0f, Q_min(len, DotProduct(pev->origin.Make2D() - a, u)));
						Vector2D onLine = a + u * Q_min(len, along + 28.0f);
						aim = Vector(onLine.x, onLine.y, r.landing.z);
					}
				}
				// (on the lane's line, not just at its next point: a swimmer drifts, and steering only at the point let it come up to the
				// crates 14-18 off a 64-wide gap's middle - at toronto's pool the surface is 16 over the crates' tops, so a body at the
				// surface is already at their height and only its place across the gap keeps it off them; five of nine crate deaths on
				// b82. Aimed a little ahead of the nearest point of the segment it's on, slower while it's off the line)
				if (q.swim && pev->waterlevel >= 1 && r.sqAt >= 1 && r.sqAt < int(q.pts.size()) && now >= r.sqMissUntil)	// (not over a misjudge's own cut)
				{
					Vector2D a = q.pts[r.sqAt - 1].Make2D(), ab = q.pts[r.sqAt].Make2D() - a;
					float len = ab.Length();
					if (len > 1.0f)
					{
						Vector2D dir = ab / len;
						float along = Q_max(0.0f, Q_min(len, DotProduct(pev->origin.Make2D() - a, dir)));
						Vector2D cp = a + dir * along;
						float off = (pev->origin.Make2D() - cp).Length();
						Vector2D ai2 = a + dir * Q_min(len, along + Q_max(12.0f, 28.0f - off));
						r.landing = Vector(ai2.x, ai2.y, r.landing.z);
						aim = r.landing;
						if (off > 4.0f)
							r.hopSpeed = Q_min(r.hopSpeed, 60.0f);
					}
				}
				// (eyes level on where it swims: the forward key in water goes the way the eyes point)
				// (and bobbing up to the feet only in it, too: a swimmer at the surface comes up out of the water to its waist between
				// strokes, and there it moves as in the air - no swim look, no pace cap - toronto's swimmers on the pool's north lane looked
				// round the room, reached 130 and drifted 18 off the lane into crate #62, P13)
				if (q.swim && pev->waterlevel >= 1 && r.sqAt < int(q.pts.size()) && r.sqAt >= 1 && q.pts[r.sqAt].z < GetFeetZ() + 24.0f)
				{
					Vector lk(aim.x, aim.y, pev->origin.z + pev->view_ofs.z);
					SetLookAt("Loner-Strike: drace swim", &lk, PRIORITY_HIGH, 0.3f);
				}
				if (q.swim && pev->waterlevel >= 1 && r.sqAt >= 1)
				{
					r.swimAim = aim;
					r.swimAimAt = now;
				}
				r.climb = false;
				r.armedAt = now;
				r.jumpedAt = -9.0f;
				LsSteer(aim);
				LsWhy("drace: through the death crates");
				return;
			}
		}
		// (Death Race: low death crates across the way - a duck-jump over them, from far enough back that the tucked
		// feet are up before the hull gets there; armed for LsDrDrive like a gap. Shot or broken: walked)
		{
			int k = CrateLinkOf(Index(A), Index(B));
			// (no floor all along the link's line - toronto's fourth pad is all freeze crate, linked "through" it from the pad
			// before, over the acid: walked at, held at the edge, then into the acid - it's a gap: jumped, the crate breaks)
			if (k >= 0 && s_crateLinks[k].floorAll < 0)
			{
				CrateLink &Lw = s_crateLinks[k];
				Lw.floorAll = 1;
				Vector2D ln = (Lw.b - Lw.a).Make2D();
				float ll = ln.Length();
				for (float a2 = 0.0f; a2 <= ll && Lw.floorAll; a2 += 8.0f)
				{
					Vector q(Lw.a.x + ln.x / Q_max(1.0f, ll) * a2, Lw.a.y + ln.y / Q_max(1.0f, ll) * a2, Q_max(Lw.a.z, Lw.b.z) + HalfHumanHeight);
					float gz;
					Vector gn;
					if (!GroundBelow(q, HalfHumanHeight + StepHeight + 24.0f, &gz, &gn) || gz < Q_min(Lw.a.z, Lw.b.z) - StepHeight - 8.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
						Lw.floorAll = 0;
				}
			}
			if (k >= 0 && s_crateLinks[k].floorAll == 0)
				k = -1;
			if (k >= 0)
			{
				const CrateLink &L = s_crateLinks[k];
				bool live = L.wall;	// (a thin wall: always there to duck-jump)
				for (int c : L.crates)
					live = live || (L.hurdle ? (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c)) : WallBlocks(L, c));
				// (open, and the hole further along the wall than it stands - the wall's one link is at one column of it:
				// along to the hole's mouth first; simple's runners spread along its wide wall pressed into it where they
				// stood, "stuck" by the 10, while the hole stood open 300 off)
				// (straight along only over floor all the way - toronto's runners went "along the wall" to an opened hole across the
				// pit in the middle of its big room, fell 500 and died: else the path's own way there)
				bool alongFloor = true;
				// (not one already in the hole, past its mouth along its line: calle's -472 field is 176 deep, and runners half way through
				// it, 200 from the mouth, were sent back "along the wall" to it and in again, by turns, for minutes - jailbreak_b2's top floor
				// the same, J124, b130)
				{
					Vector2D ab = (L.b - L.a).Make2D();
					float abl = ab.Length();
					if (abl > 1.0f)
					{
						float al = DotProduct(pev->origin.Make2D() - L.a.Make2D(), ab / abl);
						Vector2D off = pev->origin.Make2D() - (L.a.Make2D() + ab / abl * al);
						if (al > -8.0f && al < abl + 16.0f && off.IsLengthLessThan(48.0f))
							alongFloor = false;
					}
				}
				if (alongFloor && !live && !L.hurdle && (pev->origin - L.a).Make2D().IsLengthGreaterThan(200.0f) && (pev->origin - L.a).Make2D().IsLengthLessThan(900.0f))
				{
					Vector2D dl = (L.a - pev->origin).Make2D();
					float dlen = dl.Length();
					float feet = GetFeetZ();
					for (float t = 16.0f; t < dlen && alongFloor; t += 16.0f)
					{
						Vector q(pev->origin.x + dl.x / dlen * t, pev->origin.y + dl.y / dlen * t, pev->origin.z);
						float gz;
						Vector gn;
						if (!GroundBelow(q, HalfHumanHeight + StepHeight + 24.0f, &gz, &gn) || gz < feet - StepHeight - 24.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz))
							|| LsDraceNearDeath(Vector(q.x, q.y, gz), 12.0f) || !HullFloorAt(q, feet, StepHeight + 24.0f))
							alongFloor = false;	// (and clear of death crates: toronto's runner pressed along its stacked wall's corner, held off by the berth)
					}
				}
				if (!live && !L.hurdle && alongFloor && (pev->origin - L.a).Make2D().IsLengthGreaterThan(200.0f) && (pev->origin - L.a).Make2D().IsLengthLessThan(900.0f)
					&& Q_fabs(pev->origin.z - HalfHumanHeight - L.a.z) < 60.0f)
				{
					r.landing = L.a;
					r.gapArmed = true;
					r.tele = true;
					r.hopSpeed = 0.0f;
					r.climb = false;
					r.armedAt = now;
					r.jumpedAt = -9.0f;
					LsSteer(L.a);
					LsWhy("drace: along the wall to the hole");
					if (cv_bot_ls_trace.value > 0.0f && now - r.noArmNoteAt > 2.0f)
					{
						r.noArmNoteAt = now;
						char note[160];
						Q_snprintf(note, sizeof(note), "drace: along the wall to hole %d at %.0f %.0f %.0f (%.0f off), link %d -> %d", k, L.a.x, L.a.y, L.a.z,
							(pev->origin - L.a).Make2D().Length(), s_areas[L.from]->GetID(), s_areas[L.to]->GetID());
						LsTraceNote(note);
					}
					return;
				}
				bool inHole = false;
				{
					Vector2D ab = (L.b - L.a).Make2D();
					float abl = ab.Length();
					if (abl > 1.0f)
					{
						float al = DotProduct(pev->origin.Make2D() - L.a.Make2D(), ab / abl);
						Vector2D off = pev->origin.Make2D() - (L.a.Make2D() + ab / abl * al);
						inHole = al > -8.0f && al < abl - 8.0f && off.IsLengthLessThan(48.0f);
					}
				}
				if (!live && !L.hurdle && ((pev->origin - L.a).Make2D().IsLengthLessThan(200.0f) || inHole))
				{
					// (a hole under crates still standing, or under a low lintel: crouched through it)
					if (WallLow(L) || L.crawl)
					{
						Crouch();
						r.holeDuckUntil = now + 0.4f;
					}
					// (a wall opened: straight through the hole, its line)
					Vector2D dir = (L.b - L.a).Make2D();
					float len = dir.Length();
					if (len > 1.0f)
					{
						dir = dir / len;
						float along = DotProduct(pev->origin.Make2D() - L.a.Make2D(), dir);
						Vector2D side = pev->origin.Make2D() - (L.a.Make2D() + dir * along);
						// (one at a time through a hole: one nearer the far side and close goes first)
						float mine = (pev->origin - L.b).Make2D().Length();
						for (int c = 1; c <= gpGlobals->maxClients; c++)
						{
							CBasePlayer *p = UTIL_PlayerByIndex(c);
							if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT || (p->pev->origin - pev->origin).IsLengthGreaterThan(80.0f))
								continue;
							float theirs = (p->pev->origin - L.b).Make2D().Length();
							// (only behind one going through it now - not one standing near it for something else, which held
							// the whole queue at simple's wall)
							const Runner &o = s_run[c];
							bool going = o.tele && now - o.armedAt < 0.4f && ((o.landing - L.b).Make2D().IsLengthLessThan(8.0f) || (o.landing - L.a).Make2D().IsLengthLessThan(8.0f));
							// (and not one through already, past the far side - one standing just past it, its next way starting there,
							// held badday's whole queue at its doorway hole, each in turn)
							float theirAlong = DotProduct(p->pev->origin.Make2D() - L.a.Make2D(), dir);
							if (going && theirs < mine && theirs < len + 40.0f && theirAlong < len - 8.0f)
							{
								r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
								r.holdLook = L.b;
								// (clear of the hole while waiting: back along the way in, not in its mouth)
								if ((pev->origin - L.a).Make2D().IsLengthLessThan(100.0f))
								{
									r.stepTo = L.a - Vector(dir.x, dir.y, 0.0f) * 110.0f;
									r.stepUntil = now + 0.25f;
								}
								LsDraceHeld(idx, "hole");
								LsWhy("drace: lets one through the hole first");
								return;
							}
						}
						r.landing = (along < 0.0f && side.IsLengthGreaterThan(6.0f)) ? L.a : L.b;
						// (Death Race: in the hole off its line - back onto the line first, nearly square to it, not straight at the far end: calle's
						// start field, a runner 8 off a hole's line steered at its end, the crate beside the line took the move toward it away, and
						// it stood there for the round, b145)
						if (LsDraceOn() && along >= -8.0f && along < len && side.IsLengthGreaterThan(3.0f))
						{
							Vector2D p3 = L.a.Make2D() + dir * Q_min(len, along + 4.0f + side.Length() * 0.5f);
							r.landing = Vector(p3.x, p3.y, r.landing.z);
						}
						bool skipHole = false;
						// (Death Race: straight at it only over floor - toronto's runners went for the far end of the hole at its
						// left corridor's corner across the corner of its big room's pit: along the hole's own line instead)
						{
							Vector2D dl = (r.landing - pev->origin).Make2D();
							float dlen = dl.Length();
							float feet = GetFeetZ();
							bool ok = true;
							for (float t = 16.0f; t < dlen && ok; t += 16.0f)
							{
								Vector q(pev->origin.x + dl.x / dlen * t, pev->origin.y + dl.y / dlen * t, pev->origin.z);
								float gz;
								Vector gn;
								if (!GroundBelow(q, HalfHumanHeight + StepHeight + 24.0f, &gz, &gn) || gz < feet - StepHeight - 24.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz))
									|| !HullFloorAt(q, feet, StepHeight + 24.0f))
									ok = false;
							}
							if (!ok)
							{
								float onLine = Q_max(0.0f, Q_min(len, along + 24.0f));
								Vector2D p2 = L.a.Make2D() + dir * onLine;
								// (Death Race: well off the line beside it, onto the line straight across first where that's floor -
								// toronto's runners on its big room's top walkway 32 west of the hole's line cut the corner over the pit
								// to the line ahead and stood held at the edge, N9)
								if (LsDraceOn() && along >= 0.0f && along < len && side.IsLengthGreaterThan(10.0f))
								{
									Vector2D p3 = L.a.Make2D() + dir * along;
									Vector2D d3 = p3 - pev->origin.Make2D();
									float l3 = d3.Length();
									bool ok3 = true;
									for (float t = 8.0f; t <= l3 + 0.01f && ok3; t += 8.0f)
									{
										Vector q(pev->origin.x + d3.x / l3 * Q_min(t, l3), pev->origin.y + d3.y / l3 * Q_min(t, l3), pev->origin.z);
										float gz;
										Vector gn;
										if (!GroundBelow(q, HalfHumanHeight + StepHeight + 24.0f, &gz, &gn) || gz < feet - StepHeight - 24.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz))
											|| !HullFloorAt(q, feet, StepHeight + 24.0f))
											ok3 = false;
									}
									if (ok3)
										p2 = p3 + dir * 4.0f;
								}
								r.landing = Vector(p2.x, p2.y, r.landing.z);
								// (still short of the hole's mouth, and no floor straight to it: the path's own way there first -
								// toronto's runners up its left corridor went straight for the top row's hole across the corner of
								// the pit, past the freeze crate the corner's way goes through)
								if (along < 0.0f)
									skipHole = true;
							}
						}
						// (now and then the hole misjudged - a weak or reckless runner's: a corner cut toward a death crate still
						// standing beside it; the user's call, 2026-12-12 - some break a death crate)
						{
							int key = -(k + 2);
							if (r.sqMissLink != key)
							{
								r.sqMissLink = key;
								// (this round's one slip near death crates, if it's due and not spent - LsDrSlipDue, b145; it was a roll for every hole)
								bool due = LsDrSlipDue(idx, this);
								r.sqMissAt = due ? 1.0f : -1.0f;
								if (due)
									r.slipDone = true;
							}
							if (r.sqMissAt > 0.0f && along > -48.0f && along < len + 8.0f)
							{
								Vector p0 = pev->origin;
								float best = 1e9f;
								Vector2D toward(0, 0);
								for (int c = 0; c < LsDraceCrateCount(); c++)
								{
									if (LsDraceCrateKind(c) != LSC_DEATH || !LsDraceCrateLive(c))
										continue;
									Vector klo, khi;
									LsDraceCrateBox(c, &klo, &khi);
									if (klo.z > GetFeetZ() + HumanHeight || khi.z < GetFeetZ() + 1.0f)
										continue;
									float cx = Q_max(klo.x, Q_min(p0.x, khi.x)), cy = Q_max(klo.y, Q_min(p0.y, khi.y));
									Vector2D off(cx - p0.x, cy - p0.y);
									float dist = Q_max(Q_fabs(off.x), Q_fabs(off.y));
									if (dist < best && off.IsLengthGreaterThan(0.5f))
									{
										best = dist;
										toward = off.Normalize();
									}
								}
								if (best < 48.0f)
								{
									r.landing = Vector(p0.x + toward.x * (best - 10.0f) + dir.x * 8.0f, p0.y + toward.y * (best - 10.0f) + dir.y * 8.0f, r.landing.z);
									r.sqMissUntil = now + 0.3f;
									if (cv_bot_ls_trace.value > 0.0f && now - r.slimeNoteAt > 1.0f)
									{
										r.slimeNoteAt = now;
										LsTraceNote("drace: misjudges the hole, cuts toward a death crate");
									}
									LsDraceMisjudgeNote(this, 2000 + k, "a hole");
								}
							}
						}
						if (skipHole)
						{
							r.gapArmed = false;
							break;	// (the path walks it)
						}
						r.gapArmed = true;
						r.tele = true;
						r.hopSpeed = 170.0f;
						r.climb = false;
						// (the hole's floor a jump up - badday's row stood on a strip 48 over the floor: up onto it, a climb)
						{
							float base = 1e9f;
							for (int c : L.crates)
							{
								Vector clo, chi;
								LsDraceCrateBox(c, &clo, &chi);
								base = Q_min(base, clo.z);
							}
							if (base < 1e8f && base > GetFeetZ() + StepHeight && base < GetFeetZ() + 60.0f && along < 0.0f)
							{
								r.tele = false;
								r.climb = true;
								r.duckJump = true;
								r.hopSpeed = 0.0f;
								r.takeoff = pev->origin;
								r.gapDir = dir;
								// (the edge: the crates' near face, along the way across)
								float comp = L.axis == 0 ? dir.x : dir.y;
								float face = comp > 0.0f ? L.lo : L.hi;
								Vector2D onFace = L.a.Make2D();
								(L.axis == 0 ? onFace.x : onFace.y) = face;
								r.edge = DotProduct(onFace, dir);
							}
						}
						r.armedAt = now;
						r.jumpedAt = -9.0f;
						LsSteer(r.landing);
						LsWhy("drace: through the hole in the death crates");
						if (cv_bot_ls_trace.value > 0.0f && now - r.noArmNoteAt > 2.0f)
						{
							r.noArmNoteAt = now;
							char note[400];
							Q_snprintf(note, sizeof(note), "drace: through hole %d, %.0f %.0f -> %.0f %.0f, steering for %.0f %.0f", k, L.a.x, L.a.y, L.b.x, L.b.y, r.landing.x, r.landing.y);
							// (not moving in it: what's in front - tests)
							if (pev->velocity.Make2D().IsLengthLessThan(10.0f))
							{
								Vector2D fd = (r.landing - pev->origin).Make2D();
								if (fd.IsLengthGreaterThan(1.0f))
								{
									fd = fd.Normalize();
									TraceResult tf;
									UTIL_TraceHull(pev->origin, pev->origin + Vector(fd.x, fd.y, 0.0f) * 40.0f, dont_ignore_monsters, human_hull, ENT(pev), &tf);
									int nc = -1;
									float nd = 1e9f;
									for (int c2 = 0; c2 < LsDraceCrateCount(); c2++)
									{
										if (LsDraceCrateKind(c2) != LSC_DEATH || !LsDraceCrateLive(c2))
											continue;
										Vector klo, khi;
										LsDraceCrateBox(c2, &klo, &khi);
										float cx = Q_max(klo.x, Q_min(pev->origin.x, khi.x)), cy = Q_max(klo.y, Q_min(pev->origin.y, khi.y));
										float dd2 = Q_max(Q_fabs(cx - pev->origin.x), Q_fabs(cy - pev->origin.y));
										if (dd2 < nd && klo.z < pev->origin.z + 36.0f && khi.z > pev->origin.z - 36.0f)
										{
											nd = dd2;
											nc = c2;
										}
									}
									int len2 = int(Q_strlen(note));
									Q_snprintf(note + len2, sizeof(note) - len2, " - still: ahead %.2f %s '%s', nearest death crate #%d at %.0f, in the link %d", tf.flFraction,
										tf.pHit && !FNullEnt(tf.pHit) ? STRING(VARS(tf.pHit)->classname) : "-", tf.pHit && !FNullEnt(tf.pHit) ? STRING(VARS(tf.pHit)->netname) : "",
										nc, nd, nc >= 0 && std::find(L.crates.begin(), L.crates.end(), nc) != L.crates.end() ? 1 : 0);
								}
							}
							LsTraceNote(note);
						}
						return;
					}
				}
				bool hurd = L.hurdle || DraceGravityHurdle(L, this);
				if (live && !hurd)
					continue;	// (a wall still standing: shot or waited at - LsDraceRunTick - never jumped at)
				if (live && hurd)
				{
					int ax = L.axis, lat = 1 - ax;
					float sign = (*B->GetCenter())[ax] > (*A->GetCenter())[ax] ? 1.0f : -1.0f;
					Vector2D dir = ax == 0 ? Vector2D(sign, 0.0f) : Vector2D(0.0f, sign);
					float front = sign > 0.0f ? L.lo : L.hi, back = sign > 0.0f ? L.hi : L.lo;
					float latAt = Q_max(L.latLo + 18.0f, Q_min(pev->origin[lat], L.latHi - 18.0f));
					if (L.latHi - L.latLo < 36.0f)
						latAt = 0.5f * (L.latLo + L.latHi);
					Vector takeoff, land;
					takeoff[ax] = front - sign * 58.0f;
					land[ax] = back + sign * 44.0f;
					// (a thin wall: from the near floor's lip, landing just past it - calle's plateau before its wall is 25 deep)
					if (L.wall)
					{
						takeoff[ax] = front - sign * 6.0f;
						land[ax] = back + sign * 24.0f;
					}
					takeoff[lat] = land[lat] = latAt;
					takeoff.z = land.z = L.floorZ;
					if ((pev->origin - takeoff).Make2D().IsLengthGreaterThan(320.0f))
						continue;
					// (over it already - at or past the landing, on its far floor: done, not armed again back the other way. calle's runner over
					// the end's crate column stood at its landing for minutes, the jump re-armed and let go each time, C161, b162)
					if (LsDraceOn() && pev->origin[ax] * sign > (back + sign * 16.0f) * sign && Q_fabs(GetFeetZ() - L.floorZ) < 40.0f && (pev->flags & FL_ONGROUND))
						continue;
					// (Death Race: near the takeoff too slow for the jump to clear them - back off for a run-up first, 90 out the way it came,
					// then at them: calle's deck runner stood at its crate column's takeoff at 0 u/s, crept on into crate #90, b149)
					if (LsDraceOn() && !L.wall && Dr3Off(262144))
					{
						Vector runUp(takeoff.x - dir.x * 90.0f, takeoff.y - dir.y * 90.0f, takeoff.z);
						float alongT = DotProduct(pev->origin.Make2D() - takeoff.Make2D(), dir);
						float sp = DotProduct(pev->velocity.Make2D(), dir);
						if (now < r.hurdleRunUntil || (alongT > -40.0f && sp < 120.0f && now - r.hurdleRunAt > 2.0f))
						{
							if (now >= r.hurdleRunUntil)
							{
								r.hurdleRunAt = now;
								r.hurdleRunUntil = now + 1.2f;
							}
							float gz;
							Vector gn;
							bool floorBack = GroundBelow(Vector(runUp.x, runUp.y, takeoff.z + 30.0f), 60.0f, &gz, &gn) && Q_fabs(gz - takeoff.z) < 20.0f;
							if (floorBack && (pev->origin - runUp).Make2D().IsLengthGreaterThan(16.0f) && alongT > -86.0f)
							{
								r.gapArmed = true;
								r.tele = true;
								r.hopSpeed = 0.0f;
								r.hurdle = false;
								r.climb = false;
								r.armedAt = now;
								r.jumpedAt = -9.0f;
								r.landing = runUp;
								LsSteer(runUp);
								LsWhy("drace: back for a run at the duck-jump");
								return;
							}
							r.hurdleRunUntil = 0.0f;
						}
					}
					// (Death Race: one at a time at a duck-jump - another runner ahead on the same line, nearer its takeoff and not yet over the
					// crates: held a run-up and a body back, its berth on, as a person waits a turn. calle's deck column #90: the field packed
					// in behind the one at the takeoff, it had no room to back up for a run, crept on at 0-50 u/s and walked into #90 - about
					// a death a screen at every skill, the rest queued 30 s. Not for long behind one that doesn't go: after 6-9 s, not for 5 s.
					// drtest2 524288 off, b160)
					if (LsDraceOn() && !L.wall && Dr3Off(524288) && now >= r.hurNoYieldUntil)
					{
						float mine = DotProduct(takeoff.Make2D() - pev->origin.Make2D(), dir);
						float nearest = -1e9f;
						if (mine > 6.0f && mine < 180.0f)
							for (int c = 1; c <= gpGlobals->maxClients; c++)
							{
								CBasePlayer *p = UTIL_PlayerByIndex(c);
								if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT)
									continue;
								float theirs = DotProduct(takeoff.Make2D() - p->pev->origin.Make2D(), dir);
								Vector2D rel = (p->pev->origin - pev->origin).Make2D();
								float side = Q_fabs(rel.x * dir.y - rel.y * dir.x);
								if (theirs < mine - 8.0f && theirs > -60.0f && side < 40.0f && Q_fabs(p->pev->origin.z - pev->origin.z) < 48.0f)
									nearest = Q_max(nearest, theirs);
							}
						if (nearest > -1e8f && (mine - nearest < 110.0f || mine < 130.0f))
						{
							if (now - r.hurHeldSeen > 1.0f)
								r.hurHeldSince = now;
							r.hurHeldSeen = now;
							if (now - r.hurHeldSince > 6.0f + 3.0f * float(entindex() % 2))
								r.hurNoYieldUntil = now + 5.0f;
							r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
							r.holdLook = land;
							r.gapArmed = false;
							r.hurdle = false;
							LsDraceHeld(entindex());
							// (a step back if it's come too close: room for the one ahead to back off for its run)
							float gz;
							Vector gn;
							Vector back(pev->origin.x - dir.x * 48.0f, pev->origin.y - dir.y * 48.0f, pev->origin.z);
							if ((mine - nearest < 80.0f || mine < 100.0f) && GroundBelow(back, HalfHumanHeight + StepHeight + 4.0f, &gz, &gn) && Q_fabs(gz - L.floorZ) < 20.0f
								&& !LsDraceNearDeath(Vector(back.x, back.y, gz), 20.0f))
								LsSteer(back);
							LsWhy("drace: lets one take the duck-jump first");
							return;
						}
					}
					r.gapArmed = true;
					r.tele = false;
					r.hurdle = true;
					r.hopSpeed = 0.0f;
					r.climb = false;
					r.armedAt = now;
					r.takeoff = takeoff;
					r.landing = land;
					r.gapDir = dir;
					r.edge = DotProduct(takeoff.Make2D(), dir);
					r.duckJump = true;
					r.wallHop = L.wall;
					LsSteer(land);
					SetLookAt("Loner-Strike: the hurdle", &land, PRIORITY_HIGH, 0.3f);
					LsWhy("drace: a duck-jump over death crates");
					return;
				}
			}
		}
		// a door between the two (a linked door, whichever pair of areas the path crosses it by): shut, its
		// button or a wait (LsDrTick)
		if (!s_doorLinks.empty() && (pev->origin - *B->GetCenter()).Make2D().IsLengthLessThan(400.0f))
		{
			Vector a = *A->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f), b = *B->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
			TraceResult tr;
			UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tr);
			if (tr.flFraction < 1.0f && tr.pHit)
			{
				for (size_t k = 0; k < s_doorLinks.size(); k++)
				{
					CBaseEntity *pDoor = s_doorLinks[k].door;
					// (or another piece of the same door: starwars' start door is four func_doors by one name, and only one of
					// them was linked - runners at another piece pushed on it, never waiting nor sending one to the button)
					if (pDoor && (pDoor->edict() == tr.pHit || (!FStringNull(pDoor->pev->targetname) && !FStringNull(tr.pHit->v.targetname)
						&& FStrEq(STRING(pDoor->pev->targetname), STRING(tr.pHit->v.targetname)) && DoorPieceOf(pDoor, CBaseEntity::Instance(tr.pHit)))))
					{
						// (Death Race: open already and staying so - its leaf swung across the way: another way round it, not a wait
						// for it to open - jailbreak_b2's start doors open into the tower across the way to its staircase)
						CBaseEntity *pHitDoor = CBaseEntity::Instance(tr.pHit);
						Vector ra, rb;
						// (a sliding door open with room under or beside it - jailbreak_b2's touch door at the top of its tower rises 56, ducked
						// under: no leaf to go round - through where there's room, ducked if that's all, as for a door seen opening)
						if (LsDraceOn() && pHitDoor && FClassnameIs(pHitDoor->pev, "func_door") && static_cast<CBaseToggle *>(pHitDoor)->m_toggle_state == TS_AT_TOP)
						{
							int dk = LsDrDoorLinkFor(tr.pHit);
							Vector through;
							bool duck = false;
							if (dk >= 0 && DoorGap(dk, pev->origin, &through, &duck))
							{
								r.doorLink = dk;
								r.doorThrough = through;
								r.doorThroughUntil = now + 2.0f;
								r.doorDuck = duck;
								LsSteer(through);
								r.goalBy = "through the door"; r.goalByAt = now;
								LsWhy("deathrun: door open");
								return;
							}
						}
						if (LsDraceOn() && pHitDoor && !FClassnameIs(pHitDoor->pev, "func_door") && static_cast<CBaseToggle *>(pHitDoor)->m_toggle_state == TS_AT_TOP && !DraceOpenDoorAcross(A, B, &ra, &rb))
						{
							// (open, a way round its leaf's end: along that way, not straight at the leaf - jailbreak_b2's runners pushed on
							// the start door's south leaf, the way round it a body's width south of where they pressed)
							Vector2D toA = (ra - pev->origin).Make2D(), ab = (rb - ra).Make2D();
							float abl = ab.Length();
							bool pastA = abl > 1.0f && DotProduct(pev->origin.Make2D() - ra.Make2D(), ab / abl) > -4.0f;
							Vector aim = pastA ? rb + Vector(ab.x / Q_max(1.0f, abl) * 24.0f, ab.y / Q_max(1.0f, abl) * 24.0f, 0.0f) : ra;
							if (!pastA || (pev->origin - rb).Make2D().IsLengthGreaterThan(16.0f))
							{
								LsSteer(aim);
								r.goalBy = "round the open door's leaf"; r.goalByAt = now;
								LsWhy("drace: round the open door's leaf");
								return;
							}
							(void)toA;
							continue;
						}
						if (LsDraceOn() && pHitDoor && static_cast<CBaseToggle *>(pHitDoor)->m_toggle_state == TS_AT_TOP)
						{
							DestroyPath();
							r.moveState = -1.0f;
							LsWhy("drace: an open door's leaf across the way - round it");
							return;
						}
						r.openDoor = LsDrDoorLinkFor(tr.pHit);
						r.openPiece = ENTINDEX(tr.pHit);
						LsDrNoArm(this, r, "a door between", A, B);
						return;
					}
				}
			}
		}
		// (a low passage: ducked through, walked straight - not a gap to jump)
		if (s_crouchLinks.count(std::make_pair(A->GetID(), B->GetID())))
		{
			if ((pev->origin - *B->GetCenter()).Make2D().IsLengthLessThan(240.0f))
			{
				r.duckUntil = now + 0.6f;
				Vector bp;
				B->GetClosestPointOnArea(&pev->origin, &bp);
				Vector2D dd = (bp - pev->origin).Make2D();
				float dl = dd.Length();
				if (dl > 1.0f)
					bp = bp + Vector(dd.x / dl * 24.0f, dd.y / dl * 24.0f, 0.0f);
				LsSteer(bp);
				r.goalBy = "low passage"; r.goalByAt = now;
				return;
			}
			continue;
		}
		// (a ledge a jump climbs: touching, but higher than a step - jumped like a gap, tucked)
		bool climb = false;
		if (!LsDrSeparated(A, B))
		{
			Vector pa, pb;
			const Vector *cb = B->GetCenter();
			A->GetClosestPointOnArea(cb, &pa);
			B->GetClosestPointOnArea(&pa, &pb);
			float rise = pb.z - pa.z;
			// (Death Race: the real floors either side, a little into each - an area's plane can run under a stair's stringer, and
			// jailbreak_b2's runners "walked" from the floor into the stringer's side, 27 up, the round long)
			Vector upOn;
			bool realClimb = false;
			if (LsDraceOn())
			{
				Vector2D dd = (*cb - *A->GetCenter()).Make2D();
				dd = dd.IsLengthGreaterThan(1.0f) ? dd.Normalize() : Vector2D(1, 0);
				float gza, gzb;
				Vector gn;
				edict_t *hitB = nullptr;
				// (not a crate's top: calle's channel end, its hurdle's crate shot - the way past read as a ledge onto the death crate beside
				// it, and a runner jumped "up onto the ledge" into it, b135)
				if (GroundBelow(Vector(pa.x - dd.x * 4.0f, pa.y - dd.y * 4.0f, pa.z + 30.0f), 60.0f, &gza, &gn)
					&& GroundBelow(Vector(pb.x + dd.x * 12.0f, pb.y + dd.y * 12.0f, pb.z + 60.0f), 90.0f, &gzb, &gn, &hitB)
					&& !(hitB && !FNullEnt(hitB) && LsDraceCrateOf(hitB) >= 0))
				{
					// (the feet only when standing on a floor: a swimmer's feet are under the bank - toronto's pool west lip read its two
					// flat bank areas 323 -> 324 as a 32 climb, armed it from the water and jumped at the lip along the wall, P8)
					bool feetCount = (pev->flags & FL_ONGROUND) && pev->waterlevel < 2;
					float r2 = gzb - (feetCount ? Q_min(gza, GetFeetZ() + 2.0f) : gza);
					if (r2 > rise && r2 > 20.0f)
					{
						realClimb = true;
						upOn = Vector(pb.x + dd.x * 12.0f, pb.y + dd.y * 12.0f, gzb);
					}
					rise = Q_max(rise, r2);
				}
			}
			climb = rise > 20.0f && rise <= 56.0f;
			if (!climb)
				continue;
			// (Death Race: a high one with a block a step or two up beside the way - onto that first: calle's channel ends at a block 56
			// over its floor under a low ceiling, with one 28 up beside it; jumped at straight, the runner bonked its head the round long)
			if (realClimb && rise > 38.0f && (pev->flags & FL_ONGROUND))
			{
				float feetZ = GetFeetZ();
				Vector2D dd = (*cb - *A->GetCenter()).Make2D();
				dd = dd.IsLengthGreaterThan(1.0f) ? dd.Normalize() : Vector2D(1, 0);
				Vector2D pp(-dd.y, dd.x);
				float bestD = 1e9f;
				Vector best;
				for (float t = -32.0f; t <= 24.0f; t += 8.0f)
					for (float l = -48.0f; l <= 48.0f; l += 8.0f)
					{
						Vector q(pb.x + dd.x * t + pp.x * l, pb.y + dd.y * t + pp.y * l, upOn.z + 20.0f);
						float gz;
						Vector gn;
						edict_t *hq = nullptr;
						if (!GroundBelow(q, 90.0f, &gz, &gn, &hq) || gn.z < 0.7f || (hq && !FNullEnt(hq) && LsDraceCrateOf(hq) >= 0))
							continue;
						float up1 = gz - feetZ, up2 = upOn.z - gz;
						if (up1 <= StepHeight + 2.0f || up1 > 40.0f || up2 > 40.0f || up2 < -2.0f)
							continue;
						TraceResult ht;
						Vector at(q.x, q.y, gz + 18.5f);
						UTIL_TraceHull(at, at, ignore_monsters, head_hull, nullptr, &ht);
						if (ht.fStartSolid || ht.fAllSolid)
							continue;
						float dq = (pev->origin - q).Make2D().Length();
						if (dq < bestD)
						{
							bestD = dq;
							best = Vector(q.x, q.y, gz);
						}
					}
				if (bestD < 1e8f)
				{
					rise = best.z - feetZ;
					upOn = best;
				}
			}
			// (Death Race: a ledge only the real floor shows - the nav's own jump search reads the plane, and lands back where it
			// stood: up to the edge, then a jump straight onto it, the way held, tucked for a high one)
			if (realClimb && (pev->flags & FL_ONGROUND) && Q_fabs(GetFeetZ() - pa.z) < 30.0f)
			{
				Vector2D to = (upOn - pev->origin).Make2D();
				float tl = to.Length();
				if (tl > 1.0f && tl < 240.0f)
				{
					Vector2D dir = to / tl;
					// (square to it: from straight back off the edge, not sliding along its face)
					Vector edgeAt(upOn.x - dir.x * 34.0f, upOn.y - dir.y * 34.0f, pev->origin.z);
					// (not along a line that brushes a death crate, nor up onto one: calle's channel end, a runner went for "the ledge" on a
					// slant past crate #109's corner and touched it, b150)
					bool crateWay = false;
					{
						Vector2D ln = (upOn - pev->origin).Make2D();
						float ll = ln.Length();
						for (float t = 0.0f; t <= ll && !crateWay; t += 8.0f)
						{
							Vector q(pev->origin.x + ln.x / Q_max(1.0f, ll) * t, pev->origin.y + ln.y / Q_max(1.0f, ll) * t, GetFeetZ() + (upOn.z - GetFeetZ()) * (t / Q_max(1.0f, ll)));
							crateWay = LsDraceNearDeath(q, 3.0f);
						}
					}
					if (crateWay)
					{
						if (cv_bot_ls_trace.value > 1.0f && now - r.edgeNoteAt > 1.0f)
						{
							r.edgeNoteAt = now;
							LsTraceNote(UTIL_VarArgs("drace: no ledge jump to %.0f %.0f %.0f (#%d -> #%d) - a death crate on the way", upOn.x, upOn.y, upOn.z, A->GetID(), B->GetID()));
						}
						continue;
					}
					if ((pev->origin - edgeAt).Make2D().IsLengthGreaterThan(14.0f) && tl > 40.0f)
					{
						LsSteer(edgeAt);
						r.goalBy = "up to the ledge"; r.goalByAt = now;
						if (cv_bot_ls_trace.value > 1.0f && now - r.edgeNoteAt > 1.0f)
						{
							r.edgeNoteAt = now;
							LsTraceNote(UTIL_VarArgs("drace: to the ledge at %.0f %.0f %.0f (#%d -> #%d, up %.0f)", upOn.x, upOn.y, upOn.z, A->GetID(), B->GetID(), rise));
						}
						LsWhy("drace: to the ledge it jumps up");
						return;
					}
					if (now - r.climbJumpAt > 1.0f)
					{
						r.climbJumpAt = now;
						r.blockDir = dir;
						r.blockUntil = now + 0.7f;
						r.lowClimbAt = now;
						// (tucked for a high one, or where a standing body has no room up there - a low ceiling over it)
						TraceResult ct;
						UTIL_TraceHull(Vector(upOn.x, upOn.y, upOn.z + 19.0f), Vector(upOn.x, upOn.y, upOn.z + 19.0f + 40.0f), ignore_monsters, head_hull, nullptr, &ct);
						if (rise > 36.0f || ct.fStartSolid || ct.flFraction < 1.0f)
							r.duckUntil = now + 0.8f;
						if (cv_bot_ls_trace.value > 0.0f)
						{
							char note[96];
							Q_snprintf(note, sizeof(note), "drace: jumps up onto a ledge %.0f up at %.0f %.0f", rise, upOn.x, upOn.y);
							LsTraceNote(note);
						}
					}
					LsSteer(upOn);
					r.goalBy = "onto the ledge"; r.goalByAt = now;
					return;
				}
			}
		}
		// (Death Race: out of a pool - swum up and climbed out, LsSwimDrive - not a jump from the bottom)
		if (LsDraceOn() && LsDraceWater(*A->GetCenter() + Vector(0, 0, 4.0f)) && LsDraceWaterTop(*A->GetCenter() + Vector(0, 0, 4.0f)) > A->GetCenter()->z + 30.0f)
			continue;
		// (Death Race: a push link - walked into at its middle, straight; in the air on it, the push's own flight)
		{
			int pa = Index(A), pb = Index(B);
			bool pushed = false;
			for (const PushLink &pl : s_pushes)
				if (pl.from == pa && pl.to == pb)
				{
					pushed = true;
					if ((pev->flags & FL_ONGROUND) && (pev->origin - pl.at).Make2D().IsLengthLessThan(300.0f))
					{
						r.landing = pl.at;
						r.gapArmed = true;
						r.tele = true;
						r.hopSpeed = 0.0f;
						r.climb = false;
						r.armedAt = now;
						r.jumpedAt = -9.0f;
						LsSteer(pl.at);
						LsWhy("drace: into the push");
						return;
					}
					break;
				}
			if (pushed)
				return;
		}
		// a teleport link: walk into the trigger
		int ia = Index(A), ib = Index(B);
		for (const Tele &tl : s_teles)
			if (tl.from == ia && tl.to == ib)
			{
				r.tele = true;
				LsSteer(tl.at);
				// (one at a time: Deathrun Manager's semiclip makes runners within 128 units of each other
				// not solid, and what isn't solid doesn't touch triggers - two together in a teleport stay
				// put. The one nearer it goes; the others keep their distance till it's gone)
				float mine = (pev->origin - tl.at).Make2D().Length();
				if (mine < 320.0f)
				{
					bool wait = false, crowded = false;
					for (int c = 1; c <= gpGlobals->maxClients; c++)
					{
						CBasePlayer *p = UTIL_PlayerByIndex(c);
						if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT)
							continue;
						// (and nobody still on the spot it puts you: two put on one spot are stuck in each other for good -
						// deathrun_crash_egypt's teleport onto the lid over its shaft stacked whole rounds of runners there; drtest2 256 off)
						if (tl.hasDest && !Dr2Off(256) && (p->pev->origin - tl.dest).IsLengthLessThan(100.0f))
						{
							wait = true;
							continue;
						}
						float apart = (p->pev->origin - pev->origin).Make2D().Length();
						if (apart > 170.0f)
							continue;
						crowded = true;
						if ((p->pev->origin - tl.at).Make2D().Length() < mine)
							wait = true;
					}
					if (wait)
					{
						// (back the way it came along its path - on the floor, not off the side - or hold)
						Vector back = m_path[Q_max(0, m_pathIndex - 1)].pos;
						if ((back - pev->origin).Make2D().IsLengthLessThan(40.0f) && m_pathIndex >= 2)
							back = m_path[m_pathIndex - 2].pos;
						LsSteer(back);
						r.holdLook = tl.at;
						r.teleWaitSince = 0.0f;
						LsWhy("deathrun: lets one through the teleport");
						return;
					}
					if (crowded)
						r.teleWaitSince = 0.0f;
				}
				// (close: walked straight into it, LsDrDrive - not round the edge of a hole beside it)
				if ((pev->origin - tl.at).Make2D().IsLengthLessThan(200.0f))
				{
					r.gapArmed = true;
					r.hopSpeed = 0.0f;
					r.climb = false;
					r.armedAt = now;
					r.landing = tl.at;
					r.jumpedAt = -9.0f;
				}
				// (in it a while and still here: it's switched off - another way for a while)
				if ((pev->origin - tl.at).Make2D().IsLengthLessThan(40.0f))
				{
					if (r.teleWaitSince <= 0.0f)
						r.teleWaitSince = now;
					else if (now - r.teleWaitSince > 2.5f)
					{
						LsForceBadArea(A, 30.0f);
						DestroyPath();
						r.teleWaitSince = 0.0f;
						LsWhy("deathrun: teleport off");
					}
				}
				else
					r.teleWaitSince = 0.0f;
				break;
			}
		if (r.tele)
			return;
		// a gap: run at the edge, jump, land a little way in
		Vector2D d;
		DirectionToVector2D((NavDirType)to.how, &d);
		const Extent *e = A->GetExtent();
		float edgeAlong = (to.how == NORTH) ? -e->lo.y : (to.how == SOUTH) ? e->hi.y : (to.how == EAST) ? e->hi.x : -e->lo.x;
		Vector takeoff = to.pos;
		if (to.how == NORTH || to.how == SOUTH)
			takeoff.y = (to.how == NORTH) ? e->lo.y : e->hi.y;
		else
			takeoff.x = (to.how == EAST) ? e->hi.x : e->lo.x;
		Vector land;
		B->GetClosestPointOnArea(&takeoff, &land);
		land.x += d.x * 24.0f;
		land.y += d.y * 24.0f;
		land.z = B->GetZ(&land);
		// (a jump at a slant, corner to corner - the far floor off to the side of this one's edge, as from temple's top
		// corridor's last platform round the corner onto the walkway down the right: along the line it really flies)
		{
			const Extent *eb = B->GetExtent();
			// (only well off to the side - a real corner jump: a floor just past the end of this one's edge is jumped
			// straight, as before; slanting those cost deathrun_death's runners half their finishes)
			float off = (to.how == NORTH || to.how == SOUTH) ? Q_max(eb->lo.x - e->hi.x, e->lo.x - eb->hi.x) : Q_max(eb->lo.y - e->hi.y, e->lo.y - eb->hi.y);
			// (or wherever the landing isn't ahead along the link's compass direction at all - deathrun_death's link off its
			// start floor reads west with the pillar to the north: everything steered or measured along that way, the
			// line-up and the floor's end, sent runners off the floor's side)
			Vector2D toLand = (land - takeoff).Make2D();
			float tl = toLand.Length();
			bool skew = tl > 1.0f && DotProduct(toLand / tl, d) < 0.7f;
			bool aside = (off > 48.0f || skew) && !DrOff(32);
			if (aside)
			{
				Vector cb = *B->GetCenter(), ta, lb;
				A->GetClosestPointOnArea(&cb, &ta);
				B->GetClosestPointOnArea(&ta, &lb);
				Vector2D s = (lb - ta).Make2D();
				float sl = s.Length();
				if (sl > 1.0f)
				{
					d = s / sl;
					takeoff = ta;
					edgeAlong = DotProduct(ta.Make2D(), d);
					land = lb;
					land.x += d.x * 24.0f;
					land.y += d.y * 24.0f;
					land.z = B->GetZ(&land);
				}
			}
		}
		// (Death Race: no jump goes that far - a "gap" link the nav made along a floor, toronto's 308 -> 99 down its big room's column, 374
		// long: armed, the runner ran at it and jumped off the column into the pit, four a round (M4). Walked, as the path has it)
		if (LsDraceOn() && !climb && (land - takeoff).Make2D().IsLengthGreaterThan(280.0f) && land.z > A->GetZ(&takeoff) - 120.0f)
		{
			LsDrNoArm(this, r, "too long for a jump: walked", A, B);
			break;
		}
		// (Death Race: a gap a few big areas on, its takeoff far off - not armed yet: armed, the runner steers straight at its landing.
		// Toronto's runners in the big area by its pool had the first pad's hop, 750 away past two corners, armed and pushed at the
		// wall toward it, backing off for a run-up, 4-7 stuck there a round. The path walks them to it first)
		if (LsDraceOn() && i > m_pathIndex && !climb && (pev->origin - takeoff).Make2D().IsLengthGreaterThan(400.0f))
			break;
		// (Death Race: into water with death crates under it - toronto's pool: a slant off the lip down to the gap's floor between
		// them crossed a crate's corner on the way down. Straight in along the link's own way, from the bank's edge level with the
		// middle of the area below, into the middle of it)
		bool wetEntry = false;
		if (LsDraceOn() && !climb && LsDraceAreaWet(B) == CONTENTS_WATER && LsDraceNearDeath(*B->GetCenter(), 48.0f))
		{
			DirectionToVector2D((NavDirType)to.how, &d);
			Vector bc = *B->GetCenter();
			Vector ta(bc.x, bc.y, A->GetZ(&bc));
			const Extent *ea = A->GetExtent();
			if (to.how == NORTH || to.how == SOUTH)
			{
				ta.x = Q_max(ea->lo.x + 8.0f, Q_min(bc.x, ea->hi.x - 8.0f));
				ta.y = (to.how == NORTH) ? ea->lo.y : ea->hi.y;
			}
			else
			{
				ta.y = Q_max(ea->lo.y + 8.0f, Q_min(bc.y, ea->hi.y - 8.0f));
				ta.x = (to.how == EAST) ? ea->hi.x : ea->lo.x;
			}
			ta.z = A->GetZ(&ta);
			takeoff = ta;
			land = bc;
			edgeAlong = DotProduct(takeoff.Make2D(), d);
			wetEntry = true;
		}
		// (a jump the areas' edges don't give at any pace, found from a small floor's lip instead: that one, exactly)
		// (deathrun only: Zombie Escape shares this gap code and never had the edge search - run in its humans' thinks, it stalled
		// Jurassic's server seconds at a time. Not worked out yet - asked for now, LsDrLinkStep has it shortly: the runner holds short
		// of the gap meanwhile rather than taking a jump the areas' edges don't make)
		bool ljPending = false;
		float ljWaited = 0.0f;
		const LinkJump *lj = (!climb && !DrOff(4096) && LsDrOn() && !wetEntry) ? LsDrLinkJump(A, B, takeoff, d, s_hurts, &ljPending, &ljWaited) : nullptr;
		if (ljPending && ljWaited < 15.0f && (pev->origin - takeoff).Make2D().IsLengthLessThan(200.0f))
		{
			r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
			r.holdLook = land;
			LsWhy("deathrun: sizes up the jump");
			return;
		}
		if (lj)
		{
			takeoff = lj->takeoff;
			land = lj->land;
			d = lj->d;
			edgeAlong = DotProduct(takeoff.Make2D(), d);
		}
		// (the edge where the floor really ends, not the area's: temple's spawn floor runs 34 units past its area toward
		// the strip, runners stood "past the edge" there, backing up and creeping, and walked off it)
		{
			float az = A->GetZ(&takeoff);
			for (float k = -32.0f; k <= 64.0f; k += 4.0f)
			{
				float z;
				Vector n;
				Vector q(takeoff.x + d.x * k, takeoff.y + d.y * k, az + 24.0f);
				if (UTIL_PointContents(q) == CONTENTS_SOLID)
					break;
				if (!GroundBelow(q, 60.0f, &z, &n) || z < az - StepHeight || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
				{
					if (false && k > 0.0f)	// (off: taking off further on cost deathrun_death half its finishes)
					{
						takeoff.x += d.x * (k - 4.0f);
						takeoff.y += d.y * (k - 4.0f);
						edgeAlong = DotProduct(takeoff.Make2D(), d);
					}
					break;
				}
			}
		}
		// (not armed from round a corner: steered straight at the landing from a floor short of the takeoff's, the line can
		// cross a hole on the way - temple's top corridor starts off the strip's head, and runners armed for its first gap
		// from there ran the diagonal over the lava beside the corridor; every one of them that got that far, 24 of 24.
		// Until the way to the edge is straight floor, the path walks it; on the takeoff's floor it always is)
		// (Death Race: on the takeoff's floor too - a slant jump's landing isn't ahead of the edge, and the straight line to it leaves
		// the floor beside the takeoff: toronto's top walkway has a corner jump into its big room's middle column, and runners steered
		// at its landing from the walkway walked off its side into the 700-deep pit, five in a round, M1)
		if ((!onA || LsDraceOn()) && !LsDrFloorAlong(pev->origin, land, d, edgeAlong))
		{
			// (to a spot on the jump's own line a few steps short of the edge, where the way there is floor: from the side at
			// full speed, deathrun_death's runners came across its narrow takeoff strip too late to turn and ran on off the
			// platform beside it - a person heads for the spot in line with the jump first)
			Vector2D l2 = land.Make2D();
			float back = DotProduct(l2, d) - (edgeAlong - 64.0f);
			Vector2D spot = l2 - d * back;
			float gz;
			Vector gn;
			Vector spot3(spot.x, spot.y, pev->origin.z);
			// (Death Race: right onto the spot, not within 24 of it - from 8 beside it the line ahead left the floor: toronto's bank corner
			// takeoff for its first pad runs along the bank's very edge, and a runner 8 to the side of the spot stood there for good, P1)
			float spotNear = LsDraceOn() ? 4.0f : 24.0f;
			if ((spot3 - pev->origin).Make2D().IsLengthGreaterThan(spotNear) && GroundBelow(spot3, 80.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(spot.x, spot.y, gz))
				&& LsDrFloorAlong(pev->origin, spot3, d, edgeAlong))
			{
				LsSteer(spot3);
				r.goalBy = "in line for the jump"; r.goalByAt = now;
				LsDrNoArm(this, r, "not on its floor, the line not floor: in line", A, B);
			}
			else
				LsDrNoArm(this, r, "not on its floor, the line not floor", A, B);
			break;
		}
		// (Death Race: well off the jump's own line - first to a spot on it behind the takeoff, over floor all the way; the floor check
		// above stops at the edge's plane, and toronto's runner on its top walkway, 11 short of that plane but 247 to the side of the
		// takeoff of the link 308 -> 99, steered straight at the landing across the big room's pit - M2)
		// (on the takeoff's own floor too, when that's a small block, for a hop onto a small landing - a hole or a hurt just past it: toronto's
		// bank is no small block - sent in line there, unarmed, runners met the stock jump at its lip, N3. Toronto's pad 213 is 88 across
		// for the body, its area 25; a runner down on its far corner, 55 off the line to pad 211 and level with the edge, was "on" the
		// takeoff's floor, armed there with no run, refused as slow, backed up and came on again for 282 s, N1)
		bool smallLand = false;
		if (LsDraceOn() && !climb && onA && A->GetExtent()->hi.x - A->GetExtent()->lo.x <= 64.0f && A->GetExtent()->hi.y - A->GetExtent()->lo.y <= 64.0f)
		{
			float sz;
			Vector sn;
			Vector past(land.x + d.x * 40.0f, land.y + d.y * 40.0f, land.z + 24.0f);
			smallLand = !GroundBelow(past, 80.0f, &sz, &sn) || DeadlyAt(s_hurts, Vector(past.x, past.y, sz));
			// (already on its way along the line at a run: left to it, not sent back for a few units to the side)
			if (smallLand && DotProduct(pev->velocity.Make2D(), d) > 80.0f)
				smallLand = false;
		}
		// (Death Race: a drop or hop whose landing is beside death crates - in line first on any takeoff floor, not steered at the landing on a
		// slant from wherever it was armed: toronto's start walkway drop lands 15 off crates #40/#41, and runners armed from the walkway's middle
		// ran at the landing, met the lip 20-30 east of the takeoff, right over the crates, and went off it - both crate deaths of H10 on a217)
		// (the crate's side from the very crate that switched this on - LsDraceNearDeathSide, the same 24 pad feet to head and 40 off: the
		// side was taken from crates level with the landing only, and with the death crates a little below it, from a farther one, S-037)
		Vector2D crateAt = land.Make2D();
		bool crateLand = LsDraceOn() && !climb && onA && !smallLand && land.z < GetFeetZ() - 40.0f
			&& DotProduct(pev->velocity.Make2D(), d) < 80.0f && LsDraceNearDeathSide(land, 24.0f, &crateAt);
		if (crateLand)
			smallLand = true;
		if (LsDraceOn() && !climb && (!onA || smallLand))
		{
			Vector2D rel = pev->origin.Make2D() - takeoff.Make2D();
			float lat = Q_fabs(rel.x * d.y - rel.y * d.x);
			// (beside death crates: within 8 of the line on the crates' side, 24 on the other - toronto's walkway landing has 15 to spare toward
			// #40/#41 and the whole floor of area 41 the other way. Within 8 both ways, two runners stood 16 either side of the spot in line,
			// each in the other's way, and five behind them, the round out: H10 on a218)
			// (a crate straight ahead or behind on the line itself, no side to it: 24 both ways - neither side is nearer it, and 8 both ways
			// is a218's jam)
			float latMax = 24.0f;
			if (crateLand)
			{
				Vector2D sd(-d.y, d.x);
				float side = DotProduct(crateAt - land.Make2D(), sd);
				if (Q_fabs(side) >= 1.0f)
				{
					float toward = side > 0.0f ? DotProduct(rel, sd) : -DotProduct(rel, sd);
					latMax = toward > 0.0f ? 8.0f : 24.0f;
				}
			}
			if (lat > latMax)
			{
				// (64 behind the takeoff, or nearer it where that's off the floor: toronto's start walkway is narrower than 64 behind its
				// drop's takeoffs, and runners off the line stood at its lip with no way in line, M12)
				Vector2D sp;
				Vector spot3;
				bool ok = false;
				// (only 64: nearer spots on toronto's acid pads were the next pad, and the floor-along check doesn't see the acid -
				// runners aimed across it from the bank and jumped from the bank's lip, short, M14)
				// (on a small takeoff block itself, nearer too: 64 behind pad 213's takeoff is just off the pad, and the runner was armed
				// from its far corner again, N4 - a 40 run makes a 180 hop)
				static const float backsFar[] = { 64.0f }, backsSmall[] = { 64.0f, 48.0f, 40.0f, 32.0f };
				const float *backs = onA ? backsSmall : backsFar;
				int nBacks = onA ? 4 : 1;
				for (int bi = 0; bi < nBacks; bi++)
				{
					float back = backs[bi];
					sp = takeoff.Make2D() - d * back;
					spot3 = Vector(sp.x, sp.y, pev->origin.z);
					float gz;
					Vector gn;
					ok = GroundBelow(spot3, 80.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(sp.x, sp.y, gz)) && LsDrFloorAlong(pev->origin, spot3, d, 1e9f);
					if (ok || !LsDraceOn())
						break;
				}
				if (ok && (spot3 - pev->origin).Make2D().IsLengthGreaterThan(12.0f))
				{
					LsSteer(spot3);
					r.goalBy = "in line for the jump"; r.goalByAt = now;
					if (onA)
					{
						r.lineSpot = spot3;
						r.lineSpotAt = now;
					}
					LsDrNoArm(this, r, onA ? "off its line on its floor: in line first" : "off its line: in line first", A, B);
					break;
				}
				if (!onA)
				{
					// (Death Race: stood there a while - off the link's own floor, no floor straight to its line: the path is from a floor it
					// isn't on. seaside's runners came down from the hop onto 859 beside it, on the block west of 860, and stood "off its
					// line, no straight floor to it" for the link 860 -> 2047 till the round's end, a real stuck or two a run, F9: the area
					// ahead out of its paths a while and a new path from where it stands; drtest3 1024 off)
					if (LsDraceOn() && !Dr3Off(1024) && (pev->flags & FL_ONGROUND) && pev->velocity.Make2D().IsLengthLessThan(40.0f))
					{
						if (r.offLineSince <= 0.0f || now - r.offLineAt > 0.6f)
							r.offLineSince = now;
						r.offLineAt = now;
						if (now - r.offLineSince > 2.5f && m_lastKnownArea)
						{
							r.offLineSince = -1.0f;
							if (cv_bot_ls_trace.value > 0.0f)
								LsTraceNote(UTIL_VarArgs("drace: off the line of %d -> %d with no floor to it 2.5 s: another way", A->GetID(), B->GetID()));
							LsDrAvoidAhead();
							return;
						}
					}
					LsDrNoArm(this, r, "off its line, no straight floor to it", A, B);
					break;
				}
				// (on its floor with no spot in line: armed from where it is, as before)
			}
		}
		// (a shut door across the jump's way - a gap link learned with the door open, jigsaw2's from its walkway start over
		// door1: runners jumped into the shut door again and again. Its button or a wait, as for any door on the way)
		if (!LsDraceOn() || (pev->origin - takeoff).Make2D().IsLengthLessThan(250.0f))
		{
			TraceResult dt;
			Vector a(takeoff.x, takeoff.y, A->GetZ(&takeoff) + HalfHumanHeight + 4.0f), b(land.x, land.y, land.z + HalfHumanHeight + 4.0f);
			UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &dt);
			CBaseEntity *pIn = dt.flFraction < 1.0f && dt.pHit ? CBaseEntity::Instance(dt.pHit) : nullptr;
			if (pIn && (FClassnameIs(pIn->pev, "func_door") || FClassnameIs(pIn->pev, "func_door_rotating")))
			{
				for (size_t k = 0; k < s_doorLinks.size(); k++)
				{
					CBaseEntity *pDoor = s_doorLinks[k].door;
					if (pDoor && (pDoor == pIn || (!FStringNull(pDoor->pev->targetname) && !FStringNull(pIn->pev->targetname)
						&& FStrEq(STRING(pDoor->pev->targetname), STRING(pIn->pev->targetname)) && DoorPieceOf(pDoor, pIn))))
					{
						r.openDoor = LsDrDoorLinkFor(pIn->edict());
						r.openPiece = pIn->entindex();
						return;
					}
				}
				// (up to the takeoff first, to wait there in front of the door - not wherever it was when it saw it shut: jigsaw2's
				// runners waited at the far end of the floor that drops before puerta2 opens, jostling off its edge into the lava)
				r.gapHoldAt = now;
				Vector2D toT = (takeoff - pev->origin).Make2D();
				if (toT.IsLengthGreaterThan(72.0f) && DotProduct(toT, d) > 0.0f)
				{
					LsSteer(takeoff - Vector(d.x * 56.0f, d.y * 56.0f, 0.0f));
					r.goalBy = "up to the door's jump"; r.goalByAt = now;
					LsWhy("deathrun: to the door");
					return;
				}
				r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
				r.holdLook = land;
				if (LsDraceOn())
					LsDraceHeld(entindex(), "door");
				LsWhy("deathrun: waits for the door");
				if (cv_bot_ls_trace.value > 0.0f && now - r.noArmNoteAt > 0.25f)
				{
					r.noArmNoteAt = now;
					char note[160];
					Q_snprintf(note, sizeof(note), "deathrun: gap's door: '%s' #%d across link %d -> %d", STRING(pIn->pev->targetname), pIn->entindex(), A->GetID(), B->GetID());
					LsTraceNote(note);
				}
				return;
			}
		}
		// (floor all the way across after all - a doorway the nav was learned without, its door shut: walked, not jumped into the
		// lintel - jigsaw2's door1, runners jumped at it a thousand times a run)
		if (!climb && Q_fabs(land.z - A->GetZ(&takeoff)) < StepHeight)
		{
			bool floorAll = true;
			Vector2D tl = (land - takeoff).Make2D();
			float tlen = tl.Length();
			// (Death Race: a walk's floor rises a step at a time from where the runner stands - not a ledge more than a step up on
			// the way: jailbreak_b2's area at its staircase's foot runs from the floor onto the stringer, its plane a step under
			// the treads, and the runners on the floor half "walked" into the stringer's side for whole rounds)
			float prevZ = GetFeetZ();
			if (LsDraceOn())
			{
				float gz0;
				Vector gn0;
				if ((pev->origin - takeoff).Make2D().IsLengthGreaterThan(48.0f) && GroundBelow(Vector(takeoff.x, takeoff.y, A->GetZ(&takeoff) + HalfHumanHeight), HalfHumanHeight + 40.0f, &gz0, &gn0))
					prevZ = gz0;
			}
			for (float a2 = 8.0f; a2 < tlen && floorAll; a2 += 8.0f)
			{
				Vector q(takeoff.x + tl.x / tlen * a2, takeoff.y + tl.y / tlen * a2, A->GetZ(&takeoff) + HalfHumanHeight);
				float gz;
				Vector gn;
				edict_t *gh = nullptr;
				if (!GroundBelow(q, HalfHumanHeight + StepHeight + 8.0f, &gz, &gn, &gh) || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
					floorAll = false;
				else if (LsDraceOn() && (!gh || FNullEnt(gh) || gh == INDEXENT(0) || FClassnameIs(VARS(gh), "func_wall")))
				{
					// (a ledge of the map's own on the way - not a door, a button, a crate: a climb)
					if (gz - prevZ > StepHeight + 2.0f && (pev->origin - takeoff).Make2D().IsLengthLessThan(200.0f))
						floorAll = false;
					prevZ = gz;
				}
			}
			if (floorAll && tlen > 1.0f)
			{
				LsDrNoArm(this, r, "floor all across", A, B);
				continue;
			}
		}
		// (Death Race: stairs up more than a step between two areas - a step at a time all the way, a body standing on each one, on the
		// straight line or one beside it: walked, along that line. jailbreak_b2's flights have a rail up each side and the areas'
		// middles in line with the rail's edge - runners jumped the "gap", hit the rail, came down on the first tread and backed off
		// to jump again, the round long)
		if (LsDraceOn() && land.z - A->GetZ(&takeoff) >= StepHeight && land.z - A->GetZ(&takeoff) < 120.0f && (pev->flags & FL_ONGROUND))
		{
			Vector2D tl = (land - takeoff).Make2D();
			float tlen = tl.Length();
			Vector2D dir2 = tlen > 1.0f ? tl / tlen : Vector2D(1, 0), perp(-dir2.y, dir2.x);
			auto stairs = [&](float o) {
				float prevZ = A->GetZ(&takeoff);
				for (float a2 = 0.0f; a2 <= tlen + 0.1f; a2 += 6.0f)
				{
					Vector q(takeoff.x + dir2.x * a2 + perp.x * o, takeoff.y + dir2.y * a2 + perp.y * o, prevZ + StepHeight + HalfHumanHeight + 2.0f);
					float gz;
					Vector gn;
					if (!GroundBelow(q, HalfHumanHeight + 2.0f * StepHeight + 6.0f, &gz, &gn) || gn.z < 0.7f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
						return false;
					if (gz - prevZ > StepHeight + 1.0f || prevZ - gz > StepHeight + 1.0f)
						return false;
					// (a body there - stepped up onto the next tread when it's that close to its riser)
					bool fits = false;
					for (float up = 1.0f; up <= StepHeight + 2.0f && !fits; up += 4.0f)
					{
						TraceResult ht;
						Vector body(q.x, q.y, gz + HalfHumanHeight + up);
						UTIL_TraceHull(body, body, ignore_monsters, human_hull, ENT(pev), &ht);
						fits = !ht.fStartSolid && !ht.fAllSolid;
					}
					if (!fits)
						return false;
					prevZ = gz;
				}
				return Q_fabs(prevZ - land.z) <= StepHeight + 2.0f;
			};
			if (r.stairA != A || r.stairB != B || now - r.stairAt > 1.0f || now < r.stairAt)
			{
				r.stairA = A;
				r.stairB = B;
				r.stairAt = now;
				r.stairOk = false;
				r.stairO = 0.0f;
				for (float o = 0.0f; o <= 40.0f && !r.stairOk; o += 8.0f)
				{
					if (stairs(o))
					{
						r.stairOk = true;
						r.stairO = o;
					}
					else if (o > 0.0f && stairs(-o))
					{
						r.stairOk = true;
						r.stairO = -o;
					}
				}
			}
			if (r.stairOk)
			{
				// (onto the line, then up it to the far end)
				Vector2D rel = pev->origin.Make2D() - takeoff.Make2D();
				float along = DotProduct(rel, dir2), across = DotProduct(rel, perp);
				Vector aim;
				if (Q_fabs(across - r.stairO) > 6.0f && along < 12.0f)
					aim = Vector(takeoff.x + perp.x * r.stairO - dir2.x * 4.0f, takeoff.y + perp.y * r.stairO - dir2.y * 4.0f, pev->origin.z);
				else
					aim = Vector(land.x + perp.x * r.stairO + dir2.x * 16.0f, land.y + perp.y * r.stairO + dir2.y * 16.0f, land.z);
				LsSteer(aim);
				r.goalBy = "up the stairs"; r.goalByAt = now;
				LsDrNoArm(this, r, "stairs", A, B);
				return;
			}
		}
		// (a crack narrower than a body, at about the same height - a doorway's threshold between two floors: walked over, not
		// jumped - jigsaw2's door1 sits on one, and runners jumped into its lintel over and over)
		{
			Vector bp;
			B->GetClosestPointOnArea(&takeoff, &bp);
			float gl = DotProduct((bp - takeoff).Make2D(), d);
			if (!climb && gl < 20.0f && Q_fabs(bp.z - A->GetZ(&takeoff)) < StepHeight)
			{
				LsDrNoArm(this, r, "a crack", A, B);
				continue;
			}
		}
		// (the floor over there isn't there right now - a platform away, a trap floor open: wait)
		bool there = LsDrFloorThere(B, land);
		LsDrFloorSeen(B, there, there && LsDrFloorMoving(B), there && LsDrFloorBreakable(B));
		// (and still there by the time it lands: a moving platform's timed, not jumped at blindly)
		if (there && !LsDrFloorThere(B, land, 0.6f))
			there = false;
		if (!there)
		{
			if ((pev->origin - takeoff).Make2D().IsLengthLessThan(150.0f))
			{
				if (r.floorWaitSince <= 0.0f)
					r.floorWaitSince = now;
				if (now - r.floorWaitSince > LsDrFloorPatience(B))
				{
					// (gone: a jump over it if there's one, else another way - or, none, a jump / keep waiting)
					if (LsDrJumpGap(i) || LsDrFloorGone(i, B))
						return;
				}
				r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
				r.holdLook = land;
				if (r.floorWaitSince == now && cv_bot_ls_trace.value > 0.0f)
				{
					// (what it's waiting for: the gap's far area and the point looked at)
					char note[160];
					Q_snprintf(note, sizeof(note), "deathrun: floor gap wait: area %d -> %d, land %.0f %.0f %.0f", A->GetID(), B->GetID(), land.x, land.y, land.z);
					LsTraceNote(note);
				}
				LsWhy("deathrun: waits for the floor");
			}
			return;
		}
		r.floorWaitSince = 0.0f;
		// (the pace the learned jump needs: full, or a hop where a full run carries past the landing;
		// worked out once per gap)
		if ((land - r.paceFor).IsLengthGreaterThan(1.0f))
		{
			r.paceFor = land;
			r.paceCached = 0.0f;
			Vector l2, n2;
			s_learnHurts = s_hurts;
			// (Death Race, off a small block - floor behind the takeoff for less than a run-up: of the paces that land, the hop nearest 180,
			// not a full run first. Toronto's last pad, 207, had the jump to the far bank as a full run; nobody makes 250 on a pad between the
			// landing and the lip, runners came to it at 80, were refused, and slid off into the acid, 2-3 a round, N4)
			bool smallTake = false;
			if (LsDraceOn() && !climb)
			{
				float tz0 = A->GetZ(&takeoff);
				for (float a2 = 24.0f; a2 <= 96.0f && !smallTake; a2 += 8.0f)
				{
					float gz;
					Vector gn;
					Vector q(takeoff.x - d.x * a2, takeoff.y - d.y * a2, tz0 + 24.0f);
					if (!GroundBelow(q, 60.0f, &gz, &gn) || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
						smallTake = true;
				}
			}
			float smallBest = -1.0f, smallScore = 1e9f;
			for (float sp : s_jumpPaces)
			{
				s_jumpSpeed = sp;
				bool ok = GapJumpVec(Vector(takeoff.x - d.x * 12.0f, takeoff.y - d.y * 12.0f, A->GetZ(&takeoff)), d, true, &l2, &n2, false);
				s_jumpSpeed = 0.0f;
				if (ok && !DrOff(16777216) && l2.z < land.z - StepHeight)
					ok = false;	// (came down below where it's going: not this pace)
				// (Death Race: nor a pace that comes down by a death crate, or flies the body past one - toronto's drop from its
				// walkway into the crate corridor at a full run carried runners into the crate wall beyond the landing)
				if (ok && LsDraceOn())
					for (float t = 0.0f; t <= 1.0f && ok; t += 0.125f)
					{
						Vector q(takeoff.x + (l2.x - takeoff.x) * t, takeoff.y + (l2.y - takeoff.y) * t, l2.z);
						if (LsDraceNearDeath(q, 20.0f))
							ok = false;
					}
				if (ok && smallTake)
				{
					float score = sp <= 0.0f ? 1000.0f : Q_fabs(sp - 180.0f);
					if (score < smallScore)
					{
						smallScore = score;
						smallBest = sp;
					}
					continue;
				}
				if (ok)
				{
					r.paceCached = sp;
					break;
				}
			}
			if (smallTake && smallBest >= 0.0f)
				r.paceCached = smallBest;
			// (a lintel over the jump - jigsaw2's last jump goes through puerta2's doorway, 96 high: standing, the head meets it on
			// the way up; with the feet tucked the body clears it, as people jump through a low doorway)
			if (lj)
				r.paceCached = lj->pace;
			// (into water among death crates: a step off the lip, straight - no running jump over them)
			if (wetEntry)
				r.paceCached = 110.0f;
			r.tuckCached = false;
			{
				float vh = r.paceCached > 0.0f ? r.paceCached : 240.0f, az = A->GetZ(&takeoff);
				Vector2D tl = (land - takeoff).Make2D();
				float tlen = tl.Length();
				if (tlen > 1.0f)
				{
					Vector2D u = tl / tlen;
					float tf = tlen / vh;
					auto arcHits = [&](bool tuck) -> bool {
						Vector prev(takeoff.x, takeoff.y, az + HalfHumanHeight + 1.0f);
						for (int k = 1; k <= 8; k++)
						{
							float tk = tf * float(k) / 8.0f, zk = 268.0f * tk - 400.0f * tk * tk;
							Vector cur(takeoff.x + u.x * vh * tk, takeoff.y + u.y * vh * tk, az + Q_max(zk, land.z - az) + HalfHumanHeight + 1.0f);
							TraceResult at;
							UTIL_TraceHull(prev, cur, ignore_monsters, tuck ? head_hull : human_hull, ENT(pev), &at);	// (tucked: the short hull, its centre where the standing one's is - feet up 18)
							if (at.fStartSolid || at.flFraction < 1.0f)
								return true;
							prev = cur;
						}
						return false;
					};
					r.tuckCached = arcHits(false) && !arcHits(true);
				}
				if (lj && lj->tuck)
				{
					r.tuckCached = true;	// (an edge jump that lands only tucked)
				}
			}
		}
		// (wider than a running jump surely makes: a strafe jump, if it's this one's to make; else today's jump)
		// (every gap but a ledge it climbs: judged by its own reach - the length, the height, the run-up there is, what its
		// hands get out of it - including the small blocks a full run carries past, which it can brake for in the air)
		// (not onto a floor that moves, turns or breaks - deathrun_death's spinning stepping stones: today's jump is timed for
		// those, the strafe jump missed a third of them)
		if (!climb && !LsDrFloorMoving(B) && !LsDrFloorBreakable(B) && (pev->origin - takeoff).Make2D().IsLengthLessThan(340.0f))
		{
			Vector p(takeoff.x - d.x * 12.0f, takeoff.y - d.y * 12.0f, 0.0f);
			p.z = A->GetZ(&p);
			int air = LsAirLink(this, A, B, p, d);
			if (air < 0)
			{
				LsForceBadArea(B, 45.0f);
				DestroyPath();
				LsWhy("deathrun: can't make that jump, another way");
				return;
			}
			if (air > 0)
			{
				r.armedAt = r.airAt = now;
				LsSteer(land);
				r.goalBy = "strafe link"; r.goalByAt = now;
				LsDrNoArm(this, r, "a strafe link", A, B);
				if (LsAirJumping(idx))
				{
					LsWhy("deathrun: a strafe jump");
					ResetStuckMonitor();
				}
				else
					LsSteer(takeoff - Vector(d.x * 40.0f, d.y * 40.0f, 0.0f));	// (lines up first)
				return;
			}
		}
		// (one at a time at a gap's edge: another runner on the takeoff's ground ahead of it, nearer the edge (on this side of
		// it - not one just down on the far side of a narrow gap) - it waits a body's
		// length or two back till that one's gone. A crowd at the edge leaves the one in front no room to back up for its run,
		// solid runners behind it: temple's first gap, on a floor pushing toward the pit, squeezed its front runners over the
		// lip a dozen times a run. OPT-IN, drtest2 8192: temple's progress 13% -> 28% with it, but deathrun_death's opening
		// 81% -> 63% (its runners go pillar after pillar close behind each other), and temple's finishes no better)
		if (!climb && Dr2Off(8192) && (pev->flags & FL_ONGROUND))
		{
			float mineAlong = edgeAlong - DotProduct(pev->origin.Make2D(), d);
			bool ahead = false;
			if (mineAlong > 24.0f && mineAlong < 220.0f)
				for (int c = 1; c <= gpGlobals->maxClients && !ahead; c++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(c);
					if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT || !(p->pev->flags & FL_ONGROUND))
						continue;
					float theirs = edgeAlong - DotProduct(p->pev->origin.Make2D(), d);
					Vector2D rel = (p->pev->origin - pev->origin).Make2D();
					float side = Q_fabs(rel.x * d.y - rel.y * d.x);
					if (theirs > 4.0f && theirs < mineAlong - 8.0f && side < 72.0f && Q_fabs(p->pev->origin.z - pev->origin.z) < 40.0f)
						ahead = true;
				}
			if (ahead && mineAlong < 96.0f)
			{
				r.holdUntil = Q_max(r.holdUntil, now + 0.25f);
				r.holdLook = land;
				LsWhy("deathrun: lets one take the gap");
				// (a step back if it's come too close: room for the one ahead to back up and for its own run after)
				if (mineAlong < 72.0f)
					LsSteer(pev->origin - Vector(d.x * 48.0f, d.y * 48.0f, 0.0f));
				return;
			}
		}
		// (Death Race: the line from takeoff to landing blocked for a body where a line beside it isn't - jailbreak_b2's flights have
		// a rail up their middle, on the line between its step areas' middles: runners pushed into it the round long. Over the
		// nearest clear line beside it, both ends moved)
		if (LsDraceOn())
		{
			float zT = A->GetZ(&takeoff), zL = land.z;
			Vector2D perp(-d.y, d.x);
			auto lineClear = [&](float o) {
				Vector t(takeoff.x + perp.x * o, takeoff.y + perp.y * o, zT), l(land.x + perp.x * o, land.y + perp.y * o, zL);
				float gz;
				Vector gn;
				if (o != 0.0f && (!GroundBelow(Vector(t.x, t.y, zT + 30.0f), 50.0f, &gz, &gn) || Q_fabs(gz - zT) > StepHeight
					|| !GroundBelow(Vector(l.x, l.y, zL + 30.0f), 50.0f, &gz, &gn) || Q_fabs(gz - zL) > StepHeight))
					return false;
				Vector back(t.x - d.x * 24.0f, t.y - d.y * 24.0f, zT);
				const int parts = 4;
				for (int k = 0; k < parts; k++)
				{
					float f0 = float(k) / parts, f1 = float(k + 1) / parts;
					Vector a = back + (l - back) * f0, b = back + (l - back) * f1;
					float z = Q_max(a.z, b.z) + HalfHumanHeight + 3.0f;
					TraceResult tr;
					UTIL_TraceHull(Vector(a.x, a.y, z), Vector(b.x, b.y, z), ignore_monsters, human_hull, ENT(pev), &tr);
					if (tr.fStartSolid || (tr.flFraction < 1.0f && !(tr.pHit && !FNullEnt(tr.pHit) && LsDraceCrateOf(tr.pHit) >= 0)))
						return false;
				}
				// (Death Race: and the way clear of the death crates by a runner's berth, from the run-up to the landing - abo's slope drop by
				// the crate row: its takeoff 5 past a crate's touch, inside every runner's berth, and the queue there stood the round long, X12/X13)
				if (LsDraceOn())
				{
					float zlo = Q_min(zT, zL) - 4.0f, zhi = Q_max(zT, zL) + HumanHeight;
					for (int ci = 0, crates = LsDraceCrateCount(); ci < crates; ci++)
					{
						if (LsDraceCrateKind(ci) != LSC_DEATH || !LsDraceCrateLive(ci))
							continue;
						Vector clo, chi;
						LsDraceCrateBox(ci, &clo, &chi);
						if (clo.z > zhi || chi.z < zlo)
							continue;
						float len = (l - back).Make2D().Length();
						for (float u = 0.0f; u <= len; u += 8.0f)
						{
							Vector p = back + (l - back) * (len > 0.0f ? u / len : 0.0f);
							float dx = Q_max(0.0f, Q_max(clo.x - p.x, p.x - chi.x)), dy = Q_max(0.0f, Q_max(clo.y - p.y, p.y - chi.y));
							if (Q_max(dx, dy) < 16.0f + 12.0f)
								return false;
						}
					}
				}
				return true;
			};
			// (worked out once a second for the link it's on)
			if (r.shiftA != A || r.shiftB != B || now - r.shiftAt > 1.0f || now < r.shiftAt)
			{
				r.shiftA = A;
				r.shiftB = B;
				r.shiftAt = now;
				r.shiftO = 0.0f;
				if (!lineClear(0.0f))
					for (float o = 8.0f; o <= 48.0f && r.shiftO == 0.0f; o += 8.0f)
						r.shiftO = lineClear(o) ? o : (lineClear(-o) ? -o : 0.0f);
			}
			if (r.shiftO != 0.0f)
			{
				takeoff.x += perp.x * r.shiftO; takeoff.y += perp.y * r.shiftO;
				land.x += perp.x * r.shiftO; land.y += perp.y * r.shiftO;
			}
		}
		if (LsDraceOn() && cv_bot_ls_trace.value > 0.0f && ((r.landing - land).IsLengthGreaterThan(8.0f) || now - r.armedAt > 1.0f))
		{
			char note[200];
			Q_snprintf(note, sizeof(note), "drace: gap armed link %d -> %d, takeoff %.0f %.0f, land %.0f %.0f %.0f, %.0f away, on its floor %d, pace %.0f", A->GetID(), B->GetID(),
				takeoff.x, takeoff.y, land.x, land.y, land.z, (takeoff - pev->origin).Make2D().Length(), onA ? 1 : 0, climb ? 150.0f : r.paceCached);
			LsTraceNote(note);
		}
		r.gapArmed = true;
		r.hopSpeed = climb ? 150.0f : r.paceCached;
		r.climb = climb;
		r.armedAt = now;
		r.takeoff = takeoff;
		r.landing = land;
		r.gapDir = d;
		r.edge = edgeAlong;
		// (Death Race: every jump over a hole tucked, as people jump them - the feet up 18 carry a hop a tenth further: toronto's
		// runners came off a small pad at 145-160 after its short run and landed short of the next one untucked)
		r.duckJump = land.z > A->GetZ(&takeoff) + 12.0f || r.tuckCached || LsDraceOn();
		r.tightLine = lj != nullptr && !Dr2Off(16);
		LsSteer(land);
		r.goalBy = "gap armed"; r.goalByAt = now;
		SetLookAt("Loner-Strike: the jump", &land, PRIORITY_HIGH, 0.3f);
		return;
	}
	// (a hole in the floor it's walking over, inside the stretch it's on - a trap floor broken under part of one long
	// area, as temple's strip: off the block between two holes, runners ran on into the second one, unseen)
	if (!DrOff(64) && (pev->flags & FL_ONGROUND) && m_pathIndex < m_pathLength && gpGlobals->time >= s_run[entindex()].holeGoUntil)
	{
		Vector2D d = (m_path[m_pathIndex].pos - pev->origin).Make2D();
		float len = d.Length();
		// (only a hole short of a next point that has floor: one where the point itself is missing is the stretch wait's below)
		float pz;
		Vector pn;
		const Vector &np = m_path[m_pathIndex].pos;
		bool pointFloor = GroundBelow(np + Vector(0, 0, HalfHumanHeight), 150.0f, &pz, &pn) && !DeadlyAt(s_hurts, Vector(np.x, np.y, pz));
		// (and only on a plain walk - within one area, or into the next it touches: not a teleport, a ladder, a jump-down)
		const ConnectInfo &nx = m_path[m_pathIndex];
		// (inside the area it's on only: across into the next one it cost deathrun_death half its finishes)
		bool walk = m_lastKnownArea && !nx.ladder && nx.how <= GO_WEST && (nx.area == m_lastKnownArea || !LsDrSeparated(m_lastKnownArea, nx.area));
		const Extent *here = m_lastKnownArea ? m_lastKnownArea->GetExtent() : nullptr;
		// (or one too far off for the stretch wait below to look at - temple's strip is one area, its next point 200 on in the third
		// hole: a runner down on the block between the first two holes had nothing armed for the second and ran off into it, or
		// stood at its lip till the stock bot's stuck jump dropped it in; drtest3 1 off)
		// (likewise one the stretch wait reads as floor that's there - its look lands a step inside the next area, past the hole: from
		// temple's second block, the third hole's next point is 60 on, area 489's floor "there", and runners ran off into the hole)
		if (len > 8.0f && (pointFloor || (LsDrOn() && !Dr3Off(1) && (len > 120.0f || (nx.area && LsDrFloorThere(nx.area, np))))) && walk)
		{
			d = d / len;
			for (float a = 16.0f; a <= Q_min(96.0f, len); a += 8.0f)
			{
				float z;
				Vector n;
				Vector q(pev->origin.x + d.x * a, pev->origin.y + d.y * a, pev->origin.z);
				if (UTIL_PointContents(q) == CONTENTS_SOLID)
					break;	// (a wall or a corner on the line: no hole this way - the spawn room's corner read as one)
				// (nor inside a brush entity standing there - badday's shut start door across an area that runs on through it:
				// the floor probe from inside the door found no floor, "a hole ahead", and the gate code never had its say)
				if (LsDraceOn())
				{
					TraceResult tq;
					UTIL_TraceLine(q, q - Vector(0, 0, 1.0f), ignore_monsters, nullptr, &tq);
					if (tq.fStartSolid || tq.fAllSolid)
						break;
				}
				// (and only a hole inside the floor it's on - temple's strip is one area with holes in it; past its edge, into
				// the next, is the path's own business, and looking there cost deathrun_death its finishes)
				// (but into a next area whose floor is a trap's breakable, or broken away at its middle: temple's strip - runners on the
				// block between its two holes walked into the second, unseen, the block being an area of its own; drtest2 2097152 off)
				if (here && (q.x < here->lo.x || q.x > here->hi.x || q.y < here->lo.y || q.y > here->hi.y))
				{
					bool nextTrapFloor = false;
					if (!Dr2Off(2097152) && nx.area && nx.area != m_lastKnownArea)
					{
						const Vector *nc = nx.area->GetCenter();
						float nz;
						Vector nn;
						nextTrapFloor = LsDrFloorBreakable(nx.area) || !GroundBelow(Vector(nc->x, nc->y, nc->z + 40.0f), 100.0f, &nz, &nn)
							|| DeadlyAt(s_hurts, Vector(nc->x, nc->y, nz));
					}
					const Extent *ne = nextTrapFloor ? nx.area->GetExtent() : nullptr;
					if (!ne || q.x < ne->lo.x - 4.0f || q.x > ne->hi.x + 4.0f || q.y < ne->lo.y - 4.0f || q.y > ne->hi.y + 4.0f)
						break;
				}
				if (GroundBelow(q, 150.0f, &z, &n) && !DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
					continue;
				// (a hole: deadly at its bottom, or no bottom - a drop to a floor below is a way down, not a hole)
				if (GroundBelow(q, 1200.0f, &z, &n) && !DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
					continue;
				if (r.floorWaitSince <= 0.0f)
					r.floorWaitSince = now;
				// (the best jump there is, tried after a long wait: kept armed while it runs up and goes - an arm not renewed is let go)
				if (!Dr3Off(32) && LsDrOn() && now < r.holeTryUntil)
				{
					s_jumpRelaxed = true;
					bool jumped = LsDrJumpGap(m_pathIndex - 1);
					s_jumpRelaxed = false;
					if (jumped)
						return;
				}
				// (just down from a hop, or still at a run: the next hole's jump at once - the look-it-over pause is for a runner come
				// up to it walking. temple's strip: down on the 44 block at 90 from the first hop, the pause ran the runner on into the
				// second hole; drtest2 4194304 off)
				bool onTheMove = !Dr2Off(4194304) && (now - r.jumpedAt < 1.2f || pev->velocity.Make2D().IsLengthGreaterThan(110.0f));
				if ((onTheMove || now - r.floorWaitSince > 0.3f + 1.2f * (1.0f - LsAggro())) && LsDrJumpGap(m_pathIndex - 1))
					return;
				// (on the move with no jump found: braked short of the hole, not carried in by a hold that doesn't stop it)
				if (onTheMove)
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.3f);
				// (no jump found and waited long enough: on along the path, taking the edge's own jump - a person tries; crash_egypt
				// had runners stand at one for the rest of the round; drtest2 16384 off with the go-for-it)
				if (!Dr2Off(16384) && now - r.floorWaitSince > 8.0f + 4.0f * (1.0f - LsAggro()))
				{
					// (a jump at it first, the best there is - landing at the far side's near edge, as a person would try - not a run off
					// the lip with no jump at all: temple's strip block, runners went for its second hole at 160 and ran straight in;
					// drtest3 32 off)
					if (!Dr3Off(32) && LsDrOn())
					{
						s_jumpRelaxed = true;
						bool jumped = LsDrJumpGap(m_pathIndex - 1);
						s_jumpRelaxed = false;
						if (jumped)
						{
							r.holeTryUntil = now + 3.0f;
							LsWhy("deathrun: tries the jump");
							return;
						}
					}
					r.holeGoUntil = now + 2.5f;
					r.floorWaitSince = 0.0f;
					LsWhy("deathrun: goes for the hole");
					return;
				}
				r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
				r.holdLook = q;
				LsWhy("deathrun: a hole ahead");
				return;
			}
		}
	}
	// (the floor along the next stretch isn't there now: wait at the edge)
	for (int i = m_pathIndex; i < m_pathLength && i <= m_pathIndex + 1; i++)
	{
		const CNavArea *B = m_path[i].area;
		if (B == m_lastKnownArea || m_path[i].ladder)
			continue;
		if ((pev->origin - m_path[i].pos).Make2D().IsLengthGreaterThan(120.0f))
			break;
		bool there = LsDrFloorThere(B, m_path[i].pos);
		LsDrFloorSeen(B, there, there && LsDrFloorMoving(B), there && LsDrFloorBreakable(B));
		if (there && !LsDrFloorThere(B, m_path[i].pos, 0.4f))
			there = false;
		if (!there && LsDrFloorWalked(B) && !LsDrFloorBroke(B))
			there = true;	// (stood on lately: it's there)
		if (!there)
		{
			// a gap it can jump (a trap floor gone, a broken stretch): the next floor further along
			// within a running jump - jumped, after a moment's look (the careful look longer)
			if (r.floorWaitSince > 0.0f && now - r.floorWaitSince > 0.6f + 1.5f * (1.0f - LsAggro()) && LsDrJumpGap(i))
				return;
			if (r.floorWaitSince <= 0.0f)
				r.floorWaitSince = now;
			if (now - r.floorWaitSince > LsDrFloorPatience(B) && LsDrFloorGone(i, B))
				return;
			r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
			r.holdLook = m_path[i].pos;
			if (r.floorWaitSince == now && cv_bot_ls_trace.value > 0.0f)
			{
				char note[160];
				Q_snprintf(note, sizeof(note), "deathrun: floor stretch wait: area %d, at %.0f %.0f %.0f", B->GetID(), m_path[i].pos.x, m_path[i].pos.y, m_path[i].pos.z);
				LsTraceNote(note);
			}
			LsWhy("deathrun: waits for the floor");
			return;
		}
	}
	r.floorWaitSince = 0.0f;
}

// The floor of path stretch i is gone: a jump from its own spot that really works (checked like the
// learner's), toward the path past it, landing nearer the end; armed for LsDrDrive
bool CCSBot::LsDrJumpGap(int i)
{
	int idx = entindex();
	Runner &r = s_run[idx];
	float now = gpGlobals->time;
	// (people have fallen jumping from here: no, as they'd learn)
	bool trapDeath;
	if (DeathsNear(pev->origin, 150.0f, &trapDeath) >= 2 && !trapDeath)
		return false;
	int here = Index(m_lastKnownArea);
	float hereToEnd = (here >= 0 && size_t(here) < s_toEnd.size()) ? s_toEnd[here] : -1.0f;
	float feet = GetFeetZ();
	// each way toward the path's next points past the missing floor: where the floor under it ends
	// that way, and the jump from there checked as the learner checks one (the arc's hull clear, a
	// floor to land on that's not deadly, a fall it lives through), landing somewhere nearer the end
	for (int k = i + 1; k < m_pathLength && k <= i + 5; k++)
	{
		Vector2D d = (m_path[k].pos - pev->origin).Make2D();
		float len = d.Length();
		if (len < 24.0f)
			continue;
		d = d / len;
		float edge = -1.0f;
		for (float a = 0.0f; a <= 160.0f; a += 8.0f)
		{
			float z;
			Vector n;
			Vector q(pev->origin.x + d.x * a, pev->origin.y + d.y * a, feet + 24.0f);
			if (!GroundBelow(q, 60.0f, &z, &n) || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
			{
				edge = a;
				break;
			}
		}
		if (edge < 0.0f)
			continue;
		// (takes off half a step short of the edge, from the floor it's on)
		Vector take(pev->origin.x + d.x * Q_max(0.0f, edge - 12.0f), pev->origin.y + d.y * Q_max(0.0f, edge - 12.0f), feet);
		Vector land, n;
		s_learnHurts = s_hurts;
		// a full running jump, or else a hop at walking pace: small blocks with gaps between them (temple's
		// strip) are hopped one at a time - a full run carries past them into the next hole
		float hop = -1.0f;
		// (the usual paces, then the ones between: a small block to land on has a window of pace a step wide - temple's 48 block
		// between its second and third holes takes 151-175 from where runners stand on the first, between the 150 and the 180;
		// drtest3 16 off)
		static const float finer[] = { 0.0f, 150.0f, 130.0f, 110.0f, 180.0f, 210.0f, 160.0f, 170.0f, 140.0f, 190.0f, 120.0f, 200.0f, 220.0f };
		bool usual = Dr3Off(16) || !LsDrOn() || LsDraceOn();	// (Death Race: its own pick of the usual paces, below)	// (Zombie Escape keeps the usual six)
		int paces = usual ? int(sizeof(s_jumpPaces) / sizeof(s_jumpPaces[0])) : int(sizeof(finer) / sizeof(finer[0]));
		float bestOff = 1e9f;	// (Death Race: of the paces that land on, the one landing nearest the middle of where it lands - toronto's pads)
		Vector bestLand = land;
		for (int pi = 0; pi < paces; pi++)
		{
			float sp = usual ? s_jumpPaces[pi] : finer[pi];
			s_jumpSpeed = sp;
			bool ok = GapJumpVec(take, d, true, &land, &n, false);
			s_jumpSpeed = 0.0f;
			if (!ok)
				continue;
			Vector at = land + Vector(0, 0, 8.0f);
			CNavArea *LA = TheNavAreaGrid.GetNavArea(&at);
			int li = Index(LA);
			// (or further along the area it's on, well ahead toward the path's next point: temple's strip; drtest3 2 off)
			bool alongHere = LsDrOn() && !LsDraceOn() && !Dr3Off(2) && li == here && DotProduct((land - pev->origin).Make2D(), d) > 48.0f;
			if (li < 0 || size_t(li) >= s_deadly.size() || size_t(li) >= s_toEnd.size() || s_deadly[li] || (hereToEnd >= 0.0f && s_toEnd[li] >= 0.0f && s_toEnd[li] >= hereToEnd && !alongHere))
				continue;
			if (!LsDraceOn())
			{
				hop = sp;
				break;
			}
			// (the floor's own middle along the jump: how far the landing is from it, and how much room past it)
			float off = 0.0f;
			for (float a = 8.0f; a <= 96.0f; a += 8.0f)
			{
				float gz;
				Vector gn;
				Vector q(land.x + d.x * a, land.y + d.y * a, land.z + 24.0f);
				if (!GroundBelow(q, 48.0f, &gz, &gn) || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
				{
					off = Q_max(0.0f, 40.0f - a) * 2.0f;	// (under 40 of floor past the landing: near its far edge)
					break;
				}
			}
			off += Q_fabs(sp - 180.0f) * 0.01f;
			if (off < bestOff)
			{
				bestOff = off;
				hop = sp;
				bestLand = land;
			}
		}
		if (LsDraceOn() && hop > 0.0f)
			land = bestLand;
		if (hop < 0.0f)
			continue;
		r.hopSpeed = hop;
		r.climb = false;
		r.gapArmed = true;
		r.tele = false;
		r.armedAt = now;
		r.landing = land;
		r.takeoff = take;
		r.gapDir = d;
		r.edge = DotProduct(pev->origin.Make2D(), d) + edge - 4.0f;
		r.duckJump = land.z > feet + 12.0f;
		LsSteer(land);
		r.goalBy = "jump gap"; r.goalByAt = now;
		SetLookAt("Loner-Strike: the jump", &land, PRIORITY_HIGH, 0.3f);
		if (!s_jumpRelaxed)
			LsWhy(hop > 0.0f ? "deathrun: hops the gap" : "deathrun: jumps the gap");	// (no other way: the caller says so)
		return true;
	}
	return false;
}

// Waited the floor's patience and no jump that's sure: another way (the floor marked bad for a minute).
// But if it gave up on this same floor lately and the new path brought it straight back, there is no
// other way: then the best jump there is (the landing at the near edge, not where a full running jump
// comes down), and failing that it keeps waiting, for as long as the floor's been seen to take to come
// back if it has, else till it does - no more marking and coming back. Says why in the trace.
// True: handled (another way, a jump, or holding on).
bool CCSBot::LsDrFloorGone(int i, const CNavArea *B)
{
	Runner &r = s_run[entindex()];
	float now = gpGlobals->time;
	int b = Index(B);
	// (the same floor, or the same spot: a new path round the bad area can come back to the same gap
	// by the area next to it)
	bool cameBack = now - r.gaveUpAt < 90.0f && ((b >= 0 && b == r.gaveUpArea) || (pev->origin - r.gaveUpPos).Make2D().IsLengthLessThan(200.0f));
	if (!cameBack)
	{
		r.gaveUpArea = b;
		r.gaveUpAt = now;
		r.gaveUpPos = pev->origin;
		LsForceBadArea(B, 60.0f);
		DestroyPath();
		r.floorWaitSince = 0.0f;
		LsWhy("deathrun: floor gone, another way");
		return true;
	}
	r.gaveUpAt = now;	// (still no other way)
	// (a jump found is kept armed every think while it runs up and goes - an arm not renewed within
	// 0.35 s is let go; looked for again once a second while there's none)
	if (now < r.noWayJumpUntil || now - r.noWayTryAt > 1.0f)
	{
		r.noWayTryAt = now;
		s_jumpRelaxed = true;
		bool jumped = LsDrJumpGap(i);
		s_jumpRelaxed = false;
		if (jumped)
		{
			if (now >= r.noWayJumpUntil)
				r.noWayJumpUntil = now + 3.0f;
			LsWhy("deathrun: no other way, best jump there is");
			return true;
		}
		r.noWayJumpUntil = 0.0f;
	}
	// (not for ever: 25 s at a floor that doesn't come - a lift that's somewhere else and only comes when someone rides or calls it,
	// deathrun_death's 'upholo1' with runners waiting on area 169 for whole rounds - and it goes another way, as a person stops
	// waiting; that floor is left a minute)
	if (r.noWayArea != b || r.noWaySince < 0.0f || r.noWaySince > now || now - r.noWaySince > 120.0f)
	{
		r.noWayArea = b;
		r.noWaySince = now;
	}
	else if (now - r.noWaySince > 25.0f && !LsDrFloorBroke(B))
	{
		r.noWaySince = -1.0f;
		LsForceBadArea(B, 60.0f);
		DestroyPath();
		r.floorWaitSince = 0.0f;
		LsWhy("deathrun: waited 25 s, the floor doesn't come: another way");
		return true;
	}
	// (keep waiting: the floor's own cycle if it's been seen, else till it comes back)
	if (now - r.noWayLogAt > 3.0f)
	{
		bool trapDeath;
		bool fell = DeathsNear(pev->origin, 150.0f, &trapDeath) >= 2 && !trapDeath;
		int fi = Index(B);
		bool seen = fi >= 0 && size_t(fi) < s_floorLog.size() && s_floorLog[fi].cycle > 0.0f;
		LsWhy(LsDrFloorBroke(B) ? "deathrun: no other way, the floor's broken for the round"
			: fell ? "deathrun: no other way, people fell jumping here: waits for the floor"
			: seen ? "deathrun: no other way, no jump in reach: waits out the floor's cycle"
			: "deathrun: no other way, no jump in reach: waits till the floor comes back");
		r.noWayLogAt = now;
	}
	r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
	return true;
}

// For the strafe jumps (cs_bot_ls_airmove.cpp): a deadly spot; a runner told to wait
bool LsDrDeadlySpot(const Vector &floor)
{
	if (LsZe9Mode())
		return Z9LsDrDeadlySpot(floor);
	return DeadlyAt(s_hurts, floor) || LsDraceNearDeath(floor, 20.0f);
}

// A link that's a short cut along the course: both ends on it without the link, the far one a good way on
bool LsDrShortcut(const CNavArea *from, const CNavArea *to)
{
	int a = Index(from), b = Index(to);
	if (a < 0 || b < 0 || size_t(a) >= s_toEnd.size() || size_t(b) >= s_toEnd.size() || s_deadly[b])
		return false;
	return s_prog[a] >= 0.0f && s_prog[b] >= 0.0f && s_toEnd[a] >= 0.0f && s_toEnd[b] >= 0.0f && s_toEnd[b] < s_toEnd[a] - 300.0f;
}

// (a map with no course of its own: its deadly triggers read for the strafe jumps)
void LsDrHurtsRead()
{
	if (LsZe9Mode())
	{
		Z9LsDrHurtsRead();
		return;
	}
	DeadlyHurts(s_hurts);
}

bool LsDrHolding(int idx)
{
	return LsDrOn() && s_ready && gpGlobals->time < s_run[idx].holdUntil;
}

// The test bench's jump over a lane (ls_air test -2): armed as the path would
static bool s_drTest = false;
void LsDrTestArm(int idx, const Vector &takeoff, const Vector &landing, const Vector2D &dir, bool on)
{
	s_drTest = on;
	Runner &r = s_run[idx];
	r.gapArmed = on;
	r.tele = r.climb = false;
	r.hopSpeed = 0.0f;
	r.armedAt = gpGlobals->time;
	r.takeoff = takeoff;
	r.landing = landing;
	r.gapDir = dir;
	r.edge = DotProduct(takeoff.Make2D(), dir);
	r.duckJump = landing.z > takeoff.z + 12.0f;
}

// Each command: the jump across a gap, timed at the edge (a think is too coarse for that), with a
// run-up if it got there slowly, steered at the landing, tucked for one that's higher up
// A runner going slowly on the ground - not a jump's run-up - doesn't walk off a floor into a deadly drop: the keys that would
// take it over are held back (and a slide toward it braked). deathrun_temple: runners stood at the first gap's edge with its
// jump armed but past the nav area's edge (the floor goes on 35 units more), backing up and coming on in turn while the spawn
// conveyor crept them north, then stepped off at 100 with no jump - 27 of 32 deaths in a run there; drtest2 2048 off
static void LsDrDriveKeys(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons);
bool LsDrDiving(int idx);
// (Death Race: the floor under a spot, looked past crates - they break at the touch and are no floor)
static bool DraceFloorPast(const Vector &from, float depth, float *z, bool *death)
{
	if (death)
		*death = false;
	Vector top = from;
	edict_t *ign = nullptr;
	bool fromTop = false;
	for (int tries = 0; tries < 4; tries++)
	{
		TraceResult tr;
		UTIL_TraceLine(top, Vector(from.x, from.y, from.z - depth), ignore_monsters, ign, &tr);
		// (a crate set into the floor: the floor round it from the top - as GroundBelow; drtest3 512 off)
		if (tr.fStartSolid && ign && !fromTop && !Dr3Off(512))
		{
			fromTop = true;
			top = from;
			UTIL_TraceLine(top, Vector(from.x, from.y, from.z - depth), ignore_monsters, ign, &tr);
		}
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			return false;
		if (!(tr.pHit && !FNullEnt(tr.pHit) && LsDraceCrateOf(tr.pHit) >= 0))
		{
			*z = tr.vecEndPos.z;
			return true;
		}
		if (death && LsDraceCrateKind(LsDraceCrateOf(tr.pHit)) == LSC_DEATH)
			*death = true;
		ign = tr.pHit;
		top = tr.vecEndPos - Vector(0, 0, 1.0f);
	}
	return false;
}

static void LsDrEdgeGuard(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	using namespace LsDr;
	if (Dr2Off(2048) || !LsDrOn() || !s_ready || s_navLoads != g_lsNavLoads || !bot->IsBot() || !bot->IsAlive() || bot->m_iTeam != CT)
		return;
	if (!(bot->pev->flags & FL_ONGROUND) || bot->pev->movetype == MOVETYPE_FLY || bot->pev->waterlevel >= 2)
		return;
	if (LsDraceOn() && gpGlobals->time < s_run[bot->entindex()].leapCtlUntil)
		return;	// (a godmode crate leap: off the edge on purpose)
	if (LsDraceOn() && gpGlobals->time < s_run[bot->entindex()].surfUntil)
		return;	// (a surf climb: onto the ramp on purpose)
	// (a jump this code made on purpose - the gap's, a hop on, a climb onto a block - is its own; a stray one isn't: the stock bot, held
	// at an edge and pushing on, reads itself stuck and wiggles with a jump now and then - temple's strip block, runners held at its
	// lip hopped into the 88 hole at 30 u/s, frame after frame of it; drtest2 33554432 off)
	if (*buttons & IN_JUMP)
	{
		const Runner &rj = s_run[bot->entindex()];
		if (Dr2Off(33554432) || rj.jumpedAt == gpGlobals->time || rj.lowClimbAt == gpGlobals->time)
			return;
	}
	edict_t *gEnt = bot->pev->groundentity;
	if (gEnt && !FNullEnt(gEnt) && gEnt != INDEXENT(0) && (VARS(gEnt)->avelocity.Length() > 1.0f || VARS(gEnt)->velocity.Length() > 1.0f))
		return;	// (a moving floor: the ride's own rules)
	Vector2D v = bot->pev->velocity.Make2D();
	float sp = v.Length();
	// (at a run: a jump's run-up, the gap code's to time - but Death Race runs everything at a run: toronto's runners cut the
	// corners of the walk round its big room's pit at full pace and fell 500 into it; at a run there too, unless a jump's armed)
	// (lanes through death crates are floor by their making - guarded by the look a point ahead, they stood stuck where one
	// turns by a drop; unguarded, toronto's runners pushed off a lane by the crate margin or the stuck step-out walked off the
	// big room's column into its pit, five a run: guarded by the body's own floor, a short look ahead)
	bool lane = LsDraceOn() && s_run[bot->entindex()].gapArmed && s_run[bot->entindex()].sqLink >= 0;
	bool deathOnly = false;	// (Death Race, a jump armed but off its line: only a lip over a death crate is guarded)
	bool fastOffLine = false;
	bool holdDrop = false;	// (Death Race: a drop held even onto floor that holds - the hop refused by a landing beside death crates)
	if (sp > 130.0f && !(LsDraceOn() && (!s_run[bot->entindex()].gapArmed || s_run[bot->entindex()].tele)))
	{
		// (Death Race: a jump's run-up is the gap code's - on its own line. Off it, at a run, a lip over death crates is still held: toronto's
		// runners armed for the start walkway's drop ran at its takeoff on a slant from the walkway's middle, came to the lip 28 east of
		// the takeoff, over crates #40/#41 below, and went off it at full pace unguarded, F9; drtest3 2048 off)
		const Runner &rf = s_run[bot->entindex()];
		if (!LsDraceOn() || Dr3Off(2048) || !rf.gapArmed)
			return;
		Vector2D rel = bot->pev->origin.Make2D() - rf.takeoff.Make2D();
		if (Q_fabs(rel.x * rf.gapDir.y - rel.y * rf.gapDir.x) <= 20.0f)
			return;
		fastOffLine = true;
	}
	// (a gap jump armed and the runner short of its takeoff edge, or a paced hop: the gap code times that edge itself)
	{
		const Runner &r = s_run[bot->entindex()];
		// (Death Race: a walk - a lane, a hole, a wall's mouth - is no jump: guarded like any walk; toronto's runners in the lanes
		// along its big room's pit, and one walking into a crate to open a wall, slid off into it)
		// (Death Race: only on the jump's own line - 20 to one side of its takeoff the lip isn't the takeoff: toronto's runners came to its
		// start walkway's lip 40 east of the drop's takeoff, over the death crate below, and walked off onto it, M8)
		bool offLine = false;
		deathOnly = fastOffLine;
		if (LsDraceOn() && r.gapArmed)
		{
			Vector2D rel = bot->pev->origin.Make2D() - r.takeoff.Make2D();
			offLine = Q_fabs(rel.x * r.gapDir.y - rel.y * r.gapDir.x) > 20.0f;
		}
		// (off the line only the death crate below is guarded - held at every lip off its line, runners stood on toronto's small acid pads
		// and its walkway for good, M10-M12)
		if (r.gapArmed && gpGlobals->time - r.armedAt < 0.35f && (r.hopSpeed > 0.0f || r.edge - DotProduct(bot->pev->origin.Make2D(), r.gapDir) > -4.0f)
			&& !(LsDraceOn() && r.tele))
		{
			// (Death Race: on its line too, the hop just refused - someone on the landing, too slow - and the landing a drop down beside death
			// crates: the lip held, not crept over. toronto's start walkway drops to a landing 15 off crates #40/#41; a runner refused "slow"
			// with a mate below on the landing went over at a creep, came down on the mate's head and off it onto #41, F9; drtest3 32768 off)
			bool heldLip = LsDraceOn() && !Dr3Off(32768) && gpGlobals->time - r.hopRefusedAt < 0.4f
				&& r.landing.z < bot->pev->origin.z - HalfHumanHeight - 40.0f && LsDraceNearDeath(r.landing, 24.0f);
			if (!offLine && !heldLip)
				return;
			deathOnly = offLine && !heldLip;
			holdDrop = heldLip;
		}
		// (a hop armed this last second - the hole-ahead hop off a small block between two holes re-arms only now and then: held
		// at the block's lip in between, runners never got the step of run the hop takes; drtest2 524288 off)
		if (!Dr2Off(524288) && !LsDraceOn() && r.gapArmed && gpGlobals->time - r.armedAt < 1.0f
			&& (r.hopSpeed > 0.0f || r.edge - DotProduct(bot->pev->origin.Make2D(), r.gapDir) > -4.0f))
			return;
		// (going for it at a gap it stood at too long; Death Race: still not off a lip down onto a death crate - toronto's runner held at its
		// start walkway's lip went for it, the hop refused, and slid off onto crate #40 below, F9; drtest3 1073741824 off)
		if (gpGlobals->time < r.goForItUntil)
		{
			if (!LsDraceOn() || Dr3Off(1073741824))
				return;
			deathOnly = true;
		}
		if (gpGlobals->time < r.chainUntil)
			return;	// (hopping on over the next hole)
		if (gpGlobals->time < r.holeGoUntil)
			return;	// (going for a hole it waited at too long)
	}
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), sn = sinf(yaw);
	// (the way the keys push, in the world)
	Vector2D want(*forward * c + *strafe * sn, *forward * sn - *strafe * c);
	float wl = want.Length();
	Vector2D dirs[2];
	int nd = 0;
	if (wl > 1.0f)
		dirs[nd++] = want / wl;
	Vector2D vb = v + bot->pev->basevelocity.Make2D();
	if (vb.IsLengthGreaterThan(8.0f))
		dirs[nd++] = vb.Normalize();
	for (int k = 0; k < nd; k++)
	{
		Vector2D d = dirs[k];
		float ahead = lane ? 10.0f + sp * sp / 1600.0f : 16.0f + 8.0f + sp * sp / 1600.0f;	// (a lane: a hand's width ahead - at 4 toronto's runners still slid off its big room's column at the junction)
		Vector q(bot->pev->origin.x + d.x * ahead, bot->pev->origin.y + d.y * ahead, bot->pev->origin.z);
		float z;
		Vector n;
		bool burns = false;
		// (Death Race: a wall there, not an edge: the point ahead inside a pillar or a cell's wall reads as no floor under it -
		// jailbreak_b2's runners stood the round in their cell doors "held at an edge" by the post beside them)
		{
			TraceResult wt;
			UTIL_TraceLine(bot->pev->origin, q, ignore_monsters, dont_ignore_glass, bot->edict(), &wt);
			if (LsDraceOn() && (wt.fStartSolid || wt.flFraction < 1.0f) && !(wt.pHit && !FNullEnt(wt.pHit) && LsDraceCrateOf(wt.pHit) >= 0))
				continue;
		}
		// (Death Race: a crate is no floor - it breaks at the touch; toronto's big room has a speed crate standing out over its
		// pit's edge, and the runners stepped onto it and fell with it. What holds is what's under it)
		// (Death Race: a ducked body's feet are 18 under its middle, not 36 - toronto's runner at its big room's column corner, ducked
		// by the stock stuck jumps, was judged 18 under its own floor: never let round the hole, held there two minutes with a queue behind, N1)
		float feetZ = bot->pev->origin.z - ((LsDraceOn() && (bot->pev->flags & FL_DUCKING)) ? 18.0f : HalfHumanHeight);
		auto holds = [&](bool hull) -> bool {
			TraceResult ft;
			Vector top(q.x, q.y, hull ? feetZ + HalfHumanHeight + 2.0f : bot->pev->origin.z);
			Vector bot2(q.x, q.y, feetZ - StepHeight - 26.0f + (hull ? HalfHumanHeight : 0.0f));
			edict_t *ign = nullptr;
			const Vector top0 = top;
			bool fromTop = false;
			for (int tries = 0; tries < 3; tries++)
			{
				if (hull)
					UTIL_TraceHull(top, bot2, ignore_monsters, human_hull, ign, &ft);
				else
					UTIL_TraceLine(top, bot2, ignore_monsters, ign, &ft);
				// (a crate set into the floor: the floor round it from the top, as DraceStandOk; drtest3 512 off)
				if ((ft.fStartSolid || ft.fAllSolid) && ign && !fromTop && !Dr3Off(512))
				{
					fromTop = true;
					top = top0;
					if (hull)
						UTIL_TraceHull(top, bot2, ignore_monsters, human_hull, ign, &ft);
					else
						UTIL_TraceLine(top, bot2, ignore_monsters, ign, &ft);
				}
				if (ft.fStartSolid || ft.fAllSolid)
					return hull ? false : true;	// (inside something: a wall, as before)
				if (ft.flFraction >= 1.0f)
					return false;
				int ck = (LsDraceOn() && ft.pHit && !FNullEnt(ft.pHit)) ? LsDraceCrateOf(ft.pHit) : -1;
				if (ck < 0)
					return !DeadlyAt(s_hurts, Vector(q.x, q.y, ft.vecEndPos.z - (hull ? HalfHumanHeight : 0.0f)));
				ign = ft.pHit;
				top = ft.vecEndPos - Vector(0, 0, 1.0f);
			}
			return false;
		};
		if (lane && holds(true))
			continue;
		// (Death Race, rounding a hole in the nav: the way it's steered was picked with the body's box on floor all along -
		// held by the look at its middle, toronto's runners stood at its big room's corner for minutes, M7)
		if (LsDraceOn() && !lane)
		{
			const Runner &rr = s_run[bot->entindex()];
			// (and the walk to the spot in line on a small takeoff block, the same way: the spot and the way there are floor)
			if (gpGlobals->time - rr.lineSpotAt < 0.3f)
			{
				float toSpot = (rr.lineSpot - bot->pev->origin).Make2D().Length();
				Vector qh = toSpot < ahead ? Vector(bot->pev->origin.x + d.x * toSpot, bot->pev->origin.y + d.y * toSpot, q.z) : q;
				if (DraceStandOk(qh.Make2D(), feetZ, nullptr))
					continue;
			}
			if (rr.holeFound && gpGlobals->time - rr.holeAt < 0.5f)
			{
				// (looked at no further than the spot it's making for: past it the look left the leg that was found floor, N2)
				float toSpot = (rr.holeSteer - bot->pev->origin).Make2D().Length();
				Vector qh = toSpot < ahead ? Vector(bot->pev->origin.x + d.x * toSpot, bot->pev->origin.y + d.y * toSpot, q.z) : q;
				if (DraceStandOk(qh.Make2D(), feetZ, nullptr))
					continue;
			}
		}
		if (!lane && LsDraceOn() && UTIL_PointContents(q) != CONTENTS_SOLID && holds(false))
			continue;
		// (Death Race: a wall ahead is a wall, not a hole - the look started inside it and found no floor: toronto's runners
		// were "held at an edge" against the ramp room's walls a hundred times a round)
		if (LsDraceOn() && UTIL_PointContents(q) == CONTENTS_SOLID)
			continue;
		if (!LsDraceOn() && GroundBelow(q, HalfHumanHeight + StepHeight + 26.0f, &z, &n))
			continue;
		float z2;
		bool deathBelow = false;
		bool below = LsDraceOn() ? DraceFloorPast(q, 800.0f, &z2, &deathBelow) : GroundBelow(q, 800.0f, &z2, &n);
		// (Death Race: a death crate on the way down is no drop - toronto's start walkway runs over the tops of the crates in the
		// lane below it, and runners walked off it onto them, one a round)
		// (but a runner picked to open a wall with its life goes down onto it - the start walkway's wall crate is below its lip: M9's
		// pick stood "held at an edge" the round out once the guard stopped deferring off the jump's line)
		if (deathBelow && gpGlobals->time < s_run[bot->entindex()].sacrificeUntil)
			continue;
		if (deathOnly && !deathBelow)
			continue;
		if (deathBelow)
			below = false;
		// (Death Race: slime or lava down there is no floor that holds - held at the lip unless at a run for the jump)
		if (below && LsDraceOn())
		{
			int w = LsDraceWater(Vector(q.x, q.y, z2 + 2.0f));
			burns = w == CONTENTS_SLIME || w == CONTENTS_LAVA;
		}
		// (Death Race: a drop of more than a few steps that the path doesn't take is a fall off the way - toronto's runners went off its
		// start ramp's side at a run, 60 down into the corner under it, and stood there jumping at its wall, M6-M10. A drop onto floor
		// the path goes on along, or with no path, is as before)
		bool offPath = false;
		if (below && LsDraceOn() && bot->pev->origin.z - HalfHumanHeight - z2 > 40.0f)
		{
			CCSBot *cb = static_cast<CCSBot *>(bot);
			if (cb->LsPathLength() > 0)
			{
				Vector at(q.x, q.y, z2 + 1.0f);
				const CNavArea *la = TheNavAreaGrid.GetNavArea(&at, 40.0f);
				offPath = true;
				for (int k = Q_max(0, cb->LsPathIndex() - 1); k < cb->LsPathLength() && k <= cb->LsPathIndex() + 6; k++)
					if (la && cb->LsPathArea(k) == la)
						offPath = false;
				if (!la)
					offPath = false;
			}
		}
		if (below && !burns && !offPath && !(holdDrop && bot->pev->origin.z - HalfHumanHeight - z2 > 40.0f) && !DeadlyAt(s_hurts, Vector(q.x, q.y, z2)) && bot->pev->origin.z - HalfHumanHeight - z2 < (LsDraceOn() ? 210.0f : 200.0f))	// (Death Race: no fall damage under 210, b163)
			continue;	// (a drop onto floor that holds: as before)
		// (Death Race: a drop into deep water hurts nothing - abo's ledge over its pool held every runner at its edge)
		// (not water a hurt fills: seaside's sea is a func_water with a 100-damage trigger_hurt through it - runners in a crate fight on its
		// finish dock, the gap drive off, strafed off the dock's end "into deep water" unheld and died, a third of W1's dock deaths;
		// drtest3 33554432 off)
		bool hurtWater = LsDraceOn() && !Dr3Off(33554432) && below && DeadlyAt(s_hurts, Vector(q.x, q.y, z2));
		if (below && !burns && LsDraceOn() && !hurtWater)
		{
			int deep = 0;
			for (float wz = z2 + 8.0f; wz < bot->pev->origin.z - HalfHumanHeight; wz += 16.0f)
				if (LsDraceWater(Vector(q.x, q.y, wz)) == CONTENTS_WATER)
					deep++;
			if (deep >= 3)
				continue;
		}
		// (held there too long - the way on goes over this edge with nothing to jump to, or the guard's wrong: first another
		// way (the path dropped, that area avoided a while), then let go - it tries, and may fall. crash_egypt's start held a
		// runner at its pit's edge for the whole round; drtest2 131072 off)
		if (!LsDraceOn())	// (Death Race: its edges held as tested)
		{
			Runner &rg = s_run[bot->entindex()];
			float t = gpGlobals->time;
			if (t < rg.guardOffUntil && !Dr2Off(131072))
				return;
			if (t - rg.guardSeenAt > 1.0f || (bot->pev->origin.Make2D() - rg.guardAt).IsLengthGreaterThan(32.0f))
			{
				rg.guardSince = t;
				rg.guardAt = bot->pev->origin.Make2D();
				if (t - rg.guardSeenAt > 15.0f)
					rg.guardRepaths = 0;
			}
			rg.guardSeenAt = t;
			if (!Dr2Off(131072) && t - rg.guardSince > 5.0f)
			{
				CCSBot *me = static_cast<CCSBot *>(bot);
				rg.guardSince = t;
				if (rg.guardRepaths < 1 && me->GetLastKnownArea())
				{
					rg.guardRepaths++;
					me->LsDrAvoidAhead();
					return;
				}
				rg.guardOffUntil = t + 3.0f;
				rg.guardRepaths = 0;
				return;
			}
		}
		// (Death Race: held at the same lip 4 s with no jump armed - the way on goes over this edge with nothing to jump to: the next area
		// out of its paths a while and a new path; never let go. seaside's runners stood "held at an edge" with the stock jump let go
		// again and again after a hop came down on the floor beside its landing (1514 -1406) and on the dock's planks, 10 s and more, W1;
		// still held this frame; drtest3 2097152 off)
		if (LsDraceOn() && !Dr3Off(2097152))
		{
			Runner &rg = s_run[bot->entindex()];
			float t = gpGlobals->time;
			if (t - rg.guardSeenAt > 1.0f || (bot->pev->origin.Make2D() - rg.guardAt).IsLengthGreaterThan(32.0f))
			{
				rg.guardSince = t;
				rg.guardAt = bot->pev->origin.Make2D();
			}
			rg.guardSeenAt = t;
			// (a jump armed or not, held now and then over 8 s at one lip right over death crates - pushing at it, standing, pushing again: the way
			// it's set on doesn't go from here. 16 runners on toronto's start walkway stood at its lip 60-120 east of the drop's takeoff, over
			// #40/#41, "going for it" and held again, 10-20 s each, four to eight real stucks a round in G16, till the stock bad-area let one go
			// round by 289 -> 390)
			if (deathBelow)
			{
				if (t - rg.deathLipSeen > 5.0f || (bot->pev->origin.Make2D() - rg.deathLipAt).IsLengthGreaterThan(32.0f))
				{
					rg.deathLipSince = t;
					rg.deathLipAt = bot->pev->origin.Make2D();
				}
				rg.deathLipSeen = t;
				if (t - rg.deathLipSince > 8.0f && static_cast<CCSBot *>(bot)->GetLastKnownArea())
				{
					rg.deathLipSince = t;
					rg.guardSince = t;
					static_cast<CCSBot *>(bot)->LsDrAvoidAhead();
					if (cv_bot_ls_trace.value > 0.0f)
						static_cast<CCSBot *>(bot)->LsTraceNote("drace: held at a lip over death crates 8 s: another way");
				}
			}
			if (!(rg.gapArmed && t - rg.armedAt < 1.0f) && t - rg.guardSince > 4.0f && static_cast<CCSBot *>(bot)->GetLastKnownArea())
			{
				rg.guardSince = t;
				static_cast<CCSBot *>(bot)->LsDrAvoidAhead();
				if (cv_bot_ls_trace.value > 0.0f)
					static_cast<CCSBot *>(bot)->LsTraceNote("drace: held at an edge 4 s with no jump: another way");
			}
		}
		// (a stray jump that way that does land - floor under where its pace carries the body, not deadly - goes: a stock jump over a
		// crack is still a jump)
		if (*buttons & IN_JUMP)
		{
			float reach = Q_max(sp, 40.0f) * 0.66f;
			bool lands = false;
			for (float off = -8.0f; off <= 8.0f && !lands; off += 8.0f)
			{
				float lz;
				Vector ln;
				Vector lq(bot->pev->origin.x + d.x * (reach + off), bot->pev->origin.y + d.y * (reach + off), bot->pev->origin.z);
				lands = GroundBelow(lq, HalfHumanHeight + 60.0f, &lz, &ln) && !DeadlyAt(s_hurts, Vector(lq.x, lq.y, lz));
			}
			if (lands)
				return;
		}
		// (held: no push that way, and a slide that way stopped)
		float along = want.x * d.x + want.y * d.y;
		if (along > 0.0f)
		{
			want = want - d * along;
		}
		// (a slide that way stopped - a conveyor's push too: it moves the body through basevelocity, the velocity reads 0 - temple's
		// spawn floor carried the held runners the last 15 units over its lip)
		float va = DotProduct(v + bot->pev->basevelocity.Make2D(), d);
		if (va > 4.0f)
			want = want - d * 250.0f;
		*forward = want.x * c + want.y * sn;
		*strafe = want.x * sn - want.y * c;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP);
		if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
		if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		s_run[bot->entindex()].guardHeldAt = gpGlobals->time;
		if (cv_bot_ls_trace.value > 0.0f)
		{
			Runner &r = s_run[bot->entindex()];
			if (gpGlobals->time - r.edgeNoteAt > 1.0f)
			{
				r.edgeNoteAt = gpGlobals->time;
				char note[128];
				Q_snprintf(note, sizeof(note), "deathrun: held at an edge, %.0f %.0f at %.0f", bot->pev->origin.x, bot->pev->origin.y, sp);
				static_cast<CCSBot *>(bot)->LsTraceNote(note);
			}
		}
		return;
	}
}

// Death Race: where a hop from here, now, comes down - ballistic (no air strafe to speak of at a hop's pace), the feet tucked if
// the jump tucks - and whether a standing hull has floor there that holds, a few units either way along the flight
static const char *s_hopWhy = "";
static Vector s_hopAt;
// Death Race: a body's flight traced from pos at vel - gravity (its own: a gravity crate's), the air keys toward wish (the move's 30 a
// command cap), sliding along walls, the head off a ceiling; tucked: the duck held from the second step, the ducked hull about the same
// origin (the feet 18 up). 0: down on a floor (*land: the feet there); 1: into a death crate (*crate); 2: still in the air at maxT;
// 3: started inside something
static int DraceFly(CBasePlayer *bot, Vector pos, Vector vel, bool tuck, const Vector2D &wish, float maxT, Vector *land, int *crate)
{
	float g = (bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f) * (g_psv_gravity ? g_psv_gravity->value : 800.0f);
	const float airAcc = CVAR_GET_FLOAT("sv_airaccelerate");
	const float dt = 0.02f;
	*crate = -1;
	for (int k = 0; float(k) * dt < maxT; k++)
	{
		int hull = (tuck && k >= 1) ? head_hull : human_hull;
		float half = hull == head_hull ? 18.0f : HalfHumanHeight;
		if (wish.IsLengthGreaterThan(0.5f))
		{
			float add = 30.0f - (vel.x * wish.x + vel.y * wish.y);
			float acc = Q_min(add, airAcc * 250.0f * dt);
			if (acc > 0.0f)
			{
				vel.x += wish.x * acc;
				vel.y += wish.y * acc;
			}
		}
		vel.z -= g * dt;
		Vector next = pos + vel * dt;
		TraceResult tr;
		UTIL_TraceHull(pos, next, ignore_monsters, hull, bot->edict(), &tr);
		if (tr.fStartSolid)
		{
			*land = pos - Vector(0, 0, half);
			return 3;
		}
		if (tr.flFraction >= 1.0f)
		{
			pos = next;
			continue;
		}
		int hit = tr.pHit ? LsDraceCrateOf(tr.pHit) : -1;
		if (hit >= 0 && LsDraceCrateKind(hit) == LSC_DEATH && LsDraceCrateLive(hit))
		{
			*crate = hit;
			*land = tr.vecEndPos - Vector(0, 0, half);
			return 1;
		}
		if (tr.vecPlaneNormal.z > 0.7f && vel.z <= 0.0f)
		{
			*land = tr.vecEndPos - Vector(0, 0, half);
			return 0;
		}
		// (a wall, a ceiling or a curb: the rest of the step slid along it, as the move does)
		Vector rem = next - tr.vecEndPos;
		float into = DotProduct(vel, tr.vecPlaneNormal);
		if (into < 0.0f)
			vel = vel - tr.vecPlaneNormal * into;
		float rin = DotProduct(rem, tr.vecPlaneNormal);
		if (rin < 0.0f)
			rem = rem - tr.vecPlaneNormal * rin;
		pos = tr.vecEndPos;
		TraceResult t2;
		UTIL_TraceHull(pos, pos + rem, ignore_monsters, hull, bot->edict(), &t2);
		if (!t2.fStartSolid)
		{
			int hit2 = t2.pHit ? LsDraceCrateOf(t2.pHit) : -1;
			if (t2.flFraction < 1.0f && hit2 >= 0 && LsDraceCrateKind(hit2) == LSC_DEATH && LsDraceCrateLive(hit2))
			{
				*crate = hit2;
				*land = t2.vecEndPos - Vector(0, 0, half);
				return 1;
			}
			pos = t2.vecEndPos;
		}
	}
	*land = pos;
	return 2;
}

// Death Race: a duck-jump over death crates taken now - from a command on at the pace and way it runs, the jump's 268 up, tucked, the
// air keys across - comes down past them, clear of every death crate, about as high as the landing
static int s_hurdleWhy = 0;
static Vector s_hurdleAt;
static bool DraceHurdleFlies(CBasePlayer *bot, const Runner &r)
{
	Vector2D v = bot->pev->velocity.Make2D();
	Vector pos = bot->pev->origin + Vector(v.x, v.y, 0.0f) * 0.034f;
	{
		TraceResult t0;
		UTIL_TraceHull(bot->pev->origin, pos, ignore_monsters, human_hull, bot->edict(), &t0);
		pos = t0.vecEndPos;
	}
	Vector land;
	int crate;
	int res = DraceFly(bot, pos, Vector(v.x, v.y, 268.0f), true, r.gapDir, 2.0f, &land, &crate);
	s_hurdleAt = land;
	s_hurdleWhy = res;
	if (res != 0)
		return false;
	float past = DotProduct(land.Make2D() - r.takeoff.Make2D(), r.gapDir), want = DotProduct(r.landing.Make2D() - r.takeoff.Make2D(), r.gapDir);
	if (past < want - 28.0f)
	{
		s_hurdleWhy = 4;	// (short: down before the crates or on them)
		return false;
	}
	if (land.z < r.landing.z - 24.0f || LsDraceNearDeath(land, 1.0f) || DeadlyAt(s_hurts, land))
	{
		s_hurdleWhy = 5;	// (down somewhere else: lower, by a crate, on a hurt)
		return false;
	}
	return true;
}

static bool DraceHopLands(CBasePlayer *bot, const Runner &r)
{
	Vector2D v = bot->pev->velocity.Make2D();
	float sp = v.Length();
	s_hopWhy = "slow";
	if (sp < 40.0f)
		return false;
	float feet = bot->pev->origin.z - HalfHumanHeight;
	float dz = r.landing.z - feet - (r.duckJump ? 18.0f : 0.0f);
	float grav = 800.0f * (bot->pev->gravity > 0.05f ? bot->pev->gravity : 1.0f);
	float disc = 268.3f * 268.3f - 2.0f * grav * dz;
	if (disc < 0.0f)
		return false;
	float tAir = (268.3f + sqrtf(disc)) / grav;
	Vector2D u = v / sp, side(-u.y, u.x);
	// (over the gap, not a hop on along this floor: toronto's runners at a pad's lip at 60 "landed on floor" a step on, on the
	// same pad, hopped about on it and off its side - the flight has to carry past where the floor ahead starts again)
	{
		Vector2D o2 = bot->pev->origin.Make2D();
		float feetZ = bot->pev->origin.z - HalfHumanHeight;
		float lipA = -1.0f, farA = -1.0f;
		for (float a = 0.0f; a <= 260.0f; a += 4.0f)
		{
			float gz;
			Vector gn;
			Vector q(o2.x + u.x * a, o2.y + u.y * a, Q_max(bot->pev->origin.z, r.landing.z + HalfHumanHeight));
			bool fl = GroundBelow(q, HalfHumanHeight + StepHeight + 48.0f, &gz, &gn) && gz > Q_min(feetZ, r.landing.z) - StepHeight - 8.0f && !DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
			if (lipA < 0.0f && !fl)
				lipA = a;
			else if (lipA >= 0.0f && fl)
			{
				farA = a;
				break;
			}
		}
		if (farA > 0.0f && sp * tAir < farA - 10.0f)	// (the hull lands with half of itself over the far lip)
		{
			s_hopWhy = "short of the gap";
			s_hopAt = Vector(o2.x + u.x * sp * tAir, o2.y + u.y * sp * tAir, r.landing.z);
			return false;
		}
		// (and where it comes down is the landing's floor, not this one's lip: on a slant, no floor ahead along the way it moves, a hop
		// from the middle of toronto's bank "landed" on the bank's own edge - level with the pad - and the stock jump took it on into the
		// acid, N3)
		Vector2D down = o2 + u * (sp * tAir);
		// (the landing's floor: within 64 of the landing where that's a small block - a big far floor takes a long jump anywhere on it: refused
		// for coming down 95 past its point on toronto's far bank, runners slid off pad 207 into the acid, N4)
		float sbz;
		Vector sbn;
		Vector sbPast(r.landing.x + r.gapDir.x * 40.0f, r.landing.y + r.gapDir.y * 40.0f, r.landing.z + 24.0f);
		bool smallLanding = !GroundBelow(sbPast, 80.0f, &sbz, &sbn) || DeadlyAt(s_hurts, Vector(sbPast.x, sbPast.y, sbz));
		if ((lipA >= 0.0f && sp * tAir < lipA + 8.0f) || (smallLanding && (down - r.landing.Make2D()).IsLengthGreaterThan(64.0f)))
		{
			s_hopWhy = "not onto its landing";
			s_hopAt = Vector(down.x, down.y, r.landing.z);
			return false;
		}
		// (onto a narrow landing - no floor, or a hurt, 20 to a side of its line - the body's middle comes down over its floor: seaside's
		// dock has a curb 8-16 wide along its north edge over the 100-damage sea, and runners hopped onto it 35-53 degrees off the line
		// and came down past it in the water, three in a round, W3. Refused, the runner backs off and lines up; drtest3 67108864 off)
		if (LsDraceOn() && !Dr3Off(67108864) && !r.climb && !r.hurdle && !r.slimeJump)
		{
			Vector2D sd(-r.gapDir.y, r.gapDir.x);
			bool narrow = false;
			for (float sgn = -1.0f; sgn <= 1.0f && !narrow; sgn += 2.0f)
			{
				float gz;
				Vector gn;
				Vector q(r.landing.x + sd.x * 20.0f * sgn, r.landing.y + sd.y * 20.0f * sgn, r.landing.z + 24.0f);
				narrow = !GroundBelow(q, 48.0f, &gz, &gn) || Q_fabs(gz - r.landing.z) > StepHeight || DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
			}
			if (narrow)
			{
				float gz;
				Vector gn;
				Vector q(down.x, down.y, r.landing.z + 24.0f);
				if (!GroundBelow(q, 48.0f, &gz, &gn) || Q_fabs(gz - r.landing.z) > StepHeight + 2.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
				{
					s_hopWhy = "off a narrow landing";
					s_hopAt = Vector(down.x, down.y, r.landing.z);
					return false;
				}
			}
		}
	}
	// (nor through a death crate on the way down: toronto's start walkway runs 64 over the tops of the death crates in the lane
	// below it - jumped off for the floor between two of them, the body came down on one's top, two a round)
	{
		Vector o3 = bot->pev->origin;
		float reach = sp * tAir + 64.0f;
		std::vector<int> near;
		for (int c = 0; c < LsDraceCrateCount(); c++)
		{
			if (LsDraceCrateKind(c) != LSC_DEATH || !LsDraceCrateLive(c))
				continue;
			Vector lo, hi;
			LsDraceCrateBox(c, &lo, &hi);
			if (Q_max(Q_max(lo.x - o3.x, o3.x - hi.x), Q_max(lo.y - o3.y, o3.y - hi.y)) < reach)
				near.push_back(c);
		}
		float half = r.duckJump ? 18.0f : HalfHumanHeight;
		for (float t = 0.04f; t < tAir && !near.empty(); t += 0.04f)
		{
			Vector2D p2 = o3.Make2D() + v * t;
			float pz = o3.z + 268.3f * t - 0.5f * grav * t * t;
			for (int c : near)
			{
				Vector lo, hi;
				LsDraceCrateBox(c, &lo, &hi);
				if (p2.x > lo.x - 17.0f && p2.x < hi.x + 17.0f && p2.y > lo.y - 17.0f && p2.y < hi.y + 17.0f && pz - half < hi.z + 1.0f && pz + half > lo.z - 1.0f)
				{
					s_hopWhy = "a death crate on the way";
					s_hopAt = Vector(p2.x, p2.y, pz);
					return false;
				}
			}
		}
	}
	static const float offs[5][2] = { { 0, 0 }, { -10, 0 }, { 10, 0 }, { 0, -12 }, { 0, 12 } };
	for (const auto &o : offs)
	{
		Vector2D p = bot->pev->origin.Make2D() + v * tAir + u * o[0] + side * o[1];
		s_hopAt = Vector(p.x, p.y, r.landing.z);
		Vector c(p.x, p.y, r.landing.z + HalfHumanHeight + 24.0f);
		TraceResult tr;
		edict_t *ign = bot->edict();
		// (a crate on the landing breaks at the touch - toronto's fourth pad is all freeze crate: the floor under it is the
		// landing; a death crate there is no landing)
		for (int tries = 0; tries < 3; tries++)
		{
			UTIL_TraceHull(c, Vector(p.x, p.y, r.landing.z + HalfHumanHeight - 24.0f), ignore_monsters, human_hull, ign, &tr);
			int ck = (tr.pHit && !FNullEnt(tr.pHit)) ? LsDraceCrateOf(tr.pHit) : -1;
			if (ck < 0 || !(tr.fStartSolid || tr.flFraction < 1.0f))
				break;
			if (LsDraceCrateKind(ck) == LSC_DEATH)
			{
				s_hopWhy = "a death crate";
				return false;
			}
			ign = tr.pHit;
		}
		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
		{
			s_hopWhy = tr.fStartSolid ? "in something" : tr.flFraction >= 1.0f ? "no floor" : "steep";
			return false;
		}
		Vector at(p.x, p.y, tr.vecEndPos.z - HalfHumanHeight);
		if (DeadlyAt(s_hurts, at))
		{
			s_hopWhy = "a hurt";
			return false;
		}
		int w = LsDraceWater(Vector(at.x, at.y, at.z + 2.0f));
		if (w == CONTENTS_SLIME || w == CONTENTS_LAVA)
		{
			s_hopWhy = "slime";
			return false;
		}
	}
	// (nobody standing where it comes down: toronto's runners jumped onto the fourth pad while two others stood on it, met
	// them and fell off its side)
	{
		Vector2D land = bot->pev->origin.Make2D() + v * tAir;
		for (int c = 1; c <= gpGlobals->maxClients; c++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(c);
			if (!p || p == bot || !p->IsAlive() || p->m_iTeam != bot->m_iTeam)
				continue;
			if ((p->pev->origin.Make2D() - land).IsLengthLessThan(44.0f) && Q_fabs(p->pev->origin.z - (r.landing.z + HalfHumanHeight)) < 48.0f)
			{
				s_hopWhy = "someone on the landing";
				return false;
			}
			// (nor one on the way there now, in the air: two off toronto's bank at once met over the acid)
			if (!(p->pev->flags & FL_ONGROUND) && p->pev->waterlevel < 2 && (p->pev->origin.Make2D() - land).IsLengthLessThan(170.0f))
			{
				s_hopWhy = "one in the air before it";
				return false;
			}
		}
	}
	s_hopWhy = "";
	return true;
}

// Death Race: someone standing on a hop's landing, or in the air near it on the way there - DraceHopLands' check, from
// the landing the jump is armed for (no flight worked out: in time to stop short of the lip)
static bool DraceLandingBusy(CBasePlayer *bot, const Runner &r, float toEdge = 0.0f)
{
	// (and where it really comes down at the pace it has, from the lip: toronto's runner at its start walkway's drop ran at 180 for a
	// landing 50 past the lip - its pace would carry it 110 further, onto a mate standing there; the hop was refused at 24 from the
	// lip, too late to stop, and it went off onto the death crate below, M6. The busy check read only the landing it was armed for)
	Vector2D L0 = r.landing.Make2D(), L1 = L0;
	{
		Vector2D v = bot->pev->velocity.Make2D();
		float sp = v.Length();
		float dz = r.landing.z - (bot->pev->origin.z - HalfHumanHeight) - (r.duckJump ? 18.0f : 0.0f);
		float grav = 800.0f * (bot->pev->gravity > 0.05f ? bot->pev->gravity : 1.0f);
		float disc = 268.3f * 268.3f - 2.0f * grav * dz;
		if (sp > 40.0f && disc >= 0.0f)
		{
			float tAir = (268.3f + sqrtf(disc)) / grav;
			L1 = bot->pev->origin.Make2D() + v / sp * Q_max(0.0f, toEdge) + v * tAir;
			// (only a landing past the one it's armed for: short of it, the segment ran back over the runner's own pad, and a mate
			// standing anywhere behind on toronto's acid pads held runners at the lip for good, M7/M8)
			if (DotProduct(L1 - L0, r.gapDir) <= 0.0f)
				L1 = L0;
		}
	}
	Vector2D seg = L1 - L0;
	float segLen = seg.Length();
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (!p || p == bot || !p->IsAlive() || p->m_iTeam != bot->m_iTeam)
			continue;
		Vector2D rel = p->pev->origin.Make2D() - r.landing.Make2D();
		if (rel.IsLengthLessThan(44.0f) && Q_fabs(p->pev->origin.z - (r.landing.z + HalfHumanHeight)) < 48.0f)
			return true;
		if (segLen > 8.0f && Q_fabs(p->pev->origin.z - (r.landing.z + HalfHumanHeight)) < 48.0f)
		{
			float t = Q_max(0.0f, Q_min(segLen, DotProduct(rel, seg / segLen)));
			if ((rel - seg / segLen * t).IsLengthLessThan(44.0f))
				return true;
		}
		// (in the air on its way there - ahead of this one's takeoff, not a mate hopping beside or behind it: abo's runners queued at the
		// slope's drop by the crate row, each one's stuck hops read as "one in the air before it" for the others, and none went the
		// round long, X12/X13)
		if (!(p->pev->flags & FL_ONGROUND) && p->pev->waterlevel < 2 && rel.IsLengthLessThan(170.0f) && (p->pev->origin - bot->pev->origin).Make2D().Length() > 24.0f
			&& DotProduct((p->pev->origin - bot->pev->origin).Make2D(), r.gapDir) > 16.0f)
			return true;
	}
	return false;
}

// Death Race: near a slime jump's lip, a command every server frame (CBot::Think), as a person's game sends - at the bots'
// 30 a second a knife's run covers 8 units a command, and abo's runners left the lip between two of them unjumped
// (Death Race) A runner that gave up on getting into an area for a reason that isn't the way there: frozen by a crate, held by
// its own waits (a lane's queue, a wall of death crates, a gate), or a runner's body in front of it. That's no bad area: the
// stock mark (x20 for 30 s) priced toronto's maze top lane - the only way through it on freeze crates - above a 6000 death wall,
// and runners queued at its mouth took the wall and stood there in the lane's mouth (K28)
bool LsDrGaveUpNotBad(CCSBot *bot, const Vector &goal)
{
	using namespace LsDr;
	if (!LsDraceOn() || !bot || bot->m_iTeam != CT)
		return false;
	int idx = bot->entindex();
	const Runner &r = s_run[idx];
	float now = gpGlobals->time;
	if (bot->pev->maxspeed < 100.0f || now - LsDraceHeldAt(idx) < 3.0f || now - r.laneHeldAt < 3.0f || now - r.clearLastAt < 3.0f || now < r.holdUntil + 2.0f)
		return true;
	Vector2D fwd = (goal - bot->pev->origin).Make2D();
	if (!fwd.IsLengthGreaterThan(1.0f))
		return false;
	fwd = fwd.Normalize();
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (!p || p == bot || !p->IsAlive())
			continue;
		Vector2D rel = (p->pev->origin - bot->pev->origin).Make2D();
		float d = rel.Length();
		if (d < 1.0f || d > 60.0f || Q_fabs(p->pev->origin.z - bot->pev->origin.z) > 48.0f)
			continue;
		if (DotProduct(rel / d, fwd) > 0.3f)
			return true;
	}
	return false;
}

// (Death Race, the round summary) what a runner stands still for on purpose now: frozen by a crate, held by one of its waits
// (named by LsDraceHeld), a wall of death crates it waits to see opened, a lane's queue, a shut gate - or null. The summary splits
// standing still into waiting (this, and the wait went on) and stuck (none of these, or a wait still standing at the round's end)
const char *LsDrWaitWhy(CCSBot *bot)
{
	using namespace LsDr;
	if (!LsDraceOn() || !bot || bot->m_iTeam != CT)
		return nullptr;
	int idx = bot->entindex();
	const Runner &r = s_run[idx];
	float now = gpGlobals->time;
	if (bot->pev->maxspeed < 100.0f)
		return "frozen";
	// (a named hold within 2.5 s: a hop's turn or a door's wait is set on the think it applies, and a think or two between without it -
	// the path tick taking the runner a step - read as no reason; seaside's and toronto's "hop turn" queues went to real stuck so, S6/T26)
	if (now - LsDraceHeldAt(idx) < 2.5f)
		return LsDraceHeldWhy(idx);
	if (now - r.clearLastAt < 3.0f)
		return "wall";
	if (now - r.laneHeldAt < 3.0f)
		return "lane";
	// (not gateWait or holdUntil by themselves: gateWait stays set while the runner does other things - toronto's runner backing and
	// forth on an acid pad for 282 s read as waiting at a gate, N1 - and holdUntil is every landing's settle; a real hold names itself)
	if (r.done)
		return "done";
	return nullptr;
}

// (Death Race) a drop armed and where it comes down - the waits line: a runner held at a drop's lip with the runners it would land
// among waiting below is in their queue
bool LsDrArmedDrop(int idx, Vector *land)
{
	using namespace LsDr;
	if (!LsDraceOn() || idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Runner &r = s_run[idx];
	CBasePlayer *p = UTIL_PlayerByIndex(idx);
	if (!r.gapArmed || r.climb || !p || r.landing.z > p->pev->origin.z - HalfHumanHeight - 40.0f)
		return false;
	*land = r.landing;
	return true;
}

float LsDrTouchFloorShare(const CNavArea *A)
{
	return LsDr::DraceTouchFloorShare(A);
}

bool LsDrWaterLane(CCSBot *bot)
{
	using namespace LsDr;
	if (!LsDraceOn() || !bot || bot->m_iTeam != CT)
		return false;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Runner &r = s_run[idx];
	if (r.sqLink < 0 || size_t(r.sqLink) >= s_squeezes.size() || gpGlobals->time - r.armedAt > 0.5f)
		return false;
	const Squeeze &q = s_squeezes[r.sqLink];
	return (q.swim || q.dive) && (bot->pev->waterlevel >= 1 || !(bot->pev->flags & FL_ONGROUND));
}

bool LsDrSwimming(int idx)
{
	using namespace LsDr;
	return LsDraceOn() && idx >= 1 && idx <= MAX_CLIENTS && gpGlobals->time - s_run[idx].swimAimAt < 0.3f;
}

bool LsDrFast(CBasePlayer *bot)
{
	using namespace LsDr;
	if (!LsDraceOn() || !bot->IsBot() || !bot->IsAlive() || bot->m_iTeam != CT)
		return false;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Runner &r = s_run[idx];
	float now = gpGlobals->time;
	if (now < r.surfUntil && (r.surfTest >= 1 || r.surfLoop))
		return true;	// (ls_dr surftest, and a surf climb: a command a frame, as a person's game sends)
	if (r.godLeap >= 0 && !(bot->pev->flags & FL_ONGROUND) && now - r.godLeapAt < 3.0f)
		return true;	// (a leap's flight: steered each frame, as a person's game sends)
	// (a tight lane between death crates - a few units of room: steered each frame - at 30 commands a second a runner drifted 4 off calle's
	// start-field lane and touched crate #10 there, a death in nearly every run, b137)
	if (r.sqLink >= 0 && size_t(r.sqLink) < s_squeezes.size() && now - r.armedAt < 0.4f && s_squeezes[r.sqLink].room < 8.0f && !s_squeezes[r.sqLink].swim && Dr3Off(65536)
		&& now >= r.holdUntil)
		return true;
	// (a slime jump, or a paced hop - toronto's pads: at 30 commands a second a hop's run covers 6 units a command, and the
	// window for a landing in the middle of the next pad went by between two of them)
	if (!r.gapArmed || r.tele || !(r.slimeJump || r.hopSpeed > 0.0f))
		return false;
	if (!(bot->pev->flags & FL_ONGROUND))
		return now - r.jumpedAt < 0.25f;	// (the tuck, straight after)
	if (now - r.armedAt > 0.35f)
		return false;
	float toEdge = r.edge - DotProduct(bot->pev->origin.Make2D(), r.gapDir);
	return toEdge < 60.0f && toEdge > -24.0f;
}

// (Death Race) A slime jump pressed this command while the lip is still ahead: the command split in two - up to the lip without the
// key, then the jump - as a person's game sends commands at its own frame rate, not the server's. At the bench's 30-40 server frames
// a second a frame carries a runner 8 units, and abo's runners left the ground 5-20 short of the hull's lip and came down 1-6 short
// of the far floor in the slime (X6). Returns the first part's msec, or 0 for no split
int LsDrJumpSplit(CBasePlayer *bot, unsigned short buttons, int msec)
{
	using namespace LsDr;
	if (!(buttons & IN_JUMP) || msec < 2 || !LsDraceOn() || !bot->IsBot() || !bot->IsAlive() || bot->m_iTeam != CT || !(bot->pev->flags & FL_ONGROUND))
		return 0;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return 0;
	const Runner &r = s_run[idx];
	if (!r.gapArmed || !r.slimeJump || r.climb || r.tele || (bot->pev->oldbuttons & IN_JUMP))
		return 0;
	float along = DotProduct(bot->pev->velocity.Make2D(), r.gapDir);
	float toGo = r.edge - DotProduct(bot->pev->origin.Make2D(), r.gapDir) - r.slimeEarly - 1.0f;
	if (along < 60.0f || toGo <= 0.5f)
		return 0;
	int m = int(toGo / along * 1000.0f);
	return m >= 1 && m < msec ? m : 0;
}

void LsDrStage(CBasePlayer *bot, int stage, float forward, float side)
{
	if (!LsDraceOn() || !bot || stage < 0 || stage > 7)
		return;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	LsDr::s_run[idx].stF[stage] = forward;
	LsDr::s_run[idx].stS[stage] = side;
}

void LsDrCmdSent(CBasePlayer *bot, float yaw, float forward, float side, unsigned short buttons, int msec)
{
	if (!LsDraceOn() || !bot)
		return;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	LsDr::Runner &r = LsDr::s_run[idx];
	if (cv_bot_ls_drcmd.string[0] && bot->IsBot() && bot->m_iTeam == CT && bot->IsAlive())
		static_cast<CCSBot *>(bot)->LsDrCmdWatch(yaw, forward, side, buttons, msec);
	r.cmdYaw = yaw;
	r.cmdFwd = forward;
	r.cmdSide = side;
	r.cmdBtn = buttons;
	r.cmdMsec = msec;
	r.cmdAt = gpGlobals->time;
}

void LsDrDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (LsZe9Mode())
	{
		Z9LsDrDrive(bot, forward, strafe, buttons);
		return;
	}
	if (LsDraceOn() && LsRideBusy(bot))
		return;	// (a ride's moves: LsRideDrive)
	// (tests: why a runner is ducked - trace 2)
	if (cv_bot_ls_trace.value > 1.0f && LsDraceOn() && bot->IsBot() && bot->m_iTeam == CT && (*buttons & IN_DUCK))
	{
		static float s_duckNoteAt[MAX_CLIENTS + 1];
		int ix = bot->entindex();
		if (ix >= 1 && ix <= MAX_CLIENTS && gpGlobals->time - s_duckNoteAt[ix] > 1.0f)
		{
			s_duckNoteAt[ix] = gpGlobals->time;
			const LsDr::Runner &rr = LsDr::s_run[ix];
			char note[128];
			Q_snprintf(note, sizeof(note), "drace: ducked (duckUntil %d, crouching %d, crouch-walk %d, area crouch %d)", int(gpGlobals->time < rr.duckUntil),
				int(static_cast<CCSBot *>(bot)->IsCrouching()), 0,
				static_cast<CCSBot *>(bot)->GetLastKnownArea() ? int(static_cast<CCSBot *>(bot)->GetLastKnownArea()->GetAttributes() & NAV_CROUCH) : -1);
			static_cast<CCSBot *>(bot)->LsTraceNote(note);
		}
	}
	if (cv_bot_ls_trace.value > 2.0f && bot->entindex() >= 1 && bot->entindex() <= MAX_CLIENTS)
	{
		LsDr::s_run[bot->entindex()].kIn[0] = *forward;
		LsDr::s_run[bot->entindex()].kIn[1] = *strafe;
	}
	LsDrDriveKeys(bot, forward, strafe, buttons);
	if (cv_bot_ls_trace.value > 2.0f && bot->entindex() >= 1 && bot->entindex() <= MAX_CLIENTS)
	{
		LsDr::s_run[bot->entindex()].kDK[0] = *forward;
		LsDr::s_run[bot->entindex()].kDK[1] = *strafe;
	}
	// (Death Race: no jump toward a death crate close ahead that isn't an armed jump's own - a jump can't be steered off it in the
	// air: jailbreak_b2's runners jumped at the uzi crate by its lift's doorway and came down on the death crate past it, three
	// leaders in three runs)
	if (LsDraceOn() && bot->m_iTeam == CT && (*buttons & IN_JUMP) && (bot->pev->flags & FL_ONGROUND))
	{
		bool LsDrHurdleOn(int idx);
		const Runner &rj = s_run[bot->entindex()];
		float t = gpGlobals->time;
		bool own = (rj.gapArmed && t - rj.armedAt < 0.4f) || LsDrHurdleOn(bot->entindex()) || t < rj.slimeArmedUntil || t - rj.climbJumpAt < 0.15f;
		Vector2D v = bot->pev->velocity.Make2D();
		if (!own && v.IsLengthGreaterThan(60.0f))
		{
			Vector2D dir = v.Normalize();
			float feet = bot->pev->origin.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
			bool near = false;
			for (float a = 16.0f; a <= 96.0f && !near; a += 16.0f)
				near = LsDraceNearDeath(Vector(bot->pev->origin.x + dir.x * a, bot->pev->origin.y + dir.y * a, feet), 2.0f);
			if (near)
				*buttons &= ~IN_JUMP;
		}
	}
	// (Death Race: on a conveyor, the keys lean against its push - where it means to go, less the belt's carry, as a person walks a belt:
	// seaside's beach belt by -500 1450 carries 80 north-west toward its drop into the sea; runners on the course across it were held at
	// the edge by the guard or carried over it, two real stucks and three deaths in W3; drtest3 134217728 off)
	if (LsDraceOn() && !Dr3Off(134217728) && bot->m_iTeam == CT && bot->IsBot() && bot->IsAlive() && (bot->pev->flags & FL_ONGROUND)
		&& bot->pev->groundentity && !FNullEnt(bot->pev->groundentity) && FClassnameIs(VARS(bot->pev->groundentity), "func_conveyor"))
	{
		Vector2D base = bot->pev->basevelocity.Make2D();
		if (base.IsLengthGreaterThan(10.0f))
		{
			float yaw = bot->pev->v_angle.y * float(M_PI / 180.0), c = cosf(yaw), sn = sinf(yaw);
			Vector2D w(*forward * c + *strafe * sn, *forward * sn - *strafe * c);
			Vector2D w2 = w - base;
			float cap = Q_max(1.0f, bot->pev->maxspeed), l = w2.Length();
			if (l > cap)
				w2 = w2 * (cap / l);
			*forward = w2.x * c + w2.y * sn;
			*strafe = w2.x * sn - w2.y * c;
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
			if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
			if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		}
	}
	LsDrEdgeGuard(bot, forward, strafe, buttons);
	if (cv_bot_ls_trace.value > 2.0f && bot->entindex() >= 1 && bot->entindex() <= MAX_CLIENTS)
	{
		LsDr::s_run[bot->entindex()].kEG[0] = *forward;
		LsDr::s_run[bot->entindex()].kEG[1] = *strafe;
	}
	int idx = bot->entindex();
	if (idx >= 1 && idx <= MAX_CLIENTS)
	{
		LsDr::Runner &r = LsDr::s_run[idx];
		r.keyFwd = *forward;
		r.keySide = *strafe;
		r.keyBtn = *buttons;
		r.keyAt = gpGlobals->time;
		// (bot_ls_drframes: this frame in the trace, inside the box)
		float x0, y0, x1, y1;
		if (cv_bot_ls_drframes.string[0] && cv_bot_ls_trace.value > 0.0f && bot->IsBot() && bot->IsAlive() && bot->m_iTeam == CT
			&& sscanf(cv_bot_ls_drframes.string, "%f %f %f %f", &x0, &y0, &x1, &y1) == 4
			&& bot->pev->origin.x >= x0 && bot->pev->origin.x <= x1 && bot->pev->origin.y >= y0 && bot->pev->origin.y <= y1)
		{
			float now = gpGlobals->time;
			const Vector &o = bot->pev->origin;
			float toEdge = r.gapArmed ? r.edge - DotProduct(o.Make2D(), r.gapDir) : 0.0f;
			char path[160];
			static_cast<CCSBot *>(bot)->LsDrPathBrief(path, sizeof(path));
			char line[480];
			Q_snprintf(line, sizeof(line), "#fr,%.3f,%d,%.1f,%.1f,%.1f,%.0f,%.0f,%d,%.0f,%.0f,%d,%d,%.0f,%.1f,%.0f,%.0f,%d,%d,%d,%d,%d,%d,%s,%.2f,%s",
				now, idx, o.x, o.y, o.z, bot->pev->velocity.x, bot->pev->velocity.y, (bot->pev->flags & FL_ONGROUND) ? 1 : 0,
				*forward, *strafe, int(*buttons), r.gapArmed ? 1 : 0, r.hopSpeed, toEdge, r.landing.x, r.landing.y,
				now < r.holdUntil ? 1 : 0, now < r.brakeUntil ? 1 : 0, now < r.chainUntil ? 1 : 0, now < r.backUntil ? 1 : 0,
				r.guardHeldAt == now ? 1 : 0, static_cast<CCSBot *>(bot)->LsStuck() ? 1 : 0, r.goalBy, now - r.pathTickAt, path);
			LsTraceLine(line);
		}
	}
}

static void LsDrDriveKeys(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!bot->IsBot() || !bot->IsAlive())
		return;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	Runner &r = s_run[idx];
	float now = gpGlobals->time;
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	if (now < r.duckUntil && bot->m_iTeam == CT)
		*buttons |= IN_DUCK;
	// (Death Race: swimming a lane among death crates - the keys from the velocity it wants (toward its aim at the lane's pace) less the
	// one it has, in the view's own frame: in water the forward key pushes the way the eyes point, and turning at a corner the eyes come
	// round late - toronto's swimmer at its pool's turn sped from 31 to 123 on along the old way, 70 past the corner into a crate (M3).
	// Strafing too, it brakes a drift to the side whichever way it faces)
	if (LsDraceOn() && bot->m_iTeam == CT && bot->pev->waterlevel >= 2 && now - r.swimAimAt < 0.3f && r.tele && !LsDrDiving(idx))
	{
		Vector2D to = (r.swimAim - bot->pev->origin).Make2D();
		float dist = to.Length();
		float pace = Q_min(r.hopSpeed > 0.0f ? r.hopSpeed : 100.0f, dist * 3.0f + 20.0f);
		Vector2D want = dist > 1.0f ? to / dist * pace : Vector2D(0, 0);
		Vector2D err = want - bot->pev->velocity.Make2D();
		float el = err.Length();
		Vector2D wish = el > 1.0f ? err / el * Q_min(250.0f, el * 2.5f) : Vector2D(0, 0);
		float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
		float c = cosf(yaw), sn = sinf(yaw);
		*forward = wish.x * c + wish.y * sn;
		*strafe = wish.x * sn - wish.y * c;
	}
	// (Death Race: a dive to a hole in a pool's floor - over the hole at the depth it swims, then straight down it: the keys from the velocity
	// it wants less the one it has, in the view's own frame (in water the forward key goes the way the eyes point, down too), no jump key.
	// "No keys, a body sinks" sank at 60 at best: the stock walk's keys held it level, the swim-up's jump key held it at the surface, and
	// abo's divers circled over their hole for minutes, X15's 32 real stucks of 38)
	if (LsDraceOn() && bot->m_iTeam == CT && bot->pev->waterlevel >= 1 && LsDrDiving(idx) && r.sqLink >= 0 && size_t(r.sqLink) < s_squeezes.size()
		&& s_squeezes[r.sqLink].pts.size() >= 4)
	{
		const Squeeze &q = s_squeezes[r.sqLink];
		Vector o = bot->pev->origin;
		Vector2D off = (q.pts[2] - o).Make2D();
		float d = off.Length();
		Vector want(0, 0, 0);
		if (d > 10.0f)
		{
			// (across to over it at the depth it's at - a little under the surface on the way, not up into the air)
			float pace = Q_min(120.0f, d * 2.5f + 20.0f);
			want = Vector(off.x / d * pace, off.y / d * pace, d < 48.0f ? -60.0f : (bot->pev->waterlevel < 3 ? -30.0f : 0.0f));
		}
		else
			want = Vector(off.x * 3.0f, off.y * 3.0f, -180.0f);	// (over it: down, held on its middle)
		Vector err = want - bot->pev->velocity;
		Vector fw, rt, up;
		UTIL_MakeVectorsPrivate(bot->pev->v_angle, fw, rt, up);
		float fm = DotProduct(err, fw) * 2.5f, sm = DotProduct(err, rt) * 2.5f;
		*forward = Q_max(-250.0f, Q_min(250.0f, fm));
		*strafe = Q_max(-250.0f, Q_min(250.0f, sm));
		*buttons &= ~(IN_JUMP | IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_DUCK);
		if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
		if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
	}
	// (Death Race: rounding a hole in the nav - the leg to the spot was found floor for the body's box all along: the keys straight along it,
	// not the stock walk's or its stuck wiggle's. Wiggling, the keys pointed over the pit, the edge guard held them, and toronto's runner at its
	// big room's column corner stood there with a queue behind it for minutes, N1/N2; no stuck jump there either)
	if (LsDraceOn() && ground && bot->m_iTeam == CT && !r.gapArmed && r.holeFound && now - r.holeAt < 0.5f && now - r.goalByAt < 0.3f
		&& !Q_strcmp(r.goalBy, "round the hole") && bot->pev->waterlevel < 2 && now >= r.holdUntil && now >= r.brakeUntil)
	{
		Vector2D to = (r.holeSteer - bot->pev->origin).Make2D();
		float dist = to.Length();
		// (head on with a mate rounding a hole the other way in a strip one body wide - toronto's pool bank, N5: the later one of the two
		// gives way, its path made again after a moment, instead of both pushing for minutes)
		if (dist > 2.0f)
		{
			Vector2D u = to / dist;
			for (int c = 1; c <= gpGlobals->maxClients; c++)
			{
				CBasePlayer *o = UTIL_PlayerByIndex(c);
				if (!o || o == bot || !o->IsAlive() || o->m_iTeam != CT || c < 1 || c > MAX_CLIENTS)
					continue;
				Vector2D rel = (o->pev->origin - bot->pev->origin).Make2D();
				float dl = rel.Length();
				if (dl > 44.0f || dl < 1.0f || DotProduct(rel / dl, u) < 0.7f || Q_fabs(o->pev->origin.z - bot->pev->origin.z) > 40.0f)
					continue;
				const Runner &ro = s_run[c];
				bool oppose = ro.holeFound && now - ro.holeAt < 0.5f && DotProduct((ro.holeSteer - o->pev->origin).Make2D(), u) < 0.0f;
				if (!oppose || bot->pev->velocity.Make2D().IsLengthGreaterThan(20.0f))
					continue;
				if (r.slowSince < 0.0f || now - r.slowSince > 30.0f)
					r.slowSince = now;
				if (now - r.slowSince > 1.5f && idx > c)
				{
					// (backs out the way it came for a moment, then goes on)
					r.holeFound = false;
					r.holeAt = -9.0f;
					r.slowSince = -9.0f;
					r.holdUntil = now + 1.2f;
					r.holdLook = r.holeSteer;
					r.stepTo = bot->pev->origin - Vector(u.x, u.y, 0.0f) * 64.0f;
					r.stepUntil = now + 1.2f;
					static_cast<CCSBot *>(bot)->LsTraceNote("drace: head on rounding a hole - backs out");
					dist = 0.0f;
				}
				break;
			}
		}
		if (dist > 2.0f)
		{
			// (a walk's pace by the hole, slower the last bit: it turns at the spot onto the next leg)
			float pace = Q_min(200.0f, 90.0f + dist * 2.0f);
			Vector2D wish = to / dist * pace;
			float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
			float c = cosf(yaw), sn = sinf(yaw);
			*forward = wish.x * c + wish.y * sn;
			*strafe = wish.x * sn - wish.y * c;
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK);
			if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
			if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		}
	}
	// (Death Race: on a small takeoff block, walking to the spot in line behind the takeoff - the keys straight there, as round a hole: the
	// stock walk's steering on toronto's pad 213 went at the pad's edge and was held there, four runners on the pad for good, N6)
	if (LsDraceOn() && ground && bot->m_iTeam == CT && !r.gapArmed && now - r.lineSpotAt < 0.3f && bot->pev->waterlevel < 2 && now >= r.holdUntil && now >= r.brakeUntil)
	{
		Vector2D to = (r.lineSpot - bot->pev->origin).Make2D();
		float dist = to.Length();
		if (dist > 2.0f)
		{
			float pace = Q_min(150.0f, 50.0f + dist * 3.0f);
			Vector2D wish = to / dist * pace;
			float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
			float c = cosf(yaw), sn = sinf(yaw);
			*forward = wish.x * c + wish.y * sn;
			*strafe = wish.x * sn - wish.y * c;
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK);
			if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
			if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		}
	}
	if (bot->pev->movetype == MOVETYPE_FLY)
		r.ladderOffAt = now;
	// (Death Race: a godmode leap's run - the push the world's way, the eyes on the crate; its own jump and duck kept)
	// (in the air on a leap: its push worked out afresh each command from where it is and how it moves - set at a think, a tenth of
	// a second stale, the turn overshot and calle's leapers came down short on the crates, b121)
	if (LsDraceOn() && !ground && r.godLeap >= 0 && size_t(r.godLeap) < s_godLeaps.size() && now < r.leapCtlUntil && now - r.godLeapAt < 3.0f)
	{
		const GodLeap &G = s_godLeaps[r.godLeap];
		if (G.drop || LsDraceGodLeft(bot) <= 0.5f)
		{
			r.leapDir = GodLeapAirWish(G, bot->pev->origin, bot->pev->velocity, (bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f) * (g_psv_gravity ? g_psv_gravity->value : 800.0f));
			r.leapDirUntil = now + 0.1f;
		}
	}
	if (LsDraceOn() && now < r.leapDirUntil && now < r.leapCtlUntil && (ground || r.godLeap >= 0))
	{
		if (r.leapHold && r.leapDir.IsLengthLessThan(0.1f))
			*buttons &= ~IN_JUMP;
		float yw = bot->pev->v_angle.y * float(M_PI / 180.0), c = cosf(yw), sn = sinf(yw);
		float wx = r.leapDir.x * 250.0f, wy = r.leapDir.y * 250.0f;
		*forward = wx * c + wy * sn;
		*strafe = wx * sn - wy * c;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
		if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
		if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
	}
	// (Death Race: a surf climb - the push held into the ramp, the world's way, whatever the eyes do; nothing else)
	if (LsDraceOn() && now < r.surfUntil)
	{
		if (r.surfTest >= 2)
		{
			// (the test's person: the view along the slope's level line (the push 90 degrees to its left), swayed by the mouse)
			float sway = r.surfSway * sinf((now - r.surfAt) * 2.0f * float(M_PI));
			float py = atan2f(r.surfDir.y, r.surfDir.x) * float(180.0 / M_PI);
			bot->pev->v_angle.y = py - 90.0f + sway;
			bot->pev->v_angle.x = 0.0f;
		}
		float yw = bot->pev->v_angle.y * float(M_PI / 180.0), c = cosf(yw), sn = sinf(yw);
		float wx = r.surfDir.x * 250.0f, wy = r.surfDir.y * 250.0f;
		// (closed loop, a command every frame: up the slope's fall line, turned against the drift along its level line and back toward
		// the ramp's middle - a held push a degree off slides sideways off a 60-wide ramp in a second or two; a person climbs it with small
		// constant corrections. The try's own error (surfErr) and a slow wobble by skill: a top runner's are a fraction of a degree, a
		// weak one's drift it off the side and it slides back for another go)
		if (r.surfLoop && r.surfTest != 1 && r.surfTest != 2)
		{
			Vector2D up = r.surfDir, lat(-up.y, up.x);
			Vector2D v2 = bot->pev->velocity.Make2D();
			float vl = DotProduct(v2, lat), off = DotProduct(bot->pev->origin.Make2D() - r.surfRef, lat);
			float sk = static_cast<CCSBot *>(bot)->LsSkill();
			float wob = (0.15f + 2.5f * (1.0f - sk) * (1.0f - sk)) * sinf((now - r.surfAt) * 2.0f * float(M_PI) * 0.6f + r.surfPhase);
			float th = r.surfErr + wob - r.surfGain * (0.5f * vl + 0.12f * off);
			th = Q_max(-20.0f, Q_min(20.0f, th)) * float(M_PI / 180.0);
			Vector2D w = up * cosf(th) + lat * sinf(th);
			wx = w.x * 250.0f;
			wy = w.y * 250.0f;
		}
		if (r.surfTest >= 2 && r.surfTest != 3)
		{
			// (the strafe key alone, the push swaying with the view)
			wx = -sn * 250.0f;
			wy = c * 250.0f;
		}
		*forward = wx * c + wy * sn;
		*strafe = wx * sn - wy * c;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK);
		if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
		if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		// (a closed-loop try starts with a hop onto the ramp: from standing at its foot the push only slid the runner sideways along the
		// floor, never onto the slope - a third of the tries on badday's ramps, b142)
		if (r.surfLoop && r.surfTest != 1 && r.surfTest != 2 && ground && now - r.surfAt < 0.6f)
			*buttons |= IN_JUMP;
		if (cv_bot_ls_trace.value > 0.0f && now - r.surfNoteAt >= 0.25f)
		{
			r.surfNoteAt = now;
			CONSOLE_ECHO("ls_dr surf #%d: %.2f s left, at %.0f %.0f %.1f vel %.0f %.0f %.0f %s\n", idx, r.surfUntil - now, bot->pev->origin.x, bot->pev->origin.y,
				bot->pev->origin.z, bot->pev->velocity.x, bot->pev->velocity.y, bot->pev->velocity.z, ground ? "ground" : "air");
		}
		return;
	}
	// (Death Race: a jump key from anything but this code's own jumps - the stock look-ahead, a stuck wiggle - let go of where the
	// way it goes comes down on a hurting floor or into slime: toronto's runners on a pad's lip took it into the acid)
	// (in the air too: a key pressed just before landing jumps as the feet touch - toronto's runner came down on its bank's edge at 174
	// and the stock jump went with it into the acid, N3)
	if (LsDraceOn() && bot->m_iTeam == CT && (*buttons & IN_JUMP) && now - r.jumpedAt > 0.1f && now - r.lowClimbAt > 0.1f && bot->pev->movetype != MOVETYPE_FLY && bot->pev->waterlevel < 2 && now >= r.leapCtlUntil)
	{
		float yw = bot->pev->v_angle.y * float(M_PI / 180.0);
		// (the way it moves, the way it faces, and all round it close by: a jump on the spot at a lip drifts - toronto's runners
		// held at its pit's edge hopped there and one hop went over)
		Vector2D dirs[10] = { bot->pev->velocity.Make2D(), Vector2D(cosf(yw), sinf(yw)), Vector2D(1, 0), Vector2D(-1, 0), Vector2D(0, 1), Vector2D(0, -1),
			Vector2D(0.707f, 0.707f), Vector2D(-0.707f, 0.707f), Vector2D(0.707f, -0.707f), Vector2D(-0.707f, -0.707f) };
		float feet = bot->pev->origin.z - HalfHumanHeight;
		bool bad = false;
		for (int k = 0; k < 10 && !bad; k++)
		{
			if (!dirs[k].IsLengthGreaterThan(0.5f))
				continue;
			Vector2D v = dirs[k].Normalize();
			for (float a = 24.0f; a <= (k < 2 ? 120.0f : 32.0f) && !bad; a += (k < 2 ? 24.0f : 8.0f))
			{
				TraceResult tr;
				Vector q(bot->pev->origin.x + v.x * a, bot->pev->origin.y + v.y * a, feet + 8.0f);
				UTIL_TraceLine(q, q - Vector(0, 0, 1000.0f), ignore_monsters, bot->edict(), &tr);
				if (tr.fStartSolid || tr.vecEndPos.z >= feet - StepHeight)
					continue;
				int w = LsDraceWater(Vector(tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z + 2.0f));
				// (or a drop a fall from would kill - toronto's big room's pit, 700 down)
				if (tr.flFraction >= 1.0f || DeadlyAt(s_hurts, tr.vecEndPos) || w == CONTENTS_SLIME || w == CONTENTS_LAVA || feet - tr.vecEndPos.z > 400.0f)
					bad = true;
			}
		}
		if (bad)
		{
			*buttons &= ~IN_JUMP;
			if (cv_bot_ls_trace.value > 0.0f && now - r.edgeNoteAt > 1.0f)
			{
				r.edgeNoteAt = now;
				static_cast<CCSBot *>(bot)->LsTraceNote("drace: a jump toward a hurting floor let go");
			}
		}
	}
	// (down from a hop: on a small block - a hole within a short step ahead - it stops on it, as people do, rather than
	// running on off its far side; the next hop goes from there. Temple's broken strip: runners hopped the first hole
	// onto the block between, ran on and fell into the second)
	if (ground && r.wasAir && now - r.jumpedAt < 1.5f && bot->m_iTeam == CT && cv_bot_ls_trace.value > 0.0f)
	{
		char note[96];
		Q_snprintf(note, sizeof(note), "deathrun: down at %.0f %.0f %.0f, %.0f u/s", bot->pev->origin.x, bot->pev->origin.y, bot->pev->origin.z, bot->pev->velocity.Make2D().Length());
		static_cast<CCSBot *>(bot)->LsTraceNote(note);
	}
	// (stopped by a block in the way a jump gets onto - starwars' channel has rocks 20-48 high across it past the laser, the nav reads
	// their sides as slopes, and runners pressed into them till the slime came up: jumped, feet tucked for the high ones, as people
	// do; drtest 2048 off)
	// (Death Race: a hop armed across a hump it stands at the foot of - not moving, the hop "slow" at its face: the block jump up onto the hump
	// first. calle's -472 corridor has two 44 steps up and two down in a body-wide passage, its link a hop from the first step to the far
	// floor: runners stood at the second step's face the round long, P165n, b165)
	bool hopAtFace = LsDraceOn() && r.gapArmed && !r.tele && !r.slimeJump && !r.hurdle && !r.climb && r.godLeap < 0
		&& bot->pev->velocity.Make2D().IsLengthLessThan(20.0f) && r.landing.z < bot->pev->origin.z - HalfHumanHeight + StepHeight;
	if (!DrOff(2048) && ground && bot->m_iTeam == CT && (!r.gapArmed || hopAtFace) && now - r.lowClimbAt > 0.8f && now - r.jumpedAt > 0.8f)
	{
		float yw = bot->pev->v_angle.y * float(M_PI / 180.0), c = cosf(yw), sn = sinf(yw);
		Vector2D wish(*forward * c + *strafe * sn, *forward * sn - *strafe * c);
		float wl = wish.Length();
		if (wl > 100.0f && bot->pev->velocity.Make2D().Length() < 60.0f)
		{
			if (r.slowSince < 0.0f)
				r.slowSince = now;
			if (now - r.slowSince > 0.3f)
			{
				Vector o = bot->pev->origin;
				float feet = o.z - HalfHumanHeight;
				// (the way it's pushing, and - Death Race - the way to the path's next point up a step or more: a runner slides
				// along a face toward the path's look-ahead with the point it must climb to straight across the face - jailbreak_b2's
				// staircase stringer, pushed along the round long)
				Vector2D dirs[4];
				int nd = 0;
				dirs[nd++] = wish / wl;
				if (LsDraceOn())
				{
					CCSBot *cb = static_cast<CCSBot *>(bot);
					for (int k = cb->LsPathIndex(); k < cb->LsPathLength() && k <= cb->LsPathIndex() + 2 && nd < 4; k++)
					{
						Vector pp = cb->LsPathPos(k);
						Vector2D dd = (pp - o).Make2D();
						float dl = dd.Length();
						if (dl > 4.0f && dl < 140.0f && pp.z - feet > StepHeight && pp.z - feet <= 60.0f)
							dirs[nd++] = dd / dl;
					}
				}
				for (int di = 0; di < nd; di++)
				{
				Vector2D u = dirs[di];
				TraceResult tb;
				UTIL_TraceHull(o, Vector(o.x + u.x * 20.0f, o.y + u.y * 20.0f, o.z), ignore_monsters, human_hull, bot->edict(), &tb);
				if (cv_bot_ls_trace.value > 1.0f && LsDraceOn())
				{
					static float s_blockNoteAt[MAX_CLIENTS + 1];
					int bi = bot->entindex();
					if (bi >= 1 && bi <= MAX_CLIENTS && now - s_blockNoteAt[bi] > 1.0f)
					{
						s_blockNoteAt[bi] = now;
						char note[128];
						Q_snprintf(note, sizeof(note), "drace: block check, wish %.0f %.0f, ahead frac %.2f start %d", u.x, u.y, tb.flFraction, int(tb.fStartSolid));
						static_cast<CCSBot *>(bot)->LsTraceNote(note);
					}
				}
				if (tb.flFraction < 1.0f && !tb.fStartSolid)
				{
					for (float a : { 24.0f, 36.0f })
					{
						float z;
						Vector n;
						Vector q(o.x + u.x * a, o.y + u.y * a, feet + 64.0f);
						if (UTIL_PointContents(q) == CONTENTS_SOLID || !GroundBelow(q, 64.0f, &z, &n) || n.z < 0.7f)
							continue;
						// (Death Race: where a body comes to rest there, not a point's floor - jailbreak_b2's staircase has its stringer
						// a step below the treads beside it, and a body landing on the one rests on the other)
						if (LsDraceOn())
						{
							TraceResult hd;
							UTIL_TraceHull(Vector(q.x, q.y, feet + 64.0f + 19.0f), Vector(q.x, q.y, z + 19.0f), ignore_monsters, head_hull, bot->edict(), &hd);
							if (!hd.fStartSolid && hd.flFraction < 1.0f)
								z = hd.vecEndPos.z - 19.0f;
						}
						float up = z - feet;
						if (cv_bot_ls_trace.value > 1.0f && LsDraceOn())
						{
							char note[128];
							Q_snprintf(note, sizeof(note), "drace: block at %.0f %.0f, up %.0f", q.x, q.y, up);
							static_cast<CCSBot *>(bot)->LsTraceNote(note);
						}
						if (up < StepHeight + 1.0f || up > 60.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
							continue;
						// (Death Race: a top a body stands on - floor about as high a hull's half out every way from where it lands, not a rail:
						// calle's plank has a 6-wide rail along it over the crate field, and runners jumped up onto it and fell off its far side, b144)
						if (LsDraceOn())
						{
							int fl = 0;
							static const float pr[4][2] = { { 10, 0 }, { -10, 0 }, { 0, 10 }, { 0, -10 } };
							for (const auto &pp : pr)
							{
								float z2;
								Vector n2;
								Vector q2(q.x + pp[0], q.y + pp[1], z + 8.0f);
								if (GroundBelow(q2, 14.0f, &z2, &n2) && Q_fabs(z2 - z) < 6.0f)
									fl++;
							}
							if (fl < 3)
								continue;
						}
						TraceResult tr;
						Vector top(q.x, q.y, z + 18.0f + 1.0f);
						UTIL_TraceHull(top, top, ignore_monsters, head_hull, bot->edict(), &tr);
						if (tr.fStartSolid || tr.fAllSolid)
						{
							// (a unit or two higher where the floor's uneven under the hull)
							top.z += 3.0f;
							UTIL_TraceHull(top, top, ignore_monsters, head_hull, bot->edict(), &tr);
							if (!LsDraceOn() || tr.fStartSolid || tr.fAllSolid)
								continue;
						}
						*buttons |= IN_JUMP;
						if (up > 40.0f)
							r.duckUntil = now + 0.7f;
						r.lowClimbAt = now;
						r.slowSince = -9.0f;
						if (LsDraceOn())
						{
							r.blockDir = u;
							r.blockUntil = now + 0.6f;
						}
						if (cv_bot_ls_trace.value > 0.0f)
						{
							char note[128];
							Q_snprintf(note, sizeof(note), "deathrun: jump onto a block %.0f up at %.0f %.0f", up, q.x, q.y);
							static_cast<CCSBot *>(bot)->LsTraceNote(note);
						}
						break;
					}
				}
				if (now - r.lowClimbAt < 0.01f)
					break;	// (jumped)
				}
			}
		}
		else
			r.slowSince = -9.0f;
	}
	// (Death Race: a jump up onto a ledge the path climbs - pressed once, on the ground)
	if (LsDraceOn() && now - r.climbJumpAt < 0.12f && ground && bot->m_iTeam == CT)
		*buttons |= IN_JUMP;
	// (Death Race: through a jump onto a block, the way onto it held)
	if (LsDraceOn() && now < r.blockUntil && bot->m_iTeam == CT)
	{
		float yw = bot->pev->v_angle.y * float(M_PI / 180.0), c = cosf(yw), sn = sinf(yw);
		float wx = r.blockDir.x * 250.0f, wy = r.blockDir.y * 250.0f;
		*forward = wx * c + wy * sn;
		*strafe = wx * sn - wy * c;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
		if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
		if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
	}
	edict_t *gEnt = bot->pev->groundentity;
	bool movingFloor = gEnt && !FNullEnt(gEnt) && gEnt != INDEXENT(0) && (VARS(gEnt)->avelocity.Length() > 1.0f || VARS(gEnt)->velocity.Length() > 1.0f);
	if (!DrOff(1) && ground && r.wasAir && r.hopTaken > 0.0f && now - r.jumpedAt < 1.5f && bot->m_iTeam == CT && !movingFloor)
	{
		Vector2D v = bot->pev->velocity.Make2D();
		float sp = v.Length();
		if (sp > 40.0f)
		{
			Vector2D u = v / sp;
			for (float a : { 24.0f, 48.0f })
			{
				float z;
				Vector n;
				Vector q(bot->pev->origin.x + u.x * a, bot->pev->origin.y + u.y * a, bot->pev->origin.z);
				if (!GroundBelow(q, 80.0f, &z, &n) || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
				{
					// (unless the pace it came down with carries it over the next hole the same way - a block between two holes, as a
					// person runs it: hop, land, hop again without stopping. temple's strip after the terrorist breaks it: 68 hole, 44
					// block, 92 hole - runners braked on the block, couldn't get a run for the 92 and hopped into it; drtest2 32768 off)
					if (!Dr2Off(32768) && sp >= 80.0f)
					{
						Vector feet(bot->pev->origin.x, bot->pev->origin.y, bot->pev->origin.z - HalfHumanHeight);
						Vector land, ln;
						s_jumpSpeed = Q_min(sp, 245.0f);
						bool ok = GapJumpVec(feet, u, false, &land, &ln, false);
						s_jumpSpeed = 0.0f;
						if (ok && !DeadlyAt(s_hurts, land) && DotProduct((land - bot->pev->origin).Make2D(), u) > 48.0f)
						{
							r.chainUntil = now + 0.6f;
							r.chainLand = land;
							r.chainDir = u;
							break;
						}
					}
					r.brakeUntil = now + 0.4f;
					// (Death Race: and a moment's settle on it before the next hop - toronto's pads)
					if (LsDraceOn())
						r.holdUntil = Q_max(r.holdUntil, now + 0.35f);
					break;
				}
			}
		}
	}
	// (the chained hop: on at full pace to the block's lip, and up)
	if (ground && now < r.chainUntil && bot->m_iTeam == CT && !Dr2Off(32768))
	{
		Vector2D u = r.chainDir;
		float z;
		Vector n;
		Vector q(bot->pev->origin.x + u.x * 20.0f, bot->pev->origin.y + u.y * 20.0f, bot->pev->origin.z);
		bool lip = !GroundBelow(q, HalfHumanHeight + StepHeight + 8.0f, &z, &n) || DeadlyAt(s_hurts, Vector(q.x, q.y, z));
		float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
		float c = cosf(yaw), sn = sinf(yaw);
		*forward = 250.0f * (u.x * c + u.y * sn);
		*strafe = 250.0f * (u.x * sn - u.y * c);
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
		if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
		if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		if (lip)
		{
			CCSBot *me = static_cast<CCSBot *>(bot);
			if (!me->Jump(MUST_JUMP))
				*buttons |= IN_JUMP;
			r.jumpedAt = now;
			r.hopTaken = 0.0f;
			r.chainUntil = 0.0f;
			if (cv_bot_ls_trace.value > 0.0f)
			{
				char note[128];
				Q_snprintf(note, sizeof(note), "deathrun: hops on from %.0f %.0f at %.0f for %.0f %.0f", bot->pev->origin.x, bot->pev->origin.y,
					float(bot->pev->velocity.Length2D()), r.chainLand.x, r.chainLand.y);
				me->LsTraceNote(note);
			}
		}
		r.wasAir = false;
		return;
	}
	// (told to wait - a shut door, a trap, a floor not there yet - while still sliding: braked short of the floor's end, not
	// carried off it. deathrun_death's upholo pillar is 64 deep: down on it at 150 from a full jump (no landing brake: that's
	// for paced hops), waiting for the terrorist's upholo1 to sink back, runners slid off its far side into the lava - 50 of
	// 134 deaths in a 7-minute run, one spot; drtest2 32 off)
	if (!Dr2Off(32) && ground && bot->m_iTeam == CT && now < r.holdUntil && !movingFloor)
	{
		Vector2D v = bot->pev->velocity.Make2D();
		float sp = v.Length();
		if (sp > 40.0f)
		{
			Vector2D u = v / sp;
			float stopIn = 16.0f + sp * sp / 1600.0f;
			for (float a = 8.0f; a <= stopIn + 8.0f; a += 8.0f)
			{
				float z;
				Vector n;
				Vector q(bot->pev->origin.x + u.x * a, bot->pev->origin.y + u.y * a, bot->pev->origin.z);
				if (!GroundBelow(q, 80.0f, &z, &n) || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
				{
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.25f);
					break;
				}
			}
		}
	}
	if (ground && r.wasAir)
	{
		r.landedAt = now;
		// (down from a jump: its path's next look straight away - on a small pillar the next jump is due within a few frames,
		// and the tenth of a second to the next full think ran jigsaw2's runners off its far side)
		if (bot->m_iTeam == CT && now - r.jumpedAt < 1.5f)
			static_cast<CCSBot *>(bot)->LsThinkSoon();
	}
	if (ground && r.wasAir)
		r.hopTaken = 0.0f;	// (once per hop, on its own landing: not every landing after)
	// (Death Race: off a slime jump's lip without the jump - what the drive saw, to tell why)
	if (!ground && !r.wasAir && r.slimeJump && r.gapArmed && now - r.jumpedAt > 0.5f && bot->m_iTeam == CT && cv_bot_ls_trace.value > 0.0f
		&& bot->pev->movetype != MOVETYPE_FLY)
	{
		char note[160];
		Q_snprintf(note, sizeof(note), "drace: off the slime lip unjumped, %.0f past the edge, %.0f u/s along, armed %.2f s ago, early %.0f",
			DotProduct(bot->pev->origin.Make2D(), r.gapDir) - r.edge, DotProduct(bot->pev->velocity.Make2D(), r.gapDir), now - r.armedAt, r.slimeEarly);
		static_cast<CCSBot *>(bot)->LsTraceNote(note);
	}
	// (and off it after the press: how long the press took to take - to tell a press the game didn't take)
	if (!ground && !r.wasAir && r.slimeJump && now - r.jumpedAt <= 0.5f && bot->m_iTeam == CT && cv_bot_ls_trace.value > 0.0f)
	{
		char note[160];
		Q_snprintf(note, sizeof(note), "drace: off the slime lip %.0f ms after the press, %.0f past the edge, %.0f u/s along, up %.0f",
			(now - r.jumpedAt) * 1000.0f, DotProduct(bot->pev->origin.Make2D(), r.gapDir) - r.edge, DotProduct(bot->pev->velocity.Make2D(), r.gapDir), bot->pev->velocity.z);
		static_cast<CCSBot *>(bot)->LsTraceNote(note);
	}
	if (ground && r.wasAir)
		r.slimeJump = false;
	r.wasAir = !ground;
	// (a gap's jump refused at the lip and no room for a run-up: stood at the edge - the keys off - not walked on over it)
	if (ground && now < r.edgeHoldUntil && now >= r.brakeUntil && now >= r.backUntil && bot->m_iTeam == CT && !LsDraceOn())
	{
		*forward = *strafe = 0.0f;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP);
		return;
	}
	if (ground && now < r.brakeUntil && bot->m_iTeam == CT)
	{
		Vector2D v = bot->pev->velocity.Make2D();
		float sp = v.Length();
		if (sp < 25.0f)
			r.brakeUntil = 0.0f;
		else
		{
			// (the keys against the way it's sliding)
			Vector2D w = -(v / sp);
			float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
			float c = cosf(yaw), sn = sinf(yaw);
			*forward = 250.0f * (w.x * c + w.y * sn);
			*strafe = 250.0f * (w.x * sn - w.y * c);
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP);
			if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
			if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
			return;
		}
	}
	// (the body kept off a deadly hurt standing up off the floor - a laser across a corridor - as a person edges past it:
	// the path's corner points sat at an area's edge right beside starwars' 100-damage laser, and runners brushed it)
	if (ground && bot->m_iTeam == CT && !r.gapArmed && !DrOff(1024))
	{
		float feet = bot->pev->origin.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
		Vector2D v = bot->pev->velocity.Make2D();
		Vector2D ahead = bot->pev->origin.Make2D() + v * 0.15f;
		Vector2D away(0, 0);
		for (const Box &b : s_hurts)
		{
			if (b.lo.z < feet - 2.0f || b.hi.z <= feet + StepHeight || b.lo.z > feet + HumanHeight)
				continue;
			float cx = Q_max(b.lo.x, Q_min(ahead.x, b.hi.x)), cy = Q_max(b.lo.y, Q_min(ahead.y, b.hi.y));
			Vector2D off(ahead.x - cx, ahead.y - cy);
			float dl = off.Length();
			if (dl < 22.0f && dl > 0.01f)
				away = away + off / dl * (22.0f - dl);
		}
		if (away.IsLengthGreaterThan(0.5f))
		{
			Vector2D a = away.Normalize();
			float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
			float c = cosf(yaw), sn = sinf(yaw);
			// (sideways off it, keeping the way it was going along the hurt's face)
			Vector2D along = v.IsLengthGreaterThan(1.0f) ? v.Normalize() : Vector2D(c, sn);
			along = along - a * DotProduct(along, a);
			Vector2D wish = a + along;
			float wl = wish.Length();
			if (wl > 0.01f)
				wish = wish / wl;
			*forward = 250.0f * (wish.x * c + wish.y * sn);
			*strafe = 250.0f * (wish.x * sn - wish.y * c);
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
			if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
			if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
		}
	}
	// (Death Race: along a drop's edge - no floor a body's width to one side, or a death crate down there, floor to the other - kept off it,
	// as a person keeps off an edge: the guard looks along the way it moves, not to the side. Toronto's start ramp runs along its side over
	// the pocket below, runners turning onto it at 250 cut the corner and fell in (1-3 a round, M15-N3); runners walking its start walkway's
	// edge drifted off it sideways onto the death crates 64 below, held "at an edge" ahead of them (track B's X105, crates #36-44).
	// Not in a lane, a jump, round a hole: their own lines)
	if (LsDraceOn() && ground && bot->m_iTeam == CT && !r.gapArmed && r.sqLink < 0 && !(r.holeFound && now - r.holeAt < 0.5f) && now >= r.brakeUntil
		&& bot->pev->waterlevel < 2 && now - r.jumpedAt > 0.5f && now >= r.sacrificeUntil)
	{
		Vector2D v = bot->pev->velocity.Make2D();
		float sp = v.Length();
		float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
		float c = cosf(yaw), sn = sinf(yaw);
		float wx = *forward * c + *strafe * sn, wy = *forward * sn - *strafe * c;
		Vector2D mv = sp > 20.0f ? v / sp : Vector2D(wx, wy);
		if (sp > 20.0f && mv.IsLengthGreaterThan(0.5f))
		{
			mv = mv.Normalize();
			Vector2D side(-mv.y, mv.x);
			Vector2D base = bot->pev->origin.Make2D() + mv * (sp * 0.12f);
			float feetZ = bot->pev->origin.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
			auto dropAt = [&](const Vector2D &p) -> bool {
				float z;
				Vector n;
				Vector q(p.x, p.y, feetZ + HalfHumanHeight);
				if (UTIL_PointContents(q) == CONTENTS_SOLID)
					return false;	// (a wall, not a drop)
				// (water down there is no drop: a safe landing, and the swim lanes go in from the bank - nudged off toronto's pool bank, runners
				// queued for its lanes went round and met head on along the bank's edge, N5)
				for (float dz = 8.0f; dz <= 104.0f; dz += 24.0f)
					if (UTIL_PointContents(Vector(p.x, p.y, feetZ - dz)) == CONTENTS_WATER)
						return false;
				// (no floor within a step and a bit under the feet: a drop - the pocket by the ramp, the crate tops 64 under the walkway)
				return !GroundBelow(q, HalfHumanHeight + StepHeight + 4.0f, &z, &n);
			};
			bool dl = dropAt(base + side * 26.0f), dr = dropAt(base - side * 26.0f);
			if (dl != dr)
			{
				Vector2D push = dl ? -side : side;
				if (!dropAt(base + push * 44.0f))
				{
					// (the part of the keys toward the edge goes, and a nudge away - more at a run)
					float toward = -(wx * push.x + wy * push.y);
					if (toward > 0.0f)
					{
						wx += toward * push.x;
						wy += toward * push.y;
					}
					float nudge = sp > 150.0f ? 110.0f : 60.0f;
					wx += nudge * push.x;
					wy += nudge * push.y;
					float wl = sqrtf(wx * wx + wy * wy);
					if (wl > 250.0f)
					{
						wx *= 250.0f / wl;
						wy *= 250.0f / wl;
					}
					*forward = wx * c + wy * sn;
					*strafe = wx * sn - wy * c;
					*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
					if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
					if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
				}
			}
		}
	}
	if (!r.gapArmed || (!LsDrJumps() && !s_drTest))
		return;
	if (LsAirJumping(idx) && !s_drTest)
		return;	// (a strafe jump's keys: cs_bot_ls_airmove.cpp)
	CCSBot *me = static_cast<CCSBot *>(bot);
	// (only while the path keeps arming it, or in the air on the jump; not in a fight)
	bool fresh = now - r.armedAt < 0.35f || (!ground && now - r.jumpedAt < 1.5f);
	if (!fresh || (bot->m_iTeam != CT && !s_drTest) || me->IsAttacking() || me->IsOnLadder())
	{
		r.gapArmed = false;
		r.slimeJump = false;
		return;
	}
	Vector2D o = bot->pev->origin.Make2D();
	Vector2D wish;
	if (r.tele)
	{
		// (Death Race: held - waiting its turn in a lane, at a hole - nothing of the lane's: the hold's still keys stand. A command a frame
		// (b137) ran this between thinks and walked held runners on into the one ahead: simple's and calle's lanes jammed whole rounds, b152)
		if (LsDraceOn() && now < r.holdUntil && ground)
			return;
		// (Death Race, a tight lane: back onto its line a little ahead of where it is on it, worked out each command - not at the point the
		// last think set, a tenth of a second stale; b137)
		if (LsDraceOn() && Dr3Off(65536) && r.sqLink >= 0 && size_t(r.sqLink) < s_squeezes.size() && !s_squeezes[r.sqLink].swim && s_squeezes[r.sqLink].room < 8.0f
			&& r.sqAt > 0 && r.sqAt < int(s_squeezes[r.sqLink].pts.size()) && now >= r.sqMissUntil && now - r.armedAt < 0.4f)
		{
			const Squeeze &q = s_squeezes[r.sqLink];
			Vector2D a2 = q.pts[r.sqAt - 1].Make2D(), ab = q.pts[r.sqAt].Make2D() - a2;
			float len = ab.Length();
			if (len > 1.0f)
			{
				Vector2D dir = ab / len;
				float proj = DotProduct(o - a2, dir);
				Vector2D t = a2 + dir * Q_min(len, Q_max(0.0f, proj) + 10.0f);
				// (at the segment's end already: along the next one)
				if (proj >= len - 2.0f && r.sqAt + 1 < int(q.pts.size()))
				{
					Vector2D b2 = q.pts[r.sqAt].Make2D(), bc = q.pts[r.sqAt + 1].Make2D() - b2;
					float l2 = bc.Length();
					if (l2 > 1.0f)
						t = b2 + bc / l2 * Q_min(l2, Q_max(0.0f, DotProduct(o - b2, bc / l2)) + 10.0f);
				}
				r.landing = Vector(t.x, t.y, r.landing.z);
			}
		}
		// (into the teleport: straight at its middle, no jump)
		wish = r.landing.Make2D() - o;
		float len = wish.Length();
		if (len < 4.0f)
			return;
		wish = wish / len;
	}
	else if (ground && LsDraceOn() && !r.slimeJump && !r.climb && !r.hurdle && r.hopSpeed <= 0.0f
		&& r.landing.z < bot->pev->origin.z - HalfHumanHeight - 60.0f && r.landing.z > bot->pev->origin.z - HalfHumanHeight - 210.0f
		&& (r.landing.Make2D() - o).IsLengthLessThan(28.0f) && r.gapDir.IsLengthGreaterThan(0.5f)
		&& !LsDraceNearDeath(r.landing + Vector(r.gapDir.x, r.gapDir.y, 0.0f) * 40.0f, 24.0f) && !DeadlyAt(s_hurts, r.landing))
	{
		// (Death Race: a drop whose landing is right under the lip it stands on - nothing to jump across: walked off, on out the way the
		// link goes. calle's drop from #99 to its -472 level (204, no fall damage) had its landing a unit from the runners, the hop read
		// "slow" and six stood at the lip the round long, b164)
		wish = r.gapDir;
		// (off the side where the floor really ends over the landing: the link's way can run along the lip)
		{
			float feetZ = bot->pev->origin.z - HalfHumanHeight;
			Vector2D toL = r.landing.Make2D() - o;
			float best = -2.0f;
			for (int k = 0; k < 16; k++)
			{
				float an = float(k) * float(M_PI) / 8.0f;
				Vector2D d(cosf(an), sinf(an));
				Vector q(o.x + d.x * 28.0f, o.y + d.y * 28.0f, bot->pev->origin.z);
				float gz, gz2;
				Vector gn;
				if (GroundBelow(q, HalfHumanHeight + StepHeight + 24.0f, &gz, &gn) && gz > feetZ - StepHeight - 24.0f)
					continue;	// (floor still here that way)
				if (!GroundBelow(q, 260.0f, &gz2, &gn) || Q_fabs(gz2 - r.landing.z) > 32.0f || LsDraceNearDeath(Vector(q.x, q.y, gz2), 20.0f))
					continue;
				float sc = toL.IsLengthGreaterThan(4.0f) ? DotProduct(d, toL.Normalize()) : DotProduct(d, r.gapDir);
				if (sc > best)
				{
					best = sc;
					wish = d;
				}
			}
		}
	}
	else if (ground)
	{
		float toEdge = r.edge - DotProduct(o, r.gapDir);
		float speed = DotProduct(bot->pev->velocity.Make2D(), r.gapDir);
		// (Death Race: a jump whose run carried it past its landing onto death crates - slowed to the pace that lands it there, b129)
		if (LsDraceOn() && now < r.capUntil && !r.slimeJump && !r.climb && !r.hurdle && (r.landing - r.capLand).Make2D().IsLengthLessThan(80.0f) && Q_fabs(r.landing.z - r.capLand.z) < 24.0f)
			r.hopSpeed = r.hopSpeed > 0.0f ? Q_min(r.hopSpeed, r.capPace) : r.capPace;
		if (cv_bot_ls_trace.value >= 2.0f && LsDraceOn() && r.hopSpeed > 0.0f && !r.slimeJump && !r.tele && toEdge < 80.0f)
			CONSOLE_ECHO("ls_drace hop %d: t %.2f edge %.1f along %.0f pace %.0f back %.2f brake %.2f hold %.2f fresh %.2f landed %.2f\n", idx, now, toEdge, speed, r.hopSpeed,
				Q_max(0.0f, r.backUntil - now), Q_max(0.0f, r.brakeUntil - now), Q_max(0.0f, r.holdUntil - now), now - r.armedAt, now - r.landedAt);
		// (a slime jump short of its pace near the lip: kept off it - the edge guard stands aside for an armed jump, and abo's
		// runners crept off the lip at 46 into the slime; backed off, for a run at it)
		// (Death Race: past the nav area's edge with floor still under it, the edge is the floor's real lip - toronto's start bank
		// runs on 22 past its area beside the first pad; runners there were "past the edge", out of the jump's window, and walked
		// off the lip into the acid)
		// (and the jump's way is from where it is to the landing - toronto's runners came at its first pad from the floor beside
		// the link's own takeoff, steered straight for the landing across the way the link points, never in its window, and ran
		// off the bank: the way, the lip along it and the pace along it all from here)
		if (LsDraceOn() && !r.slimeJump && !r.climb && !r.tele && !r.hurdle && LsDraceWater(r.landing + Vector(0, 0, 8.0f)) != CONTENTS_WATER)
		{
			Vector2D dl = r.landing.Make2D() - o;
			float dll = dl.Length();
			if (dll > 24.0f)
			{
				Vector2D d = dl / dll;
				float feetZ = bot->pev->origin.z - HalfHumanHeight;
				float a = 0.0f;
				// (the lip a standing body has: floor under the hull, not under its middle - toronto's pads are round, a runner
				// landed on one's back stands with its middle over the acid, and the point under it read "at the lip, too slow": it
				// backed up for a run, had no floor behind, and stood there the round out, 7 of 10 runners)
				for (; a <= 96.0f && a < dll; a += 4.0f)
				{
					Vector q(o.x + d.x * a, o.y + d.y * a, bot->pev->origin.z);
					if (!HullFloorAt(q, feetZ, StepHeight + 2.0f))
						break;
				}
				r.gapDir = d;
				r.edge = DotProduct(o, d) + a;
				toEdge = a;
				speed = DotProduct(bot->pev->velocity.Make2D(), d);
			}
		}
		// (Death Race: slowed - a freeze crate's 50 for two seconds, toronto's fourth pad is one - near a jump it can't make at
		// that pace: stands still till it wears off, not "stalled at the gap" into going for it at 40 and into the acid)
		if (LsDraceOn() && !r.tele && !r.climb && toEdge < 60.0f && bot->pev->maxspeed < 100.0f)
		{
			r.stallSince = now;
			r.goForItUntil = 0.0f;
			r.backUntil = 0.0f;
			*forward = *strafe = 0.0f;
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP);
			return;
		}
		// (Death Race: a duck-jump over death crates approached as a person does, b160 - too slow near the takeoff for a flight that clears
		// them: back off the way it came to a run-up 72 behind the takeoff (till floor or a mate behind stops it), then a straight run in at
		// full pace with no brake before the takeoff, the flight judged from there a command at a time. calle's deck: runners stood at the
		// takeoff at 0 u/s, the back-off of 0.45 s got them nowhere against the queue, and they crept on into crate #90; drtest2 524288 off)
		bool hurRun = false;
		if (LsDraceOn() && r.hurdle && (!r.wallHop || Dr3Off(1048576)) && !r.tele && !r.climb && Dr3Off(524288) && now - r.jumpedAt > 0.8f)
		{
			if (now < r.hurBackUntil)
			{
				bool stop = toEdge >= 72.0f;
				Vector behind(o.x - r.gapDir.x * 28.0f, o.y - r.gapDir.y * 28.0f, bot->pev->origin.z);
				TraceResult tb;
				UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
				if (tb.fStartSolid || tb.flFraction >= 1.0f)
					stop = true;
				for (int c = 1; c <= gpGlobals->maxClients && !stop; c++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(c);
					if (!p || p == bot || !p->IsAlive() || p->m_iTeam != bot->m_iTeam)
						continue;
					Vector2D rel = p->pev->origin.Make2D() - o;
					float al = DotProduct(rel, r.gapDir);
					if (al < 0.0f && al > -44.0f && Q_fabs(rel.x * r.gapDir.y - rel.y * r.gapDir.x) < 34.0f && Q_fabs(p->pev->origin.z - bot->pev->origin.z) < 48.0f)
						stop = true;
				}
				if (stop)
				{
					r.hurBackUntil = 0.0f;
					r.hurInUntil = now + 1.5f;
				}
				else
				{
					wish = -r.gapDir;
					r.backUntil = r.brakeUntil = 0.0f;
					hurRun = true;
				}
			}
			else if (now >= r.hurInUntil && toEdge < 40.0f && toEdge > -30.0f && speed < 150.0f && !DraceHurdleFlies(bot, r))
			{
				r.hurBackUntil = now + 1.6f;
				r.backUntil = r.brakeUntil = 0.0f;
				wish = -r.gapDir;
				hurRun = true;
				if (cv_bot_ls_trace.value > 0.0f)
					me->LsTraceNote(UTIL_VarArgs("drace: backs off for a run at the duck-jump, %.0f u/s along, %.0f to the takeoff", speed, toEdge));
			}
			// (the run in: straight at the takeoff, no brake for want of pace before it)
			if (!hurRun && now < r.hurInUntil && toEdge > 4.0f)
				r.brakeUntil = 0.0f;
			if (hurRun)
			{
				float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
				float c = cosf(yaw), sn = sinf(yaw);
				float wx = wish.x * 250.0f, wy = wish.y * 250.0f;
				*forward = wx * c + wy * sn;
				*strafe = wx * sn - wy * c;
				*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK);
				if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
				if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
				return;
			}
		}
		if ((r.slimeJump || (LsDraceOn() && !r.tele && !r.hurdle)) && !r.climb && toEdge < 14.0f && toEdge > -2.0f
			&& speed < (r.slimeJump ? (r.hopSpeed > 249.5f ? r.hopSpeed * 0.96f : 244.0f) - 30.0f : r.hopSpeed > 0.0f ? 0.55f * r.hopSpeed : 140.0f)
			&& now - r.jumpedAt > 0.8f
			// (not while it's coming back in off a run-up: on toronto's small pads the run-up's end is short of the lip by less
			// than it takes to get up to pace, and it backed off again, and again, the round out)
			&& !(speed > 15.0f && now - r.backSetAt < 1.5f && now >= r.backUntil))
		{
			r.backUntil = Q_max(r.backUntil, now + 0.35f);
			r.backFrom = o;
			r.backSetAt = now;
		}
		// (past the nav area's edge with floor still under it and ahead: the floor's real lip is the edge - from there it goes on
		// to the lip and jumps at the pace that gap takes, not backing up for a run at the area's edge it's already past. temple's
		// first gap: its area ends 35 short of the real lip; runners who came onto it slowly stood past that edge wanting a full
		// run, never in the takeoff window - the spawn conveyor crept them over, or the edge guard held them for the round. OPT-IN,
		// drtest2 4096: on it cost deathrun_death 30 points through its opening, temple no better)
		// (no headway at a gap for a few seconds - held at its edge, backing into the runners behind, waiting for a pace it can't
		// get - and it goes for it, as a person would: on to the floor's real lip and jumps with what run-up there is, sometimes
		// falling. temple's first gap held runners at its edge for whole rounds; drtest2 16384 off)
		if (!Dr2Off(16384) && r.hopSpeed <= 0.0f && !r.climb)
		{
			if (r.stallPatience <= 0.0f)
				r.stallPatience = RANDOM_FLOAT(3.0f, 6.5f) + 2.0f * (1.0f - me->LsAggro());
			bool fresh2 = now - r.stallSeen < 0.5f && now >= r.holdUntil;
			r.stallSeen = now;
			if (!fresh2 || r.stallSince < 0.0f || (o - r.stallAt).IsLengthGreaterThan(24.0f) || (r.landing - r.stallLand).IsLengthGreaterThan(48.0f) || now < r.goForItUntil)
			{
				r.stallSince = now;
				r.stallAt = o;
				r.stallLand = r.landing;
			}
			else if (now - r.stallSince > r.stallPatience && !(LsDraceOn() && (now - r.crateWayAt < 3.0f || r.hurdle)))	// (not onto death crates; a duck-jump's never gone for blind, b149)
			{
				r.goForItUntil = now + 2.5f;
				r.stallSince = now;
				r.backUntil = 0.0f;
				if (cv_bot_ls_trace.value > 0.0f)
				{
					char note[128];
					Q_snprintf(note, sizeof(note), "deathrun: goes for it at %.0f %.0f after %.1f s at the gap", o.x, o.y, r.stallPatience);
					me->LsTraceNote(note);
				}
			}
		}
		bool goForIt = now < r.goForItUntil;
		bool pastArea = false;
		bool landRefused = false;	// (Death Race: the hop judged by its landing and not taken)
		// (only onto a floor that stays put - world or a still brush, not a turning pillar or a train: deathrun_death's start
		// jumps onto its turning pillars want the area's edge and the full run, 82% -> 53% through its opening with the lip)
		auto stillFloor = [&](const Vector &at) -> bool {
			float gz;
			Vector gn;
			edict_t *hit = nullptr;
			if (!GroundBelow(Vector(at.x, at.y, at.z + 24.0f), 64.0f, &gz, &gn, &hit))
				return false;
			return !hit || FNullEnt(hit) || hit == INDEXENT(0) || (VARS(hit)->avelocity.Length() < 1.0f && VARS(hit)->velocity.Length() < 1.0f
				&& !FClassnameIs(VARS(hit), "func_rotating") && !FClassnameIs(VARS(hit), "func_train") && !FClassnameIs(VARS(hit), "func_tracktrain"));
		};
		if ((((toEdge < -2.0f || now < r.lipRunUntil) && Dr2Off(4096)) || goForIt) && !r.climb && r.hopSpeed <= 0.0f && stillFloor(r.landing) && stillFloor(bot->pev->origin - Vector(0, 0, HalfHumanHeight)))
		{
			float feetZ = bot->pev->origin.z - HalfHumanHeight;
			for (float a = 0.0f; a <= 64.0f; a += 4.0f)
			{
				float gz;
				Vector gn;
				Vector q(o.x + r.gapDir.x * a, o.y + r.gapDir.y * a, bot->pev->origin.z);
				if (!GroundBelow(q, HalfHumanHeight + StepHeight, &gz, &gn) || gz < feetZ - StepHeight || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
				{
					if (a > 0.0f)
					{
						pastArea = true;
						r.edge = DotProduct(o, r.gapDir) + a;
						toEdge = a;
					}
					break;
				}
			}
		}
		// (Death Race's paced hops: backed off far enough for the run - toronto's runners backed off 40, came at the pad's edge
		// at 140-150 and were short of the next pad, again and again)
		if (LsDraceOn() && r.hopSpeed > 0.0f && !r.slimeJump && now >= r.backUntil && now - r.backSetAt < 1.5f && toEdge < 70.0f && toEdge > -24.0f
			&& DotProduct(bot->pev->velocity.Make2D(), r.gapDir) < -20.0f)
		{
			Vector behind(bot->pev->origin.x - r.gapDir.x * 48.0f, bot->pev->origin.y - r.gapDir.y * 48.0f, bot->pev->origin.z);
			TraceResult tb;
			UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
			if (!tb.fStartSolid && tb.flFraction < 1.0f)
				r.backUntil = now + 0.05f;
		}
		// (Death Race: backing up only while there's floor a stop's length behind - toronto's runners backed off a pad's back edge)
		if (LsDraceOn() && now < r.backUntil && !r.slimeJump)
		{
			float bsp = Q_max(0.0f, -DotProduct(bot->pev->velocity.Make2D(), r.gapDir));
			float need = 20.0f + bsp * bsp / 1600.0f;
			Vector behind(bot->pev->origin.x - r.gapDir.x * need, bot->pev->origin.y - r.gapDir.y * need, bot->pev->origin.z);
			TraceResult tb;
			UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
			if (tb.fStartSolid || tb.flFraction >= 1.0f)
			{
				r.backUntil = 0.0f;
				if (bsp > 25.0f)
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.2f);
			}
		}
		if (now < r.backUntil)
		{
			wish = -r.gapDir;
			// (backing up for a run-up only onto floor: off a narrow catwalk the jump crosses from its side, the run-up
			// went off the back edge - ze_blackmesa_cave's humans fell from the catwalks by its heli pad)
			Vector behind(bot->pev->origin.x - r.gapDir.x * 28.0f, bot->pev->origin.y - r.gapDir.y * 28.0f, bot->pev->origin.z);
			TraceResult tb;
			UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
			// (and deathrun's small blocks: backing off one for a run-up is backing into the hole behind it)
			// (in deathrun too now: deathrun_death's runners past crusher 2 backed off the small pillar #1274 in the lava room for a
			// run-up and fell; drtest2 8 off)
			if ((LsZeOn() || !Dr2Off(8)) && (tb.fStartSolid || tb.flFraction >= 1.0f))
				r.backUntil = 0.0f;
		}
		else
		{
			// (straight at the landing, once on its line: the old line-up - square to the link's compass way, backed off to - cost
			// deathrun_death half its finishes while that way was wrong for its start; squaring onto the real line is below)
			wish = (r.landing.Make2D() - o);
			float len = wish.Length();
			wish = len > 1.0f ? wish / len : r.gapDir;
			// (Death Race: off a long lip onto a wide floor, straight out from where it is - the jump's line moved over to the runner, when
			// the floor straight ahead at the landing's height is as good a landing: no death crate, no hurt, floor past it too. seaside's
			// ledge at 416 2400-2600 drops 126 onto the beach; a runner that came to the lip 54 north of the line ran at the landing on a
			// slant along the lip, its jump judged "in something" (the wall south), backed off and came again, 10 s and more, W1; drtest3
			// 16777216 off)
			bool straightOut = false;
			if (LsDraceOn() && !Dr3Off(16777216) && !r.climb && !r.slimeJump && !r.hurdle && r.sqLink < 0 && !r.tele)
			{
				Vector2D rel = o - r.landing.Make2D();
				float lat = rel.x * r.gapDir.y - rel.y * r.gapDir.x, alongL = DotProduct(r.landing.Make2D() - o, r.gapDir);
				if (Q_fabs(lat) > 8.0f && Q_fabs(lat) < 96.0f && alongL > 16.0f)
				{
					bool wide = true;
					for (float extra : { 0.0f, 40.0f })
					{
						Vector2D q = o + r.gapDir * (alongL + extra);
						float gz;
						Vector gn;
						wide = wide && GroundBelow(Vector(q.x, q.y, r.landing.z + 24.0f), 48.0f, &gz, &gn) && gn.z >= 0.7f && Q_fabs(gz - r.landing.z) < StepHeight
							&& !DeadlyAt(s_hurts, Vector(q.x, q.y, gz)) && !LsDraceNearDeath(Vector(q.x, q.y, gz), 48.0f);
						Vector2D ql = r.landing.Make2D() + r.gapDir * extra;
						wide = wide && GroundBelow(Vector(ql.x, ql.y, r.landing.z + 24.0f), 48.0f, &gz, &gn) && Q_fabs(gz - r.landing.z) < StepHeight && !DeadlyAt(s_hurts, Vector(ql.x, ql.y, gz));
					}
					// (and floor all the way across from the line to there at the landing's height: the same floor, not a ledge beside it)
					for (float t = 0.0f; t <= 1.0f && wide; t += 0.125f)
					{
						Vector2D q = r.landing.Make2D() + (o + r.gapDir * alongL - r.landing.Make2D()) * t;
						float gz;
						Vector gn;
						wide = GroundBelow(Vector(q.x, q.y, r.landing.z + 24.0f), 48.0f, &gz, &gn) && Q_fabs(gz - r.landing.z) < StepHeight && !DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
					}
					if (wide)
					{
						wish = r.gapDir;
						straightOut = true;
					}
				}
			}
			// (onto the jump's own line while there's room before the edge, as a person squares up: come in on a slant from a
			// wide floor - deathrun_death's start, its spawn far off to the side of the narrow takeoff strip - the speed along
			// the jump fell short of the pace, the runner held off at the strip's edge and ran on off the floor beyond it, or
			// the path's own jump took it off on the slant. Only onto floor: the point steered for must have ground)
			{
				Vector2D rel = o - r.landing.Make2D();
				float lat = rel.x * r.gapDir.y - rel.y * r.gapDir.x;
				float toEdgeNow = r.edge - DotProduct(o, r.gapDir);
				// (an edge jump's line to within 3: deathrun_death's jump past resting crusher 2 has a hand's width either side, and
				// runners 5 units off it took off into the crusher's corner; drtest2 16 off)
				if (Q_fabs(lat) > (r.tightLine ? 3.0f : 16.0f) && toEdgeNow > (r.tightLine ? 8.0f : 24.0f) && !r.climb && !straightOut)
				{
					float ahead = DotProduct(o, r.gapDir) + Q_min(48.0f, Q_max(r.tightLine ? 4.0f : 0.0f, toEdgeNow - 16.0f));
					Vector2D onLine = r.landing.Make2D() + r.gapDir * (ahead - DotProduct(r.landing.Make2D(), r.gapDir));
					float gz;
					Vector gn;
					if (GroundBelow(Vector(onLine.x, onLine.y, bot->pev->origin.z), 80.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(onLine.x, onLine.y, gz)))
					{
						wish = onLine - o;
						float wl = wish.Length();
						wish = wl > 1.0f ? wish / wl : r.gapDir;
					}
				}
			}
			// (takes off as late as the jump needs: a long one - stepping stones near a running jump's
			// limit - from the very edge; a short one may go early, with room to spare)
			float pace = r.hopSpeed > 0.0f ? r.hopSpeed : 250.0f;
			float need = DotProduct(r.landing.Make2D(), r.gapDir) - r.edge;
			float slack = 0.66f * pace - need;
			float early = Q_min(14.0f + 0.06f * Q_max(0.0f, speed), Q_max(3.0f, 0.5f * slack));
			if (r.climb)
				early = 6.0f;	// (up onto a ledge: from its foot, or the jump meets the wall on the way up)
			// (Death Race's slime jump at a speed crate's pace: a frame carries it 5-10 units - the window from 3 short to 20
			// past went by between two frames and it ran off abo's lip into the slime, armed and unjumped)
			if (r.hopSpeed > 249.5f)
				early = Q_max(early, Q_max(0.0f, speed) * Q_max(0.01f, gpGlobals->frametime) * 1.5f + 2.0f);
			// (a slime jump's edge is the hull's own lip, the last spot it stands on: pressed within a command's travel short of
			// it - a command a frame near the lip, as a person's game sends (LsDrFast) - plus this attempt's misjudgment, if any)
			if (r.slimeJump && !r.climb)
				early = Q_max(0.0f, speed) * (LsDrFast(bot) ? Q_max(0.01f, gpGlobals->frametime) * 1.2f : float(g_flBotCommandInterval)) + 0.5f + r.slimeEarly;
			// (Death Race's paced hops: judged by where they land (DraceHopLands) from anywhere near the edge - a frame at a time)
			else if (LsDraceOn() && r.hopSpeed > 0.0f && !r.climb && LsDrFast(bot))
				early = Q_max(early, 10.0f);
			// (not twice off one takeoff - but down from the last jump, the next goes as soon as it's due: jigsaw2's first pillar
			// is 58 across, the runner lands on it at a run and is off its far side before 0.8 s from the last jump are up)
			if (toEdge < early && toEdge > -20.0f && (now - r.jumpedAt > 0.8f || r.landedAt > r.jumpedAt))
			{
				// (a full jump wants a run at it; a hop its own pace, give or take)
				// (a full jump: fast enough for the gap it is - air time about two thirds of a second - not always a full run;
				// a short gap off a narrow catwalk has no room for the run)
				// (fast enough for the gap it is, in every mode: a short one from a standing start at its very edge wants a step
				// or two of run, not a full run from 40 units back - temple's runners, crowded at the edge of its first gap,
				// couldn't back up for one, stood "stuck" and the stuck jump dropped them in)
				float shortNeed = Q_max(120.0f, Q_min(200.0f, Q_max(0.0f, need + toEdge) / 0.6f));
				float needSpeed = LsZeOn() ? shortNeed : 200.0f;
				// (a full jump: at least the pace that carries the body over the far floor's real lip, from where it is - the flat 200
				// fell short of a long one: deathrun_death's jump from the upholo pillar (64 deep) to upholo1 is 150 lip to lip, and of
				// the runners taking it at 200-221 most met upholo1's face and fell; at 238+ every one landed. Air time from the jump's
				// arc down to the landing's height; the body 8 over the lip (its box half on it); at most 242, flat-out; drtest2 64 off)
				float lipNeed = 0.0f;
				if (!LsZeOn() && r.hopSpeed <= 0.0f && !r.climb && !Dr2Off(64))
				{
					float feet = bot->pev->origin.z - HalfHumanHeight;
					float dz = r.landing.z - feet;
					float tAir = (268.3f + sqrtf(Q_max(0.0f, 268.3f * 268.3f - 1600.0f * dz))) / 800.0f;
					float farD = DotProduct((r.landing.Make2D() - o), r.gapDir);
					for (float a = Q_max(8.0f, toEdge + 8.0f); a < farD; a += 4.0f)
					{
						float gz;
						Vector gn;
						Vector q(o.x + r.gapDir.x * a, o.y + r.gapDir.y * a, r.landing.z + 24.0f);
						if (GroundBelow(q, 48.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
						{
							lipNeed = Q_min(242.0f, (a - 8.0f) / tAir);
							break;
						}
					}
					needSpeed = Q_max(needSpeed, lipNeed);
				}
				// (from the real lip, past the area's edge: the pace this gap takes, at least a short run's)
				if (pastArea)
					needSpeed = Q_max(120.0f, lipNeed);
				// (on a small block - a hole a step behind, no backing up for a run: the pace the gap itself takes from here, as
				// much as the block's few steps give; temple's strip block, 44 deep before a 92 hole: runners stood at its lip
				// wanting a full run's 200 and hopped in at 37; drtest2 8388608 off)
				if (!Dr2Off(8388608) && !LsZeOn() && lipNeed > 0.0f && toEdge < 24.0f)
				{
					float bz;
					Vector bn;
					// (a block a step deeper - temple's 48 between its second and third holes - is still small: 64 back; drtest3 8 off)
					float bk = Dr3Off(8) ? 44.0f : 64.0f;
					Vector behind(o.x - r.gapDir.x * bk, o.y - r.gapDir.y * bk, bot->pev->origin.z);
					if (!GroundBelow(behind, HalfHumanHeight + StepHeight + 8.0f, &bz, &bn) || DeadlyAt(s_hurts, Vector(behind.x, behind.y, bz)))
						needSpeed = Q_min(needSpeed, Q_max(110.0f, lipNeed));
				}

				// (deathrun keeps the full run - its pillars want the margin - unless there's no backing up for one: a mate
				// right behind, as in temple's crowd at its first gap)
				if (!LsZeOn() && toEdge < 6.0f && !DrOff(128))
				{
					for (int c = 1; c <= gpGlobals->maxClients; c++)
					{
						CBasePlayer *p = UTIL_PlayerByIndex(c);
						if (!p || p == bot || !p->IsAlive() || p->m_iTeam != bot->m_iTeam)
							continue;
						Vector2D rel = p->pev->origin.Make2D() - o;
						if (DotProduct(rel, r.gapDir) < 0.0f && rel.IsLengthLessThan(48.0f))
						{
							needSpeed = Q_max(shortNeed, lipNeed);	// (never under what the far lip takes)
							break;
						}
					}
				}
				// (a hop's pace held close: a third too fast carried runners past temple's small blocks - and with no floor
				// behind to back up onto for a run at it, what pace there is)
				// (a hop's pace held close where the landing's a small block - a hole just past it - else the old leeway:
				// deathrun_death's hops onto its turning pillars want it)
				float hz;
				Vector hn;
				Vector past(r.landing.x + r.gapDir.x * 40.0f, r.landing.y + r.gapDir.y * 40.0f, r.landing.z + 24.0f);
				bool smallBlock = !GroundBelow(past, 80.0f, &hz, &hn) || DeadlyAt(s_hurts, Vector(past.x, past.y, hz));
				float top = (smallBlock && !DrOff(2)) ? 1.15f : 1.35f;
				// (Death Race, onto a small block over a hurt: within a sixth of its pace - toronto's hop onto its first pad went at 124 for
				// 150, five sixths, and came down 29 short in the acid, M4)
				float lowF = (LsDraceOn() && smallBlock) ? 0.85f : 0.6f;
				bool paced = r.hopSpeed > 0.0f ? (speed > lowF * r.hopSpeed && speed < top * r.hopSpeed) : speed > needSpeed;
				// (going for it: at the lip it jumps with the pace it has)
				if (goForIt && pastArea && toEdge < 8.0f)
					paced = true;
				// (a hop come at too fast, right at the lip: up anyway - over-running the far block beats running off into the hole
				// with no jump at all. temple's strip after the trap: runners came off the 44 block at 160 for a 130 hop and ran
				// straight into the 92 hole, every one; drtest2 262144 off)
				if (!paced && !Dr2Off(262144) && !LsDraceOn() && r.hopSpeed > 0.0f && speed >= top * r.hopSpeed && toEdge < 4.0f)
					paced = true;
				// (Death Race: a thin wall's hop - straight up and over from its lip, at whatever pace: pressed against calle's channel-end wall at
				// 0 u/s, the runner waited for a run-up it had no room for, b123)
				if (LsDraceOn() && r.hurdle && r.wallHop && toEdge < 12.0f && !Dr3Off(1048576))
					paced = true;
				// (a flat-out jump from the lip - the edge search's 250, its landing just over the far lip - wants the full run: taken at 180-210
				// just after a landing, deathrun_death's jump past crusher 1 fell short into the lava; off with the edge search, drtest 4096)
				bool flatOut = r.hopSpeed >= 245.0f && !DrOff(4096);
				if (flatOut)
					paced = speed > (r.hopSpeed > 249.5f ? r.hopSpeed * 0.96f : r.hopSpeed >= 249.0f ? 244.0f : 232.0f);	// (249: Death Race's slime jump - every unit of pace counts; above it, the pace its width takes)
				if (!paced && !flatOut && r.hopSpeed > 0.0f && speed > 0.45f * r.hopSpeed && speed < top * r.hopSpeed && toEdge < 6.0f)
				{
					Vector behind(bot->pev->origin.x - r.gapDir.x * 28.0f, bot->pev->origin.y - r.gapDir.y * 28.0f, bot->pev->origin.z);
					TraceResult tb;
					UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
					paced = tb.fStartSolid || tb.flFraction >= 1.0f;
				}
				// (a hop onto floor that stays put, with floor behind to back up onto for a run: at least the pace that carries the body over
				// the far floor's lip - the leeway down to 0.6 of the hop's pace dropped runners short: temple's strip, hops at 80 for its
				// first hole fell in at the block's face; drtest3 4 off)
				if (paced && !goForIt && !Dr3Off(4) && !LsZeOn() && r.hopSpeed > 0.0f && !r.climb && !flatOut && stillFloor(r.landing))
				{
					Vector behind(bot->pev->origin.x - r.gapDir.x * 28.0f, bot->pev->origin.y - r.gapDir.y * 28.0f, bot->pev->origin.z);
					TraceResult tb;
					UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
					if (!tb.fStartSolid && tb.flFraction < 1.0f)
					{
						float feet = bot->pev->origin.z - HalfHumanHeight;
						float dz = r.landing.z - feet;
						float tAir = (268.3f + sqrtf(Q_max(0.0f, 268.3f * 268.3f - 1600.0f * dz))) / 800.0f;
						float farD = DotProduct((r.landing.Make2D() - o), r.gapDir);
						float hopLip = 0.0f;
						for (float a = Q_max(8.0f, toEdge + 8.0f); a < farD; a += 4.0f)
						{
							float gz;
							Vector gn;
							Vector q(o.x + r.gapDir.x * a, o.y + r.gapDir.y * a, r.landing.z + 24.0f);
							if (GroundBelow(q, 48.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
							{
								hopLip = (a - 8.0f) / tAir;
								break;
							}
						}
						// (only a pace the hop's keys reach: one past its leeway leaves it as it was)
						if (hopLip > 0.0f && hopLip < top * r.hopSpeed - 5.0f && speed < hopLip)
							paced = false;
					}
				}
				// (Death Race: a paced hop onto a small landing over a hole or a hurt, judged by where it comes down - from where it is,
				// at the speed and the way it's going: the pace's leeway took toronto's runners short into the acid, and a slant off a
				// pad's side)
				// (going for it too - in Death Race a blind go at a gap is a fall into its acid or pit: toronto's runners stalled at
				// a jump across its big room's pit corner "went for it" at 50 and fell 500)
				// (every hop in Death Race, not just onto a small block: toronto's hop to pad 213 has pad past its landing point, so it went on the
				// pace rule alone - taken at 97 from the next floor's lip, across the acid on a slant, short, N7)
				if (LsDraceOn() && !flatOut && !r.slimeJump && !r.climb && !r.hurdle)
				{
					paced = DraceHopLands(bot, r);
					// (refused only for a mate on the landing or in the air before it, and too close at this pace to stop short of the lip: it
					// goes - stopping isn't on offer, and a slide off the lip is the acid; toronto's runner refused at 163, 8 from pad 213's lip,
					// slid in, N4)
					if (!paced && (!Q_strcmp(s_hopWhy, "one in the air before it") || !Q_strcmp(s_hopWhy, "someone on the landing")) && speed > 0.75f * Q_max(100.0f, r.hopSpeed)
						&& toEdge < 4.0f + speed * speed / 1600.0f)
						paced = true;
					landRefused = !paced;
					if (!paced && s_hopWhy && Q_strstr(s_hopWhy, "death crate"))
						r.crateWayAt = now;
					// (the crate it would meet past the landing - run on too far, not short: the pace that comes down on the landing, a little
					// over - calle's maze is entered over a step 20 up, its first crates 50 past the landing; at a run every jump read "onto a death
					// crate", runners stood at the step for minutes, b129)
					// (any refusal whose flight comes down past the landing - onto a crate, or into the wall or crates beyond: "in something")
					if (!paced && s_hopWhy && (Q_strstr(s_hopWhy, "death crate") || Q_strstr(s_hopWhy, "in something")) && speed > 60.0f)
					{
						float toLand = DotProduct(r.landing.Make2D() - o, r.gapDir), toHit = DotProduct(s_hopAt.Make2D() - o, r.gapDir);
						float feet0 = bot->pev->origin.z - HalfHumanHeight;
						float dzl = r.landing.z - feet0;
						float disc0 = 268.3f * 268.3f - 1600.0f * dzl;
						// (a landing close in under a high lip too - seaside's 416 ledge drops 127 to a landing 20 out: at 150-216 u/s the flight came
						// down 150 past it "in something", the cap never set (it wanted 24 out), and the runner came back at a run again and again, three
						// real stucks in F9)
						if (toHit > toLand + 8.0f && toLand > 4.0f && disc0 > 0.0f)
						{
							float tAir0 = (268.3f + sqrtf(disc0)) / 800.0f;
							r.capPace = Q_max(70.0f, Q_min(240.0f, (toLand + 8.0f) / tAir0));
							r.capUntil = now + 2.5f;
							r.capLand = r.landing;
						}
					}
					if (!paced && cv_bot_ls_trace.value > 0.0f && now - r.edgeNoteAt > 1.0f)
					{
						r.edgeNoteAt = now;
						char note[200];
						Q_snprintf(note, sizeof(note), "drace: hop not taken (%s), %.0f u/s along, %.0f to the edge, would land %.0f %.0f, for %.0f %.0f %.0f", s_hopWhy, speed, toEdge,
							s_hopAt.x, s_hopAt.y, r.landing.x, r.landing.y, r.landing.z);
						me->LsTraceNote(note);
					}
				}
				// (Death Race: up onto a narrow ledge - no floor or a hurt 20 to a side of the landing - only moving along the jump's line, within
				// 20 degrees: seaside's dock curb (8-16 wide, 11 up, the 100-damage sea past it) was jumped onto 45 degrees off the line from the
				// dock's corner, and the runners came down past it in the water, four in W4. Refused, it stops and comes at it again on the line;
				// drtest3 67108864 off, with the narrow landing in DraceHopLands)
				if (LsDraceOn() && !Dr3Off(67108864) && paced && r.climb && !r.hurdle && !r.slimeJump)
				{
					Vector2D vv = bot->pev->velocity.Make2D();
					if (vv.IsLengthGreaterThan(40.0f) && DotProduct(vv.Normalize(), r.gapDir) < 0.94f)
					{
						Vector2D sd(-r.gapDir.y, r.gapDir.x);
						bool narrow = false;
						for (float sgn = -1.0f; sgn <= 1.0f && !narrow; sgn += 2.0f)
						{
							float gz;
							Vector gn;
							Vector q(r.landing.x + sd.x * 20.0f * sgn, r.landing.y + sd.y * 20.0f * sgn, r.landing.z + 24.0f);
							narrow = !GroundBelow(q, 48.0f, &gz, &gn) || Q_fabs(gz - r.landing.z) > StepHeight || DeadlyAt(s_hurts, Vector(q.x, q.y, gz));
						}
						if (narrow)
						{
							paced = false;
							landRefused = true;
							if (cv_bot_ls_trace.value > 0.0f && now - r.edgeNoteAt > 1.0f)
							{
								r.edgeNoteAt = now;
								me->LsTraceNote(UTIL_VarArgs("drace: climb not taken (slanted onto a narrow ledge), moving %.0f deg off its line", acosf(Q_max(-1.0f, Q_min(1.0f, DotProduct(vv.Normalize(), r.gapDir)))) * 180.0f / float(M_PI)));
							}
						}
					}
				}
				// (Death Race: a duck-jump over death crates judged by its flight from where it is, at the pace and the way it runs - calle's deck
				// column has gravity crates in its run-up and its channel end a ceiling 84 over the crate: by the pace rule runners jumped into the
				// gravity crate, or crept up to the death crate and into it, b127)
				// (a thin wall's hop too, opt-in drtest2 1048576: at calle's channel end the wall's top is 24 over the block before it under a
				// ceiling 44 over that - "any pace at the lip" hopped in place into the ceiling, six runners a screen, P166e, b166)
				if (LsDraceOn() && r.hurdle && (!r.wallHop || Dr3Off(1048576)))
				{
					paced = DraceHurdleFlies(bot, r);
					if (!paced && cv_bot_ls_trace.value > 0.0f && now - r.edgeNoteAt > 1.0f)
					{
						r.edgeNoteAt = now;
						me->LsTraceNote(UTIL_VarArgs("drace: duck-jump not taken (flight %d, down at %.0f %.0f %.0f), %.0f u/s along, %.0f to the takeoff", s_hurdleWhy,
							s_hurdleAt.x, s_hurdleAt.y, s_hurdleAt.z, speed, toEdge));
					}
				}
				// (Deathrun, a plain gap's jump: the flight it would make now - from where it is, at the pace it has along the jump's way -
				// has to come down near the landing on its level, not short in the hole: temple's first gap, whose nav area ends 35 short
				// of the floor's real lip, had runners jump from 25-30 short of the lip at 45-150 u/s, every one into the pit. Not that
				// flight: stopped at the lip, back along the course for a run-up, and the run at it at full pace - as a player does)
				if (paced && !LsDraceOn() && !LsZeOn() && !r.climb && !r.hurdle && !r.tele && !r.slimeJump && !Dr3Off(1 << 30))
				{
					float sp0 = Q_max(speed, 0.0f);
					Vector fo = bot->pev->origin, fv(r.gapDir.x * sp0, r.gapDir.y * sp0, 268.3f);
					bool tuck = r.duckJump, ducked = false, landed = false;
					Vector at = fo;
					for (float t = 0.0f; t < 2.0f; t += 0.02f)
					{
						if (tuck && !ducked && t >= 0.1f)
							ducked = true;
						fv.z -= 400.0f * 0.02f;
						Vector e = fo + fv * 0.02f;
						TraceResult ft;
						UTIL_TraceHull(fo, e, ignore_monsters, ducked ? head_hull : human_hull, bot->edict(), &ft);
						if (ft.fAllSolid)
							break;
						fo = ft.vecEndPos;
						fv.z -= 400.0f * 0.02f;
						if (ft.flFraction < 1.0f)
						{
							if (ft.vecPlaneNormal.z >= 0.7f && fv.z <= 0.0f)
							{
								landed = true;
								at = fo;
								break;
							}
							float back = DotProduct(fv, ft.vecPlaneNormal);
							fv = fv - ft.vecPlaneNormal * back;
						}
					}
					float feetAt = at.z - (ducked ? 18.0f : HalfHumanHeight);
					float need = DotProduct((r.landing - bot->pev->origin).Make2D(), r.gapDir) - 48.0f;
					bool makes = landed && DotProduct((at - bot->pev->origin).Make2D(), r.gapDir) >= need && feetAt > r.landing.z - 24.0f
						&& !DeadlyAt(s_hurts, Vector(at.x, at.y, feetAt));
					if (!makes)
					{
						paced = false;
						// (refused at the lip: stopped there - never walked on over it unjumped, as the runners going for it did into the
						// pit - and backed along the course for a run-up, 100-200 or what room there is (the back-up stops where the floor
						// behind ends or nobody's moving), then the run at the lip at full pace; no room: it waits at the edge)
						float sp2 = bot->pev->velocity.Make2D().Length();
						float stopIn = 8.0f + sp2 * sp2 / 1600.0f;
						if (toEdge < stopIn && now >= r.backUntil)
						{
							if (sp2 > 25.0f)
								r.brakeUntil = Q_max(r.brakeUntil, now + 0.25f);
							else if (!(now - r.backSetAt < 2.0f && DotProduct(r.backFrom - o, r.gapDir) < 24.0f && now - r.backSetAt > 0.9f))
							{
								r.backUntil = now + RANDOM_FLOAT(0.55f, 0.8f);
								r.backFrom = o;
								r.backSetAt = now;
								if (goForIt)
									r.goForItUntil = Q_max(r.goForItUntil, r.backUntil + 2.5f);
							}
							else
								r.edgeHoldUntil = now + 0.3f;
						}
						if (cv_bot_ls_trace.value > 0.0f && now - r.edgeNoteAt > 1.0f)
						{
							r.edgeNoteAt = now;
							me->LsTraceNote(UTIL_VarArgs("deathrun: jump not taken (would come down at %.0f %.0f %.0f), %.0f u/s along, %.0f to the edge",
								at.x, at.y, feetAt, sp0, toEdge));
						}
					}
				}
				// (not into a shut door: a jump whose way a door stands across - jigsaw2's door1, met by its walkway's first
				// gap from the start side - waits for the door instead)
				if (paced)
				{
					TraceResult dt;
					Vector a = bot->pev->origin, b(a.x + r.gapDir.x * 64.0f, a.y + r.gapDir.y * 64.0f, a.z);
					UTIL_TraceHull(a, b, ignore_monsters, human_hull, bot->edict(), &dt);
					if (dt.flFraction < 1.0f && dt.pHit && (FClassnameIs(VARS(dt.pHit), "func_door") || FClassnameIs(VARS(dt.pHit), "func_door_rotating")))
					{
						paced = false;
						r.brakeUntil = Q_max(r.brakeUntil, now + 0.3f);
					}
				}
				// (no holding the jump for a mate over the gap: on deathrun_death the runners go pillar after pillar close
				// behind each other, and holding for the one ahead let the stock jump go late: 47% -> 26% finished)
				if (paced)
				{
					if (me->IsCrouching())
						me->StandUp();
					// (the key pressed even when the bot "was jumping" lately: down from the last jump less than a second ago
					// - jigsaw2's pillar to pillar - the stock jump refused the next one and the runner ran off the pillar)
					bool jumped = me->Jump(MUST_JUMP);
					if (!jumped && ground)
					{
						*buttons |= IN_JUMP;
						jumped = true;
					}
					if (jumped)
					{
						r.jumpedAt = now;
						r.hopTaken = r.hopSpeed;
						if (cv_bot_ls_trace.value > 0.0f)
						{
							char note[240];
							Q_snprintf(note, sizeof(note), "deathrun: jump from %.0f %.0f at %.0f (pace %.0f) for %.0f %.0f %.0f, edge %.1f, moving %.0f deg, line %.0f deg%s%s%s%s", bot->pev->origin.x, bot->pev->origin.y,
								speed, r.hopSpeed, r.landing.x, r.landing.y, r.landing.z, toEdge, atan2f(bot->pev->velocity.y, bot->pev->velocity.x) * 180.0f / float(M_PI),
								atan2f(r.gapDir.y, r.gapDir.x) * 180.0f / float(M_PI), r.duckJump ? ", tucked" : "", (bot->pev->oldbuttons & IN_JUMP) ? ", jump held before" : "",
								(bot->pev->flags & FL_DUCKING) ? ", ducked" : "", LsDrFast(bot) ? ", fast" : "");
							me->LsTraceNote(note);
						}
					}
				}
				else if (toEdge < 6.0f && !goForIt)
				{
					// (backing up for a run got nowhere - a crowd of runners behind, solid to each other: temple's first gap had a dozen
					// at its edge backing into each other for whole rounds - or a mate right behind: on to the floor's real lip, which
					// has run-up room before it, and judged from there; opt-in with the above, drtest2 4096)
					bool blocked = false;
					if (Dr2Off(4096) && r.hopSpeed <= 0.0f && !r.climb)
					{
						if (now - r.backSetAt < 2.0f && DotProduct(r.backFrom - o, r.gapDir) < 12.0f)
							blocked = true;
						for (int c = 1; c <= gpGlobals->maxClients && !blocked; c++)
						{
							CBasePlayer *p = UTIL_PlayerByIndex(c);
							if (!p || p == bot || !p->IsAlive() || p->m_iTeam != bot->m_iTeam)
								continue;
							Vector2D rel = p->pev->origin.Make2D() - o;
							if (DotProduct(rel, r.gapDir) < 0.0f && rel.IsLengthLessThan(48.0f))
								blocked = true;
						}
					}
					if (blocked)
						r.lipRunUntil = now + 1.5f;
					else
					{
						r.backUntil = now + 0.45f;
						r.backFrom = o;
						r.backSetAt = now;
					}
				}
			}
			// (short of the pace and still coming on fast toward the edge: stopped in time - the keys against the slide from as
			// far out as it takes to stop - not run on off the floor, nor sent off it on the path's own jump on a slant:
			// deathrun_death's start, a third of its lives)
			if (now - r.jumpedAt > 0.8f && bot->m_iTeam == CT)
			{
				float sp2 = bot->pev->velocity.Make2D().Length();
				float stopIn = 8.0f + sp2 * sp2 / 1600.0f;
				// (Death Race: a drop down among death crates - its landing within 64 of one: come at its lip at a pace it can stop from,
				// not a full run - the landing check refuses some of them only 16 from the lip, and at 250 calle's skilled runners slid off
				// the ledge over its crate field onto them, b104)
				if (LsDraceOn() && !r.slimeJump && !r.climb && !r.hurdle && r.landing.z < bot->pev->origin.z - HalfHumanHeight - 40.0f
					&& toEdge > 0.0f && toEdge < 140.0f && sp2 > 150.0f && LsDraceNearDeath(r.landing, 64.0f))
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.1f);
				bool onPace = r.hopSpeed > 0.0f ? speed > 0.6f * r.hopSpeed : speed > (pastArea ? 110.0f : 190.0f);	// (from the real lip: a short run's pace)
				// (Death Race, a hop onto a small block: within a sixth of its pace, as the takeoff wants it - "on pace" at 125 for 180,
				// toronto's runner wasn't braked, was refused 8 from the pad's lip and walked into the acid, M7)
				// (judged by where it comes down from the lip at the pace it has, from as far out as it takes to stop - not refused 8 from
				// the lip with no room left to stop; a pace rule of 0.85 instead held runners on toronto's fourth pad for good, M8/M10)
				if (LsDraceOn() && onPace && r.hopSpeed > 0.0f && r.hopSpeed < 245.0f && !r.slimeJump && !r.climb && toEdge > 0.0f && toEdge < stopIn + 8.0f)
				{
					float hz2;
					Vector hn2;
					Vector past2(r.landing.x + r.gapDir.x * 40.0f, r.landing.y + r.gapDir.y * 40.0f, r.landing.z + 24.0f);
					if (!GroundBelow(past2, 80.0f, &hz2, &hn2) || DeadlyAt(s_hurts, Vector(past2.x, past2.y, hz2)))
					{
						float dz2 = r.landing.z - (bot->pev->origin.z - HalfHumanHeight) - 18.0f;
						float disc2 = 268.3f * 268.3f - 1600.0f * dz2;
						if (disc2 > 0.0f)
						{
							// (the pace it'll have at the lip, still gaining on the way there)
							float vLip = Q_min(r.hopSpeed, sqrtf(Q_max(0.0f, speed * speed + 2.0f * Q_max(0.0f, 5.0f * r.hopSpeed - 4.0f * speed) * toEdge)));
							float reach = toEdge + Q_max(speed, vLip) * (268.3f + sqrtf(disc2)) / 800.0f;
							float need2 = DotProduct(r.landing.Make2D() - bot->pev->origin.Make2D(), r.gapDir);
							if (reach < need2 - 20.0f)
								onPace = false;
						}
					}
				}
				// (a slime jump wants its pace, not most of it: abo's runners came at the lip on a slant at 156 along it - "on pace" -
				// ran off unjumped and burned; stopped short, they back off for another run)
				if (r.slimeJump)
					onPace = speed > (r.hopSpeed > 249.5f ? r.hopSpeed * 0.96f : 244.0f);
				// (Death Race: on pace but the hop not taken - someone on the landing, one in the air before it, a landing short: stopped
				// too, not run on off the lip - toronto's runner at the bank's lip at 126 with a mate on the first pad walked into the acid)
				if (landRefused && LsDraceOn())
				{
					onPace = false;
					r.hopRefusedAt = now;
				}
				// (and before the takeoff window, from as far out as it takes to stop: a mate standing on the landing or in the air on
				// the way to it - refused at 8 from the lip at 160, toronto's runner slid off the first pad's lip into the acid)
				if (LsDraceOn() && !r.slimeJump && !r.climb && toEdge < stopIn + 8.0f && toEdge > 0.0f && DraceLandingBusy(bot, r, toEdge))
					onPace = false;
				// (Death Race: at a creep too - toronto's runner at its start walkway's drop, the hop refused ("slow"), crept over the lip at
				// 16-50 when its wall wait ended and came down on the death crate below, M7: under 60 nothing braked it)
				// (only what it takes to stop - a think's travel and a few units - so a hop from a small pad still gets its run)
				float creepIn = 4.0f + sp2 * sp2 / 1600.0f + speed * 0.034f;
				bool creep = LsDraceOn() && landRefused && !r.slimeJump && sp2 > 8.0f && speed > 4.0f && toEdge < creepIn;
				if (!onPace && !r.climb && ((sp2 > 60.0f && speed > 40.0f && toEdge < stopIn) || creep) && toEdge > -20.0f)
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.25f);
				// (Death Race: a duck-jump's crates close ahead and no jump that clears them from here - stopped and backed off for a run, not
				// walked on into them at a crawl: calle's channel end, a runner at 30 u/s into crate #110, b127)
				if (LsDraceOn() && r.hurdle && !r.wallHop && toEdge < -24.0f && now - r.jumpedAt > 0.8f && !DraceHurdleFlies(bot, r))
				{
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.15f);
					if (speed < 60.0f)
					{
						r.backUntil = Q_max(r.backUntil, now + 0.45f);
						r.backFrom = o;
						r.backSetAt = now;
					}
				}
				// (a drop with death crates on the way down, refused a moment ago: stopped from well back, not slid off the lip at a run -
				// toronto's start walkway ends over a lane of them, six of nine crate deaths on b98)
				// (and judged from that far out the first time too, not only in the takeoff window: refused at 20 from the lip at 250, the
				// runner can't stop - toronto's walkway, b100)
				if (LsDraceOn() && !r.slimeJump && !r.climb && !r.hurdle && r.landing.z < bot->pev->origin.z - HalfHumanHeight - 40.0f && toEdge < stopIn + 40.0f && toEdge > 0.0f && speed > 30.0f && now - r.crateWayAt >= 0.2f)	// (a drop: down among them)
				{
					if (!DraceHopLands(bot, r) && s_hopWhy && Q_strstr(s_hopWhy, "death crate"))
						r.crateWayAt = now;
				}
				if (LsDraceOn() && now - r.crateWayAt < 3.0f && toEdge < stopIn + 32.0f && toEdge > -20.0f && speed > 30.0f)
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.25f);
				// (Death Race: a hop held for its turn - a mate on the landing or in the air before it - is a wait on purpose, for the waits
				// line: toronto's runners at its first pad took the hops one at a time and read as real stuck, P1)
				if (LsDraceOn() && toEdge < stopIn + 64.0f && toEdge > -20.0f
					&& ((landRefused && s_hopWhy && (!Q_strcmp(s_hopWhy, "one in the air before it") || !Q_strcmp(s_hopWhy, "someone on the landing")))
						|| (toEdge > 0.0f && DraceLandingBusy(bot, r, toEdge))))
					LsDraceHeld(idx, "hop turn");
				// (and a drop held for the death crates on its way down - toronto's start walkway over the lane's crates, its wall not yet opened:
				// waiting for them to go, for the waits line; F9's runner there read as real stuck; drtest3 1073741824 off with the guard's hold)
				else if (LsDraceOn() && !Dr3Off(1073741824) && toEdge < stopIn + 64.0f && toEdge > -20.0f && now - r.crateWayAt < 1.0f)
					LsDraceHeld(idx, "crates");
			}
		}
	}
	else
	{
		if (now - r.jumpedAt > 1.5f)
			return;
		wish = (r.landing.Make2D() - o);
		float len = wish.Length();
		wish = len > 1.0f ? wish / len : r.gapDir;
		if (r.duckJump)
			*buttons |= IN_DUCK;
	}
	// the move in the world, into forward and strafe for where it's looking
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	float speed = r.hopSpeed > 0.0f ? r.hopSpeed : 250.0f;	// (a teleport's walk-in has none; a lane between death crates, slower)
	float wx = wish.x * speed, wy = wish.y * speed;
	*forward = wx * c + wy * s;
	*strafe = wx * s - wy * c;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
	if (*forward > 1.0f)
		*buttons |= IN_FORWARD;
	else if (*forward < -1.0f)
		*buttons |= IN_BACK;
	if (*strafe > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (*strafe < -1.0f)
		*buttons |= IN_MOVELEFT;
	// (on the ground with a gap armed the jump is this code's: it squares up, takes it at pace or stops short in time; the
	// path's own edge jump went off on a slant, unpaced - deathrun_death's start platform)
	if (ground && !r.tele && now - r.jumpedAt > 0.05f)
		*buttons &= ~IN_JUMP;
}

// ---- ls_dr ------------------------------------------------------------------------------------

void LsDrCommand()
{
	// ls_dr gap <x> <y> <z> <dir 0 N 1 E 2 S 3 W>: the gap check from a floor spot, with reasons
	if (CMD_ARGC() >= 6 && FStrEq(CMD_ARGV(1), "gap"))
	{
		TrainsAside trainsAside;
		Vector p(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)));
		float z;
		Vector n, land;
		if (GroundBelow(p + Vector(0, 0, 40.0f), 200.0f, &z, &n))
			p.z = z;
		DeadlyHurts(s_learnHurts);
		CONSOLE_ECHO("ls_dr gap from %.0f %.0f %.0f dir %d:\n", p.x, p.y, p.z, Q_atoi(CMD_ARGV(5)));
		GapJumpAt(p, Q_atoi(CMD_ARGV(5)) & 3, true, &land, &n, true);
		return;
	}
	// ls_dr bodylink <from area> <to area>: Death Race's body check of that link, each try along it
	// ls_dr surftest <bot index> <x> <y> <z> <dir x> <dir y> <secs>: puts a bot there at rest and holds its push that way, the world's
	// way, logging where it goes (a test of the surf climb on a steep ramp: badday's finish)
	if (CMD_ARGC() >= 9 && FStrEq(CMD_ARGV(1), "surftest"))
	{
		CBasePlayer *p = UTIL_PlayerByIndex(Q_atoi(CMD_ARGV(2)));
		if (!p || !p->IsBot() || !p->IsAlive())
			return;
		Vector at(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		Vector2D d(Q_atof(CMD_ARGV(6)), Q_atof(CMD_ARGV(7)));
		UTIL_SetOrigin(p->pev, at);
		p->pev->velocity = Vector(0, 0, 0);
		Runner &r = s_run[p->entindex()];
		r.surfDir = d.IsLengthGreaterThan(0.01f) ? d.Normalize() : Vector2D(1, 0);
		r.surfUntil = gpGlobals->time + Q_atof(CMD_ARGV(8));
		// ([off degrees] [mode: 0 the bot's 30 commands a second, 1 a command a frame, 2 that with the view on the level line and a
		// strafe key] [sway degrees])
		float off = CMD_ARGC() >= 10 ? Q_atof(CMD_ARGV(9)) * float(M_PI / 180.0) : 0.0f;
		r.surfDir = Vector2D(r.surfDir.x * cosf(off) - r.surfDir.y * sinf(off), r.surfDir.x * sinf(off) + r.surfDir.y * cosf(off));
		r.surfTest = CMD_ARGC() >= 11 ? Q_atoi(CMD_ARGV(10)) : 0;
		r.surfSway = CMD_ARGC() >= 12 ? Q_atof(CMD_ARGV(11)) : 0.0f;
		r.surfAt = gpGlobals->time;
		// (mode 3: the closed-loop climb the finish uses, at this bot's skill - the start point is the ramp's middle line)
		r.surfLoop = r.surfTest == 3;
		if (r.surfLoop)
		{
			CCSBot *pb = static_cast<CCSBot *>(p);
			float sk = pb->LsSkill();
			r.surfRef = at.Make2D();
			r.surfGain = 0.35f + 0.65f * sk;
			r.surfErr = RANDOM_FLOAT(-1.0f, 1.0f) * (0.2f + 5.0f * (1.0f - sk) * (1.0f - sk)) + (CMD_ARGC() >= 10 ? Q_atof(CMD_ARGV(9)) : 0.0f);
			r.surfPhase = RANDOM_FLOAT(0.0f, 6.28f);
			r.surfDir = d.IsLengthGreaterThan(0.01f) ? d.Normalize() : Vector2D(1, 0);
			CONSOLE_ECHO("ls_dr surftest #%d closed loop: skill %.2f gain %.2f error %.1f deg\n", p->entindex(), sk, r.surfGain, r.surfErr);
		}
		CONSOLE_ECHO("ls_dr surftest #%d from %.0f %.0f %.0f pushing %.2f %.2f, mode %d, sway %.0f\n", p->entindex(), at.x, at.y, at.z, r.surfDir.x, r.surfDir.y,
			r.surfTest, r.surfSway);
		return;
	}
	// ls_dr put <x> <y> <z> [count] [first index]: tests - live CT bots put down round that floor spot (a grid 40 apart, only where a body
	// fits), at rest and with nothing armed: a stretch of a long course tried on its own (calle's channel, its -472 level)
	if (CMD_ARGC() >= 5 && FStrEq(CMD_ARGV(1), "put"))
	{
		Vector at(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)) + HalfHumanHeight + 1.0f);
		int count = CMD_ARGC() >= 6 ? Q_atoi(CMD_ARGV(5)) : 32, first = CMD_ARGC() >= 7 ? Q_atoi(CMD_ARGV(6)) : 1, put = 0, slot = 0;
		for (int c = first; c <= gpGlobals->maxClients && put < count; c++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(c);
			if (!p || !p->IsBot() || !p->IsAlive() || p->m_iTeam != CT)
				continue;
			for (; slot < 49; slot++)
			{
				int gx = (slot % 7) - 3, gy = (slot / 7) - 3;
				Vector q = at + Vector(float(gx) * 40.0f, float(gy) * 40.0f, 0.0f);
				TraceResult tr;
				UTIL_TraceHull(q, q, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.fAllSolid)
					continue;
				UTIL_TraceHull(q, q - Vector(0, 0, 40.0f), ignore_monsters, human_hull, nullptr, &tr);
				if (tr.flFraction >= 1.0f || LsDraceNearDeath(tr.vecEndPos - Vector(0, 0, HalfHumanHeight), 20.0f))
					continue;
				UTIL_SetOrigin(p->pev, q);
				p->pev->velocity = Vector(0, 0, 0);
				Runner &r = s_run[c];
				r.gapArmed = false;
				r.tele = false;
				r.sqLink = -1;
				r.sqAt = 0;
				r.crateGoal = -1;
				r.waypoint = -1;
				r.moveState = -1.0f;
				r.holdUntil = r.stepUntil = 0.0f;
				static_cast<CCSBot *>(p)->DestroyPath();
				CONSOLE_ECHO("ls_dr put #%d at %.0f %.0f %.0f\n", c, q.x, q.y, q.z - HalfHumanHeight);
				put++;
				slot++;
				break;
			}
		}
		return;
	}
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "doors"))
	{
		for (size_t k = 0; k < s_doorLinks.size(); k++)
		{
			const DoorLink &dl = s_doorLinks[k];
			CBaseEntity *pDoor = dl.door;
			Vector through;
			bool duck = false;
			bool gap = DoorGap(int(k), dl.at + Vector(0, 0, 40.0f), &through, &duck);
			CONSOLE_ECHO("ls_dr door %d: '%s' %s at %.0f %.0f %.0f, areas #%u -> #%u, state %d, shut %d, gap %d%s, trap %d\n", int(k),
				pDoor ? STRING(pDoor->pev->targetname) : "-", pDoor ? STRING(pDoor->pev->classname) : "-", dl.at.x, dl.at.y, dl.at.z,
				dl.from >= 0 ? s_areas[dl.from]->GetID() : 0, dl.to >= 0 ? s_areas[dl.to]->GetID() : 0,
				pDoor ? int(static_cast<CBaseToggle *>(pDoor)->m_toggle_state) : -1, int(DoorShut(dl)), int(gap), duck ? " ducked" : "", dl.trap);
		}
		return;
	}
	if (CMD_ARGC() >= 4 && FStrEq(CMD_ARGV(1), "bodylink"))
	{
		CNavArea *A = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(2))), *B = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(3)));
		if (!A || !B)
			return;
		Vector la, lb;
		float rm = 0.0f;
		bool sep = false;
		DraceRoomRead();
		LsDraceCratesSolid(false);
		int v = DraceBodyLink(A, B, &la, &lb, &rm, &sep, true);
		LsDraceCratesSolid(true);
		CONSOLE_ECHO("ls_dr bodylink #%d -> #%d: %d (separated %d), lane %.0f %.0f -> %.0f %.0f room %.0f\n", A->GetID(), B->GetID(), v, int(sep), la.x, la.y, lb.x, lb.y, rm);
		return;
	}
	// ls_dr hull <x0> <y0> <x1> <y1> <feet z> [step]: rows of y, '.' stands, 'd' only ducked, '#' neither (feet at z, or up to 20 over)
	if (CMD_ARGC() >= 7 && FStrEq(CMD_ARGV(1), "hull"))
	{
		float x0 = Q_atof(CMD_ARGV(2)), y0 = Q_atof(CMD_ARGV(3)), x1 = Q_atof(CMD_ARGV(4)), y1 = Q_atof(CMD_ARGV(5)), fz = Q_atof(CMD_ARGV(6));
		float st = CMD_ARGC() >= 8 ? Q_max(2.0f, float(Q_atof(CMD_ARGV(7)))) : 8.0f;
		for (float y = y1; y >= y0 - 0.01f; y -= st)
		{
			char row[256];
			int k = 0;
			for (float x = x0; x <= x1 + 0.01f && k < 250; x += st)
			{
				char ch = '#';
				for (float up = 0.0f; up <= 20.0f && ch != '.'; up += 4.0f)
				{
					TraceResult tr;
					UTIL_TraceHull(Vector(x, y, fz + up + HalfHumanHeight + 0.5f), Vector(x, y, fz + up + HalfHumanHeight + 0.5f), ignore_monsters, human_hull, nullptr, &tr);
					if (!tr.fStartSolid && !tr.fAllSolid)
						ch = '.';
					else if (ch == '#')
					{
						UTIL_TraceHull(Vector(x, y, fz + up + 18.5f), Vector(x, y, fz + up + 18.5f), ignore_monsters, head_hull, nullptr, &tr);
						if (!tr.fStartSolid && !tr.fAllSolid)
							ch = 'd';
					}
				}
				row[k++] = ch;
			}
			row[k] = 0;
			CONSOLE_ECHO("hull y %5.0f: %s\n", y, row);
		}
		return;
	}
	// ls_dr vox <x0> <y0> <x1> <y1> <ztop> <zbottom> [step]: every floor a ducked body rests on in each column, top down, with 's' where a
	// standing one fits too ("vox x y: z s z d ...") - for working out a way by hand
	if (CMD_ARGC() >= 8 && FStrEq(CMD_ARGV(1), "vox"))
	{
		float x0 = Q_atof(CMD_ARGV(2)), y0 = Q_atof(CMD_ARGV(3)), x1 = Q_atof(CMD_ARGV(4)), y1 = Q_atof(CMD_ARGV(5)), zt = Q_atof(CMD_ARGV(6)), zb = Q_atof(CMD_ARGV(7));
		float st = CMD_ARGC() >= 9 ? Q_max(2.0f, float(Q_atof(CMD_ARGV(8)))) : 8.0f;
		for (float y = y0; y <= y1 + 0.01f; y += st)
			for (float x = x0; x <= x1 + 0.01f; x += st)
			{
				char line[512];
				int len = Q_snprintf(line, sizeof(line), "vox %.0f %.0f:", x, y);
				float z = zt;
				for (int levels = 0; levels < 8 && z > zb && len < 480; levels++)
				{
					TraceResult tr;
					// (down through solid to where a ducked body fits)
					UTIL_TraceHull(Vector(x, y, z), Vector(x, y, z), ignore_monsters, head_hull, nullptr, &tr);
					while ((tr.fStartSolid || tr.fAllSolid) && z > zb)
					{
						z -= 2.0f;
						UTIL_TraceHull(Vector(x, y, z), Vector(x, y, z), ignore_monsters, head_hull, nullptr, &tr);
					}
					if (z <= zb)
						break;
					UTIL_TraceHull(Vector(x, y, z), Vector(x, y, zb), ignore_monsters, head_hull, nullptr, &tr);
					if (tr.flFraction >= 1.0f)
						break;
					float feet = tr.vecEndPos.z - 18.0f;
					TraceResult ts;
					UTIL_TraceHull(Vector(x, y, feet + HalfHumanHeight + 0.5f), Vector(x, y, feet + HalfHumanHeight + 0.5f), ignore_monsters, human_hull, nullptr, &ts);
					len += Q_snprintf(line + len, sizeof(line) - len, " %.0f %c", feet, (ts.fStartSolid || ts.fAllSolid) ? 'd' : 's');
					z = feet - 20.0f;
				}
				CONSOLE_ECHO("%s\n", line);
			}
		return;
	}
	// ls_dr linkcost <from area> <to area>: LsDrLinkCost for that link and what its door line meets
	if (CMD_ARGC() >= 4 && FStrEq(CMD_ARGV(1), "linkcost"))
	{
		CNavArea *A = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(2))), *B = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(3)));
		if (!A || !B)
		{
			CONSOLE_ECHO("ls_dr linkcost: no such area\n");
			return;
		}
		Vector bc = *B->GetCenter(), pa, pb;
		A->GetClosestPointOnArea(&bc, &pa);
		B->GetClosestPointOnArea(&pa, &pb);
		Vector a(pa.x, pa.y, pa.z + HalfHumanHeight), b(pb.x, pb.y, Q_max(pb.z, pa.z) + HalfHumanHeight);
		TraceResult tr;
		UTIL_TraceLine(a, b, ignore_monsters, nullptr, &tr);
		CBaseEntity *pHit = (tr.pHit && !FNullEnt(tr.pHit)) ? CBaseEntity::Instance(tr.pHit) : nullptr;
		bool connected = false;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			if (A->IsConnected(B, NavDirType(dir)))
				connected = true;
		CONSOLE_ECHO("ls_dr linkcost #%d -> #%d: %.0f (connected %d) line %.0f %.0f %.0f -> %.0f %.0f %.0f frac %.2f hit %s '%s' state %d\n", A->GetID(), B->GetID(),
			LsDrLinkCost(B, A), int(connected), a.x, a.y, a.z, b.x, b.y, b.z, tr.flFraction, pHit ? STRING(pHit->pev->classname) : "-", pHit ? STRING(pHit->pev->targetname) : "",
			pHit ? int(static_cast<CBaseToggle *>(pHit)->m_toggle_state) : -1);
		return;
	}
	// ls_dr gapv <x> <y> <z> <deg> [pace] [lip]: the exact-takeoff jump from there that way (the edge search's), with reasons
	if (CMD_ARGC() >= 6 && FStrEq(CMD_ARGV(1), "gapv"))
	{
		Vector p(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4))), land, n;
		float a = Q_atof(CMD_ARGV(5)) * float(M_PI) / 180.0f;
		DeadlyHurts(s_learnHurts);
		s_takeoffExact = true;
		s_jumpSpeed = CMD_ARGC() >= 7 ? Q_atof(CMD_ARGV(6)) : 0.0f;
		s_lipReach = CMD_ARGC() >= 8 && Q_atoi(CMD_ARGV(7)) != 0;
		CONSOLE_ECHO("ls_dr gapv from %.0f %.0f %.0f at %.1f deg pace %.0f lip %d:\n", p.x, p.y, p.z, Q_atof(CMD_ARGV(5)), s_jumpSpeed, int(s_lipReach));
		GapJumpVec(p, Vector2D(cosf(a), sinf(a)), true, &land, &n, true);
		s_takeoffExact = false;
		s_jumpSpeed = 0.0f;
		s_lipReach = false;
		return;
	}
	// ls_dr link <from area> <to area>: the runtime's jump for that gap link (the areas' own, else the edge search's), with what it
	// weighed
	if (CMD_ARGC() >= 4 && FStrEq(CMD_ARGV(1), "link"))
	{
		CNavArea *A = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(2))), *B = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(3)));
		if (!A || !B)
		{
			CONSOLE_ECHO("ls_dr link: no such area\n");
			return;
		}
		DeadlyHurts(s_hurts);
		Vector cb = *B->GetCenter(), ta;
		A->GetClosestPointOnArea(&cb, &ta);
		Vector2D d = (cb - ta).Make2D();
		d.NormalizeInPlace();
		s_linkJumps.erase(std::remove_if(s_linkJumps.begin(), s_linkJumps.end(), [&](const LinkJump &l) { return l.from == A->GetID() && l.to == B->GetID(); }), s_linkJumps.end());
		s_edgeDone.erase(std::remove_if(s_edgeDone.begin(), s_edgeDone.end(), [&](const LinkJump &l) { return l.from == A->GetID() && l.to == B->GetID(); }), s_edgeDone.end());
		s_linkJobs.erase(std::remove_if(s_linkJobs.begin(), s_linkJobs.end(), [&](const LinkJob &j) { return j.lj.from == A->GetID() && j.lj.to == B->GetID(); }), s_linkJobs.end());
		s_linkSay = true;
		float was = cv_bot_ls_trace.value;
		cv_bot_ls_trace.value = 1.0f;
		bool pending = false;
		const LinkJump *lj = LsDrLinkJump(A, B, ta, d, s_hurts, &pending);
		if (pending)
		{
			// (the console's ask: the whole search now, piece after piece, then the answer)
			LinkJob *job = FindJob(A->GetID(), B->GetID());
			double t0 = DrNowMs();
			while (job && job->stage < 2)
			{
				s_learnHurts = s_hurts;
				LinkJobPiece(*job);
			}
			if (job)
				job->ms = DrNowMs() - t0;
			s_linkJobs.erase(std::remove_if(s_linkJobs.begin(), s_linkJobs.end(), [](const LinkJob &j) { return j.stage >= 2; }), s_linkJobs.end());
			lj = LsDrLinkJump(A, B, ta, d, s_hurts, &pending);
		}
		cv_bot_ls_trace.value = was;
		s_linkSay = false;
		CONSOLE_ECHO("ls_dr link #%d -> #%d from %.0f %.0f %.0f: %s\n", A->GetID(), B->GetID(), ta.x, ta.y, ta.z, lj ? "edge jump" : "no edge jump (or the areas' own jump is made)");
		return;
	}
	// ls_dr learntest 1|2: the learner's moved doors against a door removed meanwhile (1: moves them, removes one, puts them back
	// two frames on) or a map change before they're put back (2: moves them, changes to the same map); the server stays up
	if (CMD_ARGC() >= 3 && FStrEq(CMD_ARGV(1), "learntest"))
	{
		LearnDoorsToRest();
		// (none away from rest in play: a few taken as moved anyway, at where they are, so the test has entries to go through)
		for (CBaseEntity *pEnt = nullptr; s_learnDoorsMoved.size() < 4 && (pEnt = UTIL_FindEntityByClassname(pEnt, "func_door")) != nullptr;)
			s_learnDoorsMoved.push_back(std::make_pair(EntityHandle<CBaseEntity>(pEnt), pEnt->pev->origin));
		int moved = int(s_learnDoorsMoved.size());
		if (Q_atoi(CMD_ARGV(2)) == 1)
		{
			CBaseEntity *pGone = moved ? (CBaseEntity *)s_learnDoorsMoved[0].first : nullptr;
			if (pGone)
				UTIL_Remove(pGone);
			s_learnTestBackAt = gpGlobals->time + 0.05f;
			CONSOLE_ECHO("ls_dr learntest: %d doors moved, one removed (%s); put back shortly\n", moved, pGone ? "yes" : "none to remove");
		}
		else
		{
			CONSOLE_ECHO("ls_dr learntest: %d doors moved; changing map before they're put back\n", moved);
			char cmd[96];
			Q_snprintf(cmd, sizeof(cmd), "changelevel %s\n", STRING(gpGlobals->mapname));
			SERVER_COMMAND(cmd);
		}
		return;
	}
	// ls_dr floor <x0> <y0> <x1> <y1> <z> [step]: the floor along a line, by the learner's ground search from z down 400 (runs of
	// one height and what they are)
	if (CMD_ARGC() >= 7 && FStrEq(CMD_ARGV(1), "floor"))
	{
		Vector a(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(6))), b(Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)), Q_atof(CMD_ARGV(6)));
		float step = CMD_ARGC() >= 8 ? Q_max(1.0f, float(Q_atof(CMD_ARGV(7)))) : 4.0f;
		DeadlyHurts(s_learnHurts);
		bool was = s_lsCourseLearning;
		s_lsCourseLearning = true;
		float len = (b - a).Make2D().Length();
		float runZ = -99999.0f, runFrom = 0.0f;
		const char *runWhat = "";
		bool runDeadly = false;
		for (float t = 0.0f; t <= len + 0.01f; t += step)
		{
			Vector q = a + (b - a) * (len > 0.0f ? t / len : 0.0f);
			float z = -99999.0f;
			Vector n;
			edict_t *hit = nullptr;
			bool g = GroundBelow(q, 400.0f, &z, &n, &hit);
			const char *what = g ? (hit ? STRING(hit->v.targetname)[0] ? STRING(hit->v.targetname) : STRING(hit->v.classname) : "?") : "none";
			bool dl = g && DeadlyAt(s_learnHurts, Vector(q.x, q.y, z));
			if (t == 0.0f || Q_fabs(z - runZ) > 0.5f || Q_strcmp(what, runWhat) || dl != runDeadly)
			{
				if (t > 0.0f)
					CONSOLE_ECHO("  %.0f..%.0f: z %.0f %s%s\n", runFrom, t - step, runZ, runWhat, runDeadly ? " (deadly)" : "");
				runFrom = t;
				runZ = z;
				runWhat = what;
				runDeadly = dl;
			}
		}
		CONSOLE_ECHO("  %.0f..%.0f: z %.0f %s%s (line %.0f %.0f -> %.0f %.0f)\n", runFrom, len, runZ, runWhat, runDeadly ? " (deadly)" : "", a.x, a.y, b.x, b.y);
		s_lsCourseLearning = was;
		return;
	}
	// ls_dr crawl <x> <y> <z> <dir>: the low-passage check from a floor spot
	if (CMD_ARGC() >= 6 && FStrEq(CMD_ARGV(1), "crawl"))
	{
		TrainsAside trainsAside;
		Vector p(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)));
		Vector2D d;
		DirectionToVector2D((NavDirType)(Q_atoi(CMD_ARGV(5)) & 3), &d);
		DeadlyHurts(s_hurts);
		CNavArea *A = TheNavAreaGrid.GetNavArea(&p), *B = nullptr;
		CONSOLE_ECHO("ls_dr crawl from %.0f %.0f %.0f:\n", p.x, p.y, p.z);
		LsDrCrawl(p, d, A, &B, true);
		return;
	}
	// ls_dr ledge <x> <y> <z>: every touching area 20-56 units above the area at a spot, and whether a
	// jump climbs onto it (which check fails); ledges are linked at map start when it does
	if (CMD_ARGC() >= 5 && FStrEq(CMD_ARGV(1), "ledge"))
	{
		Vector p(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)));
		CNavArea *A = TheNavAreaGrid.GetNavArea(&p);
		if (!A)
			A = TheNavAreaGrid.GetNearestNavArea(&p);
		if (!A)
		{
			CONSOLE_ECHO("ls_dr ledge: no area at %.0f %.0f %.0f\n", p.x, p.y, p.z);
			return;
		}
		static const char *why[] = { "climbs", "not side by side", "not 20-56 up", "already linked", "deadly on top", "no room on top (crouched)", "the way up is blocked (crouched)" };
		const Extent *ea = A->GetExtent();
		CONSOLE_ECHO("ls_dr ledge from area #%d (%.0f %.0f - %.0f %.0f, z %.0f):\n", A->GetID(), ea->lo.x, ea->lo.y, ea->hi.x, ea->hi.y, A->GetCenter()->z);
		int shown = 0;
		for (CNavArea *B : TheNavAreaList)
		{
			if (B == A)
				continue;
			const Extent *eb = B->GetExtent();
			float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
			if (dx > 4.0f || dy > 4.0f || Q_fabs(B->GetCenter()->z - A->GetCenter()->z) > 80.0f)
				continue;
			int r = LedgeClimb(A, B, nullptr, nullptr);
			bool seam = r != 0 && SeamWalk(A, B);
			CONSOLE_ECHO("  -> #%d (%.0f %.0f - %.0f %.0f, z %.0f): %s%s%s\n", B->GetID(), eb->lo.x, eb->lo.y, eb->hi.x, eb->hi.y, B->GetCenter()->z, why[r],
				seam ? "; a walkable seam (linked)" : "", A->IsConnected(B, NUM_DIRECTIONS) ? "; linked" : "");
			if (++shown >= 16)
				break;
		}
		return;
	}
	// ls_dr lanes <x> <y> <r>: every lane with a point within r of a spot - its areas, kind, room and points
	if (CMD_ARGC() >= 5 && FStrEq(CMD_ARGV(1), "lanes"))
	{
		Vector2D c(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)));
		float rad = Q_atof(CMD_ARGV(4));
		for (size_t k = 0; k < s_squeezes.size(); k++)
		{
			const Squeeze &q = s_squeezes[k];
			bool near = false;
			for (const Vector &p : q.pts)
				near = near || (p.Make2D() - c).IsLengthLessThan(rad);
			if (!near)
				continue;
			char line[1024];
			int n = Q_snprintf(line, sizeof(line), "ls_dr lane %d: #%d -> #%d%s%s%s room %.1f:", int(k), q.from >= 0 ? s_areas[q.from]->GetID() : -1, q.to >= 0 ? s_areas[q.to]->GetID() : -1,
				q.swim ? " swim" : "", q.dive ? " dive" : "", q.beam ? " beam" : "", q.room);
			for (const Vector &p : q.pts)
				if (n < int(sizeof(line)) - 24)
					n += Q_snprintf(line + n, sizeof(line) - n, " (%.0f %.0f %.0f)", p.x, p.y, p.z);
			CONSOLE_ECHO("%s\n", line);
		}
		return;
	}
	// ls_dr path: every runner's path near it, the jump armed and where it's steering
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "path"))
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && p->IsBot() && p->IsAlive())
				static_cast<CCSBot *>(p)->LsDrDumpPath();
		}
		return;
	}
	// ls_dr route [bot index]: each runner's whole path, step by step: walking distance, area cost (deathrun x Death Race
	// crates), link cost, how the step is linked (crate wall, lane), and the running total
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "route"))
	{
		int only = CMD_ARGC() >= 3 ? Q_atoi(CMD_ARGV(2)) : 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot() || !p->IsAlive() || p->m_iTeam != CT || (only && i != only))
				continue;
			CCSBot *b = static_cast<CCSBot *>(p);
			float total = 0.0f;
			CONSOLE_ECHO("ls_dr route #%d at %.0f %.0f %.0f, path %d/%d:\n", i, p->pev->origin.x, p->pev->origin.y, p->pev->origin.z, b->LsPathIndex(), b->LsPathLength());
			for (int k = 1; k < b->LsPathLength(); k++)
			{
				CNavArea *A = b->LsPathArea(k - 1), *B = b->LsPathArea(k);
				if (!A || !B)
					continue;
				float dist = (*B->GetCenter() - *A->GetCenter()).Length();
				float ac = LsDrAreaCost(B), dc = LsDraceAreaCost(b, B, A), lc = LsDrLinkCost(B, A);
				int ia = Index(A), ib = Index(B), cl = CrateLinkOf(ia, ib), sq = -1;
				for (size_t q = 0; q < s_squeezes.size() && sq < 0; q++)
					if (s_squeezes[q].from == ia && s_squeezes[q].to == ib)
						sq = int(q);
				float step = dist * ac * dc + lc;
				total += step;
				if (b->LsBadArea(B))
				{
					total += step * 19.0f;	// (the path cost's x20 on a bad area's walk, roughly)
					step *= 20.0f;
				}
				CONSOLE_ECHO("  %d: #%u -> #%u dist %.0f area %.2f x %.2f link %.0f = %.0f (sum %.0f)%s%s%s toEnd %.0f\n", k, A->GetID(), B->GetID(), dist, ac, dc, lc, step, total,
					cl >= 0 ? (CrateLinkExtra(ia, ib) >= DRACE_WALL_COST ? " DEATH WALL" : " crate link") : "", sq >= 0 ? " lane" : "", b->LsBadArea(B) ? " BAD x20" : "", ib >= 0 ? s_toEnd[ib] : -1.0f);
			}
		}
		return;
	}
	// ls_dr ents <x> <y> <z> <r>: entities round a spot, their solid type and box (a trigger's state)
	if (CMD_ARGC() >= 6 && FStrEq(CMD_ARGV(1), "ents"))
	{
		Vector p(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)));
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityInSphere(pEnt, p, Q_atof(CMD_ARGV(5)))) != nullptr)
			CONSOLE_ECHO("  #%d %s '%s' solid %d movetype %d box %.0f %.0f %.0f .. %.0f %.0f %.0f effects %d\n", pEnt->entindex(), STRING(pEnt->pev->classname),
				STRING(pEnt->pev->targetname), pEnt->pev->solid, pEnt->pev->movetype, pEnt->pev->absmin.x, pEnt->pev->absmin.y, pEnt->pev->absmin.z,
				pEnt->pev->absmax.x, pEnt->pev->absmax.y, pEnt->pev->absmax.z, pEnt->pev->effects);
		return;
	}
	if (!Ready())
	{
		CONSOLE_ECHO("ls_dr: no course (bot_ls_deathrun %s, deathrun map %d, nav areas %d)\n", cv_bot_ls_deathrun.string, LsDrMapName() ? 1 : 0, int(TheNavAreaList.size()));
		return;
	}
	// ls_dr at <x> <y> <z>...: the area at each spot - the course's distance to it (-1: not reached), deadly, where it leads
	if (CMD_ARGC() >= 5 && FStrEq(CMD_ARGV(1), "at"))
	{
		for (int k = 2; k + 2 < CMD_ARGC(); k += 3)
		{
			Vector p(Q_atof(CMD_ARGV(k)), Q_atof(CMD_ARGV(k + 1)), Q_atof(CMD_ARGV(k + 2)));
			CNavArea *A = TheNavAreaGrid.GetNavArea(&p);
			int i = Index(A);
			if (i < 0)
			{
				CONSOLE_ECHO("ls_dr at %.0f %.0f %.0f: no area\n", p.x, p.y, p.z);
				continue;
			}
			CONSOLE_ECHO("ls_dr at %.0f %.0f %.0f: area #%d prog %.0f (T side %.0f) deadly %d, leads to", p.x, p.y, p.z, A->GetID(), s_prog[i], s_progT[i], int(s_deadly[i]));
			for (int j : s_out[i])
				CONSOLE_ECHO(" #%d(%.0f)", s_areas[j]->GetID(), s_prog[j]);
			CONSOLE_ECHO("\n");
		}
		return;
	}
	CONSOLE_ECHO("ls_dr: course end %.0f %.0f %.0f at %.0f units, %d areas reached of %d, %d teleport links, %d deaths remembered\n",
		s_end.x, s_end.y, s_end.z, s_course, int(std::count_if(s_prog.begin(), s_prog.end(), [](float v) { return v >= 0.0f; })),
		int(s_areas.size()), int(s_teles.size()), int(s_deaths.size()));
	// (how the course meets the terrorist's side: his start reached from the runners' over the course, and how far the
	// course's end is from anywhere he can walk to - a finished course comes out where he is)
	{
		float nearT = -1.0f;
		for (size_t i = 0; i < s_areas.size(); i++)
			if (s_progT[i] >= 0.0f)
			{
				float d = (*s_areas[i]->GetCenter() - s_end).Length();
				if (nearT < 0.0f || d < nearT)
					nearT = d;
			}
		int bothSides = 0;
		for (size_t i = 0; i < s_areas.size(); i++)
			if (s_prog[i] >= 0.0f && s_progT[i] >= 0.0f)
				bothSides++;
		CONSOLE_ECHO("ls_dr: terrorist start %s from the runners' start; course end %.0f units from his side; %d areas both sides reach; %d deadly areas\n",
			(s_tStartIdx >= 0 && s_prog[s_tStartIdx] >= 0.0f) ? "reached" : "not reached", nearT, bothSides, int(std::count(s_deadly.begin(), s_deadly.end(), 1)));
		CONSOLE_ECHO("ls_dr: terrorist start area #%d, %d areas his side reaches\n", s_tStartIdx >= 0 ? s_areas[s_tStartIdx]->GetID() : -1,
			int(std::count_if(s_progT.begin(), s_progT.end(), [](float v) { return v >= 0.0f; })));
		for (size_t i = 0; i < s_traps.size() && i < 3; i++)
			CONSOLE_ECHO("  trap %d spot %.0f %.0f %.0f area #%d (his side %d)\n", int(i), s_traps[i].spot.x, s_traps[i].spot.y, s_traps[i].spot.z,
				s_traps[i].spotIdx >= 0 ? s_areas[s_traps[i].spotIdx]->GetID() : -1, s_traps[i].spotIdx >= 0 && s_progT[s_traps[i].spotIdx] >= 0.0f ? 1 : 0);
	}
	for (size_t i = 0; i < s_traps.size(); i++)
	{
		const Trap &t = s_traps[i];
		CONSOLE_ECHO("  trap %d: button %.0f %.0f %.0f, %d parts, progress %.0f, terrorist %s, kills %d%s\n", int(i), t.btn.x, t.btn.y, t.btn.z,
			t.partCount, t.progress, t.reachT ? "gets there" : "can't get there", t.kills, t.usedThisRound ? ", used" : "");
	}
	for (const Death &d : s_deaths)
		CONSOLE_ECHO("  death x%d at %.0f %.0f %.0f (%s)\n", d.count, d.at.x, d.at.y, d.at.z, d.trap ? "trap" : "fall/hazard");
}

void CCSBot::LsDrAvoidAhead()
{
	const CNavArea *ahead = nullptr;
	for (int k = m_pathIndex; k < m_pathLength && k <= m_pathIndex + 1 && !ahead; k++)
		if (m_path[k].area && m_path[k].area != m_lastKnownArea)
			ahead = m_path[k].area;
	if (ahead)
		LsForceBadArea(ahead, 20.0f);
	DestroyPath();
	LsWhy("deathrun: held at an edge, another way");
}

void CCSBot::LsDrPathBrief(char *buf, int n) const
{
	// (path index/length, the area it's on, the next point's area and where, where it steers, its state and why)
	int i = Q_min(m_pathIndex, m_pathLength - 1);
	if (m_pathLength <= 0 || i < 0)
		Q_snprintf(buf, n, "nopath area %d %s '%s'", m_lastKnownArea ? m_lastKnownArea->GetID() : -1, m_state ? m_state->GetName() : "-", m_lsWhy ? m_lsWhy : "");
	else
		Q_snprintf(buf, n, "p%d/%d area %d next %d at %.0f %.0f %.0f goal %.0f %.0f %s '%s'", m_pathIndex, m_pathLength, m_lastKnownArea ? m_lastKnownArea->GetID() : -1,
			m_path[i].area ? m_path[i].area->GetID() : -1, m_path[i].pos.x, m_path[i].pos.y, m_path[i].pos.z, m_goalPosition.x, m_goalPosition.y,
			m_state ? m_state->GetName() : "-", m_lsWhy ? m_lsWhy : "");
}

void CCSBot::LsDrCmdWatch(float yaw, float forward, float side, unsigned short buttons, int msec)
{
	float b[12];
	int nb = sscanf(cv_bot_ls_drcmd.string, "%f %f %f %f %f %f %f %f %f %f %f %f", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7], &b[8], &b[9], &b[10], &b[11]) / 4;
	const Vector &o = pev->origin;
	bool in = false;
	for (int k = 0; k < nb && !in; k++)
		in = o.x >= Q_min(b[4 * k], b[4 * k + 2]) && o.x <= Q_max(b[4 * k], b[4 * k + 2]) && o.y >= Q_min(b[4 * k + 1], b[4 * k + 3]) && o.y <= Q_max(b[4 * k + 1], b[4 * k + 3]);
	if (!in)
		return;
	int idx = entindex();
	const Runner &r = s_run[idx];
	float cy = yaw * float(M_PI / 180.0), cc = cosf(cy), cs = sinf(cy);
	Vector2D w(forward * cc + side * cs, forward * cs - side * cc);
	Vector2D w6(r.stF[6] * cc + r.stS[6] * cs, r.stF[6] * cs - r.stS[6] * cc), w5(r.stF[5] * cc + r.stS[5] * cs, r.stF[5] * cs - r.stS[5] * cc);
	CONSOLE_ECHO("drc %.3f %d %.1f %.1f %.1f v %.0f %.0f %.0f wl %d %s%s%s p %.0f y %.0f w %.0f %.0f (in %.0f %.0f cr %.0f %.0f) b %x ms %d sq %d/%d sw %d aim %.0f %.0f hop %.0f area %d '%s' '%s'\n",
		gpGlobals->time, idx, o.x, o.y, o.z, pev->velocity.x, pev->velocity.y, pev->velocity.z, int(pev->waterlevel),
		(pev->flags & FL_ONGROUND) ? "g" : "-", (pev->flags & FL_DUCKING) ? "d" : "-", (pev->flags & FL_WATERJUMP) ? "J" : "-",
		pev->v_angle.x, yaw, w.x, w.y, w5.x, w5.y, w6.x, w6.y, unsigned(buttons), msec, r.sqLink, r.sqAt, gpGlobals->time - r.swimAimAt < 0.3f ? 1 : 0,
		r.swimAim.x, r.swimAim.y, r.hopSpeed, m_lastKnownArea ? m_lastKnownArea->GetID() : -1, m_lookAtDesc ? m_lookAtDesc : "-", m_lsWhy ? m_lsWhy : "");
}

void CCSBot::LsDrDumpPath()
{
	int idx = entindex();
	const Runner &r = s_run[idx];
	CONSOLE_ECHO("#%d %s team %d at %.0f %.0f %.0f vel %.0f %.0f %.0f %s area #%d state %s why '%s' stuck %d goal %.0f %.0f %.0f\n", idx, STRING(pev->netname), m_iTeam,
		pev->origin.x, pev->origin.y, pev->origin.z, pev->velocity.x, pev->velocity.y, pev->velocity.z, (pev->flags & FL_ONGROUND) ? "ground" : "air",
		m_lastKnownArea ? m_lastKnownArea->GetID() : -1, m_state ? m_state->GetName() : "-", m_lsWhy ? m_lsWhy : "", m_isStuck ? 1 : 0,
		m_goalPosition.x, m_goalPosition.y, m_goalPosition.z);
	CONSOLE_ECHO("   armed %d takeoff %.0f %.0f landing %.0f %.0f %.0f edge %.0f hop %.0f climb %d tele %d back %.1f floorWait %.1f gaveUp #%d noWayJump %.1f waypoint %d\n",
		r.gapArmed ? 1 : 0, r.takeoff.x, r.takeoff.y, r.landing.x, r.landing.y, r.landing.z, r.edge, r.hopSpeed, r.climb ? 1 : 0, r.tele ? 1 : 0,
		Q_max(0.0f, r.backUntil - gpGlobals->time), r.floorWaitSince > 0.0f ? gpGlobals->time - r.floorWaitSince : 0.0f, r.gaveUpArea,
		Q_max(0.0f, r.noWayJumpUntil - gpGlobals->time), r.waypoint);
	CONSOLE_ECHO("   keys fwd %.0f side %.0f buttons %x %.2f ago, basevel %.0f %.0f, solid %d, lipRun %.1f\n", r.keyFwd, r.keySide, unsigned(r.keyBtn), gpGlobals->time - r.keyAt,
		pev->basevelocity.x, pev->basevelocity.y, int(pev->solid), Q_max(0.0f, r.lipRunUntil - gpGlobals->time));
	{
		// (what the engine got, after every drive, and what's in the way of the body along it: a runner pushing but not moving)
		float cy = r.cmdYaw * float(M_PI / 180.0), cc = cosf(cy), cs = sinf(cy);
		Vector2D w(r.cmdFwd * cc + r.cmdSide * cs, r.cmdFwd * cs - r.cmdSide * cc);
		TraceResult tr0, tr1;
		UTIL_TraceHull(pev->origin, pev->origin + Vector(0, 0, 0.1f), dont_ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, edict(), &tr0);
		Vector dir = w.IsLengthGreaterThan(1.0f) ? Vector(w.Normalize().x, w.Normalize().y, 0.0f) : Vector(0, 0, 0);
		UTIL_TraceHull(pev->origin, pev->origin + dir * 12.0f, dont_ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, edict(), &tr1);
		CBaseEntity *hit = tr1.pHit ? CBaseEntity::Instance(tr1.pHit) : nullptr;
		CBaseEntity *in = tr0.pHit ? CBaseEntity::Instance(tr0.pHit) : nullptr;
		CONSOLE_ECHO("   cmd fwd %.0f side %.0f yaw %.0f buttons %x msec %d %.2f ago: world move %.0f %.0f; flags%s%s%s maxspeed %.0f; here startsolid %d allsolid %d (%s); 12 along %.2f startsolid %d hit #%d %s '%s' plane %.2f %.2f\n",
			r.cmdFwd, r.cmdSide, r.cmdYaw, unsigned(r.cmdBtn), r.cmdMsec, gpGlobals->time - r.cmdAt, w.x, w.y,
			(pev->flags & FL_ONGROUND) ? " onground" : "", (pev->flags & FL_FROZEN) ? " FROZEN" : "", (pev->flags & FL_DUCKING) ? " ducking" : "", pev->maxspeed,
			tr0.fStartSolid ? 1 : 0, tr0.fAllSolid ? 1 : 0, in ? STRING(in->pev->classname) : "-",
			tr1.flFraction, tr1.fStartSolid ? 1 : 0, hit ? hit->entindex() : -1, hit ? STRING(hit->pev->classname) : "-", hit && hit->pev->targetname ? STRING(hit->pev->targetname) : "",
			tr1.vecPlaneNormal.x, tr1.vecPlaneNormal.y);
		CONSOLE_ECHO("   stages surf %.0f/%.0f ride %.0f/%.0f zeboost %.0f/%.0f zebeam %.0f/%.0f air %.0f/%.0f crates %.0f/%.0f swim %.0f/%.0f\n",
			r.stF[1], r.stS[1], r.stF[2], r.stS[2], r.stF[3], r.stS[3], r.stF[4], r.stS[4], r.stF[5], r.stS[5], r.stF[6], r.stS[6], r.stF[7], r.stS[7]);
	}
	CONSOLE_ECHO("   t %.2f armedAgo %.2f jumpedAgo %.2f hold %.2f airJump %d pathIndex %d/%d goalBy '%s' %.2f ago jumping %d\n", gpGlobals->time,
		gpGlobals->time - r.armedAt, gpGlobals->time - r.jumpedAt, Q_max(0.0f, r.holdUntil - gpGlobals->time), LsAirJumping(idx) ? 1 : 0,
		m_pathIndex, m_pathLength, r.goalBy, gpGlobals->time - r.goalByAt, IsJumping() ? 1 : 0);
	if (LsDraceOn())
	{
		char bad[96] = "";
		for (int i = 0; i < 4; i++)
			if (m_lsBadAreas[i] && gpGlobals->time < m_lsBadAreaUntil[i])
				Q_snprintf(bad + Q_strlen(bad), sizeof(bad) - Q_strlen(bad), " #%d(%.0f)", m_lsBadAreas[i]->GetID(), m_lsBadAreaUntil[i] - gpGlobals->time);
		CONSOLE_ECHO("   dr sqLink %d sqAt %d laneHeld %.1f (last %.1f ago) clear %.1f (last %.1f ago) maxspeed %.0f sac %.1f wallLink? hurdle %d bad:%s\n", r.sqLink, r.sqAt,
			r.laneHeldSince > 0.0f ? gpGlobals->time - r.laneHeldSince : 0.0f, gpGlobals->time - r.laneHeldAt, r.clearSince > 0.0f ? gpGlobals->time - r.clearSince : 0.0f,
			gpGlobals->time - r.clearLastAt, pev->maxspeed, Q_max(0.0f, r.sacrificeUntil - gpGlobals->time), r.hurdle ? 1 : 0, bad);
		CONSOLE_ECHO("   hole #%d %.1f ago '%s' found %d leg2 %d steer %.0f %.0f to %.0f %.0f; edge held %.1f ago\n", r.holeFor, gpGlobals->time - r.holeAt, r.holeWhy,
			r.holeFound ? 1 : 0, r.holeLeg2 ? 1 : 0, r.holeSteer.x, r.holeSteer.y, r.holeT.x, r.holeT.y, gpGlobals->time - r.edgeNoteAt);
	}
	for (int k = Q_max(0, m_pathIndex - 2); k < m_pathLength && k <= m_pathIndex + 5; k++)
		CONSOLE_ECHO("   %s%d: #%d how %d pos %.0f %.0f %.0f%s%s\n", k == m_pathIndex ? ">" : " ", k, m_path[k].area ? m_path[k].area->GetID() : -1, int(m_path[k].how),
			m_path[k].pos.x, m_path[k].pos.y, m_path[k].pos.z, m_path[k].ladder ? " ladder" : "", LsBadArea(m_path[k].area) ? " BAD" : "");
}

// ---- ls_drace -----------------------------------------------------------------------------------

// ls_drace: what the brain knows about this Death Race map - the finish buttons, the gates, the walls of death
// crates linked across, the crates by kind, the runners' crates this round (server console)
void LsDraceCommand()
{
	using namespace LsDr;
	if (!LsDraceOn())
	{
		CONSOLE_ECHO("ls_drace: off (bot_ls_deathrace needs 1, a deathrace_ map %d, nav areas %d)\n", LsDraceMap() ? 1 : 0, int(TheNavAreaList.size()));
		return;
	}
	if (!Ready())
	{
		CONSOLE_ECHO("ls_drace: no course on this nav (%d areas)\n", int(TheNavAreaList.size()));
		LsDraceCratesLine();
		return;
	}
	// ls_drace field <x> <y> <z> [radius]: the lane grid round a spot (a row per 8 units, north up): '#' a death crate's
	// margin, 'W' a wall or no standing room, ' ' no floor, '.' room off the nav, a letter the area (by id)
	// ls_drace liquid <x> <y> <z> <dx> <dy> <len>: along a line every 8 units, the floor under it, and where any func_water's
	// own brush is above that floor (its top and bottom, its kind) - the real burning volume, not the box round it
	if (CMD_ARGC() >= 8 && FStrEq(CMD_ARGV(1), "liquid"))
	{
		Vector o(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)));
		Vector2D d(Q_atof(CMD_ARGV(5)), Q_atof(CMD_ARGV(6)));
		float len = Q_atof(CMD_ARGV(7));
		d = d.IsLengthGreaterThan(0.01f) ? d.Normalize() : Vector2D(1, 0);
		for (float a = 0.0f; a <= len; a += 8.0f)
		{
			Vector q(o.x + d.x * a, o.y + d.y * a, o.z);
			float gz = -99999.0f;
			Vector gn;
			GroundBelow(q + Vector(0, 0, 64.0f), 400.0f, &gz, &gn);
			char line[256];
			int k = Q_snprintf(line, sizeof(line), "ls_drace liquid %.0f %.0f: floor %.0f", q.x, q.y, gz);
			for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr;)
			{
				if (q.x < pW->pev->absmin.x || q.x > pW->pev->absmax.x || q.y < pW->pev->absmin.y || q.y > pW->pev->absmax.y)
					continue;
				TraceResult tr;
				TRACE_MODEL(Vector(q.x, q.y, pW->pev->absmax.z + 8.0f), Vector(q.x, q.y, pW->pev->absmin.z - 8.0f), point_hull, pW->edict(), &tr);
				int kind = LsDraceWater(Vector(q.x, q.y, (pW->pev->absmin.z + pW->pev->absmax.z) * 0.5f));
				if (tr.flFraction < 1.0f)
					k += Q_snprintf(line + k, sizeof(line) - k, "; water #%d (%s) top %.0f", pW->entindex(),
						kind == CONTENTS_SLIME ? "slime" : kind == CONTENTS_LAVA ? "lava" : "water", tr.vecEndPos.z);
				else
					k += Q_snprintf(line + k, sizeof(line) - k, "; water #%d box only, no brush here", pW->entindex());
			}
			CONSOLE_ECHO("%s\n", line);
		}
		return;
	}
	if (CMD_ARGC() >= 5 && FStrEq(CMD_ARGV(1), "field"))
	{
		float cx = Q_atof(CMD_ARGV(2)), cy = Q_atof(CMD_ARGV(3)), cz = Q_atof(CMD_ARGV(4)), rad = CMD_ARGC() >= 6 ? Q_atof(CMD_ARGV(5)) : 160.0f;
		std::vector<int> field;
		for (int c = 0; c < LsDraceCrateCount(); c++)
		{
			Vector lo, hi;
			LsDraceCrateBox(c, &lo, &hi);
			if (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c) && hi.x > cx - rad - 64 && lo.x < cx + rad + 64 && hi.y > cy - rad - 64 && lo.y < cy + rad + 64)
				field.push_back(c);
		}
		LsDraceCratesSolid(false);
		for (float y = cy + rad; y >= cy - rad; y -= DRACE_CELL)
		{
			char row[256];
			int k = 0;
			for (float x = cx - rad; x <= cx + rad && k < 250; x += DRACE_CELL)
			{
				float gz;
				int v = DraceCell(field, x, y, cz, &gz);
				row[k++] = v == -2 ? ' ' : v == -3 ? '#' : v == -4 ? 'W' : v == -1 ? '.' : char('a' + s_areas[v]->GetID() % 26);
			}
			row[k] = 0;
			CONSOLE_ECHO("%6.0f %s\n", y, row);
		}
		LsDraceCratesSolid(true);
		CONSOLE_ECHO("ls_drace field: x from %.0f, 8 a column, %d death crates\n", cx - rad, int(field.size()));
		return;
	}
	// ls_drace dump: the brain's course into maps/<map>.drdump (area id, along, to the end; then its own links)
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "dump"))
	{
		char gd[64]{}, path[MAX_OSPATH];
		GET_GAME_DIR(gd);
		Q_snprintf(path, sizeof(path), "%s/maps/%s.drdump", gd, s_map);
		FILE *f = fopen(path, "wt");
		if (!f)
			return;
		for (size_t i = 0; i < s_areas.size(); i++)
			fprintf(f, "a %u %.0f %.0f %d\n", s_areas[i]->GetID(), s_prog[i], s_toEnd[i], int(s_deadly[i]));
		for (size_t i = 0; i < s_areas.size(); i++)
			for (int j : s_out[i])
				fprintf(f, "l %u %u %d\n", s_areas[i]->GetID(), s_areas[j]->GetID(), CrateLinkOf(int(i), j) >= 0 ? 1 : 0);
		for (const Squeeze &q : s_squeezes)
		{
			fprintf(f, "s %u %u", s_areas[q.from]->GetID(), s_areas[q.to]->GetID());
			for (const Vector &p : q.pts)
				fprintf(f, " %.0f %.0f", p.x, p.y);
			fprintf(f, "\n");
		}
		for (const CrateLink &l : s_crateLinks)
			fprintf(f, "c %u %u %d %.0f %.0f\n", s_areas[l.from]->GetID(), s_areas[l.to]->GetID(), l.hurdle ? 1 : 0, l.at.x, l.at.y);
		fprintf(f, "e %.0f %.0f %.0f\n", s_end.x, s_end.y, s_end.z);
		fclose(f);
		CONSOLE_ECHO("ls_drace: course written to %s\n", path);
		return;
	}
	CONSOLE_ECHO("ls_drace: course %.0f units from the start to %.0f %.0f %.0f; %d areas reached of %d; %d teleport links\n", s_course, s_end.x, s_end.y, s_end.z,
		int(std::count_if(s_prog.begin(), s_prog.end(), [](float v) { return v >= 0.0f; })), int(s_areas.size()), int(s_teles.size()));
	for (size_t b = 0; b < s_finish.size(); b++)
	{
		const Finish &f = s_finish[b];
		CBaseEntity *pBtn = f.btn;
		Vector c = pBtn ? pBtn->Center() : Vector(0, 0, 0);
		CONSOLE_ECHO("  finish %d: button %.0f %.0f %.0f, pressed from %.0f %.0f %.0f, %s%s\n", int(b), c.x, c.y, c.z, f.spot.x, f.spot.y, f.spot.z,
			f.idx < 0 ? "no floor near it" : (f.reached ? UTIL_VarArgs("%.0f units along", s_prog[f.idx]) : "the nav doesn't get to it"), int(b) == s_finishPick ? " (the course's end)" : "");
	}
	for (size_t g = 0; g < s_gates.size(); g++)
	{
		const Gate &G = s_gates[g];
		CBaseEntity *pEnt = G.ent;
		CONSOLE_ECHO("  gate %d: %s '%s' at %.0f %.0f %.0f, %.0f units along, %s, %s\n", int(g), pEnt ? STRING(pEnt->pev->classname) : "?", pEnt ? STRING(pEnt->pev->targetname) : "?",
			G.mid.x, G.mid.y, G.mid.z, G.prog, G.trap >= 0 ? "opened by a button" : "no button opens it", GateShut(G) ? "shut" : "open");
		if (pEnt)
			CONSOLE_ECHO("    now %.0f %.0f %.0f .. %.0f %.0f %.0f, origin %.0f %.0f %.0f, angles %.0f %.0f %.0f\n", pEnt->pev->absmin.x, pEnt->pev->absmin.y, pEnt->pev->absmin.z,
				pEnt->pev->absmax.x, pEnt->pev->absmax.y, pEnt->pev->absmax.z, pEnt->pev->origin.x, pEnt->pev->origin.y, pEnt->pev->origin.z,
				pEnt->pev->angles.x, pEnt->pev->angles.y, pEnt->pev->angles.z);
	}
	int live = 0;
	for (const CrateLink &l : s_crateLinks)
		for (int c : l.crates)
			if (LsDraceCrateKind(c) == LSC_DEATH && LsDraceCrateLive(c))
			{
				live++;
				break;
			}
	CONSOLE_ECHO("  walls of death crates linked across: %d (%d still standing)\n", int(s_crateLinks.size() / 2), live / 2);
	LsDraceCratesLine();
}

// Death Race: this runner is on a duck-jump over death crates (armed, or in the air on it)
// (Death Race: on a dive through deep water to a hole in its floor - LsDraceDrive doesn't swim it up)
bool LsDrDiving(int idx)
{
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const LsDr::Runner &r = LsDr::s_run[idx];
	return r.sqLink >= 0 && size_t(r.sqLink) < LsDr::s_squeezes.size() && LsDr::s_squeezes[r.sqLink].dive && gpGlobals->time - r.armedAt < 0.5f;
}

// (Death Race: a runner cutting a lane's corner toward a death crate it misjudged - LsDraceDrive gives it no berth)
// (tests, trace 2: a Death Race runner's keys as sent, while a godmode leap or a surf climb has them - CBot::ExecuteCommand)
void LsDrKeysNote(CBasePlayer *bot, float forward, float strafe, unsigned short buttons, int msec)
{
	if (cv_bot_ls_trace.value <= 1.0f || !LsDraceOn() || !bot->IsBot() || bot->m_iTeam != CT)
		return;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	LsDr::Runner &r = LsDr::s_run[idx];
	float now = gpGlobals->time;
	bool stalled = cv_bot_ls_trace.value > 2.0f && (bot->pev->flags & FL_ONGROUND) && bot->pev->velocity.Make2D().IsLengthLessThan(5.0f);
	if (now >= r.leapCtlUntil && now >= r.surfUntil && !stalled)
		return;
	if (stalled && now >= r.leapCtlUntil && now >= r.surfUntil)
	{
		static float s_stallAt[MAX_CLIENTS + 1];
		if (now - s_stallAt[idx] < 1.0f)
			return;
		s_stallAt[idx] = now;
		static_cast<CCSBot *>(bot)->LsTraceNote(UTIL_VarArgs("drace: still - keys fwd %.0f side %.0f (in %.0f %.0f, own %.0f %.0f, edge %.0f %.0f) btn %d yaw %.0f maxspeed %.0f flags %d, lane %d at %d, hold %.2f s, brake %.2f s, gap armed %d",
			forward, strafe, r.kIn[0], r.kIn[1], r.kDK[0], r.kDK[1], r.kEG[0], r.kEG[1], int(buttons), bot->pev->v_angle.y, bot->pev->maxspeed, bot->pev->flags & (FL_FROZEN | FL_DUCKING), r.sqLink, r.sqAt, r.holdUntil - now,
			r.brakeUntil - now, int(r.gapArmed)));
		return;
	}
	static float s_noteAt[MAX_CLIENTS + 1];
	// (a leap's flight closely: every 40 ms for its first second and a half - against the flight it was judged by)
	bool flight = r.godLeap >= 0 && now - r.godLeapAt < 1.5f;
	if (now - s_noteAt[idx] < (flight ? 0.04f : 0.25f))
		return;
	s_noteAt[idx] = now;
	static_cast<CCSBot *>(bot)->LsTraceNote(UTIL_VarArgs("drace: keys fwd %.0f side %.0f btn %d msec %d yaw %.0f at %.0f %.0f %.0f vel %.0f %.0f %.0f maxspeed %.0f flags %d ground %d leapDir %.2f %.2f (%.2f s)",
		forward, strafe, int(buttons), msec, bot->pev->v_angle.y, bot->pev->origin.x, bot->pev->origin.y, bot->pev->origin.z, bot->pev->velocity.x, bot->pev->velocity.y, bot->pev->velocity.z, bot->pev->maxspeed,
		bot->pev->flags & (FL_FROZEN | FL_DUCKING), int((bot->pev->flags & FL_ONGROUND) != 0), r.leapDir.x, r.leapDir.y, r.leapDirUntil - now));
}

// Death Race: each runner's one misjudge a round near death crates - a weak runner's often, a reckless one's more, almost never a top
// player's - at a point along the course rolled at the round's start; LsDraceDrive drifts it toward the next crate it passes close to, a
// lane cuts a corner. The user's call, 2026-12-12: some break a death crate. It was a roll for every crate passed and every lane, tuned on
// simple (76 death crates, 9 lanes): on calle (234 crates, 161 lanes) a weak runner met one nearly every round and crate deaths were
// most of the deaths there, b130
bool LsDrSlipDue(int idx, CCSBot *me)
{
	using namespace LsDr;
	if (idx < 1 || idx > MAX_CLIENTS || !me || s_course <= 0.0f)
		return false;
	Runner &r = s_run[idx];
	int seed = int(CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f);
	if (r.slipRound != seed)
	{
		r.slipRound = seed;
		r.slipDone = false;
		r.slipCrate = -1;
		unsigned int h = unsigned(idx * 2654435761u) ^ unsigned(seed * 9973u) ^ 0x2545f491u;
		h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
		float roll = float(h % 100000u) / 100000.0f;
		float sk = me->LsSkill(), ag = me->LsAggro();
		float pr = 6.5f * LsDraceMisjudgeP(me, 1.0f);	// (c12: track A's skill curve - none for the best, more for the reckless - as one slip a round, density-free)
		(void)sk; (void)ag;
		r.slipAt = roll < pr ? 0.05f + 0.9f * float((h >> 7) % 1000u) / 1000.0f : -1.0f;
		if (r.slipAt >= 0.0f && cv_bot_ls_trace.value > 0.0f)
			me->LsTraceNote(UTIL_VarArgs("drace: this round's misjudge near death crates at %.0f%% of the course (skill %.2f, aggro %.2f)", r.slipAt * 100.0f, sk, ag));
	}
	if (r.slipDone || r.slipAt < 0.0f)
		return false;
	float te = DraceToEnd(me);
	return te >= 0.0f && 1.0f - te / s_course >= r.slipAt;
}

// (LsDraceDrive: the crate this runner's slip drifts it toward - picked once, the first close to it when the slip is due; spent once
// it's past it)
int LsDrSlipCrate(int idx, CCSBot *me, int near, float dist)
{
	using namespace LsDr;
	if (idx < 1 || idx > MAX_CLIENTS)
		return -1;
	Runner &r = s_run[idx];
	if (r.slipCrate >= 0)
	{
		if (r.slipCrate == near && dist > 60.0f)
		{
			r.slipCrate = -1;
			r.slipDone = true;
		}
		return r.slipCrate;
	}
	if (dist < 30.0f && LsDrSlipDue(idx, me))
	{
		r.slipCrate = near;
		if (cv_bot_ls_trace.value > 0.0f)
			me->LsTraceNote(UTIL_VarArgs("drace: misjudges death crate #%d", near));
	}
	return r.slipCrate;
}

bool LsDrMisjudging(int idx)
{
	return idx >= 1 && idx <= MAX_CLIENTS && gpGlobals->time < LsDr::s_run[idx].sqMissUntil;
}

bool LsDrHurdleOn(int idx)
{
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Runner &r = s_run[idx];
	float now = gpGlobals->time;
	if (r.godLeap >= 0 && now - r.godLeapAt < 3.0f)
		return true;	// (a leap through a godmode crate: the leap's own line)
	// (not while it's held - waiting for a leap or a lane ahead with a duck-jump armed behind: no berth from the crates it stood 9 from, and a
	// bump from the queue put calle's deck runner into crate #90, b148)
	return r.hurdle && ((now - r.armedAt < 0.4f && now >= r.holdUntil) || now - r.jumpedAt < 1.2f);
}

// Death Race: on a way through death crates, the room it has from them (the steering margin keeps within it); -1 not on one
// (Death Race: on its way to open a wall by walking into it, or walking in - for the round summary: a death then is a sacrifice)
bool LsDrSacrificeActive(int idx)
{
	return idx >= 1 && idx <= MAX_CLIENTS && gpGlobals->time < s_run[idx].sacrificeUntil;
}

bool LsDrSacrificing(int idx)
{
	return idx >= 1 && idx <= MAX_CLIENTS && gpGlobals->time < s_run[idx].sacrificeUntil && s_run[idx].sacrificeIn;
}

// Death Race: a step from one area to the next along a lane (a squeeze, a beam, a dive): the lane was made clear of
// the death crates by a margin, so the crates round the far area aren't its cost - LsDraceAreaCost (toronto's maze:
// its freeze-crate lane priced at up to 30 times its length for the death crates either side, and the runners took
// a wall of death crates instead)
// (Death Race) A path point through an opening between two areas where a standing body has no floor - an area's edge laid over a hole
// the world doesn't floor (toronto's big room: area 99 reaches 11 past the floor at its corner with the column, and the point into it
// from the column, at x -1325, was over the pit; runners rounded "the hole" from the column's foot and the edge guard held them there,
// three real stuck a round, P9/P10): moved along the opening, a little past its ends too, to the nearest spot a body stands on
void CCSBot::LsDrFloorPortalPoint(const CNavArea *from, const CNavArea *to, NavDirType dir, Vector *pos)
{
	using namespace LsDr;
	if (!LsDraceOn() || m_iTeam != CT || !from || !to || dir >= NUM_DIRECTIONS)
		return;
	auto stands = [&](float x, float y, float z) -> bool {
		TraceResult tr;
		Vector top(x, y, z + HalfHumanHeight + 18.0f), bot(x, y, z + HalfHumanHeight - StepHeight - 2.0f);
		// (a floor that breaks at a touch isn't one to stand on: the world's floor beside it, toronto's column corner)
		std::vector<edict_t *> off;
		for (int ei : DraceTouchFloors())
			if (DraceTouchFloorLive(ei))
			{
				off.push_back(INDEXENT(ei));
				INDEXENT(ei)->v.solid = SOLID_NOT;
			}
		UTIL_TraceHull(top, bot, ignore_monsters, human_hull, nullptr, &tr);
		for (edict_t *e : off)
			e->v.solid = SOLID_BSP;
		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
			return false;
		// (and no more than a step up from the floor it comes from: abo's finish beam rises past the area beside it, and the point
		// onto it from there was 24 up its side - a runner pushed into the side for the round, X11)
		if (tr.vecEndPos.z - HalfHumanHeight > z + StepHeight)
			return false;
		return !DeadlyAt(s_hurts, Vector(x, y, tr.vecEndPos.z - HalfHumanHeight));
	};
	const Extent *ea = from->GetExtent(), *eb = to->GetExtent();
	// (only between areas side by side at one height - a gap's or a drop's point is over nothing on purpose)
	float sep = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
	if (sep > 2.0f || Q_fabs(to->GetZ(pos) - from->GetZ(pos)) > StepHeight)
		return;
	// (nor on a slope: an area's plane there is only roughly the floor, which can stand a step or more over it - abo's 27-degree slope west
	// of its second pool had its points moved along its edges, and the runners came down it into the corner by the crate row's drop, X12-X14)
	auto steep = [](const CNavArea *A) {
		const Extent *e = A->GetExtent();
		float span = Q_min(e->hi.x - e->lo.x, e->hi.y - e->lo.y);
		if (span < 40.0f)
			return false;	// (a small area's tilt is the nav's rounding, not a slope)
		float z[4] = { A->GetZ(e->lo.x, e->lo.y), A->GetZ(e->hi.x, e->lo.y), A->GetZ(e->lo.x, e->hi.y), A->GetZ(e->hi.x, e->hi.y) };
		float zlo = Q_min(Q_min(z[0], z[1]), Q_min(z[2], z[3])), zhi = Q_max(Q_max(z[0], z[1]), Q_max(z[2], z[3]));
		return zhi - zlo > 0.4f * span;
	};
	if (steep(from) || steep(to))
		return;
	if (stands(pos->x, pos->y, pos->z))
		return;
	bool alongX = (dir == NORTH || dir == SOUTH);
	float lo = alongX ? Q_max(ea->lo.x, eb->lo.x) : Q_max(ea->lo.y, eb->lo.y), hi = alongX ? Q_min(ea->hi.x, eb->hi.x) : Q_min(ea->hi.y, eb->hi.y);
	float at = alongX ? pos->x : pos->y;
	for (float o = 4.0f; o <= 64.0f; o += 4.0f)
		for (int sgn = -1; sgn <= 1; sgn += 2)
		{
			float v = at + sgn * o;
			if (v < lo - 12.0f || v > hi + 12.0f)
				continue;
			float x = alongX ? v : pos->x, y = alongX ? pos->y : v;
			float z = from->GetZ(x, y);
			if (stands(x, y, z))
			{
				pos->x = x;
				pos->y = y;
				pos->z = z;
				return;
			}
		}
}

// (Death Race) the least room of the beam walks (over slime or lava, or up to a finish) from area index ia to ib; -1 none
float LsDrBeamRoom(int ia, int ib)
{
	if (ia < 0 || ib < 0 || !LsDraceOn() || s_squeezes.empty())
		return -1.0f;
	static std::map<std::pair<int, int>, float> s_beams;
	static int s_beamsGen = -1;
	static size_t s_beamsN = 0;
	if (s_beamsGen != s_sqGen || s_beamsN != s_squeezes.size())
	{
		s_beamsGen = s_sqGen;
		s_beamsN = s_squeezes.size();
		s_beams.clear();
		for (const Squeeze &q : s_squeezes)
		{
			if (!q.beam)
				continue;
			auto key = std::make_pair(q.from, q.to);
			auto it = s_beams.find(key);
			// (the roomiest of the walks the pair has: the lane walked is the pair's - LsDrPathTick picks among them)
			if (it == s_beams.end() || q.room > it->second)
				s_beams[key] = q.room;
		}
	}
	auto it = s_beams.find(std::make_pair(ia, ib));
	return it == s_beams.end() ? -1.0f : it->second;
}

bool LsDrLaneLink(const CNavArea *from, const CNavArea *to)
{
	if (!from || !to || !LsDraceOn() || s_squeezes.empty())
		return false;
	static std::set<std::pair<int, int>> s_lanes;
	static int s_lanesGen = -1;
	static size_t s_lanesN = 0;
	if (s_lanesGen != s_sqGen || s_lanesN != s_squeezes.size())
	{
		s_lanesGen = s_sqGen;
		s_lanesN = s_squeezes.size();
		s_lanes.clear();
		for (const Squeeze &q : s_squeezes)
			s_lanes.insert(std::make_pair(q.from, q.to));
	}
	int ia = Index(from), ib = Index(to);
	return ia >= 0 && ib >= 0 && s_lanes.count(std::make_pair(ia, ib)) > 0;
}

// (Death Race) where a runner on a lane steers now - the lane's point it makes for (LsDraceDrive: no berth from a crate wider than that
// point's own room from it)
bool LsDrLaneTarget(int idx, Vector *at)
{
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Runner &r = s_run[idx];
	if (r.sqLink < 0 || size_t(r.sqLink) >= s_squeezes.size() || gpGlobals->time - r.armedAt > 0.4f || !r.tele || s_navLoads != g_lsNavLoads)
		return false;
	*at = r.landing;
	return true;
}

float LsDrSqueezeRoom(int idx)
{
	if (idx < 1 || idx > MAX_CLIENTS)
		return -1.0f;
	const Runner &r = s_run[idx];
	if (gpGlobals->time < r.doorRoomUntil)
		return Q_max(0.5f, r.doorRoom);
	if (r.sqLink < 0 || size_t(r.sqLink) >= s_squeezes.size() || gpGlobals->time - r.armedAt > 0.4f || s_navLoads != g_lsNavLoads)
		return -1.0f;
	// (on its way to the lane's mouth, not in it yet: the full margin - a runner coming back from an uzi crate cut
	// the corner of calle's #10 to the mouth with the lane's half unit of room as its margin, twice)
	const Squeeze &q = s_squeezes[r.sqLink];
	CBasePlayer *p = UTIL_PlayerByIndex(idx);
	// (but near it, the lane's own room: toronto's maze-top lane starts 4 from death crate #130 for the body - held off it by the full margin,
	// 11, runners never came within 10 of the mouth to get the lane's room, and stood there pushing, 5-10 a round, M13-N3)
	if (p && r.sqAt <= 0 && !q.pts.empty() && (p->pev->origin - q.pts[0]).Make2D().IsLengthGreaterThan(LsDraceOn() ? 36.0f : 10.0f))
		return -1.0f;
	return q.room;
}

#include "cs_bot_ls_deathrun_ze9.inl"
