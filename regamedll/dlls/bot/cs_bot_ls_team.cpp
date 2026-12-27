/*
*
*   Loner-Strike additions to the CZ bots: team play and objectives: trades, spacing, retakes, post-plant, rotations, round plans, kits, pickups.
*   (cs_bot_ls.cpp has the cvars and the rest; the habits here follow the same rules: bot_ls_fight,
*   LsSolo / LsMatch for the mode, LsTrait for each bot's own leanings)
*
*/

#include "precompiled.h"

// Team play each frame (cheap: timers first)
// How far apart two places are for site purposes: height counts two and a half times (nuke's
// sites are one above the other: flat, they're the same place)
static float LsSiteDist(const Vector &a, const Vector &b)
{
	Vector d = a - b;
	d.z *= 2.5f;
	return float(d.Length());
}

static const CCSBotManager::Zone *LsNearZone(const Vector &at)
{
	const CCSBotManager::Zone *best = nullptr;
	float bestD = 1e9f;
	for (int z = 0; TheCSBots() && z < TheCSBots()->GetZoneCount(); z++)
	{
		const CCSBotManager::Zone *zone = TheCSBots()->GetZone(z);
		float d = LsSiteDist(zone->m_center, at);
		if (d < bestD)
		{
			bestD = d;
			best = zone;
		}
	}
	return best;
}

// A site being hit, as a CT side reads it off the radar and the kill feed: teammates dropping
// by one site within seconds. No commander - each CT elsewhere decides for itself whether to
// go (see LsTeamTick)
static int s_hitRound = -1, s_hitZone = -1, s_hitCount = 0, s_hitVictim = 0;
static float s_hitAt = -99.0f, s_hitStart = -99.0f, s_hitDeathAt = -1.0f;

void LsCtSiteDeath(CBasePlayer *pVictim)
{
	if (!pVictim || pVictim->m_iTeam != CT || !TheCSBots() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB
		|| TheCSBots()->IsBombPlanted() || TheCSBots()->GetZoneCount() < 2)
		return;
	float now = gpGlobals->time;
	// (every bot hears of the same death: counted once)
	if (now == s_hitDeathAt && pVictim->entindex() == s_hitVictim)
		return;
	s_hitDeathAt = now;
	s_hitVictim = pVictim->entindex();
	const CCSBotManager::Zone *zone = LsNearZone(pVictim->pev->origin);
	if (!zone || LsSiteDist(zone->m_center, pVictim->pev->origin) > 1100.0f)
		return;
	int z = zone->m_index;
	if (s_hitRound != LsRoundSerial() || s_hitZone != z || now - s_hitAt > 12.0f)
	{
		s_hitRound = LsRoundSerial();
		s_hitZone = z;
		s_hitCount = 0;
		s_hitStart = now;
	}
	s_hitCount++;
	s_hitAt = now;
	// (the CTs remember where they've been dying: bot_ls_site_memory)
	if (TheCSBots()->GetElapsedRoundTime() < 70.0f)
		LsCtSiteHeat(z, 0.35f);
}

// ---- threat memory: after backing off from someone ---------------------------------------
//
// It saw an enemy and backed off (a retreat, or out of a fight into cover): it remembers where,
// how many, what they had and when - only what it saw - for as long as it would (a good player
// most of the round, a newer one a few seconds; careful ones longer, rushers less), keeps
// glancing that way meanwhile (the angle picks favour it, LsScan), and once it's out of sight
// makes up its mind: hold from cover, take another angle on them, go back in, go round, fall
// back to the team - or (a newer one) forget about it. One choice, weighed on what it knows:
// how many, their gun, hurt or not, its own gun, health and bullets, teammates close by, the
// bomb and the clock. Skill is how much of that it takes into account and how surely it picks
// the sensible thing; personality is what it leans to.

bool CCSBot::LsThreatActive() const
{
	return m_lsThreatAt > 0.0f && m_lsThreatRound == LsRoundSerial() && gpGlobals->time < m_lsThreatUntil;
}

void CCSBot::LsThreatNote()
{
	if (!LsFight() || LsSolo() || !LsTeamGame() || LsWeaponModeOn() || !TheCSBots())
		return;
	CBasePlayer *pEnemy = GetEnemy();
	if (!pEnemy || !pEnemy->IsAlive() || GetTimeSinceLastSawEnemy() > 3.0f)
		return;
	float now = gpGlobals->time;
	float skill = LsSkill();
	int style = LsStyle();
	bool fresh = !LsThreatActive() || (GetLastKnownEnemyPosition() - m_lsThreatPos).IsLengthGreaterThan(400.0f);
	// a plan it made stands until something's new: them somewhere else, more of them, a hit taken
	// since - or it's stuck to it as long as it would (a newer one gets restless sooner, a good one
	// sees a plan through, careful ones longest, rushers least). A fall back it chose is a retreat
	// too: not news in itself
	if (m_lsThreatDecided && LsThreatActive())
	{
		float commit = 4.0f + 8.0f * skill;
		if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER)
			commit *= 1.3f;
		else if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
			commit *= 0.7f;
		bool news = fresh || GetNearbyEnemyCount() > m_lsThreatCount || GetTimeSinceAttacked() < now - m_lsThreatDecidedAt;
		if (!news && now - m_lsThreatDecidedAt < commit)
			return;
	}
	// (still the same ones, mid-fight, not decided yet: kept as it is - a cover pick every
	// moment of a long fight isn't a new sighting each time)
	if (!m_lsThreatDecided && !fresh)
	{
		m_lsThreatCount = Q_max(m_lsThreatCount, GetNearbyEnemyCount());
		return;
	}
	m_lsThreatPos = GetLastKnownEnemyPosition();
	m_lsThreatFrom = pev->origin;
	m_lsThreatAt = now;
	m_lsThreatRound = LsRoundSerial();
	m_lsThreatWho = pEnemy->entindex();
	m_lsThreatCount = Q_max(1, GetNearbyEnemyCount());
	m_lsThreatSniper = LsGunClass(pEnemy) == LSG_SNIPER;
	m_lsThreatDecided = false;
	// when it makes up its mind: a good player already knows on the way back (a moment); a newer
	// one once it feels safe, after a pause; rushers fast (impatient), careful ones once settled
	float think = 0.3f + 2.7f * (1.0f - skill) + RANDOM_FLOAT(0.0f, 0.6f);
	if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		think *= 0.6f;
	else if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER)
		think *= 1.3f;
	m_lsThreatDecideAt = now + think;
	float keep = 12.0f + 80.0f * skill;
	if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER)
		keep *= 1.3f;
	else if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		keep *= 0.8f;
	m_lsThreatUntil = now + keep;
	// (and that spot as a little danger in its own memory - once for a new sighting, not again
	// for every cover pick of one fight)
	CNavArea *area = fresh ? TheNavAreaGrid.GetNearestNavArea(&m_lsThreatPos) : nullptr;
	if (area)
		LsAddDangerNearby(0.25f + 0.1f * float(Q_min(3, m_lsThreatCount)), area, &m_lsThreatPos, 350.0f);
	LsTraceNote("threat: remembered");
}

void CCSBot::LsThreatTick()
{
	float now = gpGlobals->time;
	if (m_lsThreatDecided || !LsThreatActive() || now < m_lsThreatDecideAt)
		return;
	// (something else set what it's doing this very moment - a rotation, a step behind a
	// teammate: that stands; it decides on a later think)
	if (GetStateTimestamp() >= now)
		return;
	// (a CT racing the bomb, a plant, a defuse, hostages, an order, the bomb on its back, the
	// team's own site take: no choice of its own to make about them - that comes first)
	// (a CT with the bomb down: the retake or the save decides that)
	bool ctPlanted = m_iTeam == CT && TheCSBots()->IsBombPlanted();
	if (ctPlanted || LsRetakeRush() || IsDefusingBomb() || m_state == &m_plantBombState || IsEscapingFromBomb() || GetHostageEscortCount() > 0
		|| LsOrderActive() || LsPuppetActive() || m_lsSaving || IsCarryingBomb() || m_bIsVIP || LsExecuting())
	{
		m_lsThreatDecided = true;
		m_lsThreatDecidedAt = now;
		return;
	}
	// (out of sight of them first: in a fight it's the fight; off a ladder; and a newer or careful
	// one only once it's in cover and still - a good one already knows on the way back)
	if (IsAttacking() || IsEnemyVisible() || IsUsingLadder())
		return;
	int lsStyle = LsStyle();
	bool settles = LsSkill() < 0.6f || lsStyle == LS_STYLE_CAREFUL || lsStyle == LS_STYLE_CAMPER;
	if (settles && !(IsHiding() ? IsAtHidingSpot() : IsNotMoving()))
		return;
	m_lsThreatDecided = true;
	m_lsThreatDecidedAt = now;

	float skill = LsSkill(), aggro = LsAggro(), team = LsTeamwork();
	int style = LsStyle();
	bool careful = style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER;
	bool bold = style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER;
	bool sneaky = style == LS_STYLE_LURKER || style == LS_STYLE_NINJA;
	// what it knows (how much of it counts: "see", its skill - a newer one goes on fear and
	// impatience, a good one weighs the whole picture)
	float see = skill;
	int many = m_lsThreatCount;
	float hp = LsHealth();
	int mine = LsGunClass(this);
	bool empty = LsOutOfAmmo();
	CBasePlayer *pFoe = UTIL_PlayerByIndex(m_lsThreatWho);
	float foeHp = 100.0f;
	bool hurt = pFoe && pFoe->IsAlive() && LsKnownHurt(pFoe, m_iTeam, &foeHp) && foeHp < 50.0f;
	int mates = 0;
	LsForTeammates(this, [&](CBasePlayer *pPlayer) {
		if ((pPlayer->pev->origin - pev->origin).IsLengthLessThan(800.0f))
			mates++;
	});
	bool bombMap = TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB;
	bool planted = TheCSBots()->IsBombPlanted();
	bool mustGo = bombMap && !planted && m_iTeam == TERRORIST && LsTimeLeft() < 30.0f;
	bool timeOnSide = bombMap && !planted && m_iTeam == CT;

	enum { HOLD, ANGLE, PEEK, ROUND, BACK, FORGET, NUM };
	float w[NUM];
	w[HOLD] = 1.0f + (careful ? 0.8f : 0.0f) + (timeOnSide ? 0.5f : 0.0f) + (mine == LSG_SNIPER ? 0.6f : 0.0f) + see * (many >= 2 ? 0.6f : 0.0f);
	w[ANGLE] = 0.2f + 1.3f * skill + see * (m_lsThreatSniper ? 0.9f : 0.0f) + (careful ? 0.3f : 0.0f);
	w[PEEK] = 0.3f + 1.0f * aggro + (bold ? 0.8f : 0.0f) + see * (hurt ? 1.2f : 0.0f) + see * 0.4f * float(Q_min(2, mates)) + (mustGo ? 1.5f : 0.0f);
	// (the better ones don't walk back into three of them, nor alone into two)
	if (many >= 3)
		w[PEEK] *= 1.0f - 0.7f * see;
	else if (many == 2 && mates == 0)
		w[PEEK] *= 1.0f - 0.4f * see;
	w[ROUND] = (sneaky ? 1.1f : 0.0f) + 0.3f * skill + (many == 1 ? 0.3f : 0.0f) + (mustGo ? 0.4f : 0.0f);
	w[BACK] = see * (many >= 3 ? 1.5f : (many == 2 && mates == 0) ? 0.6f : 0.0f) + (hp < 40.0f ? 0.6f : 0.0f) + 0.4f * team + (empty ? 2.5f : 0.0f);
	w[FORGET] = 1.2f * (1.0f - skill) * (1.0f - skill);
	if (mustGo)
	{
		w[HOLD] *= 0.3f;
		w[BACK] *= 0.2f;
		w[FORGET] = 0.0f;
	}
	if (empty)
		w[PEEK] = w[ROUND] = 0.0f;
	// (the better it is, the more surely the best of them; a newer one's pick is looser)
	float sharp = 1.0f + 3.0f * skill;
	float total = 0.0f;
	for (int i = 0; i < NUM; i++)
	{
		w[i] = w[i] > 0.0f ? powf(w[i], sharp) : 0.0f;
		total += w[i];
	}
	if (total <= 0.0f)
		return;
	float roll = RANDOM_FLOAT(0.0f, total);
	int pick = FORGET;
	for (int i = 0; i < NUM; i++)
	{
		if (roll < w[i])
		{
			pick = i;
			break;
		}
		roll -= w[i];
	}

	CNavArea *threatArea = TheNavAreaGrid.GetNearestNavArea(&m_lsThreatPos);
	// another angle on them: close by, sees the spot, away from where it was seen from
	if (pick == ANGLE)
	{
		CNavArea *bestArea = nullptr;
		float bestD = 900.0f;
		if (threatArea && LsSightReady())
		{
			for (auto area : TheNavAreaList)
			{
				const Vector &c = *area->GetCenter();
				float d = float((c - pev->origin).Length2D());
				// (somewhere else: not the spot it's on)
				if (d >= bestD || d < 150.0f || Q_abs(c.z - pev->origin.z) > 200.0f)
					continue;
				float toThreat = float((c - m_lsThreatPos).Length2D());
				if (toThreat < 300.0f || toThreat > 1600.0f || (c - m_lsThreatFrom).IsLengthLessThan(250.0f) || LsBadArea(area))
					continue;
				if (!LsSees(area, threatArea))
					continue;
				bool taken = false;
				LsForTeammates(this, [&](CBasePlayer *pPlayer) {
					if ((pPlayer->pev->origin - c).IsLengthLessThan(120.0f))
						taken = true;
				});
				if (taken)
					continue;
				bestD = d;
				bestArea = area;
			}
		}
		if (bestArea)
		{
			Vector spot = *bestArea->GetCenter();
			Hide(&spot, RANDOM_FLOAT(6.0f, 14.0f) * (careful ? 1.3f : 1.0f), true);
			LsWhy("threat: another angle on them");
			return;
		}
		pick = HOLD;
	}
	switch (pick)
	{
	case HOLD:
	{
		// (in the cover it's in, or on its way to, a while longer; out in the open: a hiding spot
		// close by, held - eyes on the way they'd come)
		float secs = RANDOM_FLOAT(5.0f, 12.0f) * (careful ? 1.4f : 1.0f);
		if (!IsHiding())
			Hide(m_lastKnownArea, secs, 400.0f, true);
		// (already in cover: that hide runs on a while longer, from now)
		else if (m_state == &m_hideState)
			m_hideState.SetDuration((now - GetStateTimestamp()) + secs);
		float aim = RANDOM_FLOAT(3.0f, 6.0f);
		if (!LsPreAim(m_lsThreatPos, aim))
		{
			Vector at = m_lsThreatPos + Vector(0, 0, HalfHumanHeight);
			SetLookAt("Loner-Strike: pre-aim", &at, PRIORITY_MEDIUM, aim);
		}
		LsWhy("threat: holding it");
		break;
	}
	case PEEK:
	{
		// (the move's route comes from its task: this one's the quick way back in)
		Vector to = m_lsThreatPos;
		if (pFoe && pFoe->IsAlive())
			SetTask(MOVE_TO_LAST_KNOWN_ENEMY_POSITION, pFoe);
		else
			SetTask(SEEK_AND_DESTROY);
		MoveTo(&to, FASTEST_ROUTE);
		LsWhy("threat: back in on them");
		break;
	}
	case ROUND:
	{
		// (not a chase left over from the fight: that task would take the straight way in)
		Vector to = m_lsThreatPos;
		SetTask(SEEK_AND_DESTROY);
		MoveTo(&to, SAFEST_ROUTE);
		LsWhy("threat: going round");
		break;
	}
	case BACK:
	{
		CBasePlayer *pMate = nullptr;
		float best = 2500.0f;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			float d = float((pPlayer->pev->origin - pev->origin).Length());
			if (d > 250.0f && d < best)
			{
				best = d;
				pMate = pPlayer;
			}
		});
		if (pMate)
		{
			Vector to = pMate->pev->origin;
			SetTask(SEEK_AND_DESTROY);
			MoveTo(&to, SAFEST_ROUTE);
		}
		else
			TryToRetreat();
		LsWhy("threat: falling back to the team");
		break;
	}
	default:
		// (out of sight, out of mind)
		m_lsThreatUntil = now + 3.0f;
		LsWhy("threat: forgot about them");
		break;
	}
}

// Out of bullets, how likely it still goes in with the knife: a knifer often, a rusher or a bold
// newer player now and then, nearly never a good careful one
// (anyone a little: people don't all wait out a round with a knife; more the bolder, less the better)
static float LsEmptyDare(const CCSBot *me)
{
	int style = me->LsStyle();
	float floor = 0.15f + 0.3f * me->LsAggro();
	float base = style == LS_STYLE_KNIFER ? 0.5f : style == LS_STYLE_RUSHER ? Q_max(0.3f, floor) : floor;
	return base * (1.1f - 0.4f * me->LsSkill());
}

// The round's out-of-bullets choices, rolled once a round, each bot its own: whether it goes on with
// the knife, whether it creeps up on someone with his back to it (the sneaky ones mostly, the good
// ones often), and how long it waits by a teammate before going on (6-10 s)
void CCSBot::LsEmptyRoll()
{
	int round = LsRoundSerial();
	if (m_lsEmptyRound == round)
		return;
	m_lsEmptyRound = round;
	m_lsEmptyBold = RANDOM_FLOAT(0.0f, 1.0f) < Q_min(1.0f, 2.0f * LsEmptyDare(this));
	int style = LsStyle();
	bool sneaky = style == LS_STYLE_LURKER || style == LS_STYLE_NINJA || style == LS_STYLE_KNIFER;
	float stalk = sneaky ? 0.85f : Q_min(0.75f, 0.1f + 0.5f * LsSkill() + 0.15f * LsAggro());
	m_lsEmptyStalker = RANDOM_FLOAT(0.0f, 1.0f) < stalk;
	m_lsEmptyStayFrom = 0.0f;
	m_lsEmptyStayCap = RANDOM_FLOAT(6.0f, 10.0f);
}

// Out of bullets, how close someone must be before it fights them with the knife rather than gets out
// of their sight: right on top of it (250); one reloading, closer than he'd like - the bolder from
// further; one with his back to it who hasn't hurt it lately, for a stalker (it walks up behind him -
// the attack state's knife sneak)
float CCSBot::LsEmptyEngageRange(CBasePlayer *pEnemy)
{
	float range = 250.0f;
	if (!pEnemy || !pEnemy->IsAlive())
		return range;
	LsEmptyRoll();

	CBasePlayerItem *pItem = pEnemy->m_pActiveItem;
	if (pItem && pItem->IsWeapon() && static_cast<CBasePlayerWeapon *>(pItem)->m_fInReload)
		range = Q_max(range, 250.0f + 450.0f * LsAggro() * (0.6f + 0.4f * LsSkill()));

	if (m_lsEmptyStalker && !IsPlayerFacingMe(pEnemy) && !(GetAttacker() == pEnemy && GetTimeSinceAttacked() < 4.0f))
	{
		float yaw = pEnemy->pev->v_angle.y * float(M_PI / 180.0);
		Vector2D facing(cosf(yaw), sinf(yaw));
		Vector2D toMe = (pev->origin - pEnemy->pev->origin).Make2D().Normalize();
		if (DotProduct(facing, toMe) < 0.2f)
			range = Q_max(range, 550.0f + 200.0f * LsSkill());
	}
	return range;
}

// Team play is bomb and hostage rounds' (the pairs: an entry and his crossfire, held by the way in; the hostage holds and
// rushes): classic maps only, as the human polish (LsHumanMode) and the doctrine scope theirs. Zombie Escape's humans held
// "pair: crossfire by the entry" in ze_moon_palace_b3's spawn hall with the zombies coming (411 traced rows in two rounds),
// and its rounds read as hostage rounds ("hostages-late" hurried them; the maps themselves have no hostages); Zombie Plague
// and the fun modes no better
static bool LsTeamPlayMode()
{
	static float s_at = -1.0f;
	static bool s_on = false;
	if (gpGlobals->time == s_at)
		return s_on;
	s_at = gpGlobals->time;
	s_on = false;
	if (!TheCSBots())
		return false;
	int scen = TheCSBots()->GetScenario();
	if (scen != CCSBotManager::SCENARIO_DEFUSE_BOMB && scen != CCSBotManager::SCENARIO_RESCUE_HOSTAGES)
		return false;
	int kind = LsModeKind();
	if (kind != LSK_CLASSIC_STOCK && kind != LSK_CLASSIC_CUSTOM)
		return false;
	if (LsModeActs() || LsHnsOn() || LsRaceOn() || LsRideOn() || LsSjOn() || LsDrOn() || LsZpOn() || LsZeOn()
		|| (CSGameRules() && CSGameRules()->IsFreeForAll()))
		return false;
	if (CVAR_GET_FLOAT("bot_deathmatch") > 0.0f || CVAR_GET_FLOAT("gm_weapons") > 0.0f || CVAR_GET_FLOAT("gm_nobomb") > 0.0f
		|| CVAR_GET_FLOAT("bot_ls_surf") > 0.0f || CVAR_GET_FLOAT("bot_ls_deathrun") > 0.0f)
		return false;
	s_on = true;
	return true;
}

