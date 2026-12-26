/*
*
*   This program is free software; you can redistribute it and/or modify it
*   under the terms of the GNU General Public License as published by the
*   Free Software Foundation; either version 2 of the License, or (at
*   your option) any later version.
*
*   This program is distributed in the hope that it will be useful, but
*   WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
*   General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program; if not, write to the Free Software Foundation,
*   Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*
*   In addition, as a special exception, the author gives permission to
*   link the code of this program with the Half-Life Game Engine ("HL
*   Engine") and Modified Game Libraries ("MODs") developed by Valve,
*   L.L.C ("Valve").  You must obey the GNU General Public License in all
*   respects for all of the code used other than the HL Engine and MODs
*   from Valve.  If you modify this file, you may extend this exception
*   to your version of the file, but you are not obligated to do so.  If
*   you do not wish to do so, delete this exception statement from your
*   version.
*
*/

#include "precompiled.h"

CBotManager *TheBots = nullptr;

float CCSBotManager::m_flNextCVarCheck = 0.0f;
bool CCSBotManager::m_isMapDataLoaded = false;
bool CCSBotManager::m_isLearningMap = false;
bool CCSBotManager::m_isAnalysisRequested = false;
NavEditCmdType CCSBotManager::m_editCmd = EDIT_NONE;

CCSBotManager::CCSBotManager()
{
	m_flNextCVarCheck = 0.0f;

	m_zoneCount = 0;
	SetLooseBomb(nullptr);

	m_isBombPlanted = false;
	m_bombDefuser = nullptr;

	m_isLearningMap = false;
	m_isAnalysisRequested = false;
	m_editCmd = EDIT_NONE;

	m_navPlace = 0;
	m_roundStartTimestamp = 0.0f;

	m_bServerActive = false;

	TheBotPhrases = new BotPhraseManager;
	// load the database of bot radio chatter
	TheBotPhrases->Initialize("BotChatter.db", 0);

	TheBotProfiles = new BotProfileManager;
	// make sure default voice bank is first
	TheBotProfiles->FindVoiceBankIndex("BotChatter.db");

	const char *filename;
	if (IS_CAREER_MATCH())
	{
		filename = "MissionPacks/BotPackList.db";
	}
	else
	{
		filename = "BotPackList.db";
	}

	// read in the list of bot profile DBs
	int dataLength;
	char *dataPointer = (char *)LOAD_FILE_FOR_ME((char *)filename, &dataLength);
	if (!dataPointer)
	{
		TheBotProfiles->Init(cv_bot_profile_db.string);
	}
	else
	{
		char *dataFile = SharedParse(dataPointer);
		char *token;

		while (dataFile)
		{
			token = SharedGetToken();
			char *clone = CloneString(token);
			TheBotProfiles->Init(clone);
			delete[] clone;
			dataFile = SharedParse(dataFile);
		}

		FREE_FILE(dataPointer);
	}

	// Now that we've parsed all the profiles, we have a list of the voice banks they're using.
	// Go back and parse the custom voice speakables.
	const BotProfileManager::VoiceBankList *pVoiceBanks = TheBotProfiles->GetVoiceBanks();
	for (uint32 i = 1; i < pVoiceBanks->size(); i++)
	{
		TheBotPhrases->Initialize((*pVoiceBanks)[i], i);
	}

#ifdef REGAMEDLL_FIXES
	AddServerCommands();
#endif
}

// Invoked when a new round begins
void CCSBotManager::RestartRound()
{
	// extend
	CBotManager::RestartRound();

	SetLooseBomb(nullptr);
	LsClearBrokenFloors();	// (Loner-Strike: the breakables are whole again)
	m_isBombPlanted = false;
	m_earliestBombPlantTimestamp = gpGlobals->time + RANDOM_FLOAT(10.0f, 30.0f);
	m_bombDefuser = nullptr;

	m_editCmd = EDIT_NONE;

	ResetRadioMessageTimestamps();

	m_lastSeenEnemyTimestamp = -9999.9f;
	m_roundStartTimestamp = gpGlobals->time + freezetime.value;

	// randomly decide if defensive team wants to "rush" as a whole
	const float defenseRushChance = 33.3f;	// 25.0f;
	m_isDefenseRushing = (RANDOM_FLOAT(0.0f, 100.0f) <= defenseRushChance) ? true : false;

	TheBotPhrases->OnRoundRestart();

	m_isRoundOver = false;
	m_isRespawnStarted = false;
	m_canRespawn = true;
}

// Called each frame
void CCSBotManager::StartFrame()
{
	LS_PROF("bot manager frame");
	// EXTEND
	CBotManager::StartFrame();
	MonitorBotCVars();

	// (Loner-Strike: the step sounds played since the last frame with no stock footstep, to the bots; bot_ls_human 2048)
	LsStepDispatch();

	// (Loner-Strike: the map's sightlines, worked out a little at a time)
	if (UTIL_BotsInGame() > 0)
		LsSightStep();

	// (Loner-Strike: the map's hints file, once a nav)
	if (UTIL_BotsInGame() > 0)
		LsHintsStep();

	// (Loner-Strike: the map's plans)
	if (UTIL_BotsInGame() > 0)
		LsPlansStep();

	// (Loner-Strike: practice - throw history, previews, trails, marks, placed bots; bot_ls_practice)
	if (LS_PRAC)
		LsPracStep();

	// (Loner-Strike: on a surf map with bot_ls_surf, where surfing gets you, worked out a little at a time)
	if (UTIL_BotsInGame() > 0)
		LsSurfStep();

	// (Loner-Strike: deathrun - who died where, which trap buttons went down)
	if (UTIL_BotsInGame() > 0)
		LsDrStep();
		LsAirStep();	// Loner-Strike: the strafe jumps' links (cs_bot_ls_airmove.cpp)
		LsJumpStep();	// Loner-Strike: the map's jump links (bot_ls_jumps, cs_bot_ls_jumps.cpp)
		LsIoStep();	// Loner-Strike: a fun map's presses (bot_ls_mapio)
	if (UTIL_BotsInGame() > 0)
		LsRideStep();	// Loner-Strike: where trains and lifts stop (bot_ls_ride)

	// debug zone extent visualization
	if (cv_bot_debug.value == 5.0f)
	{
		for (int z = 0; z < m_zoneCount; z++)
		{
			Zone *zone = &m_zone[z];
			UTIL_DrawBox(&zone->m_extent, 1, 255, 100, 0);
		}
	}
}

// Return true if the bot can use this weapon
bool CCSBotManager::IsWeaponUseable(CBasePlayerItem *item) const
{
	if (!item)
	{
		return false;
	}

	if (item->m_iId == WEAPON_C4)
		return true;

	WeaponClassType weaponClass = WeaponIDToWeaponClass(item->m_iId);

	if ((!AllowShotguns()          && weaponClass == WEAPONCLASS_SHOTGUN)
		|| (!AllowMachineGuns()    && weaponClass == WEAPONCLASS_MACHINEGUN)
		|| (!AllowRifles()         && weaponClass == WEAPONCLASS_RIFLE)
		|| (!AllowSnipers()        && weaponClass == WEAPONCLASS_SNIPERRIFLE)
		|| (!AllowSubMachineGuns() && weaponClass == WEAPONCLASS_SUBMACHINEGUN)
		|| (!AllowTacticalShield() && item->m_iId == WEAPON_SHIELDGUN)
		|| (!AllowPistols()        && weaponClass == WEAPONCLASS_PISTOL)
		|| (!AllowGrenades()       && weaponClass == WEAPONCLASS_GRENADE))
	{
		return false;
	}

	return true;
}

bool CCSBotManager::IsWeaponUseable(ArmouryItemPack item) const
{
	WeaponClassType weaponClass = WeaponIDToWeaponClass(item);

	if ((!AllowShotguns()          && weaponClass == WEAPONCLASS_SHOTGUN)
		|| (!AllowMachineGuns()    && weaponClass == WEAPONCLASS_MACHINEGUN)
		|| (!AllowRifles()         && weaponClass == WEAPONCLASS_RIFLE)
		|| (!AllowSnipers()        && weaponClass == WEAPONCLASS_SNIPERRIFLE)
		|| (!AllowSubMachineGuns() && weaponClass == WEAPONCLASS_SUBMACHINEGUN)
		|| (!AllowTacticalShield() && item == ARMOURY_SHIELD)
		|| (!AllowPistols()        && weaponClass == WEAPONCLASS_PISTOL)
		|| (!AllowGrenades()       && weaponClass == WEAPONCLASS_GRENADE))
	{
		return false;
	}

	return true;
}

// Return true if this player is on "defense"
bool CCSBotManager::IsOnDefense(CBasePlayer *pPlayer) const
{
	switch (GetScenario())
	{
	case SCENARIO_DEFUSE_BOMB:
		return (pPlayer->m_iTeam == CT);

	case SCENARIO_RESCUE_HOSTAGES:
		return (pPlayer->m_iTeam == TERRORIST);

	case SCENARIO_ESCORT_VIP:
		return (pPlayer->m_iTeam == TERRORIST);
	}

	return false;
}

// Return true if this player is on "offense"
bool CCSBotManager::IsOnOffense(CBasePlayer *pPlayer) const
{
	return !IsOnDefense(pPlayer);
}

// Invoked when a map has just been loaded
void CCSBotManager::ServerActivate()
{
	m_isMapDataLoaded = false;

	m_zoneCount = 0;
	m_gameScenario = SCENARIO_DEATHMATCH;
	LsModeMapStart();	// Loner-Strike: a mode's goals and zones were for the last map
	LsApiMapStart();
	LsPracMapStart();	// Loner-Strike: practice
	LsWeaponsReset();	// Loner-Strike: the last map's custom weapons (the plugin tells this map's, if it's here)
	LsStuntMapStart();	// Loner-Strike: and the fun orders' state
	{
		void LsRideMapStart(); void LsIoMapStart(); void LsDrMapStart(); void LsRaceMapStart();
		LsRideMapStart();	// Loner-Strike: rides, map I/O and deathrun forget the last map's nav (its areas are freed by the load)
		LsIoMapStart();
		LsDrMapStart();
		LsRaceMapStart();	// Loner-Strike: and no race (Racing turns it on again; its plugin_end "off" can't reach the brain)
	}	// Loner-Strike: and a plugin's overrides

	LoadNavigationMap();
	RestartRound();

	m_isLearningMap = false;
	m_isAnalysisRequested = false;

	m_bServerActive = true;

#ifndef REGAMEDLL_FIXES
	AddServerCommands();
#endif

	TheBotPhrases->OnMapChange();
}

