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

// Fire our active weapon towards our current enemy
// NOTE: Aiming our weapon is handled in RunBotUpkeep()
void CCSBot::FireWeaponAtEnemy()
{
	CBasePlayer *pEnemy = GetEnemy();
	m_lsZpNoFire = 1;	// (bot_ls_trace: why it didn't fire this think - set below)
	if (!pEnemy)
	{
		StopRapidFire();
		return;
	}

	// Loner-Strike: spawn-protected (can't be hurt yet): the patient, better players hold fire
	// till it wears off; newer and trigger-happy ones shoot at the glow anyway
	// (but not a practice bot told to fight back: practice's god tool is the person's, not a spawn's glow)
	if (LsFight() && pEnemy->pev->takedamage == DAMAGE_NO && LsTrait(80) < 0.15f + 0.7f * LsSkill() - 0.3f * (LsAggro() - 0.5f)
		&& !(LS_PRAC && LsPracFightsBack(this)))
	{
		m_lsZpNoFire = 2;
		StopRapidFire();
		return;
	}

	// Loner-Strike: a grenade kept out in a fight (Gun Game's grenade level) is thrown by the
	// update's arc, not fired at them flat
	if (LsFight() && IsUsingGrenade())
		return;

	if (IsUsingSniperRifle())
	{
		// if we're using a sniper rifle, don't fire until we are standing still, are zoomed in, and not rapidly moving our view
		if (!IsNotMoving())
		{
			m_lsZpNoFire = 3;
			return;
		}
		// (Loner-Strike: nor till the crosshair's on them and not on the wall in front - cs_bot_ls_snipe.cpp)
		if (LsSnipeHoldFire())
		{
			m_lsZpNoFire = 3;
			return;
		}
	}

	m_lsZpNoFire = gpGlobals->time <= m_fireWeaponTimestamp ? 4 : 5;
	if (gpGlobals->time > m_fireWeaponTimestamp && GetTimeSinceAcquiredCurrentEnemy() >= GetProfile()->GetAttackDelay() && GetTimeSinceAcquiredCurrentEnemy() >= GetSurpriseDelay())
	{
		m_lsZpNoFire = 6;
		ClearSurpriseDelay();

		// Loner-Strike: a shotgun loads a shell at a time and fires with what's in it, as a
		// player does mid-reload: a good one shoots with one in, a newer one waits for a few
		bool lsShells = false;
		if (LsFight())
		{
			CBasePlayerWeapon *pGun = GetActiveWeapon();
			if (pGun && (pGun->m_iId == WEAPON_M3 || pGun->m_iId == WEAPON_XM1014) && pGun->m_fInSpecialReload && !pGun->m_fInReload)
				lsShells = pGun->m_iClip >= (LsSkill() > 0.4f ? 1 : 3);
		}

		if (!(IsRecognizedEnemyProtectedByShield() && IsPlayerFacingMe(pEnemy))		// dont shoot at enemies behind shields
			&& (!IsActiveWeaponReloading() || lsShells)
			&& !IsActiveWeaponClipEmpty()
			&& IsEnemyVisible())
		{
			// we have a clear shot - pull trigger if we are aiming at enemy
			Vector2D toAimSpot = (m_aimSpot - pev->origin).Make2D();
			float rangeToEnemy = toAimSpot.NormalizeInPlace();

			// (Loner-Strike: a translocator or a hook in hand isn't for shooting: the gun comes out)
			if (LsCustomNotAGun(m_pActiveItem))
			{
				m_lsZpNoFire = 9;
				EquipBestWeapon(true);
				return;
			}
			// (Loner-Strike: its own custom explosive would catch it too: no shot this close)
			if (LsCustomTooClose(rangeToEnemy))
			{
				m_lsZpNoFire = 9;
				return;
			}

			const real_t halfPI = (M_PI / 180.0f);
			real_t yaw = pev->v_angle[YAW] * halfPI;

			Vector2D dir(Q_cos(yaw), Q_sin(yaw));
			real_t onTarget = DotProduct(toAimSpot, dir);

			// aim more precisely with a sniper rifle
			// because rifles' bullets spray, dont have to be very precise
			// (Loner-Strike bot_ls_human 128, the very top: a pro pulls the trigger with the crosshair on the body, not on
			// the way there - the top bots fired 9-15 rifle shots a kill, the first hit coming 0.4-1 s after the first shot)
			real_t halfSize = (IsUsingSniperRifle()) ? HalfHumanWidth : 2.0f * HalfHumanWidth;
			if (LsFight() && !IsUsingSniperRifle() && !IsUsingKnife() && LsHuman(LSH_AIM))
				halfSize *= 1.0f - 0.55f * LsHumanTop();

			// aiming tolerance depends on how close the target is - closer targets subtend larger angles
			real_t aimTolerance = Q_cos(Q_atan(halfSize / rangeToEnemy));

			m_lsZpNoFire = 7;
			if (onTarget > aimTolerance)
			{
				m_lsZpNoFire = 8;
				bool doAttack;

				// if friendly fire is on, don't fire if a teammate is blocking our line of fire
				if (TheCSBots()->AllowFriendlyFireDamage())
				{
					if (IsFriendInLineOfFire())
						doAttack = false;
					else
						doAttack = true;
				}
				else
				{
					// fire freely
					doAttack = true;
				}

				if (doAttack)
				{
					m_lsZpNoFire = 0;
					// if we are using a knife, only swing it if we're close
					// (Loner-Strike: a Hide and Seek seeker stabs, the way they play it - the mode takes the
					// slash away for a few rounds, making it a stab that doesn't reach, and a slash barely
					// scratches a hider in armor - and only once it's close enough for one to land: a stab
					// swung at 75 missed, and the second after it was his to run in)
					// (and with the crosshair down on him, not only his way: the aim check is sideways only, and a stab
					// started before the view came down to a hider crouched at its feet went over him - most of the
					// stabs at one tucked in a corner missed)
					Vector lsTo = pEnemy->pev->origin - GetGunPosition();
					float lsWantPitch = -UTIL_VecToAngles(lsTo).x;
					if (lsWantPitch < -180.0f)
						lsWantPitch += 360.0f;
					if (lsWantPitch > 180.0f)
						lsWantPitch -= 360.0f;
					bool lsPitchOk = Q_fabs(lsWantPitch - (pev->v_angle.x + pev->punchangle.x)) < 12.0f;
					if (IsUsingKnife() && LsHnsOn() && m_iTeam == CT)
					{
						// (and on its level: the range here is flat - a hider straight above, at the top of a ladder or on a
						// roof, was "in range" from its foot, and the seeker stood there stabbing up for the rest of the round)
						if (rangeToEnemy < 46.0f && Q_fabs(pEnemy->pev->origin.z - pev->origin.z) < 48.0f && (lsPitchOk || pEnemy->pev->velocity.Length2D() > 60.0f))
						{
							ForceRun(5.0f);
							SecondaryAttack();
							// (bot_ls_trace: each stab, to see why some don't land - only one that goes, the knife ready)
							CBasePlayerWeapon *pKnife = GetActiveWeapon();
							if (cv_bot_ls_trace.value > 0.0f && pKnife && pKnife->m_flNextSecondaryAttack <= 0.0f)
							{
								char note[160];
								Q_snprintf(note, sizeof(note), "hns stab e=%d r=%.0f dz=%.0f duck=%d hspd=%.0f pitch=%.0f hp=%.0f", pEnemy->entindex(), rangeToEnemy,
									pEnemy->pev->origin.z - pev->origin.z, (pEnemy->pev->flags & FL_DUCKING) ? 1 : 0, pEnemy->pev->velocity.Length2D(),
									pev->v_angle.x, pEnemy->pev->health);
								LsTraceNote(note);
							}
						}
					}
					else if (IsUsingKnife())
					{
						const float knifeRange = 75.0f; // 50.0f
						if (rangeToEnemy < knifeRange)
						{
							// since we've given ourselves away - run!
							ForceRun(5.0f);

							// if our prey is facing away, backstab him!
							if (!IsPlayerFacingMe(pEnemy))
							{
								SecondaryAttack();
							}
							else
							{
								// randomly choose primary and secondary attacks with knife
								const float knifeStabChance = 33.3f;
								if (RANDOM_FLOAT(0, 100) < knifeStabChance)
									SecondaryAttack();
								else
									PrimaryAttack();
							}
						}
					}
					else
					{
						LsShotTag("attack");
						PrimaryAttack();
						// (Loner-Strike bot_ls_human 32: the quick-switch after an AWP shot - LsHumanQuirks)
						if (IsUsingAWP() && LsHuman(LSH_QUIRKS))
							m_lsqAwpAt = gpGlobals->time;
						// (Loner-Strike: ten shots and nothing hit: rattled a moment)
						if (LsFight() && ++m_lsShotsNoHit >= 10)
						{
							m_lsShotsNoHit = 0;
							m_lsWhiffUntil = gpGlobals->time + 3.0f;
						}
					}
				}

				if (IsUsingPistol())
				{
					// high-skill bots fire their pistols quickly at close range
					// (Loner-Strike: up close; further out they tap like players do)
					const float closePistolRange = LsFight() ? 700.0f : 999999.9f;
					if (GetProfile()->GetSkill() > 0.75f && rangeToEnemy < closePistolRange)
					{
						StartRapidFire();

						// fire as fast as possible
						m_fireWeaponTimestamp = 0.0f;
					}
					else
					{
						// fire somewhat quickly
						m_fireWeaponTimestamp = RANDOM_FLOAT(0.15f, 0.4f);
					}
				}
				// not using a pistol
				else
				{
					// (Loner-Strike: a Zombie Plague human holds the trigger down on a zombie at any
					// normal range - a damage sponge with thousands of health, and the burst's pause
					// is what lets it reach the camp; bursts only a really long way off)
					// (Zombie Escape: zombies come at 400-800 while the humans are on the move, and it's hits that push them
					// back - a held trigger's recoil climbed off them, 1 shot in 6 landed: bursts past close range)
					const float sprayRange = (LsFight() && LsZpOn() && !LsZpZombie()) ? (LsZeOn() ? 350.0f : 1100.0f) : 400.0f;
					if (GetProfile()->GetSkill() < 0.5f || rangeToEnemy < sprayRange || IsUsingMachinegun())
					{
						// spray 'n pray if enemy is close, or we're not that good, or we're using the big machinegun
						m_fireWeaponTimestamp = 0.0f;
					}
					else
					{
						const float distantTargetRange = 800.0f;
						// (Loner-Strike bot_ls_human 1: short bursts with a stop between, as people shoot, not one tap and a wait)
						if (LsHuman(LSH_BURST) && !IsUsingSniperRifle() && !IsUsingShotgun())
							m_fireWeaponTimestamp = LsHumanBurstDelay(rangeToEnemy);
						else if (!IsUsingSniperRifle() && rangeToEnemy > distantTargetRange)
						{
							// if very far away, fire slowly for better accuracy
							m_fireWeaponTimestamp = RANDOM_FLOAT(0.3f, 0.7f);
						}
						else
						{
							// fire short bursts for accuracy
							m_fireWeaponTimestamp = RANDOM_FLOAT(0.15f, 0.5f); // 0.15f, 0.25f
						}
					}
				}

				// (Loner-Strike: a custom weapon's own pace: semi and pump tapped, a burst let go)
				{
					float lsDelay = LsCustomFireDelay(rangeToEnemy);
					if (lsDelay >= 0.0f)
						m_fireWeaponTimestamp = lsDelay;
				}

				// subtract system latency
				m_fireWeaponTimestamp -= g_flBotFullThinkInterval;
				m_fireWeaponTimestamp += gpGlobals->time;
			}
		}
	}
}