static void LsQuietContact(bool contact);	// (below: bot_ls_afk_play)

void CCSBot::LsTeamTick()
{
	LS_PROF("LsTeamTick");
	// (Death Race: a race, every runner for itself - no pairs, crossfires or objectives; the map's hostage is
	// Deathrace's own, parked under the map)
	if (!LsFight() || !LsTeamGame() || !IsAlive() || LsDraceOn())
		return;
	float now = gpGlobals->time;
	int round = LsRoundSerial();
	// (a call from last round is no reason to go anywhere now)
	if (m_lsTeamRound != round)
	{
		m_lsTeamRound = round;
		m_lsRotateAt = 0.0f;
		m_lsRotateZone = -1;
		m_lsForTimeRoll = -1;
	}
	// (an entry and its trade partner: bot_ls_pairs)
	LsPairTick();
	// (the CTs' last sight or sound of a T: quiet Ts left, they go looking - LsStalemateTick)
	// (a noise counts while it's fresh: one is remembered for 20 s)
	if (m_iTeam == CT)
		LsQuietContact(IsEnemyVisible() || GetTimeSinceAttacked() < 1.0f || (IsNoiseHeard() && gpGlobals->time - m_noiseTimestamp < 3.0f));

	// a site being hit (two teammates down by it within seconds, off the radar and the kill
	// feed): a CT elsewhere goes over to help, or not, by who it is - team players and the
	// careful mostly go, a camper anchoring its own site mostly stays, a newer player often
	// doesn't read it at all; in a match nearly all of them go. Decided once per hit
	if (m_iTeam == CT && s_hitRound == round && s_hitCount >= (LsCtSiteRead(this, s_hitZone) > 0.3f ? 1 : 2) && now - s_hitAt < 12.0f && m_lsRotateHitAt != s_hitStart
		&& !TheCSBots()->IsBombPlanted() && LsFree() && !IsAttacking() && !LsOrderActive() && !LsSolo() && !LsPlanStays())
	{
		m_lsRotateHitAt = s_hitStart;
		const CCSBotManager::Zone *zone = TheCSBots()->GetZone(s_hitZone);
		float d = zone ? LsSiteDist(zone->m_center, pev->origin) : 0.0f;
		if (zone && d > 600.0f && d < 5000.0f && LsNearZone(pev->origin) != zone)
		{
			int style = LsStyle();
			bool anchoring = style == LS_STYLE_CAMPER && GetTask() == GUARD_BOMB_ZONE;
			float lean = anchoring ? 0.3f : (style == LS_STYLE_LURKER || style == LS_STYLE_NINJA) ? 0.6f
				: (style == LS_STYLE_RUSHER || style == LS_STYLE_CAREFUL) ? 1.15f : 1.0f;
			float chance = (0.35f + 0.4f * LsTeamwork()) * lean * (0.5f + 0.5f * Q_min(1.0f, LsSkill() / 0.35f));
			// (a match's anchor holds its own site, as in LsRadioAnswer)
			if (LsMatch() && !anchoring)
				chance += 0.25f;
			if (RANDOM_FLOAT(0.0f, 1.0f) < chance)
			{
				const Vector *pos = TheCSBots()->GetRandomPositionInZone(zone);
				if (pos)
				{
					MoveTo(pos, FASTEST_ROUTE);
					// (and it stays on that site once there, not back to the one it left)
					m_lsRotateZone = s_hitZone;
					m_lsRotateZoneUntil = now + 45.0f;
					LsWhy("rotate: site hit");
				}
			}
		}
	}

	// hostage maps: a CT on its way in for the hostages, a short walk out and out of their
	// sight, with few teammates near, waits a few seconds for the others rather than walking in
	// alone (the Ts inside hold together; one at a time, the CTs were picked off - on assault
	// they lost four rounds in five). Once a round; rushers and knifers just go, the patient
	// wait longest
	if (m_iTeam == CT && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_RESCUE_HOSTAGES && m_lsHostStageRound != round
		&& GetTask() == COLLECT_HOSTAGES && GetHostageEscortCount() == 0 && IsMovingTo() && HasPath() && LsTimeLeft() > 50.0f && LsFree()
		&& !IsAttacking() && !IsEnemyVisible() && GetFriendsRemaining() >= 2 && !LsOrderActive() && now >= m_lsExecCheckAt)
	{
		m_lsExecCheckAt = now + 0.3f;
		float walk = GetPathDistanceRemaining();
		int style = LsStyle();
		if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER || LsLoner())
			m_lsHostStageRound = round;
		else if (walk > 500.0f && walk < 1100.0f)
		{
			TraceResult tr;
			UTIL_TraceLine(GetEyePosition(), GetPathEndpoint() + Vector(0, 0, 48.0f), ignore_monsters, ENT(pev), &tr);
			if (tr.flFraction < 1.0f)
			{
				m_lsHostStageRound = round;
				int nearMates = 0;
				LsForTeammates(this, [&](CBasePlayer *pPlayer) {
					if (pPlayer->IsAlive() && (pPlayer->pev->origin - pev->origin).IsLengthLessThan(700.0f))
						nearMates++;
				});
				// (standing where it is, still on its way for the hostages - a hide would end in
				// a fresh plan, and one in three went hunting instead; under the 5 s it takes to
				// give up on an area. Anything happening ends the wait: the hold gives way)
				if (nearMates < 2 && !LsPuppetActive())
				{
					float wait = Q_min(4.5f, (2.0f + 2.5f * (1.0f - LsAggro())) * (LsMatch() ? 1.3f : 1.0f));
					m_lsPuppet.any = true;
					m_lsPuppet.holdUntil = now + wait;
					Q_strlcpy(m_lsPuppet.holdTag, "ls");
					LsWhy("hostages: waiting for the team");
				}
			}
		}
	}

	// a CT side well ahead on numbers, half a minute in, no plant: the bold go and find them
	// (4 v 2: the clock's on the Ts, but so is the win)
	if (m_iTeam == CT && m_lsTempoPushRound != round && !TheCSBots()->IsBombPlanted() && LsTempo() >= 2.0f && LsFree() && !IsHiding() && !LsPlanOn()
		&& TheCSBots()->GetElapsedRoundTime() > 30.0f && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB)
	{
		m_lsTempoPushRound = round;
		if (LsSkill() > 0.3f && RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.5f * LsAggro())
		{
			Hunt();
			LsWhy("ahead on numbers: hunting");
		}
	}
	// a T starting to plant close by (the beeps of the keypad): heard - a CT goes for it
	if (m_iTeam == CT && now - m_lsPlantHeardAt > 4.0f && !TheCSBots()->IsBombPlanted() && !IsAttacking())
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pT = UTIL_PlayerByIndex(i);
			if (!pT || !pT->IsAlive() || pT->m_iTeam != TERRORIST || !pT->m_pActiveItem || pT->m_pActiveItem->m_iId != WEAPON_C4)
				continue;
			if (!static_cast<CC4 *>(pT->m_pActiveItem)->m_bStartedArming || (pT->pev->origin - pev->origin).IsLengthGreaterThan(1300.0f))
				continue;
			m_lsPlantHeardAt = now;
			LsTold(pT->pev->origin);
			if (LsFree() && RANDOM_FLOAT(0.0f, 1.0f) < 0.4f + 0.5f * LsSkill())
			{
				Vector at = pT->pev->origin;
				Run();
				Hurry(4.0f);
				MoveTo(&at, FASTEST_ROUTE);
				LsWhy("heard the plant");
			}
			break;
		}
	}

	// a retake: the CTs don't all come in the same way - each, once a round, takes a way in from
	// a side the others aren't coming from (the defuser goes straight for it)
	// (era doctrine's split by the site's ways in instead, cs_bot_ls_doctrine.cpp)
	if (m_iTeam == CT && m_lsRetakeWayRound != round && TheCSBots()->IsBombPlanted() && GetGameState()->GetBombPosition() && !LsDoctrineOn(LSD_RETAKESPLIT) && !LsRtSplitsHere())
		LsRetakeApproach();

	// a CT AWPer early in the round takes a perch over the site it's going to hold (once a
	// round; a sniper who knows the map; not with an order on, nor in a fight)
	if (m_iTeam == CT && m_lsPerchRound != round && !LsOpeningOn() && LsGunClass(this) == LSG_SNIPER && !TheCSBots()->IsBombPlanted() && LsFree() && !LsPlanOn()
		&& TheCSBots()->GetElapsedRoundTime() < 25.0f && LsSkill() > 0.3f && !CSGameRules()->IsFreezePeriod() && now >= m_lsPerchTryAt)
	{
		m_lsPerchTryAt = now + 2.0f;
		const CCSBotManager::Zone *site = nullptr;
		if (HasPath())
		{
			Vector end = GetPathEndpoint();
			site = TheCSBots()->GetZone(&end);
		}
		if (!site)
			site = TheCSBots()->GetClosestZone(&pev->origin);
		if (site && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB && LsTakePerch(site, false))
			LsWhy("awp perch");
		else
			m_lsPerchRound = round;
	}

	// the bomb down somewhere it hasn't seen: a teammate on that site, or one who just died
	// there, calls it ("bomb's at A"), as people do, so the retake goes to the right site
	// instead of guessing one
	if (m_iTeam == CT && TheCSBots()->IsBombPlanted() && !GetGameState()->IsPlantedBombLocationKnown() && now >= m_lsBombCallAt)
	{
		m_lsBombCallAt = now + 1.0f;
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, "grenade")) != nullptr)
		{
			if (!static_cast<CGrenade *>(pEnt)->m_bIsC4)
				continue;
			Vector bomb = pEnt->pev->origin;
			bool called = false;
			for (int i = 1; i <= gpGlobals->maxClients && !called; i++)
			{
				CBasePlayer *pMate = UTIL_PlayerByIndex(i);
				if (!pMate || pMate == this || FNullEnt(pMate->pev) || pMate->m_iTeam != CT)
					continue;
				bool atBomb = (pMate->pev->origin - bomb).IsLengthLessThan(1200.0f);
				// (alive there, or a bot's body there from the last 20 s: its last words. A dead
				// person's position is their spectator camera, so not theirs)
				bool fresh = pMate->IsAlive() || (pMate->IsBot() && static_cast<CCSBot *>(pMate)->LsSinceDied() < 20.0f);
				called = atBomb && fresh;
			}
			if (called)
				GetGameState()->UpdatePlantedBomb(&bomb);
			break;
		}
	}

	// a T not hiding (on its way somewhere, hunting) near a defuse it can hear: the same as one
	// hiding would (LsDefuseHeard), once per defuse
	// (not one running from the blast, nor for a defuse that can't finish in time)
	CBasePlayer *pDefuser = TheCSBots()->GetBombDefuser();
	// (that defuse stopped - a fake, maybe: the next one is a new one, heard like the first)
	if (!pDefuser && cv_bot_ls_fake_defuse.value > 0.0f)
		m_lsDefuseActedAt = -100.0f;
	if (m_iTeam == TERRORIST && pDefuser && !IsHiding() && !IsAttacking() && !LsOrderActive() && !IsEscapingFromBomb()
		&& TheCSBots()->GetBombTimeLeft() > (pDefuser->m_bHasDefuser ? 5.0f : 10.0f) && now - m_lsDefuseActedAt > 12.0f
		&& now >= m_lsDefuseCheckAt)
	{
		m_lsDefuseCheckAt = now + 0.25f;
		// (quiet a while only after heading for it; one it saw and shot at, it keeps listening for)
		if (LsDefuseHeard(TheCSBots()->GetBombDefuser()) == 1 && IsMovingTo())
			m_lsDefuseActedAt = now;
	}

	// a dropped bomb, seen on the radar: the team's fetcher (LsBombFetcher) goes for it,
	// whatever it was doing
	if (m_iTeam == TERRORIST && now >= m_lsFetchCheckAt && TheCSBots()->GetLooseBomb() && !IsAttacking() && m_state != &m_fetchBombState
		&& GetTask() != PLANT_BOMB)
	{
		m_lsFetchCheckAt = now + 1.0f;
		if (LsFetchesBomb())
		{
			if (LsPuppetActive() && !LsOrderActive())
				LsPuppetRelease();
			FetchBomb();
			LsWhy("fetch-bomb");
		}
	}

	// the carrier sticks with a teammate for a while early on (people with the bomb go with
	// someone, not alone through mid), then goes to plant once at a site or when the time's up
	if (m_iTeam == TERRORIST && IsCarryingBomb() && !CSGameRules()->IsFreezePeriod() && !LsOrderActive() && !LsPlanOn())
	{
		if (m_lsCarrierFollowUntil > 0.0f)
		{
			CBasePlayer *pLeader = m_lsCarrierLeader;
			if (IsAtBombsite() || now > m_lsCarrierFollowUntil || !pLeader || !pLeader->IsAlive() || LsTimeLeft() < 35.0f || !IsFollowing())
			{
				m_lsCarrierFollowUntil = 0.0f;
				if (IsFollowing())
					StopFollowing();
				if (!IsAttacking())
					Idle();
			}
		}
		else if (m_lsCarrierFollowRound != round && !IsAttacking() && !IsAtBombsite() && LsStyle() != LS_STYLE_RUSHER && LsTimeLeft() > 45.0f
			&& TheCSBots()->GetElapsedRoundTime() > 2.0f && TheCSBots()->GetElapsedRoundTime() < 40.0f)
		{
			m_lsCarrierFollowRound = round;
			CBasePlayer *pBest = nullptr;
			float best = 1200.0f;
			LsForTeammates(this, [&](CBasePlayer *pPlayer) {
				if (pPlayer->IsBot() && (static_cast<CCSBot *>(pPlayer)->LsLoner() || static_cast<CCSBot *>(pPlayer)->IsCarryingBomb()))
					return;
				float d = float((pPlayer->pev->origin - pev->origin).Length());
				if (d < best)
				{
					best = d;
					pBest = pPlayer;
				}
			});
			if (pBest)
			{
				Follow(pBest);
				m_lsCarrierLeader = pBest;
				m_lsCarrierFollowUntil = now + RANDOM_FLOAT(10.0f, 20.0f);
				LsWhy("carrier-with-team");
			}
		}
	}

	// (nor goes to look into a noise with the bomb on its back: that's for the others)
	if (m_iTeam == TERRORIST && IsCarryingBomb() && m_state == &m_investigateNoiseState && !IsAttacking() && LsTimeLeft() > 20.0f)
	{
		Idle();
		LsWhy("carrier-no-noise");
	}

	// the carrier, on its way to plant: people don't go through the door first with the bomb,
	// nor chase someone they just saw; it lets a teammate go ahead (a few seconds at a time, a
	// few times a round, while there's time) and leaves the chasing to others
	if (m_iTeam == TERRORIST && IsCarryingBomb() && !IsAttacking() && !LsOrderActive() && !CSGameRules()->IsFreezePeriod() && !LsPlanOn()
		&& IsMovingTo() && now >= m_lsCarrierCheckAt)
	{
		m_lsCarrierCheckAt = now + 1.0f;
		if (m_lsCarrierRound != round)
		{
			m_lsCarrierRound = round;
			m_lsCarrierWaits = 0;
		}
		if (GetTask() == MOVE_TO_LAST_KNOWN_ENEMY_POSITION)
		{
			Idle();
			LsWhy("carrier-no-chase");
		}
		else if (GetTask() == PLANT_BOMB && HasPath() && !IsAtBombsite() && LsTimeLeft() > 40.0f && m_lsCarrierWaits < 2
			&& LsStyle() != LS_STYLE_RUSHER && TheCSBots()->GetElapsedRoundTime() < 75.0f)
		{
			Vector goal = GetPathEndpoint();
			float mine = float((goal - pev->origin).Length2D());
			int mates = 0;
			bool ahead = false;
			LsForTeammates(this, [&](CBasePlayer *pPlayer) {
				mates++;
				if (float((goal - pPlayer->pev->origin).Length2D()) < mine - 150.0f)
					ahead = true;
			});
			if (mine < 1500.0f && mine > 500.0f && mates > 0 && !ahead)
			{
				m_lsCarrierWaits++;
				Hide(GetLastKnownArea(), RANDOM_FLOAT(1.5f, 3.0f), 250.0f);
				LsWhy("carrier-waits");
			}
		}
	}

	// a T without the bomb, late with no plant: goes with the carrier to its site, as a team
	// does when the clock's running out (once a round; not mid-fight or under an order)
	if (m_iTeam == TERRORIST && !IsCarryingBomb() && m_lsEscortRound != round && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB
		&& !TheCSBots()->IsBombPlanted() && !CSGameRules()->IsFreezePeriod() && LsTimeLeft() < 25.0f && LsFree() && !m_lsSaving && now >= m_lsEscortCheckAt)
	{
		m_lsEscortCheckAt = now + 2.0f;
		CCSBot *pCarrier = nullptr;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			if (pPlayer->IsBot() && pPlayer->m_bHasC4)
				pCarrier = static_cast<CCSBot *>(pPlayer);
		});
		// (to its site: where it's walking if it's going to plant, else the site closest to it)
		if (pCarrier && (pCarrier->pev->origin - pev->origin).IsLengthLessThan(1500.0f))
		{
			const CCSBotManager::Zone *zone = TheCSBots()->GetClosestZone(&pCarrier->pev->origin);
			Vector to = (pCarrier->GetTask() == PLANT_BOMB && pCarrier->HasPath()) ? pCarrier->GetPathEndpoint() : zone ? zone->m_center : pCarrier->pev->origin;
			m_lsEscortRound = round;
			MoveTo(&to, FASTEST_ROUTE);
			Hurry(15.0f);
			LsWhy("escort-late-bomb");
		}
	}

	// the bomb still on its back with the clock nearly gone: to a site, now
	// (looked at every few seconds: after a fight, or from a hide or someone's "go" order, it
	// still has to get there)
	if (IsCarryingBomb() && now >= m_lsLateBombAt && !IsAttacking() && !m_lsSaving && !IsAtBombsite() && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB
		&& !CSGameRules()->IsFreezePeriod() && LsTimeLeft() < 25.0f)
	{
		m_lsLateBombAt = now + 5.0f;
		Hurry(25.0f);
		if (GetTask() != PLANT_BOMB && (IsHunting() || IsHiding() || IsMovingTo() || IsFollowing() || m_state == &m_idleState))
		{
			if (m_lsPuppet.any)
				LsPuppetRelease();
			Idle();
		}
		LsWhy("late-bomb");
	}

	// a CT with the clock on its side (no plant, little time left): holds where it is, as people
	// do, rather than hunting into the Ts; the bold few keep pushing. A plant still calls it off
	if (m_iTeam == CT && m_lsClockRound != round && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB
		&& !TheCSBots()->IsBombPlanted() && !CSGameRules()->IsFreezePeriod() && LsTimeLeft() < 14.0f + 16.0f * LsTrait(88) && !IsAttacking()
		&& !LsOrderActive() && GetTask() != GUARD_LOOSE_BOMB && GetTask() != GUARD_BOMB_ZONE && !GetGameState()->IsLooseBombLocationKnown()
		&& (IsHunting() || (IsMovingTo() && GetTask() != DEFUSE_BOMB)))
	{
		m_lsClockRound = round;
		if (RANDOM_FLOAT(0.0f, 1.0f) > 0.15f + 0.4f * LsAggro() - (LsMatch() ? 0.2f : 0.0f))
		{
			SetTask(HOLD_POSITION);
			Hide(GetLastKnownArea(), LsTimeLeft() + 5.0f, 500.0f, true);
			LsWhy("hold-the-clock");
		}
	}

	// hostage maps: a T that has reached its spot near the hostages holds it a while, rather
	// than circling them; a CT with the clock running out and no hostages yet hurries for them
	// (hostage play: classic maps only - Zombie Escape's rounds read as hostage rounds, and its humans hurried for a rescue)
	if (TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_RESCUE_HOSTAGES && LsTeamPlayMode() && !CSGameRules()->IsFreezePeriod() && !IsAttacking() && !LsOrderActive())
	{
		if (m_iTeam == TERRORIST && IsHunting() && m_lsHostHoldAt <= now && GetLastKnownArea() && LsFree())
		{
			bool byHostage = false;
			CBaseEntity *pHostage = nullptr;
			while (!byHostage && (pHostage = UTIL_FindEntityByClassname(pHostage, "hostage_entity")))
				byHostage = pHostage->IsAlive() && !(pHostage->pev->effects & EF_NODRAW) && (pHostage->pev->origin - pev->origin).IsLengthLessThan(600.0f);
			// (a share of the team on them, not everyone who walks past: on cs_office the
			// hostages are by the T spawn and 50-80% of the Ts sat there, measured 2026-11-24;
			// LsHostageGuardsEnough keeps it to 30-50% depending on the map)
			int shortBy = LsHostageGuardsShort();
			if (byHostage && shortBy > 0 && RANDOM_FLOAT(0.0f, 1.0f) < (shortBy > 1 ? 0.85f : 0.4f + 0.4f * (1.0f - LsAggro())))
			{
				float secs = RANDOM_FLOAT(8.0f, 20.0f);
				SetTask(GUARD_HOSTAGES);
				Hide(GetLastKnownArea(), secs, 400.0f);
				m_lsHostHoldAt = now + secs + RANDOM_FLOAT(5.0f, 15.0f);
				LsWhy("hold-hostages");
			}
			else
				m_lsHostHoldAt = now + RANDOM_FLOAT(4.0f, 8.0f);
		}
		else if (m_iTeam == CT && m_lsHostRushRound != round && LsTimeLeft() < 40.0f && GetHostageEscortCount() == 0 && CSGameRules()->m_iHostagesRescued == 0)
		{
			m_lsHostRushRound = round;
			Hurry(40.0f);
			LsWhy("hostages-late");
		}
	}

	// a teammate's call it looked into first: on its way now, unless something came up
	if (m_lsRotateAt > 0.0f && now >= m_lsRotateAt)
	{
		m_lsRotateAt = 0.0f;
		if (LsFree())
		{
			MoveTo(&m_lsRotateTo, FASTEST_ROUTE);
			LsWhy("rotate");
		}
	}

	// mid-round, out of a fight, with an SMG, a shotgun or nothing: a rifle or an AWP lying close
	// by is picked up (people swap for a dead player's AK). It walks over first and drops its
	// own only once there; one bot to a gun
	if (m_lsSwapBox.IsValid())
	{
		CBaseEntity *pBox = m_lsSwapBox;
		CBasePlayerItem *pMine = m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
		if (IsAttacking() || !IsMovingTo() || now > m_lsSwapUntil)
		{
			// (cut short by a fight: not a failed try - it may go back for it)
			if (IsAttacking())
				for (int r = 0; r < 4; r++)
					if (static_cast<CBaseEntity *>(m_lsSwapLast[r]) == pBox)
						m_lsSwapLastAt[r] = 0.0f;
			m_lsSwapBox = nullptr;
		}
		else if ((pBox->pev->origin - pev->origin).IsLengthLessThan(90.0f))
		{
			// (a pistol lying there: only one fits, so an empty one of its own goes first)
			const char *model = STRING(pBox->pev->model);
			bool pistol = model && (Q_strstr(model, "w_glock") || Q_strstr(model, "w_usp") || Q_strstr(model, "w_deagle") || Q_strstr(model, "w_p228")
				|| Q_strstr(model, "w_elite") || Q_strstr(model, "w_fiveseven"));
			CBasePlayerItem *pSide = m_rgpPlayerItems[PISTOL_SLOT];
			if (pistol && pSide && LsOutOfAmmo())
			{
				DropPlayerItem(STRING(pSide->pev->classname));
			}
			else if (pMine && !pistol)
			{
				DropPlayerItem(STRING(pMine->pev->classname));
				m_lsSwapDropAt = now;
				m_lsSwapDropPos = pev->origin;
			}
			m_lsSwapBox = nullptr;
		}
	}
	// (dropped its own, and someone took the new one first: its own back)
	else if (m_lsSwapDropAt > 0.0f && now - m_lsSwapDropAt > 1.0f)
	{
		m_lsSwapDropAt = 0.0f;
		if (!m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] && !IsAttacking())
		{
			CBaseEntity *pOwn = nullptr;
			while ((pOwn = UTIL_FindEntityByClassname(pOwn, "weaponbox")))
			{
				if ((pOwn->pev->origin - m_lsSwapDropPos).IsLengthLessThan(150.0f))
				{
					Vector to = pOwn->pev->origin;
					MoveTo(&to, FASTEST_ROUTE);
					LsWhy("swap-back");
					break;
				}
			}
		}
	}
	else if (!TheCSBots()->IsRoundOver() && now >= m_lsSwapCheckAt && !IsAttacking() && !LsOrderActive() && !IsCarryingBomb() && LsFree()
		&& !CSGameRules()->IsFreezePeriod() && !LsWeaponModeOn() && (!TheCSBots()->IsBombPlanted() || LsOutOfAmmo()) && GetHostageEscortCount() == 0
		&& GetTask() != DEFUSE_BOMB && GetTask() != COLLECT_HOSTAGES && GetTask() != RESCUE_HOSTAGES && (GetTimeSinceLastSawEnemy() > 8.0f || LsOutOfAmmo()))
	{
		m_lsSwapCheckAt = now + (LsOutOfAmmo() ? 0.5f : 2.0f);
		bool empty = LsOutOfAmmo();
		CBasePlayerItem *pPrimary = m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
		// (a newer player often doesn't think of it: as if it had no eye for the better gun)
		bool lsNotices = RANDOM_FLOAT(0.0f, 1.0f) < 0.35f + 0.65f * LsSkill();
		bool poor = empty || lsNotices && (!pPrimary || pPrimary->m_iId == WEAPON_MP5N || pPrimary->m_iId == WEAPON_TMP || pPrimary->m_iId == WEAPON_MAC10 || pPrimary->m_iId == WEAPON_UMP45
			|| pPrimary->m_iId == WEAPON_P90 || pPrimary->m_iId == WEAPON_M3 || pPrimary->m_iId == WEAPON_XM1014);
		if (poor)
		{
			static const char *const better[] = { "models/w_ak47.mdl", "models/w_m4a1.mdl", "models/w_awp.mdl", "models/w_sg552.mdl", "models/w_aug.mdl",
				"models/w_galil.mdl", "models/w_famas.mdl" };
			CBaseEntity *pBox = nullptr, *pBest = nullptr;
			float bestCost = 1e9f;
			while ((pBox = UTIL_FindEntityByClassname(pBox, "weaponbox")))
			{
				// (out of bullets: any gun at all, and from further off - with enemies about only one
				// right there, a dive for it; one it knows is there - where someone fell lately - out
				// of sight too)
				float reach = !empty ? 450.0f : GetTimeSinceLastSawEnemy() > 1.5f ? 1500.0f : 350.0f;
				float boxDist = float((pBox->pev->origin - pev->origin).Length());
				if (boxDist > reach)
					continue;
				bool good = empty;
				for (const char *g : better)
					good = good || FStrEq(STRING(pBox->pev->model), g);
				if (!good)
					continue;
				bool known = (!empty || boxDist <= 900.0f) && FVisible(pBox->pev->origin + Vector(0, 0, 8));
				if (!known && empty && (LsRecentDeathNear(TERRORIST, pBox->pev->origin, 200.0f, 60.0f) || LsRecentDeathNear(CT, pBox->pev->origin, 200.0f, 60.0f)))
					known = true;
				if (!known)
					continue;
				// (not out in the spot a teammate just died in, for a better gun - with no bullets
				// left, yes)
				// (a careful or good player leaves it; the greedy and the newer ones sometimes go
				// for the AK anyway)
				if (!empty && LsRecentDeathNear(m_iTeam, pBox->pev->origin, 400.0f, 15.0f)
					&& RANDOM_FLOAT(0.0f, 1.0f) < Q_min(0.95f, (0.3f + 0.65f * LsSkill()) * (1.0f - 0.4f * LsAggro())))
					continue;
				// (and nobody walks out to a gun that dropped seconds ago: whoever got that kill is
				// still looking at it - only with no bullets left)
				if (!empty && LsRecentDeathNear(m_iTeam, pBox->pev->origin, 400.0f, 6.0f))
					continue;
				// (one a living player dropped, a gift or a swap of their own, isn't fair game)
				CBaseEntity *pOwner = pBox->pev->owner ? CBaseEntity::Instance(pBox->pev->owner) : nullptr;
				if (pOwner && pOwner->IsPlayer() && pOwner->IsAlive())
					continue;
				// (another bot already on its way to it)
				bool taken = false;
				LsForTeammates(this, [&](CBasePlayer *pPlayer) {
					if (pPlayer->IsBot() && static_cast<CBaseEntity *>(static_cast<CCSBot *>(pPlayer)->m_lsSwapBox) == pBox)
						taken = true;
				});
				if (taken)
					continue;
				// (one try at each: it went for this one and didn't end up with it - can't take it,
				// or something else pulled it away - it doesn't keep going back and forth)
				bool tried = false;
				for (int r = 0; r < 4; r++)
					if (static_cast<CBaseEntity *>(m_lsSwapLast[r]) == pBox && now - m_lsSwapLastAt[r] < 20.0f)
						tried = true;
				if (tried)
					continue;
				// (the nearest one that qualifies, not the first the game lists - and with an enemy
				// about, not one out toward them)
				float cost = float((pBox->pev->origin - pev->origin).Length());
				if (GetTimeSinceLastSawEnemy() < 3.0f && (pBox->pev->origin - GetLastKnownEnemyPosition()).Length() < (pev->origin - GetLastKnownEnemyPosition()).Length())
					cost += 500.0f;
				if (cost < bestCost)
				{
					bestCost = cost;
					pBest = pBox;
				}
			}
			if (pBest)
			{
				Vector to = pBest->pev->origin;
				MoveTo(&to, FASTEST_ROUTE);
				m_lsSwapLast[m_lsSwapLastSlot] = pBest;
				m_lsSwapLastAt[m_lsSwapLastSlot] = now;
				m_lsSwapLastSlot = (m_lsSwapLastSlot + 1) % 4;
				if (HasPath())
				{
					m_lsSwapBox = pBest;
					m_lsSwapUntil = now + 6.0f;
					LsWhy("swap-gun");
				}
			}
		}
	}

	// out of bullets with no gun lying in sight: most keep a step behind the nearest teammate (a
	// trade, and a gun from the next one to fall) rather than hunt with the knife; a knifer, and
	// some rushers and bold newer players, keep on with the knife (decided once a round)
	// (not while there's an enemy about: it stays in the cover it took until they're out of sight
	// a while - back and forth between the cover and a teammate in a fight otherwise)
	// (shot at with nothing to shoot back by someone it can't see, or isn't fighting: out of his line
	// - not standing there; the one in view is the threat check's, cs_bot_update.cpp)
	if (LsFight() && LsOutOfAmmo() && !LsWeaponModeOn() && !TheCSBots()->IsRoundOver() && !IsAttacking() && LsFree()
		&& GetTimeSinceAttacked() < 1.0f && now - m_lsCoverPickAt > 2.0f && m_state != &m_plantBombState
		&& m_state != &m_defuseBombState && !IsEscapingFromBomb() && !m_lsSwapBox.IsValid())
	{
		CBasePlayer *pShooter = GetAttacker();
		if (pShooter && pShooter->IsAlive() && (pShooter->pev->origin - pev->origin).IsLengthGreaterThan(LsEmptyEngageRange(pShooter))
			&& LsTakeCoverFrom(pShooter->pev->origin, 120.0f, false))
			LsWhy("out of ammo: out of the line of fire");
	}

	// (after a plant it does what the bomb asks - a T by it, a CT to the defuse - not this)
	if (LsFight() && LsTeamGame() && LsOutOfAmmo() && !LsWeaponModeOn() && !TheCSBots()->IsRoundOver() && !IsAttacking() && LsFree()
		&& !LsOrderActive() && !IsCarryingBomb() && !m_lsSwapBox.IsValid() && m_state == &m_huntState && now >= m_lsEmptyTagAt
		&& GetTimeSinceLastSawEnemy() > 4.0f && !TheCSBots()->IsBombPlanted())
	{
		m_lsEmptyTagAt = now + RANDOM_FLOAT(0.6f, 1.5f);
		LsEmptyRoll();
		// (waited by a teammate long enough this round: on with the knife, its own way - a gun off
		// the floor, a creep up on someone - not a whole round on someone's heels)
		if (!m_lsEmptyBold && m_lsEmptyStayFrom > 0.0f && now - m_lsEmptyStayFrom > m_lsEmptyStayCap)
		{
			m_lsEmptyBold = true;
			LsWhy("out of ammo: done waiting, on with the knife");
		}
		CBasePlayer *pMate = nullptr;
		float best = 2500.0f;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			float d = float((pPlayer->pev->origin - pev->origin).Length());
			if (d < best)
			{
				best = d;
				pMate = pPlayer;
			}
		});
		if (!m_lsEmptyBold && pMate && m_lsEmptyStayFrom <= 0.0f)
			m_lsEmptyStayFrom = now;
		// (already just behind them: it waits there, not back and forth between them and the hunt)
		if (!m_lsEmptyBold && pMate && best < 300.0f)
		{
			if (!LsPuppetActive())
			{
				m_lsPuppet.any = true;
				m_lsPuppet.holdUntil = now + RANDOM_FLOAT(1.2f, 2.0f);
				Q_strlcpy(m_lsPuppet.holdTag, "ls");
				LsWhy("out of ammo: with a teammate");
			}
		}
		else if (!m_lsEmptyBold && pMate)
		{
			Vector back = pev->origin - pMate->pev->origin;
			back.z = 0.0f;
			float len = float(back.Length());
			Vector spot = pMate->pev->origin + (len > 1.0f ? back * (RANDOM_FLOAT(140.0f, 220.0f) / len) : Vector(0, 0, 0));
			MoveTo(&spot, SAFEST_ROUTE);
			LsWhy("out of ammo: with a teammate");
		}
	}

	// someone it backed off from: what to do about them
	LsThreatTick();

	// the round's over: a bot without a gun picks one up from the floor close by
	if (TheCSBots()->IsRoundOver() && m_lsPickupRound != round && !m_bHasPrimary && !IsAttacking() && !LsWeaponModeOn())
	{
		m_lsPickupRound = round;
		CBaseEntity *pBox = nullptr, *pBest = nullptr;
		float best = 700.0f;
		static const char *const good[] = { "models/w_ak47.mdl", "models/w_m4a1.mdl", "models/w_awp.mdl", "models/w_sg552.mdl", "models/w_aug.mdl",
			"models/w_galil.mdl", "models/w_famas.mdl", "models/w_m249.mdl", "models/w_g3sg1.mdl", "models/w_sg550.mdl" };
		while ((pBox = UTIL_FindEntityByClassname(pBox, "weaponbox")))
		{
			const char *model = STRING(pBox->pev->model);
			if (FStrEq(model, "models/w_backpack.mdl"))
				continue;
			float d = float((pBox->pev->origin - pev->origin).Length());
			// (a rifle counts as twice as close as a pistol)
			for (const char *g : good)
			{
				if (FStrEq(model, g))
					d *= 0.5f;
			}
			if (d < best)
			{
				best = d;
				pBest = pBox;
			}
		}
		if (pBest && RANDOM_FLOAT(0.0f, 1.0f) < 0.7f)
		{
			MoveTo(&pBest->pev->origin, FASTEST_ROUTE);
			LsWhy("pickup");
		}
		return;
	}

	// a retake: a CT on its own holds back a few seconds before going in (once a round, when
	// there's time), so teammates can catch up rather than everyone going in one by one
	if (m_iTeam == CT && TheCSBots()->IsBombPlanted() && m_lsRetakeRound != round && !IsAttacking() && !IsDefusingBomb()
		&& GetFriendsRemaining() > 0 && GetNearbyFriendCount() == 0 && TheCSBots()->GetBombTimeLeft() > 22.0f)
	{
		const Vector *bomb = GetGameState()->GetBombPosition();
		if (bomb)
		{
			float d = float((*bomb - pev->origin).Length());
			if (d > 800.0f && d < 2200.0f)
			{
				m_lsRetakeRound = round;
				if (RANDOM_FLOAT(0.0f, 1.0f) < (LsMatch() ? 0.85f : 0.5f) * (0.5f + 0.5f * LsTeamwork()))
				{
					Hide(GetLastKnownArea(), RANDOM_FLOAT(3.0f, 6.0f), 200.0f);
					LsWhy("retake-wait");
				}
			}
		}
	}
}