// Loner-Strike: the brain's own console commands, ONE list. They're registered from it (AddServerCommands), run
// from it (ServerCommand) and the ls_cmd channel takes exactly these (LsDirectKeyValue, cs_bot_ls_api.cpp). Each
// used to be written three times; the ls_cmd copy missed ls_prac, so all of Practice's brain calls from
// gm_practice (rethrow, back, place, plant, ev...) were turned down as "not a brain command" (2026-12-18).
void LsDraceCommand();
const LsBotCommand g_LsBotCommands[] =
{
	{ "ls_bot",		Bot_LsServerCommand },	// cs_bot_ls.cpp
	{ "ls_plan",	Bot_LsPlanCommand },	// cs_bot_ls_plans.cpp
	{ "ls_prac",	LsPracCommand },		// practice (cs_bot_ls_prac.cpp)
	{ "ls_dr",		LsDrCommand },			// what the brain knows of a deathrun course (cs_bot_ls_deathrun.cpp)
	{ "ls_drace",	LsDraceCommand },		// what the brain knows of a Death Race map (cs_bot_ls_deathrun.cpp, cs_bot_ls_deathrace.cpp)
	{ "ls_air",		LsAirCommand },			// air movement's test bench (cs_bot_ls_airmove.cpp)
	{ "ls_ride",	LsRideCommand },		// trains, lifts and vehicles the bots ride (cs_bot_ls_ride.cpp)
	{ "ls_snipe",	LsSnipeCommand },		// the snipers' hold-fire test (cs_bot_ls_snipe.cpp)
	{ "ls_io",		LsIoCommand },			// what the brain read of a map's wiring (cs_bot_ls_mapio.cpp)
	{ "ls_mode",	Bot_LsModeCommand },	// game modes tell the bots (cs_bot_ls_modes.cpp)
	{ "ls_weapon",	LsWeaponCommand },		// custom weapons (cs_bot_ls_weapons.cpp)
	{ "ls_sj",		LsSjCommand },			// what the brain knows of a SoccerJam pitch (cs_bot_ls_soccer.cpp)
	{ "ls_mark",	LsTraceMark },			// a moment flagged in the trace (cs_bot_ls.cpp)
	{ "ls_light",	LsLightCommand },		// how lit a spot is (cs_bot_ls_light.cpp)
};
const int g_LsBotCommandCount = ARRAYSIZE(g_LsBotCommands);

const LsBotCommand *LsFindBotCommand(const char *name)
{
	if (!name)
		return nullptr;
	// (the engine finds a console command whatever its case; so does this)
	for (const LsBotCommand &ls : g_LsBotCommands)
	{
		if (!Q_stricmp(name, ls.name))
			return &ls;
	}
	return nullptr;
}

void CCSBotManager::AddServerCommand(const char *cmd)
{
	ADD_SERVER_COMMAND((char *)cmd, Bot_ServerCommand);
}

void CCSBotManager::AddServerCommands()
{
	static bool fFirstTime = true;

	if (!fFirstTime)
		return;

	fFirstTime = false;

	if (!AreBotsAllowed())
		return;

	AddServerCommand("bot_about");
	AddServerCommand("bot_add");
	AddServerCommand("bot_add_t");
	AddServerCommand("bot_add_ct");
	AddServerCommand("bot_kill");
	AddServerCommand("bot_kick");
	for (const LsBotCommand &ls : g_LsBotCommands)
	{
		// (ls_light answers in a cvar of the same name, registered first: the engine turns a command
		// down when a cvar has its name, "Cmd_AddCommand: ls_light already defined as a var" on every
		// start. Plugins ask it through the ls_cmd channel, which takes it from the list above)
		if (!Q_stricmp(ls.name, "ls_light"))
			continue;
		AddServerCommand(ls.name);	// Loner-Strike: the brain's own commands (the list above AddServerCommand)
	}
	AddServerCommand("bot_knives_only");
	AddServerCommand("bot_pistols_only");
	AddServerCommand("bot_snipers_only");
	AddServerCommand("bot_all_weapons");
	AddServerCommand("entity_dump");
	AddServerCommand("bot_nav_delete");
	AddServerCommand("bot_nav_split");
	AddServerCommand("bot_nav_merge");
	AddServerCommand("bot_nav_mark");
	AddServerCommand("bot_nav_begin_area");
	AddServerCommand("bot_nav_end_area");
	AddServerCommand("bot_nav_connect");
	AddServerCommand("bot_nav_disconnect");
	AddServerCommand("bot_nav_splice");
	AddServerCommand("bot_nav_crouch");
	AddServerCommand("bot_nav_jump");
	AddServerCommand("bot_nav_precise");
	AddServerCommand("bot_nav_no_jump");
	AddServerCommand("bot_nav_analyze");
	AddServerCommand("bot_nav_strip");
	AddServerCommand("bot_nav_save");
	AddServerCommand("bot_nav_check");
	AddServerCommand("bot_nav_load");
	AddServerCommand("bot_nav_use_place");
	AddServerCommand("bot_nav_place_floodfill");
	AddServerCommand("bot_nav_place_pick");
	AddServerCommand("bot_nav_toggle_place_mode");
	AddServerCommand("bot_nav_toggle_place_painting");
	AddServerCommand("bot_goto_mark");
	AddServerCommand("bot_memory_usage");
	AddServerCommand("bot_nav_mark_unnamed");
	AddServerCommand("bot_nav_warp");
	AddServerCommand("bot_nav_corner_select");
	AddServerCommand("bot_nav_corner_raise");
	AddServerCommand("bot_nav_corner_lower");
	AddServerCommand("bot_nav_check_consistency");
}

void CCSBotManager::ServerDeactivate()
{
	m_bServerActive = false;
	// Loner-Strike: the old map's entities and nav are about to go - nothing held on to them past here (ServerActivate
	// clears again before the new nav loads)
	void LsRideMapStart(); void LsIoMapStart(); void LsDrMapStart();
	LsRideMapStart();
	LsIoMapStart();
	LsDrMapStart();
}

void CCSBotManager::ClientDisconnect(CBasePlayer *pPlayer)
{
	if (!pPlayer || !pPlayer->IsBot())
		return;

	auto pevTemp = VARS(pPlayer->edict());

	CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
	pBot->Disconnect();

	if (!FStringNull(pPlayer->pev->classname))
	{
		RemoveEntityHashValue(pPlayer->pev, STRING(pPlayer->pev->classname), CLASSNAME);
	}

	FREE_PRIVATE(pPlayer->edict());

	pPlayer = GetClassPtr<CCSPlayer>((CBasePlayer *)pevTemp);
	AddEntityHashValue(pPlayer->pev, STRING(pPlayer->pev->classname), CLASSNAME);
	pPlayer->pev->flags = FL_DORMANT;

#ifdef REGAMEDLL_FIXES
	pPlayer->has_disconnected = true;
#endif
}

void PrintAllEntities()
{
	for (int i = 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *edict = INDEXENT(i);

		if (!edict || FStringNull(edict->v.classname))
			continue;

		CONSOLE_ECHO("  %s\n", STRING(edict->v.classname));
	}
}