// Set the current aim offset using given accuracy (1.0 = perfect aim, 0.0f = terrible aim)
void CCSBot::SetAimOffset(float accuracy)
{
	// if our accuracy is less than perfect, it will improve as we "focus in" while not rotating our view
	if (accuracy < 1.0f)
	{
		// if we moved our view, reset our "focus" mechanism
		if (IsViewMoving(100.0f))
		{
			m_aimSpreadTimestamp = gpGlobals->time;
		}

		// focusTime is the time it takes for a bot to "focus in" for very good aim, from 2 to 5 seconds
		const float focusTime = Q_max(5.0f * (1.0f - accuracy), 2.0f);

		float focusInterval = gpGlobals->time - m_aimSpreadTimestamp;
		float focusAccuracy = focusInterval / focusTime;

		// limit how much "focus" will help
		const float maxFocusAccuracy = 0.75f;

		if (focusAccuracy > maxFocusAccuracy)
			focusAccuracy = maxFocusAccuracy;

		accuracy = Q_max(accuracy, focusAccuracy);
	}

	PrintIfWatched("Accuracy = %4.3f\n", accuracy);

	float range = (m_lastEnemyPosition - pev->origin).Length();
	// (Loner-Strike: between a sniper's shots, the scope it's about to look down again - worked out from the
	// bare view while the bolt came back, the next shot was aimed more than twice as wildly as a scoped one)
	int fov = (LsFight() && m_bResumeZoom && LsSkill() > 0.4f && LsScopeHelp() > 0.0f) ? m_iLastZoom : m_iFOV;
	const real_t maxOffset = range * (real_t(fov) / DEFAULT_FOV) * 0.1;
	float error = maxOffset * (1 - accuracy);
	// (Loner-Strike: a Zombie Plague human on a zombie running straight at it - no strafing,
	// no peeking, the easiest shot there is: people hit it a lot more than a player dodging.
	// The error was tuned for human targets: our humans hit a third of their shots and never
	// killed the first zombie)
	if (LsFight() && LsZpOn() && !LsZpZombie() && GetEnemy() && LsZpSide(GetEnemy()->entindex()) == LS_ZP_ZOMBIE)
	{
		Vector vel = GetEnemy()->pev->velocity;
		Vector to = pev->origin - GetEnemy()->pev->origin;
		to.z = vel.z = 0.0f;
		float speed = vel.Length();
		float lateral = speed > 1.0f && to.Length() > 1.0f ? Q_fabs(CrossProduct(vel / speed, to.Normalize()).z) : 0.0f;
		error *= 0.4f + 0.4f * lateral;
	}

	// (Loner-Strike: from a moving vehicle, or at someone in one - bot_ls_vcombat)
	error *= LsVehAimMul(this);

	// (Loner-Strike bot_ls_human 128: a steadier hand on the target - real kills took 0.6 s and 5 shots from the first,
	// these bots' 1.5-2 s and 7-10; the error box two thirds the size)
	if (LsHuman(LSH_AIM))
		error *= 1.0f - 0.35f * LsHumanPro();

	m_aimOffsetGoal[0] = RANDOM_FLOAT(-error, error);
	m_aimOffsetGoal[1] = RANDOM_FLOAT(-error, error);
	m_aimOffsetGoal[2] = RANDOM_FLOAT(-error, error);

	// define time when aim offset will automatically be updated
	m_aimOffsetTimestamp = gpGlobals->time + RANDOM_FLOAT(0.25f, 1.0f);
}

