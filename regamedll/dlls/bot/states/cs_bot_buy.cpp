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

// Loner-Strike: a mode that lets players carry more grenades than stock (mp_ls_he_carry etc.,
// ls_modecvars.cpp - Last Stand's 3 HE): topped up after the usual buy, the HE (the one worth
// stacking) and whichever others it already took, while there's money to spare. The better
// players fill up more surely. At the stock limits nothing happens here
static void LsBuyNadeTopUp(CCSBot *me)
{
	if (!TheCSBots()->AllowGrenades() || !CSGameRules())
		return;
	// (a team round on a save or a force, or without a primary gun: the money's for the next round)
	int scenario = TheCSBots()->GetScenario();
	bool teamRound = scenario != CCSBotManager::SCENARIO_DEATHMATCH;
	if (teamRound && (!me->m_bHasPrimary || me->LsSavingMoney() || me->LsForcing()))
		return;
	struct Nade { WeaponIdType id; int ammo; const char *alias; int cost; };
	static const Nade nades[] =
	{
		{ WEAPON_HEGRENADE, AMMO_HEGRENADE, "hegren", HEGRENADE_PRICE },
		{ WEAPON_FLASHBANG, AMMO_FLASHBANG, "flash", FLASHBANG_PRICE },
		{ WEAPON_SMOKEGRENADE, AMMO_SMOKEGRENADE, "sgren", SMOKEGRENADE_PRICE },
	};
	int reserve = teamRound ? 500 : 0;
	float p = 0.55f + 0.4f * me->LsUtility();
	for (const Nade &n : nades)
	{
		int limit = LsNadeCarry(n.id);
		if (limit <= LsNadeCarryStock(n.id))
			continue;
		int have = me->AmmoInventory(n.ammo);
		if (have <= 0 && n.id != WEAPON_HEGRENADE)
			continue;
		while (have < limit && me->m_iAccount >= n.cost + reserve && RANDOM_FLOAT(0.0f, 1.0f) < p)
		{
			me->ClientCommand(n.alias);
			int now = me->AmmoInventory(n.ammo);
			if (now <= have)
				break;		// (not bought: out of the buy zone, the time's up, restricted)
			have = now;
		}
	}
}

bool HasDefaultPistol(CCSBot *me)
{
	CBasePlayerWeapon *pSecondary = static_cast<CBasePlayerWeapon *>(me->m_rgpPlayerItems[PISTOL_SLOT]);

	if (!pSecondary)
		return false;

	if (me->m_iTeam == TERRORIST && pSecondary->m_iId == WEAPON_GLOCK18)
		return true;

	if (me->m_iTeam == CT && pSecondary->m_iId == WEAPON_USP)
		return true;

	return false;
}

