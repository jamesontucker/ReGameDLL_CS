/*
*
*   Loner-Strike: fighting with and around vehicles (mp_ls_vehicles 1; 0, the default, plays as stock)
*
*   - rams: a func_vehicle that runs into someone hurts them by how fast it closes on them (and how big
*     it is: a kart less, a tank more) and throws them; one into another vehicle hurts both vehicles and
*     jolts the people in the one it hits; pinned under one hurts a little at a time. The driver is the
*     attacker (team damage as mp_friendlyfire says);
*   - vehicles take damage (bullets, blasts, rams; a big armored one shrugs off most bullets) and are
*     wrecked at none: a blast, the driver thrown out, smoke, no driving it till the round restarts;
*   - mounted guns (a map's func_tank family, used through its func_tankcontrols): a machine gun has a
*     belt (mp_ls_mounted_belt shots) and a reload (mp_ls_mounted_reload s, or R early); a cannon
*     (func_tankmortar / func_tankrocket) reloads between shots; the gunner sees the belt or the reload
*     on the HUD.
*
*   ls_veh                 every vehicle's health and the counts; ls_veh reset
*
*/

#include "precompiled.h"

cvar_t ls_vehicles = { "mp_ls_vehicles", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t ls_mounted_belt = { "mp_ls_mounted_belt", "60", FCVAR_SERVER, 60.0f, nullptr };
cvar_t ls_mounted_reload = { "mp_ls_mounted_reload", "3.5", FCVAR_SERVER, 3.5f, nullptr };
cvar_t ls_vehicles_log = { "mp_ls_vehicles_log", "0", 0, 0.0f, nullptr };	// (tests: each ram written to the console)

struct LsVehState
{
	float hp = -1.0f;			// (-1: not read yet)
	float hpMax = 0.0f;
	bool wrecked = false;
	float smokeAt = 0.0f;
	float hitAt[MAX_CLIENTS + 1] = {};	// last ram on each player
	float vehHitAt = 0.0f;				// last ram into another vehicle
	float pinAt[MAX_CLIENTS + 1] = {};	// last pinned hurt
	int lastHitBy = 0;
};

struct LsGunState
{
	int belt = -1;
	float reloadUntil = 0.0f;
	float hudAt = 0.0f;
};

static LsVehState s_veh[MAX_EDICTS];
static LsGunState s_gun[MAX_EDICTS];
static char s_vehMap[64] = "";

struct LsVehCounts { int rams = 0, ramsTeam = 0, ramKills = 0, ramsVeh = 0, pins = 0, wrecks = 0, gunShots = 0, gunShotsBot = 0, reloads = 0; float ramDmg = 0.0f, vehDmg = 0.0f; };
static LsVehCounts s_vc;

bool LsVehOn()
{
	return ls_vehicles.value > 0.0f;
}

// (a new map, the same one again too: its clock starts over - LsVehFrame looks once a second. A changelevel to the
// same map kept the wrecks, undrivable and smoking, till the first restart. STAB BR-11)
static float s_vehMapTime = 0.0f;

static void CheckMap()
{
	const char *map = STRING(gpGlobals->mapname);
	bool again = gpGlobals->time < s_vehMapTime - 1.0f;
	s_vehMapTime = gpGlobals->time;
	if (Q_strcmp(map, s_vehMap) || again)
	{
		Q_strlcpy(s_vehMap, map);
		for (auto &v : s_veh)
			v = LsVehState();
		for (auto &g : s_gun)
			g = LsGunState();
	}
}

static LsVehState &StateOf(CFuncVehicle *v)
{
	CheckMap();
	LsVehState &s = s_veh[v->entindex()];
	if (s.hp < 0.0f)
	{
		// (by its size: a kart ~250, a car ~800, a tank ~1800)
		float area = Q_max(1.0f, v->m_length) * Q_max(1.0f, v->m_width);
		s.hpMax = Q_max(250.0f, Q_min(2000.0f, area / 40.0f));
		s.hp = s.hpMax;
		s.wrecked = false;
	}
	return s;
}

// How heavy it hits: by its footprint (a kart 0.5, a car 1, a tank 1.5)
static float Mass(CFuncVehicle *v)
{
	return Q_max(0.5f, Q_min(1.6f, sqrtf(Q_max(1.0f, v->m_length) * Q_max(1.0f, v->m_width)) / 180.0f));
}

// A big one (a tank) is armored: bullets do a quarter
static bool Armored(CFuncVehicle *v)
{
	return v->m_length >= 350.0f && v->m_width >= 150.0f;
}

// A player leaving (disconnected, or its slot's memory about to be freed): no vehicle or mounted gun keeps it as its driver.
// func_vehicle's m_pDriver and func_tank's m_pController are raw pointers the stock code never clears when the player goes;
// a bot kicked at a mode switch left its kart's m_pDriver pointing at freed memory and the next bot to look the kart over
// (ride code: FreeVehicle -> Taken -> m_pDriver->entindex()) read it (he_kart-race, cut7 modes2). Returns how many it cleared
int LsVehForgetPlayer(CBaseEntity *pPlayer)
{
	if (!pPlayer)
		return 0;
	int cleared = 0;
	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEdict = INDEXENT(i);
		if (!pEdict || pEdict->free || !pEdict->pvPrivateData)
			continue;
		CBaseEntity *pEnt = GET_PRIVATE<CBaseEntity>(pEdict);
		if (!pEnt)
			continue;
		if (pEnt->Classify() == CLASS_VEHICLE)
		{
			CFuncVehicle *v = static_cast<CFuncVehicle *>(pEnt);
			if (v->m_pDriver == pPlayer)
			{
				v->m_pDriver = nullptr;
				cleared++;
			}
		}
		else if (CFuncTank *t = dynamic_cast<CFuncTank *>(pEnt))
		{
			if (t->LsController() == pPlayer)
			{
				t->LsForgetController();
				cleared++;
			}
		}
	}
	return cleared;
}