// Wiggle aim error based on GetProfile()->GetSkill()
void CCSBot::UpdateAimOffset()
{
	if (gpGlobals->time >= m_aimOffsetTimestamp)
	{
		SetAimOffset(GetProfile()->GetSkill());
	}

	// move current offset towards goal offset
	Vector d = m_aimOffsetGoal - m_aimOffset;
	const float stiffness = 0.1f;

	m_aimOffset.x += stiffness * d.x;
	m_aimOffset.y += stiffness * d.y;
	m_aimOffset.z += stiffness * d.z;
}

// Change our zoom level to be appropriate for the given range.
// Return true if the zoom level changed.
bool CCSBot::AdjustZoom(float range)
{
	bool adjustZoom = false;

	if (IsUsingSniperRifle())
	{
		// NOTE: This must be less than sniperMinRange in AttackState
		const float sniperZoomRange = 300.0f; //150.0f
		const float sniperFarZoomRange = 1500.0f;

		// if range is too close, don't zoom
		if (range <= sniperZoomRange)
		{
			// zoom out
			if (GetZoomLevel() != NO_ZOOM)
			{
				adjustZoom = true;
			}
		}
		else if (range < sniperFarZoomRange)
		{
			// maintain low zoom
			if (GetZoomLevel() != LOW_ZOOM)
			{
				adjustZoom = true;
			}
		}
		else
		{
			// maintain high zoom
			if (GetZoomLevel() != HIGH_ZOOM)
			{
				adjustZoom = true;
			}
		}
	}
	else
	{
		// zoom out
		if (GetZoomLevel() != NO_ZOOM)
		{
			adjustZoom = true;
		}
	}

	if (adjustZoom)
	{
		SecondaryAttack();
	}

	return adjustZoom;
}