// Buy weapons, armor, etc.
void BuyState::OnEnter(CCSBot *me)
{
	m_retries = 0;
	m_prefRetries = 0;
	m_prefIndex = 0;

	m_doneBuying = false;
	m_lsPastFreezeAt = -1.0f;
	m_lsEquippedDone = false;
	m_lsCustomTried = false;
	m_lsAwpTried = false;
	m_isInitialDelay = true;

	// this will force us to stop holding live grenade
	me->EquipBestWeapon();

	m_buyDefuseKit = false;
	m_buyShield = false;

	if (me->m_iTeam == CT)
	{
		if (TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB)
		{
			// CT's sometimes buy defuse kits in the bomb scenario (except in career mode, where the player should defuse)
			if (!CSGameRules()->IsCareer())
			{
				const float buyDefuseKitChance = 50.0f;	// 100.0f * (me->GetProfile()->GetSkill() + 0.2f);
				if (RANDOM_FLOAT(0.0f, 100.0f) < buyDefuseKitChance)
				{
					m_buyDefuseKit = true;
				}
			}
		}

		// determine if we want a tactical shield
		if (!me->m_bHasPrimary && TheCSBots()->AllowTacticalShield())
		{
			if (me->m_iAccount > 2500)
			{
				if (me->m_iAccount < 4000)
					m_buyShield = (RANDOM_FLOAT(0, 100.0f) < 33.3f) ? true : false;
				else
					m_buyShield = (RANDOM_FLOAT(0, 100.0f) < 10.0f) ? true : false;
			}
		}
	}

	if (TheCSBots()->AllowGrenades())
	{
		m_buyGrenade = (RANDOM_FLOAT(0.0f, 100.0f) < 33.3f) ? true : false;
	}
	else
	{
		m_buyGrenade = false;
	}

	m_buyPistol = false;

	if (TheCSBots()->AllowPistols())
	{
		CBasePlayerWeapon *pSecondary = static_cast<CBasePlayerWeapon *>(me->m_rgpPlayerItems[PISTOL_SLOT]);

		// check if we have a pistol
		if (pSecondary)
		{
			// if we have our default pistol, think about buying a different one
			// (Loner-Strike: a custom weapon built on it isn't the default pistol, S-038, T-016)
			if (HasDefaultPistol(me) && !LsKeptCustomPistol(me))
			{
				// if everything other than pistols is disallowed, buy a pistol
				if (!TheCSBots()->AllowShotguns()
					&& !TheCSBots()->AllowSubMachineGuns()
					&& !TheCSBots()->AllowRifles()
					&& !TheCSBots()->AllowMachineGuns()
					&& !TheCSBots()->AllowTacticalShield()
					&& !TheCSBots()->AllowSnipers())
				{
					m_buyPistol = (RANDOM_FLOAT(0, 100) < 75.0f);
				}
				else if (me->m_iAccount < 1000)
				{
					// if we're low on cash, buy a pistol
					m_buyPistol = (RANDOM_FLOAT(0, 100) < 75.0f);
				}
				else
				{
					m_buyPistol = (RANDOM_FLOAT(0, 100) < 33.3f);
				}
			}
		}
		else
		{
			// we dont have a pistol - buy one
			m_buyPistol = true;
		}
	}

	// Loner-Strike: a custom pistol it keeps: never the random pistol over it
	if (LsKeptCustomPistol(me))
		m_buyPistol = false;

	// Loner-Strike: save, force or the usual buy this round (cs_bot_ls_nades.cpp)
	me->LsPlanBuy();
}

enum WeaponType
{
	PISTOL,
	SHOTGUN,
	SUB_MACHINE_GUN,
	RIFLE,
	MACHINE_GUN,
	SNIPER_RIFLE,
	GRENADE,
	NUM_WEAPON_TYPES,
};

struct BuyInfo
{
	WeaponType type;
	bool preferred; // more challenging bots prefer these weapons
	char *buyAlias; // the buy alias for this equipment
};

// These tables MUST be kept in sync with the CT and T buy aliases
BuyInfo primaryWeaponBuyInfoCT[MAX_BUY_WEAPON_PRIMARY] =
{
	{ SHOTGUN,          false, "m3"     }, // WEAPON_M3
	{ SHOTGUN,          false, "xm1014" }, // WEAPON_XM1014
	{ SUB_MACHINE_GUN,  false, "tmp"    }, // WEAPON_TMP
	{ SUB_MACHINE_GUN,  false, "mp5"    }, // WEAPON_MP5N
	{ SUB_MACHINE_GUN,  false, "ump45"  }, // WEAPON_UMP45
	{ SUB_MACHINE_GUN,  false, "p90"    }, // WEAPON_P90
	{ RIFLE,            true,  "famas"  }, // WEAPON_FAMAS
	{ SNIPER_RIFLE,     false, "scout"  }, // WEAPON_SCOUT
	{ RIFLE,            true,  "m4a1"   }, // WEAPON_M4A1
	{ RIFLE,            false, "aug"    }, // WEAPON_AUG
	{ SNIPER_RIFLE,     true,  "sg550"  }, // WEAPON_SG550
	{ SNIPER_RIFLE,     true,  "awp"    }, // WEAPON_AWP
	{ MACHINE_GUN,      false, "m249"   }, // WEAPON_M249
};

BuyInfo secondaryWeaponBuyInfoCT[MAX_BUY_WEAPON_SECONDARY] =
{
//	{ PISTOL, false, "glock"  },
//	{ PISTOL, false, "usp"    },
	{ PISTOL, true,  "p228"   },
	{ PISTOL, true,  "deagle" },
	{ PISTOL, true,  "fn57"   },
};

