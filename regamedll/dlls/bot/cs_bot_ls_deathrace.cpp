/*
*
*   Loner-Strike additions to the CZ bots: Death Race (Xalus's Deathrace 2.3 on deathrace_ maps).
*   Everyone is a CT with a knife; the first to press the finish button (a func_button named
*   "winbut") wins. On the way, func_breakables named "...crate" break when touched and give
*   something: speed, a grenade, a 3-bullet uzi, godmode and the like; a few are bad (a freeze,
*   drugs, a shake), and a death crate kills whoever touches it (or knifes it) unless they have
*   godmode. Broken by a gun, a death crate is safe.
*
*   bot_ls_deathrace 1 on a deathrace_ map: the runners use the deathrun runner (cs_bot_ls_deathrun.cpp)
*   with the finish button as the course's end. This file has the crates:
*   - nav learning (bot_ls_nav_course): crates are never floors; no nav where a player would touch
*     a death crate, so the nav goes round them as round walls (the other crates break on touch:
*     the floor under them is learned as floor);
*   - path costs: the edges of a death crate dear, a bad crate a little dear;
*   - steering: each command, the move toward a death crate that's too close is taken out (the
*     hull plus a margin that's narrower for the less skilled), as a player keeps clear of one;
*   - fights: crate weapons (the uzi, HE, the frost grenade) at runners ahead or nearby, by
*     personality, while running - nobody stops the race to duel unless far behind;
*   - what happened: each round a summary line (ls_drace round ...) for the sims, and ls_drace.
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>

cvar_t cv_bot_ls_deathrace = { "bot_ls_deathrace", "0", 0, 0.0f, nullptr };

extern cvar_t cv_bot_ls_trace;
extern cvar_t cv_bot_ls_drtest3;	// (cs_bot_ls_deathrun.cpp: test bits, 256 the berth's 4 s repath off)

// the crates, as Deathrace_Crates.sma names them (its order, LsCrateKind in cs_bot.h), and how often a player gets each a round
static const char *s_lsCrateName[LSC_KINDS] = { "speedcrate", "hecrate", "uzicrate", "shieldcrate", "godmodecrate", "gravitycrate",
	"hpcrate", "armorcrate", "frostcrate", "smokecrate", "deathcrate", "drugcrate", "shakecrate", "freezecrate", "randomcrate", "other" };
static const int s_lsCrateMax[LSC_KINDS] = { 2, 2, 2, 2, 2, 2, 3, 3, 2, 2, 0, 0, 0, 0, 2, 0 };

static bool LsCrateGood(int kind)
{
	return kind <= LSC_SMOKE || kind == LSC_RANDOM;
}

static bool LsCrateBad(int kind)
{
	return kind == LSC_DRUGS || kind == LSC_SHAKE || kind == LSC_FREEZE;
}

bool LsDraceMap()
{
	const char *map = STRING(gpGlobals->mapname);
	return map && !Q_strnicmp(map, "deathrace_", 10);
}

bool LsDraceOn()
{
	return cv_bot_ls_deathrace.value > 0.0f && LsDraceMap() && !TheNavAreaList.empty();
}

// A Death Race crate: a func_breakable whose name has "crate" in it (Deathrace_Main breaks these on touch)
bool LsDraceCrateEnt(entvars_t *pev)
{
	if (!pev || !LsDraceMap() || !FClassnameIs(pev, "func_breakable") || FStringNull(pev->targetname))
		return false;
	const char *name = STRING(pev->targetname);
	for (const char *p = name; *p; p++)
		if (!Q_strnicmp(p, "crate", 5))
			return true;
	return false;
}

static int LsCrateKindOf(entvars_t *pev)
{
	const char *name = STRING(pev->targetname);
	// (a crate whose break fires an explosion is a mine whatever its name: seaside's field of "shakecrate"s, each a small plate on the
	// sand with an env_explosion as its target - runners walked the field and three a round died to them, S6/S7)
	if (!FStringNull(pev->target))
	{
		CBaseEntity *pT = UTIL_FindEntityByTargetname(nullptr, STRING(pev->target));
		if (pT && FClassnameIs(pT->pev, "env_explosion"))
			return LSC_DEATH;
	}
	for (int k = 0; k < LSC_OTHER; k++)
		if (!Q_strcmp(name, s_lsCrateName[k]))
			return k;
	return LSC_OTHER;	// (a typo - "sheildcrate" - breaks, and gives nothing)
}

bool LsDraceDeathEnt(entvars_t *pev)
{
	return LsDraceCrateEnt(pev) && LsCrateKindOf(pev) == LSC_DEATH;
}

// ---- the crates of this map ------------------------------------------------------------------

struct LsCrate
{
	EntityHandle<CBaseEntity> ent;
	int kind;
	Vector lo, hi, mid;
};

static std::vector<LsCrate> s_lsCrates;
static std::vector<char> s_lsCrateWas;		// alive last frame
static char s_lsCratesMap[64] = "";
static int s_lsCratesLoads = -1;

static void LsCratesRead()
{
	const char *map = STRING(gpGlobals->mapname);
	if (!Q_strcmp(s_lsCratesMap, map) && s_lsCratesLoads == g_lsNavLoads)
		return;
	Q_strlcpy(s_lsCratesMap, map);
	s_lsCratesLoads = g_lsNavLoads;
	s_lsCrates.clear();
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "func_breakable")) != nullptr && s_lsCrates.size() < 1024)
	{
		if (!LsDraceCrateEnt(pEnt->pev))
			continue;
		LsCrate c;
		c.ent = pEnt;
		c.kind = LsCrateKindOf(pEnt->pev);
		c.lo = pEnt->pev->absmin;
		c.hi = pEnt->pev->absmax;
		c.mid = (c.lo + c.hi) * 0.5f;
		s_lsCrates.push_back(c);
	}
	s_lsCrateWas.assign(s_lsCrates.size(), 1);
	if (cv_bot_ls_trace.value >= 2.0f)
	{
		int all = 0, named = 0, dormant = 0;
		for (CBaseEntity *pB = nullptr; (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
		{
			all++;
			named += !FStringNull(pB->pev->targetname) ? 1 : 0;
			dormant += (pB->pev->flags & FL_DORMANT) ? 1 : 0;
		}
		CONSOLE_ECHO("ls_drace crates: %d func_breakable (%d named, %d dormant), %d read as crates, map %s\n", all, named, dormant, int(s_lsCrates.size()), map);
	}
}

static bool LsCrateAlive(const LsCrate &c)
{
	CBaseEntity *p = c.ent;
	return p && p->pev->deadflag == DEAD_NO && p->pev->solid != SOLID_NOT && !(p->pev->effects & EF_NODRAW);
}

int LsDraceCrateCount()
{
	LsCratesRead();
	return int(s_lsCrates.size());
}

int LsDraceCrateKind(int i)
{
	return (i >= 0 && size_t(i) < s_lsCrates.size()) ? s_lsCrates[i].kind : LSC_OTHER;
}

bool LsDraceCrateLive(int i)
{
	return i >= 0 && size_t(i) < s_lsCrates.size() && LsCrateAlive(s_lsCrates[i]);
}

// The live crates not solid for a moment (a trace past them), and back
void LsDraceCratesSolid(bool on)
{
	LsCratesRead();
	static std::vector<char> s_was;
	if (!on)
		s_was.assign(s_lsCrates.size(), 0);
	for (size_t i = 0; i < s_lsCrates.size() && i < s_was.size(); i++)
	{
		CBaseEntity *p = s_lsCrates[i].ent;
		if (!p)
			continue;
		if (!on && p->pev->solid == SOLID_BSP)
		{
			s_was[i] = 1;
			p->pev->solid = SOLID_NOT;
		}
		else if (on && s_was[i])
			p->pev->solid = SOLID_BSP;
	}
}

int LsDraceCrateOf(edict_t *e)
{
	LsCratesRead();
	for (size_t i = 0; i < s_lsCrates.size(); i++)
	{
		CBaseEntity *p = s_lsCrates[i].ent;
		if (p && p->edict() == e)
			return int(i);
	}
	return -1;
}

void LsDraceCrateBox(int i, Vector *lo, Vector *hi)
{
	if (i < 0 || size_t(i) >= s_lsCrates.size())
	{
		*lo = *hi = Vector(0, 0, -99999.0f);	// (no such crate: a box nowhere)
		return;
	}
	*lo = s_lsCrates[i].lo;
	*hi = s_lsCrates[i].hi;
}

// How far a point is from a box, the way a player's square hull meets it: the larger of the two axes' gaps (a
// hull touches the box when both are under its half - round a corner too, where a straight-line distance reads
// clear); 0 inside
static float LsBoxDist2D(const Vector &p, const Vector &lo, const Vector &hi, Vector2D *away = nullptr)
{
	float cx = Q_max(lo.x, Q_min(p.x, hi.x)), cy = Q_max(lo.y, Q_min(p.y, hi.y));
	float dx = p.x - cx, dy = p.y - cy;
	float d = Q_max(Q_fabs(dx), Q_fabs(dy));
	if (away)
	{
		if (d > 0.01f)
		{
			// (away along the axis it's apart on - both, round a corner)
			float len = sqrtf(dx * dx + dy * dy);
			*away = Q_fabs(dx) > Q_fabs(dy) + 4.0f ? Vector2D(dx > 0 ? 1.0f : -1.0f, 0.0f) : (Q_fabs(dy) > Q_fabs(dx) + 4.0f ? Vector2D(0.0f, dy > 0 ? 1.0f : -1.0f) : Vector2D(dx / len, dy / len));
		}
		else
		{
			// (inside: out the nearest side)
			Vector mid = (lo + hi) * 0.5f;
			float ex = (hi.x - lo.x) * 0.5f - Q_fabs(p.x - mid.x), ey = (hi.y - lo.y) * 0.5f - Q_fabs(p.y - mid.y);
			*away = ex < ey ? Vector2D(p.x >= mid.x ? 1.0f : -1.0f, 0.0f) : Vector2D(0.0f, p.y >= mid.y ? 1.0f : -1.0f);
		}
	}
	return d;
}

// A player standing at this floor spot would be within pad of this crate, a live death crate (feet to head): the one
// rule for LsDraceNearDeath and LsDraceNearDeathSide; *dist how far, the way the hull meets it
static bool LsDeathCrateNear(const LsCrate &c, const Vector &floor, float pad, float *dist = nullptr)
{
	if (c.kind != LSC_DEATH || c.lo.z > floor.z + HumanHeight + pad || c.hi.z < floor.z - pad || !LsCrateAlive(c))
		return false;
	float d = LsBoxDist2D(floor, c.lo, c.hi);
	if (dist)
		*dist = d;
	return d < 16.0f + pad;
}

// A player standing at this floor spot would be within pad of a live death crate (feet to head)
bool LsDraceNearDeath(const Vector &floor, float pad)
{
	if (!LsDraceMap())
		return false;
	LsCratesRead();
	for (const LsCrate &c : s_lsCrates)
		if (LsDeathCrateNear(c, floor, pad))
			return true;
	return false;
}

// LsDraceNearDeath, and which way the crate is: *nearest the point of the nearest such crate's box nearest the spot (2D). The same
// crates as LsDraceNearDeath, so a rule switched on by one can't take its side from another - Death Race's in-line drop took the side
// from crates level with the landing only, and with death crates a little below it, from a farther crate or none (S-037)
bool LsDraceNearDeathSide(const Vector &floor, float pad, Vector2D *nearest)
{
	if (!LsDraceMap())
		return false;
	LsCratesRead();
	float best = 1e9f;
	bool any = false;
	for (const LsCrate &c : s_lsCrates)
	{
		float d;
		if (!LsDeathCrateNear(c, floor, pad, &d) || d >= best)
			continue;
		best = d;
		any = true;
		if (nearest)
			*nearest = Vector2D(Q_max(c.lo.x, Q_min(floor.x, c.hi.x)), Q_max(c.lo.y, Q_min(floor.y, c.hi.y)));
	}
	return any;
}

// ---- nav learning ----------------------------------------------------------------------------

struct LsDBox { Vector lo, hi; };
static std::vector<LsDBox> s_lsLearnDeath;	// the death crates when learning began
static const float LS_DEATH_LEARN_PAD = 4.0f;	// (no nav where a player's hull comes nearer than this)

// Learning a deathrace_ map's nav: the death crates are remembered (no nav where a player would touch
// one) and stay; every other crate is broken first - they break on touch, the floor under them is the way
void LsDraceLearnStart()
{
	s_lsLearnDeath.clear();
	if (!LsDraceMap())
		return;
	int broken = 0;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "func_breakable")) != nullptr)
	{
		if (!LsDraceCrateEnt(pEnt->pev) || pEnt->pev->solid == SOLID_NOT)
			continue;
		if (LsCrateKindOf(pEnt->pev) == LSC_DEATH)
		{
			LsDBox b;
			b.lo = pEnt->pev->absmin;
			b.hi = pEnt->pev->absmax;
			s_lsLearnDeath.push_back(b);
			continue;
		}
		if (pEnt->pev->takedamage != DAMAGE_NO)
			pEnt->TakeDamage(VARS(INDEXENT(0)), VARS(INDEXENT(0)), 100000.0f, DMG_GENERIC);
		else
			pEnt->Use(nullptr, nullptr, USE_TOGGLE, 0.0f);
		broken++;
	}
	CONSOLE_ECHO("Loner-Strike nav learning: Death Race - %d death crates kept clear of, %d other crates broken first\n", int(s_lsLearnDeath.size()), broken);
}

bool LsDraceNoNode(const Vector &floor)
{
	if (s_lsLearnDeath.empty() || !LsDraceMap())
		return false;
	float r = 16.0f + LS_DEATH_LEARN_PAD;
	for (const LsDBox &b : s_lsLearnDeath)
		if (floor.x + r > b.lo.x && floor.x - r < b.hi.x && floor.y + r > b.lo.y && floor.y - r < b.hi.y && floor.z + HumanHeight > b.lo.z && floor.z + 1.0f < b.hi.z)
			return true;
	return false;
}

int LsDraceLearnBoxes()
{
	return int(s_lsLearnDeath.size());
}

void LsDraceLearnBox(int i, Vector *lo, Vector *hi)
{
	*lo = s_lsLearnDeath[i].lo;
	*hi = s_lsLearnDeath[i].hi;
}

// ---- water: the world's, and func_water's (its skin is what it is: -3 water, -4 slime, -5 lava) --------

struct LsWaterBox { Vector lo, hi; int contents; };
static std::vector<LsWaterBox> s_lsWater;
static char s_lsWaterMap[64] = "";

int LsDraceWater(const Vector &p)
{
	int c = POINT_CONTENTS(p);
	if (c == CONTENTS_WATER || c == CONTENTS_SLIME || c == CONTENTS_LAVA)
		return c;
	if (Q_strcmp(s_lsWaterMap, STRING(gpGlobals->mapname)))
	{
		Q_strlcpy(s_lsWaterMap, STRING(gpGlobals->mapname));
		s_lsWater.clear();
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_water")) != nullptr;)
		{
			LsWaterBox b;
			b.lo = pEnt->pev->absmin;
			b.hi = pEnt->pev->absmax;
			b.contents = int(pEnt->pev->skin);
			if (b.contents != CONTENTS_WATER && b.contents != CONTENTS_SLIME && b.contents != CONTENTS_LAVA)
			{
				// (no skin: what it is comes from its texture - abo's "!toxicgrn" pools, read as water, killed every
				// runner that waded in, a round in 30 seconds)
				b.contents = CONTENTS_WATER;
				Vector mid = (b.lo + b.hi) * 0.5f;
				const char *tex = TRACE_TEXTURE(pEnt->edict(), Vector(mid.x, mid.y, b.hi.z + 16.0f), Vector(mid.x, mid.y, b.lo.z + 1.0f));
				if (tex)
				{
					char low[32];
					int k = 0;
					for (; tex[k] && k < 31; k++)
						low[k] = char(tolower((unsigned char)tex[k]));
					low[k] = 0;
					if (Q_strstr(low, "lava"))
						b.contents = CONTENTS_LAVA;
					else if (Q_strstr(low, "slime") || Q_strstr(low, "toxic") || Q_strstr(low, "acid"))
						b.contents = CONTENTS_SLIME;
				}
			}
			s_lsWater.push_back(b);
		}
		int kinds[3] = {};
		for (const LsWaterBox &b : s_lsWater)
			kinds[b.contents == CONTENTS_LAVA ? 2 : b.contents == CONTENTS_SLIME ? 1 : 0]++;
		if (!s_lsWater.empty())
			CONSOLE_ECHO("Loner-Strike Death Race: func_water - %d water, %d slime, %d lava\n", kinds[0], kinds[1], kinds[2]);
		for (const LsWaterBox &b : s_lsWater)
			CONSOLE_ECHO("  func_water %.0f %.0f %.0f .. %.0f %.0f %.0f: %s\n", b.lo.x, b.lo.y, b.lo.z, b.hi.x, b.hi.y, b.hi.z,
				b.contents == CONTENTS_LAVA ? "lava" : b.contents == CONTENTS_SLIME ? "slime" : "water");
	}
	for (const LsWaterBox &b : s_lsWater)
		if (p.x > b.lo.x && p.x < b.hi.x && p.y > b.lo.y && p.y < b.hi.y && p.z > b.lo.z && p.z < b.hi.z)
			return b.contents;
	return 0;
}

// The top of the water a point is in (the point itself when it isn't)
float LsDraceWaterTop(const Vector &p)
{
	float top = p.z;
	while (top < p.z + 400.0f && LsDraceWater(Vector(p.x, p.y, top + 4.0f)))
		top += 4.0f;
	return top;
}

// ---- path costs --------------------------------------------------------------------------------

static std::vector<std::vector<int>> s_lsAreaCrates;	// area id -> crates near it
static std::vector<char> s_lsAreaHurtWet;				// area id -> slime (1) or lava (2) on its floor
static int s_lsAreaCratesLoads = -1;

static void LsDraceIndexAreas()
{
	if (s_lsAreaCratesLoads == g_lsNavLoads && !s_lsAreaCrates.empty())
		return;
	s_lsAreaCratesLoads = g_lsNavLoads;
	LsCratesRead();
	unsigned int maxId = 0;
	for (CNavArea *area : TheNavAreaList)
		maxId = Q_max(maxId, area->GetID());
	s_lsAreaCrates.assign(maxId + 1, std::vector<int>());
	s_lsAreaHurtWet.assign(maxId + 1, 0);
	// (and a trigger_hurt always on over a floor - toronto's acid pool, under "stepping stones" that are only
	// func_illusionary: a few points a hit, not the deathrun's deadly kind, but it wore every runner down that waded it)
	std::vector<std::pair<Vector, Vector>> hurts;
	for (CBaseEntity *pH = nullptr; (pH = UTIL_FindEntityByClassname(pH, "trigger_hurt")) != nullptr;)
		if (FStringNull(pH->pev->targetname) && pH->pev->solid != SOLID_NOT)
			hurts.push_back(std::make_pair(pH->pev->absmin, pH->pev->absmax));
	for (CNavArea *area : TheNavAreaList)
	{
		Vector c = *area->GetCenter();
		int w = LsDraceWater(c + Vector(0, 0, 4.0f));
		int wet = w == CONTENTS_SLIME ? 1 : (w == CONTENTS_LAVA ? 2 : 0);
		for (size_t h = 0; h < hurts.size() && !wet; h++)
		{
			const Vector &lo = hurts[h].first, &hi = hurts[h].second;
			if (c.x > lo.x && c.x < hi.x && c.y > lo.y && c.y < hi.y && c.z + 2.0f < hi.z && c.z + HumanHeight > lo.z)
				wet = 1;
		}
		s_lsAreaHurtWet[area->GetID()] = wet;
	}
	const float pad = 16.0f + 12.0f;
	for (CNavArea *area : TheNavAreaList)
	{
		const Extent *e = area->GetExtent();
		for (size_t i = 0; i < s_lsCrates.size(); i++)
		{
			const LsCrate &c = s_lsCrates[i];
			// (death crates and bad ones: the good ones are taken on purpose, LsDrCratePick)
			if (c.kind != LSC_DEATH && !LsCrateBad(c.kind))
				continue;
			if (e->hi.x < c.lo.x - pad || e->lo.x > c.hi.x + pad || e->hi.y < c.lo.y - pad || e->lo.y > c.hi.y + pad)
				continue;
			if (e->lo.z > c.hi.z + 8.0f || e->hi.z + HumanHeight < c.lo.z)
				continue;
			s_lsAreaCrates[area->GetID()].push_back(int(i));
		}
	}
}

// Godmode from a crate (10 s) with this much of it left (0 none)
static float s_lsGodSince[MAX_CLIENTS + 1];
float LsDraceGodLeft(CBasePlayer *p)
{
	int i = p->entindex();
	if (i < 1 || i > MAX_CLIENTS || p->pev->takedamage != DAMAGE_NO || s_lsGodSince[i] <= 0.0f)
		return 0.0f;
	return Q_max(0.0f, 10.0f - (gpGlobals->time - s_lsGodSince[i]));
}

static float LsOverlap1(float alo, float ahi, float blo, float bhi)
{
	return Q_max(0.0f, Q_min(ahi, bhi) - Q_max(alo, blo));
}

// A walk through this area: the edge of a death crate dear (the share of it a player touching distance
// from one), a bad crate's a little; with godmode left, nothing
// Slime (1) or lava (2) on an area's floor, else 0
int LsDraceAreaWet(const CNavArea *area)
{
	if (!LsDraceOn() || !area)
		return 0;
	LsDraceIndexAreas();
	unsigned int id = area->GetID();
	return id < s_lsAreaHurtWet.size() ? s_lsAreaHurtWet[id] : 0;
}

bool LsDrLaneLink(const CNavArea *from, const CNavArea *to);	// (cs_bot_ls_deathrun.cpp)
float LsDraceAreaCost(CCSBot *bot, const CNavArea *area, const CNavArea *fromArea)
{
	if (!LsDraceOn())
		return 1.0f;
	LsDraceIndexAreas();
	unsigned int id = area->GetID();
	if (id >= s_lsAreaCrates.size())
		return 1.0f;
	if (bot && LsDraceGodLeft(bot) > 3.0f)
		return 1.0f;
	// (slime and lava hurt the longer you're in them: round them when there's a way)
	float cost = 1.0f + (s_lsAreaHurtWet[id] == 1 ? 20.0f : (s_lsAreaHurtWet[id] == 2 ? 40.0f : 0.0f));	// (only with no other way)
	if (s_lsAreaCrates[id].empty())
		return cost;
	const Extent *e = area->GetExtent();
	float sx = Q_max(1.0f, e->hi.x - e->lo.x), sy = Q_max(1.0f, e->hi.y - e->lo.y);
	// (come to along a lane: it was made clear of the death crates - only the crates walked through count)
	bool lane = fromArea && LsDrLaneLink(fromArea, area);
	for (int i : s_lsAreaCrates[id])
	{
		if (i < 0 || size_t(i) >= s_lsCrates.size())
			continue;
		const LsCrate &c = s_lsCrates[i];
		if (!LsCrateAlive(c) || (lane && c.kind == LSC_DEATH))
			continue;
		float pad = c.kind == LSC_DEATH ? 16.0f + 12.0f : 16.0f;
		float f = LsOverlap1(e->lo.x, e->hi.x, c.lo.x - pad, c.hi.x + pad) * LsOverlap1(e->lo.y, e->hi.y, c.lo.y - pad, c.hi.y + pad) / (sx * sy);
		cost += (c.kind == LSC_DEATH ? 6.0f : 1.2f) * f;
	}
	return Q_min(cost, 30.0f);
}

// ---- steering: clear of the death crates -------------------------------------------------------

// (Death Race) the chance a runner misjudges one death crate, lane or hole this round: a weak runner's, a reckless one's, none
// for the best - the user's bar: present, scaled by skill and personality, near zero for top skill. The old curve had a floor
// for everyone (0.0006) and a top player's chance was a quarter of a weak one's; two top players died to crates in M6
float LsDraceMisjudgeP(CCSBot *me, float scale)
{
	float sk = me->LsSkill(), ag = me->LsAggro();
	float t = Q_max(0.0f, Q_min(1.0f, (0.92f - sk) / 0.92f));
	// (c13: steeper - mostly the weak and the reckless. On c12 five of eight slips on toronto were mid-skill runners (0.40-0.65), and its
	// crate deaths outran its other deaths in a mixed lobby (F9: 0.8 against 0.2 a round). The cube keeps a rookie's slip about as it was
	// (0.2: 0.076 -> 0.056 a round) and more than halves a solid player's (0.5: 0.026 -> 0.011); calm to reckless is 1 to 2.6 now (was 1.4), the
	// middle as before; drtest3 8192 off)
	if (int(cv_bot_ls_drtest3.value) & 8192)
		return scale * (0.016f + 0.006f * ag) * t * t;
	return scale * (0.010f + 0.016f * ag) * t * t * t;
}

// (Death Race) a misjudge acting: a trace note, once a crate (or lane) a few seconds, with the runner's skill
void LsDraceMisjudgeNote(CCSBot *me, int what, const char *kind)
{
	static float s_at[MAX_CLIENTS + 1];
	static int s_what[MAX_CLIENTS + 1];
	int i = me->entindex();
	if (cv_bot_ls_trace.value <= 0.0f || i < 1 || i > MAX_CLIENTS)
		return;
	float now = gpGlobals->time;
	if (s_what[i] == what + 1 && now - s_at[i] < 3.0f && now >= s_at[i])
		return;
	s_what[i] = what + 1;
	s_at[i] = now;
	me->LsTraceNote(UTIL_VarArgs("drace: misjudges %s (#%d), skill %.2f aggro %.2f", kind, what, me->LsSkill(), me->LsAggro()));
}

static float LsDraceMargin(CCSBot *me)
{
	// (a careful, skilled runner keeps more room; nobody keeps none)
	return 5.0f + 9.0f * me->LsSkill() + 3.0f * (1.0f - me->LsAggro());
}

// Each command: the move toward a death crate too close is taken out, and a runner right at one is
// moved off it, as a player keeps clear of one
void LsDraceDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!bot->IsBot() || !bot->IsAlive() || bot->m_iTeam != CT || !LsDraceOn())
		return;
	if (LsDraceGodLeft(bot) > 1.0f)
		return;	// (godmode: they're nothing)
	bool LsRideBusy(CBasePlayer *bot);
	if (LsRideBusy(bot))
	{
		// (on the lift itself: the ride code's moves. Walking to it or waiting by it, the death crates are kept clear of as ever -
		// jailbreak_b2's lift has one in its doorway, and runners walked to the lift's stop straight into it)
		edict_t *g = bot->pev->groundentity;
		if (!(bot->pev->flags & FL_ONGROUND) || (g && !FNullEnt(g) && g != INDEXENT(0) && !LsDraceCrateEnt(VARS(g))))
			return;
	}
	bool LsDrHurdleOn(int idx);
	if (LsDrHurdleOn(bot->entindex()))
		return;	// (a duck-jump over them: the jump's own line)
	bool LsDrSacrificing(int idx);
	if (LsDrSacrificing(bot->entindex()))
		return;	// (walking into one on purpose, to open a wall nobody else can)
	// (and on its way to the wall's mouth for it: the mouth stands right by the crates - toronto's big room wall (#106): every pick stood at
	// -1470 911, the berth holding it 28 off the crate and off the mouth, never "in", and the round ran out with all four picks used,
	// F9 on a207/a208; drtest3 256 off)
	bool LsDrSacrificeActive(int idx);
	if (!(int(cv_bot_ls_drtest3.value) & 256) && LsDrSacrificeActive(bot->entindex()))
		return;
	bool LsDrMisjudging(int idx);
	if (LsDrMisjudging(bot->entindex()))
		return;	// (a lane's corner cut toward one, misjudged)
	LsCratesRead();
	CCSBot *me = static_cast<CCSBot *>(bot);
	float margin = LsDraceMargin(me);
	// (in a lane between them: as much as the lane has - its line is down its middle)
	float LsDrSqueezeRoom(int idx);
	float room = LsDrSqueezeRoom(bot->entindex());
	if (room >= 0.0f)
		margin = Q_min(margin, Q_max(0.5f, room - 0.5f));
	Vector o = bot->pev->origin;
	Vector2D v = bot->pev->velocity.Make2D();
	// (swimming: it drifts and turns late - toronto's pool has death crates under its water, and runners swimming its
	// gaps brushed them: a wider berth and a longer look ahead in water)
	bool swim = bot->pev->waterlevel >= 2;
	if (swim && room < 0.0f)
		margin = Q_max(margin, 12.0f);	// (toronto's gaps between them are 64: a hull and 16 a side - more and it pushes from both)
	// (head under: up to the top - runners sank to the bottom of toronto's pool between its crates and drowned there)
	bool LsDrDiving(int idx);
	if (bot->pev->waterlevel >= 3 && !LsDrDiving(bot->entindex()))
		*buttons |= IN_JUMP;
	// (out of the water onto the bank its path goes on from: face the bank and push straight at it with jump held - Half-Life's water
	// jump wants the wall ahead of the eyes and the forward key. toronto's swimmers at the end of its pool's lane faced along the wall,
	// pushed forward and sideways, bobbed at the bank for 10 s and more beside a death crate under the surface, and some drifted onto
	// it: P3's real stuck and two of its crate deaths)
	bool LsDrSwimming(int idx);
	if (swim && !LsDrDiving(bot->entindex()) && !LsDrSwimming(bot->entindex()) && me->HasPath() && !me->IsOnLadder())
	{
		int k = Q_max(0, Q_min(me->LsPathIndex(), me->LsPathLength() - 1));
		Vector want = me->LsPathPos(k);
		Vector2D to = (want - bot->pev->origin).Make2D();
		float dist = to.Length();
		if (want.z > bot->pev->origin.z + 12.0f && want.z < bot->pev->origin.z + 80.0f && dist > 4.0f && dist < 96.0f)
		{
			TraceResult tr;
			Vector u(to.x / dist, to.y / dist, 0.0f);
			Vector a = bot->pev->origin + Vector(0, 0, 8.0f);
			UTIL_TraceLine(a, a + u * 40.0f, ignore_monsters, ENT(bot->pev), &tr);
			// (the bank, not a crate's side under the water: pushed at a death crate with jump held, Half-Life's water jump threw toronto's
			// swimmers up onto it, P8)
			bool crateSide = tr.flFraction < 1.0f && tr.pHit && !FNullEnt(tr.pHit) && LsDraceCrateEnt(VARS(tr.pHit));
			// (nor along a wall past a death crate's side under the water: a swimmer at toronto's west wall pushed for a path point back east
			// along it - its last area the east bank - and swam onto #62, Q1)
			bool crateWay = false;
			for (float a = 8.0f; a <= 40.0f && !crateWay; a += 8.0f)
				crateWay = LsDraceNearDeath(Vector(bot->pev->origin.x + u.x * a, bot->pev->origin.y + u.y * a, bot->pev->origin.z - HalfHumanHeight), 2.0f);
			if (tr.flFraction < 1.0f && !crateSide && !crateWay)
			{
				Vector look(want.x, want.y, bot->pev->origin.z + bot->pev->view_ofs.z);
				me->SetLookAt("Loner-Strike: drace out of the water", &look, PRIORITY_HIGH, 0.4f, false, 10.0f);
				float yw = bot->pev->v_angle.y * float(M_PI / 180.0), cy = cosf(yw), sy = sinf(yw);
				float wx2 = u.x * 250.0f, wy2 = u.y * 250.0f;
				*forward = wx2 * cy + wy2 * sy;
				*strafe = wx2 * sy - wy2 * cy;
				*buttons |= IN_JUMP;
				*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
				if (*forward > 1.0f) *buttons |= IN_FORWARD; else if (*forward < -1.0f) *buttons |= IN_BACK;
				if (*strafe > 1.0f) *buttons |= IN_MOVERIGHT; else if (*strafe < -1.0f) *buttons |= IN_MOVELEFT;
			}
		}
	}
	// (diving down to a hole in a pool's floor: no jump key - in water it swims up; abo's divers rose back to the surface over its hole, X10)
	if (bot->pev->waterlevel >= 1 && LsDrDiving(bot->entindex()))
		*buttons &= ~IN_JUMP;
	Vector ahead = o + Vector(v.x, v.y, 0.0f) * (swim ? 0.4f : 0.18f);
	float zlo = o.z - HalfHumanHeight - 8.0f, zhi = o.z + HalfHumanHeight + 8.0f;
	if (bot->pev->velocity.z < -50.0f)
		zlo -= 24.0f;	// (falling: what's below too)
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	float wx = *forward * c + *strafe * s, wy = *forward * s - *strafe * c;
	bool changed = false;
	bool LsDrLaneTarget(int idx, Vector *at);
	Vector target;
	bool haveTarget = LsDrLaneTarget(bot->entindex(), &target);
	for (const LsCrate &k : s_lsCrates)
	{
		if (k.kind != LSC_DEATH || k.lo.z > zhi || k.hi.z < zlo)
			continue;
		if (k.lo.x > o.x + 120.0f || k.hi.x < o.x - 120.0f || k.lo.y > o.y + 120.0f || k.hi.y < o.y - 120.0f)
			continue;
		if (!LsCrateAlive(k))
			continue;
		Vector2D away;
		float now = LsBoxDist2D(o, k.lo, k.hi, &away) - 16.0f;
		float soon = LsBoxDist2D(ahead, k.lo, k.hi) - 16.0f;
		// (by its corner, going on past its side: the room that counts is across the way it goes - kept off the side it passes, not pushed back
		// from the corner. Two runners at calle's channel slalom under the hatch, passing the first crate's corner a unit off its side, were held
		// back from the corner diagonally and the whole queue stood there for the round, C156/C157, b158)
		{
			float cx = Q_max(k.lo.x, Q_min(o.x, k.hi.x)), cy = Q_max(k.lo.y, Q_min(o.y, k.hi.y));
			float dx = o.x - cx, dy = o.y - cy;
			float mv = Q_max(Q_fabs(wx), Q_fabs(wy));
			if (Q_fabs(dx) > 0.5f && Q_fabs(dy) > 0.5f && mv > 20.0f)
			{
				// (moving along y past its x-side, or along x past its y-side - and away from or alongside it the other way)
				if (Q_fabs(wy) > 2.0f * Q_fabs(wx) && Q_fabs(dx) >= 16.0f - 0.5f)
				{
					away = Vector2D(dx > 0.0f ? 1.0f : -1.0f, 0.0f);
					now = Q_fabs(dx) - 16.0f;
					soon = Q_max(soon, now);
				}
				else if (Q_fabs(wx) > 2.0f * Q_fabs(wy) && Q_fabs(dy) >= 16.0f - 0.5f)
				{
					away = Vector2D(0.0f, dy > 0.0f ? 1.0f : -1.0f);
					now = Q_fabs(dy) - 16.0f;
					soon = Q_max(soon, now);
				}
			}
		}
		// (now and then one misjudged - this runner's one slip a round near death crates, LsDrSlipDue: no berth from it, a drift its way, and
		// it may be the one that kills him. The user's call, 2026-12-12: some break a death crate)
		{
			int ci = int(&k - &s_lsCrates[0]);
			int LsDrSlipCrate(int idx, CCSBot *me, int near, float dist);
			if (LsDrSlipCrate(bot->entindex(), me, ci, now) == ci)
			{
				if (now < 24.0f)
				{
					float pace = Q_max(40.0f, v.Length());
					float drift = Q_min(110.0f, (0.35f + 0.5f * (1.0f - me->LsSkill())) * pace);
					wx -= drift * away.x;
					wy -= drift * away.y;
					changed = true;
					LsDraceMisjudgeNote(me, ci, "a death crate");
				}
				continue;
			}
		}
		// (a wall, or another crate, close the other way: the berth is half the gap - kept centred between them, not held off the crate
		// into the wall. calle's channel under the hatch passes its first slalom crate in a gap 13 wider than a body: with the full margin
		// every runner stood north of it for the round, C152b/C156, b157)
		float mk = margin;
		if (now < margin)
		{
			TraceResult tw;
			float look = margin - now + 2.0f;
			UTIL_TraceHull(o, o + Vector(away.x, away.y, 0.0f) * look, ignore_monsters, human_hull, bot->edict(), &tw);
			if (!tw.fStartSolid && tw.flFraction < 1.0f)
				mk = Q_max(0.5f, Q_min(margin, 0.5f * (now + look * tw.flFraction)));
		}
		// (making for a lane's point closer to this crate than the margin: the berth no wider than that point's own room - held at the
		// margin's edge with the point past it, a runner stood pushing: toronto's maze lane at -822 1316, 10.1 off #129 for minutes, T25)
		float kMargin = mk;	// (b157's wall half-gap, capped by the lane point's room)
		if (haveTarget)
		{
			float tc = LsBoxDist2D(target, k.lo, k.hi) - 16.0f;
			if (tc < kMargin && (target - o).Make2D().IsLengthLessThan(160.0f))
				kMargin = Q_max(0.5f, tc - 0.5f);
		}
		if (Q_min(now, soon) >= kMargin)
			continue;
		// (trace: which crate a runner that isn't moving is kept off - toronto's maze mouth, keys toward a lane point taken out, N1/N2)
		if (cv_bot_ls_trace.value > 0.0f && v.IsLengthLessThan(20.0f))
		{
			static float s_berthNoteAt[MAX_CLIENTS + 1];
			int bi = bot->entindex();
			if (bi >= 1 && bi <= MAX_CLIENTS && (gpGlobals->time - s_berthNoteAt[bi] > 1.0f || gpGlobals->time < s_berthNoteAt[bi]))
			{
				s_berthNoteAt[bi] = gpGlobals->time;
				me->LsTraceNote(UTIL_VarArgs("drace: berth from #%d (%.0f %.0f .. %.0f %.0f) now %.1f soon %.1f margin %.1f room %.1f skill %.2f aggro %.2f",
					int(&k - &s_lsCrates[0]), k.lo.x, k.lo.y, k.hi.x, k.hi.y, now, soon, kMargin, room, me->LsSkill(), me->LsAggro()));
			}
		}
		float margin = kMargin;
		// (the part of the move toward it goes; right at it, a step away as well)
		float toward = -(wx * away.x + wy * away.y);
		// (held off it 4 s at one spot, the way on past it: the next area out of its paths a while and a new path - seaside's mine field
		// (#17, #21 by 330..375 -960..-1030) held runners at the berth's edge with the course's point past it, a cluster of real stucks
		// whenever the field arrived together, F9. Not while it waits on purpose - a lane's queue, a wall, a hop's turn; drtest3 256 off)
		if (toward > 0.0f && v.IsLengthLessThan(20.0f) && !(int(cv_bot_ls_drtest3.value) & 256) && !LsDrWaitWhy(me))
		{
			static float s_berthSince[MAX_CLIENTS + 1];
			static Vector2D s_berthAt[MAX_CLIENTS + 1];
			static float s_berthSeen[MAX_CLIENTS + 1];
			int bi = bot->entindex();
			float t = gpGlobals->time;
			if (bi >= 1 && bi <= MAX_CLIENTS)
			{
				if (t - s_berthSeen[bi] > 1.0f || t < s_berthSeen[bi] || (o.Make2D() - s_berthAt[bi]).IsLengthGreaterThan(24.0f))
				{
					s_berthSince[bi] = t;
					s_berthAt[bi] = o.Make2D();
				}
				s_berthSeen[bi] = t;
				if (t - s_berthSince[bi] > 4.0f && me->GetLastKnownArea())
				{
					s_berthSince[bi] = t;
					me->LsDrAvoidAhead();
					if (cv_bot_ls_trace.value > 0.0f)
						me->LsTraceNote(UTIL_VarArgs("drace: held off death crate #%d 4 s: another way", int(&k - &s_lsCrates[0])));
				}
			}
		}
		if (toward > 0.0f)
		{
			wx += toward * away.x;
			wy += toward * away.y;
			changed = true;
		}
		if (now < kMargin)
		{
			float push = 250.0f * Q_min(1.0f, (kMargin - now) / Q_max(1.0f, kMargin));
			// (coming at it fast: brake against the run, not only stop pushing)
			float closing = -(v.x * away.x + v.y * away.y);
			if (closing > 60.0f)
				push = Q_max(push, Q_min(250.0f, closing));
			wx += push * away.x;
			wy += push * away.y;
			changed = true;
		}
	}
	// (fast - a speed crate's pace, a slope's - with a death crate close along the way it's going: eased off, as a person does
	// running down among them; abo's runners came down its slope after the first pit at 250-330 and slid into its crates)
	if ((bot->pev->flags & FL_ONGROUND) && !swim)
	{
		float sp = v.Length();
		if (sp > 170.0f)
		{
			Vector far = o + Vector(v.x, v.y, 0.0f) * 0.45f;
			for (const LsCrate &k : s_lsCrates)
			{
				if (k.kind != LSC_DEATH || k.lo.z > zhi || k.hi.z < zlo - 24.0f || !LsCrateAlive(k))
					continue;
				if (LsBoxDist2D(far, k.lo, k.hi) - 16.0f < margin + 10.0f)
				{
					// (keys against the run, down to a careful pace)
					float ux = v.x / sp, uy = v.y / sp;
					float along = wx * ux + wy * uy;
					if (along > 0.0f)
					{
						wx -= along * ux;
						wy -= along * uy;
					}
					wx -= 120.0f * ux;
					wy -= 120.0f * uy;
					changed = true;
					break;
				}
			}
		}
	}
	// (swimming a lane among the crates under the surface: no faster than a careful swimmer, whatever pushed it on - toronto's runners
	// off the east bank reached 134 along its north lane and swam on into crate #62 at the far end, two in P11. The water's own drag
	// is slow to take a pace off: the move against it)
	if (bot->pev->waterlevel >= 1 && !(bot->pev->flags & FL_ONGROUND) && (LsDrSwimming(bot->entindex()) || LsDraceNearDeath(o - Vector(0, 0, HalfHumanHeight), 80.0f))
		&& v.IsLengthGreaterThan(95.0f))
	{
		float vl = v.Length();
		wx = -v.x / vl * 120.0f;
		wy = -v.y / vl * 120.0f;
		changed = true;
	}
	if (!changed)
		return;
	float len = sqrtf(wx * wx + wy * wy);
	if (len > 250.0f)
	{
		wx *= 250.0f / len;
		wy *= 250.0f / len;
	}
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

// ---- what happened (each frame) -----------------------------------------------------------------

struct LsDraceLife
{
	bool alive = false;
	bool held = false;				// standing still on purpose this frame (a gate, a crate being cleared)
	float heldAt = -99.0f;
	const char *heldWhy = "held";	// (what for: LsDraceHeld's caller)
	float waitT = 0.0f, freeT = 0.0f;	// (this stand: seconds still on purpose - LsDrWaitWhy - and seconds still for no reason)
	bool waitNoted = false, realNoted = false;
	const char *waitWhy = "";		// (this stand's last wait reason)
	int uses[LSC_KINDS] = {};		// crates of each kind it got this life
	int picks = 0;					// good crates this round
	int crateDeaths = 0;			// death crate deaths this round (not sacrifices)
	Vector last;
	Vector stillFrom;				// where it was when it last moved off
	Vector waitFrom;				// (the waiting/stuck split's stand: where it began)
	float stillSince = 0.0f;
	bool stuckNoted = false;
	std::vector<int> close;			// death crates it's within 64 units of now
};

static LsDraceLife s_lsLife[MAX_CLIENTS + 1];

struct LsDraceRound
{
	float start = -1.0f;
	int number = 0;
	bool summed = false;
	char finisher[32] = "";
	bool finisherBot = false;
	int finisherIdx = -1;
	float finishAt = 0.0f;
	int runners = 0;
	int passes = 0, crateDeaths = 0, otherDeaths = 0, playerDeaths = 0, stuck = 0, picks = 0, sacrifices = 0;
	int shotCrates = 0;
	int waits = 0, realStuck = 0, openWaits = 0;
	float waitSecs = 0.0f;			// (the noted waits' seconds, summed as each ends)	// (standing still 10 s: on purpose / for no reason / a wait still standing at the end)
	float stepAt = -1.0f;
	static const int WHYS = 16;
	const char *whyName[WHYS] = {};	// (the waits by reason; the reasons are string constants)
	int whyN[WHYS] = {};
};

static LsDraceRound s_lsRound;
static int s_lsFightNades[MAX_CLIENTS + 1], s_lsFightShots[MAX_CLIENTS + 1];	// (the round's crate grenades thrown and shots fired, a runner: ls_drace_stat)
static std::vector<EntityHandle<CBaseEntity>> s_lsWinButtons;
static std::vector<char> s_lsWinDown;
static char s_lsWinMap[64] = "";

static void LsWinButtonsRead()
{
	if (!Q_strcmp(s_lsWinMap, STRING(gpGlobals->mapname)))
		return;
	Q_strlcpy(s_lsWinMap, STRING(gpGlobals->mapname));
	s_lsWinButtons.clear();
	const char *classes[] = { "func_button", "func_rot_button" };
	for (const char *cls : classes)
		for (CBaseEntity *pBtn = nullptr; (pBtn = UTIL_FindEntityByClassname(pBtn, cls)) != nullptr;)
		{
			// (Deathrace_Main's own test: the name's first letter 'w', its fourth 'b' - "winbut")
			const char *name = STRING(pBtn->pev->targetname);
			if (name && Q_strlen(name) >= 4 && name[0] == 'w' && name[3] == 'b')
				s_lsWinButtons.push_back(pBtn);
		}
	s_lsWinDown.assign(s_lsWinButtons.size(), 0);
}

// The map's finish buttons (Deathrace_Main: pressing one wins)
int LsDraceWinButtons()
{
	LsWinButtonsRead();
	return int(s_lsWinButtons.size());
}

CBaseEntity *LsDraceWinButton(int i)
{
	LsWinButtonsRead();
	return (i >= 0 && size_t(i) < s_lsWinButtons.size()) ? (CBaseEntity *)s_lsWinButtons[i] : nullptr;
}

void LsDraceHeld(int idx, const char *why)
{
	if (idx >= 1 && idx <= MAX_CLIENTS)
	{
		s_lsLife[idx].heldAt = gpGlobals->time;
		s_lsLife[idx].heldWhy = why ? why : "held";
	}
}

const char *LsDraceHeldWhy(int idx)
{
	return (idx >= 1 && idx <= MAX_CLIENTS) ? s_lsLife[idx].heldWhy : "held";
}

// (the round's waits by reason, for its summary: "wall 3 lane 2 ...")
static void LsDraceWaitTally(const char *why)
{
	LsDraceRound &R = s_lsRound;
	for (int k = 0; k < LsDraceRound::WHYS; k++)
	{
		if (!R.whyName[k] || !Q_strcmp(R.whyName[k], why))
		{
			R.whyName[k] = why;
			R.whyN[k]++;
			return;
		}
	}
}

float LsDraceHeldAt(int idx)
{
	return (idx >= 1 && idx <= MAX_CLIENTS) ? s_lsLife[idx].heldAt : -99.0f;
}

int LsDraceUses(int idx, int kind)
{
	return (idx >= 1 && idx <= MAX_CLIENTS && kind >= 0 && kind < LSC_KINDS) ? s_lsLife[idx].uses[kind] : 0;
}

int LsDracePicks(int idx)
{
	return (idx >= 1 && idx <= MAX_CLIENTS) ? s_lsLife[idx].picks : 0;
}

bool LsDraceUseLeft(int idx, int kind)
{
	return kind >= 0 && kind < LSC_KINDS && s_lsCrateMax[kind] > 0 && LsDraceUses(idx, kind) < s_lsCrateMax[kind];
}

int LsDraceShotCrate()
{
	return ++s_lsRound.shotCrates;
}

static void LsDraceSum(const char *why)
{
	LsDraceRound &R = s_lsRound;
	if (R.summed || R.start < 0.0f)
		return;
	R.summed = true;
	if (!R.runners)
		return;	// (nobody ran: a restart's moment between rounds, not a round)
	// (2.0.1 tests: each runner's arm - bot_ls_race_ab - how far it got, its crate weapons used)
	{
		float LsDraceToEndOf(CBasePlayer *p);
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p->m_iTeam != CT || !p->IsBot())
				continue;
			UTIL_LogPrintf("ls_drace_stat \"%s\" arm %s finisher %d alive %d toend %.0f nades %d shots %d\n", STRING(p->pev->netname), LsRaceNew(p) ? "new" : "old",
				R.finisherIdx == i ? 1 : 0, p->IsAlive() ? 1 : 0, R.finisherIdx == i ? 0.0f : LsDraceToEndOf(p), s_lsFightNades[i], s_lsFightShots[i]);
			s_lsFightNades[i] = s_lsFightShots[i] = 0;
		}
	}
	int alive = 0, bots = 0, minPicks = 999, sumPicks = 0;
	char none[160] = "";
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p->m_iTeam != CT)
			continue;
		if (p->IsAlive())
			alive++;
		if (p->IsBot())
		{
			bots++;
			minPicks = Q_min(minPicks, s_lsLife[i].picks);
			sumPicks += s_lsLife[i].picks;
			if (!s_lsLife[i].picks)
				Q_snprintf(none + Q_strlen(none), sizeof(none) - Q_strlen(none), "%s%d", none[0] ? " " : "", i);
		}
	}
	// (by skill band - top 0.75 up, mid, low under 0.4 - and front half against back half by the way left: crates each, and
	// the death crate deaths; the user's bar: leaders and the skilled take more, the weak break a death crate now and then)
	{
		float LsDraceToEndOf(CBasePlayer *p);
		int bn[3] = { 0, 0, 0 }, bp[3] = { 0, 0, 0 }, bd[3] = { 0, 0, 0 };
		std::vector<std::pair<float, int>> order;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p->m_iTeam != CT || !p->IsBot())
				continue;
			float sk = static_cast<CCSBot *>(p)->LsSkill();
			int b = sk >= 0.75f ? 0 : (sk >= 0.4f ? 1 : 2);
			bn[b]++;
			bp[b] += s_lsLife[i].picks;
			bd[b] += s_lsLife[i].crateDeaths;
			float t = R.finisherIdx == i ? -1.0f : LsDraceToEndOf(p);
			order.push_back(std::make_pair(t < 0.0f && R.finisherIdx != i ? 1e9f : t, s_lsLife[i].picks));
		}
		std::sort(order.begin(), order.end());
		int half = int(order.size()) / 2, fp = 0, tp = 0, f3 = 0, r3 = 0;
		int n3 = Q_min(3, int(order.size()));
		for (size_t k = 0; k < order.size(); k++)
		{
			(int(k) < half ? fp : tp) += order[k].second;
			(int(k) < n3 ? f3 : r3) += order[k].second;
		}
		// (and by aggression - the personality's recklessness: calm under 0.35, reckless 0.65 up)
		{
			int an[3] = { 0, 0, 0 }, ap[3] = { 0, 0, 0 }, ad[3] = { 0, 0, 0 };
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || p->m_iTeam != CT || !p->IsBot())
					continue;
				float ag = static_cast<CCSBot *>(p)->LsAggro();
				int b = ag < 0.35f ? 0 : (ag < 0.65f ? 1 : 2);
				an[b]++;
				ap[b] += s_lsLife[i].picks;
				ad[b] += s_lsLife[i].crateDeaths;
			}
			CONSOLE_ECHO("ls_drace round %d crates by aggro: calm %d bots avg %.2f deaths %d, mid %d avg %.2f deaths %d, reckless %d avg %.2f deaths %d; first three avg %.2f, the rest avg %.2f\n",
				R.number, an[0], an[0] ? float(ap[0]) / an[0] : 0.0f, ad[0], an[1], an[1] ? float(ap[1]) / an[1] : 0.0f, ad[1], an[2], an[2] ? float(ap[2]) / an[2] : 0.0f, ad[2],
				n3 ? float(f3) / n3 : 0.0f, int(order.size()) - n3 ? float(r3) / (int(order.size()) - n3) : 0.0f);
		}
		CONSOLE_ECHO("ls_drace round %d crates by skill: top %d bots avg %.2f deaths %d, mid %d avg %.2f deaths %d, low %d avg %.2f deaths %d; front half avg %.2f, back half avg %.2f; first three avg %.2f, the rest avg %.2f\n",
			R.number, bn[0], bn[0] ? float(bp[0]) / bn[0] : 0.0f, bd[0], bn[1], bn[1] ? float(bp[1]) / bn[1] : 0.0f, bd[1], bn[2], bn[2] ? float(bp[2]) / bn[2] : 0.0f, bd[2],
			half ? float(fp) / half : 0.0f, int(order.size()) - half ? float(tp) / (int(order.size()) - half) : 0.0f,
			n3 ? float(f3) / n3 : 0.0f, int(order.size()) - n3 ? float(r3) / (int(order.size()) - n3) : 0.0f);
	}
	// (waits still standing as the round ends, 20 s and more: they never came to anything - stuck too)
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		const LsDraceLife &L = s_lsLife[i];
		if (!p || p->m_iTeam != CT || !p->IsAlive() || !p->IsBot() || !L.waitNoted || L.realNoted || L.waitT < 20.0f || R.finisherIdx == i)
			continue;
		R.openWaits++;
		CONSOLE_ECHO("ls_drace: wait never ended \"%s\" (%s, %.0f s) at %.0f %.0f %.0f\n", STRING(p->pev->netname), L.waitWhy, L.waitT, L.last.x, L.last.y, L.last.z);
	}
	{
		char whys[256] = "";
		for (int k = 0; k < LsDraceRound::WHYS && R.whyName[k]; k++)
			Q_snprintf(whys + Q_strlen(whys), sizeof(whys) - Q_strlen(whys), "%s%s %d", whys[0] ? ", " : "", R.whyName[k], R.whyN[k]);
		float secs = R.waitSecs;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
			if (s_lsLife[i].waitNoted)
				secs += s_lsLife[i].waitT;
		CONSOLE_ECHO("ls_drace round %d waits: waiting %d (%s; %.0f s in all), stuck %d (real %d, waits never ended %d)\n", R.number, R.waits, whys[0] ? whys : "-", secs,
			R.realStuck + R.openWaits, R.realStuck, R.openWaits);
	}
	const char *end = R.finisher[0] ? "winbut" : (alive == 1 ? "survivor" : (alive == 0 ? "all-dead" : "time"));
	CONSOLE_ECHO("ls_drace round %d %s: end %s finisher \"%s\" bot %d at %.1f s; runners %d alive %d; good crates %d (bots min %d avg %.2f); death crate passes %d deaths %d; other deaths %d; by players %d; stuck %d; shots at death crates %d; sacrifices %d (%s); no crate: %s\n",
		R.number, STRING(gpGlobals->mapname), end, R.finisher, R.finisherBot ? 1 : 0, R.finishAt, R.runners, alive, R.picks, bots ? minPicks : 0,
		bots ? float(sumPicks) / float(bots) : 0.0f, R.passes, R.crateDeaths, R.otherDeaths, R.playerDeaths, R.stuck, R.shotCrates, R.sacrifices, why, none[0] ? none : "-");
}

void LsDraceStep()
{
	if (!LsDraceOn() || !CSGameRules())
		return;
	LsCratesRead();
	LsWinButtonsRead();
	float now = gpGlobals->time;
	LsDraceRound &R = s_lsRound;
	float rs = CSGameRules()->m_fRoundStartTime;
	// (the round start time is set twice a round - at the restart, then again as the freeze time ends: count the second only,
	// or every round showed up twice, the first with nobody running)
	if (rs != R.start && !CSGameRules()->IsFreezePeriod())
	{
		LsDraceSum("new round");
		int number = R.number + (R.start >= 0.0f && !R.runners ? 0 : 1);
		R = LsDraceRound();
		R.start = rs;
		R.number = number;
		for (int i = 1; i <= MAX_CLIENTS; i++)
		{
			// (every spawn starts the crate uses over in Deathrace_Crates, a round's respawn of one still alive too: only
			// a death and a new life did here, so runners that lived through rounds ran out of crates a few rounds in)
			for (int k = 0; k < LSC_KINDS; k++)
				s_lsLife[i].uses[k] = 0;
			s_lsLife[i].picks = 0;
			s_lsLife[i].crateDeaths = 0;
			s_lsLife[i].stuckNoted = false;
			s_lsLife[i].stillSince = now;
			s_lsLife[i].waitT = s_lsLife[i].freeT = 0.0f;
			s_lsLife[i].waitNoted = s_lsLife[i].realNoted = false;
			if (UTIL_PlayerByIndex(i))
				s_lsLife[i].waitFrom = UTIL_PlayerByIndex(i)->pev->origin;
			s_lsLife[i].close.clear();
		}
		std::fill(s_lsWinDown.begin(), s_lsWinDown.end(), 0);
	}
	if (CSGameRules()->m_bRoundTerminating && !R.summed)
		LsDraceSum("round over");
	if (CSGameRules()->IsFreezePeriod() || R.summed)
		return;

	// the finish: who pressed it
	for (size_t b = 0; b < s_lsWinButtons.size(); b++)
	{
		CBaseToggle *pBtn = static_cast<CBaseToggle *>((CBaseEntity *)s_lsWinButtons[b]);
		bool down = pBtn && pBtn->m_toggle_state != TS_AT_BOTTOM;
		if (down && !s_lsWinDown[b] && !R.finisher[0])
		{
			CBaseEntity *pWho = pBtn->m_hActivator;
			if (pWho && pWho->IsPlayer())
			{
				Q_strlcpy(R.finisher, STRING(pWho->pev->netname));
				R.finisherBot = static_cast<CBasePlayer *>(pWho)->IsBot();
				R.finisherIdx = pWho->entindex();
			}
			else
				Q_strlcpy(R.finisher, "?");
			R.finishAt = now - R.start;
		}
		s_lsWinDown[b] = down ? 1 : 0;
	}

	// what each runner stands still for on purpose (LsDrWaitWhy), and runners queued behind one that does: a body within 80 in
	// front of it (toward its path's next point) that is waiting - a queue at a wall, a lane, a gate is waiting too (80, not 56: on
	// toronto's start walkway the queue for the wall below stands a body and a half apart, and its back read as real stuck, P2)
	float dt = R.stepAt > 0.0f ? Q_min(0.5f, Q_max(0.0f, now - R.stepAt)) : 0.0f;
	R.stepAt = now;
	const char *wy[MAX_CLIENTS + 1] = {};
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && p->IsAlive() && p->m_iTeam == CT && p->IsBot())
			wy[i] = LsDrWaitWhy(static_cast<CCSBot *>(p));
	}
	for (int pass = 0; pass < 4; pass++)
	{
		bool more = false;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (wy[i] || !p || !p->IsAlive() || p->m_iTeam != CT || !p->IsBot())
				continue;
			CCSBot *b = static_cast<CCSBot *>(p);
			// (held at a drop's lip with runners waiting where it comes down - toronto's start walkway over the wall below: the drop
			// refused for the crowd and the death crates by it, the runner up top read as real stuck 2 s after each hold lapsed, P7)
			bool LsDrArmedDrop(int idx, Vector *land);
			Vector land;
			if (LsDrArmedDrop(i, &land))
			{
				for (int c = 1; c <= gpGlobals->maxClients && !wy[i]; c++)
				{
					CBasePlayer *o = UTIL_PlayerByIndex(c);
					if (c == i || !wy[c] || !o || !o->IsAlive())
						continue;
					if ((o->pev->origin - land).Make2D().IsLengthLessThan(120.0f) && Q_fabs(o->pev->origin.z - (land.z + HalfHumanHeight)) < 48.0f)
						wy[i] = "queue";
				}
				if (wy[i])
				{
					more = true;
					continue;
				}
			}
			if (!b->HasPath() || b->LsPathIndex() < 0 || b->LsPathIndex() >= b->LsPathLength())
				continue;
			Vector2D fwd = (b->GetPathPosition(b->LsPathIndex()) - p->pev->origin).Make2D();
			if (!fwd.IsLengthGreaterThan(1.0f))
				continue;
			fwd = fwd.Normalize();
			for (int c = 1; c <= gpGlobals->maxClients; c++)
			{
				CBasePlayer *o = UTIL_PlayerByIndex(c);
				if (c == i || !wy[c] || !o || !o->IsAlive())
					continue;
				Vector2D rel = (o->pev->origin - p->pev->origin).Make2D();
				float d = rel.Length();
				if (d < 1.0f || d > 80.0f || Q_fabs(o->pev->origin.z - p->pev->origin.z) > 48.0f || DotProduct(rel / d, fwd) < 0.3f)
					continue;
				wy[i] = "queue";
				more = true;
				break;
			}
		}
		if (!more)
			break;
	}

	// players: lives, godmode, near passes of death crates, standing still
	int runners = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		LsDraceLife &L = s_lsLife[i];
		bool alive = p && p->IsAlive() && p->m_iTeam == CT;
		if (alive)
			runners++;
		if (alive && !L.alive)
		{
			// (a new life: its crate uses start over, as Deathrace_Crates' do)
			for (int k = 0; k < LSC_KINDS; k++)
				L.uses[k] = 0;
			L.stillFrom = p->pev->origin;
			L.stillSince = now;
			L.waitFrom = p->pev->origin;
			L.waitT = L.freeT = 0.0f;
			L.waitNoted = L.realNoted = false;
			L.close.clear();
			s_lsGodSince[i] = 0.0f;
		}
		if (!alive && L.alive && p && p->m_iTeam == CT)
		{
			// how it died: a death crate that broke at it just now, a player, or the map
			edict_t *infl = p->pev->dmg_inflictor;
			bool byPlayer = infl && !FNullEnt(infl) && (infl->v.flags & FL_CLIENT) && infl != p->edict();
			int crate = -1;
			for (size_t k = 0; k < s_lsCrates.size(); k++)
			{
				const LsCrate &c = s_lsCrates[k];
				if (c.kind == LSC_DEATH && s_lsCrateWas[k] && !LsCrateAlive(c) && LsBoxDist2D(L.last, c.lo, c.hi) < 40.0f
					&& L.last.z + HalfHumanHeight + 8.0f > c.lo.z && L.last.z - HalfHumanHeight - 8.0f < c.hi.z)
					crate = int(k);
			}
			bool LsDrSacrificeActive(int idx);
			if (crate >= 0 && LsDrSacrificeActive(i))
			{
				// (walked into it on purpose, to open a wall nobody could: not an accident)
				R.sacrifices++;
				CONSOLE_ECHO("ls_drace: sacrifice \"%s\" at %.0f %.0f %.0f (crate #%d) %.1f s\n", STRING(p->pev->netname), L.last.x, L.last.y, L.last.z, crate, now - R.start);
			}
			else if (crate >= 0)
			{
				R.crateDeaths++;
				s_lsLife[i].crateDeaths++;
				CONSOLE_ECHO("ls_drace: death crate death \"%s\" at %.0f %.0f %.0f (crate #%d at %.0f %.0f %.0f) %.1f s, skill %.2f aggro %.2f\n", STRING(p->pev->netname), L.last.x, L.last.y, L.last.z,
					crate, s_lsCrates[crate].mid.x, s_lsCrates[crate].mid.y, s_lsCrates[crate].mid.z, now - R.start,
					p->IsBot() ? static_cast<CCSBot *>(p)->LsSkill() : -1.0f, p->IsBot() ? static_cast<CCSBot *>(p)->LsAggro() : -1.0f);
				if (p->IsBot())
					static_cast<CCSBot *>(p)->LsTraceNote(UTIL_VarArgs("drace: death crate death crate %d", crate));
			}
			else if (byPlayer)
				R.playerDeaths++;
			else
			{
				R.otherDeaths++;
				CONSOLE_ECHO("ls_drace: died \"%s\" at %.0f %.0f %.0f %.1f s\n", STRING(p->pev->netname), L.last.x, L.last.y, L.last.z, now - R.start);
			}
		}
		L.alive = alive;
		if (!alive)
			continue;
		L.last = p->pev->origin;
		if (p->pev->takedamage == DAMAGE_NO)
		{
			if (s_lsGodSince[i] <= 0.0f)
				s_lsGodSince[i] = now;
		}
		else
			s_lsGodSince[i] = 0.0f;
		// (within 64 units of a live death crate: a pass, counted once each time it comes near)
		std::vector<int> close;
		for (size_t k = 0; k < s_lsCrates.size(); k++)
		{
			const LsCrate &c = s_lsCrates[k];
			if (c.kind != LSC_DEATH || c.lo.z > L.last.z + HalfHumanHeight + 16.0f || c.hi.z < L.last.z - HalfHumanHeight - 16.0f)
				continue;
			if (LsBoxDist2D(L.last, c.lo, c.hi) - 16.0f < 64.0f && LsCrateAlive(c))
			{
				close.push_back(int(k));
				if (std::find(L.close.begin(), L.close.end(), int(k)) == L.close.end() && p->IsBot())
					R.passes++;
			}
		}
		L.close.swap(close);
		// (standing still 10 s, not on purpose and not in a fight: stuck - once till it moves on)
		bool movedOn = (L.last - L.stillFrom).Make2D().IsLengthGreaterThan(64.0f);
		if (movedOn || now - L.heldAt < 0.5f)
		{
			L.stillFrom = L.last;
			L.stillSince = now;
			L.stuckNoted = false;
		}
		else if (!L.stuckNoted && now - L.stillSince > 10.0f && p->IsBot() && !static_cast<CCSBot *>(p)->IsAttacking())
		{
			L.stuckNoted = true;
			R.stuck++;
			CONSOLE_ECHO("ls_drace: stuck \"%s\" at %.0f %.0f %.0f %.1f s\n", STRING(p->pev->netname), L.last.x, L.last.y, L.last.z, now - R.start);
			static_cast<CCSBot *>(p)->LsTraceNote("drace: stuck 10 s");
		}
		// (the split: a stand - not 64 off where it stopped - is seconds still on purpose and seconds still for no reason; 10 s
		// for no reason is real stuck, 10 s on purpose (and more than for no reason) a wait. Held moments don't start it over)
		if (p->IsBot())
		{
			if ((L.last - L.waitFrom).Make2D().IsLengthGreaterThan(64.0f))
			{
				if (L.waitNoted)
					R.waitSecs += L.waitT;
				L.waitT = L.freeT = 0.0f;
				L.waitNoted = L.realNoted = false;
				L.waitFrom = L.last;
			}
			if (wy[i])
			{
				L.waitT += dt;
				L.waitWhy = wy[i];
			}
			else if (!static_cast<CCSBot *>(p)->IsAttacking())
				L.freeT += dt;
			if (!L.realNoted && L.freeT > 10.0f)
			{
				L.realNoted = true;
				R.realStuck++;
				CONSOLE_ECHO("ls_drace: real stuck \"%s\" at %.0f %.0f %.0f %.1f s (waited %.0f s before, %s)\n", STRING(p->pev->netname), L.last.x, L.last.y, L.last.z,
					now - R.start, L.waitT, L.waitWhy[0] ? L.waitWhy : "-");
				static_cast<CCSBot *>(p)->LsTraceNote("drace: real stuck 10 s");
			}
			if (!L.waitNoted && !L.realNoted && L.waitT > 10.0f && L.waitT >= L.freeT)
			{
				L.waitNoted = true;
				R.waits++;
				LsDraceWaitTally(L.waitWhy);
				CONSOLE_ECHO("ls_drace: waiting \"%s\" (%s) at %.0f %.0f %.0f %.1f s\n", STRING(p->pev->netname), L.waitWhy, L.last.x, L.last.y, L.last.z, now - R.start);
			}
		}
	}
	R.runners = Q_max(R.runners, runners);

	// crates that broke this frame: the good ones go to whoever touched them
	for (size_t k = 0; k < s_lsCrates.size(); k++)
	{
		const LsCrate &c = s_lsCrates[k];
		bool alive = LsCrateAlive(c);
		if (s_lsCrateWas[k] && !alive && c.kind != LSC_DEATH && c.kind != LSC_OTHER)
		{
			int best = -1;
			float bestD = 48.0f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || !p->IsAlive() || p->m_iTeam != CT)
					continue;
				float d = LsBoxDist2D(p->pev->origin, c.lo, c.hi) - 16.0f;
				if (d < bestD && p->pev->origin.z + HalfHumanHeight + 4.0f > c.lo.z && p->pev->origin.z - HalfHumanHeight - 4.0f < c.hi.z)
				{
					bestD = d;
					best = i;
				}
			}
			if (best > 0)
			{
				LsDraceLife &L = s_lsLife[best];
				L.uses[c.kind]++;
				if (LsCrateGood(c.kind) && L.uses[c.kind] <= s_lsCrateMax[c.kind])
				{
					L.picks++;
					CBasePlayer *p = UTIL_PlayerByIndex(best);
					if (p && p->IsBot())
					{
						R.picks++;
						static_cast<CCSBot *>(p)->LsTraceNote(UTIL_VarArgs("drace: got %s", s_lsCrateName[c.kind]));
					}
				}
			}
		}
		s_lsCrateWas[k] = alive ? 1 : 0;
	}
}

// ---- fights: crate weapons ----------------------------------------------------------------------

static CBasePlayerWeapon *LsDraceGun(CBasePlayer *p, int id)
{
	for (CBasePlayerItem *item : p->m_rgpPlayerItems)
		for (; item; item = item->m_pNext)
			if (item->m_iId == id)
				return static_cast<CBasePlayerWeapon *>(item);
	return nullptr;
}

// A gun with a bullet in it (a crate's uzi, a pistol someone dropped): its id, 0 none
int LsDraceGunReady(CBasePlayer *p)
{
	for (int slot = PRIMARY_WEAPON_SLOT; slot <= PISTOL_SLOT; slot++)
		for (CBasePlayerItem *item = p->m_rgpPlayerItems[slot]; item; item = item->m_pNext)
		{
			CBasePlayerWeapon *w = static_cast<CBasePlayerWeapon *>(item);
			int ammo = w->m_iPrimaryAmmoType >= 0 ? p->m_rgAmmo[w->m_iPrimaryAmmoType] : 0;
			if (w->m_iClip > 0 || ammo > 0)
				return w->m_iId;
		}
	return 0;
}

struct LsDraceFighter
{
	float nextAt = 0.0f;
	int target = 0;
	float until = 0.0f;
	int weapon = 0;
	float threwAt = -99.0f;
};
static LsDraceFighter s_lsFight[MAX_CLIENTS + 1];

// Crate weapons at runners ahead or near, while running (cs_bot_ls_deathrun.cpp calls it each think).
// behind: how far it is behind the leader (units of course). True while it's aiming or throwing
bool CCSBot::LsDraceFight(float behind, float myToEnd, float (*toEndOf)(CBasePlayer *))
{
	int idx = entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	LsDraceFighter &F = s_lsFight[idx];
	float now = gpGlobals->time;
	// (2.0.1: a crate grenade on its way out - planned for where the runner will be when it goes off)
	bool lsNew = LsRaceNew(this);
	if (lsNew && LsRacerThrowTick())
		return true;
	if (m_isWaitingToTossGrenade)
		return true;
	bool he = HasNamedPlayerItem("weapon_hegrenade"), frost = HasNamedPlayerItem("weapon_flashbang");
	int gun = LsDraceGunReady(this);
	if (!he && !frost && !gun)
	{
		F.target = 0;
		return false;
	}
	CBasePlayer *pT = F.target ? UTIL_PlayerByIndex(F.target) : nullptr;
	if (pT && (!pT->IsAlive() || now > F.until || !IsVisible(pT)))
	{
		F.target = 0;
		pT = nullptr;
		F.nextAt = now + RANDOM_FLOAT(0.6f, 1.6f);
	}
	if (!pT)
	{
		if (now < F.nextAt)
			return false;
		F.nextAt = now + RANDOM_FLOAT(0.3f, 0.7f);
		// (who: a runner ahead in reach, or one right here; the far behind take anyone in reach)
		float aggro = LsAggro(), skill = LsSkill();
		float best = 1e9f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT || p->pev->takedamage == DAMAGE_NO)
				continue;
			float d = (p->pev->origin - pev->origin).Length();
			float reach = gun ? 650.0f : 900.0f;
			if (d > reach || (!gun && d < 260.0f))
				continue;
			float theirs = toEndOf(p);
			bool ahead = theirs >= 0.0f && myToEnd >= 0.0f && theirs < myToEnd - 40.0f;
			if (!ahead && d > 300.0f && behind < 1500.0f)
				continue;
			if (!IsVisible(p))
				continue;
			// (the leader's worth most; then the nearest)
			float score = d - (theirs >= 0.0f ? 0.3f * (myToEnd - theirs) : 0.0f);
			if (score < best)
			{
				best = score;
				pT = p;
			}
		}
		if (!pT)
			return false;
		// (by personality: the aggressive use them, the focused keep running; the less skilled now and then)
		float chance = 0.25f + 0.6f * aggro * LsTrait(0x4d01) + (behind > 1500.0f ? 0.3f : 0.0f);
		if (RANDOM_FLOAT(0.0f, 1.0f) > chance)
		{
			F.nextAt = now + RANDOM_FLOAT(1.5f, 3.5f);
			return false;
		}
		// (the less skilled lose interest sooner)
		F.target = pT->entindex();
		F.until = now + RANDOM_FLOAT(1.0f, 1.5f) + 1.5f * skill;
		// (the weapon: the uzi near, a grenade at range or at a few together; frost at the leader)
		float d = (pT->pev->origin - pev->origin).Length();
		if (gun && (d < 500.0f || (!he && !frost)))
			F.weapon = gun;
		else if (he && d > 260.0f && now - F.threwAt > 4.0f)
			F.weapon = WEAPON_HEGRENADE;
		else if (frost && d > 260.0f && now - F.threwAt > 4.0f)
			F.weapon = WEAPON_FLASHBANG;
		else if (gun)
			F.weapon = gun;
		else
		{
			F.target = 0;
			return false;
		}
		LsTraceNote(UTIL_VarArgs("drace: fights %s with %d", STRING(pT->pev->netname), F.weapon));
	}
	Vector at = pT->pev->origin + Vector(0, 0, 6.0f);
	if (F.weapon == WEAPON_HEGRENADE || F.weapon == WEAPON_FLASHBANG)
	{
		// (lead the runner a little; not into a death crate's reach - an HE that breaks one with a
		// knife in hand gives its thrower the crate)
		Vector lead = pT->pev->origin + pT->pev->velocity * (lsNew ? 1.6f : 0.7f);
		if (F.weapon == WEAPON_HEGRENADE && LsDraceNearDeath(lead - Vector(0, 0, HalfHumanHeight), 300.0f))
		{
			F.target = 0;
			return false;
		}
		const char *cls = F.weapon == WEAPON_HEGRENADE ? "weapon_hegrenade" : "weapon_flashbang";
		CBasePlayerWeapon *pNade = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
		if (!lsNew && (!pNade || pNade->m_iId != F.weapon))
		{
			SelectItem(cls);
			SetLookAt("Loner-Strike: drace aim", &at, PRIORITY_HIGH, 0.4f);
			return false;
		}
		if (lsNew)
		{
			// (the throw that lands where they'll be when it goes off, with its own running speed in it: or none yet -
			// the old one looked straight at a point 0.7 s ahead of them and the arc fell where it fell)
			float skill = LsSkill();
			float radius = F.weapon == WEAPON_HEGRENADE ? 330.0f : 230.0f;
			if (!LsRacerThrowStart(F.weapon, pT, radius * (0.45f + 0.25f * (1.0f - skill))))
			{
				if (now - F.until > -0.5f)
					F.target = 0;
				return false;
			}
		}
		else
			ThrowGrenade(&lead);
		F.threwAt = now;
		F.target = 0;
		F.nextAt = now + RANDOM_FLOAT(2.0f, 4.0f);
		s_lsFightNades[idx]++;
		LsWhy("drace: throws a crate grenade");
		return true;
	}
	CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(m_pActiveItem);
	if (!pGun || pGun->m_iId != F.weapon)
	{
		CBasePlayerWeapon *w = LsDraceGun(this, F.weapon);
		if (!w)
		{
			F.target = 0;
			return false;
		}
		SelectItem(STRING(w->pev->classname));
		SetLookAt("Loner-Strike: drace aim", &at, PRIORITY_HIGH, 0.4f);
		return false;
	}
	// (2.0.1: at their middle where they'll be a moment on, and the trigger only when the sight's on them at this range -
	// 10 degrees off at 600 is 100 units wide of a runner)
	float fireDot = 0.985f;
	if (lsNew)
	{
		at = pT->pev->origin + pT->pev->velocity * 0.06f + Vector(0, 0, 4.0f);
		float d = Q_max(1.0f, float((at - EyePosition()).Length()));
		float tol = Q_max(1.5f, float(atanf(14.0f / d) * (180.0f / M_PI)) + 2.5f * (1.0f - LsSkill()));
		fireDot = cosf(tol * float(M_PI / 180.0));
	}
	SetLookAt("Loner-Strike: drace aim", &at, PRIORITY_HIGH, 0.4f, false, lsNew ? 1.5f : 4.0f);
	UTIL_MakeVectors(pev->v_angle + pev->punchangle);
	Vector to = (at - (pev->origin + pev->view_ofs)).Normalize();
	if (DotProduct(to, gpGlobals->v_forward) > fireDot)
	{
		PrimaryAttack();
		s_lsFightShots[idx]++;
		LsWhy("drace: shoots a runner");
	}
	if (pGun->m_iClip <= 0 && !LsDraceGunReady(this))
	{
		F.target = 0;
		EquipKnife();
	}
	return true;
}

// ---- ls_drace -----------------------------------------------------------------------------------

int LsDraceCrateKinds(int kind, int *alive)
{
	LsCratesRead();
	int n = 0, a = 0;
	for (const LsCrate &c : s_lsCrates)
		if (c.kind == kind)
		{
			n++;
			a += LsCrateAlive(c) ? 1 : 0;
		}
	*alive = a;
	return n;
}

const char *LsDraceKindName(int kind)
{
	return (kind >= 0 && kind < LSC_KINDS) ? s_lsCrateName[kind] : "?";
}

void LsDraceCratesLine()
{
	LsCratesRead();
	char line[1024] = "";
	for (int k = 0; k < LSC_KINDS; k++)
	{
		int alive, n = LsDraceCrateKinds(k, &alive);
		if (!n)
			continue;
		char one[64];
		Q_snprintf(one, sizeof(one), " %s %d/%d", s_lsCrateName[k], alive, n);
		Q_strlcat(line, one);
	}
	CONSOLE_ECHO("  crates (alive/all):%s\n", line[0] ? line : " none");
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || p->m_iTeam != CT)
			continue;
		const LsDraceLife &L = s_lsLife[i];
		CONSOLE_ECHO("  runner %s: %d good crates this round, godmode %.1f s left, gun %d\n", STRING(p->pev->netname), L.picks, LsDraceGodLeft(p), LsDraceGunReady(p));
	}
}