// A teammate's radio call (bot_ls_fight, team modes): people don't all drop everything for
// it. "Follow me" and the like from another bot: now and then (a person asking: as before).
// "Need backup" / "enemy spotted": the newer players run there blindly; the rest take a moment
// to look and only go if they're not busy themselves (the fight they're in comes first)
bool CCSBot::LsRadioAnswer()
{
	if (!LsFight() || !LsTeamGame() || !m_radioSubject)
		return false;
	switch (m_lastRadioCommand)
	{
	case EVENT_RADIO_FOLLOW_ME:
	case EVENT_RADIO_COVER_ME:
	case EVENT_RADIO_STICK_TOGETHER_TEAM:
	case EVENT_RADIO_REGROUP_TEAM:
		// (a person's order stands: another bot's "follow me" doesn't pull it off)
		// (nor off a plan the team's carrying out: only a person's does that)
		if (LsOrderActive() || LsPuppetActive() || m_lsPlantOrderRound == LsRoundSerial() || (m_radioSubject->IsBot() && LsPlanOn()))
			return true;
		if (!m_radioSubject->IsBot() || LsMatch())
			return false;
		return RANDOM_FLOAT(0.0f, 1.0f) > 0.25f;
	case EVENT_RADIO_ENEMY_SPOTTED:
	case EVENT_RADIO_NEED_BACKUP:
	case EVENT_RADIO_TAKING_FIRE:
	{
		// (nor off a plan on its way somewhere: the one closest to it helps of its own accord)
		if (!LsFree() || LsPlanMoving() || LsPlanStays())
			return true;
		if (LsLoner() && RANDOM_FLOAT(0.0f, 1.0f) < 0.6f)
			return true;
		// (a match's anchor holds its own site: a call from the other one is someone else's)
		if (LsMatch() && GetTask() == GUARD_BOMB_ZONE && (LsStyle() == LS_STYLE_CAMPER || LsStyle() == LS_STYLE_CAREFUL)
			&& TheCSBots()->GetClosestZone(&pev->origin) != TheCSBots()->GetClosestZone(&m_radioSubject->pev->origin))
			return true;
		float skill = LsSkill();
		if ((m_radioPosition - pev->origin).IsLengthGreaterThan(2500.0f))
			return true;
		int closer = 0;
		float mine = float((m_radioPosition - pev->origin).Length());
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			if (pPlayer->IsAlive() && (m_radioPosition - pPlayer->pev->origin).IsLengthLessThan(mine))
				closer++;
		});
		if (closer >= 2)
			return true;
		if (m_lastRadioCommand == EVENT_RADIO_ENEMY_SPOTTED)
		{
			Vector look = m_radioPosition + Vector(0, 0, HalfHumanHeight);
			SetLookAt("Loner-Strike: a call", &look, PRIORITY_MEDIUM, 1.0f);
			return true;
		}
		m_lsRotateTo = m_radioPosition;
		if (skill < 0.4f && !LsMatch())
		{
			// the blind rotate
			MoveTo(&m_lsRotateTo, FASTEST_ROUTE);
			LsWhy("rotate-blind");
			GetChatter()->Say("OnMyWay");
			return true;
		}
		Vector look = m_radioPosition + Vector(0, 0, HalfHumanHeight);
		SetLookAt("Loner-Strike: a call", &look, PRIORITY_MEDIUM, 1.0f);
		m_lsRotateAt = gpGlobals->time + RANDOM_FLOAT(1.0f, 2.5f);
		return true;
	}
	default:
		return false;
	}
}

