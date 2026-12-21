/*
*
*   Loner-Strike: the other side's AWP (r14)
*
*   What a team knows about the enemy AWPers this round, and what people do about it:
*   - where one was seen, or a teammate was killed from, is remembered for the round and called
*     out ("Sniper!" with the place, on the radio): the teammates who listen know it a moment later;
*   - a known AWP's line isn't dry-peeked: at the edge of it a bot waits, throws a smoke or a flash
*     at it first, takes another way, or swings across fast - a newer player now and then just walks out;
*   - inside its line nobody stands about: across fast, and one left standing in it gets out of it;
*   - an AWP kill gets traded: a teammate close by re-peeks while the bolt's coming back.
*   Each by a cvar (bot_ls_awp_*). On by default: the callouts (and what the team knows). Off by default, as measured in
*   the per-switch A/B (see each cvar): the edge habits (peek, lane; nades is part of peek's choice) and the trade.
*   bot_ls_awp 0 is r13's behavior. What the team knows is
*   kept either way, so the trace (bot_ls_trace) can say how bots walk into a known AWP's line.
*
*/

#include "precompiled.h"

extern cvar_t cv_bot_ls_trace;

cvar_t cv_bot_ls_awp = { "bot_ls_awp", "1", FCVAR_SERVER, 1.0f, nullptr };				// 0: none of the below (as r13)
// (seen ones called out to the team: in the A/B the bots knew of the AWP in 90% of their moments in its line against 74%,
// and dry peeks were 0.63 a round against 1.67)
cvar_t cv_bot_ls_awp_call = { "bot_ls_awp_call", "1", FCVAR_SERVER, 1.0f, nullptr };
// (no dry peek into a known one's line: at its edge a wait, a grenade first, another way or a fast swing. Off by default:
// in the per-switch A/B (dust2, inferno, aztec; 4 runs, 27 against 31 rounds) dry peeks were no fewer with it (0.63 against
// 0.65 a round - the fast crossings do that much on their own) and AWP deaths went up, 2.74 a round against 2.03)
cvar_t cv_bot_ls_awp_peek = { "bot_ls_awp_peek", "0", FCVAR_SERVER, 0.0f, nullptr };
// (a smoke or a flash on it before crossing - part of bot_ls_awp_peek's choice at the edge, so nothing while that's off. With
// it on: 16 crossings after its own grenade against 7 without, AWP deaths 2.74 a round against 3.10)
cvar_t cv_bot_ls_awp_nades = { "bot_ls_awp_nades", "1", FCVAR_SERVER, 1.0f, nullptr };
// (across its line fast, never standing in it. Off by default: in the A/B the time standing in known lines was no shorter
// with it - 0.8 s a round against 0.6 - and AWP deaths 2.74 a round against 2.43)
cvar_t cv_bot_ls_awp_lane = { "bot_ls_awp_lane", "0", FCVAR_SERVER, 0.0f, nullptr };
// (an AWP kill traded on the bolt: a teammate close by re-peeks. Off by default: over dust2, inferno and aztec it traded 6 of
// 74 AWP kills against 3 of 78 without it - not clearly more; the brain's own trades already go)
cvar_t cv_bot_ls_awp_trade = { "bot_ls_awp_trade", "0", FCVAR_SERVER, 0.0f, nullptr };

