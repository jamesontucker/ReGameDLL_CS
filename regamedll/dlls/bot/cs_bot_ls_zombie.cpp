/*
*
*   Loner-Strike additions to the CZ bots: Zombie Plague (ZP 4.3 and ZP 5.0). The kit plugin
*   (gm_zpbots) tells the brain who is a zombie and who has a special class, through the mode's
*   roles: ls_mode role <who> zombie | nemesis | assassin (the zombie side), human | survivor |
*   sniper (the human side; no role is human too). The team never says it - ZP moves players
*   between teams late, and other zombie mods use either team - so the sides here come from the
*   roles alone (BotRelationship asks LsZpTie through LsModeTie).
*
*   Zombies play like people playing zombie: they know roughly where the humans are (the radar,
*   the noise, where humans always camp), not exactly; the pack goes for the one alone or
*   reloading before the group, and comes at them from several sides rather than in a line; the
*   chase runs to where the human is running to; a class that leaps runs straight in on the
*   ground for the mod to launch it; one shot to pieces down a corridor goes round instead.
*
*   Humans pick a holdout from the nav mesh (no waypoints): few ways in, a dead end, high ground,
*   a ladder top, room for the group, near where they are and away from the zombies. They hold it
*   together (Last Stand's defend station), back off while shooting by their gun, ammo and how
*   many are coming, and move to the next holdout when this one falls. The kit's avoids on each
*   zombie (team 3: the human side) keep their paths off the zombies. The last human runs and
*   hides; a survivor or sniper hunts.
*
*   ls_mode zp on | off                         zombie play (off: the sides by team again)
*   ls_mode zp leap <who> <cooldown | 0>        who leaps (ZP launches bots itself), how often
*   ls_mode zp last <player | 0>                the last human
*   ls_mode zp status
*
*/

#include "precompiled.h"

static bool s_zpOn = false;
static int s_zpLast = 0;						// the last human (0 none)
static float s_zpLeapCd[MAX_CLIENTS + 1];		// a leap every that many seconds (0 none)
static float s_zpRoundAt = -1.0f;				// the round the holdouts' state is for (its start)

// ---- sides ----------------------------------------------------------------------------------

static bool LsZpRoleIs(int index, const char *role)
{
	return FStrEq(LsModeRole(index), role);
}

static bool LsZpZombieRole(int index)
{
	return LsZpRoleIs(index, "zombie") || LsZpRoleIs(index, "nemesis") || LsZpRoleIs(index, "assassin");
}

// One of ZP's big classes: nemesis, assassin (they wade in), survivor, sniper (they hunt)
static bool LsZpBoss(int index)
{
	return LsZpRoleIs(index, "nemesis") || LsZpRoleIs(index, "assassin");
}

static bool LsZpHero(int index)
{
	return LsZpRoleIs(index, "survivor") || LsZpRoleIs(index, "sniper");
}

bool LsZpOn()
{
	return s_zpOn;
}

// (BotRelationship asks this for every look round: the roles are read once a frame)
int LsZpSide(int index)
{
	static int s_side[MAX_CLIENTS + 1];
	static float s_at = -1.0f;
	if (!s_zpOn || index < 1 || index > MAX_CLIENTS)
		return LS_ZP_HUMAN;
	if (gpGlobals->time != s_at)
	{
		s_at = gpGlobals->time;
		for (int i = 1; i <= MAX_CLIENTS; i++)
			s_side[i] = LsZpZombieRole(i) ? LS_ZP_ZOMBIE : LS_ZP_HUMAN;
	}
	return s_side[index];
}

int LsZpTie(int i, int j)
{
	if (!s_zpOn)
		return -1;
	return LsZpSide(i) == LsZpSide(j) ? 0 : 1;
}

int LsZpPathBits(const CBasePlayer *pPlayer)
{
	if (!s_zpOn || !pPlayer)
		return 0;
	return LsZpSide(const_cast<CBasePlayer *>(pPlayer)->entindex()) == LS_ZP_ZOMBIE ? LS_ZP_PATH_ZOMBIE : LS_ZP_PATH_HUMAN;
}

bool CCSBot::LsZpZombie() const
{
	return s_zpOn && LsZpSide(const_cast<CCSBot *>(this)->entindex()) == LS_ZP_ZOMBIE;
}

// Each living player on a side
template <typename F>
static void LsZpForSide(int side, F f)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(pPlayer) || !pPlayer->IsAlive() || LsZpSide(i) != side)
			continue;
		f(pPlayer);
	}
}

static float LsZpDist2D(const Vector &a, const Vector &b)
{
	return (a - b).Make2D().Length();
}

static Vector LsZpDir2D(const Vector &from, const Vector &to)
{
	Vector d(to.x - from.x, to.y - from.y, 0.0f);
	float len = d.Length();
	return len > 1.0f ? d / len : Vector(1.0f, 0.0f, 0.0f);
}

