/*
*
*   Loner-Strike additions to the CZ bots: round tactics for bomb maps.
*   (cs_bot_ls.cpp has the rest; the same rules: bot_ls_fight, LsSolo / LsMatch for the mode, LsTrait
*   for each bot's own leanings. Each has its own cvar, 0: as before)
*
*   Traits used here (LsTrait): 900 its pistol-round buy
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_pistol_buy = { "bot_ls_pistol_buy", "1", FCVAR_SERVER, 1.0f, nullptr };

void LsTacticsRegisterCVars()
{
	CVAR_REGISTER(&cv_bot_ls_pistol_buy);
}

// ---- the pistol round (bot_ls_pistol_buy) ----------------------------------------------------
//
// Each bot its own habit (from its name), and only what its money pays for: a Deagle; a P228 and
// a flash; grenades; a CT's kit and flashes. Whatever the server's start money is, the rest goes on
// what still fits. (The vest, about a third of them, is the usual buy: LsBuyPistolRound)

// Buys it if it can pay for it
static bool LsCanBuy(CCSBot *me, const char *alias, int cost)
{
	if (me->m_iAccount < cost)
		return false;
	int before = me->m_iAccount;
	me->ClientCommand(alias);
	return me->m_iAccount < before;
}

void CCSBot::LsPistolCombo()
{
	bool ct = m_iTeam == CT;
	bool pistols = TheCSBots()->AllowPistols(), nades = TheCSBots()->AllowGrenades();
	// (one that isn't the Glock or the USP - handed out, kept: no other)
	CBasePlayerItem *pPistol = m_rgpPlayerItems[PISTOL_SLOT];
	if (pPistol && pPistol->m_iId != WEAPON_GLOCK18 && pPistol->m_iId != WEAPON_USP)
		pistols = false;
	bool kits = ct && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB && !m_bHasDefuser;
	int style = LsStyle();
	float skill = LsSkill();
	float t = LsTrait(900);
	// (now and then something other than its usual, people aren't machines; a match keeps to what works)
	if (RANDOM_FLOAT(0.0f, 1.0f) < (LsMatch() ? 0.1f : 0.2f))
		t = RANDOM_FLOAT(0.0f, 1.0f);
	const int flash = FLASHBANG_PRICE, he = HEGRENADE_PRICE, kit = DEFUSEKIT_PRICE, vest = KEVLAR_PRICE;
	const bool hadArmor = pev->armorvalue >= 50.0f;
	char what[64] = "";
	auto buy = [&](const char *alias, int cost) {
		if (!LsCanBuy(this, alias, cost))
			return false;
		Q_strlcat(what, " ");
		Q_strlcat(what, alias);
		return true;
	};

	// the odd ones: a Five-SeveN or the Elites and nothing else, because they like it
	if (pistols && !LsMatch() && style == LS_STYLE_WEIRDGUN && t < 0.6f)
		buy(ct ? "fn57" : "elites", ct ? FIVESEVEN_PRICE : ELITE_PRICE);
	// the kit: the ones who always think of the bomb most, one or two a team at most
	else if (kits && t >= (style == LS_STYLE_OBJECTIVE || style == LS_STYLE_CAREFUL ? 0.6f : 0.8f))
	{
		int have = 0;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) { have += pPlayer->m_bHasDefuser ? 1 : 0; });
		if (have < Q_max(1, TheCSBots()->GetZoneCount()))
			buy("defuser", kit);
		if (nades)
		{
			buy("flash", flash);
			if (skill > 0.4f)
				buy(RANDOM_FLOAT(0.0f, 1.0f) < 0.5f ? "flash" : "hegren", he);
		}
	}
	else if (pistols && t < 0.3f)
		buy("deagle", DEAGLE_PRICE);
	else if (pistols && t < 0.55f)
	{
		buy("p228", P228_PRICE);
		if (nades)
			buy("flash", flash);
	}
	else if (nades)
	{
		buy("flash", flash);
		// (the second grenade; a CT with two hundred left sometimes a kit with it)
		buy(RANDOM_FLOAT(0.0f, 1.0f) < 0.5f ? "flash" : "hegren", he);
		if (kits && RANDOM_FLOAT(0.0f, 1.0f) < 0.15f + 0.25f * skill)
			buy("defuser", kit);
	}

	// what's left: a vest (with more start money than usual, or when nothing above fitted), then bullets
	if (!hadArmor && buy("vest", vest) && m_iAccount >= flash && nades && RANDOM_FLOAT(0.0f, 1.0f) < skill)
		buy("flash", flash);
	if (TheCSBots()->AllowPistols() && RANDOM_FLOAT(0.0f, 1.0f) < 0.5f + 0.45f * skill)
		ClientCommand("secammo");

	char note[96];
	Q_snprintf(note, sizeof(note), "pistol buy:%s (left %d)", what[0] ? what : " nothing", m_iAccount);
	LsTraceNote(note);
}
