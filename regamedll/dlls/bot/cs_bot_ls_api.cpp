/*
*
*   Loner-Strike additions to the CZ bots: the plugin API's per-bot overrides. Any AMXX plugin
*   (gm_botapi.amxx and its natives, docs/BOT-API.md in the app) can take a bot over for a
*   while - who it fights, who it leaves alone, where it looks, whether it moves, picks up
*   guns, reloads, keeps the knife out or holds the trigger - the things SyPB's and E-Bot's
*   natives do, on our brain. Goals, zones, roles and ties are ls_mode's (cs_bot_ls_modes.cpp).
*
*   ls_bot <index> enemy <target | 0> [secs] [only]    fight that player first (0: clear);
*                                                      only 1: nobody else while it lasts
*   ls_bot <index> ignore <target | all | 0> [secs]    leave that player (all: everyone) alone;
*                                                      0 clears every ignore
*   ls_bot <index> freeze <secs>                       no walking, strafing or jumping (it still
*                                                      turns and shoots)
*   ls_bot <index> lookat <x> <y> <z> <secs>           eyes on a spot (aiming at an enemy wins)
*   ls_bot <index> lookent <ent> <secs>                ...on an entity, following it
*   ls_bot <index> nopickup <secs>                     touches no weapon (nor the bomb)
*   ls_bot <index> noreload <secs>                     never presses reload
*   ls_bot <index> nonades <secs>                      keeps its grenades (one asked for - throw - still goes)
*   ls_bot <index> knifeonly <secs>                    the knife out, even in a fight
*   ls_bot <index> fire <secs> [2]                     the trigger held (2: the secondary attack)
*   ls_bot <index> api_clear                           all of the above off
*   ls_bot <index> query                               ls_bot_q gets the bot's state (below)
*
*   secs: from now; below 0 till cleared; 0 ends it. The overrides belong to the player in
*   that slot: a bot that leaves and another that joins in its slot starts clean.
*
*   ls_bot_q (right after a query): "<enemy> <seen> <state> <task> <path> <gx> <gy> <gz>
*   <forced> <name>" - the enemy's index (0 none), 1 if in sight now, the state's name (Idle,
*   Hunt, Attack...; Dead), the task's number (CCSBot::TaskType), 1 with a path and where it
*   ends, the enemy a plugin set (0 none), and the name the bot really is (gm_people's, when
*   the shown one is a variant; else the shown one). The name is last: it may hold spaces.
*
*   ls_api_ver: the API's version, for plugins to check before sending any of this (2: nonades too).
*
*/

#include "precompiled.h"

cvar_t cv_ls_api_ver = { "ls_api_ver", "2", 0, 2.0f, nullptr };
cvar_t cv_ls_bot_q = { "ls_bot_q", "", 0, 0.0f, nullptr };
cvar_t cv_ls_cmd_direct = { "ls_cmd_direct", "1", 0, 1.0f, nullptr };	// ls_cmd (below): 1 when this brain takes direct calls
cvar_t cv_ls_cmd_err = { "ls_cmd_err", "", 0, 0.0f, nullptr };		// why the last direct call was turned down ("" when it ran)

struct LsApiBot
{
	int userid = 0;					// whose overrides these are (0: nobody's)
	int enemy = 0;					// a plugin's enemy: player index...
	int enemyUid = 0;				// ...and that player's userid (a new player in the slot isn't it)
	float enemyUntil = 0.0f;
	bool enemyOnly = false;			// nobody else while it lasts
	float ignoreAllUntil = 0.0f;
	int ignoreUid[MAX_CLIENTS + 1] = {};
	float ignoreUntil[MAX_CLIENTS + 1] = {};
	float freezeUntil = 0.0f;
	float lookUntil = 0.0f;
	Vector lookAt;
	EntityHandle<CBaseEntity> lookEnt;
	bool lookFollows = false;		// on an entity (gone: the look ends)
	float noPickupUntil = 0.0f;
	float noReloadUntil = 0.0f;
	float noNadeUntil = 0.0f;
	float knifeUntil = 0.0f;
	float fireUntil = 0.0f;
	bool fireSecondary = false;
};

