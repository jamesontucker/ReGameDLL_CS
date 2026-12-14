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
// split (CT -12))
cvar_t cv_bot_ls_doctrine = { "bot_ls_doctrine", "12221", FCVAR_SERVER, 0.0f, nullptr };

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
	if (LsMatch() || RANDOM_FLOAT(0.0f, 1.0f) < 0.35f + 0.55f * LsSkill())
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
	if (!d.retakeHe && LsHasNade(WEAPON_HEGRENADE) && LsDoctrineNoSave(this) && dist > 450.0f && dist < 1300.0f && now - t.retakeHeAt > 1.5f)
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
				return true;
			}
		}
	}

	// the regroup's go: its flash in first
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
	float chance = LsMatch() ? 0.85f : 0.3f + 0.5f * LsSkill();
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
			// (running at him: steps he can hear - bot_ls_human 1024: steps the game played)
			bool steps = LsHuman(LSH_HEARING) ? LsStepHeard(pPlayer, 0.6f) : pPlayer->pev->velocity.Length2D() > 150.0f;
			if ((dist < 2000.0f && IsVisible(pPlayer)) || (dist < 800.0f && steps))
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
	if (RANDOM_FLOAT(0.0f, 1.0f) >= (LsMatch() ? 0.75f : 0.2f + 0.5f * LsSkill()))
		return;
	d.fake = 1;
	d.fakeAt = now;
	d.fakeFor = RANDOM_FLOAT(0.4f, 0.8f);
	LsTraceNote("doctrine: fake defuse tap");
}

// A retake: at the site's edge, a short wait for a second CT, then in together
void CCSBot::LsDocRetakeGroup()
{
	if (!LsDoctrineOn(LSD_RETAKEGROUP) || !TheCSBots()->IsBombPlanted())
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