void CCSBotManager::ServerCommand(const char *pcmd)
{
	if (!m_bServerActive || !AreBotsAllowed())
	{
		// Loner-Strike: said, not dropped silently. A plugin's plugin_end command queued at a map change runs
		// while the next map loads (InstallGameRules execs game.cfg and runs the queue); every mode the
		// brain plays is off at a new map's start anyway (LsModeMapStart, LsRaceMapStart...)
		if (!Q_strncmp(pcmd, "ls_", 3) && AreBotsAllowed())
			CONSOLE_ECHO("%s %s: not taken while a map loads (a new map starts with every bot mode off)\n", pcmd, CMD_ARGV(1));
		return;
	}

	char buffer[400];
	const char *msg = CMD_ARGV(1);

	// Loner-Strike: the brain's own commands (g_LsBotCommands)
	if (const LsBotCommand *ls = LsFindBotCommand(pcmd))
	{
		ls->run();
		return;
	}

	if (FStrEq(pcmd, "bot_about"))
	{
		Q_snprintf(buffer, sizeof(buffer),
			"\n--------------------------------------------------------------------------\n"
			"The Official Counter-Strike Bot V%d.%02d\n"
			"Created by Michael S. Booth\n"
			"Web: www.turtlerockstudios.com\\csbot\n"
			"E-mail: csbot@turtlerockstudios.com\n"
			"--------------------------------------------------------------------------\n\n", BOT_VERSION_MAJOR, BOT_VERSION_MINOR);

		CONSOLE_ECHO(buffer);
		HintMessageToAllPlayers(buffer);
	}
	else if (FStrEq(pcmd, "bot_add"))
	{
		BotAddCommand(BOT_TEAM_ANY, FROM_CONSOLE);
	}
	else if (FStrEq(pcmd, "bot_add_t"))
	{
		BotAddCommand(BOT_TEAM_T, FROM_CONSOLE);
	}
	else if (FStrEq(pcmd, "bot_add_ct"))
	{
		BotAddCommand(BOT_TEAM_CT, FROM_CONSOLE);
	}
	else if (FStrEq(pcmd, "bot_kill"))
	{
		bool killThemAll;
		if (CMD_ARGC() == 1 || FStrEq(msg, "all"))
			killThemAll = true;
		else
			killThemAll = false;

		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);

			if (!UTIL_IsValidPlayer(pPlayer))
				continue;

			const char *name = STRING(pPlayer->pev->netname);
			if (FStrEq(name, ""))
				continue;

#ifdef REGAMEDLL_FIXES
			if (pPlayer->pev->deadflag != DEAD_NO)
				continue;
#endif

			if (pPlayer->IsBot())
			{
				CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
				if (killThemAll || FStrEq(name, msg))
					pBot->Kill();
			}
		}
	}
	else if (FStrEq(pcmd, "bot_kick"))
	{
		bool kickThemAll;
		if (CMD_ARGC() == 1 || FStrEq(msg, "all"))
			kickThemAll = true;
		else
			kickThemAll = false;

#ifdef REGAMEDLL_ADD
		bool fillMode = FStrEq(cv_bot_quota_mode.string, "fill");
#else
		bool fillMode = false;
#endif

		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);

			if (!UTIL_IsValidPlayer(pPlayer))
				continue;

			const char *name = STRING(pPlayer->pev->netname);

			if (FStrEq(name, ""))
				continue;

			if (pPlayer->IsBot())
			{
				if (kickThemAll || FStrEq(name, msg))
				{
					// adjust bot quota so kicked bot is not immediately added back in
					int newQuota = cv_bot_quota.value - 1;
					SERVER_COMMAND(UTIL_VarArgs("kick \"%s\"\n", name));

					if (kickThemAll || !fillMode)
					{
						CVAR_SET_FLOAT("bot_quota", clamp(newQuota, 0, int(cv_bot_quota.value)));
					}
				}
			}
		}

		if (kickThemAll || cv_bot_quota.value < 0.0f)
		{
			CVAR_SET_FLOAT("bot_quota", 0);
		}
	}
	else if (FStrEq(pcmd, "bot_knives_only"))
	{
		CVAR_SET_FLOAT("bot_allow_pistols", 0);
		CVAR_SET_FLOAT("bot_allow_shotguns", 0);
		CVAR_SET_FLOAT("bot_allow_sub_machine_guns", 0);
		CVAR_SET_FLOAT("bot_allow_rifles", 0);
		CVAR_SET_FLOAT("bot_allow_machine_guns", 0);
		CVAR_SET_FLOAT("bot_allow_grenades", 0);
		CVAR_SET_FLOAT("bot_allow_snipers", 0);
		CVAR_SET_FLOAT("bot_allow_shield", 0);
	}
	else if (FStrEq(pcmd, "bot_pistols_only"))
	{
		CVAR_SET_FLOAT("bot_allow_pistols", 1);
		CVAR_SET_FLOAT("bot_allow_shotguns", 0);
		CVAR_SET_FLOAT("bot_allow_sub_machine_guns", 0);
		CVAR_SET_FLOAT("bot_allow_rifles", 0);
		CVAR_SET_FLOAT("bot_allow_machine_guns", 0);
		CVAR_SET_FLOAT("bot_allow_grenades", 0);
		CVAR_SET_FLOAT("bot_allow_snipers", 0);
		CVAR_SET_FLOAT("bot_allow_shield", 0);
	}
	else if (FStrEq(pcmd, "bot_snipers_only"))
	{
		CVAR_SET_FLOAT("bot_allow_pistols", 1);
		CVAR_SET_FLOAT("bot_allow_shotguns", 0);
		CVAR_SET_FLOAT("bot_allow_sub_machine_guns", 0);
		CVAR_SET_FLOAT("bot_allow_rifles", 0);
		CVAR_SET_FLOAT("bot_allow_machine_guns", 0);
		CVAR_SET_FLOAT("bot_allow_grenades", 0);
		CVAR_SET_FLOAT("bot_allow_snipers", 1);
		CVAR_SET_FLOAT("bot_allow_shield", 0);
	}
	else if (FStrEq(pcmd, "bot_all_weapons"))
	{
		CVAR_SET_FLOAT("bot_allow_pistols", 1);
		CVAR_SET_FLOAT("bot_allow_shotguns", 1);
		CVAR_SET_FLOAT("bot_allow_sub_machine_guns", 1);
		CVAR_SET_FLOAT("bot_allow_rifles", 1);
		CVAR_SET_FLOAT("bot_allow_machine_guns", 1);
		CVAR_SET_FLOAT("bot_allow_grenades", 1);
		CVAR_SET_FLOAT("bot_allow_snipers", 1);
		CVAR_SET_FLOAT("bot_allow_shield", 1);
	}
	else if (FStrEq(pcmd, "entity_dump"))
	{
		PrintAllEntities();
	}
	else if (FStrEq(pcmd, "bot_nav_delete"))
	{
		m_editCmd = EDIT_DELETE;
	}
	else if (FStrEq(pcmd, "bot_nav_split"))
	{
		m_editCmd = EDIT_SPLIT;
	}
	else if (FStrEq(pcmd, "bot_nav_merge"))
	{
		m_editCmd = EDIT_MERGE;
	}
	else if (FStrEq(pcmd, "bot_nav_mark"))
	{
		m_editCmd = EDIT_MARK;
	}
	else if (FStrEq(pcmd, "bot_nav_begin_area"))
	{
		m_editCmd = EDIT_BEGIN_AREA;
	}
	else if (FStrEq(pcmd, "bot_nav_end_area"))
	{
		m_editCmd = EDIT_END_AREA;
	}
	else if (FStrEq(pcmd, "bot_nav_connect"))
	{
		m_editCmd = EDIT_CONNECT;
	}
	else if (FStrEq(pcmd, "bot_nav_disconnect"))
	{
		m_editCmd = EDIT_DISCONNECT;
	}
	else if (FStrEq(pcmd, "bot_nav_splice"))
	{
		m_editCmd = EDIT_SPLICE;
	}
	else if (FStrEq(pcmd, "bot_nav_crouch"))
	{
		m_editCmd = EDIT_ATTRIB_CROUCH;
	}
	else if (FStrEq(pcmd, "bot_nav_jump"))
	{
		m_editCmd = EDIT_ATTRIB_JUMP;
	}
	else if (FStrEq(pcmd, "bot_nav_precise"))
	{
		m_editCmd = EDIT_ATTRIB_PRECISE;
	}
	else if (FStrEq(pcmd, "bot_nav_no_jump"))
	{
		m_editCmd = EDIT_ATTRIB_NO_JUMP;
	}
	else if (FStrEq(pcmd, "bot_nav_analyze"))
	{
		m_isAnalysisRequested = true;
	}
	else if (FStrEq(pcmd, "bot_nav_strip"))
	{
		StripNavigationAreas();
	}
	else if (FStrEq(pcmd, "bot_nav_check"))
	{
		// (Loner-Strike: the nav's links up more than a player climbs that nothing carries a body up - listed, the first 40;
		// cs_bot_learn.cpp. Read only: a nav file is cleaned offline with the app's scripts/navfix, byte for byte)
		extern int LsNavLinkCheck(bool fix, int say, bool boosts);
		extern cvar_t cv_bot_ls_nav_boost;
		const char *map = STRING(gpGlobals->mapname);
		LsNavLinkCheck(false, 40, cv_bot_ls_nav_boost.value > 0.0f || !Q_strnicmp(map, "ze_", 3));
	}
	else if (FStrEq(pcmd, "bot_nav_save"))
	{
		char gd[64]{};
		GET_GAME_DIR(gd);

		char filename[MAX_OSPATH];
		Q_snprintf(filename, sizeof(filename), "%s\\%s", gd, CBotManager::GetNavMapFilename());

		if (SaveNavigationMap(filename))
			CONSOLE_ECHO("Navigation map '%s' saved.\n", filename);
		else
			CONSOLE_ECHO("ERROR: Cannot save navigation map '%s'.\n", filename);
	}
	else if (FStrEq(pcmd, "bot_nav_load"))
	{
		m_isMapDataLoaded = false; // force nav reload
		LoadNavigationMap();
	}
	else if (FStrEq(pcmd, "bot_nav_use_place"))
	{
		if (CMD_ARGC() == 1)
		{
			// no arguments = list all available places
			int i = 0;
			const BotPhraseList *placeList = TheBotPhrases->GetPlaceList();
			for (auto phrase : *placeList)
			{
				if (phrase->GetID() == GetNavPlace())
					CONSOLE_ECHO("--> %-26s", phrase->GetName());
				else
					CONSOLE_ECHO("%-30s", phrase->GetName());

				if (!(i % 3))
					CONSOLE_ECHO("\n");
				i++;
			}
			CONSOLE_ECHO("\n");
		}
		else
		{
			// single argument = set current place
			const BotPhraseList *placeList = TheBotPhrases->GetPlaceList();
			const BotPhrase *found = nullptr;
			bool isAmbiguous = false;
			for (auto phrase : *placeList)
			{
				if (!Q_strnicmp(phrase->GetName(), msg, Q_strlen(msg)))
				{
					// check for exact match in case of subsets of other strings
					if (!Q_strcmp(phrase->GetName(), msg))
					{
						found = phrase;
						isAmbiguous = false;
						break;
					}

					if (found)
					{
						isAmbiguous = true;
					}
					else
					{
						found = phrase;
					}
				}
			}

			if (isAmbiguous)
			{
				CONSOLE_ECHO("Ambiguous\n");
			}
			else if (found)
			{
				CONSOLE_ECHO("Current place set to '%s'\n", found->GetName());
				SetNavPlace(found->GetID());
			}
			else
			{
				CONSOLE_ECHO("Error - place name '%s' no exists in phrases BotChatter.db\n", msg);
			}
		}
	}
	else if (FStrEq(pcmd, "bot_nav_toggle_place_mode"))
	{
		m_editCmd = EDIT_TOGGLE_PLACE_MODE;
	}
	else if (FStrEq(pcmd, "bot_nav_place_floodfill"))
	{
		m_editCmd = EDIT_PLACE_FLOODFILL;
	}
	else if (FStrEq(pcmd, "bot_nav_place_pick"))
	{
		m_editCmd = EDIT_PLACE_PICK;
	}
	else if (FStrEq(pcmd, "bot_nav_toggle_place_painting"))
	{
		m_editCmd = EDIT_TOGGLE_PLACE_PAINTING;
	}
	else if (FStrEq(pcmd, "bot_goto_mark"))
	{
		// tell the first bot we find to go to our marked area
		CNavArea *area = GetMarkedArea();
		if (area)
		{
			CBaseEntity *pEntity = nullptr;
			while ((pEntity = UTIL_FindEntityByClassname(pEntity, "player")))
			{
				if (FNullEnt(pEntity->edict()))
					break;

				if (!pEntity->IsPlayer())
					continue;

				if (pEntity->IsDormant())
					continue;

				CBasePlayer *playerOrBot = GetClassPtr<CCSPlayer>((CBasePlayer *)pEntity->pev);

				if (playerOrBot->IsBot())
				{
					CCSBot *pBot = static_cast<CCSBot *>(playerOrBot);
					if (pBot)
					{
						pBot->MoveTo(&area->m_center, FASTEST_ROUTE);
					}

					break;
				}
			}
		}
	}
	else if (FStrEq(pcmd, "bot_memory_usage"))
	{
		CONSOLE_ECHO("Memory usage:\n");
		CONSOLE_ECHO("  %d bytes per bot\b", sizeof(CCSBot));
		CONSOLE_ECHO("  %d Navigation Areas @ %d bytes each = %d bytes\n",
			TheNavAreaGrid.GetNavAreaCount(),
			sizeof(CNavArea),
			TheNavAreaGrid.GetNavAreaCount() * sizeof(CNavArea));
		CONSOLE_ECHO("  %d Hiding Spots @ %d bytes each = %d bytes\n",
			TheHidingSpotList.size(),
			sizeof(HidingSpot),
			sizeof(HidingSpot) * TheHidingSpotList.size());

		unsigned int encounterMem = 0;
		for (auto area : TheNavAreaList)
		{
			for (auto se : area->m_spotEncounterList)
			{
				encounterMem += sizeof(SpotEncounter);
				encounterMem += sizeof(SpotOrder) * se.spotList.size();
			}
		}

		CONSOLE_ECHO("  Encounter Spot data = %d bytes\n", encounterMem);
	}
	else if (FStrEq(pcmd, "bot_nav_mark_unnamed"))
	{
		m_editCmd = EDIT_MARK_UNNAMED;
	}
	else if (FStrEq(pcmd, "bot_nav_warp"))
	{
		m_editCmd = EDIT_WARP_TO_MARK;
	}
	else if (FStrEq(pcmd, "bot_nav_corner_select"))
	{
		m_editCmd = EDIT_SELECT_CORNER;
	}
	else if (FStrEq(pcmd, "bot_nav_corner_raise"))
	{
		m_editCmd = EDIT_RAISE_CORNER;
	}
	else if (FStrEq(pcmd, "bot_nav_corner_lower"))
	{
		m_editCmd = EDIT_LOWER_CORNER;
	}
	else if (FStrEq(pcmd, "bot_nav_check_consistency"))
	{
		if (CMD_ARGC() != 2)
		{
			CONSOLE_ECHO("usage: bot_nav_check_consistency <filename>\n");
			return;
		}

		SanityCheckNavigationMap(msg);
	}
}