namespace
{
const int SLOTS = 4;
const float LONG_LINE = 500.0f;		// nearer than this it's a fight, not a line to keep off
const float STALE = 45.0f;				// not seen nor heard for this long: it's moved on (forgotten)
const float BOLT = 1.3f;				// an AWP's shot to its next (the bolt, back in the scope)
const float EYE = 17.0f;				// the AWPer's eyes above its middle (standing)

struct Known
{
	int who = 0;						// the AWPer (entindex), 0 none
	Vector spot;						// where it was (its middle)
	float at = -999.0f;					// last seen there (or killed someone from there)
	bool fromKill = false;
	float knows[MAX_CLIENTS + 1];		// when each teammate knew of it (a big number: not yet)
};
struct Side
{
	Known k[SLOTS];
	int round = -1;
};
Side s_side[2];
float s_shotAt[MAX_CLIENTS + 1];		// each player's last AWP shot
int s_traders[MAX_CLIENTS + 1];			// traders sent after each victim's AWP death (this death)
float s_tradeDeath[MAX_CLIENTS + 1];

enum { M_NONE, M_WAIT, M_NADE, M_FAST };
struct Mine
{
	int round = -1;
	float checkAt = 0.0f;
	int mode = M_NONE;
	float modeUntil = 0.0f;
	int slot = -1;						// the known one it's about
	Vector edge;						// the first point of its path in that one's line
	float decidedAt = -999.0f;			// (one decision per edge: not again for a few seconds)
	Vector decidedEdge;
	float goAt = 0.0f;					// after its own grenade: across then at the latest
	float nadeAt = 0.0f;				// (when it went for it, and which)
	int nadeId = 0;
	const char *fastWhy = "";			// (trace: why it went across)
	bool exposed = false;				// in a known one's line now
	int exposedSlot = -1;
	float exposedAt = 0.0f;				// (trace: since when, and how long it stood still in it)
	float stillFor = 0.0f;
	float stillSince = -1.0f;
	float offAt = -999.0f;
	float tradeAt = 0.0f, tradeUntil = 0.0f;
	bool tradeMoved = false;
	float tradeRepathAt = 0.0f;
	Vector tradeTo, tradeLook;
	float sightAt = 0.0f;
	float noteAt = -999.0f;
};
Mine s_mine[MAX_CLIENTS + 1];

int SideOf(int team)
{
	return team == TERRORIST ? 0 : team == CT ? 1 : -1;
}

Side *SideFor(int team)
{
	int t = SideOf(team);
	if (t < 0)
		return nullptr;
	Side &s = s_side[t];
	if (s.round != LsRoundSerial())
	{
		s.round = LsRoundSerial();
		for (Known &k : s.k)
			k.who = 0;
	}
	return &s;
}

bool Clear(const Vector &a, const Vector &b)
{
	TraceResult tr;
	UTIL_TraceLine(a, b, ignore_monsters, ignore_glass, nullptr, &tr);
	return tr.flFraction >= 1.0f;
}

// Still a threat there: the AWPer alive, its AWP in its hands or on its back, seen lately
bool Live(const Known &k)
{
	if (!k.who || gpGlobals->time - k.at > STALE)
		return false;
	CBasePlayer *p = UTIL_PlayerByIndex(k.who);
	return p && p->IsAlive() && p->HasNamedPlayerItem("weapon_awp");
}

// In its line: its chest or head in view of the AWPer's eyes, far enough off to be a line
bool InLine(const Known &k, const Vector &feet)
{
	Vector eye = k.spot + Vector(0, 0, EYE);
	if ((feet - k.spot).Make2D().IsLengthLessThan(LONG_LINE))
		return false;
	return Clear(eye, feet + Vector(0, 0, 50.0f)) || Clear(eye, feet + Vector(0, 0, 66.0f));
}

bool Smoked(const Known &k, const Vector &feet)
{
	Vector eye = k.spot + Vector(0, 0, EYE), chest = feet + Vector(0, 0, 50.0f);
	return TheCSBots() && TheCSBots()->IsLineBlockedBySmoke(&eye, &chest);
}

Vector Feet(CBasePlayer *p)
{
	return p->pev->origin - Vector(0, 0, (p->pev->flags & FL_DUCKING) ? 18.0f : 36.0f);
}

void AwpRemember(int team, CBasePlayer *pAwper, const Vector &spot, bool fromKill, CCSBot *pFinder, bool call)
{
	Side *s = SideFor(team);
	if (!s || !pAwper)
		return;
	int who = pAwper->entindex();
	float now = gpGlobals->time;
	Known *k = nullptr;
	for (Known &e : s->k)
		if (e.who == who)
			k = &e;
	bool fresh = !k || (k->spot - spot).IsLengthGreaterThan(400.0f) || now - k->at > 15.0f;
	if (!k)
	{
		// (a free slot, else the oldest)
		for (Known &e : s->k)
			if (!k || !e.who || (k->who && e.at < k->at))
				k = &e;
		k->who = who;
		for (float &w : k->knows)
			w = 1.0e9f;
	}
	k->spot = spot;
	k->at = now;
	k->fromKill = fromKill;
	if (pFinder)
		k->knows[pFinder->entindex()] = Q_min(k->knows[pFinder->entindex()], now);
	if (!fresh || !call)
		return;
	// the callout: the teammates who listen know it a moment later (a newer one often misses it)
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || !p->IsBot() || p->m_iTeam != team || p == pFinder)
			continue;
		CCSBot *b = static_cast<CCSBot *>(p);
		if (RANDOM_FLOAT(0.0f, 1.0f) > 0.35f + 0.6f * b->LsSkill())
			continue;
		k->knows[i] = Q_min(k->knows[i], now + RANDOM_FLOAT(0.6f, 1.4f));
	}
	if (pFinder && pFinder->IsAlive())
	{
		CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&spot);
		pFinder->GetChatter()->SpottedSniper(area ? area->GetPlace() : UNDEFINED_PLACE);
	}
}

