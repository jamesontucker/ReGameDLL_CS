/*
*
*   Loner-Strike additions to the CZ bots: custom weapons (Weapon Studio, gm_customweapons;
*   docs/WEAPONS.md in the app). A custom weapon is a stock weapon (its base) the plugin dresses
*   up with its own damage, pace, spread, fire mode and projectiles; its entity carries
*   pev->impulse = LSW_IMPULSE + its number. The plugin tells the brain each weapon's numbers at
*   map start, so a bot holding one fights with it for what it is, not as its base:
*
*     - its kind (pistol, smg, shotgun, rifle, sniper, mg) stands in for the base's in every
*       IsUsing* check (how close it fights, where it aims, whether it scopes and stands still);
*     - semi, pump and bolt are tapped at the weapon's pace, a burst lets go after the burst;
*     - a projectile is led by the time it takes to get there, an explosive one aimed at the feet;
*     - it buys one (lsw_botbuy, the plugin's buy rules) when the mode offers it to its side and
*       it's worth the money to that bot.
*
*   With no weapon defined nothing here does anything: the brain plays exactly as before.
*
*   ls_weapon clear
*   ls_weapon def <n> <base> class=<c> dmg=<d> pellets=<n> rate=<s> spread=<deg> range=<u>
*             rmod=<keep/500u> clip=<n> reload=<s> proj=<speed|0> mode=<semi|auto|burst|pump|bolt>
*             cost=<$> team=<0|1|2> fx=<none|tracer|explode|fire|freeze> fxr=<radius>
*             role=<gun|utility|movement> kind=<weapon|item>
*
*   A utility or movement weapon (a translocator, a grappling hook, a mine layer) is never taken
*   out to fight nor bought; an item is never bought here (the plugin hands bots their items).
*   ls_weapon offer <n> <0|1>        offered to buy in this mode (to its team)
*   ls_weapon status
*
*   bot_ls_custom_weapons 1          0: bots treat custom weapons as their base and never buy one
*
*/

#include "precompiled.h"

cvar_t cv_ls_weapon_ver = { "ls_weapon_ver", "1", 0, 1.0f, nullptr };	// gm_customweapons looks for this
cvar_t cv_bot_ls_custom_weapons = { "bot_ls_custom_weapons", "1", FCVAR_SERVER, 1.0f, nullptr };

static LsCustomWeapon s_lsw[LSW_MAX];
static int s_lswCount = 0;

static const char *const LSW_CLASSES[] = { "pistol", "smg", "shotgun", "rifle", "sniper", "mg" };
static const char *const LSW_MODES[] = { "semi", "auto", "burst", "pump", "bolt" };
static const char *const LSW_FX[] = { "none", "tracer", "explode", "fire", "freeze" };
static const char *const LSW_ROLES[] = { "gun", "utility", "movement" };
static const char *const LSW_KINDS[] = { "weapon", "item" };

// A custom weapon that isn't for fighting (role utility or movement): the bot keeps it holstered.
bool LsCustomNotAGun(const CBasePlayerItem *pItem)
{
	const LsCustomWeapon *c = LsCustomWeaponOf(pItem);
	return c && c->role != 0 && cv_bot_ls_custom_weapons.value > 0.0f;
}

static int LswWord(const char *v, const char *const *words, int n, int keep)
{
	for (int i = 0; i < n; i++)
		if (!Q_stricmp(v, words[i]))
			return i;
	return keep;
}

// A stock weapon's kind, as the classes above number them.
static int LswClassOfId(int id)
{
	switch (id)
	{
	case WEAPON_AWP: case WEAPON_SCOUT: case WEAPON_G3SG1: case WEAPON_SG550: return 4;
	case WEAPON_M3: case WEAPON_XM1014: return 2;
	case WEAPON_MP5N: case WEAPON_P90: case WEAPON_UMP45: case WEAPON_MAC10: case WEAPON_TMP: return 1;
	case WEAPON_M249: return 5;
	case WEAPON_DEAGLE: case WEAPON_USP: case WEAPON_GLOCK18: case WEAPON_P228: case WEAPON_FIVESEVEN: case WEAPON_ELITE: return 0;
	default: return 3;
	}
}

void LsWeaponsRegister()
{
	CVAR_REGISTER(&cv_ls_weapon_ver);
	CVAR_REGISTER(&cv_bot_ls_custom_weapons);
}

void LsWeaponsReset()
{
	Q_memset(s_lsw, 0, sizeof(s_lsw));
	s_lswCount = 0;
}

const LsCustomWeapon *LsCustomWeaponOf(const CBasePlayerItem *pItem)
{
	if (!pItem || !s_lswCount || cv_bot_ls_custom_weapons.value <= 0.0f)
		return nullptr;
	int w = pItem->pev->impulse - LSW_IMPULSE;
	if (w < 0 || w >= LSW_MAX || !s_lsw[w].used)
		return nullptr;
	return &s_lsw[w];
}