// A teammate's gunfire close by (team modes): a team player not busy with its own fight goes
// to back them up, to trade if they go down. Loners mostly don't; once every few seconds
// A CT once the bomb is down, not defusing yet, who can still get there and defuse in time
// (running, with the kit or without): people on a retake against the clock run and skip the
// careful habits (corner jiggles, off-angles, going over to trade); one who can't make it
// isn't hurried (saving, or making the most of it, is up to the rest of the brain).
bool CCSBot::LsRetakeRush()
{
	if (!LsFight() || m_iTeam != CT || !TheCSBots()->IsBombPlanted() || IsDefusingBomb() || !IsAlive() || LsOrderActive())
		return false;
	float left = TheCSBots()->GetBombTimeLeft();
	const Vector *bomb = GetGameState()->GetBombPosition();
	// (where it is not known yet: the sites are checked in a hurry too)
	float dist = bomb ? float((*bomb - pev->origin).Length2D()) : 1500.0f;
	float defuse = m_bHasDefuser ? 5.0f : 10.0f;
	return dist / 230.0f + defuse + 1.0f < left;
}

// ---- the Ts' site execute ------------------------------------------------------------
//
// A pub team that wins a site gets there together: they gather a short way out (each on its
// own way in: long and catwalk, say), wait for the others, and go in at once, so the CTs
// holding it face several at a time instead of one after another. Ts 400-900 units' walk from
// the round's site, where the site can't see them, stop and wait; three waiting (fewer if fewer
// are left), the first waiting five to eight seconds, or the clock getting short, and they all go. Lurkers on the
// other site, and a team down to one or two, don't wait.

static int s_execRound = -1;
static const CCSBotManager::Zone *s_execSite = nullptr;
static float s_execFirstAt = 0.0f;
static float s_execGoAt = 0.0f;

/// The round's push: (re)set for a new round, or when the team switches site
// The push's parts this round (who's taken which) and where each is going in the site, so the
// next one picks what's missing and somewhere else: no commander, each reads the others
static int s_roleCount[5];
static Vector s_claimed[16];
static int s_claimedCount = 0;

static void LsExecuteRound(const CCSBotManager::Zone *site)
{
	if (s_execRound != LsRoundSerial() || s_execSite != site)
	{
		s_execRound = LsRoundSerial();
		s_execSite = site;
		s_execFirstAt = 0.0f;
		s_execGoAt = 0.0f;
		for (int i = 0; i < 5; i++)
			s_roleCount[i] = 0;
		s_claimedCount = 0;
	}
}

// A spot in the site away from where the others are going (spread, not stacked); a flanker's
// is across the site from where it is (it comes in from the other side)
static const Vector *LsSpreadSpot(const CCSBotManager::Zone *site, const Vector &from, bool farSide)
{
	const Vector *best = nullptr;
	float bestScore = -1e9f;
	for (int t = 0; t < 10; t++)
	{
		const Vector *pos = TheCSBots()->GetRandomPositionInZone(site);
		if (!pos)
			continue;
		float apart = 1000.0f;
		for (int i = 0; i < s_claimedCount; i++)
			apart = Q_min(apart, float((*pos - s_claimed[i]).Length2D()));
		float score = Q_min(apart, 450.0f) + (farSide ? 0.6f : -0.3f) * float((*pos - from).Length2D()) + RANDOM_FLOAT(0.0f, 80.0f);
		if (score > bestScore)
		{
			bestScore = score;
			best = pos;
		}
	}
	if (best && s_claimedCount < 16)
		s_claimed[s_claimedCount++] = *best;
	return best;
}

// Its part in the push, from its gun, its style and what's still missing: an AWPer takes a
// perch over the site (one), a lurker or ninja comes in another way (one, with three or more
// left), the bold ones go first (one or two), the rest trade a step behind
int CCSBot::LsPickRole()
{
	int style = LsStyle();
	int alive = LsAlive(TERRORIST);
	int role;
	if (IsCarryingBomb())
		role = s_roleCount[LSR_ENTRY] == 0 && alive <= 2 ? LSR_ENTRY : LSR_TRADE;	// (the bomb follows the entry in)
	else if (LsGunClass(this) == LSG_SNIPER && s_roleCount[LSR_SNIPER] == 0 && alive >= 3)
		role = LSR_SNIPER;
	else if ((style == LS_STYLE_LURKER || style == LS_STYLE_NINJA) && s_roleCount[LSR_FLANK] == 0 && alive >= 3)
		role = LSR_FLANK;
	else
	{
		// (the entry goes to whoever suits it best of those still to pick, not the first to
		// think: a careful one doesn't go first just because it got there first. Only ones in
		// the push and close enough to go in count)
		int round = LsRoundSerial();
		float mine = LsEntryScore();
		int better = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pT = UTIL_PlayerByIndex(i);
			if (!pT || pT == this || FNullEnt(pT->pev) || !pT->IsAlive() || !pT->IsBot() || pT->m_iTeam != TERRORIST)
				continue;
			CCSBot *pB = static_cast<CCSBot *>(pT);
			// (nor ones whose part is already plain: a flanker-to-be, the sniper, the bomb, one in a fight)
			int st = pB->LsStyle();
			if (pB->IsCarryingBomb() || pB->IsAttacking() || LsGunClass(pB) == LSG_SNIPER || pB->m_state == &pB->m_fetchBombState
				|| pB->m_lsPlantOrderRound == round
				|| ((st == LS_STYLE_LURKER || st == LS_STYLE_NINJA) && s_roleCount[LSR_FLANK] == 0 && alive >= 3))
				continue;
			if (pB->m_lsRoleRound == round || pB->LsOrderActive() || pB->LsLurksOtherSite() || !s_execSite
				|| (s_execSite->m_center - pB->pev->origin).Make2D().IsLengthGreaterThan(1700.0f))
				continue;
			if (pB->LsEntryScore() > mine)
				better++;
		}
		bool bold = style == LS_STYLE_RUSHER || LsAggro() > 0.65f;
		if (better == 0 && (s_roleCount[LSR_ENTRY] == 0 || (bold && s_roleCount[LSR_ENTRY] < 2)))
			role = LSR_ENTRY;
		else
			role = LSR_TRADE;
	}
	s_roleCount[role]++;
	return role;
}

void CCSBot::LsExecuteGo(const CCSBotManager::Zone *site)
{
	int round = LsRoundSerial();
	float now = gpGlobals->time;
	if (m_lsRoleRound != round)
	{
		m_lsRoleRound = round;
		m_lsRole = LsPickRole();
		m_lsPushArrived = false;
		m_lsPushGoAt = now;
		// (a trader a beat behind the entry: close enough to trade, not on its heels)
		m_lsTradeGoAt = m_lsRole == LSR_TRADE ? now + RANDOM_FLOAT(0.6f, 1.3f) : 0.0f;
		if (m_lsRole == LSR_SNIPER && LsTakePerch(site, true))
		{
			m_lsPushRound = round;
			LsWhy("execute: awp perch");
			return;
		}
		if (m_lsRole == LSR_SNIPER)
			m_lsRole = LSR_TRADE;
	}
	if (now < m_lsTradeGoAt)
		return;
	const Vector *pos = LsSpreadSpot(site, pev->origin, m_lsRole == LSR_FLANK);
	if (!pos)
		return;
	m_lsPushRound = round;
	m_lsPushDest = *pos;
	m_lsPushGoAt = now;
	if (IsCarryingBomb())
		SetTask(PLANT_BOMB);
	// (the flanker takes the quieter way round; the rest the quick one)
	MoveTo(pos, m_lsRole == LSR_FLANK ? SAFEST_ROUTE : FASTEST_ROUTE);
	if (m_lsRole == LSR_ENTRY)
		Run();
	LsWhy(m_lsRole == LSR_ENTRY ? "execute: entry" : m_lsRole == LSR_FLANK ? "execute: flank" : "execute: trade");
}

// A plan's last leg into the site: it's in the push, as if it had staged (cs_bot_ls_plans.cpp moves it)
void CCSBot::LsPlanPush(const CCSBotManager::Zone *site, const Vector &dest)
{
	int round = LsRoundSerial();
	float now = gpGlobals->time;
	LsExecuteRound(site);
	m_lsExecSite = site;
	if (m_lsRoleRound != round)
	{
		m_lsRoleRound = round;
		m_lsRole = LsPickRole();
		// (the plan says where: no perch of its own)
		if (m_lsRole == LSR_SNIPER)
			m_lsRole = LSR_TRADE;
		m_lsPushArrived = false;
		m_lsPushGoAt = now;
		m_lsTradeGoAt = 0.0f;
	}
	s_execGoAt = s_execGoAt > 0.0f ? s_execGoAt : now;
	m_lsPushRound = round;
	m_lsPushDest = dest;
	if (IsCarryingBomb())
		SetTask(PLANT_BOMB);
	else if (GetTask() != SEEK_AND_DESTROY)
		SetTask(SEEK_AND_DESTROY);
}

// A perch over a site for an AWPer, from the map knowledge: somewhere outside it with a good
// long view into it (500-1800 units off), high ground better, not seen from everywhere, on
// its own side (a T's on the way in, a CT's toward its spawn); held a while
bool CCSBot::LsTakePerch(const CCSBotManager::Zone *site, bool tSide)
{
	if (!LsSightReady() || !site)
		return false;
	Vector mid = site->m_center;
	CNavArea *midArea = TheNavAreaGrid.GetNearestNavArea(&mid);
	const Vector *own = LsEnemySpawn(m_iTeam == CT ? TERRORIST : CT);	// (its own spawn)
	if (!midArea || !own)
		return false;
	float siteToOwn = float((mid - *own).Length2D());
	CNavArea *best = nullptr;
	float bestScore = -1e9f;
	for (unsigned short i = 0; i < 65000; i++)
	{
		CNavArea *a = LsKnowArea(i);
		if (!a)
			break;
		const Vector &c = *a->GetCenter();
		float d = float((c - mid).Length2D());
		if (d < 500.0f || d > 1800.0f || TheCSBots()->GetZone(&c) == site)
			continue;
		// (its side of the site)
		if (float((c - *own).Length2D()) > siteToOwn)
			continue;
		int q = LsSightQuality(a, midArea);
		if (q < 40)
			continue;
		const LsAreaKnow *k = LsKnow(a);
		// (no crawlspace, nowhere nobody could stand, no spot others are holding)
		if ((k && k->ceiling * 4 < 70) || !LsHeadroom(a))
			continue;
		if (LsSpotCrowded(this, &c))
			continue;
		float score = float(q) + (k ? 0.4f * float(k->high) - 300.0f * float(k->sees) / 2000.0f : 0.0f) + RANDOM_FLOAT(0.0f, 40.0f);
		if (score > bestScore)
		{
			bestScore = score;
			best = a;
		}
	}
	if (!best)
		return false;
	m_lsPerchRound = LsRoundSerial();
	Vector at = *best->GetCenter();
	SetTask(MOVE_TO_SNIPER_SPOT);
	Hide(&at, RANDOM_FLOAT(18.0f, 30.0f), true);
	return true;
}

bool CCSBot::LsLurksOtherSite()
{
	// (said yes to a person's call: with the team; heard it and passed: its own way, the other site)
	int round = LsRoundSerial();
	if (m_lsCallRound == round || IsCarryingBomb())
		return false;
	if (m_lsCallSkipRound == round)
		return true;
	return LsStyle() == LS_STYLE_LURKER ? LsTrait(89) < 0.6f : LsTrait(89) < 0.12f;
}

// How fit it is to go in first: the bold and the rushers, a gun for close work, health; never
// the bomb (it follows the entry in) nor a sniper (that's the perch)
float CCSBot::LsEntryScore()
{
	int style = LsStyle();
	float score = LsAggro() + 0.4f * LsSkill() + 0.3f * float(pev->health) / 100.0f;
	if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		score += 1.0f;
	else if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER)
		score -= 0.5f;
	int gun = LsGunClass(this);
	if (gun == LSG_RIFLE || gun == LSG_SMG || gun == LSG_SHOTGUN || gun == LSG_MG)
		score += 0.3f;
	else if (gun == LSG_SNIPER)
		score -= 1.5f;
	if (IsCarryingBomb())
		score -= 2.0f;
	return score;
}

bool CCSBot::LsExecuting()
{
	// (over for it once it's at its spot in the site, or after 25 s: from there it plays the site)
	return m_iTeam == TERRORIST && m_lsPushRound == LsRoundSerial() && m_lsExecSite == LsTSite() && !TheCSBots()->IsBombPlanted() && IsAlive()
		&& !LsOrderActive() && !m_lsPushArrived && gpGlobals->time - m_lsPushGoAt < 25.0f && gpGlobals->time >= m_lsPushGoAt;
}

void CCSBot::LsExecuteTick()
{
	LS_PROF("LsExecuteTick");
	if (!LsFight() || !LsTeamGame() || m_iTeam != TERRORIST || !IsAlive() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB
		|| TheCSBots()->IsBombPlanted() || CSGameRules()->IsFreezePeriod() || LsOrderActive() || m_lsPlantOrderRound == LsRoundSerial())
		return;
	// (on a plan's way there: the push is its last leg)
	if (LsPlanOn() && m_lsPushRound != LsRoundSerial())
		return;
	// (one on its way to a dropped bomb gets it first: the go, or a wait at the stage, pulled
	// it off the bomb, the fetch check sent it back, and it went to and fro till the time ran
	// out; with the bomb in hand it joins the push)
	if (m_state == &m_fetchBombState)
		return;
	// (no bomb coming - a person sitting on it - and out for the kills: no going back to the site's push)
	if (LsAfkHunting())
		return;
	int round = LsRoundSerial();
	float now = gpGlobals->time;
	const CCSBotManager::Zone *site = LsTSite();
	if (!site || LsLurksOtherSite() || (GetFriendsRemaining() == 0 && m_lsCallRound != round))
		return;
	LsExecuteRound(site);
	// (its own marks count for this round's site only: a switch starts over)
	if (m_lsExecSite != site)
	{
		m_lsExecSite = site;
		m_lsStagedRound = -1;
		m_lsPushRound = -1;
	}
	if (m_lsPushRound == round)
	{
		// at its spot: it holds there, watching the site, while the bomb comes in (the carrier
		// goes on to plant)
		if (!m_lsPushArrived && m_lsRole != LSR_SNIPER && !IsAttacking() && !IsCarryingBomb()
			&& (m_lsPushDest - pev->origin).Make2D().IsLengthLessThan(150.0f))
		{
			m_lsPushArrived = true;
			// (a person's call done: gm_botchat's "still on it" mark goes)
			if (m_lsCallRound == round)
				pev->vuser1.x = 0.0f;
			Hide(GetLastKnownArea(), RANDOM_FLOAT(6.0f, 14.0f), 300.0f);
			LsWhy("execute: holding the site");
		}
		return;
	}

	// gone already: one who comes up after it goes straight in
	float dist = float((site->m_center - pev->origin).Length2D());
	// (close by the way it's walking, not as the crow flies: a site across a wall or water
	// is far; and out of the site's sight, so it waits where it can't be seen. A straight
	// 1,100 units stopped Ts in the open on inferno and aztec)
	bool closeBy = false;
	if (HasPath() && (GetPathEndpoint() - site->m_center).IsLengthLessThan(900.0f))
	{
		float walk = GetPathDistanceRemaining();
		if (walk > 400.0f && walk < 900.0f)
		{
			TraceResult tr;
			UTIL_TraceLine(GetEyePosition(), site->m_center + Vector(0, 0, 48.0f), ignore_monsters, ENT(pev), &tr);
			closeBy = tr.flFraction < 1.0f;
		}
	}
	// a person's call: a rush goes now; and one who said yes heads for the site from wherever it
	// is (running for a rush), the push picking it up once it's close
	bool callRush = false;
	// (and on a rush the bomb carrier goes with them: it only heard where the team's going)
	bool called = LsTeamCalled(&callRush) && (m_lsCallRound == round || (callRush && IsCarryingBomb()));
	if (LsTeamCalled(&callRush) && callRush && s_execGoAt <= 0.0f)
		s_execGoAt = now;
	// (not over a cover run, an avenge hold, a trade or a noise it's looking into: those first)
	if (called && dist >= 1700.0f && !IsAttacking() && now >= m_lsExecCheckAt && (LsFree() || IsCarryingBomb()) && !IsHiding()
		&& m_ignoreEnemiesTimer.IsElapsed() && now - m_lsCoverPickAt > 3.0f && m_state != &m_investigateNoiseState
		&& (!HasPath() || (GetPathEndpoint() - site->m_center).IsLengthGreaterThan(900.0f)))
	{
		m_lsExecCheckAt = now + 0.5f;
		const Vector *in = TheCSBots()->GetRandomPositionInZone(site);
		Vector to = in ? *in : site->m_center;
		MoveTo(&to, FASTEST_ROUTE);
		if (callRush)
			Run();
		LsWhy(callRush ? "call: rushing in" : "call: heading for the site");
		return;
	}
	if (s_execGoAt > 0.0f)
	{
		// (in a fight at the go: it goes once the fight is over)
		if (dist < 1700.0f && !IsAttacking())
			LsExecuteGo(site);
		return;
	}

	// the team left and the clock: whether to wait at all (looked at a few times a second)
	if (now < m_lsExecCheckAt)
		return;
	m_lsExecCheckAt = now + 0.3f;
	int alive = 0, staged = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pT = UTIL_PlayerByIndex(i);
		if (!pT || FNullEnt(pT->pev) || !pT->IsAlive() || pT->m_iTeam != TERRORIST)
			continue;
		alive++;
		if (pT->IsBot() && static_cast<CCSBot *>(pT)->m_lsStagedRound == round && static_cast<CCSBot *>(pT)->m_lsExecSite == site)
			staged++;
	}
	float left = LsTimeLeft();
	bool go = alive <= 2 || left < 45.0f || staged >= Q_min(3, alive)
		|| (s_execFirstAt > 0.0f && now - s_execFirstAt > LsExecPatience());
	if (go && (staged > 0 || alive <= 2 || left < 45.0f))
	{
		s_execGoAt = now;
		return;
	}

	// near the site, not in a fight: wait out of sight for the others
	if (closeBy && m_lsStagedRound != round && !IsAttacking() && !IsEnemyVisible() && GetTimeSinceAttacked() > 3.0f)
	{
		m_lsStagedRound = round;
		if (s_execFirstAt <= 0.0f)
			s_execFirstAt = now;
		// (where it stands, out of the way of the path: a few seconds at most)
		Hide(GetLastKnownArea(), 10.0f, 150.0f);
		LsWhy("stage");
	}
}

// How long it waits at the stage for the others before it calls the go: 5-8 s, a rusher
// (or an aggressive one) a lot less, a careful one a bit more
float CCSBot::LsExecPatience()
{
	float wait = 5.0f + 3.0f * LsTrait(90) - 2.5f * LsAggro();
	int style = LsStyle();
	if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		wait -= 1.5f;
	else if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER)
		wait += 1.5f;
	// (well ahead on numbers: no point waiting long)
	if (LsTempo() >= 2.0f)
		wait *= 0.6f;
	return Q_max(2.0f, wait);
}

