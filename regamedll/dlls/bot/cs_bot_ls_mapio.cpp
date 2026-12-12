/*
*
*   Loner-Strike additions to the CZ bots: reading a map's own wiring, the way a player works out a
*   fun map (fun_, jail_ and the like) in a round or two. Nothing here is written for one map: it's
*   all read from the map's entities.
*
*   bot_ls_mapio 1 (0, the default: off; the Fun mode turns it on):
*   - map I/O: what a button does. A func_button / func_rot_button (pressed with use, or shot when it
*     takes damage), or a trigger walked into, is followed through multi_managers, relays and
*     multisources to what it moves: doors, teleports, trigger_changetargets (which rewire a
*     teleport or another button), game_player_equips (guns handed out), player_weaponstrips. Read
*     live each time, so a button some other press "killed" (its target changed to nothing) does
*     nothing, and a rewired one does its new thing.
*   - teleports whose destination changes: every place a trigger_teleport can send you (its own
*     target, and every trigger_changetarget's new target for it) is linked in the nav; a path only
*     goes through the one it sends you to now, while it's on and its master lets it.
*   - gates: a named door (one only a button opens) shut across a way is no way through, till it
*     opens.
*   - equip and strip: where the map hands out which guns (a trigger walked into, firing a
*     game_player_equip; guns lying about, armoury_entity), and where it takes them away
*     (player_weaponstrip): a bot with nothing worth fighting with goes and gets a gun it likes, and
*     one that has a gun keeps out of a strip.
*   - arenas: rooms the map sends you to by teleport. A bot with no fight within reach goes to an
*     arena it can get to (where the fight is, or the one it likes); with none open, it works out
*     which button opens one (doors it opens, teleports it rewires) and presses the one it likes
*     best - the first one there picks the game for everybody. What people picked last time counts
*     a little too. In an arena of HE grenades only, it fights with the Grenade War throws.
*
*   ls_io: what the brain read from this map (server console).
*
*/

#include "precompiled.h"

// (Loner-Strike: drop-in links into a floor-wide teleport that has a floor under it too - Zombie Escape only; 0 off)
cvar_t cv_bot_ls_tele_dropin = { "bot_ls_tele_dropin", "1", FCVAR_SERVER, 1.0f, nullptr };
#include <vector>
#include <algorithm>

cvar_t cv_bot_ls_mapio = { "bot_ls_mapio", "0", FCVAR_SERVER, 0.0f, nullptr };
// (tests: bots pick only arenas whose name or guns have this in them, e.g. "grenades", "shotgun", "he_")
cvar_t cv_bot_ls_mapio_test = { "bot_ls_mapio_test", "", FCVAR_SERVER, 0.0f, nullptr };

extern bool LsDrOn();
extern cvar_t cv_bot_ls_trace;

// bot_ls_mapio 2: teleports only (classic play) - the map's teleports linked in the nav, its traps kept
// out of; none of the Fun mode's buttons, arenas, guns or edge guard
static bool LsIoTelesOnly()
{
	return cv_bot_ls_mapio.value > 1.5f && cv_bot_ls_mapio.value < 2.5f;
}

static bool LsIoFull()
{
	return cv_bot_ls_mapio.value > 0.0f && !LsIoTelesOnly();
}

// (learning a nav: teleport destinations seeded too - LsNavCourse)
bool LsIoLearn()
{
	return LsIoFull();
}

bool LsCourseLearning();	// (cs_bot_ls_deathrun.cpp)

bool LsIoLearnThru(entvars_t *pev)
{
	if (!LsIoLearn() || !LsCourseLearning())
		return false;
	if (!FClassnameIs(pev, "func_train") && !FClassnameIs(pev, "func_wall_toggle"))
		return false;
	// (standing up, as a wall does: a flat one is a platform, a floor)
	return pev->absmax.z - pev->absmin.z >= 40.0f && !FStringNull(pev->targetname);
}

bool LsIoOn()
{
	// (not in a map's first seconds: its mode's settings aren't all in yet - a Deathrun map after a Fun
	// one still had this on, and the nav got the map I/O's teleport links before Deathrun took over)
	return cv_bot_ls_mapio.value > 0.0f && !TheNavAreaList.empty() && gpGlobals->time >= 5.0f && !LsDrOn();
}

namespace LsIo
{

enum { SW_USE, SW_SHOOT, SW_WALK };
// what a gun is to a bot choosing (LSG_* plus a knife and grenades)
enum { G_NONE = 0, G_KNIFE = 1 << 0, G_NADE = 1 << 1, G_PISTOL = 1 << 2, G_DEAGLE = 1 << 3, G_SMG = 1 << 4, G_SHOTGUN = 1 << 5,
	G_RIFLE = 1 << 6, G_SNIPER = 1 << 7, G_MG = 1 << 8, G_ARMOR = 1 << 9 };
const int G_KINDS = 10;
static const char *const s_gName[G_KINDS] = { "knife", "grenades", "pistol", "deagle", "smg", "shotgun", "rifle", "sniper", "mg", "armor" };

struct Box { Vector lo, hi; };

// a button or trigger
struct Switch
{
	EntityHandle<CBaseEntity> ent;
	int kind = SW_USE;
	Vector at;					// the button's middle (a trigger's: its floor middle)
	Vector spot;				// where it's pressed from (on the nav)
	int spotIdx = -1;
	std::vector<std::pair<int, Vector>> near;	// every floor it can be pressed from (area, the point nearest it)
	Box box;
	int presses = 0;			// went down this map
	int humanPresses = 0;		// ...with a person next to it
	float lastHumanAt = -999.0f;
	bool down = false;
	float lastDownAt = -999.0f;	// went down last (anyone)
	float reservedAt = -999.0f;	// a bot pressing it now (the same frame another one might)
	int reservedBy = 0;
};


// a place that hands out guns (or takes them away)
struct Equip
{
	EntityHandle<CBaseEntity> trig;
	Box box;
	Vector at;
	int idx = -1;
	int region = -1;
	int guns = 0;				// G_* bits
	bool strip = false;
	char what[32] = "";
};

// one place a teleport can send you, as a link in the nav
struct TLink
{
	int tele;					// index in s_teles
	int from, to;				// area indexes
	string_t dest;				// the target name that sends you there
	Vector at;					// walked to, in the trigger over the from area
	float extra = 0.0f;			// on top of a short walk: a detour through a room that only sends you back
	int detour = 0;				// (ls_io) 1 walks back, 2 something worth it there, 3 no way out, 4 a way out elsewhere, 5 a detour
};

// where one of a teleport's destinations puts you, and whether it's a way on
enum { L_NAV, L_NEAR, L_CHAIN, L_OFF, L_FALL, L_HURT, L_NONE };
static const char *const s_landName[] = { "on the nav", "beside the nav", "through another teleport", "off the nav", "a fall that kills",
	"into a deadly hurt", "no destination" };
enum { TR_NO, TR_TRAP, TR_DEADLY, TR_DEATH };
enum { W_SPAWN = 1, W_GOAL = 2, W_GUNS = 4, W_PRESS = 8, W_PICKED = 16 };
static const char *const s_trapName[] = { "", "a trap (one way, nothing there)", "a trap (one way, a deadly hurt in there)", "a trap (death on landing)" };

struct Tele
{
	EntityHandle<CBaseEntity> ent;
	std::vector<string_t> dests;
	std::vector<int> land;		// per destination: the area it lands on (-1 none)
	std::vector<int> how;		// ...L_*
	std::vector<int> trap;		// ...TR_*
	std::vector<int> nLinks;	// ...from how many areas
	std::vector<int> why;		// ...not a trap: W_* (what's there), or -1 a way back to a spawn
	bool thin = false;			// a portal sheet in a doorway
	Box reach;					// where a player touches it from
	std::vector<std::pair<int, Vector>> under;	// areas it's walked into from (area, the spot)
	bool dropIn = false;		// fallen into off a ledge
	bool picked = false;		// a button, master or trigger_changetarget decides where (or if) it sends you
};

struct Gate
{
	EntityHandle<CBaseEntity> door;
	std::vector<int> cand;		// areas it can stand across (somewhere it moves to)
	std::vector<char> across;	// ...and where it is now, across which of them (traced against its brushes)
	Vector seenOrigin, seenAngles;
	bool seen = false;
	float seenAt = -1.0f;
};

struct Arena
{
	int region = -1;
	int destIdx = -1;			// an area a teleport lands on
	Vector at;
	int guns = 0;				// what's handed out or lying in it
	char name[32] = "";
	int picked = 0;				// rounds it was played (someone teleported in)
};

static char s_map[64] = "";
static int s_navLoads = -1;
static const void *s_navFront = nullptr;
static size_t s_navSize = 0;
static bool s_ready = false;

static std::vector<CNavArea *> s_areas;
static std::vector<int> s_idx;
static std::vector<std::vector<int>> s_out;		// walking (and ladders)
static std::vector<std::vector<int>> s_tOut;	// teleport links from each area
static std::vector<std::vector<std::pair<int, int>>> s_gateAt;	// gates that can shut each area (gate, its cand slot)
static std::vector<int> s_region;				// walking region (gates open, no teleports)
static std::vector<char> s_deadly, s_stripArea;
static std::vector<Box> s_onHurts;			// (the deadly hurts that are always on, for the drive to keep clear of)
static bool s_anyDeadly = false;
static std::vector<TLink> s_links;
static std::vector<TLink> s_trapLinks;			// teleport links into a trap (not in the nav)
// areas a teleport's trigger is over that it shouldn't walk into: 1 one into a trap or off the nav
// (kept out of if there's another way), 2 a trap's that fills the area (no way)
static std::vector<char> s_teleIn;
static std::vector<char> s_noReturn;			// areas with no way back to a spawn and nothing worth it (a trap on foot)
static int s_pits = 0;
static int s_detours = 0;						// teleport links into a room that only sends you back
struct Pit
{
	int areas = 0, entries = 0;	// areas in it; ways in on foot
	float minDrop = 0.0f, maxDrop = 0.0f;	// how far down those ways in go
	Vector at;
	bool kept = false;			// a fall in, every way: a pit (else the nav missing a way out)
};
static std::vector<Pit> s_pitList;				// rooms with no way back and nothing worth it
static bool s_teleMap = false;					// any teleport linked, or kept out of
static std::vector<Tele> s_teles;
static std::vector<Gate> s_gates;
static std::vector<Switch> s_switches;
static std::vector<Equip> s_equips;
static std::vector<Arena> s_arenas;

static std::vector<int> s_arenaOf;				// region -> arena (-1)
static int s_regions = 0;
static int s_home[2] = { -1, -1 };				// T, CT spawn regions
static int s_lastPick = -1;						// the arena last played (someone teleported into it)
static int s_lastHumanPick = -1;				// ...picked by a person's press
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

static CNavArea *AreaAt(const Vector &pos, float below = 400.0f)
{
	Vector p = pos + Vector(0, 0, 8.0f);
	CNavArea *area = TheNavAreaGrid.GetNavArea(&p, below);
	if (!area)
	{
		area = TheNavAreaGrid.GetNearestNavArea(&p, true);
		if (area && (*area->GetCenter() - p).Make2D().IsLengthGreaterThan(200.0f))
			area = nullptr;
	}
	return area;
}

static bool InBox(const Box &b, const Vector &p, float pad = 0.0f)
{
	return p.x >= b.lo.x - pad && p.x <= b.hi.x + pad && p.y >= b.lo.y - pad && p.y <= b.hi.y + pad && p.z >= b.lo.z - pad && p.z <= b.hi.z + pad;
}

static int GunOf(const char *weapon)
{
	if (!weapon || Q_strnicmp(weapon, "weapon_", 7))
	{
		if (weapon && (!Q_stricmp(weapon, "item_kevlar") || !Q_stricmp(weapon, "item_assaultsuit")))
			return G_ARMOR;
		return G_NONE;
	}
	const char *w = weapon + 7;
	static const struct { const char *n; int g; } table[] = {
		{ "knife", G_KNIFE }, { "hegrenade", G_NADE }, { "flashbang", G_NONE }, { "smokegrenade", G_NONE },
		{ "glock18", G_PISTOL }, { "usp", G_PISTOL }, { "p228", G_PISTOL }, { "fiveseven", G_PISTOL }, { "elite", G_PISTOL },
		{ "deagle", G_DEAGLE }, { "mac10", G_SMG }, { "tmp", G_SMG }, { "mp5navy", G_SMG }, { "ump45", G_SMG }, { "p90", G_SMG },
		{ "m3", G_SHOTGUN }, { "xm1014", G_SHOTGUN }, { "ak47", G_RIFLE }, { "m4a1", G_RIFLE }, { "galil", G_RIFLE }, { "famas", G_RIFLE },
		{ "sg552", G_RIFLE }, { "aug", G_RIFLE }, { "awp", G_SNIPER }, { "scout", G_SNIPER }, { "g3sg1", G_SNIPER }, { "sg550", G_SNIPER },
		{ "m249", G_MG },
	};
	for (auto &t : table)
		if (!Q_stricmp(w, t.n))
			return t.g;
	return G_NONE;
}

static int GunOfArmoury(int item)
{
	switch (item)
	{
	case ARMOURY_MP5NAVY: case ARMOURY_TMP: case ARMOURY_P90: case ARMOURY_MAC10: case ARMOURY_UMP45: return G_SMG;
	case ARMOURY_AK47: case ARMOURY_SG552: case ARMOURY_M4A1: case ARMOURY_AUG: case ARMOURY_FAMAS: case ARMOURY_GALIL: return G_RIFLE;
	case ARMOURY_SCOUT: case ARMOURY_G3SG1: case ARMOURY_AWP: case ARMOURY_SG550: return G_SNIPER;
	case ARMOURY_M3: case ARMOURY_XM1014: return G_SHOTGUN;
	case ARMOURY_M249: return G_MG;
	case ARMOURY_HEGRENADE: return G_NADE;
	case ARMOURY_KEVLAR: case ARMOURY_ASSAULT: return G_ARMOR;
	case ARMOURY_GLOCK18: case ARMOURY_USP: case ARMOURY_ELITE: case ARMOURY_FIVESEVEN: case ARMOURY_P228: return G_PISTOL;
	case ARMOURY_DEAGLE: return G_DEAGLE;
	}
	return G_NONE;
}

// the best of a set of gun bits, as a rank (0 nothing to fight with)
static int Rank(int guns)
{
	if (guns & (G_RIFLE | G_SNIPER | G_MG | G_SHOTGUN | G_SMG))
		return 3;
	if (guns & (G_PISTOL | G_DEAGLE))
		return 2;
	if (guns & G_NADE)
		return 1;
	return 0;
}

// (bot_ls_mapio_test: an arena the test steers to - by its name or a gun handed out in it)
static bool TestAllows(const char *name, int guns)
{
	const char *want = cv_bot_ls_mapio_test.string;
	if (!want || !want[0])
		return true;
	if (name && Q_strstr(name, want))
		return true;
	for (int k = 0; k < G_KINDS; k++)
		if ((guns & (1 << k)) && Q_strstr(s_gName[k], want))
			return true;
	return false;
}

// ---- what a name sets off ---------------------------------------------------------------------

struct Fx
{
	std::vector<CBaseEntity *> movers;					// doors, walls, trains, breakables
	std::vector<CBaseEntity *> teles;					// teleports switched
	std::vector<CBaseEntity *> equips;
	std::vector<CBaseEntity *> hurts;					// deadly trigger_hurts switched (a trap)
	std::vector<std::pair<string_t, string_t>> changes;	// trigger_changetarget: who, to what
	bool strip = false;
	void clear() { movers.clear(); teles.clear(); equips.clear(); hurts.clear(); changes.clear(); strip = false; }
	bool empty() const { return movers.empty() && teles.empty() && equips.empty() && changes.empty() && !strip; }
};

static void Collect(const char *name, int depth, Fx &fx, int &guard)
{
	if (!name || !name[0] || depth > 6 || guard > 256)
		return;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByTargetname(pEnt, name)) != nullptr && guard++ < 256)
	{
		if (pEnt->IsPlayer())
			continue;
		const char *cls = STRING(pEnt->pev->classname);
		const char *target = STRING(pEnt->pev->target);
		bool follow = false;
		if (FStrEq(cls, "multi_manager"))
		{
			CMultiManager *pMM = static_cast<CMultiManager *>(pEnt);
			for (int i = 0; i < pMM->m_cTargets && i < MAX_MM_TARGETS; i++)
			{
				const char *one = STRING(pMM->m_iTargetName[i]);
				if (one && one[0] && Q_strcmp(one, name))
					Collect(one, depth + 1, fx, guard);
			}
			continue;
		}
		if (FStrEq(cls, "trigger_changetarget"))
		{
			fx.changes.push_back(std::make_pair(pEnt->pev->target, string_t(QString::qstring_t(static_cast<CTriggerChangeTarget *>(pEnt)->LsNewTarget()))));
			continue;
		}
		if (FStrEq(cls, "trigger_teleport"))
			fx.teles.push_back(pEnt);
		else if (FStrEq(cls, "trigger_hurt"))
		{
			if (pEnt->pev->dmg >= 50.0f)
				fx.hurts.push_back(pEnt);
		}
		else if (FStrEq(cls, "game_player_equip"))
			fx.equips.push_back(pEnt);
		else if (FStrEq(cls, "player_weaponstrip"))
			fx.strip = true;
		else if (!Q_strncmp(cls, "func_door", 9) || FStrEq(cls, "func_wall_toggle") || FStrEq(cls, "func_breakable") || FStrEq(cls, "func_train")
			|| FStrEq(cls, "func_plat") || FStrEq(cls, "momentary_door"))
		{
			fx.movers.push_back(pEnt);
			follow = true;	// (a door fires its own target as it opens)
		}
		else if (FStrEq(cls, "trigger_relay") || FStrEq(cls, "multisource") || FStrEq(cls, "func_button") || FStrEq(cls, "func_rot_button"))
			follow = true;
		if (follow && target && target[0] && Q_strcmp(target, name))
			Collect(target, depth + 1, fx, guard);
	}
}

static void SwitchFx(const Switch &sw, Fx &fx)
{
	fx.clear();
	CBaseEntity *pEnt = sw.ent;
	if (!pEnt)
		return;
	int guard = 0;
	Collect(STRING(pEnt->pev->target), 0, fx, guard);
}

static bool SwitchReady(const Switch &sw, CBaseEntity *pActivator)
{
	CBaseEntity *pEnt = sw.ent;
	if (!pEnt || FStringNull(pEnt->pev->target))
		return false;
	if (sw.kind == SW_WALK)
		return pEnt->pev->solid != SOLID_NOT && pEnt->pev->nextthink <= gpGlobals->time
			&& UTIL_IsMasterTriggered(static_cast<CBaseToggle *>(pEnt)->m_sMaster, pActivator);
	CBaseToggle *pToggle = static_cast<CBaseToggle *>(pEnt);
	return pToggle->m_toggle_state == TS_AT_BOTTOM && !pToggle->IsLockedByMaster();
}

// ---- gates ---------------------------------------------------------------------------------------

// Across an area's walking height where it is now: lines across the area, traced against the
// mover's own brushes (a box round a set of glass doors is mostly air)
static bool CrossesArea(CBaseEntity *pDoor, const CNavArea *area)
{
	const Extent *e = area->GetExtent();
	Vector c = *area->GetCenter();
	const float heights[] = { 24.0f, 48.0f };
	for (float h : heights)
	{
		float z = c.z + h;
		Vector lines[3][2] = {
			{ Vector(e->lo.x - 2.0f, c.y, z), Vector(e->hi.x + 2.0f, c.y, z) },
			{ Vector(c.x, e->lo.y - 2.0f, z), Vector(c.x, e->hi.y + 2.0f, z) },
			{ Vector(e->lo.x - 2.0f, e->lo.y - 2.0f, z), Vector(e->hi.x + 2.0f, e->hi.y + 2.0f, z) },
		};
		for (auto &l : lines)
		{
			TraceResult tr;
			UTIL_TraceModel(l[0], l[1], point_hull, pDoor->edict(), &tr);
			if (tr.flFraction < 1.0f || tr.fStartSolid || tr.fAllSolid)
				return true;
		}
	}
	return false;
}

