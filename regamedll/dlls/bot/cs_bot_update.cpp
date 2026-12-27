/*
*
*   This program is free software; you can redistribute it and/or modify it
*   under the terms of the GNU General Public License as published by the
*   Free Software Foundation; either version 2 of the License, or (at
*   your option) any later version.
*
*   This program is distributed in the hope that it will be useful, but
*   WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
*   General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program; if not, write to the Free Software Foundation,
*   Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*
*   In addition, as a special exception, the author gives permission to
*   link the code of this program with the Half-Life Game Engine ("HL
*   Engine") and Modified Game Libraries ("MODs") developed by Valve,
*   L.L.C ("Valve").  You must obey the GNU General Public License in all
*   respects for all of the code used other than the HL Engine and MODs
*   from Valve.  If you modify this file, you may extend this exception
*   to your version of the file, but you are not obligated to do so.  If
*   you do not wish to do so, delete this exception statement from your
*   version.
*
*/

#include "precompiled.h"

// Lightweight maintenance, invoked frequently
void CCSBot::Upkeep()
{
	LS_PROF("Upkeep");
	if (TheCSBots()->IsLearningMap() || !IsAlive())
		return;

	if (m_isRapidFiring)
		TogglePrimaryAttack();

	// aiming must be smooth - update often
	// (Loner-Strike: or a quick turn to someone heard running at it mid-fight)
	if (LsStuntAimTick())
		;	// (Loner-Strike: an exact aim a person's order holds - aimat, shootmate, face, a boost's stillness)
	else if (LsPlanAimTick())
		;	// (Loner-Strike: a plan's saved throw)
	else if (LS_PRAC && LsPracAimTick())
		;	// (Loner-Strike: practice - a placed bot's look, a shown lineup's view)
	else if (LsRunnerGlance())
		;
	else if (IsAimingAtEnemy())
	{
		UpdateAimOffset();

		// aim at enemy, if he's still alive
		if (m_enemy.IsValid())
		{
			float feetOffset = pev->origin.z - GetFeetZ();

			if (IsEnemyVisible())
			{
				// (Loner-Strike: where its eyes last told it they were, a moment ago: a hand
				// follows the target with a lag, so a sudden strafe is overshot then caught up)
				if (LsFight())
					m_aimSpot = LsLaggedEnemyPos();
				else if (GetProfile()->GetSkill() > 0.5f)
				{
					const float k = 3.0f;
					m_aimSpot = (m_enemy->pev->velocity - pev->velocity) * g_flBotCommandInterval * k + m_enemy->pev->origin;
				}
				else
					m_aimSpot = m_enemy->pev->origin;

				bool aimBlocked = false;
				const float sharpshooter = 0.8f;

				// (Loner-Strike: people place their crosshair at head height whatever their skill;
				// only the big guns go for the body)
				// (and one called nearly dead: any hit finishes him, so the bigger target, for a
				// player who listens to callouts)
				float lsHurtHp = 100.0f;
				bool lsFinish = LsFight() && LsSkill() > 0.4f && LsKnownHurt(static_cast<CBasePlayer *>(m_enemy), m_iTeam, &lsHurtHp) && lsHurtHp < 30.0f;
				// (a Zombie Plague human bursts at the head with a machine gun too)
				bool lsMg = IsUsingMachinegun() && !(LsZpOn() && !LsZpZombie());
				if (IsUsingAWP() || IsUsingShotgun() || lsMg || lsFinish
					|| (!LsFight() && (GetProfile()->GetSkill() < sharpshooter || (IsActiveWeaponRecoilHigh() && !IsUsingPistol() && !IsUsingSniperRifle()))))
				{
					if (IsEnemyPartVisible(CHEST))
					{
						// No headshots, go for the chest.
						aimBlocked = true;
					}
				}

				// (Loner-Strike: crouched, they're half as tall: a scoped shot at where the chest would be stood up goes over)
				// (Loner-Strike: a scoped rifle at someone standing out in the open: the AWP at the middle of the chest - stock's
				// "chest" sat a quarter of the feet below the middle, the stomach and the legs, and a leg shot doesn't kill;
				// the scout, which needs the head, at the head for a good player and the chest for a newer one)
				bool lsScopedAim = LsFight() && IsUsingSniperRifle() && IsUsingScope() && LsScopeHelp() > 0.0f && IsEnemyPartVisible(CHEST);
				if (lsScopedAim)
				{
					bool ducked = (m_enemy->pev->flags & FL_DUCKING) != 0;
					float eyes = m_enemy->pev->view_ofs.z;
					// (the view's angle is worked out from its feet's height, not its eyes': the crosshair lands its
					// own eye height above the spot - stock's "below the middle" put it on the chest by that)
					float want = (IsUsingAWP() || !IsEnemyPartVisible(HEAD)) ? (ducked ? 4.0f : 10.0f) - 3.0f * (1.0f - LsSkill())
						: eyes + 1.0f - (ducked ? 6.0f : 14.0f) * Q_max(0.0f, 0.7f - LsSkill()) / 0.7f;
					m_aimSpot.z += want - pev->view_ofs.z;
				}
				else if (aimBlocked)
					m_aimSpot.z -= feetOffset * 0.25f;

				// (Loner-Strike: the head showing: aimed about the middle of the chest, a little
				// higher for a good player; the recoil climbs from there. Stomach height (stock) gave
				// 22-29% headshot kills, +2..+11 units 40-46%, +4..+20 41-52%; a pub is about 30-38%)
				// (Loner-Strike: only the head over something a bullet goes through: the chest,
				// through it, for the ones who know)
				else if (LsFight() && IsEnemyPartVisible(HEAD) && !IsEnemyPartVisible(CHEST) && LsBangChest())
					m_aimSpot.z -= feetOffset * 0.25f;
				// (only the head showing - a face over a crate or through a gap: at the head, a little
				// low for a newer player; the chest behind the cover is no target)
				else if (LsFight() && IsEnemyPartVisible(HEAD) && !IsEnemyPartVisible(CHEST) && !IsEnemyPartVisible(LEFT_SIDE) && !IsEnemyPartVisible(RIGHT_SIDE))
					m_aimSpot.z = m_enemy->pev->origin.z + m_enemy->pev->view_ofs.z - 2.0f - 6.0f * (1.0f - LsSkill());
				// (bot_ls_human 128, the very top: the crosshair a little higher - the 2008 pros' kills were 42% headshots,
				// the top bots' 32-35%, and a tap to the head is the quick kill)
				else if (LsFight() && IsEnemyPartVisible(HEAD))
					m_aimSpot.z += -4.0f + 7.0f * LsSkill() + (LsHuman(LSH_AIM) ? 5.0f * LsHumanTop() : 0.0f);

				else if (!IsEnemyPartVisible(HEAD))
				{
					if (IsEnemyPartVisible(CHEST))
					{
						m_aimSpot.z -= feetOffset * 0.5f;
					}
					else if (IsEnemyPartVisible(LEFT_SIDE))
					{
						Vector2D to = (m_enemy->pev->origin - pev->origin).Make2D();
						to.NormalizeInPlace();

						m_aimSpot.x -= to.y * 16.0f;
						m_aimSpot.y += to.x * 16.0f;
						m_aimSpot.z -= feetOffset * 0.5f;
					}
					else if (IsEnemyPartVisible(RIGHT_SIDE))
					{
						Vector2D to = (m_enemy->pev->origin - pev->origin).Make2D();
						to.NormalizeInPlace();

						m_aimSpot.x += to.y * 16.0f;
						m_aimSpot.y -= to.x * 16.0f;
						m_aimSpot.z -= feetOffset * 0.5f;
					}
					else // FEET
					{
						m_aimSpot.z -= (feetOffset + feetOffset);
					}
				}
			}
			else
			{
				m_aimSpot = m_lastEnemyPosition;
			}

			// (Loner-Strike: a custom projectile is led, an explosive one aimed at the feet)
			if (IsEnemyVisible())
				LsCustomAim(m_aimSpot);

			// (Loner-Strike: a knife right by them goes at the middle of the body, as it is - the parts it sees
			// are worked out for someone standing, and one crouched in a corner read as "feet only": the aim
			// went two body heights below him, the view to the floor and every stab under him)
			if (IsUsingKnife() && IsEnemyVisible() && (m_enemy->pev->origin - pev->origin).IsLengthLessThan(120.0f))
				m_aimSpot = m_enemy->pev->origin;

			// add in aim error
			m_aimSpot.x += m_aimOffset.x;
			m_aimSpot.y += m_aimOffset.y;
			m_aimSpot.z += m_aimOffset.z;

			// (Loner-Strike: a knife's from its eyes, not its middle: at arm's length the stock line from the body's
			// centre put the view 15-20 degrees above a crouched enemy and the stab went over him. A gun's stays as it
			// was - its bullets land a view height above the spot at any range, and the aim heights above were
			// tuned to that)
			Vector toEnemy = m_aimSpot - (IsUsingKnife() ? pev->origin + pev->view_ofs : pev->origin);
			Vector idealAngle = UTIL_VecToAngles(toEnemy);

			idealAngle.x = 360.0 - idealAngle.x;

			// Loner-Strike: pulling down against the recoil, as well as its skill allows
			if (LsFight())
				idealAngle.x -= (0.2f + 0.6f * GetProfile()->GetSkill() + (LsHuman(LSH_AIM) ? 0.1f * LsHumanTop() : 0.0f)) * pev->punchangle.x;

			// Loner-Strike: a hand's tremor on the aim, never quite still (smooth, drifting back
			// to centre; the steadier the better the player)
			if (LsFight())
			{
				LsTremorTick();
				idealAngle.y += m_lsTremorYaw;
				idealAngle.x += m_lsTremorPitch;
			}

			SetLookAngles(idealAngle.y, idealAngle.x);
		}
	}
	else
	{
		if (m_lookAtSpotClearIfClose)
		{
			// dont look at spots just in front of our face - it causes erratic view rotation
			const float tooCloseRange = 100.0f;
			if ((m_lookAtSpot - pev->origin).IsLengthLessThan(tooCloseRange))
				m_lookAtSpotState = NOT_LOOKING_AT_SPOT;
		}

		switch (m_lookAtSpotState)
		{
		case NOT_LOOKING_AT_SPOT:
		{
			// look ahead
			// (Loner-Strike: eased round, and at its crosshair height)
			SetLookAngles(LsFight() ? LsSmoothYaw(m_lookAheadAngle) : m_lookAheadAngle, 0);
			break;
		}
		case LOOK_TOWARDS_SPOT:
		{
			UpdateLookAt();

			if (IsLookingAtPosition(&m_lookAtSpot, m_lookAtSpotAngleTolerance))
			{
				m_lookAtSpotState = LOOK_AT_SPOT;
				m_lookAtSpotTimestamp = gpGlobals->time;
			}
			break;
		}
		case LOOK_AT_SPOT:
		{
			UpdateLookAt();

			if (m_lookAtSpotDuration >= 0.0f && gpGlobals->time - m_lookAtSpotTimestamp > m_lookAtSpotDuration)
			{
				m_lookAtSpotState = NOT_LOOKING_AT_SPOT;
				m_lookAtSpotDuration = 0.0f;
			}
			break;
		}
		}

		float driftAmplitude = 2.0f;

		// have view "drift" very slowly, so view looks "alive"
		if (IsUsingSniperRifle() && IsUsingScope())
		{
			driftAmplitude = 0.5f;
		}

		// (Loner-Strike: each bot's own phase, not everyone swaying together)
		float phase = LsFight() ? float(LsSeed() % 360) : 0.0f;
		m_lookYaw += driftAmplitude * BotCOS(33.0f * gpGlobals->time + phase);
		m_lookPitch += driftAmplitude * BotSIN(13.0f * gpGlobals->time + phase);
	}

#ifdef REGAMEDLL_FIXES
	// Don't update view angles at frozen state
	if (!(pev->flags & FL_FROZEN))
#endif
	{
		// view angles can change quickly
		UpdateLookAngles();
	}

	// Loner-Strike: a hacker's cheats on top (cs_bot_ls_hack.cpp)
	LsHackUpkeep();
}

