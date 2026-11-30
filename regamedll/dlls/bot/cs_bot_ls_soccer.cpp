/*
*
*   Loner-Strike additions to the CZ bots: SoccerJam (knife football - kick the ball into the other
*   side's goal). The brain plays it the way a pub team does, with its own movement and its own
*   aim, instead of the mode plugin's old bot helper setting the bots' velocity.
*
*   bot_ls_soccer 1 (the default; with bot_ls_fight on): nothing until the map has a SoccerJam ball
*   (PwnBall) and both goal nets (soccerjam_goalnet, team 1 and 2). Then, per team:
*   - roles, kept while they fit: a keeper (the most careful bot, on teams of three or more),
*     defenders and attackers (the bolder half up front)
*   - a loose ball: the one who'd be on it soonest goes (two on a bigger team when the second isn't
*     far behind, or when the first is a person, who may not go), running at where the ball is going
*     to be (the better ones read it further ahead); now and then a ball-hog goes anyway. Everyone
*     else takes up a spot: attackers ahead of the ball and out wide, open for a pass; defenders
*     between the ball and their goal; nobody on top of a teammate, nobody inside the other side's
*     mascot (it hurts, and it kills a carrier)
*   - the carrier runs at the goal, weaves past whoever's in the way, turbos (the plugin's turbo, on
*     the reload key), and shoots for a corner when it's in range with a clear line - before the
*     mascot can get it (first time when it comes to it in range facing the goal; the corner
*     away from the keeper, when it looks). Under pressure, or now and then when a teammate is
*     better placed, it passes; near its own goal with nobody to give it to, it clears. Kicks are
*     aimed with the bot's own view and kicked (use) once the view is on the spot, or roughly
*     round to it after a moment (rougher for a weak or rushed one): a weak or rushed one goes wide
*   - the other side has it: the nearest one or two go and knife the carrier (the brain's own knife
*     fight); the keeper comes out for one close to the goal; the rest mark space
*   - the keeper stays on the line from its goal to the ball, gets across to a shot coming in,
*     holds use as it comes (SoccerJam's catch) and comes out for a loose ball near the goal
*   - knife fights: the carrier is fair game for whoever's on it or near it; one who just knifed it
*     close by gets one back; a hot-headed one knifes whoever brushes past; otherwise the ball
*   Who a bot is shows: its skill (reading the ball, the aim, reaction), its aggression (shot range,
*   turbo, pressing, ball-hogging, the mascot), its teamwork (passing, how often it looks at its spot).
*
*   For the plugins: a bot's role in pev->vuser1.y (32 keeper, 64 defender, 128 attacker), beside
*   the brain's other state bits; the SoccerJam plugin picks a bot's upgrades by it.
*
*   ls_sj: what the brain knows about the ball, the goals and the roles (server console).
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_soccer = { "bot_ls_soccer", "1", FCVAR_SERVER, 1.0f, nullptr };

// ---- the pitch: ball, goals, mascots ----------------------------------------------------------

enum { SJ_NONE, SJ_KEEPER, SJ_DEFENDER, SJ_ATTACKER };
enum { SJ_HOLD, SJ_CHASE, SJ_CARRY, SJ_PRESS, SJ_SUPPORT, SJ_KEEP };
static const char *const s_sjDutyName[] = { "soccer: hold", "soccer: chase", "soccer: carry", "soccer: press", "soccer: support", "soccer: keep" };
static const char *const s_sjRoleName[] = { "-", "keeper", "defender", "attacker" };

struct SjPitch
{
	bool ready = false;
	float scanAt = -100.0f;
	float frameAt = -100.0f;
	float rolesAt = -100.0f;
	EntityHandle<CBaseEntity> ball;
	EntityHandle<CBaseEntity> net[3];		// a team's own goal (it scores in the other one)
	EntityHandle<CBaseEntity> mascot[3];	// ...and its mascot, which hurts the other side near it
	Vector goal[3];							// the goal's middle
	Vector across[3];						// along the goal mouth (unit, flat)
	float halfWide[3] = { 0, 0, 0 };
	int holder = 0;							// who has the ball (0 nobody)
	int lastHolder = 0;						// who had it last (the kicker, while it's loose)
	float heldAt = -100.0f;					// picked up then
	bool out = true;						// off the pitch (after a goal, till the restart)
	int keeper[3] = { 0, 0, 0 };
	int chaser[3][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 } };
	int presser[3][2] = { { 0, 0 }, { 0, 0 }, { 0, 0 } };
	int role[MAX_CLIENTS + 1] = {};
	int slot[MAX_CLIENTS + 1] = {};			// its place in the team's line (for the spread)
};
static SjPitch s_sj;

// What one bot's up to (kept here, not in the bot: the game frees a bot without its destructor)
struct SjBot
{
	int life = -1;
	int duty = SJ_HOLD;
	int wantDuty = SJ_HOLD;
	float dutyAt = 0.0f;					// the duty it's switching to starts then (its reaction)
	Vector target;
	bool hasTarget = false;
	Vector spot;							// its spot off the ball...
	float spotAt = 0.0f;					// ...looked at again then (some are lazier)
	Vector look;
	bool hasLook = false;
	PriorityType lookPri = PRIORITY_LOW;
	bool wantUse = false;					// use this think (a kick, or held for a catch)
	bool wantTurbo = false;
	bool wantJump = false;
	bool usedLast = false;					// use went down last think (a kick wants it pressed fresh)
	// with the ball
	float carryAt = -100.0f;				// picked it up then
	int shotSide = 1;						// the corner it goes for
	bool readsKeeper = false;				// this time it looks where the keeper stands
	float shotErr = 0.0f;					// off it, along the goal mouth (a fraction of it)
	int kick = 0;							// 0 none, 1 a shot, 2 a pass, 3 a clearance
	float kickSince = 0.0f;
	Vector kickAt;							// what it's aiming the kick at (with the loft)
	float turboAt = -100.0f;
	float passRollAt = 0.0f;
	float dodgeUntil = 0.0f;
	float dodgeSide = 1.0f;
	// stuck
	float slowSince = -1.0f;
	float pathUntil = 0.0f;
	float pathAt = -100.0f;
	float wallAt = -100.0f;
	float jumpAt = -100.0f;
	float giveUpUntil = 0.0f;				// a ball it couldn't get to: not chased for a while
	float chaseSince = -1.0f;
	int stuckCount = 0;						// paths round it in a row without getting going
	// a scrap off the ball (spite, a loose-ball tussle, a defender's knock, minding the carrier)
	int scrapWith = 0;						// who with (0 nobody)...
	float scrapUntil = 0.0f;				// ...till then
	int scrapLast = 0;						// the last one scrapped with...
	float scrapCoolUntil = 0.0f;			// ...not again till then (no locked-in duels)
	float scrapRollAt = 0.0f;				// next go at deciding to start one
};
static SjBot s_sjBot[MAX_CLIENTS + 1];

static bool SjBallOut(CBaseEntity *pBall)
{
	return !pBall || pBall->pev->origin.x < -9000.0f || (pBall->pev->effects & EF_NODRAW);
}

static CBasePlayer *SjPlayer(int i)
{
	if (i < 1 || i > gpGlobals->maxClients)
		return nullptr;
	CBasePlayer *p = UTIL_PlayerByIndex(i);
	if (!p || FNullEnt(p->edict()) || !p->IsAlive() || (p->m_iTeam != TERRORIST && p->m_iTeam != CT))
		return nullptr;
	return p;
}

// The plugin makes these by renaming info_targets and func_walls (entity_set_string), which the
// game's classname hash never hears of: ask the engine, which compares the names themselves
static CBaseEntity *SjFind(CBaseEntity *pStart, const char *name)
{
	edict_t *pEdict = FIND_ENTITY_BY_STRING(pStart ? pStart->edict() : nullptr, "classname", name);
	return FNullEnt(pEdict) ? nullptr : CBaseEntity::Instance(pEdict);
}

// The ball, the goal nets and the mascots, looked for now and then (the plugin makes or renames
// the nets a second after the map starts)
static void SjScan()
{
	float now = gpGlobals->time;
	// (a new map: the clock starts again - everything from the last one goes)
	if (now + 1.0f < s_sj.frameAt)
	{
		s_sj = SjPitch();
		for (SjBot &b : s_sjBot)
			b = SjBot();
	}
	bool held = s_sj.ready && s_sj.ball.IsValid() && s_sj.net[1].IsValid() && s_sj.net[2].IsValid();
	if (!held)
		s_sj.ready = false;	// (the ball or a net gone: nothing to play till they're found again)
	if (now < s_sj.scanAt && now > s_sj.scanAt - 10.0f)
		return;
	s_sj.scanAt = now + (held ? 5.0f : 2.0f);
	s_sj.ready = false;
	s_sj.ball = SjFind(nullptr, "PwnBall");
	for (int t = 1; t <= 2; t++)
	{
		s_sj.net[t] = nullptr;
		s_sj.mascot[t] = nullptr;
	}
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = SjFind(pEnt, "soccerjam_goalnet")) != nullptr)
	{
		int t = pEnt->pev->team;
		if (t == 1 || t == 2)
			s_sj.net[t] = pEnt;
	}
	pEnt = nullptr;
	while ((pEnt = SjFind(pEnt, "Mascot")) != nullptr)
	{
		int t = pEnt->pev->team;
		if (t == 1 || t == 2)
			s_sj.mascot[t] = pEnt;
	}
	if (!s_sj.ball.IsValid() || !s_sj.net[1].IsValid() || !s_sj.net[2].IsValid())
		return;
	for (int t = 1; t <= 2; t++)
	{
		CBaseEntity *pNet = s_sj.net[t];
		Vector lo = pNet->pev->absmin, hi = pNet->pev->absmax;
		s_sj.goal[t] = (lo + hi) * 0.5f;
		bool alongX = (hi.x - lo.x) > (hi.y - lo.y);
		s_sj.across[t] = alongX ? Vector(1, 0, 0) : Vector(0, 1, 0);
		s_sj.halfWide[t] = 0.5f * (alongX ? hi.x - lo.x : hi.y - lo.y);
	}
	// (two nets on top of each other aren't a pitch)
	s_sj.ready = (s_sj.goal[1] - s_sj.goal[2]).Make2D().IsLengthGreaterThan(400.0f);
}

bool LsSjOn()
{
	if (cv_bot_ls_soccer.value <= 0.0f || !LsFight())
		return false;
	SjScan();
	return s_sj.ready;
}

static float SjSafety()
{
	float v = CVAR_GET_FLOAT("sj_goalsafety");
	return v > 0.0f ? v : 650.0f;
}

// How far into the other side's mascot reach a spot is (above 0: inside it)
static float SjMascotIn(int team, const Vector &at)
{
	CBaseEntity *pM = s_sj.mascot[3 - team];
	Vector m = pM ? pM->pev->origin : s_sj.goal[3 - team];
	return SjSafety() - (at - m).Length();
}

// Along the field from a team's goal to the other one (0 at its goal), and to the side
static void SjAxis(int team, const Vector &at, float *along, float *side, float *length)
{
	Vector2D own = s_sj.goal[team].Make2D(), their = s_sj.goal[3 - team].Make2D();
	Vector2D ax = their - own;
	float len = ax.NormalizeInPlace();
	Vector2D d = at.Make2D() - own;
	if (along)
		*along = DotProduct(d, ax);
	if (side)
		*side = -d.x * ax.y + d.y * ax.x;
	if (length)
		*length = len;
}

static Vector SjFromAxis(int team, float along, float side, float z)
{
	Vector2D own = s_sj.goal[team].Make2D(), their = s_sj.goal[3 - team].Make2D();
	Vector2D ax = (their - own).Normalize();
	return Vector(own.x + ax.x * along - ax.y * side, own.y + ax.y * along + ax.x * side, z);
}

// Who has the ball: the plugin keeps a held ball out of the world (not solid) just in front of
// its holder
static void SjHolder()
{
	CBaseEntity *pBall = s_sj.ball;
	int was = s_sj.holder;
	s_sj.out = SjBallOut(pBall);
	int holder = 0;
	if (!s_sj.out && pBall->pev->solid == SOLID_NOT)
	{
		float best = 90.0f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = SjPlayer(i);
			if (!p)
				continue;
			float d = (p->pev->origin - pBall->pev->origin).Length2D();
			if (d < best)
			{
				best = d;
				holder = i;
			}
		}
	}
	if (holder != was)
	{
		// (the trace: the ball off a bot's feet - to whom, how fast)
		CBasePlayer *pWas = was ? UTIL_PlayerByIndex(was) : nullptr;
		if (pWas && pWas->IsBot() && cv_bot_ls_trace.value > 0.0f)
			static_cast<CCSBot *>(pWas)->LsTraceNote(UTIL_VarArgs("sj: ball off to %d speed %.0f%s", holder, float(pBall->pev->velocity.Length()), s_sj.out ? " out" : ""));
		if (was)
			s_sj.lastHolder = was;
		if (holder)
			s_sj.heldAt = gpGlobals->time;
	}
	if (s_sj.out)
		s_sj.lastHolder = 0;
	s_sj.holder = holder;
}

static float SjAggro(CBasePlayer *p)
{
	return p->IsBot() ? static_cast<CCSBot *>(p)->LsAggro() : 0.5f;
}

// The teams' roles and who goes for the ball, a few times a second
static void SjRoles()
{
	float now = gpGlobals->time;
	if (now < s_sj.rolesAt && now > s_sj.rolesAt - 2.0f)
		return;
	s_sj.rolesAt = now + 0.25f;
	CBaseEntity *pBall = s_sj.ball;
	Vector ball = pBall->pev->origin;
	Vector2D bv = pBall->pev->velocity.Make2D();
	CBasePlayer *pHolder = SjPlayer(s_sj.holder);
	int holderTeam = pHolder ? pHolder->m_iTeam : 0;

	for (int team = 1; team <= 2; team++)
	{
		int members[MAX_CLIENTS], n = 0;
		for (int i = 1; i <= gpGlobals->maxClients && n < MAX_CLIENTS; i++)
		{
			CBasePlayer *p = SjPlayer(i);
			if (p && p->m_iTeam == team)
				members[n++] = i;
		}

		// the keeper: kept while it lives; the most careful bot near its goal, on a team of three or more
		CBasePlayer *pK = SjPlayer(s_sj.keeper[team]);
		if (!pK || pK->m_iTeam != team || !pK->IsBot() || n < 3)
		{
			s_sj.keeper[team] = 0;
			float best = 1e9f;
			for (int k = 0; k < n && n >= 3; k++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(members[k]);
				if (!p->IsBot() || members[k] == s_sj.holder)
					continue;
				CCSBot *b = static_cast<CCSBot *>(p);
				float score = (p->pev->origin - s_sj.goal[team]).Length2D() * 0.5f + 900.0f * b->LsAggro() + 300.0f * b->LsTrait(0x5301);
				if (score < best)
				{
					best = score;
					s_sj.keeper[team] = members[k];
				}
			}
		}

		// field players: the bolder half up front (and a defender kept back once there are three)
		int field[MAX_CLIENTS], nf = 0;
		for (int k = 0; k < n; k++)
			if (members[k] != s_sj.keeper[team])
				field[nf++] = members[k];
		for (int a = 1; a < nf; a++)
			for (int b = a; b > 0 && SjAggro(UTIL_PlayerByIndex(field[b])) > SjAggro(UTIL_PlayerByIndex(field[b - 1])); b--)
			{
				int t = field[b];
				field[b] = field[b - 1];
				field[b - 1] = t;
			}
		int attackers = nf <= 1 ? nf : (nf + 1) / 2;
		if (nf >= 3 && attackers > nf - 1)
			attackers = nf - 1;
		for (int k = 0; k < n; k++)
			s_sj.role[members[k]] = SJ_NONE;
		if (s_sj.keeper[team])
			s_sj.role[s_sj.keeper[team]] = SJ_KEEPER;
		for (int k = 0; k < nf; k++)
		{
			s_sj.role[field[k]] = k < attackers ? SJ_ATTACKER : SJ_DEFENDER;
			s_sj.slot[field[k]] = k;
		}

		// who goes for the ball: by how soon they'd be on it (whoever's going keeps a little start)
		float eta[MAX_CLIENTS];
		int who[MAX_CLIENTS], m = 0;
		bool loose = !s_sj.holder && !s_sj.out;
		bool theirs = holderTeam && holderTeam != team;
		Vector at = theirs ? pHolder->pev->origin : ball;
		float ownDist = (at - s_sj.goal[team]).Length2D();
		for (int k = 0; k < n; k++)
		{
			int i = members[k];
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (i == s_sj.holder)
				continue;
			// (the keeper only for a ball near its goal)
			if (i == s_sj.keeper[team] && ownDist > (theirs ? 520.0f : 650.0f + 200.0f * SjAggro(p)))
				continue;
			if (p->IsBot() && now < s_sjBot[i].giveUpUntil)
				continue;
			Vector2D to = (at - p->pev->origin).Make2D();
			float e = to.Length() / 250.0f;
			// (a ball rolling toward it comes to it; one rolling away has to be caught up with)
			if (loose && bv.IsLengthGreaterThan(50.0f) && to.IsLengthGreaterThan(1.0f))
				e += 0.35f * DotProduct(bv, to.Normalize()) / 250.0f;
			if (i == s_sj.chaser[team][0] || i == s_sj.presser[team][0])
				e *= 0.8f;
			int j = m++;
			while (j > 0 && eta[j - 1] > e)
			{
				eta[j] = eta[j - 1];
				who[j] = who[j - 1];
				j--;
			}
			eta[j] = e;
			who[j] = i;
		}
		s_sj.chaser[team][0] = s_sj.chaser[team][1] = 0;
		s_sj.presser[team][0] = s_sj.presser[team][1] = 0;
		if (m == 0)
			continue;
		bool person = !UTIL_PlayerByIndex(who[0])->IsBot();
		if (loose)
		{
			s_sj.chaser[team][0] = who[0];
			// (a second on a bigger team, when it isn't far behind - or the first one's a person,
			// who may or may not go)
			if (m > 1 && ((n >= 4 && eta[1] < eta[0] * 1.5f + 0.6f) || person))
				s_sj.chaser[team][1] = who[1];
		}
		else if (theirs)
		{
			s_sj.presser[team][0] = who[0];
			// (two on it in their own half, or on a bigger team)
			float along;
			SjAxis(team, at, &along, nullptr, nullptr);
			if (m > 1 && (person || (n >= 3 && (along < 1000.0f || n >= 5) && eta[1] < eta[0] + 1.6f)))
				s_sj.presser[team][1] = who[1];
		}
	}
}

// Once a frame: the pitch's state, for every bot
static void SjFrame()
{
	if (s_sj.frameAt == gpGlobals->time)
		return;
	s_sj.frameAt = gpGlobals->time;
	SjHolder();
	SjRoles();
}

// A player's role, as bits for the plugins (pev->vuser1.y)
int LsSjRoleFlags(int index)
{
	if (index < 1 || index > MAX_CLIENTS || cv_bot_ls_soccer.value <= 0.0f || !s_sj.ready)
		return 0;
	switch (s_sj.role[index])
	{
	case SJ_KEEPER:		return 32;
	case SJ_DEFENDER:	return 64;
	case SJ_ATTACKER:	return 128;
	}
	return 0;
}

// ---- a bot ------------------------------------------------------------------------------------

static bool SjOnDuty(const int list[2], int i)
{
	return i && (list[0] == i || list[1] == i);
}

// The nearest enemy in the way toward a spot, within reach
static CBasePlayer *SjBlocker(CBasePlayer *me, const Vector &toward, float reach, float cone)
{
	Vector2D dir = (toward - me->pev->origin).Make2D().Normalize();
	CBasePlayer *best = nullptr;
	float bestD = reach;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = SjPlayer(i);
		if (!p || p->m_iTeam == me->m_iTeam)
			continue;
		Vector2D to = (p->pev->origin - me->pev->origin).Make2D();
		float d = to.Length();
		if (d >= bestD || d < 1.0f || DotProduct(to / d, dir) < cone)
			continue;
		bestD = d;
		best = p;
	}
	return best;
}

static float SjNearestEnemy(CBasePlayer *me, const Vector &at)
{
	float best = 1e9f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = SjPlayer(i);
		if (!p || p->m_iTeam == me->m_iTeam)
			continue;
		best = Q_min(best, float((p->pev->origin - at).Length2D()));
	}
	return best;
}

// How far a spot is off a segment (flat)
static float SjOffLine(const Vector &a, const Vector &b, const Vector &p)
{
	Vector2D ab = (b - a).Make2D(), ap = (p - a).Make2D();
	float len2 = ab.LengthSquared();
	float t = len2 > 1.0f ? Q_max(0.0f, Q_min(1.0f, float(DotProduct(ap, ab)) / len2)) : 0.0f;
	return (ap - ab * t).Length();
}

// No enemy standing in a kick's way, nor a wall
static bool SjLaneOpen(CBasePlayer *me, const Vector &from, const Vector &to, float width)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = SjPlayer(i);
		if (!p || p->m_iTeam == me->m_iTeam)
			continue;
		if (SjOffLine(from, to, p->pev->origin) < width && (p->pev->origin - from).Length2D() > 40.0f)
			return false;
	}
	TraceResult tr;
	UTIL_TraceLine(from, to, ignore_monsters, me->edict(), &tr);
	return tr.flFraction > 0.97f;
}

// Where to look for a kick at a spot: up over the line a little, more for a longer one
static Vector SjLofted(const Vector &eye, const Vector &at, float loftDeg)
{
	float d = (at - eye).Length2D();
	float up = d * tanf(loftDeg * float(M_PI / 180.0));
	return Vector(at.x, at.y, at.z + up);
}

// Where a teammate it's passing to will be (a person's lead on a run)
static Vector SjLead(CBasePlayer *mate, float secs)
{
	Vector v = mate->pev->velocity;
	return Vector(mate->pev->origin.x + v.x * secs, mate->pev->origin.y + v.y * secs, mate->pev->origin.z);
}

// That one has the ball now (the knife-arena moves go at the carrier only: LsMeleeOn/LsMeleeTick)
bool LsSjHasBall(CBasePlayer *pPlayer)
{
	if (!pPlayer || !LsSjOn())
		return false;
	SjFrame();
	return pPlayer->entindex() == s_sj.holder;
}

// Soccer's say over who's fought: the bots play the ball, not each other (true: left be)
bool CCSBot::LsSjLetsBe(CBasePlayer *pPlayer)
{
	if (!pPlayer || !LsSjOn() || pPlayer->m_iTeam == m_iTeam)
		return false;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	SjFrame();
	// (with the ball: run, don't fight)
	if (s_sj.holder == me)
		return true;
	float d = (pPlayer->pev->origin - pev->origin).Length2D();
	int them = pPlayer->entindex();
	// (the one with the ball: whoever's on it, the keeper near its goal, anyone it's coming past)
	if (them == s_sj.holder)
	{
		if (SjOnDuty(s_sj.presser[m_iTeam], me) || d < 220.0f + 200.0f * LsAggro())
			return false;
		if (me == s_sj.keeper[m_iTeam] && (pPlayer->pev->origin - s_sj.goal[m_iTeam]).Length2D() < 700.0f)
			return false;
		return true;
	}
	// Off the ball people still scrap now and then - a short one, then back to the ball (never a
	// locked-in duel: one at a time, a couple of seconds, not the same one again for a while)
	SjBot &s = s_sjBot[me];
	float now = gpGlobals->time;
	if (s.scrapWith && (now > s.scrapUntil || !SjPlayer(s.scrapWith)))
	{
		s.scrapLast = s.scrapWith;
		s.scrapCoolUntil = now + RANDOM_FLOAT(3.0f, 6.0f);
		s.scrapWith = 0;
	}
	if (s.scrapWith)
		return them != s.scrapWith;
	if (them == s.scrapLast && now < s.scrapCoolUntil)
		return true;
	float aggro = LsAggro();
	bool onBall = SjOnDuty(s_sj.chaser[m_iTeam], me) && !s_sj.out;
	bool start = false;
	const char *kind = "";
	// (spite: one who just knifed it, close by, gets one back - unless it's on the ball right now)
	if (pPlayer == GetAttacker() && GetTimeSinceAttacked() < 2.5f && d < 200.0f && (!onBall || aggro > 0.6f))
		start = true, kind = "spite";
	// (a hot-headed one knifes whoever brushes past - now and then, not every brush: two of them
	// started 46-51 scraps each in a 15-minute sim, one every 18 s)
	else if (!onBall && d < 110.0f && LsTrait(0x5302) < 0.6f * aggro * aggro && now >= s.scrapRollAt)
	{
		s.scrapRollAt = now + RANDOM_FLOAT(1.0f, 1.6f);
		start = RANDOM_FLOAT(0.0f, 1.0f) < 0.15f + 0.25f * aggro;
		kind = "hothead";
	}
	else if (now >= s.scrapRollAt && d < 320.0f && !s_sj.out)
	{
		s.scrapRollAt = now + RANDOM_FLOAT(1.0f, 1.6f);
		CBaseEntity *pBall = s_sj.ball;
		CBasePlayer *mate = s_sj.holder ? SjPlayer(s_sj.holder) : nullptr;
		float chance = 0.0f;
		// (a loose ball: two going for it tussle over it)
		if (!s_sj.holder && pBall && !SjBallOut(pBall)
			&& (pBall->pev->origin - pev->origin).Length2D() < 220.0f && (pBall->pev->origin - pPlayer->pev->origin).Length2D() < 220.0f)
			chance = 0.2f + 0.45f * aggro, kind = "loose";
		// (minding the carrier: one coming at our man with the ball gets knocked off course)
		else if (mate && mate->m_iTeam == m_iTeam && s_sj.holder != me
			&& (mate->pev->origin - pPlayer->pev->origin).Length2D() < 300.0f)
			chance = 0.15f + 0.4f * aggro, kind = "carrier";
		// (a defender meets one pushing up at its goal, ball or no ball)
		else if (s_sj.role[me] == SJ_DEFENDER && (pPlayer->pev->origin - s_sj.goal[m_iTeam]).Length2D() < 650.0f)
			chance = 0.2f + 0.35f * aggro, kind = "defend";
		start = chance > 0.0f && RANDOM_FLOAT(0.0f, 1.0f) < chance;
	}
	if (!start)
		return true;
	s.scrapWith = them;
	s.scrapUntil = now + RANDOM_FLOAT(1.5f, 2.5f) + 1.5f * aggro;
	LsTraceNote(UTIL_VarArgs("soccer: scrap with %d (%s, %.1f s)", them, kind, s.scrapUntil - now));
	return false;
}

// In a scrap with that one now (the knife-arena moves go at the carrier and these only)
bool LsSjScrapping(CBasePlayer *pBot, CBasePlayer *pPlayer)
{
	if (!pBot || !pPlayer || !LsSjOn())
		return false;
	int me = pBot->entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	const SjBot &s = s_sjBot[me];
	return s.scrapWith == pPlayer->entindex() && gpGlobals->time <= s.scrapUntil;
}

// The spot it holds off the ball
static void SjSpot(CCSBot *me, int role, int slot, Vector *out)
{
	int team = me->m_iTeam;
	CBaseEntity *pBall = s_sj.ball;
	Vector ball = s_sj.out ? (s_sj.goal[1] + s_sj.goal[2]) * 0.5f : Vector(pBall->pev->origin);
	float a, s, L;
	SjAxis(team, ball, &a, &s, &L);
	CBasePlayer *pH = SjPlayer(s_sj.holder);
	int holderTeam = pH ? pH->m_iTeam : 0;
	bool ours = holderTeam == team, theirs = holderTeam && holderTeam != team;
	float lane = me->LsTrait(0x5310) * 2.0f - 1.0f;	// (its own habit: a bit left or right)
	static const float SPREAD[6] = { -1.0f, 1.0f, -0.5f, 0.5f, -1.4f, 1.4f };
	float spread = SPREAD[slot % 6];
	if (role == SJ_KEEPER)
	{
		// (on the line from the goal to the ball: further out the closer it is; the bold further)
		Vector2D g = s_sj.goal[team].Make2D(), to = ball.Make2D() - g;
		float d = to.NormalizeInPlace();
		float k = Q_min(Q_max(60.0f, 0.18f * d), 160.0f + 140.0f * me->LsAggro());
		if (ours)
			k += 120.0f;
		*out = Vector(g.x + to.x * k, g.y + to.y * k, me->pev->origin.z);
		return;
	}
	float along, side;
	if (s_sj.out)
	{
		// (the restart: its own half, spread out)
		along = role == SJ_ATTACKER ? 0.42f * L : 0.22f * L;
		side = spread * 260.0f + lane * 80.0f;
	}
	else if (role == SJ_ATTACKER)
	{
		// (ahead of the ball and wide, open for a pass; back a bit when they have it)
		along = theirs ? a - 150.0f + 250.0f * me->LsAggro() : a + 300.0f + 250.0f * me->LsTrait(0x5311);
		side = 0.35f * s + spread * (300.0f + 120.0f * me->LsTrait(0x5312)) + lane * 60.0f;
	}
	else
	{
		// (between the ball and the goal; a way behind the ball when it's ours)
		along = ours ? Q_min(a - 250.0f, 0.5f * L) : Q_min(0.5f * a, a - 220.0f);
		side = 0.55f * s + spread * 180.0f;
	}
	along = Q_max(200.0f, Q_min(along, L - 150.0f));
	side = Q_max(-900.0f, Q_min(900.0f, side));
	Vector spot = SjFromAxis(team, along, side, me->pev->origin.z);
	// (out of the other side's mascot's reach)
	float in = SjMascotIn(team, spot);
	if (in > -80.0f)
	{
		along = Q_max(200.0f, along - (in + 80.0f));
		spot = SjFromAxis(team, along, side, spot.z);
	}
	// (not on top of a teammate: a step across, away from it)
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = SjPlayer(i);
		if (!p || p == me || p->m_iTeam != team)
			continue;
		if ((p->pev->origin - spot).Make2D().IsLengthLessThan(200.0f))
		{
			side += (spread >= 0.0f ? 1.0f : -1.0f) * 230.0f;
			spot = SjFromAxis(team, along, side, spot.z);
			break;
		}
	}
	*out = spot;
}

// With the ball: shoot, pass, clear or run at the goal
void CCSBot::LsSjCarry(SjBot &s, const Vector &eye)
{
	float now = gpGlobals->time;
	int me = entindex(), team = m_iTeam, other = 3 - team;
	float skill = LsSkill(), aggro = LsAggro(), teamwork = LsTeamwork();
	if (s.carryAt < s_sj.heldAt)
	{
		s.carryAt = now;
		s.kick = 0;
		s.shotSide = RANDOM_FLOAT(0.0f, 1.0f) < 0.5f ? 1 : -1;
		// (where it means to put it: a corner, off by more for a weaker player)
		s.shotErr = RANDOM_FLOAT(-1.0f, 1.0f) * (0.08f + 0.35f * (1.0f - skill));
		s.readsKeeper = RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.6f * skill;
		s.passRollAt = now + RANDOM_FLOAT(0.6f, 1.4f);
		s.dodgeUntil = 0.0f;
	}
	Vector goal = s_sj.goal[other];
	float dist = (goal - pev->origin).Length2D();
	float held = now - s.carryAt;
	float mascot = SjMascotIn(team, pev->origin);
	float enemyD = SjNearestEnemy(this, pev->origin);

	// (stuck somewhere with it - wedged in a corner, up in the stands: a kick back to the middle
	// of the pitch, as anyone would, rather than stand there with it)
	if (!s.kick && s.stuckCount >= 2)
	{
		s.stuckCount = 0;
		Vector mid = (s_sj.goal[1] + s_sj.goal[2]) * 0.5f;
		s.kick = 3;
		s.kickAt = SjLofted(eye, Vector(mid.x, mid.y, pev->origin.z), 18.0f + RANDOM_FLOAT(-4.0f, 6.0f));
		s.kickSince = now;
		LsWhy("soccer: stuck with it, out to the middle");
	}

	if (!s.kick)
	{
		// (the corner away from the keeper, for one who looks: a keeper off its line's middle
		// leaves the far side open)
		CBasePlayer *pKeeper = SjPlayer(s_sj.keeper[other]);
		if (s.readsKeeper && pKeeper && (pKeeper->pev->origin - goal).Length2D() < 500.0f)
		{
			Vector2D ac = s_sj.across[other].Make2D();
			float off = DotProduct((pKeeper->pev->origin - goal).Make2D(), ac);
			if (fabs(off) > 0.12f * s_sj.halfWide[other])
				s.shotSide = off > 0.0f ? -1 : 1;
		}
		Vector corner = goal + s_sj.across[other] * (s_sj.halfWide[other] * (0.55f * s.shotSide + s.shotErr));
		// (in range: up to ~1000 u, as people shoot - from further it's a hopeful one that's
		// cleared or collected long before it gets there; the old range went to 1250 u)
		float range = Q_min(1000.0f, 600.0f + 330.0f * aggro + 120.0f * LsTrait(0x5304));
		bool clear = SjLaneOpen(this, eye, corner, 40.0f);
		if (!clear)
		{
			// (the other corner)
			Vector far = goal + s_sj.across[other] * (s_sj.halfWide[other] * (-0.55f * s.shotSide + s.shotErr));
			if (SjLaneOpen(this, eye, far, 40.0f))
			{
				s.shotSide = -s.shotSide;
				corner = far;
				clear = true;
			}
		}
		// (near its own goal it gets rid of it: the plugin kicks it away from a keeper who sits on it)
		bool ownEnd = (pev->origin - s_sj.goal[team]).Length2D() < 650.0f;
		bool pressed = enemyD < 170.0f;
		// a shot: in range with a line (a weak one now and then without), about to walk into the
		// mascot, held too long, or about to lose it
		// (first time: it comes to it in range with the goal open - a hit before anyone closes it down)
		// (and already facing it more or less: one picked up running the other way turns first)
		bool quick = held < 0.6f && dist < 820.0f + 80.0f * aggro && clear
			&& fabs(AngleDifference(UTIL_VecToYaw(corner - eye), pev->v_angle.y)) < 70.0f;
		bool shoot = quick
			|| (dist < range && (clear || RANDOM_FLOAT(0.0f, 1.0f) < 0.15f * (1.0f - skill)))
			|| mascot > -40.0f - 120.0f * (1.0f - aggro)
			|| (held > 4.0f + 5.0f * (1.0f - aggro) && dist < 1000.0f)
			|| (pressed && dist < 750.0f + 250.0f * aggro);
		if (shoot && !ownEnd)
		{
			s.kick = 1;
			// (lofted over the bounce: more for a longer one; a weaker one's loft is a guess)
			float loft = 4.0f + dist / 110.0f + RANDOM_FLOAT(-2.0f, 2.0f) * (1.5f - skill);
			s.kickAt = SjLofted(eye, corner, Q_min(24.0f, loft));
			LsWhy(quick ? "soccer: shoot (first time)" : "soccer: shoot");
		}
		else
		{
			// a pass: under pressure, near its own goal, or now and then to someone better placed
			bool roll = now >= s.passRollAt;
			if (roll)
				s.passRollAt = now + RANDOM_FLOAT(0.8f, 1.6f);
			if (pressed || ownEnd || (roll && RANDOM_FLOAT(0.0f, 1.0f) < 0.15f + 0.45f * teamwork))
			{
				float bestScore = -1e9f;
				int best = 0;
				for (int i = 1; i <= gpGlobals->maxClients; i++)
				{
					CBasePlayer *p = SjPlayer(i);
					if (!p || i == me || p->m_iTeam != team)
						continue;
					Vector lead = SjLead(p, 0.4f);
					float d = (lead - pev->origin).Length2D();
					if (d < 220.0f || d > 1200.0f)
						continue;
					float theirs = (goal - lead).Length2D();
					float free = SjNearestEnemy(this, lead);
					// (further forward, unless it's a way out of trouble; open; out of the mascot; a lane to it)
					if ((!pressed && !ownEnd && theirs > dist - 250.0f) || free < 180.0f || SjMascotIn(team, lead) > -60.0f)
						continue;
					if (!SjLaneOpen(this, eye, Vector(lead.x, lead.y, p->pev->origin.z + 20.0f), 50.0f))
						continue;
					float score = (dist - theirs) + 0.5f * Q_min(free, 600.0f) - 0.3f * d;
					if (score > bestScore)
					{
						bestScore = score;
						best = i;
					}
				}
				if (best)
				{
					CBasePlayer *p = UTIL_PlayerByIndex(best);
					Vector lead = SjLead(p, 0.25f + 0.25f * skill);
					float d = (lead - pev->origin).Length2D();
					s.kick = 2;
					s.kickAt = SjLofted(eye, Vector(lead.x, lead.y, p->pev->origin.z), 2.0f + d / 180.0f);
					LsWhy("soccer: pass");
				}
				else if (ownEnd)
				{
					// (no one to give it to: a big one up and away from the goal, out wide)
					float a, sd, L;
					SjAxis(team, pev->origin, &a, &sd, &L);
					Vector up = SjFromAxis(team, a + 900.0f, sd >= 0.0f ? sd + 500.0f : sd - 500.0f, pev->origin.z);
					s.kick = 3;
					s.kickAt = SjLofted(eye, up, 22.0f + RANDOM_FLOAT(-4.0f, 6.0f));
					LsWhy("soccer: clear");
				}
			}
		}
		if (s.kick)
			s.kickSince = now;
	}

	if (s.kick)
	{
		// aim it, then use (a rushed one goes when it goes; a careful one waits to be on it)
		s.look = s.kickAt;
		s.hasLook = true;
		s.lookPri = PRIORITY_UNINTERRUPTABLE;
		// (with someone on it a player just kicks: two thirds of the shots and half the passes were
		// knifed off its feet before the careful wait was up - decision to kick 0.56 s median)
		bool rushed = enemyD < 220.0f;
		float tol = 2.0f + 7.0f * (1.0f - skill) + (rushed ? 8.0f : 0.0f);
		float wait = rushed ? 0.1f + 0.15f * skill : 0.2f + 0.35f * skill;
		// (the ball goes where it's facing: past the wait it kicks once it's roughly round - a
		// rushed one rougher - not still facing away; 4 in 10 shots went 45-180 degrees off,
		// kicked before it had turned from where it picked the ball up)
		float yawOff = fabs(AngleDifference(UTIL_VecToYaw(s.kickAt - eye), pev->v_angle.y));
		if (IsLookingAtPosition(&s.kickAt, tol) || (now - s.kickSince > wait && yawOff < (rushed ? 22.0f : 8.0f) + 14.0f * (1.0f - skill)))
			s.wantUse = true;
		// (and a new look if it's still got it a while after: the kick didn't go - a wall in the way)
		if (now - s.kickSince > wait + 1.5f)
			s.kick = 0;
		s.target = Vector(s.kickAt.x, s.kickAt.y, pev->origin.z);
		s.hasTarget = true;
		return;
	}

	// run at the goal, weaving past whoever's in the way
	Vector run = goal;
	Vector2D fw = (goal - pev->origin).Make2D().Normalize();
	CBasePlayer *pBlock = SjBlocker(this, goal, 320.0f, 0.5f);
	if (pBlock && now >= s.dodgeUntil)
	{
		// (away from the side it's on; now and then a weaker one goes the wrong way)
		Vector2D to = (pBlock->pev->origin - pev->origin).Make2D();
		float cross = fw.x * to.y - fw.y * to.x;
		s.dodgeSide = cross > 0.0f ? -1.0f : 1.0f;
		if (RANDOM_FLOAT(0.0f, 1.0f) < 0.2f * (1.0f - skill))
			s.dodgeSide = -s.dodgeSide;
		s.dodgeUntil = now + RANDOM_FLOAT(0.5f, 0.9f);
	}
	if (now < s.dodgeUntil)
	{
		float w = 160.0f + 120.0f * skill;
		run = Vector(pev->origin.x + fw.x * 300.0f - fw.y * w * s.dodgeSide, pev->origin.y + fw.y * 300.0f + fw.x * w * s.dodgeSide, goal.z);
	}
	// (round the mascot's reach, not into it: across, toward the middle of the goal mouth's
	// side it's on - never on past the goal line, where there's only the stands)
	float myA, mySd, myL;
	SjAxis(team, pev->origin, &myA, &mySd, &myL);
	if (SjMascotIn(team, run) > 0.0f && dist > 400.0f)
	{
		float a = Q_min(myA + 120.0f, myL - 500.0f);
		float sd = mySd + (mySd >= 0.0f ? -250.0f : 250.0f);
		run = SjFromAxis(team, a, sd, pev->origin.z);
	}
	// (behind their goal line or out by the corner flag: back onto the pitch, in front of the goal)
	if (myA > myL - 60.0f)
		run = SjFromAxis(team, myL - 450.0f, mySd * 0.5f, pev->origin.z);
	s.target = run;
	s.hasTarget = true;
	s.look = Vector(run.x, run.y, eye.z);
	s.hasLook = true;
	s.lookPri = PRIORITY_HIGH;
	// turbo: someone on it, or a run at the goal (the bold ones more)
	if (now - s.turboAt > 9.0f && ((enemyD < 350.0f && RANDOM_FLOAT(0.0f, 1.0f) < 0.4f + 0.5f * aggro)
		|| (dist < 2000.0f && held > 0.6f && RANDOM_FLOAT(0.0f, 1.0f) < 0.05f + 0.2f * aggro)))
	{
		s.wantTurbo = true;
		s.turboAt = now;
	}
}

// Each think before the state machine: what it's doing. True while soccer has it
bool CCSBot::LsSjTick()
{
	LS_PROF("LsSjTick");
	if (!IsAlive() || !LsSjOn())
		return false;
	if (CSGameRules() && CSGameRules()->IsFreezePeriod())
		return false;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS || (m_iTeam != TERRORIST && m_iTeam != CT) || LsPuppetActive())
		return false;
	SjFrame();
	SjBot &s = s_sjBot[me];
	float now = gpGlobals->time;
	int team = m_iTeam;
	float skill = LsSkill(), aggro = LsAggro(), teamwork = LsTeamwork();
	if (s.life != m_iNumSpawns)
	{
		s = SjBot();
		s.life = m_iNumSpawns;
	}
	CBaseEntity *pBall = s_sj.ball;
	Vector ball = pBall->pev->origin;
	Vector2D bv = pBall->pev->velocity.Make2D();
	s.hasTarget = s.hasLook = false;
	s.wantUse = s.wantTurbo = s.wantJump = false;

	// ---- the duty: what the team picked, a moment later (its reaction) ----
	int want = SJ_SUPPORT;
	if (s_sj.holder == me)
		want = SJ_CARRY;
	else if (s_sj.out)
		want = SJ_HOLD;
	else if (SjOnDuty(s_sj.chaser[team], me))
		want = SJ_CHASE;
	else if (SjOnDuty(s_sj.presser[team], me))
		want = SJ_PRESS;
	else if (me == s_sj.keeper[team])
		want = SJ_KEEP;
	else if (!s_sj.holder && now >= s.giveUpUntil && s_sj.role[me] != SJ_DEFENDER)
	{
		// (a ball-hog goes for a loose ball near it whoever's nearer; a team player hardly ever)
		float d = (ball - pev->origin).Length2D();
		if (d < 700.0f && LsTrait(0x5303) < 0.45f * aggro * (1.2f - teamwork))
			want = SJ_CHASE;
	}
	if (want != s.wantDuty)
	{
		s.wantDuty = want;
		// (the carrier knows at once; the rest see the ball go loose or change hands, then go)
		float react = (0.12f + 0.5f * (1.0f - skill)) * RANDOM_FLOAT(0.6f, 1.4f);
		s.dutyAt = (want == SJ_CARRY || s.duty == SJ_CARRY) ? now : now + react;
	}
	if (now >= s.dutyAt && s.duty != s.wantDuty)
	{
		s.duty = s.wantDuty;
		s.spotAt = 0.0f;
		s.chaseSince = s.duty == SJ_CHASE ? now : -1.0f;
		LsWhy(s_sjDutyName[s.duty]);
	}

	// (a fight it shouldn't be in: back to the ball)
	if (IsAttacking() && GetEnemy() && LsSjLetsBe(GetEnemy()))
		StopAttacking();

	Vector eye = GetEyePosition();
	switch (s.duty)
	{
	case SJ_CARRY:
		if (s_sj.holder == me)
			LsSjCarry(s, eye);
		break;

	case SJ_CHASE:
	{
		// to where the ball is going to be (the better ones read it further ahead)
		Vector2D to = (ball - pev->origin).Make2D();
		float d = to.Length();
		float t = Q_min(1.2f, d / 260.0f) * (0.35f + 0.6f * skill);
		Vector p(ball.x + bv.x * t, ball.y + bv.y * t, ball.z);
		if (d < 80.0f && d > 1.0f)
			p = Vector(ball.x + to.x / d * 40.0f, ball.y + to.y / d * 40.0f, ball.z);	// (through it, not up to it)
		// (into the other side's mascot for it: the bold do, the careful let it go)
		if (SjMascotIn(team, p) > 0.0f && aggro < 0.45f && d > 150.0f)
			SjSpot(this, s_sj.role[me], s_sj.slot[me], &p);
		s.target = p;
		s.hasTarget = true;
		s.look = ball;
		s.hasLook = true;
		s.lookPri = PRIORITY_HIGH;
		// a hard one coming at it from them: use held, the catch (the ones who know it)
		CBasePlayer *pKicker = SjPlayer(s_sj.lastHolder);
		if (d < 260.0f && bv.IsLengthGreaterThan(450.0f) && pKicker && pKicker->m_iTeam != team && LsTrait(0x5305) < 0.3f + 0.6f * skill)
			s.wantUse = true;
		// (it's not getting there: a while off it)
		if (s.chaseSince > 0.0f && now - s.chaseSince > 7.0f && d > 120.0f && !bv.IsLengthGreaterThan(80.0f))
		{
			s.giveUpUntil = now + 4.0f;
			s.chaseSince = -1.0f;
			LsWhy("soccer: can't get to the ball");
		}
		break;
	}

	case SJ_PRESS:
	{
		// at the carrier, where it's heading; once close, the knife fight does the rest
		CBasePlayer *pH = SjPlayer(s_sj.holder);
		if (!pH)
			break;
		s.target = SjLead(pH, 0.2f + 0.3f * skill);
		s.hasTarget = true;
		s.look = pH->pev->origin + Vector(0, 0, 20.0f);
		s.hasLook = true;
		s.lookPri = PRIORITY_HIGH;
		// (turbo to close down one breaking toward its goal)
		float dGoal = (pH->pev->origin - s_sj.goal[team]).Length2D();
		if (now - s.turboAt > 9.0f && dGoal < 1500.0f && (pH->pev->origin - pev->origin).Length2D() > 250.0f && RANDOM_FLOAT(0.0f, 1.0f) < 0.1f + 0.3f * aggro)
		{
			s.wantTurbo = true;
			s.turboAt = now;
		}
		break;
	}

	case SJ_KEEP:
	{
		Vector own = s_sj.goal[team];
		CBasePlayer *pKicker = SjPlayer(s_sj.lastHolder);
		// a shot coming in: across onto its way, use held for the catch
		Vector2D toGoal = (own - ball).Make2D();
		float gd = toGoal.Length();
		float speed = bv.Length();
		Vector spot;
		SjSpot(this, SJ_KEEPER, 0, &spot);
		s.target = spot;
		if (!s_sj.holder && speed > 300.0f && gd > 1.0f && gd < 1400.0f && DotProduct(bv / speed, toGoal / gd) > 0.75f)
		{
			// (the point on the ball's way nearest its spot: the better ones read it, the rest go at the ball)
			Vector2D dir = bv / speed;
			float along = Q_max(0.0f, float(DotProduct((spot - ball).Make2D(), dir)));
			Vector2D hit = ball.Make2D() + dir * along;
			Vector2D aim = hit * skill + (ball.Make2D() * 0.3f + spot.Make2D() * 0.7f) * (1.0f - skill);
			s.target = Vector(aim.x, aim.y, pev->origin.z);
			if ((ball - pev->origin).Length2D() < 320.0f && (!pKicker || pKicker->m_iTeam != team))
				s.wantUse = true;
		}
		s.hasTarget = true;
		s.look = ball;
		s.hasLook = true;
		s.lookPri = PRIORITY_HIGH;
		break;
	}

	case SJ_HOLD:
	case SJ_SUPPORT:
	default:
	{
		// its spot, looked at again now and then (a lazy or careless one less often)
		if (now >= s.spotAt)
		{
			SjSpot(this, s_sj.role[me] ? s_sj.role[me] : SJ_ATTACKER, s_sj.slot[me], &s.spot);
			s.spotAt = now + 0.3f + 0.9f * (1.0f - teamwork) * LsTrait(0x5306) + RANDOM_FLOAT(0.0f, 0.4f);
		}
		s.target = s.spot;
		s.hasTarget = true;
		if (!s_sj.out)
		{
			s.look = ball;
			s.hasLook = true;
			s.lookPri = PRIORITY_MEDIUM;
		}
		break;
	}
	}

	// ---- stuck: a jump, then a path round it for a moment ----
	bool moving = s.hasTarget && (s.target - pev->origin).Make2D().IsLengthGreaterThan(60.0f) && !IsAttacking();
	if (moving && pev->velocity.Make2D().IsLengthLessThan(60.0f))
	{
		if (s.slowSince < 0.0f)
			s.slowSince = now;
		else if (now - s.slowSince > 0.6f && now - s.jumpAt > 1.5f && (pev->flags & FL_ONGROUND))
		{
			s.wantJump = true;
			s.jumpAt = now;
		}
		if (s.slowSince > 0.0f && now - s.slowSince > 1.4f && now >= s.pathUntil)
		{
			s.pathUntil = now + 2.5f;
			s.slowSince = -1.0f;
			s.stuckCount++;
			LsWhy("soccer: stuck, a path round");
		}
	}
	else
	{
		s.slowSince = -1.0f;
		if (pev->velocity.Make2D().IsLengthGreaterThan(150.0f))
			s.stuckCount = 0;
	}
	// (and a path when there's a wall between it and where it's going)
	if (s.hasTarget && now >= s.pathUntil && now - s.wallAt > 0.5f)
	{
		s.wallAt = now;
		TraceResult tr;
		Vector knee = pev->origin + Vector(0, 0, -12.0f);
		Vector there(s.target.x, s.target.y, knee.z);
		UTIL_TraceLine(knee, there, ignore_monsters, edict(), &tr);
		if (tr.flFraction < 0.98f && (tr.vecEndPos - there).Length2D() > 48.0f && !(tr.pHit && FClassnameIs(tr.pHit, "PwnBall")))
			s.pathUntil = now + 1.5f;
	}
	if (s.hasTarget && now < s.pathUntil && !IsAttacking() && (now - s.pathAt > 1.0f || (s.target - m_goalPosition).Make2D().IsLengthGreaterThan(150.0f)))
	{
		s.pathAt = now;
		MoveTo(&s.target, FASTEST_ROUTE);
	}
	return true;
}

// After the state machine: its own movement, look and keys (a knife fight and a path aside)
void CCSBot::LsSjPostUpdate()
{
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS || !IsAlive() || !LsSjOn() || LsPuppetActive())
		return;
	if (CSGameRules() && CSGameRules()->IsFreezePeriod())
		return;
	SjBot &s = s_sjBot[me];
	if (s.life != m_iNumSpawns)
		return;
	float now = gpGlobals->time;
	bool carrying = s.duty == SJ_CARRY && s_sj.holder == me;
	if (s.hasLook && (!IsAttacking() || carrying))
		SetLookAt("Loner-Strike: soccer", &s.look, s.lookPri, 0.5f, false, 3.0f);
	bool steer = s.hasTarget && now >= s.pathUntil && (!IsAttacking() || carrying);
	if (steer)
	{
		ClearMovement();
		ResetStuckMonitor();
		float d = (s.target - pev->origin).Length2D();
		float stop = (s.duty == SJ_SUPPORT || s.duty == SJ_HOLD || s.duty == SJ_KEEP) ? 40.0f : 8.0f;
		if (d > stop)
		{
			// (to a spot a short way off at a walk; anything else at a run)
			if (d < 140.0f && (s.duty == SJ_SUPPORT || s.duty == SJ_HOLD))
				Walk();
			else
				Run();
			MoveTowardsPosition(&s.target);
		}
	}
	// the keys: use (a kick wants it fresh - up a think first), turbo (the plugin's, on reload)
	bool use = s.wantUse && !(carrying && s.usedLast);
	if (use)
		UseEnvironment();
	if (use && carrying && cv_bot_ls_trace.value > 0.0f)
		LsTraceNote(UTIL_VarArgs("sj: use, kick %d", s.kick));
	s.usedLast = use;
	if (s.wantTurbo)
		Reload();
	if (s.wantJump)
		Jump();
}

// ---- ls_sj ------------------------------------------------------------------------------------

void LsSjCommand()
{
	s_sj.scanAt = -100.0f;
	SjScan();
	if (!s_sj.ready)
	{
		CONSOLE_ECHO("ls_sj: no SoccerJam pitch (bot_ls_soccer %s, ball %d, nets %d %d)\n", cv_bot_ls_soccer.string,
			s_sj.ball.IsValid() ? 1 : 0, s_sj.net[1].IsValid() ? 1 : 0, s_sj.net[2].IsValid() ? 1 : 0);
		return;
	}
	SjFrame();
	CBaseEntity *pBall = s_sj.ball;
	CONSOLE_ECHO("ls_sj: %s; ball %.0f %.0f %.0f speed %.0f%s, holder %d, last %d; goal T %.0f %.0f %.0f, CT %.0f %.0f %.0f; mascots %d %d, safety %.0f\n",
		LsSjOn() ? "on" : "off (bot_ls_soccer or bot_ls_fight)", pBall->pev->origin.x, pBall->pev->origin.y, pBall->pev->origin.z,
		pBall->pev->velocity.Length(), s_sj.out ? " (out)" : "", s_sj.holder, s_sj.lastHolder, s_sj.goal[1].x, s_sj.goal[1].y, s_sj.goal[1].z,
		s_sj.goal[2].x, s_sj.goal[2].y, s_sj.goal[2].z, s_sj.mascot[1].IsValid() ? 1 : 0, s_sj.mascot[2].IsValid() ? 1 : 0, SjSafety());
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = SjPlayer(i);
		if (!p)
			continue;
		bool bot = p->IsBot();
		CONSOLE_ECHO("  #%d %s %s: %s%s%s\n", i, p->m_iTeam == TERRORIST ? "T " : "CT", STRING(p->pev->netname), s_sjRoleName[s_sj.role[i]],
			bot ? ", " : " (person)", bot ? s_sjDutyName[s_sjBot[i].duty] + 8 : "");
	}
}