BOOL CCSBotManager::ClientCommand(CBasePlayer *pPlayer, const char *pcmd)
{
#ifdef REGAMEDLL_ADD
	if (pPlayer->IsBot())
		return FALSE;

	if (cv_bot_mimic.value == pPlayer->entindex())
	{
		// Bots mimic our client commands
		ForEachPlayer([pPlayer, pcmd](CBasePlayer *bot)
		{
			if (pPlayer != bot && bot->IsBot())
				bot->ClientCommand(pcmd, CMD_ARGV_(1));

			return true;
		});
	}
#endif

	return FALSE;
}

// Process the "bot_add" console command
bool CCSBotManager::BotAddCommand(BotProfileTeamType team, bool isFromConsole)
{
	// dont allow bots to join if the Navigation Area is being generated
	if (m_isLearningMap)
		return false;

	const BotProfile *profile = nullptr;
	if (!isFromConsole || CMD_ARGC() < 2)
	{
		// if team not specified, check cv_bot_join_team cvar for preference
		if (team == BOT_TEAM_ANY)
		{
			if (!Q_stricmp(cv_bot_join_team.string, "T"))
				team = BOT_TEAM_T;

			else if (!Q_stricmp(cv_bot_join_team.string, "CT"))
				team = BOT_TEAM_CT;
			else
			{
				TeamName defaultTeam = CSGameRules()->SelectDefaultTeam();
				if (defaultTeam == TERRORIST)
					team = BOT_TEAM_T;

				else if (defaultTeam == CT)
					team = BOT_TEAM_CT;
			}
		}

		// try to add a bot by name
		profile = TheBotProfiles->GetRandomProfile(GetDifficultyLevel(), team);
		if (!profile)
		{
			CONSOLE_ECHO("All bot profiles at this difficulty level are in use.\n");

#ifdef REGAMEDLL_FIXES
			// decrease the bot quota
			if (!isFromConsole)
			{
				int newQuota = cv_bot_quota.value - 1;
				CVAR_SET_FLOAT("bot_quota", clamp(newQuota, 0, (int)cv_bot_quota.value));
			}
#endif

			return true;
		}
	}
	else
	{
		// in career, ignore humans
		bool ignoreHumans = false;
		if (CSGameRules() && CSGameRules()->IsCareer())
			ignoreHumans = true;

		if (UTIL_IsNameTaken(CMD_ARGV(1), ignoreHumans))
		{
			CONSOLE_ECHO("Error - %s is already in the game.\n", CMD_ARGV(1));
			return true;
		}

		profile = TheBotProfiles->GetProfile(CMD_ARGV(1), team);
		if (!profile)
		{
			CONSOLE_ECHO("Error - no profile for '%s' exists.\n", CMD_ARGV(1));
			return true;
		}
	}

	// create the bot
	if (AddBot(profile, team))
	{
		if (isFromConsole)
		{
			// increase the bot quota to account for manually added bot
			int newQuota = cv_bot_quota.value + 1;
			CVAR_SET_FLOAT("bot_quota", clamp(newQuota, 0, gpGlobals->maxClients));
		}
	}
#ifdef REGAMEDLL_FIXES
	else
	{
		// decrease the bot quota
		if (!isFromConsole)
		{
			int newQuota = cv_bot_quota.value - 1;
			CVAR_SET_FLOAT("bot_quota", clamp(newQuota, 0, (int)cv_bot_quota.value));
		}
	}
#endif

	return true;
}