// Heavyweight processing, invoked less often
void CCSBot::Update()
{
	LS_PROF("Update");
	if (TheCSBots()->IsAnalysisRequested() && m_processMode == PROCESS_NORMAL)
	{
		TheCSBots()->AckAnalysisRequest();
		StartAnalyzeAlphaProcess();
	}

	switch (m_processMode)
	{
	case PROCESS_LEARN:         UpdateLearnProcess();        return;
	case PROCESS_ANALYZE_ALPHA: UpdateAnalyzeAlphaProcess(); return;
	case PROCESS_ANALYZE_BETA:  UpdateAnalyzeBetaProcess();  return;
	case PROCESS_SAVE:          UpdateSaveProcess();         return;
	}

	LsTrace();	// Loner-Strike (testing)
	LsTeleportCheck();	// Loner-Strike

	LsTeamTick();	// Loner-Strike: team play
	LsOrderTick();	// Loner-Strike: a person's order
	LsModeTick();	// Loner-Strike: a game mode's goals and zones (nothing unless a mode set some)
	LsZpTick();	// Loner-Strike: Zombie Plague's packs and holdouts (nothing unless the kit turned it on)
	if (LsDrTick())	// Loner-Strike: deathrun runners and the activator (bot_ls_deathrun)
		m_lsStillOnPurposeAt = gpGlobals->time;	// (waiting at a trap: not stuck)
	LsUnstackTick();	// Loner-Strike: two on a teleport's one landing spot
	LsOpeningTick();	// Loner-Strike: a sniper's opening hold (bot_ls_snipe_open)
	LsSnipeTick();	// Loner-Strike: sniper spots (bot_ls_snipe)
	LsNwRoomTick();	// Loner-Strike: a grenade room with a wall down its middle (bot_ls_nadewar)
	// (Loner-Strike: out of a trigger_hurt that's on or due on comes before a button, an arena or a ride - bot_ls_hurtzone)
	if (!LsHurtZoneTick())
	{
		LsIoTick();	// Loner-Strike: a fun map's buttons, teleports, equips and arenas (bot_ls_mapio)
		LsRideTick();	// Loner-Strike: trains and lifts to ride (bot_ls_ride)
	}
	LsRaceTick();	// Loner-Strike: a race, to the next checkpoint (ls_mode race)
	LsSjTick();	// Loner-Strike: SoccerJam (bot_ls_soccer)
	LsAirHopTick();	// Loner-Strike: hopping along where that's faster (bot_ls_airmove_hop)
	LsStuckTick();	// Loner-Strike: soft floors, links it's stuck at (Zombie Escape's moves in every mode: cs_bot_ls_stuck.cpp)
	LsFlankCheck();	// Loner-Strike: shot from the side
	// (Loner-Strike: a retake against the clock, or the Ts' push into a site, is run, not walked)
	if (LsRushing() && !IsAttacking())
		ForceRun(0.5f);
	LsPlanTick();	// Loner-Strike: a person's plan for the map
	LsExecuteTick();
	LsAfkBombTick();	// Loner-Strike: a person sitting on the bomb (bot_ls_afk_play)
	if (m_isEnemyVisible && m_enemy.IsValid())
		m_lsEnemyDeaths = m_enemy->m_iDeaths;	// Loner-Strike
	LsFloorGunTick();	// Loner-Strike: fy_ maps
	LsStalemateTick();	// Loner-Strike: awp_ / aim_ / fy_ rounds

	// Loner-Strike: spraying a wall at someone heard behind it (in a fight, the attack does it)
	if (!IsAttacking())
		LsBangTick();

	// update our radio chatter
	// need to allow bots to finish their chatter even if they are dead
	GetChatter()->Update();

	if (m_voiceFeedbackEndTimestamp != 0.0f
		&& (m_voiceFeedbackEndTimestamp <= gpGlobals->time || gpGlobals->time < m_voiceFeedbackStartTimestamp))
	{
		EndVoiceFeedback(NO_FORCE);
	}

	// check if we are dead
	if (!IsAlive())
	{
		// remember that we died
		m_diedLastRound = true;
		BotDeathThink();
		return;
	}

	// show line of fire
	if ((cv_bot_traceview.value == 100.0 && IsLocalPlayerWatchingMe()) || cv_bot_traceview.value == 101.0)
	{
		UTIL_MakeVectors(pev->punchangle + pev->v_angle);

		if (!IsFriendInLineOfFire())
		{
			Vector vecAiming = gpGlobals->v_forward;
			Vector vecSrc = GetGunPosition();

			if (m_iTeam == TERRORIST)
				UTIL_DrawBeamPoints(vecSrc, vecSrc + 2000.0f * vecAiming, 1, 255, 0, 0);
			else
				UTIL_DrawBeamPoints(vecSrc, vecSrc + 2000.0f * vecAiming, 1, 0, 50, 255);
		}
	}

	//
	// Debug beam rendering
	//

	// show approach points
	if ((cv_bot_traceview.value == 2.0f && IsLocalPlayerWatchingMe()) || cv_bot_traceview.value == 3.0f)
		DrawApproachPoints();

	// show encounter spot data
	if ((cv_bot_traceview.value == 4.0f && IsLocalPlayerWatchingMe()) || cv_bot_traceview.value == 5.0f)
	{
		if (m_spotEncounter)
		{
			UTIL_DrawBeamPoints(m_spotEncounter->path.from, m_spotEncounter->path.to, 3, 0, 0, 255);

			Vector dir = m_spotEncounter->path.to - m_spotEncounter->path.from;
			float length = dir.NormalizeInPlace();

			for (auto& order : m_spotEncounter->spotList) {
				UTIL_DrawBeamPoints(m_spotEncounter->path.from + order.t * length * dir, *order.spot->GetPosition(), 3, 0, 255, 255);
			}
		}
	}

	// show path navigation data
	if (cv_bot_traceview.value == 1.0f && IsLocalPlayerWatchingMe())
	{
		Vector from = GetEyePosition();
		const float size = 50.0f;

		Vector arrow(size * float(Q_cos(m_lookAheadAngle * M_PI / 180.0f)), size * float(Q_sin(m_lookAheadAngle * M_PI / 180.0f)), 0.0f);
		UTIL_DrawBeamPoints(from, from + arrow, 1, 0, 255, 255);
	}

	if (cv_bot_stop.value != 0.0f)
		return;

	// check if we are stuck
	StuckCheck();

	// if our current 'noise' was heard a long time ago, forget it
	const float rememberNoiseDuration = 20.0f;
	if (m_noiseTimestamp > 0.0f && gpGlobals->time - m_noiseTimestamp > rememberNoiseDuration)
	{
		ForgetNoise();
	}

	// where are we
	if (!m_currentArea || !m_currentArea->Contains(&pev->origin))
	{
		m_currentArea = TheNavAreaGrid.GetNavArea(&pev->origin);
	}

	// track the last known area we were in
	if (m_currentArea && m_currentArea != m_lastKnownArea)
	{
		m_lastKnownArea = m_currentArea;
		// assume that we "clear" an area of enemies when we enter it
		m_currentArea->SetClearedTimestamp(m_iTeam - 1);
	}

	// update approach points
	const float recomputeApproachPointTolerance = 50.0f;
	if ((m_approachPointViewPosition - pev->origin).IsLengthGreaterThan(recomputeApproachPointTolerance))
	{
		ComputeApproachPoints();
		m_approachPointViewPosition = pev->origin;
	}

	if (cv_bot_show_nav.value > 0.0f && m_lastKnownArea)
	{
		m_lastKnownArea->DrawConnectedAreas();
	}

	// (Loner-Strike: flashed the way a person is: see LsBlindTick)
	if (LsBlindTick())
	{
		// (blind: nobody to tell the plugins about - and no aim following where they really
		// are: the spray goes where it last saw them)
		pev->euser4 = nullptr;
		if (IsAimingAtEnemy())
			StopAiming();
		m_isEnemyVisible = false;
		return;
	}

	// (Loner-Strike: and not staring at a wall with nothing going on; an enemy bumping into it
	// is felt)
	// (Loner-Strike: when it walked into the area it's in: the first couple of seconds there it
	// looks ahead, not back - SetLookAt, LsScanAngles)
	// (only somewhere really new: an area that wasn't in sight from the last one, through a
	// doorway or round a corner; the next bit of the same room or corridor isn't; and only once
	// the map's sightlines are known)
	if (m_lastKnownArea != m_lsScanInArea)
	{
		if (LsSightReady() && (!m_lsScanInArea || !LsSees(m_lsScanInArea, m_lastKnownArea)))
			m_lsScanInAt = gpGlobals->time;
		m_lsScanInArea = m_lastKnownArea;
	}
	LsWallSanity();
	LsBumpCheck();
	LsCrouchWalk();
	LsHintMoveTick();	// (Loner-Strike map hints: jump and duck spots)
	LsDoorButton();
	LsRushHoldTick();
	LsHurtCallTick();
	LsAwpTick();	// Loner-Strike: the other side's AWP (bot_ls_awp)
	LsFlashWatch();
	LsPublishState();
	LsAimMapTick();
	LsSmokeLaneTick();

	// (Loner-Strike: who it's fighting, for the plugins to follow (gm_humanbots times its
	// reaction and aim for the same one): pev->euser4, nothing else uses it)
	{
		CBasePlayer *pFoe = m_enemy;
		pev->euser4 = (LsFight() && pFoe && pFoe->IsAlive() && IsEnemyVisible()) ? pFoe->edict() : nullptr;
	}

	// if we're blind, retreat!
	if (IsBlind())
	{
		if (!IsAtHidingSpot())
		{
			switch (m_blindMoveDir)
			{
			case FORWARD:  MoveForward();  break;
			case RIGHT:    StrafeRight();  break;
			case BACKWARD: MoveBackward(); break;
			case LEFT:     StrafeLeft();   break;
			default:       Crouch();       break;
			}
		}

		if (m_blindFire)
		{
			LsShotTag("flashed");
			PrimaryAttack();
		}

		return;
	}

	// Enemy acquisition and attack initiation
	// take a snapshot and update our reaction time queue
	UpdateReactionQueue();

	// "threat" may be the same as our current enemy
	CBasePlayer* threat = GetRecognizedEnemy();
	// (Loner-Strike 2.0.1: a racer with fights on doesn't stop to fight - its fights are its race's, LsRaceFight)
	if (threat && LsRaceFightOwns(this))
		threat = nullptr;
	// (Loner-Strike, bot_ls_human 512: a new enemy out of the quiet may not be noticed yet - caught off guard by the
	// peek; it carries on as it was for that moment, LsHumanUnnoticed)
	if (threat && LsHumanUnnoticed(threat))
		threat = nullptr;
	if (threat)
	{
		// adjust our personal "safe" time
		AdjustSafeTime();

		// (Loner-Strike: Gun Game's grenade level with them back at range: the grenade out again)
		// (beyond 400, and not straight after putting it away: no grenade-Glock flicking at the edge)
		if (LsFight() && LsNadeOnly() && !IsUsingGrenade() && gpGlobals->time >= m_lsHeBackAt
			&& (threat->pev->origin - pev->origin).IsLengthGreaterThan(400.0f))
			EquipGrenade();

		// (Loner-Strike: not a flash or smoke it was getting out for something else: the gun)
		// (nor a Zombie Plague human's frost or fire mid-throw: its own throw, LsNadeUpdate - this
		// one aimed it flat at the zombie and let go before the pin was out, over and over: the
		// grenade stayed in hand four seconds and was hardly ever thrown)
		// (and a zombie's infection bomb mid-throw the same: thrown flat at whoever's in front it never left its hand)
		if (IsUsingGrenade() && !(LsFight() && LsZpOn() && m_lsNadePhase) && !LsNadeGunUp())
		{
			// (Loner-Strike: Gun Game's grenade level: an arc that lands on them, from far
			// enough not to get caught in it)
			Vector aim, burst;
			float range = float((threat->pev->origin - pev->origin).Length());
			// (and not onto a teammate: team Gun Game turns friendly fire on at this level)
			bool lsPlan = LsFight() && LsNadeOnly() && range > 250.0f && range < 1100.0f && !m_isWaitingToTossGrenade && gpGlobals->time >= m_lsHePlanAt;
			if (lsPlan)
				m_lsHePlanAt = gpGlobals->time + (LsNadeWar() ? 0.3f : 0.75f);
			// (Grenade War: its own throw - the lead, a bank, the glass under them, a moment's hold)
			if (lsPlan && LsNadeWar())
				LsNwThrowAt(threat);
			else if (LsNadeWar() && range > 250.0f)
			{
				// (between its looks at the throw, or one on its way out: nothing flat at them)
			}
			else if (lsPlan && LsPlanThrow(WEAPON_HEGRENADE, threat->pev->origin, 220.0f, &aim, &burst))
			{
				if (LsHeSafe(this, burst))
				{
					m_lsHeBlockedSince = -1.0f;
					ThrowGrenade(&aim);
				}
				// (a teammate where it would land for a while: the Glock or the knife instead,
				// straight away, not through the equip timer)
				else if (m_lsHeBlockedSince < 0.0f)
					m_lsHeBlockedSince = gpGlobals->time;
				else if (gpGlobals->time - m_lsHeBlockedSince > 1.5f)
				{
					m_lsHeBlockedSince = -1.0f;
					m_lsHeBackAt = gpGlobals->time + 3.0f;
					CBasePlayerItem *pSide = m_rgpPlayerItems[PISTOL_SLOT] ? m_rgpPlayerItems[PISTOL_SLOT] : m_rgpPlayerItems[KNIFE_SLOT];
					if (pSide)
						SelectItem(STRING(pSide->pev->classname));
				}
			}
			else if (LsFight() && LsNadeOnly() && range >= 1100.0f)
			{
				// (too far for an arc: keep it out and close in, no flat throw that falls short)
				m_lsHeBlockedSince = -1.0f;
			}
			else if (!(LsFight() && LsNadeOnly() && range <= 250.0f))
			{
				m_lsHeBlockedSince = -1.0f;
				if (!(LsFight() && LsNadeOnly()) || LsHeSafe(this, threat->pev->origin))
					ThrowGrenade(&threat->pev->origin);
			}
			else
			{
				// (too close for it: the Glock, and not back out for a moment)
				m_lsHeBlockedSince = -1.0f;
				m_lsHeBackAt = gpGlobals->time + 2.0f;
				EquipPistol();
			}
		}
		else
		{
			// Decide if we should attack
			bool doAttack = false;
			// (Loner-Strike: a moment of "ignore them" while falling back or running for cover
			// isn't closing its eyes: someone close, or aiming at it, gets shot at)
			// (but a deliberate move out of someone's line - an AWP's lane, a rush - isn't undone
			// by that someone aiming at it: only by them being close)
			// (and a run for cover with the gun mid-reload: only someone right on top of it - it has
			// nothing to shoot back with until the reload's done)
			bool lsReloadRun = LsFight() && IsActiveWeaponReloading();
			bool lsBreakIgnore = LsFight() && !m_ignoreEnemiesTimer.IsElapsed() && m_disposition != IGNORE_ENEMIES
				&& ((pev->origin - threat->pev->origin).IsLengthLessThan(lsReloadRun ? 250.0f : 600.0f)
					|| (!lsReloadRun && IsPlayerLookingAtMe(threat) && gpGlobals->time > m_lsCoverRunUntil));
			// (out of bullets: only someone right on top of it is a fight)
			bool lsEmpty = LsFight() && LsOutOfAmmo() && (pev->origin - threat->pev->origin).IsLengthGreaterThan(LsEmptyEngageRange(threat));
			// (out of bullets with someone in view who hasn't shot at it yet: out of their line,
			// not walking on toward them with an empty gun - unless it's on its way to a gun)
			if (lsEmpty && !IsAttacking() && !m_lsSwapBox.IsValid() && gpGlobals->time - m_lsCoverPickAt > 3.0f && m_state != &m_plantBombState
				&& m_state != &m_defuseBombState && !IsEscapingFromBomb() && LsTakeCoverFrom(threat->pev->origin, 120.0f, false))
				LsWhy("out of ammo: out of sight");
			switch (lsEmpty ? IGNORE_ENEMIES : lsBreakIgnore ? m_disposition : GetDisposition())
			{
			case IGNORE_ENEMIES:
			{
				// never attack
				doAttack = false;
				break;
			}
			case SELF_DEFENSE:
			{
				// attack if fired on
				doAttack = IsPlayerLookingAtMe(threat);

				// attack if enemy very close
				if (!doAttack)
				{
					// (Loner-Strike: saving its gun, only someone right on top of it: further off,
					// whether to shoot is its own choice, LsSaveFreeShot)
					const float selfDefenseRange = (LsFight() && m_lsSaving) ? 250.0f : 750.0f;
					doAttack = (pev->origin - threat->pev->origin).IsLengthLessThan(selfDefenseRange);
				}
				break;
			}
			case ENGAGE_AND_INVESTIGATE:
			case OPPORTUNITY_FIRE:
			{
				// normal combat range
				doAttack = true;
				break;
			}
			}

			if (doAttack)
			{
				if (!GetEnemy() || threat != GetEnemy() || !IsAttacking())
				{
					// (Loner-Strike: not a Hide and Seek seeker - it's the one looking)
					if (IsUsingKnife() && IsHiding() && !(LsHnsOn() && m_iTeam == CT))
					{
						// if hiding with a knife, wait until threat is close
						const float knifeAttackRange = 250.0f;
						if ((pev->origin - threat->pev->origin).IsLengthLessThan(knifeAttackRange))
						{
							Attack(threat);
						}
					}
					else
					{
						Attack(threat);
					}
				}
			}
			else
			{
				// dont attack, but keep track of nearby enemies
				SetEnemy(threat);
				m_isEnemyVisible = true;
			}
		}

		// if we aren't attacking but we are being attacked, retaliate
		if (GetDisposition() != IGNORE_ENEMIES && !IsAttacking() && !(LsFight() && LsOutOfAmmo() && (pev->origin - threat->pev->origin).IsLengthGreaterThan(LsEmptyEngageRange(threat))))
		{
			const float recentAttackDuration = 1.0f;
			if (GetTimeSinceAttacked() < recentAttackDuration)
			{
				// we may not be attacking our attacker, but at least we're not just taking it
				// (since m_attacker isn't reaction-time delayed, we can't directly use it)
				Attack(threat);
				PrintIfWatched("Ouch! Retaliating!\n");
			}
		}

		TheCSBots()->SetLastSeenEnemyTimestamp();
	}

	// Validate existing enemy, if any
	if (m_enemy.IsValid())
	{
		if (IsAwareOfEnemyDeath())
		{
			// we have noticed that our enemy has died
			m_enemy = nullptr;
			m_isEnemyVisible = false;
		}
		else
		{
			// check LOS to current enemy (chest & head), in case he's dead (GetNearestEnemy() only returns live players)
			// note we're not checking FOV - once we've acquired an enemy (which does check FOV), assume we know roughly where he is
			if (IsVisible(m_enemy, false, &m_visibleEnemyParts))
			{
				m_isEnemyVisible = true;
				m_lastSawEnemyTimestamp = gpGlobals->time;
				m_lastEnemyPosition = m_enemy->pev->origin;
			}
			else
			{
				m_isEnemyVisible = false;
			}

			// check if enemy died
			if (m_enemy->IsAlive())
			{
				m_enemyDeathTimestamp = 0.0f;
				m_isLastEnemyDead = false;
			}
			else if (m_enemyDeathTimestamp == 0.0f)
			{
				// note time of death (to allow bots to overshoot for a time)
				m_enemyDeathTimestamp = gpGlobals->time;
				m_isLastEnemyDead = true;
			}
		}
	}
	else
	{
		m_isEnemyVisible = false;
	}

	// if we have seen an enemy recently, keep an eye on him if we can
	const float seenRecentTime = 3.0f;
	// (Loner-Strike: not while a Zombie Plague frost or fire is being thrown - the throw's own aim)
	if (m_enemy.IsValid() && GetTimeSinceLastSawEnemy() < seenRecentTime && !(LsFight() && LsZpOn() && LsNadeBusy() && m_lsNadePhase <= 2))
	{
		AimAtEnemy();
	}
	else
	{
		StopAiming();
	}

	// Hack to fire while retreating
	// TODO: Encapsulate aiming and firing on enemies separately from current task
	if (GetDisposition() == IGNORE_ENEMIES)
	{
		FireWeaponAtEnemy();
	}

	// Loner-Strike: grenades with a purpose, the newer players' early dumps, and keeping
	// the gun in a lost round (cs_bot_ls_nades.cpp)
	if (LsFight() && !LsSolo())
	{
		LsNadeUpdate();
		LsSaveCheck();
		LsDoctrineTick();
	}
	// (Last Stand: HE grenades into the packs, whatever the bots' style)
	else if (LsLastStand())
		LsNadeUpdate();
	// (every style: the bomb is the game, solo pub players included)
	if (LsFight())
		LsPostPlantAware();
	else if (IsEndOfSafeTime() && IsUsingGrenade() && (IsWellPastSafe() || !IsUsingHEGrenade()) && !m_isWaitingToTossGrenade && !LsApiNoNades(this))
	{
		Vector target;
		if (FindGrenadeTossPathTarget(&target))
		{
			ThrowGrenade(&target);
		}
	}

	if (IsUsingGrenade())
	{
		bool doToss = (m_isWaitingToTossGrenade && (m_tossGrenadeTimer.IsElapsed() || m_lookAtSpotState == LOOK_AT_SPOT));
		// (Loner-Strike: Grenade War - the throw goes once the pin's out and the hand's about on it,
		// as a player lets go: the look's one-degree mark is finer than a hand holds still at a
		// runner, and most throws waited out the whole three seconds; never before the pin's out -
		// let go early, the button went down again before the grenade left and it stayed in hand)
		if (m_isWaitingToTossGrenade && LsNadeWar())
		{
			CBasePlayerWeapon *pNade = GetActiveWeapon();
			float pin = (pNade && pNade->m_flStartThrow > 0.0f) ? gpGlobals->time - pNade->m_flStartThrow : -1.0f;
			float tol = 2.5f + 4.0f * (1.0f - LsSkill());
			if (!doToss && pin >= 0.5f && m_lookAtSpotState != NOT_LOOKING_AT_SPOT && IsLookingAtPosition(&m_lookAtSpot, tol))
				doToss = true;
			if (doToss && pin < 0.5f && !m_tossGrenadeTimer.IsElapsed())
				doToss = false;
			if (doToss)
				LsTraceNote(UTIL_VarArgs("nadewar: release %s pin %.2f", m_tossGrenadeTimer.IsElapsed() ? "timer" : "aim", pin));
		}
		// (Loner-Strike: a Zombie Plague human's frost or fire goes once it's about facing the
		// throw, as a player lets go - the look's one-degree mark is finer than a hand holds still,
		// and the grenade stayed in hand the full three seconds with a zombie running in)
		if (!doToss && m_isWaitingToTossGrenade && LsFight() && LsZpOn() && m_lsNadePhase == 2
			&& gpGlobals->time - m_lsNadePhaseAt > 0.3f && m_lookAtSpotState != NOT_LOOKING_AT_SPOT && IsLookingAtPosition(&m_lookAtSpot, 5.0f))
			doToss = true;

		// (Loner-Strike: a plan's saved throw: let go when it says)
		if (LsPlanLetGo())
			doToss = true;
		// (Loner-Strike 2.0.1: a racer's grenade - let go when its plan lands it where the rival will be, not before)
		if (m_isWaitingToTossGrenade)
		{
			bool lsHold = false;
			if (LsRacerLetGo(this, &lsHold))
				doToss = true;
			else if (lsHold)
				doToss = false;
		}
		// (Loner-Strike: practice - a shown lineup's grenade: kept till it's on the spot and aimed, then let go)
		if (LS_PRAC && LsPracToss())
			doToss = LsPracToss() > 0;
		if (doToss)
		{
			ClearPrimaryAttack();
			m_isWaitingToTossGrenade = false;
		}
		else
		{
			PrimaryAttack();
		}
	}
	else
	{
		m_isWaitingToTossGrenade = false;
	}

#ifdef REGAMEDLL_FIXES
	// bots with low skill cannot switch weapons underwater
	if (GetProfile()->GetSkill() > 0.4f && pev->waterlevel == 3 && !IsActiveWeaponCanShootUnderwater())
	{
		EquipBestWeapon(MUST_EQUIP);
	}
#endif

	if (IsHunting() && IsWellPastSafe() && IsUsingGrenade() && !LsNadeBusy() && !(LsFight() && LsNadeOnly()))	// (Loner-Strike: not mid-throw, nor on Gun Game's grenade level)
	{
		EquipBestWeapon(MUST_EQUIP);
	}

	// check if our weapon is totally out of ammo
	// or if we no longer feel "safe", equip our weapon
	if (!IsSafe() && !IsUsingGrenade() && IsActiveWeaponOutOfAmmo())
	{
		// (Loner-Strike: nothing left in any gun: the knife now, not up to 5 s later)
		EquipBestWeapon(LsFight() && LsOutOfAmmo() ? MUST_EQUIP : false);
	}

	// TODO: This doesn't work if we are restricted to just knives and sniper rifles because we cant use the rifle at close range
	// (Loner-Strike: not a knife a plugin put out on purpose, while nobody's in sight)
	// (Loner-Strike: and in the early safe time too, at the first sign of trouble - an enemy, a
	// fight, a noise close by, somewhere they could already be: no charging in with a knife)
	bool lsDanger = LsFight() && LsKnifeDanger();
	if ((!IsSafe() || lsDanger) && !IsUsingGrenade() && IsUsingKnife() && !IsEscapingFromBomb() && !LsKnifeOnly()
		&& !(LsFight() && gpGlobals->time < m_lsKnifeOkUntil && !lsDanger))
	{
		EquipBestWeapon(lsDanger ? MUST_EQUIP : false);
	}
	LsNoteWhereItIs();

	// if we haven't seen an enemy in awhile, and we switched to our pistol during combat,
	// switch back to our primary weapon (if it still has ammo left)
	const float safeRearmTime = 5.0f;
	if (!IsActiveWeaponReloading() && IsUsingPistol() && !IsPrimaryWeaponEmpty() && GetTimeSinceLastSawEnemy() > safeRearmTime)
	{
		EquipBestWeapon();
	}

	// reload our weapon if we must
	ReloadCheck();

	// equip silencer
	SilencerCheck();

	// listen to the radio
	RespondToRadioCommands();

	// make way
	const float avoidTime = 0.33f;
	if (gpGlobals->time - m_avoidTimestamp < avoidTime && m_avoid)
	{
		StrafeAwayFromPosition(&m_avoid->pev->origin);
	}
	else
	{
		m_avoid = nullptr;
	}

	if (m_isJumpCrouching)
	{
		const float duration = 0.75f;
		const float crouchDelayTime = 0.05f;
		const float standUpTime = 0.6f;
		float elapsed = gpGlobals->time - m_jumpCrouchTimestamp;

		if (elapsed > crouchDelayTime && elapsed < standUpTime)
			Crouch();

		if (elapsed >= standUpTime)
			StandUp();

		if (elapsed > duration)
			m_isJumpCrouching = false;
	}

	// if we're using a sniper rifle and are no longer attacking, stop looking thru scope
	if (!IsAtHidingSpot() && !IsAttacking() && IsUsingSniperRifle() && IsUsingScope())
	{
		SecondaryAttack();
	}

#ifdef REGAMEDLL_ADD
	if (!IsBlind())
	{
#endif
	// check encounter spots
	UpdatePeripheralVision();

	// Update gamestate
	if (m_bomber)
	{
		GetChatter()->SpottedBomber(GetBomber());
	}

#ifdef REGAMEDLL_ADD
	// watch for snipers
	if (CanSeeSniper() && !HasSeenSniperRecently())
	{
		GetChatter()->SpottedSniper();

		const float sniperRecentInterval = 20.0f;
		m_sawEnemySniperTimer.Start(sniperRecentInterval);
	}
#endif

	if (CanSeeLooseBomb())
	{
		GetChatter()->SpottedLooseBomb(TheCSBots()->GetLooseBomb());
	}
#ifdef REGAMEDLL_ADD
}
#endif
	// Scenario interrupts
	switch (TheCSBots()->GetScenario())
	{
	case CCSBotManager::SCENARIO_DEFUSE_BOMB:
	{
		// flee if the bomb is ready to blow and we aren't defusing it or attacking and we know where the bomb is
		// (aggressive players wait until its almost too late)
		float gonnaBlowTime = 8.0f - (2.0f * LsAggro());

		// if we have a defuse kit, can wait longer
		if (m_bHasDefuser)
			gonnaBlowTime *= 0.66f;

		if (!IsEscapingFromBomb()								// we aren't already escaping the bomb
			&& TheCSBots()->IsBombPlanted()						// is the bomb planted
			&& GetGameState()->IsPlantedBombLocationKnown()		// we know where the bomb is
			&& TheCSBots()->GetBombTimeLeft() < gonnaBlowTime	// is the bomb about to explode
			&& !IsDefusingBomb()								// we aren't defusing the bomb
			&& !IsAttacking())									// we aren't in the midst of a firefight
		{
			EscapeFromBomb();
			break;
		}
		break;
	}
	case CCSBotManager::SCENARIO_RESCUE_HOSTAGES:
	{
		if (m_iTeam == CT)
		{
			UpdateHostageEscortCount();
		}
		else
		{
			// Terrorists have imperfect information on status of hostages
			CSGameState::ValidateStatusType status = GetGameState()->ValidateHostagePositions();

			if (status & CSGameState::HOSTAGES_ALL_GONE)
			{
				GetChatter()->HostagesTaken();
				Idle();
			}
			else if (status & CSGameState::HOSTAGE_GONE)
			{
				GetGameState()->HostageWasTaken();
				Idle();
			}
		}
		break;
	}
	}

	// Follow nearby humans if our co-op is high and we have nothing else to do
	// If we were just following someone, don't auto-follow again for a short while to
	// give us a chance to do something else.
	const float earliestAutoFollowTime = 5.0f;
	const float minAutoFollowTeamwork = 0.4f;
	if (TheCSBots()->GetElapsedRoundTime() > earliestAutoFollowTime
		&& LsTeamwork() > minAutoFollowTeamwork
		&& CanAutoFollow()
		&& !LsSolo()	// Loner-Strike: every bot for itself
		&& !IsBusy()
		&& !IsFollowing()
		&& !GetGameState()->IsAtPlantedBombsite())
	{
		// chance of following is proportional to teamwork attribute
		if (LsTeamwork() > RANDOM_FLOAT(0.0f, 1.0f))
		{
			CBasePlayer *pLeader = GetClosestVisibleHumanFriend();
			if (pLeader && pLeader->IsAutoFollowAllowed())
			{
				// count how many bots are already following this player
				const float maxFollowCount = 2;
				if (GetBotFollowCount(pLeader) < maxFollowCount)
				{
					const float autoFollowRange = 300.0f;
					if ((pLeader->pev->origin - pev->origin).IsLengthLessThan(autoFollowRange))
					{
						CNavArea *leaderArea = TheNavAreaGrid.GetNavArea(&pLeader->pev->origin);
						if (leaderArea)
						{
							PathCost cost(this, FASTEST_ROUTE);
							float travelRange = NavAreaTravelDistance(GetLastKnownArea(), leaderArea, cost);
							if (/*travelRange >= 0.0f &&*/ travelRange < autoFollowRange)
							{
								// follow this human
								Follow(pLeader);
								PrintIfWatched("Auto-Following %s\n", STRING(pLeader->pev->netname));

								if (CSGameRules()->IsCareer())
								{
									GetChatter()->Say("FollowingCommander", 10.0f);
								}
								else
								{
									GetChatter()->Say("FollowingSir", 10.0f);
								}
							}
						}
					}
				}
			}
		}
		else
		{
			// we decided not to follow, don't re-check for a duration
			m_allowAutoFollowTime = gpGlobals->time + 15.0f + (1.0f - LsTeamwork()) * 30.0f;
		}
	}

	if (IsFollowing())
	{
		// if we are following someone, make sure they are still alive
		CBaseEntity *pLeader = m_leader;
		if (!pLeader || !pLeader->IsAlive())
		{
			StopFollowing();
		}

		// decide whether to continue following them
		const float highTeamwork = 0.85f;
		// (Loner-Strike: not of one a person told it to follow: that's till the order's over; a trade partner stays with its entry: LsPairTick says when it's over)
		if (LsTeamwork() < highTeamwork && !(LsFight() && LsOrderActive() && m_lsOrder.kind == 2) && !LsPairMate())
		{
			float minFollowDuration = 15.0f;
			if (GetFollowDuration() > minFollowDuration + 40.0f * LsTeamwork())
			{
				// we are bored of following our leader
				StopFollowing();
				PrintIfWatched("Stopping following - bored\n");
			}
		}
	}
	else
	{
		if (GetMorale() < NEUTRAL && IsSafe() && GetSafeTimeRemaining() < 2.0f && IsHunting())
		{
			// (Loner-Strike: only the side defending, once a round and briefly: the attackers
			// sitting in their own spawn over and over is no human habit)
			bool lsOk = !LsFight() || (!TheCSBots()->IsOnOffense(this) && m_lsMoraleHideRound != LsRoundSerial());
			// (not on a deathrun course: hiding there walked runners off its pillars into the pit - the course is theirs)
			if (LsDrOn())
				lsOk = false;
			if (lsOk && GetMorale() * -40.0 > RANDOM_FLOAT(0.0f, 100.0f))
			{
				if (TheCSBots()->IsOnOffense(this) || !TheCSBots()->IsDefenseRushing())
				{
					m_lsMoraleHideRound = LsRoundSerial();
					SetDisposition(OPPORTUNITY_FIRE);
					Hide(m_lastKnownArea, LsFight() ? RANDOM_FLOAT(3.0f, 8.0f) : RANDOM_FLOAT(3.0f, 15.0f));
					LsWhy("low-morale");
					GetChatter()->Say("WaitingHere");
				}
			}
		}
	}

	LsTradePeekTick();	// Loner-Strike: a trade's swing, when it's time

	// Execute state machine
	if (m_isAttacking)
	{
		LS_PROF("state attack");
		m_attackState.OnUpdate(this);
	}
	else
	{
		LS_PROF("state other");
		m_state->OnUpdate(this);

	// Loner-Strike: a look over the low cover it's hiding behind (after the hide state's crouch)
	LsCoverPeekTick();

	// Loner-Strike: stepping back out of a door's swing (after the path code, which would walk on)
	if (LsFight() && gpGlobals->time < m_lsDoorBackUntil)
		MoveBackward();
	// (and round the edge of an open door leaf in the way)
	if (LsFight() && gpGlobals->time < m_lsDoorSideUntil)
	{
		if (m_lsDoorSide > 0)
			StrafeRight();
		else
			StrafeLeft();
	}
	}

	// Loner-Strike: whatever a plugin asked of it for a moment (ls_bot)
	LsPuppetUpdate();
	LsModePostUpdate();	// Loner-Strike: a mode goal's stand-still or step (nothing unless one asked)
	LsDrPostUpdate();	// Loner-Strike: deathrun waits and button presses (bot_ls_deathrun)
	LsIoPostUpdate();	// Loner-Strike: a fun map's button presses (bot_ls_mapio)
	LsRidePostUpdate();	// Loner-Strike: riding something (bot_ls_ride)
	LsSjPostUpdate();	// Loner-Strike: SoccerJam movement, look and kicks (bot_ls_soccer)
	LsZeZombieQueue();	// Loner-Strike: Zombie Escape's zombies at a ladder (bot_ls_ze_ladder_queue)
	LsShotNote();	// Loner-Strike: trace of each sniper shot (bot_ls_trace)
	LsArrivalPostUpdate();	// Loner-Strike: a step off a teleport's landing pad (bot_ls_snipe)
	LsUnstackPostUpdate();	// Loner-Strike: out of a stack, off a head, out of a brush - by keys (LsUnstackTick)
	LsScopeTick();	// Loner-Strike: what a sniper looks at down the scope (bot_ls_snipe)
	LsNwPostUpdate();	// Loner-Strike: Grenade War - out of a grenade's way, a lob over cover (bot_ls_nadewar)
	LsStuntPostUpdate();	// Loner-Strike: a person's fun order or party game (ls_bot boost / duel / seek ...)
	LsApiPostUpdate();	// Loner-Strike: a plugin's freeze, look, knife, trigger (ls_bot freeze ...; nothing unless one asked)

	LsPlanPostUpdate();	// Loner-Strike: a plan's throw
	if (LS_PRAC)
		LsPracPostUpdate();	// Loner-Strike: practice - a placed bot, a shown lineup (bot_ls_practice)

	// Loner-Strike: a prefire, looking back while falling back
	LsMovesUpdate();
	LsHumanQuirks();	// Loner-Strike: bot_ls_human 32 - the knife out on the run, the Q flick, the AWP quick-switch

	if (m_isWaitingToTossGrenade)
	{
		ResetStuckMonitor();
		ClearMovement();
		// (Loner-Strike: Grenade War - the button stays down till the throw's let go: cleared with
		// the movement, a fresh grenade's pin was never pulled (it was still being drawn when the
		// throw was planned) and the throw waited out its three seconds for nothing - 94% of them)
		if ((LsNadeWar() || LsDraceOn()) && IsUsingGrenade())
			PrimaryAttack();	// (Death Race too: a crate grenade's throw)
	}

	// don't move while reloading unless we see an enemy
	// (Loner-Strike: or someone's shooting at it)
	if (IsReloading() && !m_isEnemyVisible && (!LsFight() || IsAtHidingSpot()))
	{
		ResetStuckMonitor();
		ClearMovement();
	}

	// if we get too far ahead of the hostages we are escorting, wait for them
	if (!IsAttacking() && m_inhibitWaitingForHostageTimer.IsElapsed())
	{
		const float waitForHostageRange = 500.0f;
		if (GetTask() == RESCUE_HOSTAGES && GetRangeToFarthestEscortedHostage() > waitForHostageRange)
		{
			if (!m_isWaitingForHostage)
			{
				// just started waiting
				m_isWaitingForHostage = true;
				m_waitForHostageTimer.Start(10.0f);
			}
			else
			{
				// we've been waiting
				if (m_waitForHostageTimer.IsElapsed())
				{
					// give up waiting for awhile
					m_isWaitingForHostage = false;
					m_inhibitWaitingForHostageTimer.Start(3.0f);
				}
				else
				{
					// keep waiting
					ResetStuckMonitor();
					ClearMovement();
				}
			}
		}
	}

	// remember our prior safe time status
	m_wasSafe = IsSafe();
}