static Vector LsZpTurn(const Vector &dir, float degrees)
{
	float c = BotCOS(degrees), s = BotSIN(degrees);
	return Vector(dir.x * c - dir.y * s, dir.x * s + dir.y * c, 0.0f);
}

// A spot on the nav mesh near a point (the point itself if there's no mesh)
static Vector LsZpOnMesh(const Vector &pos)
{
	CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&pos, true);
	if (!area)
		return pos;
	Vector spot = pos;
	area->GetClosestPointOnArea(&pos, &spot);
	return spot;
}

// ---- the humans' holdouts (from the nav mesh, once a map) ----------------------------------

const int LS_ZP_SPOTS = 48;
struct LsZpSpot
{
	Vector at;
	float score = 0.0f;			// how defensible (the map's part of it)
	float r = 250.0f;			// how big it is
	bool fallen = false;		// overrun this round
};
static LsZpSpot s_zpSpot[LS_ZP_SPOTS];
static int s_zpSpotCount = 0;
static int s_zpSpotsFor = -1;			// the nav load they were worked out for
static bool s_zpSpotsSight = false;		// ...with the map's sight knowledge (high ground) ready
static int s_zpBase = -1;				// the holdout now (-1 none yet)
static float s_zpBasePickedAt = -1.0f;	// ...picked then (the bots' goals follow it)
static float s_zpBaseR = 250.0f;
static float s_zpBaseCheckAt = 0.0f;

// How defensible an area is, as the middle of a holdout: the ground within a few steps of it, and
// how many ways lead into that ground (a dead end one, a corridor two, an open yard many); high
// ground, a ladder top, room for a group and cover count too
static float LsZpSpotScore(CNavArea *seed, float *radius)
{
	const int REGION = 40, EXITS = 12;
	CNavArea *region[REGION];
	const CNavArea *exits[EXITS];
	int nRegion = 0, nExits = 0;
	const Vector *c = seed->GetCenter();
	region[nRegion++] = seed;
	float size = 0.0f, reach = 0.0f;
	int cover = 0;
	bool ladderTop = false;
	auto addExit = [&](const CNavArea *a) {
		for (int k = 0; k < nExits; k++)
			if (exits[k] == a)
				return;
		if (nExits < EXITS)
			exits[nExits++] = a;
	};
	for (int n = 0; n < nRegion; n++)
	{
		CNavArea *area = region[n];
		size += area->GetSizeX() * area->GetSizeY();
		reach = Q_max(reach, LsZpDist2D(*area->GetCenter(), *c));
		for (auto spot : *area->GetHidingSpotList())
			if (spot->HasGoodCover())
				cover++;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			for (auto &connect : *area->GetAdjacentList((NavDirType)dir))
			{
				CNavArea *adj = connect.area;
				bool in = false;
				for (int k = 0; k < nRegion && !in; k++)
					in = region[k] == adj;
				if (in)
					continue;
				const Vector *ac = adj->GetCenter();
				if (nRegion < REGION && LsZpDist2D(*ac, *c) < 300.0f && Q_fabs(ac->z - c->z) < 90.0f)
					region[nRegion++] = adj;
				else
					addExit(adj);
			}
		}
		// (a ladder down from here: a ladder top - one way up, one at a time)
		const NavLadderList *down = area->GetLadderList(LADDER_DOWN);
		if (down && !down->empty())
		{
			ladderTop = true;
			for (auto ladder : *down)
				addExit(ladder->m_bottomArea);
		}
		const NavLadderList *up = area->GetLadderList(LADDER_UP);
		if (up)
			for (auto ladder : *up)
				addExit(ladder->m_topForwardArea);
	}
	*radius = Q_max(150.0f, Q_min(reach + 50.0f, 350.0f));
	// (room for a few: a cupboard isn't a holdout)
	if (size < 150.0f * 150.0f)
		return -1.0f;
	float score = nExits <= 1 ? 1.0f : nExits == 2 ? 0.75f : nExits == 3 ? 0.45f : nExits <= 5 ? 0.2f : 0.0f;
	score += 0.3f * Q_min(1.0f, size / (400.0f * 400.0f));
	score += 0.05f * Q_min(cover, 5);
	if (ladderTop)
		score += 0.35f;
	if (LsSightReady())
	{
		const LsAreaKnow *know = LsKnow(seed);
		if (know)
			score += 0.4f * know->high / 255.0f;
	}
	return score;
}