const LsCustomWeapon *LsHeldCustomWeapon(const CBasePlayer *pPlayer)
{
	if (!pPlayer || !s_lswCount)
		return nullptr;
	return LsCustomWeaponOf(pPlayer->m_pActiveItem);
}

const LsCustomWeapon *LsCustomWeaponAt(int i)
{
	return (i >= 0 && i < LSW_MAX && s_lsw[i].used) ? &s_lsw[i] : nullptr;
}

// Damage a second at a range (one bullet a pellet; a cone loses pellets past the point it
// opens wider than a body), what a bot weighs a weapon by.
float LsCustomWeaponDps(const LsCustomWeapon *c, float range)
{
	if (!c)
		return 0.0f;
	float pellets = float(c->pellets);
	if (c->spread > 0.0f && range > 0.0f)
	{
		// the share of a cone's pellets that land on a 32-wide body at this range
		float coneHalf = range * Q_tan(c->spread * float(M_PI) / 180.0f);
		// (a blast needs no more than to land near)
		float body = 16.0f + (c->fx == LSW_FX_EXPLODE ? 0.5f * c->fxr : 0.0f);
		float hit = coneHalf > body ? body / coneHalf : 1.0f;
		pellets *= Q_max(hit, 0.08f);
	}
	if (range > c->range)
		return 0.0f;
	float dmg = c->dmg * Q_pow(c->rmod, range / 500.0f) * pellets;
	return dmg / Q_max(c->rate, 0.03f);
}

// How quickly it can kill someone at a range: 1 / (the shots 100 health takes, at its pace). Damage
// a second alone has nothing good to say of a rocket that kills in one hit and reloads slowly.
static float LsCustomWeaponKillRate(const LsCustomWeapon *c, float range)
{
	float perShot = LsCustomWeaponDps(c, range) * Q_max(c->rate, 0.03f);
	if (perShot < 1.0f)
		return 0.0f;
	// (half a shot's wait for getting the first one off)
	float shots = float(int(99.0f / perShot)) + 0.5f;
	return 1.0f / Q_max(shots * Q_max(c->rate, 0.03f), 0.02f);
}

void LsWeaponCommand()
{
	const char *what = CMD_ARGV(1);
	if (FStrEq(what, "clear"))
	{
		LsWeaponsReset();
		return;
	}
	if (FStrEq(what, "status"))
	{
		CONSOLE_ECHO("ls_weapon: %d custom weapons\n", s_lswCount);
		for (int i = 0; i < LSW_MAX; i++)
		{
			const LsCustomWeapon &c = s_lsw[i];
			if (c.used)
				CONSOLE_ECHO("  %d %s %s %s dmg %.0f x%d rate %.3f spread %.1f proj %.0f $%d team %d %s %s %s\n", i, c.base, LSW_CLASSES[c.cls], LSW_MODES[c.mode], c.dmg, c.pellets, c.rate, c.spread, c.proj, c.cost, c.team, c.offered ? "offered" : "-", LSW_ROLES[c.role], LSW_KINDS[c.kind]);
		}
		return;
	}
	int n = Q_atoi(CMD_ARGV(2));
	if (n < 0 || n >= LSW_MAX)
		return;
	if (FStrEq(what, "offer"))
	{
		s_lsw[n].offered = Q_atoi(CMD_ARGV(3)) != 0;
		return;
	}
	if (!FStrEq(what, "def"))
		return;
	LsCustomWeapon c;
	Q_memset(&c, 0, sizeof(c));
	Q_strlcpy(c.base, CMD_ARGV(3));
	c.baseId = AliasToWeaponID(c.base);
	c.cls = 3;
	c.dmg = 30.0f;
	c.pellets = 1;
	c.rate = 0.1f;
	c.range = 8192.0f;
	c.rmod = 0.97f;
	c.clip = 30;
	c.reload = 2.5f;
	c.mode = 1;
	c.cost = 2500;
	for (int a = 4; a < CMD_ARGC(); a++)
	{
		char key[32];
		const char *arg = CMD_ARGV(a);
		const char *eq = Q_strchr(arg, '=');
		if (!eq || eq - arg >= int(sizeof(key)))
			continue;
		Q_strncpy(key, arg, eq - arg);
		key[eq - arg] = '\0';
		const char *v = eq + 1;
		if (FStrEq(key, "class"))
			c.cls = LswWord(v, LSW_CLASSES, ARRAYSIZE(LSW_CLASSES), c.cls);
		else if (FStrEq(key, "mode"))
			c.mode = LswWord(v, LSW_MODES, ARRAYSIZE(LSW_MODES), c.mode);
		else if (FStrEq(key, "fx"))
			c.fx = LswWord(v, LSW_FX, ARRAYSIZE(LSW_FX), c.fx);
		else if (FStrEq(key, "dmg"))
			c.dmg = clamp(float(Q_atof(v)), 0.0f, 1000.0f);
		else if (FStrEq(key, "pellets"))
			c.pellets = clamp(Q_atoi(v), 1, 20);
		else if (FStrEq(key, "rate"))
			c.rate = clamp(float(Q_atof(v)), 0.03f, 5.0f);
		else if (FStrEq(key, "spread"))
			c.spread = clamp(float(Q_atof(v)), 0.0f, 45.0f);
		else if (FStrEq(key, "range"))
			c.range = clamp(float(Q_atof(v)), 64.0f, 8192.0f);
		else if (FStrEq(key, "rmod"))
			c.rmod = clamp(float(Q_atof(v)), 0.5f, 1.0f);
		else if (FStrEq(key, "clip"))
			c.clip = clamp(Q_atoi(v), 1, 250);
		else if (FStrEq(key, "reload"))
			c.reload = clamp(float(Q_atof(v)), 0.2f, 10.0f);
		else if (FStrEq(key, "proj"))
			c.proj = clamp(float(Q_atof(v)), 0.0f, 6000.0f);
		else if (FStrEq(key, "cost"))
			c.cost = clamp(Q_atoi(v), 0, 16000);
		else if (FStrEq(key, "team"))
			c.team = clamp(Q_atoi(v), 0, 2);
		else if (FStrEq(key, "fxr"))
			c.fxr = clamp(float(Q_atof(v)), 0.0f, 1000.0f);
		else if (FStrEq(key, "role"))
			c.role = LswWord(v, LSW_ROLES, ARRAYSIZE(LSW_ROLES), c.role);
		else if (FStrEq(key, "kind"))
			c.kind = LswWord(v, LSW_KINDS, ARRAYSIZE(LSW_KINDS), c.kind);
	}
	c.used = true;
	bool had = s_lsw[n].used;
	c.offered = s_lsw[n].offered;
	s_lsw[n] = c;
	if (!had)
		s_lswCount++;
}