bool CCSBot::LsTeamHeard(GameEventType event, CBasePlayer *pPlayer)
{
	if (!LsFight() || !LsTeamGame() || event != EVENT_WEAPON_FIRED || !pPlayer || pPlayer == this || !pPlayer->IsAlive())
		return false;
	if (!LsFree() || TheCSBots()->IsRoundOver() || LsRushing())
		return false;
	// (Zombie Plague: a camper stays with its camp - nobody runs off to trade on a zombie map)
	if (LsZpCamps())
		return false;
	// (an empty gun: not running in to help - only the odd knifer or reckless one goes anyway)
	if (LsOutOfAmmo() && RANDOM_FLOAT(0.0f, 1.0f) >= LsEmptyDare(this))
	{
		m_lsTradeAt = gpGlobals->time;
		return false;
	}
	// (a bot shooting glass, the sky or a wall isn't in a fight)
	if (pPlayer->IsBot() && !static_cast<CCSBot *>(pPlayer)->IsAttacking())
		return false;
	float now = gpGlobals->time;
	if (now - m_lsTradeAt < 5.0f)
		return false;
	float d = float((pPlayer->pev->origin - pev->origin).Length());
	if (d < 250.0f || d > 1000.0f)
		return false;
	// (nor a person shooting at nothing: only with an enemy in their sight)
	if (!pPlayer->IsBot())
	{
		// (an enemy in front of them, in sight; looked for once a moment per shooter, for all
		// the bots: a sprayed clip would otherwise be thousands of traces)
		static float s_checkedAt[MAX_CLIENTS + 1];
		static bool s_foe[MAX_CLIENTS + 1];
		int who = pPlayer->entindex();
		if (who < 1 || who > MAX_CLIENTS)
			return false;
		if (now - s_checkedAt[who] > 0.5f || now < s_checkedAt[who])
		{
			s_checkedAt[who] = now;
			s_foe[who] = false;
			UTIL_MakeVectors(pPlayer->pev->v_angle);
			Vector fwd = gpGlobals->v_forward;
			for (int i = 1; i <= gpGlobals->maxClients && !s_foe[who]; i++)
			{
				CBasePlayer *pOther = UTIL_PlayerByIndex(i);
				if (!pOther || !pOther->IsAlive() || pOther->m_iTeam == pPlayer->m_iTeam || (pOther->m_iTeam != CT && pOther->m_iTeam != TERRORIST))
					continue;
				Vector to = pOther->pev->origin - pPlayer->pev->origin;
				float len = float(to.Length());
				if (len > 2500.0f || (len > 1.0f && float(DotProduct(to, fwd)) / len < 0.5f))
					continue;
				if (pPlayer->FVisible(pOther))
					s_foe[who] = true;
			}
		}
		if (!s_foe[who])
		{
			m_lsTradeAt = now - 3.5f;
			return false;
		}
	}
	m_lsTradeAt = now;
	// (loners mostly leave it, but a lurker or ninja may use it to get round them)
	float chance = LsLoner() ? ((LsStyle() == LS_STYLE_LURKER || LsStyle() == LS_STYLE_NINJA) ? 0.4f : 0.15f) : 0.35f + 0.5f * LsTeamwork();
	if (LsMatch())
		chance = Q_min(0.95f, chance + 0.2f);
	if (RANDOM_FLOAT(0.0f, 1.0f) > chance)
		return false;
	// how it helps, by who it is: the timid hang back out of it; lurkers, ninjas and the
	// careful good ones go round and flank the enemy (from another side); the rest go in close
	// behind them to trade
	float aggro = LsAggro();
	CBasePlayer *pFoe = pPlayer->IsBot() ? static_cast<CCSBot *>(pPlayer)->GetEnemy() : nullptr;
	if (aggro < 0.25f && LsTrait(93) < 0.5f && !LsMatch())
	{
		Hide(GetLastKnownArea(), RANDOM_FLOAT(3.0f, 6.0f), 400.0f);
		LsWhy("hang-back");
		return true;
	}
	bool flanker = LsStyle() == LS_STYLE_LURKER || LsStyle() == LS_STYLE_NINJA || (LsStyle() == LS_STYLE_CAREFUL && LsSkill() > 0.5f);
	if (flanker && pFoe && pFoe->IsAlive() && RANDOM_FLOAT(0.0f, 1.0f) < 0.6f)
	{
		// (a spot to the side of the enemy, away from the line the teammate is shooting along)
		Vector line = pFoe->pev->origin - pPlayer->pev->origin;
		line.z = 0.0f;
		if (!line.IsZero())
		{
			line = line.Normalize();
			Vector side(-line.y, line.x, 0.0f);
			if (DotProduct(side, pev->origin - pPlayer->pev->origin) < 0.0f)
				side = side * -1.0f;
			Vector flank = pFoe->pev->origin + side * 450.0f;
			CNavArea *pArea = TheNavAreaGrid.GetNearestNavArea(&flank);
			if (pArea)
			{
				Vector to = *pArea->GetCenter();
				MoveTo(&to, SAFEST_ROUTE);
				if (HasPath())
				{
					LsWhy("flank");
					return true;
				}
			}
		}
	}
	// near them for the trade, but its own angle: a spot 220-500 from them, clear of every
	// teammate, that sees where the enemy is (or the teammate's area, when it doesn't know) -
	// two players stacked on one spot are one spray's work; the nearer such spot to it. A
	// newer player sometimes just runs in right behind them
	const Vector &mate = pPlayer->pev->origin;
	CNavArea *foeArea = pFoe && pFoe->IsAlive() ? TheNavAreaGrid.GetNearestNavArea(&pFoe->pev->origin) : nullptr;
	CNavArea *mateArea = TheNavAreaGrid.GetNearestNavArea(&mate);
	CNavArea *bestArea = nullptr;
	float bestCost = 1e9f;
	if (RANDOM_FLOAT(0.0f, 1.0f) < 0.4f + 0.6f * LsSkill())
	{
		for (auto area : TheNavAreaList)
		{
			const Vector &c = *area->GetCenter();
			float fromMate = float((c - mate).Length2D());
			if (fromMate < 220.0f || fromMate > 500.0f || Q_abs(c.z - mate.z) > 160.0f)
				continue;
			if (area->GetAttributes() & (NAV_JUMP | NAV_CROUCH))
				continue;
			if (foeArea ? !LsSees(area, foeArea) : (mateArea && !LsSees(area, mateArea)))
				continue;
			bool crowded = false;
			LsForTeammates(this, [&](CBasePlayer *pOther) {
				if ((pOther->pev->origin - c).IsLengthLessThan(200.0f))
					crowded = true;
				// (nor where another bot's already heading: two traders the same tick)
				else if (pOther->IsBot() && static_cast<CCSBot *>(pOther)->HasPath()
					&& (static_cast<CCSBot *>(pOther)->GetPathEndpoint() - c).IsLengthLessThan(200.0f))
					crowded = true;
			});
			if (crowded)
				continue;
			// (nearer it, and not out past the teammate toward the enemy)
			float cost = float((c - pev->origin).Length2D());
			if (pFoe && pFoe->IsAlive() && (c - pFoe->pev->origin).Length2D() < (mate - pFoe->pev->origin).Length2D())
				cost += 400.0f;
			if (cost < bestCost)
			{
				bestCost = cost;
				bestArea = area;
			}
		}
	}
	Vector spot;
	if (bestArea)
		spot = *bestArea->GetCenter();
	else
	{
		Vector to = mate - pev->origin;
		spot = mate - to * (200.0f / d);
	}
	MoveTo(&spot, FASTEST_ROUTE);
	LsWhy("trade");
	return true;
}

// A CT on its own up against two or more Ts before the bomb's planted: most fall back and
// play for time (the team is coming, a site can be retaken); the bold ones take the fight
bool CCSBot::LsPlayForTime()
{
	// (once a contact: back once, then it holds where it got to)
	if (gpGlobals->time - m_lsForTimeAt < 20.0f && gpGlobals->time >= m_lsForTimeAt)
		return false;
	if (!LsFight() || !LsTeamGame() || m_iTeam != CT || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB)
		return false;
	if (TheCSBots()->IsBombPlanted() || GetNearbyFriendCount() > 0 || OutnumberedCount() < 2)
		return false;
	// (rolled once a fight, not every think)
	if (m_lsForTimeRoll < 0)
	{
		float bold = LsAggro();
		// (campers and careful players hold back; rushers and knifers go in)
		float lean = (LsStyle() == LS_STYLE_CAMPER || LsStyle() == LS_STYLE_CAREFUL) ? 1.3f : (LsStyle() == LS_STYLE_RUSHER || LsStyle() == LS_STYLE_KNIFER) ? 0.5f : 1.0f;
		// (its team well ahead on numbers: help's coming, but so is the win - fewer wait)
		float numbers = LsTempo() >= 2.0f ? 0.6f : 1.0f;
		m_lsForTimeRoll = RANDOM_FLOAT(0.0f, 1.0f) < Q_min(0.95f, (LsMatch() ? 0.8f : 0.55f) * (1.2f - bold) * lean * numbers) ? 1 : 0;
	}
	if (m_lsForTimeRoll == 1)
		m_lsForTimeAt = gpGlobals->time;
	return m_lsForTimeRoll == 1;
}

// Guarding the planted bomb: an enemy who ducked out of sight is let come to it (the clock is
// on the Ts' side), rather than chased. Disciplined players nearly always; a few on a pub chase
bool CCSBot::LsHoldsPlant()
{
	if (!LsFight() || !LsTeamGame() || m_iTeam != TERRORIST || !TheCSBots()->IsBombPlanted() || GetTask() != GUARD_TICKING_BOMB)
		return false;
	// (a rusher can't sit still; a camper loves it)
	float lean = LsStyle() == LS_STYLE_CAMPER ? 1.3f : LsStyle() == LS_STYLE_RUSHER ? 0.6f : 1.0f;
	return RANDOM_FLOAT(0.0f, 1.0f) < Q_min(0.97f, (LsMatch() ? 0.9f : 0.65f) * lean);
}

// A T guarding the planted bomb, and a CT starts defusing it: only one it can see is shot at
// straight away. One it only hears takes a moment to register (less for the better ones),
// then it looks to where the sound is and heads there; too far off and it doesn't hear it
int CCSBot::LsDefuseHeard(CBasePlayer *pDefuser)
{
	if (!LsFight() || !LsTeamGame())
		return 0;
	float now = gpGlobals->time;
	// (too far to hear it: nothing to trace for)
	if ((pDefuser->pev->origin - pev->origin).IsLengthGreaterThan(2000.0f))
		return 2;
	if (IsVisible(pDefuser, true))
	{
		Attack(pDefuser);
		return 1;
	}
	float away = float((pDefuser->pev->origin - pev->origin).Length());
	if (away > 1400.0f)
		return 2;
	// (a new defuse: when it notices)
	if (now - m_lsDefuseHeardLast > 1.0f)
		m_lsDefuseNoticeAt = now + RANDOM_FLOAT(0.3f, 0.7f) + 0.6f * (1.0f - LsSkill()) + away / 2800.0f;
	m_lsDefuseHeardLast = now;
	if (now < m_lsDefuseNoticeAt)
		return 2;

	float err = away * (0.12f - 0.06f * LsSkill());
	Vector heard = pDefuser->pev->origin + Vector(RANDOM_FLOAT(-err, err), RANDOM_FLOAT(-err, err), HalfHumanHeight);
	SetLookAt("Loner-Strike: the defuse", &heard, PRIORITY_HIGH, RANDOM_FLOAT(1.0f, 2.0f));
	Vector to = pDefuser->pev->origin;
	MoveTo(&to, FASTEST_ROUTE);
	InhibitLookAround(10.0f);
	LsWhy("defuse-heard");
	return 1;
}

// A CT at the planted bomb about to defuse: without a kit it leaves it to a teammate with one
// who's close (and covers them), and one that couldn't finish in the time left gets out (the
// newer ones try anyway)
bool CCSBot::LsYieldsDefuse()
{
	if (!LsFight() || !LsTeamGame() || !TheCSBots()->IsBombPlanted())
		return false;
	const Vector *bomb = GetGameState()->GetBombPosition();
	if (!bomb)
		return false;
	float left = TheCSBots()->GetBombTimeLeft();
	if (left < (m_bHasDefuser ? 5.0f : 10.0f) + 0.2f)
	{
		// (out of the blast, as stock bots do when it's about to go: not to a hiding spot next
		// to it and back again)
		if (LsTrait(83) < 0.25f + 0.6f * LsSkill())
		{
			EscapeFromBomb();
			LsWhy("no-time-to-defuse");
			return true;
		}
		return false;
	}
	if (m_bHasDefuser || (TheCSBots()->GetBombDefuser() && TheCSBots()->GetBombDefuser() != this))
		return false;
	// (twice a round at most: after that it does it itself)
	int round = LsRoundSerial();
	if (m_lsYieldRound != round)
	{
		m_lsYieldRound = round;
		m_lsYields = 0;
	}
	if (m_lsYields >= 2)
		return false;
	// (a bot with a kit on its way to defuse, close, with time to get there and finish; a
	// person isn't counted: one defusing already has it, one who isn't may never)
	bool kitNear = false;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || pPlayer == this || !pPlayer->IsAlive() || !pPlayer->IsBot() || pPlayer->m_iTeam != m_iTeam || !pPlayer->m_bHasDefuser)
			continue;
		CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
		if (pBot->GetTask() == DEFUSE_BOMB && !pBot->IsAttacking() && (pPlayer->pev->origin - *bomb).IsLengthLessThan(600.0f) && left > 7.0f)
			kitNear = true;
	}
	if (!kitNear)
		return false;
	m_lsYields++;
	SetTask(HOLD_POSITION);
	Hide(GetLastKnownArea(), RANDOM_FLOAT(3.0f, 6.0f), 300.0f);
	LsWhy("kit-defuses");
	return true;
}

// A teammate got a kill early in the round (a CT down in the first 40 s, Ts on a bomb map):
// the bold push on to the site while the CTs are a man down
void CCSBot::LsEarlyPick(CBasePlayer *pVictim, CBasePlayer *pKiller)
{
	if (!LsFight() || !LsTeamGame() || m_iTeam != TERRORIST || pVictim->m_iTeam != CT || pKiller == pVictim || pKiller->m_iTeam != TERRORIST)
		return;
	if (TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB || TheCSBots()->IsBombPlanted() || TheCSBots()->GetElapsedRoundTime() > 40.0f)
		return;
	float aggro = LsAggro();
	if (RANDOM_FLOAT(0.0f, 1.0f) < (LsMatch() ? 0.75f : 0.4f + 0.4f * aggro))
		Hurry(RANDOM_FLOAT(8.0f, 14.0f));
}

cvar_t cv_bot_ls_trade = { "bot_ls_trade", "1", 0, 1.0f, nullptr };	// trades a teammate the way people do (0: as before)

// A teammate went down near it to someone it can't see: the trade, by who it is. A good, bold player swings
// or wide-peeks the spot the shots came from within a second or so (with a teammate who's going for the
// same man, together); an average one peeks more carefully - a short step out, or a flash first if it has
// one; the careful, campers and AWPers hold the angle he has to cross (the caller's hold, as before); a
// newer one now and then freezes, or backs off. Its reaction is a person's (skill), and it goes for where
// the shots came from as heard, never where he is. True: it's dealt with (the swing goes at m_lsPeekAt)
static void LsTradeLog(CCSBot *me, CBasePlayer *pVictim, const char *how)
{
	UTIL_LogPrintf("LS_TRADE bot=\"%s\" for=\"%s\" dist=%.0f skill=%.2f %s\n", STRING(me->pev->netname), STRING(pVictim->pev->netname),
		float((pVictim->pev->origin - me->pev->origin).Length()), me->LsSkill(), how);
}

bool CCSBot::LsTradeReact(CBasePlayer *pVictim, CBasePlayer *pKiller, const Vector &heard)
{
	if (LsPlanTrading(this))
	{
		LsTradeLog(this, pVictim, "plan");
		return true;
	}
	if (IsAttacking() || IsEnemyVisible() || !LsFree() || IsSniper() || LsZpOn() || !LsTeamGame())
	{
		LsTradeLog(this, pVictim, IsAttacking() || IsEnemyVisible() ? "no: fighting" : "no: busy");
		return false;
	}
	int style = LsStyle();
	// (its own entry down: the partner's whole job - a careful one peeks too)
	bool mate = LsPairMate() && static_cast<CBasePlayer *>(m_lsPairLead) == pVictim;
	// (bot_ls_human 16: right by him - within 600 units - a careful one trades too, a camper or AWPer half the time:
	// people traded 22% of deaths within 5 s, these bots 7-8%)
	// (the better the player, the surer the trade: a pub player still often doesn't)
	// (the very top, LsHumanTop: "right by him" reaches further, the peek is likelier and a swing spot is looked for
	// further out still - trades at the top 0.08-0.11 against the pros' 0.23)
	float lsTop = LsHuman(LSH_TRADE) ? LsHumanTop() : 0.0f;
	bool lsClose = LsHuman(LSH_TRADE) && (pVictim->pev->origin - pev->origin).IsLengthLessThan(600.0f + 300.0f * lsTop)
		&& RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.7f * LsHumanPro();
	if ((style == LS_STYLE_CAMPER || (style == LS_STYLE_CAREFUL && !mate) || style == LS_STYLE_AWPER)
		&& !(lsClose && (style == LS_STYLE_CAREFUL || RANDOM_FLOAT(0.0f, 1.0f) < 0.5f)))
	{
		LsTradeLog(this, pVictim, mate ? "hold (style, pair)" : "hold (style)");
		return false;
	}
	float now = gpGlobals->time;
	float skill = LsSkill(), aggro = LsAggro(), team = LsTeamwork();
	Vector here = pev->origin;
	Vector foe = heard - Vector(0, 0, HalfHumanHeight);
	// (a newer player: sometimes it freezes where it is, sometimes it backs away from it)
	if (skill < 0.35f)
	{
		float r = RANDOM_FLOAT(0.0f, 1.0f);
		if (r < 0.3f * (1.0f - skill / 0.35f) + 0.1f)
		{
			Hide(&here, RANDOM_FLOAT(1.5f, 3.0f), true);
			LsWhy("trade: froze");
			LsTradeLog(this, pVictim, "froze");
			return true;
		}
		if (r < 0.45f && aggro < 0.5f && TryToRetreat())
		{
			LsWhy("trade: backed off");
			LsTradeLog(this, pVictim, "backed off");
			return true;
		}
	}
	float peek = 0.2f + 0.4f * aggro + 0.25f * skill + 0.15f * team;
	if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		peek += 0.2f;
	else if (style == LS_STYLE_LURKER || style == LS_STYLE_NINJA)
		peek -= 0.1f;
	if (mate)
		peek += 0.35f;
	if (lsClose)
		peek += 0.25f;
	peek += 0.2f * lsTop;
	if (RANDOM_FLOAT(0.0f, 1.0f) > peek)
	{
		LsTradeLog(this, pVictim, mate ? "hold (roll, pair)" : "hold (roll)");
		return false;
	}
	// (how far a swing it takes: the bold a wide one, an average one a step out)
	bool bold = skill >= 0.55f && aggro >= 0.45f;
	// (a trade's a swing off the angle it's on, not a run across the map: the 3 s it has are gone by the time
	// a long run ends - the nearest spot that sees him, a little further only if there's none)
	float most = bold ? 260.0f : 160.0f;
	Vector spot;
	if (!LsTradeSwingSpot(this, foe, pVictim->pev->origin, most, &spot) && !LsTradeSwingSpot(this, foe, pVictim->pev->origin, most * 1.7f, &spot)
		&& !(LsHuman(LSH_TRADE) && LsHumanPro() > 0.3f && LsTradeSwingSpot(this, foe, pVictim->pev->origin, most * 2.6f, &spot))
		&& !(lsTop > 0.5f && LsTradeSwingSpot(this, foe, pVictim->pev->origin, most * 3.6f, &spot)))
	{
		LsTradeLog(this, pVictim, "no spot");
		return false;
	}
	// (a person's reaction: the better ones quicker; an average one with a flash throws it first)
	float react = 0.1f + 0.45f * (1.0f - skill) + RANDOM_FLOAT(0.0f, 0.2f);
	const char *how = bold ? "trade: swing" : "trade: peek";
	if (!bold && (pev->weapons & (1 << WEAPON_FLASHBANG)) && !IsUsingGrenade() && RANDOM_FLOAT(0.0f, 1.0f) < 0.5f + 0.3f * team)
	{
		LsNadeStart(WEAPON_FLASHBANG, heard, 0.0f);
		react += 0.7f;
		how = "trade: flash, then the peek";
	}
	// (two going for the same man go together: the first one's moment, give or take)
	static float s_goAt[MAX_CLIENTS + 1];
	static int s_goTeam[MAX_CLIENTS + 1];
	int k = pKiller->entindex();
	float go = now + react;
	if (k >= 1 && k <= MAX_CLIENTS)
	{
		if (s_goTeam[k] == m_iTeam && s_goAt[k] > now - 0.5f && s_goAt[k] < now + 2.5f)
			go = Q_max(go, s_goAt[k]) + RANDOM_FLOAT(0.0f, 0.15f);
		s_goAt[k] = go;
		s_goTeam[k] = m_iTeam;
	}
	float err = 6.0f + 40.0f * (1.0f - skill);
	m_lsPeekTo = spot;
	m_lsPeekLook = heard + Vector(RANDOM_FLOAT(-err, err), RANDOM_FLOAT(-err, err), RANDOM_FLOAT(-0.5f, 0.5f) * err);
	m_lsPeekAt = go;
	m_lsPeekUntil = go + float((spot - here).Length2D()) / 240.0f + 2.0f;
	m_lsTradeAt = now;
	if (!IsUsingGrenade())
	{
		ClearLookAt();
		SetLookAt("Loner-Strike: where the shots came from", &m_lsPeekLook, PRIORITY_HIGH, go - now + 0.5f);
	}
	Hide(&here, go - now + 0.2f, true);
	LsWhy(how);
	LsTradeLog(this, pVictim, mate ? (bold ? "trade: swing (pair)" : "trade: peek (pair)") : how);
	return true;
}