// (worked out again only when it's moved)
static void GateLook(Gate &g)
{
	if (g.seenAt == gpGlobals->time)
		return;
	g.seenAt = gpGlobals->time;
	CBaseEntity *pDoor = g.door;
	if (!pDoor)
	{
		g.across.assign(g.cand.size(), 0);
		return;
	}
	if (g.seen && g.seenOrigin == pDoor->pev->origin && g.seenAngles == pDoor->pev->angles && g.across.size() == g.cand.size())
		return;
	g.seen = true;
	g.seenOrigin = pDoor->pev->origin;
	g.seenAngles = pDoor->pev->angles;
	g.across.assign(g.cand.size(), 0);
	if (pDoor->pev->solid == SOLID_NOT)
		return;
	for (size_t k = 0; k < g.cand.size(); k++)
		g.across[k] = CrossesArea(pDoor, s_areas[g.cand[k]]) ? 1 : 0;
}

static bool GateShut(Gate &g)
{
	GateLook(g);
	for (char c : g.across)
		if (c)
			return true;
	return false;
}

// ---- reachability ----------------------------------------------------------------------------------

struct Sim
{
	std::vector<int> open;								// gates taken as open
	std::vector<std::pair<int, string_t>> retarget;		// teleport -> where it'd send you
	std::vector<int> moved;								// movers the press sets off
};

static bool Blocked(int i, const Sim *sim)
{
	for (auto &gk : s_gateAt[i])
	{
		if (sim && std::find(sim->open.begin(), sim->open.end(), gk.first) != sim->open.end())
			continue;
		Gate &g = s_gates[gk.first];
		GateLook(g);
		if (gk.second < int(g.across.size()) && g.across[gk.second])
			return true;
	}
	return false;
}

static bool LinkLive(const TLink &l, const Sim *sim, CBaseEntity *pActivator)
{
	CBaseEntity *pTele = s_teles[l.tele].ent;
	if (!pTele || pTele->pev->solid == SOLID_NOT)
		return false;
	if (!UTIL_IsMasterTriggered(static_cast<CBaseToggle *>(pTele)->m_sMaster, pActivator))
		return false;
	string_t now = pTele->pev->target;
	if (sim)
		for (auto &r : sim->retarget)
			if (r.first == l.tele)
				now = r.second;
	return !FStringNull(now) && !Q_strcmp(STRING(now), STRING(l.dest));
}

// every area it can get to from one, as things are now (or with a press simulated)
// (where the flood came up against a gate, per area: s_entry[i] for the last flood that set it)
static std::vector<std::vector<Vector>> s_entries;

static void Flood(int from, const Sim *sim, CBaseEntity *pActivator, std::vector<char> &seen, bool entries = false)
{
	seen.assign(s_areas.size(), 0);
	if (entries)
	{
		s_entries.resize(s_areas.size());
		for (auto &v : s_entries)
			v.clear();
	}
	if (from < 0)
		return;
	std::vector<int> stack;
	stack.push_back(from);
	seen[from] = 1;
	while (!stack.empty())
	{
		int i = stack.back();
		stack.pop_back();
		for (int j : s_out[i])
		{
			if (seen[j] == 1 || s_deadly[j])
				continue;
			// (up to a shut gate, not past it: a button by it can still be got at)
			if (!s_gateAt[j].empty() && Blocked(j, sim))
			{
				seen[j] = 2;
				if (entries && s_entries[j].size() < 8)
				{
					Vector in;
					s_areas[j]->GetClosestPointOnArea(s_areas[i]->GetCenter(), &in);
					s_entries[j].push_back(in);
				}
				continue;
			}
			seen[j] = 1;
			stack.push_back(j);
		}
		for (int k : s_tOut[i])
		{
			const TLink &l = s_links[k];
			if (seen[l.to] == 1 || !LinkLive(l, sim, pActivator))
				continue;
			seen[l.to] = 1;
			stack.push_back(l.to);
		}
	}
}

// A spot in an area the last flood (with entries) reached: in it, or in one it came up against a gate
// in - on this side of the gate (a straight walk from where it came in, the gate's brushes not in the way)
static bool SpotReached(int idx, const Vector &spot, const std::vector<char> &seen)
{
	if (idx < 0 || !seen[idx])
		return false;
	if (seen[idx] == 1)
		return true;
	if (idx >= int(s_entries.size()))
		return false;
	for (const Vector &in : s_entries[idx])
	{
		bool clear = true;
		for (auto &gk : s_gateAt[idx])
		{
			Gate &g = s_gates[gk.first];
			CBaseEntity *pDoor = g.door;
			if (!pDoor || gk.second >= int(g.across.size()) || !g.across[gk.second])
				continue;
			TraceResult tr;
			UTIL_TraceModel(in + Vector(0, 0, 36.0f), spot + Vector(0, 0, 36.0f), point_hull, pDoor->edict(), &tr);
			if (tr.flFraction < 1.0f || tr.fStartSolid)
			{
				clear = false;
				break;
			}
		}
		if (clear)
			return true;
	}
	return false;
}

// ---- building it from the map ----------------------------------------------------------------------

static bool Targeted(const char *name);

// The deadly floors: a trigger_hurt that kills and is on for good - its name doesn't matter (fun_wall's
// "death" under the whole map), but one the map switches (something fires its name: a timed laser, a
// trap a button springs) or that starts off is a trap, not the floor. (Deathrun reads its own.)
static void DeadlyHurts(std::vector<Box> &out)
{
	out.clear();
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
	{
		if (pEnt->pev->dmg < 50.0f || (pEnt->pev->spawnflags & 2) || pEnt->pev->solid == SOLID_NOT)
			continue;
		if (!FStringNull(pEnt->pev->targetname) && Targeted(STRING(pEnt->pev->targetname)))
			continue;
		Box b;
		b.lo = pEnt->pev->origin + pEnt->pev->mins;
		b.hi = pEnt->pev->origin + pEnt->pev->maxs;
		out.push_back(b);
	}
}

static void ResetBots();

static Box EntBox(CBaseEntity *pEnt)
{
	Box b;
	b.lo = pEnt->pev->absmin;
	b.hi = pEnt->pev->absmax;
	return b;
}

// Something fires this name: an entity targets it, or a multi_manager has it among its targets
static bool Targeted(const char *name)
{
	if (!name || !name[0])
		return false;
	if (UTIL_FindEntityByString(nullptr, "target", name))
		return true;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "multi_manager")) != nullptr)
	{
		CMultiManager *pMM = static_cast<CMultiManager *>(pEnt);
		for (int i = 0; i < pMM->m_cTargets && i < MAX_MM_TARGETS; i++)
			if (!Q_strcmp(STRING(pMM->m_iTargetName[i]), name))
				return true;
	}
	return false;
}

// A deadly trigger_hurt on now (named ones too: on unless something switched it off)
static bool HurtOn(CBaseEntity *pEnt)
{
	return pEnt->pev->dmg >= 50.0f && pEnt->pev->solid != SOLID_NOT;
}

// In a deadly trigger_hurt that's on now (a gun lying in one is a lure)
static std::vector<EntityHandle<CBaseEntity>> s_hurtEnts;
static bool InDeadlyHurt(const Vector &p)
{
	for (auto &h : s_hurtEnts)
	{
		CBaseEntity *pH = h;
		if (pH && HurtOn(pH) && InBox(EntBox(pH), p, 16.0f))
			return true;
	}
	return false;
}

