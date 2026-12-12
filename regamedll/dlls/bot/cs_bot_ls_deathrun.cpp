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

cvar_t cv_bot_ls_deathrun = { "bot_ls_deathrun", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_nav_course = { "bot_ls_nav_course", "1", FCVAR_SERVER, 1.0f, nullptr };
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
cvar_t cv_bot_ls_drtest = { "bot_ls_drtest", "0", FCVAR_SERVER, 0.0f, nullptr };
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
cvar_t cv_bot_ls_drtest2 = { "bot_ls_drtest2", "0", FCVAR_SERVER, 0.0f, nullptr };
// (bot_ls_drtest3: more of the same, a bit a fix - 1 a hole ahead is only looked for short of a next path point that has floor (temple's
// strip: that point sits in its third hole, 200 on), 2 a jump at a gap ahead must land in an area nearer the end, never further along
// the one it's on, 4 a hop onto still floor goes at any pace in its leeway, even short of the far floor's lip, 8 a full jump off a
// small block finds it small only with no floor 44 behind (not 64), 16 a jump at a gap ahead is judged at the usual six paces only,
// 32 waited at a hole too long, it goes on with no jump of its own rather than the best one there is, 64 a runner inside a brush
// (a trap's door shut on it) isn't put beside it - cs_bot_ls_snipe.cpp, 128 a runner stranded off the nav with no headway for 12 s
// doesn't type kill, 256 Zombie Escape runs deathrun's gap code, not cut9's own (cs_bot_ls_deathrun_ze9.inl))
cvar_t cv_bot_ls_drtest3 = { "bot_ls_drtest3", "0", FCVAR_SERVER, 0.0f, nullptr };
// (bot_ls_drwatch "x y z r": with the trace on, every door, wall and breakable round that spot into the trace as "#ent" lines
// whenever its box or state changes, and each trap press - to see when a door really opens against the runners)
cvar_t cv_bot_ls_drwatch = { "bot_ls_drwatch", "", FCVAR_SERVER, 0.0f, nullptr };
// (bot_ls_drframes "x0 y0 x1 y1": with the trace on, every frame of a runner inside that box into the trace as a "#fr" line - where,
// how fast, the keys it went out with, what the gap code has armed, the holds, brakes and the edge guard - to see a jump go wrong)
cvar_t cv_bot_ls_drframes = { "bot_ls_drframes", "", FCVAR_SERVER, 0.0f, nullptr };
// (bot_ls_dr_linkms: ms a frame for the gap links' edge search worked out ahead, 0 none ahead; bot_ls_dr_linkms_wait: while a runner
// waits at one not worked out yet)
cvar_t cv_bot_ls_dr_linkms = { "bot_ls_dr_linkms", "0.5", FCVAR_SERVER, 0.5f, nullptr };		// ms a frame for the edge search ahead
cvar_t cv_bot_ls_dr_linkms_wait = { "bot_ls_dr_linkms_wait", "3", FCVAR_SERVER, 3.0f, nullptr };	// ...while a runner waits on one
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
extern cvar_t cv_bot_ls_nav_drop;	// (cs_bot_ls_mapio.cpp: teleport destinations, bot_ls_mapio)

// A deathrun map by its name (the plugins' own test: "deathrun" anywhere, or a dr_ prefix)
// A nav area no body fits in, standing or ducked, anywhere across it - inside the world or a fixed wall: starwars' channel past the laser
// has areas generated up the sides of rocks (their floors read as slopes into solid rock); the course and paths went through them and
// runners pressed into the rock till the slime came up. Opt-in (drtest 256): with it starwars has no way west past the rock at all
// (func_wall rock floor to above head height across the channel, x -112..-72) - the real way on there is unknown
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
	// (and with the map I/O on - the Fun mode: fun maps are built from teleports and doors too)
	return v >= 2.0f || (v >= 1.0f && (LsDrMapName() || LsIoLearn()));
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
	return cv_bot_ls_deathrun.value > 0.0f && LsDrMapName() && !TheNavAreaList.empty();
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

namespace LsDr
{

struct Box { Vector lo, hi; };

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
		if (floor.x >= b.lo.x - pad && floor.x <= b.hi.x + pad && floor.y >= b.lo.y - pad && floor.y <= b.hi.y + pad && floor.z <= b.hi.z + 2.0f
			&& floor.z + HumanHeight >= b.lo.z - 2.0f)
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
static std::vector<int> s_ioSeeded;			// teleport destinations seeded for the map I/O (bot_ls_mapio)
static int s_gapSeeds = 0, s_teleSeeds = 0;

// The ground under a point, by a trace down from it (doors that are floors count)
static bool GroundBelow(const Vector &from, float depth, float *z, Vector *normal, edict_t **hit = nullptr)
{
	TraceResult tr;
	Vector to = from - Vector(0, 0, depth);
	edict_t *ignore = nullptr;
	Vector start = from;
	for (int tries = 0; tries < 4; tries++)
	{
		UTIL_TraceLine(start, to, ignore_monsters, dont_ignore_glass, ignore, &tr);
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
struct LinkJump { int from, to; bool has; Vector takeoff, land; Vector2D d; float pace; bool tuck; };
static std::vector<LinkJump> s_linkJumps;	// the runtime's answer per link (its own jump's check, then the edge search's)
static std::vector<LinkJump> s_edgeDone;	// the edge search's per link, done ahead or asked for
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
	s_edgeDone.push_back(j.lj);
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
		return l->has ? l : nullptr;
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
	s_ioSeeded.clear();
	s_gapSeeds = s_teleSeeds = s_slideSeeds = s_bodySeeds = 0;
	s_slid.clear();
	s_bodyDone = false;
	s_body.clear();
	s_bodyAt = 0;
	s_lsCourseLearning = LsNavCourse();
	if (s_lsCourseLearning && LsDrMapName())
		LearnDoorsToRest();
	if (s_lsCourseLearning)
		DeadlyHurts(s_learnHurts);
	// (the gates the map opens - a door a button opens, a wall a trigger breaks, a wall that toggles away - opened
	// for the learning, so the floor past them is learned too: ze_nuke_v1's lower world lies past a wall its button
	// breaks, and was never learned. Not floors that break (slabs): their hole would be learned for the floor)
	if (s_lsCourseLearning)
	{
		int opened = 0;
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_breakable")) != nullptr;)
		{
			Vector sz = pEnt->pev->absmax - pEnt->pev->absmin;
			if (pEnt->pev->solid == SOLID_NOT || Q_min(sz.x, sz.y) > sz.z)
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

void LsCourseLinkAreas()
{
	using namespace LsDr;
	bool was = s_lsCourseLearning;
	s_lsCourseLearning = false;
	if (!was)
		return;
	int made = 0, noArea = 0, same = 0, already = 0, small = 0;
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
	for (const Link &l : s_learnLinks)
	{
		// (looked up a little way in from each end: a node on an area's edge can fall in the grid
		// cell next to it)
		Vector2D d;
		DirectionToVector2D((NavDirType)l.dir, &d);
		Vector a = l.from + Vector(-d.x * 6.0f, -d.y * 6.0f, 8.0f), b = l.to + Vector(d.x * 6.0f, d.y * 6.0f, 8.0f);
		CNavArea *from = TheNavAreaGrid.GetNavArea(&a);
		CNavArea *to = TheNavAreaGrid.GetNavArea(&b);
		// (one at the end's own height, not a floor far under it)
		if (to && !DrOff(1048576) && Q_fabs(to->GetZ(&b) - (b.z - 8.0f)) > StepHeight + 8.0f)
		{
			CNavArea *near = nullptr;
			float best = 1e9f;
			for (CNavArea *c : TheNavAreaList)
			{
				Vector cp;
				c->GetClosestPointOnArea(&b, &cp);
				float dd = (cp - b).Length();
				if (Q_fabs(cp.z - (b.z - 8.0f)) < StepHeight + 8.0f && dd < best)
				{
					best = dd;
					near = c;
				}
			}
			if (near && best < 48.0f)
				to = near;
		}
		if (!from)
			from = TheNavAreaGrid.GetNearestNavArea(&a);
		if (!to)
			to = TheNavAreaGrid.GetNearestNavArea(&b);
		if (from && (*from->GetCenter() - a).Make2D().IsLengthGreaterThan(400.0f))
			from = nullptr;
		if (to && (*to->GetCenter() - b).Make2D().IsLengthGreaterThan(400.0f))
			to = nullptr;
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
		from->ConnectTo(to, (NavDirType)l.dir);
		made++;
	}
	CONSOLE_ECHO("Loner-Strike: course learning: %d places past gaps, %d down slopes, %d where a body gets, %d teleport destinations, %d gaps found, %d linked (%d no area, %d same area, %d already linked); %d nodes looked across (%d past small floors' edges)\n",
		s_gapSeeds, s_slideSeeds, s_bodySeeds, s_teleSeeds, int(s_learnLinks.size()), made, noArea, same, already, int(std::count_if(s_scanned.begin(), s_scanned.end(), [](unsigned char c) { return c != 0; })), s_edgeSeeds);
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
static int s_pressOwner[160];			// (the runner a door's button is left to, by trap, and when it last was)
static float s_pressOwnerAt[160];
static std::set<std::pair<unsigned int, unsigned int>> s_runJumps;	// (area pairs a running jump links: not strafe-only)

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

struct DoorGapSeen { float at = -1.0f; int side = 0; bool open = false, duck = false; Vector through; };
static DoorGapSeen s_doorGap[64];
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
	if (seen.at == gpGlobals->time && seen.side == side)
	{
		*through = seen.through;
		*duck = seen.duck;
		return seen.open;
	}
	seen.at = gpGlobals->time;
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
	for (float w = lo[wx] + 16.0f; w <= hi[wx] - 16.0f + 0.1f && found < 2; w += 8.0f)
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
	return spot;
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
static void Flood(int from, bool backwards, std::vector<float> &dist, std::vector<int> *parent)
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
			float nd = top.first + Dist(i, j);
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
						if (LsDrSeparated(area, dest) && (land - p).Make2D().Length() > 210.0f)
							LsAirLongAdd(area->GetID(), dest->GetID(), p, dv);
						lastTo = dest;
						continue;
					}
					// (in the course's own links, s_out, only when an average runner makes it: then the map's built for that
					// jump and the course goes on past it - dojo's stops short of it without, its runners going back and forth)
					area->ConnectTo(dest, (NavDirType)dir);
					if (LsAirLongAdd(area->GetID(), dest->GetID(), p, dv) == 2)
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
	s_endIdx = s_startIdx = s_tStartIdx = -1;
	s_course = 0.0f;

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
		if (!s_deadly[i] && DrOff(256) && AreaNoBody(s_areas[i]))
		{
			s_deadly[i] = 1;
			noBody++;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("Loner-Strike deathrun: no body fits in area #%d at %.0f %.0f %.0f\n", s_areas[i]->GetID(), s_areas[i]->GetCenter()->x, s_areas[i]->GetCenter()->y, s_areas[i]->GetCenter()->z);
		}
	}
	if (noBody)
		CONSOLE_ECHO("Loner-Strike deathrun: %d areas no body fits in, kept off\n", noBody);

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
	if (s_endIdx < 0 || s_course < 400.0f)
	{
		CONSOLE_ECHO("Loner-Strike deathrun: no course on the nav (%d areas reached from the CT start)\n", s_startIdx >= 0 ? 1 : 0);
		return;
	}
	s_end = *s_areas[s_endIdx]->GetCenter();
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
	Flood(s_endIdx, true, s_toEnd, &s_next);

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
	if (Q_strcmp(s_map, map) || s_navLoads != g_lsNavLoads || s_navFront != TheNavAreaList.front() || s_navSize != TheNavAreaList.size())
	{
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
	float hopTaken = 0.0f;			// the pace of the jump it's on (0: a full one)
	bool wasAir = false;
	float landedAt = -9.0f;			// (down on the ground again after being in the air)
	const char *goalBy = "";		// (ls_dr path: what last set its steering, and when)
	float goalByAt = 0.0f;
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
	if (!LsDrOn() || !Ready())
		return;
	// (the gap links' edge search, a piece at a time under the frame's budget)
	LsDrLinkStep();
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
			if (!byPlayer)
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
float LsDrLinkCost(const CNavArea *area, const CNavArea *fromArea)
{
	using namespace LsDr;
	if (!fromArea || !area)
		return 0.0f;
	const Extent *ea = fromArea->GetExtent(), *eb = area->GetExtent();
	float sep = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
	if (sep <= 10.0f)
		return 0.0f;
	int ia = Index(fromArea), ib = Index(area);
	for (const Tele &tl : s_teles)
		if (tl.from == ia && tl.to == ib)
			return 0.0f;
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
	return 250.0f + 2.0f * sep;
}

float LsDrAreaCost(const CNavArea *area)
{
	using namespace LsDr;
	int i = Index(area);
	if (i < 0)
		return 1.0f;
	if (s_deadly[i])
		return -1.0f;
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

	// (a watchdog over every reason at once: no headway on the course for 12 s - not waiting at the end, for a trap or a door
	// on purpose - and it takes another way; after two, it lets go of every hold and guard for a few seconds and tries the
	// way it's on. temple and crash_egypt each had a runner "on the course" in one spot for four minutes; drtest2 16777216 off)
	if (!Dr2Off(16777216))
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
	if (atEnd)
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
struct FloorLog { float there = -999.0f, goneSince = -1.0f, cycle = 0.0f; bool moves = false, breaks = false; };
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

static float LsDrFloorPatience(const CNavArea *area)
{
	int i = Index(area);
	if (i < 0 || size_t(i) >= s_floorLog.size())
		return 8.0f;
	const FloorLog &f = s_floorLog[i];
	if (f.breaks)
		return 2.0f;	// (a broken floor doesn't come back this round: no waiting for it)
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
	if (!LsDrJumps() || m_pathLength < 2)
	{
		r.gapArmed = false;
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
	r.gapArmed = false;
	r.tele = false;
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
			if (dB < 40.0f && dB <= dA && Q_fabs(pb.z - feet) < StepHeight)
				onB = true, onA = false;
			else if (dA < 40.0f && dA < dB && Q_fabs(pa.z - feet) < StepHeight)
				onA = true;
		}
		if (onB)
			continue;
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
			climb = pb.z - pa.z > 20.0f && pb.z - pa.z <= 56.0f;
			if (!climb)
				continue;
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
		// (a jump the areas' edges don't give at any pace, found from a small floor's lip instead: that one, exactly)
		// (deathrun only: Zombie Escape shares this gap code and never had the edge search - run in its humans' thinks, it stalled
		// Jurassic's server seconds at a time. Not worked out yet - asked for now, LsDrLinkStep has it shortly: the runner holds short
		// of the gap meanwhile rather than taking a jump the areas' edges don't make)
		bool ljPending = false;
		float ljWaited = 0.0f;
		const LinkJump *lj = (!climb && !DrOff(4096) && LsDrOn()) ? LsDrLinkJump(A, B, takeoff, d, s_hurts, &ljPending, &ljWaited) : nullptr;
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
		if (!onA && !LsDrFloorAlong(pev->origin, land, d, edgeAlong))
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
			if ((spot3 - pev->origin).Make2D().IsLengthGreaterThan(24.0f) && GroundBelow(spot3, 80.0f, &gz, &gn) && !DeadlyAt(s_hurts, Vector(spot.x, spot.y, gz))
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
		// (a shut door across the jump's way - a gap link learned with the door open, jigsaw2's from its walkway start over
		// door1: runners jumped into the shut door again and again. Its button or a wait, as for any door on the way)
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
			for (float a2 = 8.0f; a2 < tlen && floorAll; a2 += 8.0f)
			{
				Vector q(takeoff.x + tl.x / tlen * a2, takeoff.y + tl.y / tlen * a2, A->GetZ(&takeoff) + HalfHumanHeight);
				float gz;
				Vector gn;
				if (!GroundBelow(q, HalfHumanHeight + StepHeight + 8.0f, &gz, &gn) || DeadlyAt(s_hurts, Vector(q.x, q.y, gz)))
					floorAll = false;
			}
			if (floorAll && tlen > 1.0f)
			{
				LsDrNoArm(this, r, "floor all across", A, B);
				continue;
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
			for (float sp : s_jumpPaces)
			{
				s_jumpSpeed = sp;
				bool ok = GapJumpVec(Vector(takeoff.x - d.x * 12.0f, takeoff.y - d.y * 12.0f, A->GetZ(&takeoff)), d, true, &l2, &n2, false);
				s_jumpSpeed = 0.0f;
				if (ok && !DrOff(16777216) && l2.z < land.z - StepHeight)
					ok = false;	// (came down below where it's going: not this pace)
				if (ok)
				{
					r.paceCached = sp;
					break;
				}
			}
			// (a lintel over the jump - jigsaw2's last jump goes through puerta2's doorway, 96 high: standing, the head meets it on
			// the way up; with the feet tucked the body clears it, as people jump through a low doorway)
			if (lj)
				r.paceCached = lj->pace;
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
		r.gapArmed = true;
		r.hopSpeed = climb ? 150.0f : r.paceCached;
		r.climb = climb;
		r.armedAt = now;
		r.takeoff = takeoff;
		r.landing = land;
		r.gapDir = d;
		r.edge = edgeAlong;
		r.duckJump = land.z > A->GetZ(&takeoff) + 12.0f || r.tuckCached;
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
		bool usual = Dr3Off(16) || !LsDrOn();	// (Zombie Escape keeps the usual six)
		int paces = usual ? int(sizeof(s_jumpPaces) / sizeof(s_jumpPaces[0])) : int(sizeof(finer) / sizeof(finer[0]));
		for (int pi = 0; pi < paces; pi++)
		{
			float sp = usual ? s_jumpPaces[pi] : finer[pi];
			s_jumpSpeed = sp;
			bool ok = GapJumpVec(take, d, true, &land, &n, false);
			s_jumpSpeed = 0.0f;
			if (!ok)
				continue;
			Vector at = land + Vector(0, 0, 8.0f);
			int li = Index(TheNavAreaGrid.GetNavArea(&at));
			// (or further along the area it's on, well ahead toward the path's next point: temple's strip is one area with three holes, and
			// the block between the second and third is in it - no jump from the first block was ever "nearer the end"; drtest3 2 off)
			bool alongHere = LsDrOn() && !Dr3Off(2) && li == here && DotProduct((land - pev->origin).Make2D(), d) > 48.0f;
			if (li < 0 || size_t(li) >= s_deadly.size() || size_t(li) >= s_toEnd.size() || s_deadly[li] || (hereToEnd >= 0.0f && s_toEnd[li] >= 0.0f && s_toEnd[li] >= hereToEnd && !alongHere))
				continue;
			hop = sp;
			break;
		}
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
	return DeadlyAt(s_hurts, floor);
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
static void LsDrEdgeGuard(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	using namespace LsDr;
	if (Dr2Off(2048) || !LsDrOn() || !s_ready || s_navLoads != g_lsNavLoads || !bot->IsBot() || !bot->IsAlive() || bot->m_iTeam != CT)
		return;
	if (!(bot->pev->flags & FL_ONGROUND) || bot->pev->movetype == MOVETYPE_FLY || bot->pev->waterlevel >= 2)
		return;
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
	if (sp > 130.0f)
		return;	// (at a run: a jump's run-up, the gap code's to time)
	// (a gap jump armed and the runner short of its takeoff edge, or a paced hop: the gap code times that edge itself)
	{
		const Runner &r = s_run[bot->entindex()];
		if (r.gapArmed && gpGlobals->time - r.armedAt < 0.35f && (r.hopSpeed > 0.0f || r.edge - DotProduct(bot->pev->origin.Make2D(), r.gapDir) > -4.0f))
			return;
		// (a hop armed this last second - the hole-ahead hop off a small block between two holes re-arms only now and then: held
		// at the block's lip in between, runners never got the step of run the hop takes; drtest2 524288 off)
		if (!Dr2Off(524288) && r.gapArmed && gpGlobals->time - r.armedAt < 1.0f
			&& (r.hopSpeed > 0.0f || r.edge - DotProduct(bot->pev->origin.Make2D(), r.gapDir) > -4.0f))
			return;
		if (gpGlobals->time < r.goForItUntil)
			return;	// (going for it at a gap it stood at too long)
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
		float ahead = 16.0f + 8.0f + sp * sp / 1600.0f;
		Vector q(bot->pev->origin.x + d.x * ahead, bot->pev->origin.y + d.y * ahead, bot->pev->origin.z);
		float z;
		Vector n;
		if (GroundBelow(q, HalfHumanHeight + StepHeight + 26.0f, &z, &n))
			continue;
		float z2;
		bool below = GroundBelow(q, 800.0f, &z2, &n);
		if (below && !DeadlyAt(s_hurts, Vector(q.x, q.y, z2)) && bot->pev->origin.z - HalfHumanHeight - z2 < 200.0f)
			continue;	// (a drop onto floor that holds: as before)
		// (held there too long - the way on goes over this edge with nothing to jump to, or the guard's wrong: first another
		// way (the path dropped, that area avoided a while), then let go - it tries, and may fall. crash_egypt's start held a
		// runner at its pit's edge for the whole round; drtest2 131072 off)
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

void LsDrDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (LsZe9Mode())
	{
		Z9LsDrDrive(bot, forward, strafe, buttons);
		return;
	}
	LsDrDriveKeys(bot, forward, strafe, buttons);
	LsDrEdgeGuard(bot, forward, strafe, buttons);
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
	if (!DrOff(2048) && ground && bot->m_iTeam == CT && !r.gapArmed && now - r.lowClimbAt > 0.8f && now - r.jumpedAt > 0.8f)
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
				Vector2D u = wish / wl;
				Vector o = bot->pev->origin;
				float feet = o.z - HalfHumanHeight;
				TraceResult tb;
				UTIL_TraceHull(o, Vector(o.x + u.x * 20.0f, o.y + u.y * 20.0f, o.z), ignore_monsters, human_hull, bot->edict(), &tb);
				if (tb.flFraction < 1.0f && !tb.fStartSolid)
				{
					for (float a : { 24.0f, 36.0f })
					{
						float z;
						Vector n;
						Vector q(o.x + u.x * a, o.y + u.y * a, feet + 64.0f);
						if (UTIL_PointContents(q) == CONTENTS_SOLID || !GroundBelow(q, 64.0f, &z, &n) || n.z < 0.7f)
							continue;
						float up = z - feet;
						if (up < StepHeight + 1.0f || up > 60.0f || DeadlyAt(s_hurts, Vector(q.x, q.y, z)))
							continue;
						TraceResult tr;
						Vector top(q.x, q.y, z + 18.0f + 1.0f);
						UTIL_TraceHull(top, top, ignore_monsters, head_hull, bot->edict(), &tr);
						if (tr.fStartSolid || tr.fAllSolid)
							continue;
						*buttons |= IN_JUMP;
						if (up > 40.0f)
							r.duckUntil = now + 0.7f;
						r.lowClimbAt = now;
						r.slowSince = -9.0f;
						if (cv_bot_ls_trace.value > 0.0f)
						{
							char note[128];
							Q_snprintf(note, sizeof(note), "deathrun: jump onto a block %.0f up at %.0f %.0f", up, q.x, q.y);
							static_cast<CCSBot *>(bot)->LsTraceNote(note);
						}
						break;
					}
				}
			}
		}
		else
			r.slowSince = -9.0f;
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
	r.wasAir = !ground;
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
		return;
	}
	Vector2D o = bot->pev->origin.Make2D();
	Vector2D wish;
	if (r.tele)
	{
		// (into the teleport: straight at its middle, no jump)
		wish = r.landing.Make2D() - o;
		float len = wish.Length();
		if (len < 4.0f)
			return;
		wish = wish / len;
	}
	else if (ground)
	{
		float toEdge = r.edge - DotProduct(o, r.gapDir);
		float speed = DotProduct(bot->pev->velocity.Make2D(), r.gapDir);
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
			else if (now - r.stallSince > r.stallPatience)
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
				if (Q_fabs(lat) > (r.tightLine ? 3.0f : 16.0f) && toEdgeNow > (r.tightLine ? 8.0f : 24.0f) && !r.climb)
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
				bool paced = r.hopSpeed > 0.0f ? (speed > 0.6f * r.hopSpeed && speed < top * r.hopSpeed) : speed > needSpeed;
				// (going for it: at the lip it jumps with the pace it has)
				if (goForIt && pastArea && toEdge < 8.0f)
					paced = true;
				// (a hop come at too fast, right at the lip: up anyway - over-running the far block beats running off into the hole
				// with no jump at all. temple's strip after the trap: runners came off the 44 block at 160 for a 130 hop and ran
				// straight into the 92 hole, every one; drtest2 262144 off)
				if (!paced && !Dr2Off(262144) && r.hopSpeed > 0.0f && speed >= top * r.hopSpeed && toEdge < 4.0f)
					paced = true;
				// (a flat-out jump from the lip - the edge search's 250, its landing just over the far lip - wants the full run: taken at 180-210
				// just after a landing, deathrun_death's jump past crusher 1 fell short into the lava; off with the edge search, drtest 4096)
				bool flatOut = r.hopSpeed >= 245.0f && !DrOff(4096);
				if (flatOut)
					paced = speed > 232.0f;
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
							Q_snprintf(note, sizeof(note), "deathrun: jump from %.0f %.0f at %.0f (pace %.0f) for %.0f %.0f %.0f, edge %.1f, moving %.0f deg, line %.0f deg%s", bot->pev->origin.x, bot->pev->origin.y,
								speed, r.hopSpeed, r.landing.x, r.landing.y, r.landing.z, toEdge, atan2f(bot->pev->velocity.y, bot->pev->velocity.x) * 180.0f / float(M_PI),
								atan2f(r.gapDir.y, r.gapDir.x) * 180.0f / float(M_PI), r.duckJump ? ", tucked" : "");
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
				bool onPace = r.hopSpeed > 0.0f ? speed > 0.6f * r.hopSpeed : speed > (pastArea ? 110.0f : 190.0f);	// (from the real lip: a short run's pace)
				if (!onPace && !r.climb && sp2 > 60.0f && toEdge < stopIn && toEdge > -20.0f && speed > 40.0f)
					r.brakeUntil = Q_max(r.brakeUntil, now + 0.25f);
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
	float speed = (!r.tele && r.hopSpeed > 0.0f) ? r.hopSpeed : 250.0f;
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
	CONSOLE_ECHO("   t %.2f armedAgo %.2f jumpedAgo %.2f hold %.2f airJump %d pathIndex %d/%d goalBy '%s' %.2f ago jumping %d\n", gpGlobals->time,
		gpGlobals->time - r.armedAt, gpGlobals->time - r.jumpedAt, Q_max(0.0f, r.holdUntil - gpGlobals->time), LsAirJumping(idx) ? 1 : 0,
		m_pathIndex, m_pathLength, r.goalBy, gpGlobals->time - r.goalByAt, IsJumping() ? 1 : 0);
	for (int k = Q_max(0, m_pathIndex - 2); k < m_pathLength && k <= m_pathIndex + 5; k++)
		CONSOLE_ECHO("   %s%d: #%d how %d pos %.0f %.0f %.0f%s\n", k == m_pathIndex ? ">" : " ", k, m_path[k].area ? m_path[k].area->GetID() : -1, int(m_path[k].how),
			m_path[k].pos.x, m_path[k].pos.y, m_path[k].pos.z, m_path[k].ladder ? " ladder" : "");
}

#include "cs_bot_ls_deathrun_ze9.inl"