static void LsZpFindSpots()
{
	// (once a nav, and again once the high ground is known - it's worked out a little each frame)
	if (s_zpSpotsFor == g_lsNavLoads && s_zpSpotCount > 0 && (s_zpSpotsSight || !LsSightReady()))
		return;
	s_zpSpotsFor = g_lsNavLoads;
	s_zpSpotsSight = LsSightReady();
	s_zpSpotCount = 0;
	s_zpBase = -1;
	int n = 0;
	for (auto area : TheNavAreaList)
	{
		(void)area;
		n++;
	}
	if (n == 0)
		return;
	float *score = new float[n];
	float *radius = new float[n];
	CNavArea **areas = new CNavArea *[n];
	int i = 0;
	for (auto area : TheNavAreaList)
	{
		areas[i] = area;
		score[i] = (area->GetAttributes() & (NAV_JUMP | NAV_CROUCH)) ? -1.0f : LsZpSpotScore(area, &radius[i]);
		i++;
	}
	// (the best, apart from each other: the next holdout isn't the next room along)
	while (s_zpSpotCount < LS_ZP_SPOTS)
	{
		int best = -1;
		for (i = 0; i < n; i++)
			if (score[i] > 0.0f && (best < 0 || score[i] > score[best]))
				best = i;
		if (best < 0)
			break;
		LsZpSpot &s = s_zpSpot[s_zpSpotCount++];
		s = LsZpSpot();
		s.at = *areas[best]->GetCenter();
		s.score = score[best];
		s.r = radius[best];
		for (i = 0; i < n; i++)
			if (score[i] > 0.0f && LsZpDist2D(*areas[i]->GetCenter(), s.at) < 450.0f)
				score[i] = -1.0f;
	}
	delete[] score;
	delete[] radius;
	delete[] areas;
	CONSOLE_ECHO("ls_mode zp: %d holdouts on this map's nav\n", s_zpSpotCount);
}

// A holdout for the humans now: a good one near them, away from the zombies (not one that fell)
static void LsZpPickBase()
{
	LsZpFindSpots();
	Vector mid(0, 0, 0);
	int humans = 0;
	LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pPlayer) {
		mid = mid + pPlayer->pev->origin;
		humans++;
	});
	if (!humans)
		return;
	mid = mid / float(humans);
	int best = -1;
	float bestScore = 0.0f;
	for (int i = 0; i < s_zpSpotCount; i++)
	{
		LsZpSpot &s = s_zpSpot[i];
		if (s.fallen)
			continue;
		float score = s.score - LsZpDist2D(s.at, mid) / 2000.0f - Q_fabs(s.at.z - mid.z) / 1000.0f;
		bool overrun = false;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			float d = (pZombie->pev->origin - s.at).Length();
			if (d < 400.0f)
				overrun = true;
			else if (d < 900.0f)
				score -= 0.8f * (900.0f - d) / 900.0f;
		});
		// (near one that fell: the same zombies are there)
		for (int k = 0; k < s_zpSpotCount; k++)
			if (k != i && s_zpSpot[k].fallen && LsZpDist2D(s_zpSpot[k].at, s.at) < 700.0f)
				score -= 0.4f;
		if (overrun)
			continue;
		if (best < 0 || score > bestScore)
		{
			best = i;
			bestScore = score;
		}
	}
	if (best < 0)
		return;
	s_zpBase = best;
	s_zpBasePickedAt = gpGlobals->time;
	// (a bigger group spreads wider)
	s_zpBaseR = Q_min(450.0f, s_zpSpot[best].r + 20.0f * Q_max(0, humans - 3));
}

// Once a moment for everyone: a new round starts afresh, a holdout overrun falls (more zombies in
// it than humans holding it), and there's always one while humans are left
static void LsZpBaseUpkeep()
{
	float now = gpGlobals->time;
	if (CSGameRules() && CSGameRules()->m_fRoundStartTime != s_zpRoundAt)
	{
		s_zpRoundAt = CSGameRules()->m_fRoundStartTime;
		for (int i = 0; i < s_zpSpotCount; i++)
			s_zpSpot[i].fallen = false;
		s_zpBase = -1;
		s_zpLast = 0;
		s_zpBaseCheckAt = 0.0f;
	}
	if (now < s_zpBaseCheckAt)
		return;
	s_zpBaseCheckAt = now + 0.5f;
	if (s_zpBase < 0)
	{
		LsZpPickBase();
		return;
	}
	if (now - s_zpBasePickedAt < 6.0f)
		return;
	const LsZpSpot &s = s_zpSpot[s_zpBase];
	int zombies = 0, humans = 0, humansAll = 0;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		if (LsZpDist2D(pZombie->pev->origin, s.at) < 1.3f * s_zpBaseR && Q_fabs(pZombie->pev->origin.z - s.at.z) < 150.0f)
			zombies++;
	});
	LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
		humansAll++;
		if (LsZpDist2D(pHuman->pev->origin, s.at) < 1.6f * s_zpBaseR && Q_fabs(pHuman->pev->origin.z - s.at.z) < 150.0f)
			humans++;
	});
	if (humansAll && ((zombies >= 2 && zombies >= humans) || (zombies >= 1 && humans == 0)))
	{
		s_zpSpot[s_zpBase].fallen = true;
		int was = s_zpBase;
		LsZpPickBase();
		if (s_zpBase == was)
			s_zpBase = -1;
	}
}

// ---- the command ----------------------------------------------------------------------------