// Where a teleport destination puts you: the destination is where your feet go, and you fall from
// there to the floor below - through another teleport's trigger on the way, on to where that one sends
// you. The area there (-1: none it can use) and how (L_*): on the nav, or the nearest floor beside it a
// player walks to; none - off the nav, a fall that kills, a deadly hurt
static int Land(const Vector &dest, CBaseEntity *pFrom, int depth, int *how)
{
	*how = L_OFF;
	if (depth > 3)
		return -1;
	Vector top = dest + Vector(0, 0, HalfHumanHeight + 1.0f);
	TraceResult tr;
	UTIL_TraceHull(top, top - Vector(0, 0, 8192.0f), ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f)
	{
		UTIL_TraceLine(top, top - Vector(0, 0, 8192.0f), ignore_monsters, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			return -1;
		tr.vecEndPos.z += HalfHumanHeight;
	}
	float feet = tr.vecEndPos.z - HalfHumanHeight;
	// (through another teleport on the way down: the first it falls into)
	CBaseEntity *pNext = nullptr;
	CBaseEntity *pT = nullptr;
	while ((pT = UTIL_FindEntityByClassname(pT, "trigger_teleport")) != nullptr)
	{
		if (pT->pev->solid == SOLID_NOT || FStringNull(pT->pev->target))
			continue;
		const Vector &lo = pT->pev->absmin, &hi = pT->pev->absmax;
		if (hi.x < dest.x - 16.0f || lo.x > dest.x + 16.0f || hi.y < dest.y - 16.0f || lo.y > dest.y + 16.0f || hi.z < feet || lo.z > dest.z + HumanHeight)
			continue;
		if (!pNext || hi.z > pNext->pev->absmax.z)
			pNext = pT;
	}
	if (pNext)
	{
		// (back into the one it came through: round and round)
		if (pNext == pFrom)
			return -1;
		CBaseEntity *pDest = UTIL_FindEntityByTargetname(nullptr, STRING(pNext->pev->target));
		if (!pDest)
			return -1;
		int to = Land(pDest->pev->origin, pNext, depth + 1, how);
		if (to >= 0)
			*how = L_CHAIN;
		return to;
	}
	// (a teleport stops you dead: only the fall from the destination counts - a fall speed past
	// MAX_PLAYER_FATAL_FALL_SPEED kills)
	float g = Q_max(100.0f, CVAR_GET_FLOAT("sv_gravity"));
	if (dest.z - feet > MAX_PLAYER_FATAL_FALL_SPEED * MAX_PLAYER_FATAL_FALL_SPEED / (2.0f * g))
	{
		*how = L_FALL;
		return -1;
	}
	Vector foot(dest.x, dest.y, feet);
	CBaseEntity *pHurt = nullptr;
	while ((pHurt = UTIL_FindEntityByClassname(pHurt, "trigger_hurt")) != nullptr)
	{
		if (!HurtOn(pHurt))
			continue;
		const Vector &lo = pHurt->pev->absmin, &hi = pHurt->pev->absmax;
		if (foot.x >= lo.x - 16.0f && foot.x <= hi.x + 16.0f && foot.y >= lo.y - 16.0f && foot.y <= hi.y + 16.0f && foot.z + HumanHeight >= lo.z && foot.z <= hi.z + 2.0f)
		{
			*how = L_HURT;
			return -1;
		}
	}
	CNavArea *area = TheNavAreaGrid.GetNavArea(&foot, 24.0f);
	if (area && Index(area) >= 0)
	{
		*how = L_NAV;
		return Index(area);
	}
	// (just off it: the nearest floor a step up or a short drop away, nothing solid between)
	int best = -1;
	float bestD = 200.0f;
	for (size_t i = 0; i < s_areas.size(); i++)
	{
		Vector p;
		s_areas[i]->GetClosestPointOnArea(&foot, &p);
		float d = (p - foot).Make2D().Length();
		if (d >= bestD || p.z > feet + 20.0f || p.z < feet - 60.0f)
			continue;
		TraceResult tw;
		UTIL_TraceLine(foot + Vector(0, 0, 30.0f), p + Vector(0, 0, 30.0f), ignore_monsters, nullptr, &tw);
		if (tw.flFraction < 1.0f || tw.fStartSolid)
			continue;
		UTIL_TraceLine(foot + Vector(0, 0, 60.0f), p + Vector(0, 0, 60.0f), ignore_monsters, nullptr, &tw);
		if (tw.flFraction < 1.0f || tw.fStartSolid)
			continue;
		bestD = d;
		best = int(i);
	}
	if (best >= 0)
		*how = L_NEAR;
	return best;
}

static void Build()
{
	s_ready = false;
	ResetBots();
	s_areas.clear();
	s_idx.clear();
	s_out.clear();
	s_tOut.clear();
	s_gateAt.clear();
	s_region.clear();
	s_deadly.clear();
	s_onHurts.clear();
	s_stripArea.clear();
	s_links.clear();
	s_trapLinks.clear();
	s_teleIn.clear();
	s_noReturn.clear();
	s_pitList.clear();
	s_pits = 0;
	s_detours = 0;
	s_teleMap = false;
	s_teles.clear();
	s_gates.clear();
	s_switches.clear();
	s_equips.clear();
	s_arenas.clear();
	s_arenaOf.clear();
	s_regions = 0;
	s_home[0] = s_home[1] = -1;
	s_lastPick = s_lastHumanPick = -1;

	unsigned int maxId = 0;
	for (CNavArea *area : TheNavAreaList)
	{
		maxId = Q_max(maxId, area->GetID());
		s_areas.push_back(area);
	}
	size_t n = s_areas.size();
	if (!n)
		return;
	s_idx.assign(maxId + 1, -1);
	for (size_t i = 0; i < n; i++)
		s_idx[s_areas[i]->GetID()] = int(i);
	s_out.assign(n, std::vector<int>());
	s_tOut.assign(n, std::vector<int>());
	s_gateAt.assign(n, std::vector<std::pair<int, int>>());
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

	std::vector<Box> hurts;
	DeadlyHurts(hurts);
	s_hurtEnts.clear();
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
			if (pEnt->pev->dmg >= 50.0f)
				s_hurtEnts.push_back(EntityHandle<CBaseEntity>(pEnt));
	}
	s_deadly.assign(n, 0);
	for (size_t i = 0; i < n; i++)
	{
		const Vector *c = s_areas[i]->GetCenter();
		for (const Box &b : hurts)
			if (c->x >= b.lo.x && c->x <= b.hi.x && c->y >= b.lo.y && c->y <= b.hi.y && c->z <= b.hi.z + 2.0f && c->z + HumanHeight >= b.lo.z - 2.0f)
				s_deadly[i] = 1;
	}
	s_onHurts = hurts;
	s_anyDeadly = std::count(s_deadly.begin(), s_deadly.end(), 1) > 0;

	// gates: a door only something else opens (it has a name, or opens on use only), or a wall that
	// comes and goes - each with the areas it can stand across
	{
		const char *classes[] = { "func_door", "func_door_rotating", "func_wall_toggle", "func_train" };
		for (const char *cls : classes)
		{
			CBaseEntity *pDoor = nullptr;
			while ((pDoor = UTIL_FindEntityByClassname(pDoor, cls)) != nullptr)
			{
				bool wall = FStrEq(cls, "func_wall_toggle") || FStrEq(cls, "func_train");
				if (FStrEq(cls, "func_train") && (FStringNull(pDoor->pev->targetname) || pDoor->pev->absmax.z - pDoor->pev->absmin.z < 40.0f))
					continue;	// (a train that's a platform, or one nothing starts: not a gate)
				if (!wall && FStringNull(pDoor->pev->targetname))
					continue;
				Gate g;
				g.door = pDoor;
				bool rotating = FStrEq(cls, "func_door_rotating");
				Box lo = EntBox(pDoor), hi = lo;
				if (!wall && !rotating)
				{
					CBaseToggle *pT = static_cast<CBaseToggle *>(pDoor);
					Vector move = pT->m_vecPosition2 - pT->m_vecPosition1;
					if (move.Length() < 4096.0f)
					{
						hi.lo = hi.lo + move;
						hi.hi = hi.hi + move;
						if (pT->m_toggle_state == TS_AT_TOP)
						{
							hi.lo = lo.lo - move;
							hi.hi = lo.hi - move;
						}
					}
				}
				std::vector<Box> cands;
				cands.push_back(lo);
				cands.push_back(hi);
				// (a train: wherever its corners take it)
				if (FStrEq(cls, "func_train"))
				{
					Vector half = (pDoor->pev->absmax - pDoor->pev->absmin) * 0.5f;
					CBaseEntity *pCorner = FStringNull(pDoor->pev->target) ? nullptr : UTIL_FindEntityByTargetname(nullptr, STRING(pDoor->pev->target));
					for (int c = 0; c < 16 && pCorner; c++)
					{
						Box at;
						at.lo = pCorner->pev->origin - half;
						at.hi = pCorner->pev->origin + half;
						cands.push_back(at);
						at.lo = pDoor->pev->absmin + (pCorner->pev->origin - pDoor->pev->origin);
						at.hi = pDoor->pev->absmax + (pCorner->pev->origin - pDoor->pev->origin);
						cands.push_back(at);
						if (FStringNull(pCorner->pev->target))
							break;
						CBaseEntity *pNext = UTIL_FindEntityByTargetname(nullptr, STRING(pCorner->pev->target));
						if (pNext == pCorner)
							break;
						pCorner = pNext;
					}
				}
				int gi = int(s_gates.size()), any = 0;
				for (size_t i = 0; i < n; i++)
				{
					const Extent *e = s_areas[i]->GetExtent();
					for (const Box &bx : cands)
					{
						const Box *b = &bx;
						if (b->hi.x < e->lo.x || b->lo.x > e->hi.x || b->hi.y < e->lo.y || b->lo.y > e->hi.y)
							continue;
						float z0 = Q_min(e->lo.z, e->hi.z) + 20.0f, z1 = Q_max(e->lo.z, e->hi.z) + HumanHeight - 8.0f;
						if (b->hi.z <= z0 || b->lo.z >= z1)
							continue;
						s_gateAt[i].push_back(std::make_pair(gi, int(g.cand.size())));
						g.cand.push_back(int(i));
						any++;
						break;
					}
				}
				if (any)
					s_gates.push_back(g);
			}
		}
	}

	// teleports: every place each can send you (its own target, and what trigger_changetargets
	// change it to): where you land, and the areas under its trigger - linked in the nav further down,
	// once the one-way rooms with nothing in them (traps) are known
	std::vector<TLink> cand;
	{
		CBaseEntity *pTele = nullptr;
		while ((pTele = UTIL_FindEntityByClassname(pTele, "trigger_teleport")) != nullptr)
		{
			Tele t;
			t.ent = pTele;
			if (!FStringNull(pTele->pev->target))
				t.dests.push_back(pTele->pev->target);
			if (!FStringNull(pTele->pev->targetname))
			{
				CBaseEntity *pCt = nullptr;
				while ((pCt = UTIL_FindEntityByClassname(pCt, "trigger_changetarget")) != nullptr)
				{
					string_t nt = string_t(QString::qstring_t(static_cast<CTriggerChangeTarget *>(pCt)->LsNewTarget()));
					if (FStringNull(nt) || Q_strcmp(STRING(pCt->pev->target), STRING(pTele->pev->targetname)))
						continue;
					bool have = false;
					for (string_t d : t.dests)
						have |= !Q_strcmp(STRING(d), STRING(nt));
					if (!have)
						t.dests.push_back(nt);
				}
			}
			if (t.dests.empty())
				continue;
			int ti = int(s_teles.size());
			Vector lo = pTele->pev->absmin, hi = pTele->pev->absmax;
			// (where it sends you is up to the map's buttons: a rewired one, one with a master, one something
			// switches - an arena the map picks)
			t.picked = t.dests.size() > 1 || !FStringNull(static_cast<CBaseToggle *>(pTele)->m_sMaster)
				|| (!FStringNull(pTele->pev->targetname) && Targeted(STRING(pTele->pev->targetname)));
			// (a portal in a doorway is a sheet a few units deep, often on the seam between two areas: a
			// player touches it from half his width either side)
			t.thin = hi.x - lo.x < 32.0f || hi.y - lo.y < 32.0f;
			t.reach.lo = lo;
			t.reach.hi = hi;
			if (t.thin)
				for (int ax = 0; ax < 2; ax++)
					if (hi[ax] - lo[ax] < 32.0f)
					{
						t.reach.lo[ax] -= 16.0f;
						t.reach.hi[ax] += 16.0f;
					}
			// the areas under it (where a path walks into it)
			const Vector tc = (lo + hi) * 0.5f;
			for (size_t i = 0; i < n && t.under.size() < 17; i++)
			{
				const Extent *e = s_areas[i]->GetExtent();
				const Vector *c = s_areas[i]->GetCenter();
				const Box &r = t.reach;
				if (e->hi.x < r.lo.x || e->lo.x > r.hi.x || e->hi.y < r.lo.y || e->lo.y > r.hi.y)
					continue;
				float ox = Q_min(e->hi.x, r.hi.x) - Q_max(e->lo.x, r.lo.x), oy = Q_min(e->hi.y, r.hi.y) - Q_max(e->lo.y, r.lo.y);
				Vector at;
				if (!t.thin)
				{
					if (c->z < lo.z - 72.0f || c->z > hi.z || ox < 16.0f || oy < 16.0f)
						continue;
					at = Vector(tc.x, tc.y, c->z);
					if (at.x < e->lo.x || at.x > e->hi.x || at.y < e->lo.y || at.y > e->hi.y)
						at = Vector((Q_max(e->lo.x, lo.x) + Q_min(e->hi.x, hi.x)) * 0.5f, (Q_max(e->lo.y, lo.y) + Q_min(e->hi.y, hi.y)) * 0.5f, c->z);
				}
				else
				{
					// (a thin one: the floor by it within a player's height of it, nothing solid between)
					bool xThin = hi.x - lo.x < 32.0f, yThin = hi.y - lo.y < 32.0f;
					if ((xThin ? ox < 4.0f : ox < 16.0f) || (yThin ? oy < 4.0f : oy < 16.0f))
						continue;
					Vector p;
					s_areas[i]->GetClosestPointOnArea(&tc, &p);
					if (p.z < lo.z - 72.0f || p.z > hi.z)
						continue;
					Vector into(tc.x, tc.y, Q_min(Q_max(p.z + 36.0f, lo.z + 1.0f), hi.z - 1.0f));
					TraceResult tr;
					UTIL_TraceLine(p + Vector(0, 0, 36.0f), into, ignore_monsters, nullptr, &tr);
					if (tr.flFraction < 1.0f || tr.fStartSolid)
						continue;
					at = Vector(tc.x, tc.y, p.z);	// (walked into: its middle)
				}
				t.under.push_back(std::make_pair(int(i), at));
			}
			// (none: one hanging in the air under a ledge, fallen into - the ledges it's in a running
			// fall's reach of, open air between; the nearest few)
			// (Loner-Strike: and the same for a floor-wide one with floor under it that's no way in - a pit's
			// floor nobody walks to: ze_mario_tower_lg's teleport onto the far side of its clip wall is a sheet
			// over a pit, dropped onto from the walkway beside it, and was "not reached from any floor")
			bool underWalked = !t.under.empty();
			if (t.under.empty() || (!t.thin && cv_bot_ls_tele_dropin.value > 0.0f && LsZeOn()))
			{
				std::vector<std::pair<float, int>> drops;
				for (size_t i = 0; i < n; i++)
				{
					const Extent *e = s_areas[i]->GetExtent();
					Vector p;
					s_areas[i]->GetClosestPointOnArea(&tc, &p);
					float h = p.z - hi.z;
					if (h < 16.0f)
						continue;
					float gx = Q_max(0.0f, Q_max(lo.x - e->hi.x, e->lo.x - hi.x)), gy = Q_max(0.0f, Q_max(lo.y - e->hi.y, e->lo.y - hi.y));
					float gap = sqrtf(gx * gx + gy * gy);
					// (right over it, the floor's in the way; and no further than a run off the edge carries)
					if (gap < 1.0f || gap > Q_min(400.0f, 200.0f * sqrtf(2.0f * h / 800.0f)))
						continue;
					// (off the edge level, over its nearest side, then straight down into it)
					Vector over(Q_min(Q_max(p.x, lo.x), hi.x), Q_min(Q_max(p.y, lo.y), hi.y), p.z + 36.0f);
					TraceResult tr;
					UTIL_TraceLine(p + Vector(0, 0, 36.0f), over, ignore_monsters, nullptr, &tr);
					if (tr.flFraction < 1.0f || tr.fStartSolid)
						continue;
					UTIL_TraceLine(over, Vector(over.x, over.y, hi.z), ignore_monsters, nullptr, &tr);
					if (tr.flFraction < 1.0f || tr.fStartSolid)
						continue;
					drops.push_back(std::make_pair(gap, int(i)));
				}
				std::sort(drops.begin(), drops.end());
				size_t before = t.under.size();
				for (size_t d = 0; d < drops.size() && d < 4; d++)
				{
					bool have = false;
					for (auto &u : t.under)
						have = have || u.first == drops[d].second;
					if (!have)
						t.under.push_back(std::make_pair(drops[d].second, Vector(tc.x, tc.y, hi.z)));
				}
				t.dropIn = t.under.size() > before || (!underWalked && !t.under.empty());
			}
			for (string_t dname : t.dests)
			{
				int how = L_NONE, to = -1;
				CBaseEntity *pDest = UTIL_FindEntityByTargetname(nullptr, STRING(dname));
				if (pDest)
					to = Land(pDest->pev->origin, pTele, 0, &how);
				t.land.push_back(to);
				t.how.push_back(how);
				t.trap.push_back(TR_NO);
				t.why.push_back(0);
				t.nLinks.push_back(0);
				if (to < 0)
					continue;
				int linked = 0;
				for (auto &u : t.under)
				{
					if (u.first == to || linked >= 16)
						continue;
					TLink l;
					l.tele = ti;
					l.from = u.first;
					l.to = to;
					l.dest = dname;
					l.at = u.second;
					cand.push_back(l);
					linked++;
				}
				t.nLinks.back() = linked;
			}
			s_teles.push_back(t);
		}
	}

	// walking regions (gates open, no teleports): the spawns, and the rooms teleports send you to
	s_region.assign(n, -1);
	for (size_t s = 0; s < n; s++)
	{
		if (s_region[s] >= 0)
			continue;
		int r = s_regions++;
		std::vector<int> stack(1, int(s));
		s_region[s] = r;
		while (!stack.empty())
		{
			int i = stack.back();
			stack.pop_back();
			for (int j : s_out[i])
				if (s_region[j] < 0)
				{
					s_region[j] = r;
					stack.push_back(j);
				}
		}
	}
	CBaseEntity *pStart = UTIL_FindEntityByClassname(nullptr, "info_player_deathmatch");
	if (pStart)
		s_home[0] = Index(AreaAt(pStart->pev->origin, 450.0f));
	pStart = UTIL_FindEntityByClassname(nullptr, "info_player_start");
	if (pStart)
		s_home[1] = Index(AreaAt(pStart->pev->origin, 450.0f));
	for (int &h : s_home)
		h = h >= 0 ? s_region[h] : -1;

	// equips and strips: triggers walked into that hand out guns or take them away
	{
		const char *classes[] = { "trigger_multiple", "trigger_once" };
		for (const char *cls : classes)
		{
			CBaseEntity *pTrig = nullptr;
			while ((pTrig = UTIL_FindEntityByClassname(pTrig, cls)) != nullptr)
			{
				if (FStringNull(pTrig->pev->target))
					continue;
				Fx fx;
				int guard = 0;
				Collect(STRING(pTrig->pev->target), 0, fx, guard);
				if (fx.equips.empty() && !fx.strip)
					continue;
				Equip q;
				q.trig = pTrig;
				q.box = EntBox(pTrig);
				q.at = (q.box.lo + q.box.hi) * 0.5f;
				q.strip = fx.strip;
				for (CBaseEntity *pEq : fx.equips)
				{
					CGamePlayerEquip *pE = static_cast<CGamePlayerEquip *>(pEq);
					for (int k = 0; k < MAX_EQUIP; k++)
					{
						string_t w = pE->LsWeaponName(k);
						if (FStringNull(w))
							continue;
						int g = GunOf(STRING(w));
						q.guns |= g;
						if (g && g != G_ARMOR && Q_strlen(q.what) + Q_strlen(STRING(w)) < sizeof(q.what) - 2)
						{
							if (q.what[0])
								Q_strlcat(q.what, " ");
							Q_strlcat(q.what, STRING(w) + (Q_strnicmp(STRING(w), "weapon_", 7) ? 0 : 7));
						}
					}
				}
				CNavArea *area = AreaAt(Vector(q.at.x, q.at.y, q.box.lo.z + 4.0f), 200.0f);
				q.idx = Index(area);
				if (q.idx < 0)
					continue;
				q.region = s_region[q.idx];
				s_equips.push_back(q);
			}
		}
	}
	s_stripArea.assign(n, 0);
	for (const Equip &q : s_equips)
	{
		if (!q.strip)
			continue;
		for (size_t i = 0; i < n; i++)
		{
			const Extent *e = s_areas[i]->GetExtent();
			const Vector *c = s_areas[i]->GetCenter();
			if (e->hi.x < q.box.lo.x || e->lo.x > q.box.hi.x || e->hi.y < q.box.lo.y || e->lo.y > q.box.hi.y || c->z < q.box.lo.z - 40.0f || c->z > q.box.hi.z)
				continue;
			s_stripArea[i] = 1;
		}
	}

	// traps: a teleport into a room with no way back to the rest of the map (no walk, ladder or
	// teleport out to a spawn - a gate counts as open, a button opens it) and nothing in it worth going
	// for (an objective, a spawn, guns, a button that does something, an arena the map's buttons pick)
	// isn't a way on; nor one that lands you in a deadly hurt or a fall that kills. Worked out once here,
	// from the map's own entities
	{
		// every area a way to a spawn leads from (back along walks, ladders and teleports)
		std::vector<std::vector<int>> in(n);
		for (size_t i = 0; i < n; i++)
			for (int j : s_out[i])
				in[j].push_back(int(i));
		std::vector<std::vector<int>> cOut(n);
		for (const TLink &l : cand)
		{
			in[l.to].push_back(l.from);
			cOut[l.from].push_back(l.to);
		}
		std::vector<char> home(n, 0), worth(n, 0), hurt(n, 0);
		std::vector<int> stack;
		const char *spawns[] = { "info_player_start", "info_player_deathmatch", "info_vip_start" };
		for (const char *cls : spawns)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
			{
				int a = Index(AreaAt(pEnt->pev->origin, 450.0f));
				if (a >= 0 && !home[a])
				{
					home[a] = 1;
					worth[a] |= W_SPAWN;
					stack.push_back(a);
				}
			}
		}
		while (!stack.empty())
		{
			int i = stack.back();
			stack.pop_back();
			for (int j : in[i])
				if (!home[j] && !s_deadly[j])
				{
					home[j] = 1;
					stack.push_back(j);
				}
		}
		// what's worth going to: objectives, guns, buttons that do something
		const char *points[] = { "info_bomb_target", "hostage_entity", "info_hostage_rescue", "armoury_entity" };
		for (const char *cls : points)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
			{
				int a = Index(AreaAt(pEnt->pev->origin, 200.0f));
				if (a >= 0)
					worth[a] |= FStrEq(cls, "armoury_entity") ? W_GUNS : W_GOAL;
			}
		}
		for (const Equip &q : s_equips)
			if (!q.strip && q.guns && q.idx >= 0)
				worth[q.idx] |= W_GUNS;
		std::vector<Box> boxes;		// (objectives, then buttons from nGoals on)
		const char *zones[] = { "func_bomb_target", "func_hostage_rescue", "func_vip_safetyzone", "func_escapezone" };
		for (const char *cls : zones)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
				boxes.push_back(EntBox(pEnt));
		}
		size_t nGoals = boxes.size();
		const char *presses[] = { "func_button", "func_rot_button", "trigger_multiple", "trigger_once" };
		for (const char *cls : presses)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
			{
				if (FStringNull(pEnt->pev->target))
					continue;
				Fx fx;
				int guard = 0;
				Collect(STRING(pEnt->pev->target), 0, fx, guard);
				if (fx.movers.empty() && fx.teles.empty() && fx.changes.empty() && fx.equips.empty())
					continue;
				Box b = EntBox(pEnt);
				b.lo = b.lo - Vector(48.0f, 48.0f, 72.0f);
				b.hi = b.hi + Vector(48.0f, 48.0f, 8.0f);
				boxes.push_back(b);
			}
		}
		std::vector<Box> hurts;
		CBaseEntity *pHurt = nullptr;
		while ((pHurt = UTIL_FindEntityByClassname(pHurt, "trigger_hurt")) != nullptr)
			if (HurtOn(pHurt))
				hurts.push_back(EntBox(pHurt));
		for (size_t i = 0; i < n; i++)
		{
			const Extent *e = s_areas[i]->GetExtent();
			const Vector *c = s_areas[i]->GetCenter();
			for (size_t bi = 0; bi < boxes.size(); bi++)
			{
				const Box &b = boxes[bi];
				if (e->hi.x >= b.lo.x && e->lo.x <= b.hi.x && e->hi.y >= b.lo.y && e->lo.y <= b.hi.y && c->z <= b.hi.z + 16.0f && c->z + HumanHeight >= b.lo.z)
					worth[i] |= bi < nGoals ? W_GOAL : W_PRESS;
			}
			for (const Box &b : hurts)
				if (c->x >= b.lo.x && c->x <= b.hi.x && c->y >= b.lo.y && c->y <= b.hi.y && c->z <= b.hi.z + 2.0f && c->z + HumanHeight >= b.lo.z - 2.0f)
					hurt[i] = 1;
		}
		// rooms dropped or walked into on foot and never left: no way back to a spawn, nothing worth it
		// reached from there - never walked into from outside (a pit, a cage behind a one-way drop).
		// Only on a nav that mostly gets back to the spawns (a broken or half-learned one would wall off
		// half the map)
		{
			std::vector<char> reachWorth(n, 0);
			for (size_t i = 0; i < n; i++)
				if (worth[i])
				{
					reachWorth[i] = 1;
					stack.push_back(int(i));
				}
			while (!stack.empty())
			{
				int i = stack.back();
				stack.pop_back();
				for (int j : in[i])
					if (!reachWorth[j])
					{
						reachWorth[j] = 1;
						stack.push_back(j);
					}
			}
			int homes = 0, pits = 0;
			for (size_t i = 0; i < n; i++)
				homes += home[i] ? 1 : 0;
			s_noReturn.assign(n, 0);
			s_pitList.clear();
			if (homes * 2 >= int(n))
			{
				// each such room on its own, and how it's got into on foot: only a fall in (a drop too high to
				// jump back up) makes it a pit - one walked into on the level is the nav missing the way
				// back (a jump or a ladder it didn't learn), not the map
				std::vector<int> comp(n, -1);
				for (size_t s0 = 0; s0 < n; s0++)
				{
					if (home[s0] || reachWorth[s0] || comp[s0] >= 0)
						continue;
					Pit pit;
					int c = int(s_pitList.size());
					std::vector<int> members(1, int(s0));
					comp[s0] = c;
					for (size_t mi = 0; mi < members.size(); mi++)
					{
						int i = members[mi];
						for (int j : s_out[i])
							if (comp[j] < 0 && !home[j] && !reachWorth[j])
							{
								comp[j] = c;
								members.push_back(j);
							}
						for (int j : in[i])
							if (comp[j] < 0 && !home[j] && !reachWorth[j])
							{
								comp[j] = c;
								members.push_back(j);
							}
					}
					pit.areas = int(members.size());
					pit.at = *s_areas[s0]->GetCenter();
					for (int i : members)
						for (int j : in[i])
						{
							if (comp[j] == c || std::find(s_out[j].begin(), s_out[j].end(), i) == s_out[j].end())
								continue;	// (inside it, or a teleport in)
							float drop = s_areas[j]->GetCenter()->z - s_areas[i]->GetCenter()->z;
							if (!pit.entries || drop < pit.minDrop)
								pit.minDrop = drop;
							if (!pit.entries || drop > pit.maxDrop)
								pit.maxDrop = drop;
							pit.entries++;
						}
					pit.kept = pit.entries > 0 && pit.minDrop >= 60.0f;
					if (pit.kept)
						for (int i : members)
						{
							s_noReturn[i] = 1;
							pits++;
						}
					s_pitList.push_back(pit);
				}
			}
			s_pits = pits;
		}
		// each landing: back to a spawn from there, or something worth it in the room (one look per area)
		std::vector<int> verdict(n, -1), whyOf(n, 0);
		std::vector<char> seen;
		for (Tele &t : s_teles)
			for (size_t k = 0; k < t.dests.size(); k++)
			{
				int to = t.land[k];
				if (to < 0)
				{
					if (t.how[k] == L_FALL || t.how[k] == L_HURT)
						t.trap[k] = TR_DEATH;
					continue;
				}
				if (s_deadly[to])
				{
					t.trap[k] = TR_DEATH;
					continue;
				}
				if (home[to] || t.picked)
				{
					t.why[k] = home[to] ? -1 : W_PICKED;
					continue;
				}
				if (verdict[to] < 0)
				{
					int any = 0;
					bool deadly = false;
					seen.assign(n, 0);
					stack.assign(1, to);
					seen[to] = 1;
					while (!stack.empty() && !any)
					{
						int i = stack.back();
						stack.pop_back();
						any |= worth[i];
						deadly |= hurt[i] != 0;
						for (int j : s_out[i])
							if (!seen[j])
							{
								seen[j] = 1;
								stack.push_back(j);
							}
						for (int j : cOut[i])
							if (!seen[j])
							{
								seen[j] = 1;
								stack.push_back(j);
							}
					}
					verdict[to] = any ? TR_NO : deadly ? TR_DEADLY : TR_TRAP;
					whyOf[to] = any;
				}
				t.trap[k] = verdict[to];
				t.why[k] = whyOf[to];
			}
		// linked in the nav: the ways on (the traps kept aside)
		for (const TLink &l : cand)
		{
			const Tele &t = s_teles[l.tele];
			int trap = TR_NO;
			for (size_t k = 0; k < t.dests.size(); k++)
				if (t.dests[k] == l.dest || !Q_strcmp(STRING(t.dests[k]), STRING(l.dest)))
				{
					trap = t.trap[k];
					break;
				}
			if (trap != TR_NO)
			{
				s_trapLinks.push_back(l);
				continue;
			}
			CNavArea *pFrom = s_areas[l.from], *pTo = s_areas[l.to];
			Vector d = *pTo->GetCenter() - l.at;
			NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
			if (!pFrom->IsConnected(pTo, NUM_DIRECTIONS))
				pFrom->ConnectTo(pTo, dir);
			s_tOut[l.from].push_back(int(s_links.size()));
			s_links.push_back(l);
		}
		// not progress: a teleport that puts you somewhere you walk back from to where you took it (a
		// shortcut on the same floor - huhhh's seizure room and its exit through the sky), or into a room
		// with nothing in it whose every way out comes back there (a detour), costs at least the straight
		// walk to where it comes out: no cheap hop, taken round and round
		{
			auto Walk = [&](int from, std::vector<char> &out)
			{
				out.assign(n, 0);
				std::vector<int> st(1, from);
				out[from] = 1;
				while (!st.empty())
				{
					int i = st.back();
					st.pop_back();
					for (int j : s_out[i])
						if (!out[j] && !s_deadly[j])
						{
							out[j] = 1;
							st.push_back(j);
						}
				}
			};
			std::vector<char> room, back;
			int detours = 0;
			for (TLink &l : s_links)
			{
				Walk(l.to, room);
				l.detour = 1;
				if (room[l.from])
				{
					l.extra = (*s_areas[l.to]->GetCenter() - *s_areas[l.from]->GetCenter()).Length();
					detours++;
					continue;
				}
				bool any = false, ok = true;
				float best = 1e9f;
				for (size_t i = 0; i < n && ok; i++)
					ok = !(room[i] && worth[i]);
				l.detour = ok ? 3 : 2;
				for (size_t m = 0; m < s_links.size() && ok; m++)
				{
					const TLink &x = s_links[m];
					if (!room[x.from] || room[x.to])
						continue;
					any = true;
					Walk(x.to, back);
					if (!back[l.from])
					{
						ok = false;
						l.detour = 4;
					}
					else
						best = Q_min(best, float((*s_areas[x.to]->GetCenter() - *s_areas[l.from]->GetCenter()).Length()));
				}
				if (any && ok)
				{
					l.detour = 5;
					l.extra = best;
					detours++;
				}
			}
			s_detours = detours;
		}
		// kept out of: the trigger of a teleport that sends you (now) into a trap, or somewhere off the
		// nav - a trap's that fills the area, never
		s_teleIn.assign(n, 0);
		for (const Tele &t : s_teles)
		{
			CBaseEntity *pT = t.ent;
			if (!pT || pT->pev->solid == SOLID_NOT || FStringNull(pT->pev->target))
				continue;
			for (size_t k = 0; k < t.dests.size(); k++)
			{
				if (Q_strcmp(STRING(t.dests[k]), STRING(pT->pev->target)) || (t.land[k] >= 0 && t.trap[k] == TR_NO))
					continue;
				for (auto &u : t.under)
				{
					const Extent *e = s_areas[u.first]->GetExtent();
					float ox = Q_min(e->hi.x, t.reach.hi.x) - Q_max(e->lo.x, t.reach.lo.x), oy = Q_min(e->hi.y, t.reach.hi.y) - Q_max(e->lo.y, t.reach.lo.y);
					float cover = Q_max(0.0f, ox) * Q_max(0.0f, oy) / Q_max(1.0f, (e->hi.x - e->lo.x) * (e->hi.y - e->lo.y));
					char v = (t.trap[k] != TR_NO && cover >= 0.4f) ? 2 : 1;
					s_teleIn[u.first] = Q_max(s_teleIn[u.first], v);
				}
				break;
			}
		}
	}

	// arenas: regions a teleport sends you to that aren't a side's spawn
	s_arenaOf.assign(s_regions, -1);
	for (const TLink &l : s_links)
	{
		int r = s_region[l.to];
		if (r == s_home[0] || r == s_home[1] || s_arenaOf[r] >= 0)
			continue;
		Arena a;
		a.region = r;
		a.destIdx = l.to;
		a.at = *s_areas[l.to]->GetCenter();
		Q_strlcpy(a.name, STRING(l.dest));
		for (const Equip &q : s_equips)
			if (q.region == r)
				a.guns |= q.guns;
		CBaseEntity *pArm = nullptr;
		while ((pArm = UTIL_FindEntityByClassname(pArm, "armoury_entity")) != nullptr)
		{
			int i = Index(AreaAt(pArm->pev->origin, 200.0f));
			if (i >= 0 && s_region[i] == r)
				a.guns |= GunOfArmoury(static_cast<CArmoury *>(pArm)->m_iItem);
		}
		s_arenaOf[r] = int(s_arenas.size());
		s_arenas.push_back(a);
	}

	// switches: buttons pressed or shot, and triggers walked into, that set something off (what, is
	// read live when it matters); those that only hand out guns are equips
	{
		const char *classes[] = { "func_button", "func_rot_button", "trigger_multiple", "trigger_once" };
		for (const char *cls : classes)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr && s_switches.size() < 256)
			{
				bool trig = !Q_strncmp(cls, "trigger_", 8);
				Switch sw;
				sw.ent = pEnt;
				sw.box = EntBox(pEnt);
				sw.at = pEnt->Center();
				if (trig)
				{
					sw.kind = SW_WALK;
					Fx fx;
					int guard = 0;
					Collect(STRING(pEnt->pev->target), 0, fx, guard);
					if (fx.movers.empty() && fx.changes.empty() && fx.teles.empty())
						continue;
				}
				else
					sw.kind = (pEnt->pev->takedamage != DAMAGE_NO && pEnt->pev->health > 0.0f) ? SW_SHOOT : SW_USE;
				// where it's pressed from: the floor nearest it (a trigger: under its middle)
				CNavArea *area = trig ? AreaAt(Vector(sw.at.x, sw.at.y, sw.box.lo.z + 4.0f), 200.0f) : TheNavAreaGrid.GetNearestNavArea(&sw.at, true);
				if (!area)
					continue;
				area->GetClosestPointOnArea(&sw.at, &sw.spot);
				sw.spotIdx = Index(area);
				if (!trig && sw.kind == SW_USE && (sw.spot - sw.at).Make2D().IsLengthGreaterThan(120.0f))
					continue;	// (out of reach of use: pressed some other way)
				// (and every other floor in reach of it: which side to press it from depends on what it opens -
				// an airlock is pressed from inside)
				sw.near.push_back(std::make_pair(sw.spotIdx, sw.spot));
				if (!trig)
					for (size_t i = 0; i < n; i++)
					{
						if (int(i) == sw.spotIdx)
							continue;
						Vector p;
						s_areas[i]->GetClosestPointOnArea(&sw.at, &p);
						float reach = sw.kind == SW_SHOOT ? 400.0f : 64.0f;
						if ((p - sw.at).Make2D().IsLengthGreaterThan(reach) || Q_fabs(p.z + HalfHumanHeight - sw.at.z) > 90.0f)
							continue;
						sw.near.push_back(std::make_pair(int(i), p));
						if (sw.near.size() >= 8)
							break;
					}
				s_switches.push_back(sw);
			}
		}
	}

	s_ready = true;
	s_teleMap = !s_links.empty() || s_pits > 0;
	for (char v : s_teleIn)
		s_teleMap |= v != 0;
	int open = 0;
	for (Gate &g : s_gates)
		open += GateShut(g) ? 0 : 1;
	int linkedTo = 0, traps = 0, off = 0, dests = 0;
	for (const Tele &t : s_teles)
		for (size_t k = 0; k < t.dests.size(); k++)
		{
			dests++;
			traps += t.trap[k] != TR_NO ? 1 : 0;
			off += t.land[k] < 0 && t.trap[k] == TR_NO ? 1 : 0;
			linkedTo += t.land[k] >= 0 && t.trap[k] == TR_NO && t.nLinks[k] > 0 ? 1 : 0;
		}
	CONSOLE_ECHO("Loner-Strike map I/O: %d switches, %d teleports (%d links), %d gates (%d open), %d equip/strip spots, %d walking regions, %d arenas\n",
		int(s_switches.size()), int(s_teles.size()), int(s_links.size()), int(s_gates.size()), open, int(s_equips.size()), s_regions, int(s_arenas.size()));
	CONSOLE_ECHO("Loner-Strike map I/O teleports%s: %d destinations - %d linked, %d traps, %d unusable (off the nav), %d not reached from any floor; %d areas a trap on foot, %d detour links\n",
		LsIoTelesOnly() ? " (teleports only)" : "", dests, linkedTo, traps, off, dests - linkedTo - traps - off, s_pits, s_detours);
}