static LsApiBot s_lsApi[MAX_CLIENTS + 1];
static bool s_lsApiAny = false;		// anything set this map (till then every hook is one test)

static int LsApiUid(const CBasePlayer *pPlayer)
{
	return pPlayer ? GETPLAYERUSERID(const_cast<CBasePlayer *>(pPlayer)->edict()) : 0;
}

// That player's overrides (nullptr: none, or only the last player's in that slot)
static LsApiBot *LsApiOf(const CBasePlayer *pPlayer)
{
	if (!s_lsApiAny || !pPlayer)
		return nullptr;
	int i = const_cast<CBasePlayer *>(pPlayer)->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	LsApiBot &a = s_lsApi[i];
	if (!a.userid || a.userid != LsApiUid(pPlayer))
		return nullptr;
	return &a;
}

// ...to set some: a clean one for a new player in the slot
static LsApiBot *LsApiFor(CBasePlayer *pPlayer)
{
	int i = pPlayer->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	LsApiBot &a = s_lsApi[i];
	int uid = LsApiUid(pPlayer);
	if (a.userid != uid)
	{
		a = LsApiBot();
		a.userid = uid;
	}
	s_lsApiAny = true;
	return &a;
}

static bool LsApiOn(float until)
{
	return until < 0.0f || (until > 0.0f && gpGlobals->time < until);
}

// Seconds from now as an end: below 0 till cleared (-1), 0 none
static float LsApiUntil(float secs)
{
	if (secs < 0.0f)
		return -1.0f;
	return secs > 0.0f ? gpGlobals->time + secs : 0.0f;
}

void LsApiRegisterCVars()
{
	CVAR_REGISTER(&cv_ls_api_ver);
	CVAR_REGISTER(&cv_ls_bot_q);
	CVAR_REGISTER(&cv_ls_cmd_direct);
	CVAR_REGISTER(&cv_ls_cmd_err);
}

void LsApiMapStart()
{
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_lsApi[i] = LsApiBot();
	s_lsApiAny = false;
}

// The brain's own modes: this one the bot's enemy first for a moment, whenever it's in view (Zombie
// Escape's focused fire at a hold)
void LsApiFocus(CBasePlayer *me, CBasePlayer *pTarget, float secs)
{
	LsApiBot *a = LsApiFor(me);
	if (!a || !pTarget)
		return;
	a->enemy = pTarget->entindex();
	a->enemyUid = LsApiUid(pTarget);
	a->enemyUntil = LsApiUntil(secs);
	a->enemyOnly = false;
}

// The enemy a plugin set, while it lasts and while they're that player and alive
CBasePlayer *LsApiForcedEnemy(const CBasePlayer *me)
{
	LsApiBot *a = LsApiOf(me);
	if (!a || !a->enemy || !LsApiOn(a->enemyUntil))
		return nullptr;
	CBasePlayer *pTarget = UTIL_PlayerByIndex(a->enemy);
	if (!UTIL_IsValidPlayer(pTarget) || !pTarget->IsAlive() || LsApiUid(pTarget) != a->enemyUid)
		return nullptr;
	return pTarget;
}

// How a bot's enemy search takes a player (FindMostDangerousThreat): 0 as usual, 1 not at all
// (left alone, or another one is its only enemy), 2 the plugin's enemy (always noticed, first)
int LsApiThreat(const CBasePlayer *me, const CBasePlayer *pPlayer)
{
	LsApiBot *a = LsApiOf(me);
	if (!a)
		return 0;
	CBasePlayer *pForced = LsApiForcedEnemy(me);
	if (pForced && pForced == pPlayer)
		return 2;
	if (pForced && a->enemyOnly)
		return 1;
	if (LsApiOn(a->ignoreAllUntil))
		return 1;
	int j = const_cast<CBasePlayer *>(pPlayer)->entindex();
	if (j >= 1 && j <= MAX_CLIENTS && a->ignoreUid[j] && a->ignoreUid[j] == LsApiUid(pPlayer) && LsApiOn(a->ignoreUntil[j]))
		return 1;
	return 0;
}

