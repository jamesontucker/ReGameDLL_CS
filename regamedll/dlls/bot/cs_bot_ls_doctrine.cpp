/*
*
*   Loner-Strike: era team doctrine (CS 1.6, 2003-2011) - the habits every real team shared, as small hooks into
*   the bots' own play (with or without a Tactics plan). Sources: the era playbook research
*   (tactics-research/COVERAGE.md rows save-ct-hopeless, save-t-postplant, eco-t-eco, time-execute).
*
*   bot_ls_doctrine  a sum of switches, 0 = all off (the bots as before); each switch is A/B tested on its own and
*                    only the ones that don't make the bots worse are in the default:
*                      1 CT post-plant save   2 T post-plant (round won: no chasing, out of the blast)
*                      4 eco flash            8 era T deadline (in by 0:45)
*                     16 pop flashes          32 info HEs and HE stacks
*                     64 early wallbang spam  128 spawn-based calls
*                    256 CT collapse / fall-back   512 exit-kill saves
*                   1024 fake-defuse tap       2048 retake vs eco
*                   4096 retake split by ways in   8192 retake regroup
*                  16384 exit-kill spots (real ones)   32768 retake vs eco: two angles, then wallbang
*                  65536 fake-defuse gate (skill, personality, not every round)
*                 131072 timed split / one-lane smoke + flash   262144 dust2 B retake call
*                    (16384-262144: the era demos' retakes and saves, from cs_bot_ls_retake_data.h - see the section
*                    at the end of this file)
*                    (A/B 2026-12-10: all four together made the CTs worse, T win 70% -> 77% over 120 rounds with
*                    no plans; split to find which)
*
*   - CT post-plant save: with the bomb down and the retake not on (two or fewer CTs against four or more Ts, or
*     no CT can get there and defuse in time, or two or three without a kit and little time to spare) the CTs
*     save together: each keeps its gun away from the bomb, nobody walks into the site alone while the others
*     save (cs_bot_ls_nades.cpp LsSaveCheck asks LsDoctrineCtSave).
*   - T post-plant: Ts already hold hiding spots round the planted site (stock GUARD_TICKING_BOMB +
*     LsHideNearBomb); once the round is won (no CT left can defuse in time) they stop going after CTs, shoot
*     only what shows itself, and pull back out of the blast early to keep their guns (LsDoctrineTick).
*   - Never a dry eco: on a save round a bot with the money for it keeps a flash (LsDoctrineEcoNade); the era's
*     eco rushes were flash-led, a dry rush almost never worked.
*   - Era timing: a T plan with no deadline of its own is "going in" by 0:45 left at the latest, else its else /
*     finish plan or normal play takes over (LsDoctrineDeadline; pistol and broke plans keep their own pace).
*   - Pop flashes (16): few lineups in the era - a flash for a corner went in short, popping right at the corner
*     as the thrower came round it, and he went in right after; no lobs from far back (LsDoctrinePopFlash, from
*     LsNadeUpdate's corner flash: it waits till the corner is close, then throws one that goes off just round it).
*   - Info HEs and HE stacks (32): early in the round a bot with an HE throws one over the wall onto the enemy's
*     way into its site, where they'd be about now (era HEs hurt through thin walls: d2 B tunnels, inferno roof,
*     nuke box); and when the enemy is heard rushing in, one throws at the choke and two more with HEs in reach
*     throw at the same spot inside three seconds (the stack) (LsDocInfoHe).
*   - Early wallbang spam (64): in the first 25 s a CT holding near the Ts' way into his site, hearing them or
*     expecting them there about now, puts a short burst through the cover they come past (the map knowledge's
*     wallbang spots when it has them; heard, any cover the gun goes through) - era map control for free
*     (d2 B car, upper tunnels) (LsDocWallbang; the spray itself is LsBangThrough / LsBangTick).
*   - Spawn-based calls (128): on some rounds with no plan and no person's call the Ts read their spawns - where
*     they stand this round puts one site nearer than it usually is - and go for a quick hit there (a rush call on
*     that site, LsTeamCall) (LsDocSpawnCall).
*   - CT collapse / fall-back (256): the era rule "if I shoot, we do x" - a CT at a site with three or more Ts on
*     him falls back to his nearest teammate instead of dying alone, and the two nearest CTs from the other site or
*     mid go over to it at once (LsDocCollapse).
*   - Exit-kill saves (512): a CT saving with the bomb down (switch 1's team save or the brain's own) doesn't
*     hide just anywhere: he waits on the Ts' way out of the site towards their spawn, out of the blast, reached
*     without crossing the site, for a straggler (d2: the AWP in T spawn on B tunnels); each saver his own spot
*     (LsDoctrineExitKill, from LsSaveCheck).
*   - Fake-defuse tap (1024): the last CT alive, on the bomb with time to spare and the Ts hidden (none seen for
*     a few seconds), starts the defuse and lets go half a second in - the sound draws the Ts out - then holds an
*     angle a few seconds before going back to it for real (LsDocFakeDefuse).
*   - Retake vs eco (2048): when the Ts ecoed or saved this round (a third or fewer of them with a primary when
*     the round got going) and the bomb is down, the CTs who can make it retake straight - no save, switch 1's or
*     the brain's own (LsDoctrineNoSave) - and those with HEs throw them onto the bomb, where the Ts sit, from
*     their way in before going in (LsDocRetakeNades).
*   - Retake split (4096): the site's ways in are read off the nav (where the walks out of it leave it); on a site
*     with two or more, the retaking CTs share them out by where each is (the nearest way not already taken by
*     more, and not one reached through the site), instead of the brain's own split by compass sides; on a
*     one-lane site the first CT near the lane smokes it off from the site and one flashes in before they enter
*     (LsDocRetakeSplit, LsDocRetakeNades).
*   - Retake regroup (8192): a CT on the retake who gets to the site's edge (600-1150 from the bomb) waits where
*     he is till a second CT is that close too - five seconds at most, less if the clock says go - then they go
*     in together, each with a flash throwing it in first (no far staging spot: that stack design lost its A/B)
*     (LsDocRetakeGroup, the flash in LsDocRetakeNades).
*
*/

#include "precompiled.h"

// (default: every switch that passed its own A/B and the combined one - dust2, no plans, $800, 120 rounds an arm,
// T win: combined 12221 68% vs 72% off; left out: 2 T post-plant (T -6), 64 early wallbang (CT -6), 4096 retake
// split (CT -12). 2026-12-13/14, the demos' retakes (vs 12221, same protocol, controls pooled: dust2 2 arms, inferno 3,
// nuke 3, train 1; CT side, round wins): in 16384 exit-kill spots (dust2 +0.5, nuke +1.6; inferno -5.4 over 240 r so
// inferno has no spots in the table and keeps 512's), 32768 retake vs eco (dust2 +3.9, inferno +0.7, nuke +0.7), 131072
// timed split (dust2 -0.4 over 240 r, inferno -1.9, nuke +1.6, train +3.3); all three together (192445): dust2 +4.8,
// inferno +6.2, nuke -2.6 over 240 r. Left out: 65536 fake-defuse gate (inferno -10.7 over 240 r - noise, it touched 4
// rounds - but over the line), 262144 dust2 B call (dust2 -5.3 over 240 r))
cvar_t cv_bot_ls_doctrine = { "bot_ls_doctrine", "192445", FCVAR_SERVER, 0.0f, nullptr };

void LsDoctrineRegister()
{
	CVAR_REGISTER(&cv_bot_ls_doctrine);
}

static float LsDoctrineCvar(const char *name)
{
	cvar_t *cv = CVAR_GET_POINTER(name);
	return cv ? cv->value : 0.0f;
}

// The era doctrine is competitive play: classic rounds (Quick play's classic and match modes, Career) only - the same
// test as yard-human's LsHumanMode (cs_bot_ls_human.cpp); keep the two alike. Off in every other mode the brain can
// tell: ZE/ZP, deathrun, Hide and Seek, surf/kz (bot_ls_fight 0), race, rides, soccer, Fun, jail, deathmatch-type
// modes (bot_deathmatch: CSDM, Gun Game, BR, ...), free-for-all, a scripted ls_mode (Studio modes, Base Builder, knife
// arena), one-gun modes (gm_weapons) and paintball (gm_nobomb). Logged once a map when it changes (LS_DOCTRINE).
static bool LsDoctrineMode()
{
	static float s_at = -1.0f;
	static bool s_on = false;
	static int s_logged = -1;
	if (gpGlobals->time == s_at)
		return s_on;
	s_at = gpGlobals->time;
	bool on = false;
	if (LsFight() && TheCSBots() && CSGameRules())
	{
		int scen = TheCSBots()->GetScenario();
		int kind = LsModeKind();
		on = (scen == CCSBotManager::SCENARIO_DEFUSE_BOMB || scen == CCSBotManager::SCENARIO_RESCUE_HOSTAGES)
			&& (kind == LSK_CLASSIC_STOCK || kind == LSK_CLASSIC_CUSTOM)
			&& !(LsSolo() || LsModeActs() || LsHnsOn() || LsRaceOn() || LsRideOn() || LsSjOn() || LsDrOn() || LsZpOn() || LsZeOn()
				|| CSGameRules()->IsFreeForAll())
			&& !(LsDoctrineCvar("bot_deathmatch") > 0.0f || LsDoctrineCvar("gm_weapons") > 0.0f || LsDoctrineCvar("gm_nobomb") > 0.0f
				|| LsDoctrineCvar("bot_ls_surf") > 0.0f || LsDoctrineCvar("bot_ls_deathrun") > 0.0f);
	}
	s_on = on;
	if (int(on) != s_logged && cv_bot_ls_doctrine.value > 0.0f)
	{
		s_logged = int(on);
		UTIL_LogPrintf("LS_DOCTRINE %s on %s (switches %d)\n", on ? "on" : "off", STRING(gpGlobals->mapname), int(cv_bot_ls_doctrine.value));
	}
	return on;
}

// One switch of the doctrine (LSD_*) on, in a bomb game in a classic mode
bool LsDoctrineOn(int bit)
{
	return (int(cv_bot_ls_doctrine.value) & bit) && TheCSBots() && CSGameRules()
		&& TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB && LsDoctrineMode();
}

// ---- shared bits ---------------------------------------------------------------------------------------------

// What a bot has done of the doctrine this round
struct LsDocBot
{
	int round = -1;
	bool infoTried = false;		// its info HE looked at (once a round: the throws take working out)
	bool stacked = false;		// its HE into the stack thrown
	bool bangRolled = false, bangHabit = false;	// spraying where they'd be, expected (rolled once a round)
	int bangs = 0;				// early wallbang bursts
	float bangAt = -100.0f;
	bool fellBack = false;		// called the collapse (once a round)
	float fallUntil = 0.0f;		// falling back to a teammate till then
	float collapseSeen = 0.0f;	// the collapse call it looked at
	int exitState = 0;			// exit-kill save: 0 not looked at, 1 going there / holding it, 2 none (the usual save)
	Vector exitSpot;
	int fake = 0;				// fake defuse: 0 not looked at, 1 tapping, 2 done, 3 not this round
	float fakeAt = 0.0f, fakeFor = 0.0f;
	bool retakeHe = false;		// its retake HE looked at
	bool wayPicked = false;		// its way into the site picked (or no need)
	bool laneSmokeTried = false, laneFlashTried = false;
	bool groupDone = false, groupWaited = false, groupFlash = false;	// the retake regroup: through, waited, its flash to throw
};
static LsDocBot s_docBot[MAX_CLIENTS + 1];

static LsDocBot &LsDocOf(CBasePlayer *me)
{
	int i = me->entindex();
	if (i < 0 || i > MAX_CLIENTS)
		i = 0;
	LsDocBot &d = s_docBot[i];
	if (d.round != LsRoundSerial())
	{
		d = LsDocBot();
		d.round = LsRoundSerial();
	}
	return d;
}

// ... and a side (0 T, 1 CT)
struct LsDocTeam
{
	int round = -1;
	bool infoHe = false;		// the side's info HE away
	Vector stackAt;				// an HE stack's choke
	float stackFrom = -100.0f;
	bool spawnCalled = false;	// the spawn call looked at
	float collapseAt = 0.0f;	// a CT's collapse call: when, which site, where he was, who
	int collapseZone = -1, collapseBy = 0;
	Vector collapsePos;
	int exitSavers = 0;			// CTs gone to exit-kill spots
	int ecoKnown = 0;			// the Ts' buy read: 0 not yet, 1 bought, 2 eco or save
	float retakeHeAt = -100.0f;	// the CTs' last retake HE
	int wayCount[4] = {};		// CTs sent in by each of the site's ways
	bool laneSmoked = false, laneFlashed = false;	// a one-lane site's retake smoke and flash
	float groupFirst = 0.0f;	// the retake regroup: the first at the site's edge, and the go
	bool groupGo = false;
};
static LsDocTeam s_docTeam[2];