static bool Ready()
{
	if (TheNavAreaList.empty())
		return false;
	const char *map = STRING(gpGlobals->mapname);
	if (Q_strcmp(s_map, map) || s_navLoads != g_lsNavLoads || s_navFront != TheNavAreaList.front() || s_navSize != TheNavAreaList.size())
	{
		Q_strlcpy(s_map, map);
		s_navLoads = g_lsNavLoads;
		s_navFront = TheNavAreaList.front();
		s_navSize = TheNavAreaList.size();
		Build();
	}
	return s_ready;
}

// ---- each bot ----------------------------------------------------------------------------------------

enum { T_NONE, T_EQUIP, T_ARENA, T_PRESS, T_ENEMY, T_WAIT };
static const char *const s_taskName[] = { "none", "equip", "arena", "press", "enemy", "wait" };

struct Bot
{
	float roundStart = -1.0f;
	int life = -1;
	float thinkAt = 0.0f;
	float reactAt = 0.0f;
	int task = T_NONE;
	int what = -1;				// the equip, arena or switch
	EntityHandle<CBaseEntity> thing;	// an armoury_entity it's going for
	Vector goal;
	float goalAt = -99.0f;
	float pressSince = -1.0f;
	std::vector<char> used;		// equips it went through this life
	int arena = -1;				// the arena it chose this round
	float replanAt = 0.0f;
	int goalIdx = -1;			// the area its button's pressed from (walked into even with a gate across it)
	float waitUntil = 0.0f;		// just pressed something: what it does takes a moment (an airlock, a door)
	Vector waitAt;
	float huntUntil = 0.0f;
	float teleAt = -99.0f;		// walking (or running off a ledge) into a teleport its path goes through
	int teleLink = -1;			// ...which link
	bool rescue = false;		// its press opens the way out of a hurt zone about to come on, with people in it
		// in an arena, the last few apart: on to where it's going till then
};
static Bot s_bot[MAX_CLIENTS + 1];
static std::vector<float> s_teleUsed[MAX_CLIENTS + 1];	// when each bot last came through each teleport
static std::vector<char> s_seen, s_simSeen;

static void ResetBots()
{
	for (int i = 0; i <= MAX_CLIENTS; i++)
	{
		s_bot[i] = Bot();
		s_teleUsed[i].clear();
	}
}

static int Region(int idx)
{
	return idx >= 0 && idx < int(s_region.size()) ? s_region[idx] : -1;
}

} // namespace LsIo

using namespace LsIo;

// ---- path costs (PathCost, cs_bot.h) ------------------------------------------------------------------

bool LsIoCosts()
{
	// (teleports only: on a map with teleports to use or keep out of, or rooms it never gets out of; in
	// Zombie Escape, one with deadly floors too)
	return LsIoOn() && (s_ready && s_navLoads == g_lsNavLoads) && (LsIoFull() || s_teleMap || (LsZeOn() && s_anyDeadly));
}

// a link through a teleport (live or not)
static int LsIoLinkOf(const CNavArea *area, const CNavArea *fromArea)
{
	int ia = LsIo::Index(fromArea), ib = LsIo::Index(area);
	if (ia < 0 || ib < 0)
		return -1;
	for (int k : s_tOut[ia])
		if (s_links[k].to == ib)
			return k;
	return -1;
}

// A teleport link: a short walk, plus the straight walk it saves if it isn't progress, plus more if this
// bot came through the same one in the last 45 s (not round and round)
static float LsIoLinkCost(CCSBot *bot, int k)
{
	float cost = 60.0f + s_links[k].extra;
	int me = bot->entindex();
	int t = s_links[k].tele;
	if (me >= 1 && me <= MAX_CLIENTS && t < int(s_teleUsed[me].size()) && gpGlobals->time - s_teleUsed[me][t] < 45.0f)
		cost += 2000.0f;
	return cost;
}

// The nav got links after it was read (Zombie Escape's hops): its teleports' ways on and traps are worked
// out again at the next look
void LsIoNavChanged()
{
	s_navLoads = -1;
}

// A new map: nothing read is kept (ServerActivate, before its nav loads)
void LsIoMapStart()
{
	s_navLoads = -1;
	s_ready = false;
	s_map[0] = 0;
	s_areas.clear();
	s_idx.clear();
	// (the last map's entities, by handle: a new map's edicts can match one - same slot, same serial - so none kept)
	s_links.clear();
	s_trapLinks.clear();
	s_teles.clear();
	s_gates.clear();
	s_switches.clear();
	s_equips.clear();
	s_arenas.clear();
	s_arenaOf.clear();
	s_hurtEnts.clear();
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_bot[i].thing = nullptr;
}

bool LsIoTeleport(const CNavArea *area, const CNavArea *fromArea)
{
	return LsIoLinkOf(area, fromArea) >= 0;
}

// The nearest deadly hurt that's always on within reach of a body at pos (its hull's edge less than `gap` off the box,
// side to side, the heights overlapping): the way out from it, flat. Not from inside one - no telling which way out
bool LsIoHurtNear(const Vector &pos, float gap, Vector *away)
{
	float best = HalfHumanWidth + gap;
	bool found = false;
	for (const Box &b : s_onHurts)
	{
		if (pos.z + HalfHumanHeight < b.lo.z || pos.z - HalfHumanHeight > b.hi.z)
			continue;
		float cx = Q_max(b.lo.x, Q_min(pos.x, b.hi.x)), cy = Q_max(b.lo.y, Q_min(pos.y, b.hi.y));
		float dx = pos.x - cx, dy = pos.y - cy;
		float d = Q_max(Q_fabs(dx), Q_fabs(dy));
		if (d <= 0.0f || d >= best)
			continue;
		best = d;
		Vector a(dx, dy, 0.0f);
		*away = a.Normalize();
		found = true;
	}
	return found;
}

// -1 no way (a shut gate, a deadly floor, a teleport that doesn't send you there now); a teleport
// link costs a short walk, not the distance between the two ends
bool LsHzAreaBlocked(CCSBot *bot, int i);	// (hurt zones, below)
float LsIoCost(CCSBot *bot, const CNavArea *area, const CNavArea *fromArea, float dist)
{
	int i = LsIo::Index(area);
	if (i < 0)
		return dist;
	// (into a hurt zone that's on or about to come on: not while it's like that)
	if (LsHzAreaBlocked(bot, i))
		return -1.0f;
	bool full = LsIoFull();
	// (a teleport's trigger that sends you into a trap: never; one into a trap or off the nav that only
	// takes in part of the area: the long way round if there is one)
	if (s_teleIn[i] == 2)
		return -1.0f;
	int ia = fromArea ? LsIo::Index(fromArea) : -1;
	// (into a room it never gets out of, with nothing in it: never - once in, it walks about in it)
	if (s_noReturn[i] && ia >= 0 && !s_noReturn[ia])
		return -1.0f;
	if (s_teleIn[i] == 1 && (ia < 0 || !s_teleIn[ia]))
		dist += 1500.0f;
	if (!full)
	{
		// (Zombie Escape: a human runs past a deadly floor, not across it - ze_atix's fire by the spawn
		// burned half of them every round)
		if (s_deadly[i] && LsZeOn())
			return -1.0f;
		if (fromArea)
		{
			int k = LsIoLinkOf(area, fromArea);
			if (k >= 0)
				return LsIo::LinkLive(s_links[k], nullptr, bot) ? LsIoLinkCost(bot, k) : -1.0f;
			if (ia >= 0 && !s_tOut[i].empty() && s_tOut[ia].empty())
				dist += 300.0f;
		}
		return dist;
	}
	if (s_deadly[i])
		return -1.0f;
	if (!s_gateAt[i].empty() && LsIo::Blocked(i, nullptr))
	{
		// (the one its button's in: up to the gate, to press it)
		int me = bot->entindex();
		if (me < 1 || me > MAX_CLIENTS || s_bot[me].task != T_PRESS || s_bot[me].goalIdx != i)
			return -1.0f;
	}
	if (fromArea)
	{
		int k = LsIoLinkOf(area, fromArea);
		if (k >= 0)
			return LsIo::LinkLive(s_links[k], nullptr, bot) ? LsIoLinkCost(bot, k) : -1.0f;
		// (a drop that hurts - down off a sniper tower to the floor below: a person takes the stairs,
		// or stays up; one it wouldn't live through is no way at all)
		float drop = fromArea->GetCenter()->z - area->GetCenter()->z;
		if (drop > 200.0f)
		{
			float hurt = bot->GetApproximateFallDamage(drop);
			if (hurt >= bot->pev->health)
				return -1.0f;
			if (hurt > 0.0f)
				dist += 60.0f * hurt;
		}
		// (a teleport's trigger in the way of a walk: it'd send you off)
		int ia = LsIo::Index(fromArea);
		if (ia >= 0 && !s_tOut[i].empty() && s_tOut[ia].empty())
			dist += 300.0f;
	}
	// (one with a gun keeps out of where the map strips them)
	if (s_stripArea[i] && (bot->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] || bot->m_rgpPlayerItems[PISTOL_SLOT]))
		dist *= 8.0f;
	return dist;
}

// ---- each think -------------------------------------------------------------------------------------

// what it has to fight with (G_* bits)
static int LsIoHas(CCSBot *bot)
{
	int has = 0;
	for (int slot = PRIMARY_WEAPON_SLOT; slot <= GRENADE_SLOT; slot++)
		for (CBasePlayerItem *pItem = bot->m_rgpPlayerItems[slot]; pItem; pItem = pItem->m_pNext)
			has |= LsIo::GunOf(STRING(pItem->pev->classname));
	return has;
}

// how much it likes a gun (by who it is), 0-1
static float LsIoTaste(CCSBot *bot, int g)
{
	float aggro = bot->LsAggro(), skill = bot->LsSkill();
	float base;
	switch (g)
	{
	case G_KNIFE: base = 0.2f + 0.6f * aggro; break;
	case G_NADE: base = 0.3f + 0.3f * skill; break;
	case G_PISTOL: base = 0.35f + 0.2f * skill; break;
	case G_DEAGLE: base = 0.4f + 0.4f * skill; break;
	case G_SMG: base = 0.45f + 0.2f * aggro; break;
	case G_SHOTGUN: base = 0.35f + 0.5f * aggro; break;
	case G_RIFLE: base = 0.75f; break;
	case G_SNIPER: base = 0.25f + 0.65f * skill * (1.0f - 0.5f * aggro); break;
	case G_MG: base = 0.4f + 0.3f * aggro; break;
	default: base = 0.0f; break;
	}
	int bit = 0;
	while (bit < G_KINDS && (1 << bit) != g)
		bit++;
	// (and its own liking, the same all map)
	return Q_min(1.0f, Q_max(0.0f, base + 0.5f * (bot->LsTrait(620 + bit) - 0.5f)));
}

static float LsIoTasteOf(CCSBot *bot, int guns)
{
	float best = 0.0f;
	for (int b = 0; b < G_KINDS; b++)
		if ((guns & (1 << b)) && (1 << b) != G_ARMOR)
			best = Q_max(best, LsIoTaste(bot, 1 << b));
	return best;
}

static bool LsIoEnemyIn(CCSBot *bot, const std::vector<char> &seen, int *region)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || p == bot || !bot->IsEnemy(p))
			continue;
		int a = LsIo::Index(LsIo::AreaAt(p->pev->origin, 200.0f));
		if (a >= 0 && seen[a] == 1)
		{
			if (region)
				*region = s_region[a];
			return true;
		}
	}
	return false;
}

// The way into an arena from what a flood reached: the live teleport into it nearest to a spot (-1 none)
static int LsIoArenaWay(int ai, const std::vector<char> &seen, const Vector &from, CBaseEntity *pActivator, const Sim *sim = nullptr)
{
	int best = -1;
	float bestD = 1e18f;
	for (size_t k = 0; k < s_links.size(); k++)
	{
		const TLink &l = s_links[k];
		if (s_region[l.to] != s_arenas[ai].region || seen[l.from] != 1 || !LsIo::LinkLive(l, sim, pActivator))
			continue;
		float d = (*s_areas[l.from]->GetCenter() - from).LengthSquared();
		if (d < bestD)
		{
			bestD = d;
			best = int(k);
		}
	}
	return best;
}

// Another bot on its way to press it, nearer to it (or there already)
static bool LsIoClaimed(CCSBot *me, int si)
{
	const Switch &sw = s_switches[si];
	float mine = (me->pev->origin - sw.at).Length();
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == me || !p->IsBot() || !p->IsAlive())
			continue;
		const Bot &o = s_bot[i];
		if (o.task != T_PRESS || o.what != si || gpGlobals->time - o.goalAt > 12.0f)
			continue;
		if ((p->pev->origin - sw.at).Length() < mine)
			return true;
	}
	return false;
}

// A toggle the press would turn back: a toggle door standing open, a toggled wall that's out of
// the way now (pressed again, it shuts what someone opened). A train goes on to its next stop -
// which way that is, its corners say, not the press - so a stopped one isn't counted here
static bool LsIoUndoes(CBaseEntity *pM)
{
	const char *cls = STRING(pM->pev->classname);
	if (!Q_strncmp(cls, "func_door", 9))
		return (pM->pev->spawnflags & SF_DOOR_NO_AUTO_RETURN) && static_cast<CBaseToggle *>(pM)->m_toggle_state == TS_AT_TOP;
	if (FStrEq(cls, "func_wall_toggle"))
		return pM->pev->solid == SOLID_NOT;
	return false;
}

static bool LsIoSameFx(const Fx &a, const Fx &b)
{
	for (CBaseEntity *x : a.movers)
		if (std::find(b.movers.begin(), b.movers.end(), x) != b.movers.end())
			return true;
	for (CBaseEntity *x : a.teles)
		if (std::find(b.teles.begin(), b.teles.end(), x) != b.teles.end())
			return true;
	for (auto &x : a.changes)
		for (auto &y : b.changes)
			if (!Q_strcmp(STRING(x.first), STRING(y.first)))
				return true;
	return false;
}

// Hands off a press another player just made, or that would undo it - what people on a fun map
// learn in a round: two pressing the same chooser at once (from both sides) toggles its doors
// twice, and a toggle pressed again shuts what was just opened. nullptr: free to press; else why not
static const char *LsIoHandsOff(CCSBot *me, int si)
{
	const float now = gpGlobals->time;
	const float settle = 6.0f;		// what a press sets off takes a few seconds (managers' delays)
	Fx mine, other;
	SwitchFx(s_switches[si], mine);
	for (size_t sj = 0; sj < s_switches.size(); sj++)
	{
		const Switch &o = s_switches[sj];
		// (the same button again once it's back up is its own wait's business - an airlock is pressed
		// for each lot going through; another one doing the same thing is the double press)
		bool recent = int(sj) != si && now - o.lastDownAt < settle;
		bool reserved = now - o.reservedAt < 1.5f && o.reservedBy != me->entindex();
		if (!recent && !reserved)
			continue;
		if (int(sj) != si)
		{
			SwitchFx(o, other);
			if (!LsIoSameFx(mine, other))
				continue;
		}
		return recent ? "fun: just pressed (by someone)" : "fun: someone's pressing it";
	}
	for (CBaseEntity *pM : mine.movers)
	{
		if (LsIoUndoes(pM))
			return "fun: it'd undo a toggle";
	}
	return nullptr;
}