BuyInfo primaryWeaponBuyInfoT[MAX_BUY_WEAPON_PRIMARY] =
{
	{ SHOTGUN,          false, "m3"     }, // WEAPON_M3
	{ SHOTGUN,          false, "xm1014" }, // WEAPON_XM1014
	{ SUB_MACHINE_GUN,  false, "mac10"  }, // WEAPON_MAC10
	{ SUB_MACHINE_GUN,  false, "mp5"    }, // WEAPON_MP5N
	{ SUB_MACHINE_GUN,  false, "ump45"  }, // WEAPON_UMP45
	{ SUB_MACHINE_GUN,  false, "p90"    }, // WEAPON_P90
	{ RIFLE,            true,  "galil"  }, // WEAPON_GALIL
	{ RIFLE,            true,  "ak47"   }, // WEAPON_AK47
	{ SNIPER_RIFLE,     false, "scout"  }, // WEAPON_SCOUT
	{ RIFLE,            true,  "sg552"  }, // WEAPON_SG552
	{ SNIPER_RIFLE,     true,  "awp"    }, // WEAPON_AWP
	{ SNIPER_RIFLE,     true,  "g3sg1"  }, // WEAPON_G3SG1
	{ MACHINE_GUN,      false, "m249"   }, // WEAPON_M249
};

BuyInfo secondaryWeaponBuyInfoT[MAX_BUY_WEAPON_SECONDARY] =
{
//	{ PISTOL, false, "glock"  },
//	{ PISTOL, false, "usp"    },
	{ PISTOL, true,  "p228"   },
	{ PISTOL, true,  "deagle" },
	{ PISTOL, true,  "elites" },
};

// Given a weapon alias, return the kind of weapon it is
inline WeaponType GetWeaponType(const char *alias)
{
	int i;
	for (i = 0; i < MAX_BUY_WEAPON_PRIMARY; i++)
	{
		if (!Q_stricmp(alias, primaryWeaponBuyInfoCT[i].buyAlias))
			return primaryWeaponBuyInfoCT[i].type;

		if (!Q_stricmp(alias, primaryWeaponBuyInfoT[i].buyAlias))
			return primaryWeaponBuyInfoT[i].type;
	}

	for (i = 0; i < MAX_BUY_WEAPON_SECONDARY; i++)
	{
		if (!Q_stricmp(alias, secondaryWeaponBuyInfoCT[i].buyAlias))
			return secondaryWeaponBuyInfoCT[i].type;

		if (!Q_stricmp(alias, secondaryWeaponBuyInfoT[i].buyAlias))
			return secondaryWeaponBuyInfoT[i].type;
	}

	return NUM_WEAPON_TYPES;
}

