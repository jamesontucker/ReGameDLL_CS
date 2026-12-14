/*
*
*   Loner-Strike additions to the CZ bots: Grenade War (he_ maps: nothing but HE grenades, a new
*   one after every throw - mp_infinite_grenades). Gun Game's grenade level already throws an arc
*   that lands on them; here a bot plays a whole round of it the way people on an he_ server do:
*
*     - leads a runner: the grenade goes off a second and a half after it leaves the hand, so it's
*       thrown at where they'll be (the better ones read it further), not where they are
*     - banks it: off a wall or round the side of cover when the straight throw can't get there,
*       and lobs it over at someone it saw go behind cover a moment ago
*     - holds it: a throw that wouldn't land near them waits a moment for a better one (a newer
*       player lets go straight away)
*     - gets out of the way: a live grenade landing near it (one it saw coming, or heard bounce
*       close by) is run away from, a moment after it's noticed
*     - glass (he_glass and the like): someone standing on glass is thrown at their feet - the
*       blast breaks it and drops them
*     - a room with a wall down its middle nobody gets round (a fun map's grenade room), in any mode: lobbed
*       over, on the move on its own side (LsNwRoomTick)
*     - never into its own blast: a throw that would go off by itself isn't thrown
*
*   bot_ls_nadewar 1   0 off (Gun Game's grenade level throw only); 2 / 3 the Terrorists / the CTs
*                      only (one side against the stock throw, for tests)
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>

bool LsZeOn();	// (cs_bot_ls_ze.cpp)

cvar_t cv_bot_ls_nadewar = { "bot_ls_nadewar", "1", FCVAR_SERVER, 1.0f, nullptr };

const float LS_NW_FUSE = 1.5f;		// an HE goes off this long after the throw
const float LS_NW_RADIUS = 350.0f;	// ...and hurts out to here (dmg 100 x 3.5)

struct LsNw
{
	float holdSince = -1.0f;		// a throw waited for since then
	float coverAt = 0.0f;			// next lob at someone gone behind cover
	EntityHandle<CBaseEntity> nade;	// the grenade it's getting away from
	float nadeSeenAt = 0.0f;		// noticed then (it moves a reaction later)
	float fleeUntil = 0.0f;
	Vector fleeTo;
	float scanAt = 0.0f;
	int life = -1;					// (its skill noted in the trace once a life)
	float noteAt = 0.0f;
	float divideAt = 0.0f;			// next look for someone across a divide
	// a grenade room (LsNwRoomTick): in one, what it walks to, the throw it's winding up
	bool room = false;
	float roomAt = 0.0f;			// next look at whether it's in one
	float throwAt = -999.0f;		// a throw that gets there, last found then
	float roomNotTill = 0.0f;		// no throw gets there (a wall up to the ceiling): no grenade room for a while
	float acrossAt = -999.0f;		// someone across, with no way to them, last then
	int roomYes = 0;
	int roomLife = -1;
	EntityHandle<CBaseEntity> pistol;	// the pistol it came in with
	Vector roomPos;					// where it was last think (a teleport: out of it at once)
	std::vector<CNavArea *> side;	// the floor on its own side
	EntityHandle<CBaseEntity> pick;	// a grenade on the floor it's going for
	Vector goal;
	float goalUntil = 0.0f, pathAt = 0.0f;
	EntityHandle<CBasePlayer> at;	// who the throw's at
	float finerAt = 0.0f;			// the throw looked at again, the arm back (0 done)
	bool winding = false;			// the arm was back last think
	float letGoAt = -999.0f;
};
static LsNw s_lsNw[MAX_CLIENTS + 1];
static bool s_lsNwStill = false;				// planning a throw it'll stand still for
static const std::vector<CNavArea *> *s_lsNwSide = nullptr;	// ...that mustn't go off on this floor
static Vector s_lsNwFoe;						// ...nor with a wall between it and here

static bool LsNwOn(const std::vector<CNavArea *> &side, const Vector &at)
{
	Vector p = at + Vector(0, 0, 20.0f);
	CNavArea *area = TheNavAreaGrid.GetNavArea(&p, 300.0f);
	// (right by a wall: off the nav)
	if (!area)
		area = TheNavAreaGrid.GetNearestNavArea(&p);
	return area && std::find(side.begin(), side.end(), area) != side.end();
}

// A throw over a wall that falls short: goes off on its own side, or with the wall still between it and them
static bool LsNwShort(const std::vector<CNavArea *> &side, const Vector &burst)
{
	if (LsNwOn(side, burst))
		return true;
	TraceResult tr;
	UTIL_TraceLine(burst + Vector(0, 0, 4.0f), s_lsNwFoe + Vector(0, 0, 10.0f), ignore_monsters, nullptr, &tr);
	return tr.flFraction < 0.95f;
}

// In a grenade room now: grenades and nothing else, them across a divide nobody walks round
bool CCSBot::LsNadeRoom() const
{
	int i = ENTINDEX(ENT(pev));
	return i >= 1 && i <= MAX_CLIENTS && s_lsNw[i].room;
}

// Grenade War: grenades that come back after a throw, and nothing to shoot with
bool CCSBot::LsNadeWar() const
{
	// (or, with the map I/O on, a fun map's grenade arena: HE grenades and nothing else in hand; or
	// any grenade room, LsNwRoomTick)
	if (!LsFight() || cv_bot_ls_nadewar.value <= 0.0f || (infiniteGrenades.value <= 0.0f && !LsIoNadeArena() && !LsNadeRoom()))
		return false;
	// (2 or 3: the Terrorists or the CTs only - one side against stock, for tests)
	if ((cv_bot_ls_nadewar.value == 2.0f && m_iTeam != TERRORIST) || (cv_bot_ls_nadewar.value == 3.0f && m_iTeam != CT))
		return false;
	// (a grenade room with the pistol it came in with: nothing to shoot across there - LsNwRoomTick)
	if (m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] || (m_rgpPlayerItems[PISTOL_SLOT] && !LsNadeRoom()))
		return false;
	for (CBasePlayerItem *pItem = m_rgpPlayerItems[GRENADE_SLOT]; pItem; pItem = pItem->m_pNext)
		if (pItem->m_iId == WEAPON_HEGRENADE)
			return true;
	return false;
}

// An HE's flight from a spot at a speed, to where it goes off in secs (bounces and rolls as the
// game's grenade does; LsNadeFlight's sum)
Vector LsNwFly(const Vector &start, const Vector &vel0, float secs, edict_t *pIgnore)
{
	Vector pos = start, vel = vel0;
	const float gravity = 0.55f * 800.0f;
	const float backoff = 1.3f;
	const float dt = 0.07f;
	bool rolling = false;
	TraceResult tr;
	for (float t = 0.0f; t < secs; t += dt)
	{
		if (rolling)
		{
			float sp = float(vel.Length2D());
			if (sp < 10.0f)
				break;
			float slower = Q_max(0.0f, sp - (2.0f * sp + 60.0f) * dt);
			vel = vel * (slower / sp);
		}
		else
			vel.z -= gravity * dt;
		Vector next = pos + vel * dt;
		UTIL_TraceLine(pos, next, ignore_monsters, pIgnore, &tr);
		if (tr.fStartSolid)
			return pos;
		if (tr.flFraction < 1.0f)
		{
			Vector n = tr.vecPlaneNormal;
			pos = tr.vecEndPos + n * 1.0f;
			float into = float(DotProduct(vel, n));
			vel = vel - n * (backoff * into);
			if (n.z > 0.7f)
			{
				vel = vel * 0.8f;
				if (vel.z < 60.0f)
				{
					rolling = true;
					vel.z = 0.0f;
				}
			}
		}
		else
		{
			pos = next;
			if (rolling)
			{
				UTIL_TraceLine(pos, pos - Vector(0, 0, 6.0f), ignore_monsters, pIgnore, &tr);
				if (tr.flFraction >= 1.0f)
					rolling = false;
			}
		}
	}
	return pos;
}

// Where a throw with this view lands (the grenade code's view-to-throw, plus the thrower's own run)
static Vector LsNwThrowFrom(CCSBot *me, float pitch, float yaw)
{
	float tp = (pitch < 0.0f) ? -10.0f + pitch * (80.0f / 90.0f) : -10.0f + pitch * (100.0f / 90.0f);
	float speed = Q_min(750.0f, (90.0f - tp) * 6.0f);
	UTIL_MakeVectors(Vector(tp, yaw, 0.0f));
	Vector fwd = gpGlobals->v_forward;
	Vector eye = me->GetEyePosition();
	Vector src = eye + fwd * 16.0f;
	TraceResult tr;
	UTIL_TraceLine(eye, src, ignore_monsters, me->edict(), &tr);
	if (tr.flFraction < 1.0f)
		return eye;
	return LsNwFly(src, fwd * speed + (s_lsNwStill ? g_vecZero : me->pev->velocity), LS_NW_FUSE, me->edict());
}

// Glass under someone's feet (a breakable it stands on): where, true if so (and the pane)
static bool LsNwGlassUnder(CBasePlayer *p, Vector *at, edict_t **pane = nullptr)
{
	TraceResult tr;
	UTIL_TraceLine(p->pev->origin, p->pev->origin - Vector(0, 0, 72.0f), ignore_monsters, p->edict(), &tr);
	if (tr.flFraction >= 1.0f || !tr.pHit || FNullEnt(tr.pHit))
		return false;
	if (!FClassnameIs(tr.pHit, "func_breakable") || tr.pHit->v.takedamage == DAMAGE_NO || tr.pHit->v.health <= 0.0f)
		return false;
	*at = tr.vecEndPos;
	if (pane)
		*pane = tr.pHit;
	return true;
}

// Would a blast here break this pane? The game's HE blast hurts a breakable by the distance to
// its middle (RadiusDamage: 100 at the middle, nothing at 350), and the pane goes once that's
// its health left - a 150 one (he_glass) takes two, a 1 one (he_glass_2, he_glassfan) anything
static bool LsNwBreaks(edict_t *pane, const Vector &burst)
{
	Vector mid = (pane->v.absmin + pane->v.absmax) * 0.5f;
	float dmg = 100.0f - float((burst + Vector(0, 0, 1.0f) - mid).Length()) * (100.0f / LS_NW_RADIUS);
	return dmg > 0.0f && dmg >= pane->v.health;
}

// No teammate (nor itself) standing on glass the blast would break - friendly fire or not, the
// glass goes and they fall. (Only the pane they're on, and only if this blast breaks it: on
// he_glass every floor is glass, and "anyone on glass within 350" stopped nearly every throw
// at the glass under an enemy with a teammate anywhere near)
static bool LsNwGlassSafe(CCSBot *me, const Vector &burst)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || (p != me && me->BotRelationship(p) != CCSBot::BOT_TEAMMATE))
			continue;
		Vector feet;
		edict_t *pane = nullptr;
		if ((p->pev->origin - burst).IsLengthLessThan(LS_NW_RADIUS + 400.0f) && LsNwGlassUnder(p, &feet, &pane) && LsNwBreaks(pane, burst))
			return false;
	}
	return true;
}

static int s_lsNwGlassNo;	// (the last plan's throws turned down for a teammate's glass - the trace)

// The throw for a spot: straight at it from a low throw to a lob, then (the better players, and
// only when that won't get there) banked off something to the side. False: nothing lands near
bool CCSBot::LsNwPlan(const Vector &target, Vector *aim, Vector *burst, float *err)
{
	Vector eye = GetEyePosition();
	float yaw0 = float(atan2f(target.y - eye.y, target.x - eye.x) * (180.0f / 3.14159265f));
	float skill = LsSkill();
	static const float yaws[] = { 0.0f, -12.0f, 12.0f, -25.0f, 25.0f, -40.0f, 40.0f };
	int nYaw = skill < 0.35f ? 1 : skill < 0.65f ? 5 : 7;
	float best = 1e9f;
	bool found = false;
	s_lsNwGlassNo = 0;
	for (int k = 0; k < nYaw; k++)
	{
		// (a bank only when the straight throw can't get near)
		if (k == 1 && best < 110.0f)
			break;
		for (float pitch = 15.0f; pitch >= -55.0f; pitch -= 5.0f)
		{
			Vector end = LsNwThrowFrom(this, pitch, yaw0 + yaws[k]);
			// (not into its own blast)
			if ((end - pev->origin).IsLengthLessThan(LS_NW_RADIUS * 0.8f))
				continue;
			float d = float((end - target).Length());
			if (d < best && LsHeSafe(this, end) 
				// (over a wall: and a hand a little low still clears it)
				&& !(s_lsNwSide && (LsNwShort(*s_lsNwSide, end) || LsNwShort(*s_lsNwSide, LsNwThrowFrom(this, pitch + 2.5f, yaw0 + yaws[k])))))
			{
				if (!LsNwGlassSafe(this, end))
				{
					s_lsNwGlassNo++;
					continue;
				}
				best = d;
				found = true;
				*burst = end;
				UTIL_MakeVectors(Vector(pitch, yaw0 + yaws[k], 0.0f));
				// (over a wall, on the move: a spot far off - a near one's another angle a step later)
				*aim = eye + gpGlobals->v_forward * (s_lsNwSide ? 1500.0f : 300.0f);
			}
		}
	}
	*err = best;
	return found && best < 260.0f;
}

// Where to put it for someone: their feet on glass, or where they'll be when it goes off
static Vector LsNwTarget(CCSBot *me, CBasePlayer *p, bool *glass)
{
	Vector feet;
	edict_t *pane = nullptr;
	*glass = LsNwGlassUnder(p, &feet, &pane);
	if (*glass)
	{
		// (at their feet if that breaks it; a big pane breaks from nearer its middle - the
		// middle of it, on top, if they're still on it from there; else their feet anyway:
		// it hurts them and weakens the pane)
		if (LsNwBreaks(pane, feet))
			return feet;
		Vector mid = (pane->v.absmin + pane->v.absmax) * 0.5f;
		Vector top(mid.x, mid.y, pane->v.absmax.z + 2.0f);
		if (LsNwBreaks(pane, top))
		{
			Vector half = feet + (top - feet) * 0.5f;
			return LsNwBreaks(pane, half) ? half : top;
		}
		return feet;
	}
	float skill = me->LsSkill();
	// (the lead: most of the fuse for a good player, a little for a newer one; nobody runs in a
	// straight line that long, so never all of it)
	float lead = LS_NW_FUSE * (0.15f + 0.6f * skill) * (0.8f + 0.4f * me->LsTrait(0x4e01));
	Vector v = p->pev->velocity;
	Vector at = p->pev->origin + Vector(v.x, v.y, 0.0f) * lead;
	// (on the ground there, not in the air of a jump; and not the other side of a wall they're running at)
	TraceResult tr;
	UTIL_TraceLine(p->pev->origin, at, ignore_monsters, p->edict(), &tr);
	if (me->LsNadeRoom() && tr.flFraction < 1.0f)
		at = p->pev->origin + (at - p->pev->origin) * (0.9f * tr.flFraction);
	UTIL_TraceLine(at + Vector(0, 0, 20.0f), at - Vector(0, 0, 200.0f), ignore_monsters, p->edict(), &tr);
	if (tr.flFraction < 1.0f)
		at = tr.vecEndPos + Vector(0, 0, 4.0f);
	else
		at = p->pev->origin;
	return at;
}

// A throw at the threat (from the update, in place of Gun Game's): true when one was started
bool CCSBot::LsNwThrowAt(CBasePlayer *pThreat)
{
	int i = entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return false;
	LsNw &w = s_lsNw[i];
	float now = gpGlobals->time;
	bool glass;
	Vector target = LsNwTarget(this, pThreat, &glass);
	Vector aim, burst;
	float err;
	bool ok = LsNwPlan(target, &aim, &burst, &err);
	float skill = LsSkill();
	// (good enough now, or it's waited as long as it will; glass has room - the whole pane breaks)
	float tol = (glass ? 120.0f : 60.0f) + 110.0f * (1.0f - skill);
	if (w.holdSince < 0.0f)
		w.holdSince = now;
	float waited = now - w.holdSince;
	float patience = 0.2f + 1.2f * skill * (1.1f - LsAggro());
	if (now >= w.noteAt)
	{
		w.noteAt = now + 2.0f;
		LsTraceNote(UTIL_VarArgs("nadewar: plan %s err %.0f tol %.0f waited %.1f range %.0f%s glassno %d", ok ? "ok" : "none", err, tol, waited,
			float((pThreat->pev->origin - pev->origin).Length()), glass ? " glass" : "", s_lsNwGlassNo));
	}
	if (ok && (err < tol || waited > patience))
	{
		w.holdSince = -1.0f;
		ThrowGrenade(&aim);
		LsWhy(glass ? "nadewar: glass under them" : err > 110.0f ? "nadewar: throw (rough)" : "nadewar: throw");
		return true;
	}
	return false;
}

// Someone seen through a see-through wall (a pane or a fence, a func_wall drawn thin): in plain view to a
// player, though nothing is shot or walked through it, and the bots' own sight stops at it
static bool LsNwThroughPane(CCSBot *me, CBasePlayer *p)
{
	Vector from = me->GetEyePosition();
	edict_t *ignore = me->edict();
	bool pane = false;
	for (int hop = 0; hop < 3; hop++)
	{
		TraceResult tr;
		UTIL_TraceLine(from, p->pev->origin, ignore_monsters, ignore, &tr);
		if (tr.fStartSolid || tr.fAllSolid)
			return false;
		if (tr.flFraction >= 1.0f)
			return pane;
		if (FNullEnt(tr.pHit) || tr.pHit->v.rendermode == kRenderNormal || tr.pHit->v.renderamt >= 250.0f
			|| !(FClassnameIs(tr.pHit, "func_wall") || FClassnameIs(tr.pHit, "func_breakable") || FClassnameIs(tr.pHit, "func_wall_toggle")))
			return false;
		pane = true;
		from = tr.vecEndPos;
		ignore = tr.pHit;
	}
	return false;
}

// ---- a grenade room with a wall down its middle -------------------------------------------------------
// (fun_allinone: grenades on the floor either side of a see-through wall 160 high) Nobody gets across and
// nothing's shot across: it's played as people do - a grenade off the floor, over the wall, the next one, on
// the move and spread out over their own side. By the bot and where it is, not by the mode or the map: it has
// grenades (or a knife, with grenades lying on its side) and no gun, enemies are near, and there's no walking
// to them. A gun (but the spawn pistol, with nobody to shoot at), a teleport or a way to them ends it there and then.

// The floor it can walk to from where it is, near enough to be its side of the room
static void LsNwSideOf(CCSBot *me, CNavArea *from, std::vector<CNavArea *> &side)
{
	side.clear();
	side.push_back(from);
	PathCost cost(me, FASTEST_ROUTE, true);
	for (size_t k = 0; k < side.size() && side.size() < 200; k++)
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (const NavConnect &c : *side[k]->GetAdjacentList((NavDirType)dir))
			{
				CNavArea *to = c.area;
				if (!to || (*to->GetCenter() - me->pev->origin).Make2D().IsLengthGreaterThan(1100.0f)
					|| std::find(side.begin(), side.end(), to) != side.end() || cost(to, side[k], nullptr) < 0.0f)
					continue;
				side.push_back(to);
			}
}

// A grenade lying on its side nobody nearer is going for (null none)
static CBaseEntity *LsNwFloorNade(CCSBot *me, const LsNw &w)
{
	CBaseEntity *pBest = nullptr;
	float bestD = 1200.0f;
	static const char *const kinds[] = { "armoury_entity", "weaponbox" };
	for (const char *kind : kinds)
	{
		CBaseEntity *p = nullptr;
		while ((p = UTIL_FindEntityByClassname(p, kind)) != nullptr)
		{
			if ((p->pev->effects & EF_NODRAW) || p->pev->solid == SOLID_NOT || FStringNull(p->pev->model))
				continue;
			if (!FStrEq(STRING(p->pev->model), "models/w_hegrenade.mdl"))
				continue;
			float d = float((p->pev->origin - me->pev->origin).Length());
			// (a bit of a wander between them, not everyone to the one in the corner)
			if (d >= bestD || !LsNwOn(w.side, p->pev->origin))
				continue;
			bool taken = false;
			for (int i = 1; i <= gpGlobals->maxClients && !taken; i++)
			{
				CBasePlayer *pM = UTIL_PlayerByIndex(i);
				if (pM && pM != me && pM->IsAlive() && s_lsNw[i].room && (CBaseEntity *)s_lsNw[i].pick == p
					&& (pM->pev->origin - p->pev->origin).Length() < d)
					taken = true;
			}
			if (!taken)
			{
				bestD = d;
				pBest = p;
			}
		}
	}
	return pBest;
}

// In one or not (before the state machine, each think)
void CCSBot::LsNwRoomTick()
{
	int i = entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return;
	LsNw &w = s_lsNw[i];
	float now = gpGlobals->time;
	// (the pistol it spawned with and came in with - fun_allinone's start takes it off some and not others -
	// counts for nothing while there's nobody to shoot with it; one got in there, or someone in its sights: out)
	CBasePlayerItem *pPistol = m_rgpPlayerItems[PISTOL_SLOT];
	bool pistol = pPistol && (IsEnemyVisible() || (w.room ? (CBaseEntity *)w.pistol != pPistol : GetTimeSinceLastSawEnemy() < 2.0f));
	bool out = !IsAlive() || w.roomLife != m_iNumSpawns || (pev->origin - w.roomPos).IsLengthGreaterThan(300.0f) || w.roomAt > now + 5.0f
		|| m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] || pistol || !LsFight() || cv_bot_ls_nadewar.value <= 0.0f;
	w.roomPos = pev->origin;
	w.roomLife = m_iNumSpawns;
	// (grenades that come back after every throw: Grenade War, which plays its own maps' walls and nets better)
	if (out || infiniteGrenades.value > 0.0f || LsZpOn() || LsZeOn() || LsDrOn() || LsSjOn() || IsCarryingBomb() || LsPuppetActive() || LsOrderActive())
	{
		if (w.room)
			LsWhy("nadewar: out of the grenade room");
		w.room = false;
		w.roomYes = 0;
		w.roomAt = out && w.roomAt > now + 5.0f ? 0.0f : w.roomAt;
		return;
	}
	if (now < w.roomAt || !m_lastKnownArea || (CSGameRules() && CSGameRules()->IsFreezePeriod()))
		return;
	w.roomAt = now + RANDOM_FLOAT(0.4f, 0.6f);
	// someone near, and a way to them or not
	int near = 0;
	bool way = false;
	for (int k = 1; k <= gpGlobals->maxClients && !near; k++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(k);
		if (p && p != this && p->IsAlive() && IsEnemy(p) && (p->pev->origin - pev->origin).Make2D().IsLengthLessThan(1300.0f)
			&& Q_fabs(p->pev->origin.z - pev->origin.z) < 400.0f)
			near++;
	}
	bool yes = false;
	if (near)
	{
		LsNwSideOf(this, m_lastKnownArea, w.side);
		yes = (LsHasNade(WEAPON_HEGRENADE) || LsNwFloorNade(this, w) != nullptr) && (now >= w.roomNotTill || w.roomNotTill > now + 60.0f);
		int looked = 0;
		bool across = false;
		for (int k = 1; k <= gpGlobals->maxClients && yes && !way && looked < 3; k++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(k);
			if (!p || p == this || !p->IsAlive() || !IsEnemy(p) || (p->pev->origin - pev->origin).Make2D().IsLengthGreaterThan(1300.0f)
				|| Q_fabs(p->pev->origin.z - pev->origin.z) >= 400.0f)
				continue;
			Vector at = p->pev->origin;
			CNavArea *to = TheNavAreaGrid.GetNavArea(&at, 160.0f);
			if (!to)
				continue;	// (in the air, or off the nav: says nothing)
			looked++;
			PathCost cost(this, FASTEST_ROUTE, true);
			if (std::find(w.side.begin(), w.side.end(), to) != w.side.end() || NavAreaTravelDistance(m_lastKnownArea, to, cost) >= 0.0f)
				way = true;
			else
				across = true;
		}
		if (across && !way)
			w.acrossAt = now;
		yes = yes && across && !way;
	}
	if (yes)
		w.roomYes++;
	else if (way || now - w.acrossAt > 2.0f)
		w.roomYes = 0;
	bool was = w.room;
	w.room = w.roomYes >= 2;
	// (a grenade in hand for a while and not one throw that'd get there: not that sort of wall - a fun map's
	// start, both teams shut in either side of it - so on with the map)
	if (w.room && was && (!LsHasNade(WEAPON_HEGRENADE) || m_isWaitingToTossGrenade || now < w.fleeUntil))
		w.throwAt = now;
	// (none lying about for more: sooner)
	if (w.room && was && now - w.throwAt > (LsNwFloorNade(this, w) ? 10.0f : 2.5f))
	{
		w.room = false;
		w.roomYes = 0;
		w.roomNotTill = now + 15.0f;
	}
	if (w.room != was)
	{
		w.throwAt = now;
		w.pistol = pPistol;
		// (one on its way out already, at whoever it saw coming in: over the wall with it)
		if (w.room && m_isWaitingToTossGrenade)
		{
			w.at = GetEnemy();
			w.finerAt = now;
		}
		w.pick = nullptr;
		w.goalUntil = 0.0f;
		if (!w.room)
			w.finerAt = 0.0f;
		LsWhy(w.room ? "nadewar: a grenade room" : "nadewar: out of the grenade room");
	}
}

// On the move on its own side (after the state machine): a grenade off the floor, or somewhere else to
// throw from - away from the others, not up against the wall
void CCSBot::LsNwRoomMove()
{
	LsNw &w = s_lsNw[entindex()];
	float now = gpGlobals->time;
	if (IsAttacking() || IsOnLadder() || m_isWaitingToTossGrenade || now < w.fleeUntil || w.side.empty())
		return;
	bool nade = LsHasNade(WEAPON_HEGRENADE);
	CBaseEntity *pPick = w.pick;
	if (pPick && (nade || (pPick->pev->effects & EF_NODRAW) || pPick->pev->solid == SOLID_NOT))
	{
		w.pick = pPick = nullptr;
		w.goalUntil = 0.0f;
	}
	if (now >= w.goalUntil || w.goalUntil > now + 10.0f || (pev->origin - w.goal).Make2D().IsLengthLessThan(pPick ? 10.0f : 45.0f))
	{
		if (!nade)
		{
			w.pick = pPick = LsNwFloorNade(this, w);
			if (pPick)
				w.goal = pPick->pev->origin;
		}
		if (!pPick)
		{
			// somewhere else on its side: a good throw off them, room round it
			float best = -1.0e9f;
			for (int tries = 0; tries < 24; tries++)
			{
				CNavArea *area = w.side[RANDOM_LONG(0, int(w.side.size()) - 1)];
				const Extent *e = area->GetExtent();
				Vector at(RANDOM_FLOAT(e->lo.x, e->hi.x), RANDOM_FLOAT(e->lo.y, e->hi.y), 0.0f);
				at.z = area->GetZ(&at);
				float score = RANDOM_FLOAT(0.0f, 60.0f);
				float d = float((at - pev->origin).Make2D().Length());
				if (d < 120.0f)
					score -= 120.0f;
				if (d > 450.0f)
					score -= 0.3f * (d - 450.0f);
				float foe = 1.0e9f;
				for (int k = 1; k <= gpGlobals->maxClients; k++)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(k);
					if (!p || p == this || !p->IsAlive())
						continue;
					if (IsEnemy(p))
					{
						foe = Q_min(foe, float((p->pev->origin - at).Make2D().Length()));
						continue;
					}
					Vector mate = s_lsNw[k].room && s_lsNw[k].goalUntil > now ? s_lsNw[k].goal : p->pev->origin;
					float m = Q_min(float((mate - at).Make2D().Length()), float((p->pev->origin - at).Make2D().Length()));
					score -= 1.2f * Q_max(0.0f, 190.0f - m);
				}
				// (close enough to throw, not so close it's their grenades' favorite)
				score -= 0.6f * Q_max(0.0f, 420.0f - foe) + 0.3f * Q_max(0.0f, foe - 850.0f);
				if (score > best)
				{
					best = score;
					w.goal = at;
				}
			}
		}
		w.goalUntil = now + RANDOM_FLOAT(2.0f, 3.5f);
		w.pathAt = 0.0f;
	}
	bool mine = IsMovingTo() && HasPath() && (m_path[m_pathLength - 1].pos - w.goal).Make2D().IsLengthLessThan(48.0f);
	if (!mine && now >= w.pathAt)
	{
		w.pathAt = now + 0.5f;
		MoveTo(&w.goal, FASTEST_ROUTE);
		Run();
		ForceRun(4.0f);
	}
}

// The throw over: at someone seen through the wall (or over it), or - a wall there's no seeing through -
// where it can tell they are: seen a moment ago, or heard running about
void CCSBot::LsNwDivide()
{
	float now = gpGlobals->time;
	LsNw &w = s_lsNw[entindex()];
	float skill = LsSkill();
	// the arm back: where they've got to by now, once, before it goes
	if (m_isWaitingToTossGrenade)
	{
		w.winding = true;
		CBasePlayer *p = w.at;
		if (w.finerAt > 0.0f && now >= w.finerAt && p && p->IsAlive())
		{
			w.finerAt = 0.0f;
			bool glass;
			Vector aim, burst, target = LsNwTarget(this, p, &glass);
			float off = 20.0f + 90.0f * (1.0f - skill), err;
			target = target + Vector(RANDOM_FLOAT(-off, off), RANDOM_FLOAT(-off, off), 0.0f);
			s_lsNwSide = &w.side;
			s_lsNwFoe = p->pev->origin;
			if (LsNwPlan(target, &aim, &burst, &err) && err < 160.0f)
				SetLookAt("GrenadeThrow", &aim, PRIORITY_UNINTERRUPTABLE, 3.0f, false, 1.0f);
			s_lsNwSide = nullptr;
		}
		return;
	}
	if (w.winding)
	{
		// (let go: it's out of the hand in a moment - the button down again before that and it stays in it -
		// and then a look at where everyone is before the next)
		w.winding = false;
		w.divideAt = now + 0.8f + RANDOM_FLOAT(0.4f, 1.8f) * (1.5f - skill);
		w.letGoAt = now;
	}
	if (now < w.divideAt && w.divideAt < now + 5.0f)
		return;
	if (IsEnemyVisible() || IsOnLadder() || now < w.fleeUntil || !LsHasNade(WEAPON_HEGRENADE))
		return;
	w.divideAt = now + RANDOM_FLOAT(0.25f, 0.5f);
	// (in hand first)
	if (!IsUsingHEGrenade())
	{
		SelectItem("weapon_hegrenade");
		w.divideAt = now + 0.5f;
		return;
	}
	CBasePlayer *pBest = nullptr;
	bool bestSeen = false;
	float bestScore = 1.0e9f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == this || !p->IsAlive() || !IsEnemy(p))
			continue;
		float d = float((p->pev->origin - pev->origin).Length());
		if (d < 300.0f || d > 1300.0f)
			continue;
		Vector at = p->pev->origin;
		bool seen = LsNwThroughPane(this, p) || IsVisible(&at);
		bool knows = seen || (GetEnemy() == p && GetTimeSinceLastSawEnemy() < 8.0f)
			|| (d < 1000.0f && (LsHuman(LSH_HEARING) ? LsStepHeard(p, 0.6f) : p->pev->velocity.Make2D().IsLengthGreaterThan(150.0f)));
		if (!knows)
			continue;
		// (not everybody at the same one)
		float score = d + (seen ? 0.0f : 600.0f) + RANDOM_FLOAT(0.0f, 500.0f);
		if (score < bestScore)
		{
			bestScore = score;
			pBest = p;
			bestSeen = seen;
		}
	}
	if (!pBest)
		return;
	bool glass;
	Vector target = LsNwTarget(this, pBest, &glass);
	// (a throw over a wall is never dead on; at one only heard, a good way off)
	float off = 25.0f + 110.0f * (1.0f - skill) + (bestSeen ? 0.0f : 120.0f);
	target = target + Vector(RANDOM_FLOAT(-off, off), RANDOM_FLOAT(-off, off), 0.0f);
	Vector aim, burst;
	float err = 0.0f;
	s_lsNwStill = true;
	s_lsNwSide = &w.side;
	s_lsNwFoe = pBest->pev->origin;
	bool ok = LsNwPlan(target, &aim, &burst, &err);
	s_lsNwStill = false;
	s_lsNwSide = nullptr;
	if (now >= w.noteAt)
	{
		w.noteAt = now + 2.0f;
		LsTraceNote(UTIL_VarArgs("nadewar: divide plan %s err %.0f range %.0f%s", ok ? "ok" : "none", err, float((target - pev->origin).Length()), bestSeen ? " seen" : ""));
	}
	if (ok)
		w.throwAt = now;
	if (ok && err < 120.0f + 80.0f * (1.0f - skill))
	{
		ThrowGrenade(&aim);
		w.at = pBest;
		w.finerAt = bestSeen ? now + 0.35f : 0.0f;
		LsWhy("nadewar: over the divide");
	}
	// (no throw from here: somewhere else)
	else if (w.goalUntil > now + 0.8f)
		w.goalUntil = now + 0.8f;
}

// Each think after the state machine: lobs at someone just gone behind cover, and getting away
// from a grenade landing near it
void CCSBot::LsNwPostUpdate()
{
	if (!IsAlive() || !(LsNadeWar() || LsNadeRoom()) || LsPuppetActive())
		return;
	int i = entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return;
	LsNw &w = s_lsNw[i];
	float now = gpGlobals->time;
	float skill = LsSkill();
	if (w.life != m_iNumSpawns)
	{
		w.life = m_iNumSpawns;
		w.holdSince = -1.0f;
		LsTraceNote(UTIL_VarArgs("nadewar: skill %.2f %s", skill, STRING(pev->netname)));
	}
	if (CSGameRules() && CSGameRules()->IsFreezePeriod())
		return;
	// ---- a grenade landing near it ----
	if (now >= w.scanAt)
	{
		w.scanAt = now + 0.1f;
		CBaseEntity *pNade = nullptr;
		CBaseEntity *pWorst = nullptr;
		float worst = LS_NW_RADIUS + 40.0f;
		Vector worstAt;
		while ((pNade = UTIL_FindEntityByClassname(pNade, "grenade")) != nullptr)
		{
			if (!pNade->pev->model || !FStrEq(STRING(pNade->pev->model), "models/w_hegrenade.mdl") || pNade->pev->owner == edict())
				continue;
			float left = pNade->pev->dmgtime - now;
			if (left <= 0.0f || left > LS_NW_FUSE + 0.1f)
				continue;
			// (a teammate's is harmless with friendly fire off)
			CBaseEntity *pOwner = pNade->pev->owner ? CBaseEntity::Instance(pNade->pev->owner) : nullptr;
			if (friendlyfire.value <= 0.0f && pOwner && pOwner->IsPlayer() && BotRelationship(static_cast<CBasePlayer *>(pOwner)) == BOT_TEAMMATE)
				continue;
			Vector at = LsNwFly(pNade->pev->origin, pNade->pev->velocity, left, pNade->edict());
			float d = float((at - pev->origin).Length());
			if (d >= worst)
				continue;
			// (noticed: in view, or bouncing close by - heard)
			bool near = (pNade->pev->origin - pev->origin).IsLengthLessThan(260.0f);
			Vector nadeAt = pNade->pev->origin;
			if (!near && !IsVisible(&nadeAt, true))
				continue;
			worst = d;
			pWorst = pNade;
			worstAt = at;
		}
		if (pWorst)
		{
			if ((CBaseEntity *)w.nade != pWorst)
			{
				w.nade = pWorst;
				// (a moment to notice it and react: shorter for the better players)
				w.nadeSeenAt = now + (0.12f + 0.45f * (1.0f - skill)) * RANDOM_FLOAT(0.7f, 1.3f);
			}
			// away from where it'll go off, the open way (straight away, or a slant either side)
			Vector2D away = (pev->origin - worstAt).Make2D();
			if (away.IsLengthLessThan(1.0f))
				away = Vector2D(RANDOM_FLOAT(-1.0f, 1.0f), RANDOM_FLOAT(-1.0f, 1.0f));
			away = away.Normalize();
			static const float slants[] = { 0.0f, 35.0f, -35.0f, 70.0f, -70.0f, 110.0f, -110.0f };
			float base = atan2f(away.y, away.x);
			float run = LS_NW_RADIUS + 60.0f - worst;
			for (float s : slants)
			{
				float a = base + s * (3.14159265f / 180.0f);
				Vector to = pev->origin + Vector(cosf(a), sinf(a), 0.0f) * Q_max(150.0f, run + 60.0f);
				TraceResult tr;
				UTIL_TraceHull(pev->origin, to, ignore_monsters, human_hull, edict(), &tr);
				if (tr.flFraction > 0.6f)
				{
					// (and not off the glass it's standing on, into a drop: the floor's there)
					Vector end = tr.vecEndPos;
					UTIL_TraceLine(end, end - Vector(0, 0, 120.0f), ignore_monsters, edict(), &tr);
					if (tr.flFraction >= 1.0f)
						continue;
					w.fleeTo = end;
					w.fleeUntil = now + Q_min(1.6f, pWorst->pev->dmgtime - now + 0.1f);
					break;
				}
			}
		}
		else
			w.nade = nullptr;
	}
	if (w.nade.IsValid() && now >= w.nadeSeenAt && now < w.fleeUntil)
	{
		if (w.fleeUntil - now > 1.0f || (w.fleeTo - pev->origin).Make2D().IsLengthGreaterThan(30.0f))
		{
			if (!m_isWaitingToTossGrenade)
			{
				ClearMovement();
				ResetStuckMonitor();
				Run();
				MoveTowardsPosition(&w.fleeTo);
				// (the pin held: the button let go with the movement threw it where it happened to look)
				if (w.room && IsUsingGrenade())
					PrimaryAttack();
				if (LsTrait(0x4e02) < 0.5f * skill && RANDOM_FLOAT(0.0f, 1.0f) < 0.3f && (pev->flags & FL_ONGROUND) && (w.fleeTo - pev->origin).Make2D().IsLengthGreaterThan(120.0f))
					Jump();
			}
			static float s_why[MAX_CLIENTS + 1];
			if (now - s_why[i] > 1.0f)
			{
				s_why[i] = now;
				LsWhy("nadewar: out of the way of a grenade");
			}
		}
	}

	// ---- someone it saw go behind cover a moment ago: a lob over ----
	if (!w.room && !IsEnemyVisible() && GetEnemy() && GetEnemy()->IsAlive() && IsUsingHEGrenade() && !m_isWaitingToTossGrenade && now >= w.coverAt
		&& GetTimeSinceLastSawEnemy() < 2.5f && skill > 0.3f)
	{
		w.coverAt = now + RANDOM_FLOAT(0.8f, 1.6f);
		Vector at = GetLastKnownEnemyPosition();
		float range = float((at - pev->origin).Length2D());
		if (range > 300.0f && range < 1100.0f)
		{
			Vector aim, burst;
			float err;
			if (LsNwPlan(at, &aim, &burst, &err) && err < 90.0f + 100.0f * (1.0f - skill))
			{
				ThrowGrenade(&aim);
				LsWhy("nadewar: over the cover");
			}
		}
	}

	// ---- a wall between the teams: over it ----
	if (w.room)
	{
		LsNwDivide();
		LsNwRoomMove();
		// (whatever else it was doing let the button up with its movement: still held)
		if (IsUsingHEGrenade() && !m_isWaitingToTossGrenade && now > w.letGoAt + 0.4f)
			PrimaryAttack();
	}
}