void CCSBot::LsTradePeekTick()
{
	if (m_lsPeekAt <= 0.0f)
		return;
	float now = gpGlobals->time;
	if (now > m_lsPeekUntil || !IsAlive())
	{
		m_lsPeekAt = 0.0f;
		return;
	}
	if (now < m_lsPeekAt || IsUsingGrenade())
		return;
	m_lsPeekAt = 0.0f;
	if (IsAttacking() || IsEnemyVisible())
		return;
	ClearLookAt();
	SetLookAt("Loner-Strike: the trade", &m_lsPeekLook, PRIORITY_HIGH, Q_max(1.0f, m_lsPeekUntil - now));
	SetTask(SEEK_AND_DESTROY);
	SetDisposition(ENGAGE_AND_INVESTIGATE);
	LsMoveToRoute(&m_lsPeekTo, FASTEST_ROUTE);
	Run();
	m_lsTradeAt = now;
	LsWhy("trade: going");
}

// Pairs (bot_ls_pairs): people don't spread out one to a lane - an entry goes with a trade partner a
// step behind, so whoever kills the entry is seen by the partner a moment later; a lurker goes alone.
// At the start of each round (no plan on that side) a team's bots that play together - by teamwork
// and skill, the bold to lead, the team players to follow; lurkers, loners, the bomb, a team's AWPer
// and anyone on an order or a plan left out - pair up, up to half the team. The partner follows its
// entry (180-500 behind); when the entry holds still it takes a crossfire spot by him (200-450 off,
// seeing him and where he looks, from another angle, not in front of him). Over at the plant, the
// push into the site (the execute has its own trader), an order or a plan, or when the entry dies -
// that's the trade (LsTradeReact, a partner peeks far more often)
cvar_t cv_bot_ls_pairs = { "bot_ls_pairs", "1", 0, 1.0f, nullptr };	// entries with trade partners (0: everyone its own way, as before)

static int s_pairFormed[2] = { -1, -1 };
// (a plan's side: its players were left out of the round's pairs while the plan had them. bot_ls_plan_pairs 1: once the
// plan's done with them - a null or a short plan's spots reached, a plan dropped - the free ones pair up, once a round)
cvar_t cv_bot_ls_plan_pairs = { "bot_ls_plan_pairs", "0", 0, 0.0f, nullptr };
static int s_pairMore[2] = { -1, -1 };

bool CCSBot::LsPairMate() const
{
	return m_lsPairRound == LsRoundSerial() && m_lsPairLead.IsValid();
}

void CCSBot::LsPairsForm(int team, int round, bool more)
{
	s_pairFormed[team == TERRORIST ? 0 : 1] = round;
	// (more: only the ones not paired yet - the pairs there are stay as they are)
	std::vector<CBasePlayer *> taken;
	if (more)
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || FNullEnt(p->pev) || !p->IsBot() || p->m_iTeam != team)
				continue;
			CCSBot *b = static_cast<CCSBot *>(p);
			if (b->m_lsPairRound == round && b->m_lsPairLead.IsValid())
			{
				taken.push_back(b);
				taken.push_back(b->m_lsPairLead);
			}
		}
	struct C { CCSBot *b; float entry, team; bool leadOnly, used; };
	std::vector<C> c;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || FNullEnt(p->pev) || !p->IsBot() || !p->IsAlive() || p->m_iTeam != team)
			continue;
		CCSBot *b = static_cast<CCSBot *>(p);
		if (more && std::find(taken.begin(), taken.end(), static_cast<CBasePlayer *>(b)) != taken.end())
			continue;
		b->m_lsPairRound = -1;
		b->m_lsPairLead = nullptr;
		b->m_lsPairWaits = 0;
		int style = b->LsStyle();
		if (b->LsOrderActive() || b->LsPlanOn() || b->IsCarryingBomb() || style == LS_STYLE_LURKER || style == LS_STYLE_NINJA
			|| (team == TERRORIST && b->LsLurksOtherSite()) || (LsGunClass(b) == LSG_SNIPER && !CCSBot::LsWeaponModeOn()))
			continue;
		// (who plays with someone: on a pub too most people go the way someone else is going - the
		// popular route, a step behind whoever went first - the team players and the better ones more,
		// a newer or a lone one less. Not the loner rule (teamwork under 0.35): a pub roster is mostly
		// that, and with it out nobody paired at all)
		float team_ = b->LsTeamwork(), skill = b->LsSkill();
		if (RANDOM_FLOAT(0.0f, 1.0f) > 0.6f + 0.3f * team_ + 0.2f * skill)
			continue;
		// (a rusher goes first, never a step behind; a camper anchors - it holds its angle when the
		// entry goes down, so it isn't anyone's trade partner, but it can be the one a partner joins)
		c.push_back({ b, b->LsEntryScore(), team_, style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER || style == LS_STYLE_CAMPER, false });
	}
	if (c.size() < 2)
		return;
	std::sort(c.begin(), c.end(), [](const C &a, const C &z) { return a.entry > z.entry; });
	int pairs = 0, most = int(c.size()) / 2;
	for (size_t l = 0; l < c.size() && pairs < most; l++)
	{
		if (c[l].used)
			continue;
		int best = -1;
		float bestScore = -1e9f;
		for (size_t m = 0; m < c.size(); m++)
		{
			if (m == l || c[m].used || c[m].leadOnly)
				continue;
			float d = float((c[m].b->pev->origin - c[l].b->pev->origin).Length2D());
			float sc = c[m].team + 0.3f * c[m].b->LsSkill() - d / 3000.0f + RANDOM_FLOAT(0.0f, 0.15f);
			if (sc > bestScore)
			{
				bestScore = sc;
				best = int(m);
			}
		}
		if (best < 0)
			break;
		c[l].used = c[best].used = true;
		CCSBot *lead = c[l].b, *mate = c[best].b;
		mate->m_lsPairLead = lead;
		mate->m_lsPairRound = round;
		mate->m_lsPairHolding = false;
		mate->m_lsPairStillAt = 0.0f;
		mate->m_lsPairCheckAt = 0.0f;
		pairs++;
		UTIL_LogPrintf("LS_PAIR team=%s lead=\"%s\" mate=\"%s\" lead_entry=%.2f mate_team=%.2f mate_skill=%.2f\n", team == TERRORIST ? "T" : "CT",
			STRING(lead->pev->netname), STRING(mate->pev->netname), c[l].entry, c[best].team, mate->LsSkill());
	}
}

// A spot for a trade partner by its entry who's holding: 200-450 from him on the same level, in his sight
// and in sight of where he looks, from another angle (25 degrees on), not out in front of him. False: none
static bool LsPairCrossSpot(CCSBot *me, CBasePlayer *pLead, Vector *out, Vector *look)
{
	Vector lead = pLead->pev->origin;
	Vector leadEye = lead + pLead->pev->view_ofs;
	UTIL_MakeVectors(Vector(0.0f, pLead->pev->v_angle.y, 0.0f));
	Vector fwd = gpGlobals->v_forward;
	TraceResult tr;
	UTIL_TraceLine(leadEye, leadEye + fwd * 1200.0f, ignore_monsters, ignore_glass, pLead->edict(), &tr);
	Vector at = tr.vecEndPos - fwd * 24.0f;
	float reach = float((at - leadEye).Length2D());
	if (reach < 250.0f)
		return false;
	const Vector eyeUp(0, 0, 54.0f);
	auto clear = [&](const Vector &a, const Vector &z) {
		UTIL_TraceLine(a, z, ignore_monsters, ignore_glass, nullptr, &tr);
		return tr.flFraction >= 1.0f;
	};
	Vector2D leadDir = (at - lead).Make2D();
	leadDir.NormalizeInPlace();
	float floorZ = lead.z - (pLead->pev->flags & FL_DUCKING ? 18.0f : 36.0f);
	Vector best;
	float bestScore = -1e9f;
	int traces = 0;
	auto consider = [&](const Vector &c, bool cover) {
		float d = float((c - lead).Length2D());
		if (d < 200.0f || d > 450.0f || Q_fabs(c.z - floorZ) > 90.0f || traces > 240)
			return;
		// (not out in front of him: the first one seen)
		if (DotProduct((c - lead).Make2D(), leadDir) > 80.0f)
			return;
		Vector2D mine = (at - c).Make2D();
		mine.NormalizeInPlace();
		if (DotProduct(mine, leadDir) > 0.906f)
			return;
		float sc = -Q_fabs(d - 300.0f) + (cover ? 80.0f : 0.0f) - 0.15f * float((c - me->pev->origin).Length2D()) + RANDOM_FLOAT(0.0f, 40.0f);
		if (sc <= bestScore)
			return;
		traces++;
		if (!clear(c + eyeUp, at) || !clear(c + eyeUp, leadEye) || LsSpotCrowded(me, &c))
			return;
		bestScore = sc;
		best = c;
	};
	for (HidingSpotList::iterator it = TheHidingSpotList.begin(); it != TheHidingSpotList.end(); it++)
		consider(*(*it)->GetPosition(), true);
	for (auto area : TheNavAreaList)
		if ((*area->GetCenter() - lead).Make2D().IsLengthLessThan(450.0f))
			consider(*area->GetCenter(), false);
	if (bestScore < -1e8f)
		return false;
	*out = best;
	*look = at;
	return true;
}


void CCSBot::LsPairTick()
{
	if (cv_bot_ls_pairs.value <= 0.0f || !LsTeamPlayMode() || LsSolo() || CSGameRules()->IsFreezePeriod() || TheCSBots()->IsRoundOver() || (m_iTeam != TERRORIST && m_iTeam != CT))
		return;
	int round = LsRoundSerial();
	float now = gpGlobals->time;
	if (s_pairFormed[m_iTeam == TERRORIST ? 0 : 1] != round && TheCSBots()->GetElapsedRoundTime() > 0.5f)
		LsPairsForm(m_iTeam, round);
	else if (cv_bot_ls_plan_pairs.value > 0.0f && s_pairMore[m_iTeam == TERRORIST ? 0 : 1] != round && LsPlansActive(m_iTeam) && !LsPlanOn()
		&& m_lsPairRound != round && !TheCSBots()->IsBombPlanted() && TheCSBots()->GetElapsedRoundTime() > 3.0f && TheCSBots()->GetElapsedRoundTime() < 45.0f)
	{
		// (two or more of the side free of the plan and not paired: they pair up)
		int free_ = 0;
		LsForTeammates(this, [&](CBasePlayer *p) {
			if (p->IsBot() && p->IsAlive() && !static_cast<CCSBot *>(p)->LsPlanOn() && static_cast<CCSBot *>(p)->m_lsPairRound != round)
				free_++;
		});
		if (free_ >= 1)
		{
			s_pairMore[m_iTeam == TERRORIST ? 0 : 1] = round;
			LsPairsForm(m_iTeam, round, true);
		}
	}

	// an entry with a partner a long way behind (held up, a longer way round): a moment for him to catch
	// up, now and then, early in the round, out of a fight
	if (m_lsPairRound != round)
	{
		if (m_lsPairWaits < 3 && now >= m_lsPairCheckAt && !IsAttacking() && LsFree() && IsMovingTo() == false && m_state == &m_huntState
			&& TheCSBots()->GetElapsedRoundTime() < 50.0f && GetTimeSinceLastSawEnemy() > 5.0f && !LsPuppetActive())
		{
			m_lsPairCheckAt = now + 1.0f;
			CCSBot *pMate = nullptr;
			LsForTeammates(this, [&](CBasePlayer *p) {
				if (p->IsBot() && static_cast<CCSBot *>(p)->m_lsPairRound == round && static_cast<CBasePlayer *>(static_cast<CCSBot *>(p)->m_lsPairLead) == this)
					pMate = static_cast<CCSBot *>(p);
			});
			if (pMate && (pMate->pev->origin - pev->origin).IsLengthGreaterThan(550.0f) && pMate->IsFollowing())
			{
				m_lsPairWaits++;
				m_lsPuppet.any = true;
				m_lsPuppet.holdUntil = now + RANDOM_FLOAT(1.0f, 2.0f);
				Q_strlcpy(m_lsPuppet.holdTag, "ls");
				LsWhy("pair: letting the partner catch up");
			}
		}
		return;
	}

	CBasePlayer *pLead = m_lsPairLead;
	auto end = [&](const char *why) {
		m_lsPairRound = -1;
		m_lsPairHolding = false;
		if (IsFollowing() && GetFollowLeader() == pLead)
		{
			StopFollowing();
			if (m_state == &m_followState && !IsAttacking())
				Idle();
		}
		UTIL_LogPrintf("LS_PAIR end bot=\"%s\" %s\n", STRING(pev->netname), why);
	};
	if (!pLead || !pLead->IsAlive() || pLead->m_iTeam != m_iTeam)
	{
		m_lsPairRound = -1;
		m_lsPairHolding = false;
		return;
	}
	if (TheCSBots()->IsBombPlanted())
		return end("planted");
	if (LsOrderActive() || LsPlanOn() || m_lsCallRound == round)
		return end("order");
	if (IsCarryingBomb())
		return end("bomb");
	if (m_lsPushRound == round)
		return end("push");
	if (now < m_lsPairCheckAt)
		return;
	m_lsPairCheckAt = now + 0.4f;
	float gap0 = float((pLead->pev->origin - pev->origin).Length());
	// (a partner doesn't go off clearing corners on its own: a noise it went to look at, with its entry moving on
	// away from it, is left - at a median 480 behind when he went down, it was too far to trade him)
	if (m_state == &m_investigateNoiseState && gap0 > 350.0f && !IsAttacking() && IsFollowing() && GetFollowLeader() == pLead && LsFree())
	{
		ContinueFollowing();
		LsWhy("pair: back with the entry");
		return;
	}
	if (IsAttacking() || !LsFree() || m_lsPeekAt > 0.0f || now - m_lsTradeAt < 4.0f || m_state == &m_investigateNoiseState || IsUsingGrenade()
		|| m_state == &m_fetchBombState || m_lsSwapBox.IsValid() || m_isWaitingToTossGrenade)
		return;
	float leadSpeed = float(pLead->pev->velocity.Make2D().Length());
	if (leadSpeed > 30.0f)
		m_lsPairStillAt = 0.0f;
	else if (m_lsPairStillAt <= 0.0f)
		m_lsPairStillAt = now;
	bool leadHolds = m_lsPairStillAt > 0.0f && now - m_lsPairStillAt > 1.5f;
	float gap = float((pLead->pev->origin - pev->origin).Length());
	if (m_lsPairHolding)
	{
		// (at its spot: there while he holds by it; he moves on, so does it)
		if (IsHiding() && (pLead->pev->origin - m_lsPairSpot).IsLengthLessThan(550.0f))
			return;
		m_lsPairHolding = false;
		if (IsHiding() && IsFollowing() && GetFollowLeader() == pLead)
		{
			ContinueFollowing();
			LsWhy("pair: on with the entry");
			return;
		}
	}
	if (leadHolds && gap < 700.0f)
	{
		Vector spot, look;
		if (LsPairCrossSpot(this, pLead, &spot, &look))
		{
			m_lsPairHolding = true;
			m_lsPairSpot = spot;
			m_lsPairLook = look;
			float secs = RANDOM_FLOAT(15.0f, 30.0f);
			Hide(&spot, secs, true);
			SetLookAt("Loner-Strike: the crossfire", &m_lsPairLook, PRIORITY_LOW, 3.0f);
			LsWhy("pair: crossfire by the entry");
			UTIL_LogPrintf("LS_PAIR cross bot=\"%s\" lead=\"%s\" dist=%.0f\n", STRING(pev->netname), STRING(pLead->pev->netname),
				float((spot - pLead->pev->origin).Length2D()));
			return;
		}
	}
	// (with him: back on his heels after anything else it did)
	if (!IsFollowing() || GetFollowLeader() != pLead)
	{
		Follow(pLead);
		LsWhy("pair: with the entry");
	}
	else if (m_state != &m_followState && (m_state == &m_huntState || m_state == &m_idleState) && gap > 350.0f)
	{
		ContinueFollowing();
		LsWhy("pair: back with the entry");
	}
}

// A teammate went down to someone this bot can't see: it knows roughly where the shots came
// from, looks that way, hurries a little, and (if it's free to) goes to where the teammate
// fell rather than straight at the killer (which would look like it sees through walls)
void CCSBot::LsAvenge(CBasePlayer *pVictim, CBasePlayer *pKiller)
{
	// (never off a plant, a defuse, a run from the bomb, or hostages in tow - nor pulled off a
	// person's order)
	if (m_state == &m_plantBombState || m_state == &m_defuseBombState || IsEscapingFromBomb() || m_hostageEscortCount > 0 || LsOrderActive())
		return;
	float away = float((pKiller->pev->origin - pev->origin).Length());
	float err = away * (0.15f - 0.08f * LsSkill());
	Vector heard = pKiller->pev->origin + Vector(RANDOM_FLOAT(-err, err), RANDOM_FLOAT(-err, err), HalfHumanHeight);
	SetLookAt("Loner-Strike: where the shots came from", &heard, PRIORITY_HIGH, RANDOM_FLOAT(1.0f, 2.0f));
	// (a player who knows better doesn't walk to the body - the killer's waiting round that
	// corner: it holds an angle on it, eyes on where the shots came from, and lets them come
	// or a teammate trade; the bold and the newer ones go in, as people do)
	// (how likely, and how long: skill and patience say hold, boldness says go - campers and
	// careful players sit on it longest, lurkers and ninjas a while, rushers hardly ever)
	// (the trade, the way people play it - a swing, a flash and a peek, the angle held, or a newer one
	// frozen or backing off - by who it is: LsTradeReact; what it doesn't take on, as before)
	if (cv_bot_ls_trade.value > 0.0f && LsTradeReact(pVictim, pKiller, heard))
		return;
	int style = LsStyle();
	float lean = (style == LS_STYLE_CAMPER || style == LS_STYLE_CAREFUL) ? 1.35f : (style == LS_STYLE_LURKER || style == LS_STYLE_NINJA) ? 1.1f
		: (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER) ? 0.25f : 1.0f;
	float holdOdds = Q_min(0.95f, (0.15f + 0.75f * LsSkill()) * (1.0f - 0.55f * LsAggro()) * lean);
	// (a CT with the bomb down and time to get there doesn't sit on an angle: the clock says go)
	bool holds = !LsSolo() && !LsRetakeRush() && RANDOM_FLOAT(0.0f, 1.0f) < holdOdds;
	if (holds && LsFree() && !IsAttacking())
	{
		float secs = RANDOM_FLOAT(3.0f, 6.0f) * (0.7f + 0.6f * (1.0f - LsAggro())) * (lean > 1.2f ? 1.4f : 1.0f);
		// (already holding a spot: it stays there - only the eyes go to the killer's angle)
		// (and one on its way to cover keeps going there - only the eyes turn)
		if (!IsHiding() && gpGlobals->time - m_lsCoverPickAt > 3.0f)
			Hide(GetLastKnownArea(), secs, 250.0f, true);
		// (the eyes stay on that angle for the hold, not just the first glance: the glance
		// above would block the pre-aim's lower priority)
		float watch = RANDOM_FLOAT(3.0f, 5.0f);
		ClearLookAt();
		if (!LsPreAim(heard, watch))
			SetLookAt("Loner-Strike: where the shots came from", &heard, PRIORITY_HIGH, watch);
		LsWhy("avenge: holding the angle");
		return;
	}
	// (on a timed retake it keeps its way to the bomb: the glance at the shots is all)
	if (LsRetakeRush())
		return;
	Hurry(RANDOM_FLOAT(4.0f, 7.0f));
	if (LsFree() && !LsLoner())
	{
		MoveTo(&pVictim->pev->origin, FASTEST_ROUTE);
		LsWhy("avenge");
	}
}