static bool LsRtControls(CCSBot *me);		// (the retake section at the end of this file)
static float LsRtFakeOdds(CCSBot *me);
static void LsRtFaked(CCSBot *me);
static void LsRtLog(CBasePlayer *who, const char *what, const char *fmt, ...);

static LsDocTeam &LsDocTeamOf(int team)
{
	LsDocTeam &t = s_docTeam[team == CT ? 1 : 0];
	if (t.round != LsRoundSerial())
	{
		t = LsDocTeam();
		t.round = LsRoundSerial();
	}
	return t;
}

// The bomb site nearest a spot, within that far (-1: none)
static int LsDocZoneOf(const Vector &pos, float within)
{
	int best = -1;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		float d = float((TheCSBots()->GetZone(z)->m_center - pos).Length2D());
		if (d < within)
		{
			within = d;
			best = z;
		}
	}
	return best;
}

// A side's way from its spawn into a bomb site: the shortest path's area middles, the site end first, each with
// its walk from the site (side 0 the Ts' way, 1 the CTs'); worked out once a site a map
struct LsDocLane
{
	bool tried = false, ok = false;
	int n = 0;
	Vector p[160];
	float d[160];
};
static LsDocLane s_docLanes[2][CCSBotManager::MAX_ZONES];
static char s_docLaneMap[64] = "";

static const LsDocLane *LsDocLaneTo(int side, int zone)
{
	if (zone < 0 || zone >= CCSBotManager::MAX_ZONES || zone >= TheCSBots()->GetZoneCount())
		return nullptr;
	if (Q_strcmp(s_docLaneMap, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_docLaneMap, STRING(gpGlobals->mapname));
		for (int k = 0; k < 2; k++)
			for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
				s_docLanes[k][z].tried = s_docLanes[k][z].ok = false;
	}
	LsDocLane &L = s_docLanes[side][zone];
	if (!L.tried)
	{
		const CCSBotManager::Zone *site = TheCSBots()->GetZone(zone);
		CBaseEntity *pSpawn = UTIL_FindEntityByClassname(nullptr, side ? "info_player_start" : "info_player_deathmatch");
		CNavArea *from = pSpawn ? TheNavAreaGrid.GetNearestNavArea(&pSpawn->pev->origin) : nullptr;
		CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&site->m_center);
		// (tried for good once the map's nav is there to try it on)
		L.tried = from && to;
		L.n = 0;
		ShortestPathCost cost;
		if (from && to && from != to && NavAreaBuildPath(from, to, &site->m_center, cost))
		{
			float walk = 0.0f;
			Vector last = site->m_center;
			for (CNavArea *area = to; area && L.n < 160; area = area->GetParent())
			{
				Vector c = *area->GetCenter();
				walk += float((c - last).Length());
				last = c;
				L.p[L.n] = c;
				L.d[L.n] = walk;
				L.n++;
			}
			L.ok = L.n >= 2;
		}
	}
	return L.ok ? &L : nullptr;
}

// The walk from one spot to another on the nav (-1: no way)
static float LsDocWalk(const Vector &a, const Vector &b)
{
	CNavArea *from = TheNavAreaGrid.GetNearestNavArea(&a);
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&b);
	if (!from || !to)
		return -1.0f;
	if (from == to)
		return float((b - a).Length());
	ShortestPathCost cost;
	if (!NavAreaBuildPath(from, to, &b, cost))
		return -1.0f;
	float walk = 0.0f;
	for (CNavArea *area = to; area && area->GetParent(); area = area->GetParent())
		walk += float((*area->GetCenter() - *area->GetParent()->GetCenter()).Length());
	return walk;
}

// A bomb site's ways in: where the walks out of it leave it (some 650-750 units' walk from its middle, on ways that
// go on past 1100), close ones as one; the busiest four, once a site a map
struct LsDocWays
{
	bool tried = false;
	int n = 0;
	Vector p[4];
};
static LsDocWays s_docWays[CCSBotManager::MAX_ZONES];
static char s_docWaysMap[64] = "";

static const LsDocWays *LsDocWaysInto(int zone)
{
	if (zone < 0 || zone >= CCSBotManager::MAX_ZONES || zone >= TheCSBots()->GetZoneCount())
		return nullptr;
	if (Q_strcmp(s_docWaysMap, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_docWaysMap, STRING(gpGlobals->mapname));
		for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
			s_docWays[z] = LsDocWays();
	}
	LsDocWays &W = s_docWays[zone];
	if (W.tried)
		return &W;
	Vector center = TheCSBots()->GetZone(zone)->m_center;
	CNavArea *start = TheNavAreaGrid.GetNearestNavArea(&center);
	if (!start)
		return nullptr;
	W.tried = true;
	const int MAXE = 48;
	Vector entry[MAXE];
	int count[MAXE];
	int ne = 0;
	CNavArea::ClearSearchLists();
	start->SetParent(nullptr);
	start->SetTotalCost(0.0f);
	start->Mark();
	start->AddToOpenList();
	while (!CNavArea::IsOpenListEmpty())
	{
		CNavArea *area = CNavArea::PopOpenList();
		float c = area->GetTotalCost();
		if (c > 1100.0f)
		{
			// a way on out: back along it to where it leaves the site
			CNavArea *e = area;
			while (e->GetParent() && e->GetParent()->GetTotalCost() > 650.0f)
				e = e->GetParent();
			Vector at = *e->GetCenter();
			int k;
			for (k = 0; k < ne; k++)
			{
				if ((entry[k] - at).IsLengthLessThan(400.0f))
				{
					count[k]++;
					break;
				}
			}
			if (k == ne && ne < MAXE)
			{
				entry[ne] = at;
				count[ne++] = 1;
			}
			continue;
		}
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			int adjCount = area->GetAdjacentCount((NavDirType)dir);
			for (int i = 0; i < adjCount; i++)
			{
				CNavArea *adj = area->GetAdjacentArea((NavDirType)dir, i);
				if (adj->IsMarked())
					continue;
				adj->SetParent(area);
				adj->SetTotalCost(c + float((*adj->GetCenter() - *area->GetCenter()).Length()));
				adj->Mark();
				adj->AddToOpenList();
			}
		}
	}
	// the busiest, as far apart as ways in are
	for (int pick = 0; pick < 4; pick++)
	{
		int best = -1;
		for (int k = 0; k < ne; k++)
		{
			if (count[k] <= 0)
				continue;
			bool close = false;
			for (int m = 0; m < W.n && !close; m++)
				close = (W.p[m] - entry[k]).IsLengthLessThan(450.0f);
			if (close)
				count[k] = 0;
			else if (best < 0 || count[k] > count[best])
				best = k;
		}
		if (best < 0)
			break;
		W.p[W.n++] = entry[best];
		count[best] = 0;
	}
	return &W;
}

// The way from this bot to there keeps clear of the spot (a way in reached through the site isn't one)
static bool LsDocWayClear(CCSBot *me, const Vector &to, const Vector &avoid, float within)
{
	CNavArea *from = me->GetLastKnownArea();
	CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&to);
	if (!from || !area)
		return false;
	if (from == area)
		return true;
	ShortestPathCost cost;
	if (!NavAreaBuildPath(from, area, &to, cost))
		return false;
	for (CNavArea *a = area; a; a = a->GetParent())
	{
		if ((*a->GetCenter() - avoid).IsLengthLessThan(within))
			return false;
	}
	return true;
}

// Enemies heard running at it lately (LsHeard)
static int LsDocRushers(CCSBot *me, float secs)
{
	int n = 0;
	for (int i = 0; i < gpGlobals->maxClients && i < MAX_CLIENTS; i++)
	{
		if (me->m_lsRushHeardAt[i] > 0.0f && gpGlobals->time - me->m_lsRushHeardAt[i] < secs)
			n++;
	}
	return n;
}

// The planted bomb (false: none down)
static bool LsPlantedBomb(Vector *out)
{
	if (!TheCSBots()->IsBombPlanted())
		return false;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "grenade")) != nullptr)
	{
		if (static_cast<CGrenade *>(pEnt)->m_bIsC4)
		{
			*out = pEnt->pev->origin;
			return true;
		}
	}
	return false;
}

// The post-plant picture, worked out at most twice a second for everyone
struct LsPostPlant
{
	float at = -100.0f;
	int round = -1;
	bool planted = false;
	int cts = 0, ts = 0;
	bool kit = false;		// a CT alive with a kit
	float need = 1e9f;		// the soonest any CT alive could have it defused (s)
	float left = 0.0f;		// on the bomb's clock
	bool ctSave = false;	// the retake's not on
	bool tWon = false;		// no CT can make it
};
static LsPostPlant s_pp;

static const LsPostPlant &LsPostPlantNow()
{
	float now = gpGlobals->time;
	if (s_pp.round == LsRoundSerial() && now >= s_pp.at && now - s_pp.at < 0.5f)
		return s_pp;
	s_pp = LsPostPlant();
	s_pp.at = now;
	s_pp.round = LsRoundSerial();
	Vector bomb;
	if (!LsDoctrineOn(LSD_CTSAVE | LSD_TPOST) || !LsPlantedBomb(&bomb))
		return s_pp;
	s_pp.planted = true;
	s_pp.left = TheCSBots()->GetBombTimeLeft();
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive())
			continue;
		if (pPlayer->m_iTeam == TERRORIST)
			s_pp.ts++;
		else if (pPlayer->m_iTeam == CT)
		{
			s_pp.cts++;
			s_pp.kit |= pPlayer->m_bHasDefuser;
			// (walking there - a run with stops to clear, not a straight line - then the defuse)
			float need = float((pPlayer->pev->origin - bomb).Length2D()) / 200.0f + (pPlayer->m_bHasDefuser ? 5.0f : 10.0f) + 1.0f;
			s_pp.need = Q_min(s_pp.need, need);
		}
	}
	if (s_pp.cts == 0)
		return s_pp;
	s_pp.tWon = s_pp.need >= s_pp.left;
	bool defusing = TheCSBots()->GetBombDefuser() != nullptr;
	s_pp.ctSave = !defusing && (s_pp.tWon
		|| (s_pp.cts <= 2 && s_pp.ts >= 4)
		|| (s_pp.cts <= 3 && s_pp.ts >= s_pp.cts + 1 && !s_pp.kit && s_pp.need + 6.0f >= s_pp.left));
	return s_pp;
}

// The Ts on an eco or a save this round: a third or fewer with a primary once the round got going
static bool LsDocTEco()
{
	LsDocTeam &t = LsDocTeamOf(CT);
	if (t.ecoKnown == 0 && !CSGameRules()->IsFreezePeriod() && TheCSBots()->GetElapsedRoundTime() >= 3.0f)
	{
		int ts = 0, guns = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive() || pPlayer->m_iTeam != TERRORIST)
				continue;
			ts++;
			if (pPlayer->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT])
				guns++;
		}
		t.ecoKnown = (ts >= 2 && guns * 3 <= ts) ? 2 : 1;
	}
	return t.ecoKnown == 2;
}

// The CTs' call with the bomb down: save, not retake (asked by LsSaveCheck)
bool LsDoctrineCtSave()
{
	if (!LsDoctrineOn(LSD_CTSAVE))
		return false;
	const LsPostPlant &pp = LsPostPlantNow();
	// (against an eco's Ts the retake's on while there's time for it)
	if (LsDoctrineOn(LSD_RETAKEECO) && LsDocTEco() && !pp.tWon)
		return false;
	return pp.ctSave;
}

// The bomb down by an eco round's Ts and this CT can still get there and defuse: no save, a straight retake
bool LsDoctrineNoSave(CCSBot *me)
{
	return me->m_iTeam == CT && LsDoctrineOn(LSD_RETAKEECO) && TheCSBots()->IsBombPlanted() && LsDocTEco() && me->LsRetakeRush();
}

// A T plan with no deadline of its own: in by 0:45 left (0: leave it be)
float LsDoctrineDeadline(int team, bool pistolOrBroke, float deadline)
{
	if (deadline > 0.0f || team != TERRORIST || pistolOrBroke || !LsDoctrineOn(LSD_DEADLINE) || CSGameRules()->m_iRoundTime <= 60)
		return deadline;
	// (a plan taken on later than that - an else plan, a late call - keeps its own pace)
	float at = float(CSGameRules()->m_iRoundTime) - 45.0f;
	return TheCSBots()->GetElapsedRoundTime() < at - 10.0f ? at : deadline;
}