void LsZpReset()
{
	s_zpOn = false;
	s_zpLast = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_zpLeapCd[i] = 0.0f;
	s_zpBase = -1;
	s_zpRoundAt = -1.0f;
	s_zpSpotsFor = -1;
	s_zpSpotCount = 0;
}

static void LsZpStatus()
{
	CONSOLE_ECHO("ls_mode zp: %s, last human %d, holdout %d of %d", s_zpOn ? "on" : "off", s_zpLast, s_zpBase, s_zpSpotCount);
	if (s_zpBase >= 0)
		CONSOLE_ECHO(" at %.0f %.0f %.0f r %.0f", s_zpSpot[s_zpBase].at.x, s_zpSpot[s_zpBase].at.y, s_zpSpot[s_zpBase].at.z, s_zpBaseR);
	CONSOLE_ECHO("\n");
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(pPlayer))
			continue;
		CONSOLE_ECHO("  %d %s: %s%s leap %.0f\n", i, STRING(pPlayer->pev->netname), LsZpSide(i) == LS_ZP_ZOMBIE ? "zombie" : "human",
			LsZpBoss(i) || LsZpHero(i) ? " (special)" : "", s_zpLeapCd[i]);
	}
}

void LsZpCommand()
{
	const char *what = CMD_ARGV(2);
	if (FStrEq(what, "on") || FStrEq(what, "off"))
	{
		bool on = FStrEq(what, "on");
		if (on && !s_zpOn)
			s_zpRoundAt = -1.0f;
		s_zpOn = on;
		if (!on)
			s_zpLast = 0;
		return;
	}
	if (FStrEq(what, "leap"))
	{
		int who = Q_atoi(CMD_ARGV(3));
		float cd = Q_atof(CMD_ARGV(4));
		if (who < 1 || who > gpGlobals->maxClients || cd != cd || cd < 0.0f || cd > 600.0f)
		{
			CONSOLE_ECHO("ls_mode zp leap <player> <cooldown secs | 0>\n");
			return;
		}
		s_zpLeapCd[who] = cd;
		return;
	}
	if (FStrEq(what, "last"))
	{
		int who = Q_atoi(CMD_ARGV(3));
		s_zpLast = (who >= 1 && who <= gpGlobals->maxClients) ? who : 0;
		return;
	}
	if (FStrEq(what, "status"))
	{
		LsZpStatus();
		return;
	}
	CONSOLE_ECHO("ls_mode zp on | off | leap <player> <cooldown> | last <player | 0> | status\n");
}

// ---- each think -----------------------------------------------------------------------------

void CCSBot::LsZpTick()
{
	LS_PROF("LsZpTick");
	if (!s_zpOn || !LsFight() || !IsAlive() || (CSGameRules() && CSGameRules()->IsFreezePeriod()))
		return;
	LsZpBaseUpkeep();
	// (how fast it's being hurt: a share of its health a second, smoothed)
	float now = gpGlobals->time;
	if (now - m_lsZpHurtMarkAt > 2.0f)
	{
		m_lsZpHurtMark = pev->health;
		m_lsZpHurtMarkAt = now;
		m_lsZpHurtRate = 0.0f;
	}
	else if (now - m_lsZpHurtMarkAt >= 0.5f)
	{
		float top = Q_max(100.0f, Q_max(float(pev->max_health), m_lsZpHurtMark));
		float rate = Q_max(0.0f, m_lsZpHurtMark - float(pev->health)) / top / (now - m_lsZpHurtMarkAt);
		m_lsZpHurtRate = 0.6f * m_lsZpHurtRate + 0.4f * rate;
		m_lsZpHurtMark = pev->health;
		m_lsZpHurtMarkAt = now;
	}
	if (LsZpZombie())
	{
		// (just turned: the holdout is the humans' business now)
		if (m_lsZpBaseFor >= 0.0f)
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZpBaseFor = -1.0f;
		}
		LsZpZombieTick();
	}
	else
	{
		m_lsZpTarget = 0;
		m_lsZpFlankUntil = 0.0f;
		LsZpHumanTick();
	}
}

// ---- zombies --------------------------------------------------------------------------------

bool CCSBot::LsZpLeapReady() const
{
	int me = const_cast<CCSBot *>(this)->entindex();
	return me >= 1 && me <= MAX_CLIENTS && s_zpLeapCd[me] > 0.0f && gpGlobals->time >= m_lsZpNextLeap;
}

// ZP launches a bot itself (running, on the ground, someone in sight close by): it notices its own
// leap by the launch, and knows when it's back
void CCSBot::LsZpLeapWatch()
{
	int me = entindex();
	bool ground = (pev->flags & FL_ONGROUND) != 0;
	if (me >= 1 && me <= MAX_CLIENTS && s_zpLeapCd[me] > 0.0f && m_lsZpGrounded && !ground && !IsOnLadder()
		&& pev->velocity.Length2D() > 400.0f && pev->velocity.z > 150.0f)
		m_lsZpNextLeap = gpGlobals->time + s_zpLeapCd[me];
	m_lsZpGrounded = ground;
}