// A dropped bomb: the nearest one or two Ts go for it (the rest carry on), so the whole team
// doesn't run into the doorway the carrier just died in. Asked again each time a T thinks
// about what to do, counting only living bots: if those two die on the way, the next two
// go; a human standing nearer doesn't hold the bots back (they can't know he will)
bool CCSBot::LsFetchesBomb()
{
	// (a bomb just handed to a person: theirs, nobody walks over for it)
	if (LsBombGiftHeld())
		return false;
	// (one it couldn't get to from about here: a teammate goes, or it's left - LsFetchFailed)
	if (LsFight() && LsFetchCantReach())
		return false;
	if (!LsFight())
		return true;
	if (LsBombFetcher() != this)
		return false;
	// (where a teammate just died: not straight into that angle alone - with a teammate close,
	// or once a few seconds have gone by, or when the clock says now)
	CBaseEntity *pBomb = TheCSBots()->GetLooseBomb();
	// (careful players always wait for company; rushers sometimes just grab it - a steady
	// lean per bot)
	int fetchStyle = LsStyle();
	float careful = (fetchStyle == LS_STYLE_CAREFUL || fetchStyle == LS_STYLE_CAMPER) ? 1.0f
		: (fetchStyle == LS_STYLE_RUSHER || fetchStyle == LS_STYLE_KNIFER) ? 0.4f : 0.3f + 0.6f * LsSkill() - 0.3f * LsAggro();
	if (pBomb && LsBombHot(pBomb->pev->origin) && LsTimeLeft() > 30.0f && LsTrait(51) < careful)
	{
		bool company = false;
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			if ((pPlayer->pev->origin - pev->origin).IsLengthLessThan(600.0f))
				company = true;
		});
		if (!company)
			return false;
	}
	return true;
}

// A dropped bomb it can't get to - lying where its path ends short of it (on a ledge or a crate the nav has no way up
// to, in a corner the walking mesh doesn't reach), or with no path to it at all (the other side of a one-way drop),
// or no nearer for a while. A person tries, maybe once more, then says so and gets on with the round, and someone
// else goes for it. Here: a second go that fails and it gives up on that bomb
// for 30 s - the next nearest T is the fetcher (LsBombFetcher), and if none can get to it the round goes on
// without it. Again sooner if the bomb moves (someone kicks it, a grenade) or the bot is 600 off where it gave up
// (its way there is different now). Before this the state machine went FetchBomb - no path - Idle - FetchBomb
// for minutes (stood still: de_cpl_mill's sewer, de_mirage's A site boxes)
void CCSBot::LsFetchStart()
{
	float now = gpGlobals->time;
	m_lsFetchBestDist = 1.0e9f;
	m_lsFetchBestAt = now;
	m_lsFetchMovedFrom = pev->origin;
	m_lsFetchMovedAt = now;
	m_lsFetchStepsUntil = 0.0f;
	m_lsFetchPathFails = 0;
}

void CCSBot::LsFetchFailed(const char *why)
{
	CBaseEntity *pBomb = TheCSBots()->GetLooseBomb();
	if (!pBomb)
		return;
	float now = gpGlobals->time;
	const Vector &b = pBomb->pev->origin;
	if (m_lsFetchFails > 0 && ((b - m_lsFetchFailBomb).IsLengthGreaterThan(48.0f) || now - m_lsFetchFailAt > 150.0f || now < m_lsFetchFailAt))
		m_lsFetchFails = 0;
	m_lsFetchFails++;
	m_lsFetchFailAt = now;
	m_lsFetchFailBomb = b;
	m_lsFetchFailFrom = pev->origin;
	bool giveUp = m_lsFetchFails >= 2;
	// (30 s; again no better after that, longer each time - 60, 90, 120 - till the bomb or it moves)
	if (giveUp)
		m_lsFetchNoReachUntil = now + 30.0f * float(Q_min(4, m_lsFetchFails - 1));
	m_lsFetchStepsUntil = 0.0f;
	DestroyPath();
	LsWhy(giveUp ? "can't get to the bomb" : "fetch-bomb: another go");
	if (cv_bot_ls_stuck_log.value > 0.0f)
	{
		const CNavArea *ba = TheNavAreaGrid.GetNavArea(&b);
		UTIL_LogPrintf("ls_fetch_fail (by %d) (why \"%s\") (fails %d) (giveup %d) (bomb %.0f %.0f %.0f) (bombarea %d) (at %.0f %.0f %.0f)\n", entindex(), why,
			m_lsFetchFails, int(giveUp), b.x, b.y, b.z, ba ? int(ba->GetID()) : 0, pev->origin.x, pev->origin.y, pev->origin.z);
	}
}

bool CCSBot::LsFetchCantReach() const
{
	float now = gpGlobals->time;
	if (now >= m_lsFetchNoReachUntil || m_lsFetchNoReachUntil - now > 121.0f)
		return false;
	CBaseEntity *pBomb = TheCSBots()->GetLooseBomb();
	if (!pBomb)
		return false;
	return (pBomb->pev->origin - m_lsFetchFailBomb).IsLengthLessThan(48.0f) && (pev->origin - m_lsFetchFailFrom).IsLengthLessThan(600.0f);
}

// Getting nowhere for 12 s, given up as above: close to it (within 400) and no nearer by 48 along its path (round and
// round a ledge, a walk into a wall below it), or anywhere and not 100 from where it stood 12 s ago (stuck on the way).
// Along the path, not straight: up a stair round the side the bomb is further off in a line for a while (de_mirage's
// A nook: 15 bots, all on their way, were counted as getting nowhere)
bool CCSBot::LsFetchHeadway(CBaseEntity *pBomb)
{
	float now = gpGlobals->time;
	// (on a ladder, waiting its turn at one, or shooting out a grate on it: on its way, the clock waits - de_cpl_mill with
	// the bomb in the sewer had 49 "getting nowhere"s from Ts in the queue at the ladder)
	if (IsUsingLadder() || m_lsLadQueued || m_lsLadderBrkOn)
	{
		m_lsFetchBestAt = now;
		m_lsFetchMovedFrom = pev->origin;
		m_lsFetchMovedAt = now;
		return false;
	}
	float d = float((pBomb->pev->origin - pev->origin).Length());
	if (HasPath() && m_pathIndex >= 0 && m_pathIndex < m_pathLength)
	{
		d = float((m_path[m_pathIndex].pos - pev->origin).Length());
		for (int k = m_pathIndex; k + 1 < m_pathLength; k++)
			d += float((m_path[k + 1].pos - m_path[k].pos).Length());
		d += float((pBomb->pev->origin - m_path[m_pathLength - 1].pos).Length());
	}
	if (d < m_lsFetchBestDist - 48.0f || now < m_lsFetchBestAt)
	{
		m_lsFetchBestDist = d;
		m_lsFetchBestAt = now;
	}
	if ((pev->origin - m_lsFetchMovedFrom).IsLengthGreaterThan(100.0f) || now < m_lsFetchMovedAt)
	{
		m_lsFetchMovedFrom = pev->origin;
		m_lsFetchMovedAt = now;
	}
	if (d < 400.0f && now - m_lsFetchBestAt > 12.0f)
	{
		LsFetchFailed("no nearer for 12 s");
		return true;
	}
	if (now - m_lsFetchMovedAt > 12.0f)
	{
		LsFetchFailed("not 100 on in 12 s");
		return true;
	}
	return false;
}

// The bomb right by its path's end (within 140 across, up to a crouch-jump above, not far below): the last steps
// straight at it, a jump if it's on something, crouched in the air - for 3 s
bool CCSBot::LsFetchNear(CBaseEntity *pBomb)
{
	const Vector &b = pBomb->pev->origin;
	float dz = b.z - GetFeetZ();
	if (!((b - pev->origin).Make2D().IsLengthLessThan(140.0f) && dz < 62.0f && dz > -120.0f && m_lsFetchStepsUntil <= 0.0f))
		return false;
	m_lsFetchStepsUntil = gpGlobals->time + 3.0f;
	return true;
}

bool CCSBot::LsFetchLastSteps(CBaseEntity *pBomb)
{
	float now = gpGlobals->time;
	if (m_lsFetchStepsUntil <= 0.0f)
		return false;
	// (the bomb went off somewhere else meanwhile - kicked, blown: no last steps, a new path)
	if ((pBomb->pev->origin - pev->origin).Make2D().IsLengthGreaterThan(200.0f))
	{
		m_lsFetchStepsUntil = 0.0f;
		DestroyPath();
		return false;
	}
	if (now > m_lsFetchStepsUntil || now < m_lsFetchStepsUntil - 4.0f)
	{
		LsFetchFailed("couldn't step onto it");
		Hunt();
		return true;
	}
	Vector b = pBomb->pev->origin;
	MoveTowardsPosition(&b);
	SetLookAt("Loner-Strike: the bomb", &b, PRIORITY_LOW, 0.3f);
	float dz = b.z - GetFeetZ();
	if (dz > StepHeight + 2.0f && (b - pev->origin).Make2D().IsLengthLessThan(64.0f) && now - m_lsFetchJumpAt > 0.8f && (pev->flags & FL_ONGROUND))
	{
		m_lsFetchJumpAt = now;
		Jump(MUST_JUMP);
	}
	// (ducked once in the air: a crouch-jump's height)
	if (!(pev->flags & FL_ONGROUND) && now - m_lsFetchJumpAt > 0.1f && now - m_lsFetchJumpAt < 0.7f)
		Crouch();
	else
		StandUp();
	return true;
}

// The one T bot that goes for a dropped bomb: the nearest that's free (not in a fight, not
// saving its gun, not under a person's order), picked for the team and picked again every
// two seconds, so one that dies, gets into a fight or gets stuck hands it on. (It was "go if
// fewer than two closer ones would": closer ones that never went, hunting or looking into a
// noise, kept everyone back and the bomb lay there: 41% never picked up, 25% for 0.1.2)
CCSBot *CCSBot::LsBombFetcher()
{
	static int s_index = 0;
	static float s_at = -100.0f;
	CBaseEntity *pBomb = TheCSBots()->GetLooseBomb();
	if (!pBomb)
		return nullptr;
	float now = gpGlobals->time;
	CBasePlayer *pKept = s_index ? UTIL_PlayerByIndex(s_index) : nullptr;
	if (now - s_at < 2.0f && now >= s_at && pKept && pKept->IsBot() && pKept->IsAlive() && pKept->m_iTeam == TERRORIST)
		return static_cast<CCSBot *>(pKept);
	s_at = now;
	s_index = 0;
	float best = 1e9f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsBot() || !pPlayer->IsAlive() || pPlayer->m_iTeam != TERRORIST)
			continue;
		CCSBot *pBot = static_cast<CCSBot *>(pPlayer);
		if (pBot->IsAttacking() || pBot->LsSavingGun() || pBot->LsOrderActive() || pBot->LsFetchCantReach())
			continue;
		float d = float((pBomb->pev->origin - pBot->pev->origin).Length());
		if (d < best)
		{
			best = d;
			s_index = i;
		}
	}
	CBasePlayer *pPick = s_index ? UTIL_PlayerByIndex(s_index) : nullptr;
	return pPick ? static_cast<CCSBot *>(pPick) : nullptr;
}

// A map with guns lying about (fy_, some aim_ maps): a bot without a primary at the start of
// a round runs for the best one close by, as people sprint for the AK. One bot to a gun.
void CCSBot::LsFloorGunTick()
{
	LS_PROF("LsFloorGunTick");
	if (!LsFight() || LsSolo() || !IsAlive() || !CSGameRules() || CSGameRules()->IsFreezePeriod() || LsWeaponModeOn())
		return;
	int round = LsRoundSerial();
	if (m_lsFloorRound == round)
	{
		// (got one, or someone else did: a claim only lasts while it's still going for it)
		if (m_lsFloorGun.IsValid() && (m_bHasPrimary || (m_lsFloorGun->pev->effects & EF_NODRAW)))
		{
			bool taken = !m_bHasPrimary;
			m_lsFloorGun = nullptr;
			// (beaten to it: another close by, else on with the round)
			if (taken && TheCSBots()->GetElapsedRoundTime() < 15.0f)
				m_lsFloorRound = -1;
			else if (taken && IsMovingTo() && !IsAttacking() && !LsOrderActive())
				Idle();
		}
		return;
	}
	// (a claim from a round or a life before is no claim)
	m_lsFloorGun = nullptr;
	if (m_bHasPrimary || TheCSBots()->GetElapsedRoundTime() > 15.0f || IsAttacking() || IsCarryingBomb() || IsBuying())
		return;
	m_lsFloorRound = round;
	m_lsFloorGun = nullptr;

	CBaseEntity *pEnt = nullptr, *pBest = nullptr;
	float best = 1500.0f;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "armoury_entity")))
	{
		if (pEnt->pev->effects & EF_NODRAW)
			continue;
		ArmouryItemPack item = static_cast<CArmoury *>(pEnt)->m_iItem;
		if (item >= ARMOURY_FLASHBANG && item != ARMOURY_FAMAS && item != ARMOURY_SG550 && item != ARMOURY_GALIL && item != ARMOURY_UMP45)
			continue;	// (grenades, armour, pistols: not worth the run)
		if (item == ARMOURY_SHIELD)
			continue;
		// (someone already on their way to it)
		bool taken = false;
		for (int i = 1; i <= gpGlobals->maxClients && !taken; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (pPlayer && pPlayer != this && pPlayer->IsBot() && pPlayer->IsAlive() && static_cast<CBaseEntity *>(static_cast<CCSBot *>(pPlayer)->m_lsFloorGun) == pEnt
				&& static_cast<CCSBot *>(pPlayer)->m_lsFloorRound == round)
				taken = true;
		}
		if (taken)
			continue;
		float d = float((pEnt->pev->origin - pev->origin).Length());
		// (a rifle or the AWP is worth a longer run than an SMG or a shotgun)
		bool rifle = item == ARMOURY_AK47 || item == ARMOURY_M4A1 || item == ARMOURY_AWP || item == ARMOURY_SG552 || item == ARMOURY_AUG
			|| item == ARMOURY_FAMAS || item == ARMOURY_GALIL;
		if (rifle)
			d *= 0.6f;
		if (d < best)
		{
			best = d;
			pBest = pEnt;
		}
	}
	if (!pBest)
		return;
	m_lsFloorGun = pBest;
	Vector to = pBest->pev->origin;
	MoveTo(&to, FASTEST_ROUTE);
	LsWhy("floor-gun");
}

// ---- a person sitting on the bomb (bot_ls_afk_play) ---------------------------------------------------------
// A person on T with the bomb who hasn't moved since the round began (gone from the keyboard, alt-tabbed, a
// stand-in client): nobody can plant. Measured 2026-12-19 (bench, de_dust2, a stand-in on T that never moves):
// the Ts went in without the bomb and died, and with only him left the CTs held their plan's spots for the rest
// of the clock - four to five minutes of nothing, two rounds in five, as on the Coach night (14 kills in ten
// minutes, a dropped bomb nobody alive to pick up). On a pub the others don't wait on him all round: they take
// a site and tell him to come ("sector clear", gm_botchat's "plant it"), and when he still doesn't, they go for
// the kills - the only way that round is won. The CTs: once the only Ts left are people nobody has seen or
// heard in a while (the scoreboard says who's alive), they go looking (LsStalemateTick).
cvar_t cv_bot_ls_afk_play = { "bot_ls_afk_play", "1", 0, 1.0f, nullptr };

static int s_afkRound = -1;
static int s_afkUid = 0;
static Vector s_afkFrom;
static float s_afkWatchAt = 0.0f;
static bool s_afkMoved = false;
static int s_afkCallRound[2] = { -1, -1 };	// (the round "plant" and "hunt" were called: once each)
static int s_afkRadioRound = -1, s_afkHuntRadioRound = -1;	// (the round its radio went out: "sector clear", "storm the front")
static int s_quietRound = -1;
static float s_quietContactAt = 0.0f;

// A person who hasn't played since the round began: watched from the freeze's end (or from when he came into the
// slot), never 120 units from where he stood then, no key or look for 10 s, and 20 s of it at least. Moving once
// counts for the round. Not the quiet alone - a person lurking, holding an angle or alone on T is quiet too, and
// the CTs leaving their setup for him handed him free plants (STAB BR-4).
static int s_idleRound[MAX_CLIENTS + 1], s_idleUid[MAX_CLIENTS + 1];
static Vector s_idleFrom[MAX_CLIENTS + 1], s_idleAng[MAX_CLIENTS + 1];
static float s_idleAt[MAX_CLIENTS + 1], s_idleLookAt[MAX_CLIENTS + 1];
static bool s_idleMoved[MAX_CLIENTS + 1];

static bool LsPersonIdle(CBasePlayer *p)
{
	int i = p->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return false;
	float now = gpGlobals->time;
	int round = LsRoundSerial(), uid = GETPLAYERUSERID(p->edict());
	if (s_idleRound[i] != round || s_idleUid[i] != uid)
	{
		s_idleRound[i] = round;
		s_idleUid[i] = uid;
		s_idleFrom[i] = p->pev->origin;
		s_idleAt[i] = now;
		s_idleMoved[i] = false;
		s_idleAng[i] = p->pev->v_angle;
		s_idleLookAt[i] = now;
	}
	if (!s_idleMoved[i] && (p->pev->origin - s_idleFrom[i]).Make2D().IsLengthGreaterThan(120.0f))
		s_idleMoved[i] = true;
	// (a look round - the mouse alone, holding an angle - is playing too; the engine's own check wants yaw and pitch both)
	Vector d = p->pev->v_angle - s_idleAng[i];
	if (Q_fabs(d.x) > 1.0f || Q_fabs(fmodf(d.y + 540.0f, 360.0f) - 180.0f) > 1.0f)
	{
		s_idleAng[i] = p->pev->v_angle;
		s_idleLookAt[i] = now;
	}
	return !s_idleMoved[i] && now - s_idleAt[i] >= 20.0f && now - p->m_fLastMovement >= 10.0f && now - s_idleLookAt[i] >= 10.0f;
}

static bool LsAfkScenario()
{
	return cv_bot_ls_afk_play.value > 0.0f && CSGameRules() && !CSGameRules()->IsFreezePeriod() && TheCSBots()
		&& TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB && !TheCSBots()->IsBombPlanted() && !TheCSBots()->IsRoundOver();
}

CBasePlayer *LsBombAfk()
{
	if (!LsAfkScenario())
		return nullptr;
	float now = gpGlobals->time;
	if (s_afkRound != LsRoundSerial())
	{
		s_afkRound = LsRoundSerial();
		s_afkUid = 0;
	}
	CBasePlayer *pCarrier = nullptr;
	for (int i = 1; i <= gpGlobals->maxClients && !pCarrier; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && !FNullEnt(p->pev) && !p->IsBot() && p->IsAlive() && p->m_iTeam == TERRORIST && p->m_bHasC4)
			pCarrier = p;
	}
	if (!pCarrier)
		return nullptr;
	// (watched from the end of the freeze, or from when he got it: another carrier starts over)
	int uid = GETPLAYERUSERID(pCarrier->edict());
	if (uid != s_afkUid)
	{
		s_afkUid = uid;
		s_afkFrom = pCarrier->pev->origin;
		s_afkWatchAt = now;
		s_afkMoved = false;
	}
	// (once he's gone somewhere he's playing, whatever he does after)
	if (s_afkMoved || (pCarrier->pev->origin - s_afkFrom).Make2D().IsLengthGreaterThan(120.0f))
	{
		s_afkMoved = true;
		return nullptr;
	}
	// (twenty seconds on the spot, no key pressed for ten of them)
	if (now - s_afkWatchAt < 20.0f || now - pCarrier->m_fLastMovement < 10.0f)
		return nullptr;
	return pCarrier;
}

// A CT that sees a T, is shot at or hears one: the Ts left aren't quiet
static void LsQuietContact(bool contact)
{
	if (s_quietRound != LsRoundSerial())
	{
		s_quietRound = LsRoundSerial();
		s_quietContactAt = gpGlobals->time;
	}
	if (contact)
		s_quietContactAt = gpGlobals->time;
	// (and how each person on T has been since the round began: run from every CT bot's think, so a few times a second)
	if (CSGameRules() && !CSGameRules()->IsFreezePeriod())
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && !FNullEnt(p->pev) && !p->IsBot() && p->IsAlive() && p->m_iTeam == TERRORIST)
				LsPersonIdle(p);
		}
}