bool LsApiNoPickup(const CBasePlayer *me)
{
	LsApiBot *a = LsApiOf(me);
	return a && LsApiOn(a->noPickupUntil);
}

bool LsApiNoReload(const CBasePlayer *me)
{
	LsApiBot *a = LsApiOf(me);
	return a && LsApiOn(a->noReloadUntil);
}

bool LsApiNoNades(const CBasePlayer *me)
{
	LsApiBot *a = LsApiOf(me);
	return a && LsApiOn(a->noNadeUntil);
}

bool LsApiKnifeOnly(const CBasePlayer *me)
{
	LsApiBot *a = LsApiOf(me);
	return a && LsApiOn(a->knifeUntil) && me->m_rgpPlayerItems[KNIFE_SLOT];
}

// After the state machine (cs_bot_update.cpp): what a plugin holds it to this think
void CCSBot::LsApiPostUpdate()
{
	LsApiBot *a = LsApiOf(this);
	if (!a || !IsAlive())
		return;
	if (LsApiOn(a->knifeUntil) && !IsUsingKnife())
		EquipKnife();
	if (LsApiOn(a->lookUntil))
	{
		CBaseEntity *pEnt = a->lookEnt;
		if (a->lookFollows && !pEnt)
			a->lookUntil = 0.0f;
		else
		{
			Vector at = pEnt ? pEnt->Center() : a->lookAt;
			SetLookAt("Loner-Strike: a plugin's look", &at, PRIORITY_UNINTERRUPTABLE, 0.5f);
		}
	}
	if (LsApiOn(a->freezeUntil))
	{
		LsHoldStill();
		ResetStuckMonitor();
	}
	if (LsApiOn(a->noReloadUntil))
		LsLetGo(IN_RELOAD);
	if (LsApiOn(a->fireUntil))
	{
		// (a pistol fires once a press: pressed and let go in turn)
		if (a->fireSecondary)
			SecondaryAttack();
		else if (IsUsingPistol())
		{
			// (the buttons start over every think: a toggle is a press each time, the trigger held)
			if (LsTriggerTap())
				PrimaryAttack();
			else
				ClearPrimaryAttack();
		}
		else
			PrimaryAttack();
	}
}

static void LsApiQuery(CBasePlayer *pPlayer)
{
	char out[192];
	CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
	CBasePlayer *pEnemy = pBot->GetEnemy();
	CBasePlayer *pForced = LsApiForcedEnemy(pBot);
	bool alive = pBot->IsAlive();
	bool path = alive && pBot->HasPath();
	Vector goal = path ? pBot->GetPathEndpoint() : Vector(0, 0, 0);
	const char *name = pBot->LsSeedAsName()[0] ? pBot->LsSeedAsName() : STRING(pBot->pev->netname);
	Q_snprintf(out, sizeof(out), "%d %d %s %d %d %.0f %.0f %.0f %d %s",
		(alive && pEnemy && pEnemy->IsAlive()) ? pEnemy->entindex() : 0, (alive && pEnemy && pBot->IsEnemyVisible()) ? 1 : 0,
		alive ? pBot->LsStateName() : "Dead", int(pBot->GetTask()), path ? 1 : 0,
		goal.x, goal.y, goal.z, pForced ? pForced->entindex() : 0, name);
	CVAR_SET_STRING("ls_bot_q", out);
}