// On a save round: a flash kept, money allowing (LsBuyExtras)
void CCSBot::LsDoctrineEcoNade()
{
	if (!LsDoctrineOn(LSD_ECONADE) || !TheCSBots()->AllowGrenades() || LsHasNade(WEAPON_FLASHBANG) || m_iAccount < 1000)
		return;
	if (LsMatch() || RANDOM_FLOAT(0.0f, 1.0f) < 0.35f + 0.55f * LsUtility())
	{
		ClientCommand("flash");
		LsTraceNote("doctrine: a flash on the eco");
	}
}

// The doctrine's look at what to do, a few times a second (a fight, the save, the bomb: each switch's own checks)
void CCSBot::LsDoctrineTick()
{
	float now = gpGlobals->time;
	if (now < m_lsDoctrineAt || LsWeaponModeOn() || !TheCSBots())
		return;
	m_lsDoctrineAt = now + 0.25f;
	if (m_iTeam == TERRORIST)
	{
		LsDocTPost();
		LsDocSpawnCall();
	}
	else if (m_iTeam == CT)
	{
		// (the Ts' buy read early, while they all still have what they bought)
		if (LsDoctrineOn(LSD_RETAKEECO))
			LsDocTEco();
		LsDocWallbang();
		LsDocCollapse();
		LsDocFakeDefuse();
		LsDocRetakeSplit();
		LsDocRetakeGroup();
		LsRtTick();
	}
}

// Ts with the round won: no chasing, out of the blast in good time with the gun
void CCSBot::LsDocTPost()
{
	if (!LsDoctrineOn(LSD_TPOST))
		return;
	const LsPostPlant &pp = LsPostPlantNow();
	if (!pp.planted || !pp.tWon || IsAttacking())
		return;
	if (GetDisposition() == ENGAGE_AND_INVESTIGATE)
		SetDisposition(OPPORTUNITY_FIRE);
	Vector bomb;
	if (pp.left < 14.0f && !IsEscapingFromBomb() && LsPlantedBomb(&bomb) && (bomb - pev->origin).IsLengthLessThan(1600.0f))
	{
		LsWhy("doctrine: round won, out of the blast with the gun");
		EscapeFromBomb();
	}
}

// A pop flash for the corner ahead (LsNadeUpdate): 1 thrown, 2 not yet (the corner's still far: it waits to be
// at it, no lob from back here), 0 the usual corner flash decides
int CCSBot::LsDoctrinePopFlash(const Vector &corner, const Vector &beyond, float dist)
{
	if (!LsDoctrineOn(LSD_POPFLASH) || LsWeaponModeOn())
		return 0;
	if (dist >= 480.0f)
		return 2;
	float chance = LsMatch() ? 0.95f : LsNadeUse() * (GetNearbyFriendCount() > 0 ? 0.85f : 0.55f);
	if (RANDOM_FLOAT(0.0f, 1.0f) >= chance)
		return 0;
	// (just round the corner, where whoever holds it is looking)
	Vector eye = GetEyePosition();
	Vector dir = beyond - corner;
	dir.z = 0.0f;
	if (dir.NormalizeInPlace() < 1.0f)
		return 0;
	Vector past = corner + dir * 90.0f;
	float yaw0 = float(atan2f(past.y - eye.y, past.x - eye.x) * (180.0f / 3.14159265f));
	static const float yaws[] = { 0.0f, -8.0f, 8.0f, -16.0f, 16.0f, -28.0f, 28.0f };
	static const float pitches[] = { 10.0f, 5.0f, 0.0f, -5.0f, -10.0f, -18.0f };
	float bestScore = -1e9f, bestPitch = 0.0f, bestYaw = 0.0f;
	Vector best;
	bool found = false;
	TraceResult tr;
	for (float dy : yaws)
	{
		for (float pitch : pitches)
		{
			Vector at = LsNadeFlight(this, WEAPON_FLASHBANG, pitch, yaw0 + dy) + Vector(0, 0, 8.0f);
			float gap = float((at - past).Length());
			if (gap > 260.0f || (at - eye).IsLengthLessThan(200.0f))
				continue;
			UTIL_TraceLine(at, beyond, ignore_monsters, ignore_glass, edict(), &tr);
			if (tr.flFraction < 1.0f)
				continue;
			UTIL_TraceLine(eye, at, ignore_monsters, ignore_glass, edict(), &tr);
			float score = -gap - (tr.flFraction >= 1.0f ? 150.0f : 0.0f);
			if (score > bestScore)
			{
				bestScore = score;
				best = at;
				bestPitch = pitch;
				bestYaw = yaw0 + dy;
				found = true;
			}
		}
	}
	if (!found || !LsFlashSafe(best, false))
		return 0;
	UTIL_MakeVectors(Vector(bestPitch, bestYaw, 0.0f));
	Vector aim = eye + gpGlobals->v_forward * 300.0f;
	m_lsNadeBurst = best;
	LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(4.0f, 7.0f));
	// (and in right behind it)
	Hurry(2.5f);
	LsTraceNote("doctrine: pop flash at the corner");
	return 1;
}

// The doctrine's own throws, from LsNadeUpdate (its checks passed: not in a fight, a grenade to throw)
bool CCSBot::LsDoctrineNades()
{
	if (LsWeaponModeOn() || !TheCSBots())
		return false;
	if (LsDoctrineOn(LSD_INFOHE) && !TheCSBots()->IsBombPlanted() && LsHasNade(WEAPON_HEGRENADE) && LsDocInfoHe())
		return true;
	if (m_iTeam == CT && TheCSBots()->IsBombPlanted() && LsDoctrineOn(LSD_ECORETAKE | LSD_SPLITSYNC | LSD_D2BCALL) && LsRtNades())
		return true;
	if (m_iTeam == CT && TheCSBots()->IsBombPlanted() && LsDoctrineOn(LSD_RETAKEECO | LSD_RETAKESPLIT | LSD_RETAKEGROUP) && LsDocRetakeNades())
		return true;
	return false;
}

// A CT's nades on the way back to the planted bomb
bool CCSBot::LsDocRetakeNades()
{
	LsDocBot &d = LsDocOf(this);
	LsDocTeam &t = LsDocTeamOf(CT);
	float now = gpGlobals->time;
	Vector bomb, aim, burst;
	if (!LsPlantedBomb(&bomb))
		return false;
	float dist = float((bomb - pev->origin).Length());

	// against an eco: HEs onto the bomb, where they sit, before going in - one after another, from each way in
	// (switch 32768's two angles instead, when on)
	if (!d.retakeHe && !LsDoctrineOn(LSD_ECORETAKE) && LsHasNade(WEAPON_HEGRENADE) && LsDoctrineNoSave(this) && dist > 450.0f && dist < 1300.0f && now - t.retakeHeAt > 1.5f)
	{
		d.retakeHe = true;
		Vector toMe = pev->origin - bomb;
		toMe.z = 0.0f;
		toMe.NormalizeInPlace();
		Vector spots[2] = { bomb + Vector(0, 0, 20.0f), bomb + toMe * 220.0f + Vector(0, 0, 20.0f) };
		for (const Vector &spot : spots)
		{
			if (LsPlanThrow(WEAPON_HEGRENADE, spot, 250.0f, &aim, &burst) && LsHeSafe(this, burst))
			{
				t.retakeHeAt = now;
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(1.0f, 2.0f));
				LsTraceNote("doctrine: retake vs eco, an HE onto the bomb first");
				LsRtLog(this, "ecohe_old", nullptr);
				return true;
			}
		}
	}

	// the regroup's go: its flash in first
	if (d.groupFlash && LsRtControls(this))
		d.groupFlash = false;
	if (d.groupFlash)
	{
		d.groupFlash = false;
		Vector corner, beyond;
		if (!LsNadeCorner(&corner, &beyond))
		{
			Vector in = bomb - pev->origin;
			in.z = 0.0f;
			in.NormalizeInPlace();
			corner = pev->origin + in * 300.0f + Vector(0, 0, HalfHumanHeight);
			beyond = bomb + Vector(0, 0, HalfHumanHeight);
		}
		bool seen = true;
		if (LsHasNade(WEAPON_FLASHBANG) && LsPlanFlash(corner, beyond, &aim, &burst, &seen) && LsFlashSafe(burst, false))
		{
			m_lsNadeBurst = burst;
			LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(2.0f, 4.0f));
			LsTraceNote("doctrine: retake, in together - flash first");
			return true;
		}
	}

	// a one-lane site: the lane smoked off from the site, then one flash in, before they enter
	if (LsDoctrineOn(LSD_RETAKESPLIT) && LsRetakeRush())
	{
		const LsDocWays *ways = LsDocWaysInto(LsDocZoneOf(bomb, 1500.0f));
		if (ways && ways->n == 1)
		{
			Vector lane = ways->p[0];
			float toLane = float((lane - pev->origin).Length());
			bool outside = dist > float((bomb - lane).Length());
			if (outside && !t.laneSmoked && !d.laneSmokeTried && LsHasNade(WEAPON_SMOKEGRENADE) && toLane > 250.0f && toLane < 1000.0f)
			{
				d.laneSmokeTried = true;
				Vector in = bomb - lane;
				in.z = 0.0f;
				float len = in.NormalizeInPlace();
				Vector spot = lane + in * Q_min(350.0f, 0.5f * len) + Vector(0, 0, 20.0f);
				if (!TheCSBots()->IsInsideSmokeCloud(&spot) && LsPlanThrow(WEAPON_SMOKEGRENADE, spot, 200.0f, &aim, &burst))
				{
					t.laneSmoked = true;
					m_lsNadeBurst = burst;
					LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(1.5f, 3.0f));
					LsTraceNote("doctrine: retake, the one lane smoked off");
					return true;
				}
			}
			if (outside && !t.laneFlashed && !d.laneFlashTried && LsHasNade(WEAPON_FLASHBANG) && toLane > 200.0f && toLane < 700.0f)
			{
				d.laneFlashTried = true;
				bool seen = true;
				if (LsPlanFlash(lane + Vector(0, 0, HalfHumanHeight), bomb + Vector(0, 0, HalfHumanHeight), &aim, &burst, &seen) && LsFlashSafe(burst, false))
				{
					t.laneFlashed = true;
					m_lsNadeBurst = burst;
					LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(2.0f, 4.0f));
					Hurry(3.0f);
					LsTraceNote("doctrine: retake, a flash in down the lane");
					return true;
				}
			}
		}
	}
	return false;
}

// A retake on a site with more than one way in: each CT takes the nearest way the others haven't filled
void CCSBot::LsDocRetakeSplit()
{
	if (!LsDoctrineOn(LSD_RETAKESPLIT) || !TheCSBots()->IsBombPlanted())
		return;
	LsDocBot &d = LsDocOf(this);
	if (d.wayPicked || !LsRetakeRush() || !LsFree() || IsHiding())
		return;
	Vector bomb;
	if (!LsPlantedBomb(&bomb))
		return;
	d.wayPicked = true;
	// (close already: straight in)
	if ((bomb - pev->origin).IsLengthLessThan(1000.0f))
		return;
	const LsDocWays *ways = LsDocWaysInto(LsDocZoneOf(bomb, 1500.0f));
	if (!ways || ways->n < 2)
		return;
	LsDocTeam &t = LsDocTeamOf(CT);
	// the nearest ways first, a way already given more CTs counting as further; not one it would cross the site for
	int order[4] = { 0, 1, 2, 3 };
	float score[4];
	for (int k = 0; k < ways->n; k++)
		score[k] = float((ways->p[k] - pev->origin).Length()) + 700.0f * float(t.wayCount[k]);
	for (int a = 0; a < ways->n; a++)
		for (int b = a + 1; b < ways->n; b++)
			if (score[order[b]] < score[order[a]])
			{
				int tmp = order[a];
				order[a] = order[b];
				order[b] = tmp;
			}
	for (int a = 0; a < ways->n && a < 3; a++)
	{
		int k = order[a];
		if (!LsDocWayClear(this, ways->p[k], bomb, 450.0f))
			continue;
		t.wayCount[k]++;
		Vector to = ways->p[k];
		LsMoveToRoute(&to, FASTEST_ROUTE);
		Hurry(4.0f);
		LsWhy("doctrine: retake split - in by our own way");
		return;
	}
}