static float LsQuietFor()
{
	return s_quietRound == LsRoundSerial() ? gpGlobals->time - s_quietContactAt : 0.0f;
}

bool LsQuietPeopleLeft(float secs)
{
	if (!LsAfkScenario() || s_quietRound != LsRoundSerial())
		return false;
	int people = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || FNullEnt(p->pev) || !p->IsAlive() || p->m_iTeam != TERRORIST)
			continue;
		if (p->IsBot())
			return false;
		// (each of them AFK, not only unseen)
		if (!LsPersonIdle(p))
			return false;
		people++;
	}
	return people > 0 && LsQuietFor() >= secs;
}

bool CCSBot::LsAfkHunting() const
{
	return m_lsAfkHunt && m_iTeam == TERRORIST && m_lsAfkRound == LsRoundSerial();
}

// A T with the bomb sitting with a person who never moved: in the site it holds a while (the first one there
// tells him), then - or with the clock getting short, or after a long wait elsewhere - out for the kills
void CCSBot::LsAfkBombTick()
{
	float now = gpGlobals->time;
	if (m_iTeam != TERRORIST || now < m_lsAfkCheckAt || !LsFight() || LsSolo() || !LsTeamGame() || !IsAlive())
		return;
	m_lsAfkCheckAt = now + 0.5f;
	int round = LsRoundSerial();
	if (m_lsAfkRound != round)
	{
		m_lsAfkRound = round;
		m_lsAfkSiteAt = -1.0f;
		m_lsAfkHunt = false;
	}
	CBasePlayer *pAfk = LsBombAfk();
	if (!pAfk)
	{
		// (he's back: the round's the bomb's again - from wherever they are)
		m_lsAfkHunt = false;
		return;
	}
	if (m_lsAfkHunt || IsAttacking() || LsOrderActive() || IsCarryingBomb() || m_lsSaving)
		return;
	if (m_lsAfkSiteAt < 0.0f && IsAtBombsite())
	{
		m_lsAfkSiteAt = now;
		// ("sector clear": come and plant - and the line for gm_botchat to say, once)
		if (GetTimeSinceLastSawEnemy() > 5.0f && s_afkRadioRound != round)
		{
			float sent = m_lastRadioSentTimestamp;
			SendRadioMessage(EVENT_RADIO_SECTOR_CLEAR);
			if (m_lastRadioSentTimestamp != sent)
				s_afkRadioRound = round;
		}
		if (s_afkCallRound[0] != round)
		{
			s_afkCallRound[0] = round;
			LsPlanCall(TERRORIST, this, "plant", &pev->origin);
		}
	}
	// (how long it holds for him: the careful longer, rushers hardly)
	int style = LsStyle();
	float hold = 12.0f + 18.0f * (1.0f - LsAggro()) + 10.0f * LsTrait(931);
	if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER)
		hold += 8.0f;
	else if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		hold -= 8.0f;
	float noticed = s_afkWatchAt + 20.0f;
	bool held = m_lsAfkSiteAt >= 0.0f && now - m_lsAfkSiteAt > Q_max(5.0f, hold);
	bool late = LsTimeLeft() < 70.0f + 40.0f * LsTrait(932);
	bool long_ = now - noticed > 55.0f + 35.0f * LsTrait(933) + hold;
	if (!held && !late && !long_)
		return;
	// (not straight out of a fight it's still in cover from)
	if (IsHiding() && Q_min(GetTimeSinceLastSawEnemy(), GetTimeSinceAttacked()) < 6.0f)
		return;
	m_lsAfkHunt = true;
	if (LsPuppetActive())
		LsPuppetRelease();
	if (IsFollowing())
		StopFollowing();
	SetTask(SEEK_AND_DESTROY);
	Hunt();
	LsWhy("no bomb coming: going for the kills");
	if (s_afkCallRound[1] != round)
	{
		s_afkCallRound[1] = round;
		LsPlanCall(TERRORIST, this, "hunt", nullptr);
	}
	// ("storm the front": the radio's odds are the radio's, so the next one out tries too, till one says it)
	if (s_afkHuntRadioRound != round)
	{
		float sent = m_lastRadioSentTimestamp;
		SendRadioMessage(EVENT_RADIO_STORM_THE_FRONT);
		if (m_lastRadioSentTimestamp != sent)
			s_afkHuntRadioRound = round;
	}
}

// Rounds on a map with no objective (awp_, aim_, fy_ played in rounds): nothing makes anyone
// move, and both sides can hold till the clock runs out. After a quiet spell the bold go
// looking (sooner the bolder), and the last one alive on a side always does
void CCSBot::LsStalemateTick()
{
	LS_PROF("LsStalemateTick");
	float now = gpGlobals->time;
	if (now < m_lsStaleCheckAt)
		return;
	m_lsStaleCheckAt = now + RANDOM_FLOAT(2.0f, 4.0f);
	// (a bomb map's CTs too, once the only Ts left are people nobody's seen or heard in a while - bot_ls_afk_play;
	// their plan's setup lets them go first, LsPlans::Step)
	bool quiet = LsTeamGame() && m_iTeam == CT && LsQuietPeopleLeft(15.0f) && !LsPlanOn();
	if (!LsFight() || LsSolo() || (LsTeamGame() && !quiet) || !IsAlive() || IsAttacking() || IsHunting() || !CSGameRules() || CSGameRules()->IsFreezePeriod())
		return;
	// (only a bot standing about or holding a spot: not one following someone, on its way
	// somewhere or looking into a noise; and once a round)
	int round = LsRoundSerial();
	int mates = 0;
	LsForTeammates(this, [&](CBasePlayer *) { mates++; });
	// (once a round, or once more as the last one alive; never over a person's order)
	// (quiet Ts: again too, a hunt gives up after 30 s - dust2's T spawn is further than that from the CTs')
	bool again = (mates == 0 || quiet) && (m_lsStaleLast != round || now - m_lsStaleLastAt > 20.0f);
	if ((m_lsStaleRound == round && !again) || LsOrderActive() || FStrEq(m_lsPuppet.holdTag, "bc") || IsFollowing() || IsMovingTo()
		|| (IsNoiseHeard() && !(quiet && now - m_noiseTimestamp > 5.0f))
		|| !(IsHiding() || m_state == &m_idleState))
		return;
	float aggro = LsAggro();
	float wait = mates == 0 ? 20.0f : 35.0f + 45.0f * (1.0f - aggro) + 20.0f * LsTrait(85);
	// (quiet Ts on a bomb map: counted from the last sight or sound of them, and sooner - the clock's theirs to run
	// down, but a pub's CTs don't sit out three minutes of it: "one left, where is he")
	float waited = TheCSBots()->GetElapsedRoundTime();
	if (quiet)
	{
		wait = mates == 0 ? 15.0f : 20.0f + 30.0f * (1.0f - aggro) + 15.0f * LsTrait(85);
		waited = LsQuietFor();
	}
	if (waited < wait || GetTimeSinceLastSawEnemy() < 12.0f || GetTimeSinceAttacked() < 8.0f)
		return;
	// (the most patient never do, unless they're the last, or it's been two minutes - or, quiet Ts, the clock's short)
	if (mates > 0 && aggro < 0.3f && LsTrait(86) < 0.6f
		&& (quiet ? LsTimeLeft() > 75.0f + 30.0f * LsTrait(87) : TheCSBots()->GetElapsedRoundTime() < 120.0f + 60.0f * LsTrait(87)))
		return;
	m_lsStaleRound = round;
	if (mates == 0 || quiet)
	{
		m_lsStaleLast = round;
		m_lsStaleLastAt = now;
	}
	if (m_lsPuppet.any)
		LsPuppetRelease();
	// (quiet Ts: their spawn first - where one who never moved is standing; hunts from wherever it was went to and
	// fro between mid and its own site on inferno and gave up after 30 s each, four minutes without finding him.
	// There and nobody: hunting about)
	const Vector *spawn = quiet ? LsEnemySpawn(m_iTeam) : nullptr;
	if (spawn && (*spawn - pev->origin).Make2D().IsLengthGreaterThan(700.0f))
	{
		// (one of their spawn spots, at random: on the floor, where someone would stand)
		Vector to = *spawn;
		CBaseEntity *pSpot = nullptr;
		int spots = 0;
		while ((pSpot = UTIL_FindEntityByClassname(pSpot, "info_player_deathmatch")) != nullptr)
			if (RANDOM_LONG(0, spots++) == 0)
				to = pSpot->pev->origin;
		SetTask(SEEK_AND_DESTROY);
		MoveTo(&to, FASTEST_ROUTE);
		Hurry(RANDOM_FLOAT(6.0f, 12.0f));
		LsWhy("quiet Ts: to their spawn");
		return;
	}
	Hunt();
	Hurry(RANDOM_FLOAT(6.0f, 12.0f));
	LsWhy("stalemate");
}

// The bomb site with the fewest living teammates within 1500 units (ties at random)
const CCSBotManager::Zone *CCSBot::LsQuietZone()
{
	const CCSBotManager::Zone *best = nullptr;
	float bestScore = 1e9f;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		const CCSBotManager::Zone *zone = TheCSBots()->GetZone(z);
		// (the site the Ts have been hitting, for the ones who read it: one or two more there)
		float score = RANDOM_FLOAT(0.0f, 0.5f) - LsCtSiteRead(this, z);
		// (where they are, or for a bot on its way, where it's going: at spawn they're all far
		// from both sites)
		// (by the site each is closest to: on nuke the two are stacked, a radius would count both)
		LsForTeammates(this, [&](CBasePlayer *pPlayer) {
			Vector at = pPlayer->pev->origin;
			if (pPlayer->IsBot() && static_cast<CCSBot *>(pPlayer)->HasPath())
				at = static_cast<CCSBot *>(pPlayer)->GetPathEndpoint();
			if (LsSiteDist(at, zone->m_center) < 1500.0f && LsNearZone(at) == zone)
				score += 1.0f;
		});
		if (score < bestScore)
		{
			bestScore = score;
			best = zone;
		}
	}
	return best ? best : TheCSBots()->GetRandomZone();
}

// At a bomb site with the bomb. Stock bots plant on the first step in, in the open at the
// entrance; people walk in to a spot with some cover first (a corner, behind a box, the far
// side). It plants straight away when shot at lately, with an enemy in sight, with the clock
// short, as a newer player, or once at its spot (or after 6 s of trying)
bool CCSBot::LsPlantHere()
{
	if (!LsFight())
		return true;
	float now = gpGlobals->time;
	int round = LsRoundSerial();
	if (GetTimeSinceAttacked() < 3.0f || now - m_lsShotAtAt < 3.0f || IsEnemyVisible() || LsTimeLeft() < 18.0f || LsSkill() < 0.25f)
		return true;
	if (m_lsPlantRound == round)
		return (m_lsPlantSpot - pev->origin).Make2D().IsLengthLessThan(70.0f) || now > m_lsPlantBy || !IsMovingTo();
	m_lsPlantRound = round;
	const CCSBotManager::Zone *zone = TheCSBots()->GetZone(&pev->origin);
	if (!zone)
		return true;
	// (already in the middle of it, or right by cover: here's fine)
	if ((pev->origin - zone->m_center).Make2D().IsLengthLessThan(320.0f))
		return true;
	// (a few spots in the site: further in from where it came in, and near a hiding spot)
	CNavArea *best = nullptr;
	float bestScore = -1e9f;
	for (int t = 0; t < 8; t++)
	{
		CNavArea *pArea = TheCSBots()->GetRandomAreaInZone(zone);
		if (!pArea || TheCSBots()->GetZone(pArea->GetCenter()) != zone)
			continue;	// (an area whose middle is outside the plant zone won't do)
		// (in toward the middle of the site, near cover; not across it to the far entrance)
		float d = float((*pArea->GetCenter() - pev->origin).Length2D());
		if (d < 140.0f || d > 500.0f)
			continue;
		float mid = float((*pArea->GetCenter() - zone->m_center).Length2D());
		float score = -mid + RANDOM_FLOAT(0.0f, 200.0f) + (pArea->GetHidingSpotList()->empty() ? 0.0f : 300.0f);
		// (a plant seen from fewer places is harder to retake and to defuse: the map knowledge
		// says how many areas see each spot; the ones who know it pick the hidden corner)
		const LsAreaKnow *k = LsKnow(pArea);
		if (k && LsKnows(LSK_DEFUSE_MATH))
			score -= 500.0f * Q_min(1.0f, float(k->sees) / 600.0f);
		if (score > bestScore)
		{
			bestScore = score;
			best = pArea;
		}
	}
	if (!best)
		return true;
	m_lsPlantSpot = *best->GetCenter();
	m_lsPlantBy = now + 4.0f;
	MoveTo(&m_lsPlantSpot, FASTEST_ROUTE);
	SetTask(PLANT_BOMB);
	LsWhy("plant-spot");
	return false;
}

// Guarding the planted bomb. Stock gives every guard the same best hiding spot near it, and
// three of them end up crouched shoulder to shoulder. People spread round it: a spot near the
// bomb (seeing it if possible) that no teammate is at or on the way to
void CCSBot::LsHideNearBomb(const Vector &bomb)
{
	CNavArea *pBombArea = TheNavAreaGrid.GetNavArea(&bomb);
	if (!LsFight())
	{
		Hide(pBombArea);
		return;
	}
	const Vector *best = nullptr;
	float bestScore = -1e9f;
	// (the teammates and where they hide, gathered once)
	Vector mates[MAX_CLIENTS], mateSpots[MAX_CLIENTS];
	int nm = 0, ns = 0;
	LsForTeammates(this, [&](CBasePlayer *pPlayer) {
		if (nm < MAX_CLIENTS)
			mates[nm++] = pPlayer->pev->origin;
		if (pPlayer->IsBot() && static_cast<CCSBot *>(pPlayer)->IsHiding() && ns < MAX_CLIENTS)
			mateSpots[ns++] = static_cast<CCSBot *>(pPlayer)->m_hideState.GetHidingSpot();
	});
	for (auto pSpot : TheHidingSpotList)
	{
		const Vector *pos = pSpot->GetPosition();
		float d = float((*pos - bomb).Length2D());
		if (d < 150.0f || d > 1000.0f || fabs(pos->z - bomb.z) > 250.0f)
			continue;
		bool taken = false;
		for (int m = 0; m < nm && !taken; m++)
			taken = (mates[m] - *pos).IsLengthLessThan(300.0f);
		for (int m = 0; m < ns && !taken; m++)
			taken = (mateSpots[m] - *pos).IsLengthLessThan(300.0f);
		if (taken)
			continue;
		TraceResult tr;
		Vector eye = *pos + Vector(0, 0, HalfHumanHeight);
		UTIL_TraceLine(eye, bomb + Vector(0, 0, 8.0f), ignore_monsters, ENT(pev), &tr);
		float score = RANDOM_FLOAT(0.0f, 250.0f) - 0.4f * float(fabs(d - 500.0f)) + (tr.flFraction >= 1.0f ? 400.0f : 0.0f);
		// (a crossfire: from a different side of the bomb than the teammates guarding it, so a
		// defuser can't face them all; the better ones set it up)
		if (LsSkill() > 0.35f)
		{
			Vector dir = *pos - bomb;
			dir.z = 0.0f;
			float len = float(dir.Length2D());
			LsForTeammates(this, [&](CBasePlayer *pPlayer) {
				Vector theirs = pPlayer->pev->origin - bomb;
				theirs.z = 0.0f;
				float tl = float(theirs.Length2D());
				if (len > 1.0f && tl > 1.0f && tl < 1200.0f && float(DotProduct(dir, theirs)) / (len * tl) > 0.64f)
					score -= 350.0f;
			});
		}
		if (score > bestScore)
		{
			bestScore = score;
			best = pos;
		}
	}
	if (!best)
	{
		Hide(pBombArea);
		return;
	}
	Hide(best);
	LsWhy("guard-spread");
}

const CCSBotManager::Zone *CCSBot::LsPlantOrder() const
{
	return m_lsPlantOrderRound == LsRoundSerial() ? m_lsPlantOrderZone : nullptr;
}

// A hostage being led away (heard): the CTs take it to the nearest rescue zone, so that's the
// one to cover. The better players wait partway along the way back - a third of the way from
// the zone toward the hostage - to catch them on the way; the rest guard the zone. One already
// close to the hostage leaves it to the noise (it goes after them)
bool CCSBot::LsCutOffRescue(const Vector &hostage)
{
	if ((hostage - pev->origin).IsLengthLessThan(700.0f))
		return false;
	const CCSBotManager::Zone *best = nullptr;
	float bestD = 1e9f;
	for (int i = 0; i < TheCSBots()->GetZoneCount(); i++)
	{
		const CCSBotManager::Zone *zone = TheCSBots()->GetZone(i);
		float d = float((zone->m_center - hostage).Length2D());
		if (d < bestD)
		{
			bestD = d;
			best = zone;
		}
	}
	if (!best)
		return false;
	CNavArea *spot = nullptr;
	if (LsSkill() > 0.4f && bestD > 600.0f)
	{
		Vector partway = best->m_center + (hostage - best->m_center) * 0.33f;
		spot = TheNavAreaGrid.GetNearestNavArea(&partway);
	}
	if (!spot)
		spot = TheCSBots()->GetRandomAreaInZone(best);
	if (!spot)
		return false;
	Hide(spot, RANDOM_FLOAT(20.0f, 35.0f), 500.0f);
	LsWhy("cut off the rescue");
	return true;
}

// The ways in to a retake taken this round (from which side of the bomb), so the next CT takes
// another: an entry straight in, the rest from round the other sides - a crossfire on the Ts
// holding it, not a queue through one door. Not the one going to defuse; the better players
static int s_retakeRound = -1;
static Vector2D s_retakeDirs[8];
static int s_retakeCount = 0;

void CCSBot::LsRetakeApproach()
{
	int round = LsRoundSerial();
	// (on its way to defuse counts too - a lone CT that chose not to wait gets that task the
	// same moment; only one already defusing goes straight on)
	if (!LsFree() || IsDefusingBomb() || IsHiding() || LsSkill() < 0.35f || !LsRetakeRush())
		return;
	// (after the wait for teammates a lone CT may do first - LsTeamTick - not instead of it)
	{
		float d = float((*GetGameState()->GetBombPosition() - pev->origin).Length());
		bool mayWait = GetFriendsRemaining() > 0 && GetNearbyFriendCount() == 0 && TheCSBots()->GetBombTimeLeft() > 22.0f && d > 800.0f && d < 2200.0f;
		if (mayWait && m_lsRetakeRound != round)
			return;
	}
	m_lsRetakeWayRound = round;
	if (s_retakeRound != round)
	{
		s_retakeRound = round;
		s_retakeCount = 0;
	}
	Vector bomb = *GetGameState()->GetBombPosition();
	Vector2D mine = (pev->origin - bomb).Make2D();
	if (mine.IsLengthLessThan(700.0f))
		return;		// (close already: in it goes)
	mine.NormalizeInPlace();
	// (the first comes straight from where it is)
	if (s_retakeCount == 0)
	{
		s_retakeDirs[s_retakeCount++] = mine;
		return;
	}
	// a side at least 70 degrees off every way already taken, the nearest to its own
	Vector best;
	float bestScore = -1e9f;
	bool found = false;
	for (int k = 0; k < 12; k++)
	{
		float yaw = float(k) * 30.0f;
		Vector2D dir(BotCOS(yaw), BotSIN(yaw));
		bool clash = false;
		for (int i = 0; i < s_retakeCount && !clash; i++)
			clash = float(DotProduct(dir, s_retakeDirs[i])) > 0.34f;
		if (clash)
			continue;
		Vector spot = bomb + Vector(dir.x, dir.y, 0.0f) * 550.0f;
		CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&spot);
		if (!area || !LsHeadroom(area) || (*area->GetCenter() - spot).Make2D().IsLengthGreaterThan(250.0f))
			continue;
		float score = float(DotProduct(dir, mine));
		if (score > bestScore)
		{
			bestScore = score;
			best = *area->GetCenter();
			found = true;
			if (s_retakeCount < 8)
				s_retakeDirs[s_retakeCount] = dir;
		}
	}
	if (!found)
		return;
	if (s_retakeCount < 8)
		s_retakeCount++;
	MoveTo(&best, SAFEST_ROUTE);
	Hurry(4.0f);
	LsWhy("retake: another way in");
}