// Keep a minimum quota of bots in the game
void CCSBotManager::MaintainBotQuota()
{
#ifdef REGAMEDLL_FIXES
	if (!AreBotsAllowed())
		return;
#endif

	if (m_isLearningMap)
		return;

	int totalHumansInGame = UTIL_HumansInGame();
	int humanPlayersInGame = UTIL_HumansInGame(IGNORE_SPECTATORS, IGNORE_UNASSIGNED);
	int spectatorPlayersInGame = UTIL_SpectatorsInGame();

	// don't add bots until local player has been registered, to make sure he's player ID #1
	if (!IS_DEDICATED_SERVER() && totalHumansInGame == 0)
		return;

	int desiredBotCount = int(cv_bot_quota.value);
	int occupiedBotSlots = UTIL_BotsInGame();

	bool isRoundInProgress = false;
	bool isRoundInDeathmatch = false;

#ifdef REGAMEDLL_ADD
	if (round_infinite.value > 0)
	{
		isRoundInDeathmatch = true; // is no round end gameplay
	}
	else
#endif
	{
		// isRoundInProgress is true if the round has progressed far enough that new players will join as dead.
		isRoundInProgress = CSGameRules()->IsGameStarted() &&
							 !TheCSBots()->IsRoundOver() &&
							 (CSGameRules()->GetRoundRespawnTime() != -1 && CSGameRules()->GetRoundElapsedTime() >= CSGameRules()->GetRoundRespawnTime());
	}

#ifdef REGAMEDLL_ADD
	if (FStrEq(cv_bot_quota_mode.string, "fill"))
	{
		// If bot_quota_mode is 'fill', we want the number of bots and humans together to equal bot_quota
		// unless the round is already in progress, in which case we play with what we've been dealt
		if (!isRoundInProgress)
		{
			desiredBotCount = Q_max(0, desiredBotCount - humanPlayersInGame);
		}
		else
		{
			desiredBotCount = occupiedBotSlots;
		}
	}
	else if (FStrEq(cv_bot_quota_mode.string, "match"))
	{
		// If bot_quota_mode is 'match', we want the number of bots to be bot_quota * total humans
		// unless the round is already in progress, in which case we play with what we've been dealt
		if (!isRoundInProgress)
		{
			desiredBotCount = Q_max<int>(0, cv_bot_quota.value * humanPlayersInGame);
		}
		else
		{
			desiredBotCount = occupiedBotSlots;
		}
	}
#else // #ifdef REGAMEDLL_ADD
	if (cv_bot_quota_match.value > 0.0)
	{
		desiredBotCount = int(humanPlayersInGame * cv_bot_quota_match.value);
	}
#endif // #ifdef REGAMEDLL_ADD

	// wait for a player to join, if necessary
	if (cv_bot_join_after_player.value == 1)
	{
		if (humanPlayersInGame == 0)
			desiredBotCount = 0;
	}
	else if (cv_bot_join_after_player.value == 2)
	{
		if (humanPlayersInGame == 0 && spectatorPlayersInGame == 0)
			desiredBotCount = 0;
	}

#ifdef REGAMEDLL_ADD
	// wait until the map has been loaded for a bit, to allow players to transition across
	// the transition without missing the pistol round
	if (static_cast<int>(cv_bot_join_delay.value) > CSGameRules()->GetMapElapsedTime())
	{
		desiredBotCount = 0;
	}
#endif

	// if bots will auto-vacate, we need to keep one slot open to allow players to join
	if (cv_bot_auto_vacate.value > 0.0)
		desiredBotCount = Q_min(desiredBotCount, gpGlobals->maxClients - (totalHumansInGame + 1));
	else
		desiredBotCount = Q_min(desiredBotCount, gpGlobals->maxClients - totalHumansInGame);

#ifdef REGAMEDLL_FIXES
	// Try to balance teams, if we are in the first specified seconds of a round and bots can join either team.
	if (occupiedBotSlots > 0 && desiredBotCount == occupiedBotSlots && (CSGameRules()->IsGameStarted() || isRoundInDeathmatch))
	{
		if (isRoundInDeathmatch ||
			(CSGameRules()->GetRoundRespawnTime() == -1 || // means no time limit
			CSGameRules()->GetRoundElapsedTime() < CSGameRules()->GetRoundRespawnTime())) // new bots can still spawn during this time
		{
			if (autoteambalance.value > 0.0f)
			{
				int numAliveTerrorist;
				int numAliveCT;
				int numDeadTerrorist;
				int numDeadCT;

				CSGameRules()->InitializePlayerCounts(numAliveTerrorist, numAliveCT, numDeadTerrorist, numDeadCT);

				if (!FStrEq(cv_bot_join_team.string, "T") &&
					!FStrEq(cv_bot_join_team.string, "CT"))
				{
					if (numAliveTerrorist > CSGameRules()->m_iNumCT + 1)
					{
						if (UTIL_KickBotFromTeam(TERRORIST))
							return;
					}
					else if (numAliveCT > CSGameRules()->m_iNumTerrorist + 1)
					{
						if (UTIL_KickBotFromTeam(CT))
							return;
					}
				}
			}
		}
	}
#endif // #ifdef REGAMEDLL_FIXES

	// add bots if necessary
	if (desiredBotCount > occupiedBotSlots)
	{
		// don't try to add a bot if all teams are full
		if (!CSGameRules()->TeamFull(TERRORIST) || !CSGameRules()->TeamFull(CT))
		{
#ifndef REGAMEDLL_FIXES
			if (AreBotsAllowed())
#endif
			{
				BotAddCommand(BOT_TEAM_ANY);
			}
		}
	}
	else if (desiredBotCount < occupiedBotSlots)
	{
		// kick a bot to maintain quota

		// first remove any unassigned bots
		if (UTIL_KickBotFromTeam(UNASSIGNED))
			return;

		TeamName kickTeam;

		// remove from the team that has more players
		if (CSGameRules()->m_iNumTerrorist > CSGameRules()->m_iNumCT)
		{
			kickTeam = TERRORIST;
		}
		else if (CSGameRules()->m_iNumTerrorist < CSGameRules()->m_iNumCT)
		{
			kickTeam = CT;
		}
		// remove from the team that's winning
		else if (CSGameRules()->m_iNumTerroristWins > CSGameRules()->m_iNumCTWins)
		{
			kickTeam = TERRORIST;
		}
		else if (CSGameRules()->m_iNumCTWins > CSGameRules()->m_iNumTerroristWins)
		{
			kickTeam = CT;
		}
		else
		{
			// teams and scores are equal, pick a team at random
			kickTeam = (RANDOM_LONG(0, 1) == 0) ? CT : TERRORIST;
		}

		// attempt to kick a bot from the given team
		bool atLeastOneKicked = UTIL_KickBotFromTeam(kickTeam);

		if (!atLeastOneKicked)
		{
			// if there were no bots on the team, kick a bot from the other team
			if (kickTeam == TERRORIST)
				atLeastOneKicked = UTIL_KickBotFromTeam(CT);
			else
				atLeastOneKicked = UTIL_KickBotFromTeam(TERRORIST);
		}

		if (atLeastOneKicked)
		{
			CONSOLE_ECHO("These bots kicked to maintain quota.\n");
		}
	}
	else
	{
		if (CSGameRules() && CSGameRules()->IsCareer())
		{
			bool humansAreCTs = (Q_strcmp(humans_join_team.string, "CT") == 0);

			if (humansAreCTs)
			{
				if (CSGameRules()->m_iNumCT <= 6)
					return;

				UTIL_KickBotFromTeam(CT);
			}
			else
			{
				if (CSGameRules()->m_iNumTerrorist <= 6)
					return;

				UTIL_KickBotFromTeam(TERRORIST);
			}

			int newQuota = cv_bot_quota.value - 1;
			CVAR_SET_FLOAT("bot_quota", clamp(newQuota, 0, (int)cv_bot_quota.value));
		}
	}
}

void CCSBotManager::MonitorBotCVars()
{
	if (cv_bot_nav_edit.value != 0.0f)
	{
		EditNavAreas(m_editCmd);
		m_editCmd = EDIT_NONE;
	}

	if (gpGlobals->time >= m_flNextCVarCheck)
	{
		if (cv_bot_show_danger.value != 0.0f)
			DrawDanger();

		MaintainBotQuota();
		m_flNextCVarCheck = gpGlobals->time + 0.3f;
	}
}

// Collect all nav areas that overlap the given zone
class CollectOverlappingAreas
{
public:
	CollectOverlappingAreas(CCSBotManager::Zone *zone)
	{
		m_zone = zone;
		zone->m_areaCount = 0;
	}
	bool operator()(CNavArea *area)
	{
		const Extent *areaExtent = area->GetExtent();

		if (areaExtent->hi.x >= m_zone->m_extent.lo.x && areaExtent->lo.x <= m_zone->m_extent.hi.x
			&& areaExtent->hi.y >= m_zone->m_extent.lo.y && areaExtent->lo.y <= m_zone->m_extent.hi.y
			&& areaExtent->hi.z >= m_zone->m_extent.lo.z && areaExtent->lo.z <= m_zone->m_extent.hi.z)
		{
			// area overlaps m_zone
			m_zone->m_area[m_zone->m_areaCount++] = area;
			if (m_zone->m_areaCount == CCSBotManager::MAX_ZONE_NAV_AREAS)
			{
				return false;
			}
		}

		return true;
	}

private:
	CCSBotManager::Zone *m_zone;
};

LINK_ENTITY_TO_CLASS(info_spawn_point, CPointEntity, CCSPointEntity)

inline bool IsFreeSpace(Vector vecOrigin, int iHullNumber, edict_t *pSkipEnt = nullptr)
{
	if (UTIL_PointContents(vecOrigin) != CONTENTS_EMPTY)
		return false;

	TraceResult trace;
	UTIL_TraceHull(vecOrigin, vecOrigin, dont_ignore_monsters, iHullNumber, pSkipEnt, &trace);

	return (!trace.fStartSolid && !trace.fAllSolid && trace.fInOpen);
}

inline bool pointInRadius(Vector vecOrigin, float radius)
{
	CBaseEntity *pEntity = nullptr;
	while ((pEntity = UTIL_FindEntityInSphere(pEntity, vecOrigin, radius)))
	{
		if (!UTIL_IsValidEntity(pEntity->edict()))
			continue; // ignore the entity marked for deletion

		if (FClassnameIs(pEntity->edict(), "info_spawn_point"))
			return true;
	}

	return false;
}

// a simple algorithm that searches for the farthest point (so that the player does not look at the wall)
inline bool GetIdealLookYawForSpawnPoint(const Vector &vecStart, float &flIdealLookYaw)
{
	const float ANGLE_STEP = 30.0f;
	float bestDistance = 0.0f;

	for (float angleYaw = 0.0f; angleYaw <= 360.0f; angleYaw += ANGLE_STEP)
	{
		TraceResult tr;
		UTIL_MakeVectors(Vector(0, angleYaw, 0));

		Vector vecEnd(vecStart + gpGlobals->v_forward * 8192);
		UTIL_TraceLine(vecStart, vecEnd, ignore_monsters, nullptr, &tr);

		float distance = (vecStart - tr.vecEndPos).Length();
		if (distance > bestDistance)
		{
			bestDistance = distance;
			flIdealLookYaw = angleYaw;
		}
	}

	return bestDistance > 0.0f;
}

// this function from leaked csgo sources 2020y
inline bool IsValidArea(CNavArea *area)
{
	ShortestPathCost cost;
	bool bNotOrphaned;

	// check that we can path from the nav area to a ct spawner to confirm it isn't orphaned.
	CBaseEntity *CTSpawn = UTIL_FindEntityByClassname(nullptr, "info_player_start");

	if (CTSpawn)
	{
		CNavArea *CTSpawnArea = TheNavAreaGrid.GetNearestNavArea(&CTSpawn->pev->origin);
		bNotOrphaned = NavAreaBuildPath(area, CTSpawnArea, nullptr, cost);

		if (bNotOrphaned)
			return true;
	}

	// double check that we can path from the nav area to a t spawner to confirm it isn't orphaned.
	CBaseEntity *TSpawn = UTIL_FindEntityByClassname(nullptr, "info_player_deathmatch");

	if (TSpawn)
	{
		CNavArea *TSpawnArea = TheNavAreaGrid.GetNearestNavArea(&TSpawn->pev->origin);
		bNotOrphaned = NavAreaBuildPath(area, TSpawnArea, nullptr, cost);

		if (bNotOrphaned)
			return true;
	}

	return false;
}

#ifdef REGAMEDLL_ADD

