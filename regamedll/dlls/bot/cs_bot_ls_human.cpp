/*
*
*   Loner-Strike: small polish from real 1.6 demos (bot_ls_human). The yardstick (18,348 real rounds,
*   tactics-research/DEMOS-ANALYSIS.md and YARDSTICK.md) measured people and these bots the same way; each switch
*   moves one number the bots had off toward what people did, and is its own bit, all 0 = as before.
*
*   Skill: the demos are 2008 league players. The skill-heavy parts scale with the bot's skill (LsHumanPro: none up
*   to 70, all of it at 95+): aim (128), crisp stops (64), grenade volume (2), trade certainty (16), the AWP
*   quick-switch (32), the pause between bursts (1). The texture - calm turns (8), standing holds (4), the knife on
*   the run and the Q flick (32) - is everyone's, each bot its own by its name.
*
*   bot_ls_human_side 0  tests only: 1 the switches for the Ts only, 2 the CTs only (an A/B of one side against the other)
*   bot_ls_human_sidebits 0  tests only: the switches bot_ls_human_side applies to (0 all; the others stay on for both)
*
*   bot_ls_human  3071  sum of switches (default 3071: every switch; 0 = the bots as before). The very top (LsHumanTop: skill 85-95+) also gets a quicker duel (1, 64, 128) and surer
*   trades (16) - the 2008 pros killed 0.6 s from the first shot and traded 23% of deaths, the stock-shaped bots
*   1.5-2 s and 8-9%; it closes part of that gap at the top only, so a lower Career division plays as before.
*   Classic competitive play only (LsHumanMode: classic / match modes and Career); every other mode plays as before:
*     1  bursts: a rifle at mid and long range fires short bursts (3-5 shots mid, 2-3 far, a tap or two very far),
*        each bot its own length, with a short stop between, the way people shoot - the stock aim tapped one
*        bullet and waited 0.15-0.7 s every shot past 400 units: 44% of the gaps between a killer's shots were
*        over a quarter second (people: 7-10%), a kill took 1.5-2.2 s from the first shot (people: 0.6 s) and
*        nine victims in ten fired back (people: two in three)
*     2  grenades: they get thrown - the flash round a corner and the HE at enemies heard go out more often, the
*        gun stays up less often when someone's close (that's when people throw), CTs buy a smoke and put it on a
*        rush heard coming (two or more within 700 units of the noise, 450-1500 off), and at contact (heard 450-1400
*        off in the last 5 s, or seen 1.5-8 s ago) a T's smoke to cross or a flash onto them. People threw ~3 flashes,
*        ~1.8 HEs and ~1 smoke per side per round; these bots a fifth of that, and died with the rest
*     4  posture: most bots hold their spot standing (a quarter, more of the campers and snipers, sit crouched), and
*        nobody crouch-walks the last 200 units to it - people were crouched 3-8% of the time with no enemy near,
*        the bots 25%
*     8  calm view: at ease, a slower, longer hand stroke (top speed x0.35-0.5, stroke x1.8; calm turn rate p90 at
*        10 Hz: people 55-85 deg/s, bots ~180)
*    16  trades: a teammate down within 600 units gets traded more - careful bots go too, campers and AWPers half the
*        time, a likelier peek, and a swing spot looked for a little further out (people traded 22% of deaths within
*        5 s, these bots 7-8%; most trade chances ended "hold (style)" or "no spot")
*    32  habits with the guns, each bot its own (from its name): most run with the knife out when nothing's going on
*        (people: half their calm time on the knife, two thirds of calm running; bots 13% / 17%), gun back on any
*        noise, sighting, danger, near the end of the way or stopping; most flick to the last weapon and back now and
*        then while it's quiet (the Q habit: people ~7 a calm minute, bots 0.2), a third never; most quick-switch
*        after an AWP shot (people 65%, bots 7%)
*    64  stopping to shoot: more bots stop dead for a rifle shot (counter-strafe) and fewer walk and shoot, from 250
*        units out instead of 350-500 (rifle shots fired standing: people 71-76%, bots 53-58%; on the walk 15-18% vs
*        34-36%; sharp stops a minute: people 4-5, bots 2)
*   128  aim: the aim error box two thirds the size (kills took people 0.6 s / 5 shots from the first shot, these bots
*        1.5-2 s / 7-10 even with bursts; head hits 7-11% of hits). Watch the headshot guard (yardguard.py)
*   256  economy: a bot that can't afford the team's buy forces only from $1900-2500 (by skill; was $1500), and a force
*        is a cheap rifle or a Deagle and armour, not an SMG, for most (CT forces: people 13-17% of rounds, bots
*        29-46%; SMG kills 1% vs 4-10%). Team saves and save/force calls stay the doctrine's (bot_ls_doctrine).
*        Scaled by LsHumanEcon: skill (35 -> 95) and the person - disciplined saving at the top, pub forcing lower
*        down, and the aggressive, rushers and tilty force more at any level ($1500-2500, no-SMG 15-90%)
*   512  noticing a peek: a new enemy out of the quiet may take a moment to be noticed (LsHumanUnnoticed) - more when
*        looking elsewhere, on the move, mid-reload, far off or with nothing going on; less holding that angle, with
*        info, or hit by them; the top tier about half as often as a pub player, and each bot its own alertness
*        (people fired back in 67% of kills, the cup's 77%, these bots 85-90%; with it 82-84%: the rest is the
*        bots' long duels, not noticing). Hit or shot at from out of view: the clock to find the shooter starts at the
*        first bullet (LsHumanBlindHit)
*  1024  hearing, nothing that's silent: a footstep is heard only when the game played a step sound for that player
*        in the last 0.45 s (bot_ls_human_hwin; LsStepSound, from PM_PlayStepSound). Walking (shift), crouching and slow ladders were
*        already silent to the bots (the stock "running" signal needs 150+ u/s); what this takes away is the rest of
*        the stock signal's cheats: "steps" while in the air (running off a ledge, a jump), with mp_footsteps 0, or
*        with steps a plugin muted. The "running at it" guesses (a CT counting a rush on him, a T picking a grenade
*        target, Tactics reading a site hit) use the same played steps. Shots, reloads, zooms, doors, glass, the
*        defuse and the plant are heard as before
*  2048  hearing, what a person hears that the stock signal missed: a step the game played with no stock footstep
*        for it - a jump with speed in it, a landing from a drop, a ladder climbed at speed, running in the 4 s after
*        firing (the stock signal skipped those) - goes to the bots too, as far as it's loud (a ladder ~920 units,
*        a jump or a hard landing ~1260, a usual step 1100 like the stock one)
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_human = { "bot_ls_human", "3071", FCVAR_SERVER, 3071.0f, nullptr };
cvar_t cv_bot_ls_human_side = { "bot_ls_human_side", "0", FCVAR_SERVER, 0.0f, nullptr };	// tests: 0 both, 1 Ts only, 2 CTs only
cvar_t cv_bot_ls_human_sidebits = { "bot_ls_human_sidebits", "0", FCVAR_SERVER, 0.0f, nullptr };	// tests: the bits bot_ls_human_side applies to (0 all; the rest on both sides)
cvar_t cv_bot_ls_human_hwin = { "bot_ls_human_hwin", "0.45", FCVAR_SERVER, 0.45f, nullptr };	// 1024: how long after a played step the stock footsteps still count (s; 0.8 swung dust2 to T +15 at 120 rounds)
cvar_t cv_bot_ls_human_htest = { "bot_ls_human_htest", "0", FCVAR_SERVER, 0.0f, nullptr };	// tests: 1 the 1024 "running" guesses as before (velocity), 2 the 1024 footstep gate off
cvar_t cv_bot_ls_human_log = { "bot_ls_human_log", "0", FCVAR_SERVER, 0.0f, nullptr };	// tests: 1 logs each peek-noticing roll (LSN lines in the server log), 2 also step counts (LS_STEPS)

void LsHumanRegister()
{
	CVAR_REGISTER(&cv_bot_ls_human);
	CVAR_REGISTER(&cv_bot_ls_human_side);
	CVAR_REGISTER(&cv_bot_ls_human_sidebits);
	CVAR_REGISTER(&cv_bot_ls_human_log);
	CVAR_REGISTER(&cv_bot_ls_human_htest);
	CVAR_REGISTER(&cv_bot_ls_human_hwin);
}

// The demo habits are for competitive play: classic rounds (bomb or hostages, a de_/cs_/as_/es_ map, teams, the usual
// guns) - Quick play's classic and match modes and Career. Off in every other mode the brain can tell: Zombie Escape /
// Plague, deathrun, Hide and Seek, surf / kz (bot_ls_fight 0), race / Death Race and rides, soccer, the Fun mode, jail
// maps, deathmatch-type modes (bot_deathmatch: CSDM, Gun Game, BR, Last Stand, race, Jailbreak), free-for-all, a
// scripted ls_mode (Base Builder, knife arena, a ring or peace), the one-gun modes (gm_weapons: knife, pistols, Deagle,
// AWP, scout, grenades) and paintball (gm_nobomb). A knife out on a calm run or a slow calm turn costs a life where
// survival is about reacting at once (ZE: 2.0 humans out a round against 4.4 with the habits on, ze_jurassicpark4)
static float LsCvarNum(const char *name)
{
	cvar_t *cv = CVAR_GET_POINTER(name);
	return cv ? cv->value : 0.0f;
}

bool LsHumanMode()
{
	static float s_at = -1.0f;
	static bool s_on = false;
	if (gpGlobals->time == s_at)
		return s_on;
	s_at = gpGlobals->time;
	s_on = false;
	if (!LsFight() || !TheCSBots())
		return false;
	int scen = TheCSBots()->GetScenario();
	if (scen != CCSBotManager::SCENARIO_DEFUSE_BOMB && scen != CCSBotManager::SCENARIO_RESCUE_HOSTAGES)
		return false;
	int kind = LsModeKind();
	if (kind != LSK_CLASSIC_STOCK && kind != LSK_CLASSIC_CUSTOM)
		return false;
	if (LsSolo() || LsModeActs() || LsHnsOn() || LsRaceOn() || LsRideOn() || LsSjOn() || LsDrOn() || LsZpOn() || LsZeOn()
		|| (CSGameRules() && CSGameRules()->IsFreeForAll()))
		return false;
	if (LsCvarNum("bot_deathmatch") > 0.0f || LsCvarNum("gm_weapons") > 0.0f || LsCvarNum("gm_nobomb") > 0.0f
		|| LsCvarNum("bot_ls_surf") > 0.0f || LsCvarNum("bot_ls_deathrun") > 0.0f)
		return false;
	s_on = true;
	return true;
}

bool CCSBot::LsHuman(int bit) const
{
	if (!(int(cv_bot_ls_human.value) & bit) || !LsFight() || !LsHumanMode())
		return false;
	int side = int(cv_bot_ls_human_side.value);
	int sided = int(cv_bot_ls_human_sidebits.value);
	if (sided && !(sided & bit))
		return true;
	return side == 0 || (side == 1 && m_iTeam == TERRORIST) || (side == 2 && m_iTeam == CT);
}

// The pro end of the curve: the demos' numbers are 2008 league players, so the skill-heavy parts (aim, duel speed,
// grenade volume, trades, crisp stops, the AWP quick-switch) scale with skill - none up to 70 (pub and lower Career
// divisions keep their weaker aim and slower duels), all of it at 95 and over (the top divisions). The texture
// (calm turns, standing holds, gun habits) is everyone's, each bot its own
float CCSBot::LsHumanPro() const
{
	return Q_max(0.0f, Q_min(1.0f, (LsSkill() - 0.7f) / 0.25f));
}

// The very top only (0 up to skill 85, 1 at 95 and over): the duel speed and the sure trade. The pros' 0.6 s from the
// first shot to the kill and their 23% trades are out of reach for a bot a person still has to be able to beat, so this
// closes part of that gap for the top divisions and the top Quick play styles and leaves every lower level as it was
float CCSBot::LsHumanTop() const
{
	return Q_max(0.0f, Q_min(1.0f, (LsSkill() - 0.85f) / 0.1f));
}

// ---- 1024: hearing -------------------------------------------------------------------------------------------------

// The step sounds the game played, per player: when and how loud (0 none yet). Noted from inside the movement code
// (PM_PlayStepSound); the stock footstep (the running animation, CBasePlayer::SetAnimation) noted too, by time
static float s_lsStepAt[MAX_CLIENTS + 1];
static float s_lsStepVol[MAX_CLIENTS + 1];
static float s_lsStockAt[MAX_CLIENTS + 1];
static float s_lsStepPending[MAX_CLIENTS + 1];
static float s_lsStepDispatchVol = 0.0f;	// > 0 while a played step (2048) goes out to the bots
static int s_lsStepCount[3][MAX_CLIENTS + 1];	// tests (bot_ls_human_log 2): played steps / stock footsteps per player
static float s_lsStepLogAt = 0.0f;

// A step sound the game plays for that player (server side, after mp_footsteps; a plugin that mutes steps stops it
// before it gets here). fvol: the game's volume (0.5 a usual step, x0.35 ducked, 0.35 a ladder, 1 a jump, 0.85-1 a
// landing from a drop)
void LsStepSound(int index, float fvol)
{
	if (index < 1 || index > gpGlobals->maxClients || index > MAX_CLIENTS || fvol <= 0.0f)
		return;
	CBasePlayer *pPlayer = UTIL_PlayerByIndex(index);
	if (!pPlayer || !pPlayer->IsAlive())
		return;
	s_lsStepAt[index] = gpGlobals->time;
	s_lsStepVol[index] = fvol;
	s_lsStepCount[0][index]++;
	if (int(cv_bot_ls_human.value) & LSH_HEARMORE)
		s_lsStepPending[index] = Q_max(s_lsStepPending[index], fvol);
}

// The stock footstep went out for that player (CCSBotManager::OnEvent)
void LsStockStep(CBaseEntity *pEntity)
{
	int i = pEntity ? pEntity->entindex() : 0;
	if (i >= 1 && i <= MAX_CLIENTS && LsStepDispatchVolume() <= 0.0f)
	{
		s_lsStockAt[i] = gpGlobals->time;
		s_lsStepCount[1][i]++;
		if (!pEntity->IsPlayer() || !LsStepHeard(static_cast<CBasePlayer *>(pEntity), Q_max(0.3f, Q_min(2.0f, cv_bot_ls_human_hwin.value))))
			s_lsStepCount[2][i]++;
	}
}

// Each frame (CCSBotManager::StartFrame), bot_ls_human 2048: the steps played since that had no stock footstep with
// them (a jump, a landing, a ladder, running just after firing), to every bot
void LsStepDispatch()
{
	float now = gpGlobals->time;
	// (tests: every 10 s, how many steps the game played and stock footsteps went out, per player)
	if (cv_bot_ls_human_log.value >= 2.0f && (now - s_lsStepLogAt > 10.0f || now < s_lsStepLogAt))
	{
		s_lsStepLogAt = now;
		for (int i = 1; i <= gpGlobals->maxClients && i <= MAX_CLIENTS; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && (s_lsStepCount[0][i] || s_lsStepCount[1][i]))
				UTIL_LogPrintf("LS_STEPS \"%s\" bot %d team %d played %d stock %d silent %d\n", STRING(p->pev->netname), p->IsBot() ? 1 : 0, p->m_iTeam, s_lsStepCount[0][i], s_lsStepCount[1][i], s_lsStepCount[2][i]);
			s_lsStepCount[0][i] = s_lsStepCount[1][i] = s_lsStepCount[2][i] = 0;
		}
	}
	for (int i = 1; i <= gpGlobals->maxClients && i <= MAX_CLIENTS; i++)
	{
		float vol = s_lsStepPending[i];
		if (vol <= 0.0f)
			continue;
		s_lsStepPending[i] = 0.0f;
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!TheBots || !pPlayer || !pPlayer->IsAlive())
			continue;
		// (the stock one is going out for it already: heard that way, at its own pace)
		if (s_lsStockAt[i] <= now && now - s_lsStockAt[i] < 0.15f)
			continue;
		s_lsStepDispatchVol = vol;
		TheBots->OnEvent(EVENT_PLAYER_FOOTSTEP, pPlayer);
		s_lsStepDispatchVol = 0.0f;
	}
}

// The volume of the step going out right now (0: a stock footstep, from the running animation)
float LsStepDispatchVolume()
{
	return s_lsStepDispatchVol;
}

// How far a step of that volume carries, against the stock 1100 for every footstep: a usual step (0.5) the same, a
// ladder (0.35) ~920, a ducked step ~650, a jump or a hard landing ~1260 (the game's sounds fade out by ~1250)
float LsStepRange(float fvol)
{
	return Q_max(0.55f, Q_min(1.15f, float(sqrt(fvol / 0.5f))));
}

// Did a person nearby hear that player's step lately - the game played one in the last secs
bool LsStepHeard(CBasePlayer *pPlayer, float secs)
{
	int i = pPlayer ? pPlayer->entindex() : 0;
	if (i < 1 || i > MAX_CLIENTS)
		return false;
	float at = s_lsStepAt[i], now = gpGlobals->time;
	return s_lsStepVol[i] > 0.0f && at <= now && now - at < secs;
}

// bot_ls_human 1024 for the team-wide reads (no one bot's side): the switch and the mode
bool LsHearingFair()
{
	return (int(cv_bot_ls_human.value) & LSH_HEARING) && !(int(cv_bot_ls_human_htest.value) & 1) && LsFight() && LsHumanMode();
}

// bot_ls_human 1024 for this bot's "running at it" guesses (tests: bot_ls_human_htest 1 keeps them on velocity)
bool CCSBot::LsHearsGuess() const
{
	return LsHuman(LSH_HEARING) && !(int(cv_bot_ls_human_htest.value) & 1);
}

// Does this bot take that footstep: with 1024 a stock one only when the game played a step for them just now, with
// 2048 the played ones the stock signal missed (LsStepDispatch); without either, the stock ones as before
bool CCSBot::LsHearsStep(CBaseEntity *pEntity) const
{
	if (LsStepDispatchVolume() > 0.0f)
		return LsHuman(LSH_HEARMORE);
	if (!LsHuman(LSH_HEARING) || (int(cv_bot_ls_human_htest.value) & 2))
		return true;
	CBasePlayer *pPlayer = (pEntity && pEntity->IsPlayer()) ? static_cast<CBasePlayer *>(pEntity) : nullptr;
	return pPlayer && LsStepHeard(pPlayer, Q_max(0.3f, Q_min(2.0f, cv_bot_ls_human_hwin.value)));
}

// ---- 1: bursts ---------------------------------------------------------------------------------------------------

// The wait after the shot just fired with a rifle past spraying range: 0 while the burst goes on, then a short stop.
// Lengths by range and by the bot's own habit (some tap more, some hold longer); a new burst after any stop longer
// than a moment (a new enemy, a peek)
float CCSBot::LsHumanBurstDelay(float range)
{
	float now = gpGlobals->time;
	if (now - m_lsBurstShotAt > 0.6f)
		m_lsBurstLeft = 0;
	m_lsBurstShotAt = now;

	if (m_lsBurstLeft > 0)
	{
		// (the last one of the burst: the stop after it)
		return --m_lsBurstLeft > 0 ? 0.0f : m_lsBurstPause;
	}

	// a new burst: this shot is its first
	float habit = LsTrait(701);		// 0 taps .. 1 holds it down
	int lo, hi;
	float plo, phi;
	if (range < 800.0f)
	{
		lo = 3; hi = 5; plo = 0.18f; phi = 0.32f;
	}
	else if (range < 1300.0f)
	{
		lo = 2; hi = 3; plo = 0.22f; phi = 0.4f;
	}
	else
	{
		lo = 1; hi = 2; plo = 0.28f; phi = 0.5f;
	}
	// (the stop between bursts: longer for a weaker player - it takes a moment more to settle; the very top a bit shorter)
	float slow = (1.3f - 0.3f * LsHumanPro()) * (1.0f - 0.2f * LsHumanTop());
	plo *= slow; phi *= slow;
	int n = RANDOM_LONG(lo, hi) + (habit > 0.8f ? 1 : 0) - (habit < 0.2f ? 1 : 0);
	if (n <= 1)
	{
		m_lsBurstLeft = 0;
		return RANDOM_FLOAT(plo, phi);
	}
	m_lsBurstLeft = n - 1;
	m_lsBurstPause = RANDOM_FLOAT(plo, phi);
	return 0.0f;
}

// ---- 4: posture ----------------------------------------------------------------------------------------------------

// The bots that sit crouched at their spot: about a quarter, more of the campers and snipers (people: 8-17% of their
// time crouched near enemies and 3-8% far off; the stock bots crouched at every spot they held and on the last
// 200 units walking to it: 25% far off)
bool CCSBot::LsHumanCrouchHolder()
{
	float t = LsTrait(702);
	int style = LsStyle();
	if (style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER)
		t -= 0.2f;
	return t < 0.25f;
}

// ---- 32: habits with the guns --------------------------------------------------------------------------------------

static const char *LsqSlotItem(CCSBot *me, int slot)
{
	int idx = slot == 1 ? PRIMARY_WEAPON_SLOT : slot == 2 ? PISTOL_SLOT : KNIFE_SLOT;
	CBasePlayerItem *it = me->m_rgpPlayerItems[idx];
	return it ? STRING(it->pev->classname) : nullptr;
}

static int LsqSlotOf(CBasePlayerItem *it)
{
	if (!it) return 0;
	switch (it->iItemSlot())
	{
	case PRIMARY_WEAPON_SLOT: return 1;
	case PISTOL_SLOT: return 2;
	case KNIFE_SLOT: return 3;
	}
	return 0;
}

void CCSBot::LsHumanQuirks()
{
	if (!LsHuman(LSH_QUIRKS) || !IsAlive() || !TheCSBots() || !CSGameRules())
		return;
	float now = gpGlobals->time;
	// (bomb and hostage games only: other modes have their own weapon rules)
	int scen = TheCSBots()->GetScenario();
	if (scen != CCSBotManager::SCENARIO_DEFUSE_BOMB && scen != CCSBotManager::SCENARIO_RESCUE_HOSTAGES)
		return;

	// a flick under way: back to where it came from
	if (m_lsqBackAt > 0.0f)
	{
		if (now >= m_lsqBackAt)
		{
			const char *back = LsqSlotItem(this, m_lsqBackTo);
			if (back && !IsUsingGrenade())
				SelectItem(back);
			m_lsqBackAt = 0.0f;
		}
		return;
	}

	bool busy = IsAttacking() || IsUsingGrenade() || m_lsNadePhase != 0 || m_isWaitingToTossGrenade || IsDefusingBomb()
		|| GetTask() == PLANT_BOMB || IsUsingLadder() || LsOrderActive() || LsStuntLockItem() || IsReloading() || IsBlind();
	int slot = LsqSlotOf(m_pActiveItem);

	// the AWP quick-switch: a moment after the shot, to the knife (or pistol) and back - most AWPers' hands do it
	if (m_lsqAwpAt > 0.0f)
	{
		if (now - m_lsqAwpAt > 1.0f || !IsUsingAWP())
			m_lsqAwpAt = 0.0f;
		else if (now - m_lsqAwpAt > 0.08f + 0.1f * LsTrait(708))
		{
			m_lsqAwpAt = 0.0f;
			if (LsTrait(707) < 0.25f + 0.5f * LsHumanPro() && !IsUsingGrenade())
			{
				const char *to = LsqSlotItem(this, LsTrait(709) < 0.75f ? 3 : 2);
				if (to)
				{
					SelectItem(to);
					m_lsqBackTo = 1;
					m_lsqBackAt = now + RANDOM_FLOAT(0.12f, 0.3f);
				}
			}
			return;
		}
	}

	// (quiet = nobody seen for 6 s, not shot at, no fresh noise within 1200, no danger here; it has to hold 2 s
	// before a habit starts - the brain's own calm flickers with every far-off noise, and the knife went in and out
	// like a Q flick every second)
	bool quiet = !busy && GetTimeSinceLastSawEnemy() > 6.0f && GetTimeSinceAttacked() > 4.0f && !TheCSBots()->IsBombPlanted() && !IsBlind();
	if (quiet && GetLastKnownArea() && LsOwnMemory() && LsGetDanger(GetLastKnownArea()) > 0.1f)
		quiet = false;
	if (quiet && IsNoiseHeard() && now - m_noiseTimestamp < 3.0f && (m_noisePosition - pev->origin).IsLengthLessThan(1200.0f))
		quiet = false;
	if (!quiet)
		m_lsqQuietSince = 0.0f;
	else if (m_lsqQuietSince <= 0.0f)
		m_lsqQuietSince = now;
	bool calm = quiet && now - m_lsqQuietSince > 2.0f;

	// the knife on the run
	float speed = float(pev->velocity.Length2D());
	bool far = HasPath() && (GetPathEndpoint() - pev->origin).IsLengthGreaterThan(450.0f);
	if (m_lsqKnife)
	{
		if (speed < 60.0f) { if (m_lsqSlowSince <= 0.0f) m_lsqSlowSince = now; }
		else m_lsqSlowSince = 0.0f;
		bool stop = !quiet || !IsUsingKnife() || (HasPath() && !far) || (m_lsqSlowSince > 0.0f && now - m_lsqSlowSince > 0.8f);
		if (stop)
		{
			m_lsqKnife = false;
			m_lsqSlowSince = 0.0f;
			m_lsqKnifeNext = now + RANDOM_FLOAT(6.0f, 12.0f);
			if (IsUsingKnife() && !busy)
				EquipBestWeapon(MUST_EQUIP);
		}
	}
	else if (calm && far && now >= m_lsqKnifeNext && speed > 150.0f && slot == 1 && LsTrait(704) < 0.75f && (pev->flags & FL_ONGROUND))
	{
		const char *knife = LsqSlotItem(this, 3);
		if (knife)
		{
			SelectItem(knife);
			m_lsqKnife = true;
			m_lsqSlowSince = 0.0f;
			return;
		}
	}

	// the Q flick: to the last weapon and back, now and then while it's quiet (a third never do it)
	float t = LsTrait(705);
	if (t < 0.3f || !calm || !slot)
		return;
	float perMin = 2.0f + 14.0f * (t - 0.3f) / 0.7f;
	if (m_lsqNextQ <= 0.0f)
		m_lsqNextQ = now + RANDOM_FLOAT(0.3f, 2.0f) * 60.0f / perMin;
	if (now < m_lsqNextQ)
		return;
	m_lsqNextQ = now + RANDOM_FLOAT(0.3f, 1.7f) * 60.0f / perMin;
	int other = slot == 1 ? (LsTrait(706) < 0.7f ? 3 : 2) : slot == 3 ? (m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] ? 1 : 2) : (m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] ? 1 : 3);
	const char *to = LsqSlotItem(this, other);
	if (!to)
		return;
	SelectItem(to);
	m_lsqBackTo = slot;
	m_lsqBackAt = now + RANDOM_FLOAT(0.12f, 0.4f);
}

// ---- 256: money discipline ----------------------------------------------------------------------------------------

// How disciplined this bot's money is: 0 forces whenever it can, like a pub; 1 saves with the team and forces only with
// the money for it, like the 2008 pros. Skill sets most of it (from 35 to 95; wider than LsHumanPro, so pub levels still
// differ), the person the rest: the aggressive, the rushers and the tilty force more at any level, the careful, the
// campers and the AWPers save more; at the top the person shows half as much
float CCSBot::LsHumanEcon()
{
	float sk = Q_max(0.0f, Q_min(1.0f, (LsSkill() - 0.35f) / 0.6f));
	float lean = 0.15f * (LsTrait(821) - 0.5f);
	float aggro = LsAggro();
	if (aggro > 0.55f)
		lean -= 0.35f * Q_min(1.0f, (aggro - 0.55f) / 0.4f);
	else if (aggro < 0.35f)
		lean += 0.1f;
	switch (LsStyle())
	{
	case LS_STYLE_RUSHER: case LS_STYLE_WEIRDGUN: case LS_STYLE_KNIFER: lean -= 0.15f; break;
	case LS_STYLE_CAREFUL: case LS_STYLE_CAMPER: case LS_STYLE_AWPER: case LS_STYLE_OBJECTIVE: lean += 0.1f; break;
	default: break;
	}
	if (LsTemper() == 2)
		lean -= 0.1f;
	else if (LsTemper() == 0)
		lean += 0.05f;
	return Q_max(0.0f, Q_min(1.0f, 0.15f + 0.85f * sk + lean * (1.0f - 0.5f * sk)));
}

// ---- 512: noticing a peek -----------------------------------------------------------------------------------------

// Real players get caught. In the 2008 demos the victim fired back in two kills of three (the 2024 cup: three of four)
// and a kill took 0.6 s from the first shot; these bots fired back in nine of ten and the kills were 1.5-2 s duels,
// because every bot saw everyone in its view the moment they appeared (profile reaction 0.1 s for all). Now a new enemy
// - not the one it's fighting, nobody it saw in the last second - may take a moment to be noticed: until then the bot
// carries on with what it was doing (looking where it was looking, walking where it was going). Whether and how long
// comes from the situation and the player:
//   more: looking elsewhere (the further off the crosshair, the more), on the move, mid-reload, nothing going on (no
//         contact expected), far off;
//   less: holding that angle (still, the crosshair on them), with info (an enemy seen, a shot, a hit or a noise just
//         now), and hit by them (the sting turns the head: noticed soon after);
//   the player: skill (the top gets caught about half as often as a pub player, and for less long), and its own
//         alertness (by name; the careful, the campers and the AWPers sharper, the aggressive less watchful on the
//         move).
// Measured (dust2, h21): new sightings caught 27% of the time at the top, 38% at pub level; victims killed without firing
// 0.14 -> 0.18, fired back 0.86 -> 0.82 (pro), 0.90 -> 0.84 (pub). The rest of the gap to the demos' 0.67 is the long
// duels: in half of bot kills the victim was already shooting before the killer's first shot (people: about a third),
// because a bot duel takes 1.5-2.6 s - aim and duel length, not noticing (YARDSTICK.md, "Noticing a peek")
// The last noise it heard came from where this enemy is (within 45 degrees of them, or 400 units): it was expecting
// someone there. Gunfire elsewhere on the map isn't a reason to see this one sooner
bool CCSBot::LsHumanNoiseThere(CBasePlayer *threat) const
{
	if ((m_noisePosition - threat->pev->origin).IsLengthLessThan(400.0f))
		return true;
	Vector2D a = (m_noisePosition - pev->origin).Make2D();
	Vector2D b = (threat->pev->origin - pev->origin).Make2D();
	if (a.NormalizeInPlace() < 1.0f || b.NormalizeInPlace() < 1.0f)
		return false;
	return DotProduct(a, b) > 0.7071f;
}

// Hit, or bullets close by, from someone out of its view: a person flinches, turns, and has to find where it came from
// before shooting back - the clock starts at the first bullet, not once it has turned (the turn put the shooter on its
// crosshair, and the roll then saw nothing to be caught by)
void CCSBot::LsHumanBlindHit(CBasePlayer *pShooter)
{
	if (!pShooter || !LsHuman(LSH_PEEK))
		return;
	float now = gpGlobals->time;
	int who = pShooter->entindex();
	if (who != m_lsBlindBy || now - m_lsBlindAt > 1.5f)
	{
		m_lsBlindBy = who;
		m_lsBlindAt = now;
	}
}

float CCSBot::LsHumanNoticeDelay(CBasePlayer *threat)
{
	float now = gpGlobals->time;
	float sk = Q_max(0.0f, Q_min(1.0f, (LsSkill() - 0.3f) / 0.65f));	// 0 at 30, 1 at 95
	float alertBase = LsTrait(820);

	// shot at from out of view just now: finding them takes 0.55-0.9 s from the first bullet at the top, 0.75-1.3 s
	// for a pub player, a little longer for the less alert
	if (threat->entindex() == m_lsBlindBy && now - m_lsBlindAt < 1.5f)
	{
		float find = RANDOM_FLOAT(0.6f, 1.0f) * (1.4f - 0.5f * sk) * (1.15f - 0.3f * alertBase);
		float d = Q_max(0.0f, m_lsBlindAt + find - now);
		m_lsNoticeOff = 1.0f;
		m_lsNoticeAlert = alertBase;
		if (cv_bot_ls_human_log.value > 0.0f)
			ALERT(at_logged, "LSN blind \"%s\" sk %.2f find %.2f d %.2f\n", STRING(pev->netname), LsSkill(), find, d);
		return d;
	}

	// where it's looking, against where they are
	Vector2D to = (threat->pev->origin - pev->origin).Make2D();
	float range = to.NormalizeInPlace();
	Vector2D fwd(BotCOS(pev->v_angle.y), BotSIN(pev->v_angle.y));
	float dot = Q_max(-1.0f, Q_min(1.0f, float(DotProduct(to, fwd))));
	float off = float(acos(dot) * 180.0 / M_PI);
	float offN = Q_max(0.0f, Q_min(1.0f, (off - 12.0f) / 45.0f));

	float speed = float(pev->velocity.Length2D());
	bool reloading = IsActiveWeaponReloading();
	// (info: a sighting, a hit or a shot close by a little while ago - not the one just now: that's the flinch below)
	float shotAgo = now - m_lsShotAtAt;
	bool info = GetTimeSinceLastSawEnemy() < 3.0f || (GetTimeSinceAttacked() > 0.5f && GetTimeSinceAttacked() < 3.0f) || (shotAgo > 0.5f && shotAgo < 3.0f)
		|| (m_noiseTimestamp > 0.0f && now - m_noiseTimestamp < 2.5f && m_noisePriority >= PRIORITY_MEDIUM && LsHumanNoiseThere(threat));
	bool holding = off < 15.0f && speed < 40.0f;

	// (where it's looking sets most of it: an enemy coming out on its crosshair - the peeker checking that corner, the
	// holder on that angle - is seen at once; one at the edge of its view while it looks elsewhere is the one who gets
	// caught. Moving and the quiet count mostly when it's looking away: someone walking with the crosshair on the corner
	// is the peeker, not the one caught)
	float away = 0.25f + 0.75f * offN;
	float s = 0.1f + 0.6f * offN;
	if (speed > 150.0f)
		s += 0.2f * away;
	else if (speed > 80.0f)
		s += 0.1f * away;
	if (reloading)
		s += 0.25f;
	if (LsCalm())
		s += 0.3f * away;
	if (range > 1500.0f)
		s += 0.1f;
	if (info)
		s -= 0.15f;
	if (holding)
		s -= 0.3f;
	s = Q_max(0.0f, Q_min(1.0f, s));

	// its own alertness: by name, then the person
	float alert = LsTrait(820);
	switch (LsStyle())
	{
	case LS_STYLE_CAREFUL: case LS_STYLE_CAMPER: case LS_STYLE_AWPER: case LS_STYLE_LURKER: alert += 0.2f; break;
	case LS_STYLE_RUSHER: case LS_STYLE_KNIFER: case LS_STYLE_WEIRDGUN: alert -= 0.15f; break;
	default: break;
	}
	if (speed > 80.0f)
		alert -= 0.3f * Q_max(0.0f, LsAggro() - 0.5f);	// the aggressive push looking ahead
	if (LsTemper() == 2)
		alert -= 0.05f;
	alert = Q_max(0.0f, Q_min(1.0f, alert));

	float caught = Q_min(0.9f, s * (1.4f - 0.55f * sk) * (1.2f - 0.4f * alert));
	m_lsNoticeOff = offN;
	m_lsNoticeAlert = alert;
	float d = 0.03f * RANDOM_FLOAT(0.0f, 1.0f) * (1.0f - sk);
	bool isCaught = RANDOM_FLOAT(0.0f, 1.0f) < caught;
	if (isCaught)
	{
		d = Q_min(1.8f, RANDOM_FLOAT(0.45f, 0.95f) * (1.5f - 0.5f * sk) + 0.3f * offN + (reloading ? 0.1f : 0.0f));
		PrintIfWatched("Caught off guard: %.2f s to notice (off %.0f deg, speed %.0f, s %.2f, alert %.2f)\n", d, off, speed, s, alert);
	}
	if (cv_bot_ls_human_log.value > 0.0f)
		ALERT(at_logged, "LSN roll \"%s\" sk %.2f off %.0f spd %.0f rel %d calm %d info %d hold %d rng %.0f s %.2f al %.2f p %.2f caught %d d %.2f\n",
			STRING(pev->netname), LsSkill(), off, speed, int(reloading), int(LsCalm()), int(info), int(holding), range, s, alert, caught, int(isCaught), d);
	return d;
}

// Called with the enemy the reaction queue hands up: true = not noticed yet (the update carries on as if nobody were
// there). Only a new enemy out of the quiet: once a fight is on, the threat pick decides
bool CCSBot::LsHumanUnnoticed(CBasePlayer *threat)
{
	if (!threat || !LsHuman(LSH_PEEK))
		return false;
	float now = gpGlobals->time;
	if (threat == static_cast<CBasePlayer *>(m_enemy) && (IsAttacking() || GetTimeSinceLastSawEnemy() < 1.0f))
		return false;
	if (IsAttacking() && IsEnemyVisible())
		return false;
	int who = threat->entindex();
	if (who != m_lsNoticeWho || now - m_lsNoticeSeen > 1.0f)
	{
		m_lsNoticeWho = who;
		m_lsNoticeFrom = now;
		m_lsNoticeUntil = now + LsHumanNoticeDelay(threat);
	}
	m_lsNoticeSeen = now;
	// hit, or their bullets close by, since it came into view (or just before): the flinch, then finding where it came
	// from - longer from the side, for the less alert and the weaker players
	if (now < m_lsNoticeUntil)
	{
		float stingAt = 1e9f;
		float hitAt = now - GetTimeSinceAttacked();
		if (GetTimeSinceAttacked() < 5.0f && hitAt >= m_lsNoticeFrom - 0.5f)
			stingAt = hitAt;
		if (m_lsShotBy == threat && m_lsShotAtAt >= m_lsNoticeFrom - 0.5f)
			stingAt = Q_min(stingAt, m_lsShotAtAt);
		if (stingAt < 1e8f)
		{
			float sk = Q_max(0.0f, Q_min(1.0f, (LsSkill() - 0.3f) / 0.65f));
			float sting = stingAt + 0.4f + 0.5f * (1.0f - m_lsNoticeAlert) * (1.0f - 0.4f * sk) + 0.5f * m_lsNoticeOff;
			if (sting < m_lsNoticeUntil)
			{
				m_lsNoticeUntil = sting;
				if (cv_bot_ls_human_log.value > 0.0f)
					ALERT(at_logged, "LSN sting \"%s\" left %.2f\n", STRING(pev->netname), sting - now);
			}
		}
	}
	return now < m_lsNoticeUntil;
}