// The AWPer's bolt coming back: it fired within the last secs (a time from before a map change doesn't count)
bool Bolt(int who, float secs)
{
	float d = gpGlobals->time - ((who >= 1 && who <= MAX_CLIENTS) ? s_shotAt[who] : -999.0f);
	return d >= 0.0f && d < secs;
}

bool On()
{
	return cv_bot_ls_awp.value > 0.0f;
}

// The modes it's for: team games with guns, not every man for himself, nor zombies (whose humans' AWP kills taught the
// zombies AWP spots in r14's first cut: on zp5 they jiggle-peeked corners and got stuck where they never had)
bool Mode()
{
	return LsFight() && !LsSolo() && LsZpOn() == false && LsZeOn() == false;
}
} // namespace

// A known AWPer in its line here (for this bot: one it's been told of or seen), the slot (-1 none)
int CCSBot::LsAwpLineAt(const Vector &feet, bool teamKnows)
{
	Side *s = SideFor(m_iTeam);
	if (!s)
		return -1;
	float now = gpGlobals->time;
	int me = entindex();
	for (int j = 0; j < SLOTS; j++)
	{
		const Known &k = s->k[j];
		if (!Live(k) || (!teamKnows && k.knows[me] > now))
			continue;
		if (InLine(k, feet))
			return j;
	}
	return -1;
}

bool CCSBot::LsAwpKnownAt(const Vector &dir2d) const
{
	if (!Mode())
		return false;
	const Side &s = s_side[SideOf(m_iTeam) < 0 ? 0 : SideOf(m_iTeam)];
	if (SideOf(m_iTeam) < 0 || s.round != LsRoundSerial())
		return false;
	float now = gpGlobals->time;
	for (const Known &k : s.k)
	{
		if (!Live(k) || k.knows[const_cast<CCSBot *>(this)->entindex()] > now)
			continue;
		Vector to = k.spot - pev->origin;
		to.z = 0.0f;
		float len = float(to.Length2D());
		if (len > 300.0f && float(DotProduct(to, dir2d)) / len > 0.3f)
			return true;
	}
	return false;
}

bool CCSBot::LsAwpInLine() const
{
	int i = const_cast<CCSBot *>(this)->entindex();
	return i >= 1 && i <= MAX_CLIENTS && s_mine[i].exposed;
}

// Someone fired an AWP (heard by this bot): the bolt's coming back
void LsAwpShot(CBasePlayer *pShooter)
{
	int i = pShooter ? pShooter->entindex() : 0;
	if (i >= 1 && i <= MAX_CLIENTS)
		s_shotAt[i] = gpGlobals->time;
}

