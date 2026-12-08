/*
*
*   Loner-Strike additions to the CZ bots: where the ones with a scoped rifle snipe from.
*
*   The stock way took any of the nav's sniper spots within 2000 units at random - nearly every spot on
*   a big open map is one - and without a bomb or hostages to guard took one only one time in ten; the rest
*   of the time they walked out into the open together. Here:
*
*     - a spot looks (crouched, as they sit there) at where this side has seen enemies, and down long ways
*     - with cover a step to the side of it, not out in the middle of the floor
*     - nobody else on the team at it, on the way to it or close by: it's claimed as it's picked
*     - after a fight from it, somewhere else near; and a spot nobody showed up at is left for a hunt, so a
*       round doesn't end with both teams lying in wait
*     - a spot marked "sniper" in the map's hints counts for more
*
*   bot_ls_snipe 1   0: the stock choice
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>
#include <string>

extern cvar_t cv_bot_ls_trace;

cvar_t cv_bot_ls_snipe = { "bot_ls_snipe", "1", FCVAR_SERVER, 1.0f, nullptr };
// (the opening hold: a sniper by its spawn on the long line to the other side's first crossing - dust2's mid doors; 0 off)
cvar_t cv_bot_ls_snipe_open = { "bot_ls_snipe_open", "1", FCVAR_SERVER, 1.0f, nullptr };

namespace
{
const float APART = 260.0f;			// snipers of a side keep this far from each other's spots
const int SEEN_MAX = 64;
const int VIEW_POINTS = 26;				// places a spot is judged by

struct Seen
{
	Vector at[SEEN_MAX];
	int n = 0, next = 0;
};
Seen s_seen[2];
char s_map[64] = "";

struct Claim
{
	Vector spot;
	float until = 0.0f;
	bool stand = false;				// over a sill: sat down it sees nothing
	Vector last;					// the one before: not straight back to it
	float lastAt = -999.0f;
	float seenAt = 0.0f;			// next note of where an enemy is
	float wentAt = 0.0f;
	float holdSince = 0.0f, holdLast = -999.0f;	// a shot waited for
	int peek = 0;					// after a shot: 1 out of sight, 2 back for another look, -1 stays put
	float peekAt = -999.0f;			// ...last thought about then
	float peekFrom = 0.0f;			// ...back from then
	Vector hide, home;
	bool hideDuck = false;
	float clockAt = 0.0f;
	Vector lane[5];					// where someone could come into view, from where it's sat
	float laneWeight[5];
	int lanes = 0;
	Vector laneFrom;
	float lanesAt = -999.0f, lookAt = 0.0f;
	float badSince = 0.0f;			// scoped on nothing since then
	float pressAt = 0.0f, noScope = 0.0f;
	bool opening = false;			// on the opening hold (LsOpeningTick)
	float openUntil = 0.0f;
	float openFrags = 0.0f;
	float resumeAt = 0.0f;
	int openRound = -1;
	Vector openLane[3];
	int openLanes = 0;
	Vector lastPos;					// (a teleport: a jump between thinks)
	int lastLife = -1;
	float arriveUntil = 0.0f;		// just put down by a teleport: a step off the landing spot, toward somewhere free
	Vector stepTo;
	float inSince = 0.0f;			// inside another player since then
	int round = -1;
};
Claim s_claim[MAX_CLIENTS + 1];

void MapCheck()
{
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)))
	{
		Q_strlcpy(s_map, STRING(gpGlobals->mapname));
		s_seen[0] = s_seen[1] = Seen();
		for (Claim &c : s_claim)
			c = Claim();
	}
}

struct Spots
{
	CCSBot *me;
	Vector from;
	float range;
	std::vector<const HidingSpot *> list;

	bool operator()(CNavArea *area)
	{
		for (const HidingSpot *spot : *area->GetHidingSpotList())
		{
			if (!(spot->GetFlags() & (HidingSpot::IN_COVER | HidingSpot::GOOD_SNIPER_SPOT | HidingSpot::IDEAL_SNIPER_SPOT)))
				continue;
			if ((*spot->GetPosition() - from).IsLengthGreaterThan(range) || LsHintSpotWrongSide(me, spot))
				continue;
			list.push_back(spot);
		}
		return list.size() < 400;
	}
};

bool Clear(const Vector &a, const Vector &b)
{
	TraceResult tr;
	UTIL_TraceLine(a, b, ignore_monsters, ignore_glass, nullptr, &tr);
	return tr.flFraction >= 1.0f && !tr.fStartSolid;
}
}

// How much a scope steadies a bot's shot: none on Easy (nobody new should be picked off from across the map), three
// quarters on Normal; gm_humanbots' bullets go by the same
float LsScopeHelp()
{
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || !TheCSBots())
		return 0.0f;
	int d = int(cv_bot_difficulty.value);
	return d <= 0 ? 0.0f : d == 1 ? 0.75f : 1.0f;
}

// ---- the opening hold ----------------------------------------------------------------------------------
// Worked out from the nav once a map, for each side: where the other side walks in its first seconds (its
// spawn to each bomb site and to this side's spawn, 800-3200 units along), and spots a short way from this
// side's spawn with a long line to some of it. Nothing about where anyone is: only the map

struct Opening
{
	char map[64] = "";
	bool built[2] = { false, false };
	std::vector<Vector> spot[2];		// where it's held from
	std::vector<Vector> lane[2];		// ...and what it watches (three per spot)
	std::vector<float> score[2];
	std::string note[2];
};
static Opening s_open;
static int s_openRound[2] = { -1, -1 }, s_openCount[2] = { 0, 0 };

static Vector LsSpawnMid(const char *cls, bool *ok)
{
	Vector sum(0, 0, 0);
	int n = 0;
	CBaseEntity *p = nullptr;
	while ((p = UTIL_FindEntityByClassname(p, cls)) != nullptr)
	{
		sum = sum + p->pev->origin;
		n++;
	}
	*ok = n > 0;
	return n ? sum / float(n) : sum;
}

static void LsOpeningBuild(int side)
{
	LS_PROF("LsOpeningBuild");
	s_open.built[side] = true;
	s_open.spot[side].clear();
	s_open.lane[side].clear();
	s_open.score[side].clear();
	bool okMine, okTheirs;
	Vector mine = LsSpawnMid(side ? "info_player_start" : "info_player_deathmatch", &okMine);
	Vector theirs = LsSpawnMid(side ? "info_player_deathmatch" : "info_player_start", &okTheirs);
	CNavArea *from = okTheirs ? TheNavAreaGrid.GetNearestNavArea(&theirs) : nullptr;
	if (!okMine || !from)
		return;
	// where they walk early
	std::vector<Vector> goals;
	goals.push_back(mine);
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
		goals.push_back(TheCSBots()->GetZone(z)->m_center);
	std::vector<Vector> cross;
	for (const Vector &g : goals)
	{
		CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&g);
		ShortestPathCost cost;
		if (!to || !NavAreaBuildPath(from, to, nullptr, cost))
			continue;
		// (every 80 units along the way, not only area middles: a doorway is a couple of small areas)
		for (CNavArea *a = to; a && a->GetParent(); a = a->GetParent())
		{
			float along = a->GetCostSoFar();
			if (along < 700.0f || along > 3200.0f)
				continue;
			Vector p0 = *a->GetParent()->GetCenter(), p1 = *a->GetCenter();
			float len = float((p1 - p0).Length());
			for (float u = 0.0f; u < len; u += 80.0f)
			{
				Vector at = p0 + (p1 - p0) * (u / Q_max(1.0f, len)) + Vector(0, 0, HalfHumanHeight + 12.0f);
				bool dup = false;
				for (const Vector &c : cross)
					dup = dup || (c - at).IsLengthLessThan(70.0f);
				if (!dup && cross.size() < 400)
					cross.push_back(at);
			}
		}
	}
	if (cross.empty())
		return;
	// spots a short way from its own spawn, and what of that they see from a long way off
	struct Cand { Vector at; float score; Vector lane[3]; };
	std::vector<Cand> cands;
	int step = Q_max(1, int(TheNavAreaList.size()) / 1500), k = 0;
	for (CNavArea *a : TheNavAreaList)
	{
		if (k++ % step || (a->GetAttributes() & NAV_CROUCH))
			continue;
		Vector at = *a->GetCenter();
		float home = float((at - mine).Length2D());
		if (home > 1100.0f || a->GetSizeX() < 24.0f || a->GetSizeY() < 24.0f)
			continue;
		Vector eye = at + Vector(0, 0, HalfHumanHeight + 10.0f);
		Cand c;
		c.at = at;
		c.score = 0.0f;
		int seen = 0;
		Vector found[64];
		for (const Vector &x : cross)
		{
			float d = float((x - eye).Length());
			if (d < 1000.0f || d > 4000.0f || !Clear(eye, x))
				continue;
			c.score += Q_min(d, 2500.0f) / 2500.0f;
			if (seen < 64)
				found[seen++] = x;
		}
		if (seen < 1)
			continue;
		// (and not stood out in its own spawn's open: something beside it)
		int open = 0;
		for (int q = 0; q < 8; q++)
			open += Clear(eye, eye + Vector(BotCOS(q * 45.0f), BotSIN(q * 45.0f), 0.0f) * 120.0f) ? 1 : 0;
		if (open >= 8)
			c.score *= 0.7f;
		c.score -= 0.3f * home / 1100.0f;
		for (int q = 0; q < 3; q++)
			c.lane[q] = found[(q * seen) / 3];
		cands.push_back(c);
	}
	// the best few, apart, and a short walk from its spawn (straight-line near can be the long way round)
	std::sort(cands.begin(), cands.end(), [](const Cand &x, const Cand &y) { return x.score > y.score; });
	CNavArea *home = TheNavAreaGrid.GetNearestNavArea(&mine);
	int tried = 0;
	for (const Cand &c : cands)
	{
		if (s_open.spot[side].size() >= 3 || c.score < 0.5f || tried >= 40)
			break;
		bool near = false;
		for (const Vector &o : s_open.spot[side])
			near = near || (o - c.at).IsLengthLessThan(300.0f);
		if (near)
			continue;
		tried++;
		ShortestPathCost cost;
		CNavArea *at = TheNavAreaGrid.GetNearestNavArea(&c.at);
		float way = home && at ? NavAreaTravelDistance(home, at, cost) : -1.0f;
		if (way < 0.0f || way > 1500.0f)
			continue;
		s_open.spot[side].push_back(c.at);
		s_open.score[side].push_back(c.score);
		for (int q = 0; q < 3; q++)
			s_open.lane[side].push_back(c.lane[q]);
	}
	if (cv_bot_ls_trace.value > 0.0f)
		CONSOLE_ECHO("ls_snipe: opening %s: %d crossing points, %d places see some, best %.1f, %d spots\n", side ? "CT" : "T", int(cross.size()), int(cands.size()), cands.empty() ? 0.0f : cands[0].score, int(s_open.spot[side].size()));
	s_open.note[side] = UTIL_VarArgs("%d crossing points, %d places see some, best %.1f, %d spots", int(cross.size()), int(cands.size()), cands.empty() ? 0.0f : cands[0].score, int(s_open.spot[side].size()));
	if (cv_bot_ls_trace.value > 0.0f)
		for (size_t q = 0; q < s_open.spot[side].size(); q++)
			CONSOLE_ECHO("ls_snipe: opening %s %d at %.0f %.0f %.0f score %.1f\n", side ? "CT" : "T", int(q), s_open.spot[side][q].x, s_open.spot[side][q].y, s_open.spot[side][q].z, s_open.score[side][q]);
}

// The round's first seconds: a sniper on its side's long line to their first crossing, now and then
void CCSBot::LsOpeningTick()
{
	Claim &c = s_claim[entindex()];
	int round = LsRoundSerial();
	// (a kill from it: noted, for the trace)
	if (c.opening && c.openRound == round && pev->frags > c.openFrags)
	{
		c.openFrags = pev->frags;
		LsWhy("opening hold: kill");
	}
	// (over: another round, its time's up, or it was hit - the crossing knows it's there)
	if (c.opening && (c.openRound != round || gpGlobals->time > c.openUntil || c.openUntil > gpGlobals->time + 90.0f || GetTimeSinceAttacked() < 0.3f || !IsAlive()))
	{
		if (c.opening && IsAlive() && c.openRound == round)
			LsWhy("opening hold: done");
		c.opening = false;
	}
	// (on it, and something else sent it somewhere: back to the spot, once a second)
	if (c.opening && c.openRound == round && !IsAttacking() && gpGlobals->time >= c.resumeAt && gpGlobals->time < c.openUntil - 2.0f)
	{
		const Vector *goal = LsHideGoal();
		if (!goal || (*goal - c.spot).Make2D().IsLengthGreaterThan(100.0f))
		{
			c.resumeAt = gpGlobals->time + 1.0f;
			LsOpeningResume();
		}
	}
	if (cv_bot_ls_snipe.value <= 0.0f || cv_bot_ls_snipe_open.value <= 0.0f || !LsFight() || LsSolo() || !LsTeamGame() || !IsAlive() || c.openRound == round)
		return;
	if (!TheCSBots() || TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEATHMATCH || (CSGameRules() && CSGameRules()->IsFreezePeriod()))
		return;
	float t = TheCSBots()->GetElapsedRoundTime();
	if (t > 14.0f || IsBuying())
		return;
	c.openRound = round;
	if (!IsSniper() || m_iTeam < TERRORIST || m_iTeam > CT)
		return;
	// (a person's order, or the side's plan - Tactics - comes first)
	if (IsCarryingBomb() || LsOrderActive() || LsPuppetActive() || IsAttacking() || IsFollowing() || LsPlanOn())
	{
		LsTraceNote(UTIL_VarArgs("opening: busy (bomb %d order %d puppet %d fight %d follow %d plan %d)", IsCarryingBomb(), LsOrderActive(), LsPuppetActive(), IsAttacking(), IsFollowing(), LsPlanOn()));
		return;
	}
	if (Q_strcmp(s_open.map, STRING(gpGlobals->mapname)))
	{
		Q_strlcpy(s_open.map, STRING(gpGlobals->mapname));
		s_open.built[0] = s_open.built[1] = false;
	}
	int side = m_iTeam == CT ? 1 : 0;
	if (!s_open.built[side])
		LsOpeningBuild(side);
	if (s_open.spot[side].empty())
	{
		LsTraceNote(UTIL_VarArgs("opening: no spot on this map (%s)", s_open.note[side].c_str()));
		return;
	}
	if (s_openRound[side] != round)
	{
		s_openRound[side] = round;
		s_openCount[side] = 0;
	}
	// one most rounds on the T side, fewer on the CTs' (they have sites to get to); a second now and then
	float skill = LsSkill(), aggro = LsAggro();
	float odds = (side ? 0.35f : 0.6f) + 0.25f * skill - 0.3f * (aggro - 0.5f) + (LsStyle() == LS_STYLE_AWPER ? 0.2f : 0.0f);
	if (s_openCount[side] >= 1)
		odds = s_openCount[side] >= 2 ? 0.0f : 0.15f * skill;
	if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
	{
		LsTraceNote(UTIL_VarArgs("opening: not this round (%.2f)", odds));
		return;
	}
	// a spot nobody else on the side has
	int pick = -1;
	for (size_t q = 0; q < s_open.spot[side].size() && pick < 0; q++)
	{
		bool taken = false;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && p != this && p->IsAlive() && p->m_iTeam == m_iTeam && s_claim[i].opening && (s_claim[i].spot - s_open.spot[side][q]).IsLengthLessThan(200.0f))
				taken = true;
		}
		if (!taken)
			pick = int(q);
	}
	if (pick < 0)
		return;
	Vector spot = s_open.spot[side][pick];
	PathCost cost(this, FASTEST_ROUTE, true);
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&spot);
	float way = m_lastKnownArea && to ? NavAreaTravelDistance(m_lastKnownArea, to, cost) : -1.0f;
	if (way < 0.0f || way > 1900.0f)
	{
		LsTraceNote(UTIL_VarArgs("opening: too far (%.0f)", way));
		return;
	}
	s_openCount[side]++;
	c.opening = true;
	c.spot = spot;
	c.until = gpGlobals->time + 40.0f;
	c.openLanes = 3;
	for (int q = 0; q < 3; q++)
		c.openLane[q] = s_open.lane[side][pick * 3 + q];
	c.lanesAt = -999.0f;
	SetTask(MOVE_TO_SNIPER_SPOT);
	Run();
	// (there, then the crossing's watched 10-20 s)
	c.openFrags = pev->frags;
	c.openUntil = gpGlobals->time + way / 230.0f + RANDOM_FLOAT(10.0f, 20.0f);
	// (a path worked out this same think - the CT perch's - holds the next one back half a second, and a Hide with no
	// path drops to idle: this one goes ahead)
	m_repathTimer.Invalidate();
	Hide(&spot, c.openUntil - gpGlobals->time, true);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy(UTIL_VarArgs("opening hold %d at %.0f %.0f (%s)", pick, spot.x, spot.y, s_open.note[side].c_str()));
}

bool CCSBot::LsOpeningOn() const
{
	const Claim &c = s_claim[ENTINDEX(ENT(pev))];
	return c.opening && c.openRound == LsRoundSerial();
}

// Back to the opening hold when something else took it off it (a grenade to get away from, the buy's end, a
// look round): from the idle state. True: on its way back
bool CCSBot::LsOpeningResume()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (!c.opening || c.openRound != LsRoundSerial() || now > c.openUntil - 2.0f || IsCarryingBomb() || LsOrderActive() || LsPlanOn())
	{
		c.opening = false;
		return false;
	}
	SetTask(MOVE_TO_SNIPER_SPOT);
	m_repathTimer.Invalidate();
	Hide(&c.spot, c.openUntil - now, true);
	if (!IsHiding())
	{
		c.opening = false;
		return false;
	}
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("opening hold: back to it");
	return true;
}

// Where this side has seen enemies (each think)
void CCSBot::LsSnipeTick()
{
	MapCheck();
	int team = m_iTeam == CT ? 1 : 0;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	// the clock running down, and nobody to shoot at from here: up, and somewhere else (LsSnipeIdle)
	if (now >= c.clockAt || c.clockAt > now + 5.0f)
	{
		c.clockAt = now + RANDOM_FLOAT(1.0f, 2.0f);
		if (cv_bot_ls_snipe.value > 0.0f && LsFight() && IsAlive() && IsSniping() && IsAtHidingSpot() && !IsAttacking() && LsTimeLeft() < 45.0f
			&& TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEATHMATCH && GetTimeSinceLastSawEnemy() > 6.0f && now - c.wentAt > 6.0f)
			Idle();
	}
	if (!m_isEnemyVisible || !m_enemy.IsValid() || (now < c.seenAt && c.seenAt < now + 5.0f))
		return;
	c.seenAt = now + 2.0f;
	Seen &s = s_seen[team];
	s.at[s.next] = m_enemy->pev->origin;
	s.next = (s.next + 1) % SEEN_MAX;
	s.n = Q_min(s.n + 1, SEEN_MAX);
}

// Put down by a teleport where teammates come in too (fun_allinone's arenas: everyone on one spot): a step off it,
// toward the side with nobody there, before the way on - not a queue on the landing pad
void CCSBot::LsArrivalPostUpdate()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (!IsAlive() || !LsFight() || cv_bot_ls_snipe.value <= 0.0f)
	{
		c.lastLife = -1;
		return;
	}
	bool jumped = c.lastLife == m_iNumSpawns && (pev->origin - c.lastPos).IsLengthGreaterThan(400.0f);
	c.lastPos = pev->origin;
	c.lastLife = m_iNumSpawns;
	if (jumped)
	{
		c.arriveUntil = 0.0f;
		// (teammates here or coming: the same landing)
		int mates = 0;
		Vector away(0, 0, 0);
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || BotRelationship(p) != BOT_TEAMMATE)
				continue;
			Vector d = pev->origin - p->pev->origin;
			if (d.IsLengthLessThan(300.0f))
			{
				mates++;
				away = away + d.Normalize() * (300.0f - float(d.Length()));
			}
		}
		if (mates == 0)
			return;
		float best = -1.0e9f;
		for (int k = 0; k < 12; k++)
		{
			float yaw = k * 30.0f + RANDOM_FLOAT(-10.0f, 10.0f);
			Vector dir(BotCOS(yaw), BotSIN(yaw), 0.0f);
			TraceResult tr;
			UTIL_TraceHull(pev->origin, pev->origin + dir * 180.0f, ignore_monsters, human_hull, edict(), &tr);
			float room = 180.0f * tr.flFraction;
			if (room < 70.0f)
				continue;
			Vector to = pev->origin + dir * (room - 16.0f);
			UTIL_TraceLine(to, to - Vector(0, 0, 80.0f), ignore_monsters, edict(), &tr);
			if (tr.flFraction >= 1.0f)
				continue;
			float score = room + (away.Make2D().IsLengthGreaterThan(1.0f) ? 120.0f * DotProduct(dir.Make2D(), away.Make2D().Normalize()) : 0.0f) + RANDOM_FLOAT(0.0f, 40.0f);
			if (score > best)
			{
				best = score;
				c.stepTo = to;
			}
		}
		if (best > -1.0e8f)
		{
			c.arriveUntil = now + 1.2f;
			LsWhy("landed: a step off the pad");
		}
		return;
	}
	if (now < c.arriveUntil && !IsAttacking() && (c.stepTo - pev->origin).Make2D().IsLengthGreaterThan(20.0f))
	{
		Run();
		MoveTowardsPosition(&c.stepTo);
	}
}

// Teleported onto the spot someone else was just put down on (fun_allinone's sniper towers: everyone lands on
// the one spot): stuck inside each other, neither able to move - whole rounds stood there in a stack. After a
// moment the bot's put beside them, on the same floor, with nothing between
void CCSBot::LsUnstackTick()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	bool in = false;
	if (IsAlive() && pev->solid == SOLID_SLIDEBOX && !pev->velocity.IsLengthGreaterThan(40.0f))
	{
		for (int i = 1; i <= gpGlobals->maxClients && !in; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || p->pev->solid != SOLID_SLIDEBOX)
				continue;
			in = pev->absmin.x + 4.0f < p->pev->absmax.x - 4.0f && pev->absmax.x - 4.0f > p->pev->absmin.x + 4.0f
				&& pev->absmin.y + 4.0f < p->pev->absmax.y - 4.0f && pev->absmax.y - 4.0f > p->pev->absmin.y + 4.0f
				&& pev->absmin.z + 4.0f < p->pev->absmax.z - 4.0f && pev->absmax.z - 4.0f > p->pev->absmin.z + 4.0f;
		}
	}
	if (!in)
	{
		c.inSince = 0.0f;
		return;
	}
	if (c.inSince <= 0.0f || c.inSince > now)
		c.inSince = now + 0.001f;
	// (one at a time: the lower one may be walking off already)
	if (now - c.inSince < 0.4f + 0.05f * entindex())
		return;
	c.inSince = 0.0f;
	int hull = (pev->flags & FL_DUCKING) ? head_hull : human_hull;
	float turn = RANDOM_FLOAT(0.0f, 360.0f);
	for (float out = 36.0f; out <= 108.0f; out += 24.0f)
		for (int k = 0; k < 8; k++)
		{
			Vector to = pev->origin + Vector(BotCOS(turn + k * 45.0f), BotSIN(turn + k * 45.0f), 0.0f) * out;
			TraceResult tr;
			UTIL_TraceLine(pev->origin, to, ignore_monsters, edict(), &tr);
			if (tr.flFraction < 1.0f)
				continue;
			UTIL_TraceHull(to, to, dont_ignore_monsters, hull, edict(), &tr);
			if (tr.fStartSolid || tr.fAllSolid)
				continue;
			UTIL_TraceLine(to, to - Vector(0, 0, 160.0f), ignore_monsters, edict(), &tr);
			if (tr.flFraction >= 1.0f)
				continue;
			UTIL_SetOrigin(pev, to);
			ResetStuckMonitor();
			LsWhy("out of a stack");
			return;
		}
}

// How far it can see down the middle of its view and just round it: false a wall, the floor or the sky
static bool LsViewOpen(CCSBot *me, float *dist)
{
	static const float at[5][2] = { { 0.0f, 0.0f }, { 1.5f, 0.0f }, { -1.5f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f } };
	Vector eye = me->GetEyePosition();
	float middle = 0.0f;
	int open = 0;
	for (int k = 0; k < 5; k++)
	{
		Vector ang(me->pev->v_angle.x + at[k][1], me->pev->v_angle.y + at[k][0], 0.0f);
		UTIL_MakeVectors(ang);
		TraceResult tr;
		UTIL_TraceLine(eye, eye + gpGlobals->v_forward * 4096.0f, ignore_monsters, ignore_glass, me->edict(), &tr);
		float d = 4096.0f * tr.flFraction;
		// (over everything, into the sky)
		bool sky = tr.flFraction < 1.0f && me->pev->v_angle.x < -6.0f && UTIL_PointContents(tr.vecEndPos + gpGlobals->v_forward * 2.0f) == CONTENTS_SKY;
		// (the floor not far off's a floor)
		if (d > 500.0f && !sky && !(tr.flFraction < 1.0f && tr.vecPlaneNormal.z > 0.7f && me->pev->v_angle.x > 12.0f && d < 900.0f))
			open++;
		if (k == 0)
			middle = d;
	}
	*dist = middle;
	return open >= 3 && me->pev->v_angle.x < 30.0f && me->pev->v_angle.x > -30.0f;
}

// The scope's some use now: someone in view, or a way they'd come
bool CCSBot::LsScopeUseful()
{
	float dist;
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f)
		return true;
	// (off the ground, or someone close - a scout in low gravity, a knife fight's range: the rifle unscoped)
	if (!(pev->flags & FL_ONGROUND))
		return false;
	if (m_enemy.IsValid() && (m_enemy->pev->origin - pev->origin).IsLengthLessThan(LsSkill() > 0.4f ? 500.0f : 350.0f))
		return false;
	if (IsEnemyVisible())
		return true;
	// (on the run or in the air, after someone gone from view: not down a scope)
	if (pev->velocity.IsLengthGreaterThan(120.0f) || !(pev->flags & FL_ONGROUND))
		return false;
	return LsViewOpen(this, &dist);
}

bool CCSBot::LsSnipeScopes() const
{
	return LsFight() && cv_bot_ls_snipe.value > 0.0f;
}

// Where someone could come into view from where it's sat: the ways they've been seen, the ways in, the floor a
// long way off on the enemy's side - only ones with a clear line to them, each a different way
static void LsSnipeLanes(CCSBot *me, Claim &c, const Vector *ways, int nWays)
{
	c.lanes = 0;
	Vector eye = me->GetEyePosition();
	Vector theirs(0, 0, 0), mine(0, 0, 0);
	int nTheirs = 0, nMine = 0;
	CBaseEntity *p = nullptr;
	while ((p = UTIL_FindEntityByClassname(p, me->m_iTeam == CT ? "info_player_deathmatch" : "info_player_start")) != nullptr && nTheirs < 8)
	{
		theirs = theirs + p->pev->origin;
		nTheirs++;
	}
	p = nullptr;
	while ((p = UTIL_FindEntityByClassname(p, me->m_iTeam == CT ? "info_player_start" : "info_player_deathmatch")) != nullptr && nMine < 8)
	{
		mine = mine + p->pev->origin;
		nMine++;
	}
	if (nTheirs)
		theirs = theirs / float(nTheirs);
	if (nMine)
		mine = mine / float(nMine);
	struct Found { Vector at; float weight; };
	std::vector<Found> found;
	auto look = [&](const Vector &at, float weight) {
		float d = float((at - eye).Length());
		if (d < 500.0f || d > 4000.0f || Q_fabs(at.z - eye.z) > 0.45f * d || !Clear(eye, at))
			return;
		Found f;
		f.at = at;
		f.weight = weight * (0.5f + Q_min(d, 1500.0f) / 1500.0f);
		found.push_back(f);
	};
	const Seen &s = s_seen[me->m_iTeam == CT ? 1 : 0];
	for (int k = 0; k < s.n; k++)
		look(s.at[k], 3.0f);
	for (int k = 0; k < nWays; k++)
		look(ways[k] + Vector(0, 0, HalfHumanHeight + 12.0f), 2.0f);
	int step = Q_max(1, int(TheNavAreaList.size()) / 160), n = RANDOM_LONG(0, step - 1);
	for (CNavArea *area : TheNavAreaList)
	{
		if (n++ % step)
			continue;
		Vector at = *area->GetCenter() + Vector(0, 0, HalfHumanHeight + 12.0f);
		// (their side of it)
		bool ahead = nTheirs && nMine && (at - theirs).Length() - (at - mine).Length() < (eye - theirs).Length() - (eye - mine).Length();
		look(at, ahead ? 1.0f : 0.4f);
	}
	while (c.lanes < 5 && !found.empty())
	{
		size_t top = 0;
		for (size_t k = 1; k < found.size(); k++)
			if (found[k].weight > found[top].weight)
				top = k;
		Vector to = found[top].at - eye;
		float yaw = atan2f(float(to.y), float(to.x)) * 57.2958f, weight = 0.0f;
		c.lane[c.lanes] = found[top].at;
		for (size_t k = found.size(); k-- > 0; )
		{
			Vector o = found[k].at - eye;
			float off = atan2f(float(o.y), float(o.x)) * 57.2958f - yaw;
			off = float(fmod(off + 540.0f, 360.0f)) - 180.0f;
			if (Q_fabs(off) < 14.0f)
			{
				weight += found[k].weight;
				found.erase(found.begin() + k);
			}
		}
		c.laneWeight[c.lanes++] = Q_min(weight, 12.0f);
	}
}

// Holding a spot with a scoped rifle: eyes on a way someone could come, another now and then; the scope up only
// with a clear long view down one (near: the first zoom, a long lane: the second), and down off a wall, the
// floor, or on the move
void CCSBot::LsScopeTick()
{
	if (!LsSnipeScopes() || !IsAlive() || !IsUsingSniperRifle())
		return;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	bool holding = IsAtHidingSpot() && !IsAttacking() && !IsEnemyVisible();
	bool scoped = IsUsingScope();
	if (c.lookAt > now + 20.0f || c.pressAt > now + 5.0f || c.noScope > now + 10.0f || c.lanesAt > now)
	{
		c.lookAt = c.pressAt = c.noScope = 0.0f;
		c.lanesAt = -999.0f;
	}
	if (holding && !IsLookingAtSpot(PRIORITY_HIGH))
	{
		if ((pev->origin - c.laneFrom).IsLengthGreaterThan(48.0f) || now - c.lanesAt > 25.0f)
		{
			c.laneFrom = pev->origin;
			c.lanesAt = now;
			c.lookAt = 0.0f;
			if (c.opening)
			{
				c.lanes = c.openLanes;
				for (int q = 0; q < c.openLanes; q++)
				{
					c.lane[q] = c.openLane[q];
					c.laneWeight[q] = 1.0f;
				}
			}
			else
				LsSnipeLanes(this, c, m_approachPoint, m_approachPointCount);
		}
		if (c.lanes > 0 && now >= c.lookAt && GetTimeSinceLastSawEnemy() > 2.0f)
		{
			float sum = 0.0f;
			for (int k = 0; k < c.lanes; k++)
				sum += c.laneWeight[k];
			float roll = RANDOM_FLOAT(0.0f, sum);
			int pick = 0;
			while (pick < c.lanes - 1 && roll > c.laneWeight[pick])
				roll -= c.laneWeight[pick++];
			float hold = RANDOM_FLOAT(4.0f, 9.0f);
			c.lookAt = now + hold;
			ClearLookAt();
			SetLookAt("Loner-Strike: lane", &c.lane[pick], PRIORITY_MEDIUM, hold, false, 3.0f);
		}
	}
	if (!scoped && !holding)
	{
		c.badSince = 0.0f;
		return;
	}
	float dist = 0.0f;
	bool open = LsViewOpen(this, &dist);
	// (in the air, or them right there: out of the scope at once - straight out, not round the zoom levels)
	if (scoped && !m_bResumeZoom && now >= c.pressAt && (!(pev->flags & FL_ONGROUND)
		|| (m_enemy.IsValid() && IsEnemyVisible() && (m_enemy->pev->origin - pev->origin).IsLengthLessThan(LsSkill() > 0.4f ? 500.0f : 350.0f))))
	{
		m_iFOV = pev->fov = DEFAULT_FOV;
		ResetMaxSpeed();
		c.pressAt = now + 0.3f;
		c.noScope = now + 0.8f;
		return;
	}
	if (scoped && !IsEnemyVisible() && !m_bResumeZoom)
	{
		// (and the far zoom's for a long way off)
		bool moving = pev->velocity.IsLengthGreaterThan(60.0f) && !(c.peek > 0);
		bool bad = !open || (GetZoomLevel() == HIGH_ZOOM && dist < 1000.0f) || moving || IsActiveWeaponReloading();
		if (!bad)
			c.badSince = 0.0f;
		else if (c.badSince <= 0.0f || c.badSince > now)
			c.badSince = now;
		else if (now - c.badSince > (moving ? 0.1f : 0.2f + 0.35f * (1.0f - LsSkill())) && now >= c.pressAt)
		{
			// (the button goes round: near zoom, far zoom, out)
			c.pressAt = now + 0.3f;
			c.noScope = now + 1.5f;
			c.lookAt = Q_min(c.lookAt, now + 0.2f);
			// (straight out: the button would go through the far zoom first)
			m_iFOV = pev->fov = DEFAULT_FOV;
			ResetMaxSpeed();
		}
		if (bad)
			return;
	}
	else
		c.badSince = 0.0f;
	// up, or the other zoom (the newer ones wait till they see someone)
	if (!holding || !open || dist < 700.0f || IsSafe() || IsActiveWeaponReloading() || IsViewMoving() || LsSkill() < 0.4f || now < c.noScope || now < c.pressAt
		|| !IsNotMoving())
		return;
	int have = int(GetZoomLevel());
	int want = dist > (have == int(HIGH_ZOOM) ? 1500.0f : 2000.0f) ? int(HIGH_ZOOM) : int(LOW_ZOOM);
	if (have != want)
	{
		c.pressAt = now + 0.4f;
		SecondaryAttack();
	}
}

// The spot to snipe from, walked to from an area within a range (false: none worth it)
bool CCSBot::LsSnipePick(CNavArea *source, float range, Vector *out)
{
	LS_PROF("LsSnipePick");
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || !source || !IsSniper() || LsZpOn())
		return false;
	MapCheck();
	float now = gpGlobals->time;
	Spots spots;
	spots.me = this;
	spots.from = *source->GetCenter();
	spots.range = range;
	SearchSurroundingAreas(source, source->GetCenter(), spots, range);
	if (spots.list.empty())
		return false;

	// what it's judged by: where enemies have been seen, and (below) where they'd be
	Vector pts[VIEW_POINTS];
	bool seen[VIEW_POINTS];
	int n = 0;
	const Seen &s = s_seen[m_iTeam == CT ? 1 : 0];
	for (int tries = 0; tries < 40 && n < 10 && s.n > 0; tries++)
	{
		Vector at = s.at[RANDOM_LONG(0, s.n - 1)];
		if ((at - pev->origin).IsLengthGreaterThan(4500.0f))
			continue;	// (another room of a fun map)
		seen[n] = true;
		pts[n++] = at;
	}
	// the other side's windows: sniper spots well off (the marked ones first)
	std::vector<Vector> off, offMarked;
	// and round about where they'd be: the floor somewhere near an enemy
	std::vector<Vector> about;
	int skip = 0;
	for (CNavArea *area : TheNavAreaList)
	{
		const Vector &c = *area->GetCenter();
		float d = float((c - spots.from).Length());
		if (d < 700.0f || d > 4000.0f)
			continue;
		for (const HidingSpot *spot : *area->GetHidingSpotList())
			if (spot->IsIdealSniperSpot())
				(spot->GetFlags() & LS_SPOT_HINT ? offMarked : off).push_back(*spot->GetPosition() + Vector(0, 0, HalfHumanHeight));
		CBasePlayer *p = UTIL_PlayerByIndex(1 + skip++ % gpGlobals->maxClients);
		if (p && p->IsAlive() && IsEnemy(p) && (p->pev->origin - c).IsLengthLessThan(700.0f))
			about.push_back(c + Vector(0, 0, HalfHumanHeight));
	}
	for (int q = 0; q < 8 && !(offMarked.empty() && off.empty()); q++)
	{
		std::vector<Vector> &from = offMarked.empty() || (q >= 6 && !off.empty()) ? off : offMarked;
		seen[n] = !offMarked.empty();
		pts[n++] = from[RANDOM_LONG(0, int(from.size()) - 1)];
	}
	for (int q = 0; q < 8 && !about.empty() && n < VIEW_POINTS; q++)
	{
		seen[n] = false;
		pts[n++] = about[RANDOM_LONG(0, int(about.size()) - 1)];
	}

	std::vector<const HidingSpot *> marked;
	for (const HidingSpot *spot : spots.list)
		if ((spot->GetFlags() & LS_SPOT_HINT) && spot->IsIdealSniperSpot())
			marked.push_back(spot);
	int hints = int(marked.size());

	Claim &mine = s_claim[entindex()];
	float skill = LsSkill();
	float best = -1.0e9f;
	const HidingSpot *pBest = nullptr;
	bool bestStand = false;
	for (int k = 0; k < 32; k++)
	{
		const HidingSpot *spot = int(spots.list.size()) <= 32 ? (k < int(spots.list.size()) ? spots.list[k] : nullptr)
			: spots.list[RANDOM_LONG(0, int(spots.list.size()) - 1)];
		if (!spot)
			break;
		// (marked by a person: those first, however many others there are)
		if (hints > 0 && k < 16)
			spot = marked[RANDOM_LONG(0, hints - 1)];
		const Vector &at = *spot->GetPosition();
		float score = RANDOM_FLOAT(0.0f, 0.2f + 0.4f * (1.0f - skill));
		// the others' spots
		float mate = 1.0e9f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || BotRelationship(p) != BOT_TEAMMATE)
				continue;
			float d = float((p->pev->origin - at).Length());
			// (one on the move won't be there by then)
			if (p->pev->velocity.Make2D().IsLengthGreaterThan(100.0f))
				d += 150.0f;
			mate = Q_min(mate, d);
			if (s_claim[i].until > now && s_claim[i].until < now + 120.0f)
				mate = Q_min(mate, float((s_claim[i].spot - at).Length()));
			if (p->IsBot())
				if (const Vector *goal = static_cast<CCSBot *>(p)->LsHideGoal())
					mate = Q_min(mate, float((*goal - at).Length()));
		}
		if (mate < APART)
			score -= 1.5f;
		else if (mate < 600.0f)
			score -= 0.4f * (600.0f - mate) / (600.0f - APART);
		score -= 0.25f * Q_min(2.0f, float((at - pev->origin).Length()) / 1500.0f);
		if (now - mine.lastAt < 45.0f && (at - mine.last).IsLengthLessThan(150.0f))
			score -= 0.6f;
		if (spot->GetFlags() & LS_SPOT_HINT)
			score += 0.5f;
		if (spot->IsIdealSniperSpot())
			score += 0.1f;
		if (score + 2.0f < best)
			continue;
		// what it sees, sat there
		Vector eye = at + Vector(0, 0, 30.0f);
		float sight = 0.0f;
		Vector shown[3];
		int nShown = 0;
		// (nothing from down there: stood up, over a window's sill)
		bool stand = true;
		for (int q = 0; q < n && stand; q++)
			stand = !Clear(eye, pts[q]);
		if (stand)
			eye.z += 23.0f;
		for (int q = 0; q < n; q++)
		{
			float d = float((pts[q] - at).Length());
			if (!Clear(eye, pts[q]))
				continue;
			sight += (seen[q] ? 1.5f : 0.6f) * (d < 500.0f ? 0.2f : d < 900.0f ? 0.6f : 1.0f);
			if (seen[q] ? nShown < 3 : nShown < 2)
				shown[nShown++] = pts[q];
		}
		// (marked by a person: taken at their word)
		if ((spot->GetFlags() & LS_SPOT_HINT) && spot->IsIdealSniperSpot())
			sight = Q_max(sight, 2.5f);
		if (sight <= 0.0f)
			continue;
		score += 2.0f * Q_min(1.0f, sight / 6.0f);
		// a step to the side: out of their sight
		float cover = 0.0f;
		for (int q = 0; q < nShown; q++)
		{
			Vector dir = (shown[q] - at).Normalize();
			Vector side(-dir.y, dir.x, 0.0f);
			bool hid = false;
			for (int way = -1; way <= 1 && !hid; way += 2)
			{
				TraceResult tr;
				UTIL_TraceLine(eye, eye + side * (64.0f * way), ignore_monsters, nullptr, &tr);
				hid = tr.flFraction < 1.0f || !Clear(eye + side * (64.0f * way), shown[q]);
			}
			cover += hid ? 1.0f : 0.0f;
		}
		if (nShown)
			score += 0.8f * cover / nShown;
		// out on the floor
		int open = 0;
		for (int q = 0; q < 8; q++)
			open += Clear(eye, eye + Vector(BotCOS(q * 45.0f), BotSIN(q * 45.0f), 0.0f) * 100.0f) ? 1 : 0;
		if (open >= 7)
			score -= 0.8f;
		if (score > best)
		{
			best = score;
			pBest = spot;
			bestStand = stand;
		}
	}
	// (nothing but crowded or blind ones)
	if (!pBest || best < -0.2f)
		return false;
	*out = *pBest->GetPosition();
	mine.last = out[0];
	mine.lastAt = now;
	mine.spot = *out;
	mine.stand = bestStand;
	mine.until = now + 25.0f;
	return true;
}

// At its spot: on its feet (a sill it can't see over sat down), not crouched
bool CCSBot::LsSnipeStands() const
{
	const Claim &c = s_claim[ENTINDEX(ENT(pev))];	// (entindex() isn't const: Visual Studio)
	return cv_bot_ls_snipe.value > 0.0f && c.stand && IsSniping() && (pev->origin - c.spot).Make2D().IsLengthLessThan(60.0f);
}

// A sniper with no bomb or hostages to mind: to a spot, or (false) hunting
bool CCSBot::LsSnipeIdle()
{
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || !IsSniper() || LsZpOn() || LsZeOn() || !m_lastKnownArea)
		return false;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	int round = LsRoundSerial();
	int style = LsStyle();
	float odds = 0.9f - 0.45f * LsAggro() + (style == LS_STYLE_AWPER || style == LS_STYLE_CAMPER ? 0.15f : style == LS_STYLE_RUSHER ? -0.25f : 0.0f);
	// (sat at one and nobody came: gone looking, mostly; the last one left too)
	if (c.round == round && now - c.wentAt < 60.0f && GetTimeSinceLastSawEnemy() > now - c.wentAt)
		odds *= 0.35f;
	if (!GetFriendsRemaining())
		odds *= 0.6f;
	// (time short: some go in after them where there's a way on foot; the rest have a look from somewhere else)
	float left = LsTimeLeft();
	bool late = left < 45.0f;
	if (late && m_lastKnownArea)
	{
		odds = 1.0f;
		if (RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.5f * LsAggro())
		{
			CBasePlayer *pNear = nullptr;
			float nearest = 1.0e9f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || !p->IsAlive() || !IsEnemy(p) || (p->pev->origin - pev->origin).Length() >= nearest)
					continue;
				nearest = float((p->pev->origin - pev->origin).Length());
				pNear = p;
			}
			PathCost cost(this, FASTEST_ROUTE, true);
			CNavArea *to = pNear ? TheNavAreaGrid.GetNearestNavArea(&pNear->pev->origin) : nullptr;
			if (to && NavAreaTravelDistance(m_lastKnownArea, to, cost) >= 0.0f)
			{
				// (about where they'd be, not a beeline to them)
				Vector at = *to->GetCenter();
				SetTask(SEEK_AND_DESTROY);
				Run();
				MoveTo(&at, FASTEST_ROUTE);
				LsWhy("time's short: goes in");
				return true;
			}
		}
	}
	// (low gravity - a scoutzknivez: the fight's in the air, a spot's only a moment's rest)
	static cvar_t *s_gravity = nullptr;
	if (!s_gravity)
		s_gravity = CVAR_GET_POINTER("sv_gravity");
	bool air = s_gravity && s_gravity->value < 500.0f;
	if (air)
		odds *= 0.35f;
	// (deathmatch: now and then, and not for long; the Fun mode says deathmatch too, but it's rounds)
	bool dm = LsSolo() && !LsIoOn();
	if (dm)
		odds *= 0.4f;
	if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
		return false;
	Vector spot;
	if (!LsSnipePick(m_lastKnownArea, 2000.0f, &spot))
		return false;
	c.round = round;
	c.wentAt = now;
	SetTask(MOVE_TO_SNIPER_SPOT);
	Run();
	Hide(&spot, dm || air || late ? RANDOM_FLOAT(5.0f, 9.0f) : RANDOM_FLOAT(12.0f, 22.0f), true);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("to a sniper spot");
	return true;
}

// Scoped, and the shot not there yet: the crosshair on the sill they're behind, above or below them, still
// swinging, or on someone running across - a person waits for it, the better ones longer; a new player fires
bool CCSBot::LsSnipeHoldFire()
{
	if (LsScopeHelp() <= 0.0f || !IsUsingScope() || !m_enemy.IsValid() || LsZpOn())
		return false;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time, skill = LsSkill();
	Vector eye = GetEyePosition();
	float range = float((m_enemy->pev->origin - eye).Length());
	if (range < 350.0f)
		return false;
	if (now - c.holdLast > 1.0f)
		c.holdSince = now;
	c.holdLast = now;
	if (now - c.holdSince > 0.3f + 1.7f * skill)
	{
		c.holdSince = now + 0.2f;	// (long enough: lets it go, and starts over)
		return false;
	}
	UTIL_MakeVectors(pev->v_angle);
	Vector fwd = gpGlobals->v_forward;
	// up and down as well as across (the trigger only looked across)
	Vector at = eye + fwd * range;
	// (the crosshair over them or under their feet: the better ones wait till it's on the body)
	float lo = m_enemy->pev->origin.z - 30.0f * (1.0f - 0.6f * skill), hi = m_enemy->pev->origin.z + m_enemy->pev->view_ofs.z + 6.0f - 8.0f * skill;
	if (at.z < lo || at.z > hi)
		return true;
	if (Q_fabs(m_lookYawVel) > 12.0f + 30.0f * (1.0f - skill))
		return true;
	// something in the way of it
	if (skill > 0.2f)
	{
		TraceResult tr;
		UTIL_TraceLine(eye, eye + fwd * (range - 40.0f), ignore_monsters, edict(), &tr);
		if (tr.flFraction < 1.0f && !(tr.pHit && FClassnameIs(tr.pHit, "func_breakable")))
			return true;
	}
	// running across, a long way off: it waits for them to stop or turn
	if (skill > 0.45f && range > 800.0f)
	{
		Vector v = m_enemy->pev->velocity;
		v.z = 0.0f;
		Vector across(-fwd.y, fwd.x, 0.0f);
		if (Q_fabs(DotProduct(v, across)) > 140.0f && now - c.holdSince < 0.9f)
			return true;
	}
	return false;
}

// Its shot's gone and the bolt's coming back: a step behind something (or down behind it), as people do who
// want to see the next one. False: nothing to get behind, or it just stands there
bool CCSBot::LsSnipeStepOut()
{
	if (cv_bot_ls_snipe.value <= 0.0f || !m_enemy.IsValid() || IsUsingLadder())
		return false;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (now - c.peekAt > 1.0f)
		c.peek = 0;
	c.peekAt = now;
	if (c.peek == 0)
	{
		if (c.opening)
			LsWhy("opening hold: shot");
		c.peek = -1;
		if (RANDOM_FLOAT(0.0f, 1.0f) > 0.3f + 0.6f * LsSkill() || !(pev->flags & FL_ONGROUND))
			return false;
		Vector from = m_enemy->pev->origin + m_enemy->pev->view_ofs;
		c.home = pev->origin;
		// down behind it
		TraceResult tr;
		if (!(pev->flags & FL_DUCKING) && !Clear(from, pev->origin + Vector(0, 0, -6.0f)))
		{
			c.peek = 1;
			c.hide = pev->origin;
			c.hideDuck = true;
		}
		float turn = float(RANDOM_LONG(0, 7)) * 45.0f;
		for (float out = 40.0f; out <= 88.0f && c.peek < 0; out += 24.0f)
			for (int k = 0; k < 8; k++)
			{
				Vector to = pev->origin + Vector(BotCOS(turn + k * 45.0f), BotSIN(turn + k * 45.0f), 0.0f) * out;
				if (Clear(from, to + pev->view_ofs) || Clear(from, to))
					continue;
				UTIL_TraceHull(pev->origin, to, dont_ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, edict(), &tr);
				if (tr.flFraction < 1.0f || tr.fStartSolid)
					continue;
				UTIL_TraceLine(to, to - Vector(0, 0, 64.0f), ignore_monsters, edict(), &tr);
				if (tr.flFraction >= 1.0f)
					continue;
				c.peek = 1;
				c.hide = to;
				c.hideDuck = false;
				break;
			}
		if (c.peek == 1)
			LsWhy(c.hideDuck ? "bolt: down" : "bolt: out of sight");
	}
	if (c.peek != 1)
		return false;
	c.peekFrom = now + 0.01f;
	if (c.hideDuck)
		Crouch();
	else if ((c.hide - pev->origin).Make2D().IsLengthGreaterThan(10.0f))
		MoveTowardsPosition(&c.hide);
	return true;
}

// ...and back out for another look, not to quite the same place (true: at it)
bool CCSBot::LsSnipePeekBack()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (c.peek <= 0 || now - c.peekAt > 1.0f)
		return false;
	c.peekAt = now;
	if (c.peek == 1)
	{
		c.peek = 2;
		c.peekFrom = now + RANDOM_FLOAT(0.1f, 0.9f) * (1.3f - LsAggro());
		if (!c.hideDuck)
			c.home = c.home + (c.home - c.hide) * RANDOM_FLOAT(-0.2f, 0.25f);
	}
	if (now < c.peekFrom)
		return true;
	if (IsEnemyVisible() || now - c.peekFrom > 1.5f || (!c.hideDuck && (c.home - pev->origin).Make2D().IsLengthLessThan(12.0f)))
	{
		if (c.hideDuck)
			StandUp();
		c.peek = 0;
		return false;
	}
	if (c.hideDuck)
		StandUp();
	else
		MoveTowardsPosition(&c.home);
	return true;
}

// The side's AWP: once there's the money, about one a side buys one - the ones who like it (an AWPer's
// style, a sniper's favourites), else now and then the one on the team who'd most like to. Not every
// round, not on a close map, not on a save. True: it asked for one
static int s_awpRound[2] = { -1, -1 }, s_awpBy[2][2];
bool CCSBot::LsBuyAwp()
{
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || LsSolo() || !TheCSBots()->AllowSnipers() || LsSavingMoney() || m_bHasPrimary
		|| m_iAccount < 4750 + 650 || LsMapLean() < 0 || !LsTeamGame())
		return false;
	int side = m_iTeam == CT ? 1 : 0, round = LsRoundSerial();
	if (s_awpRound[side] != round)
	{
		s_awpRound[side] = round;
		s_awpBy[side][0] = s_awpBy[side][1] = 0;
	}
	// how much this one wants it: its style, its favourites, its own taste, and how good it is
	auto taste = [](CCSBot *b) {
		float t = 0.55f * b->LsTrait(0x5A01) + 0.25f * b->LsSkill();
		if (b->LsStyle() == LS_STYLE_AWPER)
			t += 0.8f;
		const BotProfile *pr = b->GetProfile();
		if (pr && pr->GetWeaponPreferenceCount() && (pr->GetWeaponPreference(0) == WEAPON_AWP || pr->GetWeaponPreference(0) == WEAPON_SCOUT))
			t += 0.6f;
		return t;
	};
	float mine = taste(this);
	// (already one on the side, or on its way: a second only for a keen one, now and then)
	int have = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == this || !p->IsAlive() || p->m_iTeam != m_iTeam)
			continue;
		for (CBasePlayerItem *it = p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]; it; it = it->m_pNext)
			have += (it->m_iId == WEAPON_AWP) ? 1 : 0;
	}
	have += (s_awpBy[side][0] != 0) + (s_awpBy[side][1] != 0);
	if (have >= 2 || (have == 1 && !(mine > 1.1f && LsTrait(0x5A02 + round % 7) < 0.3f)))
		return false;
	// (none yet: the keenest bot that could, unless nobody's keen this round)
	if (have == 0 && mine < 0.9f)
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsBot() || !p->IsAlive() || p->m_iTeam != m_iTeam || p->m_bHasPrimary || p->m_iAccount < 4750 + 650)
				continue;
			if (taste(static_cast<CCSBot *>(p)) > mine)
				return false;
		}
		if (mine < 0.45f || LsTrait(0x5A03 + round % 11) > 0.75f)
			return false;
	}
	s_awpBy[side][s_awpBy[side][0] ? 1 : 0] = entindex();
	ClientCommand("awp");
	LsWhy("buys the side's AWP");
	return true;
}

// A fight from a spot is over: another one near by (false: none)
bool CCSBot::LsSnipeMoveOn()
{
	// (the opening hold: they know it's there now - on with the round)
	Claim &o = s_claim[entindex()];
	if (o.opening)
	{
		// (hit, or nearly out of its time: on with the round; else back on the line for the next one through)
		if (GetTimeSinceAttacked() < 3.0f || gpGlobals->time > o.openUntil - 3.0f || !LsOpeningResume())
		{
			o.opening = false;
			Idle();
			LsWhy("opening hold: done");
		}
		return true;
	}
	if (TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEATHMATCH || (LsSolo() && !LsIoOn()) || !m_lastKnownArea)
		return false;
	Vector spot;
	if (!LsSnipePick(m_lastKnownArea, 800.0f, &spot))
		return false;
	s_claim[entindex()].wentAt = gpGlobals->time;
	SetTask(MOVE_TO_SNIPER_SPOT);
	Run();
	Hide(&spot, RANDOM_FLOAT(10.0f, 18.0f), true);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("another sniper spot");
	return true;
}