// An info HE over the wall onto the enemy's way in, early; an HE stack on a choke they're rushing through
bool CCSBot::LsDocInfoHe()
{
	LsDocBot &d = LsDocOf(this);
	LsDocTeam &t = LsDocTeamOf(m_iTeam);
	float now = gpGlobals->time;
	float elapsed = TheCSBots()->GetElapsedRoundTime();
	Vector aim, burst;

	// the stack: a teammate's HE just went at a choke they're rushing - this one's too, if it reaches
	if (!d.stacked && now - t.stackFrom < 3.0f)
	{
		float dist = float((t.stackAt - pev->origin).Length());
		if (dist > 400.0f && dist < 1300.0f)
		{
			d.stacked = true;
			if (LsPlanThrow(WEAPON_HEGRENADE, t.stackAt, 250.0f, &aim, &burst) && LsHeSafe(this, burst))
			{
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(1.0f, 2.0f));
				LsTraceNote("doctrine: HE stack, with the team's");
				return true;
			}
		}
	}

	// the enemy's way into the site it's at (a CT) or going for (a T)
	int zone = m_iTeam == CT ? LsDocZoneOf(pev->origin, 1800.0f) : LsNadeSite();
	if (zone < 0 && m_iTeam == TERRORIST && LsTSite())
		zone = LsDocZoneOf(LsTSite()->m_center, 100.0f);
	const LsDocLane *lane = LsDocLaneTo(m_iTeam == CT ? 0 : 1, zone);
	if (!lane)
		return false;
	TraceResult tr;

	// heard them rushing in early (two or more running at it): an HE at the choke they're in, and the stack's on
	if (!d.stacked && elapsed < 40.0f && LsDocRushers(this, 3.0f) >= 2 && IsNoiseHeard() && GetNoisePosition()
		&& gpGlobals->time - m_noiseTimestamp < 3.0f)
	{
		Vector heard = *GetNoisePosition();
		float dist = float((heard - pev->origin).Length());
		int at = -1;
		float bestGap = 450.0f;
		for (int i = 0; i < lane->n; i++)
		{
			float gap = float((lane->p[i] - heard).Length());
			if (gap < bestGap)
			{
				bestGap = gap;
				at = i;
			}
		}
		if (at >= 0 && dist > 450.0f && dist < 1300.0f)
		{
			d.stacked = true;
			Vector choke = lane->p[at] + Vector(0, 0, 20.0f);
			if (LsPlanThrow(WEAPON_HEGRENADE, choke, 250.0f, &aim, &burst) && LsHeSafe(this, burst))
			{
				t.stackAt = choke;
				t.stackFrom = now;
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(1.0f, 2.0f));
				LsTraceNote("doctrine: HE at the choke they're rushing (stack on)");
				return true;
			}
		}
	}

	// the info HE: one a side, early, over a wall onto where they'd be walking about now
	if (d.infoTried || t.infoHe || elapsed < 4.0f || elapsed > 22.0f)
		return false;
	d.infoTried = true;
	float chance = LsMatch() ? 0.85f : 0.3f + 0.5f * LsUtility();
	if (RANDOM_FLOAT(0.0f, 1.0f) >= chance)
		return false;
	float total = lane->d[lane->n - 1];
	float soon = 230.0f * (elapsed + 2.5f);		// (how far from their spawn they'd be when it goes off)
	Vector eye = GetEyePosition();
	int cand[3] = { 0, 0, 0 };
	float candGap[3] = { 1e9f, 1e9f, 1e9f };
	for (int i = 0; i < lane->n; i++)
	{
		float dist = float((lane->p[i] - pev->origin).Length());
		if (dist < 550.0f || dist > 1250.0f)
			continue;
		// (behind a wall: one it can see, it would just watch)
		UTIL_TraceLine(eye, lane->p[i] + Vector(0, 0, 48.0f), ignore_monsters, ENT(pev), &tr);
		if (tr.flFraction >= 1.0f)
			continue;
		float gap = fabsf((total - lane->d[i]) - soon);
		for (int k = 0; k < 3; k++)
		{
			if (gap < candGap[k])
			{
				for (int m = 2; m > k; m--)
				{
					cand[m] = cand[m - 1];
					candGap[m] = candGap[m - 1];
				}
				cand[k] = i;
				candGap[k] = gap;
				break;
			}
		}
	}
	for (int k = 0; k < 3 && candGap[k] < 1e8f; k++)
	{
		Vector spot = lane->p[cand[k]] + Vector(0, 0, 20.0f);
		if (LsPlanThrow(WEAPON_HEGRENADE, spot, 220.0f, &aim, &burst) && LsHeSafe(this, burst))
		{
			t.infoHe = true;
			m_lsNadeBurst = burst;
			LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(2.0f, 4.0f));
			LsTraceNote("doctrine: info HE over the wall onto their way in");
			return true;
		}
	}
	return false;
}

// Early on, a CT holding by the Ts' way in: a burst through the cover they come past, heard or expected
void CCSBot::LsDocWallbang()
{
	if (!LsDoctrineOn(LSD_WALLBANG) || TheCSBots()->IsBombPlanted())
		return;
	float now = gpGlobals->time;
	float elapsed = TheCSBots()->GetElapsedRoundTime();
	if (elapsed > 25.0f || IsAttacking() || IsEnemyVisible() || now < m_lsBangUntil || LsNadeBusy() || IsUsingLadder()
		|| pev->velocity.Length2D() > 60.0f || !LsBangGun(GetActiveWeapon()))
		return;
	LsDocBot &d = LsDocOf(this);
	if (d.bangs >= 2 || now - d.bangAt < 3.0f)
		return;
	const LsDocLane *lane = LsDocLaneTo(0, LsDocZoneOf(pev->origin, 1800.0f));
	if (!lane)
		return;
	bool heard = IsNoiseHeard() && GetNoisePosition() && now - m_noiseTimestamp < 2.5f
		&& (*GetNoisePosition() - pev->origin).IsLengthLessThan(1500.0f);
	if (!d.bangRolled)
	{
		d.bangRolled = true;
		d.bangHabit = LsKnows(LSK_WALLBANG_SPOTS) && RANDOM_FLOAT(0.0f, 1.0f) < (LsMatch() ? 0.8f : 0.4f + 0.35f * LsSkill());
	}
	if (!heard && !d.bangHabit)
		return;
	// the lane points it could put one through: out of sight behind cover, in the gun's reach; heard, the one
	// nearest the sound; expected, the one they'd be passing about now (a run from their spawn)
	Vector eye = GetEyePosition();
	float total = lane->d[lane->n - 1];
	int best[2] = { -1, -1 };
	float bestScore[2] = { 1e9f, 1e9f };
	TraceResult tr;
	for (int i = 0; i < lane->n; i++)
	{
		float dist = float((lane->p[i] - pev->origin).Length());
		if (dist < 250.0f || dist > 1400.0f)
			continue;
		float score;
		if (heard)
		{
			score = float((lane->p[i] - *GetNoisePosition()).Length());
			if (score > 400.0f)
				continue;
		}
		else
		{
			float due = (total - lane->d[i]) / 230.0f;
			if (elapsed < due - 2.0f || elapsed > due + 4.0f)
				continue;
			score = fabsf(elapsed - (due + 1.0f));
		}
		UTIL_TraceLine(eye, lane->p[i] + Vector(0, 0, 40.0f), ignore_monsters, ENT(pev), &tr);
		if (tr.flFraction >= 1.0f)
			continue;
		if (score < bestScore[0])
		{
			best[1] = best[0];
			bestScore[1] = bestScore[0];
			best[0] = i;
			bestScore[0] = score;
		}
		else if (score < bestScore[1])
		{
			best[1] = i;
			bestScore[1] = score;
		}
	}
	CNavArea *mine = GetLastKnownArea();
	for (int k = 0; k < 2; k++)
	{
		if (best[k] < 0)
			continue;
		Vector at = lane->p[best[k]];
		// (expected, not heard: only the spots it knows go through - the map knowledge's wallbang pairs)
		if (!heard)
		{
			CNavArea *there = TheNavAreaGrid.GetNearestNavArea(&at);
			if (!mine || !there || !LsWallbangKnown(mine, there, nullptr, nullptr))
				continue;
		}
		if (LsBangThrough(at + Vector(0, 0, 40.0f)))
		{
			d.bangs++;
			d.bangAt = now;
			LsTraceNote(heard ? "doctrine: early wallbang, heard them on their way in" : "doctrine: early wallbang where they'd be");
			return;
		}
	}
	// (nothing goes through from here: not again for a few seconds)
	d.bangAt = now;
}

// The Ts' spawns this round against the map's usual: the site they put nearer than it usually is, a quick hit there
static char s_docSpawnMap[64] = "";
static bool s_docSpawnBaseOk = false;
static float s_docSpawnBase[CCSBotManager::MAX_ZONES];

void CCSBot::LsDocSpawnCall()
{
	if (!LsDoctrineOn(LSD_SPAWNCALL) || CSGameRules()->IsFreezePeriod())
		return;
	LsDocTeam &t = LsDocTeamOf(TERRORIST);
	if (t.spawnCalled)
		return;
	t.spawnCalled = true;
	int zones = Q_min(TheCSBots()->GetZoneCount(), int(CCSBotManager::MAX_ZONES));
	if (zones < 2 || TheCSBots()->IsBombPlanted() || LsPlansActive(TERRORIST) || LsPlanSite(TERRORIST) >= 0 || LsTeamCalled(nullptr)
		|| TheCSBots()->GetElapsedRoundTime() > 6.0f)
		return;
	// (some rounds: the era's 60% prepared, 40% calls)
	if (RANDOM_FLOAT(0.0f, 1.0f) >= (LsMatch() ? 0.45f : 0.35f))
		return;
	// the usual: the walk to each site from the map's T spawns (a dozen of them, once a map)
	if (Q_strcmp(s_docSpawnMap, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_docSpawnMap, STRING(gpGlobals->mapname));
		s_docSpawnBaseOk = false;
		int count[CCSBotManager::MAX_ZONES] = {};
		for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
			s_docSpawnBase[z] = 0.0f;
		int spawns = 0;
		for (CBaseEntity *pSpawn = nullptr; (pSpawn = UTIL_FindEntityByClassname(pSpawn, "info_player_deathmatch")) != nullptr && spawns < 12; spawns++)
		{
			for (int z = 0; z < zones; z++)
			{
				float w = LsDocWalk(pSpawn->pev->origin, TheCSBots()->GetZone(z)->m_center);
				if (w >= 0.0f)
				{
					s_docSpawnBase[z] += w;
					count[z]++;
				}
			}
		}
		s_docSpawnBaseOk = true;
		for (int z = 0; z < zones; z++)
		{
			if (!count[z])
				s_docSpawnBaseOk = false;
			else
				s_docSpawnBase[z] /= float(count[z]);
		}
	}
	if (!s_docSpawnBaseOk)
		return;
	// this round's: from where the Ts stand now
	float now[CCSBotManager::MAX_ZONES] = {};
	int n = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive() || pPlayer->m_iTeam != TERRORIST)
			continue;
		bool ok = true;
		float w[CCSBotManager::MAX_ZONES];
		for (int z = 0; z < zones && ok; z++)
			ok = (w[z] = LsDocWalk(pPlayer->pev->origin, TheCSBots()->GetZone(z)->m_center)) >= 0.0f;
		if (!ok)
			continue;
		for (int z = 0; z < zones; z++)
			now[z] += w[z];
		n++;
	}
	if (n == 0)
		return;
	// the site this round's spawns favour most against the others, by more than a few steps
	int best = -1;
	float bestLead = 120.0f;
	for (int z = 0; z < zones; z++)
	{
		float lead = 1e9f;
		for (int o = 0; o < zones; o++)
		{
			if (o != z)
				lead = Q_min(lead, (now[o] / n - now[z] / n) - (s_docSpawnBase[o] - s_docSpawnBase[z]));
		}
		if (lead > bestLead)
		{
			bestLead = lead;
			best = z;
		}
	}
	if (best < 0)
		return;
	LsTeamCall(TheCSBots()->GetZone(best), true);
	LsTraceNote("doctrine: spawn call, a quick hit on the site our spawns favour");
}