// Return true if the given weapon is a sniper rifle
bool isSniperRifle(CBasePlayerItem *item)
{
	switch (item->m_iId)
	{
	case WEAPON_SCOUT:
	case WEAPON_SG550:
	case WEAPON_AWP:
	case WEAPON_G3SG1:
		return true;

	default:
		return false;
	}
}

bool CCSBot::IsUsingAWP() const
{
	// (Loner-Strike: a custom sniper that kills in one body shot plays as the AWP)
	if (const LsCustomWeapon *c = LsHeldCustom())
		return c->cls == 4 && c->dmg >= 100.0f;
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (pCurrentWeapon && pCurrentWeapon->m_iId == WEAPON_AWP)
		return true;

	return false;
}

// Returns true if we are using a weapon with a removable silencer
bool CCSBot::DoesActiveWeaponHaveSilencer() const
{
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (!pCurrentWeapon)
		return false;

	if (pCurrentWeapon->m_iId == WEAPON_M4A1 || pCurrentWeapon->m_iId == WEAPON_USP)
		return true;

	return false;
}

// Return true if we are using a sniper rifle
bool CCSBot::IsUsingSniperRifle() const
{
	// (Loner-Strike: a custom weapon is the kind it was made as, whatever its base)
	if (const LsCustomWeapon *c = LsHeldCustom())
		return c->cls == 4;
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (pCurrentWeapon && isSniperRifle(pCurrentWeapon))
		return true;

	return false;
}

// Return true if we have a sniper rifle in our inventory
bool CCSBot::IsSniper() const
{
	auto sniperItem = this->ForEachItem([](CBasePlayerItem *pItem) {
		return isSniperRifle(pItem);
	});

	return sniperItem ? true : false;
}

// Return true if we are actively sniping (moving to sniper spot or settled in)
bool CCSBot::IsSniping() const
{
	if (GetTask() == MOVE_TO_SNIPER_SPOT || GetTask() == SNIPING)
		return true;

	return false;
}

// Return true if we are using a shotgun
bool CCSBot::IsUsingShotgun() const
{
	if (const LsCustomWeapon *c = LsHeldCustom())
		return c->cls == 2;
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (!pCurrentWeapon)
		return false;

	if (pCurrentWeapon->m_iId == WEAPON_XM1014 || pCurrentWeapon->m_iId == WEAPON_M3)
		return true;

	return false;
}

// Returns true if using the big 'ol machinegun
bool CCSBot::IsUsingMachinegun() const
{
	if (const LsCustomWeapon *c = LsHeldCustom())
		return c->cls == 5;
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (pCurrentWeapon && pCurrentWeapon->m_iId == WEAPON_M249)
		return true;

	return false;
}

// Return true if primary weapon doesn't exist or is totally out of ammo
bool CCSBot::IsPrimaryWeaponEmpty() const
{
	CBasePlayerWeapon *pCurrentWeapon = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
	if (!pCurrentWeapon)
		return true;

	// check if gun has any ammo left
	if (HasAnyAmmo(pCurrentWeapon))
		return false;

	return true;
}

// Return true if pistol doesn't exist or is totally out of ammo
bool CCSBot::IsPistolEmpty() const
{
	CBasePlayerWeapon *pCurrentWeapon = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PISTOL_SLOT]);
	if (!pCurrentWeapon)
		return true;

	// check if gun has any ammo left
	if (HasAnyAmmo(pCurrentWeapon))
	{
		return false;
	}

	return true;
}

