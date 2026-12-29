/*
*
*   Loner-Strike additions to the CZ bots: riding what moves - trains, lifts and track trains you
*   stand on - read from the map's own entities, nothing written for one map:
*
*   - movers: every func_train, func_tracktrain, func_plat / func_platrot (and func_vehicle, driven:
*     cs_bot_ls_drive.cpp) with a floor to stand on;
*   - stops: where each one comes to rest - a func_train's path_corners with a wait (or a wait for a
*     trigger), a track train's dead ends and the corners that stop it, a lift's top and bottom, and
*     every place one is seen standing still (learned as the map plays);
*   - boarding: the nav areas beside a stop (a step or a jump up, a short drop down) are where you get
*     on and off; a ride from one stop to the next is linked in the nav like a walk, costing the
*     ride's time and the wait for it, so a path takes it when it's the way (an escape train, a lift
*     up to a ledge);
*   - starters: the button or trigger whose chain (multi_managers, relays) reaches the mover: one
*     waiting for a trigger is set going once most of the bots that want it are on, or someone waited
*     long enough;
*   - the ride: a bot walks to the stop, waits beside it (off the rails) till the mover's there and
*     still, steps on (a jump up if it must), stands still in the middle, away from the edges, and
*     gets off at the stop its path leaves from; one with nowhere to be may take a joyride now and
*     then (bot_ls_ride_joy: Fun mode), getting off where it got on. A floor under the nav that's a
*     mover gone elsewhere is no way across.
*
*   bot_ls_ride 1 (0, the default: off - modes with rides turn it on)
*   bot_ls_ride_joy 0-1: how keen a bot with nothing to do is on a joyride
*   ls_ride             what was read (movers, stops, boarding areas, starters) and the counts
*   ls_ride stats       boardings, rides, right stops, falls, give-ups
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>

cvar_t cv_bot_ls_ride = { "bot_ls_ride", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_ride_joy = { "bot_ls_ride_joy", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_drive = { "bot_ls_drive", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_vcombat = { "bot_ls_vcombat", "0", 0, 0.0f, nullptr };

// the game's side of vehicle fights (ls_vehicles.cpp)
bool LsVehWrecked(CBaseEntity *pEnt);
float LsVehHealth(CBaseEntity *pEnt, float *maxHp);
float LsGunReloadLeft(CBaseEntity *pTank);
CBasePlayer *LsLivePlayer(CBaseEntity *pEnt);
int LsVehForgetPlayer(CBaseEntity *pPlayer);

#ifndef SF_TRAIN_WAIT_RETRIGGER
#define SF_TRAIN_WAIT_RETRIGGER 1
#endif

bool LsRideOn()
{
	return cv_bot_ls_ride.value > 0.0f && !TheNavAreaList.empty() && gpGlobals->time >= 3.0f;
}

// (a ferry boarded only onto it: held at the edge while it closes a gap, a gap jumped while it opens one; 0 the old walk-on)
cvar_t cv_bot_ls_ride_ferry_edge = { "bot_ls_ride_ferry_edge", "1", 0, 1.0f, nullptr };
namespace LsRide
{

enum { K_TRAIN, K_TRACK, K_PLAT, K_VEHICLE };
static const char *const s_kindName[] = { "train", "track train", "lift", "vehicle" };

// An entity the ride code holds across frames: by handle (a removed one - or one from before a map change - is never followed),
// and one being removed this frame (FL_KILLME) counts as gone already
struct LiveEnt
{
	EntityHandle<CBaseEntity> h;
	LiveEnt() {}
	LiveEnt(CBaseEntity *p) { h = p; }
	LiveEnt &operator=(CBaseEntity *p) { h = p; return *this; }
	CBaseEntity *Get() const
	{
		CBaseEntity *p = h;
		return (p && p->pev && !(p->pev->flags & FL_KILLME)) ? p : nullptr;
	}
	operator CBaseEntity *() const { return Get(); }
	CBaseEntity *operator->() const { return Get(); }
};

struct Stop
{
	Vector origin;				// the mover's origin when it's here
	bool rest = false;			// it stops here
	bool trig = false;			// ...till something sets it going again
	bool seen = false;			// learned by watching it stand here
	bool crawl = false;			// ...so slow on from here that this is where people get on (a heli hovering at a pad)
	float leave = 0.0f;			// its speed on from here (a path's corner sets it; 0: the mover's own)
	std::vector<int> board;		// areas beside it: getting on and off
	std::vector<Vector> boardAt;	// ...the point on each nearest the mover
	float floor = 0.0f;			// the floor it's boarded on (above its origin: a cage's floor, a flatbed's top)
	float nearGap = -1.0f, nearDz = 0.0f;	// (ls_ride: the nearest area, when none fits)
};

struct Mover
{
	float vStillSince = -1.0f;	// (a vehicle: not 32 from where it was since then - for the race's traffic, a kart stopped 2 s is an obstacle)
	Vector vAnchor = Vector(0, 0, 0);
	LiveEnt ent;
	int kind = K_TRAIN;
	char name[48] = "";
	std::vector<Stop> stops;	// in the order it goes
	bool loop = false;			// back to the first after the last
	std::vector<char> jump;		// per stop: getting to the next one is a teleport (no ride)
	float speed = 100.0f;
	Vector mins, maxs;			// its own box (about its origin)
	bool ferry = false;			// to and fro over a gap, never waiting: got on and off as it passes
	bool cabin = false;			// it has a cabin to get into (read where it crawls by a pad): its middle's place on the mover
	Vector cabinAt;
	float doorX = 0.0f;			// ...and where along it its sides are open (the doors, either side)
	float cabinHalf = 40.0f;	// ...and half its length
	std::vector<float> floors;	// heights above its origin you can stand at (room for a player over them)
	std::vector<int> starters;	// switches whose chain reaches it
	std::vector<int> ghost;		// areas on top of it where the nav was learned (only there while it is)
	// live
	Vector lastOrigin;
	float stillSince = -1.0f;
	int atStop = -1;			// resting at this stop now
	int lastStop = -1;			// ...or last
	float leftAt = -1.0f;		// when it last left a stop
	float movedSince = 0.0f;	// how far it went since it last stood still
	int riders = 0;
	int heading = 0;			// bots on their way to ride it
	int pressBy = 0;			// the bot gone to press its starter
	float pressUntil = 0.0f;
};

enum { SW_USE, SW_SHOOT, SW_WALK };
struct Switch
{
	LiveEnt ent;
	int kind = SW_USE;
	Vector at;
};

struct Link
{
	int mover, from, to;		// stop indexes
	int aFrom, aTo;				// area indexes
	float cost;
};

static char s_map[64] = "";
static int s_navFor = -1;
static float s_roundFor = -2.0f;
static bool s_ready = false;
static std::vector<CNavArea *> s_areas;
static std::vector<Mover> s_movers;
static int s_moversGen = 0;		// (each read of the movers: a bot's mover, stop and link indexes are only for its own)
static std::vector<Switch> s_switches;
static std::vector<Link> s_links;
static std::vector<std::vector<int>> s_linkFrom;	// per area: links out of it
static std::vector<int> s_ghostOf;					// per area: the mover it's on top of (-1 none)
static float s_rebuildAt = -1.0f;

// mounted guns: a map's func_tank family a player can use, through its func_tankcontrols
struct Gun
{
	LiveEnt tank;
	LiveEnt controls;
	Vector useAt;				// the middle of the controls
	bool cannon = false;
	int by = 0;					// the bot going to it or on it
	bool reach = true;			// a nav area beside its controls (else no one walks to it)
	Vector standAt;				// the nav point beside its controls
	int fails = 0;				// bots that couldn't get on it lately
	float failUntil = 0.0f;		// ...left alone till then
};
static std::vector<Gun> s_guns;

static void ReadGuns()
{
	s_guns.clear();
	edict_t *pEdict = nullptr;
	while (!FNullEnt(pEdict = FIND_ENTITY_BY_CLASSNAME(pEdict, "func_tankcontrols")))
	{
		CBaseEntity *pc = CBaseEntity::Instance(pEdict);
		if (!pc || FStringNull(pc->pev->target))
			continue;
		CBaseEntity *pt = UTIL_FindEntityByTargetname(nullptr, STRING(pc->pev->target));
		// (only the gun classes themselves are a CFuncTank: never func_tankcontrols)
		bool isGun = pt && (FClassnameIs(pt->pev, "func_tank") || FClassnameIs(pt->pev, "func_tanklaser") || FClassnameIs(pt->pev, "func_tankrocket")
			|| FClassnameIs(pt->pev, "func_tankmortar"));
		if (!isGun || !(pt->pev->spawnflags & SF_TANK_CANCONTROL))
			continue;
		Gun g;
		g.tank = pt;
		g.controls = pc;
		g.useAt = (pc->pev->absmin + pc->pev->absmax) * 0.5f;
		g.cannon = FClassnameIs(pt->pev, "func_tankmortar") || FClassnameIs(pt->pev, "func_tankrocket");
		// (somewhere to stand at its controls: a nav area beside them, at their height)
		CNavArea *na = TheNavAreaGrid.GetNearestNavArea(&g.useAt, true);
		Vector np = g.useAt;
		if (na)
			na->GetClosestPointOnArea(&g.useAt, &np);
		g.standAt = np;
		// (a floor at the controls' foot: no taller than a step under them, not above them)
		g.reach = na && (np - g.useAt).Make2D().IsLengthLessThan(110.0f) && np.z > pc->pev->absmin.z - 30.0f && np.z < pc->pev->absmax.z + 8.0f;
		s_guns.push_back(g);
	}
}

// counts (ls_ride stats)
struct Counts { int boardings = 0, rides = 0, rightStop = 0, wrongStop = 0, falls = 0, giveUps = 0, joyrides = 0, starts = 0, waits = 0;
	int getIns = 0, drives = 0, arrivals = 0, getOuts = 0, reversals = 0, driveFails = 0, thrownOff = 0, abandoned = 0; float driven = 0.0f;
	int jumps = 0, jumpLands = 0, jumpThrown = 0;	// kart jumps: off a lip, landed at the wheel, thrown off in the air
	// vehicle fights (bot_ls_vcombat)
	int bails = 0, bailsClose = 0, bailsStuck = 0, bailsHurt = 0, backIns = 0, rams = 0, ramsHit = 0, ramsAborted = 0, flees = 0, chases = 0, escapes = 0, wrecked = 0;
	int gunMans = 0, gunFails = 0, gunLeaves = 0, gunShots = 0; float gunTime = 0.0f, fightDrive = 0.0f, fightDriveFire = 0.0f;
	int slides = 0;
	int hits = 0;	// (2.0.1: hit something at the wheel - most of the speed gone at once)
	int snaps = 0, passTries = 0, passBoards = 0, passFails = 0, passOffs = 0, hotDrives = 0, ramsPath = 0, ramsDirect = 0; float passTime = 0.0f, passFight = 0.0f, passFire = 0.0f; };
static Counts s_count;

static int Index(const CNavArea *area)
{
	// (only for the nav it was read from: on a new map's first frames, before the read, the old one's areas are gone -
	// a ZE map's upkeep asked about its links 2 s after ze_jurassicpark4 loaded and read freed memory)
	if (!area || s_navFor != g_lsNavLoads)
		return -1;
	// (areas are numbered from 1 in the order they were read)
	auto it = std::lower_bound(s_areas.begin(), s_areas.end(), area, [](const CNavArea *a, const CNavArea *b) { return a->GetID() < b->GetID(); });
	if (it != s_areas.end() && *it == area)
		return int(it - s_areas.begin());
	return -1;
}

// The mover an area is on top of (-1 none, or an area the read doesn't know: Index -1 - a nav reloaded since, or
// two areas with one ID - was s_ghostOf[-1]. STAB BR-12)
static int GhostOf(const CNavArea *area)
{
	int i = Index(area);
	return i >= 0 && i < int(s_ghostOf.size()) ? s_ghostOf[i] : -1;
}

// The mover's box were its origin there
static void BoxAt(const Mover &m, const Vector &origin, Vector *lo, Vector *hi)
{
	*lo = origin + m.mins;
	*hi = origin + m.maxs;
}

static float TopAt(const Mover &m, const Vector &origin)
{
	return origin.z + m.maxs.z;
}

// Where you can stand on it: down through it from above, every surface with a player's height of
// room over it (a flatbed's top; a cage's floor and its roof), found on at least two of nine spots
static void ReadFloors(Mover &m, CBaseEntity *pEnt)
{
	m.floors.clear();
	Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
	float ox = pEnt->pev->origin.z;
	std::vector<std::pair<float, int>> found;
	for (int ix = 0; ix < 3; ix++)
		for (int iy = 0; iy < 3; iy++)
		{
			float x = lo.x + 12.0f + (hi.x - lo.x - 24.0f) * 0.5f * ix;
			float y = lo.y + 12.0f + (hi.y - lo.y - 24.0f) * 0.5f * iy;
			float z = hi.z + 2.0f;
			for (int n = 0; n < 4 && z > lo.z; n++)
			{
				TraceResult tr;
				TRACE_MODEL(Vector(x, y, z), Vector(x, y, lo.z - 2.0f), point_hull, pEnt->edict(), &tr);
				if (tr.flFraction >= 1.0f || tr.fStartSolid)
					break;
				float hz = tr.vecEndPos.z;
				// (room for a player over it - crouched will do: a heli's low cabin, ridden ducked)
				TraceResult up;
				TRACE_MODEL(Vector(x, y, hz + 1.0f), Vector(x, y, hz + 38.0f), point_hull, pEnt->edict(), &up);
				if (up.flFraction >= 1.0f && !up.fStartSolid)
				{
					bool merged = false;
					for (auto &f : found)
						if (Q_fabs(f.first - (hz - ox)) < 8.0f)
						{
							f.second++;
							merged = true;
							break;
						}
					if (!merged)
						found.push_back({ hz - ox, 1 });
				}
				// (on down, out the bottom of this brush)
				float zz = hz - 1.0f;
				int k = 0;
				for (; k < 64 && zz > lo.z; k++, zz -= 2.0f)
				{
					TraceResult in;
					TRACE_MODEL(Vector(x, y, zz), Vector(x, y, zz - 0.5f), point_hull, pEnt->edict(), &in);
					if (!in.fStartSolid)
						break;
				}
				if (k >= 64)
					break;
				z = zz;
			}
		}
	for (auto &f : found)
		if (f.second >= 2)
			m.floors.push_back(f.first);
	std::sort(m.floors.begin(), m.floors.end());
	if (m.floors.empty())
		m.floors.push_back(m.maxs.z);
}

// 2D distance from a point to a box (0 inside)
static float Dist2D(const Vector &p, const Vector &lo, const Vector &hi)
{
	float dx = p.x < lo.x ? lo.x - p.x : (p.x > hi.x ? p.x - hi.x : 0.0f);
	float dy = p.y < lo.y ? lo.y - p.y : (p.y > hi.y ? p.y - hi.y : 0.0f);
	return sqrtf(dx * dx + dy * dy);
}

static bool Alive(const Mover &m)
{
	CBaseEntity *p = m.ent;
	return p && p->pev->solid == SOLID_BSP && !(p->pev->effects & EF_NODRAW);
}

// ---- reading the map ---------------------------------------------------------------------------------

// The names a switch's chain reaches: its target, through multi_managers and relays
static void Reach(const char *name, int depth, std::vector<const char *> &out)
{
	if (!name || !name[0] || depth > 4 || out.size() > 64)
		return;
	for (const char *o : out)
		if (!Q_strcmp(o, name))
			return;
	out.push_back(name);
	edict_t *pEdict = nullptr;
	while (!FNullEnt(pEdict = FIND_ENTITY_BY_TARGETNAME(pEdict, name)))
	{
		CBaseEntity *pEnt = CBaseEntity::Instance(pEdict);
		if (!pEnt)
			continue;
		if (FClassnameIs(pEnt->pev, "multi_manager"))
		{
			CMultiManager *mm = static_cast<CMultiManager *>(pEnt);
			for (int i = 0; i < mm->m_cTargets; i++)
				Reach(STRING(mm->m_iTargetName[i]), depth + 1, out);
		}
		else if (FClassnameIs(pEnt->pev, "trigger_relay") || FClassnameIs(pEnt->pev, "trigger_auto") || FClassnameIs(pEnt->pev, "multisource"))
			Reach(STRING(pEnt->pev->target), depth + 1, out);
	}
}

static void ReadSwitches()
{
	s_switches.clear();
	const char *classes[] = { "func_button", "func_rot_button", "trigger_once", "trigger_multiple", "func_breakable" };
	for (const char *cls : classes)
	{
		edict_t *pEdict = nullptr;
		while (!FNullEnt(pEdict = FIND_ENTITY_BY_CLASSNAME(pEdict, cls)))
		{
			CBaseEntity *pEnt = CBaseEntity::Instance(pEdict);
			if (!pEnt || FStringNull(pEnt->pev->target))
				continue;
			Switch sw;
			sw.ent = pEnt;
			bool trig = !Q_strncmp(cls, "trigger_", 8);
			sw.kind = trig ? SW_WALK : (FStrEq(cls, "func_breakable") || pEnt->pev->health > 0.0f) ? SW_SHOOT : SW_USE;
			sw.at = (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f;
			if (trig)
				sw.at.z = pEnt->pev->absmin.z;
			s_switches.push_back(sw);
		}
	}
}

static int AddStop(Mover &m, const Vector &origin, bool rest, bool trig)
{
	for (size_t i = 0; i < m.stops.size(); i++)
	{
		Stop &s = m.stops[i];
		if ((s.origin - origin).IsLengthLessThan(24.0f))
		{
			s.rest |= rest;
			s.trig |= trig;
			return int(i);
		}
	}
	Stop s;
	s.origin = origin;
	s.rest = rest;
	s.trig = trig;
	m.stops.push_back(s);
	m.jump.push_back(0);
	return int(m.stops.size()) - 1;
}

// A func_train: its path_corners, the ones it waits at its stops
static void ReadTrain(Mover &m, CFuncTrain *pTrain)
{
	entvars_t *cur = pTrain->m_pevCurrentTarget;
	if (!cur)
		return;
	Vector half = (pTrain->pev->mins + pTrain->pev->maxs) * 0.5f;
	std::vector<entvars_t *> seen;
	entvars_t *c = cur;
	bool started = !(pTrain->pev->spawnflags & SF_TRAIN_WAIT_RETRIGGER) && pTrain->pev->nextthink > 0.0f;
	while (c && seen.size() < 64)
	{
		if (std::find(seen.begin(), seen.end(), c) != seen.end())
		{
			m.loop = c == cur;
			break;
		}
		seen.push_back(c);
		bool trig = (c->spawnflags & SF_TRAIN_WAIT_RETRIGGER) != 0;
		CBaseEntity *pc = CBaseEntity::Instance(ENT(c));
		float wait = pc ? pc->GetDelay() : 0.0f;
		bool first = c == cur;
		// (where it starts: a stop if it waits there for a trigger, a named train waits there too)
		bool rest = trig || wait != 0.0f || (first && !started);
		Vector at = c->origin - half;
		int si = rest ? AddStop(m, at, true, trig || (first && !started)) : AddStop(m, at, false, false);	// (a corner it passes: kept for the order, not a stop)
		// (a corner with a speed: the train goes on from it at that)
		if (c->speed > 0.0f && m.stops[si].leave <= 0.0f)
			m.stops[si].leave = c->speed;
		edict_t *pNext = FStringNull(c->target) ? nullptr : FIND_ENTITY_BY_TARGETNAME(nullptr, STRING(c->target));
		entvars_t *n = FNullEnt(pNext) ? nullptr : VARS(pNext);
		// (a teleport to the next: no ride across it)
		if (n && (n->spawnflags & SF_CORNER_TELEPORT) && !m.jump.empty())
			m.jump.back() = 1;
		c = n;
	}
	if (pTrain->pev->speed > 0.0f)
		m.speed = pTrain->pev->speed;
}

// A track train: its path_tracks - dead ends and the ones that stop it - and where it stands now
static void ReadTrack(Mover &m, CFuncTrackTrain *pTrain)
{
	CPathTrack *start = pTrain->m_ppath;
	// (from the track it starts at: read as a round starts, before the train's put back, it's still at its far end -
	// ze_jurassicpark4's heli had no way to the pad the round after it flew)
	if (!FStringNull(pTrain->pev->target))
	{
		edict_t *pFirst = FIND_ENTITY_BY_TARGETNAME(nullptr, STRING(pTrain->pev->target));
		if (!FNullEnt(pFirst) && FClassnameIs(pFirst, "path_track"))
			start = static_cast<CPathTrack *>(CBaseEntity::Instance(pFirst));
	}
	m.speed = Q_max(50.0f, pTrain->m_speed);
	Vector up(0, 0, pTrain->m_height);
	if (!start)
		return;
	// (forward from where it is: the way it goes when started)
	std::vector<CPathTrack *> seen;
	CPathTrack *p = start;
	while (p && seen.size() < 128)
	{
		if (std::find(seen.begin(), seen.end(), p) != seen.end())
		{
			m.loop = p == start;
			break;
		}
		seen.push_back(p);
		bool end = !p->m_pnext;
		bool stops = (p->pev->spawnflags & SF_PATH_DISABLE_TRAIN) != 0;
		bool first = p == start;
		int si = AddStop(m, p->pev->origin + up, end || stops || first, end || stops || first);
		// (a path_track with a speed: the train goes on from it at that - a car called to race off)
		if (p->pev->speed > 0.0f && m.stops[si].leave <= 0.0f)
			m.stops[si].leave = p->pev->speed;
		if (p->pev->speed > 0.0f && p->pev->speed <= 30.0f && p->m_pnext)
			m.stops[si].crawl = true;
		p = p->m_pnext;
	}
}

static void ReadPlat(Mover &m, CFuncPlat *pPlat)
{
	m.speed = Q_max(50.0f, pPlat->pev->speed);
	AddStop(m, pPlat->m_vecPosition1, true, false);	// top
	AddStop(m, pPlat->m_vecPosition2, true, false);	// bottom
	m.loop = true;
}

// The surface to stand on at a point of it: down from its top, the first with a player's height of
// room over it (under a car's roof, its floor)
static float FloorAt(CBaseEntity *pEnt, float x, float y)
{
	Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
	float z = hi.z + 2.0f;
	for (int n = 0; n < 4 && z > lo.z; n++)
	{
		TraceResult tr;
		TRACE_MODEL(Vector(x, y, z), Vector(x, y, lo.z - 2.0f), point_hull, pEnt->edict(), &tr);
		if (tr.flFraction >= 1.0f || tr.fStartSolid)
			break;
		float hz = tr.vecEndPos.z;
		TraceResult up;
		TRACE_MODEL(Vector(x, y, hz + 1.0f), Vector(x, y, hz + 73.0f), point_hull, pEnt->edict(), &up);
		if (up.flFraction >= 1.0f && !up.fStartSolid)
			return hz;
		float zz = hz - 1.0f;
		int k = 0;
		for (; k < 64 && zz > lo.z; k++, zz -= 2.0f)
		{
			TraceResult in;
			TRACE_MODEL(Vector(x, y, zz), Vector(x, y, zz - 0.5f), point_hull, pEnt->edict(), &in);
			if (!in.fStartSolid)
				break;
		}
		if (k >= 64)
			break;
		z = zz;
	}
	return hi.z;
}

// A spot on a mover, where it is now (turned with it)
static Vector OnMoverAt(CBaseEntity *pEnt, const Vector &local)
{
	float yaw = pEnt->pev->angles.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	return pEnt->pev->origin + Vector(local.x * c - local.y * s, local.x * s + local.y * c, local.z);
}

// The cabin of a mover that crawls by a pad (ze_jurassicpark4's heli, which never stops): the lowest floor along its
// middle with room for a crouched player over it, and where its middle is. Read along its length as the map made it
static void ReadCabin(Mover &m, CBaseEntity *pEnt)
{
	bool crawls = false;
	for (const Stop &s : m.stops)
		crawls = crawls || s.crawl;
	if (!crawls)
		return;
	Vector o = pEnt->pev->origin, lo = o + m.mins, hi = o + m.maxs;
	bool alongX = m.maxs.x - m.mins.x >= m.maxs.y - m.mins.y;
	float len = alongX ? hi.x - lo.x : hi.y - lo.y;
	float best = 1.0e9f, sum = 0.0f;
	int n = 0;
	for (float t = 12.0f; t < len - 12.0f; t += 16.0f)
	{
		Vector w = OnMoverAt(pEnt, Vector(alongX ? m.mins.x + t : (m.mins.x + m.maxs.x) * 0.5f, alongX ? (m.mins.y + m.maxs.y) * 0.5f : m.mins.y + t, 0.0f));
		float x = w.x, y = w.y;
		// (a crouched player's middle, up from its underside: in its open air, the model's floor under it)
		for (float z = lo.z + 19.0f; z < hi.z - 40.0f; z += 4.0f)
		{
			TraceResult in;
			TRACE_MODEL(Vector(x, y, z), Vector(x, y, z + 0.5f), head_hull, pEnt->edict(), &in);
			if (in.fStartSolid || in.fAllSolid)
				continue;
			TraceResult dn;
			TRACE_MODEL(Vector(x, y, z), Vector(x, y, z - 8.0f), head_hull, pEnt->edict(), &dn);
			if (dn.flFraction >= 1.0f)
				continue;	// (below it)
			TraceResult up;
			TRACE_MODEL(Vector(x, y, z), Vector(x, y, hi.z + 40.0f), head_hull, pEnt->edict(), &up);
			if (up.flFraction >= 1.0f)
				break;	// (on its roof: no cabin here)
			float fl = dn.vecEndPos.z - 18.0f - o.z;
			if (fl < best - 12.0f)
			{
				best = fl;
				sum = 0.0f;
				n = 0;
			}
			if (Q_fabs(fl - best) <= 12.0f)
			{
				sum += t;
				n++;
			}
			break;
		}
	}
	if (n < 3)
		return;
	float at = sum / float(n);
	m.cabin = true;
	m.cabinAt = Vector(alongX ? m.mins.x + at : (m.mins.x + m.maxs.x) * 0.5f, alongX ? (m.mins.y + m.maxs.y) * 0.5f : m.mins.y + at, best);
	m.cabinHalf = Q_max(24.0f, float(n) * 8.0f - 24.0f);
	// (the doors: the stretch of it a crouched player gets in from the side through - only read for one lying along x)
	m.doorX = m.cabinAt.x;
	if (alongX)
	{
		float run0 = 0.0f, bestRun = 0.0f, last = -1.0e9f;
		for (float x = m.cabinAt.x - m.cabinHalf - 40.0f; x <= m.cabinAt.x + m.cabinHalf + 40.0f; x += 8.0f)
		{
			bool open = true;
			for (int side = -1; side <= 1 && open; side += 2)
			{
				TraceResult tr;
				Vector a = OnMoverAt(pEnt, Vector(x, m.cabinAt.y, best + 18.0f + 14.0f)), b2 = OnMoverAt(pEnt, Vector(x, side > 0 ? m.maxs.y + 40.0f : m.mins.y - 40.0f, best + 18.0f + 14.0f));
				TRACE_MODEL(a, b2, head_hull, pEnt->edict(), &tr);
				open = !tr.fStartSolid && tr.flFraction >= 1.0f;
			}
			if (!open)
				continue;
			if (x - last > 9.0f)
				run0 = x;
			last = x;
			if (x - run0 >= bestRun)
			{
				bestRun = x - run0;
				m.doorX = (x + run0) * 0.5f;
			}
		}
	}
	m.floors.push_back(best);
	std::sort(m.floors.begin(), m.floors.end());
	CONSOLE_ECHO("ls_ride: '%s' doors at %.0f, cabin half %.0f\n", m.name, m.doorX, m.cabinHalf);
	CONSOLE_ECHO("ls_ride: '%s' has a cabin at %.0f %.0f %.0f, got into where it crawls by\n", m.name, m.cabinAt.x, m.cabinAt.y, m.cabinAt.z);
}

// A pad a mover crawls by: the floor under and round it, up to a couple of jumps below its cabin
static void FindPad(Mover &m, Stop &s)
{
	s.board.clear();
	s.boardAt.clear();
	s.floor = m.cabinAt.z;
	float top = s.origin.z + s.floor;
	std::vector<std::pair<float, int>> got;
	for (size_t i = 0; i < s_areas.size(); i++)
	{
		if (s_ghostOf[i] >= 0)
			continue;
		Vector close;
		s_areas[i]->GetClosestPointOnArea(&s.origin, &close);
		float gap = float((close - s.origin).Make2D().Length());
		float dz = top - close.z;
		if (gap > 250.0f || dz > 100.0f || dz < -40.0f)
			continue;
		const Extent *e = s_areas[i]->GetExtent();
		got.push_back({ gap - 0.2f * Q_min(1000.0f, Q_max(e->hi.x - e->lo.x, e->hi.y - e->lo.y)), int(i) });
	}
	std::sort(got.begin(), got.end());
	for (size_t k = 0; k < got.size() && k < 3; k++)
	{
		// (beside it, clear of its sides, on the side that has floor)
		Vector bestAt = s.origin;
		float bestD = 1.0e9f;
		for (int a = 0; a < 8; a++)
		{
			float r = a * float(M_PI / 4.0);
			Vector want = s.origin + Vector(cosf(r), sinf(r), 0.0f) * 230.0f, close;
			s_areas[got[k].second]->GetClosestPointOnArea(&want, &close);
			float d = float((close - want).Make2D().Length());
			if (d < bestD)
			{
				bestD = d;
				bestAt = close;
			}
		}
		s.board.push_back(got[k].second);
		s.boardAt.push_back(bestAt);
	}
}

// The areas beside a stop: where you step on from (and off to)
static void FindBoarding(Mover &m, Stop &s)
{
	if (s.crawl && m.cabin)
	{
		FindPad(m, s);
		return;
	}
	s.board.clear();
	s.boardAt.clear();
	Vector lo, hi;
	BoxAt(m, s.origin, &lo, &hi);
	// (each floor in turn, from the lowest: the one most areas fit)
	std::vector<std::pair<float, int>> cand;
	float bestFloor = m.floors.empty() ? m.maxs.z : m.floors[0];
	s.nearGap = -1.0f;
	for (float fl : m.floors)
	{
	float top = s.origin.z + fl;
	Vector mid = (lo + hi) * 0.5f;
	mid.z = top;
	std::vector<std::pair<float, int>> got;
	for (size_t i = 0; i < s_areas.size(); i++)
	{
		CNavArea *a = s_areas[i];
		if (s_ghostOf[i] >= 0)
			continue;
		const Extent *e = a->GetExtent();
		// (2D gap between the area and the mover's box)
		float gx = Q_max(0.0f, Q_max(lo.x - e->hi.x, e->lo.x - hi.x));
		float gy = Q_max(0.0f, Q_max(lo.y - e->hi.y, e->lo.y - hi.y));
		float gap = sqrtf(gx * gx + gy * gy);
		if (gap > 56.0f)
			continue;
		Vector close;
		a->GetClosestPointOnArea(&mid, &close);
		// (under it: where it goes, not beside it)
		Vector c2 = *a->GetCenter();
		if (c2.x > lo.x + 8.0f && c2.x < hi.x - 8.0f && c2.y > lo.y + 8.0f && c2.y < hi.y - 8.0f)
			continue;
		float dz = top - close.z;	// up onto it (+) or down onto it (-)
		if (s.nearGap < 0.0f || gap + Q_fabs(dz) < s.nearGap + Q_fabs(s.nearDz))
		{
			s.nearGap = gap;
			s.nearDz = dz;
		}
		if (dz > 44.0f || dz < -90.0f)
			continue;
		// (a ferry: not through the wall it runs along - ze_dustwood_lb's humans stood in the next room, by its far end)
		if (m.kind == K_TRAIN && m.loop && m.stops.size() == 2)
		{
			Vector onIt, edge(0, 0, top);
			edge.x = clamp(float(close.x), float(lo.x) + 8.0f, float(hi.x) - 8.0f);
			edge.y = clamp(float(close.y), float(lo.y) + 8.0f, float(hi.y) - 8.0f);
			onIt = edge + Vector(0, 0, 48.0f);
			TraceResult tr;
			UTIL_TraceLine(close + Vector(0, 0, 48.0f), onIt, ignore_monsters, nullptr, &tr);
			if (tr.fStartSolid || (tr.flFraction < 1.0f && (FNullEnt(tr.pHit) || tr.pHit == INDEXENT(0))))
				continue;
		}
		got.push_back({ gap + Q_fabs(dz) * 0.5f, int(i) });
	}
	if (got.size() > cand.size())
	{
		cand = got;
		bestFloor = fl;
	}
	}
	s.floor = bestFloor;
	std::sort(cand.begin(), cand.end());
	Vector mid = (lo + hi) * 0.5f;
	mid.z = s.origin.z + bestFloor;
	for (size_t k = 0; k < cand.size() && k < 3; k++)
	{
		s.board.push_back(cand[k].second);
		Vector close;
		s_areas[cand[k].second]->GetClosestPointOnArea(&mid, &close);
		s.boardAt.push_back(close);
	}
}

static void Link2(int mi, int from, int to)
{
	Mover &m = s_movers[mi];
	const Stop &a = m.stops[from], &b = m.stops[to];
	if (a.board.empty() || b.board.empty())
		return;
	// (the ride's length along its stops, at its speed)
	// (each leg at the speed it's run at: the mover's own, or what a corner on the way set)
	float secs = 0.0f;
	int n = int(m.stops.size());
	float v = m.speed;
	for (int i = from; i != to; i = (i + 1) % n)
	{
		if (m.stops[i].leave > 0.0f)
			v = m.stops[i].leave;
		secs += (m.stops[(i + 1) % n].origin - m.stops[i].origin).Length() / Q_max(20.0f, v);
	}
	if (from > to && !m.loop && m.kind != K_PLAT)
		return;
	for (int fa : a.board)
		for (int ta : b.board)
		{
			if (fa == ta)
				continue;
			CNavArea *pFrom = s_areas[fa], *pTo = s_areas[ta];
			Link l;
			l.mover = mi;
			l.from = from;
			l.to = to;
			l.aFrom = fa;
			l.aTo = ta;
			// (a ride costs its time as a run would, and a little for the getting on and off)
			l.cost = 150.0f + secs * 250.0f;
			Vector d = *pTo->GetCenter() - *pFrom->GetCenter();
			NavDirType dir = Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH);
			if (!pFrom->IsConnected(pTo, NUM_DIRECTIONS))
				pFrom->ConnectTo(pTo, dir);
			s_linkFrom[fa].push_back(int(s_links.size()));
			s_links.push_back(l);
		}
}

static void BuildLinks()
{
	s_links.clear();
	s_linkFrom.assign(s_areas.size(), std::vector<int>());
	for (size_t mi = 0; mi < s_movers.size(); mi++)
	{
		Mover &m = s_movers[mi];
		if (m.kind == K_VEHICLE)
			continue;
		// (every stop: one it only passes is got on as it goes - an escape's heli, a cloud turning back - though
		// no ride link runs from it)
		for (Stop &s : m.stops)
			FindBoarding(m, s);
		// (from each stop it rests at to the next it rests at)
		int n = int(m.stops.size());
		std::vector<int> rests;
		for (int i = 0; i < n; i++)
			if (m.stops[i].rest)
				rests.push_back(i);
		// (a ferry: a slow platform going to and fro over a gap, never waiting - ze_dustwood_lb's two over its pit)
		if (rests.size() < 2 && m.kind == K_TRAIN && m.loop && n == 2 && m.speed <= 120.0f && !m.stops[0].board.empty() && !m.stops[1].board.empty())
		{
			Vector leg = m.stops[1].origin - m.stops[0].origin;
			if (Q_fabs(leg.z) < 8.0f && leg.IsLengthGreaterThan(250.0f) && leg.IsLengthLessThan(1200.0f))
			{
				m.ferry = true;
				rests.clear();
				rests.push_back(0);
				rests.push_back(1);
			}
		}
		for (size_t k = 0; k < rests.size(); k++)
		{
			int from = rests[k];
			int to = k + 1 < rests.size() ? rests[k + 1] : (m.loop ? rests[0] : -1);
			if (to < 0 || to == from)
				continue;
			// (a teleport on the way: no ride)
			bool tele = false;
			for (int i = from; i != to; i = (i + 1) % n)
				tele |= m.jump[i] != 0;
			if (tele)
				continue;
			Link2(int(mi), from, to);
			if (m.kind == K_PLAT)
				Link2(int(mi), to, from);
		}
	}
}

static void Build()
{
	s_ready = false;
	s_areas.clear();
	for (auto area : TheNavAreaList)
		s_areas.push_back(area);
	std::sort(s_areas.begin(), s_areas.end(), [](const CNavArea *a, const CNavArea *b) { return a->GetID() < b->GetID(); });
	s_ghostOf.assign(s_areas.size(), -1);
	s_movers.clear();
	s_moversGen++;
	ReadSwitches();
	const char *classes[] = { "func_train", "func_tracktrain", "func_plat", "func_platrot", "func_vehicle", "func_door" };
	for (const char *cls : classes)
	{
		edict_t *pEdict = nullptr;
		while (!FNullEnt(pEdict = FIND_ENTITY_BY_CLASSNAME(pEdict, cls)))
		{
			CBaseEntity *pEnt = CBaseEntity::Instance(pEdict);
			if (!pEnt || pEnt->pev->solid != SOLID_BSP)
				continue;
			Vector size = pEnt->pev->maxs - pEnt->pev->mins;
			// (a func_door that's a lift: a thin floor a button sends up or down - jailbreak_b2's elevator is two of them,
			// elev1 and elev11, sent 424 down by a multi_manager. Not a door: flat, wide, named, moving mostly up or down; one
			// lift per place, the twin skipped)
			if (FStrEq(cls, "func_door"))
			{
				CBaseToggle *pT = static_cast<CBaseToggle *>(pEnt);
				Vector move = pT->m_vecPosition2 - pT->m_vecPosition1;
				if (FStringNull(pEnt->pev->targetname) || size.z > 24.0f || size.x < 64.0f || size.y < 64.0f
					|| Q_fabs(move.z) < 64.0f || move.Make2D().Length() > Q_fabs(move.z) * 0.25f)
					continue;
				bool twin = false;
				Vector c = (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f;
				for (const Mover &o : s_movers)
				{
					CBaseEntity *oe = o.ent;
					if (o.kind == K_PLAT && oe && ((oe->pev->absmin + oe->pev->absmax) * 0.5f - c).Make2D().IsLengthLessThan(32.0f))
						twin = true;
				}
				if (twin)
					continue;
			}
			// (a floor to stand on: not a thin pole or a wall - a vehicle is driven, a motorbike's narrow)
			bool veh = FStrEq(cls, "func_vehicle");
			if (size.x < (veh ? 16.0f : 40.0f) || size.y < (veh ? 16.0f : 40.0f))
				continue;
			Mover m;
			m.ent = pEnt;
			m.mins = pEnt->pev->mins;
			m.maxs = pEnt->pev->maxs;
			ReadFloors(m, pEnt);
			Q_strlcpy(m.name, FStringNull(pEnt->pev->targetname) ? "" : STRING(pEnt->pev->targetname));
			if (FStrEq(cls, "func_train"))
			{
				m.kind = K_TRAIN;
				ReadTrain(m, static_cast<CFuncTrain *>(pEnt));
			}
			else if (FStrEq(cls, "func_tracktrain"))
			{
				m.kind = K_TRACK;
				ReadTrack(m, static_cast<CFuncTrackTrain *>(pEnt));
				ReadCabin(m, pEnt);
			}
			else if (FStrEq(cls, "func_vehicle"))
				m.kind = K_VEHICLE;
			else if (FStrEq(cls, "func_door"))
			{
				// (its two places, as a plat's: m_vecPosition1/2 are the toggle's own)
				CBaseToggle *pT = static_cast<CBaseToggle *>(pEnt);
				m.kind = K_PLAT;
				m.speed = Q_max(50.0f, pEnt->pev->speed);
				AddStop(m, pT->m_vecPosition1, true, false);
				AddStop(m, pT->m_vecPosition2, true, false);
				m.loop = true;
			}
			else
			{
				m.kind = K_PLAT;
				ReadPlat(m, static_cast<CFuncPlat *>(pEnt));
			}
			// (one that never stops anywhere it was read: where it stands now is one)
			bool anyRest = false;
			for (const Stop &s : m.stops)
				anyRest |= s.rest;
			if (!anyRest && m.kind != K_VEHICLE)
				AddStop(m, pEnt->pev->origin, true, false);
			m.lastOrigin = pEnt->pev->origin;
			// starters: switches whose chain reaches its name
			if (m.name[0])
				for (size_t si = 0; si < s_switches.size(); si++)
				{
					CBaseEntity *pSw = s_switches[si].ent;
					if (!pSw)
						continue;
					std::vector<const char *> names;
					Reach(STRING(pSw->pev->target), 0, names);
					for (const char *n : names)
						if (!Q_strcmp(n, m.name))
						{
							m.starters.push_back(int(si));
							break;
						}
				}
			int mi = int(s_movers.size());
			// ghost areas: nav learned on top of it where it stood
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
			for (size_t i = 0; i < s_areas.size(); i++)
			{
				const Vector *c = s_areas[i]->GetCenter();
				bool onFloor = false;
				for (float fl : m.floors)
					onFloor |= Q_fabs(c->z - (pEnt->pev->origin.z + fl)) < 20.0f;
				if (c->x > lo.x && c->x < hi.x && c->y > lo.y && c->y < hi.y && onFloor)
				{
					s_ghostOf[i] = mi;
					m.ghost.push_back(int(i));
				}
			}
			s_movers.push_back(m);
		}
	}
	ReadGuns();
	BuildLinks();
	s_ready = true;
	int stops = 0, rests = 0, boards = 0;
	for (const Mover &m : s_movers)
		for (const Stop &s : m.stops)
		{
			stops++;
			rests += s.rest ? 1 : 0;
			boards += s.rest && !s.board.empty() ? 1 : 0;
		}
	CONSOLE_ECHO("ls_ride: %d movers, %d stops (%d rest, %d with a way on), %d ride links, %d switches, %d mounted guns\n", int(s_movers.size()), stops, rests, boards,
		int(s_links.size()), int(s_switches.size()), int(s_guns.size()));
}

bool Ready()
{
	if (TheNavAreaList.empty())
		return false;
	const char *map = STRING(gpGlobals->mapname);
	float roundAt = CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
	if (Q_strcmp(s_map, map) || s_navFor != g_lsNavLoads || roundAt != s_roundFor)
	{
		bool sameMap = !Q_strcmp(s_map, map) && s_navFor == g_lsNavLoads;
		// (a new round: movers are back where they started, their entities the same - stops seen
		// standing still are kept)
		std::vector<std::vector<Vector>> seen;
		if (sameMap)
			for (const Mover &m : s_movers)
			{
				seen.push_back(std::vector<Vector>());
				for (const Stop &s : m.stops)
					if (s.seen)
						seen.back().push_back(s.origin);
			}
		Q_strlcpy(s_map, map);
		s_navFor = g_lsNavLoads;
		s_roundFor = roundAt;
		Build();
		if (sameMap && seen.size() == s_movers.size())
		{
			for (size_t i = 0; i < s_movers.size(); i++)
				for (const Vector &v : seen[i])
				{
					AddStop(s_movers[i], v, true, false);
					for (Stop &s : s_movers[i].stops)
						if ((s.origin - v).IsLengthLessThan(24.0f))
							s.seen = true;
				}
			BuildLinks();
		}
	}
	if (s_rebuildAt > 0.0f && gpGlobals->time >= s_rebuildAt)
	{
		s_rebuildAt = -1.0f;
		BuildLinks();
	}
	return s_ready;
}

// The mover is at that stop now, standing still (or near enough to step on)
static bool AtStop(const Mover &m, int stop, float slack = 20.0f)
{
	CBaseEntity *p = m.ent;
	if (!p || stop < 0 || stop >= int(m.stops.size()))
		return false;
	return (p->pev->origin - m.stops[stop].origin).IsLengthLessThan(slack) && p->pev->velocity.IsLengthLessThan(8.0f) && p->pev->avelocity.IsLengthLessThan(1.0f);
}

} // namespace LsRide

using namespace LsRide;

// ---- path costs ---------------------------------------------------------------------------------------

bool LsRideCosts()
{
	return LsRideOn() && (s_ready && s_navFor == g_lsNavLoads);
}

static int LinkOf(const CNavArea *area, const CNavArea *fromArea)
{
	int ia = Index(fromArea), ib = Index(area);
	if (ia < 0 || ib < 0 || ia >= int(s_linkFrom.size()))
		return -1;
	for (int k : s_linkFrom[ia])
		if (s_links[k].aTo == ib)
			return k;
	return -1;
}

// (a link a train rides, not a ferry or a lift)
bool LsRideTrainLink(const CNavArea *area, const CNavArea *fromArea)
{
	int k = LsRideOn() ? LinkOf(area, fromArea) : -1;
	if (k < 0)
		return false;
	const Mover &m = s_movers[s_links[k].mover];
	return (m.kind == K_TRAIN || m.kind == K_TRACK) && !m.ferry;
}

bool LsRideLink(const CNavArea *area, const CNavArea *fromArea)
{
	return fromArea && LinkOf(area, fromArea) >= 0;
}

// (Death Race's course build: the ride links as they stand now, as a number that changes when they do - 0 with none read yet.
// A course built before the rides were read has no way down jailbreak_b2's lift; it's built again once they are)
unsigned int LsRideLinkSig()
{
	if (!LsRideOn() || !Ready() || s_links.empty())
		return 0;
	unsigned int h = 2166136261u;
	for (const Link &l : s_links)
	{
		h = (h ^ unsigned(l.aFrom)) * 16777619u;
		h = (h ^ unsigned(l.aTo)) * 16777619u;
	}
	return h ? h : 1;
}

// (Death Race's course build: each ride link's areas, where it's boarded, the mover's box at the stop it's boarded at (z: the
// floor stood on), its middle there, and how far it goes to the stop it's left at)
int LsRideLinkGeom(std::vector<std::pair<CNavArea *, CNavArea *>> *pairs, std::vector<Vector> *geom)
{
	pairs->clear();
	geom->clear();
	if (!LsRideOn() || !Ready())
		return 0;
	for (const Link &l : s_links)
	{
		const Mover &m = s_movers[l.mover];
		const Stop &s = m.stops[l.from];
		Vector lo, hi, at = s.boardAt.empty() ? s.origin : s.boardAt[0];
		for (size_t j = 0; j < s.board.size() && j < s.boardAt.size(); j++)
			if (s.board[j] == l.aFrom)
				at = s.boardAt[j];
		BoxAt(m, s.origin, &lo, &hi);
		lo.z = hi.z = s.origin.z + s.floor;
		Vector mid = (lo + hi) * 0.5f;
		pairs->push_back(std::make_pair(s_areas[l.aFrom], s_areas[l.aTo]));
		geom->push_back(at);
		geom->push_back(lo);
		geom->push_back(hi);
		geom->push_back(mid);
		geom->push_back(m.stops[l.to].origin - s.origin);
	}
	return int(pairs->size());
}

struct RBot;
static float LinkCost(CCSBot *bot, int k);

// -1 no way: a ride on something gone, or a floor that's a mover now elsewhere
float LsRideCost(CCSBot *bot, const CNavArea *area, const CNavArea *fromArea, float dist)
{
	int i = Index(area);
	if (i < 0)
		return dist;
	// (nav learned on top of a mover: there only while it is)
	if (s_ghostOf[i] >= 0)
	{
		const Mover &m = s_movers[s_ghostOf[i]];
		CBaseEntity *p = m.ent;
		const Vector *c = area->GetCenter();
		bool onFloor = false;
		if (p)
			for (float fl : m.floors)
				onFloor |= Q_fabs(c->z - (p->pev->origin.z + fl)) < 24.0f;
		if (!p || c->x < p->pev->absmin.x || c->x > p->pev->absmax.x || c->y < p->pev->absmin.y || c->y > p->pev->absmax.y || !onFloor)
			return -1.0f;
	}
	if (fromArea)
	{
		int k = LinkOf(area, fromArea);
		if (k >= 0)
			return LinkCost(bot, k);
	}
	return dist;
}

// ---- each bot -----------------------------------------------------------------------------------------

static float s_rideAwayUntil[MAX_CLIENTS + 1];
enum { P_NONE, P_WAIT, P_BOARD, P_RIDE, P_EXIT, P_PRESS, P_GETIN, P_DRIVE, P_GETOUT, P_GUNTO, P_GUN, P_PASSTO, P_PASS };
static const char *const s_phaseName[] = { "none", "waiting", "boarding", "riding", "getting off", "pressing", "getting in", "driving", "getting out", "to a gun", "on a gun", "to a ride along", "riding along" };
enum { VM_NONE, VM_RAM, VM_FLEE, VM_CHASE, VM_ESCAPE };
static const char *const s_vmName[] = { "", "ram", "flee", "chase", "escape" };

struct RBot
{
	int gen = -1;				// (the read of the movers its indexes are for: s_moversGen)
	int phase = P_NONE;
	int mover = -1;
	int link = -1;				// the ride it's taking (-1 a joyride or one it found itself on)
	int from = -1, to = -1;		// stops
	float since = 0.0f;			// in this phase since
	float startedAt = 0.0f;		// the ride
	Vector boardFrom;			// where it waits
	Vector spot;				// the point it's moving to now (command level)
	bool move = false, jump = false, use = false, walk = false;
	bool duck = false;			// (a ride a player only fits on crouched - a heli's low cabin)
	bool airDuck = false;		// (tucked in the air over a sill)
	float hopAt = -10.0f;
	float duckCheckAt = 0.0f;
	Vector offset;				// where it stands on the mover (from the middle)
	float spotTol = 14.0f;		// (how far off that spot it lets itself stand: Death Race's clear column through a lift's death crates is tighter)
	Vector useAt;				// a switch it's pressing from here
	int press = -1;				// ...which
	bool helper = false;		// pressing it for the riders, not riding
	LiveEnt pressDoor;	// ...the door it opens, shut across the way on (none: the ride's starter)
	float gateCheckAt = 0.0f;
	char lastHit[32] = "";		// (ls_ride: what the way on ran into last)
	float lastOn = -1.0f;		// last stood on it
	float rodeDist = 0.0f;		// how far it's been carried this ride
	Vector lastAt;
	float fromZ = 0.0f;
	float noJoyUntil = 0.0f;
	float noDriveUntil = 0.0f;
	bool joy = false;
	bool stay = false;			// stays on (an escape: the ride is the goal)
	int life = -1;
	float badUntil[8] = {};		// per link slot (hashed): failed lately, costs more
	int badLink[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
	Vector exitAt;
	int exitArea = -1;
	// driving
	std::vector<Vector> route;	// the way to the goal (path positions)
	int routeAt = 0;
	Vector driveGoal;
	bool driveStay = false;		// a mode's drive: never gets out
	bool haveGoal = false;
	float planAt = -1.0f;
	float slowSince = -1.0f;	// barely moving, on the gas
	float reverseUntil = 0.0f;
	float reverseSteer = 0.0f;
	Vector progressAt;			// where it was when last checked for going nowhere
	float progressCheck = 0.0f;
	int stuckTimes = 0;			// backed out of going nowhere, without getting anywhere since
	Vector stuckAt;
	float noKartUntil = 0.0f;	// gave up on a vehicle that wouldn't go: on foot till then
	bool hung = false;			// the drive's vehicle won't move either way (hung on a seam or a lip): out
	float stuckRoam = 0.0f;
	float trafficSince = -1.0f;	// queued behind a stopped vehicle with no room round it, since
	int jamTimes = 0;			// went nowhere with another vehicle against it (traffic, not a wall): counted apart		// the furthest it has got from stuckAt since (gas or backing): a hung one never gets anywhere
	float goalBest = 1.0e9f;	// the nearest the drive has got to its goal, and when (no closer in 12 s: out)
	float goalBestAt = 0.0f;
	float riderWaitSince = -1.0f;	// stopped for teammates hopping on since then (6 s at most)
	int nearPoint = -1;			// the route point it's closing on, and the nearest it's been to it
	float nearDist = 0.0f;
	float nearSince = 0.0f;
	float driveUntil = 0.0f;	// a joyride's end
	float useNext = 0.0f;
	Vector lastVehAt;
	float skill = 0.5f;
	float traceAt = 0.0f;
	float lastErr = 0.0f;
	bool air = false;			// in the air off a jump (this drive)
	float lipAt = -10.0f;		// last saw a jump's lip ahead
	float edgeAt = -10.0f;		// last felt an open edge close beside the way ahead
	float jumpWaitSince = -1.0f;	// waiting at a jump's top for its landing to clear since
	float jumpPatience = 7.0f;	// ...how long it waits at most
	float landedAt = -10.0f;	// came down off a jump (no backing up for a moment: into the next one's landing)
	float jumpNerve = 1.0f;		// (this drive: how much it lifts before a jump's lip - 1 not at all)
	// vehicle fights (bot_ls_vcombat)
	int backTo = -1;			// the vehicle it got out of to fight, to get back in after
	float backUntil = 0.0f;
	int vmode = VM_NONE;		// what the drive is for now: a ram, getting away, a chase
	float vmodeUntil = 0.0f;
	int target = 0;				// (a ram, a chase: who)
	float vcheckAt = 0.0f;
	float footCheckAt = 0.0f;
	float hurtAt = -10.0f;		// last lost health
	float lastHp = 100.0f;
	float noRamUntil = 0.0f;
	float ramStartHp = 0.0f;	// (the target's health when the ram began)
	float noFightDriveUntil = 0.0f;
	// a mounted gun
	int gun = -1;
	float gunSeenAt = 0.0f;		// last had someone in its arc
	float noGunUntil = 0.0f;
	// (each gun, this bot: not again for a while after giving up on it; not at all this map after two times it
	// couldn't get there - de_crazytank's tower guns, tried and given up eleven times in twelve)
	float gunNoUntil[16] = {};
	unsigned char gunMissed[16] = {};
	int gunMemFor = -1;
	float gunUseAt = 0.0f;
	bool gunFire = false;		// (this command: the trigger)
	float gunBurstUntil = 0.0f;
	bool ramDirect = false;		// (a ram straight at them, or along the drive's way)
	float ramPlanAt = 0.0f;
	float snapAt = 0.0f;		// (getting on: when it last hopped up onto it)
	float climbUntil = 0.0f;	// (getting on or in: a running crouch-jump at its seat or floor till then - keys, as a person climbs on)
	float highSince = -1.0f;	// (getting in: over the controls but standing on the body, too high for them, since)
	float passOffX = 0.0f, passOffY = 0.0f;	// a rider's spot on a teammate's vehicle (its own frame)
	float passStillSince = -1.0f;
	float noPassUntil = 0.0f;
	// (2.0.1: a command a frame at the wheel - the keys between the full looks from the last one's decisions)
	bool cacheOk = false;
	float cmdFullAt = -10.0f;
	int cLock = 0;
	float cPace = 0.0f, cMargin = 120.0f;
	bool cRev = false, cAir = false;
	float prevSpeed = 0.0f;		// (the vehicle's speed at the last command: a hit is a sudden loss of most of it)
	float collAt = -10.0f;
	float pinnedSince = -1.0f;	// (nose against something, on the gas and not moving, since)
	float yieldUntil = 0.0f;	// (giving way out of a pile till then)
	// (tests: the last full look's traffic state, for the pack-jam log)
	float dbgBehind = 0.0f, dbgTeam = 0.0f, dbgPace = 0.0f;
	bool dbgQueued = false, dbgStillBlock = false, dbgLine = false;
	float dbgAt = 0.0f;
	float backAskAt = -10.0f;
	float gasStillSince = -1.0f;	// (on the gas at a standstill since then)	// (wanting to back up with a kart right behind it: the one behind backs first)
	float driveStillSince = -1.0f;
	// (2.0.1: getting into a kart's seat by a planned hop - from where, how fast, which way; flown over the game's hulls first)
	int hopState = 0;			// 0 none, 1 to the run-up, 2 the run-in, 3 in the air, 4 down
	Vector hopO, hopS;			// takeoff, run-up start
	Vector2D hopDir;			// the way it hops (toward the seat)
	float hopV = 0.0f;			// its speed at the takeoff
	float hopSince = 0.0f, hopJumpAt = 0.0f, hopPlanAt = 0.0f;
	unsigned int hopBad = 0;	// (directions round the seat that didn't work for this kart: a bit each of 16)
	int hopFor = -1;			// (the kart they're for)
	int hopK = 0;				// (the plan's way round the seat)
};
static RBot s_bot[MAX_CLIENTS + 1];
// (a bot's ride state from another read of the movers: nothing)
static RBot &Fresh(int i)
{
	RBot &b = s_bot[i];
	if (b.gen != s_moversGen)
	{
		b.phase = P_NONE;
		b.mover = b.link = b.from = b.to = b.press = b.gun = -1;
		b.helper = false;
		b.gen = s_moversGen;
	}
	return b;
}
static char s_pathDump[32] = "";
static float s_pathDumpAt = 0.0f;

static float LinkCost(CCSBot *bot, int k)
{
	const Link &l = s_links[k];
	const Mover &m = s_movers[l.mover];
	if (!Alive(m))
		return -1.0f;
	float cost = l.cost;
	// (the wait: there now, still - none; one waiting for a trigger nothing we know sets off - long)
	if (!AtStop(m, l.from, 32.0f))
		cost += 300.0f;
	const Stop &s = m.stops[l.from];
	if (s.trig && m.starters.empty())
		cost += 1500.0f;
	int me = bot ? bot->entindex() : 0;
	if (me >= 1 && me <= MAX_CLIENTS)
		for (int j = 0; j < 8; j++)
			if (s_bot[me].badLink[j] == k && gpGlobals->time < s_bot[me].badUntil[j])
				cost += 4000.0f;
	return cost;
}

static void MarkBad(int me, int k)
{
	if (k < 0)
		return;
	RBot &b = s_bot[me];
	int j = k % 8;
	b.badLink[j] = k;
	b.badUntil[j] = gpGlobals->time + 60.0f;
}

static void SetPhase(CCSBot *me, RBot &b, int phase, const char *why)
{
	if (b.phase == phase)
		return;
	if (phase == P_NONE && b.mover >= 0 && b.mover < int(s_movers.size()))
	{
		Mover &m = s_movers[b.mover];
		if (b.phase == P_RIDE)
			m.riders = Q_max(0, m.riders - 1);
		else if (b.phase != P_NONE)
			m.heading = Q_max(0, m.heading - 1);
	}
	else if (b.phase == P_NONE && phase != P_NONE && b.mover >= 0)
		s_movers[b.mover].heading++;
	if (phase == P_RIDE && b.mover >= 0)
	{
		Mover &m = s_movers[b.mover];
		m.heading = Q_max(0, m.heading - 1);
		m.riders++;
	}
	else if (b.phase == P_RIDE && phase != P_NONE && b.mover >= 0)
	{
		Mover &m = s_movers[b.mover];
		m.riders = Q_max(0, m.riders - 1);
		m.heading++;
	}
	b.phase = phase;
	b.since = gpGlobals->time;
	b.move = b.jump = b.use = b.duck = false;
	if (phase == P_NONE)
	{
		if (b.gun >= 0 && b.gun < int(s_guns.size()) && s_guns[b.gun].by == me->entindex())
			s_guns[b.gun].by = 0;
		b.gun = -1;
		b.gunFire = false;
		b.vmode = VM_NONE;
		b.mover = -1;
		b.link = -1;
		b.joy = false;
		b.stay = false;
		b.press = -1;
		b.helper = false;
	}
	if (why)
	{
		me->LsWhy(why);
		if (cv_bot_ls_trace.value > 0.0f)
			CONSOLE_ECHO("ls_ride: %.1f %s %s\n", gpGlobals->time, STRING(me->pev->netname), why);
		// (the trace: "#ride,time,id,mover,phase,from stop,why,bot xyz,feet,mover origin,mover speed,toward the stop,bot to its box,
		// its floor there,on ground of" - what boarding a moving ride looked like when it went right or wrong)
		if (cv_bot_ls_trace.value > 1.0f && b.mover >= 0 && b.mover < int(s_movers.size()) && s_movers[b.mover].ent)
		{
			extern void LsTraceLine(const char *line);
			Mover &m = s_movers[b.mover];
			CBaseEntity *pM = m.ent;
			int st = b.from >= 0 && b.from < int(m.stops.size()) ? b.from : -1;
			float toward = st >= 0 ? DotProduct(m.stops[st].origin - pM->pev->origin, pM->pev->velocity) : 0.0f;
			float floor = st >= 0 ? pM->pev->origin.z + m.stops[st].floor : 0.0f;
			CBaseEntity *pG = me->pev->groundentity ? CBaseEntity::Instance(me->pev->groundentity) : nullptr;
			char w[96];
			Q_strlcpy(w, why);
			for (char *c = w; *c; c++)
				if (*c == ',')
					*c = ';';
			char line[320];
			Q_snprintf(line, sizeof(line), "#ride,%.2f,%d,%d,%d,%d,%s,%.0f %.0f %.0f,%.0f,%.0f %.0f %.0f,%.0f,%d,%.0f,%.0f,%s,%d,%d",
				gpGlobals->time, me->entindex(), b.mover, phase, st, w, me->pev->origin.x, me->pev->origin.y, me->pev->origin.z, me->GetFeetZ(),
				pM->pev->origin.x, pM->pev->origin.y, pM->pev->origin.z, float(pM->pev->velocity.Length()), toward > 0.0f ? 1 : 0,
				Dist2D(me->pev->origin, pM->pev->absmin, pM->pev->absmax), floor, pG ? STRING(pG->pev->classname) : "-", int(m.ferry), int(m.heading));
			LsTraceLine(line);
		}
	}
}

// Standing on that mover now
static bool OnMover(CBasePlayer *p, const Mover &m)
{
	CBaseEntity *pm = m.ent;
	return pm && p->pev->groundentity && p->pev->groundentity == pm->edict();
}

// Passing within reach, slow enough to get on as it goes: its floor a jump up or a drop down from the bot's feet,
// its side within a stride (a heli over a roof, a cloud turning back)
static bool PassingBy(CCSBot *me, const Mover &m, int stop, float reach = 48.0f)
{
	CBaseEntity *p = m.ent;
	if (!p || stop < 0 || stop >= int(m.stops.size()) || p->pev->velocity.IsLengthGreaterThan(220.0f))
		return false;
	Vector lo = p->pev->absmin, hi = p->pev->absmax;
	float gap = Q_max(Q_max(lo.x - me->pev->origin.x, me->pev->origin.x - hi.x), Q_max(lo.y - me->pev->origin.y, me->pev->origin.y - hi.y));
	float floor = p->pev->origin.z + m.stops[stop].floor, feet = me->GetFeetZ();
	return gap <= reach && floor <= feet + 44.0f && floor >= feet - 90.0f;
}

static int MoverUnder(CBasePlayer *p)
{
	if (!p->pev->groundentity)
		return -1;
	for (size_t i = 0; i < s_movers.size(); i++)
	{
		CBaseEntity *pm = s_movers[i].ent;
		if (pm && p->pev->groundentity == pm->edict())
		{
			// (and really on it: groundentity outlives a respawn until the next move - a racer killed back to the start
			// from the lower course "stood" on its old kart 5000 units away, set off to get into it and timed out, 15 s
			// a time, most of ka's failed get-ins at 16 bots)
			if (!LsRaceOff(65536))
			{
				const Vector &lo = pm->pev->absmin, &hi = pm->pev->absmax, &o = p->pev->origin;
				float feet = o.z - ((p->pev->flags & FL_DUCKING) ? 18.0f : 36.0f);
				if (o.x < lo.x - 32.0f || o.x > hi.x + 32.0f || o.y < lo.y - 32.0f || o.y > hi.y + 32.0f || feet < lo.z - 8.0f || feet > hi.z + 24.0f)
					return -1;
			}
			return int(i);
		}
	}
	return -1;
}

// A free spot on it: the middle, spread along its longer side for the others on it
static Vector RideOffset(const Mover &m, int me)
{
	Vector size = m.maxs - m.mins;
	int n = 0;
	for (int i = 1; i < me && i <= gpGlobals->maxClients; i++)
		if (s_bot[i].phase != P_NONE && s_bot[i].mover == int(&m - &s_movers[0]))
			n++;
	float along = Q_max(0.0f, (Q_max(size.x, size.y) - 48.0f) * 0.5f);
	float across = Q_max(0.0f, (Q_min(size.x, size.y) - 48.0f) * 0.5f);
	float k = (n % 2 ? -1.0f : 1.0f) * Q_min(along, 36.0f * float((n + 1) / 2));
	float j = Q_min(across, 20.0f) * ((n / 2) % 2 ? -1.0f : 1.0f) * (n > 1 ? 1.0f : 0.0f);
	return size.x >= size.y ? Vector(k, j, 0) : Vector(j, k, 0);
}

static Vector MoverMid(const Mover &m)
{
	CBaseEntity *p = m.ent;
	if (!p)
		return Vector(0, 0, 0);
	Vector mid = (p->pev->absmin + p->pev->absmax) * 0.5f;
	mid.z = p->pev->absmax.z;
	return mid;
}

// Into the cabin of one that crawls by a pad (ze_jurassicpark4's heli): out from under it, beside the door, up on the
// skid and in, crouched; then in the cabin, out of each other's way
static void PadSteer(CCSBot *me, RBot &b, const Mover &m, CBaseEntity *pM)
{
	float yaw = pM->pev->angles.y * float(M_PI / 180.0), c = cosf(yaw), s = sinf(yaw);
	Vector rel = me->pev->origin - pM->pev->origin;
	float lx = rel.x * c + rel.y * s, ly = -rel.x * s + rel.y * c - m.cabinAt.y;
	float below = pM->pev->origin.z + m.cabinAt.z - me->GetFeetZ();	// (how far under the cabin's floor)
	float side = ly >= 0.0f ? 1.0f : -1.0f;
	float half = (m.maxs.y - m.mins.y) * 0.5f;
	bool ground = (me->pev->flags & FL_ONGROUND) != 0;
	Vector to;
	b.jump = false;
	b.duck = false;
	b.walk = false;
	if (below < 14.0f && Q_fabs(ly) < 72.0f)
	{
		// (in: its own place along the cabin)
		// (two rows, the ends first, the doors last, none touching: the engine moves riders one at a time, and one pushed
		// into the next stops the whole train - ze_jurassicpark4's heli hung there with eleven aboard. A place each, kept)
		static int s_slot[MAX_CLIENTS + 1];
		static float s_slotAt[MAX_CLIENTS + 1];
		int mi = me->entindex();
		float now = gpGlobals->time;
		int cols = clamp(int((2.0f * m.cabinHalf - 16.0f) / 40.0f) + 1, 1, 12);
		if (now - s_slotAt[mi] > 6.0f || now < s_slotAt[mi])
		{
			s_slot[mi] = 0;
			for (bool taken = true; taken; )
			{
				taken = false;
				for (int i = 1; i <= MAX_CLIENTS && !taken; i++)
					taken = i != mi && now - s_slotAt[i] <= 6.0f && now >= s_slotAt[i] && s_slot[i] == s_slot[mi];
				if (taken)
					s_slot[mi]++;
			}
		}
		s_slotAt[mi] = now;
		int k = (s_slot[mi] / 2) % cols;
		int col = (k % 2) ? cols - 1 - k / 2 : k / 2;
		float at = m.cabinAt.x + (float(col) - 0.5f * float(cols - 1)) * 40.0f;
		to = Vector(at, (s_slot[mi] % 2) ? 20.0f : -20.0f, 0.0f);
		b.duck = true;
		b.walk = true;
	}
	else if (below > 60.0f && ground && (Q_fabs(ly) < half * 0.6f || (Q_fabs(ly) < half - 8.0f && Q_fabs(lx - m.doorX) > 40.0f)))
	{
		// (under it)
		to = Vector(lx, side * (half + 60.0f), 0.0f);
		b.duck = true;
	}
	else if (Q_fabs(lx - m.doorX) > (below > 60.0f ? 18.0f : 30.0f))
		to = Vector(m.doorX, below > 60.0f ? side * (half + 50.0f) : ly, 0.0f);
	else
	{
		to = Vector(m.doorX, 0.0f, 0.0f);
		// (its own drift counts too: jump as soon as the skid's against it)
		bool held = me->pev->velocity.Make2D().IsLengthLessThan(110.0f) || Q_fabs(ly) < half + 4.0f;
		b.duck = Q_fabs(ly) < 120.0f && below < 40.0f;
		if (ground && below > 16.0f && Q_fabs(ly) < half + 24.0f && held && gpGlobals->time - b.hopAt > 0.7f)
		{
			b.jump = true;
			b.hopAt = gpGlobals->time;
			b.duck = false;
		}
	}
	b.airDuck = !ground && below > 16.0f;
	b.spot = OnMoverAt(pM, Vector(to.x, to.y + m.cabinAt.y, 0.0f));
	b.move = (me->pev->origin - b.spot).Make2D().IsLengthGreaterThan(3.0f);
}

// A Zombie Escape human's ferry that only goes back the way it came: ze_dustwood_lb's humans, over the pit with a path left
// from before, took it back to the zombies
bool LsZeEscapeAt(Vector *at);
int LsDraceRideSpot(CCSBot *bot, const CNavArea *from, const CNavArea *to, Vector *spot);	// (cs_bot_ls_deathrun.cpp: Death Race - -1 held, 0 as usual, 1 *spot its place on it)
bool LsZeRideCalled(int mover);
bool LsZeRideGo(int mover);
static int s_offMover[MAX_CLIENTS + 1];
static float s_offAt[MAX_CLIENTS + 1];
static bool GoesBack(CCSBot *me, int k)
{
	const Link &l = s_links[k];
	const Mover &m = s_movers[l.mover];
	if (!m.ferry || LsZpSide(me->entindex()) != LS_ZP_HUMAN || m.stops[l.from].boardAt.empty() || m.stops[l.to].boardAt.empty())
		return false;
	// (only the one it just came over on)
	int me1 = me->entindex();
	if (s_offMover[me1] != l.mover || gpGlobals->time < s_offAt[me1] || gpGlobals->time - s_offAt[me1] > 120.0f)
		return false;
	Vector at;
	return LsZeEscapeAt(&at) && (m.stops[l.to].boardAt[0] - at).Length() > (m.stops[l.from].boardAt[0] - at).Length() + 200.0f;
}

// Starting a ride: the link it's taking
static void Begin(CCSBot *me, RBot &b, int k)
{
	const Link &l = s_links[k];
	b.link = k;
	b.mover = l.mover;
	b.from = l.from;
	b.to = l.to;
	b.joy = false;
	b.stay = false;
	b.boardFrom = s_movers[l.mover].stops[l.from].boardAt.empty() ? s_movers[l.mover].stops[l.from].origin : s_movers[l.mover].stops[l.from].boardAt[0];
	for (size_t j = 0; j < s_movers[l.mover].stops[l.from].board.size(); j++)
		if (s_movers[l.mover].stops[l.from].board[j] == l.aFrom)
			b.boardFrom = s_movers[l.mover].stops[l.from].boardAt[j];
	b.offset = RideOffset(s_movers[l.mover], me->entindex());
	b.spotTol = 14.0f;
	b.startedAt = gpGlobals->time;
	b.exitArea = l.aTo;
	SetPhase(me, b, P_WAIT, "ride: to the stop");
}

// A joyride: on at a stop it rests at, off at the same one after a lap (or the next it rests at)
static bool JoyPick(CCSBot *me, RBot &b)
{
	int best = -1, bestStop = -1;
	float bestD = 2500.0f;
	for (size_t i = 0; i < s_movers.size(); i++)
	{
		const Mover &m = s_movers[i];
		if (m.kind == K_VEHICLE || !Alive(m) || m.riders + m.heading >= 2)
			continue;
		for (size_t s = 0; s < m.stops.size(); s++)
		{
			const Stop &st = m.stops[s];
			if (!st.rest || st.board.empty() || !AtStop(m, int(s), 32.0f))
				continue;
			float d = (st.boardAt[0] - me->pev->origin).Length();
			if (d < bestD)
			{
				bestD = d;
				best = int(i);
				bestStop = int(s);
			}
		}
	}
	if (best < 0)
		return false;
	const Mover &m = s_movers[best];
	b.link = -1;
	b.mover = best;
	b.from = bestStop;
	b.to = bestStop;
	b.joy = true;
	b.boardFrom = m.stops[bestStop].boardAt[0];
	b.offset = RideOffset(m, me->entindex());
	b.startedAt = gpGlobals->time;
	b.exitArea = m.stops[bestStop].board[0];
	SetPhase(me, b, P_WAIT, "ride: a joyride");
	return true;
}

// The mover's going nowhere till its starter goes: pressed, by one aboard if it's in reach, else
// the one waiting nearest it - once most of those heading for it are on, or the wait's been long
static int StarterInReach(const Mover &m, const Vector &eye, float reach)
{
	for (int si : m.starters)
	{
		const Switch &sw = s_switches[si];
		CBaseEntity *p = sw.ent;
		if (!p || sw.kind == SW_WALK)
			continue;
		// (a button's used from 64 units off at most, its box's nearest: ze_jurassicpark4's riders tried the car's from 80
		// and sat there till the zombies came)
		if (sw.kind == SW_USE)
		{
			Vector o = eye;
			Vector in(clamp(float(o.x), float(p->pev->absmin.x), float(p->pev->absmax.x)), clamp(float(o.y), float(p->pev->absmin.y), float(p->pev->absmax.y)),
				clamp(float(o.z), float(p->pev->absmin.z), float(p->pev->absmax.z)));
			if ((in - o).IsLengthLessThan(60.0f))
				return si;
			continue;
		}
		if ((sw.at - eye).IsLengthLessThan(reach))
			return si;
	}
	return -1;
}

// A switch whose chain reaches that door (-1 none): the nearest to the point
static int OpenerOf(CBaseEntity *pDoor, const Vector &from)
{
	if (!pDoor || FStringNull(pDoor->pev->targetname))
		return -1;
	const char *name = STRING(pDoor->pev->targetname);
	int best = -1;
	float bestD = 4000.0f;
	for (size_t si = 0; si < s_switches.size(); si++)
	{
		const Switch &sw = s_switches[si];
		CBaseEntity *p = sw.ent;
		if (!p || sw.kind == SW_WALK)
			continue;
		std::vector<const char *> names;
		Reach(STRING(p->pev->target), 0, names);
		for (const char *n : names)
			if (!Q_strcmp(n, name))
			{
				float d = (sw.at - from).Length();
				if (d < bestD)
				{
					bestD = d;
					best = int(si);
				}
				break;
			}
	}
	return best;
}

static bool TimeToGo(const Mover &m, float waited)
{
	int want = m.riders + m.heading;
	return (want > 0 && m.riders * 10 >= want * 7) || waited > (LsZeOn() ? 10.0f : 25.0f);
}

// ---- driving ------------------------------------------------------------------------------------------

static CFuncVehicle *VehOf(const Mover &m)
{
	CBaseEntity *p = m.ent;
	// (and still a vehicle: never a cast on whatever else has that slot now)
	return p && m.kind == K_VEHICLE && p->Classify() == CLASS_VEHICLE ? static_cast<CFuncVehicle *>(p) : nullptr;
}

// Where a driver stands: the middle of its controls, in the world
static Vector ControlsSpot(CFuncVehicle *v)
{
	UTIL_MakeVectors(v->pev->angles);
	Vector local = (v->m_controlMins + v->m_controlMaxs) * 0.5f;
	Vector at = v->pev->origin + gpGlobals->v_forward * local.x - gpGlobals->v_right * local.y;
	at.z = FloorAt(v, at.x, at.y);
	return at;
}

// The way the vehicle goes (forward gas): its nose
static Vector2D Nose(CFuncVehicle *v)
{
	Vector2D d = v->m_vVehicleDirection.Make2D();
	if (d.IsLengthLessThan(0.1f))
	{
		UTIL_MakeVectors(v->pev->angles);
		d = (gpGlobals->v_forward * -1.0f).Make2D();
	}
	return d.Normalize();
}

static bool Taken(int mi, int me)
{
	CFuncVehicle *v = VehOf(s_movers[mi]);
	if (!v || LsVehWrecked(v))
		return true;
	CBasePlayer *d = LsLivePlayer(v->m_pDriver);	// (a driver no longer in the game holds nothing)
	if (d && d->entindex() != me)
		return true;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
		if (i != me && s_bot[i].mover == mi && s_bot[i].phase >= P_GETIN)
			return true;
	return false;
}

// (one it couldn't get into a while ago, or that hung under it: not that one again for a while - omar stood on a kart
// hung on the ring's lip and timed out getting in five times running, a minute; one in a pit below was tried for ever)
// (for everyone: a kart tilted on a lip can't be got into by anyone - with one each, two such karts side by side were
// tried in turn, every 15 s for three minutes)
static std::vector<float> s_kartShun;
static int s_kartShunGen = -1;	// (the movers' list it was made for: a new map's starts empty)

static void ShunKart(int mi, float secs)
{
	if (mi < 0 || mi >= int(s_movers.size()))
		return;
	if (s_kartShunGen != s_moversGen || s_kartShun.size() != s_movers.size())
	{
		s_kartShun.assign(s_movers.size(), 0.0f);
		s_kartShunGen = s_moversGen;
	}
	s_kartShun[mi] = gpGlobals->time + secs;
}

static bool Shunned(int mi, int me)
{
	return !LsRaceOff(2048) && s_kartShunGen == s_moversGen && mi >= 0 && mi < int(s_kartShun.size()) && gpGlobals->time < s_kartShun[mi];
}

// A free vehicle near: the one it stands on, else the nearest no one has (-1 none)
static int FreeVehicle(CBasePlayer *p, float within)
{
	int me = p->entindex();
	int under = MoverUnder(p);
	if (under >= 0 && s_movers[under].kind == K_VEHICLE && !Taken(under, me) && !Shunned(under, me))
		return under;
	int best = -1;
	float bestD = within;
	for (size_t i = 0; i < s_movers.size(); i++)
	{
		const Mover &m = s_movers[i];
		CBaseEntity *pe = m.ent;
		if (m.kind != K_VEHICLE || !pe || Taken(int(i), me) || Shunned(int(i), me))
			continue;
		float d = (pe->pev->origin - p->pev->origin).Length();
		// (one far above or below - a kart map's drop still to come: not yet)
		// (its bottom or its top near the feet: a tall one - a tank - is boarded from its foot)
		float feet = p->pev->origin.z - 36.0f;
		if (Q_min(Q_fabs(pe->pev->absmax.z - feet), Q_fabs(pe->pev->absmin.z - feet)) > 120.0f)
			continue;
		if (d < bestD)
		{
			bestD = d;
			best = int(i);
		}
	}
	return best;
}

// How wide the way is through an area, at a car's height: the narrower of its two spans
// (worked out once an area, the first time a drive asks)
static std::vector<float> s_clear;

static float Clearance(int i)
{
	if (s_clear.size() != s_areas.size())
		s_clear.assign(s_areas.size(), -1.0f);
	if (s_clear[i] >= 0.0f)
		return s_clear[i];
	Vector c = *s_areas[i]->GetCenter() + Vector(0, 0, 30.0f);
	float span[4];
	static const float dirs[4][2] = { { 1, 0 }, { 0, 1 }, { 0.7071f, 0.7071f }, { 0.7071f, -0.7071f } };
	for (int d = 0; d < 4; d++)
	{
		float sum = 0.0f;
		for (int sgn = -1; sgn <= 1; sgn += 2)
		{
			Vector to = c + Vector(dirs[d][0] * sgn, dirs[d][1] * sgn, 0) * 300.0f;
			TraceResult tr;
			UTIL_TraceLine(c, to, ignore_monsters, ignore_glass, nullptr, &tr);
			sum += 300.0f * tr.flFraction;
		}
		span[d] = sum;
	}
	s_clear[i] = Q_min(Q_min(span[0], span[1]), Q_max(span[2], span[3]));
	return s_clear[i];
}

// How much room an area's middle has round it at a car's height: the nearest wall, or open edge (no floor within 150
// under it - lava, a pit; a lower way on a little below isn't one), any way round, up to 96. A nav made for people on foot runs a body's
// width from a pillar or a drop; a kart driven down it scraped he_kart-race's pillars and went over its lava edges
static std::vector<float> s_room;

static float Room(int i)
{
	if (s_room.size() != s_areas.size())
		s_room.assign(s_areas.size(), -1.0f);
	if (s_room[i] >= 0.0f)
		return s_room[i];
	Vector c = *s_areas[i]->GetCenter() + Vector(0, 0, 30.0f);
	float room = 96.0f;
	for (int d = 0; d < 8; d++)
	{
		float a = float(d) * float(M_PI / 4.0);
		Vector dir(cosf(a), sinf(a), 0.0f);
		TraceResult tr;
		UTIL_TraceLine(c, c + dir * 96.0f, ignore_monsters, ignore_glass, nullptr, &tr);
		float free = 96.0f * tr.flFraction;
		for (float r = 24.0f; r <= free; r += 24.0f)
		{
			Vector p = c + dir * r;
			UTIL_TraceLine(p, p - Vector(0, 0, 30.0f + 150.0f), ignore_monsters, ignore_glass, nullptr, &tr);
			if (tr.flFraction >= 1.0f)
			{
				free = r - 12.0f;
				break;
			}
		}
		room = Q_min(room, free);
	}
	s_room[i] = room;
	return room;
}

// A drive's way: no ladders, no steps a wheel won't take, narrow ways (narrower than the vehicle)
// kept to when there's nothing else
class LsDriveCost
{
public:
	float m_width;
	LsDriveCost(float width) : m_width(width) {}
	float operator()(CNavArea *area, CNavArea *fromArea, const CNavLadder *ladder)
	{
		if (!fromArea)
			return 0.0f;
		if (ladder)
			return -1.0f;
		int i = Index(area);
		if (i < 0 || s_ghostOf[i] >= 0)
			return -1.0f;
		float dz = area->GetCenter()->z - fromArea->GetCenter()->z;
		if (dz > 22.0f && area->GetExtent()->SizeZ() < 4.0f && fromArea->GetExtent()->SizeZ() < 4.0f)
			return -1.0f;
		float dist = (*area->GetCenter() - *fromArea->GetCenter()).Length();
		float w = Clearance(i);
		if (w < m_width + 8.0f)
			dist *= 25.0f;
		else if (w < m_width * 1.6f)
			dist *= 2.5f;
		// (a middle closer to a wall or an edge than the vehicle's half and a hand: kept off if there's room elsewhere)
		if (!LsRaceOff(512) && Room(i) < m_width * 0.5f + 16.0f)
			dist *= 4.0f;
		return fromArea->GetCostSoFar() + dist;
	}
};

// The way from the vehicle to the goal, as points (area middles)
static bool PlanDrive(CFuncVehicle *v, const Vector &goal, std::vector<Vector> &route)
{
	Vector from = v->pev->origin;
	CNavArea *start = TheNavAreaGrid.GetNavArea(&from, 200.0f);
	if (!start)
		start = TheNavAreaGrid.GetNearestNavArea(&from, true);
	CNavArea *end = TheNavAreaGrid.GetNearestNavArea(&goal, true);
	if (!start || !end)
		return false;
	LsDriveCost cost(Q_max(v->m_width, 48.0f));
	CNavArea *closest = nullptr;
	NavAreaBuildPath(start, end, &goal, cost, &closest);
	CNavArea *last = closest ? closest : end;
	std::vector<Vector> rev;
	for (CNavArea *a = last; a && rev.size() < 512; a = a->GetParent())
	{
		rev.push_back(*a->GetCenter());
		if (a == start)
			break;
		// (a drop between it and the one before - a ramp's lip over the pool: the lip and the spot right under it on the
		// way, one above the other, so the drive knows a jump from a slope of big areas)
		CNavArea *up = a->GetParent();
		if (up && !LsRaceOff(64))
		{
			Vector lip, land;
			up->GetClosestPointOnArea(a->GetCenter(), &lip);
			a->GetClosestPointOnArea(&lip, &land);
			if (lip.z - land.z > 150.0f && (lip - land).Make2D().IsLengthLessThan(64.0f))
			{
				rev.push_back(land);
				rev.push_back(lip);
			}
		}
	}
	if (rev.empty())
		return false;
	route.assign(rev.rbegin(), rev.rend());
	if (last == end)
		route.push_back(goal);
	return true;
}

// Where it stands against the vehicle's controls, in the vehicle's own frame (as CFuncVehicle::OnControls reads it)
static Vector LocalToControls(CFuncVehicle *v, const Vector &at)
{
	Vector offset = at - v->pev->origin;
	UTIL_MakeVectors(v->pev->angles);
	return Vector(DotProduct(offset, gpGlobals->v_forward), -DotProduct(offset, gpGlobals->v_right), DotProduct(offset, gpGlobals->v_up));
}

// Over the controls (x and y) but not "on" them: too high - a low seat (a motorbike's, a kart's) wants a crouch
static bool OverControls(CFuncVehicle *v, CBasePlayer *p, float *zOver)
{
	Vector l = LocalToControls(v, p->pev->origin);
	bool xy = l.x >= v->m_controlMins.x && l.x <= v->m_controlMaxs.x && l.y >= v->m_controlMins.y && l.y <= v->m_controlMaxs.y;
	if (zOver)
		*zOver = l.z - v->m_controlMaxs.z;
	return xy;
}

// 2.0.1: into a kart's seat by keys, as a person gets in. A kart's seat is a tub (he_kart-race's: its sides 52 over the floor,
// the controls 48 x 48 inside): from beside it a running crouch-jump either hits the side before the feet are over it (the
// speed into the side is lost) or carries over the tub. So the hop is planned: each way round the seat, each takeoff
// distance and speed, flown over the game's own hulls (a jump's 268 up, gravity half before and half after the move,
// ducked from 0.1 s - the jumps' flight, pm_shared's numbers): one that comes down on the kart with the body over its
// controls. Then a run-up to the takeoff at that speed, the jump there, ducked in the air, the use key once down.
// Counted: ls_ride stats "hops".
static const float HOP_JUMP_V = 268.3f;
struct HopCounts { int plans = 0, none = 0, tries = 0, ins = 0, misses = 0; float getInTime = 0.0f; };
static HopCounts s_hop;

static bool HopFly(CFuncVehicle *v, Vector o, const Vector2D &d, float speed)
{
	TraceResult tr;
	UTIL_TraceHull(o, o, ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return false;
	Vector vel(d.x * speed, d.y * speed, HOP_JUMP_V);
	bool ducked = false;
	for (float t = 0.0f; t < 1.2f; t += 0.02f)
	{
		if (!ducked && t >= 0.1f)
		{
			// (ducking in the air pulls the legs up: the same middle, a shorter hull)
			UTIL_TraceHull(o, o, ignore_monsters, head_hull, nullptr, &tr);
			ducked = !tr.fStartSolid;
		}
		vel.z -= 400.0f * 0.02f;
		Vector e = o + vel * 0.02f;
		UTIL_TraceHull(o, e, ignore_monsters, ducked ? head_hull : human_hull, nullptr, &tr);
		if (tr.fAllSolid)
			return false;
		o = tr.vecEndPos;
		vel.z -= 400.0f * 0.02f;
		if (tr.flFraction < 1.0f)
		{
			if (tr.vecPlaneNormal.z >= 0.7f && vel.z <= 0.0f)
			{
				// (down: on the kart, the body over its controls - as CFuncVehicle::OnControls reads it, a hand inside)
				if (tr.pHit != v->edict())
					return false;
				Vector l = LocalToControls(v, o);
				return l.x >= v->m_controlMins.x + 3.0f && l.x <= v->m_controlMaxs.x - 3.0f && l.y >= v->m_controlMins.y + 3.0f && l.y <= v->m_controlMaxs.y - 3.0f
					&& l.z >= v->m_controlMins.z && l.z <= v->m_controlMaxs.z;
			}
			float back = DotProduct(vel, tr.vecPlaneNormal);
			vel = vel - tr.vecPlaneNormal * back;
		}
	}
	return false;
}

static bool PlanHop(CCSBot *me, CFuncVehicle *v, RBot &b)
{
	s_hop.plans++;
	// where a crouched body rests in the seat: a head hull let down onto it over the controls (their middle, then a hand
	// either way). The controls are only 32 deep (he_kart-race: local z 8-40): a body is on them crouched in the seat,
	// never standing on the rim
	UTIL_MakeVectors(v->pev->angles);
	Vector vf = gpGlobals->v_forward, vr = gpGlobals->v_right;
	Vector cl = (v->m_controlMins + v->m_controlMaxs) * 0.5f;
	Vector rest;
	bool seat = false;
	static const float offs[5][2] = { { 0, 0 }, { 6, 0 }, { -6, 0 }, { 0, 6 }, { 0, -6 } };
	for (int i = 0; i < 5 && !seat; i++)
	{
		Vector loc(cl.x + offs[i][0], cl.y + offs[i][1], 0.0f);
		Vector top = v->pev->origin + vf * loc.x - vr * loc.y + Vector(0, 0, v->m_controlMaxs.z + 80.0f);
		TraceResult tr;
		UTIL_TraceHull(top, top - Vector(0, 0, 200.0f), ignore_monsters, head_hull, me->edict(), &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.pHit != v->edict())
			continue;
		Vector l = LocalToControls(v, tr.vecEndPos);
		if (l.z >= v->m_controlMins.z && l.z <= v->m_controlMaxs.z)
		{
			rest = tr.vecEndPos;
			seat = true;
		}
	}
	if (!seat)
	{
		s_hop.none++;
		return false;
	}
	// each way in, each speed: the takeoff where the flight comes down to that height over the seat (the jump's 268 up,
	// gravity 800), flown over the hulls to check it - over the rim, down in the seat
	float z0 = me->GetFeetZ() + 36.0f;
	float best = 1.0e9f;
	bool found = false;
	for (int k = 0; k < 32; k++)
	{
		if (b.hopBad & (1u << (k >> 1)))
			continue;
		float a = float(k) * float(M_PI / 16.0);
		Vector2D out(cosf(a), sinf(a)), d = -out;
		for (float sp = 70.0f; sp <= 250.0f; sp += 20.0f)
		{
			float disc = HOP_JUMP_V * HOP_JUMP_V - 1600.0f * (rest.z - z0);
			if (disc < 0.0f)
				continue;
			float tl = (HOP_JUMP_V + sqrtf(disc)) / 800.0f;
			bool ok = false;
			for (float dr = 0.0f; dr <= 6.0f && !ok; dr = dr > 0.0f ? -dr : -dr + 3.0f)
			{
				float r = sp * tl + dr;
				if (r < 20.0f)
					continue;
				Vector2D o2 = rest.Make2D() + out * r;
				TraceResult tr;
				UTIL_TraceLine(Vector(o2.x, o2.y, z0 + 4.0f), Vector(o2.x, o2.y, z0 - 76.0f), ignore_monsters, ignore_glass, me->edict(), &tr);
				if (tr.flFraction >= 1.0f || tr.fStartSolid || tr.vecPlaneNormal.z < 0.7f || tr.pHit == v->edict())
					continue;
				Vector o(o2.x, o2.y, tr.vecEndPos.z + 36.0f + 1.0f);
				if (!HopFly(v, o, d, sp))
					continue;
				// (a run-up behind it, clear and floored, long enough to be at that speed)
				float run = 24.0f + sp * 0.2f;
				Vector st(o.x + out.x * run, o.y + out.y * run, o.z);
				UTIL_TraceHull(o, st, ignore_monsters, human_hull, nullptr, &tr);
				if (tr.flFraction < 1.0f || tr.fAllSolid)
					continue;
				UTIL_TraceLine(st, st - Vector(0, 0, 60.0f), ignore_monsters, ignore_glass, nullptr, &tr);
				if (tr.flFraction >= 1.0f)
					continue;
				ok = true;
				// (the nearest run-up to where it is; a little for an easy, slow hop)
				float cost = (st - me->pev->origin).Make2D().Length() + 0.15f * Q_fabs(sp - 120.0f);
				if (cost < best)
				{
					best = cost;
					found = true;
					b.hopO = o;
					b.hopS = st;
					b.hopDir = d;
					b.hopV = sp;
					b.hopK = k >> 1;
				}
			}
		}
	}
	if (!found)
		s_hop.none++;
	return found;
}

static void StartDrive(CCSBot *me, RBot &b, int mi, const char *why)
{
	b.mover = mi;
	b.link = -1;
	b.route.clear();
	b.routeAt = 0;
	b.planAt = -1.0f;
	b.slowSince = -1.0f;
	b.reverseUntil = 0.0f;
	b.stuckTimes = 0;
	b.progressCheck = 0.0f;
	b.skill = me->GetProfile() ? me->GetProfile()->GetSkill() : 0.5f;
	b.jumpNerve = RANDOM_FLOAT(0.88f, 1.0f);
	b.air = false;
	b.highSince = -1.0f;
	b.trafficSince = -1.0f;
	b.jamTimes = 0;
	s_movers[mi].heading++;
	b.phase = P_NONE;
	SetPhase(me, b, P_GETIN, why);
}

// ---- vehicle fights (bot_ls_vcombat) -------------------------------------------------------------------
//
// At the wheel: out to fight when someone's close (or it's stuck, or falling apart, under fire), back in
// after; a run at someone on foot when the way to them is open and nobody of its own is in it; away when
// it's hurt or outnumbered. On foot: into a free vehicle near to chase someone getting away or to get
// away itself; onto a mounted gun whose arc covers where the enemy is. By personality: the aggressive
// ram and get out to fight, the careful drive off.

static bool VcOn()
{
	return cv_bot_ls_vcombat.value > 0.0f;
}

// Where the fighting is: places bots saw someone lately (shared - what a team calls out), by the team that saw it
struct Hot { Vector at; float t = -100.0f; int team = 0; };
static Hot s_hot[24];

static void HotSeen(CCSBot *me, const Vector &at)
{
	float now = gpGlobals->time;
	int oldest = 0;
	for (int i = 0; i < 24; i++)
	{
		if (s_hot[i].team == me->m_iTeam && now - s_hot[i].t < 6.0f && (s_hot[i].at - at).IsLengthLessThan(500.0f))
			return;	// (already known)
		if (s_hot[i].t < s_hot[oldest].t)
			oldest = i;
	}
	s_hot[oldest].at = at;
	s_hot[oldest].t = now;
	s_hot[oldest].team = me->m_iTeam;
}

// A drive's goal where the fighting is: its own sightings first, then its team's (the last 45 s), a way off
static bool HotGoal(CCSBot *me, Vector *goal)
{
	float now = gpGlobals->time;
	if (me->GetTimeSinceLastSawEnemy() < 20.0f && (me->GetLastKnownEnemyPosition() - me->pev->origin).IsLengthGreaterThan(700.0f))
	{
		*goal = me->GetLastKnownEnemyPosition();
		return true;
	}
	int best = -1;
	float bestT = now - 45.0f;
	for (int i = 0; i < 24; i++)
		if (s_hot[i].team == me->m_iTeam && s_hot[i].t > bestT && (s_hot[i].at - me->pev->origin).IsLengthGreaterThan(700.0f))
		{
			bestT = s_hot[i].t;
			best = i;
		}
	if (best < 0)
		return false;
	Vector at = s_hot[best].at + Vector(RANDOM_FLOAT(-250, 250), RANDOM_FLOAT(-250, 250), 0);
	CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&at, true);
	*goal = a ? *a->GetCenter() : s_hot[best].at;
	return true;
}

// Fights allowed at all (a race with fights off: none)
static bool VcFights(CCSBot *me)
{
	return VcOn() && !LsRaceLetsBe() && !me->IsUsingKnife();
}

static bool InVehicle(CBasePlayer *p)
{
	if (p->m_afPhysicsFlags & PFLAG_ONTRAIN)
		return true;
	CBaseEntity *g = p->pev->groundentity ? CBaseEntity::Instance(p->pev->groundentity) : nullptr;
	return g && g->Classify() == CLASS_VEHICLE;
}

// Someone of its own team near the line from a to b (on foot)
static bool FriendNearLine(CCSBot *me, const Vector &a, const Vector &b, float within)
{
	Vector2D ab = (b - a).Make2D();
	float len = ab.Length();
	if (len < 1.0f)
		return false;
	ab = ab / len;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == me || !p->IsAlive() || p->m_iTeam != me->m_iTeam)
			continue;
		Vector2D r = (p->pev->origin - a).Make2D();
		float t = DotProduct(r, ab);
		if (t < -40.0f || t > len + 150.0f)
			continue;
		float off = Q_fabs(r.x * ab.y - r.y * ab.x);
		if (off < within)
			return true;
	}
	return false;
}

// Somewhere to get away to: far from the danger, not back past it
static bool AwayGoal(CCSBot *me, const Vector &danger, Vector *goal)
{
	if (s_areas.empty())
		return false;
	float myD = (me->pev->origin - danger).Length();
	float best = -1.0e9f;
	for (int tries = 0; tries < 40; tries++)
	{
		CNavArea *a = s_areas[RANDOM_LONG(0, int(s_areas.size()) - 1)];
		if (GhostOf(a) >= 0)
			continue;
		const Vector &c = *a->GetCenter();
		float dMe = (c - me->pev->origin).Length(), dDanger = (c - danger).Length();
		if (dMe < 900.0f || dMe > 5000.0f || dDanger < myD + 600.0f)
			continue;
		// (away, not past it: the danger shouldn't be on the way)
		Vector2D toGoal = (c - me->pev->origin).Make2D().Normalize(), toDanger = (danger - me->pev->origin).Make2D().Normalize();
		float score = dDanger - 0.3f * dMe - 800.0f * Q_max(0.0f, float(DotProduct(toGoal, toDanger)));
		if (score > best)
		{
			best = score;
			*goal = c;
		}
	}
	return best > -1.0e8f;
}

static void SetVm(CCSBot *me, RBot &b, int vm, float secs, int target, const char *why)
{
	b.vmode = vm;
	b.vmodeUntil = gpGlobals->time + secs;
	b.target = target;
	if (why)
	{
		me->LsWhy(why);
		if (cv_bot_ls_trace.value > 0.0f)
			CONSOLE_ECHO("ls_ride: %.1f %s %s\n", gpGlobals->time, STRING(me->pev->netname), why);
	}
}

// A run at someone on foot is worth it: close enough, open ground between, level, nobody of ours in the way
static bool PlanDrive(CFuncVehicle *v, const Vector &goal, std::vector<Vector> &route);

// The way to someone is open for the vehicle: straight at them (traced at its width), else along its drive's way when
// that's not much longer than straight. *direct: the straight one
static bool RamWay(CFuncVehicle *v, CBasePlayer *e, bool *direct)
{
	Vector to = e->pev->origin - v->pev->origin;
	float d = to.Make2D().Length();
	TraceResult tr;
	Vector from = v->pev->origin + Vector(0, 0, 24.0f);
	UTIL_TraceLine(from, e->pev->origin, ignore_monsters, ignore_glass, v->edict(), &tr);
	if (tr.flFraction >= 1.0f)
	{
		Vector2D dir = to.Make2D().Normalize();
		Vector side(-dir.y * v->m_width * 0.4f, dir.x * v->m_width * 0.4f, 0);
		bool clear = true;
		for (int sg = -1; sg <= 1 && clear; sg += 2)
		{
			UTIL_TraceLine(from + side * float(sg), e->pev->origin + side * float(sg), ignore_monsters, ignore_glass, v->edict(), &tr);
			clear = tr.flFraction >= 0.85f;
		}
		if (clear)
		{
			*direct = true;
			return true;
		}
	}
	*direct = false;
	std::vector<Vector> route;
	if (!PlanDrive(v, e->pev->origin, route) || route.empty() || (route.back() - e->pev->origin).Make2D().IsLengthGreaterThan(160.0f))
		return false;
	float len = 0.0f;
	Vector last = v->pev->origin;
	for (const Vector &pt : route)
	{
		len += (pt - last).Make2D().Length();
		last = pt;
	}
	return len < d * 1.5f + 250.0f;
}

// A run at someone on foot is worth it: close enough, a way to them, about level, nobody of ours on the way
static bool RamWorth(CCSBot *me, CFuncVehicle *v, CBasePlayer *e, bool *direct)
{
	if (!e || !e->IsAlive() || InVehicle(e) || v->m_speed < 250.0f)
		return false;
	Vector to = e->pev->origin - v->pev->origin;
	float d = to.Make2D().Length();
	if (d < 150.0f || d > 1300.0f || Q_fabs(e->pev->origin.z - me->pev->origin.z) > 120.0f)
		return false;
	if (FriendNearLine(me, v->pev->origin, e->pev->origin, Q_max(v->m_width, 48.0f) * 0.5f + 70.0f))
		return false;
	return RamWay(v, e, direct);
}

// At the wheel, every few tenths: the fight's say over the drive. true: it's getting out
static bool VcDrive(CCSBot *me, RBot &b, CFuncVehicle *v, float now)
{
	if (!VcOn())
		return false;
	bool fights = VcFights(me);
	CBasePlayer *e = me->IsEnemyVisible() ? me->GetEnemy() : nullptr;
	if (e && me->LsModeLetsBe(e))
		e = nullptr;
	// (time in a fight at the wheel, and how much of it with the trigger down)
	if (e)
	{
		s_count.fightDrive += gpGlobals->frametime;
		if (me->pev->button & IN_ATTACK)
			s_count.fightDriveFire += gpGlobals->frametime;
	}
	// (2.0.1: a racer with fights on keeps racing - no rams off the line, no getting out to fight: its fights are its race's)
	if (LsRaceFightOwns(me))
	{
		if (b.vmode != VM_NONE)
			b.vmode = VM_NONE;
		return false;
	}
	if (now < b.vcheckAt)
	{
		// (a ram: the way at the target, fresh every think)
		if (b.vmode == VM_RAM)
		{
			CBasePlayer *t = UTIL_PlayerByIndex(b.target);
			if (t && t->IsAlive())
			{
				// (straight at them while that's open, else along the drive's way to them, planned again twice a second)
				Vector at = t->pev->origin + t->pev->velocity * 0.35f;
				b.driveGoal = at;
				b.planAt = now + 1.0f;
				if (now >= b.ramPlanAt)
				{
					b.ramPlanAt = now + 0.5f;
					bool direct = false;
					if (RamWay(v, t, &direct) && !direct && PlanDrive(v, at, b.route))
					{
						b.routeAt = 0;
						b.ramDirect = false;
					}
					else
						b.ramDirect = true;
				}
				if (b.ramDirect)
				{
					b.route.assign(1, at);
					b.routeAt = 0;
				}
				else if (!b.route.empty())
					b.route.back() = at;
			}
		}
		return false;
	}
	b.vcheckAt = now + 0.3f;
	float hp = me->pev->health;
	if (hp < b.lastHp - 0.5f)
		b.hurtAt = now;
	b.lastHp = hp;
	float vhpMax = 1.0f, vhp = LsVehHealth(v, &vhpMax);
	float vfrac = vhpMax > 0.0f ? vhp / vhpMax : 1.0f;
	float aggro = me->LsAggro();
	bool underFire = now - b.hurtAt < 3.0f;
	bool sawLately = me->GetTimeSinceLastSawEnemy() < 4.0f;

	// the current mode runs out
	if (b.vmode != VM_NONE)
	{
		CBasePlayer *t = b.target ? UTIL_PlayerByIndex(b.target) : nullptr;
		bool over = now > b.vmodeUntil;
		if (b.vmode == VM_RAM)
		{
			if (t && t->IsAlive() && t->pev->health < b.ramStartHp - 1.0f)
			{
				s_count.ramsHit++;
				b.ramStartHp = t->pev->health;
			}
			if (!t || !t->IsAlive() || InVehicle(t) || (!e && me->GetTimeSinceLastSawEnemy() > 2.5f))
				over = true;
			// (someone of ours got in the way: off)
			else if (FriendNearLine(me, v->pev->origin, t->pev->origin, Q_max(v->m_width, 48.0f) * 0.5f + 50.0f))
			{
				s_count.ramsAborted++;
				over = true;
			}
		}
		else if (b.vmode == VM_CHASE)
		{
			if (!t || !t->IsAlive())
				over = true;
			else if (e && e == t && RamWorth(me, v, t, &b.ramDirect) && fights)
			{
				b.vmode = VM_NONE;	// (caught up: a ram, below)
				over = false;
			}
			else if (me->GetTimeSinceLastSawEnemy() < 1.0f)
				b.driveGoal = me->GetLastKnownEnemyPosition();
		}
		if (over && b.vmode != VM_NONE)
		{
			int was = b.vmode;
			b.vmode = VM_NONE;
			b.target = 0;
			b.planAt = now;
			if (was == VM_RAM)
			{
				b.noRamUntil = now + RANDOM_FLOAT(2.0f, 5.0f);
				// (back to where it was going, or somewhere new)
				if (!b.driveStay)
				{
					Vector g;
					if (AwayGoal(me, me->GetLastKnownEnemyPosition(), &g) && RANDOM_FLOAT(0, 1) < 0.3f)
						b.driveGoal = g;
				}
			}
		}
	}
	if (!fights)
		return false;

	// hurt or outnumbered: away in it (the careful sooner) - unless it's falling apart
	int foes = me->GetNearbyEnemyCount(), friends = me->GetNearbyFriendCount();
	float lowHp = 30.0f + 25.0f * (1.0f - aggro);
	if (b.vmode != VM_FLEE && b.vmode != VM_ESCAPE && !b.driveStay && sawLately && vfrac > 0.25f && (hp < lowHp || foes >= friends + 2 + int(aggro * 2.0f)))
	{
		Vector g;
		if (AwayGoal(me, me->GetLastKnownEnemyPosition(), &g))
		{
			b.driveGoal = g;
			b.haveGoal = true;
			b.driveUntil = now + RANDOM_FLOAT(14.0f, 24.0f);
			b.route.clear();
			b.planAt = now;
			s_count.flees++;
			SetVm(me, b, VM_FLEE, 20.0f, 0, hp < lowHp ? "vehicle: hurt, driving off" : "vehicle: outnumbered, driving off");
			return false;
		}
	}
	if (b.vmode == VM_FLEE || b.vmode == VM_ESCAPE)
		return false;

	// a run at someone on foot: the bold more often
	if (e && b.vmode != VM_RAM && now >= b.noRamUntil && vfrac > 0.2f && RamWorth(me, v, e, &b.ramDirect))
	{
		b.noRamUntil = now + 1.5f;
		if (b.ramDirect)
			s_count.ramsDirect++;
		else
			s_count.ramsPath++;
		if (RANDOM_FLOAT(0, 1) < 0.35f + 0.6f * aggro)
		{
			b.ramStartHp = e->pev->health;
			s_count.rams++;
			b.planAt = now + 1.0f;
			SetVm(me, b, VM_RAM, RANDOM_FLOAT(5.0f, 8.0f), e->entindex(), "vehicle: running them down");
			return false;
		}
	}
	if (b.vmode == VM_RAM || b.driveStay)
		return false;

	// a drive of its own and someone seen lately: the bold go looking for them (a chase, a ram once seen)
	// (a planned run: someone on foot at the vehicle's level - drive at where they are, the ram comes once in sight)
	if (!e && b.vmode == VM_NONE && me->GetTimeSinceLastSawEnemy() < 10.0f && vfrac > 0.4f && hp > 50.0f && now >= b.noRamUntil
		&& RANDOM_FLOAT(0, 1) < 0.2f * (0.3f + aggro))
	{
		CBasePlayer *t = me->GetEnemy();
		if (t && t->IsAlive() && !InVehicle(t) && Q_fabs(me->GetLastKnownEnemyPosition().z - v->pev->origin.z) < 150.0f)
		{
			b.driveGoal = me->GetLastKnownEnemyPosition();
			b.planAt = now;
			b.driveUntil = Q_max(b.driveUntil, now + 20.0f);
			s_count.chases++;
			SetVm(me, b, VM_CHASE, 20.0f, t->entindex(), "vehicle: going after them");
			return false;
		}
	}

	// out to fight: someone close it isn't running down; stuck or falling apart under fire
	float d = e ? (e->pev->origin - me->pev->origin).Length() : 1.0e9f;
	const char *why = nullptr;
	if (e && d < 350.0f + 300.0f * aggro && (Q_fabs(v->pev->speed) < 200.0f || d < 250.0f))
	{
		why = "vehicle: someone close, out to fight";
		s_count.bailsClose++;
	}
	else if ((underFire || sawLately) && b.stuckTimes >= 3)
	{
		why = "vehicle: stuck under fire, out";
		s_count.bailsStuck++;
	}
	else if ((underFire || sawLately) && vfrac < 0.3f)
	{
		why = "vehicle: it's falling apart, out";
		s_count.bailsHurt++;
	}
	if (why)
	{
		s_count.bails++;
		b.backTo = b.mover;
		b.backUntil = now + 60.0f;
		b.haveGoal = false;
		b.vmode = VM_NONE;
		SetPhase(me, b, P_GETOUT, why);
		return true;
	}
	return false;
}

// Free and alive: a mounted gun no one's on or headed for
static bool GunFree(int gi, int me)
{
	const Gun &g = s_guns[gi];
	CBaseEntity *pt = g.tank;
	if (!pt || !g.reach || gpGlobals->time < g.failUntil)
		return false;
	CBasePlayer *c = LsLivePlayer(static_cast<CFuncTank *>(pt)->LsController());
	if (c && c->entindex() != me)
		return false;
	if (g.by && g.by != me)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(g.by);
		if (p && p->IsAlive() && s_bot[g.by].gun == gi)
			return false;
	}
	return true;
}

// The gun's arc covers that point (its yaw range about its centre, a little slack)
static bool GunCovers(const Gun &g, const Vector &at)
{
	CBaseEntity *pt = g.tank;
	if (!pt)
		return false;
	CFuncTank *t = static_cast<CFuncTank *>(pt);
	Vector to = at - pt->pev->origin;
	if (to.Make2D().IsLengthLessThan(64.0f))
		return false;
	float yaw = UTIL_VecToYaw(to);
	return Q_fabs(UTIL_AngleDistance(yaw, t->LsYawCenter())) <= t->LsYawRange() + 8.0f;
}

// The player driving it, alive and at the wheel (null: none)
static CBasePlayer *DriverOfVeh(CFuncVehicle *v)
{
	CBaseEntity *d = LsLivePlayer(v->m_pDriver);
	if (!d || !d->IsPlayer() || !d->IsAlive())
		return nullptr;
	CBasePlayer *p = static_cast<CBasePlayer *>(d);
	return (p->m_afPhysicsFlags & PFLAG_ONTRAIN) ? p : nullptr;
}

// A rider's spot on a teammate's vehicle, in the world (on its floor)
static Vector PassSpot(CFuncVehicle *v, const RBot &b)
{
	Vector2D n = Nose(v);
	Vector2D sd(-n.y, n.x);
	Vector2D xy = v->pev->origin.Make2D() + n * b.passOffX + sd * b.passOffY;
	return Vector(xy.x, xy.y, FloorAt(v, xy.x, xy.y));
}

// Room to ride along: a car, a jeep, a tank - not a kart or a motorbike
static int PassRoom(CFuncVehicle *v)
{
	if (v->m_length < 150.0f || v->m_length * v->m_width < 20000.0f)
		return 0;
	return v->m_length * v->m_width > 60000.0f ? 3 : 2;
}

static int Passengers(int mi, int except)
{
	int n = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
		if (i != except && s_bot[i].mover == mi && (s_bot[i].phase == P_PASSTO || s_bot[i].phase == P_PASS))
			n++;
	return n;
}

// It can walk to the gun's controls on the nav (ladders too)
static bool GunReachable(CCSBot *me, const Gun &g)
{
	CNavArea *from = me->GetLastKnownArea();
	Vector at = g.standAt;
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&at, true);
	if (!from || !to)
		return false;
	CNavArea *closest = nullptr;
	ShortestPathCost cost;
	if (from != to && !(NavAreaBuildPath(from, to, &at, cost, &closest) && closest == to))
		return false;
	// (and the path's end within use range of the controls - a stand area that only comes near them, under a tower or
	// beside a ramp, is a walk that ends out of reach: de_crazytank's bots gave up 15 of 16 times)
	Vector end;
	to->GetClosestPointOnArea(&g.useAt, &end);
	float dz = g.useAt.z - end.z;
	return (g.useAt - end).Make2D().IsLengthLessThan(72.0f) && dz > -10.0f && dz < 90.0f;
}

// On foot, every half second: back into the vehicle it left, into a free one to chase or get away,
// onto a gun. true: something started
static bool VcFoot(CCSBot *me, RBot &b, float now)
{
	if (!VcOn() || now < b.footCheckAt)
		return false;
	b.footCheckAt = now + 0.5f;
	// (a vehicle standing in the way of its path - left where its driver got out, across a corridor: that area out
	// for a while, another way round. de_crazytank's hunters stood against parked tanks 10-20 s)
	if (me->HasPath() && me->pev->velocity.Make2D().IsLengthLessThan(40.0f) && (me->pev->flags & FL_ONGROUND))
	{
		int pi = me->LsPathIndex();
		if (pi >= 0 && pi < me->LsPathLength())
		{
			Vector d = me->LsPathPos(pi) - me->pev->origin;
			d.z = 0.0f;
			float dl = d.Length();
			if (dl > 1.0f)
			{
				TraceResult tr;
				UTIL_TraceHull(me->pev->origin, me->pev->origin + d * (Q_min(dl, 64.0f) / dl), dont_ignore_monsters, human_hull, me->edict(), &tr);
				if (tr.flFraction < 1.0f && tr.pHit && FClassnameIs(&tr.pHit->v, "func_vehicle") && me->LsPathArea(pi))
				{
					me->LsAvoidArea(me->LsPathArea(pi), 20.0f);
					me->DestroyPath();
					if (cv_bot_ls_trace.value > 0.0f)
						CONSOLE_ECHO("ls_ride: %.1f %s vehicle: one parked in the way, round it\n", now, STRING(me->pev->netname));
					return false;
				}
			}
		}
	}
	int idx = me->entindex();
	float hp = me->pev->health;
	if (hp < b.lastHp - 0.5f)
		b.hurtAt = now;
	b.lastHp = hp;
	float aggro = me->LsAggro();
	float since = me->GetTimeSinceLastSawEnemy();
	bool fights = VcFights(me);

	// back in: the fight's over and the vehicle it left is still there and free
	if (b.backTo >= 0)
	{
		if (now > b.backUntil || b.backTo >= int(s_movers.size()) || Taken(b.backTo, idx))
			b.backTo = -1;
		else if (since > 5.0f && !me->IsEnemyVisible() && now - b.hurtAt > 4.0f)
		{
			CBaseEntity *pv = s_movers[b.backTo].ent;
			if (pv && (pv->pev->origin - me->pev->origin).IsLengthLessThan(1500.0f))
			{
				int vi = b.backTo;
				b.backTo = -1;
				Vector hot;
				if (HotGoal(me, &hot))
				{
					b.driveGoal = hot;
					b.driveStay = false;
					b.driveUntil = now + RANDOM_FLOAT(30.0f, 60.0f);
					b.haveGoal = true;
					s_count.backIns++;
					s_count.hotDrives++;
					StartDrive(me, b, vi, "vehicle: fight's over, back in (toward the fighting)");
					return true;
				}
				CNavArea *far = nullptr;
				for (int tries = 0; tries < 12 && !far; tries++)
				{
					CNavArea *a = s_areas[RANDOM_LONG(0, int(s_areas.size()) - 1)];
					if ((*a->GetCenter() - me->pev->origin).IsLengthGreaterThan(1200.0f) && GhostOf(a) < 0)
						far = a;
				}
				if (far)
				{
					b.driveGoal = *far->GetCenter();
					b.driveStay = false;
					b.driveUntil = now + RANDOM_FLOAT(30.0f, 60.0f);
					b.haveGoal = true;
					s_count.backIns++;
					StartDrive(me, b, vi, "vehicle: fight's over, back in");
					return true;
				}
			}
		}
	}
	if (!fights || now < b.noFightDriveUntil || now < b.noKartUntil)
		return false;

	// into a free one near to get away: hurt, the enemy about
	if (hp < 25.0f + 20.0f * (1.0f - aggro) && since < 4.0f)
	{
		int vi = FreeVehicle(me, 450.0f);
		Vector g;
		if (vi >= 0 && AwayGoal(me, me->GetLastKnownEnemyPosition(), &g))
		{
			b.driveGoal = g;
			b.driveStay = false;
			b.driveUntil = now + RANDOM_FLOAT(15.0f, 25.0f);
			b.haveGoal = true;
			b.noFightDriveUntil = now + 20.0f;
			s_count.escapes++;
			StartDrive(me, b, vi, "vehicle: hurt, a vehicle to get away in");
			SetVm(me, b, VM_ESCAPE, 25.0f, 0, nullptr);
			return true;
		}
	}
	// into a free one near to chase someone getting away (out of sight a moment, far off)
	CBasePlayer *e = me->GetEnemy();
	if (e && e->IsAlive() && since < 8.0f && hp > 50.0f && !InVehicle(e) && (!me->IsEnemyVisible() || (e->pev->origin - me->pev->origin).IsLengthGreaterThan(700.0f))
		&& RANDOM_FLOAT(0, 1) < 0.3f + 0.5f * aggro)
	{
		float d = (me->GetLastKnownEnemyPosition() - me->pev->origin).Length();
		int vi = d > 700.0f ? FreeVehicle(me, Q_min(500.0f, d * 0.4f)) : -1;
		if (vi >= 0)
		{
			b.driveGoal = me->GetLastKnownEnemyPosition();
			b.driveStay = false;
			b.driveUntil = now + 25.0f;
			b.haveGoal = true;
			b.noFightDriveUntil = now + 20.0f;
			s_count.chases++;
			StartDrive(me, b, vi, "vehicle: a vehicle to chase them down");
			SetVm(me, b, VM_CHASE, 25.0f, e->entindex(), nullptr);
			return true;
		}
	}
	// riding along: a teammate at the wheel of one with room, slow or stopped, near (the sociable more keen)
	// (a fight near is fine - a ride out of it, a gun on the move - not one right on top of it)
	bool fightClose = me->IsEnemyVisible() && me->GetEnemy() && (me->GetEnemy()->pev->origin - me->pev->origin).IsLengthLessThan(900.0f);
	if (now >= b.noPassUntil && !fightClose && hp > 40.0f)
	{
		b.noPassUntil = now + RANDOM_FLOAT(4.0f, 8.0f);
		for (size_t mi = 0; mi < s_movers.size(); mi++)
		{
			CFuncVehicle *v = VehOf(s_movers[mi]);
			if (!v || LsVehWrecked(v) || Q_fabs(v->pev->speed) > 60.0f)
				continue;
			CBasePlayer *d = DriverOfVeh(v);
			if (!d || d == me || d->m_iTeam != me->m_iTeam || (v->pev->origin - me->pev->origin).IsLengthGreaterThan(700.0f))
				continue;
			int room = PassRoom(v), n = Passengers(int(mi), idx);
			if (n >= room || RANDOM_FLOAT(0, 1) > 0.45f)
				continue;
			// (behind the wheel, spread across)
			b.passOffX = v->m_length * (0.5f - 0.75f) * 0.6f - 20.0f * float(n / 2);
			b.passOffY = Q_max(0.0f, v->m_width * 0.5f - 28.0f) * (n % 2 ? -0.7f : 0.7f);
			b.mover = int(mi);
			s_count.passTries++;
			SetPhase(me, b, P_PASSTO, "ride along: hopping on a teammate's vehicle");
			return true;
		}
	}
	// onto a mounted gun whose arc covers where the enemy was (the patient more keen)
	if (!s_guns.empty() && now >= b.noGunUntil && since < 15.0f && !me->IsEnemyVisible())
	{
		b.noGunUntil = now + RANDOM_FLOAT(3.0f, 6.0f);
		if (RANDOM_FLOAT(0, 1) < 0.25f + 0.35f * (1.0f - aggro))
		{
			int best = -1;
			float bestD = 900.0f;
			if (b.gunMemFor != g_lsNavLoads)
			{
				b.gunMemFor = g_lsNavLoads;
				for (int k = 0; k < 16; k++)
				{
					b.gunNoUntil[k] = 0.0f;
					b.gunMissed[k] = 0;
				}
			}
			for (size_t gi = 0; gi < s_guns.size(); gi++)
			{
				if (!GunFree(int(gi), idx) || !GunCovers(s_guns[gi], me->GetLastKnownEnemyPosition()))
					continue;
				if (gi < 16 && (b.gunMissed[gi] >= 2 || (now < b.gunNoUntil[gi] && now > b.gunNoUntil[gi] - 61.0f)))
					continue;
				if (!GunReachable(me, s_guns[gi]))
					continue;
				float d = (s_guns[gi].useAt - me->pev->origin).Length();
				if (d < bestD && Q_fabs(s_guns[gi].useAt.z - me->pev->origin.z) < 200.0f)
				{
					bestD = d;
					best = int(gi);
				}
			}
			if (best >= 0)
			{
				b.gun = best;
				s_guns[best].by = idx;
				b.gunSeenAt = now;
				b.boardFrom = me->pev->origin;	// (where it set off from: the time it's given)
				SetPhase(me, b, P_GUNTO, "gun: to a mounted gun");
				return true;
			}
		}
	}
	return false;
}

// For the aim (cs_bot_weapon.cpp): how much worse it aims from or at a moving vehicle (1: no worse)
float LsVehAimMul(CCSBot *me)
{
	if (!VcOn())
		return 1.0f;
	float mul = 1.0f;
	CBaseEntity *g = me->pev->groundentity ? CBaseEntity::Instance(me->pev->groundentity) : nullptr;
	if (g && (g->pev->velocity.IsLengthGreaterThan(30.0f) || (g->Classify() == CLASS_VEHICLE && Q_fabs(g->pev->speed) > 30.0f)))
	{
		float speed = Q_max(float(g->pev->velocity.Length()), g->Classify() == CLASS_VEHICLE ? Q_fabs(g->pev->speed) : 0.0f);
		mul += speed / 300.0f;
		// (and steering at the same time: a hand off the gun)
		if (me->m_afPhysicsFlags & PFLAG_ONTRAIN)
			mul += 0.5f;
	}
	CBasePlayer *e = me->GetEnemy();
	if (e && InVehicle(e))
	{
		CBaseEntity *eg = e->pev->groundentity ? CBaseEntity::Instance(e->pev->groundentity) : nullptr;
		if (eg)
			mul += Q_max(float(eg->pev->velocity.Length()), eg->Classify() == CLASS_VEHICLE ? Q_fabs(eg->pev->speed) : 0.0f) / 450.0f;
	}
	return Q_min(mul, 4.0f);
}

// No changing weapons on a mounted gun (that lets go of it: player.cpp SelectItem)
bool LsOnGun(CBasePlayer *p)
{
	int me = p->entindex();
	return me >= 1 && me <= MAX_CLIENTS && p->IsBot() && (s_bot[me].phase == P_GUN || s_bot[me].phase == P_GUNTO) && p->m_pTank;
}

void CCSBot::LsRideTick()
{
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	RBot &b = s_bot[me];
	if (!LsRideOn() || !Ready() || !IsAlive())
	{
		if (b.phase != P_NONE && (s_ready && s_navFor == g_lsNavLoads))
			SetPhase(this, b, P_NONE, nullptr);
		b.phase = P_NONE;
		return;
	}
	float now = gpGlobals->time;
	// (a new life: a fresh start)
	if (b.life != m_iDeaths)
	{
		if (b.phase == P_RIDE && b.life >= 0)
			s_count.falls++;	// (died on it)
		b.life = m_iDeaths;
		if (b.phase != P_NONE)
			SetPhase(this, b, P_NONE, nullptr);
		b.noJoyUntil = now + RANDOM_FLOAT(10.0f, 30.0f);
		b.backTo = -1;
		b.vmode = VM_NONE;
		b.lastHp = pev->health;
		b.noGunUntil = now + RANDOM_FLOAT(5.0f, 15.0f);
	}
	// (its indexes are for another read of the movers - a new round's, a new map's - or out of range: dropped, with no
	// counts kept for movers that aren't these. An ASan run caught a stop read past a mover's list at a map change)
	if (b.gen != s_moversGen || b.mover >= int(s_movers.size()) || (b.phase != P_NONE && (b.mover < 0
		|| b.from >= int(s_movers[b.mover].stops.size()) || b.to >= int(s_movers[b.mover].stops.size())
		|| ((b.phase == P_WAIT || b.phase == P_BOARD) && b.from < 0) || b.gun >= int(s_guns.size())
		|| b.link >= int(s_links.size()))))
	{
		if (b.gen == s_moversGen && b.mover >= 0 && b.mover < int(s_movers.size()))
			SetPhase(this, b, P_NONE, nullptr);
		b.phase = P_NONE;
		b.mover = b.link = b.from = b.to = b.press = b.gun = -1;
		b.helper = false;
		b.gen = s_moversGen;
	}
	b.move = b.jump = b.use = b.duck = false;
	b.walk = false;
	// (where the fighting is, for the drives: what it sees)
	if (VcOn() && IsEnemyVisible() && GetEnemy())
		HotSeen(this, GetEnemy()->pev->origin);
	// (tests: ls_ride pathdump <name>: that bot's path every 5 s)
	if (s_pathDump[0] && (!Q_stricmp(s_pathDump, STRING(pev->netname)) || (s_pathDump[0] == '#' && Q_atoi(s_pathDump + 1) == me)) && now >= s_pathDumpAt)
	{
		s_pathDumpAt = now + 5.0f;
		CONSOLE_ECHO("ls_ride: %.1f path of %s at %.0f %.0f %.0f, %d points (at %d), goal %.0f %.0f %.0f:", now, STRING(pev->netname), pev->origin.x, pev->origin.y, pev->origin.z,
			m_pathLength, m_pathIndex, m_goalPosition.x, m_goalPosition.y, m_goalPosition.z);
		for (int i = 0; i < m_pathLength && i < 40; i++)
			CONSOLE_ECHO(" %.0f,%.0f,%.0f", m_path[i].pos.x, m_path[i].pos.y, m_path[i].pos.z);
		CONSOLE_ECHO("\n");
	}

	if (b.phase == P_NONE)
	{
		if (IsOnLadder())
			return;
		// (a fight's call: back into the vehicle it left, into one to chase or get away, onto a gun)
		if (VcFoot(this, b, now))
			return;
		// (a mode wants it driving, or it's standing in a kart, or it fancies a drive: in, and off it goes)
		if (b.haveGoal || cv_bot_ls_drive.value > 0.0f)
		{
			int under = MoverUnder(this);
			bool inKart = under >= 0 && s_movers[under].kind == K_VEHICLE && !Taken(under, me) && !Shunned(under, me);
			int vi = -1;
			if (b.haveGoal && now >= b.noKartUntil)
				vi = inKart ? under : FreeVehicle(this, 700.0f);
			else if (now >= b.noDriveUntil)
			{
				b.noDriveUntil = now + RANDOM_FLOAT(10.0f, 25.0f);
				bool test = cv_bot_ls_drive.value >= 1.0f;
				if (inKart || (!IsAttacking() && (test || (!m_isEnemyVisible && GetTimeSinceLastSawEnemy() > 6.0f && RANDOM_FLOAT(0, 1) < cv_bot_ls_drive.value))))
					vi = inKart ? under : FreeVehicle(this, 1500.0f);
			}
			if (vi >= 0)
			{
				Vector hot;
				if (!b.haveGoal && VcOn() && RANDOM_FLOAT(0, 1) < 0.75f && HotGoal(this, &hot))
				{
					// (a drive of its own toward the fighting)
					b.driveGoal = hot;
					b.driveStay = false;
					b.driveUntil = now + RANDOM_FLOAT(40.0f, 90.0f);
					b.haveGoal = true;
					s_count.hotDrives++;
				}
				if (!b.haveGoal)
				{
					// (a drive of its own: somewhere far, for a while)
					CNavArea *far = nullptr;
					for (int tries = 0; tries < 12 && !far; tries++)
					{
						CNavArea *a = s_areas[RANDOM_LONG(0, int(s_areas.size()) - 1)];
						if ((*a->GetCenter() - pev->origin).IsLengthGreaterThan(1200.0f) && GhostOf(a) < 0)
							far = a;
					}
					if (!far)
						return;
					b.driveGoal = *far->GetCenter();
					b.driveStay = false;
					b.driveUntil = now + RANDOM_FLOAT(40.0f, 90.0f);
					b.haveGoal = true;
				}
				StartDrive(this, b, vi, inKart ? "drive: in the kart, off" : "drive: taking a vehicle");
				return;
			}
		}
		// (on one already: it rides it, off at the next stop with a way off)
		int under = MoverUnder(this);
		CBaseEntity *pUnder = under >= 0 ? (CBaseEntity *)s_movers[under].ent : nullptr;
		if (under >= 0 && s_movers[under].kind != K_VEHICLE && pUnder && pUnder->pev->velocity.IsLengthGreaterThan(20.0f))
		{
			b.mover = under;
			b.link = -1;
			b.from = s_movers[under].lastStop;
			b.to = -1;
			b.offset = RideOffset(s_movers[under], me);
			b.startedAt = now;
			b.fromZ = pev->origin.z;
			b.stay = false;
			s_movers[under].heading++;
			SetPhase(this, b, P_RIDE, "ride: found itself on one");
			return;
		}
		// a ride on its path ahead
		if (m_pathLength >= 2)
			for (int i = Q_max(1, m_pathIndex - 1); i < m_pathLength && i <= m_pathIndex + 4; i++)
			{
				const CNavArea *A = m_path[i - 1].area, *B = m_path[i].area;
				if (m_path[i].ladder || A == B)
					continue;
				int k = LinkOf(B, A);
				if (k < 0)
					continue;
				if (GoesBack(this, k))
				{
					DestroyPath();
					Idle();
					break;
				}
				const Stop &s = s_movers[s_links[k].mover].stops[s_links[k].from];
				if (!s.boardAt.empty() && (pev->origin - s.boardAt[0]).IsLengthLessThan(900.0f))
				{
					// (Death Race: death crates on the ride's way - in its doorway, in the shaft it goes down - are a wall of its own,
					// waited at, shot or opened by someone riding into them; once the way is clear, a spot on it clear of them)
					Vector spot;
					int dr = LsDraceRideSpot(this, A, B, &spot);
					if (dr < 0)
						break;
					Begin(this, b, k);
					if (dr > 0)
					{
						b.offset = spot;
						b.spotTol = 5.0f;
					}
					return;
				}
				break;
			}
		// a joyride, now and then, with nothing better to do
		if (cv_bot_ls_ride_joy.value > 0.0f && now >= b.noJoyUntil)
		{
			b.noJoyUntil = now + RANDOM_FLOAT(8.0f, 20.0f);
			// (1 or more: a test - every free moment)
			bool test = cv_bot_ls_ride_joy.value >= 1.0f;
			if (!IsAttacking() && (test || (!m_isEnemyVisible && GetTimeSinceLastSawEnemy() > 8.0f && RANDOM_FLOAT(0, 1) < cv_bot_ls_ride_joy.value * 0.5f)))
				JoyPick(this, b);
		}
		return;
	}

	// (a mounted gun: no mover in it)
	if (b.phase == P_GUNTO || b.phase == P_GUN)
	{
		switch (b.phase)
		{
	case P_GUNTO:
	{
		Gun *g = b.gun >= 0 && b.gun < int(s_guns.size()) ? &s_guns[b.gun] : nullptr;
		CBaseEntity *pt = g ? (CBaseEntity *)g->tank : nullptr;
		const char *why = !g || !pt ? "gone" : !GunFree(b.gun, me) ? "taken" : now - b.since > 30.0f + (g->useAt - b.boardFrom).Length() / 100.0f ? "out of time"
			: (IsEnemyVisible() && GetEnemy() && (GetEnemy()->pev->origin - pev->origin).IsLengthLessThan(500.0f)) ? "someone close" : nullptr;
		if (why)
		{
			if (cv_bot_ls_trace.value > 0.0f && g)
			{
				CONSOLE_ECHO("ls_ride: %.1f %s gun: gave up (%s) - %.0f from its controls (dz %.0f), path %d (at %d), in area #%d, feet %.0f:", now, STRING(pev->netname), why, (g->useAt - pev->origin).Make2D().Length(),
					g->useAt.z - pev->origin.z, m_pathLength, m_pathIndex, GetLastKnownArea() ? GetLastKnownArea()->GetID() : 0, GetFeetZ());
				for (int i = Q_max(0, m_pathIndex - 2); i < m_pathLength && i < m_pathIndex + 6; i++)
					CONSOLE_ECHO(" #%d %.0f,%.0f,%.0f%s", m_path[i].area ? m_path[i].area->GetID() : 0, m_path[i].pos.x, m_path[i].pos.y, m_path[i].pos.z, m_path[i].ladder ? "L" : "");
				CONSOLE_ECHO("\n");
			}
			s_count.gunFails++;
			// (two bots that couldn't get on it - not one beaten to it or caught by someone close: nobody tries it again
			// this map; the guns are read again with the next map)
			bool reachFail = Q_strcmp(why, "taken") && Q_strcmp(why, "someone close");
			if (g && reachFail && ++g->fails >= 2)
				g->failUntil = 1.0e9f;
			b.noGunUntil = now + RANDOM_FLOAT(15.0f, 30.0f);
			if (b.gun >= 0 && b.gun < 16)
			{
				b.gunNoUntil[b.gun] = now + 60.0f;
				if (!Q_strcmp(why, "out of time") && b.gunMissed[b.gun] < 255)
					b.gunMissed[b.gun]++;
			}
			SetPhase(this, b, P_NONE, "gun: gave up on it");
			break;
		}
		CFuncTank *t = static_cast<CFuncTank *>(pt);
		if (t->LsController() == this)
		{
			g->fails = 0;
			s_count.gunMans++;
			b.gunSeenAt = now;
			SetPhase(this, b, P_GUN, "gun: on the mounted gun");
			break;
		}
		Vector at = g->useAt;
		CBaseEntity *pc = g->controls;
		float d = pc ? Q_max(0.0f, Dist2D(pev->origin, pc->pev->absmin, pc->pev->absmax)) : (at - pev->origin).Make2D().Length();
		b.spot = at;
		// (the nav point beside the controls first - up the tower, the ladder - by the path; then the last steps)
		float dStand = (g->standAt - pev->origin).Length();
		bool level = Q_fabs(g->standAt.z - pev->origin.z + 36.0f) < 50.0f;
		if (d > 120.0f || !level || dStand > 140.0f)
		{
			// (on its way by the path; a fight that dropped the path: a fresh one once it's over)
			if (!LsModeMove(g->standAt, true) && !IsAttacking() && !HasPath() && now >= b.ramPlanAt)
			{
				b.ramPlanAt = now + 2.0f;
				MoveTo(&g->standAt, FASTEST_ROUTE);
			}
			b.spot = g->standAt;
			b.move = dStand < 130.0f;	// (by it but not up yet: straight at it)
			break;
		}
		SetLookAt("Loner-Strike: the gun's controls", &at, PRIORITY_HIGH, 0.5f);
		b.move = d > 24.0f;
		b.walk = true;
		Vector dir = (at - EyePosition()).Normalize();
		UTIL_MakeVectors(pev->v_angle);
		if (d < 60.0f && DotProduct(dir, gpGlobals->v_forward) > 0.85f && now >= b.gunUseAt)
		{
			b.use = true;
			b.gunUseAt = now + 0.6f;
		}
		break;
	}
	case P_GUN:
	{
		Gun *g = b.gun >= 0 && b.gun < int(s_guns.size()) ? &s_guns[b.gun] : nullptr;
		CBaseEntity *pt = g ? (CBaseEntity *)g->tank : nullptr;
		CFuncTank *t = pt ? static_cast<CFuncTank *>(pt) : nullptr;
		if (!t || t->LsController() != this)
		{
			if (cv_bot_ls_trace.value > 0.0f && t)
				CONSOLE_ECHO("ls_ride: %.1f %s gun: lost it - %.0f from where it took it, weaponmodel %d, tank %d, hp %.0f\n", now, STRING(pev->netname),
					(pev->origin - t->LsUsePos()).Length(), int(pev->weaponmodel), m_pTank ? 1 : 0, pev->health);
			s_count.gunLeaves++;
			b.noGunUntil = now + RANDOM_FLOAT(20.0f, 40.0f);
			SetPhase(this, b, P_NONE, "gun: off it");
			break;
		}
		s_count.gunTime += gpGlobals->frametime;
		ResetStuckMonitor();
		b.gunFire = false;
		// (kept where it took it: the game lets go of a gunner 30 u off)
		b.spot = t->LsUsePos();
		b.move = (pev->origin - b.spot).Make2D().IsLengthGreaterThan(6.0f);
		b.walk = true;
		CBasePlayer *e = IsEnemyVisible() ? GetEnemy() : nullptr;
		if (e && LsModeLetsBe(e))
			e = nullptr;
		bool inArc = e && GunCovers(*g, e->pev->origin);
		if (inArc)
		{
			b.gunSeenAt = now;
			// (aimed at the body, led a little: the barrel follows the view at its own pace)
			Vector aim = e->pev->origin + e->pev->velocity * 0.15f;
			if (g->cannon)
				aim.z = e->pev->origin.z - 20.0f;	// (a shell at the feet: the blast does it)
			SetLookAt("Loner-Strike: on the gun", &aim, PRIORITY_UNINTERRUPTABLE, 0.3f, false, 2.0f);
			Vector fwd;
			UTIL_MakeVectorsPrivate(pt->pev->angles, fwd, nullptr, nullptr);
			Vector to = (aim - t->LsBarrel()).Normalize();
			float tol = 0.995f - 0.02f * (1.0f - (GetProfile() ? GetProfile()->GetSkill() : 0.5f));
			if (DotProduct(fwd, to) > tol && LsGunReloadLeft(pt) <= 0.0f && !FriendNearLine(this, t->LsBarrel(), e->pev->origin, 40.0f))
			{
				// (bursts: half a second or so on, a moment off)
				if (now >= b.gunBurstUntil + 0.25f)
					b.gunBurstUntil = now + RANDOM_FLOAT(0.4f, 0.9f);
				b.gunFire = g->cannon || now < b.gunBurstUntil;
				if (b.gunFire)
					s_count.gunShots++;
			}
		}
		else if (GetTimeSinceLastSawEnemy() < 6.0f && GunCovers(*g, GetLastKnownEnemyPosition()))
		{
			Vector at = GetLastKnownEnemyPosition() + Vector(0, 0, 40.0f);
			SetLookAt("Loner-Strike: watching from the gun", &at, PRIORITY_HIGH, 0.5f);
		}
		// off it: nothing in its arc for a while, someone close it can't swing round to, hurt with no one to shoot
		bool closeOut = e && !inArc && (e->pev->origin - pev->origin).IsLengthLessThan(400.0f);
		bool idle = now - b.gunSeenAt > 12.0f + 10.0f * (1.0f - LsAggro());
		bool hurtBlind = !inArc && now - b.hurtAt < 1.0f;
		{
			float hp = pev->health;
			if (hp < b.lastHp - 0.5f)
				b.hurtAt = now;
			b.lastHp = hp;
		}
		if (closeOut || idle || hurtBlind)
		{
			DetachTank();	// (lets go of it, the gun in hand again)
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_ride: %.1f %s gun: letting go (%s)\n", now, STRING(pev->netname), closeOut ? "someone close" : idle ? "nothing to shoot" : "hit from out of its arc");
		}
		break;
	}
		default:
			break;
		}
		return;
	}

	Mover &m = s_movers[b.mover];
	CBaseEntity *pM = m.ent;
	if (!pM || !Alive(m))
	{
		SetPhase(this, b, P_NONE, "ride: it's gone");
		return;
	}
	bool on = OnMover(this, m);
	if (on)
	{
		if (b.lastOn > 0.0f && now - b.lastOn < 1.0f)
			b.rodeDist += (pM->pev->origin - b.lastAt).Length();
		b.lastAt = pM->pev->origin;
		b.lastOn = now;
	}
	Vector mid = MoverMid(m);

	switch (b.phase)
	{
	case P_WAIT:
	{
		bool there = (pev->origin - b.boardFrom).Make2D().IsLengthLessThan(260.0f) && Q_fabs(pev->origin.z - b.boardFrom.z) < 120.0f;
		// (still a long way from the escape's ride, and its path takes another ride there - ze_jurassicpark4's car: that
		// one first)
		if (b.stay && !there && m_pathLength >= 2 && (pev->origin - b.boardFrom).IsLengthGreaterThan(1500.0f))
		{
			int take = -1;
			for (int i = Q_max(1, m_pathIndex - 1); i < m_pathLength && i <= m_pathIndex + 4 && take < 0; i++)
			{
				const CNavArea *A = m_path[i - 1].area, *B = m_path[i].area;
				if (m_path[i].ladder || A == B)
					continue;
				int k = LinkOf(B, A);
				if (k >= 0 && s_links[k].mover != b.mover && !GoesBack(this, k) && !s_movers[s_links[k].mover].stops[s_links[k].from].boardAt.empty() && (pev->origin - s_movers[s_links[k].mover].stops[s_links[k].from].boardAt[0]).IsLengthLessThan(900.0f))
					take = k;
			}
			if (take >= 0)
			{
				SetPhase(this, b, P_NONE, nullptr);
				Begin(this, b, take);
				break;
			}
		}
		// (an escape's ride gone slowly off, still close: run after it and on - ze_moon_palace_b3's train leaves at 64
		// a second; its rider back from pressing its button got to the stop a second late and was left behind)
		bool chase = b.stay && pM->pev->velocity.IsLengthLessThan(200.0f) && pM->pev->velocity.IsLengthGreaterThan(8.0f)
			&& Dist2D(pev->origin, pM->pev->absmin, pM->pev->absmax) < 400.0f && Q_fabs(pev->origin.z - (pM->pev->origin.z + m.stops[b.from].floor)) < 120.0f;
		// (one that crawls by a pad: only once it crawls - run at while it still flies in, over the lake, they ran into it)
		bool pad = m.cabin && m.stops[b.from].crawl;
		if (pad)
			chase = chase && pM->pev->velocity.IsLengthLessThan(40.0f);
		if (chase)
		{
			SetPhase(this, b, P_BOARD, "ride: after it, on");
			break;
		}
		// (a ferry: on as it comes in, all of them at once - a fall costs little, waiting for it to be right there let on
		// one or two a trip)
		bool ferry = false;
		if (m.ferry && there && !(m.stillSince > 0.0f && now - m.stillSince > 3.0f))	// (not one the map stopped: STAB BR-8)
		{
			Vector to = m.stops[b.from].origin - pM->pev->origin;
			float d = float(to.Length());
			ferry = d < 60.0f || (d < 170.0f && DotProduct(to, pM->pev->velocity) > 0.0f);
		}
		if (there && !pad && (AtStop(m, b.from, 24.0f) || ferry || PassingBy(this, m, b.from)))
		{
			SetPhase(this, b, P_BOARD, "ride: it's here, on");
			s_count.waits++;
			break;
		}
		if (on)
		{
			SetPhase(this, b, P_RIDE, "ride: on");
			break;
		}
		// (beside the stop, off its rails: a step back from where it comes)
		Vector lo, hi;
		BoxAt(m, m.stops[b.from].origin, &lo, &hi);
		Vector wait = b.boardFrom;
		// (a pad: half of them each side of where it crawls by)
		if (pad && b.from + 1 < int(m.stops.size()))
		{
			Vector leg = m.stops[b.from + 1].origin - m.stops[b.from].origin;
			leg.z = 0.0f;
			Vector dir = leg.Normalize(), across(-dir.y, dir.x, 0.0f);
			Vector at = m.stops[b.from].origin + leg * 0.5f + across * ((me & 1) ? 290.0f : -290.0f) + dir * (float((me / 2) % 5) * 40.0f - 80.0f);
			CNavArea *area = s_areas[m.stops[b.from].board[0]];
			area->GetClosestPointOnArea(&at, &wait);
		}
		Vector c = (lo + hi) * 0.5f;
		Vector away = (wait - c);
		away.z = 0;
		if (!pad && away.IsLengthGreaterThan(1.0f))
			wait = wait + away.Normalize() * 24.0f;
		b.spot = wait;
		b.move = (pev->origin - wait).Make2D().IsLengthGreaterThan(20.0f);
		// (far off: walked there on its own path)
		// (Zombie Escape: not while it holds with the pack on the long way there - waiting for them, covering them)
		if (((pev->origin - wait).Make2D().IsLengthGreaterThan(200.0f) || Q_fabs(pev->origin.z - wait.z) > 120.0f) && !(LsZeOn() && (m_lsZeHoldFor == 3 || m_lsZeHoldFor == 4)))
			LsModeMove(wait, true);
		if (!b.move)
		{
			Vector look = mid;
			SetLookAt("Loner-Strike: waiting for the ride", &look, PRIORITY_LOW, 0.5f);
		}
		// (it waits at another stop for a trigger: someone sets it going)
		// (the wait counts from getting there)
		if (!there)
			b.since = Q_max(b.since, now - 1.0f);
		float waited = now - b.since;
		// (an escape's ride is waited for longer: it comes when the map says; and it can be a long way off -
		// ze_blackmesa_cave's heli is 22,000 units of route away, the humans gave up on it on the way)
		if (waited > (b.stay ? 120.0f : 50.0f) || (b.joy && waited > 20.0f) || (!there && now - b.startedAt > (b.stay ? 460.0f : 90.0f)))
		{
			s_count.giveUps++;
			MarkBad(me, b.link);
			SetPhase(this, b, P_NONE, "ride: it isn't coming");
			DestroyPath();
		}
		break;
	}
	case P_BOARD:
	{
		if (on)
		{
			s_count.boardings++;
			b.fromZ = pev->origin.z;
			b.startedAt = now;
			if (b.joy)
				s_count.joyrides++;
			b.rodeDist = 0.0f;
			SetPhase(this, b, P_RIDE, "ride: on board");
			break;
		}
		// (it left without us)
		bool chase = b.stay && pM->pev->velocity.IsLengthLessThan(200.0f) && Dist2D(pev->origin, pM->pev->absmin, pM->pev->absmax) < 400.0f;
		if (m.cabin && m.stops[b.from].crawl && pM->pev->velocity.IsLengthGreaterThan(45.0f))
		{
			SetPhase(this, b, P_WAIT, "ride: missed it");
			break;
		}
		if (m.ferry)
		{
			// (gone past a jump: the next one)
			Vector to = m.stops[b.from].origin - pM->pev->origin;
			if (DotProduct(to, pM->pev->velocity) < 0.0f && to.IsLengthGreaterThan(130.0f))
			{
				SetPhase(this, b, P_WAIT, "ride: missed it");
				break;
			}
			// (stopped short of the dock by the map, or never got on: back to waiting, which has its timeouts - the edge
			// hold kept it at the edge till the round's rebuild. STAB BR-8)
			if ((m.stillSince > 0.0f && now - m.stillSince > 3.0f) || now - b.since > 15.0f)
			{
				SetPhase(this, b, P_WAIT, "ride: the ferry stopped short");
				break;
			}
		}
		else if (!AtStop(m, b.from, 48.0f) && pM->pev->velocity.IsLengthGreaterThan(30.0f) && !PassingBy(this, m, b.from, 120.0f) && !chase)
		{
			SetPhase(this, b, P_WAIT, "ride: missed it");
			break;
		}
		if (m.cabin && m.stops[b.from].crawl)
		{
			PadSteer(this, b, m, pM);
			if (now - b.since > 30.0f)
				SetPhase(this, b, P_WAIT, "ride: can't get in");
			break;
		}
		b.spot = mid + b.offset;
		b.move = true;
		// (a ferry still coming in: up to the edge, then on once it's a step off)
		// (a stop's box, where it'll be: up against the edge by it)
		Vector flo, fhi;
		BoxAt(m, m.stops[b.from].origin, &flo, &fhi);
		bool onWay = m.ferry && DotProduct(m.stops[b.from].origin - pM->pev->origin, pM->pev->velocity) > 0.0f;
		if (m.ferry && Dist2D(pev->origin, pM->pev->absmin, pM->pev->absmax) > (!onWay && pev->velocity.Make2D().IsLengthGreaterThan(180.0f) ? 80.0f : 36.0f))
		{
			b.spot = Vector(clamp(float(pev->origin.x), float(flo.x), float(fhi.x)), clamp(float(pev->origin.y), float(flo.y), float(fhi.y)), pev->origin.z);
			b.move = Dist2D(pev->origin, flo, fhi) > 22.0f;
			b.jump = false;
			// (up to the edge of the floor, not past it: where it docks can stand off the deck - the step to it was into
			// ze_dustwood_lb's pit, six riders at a time)
			if (b.move && cv_bot_ls_ride_ferry_edge.value > 0.0f && (pev->flags & FL_ONGROUND))
			{
				Vector dir = b.spot - pev->origin;
				dir.z = 0.0f;
				if (dir.IsLengthGreaterThan(1.0f))
				{
					dir = dir.Normalize();
					TraceResult tg;
					// (further ahead the faster it runs: it slides on a few steps once it stops)
					Vector ahead = pev->origin + dir * (28.0f + 0.15f * float(pev->velocity.Make2D().Length()));
					UTIL_TraceHull(ahead, ahead - Vector(0, 0, 40.0f), ignore_monsters, human_hull, ENT(pev), &tg);
					if (!tg.fStartSolid && tg.flFraction >= 1.0f)
						b.move = false;
				}
			}
			break;
		}
		// (a door shut across the way on - a lift's cage: whatever opens it, pressed)
		if (now >= b.gateCheckAt && now - b.since > 1.5f)
		{
			b.gateCheckAt = now + 1.0f;
			Vector to = mid + b.offset;
			to.z = pM->pev->origin.z + m.stops[b.from].floor + 36.0f;
			TraceResult tr;
			// (a crouched body's hull, not a line: a see-through volume a body walks through - a func_door made a light
			// effect with no player clipping (zhlt_noclip), ze_moon_palace_b3's `darklight` over its escape - stops a line
			// but not a hull, and was taken for a shut door to open)
			Vector from = pev->origin + Vector(0, 0, (pev->flags & FL_DUCKING) ? 0.0f : 18.0f);
			UTIL_TraceHull(from, to, ignore_monsters, head_hull, ENT(pev), &tr);
			CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			Q_snprintf(b.lastHit, sizeof(b.lastHit), "%s %.2f", pHit ? STRING(pHit->pev->classname) : "-", tr.flFraction);
			if (pHit && !Q_strncmp(STRING(pHit->pev->classname), "func_door", 9) && static_cast<CBaseToggle *>(pHit)->m_toggle_state == TS_AT_BOTTOM)
			{
				int si = OpenerOf(pHit, pev->origin);
				// (its opener already pressed - a button held in for its wait, the door opening on the map's own timer:
				// ze_moon_palace_b3's escape door opens 15 s after its button, the train goes at 22.5; the riders ran back
				// to the pressed button and were late. Waited for at the door instead, the try kept alive)
				CBaseEntity *pSw = si >= 0 ? (CBaseEntity *)s_switches[si].ent : nullptr;
				bool pressed = pSw && s_switches[si].kind == SW_USE && static_cast<CBaseToggle *>(pSw)->m_toggle_state != TS_AT_BOTTOM;
				// (Zombie Escape: the door's opener is the escape ride's own starter - when it's pressed is the pack's call
				// (ZeRideGoTime), not one rider's: moon's lone first human pressed it for the door with the rest far off)
				bool zeOwn = false;
				if (!pressed && si >= 0 && b.stay && LsZeOn())
					for (int s2 : m.starters)
						zeOwn = zeOwn || s2 == si;
				if (pressed || zeOwn)
				{
					b.since = Q_max(b.since, now - 6.0f);
					Q_snprintf(b.lastHit, sizeof(b.lastHit), "door, opener pressed");
				}
				else if (si >= 0 && (m.pressBy == 0 || m.pressBy == me || now > m.pressUntil))
				{
					m.pressBy = me;
					m.pressUntil = now + 20.0f;
					b.press = si;
					b.pressDoor = pHit;
					SetPhase(this, b, P_PRESS, "ride: a door shut in the way, opening it");
					break;
				}
			}
		}
		float top = pM->pev->origin.z + m.stops[b.from].floor;
		float d2 = (pev->origin - b.spot).Make2D().Length();
		b.jump = top > GetFeetZ() + 17.0f && d2 < 110.0f && (pev->flags & FL_ONGROUND);
		// (no room to stand where it gets on - ze_blackmesa_cave's heli cabin is 38 high: in crouched, and
		// kept crouched on board)
		if (now >= b.duckCheckAt)
		{
			b.duckCheckAt = now + 0.5f;
			TraceResult tr;
			// (the floor of it got onto from where it stands - a heli's cabin floor, not its roof)
			float onTop = top;
			float bestDz = 1.0e9f;
			for (float fl : m.floors)
			{
				float z = pM->pev->origin.z + fl;
				float dz = Q_fabs(z - GetFeetZ());
				if (dz < bestDz && z - GetFeetZ() < 44.0f)
				{
					bestDz = dz;
					onTop = z;
				}
			}
			top = onTop;
			Vector at(b.spot.x, b.spot.y, top + HalfHumanHeight + 1.0f);
			UTIL_TraceHull(at, at, ignore_monsters, human_hull, ENT(pev), &tr);
			bool standNo = tr.fStartSolid || tr.fAllSolid;
			bool crouchOk = false;
			if (standNo)
			{
				Vector at2(b.spot.x, b.spot.y, top + 18.0f + 1.0f);
				UTIL_TraceHull(at2, at2, ignore_monsters, head_hull, ENT(pev), &tr);
				crouchOk = !tr.fStartSolid && !tr.fAllSolid;
			}
			b.duck = standNo && crouchOk;
			if (b.duck && d2 < 110.0f)
				b.jump = false;
		}
		// (a ferry right there: walked on - a jump from a stand falls short)
		bool walkOn = m.ferry && !pev->velocity.Make2D().IsLengthGreaterThan(180.0f);
		// (but only onto it: with open air between the edge and it, the step was into the pit - ze_dustwood_lb's humans
		// walked off the deck as the platform came in, fell, and were teleported back to the start of the deck, five
		// trips in six. Coming in: held at the edge till it's there; going: jumped across while the gap's a jump)
		if (m.ferry && (pev->flags & FL_ONGROUND) && cv_bot_ls_ride_ferry_edge.value > 0.0f)
		{
			Vector dir = (b.spot - pev->origin);
			dir.z = 0.0f;
			if (dir.IsLengthGreaterThan(1.0f))
			{
				dir = dir.Normalize();
				TraceResult tg;
				Vector ahead = pev->origin + dir * (28.0f + 0.15f * float(pev->velocity.Make2D().Length()));
				UTIL_TraceHull(ahead, ahead - Vector(0, 0, 40.0f), ignore_monsters, human_hull, ENT(pev), &tg);
				CBaseEntity *pG = tg.pHit ? CBaseEntity::Instance(tg.pHit) : nullptr;
				bool open = !tg.fStartSolid && tg.flFraction >= 1.0f && !(pG && pG == pM);
				if (open)
				{
					float gap = Dist2D(pev->origin, pM->pev->absmin, pM->pev->absmax) - 16.0f;
					if (onWay || pM->pev->velocity.IsLengthLessThan(8.0f))
					{
						b.move = false;		// (on the edge: it closes the gap itself)
						walkOn = true;
						b.jump = false;
					}
					else if (gap < 90.0f)
					{
						walkOn = false;
						b.jump = true;
						b.hopAt = now;
					}
				}
			}
		}
		// (a gap between the floor and it - its rails' trench: jumped across at the edge, not walked into. On
		// ze_moon_palace_b3 the riders ran off the platform's edge into the trench and stood under the train till it went)
		if (!b.jump && !walkOn && (pev->flags & FL_ONGROUND) && Q_fabs(top - GetFeetZ()) < 44.0f && Dist2D(pev->origin, pM->pev->absmin, pM->pev->absmax) < 96.0f)
		{
			Vector dir = (b.spot - pev->origin);
			dir.z = 0.0f;
			if (dir.IsLengthGreaterThan(1.0f))
			{
				dir = dir.Normalize();
				TraceResult tg;
				Vector ahead = pev->origin + dir * 28.0f;
				UTIL_TraceHull(ahead, ahead - Vector(0, 0, 40.0f), ignore_monsters, human_hull, ENT(pev), &tg);
				CBaseEntity *pG = tg.pHit ? CBaseEntity::Instance(tg.pHit) : nullptr;
				bool onIt = pG && pG == pM;
				if (!tg.fStartSolid && tg.flFraction >= 1.0f && !onIt)
				{
					b.jump = true;
					b.hopAt = now;
				}
			}
		}
		// (held at its side - a sill, a heli's door lip half a man high: a crouch-jump over it)
		if (!b.jump && !m.ferry && now - b.since > 1.0f && d2 < 220.0f && (pev->flags & FL_ONGROUND) && pev->velocity.Make2D().IsLengthLessThan(40.0f)
			&& now - b.hopAt > 1.2f)
		{
			b.jump = true;
			b.hopAt = now;
		}
		b.airDuck = !(pev->flags & FL_ONGROUND) && now - b.hopAt < 1.0f;
		if (!m.ferry && now - b.since > (m.cabin && m.stops[b.from].crawl ? 30.0f : 8.0f) && !(m.pressBy && m.pressBy != me && now < m.pressUntil))
		{
			s_count.giveUps++;
			MarkBad(me, b.link);
			SetPhase(this, b, P_NONE, "ride: can't get on");
			DestroyPath();
		}
		break;
	}
	case P_RIDE:
	{
		if (!on)
		{
			// (in the air a moment - a bump, a jump: fine; off it for longer: fell off, or got off)
			if (now - b.lastOn > 0.6f)
			{
				Vector lo = pM->pev->absmin, hi = pM->pev->absmax;
				bool beside = Dist2D(pev->origin, lo, hi) < 40.0f && Q_fabs(pev->origin.z - b.fromZ) < 40.0f;
				if (!beside)
					s_count.falls++;
				SetPhase(this, b, P_NONE, beside ? "ride: stepped off" : "ride: fell off");
			}
			break;
		}
		// standing still in the middle, away from the edges
		b.spot = mid + b.offset;
		b.move = (pev->origin - b.spot).Make2D().IsLengthGreaterThan(b.spotTol);
		b.walk = true;
		ResetStuckMonitor();
		if (m.cabin && b.stay)
		{
			PadSteer(this, b, m, pM);
			break;
		}
		// (it waits here for a trigger: the starter, if it's in reach and it's time)
		int at = -1;
		for (size_t s = 0; s < m.stops.size(); s++)
			if (AtStop(m, int(s), 24.0f))
				at = int(s);
		if (at >= 0 && m.stops[at].trig && (b.link >= 0 || b.joy || b.stay) && at == b.from)
		{
			float waited = now - b.startedAt;
			int si = StarterInReach(m, EyePosition(), 150.0f);
			// (none in reach: the one aboard nearest a starter off to press it, once it's time)
			if (si < 0 && TimeToGo(m, waited) && LsZeRideGo(b.mover) && waited > (LsZeOn() ? 2.0f : 8.0f) && (m.pressBy == 0 || now > m.pressUntil))
			{
				int bestSi = -1;
				float bestD = 3000.0f;
				for (int s2 : m.starters)
				{
					const Switch &sw2 = s_switches[s2];
					float d = (sw2.at - pev->origin).Length();
					if (sw2.ent && sw2.kind != SW_WALK && d < bestD)
					{
						bestD = d;
						bestSi = s2;
					}
				}
				// (someone with nothing on near the starter sends them off - a rider gets off for it only
				// with another aboard, or after a long wait)
				int helper = 0;
				float helperD = 2500.0f;
				for (int i = 1; i <= gpGlobals->maxClients && bestSi >= 0; i++)
				{
					CBasePlayer *p2 = UTIL_PlayerByIndex(i);
					if (!p2 || !p2->IsBot() || !p2->IsAlive() || s_bot[i].phase != P_NONE || static_cast<CCSBot *>(p2)->IsAttacking()
						|| (LsZeOn() && LsZpSide(i) != LsZpSide(me)))
						continue;
					float d = (s_switches[bestSi].at - p2->pev->origin).Length();
					if (d < helperD)
					{
						helperD = d;
						helper = i;
					}
				}
				if (helper)
				{
					RBot &h = s_bot[helper];
					h.mover = b.mover;
					h.from = b.from;
					h.to = -1;
					h.link = -1;
					h.press = bestSi;
					h.helper = true;
					h.joy = false;
					h.stay = false;
					m.pressBy = helper;
					m.pressUntil = now + 25.0f;
					SetPhase(static_cast<CCSBot *>(UTIL_PlayerByIndex(helper)), h, P_PRESS, "ride: sending them off");
					break;
				}
				bool nearest = bestSi >= 0 && (m.riders >= 2 || waited > (LsZeOn() ? 5.0f : 40.0f));
				for (int i = 1; i <= gpGlobals->maxClients && nearest; i++)
				{
					CBasePlayer *p2 = UTIL_PlayerByIndex(i);
					if (i != me && p2 && p2->IsAlive() && s_bot[i].phase == P_RIDE && s_bot[i].mover == b.mover
						&& (s_switches[bestSi].at - p2->pev->origin).IsLengthLessThan(bestD))
						nearest = false;
				}
				if (nearest)
				{
					m.pressBy = me;
					m.pressUntil = now + 25.0f;
					b.press = bestSi;
					SetPhase(this, b, P_PRESS, "ride: off to set it going");
					break;
				}
			}
			if (si >= 0 && TimeToGo(m, waited))
			{
				const Switch &sw = s_switches[si];
				Vector at2 = sw.at;
				SetLookAt("Loner-Strike: starting the ride", &at2, PRIORITY_HIGH, 0.5f);
				Vector dir = (sw.at - EyePosition()).Normalize();
				UTIL_MakeVectors(pev->v_angle);
				if (DotProduct(dir, gpGlobals->v_forward) > 0.97f)
				{
					if (sw.kind == SW_USE)
						b.use = true;
					else if (sw.kind == SW_SHOOT)
					{
						if (IsUsingKnife() || IsUsingGrenade())
							EquipBestWeapon(MUST_EQUIP);
						PrimaryAttack();
					}
				}
			}
		}
		// getting off: at the stop it's going to, still (or passing it, for one that never stops)
		if (b.stay)
			break;
		float rode = now - b.startedAt;
		// (on one by chance: off at the end that's further on)
		if (m.ferry && b.link < 0 && m.stops.size() == 2 && !m.stops[0].board.empty() && !m.stops[1].board.empty())
		{
			float LsZeLeftAt(const Vector &pos);
			float l0 = LsZeLeftAt(m.stops[0].boardAt[0]), l1 = LsZeLeftAt(m.stops[1].boardAt[0]);
			Vector esc;
			if (LsZeEscapeAt(&esc))
			{
				l0 = (m.stops[0].boardAt[0] - esc).Length();
				l1 = (m.stops[1].boardAt[0] - esc).Length();
			}
			int want = l1 >= 0.0f && (l0 < 0.0f || l1 < l0) ? 1 : 0;
			if ((pM->pev->origin - m.stops[want].origin).IsLengthLessThan(48.0f))
			{
				b.to = want;
				b.exitArea = m.stops[want].board[0];
				SetPhase(this, b, P_EXIT, "ride: a stop, off");
				break;
			}
		}
		bool ferryIn = m.ferry && b.link >= 0 && b.to >= 0 && b.to < int(m.stops.size()) && (pM->pev->origin - m.stops[b.to].origin).IsLengthLessThan(48.0f);
		if ((b.link >= 0 && at == b.to) || ferryIn)
		{
			SetPhase(this, b, P_EXIT, "ride: our stop, off");
			break;
		}
		if (b.link < 0 && !b.joy && at >= 0 && at != b.from && rode > 1.0f && !m.stops[at].board.empty())
		{
			b.to = at;
			b.exitArea = m.stops[at].board[0];
			SetPhase(this, b, P_EXIT, "ride: a stop, off");
			break;
		}
		if (b.joy && b.rodeDist > 300.0f && at == b.to)
		{
			SetPhase(this, b, P_EXIT, "ride: round again, off");
			break;
		}
		// (one that never stops: off as it goes past the stop, moving; a joyride after a lap or so)
		if (b.joy && b.rodeDist > 1500.0f && b.to >= 0 && !m.stops[b.to].board.empty())
		{
			Vector lo, hi;
			BoxAt(m, m.stops[b.to].origin, &lo, &hi);
			const Vector &ex = m.stops[b.to].boardAt[0];
			if (Dist2D(ex, pM->pev->absmin, pM->pev->absmax) < 64.0f && Q_fabs(ex.z - GetFeetZ()) < 40.0f)
			{
				SetPhase(this, b, P_EXIT, "ride: passing the stop, off");
				break;
			}
		}
		// (a joyride that never got going)
		if (b.joy && b.rodeDist < 50.0f && rode > 45.0f)
		{
			SetPhase(this, b, P_EXIT, "ride: it never went, off");
			break;
		}
		// (on one that's going nowhere - found standing on it, or the ride never came to its stop)
		bool still = pM->pev->velocity.IsLengthLessThan(5.0f);
		if ((!b.joy && !b.stay && b.link < 0 && still && now - b.since > 4.0f && (m.stops.empty() || at < 0 || !m.stops[at].trig || m.starters.empty()))
			|| (rode > 120.0f && !b.joy))
		{
			if (rode > 120.0f)
			{
				s_count.giveUps++;
				MarkBad(me, b.link);
			}
			SetPhase(this, b, P_NONE, "ride: it's going nowhere, off");
			break;
		}
		break;
	}
	case P_EXIT:
	{
		int ea = b.exitArea;
		if (ea < 0 || ea >= int(s_areas.size()))
		{
			SetPhase(this, b, P_NONE, nullptr);
			break;
		}
		Vector close;
		s_areas[ea]->GetClosestPointOnArea(&pev->origin, &close);
		// (a step into the area, not its very edge)
		Vector in = *s_areas[ea]->GetCenter() - close;
		in.z = 0;
		if (in.IsLengthGreaterThan(24.0f))
			close = close + in.Normalize() * 24.0f;
		b.spot = close;
		b.move = true;
		b.jump = false;
		// (off one that won't wait: at a run, over the last of the gap)
		if (m.ferry)
		{
			b.walk = false;
			b.jump = on && Dist2D(pev->origin, s_areas[ea]->GetExtent()->lo, s_areas[ea]->GetExtent()->hi) < 64.0f && Dist2D(pev->origin, s_areas[ea]->GetExtent()->lo, s_areas[ea]->GetExtent()->hi) > 20.0f;
		}
		if (!on && (pev->flags & FL_ONGROUND))
		{
			bool right = Dist2D(pev->origin, s_areas[ea]->GetExtent()->lo, s_areas[ea]->GetExtent()->hi) < 48.0f;
			if (right || (pev->origin - close).IsLengthLessThan(120.0f))
			{
				s_count.rides++;
				s_count.rightStop++;
			}
			else
				s_count.wrongStop++;
			SetPhase(this, b, P_NONE, "ride: off");
			// (the way it was on led to the ferry: a new one)
			if (m.ferry && LsZpSide(entindex()) == LS_ZP_HUMAN)
			{
				s_offMover[entindex()] = b.mover;
				s_offAt[entindex()] = now;
				DestroyPath();
				Idle();
			}
			if (b.joy)
				b.noJoyUntil = now + RANDOM_FLOAT(30.0f, 60.0f);
			break;
		}
		if (now - b.since > 5.0f)
		{
			// (couldn't step off: back on, and the next stop)
			SetPhase(this, b, P_RIDE, "ride: couldn't get off");
			b.link = -1;
			b.joy = false;
			b.startedAt = now;
		}
		break;
	}
	case P_GETIN:
	{
		CFuncVehicle *v = VehOf(m);
		if (v && LsVehWrecked(v))
		{
			SetPhase(this, b, P_NONE, "drive: it's wrecked");
			b.haveGoal = false;
			break;
		}
		if (!v || (v->m_pDriver && v->m_pDriver != this) || now - b.since > 15.0f)
		{
			if (v && cv_bot_ls_trace.value > 0.0f)
			{
				Vector at = ControlsSpot(v);
				float zOver = 0.0f;
				bool over = OverControls(v, this, &zOver);
				CONSOLE_ECHO("ls_ride: %.1f %s drive: couldn't get in - %s, %.0f off the controls, feet %.0f vs floor %.0f, on it %d, on its controls %d (over them %d, %.0f too high, ducked %d; local %.0f %.0f %.0f)\n", now,
					STRING(pev->netname), v->m_pDriver && v->m_pDriver != this ? "someone's driving it" : "timed out", (pev->origin - at).Make2D().Length(), GetFeetZ(), at.z,
					int(on), int(v->OnControls(pev)), int(over), zOver, int((pev->flags & FL_DUCKING) != 0),
					LocalToControls(v, pev->origin).x, LocalToControls(v, pev->origin).y, LocalToControls(v, pev->origin).z);
			}
			s_count.driveFails++;
			if (v && !(v->m_pDriver && v->m_pDriver != this))
			{
				ShunKart(b.mover, 60.0f);
			}
			SetPhase(this, b, P_NONE, "drive: couldn't get in");
			b.haveGoal = false;
			b.noDriveUntil = now + 20.0f;
			break;
		}
		if (m_afPhysicsFlags & PFLAG_ONTRAIN)
		{
			if (b.hopState >= 3)
				s_hop.ins++;
			b.hopState = 0;
			s_hop.getInTime += now - b.since;
			s_count.getIns++;
			s_count.drives++;
			b.lastVehAt = v->pev->origin;
			b.goalBest = 1.0e9f;
			b.goalBestAt = now;
			b.riderWaitSince = -1.0f;
			SetPhase(this, b, P_DRIVE, "drive: at the wheel");
			break;
		}
		// (landed in another free one on the way - a kart map's drop: that one)
		{
			int under = MoverUnder(this);
			// (not one it was given up on: standing on a kart's nose it couldn't get into, a racer took it again from under
			// its feet after every other choice, five times running)
			if (under >= 0 && under != b.mover && s_movers[under].kind == K_VEHICLE && !Taken(under, me) && !Shunned(under, me))
			{
				s_movers[b.mover].heading = Q_max(0, s_movers[b.mover].heading - 1);
				b.mover = under;
				s_movers[under].heading++;
				b.since = now;
				break;
			}
		}
		Vector at = ControlsSpot(v);
		b.spot = at;
		float d2 = (pev->origin - at).Make2D().Length();
		if (d2 > 250.0f)
		{
			Vector go = at;
			CNavArea *ga = TheNavAreaGrid.GetNearestNavArea(&at, true);
			if (ga)
				ga->GetClosestPointOnArea(&at, &go);
			LsModeMove(go, true);
			break;
		}
		// (2.0.1: near it and not in it - a planned hop into the seat, the keys in LsRideDrive; a miss marks that way and
		// plans again; nothing that flies: as before, round its end and a crouch-jump at the seat)
		if (b.hopFor != b.mover)
		{
			b.hopFor = b.mover;
			b.hopBad = 0;
			b.hopState = 0;
		}
		if (!LsRaceOff(131072) && !(on && v->OnControls(pev)))
		{
			if (b.hopState == 4 || (b.hopState == 3 && now - b.hopJumpAt > 1.5f))
			{
				s_hop.misses++;
				b.hopBad |= 1u << b.hopK;
				b.hopState = 0;
				b.hopPlanAt = now + 0.2f;
				if (cv_bot_ls_trace.value > 0.0f)
				{
					Vector l = LocalToControls(v, pev->origin);
					CONSOLE_ECHO("ls_ride: %.1f %s drive: the hop missed (way %d, %.0f u/s) - down at local %.0f %.0f %.0f, on it %d\n", now, STRING(pev->netname), b.hopK, b.hopV, l.x, l.y, l.z, int(on));
				}
			}
			if (b.hopState == 0 && !on && d2 < 180.0f && now >= b.hopPlanAt)
			{
				b.hopPlanAt = now + 1.0f;
				if (PlanHop(this, v, b))
				{
					b.hopState = 1;
					b.hopSince = now;
					s_hop.tries++;
				}
			}
			if (b.hopState >= 1)
			{
				if (now - b.hopSince > 6.0f)
				{
					b.hopBad |= 1u << b.hopK;
					b.hopState = 0;
				}
				else
				{
					b.move = false;
					break;
				}
			}
		}
		b.move = !(on && v->OnControls(pev));
		b.walk = d2 < 80.0f;
		// (beside it, off its side - karts parked side by side in a start room's row, 8 units apart: walking straight at the
		// seat runs into the next kart's body for 15 s (21 of 60 failed get-ins at 16 bots). Round to its front or back first,
		// whichever end is open and nearer, then in along it)
		if (!on && d2 > 40.0f && !LsRaceOff(32768))
		{
			Vector l = LocalToControls(v, pev->origin) - (v->m_controlMins + v->m_controlMaxs) * 0.5f;
			if (Q_fabs(l.y) > Q_max(v->m_width, 48.0f) * 0.5f + 8.0f)
			{
				UTIL_MakeVectors(v->pev->angles);
				Vector fwd = gpGlobals->v_forward;
				fwd.z = 0.0f;
				fwd = fwd.Normalize();
				float reach = Q_max(v->m_length, 64.0f) * 0.5f + 36.0f;
				for (int tryEnd = 0; tryEnd < 2; tryEnd++)
				{
					float sgn = (l.x >= 0.0f) == (tryEnd == 0) ? 1.0f : -1.0f;
					Vector ap = at + fwd * (sgn * reach);
					ap.z = at.z + 37.0f;
					TraceResult tr;
					UTIL_TraceHull(ap, ap, dont_ignore_monsters, human_hull, edict(), &tr);
					if (tr.fStartSolid || tr.fAllSolid)
						continue;
					UTIL_TraceLine(ap, at + Vector(0, 0, 37.0f), ignore_monsters, ignore_glass, v->edict(), &tr);
					if (tr.flFraction < 1.0f)
						continue;
					b.spot = ap;
					b.walk = false;
					break;
				}
			}
		}
		// (on it, over the controls, too tall for them: crouched)
		{
			float zOver = 0.0f;
			if (on && !v->OnControls(pev) && OverControls(v, this, &zOver) && zOver > 0.0f)
			{
				b.duck = true;
				b.move = false;
				// (standing on the body beside the seat - over the controls' edge, on the hull, a crouch still too high: it
				// stopped there and crouched for 15 s, every time. Along to the seat's middle, crouched, and if that doesn't drop it
				// in, down into the seat as a person slides in)
				if (!LsRaceOff(8192))
				{
					float off = (pev->origin - at).Make2D().Length();
					if (off > 4.0f)
					{
						b.move = true;
						b.walk = true;
					}
					if (b.highSince < 0.0f)
						b.highSince = now;
					// (still too high after 1.5 s: a crouched hop toward the seat's middle, as a person drops into it - it was
					// set down in the seat before, which nobody can do)
					if (now - b.highSince > 1.5f && now >= b.snapAt)
					{
						b.snapAt = now + 1.0f;
						b.climbUntil = now + 0.6f;
						s_count.slides++;
						if (cv_bot_ls_trace.value > 0.0f)
							CONSOLE_ECHO("ls_ride: %.1f %s drive: a crouched hop toward the seat (%.0f too high, %.0f off)\n", now, STRING(pev->netname), zOver, off);
					}
				}
			}
			else
				b.highSince = -1.0f;
		}
		// (up into it: a hop when it's higher than a step, or when walking at it gets nowhere - a kart's sides)
		b.jump = !on && d2 < 100.0f && (pev->flags & FL_ONGROUND) && (at.z > GetFeetZ() + 17.0f || (now - b.since > 2.0f && int((now - b.since) * 2.0f) % 2 == 0));
		// (right by it and still not on - a motorbike's narrow seat, a high side: up onto it, as a person climbs on)
		// (it was set down on the floor or in the seat here - nobody can do that: a running crouch-jump at the seat, held ducked
		// where a body only fits crouched - under a kart's roll bar - as a person climbs or ducks in; a few goes, then the
		// get-in's own time limit lets it go)
		if (!on && d2 < 130.0f && now - b.since > 2.5f && now >= b.snapAt)
		{
			b.snapAt = now + 1.5f;
			b.climbUntil = now + 0.8f;
			s_count.snaps++;
		}
		// (the way in it already picked - round a parked neighbour's end, along to the seat - stays; the hop is only when it's
		// right at the seat)
		if (now < b.climbUntil && !(on && v->OnControls(pev)))
		{
			b.move = true;
			b.walk = false;
			b.jump = (pev->flags & FL_ONGROUND) && (d2 < 70.0f || pev->velocity.Make2D().IsLengthLessThan(60.0f));
			b.airDuck = !(pev->flags & FL_ONGROUND);
		}
		else
			b.airDuck = false;
		// (on its controls: the use key, pressed and let go - and kept crouched while it's pressed: in a kart's seat a body is
		// only on the controls crouched (32 deep), and letting the crouch go each think stood it up out of them as the key went
		// down - on the controls, ducked, for 15 s, and timed out)
		if (on && v->OnControls(pev))
		{
			if (!LsRaceOff(131072))
				b.duck = b.duck || (pev->flags & FL_DUCKING) != 0;
			if (now >= b.useNext)
			{
				b.use = true;
				b.useNext = now + 0.4f;
			}
		}
		break;
	}
	case P_DRIVE:
	{
		CFuncVehicle *v = VehOf(m);
		if (!v)
		{
			SetPhase(this, b, P_NONE, "drive: it's gone");
			break;
		}
		ResetStuckMonitor();
		s_count.driven += (v->pev->origin - b.lastVehAt).Length();
		b.lastVehAt = v->pev->origin;
		if (LsVehWrecked(v))
		{
			s_count.wrecked++;
			b.haveGoal = false;
			b.backTo = -1;
			SetPhase(this, b, P_NONE, "drive: wrecked, out");
			break;
		}
		if (!(m_afPhysicsFlags & PFLAG_ONTRAIN))
		{
			// (bumped off the wheel - a jump, a knock: back on it, or off it altogether)
			if (now - b.lastOn > 1.0f)
			{
				s_count.thrownOff++;
				if (b.air)
				{
					b.air = false;
					s_count.jumpThrown++;
					if (cv_bot_ls_trace.value > 0.0f)
						CONSOLE_ECHO("ls_ride: %.1f %s jump: thrown off in the air at %.0f %.0f %.0f\n", now, STRING(pev->netname), pev->origin.x, pev->origin.y, pev->origin.z);
				}
				SetPhase(this, b, P_NONE, "drive: thrown out");
				break;
			}
			if (on)
			{
				b.phase = P_GETIN;
				b.since = now;
			}
			break;
		}
		// (a fight's call: out to fight, a run at someone, away)
		if (VcDrive(this, b, v, now))
			break;
		// (hung on a seam or a lip - a trapdoor's edge, the ring lane's lip: neither gas nor backing moves it - out now, and
		// into another kart, not this one)
		// (2.0.1, a race on a narrow stretch: no getting out - an empty kart left there blocks the lane for everyone behind it.
		// Backed off longer with the wheel the other way, and on trying)
		if ((b.hung || b.stuckTimes >= 8) && LsRaceOn() && LsRaceNew(this) && LsRaceLineRoom(this) < 160.0f)
		{
			b.hung = false;
			b.stuckTimes = 0;
			b.reverseUntil = now + RANDOM_FLOAT(1.2f, 2.0f);
			b.reverseSteer = -b.lastErr;
			break;
		}
		if (b.hung)
		{
			b.hung = false;
			b.stuckTimes = 0;
			ShunKart(b.mover, 60.0f);
			b.noKartUntil = now + 1.0f;
			s_count.abandoned++;
			SetPhase(this, b, P_GETOUT, "drive: hung, out (and another one)");
			break;
		}
		// (wedged: backing out over and over without getting anywhere - out, on foot for a while)
		if (b.stuckTimes >= 8)
		{
			b.stuckTimes = 0;
			b.noKartUntil = now + RANDOM_FLOAT(20.0f, 35.0f);
			s_count.abandoned++;
			SetPhase(this, b, P_GETOUT, "drive: wedged, out and on foot");
			break;
		}
		// (no nearer its goal in 20 s - back and forth in a corner, round and round: the wheel given up, on foot a while.
		// de_crazytank's drivers rocked 40 s in one spot, the goal 2700 off the whole time)
		if (b.riderWaitSince >= 0.0f)
			b.goalBestAt = now;
		if (b.haveGoal && b.vmode != VM_RAM && b.riderWaitSince < 0.0f && !LsRaceOn())
		{
			float dGoal = (b.driveGoal - v->pev->origin).Make2D().Length();
			if (dGoal < b.goalBest - 150.0f || b.goalBestAt > now || now - b.goalBestAt > 60.0f)
			{
				b.goalBest = dGoal;
				b.goalBestAt = now;
			}
			else if (now - b.goalBestAt > 20.0f)
			{
				b.goalBest = 1.0e9f;
				b.goalBestAt = now;
				b.stuckTimes = 0;
				b.noKartUntil = now + RANDOM_FLOAT(20.0f, 35.0f);
				s_count.abandoned++;
				SetPhase(this, b, P_GETOUT, "drive: getting nowhere, out and on foot");
				break;
			}
		}
		bool arrived = b.haveGoal && b.vmode != VM_RAM && (b.driveGoal - v->pev->origin).Make2D().IsLengthLessThan(160.0f);
		if (arrived && !b.driveStay)
		{
			s_count.arrivals++;
			b.haveGoal = false;
			SetPhase(this, b, P_GETOUT, "drive: there, out");
			break;
		}
		if (!b.driveStay && b.driveUntil > 0.0f && now > b.driveUntil)
		{
			b.haveGoal = false;
			SetPhase(this, b, P_GETOUT, "drive: enough, out");
			break;
		}
		if (!b.haveGoal)
		{
			SetPhase(this, b, P_GETOUT, "drive: nowhere to go");
			break;
		}
		if (cv_bot_ls_trace.value > 0.0f && now >= b.traceAt && !b.route.empty())
		{
			b.traceAt = now + (cv_bot_ls_trace.value > 1.5f ? 0.5f : 2.0f);
			int ri = Q_min(b.routeAt, int(b.route.size()) - 1);
			Vector2D nz = Nose(v);
			CONSOLE_ECHO("ls_ride: %.1f %s drive: at %.0f %.0f speed %.0f wheel %d, point %d/%d %.0f off, err %.0f, goal %.0f off; yaw %.0f nose %.0f vel %.0f avel %.0f\n", now,
				STRING(pev->netname), v->pev->origin.x, v->pev->origin.y, v->pev->speed, v->m_iTurnAngle, b.routeAt, int(b.route.size()),
				(b.route[ri] - v->pev->origin).Make2D().Length(), b.lastErr, (b.driveGoal - v->pev->origin).Make2D().Length(), v->pev->angles.y,
				atan2(nz.y, nz.x) * 180.0 / M_PI, atan2(v->pev->velocity.y, v->pev->velocity.x) * 180.0 / M_PI, v->pev->avelocity.y);
		}
		// (the way there: planned from where it is, again now and then or when it's strayed off it)
		bool strayed = !b.route.empty() && b.routeAt < int(b.route.size()) && (b.route[b.routeAt] - v->pev->origin).Make2D().IsLengthGreaterThan(450.0f);
		if (b.vmode == VM_RAM)
			strayed = false;	// (a ram goes straight at them: VcDrive)
		if ((b.route.empty() || now >= b.planAt || strayed) && b.vmode != VM_RAM)
		{
			b.planAt = now + (strayed ? 1.0f : 6.0f);
			if (PlanDrive(v, b.driveGoal, b.route))
			{
				b.routeAt = 0;
				// (a drive of its own to somewhere it can't drive to: as near as it gets)
				if (!b.driveStay && (b.route.back() - b.driveGoal).IsLengthGreaterThan(200.0f))
				{
					b.driveGoal = b.route.back();
					// (and that's right here - nowhere it can drive to that way: somewhere far it can reach instead)
					if ((b.driveGoal - v->pev->origin).Make2D().IsLengthLessThan(450.0f) && b.vmode != VM_RAM)
					{
						std::vector<Vector> r2;
						for (int tries = 0; tries < 6; tries++)
						{
							CNavArea *a = s_areas[RANDOM_LONG(0, int(s_areas.size()) - 1)];
							if (GhostOf(a) >= 0 || (*a->GetCenter() - v->pev->origin).IsLengthLessThan(1000.0f))
								continue;
							if (PlanDrive(v, *a->GetCenter(), r2) && (r2.back() - v->pev->origin).Make2D().IsLengthGreaterThan(800.0f))
							{
								b.route = r2;
								b.driveGoal = r2.back();
								break;
							}
						}
					}
				}
			}
			else if (b.route.empty())
			{
				b.route.push_back(b.driveGoal);
				b.routeAt = 0;
			}
		}
		break;
	}
	case P_GETOUT:
	{
		CFuncVehicle *v = VehOf(m);
		if (!v || now - b.since > 6.0f)
		{
			if (v && (m_afPhysicsFlags & PFLAG_ONTRAIN))
				s_count.driveFails++;
			SetPhase(this, b, P_NONE, nullptr);
			b.noDriveUntil = now + RANDOM_FLOAT(30.0f, 60.0f);
			break;
		}
		if (m_afPhysicsFlags & PFLAG_ONTRAIN)
		{
			if (Q_fabs(v->pev->speed) < 60.0f && now >= b.useNext)
			{
				b.use = true;
				b.useNext = now + 0.4f;
			}
			break;
		}
		if (!on)
		{
			s_count.getOuts++;
			SetPhase(this, b, P_NONE, "drive: out");
			b.noDriveUntil = now + RANDOM_FLOAT(30.0f, 60.0f);
			break;
		}
		// (off the side, onto the ground)
		UTIL_MakeVectors(v->pev->angles);
		Vector side = v->pev->origin + gpGlobals->v_right * (Q_max(v->m_width, 48.0f) * 0.5f + 48.0f);
		CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&side, true);
		Vector to = side;
		if (a)
			a->GetClosestPointOnArea(&side, &to);
		b.spot = to;
		b.move = true;
		break;
	}
	case P_PASSTO:
	{
		CFuncVehicle *v = VehOf(m);
		CBasePlayer *d = v ? DriverOfVeh(v) : nullptr;
		if (!v || LsVehWrecked(v) || !d || d->m_iTeam != m_iTeam || now - b.since > 15.0f || Q_fabs(v->pev->speed) > 200.0f)
		{
			s_count.passFails++;
			b.noPassUntil = now + RANDOM_FLOAT(15.0f, 30.0f);
			SetPhase(this, b, P_NONE, "ride along: missed it");
			break;
		}
		if (on)
		{
			s_count.passBoards++;
			b.passStillSince = -1.0f;
			SetPhase(this, b, P_PASS, "ride along: on");
			break;
		}
		Vector at = PassSpot(v, b);
		b.spot = at;
		float d2 = (pev->origin - at).Make2D().Length();
		if (d2 > 200.0f)
		{
			Vector go = at;
			CNavArea *ga = TheNavAreaGrid.GetNearestNavArea(&at, true);
			if (ga)
				ga->GetClosestPointOnArea(&at, &go);
			LsModeMove(go, true);
			break;
		}
		b.move = true;
		b.walk = d2 < 80.0f;
		b.jump = d2 < 100.0f && (pev->flags & FL_ONGROUND) && at.z > GetFeetZ() + 17.0f;
		// (a running crouch-jump up onto it, as a person climbs on - it was set down on its floor here)
		if (d2 < 130.0f && now - b.since > 2.0f && now >= b.snapAt && Q_fabs(v->pev->speed) < 60.0f)
		{
			b.snapAt = now + 1.5f;
			b.climbUntil = now + 0.8f;
			s_count.snaps++;
		}
		if (now < b.climbUntil)
		{
			b.walk = false;
			b.jump = (pev->flags & FL_ONGROUND) != 0;
			b.airDuck = !(pev->flags & FL_ONGROUND);
		}
		else
			b.airDuck = false;
		break;
	}
	case P_PASS:
	{
		CFuncVehicle *v = VehOf(m);
		if (!v || LsVehWrecked(v))
		{
			s_count.passOffs++;
			SetPhase(this, b, P_NONE, "ride along: it's gone");
			break;
		}
		if (!on)
		{
			if (now - b.lastOn > 1.0f)
			{
				s_count.passOffs++;
				b.noPassUntil = now + RANDOM_FLOAT(10.0f, 20.0f);
				SetPhase(this, b, P_NONE, "ride along: off it");
			}
			break;
		}
		ResetStuckMonitor();
		s_count.passTime += gpGlobals->frametime;
		if (IsEnemyVisible())
		{
			s_count.passFight += gpGlobals->frametime;
			if (pev->button & IN_ATTACK)
				s_count.passFire += gpGlobals->frametime;
		}
		CBasePlayer *d = DriverOfVeh(v);
		bool still = Q_fabs(v->pev->speed) < 30.0f;
		if (!still)
			b.passStillSince = -1.0f;
		else if (b.passStillSince < 0.0f)
			b.passStillSince = now;
		// off: the driver's gone and it's stopped, or it's stopped with someone close to fight
		CBasePlayer *e = IsEnemyVisible() ? GetEnemy() : nullptr;
		bool fightNear = e && still && (e->pev->origin - pev->origin).IsLengthLessThan(350.0f);
		if ((!d && still && now - b.passStillSince > 1.5f) || fightNear || (still && b.passStillSince > 0.0f && now - b.passStillSince > 12.0f))
		{
			s_count.passOffs++;
			b.noPassUntil = now + RANDOM_FLOAT(20.0f, 40.0f);
			// (off the side, onto the ground: a step out and the usual moves)
			UTIL_MakeVectors(v->pev->angles);
			Vector side = v->pev->origin + gpGlobals->v_right * ((b.passOffY >= 0.0f ? -1.0f : 1.0f) * (Q_max(v->m_width, 48.0f) * 0.5f + 48.0f));
			CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&side, true);
			Vector to = side;
			if (a)
				a->GetClosestPointOnArea(&side, &to);
			SetPhase(this, b, P_NONE, fightNear ? "ride along: off to fight" : "ride along: off");
			LsModeMove(to, true);
			break;
		}
		// (kept on its spot, the rest is the fight's: it shoots as usual)
		Vector at = PassSpot(v, b);
		b.spot = at;
		b.move = (pev->origin - at).Make2D().IsLengthGreaterThan(14.0f);
		b.walk = true;
		break;
	}
	case P_PRESS:
	{
		CBaseEntity *pDoor = b.pressDoor;
		bool doorOpen = pDoor && static_cast<CBaseToggle *>(pDoor)->m_toggle_state != TS_AT_BOTTOM;
		if (b.press < 0 || b.press >= int(s_switches.size()) || !AtStop(m, b.from, 48.0f) || now - b.since > 25.0f || doorOpen || LsZeRideCalled(b.mover))
		{
			b.pressDoor = nullptr;
			if (m.pressBy == me)
				m.pressBy = 0;
			b.press = -1;
			if (b.helper)
			{
				b.helper = false;
				SetPhase(this, b, P_NONE, "ride: sent them off");
				break;
			}
			SetPhase(this, b, P_WAIT, "ride: back to the stop");
			break;
		}
		const Switch &sw = s_switches[b.press];
		Vector at = sw.at;
		float d = (at - EyePosition()).Length();
		if (d > 140.0f)
		{
			CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&at, true);
			Vector go = at;
			if (area)
				area->GetClosestPointOnArea(&at, &go);
			LsModeMove(go, true);
			break;
		}
		SetLookAt("Loner-Strike: setting the ride going", &at, PRIORITY_HIGH, 0.5f);
		b.spot = at;
		b.move = d > 60.0f;
		Vector dir = (at - EyePosition()).Normalize();
		UTIL_MakeVectors(pev->v_angle);
		if (DotProduct(dir, gpGlobals->v_forward) > 0.97f)
		{
			if (sw.kind == SW_USE)
				b.use = true;
			else
			{
				if (IsUsingKnife() || IsUsingGrenade())
					EquipBestWeapon(MUST_EQUIP);
				PrimaryAttack();
			}
		}
		break;
	}
	default:
		break;
	}
}

// After the state machine: nothing pulls it off the ride (stuck checks, path following - the
// moves are set each command, LsRideDrive)
void CCSBot::LsRidePostUpdate()
{
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS || s_bot[me].phase == P_NONE)
		return;
	ResetStuckMonitor();
}

bool LsRideBusy(CBasePlayer *bot)
{
	int me = bot->entindex();
	return me >= 1 && me <= MAX_CLIENTS && s_bot[me].phase != P_NONE && s_bot[me].gen == s_moversGen && LsRideOn();
}

// At the wheel with the 2.0.1 driver: a command every server frame, as a person's game sends one a frame (game_shared/bot/bot.cpp).
// The vehicle's gas and brake act once a command (CFuncVehicle::Use from PreThink), so at the bots' 30 a second a kart got up
// to speed and braked at a third of a person's rate
static bool HopFast(CBasePlayer *bot);
bool LsDriveFast(CBasePlayer *bot)
{
	if (HopFast(bot))
		return true;
	if (!bot->IsBot() || !LsRideOn() || !(bot->m_afPhysicsFlags & PFLAG_ONTRAIN) || !LsRaceNew(bot))
		return false;
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	const RBot &b = s_bot[me];
	return b.gen == s_moversGen && b.phase == P_DRIVE;
}

// (and a planned hop into a seat: the run-in and the jump at the takeoff, a command a frame as a person's game sends)
static bool HopFast(CBasePlayer *bot)
{
	int me = bot->entindex();
	if (!bot->IsBot() || me < 1 || me > MAX_CLIENTS || !LsRideOn())
		return false;
	const RBot &b = s_bot[me];
	return b.gen == s_moversGen && b.phase == P_GETIN && (b.hopState == 2 || b.hopState == 3);
}

// Each command: the moves of a ride - to the stop, on, standing still, off (true: done here)
bool LsRideDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!bot->IsBot() || !bot->IsAlive() || !LsRideOn())
		return false;
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	RBot &b = Fresh(me);
	if (b.phase == P_NONE)
		return false;
	CCSBot *pBot = static_cast<CCSBot *>(bot);
	// (waiting off at the stop, or walking there: the path's own moves, unless it's by the stop)
	// (nor right under it: a stop up a ladder - ze_jurassicpark4's car - is walked to)
	if ((b.phase == P_WAIT && ((bot->pev->origin - b.spot).Make2D().IsLengthGreaterThan(200.0f) || Q_fabs(bot->pev->origin.z - b.spot.z) > 120.0f))
		|| (b.phase == P_PRESS && (bot->EyePosition() - b.spot).IsLengthGreaterThan(140.0f))
		|| (b.phase == P_GETIN && (bot->pev->origin - b.spot).Make2D().IsLengthGreaterThan(250.0f))
		|| (b.phase == P_GUNTO && (bot->pev->origin - b.spot).Make2D().IsLengthGreaterThan(130.0f))
		|| (b.phase == P_PASSTO && (bot->pev->origin - b.spot).Make2D().IsLengthGreaterThan(200.0f)))
		return false;
	*buttons &= ~(IN_JUMP | IN_DUCK | IN_USE);
	*forward = 0.0f;
	*strafe = 0.0f;
	// (on a mounted gun: standing still at it, the trigger its own - no reloading the gun in hand)
	if (b.phase == P_GUN)
	{
		*buttons &= ~(IN_ATTACK | IN_ATTACK2 | IN_RELOAD | IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
		if (b.move)
		{
			Vector2D wish = (b.spot - bot->pev->origin).Make2D();
			float len = wish.Length();
			if (len > 1.0f)
			{
				wish = wish / len;
				float yaw = bot->pev->v_angle.y * (M_PI / 180.0f);
				Vector2D fwd(cosf(yaw), sinf(yaw)), right(sinf(yaw), -cosf(yaw));
				float sp = Q_min(110.0f, 20.0f + len * 6.0f);
				*forward = DotProduct(wish, fwd) * sp;
				*strafe = DotProduct(wish, right) * sp;
			}
		}
		if (b.gunFire)
			*buttons |= IN_ATTACK;
		if (b.use)
			*buttons |= IN_USE;
		return true;
	}
	if (b.phase == P_DRIVE || (b.phase == P_GETOUT && (bot->m_afPhysicsFlags & PFLAG_ONTRAIN)))
	{
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
		CFuncVehicle *v = b.mover >= 0 && b.mover < int(s_movers.size()) ? VehOf(s_movers[b.mover]) : nullptr;
		if (!v)
		{
			b.cacheOk = false;
			return true;
		}
		if (b.phase == P_GETOUT || b.route.empty())
		{
			b.cacheOk = false;
			if (v->pev->speed > 30.0f)
				*buttons |= IN_BACK;
			if (b.use)
				*buttons |= IN_USE;
			return true;
		}
		float now = gpGlobals->time;
		Vector2D o = v->pev->origin.Make2D();
		float speed = v->pev->speed;
		// (a hit: most of the speed gone at once, or bounced backwards - a wall met nose first; counted for every driver alike,
		// and the racing line learns the bend before it)
		if (b.prevSpeed > 150.0f && (speed < 0.0f || speed < b.prevSpeed * 0.45f) && now - b.collAt > 0.6f && !b.air)
		{
			b.collAt = now;
			s_count.hits++;
			if (LsRaceOn())
			{
				// (another vehicle against it: traffic, not the line's speed - counted, not learned from)
				bool kart = false;
				for (size_t mi = 0; mi < s_movers.size() && !kart; mi++)
				{
					CFuncVehicle *pe = VehOf(s_movers[mi]);
					kart = int(mi) != b.mover && pe && (pe->pev->origin - v->pev->origin).Make2D().IsLengthLessThan(v->m_length + 40.0f);
				}
				LsRaceLineEvent(bot, kart ? 3 : 1);
			}
		}
		b.prevSpeed = speed;
		// (2.0.1, a command a frame at the wheel as a person's game sends: between the full looks - about 30 a second, as
		// before - the keys from the last one's decisions, against the wheel and the speed as they are now)
		bool fresh = LsRaceNew(bot);
		if (fresh && b.cacheOk && b.phase == P_DRIVE && now - b.cmdFullAt < 0.028f && now >= b.cmdFullAt)
		{
			if (b.cAir)
			{
				*buttons |= IN_FORWARD;
				return true;
			}
			if (b.cLock > v->m_iTurnAngle)
				*buttons |= IN_MOVELEFT;
			else if (b.cLock < v->m_iTurnAngle)
				*buttons |= IN_MOVERIGHT;
			if (b.cRev)
				*buttons |= IN_BACK;
			else if (speed < b.cPace)
				*buttons |= IN_FORWARD;
			else if (speed > b.cPace + b.cMargin)
				*buttons |= IN_BACK;
			return true;
		}
		b.cacheOk = false;
		b.cmdFullAt = now;
		float look = 140.0f + Q_fabs(speed) * 0.4f;
		Vector2D target = b.route[b.routeAt].Make2D();
		float left = look - (target - o).Length();
		int from = b.routeAt;
		if (LsRaceOff(1))
		{
			// (the point ahead on the way: past the ones it's reached, then as far along as it looks)
			while (b.routeAt < int(b.route.size()) - 1 && (b.route[b.routeAt].Make2D() - o).IsLengthLessThan(110.0f + Q_fabs(speed) * 0.15f))
				b.routeAt++;
			target = b.route[b.routeAt].Make2D();
			left = look - (target - o).Length();
			from = b.routeAt;
		}
		else if (b.route.size() > 1)
		{
			// (where it is on the way: the nearest point of the next stretch of it, then as far on along it as it
			// looks - a driver follows the road, it doesn't touch each point of it. Driven at each point in turn,
			// a big area's middle off to one side was circled at full lock for minutes: he_kart-race's start room)
			int n = int(b.route.size()), seg = Q_max(0, b.routeAt - 1);
			float bestD = 1.0e9f, run = 0.0f;
			Vector2D at = b.route[seg].Make2D();
			for (int i = Q_max(0, b.routeAt - 1); i + 1 < n && run < 700.0f; i++)
			{
				Vector2D a = b.route[i].Make2D(), d = b.route[i + 1].Make2D() - a;
				float len2 = DotProduct(d, d), t = len2 > 1.0f ? Q_max(0.0f, Q_min(1.0f, DotProduct(o - a, d) / len2)) : 1.0f;
				Vector2D p = a + d * t;
				float dist = (o - p).Length();
				// (the furthest stretch about as near as the nearest: on past a corner it's cutting, never on round a
				// hairpin to its other side)
				if (dist < bestD + 8.0f)
				{
					seg = i;
					at = p;
				}
				bestD = Q_min(bestD, dist);
				run += sqrtf(len2);
			}
			b.routeAt = seg + 1;
			target = at;
			left = look;
			from = seg;
			// (the stretch it's on: from where it is on it, not from its start)
			Vector2D rest = b.route[seg + 1].Make2D() - at;
			float rl = rest.Length();
			if (rl >= left)
			{
				target = at + rest * (left / Q_max(1.0f, rl));
				left = 0.0f;
			}
			else
			{
				target = b.route[seg + 1].Make2D();
				left -= rl;
			}
			from = seg + 1;
		}
		for (int i = from; i + 1 < int(b.route.size()) && left > 0.0f; i++)
		{
			Vector2D seg = b.route[i + 1].Make2D() - b.route[i].Make2D();
			float len = seg.Length();
			if (len < 1.0f)
				continue;
			if (len >= left)
			{
				target = b.route[i].Make2D() + seg * (left / len);
				break;
			}
			target = b.route[i + 1].Make2D();
			left -= len;
		}
		// (2.0.1: a racer on the racing line steers for a point ahead on it, at the speed it allows - the nav's way still
		// there for its jumps, for getting back to the line, and for going nowhere)
		Vector2D lineAim;
		float linePace = 0.0f, lineLook = 0.0f;
		bool lineOn = b.driveStay && b.vmode == VM_NONE && LsRaceLineDrive(bot, v, b.skill, &lineAim, &linePace, &lineLook);
		if (lineOn)
			target = lineAim;
		Vector2D nose = Nose(v);
		// a jump ahead: the way drops far (more than a step down) within a run-up of here - a ramp's lip
		bool jumpAhead = false, airborne = false, landingBusy = false;
		float toLip = 1.0e9f;
		if (!LsRaceOff(64))
		{
			float run = 0.0f, upTo = 500.0f + Q_max(0.0f, speed) * 0.8f;
			Vector2D at = o;
			for (int i = Q_max(1, b.routeAt); i < int(b.route.size()) && run < upTo; i++)
			{
				run += (b.route[i - 1].Make2D() - at).Length();
				at = b.route[i - 1].Make2D();
				if (b.route[i - 1].z - b.route[i].z > 150.0f && (b.route[i - 1] - b.route[i]).Make2D().IsLengthLessThan(80.0f))
				{
					jumpAhead = run < upTo;
					toLip = run;
					// (where it comes down: someone stopped there - a kart just landed and backing off, one hung on
					// another's driver - is waited for at the top, a while: a kart landing on them piled up four
					// karts under he_kart-race's lip, all held by each other's drivers)
					if (jumpAhead && !LsRaceOff(1024))
					{
						Vector lip = b.route[i - 1];
						Vector2D dir = i + 1 < int(b.route.size()) ? (b.route[i + 1].Make2D() - lip.Make2D()) : (lip.Make2D() - b.route[Q_max(0, i - 2)].Make2D());
						if (dir.IsLengthLessThan(1.0f))
							dir = nose;
						dir = dir.Normalize();
						for (int pi = 1; pi <= gpGlobals->maxClients && !landingBusy; pi++)
						{
							CBasePlayer *pp = UTIL_PlayerByIndex(pi);
							if (!pp || pp == bot || !pp->IsAlive() || pp->pev->origin.z > lip.z - 100.0f)
								continue;
							Vector2D rel = pp->pev->origin.Make2D() - lip.Make2D();
							float along = DotProduct(rel, dir), lat = Q_fabs(DotProduct(rel, Vector2D(-dir.y, dir.x)));
							if (along < -50.0f || along > 1000.0f || lat > 350.0f)
								continue;
							CBaseEntity *g = pp->pev->groundentity ? CBaseEntity::Instance(pp->pev->groundentity) : nullptr;
							float moving = (g && g->Classify() == CLASS_VEHICLE ? g->pev->velocity : pp->pev->velocity).Make2D().Length();
							landingBusy = moving < 120.0f;
						}
					}
					break;
				}
			}
			// (and off the ground: nothing under it within a step)
			TraceResult tr;
			Vector bottom = v->pev->origin + Vector(0, 0, v->pev->mins.z + 2.0f);
			UTIL_TraceLine(bottom, bottom - Vector(0, 0, 40.0f), ignore_monsters, ignore_glass, v->edict(), &tr);
			// (and falling: hung on a rock's edge with nothing under its middle, a kart isn't flying - it was held
			// straight there for good in he_kart-race's pool)
			airborne = tr.flFraction >= 1.0f && !tr.fStartSolid && b.vmode == VM_NONE && v->pev->velocity.z < -20.0f;
			// (and going somewhere: one hung on an edge still has a falling speed and goes nowhere - karts in ka_kart-race sat
			// "in the air" on the gas for half a minute, never backing off)
			if (airborne && fresh && s_movers[b.mover].vStillSince >= 0.0f && now - s_movers[b.mover].vStillSince > 1.0f)
				airborne = false;
		}
		Vector2D side(-nose.y, nose.x);	// (to the left)
		// other vehicles ahead are moving obstacles: round the side of one there's room on, or behind
		// it at its pace when there's none
		float behindPace = 1.0e9f;
		bool blockedByStill = false;
		for (size_t mi = 0; mi < s_movers.size(); mi++)
		{
			const Mover &om = s_movers[mi];
			CFuncVehicle *pe = VehOf(om);
			if (int(mi) == b.mover || !pe)
				continue;
			Vector2D rel = pe->pev->origin.Make2D() - o;
			float ahead = DotProduct(rel, nose), lat = DotProduct(rel, side);
			float reach = v->m_length * 0.5f + 60.0f + Q_max(0.0f, speed) * 0.6f;
			float half = Q_max(v->m_width, 48.0f) * 0.5f + Q_max(pe->m_width, 48.0f) * 0.5f + 12.0f;
			if (ahead < 20.0f || ahead > reach || Q_fabs(lat) > half)
				continue;
			float its = DotProduct(pe->pev->velocity.Make2D(), nose);
			// (2.0.1, a race: the kart right ahead wants to back out and this one is in its way - back up first, as the
			// cars behind a stuck one do, if there's room behind; a chain of them unwinds from its back)
			if (fresh && LsRaceOn() && !LsRaceOff(16384) && ahead < v->m_length * 0.5f + pe->m_length * 0.5f + 40.0f && now > b.reverseUntil)
			{
				CBasePlayer *pd = LsLivePlayer(pe->m_pDriver);
				bool asks = pd && ((pd->IsBot() && now - s_bot[pd->entindex()].backAskAt < 0.5f) || (!pd->IsBot() && its < -40.0f));
				if (asks)
				{
					b.reverseUntil = now + RANDOM_FLOAT(0.7f, 1.0f);
					b.reverseSteer = lat;	// (an angle on it: room to come past after)
				}
			}
			// (2.0.1, a race: a kart ahead that hasn't moved for 2 s - stopped, wedged, left empty - is an obstacle, not traffic:
			// passed on any floor that fits, the narrow-stretch rule aside, never waited behind for good. A whole pack stood still
			// on the live nav's upper lane behind one that had stopped)
			bool stillOne = fresh && LsRaceOn() && om.vStillSince >= 0.0f && now - om.vStillSince > 2.0f;
			// (past it on the side away from it, if the way is clear there)
			float dir = lat > 0.0f ? -1.0f : 1.0f;
			TraceResult tr;
			Vector eye = v->pev->origin + Vector(0, 0, 24.0f);
			Vector by = eye + Vector(nose.x, nose.y, 0) * ahead + Vector(side.x, side.y, 0) * (dir * half * 1.3f);
			UTIL_TraceLine(eye, by, ignore_monsters, dont_ignore_glass, v->edict(), &tr);
			// (a stopped one: the other side if this one's shut)
			if (stillOne && tr.flFraction < 1.0f)
			{
				dir = -dir;
				by = eye + Vector(nose.x, nose.y, 0) * ahead + Vector(side.x, side.y, 0) * (dir * half * 1.3f);
				UTIL_TraceLine(eye, by, ignore_monsters, dont_ignore_glass, v->edict(), &tr);
			}
			// (and a floor there at its own level: past on the side where the road falls away - the live nav's upper lane has a
			// slope off its side down to the glass over the middle pool - karts went down it and stuck)
			bool floored = true;
			if (tr.flFraction >= 1.0f && fresh)
			{
				TraceResult tf;
				UTIL_TraceLine(by, by - Vector(0, 0, 24.0f - v->pev->mins.z + 40.0f), ignore_monsters, ignore_glass, v->edict(), &tf);
				floored = tf.flFraction < 1.0f && Q_fabs(tf.vecEndPos.z - (v->pev->origin.z + v->pev->mins.z)) < 18.0f;
			}
			// (a narrow stretch - the line has little room either side here: follow, don't force it; the early-race pack swerved
			// past each other off the live nav's upper lane onto the slope beside it and stuck)
			// (its own width and a hand: the rule first read both karts' widths and almost never let a pass happen)
			if (fresh && lineOn && !stillOne && LsRaceLineRoom(bot) < Q_max(v->m_width, 48.0f) + 40.0f)
				floored = false;
			if (tr.flFraction >= 1.0f && floored)
				target = target + side * (dir * half * 1.2f);
			else if (stillOne)
				blockedByStill = true;	// (no way past: not a queue to wait in - its own going-nowhere check backs it off)
			else
				// (at its pace, but never backwards after one backing up: in a start room's pile-up, karts behind a backing
				// one backed with it into the wall behind and gave up their karts there)
				behindPace = Q_min(behindPace, (LsRaceOff(16384) ? its : Q_max(0.0f, its)) + 40.0f * b.skill);
		}
		// people of its own on foot ahead: round them, or slow behind them (never run them down). (One at the wheel
		// of another vehicle is that vehicle, above: taken for someone on foot, a teammate's kart beside it at a
		// race's start held it still - and backing up away from one too - till both gave up on their karts)
		float teamPace = 1.0e9f;
		for (int pi = 1; pi <= gpGlobals->maxClients; pi++)
		{
			CBasePlayer *pp = UTIL_PlayerByIndex(pi);
			if (!pp || pp == bot || !pp->IsAlive() || pp->m_iTeam != bot->m_iTeam || pp->pev->groundentity == v->edict() || (InVehicle(pp) && !LsRaceOff(2)))
				continue;
			Vector2D rel = pp->pev->origin.Make2D() - o;
			float ahead = DotProduct(rel, nose), lat = DotProduct(rel, side);
			// (as far ahead as it takes to stop: braking sheds ~350 u/s a second)
			float reach = v->m_length * 0.5f + 100.0f + Q_max(0.0f, speed) * 0.5f + Q_max(0.0f, speed) * Q_max(0.0f, speed) / 700.0f;
			float half = Q_max(v->m_width, 48.0f) * 0.5f + 48.0f;
			float its = DotProduct(pp->pev->velocity.Make2D(), nose);
			if (ahead < 10.0f || ahead > reach || Q_fabs(lat) > half || Q_fabs(pp->pev->origin.z - v->pev->origin.z) > 120.0f)
				continue;
			float dir = lat > 0.0f ? -1.0f : 1.0f;
			TraceResult tr;
			Vector eye = v->pev->origin + Vector(0, 0, 24.0f);
			Vector by = eye + Vector(nose.x, nose.y, 0) * ahead + Vector(side.x, side.y, 0) * (dir * half * 1.4f);
			UTIL_TraceLine(eye, by, ignore_monsters, ignore_glass, v->edict(), &tr);
			if (tr.flFraction >= 1.0f && ahead > 120.0f)
			{
				// (round them, no faster than a pass at walking pace over theirs)
				target = target + side * (dir * half * 1.3f);
				teamPace = Q_min(teamPace, Q_max(0.0f, its) + 150.0f + ahead * 0.3f);
			}
			else
				teamPace = Q_min(teamPace, ahead < v->m_length * 0.5f + 90.0f ? 0.0f : Q_max(0.0f, its - 40.0f));
			// (a race: someone on foot on the course - a racer who lost a kart, walking - is a racer in the way, not a teammate
			// to wait behind: a crawl past or into them, never a stop. On the live nav's narrow upper lane karts stood behind
			// walkers for 10 s and more; a race's kart bump doesn't hurt - gm_race)
			if (fresh && LsRaceOn() && teamPace < 120.0f)
				teamPace = 120.0f;
		}
		Vector2D want = target - o;
		float wantLen = want.Length();
		float err = 0.0f;
		if (wantLen > 1.0f)
		{
			want = want / wantLen;
			err = float(atan2(nose.x * want.y - nose.y * want.x, nose.x * want.x + nose.y * want.y) * (180.0 / M_PI));	// + : to the left
		}
		// (a wall closing in ahead on one side - the inside of a bend cut too close: eased away from it, as a driver
		// does who sees the wall coming. he_kart-race's karts ran their noses into the inside corner of the bend
		// into the tunnel and backed off it over and over)
		if (!LsRaceOff(32) && speed > 60.0f && wantLen > 1.0f)
		{
			Vector mid = v->pev->origin + Vector(0, 0, 24.0f);
			Vector front = mid + Vector(nose.x, nose.y, 0.0f) * Q_max(0.0f, v->m_length * 0.5f - 8.0f);
			float half = Q_max(v->m_width, 48.0f) * 0.5f;
			// (on the racing line - a kart's half and a hand in from every wall and edge already - the whiskers are for what
			// the line didn't plan: shorter, or they steer it off its line and slow it on every narrow stretch)
			float feel = lineOn ? 30.0f + speed * 0.15f : 60.0f + speed * 0.3f;
			float push = 0.0f;
			for (int sgn = -1; sgn <= 1; sgn += 2)
			{
				// (sgn +1: the left whisker, 30 degrees off the nose)
				Vector2D w = nose * 0.866f + side * (0.5f * float(sgn));
				Vector corner = front + Vector(side.x, side.y, 0.0f) * (half * float(sgn));
				TraceResult tr;
				UTIL_TraceLine(corner, corner + Vector(w.x, w.y, 0.0f) * feel, ignore_monsters, ignore_glass, v->edict(), &tr);
				if (tr.flFraction < 1.0f && tr.vecPlaneNormal.z < 0.7f)
					push -= float(sgn) * (1.0f - tr.flFraction);
				// (and an edge with nothing under it - a track's open side over lava or a pit: eased away from as
				// from a wall. Not a jump's lip the way goes over. he_kart-race's karts went off the lower track's
				// edges at its bends into the lava again and again)
				else if (!jumpAhead && !LsRaceOff(128))
				{
					float reach = Q_min(feel, lineOn ? 30.0f + speed * 0.12f : 40.0f + speed * 0.25f);
					Vector at = corner + Vector(w.x, w.y, 0.0f) * reach;
					UTIL_TraceLine(corner, at, ignore_monsters, ignore_glass, v->edict(), &tr);
					if (tr.flFraction >= 1.0f)
					{
						float floorZ = v->pev->origin.z + v->pev->mins.z;
						// (a step down a kart can't climb back - 48 - counts: he_kart-race's karts went off the ring's raised lane
						// sideways into the valley beside it and hung on its edge)
						UTIL_TraceLine(at, Vector(at.x, at.y, floorZ - 48.0f), ignore_monsters, ignore_glass, v->edict(), &tr);
						if (tr.flFraction >= 1.0f)
						{
							push -= float(sgn) * 0.8f;
							b.edgeAt = now;
						}
					}
				}
			}
			err += push * 45.0f;
		}
		b.lastErr = err;
		// steering: the wheel turned in steps toward a lock that grows with the angle (a worse
		// driver late and heavy-handed)
		float gain = 0.35f + 0.2f * b.skill;
		int lock = int(Q_max(-8.0f, Q_min(8.0f, err * gain)));
		// (on the line: the arc through the point ahead - its curvature 2 sin(a) / d - at this speed is a turn rate, and a
		// notch of the wheel is 10 degrees a second of it; the wheel set to that)
		if (lineOn && wantLen > 1.0f)
		{
			float a = Q_max(-90.0f, Q_min(90.0f, err)) * float(M_PI / 180.0);
			float kappa = 2.0f * sinf(a) / Q_max(40.0f, lineLook);
			float rate = Q_max(Q_fabs(speed), 80.0f) * kappa * float(180.0 / M_PI);
			float notches = rate / 10.0f;
			// (way off its heading - backing out, a spin: full lock toward it)
			if (Q_fabs(err) > 90.0f)
				notches = err > 0.0f ? 8.0f : -8.0f;
			lock = int(Q_max(-8.0f, Q_min(8.0f, notches + (notches > 0.0f ? 0.5f : -0.5f))));
		}
		// (just down off a jump: no backing up into where the next one lands - forward out of it)
		if (now - b.landedAt < 2.5f && !LsRaceOff(1024))
			b.reverseUntil = 0.0f;
		bool reversing = now < b.reverseUntil;
		// (a vehicle here turns the same way backing up: the wheel toward where it wants to go)
		if (reversing)
			lock = b.reverseSteer > 0.0f ? 8 : -8;
		else if (lock != 0 && Q_fabs(speed) < 250.0f && !LsRaceOff(16))
		{
			// (boxed in on the side it wants to turn to - a start grid's stall, a parked kart beside it: straight out
			// first, as anyone drives out of a parking space. Turned in the stall, he_kart-race's karts wedged their
			// noses in its wall and were given up on before the race began)
			float dir = lock > 0 ? 1.0f : -1.0f;
			Vector out(side.x * dir, side.y * dir, 0.0f), fwd(nose.x, nose.y, 0.0f);
			float reach = Q_max(v->m_width, 48.0f) * 0.5f + 20.0f;
			Vector mid = v->pev->origin + Vector(0, 0, 24.0f), front = mid + fwd * Q_max(0.0f, v->m_length * 0.5f - 8.0f);
			TraceResult tr;
			UTIL_TraceLine(mid, mid + out * reach, ignore_monsters, ignore_glass, v->edict(), &tr);
			bool boxed = tr.flFraction < 1.0f;
			if (!boxed)
			{
				UTIL_TraceLine(front, front + out * reach, ignore_monsters, ignore_glass, v->edict(), &tr);
				boxed = tr.flFraction < 1.0f;
			}
			// (only with room to drive out straight: nose to a wall as well, a straight wheel only bumps it - he_kart-race's
			// karts sat in the pool's corner going back and forth with the wheel straight)
			if (boxed)
			{
				UTIL_TraceLine(front, front + fwd * 72.0f, ignore_monsters, ignore_glass, v->edict(), &tr);
				boxed = tr.flFraction >= 1.0f;
			}
			if (boxed)
				lock = 0;
		}
		if (lock > v->m_iTurnAngle)
			*buttons |= IN_MOVELEFT;
		else if (lock < v->m_iTurnAngle)
			*buttons |= IN_MOVERIGHT;
		// in the air off a jump: the wheel's no use - held straight, foot down, till it lands
		if (jumpAhead)
			b.lipAt = now;
		if (airborne && !b.air && speed > 60.0f && now - b.lipAt < 2.0f)
		{
			b.air = true;
			s_count.jumps++;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_ride: %.1f %s jump: off at %.0f %.0f %.0f, speed %.0f\n", now, STRING(bot->pev->netname), v->pev->origin.x, v->pev->origin.y, v->pev->origin.z, speed);
		}
		else if (!airborne && b.air)
		{
			b.air = false;
			b.landedAt = now;
			b.reverseUntil = 0.0f;
			s_count.jumpLands++;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_ride: %.1f %s jump: landed at the wheel at %.0f %.0f %.0f\n", now, STRING(bot->pev->netname), v->pev->origin.x, v->pev->origin.y, v->pev->origin.z);
		}
		if (airborne)
		{
			*buttons &= ~(IN_MOVELEFT | IN_MOVERIGHT | IN_BACK);
			*buttons |= IN_FORWARD;
			b.progressAt = v->pev->origin;
			b.progressCheck = now + 1.5f;
			b.nearSince = now;
			b.cAir = true;
			b.cRev = false;
			b.cacheOk = fresh;
			return true;
		}
		b.cAir = false;
		// gas: flat out on the straights, eased into a bend (a good driver later and less)
		float top = Q_max(100.0f, v->m_speed) * (0.78f + 0.22f * b.skill);
		float bend = Q_fabs(err);
		float pace = top * Q_max(0.3f, 1.0f - bend / (90.0f + 60.0f * b.skill));
		// (a point it can turn onto: a turn rate of about 75 a second reaches one d away at an angle off
		// only below w d / (2 sin) - faster, and it circles it)
		if (bend > 10.0f && wantLen > 1.0f)
			pace = Q_min(pace, Q_max(90.0f, 1.3f * wantLen / (2.0f * sinf(Q_min(bend, 90.0f) * float(M_PI / 180.0)))));
		// (the bend coming up, further along the way: eased into before it, a better driver later)
		{
			float far = 250.0f + Q_max(0.0f, speed) * (1.1f - 0.4f * b.skill);
			Vector2D p2 = b.route.back().Make2D();
			float run = (b.route[b.routeAt].Make2D() - o).Length();
			for (int i = b.routeAt; i + 1 < int(b.route.size()); i++)
			{
				if (run >= far)
				{
					p2 = b.route[i].Make2D();
					break;
				}
				run += (b.route[i + 1].Make2D() - b.route[i].Make2D()).Length();
			}
			Vector2D w2 = p2 - o;
			if (w2.Length() > 60.0f)
			{
				w2 = w2.Normalize();
				float errFar = Q_fabs(float(atan2(nose.x * w2.y - nose.y * w2.x, nose.x * w2.x + nose.y * w2.y) * (180.0 / M_PI)));
				pace = Q_min(pace, top * Q_max(0.35f, 1.0f - errFar / (140.0f + 70.0f * b.skill)));
			}
		}
		// (on the line: its speed - each bend ahead's safe speed for this vehicle less the braking to it)
		if (lineOn)
		{
			pace = Q_min(top / (0.78f + 0.22f * b.skill) * 0.98f, linePace);
			// (facing well off the line - a spin, a bounce off a wall: slow, for a tight turn back onto it)
			if (bend > 70.0f)
				pace = Q_min(pace, 160.0f);
		}
		// (a drop ahead on the way - a kart jump: he_kart-race's ramp lip over the pool, the way on far below and
		// round a bend once down: lined up and on the gas off the lip, never braked for the bend beyond it. A
		// worse driver lifts a little - and lands shorter, in the pool all the same)
		// (an open edge close by: a little off the gas till it's past)
		if (now - b.edgeAt < 0.5f)
			pace = Q_min(pace, top * (lineOn ? 0.9f : 0.8f));
		if (landingBusy && toLip < 450.0f)
		{
			if (b.jumpWaitSince < 0.0f)
				b.jumpWaitSince = now;
			// (not for ever: after a while anyone goes)
			if (now - b.jumpWaitSince < b.jumpPatience)
			{
				pace = toLip < 220.0f ? 0.0f : Q_min(pace, 120.0f);
				b.progressAt = v->pev->origin;
				b.progressCheck = now + 1.5f;
				b.nearSince = now;
			}
		}
		else if (!landingBusy)
		{
			b.jumpWaitSince = -1.0f;
			b.jumpPatience = RANDOM_FLOAT(5.0f, 10.0f);
		}
		if (jumpAhead && bend < 30.0f && !(landingBusy && now - b.jumpWaitSince < b.jumpPatience))
			pace = Q_max(pace, Q_max(100.0f, v->m_speed) * (0.8f + 0.2f * b.skill) * b.jumpNerve);
		// (a run at someone: flat out once lined up)
		if (b.vmode == VM_RAM && bend < 40.0f)
			pace = Q_max(pace, Q_max(100.0f, v->m_speed));
		pace = Q_min(pace, behindPace);
		pace = Q_min(pace, teamPace);
		// (a teammate on its way to ride along: wait for them, a while)
		bool riderComing = false;
		if (b.vmode != VM_FLEE && b.vmode != VM_ESCAPE && b.vmode != VM_RAM)
			for (int pi = 1; pi <= gpGlobals->maxClients && !riderComing; pi++)
				riderComing = s_bot[pi].phase == P_PASSTO && s_bot[pi].mover == b.mover && now - s_bot[pi].since < 8.0f;
		if (riderComing)
		{
			pace = 0.0f;
			teamPace = 0.0f;
		}
		// (stopped for them on purpose: not a drive going nowhere)
		b.riderWaitSince = riderComing ? (b.riderWaitSince < 0.0f ? now : b.riderWaitSince) : -1.0f;
		// (2.0.1, a race: backing up with a kart right behind - asks it to back first and waits, rather than shoving it)
		if (reversing && fresh && LsRaceOn() && !LsRaceOff(16384))
			for (size_t mi = 0; mi < s_movers.size(); mi++)
			{
				CFuncVehicle *pe = VehOf(s_movers[mi]);
				if (int(mi) == b.mover || !pe)
					continue;
				Vector2D rel = pe->pev->origin.Make2D() - o;
				float behind = -DotProduct(rel, nose), lat = DotProduct(rel, side);
				if (behind > 0.0f && behind < v->m_length * 0.5f + pe->m_length * 0.5f + 30.0f
					&& Q_fabs(lat) < Q_max(v->m_width, 48.0f) * 0.5f + Q_max(pe->m_width, 48.0f) * 0.5f)
				{
					b.backAskAt = now;
					break;
				}
			}
		// (backing up: never into its own people behind it)
		if (reversing)
			for (int pi = 1; pi <= gpGlobals->maxClients; pi++)
			{
				CBasePlayer *pp = UTIL_PlayerByIndex(pi);
				if (!pp || pp == bot || !pp->IsAlive() || pp->m_iTeam != bot->m_iTeam || pp->pev->groundentity == v->edict() || (InVehicle(pp) && !LsRaceOff(2)))
					continue;
				Vector2D rel = pp->pev->origin.Make2D() - o;
				float behind = -DotProduct(rel, nose), lat = DotProduct(rel, side);
				if (behind > 0.0f && behind < v->m_length * 0.5f + 140.0f && Q_fabs(lat) < Q_max(v->m_width, 48.0f) * 0.5f + 48.0f)
				{
					b.reverseUntil = 0.0f;
					reversing = false;
					break;
				}
			}
		b.cLock = lock;
		if (reversing)
		{
			*buttons |= IN_BACK;
			b.cRev = true;
			b.cacheOk = fresh;
			return true;
		}
		// (on the line the brake holds the speed to it: a kart brakes 6 a command, coasts 2)
		float margin = teamPace < 1.0e8f ? 30.0f : (lineOn ? 12.0f : 120.0f);
		// (giving way out of a pile: held a moment after backing)
		if (fresh && now < b.yieldUntil)
			pace = Q_min(pace, 0.0f);
		if (speed < pace)
			*buttons |= IN_FORWARD;
		else if (speed > pace + margin)
			*buttons |= IN_BACK;
		b.cRev = false;
		b.cPace = pace;
		b.cMargin = margin;
		b.cacheOk = fresh;
		// going nowhere on the gas (against a wall, a corner): back out a moment, turning toward the way on
		// (not while it's stopped on purpose - for its own people, for a rider getting on)
		// (queued behind a stopped kart with no room round it - 16 karts out of one start room: a wait, a few seconds, not a
		// wall to back off from; backing lost its place and counted toward giving the kart up, 17 drivers a run on foot)
		bool queued = behindPace < 60.0f && !LsRaceOff(16384);
		b.dbgBehind = behindPace;
		b.dbgTeam = teamPace;
		b.dbgPace = pace;
		b.dbgQueued = queued;
		b.dbgStillBlock = blockedByStill;
		b.dbgLine = lineOn;
		b.dbgAt = now;
		if (queued)
		{
			if (b.trafficSince < 0.0f)
				b.trafficSince = now;
		}
		else
			b.trafficSince = -1.0f;
		if (teamPace < 60.0f || (queued && now - b.trafficSince < 4.0f))
		{
			b.progressAt = v->pev->origin;
			b.progressCheck = now + 1.5f;
			b.nearSince = now;
		}
		// (2.0.1: nose against something on the gas and not moving: backed off now, not after a second and a half of it -
		// the wheel toward the way on, as backing turns the nose the same way)
		if (fresh && !queued && teamPace >= 60.0f && !riderComing && (*buttons & IN_FORWARD)
			&& (Q_fabs(speed) < 25.0f || (s_movers[b.mover].vStillSince >= 0.0f && now - s_movers[b.mover].vStillSince > 1.0f)) && now > b.reverseUntil + 0.5f)
		{
			TraceResult tr;
			Vector mid = v->pev->origin + Vector(0, 0, 24.0f), fwd(nose.x, nose.y, 0.0f);
			// (the game's own wall, seen or not: a clip brush drawn invisible is as solid to the kart - two heights, its front
			// feels at 16)
			UTIL_TraceLine(mid, mid + fwd * (v->m_length * 0.5f + 28.0f), ignore_monsters, dont_ignore_glass, v->edict(), &tr);
			if (tr.flFraction >= 1.0f)
				UTIL_TraceLine(mid - Vector(0, 0, 10.0f), mid - Vector(0, 0, 10.0f) + fwd * (v->m_length * 0.5f + 28.0f), ignore_monsters, dont_ignore_glass, v->edict(), &tr);
			// (or the gas on a second at a standstill: whatever holds it - a corner against another kart's side, a lip below the
			// traces - it backs off; the pack jam's last kart sat at 0 on the gas with nothing in front of its nose)
			if (b.gasStillSince < 0.0f)
				b.gasStillSince = now;
			if (tr.flFraction < 1.0f || now - b.gasStillSince > 1.0f)
			{
				if (b.pinnedSince < 0.0f)
					b.pinnedSince = now;
				else if (now - b.pinnedSince > 0.35f || now - b.gasStillSince > 1.0f)
				{
					bool gasStill = tr.flFraction >= 1.0f;
					b.pinnedSince = -1.0f;
					b.gasStillSince = -1.0f;
					b.reverseUntil = now + RANDOM_FLOAT(0.5f, 0.8f);
					b.reverseSteer = err;
					s_count.reversals++;
					// (counted as the going-nowhere check counts: three at one spot without getting 16 from it is hung - out and
					// another kart; eight is wedged. Backing off at once each time kept that check from ever running: a kart
					// half into an open trapdoor backed and went at it again for minutes)
					if (b.stuckTimes == 0 || (v->pev->origin - b.stuckAt).Make2D().IsLengthGreaterThan(200.0f))
					{
						b.stuckTimes = 0;
						b.jamTimes = 0;
						b.stuckAt = v->pev->origin;
						b.stuckRoam = 0.0f;
					}
					// (held with nothing at its nose but another kart against it: traffic, counted as the going-nowhere check
					// counts it - not a hang that gives the kart up)
					bool kartBy = false;
					if (gasStill)
						for (size_t mi = 0; mi < s_movers.size() && !kartBy; mi++)
						{
							CFuncVehicle *pe = VehOf(s_movers[mi]);
							kartBy = int(mi) != b.mover && pe && (pe->pev->origin - v->pev->origin).Make2D().IsLengthLessThan(v->m_length + 40.0f);
						}
					if (kartBy)
					{
						if (++b.jamTimes >= 20)
							b.stuckTimes = 8;
					}
					else
					{
						b.stuckTimes++;
						if (b.stuckTimes >= 3 && b.stuckRoam < 16.0f && !LsRaceOff(4096))
							b.hung = true;
					}
				}
			}
			else
				b.pinnedSince = -1.0f;
		}
		else
		{
			b.pinnedSince = -1.0f;
			b.gasStillSince = -1.0f;
		}
		if (b.stuckTimes > 0)
			b.stuckRoam = Q_max(b.stuckRoam, (v->pev->origin - b.stuckAt).Make2D().Length());
		if (now >= b.progressCheck)
		{
			bool stuck = (v->pev->origin - b.progressAt).Make2D().IsLengthLessThan(40.0f) && b.progressCheck > 0.0f && now > b.reverseUntil + 1.0f;
			b.progressAt = v->pev->origin;
			b.progressCheck = now + 1.5f;
			if (stuck)
			{
				// (pinned on the gas - against a kart whose driver it can't push through - the gas has to come off
				// before it backs at all: as long again as that takes)
				b.reverseUntil = now + RANDOM_FLOAT(0.9f, 1.5f) + (LsRaceOff(4) ? 0.0f : Q_max(0.0f, speed) / 450.0f);
				b.reverseSteer = err;
				s_count.reversals++;
				if (b.stuckTimes == 0 || (v->pev->origin - b.stuckAt).Make2D().IsLengthGreaterThan(200.0f))
				{
					b.stuckTimes = 0;
					b.jamTimes = 0;
					b.stuckAt = v->pev->origin;
					b.stuckRoam = 0.0f;
				}
				// (2.0.1: a pile - another driven kart stuck against it too: the one with the higher slot gives way, backing a
				// little longer and holding a moment, so the other gets out first instead of both going at it again together)
				if (fresh)
					for (size_t mi = 0; mi < s_movers.size(); mi++)
					{
						CFuncVehicle *pe = VehOf(s_movers[mi]);
						CBasePlayer *pd = pe ? LsLivePlayer(pe->m_pDriver) : nullptr;
						if (int(mi) == b.mover || !pd || (pe->pev->origin - v->pev->origin).Make2D().IsLengthGreaterThan(v->m_length + 60.0f)
							|| Q_fabs(pe->pev->speed) > 60.0f || pd->entindex() > me)
							continue;
						b.reverseUntil += RANDOM_FLOAT(0.4f, 0.8f);
						b.yieldUntil = b.reverseUntil + 1.0f;
						break;
					}
				// (another driven vehicle against it: traffic - backed off all the same, but counted apart, and only a long jam of
				// them (about a minute) gives the kart up)
				bool against = false;
				if (!LsRaceOff(16384))
					for (size_t mi = 0; mi < s_movers.size() && !against; mi++)
					{
						CFuncVehicle *pe = VehOf(s_movers[mi]);
						against = int(mi) != b.mover && pe && LsLivePlayer(pe->m_pDriver) && (pe->pev->origin - v->pev->origin).Make2D().IsLengthLessThan(v->m_length + 24.0f);
					}
				if (against)
				{
					if (++b.jamTimes >= 20)
						b.stuckTimes = 8;
				}
				else
					b.stuckTimes++;
				// (three tries, gas and back, and never 16 units from where it stuck all the while - a nose in a wall backs
				// off and comes back, a hung one doesn't move at all: hung, not pinned - no other vehicle against it)
				if (b.stuckTimes >= 3 && b.stuckRoam < 16.0f && !LsRaceOff(4096))
				{
					bool touching = false;
					for (size_t mi = 0; mi < s_movers.size() && !touching; mi++)
					{
						CFuncVehicle *pe = VehOf(s_movers[mi]);
						touching = int(mi) != b.mover && pe && (pe->pev->origin - v->pev->origin).Make2D().IsLengthLessThan(v->m_length + 40.0f);
					}
					b.hung = !touching;
				}
			}
		}
		// (the way on right behind and barely moving: round on full lock - backing up if there's no room
		// ahead; the wheel turns it the same way either way)
		if (bend > 120.0f && speed < 120.0f && now > b.reverseUntil + 2.0f)
		{
			TraceResult tr;
			Vector eye = v->pev->origin + Vector(0, 0, 24.0f);
			Vector ahead = eye + Vector(nose.x, nose.y, 0) * (v->m_length * 0.5f + 96.0f);
			UTIL_TraceLine(eye, ahead, ignore_monsters, ignore_glass, v->edict(), &tr);
			if (tr.flFraction < 1.0f)
			{
				b.reverseUntil = now + RANDOM_FLOAT(0.8f, 1.2f);
				b.reverseSteer = err;
			}
		}
		// (circling a point it can't get to - below a rail, past a wall: counts as wedged)
		int ri = Q_min(b.routeAt, int(b.route.size()) - 1);
		float dPoint = (b.route[ri].Make2D() - o).Length();
		if (ri != b.nearPoint || dPoint < b.nearDist - 60.0f)
		{
			b.nearPoint = ri;
			b.nearDist = dPoint;
			b.nearSince = now;
		}
		else if (now - b.nearSince > 8.0f)
		{
			b.nearSince = now;
			b.stuckTimes += 1;
			b.planAt = now;	// (and the way planned again)
			// (backed off and round again)
			b.reverseUntil = now + RANDOM_FLOAT(0.7f, 1.1f);
			b.reverseSteer = -b.lastErr;
		}
		return true;
	}
	// (2.0.1: a planned hop into a kart's seat - to the run-up, in at the speed it was flown at, the jump at the takeoff, ducked in
	// the air and down in the seat; the use key from the get-in once it's on the controls)
	if (b.phase == P_GETIN && b.hopState >= 1 && b.hopState <= 4)
	{
		float now = gpGlobals->time;
		float yaw = bot->pev->v_angle.y * (M_PI / 180.0f);
		Vector2D fwd(cosf(yaw), sinf(yaw)), right(sinf(yaw), -cosf(yaw));
		bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
		Vector2D wish(0, 0);
		float sp = 0.0f;
		if (b.hopState == 1)
		{
			Vector2D to = (b.hopS - bot->pev->origin).Make2D();
			float len = to.Length();
			if (len < 8.0f)
				b.hopState = 2;
			else
			{
				wish = to / len;
				sp = len > 60.0f ? 250.0f : Q_max(60.0f, len * 4.0f);
			}
		}
		if (b.hopState == 2)
		{
			Vector2D rel = b.hopO.Make2D() - bot->pev->origin.Make2D();
			float along = DotProduct(rel, b.hopDir);
			float lat = rel.x * b.hopDir.y - rel.y * b.hopDir.x;
			float step = b.hopV * Q_max(0.01f, float(gpGlobals->frametime)) * 1.2f;
			if (along < -12.0f || Q_fabs(lat) > 16.0f)
			{
				// (off its line, or past the takeoff: plan again from here)
				b.hopState = 0;
				b.hopPlanAt = now;
			}
			else if (ground && along <= Q_max(1.5f, step))
			{
				*buttons |= IN_JUMP;
				b.hopState = 3;
				b.hopJumpAt = now;
			}
			else
			{
				Vector2D perp(b.hopDir.y, -b.hopDir.x);
				Vector2D w = b.hopDir * b.hopV + perp * (lat * 6.0f);
				sp = w.Length();
				wish = sp > 1.0f ? w / sp : b.hopDir;
				sp = Q_min(250.0f, sp);
			}
		}
		if (b.hopState == 3)
		{
			if (now - b.hopJumpAt > 0.1f)
				*buttons |= IN_DUCK;
			if (ground && now - b.hopJumpAt > 0.25f)
				b.hopState = 4;
		}
		if (b.hopState == 4)
		{
			*buttons |= IN_DUCK;
			if (b.use)
				*buttons |= IN_USE;
		}
		*forward = DotProduct(wish, fwd) * sp;
		*strafe = DotProduct(wish, right) * sp;
		return true;
	}
	if (b.move)
	{
		Vector2D wish = (b.spot - bot->pev->origin).Make2D();
		float len = wish.Length();
		if (len > 1.0f)
		{
			wish = wish / len;
			float speed = b.walk ? Q_min(130.0f, 40.0f + len * 3.0f) : 250.0f;
			float yaw = bot->pev->v_angle.y * (M_PI / 180.0f);
			Vector2D fwd(cosf(yaw), sinf(yaw)), right(sinf(yaw), -cosf(yaw));
			*forward = DotProduct(wish, fwd) * speed;
			*strafe = DotProduct(wish, right) * speed;
		}
	}
	if (cv_bot_ls_trace.value > 1.0f && b.phase == P_BOARD)
	{
		static float s_dbgAt[MAX_CLIENTS + 1];
		if (gpGlobals->time - s_dbgAt[me] > 0.5f)
		{
			s_dbgAt[me] = gpGlobals->time;
			char note[128];
			Q_snprintf(note, sizeof(note), "ride drive: move %d fwd %.0f strafe %.0f to %.0f %.0f jump %d duck %d vel %.0f", int(b.move), *forward, *strafe, b.spot.x, b.spot.y,
				int(b.jump), int(b.duck), bot->pev->velocity.Make2D().Length());
			pBot->LsTraceNote(note);
		}
	}
	if (b.jump)
		*buttons |= IN_JUMP;
	if ((b.duck && (b.phase == P_BOARD || b.phase == P_RIDE || b.phase == P_GETIN)) || (b.airDuck && (b.phase == P_BOARD || b.phase == P_GETIN || b.phase == P_PASSTO)))
		*buttons |= IN_DUCK;
	if (b.use)
		*buttons |= IN_USE;
	(void)pBot;
	return true;
}

// Each frame: where the movers stand still (a stop learned), who's on them
// (tests) ls_ride gonetest: what's checked a moment after the kick or the removal
static int s_goneTest = 0;
static float s_goneTestAt = 0.0f;
static int s_goneTestSlot = 0;
static const void *s_goneTestWas = nullptr;	// (the kicked driver's old pointer: compared only, never followed)
static int s_goneTestStage = 0;

static void GoneTestStep()
{
	if (!s_goneTest || gpGlobals->time < s_goneTestAt)
		return;
	if (s_goneTest == 1 && s_goneTestStage == 0)
	{
		// (a second after the kick: no vehicle or gun may still point at it)
		int still = 0;
		for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
		{
			edict_t *pEdict = INDEXENT(i);
			if (!pEdict || pEdict->free || !pEdict->pvPrivateData)
				continue;
			CBaseEntity *pEnt = GET_PRIVATE<CBaseEntity>(pEdict);
			if (pEnt && pEnt->Classify() == CLASS_VEHICLE && static_cast<const void *>(static_cast<CFuncVehicle *>(pEnt)->m_pDriver) == s_goneTestWas)
				still++;
		}
		CONSOLE_ECHO("ls_ride gonetest 1: %s - %d vehicles still name the kicked driver (slot %d)\n", still ? "FAIL" : "PASS", still, s_goneTestSlot);
		s_goneTestStage = 1;
		s_goneTestAt = gpGlobals->time + 4.0f;	// (time for the quota to fill the slot again)
		return;
	}
	// (the bots look the vehicles over again - the crash's own path - and the server is still here)
	int looked = 0, found = 0;
	if (Ready())
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot() || !p->IsAlive())
				continue;
			looked++;
			found += FreeVehicle(p, 99999.0f) >= 0;
		}
	CBasePlayer *pSlot = s_goneTestSlot ? UTIL_PlayerByIndex(s_goneTestSlot) : nullptr;
	CONSOLE_ECHO("ls_ride gonetest %d: server up; %d bots looked for a free vehicle (%d found one)%s\n", s_goneTest, looked, found,
		s_goneTest == 1 ? (pSlot ? ", the kicked one's slot is filled again" : ", the kicked one's slot is still empty") : "");
	s_goneTest = 0;
	s_goneTestStage = 0;
}

// A stop learned mid-route, put in the mover's order (index *after*, at most the end): the bots' stop numbers
// past it and the ride links' move up one in the same step, so no link points at the new stop, which has no
// boarding till the rebuild - its boardAt[0] was an empty vector's (STAB BR-2). The stop's index back.
static int InsertStop(int mi, int after, const Stop &s)
{
	Mover &m = s_movers[mi];
	int at = Q_min(after, int(m.stops.size()));
	m.stops.insert(m.stops.begin() + at, s);
	m.jump.insert(m.jump.begin() + Q_min(after, int(m.jump.size())), 0);
	for (int i = 1; i <= MAX_CLIENTS; i++)
		if (s_bot[i].mover == mi)
		{
			if (s_bot[i].from >= at)
				s_bot[i].from++;
			if (s_bot[i].to >= at)
				s_bot[i].to++;
		}
	for (Link &l : s_links)
		if (l.mover == mi)
		{
			l.from += l.from >= at ? 1 : 0;
			l.to += l.to >= at ? 1 : 0;
		}
	return at;
}

// (tests) ls_ride stoptest: InsertStop on a made-up mover - a loop A, B and one with stops A, B, C - a stop learned
// after each stop in turn: every ride link must still run between the same two boarded stops. The made-up
// mover and its links are taken out again before it returns.
static void StopTest()
{
	int fails = 0, cases = 0;
	for (int n = 2; n <= 3; n++)
		for (int last = 0; last < n; last++)
		{
			int mi = int(s_movers.size());
			size_t links0 = s_links.size();
			s_movers.push_back(Mover());
			Mover &m = s_movers.back();
			Q_strlcpy(m.name, "stoptest");
			m.loop = true;
			for (int k = 0; k < n; k++)
			{
				Stop st;
				st.origin = Vector(1000.0f * k, 0.0f, 0.0f);
				st.rest = true;
				st.board.push_back(k);
				st.boardAt.push_back(st.origin + Vector(0.0f, 64.0f, 0.0f));
				m.stops.push_back(st);
				m.jump.push_back(0);
			}
			for (int k = 0; k < n; k++)
			{
				Link l;
				l.mover = mi;
				l.from = k;
				l.to = (k + 1) % n;
				l.aFrom = k;
				l.aTo = (k + 1) % n;
				l.cost = 0.0f;
				s_links.push_back(l);
			}
			Stop mid;
			mid.origin = Vector(1000.0f * last + 500.0f, 0.0f, 0.0f);
			mid.rest = true;
			mid.seen = true;
			int at = InsertStop(mi, last + 1, mid);
			cases++;
			bool ok = at == last + 1 && (int)s_movers[mi].stops.size() == n + 1 && (int)s_movers[mi].jump.size() == n + 1;
			for (size_t k = links0; k < s_links.size(); k++)
			{
				const Link &l = s_links[k];
				const Mover &mm = s_movers[mi];
				bool good = l.from >= 0 && l.from < (int)mm.stops.size() && l.to >= 0 && l.to < (int)mm.stops.size()
					&& !mm.stops[l.from].boardAt.empty() && !mm.stops[l.to].boardAt.empty()
					&& mm.stops[l.from].board[0] == l.aFrom && mm.stops[l.to].board[0] == l.aTo;
				if (!good)
				{
					ok = false;
					CONSOLE_ECHO("ls_ride stoptest: %d stops, new one after %d: link %d -> %d (areas %d -> %d) no longer runs between its stops\n", n, last,
						l.from, l.to, l.aFrom, l.aTo);
				}
			}
			fails += ok ? 0 : 1;
			s_links.resize(links0);
			s_movers.pop_back();
		}
	CONSOLE_ECHO("ls_ride stoptest: %d of %d cases %s\n", cases - fails, cases, fails ? "right - FAIL" : "right - PASS");
}

void LsRideStep()
{
	GoneTestStep();
	if (!LsRideOn() || !Ready())
		return;
	float now = gpGlobals->time;
	// (vehicles: how long each has stood still)
	for (Mover &m : s_movers)
	{
		CFuncVehicle *pv = VehOf(m);
		if (!pv)
			continue;
		// (by where it is, not its speed: one on the gas or backing against another kart has a speed and goes nowhere - the
		// front of a pack jam was a kart backing at -179 into the one behind it, so that one queued behind it for good)
		if (m.vStillSince < 0.0f || (pv->pev->origin - m.vAnchor).Make2D().IsLengthGreaterThan(32.0f))
		{
			m.vAnchor = pv->pev->origin;
			m.vStillSince = now;
		}
	}
	// (tests, a race: a pack jam - three or more karts at the wheel stood still 5 s within 300 of each other - logged once in
	// 15 s with each one's state, so it shows when nobody's watching)
	static float s_jamLogAt = -100.0f;
	static float s_jamCheckAt = 0.0f;
	// (not a round's first 12 s: the start holds the grid still)
	if (LsRaceOn() && now >= s_jamCheckAt && now - s_jamLogAt > 15.0f && CSGameRules() && now - CSGameRules()->m_fRoundStartTime > 12.0f)
	{
		s_jamCheckAt = now + 1.0f;
		int idx[MAX_CLIENTS + 1];
		int nk = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			RBot &rb = s_bot[i];
			CBasePlayer *pp = UTIL_PlayerByIndex(i);
			CFuncVehicle *pv = pp && pp->IsAlive() && rb.gen == s_moversGen && rb.phase == P_DRIVE && rb.mover >= 0 && rb.mover < int(s_movers.size()) ? VehOf(s_movers[rb.mover]) : nullptr;
			if (pv && s_movers[rb.mover].vStillSince >= 0.0f && now - s_movers[rb.mover].vStillSince > 5.0f)
				idx[nk++] = i;
		}
		for (int a = 0; a < nk; a++)
		{
			CFuncVehicle *va = VehOf(s_movers[s_bot[idx[a]].mover]);
			int near = 0;
			for (int c = 0; c < nk; c++)
				near += (VehOf(s_movers[s_bot[idx[c]].mover])->pev->origin - va->pev->origin).Make2D().IsLengthLessThan(300.0f) ? 1 : 0;
			if (near < 3)
				continue;
			s_jamLogAt = now;
			// (a short head line, then one per kart: every line well under the log's 1024)
			UTIL_LogPrintf("ls_race_jam %d at %.0f %.0f %.0f\n", near, va->pev->origin.x, va->pev->origin.y, va->pev->origin.z);
			for (int c = 0; c < nk; c++)
			{
				RBot &rc = s_bot[idx[c]];
				CFuncVehicle *vc = VehOf(s_movers[rc.mover]);
				if ((vc->pev->origin - va->pev->origin).Make2D().IsLengthGreaterThan(300.0f))
					continue;
				CBasePlayer *pc = UTIL_PlayerByIndex(idx[c]);
				UTIL_LogPrintf("ls_race_jam_kart \"%.32s\" at %.0f %.0f spd %.0f still %.0f rev %d queued %d stillblock %d behind %.0f team %.0f pace %.0f line %d stuck %d yield %d (as of %.1f s ago)\n",
					STRING(pc->pev->netname), vc->pev->origin.x, vc->pev->origin.y, vc->pev->speed, now - s_movers[rc.mover].vStillSince, now < rc.reverseUntil ? 1 : 0,
					int(rc.dbgQueued), int(rc.dbgStillBlock), Q_min(rc.dbgBehind, 9999.0f), Q_min(rc.dbgTeam, 9999.0f), rc.dbgPace, int(rc.dbgLine), rc.stuckTimes, now < rc.yieldUntil ? 1 : 0, now - rc.dbgAt);
			}
			break;
		}
	}
	for (Mover &m : s_movers)
	{
		CBaseEntity *p = m.ent;
		if (!p || m.kind == K_VEHICLE)
			continue;
		bool still = p->pev->velocity.IsLengthLessThan(1.0f) && p->pev->avelocity.IsLengthLessThan(0.5f);
		m.movedSince += (p->pev->origin - m.lastOrigin).Length();
		m.lastOrigin = p->pev->origin;
		if (!still)
		{
			if (m.atStop >= 0)
			{
				m.leftAt = now;
				if (m.riders > 0)
				{
					s_count.starts++;
					if (cv_bot_ls_trace.value > 0.0f)
						CONSOLE_ECHO("ls_ride: %.1f %s '%s' leaves stop %d with %d aboard\n", now, s_kindName[m.kind], m.name, m.atStop, m.riders);
				}
			}
			m.atStop = -1;
			m.stillSince = -1.0f;
			continue;
		}
		if (m.stillSince < 0.0f)
			m.stillSince = now;
		if (now - m.stillSince < 0.5f || m.atStop >= 0)
			continue;
		int at = -1;
		for (size_t s = 0; s < m.stops.size(); s++)
			if ((m.stops[s].origin - p->pev->origin).IsLengthLessThan(24.0f))
				at = int(s);
		if (at >= 0 && !m.stops[at].rest)
		{
			// (a corner it was meant to pass, standing there: a stop after all)
			m.stops[at].rest = true;
			m.stops[at].seen = true;
			s_rebuildAt = now + 1.0f;
		}
		if (at < 0 && m.movedSince > 64.0f)
		{
			Stop s;
			s.origin = p->pev->origin;
			s.rest = true;
			s.seen = true;
			// (in its order: after the last stop it was at)
			at = InsertStop(int(&m - &s_movers[0]), m.lastStop >= 0 ? m.lastStop + 1 : int(m.stops.size()), s);
			s_rebuildAt = now + 1.0f;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_ride: %.1f %s '%s' stands still at %.0f %.0f %.0f: a stop\n", now, s_kindName[m.kind], m.name, p->pev->origin.x, p->pev->origin.y, p->pev->origin.z);
		}
		m.atStop = at;
		if (at >= 0)
			m.lastStop = at;
		m.movedSince = 0.0f;
	}
}

// ---- for the modes ------------------------------------------------------------------------------------

// Zombie Escape: the escape is a ride (a train, a heli) whose last stop is by the end - the mover
// with a stop it rests at within that of the point (-1 none); *board: the stop to get on at
int LsRideEscape(const Vector &end, float within, int *board)
{
	if (!LsRideOn() || !Ready())
		return -1;
	int best = -1;
	float bestD = within;
	for (size_t i = 0; i < s_movers.size(); i++)
	{
		const Mover &m = s_movers[i];
		if (m.kind == K_VEHICLE || !Alive(m))
			continue;
		for (size_t s = 0; s < m.stops.size(); s++)
		{
			Vector lo, hi;
			BoxAt(m, m.stops[s].origin, &lo, &hi);
			float d = Dist2D(end, lo, hi) + Q_fabs(end.z - TopAt(m, m.stops[s].origin)) * 0.5f;
			if (d < bestD)
			{
				// (got on at a stop with a way on that isn't this one: one it was seen landing at first - a
				// heli comes down where it picks people up - else the one nearest the end)
				int pick = -1;
				float pickScore = 1.0e9f;
				for (size_t t = 0; t < m.stops.size(); t++)
				{
					if (t == s || m.stops[t].board.empty())
						continue;
					// (a stop it only passes - a heli that never lands, a cloud that turns back - is got on on the
					// move: a rest stop first)
					float score = (m.stops[t].origin - end).Length() - (m.stops[t].seen ? 100000.0f : 0.0f) + (m.stops[t].rest ? 0.0f : 50000.0f);
					if (score < pickScore)
					{
						pickScore = score;
						pick = int(t);
					}
				}
				if (pick >= 0)
				{
					bestD = d;
					best = int(i);
					if (board)
						*board = pick;
				}
			}
		}
	}
	return best;
}

// Off to ride it and stay on (an escape): true while it's on its way or on
bool LsRideJoin(CCSBot *me, int mover, int stop)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS || mover < 0 || mover >= int(s_movers.size()))
		return false;
	RBot &b = Fresh(idx);
	if (b.phase != P_NONE && b.mover == mover)
	{
		b.stay = true;
		return true;
	}
	if (b.phase != P_NONE)
		return true;
	if (gpGlobals->time < s_rideAwayUntil[idx] && s_rideAwayUntil[idx] - gpGlobals->time < 60.0f)
		return false;
	Mover &m = s_movers[mover];
	if (stop < 0 || stop >= int(m.stops.size()) || m.stops[stop].board.empty())
		return false;
	b.link = -1;
	b.mover = mover;
	b.from = stop;
	b.to = -1;
	b.joy = false;
	b.stay = true;
	b.boardFrom = m.stops[stop].boardAt[0];
	b.offset = RideOffset(m, idx);
	b.startedAt = gpGlobals->time;
	b.exitArea = -1;
	SetPhase(me, b, P_WAIT, "ride: for the escape");
	return true;
}

// Off the ride for a while (a Zombie Escape human off to press the button that sets it going): it isn't joined
// again till then
void LsRideLeave(CCSBot *me, float secs)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	RBot &b = Fresh(idx);
	if (b.phase != P_NONE)
		SetPhase(me, b, P_NONE, "ride: off a moment, to set it going");
	s_rideAwayUntil[idx] = gpGlobals->time + secs;
}

// Back to rides at once (a time off them cut short: the escape's button pressed, it's going)
void LsRideBack(CCSBot *me)
{
	int idx = me->entindex();
	if (idx >= 1 && idx <= MAX_CLIENTS)
		s_rideAwayUntil[idx] = 0.0f;
}

// Where a ride is got on as it crawls by (a heli called to a pad, far from where it starts): false for one got on where
// it stands
bool LsRidePad(int mover, int stop, Vector *at)
{
	if (!LsRideOn() || mover < 0 || mover >= int(s_movers.size()) || stop < 0 || stop >= int(s_movers[mover].stops.size()))
		return false;
	const Mover &m = s_movers[mover];
	if (!m.cabin || !m.stops[stop].crawl || m.stops[stop].boardAt.empty())
		return false;
	*at = m.stops[stop].boardAt[0];
	return true;
}

// Where the bot waits for the ride (a mode moves it there by its own path)
bool LsRideWaitSpot(CCSBot *me, Vector *at)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS || s_bot[idx].phase == P_NONE || s_bot[idx].gen != s_moversGen)
		return false;
	*at = s_bot[idx].boardFrom;
	return true;
}

// A mode's drive (a race): to there in a vehicle - the one it's in, or the nearest free one; stay
// at the wheel (true) or get out there
void LsDriveGoal(CCSBot *me, const Vector &goal, bool stay)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	RBot &b = Fresh(idx);
	b.driveGoal = goal;
	b.driveStay = stay;
	if (!b.haveGoal || (b.route.size() && (b.route.back() - goal).IsLengthGreaterThan(64.0f)))
		b.planAt = -1.0f;
	b.haveGoal = true;
	b.driveUntil = 0.0f;
}

void LsDriveStop(CCSBot *me)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	s_bot[idx].haveGoal = false;
}

// In a vehicle at the wheel (or on its way into one)
// The drive's state for the race's logs: at the wheel, the vehicle's speed and where it is, backing up, the last hit
bool LsDriveState(CBasePlayer *bot, float *speed, Vector *at, bool *reversing, float *hitAt)
{
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS || !LsRideOn())
		return false;
	const RBot &b = s_bot[idx];
	if (b.gen != s_moversGen || b.phase != P_DRIVE || b.mover < 0 || b.mover >= int(s_movers.size()))
		return false;
	CFuncVehicle *v = VehOf(s_movers[b.mover]);
	if (!v)
		return false;
	*speed = v->pev->speed;
	*at = v->pev->origin;
	*reversing = gpGlobals->time < b.reverseUntil;
	*hitAt = b.collAt;
	return true;
}

bool LsDriving(CCSBot *me)
{
	int idx = me->entindex();
	return idx >= 1 && idx <= MAX_CLIENTS && LsRideOn() && s_bot[idx].gen == s_moversGen && s_bot[idx].phase >= P_GETIN && s_bot[idx].phase <= P_GETOUT;
}

// Off the ride it's staying on (an escape ride that got there): true when it was on one standing still
bool LsRideArrived(CCSBot *me)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS || !LsRideOn())
		return false;
	RBot &b = Fresh(idx);
	if (b.phase != P_RIDE || b.mover < 0 || b.mover >= int(s_movers.size()))
		return false;
	CBaseEntity *pM = s_movers[b.mover].ent;
	// (stood still a moment after going a way - not a ferry on the way there, turning round: ze_dustwood_lb's humans thought
	// themselves at the end and nobody called its heli)
	if (!pM || s_movers[b.mover].ferry || pM->pev->velocity.IsLengthGreaterThan(8.0f) || b.rodeDist < 300.0f)
		return false;
	b.stay = false;
	SetPhase(me, b, P_NONE, "ride: there, off");
	return true;
}

// The ride's entity (a mode working out what sets it going)
CBaseEntity *LsRideEntity(int mover)
{
	if (mover < 0 || mover >= int(s_movers.size()))
		return nullptr;
	return s_movers[mover].ent;
}

// Does the ride's way from stop to stop pass through a box (a trigger it sets off on its way: the end's)
bool LsRideCrosses(int mover, const Vector &lo, const Vector &hi)
{
	if (mover < 0 || mover >= int(s_movers.size()))
		return false;
	const Mover &m = s_movers[mover];
	for (size_t k = 0; k + 1 < m.stops.size(); k++)
	{
		Vector a = m.stops[k].origin, b = m.stops[k + 1].origin;
		for (int t = 0; t <= 32; t++)
		{
			Vector p = a + (b - a) * (float(t) / 32.0f);
			// (the ride's own box round its origin)
			if (p.x + m.maxs.x >= lo.x && p.x + m.mins.x <= hi.x && p.y + m.maxs.y >= lo.y && p.y + m.mins.y <= hi.y && p.z + m.maxs.z >= lo.z && p.z + m.mins.z <= hi.z)
				return true;
		}
	}
	return false;
}

int LsRideCount()
{
	return LsRideOn() && Ready() ? int(s_movers.size()) : 0;
}

// The stop of a ride to get on at nearest a spot (-1: none with a way on)
int LsRideBoardNear(int mover, const Vector &at)
{
	if (mover < 0 || mover >= int(s_movers.size()))
		return -1;
	const Mover &m = s_movers[mover];
	if (m.kind == K_VEHICLE || !Alive(m))
		return -1;
	int best = -1;
	float bestD = 1.0e9f;
	for (size_t t = 0; t < m.stops.size(); t++)
	{
		if (m.stops[t].board.empty())
			continue;
		float d = (m.stops[t].origin - at).Length() + (m.stops[t].rest || (m.stops[t].crawl && m.cabin) ? 0.0f : 50000.0f);
		if (d < bestD)
		{
			bestD = d;
			best = int(t);
		}
	}
	return best;
}

int LsRidePhase(CCSBot *me)
{
	int idx = me->entindex();
	return idx >= 1 && idx <= MAX_CLIENTS && LsRideOn() && s_bot[idx].gen == s_moversGen ? s_bot[idx].phase : 0;
}

// ---- ls_ride ------------------------------------------------------------------------------------------

void LsRideCommand()
{
	const char *what = CMD_ARGC() > 1 ? CMD_ARGV(1) : "";
	if (!LsRideOn() || !Ready())
	{
		CONSOLE_ECHO("ls_ride: off (bot_ls_ride 0, or no nav)\n");
		return;
	}
	if (FStrEq(what, "stats"))
	{
		CONSOLE_ECHO("ls_ride drive: in %d, drives %d, arrivals %d, out %d, reversals %d, wedged and left %d, thrown out %d, failed %d, driven %.0f u; jumps %d, landed at the wheel %d, thrown off in the air %d, slid into the seat %d, hits %d\n", s_count.getIns,
			s_count.drives, s_count.arrivals, s_count.getOuts, s_count.reversals, s_count.abandoned, s_count.thrownOff, s_count.driveFails, s_count.driven, s_count.jumps, s_count.jumpLands, s_count.jumpThrown, s_count.slides, s_count.hits);
		CONSOLE_ECHO("ls_ride hops: plans %d (none flew %d), tried %d, in %d, missed %d; get-ins took %.1f s on average\n", s_hop.plans, s_hop.none, s_hop.tries, s_hop.ins, s_hop.misses,
			s_count.getIns > 0 ? s_hop.getInTime / float(s_count.getIns) : 0.0f);
		CONSOLE_ECHO("ls_ride stats: boardings %d, rides done %d (right stop %d, wrong %d), falls %d, give-ups %d, joyrides %d, waits %d, departures with riders %d\n",
			s_count.boardings, s_count.rides, s_count.rightStop, s_count.wrongStop, s_count.falls, s_count.giveUps, s_count.joyrides, s_count.waits, s_count.starts);
		CONSOLE_ECHO("ls_ride fights: out to fight %d (close %d, stuck %d, falling apart %d), back in %d, rams %d (hurt them %d, called off %d), drove off %d, chases %d, escapes %d, wrecked under them %d; in a fight at the wheel %.0f s (trigger down %.0f s)\n",
			s_count.bails, s_count.bailsClose, s_count.bailsStuck, s_count.bailsHurt, s_count.backIns, s_count.rams, s_count.ramsHit, s_count.ramsAborted, s_count.flees, s_count.chases, s_count.escapes,
			s_count.wrecked, s_count.fightDrive, s_count.fightDriveFire);
		CONSOLE_ECHO("ls_ride round 2: rams straight %d / along the way %d, drives toward the fighting %d, hop-ons %d; ride along: tries %d, on %d, missed %d, off %d, on it %.0f s (in a fight %.0f s, trigger down %.0f s)\n",
			s_count.ramsDirect, s_count.ramsPath, s_count.hotDrives, s_count.snaps, s_count.passTries, s_count.passBoards, s_count.passFails, s_count.passOffs, s_count.passTime,
			s_count.passFight, s_count.passFire);
		CONSOLE_ECHO("ls_ride guns: %d mounted guns, manned %d, gave up getting on %d, let go %d, on them %.0f s, trigger down %d thinks\n", int(s_guns.size()), s_count.gunMans, s_count.gunFails,
			s_count.gunLeaves, s_count.gunTime, s_count.gunShots);
		return;
	}
	// (tests) ls_ride gonetest 1|2|3: a ride's entities going away under it; the server stays up.
	// 1: a bot is made a vehicle's driver and kicked (its slot's memory freed when the quota fills it again: the kart must not
	//    keep pointing at it - the he_kart-race crash); 2: a mover with bots on or heading for it is removed mid-ride;
	// 3: a bot is made a vehicle's driver and the map changes (to the same one) at once
	if (FStrEq(what, "gonetest") && CMD_ARGC() > 2)
	{
		int kind = Q_atoi(CMD_ARGV(2));
		// (the vehicle: one a bot is in or heading for, else any)
		int vi = -1, mi = -1;
		for (int i = 1; i <= gpGlobals->maxClients && mi < 0; i++)
			if (UTIL_PlayerByIndex(i) && s_bot[i].phase != P_NONE && s_bot[i].mover >= 0 && s_bot[i].mover < int(s_movers.size()) && s_movers[s_bot[i].mover].ent)
				mi = s_bot[i].mover;
		for (size_t k = 0; k < s_movers.size() && vi < 0; k++)
			if (VehOf(s_movers[k]))
				vi = int(k);
		if (kind == 2)
		{
			if (mi < 0)
				mi = vi >= 0 ? vi : (s_movers.empty() ? -1 : 0);
			CBaseEntity *pm = mi >= 0 ? (CBaseEntity *)s_movers[mi].ent : nullptr;
			if (!pm)
			{
				CONSOLE_ECHO("ls_ride gonetest 2: no mover on this map\n");
				return;
			}
			int on = 0;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
				on += UTIL_PlayerByIndex(i) && s_bot[i].mover == mi && s_bot[i].phase != P_NONE;
			UTIL_Remove(pm);
			CONSOLE_ECHO("ls_ride gonetest 2: mover %d (%s) removed with %d bots on or heading for it; reads as gone this frame: %s\n", mi,
				s_kindName[s_movers[mi].kind], on, s_movers[mi].ent ? "no" : "yes");
			s_goneTest = 2;
			s_goneTestSlot = 0;
			s_goneTestAt = gpGlobals->time + 3.0f;
			return;
		}
		CFuncVehicle *v = vi >= 0 ? VehOf(s_movers[vi]) : nullptr;
		CBasePlayer *pBot = nullptr;
		for (int i = 1; i <= gpGlobals->maxClients && !pBot; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && p->IsBot() && p->IsAlive())
				pBot = p;
		}
		if (!v || !pBot)
		{
			CONSOLE_ECHO("ls_ride gonetest %d: %s\n", kind, !v ? "no vehicle on this map" : "no bot alive");
			return;
		}
		v->m_pDriver = pBot;	// (as if it got in; the stock code clears it only when the driver gets out)
		if (kind == 1)
		{
			s_goneTestSlot = pBot->entindex();
			s_goneTestWas = pBot;
			s_goneTest = 1;
			s_goneTestStage = 0;
			s_goneTestAt = gpGlobals->time + 1.0f;
			CONSOLE_ECHO("ls_ride gonetest 1: %s made driver of mover %d, kicked\n", STRING(pBot->pev->netname), vi);
			char cmd[64];
			Q_snprintf(cmd, sizeof(cmd), "kick #%d\n", GETPLAYERUSERID(pBot->edict()));
			SERVER_COMMAND(cmd);
		}
		else
		{
			CONSOLE_ECHO("ls_ride gonetest 3: %s made driver of mover %d; changing map now\n", STRING(pBot->pev->netname), vi);
			char cmd[96];
			Q_snprintf(cmd, sizeof(cmd), "changelevel %s\n", STRING(gpGlobals->mapname));
			SERVER_COMMAND(cmd);
		}
		return;
	}
	if (FStrEq(what, "stoptest"))
	{
		StopTest();
		return;
	}
	// (tests) ls_ride go <mover> [stop] [bots]: the nearest bots off to ride it from that stop to its next
	if (FStrEq(what, "go") && CMD_ARGC() > 2)
	{
		int mi = Q_atoi(CMD_ARGV(2));
		int st = CMD_ARGC() > 3 ? Q_atoi(CMD_ARGV(3)) : -1;
		int n = CMD_ARGC() > 4 ? Q_atoi(CMD_ARGV(4)) : 99;
		int sent = 0;
		for (int pass = 0; pass < 2 && sent < n; pass++)
			for (size_t k = 0; k < s_links.size() && sent < n; k++)
			{
				const Link &l = s_links[k];
				if (l.mover != mi || (st >= 0 && l.from != st))
					continue;
				for (int i = 1; i <= gpGlobals->maxClients && sent < n; i++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(i);
					if (!p || !p->IsBot() || !p->IsAlive() || s_bot[i].phase != P_NONE)
						continue;
					Begin(static_cast<CCSBot *>(p), s_bot[i], int(k));
					sent++;
				}
			}
		CONSOLE_ECHO("ls_ride: %d bots sent to ride mover %d\n", sent, mi);
		return;
	}
	// (tests) ls_ride drive [bots]: bots off for a drive in the nearest free vehicles
	if (FStrEq(what, "drive"))
	{
		int n = CMD_ARGC() > 2 ? Q_atoi(CMD_ARGV(2)) : 99;
		int sent = 0;
		for (int i = 1; i <= gpGlobals->maxClients && sent < n; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot() || !p->IsAlive() || s_bot[i].phase != P_NONE)
				continue;
			int vi = FreeVehicle(p, 4000.0f);
			if (vi < 0)
				break;
			CNavArea *far = nullptr;
			for (int tries = 0; tries < 16 && !far; tries++)
			{
				CNavArea *a = s_areas[RANDOM_LONG(0, int(s_areas.size()) - 1)];
				if ((*a->GetCenter() - p->pev->origin).IsLengthGreaterThan(1200.0f) && GhostOf(a) < 0)
					far = a;
			}
			if (!far)
				continue;
			s_bot[i].driveGoal = *far->GetCenter();
			s_bot[i].driveStay = false;
			s_bot[i].haveGoal = true;
			s_bot[i].driveUntil = gpGlobals->time + 90.0f;
			StartDrive(static_cast<CCSBot *>(p), s_bot[i], vi, "drive: sent (ls_ride drive)");
			sent++;
		}
		CONSOLE_ECHO("ls_ride: %d bots sent for a drive\n", sent);
		return;
	}
	// (tests: ls_ride probe x1 y1 x2 y2 z - the floor every 16 u along a line, traced down from z, with a player's hull)
	if (FStrEq(what, "probe") && CMD_ARGC() >= 7)
	{
		Vector a(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(6))), b2(Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)), Q_atof(CMD_ARGV(6)));
		float len = (b2 - a).Make2D().Length();
		for (float t = 0.0f; t <= len; t += 16.0f)
		{
			Vector p = a + (b2 - a) * (len > 0.0f ? t / len : 0.0f);
			TraceResult tr;
			UTIL_TraceHull(p, p - Vector(0, 0, 1200.0f), ignore_monsters, head_hull, nullptr, &tr);
			CBaseEntity *hit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			CONSOLE_ECHO("probe %.0f %.0f: floor %.0f (normal z %.2f)%s%s\n", p.x, p.y, tr.vecEndPos.z - 18.0f, tr.vecPlaneNormal.z, tr.fStartSolid ? " start-solid" : "",
				hit && hit->entindex() ? STRING(hit->pev->classname) : "");
		}
		return;
	}
	// (tests: ls_ride guns - each mounted gun, where it's stood at, the nav and the ladders round it)
	if (FStrEq(what, "guns"))
	{
		for (size_t gi = 0; gi < s_guns.size(); gi++)
		{
			const Gun &g = s_guns[gi];
			CBaseEntity *pc = g.controls;
			CBaseEntity *pt = g.tank;
			Vector at = g.useAt;
			CNavArea *na = TheNavAreaGrid.GetNearestNavArea(&at, true);
			CONSOLE_ECHO("gun %d %s (%s): controls %.0f %.0f z %.0f..%.0f, stand %.0f %.0f %.0f, reach %d, area #%d (z %.0f, %d ways out)\n", int(gi),
				pt ? STRING(pt->pev->targetname) : "?", pt ? STRING(pt->pev->classname) : "?", at.x, at.y, pc ? pc->pev->absmin.z : 0.0f, pc ? pc->pev->absmax.z : 0.0f,
				g.standAt.x, g.standAt.y, g.standAt.z, int(g.reach), na ? na->GetID() : 0, na ? na->GetCenter()->z : 0.0f,
				na ? na->GetAdjacentCount(NORTH) + na->GetAdjacentCount(SOUTH) + na->GetAdjacentCount(EAST) + na->GetAdjacentCount(WEST) : 0);
			for (auto lad : TheNavLadderList)
				if ((lad->m_top - at).Make2D().IsLengthLessThan(600.0f))
					CONSOLE_ECHO("   nav ladder %.0f %.0f z %.0f..%.0f, top area %d bottom area %d\n", lad->m_top.x, lad->m_top.y, lad->m_bottom.z, lad->m_top.z,
						lad->m_topForwardArea ? lad->m_topForwardArea->GetID() : 0, lad->m_bottomArea ? lad->m_bottomArea->GetID() : 0);
			edict_t *pe = nullptr;
			while (!FNullEnt(pe = FIND_ENTITY_BY_CLASSNAME(pe, "func_ladder")))
			{
				Vector lm = (pe->v.absmin + pe->v.absmax) * 0.5f;
				if ((lm - at).Make2D().IsLengthLessThan(600.0f))
					CONSOLE_ECHO("   func_ladder %.0f %.0f z %.0f..%.0f\n", lm.x, lm.y, pe->v.absmin.z, pe->v.absmax.z);
			}
			// areas within 300 u of the controls, by height
			for (auto a : TheNavAreaList)
				if ((*a->GetCenter() - at).Make2D().IsLengthLessThan(300.0f) && a->GetCenter()->z > at.z - 250.0f)
					CONSOLE_ECHO("   area #%d at %.0f %.0f %.0f (%.0f x %.0f)\n", a->GetID(), a->GetCenter()->x, a->GetCenter()->y, a->GetCenter()->z,
						a->GetExtent()->SizeX(), a->GetExtent()->SizeY());
		}
		return;
	}
	// (tests: ls_ride gun [n] - n bots on foot sent to the nearest free mounted guns)
	if (FStrEq(what, "gun"))
	{
		int n = CMD_ARGC() > 2 ? Q_atoi(CMD_ARGV(2)) : 99;
		int only = CMD_ARGC() > 3 ? Q_atoi(CMD_ARGV(3)) : -1;	// (that gun only)
		int sent = 0;
		for (int i = 1; i <= gpGlobals->maxClients && sent < n; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot() || !p->IsAlive() || s_bot[i].phase != P_NONE)
				continue;
			int best = -1;
			if (only >= 0 && only < int(s_guns.size()) && GunFree(only, i))
				best = only;
			else if (only >= 0)
				continue;
			float bestD = 4000.0f;
			for (size_t gi = 0; gi < s_guns.size() && only < 0; gi++)
			{
				float d = (s_guns[gi].useAt - p->pev->origin).Length();
				if (GunFree(int(gi), i) && d < bestD && GunReachable(static_cast<CCSBot *>(p), s_guns[gi]))
				{
					bestD = d;
					best = int(gi);
				}
			}
			if (best < 0)
				continue;
			s_bot[i].gun = best;
			s_guns[best].by = i;
			s_bot[i].gunSeenAt = gpGlobals->time;
			s_bot[i].boardFrom = p->pev->origin;
			SetPhase(static_cast<CCSBot *>(p), s_bot[i], P_GUNTO, "gun: sent (ls_ride gun)");
			sent++;
		}
		CONSOLE_ECHO("ls_ride: %d bots sent to mounted guns\n", sent);
		return;
	}
	if (FStrEq(what, "pathdump"))
	{
		Q_strlcpy(s_pathDump, CMD_ARGC() > 2 ? CMD_ARGV(2) : "");
		return;
	}
	if (FStrEq(what, "kartprobe"))
	{
		// (tests: a kart's shape round its seat, in its own frame - the top a point trace finds over each spot (z), and where a
		// crouched body's middle rests there (c, '-' none), every 8)
		CFuncVehicle *v = nullptr;
		for (const Mover &m : s_movers)
			if ((v = VehOf(m)) != nullptr)
				break;
		if (!v)
			return;
		UTIL_MakeVectors(v->pev->angles);
		Vector vf = gpGlobals->v_forward, vr = gpGlobals->v_right;
		CONSOLE_ECHO("kart at %.0f %.0f %.0f, controls %.0f %.0f %.0f .. %.0f %.0f %.0f; rows y from 40 down, columns x -64..72\n", v->pev->origin.x, v->pev->origin.y, v->pev->origin.z,
			v->m_controlMins.x, v->m_controlMins.y, v->m_controlMins.z, v->m_controlMaxs.x, v->m_controlMaxs.y, v->m_controlMaxs.z);
		for (int y = 40; y >= -40; y -= 8)
		{
			char line[512] = "";
			for (int x = -64; x <= 72; x += 8)
			{
				Vector at = v->pev->origin + vf * float(x) - vr * float(y);
				TraceResult tr;
				UTIL_TraceLine(at + Vector(0, 0, 70.0f), at - Vector(0, 0, 40.0f), ignore_monsters, ignore_glass, nullptr, &tr);
				int top = int(tr.vecEndPos.z - v->pev->origin.z);
				UTIL_TraceHull(at + Vector(0, 0, 70.0f), at - Vector(0, 0, 40.0f), ignore_monsters, head_hull, nullptr, &tr);
				char c[24];
				if (tr.fStartSolid)
					Q_snprintf(c, sizeof(c), "%4d/s ", top);
				else
					Q_snprintf(c, sizeof(c), "%4d/%-3d", top, int(tr.vecEndPos.z - v->pev->origin.z));
				Q_strlcat(line, c, sizeof(line));
			}
			CONSOLE_ECHO("y%4d %s\n", y, line);
		}
		return;
	}
	if (FStrEq(what, "reset"))
	{
		s_count = Counts();
		s_hop = HopCounts();
		CONSOLE_ECHO("ls_ride: counts reset\n");
		return;
	}
	for (size_t i = 0; i < s_movers.size(); i++)
	{
		const Mover &m = s_movers[i];
		CBaseEntity *p = m.ent;
		char fl[64] = "";
		for (size_t f = 0; f < m.floors.size() && f < 4; f++)
			Q_snprintf(fl + Q_strlen(fl), sizeof(fl) - Q_strlen(fl), " %+.0f", m.floors[f]);
		CONSOLE_ECHO("mover %d: %s '%s' at %.0f %.0f %.0f speed %.0f, box %.0f %.0f %.0f - %.0f %.0f %.0f, floors%s, %d stops%s, %d starters, %d ghost areas, riders %d heading %d%s\n", int(i),
			s_kindName[m.kind], m.name, p ? p->pev->origin.x : 0.0f, p ? p->pev->origin.y : 0.0f, p ? p->pev->origin.z : 0.0f, m.speed, m.mins.x, m.mins.y, m.mins.z,
			m.maxs.x, m.maxs.y, m.maxs.z, fl, int(m.stops.size()), m.loop ? " (a loop)" : "", int(m.starters.size()), int(m.ghost.size()), m.riders, m.heading, Alive(m) ? "" : " (gone)");
		for (size_t s = 0; s < m.stops.size(); s++)
		{
			const Stop &st = m.stops[s];
			if (!st.rest && st.board.empty())
				continue;
			CONSOLE_ECHO("  stop %d: %.0f %.0f %.0f%s%s%s%s, %d areas beside it (floor +%.0f; nearest area %.0f off, %.0f below)%s\n", int(s), st.origin.x, st.origin.y, st.origin.z,
				st.rest ? "" : " (passes)", st.trig ? " waits for a trigger" : "", st.seen ? " (seen)" : "", m.jump[s] ? " (teleports on)" : "", int(st.board.size()), st.floor, st.nearGap, st.nearDz,
				m.atStop == int(s) ? " - there now" : "");
		}
		for (int si : m.starters)
		{
			CBaseEntity *pSw = s_switches[si].ent;
			CONSOLE_ECHO("  starter: %s '%s' at %.0f %.0f %.0f\n", pSw ? STRING(pSw->pev->classname) : "?", pSw ? STRING(pSw->pev->target) : "", s_switches[si].at.x,
				s_switches[si].at.y, s_switches[si].at.z);
		}
	}
	CONSOLE_ECHO("%d ride links\n", int(s_links.size()));
	for (size_t k = 0; k < s_links.size() && k < 16; k++)
		CONSOLE_ECHO("  link %d: mover %d stop %d -> %d, cost %.0f (now %.0f)\n", int(k), s_links[k].mover, s_links[k].from, s_links[k].to, s_links[k].cost, LinkCost(nullptr, int(k)));
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		const RBot &b = s_bot[i];
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || b.phase == P_NONE)
			continue;
		CONSOLE_ECHO("  %s: %s mover %d stop %d -> %d%s%s at %.0f %.0f %.0f, to %.0f %.0f %.0f, hit %s\n", STRING(p->pev->netname), s_phaseName[b.phase], b.mover, b.from, b.to,
			b.joy ? " (joyride)" : "", b.stay ? " (staying on)" : "", p->pev->origin.x, p->pev->origin.y, p->pev->origin.z, b.spot.x, b.spot.y, b.spot.z, b.lastHit);
	}
}

// A new map: nothing read is kept - a ride's areas, links and stops were the last nav's, its entities the last map's
// (ServerDeactivate, as the old map goes, and ServerActivate, before the new nav loads)
void LsRideMapStart()
{
	s_ready = false;
	s_map[0] = 0;
	s_navFor = -1;
	s_roundFor = -2.0f;
	s_rebuildAt = -1.0f;
	s_areas.clear();
	s_links.clear();
	s_linkFrom.clear();
	s_ghostOf.clear();
	s_movers.clear();
	s_moversGen++;		// (every bot's mover, stop, link and gun indexes dropped at its next tick)
	s_switches.clear();	// (handles to the last map's entities: a new map's edicts can match one - same slot, same serial)
	s_guns.clear();
	s_clear.clear();

	s_room.clear();
	for (Hot &h : s_hot)
		h = Hot();		// (times from the last map: the clock starts over)
	for (int i = 0; i <= MAX_CLIENTS; i++)
	{
		s_bot[i].phase = P_NONE;
		s_bot[i].mover = -1;
		s_bot[i].link = -1;
		s_bot[i].gun = -1;
		s_bot[i].backTo = -1;
		s_bot[i].pressDoor = nullptr;
		s_offMover[i] = -1;
		s_offAt[i] = 0.0f;
		s_rideAwayUntil[i] = 0.0f;
	}
}
