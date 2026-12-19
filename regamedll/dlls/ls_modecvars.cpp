/*
*
*   Loner-Strike: mode rules for everyone, bots and players alike (the game DLL is the one place they
*   hold in Play's listen servers, where ReAPI can't run, and on dedicated servers). gamemodes.sma sets
*   them from a mode's settings after each config pass; base.cfg puts them back. At their defaults
*   the game plays exactly as stock.
*
*   - mp_ls_buy_armor (1): 0 and no armor can be bought (the vest, the vest and helmet: the menu, the
*     commands, autobuy, rebuy, bots - all through HasRestrictItem). Classic Zombie Escape: humans
*     without armor, one claw infects;
*   - mp_ls_he_carry (1), mp_ls_flash_carry (2), mp_ls_smoke_carry (1): how many of each grenade
*     a player carries, 1..10, read live (Last Stand: 3 / 2 / 1). Buying, picking up and giving all
*     go by MaxAmmoCarry and each grenade's iMaxAmmo1 (both read the cvars); the global weapon info
*     follows, and a change mid-map is sent to the players already in (WeaponList), so their HUD and
*     throwing go by the new count.
*
*   ls_modecvars: what's in force, and a check that the weapon info matches (prints "ls_modecvars ok"
*   or "ls_modecvars MISMATCH"); ls_modecvars cmd <name|#userid> <command> [args]: a bot runs a client
*   command (the buy tests); ls_modecvars give / item: GiveAmmo / GiveNamedItem to a player;
*   ls_modecvars who: each player's money, armor and grenades.
*
*/

#include "precompiled.h"

extern bool g_bClientPrintEnable;	// (client.cpp)