// ls_bot <index> <one of the above> ...: true when it was one of these (taken alive or not)
bool LsApiCommand()
{
	const char *what = CMD_ARGV(2);
	if (!FStrEq(what, "enemy") && !FStrEq(what, "ignore") && !FStrEq(what, "freeze") && !FStrEq(what, "lookat")
		&& !FStrEq(what, "lookent") && !FStrEq(what, "nopickup") && !FStrEq(what, "noreload") && !FStrEq(what, "nonades") && !FStrEq(what, "knifeonly")
		&& !FStrEq(what, "fire") && !FStrEq(what, "api_clear") && !FStrEq(what, "query"))
		return false;

	int index = Q_atoi(CMD_ARGV(1));
	CBasePlayer *pPlayer = (index >= 1 && index <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(index) : nullptr;
	if (!UTIL_IsValidPlayer(pPlayer) || !pPlayer->IsBot())
	{
		if (FStrEq(what, "query"))
			CVAR_SET_STRING("ls_bot_q", "");
		return true;
	}
	if (FStrEq(what, "query"))
	{
		LsApiQuery(pPlayer);
		return true;
	}
	LsApiBot *a = LsApiFor(pPlayer);
	if (!a)
		return true;
	// (a number of seconds; nan or something silly is nothing)
	auto secsArg = [](int i, float fallback) -> float {
		if (CMD_ARGC() <= i || !CMD_ARGV(i)[0])
			return fallback;
		float v = Q_atof(CMD_ARGV(i));
		return (v != v || v > 1e6f || v < -1e6f) ? 0.0f : v;
	};

	if (FStrEq(what, "api_clear"))
	{
		int uid = a->userid;
		bool knife = LsApiOn(a->knifeUntil);
		*a = LsApiBot();
		a->userid = uid;
		if (knife && pPlayer->IsAlive())
			static_cast<CCSBot *>(pPlayer)->EquipBestWeapon(MUST_EQUIP);
		return true;
	}
	if (FStrEq(what, "enemy"))
	{
		int target = Q_atoi(CMD_ARGV(3));
		CBasePlayer *pTarget = (target >= 1 && target <= gpGlobals->maxClients && target != index) ? UTIL_PlayerByIndex(target) : nullptr;
		if (!UTIL_IsValidPlayer(pTarget))
		{
			a->enemy = a->enemyUid = 0;
			a->enemyUntil = 0.0f;
			a->enemyOnly = false;
			return true;
		}
		a->enemy = target;
		a->enemyUid = LsApiUid(pTarget);
		a->enemyUntil = LsApiUntil(secsArg(4, 10.0f));
		a->enemyOnly = Q_atoi(CMD_ARGV(5)) != 0;
		return true;
	}
	if (FStrEq(what, "ignore"))
	{
		const char *who = CMD_ARGV(3);
		float until = LsApiUntil(secsArg(4, 10.0f));
		if (FStrEq(who, "all"))
		{
			a->ignoreAllUntil = until;
			return true;
		}
		int target = Q_atoi(who);
		if (target == 0)
		{
			a->ignoreAllUntil = 0.0f;
			for (int j = 0; j <= MAX_CLIENTS; j++)
			{
				a->ignoreUid[j] = 0;
				a->ignoreUntil[j] = 0.0f;
			}
			return true;
		}
		CBasePlayer *pTarget = (target >= 1 && target <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(target) : nullptr;
		if (UTIL_IsValidPlayer(pTarget))
		{
			a->ignoreUid[target] = LsApiUid(pTarget);
			a->ignoreUntil[target] = until;
		}
		return true;
	}
	if (FStrEq(what, "freeze"))
		a->freezeUntil = LsApiUntil(secsArg(3, 1.0f));
	else if (FStrEq(what, "lookat"))
	{
		a->lookAt = Vector(secsArg(3, 0.0f), secsArg(4, 0.0f), secsArg(5, 0.0f));
		a->lookEnt = nullptr;
		a->lookFollows = false;
		a->lookUntil = LsApiUntil(secsArg(6, 2.0f));
	}
	else if (FStrEq(what, "lookent"))
	{
		int ent = Q_atoi(CMD_ARGV(3));
		edict_t *pEdict = (ent > 0 && ent < gpGlobals->maxEntities) ? INDEXENT(ent) : nullptr;
		if (!pEdict || pEdict->free || !pEdict->pvPrivateData)
		{
			a->lookUntil = 0.0f;
			return true;
		}
		a->lookEnt = CBaseEntity::Instance(pEdict);
		a->lookFollows = true;
		a->lookUntil = LsApiUntil(secsArg(4, 2.0f));
	}
	else if (FStrEq(what, "nopickup"))
		a->noPickupUntil = LsApiUntil(secsArg(3, 10.0f));
	else if (FStrEq(what, "noreload"))
		a->noReloadUntil = LsApiUntil(secsArg(3, 10.0f));
	else if (FStrEq(what, "nonades"))
		a->noNadeUntil = LsApiUntil(secsArg(3, 10.0f));
	else if (FStrEq(what, "knifeonly"))
	{
		a->knifeUntil = LsApiUntil(secsArg(3, 10.0f));
		// (ended by hand: the gun back now, not at the next weapon check)
		if (!LsApiOn(a->knifeUntil) && pPlayer->IsAlive())
			static_cast<CCSBot *>(pPlayer)->EquipBestWeapon(MUST_EQUIP);
	}
	else if (FStrEq(what, "fire"))
	{
		a->fireUntil = LsApiUntil(secsArg(3, 1.0f));
		a->fireSecondary = Q_atoi(CMD_ARGV(4)) == 2;
	}
	return true;
}

// ---- ls_cmd: a brain command run now, without the engine's command queue ---------------------------
//
// A plugin that needs the brain's answer at once (gm_botapi's query, gm_tactics' plans, a turret
// spawned) used to queue the command and run the queue: server_cmd + server_exec. That runs the WHOLE
// queue, and a map change waiting in it (engine_changelevel and the game's own end of map only queue
// "changelevel") then happens inside the plugin's call: every plugin is unloaded and the next map loads
// under it, and the plugin's code - gone - crashes the server when the call returns (the ZE/jail map
// change crash, 2026-12-08).
//
// So the brain takes the one command directly, through the game DLL's KeyValue entry (fakemeta's
// dllfunc(DLLFunc_KeyValue, 0, kvd)): classname "ls_cmd", value the command line ("ls_bot 5 query").
// Only the brain's own ls_ commands; one per call; not inside another (no re-entry); not while no map
// is up (from ServerDeactivate to the end of the next ServerActivate). Its result is whatever the command
// writes (ls_bot_q, ls_plan_ev, ls_creature_last: cvars, read right after). fHandled 1: it ran; 0: it
// was turned down, ls_cmd_err says why. The command's arguments are tokenized as the engine does
// (Cmd_TokenizeString / COM_Parse), and the handlers read them through this DLL's own g_engfuncs
// Cmd_Argv/Argc/Args, pointed at them for the call (AMXX's fake commands do the same).

void LsCreature_f();
void LsVeh_f();

namespace LsDirect
{
const int MAX_TOKENS = 80;
const int TOKEN_LEN = 1024;

static bool s_in = false;
static char s_line[2048];
static char s_tokens[MAX_TOKENS][TOKEN_LEN];
static int s_argc = 0;
static const char *s_args = "";

static const char *Argv(int i)
{
	return (i >= 0 && i < s_argc) ? s_tokens[i] : "";
}

static int Argc()
{
	return s_argc;
}

static const char *Args()
{
	return s_args;
}

static bool Single(char c)
{
	return c == '{' || c == '}' || c == ')' || c == '(' || c == '\'' || c == ',' || c == ':';
}

// COM_Parse's rules: // comments, "quoted" strings, the single characters above as their own tokens
static const char *Parse(const char *data, char *out)
{
	int len = 0;
	out[0] = 0;
	for (;;)
	{
		while (*data && (unsigned char)*data <= ' ')
			data++;
		if (!*data)
			return nullptr;
		if (data[0] == '/' && data[1] == '/')
		{
			while (*data && *data != '\n')
				data++;
			continue;
		}
		break;
	}
	char c = *data;
	if (c == '\"')
	{
		data++;
		while (*data && *data != '\"' && len < TOKEN_LEN - 1)
			out[len++] = *data++;
		out[len] = 0;
		return *data == '\"' ? data + 1 : data;
	}
	if (Single(c))
	{
		out[0] = c;
		out[1] = 0;
		return data + 1;
	}
	do
	{
		out[len++] = c;
		data++;
		c = *data;
	} while (len < TOKEN_LEN - 1 && !Single(c) && (unsigned char)c > ' ');
	out[len] = 0;
	return data;
}

// Cmd_TokenizeString's: up to the line's end; args are the raw rest after the first token
static void Tokenize(const char *text)
{
	s_argc = 0;
	s_args = "";
	while (s_argc < MAX_TOKENS)
	{
		while (*text && (unsigned char)*text <= ' ' && *text != '\n')
			text++;
		if (*text == '\n' || !*text)
			break;
		if (s_argc == 1)
			s_args = text;
		text = Parse(text, s_tokens[s_argc]);
		if (!text)
			break;
		s_argc++;
	}
}

static bool Refuse(KeyValueData *pkvd, const char *why)
{
	CVAR_SET_STRING("ls_cmd_err", why);
	pkvd->fHandled = FALSE;
	return false;
}
}

// inside an ls_cmd call now (a command's answer goes to its cvar, not the console)
bool LsCmdDirect()
{
	return LsDirect::s_in;
}

bool LsDirectKeyValue(KeyValueData *pkvd)
{
	using namespace LsDirect;
	if (s_in)
		return Refuse(pkvd, "busy: called from inside another ls_cmd");
	if (!TheCSBots() || !TheCSBots()->LsServerActive())
		return Refuse(pkvd, "no map up: the map is changing");
	if (!pkvd->szValue || !pkvd->szValue[0])
		return Refuse(pkvd, "empty command");

	Q_strlcpy(s_line, pkvd->szValue);
	// (one command: a ; or a line break would be a second one, which only the queue runs)
	for (const char *c = s_line; *c; c++)
	{
		if (*c == ';' || *c == '\n' || *c == '\r')
			return Refuse(pkvd, "one command per call");
	}
	Tokenize(s_line);
	if (s_argc < 1)
		return Refuse(pkvd, "empty command");

	const char *name = s_tokens[0];
	static const char *const BOT_CMDS[] = { "ls_bot", "ls_plan", "ls_mode", "ls_weapon", "ls_dr", "ls_drace", "ls_air", "ls_ride", "ls_io", "ls_sj", "ls_mark", "ls_light" };
	void (*run)() = nullptr;
	bool botCmd = false;
	for (const char *b : BOT_CMDS)
		botCmd = botCmd || !Q_stricmp(name, b);
	if (!Q_stricmp(name, "ls_creature"))
		run = LsCreature_f;
	else if (!Q_stricmp(name, "ls_veh"))
		run = LsVeh_f;
	else if (!botCmd)
		return Refuse(pkvd, "not a brain command");

	// the handlers read this command's words, through this DLL's engine table, for the call only
	const char *(*oldArgv)(int) = g_engfuncs.pfnCmd_Argv;
	int (*oldArgc)() = g_engfuncs.pfnCmd_Argc;
	const char *(*oldArgs)() = g_engfuncs.pfnCmd_Args;
	g_engfuncs.pfnCmd_Argv = Argv;
	g_engfuncs.pfnCmd_Argc = Argc;
	g_engfuncs.pfnCmd_Args = Args;
	s_in = true;
	CVAR_SET_STRING("ls_cmd_err", "");

	if (run)
		run();
	else if (TheBots)
		TheBots->ServerCommand(s_tokens[0]);

	s_in = false;
	g_engfuncs.pfnCmd_Argv = oldArgv;
	g_engfuncs.pfnCmd_Argc = oldArgc;
	g_engfuncs.pfnCmd_Args = oldArgs;
	pkvd->fHandled = TRUE;
	return true;
}