// That pointer, if it is one of the players in the game now (compared, never followed: a stale one gives null)
CBasePlayer *LsLivePlayer(CBaseEntity *pEnt)
{
	if (!pEnt)
		return nullptr;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && p == pEnt)
			return p;
	}
	return nullptr;
}

bool LsVehWrecked(CBaseEntity *pEnt)
{
	if (!LsVehOn() || !pEnt || pEnt->Classify() != CLASS_VEHICLE)
		return false;
	CheckMap();
	return s_veh[pEnt->entindex()].wrecked;
}

float LsVehHealth(CBaseEntity *pEnt, float *maxHp)
{
	if (!pEnt || pEnt->Classify() != CLASS_VEHICLE)
		return 0.0f;
	LsVehState &s = StateOf(static_cast<CFuncVehicle *>(pEnt));
	if (maxHp)
		*maxHp = s.hpMax;
	return s.hp;
}

static CBasePlayer *DriverOf(CFuncVehicle *v)
{
	CBaseEntity *d = LsLivePlayer(v->m_pDriver);
	if (!d || !d->IsPlayer() || !d->IsAlive())
		return nullptr;
	CBasePlayer *p = static_cast<CBasePlayer *>(d);
	return (p->m_afPhysicsFlags & PFLAG_ONTRAIN) ? p : nullptr;
}

static void ThrowOut(CFuncVehicle *v)
{
	CBasePlayer *d = DriverOf(v);
	if (d)
	{
		d->m_afPhysicsFlags &= ~PFLAG_ONTRAIN;
		d->m_iTrain = (TRAIN_NEW | TRAIN_OFF);
	}
	v->m_pDriver = nullptr;
	v->pev->speed = 0;
	v->pev->velocity = g_vecZero;
	v->pev->avelocity = g_vecZero;
	v->StopSound();
}