cvar_t ls_buy_armor = { "mp_ls_buy_armor", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t ls_he_carry = { "mp_ls_he_carry", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t ls_flash_carry = { "mp_ls_flash_carry", "2", FCVAR_SERVER, 2.0f, nullptr };
cvar_t ls_smoke_carry = { "mp_ls_smoke_carry", "1", FCVAR_SERVER, 1.0f, nullptr };

struct LsCarry
{
	WeaponIdType id;
	const char *ammo;
	cvar_t *cvar;
	int stock;
	int applied;	// what the weapon info holds (and the players already in were told)
	int signon;		// what this map's signon WeaponList told everyone who connects
};

static LsCarry s_carry[] =
{
	{ WEAPON_HEGRENADE,    "HEGrenade",    &ls_he_carry,    MAX_AMMO_HEGRENADE,    MAX_AMMO_HEGRENADE,    MAX_AMMO_HEGRENADE },
	{ WEAPON_FLASHBANG,    "Flashbang",    &ls_flash_carry, MAX_AMMO_FLASHBANG,    MAX_AMMO_FLASHBANG,    MAX_AMMO_FLASHBANG },
	{ WEAPON_SMOKEGRENADE, "SmokeGrenade", &ls_smoke_carry, MAX_AMMO_SMOKEGRENADE, MAX_AMMO_SMOKEGRENADE, MAX_AMMO_SMOKEGRENADE },
};

static int LsCarryValue(const LsCarry &c)
{
	return clamp(int(c.cvar->value), 1, 10);
}

bool LsArmorBuyable()
{
	return ls_buy_armor.value != 0.0f;
}

// The carry limit for a grenade (by weapon id or ammo name); -1 for anything else
int LsNadeCarry(WeaponIdType id)
{
	for (const LsCarry &c : s_carry)
	{
		if (c.id == id)
			return LsCarryValue(c);
	}
	return -1;
}

int LsNadeCarry(const char *ammo)
{
	if (!ammo)
		return -1;
	for (const LsCarry &c : s_carry)
	{
		if (!Q_stricmp(ammo, c.ammo))
			return LsCarryValue(c);
	}
	return -1;
}

// The same, only where it isn't the stock count (-1 otherwise): what MaxAmmoCarry and iMaxAmmo1 put
// in place of the weapon info, so at the defaults they read exactly what they always did
int LsNadeCarryOverride(WeaponIdType id)
{
	for (const LsCarry &c : s_carry)
	{
		if (c.id == id)
			return LsCarryValue(c) != c.stock ? LsCarryValue(c) : -1;
	}
	return -1;
}

int LsNadeCarryOverride(const char *ammo)
{
	if (!ammo)
		return -1;
	for (const LsCarry &c : s_carry)
	{
		if (!Q_stricmp(ammo, c.ammo))
			return LsCarryValue(c) != c.stock ? LsCarryValue(c) : -1;
	}
	return -1;
}

// The stock count of a grenade (what the game had without these cvars); -1 for anything else
int LsNadeCarryStock(WeaponIdType id)
{
	for (const LsCarry &c : s_carry)
	{
		if (c.id == id)
			return c.stock;
	}
	return -1;
}

static void LsSendWeaponList(entvars_t *pev, const ItemInfo &info)
{
	int iFlags = info.iFlags;
#ifdef PLAY_GAMEDLL
	iFlags &= ~ITEM_FLAG_CUSTOM;
#endif
	MESSAGE_BEGIN(MSG_ONE, gmsgWeaponList, nullptr, pev);
		WRITE_STRING(info.pszName ? info.pszName : "Empty");
		WRITE_BYTE(CBasePlayer::GetAmmoIndex(info.pszAmmo1));
		WRITE_BYTE(info.iMaxAmmo1);
		WRITE_BYTE(CBasePlayer::GetAmmoIndex(info.pszAmmo2));
		WRITE_BYTE(info.iMaxAmmo2);
		WRITE_BYTE(info.iSlot);
		WRITE_BYTE(info.iPosition);
		WRITE_BYTE(info.iId);
		WRITE_BYTE(iFlags);
	MESSAGE_END();
}

static bool LsHudPlayer(CBasePlayer *pPlayer)
{
	return pPlayer && !pPlayer->IsBot() && !(pPlayer->pev->flags & FL_FAKECLIENT) && !FNullEnt(pPlayer->edict());
}

// WriteSigonMessages, before the signon WeaponList: the weapon info as the cvars say (the precache
// just put the stock counts back; at a stock count it's left as it is)
void LsModeCarrySignon()
{
	for (LsCarry &c : s_carry)
	{
		ItemInfo &info = CBasePlayerItem::m_ItemInfoArray[c.id];
		c.applied = LsCarryValue(c);
		if (info.iId && c.applied != c.stock)
			info.iMaxAmmo1 = c.applied;
		c.signon = info.iId ? info.iMaxAmmo1 : c.applied;
	}
}

// Every frame: a cvar that changed goes into the weapon info and to every player already in
void LsModeCvarsFrame()
{
	for (LsCarry &c : s_carry)
	{
		ItemInfo &info = CBasePlayerItem::m_ItemInfoArray[c.id];
		if (!info.iId)
			continue;
		int v = LsCarryValue(c);
		if (c.applied == v)
			continue;
		c.applied = v;
		info.iMaxAmmo1 = v;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (LsHudPlayer(pPlayer) && pPlayer->m_fGameHUDInitialized)
				LsSendWeaponList(pPlayer->pev, info);
		}
	}
}

// A player's first HUD init this map: what changed since the signon (a mode's config runs after it)
void LsModeCvarsInitHUD(CBasePlayer *pPlayer)
{
	if (!LsHudPlayer(pPlayer))
		return;
	for (LsCarry &c : s_carry)
	{
		ItemInfo &info = CBasePlayerItem::m_ItemInfoArray[c.id];
		if (info.iId && info.iMaxAmmo1 != c.signon)
			LsSendWeaponList(pPlayer->pev, info);
	}
}

// Armor isn't for sale (HasRestrictItem said so): the same word the game gives for anything else it
// won't sell
void LsArmorRefused(CBasePlayer *pPlayer)
{
	if (g_bClientPrintEnable && pPlayer)
		ClientPrint(pPlayer->pev, HUD_PRINTCENTER, "#Cannot_Buy_This");
}

static CBasePlayer *LsFindPlayer(const char *who)
{
	if (!who || !*who)
		return nullptr;
	int userid = (who[0] == '#') ? Q_atoi(who + 1) : -1;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || FNullEnt(pPlayer->edict()) || FStrEq(STRING(pPlayer->pev->netname), ""))
			continue;
		if (userid >= 0 ? GETPLAYERUSERID(pPlayer->edict()) == userid : !Q_stricmp(STRING(pPlayer->pev->netname), who))
			return pPlayer;
	}
	return nullptr;
}