// Where to press it from: of the floors in reach of it that it can get to, the one nearest to what the
// press opens up (s_simSeen against s_seen: an airlock is pressed from inside, a door from its side)
static void LsIoPressSpot(CCSBot *bot, const Switch &sw, Vector *spot, int *idx)
{
	*spot = sw.kind == SW_WALK ? Vector(sw.at.x, sw.at.y, sw.spot.z) : sw.spot;
	*idx = sw.spotIdx;
	if (sw.kind == SW_WALK || sw.near.size() < 2)
		return;
	std::vector<Vector> gained;
	for (size_t k = 0; k < s_simSeen.size() && gained.size() < 512; k++)
		if (s_simSeen[k] == 1 && s_seen[k] != 1)
			gained.push_back(*s_areas[k]->GetCenter());
	if (gained.empty())
		return;
	float best = 1e18f;
	for (auto &nr : sw.near)
	{
		if (!LsIo::SpotReached(nr.first, nr.second, s_seen))
			continue;
		float d = 1e18f;
		for (const Vector &g : gained)
			d = Q_min(d, float((g - nr.second).LengthSquared()));
		if (d < best)
		{
			best = d;
			*spot = nr.second;
			*idx = nr.first;
		}
	}
}

void CCSBot::LsIoTick()
{
	LS_PROF("LsIoTick");
	if (!LsIoOn() || !LsIoFull() || !LsIo::Ready() || !IsAlive())
		return;
	if (CSGameRules() && CSGameRules()->IsFreezePeriod())
		return;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	Bot &b = s_bot[me];
	float now = gpGlobals->time;
	float rs = CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
	if (b.roundStart != rs || b.life != m_iNumSpawns)
	{
		bool newRound = b.roundStart != rs;
		int arena = b.arena;
		b = Bot();
		b.roundStart = rs;
		b.life = m_iNumSpawns;
		b.arena = newRound ? -1 : arena;
		b.used.assign(s_equips.size(), 0);
		// (a moment to take it in: the less skilled, longer)
		b.reactAt = now + RANDOM_FLOAT(0.2f, 0.9f) + 1.0f * (1.0f - LsSkill()) * LsTrait(611);
		if (newRound && s_roundStart != rs)
			s_roundStart = rs;
	}
	if (now < b.reactAt)
		return;
	// (fighting: the fight's the thing - a grenade room's too, over the wall: cs_bot_ls_nadewar.cpp)
	if (IsAttacking() || m_isEnemyVisible || LsNadeRoom())
	{
		b.task = T_NONE;
		return;
	}
	// (through a strip or an equip it walked into: noted)
	for (size_t q = 0; q < s_equips.size() && q < b.used.size(); q++)
		if (!b.used[q] && LsIo::InBox(s_equips[q].box, pev->origin, 8.0f))
			b.used[q] = 1;

	// on with what it's doing between looks
	if (b.task == T_PRESS || b.task == T_EQUIP || b.task == T_ARENA || b.task == T_ENEMY)
	{
		bool there = (pev->origin - b.goal).Make2D().IsLengthLessThan(40.0f);
		if (b.task == T_EQUIP && b.what >= 0 && b.what < int(b.used.size()) && b.used[b.what])
		{
			b.task = T_NONE;
			b.thinkAt = 0.0f;
			LsWhy("fun: got it");
		}
		else if (b.task == T_EQUIP && b.what < 0 && (!b.thing.IsValid() || (((CBaseEntity *)b.thing)->pev->effects & EF_NODRAW)))
		{
			b.task = T_NONE;
			b.thinkAt = 0.0f;
		}
		else if (b.task != T_PRESS && !there && (!IsMovingTo() || now - b.goalAt > 12.0f) && now - b.goalAt > 1.0f)
		{
			MoveTo(&b.goal, FASTEST_ROUTE);
			b.goalAt = now;
		}
	}
	if (now < b.thinkAt)
		return;
	b.thinkAt = now + RANDOM_FLOAT(0.6f, 1.1f);

	int at = LsIo::Index(m_lastKnownArea);
	if (at < 0)
		return;
	int myRegion = s_region[at];
	LsIo::Flood(at, nullptr, this, s_seen, true);

	int has = LsIoHas(this);
	int rank = LsIo::Rank(has);

	// 0. people shut in a floor that's about to turn deadly, and a button it can get to that opens their way out:
	// that before anything else (fun_allinone: the first out through the airlock picks an arena, and that press
	// lowers the wall across the spawn rooms' ways out - a bot that went for a gun instead left the rest to the lasers)
	{
		bool LsHzRescue(CCSBot *me, int at);
		if (LsHzRescue(this, at))
			return;
	}

	// 1. a gun: nothing worth fighting with and a place that hands one out within reach
	if (rank < 2)
	{
		int best = -1;
		float bestScore = 0.0f;
		for (size_t q = 0; q < s_equips.size(); q++)
		{
			const Equip &e = s_equips[q];
			if (e.strip || !e.guns || (q < b.used.size() && b.used[q]) || s_seen[e.idx] != 1 || LsIo::InDeadlyHurt(e.at))
				continue;
			// (a better gun than it has - or a knife, with nothing at all in hand)
			if (LsIo::Rank(e.guns) <= rank && !((e.guns & G_KNIFE) && !(has & G_KNIFE)))
				continue;
			float d = (e.at - pev->origin).Length();
			float score = (0.3f + LsIoTasteOf(this, e.guns)) / (1.0f + d / 1200.0f);
			score *= 0.85f + 0.3f * LsTrait(640 + int(q) % 97);
			if (score > bestScore)
			{
				bestScore = score;
				best = int(q);
			}
		}
		CBaseEntity *pBestArm = nullptr;
		if (best < 0 && rank < 1)
		{
			// (lying about: the nearest it'd fight with, in reach)
			float bestD = 2500.0f;
			CBaseEntity *pArm = nullptr;
			while ((pArm = UTIL_FindEntityByClassname(pArm, "armoury_entity")) != nullptr)
			{
				if (pArm->pev->effects & EF_NODRAW)
					continue;
				int g = LsIo::GunOfArmoury(static_cast<CArmoury *>(pArm)->m_iItem);
				if (!LsIo::Rank(g) || LsIo::InDeadlyHurt(pArm->pev->origin))
					continue;	// (nothing to fight with, or a lure in a deadly hurt)
				int ai = LsIo::Index(LsIo::AreaAt(pArm->pev->origin, 200.0f));
				if (ai < 0 || s_seen[ai] != 1)
					continue;
				float d = (pArm->pev->origin - pev->origin).Length();
				if (d < bestD)
				{
					bestD = d;
					pBestArm = pArm;
				}
			}
		}
		if (best >= 0 || pBestArm)
		{
			Vector goal = best >= 0 ? Vector(s_equips[best].at.x, s_equips[best].at.y, s_areas[s_equips[best].idx]->GetCenter()->z) : pBestArm->pev->origin;
			if (b.task != T_EQUIP || (goal - b.goal).IsLengthGreaterThan(32.0f))
			{
				b.task = T_EQUIP;
				b.what = best;
				b.thing = pBestArm;
				b.goal = goal;
				MoveTo(&b.goal, FASTEST_ROUTE);
				b.goalAt = now;
				LsWhy(best >= 0 ? "fun: equip" : "fun: gun on the floor");
			}
			return;
		}
	}

	// 2. a fight within reach: in this room the brain hunts as usual; through a teleport, it goes
	int enemyRegion = -1;
	bool inArena = myRegion >= 0 && s_arenaOf[myRegion] >= 0;
	if (LsIoEnemyIn(this, s_seen, &enemyRegion) && !(inArena && enemyRegion == myRegion))
	{
		if (enemyRegion == myRegion)
		{
			b.task = T_NONE;
			return;
		}
		// (the way in: the nearest place a teleport lands in that room)
		int bestTo = -1;
		float bestD = 1e9f;
		for (const TLink &l : s_links)
			if (s_region[l.to] == enemyRegion && s_seen[l.from] == 1 && LsIo::LinkLive(l, nullptr, this))
			{
				float d = (*s_areas[l.from]->GetCenter() - pev->origin).Length();
				if (d < bestD)
				{
					bestD = d;
					bestTo = l.to;
				}
			}
		if (bestTo >= 0)
		{
			Vector goal = *s_areas[bestTo]->GetCenter();
			if (b.task != T_ENEMY || (goal - b.goal).IsLengthGreaterThan(32.0f))
			{
				b.task = T_ENEMY;
				b.goal = goal;
				MoveTo(&b.goal, FASTEST_ROUTE);
				b.goalAt = now;
				LsWhy("fun: to the fight");
			}
			return;
		}
		b.task = T_NONE;
		return;
	}

	// (in an arena already, nobody about: the brain's own look round - but with the last few left and
	// apart, a person goes looking: to where one was last heard or seen, else round the room, so the
	// round doesn't run out the clock with everyone keeping to their own corner)
	if (inArena)
	{
		int here = 0, enemies = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsAlive())
				continue;
			int pa = LsIo::Index(LsIo::AreaAt(p->pev->origin, 300.0f));
			if (pa < 0 || s_region[pa] != myRegion)
				continue;
			here++;
			enemies += IsEnemy(p) ? 1 : 0;
		}
		// (or sat at a sniper spot: that's its way of looking, for as long as it lasts)
		if (!enemies || (here > 4 && enemies > 2) || IsSniping())
		{
			b.task = T_NONE;
			return;
		}
		if (b.task == T_ENEMY && now < b.huntUntil && (pev->origin - b.goal).Make2D().IsLengthGreaterThan(80.0f))
			return;
		Vector goal;
		bool have = false;
		const Vector *noise = GetNoisePosition();
		if (noise && now - m_noiseTimestamp < 10.0f && Region(LsIo::Index(LsIo::AreaAt(*noise, 300.0f))) == myRegion)
		{
			goal = *noise;
			have = true;
		}
		else if (now - m_lastSawEnemyTimestamp < 20.0f && Region(LsIo::Index(LsIo::AreaAt(m_lastEnemyPosition, 300.0f))) == myRegion
			&& (m_lastEnemyPosition - pev->origin).Make2D().IsLengthGreaterThan(120.0f))
		{
			goal = m_lastEnemyPosition;
			have = true;
		}
		else
		{
			// (round the room: somewhere in it it hasn't just been, a good way off)
			int tries = 0;
			while (tries++ < 40 && !have)
			{
				int k = RANDOM_LONG(0, int(s_areas.size()) - 1);
				if (s_region[k] != myRegion || s_deadly[k] || (*s_areas[k]->GetCenter() - pev->origin).Make2D().IsLengthLessThan(400.0f))
					continue;
				goal = *s_areas[k]->GetCenter();
				have = true;
			}
		}
		if (!have)
		{
			b.task = T_NONE;
			return;
		}
		b.task = T_ENEMY;
		b.goal = goal;
		b.huntUntil = now + RANDOM_FLOAT(6.0f, 10.0f);
		MoveTo(&b.goal, FASTEST_ROUTE);
		b.goalAt = now;
		LsWhy("fun: the last few - goes looking");
		return;
	}

	// 3. an arena open from here: the one it chose, or the one it likes best (where the others went
	// counts most - that's where the game is)
	{
		int best = -1;
		float bestScore = -1.0f;
		for (size_t ai = 0; ai < s_arenas.size(); ai++)
		{
			const Arena &a = s_arenas[ai];
			if (LsIoArenaWay(int(ai), s_seen, pev->origin, this) < 0 || !LsIo::TestAllows(a.name, a.guns))
				continue;
			int players = 0;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (p && p->IsAlive() && p != this)
				{
					int pa = LsIo::Index(LsIo::AreaAt(p->pev->origin, 200.0f));
					if (pa >= 0 && s_region[pa] == a.region)
						players++;
				}
			}
			float score = LsIoTasteOf(this, a.guns) + 0.6f * players + (int(ai) == b.arena ? 1.0f : 0.0f) + 0.3f * LsTrait(660 + int(ai));
			if (score > bestScore)
			{
				bestScore = score;
				best = int(ai);
			}
		}
		if (best >= 0)
		{
			b.arena = best;
			int way = LsIoArenaWay(best, s_seen, pev->origin, this);
			Vector goal = way >= 0 ? *s_areas[s_links[way].to]->GetCenter() : s_arenas[best].at;
			if (b.task != T_ARENA || (goal - b.goal).IsLengthGreaterThan(32.0f))
			{
				b.task = T_ARENA;
				b.what = best;
				b.goal = goal;
				MoveTo(&b.goal, FASTEST_ROUTE);
				b.goalAt = now;
				LsWhy("fun: to an arena");
			}
			return;
		}
	}

	// 4. nothing open: a button (or trigger) that opens a way - to an arena, or to the other side - the
	// one it likes the look of, near enough
	if (b.task == T_PRESS && b.what >= 0 && b.what < int(s_switches.size()) && LsIo::SwitchReady(s_switches[b.what], this) && now - b.goalAt < 15.0f)
	{
		const char *why = LsIoHandsOff(this, b.what);
		if (!why)
			return;	// (on its way: LsIoPostUpdate presses it)
		LsWhy(why);
		b.task = T_NONE;
	}
	{
		int best = -1, explore = -1, exploreGain = 3, bestIdx = -1, exploreIdx = -1;
		bool claimed = false;
		Vector bestSpot, exploreSpot;
		float bestScore = 0.0f;
		Fx fx;
		for (size_t si = 0; si < s_switches.size(); si++)
		{
			const Switch &sw = s_switches[si];
			if (sw.spotIdx < 0 || !LsIo::SwitchReady(sw, this))
				continue;
			if (LsIoHandsOff(this, int(si)))
				continue;
			// (someone nearer already on their way to it: one at a time - a crowd in an airlock or at a
			// button only gets in the way; it hangs back)
			if (LsIoClaimed(this, int(si)))
			{
				claimed = true;
				continue;
			}
			bool reach = false;
			for (auto &nr : sw.near)
				if (LsIo::SpotReached(nr.first, sw.kind == SW_WALK ? Vector(sw.at.x, sw.at.y, nr.second.z) : nr.second, s_seen))
					reach = true;
			if (!reach)
				continue;
			LsIo::SwitchFx(sw, fx);
			// (a trap - it switches on a deadly hurt: not a way on, and never with itself or a
			// teammate in it; sprung on enemies only)
			if (!fx.hurts.empty())
			{
				bool friendIn = false, enemyIn = false;
				for (int i = 1; i <= gpGlobals->maxClients; i++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(i);
					if (!p || !p->IsAlive())
						continue;
					for (CBaseEntity *pH : fx.hurts)
						if (LsIo::InBox(EntBox(pH), p->pev->origin, 32.0f))
							(p == this || !IsEnemy(p) ? friendIn : enemyIn) = true;
				}
				if (friendIn || !enemyIn || LsIo::InBox(EntBox(fx.hurts[0]), sw.spot + Vector(0, 0, HalfHumanHeight), 64.0f))
					continue;
			}
			Sim sim;
			for (CBaseEntity *pM : fx.movers)
				for (size_t g = 0; g < s_gates.size(); g++)
					if ((CBaseEntity *)s_gates[g].door == pM)
						sim.open.push_back(int(g));
			for (auto &c : fx.changes)
				for (size_t t = 0; t < s_teles.size(); t++)
				{
					CBaseEntity *pT = s_teles[t].ent;
					if (pT && !FStringNull(pT->pev->targetname) && !Q_strcmp(STRING(pT->pev->targetname), STRING(c.first)))
						sim.retarget.push_back(std::make_pair(int(t), c.second));
				}
			if (sim.open.empty() && sim.retarget.empty())
				continue;
			LsIo::Flood(at, &sim, this, s_simSeen);
			// what it'd open up: arenas, enemies, guns handed out
			int guns = 0, arenas = 0, steered = 0;
			bool enemy = LsIoEnemyIn(this, s_simSeen, nullptr);
			for (size_t ai = 0; ai < s_arenas.size(); ai++)
				if (LsIoArenaWay(int(ai), s_simSeen, pev->origin, this, &sim) >= 0 && LsIoArenaWay(int(ai), s_seen, pev->origin, this) < 0)
				{
					if (!LsIo::TestAllows(s_arenas[ai].name, s_arenas[ai].guns) && !LsIo::TestAllows(STRING(((CBaseEntity *)sw.ent)->pev->targetname), 0))
					{
						steered++;	// (a test steering elsewhere: not this one, nor as a way on)
						continue;
					}
					arenas++;
					guns |= s_arenas[ai].guns;
				}
			if (steered && !arenas)
				continue;
			for (const Equip &e : s_equips)
				if (!e.strip && s_simSeen[e.idx] == 1 && s_seen[e.idx] != 1)
					guns |= e.guns;
			if (!arenas && !enemy)
			{
				// (no fight or arena behind it, but more of the map: a way on - an airlock, a door to
				// the next room - pressed when nothing better turns up)
				int gain = 0;
				for (size_t k = 0; k < s_simSeen.size(); k++)
					gain += (s_simSeen[k] == 1 && s_seen[k] != 1) ? 1 : 0;
				if (gain > exploreGain + int(4.0f * LsTrait(720 + int(si) % 89)))
				{
					exploreGain = gain;
					explore = int(si);
					LsIoPressSpot(this, sw, &exploreSpot, &exploreIdx);
				}
				continue;
			}
			float d = (sw.spot - pev->origin).Length();
			// (its own liking, and the mood of the round)
			float score = (0.4f + LsIoTasteOf(this, guns) + (enemy ? 0.4f : 0.0f) + 0.4f * LsTrait(700 + int(si) % 101)
				+ 0.4f * LsTrait(800 + (int(si) * 7 + LsRoundSerial() * 13) % 197)) / (1.0f + d / 2500.0f);
			// (what people picked lately: a bit more likely)
			if (sw.humanPresses > 0 && now - sw.lastHumanAt < 600.0f)
				score *= 1.25f;
			if (score > bestScore)
			{
				bestScore = score;
				best = int(si);
				LsIoPressSpot(this, sw, &bestSpot, &bestIdx);
			}
		}
		if (best < 0)
		{
			best = explore;
			bestSpot = exploreSpot;
			bestIdx = exploreIdx;
		}
		if (best < 0 && claimed)
		{
			if (b.task != T_WAIT)
				LsWhy("fun: lets one go first");
			b.task = T_WAIT;
			b.waitUntil = now + 1.5f;
			b.waitAt = pev->origin;
			b.thinkAt = now + 0.4f;
			return;
		}
		if (best >= 0)
		{
			if (b.task != T_PRESS || b.what != best)
			{
				b.task = T_PRESS;
				b.what = best;
				b.goal = bestSpot;
				b.pressSince = -1.0f;
				b.goalIdx = bestIdx;
				MoveTo(&b.goal, FASTEST_ROUTE);
				b.goalAt = now;
				LsWhy(best == explore ? "fun: to a button (a way on)" : "fun: to a button");
				if (cv_bot_ls_trace.value > 0.0f)
				{
					char nearTxt[160] = "";
					for (auto &nr : s_switches[best].near)
						Q_snprintf(nearTxt + Q_strlen(nearTxt), sizeof(nearTxt) - Q_strlen(nearTxt), " #%d:%d", s_areas[nr.first]->GetID(), s_seen[nr.first]);
					CONSOLE_ECHO("ls_io: %.1f %s to switch %d%s from #%d at %.0f %.0f %.0f (near%s)\n", now, STRING(pev->netname), best, best == explore ? " (a way on)" : "",
						bestIdx >= 0 ? s_areas[bestIdx]->GetID() : -1, bestSpot.x, bestSpot.y, bestSpot.z, nearTxt);
				}
			}
			return;
		}
	}
	// (just pressed something: stays put while it works, watching for the way to open)
	b.task = now < b.waitUntil ? T_WAIT : T_NONE;
	if (b.task == T_WAIT)
		b.thinkAt = now + 0.2f;
}

// After the state machine: at a button, look at it and press (use, or shoot it)
// A press that moves a gate standing right by the floor it's pressed from (an airlock's button, inside it)
extern cvar_t cv_bot_ls_hurtzone_rescue;
static bool LsIoAirlockPress(int si)
{
	if (si < 0 || si >= int(s_switches.size()))
		return false;
	const Switch &sw = s_switches[si];
	Fx fx;
	SwitchFx(sw, fx);
	for (CBaseEntity *pM : fx.movers)
		for (const Gate &g : s_gates)
		{
			if ((CBaseEntity *)g.door != pM)
				continue;
			for (int a : g.cand)
				if (a >= 0 && a < int(s_areas.size()) && (*s_areas[a]->GetCenter() - sw.spot).Make2D().IsLengthLessThan(80.0f))
					return true;
		}
	return false;
}