// A player died (each bot hears it): one of ours by an enemy AWP - where it was fired from is known (the
// ones near heard it and saw them drop; the rest from the callout), and a teammate close by trades it
void CCSBot::LsAwpDied(CBasePlayer *pVictim, CBasePlayer *pKiller)
{
	if (!pVictim || !pKiller || pKiller == pVictim || !IsAlive() || pVictim->m_iTeam != m_iTeam || !IsEnemy(pKiller))
		return;
	CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(pKiller->m_pActiveItem);
	if (!pGun || pGun->m_iId != WEAPON_AWP || !Mode() || !LsTeamGame())
		return;
	float now = gpGlobals->time;
	int vi = pVictim->entindex();
	s_shotAt[pKiller->entindex()] = now;
	bool near = (pVictim->pev->origin - pev->origin).IsLengthLessThan(1500.0f) || IsVisible(&pVictim->pev->origin, false);
	// (the first bot told of the death makes the team's note; the callout's the victim's last words)
	AwpRemember(m_iTeam, pKiller, pKiller->pev->origin, true, near ? this : nullptr, cv_bot_ls_awp_call.value > 0.0f && On());

	// the trade: close, free, not already fighting - the better ones and the team players more
	if (!On() || cv_bot_ls_awp_trade.value <= 0.0f || !near || IsAttacking() || !LsFree())
		return;
	if ((pVictim->pev->origin - pev->origin).IsLengthGreaterThan(700.0f))
		return;
	if (s_tradeDeath[vi] != pVictim->m_fDeadTime)
	{
		s_tradeDeath[vi] = pVictim->m_fDeadTime;
		s_traders[vi] = 0;
	}
	if (s_traders[vi] >= 2)
		return;
	float skill = LsSkill();
	float odds = (0.3f + 0.6f * skill) * (0.7f + 0.5f * LsTeamwork());
	int style = LsStyle();
	if (style == LS_STYLE_RUSHER)
		odds *= 1.2f;
	else if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER)
		odds *= 0.7f;
	if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
		return;
	Mine &m = s_mine[entindex()];
	s_traders[vi]++;
	m.tradeAt = now + 0.15f + 0.45f * (1.0f - skill) + RANDOM_FLOAT(0.0f, 0.2f);
	m.tradeUntil = m.tradeAt + 2.8f;
	m.tradeMoved = false;
	m.tradeTo = pVictim->pev->origin;
	m.tradeLook = pKiller->pev->origin + Vector(0, 0, EYE);
	m.mode = M_NONE;
	LsTraceNote(UTIL_VarArgs("awp trade: going for %d's kill on %d (%.1f s)", pKiller->entindex(), vi, m.tradeAt - now));
}

// Each think: seeing an AWPer (remembered, called), standing in a known one's line, a trade under way
void CCSBot::LsAwpTick()
{
	LS_PROF("LsAwpTick");
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS || !Mode() || !LsTeamGame())
		return;
	Mine &m = s_mine[me];
	float now = gpGlobals->time;
	if (m.round != LsRoundSerial())
	{
		m = Mine();
		m.round = LsRoundSerial();
	}

	// an enemy AWPer in view: remembered there (and called out)
	if (now >= m.sightAt)
	{
		m.sightAt = now + 0.25f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsAlive() || !IsEnemy(p))
				continue;
			CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(p->m_pActiveItem);
			if (!pGun || pGun->m_iId != WEAPON_AWP || !IsVisible(p, true))
				continue;
			AwpRemember(m_iTeam, p, p->pev->origin, false, this, cv_bot_ls_awp_call.value > 0.0f && On());
		}
	}

	// in a known one's line (trace: each step into one, and what came before it)
	Vector feet = Feet(this);
	int slot = LsAwpLineAt(feet, true);
	bool known = slot >= 0 && s_side[SideOf(m_iTeam)].k[slot].knows[me] <= now;
	bool was = m.exposed;
	m.exposed = slot >= 0 && known;
	if (m.exposed && !was)
	{
		m.exposedAt = now;
		m.stillFor = 0.0f;
	}
	else if (m.exposed && pev->velocity.Length2D() < 40.0f && !IsAttacking())
		m.stillFor += gpGlobals->frametime;
	else if (was && !m.exposed && IsAlive())
		LsTraceNote(UTIL_VarArgs("awp lane: out of a known line after %.1f s, %.1f s of it standing", now - m.exposedAt, m.stillFor));
	if (slot >= 0 && !was && m.exposedSlot != slot)
	{
		const Known &k = s_side[SideOf(m_iTeam)].k[slot];
		const char *how;
		if (Smoked(k, feet))
			how = "behind a smoke";
		else if (now - m_lsFlashPopAt < 1.6f && (m_lsFlashPopPos - k.spot).IsLengthLessThan(900.0f) && Clear(m_lsFlashPopPos, k.spot + Vector(0, 0, EYE)))
			how = "after a flash";
		else if (Bolt(k.who, BOLT))
			how = "on the bolt";
		else if (IsAttacking())
			how = "fighting";
		else if (now - k.at < 0.6f || (UTIL_PlayerByIndex(k.who) && IsVisible(UTIL_PlayerByIndex(k.who), true)))
			how = "spotted it";	// (the line found it, not it the line: the sighting itself)
		else if (m_lsJumpPeek || now < m_lsJiggleUntil)
			how = "jiggle";
		else if ((m.mode == M_FAST || now - m.decidedAt < 8.0f) && (!Q_strcmp(m.fastWhy, "after its grenade") || !Q_strcmp(m.fastWhy, "smoked")))
			how = "after its own smoke or flash";
		else if (m.mode == M_FAST || now - m.decidedAt < 8.0f)
			how = "after deciding";
		else
			how = "dry";
		LsTraceNote(UTIL_VarArgs("awp lane: into %d's line %s, %s, at %.0f, speed %.0f", k.who, known ? "known" : "team knew",
			how, float((feet - k.spot).Length2D()), float(pev->velocity.Length2D())));
	}
	m.exposedSlot = slot;

	if (!On())
		return;

	// a trade: to where they died, looking where the shot came from, kept on it however the other habits pull
	// (the fight takes over when the AWPer shows)
	if (m.tradeUntil > 0.0f)
	{
		if (now >= m.tradeUntil || IsAttacking() || m_state == &m_plantBombState || m_state == &m_defuseBombState || IsEscapingFromBomb()
			|| LsPuppetActive() || LsOrderActive() || IsUsingLadder())
			m.tradeUntil = 0.0f;
		else if (now >= m.tradeAt)
		{
			if (!m.tradeMoved || (!IsMovingTo() && now >= m.tradeRepathAt))
			{
				m.tradeRepathAt = now + 0.4f;
				if (!m.tradeMoved)
					LsWhy("awp trade: re-peek on the bolt");
				m.tradeMoved = true;
				MoveTo(&m.tradeTo, FASTEST_ROUTE);
			}
			Hurry(1.0f);
			Run();
			SetLookAt("Loner-Strike: the AWPer's spot", &m.tradeLook, PRIORITY_HIGH, 0.5f);
		}
	}

	// standing about in a known one's line: out of it (a newer player sometimes stays)
	if (cv_bot_ls_awp_lane.value > 0.0f && m.exposed && !IsAttacking())
	{
		if (pev->velocity.Length2D() > 40.0f)
			m.stillSince = -1.0f;
		else if (m.stillSince < 0.0f)
			m.stillSince = now;
		else if (now - m.stillSince > 1.0f && now - m.offAt > 4.0f && !IsSniper() && LsFree() && !IsCarryingBomb()
			&& m_state != &m_plantBombState && m_state != &m_defuseBombState)
		{
			m.offAt = now;
			const Known &k = s_side[SideOf(m_iTeam)].k[slot];
			if (RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.65f * LsSkill() && LsTakeCoverFrom(k.spot, 64.0f, false, -1.0f, 600.0f))
			{
				m_lsCoverRunUntil = now + 2.0f;
				LsWhy("awp lane: off the open line");
				LsTraceNote(UTIL_VarArgs("awp lane: out of %d's line (stood %.1f s)", k.who, now - m.stillSince));
			}
		}
	}
	else
		m.stillSince = -1.0f;
}

