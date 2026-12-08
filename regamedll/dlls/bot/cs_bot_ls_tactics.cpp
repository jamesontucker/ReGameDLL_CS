/*
*
*   Loner-Strike additions to the CZ bots: round tactics for bomb maps.
*   (cs_bot_ls.cpp has the rest; the same rules: bot_ls_fight, LsSolo / LsMatch for the mode, LsTrait
*   for each bot's own leanings. Each has its own cvar, 0: as before)
*
*   Traits used here (LsTrait): 900 its pistol-round buy, 901 keeps its smoke for the
*   bomb, 902 likes smokes, 903 throws one without a thought for teammates
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_pistol_buy = { "bot_ls_pistol_buy", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t cv_bot_ls_ct_smoke = { "bot_ls_ct_smoke", "1", FCVAR_SERVER, 1.0f, nullptr };

void LsTacticsRegisterCVars()
{
	CVAR_REGISTER(&cv_bot_ls_pistol_buy);
	CVAR_REGISTER(&cv_bot_ls_ct_smoke);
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

// ---- the CTs' smokes (bot_ls_ct_smoke) --------------------------------------------------------
//
// One or two of a CT team with money for it carry a smoke, and throw it at one of two things: the way
// into their site a push is coming by (someone heard or seen there; now and then, early on, the way
// the Ts usually come), from the defenders' side, so the push has to wait or walk through it; or the
// planted bomb on the way to defusing it, with time for both. Not where it's in the way of their own
// sniper or of someone holding that line. Newer players dump theirs early (LsNadeDumper), and the
// careless don't think who's watching through there

void CCSBot::LsBuyCtSmoke()
{
	if (cv_bot_ls_ct_smoke.value <= 0.0f || m_iTeam != CT || !TheCSBots()->AllowGrenades() || m_lsBuyPlan != 0
		|| TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB || LsHasNade(WEAPON_SMOKEGRENADE) || LsNadeDumper())
		return;
	// (money to spare: the gun, the vest and the other grenades came first. An AWPer's lane isn't
	// one to smoke)
	int style = LsStyle();
	if (m_iAccount < SMOKEGRENADE_PRICE + (LsMatch() ? 300 : 700) || style == LS_STYLE_AWPER || LsGunClass(this) == LSG_SNIPER)
		return;
	int cts = 1, smokes = 0;
	LsForTeammates(this, [&](CBasePlayer *pPlayer) {
		cts++;
		smokes += pPlayer->HasNamedPlayerItem("weapon_smokegrenade") ? 1 : 0;
	});
	if (smokes >= (cts >= 4 ? 2 : 1))
		return;
	float p = 0.1f + 0.4f * LsSkill() + 0.3f * (LsTrait(902) - 0.5f) + (LsMatch() ? 0.2f : 0.0f);
	if (style == LS_STYLE_NADER)
		p += 0.3f;
	else if (style == LS_STYLE_OBJECTIVE || style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER)
		p += 0.1f;
	else if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		p -= 0.2f;
	if (RANDOM_FLOAT(0.0f, 1.0f) < p)
	{
		ClientCommand("sgren");
		if (LsHasNade(WEAPON_SMOKEGRENADE))
			LsTraceNote("ct smoke: bought");
	}
}

// A smoke at that spot would be on top of a teammate, or between one and what it's watching
bool CCSBot::LsSmokeBlinds(const Vector &at, bool snipersOnly)
{
	bool blinds = false;
	TraceResult tr;
	Vector mid = at + Vector(0, 0, 40.0f);
	LsForTeammates(this, [&](CBasePlayer *pPlayer) {
		if (blinds)
			return;
		bool sniper = LsGunClass(pPlayer) == LSG_SNIPER;
		bool holding = pPlayer->IsBot() ? static_cast<CCSBot *>(pPlayer)->IsHiding() || static_cast<CCSBot *>(pPlayer)->IsAttacking()
			: !pPlayer->pev->velocity.Make2D().IsLengthGreaterThan(60.0f);
		if (!sniper && (snipersOnly || !holding))
			return;
		Vector eye = pPlayer->pev->origin + pPlayer->pev->view_ofs;
		Vector to = mid - eye;
		float len = to.NormalizeInPlace();
		if (len > 2500.0f)
			return;
		if (len < 200.0f)
		{
			blinds = true;
			return;
		}
		UTIL_MakeVectors(pPlayer->pev->v_angle);
		if (float(DotProduct(to, gpGlobals->v_forward)) < (sniper ? 0.9f : 0.96f))
			return;
		UTIL_TraceLine(eye, mid, ignore_monsters, ignore_glass, pPlayer->edict(), &tr);
		blinds = tr.flFraction >= 1.0f;
	});
	return blinds;
}

// Where someone coming from there walks into the site: the way's first area well out of it
static bool LsSiteWayIn(const CCSBotManager::Zone *zone, const Vector &from, Vector *spot)
{
	CNavArea *start = TheNavAreaGrid.GetNearestNavArea(&from);
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&zone->m_center);
	ShortestPathCost cost;
	if (!start || !to || start == to || !NavAreaBuildPath(start, to, &zone->m_center, cost))
		return false;
	for (CNavArea *area = to; area; area = area->GetParent())
	{
		if ((*area->GetCenter() - zone->m_center).Length2D() > 450.0f)
		{
			*spot = *area->GetCenter() + Vector(0, 0, 20.0f);
			return true;
		}
	}
	return false;
}

bool CCSBot::LsCtSmoke()
{
	float now = gpGlobals->time;
	if (cv_bot_ls_ct_smoke.value <= 0.0f || m_iTeam != CT || now < m_lsCtSmokeAt)
		return false;
	m_lsCtSmokeAt = now + RANDOM_FLOAT(0.6f, 1.0f);
	if (TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB || !LsHasNade(WEAPON_SMOKEGRENADE) || LsOrderActive()
		|| LsWeaponModeOn() || m_lsSaving || TheCSBots()->IsRoundOver() || !(pev->flags & FL_ONGROUND))
		return false;
	static float s_teamAt = -100.0f;	// (one at a time, the whole team)
	if (s_teamAt <= now && now - s_teamAt < 14.0f)
		return false;

	int round = LsRoundSerial();
	if (m_lsCtSmokeRound != round)
	{
		m_lsCtSmokeRound = round;
		// (how surely it thinks of it, going for the bomb)
		m_lsCtSmokeBomb = RANDOM_FLOAT(0.0f, 1.0f) < 0.15f + LsNadeUse();
		m_lsCtSmokeTries = 0;
	}
	// (working out a throw is a lot of traces: a few tries a round)
	if (m_lsCtSmokeTries >= 8)
		return false;
	bool careless = !LsMatch() && LsSkill() < 0.4f && LsTrait(903) < 0.5f;
	Vector aim, burst;

	if (TheCSBots()->IsBombPlanted())
	{
		const Vector *bomb = GetGameState()->GetBombPosition();
		if (!m_lsCtSmokeBomb || !bomb || GetTask() != DEFUSE_BOMB || !IsMovingTo() || GetEnemiesRemaining() < 1 || TheCSBots()->GetBombDefuser())
			return false;
		float dist = float((*bomb - pev->origin).Length());
		if (dist < 280.0f || dist > 1000.0f)
			return false;
		// (the throw, the rest of the way and the defuse, with some to spare)
		float left = TheCSBots()->GetBombTimeLeft();
		if (left < (m_bHasDefuser ? 5.0f : 10.0f) + dist / 200.0f + 6.0f)
			return false;
		Vector at = *bomb + Vector(0, 0, 8.0f);
		if (TheCSBots()->IsInsideSmokeCloud(&at))
			return false;
		m_lsCtSmokeTries++;
		m_lsCtSmokeAt = now + 1.0f;
		if (!LsPlanThrow(WEAPON_SMOKEGRENADE, at, 160.0f, &aim, &burst) || (!careless && LsSmokeBlinds(burst, true)))
			return false;
		s_teamAt = now;
		m_lsNadeBurst = burst;
		LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(4.0f, 8.0f));
		LsTraceNote("ct smoke: the bomb");
		return true;
	}

	float elapsed = TheCSBots()->GetElapsedRoundTime();
	if (elapsed < 8.0f || LsTimeLeft() < 15.0f || LsGunClass(this) == LSG_SNIPER)
		return false;

	// its site: the one it's at
	const CCSBotManager::Zone *site = nullptr;
	float siteDist = 1300.0f;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		Vector d = TheCSBots()->GetZone(z)->m_center - pev->origin;
		d.z *= 2.5f;	// (nuke's are one above the other)
		if (float(d.Length()) < siteDist)
		{
			siteDist = float(d.Length());
			site = TheCSBots()->GetZone(z);
		}
	}
	if (!site)
		return false;

	// a push: someone heard or just seen out there, not right on it
	const Vector *coming = nullptr;
	if (IsNoiseHeard() && m_noiseTimestamp <= now && now - m_noiseTimestamp < 3.0f)
		coming = &m_noisePosition;
	else if (GetTimeSinceLastSawEnemy() < 6.0f && GetEnemy() && GetEnemy()->IsAlive())
		coming = &GetLastKnownEnemyPosition();
	float odds;
	if (coming)
	{
		float away = float((*coming - pev->origin).Length());
		float off = float((*coming - site->m_center).Length());
		if (away < 600.0f || off < 500.0f || off > 2400.0f)
			return false;
		odds = 0.5f * LsNadeUse() * (LsTrait(901) < 0.4f ? 0.4f : 1.0f);	// (some would rather keep it for the bomb)
	}
	else
	{
		// (nobody about yet: the early smoke some always throw)
		if (elapsed > 25.0f || LsTrait(902) < 0.6f || LsTrait(901) < 0.4f)
			return false;
		odds = 0.08f;
	}
	if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
		return false;

	Vector from;
	if (coming)
		from = *coming;
	else
	{
		CBaseEntity *pSpawn = UTIL_FindEntityByClassname(nullptr, "info_player_deathmatch");
		if (!pSpawn)
			return false;
		from = pSpawn->pev->origin;
	}
	Vector line;
	m_lsCtSmokeTries++;
	m_lsCtSmokeAt = now + RANDOM_FLOAT(1.5f, 2.5f);
	if (!LsSiteWayIn(site, from, &line))
		return false;
	// (from the defenders' side of it, within a throw)
	float toLine = float((line - pev->origin).Length());
	if (toLine < 350.0f || toLine > 1300.0f || (site->m_center - pev->origin).Length2D() > (site->m_center - line).Length2D() + 250.0f
		|| TheCSBots()->IsInsideSmokeCloud(&line))
		return false;
	if (!LsPlanThrow(WEAPON_SMOKEGRENADE, line, 180.0f, &aim, &burst) || (!careless && LsSmokeBlinds(burst, false)))
		return false;
	s_teamAt = now;
	m_lsNadeBurst = burst;
	LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(6.0f, 12.0f));
	char note[80];
	Q_snprintf(note, sizeof(note), "ct smoke: %s (site %d at %.0f %.0f)", coming ? "a push" : "early", site->m_index, burst.x, burst.y);
	LsTraceNote(note);
	return true;
}
