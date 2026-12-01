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

static bool s_zeOn = false;
static bool s_zeEnd = false;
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
};
static std::vector<ZeSwitch> s_zeSw;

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

// a point inside one of the entity's own brushes (a hurt's box is mostly air round the escape)
static bool ZeInBrush(CBaseEntity *pEnt, const Vector &pos)
{
	TraceResult tr;
	Vector to = pos + Vector(0, 0, 1);
	TRACE_MODEL(pos, to, point_hull, pEnt->edict(), &tr);
	return tr.fStartSolid || tr.fAllSolid;
}

void LsModeBlockEnt(int ent, float secs);	// (cs_bot_ls_modes.cpp)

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
		s_zeSw.push_back(sw);
	};
	for (auto cls : s_use)
		for (pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
			add(pEnt, ZE_SW_USE);
	for (auto cls : s_walk)
		for (pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
			add(pEnt, ZE_SW_WALK);
	for (pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_breakable")) != nullptr;)
		if (pEnt->pev->takedamage != DAMAGE_NO)
			add(pEnt, ZE_SW_SHOOT);

	// the escape: nav areas outside the hurt's brushes (holes in its box, or beyond it), the patch the end's switch is in or nearest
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
		if (!inBrush)
			spared.push_back(area);
		boxed += inBox ? 1 : 0;
	}
	// (patches: areas joined walking)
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
					for (size_t j = 0; j < spared.size(); j++)
						if (patch[j] < 0 && spared[j] == conn.area)
						{
							patch[j] = int(i);
							todo.push_back(j);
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
				near = Q_min(near, (*spared[i]->GetCenter() - e).LengthSquared());
		}
		float score = ends.empty() ? -size : near;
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
			s_zeRadius = Q_max(s_zeRadius, (*area->GetCenter() - s_zeAt).Make2D().Length());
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
	if ((s_zeLoose || !s_zeHaveZone) && !ends.empty())
		s_zeRide = LsRideEscape(ends[0], 900.0f, &s_zeRideBoard);
	if (s_zeRide >= 0)
		CONSOLE_ECHO("ls_mode ze: the escape is a ride (mover %d, on at stop %d)\n", s_zeRide, s_zeRideBoard);
	CONSOLE_ECHO("ls_mode ze: %d end hurt(s), %d areas in its box, %d of them spared; the escape %s (%d areas, r %.0f at %.0f %.0f %.0f), %d switches, %d set the end off\n",
		int(s_zeHurts.size()), boxed, int(spared.size()), s_zeHaveZone ? "found" : "not found", int(s_zeZone.size()), s_zeRadius, s_zeAt.x, s_zeAt.y, s_zeAt.z,
		int(s_zeSw.size()), endCount);
}

Vector LsZpOnMeshPublic(const Vector &pos);	// (cs_bot_ls_zombie.cpp)

static bool ZeFacing(CCSBot *me, const Vector &at, float degrees)
{
	UTIL_MakeVectors(me->pev->v_angle);
	Vector to = (at - me->GetEyePosition()).Normalize();
	return DotProduct(gpGlobals->v_forward, to) > Q_cos(degrees * M_PI / 180.0f);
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

// Once a moment: a new round reads the map again (its entities are new), a new nav too
static void ZeUpkeep()
{
	if (TheNavAreaList.empty())
		return;
	float roundAt = CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
	if (roundAt != s_zeRoundAt || s_zeNavFor != g_lsNavLoads)
	{
		s_zeRoundAt = roundAt;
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
	CONSOLE_ECHO("ls_mode ze on | off | end | status\n");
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
			if (tr.flFraction < 1.0f && tr.pHit && ZeGate(CBaseEntity::Instance(tr.pHit)))
			{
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
bool CCSBot::LsZePress(int si)
{
	ZeSwitch &sw = s_zeSw[si];
	CBaseEntity *pSw = sw.ent;
	if (!pSw)
		return false;
	float now = gpGlobals->time;
	int me = entindex();
	Vector at = ZeSwitchAt(sw);
	float dist = (at - pev->origin).Length();
	if (sw.claim && sw.claim != me && now < sw.claimUntil)
		return false;
	if (sw.claim != me && ZeSomeoneCloser(this, at, dist))
		return false;
	if (sw.claim != me || sw.since < 0.0f)
		sw.since = now;
	sw.claim = me;
	sw.claimUntil = now + 2.0f;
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
		// (glass, boards: shot from where it stands, if it sees it)
		if (dist < 1200.0f && IsVisible(&at, false) && !IsAttacking())
		{
			SetLookAt("Loner-Strike: ze shoot it", &at, PRIORITY_HIGH, 0.6f);
			if (ZeFacing(this, at, 8.0f))
			{
				if (IsUsingKnife() || IsUsingGrenade())
					EquipBestWeapon(MUST_EQUIP);
				PrimaryAttack();
			}
			LsWhy("ze: shooting the way open");
			return true;
		}
		LsModeMove(LsZpOnMeshPublic(at), true);
		return true;
	}
	if (sw.kind == ZE_SW_WALK)
	{
		Vector to = LsZpOnMeshPublic(at);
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
bool CCSBot::LsZeHumanTick()
{
	if (!s_zeOn)
		return false;
	ZeUpkeep();
	if (s_zeHurts.empty() && s_zeSw.empty())
		return false;
	float now = gpGlobals->time;
	if (now < m_lsZeThinkAt)
		return true;
	m_lsZeThinkAt = now + RANDOM_FLOAT(0.35f, 0.6f);
	if (IsOnLadder() || !LsFree())
		return true;
	int me = entindex();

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
	if (s_zeRide >= 0 && LsRideJoin(this, s_zeRide, s_zeRideBoard))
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
				if (s_zeSw[i].end && ZeReady(s_zeSw[i]) && LsZeEndTime(int(i)) && LsZePress(int(i)))
					return true;
		if (m_lsZeHoldFor != 2)
		{
			m_lsZeHoldFor = 2;
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			LsModeSetGoal(LS_GOAL_DEFEND, s_zeAt, Q_max(120.0f, Q_min(s_zeRadius, 300.0f)), 0, 85, 0.0f);
			LsWhy("ze: holding the escape");
		}
		return true;
	}

	// the end's switch on the way, the others near enough: pressed
	if (!s_zeEnd && !riding)
		for (size_t i = 0; i < s_zeSw.size(); i++)
			if (s_zeSw[i].end && ZeReady(s_zeSw[i]) && LsZeEndTime(int(i)) && LsZePress(int(i)))
				return true;

	Vector goal = riding ? rideAt : s_zeHaveZone ? s_zeAt : pev->origin;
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
	if (pGate)
	{
		if (FClassnameIs(pGate->pev, "func_breakable") && pGate->pev->takedamage != DAMAGE_NO && pGate->pev->health < 3000.0f)
		{
			Vector at = (pGate->pev->absmin + pGate->pev->absmax) * 0.5f;
			if (IsVisible(&at, false) && !IsAttacking())
			{
				SetLookAt("Loner-Strike: ze shoot it", &at, PRIORITY_HIGH, 0.6f);
				if (ZeFacing(this, at, 8.0f))
				{
					if (IsUsingKnife() || IsUsingGrenade())
						EquipBestWeapon(MUST_EQUIP);
					PrimaryAttack();
				}
				LsWhy("ze: shooting the way open");
			}
			return true;
		}
		int si = ZeOpener(pGate, pev->origin);
		if (si >= 0 && LsZePress(si))
			return true;
		// (a hold: short of it, back the way it came, till it opens)
		if (m_lsZeHoldFor != 1 || (m_lsZeHoldAt - hold).IsLengthGreaterThan(200.0f))
		{
			m_lsZeHoldFor = 1;
			m_lsZeHoldAt = hold;
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			LsModeSetGoal(LS_GOAL_DEFEND, LsZpOnMeshPublic(hold), 160.0f, 0, 85, 0.0f);
			LsWhy("ze: holding, the way's shut");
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