static void Wreck(CFuncVehicle *v, LsVehState &s, entvars_t *pevAttacker)
{
	s.wrecked = true;
	s.hp = 0.0f;
	s_vc.wrecks++;
	ThrowOut(v);
	Vector mid = (v->pev->absmin + v->pev->absmax) * 0.5f;
	MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, mid);
		WRITE_BYTE(TE_EXPLOSION);
		WRITE_COORD(mid.x);
		WRITE_COORD(mid.y);
		WRITE_COORD(mid.z + 24.0f);
		WRITE_SHORT(g_sModelIndexFireball);
		WRITE_BYTE(int(Q_min(60.0f, 20.0f + 20.0f * Mass(v))));
		WRITE_BYTE(15);
		WRITE_BYTE(TE_EXPLFLAG_NONE);
	MESSAGE_END();
	// (a blast that hurts whoever's on or beside it)
	RadiusDamage(mid, v->pev, pevAttacker ? pevAttacker : v->pev, 40.0f * Mass(v), 120.0f + v->m_width, CLASS_NONE, DMG_BLAST);
	v->pev->rendermode = kRenderTransColor;
	v->pev->rendercolor = Vector(40, 40, 40);
	v->pev->renderamt = 255;
}

// Damage to the vehicle itself (bullets, blasts, rams). true: taken
BOOL LsVehTakeDamage(CFuncVehicle *v, entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType)
{
	if (!LsVehOn())
		return FALSE;
	LsVehState &s = StateOf(v);
	if (s.wrecked)
		return FALSE;
	float dmg = flDamage;
	if ((bitsDamageType & DMG_BULLET) && Armored(v))
		dmg *= 0.25f;
	if (bitsDamageType & (DMG_BLAST | DMG_CRUSH))
		dmg *= 1.5f;
	if (dmg <= 0.0f)
		return FALSE;
	s.hp -= dmg;
	s_vc.vehDmg += dmg;
	if (pevAttacker)
	{
		CBaseEntity *a = CBaseEntity::Instance(pevAttacker);
		if (a && a->IsPlayer())
			s.lastHitBy = a->entindex();
	}
	if (s.hp <= 0.0f)
		Wreck(v, s, pevAttacker);
	return TRUE;
}

void LsVehRestart(CFuncVehicle *v)
{
	CheckMap();
	LsVehState &s = s_veh[v->entindex()];
	bool wasWrecked = s.wrecked;
	s = LsVehState();
	if (wasWrecked)
	{
		v->pev->rendermode = kRenderNormal;
		v->pev->renderamt = 0;
		v->pev->rendercolor = g_vecZero;
	}
	v->pev->takedamage = LsVehOn() ? DAMAGE_YES : DAMAGE_NO;
}

// Pinned against something by it (the stock Blocked): true, handled here
bool LsVehBlocked(CFuncVehicle *v, CBaseEntity *pOther)
{
	if (!LsVehOn())
		return false;
	LsVehState &s = StateOf(v);
	if (!pOther->IsPlayer() || !pOther->IsAlive())
		return false;
	int i = pOther->entindex();
	float now = gpGlobals->time;
	if (now - s.pinAt[i] < 0.3f)
		return true;
	s.pinAt[i] = now;
	CBasePlayer *d = DriverOf(v);
	float dmg = Q_max(5.0f, Q_fabs(v->pev->speed) * 0.25f * Mass(v));
	s_vc.pins++;
	pOther->TakeDamage(v->pev, d ? d->pev : v->pev, dmg, DMG_CRUSH);
	return true;
}