void CCSBot::LsIoPostUpdate()
{
	if (!LsIoOn() || !LsIoFull() || !(s_ready && s_navLoads == g_lsNavLoads) || !IsAlive() || IsAttacking())
		return;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	Bot &b = s_bot[me];
	if (b.task == T_WAIT)
	{
		if (gpGlobals->time >= b.waitUntil || (pev->origin - b.waitAt).Make2D().IsLengthGreaterThan(64.0f))
			return;
		ClearMovement();
		ResetStuckMonitor();
		return;
	}
	if (b.task != T_PRESS || b.what < 0 || b.what >= int(s_switches.size()))
		return;
	Switch &sw = s_switches[b.what];
	CBaseEntity *pEnt = sw.ent;
	if (!pEnt)
		return;
	float now = gpGlobals->time;
	if (!LsIo::SwitchReady(sw, this))
	{
		// (pressed - by it, or someone else: a moment for what it does)
		if ((pev->origin - b.goal).Make2D().IsLengthLessThan(80.0f))
		{
			b.waitUntil = now + RANDOM_FLOAT(2.5f, 4.0f);
			b.waitAt = pev->origin;
			LsWhy("fun: pressed");
		}
		b.task = T_NONE;
		b.thinkAt = now + 0.3f;
		return;
	}
	if (sw.kind == SW_WALK)
	{
		// (walked into: straight at its middle once close)
		if ((pev->origin - b.goal).Make2D().IsLengthLessThan(150.0f))
		{
			Vector to(sw.at.x, sw.at.y, pev->origin.z);
			MoveTowardsPosition(&to);
		}
		return;
	}
	float reach = sw.kind == SW_SHOOT ? 600.0f : 48.0f;
	if ((pev->origin - b.goal).Make2D().IsLengthGreaterThan(reach) || Q_fabs(pev->origin.z - HalfHumanHeight - b.goal.z) > 60.0f)
		return;
	// (a button that moves a gate right by where it's pressed from - an airlock's, between its two gates - is pressed
	// from that floor, not reached over a gate from outside: fun_allinone's bots pressed it from the room side, shut the
	// inner gate in front of themselves and let nobody out - "gate shut")
	if (cv_bot_ls_hurtzone_rescue.value > 0.0f && sw.kind == SW_USE && b.goalIdx >= 0 && LsIoAirlockPress(b.what) && LsIo::Index(m_lastKnownArea) != b.goalIdx)
		return;
	if (sw.kind == SW_SHOOT)
	{
		// (in sight of it: a shot or a slash)
		TraceResult tr;
		UTIL_TraceLine(pev->origin + pev->view_ofs, sw.at, ignore_monsters, edict(), &tr);
		if (tr.flFraction < 1.0f && tr.pHit != pEnt->edict())
			return;
	}
	ClearMovement();
	ResetStuckMonitor();
	Vector o = pev->origin, lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
	Vector gap(Q_max(Q_max(lo.x - o.x, 0.0f), o.x - hi.x), Q_max(Q_max(lo.y - o.y, 0.0f), o.y - hi.y), Q_max(Q_max(lo.z - o.z, 0.0f), o.z - hi.z));
	if (sw.kind == SW_USE && gap.Length() > 52.0f)
	{
		Vector step(sw.at.x, sw.at.y, pev->origin.z);
		MoveTowardsPosition(&step);
	}
	SetLookAt("Loner-Strike: a button", &sw.at, PRIORITY_HIGH, 0.5f, false, 3.0f);
	if (b.pressSince < 0.0f)
		b.pressSince = now;
	UTIL_MakeVectors(pev->v_angle);
	Vector to = (sw.at - (pev->origin + pev->view_ofs)).Normalize();
	if (DotProduct(to, gpGlobals->v_forward) < 0.92f)
		return;
	// (from the very spot it chose - which side of an airlock it's on matters - unless it can't get there)
	float off = (pev->origin - b.goal).Make2D().Length();
	if (sw.kind == SW_USE && off > 16.0f && now - b.pressSince < 3.0f)
	{
		Vector step(b.goal.x, b.goal.y, pev->origin.z);
		MoveTowardsPosition(&step);
		return;
	}
	// (the moment before: someone else just pressed it, or one like it - hands off)
	if (const char *why = LsIoHandsOff(this, b.what))
	{
		b.task = T_NONE;
		b.thinkAt = now + 1.0f;
		LsWhy(why);
		return;
	}
	if (sw.kind == SW_USE && gap.Length() <= 60.0f)
	{
		sw.reservedAt = now;
		sw.reservedBy = me;
		UseEnvironment();
	}
	else if (sw.kind == SW_SHOOT)
	{
		sw.reservedAt = now;
		sw.reservedBy = me;
		if (!IsUsingKnife() || gap.Length() < 60.0f)
			PrimaryAttack();
	}
	// (it won't go down: something else is needed - another for a while)
	if (now - b.pressSince > 4.0f)
	{
		b.task = T_NONE;
		b.thinkAt = now + 3.0f;
		LsWhy("fun: button won't press");
	}
}

// In path movement: the next stretch goes through a teleport (walk into its trigger), or a gate shut
// since the path was made (another way)
void CCSBot::LsIoPathTick()
{
	if (!LsIoOn() || !(s_ready && s_navLoads == g_lsNavLoads))
		return;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	Bot &b = s_bot[me];
	float now = gpGlobals->time;
	// (came out of the one it was walking into: noted - the same one again soon costs more)
	if (b.teleLink >= 0 && b.teleLink < int(s_links.size()) && now - b.teleAt < 3.0f && m_lastKnownArea == s_areas[s_links[b.teleLink].to])
	{
		s_teleUsed[me].resize(s_teles.size(), -999.0f);
		s_teleUsed[me][s_links[b.teleLink].tele] = now;
		b.teleLink = -1;
	}
	if (m_pathLength < 2)
		return;
	for (int i = Q_max(1, m_pathIndex - 1); i < m_pathLength && i <= m_pathIndex + 3; i++)
	{
		const CNavArea *A = m_path[i - 1].area, *B = m_path[i].area;
		if (m_path[i].ladder || A == B)
			continue;
		if (m_lastKnownArea == B)
			break;
		int ib = LsIo::Index(B);
		if (LsIoFull() && ib >= 0 && !(b.task == T_PRESS && ib == b.goalIdx) && !s_gateAt[ib].empty() && LsIo::Blocked(ib, nullptr) && now >= b.replanAt && (pev->origin - *B->GetCenter()).IsLengthLessThan(300.0f))
		{
			b.replanAt = now + 2.0f;
			DestroyPath();
			b.goalAt = -99.0f;
			LsWhy("fun: gate shut");
			return;
		}
		int k = LsIoLinkOf(B, A);
		if (k >= 0)
		{
			// (Zombie Escape: the goal set as cut9 did - LsSteer's let-go of a goal not steered again is deathrun's)
			if (LsZeOn())
				m_goalPosition = s_links[k].at;
			else
				LsSteer(s_links[k].at);
			// (fallen into off a ledge: straight for it from anywhere on the ledge, off the edge and all)
			bool drop = s_teles[s_links[k].tele].dropIn && m_lastKnownArea == A;
			if (drop || (pev->origin - s_links[k].at).Make2D().IsLengthLessThan(150.0f))
			{
				b.teleAt = now;
				b.teleLink = k;
				Vector to = s_links[k].at;
				MoveTowardsPosition(&to);
			}
			return;
		}
	}
}

// Each frame: which switches went down, and who was by them (a person's pick counts next time)
void LsIoStep()
{
	if (!LsIoOn() || !LsIo::Ready() || !LsIoFull())
		return;
	for (Switch &sw : s_switches)
	{
		if (sw.kind == SW_WALK)
			continue;
		CBaseEntity *pEnt = sw.ent;
		if (!pEnt)
			continue;
		bool down = static_cast<CBaseToggle *>(pEnt)->m_toggle_state != TS_AT_BOTTOM;
		if (down && !sw.down)
		{
			sw.lastDownAt = gpGlobals->time;
			sw.presses++;
			CBasePlayer *pBy = nullptr;
			float byD = 140.0f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || !p->IsAlive())
					continue;
				float d = (p->pev->origin - sw.at).Length();
				if (d < byD)
				{
					byD = d;
					pBy = p;
				}
			}
			if (pBy && !pBy->IsBot())
			{
				sw.humanPresses++;
				sw.lastHumanAt = gpGlobals->time;
			}
			CBaseEntity *pEnt2 = sw.ent;
			CONSOLE_ECHO("ls_io: %.1f switch %d '%s' -> '%s' pressed by %s (%s)\n", gpGlobals->time, int(&sw - &s_switches[0]),
				STRING(pEnt2->pev->targetname), STRING(pEnt2->pev->target), pBy ? STRING(pBy->pev->netname) : "?", pBy ? (pBy->IsBot() ? "bot" : "person") : "-");
		}
		sw.down = down;
	}
	// who goes into which arena (the console, for tests)
	static float s_lookAt = 0.0f;
	static int s_was[MAX_CLIENTS + 1];
	if (gpGlobals->time < s_lookAt && s_lookAt - gpGlobals->time < 1.0f)
		return;
	s_lookAt = gpGlobals->time + 0.5f;
	for (int i = 1; i <= gpGlobals->maxClients && i <= MAX_CLIENTS; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		int r = -1;
		if (p && p->IsAlive())
		{
			int a = LsIo::Index(LsIo::AreaAt(p->pev->origin, 200.0f));
			r = LsIo::Region(a);
		}
		if (r >= 0 && r != s_was[i] && r < int(s_arenaOf.size()) && s_arenaOf[r] >= 0)
		{
			int has = 0;
			for (int slot = PRIMARY_WEAPON_SLOT; slot <= GRENADE_SLOT; slot++)
				for (CBasePlayerItem *pItem = p->m_rgpPlayerItems[slot]; pItem; pItem = pItem->m_pNext)
					has |= LsIo::GunOf(STRING(pItem->pev->classname));
			char guns[96] = "";
			for (int k = 0; k < G_KINDS; k++)
				if (has & (1 << k))
				{
					Q_strlcat(guns, " ");
					Q_strlcat(guns, s_gName[k]);
				}
			CONSOLE_ECHO("ls_io: %.1f %s (%s, team %d) into arena %d '%s' with%s\n", gpGlobals->time, STRING(p->pev->netname), p->IsBot() ? "bot" : "person", p->m_iTeam,
				s_arenaOf[r], s_arenas[s_arenaOf[r]].name, guns[0] ? guns : " nothing");
		}
		if (r >= 0 || !p || !p->IsAlive())
			s_was[i] = r;
	}
}

// Fun maps are platforms over drops (a sniper arena's towers, a knife arena's beams): a player
// trading shots there strafes and backs off with an eye on the edge. Mid-fight, a step that would
// take a bot off one - a fall that hurts, or into a deadly floor - isn't taken: the part of the move
// that way is dropped (strafing along the edge still goes), and no jump with the edge ahead
// (in a func_water brush: the engine's point contents is the world's only)
static bool LsIoWet(const Vector &v)
{
	if (POINT_CONTENTS(v) == CONTENTS_WATER)
		return true;
	for (CBaseEntity *pW = nullptr; (pW = UTIL_FindEntityByClassname(pW, "func_water")) != nullptr;)
		if (pW->pev->skin == CONTENTS_WATER && v.x > pW->pev->absmin.x && v.x < pW->pev->absmax.x && v.y > pW->pev->absmin.y && v.y < pW->pev->absmax.y
			&& v.z > pW->pev->absmin.z && v.z < pW->pev->absmax.z)
			return true;
	return false;
}

static int LsIoFootingAhead(CCSBot *me, const Vector2D &dir, bool waterOnly = false)
{
	// 0 floor, 1 a wall (fine), 2 a drop that hurts or kills
	float feet = me->pev->origin.z - ((me->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	const float steps[] = { 24.0f, 44.0f };
	for (float d : steps)
	{
		Vector low(me->pev->origin.x, me->pev->origin.y, feet + 20.0f);
		Vector out = low + Vector(dir.x, dir.y, 0.0f) * d;
		TraceResult tr;
		UTIL_TraceLine(low, out, ignore_monsters, me->edict(), &tr);
		if (tr.flFraction < 1.0f || tr.fStartSolid)
			return 1;
		// (the hull's edge, not its middle: 16 out from where the middle would stand)
		Vector edge = out + Vector(dir.x, dir.y, 0.0f) * 16.0f;
		UTIL_TraceLine(edge, edge - Vector(0, 0, 1000.0f), ignore_monsters, me->edict(), &tr);
		// (Zombie Escape's humans: only a drop into deep water - a lake under a pier, no climbing back out)
		if (waterOnly)
		{
			if (tr.flFraction < 1.0f && feet - tr.vecEndPos.z > 24.0f && LsIoWet(tr.vecEndPos + Vector(0, 0, 40.0f)))
				return 2;
			continue;
		}
		if (tr.flFraction >= 1.0f || me->GetApproximateFallDamage(feet - tr.vecEndPos.z) >= 10.0f)
			return 2;
		int a = LsIo::Index(TheNavAreaGrid.GetNavArea(&tr.vecEndPos, 60.0f));
		if (a >= 0 && s_deadly[a])
			return 2;
	}
	return 0;
}

// (the next stretch of its path is a step down it means to take: within a stride, its next point well
// below its feet)
bool CCSBot::LsIoDropMeant() const
{
	if (m_pathLength < 2 || m_pathIndex < 0 || m_pathIndex >= m_pathLength)
		return false;
	float feet = pev->origin.z - HalfHumanHeight;
	for (int i = m_pathIndex; i < m_pathLength && i <= m_pathIndex + 1; i++)
		if (m_path[i].pos.z < feet - 60.0f && (m_path[i].pos - pev->origin).Make2D().IsLengthLessThan(200.0f))
			return true;
	return false;
}

void LsIoNoFall(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	// (Zombie Escape: a human doesn't step off into deep water - ze_jurassicpark4's pier over its lake)
	bool zeWater = LsZeOn() && LsZpSide(bot->entindex()) == LS_ZP_HUMAN && bot->pev->waterlevel == 0;
	if (!bot->IsBot() || !bot->IsAlive() || (*forward == 0.0f && *strafe == 0.0f))
		return;
	if (!zeWater && (!LsIoOn() || !LsIoFull() || !(s_ready && s_navLoads == g_lsNavLoads)))
		return;
	CCSBot *me = static_cast<CCSBot *>(bot);
	// (on its way into a teleport its path goes through - off a ledge, too)
	int idx = me->entindex();
	if (idx >= 1 && idx <= MAX_CLIENTS && gpGlobals->time - s_bot[idx].teleAt < 0.5f)
		return;
	// (mid-fight, or walking anywhere but down a drop its path means: a tower top's edge, cut on a
	// corner while hunting, is a fall)
	if (!(me->pev->flags & FL_ONGROUND) || me->IsOnLadder() || (!(me->IsAttacking() || me->IsEnemyVisible()) && me->LsIoDropMeant()))
		return;
	float yaw = me->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	// the move in the world (forward = (cos, sin), right = (sin, -cos))
	Vector2D fw(c, s), rt(s, -c);
	float f = *forward, r = *strafe;
	bool wo = zeWater && !LsIoFull();
	if (f != 0.0f && LsIoFootingAhead(me, fw * (f > 0.0f ? 1.0f : -1.0f), wo) == 2)
		f = 0.0f;
	if (r != 0.0f && LsIoFootingAhead(me, rt * (r > 0.0f ? 1.0f : -1.0f), wo) == 2)
		r = 0.0f;
	// (and the two together: a diagonal off a corner)
	if (f != 0.0f && r != 0.0f)
	{
		Vector2D both = fw * f + rt * r;
		both.NormalizeInPlace();
		if (LsIoFootingAhead(me, both, wo) == 2)
			r = 0.0f;
	}
	if (f == *forward && r == *strafe)
		return;
	*forward = f;
	*strafe = r;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP);
	if (f > 1.0f)
		*buttons |= IN_FORWARD;
	else if (f < -1.0f)
		*buttons |= IN_BACK;
	if (r > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (r < -1.0f)
		*buttons |= IN_MOVELEFT;
}

// Grenade arenas: a bot with HE grenades and nothing else throws as in Grenade War
bool LsIoNadeArena()
{
	return LsIoOn() && LsIoFull() && (s_ready && s_navLoads == g_lsNavLoads);
}

// ---- ls_io --------------------------------------------------------------------------------------------

void LsIoCommand()
{
	// (off: nothing read - reading it links the map's teleports in the nav)
	if (!LsIoOn() || !LsIo::Ready())
	{
		CONSOLE_ECHO("ls_io: nothing read (bot_ls_mapio %s, nav areas %d)\n", cv_bot_ls_mapio.string, int(TheNavAreaList.size()));
		return;
	}
	// ls_io hurt: hurt zones that come on - when the map's timers say, what was seen
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "hurt"))
	{
		void LsHzList();
		LsHzList();
		return;
	}
	// ls_io way <x> <y> <z> <x2> <y2> <z2>: how the flood gets from one spot to another, area by area
	if (CMD_ARGC() >= 8 && FStrEq(CMD_ARGV(1), "way"))
	{
		Vector p1(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4))), p2(Q_atof(CMD_ARGV(5)), Q_atof(CMD_ARGV(6)), Q_atof(CMD_ARGV(7)));
		int from = LsIo::Index(LsIo::AreaAt(p1, 200.0f)), to = LsIo::Index(LsIo::AreaAt(p2, 200.0f));
		if (from < 0 || to < 0)
		{
			CONSOLE_ECHO("ls_io way: no area (%d %d)\n", from, to);
			return;
		}
		std::vector<int> parent(s_areas.size(), -2), how(s_areas.size(), 0);
		std::vector<int> queue(1, from);
		parent[from] = -1;
		for (size_t qi = 0; qi < queue.size() && parent[to] == -2; qi++)
		{
			int i = queue[qi];
			for (int j : s_out[i])
				if (parent[j] == -2 && !s_deadly[j] && !(!s_gateAt[j].empty() && LsIo::Blocked(j, nullptr)))
				{
					parent[j] = i;
					how[j] = 0;
					queue.push_back(j);
				}
			for (int k : s_tOut[i])
				if (parent[s_links[k].to] == -2 && LsIo::LinkLive(s_links[k], nullptr, nullptr))
				{
					parent[s_links[k].to] = i;
					how[s_links[k].to] = 1;
					queue.push_back(s_links[k].to);
				}
		}
		if (parent[to] == -2)
		{
			CONSOLE_ECHO("ls_io way: no way from #%d to #%d\n", s_areas[from]->GetID(), s_areas[to]->GetID());
			return;
		}
		for (int i = to; i >= 0; i = parent[i])
		{
			const Extent *e = s_areas[i]->GetExtent();
			CONSOLE_ECHO("  #%d %.0f %.0f - %.0f %.0f z %.0f%s%s\n", s_areas[i]->GetID(), e->lo.x, e->lo.y, e->hi.x, e->hi.y, s_areas[i]->GetCenter()->z,
				how[i] ? " (teleport)" : "", s_gateAt[i].empty() ? "" : " (a gate can stand here)");
		}
		return;
	}
	// ls_io bot <name part>: what that bot can get to now (switches, arenas)
	if (CMD_ARGC() >= 3 && FStrEq(CMD_ARGV(1), "bot"))
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot() || !p->IsAlive() || !Q_strstr(STRING(p->pev->netname), CMD_ARGV(2)))
				continue;
			CCSBot *bot = static_cast<CCSBot *>(p);
			int at = LsIo::Index(bot->GetLastKnownArea());
			LsIo::Flood(at, nullptr, bot, s_seen);
			const Bot &bt = s_bot[i];
			CONSOLE_ECHO("ls_io bot %s: area #%d region %d, task %s %d goal %.0f %.0f %.0f; reaches %d areas\n", STRING(p->pev->netname), at >= 0 ? s_areas[at]->GetID() : -1,
				LsIo::Region(at), s_taskName[bt.task], bt.what, bt.goal.x, bt.goal.y, bt.goal.z, int(std::count(s_seen.begin(), s_seen.end(), 1)));
			for (size_t si = 0; si < s_switches.size(); si++)
				if (s_switches[si].spotIdx >= 0 && s_seen[s_switches[si].spotIdx])
					CONSOLE_ECHO("  switch %d (%s) seen %d\n", int(si), STRING(((CBaseEntity *)s_switches[si].ent)->pev->targetname), s_seen[s_switches[si].spotIdx]);
			for (size_t ai = 0; ai < s_arenas.size(); ai++)
				if (s_seen[s_arenas[ai].destIdx])
					CONSOLE_ECHO("  arena %d (%s) seen %d\n", int(ai), s_arenas[ai].name, s_seen[s_arenas[ai].destIdx]);
			break;
		}
		return;
	}
	// ls_io deadly: each trigger_hurt that kills, and whether it's a deadly floor (old rule: unnamed
	// only; now: named too unless the map switches it), with the areas it covers
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "deadly"))
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
		{
			if (pEnt->pev->dmg < 50.0f)
				continue;
			bool named = !FStringNull(pEnt->pev->targetname), off = (pEnt->pev->spawnflags & 2) != 0;
			bool switched = named && LsIo::Targeted(STRING(pEnt->pev->targetname));
			bool oldRule = !named && !off, newRule = !off && pEnt->pev->solid != SOLID_NOT && !switched;
			Vector lo = pEnt->pev->origin + pEnt->pev->mins, hi = pEnt->pev->origin + pEnt->pev->maxs;
			int areas = 0;
			for (size_t i = 0; i < s_areas.size(); i++)
			{
				const Vector *c = s_areas[i]->GetCenter();
				areas += (c->x >= lo.x && c->x <= hi.x && c->y >= lo.y && c->y <= hi.y && c->z <= hi.z + 2.0f && c->z + HumanHeight >= lo.z - 2.0f) ? 1 : 0;
			}
			CONSOLE_ECHO("  hurt '%s' dmg %.0f%s%s%s box %.0f %.0f %.0f - %.0f %.0f %.0f: %d areas; deadly floor: old %s, now %s\n", STRING(pEnt->pev->targetname), pEnt->pev->dmg,
				off ? " (starts off)" : "", switched ? " (switched by the map)" : "", pEnt->pev->solid == SOLID_NOT ? " (off now)" : "", lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, areas,
				oldRule ? "yes" : "no", newRule ? "yes" : "no");
		}
		CONSOLE_ECHO("ls_io deadly: %d areas deadly now\n", int(std::count(s_deadly.begin(), s_deadly.end(), 1)));
		return;
	}
	// ls_io pits: rooms with no way back to a spawn and nothing worth it, how they're got into on foot
	if (CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "pits"))
	{
		for (size_t k = 0; k < s_pitList.size(); k++)
		{
			const Pit &pt = s_pitList[k];
			CONSOLE_ECHO("  pit %d: %d areas at %.0f %.0f %.0f, %d ways in on foot (drop %.0f to %.0f): %s\n", int(k), pt.areas, pt.at.x, pt.at.y, pt.at.z, pt.entries,
				pt.minDrop, pt.maxDrop, pt.kept ? "a pit, kept out of" : pt.entries ? "walked in on the level - the nav missing a way out, left alone" : "no way in on foot");
		}
		CONSOLE_ECHO("ls_io pits: %d rooms, %d areas kept out of\n", int(s_pitList.size()), s_pits);
		return;
	}
	bool all = CMD_ARGC() >= 2 && FStrEq(CMD_ARGV(1), "all");
	CONSOLE_ECHO("ls_io: %d areas, %d regions (T spawn %d, CT spawn %d), %d gates, %d teleports, %d links (%d into traps, left out), %d areas a trap on foot%s\n", int(s_areas.size()), s_regions,
		s_home[0], s_home[1], int(s_gates.size()), int(s_teles.size()), int(s_links.size()), int(s_trapLinks.size()), s_pits, LsIoTelesOnly() ? " - teleports only" : "");
	for (size_t i = 0; i < s_arenas.size(); i++)
	{
		const Arena &a = s_arenas[i];
		char guns[128] = "";
		for (int k = 0; k < G_KINDS; k++)
			if (a.guns & (1 << k))
			{
				Q_strlcat(guns, " ");
				Q_strlcat(guns, s_gName[k]);
			}
		CONSOLE_ECHO("  arena %d '%s': region %d at %.0f %.0f %.0f, guns:%s\n", int(i), a.name, a.region, a.at.x, a.at.y, a.at.z, guns[0] ? guns : " none");
	}
	Fx fx;
	for (size_t i = 0; i < s_switches.size(); i++)
	{
		const Switch &sw = s_switches[i];
		LsIo::SwitchFx(sw, fx);
		if (!all && sw.kind == SW_WALK && fx.movers.empty() && fx.changes.empty())
			continue;
		CBaseEntity *pEnt = sw.ent;
		char what[256] = "";
		int gates = 0;
		for (CBaseEntity *pM : fx.movers)
			for (const Gate &g : s_gates)
				gates += (CBaseEntity *)g.door == pM ? 1 : 0;
		Q_snprintf(what, sizeof(what), "%d movers (%d gates), %d teleports, %d changes, %d equips%s", int(fx.movers.size()), gates, int(fx.teles.size()),
			int(fx.changes.size()), int(fx.equips.size()), fx.strip ? ", strips" : "");
		CONSOLE_ECHO("  switch %d %s '%s' -> '%s' at %.0f %.0f %.0f (%s) region %d%s: %s; pressed %d (people %d)\n", int(i), sw.kind == SW_USE ? "use" : sw.kind == SW_SHOOT ? "shoot" : "walk",
			pEnt ? STRING(pEnt->pev->targetname) : "?", pEnt ? STRING(pEnt->pev->target) : "?", sw.at.x, sw.at.y, sw.at.z, pEnt ? STRING(pEnt->pev->classname) : "",
			LsIo::Region(sw.spotIdx), LsIo::SwitchReady(sw, nullptr) ? "" : " (not ready)", what, sw.presses, sw.humanPresses);
	}
	for (size_t i = 0; i < s_teles.size(); i++)
	{
		CBaseEntity *pT = s_teles[i].ent;
		char dests[256] = "";
		for (string_t d : s_teles[i].dests)
		{
			Q_strlcat(dests, " ");
			Q_strlcat(dests, STRING(d));
		}
		int links = 0;
		for (const TLink &l : s_links)
			links += l.tele == int(i) ? 1 : 0;
		const Tele &t = s_teles[i];
		CONSOLE_ECHO("  teleport %d '%s' now -> '%s' (%d links), can go:%s; at %.0f %.0f %.0f%s%s, %d areas under it\n", int(i), pT ? STRING(pT->pev->targetname) : "?",
			pT ? STRING(pT->pev->target) : "?", links, dests, pT ? pT->Center().x : 0.0f, pT ? pT->Center().y : 0.0f, pT ? pT->Center().z : 0.0f, t.thin ? " (thin)" : t.dropIn ? " (fallen into)" : "",
			t.picked ? " (picked by the map)" : "", int(t.under.size()));
		for (const TLink &l : s_links)
			if (l.tele == int(i))
				CONSOLE_ECHO("    link #%d -> #%d: %s, costs %.0f\n", s_areas[l.from]->GetID(), s_areas[l.to]->GetID(),
					l.detour == 1 ? "same floor (walks back)" : l.detour == 2 ? "something there" : l.detour == 3 ? "no way out" : l.detour == 4 ? "a way out elsewhere" : l.detour == 5 ? "a detour" : "-", 60.0f + l.extra);
		for (size_t k = 0; k < t.dests.size(); k++)
		{
			char why[96] = "";
			int w = t.why[k];
			if (w < 0)
				Q_strlcpy(why, "; a way back");
			else if (w > 0)
				Q_snprintf(why, sizeof(why), "; one way, but there:%s%s%s%s%s", (w & W_SPAWN) ? " spawn" : "", (w & W_GOAL) ? " objective" : "",
					(w & W_GUNS) ? " guns" : "", (w & W_PRESS) ? " a button" : "", (w & W_PICKED) ? " picked by the map" : "");
			CONSOLE_ECHO("    -> '%s': lands %s (area #%d, region %d), %d links%s%s%s\n", STRING(t.dests[k]), s_landName[t.how[k]],
				t.land[k] >= 0 ? s_areas[t.land[k]]->GetID() : -1, LsIo::Region(t.land[k]), t.nLinks[k], t.trap[k] ? ": " : "", s_trapName[t.trap[k]], why);
		}
	}
	for (size_t i = 0; i < s_gates.size(); i++)
	{
		Gate &g = s_gates[i];
		GateLook(g);
		CBaseEntity *pD = g.door;
		int across = int(std::count(g.across.begin(), g.across.end(), 1));
		CONSOLE_ECHO("  gate %d %s '%s': across %d of %d areas it can stand in\n", int(i), pD ? STRING(pD->pev->classname) : "?", pD ? STRING(pD->pev->targetname) : "?",
			across, int(g.cand.size()));
	}
	for (size_t i = 0; i < s_equips.size(); i++)
	{
		const Equip &q = s_equips[i];
		if (!all && i > 40)
			break;
		CONSOLE_ECHO("  %s %d at %.0f %.0f %.0f region %d: %s\n", q.strip ? "strip" : "equip", int(i), q.at.x, q.at.y, q.at.z, q.region, q.what[0] ? q.what : "-");
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsBot() || !p->IsAlive())
			continue;
		const Bot &bt = s_bot[i];
		int a = LsIo::Index(LsIo::AreaAt(p->pev->origin, 200.0f));
		CONSOLE_ECHO("  bot %s: region %d, task %s %d\n", STRING(p->pev->netname), LsIo::Region(a), s_taskName[bt.task], bt.what);
	}
}