// ---- in a bot's hands -------------------------------------------------------------------------

const LsCustomWeapon *CCSBot::LsHeldCustom() const
{
	return LsHeldCustomWeapon(this);
}

// The pace a bot taps a custom semi, pump or bolt weapon at, and lets go after a burst
// (FireWeaponAtEnemy: seconds from now till the next pull). < 0: the stock cadence.
float CCSBot::LsCustomFireDelay(float rangeToEnemy) const
{
	const LsCustomWeapon *c = LsHeldCustom();
	if (!c)
		return -1.0f;
	switch (c->mode)
	{
	case LSW_MODE_SEMI:
		// a good player taps at the weapon's pace up close, a little slower far off
		return c->rate * (rangeToEnemy > 900.0f ? RANDOM_FLOAT(1.15f, 1.6f) : RANDOM_FLOAT(1.0f, 1.25f + 0.5f * (1.0f - LsSkill())));
	case LSW_MODE_PUMP:
	case LSW_MODE_BOLT:
		return c->rate + RANDOM_FLOAT(0.02f, 0.15f + 0.25f * (1.0f - LsSkill()));
	case LSW_MODE_BURST:
		// the trigger comes up after each burst (the plugin finishes it by itself)
		return c->rate * 3.0f + RANDOM_FLOAT(0.1f, 0.35f);
	default:
		break;
	}
	// automatic: a very accurate one is sprayed further out, a wide one only up close
	if (c->spread <= 0.6f && rangeToEnemy < 1400.0f)
		return 0.0f;
	if (c->spread >= 3.0f && rangeToEnemy > 600.0f)
		return RANDOM_FLOAT(0.25f, 0.5f);
	return -1.0f;
}

// Where to put the crosshair for a custom projectile: ahead of a moving target by the flight
// time (a newer player leads less), at the feet for an explosive one.
void CCSBot::LsCustomAim(Vector &aim) const
{
	const LsCustomWeapon *c = LsHeldCustom();
	if (!c || !m_enemy.IsValid())
		return;
	CBaseEntity *pEnemy = m_enemy;
	if (c->proj > 0.0f)
	{
		float t = (pEnemy->pev->origin - pev->origin).Length() / c->proj;
		float lead = 0.35f + 0.65f * LsSkill();
		Vector vel = pEnemy->pev->velocity;
		vel.z = 0.0f;
		aim = aim + vel * (t * lead);
	}
	if (c->fx == LSW_FX_EXPLODE && c->fxr >= 32.0f)
	{
		// (never with the blast on itself: then the body, and it backs off)
		float range = (pEnemy->pev->origin - pev->origin).Length();
		if (range > c->fxr + 48.0f)
			aim.z = pEnemy->pev->absmin.z + 4.0f;
	}
}