// Loner-Strike: the areas a player's body gets to from the map's own spawns, and back. A nav is learned with point
// traces, which go through a map's invisible walls (player clip), so its links run on past them: cs_assault's nav goes
// past the fences into the street, and IsValidArea (a path over the links) took spots out there - players and bots put
// behind the wall for the round (a player's report, mp_randomspawn 1: Battle Royale). So a link counts only where a
// crouched player's hull gets through it, as gm's ls_navspawns.inc does: from one area's middle across the side they
// share to the other's middle, a step, a jump and a crouch-jump up as well; doors and other brush entities count as open.
// Ladders count. If nothing a body gets through joins the spawns, the old check stands
#include <vector>
#include <algorithm>
namespace LsSpawnRegion
{

// A crouched body from floor point a to floor point b (heights at the floor), or a step, a jump, a crouch-jump over it
static bool Walk(const Vector &a, const Vector &b)
{
	static const float LIFT[] = { 2.0f, 20.0f, 38.0f, 56.0f };
	for (float lift : LIFT)
	{
		TraceResult tr;
		UTIL_TraceHull(Vector(a.x, a.y, a.z + 18.0f + lift), Vector(b.x, b.y, b.z + 18.0f + lift), ignore_monsters, head_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.fAllSolid)
			continue;
		if (tr.flFraction >= 1.0f || (tr.pHit && ENTINDEX(tr.pHit) > 0))
			return true;
	}
	return false;
}

// The middle of the side areas a and b share (or a's corner nearest b), 16 in toward a's middle, on a's floor
static Vector EdgePoint(const CNavArea *a, const CNavArea *b)
{
	const Extent *ea = a->GetExtent(), *eb = b->GetExtent();
	float x = (Q_max(ea->lo.x, eb->lo.x) + Q_min(ea->hi.x, eb->hi.x)) / 2.0f;
	float y = (Q_max(ea->lo.y, eb->lo.y) + Q_min(ea->hi.y, eb->hi.y)) / 2.0f;
	x = Q_max(ea->lo.x, Q_min(ea->hi.x, x));
	y = Q_max(ea->lo.y, Q_min(ea->hi.y, y));
	float cx = (ea->lo.x + ea->hi.x) / 2.0f, cy = (ea->lo.y + ea->hi.y) / 2.0f;
	Vector p(x + Q_max(-16.0f, Q_min(16.0f, cx - x)), y + Q_max(-16.0f, Q_min(16.0f, cy - y)), 0.0f);
	p.z = a->GetZ(&p);
	return p;
}

// A body walks the link from a to b: a's middle, the side they share (at the higher floor of the two), b's middle
static bool LinkWalk(const CNavArea *a, const CNavArea *b)
{
	Vector ma = *a->GetCenter(), mb = *b->GetCenter();
	Vector pa = EdgePoint(a, b), pb = EdgePoint(b, a);
	float z = Q_max(pa.z, pb.z);
	if (!Walk(Vector(pa.x, pa.y, z), Vector(pb.x, pb.y, z)))
		return false;
	return Walk(ma, pa) && Walk(pb, mb);
}

struct Region
{
	std::vector<CNavArea *> areas;
	std::vector<std::vector<int>> out, in;		// links and ladders, by area index
	std::vector<std::vector<char>> ladderOut;	// (a ladder: no body check)
	std::vector<std::vector<signed char>> tried;	// per out link: -1 not yet, 0 no, 1 yes
	std::vector<int> seeds;
	std::vector<char> mark;
	std::vector<std::pair<const CNavArea *, int>> sorted;	// (area to index)

	int IndexOf(const CNavArea *area, const std::vector<std::pair<const CNavArea *, int>> &sorted) const
	{
		auto it = std::lower_bound(sorted.begin(), sorted.end(), std::make_pair(area, -1));
		return (it != sorted.end() && it->first == area) ? it->second : -1;
	}

	bool OutOk(int x, int k)
	{
		if (ladderOut[x][k])
			return true;
		if (tried[x][k] < 0)
			tried[x][k] = LinkWalk(areas[x], areas[out[x][k]]) ? 1 : 0;
		return tried[x][k] == 1;
	}

	// Marks (bit) every area reachable from the seeds - forward over the links out, or backward (the areas the seeds are
	// reached from); walk: only over links a body gets through
	void Flood(char bit, bool backward, bool walk)
	{
		std::vector<int> queue(seeds);
		for (int s : seeds)
			mark[s] |= bit;
		for (size_t q = 0; q < queue.size(); q++)
		{
			int x = queue[q];
			const std::vector<int> &next = backward ? in[x] : out[x];
			for (int y : next)
			{
				if (mark[y] & bit)
					continue;
				if (walk)
				{
					// (backward: the link is y's, to x)
					int from = backward ? y : x, to = backward ? x : y, k = -1;
					for (size_t i = 0; i < out[from].size(); i++)
						if (out[from][i] == to && (k < 0 || OutOk(from, int(i))))
							k = int(i);
					if (k < 0 || !OutOk(from, k))
						continue;
				}
				mark[y] |= bit;
				queue.push_back(y);
			}
		}
	}
};

static Region s_region;
static bool s_regionOn = false;

// Works the region out for this nav (false: the old check stands - no spawns, or no link a body gets through)
static bool Build()
{
	Region &r = s_region;
	r = Region();
	std::vector<std::pair<const CNavArea *, int>> &sorted = r.sorted;
	for (CNavArea *area : TheNavAreaList)
	{
		sorted.push_back(std::make_pair((const CNavArea *)area, int(r.areas.size())));
		r.areas.push_back(area);
	}
	std::sort(sorted.begin(), sorted.end());
	size_t n = r.areas.size();
	r.out.resize(n);
	r.in.resize(n);
	r.ladderOut.resize(n);
	r.tried.resize(n);
	r.mark.assign(n, 0);
	for (size_t i = 0; i < n; i++)
	{
		CNavArea *area = r.areas[i];
		auto link = [&](const CNavArea *to, bool ladder) {
			int j = to ? r.IndexOf(to, sorted) : -1;
			if (j < 0 || j == int(i))
				return;
			r.out[i].push_back(j);
			r.ladderOut[i].push_back(ladder ? 1 : 0);
			r.tried[i].push_back(-1);
			r.in[j].push_back(int(i));
		};
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (const NavConnect &c : *area->GetAdjacentList((NavDirType)dir))
				link(c.area, false);
		for (const CNavLadder *ladder : *area->GetLadderList(LADDER_UP))
		{
			link(ladder->m_topForwardArea, true);
			link(ladder->m_topLeftArea, true);
			link(ladder->m_topRightArea, true);
			link(ladder->m_topBehindArea, true);
		}
		for (const CNavLadder *ladder : *area->GetLadderList(LADDER_DOWN))
			link(ladder->m_bottomArea, true);
	}
	for (const char *cls : { "info_player_start", "info_player_deathmatch" })
	{
		CBaseEntity *spawn = nullptr;
		while ((spawn = UTIL_FindEntityByClassname(spawn, cls)) != nullptr)
		{
			CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&spawn->pev->origin);
			int j = area ? r.IndexOf(area, sorted) : -1;
			if (j >= 0 && std::find(r.seeds.begin(), r.seeds.end(), j) == r.seeds.end())
				r.seeds.push_back(j);
		}
	}
	if (r.seeds.empty())
	{
		CONSOLE_ECHO("Loner-Strike: random spawns: no spawn of the map's on the nav, the links alone count\n");
		return false;
	}
	// (over the links a body gets through: 1 and 2; over every link: 4 and 8)
	r.Flood(1, false, true);
	r.Flood(2, true, true);
	r.Flood(4, false, false);
	r.Flood(8, true, false);
	int kept = 0, linked = 0;
	for (char m : r.mark)
	{
		kept += (m & 3) == 3;
		linked += (m & 12) == 12;
	}
	if (kept < 4)
	{
		CONSOLE_ECHO("Loner-Strike: random spawns: no link from the map's spawns lets a player through (%d areas), the links alone count\n", kept);
		return false;
	}
	CONSOLE_ECHO("Loner-Strike: random spawns: %d of %d areas a player gets to from the map's spawns and back (%d more only past walls a player can't get through)\n",
		kept, int(n), Q_max(0, linked - kept));
	return true;
}

static bool Ok(const CNavArea *area)
{
	int i = s_region.IndexOf(area, s_region.sorted);
	return i >= 0 && (s_region.mark[i] & 3) == 3;
}

} // namespace LsSpawnRegion

// Generates spawn points (info_spawn_point entities) for players and bots based on the navigation map data
// It uses the navigation areas to find valid spots for spawn points considering factors like area size, slope,
// available free space, and distance from other spawn points.
void GenerateSpawnPointsFromNavData()
{
	// Remove any existing spawn points
	UTIL_RemoveOther("info_spawn_point");

	const int MAX_SPAWNS_POINTS       = 128;    // Max allowed spawn points

	const float MAX_SLOPE             = 0.85f;  // Maximum slope allowed for a spawn point
	const float MIN_AREA_SIZE         = 32.0f;  // Minimum area size for a valid spawn point
	const float MIN_NEARBY_SPAWNPOINT = 128.0f; // Minimum distance between spawn point

	// Total number of spawn points generated
	int totalSpawns = 0;

	// Loner-Strike: only where a player's body gets from the map's spawns (LsSpawnRegion)
	LsSpawnRegion::s_regionOn = LsSpawnRegion::Build();

	for (CNavArea *area : TheNavAreaList)
	{
		if (totalSpawns >= MAX_SPAWNS_POINTS)
			break;

		if (!area)
			continue;

		// Skip areas that are too small
		if (area->GetSizeX() < MIN_AREA_SIZE || area->GetSizeY() < MIN_AREA_SIZE)
			continue;

		// Skip areas with unwanted attributes (jump, crouch, etc.)
		if (area->GetAttributes() != 0)
			continue;

		// Skip areas with steep slopes
		if (area->GetAreaSlope() < MAX_SLOPE)
		{
			//CONSOLE_ECHO("Skip area slope: %0.3f\n", area->GetAreaSlope());
			continue;
		}

		// Calculate the spawn point position above the area center
		Vector vecOrigin = *area->GetCenter() + Vector(0, 0, HalfHumanHeight + 5);

		// Ensure there is free space at the calculated position
		if (!IsFreeSpace(vecOrigin, human_hull))
		{
			//CONSOLE_ECHO("No free space!\n");
			continue;
		}

		if (pointInRadius(vecOrigin, MIN_NEARBY_SPAWNPOINT))
			continue; // spawn point is too close to others

		if (LsSpawnRegion::s_regionOn ? !LsSpawnRegion::Ok(area) : !IsValidArea(area))
			continue;

		// Calculate ideal spawn point yaw angle
		float flIdealSpawnPointYaw = 0.0f;
		if (GetIdealLookYawForSpawnPoint(vecOrigin, flIdealSpawnPointYaw))
		{
			CBaseEntity *pPoint = CBaseEntity::Create("info_spawn_point", vecOrigin, Vector(0, flIdealSpawnPointYaw, 0), nullptr);
			if (pPoint)
			{
				totalSpawns++;
				//CONSOLE_ECHO("Add spawn at x:%f y:%f z:%f with angle %0.1f slope %0.3f \n", vecOrigin.x, vecOrigin.y, vecOrigin.z, bestAngle.y, area->GetAreaSlope());
				// (Loner-Strike: with the debug look on, or developer, where each one is - for the checks)
				if (randomspawn.value > 1.0f || CVAR_GET_FLOAT("developer") > 0.0f)
					CONSOLE_ECHO("Loner-Strike: random spawn %d at %.0f %.0f %.0f (area %d)\n", totalSpawns, vecOrigin.x, vecOrigin.y, vecOrigin.z, area->GetID());

				// use only for debugging
				if (randomspawn.value > 1.0f)
				{
					SET_MODEL(ENT(pPoint->pev), "models/player.mdl");
					pPoint->pev->sequence = ACT_IDLE;
					pPoint->pev->rendermode = kRenderTransAdd;
					pPoint->pev->renderamt = 150.0f;
				}
			}
		}
	}

	CONSOLE_ECHO("Total spawns points: %i\n", totalSpawns);
	LsSpawnRegion::s_region = LsSpawnRegion::Region();	// (Loner-Strike: done with it)
}