// Each think of a moving vehicle: rams into people and other vehicles ahead (or behind, backing up)
void LsVehThink(CFuncVehicle *v)
{
	if (!LsVehOn())
	{
		if (v->pev->takedamage != DAMAGE_NO)
			v->pev->takedamage = DAMAGE_NO;
		return;
	}
	LsVehState &s = StateOf(v);
	v->pev->takedamage = s.wrecked ? DAMAGE_NO : DAMAGE_YES;
	float now = gpGlobals->time;
	if (s.wrecked)
	{
		if (now >= s.smokeAt)
		{
			s.smokeAt = now + 0.6f;
			Vector mid = (v->pev->absmin + v->pev->absmax) * 0.5f;
			MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, mid);
				WRITE_BYTE(TE_SMOKE);
				WRITE_COORD(mid.x);
				WRITE_COORD(mid.y);
				WRITE_COORD(v->pev->absmax.z);
				WRITE_SHORT(g_sModelIndexSmoke);
				WRITE_BYTE(25);
				WRITE_BYTE(10);
			MESSAGE_END();
		}
		if (v->pev->speed != 0.0f)
			ThrowOut(v);
		return;
	}
	float speed = v->pev->speed;
	if (Q_fabs(speed) < 100.0f)
		return;
	UTIL_MakeVectors(v->pev->angles);
	Vector2D nose = (gpGlobals->v_forward * -1.0f).Make2D().Normalize();
	Vector2D side(-nose.y, nose.x);
	float dir = speed > 0.0f ? 1.0f : -1.0f;
	Vector2D o = v->pev->origin.Make2D();
	float halfL = Q_max(24.0f, v->m_length * 0.5f), halfW = Q_max(24.0f, v->m_width * 0.5f);
	float reach = 18.0f + Q_fabs(speed) * 0.1f;
	CBasePlayer *d = DriverOf(v);
	float mass = Mass(v);
	// people
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || p == d || p->pev->groundentity == v->edict())
			continue;
		if (p->pev->origin.z + p->pev->maxs.z < v->pev->absmin.z || p->pev->origin.z + p->pev->mins.z > v->pev->absmax.z + 8.0f)
			continue;
		Vector2D rel = p->pev->origin.Make2D() - o;
		float ahead = DotProduct(rel, nose) * dir, lat = DotProduct(rel, side);
		if (ahead < halfL - 12.0f || ahead > halfL + 16.0f + reach || Q_fabs(lat) > halfW + 16.0f)
			continue;
		// (how hard it hits them: its own speed, less what they're running away at - someone running into a
		// slow one isn't run down)
		float closing = Q_fabs(speed) - Q_max(0.0f, float(DotProduct(p->pev->velocity.Make2D(), nose) * dir));
		if (closing < 150.0f || now - s.hitAt[i] < 0.7f)
			continue;
		s.hitAt[i] = now;
		float dmg = Q_min(200.0f, (closing - 100.0f) * 0.3f * mass);
		bool team = d && g_pGameRules->PlayerRelationship(d, p) == GR_TEAMMATE;
		s_vc.rams++;
		if (team)
			s_vc.ramsTeam++;
		// (thrown off the front, the way it goes, and up)
		Vector2D push = nose * dir * closing * 0.9f + side * (lat > 0.0f ? 1.0f : -1.0f) * closing * 0.35f;
		p->pev->velocity = Vector(push.x, push.y, 180.0f + closing * 0.2f);
		p->pev->flags &= ~FL_ONGROUND;
		bool alive = p->IsAlive();
		float hpBefore = p->pev->health;
		p->TakeDamage(v->pev, d ? d->pev : v->pev, dmg, DMG_CRUSH);
		s_vc.ramDmg += Q_max(0.0f, hpBefore - p->pev->health);
		if (alive && !p->IsAlive())
			s_vc.ramKills++;
		if (ls_vehicles_log.value > 0.0f)
			CONSOLE_ECHO("ls_veh: %.1f ram by %s (%s) on %s%s at %.0f closing, %.0f dmg, ahead %.0f lat %.0f, they moved %.0f\n", now, d ? STRING(d->pev->netname) : "nobody",
				STRING(v->pev->targetname), STRING(p->pev->netname), team ? " (teammate)" : "", closing, dmg, ahead, lat, p->pev->velocity.Length());
		// (a person slows it a little)
		v->pev->speed *= 0.92f;
	}
	// other vehicles
	if (now - s.vehHitAt < 0.8f)
		return;
	edict_t *pEdict = nullptr;
	while (!FNullEnt(pEdict = FIND_ENTITY_BY_CLASSNAME(pEdict, "func_vehicle")))
	{
		CBaseEntity *pe = CBaseEntity::Instance(pEdict);
		if (!pe || pe == v)
			continue;
		CFuncVehicle *ov = static_cast<CFuncVehicle *>(pe);
		if (ov->pev->absmax.z < v->pev->absmin.z || ov->pev->absmin.z > v->pev->absmax.z)
			continue;
		Vector2D rel = ov->pev->origin.Make2D() - o;
		float ahead = DotProduct(rel, nose) * dir, lat = DotProduct(rel, side);
		float oR = 0.5f * Q_max(Q_max(24.0f, ov->m_length), Q_max(24.0f, ov->m_width));
		float oW = 0.5f * Q_min(Q_max(24.0f, ov->m_length), Q_max(24.0f, ov->m_width));
		if (ahead < halfL * 0.5f || ahead > halfL + oR + reach || Q_fabs(lat) > halfW + oW)
			continue;
		float closing = Q_fabs(speed) - DotProduct(ov->pev->velocity.Make2D(), nose) * dir;
		if (closing < 150.0f)
			continue;
		s.vehHitAt = now;
		s_vc.ramsVeh++;
		float hit = (closing - 100.0f) * 0.8f;
		LsVehTakeDamage(ov, v->pev, d ? d->pev : v->pev, hit * mass, DMG_CRUSH);
		LsVehTakeDamage(v, ov->pev, ov->pev, hit * Mass(ov) * 0.5f, DMG_CRUSH);
		// (the people in the one hit are jolted)
		CBasePlayer *od = DriverOf(ov);
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsAlive() || !(p == od || p->pev->groundentity == ov->edict()))
				continue;
			p->TakeDamage(v->pev, d ? d->pev : v->pev, Q_min(60.0f, (closing - 150.0f) * 0.1f * mass), DMG_CRUSH);
		}
		// (both knocked: it slows hard, the other is shoved along a bit)
		v->pev->speed *= 0.4f;
		if (ov->pev->speed != 0.0f || od)
			ov->pev->speed = Q_max(-ov->m_speed * 0.35f, Q_min(ov->m_speed, ov->pev->speed * 0.5f));
		break;
	}
}