void CCSBot::LsZpZombieTick()
{
	LsZpLeapWatch();
	float now = gpGlobals->time;
	int me = entindex();
	if (IsAttacking())
	{
		CBasePlayer *pEnemy = GetEnemy();
		if (pEnemy)
			LsZpCorridorCheck(pEnemy);
		return;
	}
	// going round the side of a corridor's shooter: there, then in again
	if (now < m_lsZpFlankUntil)
	{
		if (LsZpDist2D(pev->origin, m_lsZpFlankTo) < 120.0f)
			m_lsZpFlankUntil = 0.0f;
		else
		{
			LsModeMove(m_lsZpFlankTo, true);
			ForceRun(1.0f);
			return;
		}
	}
	if (IsOnLadder() || !LsFree())
		return;

	// whom to go for, now and then: the near, the lone, the reloading, the hurt - not the one the
	// whole pack is on already, and not a survivor unless it's a nemesis
	if (now >= m_lsZpThinkAt)
	{
		m_lsZpThinkAt = now + RANDOM_FLOAT(1.2f, 2.2f);
		bool boss = LsZpBoss(me);
		int best = 0;
		float bestScore = 0.0f;
		LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
			int h = pHuman->entindex();
			Vector at = pHuman->pev->origin;
			float d = (at - pev->origin).Length() + 1.5f * Q_fabs(at.z - pev->origin.z);
			float score = d;
			bool alone = true;
			LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pOther) {
				if (pOther != pHuman && (pOther->pev->origin - at).IsLengthLessThan(450.0f))
					alone = false;
			});
			if (alone)
				score -= 450.0f;
			// (a reload is heard, close enough)
			if (d < 1200.0f && pHuman->IsReloading())
				score -= 250.0f;
			if (pHuman->pev->health < 50.0f)
				score -= 150.0f;
			if (LsZpHero(h) && !boss)
				score += 700.0f;
			int pack = 0;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *pZombie = UTIL_PlayerByIndex(i);
				if (pZombie && pZombie != this && pZombie->IsBot() && pZombie->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE
					&& static_cast<CCSBot *>(pZombie)->m_lsZpTarget == h)
					pack++;
			}
			if (pack >= 3)
				score += 250.0f * (pack - 2);
			if (h == m_lsZpTarget)
				score -= 300.0f;
			if (!best || score < bestScore)
			{
				best = h;
				bestScore = score;
			}
		});
		if (best != m_lsZpTarget)
			m_lsZpBeliefAt = -100.0f;
		m_lsZpTarget = best;
		// where it thinks they are: right when it sees them, else roughly (the less skilled, the
		// rougher), and only every few seconds
		CBasePlayer *pTarget = best ? UTIL_PlayerByIndex(best) : nullptr;
		if (pTarget)
		{
			float refresh = 2.0f + 2.0f * (1.0f - LsSkill());
			if (IsVisible(pTarget))
			{
				m_lsZpBelief = pTarget->pev->origin;
				m_lsZpBeliefAt = now;
			}
			else if (now - m_lsZpBeliefAt > refresh)
			{
				float off = (100.0f + 250.0f * (1.0f - LsSkill())) * ((pTarget->pev->origin - pev->origin).IsLengthGreaterThan(1500.0f) ? 1.5f : 1.0f);
				Vector rough = pTarget->pev->origin + LsZpTurn(Vector(1, 0, 0), RANDOM_FLOAT(0.0f, 360.0f)) * RANDOM_FLOAT(0.0f, off);
				m_lsZpBelief = LsZpOnMesh(rough);
				m_lsZpBeliefAt = now;
			}
		}
		if (!pTarget)
		{
			m_lsZpGoOn = false;
			return;
		}

		// its side of them: the nearest of the pack straight in, the others round to either side
		// (wider the more there are) - and straight in once round, or with a leap ready close by
		Vector target = m_lsZpBelief;
		float dT = LsZpDist2D(target, pev->origin);
		int rank = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pZombie = UTIL_PlayerByIndex(i);
			if (pZombie && pZombie != this && pZombie->IsBot() && pZombie->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE
				&& static_cast<CCSBot *>(pZombie)->m_lsZpTarget == best && LsZpDist2D(pZombie->pev->origin, target) < dT)
				rank++;
		}
		Vector go = target;
		if (rank > 0 && dT > 350.0f && !(LsZpLeapReady() && dT < 600.0f) && !boss)
		{
			float sign = (rank & 1) ? 1.0f : -1.0f;
			float wobble = 30.0f * (LsTrait(301) - 0.5f);
			float angle = sign * Q_min(150.0f, 55.0f + 40.0f * float((rank - 1) / 2)) + wobble;
			Vector dir = LsZpTurn(LsZpDir2D(target, pev->origin), angle);
			Vector want = target + dir * Q_min(450.0f, 0.6f * dT);
			Vector spot = LsZpOnMesh(want);
			if (LsZpDist2D(spot, want) < 200.0f && Q_fabs(spot.z - target.z) < 150.0f && LsZpDist2D(spot, pev->origin) > 150.0f)
				go = spot;
		}
		m_lsZpGoTo = go;
		m_lsZpGoOn = true;
		if (LsModeMove(go, true))
			LsWhy(go == target ? "zp: going for them" : "zp: coming round their side");
	}
	else if (m_lsZpGoOn && !IsMovingTo() && LsZpDist2D(pev->origin, m_lsZpGoTo) > 100.0f)
		LsModeMove(m_lsZpGoTo, true);
	if (m_lsZpGoOn)
		ForceRun(1.0f);
}