// Equip the given item
bool CCSBot::DoEquip(CBasePlayerWeapon *pWeapon)
{
	if (!pWeapon)
		return false;

	// (Loner-Strike: locked to a gun - weaponlock - or the knife for a race or duel: nothing else)
	CBasePlayerItem *pLsLock = LsStuntLockItem();
	if (pLsLock && pLsLock != pWeapon)
		return false;

#ifdef REGAMEDLL_FIXES
	if (GetProfile()->GetSkill() > 0.4f && pev->waterlevel == 3 && (pWeapon->iFlags() & ITEM_FLAG_NOFIREUNDERWATER))
		return false;
#endif

	// check if weapon has any ammo left
	if (!HasAnyAmmo(pWeapon))
		return false;

	// equip it
	SelectItem(STRING(pWeapon->pev->classname));
	m_equipTimer.Start();

	return true;
}

// throttle how often equipping is allowed
const float minEquipInterval = 5.0f;

// Equip the best weapon we are carrying that has ammo
void CCSBot::EquipBestWeapon(bool mustEquip)
{
	// (Loner-Strike: a plugin wants the knife out - ls_bot knifeonly)
	if (LsApiKnifeOnly(this))
	{
		EquipKnife();
		return;
	}
	// (Loner-Strike: locked to a kind of gun - ls_bot weaponlock - or the knife for a race / duel)
	if (CBasePlayerItem *pLock = LsStuntLockItem())
	{
		if (m_pActiveItem != pLock)
			SelectItem(STRING(pLock->pev->classname));
		return;
	}

	// (Loner-Strike: flying at somebody with the knife, cs_bot_ls_airmove.cpp)
	if (LsAirKnife(this))
	{
		EquipKnife();
		return;
	}
	// (Loner-Strike bot_ls_human 32: the knife out on the run on purpose - a routine equip leaves it, LsHumanQuirks puts
	// the gun back)
	if (!mustEquip && m_lsqKnife && IsUsingKnife() && LsHuman(LSH_QUIRKS))
		return;

	// throttle how often equipping is allowed
	// (Loner-Strike: caught with a knife or grenade out near an enemy, the gun comes out fast)
	float interval = (LsFight() && (IsUsingKnife() || IsUsingGrenade()) && GetTimeSinceLastSawEnemy() < 5.0f) ? 0.5f : minEquipInterval;
	if (!mustEquip && m_equipTimer.GetElapsedTime() < interval)
		return;

	CBasePlayerWeapon *pPrimary = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
	// (Loner-Strike: a utility or movement custom weapon - a translocator, a hook - isn't fought with)
	if (pPrimary && LsCustomNotAGun(pPrimary))
		pPrimary = nullptr;
	if (pPrimary)
	{
		WeaponClassType weaponClass = WeaponIDToWeaponClass(pPrimary->m_iId);

		if ((TheCSBots()->AllowShotguns() && weaponClass == WEAPONCLASS_SHOTGUN)
			|| (TheCSBots()->AllowMachineGuns() && weaponClass == WEAPONCLASS_MACHINEGUN)
			|| (TheCSBots()->AllowRifles() && weaponClass == WEAPONCLASS_RIFLE)
			|| (TheCSBots()->AllowSnipers() && weaponClass == WEAPONCLASS_SNIPERRIFLE)
			|| (TheCSBots()->AllowSubMachineGuns() && weaponClass == WEAPONCLASS_SUBMACHINEGUN)
			|| (TheCSBots()->AllowTacticalShield() && pPrimary->m_iId == WEAPON_SHIELDGUN))
		{
			if (DoEquip(pPrimary))
				return;
		}
	}

	if (TheCSBots()->AllowPistols() && !LsCustomNotAGun(m_rgpPlayerItems[PISTOL_SLOT]))
	{
		if (DoEquip(static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PISTOL_SLOT])))
			return;
	}

	// always have a knife
	EquipKnife();
}

// Equip our pistol
void CCSBot::EquipPistol()
{
	// throttle how often equipping is allowed
	if (m_equipTimer.GetElapsedTime() < minEquipInterval)
		return;

	if (TheCSBots()->AllowPistols() && !IsUsingPistol() && !LsCustomNotAGun(m_rgpPlayerItems[PISTOL_SLOT]))
	{
		CBasePlayerWeapon *pistol = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PISTOL_SLOT]);
		DoEquip(pistol);
	}
}

// Equip the knife
void CCSBot::EquipKnife()
{
	// (Loner-Strike: locked to a gun - ls_bot weaponlock: not the knife)
	CBasePlayerItem *pLsLock = LsStuntLockItem();
	if (pLsLock && pLsLock != m_rgpPlayerItems[KNIFE_SLOT])
		return;
	if (!IsUsingKnife())
	{
		CBasePlayerWeapon *pKnife = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[KNIFE_SLOT]);
		if (pKnife)
		{
			SelectItem(STRING(pKnife->pev->classname));
		}
	}
}

// Return true if we have a grenade in our inventory
bool CCSBot::HasGrenade() const
{
	CBasePlayerWeapon *pGrenade = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[GRENADE_SLOT]);
	return pGrenade != nullptr;
}