void BuyState::OnUpdate(CCSBot *me)
{
	// Loner-Strike: no waiting in the shop when there's nothing to be had: a mode said so
	// (ls_mode nobuy 1: Battle Royale's knife start), or it's still here 8 s past the freeze time
	// - a bot that can buy is done a few seconds after it; one that isn't never would be
	if (LsModeNoBuy())
	{
		me->Idle();
		return;
	}
	if (!(CSGameRules()->IsMultiplayer() && CSGameRules()->IsFreezePeriod()))
	{
		if (m_lsPastFreezeAt < 0.0f)
			m_lsPastFreezeAt = gpGlobals->time;
		else if (gpGlobals->time - m_lsPastFreezeAt > 8.0f)
		{
			me->Idle();
			return;
		}
	}

	// wait for a Navigation Mesh
	if (!TheNavAreaList.size())
		return;

	// apparently we cant buy things in the first few seconds, so wait a bit
	if (m_isInitialDelay)
	{
		// (Loner-Strike: everyone at their own pace, not all on the same tick; in deathmatch
		// nobody stands about in spawn: the guns come from the mode)
		// (and a few always late: still in the shop a second or few after freeze time, as people are)
		float pace = me->LsBuyPace();
		float waitToBuyTime = LsSolo() ? 0.0f : LsFight() ? 0.5f + 2.5f * pace : 2.0f; // 0.25f;
		if (LsFight() && !LsSolo() && !LsMatch() && pace > 0.88f && !me->IsCarryingBomb() && CSGameRules()->IsFreezePeriod())
			waitToBuyTime = freezetime.value + 0.3f + 12.5f * (pace - 0.88f);	// (out by 1.8 s after freeze at most)
		if (gpGlobals->time - me->GetStateTimestamp() < waitToBuyTime)
			return;

		m_isInitialDelay = false;
		// (Loner-Strike: planned again now: a scrim calls the side's buy a moment after
		// the round starts, after OnEnter)
		me->LsPlanBuy();
		me->LsPlanGun();	// (a plan's wish)
	}

	// if we're done buying and still in the freeze period, wait
	if (m_doneBuying)
	{
		if (CSGameRules()->IsMultiplayer() && CSGameRules()->IsFreezePeriod())
		{
#ifdef REGAMEDLL_FIXES
			// make sure we're locked and loaded
			// (Loner-Strike: once, not every frame: a knife flick or weapon flicking in freeze
			// time would be undone the moment it started)
			if (!LsFight() || !m_lsEquippedDone)
			{
				me->EquipBestWeapon(MUST_EQUIP);
				me->Reload();
				m_lsEquippedDone = true;
			}
			me->ResetStuckMonitor();
#endif
			return;
		}

		me->Idle();

#ifdef REGAMEDLL_FIXES
		return;
#endif
	}

	// is the bot spawned outside of a buy zone?
	if (!(me->m_signals.GetState() & SIGNAL_BUY))
	{
		m_doneBuying = true;
		UTIL_DPrintf("%s bot spawned outside of a buy zone (%d, %d, %d)\n", (me->m_iTeam == CT) ? "CT" : "Terrorist", int(me->pev->origin.x), int(me->pev->origin.y), int(me->pev->origin.z));
		return;
	}

	// try to buy some weapons
	const float buyInterval = 0.2f; // 0.02f
	if (gpGlobals->time - me->GetStateTimestamp() > buyInterval)
	{
		me->m_stateTimestamp = gpGlobals->time;

		// Loner-Strike: a save round: a pistol at most, the money kept for the next
		if (me->LsSavingMoney())
		{
			me->LsBuyEco();
			m_doneBuying = true;
			return;
		}

		// Loner-Strike: the pistol round: everyone their own way (not all a vest)
		if (me->LsBuyPistolRound())
		{
			m_doneBuying = true;
			return;
		}

		// Loner-Strike: a custom weapon (Weapon Studio) the mode offers, when it's worth the money
		// to this bot: asked once a round; then its own favorites aren't bought over it
		if (!m_lsCustomTried)
		{
			m_lsCustomTried = true;
			if (me->LsBuyCustomWeapon())
				return;
		}
		// (a custom primary it holds: its favorites aren't bought over it. A custom pistol only keeps
		// its pistol favorites out: the walk below passes those over)
		if (m_prefIndex < 9999 && LsCustomWeaponOf(me->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]))
			m_prefIndex = 9999;
		const bool lsKeepPistol = LsKeptCustomPistol(me) != nullptr;

		bool isPreferredAllDisallowed = true;

		// Loner-Strike: the side's AWP (cs_bot_ls_snipe.cpp)
		if (m_prefIndex == 0 && m_prefRetries == 0 && !m_lsAwpTried)
		{
			m_lsAwpTried = true;
			if (me->LsBuyAwp())
			{
				m_prefIndex = 9999;	// (its favourites would buy over it)
				return;
			}
		}

		// try to buy our preferred weapons first
		if (m_prefIndex < me->GetProfile()->GetWeaponPreferenceCount())
		{
			// need to retry because sometimes first buy fails??
			const int maxPrefRetries = 2;
			if (m_prefRetries >= maxPrefRetries)
			{
				// try to buy next preferred weapon
				m_prefIndex++;
				m_prefRetries = 0;
				return;
			}

			int weaponPreference = me->GetProfile()->GetWeaponPreference(m_prefIndex);

			// Loner-Strike: a custom pistol it holds stays: a pistol favorite would buy over it (the next one)
			if (lsKeepPistol && weaponPreference != WEAPON_SHIELDGUN)
			{
				const char *alias = WeaponIDToAlias(weaponPreference);
				if (alias && GetWeaponType(alias) == PISTOL)
				{
					m_prefIndex++;
					m_prefRetries = 0;
					return;
				}
			}

			// Loner-Strike: the map's feel, for players who know it: on a close map a sniper
			// rifle is often passed over, on a long one an SMG or a shotgun (the next favourite
			// instead); decided once per favourite per round
			if (LsFight() && !LsSolo() && m_prefRetries == 0 && me->LsKnows(CCSBot::LSK_ECONOMY))
			{
				int lean = LsMapLean();
				const char *alias = WeaponIDToAlias(weaponPreference);
				WeaponType kind = alias ? GetWeaponType(alias) : PISTOL;
				bool skip = (lean < 0 && kind == SNIPER_RIFLE) || (lean > 0 && (kind == SUB_MACHINE_GUN || kind == SHOTGUN));
				if (skip && m_prefIndex + 1 < me->GetProfile()->GetWeaponPreferenceCount() && RANDOM_FLOAT(0.0f, 1.0f) < 0.55f)
				{
					m_prefIndex++;
					return;
				}
			}

			// don't buy it again if we still have one from last round
			CBasePlayerWeapon *pCurrentWeapon = me->GetActiveWeapon();
			if (pCurrentWeapon && pCurrentWeapon->m_iId == weaponPreference)
			{
				// done with buying preferred weapon
				m_prefIndex = 9999;
				return;
			}

			if (me->HasShield() && weaponPreference == WEAPON_SHIELDGUN)
			{
				// done with buying preferred weapon
				m_prefIndex = 9999;
				return;
			}

			const char *buyAlias = nullptr;
			if (weaponPreference == WEAPON_SHIELDGUN)
			{
				if (TheCSBots()->AllowTacticalShield())
					buyAlias = "shield";
			}
			else
			{
				buyAlias = WeaponIDToAlias(weaponPreference);
				WeaponType type = GetWeaponType(buyAlias);

				switch (type)
				{
				case PISTOL:
					if (!TheCSBots()->AllowPistols())
						buyAlias = nullptr;
					break;
				case SHOTGUN:
					if (!TheCSBots()->AllowShotguns())
						buyAlias = nullptr;
					break;
				case SUB_MACHINE_GUN:
					if (!TheCSBots()->AllowSubMachineGuns())
						buyAlias = nullptr;
					break;
				case RIFLE:
					if (!TheCSBots()->AllowRifles())
						buyAlias = nullptr;
					break;
				case MACHINE_GUN:
					if (!TheCSBots()->AllowMachineGuns())
						buyAlias = nullptr;
					break;
				case SNIPER_RIFLE:
					if (!TheCSBots()->AllowSnipers())
						buyAlias = nullptr;
					break;
				}
			}

			if (buyAlias)
			{
				me->ClientCommand(buyAlias);
				me->PrintIfWatched("Tried to buy preferred weapon %s.\n", buyAlias);

				isPreferredAllDisallowed = false;
			}

			m_prefRetries++;

			// bail out so we dont waste money on other equipment
			// unless everything we prefer has been disallowed, then buy at random
			if (isPreferredAllDisallowed == false)
				return;
		}

		// if we have no preferred primary weapon (or everything we want is disallowed), buy at random
		if (!me->m_bHasPrimary && (isPreferredAllDisallowed || !me->GetProfile()->HasPrimaryPreference()))
		{
			if (m_buyShield)
			{
				// buy a shield
				me->ClientCommand("shield");
				me->PrintIfWatched("Tried to buy a shield.\n");
			}
			else
			{
				// build list of allowable weapons to buy
				BuyInfo *masterPrimary = (me->m_iTeam == TERRORIST) ? primaryWeaponBuyInfoT : primaryWeaponBuyInfoCT;
				BuyInfo *stockPrimary[MAX_BUY_WEAPON_PRIMARY];
				int stockPrimaryCount = 0;

				// dont choose sniper rifles as often
				const float sniperRifleChance = 50.0f;
				bool wantSniper = (RANDOM_FLOAT(0, 100) < sniperRifleChance) ? true : false;

				for (int i = 0; i < MAX_BUY_WEAPON_PRIMARY; i++)
				{
					if ((masterPrimary[i].type == SHOTGUN && TheCSBots()->AllowShotguns())
						|| (masterPrimary[i].type == SUB_MACHINE_GUN && TheCSBots()->AllowSubMachineGuns())
						|| (masterPrimary[i].type == RIFLE && TheCSBots()->AllowRifles())
						|| (masterPrimary[i].type == SNIPER_RIFLE && TheCSBots()->AllowSnipers() && wantSniper)
						|| (masterPrimary[i].type == MACHINE_GUN && TheCSBots()->AllowMachineGuns()))
					{
						stockPrimary[stockPrimaryCount++] = &masterPrimary[i];
					}
				}

				if (stockPrimaryCount)
				{
					// buy primary weapon if we don't have one
					int which;

					// on hard difficulty levels, bots try to buy preferred weapons on the first pass
					if (m_retries == 0 && TheCSBots()->GetDifficultyLevel() >= BOT_HARD)
					{
						// count up available preferred weapons
						int prefCount = 0;
						for (which = 0; which < stockPrimaryCount; which++)
						{
							if (stockPrimary[which]->preferred)
								prefCount++;
						}

						if (prefCount)
						{
							int whichPref = RANDOM_LONG(0, prefCount - 1);
							for (which = 0; which < stockPrimaryCount; which++)
							{
								if (stockPrimary[which]->preferred && whichPref-- == 0)
									break;
							}
						}
						else
						{
							// no preferred weapons available, just pick randomly
							which = RANDOM_LONG(0, stockPrimaryCount - 1);
						}
					}
					else
					{
						which = RANDOM_LONG(0, stockPrimaryCount - 1);
					}

					me->ClientCommand(stockPrimary[which]->buyAlias);
					me->PrintIfWatched("Tried to buy %s.\n", stockPrimary[which]->buyAlias);
				}
			}
		}

		// If we now have a weapon, or have tried for too long, we're done
		if (me->m_bHasPrimary || m_retries++ > 5)
		{
			// Loner-Strike: a force buy: something cheaper when its own gun is out of reach
			if (!me->m_bHasPrimary && me->LsForcing())
				me->LsBuyForce();

			// primary ammo
			if (me->m_bHasPrimary)
			{
				me->ClientCommand("primammo");
			}

			// buy armor last, to make sure we bought a weapon first
			// (Loner-Strike: not when the mode sells none - mp_ls_buy_armor 0: the money goes on the rest)
			if (LsArmorBuyable())
			{
				me->ClientCommand("vesthelm");
				me->ClientCommand("vest");
			}

			if (TheCSBots()->AllowPistols()
#ifndef REGAMEDLL_FIXES
				&& !me->GetProfile()->HasPistolPreference()
#endif
			)
			{
				// (Loner-Strike: nor over a custom pistol bought this round: LsBuyCustomWeapon runs after OnEnter)
				if (m_buyPistol && LsKeptCustomPistol(me))
					m_buyPistol = false;
				if (m_buyPistol)
				{
#ifdef REGAMEDLL_FIXES
					// pistols - if we have no preferred pistol, buy at random
					if (!me->GetProfile()->HasPistolPreference())
#endif
					{
						int which = RANDOM_LONG(0, MAX_BUY_WEAPON_SECONDARY - 1);

						if (me->m_iTeam == TERRORIST)
							me->ClientCommand(secondaryWeaponBuyInfoT[which].buyAlias);
						else
							me->ClientCommand(secondaryWeaponBuyInfoCT[which].buyAlias);
					}

					// only buy one pistol
					m_buyPistol = false;
				}

				me->ClientCommand("secammo");
			}

			// Loner-Strike: grenades and the defuse kit with a plan (cs_bot_ls_nades.cpp)
			if (LsFight() && !LsSolo() && !CCSBot::LsWeaponModeOn())
				me->LsBuyExtras();
			// buy a grenade if we wish, and we don't already have one
			// (Loner-Strike: with no armor for sale, the money it would have cost buys a grenade)
			else if ((m_buyGrenade || !LsArmorBuyable()) && !me->HasGrenade())
			{
				if (UTIL_IsTeamAllBots(me->m_iTeam))
				{
					// only allow Flashbangs if everyone on the team is a bot (dont want to blind our friendly humans)
					float rnd = RANDOM_FLOAT(0, 100);

					if (rnd < 10.0f)
					{
						// smoke grenade
						me->ClientCommand("sgren");
					}
					else if (rnd < 35.0f)
					{
						// flashbang
						me->ClientCommand("flash");
					}
					else
					{
						// he grenade
						me->ClientCommand("hegren");
					}
				}
				else
				{
					if (RANDOM_FLOAT(0, 100) < 10.0f)
					{
						// smoke grenade
						me->ClientCommand("sgren");
					}
					else
					{
						// he grenade
						me->ClientCommand("hegren");
					}
				}
			}

			// Loner-Strike: more grenades than stock allowed: topped up
			LsBuyNadeTopUp(me);

			if (m_buyDefuseKit && !(LsFight() && !LsSolo() && !CCSBot::LsWeaponModeOn()))	// (Loner-Strike: see above; weapon modes buy as stock)
			{
				me->ClientCommand("defuser");
			}

			m_doneBuying = true;
		}
	}
}

void BuyState::OnExit(CCSBot *me)
{
	me->ResetStuckMonitor();
	me->EquipBestWeapon();
}