// The run at someone in sight (the attack state's knife part): to where they're running to - the
// skilled lead them more - on the ground and straight, so a class that leaps gets launched at them
// (ZP launches bots itself); a weave while it can't leap and they're facing it
bool CCSBot::LsZpChase(CBasePlayer *pEnemy)
{
	if (!s_zpOn || !pEnemy || !LsZpZombie())
		return false;
	float now = gpGlobals->time;
	ForceRun(5.0f);
	Hurry(5.0f);
	bool seen = IsEnemyVisible();
	Vector at = seen ? pEnemy->pev->origin : GetLastKnownEnemyPosition();
	float range = (at - pev->origin).Length();
	if (seen && range > 120.0f)
	{
		Vector vel = pEnemy->pev->velocity;
		vel.z = 0.0f;
		float t = Q_min(range / Q_max(float(pev->maxspeed), 200.0f), 0.9f) * (0.4f + 0.6f * LsSkill());
		Vector lead = at + vel * t;
		CNavArea *area = TheNavAreaGrid.GetNavArea(&lead);
		if (area && Q_fabs(area->GetZ(&lead) - (at.z - 36.0f)) < 60.0f)
			at = lead;
	}

	FireWeaponAtEnemy();

	if (now >= m_lsZpRepathAt && (!HasPath() || (GetPathEndpoint() - at).IsLengthGreaterThan(range < 400.0f ? 48.0f : 100.0f)))
	{
		ComputePath(TheNavAreaGrid.GetNearestNavArea(&at), &at, FASTEST_ROUTE);
		m_lsZpRepathAt = now + (range < 400.0f ? 0.25f : 0.5f);
	}
	if (UpdatePathMovement(NO_SPEED_CHANGE) != PROGRESSING)
	{
		DestroyPath();
		if (seen && range < 250.0f)
			MoveTowardsPosition(&pEnemy->pev->origin);
	}

	// (a weave closing in on someone facing it, when there's no leap to line up: not a nemesis)
	int me = entindex();
	if (seen && range > 250.0f && range < 700.0f && !LsZpLeapReady() && !LsZpBoss(me) && IsPlayerFacingMe(pEnemy)
		&& LsSkill() > 0.3f)
	{
		if (now >= m_lsZpSideStepUntil)
		{
			m_lsZpSideStepUntil = now + RANDOM_FLOAT(0.35f, 0.8f);
			m_lsZpSideLeft = !m_lsZpSideLeft;
		}
		if (m_lsZpSideLeft)
			StrafeLeft();
		else
			StrafeRight();
	}
	return true;
}

// Shot to pieces down a corridor from a way off: off round the side - a spot beside the shooter,
// out of their sight if there is one - rather than run down the barrel (a nemesis wades in; the
// bold do more often)
bool CCSBot::LsZpCorridorCheck(CBasePlayer *pEnemy)
{
	float now = gpGlobals->time;
	int me = entindex();
	if (now < m_lsZpCorridorAt || LsZpBoss(me))
		return false;
	CBasePlayer *pShooter = GetAttacker();
	if (!pShooter || !pShooter->IsAlive() || GetTimeSinceAttacked() > 0.6f || LsZpSide(pShooter->entindex()) != LS_ZP_HUMAN)
		return false;
	float d = (pShooter->pev->origin - pev->origin).Length();
	if (d < 380.0f || m_lsZpHurtRate < 0.12f)
		return false;
	m_lsZpCorridorAt = now + 1.0f;
	// (walls close on both sides of the line to them)
	Vector fwd = LsZpDir2D(pev->origin, pShooter->pev->origin);
	Vector side(-fwd.y, fwd.x, 0.0f);
	Vector eye = EyePosition();
	TraceResult tr;
	UTIL_TraceLine(eye, eye + side * 160.0f, ignore_monsters, ENT(pev), &tr);
	bool wallLeft = tr.flFraction < 1.0f;
	UTIL_TraceLine(eye, eye - side * 160.0f, ignore_monsters, ENT(pev), &tr);
	if (!wallLeft || tr.flFraction >= 1.0f)
		return false;
	if (RANDOM_FLOAT(0.0f, 1.0f) > 0.3f + 0.6f * (1.0f - LsAggro()))
	{
		m_lsZpCorridorAt = now + 4.0f;
		return false;
	}
	Vector best;
	float bestScore = -1.0e9f;
	bool found = false;
	Vector shooterEye = pShooter->EyePosition();
	Vector back = LsZpDir2D(pShooter->pev->origin, pev->origin);
	for (int s = -1; s <= 1; s += 2)
	{
		for (int k = 0; k < 2; k++)
		{
			Vector want = pShooter->pev->origin + LsZpTurn(back, float(s) * (k ? 120.0f : 80.0f)) * 500.0f;
			Vector spot = LsZpOnMesh(want);
			if (LsZpDist2D(spot, want) > 250.0f || Q_fabs(spot.z - pShooter->pev->origin.z) > 200.0f)
				continue;
			float seen = LsClearTo(shooterEye, spot + Vector(0, 0, 40.0f), pShooter->edict());
			float score = 2.0f * (1.0f - seen) - (spot - pev->origin).Length() / 1500.0f;
			if (score > bestScore)
			{
				bestScore = score;
				best = spot;
				found = true;
			}
		}
	}
	if (!found)
		return false;
	m_lsZpFlankTo = best;
	m_lsZpFlankFrom = pShooter->entindex();
	m_lsZpFlankUntil = now + RANDOM_FLOAT(6.0f, 9.0f);
	m_lsZpCorridorAt = now + 8.0f;
	StopAttacking();
	LsModeMove(best, true);
	LsWhy("zp: shot down a corridor: round the side");
	return true;
}