#endif

// Load the map's navigation data
bool CCSBotManager::LoadNavigationMap()
{
	// check if the map data is already loaded or if bots are not allowed
	if (m_isMapDataLoaded || !AreBotsAllowed())
		return false;

	m_isMapDataLoaded = true;

	// Clear navigation map data from previous map
	DestroyNavigationMap();

	// Try to load the map's navigation file
	NavErrorType navStatus = ::LoadNavigationMap();
	if (navStatus != NAV_OK)
	{
		CONSOLE_ECHO("ERROR: Failed to load 'maps/%s.nav' file navigation map!\n", STRING(gpGlobals->mapname));

		switch (navStatus)
		{
		case NAV_CANT_ACCESS_FILE:
			CONSOLE_ECHO("\tNavigation file not found or access denied.\n");
			break;
		case NAV_INVALID_FILE:
			CONSOLE_ECHO("\tInvalid navigation file format.\n");
			break;
		case NAV_BAD_FILE_VERSION:
			CONSOLE_ECHO("\tBad navigation file version.\n");
			break;
		case NAV_CORRUPT_DATA:
			CONSOLE_ECHO("\tCorrupted navigation data detected.\n");
			break;
		default:
			break;
		}

		if (navStatus != NAV_CANT_ACCESS_FILE)
			CONSOLE_ECHO("\tTry regenerating it using the command: bot_nav_analyze\n");

		return false;
	}

	// Determine the scenario for the current map (e.g., bomb defuse, hostage rescue etc)
	DetermineMapScenario();

#ifdef REGAMEDLL_ADD
	GenerateSpawnPointsFromNavData();
#endif

	return true;
}

// Search the map entities to determine the game scenario and define important zones.
void CCSBotManager::DetermineMapScenario()
{
	m_zoneCount = 0;
	m_gameScenario = SCENARIO_DEATHMATCH;

	// Search all entities in the map and set the game type and store all zones (bomb target, etc).
	CBaseEntity *pEntity = nullptr;
	for (int i = 1; i < gpGlobals->maxEntities; i++)
	{
		pEntity = CBaseEntity::Instance(INDEXENT(i));
		if (!pEntity)
			continue;

		bool found = false;
		bool isLegacy = false;

		if (FClassnameIs(pEntity->pev, "func_bomb_target"))
		{
			m_gameScenario = SCENARIO_DEFUSE_BOMB;
			found = true;
			isLegacy = false;
		}
		else if (FClassnameIs(pEntity->pev, "info_bomb_target"))
		{
			m_gameScenario = SCENARIO_DEFUSE_BOMB;
			found = true;
			isLegacy = true;
		}
		else if (FClassnameIs(pEntity->pev, "func_hostage_rescue"))
		{
			m_gameScenario = SCENARIO_RESCUE_HOSTAGES;
			found = true;
			isLegacy = false;
		}
		else if (FClassnameIs(pEntity->pev, "info_hostage_rescue"))
		{
			m_gameScenario = SCENARIO_RESCUE_HOSTAGES;
			found = true;
			isLegacy = true;
		}
		else if (FClassnameIs(pEntity->pev, "hostage_entity"))
		{
			// some very old maps (ie: cs_assault) use info_player_start
			// as rescue zones, so set the scenario if there are hostages
			// in the map
			m_gameScenario = SCENARIO_RESCUE_HOSTAGES;
		}
		else if (FClassnameIs(pEntity->pev, "func_vip_safetyzone"))
		{
			m_gameScenario = SCENARIO_ESCORT_VIP;
			found = true;
			isLegacy = false;
		}
		else if (FClassnameIs(pEntity->pev, "func_escapezone"))
		{
			m_gameScenario = SCENARIO_ESCAPE;
			found = true;
			isLegacy = false;
		}


		if (found)
		{
			if (m_zoneCount < MAX_ZONES)
			{
				m_zone[m_zoneCount].m_center = isLegacy ? pEntity->pev->origin : (pEntity->pev->absmax + pEntity->pev->absmin) / 2.0f;
				m_zone[m_zoneCount].m_isLegacy = isLegacy;
				m_zone[m_zoneCount].m_index = m_zoneCount;
				m_zone[m_zoneCount].m_entity = pEntity;
				m_zoneCount++;
			}
			else
			{
				CONSOLE_ECHO("Warning: Too many zones, some will be ignored.\n");
			}
		}
	}

	// If there are no zones and the scenario is hostage rescue,
	// use the info_player_start entities as rescue zones.
	if (m_zoneCount == 0 && m_gameScenario == SCENARIO_RESCUE_HOSTAGES)
	{
		pEntity = nullptr;

		while ((pEntity = UTIL_FindEntityByClassname(pEntity, "info_player_start")))
		{
#ifdef REGAMEDLL_FIXES
			if (m_zoneCount >= MAX_ZONES)
				break;
#endif

			if (FNullEnt(pEntity->edict()))
				break;

			if (m_zoneCount < MAX_ZONES)
			{
				m_zone[m_zoneCount].m_center = pEntity->pev->origin;
				m_zone[m_zoneCount].m_isLegacy = true;
				m_zone[m_zoneCount].m_index = m_zoneCount;
				m_zone[m_zoneCount].m_entity = pEntity;
				m_zoneCount++;
			}
			else
			{
				CONSOLE_ECHO("Warning: Too many zones, some will be ignored.\n");
			}
		}
	}

	// Collect nav areas that overlap each zone
	for (int i = 0; i < m_zoneCount; i++)
	{
		Zone *zone = &m_zone[i];

		if (zone->m_isLegacy)
		{
			const float legacyRange = 256.0f;
			zone->m_extent.lo.x = zone->m_center.x - legacyRange;
			zone->m_extent.lo.y = zone->m_center.y - legacyRange;
			zone->m_extent.lo.z = zone->m_center.z - legacyRange;
			zone->m_extent.hi.x = zone->m_center.x + legacyRange;
			zone->m_extent.hi.y = zone->m_center.y + legacyRange;
			zone->m_extent.hi.z = zone->m_center.z + legacyRange;
		}
		else
		{
			zone->m_extent.lo = zone->m_entity->pev->absmin;
			zone->m_extent.hi = zone->m_entity->pev->absmax;
		}

		// ensure Z overlap
		const float zFudge = 50.0f;
		zone->m_extent.lo.z -= zFudge;
		zone->m_extent.hi.z += zFudge;

		// build a list of nav areas that overlap this zone
		CollectOverlappingAreas collector(zone);
		ForAllAreas(collector);
	}
}

// Tell all bots that the given nav data no longer exists
// This function is called when a part of the map or the nav data is destroyed
void CCSBotManager::OnDestroyNavDataNotify(NavNotifyDestroyType navNotifyType, void *dead)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);

		if (!UTIL_IsValidPlayer(pPlayer))
			continue;

		if (!pPlayer->IsBot())
			continue;

		// Notify the bot about the destroyed nav data
		CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
		pBot->OnDestroyNavDataNotify(navNotifyType, dead);
	}
}

// Called when the map analysis process has completed
// This function makes sure all bots are removed from the map analysis process
// and are reset to normal bot behavior. It also reloads the navigation map
// and triggers a game restart after the analysis is completed
void CCSBotManager::AnalysisCompleted()
{
	// Ensure that all bots are no longer involved in map analysis and start their normal process
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);

		if (!UTIL_IsValidPlayer(pPlayer))
			continue;

		if (!pPlayer->IsBot())
			continue;

		CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
		pBot->StartNormalProcess();
	}

	m_isLearningMap = false;
	m_isMapDataLoaded = false;
	m_isAnalysisRequested = false;

	// Try to reload the navigation map from the file
	if (LoadNavigationMap())
	{
		// Initiate a game restart in 3 seconds
		CVAR_SET_FLOAT("sv_restart", 3);
	}
}

bool CCSBotManager::AddBot(const BotProfile *profile, BotProfileTeamType team)
{
	if (!AreBotsAllowed())
		return false;

	int nTeamSlot = UNASSIGNED;
	if (team == BOT_TEAM_ANY)
	{
		// if team not specified, check cv_bot_join_team cvar for preference
		if (!Q_stricmp(cv_bot_join_team.string, "T"))
			nTeamSlot = TERRORIST;

		else if (!Q_stricmp(cv_bot_join_team.string, "CT"))
			nTeamSlot = CT;
	}
	else if (team == BOT_TEAM_CT)
		nTeamSlot = CT;

	else if (team == BOT_TEAM_T)
		nTeamSlot = TERRORIST;

	if (nTeamSlot == UNASSIGNED)
	{
		nTeamSlot = CSGameRules()->SelectDefaultTeam();
	}

	if (nTeamSlot == UNASSIGNED || CSGameRules()->TeamFull(nTeamSlot))
	{
		CONSOLE_ECHO("Could not add bot to the game: Team is full\n");
		return false;
	}

	if (CSGameRules()->TeamStacked(nTeamSlot, UNASSIGNED))
	{
		CONSOLE_ECHO("Could not add bot to the game: Team is stacked (to disable this check, set mp_limitteams and mp_autoteambalance to zero and restart the round).\n");
		return false;
	}

	CCSBot *pBot = CreateBot<CCSBot, CAPI_CSBot>(profile);
	if (!pBot)
	{
		return false;
	}

	//int nJoinedTeam;
	ClientPutInServer(pBot->edict());
	SET_CLIENT_KEY_VALUE(pBot->entindex(), GET_INFO_BUFFER(pBot->edict()), "*bot", "1");

	pBot->m_iMenu = Menu_ChooseTeam;
	pBot->m_iJoiningState = PICKINGTEAM;

	if (HandleMenu_ChooseTeam(pBot, nTeamSlot))
	{
		int skin = profile->GetSkin();
		if (!skin)
			skin = 6;

		HandleMenu_ChooseAppearance(pBot, skin);

		if (IS_DEDICATED_SERVER())
		{
			UTIL_DPrintf("Added bot %s to server\n", STRING(pBot->pev->netname));
		}

		return true;
	}

	SERVER_COMMAND(UTIL_VarArgs("kick \"%s\"\n", STRING(pBot->pev->netname)));
	CONSOLE_ECHO("Could not add bot to the game.\n");
	return false;
}