// "If I shoot, we do x": three or more on a CT at his site - he falls back to the team, the nearest two come over
void CCSBot::LsDocCollapse()
{
	if (!LsDoctrineOn(LSD_COLLAPSE) || TheCSBots()->IsBombPlanted() || LsSolo())
		return;
	LsDocBot &d = LsDocOf(this);
	LsDocTeam &t = LsDocTeamOf(CT);
	float now = gpGlobals->time;

	// falling back: once with a teammate (or the time's up), fighting as usual again
	if (d.fallUntil > 0.0f)
	{
		bool withMate = false;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			if ((pPlayer->pev->origin - pev->origin).IsLengthLessThan(400.0f))
				withMate = true;
		});
		if (withMate || now > d.fallUntil)
		{
			d.fallUntil = 0.0f;
			SetDisposition(ENGAGE_AND_INVESTIGATE);
		}
		return;
	}

	// at a site with three or more on him (in sight, or running at him close by): the call
	int zone = LsDocZoneOf(pev->origin, 1000.0f);
	if (!d.fellBack && zone >= 0 && GetFriendsRemaining() > 0)
	{
		int on = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive() || pPlayer->m_iTeam != TERRORIST)
				continue;
			float dist = float((pPlayer->pev->origin - pev->origin).Length());
			if ((dist < 2000.0f && IsVisible(pPlayer)) || (dist < 800.0f && pPlayer->pev->velocity.Length2D() > 150.0f))
				on++;
		}
		if (on >= 3)
		{
			d.fellBack = true;
			t.collapseAt = now;
			t.collapseZone = zone;
			t.collapsePos = pev->origin;
			t.collapseBy = entindex();
			CBasePlayer *pMate = nullptr;
			float best = 3000.0f;
			LsForTeammates(this, [&](CBasePlayer *pPlayer) {
				float dist = float((pPlayer->pev->origin - pev->origin).Length());
				if (dist < best)
				{
					best = dist;
					pMate = pPlayer;
				}
			});
			// (one already by him: they hold it together)
			if (pMate && best > 450.0f && !LsOrderActive() && !LsPuppetActive() && !IsDefusingBomb())
			{
				Vector to = pMate->pev->origin;
				SetDisposition(SELF_DEFENSE);
				LsMoveToRoute(&to, SAFEST_ROUTE);
				Hurry(3.0f);
				d.fallUntil = now + 6.0f;
				LsWhy("doctrine: three on me - falling back to the team");
			}
			else
				LsTraceNote("doctrine: three on me - collapse called");
			return;
		}
	}

	// a teammate's call: the nearest two from the other site or mid go over to him
	if (t.collapseAt <= 0.0f || now - t.collapseAt > 4.0f || d.collapseSeen == t.collapseAt || t.collapseBy == entindex())
		return;
	d.collapseSeen = t.collapseAt;
	float mine = float((pev->origin - t.collapsePos).Length());
	if (zone == t.collapseZone || mine < 900.0f || mine > 4000.0f || !LsFree() || IsAttacking() || LsPlanStays())
		return;
	int closer = 0;
	LsForTeammates(this, [&](CBasePlayer *pPlayer) {
		if (pPlayer->entindex() == t.collapseBy)
			return;
		float dist = float((pPlayer->pev->origin - t.collapsePos).Length());
		if (dist < mine && dist >= 900.0f && LsDocZoneOf(pPlayer->pev->origin, 1000.0f) != t.collapseZone)
			closer++;
	});
	if (closer >= 2)
		return;
	CBasePlayer *pCaller = UTIL_PlayerByIndex(t.collapseBy);
	Vector to = (pCaller && pCaller->IsAlive()) ? pCaller->pev->origin : t.collapsePos;
	LsMoveToRoute(&to, FASTEST_ROUTE);
	Hurry(5.0f);
	LsWhy("doctrine: collapse - over to the site that's hit");
}

// A saving CT: a spot on the Ts' way out of the bombed site towards their spawn, out of the blast, that he gets to
// without crossing the site; each saver another one. True: that's where it saves (false: the usual save)
bool CCSBot::LsDoctrineExitKill()
{
	// (16384: a real save spot of the site first)
	if (LsDoctrineOn(LSD_EXITSPOTS) && LsRtExit())
		return true;
	if (!LsDoctrineOn(LSD_EXITKILL))
		return false;
	LsDocBot &d = LsDocOf(this);
	if (d.exitState == 2)
		return false;
	if (d.exitState == 1)
	{
		// (there or on its way: kept at it - a hide over, another)
		if (!IsHiding() && !IsMovingTo())
		{
			CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&d.exitSpot);
			if (area)
				Hide(area, LsTimeLeft() + 30.0f, 350.0f, true);
		}
		return true;
	}
	d.exitState = 2;
	Vector bomb;
	if (!LsPlantedBomb(&bomb))
		return false;
	const LsDocLane *lane = LsDocLaneTo(0, LsDocZoneOf(bomb, 1500.0f));
	CNavArea *mine = GetLastKnownArea();
	if (!lane || !mine)
		return false;
	LsDocTeam &t = LsDocTeamOf(CT);
	// (out along their way from the site: past the blast, not so far they'd be gone; the n-th saver further on)
	float from = 1600.0f + 350.0f * float(t.exitSavers);
	int tries = 0;
	for (int i = 0; i < lane->n && tries < 4; i++)
	{
		if (lane->d[i] < from || lane->d[i] > from + 1200.0f || (lane->p[i] - bomb).IsLengthLessThan(1500.0f))
			continue;
		CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&lane->p[i]);
		if (!area)
			continue;
		// the way there keeps clear of the bomb
		bool clear = true;
		ShortestPathCost cost;
		if (area != mine)
		{
			tries++;
			if (!NavAreaBuildPath(mine, area, &lane->p[i], cost))
				continue;
			for (CNavArea *a = area; a && clear; a = a->GetParent())
				clear = (*a->GetCenter() - bomb).IsLengthGreaterThan(800.0f);
		}
		if (!clear)
			continue;
		d.exitState = 1;
		d.exitSpot = lane->p[i];
		t.exitSavers++;
		Hide(area, LsTimeLeft() + 30.0f, 350.0f, true);
		LsWhy("doctrine: saving on the Ts' way out (exit kill)");
		LsRtLog(this, "exit_old", "at=%.0f,%.0f", d.exitSpot.x, d.exitSpot.y);
		return true;
	}
	return false;
}

// The last CT on the bomb, the Ts hidden: a tap of the defuse to bring them out, then the gun
void CCSBot::LsDocFakeDefuse()
{
	if (!LsDoctrineOn(LSD_FAKEDEFUSE) || !TheCSBots()->IsBombPlanted())
		return;
	LsDocBot &d = LsDocOf(this);
	float now = gpGlobals->time;
	if (d.fake == 1)
	{
		if (!IsDefusingBomb())
		{
			d.fake = 2;
			return;
		}
		if (now - d.fakeAt < d.fakeFor)
			return;
		d.fake = 2;
		// let go: an angle held where they'd come from, a few seconds, then the defuse for real (the brain's own)
		float secs = RANDOM_FLOAT(3.0f, 5.0f);
		Hide(GetLastKnownArea(), secs, 200.0f, true);
		Vector look;
		if (IsNoiseHeard() && GetNoisePosition() && now - m_noiseTimestamp < 8.0f)
			look = *GetNoisePosition() + Vector(0, 0, HalfHumanHeight);
		else
			look = GetLastKnownEnemyPosition() + Vector(0, 0, HalfHumanHeight);
		SetLookAt("Loner-Strike: after the fake defuse", &look, PRIORITY_HIGH, secs);
		LsWhy("doctrine: fake defuse - let go, waiting for them to show");
		return;
	}
	if (d.fake != 0 || !IsDefusingBomb() || !m_bIsDefusing)
		return;
	d.fake = 3;
	if (GetFriendsRemaining() > 0 || GetEnemiesRemaining() == 0 || IsEnemyVisible() || GetTimeSinceLastSawEnemy() < 3.0f
		|| TheCSBots()->GetBombTimeLeft() < (m_bHasDefuser ? 5.0f : 10.0f) + 10.0f)
		return;
	// (65536: only one who knows the trick, by who he is, not round after round)
	bool gated = LsDoctrineOn(LSD_FAKEGATE);
	float odds = gated ? LsRtFakeOdds(this) : (LsMatch() ? 0.75f : 0.2f + 0.5f * LsSkill());
	if (RANDOM_FLOAT(0.0f, 1.0f) >= odds)
	{
		LsRtLog(this, "fake_skip", "odds=%.2f gate=%d ts=%d", odds, int(gated), GetEnemiesRemaining());
		return;
	}
	d.fake = 1;
	d.fakeAt = now;
	d.fakeFor = RANDOM_FLOAT(0.4f, 0.8f);
	LsRtFaked(this);
	LsTraceNote("doctrine: fake defuse tap");
	LsRtLog(this, "fake_tap", "odds=%.2f gate=%d ts=%d skill=%.2f", odds, int(gated), GetEnemiesRemaining(), LsSkill());
}

// A retake: at the site's edge, a short wait for a second CT, then in together
void CCSBot::LsDocRetakeGroup()
{
	// (the timed split or the dust2 B call has this round's retake: it waits at the ways' stacks instead)
	if (!LsDoctrineOn(LSD_RETAKEGROUP) || !TheCSBots()->IsBombPlanted() || LsRtSplitsHere())
		return;
	LsDocBot &d = LsDocOf(this);
	bool holding = LsPuppetActive() && FStrEq(m_lsPuppet.holdTag, "ld");
	Vector bomb;
	if (d.groupDone || !LsPlantedBomb(&bomb))
		return;
	if (!LsRetakeRush() || IsDefusingBomb() || GetFriendsRemaining() == 0 || IsAttacking() || (!LsFree() && !holding))
		return;
	float dist = float((bomb - pev->origin).Length());
	if (dist > 1150.0f)
		return;
	// (in already: nothing to wait for)
	if (dist < 600.0f && !holding)
	{
		d.groupDone = true;
		return;
	}
	LsDocTeam &t = LsDocTeamOf(CT);
	float now = gpGlobals->time;
	if (!t.groupGo)
	{
		int near = 1;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			if ((pPlayer->pev->origin - bomb).IsLengthLessThan(1250.0f))
				near++;
		});
		if (t.groupFirst <= 0.0f)
			t.groupFirst = now;
		float takes = m_bHasDefuser ? 5.0f : 10.0f;
		if (near >= 2 || now - t.groupFirst > 5.0f || TheCSBots()->GetBombTimeLeft() < dist / 230.0f + takes + 8.0f)
			t.groupGo = true;
	}
	if (!t.groupGo)
	{
		// standing where it is (anything happening - a sound close by, a shot - ends the hold)
		m_lsPuppet.any = true;
		m_lsPuppet.holdUntil = now + 0.6f;
		Q_strlcpy(m_lsPuppet.holdTag, "ld");
		if (!d.groupWaited)
		{
			d.groupWaited = true;
			LsWhy("doctrine: retake - waiting at the site's edge for a second");
			LsRtLog(this, "group_wait", nullptr);
		}
		return;
	}
	d.groupDone = true;
	if (holding)
		m_lsPuppet.holdUntil = 0.0f;
	d.groupFlash = LsHasNade(WEAPON_FLASHBANG);
	Hurry(4.0f);
	if (d.groupWaited)
		LsWhy("doctrine: retake - in together");
}

// ---- retakes and saves the way the era's teams played them (16384-262144) ----------------------------------------
//
// From the real era demos (tactics-research DEMOS-ANALYSIS, 18k rounds; tools/retake_mine.py + retake_table.py make
// cs_bot_ls_retake_data.h): where retaking CTs came in from and stacked, where their flashes popped and smokes went,
// where they put HEs against eco Ts, where the Ts sat after the plant, where saving CTs stood at the blast and whom they
// shot from there. Maps without a table use what the nav says (the ways in read off it, the Ts' way out).
//
//  16384 exit-kill spots: a saving CT takes one of the real save spots of that site - out of the blast, reached without
//        crossing the site, its own - and watches the way the Ts were shot from there (dust2: the AWP in T spawn on
//        the B tunnels); else switch 512's spot
//  32768 retake vs eco: the CTs with HEs stop just out of sight, wait a moment for a second one on another side, and put
//        them onto the Ts' post-plant spots from both angles together, then a burst through the cover they sit
//        behind, then in (in place of switch 2048's HE onto the bomb)
//  65536 fake-defuse gate: switch 1024's tap only by a player who knows the trick (skill), more by the patient and
//        tricky, hardly by rushers, and not round after round (the Ts learn it)
// 131072 timed split: on a site with two or more ways in, the retaking CTs share the real ways out, each goes to its
//        way's stack spot, they wait for each other (a few seconds at most, less on the clock), then go together:
//        a flash from each way popping as they come round, a smoke on the post-plant lane now and then; a one-lane
//        site: the lane smoked, all at the one stack, one big flash, in together
// 262144 dust2 B call: mid through the window with a flash, spawn through B doors, at once (its own call: on with the
//        switch even when 131072 is off)