// Someone in sight left be: a zombie going round the side leaves the shooter (and anyone else a
// way off) till it's there; the last human running to hide leaves zombies a way off that aren't
// on it
bool CCSBot::LsZpLetsBe(CBasePlayer *pPlayer)
{
	if (!s_zpOn || !pPlayer)
		return false;
	float now = gpGlobals->time;
	float d = (pPlayer->pev->origin - pev->origin).Length();
	bool hitMe = pPlayer == GetAttacker() && GetTimeSinceAttacked() < 1.5f;
	if (LsZpZombie())
		return now < m_lsZpFlankUntil && !hitMe && d > (pPlayer->entindex() == m_lsZpFlankFrom ? 250.0f : 350.0f);
	int me = entindex();
	if (me == s_zpLast && !LsZpHero(me) && IsHiding() && !IsAtHidingSpot())
		return !hitMe && d > 600.0f;
	return false;
}

// ---- humans ---------------------------------------------------------------------------------

void CCSBot::LsZpHumanTick()
{
	float now = gpGlobals->time;
	int me = entindex();
	bool anyZombie = false;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *) { anyZombie = true; });

	// a survivor or a sniper: out hunting them
	if (LsZpHero(me) || (me == s_zpLast && anyZombie))
	{
		if (m_lsZpBaseFor >= 0.0f)
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZpBaseFor = -1.0f;
		}
		if (!LsZpHero(me))
		{
			LsZpHideTick();
			return;
		}
		if (IsAttacking() || m_isEnemyVisible || IsOnLadder() || !LsFree() || now < m_lsZpHuntAt)
			return;
		m_lsZpHuntAt = now + RANDOM_FLOAT(3.0f, 5.0f);
		CBasePlayer *pNearest = nullptr;
		float nearest = 1.0e9f;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			float d = (pZombie->pev->origin - pev->origin).Length();
			if (d < nearest)
			{
				nearest = d;
				pNearest = pZombie;
			}
		});
		if (pNearest)
		{
			Vector rough = pNearest->pev->origin + LsZpTurn(Vector(1, 0, 0), RANDOM_FLOAT(0.0f, 360.0f)) * RANDOM_FLOAT(0.0f, 200.0f);
			if (LsModeMove(LsZpOnMesh(rough), true))
				LsWhy("zp: hunting them");
		}
		return;
	}

	// the holdout: with the others (Last Stand's defend station does the holding)
	if (s_zpBase >= 0 && m_lsZpBaseFor != s_zpBasePickedAt)
	{
		m_lsZpBaseFor = s_zpBasePickedAt;
		LsModeSetGoal(LS_GOAL_DEFEND, s_zpSpot[s_zpBase].at, s_zpBaseR, 0, 80, 0.0f);
		LsWhy("zp: to the holdout");
	}
	else if (s_zpBase < 0 && m_lsZpBaseFor >= 0.0f)
	{
		LsModeClearGoals(LS_GOAL_DEFEND, 0);
		m_lsZpBaseFor = -1.0f;
	}
}