// Equip a grenade, return false if we cant
bool CCSBot::EquipGrenade(bool noSmoke)
{
	// (Loner-Strike: locked to a gun, a race or a duel: no grenades)
	if (LsStuntLockItem())
		return false;

	// (Loner-Strike: told to save them - but for a mode of nothing but grenades)
	if (LsApiNoNades(this) && !LsNadeOnly())
		return false;

	// snipers don't use grenades
	if (IsSniper())
		return false;

	if (IsUsingGrenade())
		return true;

	if (HasGrenade())
	{
		CBasePlayerWeapon *pGrenade = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[GRENADE_SLOT]);
		if (pGrenade)
		{
			if (noSmoke && pGrenade->m_iId == WEAPON_SMOKEGRENADE)
				return false;

			SelectItem(STRING(pGrenade->pev->classname));
			return true;
		}
	}

	return false;
}

// Returns true if we have knife equipped
bool CCSBot::IsUsingKnife() const
{
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (pCurrentWeapon && pCurrentWeapon->m_iId == WEAPON_KNIFE)
		return true;

	return false;
}

// Returns true if we have pistol equipped
bool CCSBot::IsUsingPistol() const
{
	if (const LsCustomWeapon *c = LsHeldCustom())
		return c->cls == 0;
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (pCurrentWeapon && pCurrentWeapon->IsPistol())
		return true;

	return false;
}

// Returns true if we have a grenade equipped
bool CCSBot::IsUsingGrenade() const
{
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();

	if (!pCurrentWeapon)
		return false;

	if (pCurrentWeapon->m_iId == WEAPON_SMOKEGRENADE
		|| pCurrentWeapon->m_iId == WEAPON_FLASHBANG
		|| pCurrentWeapon->m_iId == WEAPON_HEGRENADE)
		return true;

	return false;
}

bool CCSBot::IsUsingHEGrenade() const
{
	CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
	if (pCurrentWeapon && pCurrentWeapon->m_iId == WEAPON_HEGRENADE)
		return true;

	return false;
}

// Begin the process of throwing the grenade
void CCSBot::ThrowGrenade(const Vector *target)
{
	if (IsUsingGrenade() && !m_isWaitingToTossGrenade)
	{
		const float angleTolerance = 1.0f;

		SetLookAt("GrenadeThrow", target, PRIORITY_UNINTERRUPTABLE, 3.0f, false, angleTolerance);

		m_isWaitingToTossGrenade = true;
		m_tossGrenadeTimer.Start(3.0f);
	}
}

// Find spot to throw grenade ahead of us and "around the corner" along our path
bool CCSBot::FindGrenadeTossPathTarget(Vector *pos)
{
	if (!HasPath())
		return false;

	// find farthest point we can see on the path
	int i;
	for (i = m_pathIndex; i < m_pathLength; i++)
	{
		if (!FVisible(m_path[i].pos + Vector(0, 0, HalfHumanHeight)))
			break;
	}

	if (i == m_pathIndex)
		return false;

	// find exact spot where we lose sight
	Vector dir = m_path[i].pos - m_path[i - 1].pos;
	float length = dir.NormalizeInPlace();

	const float inc = 25.0f;
	Vector p;
	Vector visibleSpot = m_path[i - 1].pos;
	for (float t = 0.0f; t < length; t += inc)
	{
		p = m_path[i - 1].pos + t * dir;
		p.z += HalfHumanHeight;

		if (!FVisible(p))
			break;

		visibleSpot = p;
	}

	// massage the location a bit
	visibleSpot.z += 10.0f;

	const float bufferRange = 50.0f;
	TraceResult result;
	Vector check;

	// check +X
	check = visibleSpot + Vector(999.9f, 0, 0);
	UTIL_TraceLine(visibleSpot, check, dont_ignore_monsters, ignore_glass, ENT(pev), &result);

	if (result.flFraction < 1.0f)
	{
		float range = result.vecEndPos.x - visibleSpot.x;
		if (range < bufferRange)
		{
			visibleSpot.x = result.vecEndPos.x - bufferRange;
		}
	}

	// check -X
	check = visibleSpot + Vector(-999.9f, 0, 0);
	UTIL_TraceLine(visibleSpot, check, dont_ignore_monsters, ignore_glass, ENT(pev), &result);

	if (result.flFraction < 1.0f)
	{
		float range = visibleSpot.x - result.vecEndPos.x;
		if (range < bufferRange)
		{
			visibleSpot.x = result.vecEndPos.x + bufferRange;
		}
	}

	// check +Y
	check = visibleSpot + Vector(0, 999.9f, 0);
	UTIL_TraceLine(visibleSpot, check, dont_ignore_monsters, ignore_glass, ENT(pev), &result);

	if (result.flFraction < 1.0f)
	{
		float range = result.vecEndPos.y - visibleSpot.y;
		if (range < bufferRange)
		{
			visibleSpot.y = result.vecEndPos.y - bufferRange;
		}
	}

	// check -Y
	check = visibleSpot + Vector(0, -999.9f, 0);
	UTIL_TraceLine(visibleSpot, check, dont_ignore_monsters, ignore_glass, ENT(pev), &result);

	if (result.flFraction < 1.0f)
	{
		float range = visibleSpot.y - result.vecEndPos.y;
		if (range < bufferRange)
		{
			visibleSpot.y = result.vecEndPos.y + bufferRange;
		}
	}

	*pos = visibleSpot;
	return true;
}