// (learning a nav: every place a teleport can send you is learned too)
CNavNode *LsIoSeedSearch(std::vector<int> &seeded)
{
	if (!LsIoLearn())
		return nullptr;
	CBaseEntity *pDest = nullptr;
	while ((pDest = UTIL_FindEntityByClassname(pDest, "info_teleport_destination")) != nullptr)
	{
		int idx = pDest->entindex();
		if (std::find(seeded.begin(), seeded.end(), idx) != seeded.end())
			continue;
		seeded.push_back(idx);
		Vector pos = pDest->pev->origin;
		pos.x = floorf(pos.x / GenerationStepSize + 0.5f) * GenerationStepSize;
		pos.y = floorf(pos.y / GenerationStepSize + 0.5f) * GenerationStepSize;
		TraceResult tr;
		UTIL_TraceLine(pos + Vector(0, 0, 8.0f), pos - Vector(0, 0, 400.0f), ignore_monsters, nullptr, &tr);
		if (tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
			continue;
		pos.z = tr.vecEndPos.z;
		if (CNavNode::GetNode(&pos) || TheNavAreaGrid.GetNavArea(&pos, HumanHeight))
			continue;
		Vector n = tr.vecPlaneNormal;
		return new CNavNode(&pos, &n, nullptr);
	}
	return nullptr;
}

// ---- hurt zones that switch on ---------------------------------------------------------------------------
// A trigger_hurt the map switches on kills whoever stands in it then. fun_allinone's spawn rooms are one: a
// multi_manager ("reset", running from the round's restart) toggles the rooms' trigger_hurt on 24 s later and off
// at 26, and everyone still in either room dies - on cut6/cut7b 3-38 bots in ten minutes, nearly all in rounds where
// a whole room stayed: waiting a turn at the airlock button, or hunting about the room with nothing to do, though both
// rooms have open ways out to the button corridors.
// What the map's own timers say is read as it runs: every multi_manager counting down (and what it starts in
// turn - other managers, trigger_relays, with their delays) gives the moments each zone's name gets fired, and
// each firing toggles it, so a zone knows when it comes on and goes off again. A zone nothing readable switches
// (a button's trap with a delay of its own, a mover) falls back on what was seen: the time into the round it came on
// in an earlier round. A bot in a zone that's due gets out to the nearest floor outside it, early enough to walk it,
// before anything else (a button, a ride, an arena); one with nothing to do in it (waiting its turn at a button,
// hunting about) doesn't wait there once it's counting down; and no path goes into one that's on or about to be.

cvar_t cv_bot_ls_hurtzone = { "bot_ls_hurtzone", "1", FCVAR_SERVER, 1.0f, nullptr };	// 0: none of this (as before)
// (bot_ls_hurtzone_rescue: people shut in a zone counting down - the nearest goes out through an airlock at once and
// presses it only from inside, the first out presses the button that moves most of the zone's edge before a gun, the
// rest wait at the nearest shut way out. Off by default: on fun_allinone it didn't cut the wipes - 15-69 laser deaths in
// 16 ten-minute runs over its versions against 0-34 without it; the airlock and the walk to an arena button took too long
// (round start to the press 15-20 s of the 22), and crowds at the shut exits)
cvar_t cv_bot_ls_hurtzone_rescue = { "bot_ls_hurtzone_rescue", "0", FCVAR_SERVER, 0.0f, nullptr };

namespace LsHz
{
struct Zone
{
	EntityHandle<CBaseEntity> ent;
	bool armed = false;			// starts off, or something can fire it: a floor that can turn deadly
	bool wasOn = false;
	bool timed = false;			// the map's timers have said when it comes on (then the round-time guess isn't used)
	float onAt = -1.0f;			// round time it came on in an earlier round, nothing readable having said so (-1 never)
	float lastFor = 2.0f;		// how long it stayed on last time
	float onSince = -1.0f;
	float nextOn = -1.0f;		// from the timers: when it comes on next (-1 not known), and goes off after that
	float nextOff = -1.0f;
	float saidOn = -1.0f;		// (trace: the moment the timers said it'd come on, to check against when it did)
	Vector lo, hi;
};
static std::vector<Zone> s_zones;
static char s_map[64] = "";
static float s_round = -1.0f, s_updAt = 0.0f;
static std::vector<unsigned char> s_areaZone;	// map I/O area index -> 1 + zone (0: none; the first zone it's in)
static int s_areaNavLoads = -1;
static size_t s_areaCount = 0;

static CBaseEntity *Ent(const Zone &z)
{
	CBaseEntity *p = z.ent;
	return (p && p->pev && !(p->pev->flags & FL_KILLME) && !FNullEnt(p->edict())) ? p : nullptr;
}

static bool Live(CBaseEntity *p)
{
	return p && p->pev->solid != SOLID_NOT;
}

static bool InBox(const Zone &z, const Vector &feet, float pad)
{
	return feet.x > z.lo.x - pad && feet.x < z.hi.x + pad && feet.y > z.lo.y - pad && feet.y < z.hi.y + pad
		&& feet.z + HumanHeight > z.lo.z && feet.z < z.hi.z + 2.0f;
}

static bool MmRunning(CMultiManager *m)
{
	return m->m_pfnThink && m->pev->nextthink > 0.0f && m->m_startTime > 0.0f && m->m_index < m->m_cTargets;
}

// The moments a name gets fired from now on by what's counting down: a manager fires each of its targets at its
// start + that target's delay; a manager or relay it fires counts on from then (up to 4 deep)
static void Fires(const char *name, float at, int depth, const char *want, std::vector<float> &out)
{
	if (!name || !name[0] || out.size() > 32)
		return;
	if (!Q_strcmp(name, want))
		out.push_back(at);
	if (depth >= 4)
		return;
	for (CBaseEntity *p = nullptr; (p = UTIL_FindEntityByTargetname(p, name)) != nullptr;)
	{
		if (p->pev->flags & FL_KILLME)
			continue;
		if (FClassnameIs(p->pev, "multi_manager"))
		{
			CMultiManager *m = static_cast<CMultiManager *>(p);
			if (!m->m_pfnUse)
				continue;	// (still counting: firing it again does nothing)
			for (int j = 0; j < m->m_cTargets && j < MAX_MM_TARGETS; j++)
				Fires(STRING(m->m_iTargetName[j]), at + m->m_flTargetDelay[j], depth + 1, want, out);
		}
		else if (FClassnameIs(p->pev, "trigger_relay") && !FStringNull(p->pev->target))
			Fires(STRING(p->pev->target), at + static_cast<CBaseDelay *>(p)->m_flDelay, depth + 1, want, out);
	}
}

static void Build()
{
	std::vector<Zone> old;
	old.swap(s_zones);
	for (CBaseEntity *p = nullptr; (p = UTIL_FindEntityByClassname(p, "trigger_hurt")) != nullptr;)
	{
		if (p->pev->dmg < 10.0f || (p->pev->flags & FL_KILLME) || s_zones.size() >= 64)
			continue;
		Zone z;
		z.ent = EntityHandle<CBaseEntity>(p);
		z.lo = p->pev->absmin;
		z.hi = p->pev->absmax;
		z.wasOn = Live(p);
		z.armed = (p->pev->spawnflags & SF_TRIGGER_HURT_START_OFF) || (!FStringNull(p->pev->targetname) && LsIo::Targeted(STRING(p->pev->targetname)));
		for (const Zone &o : old)
			if (Ent(o) == p)
			{
				z.onAt = o.onAt;
				z.timed = o.timed;
				z.lastFor = o.lastFor;
			}
		if (z.armed)
			s_zones.push_back(z);
	}
	s_areaNavLoads = -1;
}

// Which zone each map I/O area is in (its middle, a step's pad round the box)
static void Areas()
{
	if (s_areaNavLoads == s_navLoads && s_areaCount == s_areas.size())
		return;
	s_areaNavLoads = s_navLoads;
	s_areaCount = s_areas.size();
	s_areaZone.assign(s_areas.size(), 0);
	for (size_t i = 0; i < s_areas.size(); i++)
		for (size_t k = 0; k < s_zones.size() && k < 250; k++)
			if (InBox(s_zones[k], *s_areas[i]->GetCenter(), 16.0f))
			{
				s_areaZone[i] = (unsigned char)(k + 1);
				break;
			}
}

static void Update()
{
	if (cv_bot_ls_hurtzone.value <= 0.0f)
		return;
	float now = gpGlobals->time;
	float rs = CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)))
	{
		Q_strlcpy(s_map, STRING(gpGlobals->mapname));
		s_zones.clear();
		Build();
		s_round = rs;
		s_updAt = 0.0f;
	}
	else if (rs != s_round)
	{
		Build();	// (a round restart may have put entities back or removed them; what was learnt about ones still there is kept)
		s_round = rs;
	}
	if (now < s_updAt && s_updAt < now + 1.0f)
		return;
	s_updAt = now + 0.2f;
	// (Zombie Escape: the map's end - a trigger_hurt that starts off, 1000+ damage, switched on by name - is the ZE mode's to
	// read (cs_bot_ls_ze.cpp): its box takes in the escape it spares, so as a zone here the humans at the escape walked out
	// of it into the kill as it came due, and no path led into the escape once it was pressed)
	size_t had = s_zones.size();
	s_zones.erase(std::remove_if(s_zones.begin(), s_zones.end(), [](const Zone &z) {
		CBaseEntity *p = Ent(z);
		return !p || (LsZeOn() && p->pev->dmg >= 1000.0f && (p->pev->spawnflags & SF_TRIGGER_HURT_START_OFF) && !FStringNull(p->pev->targetname));
	}), s_zones.end());
	if (s_zones.size() != had)
		s_areaNavLoads = -1;
	if (s_zones.empty())
		return;
	// what's counting down now
	std::vector<CMultiManager *> running;
	for (CBaseEntity *p = nullptr; (p = UTIL_FindEntityByClassname(p, "multi_manager")) != nullptr;)
		if (!(p->pev->flags & FL_KILLME) && MmRunning(static_cast<CMultiManager *>(p)))
			running.push_back(static_cast<CMultiManager *>(p));
	float t = now - rs;
	std::vector<float> fires;
	for (Zone &z : s_zones)
	{
		CBaseEntity *p = Ent(z);
		bool on = Live(p);
		if (on && !z.wasOn)
		{
			z.onSince = now;
			if (!z.timed && t > 0.0f && t < 600.0f)
				z.onAt = z.onAt < 0.0f ? t : Q_min(z.onAt, t);
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_hurtzone: zone %d on at %.1f (round %.1f s)%s\n", p->entindex(), now, t,
					z.saidOn > 0.0f ? UTIL_VarArgs(", the timers said %.1f", z.saidOn) : ", nothing said so");
			z.saidOn = -1.0f;
		}
		else if (!on && z.wasOn && z.onSince > 0.0f)
			z.lastFor = Q_clamp(now - z.onSince, 0.5f, 30.0f);
		z.wasOn = on;
		z.nextOn = z.nextOff = -1.0f;
		if (FStringNull(p->pev->targetname))
			continue;
		const char *name = STRING(p->pev->targetname);
		fires.clear();
		for (CMultiManager *m : running)
			for (int j = m->m_index; j < m->m_cTargets && j < MAX_MM_TARGETS; j++)
				Fires(STRING(m->m_iTargetName[j]), m->m_startTime + m->m_flTargetDelay[j], 1, name, fires);
		if (fires.empty())
			continue;
		std::sort(fires.begin(), fires.end());
		// (each firing toggles it: on, off, on...)
		bool st = on;
		for (float f : fires)
		{
			if (f < now - 0.05f)
				continue;
			st = !st;
			if (st && z.nextOn < 0.0f && !on)
				z.nextOn = f;
			else if (!st && (on || z.nextOn >= 0.0f) && z.nextOff < 0.0f)
				z.nextOff = f;
		}
		if (z.nextOn >= 0.0f)
		{
			z.timed = true;
			z.saidOn = z.nextOn;
		}
	}
}

