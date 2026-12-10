/*
*
*   Loner-Strike: small polish from real 1.6 demos (bot_ls_human). The yardstick (18,348 real rounds,
*   tactics-research/DEMOS-ANALYSIS.md and YARDSTICK.md) measured people and these bots the same way; each switch
*   moves one number the bots had off toward what people did, and is its own bit, all 0 = as before.
*
*   bot_ls_human  0  sum of switches:
*     1  bursts: a rifle at mid and long range fires short bursts (3-5 shots mid, 2-3 far, a tap or two very far),
*        each bot its own length, with a short stop between, the way people shoot - the stock aim tapped one
*        bullet and waited 0.15-0.7 s every shot past 400 units: 44% of the gaps between a killer's shots were
*        over a quarter second (people: 7-10%), a kill took 1.5-2.2 s from the first shot (people: 0.6 s) and
*        nine victims in ten fired back (people: two in three)
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_human = { "bot_ls_human", "0", FCVAR_SERVER, 0.0f, nullptr };

void LsHumanRegister()
{
	CVAR_REGISTER(&cv_bot_ls_human);
}

bool LsHumanOn(int bit)
{
	return (int(cv_bot_ls_human.value) & bit) != 0 && LsFight();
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
