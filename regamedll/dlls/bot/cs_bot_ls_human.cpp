/*
*
*   Loner-Strike: small polish from real 1.6 demos (bot_ls_human). The yardstick (18,348 real rounds,
*   tactics-research/DEMOS-ANALYSIS.md and YARDSTICK.md) measured people and these bots the same way; each switch
*   moves one number the bots had off toward what people did, and is its own bit, all 0 = as before.
*
*   bot_ls_human_side 0  tests only: 1 the switches for the Ts only, 2 the CTs only (an A/B of one side against the other)
*
*   bot_ls_human  0  sum of switches:
*     1  bursts: a rifle at mid and long range fires short bursts (3-5 shots mid, 2-3 far, a tap or two very far),
*        each bot its own length, with a short stop between, the way people shoot - the stock aim tapped one
*        bullet and waited 0.15-0.7 s every shot past 400 units: 44% of the gaps between a killer's shots were
*        over a quarter second (people: 7-10%), a kill took 1.5-2.2 s from the first shot (people: 0.6 s) and
*        nine victims in ten fired back (people: two in three)
*     2  grenades: they get thrown - the flash round a corner and the HE at enemies heard go out more often, the
*        gun stays up less often when someone's close (that's when people throw), CTs buy a smoke and put it on a
*        rush heard coming (two or more within 700 units of the noise, 450-1500 off). People threw ~3 flashes,
*        ~1.8 HEs and ~1 smoke per side per round; these bots a fifth of that, and died with the rest
*     4  posture: most bots hold their spot standing (a quarter, more of the campers and snipers, sit crouched), and
*        nobody crouch-walks the last 200 units to it - people were crouched 3-8% of the time with no enemy near,
*        the bots 25%
*     8  calm view: at ease, a slow smooth turn instead of a flick (calm turn rate p90: people ~50 deg/s, bots ~180)
*    16  trades: a teammate down within 600 units gets traded more - careful bots go too, campers and AWPers half the
*        time, a likelier peek, and a swing spot looked for a little further out (people traded 22% of deaths within
*        5 s, these bots 7-8%; most trade chances ended "hold (style)" or "no spot")
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_human = { "bot_ls_human", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_human_side = { "bot_ls_human_side", "0", FCVAR_SERVER, 0.0f, nullptr };	// tests: 0 both, 1 Ts only, 2 CTs only

void LsHumanRegister()
{
	CVAR_REGISTER(&cv_bot_ls_human);
	CVAR_REGISTER(&cv_bot_ls_human_side);
}

bool CCSBot::LsHuman(int bit) const
{
	if (!(int(cv_bot_ls_human.value) & bit) || !LsFight())
		return false;
	int side = int(cv_bot_ls_human_side.value);
	return side == 0 || (side == 1 && m_iTeam == TERRORIST) || (side == 2 && m_iTeam == CT);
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