struct LsRtPt
{
	const char *map;
	char site, kind;
	int n;
	float x, y, z;
	const char *label;
};
#include "cs_bot_ls_retake_data.h"

static Vector LsRtVec(const LsRtPt *p)
{
	return Vector(p->x, p->y, p->z);
}

// The table's site letter for each of this map's bomb sites (0: not in the table), once a map
static char s_rtMap[64] = "";
static char s_rtSite[CCSBotManager::MAX_ZONES];

static char LsRtSiteOf(int zone)
{
	if (zone < 0 || zone >= CCSBotManager::MAX_ZONES || zone >= TheCSBots()->GetZoneCount())
		return 0;
	if (Q_strcmp(s_rtMap, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_rtMap, STRING(gpGlobals->mapname));
		for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
		{
			s_rtSite[z] = 0;
			if (z >= TheCSBots()->GetZoneCount())
				continue;
			const Vector &c = TheCSBots()->GetZone(z)->m_center;
			float best = 1300.0f;
			for (const LsRtPt &p : s_rtPts)
			{
				if (p.kind != 'C' || Q_stricmp(p.map, s_rtMap) != 0)
					continue;
				float d = float((Vector(p.x, p.y, p.z) - c).Length2D());
				if (d < best)
				{
					best = d;
					s_rtSite[z] = p.site;
				}
			}
		}
	}
	return s_rtSite[zone];
}

// The table's points of one kind for a site, in the table's order (most rounds first)
static int LsRtPoints(int zone, char kind, const LsRtPt **out, int max)
{
	char site = LsRtSiteOf(zone);
	int n = 0;
	if (!site)
		return 0;
	for (const LsRtPt &p : s_rtPts)
	{
		if (n < max && p.kind == kind && p.site == site && Q_stricmp(p.map, s_rtMap) == 0)
			out[n++] = &p;
	}
	return n;
}

// A behavior line in the server log (the A/B counts): LS_RT <what> <who> <detail>
static void LsRtLog(CBasePlayer *who, const char *what, const char *fmt = nullptr, ...)
{
	char detail[200] = "";
	if (fmt)
	{
		va_list ap;
		va_start(ap, fmt);
		Q_vsnprintf(detail, sizeof(detail), fmt, ap);
		va_end(ap);
	}
	UTIL_LogPrintf("LS_RT %s \"%s\" %s\n", what, who ? STRING(who->pev->netname) : "-", detail);
}

// What a CT has done of these this round
struct LsRtBot
{
	int round = -1;
	int exit = 0;				// exit-kill spot: 0 not looked at, 1 going there / holding it, 2 none in the table
	Vector exitAt, exitLook;
	bool exitThere = false, exitLooks = false;
	float exitFrags = 0.0f;
	int eco = 0;				// eco HEs: 0 not looked at, 1 ready (waiting for the go), 2 throw now, 3 thrown, 4 none
	Vector ecoTarget;
	float ecoAt = 0.0f, ecoBangFrom = 0.0f;
	int ecoBangs = 0;
	int way = -1;				// the timed split: its way in
	int phase = 0;				// 0 not looked at, 1 to the stack spot, 2 there, 3 going in soon, 4 in (left to the brain), 5 no part
	float phaseAt = 0.0f, goIn = 0.0f, moveAt = 0.0f;
	bool flashNow = false, smokeNow = false;
};
static LsRtBot s_rtBot[MAX_CLIENTS + 1];

static LsRtBot &LsRtOf(CBasePlayer *me)
{
	int i = me->entindex();
	if (i < 0 || i > MAX_CLIENTS)
		i = 0;
	LsRtBot &d = s_rtBot[i];
	if (d.round != LsRoundSerial())
	{
		d = LsRtBot();
		d.round = LsRoundSerial();
	}
	return d;
}

// ... and the CTs as a team
struct LsRtTeam
{
	int round = -1;
	bool plantLogged = false;
	Vector exitTaken[8];
	int exitN = 0;
	// eco HEs
	int ecoReady = 0;
	float ecoFirst = 0.0f, ecoGoAt = 0.0f;
	bool ecoGo = false;
	Vector ecoFrom[6], ecoAt[6];
	// the timed split
	bool waysDone = false, call = false, oneLane = false;
	int zone = -1, nWays = 0;
	Vector stage[4], entry[4], flash[4], smoke;
	bool hasSmoke = false;
	const char *label[4] = {};
	int assigned[4] = {};
	bool flashed[4] = {};
	bool smoked = false;
	float firstThere = 0.0f, goAt = 0.0f, checkAt = 0.0f;
	bool go = false;
};
static LsRtTeam s_rtTeam;

static LsRtTeam &LsRtTeamNow()
{
	if (s_rtTeam.round != LsRoundSerial())
	{
		s_rtTeam = LsRtTeam();
		s_rtTeam.round = LsRoundSerial();
	}
	return s_rtTeam;
}

static int LsRtNear(const LsRtPt **pts, int n, const Vector &to)
{
	int best = -1;
	float bd = 1e9f;
	for (int i = 0; i < n; i++)
	{
		float d = float((LsRtVec(pts[i]) - to).Length2D());
		if (d < bd)
		{
			bd = d;
			best = i;
		}
	}
	return best;
}

// On the nav, near enough to stand on
static CNavArea *LsRtArea(const Vector &p)
{
	CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&p);
	if (!a)
		return nullptr;
	Vector c;
	a->GetClosestPointOnArea(&p, &c);
	return (c - p).Length2D() < 200.0f && fabsf(c.z - p.z) < 120.0f ? a : nullptr;
}

// ---- 16384 exit-kill spots ----

// A saving CT (from LsDoctrineExitKill): 1 at / on its way to a real save spot, 0 none fits (the generic spot may try)
int CCSBot::LsRtExit()
{
	LsRtBot &d = LsRtOf(this);
	if (d.exit == 2)
		return 0;
	if (d.exit == 1)
	{
		if (!d.exitThere && (d.exitAt - pev->origin).IsLengthLessThan(120.0f))
		{
			d.exitThere = true;
			d.exitFrags = pev->frags;
			LsRtLog(this, "exit_there", "at=%.0f,%.0f", d.exitAt.x, d.exitAt.y);
		}
		// (there: eyes on the Ts' way out; on its way or pushed off it: back there)
		if (d.exitThere && d.exitLooks && !IsAttacking() && !IsEnemyVisible())
			SetLookAt("Loner-Strike: exit kill", &d.exitLook, PRIORITY_MEDIUM, 1.5f);
		if (!IsHiding() && !IsMovingTo())
			Hide(&d.exitAt, LsTimeLeft() + 30.0f, true);
		if (d.exitThere && pev->frags > d.exitFrags)
		{
			LsRtLog(this, "exit_kill", "frags=%.0f", pev->frags - d.exitFrags);
			d.exitFrags = pev->frags;
		}
		return 1;
	}
	d.exit = 2;
	Vector bomb;
	if (!LsPlantedBomb(&bomb))
		return 0;
	// (knowing where to save for the exit kill is a player who knows the map: nearly every good one, a newer one now
	// and then - the rest just hide out of the blast)
	if (RANDOM_FLOAT(0.0f, 1.0f) >= (LsMatch() ? 0.95f : 0.2f + 0.75f * LsSkill()))
		return 0;
	int zone = LsDocZoneOf(bomb, 1500.0f);
	const LsRtPt *spots[8], *looks[8];
	int ns = LsRtPoints(zone, 'E', spots, 8), nl = LsRtPoints(zone, 'L', looks, 8);
	CNavArea *mine = GetLastKnownArea();
	if (!ns || !mine)
		return 0;
	const LsDocLane *lane = LsDocLaneTo(0, zone);
	int nlane = lane ? lane->n : 0;
	LsRtTeam &t = LsRtTeamNow();
	bool sniper = LsGunClass(this) == LSG_SNIPER;
	float left = TheCSBots()->GetBombTimeLeft();
	int best = -1;
	float bestScore = -1e9f;
	Vector bestLook;
	bool bestLooks = false;
	TraceResult tr;
	for (int i = 0; i < ns; i++)
	{
		Vector at = LsRtVec(spots[i]);
		// (out of the blast's reach, not a teammate's, on the nav)
		if ((at - bomb).IsLengthLessThan(1750.0f))
			continue;
		bool taken = false;
		for (int k = 0; k < t.exitN && !taken; k++)
			taken = (t.exitTaken[k] - at).IsLengthLessThan(450.0f);
		CNavArea *area = LsRtArea(at);
		if (taken || !area)
			continue;
		// the way there keeps clear of the bomb (not through the site, not past the Ts on it)
		float walk = 0.0f;
		if (area != mine)
		{
			ShortestPathCost cost;
			if (!NavAreaBuildPath(mine, area, &at, cost))
				continue;
			bool clear = true;
			for (CNavArea *a = area; a && clear; a = a->GetParent())
			{
				clear = (*a->GetCenter() - bomb).IsLengthGreaterThan(800.0f);
				if (a->GetParent())
					walk += float((*a->GetCenter() - *a->GetParent()->GetCenter()).Length());
			}
			if (!clear)
				continue;
		}
		// what it watches from there: where saving CTs shot Ts from such spots, else the Ts' way between the site and
		// their spawn (out of the blast), in its sight
		Vector eye = at + Vector(0, 0, 28.0f), look;
		bool sees = false;
		float sightLen = 0.0f;
		for (int k = 0; k < nl + nlane && !sees; k++)
		{
			Vector p = (k < nl ? LsRtVec(looks[k]) : lane->p[k - nl] + Vector(0, 0, 36.0f)) + Vector(0, 0, 20.0f);
			if (k >= nl && (p - bomb).IsLengthLessThan(1750.0f))
				continue;
			float len = float((p - eye).Length());
			if (len < 250.0f || len > 3500.0f)
				continue;
			UTIL_TraceLine(eye, p, ignore_monsters, ignore_glass, nullptr, &tr);
			if (tr.flFraction >= 1.0f)
			{
				sees = true;
				look = p;
				sightLen = len;
			}
		}
		// (the real ones first, a short walk, there before it's over; an AWP wants a long look)
		float score = 300.0f * logf(1.0f + float(spots[i]->n)) - walk * 0.6f + (sees ? 350.0f : 0.0f)
			+ (sniper && sightLen > 900.0f ? 400.0f : 0.0f) - (walk / 240.0f > left + 6.0f ? 600.0f : 0.0f);
		if (score > bestScore)
		{
			bestScore = score;
			best = i;
			bestLook = look;
			bestLooks = sees;
		}
	}
	if (best < 0)
		return 0;
	d.exit = 1;
	d.exitAt = LsRtVec(spots[best]);
	d.exitLook = bestLook;
	d.exitLooks = bestLooks;
	if (t.exitN < 8)
		t.exitTaken[t.exitN++] = d.exitAt;
	Hide(&d.exitAt, LsTimeLeft() + 30.0f, true);
	LsWhy("doctrine: saving at a real exit-kill spot");
	LsRtLog(this, "exit_spot", "site=%c spot=%s n=%d looks=%d awp=%d", LsRtSiteOf(zone), spots[best]->label, spots[best]->n, int(bestLooks), int(sniper));
	return 1;
}

// ---- 32768 retake vs eco ----

