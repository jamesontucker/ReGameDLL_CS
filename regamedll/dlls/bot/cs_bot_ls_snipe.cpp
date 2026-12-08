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

cvar_t cv_bot_ls_snipe = { "bot_ls_snipe", "1", FCVAR_SERVER, 1.0f, nullptr };

namespace
{
const float APART = 260.0f;			// snipers of a side keep this far from each other's spots
const int SEEN_MAX = 64;
const int POINTS = 26;				// places a spot is judged by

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

// Where this side has seen enemies (each think)
void CCSBot::LsSnipeTick()
{
	MapCheck();
	int team = m_iTeam == CT ? 1 : 0;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (!m_isEnemyVisible || !m_enemy.IsValid() || (now < c.seenAt && c.seenAt < now + 5.0f))
		return;
	c.seenAt = now + 2.0f;
	Seen &s = s_seen[team];
	s.at[s.next] = m_enemy->pev->origin;
	s.next = (s.next + 1) % SEEN_MAX;
	s.n = Q_min(s.n + 1, SEEN_MAX);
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
	Vector pts[POINTS];
	bool seen[POINTS];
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
	for (int q = 0; q < 8 && !about.empty() && n < POINTS; q++)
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
	Hide(&spot, dm ? RANDOM_FLOAT(5.0f, 9.0f) : RANDOM_FLOAT(12.0f, 22.0f), true);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("to a sniper spot");
	return true;
}

// A fight from a spot is over: another one near by (false: none)
bool CCSBot::LsSnipeMoveOn()
{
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