// Seconds till it's on (0: on now; a big number: nothing says it's coming)
static float DueIn(const Zone &z, float now, float roundTime)
{
	CBaseEntity *p = Ent(z);
	if (!p)
		return 1.0e6f;
	if (Live(p))
		return 0.0f;
	if (z.nextOn >= 0.0f)
		return Q_max(0.0f, z.nextOn - now);
	// (nothing readable: about the time into the round it came on before - only if the timers never said)
	if (!z.timed && z.onAt > 0.0f && roundTime < z.onAt + z.lastFor + 1.0f)
		return Q_max(0.0f, z.onAt - roundTime);
	return 1.0e6f;
}

static float RoundTime()
{
	return gpGlobals->time - (CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f);
}

static Vector Feet(CBasePlayer *p)
{
	return p->pev->origin - Vector(0, 0, (p->pev->flags & FL_DUCKING) ? 18.0f : 36.0f);
}

// The zone it's standing in (or a step from), -1 none
static int ZoneOf(const Vector &feet, float pad)
{
	for (size_t k = 0; k < s_zones.size(); k++)
		if (Ent(s_zones[k]) && InBox(s_zones[k], feet, pad))
			return int(k);
	return -1;
}
} // namespace LsHz

// A path into a zone that's on, or comes on before it'd be across (6 s), is no way - unless it's in that zone now
// (its way out goes through it)
bool LsHzAreaBlocked(CCSBot *bot, int i)
{
	using namespace LsHz;
	if (cv_bot_ls_hurtzone.value <= 0.0f || s_zones.empty())
		return false;
	Areas();
	if (i < 0 || i >= int(s_areaZone.size()) || !s_areaZone[i])
		return false;
	int k = s_areaZone[i] - 1;
	if (k >= int(s_zones.size()) || DueIn(s_zones[k], gpGlobals->time, RoundTime()) > 6.0f)
		return false;
	return !InBox(s_zones[k], Feet(bot), 16.0f);
}

void LsIoDropWait(CCSBot *bot);
// Shut in a zone that's counting down, no walk out: not queuing at the airlock behind whoever's taking it, but at the
// nearest shut way out of the zone, to be through it the moment it opens (an arena button lowers fun_allinone's wall).
// Not the one on its way to a press (its press is the way), and not while nobody of its side is out or pressing
// (then the map I/O picks someone for the airlock)
static bool LsHzWaitAtExit(CCSBot *me, int zk)
{
	using namespace LsHz;
	int mi = me->entindex();
	if (mi < 1 || mi > MAX_CLIENTS || zk < 0 || zk >= int(s_zones.size()))
		return false;
	if (LsIo::s_bot[mi].task == T_PRESS)
		return false;
	bool helper = false;
	for (int i = 1; i <= gpGlobals->maxClients && !helper; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == me || !p->IsAlive() || p->m_iTeam != me->m_iTeam)
			continue;
		helper = !InBox(s_zones[zk], Feet(p), 16.0f) || (p->IsBot() && LsIo::s_bot[i].task == T_PRESS);
	}
	if (!helper)
		return false;
	const Zone &z = s_zones[zk];
	Vector best;
	float bestD = 1.0e9f;
	for (const LsIo::Gate &g : s_gates)
		for (size_t j = 0; j < g.cand.size() && j < g.across.size(); j++)
		{
			int a = g.cand[j];
			if (!g.across[j] || a < 0 || a >= int(s_areas.size()) || !InBox(z, *s_areas[a]->GetCenter(), 64.0f))
				continue;
			float d = (*s_areas[a]->GetCenter() - me->pev->origin).Length();
			if (d < bestD)
			{
				bestD = d;
				best = *s_areas[a]->GetCenter();
			}
		}
	if (bestD > 1.0e8f)
		return false;
	LsIoDropWait(me);
	if ((best - me->pev->origin).Make2D().IsLengthGreaterThan(90.0f))
	{
		if ((best - me->m_lsHzGoal).IsLengthGreaterThan(48.0f) || !me->IsMovingTo())
		{
			me->m_lsHzGoal = best;
			me->MoveTo(&me->m_lsHzGoal, FASTEST_ROUTE);
			me->LsWhy("hurt zone: waits at the shut way out");
		}
	}
	else if (me->IsMovingTo())
		me->Idle();
	return true;
}

bool LsIoBusyElsewhere(CCSBot *bot);
bool CCSBot::LsHurtZoneTick()
{
		if (cv_bot_ls_hurtzone.value <= 0.0f || !IsAlive() || IsUsingLadder())
		return false;
	LsHz::Update();
	if (LsHz::s_zones.empty())
		return false;
	float now = gpGlobals->time;
	if (now < m_lsHzAt && m_lsHzAt < now + 1.0f)
		return now < m_lsHzUntil;
	m_lsHzAt = now + 0.25f;
	float t = LsHz::RoundTime();
	if (CSGameRules() && CSGameRules()->IsFreezePeriod())
		return false;
	int k = LsHz::ZoneOf(LsHz::Feet(this), 16.0f);
	if (k < 0)
	{
		m_lsHzUntil = 0.0f;
		return false;
	}
	const LsHz::Zone &z = LsHz::s_zones[k];
	float due = LsHz::DueIn(z, now, t);
	if (due > 30.0f)
	{
		m_lsHzUntil = 0.0f;
		return false;
	}
	if (cv_bot_ls_trace.value > 1.0f && now - m_lsHzNoteAt > 3.0f)
	{
		m_lsHzNoteAt = now;
		LsTraceNote(UTIL_VarArgs("hurt zone: in it, due %.1f", due));
	}
	// the nearest floor outside every zone due before it'd get there: of the nearest few, the shortest walk
	struct Cand { CNavArea *area; float d; };
	std::vector<Cand> cands;
	for (CNavArea *a : TheNavAreaList)
	{
		float d = float((*a->GetCenter() - pev->origin).Length());
		if (d > 1500.0f)
			continue;
		bool bad = false;
		for (const LsHz::Zone &o : LsHz::s_zones)
			if (LsHz::InBox(o, *a->GetCenter(), 40.0f) && LsHz::DueIn(o, now, t) < 30.0f)
			{
				bad = true;
				break;
			}
		if (!bad)
			cands.push_back({ a, d });
	}
	std::sort(cands.begin(), cands.end(), [](const Cand &x, const Cand &y) { return x.d < y.d; });
	PathCost cost(this, FASTEST_ROUTE, true);
	Vector bestAt;
	float bestWay = 1.0e9f;
	for (size_t c = 0; c < cands.size() && c < 10; c++)
	{
		float way = m_lastKnownArea ? NavAreaTravelDistance(m_lastKnownArea, cands[c].area, cost) : -1.0f;
		if (way >= 0.0f && way < bestWay)
		{
			bestWay = way;
			bestAt = *cands[c].area->GetCenter();
		}
	}
	if (bestWay > 1.0e8f && cv_bot_ls_hurtzone_rescue.value > 0.0f && LsHzWaitAtExit(this, k))
	{
		m_lsHzUntil = now + 1.0f;
		return true;
	}
	if (bestWay > 1.0e8f)
	{
		// (no walk found to any of them: noted, and what it was doing - a ride, a button - goes on)
		if (cv_bot_ls_trace.value > 0.0f && now - m_lsHzWayNoteAt > 3.0f)
		{
			m_lsHzWayNoteAt = now;
			// (what's in the way: a plain walk to the nearest, and the floors round it a path can't use - shut gates, the zone)
			ShortestPathCost plain;
			float pw = (m_lastKnownArea && !cands.empty()) ? NavAreaTravelDistance(m_lastKnownArea, cands[0].area, plain) : -2.0f;
			int gates = 0, zone = 0, other = 0, near = 0;
			for (size_t i = 0; i < s_areas.size(); i++)
			{
				if ((*s_areas[i]->GetCenter() - pev->origin).IsLengthGreaterThan(400.0f))
					continue;
				near++;
				if (!s_gateAt[i].empty() && LsIo::Blocked(int(i), nullptr))
					gates++;
				else if (LsHzAreaBlocked(this, int(i)))
					zone++;
				else if (LsIoCost(this, s_areas[i], nullptr, 1.0f) < 0.0f)
					other++;
			}
			LsTraceNote(UTIL_VarArgs("hurt zone: no way out found (%d floors, nearest #%d plain walk %.0f; area #%d; within 400: %d, shut gates %d, zone %d, other %d; due %.1f)",
				int(cands.size()), cands.empty() ? -1 : int(cands[0].area->GetID()), pw, m_lastKnownArea ? int(m_lastKnownArea->GetID()) : -1,
				near, gates, zone, other, due));
		}
		m_lsHzUntil = 0.0f;
		return false;
	}
	// when to go: on now - at once; due - in time to walk it with room to spare (a crowd, a door); and one with
	// nothing to do in here (waiting its turn, hunting about the room) goes as soon as it's counting down
	float walk = bestWay / 200.0f + 3.0f;
	const char *why = nullptr;
	if (due <= 0.0f)
		why = "hurt zone: on - out of it";
	else if (due < walk + 4.0f)
		why = "hurt zone: out before it comes on";
	else if (due < 20.0f && !::LsIoBusyElsewhere(this))
		why = "hurt zone: not waiting in it";
	if (!why)
	{
		m_lsHzUntil = 0.0f;
		return false;
	}
	// (mid-fight it stays in the fight till it's close)
	if ((IsAttacking() || m_isEnemyVisible) && due > walk + 1.0f)
	{
		if (cv_bot_ls_trace.value > 0.0f && now - m_lsHzWayNoteAt > 3.0f)
		{
			m_lsHzWayNoteAt = now;
			LsTraceNote(UTIL_VarArgs("hurt zone: in a fight, due %.1f", due));
		}
		return false;
	}
	{
		void LsIoDropWait(CCSBot *bot);
		LsIoDropWait(this);
	}
	if (now >= m_lsHzUntil || (bestAt - m_lsHzGoal).IsLengthGreaterThan(48.0f) || !IsMovingTo())
	{
		LsWhy(why);
		m_lsHzGoal = bestAt;
		MoveTo(&m_lsHzGoal, FASTEST_ROUTE);
	}
	m_lsHzUntil = now + 1.0f;
	Run();
	return true;
}

// Step 0 of the map I/O think (above)
bool LsHzRescue(CCSBot *me, int at)
{
	using namespace LsHz;
	int mi = me->entindex();
	if (cv_bot_ls_hurtzone.value <= 0.0f || cv_bot_ls_hurtzone_rescue.value <= 0.0f || mi < 1 || mi > MAX_CLIENTS)
		return false;
	LsIo::Bot &b = LsIo::s_bot[mi];
	Update();
	float now = gpGlobals->time, t = RoundTime();
	int zk = -1;
	// (shut in one that's counting down, nobody of its side out yet or on the way to an airlock: the one nearest an
	// airlock goes through it now - the first out presses the button that lets the rest out, and the earlier the better)
	int mine = ZoneOf(Feet(me), 16.0f);
	if (mine >= 0)
	{
		float due = DueIn(s_zones[mine], now, t);
		if (due < 3.0f || due > 30.0f)
			return false;
		if (b.task == T_PRESS && b.what >= 0 && LsIoAirlockPress(b.what) && LsIo::SwitchReady(s_switches[b.what], me) && now - b.goalAt < 10.0f)
			return true;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == me || !p->IsAlive() || p->m_iTeam != me->m_iTeam)
				continue;
			if (!InBox(s_zones[mine], Feet(p), 16.0f))
				return false;
			if (p->IsBot() && LsIo::s_bot[i].task == T_PRESS && LsIoAirlockPress(LsIo::s_bot[i].what))
				return false;
		}
		int best = -1;
		float bestD = 1.0e9f;
		PathCost cost(me, FASTEST_ROUTE, true);
		CNavArea *from = me->GetLastKnownArea();
		for (size_t si = 0; si < s_switches.size(); si++)
		{
			const LsIo::Switch &sw = s_switches[si];
			if (sw.spotIdx < 0 || sw.spotIdx >= int(s_areas.size()) || !LsIo::SwitchReady(sw, me) || !LsIoAirlockPress(int(si)) || !from)
				continue;
			float d = NavAreaTravelDistance(from, s_areas[sw.spotIdx], cost);
			if (d >= 0.0f && d < bestD)
			{
				bestD = d;
				best = int(si);
			}
		}
		if (best < 0)
			return false;
		// (the nearest of its side to it goes)
		const LsIo::Switch &sw = s_switches[best];
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && p != me && p->IsAlive() && p->IsBot() && p->m_iTeam == me->m_iTeam
				&& (p->pev->origin - sw.spot).Length() + 30.0f < (me->pev->origin - sw.spot).Length())
				return false;
		}
		b.task = T_PRESS;
		b.what = best;
		b.goal = sw.spot;
		b.goalIdx = sw.spotIdx;
		b.pressSince = -1.0f;
		b.goalAt = now;
		me->MoveTo(&b.goal, FASTEST_ROUTE);
		me->LsWhy("fun: out through the airlock first (to let them out)");
		return true;
	}
	if (mine < 0)
		for (size_t k = 0; k < s_zones.size() && zk < 0; k++)
		{
			float due = DueIn(s_zones[k], now, t);
			if (due < 1.0f || due > 25.0f)
				continue;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (p && p != me && p->IsAlive() && p->m_iTeam == me->m_iTeam && InBox(s_zones[k], Feet(p), 0.0f))
				{
					zk = int(k);
					break;
				}
			}
		}
	if (zk < 0)
	{
		if (b.rescue)
		{
			b.rescue = false;
			if (b.task == T_PRESS)
				b.task = T_NONE;
		}
		return false;
	}
	if (b.rescue && b.task == T_PRESS && b.what >= 0 && b.what < int(s_switches.size()) && LsIo::SwitchReady(s_switches[b.what], me) && now - b.goalAt < 12.0f)
		return true;	// (on its way to it: LsIoPostUpdate presses it)
	b.rescue = false;
	// (standing in an airlock whose button's still up: that first - it's this one's way out to the button that lets
	// the rest out; a walk on the nav "through" its shut outer gate isn't one)
	for (size_t si = 0; si < s_switches.size(); si++)
	{
		const LsIo::Switch &sw = s_switches[si];
		if (sw.spotIdx < 0 || !LsIo::SwitchReady(sw, me) || (sw.spot - me->pev->origin).Make2D().IsLengthGreaterThan(80.0f) || !LsIoAirlockPress(int(si)))
			continue;
		if (b.task != T_PRESS || b.what != int(si))
		{
			b.task = T_PRESS;
			b.what = int(si);
			b.goal = sw.spot;
			b.goalIdx = sw.spotIdx;
			b.pressSince = -1.0f;
			b.goalAt = now;
			me->MoveTo(&b.goal, FASTEST_ROUTE);
			me->LsWhy("fun: out through the airlock first (to let them out)");
		}
		return true;
	}
	const Zone &z = s_zones[zk];
	int best = -1;
	float bestD = 1.0e9f;
	int nReady = 0, nReach = 0, nOpen = 0, nShut = 0;
	char shutBy[96] = "";
	LsIo::Fx fx;
	for (size_t si = 0; si < s_switches.size(); si++)
	{
		const LsIo::Switch &sw = s_switches[si];
		if (sw.spotIdx < 0 || !LsIo::SwitchReady(sw, me) || LsIoHandsOff(me, int(si)))
			continue;
		nReady++;
		bool reach = false;
		for (auto &nr : sw.near)
			if (LsIo::SpotReached(nr.first, sw.kind == SW_WALK ? Vector(sw.at.x, sw.at.y, nr.second.z) : nr.second, s_seen))
				reach = true;
		if (!reach)
			continue;
		nReach++;
		LsIo::SwitchFx(sw, fx);
		// (what it moves across the zone's floor or its edge: the more of it, the more likely it's the room's way out -
		// fun_allinone's arena buttons move the wall across both spawn rooms' exits (18 floors), its airlock button two
		// one-floor gates that let out only whoever's inside it. Where each gate stands now isn't used: a train's next
		// stop isn't known from here)
		int edge = 0;
		for (CBaseEntity *pM : fx.movers)
			for (size_t g = 0; g < s_gates.size(); g++)
			{
				if ((CBaseEntity *)s_gates[g].door != pM)
					continue;
				const LsIo::Gate &gt = s_gates[g];
				for (size_t j = 0; j < gt.cand.size(); j++)
					if (gt.cand[j] >= 0 && gt.cand[j] < int(s_areas.size()) && InBox(z, *s_areas[gt.cand[j]]->GetCenter(), 64.0f))
						edge++;
			}
		nOpen += edge >= 3;
		nShut += edge > 0 && edge < 3;
		if (edge < 3)
			continue;
		// (and a walk there now: one still shut in an airlock gets itself out first)
		{
			PathCost cost(me, FASTEST_ROUTE, true);
			CNavArea *from = me->GetLastKnownArea();
			if (!from || sw.spotIdx >= int(s_areas.size()) || NavAreaTravelDistance(from, s_areas[sw.spotIdx], cost) < 0.0f)
			{
				Q_snprintf(shutBy, sizeof(shutBy), "no walk to '%s'", STRING(((CBaseEntity *)sw.ent)->pev->targetname));
				continue;
			}
		}
		float d = (sw.spot - me->pev->origin).Length() - 100.0f * float(edge);
		if (d < bestD)
		{
			bestD = d;
			best = int(si);
		}
	}
	if (best < 0 || LsIoClaimed(me, best))
	{
		if (cv_bot_ls_trace.value > 0.0f && now - me->m_lsHzWayNoteAt > 3.0f)
		{
			me->m_lsHzWayNoteAt = now;
			me->LsTraceNote(UTIL_VarArgs("hurt zone: teammates in it, no button to let them out (ready %d, in reach %d, moving its edge %d, a gate or two %d, claimed %d) %s",
				nReady, nReach, nOpen, nShut, best >= 0, shutBy));
		}
		return false;
	}
	const LsIo::Switch &sw = s_switches[best];
	b.task = T_PRESS;
	b.what = best;
	b.goal = sw.kind == SW_WALK ? Vector(sw.at.x, sw.at.y, sw.spot.z) : sw.spot;
	b.goalIdx = sw.spotIdx;
	b.pressSince = -1.0f;
	b.goalAt = now;
	b.rescue = true;
	me->MoveTo(&b.goal, FASTEST_ROUTE);
	me->LsWhy("fun: lets them out (a button that opens the way out of a floor about to turn deadly)");
	return true;
}

// Getting out of a hurt zone: not held still for a turn it was waiting for in there
void LsIoDropWait(CCSBot *bot)
{
	int me = bot->entindex();
	if (me >= 1 && me <= MAX_CLIENTS && LsIo::s_bot[me].task == T_WAIT)
		LsIo::s_bot[me].task = T_NONE;
}

// On its way out to something - a button, a gun, an arena, an enemy - that isn't in a hurt zone
bool LsIoBusyElsewhere(CCSBot *bot)
{
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	const LsIo::Bot &b = LsIo::s_bot[me];
	if (b.task != T_PRESS && b.task != T_EQUIP && b.task != T_ARENA && b.task != T_ENEMY)
		return false;
	return LsHz::ZoneOf(b.goal - Vector(0, 0, HalfHumanHeight), 0.0f) < 0 && LsHz::ZoneOf(b.goal, 0.0f) < 0;
}

// ls_io hurt: the zones, what the timers say and what's been seen
void LsHzList()
{
	using namespace LsHz;
	Update();
	float now = gpGlobals->time, t = RoundTime();
	CONSOLE_ECHO("ls_io hurt: %d zones that can come on (bot_ls_hurtzone %s), round %.1f s\n", int(s_zones.size()), cv_bot_ls_hurtzone.string, t);
	for (const Zone &z : s_zones)
	{
		CBaseEntity *p = Ent(z);
		if (!p)
			continue;
		CONSOLE_ECHO("  zone %d '%s' dmg %.0f box %.0f %.0f %.0f - %.0f %.0f %.0f: %s; timers: %s; seen on at round %.1f s for %.1f s; due in %.1f\n",
			p->entindex(), STRING(p->pev->targetname), p->pev->dmg, z.lo.x, z.lo.y, z.lo.z, z.hi.x, z.hi.y, z.hi.z, Live(p) ? "ON" : "off",
			z.nextOn >= 0.0f ? UTIL_VarArgs("on in %.1f s, off %.1f s later", z.nextOn - now, z.nextOff >= 0.0f ? z.nextOff - z.nextOn : -1.0f) : (z.timed ? "nothing counting now" : "never said"),
			z.onAt, z.lastFor, Q_min(DueIn(z, now, t), 9999.0f));
	}
}