void CCSBot::LsRtEco()
{
	LsRtBot &d = LsRtOf(this);
	if (d.eco >= 2 || !LsDoctrineOn(LSD_ECORETAKE) || !LsDocTEco())
		return;
	Vector bomb;
	if (!LsPlantedBomb(&bomb))
		return;
	LsRtTeam &t = LsRtTeamNow();
	float now = gpGlobals->time;
	float dist = float((bomb - pev->origin).Length());
	if (d.eco == 0)
	{
		if (!LsRetakeRush() || !LsHasNade(WEAPON_HEGRENADE) || dist > 1400.0f || dist < 450.0f || IsAttacking() || IsEnemyVisible())
			return;
		d.eco = 4;
		// (a player who uses grenades: nearly every good one; a newer one now and then)
		float chance = LsMatch() ? 0.9f : 0.3f + 0.6f * LsUtility();
		if (RANDOM_FLOAT(0.0f, 1.0f) >= chance)
			return;
		// the Ts' post-plant spots round this bomb: where real CTs put HEs against eco Ts, then where Ts sat; one the
		// team hasn't covered, not in its own sight (they hide behind something), that it can reach with a throw
		int zone = LsDocZoneOf(bomb, 1500.0f);
		const LsRtPt *he[8], *th[8];
		int nh = LsRtPoints(zone, 'H', he, 8), nt = LsRtPoints(zone, 'T', th, 8);
		Vector cand[16];
		int nc = 0;
		for (int i = 0; i < nh && nc < 16; i++)
			cand[nc++] = LsRtVec(he[i]);
		for (int i = 0; i < nt && nc < 16; i++)
			cand[nc++] = LsRtVec(th[i]);
		if (!nc)
		{
			// (no table: round the bomb on the side away from it - where Ts holding it from cover would be)
			Vector away = bomb - pev->origin;
			away.z = 0.0f;
			away.NormalizeInPlace();
			cand[nc++] = bomb + Vector(0, 0, 20.0f);
			cand[nc++] = bomb + away * 250.0f + Vector(0, 0, 20.0f);
		}
		Vector eye = GetEyePosition(), aim, burst;
		TraceResult tr;
		for (int pass = 0; pass < 2; pass++)
		{
			for (int i = 0; i < nc; i++)
			{
				Vector c = cand[i];
				if ((c - bomb).IsLengthGreaterThan(1000.0f))
					continue;
				bool covered = false;
				for (int k = 0; k < t.ecoReady && k < 6 && !covered; k++)
					covered = (t.ecoAt[k] - c).IsLengthLessThan(250.0f);
				if (covered && pass == 0)
					continue;
				UTIL_TraceLine(eye, c + Vector(0, 0, 30.0f), ignore_monsters, ENT(pev), &tr);
				if (tr.flFraction >= 1.0f && pass == 0)
					continue;
				if (!LsPlanThrow(WEAPON_HEGRENADE, c, 260.0f, &aim, &burst) || !LsHeSafe(this, burst))
					continue;
				d.eco = 1;
				d.ecoTarget = c;
				d.ecoAt = now;
				if (t.ecoReady < 6)
				{
					t.ecoFrom[t.ecoReady] = pev->origin;
					t.ecoAt[t.ecoReady] = c;
				}
				if (!t.ecoReady++)
					t.ecoFirst = now;
				LsWhy("doctrine: retake vs eco - HE ready, waiting for a second angle");
				pass = 2;
				break;
			}
		}
		return;
	}
	// ready: the go - two from different sides (45 degrees apart round the bomb), or the first has waited long enough,
	// or nobody else with an HE is coming, or the clock
	if (d.eco == 1)
	{
		if (!t.ecoGo)
		{
			bool angles = false;
			for (int a = 0; a < t.ecoReady && a < 6 && !angles; a++)
				for (int b = a + 1; b < t.ecoReady && b < 6 && !angles; b++)
				{
					Vector u = t.ecoFrom[a] - bomb, v = t.ecoFrom[b] - bomb;
					u.z = v.z = 0.0f;
					u.NormalizeInPlace();
					v.NormalizeInPlace();
					angles = DotProduct(u, v) < 0.71f;
				}
			int others = 0;
			LsForTeammates(this, [&](CBasePlayer *pPlayer) {
				CCSBot *pBot = pPlayer->IsBot() ? static_cast<CCSBot *>(pPlayer) : nullptr;
				if (pBot && LsRtOf(pBot).eco == 0 && pBot->LsHasNade(WEAPON_HEGRENADE) && (pPlayer->pev->origin - bomb).IsLengthLessThan(2200.0f))
					others++;
			});
			float takes = m_bHasDefuser ? 5.0f : 10.0f;
			bool clock = TheCSBots()->GetBombTimeLeft() < dist / 230.0f + takes + 9.0f;
			// (the newer players don't wait for anyone)
			bool waits = LsMatch() || LsTeamwork() > 0.3f || LsSkill() > 0.45f;
			if (angles || (t.ecoReady >= 2 && now - t.ecoFirst > 1.5f) || now - t.ecoFirst > 3.0f || (others == 0 && t.ecoReady == 1) || clock || !waits)
			{
				t.ecoGo = true;
				t.ecoGoAt = now;
				LsRtLog(this, "eco_go", "ready=%d angles=%d waited=%.1f", t.ecoReady, int(angles), now - t.ecoFirst);
			}
		}
		if (!t.ecoGo)
		{
			// (out of sight already: standing there; anything showing up ends it)
			m_lsPuppet.any = true;
			m_lsPuppet.holdUntil = now + 0.6f;
			Q_strlcpy(m_lsPuppet.holdTag, "rt");
			return;
		}
		d.eco = 2;
		m_lsPuppet.holdUntil = 0.0f;
	}
}

// ---- 131072 timed split, 262144 dust2 B call ----

// The site's ways for this round's retake (worked out once a round, at the first CT who needs them)
static void LsRtWays(LsRtTeam &t, int zone, const Vector &bomb)
{
	t.waysDone = true;
	t.zone = zone;
	t.nWays = 0;
	t.call = LsDoctrineOn(LSD_D2BCALL) && FStrEq(STRING(gpGlobals->mapname), "de_dust2") && LsRtSiteOf(zone) == 'B';
	if (!t.call && !LsDoctrineOn(LSD_SPLITSYNC))
		return;
	const LsRtPt *w[8], *s[8], *f[8], *m[4];
	int nf = LsRtPoints(zone, 'F', f, 8), nm = LsRtPoints(zone, 'M', m, 4);
	auto add = [&](const Vector &entry, const Vector &stage, const char *label) {
		if (t.nWays >= 4 || (stage - bomb).IsLengthLessThan(450.0f) || !LsRtArea(stage))
			return;
		for (int k = 0; k < t.nWays; k++)
			if ((t.stage[k] - stage).IsLengthLessThan(250.0f))
				return;
		int k = t.nWays++;
		t.entry[k] = entry;
		t.stage[k] = stage;
		t.label[k] = label;
		// its flash: a real retake flash's pop on its side of the bomb
		t.flash[k] = bomb + Vector(0, 0, 60.0f);
		Vector side = entry - bomb;
		side.z = 0.0f;
		side.NormalizeInPlace();
		float bestDot = 0.2f;
		for (int i = 0; i < nf; i++)
		{
			Vector p = LsRtVec(f[i]) - bomb;
			p.z = 0.0f;
			float len = p.NormalizeInPlace();
			if (len > 900.0f)
				continue;
			float dot = DotProduct(p, side) + (len < 150.0f ? 0.5f : 0.0f);
			if (dot > bestDot)
			{
				bestDot = dot;
				t.flash[k] = LsRtVec(f[i]);
			}
		}
	};
	if (t.call)
	{
		// mid's window and spawn's B doors, each with its own flash; and the tunnels for one on the Ts' side
		const LsRtPt *cf[4];
		int n = LsRtPoints(zone, 'w', w, 4), nf2 = LsRtPoints(zone, 'f', cf, 4);
		for (int i = 0; i < n; i++)
		{
			add(LsRtVec(w[i]), LsRtVec(w[i]), w[i]->label);
			for (int k = 0; k < nf2; k++)
				if (FStrEq(cf[k]->label, w[i]->label) && t.nWays && FStrEq(t.label[t.nWays - 1], w[i]->label))
					t.flash[t.nWays - 1] = LsRtVec(cf[k]);
		}
		int nw = LsRtPoints(zone, 'W', w, 4);
		LsRtPoints(zone, 'S', s, 4);
		for (int i = 0; i < nw; i++)
			if (FStrEq(w[i]->label, "bplat"))
				add(LsRtVec(w[i]), LsRtVec(s[i]), w[i]->label);
	}
	else
	{
		int nw = LsRtPoints(zone, 'W', w, 4);
		LsRtPoints(zone, 'S', s, 4);
		for (int i = 0; i < nw; i++)
			add(LsRtVec(w[i]), LsRtVec(s[i]), w[i]->label);
		if (!nw)
		{
			// (no table: the ways in the nav shows - the stack spot a little back out along each)
			const LsDocWays *ways = LsDocWaysInto(zone);
			for (int i = 0; ways && i < ways->n; i++)
			{
				Vector out = ways->p[i] - bomb;
				out.z = 0.0f;
				out.NormalizeInPlace();
				Vector st = ways->p[i] + out * 120.0f;
				add(ways->p[i], LsRtArea(st) ? st : ways->p[i], "nav");
			}
		}
	}
	t.oneLane = t.nWays == 1;
	// the post-plant lane's smoke: a real retake smoke, else (one lane) halfway down it
	if (nm)
	{
		t.smoke = LsRtVec(m[0]);
		t.hasSmoke = true;
	}
	else if (t.oneLane)
	{
		Vector in = bomb - t.entry[0];
		float len = in.NormalizeInPlace();
		t.smoke = t.entry[0] + in * Q_min(350.0f, 0.5f * len) + Vector(0, 0, 20.0f);
		t.hasSmoke = true;
	}
}