// Once a second: whether vehicles take damage follows the switch (a mode cfg runs after they spawn)
void LsVehFrame()
{
	static float next = 0.0f;
	float now = gpGlobals->time;
	if (now < next && now > next - 5.0f)
		return;
	next = now + 1.0f;
	CheckMap();
	int want = LsVehOn() ? DAMAGE_YES : DAMAGE_NO;
	edict_t *pEdict = nullptr;
	while (!FNullEnt(pEdict = FIND_ENTITY_BY_CLASSNAME(pEdict, "func_vehicle")))
	{
		CBaseEntity *pe = CBaseEntity::Instance(pEdict);
		if (!pe)
			continue;
		bool wrecked = LsVehOn() && s_veh[pe->entindex()].wrecked;
		pe->pev->takedamage = wrecked ? DAMAGE_NO : want;
	}
}

// ---- mounted guns ------------------------------------------------------------------------------------

static bool IsCannon(CFuncTank *t)
{
	return FClassnameIs(t->pev, "func_tankmortar") || FClassnameIs(t->pev, "func_tankrocket");
}

static void GunHud(CFuncTank *t, LsGunState &g, bool force)
{
	CBasePlayer *c = t->LsController();
	if (!c || !c->IsNetClient() || c->IsBot())
		return;
	float now = gpGlobals->time;
	if (!force && now < g.hudAt)
		return;
	g.hudAt = now + 0.25f;
	hudtextparms_t tp = {};
	tp.x = -1.0f;
	tp.y = 0.86f;
	tp.effect = 0;
	tp.r1 = 255; tp.g1 = 200; tp.b1 = 60; tp.a1 = 0;
	tp.r2 = 255; tp.g2 = 255; tp.b2 = 255; tp.a2 = 0;
	tp.fadeinTime = 0.0f;
	tp.fadeoutTime = 0.1f;
	tp.holdTime = 0.4f;
	tp.channel = 3;
	char msg[64];
	if (now < g.reloadUntil)
		Q_snprintf(msg, sizeof(msg), "%s: reloading %.1f", IsCannon(t) ? "Cannon" : "Gun", g.reloadUntil - now);
	else if (IsCannon(t))
		Q_snprintf(msg, sizeof(msg), "Cannon: ready");
	else
		Q_snprintf(msg, sizeof(msg), "Gun: %d / %d  (R reload)", g.belt, int(ls_mounted_belt.value));
	UTIL_HudMessage(c, tp, msg);
}