// Reload our weapon if we must
void CCSBot::ReloadCheck()
{
	// (Loner-Strike: a plugin said no reloading - ls_bot noreload)
	if (LsApiNoReload(this))
		return;

	// (Loner-Strike: the bot's own habit: sloppy ones reload after every kill)
	const float safeReloadWaitTime = LsFight() ? LsReloadWait() : 3.0f;
	const float reloadAmmoRatio = LsFight() ? LsReloadRatio() : 0.6f;

	// (Loner-Strike: Last Stand - the enemies are creatures, not players: reloads staggered along
	// the defenders while they fight, cs_bot_ls_modes.cpp)
	if (LsLastStand() && !IsDefusingBomb() && LsLstReload())
		return;

	// don't bother to reload if there are no enemies left
	// (Loner-Strike: people do anyway, by habit, once the round's won)
	if (GetEnemiesRemaining() == 0)
	{
		if (LsFight() && TheCSBots()->IsRoundOver() && m_lsWinReloadRound != LsRoundSerial() && !IsActiveWeaponReloading()
			&& GetActiveWeapon() && !IsUsingKnife() && !IsUsingGrenade() && GetActiveWeaponAmmoRatio() <= reloadAmmoRatio)
		{
			m_lsWinReloadRound = LsRoundSerial();
			Reload();
		}
		return;
	}

	if (IsDefusingBomb() || IsActiveWeaponReloading())
		return;

	// (Loner-Strike: Zombie Plague, a human - reloads staggered with its holdout, the pistol with
	// one close)
	if (LsFight() && LsZpReload())
		return;

	if (IsActiveWeaponClipEmpty())
	{
		// high-skill players switch to pistol instead of reloading during combat
		// (Loner-Strike: when the enemy's close enough for a pistol to matter - far off, a reload
		// behind cover is better - and mid-level players do it some of the time)
		bool lsSwitch = GetProfile()->GetSkill() > 0.5f && IsAttacking();
		if (LsFight() && IsAttacking())
		{
			CBasePlayer *pFoe = GetEnemy();
			float range = pFoe ? float((pFoe->pev->origin - pev->origin).Length()) : 9999.0f;
			float skill = LsSkill();
			lsSwitch = range < 1300.0f && (skill > 0.5f || (skill > 0.3f && RANDOM_FLOAT(0.0f, 1.0f) < 0.4f));
		}
		if (lsSwitch)
		{
			if (!GetActiveWeapon()->IsPistol() && !IsPistolEmpty())
			{
				// switch to pistol instead of reloading
				EquipPistol();
				return;
			}
		}
	}
	else if (GetTimeSinceLastSawEnemy() > safeReloadWaitTime && GetActiveWeaponAmmoRatio() <= reloadAmmoRatio)
	{
		// high-skill players use all their ammo and switch to pistol instead of reloading during combat
		if (GetProfile()->GetSkill() > 0.5f && IsAttacking())
			return;
	}
	else
	{
		// do not need to reload
		return;
	}

	// don't reload the AWP until it is totally out of ammo
	if (IsUsingAWP() && !IsActiveWeaponClipEmpty())
		return;

	Reload();

	// move to cover to reload if there are enemies nearby
	// (Loner-Strike: in deathmatch people reload where they are, or on the move, and get on
	// with it; elsewhere fewer run off to hide, only straight after a fight, and they don't
	// sit there long after. Hiding at the same few safe spots kept teammates bunched up)
	// (and in Zombie Escape a human reloads on the run: hiding is standing where the zombie gets to it)
	if (GetNearbyEnemyCount() && !(LsFight() && LsSolo()) && !(LsZeOn() && !LsZpZombie()))
	{
		// avoid enemies while reloading (above 0.75 skill always hide to reload)
		// (Loner-Strike: by skill and personality: cs_bot_ls.cpp LsReloadCoverChance)
		const float hideChance = LsFight() ? 100.0f * LsReloadCoverChance() : 25.0f + 100.0f * GetProfile()->GetSkill();

		// (Loner-Strike: the one roll for this reload: the fight's own check doesn't roll again)
		if (LsFight())
			m_lsReloadRollAt = gpGlobals->time;
		if (!IsHiding() && RANDOM_FLOAT(0.0f, 100.0f) < hideChance)
		{
			// (Loner-Strike: the better ones count on someone still being about for longer)
			const float safeTime = LsFight() ? 2.0f + 2.0f * LsSkill() : 5.0f;
			if (GetTimeSinceLastSawEnemy() < safeTime && !LsZeCommitted())
			{
				PrintIfWatched("Retreating to a safe spot to reload!\n");
				// (Loner-Strike: the nearest spot out of their line, held while it reloads)
				if (LsFight() && !IsAttacking() && LsTakeCoverFrom(GetLastKnownEnemyPosition(), 0.0f, false, 2.5f))
				{
					LsWhy("reload-cover");
					return;
				}
				const Vector *spot = FindNearbyRetreatSpot(this, 1000.0f);
				if (spot)
				{
					// ignore enemies for a second to give us time to hide
					// reaching our hiding spot clears our disposition
					IgnoreEnemies(LsFight() ? 0.8f : 10.0f);

					Run();
					StandUp();
					Hide(spot, 0.0f);
					LsWhy("reload-hide");
					LsFallBack();	// Loner-Strike: eyes on the threat, not its back to it
				}
			}
		}
	}
}