static void LsModeCvars_f()
{
	const char *sub = CMD_ARGC() >= 2 ? CMD_ARGV(1) : "";
	if (!Q_stricmp(sub, "cmd"))
	{
		CBasePlayer *pPlayer = LsFindPlayer(CMD_ARGC() >= 3 ? CMD_ARGV(2) : "");
		if (!pPlayer || !pPlayer->IsBot() || CMD_ARGC() < 4)
		{
			UTIL_ServerPrint("ls_modecvars cmd <bot name|#userid> <command> [arg]: no such bot\n");
			return;
		}
		char cmd[64], arg[64];
		Q_strlcpy(cmd, CMD_ARGV(3));
		Q_strlcpy(arg, CMD_ARGC() >= 5 ? CMD_ARGV(4) : "");
		int before = pPlayer->m_iAccount;
		pPlayer->ClientCommand(cmd, arg[0] ? arg : nullptr);
		UTIL_ServerPrint("ls_modecvars cmd %s: %s %s: money %d -> %d\n", STRING(pPlayer->pev->netname), cmd, arg, before, pPlayer->m_iAccount);
		return;
	}
	if (!Q_stricmp(sub, "give") || !Q_stricmp(sub, "item"))
	{
		// give <name|#userid> <ammo name> <count>: GiveAmmo (what picking up and plugins' ammo gifts go through);
		// item <name|#userid> <weapon_x>: GiveNamedItem (a plugin's give_item; a second grenade adds to the first)
		CBasePlayer *pPlayer = LsFindPlayer(CMD_ARGC() >= 3 ? CMD_ARGV(2) : "");
		if (!pPlayer || !pPlayer->IsAlive() || CMD_ARGC() < 4)
		{
			UTIL_ServerPrint("ls_modecvars give <name|#userid> <ammo> <count> / item <name|#userid> <weapon_x>: no such player\n");
			return;
		}
		if (!Q_stricmp(sub, "give"))
		{
			int got = pPlayer->GiveAmmo(CMD_ARGC() >= 5 ? Q_atoi(CMD_ARGV(4)) : 1, CMD_ARGV(3));
			UTIL_ServerPrint("ls_modecvars give %s %s: index %d\n", STRING(pPlayer->pev->netname), CMD_ARGV(3), got);
		}
		else
		{
			pPlayer->GiveNamedItem(CMD_ARGV(3));
			UTIL_ServerPrint("ls_modecvars item %s %s\n", STRING(pPlayer->pev->netname), CMD_ARGV(3));
		}
		return;
	}
	if (!Q_stricmp(sub, "who"))
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (!pPlayer || FNullEnt(pPlayer->edict()) || FStrEq(STRING(pPlayer->pev->netname), ""))
				continue;
			UTIL_ServerPrint("ls_modecvars who #%d %s%s team %d alive %d money %d armor %d kevlar %d he %d flash %d smoke %d\n",
				GETPLAYERUSERID(pPlayer->edict()), STRING(pPlayer->pev->netname), pPlayer->IsBot() ? " (bot)" : "", pPlayer->m_iTeam,
				pPlayer->IsAlive() ? 1 : 0, pPlayer->m_iAccount, int(pPlayer->pev->armorvalue), int(pPlayer->m_iKevlar),
				pPlayer->AmmoInventory(AMMO_HEGRENADE), pPlayer->AmmoInventory(AMMO_FLASHBANG), pPlayer->AmmoInventory(AMMO_SMOKEGRENADE));
		}
		return;
	}

	// what's in force, and the check: the weapon info and MaxAmmoCarry (both ways) agree with the cvars
	bool ok = true;
	UTIL_ServerPrint("ls_modecvars armor buyable %d\n", LsArmorBuyable() ? 1 : 0);
	for (const LsCarry &c : s_carry)
	{
		const ItemInfo &info = CBasePlayerItem::m_ItemInfoArray[c.id];
		int v = LsCarryValue(c);
		int byId = MaxAmmoCarry(c.id), byName = MaxAmmoCarry(c.ammo);
		bool good = info.iId && info.iMaxAmmo1 == v && byId == v && byName == v;
		ok = ok && good;
		UTIL_ServerPrint("ls_modecvars %s %s %d (cvar %s) iteminfo %d id %d name %d signon %d stock %d%s\n",
			c.cvar->name, c.ammo, v, c.cvar->string, info.iMaxAmmo1, byId, byName, c.signon, c.stock, good ? "" : " <-");
	}
	UTIL_ServerPrint(ok ? "ls_modecvars ok\n" : "ls_modecvars MISMATCH\n");
}

void LsModeCvars_Register()
{
	CVAR_REGISTER(&ls_buy_armor);
	CVAR_REGISTER(&ls_he_carry);
	CVAR_REGISTER(&ls_flash_carry);
	CVAR_REGISTER(&ls_smoke_carry);
	ADD_SERVER_COMMAND("ls_modecvars", LsModeCvars_f);
}
