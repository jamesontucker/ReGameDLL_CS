/*
*
*   Loner-Strike: era team doctrine (CS 1.6, 2003-2011) - the habits every real team shared, as small hooks into
*   the bots' own play (with or without a Tactics plan). Sources: the era playbook research
*   (tactics-research/COVERAGE.md rows save-ct-hopeless, save-t-postplant, eco-t-eco, time-execute).
*
*   bot_ls_doctrine  a sum of switches, 0 = all off (the bots as before); each switch is A/B tested on its own and
*                    only the ones that don't make the bots worse are in the default:
*                      1 CT post-plant save   2 T post-plant (round won: no chasing, out of the blast)
*                      4 eco flash            8 era T deadline (in by 0:45)
*                     16 pop flashes
*                    (A/B 2026-12-10: all four together made the CTs worse, T win 70% -> 77% over 120 rounds with
*                    no plans; split to find which)
*
*   - CT post-plant save: with the bomb down and the retake not on (two or fewer CTs against four or more Ts, or
*     no CT can get there and defuse in time, or two or three without a kit and little time to spare) the CTs
*     save together: each keeps its gun away from the bomb, nobody walks into the site alone while the others
*     save (cs_bot_ls_nades.cpp LsSaveCheck asks LsDoctrineCtSave).
*   - T post-plant: Ts already hold hiding spots round the planted site (stock GUARD_TICKING_BOMB +
*     LsHideNearBomb); once the round is won (no CT left can defuse in time) they stop going after CTs, shoot
*     only what shows itself, and pull back out of the blast early to keep their guns (LsDoctrineTick).
*   - Never a dry eco: on a save round a bot with the money for it keeps a flash (LsDoctrineEcoNade); the era's
*     eco rushes were flash-led, a dry rush almost never worked.
*   - Era timing: a T plan with no deadline of its own is "going in" by 0:45 left at the latest, else its else /
*     finish plan or normal play takes over (LsDoctrineDeadline; pistol and broke plans keep their own pace).
*   - Pop flashes (16): few lineups in the era - a flash for a corner went in short, popping right at the corner
*     as the thrower came round it, and he went in right after; no lobs from far back (LsDoctrinePopFlash, from
*     LsNadeUpdate's corner flash: it waits till the corner is close, then throws one that goes off just round it).
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_doctrine = { "bot_ls_doctrine", "0", FCVAR_SERVER, 0.0f, nullptr };

void LsDoctrineRegister()
{
	CVAR_REGISTER(&cv_bot_ls_doctrine);
}

// One switch of the doctrine (LSD_*) on, in a bomb game
bool LsDoctrineOn(int bit)
{
	return (int(cv_bot_ls_doctrine.value) & bit) && TheCSBots() && CSGameRules()
		&& TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB;
}

// The planted bomb (false: none down)
static bool LsPlantedBomb(Vector *out)
{
	if (!TheCSBots()->IsBombPlanted())
		return false;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "grenade")) != nullptr)
	{
		if (static_cast<CGrenade *>(pEnt)->m_bIsC4)
		{
			*out = pEnt->pev->origin;
			return true;
		}
	}
	return false;
}

// The post-plant picture, worked out at most twice a second for everyone
struct LsPostPlant
{
	float at = -100.0f;
	int round = -1;
	bool planted = false;
	int cts = 0, ts = 0;
	bool kit = false;		// a CT alive with a kit
	float need = 1e9f;		// the soonest any CT alive could have it defused (s)
	float left = 0.0f;		// on the bomb's clock
	bool ctSave = false;	// the retake's not on
	bool tWon = false;		// no CT can make it
};
static LsPostPlant s_pp;

static const LsPostPlant &LsPostPlantNow()
{
	float now = gpGlobals->time;
	if (s_pp.round == LsRoundSerial() && now >= s_pp.at && now - s_pp.at < 0.5f)
		return s_pp;
	s_pp = LsPostPlant();
	s_pp.at = now;
	s_pp.round = LsRoundSerial();
	Vector bomb;
	if (!LsDoctrineOn(LSD_CTSAVE | LSD_TPOST) || !LsPlantedBomb(&bomb))
		return s_pp;
	s_pp.planted = true;
	s_pp.left = TheCSBots()->GetBombTimeLeft();
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || FNullEnt(pPlayer->pev) || !pPlayer->IsAlive())
			continue;
		if (pPlayer->m_iTeam == TERRORIST)
			s_pp.ts++;
		else if (pPlayer->m_iTeam == CT)
		{
			s_pp.cts++;
			s_pp.kit |= pPlayer->m_bHasDefuser;
			// (walking there - a run with stops to clear, not a straight line - then the defuse)
			float need = float((pPlayer->pev->origin - bomb).Length2D()) / 200.0f + (pPlayer->m_bHasDefuser ? 5.0f : 10.0f) + 1.0f;
			s_pp.need = Q_min(s_pp.need, need);
		}
	}
	if (s_pp.cts == 0)
		return s_pp;
	s_pp.tWon = s_pp.need >= s_pp.left;
	bool defusing = TheCSBots()->GetBombDefuser() != nullptr;
	s_pp.ctSave = !defusing && (s_pp.tWon
		|| (s_pp.cts <= 2 && s_pp.ts >= 4)
		|| (s_pp.cts <= 3 && s_pp.ts >= s_pp.cts + 1 && !s_pp.kit && s_pp.need + 6.0f >= s_pp.left));
	return s_pp;
}

// The CTs' call with the bomb down: save, not retake (asked by LsSaveCheck)
bool LsDoctrineCtSave()
{
	return LsDoctrineOn(LSD_CTSAVE) && LsPostPlantNow().ctSave;
}

// A T plan with no deadline of its own: in by 0:45 left (0: leave it be)
float LsDoctrineDeadline(int team, bool pistolOrBroke, float deadline)
{
	if (deadline > 0.0f || team != TERRORIST || pistolOrBroke || !LsDoctrineOn(LSD_DEADLINE) || CSGameRules()->m_iRoundTime <= 60)
		return deadline;
	// (a plan taken on later than that - an else plan, a late call - keeps its own pace)
	float at = float(CSGameRules()->m_iRoundTime) - 45.0f;
	return TheCSBots()->GetElapsedRoundTime() < at - 10.0f ? at : deadline;
}

// On a save round: a flash kept, money allowing (LsBuyExtras)
void CCSBot::LsDoctrineEcoNade()
{
	if (!LsDoctrineOn(LSD_ECONADE) || !TheCSBots()->AllowGrenades() || LsHasNade(WEAPON_FLASHBANG) || m_iAccount < 1000)
		return;
	if (LsMatch() || RANDOM_FLOAT(0.0f, 1.0f) < 0.35f + 0.55f * LsSkill())
	{
		ClientCommand("flash");
		LsTraceNote("doctrine: a flash on the eco");
	}
}

// Ts with the round won: no chasing, out of the blast in good time with the gun
void CCSBot::LsDoctrineTick()
{
	float now = gpGlobals->time;
	if (m_iTeam != TERRORIST || now < m_lsDoctrineAt || LsWeaponModeOn())
		return;
	m_lsDoctrineAt = now + 0.5f;
	if (!LsDoctrineOn(LSD_TPOST))
		return;
	const LsPostPlant &pp = LsPostPlantNow();
	if (!pp.planted || !pp.tWon || IsAttacking())
		return;
	if (GetDisposition() == ENGAGE_AND_INVESTIGATE)
		SetDisposition(OPPORTUNITY_FIRE);
	Vector bomb;
	if (pp.left < 14.0f && !IsEscapingFromBomb() && LsPlantedBomb(&bomb) && (bomb - pev->origin).IsLengthLessThan(1600.0f))
	{
		LsWhy("doctrine: round won, out of the blast with the gun");
		EscapeFromBomb();
	}
}

// A pop flash for the corner ahead (LsNadeUpdate): 1 thrown, 2 not yet (the corner's still far: it waits to be
// at it, no lob from back here), 0 the usual corner flash decides
int CCSBot::LsDoctrinePopFlash(const Vector &corner, const Vector &beyond, float dist)
{
	if (!LsDoctrineOn(LSD_POPFLASH) || LsWeaponModeOn())
		return 0;
	if (dist >= 480.0f)
		return 2;
	float chance = LsMatch() ? 0.95f : LsNadeUse() * (GetNearbyFriendCount() > 0 ? 0.85f : 0.55f);
	if (RANDOM_FLOAT(0.0f, 1.0f) >= chance)
		return 0;
	// (just round the corner, where whoever holds it is looking)
	Vector eye = GetEyePosition();
	Vector dir = beyond - corner;
	dir.z = 0.0f;
	if (dir.NormalizeInPlace() < 1.0f)
		return 0;
	Vector past = corner + dir * 90.0f;
	float yaw0 = float(atan2f(past.y - eye.y, past.x - eye.x) * (180.0f / 3.14159265f));
	static const float yaws[] = { 0.0f, -8.0f, 8.0f, -16.0f, 16.0f, -28.0f, 28.0f };
	static const float pitches[] = { 10.0f, 5.0f, 0.0f, -5.0f, -10.0f, -18.0f };
	float bestScore = -1e9f, bestPitch = 0.0f, bestYaw = 0.0f;
	Vector best;
	bool found = false;
	TraceResult tr;
	for (float dy : yaws)
	{
		for (float pitch : pitches)
		{
			Vector at = LsNadeFlight(this, WEAPON_FLASHBANG, pitch, yaw0 + dy) + Vector(0, 0, 8.0f);
			float gap = float((at - past).Length());
			if (gap > 260.0f || (at - eye).IsLengthLessThan(200.0f))
				continue;
			UTIL_TraceLine(at, beyond, ignore_monsters, ignore_glass, edict(), &tr);
			if (tr.flFraction < 1.0f)
				continue;
			UTIL_TraceLine(eye, at, ignore_monsters, ignore_glass, edict(), &tr);
			float score = -gap - (tr.flFraction >= 1.0f ? 150.0f : 0.0f);
			if (score > bestScore)
			{
				bestScore = score;
				best = at;
				bestPitch = pitch;
				bestYaw = yaw0 + dy;
				found = true;
			}
		}
	}
	if (!found || !LsFlashSafe(best, false))
		return 0;
	UTIL_MakeVectors(Vector(bestPitch, bestYaw, 0.0f));
	Vector aim = eye + gpGlobals->v_forward * 300.0f;
	m_lsNadeBurst = best;
	LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(4.0f, 7.0f));
	// (and in right behind it)
	Hurry(2.5f);
	LsTraceNote("doctrine: pop flash at the corner");
	return 1;
}