void CCSBot::LsRtSplit()
{
	LsRtBot &d = LsRtOf(this);
	if (d.phase >= 4)
		return;
	Vector bomb;
	if (!LsPlantedBomb(&bomb))
		return;
	LsRtTeam &t = LsRtTeamNow();
	float now = gpGlobals->time;
	int zone = LsDocZoneOf(bomb, 1500.0f);
	if (!t.waysDone)
		LsRtWays(t, zone, bomb);
	if (!t.nWays || (!t.call && !LsDoctrineOn(LSD_SPLITSYNC)))
	{
		d.phase = 5;
		return;
	}
	float dist = float((bomb - pev->origin).Length());

	// its way: the nearest stack spot the others haven't filled, not one it gets to through the site
	if (d.phase == 0)
	{
		if (!LsRetakeRush() || !LsFree() || IsHiding() || m_lsSaving)
			return;
		d.phase = 5;
		if (dist < 750.0f)
			return;		// (in already)
		// (playing the call - its way, its stack, the wait - is a team player's habit: a match team nearly always, a
		// pub one by how much they play for the team and how good they are; the rest just run at the bomb)
		if (RANDOM_FLOAT(0.0f, 1.0f) >= (LsMatch() ? 0.95f : Q_min(0.95f, 0.25f + 0.45f * LsTeamwork() + 0.3f * LsSkill())))
		{
			LsRtLog(this, t.call ? "d2b_skip" : "split_skip", "teamwork=%.2f skill=%.2f", LsTeamwork(), LsSkill());
			return;
		}
		int best = -1;
		float bestScore = 1e9f;
		for (int k = 0; k < t.nWays; k++)
		{
			float walk = LsDocWalk(pev->origin, t.stage[k]);
			if (walk < 0.0f || !LsDocWayClear(this, t.stage[k], bomb, 420.0f))
				continue;
			float score = walk + 900.0f * float(t.assigned[k]);
			if (score < bestScore)
			{
				bestScore = score;
				best = k;
			}
		}
		if (best < 0)
			return;
		d.way = best;
		d.phase = 1;
		d.phaseAt = now;
		t.assigned[best]++;
		LsMoveToRoute(&t.stage[best], FASTEST_ROUTE);
		Hurry(3.0f);
		d.moveAt = now;
		LsWhy(t.call ? "doctrine: B retake call - to our way" : "doctrine: retake split - to our way's stack");
		LsRtLog(this, t.call ? "d2b_way" : "split_way", "way=%s n=%d of %d lane1=%d walk=%.0f", t.label[best] ? t.label[best] : "?", t.assigned[best], t.nWays, int(t.oneLane), bestScore - 900.0f * float(t.assigned[best] - 1));
		return;
	}

	// the team's go: everyone on a way at his stack, or most of them and a short wait, or the wait's up, or the clock,
	// or a fight at a stack (checked by whoever thinks first)
	if (!t.go && now >= t.checkAt)
	{
		t.checkAt = now + 0.2f;
		int going = 0, there = 0;
		bool fight = false, kit = false;
		float far = 0.0f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive() || pPlayer->m_iTeam != CT || !pPlayer->IsBot())
				continue;
			CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
			LsRtBot &o = LsRtOf(pBot);
			// (one not on a way yet who will be - retaking, not saving, not in already - counts as coming)
			if (o.phase == 1 || o.phase == 2 || (o.phase == 0 && !pBot->m_lsSaving && pBot->LsRetakeRush()
				&& (bomb - pPlayer->pev->origin).IsLengthGreaterThan(750.0f)))
				going++;
			if (o.phase == 2)
			{
				there++;
				fight |= pBot->IsAttacking() || pBot->GetTimeSinceAttacked() < 1.0f;
				kit |= pPlayer->m_bHasDefuser;
				far = Q_max(far, float((bomb - pPlayer->pev->origin).Length()));
			}
		}
		if (there > 0)
		{
			if (t.firstThere <= 0.0f)
				t.firstThere = now;
			float waited = now - t.firstThere;
			float need = far / 230.0f + (kit ? 5.0f : 10.0f) + 5.0f;
			float maxWait = Q_max(0.0f, Q_min(7.0f, TheCSBots()->GetBombTimeLeft() - need));
			if (there >= going || (there >= 2 && there >= going - 1 && waited > 2.5f) || waited >= maxWait || fight)
			{
				t.go = true;
				t.goAt = now;
				int used = 0;
				for (int k = 0; k < t.nWays; k++)
					used += t.assigned[k] > 0;
				LsRtLog(this, t.call ? "d2b_go" : "split_go", "there=%d of %d ways=%d waited=%.1f fight=%d lane1=%d", there, going, used, waited, int(fight), int(t.oneLane));
			}
		}
	}

	if (d.phase == 1)
	{
		if (t.go)
		{
			// (late: in from where it is, it's on its way)
			d.phase = 3;
			d.goIn = now;
		}
		else if ((t.stage[d.way] - pev->origin).IsLengthLessThan(140.0f) || (!IsMovingTo() && (t.stage[d.way] - pev->origin).IsLengthLessThan(220.0f)))
		{
			d.phase = 2;
			d.phaseAt = now;
			// (a one-lane site: the first there smokes the lane off while the rest come)
			if (t.hasSmoke && !t.smoked && LsHasNade(WEAPON_SMOKEGRENADE))
			{
				float chance = LsMatch() ? (t.oneLane ? 0.7f : 0.35f) : (0.15f + 0.5f * LsUtility()) * (t.oneLane ? 1.0f : 0.5f);
				t.smoked = true;
				if (RANDOM_FLOAT(0.0f, 1.0f) < chance)
					d.smokeNow = true;
			}
		}
		else if (now - d.phaseAt > 25.0f)
		{
			d.phase = 4;	// (never got there: the brain's own retake)
			return;
		}
		else if (!IsMovingTo() && !IsAttacking() && LsFree() && !IsHiding() && now - d.moveAt > 1.0f)
		{
			LsMoveToRoute(&t.stage[d.way], FASTEST_ROUTE);
			d.moveAt = now;
		}
	}
	if (d.phase == 2)
	{
		if (!t.go)
		{
			// standing at the stack, eyes down the way in (a shot, a sound close by: the fight takes over)
			m_lsPuppet.any = true;
			m_lsPuppet.holdUntil = now + 0.6f;
			Q_strlcpy(m_lsPuppet.holdTag, "rt");
			Vector look = ((t.entry[d.way] - t.stage[d.way]).IsLengthGreaterThan(100.0f) ? t.entry[d.way] : bomb) + Vector(0, 0, 30.0f);
			if (!IsAttacking())
				SetLookAt("Loner-Strike: retake stack", &look, PRIORITY_MEDIUM, 0.8f);
			return;
		}
		d.phase = 3;
		// the way's flash, by its first one with a flash; the rest go in as it pops
		if (!t.flashed[d.way] && LsHasNade(WEAPON_FLASHBANG))
		{
			t.flashed[d.way] = true;
			d.flashNow = true;
			d.goIn = now + 0.35f;
		}
		else
			d.goIn = now + (t.flashed[d.way] ? RANDOM_FLOAT(0.7f, 1.1f) : RANDOM_FLOAT(0.0f, 0.3f));
	}
	// (a flash it couldn't get away - a fight, no throw from here: in anyway)
	if (d.phase == 3 && d.flashNow && now > d.goIn + 1.5f)
		d.flashNow = false;
	if (d.phase == 3 && now >= d.goIn && !d.flashNow)
	{
		d.phase = 4;
		if (FStrEq(m_lsPuppet.holdTag, "rt"))
			m_lsPuppet.holdUntil = 0.0f;
		if (!IsAttacking() && !IsDefusingBomb())
		{
			LsMoveToRoute(&bomb, FASTEST_ROUTE);
			Hurry(5.0f);
		}
		LsWhy(t.call ? "doctrine: B retake call - in together" : "doctrine: retake split - in together");
	}
}

// The CTs' look at these each doctrine tick (LsDoctrineTick)
void CCSBot::LsRtTick()
{
	if (!TheCSBots()->IsBombPlanted())
		return;
	LsRtTeam &t = LsRtTeamNow();
	if (!t.plantLogged && LsDoctrineMode() && cv_bot_ls_doctrine.value > 0.0f)
	{
		Vector bomb;
		if (LsPlantedBomb(&bomb))
		{
			t.plantLogged = true;
			int cts = 0, ts = 0;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
				if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive())
					continue;
				if (pPlayer->m_iTeam == CT)
					cts++;
				else if (pPlayer->m_iTeam == TERRORIST)
					ts++;
			}
			int zone = LsDocZoneOf(bomb, 1500.0f);
			LsRtLog(nullptr, "plant", "site=%c zone=%d cts=%d ts=%d teco=%d left=%.0f", LsRtSiteOf(zone) ? LsRtSiteOf(zone) : '?', zone, cts, ts,
				int(LsDocTeamOf(CT).ecoKnown == 2), TheCSBots()->GetBombTimeLeft());
		}
	}
	if (!LsDoctrineOn(LSD_ECORETAKE | LSD_SPLITSYNC | LSD_D2BCALL) || m_lsSaving)
		return;
	LsRtEco();
	LsRtBot &d = LsRtOf(this);
	// (an HE it couldn't get away on the go: let it be)
	if (d.eco == 2 && gpGlobals->time - LsRtTeamNow().ecoGoAt > 3.0f)
		d.eco = 3;
	// after the HEs: a burst through the cover they sit behind (the gun goes through it), once or twice, then in
	float now = gpGlobals->time;
	if (d.eco == 3 && d.ecoBangs < 2 && now >= d.ecoBangFrom && now - d.ecoBangFrom < 5.0f && !IsAttacking() && !IsEnemyVisible()
		&& !LsNadeBusy() && LsBangGun(GetActiveWeapon()) && now >= m_lsBangUntil)
	{
		Vector bomb;
		int zone = LsPlantedBomb(&bomb) ? LsDocZoneOf(bomb, 1500.0f) : -1;
		const LsRtPt *th[8];
		int nt = LsRtPoints(zone, 'T', th, 8);
		bool banged = false;
		for (int i = 0; i < nt + 1 && !banged; i++)
		{
			Vector at = i < nt ? LsRtVec(th[i]) : d.ecoTarget + Vector(0, 0, 20.0f);
			if (i < nt && (at - bomb).IsLengthGreaterThan(1000.0f))
				continue;
			banged = LsBangThrough(at + Vector(0, 0, 10.0f));
		}
		d.ecoBangs = banged ? d.ecoBangs + 1 : 2;
		d.ecoBangFrom = now + 1.2f;
		if (banged)
			LsRtLog(this, "eco_bang", "n=%d", d.ecoBangs);
	}
	if (!LsDoctrineOn(LSD_ECORETAKE) || !LsDocTEco() || d.eco >= 3 || d.eco == 0)
		LsRtSplit();
}

// The timed split or the dust2 B call has this round's retake (the brain's own split and the regroup stand aside)
bool LsRtSplitsHere()
{
	if (!TheCSBots() || !TheCSBots()->IsBombPlanted())
		return false;
	if (LsDoctrineOn(LSD_SPLITSYNC))
		return true;
	Vector bomb;
	return LsDoctrineOn(LSD_D2BCALL) && FStrEq(STRING(gpGlobals->mapname), "de_dust2") && LsPlantedBomb(&bomb)
		&& LsRtSiteOf(LsDocZoneOf(bomb, 1500.0f)) == 'B';
}

static bool LsRtControls(CCSBot *me)
{
	LsRtBot &d = LsRtOf(me);
	return (d.phase >= 1 && d.phase <= 3) || d.eco == 1 || d.eco == 2;
}

// Its throws (from LsDoctrineNades): the eco HE on the go, a way's flash at the split's go, the lane's smoke
bool CCSBot::LsRtNades()
{
	LsRtBot &d = LsRtOf(this);
	LsRtTeam &t = LsRtTeamNow();
	float now = gpGlobals->time;
	Vector bomb, aim, burst;
	if (!LsPlantedBomb(&bomb))
		return false;
	if (d.eco == 2)
	{
		d.eco = 3;
		if (LsPlanThrow(WEAPON_HEGRENADE, d.ecoTarget, 280.0f, &aim, &burst) && LsHeSafe(this, burst))
		{
			m_lsNadeBurst = burst;
			LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(1.0f, 1.8f));
			d.ecoBangFrom = now + 1.2f;
			LsTraceNote("doctrine: retake vs eco - HE onto their spot, with the other angle");
			LsRtLog(this, "eco_he", "at=%.0f,%.0f after=%.1f", d.ecoTarget.x, d.ecoTarget.y, now - t.ecoGoAt);
			return true;
		}
	}
	if (d.smokeNow)
	{
		d.smokeNow = false;
		if (!TheCSBots()->IsInsideSmokeCloud(&t.smoke) && LsPlanThrow(WEAPON_SMOKEGRENADE, t.smoke, 260.0f, &aim, &burst))
		{
			m_lsNadeBurst = burst;
			LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(0.8f, 1.5f));
			LsTraceNote("doctrine: retake - the post-plant lane smoked off");
			LsRtLog(this, t.call ? "d2b_smoke" : "split_smoke", "lane1=%d", int(t.oneLane));
			return true;
		}
	}
	if (d.flashNow)
	{
		d.flashNow = false;
		Vector target = d.way >= 0 ? t.flash[d.way] : bomb + Vector(0, 0, 60.0f);
		if (LsPlanThrow(WEAPON_FLASHBANG, target, 320.0f, &aim, &burst) && LsFlashSafe(burst, false))
		{
			m_lsNadeBurst = burst;
			LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(0.4f, 0.8f));
			LsTraceNote("doctrine: retake - our way's flash, in as it pops");
			LsRtLog(this, t.call ? "d2b_flash" : "split_flash", "way=%s", d.way >= 0 && t.label[d.way] ? t.label[d.way] : "?");
			return true;
		}
	}
	return false;
}

// ---- 65536 fake-defuse gate ----

// (the last round each CT, and the team, faked it: the Ts remember a few rounds)
static int s_rtFakeRound[MAX_CLIENTS + 1];
static int s_rtFakeTeamRound = -100;
static char s_rtFakeMap[64] = "";

// The odds the last CT taps the defuse to draw the hidden Ts (switch 1024's moment): a player who knows the trick
// (none below a decent skill), the patient and tricky more, rushers hardly, the objective-minded less; not round
// after round
static float LsRtFakeOdds(CCSBot *me)
{
	if (Q_strcmp(s_rtFakeMap, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_rtFakeMap, STRING(gpGlobals->mapname));
		for (int i = 0; i <= MAX_CLIENTS; i++)
			s_rtFakeRound[i] = -100;
		s_rtFakeTeamRound = -100;
	}
	float skill = me->LsSkill();
	if (!LsMatch() && skill < 0.4f)
		return 0.0f;
	float odds = LsMatch() ? 0.6f : 0.15f + 0.55f * Q_min(1.0f, (skill - 0.4f) / 0.6f);
	switch (me->LsStyle())
	{
	case LS_STYLE_RUSHER:
	case LS_STYLE_KNIFER:
		odds *= 0.25f;
		break;
	case LS_STYLE_OBJECTIVE:
		odds *= 0.6f;
		break;
	case LS_STYLE_CAREFUL:
	case LS_STYLE_LURKER:
	case LS_STYLE_NINJA:
	case LS_STYLE_CAMPER:
		odds *= 1.3f;
		break;
	default:
		break;
	}
	odds *= 1.15f - 0.4f * me->LsAggro();
	int i = me->entindex();
	int round = LsRoundSerial();
	if (i >= 0 && i <= MAX_CLIENTS && round - s_rtFakeRound[i] <= 4)
		odds *= 0.25f;
	if (round - s_rtFakeTeamRound <= 2)
		odds *= 0.5f;
	return Q_min(0.85f, odds);
}

static void LsRtFaked(CCSBot *me)
{
	int i = me->entindex();
	if (i >= 0 && i <= MAX_CLIENTS)
		s_rtFakeRound[i] = LsRoundSerial();
	s_rtFakeTeamRound = LsRoundSerial();
}