// The last human: somewhere far from the zombies that it can get to before them, and on again when
// they come near
bool CCSBot::LsZpHideTick()
{
	float now = gpGlobals->time;
	if (IsAttacking())
	{
		CBasePlayer *pEnemy = GetEnemy();
		if (pEnemy && (pEnemy->pev->origin - pev->origin).IsLengthLessThan(400.0f))
			return false;
	}
	float nearest = 1.0e9f;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		nearest = Q_min(nearest, (pZombie->pev->origin - pev->origin).Length());
	});
	bool pressed = nearest < 700.0f && IsAtHidingSpot();
	if (now < m_lsZpHideAt && !pressed)
		return false;
	m_lsZpHideAt = now + RANDOM_FLOAT(6.0f, 10.0f);
	if (nearest > 1500.0f && IsHiding())
		return false;
	if (IsOnLadder() || !m_repathTimer.IsElapsed())
		return false;
	Vector best;
	float bestScore = -1.0e9f;
	bool found = false;
	for (auto area : TheNavAreaList)
	{
		const Vector *c = area->GetCenter();
		float dc = LsZpDist2D(*c, pev->origin);
		if (dc > 2500.0f || dc < 300.0f)
			continue;
		for (auto spot : *area->GetHidingSpotList())
		{
			const Vector &at = *spot->GetPosition();
			float mine = (at - pev->origin).Length();
			float theirs = 1.0e9f;
			LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
				theirs = Q_min(theirs, (pZombie->pev->origin - at).Length());
			});
			// (they'd be there first)
			if (theirs < 0.8f * mine)
				continue;
			float score = Q_min(theirs, 2000.0f) - 0.4f * mine + (spot->HasGoodCover() ? 150.0f : 0.0f);
			if (score > bestScore)
			{
				bestScore = score;
				best = at;
				found = true;
			}
		}
	}
	if (!found)
		return false;
	Hide(&best, RANDOM_FLOAT(8.0f, 14.0f), false);
	ForceRun(3.0f);
	LsWhy("zp: the last human: hiding");
	return true;
}

// How far it keeps from a zombie it's shooting: by its gun (a shotgun lets them close, a sniper
// rifle doesn't), more reloading or low on ammo, more with several coming or a nemesis; a survivor
// or sniper stands its ground more
float CCSBot::LsZpKeep(CBasePlayer *pEnemy)
{
	if (!s_zpOn || !pEnemy || LsZpZombie() || LsZpSide(pEnemy->entindex()) != LS_ZP_ZOMBIE || IsUsingKnife() || IsUsingGrenade())
		return 0.0f;
	float keep = IsUsingShotgun() ? 170.0f : IsUsingSniperRifle() ? 450.0f : IsUsingMachinegun() ? 300.0f : IsUsingPistol() ? 320.0f : 280.0f;
	if (IsActiveWeaponReloading())
		keep += 220.0f;
	else if (GetActiveWeaponAmmoRatio() < 0.3f)
		keep += 120.0f;
	int coming = 0;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		if ((pZombie->pev->origin - pev->origin).IsLengthLessThan(700.0f))
			coming++;
	});
	if (coming > 1)
		keep += 60.0f * Q_min(coming - 1, 4);
	if (LsZpBoss(pEnemy->entindex()))
		keep += 150.0f;
	keep *= 0.85f + 0.3f * (1.0f - LsAggro());
	if (LsZpHero(entindex()))
		keep *= 0.5f;
	return keep;
}

// A step that way is open floor: no wall, no drop
static bool LsZpStepClear(CCSBot *me, const Vector &dir)
{
	Vector to = me->pev->origin + dir * 70.0f;
	TraceResult tr;
	UTIL_TraceLine(me->pev->origin, to, ignore_monsters, ENT(me->pev), &tr);
	if (tr.flFraction < 1.0f)
		return false;
	CNavArea *area = TheNavAreaGrid.GetNavArea(&to);
	return area && area->GetZ(&to) > me->GetFeetZ() - 40.0f;
}

// Backing off from a zombie while shooting it (it faces them: back is away), with a sidestep now
// and then; a wall or a drop behind, sideways instead
bool CCSBot::LsZpBackOff(CBasePlayer *pEnemy)
{
	float now = gpGlobals->time;
	Vector away = LsZpDir2D(pEnemy->pev->origin, pev->origin);
	Vector left(away.y, -away.x, 0.0f);	// (its left, facing them)
	Run();
	if (now >= m_lsZpSideStepUntil)
	{
		m_lsZpSideStepUntil = now + RANDOM_FLOAT(0.7f, 1.3f);
		m_lsZpSideLeft = RANDOM_FLOAT(0.0f, 1.0f) < 0.5f;
	}
	bool step = RANDOM_FLOAT(0.0f, 1.0f) < 0.35f;
	if (LsZpStepClear(this, away))
	{
		MoveBackward();
		if (step && LsZpStepClear(this, m_lsZpSideLeft ? left : -left))
		{
			if (m_lsZpSideLeft)
				StrafeLeft();
			else
				StrafeRight();
		}
		return true;
	}
	if (LsZpStepClear(this, left))
	{
		StrafeLeft();
		return true;
	}
	if (LsZpStepClear(this, -left))
	{
		StrafeRight();
		return true;
	}
	return false;
}