// Silence/unsilence our weapon if we must
void CCSBot::SilencerCheck()
{
	// longer than reload check because reloading should take precedence
	const float safeSilencerWaitTime = 3.5f;

	if (IsDefusingBomb() || IsActiveWeaponReloading() || IsAttacking())
		return;

	// M4A1 and USP are the only weapons with removable silencers
	if (!DoesActiveWeaponHaveSilencer())
		return;

#ifdef REGAMEDLL_FIXES
	if (GetTimeSinceLastSawEnemy() < safeSilencerWaitTime)
		return;
#endif

	// don't touch the silencer if there are enemies nearby
	if (GetNearbyEnemyCount() == 0)
	{
		CBasePlayerWeapon *pCurrentWeapon = GetActiveWeapon();
		if (!pCurrentWeapon)
			return;

		bool isSilencerOn = (pCurrentWeapon->m_iWeaponState & (WPNSTATE_M4A1_SILENCED | WPNSTATE_USP_SILENCED)) != 0;

#ifndef REGAMEDLL_FIXES
		if (isSilencerOn != GetProfile()->PrefersSilencer() && !HasShield())
#else

		if (pCurrentWeapon->m_flNextSecondaryAttack >= gpGlobals->time)
			return;

		// equip silencer if we want to and we don't have a shield.
		if (isSilencerOn != (GetProfile()->PrefersSilencer() || GetProfile()->GetSkill() > 0.7f) && !HasShield())
#endif
		{
			PrintIfWatched("%s silencer!\n", (isSilencerOn) ? "Unequipping" : "Equipping");
			pCurrentWeapon->SecondaryAttack();
		}
	}
}

// Invoked when in contact with a CWeaponBox
void CCSBot::OnTouchingWeapon(CWeaponBox *box)
{
	auto pDroppedWeapon = box->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];

	// right now we only care about primary weapons on the ground
	if (pDroppedWeapon)
	{
		CBasePlayerWeapon *pWeapon = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);

		// if the gun on the ground is the same one we have, dont bother
		if (pWeapon && pWeapon->IsWeapon() && pDroppedWeapon->m_iId != pWeapon->m_iId)
		{
			// if we don't have a weapon preference, give up
			if (GetProfile()->HasPrimaryPreference())
			{
				// don't change weapons if we've seen enemies recently
				const float safeTime = 2.5f;
				if (GetTimeSinceLastSawEnemy() >= safeTime)
				{
					// we have a primary weapon - drop it if the one on the ground is better
					for (int i = 0; i < GetProfile()->GetWeaponPreferenceCount(); i++)
					{
						int prefID = GetProfile()->GetWeaponPreference(i);
						if (!IsPrimaryWeapon(prefID))
							continue;

						// if the gun we are using is more desirable, give up
						if (prefID == pWeapon->m_iId)
							break;

						if (prefID == pDroppedWeapon->m_iId)
						{
							// the gun on the ground is better than the one we have - drop our gun
							DropPrimary();
							break;
						}
					}
				}
			}
		}
	}
}

// Return true if a friend is in our weapon's way
// TODO: Check more rays for safety.
bool CCSBot::IsFriendInLineOfFire()
{
	LS_PROF("IsFriendInLineOfFire");
	if (CSGameRules()->IsFreeForAll())
		return false;

	UTIL_MakeVectors(pev->punchangle + pev->v_angle);

	// compute the unit vector along our view
	Vector aimDir = gpGlobals->v_forward;
	Vector target = GetGunPosition();

	// trace the bullet's path
	TraceResult result;
	UTIL_TraceLine(GetGunPosition(), target + 10000.0f * aimDir, dont_ignore_monsters, ignore_glass, ENT(pev), &result);

	if (result.pHit)
	{
		CBasePlayer *pVictim = CBasePlayer::Instance(result.pHit);
		if (pVictim && pVictim->IsPlayer() && pVictim->IsAlive())
		{
			if (BotRelationship(pVictim) == BOT_TEAMMATE)
				return true;
		}
	}

	return false;
}

// Return line-of-sight distance to obstacle along weapon fire ray
// TODO: Re-use this computation with IsFriendInLineOfFire()
float CCSBot::ComputeWeaponSightRange()
{
	UTIL_MakeVectors(pev->punchangle + pev->v_angle);

	// compute the unit vector along our view
	Vector aimDir = gpGlobals->v_forward;
	Vector target = GetGunPosition();

	// trace the bullet's path
	TraceResult result;
	UTIL_TraceLine(GetGunPosition(), target + 10000.0f * aimDir, dont_ignore_monsters, ignore_glass, ENT(pev), &result);

	return (GetGunPosition() - result.vecEndPos).Length();
}