// Too close for its own explosive: it holds fire.
bool CCSBot::LsCustomTooClose(float rangeToEnemy) const
{
	const LsCustomWeapon *c = LsHeldCustom();
	return c && c->fx == LSW_FX_EXPLODE && c->fxr >= 32.0f && rangeToEnemy < c->fxr + 24.0f;
}

// ---- buying -------------------------------------------------------------------------------------

// A custom primary (or pistol) for this round, if one the mode offers to its side is worth the
// money to this bot: weighed by damage a second at the range its kind of player fights at,
// against its favorite weapon's kind and the money it keeps for armor. Sends the plugin the buy
// (lsw_botbuy: the buy zone, buy time and money rules are the plugin's). True when it asked.
bool CCSBot::LsBuyCustomWeapon()
{
	if (!s_lswCount || cv_bot_ls_custom_weapons.value <= 0.0f)
		return false;
	// already holds one to fight with: keeps it
	for (int slot = PRIMARY_WEAPON_SLOT; slot <= PISTOL_SLOT; slot++)
		if (LsCustomWeaponOf(m_rgpPlayerItems[slot]) && !LsCustomNotAGun(m_rgpPlayerItems[slot]))
			return false;
	// its favorite's kind, and the range it fights at with it
	int fav = GetProfile()->GetWeaponPreferenceCount() ? GetProfile()->GetWeaponPreference(0) : WEAPON_AK47;
	int favCls = LswClassOfId(fav);
	float range = favCls == 4 ? 1600.0f : favCls == 2 ? 350.0f : favCls == 1 ? 600.0f : 900.0f;
	// the stock weapon of its favorite kind, weighed the same way (damage, pace, spread)
	LsCustomWeapon stock;
	Q_memset(&stock, 0, sizeof(stock));
	stock.range = 8192.0f;
	stock.pellets = 1;
	switch (favCls)
	{
	case 0: stock.dmg = 34.0f; stock.rate = 0.25f; stock.spread = 1.2f; stock.rmod = 0.8f; break;
	case 1: stock.dmg = 26.0f; stock.rate = 0.075f; stock.spread = 1.6f; stock.rmod = 0.84f; break;
	case 2: stock.dmg = 20.0f; stock.pellets = 9; stock.rate = 0.875f; stock.spread = 3.0f; stock.rmod = 0.7f; break;
	case 4: stock.dmg = 115.0f; stock.rate = 1.45f; stock.spread = 0.0f; stock.rmod = 0.99f; break;
	case 5: stock.dmg = 32.0f; stock.rate = 0.1f; stock.spread = 2.0f; stock.rmod = 0.97f; break;
	default: stock.dmg = 36.0f; stock.rate = 0.0955f; stock.spread = 1.0f; stock.rmod = 0.98f; break;
	}
	const float stockDps = Q_max(LsCustomWeaponDps(&stock, range), 1.0f);
	const float stockKill = Q_max(LsCustomWeaponKillRate(&stock, range), 0.1f);
	int money = m_iAccount;
	int keep = LsSkill() > 0.5f ? 1000 : 650;	// armor and a grenade
	int best = -1;
	float bestScore = 0.0f;
	for (int i = 0; i < LSW_MAX; i++)
	{
		const LsCustomWeapon &c = s_lsw[i];
		if (!c.used || !c.offered || (c.team && c.team != m_iTeam) || c.role != 0 || c.kind != 0)
			continue;
		if (c.cost > money || (c.cls != 0 && money - c.cost < keep && c.cost > 0))
			continue;
		float dps = LsCustomWeaponDps(&c, range);
		// (the better of the two: a steady stream, or a quick kill)
		float score = Q_max(dps / stockDps, LsCustomWeaponKillRate(&c, range) / stockKill);
		if (c.cls == favCls)
			score *= 1.35f;
		else if (c.cls == 4 || favCls == 4)
			score *= 0.5f;	// snipers keep to snipers
		if (c.cls == 0)
			score *= 0.45f;	// a pistol: only when it's really good
		if (c.proj > 0.0f && c.proj < 1500.0f)
			score *= 0.7f + 0.3f * LsSkill();	// a slow projectile wants a good player
		// a little taste of its own, so not everyone buys the same
		score *= RANDOM_FLOAT(0.8f, 1.2f);
		if (score > bestScore)
		{
			bestScore = score;
			best = i;
		}
	}
	// worth it: about as good as its own favorite or better
	if (best < 0 || bestScore < 0.85f)
		return false;
	SERVER_COMMAND(UTIL_VarArgs("lsw_botbuy %d %d\n", entindex(), best));
	return true;
}