// Return the zone that contains the given position
const CCSBotManager::Zone *CCSBotManager::GetZone(const Vector *pos) const
{
	for (int z = 0; z < m_zoneCount; z++)
	{
		if (m_zone[z].m_extent.Contains(pos))
		{
			return &m_zone[z];
		}
	}

	return nullptr;
}

// Return the closest zone to the given position
const CCSBotManager::Zone *CCSBotManager::GetClosestZone(const Vector *pos) const
{
	const Zone *close = nullptr;
	float closeRangeSq = 1e9f;

	for (int z = 0; z < m_zoneCount; z++)
	{
		float rangeSq = (m_zone[z].m_center - (*pos)).LengthSquared();

		if (rangeSq < closeRangeSq)
		{
			closeRangeSq = rangeSq;
			close = &m_zone[z];
		}
	}

	return close;
}

// Return a random position inside the given zone
const Vector *CCSBotManager::GetRandomPositionInZone(const Zone *zone) const
{
	static Vector pos;

	if (!zone)
		return nullptr;

	if (zone->m_areaCount == 0)
		return nullptr;

	// pick a random overlapping area
	CNavArea *area = GetRandomAreaInZone(zone);

	// pick a location inside both the nav area and the zone
	// TODO: Randomize this
	if (zone->m_isLegacy)
	{
		// TODO: It is possible that the radius might not overlap this area at all...
		area->GetClosestPointOnArea(&zone->m_center, &pos);
	}
	else
	{
		const Extent &areaExtent = *area->GetExtent();
		Extent overlap;
		overlap.lo.x = Q_max(areaExtent.lo.x, zone->m_extent.lo.x);
		overlap.lo.y = Q_max(areaExtent.lo.y, zone->m_extent.lo.y);
		overlap.hi.x = Q_min(areaExtent.hi.x, zone->m_extent.hi.x);
		overlap.hi.y = Q_min(areaExtent.hi.y, zone->m_extent.hi.y);

		pos.x = (overlap.lo.x + overlap.hi.x) / 2.0f;
		pos.y = (overlap.lo.y + overlap.hi.y) / 2.0f;
		pos.z = area->GetZ(&pos);
	}

	return &pos;
}

// Return a random area inside the given zone
CNavArea *CCSBotManager::GetRandomAreaInZone(const Zone *zone) const
{
	// TODO: improvement is needed
	if (!zone->m_areaCount)
		return nullptr;

	return zone->m_area[RANDOM_LONG(0, zone->m_areaCount - 1)];
}

void CCSBotManager::OnEvent(GameEventType event, CBaseEntity *pEntity, CBaseEntity *pOther)
{
	LS_PROF("OnEvent");
	LsPlansEvent(event, pEntity, pOther);	// Loner-Strike: Tactics
	if (event == EVENT_PLAYER_FOOTSTEP)
		LsStockStep(pEntity);	// Loner-Strike: bot_ls_human 2048
	switch (event)
	{
	case EVENT_BOMB_PLANTED:
		m_isBombPlanted = true;
		m_bombPlantTimestamp = gpGlobals->time;
		LsTSitePlanted(pEntity);	// Loner-Strike
		break;

	case EVENT_BOMB_DEFUSING:
		m_bombDefuser = static_cast<CBasePlayer *>(pEntity);
		break;

	case EVENT_BOMB_DEFUSE_ABORTED:
		m_bombDefuser = nullptr;
		break;

	case EVENT_BOMB_DEFUSED:
		m_isBombPlanted = false;
		m_bombDefuser = nullptr;
		break;

	case EVENT_TERRORISTS_WIN:
	case EVENT_CTS_WIN:
	case EVENT_ROUND_DRAW:
		m_isRoundOver = true;
		break;

	case EVENT_RADIO_ENEMY_SPOTTED:
		m_lastSeenEnemyTimestamp = gpGlobals->time;
		SetLastSeenEnemyTimestamp();
		break;

	// (Loner-Strike: a glass or wooden floor that broke: noted here once, whether any bot is
	// alive to see it; each bot then checks its own way)
	case EVENT_BREAK_GLASS:
	case EVENT_BREAK_WOOD:
		LsNoteBrokenFloor(pEntity);
		break;

	default:
		break;
	}

	CBotManager::OnEvent(event, pEntity, pOther);
}

// Get the time remaining before the planted bomb explodes
float CCSBotManager::GetBombTimeLeft() const
{
	return (CSGameRules()->m_iC4Timer - (gpGlobals->time - m_bombPlantTimestamp));
}

void CCSBotManager::SetLooseBomb(CBaseEntity *bomb)
{
	m_looseBomb = bomb;

	if (bomb)
	{
		m_looseBombArea = TheNavAreaGrid.GetNearestNavArea(&bomb->pev->origin);
		DbgAssert(!TheNavAreaGrid.IsValid() || m_looseBombArea); // TODO: Need investigation and find out why it cannot find nearest area for a lost bomb, just catch it
	}
	else
	{
		m_looseBombArea = nullptr;
	}
}

// Return true if player is important to scenario (VIP, bomb carrier, etc)
bool CCSBotManager::IsImportantPlayer(CBasePlayer *pPlayer) const
{
	switch (GetScenario())
	{
		case SCENARIO_DEFUSE_BOMB:
		{
			if (pPlayer->m_iTeam == TERRORIST && pPlayer->IsBombGuy())
				return true;

			// TODO: TEAM_CT's defusing the bomb are important
			return false;
		}
		case SCENARIO_ESCORT_VIP:
		{
			if (pPlayer->m_iTeam == CT && pPlayer->m_bIsVIP)
				return true;

			return false;
		}
		case SCENARIO_RESCUE_HOSTAGES:
		{
			// TODO: TEAM_CT's escorting hostages are important
			return false;
		}
	}

	// everyone is equally important in a deathmatch
	return false;
}

// Return priority of player (0 = max pri)
unsigned int CCSBotManager::GetPlayerPriority(CBasePlayer *pPlayer) const
{
	const unsigned int lowestPriority = 0xFFFFFFFF;

	if (!pPlayer->IsPlayer())
		return lowestPriority;

	// human players have highest priority
	if (!pPlayer->IsBot())
		return 0;

	CCSBot *pBot = static_cast<CCSBot *>(pPlayer);

	// bots doing something important for the current scenario have high priority
	switch (GetScenario())
	{
	case SCENARIO_DEFUSE_BOMB:
	{
		// the bomb carrier has high priority
		if (pBot->m_iTeam == TERRORIST && pBot->m_bHasC4)
			return 1;

		break;
	}
	case SCENARIO_ESCORT_VIP:
	{
		// the VIP has high priority
		if (pBot->m_iTeam == CT && pBot->m_bIsVIP)
			return 1;

		break;
	}
	case SCENARIO_RESCUE_HOSTAGES:
	{
		// TEAM_CT's rescuing hostages have high priority
		if (pBot->m_iTeam == CT && pBot->GetHostageEscortCount())
			return 1;

		break;
	}
	}

	// everyone else is ranked by their unique ID (which cannot be zero)
	return 1 + pBot->GetID();
}

// Return the last time the given radio message was sent for given team
// 'teamID' can be TEAM_CT or TEAM_TERRORIST
float CCSBotManager::GetRadioMessageTimestamp(GameEventType event, int teamID) const
{
	if (event <= EVENT_START_RADIO_1 || event >= EVENT_END_RADIO)
		return 0.0f;

	int i = (teamID == TERRORIST) ? 0 : 1;
	return m_radioMsgTimestamp[event - EVENT_START_RADIO_1][i];
}

// Return the interval since the last time this message was sent
float CCSBotManager::GetRadioMessageInterval(GameEventType event, int teamID) const
{
	if (event <= EVENT_START_RADIO_1 || event >= EVENT_END_RADIO)
		return 99999999.9f;

	int i = (teamID == TERRORIST) ? 0 : 1;
	return gpGlobals->time - m_radioMsgTimestamp[event - EVENT_START_RADIO_1][i];
}

// Set the given radio message timestamp.
// 'teamID' can be TEAM_CT or TEAM_TERRORIST
void CCSBotManager::SetRadioMessageTimestamp(GameEventType event, int teamID)
{
	if (event <= EVENT_START_RADIO_1 || event >= EVENT_END_RADIO)
		return;

	int i = (teamID == TERRORIST) ? 0 : 1;
	m_radioMsgTimestamp[event - EVENT_START_RADIO_1][i] = gpGlobals->time;
}

// Reset all radio message timestamps
void CCSBotManager::ResetRadioMessageTimestamps()
{
	Q_memset(m_radioMsgTimestamp, 0, sizeof(m_radioMsgTimestamp));
}

void CCSBotManager::OnFreeEntPrivateData(CBaseEntity *pEntity)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);

		if (!UTIL_IsValidPlayer(pPlayer))
			continue;

		if (pPlayer->IsBot())
		{
			CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
			if (pBot->m_attacker == pEntity)
				pBot->m_attacker = nullptr;

			if (pBot->m_bomber == pEntity)
				pBot->m_bomber = nullptr;
		}
	}
}