// In path movement, before the corner moves: the edge of a known AWP's line ahead. True while it holds there
bool CCSBot::LsAwpLaneMoves(Vector *goal)
{
	int me = entindex();
	if (!On() || me < 1 || me > MAX_CLIENTS || !Mode() || !LsTeamGame() || !HasPath())
		return false;
	Mine &m = s_mine[me];
	float now = gpGlobals->time;
	if (m.round != LsRoundSerial())
		return false;
	if (now < m.tradeUntil)
		return false;

	// across fast: a run, upright, no stops
	if (m.mode == M_FAST)
	{
		if (now >= m.modeUntil)
			m.mode = M_NONE;
		else
		{
			Hurry(0.5f);
			Run();
			StandUp();
			return false;
		}
	}

	// (neither habit on: nothing to do at an edge - not even the looking)
	if (cv_bot_ls_awp_peek.value <= 0.0f && cv_bot_ls_awp_lane.value <= 0.0f && m.mode == M_NONE)
		return false;

	bool rushed = IsAttacking() || GetTimeSinceAttacked() < 2.0f || IsEnemyVisible() || LsOpeningOn() || IsUsingLadder()
		|| m_state == &m_plantBombState || m_state == &m_defuseBombState || IsEscapingFromBomb() || GetHostageEscortCount() > 0
		|| LsPuppetActive() || LsOrderActive();
	Side *s = SideFor(m_iTeam);

	// holding at the edge: waiting, or its grenade going out first
	if (m.mode == M_WAIT || m.mode == M_NADE)
	{
		const Known *k = (s && m.slot >= 0) ? &s->k[m.slot] : nullptr;
		bool gone = !k || !Live(*k);
		bool bolt = k && Bolt(k->who, BOLT - 0.2f);
		bool late = TheCSBots()->IsBombPlanted() || (CSGameRules() && CSGameRules()->GetRoundRemainingTime() < 25.0f);
		bool smoked = k && Smoked(*k, m.edge);
		if (rushed || gone)
		{
			m.mode = M_NONE;
			return false;
		}
		if (bolt || late || smoked || (m.mode == M_NADE && m_lsNadePhase == 0 && (now >= m.goAt || (m.nadeId == WEAPON_FLASHBANG && m_lsFlashPopAt > m.nadeAt))) || now >= m.modeUntil)
		{
			const char *why = bolt ? "on the bolt" : late ? "no time" : smoked ? "smoked" : m.mode == M_NADE ? "after its grenade" : "done waiting";
			// (waited it out: some go another way instead)
			if (!bolt && !smoked && m.mode == M_WAIT && !late && RANDOM_FLOAT(0.0f, 1.0f) < 0.4f && m_lastKnownArea)
			{
				CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&m.edge);
				if (a && a != m_lastKnownArea)
				{
					LsForceBadArea(a, 15.0f);
					m_repathTimer.Invalidate();
					m.mode = M_NONE;
					LsTraceNote(UTIL_VarArgs("awp lane: another way round %d's line (after waiting)", k->who));
					return false;
				}
			}
			m.mode = M_FAST;
			m.modeUntil = now + 2.5f;
			m.fastWhy = why;
			LsTraceNote(UTIL_VarArgs("awp lane: across %d's line fast (%s)", k->who, why));
			Hurry(0.5f);
			Run();
			return false;
		}
		// (still: eyes on where it was, the edge of the line)
		Vector look = k->spot + Vector(0, 0, EYE);
		SetLookAt("Loner-Strike: the AWP's line", &look, PRIORITY_MEDIUM, 0.5f);
		ResetStuckMonitor();
		return true;
	}

	if (rushed || !s || now < m.checkAt || m_isWaitingBehindFriend || IsOnLadder())
		return false;
	m.checkAt = now + 0.15f;

	// the first point of the path ahead (within a few strides) in a known one's line, while it isn't in it now
	Vector feet = Feet(this);
	if (LsAwpLineAt(feet, false) >= 0)
		return false;
	float along = 0.0f;
	Vector prev = feet;
	int slot = -1;
	Vector edge;
	// (where it's actually heading first - a swing, a step off the path's line - then the path itself)
	Vector vel = pev->velocity;
	vel.z = 0.0f;
	if (vel.Length2D() > 60.0f)
		for (float t : { 0.25f, 0.5f })
		{
			Vector at = feet + vel * t;
			int j = LsAwpLineAt(at, false);
			if (j >= 0)
			{
				slot = j;
				edge = at;
				break;
			}
		}
	for (int i = m_pathIndex; slot < 0 && i < m_pathLength && along < 260.0f; i++)
	{
		Vector p = m_path[i].pos;
		// (a point a stride past the last, so a long segment's crossing isn't missed)
		Vector d = p - prev;
		float len = float(d.Length2D());
		int steps = Q_max(1, int(len / 64.0f));
		for (int q = 1; q <= steps && slot < 0; q++)
		{
			Vector at = prev + d * (float(q) / float(steps));
			float here = along + len * float(q) / float(steps);
			if (here > 260.0f)
				break;
			int j = LsAwpLineAt(at, false);
			if (j >= 0)
			{
				slot = j;
				edge = at;
			}
		}
		if (slot >= 0)
			break;
		along += len;
		prev = p;
	}
	if (slot < 0 || (edge - feet).Make2D().IsLengthGreaterThan(140.0f))
		return false;
	if (now - m.decidedAt < 6.0f && (edge - m.decidedEdge).IsLengthLessThan(200.0f))
		return false;
	m.decidedAt = now;
	m.decidedEdge = edge;
	const Known &k = s->k[slot];
	m.slot = slot;
	m.edge = edge;

	// already safe to go: smoked, the bolt, a flash just went off on it
	if (Smoked(k, edge) || Bolt(k.who, BOLT - 0.2f))
	{
		m.mode = M_FAST;
		m.modeUntil = now + 2.5f;
		m.fastWhy = Smoked(k, edge) ? "smoked" : "on the bolt";
		LsTraceNote(UTIL_VarArgs("awp lane: across %d's line fast (%s)", k.who, m.fastWhy));
		return false;
	}

	float skill = LsSkill();
	int style = LsStyle();
	// (a newer player, a rusher, now and then just walks out into it - people do)
	float dry = 0.55f * powf(1.0f - skill, 1.5f) + 0.1f * LsAggro() + (style == LS_STYLE_RUSHER ? 0.12f : 0.0f);
	if (LsRushing() || cv_bot_ls_awp_peek.value <= 0.0f || RANDOM_FLOAT(0.0f, 1.0f) < dry)
	{
		if (cv_bot_ls_awp_lane.value > 0.0f && (LsRushing() || RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.6f * skill))
		{
			m.mode = M_FAST;
			m.modeUntil = now + 2.5f;
			m.fastWhy = LsRushing() ? "rushing" : "no peek";
			LsTraceNote(UTIL_VarArgs("awp lane: across %d's line fast (%s)", k.who, m.fastWhy));
		}
		else
			LsTraceNote(UTIL_VarArgs("awp lane: walks into %d's line", k.who));
		return false;
	}

	// a grenade on it first: a smoke across the line near the edge, or a flash over it
	bool nades = cv_bot_ls_awp_nades.value > 0.0f && !LsApiNoNades(this) && m_lsNadePhase == 0 && !m_isWaitingToTossGrenade;
	if (nades && RANDOM_FLOAT(0.0f, 1.0f) < LsNadeUse())
	{
		Vector aim, burst;
		Vector eye = k.spot + Vector(0, 0, EYE);
		Vector toAwp = eye - edge;
		float len = float(toAwp.Length());
		if (LsHasNade(WEAPON_SMOKEGRENADE) && len > 1.0f)
		{
			Vector target = edge + toAwp * (Q_min(450.0f, 0.4f * len) / len);
			target.z = edge.z;
			if (LsPlanThrow(WEAPON_SMOKEGRENADE, target, 220.0f, &aim, &burst))
			{
				LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(4.0f, 8.0f));
				m.mode = M_NADE;
				m.nadeAt = now;
				m.nadeId = WEAPON_SMOKEGRENADE;
				m.goAt = now + 5.0f;	// (out, thrown, landed and up: across once it's on the line, else then)
				m.modeUntil = now + 6.5f;
				LsTraceNote(UTIL_VarArgs("awp lane: smoke on %d's line first", k.who));
				return true;
			}
		}
		bool seen = false;
		if (LsHasNade(WEAPON_FLASHBANG) && LsPlanFlash(edge, eye, &aim, &burst, &seen) && LsFlashSafe(burst, false))
		{
			LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(3.0f, 6.0f));
			m.mode = M_NADE;
			m.nadeAt = now;
			m.nadeId = WEAPON_FLASHBANG;
			m.goAt = now + 3.0f;	// (across as it pops, else then)
			m.modeUntil = now + 4.5f;
			LsTraceNote(UTIL_VarArgs("awp lane: flash on %d first", k.who));
			return true;
		}
	}

	// otherwise: another way (the lurkers, the careful), a jiggle the corner moves do, a fast swing, or a wait
	float r = RANDOM_FLOAT(0.0f, 1.0f);
	float other = (style == LS_STYLE_LURKER || style == LS_STYLE_CAREFUL || style == LS_STYLE_NINJA) ? 0.35f : 0.15f;
	if (r < other && m_lastKnownArea)
	{
		CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&edge);
		if (a && a != m_lastKnownArea)
		{
			LsForceBadArea(a, 15.0f);
			m_repathTimer.Invalidate();
			LsTraceNote(UTIL_VarArgs("awp lane: another way round %d's line", k.who));
			return false;
		}
	}
	if (r < other + 0.35f * skill && cv_bot_ls_awp_lane.value > 0.0f)
	{
		m.mode = M_FAST;
		m.modeUntil = now + 2.5f;
		m.fastWhy = "swing";
		LsTraceNote(UTIL_VarArgs("awp lane: across %d's line fast (swing)", k.who));
		return false;
	}
	m.mode = M_WAIT;
	m.modeUntil = now + (style == LS_STYLE_RUSHER ? RANDOM_FLOAT(1.0f, 2.5f) : RANDOM_FLOAT(2.5f, 6.0f));
	LsTraceNote(UTIL_VarArgs("awp lane: waits at the edge of %d's line", k.who));
	return true;
}
