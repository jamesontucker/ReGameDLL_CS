/*
*
*   Loner-Strike additions to the CZ bots: round tactics for bomb maps.
*   (cs_bot_ls.cpp has the rest; the same rules: bot_ls_fight, LsSolo / LsMatch for the mode, LsTrait
*   for each bot's own leanings. Each has its own cvar, 0: as before)
*
*   Traits used here (LsTrait): 900 its pistol-round buy, 901 keeps its smoke for the
*   bomb, 902 likes smokes, 903 throws one without a thought for teammates,
*   904 fakes defuses, 910+ the site it likes on this map (a T)
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_pistol_buy = { "bot_ls_pistol_buy", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t cv_bot_ls_ct_smoke = { "bot_ls_ct_smoke", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t cv_bot_ls_site_memory = { "bot_ls_site_memory", "1", FCVAR_SERVER, 1.0f, nullptr };
// (2: every time one could, whoever it is - tests)
cvar_t cv_bot_ls_fake_defuse = { "bot_ls_fake_defuse", "1", FCVAR_SERVER, 1.0f, nullptr };

void LsTacticsRegisterCVars()
{
	CVAR_REGISTER(&cv_bot_ls_pistol_buy);
	CVAR_REGISTER(&cv_bot_ls_ct_smoke);
	CVAR_REGISTER(&cv_bot_ls_site_memory);
	CVAR_REGISTER(&cv_bot_ls_fake_defuse);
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

// ---- where the Ts go (bot_ls_site_memory) -----------------------------------------------------
//
// Which site a round, without a person's call: still a guess for the CTs, but leaning (60/40 or so)
// to the one that's been working and away from one just lost twice, as a pub team does without anyone
// saying so. It fades over a few rounds, and starts over on a new map, a restart, a half or a swap. A
// better team reads it more; now and then one who clearly leads takes them to the site they like. A
// round a person called ("go b") counts for nothing here: the call is that round's and no more

static struct
{
	char map[64];
	float score[CCSBotManager::MAX_ZONES];		// how it's been going there, -1 to 1
	int lost[CCSBotManager::MAX_ZONES];			// times lost there, one after another
	int zones, tWins, ctWins;
	int planted;								// where the bomb went down this round (-1: nowhere)
	float at;
	int ts[MAX_CLIENTS];						// who the Ts were (user ids)
	int tCount;
} s_lsSites = { "", {}, {}, 0, 0, 0, -1, 0.0f, {}, 0 };

static void LsSitesForget()
{
	for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
	{
		s_lsSites.score[z] = 0.0f;
		s_lsSites.lost[z] = 0;
	}
}

void LsTSitePlanted(CBaseEntity *pPlanter)
{
	if (!TheCSBots() || !pPlanter)
		return;
	float best = 1e9f;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		Vector d = TheCSBots()->GetZone(z)->m_center - pPlanter->pev->origin;
		d.z *= 2.5f;	// (nuke's are one above the other)
		if (float(d.Length()) < best)
		{
			best = float(d.Length());
			s_lsSites.planted = z;
		}
	}
	CBasePlayer *pPlayer = pPlanter->IsPlayer() ? static_cast<CBasePlayer *>(pPlanter) : nullptr;
	if (pPlayer && pPlayer->IsBot())
		static_cast<CCSBot *>(pPlayer)->LsTraceNote(s_lsSites.planted == 0 ? "planted: site 0" : s_lsSites.planted == 1 ? "planted: site 1" : "planted");
}

int LsPickTSite(int last, bool counts)
{
	int zones = Q_min(TheCSBots()->GetZoneCount(), int(CCSBotManager::MAX_ZONES));
	int planted = s_lsSites.planted;
	s_lsSites.planted = -1;
	if (cv_bot_ls_site_memory.value <= 0.0f || zones < 2 || !CSGameRules() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB)
	{
		LsSitesForget();
		return RANDOM_LONG(0, Q_max(0, TheCSBots()->GetZoneCount() - 1));
	}

	// the Ts now; how many of the last round's are on the other side
	int swapped = 0, ts = 0;
	int ids[MAX_CLIENTS];
	float skill = 0.0f, best = 0.0f, second = 0.0f;
	int bots = 0;
	CCSBot *pLeader = nullptr;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || FNullEnt(pPlayer->pev))
			continue;
		int id = GETPLAYERUSERID(pPlayer->edict());
		if (pPlayer->m_iTeam == CT)
		{
			for (int k = 0; k < s_lsSites.tCount; k++)
				swapped += s_lsSites.ts[k] == id ? 1 : 0;
		}
		if (pPlayer->m_iTeam != TERRORIST)
			continue;
		if (ts < MAX_CLIENTS)
			ids[ts++] = id;
		if (!pPlayer->IsBot())
			continue;
		CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
		bots++;
		skill += pBot->LsSkill();
		int style = pBot->LsStyle();
		float lead = 0.4f * pBot->LsTeamwork() + 0.3f * pBot->LsSkill() + 0.3f * pBot->LsAggro()
			+ (style == LS_STYLE_OBJECTIVE ? 0.15f : style == LS_STYLE_LURKER || style == LS_STYLE_NINJA || style == LS_STYLE_CAMPER ? -0.2f : 0.0f);
		if (lead > best)
		{
			second = best;
			best = lead;
			pLeader = pBot;
		}
		else if (lead > second)
			second = lead;
	}
	int tWins = CSGameRules()->m_iNumTerroristWins, ctWins = CSGameRules()->m_iNumCTWins;
	bool fresh = Q_strcmp(s_lsSites.map, STRING(gpGlobals->mapname)) != 0 || gpGlobals->time < s_lsSites.at || zones != s_lsSites.zones
		|| tWins < s_lsSites.tWins || ctWins < s_lsSites.ctWins || (swapped > 0 && swapped * 2 >= s_lsSites.tCount);
	if (fresh)
		LsSitesForget();
	else
	{
		for (int z = 0; z < zones; z++)
		{
			s_lsSites.score[z] *= 0.7f;
			if (s_lsSites.score[z] > -0.2f)
				s_lsSites.lost[z] = 0;
		}
		int at = planted >= 0 && planted < zones ? planted : last;
		bool won = tWins > s_lsSites.tWins, lost = ctWins > s_lsSites.ctWins;
		if (counts && at >= 0 && at < zones && won != lost)
		{
			if (won)
			{
				s_lsSites.lost[at] = 0;
				s_lsSites.score[at] = Q_min(1.0f, s_lsSites.score[at] + (planted >= 0 ? 1.0f : 0.6f));
			}
			else
			{
				s_lsSites.lost[at]++;
				// (got the bomb down at least: not the site's fault)
				s_lsSites.score[at] -= planted >= 0 ? 0.2f : 0.5f;
				if (s_lsSites.lost[at] >= 2)
					s_lsSites.score[at] -= 0.4f;
				s_lsSites.score[at] = Q_max(-1.0f, s_lsSites.score[at]);
			}
		}
	}
	Q_strlcpy(s_lsSites.map, STRING(gpGlobals->mapname));
	s_lsSites.zones = zones;
	s_lsSites.tWins = tWins;
	s_lsSites.ctWins = ctWins;
	s_lsSites.at = gpGlobals->time;
	s_lsSites.tCount = ts;
	for (int k = 0; k < ts; k++)
		s_lsSites.ts[k] = ids[k];

	// (newer players hardly notice what worked)
	float reads = bots > 0 ? 0.3f + 0.9f * skill / float(bots) : 0.6f;
	if (LsMatch())
		reads = Q_max(reads, 0.9f);
	int taste = -1;
	if (pLeader && best > 0.5f && best - second > 0.06f && RANDOM_FLOAT(0.0f, 1.0f) < (LsMatch() ? 0.2f : 0.3f))
	{
		unsigned int map = 0;
		for (const char *c = s_lsSites.map; *c; c++)
			map = map * 31 + (unsigned char)*c;
		float most = -1.0f;
		for (int z = 0; z < zones; z++)
		{
			float like = pLeader->LsTrait(910 + z + 16 * (map % 4096));
			if (like > most)
			{
				most = like;
				taste = z;
			}
		}
	}
	float weight[CCSBotManager::MAX_ZONES], sum = 0.0f, top = 0.0f;
	for (int z = 0; z < zones; z++)
	{
		float lean = 0.45f * reads * s_lsSites.score[z] + (z == taste ? 0.4f : 0.0f);
		weight[z] = exp(lean);
		top = Q_max(top, weight[z]);
	}
	// (never a sure thing: no site under half as likely as the likeliest)
	for (int z = 0; z < zones; z++)
	{
		weight[z] = Q_max(weight[z], 0.5f * top);
		sum += weight[z];
	}
	float roll = RANDOM_FLOAT(0.0f, sum);
	int pick = 0;
	while (pick < zones - 1 && roll >= weight[pick])
		roll -= weight[pick++];
	if (pLeader)
	{
		char note[128];
		Q_snprintf(note, sizeof(note), "t site: %d of %d (%.0f%% score %.2f %.2f taste %d last %d counts %d fresh %d)", pick, zones, 100.0f * weight[pick] / sum,
			s_lsSites.score[0], s_lsSites.score[1], taste, last, counts ? 1 : 0, fresh ? 1 : 0);
		pLeader->LsTraceNote(note);
	}
	return pick;
}

// ---- a fake defuse (bot_ls_fake_defuse) -------------------------------------------------------
//
// A good CT alone on the bomb, with a T likely close by, now and then taps it, lets go and turns
// round with the gun up, to catch whoever comes to stop it; then defuses for real. Once a round, only
// with plenty of time: eight seconds over after the fake and the whole defuse, on the bomb's own
// clock, or it doesn't

// What the bomb's own clock and the bots' both leave (the shorter)
static float LsBombLeft()
{
	float left = TheCSBots()->GetBombTimeLeft();
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "grenade")) != nullptr)
	{
		CGrenade *pGrenade = static_cast<CGrenade *>(pEnt);
		if (pGrenade->m_bIsC4)
			left = Q_min(left, float(pGrenade->m_flC4Blow - gpGlobals->time));
	}
	return left;
}

const float LS_FAKE_SPARE = 8.0f;		// over after the real defuse
const float LS_FAKE_TAP = 0.8f;			// the tap, at most
const float LS_FAKE_HOLD = 2.6f;		// the wait, at most

void CCSBot::LsFakeDefuseBegins()
{
	m_lsFakePhase = 0;
	int round = LsRoundSerial();
	if (cv_bot_ls_fake_defuse.value <= 0.0f || !LsFight() || LsSolo() || !LsTeamGame() || m_iTeam != CT || m_lsFakeRound == round
		|| TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB || !TheCSBots()->IsBombPlanted() || LsOrderActive() || LsPuppetActive())
		return;
	int style = LsStyle();
	float skill = LsSkill();
	bool always = cv_bot_ls_fake_defuse.value >= 2.0f;
	if ((!always && (skill < 0.5f || style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)) || GetEnemiesRemaining() < 1
		|| IsEnemyVisible() || GetTimeSinceAttacked() < 2.0f || IsUsingKnife())
		return;
	float now = gpGlobals->time;
	// (a look round first takes its time too)
	float wait = Q_max(0.0f, m_lsCheckUntil - now);
	if (LsBombLeft() < (m_bHasDefuser ? 5.0f : 10.0f) + LS_FAKE_SPARE + LS_FAKE_TAP + LS_FAKE_HOLD + wait + 1.5f)
		return;
	// (a teammate here covers it, or would start on the bomb themselves)
	bool alone = true;
	LsForTeammates(this, [&](CBasePlayer *pPlayer) {
		if ((pPlayer->pev->origin - pev->origin).IsLengthLessThan(500.0f))
			alone = false;
	});
	if (!alone && !always)
		return;
	// a T likely near: heard or seen close by lately (and not the one it then killed), or the
	// bomb's only just down
	bool heard = IsNoiseHeard() && now - m_noiseTimestamp < 10.0f && (m_noisePosition - pev->origin).IsLengthLessThan(1400.0f);
	bool saw = GetTimeSinceLastSawEnemy() < 15.0f && GetEnemy() && GetEnemy()->IsAlive() && (GetLastKnownEnemyPosition() - pev->origin).IsLengthLessThan(1500.0f);
	bool justDown = CSGameRules() && CSGameRules()->m_iC4Timer - TheCSBots()->GetBombTimeLeft() < 18.0f;
	if (!heard && !saw && !justDown && !always)
		return;
	m_lsFakeRound = round;
	float lean = (style == LS_STYLE_NINJA || style == LS_STYLE_LURKER) ? 1.5f : style == LS_STYLE_CAREFUL ? 1.2f : style == LS_STYLE_OBJECTIVE ? 0.6f : 1.0f;
	float chance = Q_min(0.65f, (0.3f + 0.9f * (skill - 0.5f)) * lean * (0.4f + 1.2f * LsTrait(904)) * (heard || saw ? 1.0f : 0.6f));
	if (RANDOM_FLOAT(0.0f, 1.0f) >= chance && !always)
		return;
	m_lsFakePhase = 1;
	m_lsFakeUntil = 0.0f;
}

bool CCSBot::LsFakeDefuse()
{
	if (!m_lsFakePhase)
		return false;
	float now = gpGlobals->time;
	float takes = m_bHasDefuser ? 5.0f : 10.0f;
	if (m_lsFakePhase == 1)
	{
		// the tap: on it a moment (long enough for them to hear), then off
		if (!TheCSBots()->IsBombPlanted() || IsEnemyVisible() || GetTimeSinceAttacked() < 1.0f)
		{
			m_lsFakePhase = 0;
			return false;
		}
		if (TheCSBots()->GetBombDefuser() != this)
			return false;
		if (m_lsFakeUntil <= 0.0f)
			m_lsFakeUntil = now + RANDOM_FLOAT(0.4f, LS_FAKE_TAP);
		if (now < m_lsFakeUntil)
			return false;
		// (still the time for it: the hold, the bomb letting go of it, the whole defuse)
		if (LsBombLeft() < takes + LS_FAKE_SPARE + LS_FAKE_HOLD + 1.0f || GetEnemiesRemaining() < 1)
		{
			m_lsFakePhase = 0;
			return false;
		}
		m_lsFakePhase = 2;
		float secs = RANDOM_FLOAT(1.4f, LS_FAKE_HOLD);
		m_lsFakeUntil = now + secs;
		// where they'd come from: heard or seen there, else the busiest way in, else behind it
		Vector look;
		const LsAreaKnow *k = m_lastKnownArea ? LsKnow(m_lastKnownArea) : nullptr;
		CNavArea *way = (k && k->angleCount) ? LsKnowArea(k->angles[0].area) : nullptr;
		if (IsNoiseHeard() && now - m_noiseTimestamp < 10.0f)
			look = m_noisePosition + Vector(0, 0, HalfHumanHeight);
		else if (GetTimeSinceLastSawEnemy() < 15.0f)
			look = GetLastKnownEnemyPosition() + Vector(0, 0, HalfHumanHeight);
		else if (way)
			look = *way->GetCenter() + Vector(0, 0, HalfHumanHeight);
		else
		{
			float yaw = pev->v_angle.y + RANDOM_FLOAT(140.0f, 220.0f);
			look = pev->origin + Vector(BotCOS(yaw) * 400.0f, BotSIN(yaw) * 400.0f, HalfHumanHeight);
		}
		ClearLookAt();
		SetLookAt("Loner-Strike: checking", &look, PRIORITY_HIGH, secs);
		SetDisposition(OPPORTUNITY_FIRE);
		m_lsCheckUntil = m_lsObjUseAt = m_lsFakeUntil;
		LsWhy("fake defuse: let go");
		return true;
	}
	// waiting for them: till it's up, they hit it, or it's down to what the defuse needs
	if (now < m_lsFakeUntil && GetTimeSinceAttacked() > 0.4f && GetEnemiesRemaining() > 0 && LsBombLeft() > takes + LS_FAKE_SPARE - 1.0f)
		return true;
	m_lsFakePhase = 0;
	m_lsCheckUntil = m_lsObjUseAt = now;
	ClearLookAt();
	SetDisposition(SELF_DEFENSE);
	char note[64];
	Q_snprintf(note, sizeof(note), "fake defuse: now for real (%.1f s left, takes %.0f)", LsBombLeft(), takes);
	LsTraceNote(note);
	return false;
}
