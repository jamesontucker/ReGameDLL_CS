/*
*
*   Loner-Strike additions to the CZ bots: Zombie Escape (the "ze" mode, kit gm_ze on ZP 5.0). Who
*   is a zombie comes from Zombie Plague's roles (ls_mode zp, cs_bot_ls_zombie.cpp); this is the
*   humans' run for the escape, read from the map's own entities - nothing here is for one map:
*
*   - the escape: a ze_ map ends with a trigger_hurt that starts off and kills everything (1000+
*     damage), shaped round the place it spares - the nav areas inside its box but outside its
*     brushes are where the humans have to be (the biggest such patch);
*   - the end: the button or trigger whose chain (multi_managers, relays) switches that hurt on;
*     pressed by the human nearest it once most of the others are close (or the clock is short);
*   - the way there: each human walks its path to the escape; a door, wall or train shut across it
*     is a hold - the humans stop short of it, spread, guns back the way they came (Last Stand's
*     defend station does the holding) - and the press that opens it (followed through the same
*     chains: a button, a trigger walked into, a breakable shot) is made by the nearest one; glass
*     or boards across it get shot out;
*   - at the escape: they hold it, inside, till the end.
*   Zombies play as in Zombie Plague (the pack runs the humans down).
*
*   ls_mode ze on | off        (gm_ze, each round)
*   ls_mode ze end             the escape went off (gm_ze saw the hurt switch on)
*   ls_mode ze status
*
*   (A small reader of the map's wiring: the Fun mode's map I/O, cs_bot_ls_mapio.cpp on ls-fun,
*   reads all of it - gates in the pathfinding, simulated presses - and should replace this one
*   once both are on one branch.)
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>
#include <set>
#include <map>
#include <queue>
#include <functional>
bool LsNavStroll(class CNavArea *A, class CNavArea *B);	// (cs_bot_ls_deathrun.cpp)

// What the brain read of the map's end, for gm_ze: 1 the end spares somewhere on the nav (the escape), 0 it
// kills everywhere the nav goes - a map made for a server plugin that rescues the humans at its end (ze_glacial_facility's
// missing "copter"); -1 not read yet
cvar_t cv_bot_ls_ze_safe = { "bot_ls_ze_safe", "-1", FCVAR_SERVER, 0.0f, nullptr };
// the boost queue (bot_ls_ze_boostq): a second base starts beside the first once two wait on it, and a base that has put
// someone up swaps with the next to come - it climbs, the newcomer holds (0: one base per ledge, staying). Off by default: not
// shown to help - ze_moon_palace_b3 escaped 1 in 3 with it, 2 in 3 without (39 climbs against 68), ze_safe_base4 0 in 3 both ways
cvar_t cv_bot_ls_ze_boostq = { "bot_ls_ze_boostq", "0", FCVAR_SERVER, 0.0f, nullptr };
// boosts over a thin wall (a fence, a parapet: 64 to 132 high, nothing to stand on at its top) - the base by the wall, a teammate
// off its head over and down the far side (0: only ledges are boosted onto)
// Off by default: no map needs it yet - ze_nuke_v1's wall, the one it was made for, has a player clip over it to the sky (refused,
// rightly, as "something above the wall"); bot_ls_trace 2 lists what it tries
cvar_t cv_bot_ls_ze_wallboost = { "bot_ls_ze_wallboost", "0", FCVAR_SERVER, 0.0f, nullptr };
// the escape's jobs given out as people do: when its button is due, the one nearest it (not in a fight at knife range) goes and
// presses it, the others cover; once it's called, everyone who can make it gets on. Neither drops the job for a zombie further
// off than a knife's reach - no ducking into cover, no turning to one running up (0: the old way, each fights where it is).
// Off by default: on, ze_dustwood_lb's heli was called more often (3 rounds in 4, 1 off) but the escapes came out worse - 14 in
// 28 rounds on dustwood, jurassicpark4 and armyescape with it, 18 in 28 without (the last 12 each, with the presser never taken
// from the water: 7 against 9)
cvar_t cv_bot_ls_ze_commit = { "bot_ls_ze_commit", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_ze_shut = { "bot_ls_ze_shut", "1", FCVAR_SERVER, 1.0f, nullptr };	// the way shut behind the humans (a door closed, a bridge blown)
cvar_t cv_bot_ls_ze_pass = { "bot_ls_ze_pass", "1", FCVAR_SERVER, 1.0f, nullptr };	// humans walk through each other
cvar_t cv_bot_ls_ze_cover = { "bot_ls_ze_cover", "2", FCVAR_SERVER, 2.0f, nullptr };	// (1 the back of the pack holds 3-5 s; 2 the rear guard, by the speeds; 0 off)
// (tests: newer ZE moves switched off, by bit - 1 zombies' step jumps, 2 the tuck on jumps over 40, 4 giving up a
// boost, 8 the dear boost (2500, else 600), 16 no crouch before a jump up, 32 the deep-water rule for climbs out of water
// (else any water), 64 humans' step jumps, 128 ledges climbed alone in steps kept as boosts, 256 a path with no way to its goal ending at the goal (past the mesh's nearest point), 1024 straight links up past a step's own area kept, 2048 low gaps not marked crouch, 4096 no cap on a round's pack waiting, 8192 no rush back once the escape ride's button is pressed, 16384 the old standing jump onto a base, 32768 breakables across the path only seen by the path's line, 65536 the escape ride's press by the old lone-waiter rule, 131072 level links a human gets stuck on not shared as bad, 262144 no walking closer to a barricade out of sight, 524288 boost climbers' give-up clock runs while queued, 1048576 a breakable wider than tall never a gate, 2097152 no escape press for two waiting a minute, 4194304 big barricades left while fighting, 8388608 no looking round for a barricade's brush from inside its box, 16777216 floors that break when run on not crouched across, 33554432 a breakable the way runs on can be a gate, 67108864 barricades shot whatever fragile floor lies behind, 134217728 barricades by a fragile floor shot on the move, 268435456 no clip check for a human standing still on its path, 536870912 a teleport link stood at never taken out, 1073741824 a drop stood at never taken out)
cvar_t cv_bot_ls_ze_off = { "bot_ls_ze_off", "0", FCVAR_SERVER, 0.0f, nullptr };
int LsZeOff() { return int(cv_bot_ls_ze_off.value); }	// the back of the pack covers the rest (LsZeCover)
// (tests, off by default: a lower step beside a too-high rise first, crouching through low gaps, the running jump onto a boost's base - not shown to help)
cvar_t cv_bot_ls_ze_steps = { "bot_ls_ze_steps", "0", FCVAR_SERVER, 0.0f, nullptr };
// (what a path pays to go over a floor that breaks at a touch or a hit - the long way round if there is one; 0 off)
cvar_t cv_bot_ls_ze_fragile_cost = { "bot_ls_ze_fragile_cost", "20000", FCVAR_SERVER, 20000.0f, nullptr };
// (humans queue at a ladder someone's on, guns back the way they came; 0 off)
// (along the middle of a beam the nav marks precise; 0 off)
cvar_t cv_bot_ls_ze_beam = { "bot_ls_ze_beam", "1", FCVAR_SERVER, 1.0f, nullptr };
// (keeps a body off a deadly hurt that's always on - an electric fence - by its move, not only its path; 0 off)
cvar_t cv_bot_ls_ze_fence = { "bot_ls_ze_fence", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t cv_bot_ls_ze_ladder_queue = { "bot_ls_ze_ladder_queue", "1", FCVAR_SERVER, 1.0f, nullptr };
static bool LsZeSteps() { return cv_bot_ls_ze_steps.value > 0.0f; }

static bool s_zeOn = false;
static bool s_zeEnd = false;
static float s_zeRideCalledAt = -100.0f;
static float s_zeCallStart = -100.0f;			// (when the current call was made)
static int s_zePresser = 0;					// (bot_ls_ze_commit: who goes to press the escape's button, for which switch, since)
static int s_zePresserSi = -1;
static float s_zePresserAt = -100.0f;
static float s_zeRideNearSince = -1.0f;	// (the escape ride's button pressed then: not again for a while)
static float s_zeRoundAt = -2.0f;		// the round the map's reading is for (its start)
static int s_zeNavFor = -1;				// ...and the nav

struct ZeHurt
{
	EntityHandle<CBaseEntity> ent;
	Vector lo, hi;
};
static std::vector<ZeHurt> s_zeHurts;
static std::vector<CNavArea *> s_zeZone;	// the escape's nav areas
static Vector s_zeAt;						// ...the middle of it (on the mesh)
static float s_zeRadius = 0.0f;
static bool s_zeHaveZone = false;
static bool s_zeLoose = false;				// the escape is only "round the end's switch" (no areas of its own)
static int s_zeRide = -1;					// the escape is a ride (bot_ls_ride): the mover, and the stop to get on at
static int s_zeRideBoard = -1;

enum { ZE_SW_USE, ZE_SW_WALK, ZE_SW_SHOOT };
struct ZeSwitch
{
	EntityHandle<CBaseEntity> ent;
	int kind;
	bool end;								// it sets the escape off
	std::vector<const char *> reach;		// the names its chain reaches (the entities' own strings)
	int claim = 0;							// the human going to press it
	float claimUntil = 0.0f;
	float firstNear = -1.0f;				// (an end switch: a human first got near it then)
	float since = -1.0f;					// claimed by this one since
	float skipUntil = 0.0f;					// not tried again till then (no getting to it)
	EntityHandle<CBaseEntity> behind;		// what it shuts behind the humans: a floor it drops (a bridge), a door it closes
	bool drops = false;
	bool train = false;						// (a door that's a train sliding across: shut till it comes back)
	Vector restAt;							// (where the door/train stands open)
	Vector shift;							// (how far it moves to shut)
	float waitSince = -1.0f;				// (the one by it waiting for stragglers, since then)
	float waitRound = -100.0f;
	float waitLast = -100.0f;				// (last waited for then)
	float sidesRound = -100.0f;				// (a door's two sides on the nav, read then)
	int sidesNav = -1;
	bool sidesOk = false;
	std::map<CNavArea *, float> near, far;	// (walk from the switch's side, from the far side)
};
static std::vector<ZeSwitch> s_zeSw;

bool LsZeGuard(int index);
static float ZeZombieSpeed();
extern cvar_t cv_bot_ls_ride_ferry_edge;	// (cs_bot_ls_ride.cpp)
extern cvar_t cv_bot_ls_ze_zombie_ladder_pass;
bool LsZeOn()
{
	return s_zeOn && LsZpOn();
}

void LsZeReset()
{
	s_zeOn = false;
	s_zeEnd = false;
	s_zeRoundAt = -2.0f;
	s_zeNavFor = -1;
	s_zeHurts.clear();
	s_zeZone.clear();
	s_zeSw.clear();
	s_zeHaveZone = false;
}

// ---- the map's wiring ---------------------------------------------------------------------------

// every name a name sets off, through multi_managers, relays, buttons and doors firing on
static void ZeReach(const char *name, int depth, std::vector<const char *> &out, int &guard)
{
	if (!name || !name[0] || depth > 6 || guard > 256)
		return;
	for (auto s : out)
		if (FStrEq(s, name))
			return;
	out.push_back(name);
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByTargetname(pEnt, name)) != nullptr && guard++ < 256)
	{
		if (pEnt->IsPlayer())
			continue;
		const char *cls = STRING(pEnt->pev->classname);
		if (FStrEq(cls, "multi_manager"))
		{
			CMultiManager *pMM = static_cast<CMultiManager *>(pEnt);
			for (int i = 0; i < pMM->m_cTargets && i < MAX_MM_TARGETS; i++)
				ZeReach(STRING(pMM->m_iTargetName[i]), depth + 1, out, guard);
			continue;
		}
		if (FStrEq(cls, "trigger_relay") || FStrEq(cls, "multisource") || !Q_strncmp(cls, "func_door", 9) || FStrEq(cls, "func_button")
			|| FStrEq(cls, "func_rot_button") || FStrEq(cls, "func_breakable") || FStrEq(cls, "trigger_once") || FStrEq(cls, "trigger_multiple"))
			ZeReach(STRING(pEnt->pev->target), depth + 1, out, guard);
	}
}

static bool ZeReaches(const ZeSwitch &sw, string_t name)
{
	if (FStringNull(name))
		return false;
	for (auto s : sw.reach)
		if (FStrEq(s, STRING(name)))
			return true;
	return false;
}

// a press it can make now
static bool ZeReady(const ZeSwitch &sw)
{
	CBaseEntity *pEnt = sw.ent;
	if (!pEnt || FStringNull(pEnt->pev->target) || gpGlobals->time < sw.skipUntil)
		return false;
	if (sw.kind == ZE_SW_SHOOT)
		return pEnt->pev->takedamage != DAMAGE_NO && pEnt->pev->solid != SOLID_NOT && pEnt->pev->health > 0.0f;
	if (sw.kind == ZE_SW_WALK)
		return pEnt->pev->solid != SOLID_NOT && pEnt->pev->nextthink <= gpGlobals->time;
	CBaseToggle *pToggle = static_cast<CBaseToggle *>(pEnt);
	return pToggle->m_toggle_state == TS_AT_BOTTOM && !pToggle->IsLockedByMaster();
}

static Vector ZeSwitchAt(const ZeSwitch &sw)
{
	CBaseEntity *pEnt = sw.ent;
	return pEnt ? (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f : Vector(0, 0, 0);
}

// Where a player stands to walk into a trigger: a nav spot under it whose standing body reaches into it (its floor up
// to 72 below the trigger's bottom), nearest its middle - not the floor far below one that hangs over a drop or a
// ledge (ze_safe_base4's wall trigger hangs at 208-400 over the ground at 0; its humans stood under it)
Vector LsZpOnMeshPublic(const Vector &pos);	// (cs_bot_ls_zombie.cpp)
static Vector ZeWalkSpot(const ZeSwitch &sw)
{
	CBaseEntity *pEnt = sw.ent;
	Vector mid = ZeSwitchAt(sw);
	if (!pEnt)
		return LsZpOnMeshPublic(mid);
	Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
	float best = 1.0e9f;
	Vector at = mid;
	bool found = false;
	for (CNavArea *A : TheNavAreaList)
	{
		const Extent *e = A->GetExtent();
		if (e->hi.x < lo.x - 16.0f || e->lo.x > hi.x + 16.0f || e->hi.y < lo.y - 16.0f || e->lo.y > hi.y + 16.0f)
			continue;
		Vector p(Q_min(Q_max(mid.x, e->lo.x), e->hi.x), Q_min(Q_max(mid.y, e->lo.y), e->hi.y), 0.0f);
		p.z = A->GetZ(&p);
		if (p.z + HumanHeight < lo.z || p.z > hi.z)
			continue;
		float d = (p - mid).Length();
		if (d < best)
		{
			best = d;
			at = p;
			found = true;
		}
	}
	return found ? at : LsZpOnMeshPublic(mid);
}

// a point inside one of the entity's own brushes (a hurt's box is mostly air round the escape)
static bool ZeInBrush(CBaseEntity *pEnt, const Vector &pos)
{
	TraceResult tr;
	Vector to = pos + Vector(0, 0, 1);
	TRACE_MODEL(pos, to, point_hull, pEnt->edict(), &tr);
	return tr.fStartSolid || tr.fAllSolid;
}

void LsModeBlockEnt(int ent, float secs);	// (cs_bot_ls_modes.cpp)
void LsZeNavRepair();	// (cs_bot_ls_deathrun.cpp)
static void ZeWalked(const std::vector<CNavArea *> &all, std::vector<char> &in, bool teleports);
bool LsRideTrainLink(const CNavArea *area, const CNavArea *fromArea);	// (cs_bot_ls_ride.cpp)

static void ZeReachReport(const Vector &goal, bool frontier)
{
	// (for the sims: how much of the nav a human walks to from its spawn, and how near the escape - or the
	// end's switch - that gets)
	CBaseEntity *pStart = UTIL_FindEntityByClassname(nullptr, "info_player_start");
	CNavArea *from = pStart ? TheNavAreaGrid.GetNearestNavArea(&pStart->pev->origin) : nullptr;
	if (from)
	{
		std::vector<CNavArea *> todo(1, from), seen(1, from);
		float best = 1.0e9f;
		Vector bestAt = *from->GetCenter();
		while (!todo.empty())
		{
			CNavArea *a = todo.back();
			todo.pop_back();
			float d = (*a->GetCenter() - goal).Length();
			if (d < best)
			{
				best = d;
				bestAt = *a->GetCenter();
			}
			std::vector<CNavArea *> next;
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < a->GetAdjacentCount((NavDirType)dir); k++)
					next.push_back(a->GetAdjacentArea((NavDirType)dir, k));
			const NavLadderList *up = a->GetLadderList(LADDER_UP);
			for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
			{
				CNavArea *tops[4] = { (*it)->m_topForwardArea, (*it)->m_topLeftArea, (*it)->m_topRightArea, (*it)->m_topBehindArea };
				for (CNavArea *t : tops)
					next.push_back(t);
			}
			const NavLadderList *down = a->GetLadderList(LADDER_DOWN);
			for (NavLadderList::const_iterator it = down->begin(); it != down->end(); it++)
				next.push_back((*it)->m_bottomArea);
			for (CNavArea *b : next)
				if (b && std::find(seen.begin(), seen.end(), b) == seen.end())
				{
					seen.push_back(b);
					todo.push_back(b);
				}
		}
		CONSOLE_ECHO("ls_mode ze: from the human spawn %d of %d areas walked to (links, ladders); nearest the escape %.0f away at %.0f %.0f %.0f\n",
			int(seen.size()), int(TheNavAreaList.size()), best, bestAt.x, bestAt.y, bestAt.z);
		// (where the walk stops: areas walked to beside ones that aren't, those nearest the escape first)
		if (frontier && int(seen.size()) < int(TheNavAreaList.size()))
		{
			std::vector<char> in(TheNavAreaList.size(), 0);
			std::vector<CNavArea *> all(TheNavAreaList.begin(), TheNavAreaList.end());
			std::sort(all.begin(), all.end());
			for (CNavArea *a : seen)
				in[std::lower_bound(all.begin(), all.end(), a) - all.begin()] = 1;
			std::vector<std::pair<float, std::pair<CNavArea *, CNavArea *>>> edge;
			for (CNavArea *a : seen)
			{
				const Extent *ea = a->GetExtent();
				for (size_t j = 0; j < all.size(); j++)
				{
					if (in[j])
						continue;
					CNavArea *b = all[j];
					const Extent *eb = b->GetExtent();
					float gap = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
					if (gap > 64.0f || Q_fabs(b->GetCenter()->z - a->GetCenter()->z) > 140.0f)
						continue;
					edge.push_back(std::make_pair((*b->GetCenter() - goal).Length(), std::make_pair(a, b)));
				}
			}
			std::sort(edge.begin(), edge.end(), [](const std::pair<float, std::pair<CNavArea *, CNavArea *>> &x, const std::pair<float, std::pair<CNavArea *, CNavArea *>> &y) { return x.first < y.first; });
			std::vector<Vector> shown;
			for (size_t k = 0; k < edge.size() && shown.size() < 14; k++)
			{
				// (one a place: the walk's other stopping points, not ten pairs round one corner)
				const Vector *cs = edge[k].second.first->GetCenter();
				bool near = false;
				for (const Vector &v : shown)
					near = near || (v - *cs).IsLengthLessThan(250.0f);
				if (near)
					continue;
				shown.push_back(*cs);
				const Vector *ca = edge[k].second.first->GetCenter(), *cb = edge[k].second.second->GetCenter();
				CONSOLE_ECHO("ls_mode ze:   walk stops: #%d (%.0f %.0f %.0f) beside #%d (%.0f %.0f %.0f), that one %.0f from the escape\n", edge[k].second.first->GetID(),
					ca->x, ca->y, ca->z, edge[k].second.second->GetID(), cb->x, cb->y, cb->z, edge[k].first);
			}
		}
	}
}

static void ZeRead()
{
	s_zeHurts.clear();
	s_zeZone.clear();
	s_zeSw.clear();
	s_zeHaveZone = false;
	s_zeLoose = false;
	s_zeRide = -1;
	s_zeRideBoard = -1;
	s_zeRadius = 0.0f;

	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
	{
		if (pEnt->pev->dmg < 1000.0f || !(pEnt->pev->spawnflags & 2) || FStringNull(pEnt->pev->targetname))
			continue;
		ZeHurt h;
		h.ent = pEnt;
		h.lo = pEnt->pev->origin + pEnt->pev->mins;
		h.hi = pEnt->pev->origin + pEnt->pev->maxs;
		s_zeHurts.push_back(h);
		// (the brush test checked: far outside its box is never in it)
		CONSOLE_ECHO("ls_mode ze: hurt %s box %.0f %.0f %.0f - %.0f %.0f %.0f, outside test %d, middle test %d\n", STRING(pEnt->pev->targetname),
				h.lo.x, h.lo.y, h.lo.z, h.hi.x, h.hi.y, h.hi.z, int(ZeInBrush(pEnt, h.hi + Vector(300, 300, 300))), int(ZeInBrush(pEnt, (h.lo + h.hi) * 0.5f)));
	}

	// the switches, and what each one's chain reaches
	static const char *const s_use[] = { "func_button", "func_rot_button" };
	static const char *const s_walk[] = { "trigger_once", "trigger_multiple" };
	auto add = [&](CBaseEntity *pSw, int kind) {
		if (FStringNull(pSw->pev->target))
			return;
		ZeSwitch sw;
		sw.ent = pSw;
		sw.kind = kind;
		int guard = 0;
		ZeReach(STRING(pSw->pev->target), 0, sw.reach, guard);
		sw.end = false;
		for (auto &h : s_zeHurts)
			if (ZeReaches(sw, ((CBaseEntity *)h.ent)->pev->targetname))
				sw.end = true;
		// (or shuts the way behind them: breaks a floor only a trigger breaks - a bridge, blown once they're over - or closes
		// a door that stands open - ze_armyescape_b10_v2's start gate)
		// (a floor before a door: a bridge's switch also drops a clip on what's left of it)
		for (int pass = 0; pass < 2 && !sw.end && kind == ZE_SW_USE && !sw.behind; pass++)
			for (const char *n : sw.reach)
			{
				for (CBaseEntity *pT = nullptr; (pT = UTIL_FindEntityByTargetname(pT, n)) != nullptr && !sw.behind;)
				{
					Vector lo = pT->pev->absmin, hi = pT->pev->absmax;
					if (pass == 0 && FClassnameIs(pT->pev, "func_breakable") && (pT->pev->spawnflags & SF_BREAK_TRIGGER_ONLY) && hi.x - lo.x >= 96.0f && hi.y - lo.y >= 96.0f)
					{
						Vector top((lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, hi.z);
						CNavArea *a = TheNavAreaGrid.GetNavArea(&top, 80.0f);
						if (a && Q_fabs(a->GetZ(&top) - hi.z) < 70.0f)
						{
							sw.behind = pT;
							sw.drops = true;
						}
					}
					else if (pass == 1 && !Q_strncmp(STRING(pT->pev->classname), "func_door", 9) && (pT->pev->spawnflags & SF_DOOR_START_OPEN))
					{
						sw.behind = pT;
						CBaseToggle *pD = static_cast<CBaseToggle *>(pT);
						sw.shift = pD->m_vecPosition2 - pD->m_vecPosition1;
					}
					else if (pass == 1 && FClassnameIs(pT->pev, "func_train") && Q_min(hi.x - lo.x, hi.y - lo.y) <= 24.0f && hi.z - lo.z >= 64.0f
						&& !FStringNull(pT->pev->target))
					{
						// (a train that's a door: thin, tall, sliding a little to its next corner - ze_armyescape_b10_v2's barracks doors)
						CBaseEntity *pNext = UTIL_FindEntityByTargetname(nullptr, STRING(pT->pev->target));
						CFuncTrain *pTr = static_cast<CFuncTrain *>(pT);
						entvars_t *pCur = pTr->m_pevCurrentTarget;
						if (pNext && pCur)
						{
							Vector d = pNext->pev->origin - pCur->origin;
							// (sliding across, not up or down: a hold-out's wall that drops to open the way ahead is its opener's)
							if (d.Length() >= 16.0f && d.Length() <= 256.0f && Q_fabs(d.z) < 8.0f)
							{
								sw.behind = pT;
								sw.train = true;
								sw.shift = d;
								sw.restAt = pT->pev->origin;
							}
						}
					}
				}
				if (sw.behind)
					break;
			}
		s_zeSw.push_back(sw);
	};
	for (auto cls : s_use)
		for (pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
			add(pEnt, ZE_SW_USE);
	for (auto cls : s_walk)
		for (pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
			add(pEnt, ZE_SW_WALK);
	for (pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_breakable")) != nullptr;)
		if (pEnt->pev->takedamage != DAMAGE_NO && !(pEnt->pev->spawnflags & SF_BREAK_TRIGGER_ONLY))
			add(pEnt, ZE_SW_SHOOT);

	// the escape: nav areas outside the hurt's brushes (holes in its box, or beyond it), the patch the end's switch is in or nearest
	// (and not in a hurt that kills already - the pit under ze_moon_palace_b3's escape train is outside the end's hurt
	// and inside one of its own: the humans were sent to the train's pit, not onto the train)
	std::vector<CBaseEntity *> killers;
	for (CBaseEntity *pH = nullptr; (pH = UTIL_FindEntityByClassname(pH, "trigger_hurt")) != nullptr;)
		if (pH->pev->solid != SOLID_NOT && pH->pev->dmg >= 100.0f)
			killers.push_back(pH);
	std::vector<CNavArea *> spared;
	int boxed = 0;
	for (auto area : TheNavAreaList)
	{
		const Vector *c = area->GetCenter();
		bool inBox = false, inBrush = false;
		for (auto &h : s_zeHurts)
		{
			CBaseEntity *pHurt = h.ent;
			if (!pHurt)
				continue;
			if (c->x < h.lo.x - 8.0f || c->x > h.hi.x + 8.0f || c->y < h.lo.y - 8.0f || c->y > h.hi.y + 8.0f
				|| c->z + 36.0f < h.lo.z - 8.0f || c->z + 36.0f > h.hi.z + 8.0f)
				continue;
			inBox = true;
			if (ZeInBrush(pHurt, *c + Vector(0, 0, 20)) || ZeInBrush(pHurt, *c + Vector(0, 0, 56)))
				inBrush = true;
		}
		// (outside its box counts too: ze_glacial_facility_dp's hurt is one box over the whole
		// facility, the way out above it)
		// (but not under it: a pit below the map is no way out - a deeper-learned nav has floor there)
		bool under = false;
		for (auto &h : s_zeHurts)
			under = under || (c->x >= h.lo.x && c->x <= h.hi.x && c->y >= h.lo.y && c->y <= h.hi.y && c->z + 36.0f < h.lo.z - 8.0f);
		// (its box first: a model trace only for a hurt the area's middle is near - every area against every
		// killing hurt was ~300k traces a round on a big map. STAB BR-7)
		bool killed = false;
		for (CBaseEntity *pK : killers)
		{
			const Vector &lo = pK->pev->absmin, &hi = pK->pev->absmax;
			if (c->x < lo.x - 1.0f || c->x > hi.x + 1.0f || c->y < lo.y - 1.0f || c->y > hi.y + 1.0f || c->z + 20.0f < lo.z - 1.0f || c->z + 4.0f > hi.z + 1.0f)
				continue;
			killed = killed || ZeInBrush(pK, *c + Vector(0, 0, 20)) || ZeInBrush(pK, *c + Vector(0, 0, 4));
		}
		if (!inBrush && !under && !killed)
			spared.push_back(area);
		boxed += inBox ? 1 : 0;
	}
	// (patches: areas joined walking; each spared area's place in the list by an index, not a search of it -
	// that was the square of the spared count)
	std::map<const CNavArea *, size_t> sparedAt;
	for (size_t i = 0; i < spared.size(); i++)
		sparedAt[spared[i]] = i;
	std::vector<int> patch(spared.size(), -1);
	int best = -1;
	float bestSize = 0.0f;
	for (size_t i = 0; i < spared.size(); i++)
	{
		if (patch[i] >= 0)
			continue;
		patch[i] = int(i);
		std::vector<size_t> todo(1, i);
		float size = 0.0f;
		while (!todo.empty())
		{
			size_t k = todo.back();
			todo.pop_back();
			size += spared[k]->GetSizeX() * spared[k]->GetSizeY();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				const NavConnectList *list = spared[k]->GetAdjacentList(NavDirType(dir));
				for (auto &conn : *list)
				{
					auto it = sparedAt.find(conn.area);
					if (it == sparedAt.end())
						continue;
					size_t j = it->second;
					if (patch[j] < 0)
					{
						patch[j] = int(i);
						todo.push_back(j);
					}
				}
			}
		}
		(void)size;
	}
	// (which patch: the one the end's switch is in or nearest - the escape room's button, the
	// trigger walked into on arrival; with no end switch, the biggest)
	std::vector<Vector> ends;
	for (auto &sw : s_zeSw)
		if (sw.end)
			ends.push_back(ZeSwitchAt(sw));
	// (a trigger walked into to set the end off, outside the hurt's box - a roof, a boat: its own
	// areas are a patch too)
	for (auto &sw : s_zeSw)
	{
		CBaseEntity *pSw = sw.ent;
		if (!sw.end || sw.kind != ZE_SW_WALK || !pSw)
			continue;
		for (auto area : TheNavAreaList)
		{
			const Vector *c = area->GetCenter();
			if (c->x >= pSw->pev->absmin.x && c->x <= pSw->pev->absmax.x && c->y >= pSw->pev->absmin.y && c->y <= pSw->pev->absmax.y
				&& c->z + 36.0f >= pSw->pev->absmin.z - 40.0f && c->z <= pSw->pev->absmax.z)
			{
				bool have = false;
				for (auto a2 : spared)
					have = have || a2 == area;
				if (!have)
				{
					spared.push_back(area);
					patch.push_back(1000000 + int(&sw - &s_zeSw[0]));
				}
			}
		}
	}
	std::vector<int> ids;
	for (int id : patch)
	{
		bool have = false;
		for (int k : ids)
			have = have || k == id;
		if (!have)
			ids.push_back(id);
	}
	float bestScore = 1.0e18f;
	for (int id : ids)
	{
		float size = 0.0f, near = 1.0e18f;
		for (size_t i = 0; i < spared.size(); i++)
		{
			if (patch[i] != id)
				continue;
			size += spared[i]->GetSizeX() * spared[i]->GetSizeY();
			for (auto &e : ends)
				near = Q_min(near, float((*spared[i]->GetCenter() - e).LengthSquared()));
		}
		// (floor the end spares beats the end trigger's own floor, which it may well kill - ze_keep_surviving's
		// trigger is in the kill, the room beside it isn't)
		float score = ends.empty() ? -size : near + (id >= 1000000 ? 2000.0f * 2000.0f : 0.0f);
		{
			Vector c(0, 0, 0);
			int cnt = 0;
			for (size_t i = 0; i < spared.size(); i++)
				if (patch[i] == id)
				{
					c = c + *spared[i]->GetCenter();
					cnt++;
				}
			if (cnt)
				c = c * (1.0f / float(cnt));
			CONSOLE_ECHO("ls_mode ze:   spared patch%s: %d areas, %.0f sq u, round %.0f %.0f %.0f, %.0f from the end\n", id >= 1000000 ? " (the end trigger's)" : "", cnt, size, c.x, c.y, c.z, sqrtf(near));
		}
		// (a scrap of floor - a ledge, a sill - isn't somewhere a group holds out)
		if (size < 64.0f * 64.0f && id < 1000000)
			continue;
		if (score < bestScore || (score == bestScore && size > bestSize))
		{
			bestScore = score;
			bestSize = size;
			best = id;
		}
	}
	Vector mid(0, 0, 0);
	for (size_t i = 0; i < spared.size(); i++)
		if (patch[i] == best && !ids.empty())
		{
			s_zeZone.push_back(spared[i]);
			mid = mid + *spared[i]->GetCenter();
		}
	CVAR_SET_FLOAT("bot_ls_ze_safe", (best >= 0 && best < 1000000 && !s_zeZone.empty()) ? 1.0f : 0.0f);
	// (every area under the hurt - one box over the whole map, the way out not walked when the nav
	// was learned: behind the end's doors, on a train or a heli): the escape is held where the end
	// goes off, the areas round its switch
	if (s_zeZone.empty() && !ends.empty())
	{
		s_zeLoose = true;
		for (auto area : TheNavAreaList)
			if ((*area->GetCenter() - ends[0]).IsLengthLessThan(500.0f))
			{
				s_zeZone.push_back(area);
				mid = mid + *area->GetCenter();
			}
	}
	if (!s_zeZone.empty())
	{
		mid = mid * (1.0f / float(s_zeZone.size()));
		// (the middle: the zone's area nearest the average)
		CNavArea *pMid = s_zeZone[0];
		for (auto area : s_zeZone)
			if ((*area->GetCenter() - mid).LengthSquared() < (*pMid->GetCenter() - mid).LengthSquared())
				pMid = area;
		s_zeAt = *pMid->GetCenter();
		for (auto area : s_zeZone)
			s_zeRadius = Q_max(s_zeRadius, float((*area->GetCenter() - s_zeAt).Make2D().Length()));
		s_zeHaveZone = true;
	}
	int endCount = 0;
	for (auto &sw : s_zeSw)
		endCount += sw.end ? 1 : 0;
	// (a named door nothing ever opens - nothing targets its name: no trigger, button, manager or relay -
	// is a wall, not a hold: the paths go round it. HTC's "impassable" doors had the humans waiting at
	// them for the whole round)
	{
		std::vector<const char *> targeted;
		edict_t *pEdict = INDEXENT(1);
		for (int e = 1; e < gpGlobals->maxEntities; e++, pEdict++)
		{
			if (pEdict->free || !pEdict->pvPrivateData)
				continue;
			if (!FStringNull(pEdict->v.target))
				targeted.push_back(STRING(pEdict->v.target));
			if (FClassnameIs(&pEdict->v, "multi_manager"))
			{
				CMultiManager *pMM = static_cast<CMultiManager *>(CBaseEntity::Instance(pEdict));
				for (int i = 0; pMM && i < pMM->m_cTargets && i < MAX_MM_TARGETS; i++)
					targeted.push_back(STRING(pMM->m_iTargetName[i]));
			}
		}
		int walls = 0;
		const char *doors[] = { "func_door", "func_door_rotating" };
		for (const char *cls : doors)
		{
			CBaseEntity *pDoor = nullptr;
			while ((pDoor = UTIL_FindEntityByClassname(pDoor, cls)) != nullptr)
			{
				if (FStringNull(pDoor->pev->targetname))
					continue;
				const char *name = STRING(pDoor->pev->targetname);
				bool opened = false;
				for (const char *t : targeted)
					opened = opened || FStrEq(t, name);
				if (!opened)
				{
					LsModeBlockEnt(pDoor->entindex(), 1200.0f);
					walls++;
				}
			}
		}
		if (walls)
			CONSOLE_ECHO("ls_mode ze: %d named door(s) nothing opens, kept out of the way\n", walls);
	}
	// (no escape of its own on the nav - the end goes off on a train's or a heli's last stop: the
	// escape is the ride, got on where it starts and stayed on; bot_ls_ride)
	// (and when the escape's floor isn't walked to from the spawn - past a gap only a ride crosses: a cloud,
	// a train, a heli whose last stop is a teleport into the end's room - the ride that gets there: one with a
	// stop near the escape, the end's switch, or a teleport into the escape)
	bool walkedTo = false;
	if (s_zeHaveZone && !s_zeLoose)
	{
		std::vector<CNavArea *> all(TheNavAreaList.begin(), TheNavAreaList.end());
		std::sort(all.begin(), all.end());
		std::vector<char> in;
		ZeWalked(all, in, false);
		for (CNavArea *z : s_zeZone)
		{
			auto it = std::lower_bound(all.begin(), all.end(), z);
			walkedTo = walkedTo || (it != all.end() && *it == z && in[it - all.begin()]);
		}
	}
	if (((s_zeLoose || !s_zeHaveZone) || !walkedTo) && (!ends.empty() || s_zeHaveZone))
	{
		std::vector<Vector> near;
		if (s_zeHaveZone)
			near.push_back(s_zeAt);
		for (const Vector &e : ends)
			near.push_back(e);
		for (CBaseEntity *pT = nullptr; (pT = UTIL_FindEntityByClassname(pT, "trigger_teleport")) != nullptr;)
		{
			CBaseEntity *pD = FStringNull(pT->pev->target) ? nullptr : UTIL_FindEntityByTargetname(nullptr, STRING(pT->pev->target));
			if (!pD)
				continue;
			for (size_t k = 0; k < (s_zeHaveZone ? 1u : 0u) + ends.size() && k < 4; k++)
				if ((pD->pev->origin - near[k]).IsLengthLessThan(800.0f))
				{
					near.push_back((pT->pev->absmin + pT->pev->absmax) * 0.5f);
					break;
				}
		}
		for (const Vector &v : near)
			if (s_zeRide < 0)
				s_zeRide = LsRideEscape(v, 900.0f, &s_zeRideBoard);
	}
	// (or the ride the end's own switch sets going - ze_moon_palace_b3's train: its button sets it off and the end
	// after it, the train the way out; got on where it stands)
	if (s_zeRide < 0 && (s_zeLoose || !s_zeHaveZone || !walkedTo))
		for (int r = 0; r < LsRideCount() && s_zeRide < 0; r++)
		{
			CBaseEntity *pR = LsRideEntity(r);
			if (!pR || FStringNull(pR->pev->targetname))
				continue;
			for (auto &sw : s_zeSw)
				if (sw.end && ZeReaches(sw, pR->pev->targetname))
				{
					int st = LsRideBoardNear(r, pR->pev->origin);
					if (st >= 0)
					{
						s_zeRide = r;
						s_zeRideBoard = st;
					}
					break;
				}
		}
	// (or the ride that flies through the end's own trigger - ze_jurassicpark4's heli sets off the end as it goes,
	// the end's hurt holed along its way: on it, the humans live)
	if (s_zeRide < 0 && (s_zeLoose || !s_zeHaveZone || !walkedTo))
		for (auto &sw : s_zeSw)
		{
			CBaseEntity *pSw = sw.ent;
			if (!sw.end || sw.kind != ZE_SW_WALK || !pSw)
				continue;
			for (int r = 0; r < LsRideCount() && s_zeRide < 0; r++)
				if (LsRideCrosses(r, pSw->pev->absmin, pSw->pev->absmax))
				{
					CBaseEntity *pR = LsRideEntity(r);
					int st = pR ? LsRideBoardNear(r, pR->pev->origin) : -1;
					if (st >= 0)
					{
						s_zeRide = r;
						s_zeRideBoard = st;
					}
				}
		}
	if (s_zeRide >= 0)
		CONSOLE_ECHO("ls_mode ze: the escape is a ride (mover %d, on at stop %d)\n", s_zeRide, s_zeRideBoard);
	CONSOLE_ECHO("ls_mode ze: %d end hurt(s), %d areas in its box, %d of them spared; the escape %s (%d areas, r %.0f at %.0f %.0f %.0f), %d switches, %d set the end off\n",
		int(s_zeHurts.size()), boxed, int(spared.size()), s_zeHaveZone ? "found" : "not found", int(s_zeZone.size()), s_zeRadius, s_zeAt.x, s_zeAt.y, s_zeAt.z,
		int(s_zeSw.size()), endCount);
	{
		static int s_frontierFor = -1;
		CBaseEntity *pS = UTIL_FindEntityByClassname(nullptr, "info_player_start");
		Vector goal = s_zeHaveZone ? s_zeAt : !ends.empty() ? ends[0] : pS ? pS->pev->origin : Vector(0, 0, 0);
		ZeReachReport(goal, s_frontierFor != g_lsNavLoads);
		s_frontierFor = g_lsNavLoads;
	}
}

Vector LsZpOnMeshPublic(const Vector &pos);	// (cs_bot_ls_zombie.cpp)

// Floors either side of a door, a wall the map breaks or a toggled wall, left unjoined by the nav's
// generation (it walks through them, but a thick one leaves no areas meeting across it -
// ze_blackmesa_cave's wall a trigger blows open): joined both ways, once a nav. Shut, it's a hold or
// shot out like any other (LsZeGateAhead)

// What the humans walk to from their spawn over the nav's links and ladders (by area index into all)
// (teleports: from where each teleport sends you too - the walk there is the map's business, the hops on from
// it ours: ze_moon_palace_b3's portal lands on a far side whose stair of jump-high steps the nav left unlinked)
static void ZeWalked(const std::vector<CNavArea *> &all, std::vector<char> &in, bool teleports)
{
	in.assign(all.size(), 0);
	CBaseEntity *pStart = UTIL_FindEntityByClassname(nullptr, "info_player_start");
	CNavArea *from = pStart ? TheNavAreaGrid.GetNearestNavArea(&pStart->pev->origin) : nullptr;
	if (!from)
		return;
	auto idx = [&](CNavArea *a) -> int {
		auto it = std::lower_bound(all.begin(), all.end(), a);
		return (it != all.end() && *it == a) ? int(it - all.begin()) : -1;
	};
	std::vector<CNavArea *> todo(1, from);
	in[idx(from)] = 1;
	if (teleports)
		for (CBaseEntity *pD = nullptr; (pD = UTIL_FindEntityByClassname(pD, "info_teleport_destination")) != nullptr;)
		{
			Vector at = pD->pev->origin;
			CNavArea *d = TheNavAreaGrid.GetNearestNavArea(&at);
			int k = d ? idx(d) : -1;
			if (k >= 0 && !in[k])
			{
				in[k] = 1;
				todo.push_back(d);
			}
		}
	while (!todo.empty())
	{
		CNavArea *a = todo.back();
		todo.pop_back();
		std::vector<CNavArea *> next;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < a->GetAdjacentCount((NavDirType)dir); k++)
				next.push_back(a->GetAdjacentArea((NavDirType)dir, k));
		const NavLadderList *up = a->GetLadderList(LADDER_UP);
		for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
		{
			CNavArea *tops[4] = { (*it)->m_topForwardArea, (*it)->m_topLeftArea, (*it)->m_topRightArea, (*it)->m_topBehindArea };
			for (CNavArea *t : tops)
				next.push_back(t);
		}
		const NavLadderList *down = a->GetLadderList(LADDER_DOWN);
		for (NavLadderList::const_iterator it = down->begin(); it != down->end(); it++)
			next.push_back((*it)->m_bottomArea);
		for (CNavArea *b : next)
		{
			int j = b ? idx(b) : -1;
			// (a train's link isn't a walk: from its second round on ze_dustwood_lb's escape was one, over its heli's link,
			// and nobody called the heli)
			if (j >= 0 && !in[j] && !teleports && LsRideTrainLink(b, a))
				continue;
			if (j >= 0 && !in[j])
			{
				in[j] = 1;
				todo.push_back(b);
			}
		}
	}
}

// A hop from A to B: a player gets from one to the other over what's between - a sill, a kerb, a low wall, a
// gap a step wide - with a jump at most (the hull clear that high), and floor under the way (no pit). The nav
// generation steps from node to node a step at a time and never over these, so a spawn behind one was cut
// off from the map (ze_jurassicpark4's spawn sill)
// Where a player's hull really stands near a nav spot (a nav area's height can be off by a step - a stair of
// jump-high steps generated as one slab at its foot): the hull dropped from a little above; the nav's z if none
static float ZeHullFloor(const Vector &p, float navZ)
{
	TraceResult tr;
	Vector top(p.x, p.y, navZ + 40.0f + HalfHumanHeight), bottom(p.x, p.y, navZ - 40.0f + HalfHumanHeight);
	UTIL_TraceHull(top, bottom, ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.flFraction >= 1.0f)
		return navZ;
	return tr.vecEndPos.z - HalfHumanHeight;
}

static bool ZeHop(CNavArea *A, CNavArea *B)
{
	Vector pa, pb;
	A->GetClosestPointOnArea(B->GetCenter(), &pa);
	B->GetClosestPointOnArea(&pa, &pb);
	Vector d = (pb - pa);
	d.z = 0.0f;
	float len = d.Length();
	if (len > 128.0f || pb.z - pa.z > 54.0f + 40.0f || pa.z - pb.z > 150.0f)
		return false;
	Vector dir = len > 1.0f ? d * (1.0f / len) : (*B->GetCenter() - *A->GetCenter()).Normalize();
	dir.z = 0.0f;
	// (a little way into each area: the edge itself can be the wall's foot)
	Vector a = pa - dir * 12.0f, b = pb + dir * 12.0f;
	a.z = ZeHullFloor(a, A->GetZ(&a));
	b.z = ZeHullFloor(b, B->GetZ(&b));
	if (b.z - a.z > 54.0f)
		return false;
	float top = Q_max(a.z, b.z);
	TraceResult tr;
	for (float raise : { StepHeight, 36.0f, 54.0f })
	{
		Vector ha(a.x, a.y, top + raise + HalfHumanHeight + 1.0f), hb(b.x, b.y, ha.z);
		// (room to jump that high where it takes off)
		UTIL_TraceHull(Vector(a.x, a.y, a.z + HalfHumanHeight + 1.0f), ha, ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction < 1.0f)
			return false;
		UTIL_TraceHull(ha, hb, ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction < 1.0f)
			continue;
		// (floor under the way, every 24 units: not a jump over a pit)
		for (float t = 24.0f; t < len + 24.0f; t += 24.0f)
		{
			Vector p = a + dir * t;
			UTIL_TraceLine(Vector(p.x, p.y, ha.z), Vector(p.x, p.y, Q_min(a.z, b.z) - 64.0f), ignore_monsters, nullptr, &tr);
			if (tr.flFraction >= 1.0f)
				return false;
		}
		return true;
	}
	return false;
}

// Links up a wall nobody climbs: a nav link rising more than a boost reaches (132) where a player's hull, set down
// at each end, still has more than that to go - no ladder, teleport or ride. A learned nav can carry them (a fall
// taken back the other way): ze_blackmesa_cave had two dozen up the 350-unit wall under its balcony, and its humans
// ran at it instead of taking the stairs round. Cut one way (the drop down stays). A floor the nav set too low (a
// grate over a pit: the area at the pit's floor) is found by the hull and kept
extern cvar_t cv_bot_ls_learn_dbg;
static void ZeCutClimbs()
{
	int cut = 0;
	std::vector<std::pair<CNavArea *, CNavArea *>> out;
	for (CNavArea *A : TheNavAreaList)
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
				if (!B)
					continue;
				Vector pa, pb;
				A->GetClosestPointOnArea(B->GetCenter(), &pa);
				B->GetClosestPointOnArea(&pa, &pb);
				if (pb.z - pa.z <= 132.0f || LsIoTeleport(B, A) || LsRideLink(B, A))
					continue;
				Vector d = (pb - pa);
				d.z = 0.0f;
				Vector dd = d.IsLengthGreaterThan(1.0f) ? d.Normalize() : (*B->GetCenter() - *A->GetCenter()).Normalize();
				dd.z = 0.0f;
				Vector a = pa - dd * 12.0f, b = pb + dd * 12.0f;
				// (the higher area standing on the lower one's own patch - a platform in a big floor area: the near point
				// is under it, where the hull would find the platform's top. Taken outside its nearest side instead -
				// ze_safe_base4's humans ran at its trigger platform's 150-unit side for a minute)
				const Extent *eb = B->GetExtent();
				if (pa.x > eb->lo.x && pa.x < eb->hi.x && pa.y > eb->lo.y && pa.y < eb->hi.y)
				{
					float side[4] = { pa.x - eb->lo.x, eb->hi.x - pa.x, pa.y - eb->lo.y, eb->hi.y - pa.y };
					Vector out[4] = { Vector(-1, 0, 0), Vector(1, 0, 0), Vector(0, -1, 0), Vector(0, 1, 0) };
					int bs = 0;
					for (int q = 1; q < 4; q++)
						if (side[q] < side[bs])
							bs = q;
					Vector edge = pa + out[bs] * side[bs];
					a = edge + out[bs] * 20.0f;
					b = edge - out[bs] * 20.0f;
				}
				// (the hull's floor at each end: from up to 200 above the nav's height down)
				TraceResult tr;
				float za = A->GetZ(&a), zb = B->GetZ(&b);
				UTIL_TraceHull(Vector(a.x, a.y, za + 200.0f + HalfHumanHeight), Vector(a.x, a.y, za - 40.0f + HalfHumanHeight), ignore_monsters, human_hull, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f)
					za = tr.vecEndPos.z - HalfHumanHeight;
				UTIL_TraceHull(Vector(b.x, b.y, zb + 40.0f + HalfHumanHeight), Vector(b.x, b.y, zb - 40.0f + HalfHumanHeight), ignore_monsters, human_hull, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f)
					zb = tr.vecEndPos.z - HalfHumanHeight;
				// (out of water a player swims up: not a climb - ze_keep_surviving_dp_v2's pool - when the water comes up
				// near the top; out of a puddle nobody swims 280 up: ze_jurassicpark4's 8-deep pool under its bridges)
				float wz = (LsZeOff() & 32) ? za + 4.0f : zb - 40.0f;
				// (a func_water brush too - the engine's point contents is the world's only: ze_jurassicpark4's lake)
				auto wet = [](const Vector &v) {
					if (POINT_CONTENTS(v) == CONTENTS_WATER)
						return true;
					for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr;)
						if (pW->pev->skin == CONTENTS_WATER && v.x > pW->pev->absmin.x && v.x < pW->pev->absmax.x && v.y > pW->pev->absmin.y && v.y < pW->pev->absmax.y
							&& v.z > pW->pev->absmin.z && v.z < pW->pev->absmax.z)
							return true;
					return false;
				};
				bool water = wet(Vector(a.x, a.y, wz)) || POINT_CONTENTS(Vector(b.x, b.y, zb - 40.0f)) == CONTENTS_WATER
					|| POINT_CONTENTS(Vector((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, wz)) == CONTENTS_WATER;
				// (and out of it only where a player climbs out: the floor at most a water jump above the surface, and a face under
				// it to push off - ze_jurassicpark4's pier is a deck over the lake, nothing under its edge; nobody gets back on it)
				if (water && zb - za > 132.0f)
				{
					float surf = wz;
					while (surf < wz + 400.0f && wet(Vector(a.x, a.y, surf + 4.0f)))
						surf += 4.0f;
					Vector toB = b - a;
					toB.z = 0.0f;
					toB = toB.IsLengthGreaterThan(1.0f) ? toB.Normalize() : Vector(1, 0, 0);
					TraceResult tf;
					Vector from(a.x, a.y, surf - 6.0f);
					UTIL_TraceLine(from, from + toB * 80.0f, ignore_monsters, nullptr, &tf);
					bool face = tf.flFraction < 1.0f && Q_fabs(tf.vecPlaneNormal.z) < 0.3f;
					if (zb > surf + 30.0f || !face)
						water = false;
				}
				if (zb - za > 132.0f && !water)
					out.push_back(std::make_pair(A, B));
			}
	for (auto &l : out)
	{
		if (cut < 24 && cv_bot_ls_learn_dbg.value > 0.0f)
			CONSOLE_ECHO("ls_mode ze:   cut %d (%.0f %.0f %.0f) -> %d (%.0f %.0f %.0f)\n", int(l.first->GetID()), l.first->GetCenter()->x, l.first->GetCenter()->y,
				l.first->GetCenter()->z, int(l.second->GetID()), l.second->GetCenter()->x, l.second->GetCenter()->y, l.second->GetCenter()->z);
		l.first->Disconnect(l.second);
		cut++;
	}
	if (cut)
		CONSOLE_ECHO("ls_mode ze: %d links up walls nobody climbs cut (more than a boost, no ladder)\n", cut);
}

// Out from the humans' spawn: where the walk stops beside floor it can't get to, a hop over to it is looked
// for and linked (both ways when the way back is one too), and the walk goes on from there - a few rounds
static void ZeHopsFromSpawn()
{
	std::vector<CNavArea *> all(TheNavAreaList.begin(), TheNavAreaList.end());
	std::sort(all.begin(), all.end());
	int made = 0;
	for (int round = 0; round < 8; round++)
	{
		std::vector<char> in;
		ZeWalked(all, in, true);
		int now = 0;
		for (size_t i = 0; i < all.size(); i++)
		{
			if (!in[i])
				continue;
			CNavArea *A = all[i];
			const Extent *ea = A->GetExtent();
			for (size_t j = 0; j < all.size(); j++)
			{
				if (in[j])
					continue;
				CNavArea *B = all[j];
				const Extent *eb = B->GetExtent();
				float gap = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
				if (gap > 128.0f || Q_fabs(B->GetCenter()->z - A->GetCenter()->z) > 160.0f || A->IsConnected(B, NUM_DIRECTIONS))
					continue;
				if (!ZeHop(A, B))
					continue;
				Vector dd = *B->GetCenter() - *A->GetCenter();
				NavDirType dir = Q_fabs(dd.x) > Q_fabs(dd.y) ? (dd.x > 0 ? EAST : WEST) : (dd.y > 0 ? SOUTH : NORTH);
				A->ConnectTo(B, dir);
				if (!B->IsConnected(A, NUM_DIRECTIONS) && ZeHop(B, A))
					B->ConnectTo(A, OppositeDirection(dir));
				now++;
			}
		}
		made += now;
		if (!now)
			break;
	}
	if (made)
		CONSOLE_ECHO("ls_mode ze: %d hops (sills, kerbs, low walls) linked out from the humans' spawn\n", made);
}

// Links across something only the map opens (a breakable only a trigger breaks, a wall that toggles): very dear
// while it stands - ze_blackmesa_cave's blast wall goes when someone walks onto its balcony, and its humans stood at the
// wall, on the shortest way, instead of taking the stairs up to that balcony
struct ZeGateLink { unsigned int from, to; EHANDLE gate; };
static std::vector<ZeGateLink> s_zeGateLinks;
static int s_zeGateLinksFor = -1;
static bool ZeGateLinkShut(const CNavArea *from, const CNavArea *to)
{
	if (s_zeGateLinksFor != g_lsNavLoads)
		return false;
	for (auto &g : s_zeGateLinks)
		if (g.from == from->GetID() && g.to == to->GetID())
		{
			CBaseEntity *p = g.gate;
			return p && p->pev->solid != SOLID_NOT && !(p->pev->effects & EF_NODRAW);
		}
	return false;
}

// Level links a body's hull can't cross where a line can - a player clip the nav was learned across (the learner's
// lines go through clips): dear at nav load, not cut (cutting them cut good links before - round 30's ZeCutClipped).
// ze_mario_tower_lg's bridge ends at a clip wall the nav runs through; the real way to its far side, a teleport, was
// 6000 dearer and never taken
// A nav ladder its generation got no height for (its top at its bottom - a breakable stood across it, ze_mario_tower_lg's
// "ladder_mario_001" in front of the way up from its west teleports' landing): its func_ladder's height again, bottom to
// the floor at its foot. Without it the way through those teleports never climbed and the bridge was the only way
cvar_t cv_bot_ls_ze_ladder_mend = { "bot_ls_ze_ladder_mend", "1", FCVAR_SERVER, 1.0f, nullptr };
static void ZeLadderMend()
{
	if (cv_bot_ls_ze_ladder_mend.value <= 0.0f)
		return;
	int mended = 0;
	for (CNavLadder *L : TheNavLadderList)
	{
		if (L->m_top.z - L->m_bottom.z >= 32.0f)
			continue;
		for (CBaseEntity *pL = nullptr; (pL = UTIL_FindEntityByClassname(pL, "func_ladder")) != nullptr;)
		{
			const Vector &lo = pL->pev->absmin, &hi = pL->pev->absmax;
			if (L->m_top.x < lo.x - 24.0f || L->m_top.x > hi.x + 24.0f || L->m_top.y < lo.y - 24.0f || L->m_top.y > hi.y + 24.0f
				|| L->m_top.z < lo.z - 24.0f || L->m_top.z > hi.z + 24.0f || hi.z - lo.z < 48.0f)
				continue;
			float bottom = lo.z;
			if (L->m_bottomArea)
				bottom = Q_max(bottom, L->m_bottomArea->GetZ(&L->m_bottom));
			L->m_bottom.z = bottom;
			L->m_top.z = Q_max(L->m_top.z, hi.z);
			L->m_length = L->m_top.z - L->m_bottom.z;
			mended++;
			break;
		}
	}
	if (mended)
		CONSOLE_ECHO("ls_mode ze: %d ladders given their height back (the nav had them flat)\n", mended);
}

struct ZeClipLink { unsigned int from, to; };
static std::vector<ZeClipLink> s_zeClipDear;
static int s_zeClipDearFor = -1;
cvar_t cv_bot_ls_ze_ride_alone = { "bot_ls_ze_ride_alone", "1", FCVAR_SERVER, 1.0f, nullptr };	// (the escape ride's start pressed by whoever's there when nobody else is near; 0 off)
cvar_t cv_bot_ls_ze_end_step = { "bot_ls_ze_end_step", "1", FCVAR_SERVER, 1.0f, nullptr };	// (off an arrived ride straight into the end's trigger; 0 off)
cvar_t cv_bot_ls_ze_gap_cost = { "bot_ls_ze_gap_cost", "1", FCVAR_SERVER, 1.0f, nullptr };	// (gap jumps dearer than walks; 0 off)
cvar_t cv_bot_ls_ze_clip_cost = { "bot_ls_ze_clip_cost", "0", FCVAR_SERVER, 0.0f, nullptr };	// (off: 780 links on ze_blackmesa_cave, most of them good - round 46)
static void ZeClipDearRead()
{
	s_zeClipDear.clear();
	s_zeClipDearFor = g_lsNavLoads;
	if (cv_bot_ls_ze_clip_cost.value <= 0.0f)
		return;
	for (CNavArea *A : TheNavAreaList)
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
				if (!B || B == A)
					continue;
				Vector pa, pb;
				A->GetClosestPointOnArea(B->GetCenter(), &pa);
				B->GetClosestPointOnArea(&pa, &pb);
				if (Q_fabs(pb.z - pa.z) > StepHeight)
					continue;
				// (from a little back inside A to a little inside B, a step up high: a step or a sill doesn't count)
				Vector d = pb - pa;
				d.z = 0.0f;
				Vector dirv = d.IsLengthLessThan(1.0f) ? (*B->GetCenter() - *A->GetCenter()) : d;
				dirv.z = 0.0f;
				if (dirv.IsLengthLessThan(1.0f))
					continue;
				dirv = dirv.Normalize();
				float z = Q_max(pa.z, pb.z) + HalfHumanHeight + StepHeight + 2.0f;
				Vector a(pa.x - dirv.x * 20.0f, pa.y - dirv.y * 20.0f, z), b(pb.x + dirv.x * 20.0f, pb.y + dirv.y * 20.0f, z);
				TraceResult th;
				UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &th);
				if (th.fStartSolid || th.flFraction >= 1.0f || th.pHit != ENT(0) || th.vecPlaneNormal.z >= 0.7f)
					continue;
				// (nor a low gap a crouched body gets through)
				Vector ac(a.x, a.y, Q_max(pa.z, pb.z) + 18.0f + StepHeight + 2.0f), bc(b.x, b.y, ac.z);
				UTIL_TraceHull(ac, bc, ignore_monsters, head_hull, nullptr, &th);
				if (!th.fStartSolid && th.flFraction >= 1.0f)
					continue;
				// (a line through at chest height clear: nothing a point sees - a clip)
				TraceResult tl;
				Vector la(a.x, a.y, Q_max(pa.z, pb.z) + 40.0f), lb(b.x, b.y, la.z);
				UTIL_TraceLine(la, lb, ignore_monsters, nullptr, &tl);
				if (tl.flFraction < 1.0f || tl.fStartSolid)
					continue;
				s_zeClipDear.push_back({ A->GetID(), B->GetID() });
			}
	if (!s_zeClipDear.empty())
		CONSOLE_ECHO("ls_mode ze: %d level links a body can't cross where a line can (clips), dear\n", int(s_zeClipDear.size()));
}

static bool ZeClipDear(const CNavArea *from, const CNavArea *to)
{
	if (s_zeClipDearFor != g_lsNavLoads || s_zeClipDear.empty())
		return false;
	for (auto &c : s_zeClipDear)
		if (c.from == from->GetID() && c.to == to->GetID())
			return true;
	return false;
}

static void ZeLinkAcross()
{
	int made = 0;
	s_zeGateLinks.clear();
	s_zeGateLinksFor = g_lsNavLoads;
	const char *classes[] = { "func_door", "func_door_rotating", "func_breakable", "func_wall_toggle" };
	for (const char *cls : classes)
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
		{
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax, size = hi - lo;
			if (size.z < 48.0f)
				continue;	// (a floor or a step)
			if (FClassnameIs(pEnt->pev, "func_breakable") && pEnt->pev->takedamage == DAMAGE_NO && FStringNull(pEnt->pev->targetname))
				continue;	// (one that never goes)
			bool thinX = size.x < size.y;
			float thick = thinX ? size.x : size.y, w = thinX ? size.y : size.x;
			if (thick > 256.0f || w < 32.0f)
				continue;
			Vector mid = (lo + hi) * 0.5f;
			for (float frac : { 0.0f, -0.3f, 0.3f })
			{
				Vector a = mid, b = mid;
				float off = frac * w;
				CNavArea *A = nullptr, *B = nullptr;
				// (the first floor out from each face)
				for (float out = 8.0f; out <= 64.0f && (!A || !B); out += 14.0f)
				{
					float half = thick * 0.5f + out;
					if (thinX) { a = Vector(mid.x - half, mid.y + off, lo.z + 24.0f); b = Vector(mid.x + half, mid.y + off, lo.z + 24.0f); }
					else { a = Vector(mid.x + off, mid.y - half, lo.z + 24.0f); b = Vector(mid.x + off, mid.y + half, lo.z + 24.0f); }
					if (!A)
						A = TheNavAreaGrid.GetNavArea(&a, 60.0f);
					if (!B)
						B = TheNavAreaGrid.GetNavArea(&b, 60.0f);
				}
				// (a drop beyond it - a shaft down to water, a lower level: ze_nuke_v1's trigger-broken door opens onto a
				// fall into the pool its lower level starts at - linked down one way, to the floor the fall lands on)
				bool dropBeyond = false;
				for (int side = 0; side < 2 && A && !B; side++)
				{
					Vector from = side ? a : b;
					CNavArea *near = side ? B : A;
					if (!near)
						continue;
					TraceResult td;
					Vector top(from.x, from.y, near->GetZ(&from) + HalfHumanHeight + 2.0f);
					UTIL_TraceHull(top, top - Vector(0, 0, 700.0f), ignore_monsters, human_hull, nullptr, &td);
					if (td.fStartSolid || td.flFraction >= 1.0f)
						continue;
					Vector land = td.vecEndPos - Vector(0, 0, HalfHumanHeight - 8.0f);
					bool water = POINT_CONTENTS(land + Vector(0, 0, 8.0f)) == CONTENTS_WATER;
					float fall = near->GetZ(&from) - land.z;
					if (fall < 60.0f || (fall > 450.0f && !water))
						continue;
					CNavArea *low = TheNavAreaGrid.GetNavArea(&land, 60.0f);
					if (!low)
						continue;
					if (side == 0) { B = low; b = land; }
					dropBeyond = true;
				}
				if (!A || !B || A == B || (!dropBeyond && Q_fabs(A->GetZ(&a) - B->GetZ(&b)) > 24.0f))
					continue;
				if (dropBeyond)
				{
					// (the way to the shaft clear of everything but the gate)
					TraceResult tg;
					Vector ha2(a.x, a.y, A->GetZ(&a) + HalfHumanHeight + StepHeight), hb2(b.x, b.y, ha2.z);
					UTIL_TraceHull(ha2, Vector(hb2.x, hb2.y, ha2.z), ignore_monsters, human_hull, pEnt->edict(), &tg);
					if (tg.fStartSolid || tg.flFraction < 1.0f)
						continue;
					NavDirType ab2 = thinX ? (b.x > a.x ? EAST : WEST) : (b.y > a.y ? SOUTH : NORTH);
					if (!A->IsConnected(B, NUM_DIRECTIONS)) { A->ConnectTo(B, ab2); made++; }
					if ((FClassnameIs(pEnt->pev, "func_breakable") && (pEnt->pev->spawnflags & SF_BREAK_TRIGGER_ONLY)) || FClassnameIs(pEnt->pev, "func_wall_toggle"))
					{
						ZeGateLink g1;
						g1.from = A->GetID(); g1.to = B->GetID(); g1.gate = pEnt;
						s_zeGateLinks.push_back(g1);
					}
					break;
				}
				// (nothing but it between: a hull a step up, from one to the other, meets only this)
				TraceResult tr;
				Vector ha(a.x, a.y, Q_max(A->GetZ(&a), B->GetZ(&b)) + HalfHumanHeight + StepHeight), hb(b.x, b.y, ha.z);
				UTIL_TraceHull(ha, hb, ignore_monsters, human_hull, pEnt->edict(), &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
				{
					// (through the entity itself is fine: ignoring it, the way must be clear)
					continue;
				}
				NavDirType ab = thinX ? EAST : SOUTH, ba = thinX ? WEST : NORTH;
				if (!A->IsConnected(B, NUM_DIRECTIONS)) { A->ConnectTo(B, ab); made++; }
				if (!B->IsConnected(A, NUM_DIRECTIONS)) { B->ConnectTo(A, ba); made++; }
				if ((FClassnameIs(pEnt->pev, "func_breakable") && (pEnt->pev->spawnflags & SF_BREAK_TRIGGER_ONLY)) || FClassnameIs(pEnt->pev, "func_wall_toggle"))
				{
					ZeGateLink g1, g2;
					g1.from = A->GetID(); g1.to = B->GetID(); g1.gate = pEnt;
					g2.from = B->GetID(); g2.to = A->GetID(); g2.gate = pEnt;
					s_zeGateLinks.push_back(g1);
					s_zeGateLinks.push_back(g2);
				}
				break;
			}
		}
	}
	if (made)
		CONSOLE_ECHO("ls_mode ze: %d links made across doors and walls the map opens\n", made);
	// (and the nav's own links through one - learned while it was gone)
	for (const char *cls : { "func_breakable", "func_wall_toggle" })
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
		{
			if (FClassnameIs(pEnt->pev, "func_breakable") && !(pEnt->pev->spawnflags & SF_BREAK_TRIGGER_ONLY))
				continue;
			Vector lo = pEnt->pev->absmin - Vector(2, 2, 0), hi = pEnt->pev->absmax + Vector(2, 2, 0);
			Vector mid = (lo + hi) * 0.5f;
			for (CNavArea *A : TheNavAreaList)
			{
				if ((*A->GetCenter() - mid).Make2D().IsLengthGreaterThan(400.0f))
					continue;
				for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
					for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
					{
						CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
						if (!B)
							continue;
						Vector p0 = *A->GetCenter() + Vector(0, 0, 36.0f), p1 = *B->GetCenter() + Vector(0, 0, 36.0f);
						// (the segment through the box: slab test)
						float t0 = 0.0f, t1 = 1.0f;
						bool hit = true;
						for (int ax = 0; ax < 3 && hit; ax++)
						{
							float d = p1[ax] - p0[ax];
							if (Q_fabs(d) < 0.001f)
							{
								hit = p0[ax] >= lo[ax] && p0[ax] <= hi[ax];
								continue;
							}
							float ta = (lo[ax] - p0[ax]) / d, tb = (hi[ax] - p0[ax]) / d;
							if (ta > tb) { float x = ta; ta = tb; tb = x; }
							t0 = Q_max(t0, ta);
							t1 = Q_min(t1, tb);
							hit = t0 <= t1;
						}
						if (!hit)
							continue;
						ZeGateLink g;
						g.from = A->GetID(); g.to = B->GetID(); g.gate = pEnt;
						s_zeGateLinks.push_back(g);
					}
			}
		}
	}
	if (!s_zeGateLinks.empty())
		CONSOLE_ECHO("ls_mode ze: %d links through walls only the map opens (dear while they stand)\n", int(s_zeGateLinks.size()));

	// a drop with no way back up that a jump climbs (the generation links a jump down one way only, but a
	// rise of a crouch-jump or less is climbed): linked back, the hull's way up clear
	int ups = 0;
	for (CNavArea *B : TheNavAreaList)
	{
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < B->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *A = B->GetAdjacentArea((NavDirType)dir, k);
				if (!A || A == B || A->IsConnected(B, NUM_DIRECTIONS))
					continue;
				Vector pa, pb;
				A->GetClosestPointOnArea(B->GetCenter(), &pa);
				B->GetClosestPointOnArea(&pa, &pb);
				float rise = pb.z - pa.z;
				if (rise <= StepHeight || rise > 54.0f || (pb - pa).Make2D().IsLengthGreaterThan(48.0f))
					continue;
				// (a few steps' walk gets there - on up a ramp, whose side this is: walked. ze_dustwood_lb's last ramp: its
				// humans jumped at the deck beside it, over and over, and the heli went)
				if (LsNavStroll(A, B))
					continue;
				Vector d = (pb - pa).Make2D().IsLengthLessThan(1.0f) ? (*B->GetCenter() - *A->GetCenter()) : (pb - pa);
				d.z = 0.0f;
				d = d.Normalize();
				Vector land = pb + d * 20.0f;
				land.z = B->GetZ(&land);
				TraceResult tr;
				Vector up(pa.x, pa.y, pb.z + HalfHumanHeight * 0.5f + 2.0f), top(land.x, land.y, land.z + HalfHumanHeight * 0.5f + 2.0f);
				UTIL_TraceHull(Vector(pa.x, pa.y, pa.z + HalfHumanHeight * 0.5f + 2.0f), up, ignore_monsters, head_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					continue;
				UTIL_TraceHull(up, top, ignore_monsters, head_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					continue;
				A->ConnectTo(B, OppositeDirection((NavDirType)dir));
				ups++;
			}
	}
	if (ups)
		CONSOLE_ECHO("ls_mode ze: %d jump-downs a jump climbs back up linked\n", ups);
}

// Something breakable shut across the way (a barricade): everyone with it in sight shoots it, every frame -
// one shot a think, by the one whose path met it, took ze_blackmesa_cave's 1000-health boards 10-20 s with the
// zombies coming up behind
static EHANDLE s_zeBreak;
static float s_zeBreakAt = -1.0f;
static Vector ZeBreakAt(CBaseEntity *p)
{
	return LsBreakMid(p);
}
// In sight - a brush's middle is inside it (cs_bot_ls_stuck.cpp: LsSeesBrush)
static bool ZeSeesBrush(CCSBot *me, CBaseEntity *p, const Vector &at)
{
	return LsSeesBrush(me, p, at);
}

// Where to shoot a breakable from here: the nearest point of its box to the eye, a little inside - a big brush entity's
// middle can be deep inside it or behind another part (ze_mario_tower_lg's 2000-health wall, 1056 x 624: nobody saw
// its middle, nobody shot); its middle if that's the one in sight
// A floor any hit breaks (a breakable, flat, of a few health) - a shot through a barricade or past it that lands on one drops
// whoever's on it, or the way on with it. ze_mario_tower_lg's bridge behind the 2000-health wall, health 1: the wall's
// shooters broke it through the wall, round after round, before anyone crossed
static bool ZeFragileFloor(CBaseEntity *p)
{
	return LsFragileFloor(p);
}

// (the shared ones: cs_bot_ls_stuck.cpp - the shot safe past a barricade, careful shots near a fragile floor, where to aim)
static bool s_zeAimUnsafe = false;	// (the last ZeBreakAimFor found no point a shot at keeps off a fragile floor)
static bool ZeCarefulShot(CCSBot *me)
{
	return LsCarefulShot(me);
}

static Vector ZeBreakAimFor(CCSBot *me, CBaseEntity *p)
{
	return LsBreakAimFor(me, p, &s_zeAimUnsafe);
}

static void ZeBreakSeen(CBaseEntity *p)
{
	s_zeBreak = p;
	s_zeBreakAt = gpGlobals->time;
}

static bool ZeFacing(CCSBot *me, const Vector &at, float degrees)
{
	UTIL_MakeVectors(me->pev->v_angle);
	Vector to = (at - me->GetEyePosition()).Normalize();
	return DotProduct(gpGlobals->v_forward, to) > Q_cos(degrees * M_PI / 180.0f);
}

// (each frame, before the think's throttle: a human with the barricade in sight, no zombie on it, fires at it)
static bool s_zeBreakShot[MAX_CLIENTS + 1];
static int s_zeBreakShots = 0;	// (tests: shots fired at a barricade - ls_mode ze pack)
static void ZeBreakFire(CCSBot *me)
{
	CBaseEntity *p = s_zeBreak;
	float now = gpGlobals->time;
	if (!p || now - s_zeBreakAt > 8.0f || now < s_zeBreakAt || p->pev->takedamage == DAMAGE_NO || p->pev->health <= 0.0f
		|| p->pev->solid == SOLID_NOT || me->IsOnLadder())
		return;
	Vector at = ZeBreakAimFor(me, p);
	if (s_zeAimUnsafe || (at - me->pev->origin).IsLengthGreaterThan(1500.0f) || !ZeSeesBrush(me, p, at))
		return;
	CBasePlayer *pFoe = me->GetEnemy();
	// (a big barricade - a wall that takes a magazine or more - is kept shot at while the zombies are still a way off:
	// ze_mario_tower_lg's 2000-health wall was left whole while everyone fought, round after round)
	float keepOff = (p->pev->health >= 500.0f && !(LsZeOff() & 4194304)) ? 450.0f : 700.0f;
	if (me->IsAttacking() && pFoe && pFoe->IsAlive() && (pFoe->pev->origin - me->pev->origin).IsLengthLessThan(keepOff))
		return;
	if (me->IsAttacking() && keepOff < 700.0f)
		me->StopAttacking();
	me->SetLookAt("Loner-Strike: ze shoot it", &at, PRIORITY_HIGH, 0.3f);
	if (!ZeFacing(me, at, 8.0f))
		return;
	if (me->IsUsingKnife() || me->IsUsingGrenade())
		me->EquipBestWeapon(MUST_EQUIP);
	// (a pistol fires once a press: let go every other frame)
	int i = me->entindex();
	s_zeBreakShot[i] = !s_zeBreakShot[i] || !me->IsUsingPistol();
	if (s_zeBreakShot[i] && ZeCarefulShot(me))
	{
		me->PrimaryAttack();
		s_zeBreakShots++;
	}
}

static bool ZeInZone(const Vector &pos)
{
	if (!s_zeHaveZone)
		return false;
	CNavArea *area = TheNavAreaGrid.GetNavArea(&pos);
	if (!area)
		return false;
	for (auto a : s_zeZone)
		if (a == area)
			return true;
	return false;
}

static void ZeBoostRead();
// Once a moment: a new round reads the map again (its entities are new), a new nav too
static void ZeUpkeep()
{
	if (TheNavAreaList.empty())
		return;
	float roundAt = CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
	if (roundAt != s_zeRoundAt || s_zeNavFor != g_lsNavLoads)
	{
		// (a nav new to it: the links its generation left out - crates and ledges a jump climbs, seams,
		// gaps a running jump clears - made first, as on a deathrun course)
		if (s_zeNavFor != g_lsNavLoads)
		{
			LsZeNavRepair();
			ZeLinkAcross();
			ZeLadderMend();
			ZeClipDearRead();
			ZeCutClimbs();
			ZeBoostRead();	// (its links over thin walls in before any walk is worked out)
			ZeHopsFromSpawn();
			LsIoNavChanged();	// (the teleports' ways on looked at again with the new links)
		}
		s_zeRoundAt = roundAt;
		s_zeRideCalledAt = -100.0f;
		s_zeCallStart = -100.0f;
		s_zePresser = 0;
		s_zePresserSi = -1;
		s_zeRideNearSince = -1.0f;
		s_zeNavFor = g_lsNavLoads;
		s_zeEnd = false;
		ZeRead();
	}
}

// Focused fire: the humans holding (short of a shut way, at the escape, waiting for a ride) all shoot
// the zombie nearest to them first - one pushed back by all of them, not each its own (knockback holds a
// zombie off only while it's hit hard enough). Picked again every half second
void LsApiFocus(CBasePlayer *me, CBasePlayer *pTarget, float secs);
static int s_zeFocus = 0;
static float s_zeFocusAt = -1.0f;

static CBasePlayer *ZeFocus()
{
	float now = gpGlobals->time;
	if (now - s_zeFocusAt < 0.5f && s_zeFocusAt <= now)
	{
		CBasePlayer *p = s_zeFocus ? UTIL_PlayerByIndex(s_zeFocus) : nullptr;
		return p && p->IsAlive() ? p : nullptr;
	}
	s_zeFocusAt = now;
	s_zeFocus = 0;
	// (the humans' middle)
	Vector mid(0, 0, 0);
	int n = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (UTIL_IsValidPlayer(p) && p->IsAlive() && LsZpSide(i) == LS_ZP_HUMAN)
		{
			mid = mid + p->pev->origin;
			n++;
		}
	}
	if (!n)
		return nullptr;
	mid = mid * (1.0f / float(n));
	float best = 1100.0f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_ZOMBIE)
			continue;
		float d = (p->pev->origin - mid).Length();
		if (d < best)
		{
			best = d;
			s_zeFocus = i;
		}
	}
	return s_zeFocus ? UTIL_PlayerByIndex(s_zeFocus) : nullptr;
}


// ---- tests: where a player's body really gets to (ls_mode ze flood <x y z> [max]) ----------------------------
// A flood from the human spawn on a 24-unit grid with a player's hull - walking (steps up to 18), crouch-jumps up
// to 56, drops down to 450 (a fall a player lives through; water: any), crouching where standing doesn't fit - player clips count, as in play.
// Prints how far it got and the reached spot nearest the given point: what the nav learner missed, or a map no
// player gets through either
static bool s_floodBoost = false;	// (a teammate's boost - onto one crouched (92 up) or standing (128 up): tests, and learning with bot_ls_nav_boost)
cvar_t cv_bot_ls_nav_boost = { "bot_ls_nav_boost", "0", FCVAR_SERVER, 0.0f, nullptr };
// (the highest a crouch-jump goes in the flood: 56; Zombie Plague's climbs ask for 61 - a jump's 45 and the 18 a tuck lifts the
// feet make 63 for a player)
float g_lsBodyFloodJumpUp = 56.0f;
bool LsBodyFloodMove(const Vector &from, const Vector &to2, Vector *out, bool *crouch)
{
	TraceResult tr;
	for (int pass = 0; pass < 2; pass++)
	{
		const int hull = pass ? head_hull : human_hull;
		float half = pass ? 18.0f : HalfHumanHeight;
		Vector a(from.x, from.y, from.z - HalfHumanHeight + half);	// (origin for this hull, feet where they were)
		float prevUp = -1.0f;
		const float cj = g_lsBodyFloodJumpUp;
		for (float up : { 0.0f, StepHeight, cj, s_floodBoost ? 92.0f : cj, s_floodBoost ? 128.0f : cj })
		{
			// (the same height again without a boost: the same answer - not traced twice more)
			if (up == prevUp)
				continue;
			prevUp = up;
			Vector a2 = a + Vector(0, 0, up);
			if (up > 0.0f)
			{
				UTIL_TraceHull(a, a2, ignore_monsters, hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
					break;
			}
			Vector b(to2.x, to2.y, a2.z);
			UTIL_TraceHull(a2, b, ignore_monsters, hull, nullptr, &tr);
			if (tr.fStartSolid || tr.flFraction < 1.0f)
				continue;
			// (down to the ground there)
			UTIL_TraceHull(b, b - Vector(0, 0, 450.0f + up), ignore_monsters, hull, nullptr, &tr);
			if (tr.fStartSolid)
				continue;
			Vector land = tr.vecEndPos;
			bool water = POINT_CONTENTS(land) == CONTENTS_WATER;
			if (tr.flFraction >= 1.0f && !water)
			{
				// (deeper: into water only)
				UTIL_TraceHull(land, land - Vector(0, 0, 2000.0f), ignore_monsters, hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction >= 1.0f || POINT_CONTENTS(tr.vecEndPos + Vector(0, 0, 4)) != CONTENTS_WATER)
					return false;
				land = tr.vecEndPos;
			}
			else if (tr.flFraction < 1.0f && tr.vecPlaneNormal.z < 0.7f && !water)
				continue;	// (too steep to stand on)
			*out = land + Vector(0, 0, HalfHumanHeight - half);
			*crouch = pass != 0;
			return true;
		}
	}
	return false;
}

// The flood itself, from every spawn: each spot (a player's origin standing there, or crouched) and the spot it
// was reached from (-1: a start). Doors, breakables and toggled walls counted open; ladders climbed. Also the
// learner's (bot_ls_nav_drop set): where it reaches and the nav walk didn't, it seeds (cs_bot_ls_deathrun.cpp)
// (a spot the flood goes no further from - deathrun's learner: lava and hurt pits are reached, not crossed)
bool (*g_lsBodyFloodStop)(const Vector &feet) = nullptr;
bool g_lsBodyFloodSlant = false;	// (and running jumps at a slant too, corner to corner: deathrun's learner)
void LsBodyFlood(std::vector<Vector> &cells, std::vector<int> &parent, std::vector<char> &crouch, int maxCells, const Vector *from)
{
	bool boostWas = s_floodBoost;
	if (cv_bot_ls_nav_boost.value > 0.0f)
		s_floodBoost = true;
	cells.clear();
	parent.clear();
	crouch.clear();
	std::vector<std::pair<CBaseEntity *, int>> opened;
	const char *gates[] = { "func_door", "func_door_rotating", "func_breakable", "func_wall_toggle" };
	for (const char *cls : gates)
		for (CBaseEntity *pG = nullptr; (pG = UTIL_FindEntityByClassname(pG, cls)) != nullptr;)
			if (pG->pev->solid != SOLID_NOT)
			{
				opened.push_back(std::make_pair(pG, int(pG->pev->solid)));
				pG->pev->solid = SOLID_NOT;
				UTIL_SetOrigin(pG->pev, pG->pev->origin);
			}
	std::set<long long> seen;
	const float G = GenerationStepSize;
	auto key = [&](const Vector &v) -> long long {
		return ((long long)(floorf(v.x / G + 0.5f) + 4000) << 32) | ((long long)(floorf(v.y / G + 0.5f) + 4000) << 14) | (long long)(floorf(v.z / 32.0f) + 4000);
	};
	auto add = [&](const Vector &v, int from, bool cr) {
		if (!seen.insert(key(v)).second)
			return;
		cells.push_back(v);
		parent.push_back(from);
		crouch.push_back(cr ? 1 : 0);
	};
	TraceResult tr;
	const char *starts[] = { "info_player_start", "info_player_deathmatch" };
	if (from)
	{
		Vector o(floorf(from->x / G + 0.5f) * G, floorf(from->y / G + 0.5f) * G, from->z + HalfHumanHeight);
		UTIL_TraceHull(o + Vector(0, 0, 8), o - Vector(0, 0, 500.0f), ignore_monsters, human_hull, nullptr, &tr);
		if (!tr.fStartSolid)
			add(tr.vecEndPos, -1, false);
	}
	for (const char *cls : starts)
		for (CBaseEntity *pS = nullptr; !from && (pS = UTIL_FindEntityByClassname(pS, cls)) != nullptr;)
		{
			Vector o = pS->pev->origin;
			o.x = floorf(o.x / G + 0.5f) * G;
			o.y = floorf(o.y / G + 0.5f) * G;
			UTIL_TraceHull(o + Vector(0, 0, 8), o - Vector(0, 0, 500.0f), ignore_monsters, human_hull, nullptr, &tr);
			if (!tr.fStartSolid)
				add(tr.vecEndPos, -1, false);
		}
	// (teleports: a body in one's trigger is sent where it points - a start of its own, no walk between)
	std::vector<std::pair<std::pair<Vector, Vector>, Vector>> teles;
	for (CBaseEntity *pT = nullptr; (pT = UTIL_FindEntityByClassname(pT, "trigger_teleport")) != nullptr;)
	{
		CBaseEntity *pD = FStringNull(pT->pev->target) ? nullptr : UTIL_FindEntityByTargetname(nullptr, STRING(pT->pev->target));
		if (pD)
			teles.push_back(std::make_pair(std::make_pair(pT->pev->absmin, pT->pev->absmax), pD->pev->origin));
	}
	// (ladders: from the foot to standing at the top, and back)
	std::vector<std::pair<Vector, Vector>> ladders;
	for (CBaseEntity *pL = nullptr; (pL = UTIL_FindEntityByClassname(pL, "func_ladder")) != nullptr;)
		ladders.push_back(std::make_pair(pL->pev->absmin, pL->pev->absmax));
	size_t head = 0;
	while (head < cells.size() && int(cells.size()) < maxCells)
	{
		int ip = int(head++);
		Vector p = cells[ip];
		if (g_lsBodyFloodStop && g_lsBodyFloodStop(p - Vector(0, 0, crouch[ip] ? 18.0f : HalfHumanHeight)))
			continue;
		for (int d = 0; d < 8; d++)
		{
			static const float dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
			Vector to2(p.x + dx[d] * G, p.y + dy[d] * G, p.z);
			Vector out;
			bool cr;
			if (LsBodyFloodMove(p, to2, &out, &cr))
				add(out, ip, cr);
			else if (d < 4)
			{
				// (a doorway narrower than the grid's steps line up with - a 48-wide door on ze_HTC_level1 that no
				// spot 25 apart fits through: slid sideways a little, from a spot slid the same way)
				Vector perp(dy[d], -dx[d], 0.0f);
				for (float off : { 8.0f, -8.0f, 12.0f, -12.0f })
				{
					Vector f2 = p + perp * off, t2 = to2 + perp * off;
					TraceResult ts;
					UTIL_TraceHull(p, f2, ignore_monsters, crouch[ip] ? head_hull : human_hull, nullptr, &ts);
					if (ts.fStartSolid || ts.flFraction < 1.0f)
						continue;
					if (LsBodyFloodMove(f2, t2, &out, &cr))
					{
						add(out, ip, cr);
						break;
					}
				}
			}
			// (a running jump across a gap: 2-8 steps on, a little up at most, where there's no floor between - a
			// platformer's way across)
			if (d < 4 || g_lsBodyFloodSlant)
				for (int k = 2; k <= (d < 4 ? 8 : 5); k++)
				{
					Vector far(p.x + dx[d] * G * k, p.y + dy[d] * G * k, p.z);
					float rise = (d < 4 ? k : 1.4142f * k) <= 4.0f ? 40.0f : 20.0f;
					TraceResult tj;
					Vector up = p + Vector(0, 0, rise + 8.0f);
					UTIL_TraceHull(p, up, ignore_monsters, human_hull, nullptr, &tj);
					if (tj.fStartSolid || tj.flFraction < 1.0f)
						break;
					Vector over(far.x, far.y, up.z);
					UTIL_TraceHull(up, over, ignore_monsters, human_hull, nullptr, &tj);
					if (tj.fStartSolid || tj.flFraction < 1.0f)
						break;
					UTIL_TraceHull(over, over - Vector(0, 0, rise + 8.0f + 200.0f), ignore_monsters, human_hull, nullptr, &tj);
					if (tj.fStartSolid || tj.flFraction >= 1.0f || tj.vecPlaneNormal.z < 0.7f)
						continue;
					// (only past a gap: the step before it has no floor under it)
					Vector before(p.x + dx[d] * G * (k - 1), p.y + dy[d] * G * (k - 1), up.z);
					TraceResult tb;
					UTIL_TraceHull(before, before - Vector(0, 0, rise + 8.0f + 120.0f), ignore_monsters, human_hull, nullptr, &tb);
					if (tb.flFraction < 1.0f && k == 2)
						break;	// (floor right there: walked, not jumped)
					add(tj.vecEndPos, ip, false);
					break;
				}
		}
		for (auto &t : teles)
		{
			const Vector &lo = t.first.first, &hi = t.first.second;
			if (p.x + 16.0f < lo.x || p.x - 16.0f > hi.x || p.y + 16.0f < lo.y || p.y - 16.0f > hi.y || p.z + HalfHumanHeight < lo.z || p.z - HalfHumanHeight > hi.z)
				continue;
			Vector dst(floorf(t.second.x / G + 0.5f) * G, floorf(t.second.y / G + 0.5f) * G, t.second.z);
			UTIL_TraceHull(dst + Vector(0, 0, 8), dst - Vector(0, 0, 500.0f), ignore_monsters, human_hull, nullptr, &tr);
			if (!tr.fStartSolid && tr.flFraction < 1.0f)
				add(tr.vecEndPos, -1, false);
		}
		for (auto &l : ladders)
		{
			Vector lo = l.first, hi = l.second;
			if (p.x < lo.x - 40.0f || p.x > hi.x + 40.0f || p.y < lo.y - 40.0f || p.y > hi.y + 40.0f || p.z - HalfHumanHeight > hi.z || p.z + HalfHumanHeight < lo.z)
				continue;
			// (off at the top: the first side a body stands at, the ladder's own top or just past it)
			Vector mid = (lo + hi) * 0.5f;
			for (int side = 0; side < 4; side++)
			{
				static const float sx[4] = { 1, -1, 0, 0 }, sy[4] = { 0, 0, 1, -1 };
				Vector top(mid.x + sx[side] * ((hi.x - lo.x) * 0.5f + 20.0f), mid.y + sy[side] * ((hi.y - lo.y) * 0.5f + 20.0f), hi.z + HalfHumanHeight + 4.0f);
				top.x = floorf(top.x / G + 0.5f) * G;
				top.y = floorf(top.y / G + 0.5f) * G;
				// (the floor off its top can be a little below the ladder's top - ze_HTC_level1's ladder ends 40 above
				// the roof it leads onto)
				UTIL_TraceHull(top, top - Vector(0, 0, 120.0f), ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
					continue;
				add(tr.vecEndPos, ip, false);
			}
			// (and down to its foot)
			Vector foot(floorf(mid.x / G + 0.5f) * G, floorf(mid.y / G + 0.5f) * G, lo.z + HalfHumanHeight + 2.0f);
			for (int side = 0; side < 4; side++)
			{
				static const float sx[4] = { 1, -1, 0, 0 }, sy[4] = { 0, 0, 1, -1 };
				Vector f = foot + Vector(sx[side] * G, sy[side] * G, 0.0f);
				UTIL_TraceHull(f, f - Vector(0, 0, 80.0f), ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction >= 1.0f)
					continue;
				add(tr.vecEndPos, ip, false);
				break;
			}
		}
	}
	for (auto &g : opened)
	{
		g.first->pev->solid = g.second;
		UTIL_SetOrigin(g.first->pev, g.first->pev->origin);
	}
	s_floodBoost = boostWas;
}

// The walls only the map opens (no link through them: the flood counts every gate open)
static bool ZeMapOnlyBetween(const Vector &p0, const Vector &p1)
{
	for (const char *cls : { "func_breakable", "func_wall_toggle" })
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
		{
			if (FClassnameIs(pEnt->pev, "func_breakable") && !(pEnt->pev->spawnflags & SF_BREAK_TRIGGER_ONLY))
				continue;
			Vector lo = pEnt->pev->absmin - Vector(16, 16, 0), hi = pEnt->pev->absmax + Vector(16, 16, 0);
			for (int t = 0; t <= 8; t++)
			{
				Vector p = p0 + (p1 - p0) * (float(t) / 8.0f);
				if (p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z - 36.0f && p.z <= hi.z + 36.0f)
					return true;
			}
		}
	return false;
}

void LsZeFloodLink(int maxCells, bool allLinks)
{
	if (!TheCSBots())
		return;
	TheCSBots()->LoadNavigationMap();
	std::vector<Vector> cells;
	std::vector<int> parent;
	std::vector<char> crouch;
	s_floodBoost = false;
	LsBodyFlood(cells, parent, crouch, maxCells, nullptr);
	int made = 0, far = 0, high = 0, walls = 0, noNav = 0;
	std::set<std::pair<unsigned int, unsigned int>> seen;
	std::vector<std::pair<CNavArea *, CNavArea *>> cands;
	for (size_t i = 0; i < cells.size(); i++)
	{
		int p = parent[i];
		if (p < 0)
			continue;
		Vector a = cells[p] - Vector(0, 0, crouch[p] ? 18.0f : HalfHumanHeight);
		Vector b = cells[i] - Vector(0, 0, crouch[i] ? 18.0f : HalfHumanHeight);
		Vector ga = a + Vector(0, 0, 8.0f), gb = b + Vector(0, 0, 8.0f);
		CNavArea *A = TheNavAreaGrid.GetNavArea(&ga, 60.0f), *B = TheNavAreaGrid.GetNavArea(&gb, 60.0f);
		// (through spots the nav has no area at - a crate a crouch-jump up, the nav's floor going on past it: from
		// the last spot on the nav before them, a few steps back at most)
		if (B && !A)
		{
			int q = p;
			for (int k = 0; k < 6 && q >= 0 && !A; k++)
			{
				q = parent[q];
				if (q < 0)
					break;
				a = cells[q] - Vector(0, 0, crouch[q] ? 18.0f : HalfHumanHeight);
				ga = a + Vector(0, 0, 8.0f);
				A = TheNavAreaGrid.GetNavArea(&ga, 60.0f);
			}
			if (A && ((b - a).Make2D().IsLengthGreaterThan(160.0f) || b.z - a.z > 132.0f))
				A = nullptr;
		}
		if (!A || !B)
		{
			noNav++;
			continue;
		}
		if (A == B || A->IsConnected(B, NUM_DIRECTIONS))
			continue;
		if (!seen.insert(std::make_pair(A->GetID(), B->GetID())).second)
			continue;
		Vector d = b - a;
		bool chained = (cells[p] - Vector(0, 0, crouch[p] ? 18.0f : HalfHumanHeight) - a).IsLengthGreaterThan(1.0f);
		if (d.Make2D().IsLengthGreaterThan(chained ? 160.0f : 64.0f))
		{
			far++;	// (a teleport, a long jump: not a walk - left to their own handling)
			continue;
		}
		if (d.z > (chained ? 132.0f : JumpCrouchHeight + 2.0f))
		{
			high++;	// (a ladder's: the nav's ladders have it)
			continue;
		}
		if (ZeMapOnlyBetween(a + Vector(0, 0, 36.0f), b + Vector(0, 0, 36.0f)))
		{
			walls++;
			continue;
		}
		cands.push_back(std::make_pair(A, B));
	}
	// (only the links that get somewhere the walk didn't - not shortcuts inside what was walked to already: on the
	// glacial maps, which played fine, 260-290 extra links sent the humans new ways and cut their wins from 28% to 6%)
	std::vector<CNavArea *> all(TheNavAreaList.begin(), TheNavAreaList.end());
	std::sort(all.begin(), all.end());
	std::vector<char> in(all.size(), 0);
	auto idx = [&](CNavArea *x) -> int {
		auto it = std::lower_bound(all.begin(), all.end(), x);
		return (it != all.end() && *it == x) ? int(it - all.begin()) : -1;
	};
	// (walked to: by links a body walks - not up a boost's ledge, which takes two: the flood's own way up past a
	// boost, ze_safe_base4's crate, is kept)
	auto walkable = [](CNavArea *x, CNavArea *y) {
		Vector pa, pb;
		x->GetClosestPointOnArea(y->GetCenter(), &pa);
		y->GetClosestPointOnArea(&pa, &pb);
		return pb.z - pa.z <= JumpCrouchHeight + 4.0f;
	};
	std::function<void(CNavArea *)> spread;
	spread = [&](CNavArea *from) {
		std::vector<CNavArea *> todo(1, from);
		while (!todo.empty())
		{
			CNavArea *x = todo.back();
			todo.pop_back();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < x->GetAdjacentCount((NavDirType)dir); k++)
				{
					CNavArea *y = x->GetAdjacentArea((NavDirType)dir, k);
					int j = y ? idx(y) : -1;
					if (j >= 0 && !in[j] && walkable(x, y))
					{
						in[j] = 1;
						todo.push_back(y);
					}
				}
			// (and its ladders)
			for (int ld = 0; ld < 2; ld++)
			{
				const NavLadderList *ll = x->GetLadderList(ld ? LADDER_DOWN : LADDER_UP);
				for (NavLadderList::const_iterator it = ll->begin(); it != ll->end(); it++)
				{
					CNavArea *ends[5] = { (*it)->m_topForwardArea, (*it)->m_topLeftArea, (*it)->m_topRightArea, (*it)->m_topBehindArea, (*it)->m_bottomArea };
					for (CNavArea *y : ends)
					{
						int j = y ? idx(y) : -1;
						if (j >= 0 && !in[j])
						{
							in[j] = 1;
							todo.push_back(y);
						}
					}
				}
			}
		}
	};
	// (from the spawns and where the teleports send you)
	for (const char *cls : { "info_player_start", "info_player_deathmatch" })
		for (CBaseEntity *pS = nullptr; (pS = UTIL_FindEntityByClassname(pS, cls)) != nullptr;)
		{
			Vector o = pS->pev->origin;
			CNavArea *x = TheNavAreaGrid.GetNearestNavArea(&o);
			int j = x ? idx(x) : -1;
			if (j >= 0 && !in[j])
			{
				in[j] = 1;
				spread(x);
			}
		}
	for (CBaseEntity *pT = nullptr; (pT = UTIL_FindEntityByClassname(pT, "trigger_teleport")) != nullptr;)
	{
		CBaseEntity *pD = FStringNull(pT->pev->target) ? nullptr : UTIL_FindEntityByTargetname(nullptr, STRING(pT->pev->target));
		if (!pD)
			continue;
		Vector o = pD->pev->origin;
		CNavArea *x = TheNavAreaGrid.GetNearestNavArea(&o);
		int j = x ? idx(x) : -1;
		if (j >= 0 && !in[j])
		{
			in[j] = 1;
			spread(x);
		}
	}
	int shortcuts = 0;
	// (all: every step a body takes that the nav doesn't link, shortcuts too - Zombie Plague's maps: the jump up onto a
	// crate the nav reaches only round the back, the ledge the zombies stood under)
	if (allLinks)
		for (auto &cb : cands)
		{
			int ia = idx(cb.first), ib = idx(cb.second);
			if (ia < 0 || ib < 0 || !in[ia] || cb.first->IsConnected(cb.second, NUM_DIRECTIONS))
				continue;
			// (one jump up at most: a path's link is jumped once - a climb in steps is the zombies' body way)
			Vector pa, pb;
			cb.first->GetClosestPointOnArea(cb.second->GetCenter(), &pa);
			cb.second->GetClosestPointOnArea(&pa, &pb);
			if (pb.z - pa.z > JumpCrouchHeight + 2.0f)
				continue;
			Vector c = *cb.second->GetCenter() - *cb.first->GetCenter();
			cb.first->ConnectTo(cb.second, Q_fabs(c.x) > Q_fabs(c.y) ? (c.x > 0 ? EAST : WEST) : (c.y > 0 ? SOUTH : NORTH));
			made++;
			if (!in[ib])
			{
				in[ib] = 1;
				spread(cb.second);
			}
		}
	for (bool more = true; more;)
	{
		more = false;
		for (auto &cb : cands)
		{
			int ia = idx(cb.first), ib = idx(cb.second);
			if (ia < 0 || ib < 0 || !in[ia] || in[ib] || cb.first->IsConnected(cb.second, NUM_DIRECTIONS))
				continue;
			Vector c = *cb.second->GetCenter() - *cb.first->GetCenter();
			cb.first->ConnectTo(cb.second, Q_fabs(c.x) > Q_fabs(c.y) ? (c.x > 0 ? EAST : WEST) : (c.y > 0 ? SOUTH : NORTH));
			made++;
			in[ib] = 1;
			spread(cb.second);
			more = true;
		}
	}
	for (auto &cb : cands)
		shortcuts += cb.first->IsConnected(cb.second, NUM_DIRECTIONS) ? 0 : 1;
	char gd[64]{};
	GET_GAME_DIR(gd);
	char filename[MAX_OSPATH];
	Q_snprintf(filename, sizeof(filename), "%s\\%s", gd, TheCSBots()->GetNavMapFilename());
	bool ok = made > 0 ? SaveNavigationMap(filename) : true;
	CONSOLE_ECHO("ls_mode ze floodlink: %d body spots; %d links added to places not walked to (%d shortcuts inside them left out; %d long or teleport, %d up a ladder, %d through a map-only wall; %d steps off the nav)%s\n",
		int(cells.size()), made, shortcuts, far, high, walls, noNav, made > 0 ? (ok ? ", nav saved" : ", SAVE FAILED") : "");
}

static void ZeFlood(const Vector &target, int maxCells, const Vector *from = nullptr)
{
	std::vector<Vector> cells;
	std::vector<int> parent;
	std::vector<char> crouch;
	LsBodyFlood(cells, parent, crouch, maxCells, from);
	if (cells.empty())
		return;
	Vector lo = cells[0], hi = cells[0], best = cells[0];
	float bestD = 1.0e9f;
	int crouched = 0;
	for (size_t i = 0; i < cells.size(); i++)
	{
		const Vector &v = cells[i];
		lo = Vector(Q_min(lo.x, v.x), Q_min(lo.y, v.y), Q_min(lo.z, v.z));
		hi = Vector(Q_max(hi.x, v.x), Q_max(hi.y, v.y), Q_max(hi.z, v.z));
		crouched += crouch[i];
		float d = (v - target).Length();
		if (d < bestD)
		{
			bestD = d;
			best = v;
		}
	}
	// (and the first few spots a body reaches that the nav doesn't cover, nearest the spawn first)
	int noNav = 0;
	for (size_t i = 0; i < cells.size(); i++)
	{
		Vector feet = cells[i] - Vector(0, 0, crouch[i] ? 18.0f : HalfHumanHeight);
		if (TheNavAreaGrid.GetNavArea(&feet, 60.0f))
			continue;
		if (noNav++ < 8)
			CONSOLE_ECHO("ls_mode ze flood:   no nav at %.0f %.0f %.0f (reached from %.0f %.0f %.0f)\n", feet.x, feet.y, feet.z,
				parent[i] >= 0 ? cells[parent[i]].x : 0.0f, parent[i] >= 0 ? cells[parent[i]].y : 0.0f, parent[i] >= 0 ? cells[parent[i]].z - HalfHumanHeight : 0.0f);
	}
	// (the way the body got to the nearest spot, from it back toward the spawn: every 16th spot and every climb or drop)
	{
		int bi = -1;
		for (size_t i = 0; i < cells.size(); i++)
			if (cells[i] == best)
				bi = int(i);
		int shown = 0, k = 0;
		for (int i = bi; i >= 0 && shown < 160; i = parent[i], k++)
		{
			int pi = parent[i];
			bool step = pi >= 0 && Q_fabs(cells[i].z - cells[pi].z) > 20.0f;
			if (step || k % 16 == 0)
			{
				CONSOLE_ECHO("ls_mode ze flood:   way %.0f %.0f %.0f%s\n", cells[i].x, cells[i].y, cells[i].z - HalfHumanHeight,
					step ? (cells[i].z > cells[pi].z ? " (up)" : " (down)") : "");
				shown++;
			}
		}
	}
	CONSOLE_ECHO("ls_mode ze flood: %d spots a player's body gets to from the spawns%s (%d crouched, %d with no nav), box %.0f %.0f %.0f .. %.0f %.0f %.0f; nearest %.0f %.0f %.0f, %.0f from the point\n",
		int(cells.size()), int(cells.size()) >= maxCells ? " (stopped at the limit)" : "", crouched, noNav, lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, best.x, best.y, best.z, bestD);
}


// ---- boosts: a ledge one human climbs off another's head -------------------------------------------------
// A nav link up more than a crouch-jump (learned where a player's body gets with a boost: bot_ls_nav_boost) is
// a boost link. At its foot the first human there crouches as the base; the next walks on, jumps onto its head
// and crouch-jumps up. The base stays (someone has to). ze_moon_palace_b3's spawn hall is left this way
struct ZeBoost { unsigned int from, to; Vector foot, land; bool over = false; Vector across; float top = 0.0f; int served = 0; int base = 0; float baseSince = -1.0f; float lastUse = -1.0f; int climber = 0; float climberSince = -1.0f; };
static std::vector<ZeBoost> s_zeBoosts;
static int s_zeBoostFor = -1;
struct ZeBoostBot { int link = -1; int role = 0; float since = 0.0f; float jumpedAt = -1.0f; int skipLink = -1; float skipUntil = 0.0f; float backUntil = 0.0f; float queuedAt = -1.0f; };	// role 1 base, 2 climber
static ZeBoostBot s_zeBoostBot[MAX_CLIENTS + 1];

// A ledge the nav joins in one rise past a jump that a body really climbs alone, in steps a jump each - two
// 48-unit steps the nav learned as one area below and one above (ze_jurassicpark4's way onto the bridge to the car,
// 96 up as a boost: no human got past it alone). Walked along from the foot to the landing in short moves, each a
// walk or a crouch-jump (LsBodyFloodMove), never dropping off on the way
static bool ZeStepsUp(const Vector &foot, const Vector &land)
{
	bool boostWas = s_floodBoost;
	s_floodBoost = false;
	// (each end on the real floor there: a big area's height is rough - the foot can be inside a step)
	auto floorAt = [](const Vector &p, Vector *at) {
		TraceResult tr;
		Vector top = p + Vector(0, 0, HalfHumanHeight + 64.0f);
		UTIL_TraceHull(top, top - Vector(0, 0, 160.0f), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			return false;
		*at = tr.vecEndPos + Vector(0, 0, 1.0f);
		return true;
	};
	Vector cur, to;
	if (!floorAt(foot, &cur) || !floorAt(land, &to))
	{
		s_floodBoost = boostWas;
		return false;
	}
	bool ok = false;
	for (int i = 0; i < 16; i++)
	{
		Vector d = to - cur;
		d.z = 0.0f;
		float len = d.Length();
		if (len < 12.0f)
		{
			ok = Q_fabs(cur.z - to.z) < 24.0f;
			break;
		}
		Vector next = cur + d * (Q_min(len, 20.0f) / len);
		Vector out;
		bool cr;
		if (!LsBodyFloodMove(cur, next, &out, &cr) || cr || out.z < cur.z - 24.0f)
			break;
		cur = out;
	}
	s_floodBoost = boostWas;
	return ok;
}

static void ZeBoostRead()
{
	if (s_zeBoostFor == g_lsNavLoads)
		return;
	s_zeBoostFor = g_lsNavLoads;
	s_zeBoosts.clear();
	int steps = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_zeBoostBot[i] = ZeBoostBot();
	// (a rise too high for a jump straight up with the step between learned as its own area - rocks stacked as stairs,
	// ze_jurassicpark4's way to the car: -448 to -352 straight, the -400 step its own area beside it. The straight link
	// sends a body at the face, jumping for minutes; cut, the path goes up the step)
	int detours = 0, stepLinks = 0;
	if (!(LsZeOff() & 1024))
	{
		// (first the step's own way up, when the learner missed it: beside a link too high for a jump, a neighbour a
		// jump up from here that's a jump below the top, a short gap between, a body climbs it - jurassic's -400 step
		// had no link on up to the -352 ledge. Only there: added anywhere, 140 short links on each glacial map, where
		// new shortcuts once cost the humans most of their wins)
		auto riseUp = [](CNavArea *x, CNavArea *y) {
			Vector pa, pb;
			x->GetClosestPointOnArea(y->GetCenter(), &pa);
			y->GetClosestPointOnArea(&pa, &pb);
			return Q_max(pb.z - pa.z, y->GetCenter()->z - x->GetCenter()->z);
		};
		std::vector<std::pair<CNavArea *, CNavArea *>> add;
		for (CNavArea *A : TheNavAreaList)
			for (int d1 = 0; d1 < NUM_DIRECTIONS; d1++)
				for (int k1 = 0; k1 < A->GetAdjacentCount((NavDirType)d1); k1++)
				{
					CNavArea *B = A->GetAdjacentArea((NavDirType)d1, k1);
					if (!B)
						continue;
					float rAB = riseUp(A, B);
					if (rAB <= JumpCrouchHeight + 4.0f || rAB > 132.0f)
						continue;
					for (int d2 = 0; d2 < NUM_DIRECTIONS; d2++)
						for (int k2 = 0; k2 < A->GetAdjacentCount((NavDirType)d2); k2++)
						{
							CNavArea *C = A->GetAdjacentArea((NavDirType)d2, k2);
							if (!C || C == B || C->IsConnected(B, NUM_DIRECTIONS))
								continue;
							float rAC = riseUp(A, C);
							if (rAC <= StepHeight || rAC > JumpCrouchHeight + 2.0f)
								continue;
							Vector pa, pb;
							C->GetClosestPointOnArea(B->GetCenter(), &pa);
							B->GetClosestPointOnArea(&pa, &pb);
							float r = pb.z - pa.z;
							Vector g = pb - pa;
							g.z = 0.0f;
							if (r <= StepHeight || r > JumpCrouchHeight + 2.0f || g.IsLengthGreaterThan(40.0f))
								continue;
							Vector dir = g.IsLengthLessThan(1.0f) ? (*B->GetCenter() - *C->GetCenter()) : g;
							dir.z = 0.0f;
							dir = dir.Normalize();
							Vector foot = pa - dir * 16.0f, land = pb + dir * 16.0f;
							foot.z = C->GetZ(&foot);
							land.z = B->GetZ(&land);
							if (ZeStepsUp(foot, land))
								add.push_back(std::make_pair(C, B));
						}
				}
		for (auto &c : add)
			if (!c.first->IsConnected(c.second, NUM_DIRECTIONS))
			{
				Vector cd = *c.second->GetCenter() - *c.first->GetCenter();
				c.first->ConnectTo(c.second, Q_fabs(cd.x) > Q_fabs(cd.y) ? (cd.x > 0 ? EAST : WEST) : (cd.y > 0 ? SOUTH : NORTH));
				stepLinks++;
			}
		auto riseOf = [](CNavArea *x, CNavArea *y) {
			Vector pa, pb;
			x->GetClosestPointOnArea(y->GetCenter(), &pa);
			y->GetClosestPointOnArea(&pa, &pb);
			return Q_max(pb.z - pa.z, y->GetCenter()->z - x->GetCenter()->z);
		};
		std::vector<std::pair<CNavArea *, CNavArea *>> cut;
		for (CNavArea *A : TheNavAreaList)
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
				{
					CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
					if (!B)
						continue;
					float r = riseOf(A, B);
					if (r <= JumpCrouchHeight + 4.0f || r > 132.0f)
						continue;
					// (up to three links, each a jump at most, all near: the stair)
					bool via = false;
					std::vector<std::pair<CNavArea *, int>> todo(1, std::make_pair(A, 0));
					std::set<CNavArea *> seen2;
					seen2.insert(A);
					for (size_t q = 0; q < todo.size() && !via; q++)
					{
						CNavArea *X = todo[q].first;
						for (int d2 = 0; d2 < NUM_DIRECTIONS && !via; d2++)
							for (int k2 = 0; k2 < X->GetAdjacentCount((NavDirType)d2) && !via; k2++)
							{
								CNavArea *C = X->GetAdjacentArea((NavDirType)d2, k2);
								if (!C || (X == A && C == B) || seen2.count(C) || riseOf(X, C) > JumpCrouchHeight + 2.0f
									|| (*C->GetCenter() - *A->GetCenter()).Make2D().IsLengthGreaterThan(320.0f))
									continue;
								if (C == B)
								{
									via = true;
									break;
								}
								seen2.insert(C);
								if (todo[q].second < 2)
									todo.push_back(std::make_pair(C, todo[q].second + 1));
							}
					}
					if (via)
						cut.push_back(std::make_pair(A, B));
				}
		for (auto &c : cut)
			c.first->Disconnect(c.second);
		detours = int(cut.size());
	}
	// (a way on only a crouched body fits - under a rail onto ze_jurassicpark4's bridge, learned by the body flood
	// crouched but its areas not marked: humans stood pressed at the rail. The small area at the gap is marked crouch,
	// so the path-following crouches through)
	int lows = 0;
	if (!(LsZeOff() & 2048))
	{
		std::vector<CNavArea *> mark;
		for (CNavArea *A : TheNavAreaList)
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
				{
					CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
					if (!B || ((A->GetAttributes() | B->GetAttributes()) & NAV_CROUCH))
						continue;
					Vector pa, pb;
					A->GetClosestPointOnArea(B->GetCenter(), &pa);
					B->GetClosestPointOnArea(&pa, &pb);
					Vector g = pb - pa;
					g.z = 0.0f;
					if (pb.z - pa.z > StepHeight || g.IsLengthGreaterThan(64.0f))
						continue;
					Vector dir2 = g.IsLengthLessThan(1.0f) ? (*B->GetCenter() - *A->GetCenter()) : g;
					dir2.z = 0.0f;
					if (dir2.IsLengthLessThan(1.0f))
						continue;
					dir2 = dir2.Normalize();
					float feet = Q_max(pa.z, pb.z);
					Vector from(pa.x - dir2.x * 8.0f, pa.y - dir2.y * 8.0f, 0.0f), to(pb.x + dir2.x * 16.0f, pb.y + dir2.y * 16.0f, 0.0f);
					TraceResult tr;
					from.z = to.z = feet + HalfHumanHeight + 1.0f;
					UTIL_TraceHull(from, to, ignore_monsters, human_hull, nullptr, &tr);
					if (tr.fStartSolid || tr.flFraction >= 1.0f)
						continue;
					from.z = to.z = feet + 18.0f + 1.0f;
					UTIL_TraceHull(from, to, ignore_monsters, head_hull, nullptr, &tr);
					if (tr.fStartSolid || tr.flFraction < 1.0f)
						continue;
					auto small = [](CNavArea *x) { const Extent *e = x->GetExtent(); return Q_min(e->hi.x - e->lo.x, e->hi.y - e->lo.y) <= 64.0f; };
					if (small(B))
						mark.push_back(B);
					else if (small(A))
						mark.push_back(A);
				}
		for (CNavArea *x : mark)
			if (!(x->GetAttributes() & NAV_CROUCH))
			{
				x->SetAttributes(x->GetAttributes() | NAV_CROUCH);
				lows++;
			}
	}
	for (CNavArea *A : TheNavAreaList)
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
				if (!B)
					continue;
				Vector pa, pb;
				A->GetClosestPointOnArea(B->GetCenter(), &pa);
				B->GetClosestPointOnArea(&pa, &pb);
				float rise = pb.z - pa.z;
				// (a base can't stand up under a climber in this engine - the player on its head blocks it - but the
				// higher ledges were climbed anyway on ze_moon_palace_b3 (175 up in a run, the nav's heights a little
				// high): capped at 100, both maps did worse - kept to 132)
				if (rise <= JumpCrouchHeight + 4.0f || rise > 132.0f || (pb - pa).Make2D().IsLengthGreaterThan(72.0f))
					continue;
				ZeBoost zb;
				zb.from = A->GetID();
				zb.to = B->GetID();
				Vector d = (pb - pa).Make2D().IsLengthLessThan(1.0f) ? (*B->GetCenter() - *A->GetCenter()) : (pb - pa);
				d.z = 0.0f;
				d = d.Normalize();
				zb.foot = pa - d * 20.0f;
				zb.foot.z = A->GetZ(&zb.foot);
				zb.land = pb + d * 24.0f;
				zb.land.z = B->GetZ(&zb.land);
				// (the ledge standing on the floor's own patch - a crate, a raised block in the middle of a big floor area:
				// the nearest point is under it. The foot goes outside its nearest side instead - ze_safe_base4's humans
				// queued at a base standing inside a block, 0 climbs in a run)
				const Extent *e = B->GetExtent();
				if (pa.x > e->lo.x && pa.x < e->hi.x && pa.y > e->lo.y && pa.y < e->hi.y)
				{
					float side[4] = { pa.x - e->lo.x, e->hi.x - pa.x, pa.y - e->lo.y, e->hi.y - pa.y };
					Vector out[4] = { Vector(-1, 0, 0), Vector(1, 0, 0), Vector(0, -1, 0), Vector(0, 1, 0) };
					int best = 0;
					for (int q = 1; q < 4; q++)
						if (side[q] < side[best])
							best = q;
					Vector edge = pa + out[best] * side[best];
					zb.foot = edge + out[best] * 20.0f;
					zb.foot.z = A->GetZ(&zb.foot);
					zb.land = edge - out[best] * 24.0f;
					zb.land.z = B->GetZ(&zb.land);
				}
				// (climbed alone in steps: a walk, not a boost)
				if (!(LsZeOff() & 128) && ZeStepsUp(zb.foot, zb.land))
				{
					steps++;
					continue;
				}
				s_zeBoosts.push_back(zb);
			}
	// (over a thin wall: two areas a short gap apart, about level, a wall between them a jump can't clear and a boost can,
	// nothing above it in the way - ze_nuke_v1's 128-unit wall between the spawns and the way to the train, 8 thick, and no
	// link either way: the whole far side, the tunnel and its button were out of every path)
	int overs = 0;
	static int s_wbDbg;
	s_wbDbg = 0;
	if (cv_bot_ls_ze_wallboost.value > 0.0f)
	{
		std::vector<CNavArea *> all(TheNavAreaList.begin(), TheNavAreaList.end());
		std::vector<std::pair<CNavArea *, CNavArea *>> made;
		for (CNavArea *A : all)
		{
			const Extent *ea = A->GetExtent();
			for (CNavArea *C : all)
			{
				if (C == A)
					continue;
				const Extent *ec = C->GetExtent();
				float sx = Q_max(ec->lo.x - ea->hi.x, ea->lo.x - ec->hi.x), sy = Q_max(ec->lo.y - ea->hi.y, ea->lo.y - ec->hi.y);
				if (sx > 64.0f || sy > 64.0f || A->IsConnected(C, NUM_DIRECTIONS))
					continue;
				Vector pa, pc;
				A->GetClosestPointOnArea(C->GetCenter(), &pa);
				C->GetClosestPointOnArea(&pa, &pc);
				A->GetClosestPointOnArea(&pc, &pa);
				Vector d = pc - pa;
				d.z = 0.0f;
				float gap = d.Length();
				if (gap < 4.0f || gap > 64.0f || pc.z > pa.z + StepHeight || pc.z < pa.z - 64.0f)
					continue;
				d = d * (1.0f / gap);
				bool dbg = cv_bot_ls_trace.value > 1.0f && s_wbDbg < 400;
				auto why = [&](const char *r) {
					if (dbg && strcmp(r, "no wall") != 0 && strcmp(r, "no top found") != 0 && strcmp(r, "start solid at standing height") != 0)
					{
						s_wbDbg++;
						CONSOLE_ECHO("ls_mode ze wallboost: %d->%d at %.0f %.0f %.0f gap %.0f: %s\n", int(A->GetID()), int(C->GetID()), pa.x, pa.y, pa.z, gap, r);
					}
				};
				// (a wall across the way at standing height)
				TraceResult tr;
				Vector sa = pa + Vector(0, 0, HalfHumanHeight + 2.0f), sc = pc + Vector(0, 0, HalfHumanHeight + 2.0f);
				UTIL_TraceHull(sa - d * 16.0f, sc + d * 16.0f, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction >= 1.0f)
				{
					why(tr.fStartSolid ? "start solid at standing height" : "no wall");
					continue;
				}
				// (its top: the highest along the gap, looked at from above - the wall is a few units thick, anywhere in it)
				float top = -1.0e9f;
				for (int t = 0; t <= 16; t++)
				{
					Vector q = pa + (pc - pa) * (float(t) / 16.0f);
					// (from just over the highest boost: from higher up the line can start inside a ceiling or a beam over the wall)
					UTIL_TraceLine(Vector(q.x, q.y, pa.z + 136.0f), Vector(q.x, q.y, pa.z + 4.0f), ignore_monsters, nullptr, &tr);
					if (tr.fStartSolid)
						top = Q_max(top, pa.z + 999.0f);	// (solid all the way up there: too tall)
					else if (tr.flFraction < 1.0f)
						top = Q_max(top, tr.vecEndPos.z);
				}
				if (top - pa.z <= JumpCrouchHeight + 4.0f || top - pa.z > 132.0f)
				{
					why(top < -1.0e8f ? "no top found" : top - pa.z > 132.0f ? "too tall" : "low enough to jump");
					continue;
				}
				// (over it a body goes, from the near side's air to the far side's, and room to climb at the foot)
				Vector over = Vector(0, 0, top - pa.z + HalfHumanHeight + 4.0f);
				// (at the foot, a body's width back from the wall - the area's edge runs along its face)
				Vector foot = pa - d * 18.0f;
				UTIL_TraceHull(foot + Vector(0, 0, HalfHumanHeight + 2.0f), foot + over, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
				{
					why("no room to climb at the foot");
					continue;
				}
				UTIL_TraceHull(pa + over - d * 16.0f, pc + Vector(0, 0, over.z - (pc.z - pa.z)) + d * 16.0f, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.fStartSolid || tr.flFraction < 1.0f)
				{
					why("something above the wall");
					continue;
				}
				why("made");
				made.push_back(std::make_pair(A, C));
				ZeBoost zb;
				zb.from = A->GetID();
				zb.to = C->GetID();
				zb.over = true;
				zb.across = d;
				zb.top = top;
				zb.foot = pa - d * 18.0f;
				zb.foot.z = A->GetZ(&zb.foot);
				zb.land = pc + d * 24.0f;
				zb.land.z = C->GetZ(&zb.land);
				s_zeBoosts.push_back(zb);
				overs++;
			}
		}
		for (auto &m : made)
		{
			Vector d = *m.second->GetCenter() - *m.first->GetCenter();
			NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0.0f ? EAST : WEST) : (d.y > 0.0f ? SOUTH : NORTH);
			m.first->ConnectTo(m.second, dir);
		}
		if (overs)
			CONSOLE_ECHO("ls_mode ze: %d boost links over thin walls\n", overs);
	}
	if (!s_zeBoosts.empty() || steps || detours || stepLinks || lows)
		CONSOLE_ECHO("ls_mode ze: %d boost links (a ledge one human climbs off another), %d more climbed alone in steps, %d straight up a stair cut (its step's area the way), %d step links added, %d low gaps marked crouch\n",
			int(s_zeBoosts.size()), steps, detours, stepLinks, lows);
}

static int ZeBoostOf(const CNavArea *from, const CNavArea *to)
{
	if (!from || !to)
		return -1;
	for (size_t i = 0; i < s_zeBoosts.size(); i++)
		if (s_zeBoosts[i].from == from->GetID() && s_zeBoosts[i].to == to->GetID())
			return int(i);
	return -1;
}

// Links up nobody climbs (a bot ran at it and fell back - LsAreaStuck): out of every path for two minutes. A learned
// nav can carry one - ze_blackmesa_cave's humans ran at a 350-unit wall under the balcony, its ladder 600 units on,
// shooting, for half a minute each
// (the list is the shared one, every mode's: cs_bot_ls_stuck.cpp)
void LsZeBadLink(const CNavArea *from, const CNavArea *to)
{
	if (!s_zeOn || !from || !to)
		return;
	// (only a link that is a climb - not a beam it fell off, nor a boost, which takes two)
	Vector pa, pb;
	from->GetClosestPointOnArea(to->GetCenter(), &pa);
	to->GetClosestPointOnArea(&pa, &pb);
	if (pb.z - pa.z <= JumpCrouchHeight + 4.0f || (s_zeBoostFor == g_lsNavLoads && ZeBoostOf(from, to) >= 0))
		return;
	bool had = LsStuckCutHas(from, to);
	LsStuckCutAdd(from, to, 120.0f);
	if (had)
		return;
	// (and the same ledge's other links: from the floor round there up onto it, or onto what's beside it at its
	// height - ze_blackmesa_cave's balcony had six, found one at a time 5 s each)
	int more = 0;
	float topZ = pb.z;
	for (CNavArea *A : TheNavAreaList)
	{
		if (A == from || (*A->GetCenter() - *from->GetCenter()).IsLengthGreaterThan(400.0f))
			continue;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
				if (!B || (*B->GetCenter() - *to->GetCenter()).IsLengthGreaterThan(600.0f))
					continue;
				Vector qa, qb;
				A->GetClosestPointOnArea(B->GetCenter(), &qa);
				B->GetClosestPointOnArea(&qa, &qb);
				if (qb.z - qa.z <= JumpCrouchHeight + 4.0f || Q_fabs(qb.z - topZ) > 40.0f || (s_zeBoostFor == g_lsNavLoads && ZeBoostOf(A, B) >= 0))
					continue;
				if (LsStuckCutCount() >= 64)
					break;
				if (!LsStuckCutHas(A, B))
				{
					LsStuckCutAdd(A, B, 120.0f);
					more++;
				}
			}
	}
	CONSOLE_ECHO("ls_mode ze: link %d -> %d out for two minutes (a climb nobody makes), %d more onto the same ledge\n", int(from->GetID()),
		int(to->GetID()), more);
}

// A level link a body can't cross (a player clip the nav was learned across - the learner's lines go through clips,
// a body doesn't): out for everyone for two minutes. ze_mario_tower_lg's bridge ends at a clip wall the nav runs through;
// its humans stood at it, crouched, till the clock ran out, the real way (a teleport) never tried
// (whether a body gets from where the stuck one stands onto that area at all: up a crouch-jump and across, or over
// whatever's between and down - player clips count, as in play. The stuck one's link checks keep a step or the only
// way there is however long a queue stands at it; one no body can make goes, whatever it is. ze_dustwood_lb's humans
// jumped at a wall over the drop to the lower yard for minutes: the only way down on the nav there, over a parapet
// with a clip above it)
static CCSBot *s_zeCutBot = nullptr;
bool LsBodyCrosses(CCSBot *me, const CNavArea *from, const CNavArea *to);	// (cs_bot_ls_stuck.cpp)

static void ZeBadLevelLink(const CNavArea *from, const CNavArea *to)
{
	if (!s_zeOn || !from || !to)
		return;
	// (none can: out whatever it is)
	bool never = s_zeCutBot && !LsBodyCrosses(s_zeCutBot, from, to);
	// (a step jumped up stays: a queue at it, or a push off it, isn't a wall)
	Vector pa, pb;
	from->GetClosestPointOnArea(to->GetCenter(), &pa);
	to->GetClosestPointOnArea(&pa, &pb);
	if (!never && pb.z - pa.z > StepHeight && pb.z - pa.z < JumpCrouchHeight + 6.0f)
		return;
	// (nor the only way there is: cut, it helps nobody - every human on ze_dustwood_lb's first deck turned back down the ramp
	// into the zombies)
	{
		std::vector<const CNavArea *> queue(1, from);
		std::set<const CNavArea *> seen;
		seen.insert(from);
		bool other = false;
		for (size_t q = 0; q < queue.size() && !other; q++)
		{
			const CNavArea *A = queue[q];
			auto go = [&](const CNavArea *B) {
				if (!B || (A == from && B == to) || LsStuckCutHas(A, B) || !seen.insert(B).second)
					return;
				other = other || B == to;
				queue.push_back(B);
			};
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
					go(A->GetAdjacentArea((NavDirType)dir, k));
			const NavLadderList *up = A->GetLadderList(LADDER_UP);
			for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
			{
				go((*it)->m_topForwardArea);
				go((*it)->m_topLeftArea);
				go((*it)->m_topRightArea);
				go((*it)->m_topBehindArea);
			}
			const NavLadderList *down = A->GetLadderList(LADDER_DOWN);
			for (NavLadderList::const_iterator it = down->begin(); it != down->end(); it++)
				go((*it)->m_bottomArea);
		}
		if (!other && !never)
			return;
	}
	LsStuckCutAdd(from, to, 120.0f);
	CONSOLE_ECHO("ls_mode ze: link %d -> %d out for two minutes (%s)\n", int(from->GetID()), int(to->GetID()),
		never ? "no body gets over: a wall or a clip" : "a body can't get through - a clip");
}

// (each think: a human standing still on its path, the next point near and level, a body's hull blocked toward it where a
// line isn't - a clip - takes the link out and goes round; so does a teleport's link, a drop or any link it's stood at
// long: the shared check, cs_bot_ls_stuck.cpp, with Zombie Escape's waits and switches)
static float s_zeEndUntil[MAX_CLIENTS + 1];	// (off an arrived ride into the end's trigger till then - ZeEndStep)
static Vector s_zeEndAt[MAX_CLIENTS + 1];
static bool s_zeEndJump[MAX_CLIENTS + 1];	// (that one jumps off the edge on the way; the others walk, staying on)
static bool ZeClipCheck(CCSBot *me)
{
	if (LsZeOff() & 268435456)
		return false;
	LsStuckRules r;
	r.tag = "ze";
	r.cut = ZeBadLevelLink;
	r.clipSecs = 3.0f;
	r.teleSecs = (LsZeOff() & 536870912) ? 0.0f : 6.0f;
	r.levelSecs = (LsZeOff() & 1073741824) ? 0.0f : 12.0f;
	r.dropSecs = (LsZeOff() & 1073741824) ? 0.0f : 8.0f;
	r.cutSecs = 120.0f;
	r.waiting = me->LsZeHoldFor() != 0 || LsRidePhase(me) != 0 || LsZeBoosting(me);
	// (a zombie: drops and teleports only - one held at a doorway by the guns in it, or pressed to a wall by a pack, is
	// no clip and no bad link; on ze_glacial_facility_dp the clip rule cut the ways into the humans' holds 150 times)
	if (me->LsZpZombie())
	{
		r.clip = false;
		r.levelSecs = 0.0f;
	}
	s_zeCutBot = me;
	bool cut = LsStuckCheck(me, r);
	s_zeCutBot = nullptr;
	return cut;
}

// The zombies too: the shared stuck check is off in Zombie Escape (this one is its own), and it ran for the humans
// only - a zombie stood at a drop with a railing or a wall the nav crossed, "going for them", for minutes
// (ze_dustwood_lb's stair top over the yard: 150-270 s each, two to five zombies at a time)
void LsZeZombieStuck(CCSBot *me)
{
	if (!s_zeOn || (LsZeOff() & 268435456) || !me->IsAlive())
		return;
	int mi = me->entindex();
	if (mi < 1 || mi > MAX_CLIENTS)
		return;
	static float s_nextAt[MAX_CLIENTS + 1];
	float now = gpGlobals->time;
	if (now < s_nextAt[mi] && now > s_nextAt[mi] - 2.0f)
		return;
	s_nextAt[mi] = now + RANDOM_FLOAT(0.35f, 0.6f);
	ZeClipCheck(me);
}

static bool ZeBadLinkOut(const CNavArea *from, const CNavArea *to)
{
	return LsStuckCutOut(from, to);
}

// Areas over a floor any touch at a run or any hit breaks (ZeFragileFloor): dear while it stands, like a gate - the
// long way round if there's one. ze_mario_tower_lg's bridge past the wall drops whoever's on it when anyone steps on
// it a little hard (a seam's two-unit dip is enough); the way on past the clip wall it leads to is a teleport east
static bool ZeOverFragile(const CNavArea *area)
{
	return LsOverFragile(area);
}

// Path cost: a boost takes two - dear, and no way at all for a zombie or a human with nobody else left
// Where the zombies are, by nav area, twice a second: a zombie's way doesn't pile into a spot a crowd of them is stuck
// in already - ze_jurassicpark4's pool, whose one way out is a ladder, took the whole horde, each queued at its foot
// (6700 s of zombie time a 15-minute run). Dearer the more are in there, so the others take the other ways when the
// map has them; with none they still go (bot_ls_ze_crowd_cost a zombie past the first two; 0 off)
cvar_t cv_bot_ls_ze_crowd_cost = { "bot_ls_ze_crowd_cost", "700", FCVAR_SERVER, 700.0f, nullptr };
static std::map<unsigned int, int> s_zeZombiesIn;
static float s_zeZombiesAt = -1.0f;
// (and the ones queued at a ladder's foot, counted on the area its top leads into: LsZeZombieQueue)
static unsigned int s_zeQueuedFor[MAX_CLIENTS + 1];
static float s_zeQueuedAt[MAX_CLIENTS + 1];
static void ZeZombiesInUpkeep()
{
	float now = gpGlobals->time;
	if (now >= s_zeZombiesAt && now - s_zeZombiesAt < 0.5f)
		return;
	s_zeZombiesAt = now;
	s_zeZombiesIn.clear();
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_ZOMBIE)
			continue;
		const CNavArea *a = p->IsBot() ? static_cast<CCSBot *>(p)->GetLastKnownArea() : TheNavAreaGrid.GetNavArea(&p->pev->origin);
		if (a)
			s_zeZombiesIn[a->GetID()]++;
		if (s_zeQueuedFor[i] && now - s_zeQueuedAt[i] < 1.0f && now >= s_zeQueuedAt[i])
			s_zeZombiesIn[s_zeQueuedFor[i]] += 2;
	}
}

static float ZeCrowdCost(CCSBot *bot, const CNavArea *area)
{
	if (cv_bot_ls_ze_crowd_cost.value <= 0.0f || LsZpSide(bot->entindex()) != LS_ZP_ZOMBIE || bot->GetLastKnownArea() == area)
		return 0.0f;
	auto it = s_zeZombiesIn.find(area->GetID());
	int n = it == s_zeZombiesIn.end() ? 0 : it->second;
	return n > 2 ? cv_bot_ls_ze_crowd_cost.value * float(n - 2) : 0.0f;
}

// A pit: a floor that, walked from, never gets back up where the drop into it came from - its ways out are ladders
// (ze_jurassicpark4's pool: a dozen drops in, one ladder out). For a zombie a drop into one costs what the queue at
// its ladder does, so the horde takes the way round when there is one (bot_ls_ze_pit_cost; 0 off)
cvar_t cv_bot_ls_ze_pit_cost = { "bot_ls_ze_pit_cost", "2500", FCVAR_SERVER, 2500.0f, nullptr };
static std::map<long long, char> s_zePit;
static int s_zePitFor = -1;
static bool ZePit(const CNavArea *area, float fromZ)
{
	if (s_zePitFor != g_lsNavLoads)
	{
		s_zePit.clear();
		s_zePitFor = g_lsNavLoads;
	}
	long long key = (long long)area->GetID() * 4096 + (long long)((int)(fromZ / 64.0f) + 2048);
	auto it = s_zePit.find(key);
	if (it != s_zePit.end())
		return it->second != 0;
	// (walked on from it - no ladders - 400 areas at most: back up to within 60 of the height it was dropped from?)
	std::vector<const CNavArea *> q(1, area);
	std::set<const CNavArea *> seen;
	seen.insert(area);
	bool up = false;
	for (size_t k = 0; k < q.size() && !up && q.size() < 400; k++)
	{
		const CNavArea *A = q[k];
		if (A->GetCenter()->z >= fromZ - 60.0f)
			up = true;
		for (int dir = 0; dir < NUM_DIRECTIONS && !up; dir++)
			for (int j = 0; j < A->GetAdjacentCount((NavDirType)dir); j++)
			{
				const CNavArea *B = A->GetAdjacentArea((NavDirType)dir, j);
				if (B && seen.insert(B).second)
					q.push_back(B);
			}
	}
	// (a big floor that runs on past 400 areas isn't a pit)
	bool pit = !up && q.size() < 400;
	s_zePit[key] = pit ? 1 : 0;
	return pit;
}

float LsZeBoostCost(CCSBot *bot, const CNavArea *area, const CNavArea *fromArea, float dist)
{
	if (!s_zeOn)
		return dist;
	ZeZombiesInUpkeep();
	dist += ZeCrowdCost(bot, area);
	if (!fromArea)
		return dist;
	if (cv_bot_ls_ze_pit_cost.value > 0.0f && LsZpSide(bot->entindex()) == LS_ZP_ZOMBIE && area->GetCenter()->z < fromArea->GetCenter()->z - 100.0f
		&& ZePit(area, fromArea->GetCenter()->z))
		dist += cv_bot_ls_ze_pit_cost.value;
	if (ZeBadLinkOut(fromArea, area))
		return -1.0f;
	// (through a wall only the map opens, still standing: the long way round if there is one - 6000 dearer - else
	// to it, to hold there and press what opens it; ze_safe_base4's walls a trigger breaks are its only ways on)
	if (ZeGateLinkShut(fromArea, area))
		dist += 6000.0f;
	if (ZeClipDear(fromArea, area))
		dist += cv_bot_ls_ze_clip_cost.value;
	// (a jump across a gap - areas apart, no floor between - costs more than the walk, and a long one a lot more:
	// people take the floor when there is one. Deathrun's rule (LsDrLinkCost), for Zombie Escape too, steeper:
	// ze_blackmesa_cave's humans jumped 100 units across beside a catwalk that turns through a gap in its railing)
	if (cv_bot_ls_ze_gap_cost.value > 0.0f && !LsDrCosts())
	{
		const Extent *ea = fromArea->GetExtent(), *eb = area->GetExtent();
		float sep = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
		if (sep > 10.0f && !LsIoTeleport(area, fromArea) && !LsRideLink(area, fromArea))
			dist += cv_bot_ls_ze_gap_cost.value * (250.0f + 4.0f * sep);
	}
	if (LsFragileCosts() && !(cv_bot_ls_ze_fragile_cost.value <= 0.0f) && ZeOverFragile(area))
		dist += cv_bot_ls_ze_fragile_cost.value;
	int bl = (s_zeBoosts.empty() || s_zeBoostFor != g_lsNavLoads) ? -1 : ZeBoostOf(fromArea, area);
	if (bl < 0)
		return dist;
	int bi = bot->entindex();
	if (bi >= 1 && bi <= MAX_CLIENTS && s_zeBoostBot[bi].skipLink == bl && gpGlobals->time < s_zeBoostBot[bi].skipUntil)
		return -1.0f;
	if (LsZpSide(bot->entindex()) != LS_ZP_HUMAN)
		return -1.0f;
	int humans = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (UTIL_IsValidPlayer(p) && p->IsAlive() && LsZpSide(i) == LS_ZP_HUMAN)
			humans++;
	}
	return humans >= 2 ? dist + ((LsZeOff() & 8) ? 600.0f : 2500.0f) : -1.0f;	// (dearer than any walk round: on ze_safe_base4 a 600 boost came out 4 units under the crate way)
}

bool LsZeBoostCosts()
{
	return s_zeOn && ((!s_zeBoosts.empty() && s_zeBoostFor == g_lsNavLoads) || LsStuckCuts() || cv_bot_ls_ze_crowd_cost.value > 0.0f
		|| (!s_zeGateLinks.empty() && s_zeGateLinksFor == g_lsNavLoads));
}

// Each think, a human with a boost link a little way along its path: base or climber
void CCSBot::LsZeBoostTick()
{
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	ZeBoostBot &zb = s_zeBoostBot[me];
	float now = gpGlobals->time;
	ZeBoostRead();
	if (s_zeBoosts.empty() || LsZpSide(me) != LS_ZP_HUMAN || !IsAlive())
	{
		if (zb.link >= 0 && zb.link < int(s_zeBoosts.size()) && s_zeBoosts[zb.link].base == me)
			s_zeBoosts[zb.link].base = 0;
		zb = ZeBoostBot();
		return;
	}
	// (still at one: done once it's up there, or given up)
	if (zb.link >= 0 && zb.link < int(s_zeBoosts.size()))
	{
		ZeBoost &b = s_zeBoosts[zb.link];
		// (over a wall: down on its far side - the far floor is about level with the foot, so past the wall, not up, is done)
		bool over = b.over && (pev->flags & FL_ONGROUND) && DotProduct((pev->origin - b.land).Make2D(), b.across.Make2D()) > -20.0f
			&& (pev->origin - b.land).Make2D().IsLengthLessThan(140.0f) && Q_fabs(pev->origin.z - HalfHumanHeight - b.land.z) < 40.0f;
		if (zb.role == 2 && (over || (!b.over && (pev->origin.z - HalfHumanHeight > b.land.z - 12.0f) && (pev->flags & FL_ONGROUND) && (pev->origin - b.land).Make2D().IsLengthLessThan(140.0f))))
		{
			LsWhy("ze: up, off the boost");
			if (b.climber == me)
				b.climber = 0;
			b.served++;
			zb = ZeBoostBot();
			return;
		}
		// (one climber at a time on the base's head - the rest wait their turn a step back: three at once
		// knocked each other off it, ze_moon_palace_b3's humans queued at its spawn hall's ledges till caught)
		if (zb.role == 2)
		{
			CBasePlayer *pC = b.climber ? UTIL_PlayerByIndex(b.climber) : nullptr;
			bool slotFree = !pC || !pC->IsAlive() || b.climber == me || LsZpSide(b.climber) != LS_ZP_HUMAN || now - b.climberSince > 6.0f
				|| s_zeBoostBot[b.climber].link != zb.link;
			if (slotFree && b.climber != me)
			{
				b.climber = me;
				b.climberSince = now;
			}
			// (waiting its turn behind another climber isn't the climb failing: its own clock starts with its turn - the
			// queue gave up one by one at 8 s, each skipping that ledge 90 s, and most of ze_moon_palace_b3's pack never
			// left the spawn hall. A turn that doesn't come in 45 s is given up all the same)
			if (!slotFree && b.climber != me && !(LsZeOff() & 524288))
			{
				if (zb.queuedAt < 0.0f)
					zb.queuedAt = now;
				if (now - zb.queuedAt < 45.0f)
				{
					zb.since = now;
					b.lastUse = now;	// (and the base waits on while someone's queued)
				}
			}
		}
		// (a base waits for climbers a while; a climber with no base for long, or 25 s at it, gives up for now)
		bool baseHere = b.base && b.base != me && UTIL_PlayerByIndex(b.base) && UTIL_PlayerByIndex(b.base)->IsAlive();
		// (not up in a few seconds - no base came, no climber came, or it isn't its turn and won't be: given up, and
		// that ledge out of its paths a while - the walk round, or on. Queued at a boost, ze_safe_base4's humans
		// stood till they were caught)
		bool onBase = baseHere && pev->groundentity == UTIL_PlayerByIndex(b.base)->edict();
		bool giveUp = (zb.role == 1 && now - b.lastUse > 10.0f && now - zb.since > 10.0f)
			|| (zb.role == 2 && (now - zb.since > 16.0f || (!onBase && now - zb.since > 8.0f) || (!baseHere && now - zb.since > 6.0f)));
		if (giveUp && (LsZeOff() & 4))
			giveUp = (zb.role == 1 && now - b.lastUse > 30.0f && now - zb.since > 30.0f) || (zb.role == 2 && (now - zb.since > 25.0f || (!baseHere && now - zb.since > 12.0f)));
		if (giveUp)
		{
			if (b.base == me)
				b.base = 0;
			if (b.climber == me)
				b.climber = 0;
			int link = zb.link;
			zb = ZeBoostBot();
			zb.skipLink = link;
			zb.skipUntil = now + 90.0f;
			m_lsZeRepathAt = now;
			LsWhy("ze: the boost isn't happening, on");
		}
		return;
	}
	// a boost link just ahead on its path
	if (!HasPath())
		return;
	for (int i = Q_max(1, m_pathIndex); i < m_pathLength && i <= m_pathIndex + 6; i++)
	{
		int k = ZeBoostOf(m_path[i - 1].area, m_path[i].area);
		if (k < 0)
			continue;
		if ((pev->origin - s_zeBoosts[k].foot).Make2D().IsLengthGreaterThan(500.0f))
			return;
		auto baseOkAt = [](const ZeBoost &x) {
			CBasePlayer *p = x.base ? UTIL_PlayerByIndex(x.base) : nullptr;
			return p && p->IsAlive() && LsZpSide(x.base) == LS_ZP_HUMAN;
		};
		// (no base at its own: another one along the same ledge with a base already there - one base for the pack,
		// not one each)
		if (!baseOkAt(s_zeBoosts[k]))
		{
			float best = 250.0f;
			for (size_t j = 0; j < s_zeBoosts.size(); j++)
			{
				const ZeBoost &o = s_zeBoosts[j];
				float d = (o.foot - s_zeBoosts[k].foot).Length();
				if (int(j) != k && d < best && Q_fabs(o.land.z - s_zeBoosts[k].land.z) < 40.0f && baseOkAt(o))
				{
					best = d;
					k = int(j);
				}
			}
		}
		// (two or more already waiting on that base: a second base on the same ledge, a stride or more along - moon_palace's
		// spawn hall had one base working, the rest of the pack queued behind it till the zombies came)
		if (cv_bot_ls_ze_boostq.value > 0.0f && baseOkAt(s_zeBoosts[k]))
		{
			int waiting = 0;
			for (int i = 1; i <= MAX_CLIENTS; i++)
				if (s_zeBoostBot[i].link == k && s_zeBoostBot[i].role == 2)
					waiting++;
			if (waiting >= 2)
			{
				int best = -1;
				float bestD = 400.0f;
				for (size_t j = 0; j < s_zeBoosts.size(); j++)
				{
					const ZeBoost &o = s_zeBoosts[j];
					if (int(j) == k || baseOkAt(o) || Q_fabs(o.land.z - s_zeBoosts[k].land.z) > 40.0f)
						continue;
					float d = (o.foot - s_zeBoosts[k].foot).Length();
					bool clear = true;
					for (size_t q = 0; q < s_zeBoosts.size() && clear; q++)
						if (baseOkAt(s_zeBoosts[q]) && (s_zeBoosts[q].foot - o.foot).IsLengthLessThan(96.0f))
							clear = false;
					float dm = (o.foot - pev->origin).Length();
					if (clear && d < bestD && dm < 500.0f)
					{
						bestD = d;
						best = int(j);
					}
				}
				if (best >= 0)
					k = best;
			}
		}
		ZeBoost &b = s_zeBoosts[k];
		bool baseOk = baseOkAt(b);
		zb.link = k;
		zb.since = now;
		// (a base that's put someone up and has nobody on its head or next in line: the newcomer takes its place and it climbs
		// - pairs taking turns, as people do, not one left behind holding)
		if (baseOk && cv_bot_ls_ze_boostq.value > 0.0f && b.served > 0 && b.base != me && b.base >= 1 && b.base <= MAX_CLIENTS
			&& UTIL_PlayerByIndex(b.base) && UTIL_PlayerByIndex(b.base)->IsBot() && (!b.climber || now - b.climberSince > 6.0f))
		{
			bool queued = false;
			for (int i = 1; i <= MAX_CLIENTS && !queued; i++)
				queued = i != me && s_zeBoostBot[i].link == k && s_zeBoostBot[i].role == 2;
			if (!queued)
			{
				ZeBoostBot &old = s_zeBoostBot[b.base];
				old.role = 2;
				old.since = now;
				old.queuedAt = -1.0f;
				b.climber = b.base;
				b.climberSince = now;
				b.base = me;
				b.baseSince = now;
				b.lastUse = now;
				b.served = 0;
				zb.role = 1;
				LsWhy("ze: the base for a boost, its turn up");
				return;
			}
		}
		if (!baseOk)
		{
			b.base = me;
			b.baseSince = now;
			b.lastUse = now;
			zb.role = 1;
			LsWhy("ze: the base for a boost");
		}
		else
		{
			zb.role = 2;
			b.lastUse = now;
			LsWhy("ze: climbing off a boost");
		}
		return;
	}
}

bool LsZeBoosting(CBasePlayer *bot)
{
	int me = bot->entindex();
	return me >= 1 && me <= MAX_CLIENTS && s_zeBoostBot[me].link >= 0;
}

// The moves (game_shared/bot/bot.cpp, after the path's): the base to the foot and down; the climber onto its head and up
static bool ZeStepDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons);
void LsZeBoostDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS || !s_zeOn)
		return;
	if (ZeStepDrive(bot, forward, strafe, buttons))
		return;
	ZeBoostBot &zb = s_zeBoostBot[me];
	if (zb.link < 0 || zb.link >= int(s_zeBoosts.size()) || !bot->IsAlive())
		return;
	ZeBoost &b = s_zeBoosts[zb.link];
	float now = gpGlobals->time;
	Vector2D wish(0, 0);
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	// (a ledge higher than a climber gets off a crouched base, 94: the base stands up under it once it's on -
	// the boost players do, crouch, the other jumps on, stand. Always crouched, ze_safe_base4's 128-unit blocks
	// were never climbed: 400 tries, 1 up)
	bool tall = (b.over ? b.top : b.land.z) - b.foot.z > 100.0f;	// (never, with boosts to 100: kept for a stack of three)
	if (zb.role == 1)
	{
		Vector2D to = (b.foot - bot->pev->origin).Make2D();
		if (to.IsLengthGreaterThan(10.0f))
			wish = to.Normalize();
		bool carrying = false;
		for (int i = 1; i <= gpGlobals->maxClients && !carrying; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			carrying = p && p != bot && p->IsAlive() && p->pev->groundentity == bot->edict();
		}
		// (to the foot upright and running - crouched it crawled there at 40 a second while the zombies came;
		// down once it's there)
		bool atFoot = to.IsLengthLessThan(28.0f);
		if (!(tall && carrying) && atFoot)
			*buttons |= IN_DUCK;
		if (tall && carrying)
			wish = Vector2D(0, 0);
	}
	else
	{
		CBasePlayer *pBase = b.base ? UTIL_PlayerByIndex(b.base) : nullptr;
		if (!pBase || !pBase->IsAlive())
			return;
		bool onBase = bot->pev->groundentity == pBase->edict();
		// (not its turn: a step back from the base, out of the way)
		if (b.climber != me && !onBase)
		{
			Vector2D to = (pBase->pev->origin - bot->pev->origin).Make2D();
			float d = to.Length();
			if (d < 100.0f && d > 1.0f)
				wish = to * (-1.0f / d);
			else if (d > 160.0f)
				wish = to * (1.0f / d);
		}
		else if (onBase)
		{
			// (up: a crouch-jump toward where it lands - off a base standing up first, for a tall one)
			wish = (b.land - bot->pev->origin).Make2D().Normalize();
			bool risen = !tall || !(pBase->pev->flags & FL_DUCKING);
			if (!risen)
				wish = Vector2D(0, 0);
			if (ground && risen && now - zb.jumpedAt > 0.6f)
			{
				*buttons |= IN_JUMP;
				zb.jumpedAt = now;
			}
			if (!ground)
				*buttons |= IN_DUCK;
		}
		else
		{
			// (onto its head: right at it, a jump at a stride off, tucked in the air)
			Vector2D to = (pBase->pev->origin - bot->pev->origin).Make2D();
			float d = to.Length();
			wish = d > 1.0f ? to * (1.0f / d) : Vector2D(0, 0);
			// (the base only crouches once it's at the foot)
			bool baseReady = (pBase->pev->flags & FL_DUCKING) && (pBase->pev->origin - b.foot).Make2D().IsLengthLessThan(24.0f);
			if (!baseReady && d < 80.0f)
				wish = Vector2D(0, 0);
			else if (!LsZeSteps() || (LsZeOff() & 16384))	// (the running jump: a test, off by default - safe did worse with it, 5.8% vs 9.3% past its wall in 40-min batches)
			{
				if (baseReady && ground && d < 44.0f && now - zb.jumpedAt > 0.6f)
				{
					*buttons |= IN_JUMP;
					zb.jumpedAt = now;
				}
			}
			else if (baseReady)
			{
				// (a running jump onto its head: from a stride off, moving at it, upright - pressed against the base's side
				// a body can't get on (two hulls touch 32 apart, it jumps straight up and lands beside it: ze_moon_palace_b3's
				// spawn hall, 1 climb in 12). Touching it: a step back first, then the run at it)
				float toward = ground ? DotProduct(Vector2D(bot->pev->velocity.x, bot->pev->velocity.y), wish) : 0.0f;
				if (ground && d < 40.0f)
					zb.backUntil = now + 0.5f;
				if (now < zb.backUntil && ground && d < 72.0f)
					wish = wish * -1.0f;
				else if (ground && d < 70.0f && toward > 100.0f && now - zb.jumpedAt > 0.6f)
				{
					*buttons |= IN_JUMP;
					*buttons &= ~IN_DUCK;
					zb.jumpedAt = now;
				}
			}
			if (!ground)
				*buttons |= IN_DUCK;
			else if (LsZeSteps() && !(LsZeOff() & 16384) && baseReady)
				*buttons &= ~IN_DUCK;
		}
	}
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	float speed = zb.role == 1 ? ((b.foot - bot->pev->origin).Make2D().IsLengthLessThan(60.0f) ? 120.0f : 250.0f) : 200.0f;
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
}

// ---- the command ----------------------------------------------------------------------------

void LsZeCommand()
{
	const char *what = CMD_ARGV(2);
	if (FStrEq(what, "on"))
	{
		if (!s_zeOn)
			s_zeRoundAt = -2.0f;
		s_zeOn = true;
		return;
	}
	if (FStrEq(what, "off"))
	{
		LsZeReset();
		return;
	}
	if (FStrEq(what, "end"))
	{
		s_zeEnd = true;
		return;
	}
	// (tests: the pack - each player's way left to the run's goal, its hold, its ride phase)
	if (FStrEq(what, "pack"))
	{
		void LsZePackReport();
		float ZeLeftAt(const Vector &pos, int *area);
		if (CMD_ARGC() >= 6)
		{
			Vector p(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
			int area = -1;
			float left = ZeLeftAt(p, &area);
			CONSOLE_ECHO("ls_mode ze pack: at %.0f %.0f %.0f (area %d): left %.0f\n", p.x, p.y, p.z, area, left);
			return;
		}
		LsZePackReport();
		return;
	}
	// (tests: fire a name as the map would; put every live human at a spot)
	if (FStrEq(what, "fire") && CMD_ARGC() >= 4)
	{
		FireTargets(CMD_ARGV(3), nullptr, nullptr, USE_TOGGLE, 0.0f);
		return;
	}
	if (FStrEq(what, "put") && CMD_ARGC() >= 6)
	{
		Vector p(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		int k = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pl = UTIL_PlayerByIndex(i);
			if (UTIL_IsValidPlayer(pl) && pl->IsAlive() && LsZpSide(i) == LS_ZP_HUMAN)
			{
				pl->pev->velocity = g_vecZero;
				UTIL_SetOrigin(pl->pev, p + Vector(float(k % 3) * 40.0f, float(k / 3) * 40.0f, 0.0f));
				k++;
			}
		}
		CONSOLE_ECHO("ls_mode ze: %d humans put there\n", k);
		return;
	}
	// (tests: the ground along a line, every 32 units: ls_mode ze ground x1 y1 x2 y2 z)
	if ((FStrEq(what, "ground") || FStrEq(what, "groundh")) && CMD_ARGC() >= 8)
	{
		Vector a(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(7))), b(Q_atof(CMD_ARGV(5)), Q_atof(CMD_ARGV(6)), a.z);
		float len = (b - a).Length();
		for (float t = 0.0f; t <= len + 0.1f; t += 32.0f)
		{
			Vector p = a + (b - a) * (len > 0.0f ? t / len : 0.0f);
			TraceResult tr;
			if (FStrEq(what, "groundh"))
			{
				// (a player's hull: player clips - invisible ramps over stairs, rails - count, as they do in play)
				UTIL_TraceHull(p, p - Vector(0, 0, 2000.0f), ignore_monsters, human_hull, nullptr, &tr);
				tr.vecEndPos.z -= HalfHumanHeight;
			}
			else
				UTIL_TraceLine(p, p - Vector(0, 0, 2000.0f), ignore_monsters, nullptr, &tr);
			CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			CONSOLE_ECHO("ls_mode ze ground %.0f %.0f: %.0f (%s%s), contents %d\n", p.x, p.y, tr.vecEndPos.z, pHit ? STRING(pHit->pev->classname) : "-",
				tr.fStartSolid ? ", started solid" : "", POINT_CONTENTS(tr.vecEndPos + Vector(0, 0, 2)));
		}
		return;
	}
	// (tests: where the spawns' side and a point's side come closest - the gap no body gets across)
	// (tests: the shortest walk from the human spawn to a point, every 8th area along it)
	// (nav pack build: ls_mode ze floodlink [cells] - the nav read afresh from its file, a player's body flooded out from
	// the spawns, and wherever a step of it goes from one nav area to another the nav doesn't link (a jump-high step, a
	// sill, a drop, a crouch-jump onto a crate) a plain link added; then the nav saved. Bots off first: the nav is
	// read again under them)
	// (tests: the nav's ladders - ends, facing, the areas at each end)
	if (FStrEq(what, "ladders"))
	{
		for (NavLadderList::iterator it = TheNavLadderList.begin(); it != TheNavLadderList.end(); it++)
		{
			CNavLadder *l = *it;
			CONSOLE_ECHO("ls_mode ze ladder: bottom %.0f %.0f %.0f top %.0f %.0f %.0f dir %d; bottom area %d, top fwd %d left %d right %d behind %d\n",
				l->m_bottom.x, l->m_bottom.y, l->m_bottom.z, l->m_top.x, l->m_top.y, l->m_top.z, int(l->m_dir),
				l->m_bottomArea ? int(l->m_bottomArea->GetID()) : -1, l->m_topForwardArea ? int(l->m_topForwardArea->GetID()) : -1,
				l->m_topLeftArea ? int(l->m_topLeftArea->GetID()) : -1, l->m_topRightArea ? int(l->m_topRightArea->GetID()) : -1,
				l->m_topBehindArea ? int(l->m_topBehindArea->GetID()) : -1);
		}
		return;
	}
	// (tests: one step of the body flood from a spot to the next, with what stops it)
	if (FStrEq(what, "floodmove") && CMD_ARGC() >= 9)
	{
		Vector f(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5))), t(Q_atof(CMD_ARGV(6)), Q_atof(CMD_ARGV(7)), Q_atof(CMD_ARGV(8)));
		Vector out;
		bool cr;
		bool ok = LsBodyFloodMove(f + Vector(0, 0, HalfHumanHeight), t + Vector(0, 0, HalfHumanHeight), &out, &cr);
		TraceResult tr;
		UTIL_TraceHull(f + Vector(0, 0, HalfHumanHeight + 1.0f), t + Vector(0, 0, HalfHumanHeight + 1.0f), ignore_monsters, human_hull, nullptr, &tr);
		CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
		CONSOLE_ECHO("ls_mode ze floodmove: %s (to %.0f %.0f %.0f%s); a level hull %s, %.2f, hits %s at %.0f %.0f %.0f\n", ok ? "moves" : "doesn't", out.x, out.y, out.z - HalfHumanHeight,
			cr ? ", crouched" : "", tr.fStartSolid ? "starts solid" : "clear start", tr.flFraction, pHit ? STRING(pHit->pev->classname) : "-", tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z);
		return;
	}
	// (tests: where the nav walks on and a player's body doesn't - the flood's gaps)
	if (FStrEq(what, "floodgaps"))
	{
		std::vector<Vector> cells;
		std::vector<int> parent;
		std::vector<char> crouch;
		s_floodBoost = false;
		LsBodyFlood(cells, parent, crouch, 120000, nullptr);
		std::set<CNavArea *> fa;
		for (size_t i = 0; i < cells.size(); i++)
		{
			Vector f = cells[i] - Vector(0, 0, crouch[i] ? 10.0f : HalfHumanHeight - 8.0f);
			CNavArea *x = TheNavAreaGrid.GetNavArea(&f, 60.0f);
			if (x)
				fa.insert(x);
		}
		int shown = 0;
		bool nearOnly = CMD_ARGC() >= 6;
		Vector nearTo(nearOnly ? Q_atof(CMD_ARGV(3)) : 0.0f, nearOnly ? Q_atof(CMD_ARGV(4)) : 0.0f, nearOnly ? Q_atof(CMD_ARGV(5)) : 0.0f);
		for (CNavArea *A : fa)
			for (int dir = 0; dir < NUM_DIRECTIONS && shown < 12; dir++)
				for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir) && shown < 12; k++)
				{
					CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
					if (!B || fa.count(B))
						continue;
					Vector pa, pb;
					A->GetClosestPointOnArea(B->GetCenter(), &pa);
					B->GetClosestPointOnArea(&pa, &pb);
					if (pb.z - pa.z > JumpCrouchHeight + 4.0f || (nearOnly && (pa - nearTo).IsLengthGreaterThan(600.0f)))
						continue;
					CONSOLE_ECHO("ls_mode ze floodgaps: #%d (%.0f %.0f %.0f) -> #%d (%.0f %.0f %.0f), the walk goes on, the body doesn't\n", int(A->GetID()), pa.x, pa.y, pa.z,
						int(B->GetID()), pb.x, pb.y, pb.z);
					shown++;
				}
		CONSOLE_ECHO("ls_mode ze floodgaps: %d body spots in %d nav areas\n", int(cells.size()), int(fa.size()));
		return;
	}
	if (FStrEq(what, "floodlink"))
	{
		void LsZeFloodLink(int maxCells, bool all);
		LsZeFloodLink(CMD_ARGC() >= 4 ? Q_atoi(CMD_ARGV(3)) : 120000, false);
		return;
	}
	// (tests: a hop from one area to another, by id)
	if (FStrEq(what, "hop") && CMD_ARGC() >= 5)
	{
		CNavArea *A = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(3))), *B = TheNavAreaGrid.GetNavAreaByID(Q_atoi(CMD_ARGV(4)));
		if (A && B)
			CONSOLE_ECHO("ls_mode ze hop %d -> %d: %s (linked %d)\n", int(A->GetID()), int(B->GetID()), ZeHop(A, B) ? "yes" : "no", int(A->IsConnected(B, NUM_DIRECTIONS)));
		return;
	}
	// (tests: an area's links out - ls_mode ze links x y z)
	if (FStrEq(what, "links") && CMD_ARGC() >= 6)
	{
		Vector at(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		CNavArea *A = TheNavAreaGrid.GetNearestNavArea(&at);
		if (!A)
			return;
		const Extent *e = A->GetExtent();
		CONSOLE_ECHO("ls_mode ze links: area %d, %.0f %.0f %.0f .. %.0f %.0f %.0f\n", int(A->GetID()), e->lo.x, e->lo.y, e->lo.z, e->hi.x, e->hi.y, e->hi.z);
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
				if (B)
					CONSOLE_ECHO("ls_mode ze links:   -> %d at %.0f %.0f %.0f (%.0f away)%s\n", int(B->GetID()), B->GetCenter()->x, B->GetCenter()->y, B->GetCenter()->z,
						(*B->GetCenter() - *A->GetCenter()).Length(), LsRideLink(B, A) ? " ride" : "");
			}
		return;
	}
	if (FStrEq(what, "route") && CMD_ARGC() >= 6)
	{
		Vector to(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		CBaseEntity *pS = UTIL_FindEntityByClassname(nullptr, "info_player_start");
		CNavArea *a = pS ? TheNavAreaGrid.GetNearestNavArea(&pS->pev->origin) : nullptr, *b = TheNavAreaGrid.GetNearestNavArea(&to);
		if (!a || !b)
			return;
		CNavArea *closest = nullptr;
		// (ls_mode ze route x y z bot: as a human bot plans it - rides, boosts, its costs - not the bare walk)
		CCSBot *pBot = nullptr;
		if (CMD_ARGC() >= 7 && FStrEq(CMD_ARGV(6), "bot"))
			for (int i = 1; i <= gpGlobals->maxClients && !pBot; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (p && p->IsBot() && p->IsAlive() && p->m_iTeam == CT)
					pBot = static_cast<CCSBot *>(p);
			}
		bool ok;
		if (pBot)
		{
			PathCost cost(pBot, FASTEST_ROUTE, true);
			ok = NavAreaBuildPath(a, b, &to, cost, &closest);
		}
		else if (CMD_ARGC() >= 7 && FStrEq(CMD_ARGV(6), "walk"))
		{
			// (ls_mode ze route x y z walk: the bare walk without boosts)
			struct NoBoost
			{
				ShortestPathCost base;
				float operator()(CNavArea *area, CNavArea *fromArea, const CNavLadder *ladder)
				{
					if (fromArea && !ladder && ZeBoostOf(fromArea, area) >= 0)
						return -1.0f;
					return base(area, fromArea, ladder);
				}
			} cost;
			ok = NavAreaBuildPath(a, b, &to, cost, &closest);
		}
		else
		{
			ShortestPathCost cost;
			ok = NavAreaBuildPath(a, b, &to, cost, &closest);
		}
		std::vector<CNavArea *> way;
		for (CNavArea *x = ok ? b : closest; x; x = x->GetParent())
			way.push_back(x);
		CONSOLE_ECHO("ls_mode ze route: %s, %d areas, %s %.0f\n", ok ? "found" : "not found (to the nearest)", int(way.size()), pBot ? "bot cost" : "length", b->GetCostSoFar());
		for (int k = int(way.size()) - 1; k > 0; k--)
		{
			if (LsRideLink(way[k - 1], way[k]))
				CONSOLE_ECHO("ls_mode ze route:   ride from %.0f %.0f %.0f to %.0f %.0f %.0f\n", way[k]->GetCenter()->x, way[k]->GetCenter()->y, way[k]->GetCenter()->z,
					way[k - 1]->GetCenter()->x, way[k - 1]->GetCenter()->y, way[k - 1]->GetCenter()->z);
			int bi = ZeBoostOf(way[k], way[k - 1]);
			if (bi >= 0)
				CONSOLE_ECHO("ls_mode ze route:   boost from %.0f %.0f %.0f up to %.0f %.0f %.0f\n", s_zeBoosts[bi].foot.x, s_zeBoosts[bi].foot.y, s_zeBoosts[bi].foot.z,
					s_zeBoosts[bi].land.x, s_zeBoosts[bi].land.y, s_zeBoosts[bi].land.z);
		}
		for (int k = int(way.size()) - 1; k >= 0; k -= (CMD_ARGC() >= 8 ? 1 : 8))
			CONSOLE_ECHO("ls_mode ze route:   %.0f %.0f %.0f\n", way[k]->GetCenter()->x, way[k]->GetCenter()->y, way[k]->GetCenter()->z);
		return;
	}
	if (FStrEq(what, "gap") && CMD_ARGC() >= 6)
	{
		Vector at(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		std::vector<Vector> a, b;
		std::vector<int> pa, pb;
		std::vector<char> ca, cb;
		LsBodyFlood(a, pa, ca, 90000, nullptr);
		LsBodyFlood(b, pb, cb, 90000, &at);
		// (the spawns' side bucketed by 256 units: each of the point's spots looks in its bucket and the 8 round it)
		std::map<long long, std::vector<int>> grid;
		auto cell = [](float x, float y) -> long long { return ((long long)(floorf(x / 256.0f) + 100000) << 24) | (long long)(floorf(y / 256.0f) + 100000); };
		for (size_t i = 0; i < a.size(); i++)
			grid[cell(a[i].x, a[i].y)].push_back(int(i));
		std::vector<std::pair<float, std::pair<int, int>>> best;
		for (size_t j = 0; j < b.size(); j++)
		{
			float bd = 1.0e9f;
			int bi = -1;
			for (int ox = -1; ox <= 1; ox++)
				for (int oy = -1; oy <= 1; oy++)
				{
					auto it = grid.find(cell(b[j].x + ox * 256.0f, b[j].y + oy * 256.0f));
					if (it == grid.end())
						continue;
					for (int i : it->second)
					{
						float d = (a[i] - b[j]).Length();
						if (d < bd)
						{
							bd = d;
							bi = i;
						}
					}
				}
			if (bi >= 0)
				best.push_back(std::make_pair(bd, std::make_pair(bi, int(j))));
		}
		std::sort(best.begin(), best.end(), [](const std::pair<float, std::pair<int, int>> &x, const std::pair<float, std::pair<int, int>> &y) { return x.first < y.first; });
		CONSOLE_ECHO("ls_mode ze gap: %d spots from the spawns, %d from the point\n", int(a.size()), int(b.size()));
		std::vector<Vector> shown;
		for (size_t k = 0; k < best.size() && shown.size() < 6; k++)
		{
			if (best[k].second.first < 0)
				continue;
			const Vector &va = a[best[k].second.first], &vb = b[best[k].second.second];
			bool near = false;
			for (const Vector &v : shown)
				near = near || (v - va).IsLengthLessThan(300.0f);
			if (near)
				continue;
			shown.push_back(va);
			CONSOLE_ECHO("ls_mode ze gap:   %.0f apart: spawns' side %.0f %.0f %.0f, point's side %.0f %.0f %.0f\n", best[k].first, va.x, va.y, va.z - HalfHumanHeight, vb.x, vb.y, vb.z - HalfHumanHeight);
		}
		return;
	}
	if ((FStrEq(what, "flood") || FStrEq(what, "floodboost")) && CMD_ARGC() >= 6)
	{
		s_floodBoost = FStrEq(what, "floodboost");
		ZeFlood(Vector(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5))), CMD_ARGC() >= 7 ? Q_atoi(CMD_ARGV(6)) : 40000);
		s_floodBoost = false;
		return;
	}
	// (tests: ls_mode ze clear x y z - floor and ceiling over a point by line traces, and whether a standing and a
	// crouched body fit there)
	if (FStrEq(what, "clear") && CMD_ARGC() >= 6)
	{
		Vector p(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		TraceResult up, dn, hs, hc;
		UTIL_TraceLine(p, p + Vector(0, 0, 300), ignore_monsters, nullptr, &up);
		UTIL_TraceLine(p, p - Vector(0, 0, 300), ignore_monsters, nullptr, &dn);
		float fl = dn.vecEndPos.z;
		Vector s1(p.x, p.y, fl + HalfHumanHeight + 1.0f), s2(p.x, p.y, fl + 18.0f + 1.0f);
		UTIL_TraceHull(s1, s1, ignore_monsters, human_hull, nullptr, &hs);
		UTIL_TraceHull(s2, s2, ignore_monsters, head_hull, nullptr, &hc);
		CBaseEntity *pu = up.pHit ? CBaseEntity::Instance(up.pHit) : nullptr, *pd = dn.pHit ? CBaseEntity::Instance(dn.pHit) : nullptr;
		CONSOLE_ECHO("ls_mode ze clear %.0f %.0f: floor %.0f (%s%s), ceiling %.0f (%s), room %.0f; stand %s, crouch %s\n", p.x, p.y, fl, pd ? STRING(pd->pev->classname) : "-",
			dn.fStartSolid ? ", start solid" : "", up.vecEndPos.z, pu ? STRING(pu->pev->classname) : "-", up.vecEndPos.z - fl, (hs.fStartSolid || hs.fAllSolid) ? "no" : "yes",
			(hc.fStartSolid || hc.fAllSolid) ? "no" : "yes");
		return;
	}
	// (tests: ls_mode ze floodfrom fx fy fz tx ty tz - the flood from a point, the way it gets nearest the target)
	if (FStrEq(what, "floodfrom") && CMD_ARGC() >= 9)
	{
		Vector f(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		ZeFlood(Vector(Q_atof(CMD_ARGV(6)), Q_atof(CMD_ARGV(7)), Q_atof(CMD_ARGV(8))), 60000, &f);
		return;
	}
	if (FStrEq(what, "hurtat") && CMD_ARGC() >= 6)
	{
		Vector p(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		for (auto &h : s_zeHurts)
		{
			CBaseEntity *pH = h.ent;
			if (pH)
				CONSOLE_ECHO("ls_mode ze: %s at %.0f %.0f %.0f: in its brush %d\n", STRING(pH->pev->targetname), p.x, p.y, p.z, int(ZeInBrush(pH, p)));
		}
		return;
	}
	if (FStrEq(what, "reach") && CMD_ARGC() >= 6)
	{
		ZeReachReport(Vector(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5))), true);
		return;
	}
	if (FStrEq(what, "status"))
	{
		CONSOLE_ECHO("ls_mode ze: %s%s, %d end hurt(s), the escape %s (%d areas, r %.0f at %.0f %.0f %.0f)\n", s_zeOn ? "on" : "off",
			s_zeEnd ? " (the escape went off)" : "", int(s_zeHurts.size()), s_zeHaveZone ? "found" : "not found", int(s_zeZone.size()),
			s_zeRadius, s_zeAt.x, s_zeAt.y, s_zeAt.z);
		for (auto &sw : s_zeSw)
		{
			CBaseEntity *pEnt = sw.ent;
			if (!pEnt)
				continue;
			Vector at = ZeSwitchAt(sw);
			CONSOLE_ECHO("  %s %s -> %s%s%s (%.0f %.0f %.0f), %d names\n", STRING(pEnt->pev->classname), FStringNull(pEnt->pev->targetname) ? "-" : STRING(pEnt->pev->targetname),
				STRING(pEnt->pev->target), sw.end ? " END" : "", ZeReady(sw) ? "" : " (used)", at.x, at.y, at.z, int(sw.reach.size()));
		}
		return;
	}
	CONSOLE_ECHO("ls_mode ze on | off | end | status | reach <x> <y> <z>\n");
}

// ---- the humans -----------------------------------------------------------------------------

static bool ZeGate(CBaseEntity *pHit)
{
	if (!pHit || pHit->IsPlayer() || FClassnameIs(pHit->pev, "worldspawn"))
		return false;
	const char *cls = STRING(pHit->pev->classname);
	// (a door with no name opens to a touch or a use - walked through, not waited at)
	if (!Q_strncmp(cls, "func_door", 9) && FStringNull(pHit->pev->targetname))
		return false;
	return !Q_strncmp(cls, "func_door", 9) || FStrEq(cls, "func_wall_toggle") || FStrEq(cls, "func_breakable") || FStrEq(cls, "func_train")
		|| FStrEq(cls, "func_tracktrain") || FStrEq(cls, "func_plat");
}

// The first thing shut across its path, within that far along it (nullptr none); where the
// path meets it, and the path's point that far back short of it
// (a breakable the way runs on - its floor - is never a gate to shoot: ze_mario_tower_lg's 2000-health "wall" is one brush
// entity with the floor the humans stood on; shot through, it dropped them 700 units back down the map)
static bool ZeFloorOf(CBaseEntity *pB, const Vector &a, const Vector &b)
{
	if (LsZeOff() & 33554432)
		return false;
	for (const Vector *v : { &a, &b })
	{
		TraceResult tr;
		UTIL_TraceLine(*v + Vector(0, 0, 8), *v - Vector(0, 0, 40), ignore_monsters, nullptr, &tr);
		if (tr.flFraction < 1.0f && tr.pHit == pB->edict())
			return true;
	}
	return false;
}

CBaseEntity *CCSBot::LsZeGateAhead(float within, float back, Vector *hold)
{
	if (!HasPath())
		return nullptr;
	float run = 0.0f;
	Vector from(pev->origin.x, pev->origin.y, GetFeetZ());
	for (int i = Q_max(1, m_pathIndex); i < m_pathLength && run < within; i++)
	{
		Vector a = (i == Q_max(1, m_pathIndex)) ? from : m_path[i - 1].pos;
		Vector b = m_path[i].pos;
		TraceResult tr;
		bool hit = false;
		for (float h : { 24.0f, 54.0f })
		{
			UTIL_TraceLine(a + Vector(0, 0, h), b + Vector(0, 0, h), ignore_monsters, ENT(pev), &tr);
			CBaseEntity *pHit = tr.flFraction < 1.0f && tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			// (a crate the path steps up onto is a step, not something to shoot out of the way)
			if (pHit && FClassnameIs(pHit->pev, "func_breakable") && (Q_max(a.z, b.z) >= pHit->pev->absmax.z - 8.0f || ZeFloorOf(pHit, a, b)))
				continue;
			if (pHit && ZeGate(pHit))
			{
				hit = true;
				break;
			}
		}
		// (or a breakable block across the segment that the line misses - it ran into a wall beside it first: a brick
		// between two walls on ze_mario_tower_lg, the humans pressed into the wall's corner for minutes, never shooting)
		if (!hit && !(LsZeOff() & 32768))
		{
			Vector lo(Q_min(a.x, b.x) - 16.0f, Q_min(a.y, b.y) - 16.0f, Q_min(a.z, b.z) + 8.0f);
			Vector hi(Q_max(a.x, b.x) + 16.0f, Q_max(a.y, b.y) + 16.0f, Q_max(a.z, b.z) + 64.0f);
			for (CBaseEntity *pB = nullptr; (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
			{
				if (pB->pev->solid == SOLID_NOT || pB->pev->takedamage == DAMAGE_NO || pB->pev->health <= 0.0f)
					continue;
				const Vector &bl = pB->pev->absmin, &bh = pB->pev->absmax;
				if (bh.x < lo.x || bl.x > hi.x || bh.y < lo.y || bl.y > hi.y || bh.z < lo.z || bl.z > hi.z)
					continue;
				// (the segment really crosses it, in 2D, at body height - not one beside the way)
				Vector2D d2(b.x - a.x, b.y - a.y);
				float t0 = 0.0f, t1 = 1.0f;
				bool cross = true;
				for (int ax = 0; ax < 2 && cross; ax++)
				{
					float o = ax ? a.y : a.x, dd = ax ? d2.y : d2.x, mn = (ax ? bl.y : bl.x) - 8.0f, mx = (ax ? bh.y : bh.x) + 8.0f;
					if (Q_fabs(dd) < 0.01f)
						cross = o >= mn && o <= mx;
					else
					{
						float u0 = (mn - o) / dd, u1 = (mx - o) / dd;
						if (u0 > u1)
						{
							float t = u0;
							u0 = u1;
							u1 = t;
						}
						t0 = Q_max(t0, u0);
						t1 = Q_min(t1, u1);
						cross = t0 <= t1;
					}
				}
				if (!cross || Q_max(a.z, b.z) >= bh.z - 8.0f || Q_min(a.z, b.z) + 64.0f < bl.z || ZeFloorOf(pB, a, b))
					continue;
				Vector meet = a + (b - a) * t0;
				tr.vecEndPos = meet;
				tr.pHit = pB->edict();
				hit = true;
				break;
			}
		}
		if (hit)
		{
			// (back along the path from where it meets it)
			Vector meet = tr.vecEndPos;
			float need = back;
			Vector at = meet;
			Vector prev = a;
			int k = i - 1;
			float seg = (meet - prev).Length();
			while (true)
			{
				if (seg >= need)
				{
					at = meet + (prev - meet).Normalize() * need;
					break;
				}
				need -= seg;
				meet = prev;
				if (k <= Q_max(1, m_pathIndex) - 1)
				{
					at = pev->origin;
					break;
				}
				prev = (k - 1 >= Q_max(1, m_pathIndex)) ? m_path[k - 1].pos : pev->origin;
				k--;
				seg = (meet - prev).Length();
			}
			*hold = at;
			return CBaseEntity::Instance(tr.pHit);
		}
		run += (b - a).Length();
	}
	return nullptr;
}

// The switch that opens this gate and can be pressed now, the nearest (-1 none)
static int ZeOpener(CBaseEntity *pGate, const Vector &from)
{
	int best = -1;
	float bestDist = 1.0e9f;
	for (size_t i = 0; i < s_zeSw.size(); i++)
	{
		const ZeSwitch &sw = s_zeSw[i];
		CBaseEntity *pSw = sw.ent;
		if (!pSw || pSw == pGate || !ZeReady(sw) || sw.end || !ZeReaches(sw, pGate->pev->targetname))
			continue;
		float d = (ZeSwitchAt(sw) - from).Length();
		if (d < bestDist)
		{
			bestDist = d;
			best = int(i);
		}
	}
	return best;
}

// another human closer to it, who could go
static bool ZeSomeoneCloser(CCSBot *me, const Vector &at, float mine)
{
	bool closer = false;
	for (int i = 1; i <= gpGlobals->maxClients && !closer; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(pPlayer) || pPlayer == me || !pPlayer->IsAlive() || LsZpSide(i) != LS_ZP_HUMAN)
			continue;
		if ((pPlayer->pev->origin - at).Length() < mine - 50.0f)
			closer = true;
	}
	return closer;
}

// Goes to press it (a button: use it; a trigger: walk in; a breakable: shoot it): true, on it
static bool s_zeShutting = false;
// What a switch shuts behind the humans is standing open now: a floor whole, a door out of the way (a door that starts
// "open" can be drawn hidden and start shut - ze_armyescape_b10_v2's nuke room)
static bool ZeBehindOpen(const ZeSwitch &sw)
{
	CBaseEntity *pB = sw.behind;
	if (!pB)
		return false;
	if (sw.drops)
		return pB->pev->solid != SOLID_NOT && pB->pev->health > 0.0f;
	if (sw.train)
		return pB->pev->velocity.IsLengthLessThan(1.0f) && (pB->pev->origin - sw.restAt).IsLengthLessThan(2.0f);
	if (static_cast<CBaseToggle *>(pB)->m_toggle_state != TS_AT_BOTTOM)
		return false;
	Vector mid = (pB->pev->absmin + pB->pev->absmax) * 0.5f;
	mid.z = pB->pev->absmax.z + 8.0f;
	CNavArea *a = TheNavAreaGrid.GetNavArea(&mid, 400.0f);
	if (!a)
		return true;
	float floor = a->GetZ(&mid);
	return pB->pev->absmin.z > floor + 60.0f || pB->pev->absmax.z < floor + 8.0f;
}
// The escape's button: who goes to press it (bot_ls_ze_commit) - the human bot nearest it by the walk with no zombie at knife
// range, kept while it stays fit for it
static bool ZeZombieWithin(const Vector &at, float d)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (UTIL_IsValidPlayer(p) && p->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE && (p->pev->origin - at).IsLengthLessThan(d))
			return true;
	}
	return false;
}
static float ZeLeft(const Vector &pos);
static void ZeLeftEnsure(const Vector &goal);
bool LsZeRideCalled(int mover);
static int ZePresser(int si)
{
	float now = gpGlobals->time;
	if (s_zePresserSi == si && now >= s_zePresserAt && now - s_zePresserAt < 0.2f)
		return s_zePresser;
	Vector at = ZeSwitchAt(s_zeSw[si]);
	CBasePlayer *pCur = s_zePresser && s_zePresserSi == si ? UTIL_PlayerByIndex(s_zePresser) : nullptr;
	bool keep = pCur && UTIL_IsValidPlayer(pCur) && pCur->IsAlive() && pCur->IsBot() && LsZpSide(s_zePresser) == LS_ZP_HUMAN
		&& !ZeZombieWithin(pCur->pev->origin, 120.0f) && pCur->pev->waterlevel < 2 && now - s_zePresserAt < 5.0f;
	if (!keep)
	{
		ZeLeftEnsure(at);
		int best = 0;
		float bestD = 1.0e9f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			// (not one in the water - ze_jurassicpark4's presser was the one stuck in the lake under the pad, nearest by the walk)
			if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || !p->IsBot() || LsZpSide(i) != LS_ZP_HUMAN || ZeZombieWithin(p->pev->origin, 150.0f)
				|| p->pev->waterlevel >= 2)
				continue;
			float l = ZeLeft(p->pev->origin);
			float d = l >= 0.0f ? l : 1.5f * (p->pev->origin - at).Length() + 2000.0f;
			if (d < bestD)
			{
				bestD = d;
				best = i;
			}
		}
		s_zePresser = best;
	}
	s_zePresserSi = si;
	s_zePresserAt = now;
	return s_zePresser;
}

bool CCSBot::LsZeCommitted(const Vector *threat)
{
	if (!s_zeOn || cv_bot_ls_ze_commit.value <= 0.0f || gpGlobals->time >= m_lsZeTaskUntil || LsZpSide(entindex()) != LS_ZP_HUMAN)
		return false;
	return !threat || (*threat - pev->origin).IsLengthGreaterThan(120.0f);
}

bool CCSBot::LsZePress(int si)
{
	ZeSwitch &sw = s_zeSw[si];
	CBaseEntity *pSw = sw.ent;
	if (!pSw)
		return false;
	// (one that shuts the way behind is pressed only once all are past it - LsZeShutBehind: as a way ahead's opener,
	// ze_armyescape_b10_v2's bridge was blown with the humans on it)
	// (a door's switch can open the way ahead too - ze_armyescape_b10_v2's first hold-out: its button shuts one door behind
	// and opens the next; a bridge's only drops it)
	if (sw.behind && !s_zeShutting && cv_bot_ls_ze_shut.value > 0.0f && ZeBehindOpen(sw))
		return false;
	float now = gpGlobals->time;
	int me = entindex();
	Vector at = ZeSwitchAt(sw);
	float dist = (at - pev->origin).Length();
	if (sw.claim && sw.claim != me && now < sw.claimUntil)
		return false;
	// (the one sent to it doesn't wait on others nearer - they cover, or are on their way elsewhere)
	bool sent = cv_bot_ls_ze_commit.value > 0.0f && s_zePresser == me && s_zePresserSi == si;
	if (sw.claim != me && !sent && ZeSomeoneCloser(this, at, dist))
		return false;
	if (sw.claim != me || sw.since < 0.0f)
		sw.since = now;
	sw.claim = me;
	sw.claimUntil = now + 2.0f;
	m_lsZePressSi = si;
	m_lsZePressUntil = now + 1.5f;
	// (at it for long without it going: out of reach, for now)
	if (now - sw.since > 25.0f)
	{
		sw.skipUntil = now + 30.0f;
		sw.since = -1.0f;
		sw.claim = 0;
		LsModeClearGoals(LS_GOAL_USE, pSw->entindex());
		LsWhy("ze: can't get to the switch");
		return false;
	}
	if (sw.kind == ZE_SW_SHOOT)
	{
		// (glass, boards: shot from where it stands, if it sees it - and by the others in sight of it)
		if (dist < 1200.0f)
			ZeBreakSeen(pSw);
		if (dist < 1200.0f && ZeSeesBrush(this, pSw, at) && !IsAttacking())
		{
			SetLookAt("Loner-Strike: ze shoot it", &at, PRIORITY_HIGH, 0.6f);
			if (ZeFacing(this, at, 8.0f))
			{
				if (IsUsingKnife() || IsUsingGrenade())
					EquipBestWeapon(MUST_EQUIP);
				PrimaryAttack();
			}
			LsWhy("ze: shooting the way open");
			if (cv_bot_ls_trace.value > 1.0f)
			{
				char note[96];
				Q_snprintf(note, sizeof(note), "ze shoot switch %d health %.0f at %.0f %.0f %.0f", pSw->entindex(), pSw->pev->health, at.x, at.y, at.z);
				LsTraceNote(note);
			}
			return true;
		}
		LsModeMove(LsZpOnMeshPublic(at), true);
		return true;
	}
	if (sw.kind == ZE_SW_WALK)
	{
		Vector to = ZeWalkSpot(sw);
		if (LsModeMove(to, true))
			LsWhy("ze: into the trigger");
		return true;
	}
	LsModeSetGoal(LS_GOAL_USE, at, 64.0f, pSw->entindex(), 95, 20.0f);
	if (m_lsZeWhy != 1)
	{
		m_lsZeWhy = 1;
		LsWhy("ze: pressing the button");
	}
	return true;
}

// Each think, a human: true when this ran its play (Zombie Plague's holdouts stand aside)
// How long after its button the ride sets off: the delay a multi_manager the button sets off gives it (0: at once, or
// not known)
static float ZeStarterDelay(const ZeSwitch &sw, string_t ride)
{
	CBaseEntity *pSw = sw.ent;
	if (!pSw || FStringNull(pSw->pev->target))
		return 0.0f;
	float delay = 0.0f;
	for (CBaseEntity *p = nullptr; (p = UTIL_FindEntityByTargetname(p, STRING(pSw->pev->target))) != nullptr;)
		if (FClassnameIs(p->pev, "multi_manager"))
		{
			CMultiManager *mm = static_cast<CMultiManager *>(p);
			for (int k = 0; k < mm->m_cTargets && k < MAX_MM_TARGETS; k++)
				if (FStrEq(STRING(mm->m_iTargetName[k]), STRING(ride)))
					delay = Q_max(delay, mm->m_flTargetDelay[k]);
		}
	return delay;
}

// Time to press the ride's button: most of the humans are near enough to be on it before it goes (the walk left to
// its stop, at a run, inside the delay), or one has waited by it long enough, or the clock is short
static float ZeLeft(const Vector &pos);
static void ZeLeftEnsure(const Vector &goal);
bool LsRidePad(int mover, int stop, Vector *at);


static bool ZeRideGoTime(int si, CBaseEntity *pRide)
{
	float now = gpGlobals->time;
	float delay = ZeStarterDelay(s_zeSw[si], pRide->pev->targetname);
	// (its middle: a brush with no origin of its own starts at 0 0 0, wherever it's drawn - ze_dustwood_lb's heli, never called)
	Vector at = (pRide->pev->absmin + pRide->pev->absmax) * 0.5f;
	float reach = Q_min(1500.0f, Q_max(350.0f, 0.5f * 240.0f * delay));
	// (called to a pad: by the pad, not where it starts - ze_jurassicpark4's heli)
	if (LsRidePad(s_zeRide, s_zeRideBoard, &at))
		reach = 900.0f;
	int humans = 0, near = 0, coming = 0, soon = 0, closing = 0;
	bool byLeft = !(LsZeOff() & 65536);
	// (the walk left to the ride itself - not to whichever goal was asked for last)
	if (byLeft)
		ZeLeftEnsure(at);
	// (who of the rest is still closing in: its walk left down 150 in the last 20 s)
	static float s_rgBest[MAX_CLIENTS + 1], s_rgAt[MAX_CLIENTS + 1];
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_HUMAN)
			continue;
		humans++;
		bool isNear = (p->pev->origin - at).IsLengthLessThan(reach);
		if (isNear)
			near++;
		// (the ones that can get here: a walk left the clock allows, not stuck far back behind a ledge or a portal)
		float l = byLeft ? ZeLeft(p->pev->origin) : -1.0f;
		if (i <= MAX_CLIENTS)
		{
			if (now < s_rgAt[i] || l < 0.0f || l < s_rgBest[i] - 150.0f || l > s_rgBest[i] + 600.0f)
			{
				s_rgBest[i] = l;
				s_rgAt[i] = now;
			}
			if (!isNear && l >= 0.0f && now - s_rgAt[i] < 20.0f && !(LsZeOff() & 2097152))
				closing++;
		}
		if (!byLeft || (l >= 0.0f && l < 6000.0f))
			coming++;
		// (and close by as the crow flies, no walk known - over a pit a ferry crosses: waited for a while. The first over
		// ze_dustwood_lb's pit sent its heli off, the other nine at the edge)
		else if ((l < 0.0f || l >= 6000.0f) && (p->pev->origin - at).IsLengthLessThan(2600.0f) && (p->pev->origin - at).IsLengthGreaterThan(reach)
			&& (s_zeRideNearSince < 0.0f || now - s_zeRideNearSince < 75.0f))
			coming++;
		// (and the ones a short run off: worth waiting for)
		if ((p->pev->origin - at).IsLengthGreaterThan(reach) && l >= 0.0f && l < 2500.0f)
			soon++;
	}
	if (!humans || !near)
	{
		s_zeRideNearSince = -1.0f;
		return false;
	}
	if (s_zeRideNearSince < 0.0f || now < s_zeRideNearSince)
		s_zeRideNearSince = now;
	float left = CSGameRules() ? CSGameRules()->GetRoundRemainingTime() : 999.0f;
	if (!byLeft)
	{
		float waitLong = left < delay + 150.0f ? 20.0f : 90.0f;
		return near * 10 >= humans * 7 || now - s_zeRideNearSince > waitLong || left < delay + 40.0f;
	}
	// (pressed once the pack that can get here is by the train - the rest get no wait - or once the clock is short;
	// never for one waiting alone while the others are on their way: on ze_moon_palace_b3 the train went with the
	// presser late and the rest still coming, round after round)
	if (coming < 1)
		coming = 1;
	// (or two or more there a minute with the rest not coming: the ones there go - waiting on a pack stuck behind ledges
	// and doors, ze_moon_palace_b3's front humans sat by the train till the clock pressed it for them, the train went
	// before they could all get on, and the end killed everyone)
	static float s_twoSince = -1.0f;
	if (near >= 2)
	{
		if (s_twoSince < 0.0f || now < s_twoSince)
			s_twoSince = now;
	}
	else
		s_twoSince = -1.0f;
	// (and only while none of the rest is still closing in: ze_dustwood_lb's heli went with three aboard a minute after the
	// first two got there, the other nine on their way up behind them)
	bool twoLong = !(LsZeOff() & 2097152) && near >= 2 && s_twoSince >= 0.0f && now - s_twoSince > 60.0f && closing == 0;
	// (or whoever's there - one alone, even - with nobody a short run off, after 20 s: ze_blackmesa_cave's lone human sat on
	// the heli, the rest a long way back or dead, till the zombies got there; waiting on them was waiting for nothing)
	// (only when none of the rest can get here at all: on ze_moon_palace_b3 pressing with the pack a long walk back sent the
	// train off without them - 0 of 16 rounds won with it, 2 of 12 without)
	// (and with others alive further back, not while there's time for them: ze_dustwood_lb's first human over the pit
	// took its heli at 2 minutes, alone, and the other ten stood on the empty pad till the clock ran out)
	bool noneSoon = cv_bot_ls_ze_ride_alone.value > 0.0f && soon == 0 && coming <= near && now - s_zeRideNearSince > 20.0f
		&& (humans <= near || left < delay + 150.0f);
	// (most of the ones that can come are here - and with time on the clock, most of all of them, or a minute and a half of
	// waiting: ze_dustwood_lb's heli went with the three by it, the other six came by two minutes later and made the end's
	// pad twenty seconds before the clock ran out)
	bool most = near * 10 >= coming * 7 && (left < delay + 200.0f || near * 10 >= humans * 7 || now - s_zeRideNearSince > 90.0f);
	bool clock = left < delay + 40.0f;
	// (zombies faster than the humans - classic ZE's 320 to 265: a ride that comes a while after its call (a "defend 30
	// seconds" heli) is called as soon as two are there, or one with the zombies closing in - the wait is the defend,
	// the rest get there in it. Waiting for most of the pack first, ze_dustwood_lb's front humans were caught on the pad
	// before anyone called it)
	bool fastCall = false;
	if (cv_bot_ls_ze_cover.value >= 2.0f && delay >= 10.0f)
	{
		float vz = ZeZombieSpeed(), vh = 0.0f;
		int nh = 0;
		bool zClose = false;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!UTIL_IsValidPlayer(p) || !p->IsAlive())
				continue;
			if (LsZpSide(i) == LS_ZP_HUMAN)
			{
				vh += float(p->pev->maxspeed);
				nh++;
			}
			else if (LsZpSide(i) == LS_ZP_ZOMBIE && (p->pev->origin - at).IsLengthLessThan(1500.0f))
				zClose = true;
		}
		vh = nh ? vh / float(nh) : 250.0f;
		fastCall = vz > vh + 20.0f && (near >= 2 || zClose);
	}
	bool go = most || twoLong || noneSoon || clock || fastCall;
	// (bot_ls_trace: which rule says go, and the counts it went by - once a second at most)
	static float s_goEchoAt = -1.0f;
	if (go && cv_bot_ls_trace.value > 0.0f && (s_goEchoAt < 0.0f || now < s_goEchoAt || now - s_goEchoAt > 1.0f))
	{
		s_goEchoAt = now;
		CONSOLE_ECHO("ls_mode ze go: %.1f%s%s%s%s%s near %d coming %d soon %d closing %d humans %d, waited %.0f s, two %.0f s, left %.0f, delay %.1f\n", now,
			most ? " most" : "", twoLong ? " twoLong" : "", noneSoon ? " noneSoon" : "", clock ? " clock" : "", fastCall ? " fastCall" : "", near, coming, soon, closing, humans,
			now - s_zeRideNearSince, s_twoSince >= 0.0f ? now - s_twoSince : -1.0f, left, delay);
	}
	return go;
}

static void ZeLeftEnsure(const Vector &goal);
static float ZeLeftOf(const Vector &pos);

// Each frame: the path's next spot a step too high to walk onto (a stair of jump-high steps, a sill - a hop link
// the nav got after it was read, which no jump of the stock path-following knows): jumped. ze_moon_palace_b3's
// humans stood at its far side's 30-unit steps till the clock ran out
static float s_zeTuckUntil[MAX_CLIENTS + 1];
static float s_zeLowUntil[MAX_CLIENTS + 1];

// A rise too high for one jump on the path with a lower step beside the way up - rocks stacked as stairs, the nav
// one area below and one above (ze_jurassicpark4's way to the car: 48-unit steps from -576 to -448, the path
// straight at the 80-unit face; humans jumped at it for minutes): onto the step first, then on up. The step:
// within 48 units, a jump up from here, and the rest a jump up from it
struct ZeStep { Vector at; float until = 0.0f; float jumpedAt = -1.0f; };
static ZeStep s_zeStep[MAX_CLIENTS + 1];
static bool ZeFindStep(CCSBot *me, const Vector &next, float nextFloor, Vector *step)
{
	float feet = me->GetFeetZ();
	Vector d = next - me->pev->origin;
	d.z = 0.0f;
	if (d.IsLengthLessThan(1.0f))
		return false;
	d = d.Normalize();
	for (float ang : { 0.0f, 30.0f, -30.0f, 60.0f, -60.0f, 90.0f, -90.0f, 120.0f, -120.0f })
	{
		float r = ang * float(M_PI / 180.0);
		Vector dir(d.x * cosf(r) - d.y * sinf(r), d.x * sinf(r) + d.y * cosf(r), 0.0f);
		for (float dist : { 24.0f, 36.0f, 48.0f })
		{
			Vector p = me->pev->origin + dir * dist;
			TraceResult tr;
			UTIL_TraceHull(Vector(p.x, p.y, feet + JumpCrouchHeight + 1.0f + 18.0f), Vector(p.x, p.y, feet - 8.0f + 18.0f), ignore_monsters,
				head_hull, me->edict(), &tr);
			if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
				continue;
			float fl = tr.vecEndPos.z - 18.0f;
			float lip = fl - feet;
			if (lip <= StepHeight + 2.0f || lip >= JumpCrouchHeight + 2.0f || nextFloor - fl >= JumpCrouchHeight + 2.0f)
				continue;
			// (room to stand on it - not the corner under the next rock up, where a jump only bumps back down)
			Vector up(p.x, p.y, fl + HalfHumanHeight + 1.0f);
			UTIL_TraceHull(up, up, ignore_monsters, human_hull, me->edict(), &tr);
			if (tr.fStartSolid || tr.fAllSolid)
				continue;
			// (clear to get over it: from here at its height plus a little, to it)
			Vector from(me->pev->origin.x, me->pev->origin.y, fl + 18.0f + 2.0f);
			UTIL_TraceHull(from, Vector(p.x, p.y, from.z), ignore_monsters, head_hull, me->edict(), &tr);
			if (tr.fStartSolid || tr.flFraction < 1.0f)
				continue;
			*step = Vector(p.x, p.y, fl);
			return true;
		}
	}
	return false;
}

// (the moves onto the step, from LsZeBoostDrive's hook: at it, a crouch-jump in reach of its edge, tucked in the air)
static bool ZeStepDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	int me = bot->entindex();
	ZeStep &st = s_zeStep[me];
	float now = gpGlobals->time;
	if (st.until <= now || !bot->IsAlive())
		return false;
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	float feet = bot->pev->origin.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	// (on it: done, the path's own following on from there)
	if (ground && Q_fabs(feet - st.at.z) < 6.0f)
	{
		st.until = 0.0f;
		return false;
	}
	Vector2D to = (st.at - bot->pev->origin).Make2D();
	float d = to.Length();
	Vector2D wish = d > 1.0f ? to * (1.0f / d) : Vector2D(0, 0);
	if (ground && d < 40.0f && now - st.jumpedAt > 0.6f)
	{
		*buttons |= IN_JUMP;
		*buttons &= ~IN_DUCK;
		st.jumpedAt = now;
	}
	else if (!ground && now - st.jumpedAt < 0.7f)
		*buttons |= IN_DUCK;
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	float wx = wish.x * 200.0f, wy = wish.y * 200.0f;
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
	return true;
}

static void ZeClimbJump(CCSBot *me)
{
	// (a jump onto something higher than a plain jump clears - over 40: tucked in the air, the crouch-jump; a 47-unit
	// crate on ze_safe_base4's way up was never got onto)
	int mi = me->entindex();
	if (mi >= 1 && mi <= MAX_CLIENTS && s_zeTuckUntil[mi] > 0.0f)
	{
		if (gpGlobals->time < s_zeTuckUntil[mi] && !(me->pev->flags & FL_ONGROUND))
			me->Crouch();
		else if (gpGlobals->time >= s_zeTuckUntil[mi] || (me->pev->flags & FL_ONGROUND))
		{
			if (gpGlobals->time >= s_zeTuckUntil[mi])
			{
				s_zeTuckUntil[mi] = 0.0f;
				me->StandUp();
			}
		}
	}
	if (!me->HasPath() || !(me->pev->flags & FL_ONGROUND) || me->IsOnLadder() || me->IsJumping())
		return;
	int i = me->LsPathIndex();
	if (i < 0 || i >= me->LsPathLength())
		return;
	Vector next = me->LsPathPos(i);
	Vector d = next - me->pev->origin;
	d.z = 0.0f;
	if (cv_bot_ls_trace.value > 1.0f && mi >= 1 && mi <= MAX_CLIENTS)
	{
		static float s_dbgAt[MAX_CLIENTS + 1];
		if (gpGlobals->time - s_dbgAt[mi] > 0.5f)
		{
			s_dbgAt[mi] = gpGlobals->time;
			CNavArea *na = me->LsPathArea(i);
			char note[128];
			Q_snprintf(note, sizeof(note), "ze climb: path %d/%d next %.0f %.0f %.0f area z %.0f d %.0f feet %.0f", i, me->LsPathLength(), next.x, next.y, next.z,
				na ? na->GetZ(&next) : 0.0f, d.Length(), me->GetFeetZ());
			me->LsTraceNote(note);
		}
	}
	if (d.IsLengthGreaterThan(80.0f) || d.IsLengthLessThan(8.0f))
		return;
	// (a gap only a crouched body gets through - under a rail onto ze_jurassicpark4's bridge, a link the flood found
	// crouched, its areas not marked crouch: humans stood at it): crouched through
	if (mi >= 1 && mi <= MAX_CLIENTS && LsZeSteps())
	{
		if (gpGlobals->time < s_zeLowUntil[mi])
		{
			me->Crouch();
			return;
		}
		Vector dir2 = d.Normalize();
		float feet0 = me->GetFeetZ();
		// (only on the level or going down: on the way up it's a step's face, jumped)
		CNavArea *na = me->LsPathArea(i);
		float nz = na ? na->GetZ(&next) : next.z;
		Vector a(me->pev->origin.x, me->pev->origin.y, feet0 + HalfHumanHeight + 1.0f), b = a + dir2 * 32.0f;
		TraceResult tr;
		if (nz - feet0 <= StepHeight)
			UTIL_TraceHull(a, b, ignore_monsters, human_hull, me->edict(), &tr);
		if (nz - feet0 <= StepHeight && !tr.fStartSolid && tr.flFraction < 1.0f)
		{
			Vector ac(a.x, a.y, feet0 + 18.0f + 1.0f), bc = ac + dir2 * 48.0f;
			UTIL_TraceHull(ac, bc, ignore_monsters, head_hull, me->edict(), &tr);
			if (!tr.fStartSolid && tr.flFraction >= 1.0f)
			{
				s_zeLowUntil[mi] = gpGlobals->time + 0.8f;
				me->Crouch();
				return;
			}
		}
	}
	float floor = ZeHullFloor(next, next.z);
	float rise = floor - me->GetFeetZ();
	if (rise > StepHeight + 2.0f && rise < JumpCrouchHeight + 2.0f)
	{
		// (from standing: a crouched body's jump doesn't clear a crate - ze_safe_base4's humans sat crouched at its
		// foot for 20 s, jumping)
		if (me->IsCrouching() || (me->pev->flags & FL_DUCKING))
			me->StandUp();
		me->Jump(MUST_JUMP);
		if (rise > 40.0f && mi >= 1 && mi <= MAX_CLIENTS && !(LsZeOff() & 2))
			s_zeTuckUntil[mi] = gpGlobals->time + 0.7f;
		return;
	}
	// (too high for a jump, a lower step beside the way, room to stand on it: onto it first - before any lip
	// straight ahead, which can be the corner under the next rock up)
	// (the path's point can sit at the lower floor's height on the higher one's edge: its floor read from higher up too,
	// a crouched hull from up to 132 over it)
	float highFloor = floor;
	CNavArea *nextArea = me->LsPathArea(i);
	float areaZ = nextArea ? nextArea->GetZ(&next) : next.z;
	if (LsZeSteps() && areaZ - me->GetFeetZ() >= JumpCrouchHeight + 2.0f)
		for (float over : { 132.0f, 100.0f, 70.0f })
		{
			TraceResult tr;
			UTIL_TraceHull(Vector(next.x, next.y, next.z + over + 18.0f), Vector(next.x, next.y, next.z - 40.0f + 18.0f), ignore_monsters, head_hull, me->edict(), &tr);
			if (tr.fStartSolid || tr.flFraction >= 1.0f)
				continue;
			if (Q_fabs(tr.vecEndPos.z - 18.0f - areaZ) < 24.0f)
				highFloor = Q_max(floor, tr.vecEndPos.z - 18.0f);
			break;
		}
	if (highFloor - me->GetFeetZ() >= JumpCrouchHeight + 2.0f && highFloor - me->GetFeetZ() <= 132.0f && LsZeSteps() && mi >= 1 && mi <= MAX_CLIENTS)
	{
		floor = highFloor;
		if (s_zeStep[mi].until > gpGlobals->time)
			return;
		Vector step;
		bool found = ZeFindStep(me, next, floor, &step);
		static float s_noteAt[MAX_CLIENTS + 1];
		if (cv_bot_ls_trace.value > 0.0f && gpGlobals->time - s_noteAt[mi] > 1.0f)
		{
			s_noteAt[mi] = gpGlobals->time;
			char note[128];
			Q_snprintf(note, sizeof(note), "ze step: rise %.0f to %.0f %.0f %.0f; %s %.0f %.0f %.0f", floor - me->GetFeetZ(), next.x, next.y, floor, found ? "step" : "none",
				found ? step.x : 0.0f, found ? step.y : 0.0f, found ? step.z : 0.0f);
			me->LsTraceNote(note);
		}
		if (found)
		{
			s_zeStep[mi].at = step;
			s_zeStep[mi].until = gpGlobals->time + 1.5f;
			me->LsWhy("ze: onto a step on the way up");
			return;
		}
	}
	// (or a lip on the way there - the rim of a raised bowl before the drop off it: ze_moon_palace_b3's humans stood
	// in its bowl at (2675 -1200), the way on a 32-unit rim and a 190-unit drop)
	Vector dir = d.Normalize();
	float feet = me->GetFeetZ();
	for (float ahead : { 20.0f, 36.0f })
	{
		Vector p = me->pev->origin + dir * ahead;
		TraceResult tr;
		// (a crouched body's hull, from just over a jump's height: a higher ledge right behind the step - stacked rocks -
		// doesn't start it in solid)
		bool low = LsZeSteps();
		float hh = low ? 18.0f : HalfHumanHeight;
		UTIL_TraceHull(Vector(p.x, p.y, feet + (low ? JumpCrouchHeight + 1.0f : 64.0f) + hh), Vector(p.x, p.y, feet - 40.0f + hh), ignore_monsters, low ? head_hull : human_hull,
			me->edict(), &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			continue;
		float lip = tr.vecEndPos.z - hh - feet;
		if (lip > StepHeight + 2.0f && lip < JumpCrouchHeight + 2.0f)
		{
			if (me->IsCrouching() || (me->pev->flags & FL_DUCKING))
				me->StandUp();
			me->Jump(MUST_JUMP);
			if (lip > 40.0f && mi >= 1 && mi <= MAX_CLIENTS && !(LsZeOff() & 2))
				s_zeTuckUntil[mi] = gpGlobals->time + 0.7f;
			return;
		}
	}
}

// (the zombies too: the same steps on their paths)
void LsZeClimbJump(CCSBot *me)
{
	if (s_zeOn && !(LsZeOff() & 1))
		ZeClimbJump(me);
}

// A floor that breaks when run over (a func_breakable "breakable by touch": it breaks when something touches it at a
// speed of 100 times its health or more) is crossed crouched - slow enough that it holds. ze_mario_tower_lg's bridge
// past the 2000-health wall, health 1: the humans ran on, it dropped them 700 units down to a dead end
// (the shared one: cs_bot_ls_stuck.cpp)
bool LsZeSoftCrouch(CCSBot *me)
{
	return s_zeOn && LsSoftCrouch(me);
}

static void ZeSoftFloor(CCSBot *me)
{
	if (!(LsZeOff() & 16777216))
		LsSoftFloorTick(me, "ze");
}

// (straight at the end's trigger off an arrived ride: no nav there - see the arrival in LsZeHumanTick's ride part)
static bool ZeEndStep(CCSBot *me)
{
	int mi = me->entindex();
	float now = gpGlobals->time;
	if (mi < 1 || mi > MAX_CLIENTS || now >= s_zeEndUntil[mi] || now < s_zeEndUntil[mi] - 7.0f)
		return false;
	// (nothing else moving it meanwhile: the walk to the end's switch over the nav went the other way, off the heli's
	// far end, onto the floor 500 below)
	if (me->HasPath())
		me->DestroyPath();
	Vector to = s_zeEndAt[mi];
	Vector look(to.x, to.y, me->GetEyePosition().z);
	me->SetLookAt("Loner-Strike: ze end trigger", &look, PRIORITY_HIGH, 0.5f);
	// (at a run: a walk's jump off the edge drops short of it - 115 a second fell 16 units shy of blackmesa's trigger)
	me->Run();
	me->LsMoveTowards(&to);
	// (at the edge, no floor ahead: jump, out over it)
	Vector d = to - me->pev->origin;
	d.z = 0.0f;
	if (d.IsLengthLessThan(12.0f) && !s_zeEndJump[mi])
	{
		s_zeEndUntil[mi] = now + 0.3f;	// (there: stand)
		return true;
	}
	if (s_zeEndJump[mi] && d.IsLengthGreaterThan(1.0f) && (me->pev->flags & FL_ONGROUND))
	{
		Vector ahead = me->pev->origin + d.Normalize() * 40.0f;
		TraceResult tr;
		UTIL_TraceLine(ahead, ahead - Vector(0, 0, 120.0f), ignore_monsters, me->edict(), &tr);
		if (tr.flFraction >= 1.0f)
			me->Jump(MUST_JUMP);
	}
	return true;
}

bool CCSBot::LsZeHumanTick()
{
	if (!s_zeOn)
		return false;
	ZeUpkeep();
	if (s_zeHurts.empty() && s_zeSw.empty())
		return false;
	ZeBreakFire(this);
	ZeSoftFloor(this);
	if (ZeEndStep(this))
		return true;
	if (!(LsZeOff() & 64))
		ZeClimbJump(this);
	float now = gpGlobals->time;
	if (now < m_lsZeThinkAt)
		return true;
	m_lsZeThinkAt = now + RANDOM_FLOAT(0.35f, 0.6f);
	ZeClipCheck(this);
	LsZeBoostTick();
	// (at a boost - the base holding, the climber going up: the moves are LsZeBoostDrive's)
	if (LsZeBoosting(this))
		return true;
	// (by the escape's ride, shooting at zombies a long way off - across a pit: the ride's called first. ze_dustwood_lb's
	// humans stood on its heli firing over the pit till the clock ran out)
	if (s_zeRide >= 0 && IsAttacking() && !IsOnLadder() && m_lsZeRodeFor != s_zeRoundAt && LsRidePhase(this) >= 1 && now - s_zeRideCalledAt > 60.0f)
	{
		float nearest = 1.0e9f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (UTIL_IsValidPlayer(p) && p->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE)
				nearest = Q_min(nearest, float((p->pev->origin - pev->origin).Length()));
		}
		Vector at = pev->origin;
		if (nearest > 700.0f && LsRideEntity(s_zeRide) && LsRideWaitSpot(this, &at) && (at - pev->origin).IsLengthLessThan(1000.0f))
			StopAttacking();
	}
	// (down a ladder with others still to come: the bottom held a few seconds, guns up it, while they climb down - a
	// zombie on a ladder is knocked off it; the ones queued at ze_armyescape_b10_v2's deck ladder were taken from behind)
	{
		static float s_ladAt[MAX_CLIENTS + 1], s_ladTop[MAX_CLIENTS + 1], s_holdUntil[MAX_CLIENTS + 1];
		static Vector s_ladPos[MAX_CLIENTS + 1];
		int li = entindex();
		if (li >= 1 && li <= MAX_CLIENTS)
		{
			if (now < s_ladAt[li])
				s_ladAt[li] = s_holdUntil[li] = 0.0f;	// (a new map)
			if (IsOnLadder())
			{
				if (now - s_ladAt[li] > 2.0f)
					s_ladTop[li] = pev->origin.z;
				s_ladTop[li] = Q_max(s_ladTop[li], float(pev->origin.z));
				s_ladAt[li] = now;
				s_ladPos[li] = pev->origin;
			}
			else if (now - s_ladAt[li] < 1.0f && s_ladTop[li] - pev->origin.z > 96.0f && s_holdUntil[li] < s_ladAt[li])
				s_holdUntil[li] = now + 8.0f;
			if (!IsOnLadder() && now < s_holdUntil[li] && LsFree() && !LsZpZombieClose(300.0f))
			{
				// (someone on it, or by its top, still coming)
				bool coming = false;
				for (int k = 1; k <= gpGlobals->maxClients && !coming; k++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(k);
					if (!UTIL_IsValidPlayer(p) || p == this || !p->IsAlive() || LsZpSide(k) != LS_ZP_HUMAN)
						continue;
					Vector d = p->pev->origin - s_ladPos[li];
					coming = d.Make2D().IsLengthLessThan(p->IsOnLadder() ? 120.0f : 300.0f) && p->pev->origin.z > pev->origin.z + 64.0f;
				}
				if (coming)
				{
					Vector out = pev->origin - s_ladPos[li];
					out.z = 0.0f;
					out = out.IsLengthGreaterThan(1.0f) ? out.Normalize() : Vector(1, 0, 0);
					Vector side(-out.y, out.x, 0.0f);
					Vector spot = LsZpOnMeshPublic(Vector(s_ladPos[li].x, s_ladPos[li].y, pev->origin.z) + out * 150.0f + side * (float(li % 3) - 1.0f) * 60.0f);
					if ((spot - pev->origin).IsLengthGreaterThan(60.0f))
						LsModeMove(spot, true);
					if (!IsAttacking())
					{
						Vector up(s_ladPos[li].x, s_ladPos[li].y, s_ladTop[li]);
						SetLookAt("Loner-Strike: ze holding the ladder's foot", &up, PRIORITY_MEDIUM, 0.6f);
					}
					LsWhy("ze: holding the ladder's foot for the others");
					return true;
				}
				s_holdUntil[li] = 0.0f;
			}
		}
	}
	if (IsOnLadder() || !LsFree())
		return true;
	int me = entindex();

	// a ladder on the way with another human on it or at its foot/top ahead of this one: one at a time - wait back from
	// it, gun on the way we came, instead of bunching on its top. ze_blackmesa_cave's humans queued round the one
	// invisible ladder down from the spawn and the first zombies took them there, a dozen in a round
	if (cv_bot_ls_ze_ladder_queue.value > 0.0f && HasPath())
	{
		const CNavLadder *lad = nullptr;
		Vector entry;
		for (int k = Q_max(1, LsPathIndex()); k < LsPathLength() && k <= LsPathIndex() + 3 && !lad; k++)
			if (LsPathLadder(k))
			{
				lad = LsPathLadder(k);
				entry = (LsPathLadder(k)->m_top - pev->origin).Length() < (LsPathLadder(k)->m_bottom - pev->origin).Length() ? lad->m_top : lad->m_bottom;
			}
		static float s_queueSince[MAX_CLIENTS + 1];
		bool busy = false;
		if (lad && (entry - pev->origin).Make2D().IsLengthLessThan(260.0f))
		{
			float myD = (entry - pev->origin).Make2D().Length();
			for (int i = 1; i <= gpGlobals->maxClients && !busy; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || p == this || !p->IsAlive() || LsZpSide(i) != LS_ZP_HUMAN)
					continue;
				Vector d = p->pev->origin - lad->m_bottom;
				bool onIt = p->IsOnLadder() && d.Make2D().IsLengthLessThan(64.0f);
				float hisD = (entry - p->pev->origin).Make2D().Length();
				busy = onIt || (hisD < 48.0f && hisD < myD && Q_fabs(p->pev->origin.z - pev->origin.z) < 60.0f);
			}
		}
		if (busy && me >= 1 && me <= MAX_CLIENTS)
		{
			if (m_lsZeHoldFor != 5)
			{
				m_lsZeHoldFor = 5;
				s_queueSince[me] = now;
				LsModeClearGoals(LS_GOAL_DEFEND, 0);
				// (spread out back from it, not in a clump one zombie takes three of: each its own spot, a step or two apart)
				Vector out = (pev->origin - entry);
				out.z = 0.0f;
				out = out.IsLengthGreaterThan(1.0f) ? out.Normalize() : Vector(1, 0, 0);
				Vector side(-out.y, out.x, 0.0f);
				Vector back = entry + out * (70.0f + float(me % 3) * 45.0f) + side * (float(me % 5) - 2.0f) * 40.0f;
				back.z = pev->origin.z;
				back = LsZpOnMeshPublic(back);
				LsModeSetGoal(LS_GOAL_DEFEND, back, 80.0f, 0, 85, 0.0f);
				LsWhy("ze: waiting my turn at the ladder");
			}
			if (now - s_queueSince[me] < 12.0f)
			{
				// (gun back the way we came)
				Vector look = pev->origin + (pev->origin - entry).Normalize() * 300.0f;
				look.z = pev->origin.z + HalfHumanHeight;
				if (!IsAttacking())
					SetLookAt("Loner-Strike: ze ladder queue", &look, PRIORITY_MEDIUM, 0.6f);
				return true;
			}
		}
		if (m_lsZeHoldFor == 5 && (!busy || now - s_queueSince[me] >= 12.0f))
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZeHoldFor = 0;
		}
	}

	// holding, or waiting on a ride: fire on the zombie the others fire on
	if (m_lsZeHoldFor != 0 || LsRidePhase(this) != 0)
	{
		CBasePlayer *pFoe = ZeFocus();
		if (pFoe && IsVisible(&pFoe->pev->origin, false))
			LsApiFocus(this, pFoe, 1.0f);
	}

	// the escape's a ride: to where it starts, on, and stay on (the ride's own moves do the rest)
	Vector rideAt;
	bool riding = false;
	// (got there - the ride stood still at the far end: off, on foot again for the rest, the end's switch)
	if (s_zeRide >= 0 && LsRideArrived(this))
	{
		m_lsZeRodeFor = s_zeRoundAt;
		// (and the end's own trigger a step or a jump off it, where no nav goes - ze_blackmesa_cave's heli stops 50 units
		// short of the trigger that ends the round, over a drop: off the edge into it, straight)
		// (one does it - the nearest; the rest move to the part of the ride the end's hurt spares: ze_blackmesa_cave's kill
		// box has a hole where the heli stops, its east end still in the box - a jumper and two riders at that end died)
		static float s_endClaimAt = -100.0f;
		bool jumping = false;
		if (cv_bot_ls_ze_end_step.value > 0.0f && me >= 1 && me <= MAX_CLIENTS && (now - s_endClaimAt > 10.0f || now < s_endClaimAt))
			for (auto &sw : s_zeSw)
			{
				CBaseEntity *pSw = sw.ent;
				if (!sw.end || sw.kind != ZE_SW_WALK || !pSw)
					continue;
				Vector c = (pSw->pev->absmin + pSw->pev->absmax) * 0.5f;
				if ((c - pev->origin).Make2D().IsLengthLessThan(500.0f) && Q_fabs(c.z - pev->origin.z) < 200.0f)
				{
					// (through it and on, 120 past its middle: turning back over it dropped the jumper short, onto the hurt's
					// floor below)
					Vector d = c - pev->origin;
					d.z = 0.0f;
					Vector over = c + (d.IsLengthGreaterThan(1.0f) ? d.Normalize() * 120.0f : Vector(0, 0, 0));
					over.z = c.z;
					s_zeEndAt[me] = over;
					s_zeEndUntil[me] = now + 6.0f;
					s_zeEndJump[me] = true;
					s_endClaimAt = now;
					jumping = true;
					DestroyPath();
					LsWhy("ze: off the ride into the end's trigger");
					break;
				}
			}
		CBaseEntity *pRideEnt = LsRideEntity(s_zeRide);
		if (!jumping && cv_bot_ls_ze_end_step.value > 0.0f && me >= 1 && me <= MAX_CLIENTS && pRideEnt && !s_zeHurts.empty())
		{
			// (the nearest spot on the ride, at our height, a body's width clear of every end hurt)
			const Vector &lo = pRideEnt->pev->absmin, &hi = pRideEnt->pev->absmax;
			float best = 1.0e9f;
			Vector bestAt;
			bool hurtHere = false;
			for (auto &h : s_zeHurts)
			{
				CBaseEntity *pH = h.ent;
				hurtHere = hurtHere || (pH && ZeInBrush(pH, pev->origin));
			}
			if (hurtHere)
				for (float x = lo.x + 16.0f; x <= hi.x - 16.0f; x += 24.0f)
					for (float y = lo.y + 16.0f; y <= hi.y - 16.0f; y += 24.0f)
					{
						Vector p(x, y, pev->origin.z);
						bool clear = true;
						for (auto &h : s_zeHurts)
						{
							CBaseEntity *pH = h.ent;
							if (!pH)
								continue;
							for (float ox : { -20.0f, 20.0f })
								for (float oy : { -20.0f, 20.0f })
									clear = clear && !ZeInBrush(pH, p + Vector(ox, oy, 0));
						}
						float dd = (p - pev->origin).Length2D();
						if (clear && dd < best)
						{
							best = dd;
							bestAt = p;
						}
					}
			if (hurtHere && best < 1.0e8f)
			{
				s_zeEndAt[me] = bestAt;
				s_zeEndUntil[me] = now + 8.0f;
				s_zeEndJump[me] = false;
				DestroyPath();
				LsWhy("ze: to the part of the ride the end spares");
			}
		}
	}
	// (the ride that's the escape stands still till a button sets it going, a while after - blackmesa's heli 40 s,
	// moon_palace's train 22.5 s: pressed once the humans are near enough to be on it by then, by the one nearest
	// the button - off the ride a moment if it's on, back on in the time the button gives)
	if (s_zeRide >= 0 && m_lsZeRodeFor != s_zeRoundAt)
	{
		int si = -1;
		CBaseEntity *pRide = LsRideEntity(s_zeRide);
		if (pRide && !FStringNull(pRide->pev->targetname) && pRide->pev->velocity.IsLengthLessThan(8.0f) && now - s_zeRideCalledAt > 60.0f)
			for (size_t i = 0; i < s_zeSw.size() && si < 0; i++)
				if (s_zeSw[i].ent && ZeReaches(s_zeSw[i], pRide->pev->targetname))
					si = int(i);
		// (pressed: it's going - not again; a switch only given up on for now isn't pressed)
		bool pressed = false;
		if (si >= 0)
		{
			CBaseEntity *pSw = s_zeSw[si].ent;
			if (s_zeSw[si].kind == ZE_SW_WALK)
				pressed = pSw->pev->nextthink > now;
			else if (s_zeSw[si].kind == ZE_SW_SHOOT)
				pressed = pSw->pev->solid == SOLID_NOT || pSw->pev->health <= 0.0f;
			else
				pressed = static_cast<CBaseToggle *>(pSw)->m_toggle_state != TS_AT_BOTTOM;
		}
		if (pressed)
		{
			// (a new call: when it was made, for who can still make it on)
			if (now - s_zeRideCalledAt > 3.0f || now < s_zeRideCalledAt)
				s_zeCallStart = now;
			s_zeRideCalledAt = now;
			// (and done pressing: the goal to use it ran its 20 s, its presser stood there and the ride went without it)
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!UTIL_IsValidPlayer(p) || !p->IsBot())
					continue;
				CCSBot *pB = static_cast<CCSBot *>(p);
				pB->LsModeClearGoals(LS_GOAL_USE, s_zeSw[si].ent->entindex());
				if (pB->m_lsZePressSi == si)
					pB->m_lsZePressSi = -1;
			}
			// (it's going: back for it at once - the one who pressed it sat out the rest of its 8 s off the ride, then
			// ran the 824 units back to ze_moon_palace_b3's train and got there as it went, twice)
			if (!(LsZeOff() & 8192))
			{
				LsRideBack(this);
				if (m_lsZeHoldFor == 3 || m_lsZeHoldFor == 4)
				{
					LsModeClearGoals(LS_GOAL_DEFEND, 0);
					m_lsZeHoldFor = 0;
				}
				m_lsZeWaitAgainAt = now + 60.0f;
			}
		}
		// (one goes and presses it; the rest cover where they are. Once on its way it sees it through - 25 s - though the count
		// by the ride shifts as people move: on ze_dustwood_lb the one sent turned back half way, twice, and the heli never went)
		else if (si >= 0 && cv_bot_ls_ze_commit.value > 0.0f
			&& ((s_zePresser == entindex() && s_zePresserSi == si && m_lsZeTaskKind == 1 && now < m_lsZeTaskUntil + 0.5f && now - m_lsZeTaskSince < 25.0f)
				|| ZeRideGoTime(si, pRide)))
		{
			if (ZePresser(si) == entindex())
			{
				if (m_lsZeTaskKind != 1 || now > m_lsZeTaskUntil + 0.5f)
					m_lsZeTaskSince = now;
				CBaseEntity *pOn = pev->groundentity ? CBaseEntity::Instance(pev->groundentity) : nullptr;
				bool moving = pOn && pOn->pev->velocity.IsLengthGreaterThan(20.0f);
				m_lsZeTaskKind = 1;
				m_lsZeTaskAt = ZeSwitchAt(s_zeSw[si]);
				m_lsZeTaskUntil = now + 1.5f;
				if (LsRidePhase(this) >= 1 && !moving)
					LsRideLeave(this, 25.0f);
				if (LsRidePhase(this) == 0 && LsZePress(si))
					return true;
			}
		}
		else if (si >= 0 && ZeRideGoTime(si, pRide))
		{
			Vector at = ZeSwitchAt(s_zeSw[si]);
			Vector pad;
			// (or one that takes its time to go once called: there's time to get back to it)
			bool far = LsRidePad(s_zeRide, s_zeRideBoard, &pad) || ZeStarterDelay(s_zeSw[si], pRide->pev->targetname) >= 15.0f;
			// (not off something moving)
			CBaseEntity *pOn = pev->groundentity ? CBaseEntity::Instance(pev->groundentity) : nullptr;
			bool moving = pOn && pOn->pev->velocity.IsLengthGreaterThan(20.0f);
			if (LsRidePhase(this) >= 1 && !moving && (at - pev->origin).IsLengthLessThan(far ? 1400.0f : 700.0f) && !ZeSomeoneCloser(this, at, (at - pev->origin).Length()))
				LsRideLeave(this, far ? 25.0f : 8.0f);
			if (LsRidePhase(this) == 0 && LsZePress(si))
				return true;
		}
	}
	// (called: everyone who can still make it on before it goes gets on, fighting on the way only what's at knife range)
	if (s_zeRide >= 0 && m_lsZeRodeFor != s_zeRoundAt && cv_bot_ls_ze_commit.value > 0.0f && LsZeRideCalled(s_zeRide) && s_zeCallStart >= s_zeRoundAt)
	{
		CBaseEntity *pRide = LsRideEntity(s_zeRide);
		float delay = 0.0f;
		for (size_t i = 0; pRide && !FStringNull(pRide->pev->targetname) && i < s_zeSw.size(); i++)
			if (s_zeSw[i].ent && ZeReaches(s_zeSw[i], pRide->pev->targetname))
				delay = Q_max(delay, ZeStarterDelay(s_zeSw[i], pRide->pev->targetname));
		float leftT = delay - (now - s_zeCallStart);
		if (pRide && leftT > -2.0f)
		{
			Vector board = (pRide->pev->absmin + pRide->pev->absmax) * 0.5f;
			board.z = pRide->pev->absmax.z + HalfHumanHeight;
			LsRidePad(s_zeRide, s_zeRideBoard, &board);
			ZeLeftEnsure(board);
			float l = ZeLeft(pev->origin);
			if (l >= 0.0f && l / 240.0f < leftT + 3.0f)
			{
				if (m_lsZeTaskKind != 2 || now > m_lsZeTaskUntil + 0.5f)
					m_lsZeTaskSince = now;
				m_lsZeTaskKind = 2;
				m_lsZeTaskAt = board;
				m_lsZeTaskUntil = now + 1.5f;
			}
		}
	}
	if (s_zeRide >= 0 && m_lsZeRodeFor != s_zeRoundAt && LsRideJoin(this, s_zeRide, s_zeRideBoard))
	{
		if (LsRidePhase(this) != 1)
			return true;
		riding = LsRideWaitSpot(this, &rideAt);
	}

	// at the escape: hold it, inside
	if (!riding && s_zeHaveZone && ZeInZone(pev->origin))
	{
		// the end's own switch in reach and the others near: it goes off
		if (!s_zeEnd)
			for (size_t i = 0; i < s_zeSw.size(); i++)
			{
				if (!s_zeSw[i].end || !ZeReady(s_zeSw[i]) || !LsZeEndTime(int(i)))
					continue;
				// (shut in behind a door another switch opens - ze_armyescape_b10_v2's nuke room, opened a minute after the last
				// stand's button: that one first, then the end's when it's open)
				int opener = -1;
				bool shut = false;
				Vector at = ZeSwitchAt(s_zeSw[i]);
				const char *doors[] = { "func_door", "func_door_rotating" };
				for (const char *cls : doors)
					for (CBaseEntity *pD = nullptr; (pD = UTIL_FindEntityByClassname(pD, cls)) != nullptr && opener < 0;)
					{
						if (FStringNull(pD->pev->targetname) || (Vector(clamp(at.x, pD->pev->absmin.x, pD->pev->absmax.x), clamp(at.y, pD->pev->absmin.y, pD->pev->absmax.y), at.z) - at).Make2D().IsLengthGreaterThan(260.0f)
							|| static_cast<CBaseToggle *>(pD)->m_toggle_state != TS_AT_BOTTOM)
							continue;
						shut = true;
						opener = ZeOpener(pD, pev->origin);
					}
				if (shut && opener < 0)
					continue;	// (called already: it opens in its time)
				if (LsZePress(opener >= 0 ? opener : int(i)))
					return true;
			}
		if (m_lsZeHoldFor != 2)
		{
			m_lsZeHoldFor = 2;
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			LsModeSetGoal(LS_GOAL_DEFEND, s_zeAt, Q_max(120.0f, Q_min(s_zeRadius, 300.0f)), 0, 85, 0.0f);
			LsWhy("ze: holding the escape");
		}
		return true;
	}

	// on its way to a press: kept to (going back to the run each think and to the switch the next had it
	// turning on the spot - ze_glacial_facility's humans by the trigger that opens its first door)
	if (m_lsZePressSi >= 0 && m_lsZePressSi < int(s_zeSw.size()) && now < m_lsZePressUntil && ZeReady(s_zeSw[m_lsZePressSi])
		&& (!s_zeSw[m_lsZePressSi].end || LsZeEndTime(m_lsZePressSi)) && LsZePress(m_lsZePressSi))
		return true;
	m_lsZePressSi = -1;

	// the way shut behind the team: once every human is past it, the one by its switch presses it
	if (!s_zeEnd && !riding && s_zeHaveZone && cv_bot_ls_ze_shut.value > 0.0f && LsZeShutBehind())
		return true;

	// the end's switch on the way, the others near enough: pressed
	if (!s_zeEnd && !riding)
		for (size_t i = 0; i < s_zeSw.size(); i++)
			if (s_zeSw[i].end && ZeReady(s_zeSw[i]) && LsZeEndTime(int(i)) && LsZePress(int(i)))
				return true;

	Vector goal = riding ? rideAt : s_zeHaveZone ? s_zeAt : pev->origin;
	// (the ride's stop a long way off: the way there is a run like any other - kept to in fights, the pack
	// waiting for itself and covering itself on the way)
	bool runs = !riding || (rideAt - pev->origin).IsLengthGreaterThan(1200.0f);
	if (!s_zeHaveZone && !riding)
	{
		// (no escape read: the end's switch is the goal)
		for (auto &sw : s_zeSw)
			if (sw.end && ZeReady(sw))
			{
				goal = LsZpOnMeshPublic(ZeSwitchAt(sw));
				break;
			}
	}
	if ((goal - pev->origin).IsLengthLessThan(100.0f))
		return true;
	// (on the run: kept to in a fight too, LsZeRunWhileFighting - cleared by a hold below)
	if (runs)
	{
		m_lsZeRunGoal = goal;
		m_lsZeRunUntil = now + 1.5f;
	}
	// (a queue at a climb - a jump-high step, another human on it ahead: not stood behind in single file but turned
	// round, covering the climbers a few seconds, then up in turn. ze_safe_base4's humans queued for its crate climb
	// and were caught there)
	// (off: tried on ze_safe_base4, the humans stood longer at the climb and were caught more there - 21 of the
	// infections at it against 12-16 without)
	if (false && runs && m_lsZeHoldFor == 0 && HasPath() && pev->velocity.Make2D().IsLengthLessThan(40.0f) && now >= m_lsZeCoverAgainAt)
	{
		int i = m_pathIndex;
		if (i >= 0 && i < m_pathLength)
		{
			Vector next = m_path[i].pos;
			float rise = next.z - GetFeetZ();
			bool climb = rise > StepHeight + 2.0f && (next - pev->origin).Make2D().IsLengthLessThan(160.0f);
			bool blocked = false;
			for (int k = 1; k <= gpGlobals->maxClients && climb && !blocked; k++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(k);
				if (p == this || !UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(k) != LS_ZP_HUMAN)
					continue;
				blocked = (p->pev->origin - pev->origin).IsLengthLessThan(80.0f) && (next - p->pev->origin).Length() < (next - pev->origin).Length();
			}
			if (climb && blocked)
			{
				m_lsZeHoldFor = 4;
				m_lsZeCoverUntil = now + RANDOM_FLOAT(2.5f, 4.0f);
				m_lsZeRunUntil = 0.0f;
				LsModeClearGoals(LS_GOAL_DEFEND, 0);
				LsModeSetGoal(LS_GOAL_DEFEND, pev->origin, 100.0f, 0, 85, 0.0f);
				LsWhy("ze: covering the climbers");
				return true;
			}
		}
	}
	// (the back of the pack covers the rest, LsZeCover)
	// (not on a beam: the others are behind it)
	bool onBeam = m_lastKnownArea && (m_lastKnownArea->GetAttributes() & NAV_PRECISE);
	if (runs && !onBeam && LsZeCover(goal))
		return true;
	// (the pack: one far ahead of the others, with no zombie on it, waits for them - a few seconds at a time - so the
	// guns are together when the zombies come; it goes on as soon as they're up or a zombie comes. Half the humans
	// caught were caught alone)
	if (runs)
	{
		// (by the walk left to the goal, not the straight line; and only the others not hopelessly far back - stuck
		// at a boost or behind a teleport they haven't found: ze_moon_palace_b3's humans across its portal waited on
		// the rest at the spawn hall's ledges till the clock ran out)
		ZeLeftEnsure(goal);
		std::vector<float> ds;
		float mineLeft = ZeLeftOf(pev->origin);
		float mine = mineLeft >= 0.0f ? mineLeft : (goal - pev->origin).Length();
		bool zombieNear = false;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!UTIL_IsValidPlayer(p) || !p->IsAlive())
				continue;
			if (LsZpSide(i) == LS_ZP_HUMAN)
			{
				float l = mineLeft >= 0.0f ? ZeLeftOf(p->pev->origin) : (goal - p->pev->origin).Length();
				if (l >= 0.0f && l - mine < 3000.0f)
					ds.push_back(l);
			}
			else if (LsZpSide(i) == LS_ZP_ZOMBIE && (p->pev->origin - pev->origin).IsLengthLessThan(900.0f * Q_max(1.0f, ZeZombieSpeed() / 250.0f)))
				zombieNear = true;	// (further the faster they are: at 320 one 1150 off is on it in under four seconds)
		}
		bool ahead = false;
		float leftTime = CSGameRules() ? CSGameRules()->GetRoundRemainingTime() : 999.0f;
		if (ds.size() >= 3 && leftTime > 150.0f)
		{
			std::sort(ds.begin(), ds.end());
			ahead = mine < ds[ds.size() / 2] - 700.0f;
		}
		// (and a round's waiting has an end: 45 s in all, then it goes on whoever's behind - ze_moon_palace_b3's front
		// human waited three minutes 1,900 units from the train for the others stuck at the spawn hall's ledges, got to
		// it as the clock ran out)
		static float s_waited[MAX_CLIENTS + 1], s_waitedRound[MAX_CLIENTS + 1], s_waitTick[MAX_CLIENTS + 1];
		int wi = entindex();
		bool waitLeft = true;
		if (wi >= 1 && wi <= MAX_CLIENTS && !(LsZeOff() & 4096))
		{
			if (s_waitedRound[wi] != s_zeRoundAt)
			{
				s_waitedRound[wi] = s_zeRoundAt;
				s_waited[wi] = 0.0f;
			}
			if (m_lsZeHoldFor == 3 && s_waitTick[wi] > 0.0f && now > s_waitTick[wi])
				s_waited[wi] += Q_min(1.0f, now - s_waitTick[wi]);
			s_waitTick[wi] = now;
			waitLeft = s_waited[wi] < 45.0f;
		}
		if (ahead && waitLeft && !onBeam && !zombieNear && !IsAttacking() && (m_lsZeHoldFor == 3 || now >= m_lsZeWaitAgainAt))
		{
			if (m_lsZeHoldFor != 3)
			{
				m_lsZeHoldFor = 3;
				m_lsZeWaitUntil = now + RANDOM_FLOAT(4.0f, 7.0f);
				LsModeClearGoals(LS_GOAL_DEFEND, 0);
				LsModeSetGoal(LS_GOAL_DEFEND, pev->origin, 120.0f, 0, 85, 0.0f);
				LsWhy("ze: waiting for the others");
			}
			if (now < m_lsZeWaitUntil)
				return true;
		}
		if (m_lsZeHoldFor == 3)
		{
			// (up with it, a zombie on the way, or waited long enough: on - and not straight back to waiting)
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZeHoldFor = 0;
			m_lsZeWaitAgainAt = now + 6.0f;
			m_lsZeRepathAt = now;
		}
	}
	if (!LsModeHeadedTo(goal) || now >= m_lsZeRepathAt)
	{
		m_lsZeRepathAt = now + RANDOM_FLOAT(4.0f, 7.0f);
		if (m_lsZeHoldFor != 0)
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZeHoldFor = 0;
		}
		if (LsModeMove(goal, true))
			LsWhy("ze: running for the escape");
	}

	// something shut across the way: open it if a press does, else hold short of it
	Vector hold;
	CBaseEntity *pGate = LsZeGateAhead(900.0f, RANDOM_FLOAT(140.0f, 320.0f), &hold);
	// (a ride across the way isn't a gate: its button isn't one to press to get by it - ze_dustwood_lb's heli, called by the
	// first one over the pit, left empty)
	// (a train that's a door - ze_armyescape's are all func_trains - is one)
	if (pGate && s_zeRide >= 0 && pGate == LsRideEntity(s_zeRide))
		pGate = nullptr;
	if (pGate)
	{
		// (a breakable standing across the way - a barricade, boards, a pane: not a slab, a glass floor or roof the path
		// (wider than tall is a slab only when it's low: a body-high wall in an odd-shaped brush entity is a gate - ze_mario_tower_lg's
		// 2000-health wall at (-1150 3400), 1056 x 624 x 320 across, held its humans till the clock ran out)
		// runs over or under; nor one only the map breaks)
		Vector gs = pGate->pev->absmax - pGate->pev->absmin;
		if (FClassnameIs(pGate->pev, "func_breakable") && pGate->pev->takedamage != DAMAGE_NO && pGate->pev->health < 3000.0f
			&& !(pGate->pev->spawnflags & SF_BREAK_TRIGGER_ONLY) && (Q_min(gs.x, gs.y) <= gs.z || (gs.z >= 72.0f && !(LsZeOff() & 1048576))))
		{
			Vector at = ZeBreakAimFor(this, pGate);
			bool unsafe = s_zeAimUnsafe;
			ZeBreakSeen(pGate);
			// (a big one is shot at while the nearest zombie is still a way off - fighting at it, nobody broke it)
			bool fightNear = IsAttacking();
			if (fightNear && pGate->pev->health >= 500.0f && !(LsZeOff() & 4194304))
			{
				CBasePlayer *pFoe = GetEnemy();
				fightNear = pFoe && pFoe->IsAlive() && (pFoe->pev->origin - pev->origin).IsLengthLessThan(450.0f);
				if (!fightNear)
					StopAttacking();
			}
			if (ZeSeesBrush(this, pGate, at) && !fightNear)
			{
				SetLookAt("Loner-Strike: ze shoot it", &at, PRIORITY_HIGH, 0.6f);
				if (ZeFacing(this, at, 8.0f) && !unsafe && ZeCarefulShot(this))
				{
					if (IsUsingKnife() || IsUsingGrenade())
						EquipBestWeapon(MUST_EQUIP);
					PrimaryAttack();
				}
				LsWhy(unsafe ? "ze: not shooting, a fragile floor behind it" : "ze: shooting the way open");
			}
			else if (!IsAttacking() && !(LsZeOff() & 262144))
			{
				// (not in sight from here - round a wall's corner beside it: closer, to where it's seen. ze_mario_tower_lg's
				// brick between two walls: the humans held short of it behind the wall, out of sight, and nobody shot)
				Vector near;
				CBaseEntity *pG2 = LsZeGateAhead(900.0f, 40.0f, &near);
				if (pG2 == pGate && LsModeMove(near, true))
					LsWhy("ze: closer, to see the way's barricade");
			}
			if (cv_bot_ls_trace.value > 1.0f)
			{
				char note[160];
				CBasePlayerWeapon *pW = static_cast<CBasePlayerWeapon *>(static_cast<CBasePlayerItem *>(m_pActiveItem));
				int clip = pW ? pW->m_iClip : -1, res = (pW && pW->m_iPrimaryAmmoType > 0) ? m_rgAmmo[pW->m_iPrimaryAmmoType] : -1;
				Q_snprintf(note, sizeof(note), "ze shoot gate %d health %.0f sees %d at %.0f %.0f %.0f ammo %d/%d face %d", pGate->entindex(), pGate->pev->health, int(ZeSeesBrush(this, pGate, at)), at.x, at.y, at.z,
					clip, res, int(ZeFacing(this, at, 8.0f)));
				LsTraceNote(note);
			}
			return true;
		}
		int si = ZeOpener(pGate, pev->origin);
		if (si >= 0 && LsZePress(si))
			return true;
		// (a door a trigger at it opens - walked into on the way, again and again as it shuts: no holding
		// back from it, only out of the doorway till it opens - ze_glacial_facility's humans held 300 units
		// back, the door shut again before they got there)
		// (ready or waiting to be again: a toggled door in a doorway trigger flips each time it's walked into)
		if (si < 0)
			for (size_t k = 0; k < s_zeSw.size(); k++)
			{
				CBaseEntity *pSw = s_zeSw[k].ent;
				if (pSw && s_zeSw[k].kind == ZE_SW_WALK && !s_zeSw[k].end && pSw->pev->solid != SOLID_NOT && ZeReaches(s_zeSw[k], pGate->pev->targetname)
					&& (ZeSwitchAt(s_zeSw[k]) - (pGate->pev->absmin + pGate->pev->absmax) * 0.5f).IsLengthLessThan(200.0f))
				{
					si = int(k);
					break;
				}
			}
		if (si >= 0 && s_zeSw[si].kind == ZE_SW_WALK && (ZeSwitchAt(s_zeSw[si]) - (pGate->pev->absmin + pGate->pev->absmax) * 0.5f).IsLengthLessThan(200.0f))
		{
			Vector at = ZeSwitchAt(s_zeSw[si]);
			if ((pev->origin - at).IsLengthGreaterThan(90.0f))
				LsModeMove(LsZpOnMeshPublic(at), true);
			m_lsZeRepathAt = now + 1.0f;
			return true;
		}
		// (a hold: short of it, back the way it came, till it opens - one spot for all of them at that gate, the guns
		// together, faced back the way the zombies come. Waiting strung out along the wall, ze_safe_base4's humans
		// were taken one by one)
		m_lsZeRunUntil = 0.0f;
		{
			int gi = pGate->entindex();
			if (gi > 0 && gi < 2048)
			{
				static Vector s_gateHold[2048];
				static float s_gateHoldAt[2048];
				if (now - s_gateHoldAt[gi] < 30.0f && now >= s_gateHoldAt[gi] && (s_gateHold[gi] - hold).IsLengthLessThan(700.0f))
					hold = s_gateHold[gi];
				else
					s_gateHold[gi] = hold;
				s_gateHoldAt[gi] = now;
			}
		}
		if (m_lsZeHoldFor != 1 || (m_lsZeHoldAt - hold).IsLengthGreaterThan(200.0f))
		{
			m_lsZeHoldFor = 1;
			m_lsZeHoldAt = hold;
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			LsModeSetGoal(LS_GOAL_DEFEND, LsZpOnMeshPublic(hold), 140.0f, 0, 85, 0.0f);
			LsWhy("ze: holding, the way's shut");
		}
		if (!IsAttacking())
		{
			Vector gateMid = (pGate->pev->absmin + pGate->pev->absmax) * 0.5f;
			Vector away = pev->origin - gateMid;
			away.z = 0.0f;
			if (away.IsLengthGreaterThan(1.0f))
			{
				Vector look = pev->origin + away.Normalize() * 500.0f + Vector(0, 0, 36.0f);
				SetLookAt("Loner-Strike: ze watching the way back", &look, PRIORITY_LOW, 1.0f);
			}
		}
		m_lsZeRepathAt = now + 1.5f;	// (looked at again soon: it may be open)
		return true;
	}
	if (m_lsZeHoldFor == 1)
	{
		LsModeClearGoals(LS_GOAL_DEFEND, 0);
		m_lsZeHoldFor = 0;
		LsModeMove(goal, true);
		LsWhy("ze: the way's open, on");
	}
	(void)me;
	return true;
}

// ---- the pack on a long run ---------------------------------------------------------------------
// How far each nav area is from the run's goal, walking (the nav's links taken backward from the goal): who of the
// humans is at the back, and which zombies are coming up behind them rather than waiting ahead
static std::vector<CNavArea *> s_zeLeftAll;
static std::vector<float> s_zeLeft;
static Vector s_zeLeftFor;
static int s_zeLeftNav = -1;
// (the links into each area, kept for the nav and its links as they are: a ride's links add connections after the
// load, so the count of them is part of the key. Each walk used to build it again, with its heap allocations. STAB BR-10)
static std::vector<std::vector<int>> s_zeInto;
static int s_zeIntoNav = -1;
static size_t s_zeIntoLinks = 0;

static size_t ZeLinkCount()
{
	size_t c = 0;
	for (CNavArea *a : TheNavAreaList)
	{
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			c += a->GetAdjacentCount((NavDirType)dir);
		c += a->GetLadderList(LADDER_UP)->size() * 8 + a->GetLadderList(LADDER_DOWN)->size();
	}
	return c;
}

static void ZeLeftBuild(const Vector &goal)
{
	s_zeLeftFor = goal;
	s_zeLeftNav = g_lsNavLoads;
	size_t links = ZeLinkCount();
	bool fresh = s_zeIntoNav != g_lsNavLoads || s_zeIntoLinks != links || s_zeLeftAll.size() != TheNavAreaList.size();
	if (fresh)
	{
		s_zeLeftAll.assign(TheNavAreaList.begin(), TheNavAreaList.end());
		std::sort(s_zeLeftAll.begin(), s_zeLeftAll.end());
	}
	size_t n = s_zeLeftAll.size();
	s_zeLeft.assign(n, -1.0f);
	Vector g = goal;
	CNavArea *pGoal = TheNavAreaGrid.GetNearestNavArea(&g);
	if (!n || !pGoal)
		return;
	auto idx = [&](CNavArea *a) -> int {
		auto it = std::lower_bound(s_zeLeftAll.begin(), s_zeLeftAll.end(), a);
		return (a && it != s_zeLeftAll.end() && *it == a) ? int(it - s_zeLeftAll.begin()) : -1;
	};
	std::vector<std::vector<int>> &into = s_zeInto;
	if (fresh)
	{
	s_zeIntoNav = g_lsNavLoads;
	s_zeIntoLinks = links;
	into.assign(n, std::vector<int>());
	for (size_t i = 0; i < n; i++)
	{
		CNavArea *a = s_zeLeftAll[i];
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < a->GetAdjacentCount((NavDirType)dir); k++)
			{
				int j = idx(a->GetAdjacentArea((NavDirType)dir, k));
				if (j >= 0)
					into[j].push_back(int(i));
			}
		const NavLadderList *up = a->GetLadderList(LADDER_UP);
		for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
		{
			CNavArea *tops[4] = { (*it)->m_topForwardArea, (*it)->m_topLeftArea, (*it)->m_topRightArea, (*it)->m_topBehindArea };
			for (CNavArea *t : tops)
			{
				int j = idx(t);
				if (j >= 0)
					into[j].push_back(int(i));
			}
		}
		const NavLadderList *down = a->GetLadderList(LADDER_DOWN);
		for (NavLadderList::const_iterator it = down->begin(); it != down->end(); it++)
		{
			int j = idx((*it)->m_bottomArea);
			if (j >= 0)
				into[j].push_back(int(i));
		}
	}
	}
	typedef std::pair<float, int> QE;
	std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
	int gi = idx(pGoal);
	if (gi < 0)
		return;
	s_zeLeft[gi] = 0.0f;
	q.push(QE(0.0f, gi));
	while (!q.empty())
	{
		QE e = q.top();
		q.pop();
		if (e.first > s_zeLeft[e.second])
			continue;
		const Vector *c = s_zeLeftAll[e.second]->GetCenter();
		for (int j : into[e.second])
		{
			float d = e.first + (*s_zeLeftAll[j]->GetCenter() - *c).Length();
			if (s_zeLeft[j] < 0.0f || d < s_zeLeft[j])
			{
				s_zeLeft[j] = d;
				q.push(QE(d, j));
			}
		}
	}
}

// how far it is from there to the goal, walking (-1: not known - off the nav, or no way from there)
static float ZeLeft(const Vector &pos)
{
	Vector at = pos;
	CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&at);
	auto it = std::lower_bound(s_zeLeftAll.begin(), s_zeLeftAll.end(), a);
	if (!a || it == s_zeLeftAll.end() || *it != a)
		return -1.0f;
	return s_zeLeft[it - s_zeLeftAll.begin()];
}

float ZeLeftAt(const Vector &pos, int *area)
{
	Vector at = pos;
	CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&at);
	*area = a ? int(a->GetID()) : -1;
	return ZeLeft(pos);
}

void LsZePackReport()
{
	int known = 0;
	for (float f : s_zeLeft)
		known += f >= 0.0f;
	Vector g = s_zeLeftFor;
	CNavArea *pGoal = TheNavAreaGrid.GetNearestNavArea(&g);
	if (s_zeRide >= 0)
	{
		CBaseEntity *pRide = LsRideEntity(s_zeRide);
		for (size_t i = 0; pRide && i < s_zeSw.size(); i++)
			if (s_zeSw[i].ent && !FStringNull(pRide->pev->targetname) && ZeReaches(s_zeSw[i], pRide->pev->targetname))
				CONSOLE_ECHO("ls_mode ze pack: ride %d (%s, speed %.0f) starter %d at %.0f %.0f %.0f: ready %d, delay %.1f, go %d, called %.0f s ago, claim %d\n",
					s_zeRide, STRING(pRide->pev->targetname), pRide->pev->velocity.Length(), int(i), ZeSwitchAt(s_zeSw[i]).x, ZeSwitchAt(s_zeSw[i]).y, ZeSwitchAt(s_zeSw[i]).z,
					int(ZeReady(s_zeSw[i])), ZeStarterDelay(s_zeSw[i], pRide->pev->targetname), int(ZeRideGoTime(int(i), pRide)), gpGlobals->time - s_zeRideCalledAt, s_zeSw[i].claim);
	}
	CBaseEntity *pBreak = s_zeBreak;
	CONSOLE_ECHO("ls_mode ze pack: barricade %d, health %.0f, seen %.1f s ago, %d shots at it\n", pBreak ? pBreak->entindex() : -1,
		pBreak ? pBreak->pev->health : 0.0f, gpGlobals->time - s_zeBreakAt, s_zeBreakShots);
	CONSOLE_ECHO("ls_mode ze pack: goal %.0f %.0f %.0f (area %d), %d areas, %d with a way, built for nav %d (now %d)\n", s_zeLeftFor.x, s_zeLeftFor.y,
		s_zeLeftFor.z, pGoal ? int(pGoal->GetID()) : -1, int(s_zeLeftAll.size()), known, s_zeLeftNav, g_lsNavLoads);
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive())
			continue;
		CCSBot *b = p->IsBot() ? static_cast<CCSBot *>(p) : nullptr;
		CONSOLE_ECHO("  %d %s at %.0f %.0f %.0f: left %.0f, hold %d, ride phase %d%s\n", i, LsZpSide(i) == LS_ZP_HUMAN ? "human" : "zombie",
			p->pev->origin.x, p->pev->origin.y, p->pev->origin.z, ZeLeft(p->pev->origin), b ? b->LsZeHoldFor() : -1, b ? LsRidePhase(b) : -1,
			(p->pev->flags & FL_DUCKING) ? ", ducking" : "");
		const ZeBoostBot &zb = s_zeBoostBot[i];
		if (zb.link >= 0 && zb.link < int(s_zeBoosts.size()))
		{
			const ZeBoost &x = s_zeBoosts[zb.link];
			CONSOLE_ECHO("    boost %d %s: foot %.0f %.0f %.0f, land %.0f %.0f %.0f, base %d, climber %d, on ground of %d\n", zb.link, zb.role == 1 ? "base" : "climber",
				x.foot.x, x.foot.y, x.foot.z, x.land.x, x.land.y, x.land.z, x.base, x.climber, p->pev->groundentity ? ENTINDEX(p->pev->groundentity) : -1);
		}
	}
}

// (a few goals' walks kept: the escape's ride, the pack's goal, a door's switch and each bot's own run goal are asked for
// in turn every frame - with one kept, each ask for another goal rebuilt it and the last asker's goal answered for all:
// ze_dustwood_lb's heli counted 14 humans coming, then 1, then 14 again from one second to the next)
struct ZeLeftKept
{
	Vector goal;
	int nav = -1;
	float usedAt = -1.0f;
	std::vector<float> left;
};
// (8: the moving ride middle, the boarding point, a presser's switch, the pack's goal and the bots' run goals took
// turns in 4 and each miss was a whole walk - STAB BR-10)
static const int ZE_LEFT_KEPT = 8;
static ZeLeftKept s_zeLeftKept[ZE_LEFT_KEPT];
static void ZeLeftEnsure(const Vector &goal)
{
	if (s_zeLeftNav == g_lsNavLoads && (s_zeLeftFor - goal).IsLengthLessThan(300.0f))
		return;
	// (the one in hand put back, then a kept one for this goal taken out, or a new one built)
	int put = -1;
	for (int i = 0; i < ZE_LEFT_KEPT && put < 0; i++)
		if (s_zeLeftKept[i].nav != g_lsNavLoads)
			put = i;
	if (put < 0)
	{
		put = 0;
		for (int i = 1; i < ZE_LEFT_KEPT; i++)
			if (s_zeLeftKept[i].usedAt < s_zeLeftKept[put].usedAt)
				put = i;
	}
	if (s_zeLeftNav == g_lsNavLoads)
	{
		ZeLeftKept &k = s_zeLeftKept[put];
		k.goal = s_zeLeftFor;
		k.nav = s_zeLeftNav;
		k.usedAt = gpGlobals->time;
		k.left.swap(s_zeLeft);
	}
	for (int i = 0; i < ZE_LEFT_KEPT; i++)
	{
		ZeLeftKept &k = s_zeLeftKept[i];
		if (k.nav == g_lsNavLoads && (k.goal - goal).IsLengthLessThan(300.0f) && k.left.size() == s_zeLeftAll.size())
		{
			s_zeLeft.swap(k.left);
			s_zeLeftFor = k.goal;
			s_zeLeftNav = k.nav;
			k.nav = -1;
			return;
		}
	}
	ZeLeftBuild(goal);
}

static float ZeLeftOf(const Vector &pos)
{
	return ZeLeft(pos);
}

// The ride that's the escape, called: it goes in a while
bool LsZeRideCalled(int mover)
{
	return s_zeOn && s_zeRide >= 0 && mover == s_zeRide && gpGlobals->time - s_zeRideCalledAt < 60.0f && gpGlobals->time >= s_zeRideCalledAt;
}

// (a ride's starter pressed for its riders: the escape's only when it's time, and not called yet)
bool LsZeRideGo(int mover)
{
	CBaseEntity *pRide = s_zeOn && s_zeRide >= 0 && mover == s_zeRide ? LsRideEntity(s_zeRide) : nullptr;
	if (!pRide || FStringNull(pRide->pev->targetname))
		return true;
	if (LsZeRideCalled(mover))
		return false;
	for (size_t i = 0; i < s_zeSw.size(); i++)
		if (s_zeSw[i].ent && ZeReaches(s_zeSw[i], pRide->pev->targetname))
			return ZeRideGoTime(int(i), pRide);
	return true;
}

// A drop through a hole in the floor - the area dropped to lies under the one it's dropped from (a shot-out hatch): where a
// body falls through, found by hull traces over where the two areas overlap, nearest the middle of the hole. The stock jump
// down pushes the path's point 25 past the area's edge, which for a hole under the area is just more floor:
// ze_armyescape_b10_v2's crawlspace over the pump room (a 40-unit hatch, *26, inside three bigger areas linked down to the
// pool) had the humans walking about on the floor round it for up to 200 s each, one in now and then by chance
// (bot_ls_ze_off 512: the stock push). Kept per pair of areas: what's found for 3 s, till the nav changes
struct ZeHole { int nav = -1; float at = -100.0f; bool found = false; Vector spot; };
static std::map<std::pair<const CNavArea *, const CNavArea *>, ZeHole> s_zeHoles;
bool LsZeHoleDrop(const CNavArea *from, const CNavArea *to, const Vector &near, Vector *top)
{
	if (!s_zeOn || (LsZeOff() & 512) || !from || !to)
		return false;
	const Extent *a = from->GetExtent(), *b = to->GetExtent();
	float lox = Q_max(a->lo.x, b->lo.x), hix = Q_min(a->hi.x, b->hi.x);
	float loy = Q_max(a->lo.y, b->lo.y), hiy = Q_min(a->hi.y, b->hi.y);
	if (hix - lox < 16.0f || hiy - loy < 16.0f)
		return false;	// (not under it: a drop off its edge, the stock way)
	Vector mid((lox + hix) * 0.5f, (loy + hiy) * 0.5f, 0.0f);
	float fromZ = from->GetZ(&mid), toZ = to->GetZ(&mid);
	if (fromZ - toZ < 40.0f)
		return false;
	// (only where the stock push lands on floor: off a ledge, past its edge is already air - kept as it was)
	{
		TraceResult tr;
		UTIL_TraceHull(Vector(near.x, near.y, fromZ + HalfHumanHeight + 2.0f), Vector(near.x, near.y, fromZ + HalfHumanHeight - 40.0f), ignore_monsters, human_hull, nullptr, &tr);
		if (!tr.fStartSolid && tr.flFraction >= 1.0f)
			return false;
	}
	ZeHole &h = s_zeHoles[std::make_pair(from, to)];
	float now = gpGlobals->time;
	if (h.nav == g_lsNavLoads && now >= h.at && now - h.at < 3.0f)
	{
		if (h.found)
			*top = h.spot;
		return h.found;
	}
	h.nav = g_lsNavLoads;
	h.at = now;
	h.found = false;
	// (looked for a little past the area's own edges too, still over the area below - the hole needn't sit inside the
	// area the nav links down from: the pump room's hatch straddles two of them. A standing body put there just above
	// the floor's height falls 40 and more: no floor under it)
	const float reach = 48.0f, step = 8.0f;
	float slox = Q_max(a->lo.x - reach, b->lo.x), shix = Q_min(a->hi.x + reach, b->hi.x);
	float sloy = Q_max(a->lo.y - reach, b->lo.y), shiy = Q_min(a->hi.y + reach, b->hi.y);
	// (a small floor over a wide room below only: a big area over a big one is a ledge, the stock push - and no stalls)
	if ((shix - slox) * (shiy - sloy) > 900.0f * step * step)
		return false;
	std::vector<Vector> holes;
	for (float x = slox; x <= shix + 0.1f && holes.size() < 400; x += step)
		for (float y = sloy; y <= shiy + 0.1f; y += step)
		{
			TraceResult tr;
			UTIL_TraceHull(Vector(x, y, fromZ + HalfHumanHeight + 2.0f), Vector(x, y, fromZ + HalfHumanHeight - 40.0f), ignore_monsters, human_hull, nullptr, &tr);
			if (!tr.fStartSolid && tr.flFraction >= 1.0f)
				holes.push_back(Vector(x, y, fromZ));
		}
	if (holes.empty())
		return false;
	// (the hole nearest the way in, and its middle: the spots of it within 32 of that one)
	size_t best = 0;
	for (size_t k = 1; k < holes.size(); k++)
		if ((holes[k] - near).Make2D().Length() < (holes[best] - near).Make2D().Length())
			best = k;
	Vector sum(0, 0, 0);
	int n = 0;
	for (const Vector &v : holes)
		if ((v - holes[best]).Make2D().IsLengthLessThan(32.0f))
		{
			sum = sum + v;
			n++;
		}
	h.found = true;
	h.spot = sum * (1.0f / float(n));
	h.spot.z = fromZ;
	*top = h.spot;
	return true;
}

// Where the ride that's the escape is got on
bool LsZeEscapeAt(Vector *at)
{
	CBaseEntity *pRide = s_zeOn && s_zeRide >= 0 ? LsRideEntity(s_zeRide) : nullptr;
	if (!pRide)
		return false;
	*at = (pRide->pev->absmin + pRide->pev->absmax) * 0.5f;
	return true;
}

float LsZeLeftAt(const Vector &pos)
{
	return s_zeOn && s_zeLeftNav == g_lsNavLoads ? ZeLeftOf(pos) : -1.0f;
}

// The back of the pack covers the rest: on a long run with zombies coming up behind, the humans at the back
// (with another human by them) turn and hold where they are for a few seconds, guns on the zombies - the
// knockback of two or three guns together stops a zombie that runs down one alone - while the front goes on.
// Then they run on (a human outruns a zombie, 240 to 190-225) and whoever's at the back next covers: the pack
// leapfrogs along the route. Half the humans caught on ze_blackmesa_cave's run were caught alone at the back
// The zombies' and a human's speeds as they are now (gm_ze's gm_ze_zombie_speed and human bonus, or ZP's class): the
// fastest zombie on its feet, and this one's own. Classic ZE runs the zombies faster than the humans (320 to 265 with a
// knife), so the humans can't outrun them: they hold them back with knockback, a few at the back firing while the rest
// run. The cover is worked out from the gap, not from the old "a human outruns a zombie, 240 to 190-225"
static float ZeZombieSpeed()
{
	float best = 0.0f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (UTIL_IsValidPlayer(p) && p->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE && p->pev->maxspeed > 10.0f)
			best = Q_max(best, float(p->pev->maxspeed));
	}
	return best > 0.0f ? best : 250.0f;
}

// The rear guard (bot_ls_ze_cover 2): a few of the human bots - the team players, the careful and the campers, the better
// ones - cover for the round, as on a real ZE server some do and most run. Picked once a round from the humans then,
// about one in five (one at least, four at most); the rest never stop for it
cvar_t cv_bot_ls_ze_guard = { "bot_ls_ze_guard", "0.2", FCVAR_SERVER, 0.2f, nullptr };
static float s_zeGuardFor = -1.0f;
static bool s_zeGuard[MAX_CLIENTS + 1];
static void ZeGuardPick()
{
	if (s_zeGuardFor == s_zeRoundAt)
		return;
	s_zeGuardFor = s_zeRoundAt;
	std::vector<std::pair<float, int>> cand;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		s_zeGuard[i] = false;
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || !p->IsBot() || LsZpSide(i) != LS_ZP_HUMAN)
			continue;
		CCSBot *b = static_cast<CCSBot *>(p);
		int st = b->LsStyle();
		float score = 0.5f * b->LsTeamwork() + 0.3f * b->LsSkill() + RANDOM_FLOAT(0.0f, 0.25f);
		if (st == LS_STYLE_CAMPER || st == LS_STYLE_CAREFUL || st == LS_STYLE_AWPER)
			score += 0.2f;
		else if (st == LS_STYLE_RUSHER || st == LS_STYLE_KNIFER || st == LS_STYLE_NINJA)
			score -= 0.2f;
		cand.push_back(std::make_pair(score, i));
	}
	std::sort(cand.begin(), cand.end(), [](const std::pair<float, int> &a, const std::pair<float, int> &b) { return a.first > b.first; });
	int k = Q_max(1, Q_min(4, int(float(cand.size()) * cv_bot_ls_ze_guard.value + 0.5f)));
	for (int j = 0; j < k && j < int(cand.size()); j++)
		s_zeGuard[cand[j].second] = true;
}

bool LsZeGuard(int index)
{
	return cv_bot_ls_ze_cover.value >= 2.0f && index >= 1 && index <= MAX_CLIENTS && s_zeGuardFor == s_zeRoundAt && s_zeGuard[index];
}

// (the rear guard's cover, bot_ls_ze_cover 2: held while the nearest zombie coming is further than it closes in a
// moment - a reaction's worth at its speed - and its fire is pushing them back; then on, firing as it goes, and back to
// cover once it has the room again. Overrun - three on it, or badly hurt - it runs for a while)
static float s_zeGuardOffUntil[MAX_CLIENTS + 1];
// (coming means on its way: a way to the end at all - no walk distance is one behind a blown bridge or a shut
// gate - and that way getting shorter, each zombie's sampled about once a second. A guard held 2.5-8 s at a time
// for ones that couldn't reach it and lost most of its going for tens of seconds. STAB BR-9)
static float s_zeComeLeft[MAX_CLIENTS + 1], s_zeComeAt[MAX_CLIENTS + 1];
static bool s_zeComing[MAX_CLIENTS + 1];
// (and a guard's holds a round, all told: s - after that it goes with the rest)
static float s_zeGuardHeld[MAX_CLIENTS + 1];
static int s_zeGuardHeldRound[MAX_CLIENTS + 1];
static const float ZE_GUARD_HOLD_ROUND = 45.0f;
static float ZeNearestComing(CCSBot *me, float mine, int *close)
{
	float best = 1.0e9f;
	float now = gpGlobals->time;
	*close = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_ZOMBIE)
			continue;
		float d = (p->pev->origin - me->pev->origin).Length();
		if (d < 450.0f)
			(*close)++;
		if (d > 1400.0f)
			continue;
		float left = ZeLeft(p->pev->origin);
		if (left < 0.0f)
			continue;	// (no way to the end from there: can't come)
		if (left < mine - 100.0f)
			continue;	// (ahead of it: the others' business)
		if (now - s_zeComeAt[i] > 1.0f || now < s_zeComeAt[i])
		{
			s_zeComing[i] = s_zeComeAt[i] > 0.0f && now >= s_zeComeAt[i] && now - s_zeComeAt[i] < 3.0f && left < s_zeComeLeft[i] - 20.0f;
			s_zeComeLeft[i] = left;
			s_zeComeAt[i] = now;
		}
		if (!s_zeComing[i])
			continue;	// (not closing: held back, or standing)
		Vector eye = p->pev->origin + p->pev->view_ofs;
		if (!me->IsVisible(&eye, false))
			continue;
		best = Q_min(best, d);
	}
	return best;
}

bool CCSBot::LsZeCover(const Vector &goal)
{
	float now = gpGlobals->time;
	int me = entindex();
	bool guardMode = cv_bot_ls_ze_cover.value >= 2.0f;
	if (guardMode && m_lsZeHoldFor == 4 && me >= 1 && me <= MAX_CLIENTS)
	{
		float vz = ZeZombieSpeed();
		// (a moment's reaction at its speed, and the knockback's reach: closer than that it can't hold it)
		float fall = 220.0f + 0.6f * vz;
		int close = 0;
		float d = ZeNearestComing(this, ZeLeft(pev->origin), &close);
		bool overrun = close >= 3 || pev->health < 35.0f;
		if (overrun)
			s_zeGuardOffUntil[me] = now + RANDOM_FLOAT(10.0f, 16.0f);
		if (!overrun && d >= fall && d < 1.0e8f && now < m_lsZeCoverUntil)
			return true;
		LsModeClearGoals(LS_GOAL_DEFEND, 0);
		m_lsZeHoldFor = 0;
		// (back to cover as soon as it has the room again - the gap closes fast when they're quicker)
		m_lsZeCoverAgainAt = now + (overrun ? 0.0f : RANDOM_FLOAT(1.0f, 2.0f));
		m_lsZeRepathAt = now;
		LsWhy(overrun ? "ze: overrun: running" : d < fall ? "ze: too close to hold: on, firing" : "ze: covered: on");
		return false;
	}
	if (m_lsZeHoldFor == 4)
	{
		if (now < m_lsZeCoverUntil)
			return true;
		LsModeClearGoals(LS_GOAL_DEFEND, 0);
		m_lsZeHoldFor = 0;
		m_lsZeCoverAgainAt = now + RANDOM_FLOAT(6.0f, 9.0f);
		m_lsZeRepathAt = now;
		return false;
	}
	if (m_lsZeHoldFor != 0 || now < m_lsZeCoverAgainAt || IsOnLadder() || cv_bot_ls_ze_cover.value <= 0.0f)
		return false;
	if (guardMode)
	{
		ZeGuardPick();
		if (!LsZeGuard(me) || (now < s_zeGuardOffUntil[me] && now > s_zeGuardOffUntil[me] - 60.0f))
			return false;
	}
	ZeLeftEnsure(goal);
	float mine = ZeLeft(pev->origin);
	if (mine < 1500.0f)
		return false;	// (nearly there: on)
	if (guardMode)
	{
		// (the guard: covers wherever it is - at the back or not, with others or alone - as long as the one coming is far
		// enough to hold: further than it closes in a moment at its speed)
		float vz = ZeZombieSpeed();
		float fall = 220.0f + 0.6f * vz;
		int close = 0;
		float d = ZeNearestComing(this, mine, &close);
		if (d > 1100.0f || d < fall + 80.0f || close >= 3)
			return false;
		if (s_zeGuardHeldRound[me] != LsRoundSerial())
		{
			s_zeGuardHeldRound[me] = LsRoundSerial();
			s_zeGuardHeld[me] = 0.0f;
		}
		if (s_zeGuardHeld[me] >= ZE_GUARD_HOLD_ROUND)
			return false;
		m_lsZeHoldFor = 4;
		// (at most long enough for the gap to close twice over at its speed against the humans', a few seconds)
		float vh = Q_max(150.0f, float(pev->maxspeed));
		m_lsZeCoverUntil = now + Q_min(8.0f, Q_max(2.5f, 2.0f * d / Q_max(60.0f, vz)) + RANDOM_FLOAT(0.0f, 1.5f) * (vh < vz ? 1.0f : 0.5f));
		s_zeGuardHeld[me] += m_lsZeCoverUntil - now;
		m_lsZeRunUntil = 0.0f;
		LsModeClearGoals(LS_GOAL_DEFEND, 0);
		LsModeSetGoal(LS_GOAL_DEFEND, pev->origin, 100.0f, 0, 85, 0.0f);
		LsWhy("ze: rear guard: holding them back");
		return true;
	}
	// (the humans: how many are further on than it, and who's by it)
	int humans = 0, behindMe = 0, by = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p == this || !UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_HUMAN)
			continue;
		humans++;
		float left = ZeLeft(p->pev->origin);
		if (left > mine + 100.0f)
			behindMe++;
		if ((p->pev->origin - pev->origin).IsLengthLessThan(400.0f))
			by++;
	}
	// (at the back: no more than a third of the others behind it - and not alone, a lone one runs)
	if (humans < 2 || by < 1 || behindMe * 3 > humans)
		return false;
	// (a zombie coming up behind, in sight, not on it yet)
	bool coming = false;
	for (int i = 1; i <= gpGlobals->maxClients && !coming; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_ZOMBIE)
			continue;
		float d = (p->pev->origin - pev->origin).Length();
		if (d < 250.0f || d > 1100.0f)
			continue;
		float left = ZeLeft(p->pev->origin);
		if (left < mine + 150.0f)
			continue;
		Vector eye = p->pev->origin + p->pev->view_ofs;
		coming = IsVisible(&eye, false);
	}
	if (!coming)
		return false;
	m_lsZeHoldFor = 4;
	m_lsZeCoverUntil = now + RANDOM_FLOAT(3.0f, 5.0f);
	m_lsZeRunUntil = 0.0f;
	LsModeClearGoals(LS_GOAL_DEFEND, 0);
	LsModeSetGoal(LS_GOAL_DEFEND, pev->origin, 100.0f, 0, 85, 0.0f);
	LsWhy("ze: covering the others");
	return true;
}

// Mid-fight on the run for the escape (no hold, no press, no ride): it keeps running its way with the
// zombie behind or beside it, shooting as it goes - stopping to fight is how a human is caught. Not with
// one in the way ahead (that one is fought, backing off). True: it moved this think
// Humans just infected (a zombie rising where a human fell, in the middle of the others): where and when
static int s_zeSideWas[MAX_CLIENTS + 1];
static float s_zeFlipAt[MAX_CLIENTS + 1];
static Vector s_zeFlipPos[MAX_CLIENTS + 1];
static float s_zeFlipsAt = -1.0f;
static void ZeTrackFlips()
{
	float now = gpGlobals->time;
	if (now == s_zeFlipsAt)
		return;
	if (now < s_zeFlipsAt)
		Q_memset(s_zeFlipAt, 0, sizeof(s_zeFlipAt));	// (a new map)
	s_zeFlipsAt = now;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		int side = (UTIL_IsValidPlayer(p) && p->IsAlive()) ? LsZpSide(i) : -1;
		if (s_zeSideWas[i] == LS_ZP_HUMAN && side == LS_ZP_ZOMBIE)
		{
			s_zeFlipAt[i] = now;
			s_zeFlipPos[i] = p->pev->origin;
		}
		s_zeSideWas[i] = side;
	}
}

// ---- steps ----------------------------------------------------------------------------------

// The floor of a path's area nearest the bot
static float ZeAreaFloor(const CNavArea *a, const Vector &at)
{
	Vector p;
	a->GetClosestPointOnArea(&at, &p);
	return p.z;
}

void CCSBot::LsZePathBack()
{
	if (!(pev->flags & FL_ONGROUND) || IsOnLadder() || m_pathIndex < 2 || m_pathIndex >= m_pathLength || m_path[m_pathIndex].ladder || m_path[m_pathIndex - 1].ladder)
		return;
	float feet = GetFeetZ();
	if (ZeAreaFloor(m_path[m_pathIndex - 1].area, pev->origin) < feet + 30.0f)
		return;
	// (as far back as it takes: beside a long ramp, its foot - ze_dustwood_lb's humans stood under its top)
	for (int j = m_pathIndex - 2; j >= 0 && j >= m_pathIndex - 40; j--)
	{
		if (m_path[j + 1].ladder)
			return;
		Vector p;
		m_path[j].area->GetClosestPointOnArea(&pev->origin, &p);
		if (Q_fabs(p.z - feet) < 20.0f && (p - pev->origin).Make2D().IsLengthLessThan(700.0f))
		{
			m_pathIndex = j + 1;
			return;
		}
	}
}

int CCSBot::LsZePathStep(int index, Vector *point)
{
	if (IsOnLadder())
		return index;
	float feet = GetFeetZ();
	for (int j = Q_max(1, m_pathIndex); j < index && j < m_pathLength; j++)
	{
		if (m_path[j].ladder)
			break;
		float rise = ZeAreaFloor(m_path[j].area, pev->origin) - feet;
		if (rise > 20.0f && rise < 400.0f)
		{
			*point = m_path[j].pos;
			index = j;
			break;
		}
	}
	// (a point further on that only a line gets to: an invisible wall between - player clip along a deck's edge, as all
	// over ze_dustwood_lb, whose humans pushed at it at every corner. The next point of the path a body gets to)
	if (!(pev->flags & FL_ONGROUND) || index < 1 || index >= m_pathLength)
		return index;
	auto open = [&](const Vector &to) {
		Vector a = pev->origin, b = to;
		a.z = feet + StepHeight + 19.0f;
		b.z = to.z + StepHeight + 19.0f;
		TraceResult tr;
		UTIL_TraceHull(a, b, ignore_monsters, head_hull, edict(), &tr);
		return tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z >= 0.5f || !(FNullEnt(tr.pHit) || tr.pHit == INDEXENT(0));
	};
	// (only an invisible wall: a line goes through it. Rocks and steps are the path's own business - on ze_jurassicpark4's
	// slope to the heli's button this had its humans going to and fro at a step till the clock ran out; and not for long
	// on one spot)
	auto unseen = [&](const Vector &to) {
		Vector a = pev->origin, b = to;
		a.z = feet + StepHeight + 19.0f;
		b.z = to.z + StepHeight + 19.0f;
		TraceResult tr;
		UTIL_TraceLine(a, b, ignore_monsters, edict(), &tr);
		return !tr.fStartSolid && tr.flFraction >= 1.0f;
	};
	static Vector s_openAt[MAX_CLIENTS + 1];
	static float s_openSince[MAX_CLIENTS + 1];
	int oi = entindex();
	float onow = gpGlobals->time;
	if ((pev->origin - s_openAt[oi]).IsLengthGreaterThan(64.0f) || onow < s_openSince[oi] || onow - s_openSince[oi] > 6.0f)
	{
		s_openAt[oi] = pev->origin;
		s_openSince[oi] = onow;
	}
	if (onow - s_openSince[oi] < 3.0f && unseen(*point) && !open(*point))
	{
		int first = Q_max(1, Q_min(m_pathIndex, m_pathLength - 1));
		for (int j = Q_min(index, m_pathLength - 1); j >= first; j--)
		{
			if (m_path[j].ladder)
				continue;
			if (j == first || open(m_path[j].pos))
			{
				*point = m_path[j].pos;
				// (right at it: a little on into its area, not stopped on the line)
				if ((*point - pev->origin).Make2D().IsLengthLessThan(24.0f))
				{
					Vector c = *m_path[j].area->GetCenter() - *point;
					c.z = 0.0f;
					if (c.IsLengthGreaterThan(8.0f))
						*point = *point + c.Normalize() * Q_min(60.0f, float(c.Length()));
				}
				index = Q_min(index, j);
				break;
			}
		}
	}
	return index;
}

// Two humans in the escape's ride pass through each other, as Zombie Escape servers' semiclip has it: the engine moves a
// train's riders one by one, and one carried into the next stops the train for good (ze_jurassicpark4's heli hung by its
// pad with eleven aboard). People and bots alike; zombies still block, and are blocked
// Zombie Escape's humans walk through each other, as ZE servers' semiclip has it: one stopped in a single-file way (a ramp,
// a beam) held up everyone behind it - ze_dustwood_lb's first ramp, whose lane a human standing beside it blocks, caught the
// whole pack in most rounds. Two caught inside each other as one turns walk out of each other
// (zombies on a ladder pass through each other too, and don't wait their turn at its foot; 0 solid, queued)
cvar_t cv_bot_ls_ze_zombie_ladder_pass = { "bot_ls_ze_zombie_ladder_pass", "1", FCVAR_SERVER, 1.0f, nullptr };
// (a player by a ladder's foot - within 96 of its bottom, from 120 under it to 80 over: kept a quarter second)
static bool ZeAtLadderFoot(edict_t *e)
{
	static float s_at[MAX_CLIENTS + 1];
	static bool s_foot[MAX_CLIENTS + 1];
	int i = ENTINDEX(e);
	if (i < 1 || i > MAX_CLIENTS)
		return false;
	float now = gpGlobals->time;
	if (now >= s_at[i] && now - s_at[i] < 0.25f)
		return s_foot[i];
	s_at[i] = now;
	s_foot[i] = false;
	for (CNavLadder *L : TheNavLadderList)
	{
		float dz = e->v.origin.z - L->m_bottom.z;
		if (dz > -120.0f && dz < 80.0f && (e->v.origin - L->m_bottom).Make2D().IsLengthLessThan(96.0f))
		{
			s_foot[i] = true;
			break;
		}
	}
	return s_foot[i];
}

bool LsZePass(edict_t *pA, edict_t *pB)
{
	if (!s_zeOn || cv_bot_ls_ze_pass.value <= 0.0f || !pA || !pB || pA == pB || !(pA->v.flags & FL_CLIENT) || !(pB->v.flags & FL_CLIENT))
		return false;
	if (pA->v.deadflag != DEAD_NO || pB->v.deadflag != DEAD_NO)
		return false;
	int sa = LsZpSide(ENTINDEX(pA)), sb = LsZpSide(ENTINDEX(pB));
	// (one above the other stays solid, as the semiclip people play with keeps it: a boost is standing on a teammate's head.
	// Walked through from above as well, no boost anywhere worked: ze_moon_palace_b3's climbers fell through their bases,
	// 632 "isn't happening" to none up in three rounds)
	// (zombies on a ladder, or both at its foot: one under another climbs through, as ZE servers' team semiclip has it -
	// solid, ze_jurassicpark4's pool had seven wedged at its ladder's foot in the water, one crouched under the others,
	// none able to get on, for seven minutes of a round)
	if (sa == LS_ZP_ZOMBIE && sb == LS_ZP_ZOMBIE && cv_bot_ls_ze_zombie_ladder_pass.value > 0.0f
		&& (pA->v.movetype == MOVETYPE_FLY || pB->v.movetype == MOVETYPE_FLY || (ZeAtLadderFoot(pA) && ZeAtLadderFoot(pB))))
		return true;
	if (sa == LS_ZP_HUMAN && sb == LS_ZP_HUMAN)
		return !(pA->v.absmin.z > pB->v.absmax.z - 8.0f || pB->v.absmin.z > pA->v.absmax.z - 8.0f);
	return pA->v.absmin.x + 3.0f < pB->v.absmax.x - 3.0f && pA->v.absmax.x - 3.0f > pB->v.absmin.x + 3.0f
		&& pA->v.absmin.y + 3.0f < pB->v.absmax.y - 3.0f && pA->v.absmax.y - 3.0f > pB->v.absmin.y + 3.0f
		&& pA->v.absmin.z + 3.0f < pB->v.absmax.z - 3.0f && pA->v.absmax.z - 3.0f > pB->v.absmin.z + 3.0f;
}

bool LsZeWalksThrough(CBasePlayer *p)
{
	return s_zeOn && cv_bot_ls_ze_pass.value > 0.0f && LsZpSide(p->entindex()) == LS_ZP_HUMAN;
}

// for one player's move (the engine asks nothing about players in it): the ones it walks through, not solid meanwhile
static int s_zePassed[MAX_CLIENTS + 1];
void LsZePassEnd()
{
	for (int i = 1; i <= MAX_CLIENTS; i++)
		if (s_zePassed[i])
		{
			edict_t *e = INDEXENT(i);
			if (e && e->v.solid == SOLID_NOT && e->v.deadflag == DEAD_NO)
				e->v.solid = s_zePassed[i];
			s_zePassed[i] = 0;
		}
}

void LsZePassBegin(edict_t *pPlayer)
{
	LsZePassEnd();
	if (!s_zeOn || !pPlayer)
		return;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || p->pev->solid == SOLID_NOT || !LsZePass(pPlayer, p->edict()))
			continue;
		s_zePassed[i] = p->pev->solid;
		p->pev->solid = SOLID_NOT;
	}
}

bool LsZeRidersPass(edict_t *pA, edict_t *pB)
{
	// (two humans side by side on a platform, walking through each other: carried into each other they'd stop it -
	// ze_dustwood_lb's ferry stood a minute with six aboard)
	if (LsZePass(pA, pB) && (pA->v.origin - pB->v.origin).Make2D().IsLengthLessThan(64.0f) && Q_fabs(pA->v.origin.z - pB->v.origin.z) < 90.0f)
	{
		CBaseEntity *pOn = pA->v.groundentity ? CBaseEntity::Instance(pA->v.groundentity) : nullptr;
		CBaseEntity *pOn2 = pB->v.groundentity ? CBaseEntity::Instance(pB->v.groundentity) : nullptr;
		if ((pOn && pOn->pev->movetype == MOVETYPE_PUSH) || (pOn2 && pOn2->pev->movetype == MOVETYPE_PUSH))
			return true;
	}
	if (!s_zeOn || s_zeRide < 0 || !pA || !pB || pA == pB || !(pA->v.flags & FL_CLIENT) || !(pB->v.flags & FL_CLIENT))
		return false;
	int a = ENTINDEX(pA), b = ENTINDEX(pB);
	if (a < 1 || a > gpGlobals->maxClients || b < 1 || b > gpGlobals->maxClients || LsZpSide(a) != LS_ZP_HUMAN || LsZpSide(b) != LS_ZP_HUMAN)
		return false;
	CBaseEntity *pRide = LsRideEntity(s_zeRide);
	if (!pRide)
		return false;
	const Vector &lo = pRide->pev->absmin, &hi = pRide->pev->absmax;
	for (edict_t *p : { pA, pB })
		if (p->v.origin.x < lo.x - 16.0f || p->v.origin.x > hi.x + 16.0f || p->v.origin.y < lo.y - 16.0f || p->v.origin.y > hi.y + 16.0f
			|| p->v.origin.z < lo.z - 16.0f || p->v.origin.z > hi.z + 80.0f)
			return false;
	return true;
}

// ---- beams ----------------------------------------------------------------------------------

// Along a beam (a chain of areas the nav marks precise: ze_jurassicpark4's two over its pool): onto it from square in
// front, then along its middle, no jumps. The path's own look-ahead cuts the corner onto it, and a jump down off a
// step just before (or a dodge, or a fight) goes over the side. The last word on where it walks, whatever it's looking
// at or shooting
static bool ZeBeam(const CNavArea *a)
{
	return a && (a->GetAttributes() & NAV_PRECISE);
}

// the way a beam runs at an area of it (either way)
static bool ZeBeamAxis(CNavArea *a, Vector *axis)
{
	for (int d = 0; d < NUM_DIRECTIONS; d++)
		for (int k = 0; k < a->GetAdjacentCount((NavDirType)d); k++)
		{
			CNavArea *b = a->GetAdjacentArea((NavDirType)d, k);
			if (!ZeBeam(b))
				continue;
			*axis = *b->GetCenter() - *a->GetCenter();
			axis->z = 0.0f;
			if (axis->IsLengthLessThan(8.0f))
				continue;
			*axis = axis->Normalize();
			return true;
		}
	return false;
}

// Up a step higher than a plain jump (over 40): whoever called the jump, the last word on it - the legs pulled up in the
// air, pushing on at the step. Set any earlier, the path's own "stand up" took the crouch back off a zombie, and
// ze_jurassicpark4's zombies hopped at its 48-unit rocks for minutes
static bool ZeStepDrive(CCSBot *me, float *forward, float *strafe, unsigned short *buttons)
{
	int mi = me->entindex();
	if (mi < 1 || mi > MAX_CLIENTS || (LsZeOff() & 2) || me->pev->waterlevel >= 2)
		return false;
	static float s_ground[MAX_CLIENTS + 1];
	bool ground = (me->pev->flags & FL_ONGROUND) != 0;
	if (ground)
		s_ground[mi] = me->GetFeetZ();
	int k = me->LsPathIndex();
	if (!me->HasPath() || k < 0 || k >= me->LsPathLength() || me->LsPathLadder(k) || !me->LsPathArea(k))
		return false;
	Vector at = me->pev->origin, p;
	me->LsPathArea(k)->GetClosestPointOnArea(&at, &p);
	Vector to = me->LsPathPos(k) - at;
	to.z = 0.0f;
	float rise = Q_max(float(p.z), float(me->LsPathPos(k).z)) - s_ground[mi];
	if (rise < 36.0f || rise > JumpCrouchHeight + 6.0f || to.IsLengthGreaterThan(90.0f) || (p - at).Make2D().IsLengthGreaterThan(60.0f))
		return false;
	// (the area itself straight ahead: a path's point can sit to the side of it)
	Vector into = *me->LsPathArea(k)->GetCenter() - at;
	into.z = 0.0f;
	Vector dir = to.IsLengthGreaterThan(20.0f) ? to.Normalize() : into.IsLengthGreaterThan(1.0f) ? into.Normalize() : Vector(0, 0, 0);
	float yaw = me->pev->v_angle.y * float(M_PI / 180.0);
	*forward = (dir.x * cosf(yaw) + dir.y * sinf(yaw)) * 250.0f;
	*strafe = (dir.x * sinf(yaw) - dir.y * cosf(yaw)) * 250.0f;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_DUCK);
	if (*forward > 1.0f)
		*buttons |= IN_FORWARD;
	else if (*forward < -1.0f)
		*buttons |= IN_BACK;
	if (*strafe > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (*strafe < -1.0f)
		*buttons |= IN_MOVELEFT;
	static float s_jumpAt[MAX_CLIENTS + 1];
	float now = gpGlobals->time;
	if (ground)
	{
		// (held up at its face: jump - not faster than a jump takes)
		*buttons &= ~IN_JUMP;
		if (me->pev->velocity.Make2D().IsLengthLessThan(80.0f) && (now - s_jumpAt[mi] > 0.8f || now < s_jumpAt[mi]))
		{
			s_jumpAt[mi] = now;
			*buttons |= IN_JUMP;
		}
	}
	else
		*buttons |= IN_DUCK;
	return true;
}

// In water up to the chest or over: swum up when where it's going is above it - the next point of its path, or the one
// it's fighting - and up against the face it climbs out by (Half-Life's water jump: a wall at the waist, clear above).
// Stock bots never press jump in water: a zombie under a human treading water at the surface swam round under it for
// good, and a human that fell off a pier sank to the bottom (zm_zod_labtest's pool, ze_jurassicpark4's lake)
cvar_t cv_bot_ls_swim = { "bot_ls_swim", "1", FCVAR_SERVER, 1.0f, nullptr };
void LsSwimDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!bot || !bot->IsBot() || !bot->IsAlive() || bot->pev->waterlevel < 2 || cv_bot_ls_swim.value <= 0.0f)
		return;
	// (Death Race: swimming a lane among death crates - its own keys (LsDrDriveKeys); the full-speed push here, whenever it slowed
	// below 50 for a turn, shot toronto's swimmers 70 past their pool's corner into a crate)
	if (LsDrSwimming(bot->entindex()))
		return;
	// (nor diving to a hole in a pool's floor: its keys are LsDrDriveKeys', down - this ran after them and held the jump key, and abo's
	// divers stayed at the surface over the hole, X15)
	bool LsDrDiving(int idx);
	if (LsDrDiving(bot->entindex()))
		return;
	CCSBot *me = static_cast<CCSBot *>(bot);
	// (out of air - under, with less than 6 of its 12 s left: up, whatever the path says. A human in ze_jurassicpark4's
	// lake by the heli pad with its path's next point on the bottom, or no path, sank and drowned there - three in one
	// round at z -1100)
	if (bot->pev->waterlevel >= 3 && bot->pev->air_finished - gpGlobals->time < 6.0f)
	{
		*buttons |= IN_JUMP;
		return;
	}
	Vector want;
	bool have = false;
	CBasePlayer *pFoe = me->GetEnemy();
	if (me->IsAttacking() && pFoe && pFoe->IsAlive() && (pFoe->pev->origin - bot->pev->origin).IsLengthLessThan(700.0f))
	{
		want = pFoe->pev->origin;
		have = true;
	}
	else if (me->HasPath())
	{
		int k = Q_max(0, Q_min(me->LsPathIndex(), me->LsPathLength() - 1));
		want = me->LsPathPos(k);
		want.z += HalfHumanHeight;
		have = true;
	}
	if (!have)
		return;
	// (up to it: jump held - swims up, and climbs out at a wall with the way over it clear)
	if (want.z > bot->pev->origin.z + 12.0f)
	{
		*buttons |= IN_JUMP;
		if (*forward < 50.0f && (want - bot->pev->origin).Make2D().IsLengthGreaterThan(24.0f))
			*forward = 250.0f;
	}
}

void LsZeBeamDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!s_zeOn || !bot->IsBot() || !bot->IsAlive() || cv_bot_ls_ze_beam.value <= 0.0f)
		return;
	CCSBot *me = static_cast<CCSBot *>(bot);
	if (cv_bot_ls_trace.value > 1.0f)
	{
		static float s_noteAt[MAX_CLIENTS + 1];
		int ni = me->entindex();
		if (ni >= 1 && ni <= MAX_CLIENTS && (gpGlobals->time - s_noteAt[ni] > 0.5f || gpGlobals->time < s_noteAt[ni]))
		{
			s_noteAt[ni] = gpGlobals->time;
			float ny = me->pev->v_angle.y * float(M_PI / 180.0);
			int k = me->LsPathIndex();
			char note[128];
			Q_snprintf(note, sizeof(note), "ze drive: %.0f %.0f btn %d path %d/%d ladder %d using %d ride %d stuck %d", *forward * cosf(ny) + *strafe * sinf(ny), *forward * sinf(ny) - *strafe * cosf(ny),
				int(*buttons), k, me->HasPath() ? me->LsPathLength() : 0, me->HasPath() && k >= 0 && k < me->LsPathLength() && me->LsPathLadder(k) ? 1 : 0, me->IsUsingLadder() ? 1 : 0, LsRidePhase(me), 0);
			me->LsTraceNote(note);
		}
	}
	if (me->IsOnLadder() || me->IsUsingLadder())
		return;
	// (a deadly hurt that's always on, a body's edge within 8 of it: nothing of the move goes toward it, and a step away -
	// ze_jurassicpark4's electric fence: humans rounding its end cut the corner into the wire, stood there stuck and
	// died, three or four a run, whatever the path's cost beside it)
	Vector away;
	if (cv_bot_ls_ze_fence.value > 0.0f && LsIoHurtNear(me->pev->origin, 8.0f, &away))
	{
		float fy = me->pev->v_angle.y * float(M_PI / 180.0);
		Vector f2(cosf(fy), sinf(fy), 0.0f), r2(sinf(fy), -cosf(fy), 0.0f);
		Vector m = f2 * *forward + r2 * *strafe;
		float in = -DotProduct(m, away);
		if (in > 0.0f)
			m = m + away * in;
		m = m + away * 120.0f;
		*forward = DotProduct(m, f2);
		*strafe = DotProduct(m, r2);
	}
	if (ZeStepDrive(me, forward, strafe, buttons))
		return;
	float yaw = me->pev->v_angle.y * float(M_PI / 180.0);
	Vector fw(cosf(yaw), sinf(yaw), 0.0f), rt(sinf(yaw), -cosf(yaw), 0.0f);
	Vector move = fw * *forward + rt * *strafe;
	float speed = float(move.Length());
	Vector at = me->pev->origin;
	CNavArea *here = TheNavAreaGrid.GetNavArea(&at);
	bool on = ZeBeam(here) && Q_fabs(here->GetZ(&at) - me->GetFeetZ()) < 60.0f;
	Vector axis, to;
	if (on)
	{
		*buttons &= ~IN_JUMP;
		// (nobody stops on it: one that does shuts it for all the rest)
		if (speed < 120.0f && me->HasPath() && me->LsPathLength() > 1)
			speed = 230.0f;
		if (speed < 1.0f || !ZeBeamAxis(here, &axis))
			return;
		// (which way along it: its path's, else the way it was going)
		Vector want = move;
		if (me->HasPath())
			for (int i = Q_max(0, me->LsPathIndex() - 1); i + 1 < me->LsPathLength(); i++)
				if (me->LsPathArea(i) == here)
				{
					want = *me->LsPathArea(i + 1)->GetCenter() - *here->GetCenter();
					break;
				}
		if (DotProduct(want, axis) < 0.0f)
			axis = axis * -1.0f;
		Vector rel = at - *here->GetCenter();
		rel.z = 0.0f;
		float along = float(DotProduct(rel, axis));
		Vector off = rel - axis * along;
		// (off its middle: back onto it first)
		to = *here->GetCenter() + axis * (along + (off.IsLengthGreaterThan(18.0f) ? 24.0f : 60.0f));
	}
	else
	{
		if (!me->HasPath())
			return;
		int k = -1;
		for (int i = Q_max(0, me->LsPathIndex() - 1); i < me->LsPathLength() && i <= me->LsPathIndex() + 7; i++)
			if (ZeBeam(me->LsPathArea(i)))
			{
				k = i;
				break;
			}
			else if (me->LsPathLadder(i))
				return;
		if (k < 0)
			return;
		CNavArea *b = me->LsPathArea(k);
		if (!ZeBeamAxis(b, &axis))
			return;
		// (in from this end: away from where it came from)
		Vector in = k > 0 ? *b->GetCenter() - *me->LsPathArea(k - 1)->GetCenter() : *b->GetCenter() - at;
		if (DotProduct(in, axis) < 0.0f)
			axis = axis * -1.0f;
		float half = Q_fabs(axis.y) > Q_fabs(axis.x) ? 0.5f * b->GetSizeY() / Q_fabs(axis.y) : 0.5f * b->GetSizeX() / Q_fabs(axis.x);
		Vector entry = *b->GetCenter() - axis * half;
		Vector rel = at - entry;
		rel.z = 0.0f;
		float along = float(DotProduct(rel, axis));
		Vector off = rel - axis * along;
		if (rel.IsLengthGreaterThan(230.0f) || along > 24.0f || Q_fabs(entry.z - me->GetFeetZ()) > 80.0f)
			return;
		// (no jumping at it - but up a step on the way)
		int pi = me->LsPathIndex();
		if (pi >= 0 && pi < me->LsPathLength() && me->LsPathPos(pi).z < me->GetFeetZ() + StepHeight)
			*buttons &= ~IN_JUMP;
		if (speed < 1.0f || along < -150.0f)
			return;
		if (off.IsLengthGreaterThan(14.0f))
		{
			// (square in front of it first, well back from the edge)
			to = entry + axis * Q_min(along + 20.0f, -24.0f);
			if (along > -20.0f)
				to = entry - axis * 40.0f;
			speed = Q_min(speed, 160.0f);
		}
		else
			to = entry + axis * (along + 60.0f);
	}
	Vector dir = to - at;
	dir.z = 0.0f;
	if (dir.IsLengthLessThan(1.0f))
		return;
	dir = dir.Normalize();
	*forward = float(DotProduct(dir, fw)) * speed;
	*strafe = float(DotProduct(dir, rt)) * speed;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
	if (*forward > 1.0f)
		*buttons |= IN_FORWARD;
	else if (*forward < -1.0f)
		*buttons |= IN_BACK;
	if (*strafe > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (*strafe < -1.0f)
		*buttons |= IN_MOVELEFT;
}

// Zombies at the foot of a ladder up: one after the other, each on once the one before is well up it. All at
// once they jammed at its foot, pushing each other off it (ze_jurassicpark4's only way out of its pool). One
// that's waited a while shoves in; a human within reach comes first
void CCSBot::LsZeZombieQueue()
{
	if (!s_zeOn || cv_bot_ls_ze_ladder_queue.value <= 0.0f || cv_bot_ls_ze_zombie_ladder_pass.value > 0.0f || !IsAlive() || IsOnLadder() || !HasPath() || !LsZpZombie())
		return;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	static float s_since[MAX_CLIENTS + 1], s_shove[MAX_CLIENTS + 1];
	float now = gpGlobals->time;
	if (s_since[me] > now)
		s_since[me] = 0.0f;
	if (s_shove[me] > now + 10.0f)
		s_shove[me] = 0.0f;
	const CNavLadder *lad = nullptr;
	for (int k = Q_max(1, LsPathIndex()); k < LsPathLength() && k <= LsPathIndex() + 2 && !lad; k++)
		lad = LsPathLadder(k);
	float myD = lad ? float((lad->m_bottom - pev->origin).Make2D().Length()) : 0.0f;
	if (!lad || myD > 120.0f || Q_fabs(GetFeetZ() - lad->m_bottom.z) > 70.0f || now < s_shove[me]
		|| (IsEnemyVisible() && GetEnemy() && (GetEnemy()->pev->origin - pev->origin).IsLengthLessThan(300.0f)))
	{
		s_since[me] = 0.0f;
		return;
	}
	bool busy = false;
	for (int i = 1; i <= gpGlobals->maxClients && !busy; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p == this || !UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) == LS_ZP_HUMAN)
			continue;
		float hisD = float((lad->m_bottom - p->pev->origin).Make2D().Length());
		float up = float(p->pev->origin.z - lad->m_bottom.z);
		if (up < -40.0f || up > 120.0f)
			continue;
		// (only one that's on it: the nearest at its foot may be there for something else)
		busy = p->IsOnLadder() && hisD < 64.0f;
	}
	if (!busy)
	{
		s_since[me] = 0.0f;
		return;
	}
	if (s_since[me] <= 0.0f)
	{
		s_since[me] = now;
		LsWhy("ze: waiting its turn at the ladder");
	}
	// (counted against the ladder's way up, so the ones still to come take another way where there is one - and this
	// one too, after a moment, when it finds one: the path's worked out again)
	const CNavArea *top = lad->m_topForwardArea ? lad->m_topForwardArea : lad->m_topLeftArea ? lad->m_topLeftArea : lad->m_topRightArea ? lad->m_topRightArea : lad->m_topBehindArea;
	if (top)
	{
		s_zeQueuedFor[me] = top->GetID();
		s_zeQueuedAt[me] = now;
	}
	static float s_rethink[MAX_CLIENTS + 1];
	if (s_rethink[me] > now + 20.0f)
		s_rethink[me] = 0.0f;
	if (now - s_since[me] > 1.0f && now - s_rethink[me] > 8.0f)
	{
		s_rethink[me] = now;
		DestroyPath();
		return;
	}
	if (now - s_since[me] > 2.5f)
	{
		s_shove[me] = now + 4.0f;
		return;
	}
	ClearMovement();
	ResetStuckMonitor();
	m_lsStillOnPurposeAt = now;
	// (out of the way of the one going up)
	if (myD < 80.0f)
	{
		Vector back = pev->origin - lad->m_bottom;
		back.z = 0.0f;
		back = pev->origin + back.Normalize() * 60.0f;
		MoveTowardsPosition(&back);
	}
}

// Mid-fight on the run for the escape: a human doesn't stand and trade with a zombie unless it has others with it
// (a crowd at a hold, or two or more within reach). Otherwise it keeps moving, shooting as it goes: on along its way
// with the zombie behind or beside it, back toward the others with one in the way ahead or someone just infected
// near it. True: it moved this think
bool CCSBot::LsZeRunWhileFighting(CBasePlayer *pEnemy)
{
	float now = gpGlobals->time;
	if (!s_zeOn || !pEnemy || IsOnLadder())
		return false;
	// (on the escape's job: kept to - shooting as it goes - unless the zombie is at knife range)
	if (LsZeCommitted(&pEnemy->pev->origin))
	{
		if (m_lsZeTaskKind == 2 && LsRidePhase(this) != 0)
			return true;	// (the ride's own moves get it on)
		Vector target = m_lsZeTaskAt;
		if (!HasPath() || now >= m_lsZeFightPathAt || (m_goalPosition - target).IsLengthGreaterThan(100.0f))
		{
			m_lsZeFightPathAt = now + 1.0f;
			ComputePath(TheNavAreaGrid.GetNearestNavArea(&target), &target, FASTEST_ROUTE);
		}
		if (HasPath())
		{
			Run();
			if (UpdatePathMovement(NO_SPEED_CHANGE) != PROGRESSING)
				DestroyPath();
			if (m_lsZeWhy != 6)
			{
				m_lsZeWhy = 6;
				LsWhy(m_lsZeTaskKind == 1 ? "ze: to the button, shooting on the way" : "ze: getting on, shooting on the way");
			}
			return true;
		}
	}
	// (not on a ride, nor at its stop - on the way to a far one, yes)
	Vector rideAt;
	int phase = LsRidePhase(this);
	// (getting on or on it: the ride's own moves, shooting as it goes - backing off a zombie at a platform's edge stepped
	// it into ze_dustwood_lb's pit)
	if (phase >= 2 && cv_bot_ls_ride_ferry_edge.value > 0.0f)
		return true;
	if (phase != 0 && !(phase == 1 && LsRideWaitSpot(this, &rideAt) && (rideAt - pev->origin).IsLengthGreaterThan(1200.0f)))
		return false;
	// (the rear guard, mid-fight: it stands and fires - the knockback holds them - while the one coming is far enough to
	// hold, backing off shooting when it's closer than it likes; it runs on only once it's too close or overrun)
	if (cv_bot_ls_ze_cover.value >= 2.0f && LsZeGuard(entindex()) && (m_lsZeHoldFor == 0 || m_lsZeHoldFor == 4)
		&& now < m_lsZeRunUntil + 120.0f && LsZeCover(m_lsZeRunGoal))
		return false;
	ZeTrackFlips();
	// (the others: how many with it, and where the pack is)
	int mates = 0, others = 0;
	Vector pack(0, 0, 0);
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p == this || !UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(i) != LS_ZP_HUMAN)
			continue;
		others++;
		pack = pack + p->pev->origin;
		if ((p->pev->origin - pev->origin).IsLengthLessThan(450.0f))
			mates++;
	}
	if (others)
		pack = pack * (1.0f / float(others));
	bool crowd = mates >= (m_lsZeHoldFor == 4 ? 1 : 2);	// (covering the others: two together hold)
	// (a hold with others at it is where it stands; alone at one, it goes back to them - but the rear guard holds alone)
	if (m_lsZeHoldFor != 0 && (crowd || !others || (m_lsZeHoldFor == 4 && LsZeGuard(entindex()))))
		return false;
	bool infectedNear = false;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
		if (now - s_zeFlipAt[i] < 3.0f && (s_zeFlipPos[i] - pev->origin).IsLengthLessThan(600.0f))
			infectedNear = true;
	Vector toEnemy = pEnemy->pev->origin - pev->origin;
	toEnemy.z = 0.0f;
	if (toEnemy.IsLengthLessThan(1.0f))
		return false;
	Vector target;
	bool toPack = false;
	float mineLeft = -1.0f;
	// (the run goal is only refreshed while it isn't fighting - LsZeHumanTick waits for it: the run it was on, kept)
	bool onRun = now < m_lsZeRunUntil + 120.0f && m_lsZeHoldFor == 0;
	if (onRun)
	{
		Vector toGoal = m_lsZeRunGoal - pev->origin;
		toGoal.z = 0.0f;
		if (toGoal.IsLengthLessThan(150.0f))
			return false;
		float ahead = DotProduct(toGoal.Normalize(), toEnemy.Normalize());
		// (by the walk left, where that's known: a route doubles back - ze_dustwood_lb's goes south, up and round - and the
		// zombie on its heels was "ahead" as the crow flies: the whole pack stood and fought at the top of the first ramp)
		ZeLeftEnsure(m_lsZeRunGoal);
		mineLeft = ZeLeftOf(pev->origin);
		float foeLeft = ZeLeftOf(pEnemy->pev->origin);
		if (mineLeft >= 0.0f && foeLeft >= 0.0f)
			ahead = foeLeft < mineLeft - 60.0f ? 1.0f : -1.0f;
		if (ahead > 0.5f && toEnemy.IsLengthLessThan(500.0f))
		{
			if (crowd)
				return false;	// (in the way, with others: fought together)
			toPack = true;
		}
		else
			target = m_lsZeRunGoal;
	}
	else
		toPack = true;
	if (infectedNear && !crowd)
		toPack = true;
	// (the others further back than it: on, not back into what's chasing them)
	if (toPack && onRun && mineLeft >= 0.0f)
	{
		float packLeft = ZeLeftOf(pack);
		if (packLeft < 0.0f || packLeft > mineLeft + 150.0f)
		{
			toPack = false;
			target = m_lsZeRunGoal;
		}
	}
	if (toPack)
	{
		// (back to the others - not when it's with them already, or alone)
		if (!others || (pack - pev->origin).IsLengthLessThan(250.0f))
			return false;
		target = pack;
	}
	if (!HasPath() || now >= m_lsZeFightPathAt || (m_goalPosition - target).IsLengthGreaterThan(200.0f))
	{
		m_lsZeFightPathAt = now + 1.0f;
		ComputePath(TheNavAreaGrid.GetNearestNavArea(&target), &target, FASTEST_ROUTE);
	}
	if (!HasPath())
		return false;
	if (cv_bot_ls_trace.value > 0.0f)
	{
		static float s_noteAt[MAX_CLIENTS + 1];
		int ni = entindex();
		if (ni >= 1 && ni <= MAX_CLIENTS && (now - s_noteAt[ni] > 1.0f || now < s_noteAt[ni]))
		{
			s_noteAt[ni] = now;
			char note[128];
			int k = Q_min(m_pathIndex, m_pathLength - 1);
			Q_snprintf(note, sizeof(note), "zerun: pack %d run %d left %.0f foe %.0f path %d/%d next %.0f %.0f %.0f at %.0f %.0f", int(toPack), int(onRun), mineLeft, ZeLeftOf(pEnemy->pev->origin),
				m_pathIndex, m_pathLength, m_path[k].pos.x, m_path[k].pos.y, m_path[k].pos.z, m_goalPosition.x, m_goalPosition.y);
			LsTraceNote(note);
		}
	}
	Run();
	if (UpdatePathMovement(NO_SPEED_CHANGE) != PROGRESSING)
		DestroyPath();
	if (toPack && m_lsZeWhy != 5)
	{
		m_lsZeWhy = 5;
		LsWhy(infectedNear ? "ze: someone turned by me: back to the others" : "ze: alone with one in the way: back to the others");
	}
	return true;
}

// The way shut behind the humans - a door that stands open closed, a bridge blown - by the one by its switch, once every
// human is past it (by the walk left to the escape) and none is on it or in it; never with one still to come
bool CCSBot::LsZeShutBehind()
{
	float now = gpGlobals->time;
	for (size_t i = 0; i < s_zeSw.size(); i++)
	{
		ZeSwitch &sw = s_zeSw[i];
		CBaseEntity *pB = sw.behind;
		Vector swAt = ZeSwitchAt(sw);
		if (pB && cv_bot_ls_trace.value > 1.0f && (swAt - pev->origin).IsLengthLessThan(900.0f))
		{
			static float s_chkAt[64];
			if (i < 64 && (now - s_chkAt[i] > 2.0f || now < s_chkAt[i]))
			{
				s_chkAt[i] = now;
				char note[128];
				Q_snprintf(note, sizeof(note), "ze shut-check %s: ready %d open %d dist %.0f door z %.0f-%.0f", STRING(pB->pev->targetname), int(ZeReady(sw)), int(ZeBehindOpen(sw)),
					(swAt - pev->origin).Length(), pB->pev->absmin.z, pB->pev->absmax.z);
				LsTraceNote(note);
			}
		}
		if (!pB || !ZeReady(sw) || (swAt - pev->origin).IsLengthGreaterThan(600.0f))
			continue;
		if (!ZeBehindOpen(sw))
			continue;	// (done, or shut to begin with)
		ZeLeftEnsure(s_zeAt);
		// (its box, where it stands and where it goes to shut)
		Vector lo = pB->pev->absmin, hi = pB->pev->absmax;
		if (!sw.drops)
		{
			Vector lo2 = lo + sw.shift, hi2 = hi + sw.shift;
			lo = Vector(Q_min(lo.x, lo2.x), Q_min(lo.y, lo2.y), Q_min(lo.z, lo2.z));
			hi = Vector(Q_max(hi.x, hi2.x), Q_max(hi.y, hi2.y), Q_max(hi.z, hi2.z));
		}
		// (the walk left from it: least over its top, or its doorway)
		float at = -1.0f;
		for (float x = lo.x - 24.0f; x <= hi.x + 25.0f; x += Q_max(24.0f, (hi.x - lo.x + 48.0f) / 8.0f))
			for (float y = lo.y - 24.0f; y <= hi.y + 25.0f; y += Q_max(24.0f, (hi.y - lo.y + 48.0f) / 8.0f))
			{
				Vector p(x, y, sw.drops ? hi.z : lo.z + 8.0f);
				CNavArea *a = TheNavAreaGrid.GetNavArea(&p, 120.0f);
				if (!a)
					continue;
				Vector c = *a->GetCenter();
				float l = ZeLeftOf(c);
				if (l >= 0.0f && (at < 0.0f || l < at))
					at = l;
			}
		float mine = ZeLeftOf(pev->origin);
		if (cv_bot_ls_trace.value > 1.0f && (at < 0.0f || mine < 0.0f))
		{
			char note[96];
			Q_snprintf(note, sizeof(note), "ze shut %s: no walk known (at %.0f, mine %.0f)", STRING(pB->pev->targetname), at, mine);
			LsTraceNote(note);
		}
		// (a door: which side of it - the switch's side is past it, the way the ones who shut it go. By the walk left alone, a
		// door off the route's own line is never passed: ze_armyescape_b10_v2's start gate, the humans' way through it bent
		// round a breakable beside it. The sides: the nav walked out from the switch, and from the door's far side, neither
		// through the door, 1200 units each - beyond that, the route says)
		if (!sw.drops && (sw.sidesRound != s_zeRoundAt || sw.sidesNav != g_lsNavLoads))
		{
			sw.sidesRound = s_zeRoundAt;
			sw.sidesNav = g_lsNavLoads;
			sw.near.clear();
			sw.far.clear();
			// (the door where it shuts: a plane across its thin side, its span along it)
			Vector slo = pB->pev->absmin + sw.shift, shi = pB->pev->absmax + sw.shift;
			int ax = (shi.x - slo.x) < (shi.y - slo.y) ? 0 : 1, al = 1 - ax;
			float pl = (slo[ax] + shi[ax]) * 0.5f, sgn = swAt[ax] > pl ? 1.0f : -1.0f;
			// (and anything else standing shut: a breakable a trigger breaks - ze_armyescape_b10_v2's start gate has a second
			// gate beside it that only the zombies' button breaks)
			std::vector<std::pair<Vector, Vector>> shut(1, std::make_pair(slo, shi));
			for (CBaseEntity *pE = nullptr; (pE = UTIL_FindEntityByClassname(pE, "func_breakable")) != nullptr;)
				if (pE->pev->solid != SOLID_NOT && pE->pev->health > 0.0f && (pE->pev->spawnflags & SF_BREAK_TRIGGER_ONLY))
					shut.push_back(std::make_pair(pE->pev->absmin, pE->pev->absmax));
			// (a step from one area's middle to the next's through one of those)
			auto through = [&](const Vector &a, const Vector &b) {
				for (auto &w : shut)
				{
					int wx = (w.second.x - w.first.x) < (w.second.y - w.first.y) ? 0 : 1, wl = 1 - wx;
					float wp = (w.first[wx] + w.second[wx]) * 0.5f;
					float da = a[wx] - wp, db = b[wx] - wp;
					if (da * db > 0.0f)
						continue;
					float t = Q_fabs(da) / Q_max(0.01f, Q_fabs(da) + Q_fabs(db));
					float c = a[wl] + (b[wl] - a[wl]) * t, z = a.z + (b.z - a.z) * t;
					if (c > w.first[wl] - 16.0f && c < w.second[wl] + 16.0f && z > w.first.z - 80.0f && z < w.second.z)
						return true;
				}
				return false;
			};
			auto flood = [&](std::vector<CNavArea *> seeds, std::map<CNavArea *, float> &dist, float range) {
				std::vector<CNavArea *> q;
				for (CNavArea *a : seeds)
					if (a)
					{
						dist[a] = 0.0f;
						q.push_back(a);
					}
				for (size_t h = 0; h < q.size(); h++)
				{
					CNavArea *a = q[h];
					for (int d = 0; d < NUM_DIRECTIONS; d++)
						for (int k = 0; k < a->GetAdjacentCount((NavDirType)d); k++)
						{
							CNavArea *b = a->GetAdjacentArea((NavDirType)d, k);
							if (!b || through(*a->GetCenter(), *b->GetCenter()))
								continue;
							float nd = dist[a] + (*b->GetCenter() - *a->GetCenter()).Length();
							if (nd > range || (dist.count(b) && dist[b] <= nd))
								continue;
							dist[b] = nd;
							q.push_back(b);
						}
				}
			};
			// (the two sides: the areas by the door, each side of its plane)
			std::vector<CNavArea *> mine, other;
			for (CNavArea *a : TheNavAreaList)
			{
				const Vector &c = *a->GetCenter();
				const Extent *e = a->GetExtent();
				if (e->lo[al] > shi[al] + 48.0f || e->hi[al] < slo[al] - 48.0f || c.z < slo.z - 80.0f || c.z > shi.z || Q_fabs(c[ax] - pl) > 250.0f)
					continue;
				((c[ax] - pl) * sgn > 0.0f ? mine : other).push_back(a);
			}
			flood(mine, sw.near, 4000.0f);
			flood(other, sw.far, 4000.0f);
			sw.sidesOk = !mine.empty() && !other.empty() && Q_fabs(swAt[ax] - pl) > 16.0f;
			CONSOLE_ECHO("ls_mode ze: %s's two sides: %d areas walked from its switch's side, %d from the other (%d, %d by it) - %s\n", STRING(pB->pev->targetname),
				int(sw.near.size()), int(sw.far.size()), int(mine.size()), int(other.size()), sw.sidesOk ? "used" : "not used");
		}
		// (1 past, -1 not, 0 no telling this way)
		auto side = [&](const Vector &o) -> int {
			if (sw.drops || !sw.sidesOk)
				return 0;
			Vector op = o;
			CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&op);
			// (the side it's the shorter walk from - a way round the door counts as long as it is)
			float dn = a && sw.near.count(a) ? sw.near[a] : 1.0e9f, df = a && sw.far.count(a) ? sw.far[a] : 1.0e9f;
			if (dn > 1.0e8f && df > 1.0e8f)
				return 0;
			return dn < df - 150.0f ? 1 : df < dn - 150.0f ? -1 : 0;
		};
		int mySide = side(pev->origin);
		bool mePast = mySide > 0 || (mySide == 0 && at >= 0.0f && mine >= 0.0f && mine < at - 60.0f);
		if (!mePast)
			continue;
		if (at < 0.0f)
			at = mine >= 0.0f ? mine + 60.0f : 0.0f;
		// (the humans still to come: none, all past - else the near ones coming are waited for, by the past one nearest the
		// switch, a while; one further back is waited for too while the way from it is clear, and given up on only once
		// zombies stand between it and the way - it's lost then, shut out or not)
		std::vector<float> zl;
		for (int k = 1; k <= gpGlobals->maxClients; k++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(k);
			if (UTIL_IsValidPlayer(p) && p->IsAlive() && LsZpSide(k) == LS_ZP_ZOMBIE)
			{
				float l = ZeLeftOf(p->pev->origin);
				if (l >= 0.0f)
					zl.push_back(l);
			}
		}
		int still = 0, close = 0, lost = 0;
		float nearestPast = 1.0e9f;
		int nearestPastI = 0;
		for (int k = 1; k <= gpGlobals->maxClients; k++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(k);
			if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsZpSide(k) != LS_ZP_HUMAN)
				continue;
			float l = ZeLeftOf(p->pev->origin);
			Vector o = p->pev->origin;
			bool in = o.x > lo.x - 80.0f && o.x < hi.x + 80.0f && o.y > lo.y - 80.0f && o.y < hi.y + 80.0f && o.z > lo.z - 100.0f && o.z < hi.z + 120.0f;
			int sd = side(o);
			bool past = !in && (sd > 0 || (sd == 0 && l >= 0.0f && l < at - 60.0f));
			if (past)
			{
				if ((o - swAt).Length() < nearestPast)
				{
					nearestPast = (o - swAt).Length();
					nearestPastI = k;
				}
				continue;
			}
			still++;
			// (near, and coming: its walk left down 150 in the last 15 s - one stuck near isn't waited for for ever; ze_armyescape_b10_v2's
			// bridge stayed up for one human caught on the watchtower's ladders)
			static float s_bestLeft[MAX_CLIENTS + 1], s_droppedAt[MAX_CLIENTS + 1];
			if (k <= MAX_CLIENTS)
			{
				if (now < s_droppedAt[k] || l < 0.0f || l < s_bestLeft[k] - 150.0f || l > s_bestLeft[k] + 600.0f)
				{
					s_bestLeft[k] = l;
					s_droppedAt[k] = now;
				}
			}
			bool coming = k > MAX_CLIENTS || now - s_droppedAt[k] < 15.0f;
			if (in || (l >= 0.0f && l < at + 1500.0f && coming))
			{
				close++;
				continue;
			}
			// (cut off: two zombies or more between it and the way, nearer the way than it, past what it's still to walk)
			int between = 0;
			for (float z : zl)
				between += (l >= 0.0f && z > at && z < l - 150.0f) ? 1 : 0;
			if (l >= 0.0f && between >= 2)
				lost++;
		}
		if (cv_bot_ls_trace.value > 0.0f && nearestPastI == entindex())
		{
			static float s_shutNoteAt[64];
			if (i < 64 && (now - s_shutNoteAt[i] > 3.0f || now < s_shutNoteAt[i]))
			{
				s_shutNoteAt[i] = now;
				char note[128];
				Q_snprintf(note, sizeof(note), "ze shut %s: to come %d (close %d, lost %d), at %.0f, mine %.0f, switch %.0f away", STRING(pB->pev->targetname), still, close,
					lost, at, mine, (swAt - pev->origin).Length());
				LsTraceNote(note);
			}
		}
		if (still > lost)
		{
			// (the near ones are never shut out: waited for 25 s, then left open; the far ones 40 s, then shut on - by whoever's
			// by the switch then, not only the one that waited)
			bool started = sw.waitRound == s_zeRoundAt;
			// (nobody's shut out who might still come: a far one with no zombies between it and the way is waited for, never given
			// up on - shut on after 40 s, ze_armyescape_b10_v2's start gate would have closed ten humans in the spawn)
			bool gaveUp = false;
			(void)started;
			// (waited for: by one, at the switch - one wait a round: a fresh wait each time a new one came by held the run up
			// till the clock ran out)
			if (!gaveUp && nearestPastI != entindex())
				continue;
			if (!started)
			{
				sw.waitRound = s_zeRoundAt;
				sw.waitSince = now;
			}
			sw.waitLast = now;
			if (!gaveUp && (now - sw.waitSince > (close ? 25.0f : 40.0f) || now < sw.waitSince))
				continue;
			if (!gaveUp)
			{
			Vector spot = LsZpOnMeshPublic(swAt);
			if ((spot - pev->origin).IsLengthGreaterThan(90.0f))
				LsModeMove(spot, true);
			if (!IsAttacking())
			{
				Vector c = (lo + hi) * 0.5f;
				SetLookAt("Loner-Strike: ze waiting for the last ones", &c, PRIORITY_LOW, 1.0f);
			}
			LsWhy("ze: waiting at the switch for the last ones");
			return true;
			}
		}
		if (cv_bot_ls_trace.value > 0.0f && sw.claim != entindex())
		{
			char note[96];
			Q_snprintf(note, sizeof(note), "ze: shutting the way behind (%s), all past", STRING(pB->pev->targetname));
			LsTraceNote(note);
		}
		if ((swAt - pev->origin).IsLengthGreaterThan(400.0f))
			continue;
		s_zeShutting = true;
		bool pressed = LsZePress(int(i));
		s_zeShutting = false;
		if (pressed)
		{
			LsWhy(sw.drops ? "ze: blowing the way behind us" : "ze: shutting the door behind us");
			return true;
		}
	}
	return false;
}

// The end goes off now: most of the humans are near it, or one waited long enough by it, or
// the clock is short
bool CCSBot::LsZeEndTime(int si)
{
	ZeSwitch &sw = s_zeSw[si];
	Vector at = ZeSwitchAt(sw);
	float now = gpGlobals->time;
	int humans = 0, near = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(pPlayer) || !pPlayer->IsAlive() || LsZpSide(i) != LS_ZP_HUMAN)
			continue;
		humans++;
		if ((pPlayer->pev->origin - at).IsLengthLessThan(900.0f))
			near++;
	}
	if (near > 0 && sw.firstNear < 0.0f)
		sw.firstNear = now;
	if (near == 0)
		return false;
	float left = CSGameRules() ? CSGameRules()->GetRoundRemainingTime() : 999.0f;
	return near * 10 >= humans * 6 || now - sw.firstNear > 15.0f || left < 100.0f;
}