// The gunner's frame (before the stock fire): false, it can't fire now (reloading)
bool LsGunCanFire(CFuncTank *t)
{
	if (!LsVehOn() || !t->LsController())
		return true;
	CheckMap();
	LsGunState &g = s_gun[t->entindex()];
	int belt = Q_max(1, int(ls_mounted_belt.value));
	if (g.belt < 0)
		g.belt = belt;
	float now = gpGlobals->time;
	if (g.reloadUntil > 0.0f && now >= g.reloadUntil)
	{
		g.reloadUntil = 0.0f;
		g.belt = belt;
	}
	// (R: reload a belt that isn't full)
	if (!IsCannon(t) && g.reloadUntil == 0.0f && (t->LsController()->pev->button & IN_RELOAD) && g.belt < belt)
	{
		g.reloadUntil = now + ls_mounted_reload.value;
		s_vc.reloads++;
	}
	GunHud(t, g, false);
	return now >= g.reloadUntil;
}

// A shot fired from it
void LsGunShot(CFuncTank *t)
{
	if (!LsVehOn() || !t->LsController())
		return;
	CheckMap();
	LsGunState &g = s_gun[t->entindex()];
	s_vc.gunShots++;
	if (t->LsController()->IsBot())
		s_vc.gunShotsBot++;
	float now = gpGlobals->time;
	if (IsCannon(t))
	{
		// (a cannon: loaded again after its own pace, at least 2.5 s)
		g.reloadUntil = now + Q_max(2.5f, 1.0f / Q_max(0.05f, t->LsFireRate()));
		s_vc.reloads++;
	}
	else if (--g.belt <= 0)
	{
		g.belt = 0;
		g.reloadUntil = now + ls_mounted_reload.value;
		s_vc.reloads++;
	}
	GunHud(t, g, true);
}

// For the bots: how long till it fires again (0: now)
float LsGunReloadLeft(CBaseEntity *pTank)
{
	if (!LsVehOn() || !pTank)
		return 0.0f;
	CheckMap();
	return Q_max(0.0f, s_gun[pTank->entindex()].reloadUntil - gpGlobals->time);
}

void LsVeh_f()
{
	const char *what = CMD_ARGC() > 1 ? CMD_ARGV(1) : "";
	if (FStrEq(what, "reset"))
	{
		s_vc = LsVehCounts();
		CONSOLE_ECHO("ls_veh: counts reset\n");
		return;
	}
	CONSOLE_ECHO("ls_veh: %s, rams on people %d (teammates %d, kills %d, %.0f hp), into vehicles %d, pinned %d, wrecks %d, vehicle damage %.0f, mounted gun shots %d (bots %d), reloads %d\n",
		LsVehOn() ? "on" : "off", s_vc.rams, s_vc.ramsTeam, s_vc.ramKills, s_vc.ramDmg, s_vc.ramsVeh, s_vc.pins, s_vc.wrecks, s_vc.vehDmg, s_vc.gunShots, s_vc.gunShotsBot, s_vc.reloads);
	edict_t *pEdict = nullptr;
	while (!FNullEnt(pEdict = FIND_ENTITY_BY_CLASSNAME(pEdict, "func_vehicle")))
	{
		CBaseEntity *pe = CBaseEntity::Instance(pEdict);
		if (!pe)
			continue;
		CFuncVehicle *v = static_cast<CFuncVehicle *>(pe);
		LsVehState &s = StateOf(v);
		CBasePlayer *d = DriverOf(v);
		CONSOLE_ECHO("  %s #%d: %.0f/%.0f hp%s, speed %.0f, driver %s\n", FStringNull(pe->pev->targetname) ? "(unnamed)" : STRING(pe->pev->targetname), pe->entindex(),
			s.hp, s.hpMax, s.wrecked ? " WRECKED" : "", pe->pev->speed, d ? STRING(d->pev->netname) : "-");
	}
}

void LsVehicles_Register()
{
	CVAR_REGISTER(&ls_vehicles);
	CVAR_REGISTER(&ls_mounted_belt);
	CVAR_REGISTER(&ls_mounted_reload);
	CVAR_REGISTER(&ls_vehicles_log);
	ADD_SERVER_COMMAND("ls_veh", LsVeh_f);
}
