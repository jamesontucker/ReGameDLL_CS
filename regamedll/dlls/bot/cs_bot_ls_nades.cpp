/*
*
*   Loner-Strike additions to the CZ bots: grenades and economy: team flashes, pop flashes, smokes, newbie grenade dumps, smoke rules, saving and force buys.
*   (cs_bot_ls.cpp has the cvars and the rest; the habits here follow the same rules: bot_ls_fight,
*   LsSolo / LsMatch for the mode, LsTrait for each bot's own leanings)
*
*   Grenades: stock bots pull a grenade out during the quiet start of the round and throw it
*   round the first corner when that's over. Here only the newer pub players do that (and
*   they throw the lot in the first half minute); everyone else keeps them for a reason:
*     - a flash round a corner before walking onto a site or into enemies heard or seen
*       there, banked off a wall to go off out of its own sight when it can, never into a
*       teammate's face, and a look away while it goes off
*     - Ts smoke the way CTs come into the site they're heading for
*     - an HE at enemies heard round a corner
*   one at a time, with a pause between them. None of it in deathmatch.
*   Smoke: stock bots can't see through smoke at all; an enemy they were already shooting
*   at who goes into smoke still gets a moment's spray, and one shooting at them from in
*   there gets shot back.
*   Economy: the team saves when it can't buy, forces now and then after losing, and kits
*   get spread round the CTs. A bot alone against three or more late in a round it's lost
*   hides and keeps its gun.
*
*   Traits used here (LsTrait): 40 throws everything early, 41 how early, 42 likes grenades,
*   43 looks away from its own flash, 44 sprays smoke, 45 buys whatever it can, 46 a pistol
*   on a save, 47 always has a kit, 48 plays the hero in a lost round
*
*/

#include "precompiled.h"

// ---- helpers --------------------------------------------------------------------------------

// t happened within the last few seconds (and on this map: the clock restarts on a new one)
static bool LsWithin(float t, float seconds)
{
	float now = gpGlobals->time;
	return t <= now && now - t < seconds;
}

static const char *LsNadeName(int id)
{
	switch (id)
	{
	case WEAPON_HEGRENADE: return "weapon_hegrenade";
	case WEAPON_FLASHBANG: return "weapon_flashbang";
	case WEAPON_SMOKEGRENADE: return "weapon_smokegrenade";
	}
	return nullptr;
}

static int LsTeamSlot(int team)
{
	return (team == CT) ? 1 : 0;
}

// Last grenade of each kind a team threw (so teammates don't all throw at the same moment)
static float s_lsTeamNadeAt[2][3] = { { -100.0f, -100.0f, -100.0f }, { -100.0f, -100.0f, -100.0f } };
enum { LS_FLASH, LS_SMOKE, LS_HE };

bool CCSBot::LsHasNade(int id)
{
	const char *name = LsNadeName(id);
	return name && HasNamedPlayerItem(name);
}

void CCSBot::LsNadeReset()
{
	if (LsFight())
		LsCtSmokeUnused("round over");
	m_lsNadePhase = 0;
	m_lsNadeNextAt = 0.0f;
	m_lsNadeNextThink = 0.0f;
	m_lsNadeSmokeRolled = false;
	m_lsCtSmokeAt = 0.0f;
	m_lsPistolBought = false;
	m_lsNadeCornerRolled = false;
	m_lsSaving = false;
	m_lsSaveDecided = false;
	m_lsSaveShot = false;
	m_lsSaveShotAt = 0.0f;
	m_lsSaveShotWho = 0;
	m_lsPlantHideSince = 0.0f;
	m_lsSmokeUntil = 0.0f;
}

// A newer pub player who throws every grenade in the first half minute or so (a few
// middling ones have the habit too); never in a match
bool CCSBot::LsNadeDumper()
{
	if (LsMatch())
		return false;
	float skill = LsUtility();
	return (skill < 0.45f && LsTrait(40) < 0.75f) || (skill < 0.6f && LsTrait(40) < 0.15f);
}

// How far off its hand sends a grenade (0 where it meant, 1 a dozen degrees on its own throws, half
// that on a plan's): the better players and the ones who like grenades land them, a match halves it.
// A rated one (Career's Utility) by its rating, match or not - it's what the person signed it for:
// 10 is several degrees off, 50 a couple, 90 on the spot
float CCSBot::LsNadeHand()
{
	if (LsUtilityRated())
		return Q_min(1.0f, powf(1.0f - LsUtility(), 1.5f) * (1.3f - 0.6f * LsTrait(42)));
	float bad = Q_min(1.0f, (1.0f - LsSkill()) * (1.2f - LsTrait(42)));
	return bad * bad * (LsMatch() ? 0.5f : 1.0f);
}

// How much it uses its grenades well: its utility (skill when not rated) and its own taste for
// them, everyone in a match (a rated one there by its rating, all good ones about as much)
float CCSBot::LsNadeUse()
{
	float use = LsMatch() ? (LsUtilityRated() ? 0.45f + 0.45f * LsUtility() : 0.85f) : 0.2f + 0.7f * LsUtility();
	return use * (0.6f + 0.8f * LsTrait(42));
}

// ---- where a grenade goes -----------------------------------------------------------------

// Where a grenade thrown with the view at (pitch, yaw) goes off: its arc and bounces as the engine
// moves it (MOVETYPE_BOUNCE). In the air it keeps its speed along the floor through every bounce -
// a floor only takes all but a fifth of the fall out of it; once a bounce is too small to leave the
// floor (or after ten) it's on the ground, where each server frame's touch takes a fifth of its speed
// till it stops. Flash and HE go off at the fuse (1.5 s, seen a beat late), a smoke at the first moment after it that
// it's on the ground. (It used to lose a fifth of all its speed at each bounce and then roll a long
// way: smokes from the same spot went off 150 units from where they were meant to, every time)
Vector LsNadeFlight(CCSBot *me, int id, float pitch, float yaw)
{
	return LsNadeFlightAt(me, id, me->GetEyePosition(), pitch, yaw);
}

// ...thrown from eyes somewhere else (a spot it could step to)
Vector LsNadeFlightAt(CCSBot *me, int id, const Vector &eye, float pitch, float yaw)
{
	// (as the grenade code turns the view into a throw: aimed up a little, faster aimed higher)
	float tp = (pitch < 0.0f) ? -10.0f + pitch * (80.0f / 90.0f) : -10.0f + pitch * (100.0f / 90.0f);
	float speed = Q_min(750.0f, (90.0f - tp) * 6.0f);
	UTIL_MakeVectors(Vector(tp, yaw, 0.0f));
	Vector fwd = gpGlobals->v_forward;

	Vector pos = eye + fwd * 16.0f;
	TraceResult tr;
	UTIL_TraceLine(eye, pos, ignore_monsters, me->edict(), &tr);
	if (tr.flFraction < 1.0f)
		return eye;
	return LsNadeFlightFrom(me, id, pos, fwd * speed, 0.0f);
}

// ...and one already in the air: from where it is, at this speed, this long after it left the hand
Vector LsNadeFlightFrom(CCSBot *me, int id, Vector pos, Vector vel, float t0)
{
	TraceResult tr;
	const float gravity = (id == WEAPON_HEGRENADE ? 0.55f : 0.5f) * 800.0f;
	const float backoff = (id == WEAPON_HEGRENADE) ? 1.3f : 1.2f;	// 2 - friction
	// (the server's frame: how small a bounce still leaves the floor, and how far it slides)
	const float frame = (gpGlobals->frametime > 0.0005f) ? Q_min(0.05f, float(gpGlobals->frametime)) : 0.01f;
	bool bounced = false;
	int touches = 0;

	for (float t = t0; t < 4.0f;)
	{
		// (the fuse is 1.5 s, but the grenade's tenth-of-a-second think sees it a beat late and goes
		// off at its next: about 1.65 s after the throw - a tenth of a second more flight)
		if (t >= 1.65f && id != WEAPON_SMOKEGRENADE)
			break;
		// (finer once it's bouncing: the small hops are short)
		float dt = bounced ? 0.02f : 0.07f;
		Vector next = pos + vel * dt - Vector(0, 0, 0.5f * gravity * dt * dt);
		vel.z -= gravity * dt;
		// (people in the way too: a grenade bounces off a teammate's back - a flash into the back of
		// the one in front pops at the thrower's feet)
		UTIL_TraceLine(pos, next, dont_ignore_monsters, me->edict(), &tr);
		if (tr.fStartSolid)
			return pos;
		t += dt * Q_max(0.0f, float(tr.flFraction));
		if (tr.flFraction >= 1.0f)
		{
			pos = next;
			continue;
		}
		Vector n = tr.vecPlaneNormal;
		pos = tr.vecEndPos + n * 1.0f;
		float into = float(DotProduct(vel, n));
		vel = vel - n * (backoff * into);
		touches++;
		if (n.z <= 0.7f)
			continue;
		bounced = true;
		// still bouncing: a fifth of the fall back up, its speed along the floor kept
		if (vel.z >= gravity * frame && touches < 10)
			continue;
		// on the ground: it slides, a fifth of its speed gone each frame, till under 30 u/s
		vel.z = 0.0f;
		float sp = float(vel.Length2D());
		if (sp >= 30.0f)
		{
			int frames = int(ceilf(logf(30.0f / sp) / logf(0.8f)));
			float run = sp * frame * (1.0f - powf(0.8f, float(frames))) / 0.2f;
			Vector to = pos + vel * (run / sp);
			UTIL_TraceLine(pos, to, ignore_monsters, me->edict(), &tr);
			pos = tr.vecEndPos + (tr.flFraction < 1.0f ? tr.vecPlaneNormal * 1.0f : Vector(0, 0, 0));
		}
		break;
	}
	return pos;
}

static float LsYawTo(const Vector &from, const Vector &to)
{
	return float(atan2f(to.y - from.y, to.x - from.x) * (180.0f / 3.14159265f));
}

// The view that lands a grenade nearest the spot (within reach): straight at it, from a
// low throw to a lob
bool CCSBot::LsPlanThrow(int id, const Vector &target, float within, Vector *aim, Vector *burst)
{
	Vector eye = GetEyePosition();
	float yaw = LsYawTo(eye, target);
	float best = within;
	bool found = false;
	for (float pitch = 15.0f; pitch >= -55.0f; pitch -= 5.0f)
	{
		Vector end = LsNadeFlight(this, id, pitch, yaw);
		float d = float((end - target).Length());
		if (d < best)
		{
			best = d;
			found = true;
			*burst = end;
			UTIL_MakeVectors(Vector(pitch, yaw, 0.0f));
			*aim = eye + gpGlobals->v_forward * 300.0f;
		}
	}
	return found;
}

// A flash for the corner ahead: it should go off in sight of the spot past the corner and,
// if it can, out of the thrower's own sight (banked off a wall: a pop flash)
bool CCSBot::LsPlanFlash(const Vector &corner, const Vector &beyond, Vector *aim, Vector *burst, bool *inMySight)
{
	Vector eye = GetEyePosition();
	float baseYaw = LsYawTo(eye, corner);
	float bestScore = -99999.0f;
	bool found = false;
	TraceResult tr;

	static const float yaws[] = { 0.0f, -15.0f, 15.0f, -30.0f, 30.0f };
	static const float pitches[] = { 0.0f, -10.0f, -20.0f };
	for (float dy : yaws)
	{
		for (float pitch : pitches)
		{
			Vector end = LsNadeFlight(this, WEAPON_FLASHBANG, pitch, baseYaw + dy);
			Vector at = end + Vector(0, 0, 8.0f);

			// no use going off where nobody past the corner sees it, or right by the thrower
			float gap = float((at - beyond).Length());
			if (gap > 700.0f || (at - eye).IsLengthLessThan(250.0f))
				continue;
			UTIL_TraceLine(at, beyond, ignore_monsters, ignore_glass, edict(), &tr);
			if (tr.flFraction < 1.0f)
				continue;

			UTIL_TraceLine(eye, at, ignore_monsters, ignore_glass, edict(), &tr);
			bool seen = (tr.flFraction >= 1.0f);

			float score = -gap - (seen ? 400.0f : 0.0f);
			if (score > bestScore)
			{
				bestScore = score;
				found = true;
				*burst = at;
				*inMySight = seen;
				UTIL_MakeVectors(Vector(pitch, baseYaw + dy, 0.0f));
				*aim = eye + gpGlobals->v_forward * 300.0f;
			}
		}
	}
	return found;
}

// No teammate (no human one, for the careless) in sight of the burst and facing it
bool CCSBot::LsFlashSafe(const Vector &burst, bool careless)
{
	TraceResult tr;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || pPlayer == this || !pPlayer->IsAlive() || BotRelationship(pPlayer) != BOT_TEAMMATE)
			continue;
		if (careless && pPlayer->IsBot())
			continue;

		Vector eye = pPlayer->pev->origin + pPlayer->pev->view_ofs;
		if ((burst - eye).IsLengthGreaterThan(1500.0f))
			continue;
		UTIL_TraceLine(eye, burst, ignore_monsters, ignore_glass, pPlayer->edict(), &tr);
		if (tr.flFraction < 1.0f)
			continue;

		UTIL_MakeVectors(pPlayer->pev->v_angle);
		Vector to = (burst - eye).Normalize();
		if (float(DotProduct(to, gpGlobals->v_forward)) > 0.3f)
			return false;
	}
	return true;
}

// No teammate where the HE goes off
bool LsHeSafe(CCSBot *me, const Vector &burst)
{
	// (friendly fire off: a teammate there takes nothing)
	if (friendlyfire.value <= 0.0f)
		return true;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || !pPlayer->IsAlive() || me->BotRelationship(pPlayer) != CCSBot::BOT_TEAMMATE)
			continue;
		if ((pPlayer->pev->origin - burst).IsLengthLessThan(350.0f))
			return false;
	}
	return true;
}

// The corner ahead on its path: the last spot it can see (corner) and a spot round it,
// some way further along (beyond), both at head height
bool CCSBot::LsNadeCorner(Vector *corner, Vector *beyond)
{
	if (!HasPath() || m_pathIndex >= m_pathLength)
		return false;

	int i;
	for (i = m_pathIndex; i < m_pathLength; i++)
	{
		if (!FVisible(m_path[i].pos + Vector(0, 0, HalfHumanHeight)))
			break;
	}
	if (i == m_pathIndex || i >= m_pathLength)
		return false;

	// where on that leg it goes out of sight
	Vector a = m_path[i - 1].pos;
	Vector dir = m_path[i].pos - a;
	float length = dir.NormalizeInPlace();
	Vector seen = a + Vector(0, 0, HalfHumanHeight);
	for (float t = 0.0f; t < length; t += 25.0f)
	{
		Vector p = a + dir * t + Vector(0, 0, HalfHumanHeight);
		if (!FVisible(p))
			break;
		seen = p;
	}
	*corner = seen;

	// and some 250 units round it
	Vector last = seen;
	float left = 250.0f;
	*beyond = m_path[i].pos + Vector(0, 0, HalfHumanHeight);
	for (int k = i; k < m_pathLength; k++)
	{
		Vector p = m_path[k].pos + Vector(0, 0, HalfHumanHeight);
		left -= float((p - last).Length());
		last = p;
		*beyond = p;
		if (left <= 0.0f)
			break;
	}
	return true;
}

// The bomb site a T is heading for before the plant (-1: none)
int CCSBot::LsNadeSite()
{
	if (!TheCSBots() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB || m_iTeam != TERRORIST
		|| TheCSBots()->IsBombPlanted() || !HasPath())
		return -1;

	const Vector &end = GetPathEndpoint();
	int best = -1;
	float bestDist = 900.0f;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		float d = float((TheCSBots()->GetZone(z)->m_center - end).Length2D());
		if (d < bestDist)
		{
			bestDist = d;
			best = z;
		}
	}
	return best;
}

// Somewhere enemies are likely to be: seen or heard there lately, the site the Ts are
// walking onto, or the planted bomb the CTs are going back for
bool CCSBot::LsNadeHot(const Vector &spot)
{
	if (GetTimeSinceLastSawEnemy() < 10.0f && (GetLastKnownEnemyPosition() - spot).IsLengthLessThan(900.0f))
		return true;
	if (IsNoiseHeard() && LsWithin(m_noiseTimestamp, 6.0f) && GetNoisePosition() && (*GetNoisePosition() - spot).IsLengthLessThan(900.0f))
		return true;

	int site = LsNadeSite();
	if (site >= 0 && (TheCSBots()->GetZone(site)->m_center - spot).IsLengthLessThan(1000.0f))
		return true;

	if (m_iTeam == CT && TheCSBots()->IsBombPlanted())
	{
		const Vector *bomb = GetGameState()->GetBombPosition();
		if (bomb && (*bomb - spot).IsLengthLessThan(1000.0f))
			return true;
	}
	return false;
}

// Where the CTs walk into a bomb site from their spawn (the shortest way, some 450 units
// out from the middle of the site): the T smoke goes there. Worked out once per site a map
static bool LsCtLine(int zoneIndex, Vector *spot)
{
	static char s_map[64] = "";
	static bool s_tried[CCSBotManager::MAX_ZONES];
	static bool s_ok[CCSBotManager::MAX_ZONES];
	static Vector s_spot[CCSBotManager::MAX_ZONES];

	if (zoneIndex < 0 || zoneIndex >= CCSBotManager::MAX_ZONES)
		return false;

	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_map, STRING(gpGlobals->mapname));
		for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
			s_tried[z] = s_ok[z] = false;
	}

	if (!s_tried[zoneIndex])
	{
		const CCSBotManager::Zone *zone = TheCSBots()->GetZone(zoneIndex);
		CBaseEntity *pSpawn = UTIL_FindEntityByClassname(nullptr, "info_player_start");
		CNavArea *from = pSpawn ? TheNavAreaGrid.GetNearestNavArea(&pSpawn->pev->origin) : nullptr;
		CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&zone->m_center);
		// (tried for good once the map's nav is there to try it on)
		s_tried[zoneIndex] = from && to;
		ShortestPathCost cost;
		if (from && to && from != to && NavAreaBuildPath(from, to, &zone->m_center, cost))
		{
			// back from the site towards the CT spawn, to the first area well out of it
			for (CNavArea *area = to; area; area = area->GetParent())
			{
				if ((*area->GetCenter() - zone->m_center).Length2D() > 450.0f)
				{
					s_spot[zoneIndex] = *area->GetCenter() + Vector(0, 0, 20.0f);
					s_ok[zoneIndex] = true;
					break;
				}
			}
		}
	}

	if (s_ok[zoneIndex])
		*spot = s_spot[zoneIndex];
	return s_ok[zoneIndex];
}

// ---- throwing ---------------------------------------------------------------------------

// Gets the grenade out and throws it at the view (aim) it worked out
void CCSBot::LsNadeStart(int id, const Vector &aim, float pause, bool asked)
{
	// (told to save them: only one that's asked for)
	if (!asked && LsApiNoNades(this))
		return;
	if (!IsUsingGrenade() || GetActiveWeapon()->m_iId != id)
		SelectItem(LsNadeName(id));
	m_lsNadeId = id;
	m_lsNadeAsked = asked;
	m_lsNadeInFight = false;
	m_lsNadeAim = aim;
	// (kept as a direction from here: it keeps walking while the pin comes out)
	m_lsNadeFrom = pev->origin;
	m_lsNadeAng = UTIL_VecToAngles(aim - GetEyePosition());
	m_lsNadeAng.x = -m_lsNadeAng.x;
	// (how well it throws: the better players and the ones who like grenades land them where
	// they meant; a bad thrower's is off by up to a dozen degrees - short, long, wide, now and
	// then into a teammate's face)
	{
		float bad = LsNadeHand();
		m_lsNadeAng.y += RANDOM_FLOAT(-12.0f, 12.0f) * bad;
		m_lsNadeAng.x += RANDOM_FLOAT(-8.0f, 8.0f) * bad;
	}
	m_lsNadePhase = 1;
	m_lsNadePhaseAt = gpGlobals->time;
	m_lsNadeNextAt = gpGlobals->time + pause;
	LsWhy("grenade");
}

void CCSBot::LsNadeStop()
{
	m_lsNadePhase = 0;
	if (IsUsingGrenade() && !m_isWaitingToTossGrenade)
		EquipBestWeapon(MUST_EQUIP);
}

// An enemy turned up while a flash or smoke is out (not yet being thrown): the gun instead
bool CCSBot::LsNadeGunUp()
{
	if (!LsFight() || m_isWaitingToTossGrenade || IsUsingHEGrenade())
		return false;
	// (Zombie Plague's frost: got out for the zombie in view - cs_bot_ls_zombie.cpp's holdout
	// throw - not put away again for it)
	if (LsZpOn() && m_lsNadePhase && m_lsNadeId == WEAPON_FLASHBANG)
		return false;
	// (asked for, urgently: thrown first)
	if (m_lsNadePhase && m_lsNadeAsked && LsThrowUrgent())
		return true;
	// (a CT's smoke mid-fight on them as they show again: the gun)
	m_lsNadePhase = 0;
	EquipBestWeapon(MUST_EQUIP);
	return true;
}

void CCSBot::LsNadeUpdate()
{
	LS_PROF("LsNadeUpdate");
	// (Loner-Strike: practice - a bot held on a drill spot throws nothing of its own; a show's throw is
	// the practice code's)
	if (LS_PRAC && LsPracHolding(this))
		return;
	float now = gpGlobals->time;
	CBasePlayerWeapon *pWeapon = GetActiveWeapon();

	switch (m_lsNadePhase)
	{
	case 1:
	{
		// getting it out: the stock update pulls the pin as soon as it's in hand; the throw
		// waits till the pin's been out long enough for the release to throw it
		if (now - m_lsNadePhaseAt > 3.0f)
		{
			LsNadeStop();
			return;
		}
		if (!pWeapon || pWeapon->m_iId != m_lsNadeId)
		{
			if (!LsHasNade(m_lsNadeId))
				m_lsNadePhase = 0;
			return;
		}
		// (Zombie Plague, a human: one nearly on it before the throw's away - the gun again)
		if (LsZpOn() && !LsZpZombie() && !m_isWaitingToTossGrenade && !m_lsNadeAsked && LsZpZombieClose(280.0f))
		{
			LsNadeStop();
			LsWhy("zp: too close for the throw: the gun");
			return;
		}
		// (Last Stand: a creature nearly on it, or its planned burst come within the blast of its own feet - the gun again)
		if (LsLastStand() && !m_isWaitingToTossGrenade && !m_lsNadeAsked && m_lsNadeId == WEAPON_HEGRENADE
			&& ((m_lsNadeBurst - pev->origin).IsLengthLessThan(380.0f) || LsModeEnemyWithin(260.0f)))
		{
			LsNadeStop();
			LsWhy("last stand: too close for the HE: the gun");
			return;
		}
		// (walking while it gets it out, as people slow to throw - not backing off from zombies)
		if (!(LsZpOn() && !LsZpZombie()))
			Walk();
		if (!m_isWaitingToTossGrenade && (pWeapon->m_flStartThrow <= 0.0f || now - pWeapon->m_flStartThrow < 0.55f))
			return;
		// walked on too far since it planned this (the flight, and who'd be facing a flash,
		// were worked out from there): called off; otherwise the same direction from here
		if (!m_lsNadeAsked && (pev->origin - m_lsNadeFrom).IsLengthGreaterThan(180.0f))
		{
			LsNadeStop();
			if (!m_lsSneaking && !IsRunning())
				Run();
			return;
		}
		// (a flash: where it goes off from here and now; one that would blind it - in its sight, near,
		// no cover a short run away - kept, the better its utility the more surely: a newer one
		// throws it anyway)
		if (m_lsNadeId == WEAPON_FLASHBANG && !m_lsNadeAsked && !LsZpOn()
			&& LsFlashBlindsMe(LsNadeFlight(this, WEAPON_FLASHBANG, m_lsNadeAng.x, m_lsNadeAng.y)) && RANDOM_FLOAT(0.0f, 1.0f) < 0.5f + 0.45f * LsUtility())
		{
			LsNadeStop();
			LsWhy("flash: kept, it would blind itself");
			return;
		}
		UTIL_MakeVectors(m_lsNadeAng);
		m_lsNadeAim = m_lsNadeAsked ? m_lsThrowAt : GetEyePosition() + gpGlobals->v_forward * 300.0f;

		m_lsNadeAmmoType = pWeapon->m_iPrimaryAmmoType;
		m_lsNadeAmmo = m_rgAmmo[m_lsNadeAmmoType];
		if (!m_isWaitingToTossGrenade)
			ThrowGrenade(&m_lsNadeAim);
		m_lsNadePhase = 2;
		if (!m_lsSneaking && !IsRunning())
			Run();
		m_lsNadePhaseAt = now;
		return;
	}
	case 2:
	{
		// thrown once it has one fewer
		int left = LsHasNade(m_lsNadeId) ? m_rgAmmo[m_lsNadeAmmoType] : 0;
		if (left < m_lsNadeAmmo)
		{
			// (the trace: a zombie's infection bomb away - "#zab,time,id,infbomb_out,how far its burst was planned")
			if (LsZpOn() && LsZpZombie() && cv_bot_ls_trace.value > 0.0f)
			{
				extern void LsTraceLine(const char *line);
				char line[96];
				Q_snprintf(line, sizeof(line), "#zab,%.2f,%d,infbomb_out,%.0f", now, entindex(), float((m_lsNadeBurst - pev->origin).Length()));
				LsTraceLine(line);
			}
			EquipBestWeapon(MUST_EQUIP);

			// a flash: its back to it till it goes off (LsOwnFlashWatch, by its utility, from the
			// grenade itself: it may not fly the way it was meant to)
			// (not Zombie Plague's frost: it freezes, it doesn't blind)
			if (m_lsNadeId == WEAPON_FLASHBANG && !LsZpOn())
			{
				m_lsNadePhase = 3;
				m_lsNadePhaseAt = now;
			}
			else
				m_lsNadePhase = 0;
			return;
		}
		if (now - m_lsNadePhaseAt > 4.5f || !pWeapon || pWeapon->m_iId != m_lsNadeId)
		{
			LsNadeStop();
			return;
		}
		// released before the pin had been out long enough: again
		if (!m_isWaitingToTossGrenade)
			ThrowGrenade(&m_lsNadeAim);
		return;
	}
	case 3:
		if (now - m_lsNadePhaseAt > 1.6f)
			m_lsNadePhase = 0;
		return;
	case LS_NADE_PLAN:
		// (a plan's saved throw: cs_bot_ls_plans.cpp sees to it; a practice show's: cs_bot_ls_prac.cpp)
		if (!LsPlanThrowing() && !(LS_PRAC && LsPracToss()))
			m_lsNadePhase = 0;
		return;
	}

	if (now < m_lsNadeNextThink)
		return;
	m_lsNadeNextThink = now + RANDOM_FLOAT(0.35f, 0.6f);

	// (Zombie Plague, a human: frost, fire and flares at the holdout - cs_bot_ls_zombie.cpp)
	if (LsZpOn() && LsZpNades())
		return;

	float elapsed = TheCSBots()->GetElapsedRoundTime();
	bool dumper = LsNadeDumper();
	bool dumping = dumper && elapsed < 25.0f + 10.0f * LsTrait(41);

	// a grenade in hand it isn't throwing (out in the quiet start of the round): put away
	// once that's over, unless it's one of the early dumpers
	if (IsUsingGrenade() && !m_isWaitingToTossGrenade && !dumping && !IsSafe())
	{
		EquipBestWeapon(MUST_EQUIP);
		return;
	}

	// (a CT mid-fight, its enemy just out of sight: the smoke now - cs_bot_ls_tactics.cpp)
	if (m_iTeam == CT && IsAttacking() && !IsEnemyVisible() && HasGrenade() && now >= m_lsNadeNextAt && !m_isWaitingToTossGrenade && !IsUsingLadder()
		&& !IsBlind() && !IsActiveWeaponReloading() && LsCtSmoke())
	{
		s_lsTeamNadeAt[LsTeamSlot(m_iTeam)][LS_SMOKE] = now;
		return;
	}

	if (!HasGrenade() || now < m_lsNadeNextAt || IsAttacking() || IsEnemyVisible() || GetTimeSinceLastSawEnemy() < 1.5f
		|| IsUsingLadder() || IsBlind() || IsDefusingBomb() || GetTask() == PLANT_BOMB || GetHostageEscortCount() > 0
		|| IsActiveWeaponReloading() || m_isWaitingToTossGrenade)
		return;

	// ---- Last Stand: the enemies are creatures - an HE into where they bunch up
	if (LsLastStand())
	{
		LsLstNades();
		return;
	}

	// ---- the newer players: every grenade, early, round the first corner (or just ahead)
	if (dumping)
	{
		if (elapsed < 2.0f + 4.0f * LsTrait(41))
			return;

		static const int order[] = { WEAPON_HEGRENADE, WEAPON_SMOKEGRENADE, WEAPON_FLASHBANG };
		int id = (IsUsingGrenade() && pWeapon) ? pWeapon->m_iId : 0;
		Vector target;
		if (!FindGrenadeTossPathTarget(&target))
		{
			UTIL_MakeVectors(pev->v_angle);
			target = GetEyePosition() + gpGlobals->v_forward * 500.0f + Vector(0, 0, 80.0f);
		}
		for (int k = 0; !id && k < 3; k++)
		{
			if (LsHasNade(order[k]))
				id = order[k];
		}
		// (whatever else they do, not a flash in a human teammate's face)
		if (id == WEAPON_FLASHBANG && !LsFlashSafe(target, true))
		{
			m_lsNadeNextAt = now + 2.0f;
			return;
		}
		if (id)
		{
			m_lsNadeBurst = target;
			LsNadeStart(id, target, RANDOM_FLOAT(1.5f, 4.0f));
		}
		return;
	}

	// ---- with a purpose (none in deathmatch: the hook is only there outside it)
	float use = LsNadeUse();
	int team = LsTeamSlot(m_iTeam);
	// (bot_ls_human 2: people throw what they carry - in real 1.6 rounds each side threw ~3 flashes, ~1.8 HEs
	// and ~1 smoke a round; these bots threw a fifth of that and died with the rest)
	bool lsUseUp = LsHuman(LSH_NADES);
	// (more of it the better the player: the pro end throws like the demos, a pub player only some more)
	float lsPro = LsHumanPro();
	if (lsUseUp)
		use = Q_min(1.0f, use + 0.1f + 0.25f * lsPro);

	// a CT smoke on a rush heard coming: onto them, to stop them at the choke
	if (lsUseUp && m_iTeam == CT && LsTrait(710) < 0.2f + 0.8f * lsPro && LsHumanCtSmoke(team))
		return;

	// (era doctrine's throws: info HEs, HE stacks, retake nades - cs_bot_ls_doctrine.cpp)
	if (LsDoctrineNades())
		return;

	// a T smoke on the way CTs come into the site it's heading for
	int site = LsNadeSite();
	if (site >= 0 && !m_lsNadeSmokeRolled && now >= m_lsNadeRetryAt && LsHasNade(WEAPON_SMOKEGRENADE) && elapsed > 5.0f && !LsWithin(s_lsTeamNadeAt[team][LS_SMOKE], 12.0f))
	{
		// (planning simulates a lot of throws: not again for a while if this one doesn't fit)
		m_lsNadeRetryAt = now + RANDOM_FLOAT(3.0f, 5.0f);
		Vector line;
		const Vector &center = TheCSBots()->GetZone(site)->m_center;
		if (LsCtLine(site, &line))
		{
			float toLine = float((line - pev->origin).Length());
			float meToSite = float((center - pev->origin).Length2D());
			float lineToSite = float((center - line).Length2D());
			if (toLine > 350.0f && toLine < 1400.0f && meToSite > lineToSite && !TheCSBots()->IsInsideSmokeCloud(&line))
			{
				Vector aim, burst;
				// (decided once a round, whether the throw works out from here or not: no
				// working out the arcs again every few seconds on the way)
				m_lsNadeSmokeRolled = true;
				if (LsPlanThrow(WEAPON_SMOKEGRENADE, line, 200.0f, &aim, &burst))
				{
					if (RANDOM_FLOAT(0.0f, 1.0f) < use)
					{
						s_lsTeamNadeAt[team][LS_SMOKE] = now;
						m_lsNadeBurst = burst;
						LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(6.0f, 12.0f));
						return;
					}
				}
			}
		}
	}

	// a CT's, on the way the Ts are coming in or on the bomb (cs_bot_ls_tactics.cpp)
	if (LsCtSmoke())
	{
		s_lsTeamNadeAt[team][LS_SMOKE] = now;
		return;
	}

	if (IsSafe())
		return;

	// someone right there (heard a moment ago close by, or seen just now): the gun stays up -
	// a grenade in hand when they walk round the corner costs a second to swap back. Newer
	// players still get caught fumbling with one
	bool closeThreat = (IsNoiseHeard() && LsWithin(m_noiseTimestamp, 2.5f) && (m_noisePosition - pev->origin).IsLengthLessThan(700.0f))
		|| (GetTimeSinceLastSawEnemy() < 3.0f && (GetLastKnownEnemyPosition() - pev->origin).IsLengthLessThan(900.0f));
	// (the better the player, the more surely the gun stays up)
	if (closeThreat && RANDOM_FLOAT(0.0f, 1.0f) < (0.2f + 0.8f * LsUtility()) * (lsUseUp ? 0.5f : 1.0f))
		return;

	// a flash round the corner ahead, where enemies are likely (decided once a corner)
	Vector corner, beyond;
	if (LsHasNade(WEAPON_FLASHBANG) && LsNadeCorner(&corner, &beyond))
	{
		float dist = float((corner - GetEyePosition()).Length());
		bool newCorner = !m_lsNadeCornerRolled || (corner - m_lsNadeCornerAt).IsLengthGreaterThan(200.0f);
		if (newCorner && dist > 150.0f && dist < 900.0f && LsNadeHot(beyond) && !LsWithin(s_lsTeamNadeAt[team][LS_FLASH], 2.5f))
		{
			// (era doctrine: a pop flash at the corner, thrown right before going round it - cs_bot_ls_doctrine.cpp)
			int pop = LsDoctrinePopFlash(corner, beyond, dist);
			if (pop == 1)
			{
				m_lsNadeCornerRolled = true;
				m_lsNadeCornerAt = corner;
				s_lsTeamNadeAt[team][LS_FLASH] = now;
				return;
			}
			// (2: not yet - it waits till it's at the corner)
			if (pop == 0)
			{
				m_lsNadeCornerRolled = true;
				m_lsNadeCornerAt = corner;

				// more often with teammates to go in with (it's for them too); a match always
				// flashes in with the team
				float chance = use * (GetNearbyFriendCount() > 0 ? 0.8f : 0.45f);
				if (lsUseUp)
					chance = use * (GetNearbyFriendCount() > 0 ? 0.95f : 0.7f);
				Vector aim, burst;
				bool seen = true;
				if (RANDOM_FLOAT(0.0f, 1.0f) < chance && LsPlanFlash(corner, beyond, &aim, &burst, &seen)
					&& LsFlashSafe(burst, false))
				{
					s_lsTeamNadeAt[team][LS_FLASH] = now;
					m_lsNadeBurst = burst;
					LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(5.0f, 10.0f));
					return;
				}
			}
		}
	}

	// an HE at enemies heard (or just lost) round a corner
	if (LsHasNade(WEAPON_HEGRENADE) && !LsWithin(s_lsTeamNadeAt[team][LS_HE], 3.0f) && RANDOM_FLOAT(0.0f, 1.0f) < (lsUseUp ? 0.75f : 0.3f) * use)
	{
		const Vector *target = nullptr;
		if (IsNoiseHeard() && LsWithin(m_noiseTimestamp, 4.0f) && GetNoisePosition())
			target = GetNoisePosition();
		else if (GetTimeSinceLastSawEnemy() < 6.0f)
			target = &GetLastKnownEnemyPosition();

		if (target)
		{
			float dist = float((*target - pev->origin).Length());
			Vector aim, burst;
			if (dist > 350.0f && dist < 1300.0f && now >= m_lsNadeRetryAt && (m_lsNadeRetryAt = now + RANDOM_FLOAT(2.0f, 4.0f), LsPlanThrow(WEAPON_HEGRENADE, *target, 250.0f, &aim, &burst)) && LsHeSafe(this, burst))
			{
				s_lsTeamNadeAt[team][LS_HE] = now;
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(4.0f, 8.0f));
			}
		}
	}
	// (bot_ls_human 2: at contact - enemies heard 450-1400 off in the last 5 s, or seen 1.5-8 s ago and gone - the
	// grenade it has goes their way: a T's smoke to cross, else a flash popping on them, else a CT's smoke on them;
	// the HE is the branch above. One a team at a time)
	if (lsUseUp && m_lsNadePhase == 0 && now >= m_lsqNadeAt)
	{
		m_lsqNadeAt = now + RANDOM_FLOAT(1.5f, 3.0f);
		const Vector *target = nullptr;
		if (IsNoiseHeard() && LsWithin(m_noiseTimestamp, 5.0f) && GetNoisePosition())
			target = GetNoisePosition();
		else if (GetTimeSinceLastSawEnemy() > 1.5f && GetTimeSinceLastSawEnemy() < 8.0f)
			target = &GetLastKnownEnemyPosition();
		float dist = target ? float((*target - pev->origin).Length()) : 0.0f;
		if (target && dist > 450.0f && dist < 1400.0f && RANDOM_FLOAT(0.0f, 1.0f) < (0.25f + 0.35f * lsPro) * use)
		{
			int id = 0;
			if (LsHasNade(WEAPON_SMOKEGRENADE) && dist > 600.0f && !LsWithin(s_lsTeamNadeAt[team][LS_SMOKE], 12.0f) && !TheCSBots()->IsInsideSmokeCloud(target))
				id = WEAPON_SMOKEGRENADE;
			else if (LsHasNade(WEAPON_FLASHBANG) && !LsWithin(s_lsTeamNadeAt[team][LS_FLASH], 2.5f))
				id = WEAPON_FLASHBANG;
			Vector aim, burst;
			if (id && LsPlanThrow(id, *target, id == WEAPON_SMOKEGRENADE ? 300.0f : 250.0f, &aim, &burst)
				&& (id != WEAPON_FLASHBANG || LsFlashSafe(burst, false)))
			{
				s_lsTeamNadeAt[team][id == WEAPON_SMOKEGRENADE ? LS_SMOKE : LS_FLASH] = now;
				m_lsNadeBurst = burst;
				LsNadeStart(id, aim, RANDOM_FLOAT(3.0f, 6.0f));
				LsWhy(id == WEAPON_SMOKEGRENADE ? "human: smoke at contact" : "human: flash at contact");
			}
		}
	}
}

// ---- smoke --------------------------------------------------------------------------------
// The stock bots can't see through smoke (IsLineBlockedBySmoke in IsVisible). On top of that:
// an enemy it was on before the smoke cut it off still gets a moment's spray, and one
// shooting at it from in there gets shot back.

void CCSBot::LsSawClear(CBasePlayer *pPlayer)
{
	if (pPlayer == GetEnemy())
		m_lsClearSawAt = gpGlobals->time;
}

// How long it keeps shooting into smoke where its enemy went: a moment for match players,
// longer for the pub sprayers
float CCSBot::LsSmokeSprayTime()
{
	if (LsMatch())
		return 0.5f + 0.5f * LsTrait(44);
	return 0.6f + 2.2f * LsTrait(44) * (1.2f - LsSkill());
}

// In sight but for smoke (FOV and walls as usual)
bool CCSBot::LsClearLine(const Vector &spot, bool testFOV)
{
	if (testFOV && !FInViewCone(&spot))
		return false;
	TraceResult tr;
	UTIL_TraceLine(GetEyePosition(), spot, ignore_monsters, ignore_glass, edict(), &tr);
	return tr.flFraction >= 1.0f;
}

bool CCSBot::LsSeeIntoSmoke(CBasePlayer *pPlayer, bool testFOV, unsigned char *visParts)
{
	if (!LsFight() || IsBlind() || !pPlayer->IsAlive())
		return false;

	float now = gpGlobals->time;

	// being shot from in there: shoot back
	bool shotBy = (m_attacker == pPlayer && GetTimeSinceAttacked() < 1.5f)
		|| (LsWithin(m_lsShotAtAt, 1.0f) && (m_lsShotFrom - pPlayer->pev->origin).IsLengthLessThan(200.0f));

	// its enemy, lost just now: a moment on them (once each time it loses them)
	bool tracked = false;
	if (pPlayer == GetEnemy())
	{
		if (m_lsSmokeLostAt < m_lsClearSawAt)
		{
			m_lsSmokeLostAt = now;
			m_lsSmokeUntil = (now - m_lsClearSawAt < 0.5f) ? now + LsSmokeSprayTime() : 0.0f;
		}
		tracked = now < m_lsSmokeUntil;
	}
	if (!shotBy && !tracked)
		return false;

	unsigned char parts = 0;
	Vector spot = pPlayer->pev->origin;
	if (LsClearLine(spot, testFOV))
		parts |= CHEST;
	// (the eyes, as the main vision checks them)
	spot = pPlayer->pev->origin + pPlayer->pev->view_ofs;
	if (LsClearLine(spot, testFOV))
		parts |= HEAD;

	if (visParts)
		*visParts = parts;
	return parts != 0;
}

// ---- economy --------------------------------------------------------------------------------

enum { LS_BUY = 0, LS_SAVE = 1, LS_FORCE = 2 };

// What a rifle and armour cost each side (an AK or M4 and a vest)
static int LsDecentBuy(int team)
{
	// (Loner-Strike: a mode that sells no armor, mp_ls_buy_armor 0: the rifle alone)
	return ((team == CT) ? 3750 : 3150) - (LsArmorBuyable() ? 0 : KEVLAR_PRICE);
}

// the round the last pistol round was (LsTeamPlan: the one after is a force)
static int s_lastPistol = -100;
static bool LsPistolRound();
static bool LsScrimEconomy();
static bool LsWeaponMode();

// Every player on the team still has about the start money: the first round of a half (or
// of the map) whatever the start money is
static bool LsAllNearStart(int team)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || pPlayer->m_iTeam != team || FStrEq(STRING(pPlayer->pev->netname), ""))
			continue;
		if (float(pPlayer->m_iAccount) > startmoney.value + 300.0f || pPlayer->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT])
			return false;
	}
	return true;
}

// The team's call for this round: buy, save or force (worked out once, by the first of
// them to buy, so the team agrees)
static int LsTeamPlan(int team)
{
	static int s_round[2] = { -1, -1 };
	static float s_at[2] = { -100.0f, -100.0f };
	static int s_plan[2] = { LS_BUY, LS_BUY };

	int slot = LsTeamSlot(team);
	int round = LsRoundSerial();
	if (s_round[slot] == round && LsWithin(s_at[slot], 20.0f))
		return s_plan[slot];

	int n = 0, afford = 0, money = 0;
	int decent = LsDecentBuy(team);
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!pPlayer || pPlayer->m_iTeam != team || FStrEq(STRING(pPlayer->pev->netname), ""))
			continue;
		n++;
		money += pPlayer->m_iAccount;
		CBasePlayerItem *pPrimary = pPlayer->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
		if (pPlayer->m_iAccount >= decent || (pPrimary && pPlayer->IsAlive()))
			afford++;
	}

	// (a half's first round with more than pistol-round money: everyone buys what they can,
	// never a team save on the first round)
	// (a new map: last map's pistol round is no guide)
	if (CSGameRules()->m_iTotalRoundsPlayed == 0 && !LsPistolRound())
		s_lastPistol = -100;
	bool freshHalf = n > 0 && CSGameRules()->m_iTotalRoundsPlayed == 0 && LsAllNearStart(team);

	int plan = LS_BUY;
	if (n > 0 && afford < 0.6f * n && !freshHalf)
	{
		int losses = (team == CT) ? CSGameRules()->m_iNumConsecutiveCTLoses : CSGameRules()->m_iNumConsecutiveTerroristLoses;
		int avg = money / n;
		// (the round after a pistol round: the first half's or, after the swap, the second's)
		bool pistolLoss = (round == s_lastPistol + 1 && losses >= 1);
		float force = 0.0f;
		if (pistolLoss)
			force = LsMatch() ? 0.3f : 0.6f;				// the round after losing the pistols
		else if (losses >= 3 && avg >= 2000)
			force = LsMatch() ? 0.35f : 0.5f;				// enough of losing
		else if (avg >= 2600)
			force = 0.2f;
		plan = (RANDOM_FLOAT(0.0f, 1.0f) < force) ? LS_FORCE : LS_SAVE;
	}

	s_round[slot] = round;
	s_at[slot] = gpGlobals->time;
	s_plan[slot] = plan;
	return plan;
}

// What kind of round it is for a side: 1 a pistol round, 2 broke (saving), 0 neither. Asked as the round
// starts, before anyone's bought
int LsRoundMoney(int team)
{
	static int s_round = -1, s_kind[2];
	int slot = LsTeamSlot(team);
	if (s_round != LsRoundSerial())
	{
		s_round = LsRoundSerial();
		s_kind[0] = s_kind[1] = -1;
	}
	if (s_kind[slot] >= 0 || !CSGameRules())
		return Q_max(0, s_kind[slot]);
	// (a mode that hands out the guns: no buying to speak of, every round's the same)
	if (LsWeaponMode())
		return s_kind[slot] = 0;
	if (LsPistolRound())
		return s_kind[slot] = 1;
	if (LsScrimEconomy())
	{
		cvar_t *call = CVAR_GET_POINTER(team == CT ? "gm_scrim_buy_ct" : "gm_scrim_buy_t");
		return s_kind[slot] = (call && int(call->value) == 1) ? 2 : 0;
	}
	return s_kind[slot] = LsTeamPlan(team) == LS_SAVE ? 2 : 0;
}

// A mode that hands out or limits the guns (Loner-Strike's gm_weapons: knife, pistols,
// AWP, scoutz...; or the bot cvars that keep bots to one kind): stock buying only
static bool LsWeaponMode();
bool CCSBot::LsWeaponModeOn()
{
	return LsWeaponMode();
}

static bool LsWeaponMode()
{
	static cvar_t *s_weapons = nullptr;
	if (!s_weapons)
		s_weapons = CVAR_GET_POINTER("gm_weapons");
	if (s_weapons && s_weapons->value != 0.0f)
		return true;
	// (Zombie Plague: its menus hand out the guns, and a zombie picks none up)
	if (LsZpOn())
		return true;
	return cv_bot_allow_rifles.value == 0.0f || (cv_bot_allow_snipers.value == 0.0f && cv_bot_allow_pistols.value == 0.0f);
}

// A scrim (gm_scrim) runs its own team economy and calls the buys in chat: the bots follow
// that money (it caps it on an eco) rather than rolling their own save or force
static bool LsScrimEconomy()
{
	static cvar_t *s_phase = nullptr;
	if (!s_phase)
		s_phase = CVAR_GET_POINTER("gm_scrim_phase");
	return s_phase && s_phase->value > 0.0f;
}

// The pistol round (the first, or after a reset or a half: everyone on next to nothing)
static bool LsPistolRound()
{
	// (nobody with much more than the server's start money: $800 as standard, up to $1600 or so)
	if (startmoney.value >= 1600.0f)
		return false;
	float most = Q_max(1000.0f, startmoney.value + 200.0f);
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (pPlayer && (pPlayer->m_iTeam == CT || pPlayer->m_iTeam == TERRORIST) && float(pPlayer->m_iAccount) > most)
			return false;
	}
	if (CSGameRules())
		s_lastPistol = LsRoundSerial();
	return true;
}

// BuyState::OnEnter: save, force or the usual buy this round
void CCSBot::LsPlanBuy()
{
	m_lsBuyPlan = LS_BUY;
	if (!LsFight() || !LsTeamGame() || !CSGameRules() || !TheCSBots() || LsWeaponMode())
		return;
	// a scrim calls each side's buy (gm_scrim_buy_t / _ct: 0 buy, 1 save, 2 force): followed
	if (LsScrimEconomy())
	{
		cvar_t *call = CVAR_GET_POINTER(m_iTeam == CT ? "gm_scrim_buy_ct" : "gm_scrim_buy_t");
		int v = call ? int(call->value) : 0;
		if (!LsPistolRound() && !m_bHasPrimary)
			m_lsBuyPlan = v == 1 ? LS_SAVE : v == 2 ? LS_FORCE : LS_BUY;
		return;
	}

	// the pistol round, or still holding a gun from last round: the usual
	if (LsPistolRound() || m_bHasPrimary)
		return;

	// a person called this buy ("eco", "force", "full buy") and it went along with it
	if (m_lsCalledRound == LsRoundSerial())
	{
		m_lsBuyPlan = m_lsCalledPlan;
		return;
	}

	int decent = LsDecentBuy(m_iTeam);
	int teamPlan = LsTeamPlan(m_iTeam);

	if (m_iAccount >= decent)
	{
		// on a team save a match player saves too unless there's plenty; in a pub whoever
		// has the money buys
		if (teamPlan == LS_SAVE && LsMatch() && m_iAccount < decent + 2500)
			m_lsBuyPlan = LS_SAVE;
		return;
	}

	if (teamPlan == LS_FORCE)
		m_lsBuyPlan = LS_FORCE;
	else if (teamPlan == LS_BUY)
	{
		// the team's buying but it can't: something cheaper, or a save if there's next to nothing
		int least = LsMatch() ? 2000 : 1500;
		// (bot_ls_human 256: real players with $1500-2500 mostly saved - CTs ecoed 60% of rounds at that money, forced
		// 25%; these bots' CTs forced twice as often as people. The better the player, the more money it wants first)
		if (LsHuman(LSH_ECON))
			least = Q_max(least, 1500 + int(1000.0f * LsHumanEcon()));
		m_lsBuyPlan = (m_iAccount >= least) ? LS_FORCE : LS_SAVE;
	}
	else if (LsMatch())
		m_lsBuyPlan = LS_SAVE;
	else
	{
		// a pub: some always buy whatever they can (the stock buy does exactly that)
		float skill = LsSkill();
		bool spender = LsTrait(45) < 0.3f || (skill < 0.4f && LsTrait(45) < 0.55f);
		// (bot_ls_human 256: on the team's save, the better players save with it - fewer buy-anyway spenders)
		if (spender && LsHuman(LSH_ECON) && LsTrait(712) < 0.2f + 0.7f * LsHumanEcon())
			spender = false;
		m_lsBuyPlan = spender ? LS_BUY : LS_SAVE;
	}
}

// A person's buy call: in freeze time it's this round's (and it changes its plan now, if it
// hasn't a gun yet); during the round, the next one's
void CCSBot::LsCallBuy(int plan)
{
	plan = Q_max(0, Q_min(2, plan));
	bool freeze = CSGameRules() && CSGameRules()->IsFreezePeriod();
	m_lsCalledPlan = plan;
	m_lsCalledRound = LsRoundSerial() + (freeze ? 0 : 1);
	if (freeze && !m_bHasPrimary && !LsPistolRound())
		m_lsBuyPlan = plan;
}

// Topping up a pistol's magazines out of habit: nearly every good player does; a newer one, or a
// rusher or knifer in a hurry, now and then forgets and finds out mid-fight
static bool LsAmmoMinded(const CCSBot *me)
{
	float p = 0.7f + 0.27f * me->LsSkill();
	int style = me->LsStyle();
	if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER)
		p += 0.1f;
	else if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		p -= 0.15f;
	return RANDOM_FLOAT(0.0f, 1.0f) < p;
}

// A save round: nothing, or a better pistol for some when there's money for it - and bullets for
// the pistol (one emptied last round stays empty otherwise)
void CCSBot::LsBuyEco()
{
	CBasePlayerItem *pPistol = m_rgpPlayerItems[PISTOL_SLOT];
	// (a custom weapon built on the Glock or the USP isn't the stock one: kept, no Deagle over it - S-038, T-016)
	bool stockPistol = !pPistol || ((pPistol->m_iId == WEAPON_GLOCK18 || pPistol->m_iId == WEAPON_USP) && !LsKeptCustomPistol(this));
	// (a custom pistol the mode sells, if it's to this bot's taste, in the Deagle's place: cs_bot_ls_weapons.cpp)
	if (TheCSBots()->AllowPistols() && stockPistol && m_iAccount >= 1400 && LsTrait(46) < (LsMatch() ? 0.25f : 0.45f) && !LsBuyCustomPistol(m_iAccount - 700))
		ClientCommand("deagle");
	if (TheCSBots()->AllowPistols() && LsAmmoMinded(this))
		ClientCommand("secammo");
	PrintIfWatched("Saving this round.\n");
}

// A force buy with its own gun out of reach: the dearest cheaper gun that still leaves
// money for a vest (or just the dearest it can have)
void CCSBot::LsBuyForce()
{
	if (LsWeaponMode())
		return;
	struct Gun { const char *alias; int cost; int team; int kind; };	// kind: 0 rifle, 1 SMG, 2 shotgun
	static const Gun guns[] =
	{
		{ "famas", 2250, CT, 0 }, { "galil", 2000, TERRORIST, 0 },
		{ "ump45", 1700, 0, 1 }, { "m3", 1700, 0, 2 }, { "mp5", 1500, 0, 1 },
		{ "mac10", 1400, TERRORIST, 1 }, { "tmp", 1250, CT, 1 },
	};

	// (bot_ls_human 256: people forced with a Deagle and armour or a cheap rifle, hardly ever an SMG - SMG kills were 1%
	// of real kills, 5-10% of these bots'. The better the player, the surer)
	bool lsNoSmg = LsHuman(LSH_ECON) && RANDOM_FLOAT(0.0f, 1.0f) < 0.15f + 0.75f * LsHumanEcon();
	for (int pass = 0; pass < 2 && !m_bHasPrimary; pass++)
	{
		int budget = m_iAccount - (pass == 0 && LsArmorBuyable() ? 650 : 0);	// (no armor for sale: nothing kept for it)
		if (lsNoSmg)
		{
			// a cheap rifle if it fits, else the pistol force
			bool rifle = false;
			for (const Gun &g : guns)
				if (g.kind == 0 && (!g.team || g.team == m_iTeam) && g.cost <= budget && TheCSBots()->AllowRifles())
					rifle = true;
			if (!rifle)
			{
				// (a custom pistol it keeps: armor only, its pistol stays - S-038)
				if (LsKeptCustomPistol(this))
				{
					if (m_iAccount >= 650 && LsArmorBuyable())
					{
						ClientCommand("vest");
						PrintIfWatched("Force buy: armor, its own pistol kept.\n");
					}
				}
				else if (m_iAccount >= 650 + 650 && TheCSBots()->AllowPistols() && LsArmorBuyable())
				{
					ClientCommand("vest");
					ClientCommand("deagle");
					PrintIfWatched("Force buy: Deagle and armour.\n");
				}
				else if (m_iAccount >= 650 && TheCSBots()->AllowPistols() && !LsArmorBuyable() && !LsKeptCustomPistol(this))
				{
					// (no armor for sale: the Deagle, and a grenade with what's left)
					ClientCommand("deagle");
					if (TheCSBots()->AllowGrenades() && m_iAccount >= HEGRENADE_PRICE)
						ClientCommand("hegren");
					PrintIfWatched("Force buy: Deagle (no armor for sale).\n");
				}
				break;
			}
		}
		for (const Gun &g : guns)
		{
			if (g.team && g.team != m_iTeam)
				continue;
			if (g.cost > budget)
				continue;
			if (lsNoSmg && g.kind != 0)
				continue;
			if ((g.kind == 0 && !TheCSBots()->AllowRifles()) || (g.kind == 1 && !TheCSBots()->AllowSubMachineGuns())
				|| (g.kind == 2 && !TheCSBots()->AllowShotguns()))
				continue;
			// (some skip the first pick: not every force buy is the same gun)
			if (RANDOM_FLOAT(0.0f, 1.0f) < 0.25f)
				continue;
			ClientCommand(g.alias);
			PrintIfWatched("Force buy: %s.\n", g.alias);
			if (m_bHasPrimary)
				break;
		}
	}
}

// Grenades and the defuse kit, instead of the stock random picks
void CCSBot::LsBuyExtras()
{
	if (m_lsBuyPlan == LS_SAVE && !LsWeaponMode())
		LsDoctrineEcoNade();
	if (m_lsBuyPlan == LS_SAVE || LsWeaponMode())
		return;

	// a kit for each site among the CTs: not everyone, and not no one
	if (m_iTeam == CT && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB && !CSGameRules()->IsCareer() && !m_bHasDefuser)
	{
		int kits = 0, cts = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
			if (!pPlayer || pPlayer->m_iTeam != CT || !pPlayer->IsAlive())
				continue;
			cts++;
			if (pPlayer->m_bHasDefuser)
				kits++;
		}
		int want = Q_max(1, TheCSBots()->GetZoneCount());
		if (LsMatch() && cts >= 4)
			want++;
		want = Q_min(want, cts);

		bool buy;
		if (kits < want)
			buy = LsMatch() || RANDOM_FLOAT(0.0f, 1.0f) < 0.85f;		// (in a pub, someone forgets)
		else
			buy = !LsMatch() && m_iAccount > 5000 && LsTrait(47) < 0.25f;	// the one who always has one
		if (buy)
			ClientCommand("defuser");
	}

	if (!TheCSBots()->AllowGrenades())
		return;

	const char *list[5];
	int n = 0;
	float skill = LsUtility();

	if (LsNadeDumper())
	{
		// the lot, in whatever order
		const char *all[] = { "hegren", "flash", "flash", "sgren" };
		int start = RANDOM_LONG(0, 3);
		for (int k = 0; k < 4; k++)
		{
			if (RANDOM_FLOAT(0.0f, 1.0f) < 0.75f)
				list[n++] = all[(start + k) % 4];
		}
	}
	else
	{
		// (in a match all of them, but for a rated one with poor utility)
		float user = LsMatch() ? (LsUtilityRated() ? Q_min(1.0f, 0.5f + 0.6f * skill) : 1.0f) : Q_min(1.0f, 0.3f + 0.5f * skill + 0.4f * (LsTrait(42) - 0.5f));
		if (m_iTeam == TERRORIST)
		{
			if (user > 0.45f) list[n++] = "sgren";
			list[n++] = "flash";
			if (user > 0.6f) list[n++] = "flash";
			list[n++] = "hegren";
		}
		else
		{
			// (a smoke: LsBuyCtSmoke, once the rest is bought)
			list[n++] = "flash";
			list[n++] = "hegren";
			if (user > 0.75f) list[n++] = "flash";
			// (bot_ls_human 2: they do now - a smoke onto a rush heard coming)
			if (LsHuman(LSH_NADES) && user > 0.5f) list[n++] = "sgren";
		}
		// some never bother with them; the first is the one they'd have
		int keep = 0;
		for (int k = 0; k < n; k++)
		{
			if ((k == 0 && user >= 0.3f) || RANDOM_FLOAT(0.0f, 1.0f) < user)
				list[keep++] = list[k];
		}
		n = keep;
	}

	// a force buy: one at most
	if (m_lsBuyPlan == LS_FORCE)
		n = Q_min(n, 1);

	for (int k = 0; k < n; k++)
		ClientCommand(list[k]);
	LsBuyCtSmoke();
}

// ---- keeping the gun in a lost round --------------------------------------------------------

// Alone against three or more late in a round its side is losing (a T with no bomb down,
// a CT with it ticking, a CT on a hostage map): hides and keeps its rifle or AWP for next
// round instead of throwing it away. A match player nearly always does; in a pub it's the
// better players, and a few heroes never
void CCSBot::LsSaveCheck()
{
	LS_PROF("LsSaveCheck");
	if (LsWeaponMode())
		return;
	float now = gpGlobals->time;
	if (now < m_lsSaveNext || !TheCSBots() || !CSGameRules())
		return;
	m_lsSaveNext = now + RANDOM_FLOAT(0.7f, 1.2f);

	bool bombMap = TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB;
	bool planted = TheCSBots()->IsBombPlanted();

	if (m_lsSaving)
	{
		// the odds evened up: back to playing
		bool teamSave = m_iTeam == CT && planted && LsDoctrineCtSave();
		if ((GetFriendsRemaining() > 0 && !teamSave) || GetEnemiesRemaining() < (teamSave ? 1 : 2) || LsDoctrineNoSave(this))
		{
			m_lsSaving = false;
			SetDisposition(ENGAGE_AND_INVESTIGATE);
			if (IsHiding())
				Idle();
			return;
		}
		if (IsDefusingBomb())
			return;
		// the free shot it chose to take, seen through; then off that spot (the shots gave it
		// away) - the better ones move, the newer ones often stay put
		if (m_lsSaveShot)
		{
			if (IsAttacking())
			{
				m_lsSaveNext = now + 0.2f;
				return;
			}
			m_lsSaveShot = false;
			SetDisposition(SELF_DEFENSE);
			if (RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.6f * LsSkill())
			{
				TryToRetreat();
				LsTraceNote("saving: moved off after the shot");
			}
			else
				LsTraceNote("saving: stayed put after the shot");
			return;
		}
		// (a shot it was waiting to take is let go once they're out of view)
		if (!IsEnemyVisible())
			m_lsSaveShotAt = 0.0f;
		if (!IsAttacking() && IsEnemyVisible() && GetEnemy() && LsSaveFreeShot(GetEnemy()))
			return;
		// spotted while saving: out of their sight, not standing there tracking them
		if (IsAttacking() || IsEnemyVisible())
		{
			if (!IsHiding() && GetTimeSinceAttacked() > 1.0f)
				TryToRetreat();
			return;
		}

		// (era doctrine: a CT saving waits on the Ts' way out of the site, for a straggler - cs_bot_ls_doctrine.cpp)
		if (m_iTeam == CT && planted && LsDoctrineExitKill())
		{
			SetDisposition(SELF_DEFENSE);
			return;
		}
		// away from the bomb, or somewhere out of the way, only shooting if it must
		const Vector *bomb = planted ? GetGameState()->GetBombPosition() : nullptr;
		if (bomb && m_iTeam == CT && (*bomb - pev->origin).IsLengthLessThan(1500.0f))
		{
			if (!IsEscapingFromBomb())
				EscapeFromBomb();
		}
		else if (!IsHiding())
			Hide(nullptr, LsTimeLeft() + 30.0f, 1500.0f, true);
		SetDisposition(SELF_DEFENSE);
		return;
	}

	// (era doctrine: with the bomb down and the retake not on, the CTs save together - whatever they hold, nobody
	// walks in alone while the others save)
	bool teamSave = m_iTeam == CT && bombMap && planted && LsDoctrineCtSave();
	if (m_lsSaveDecided || (GetFriendsRemaining() > 0 && !teamSave) || (GetEnemiesRemaining() < 3 && !teamSave) || IsDefusingBomb() || GetHostageEscortCount() > 0
		|| LsDoctrineNoSave(this))
		return;

	// a gun worth keeping
	CBasePlayerItem *pPrimary = m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
	if (!pPrimary && !teamSave)
		return;
	WeaponClassType kind = pPrimary ? WeaponIDToWeaponClass(pPrimary->m_iId) : WEAPONCLASS_PISTOL;
	if (kind != WEAPONCLASS_RIFLE && kind != WEAPONCLASS_SNIPERRIFLE && !teamSave)
		return;

	// its side losing
	bool losing;
	if (bombMap)
		losing = (m_iTeam == TERRORIST) ? !planted : planted;
	else
		losing = (m_iTeam == CT && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_RESCUE_HOSTAGES);
	if (!losing)
		return;

	// and late
	if (!planted && LsTimeLeft() > 60.0f)
		return;

	m_lsSaveDecided = true;
	float skill = LsSkill();
	float chance = LsMatch() ? 0.9f : 0.25f + 0.6f * skill;
	if (LsTrait(48) > 0.85f)
		chance *= 0.15f;
	// a CT with the bomb down: a good player saves when the retake isn't on (no time to get there
	// and defuse, four or more Ts, or three without a kit and little time to spare), and goes for
	// it when it is; the newer ones decide more by feel either way
	if (teamSave)
		chance = LsMatch() ? 0.97f : Q_max(chance, 0.45f + 0.5f * skill);
	else if (planted && m_iTeam == CT)
	{
		const Vector *bomb = GetGameState()->GetBombPosition();
		float dist = bomb ? float((*bomb - pev->origin).Length2D()) : 1500.0f;
		float need = dist / 230.0f + (m_bHasDefuser ? 5.0f : 10.0f) + 1.0f;
		float left = TheCSBots()->GetBombTimeLeft();
		int foes = GetEnemiesRemaining();
		bool on = need < left && (foes <= 3) && (m_bHasDefuser || need + 6.0f < left);
		if (on)
			chance *= 0.6f * (1.0f - skill) + 0.05f;
		else if (need >= left)
			chance = Q_max(chance, 0.4f + 0.55f * skill);
	}
	if (RANDOM_FLOAT(0.0f, 1.0f) >= chance)
		return;

	m_lsSaving = true;
	m_lsSaveNext = now;
	LsWhy("saving its gun");
	PrintIfWatched("Alone against too many: saving my gun.\n");
}

// Saving its gun with an enemy in view who hasn't seen it: a free kill some take - it can turn
// a 1v2 into a 1v1, and the gun is still kept if it works. Decided once each time someone comes
// into view: the good and the bold mostly take it (the better ones wait a beat for them to come
// out into the open), careful ones and campers mostly let them walk past, newer ones mostly
// stay hidden. Not at someone looking its way, out of the gun's reach, or with four or more
// left. True while it's taking it (or waiting for the moment).
bool CCSBot::LsSaveFreeShot(CBasePlayer *pEnemy)
{
	float now = gpGlobals->time;
	int who = pEnemy->entindex();
	if (who < 1 || who > MAX_CLIENTS)
		return false;
	// (a fresh sighting: this one out of view a couple of seconds or more)
	bool fresh = now - m_lsSaveSeenAt[who - 1] > 2.0f;
	m_lsSaveSeenAt[who - 1] = now;
	if (m_lsSaveShotAt > 0.0f)
	{
		// (chosen for someone else, who's out of view now: let it go)
		if (who != m_lsSaveShotWho)
			m_lsSaveShotAt = 0.0f;
		else
		{
			m_lsSaveNext = now + 0.1f;
			if (now < m_lsSaveShotAt)
				return true;
			m_lsSaveShotAt = 0.0f;
			m_lsSaveShot = true;
			SetDisposition(ENGAGE_AND_INVESTIGATE);
			Attack(pEnemy);
			LsWhy("saving: a free shot");
			return true;
		}
	}
	if (!fresh)
		return false;
	m_lsSaveShotWho = who;
	if (IsPlayerLookingAtMe(pEnemy))
	{
		LsTraceNote("free shot: they're looking its way");
		return false;
	}
	if (GetEnemiesRemaining() > 3)
	{
		LsTraceNote("free shot: too many of them left");
		return false;
	}
	CBasePlayerWeapon *pGun = GetActiveWeapon();
	if (!pGun)
		return false;
	float reach;
	switch (WeaponIDToWeaponClass(pGun->m_iId))
	{
	case WEAPONCLASS_SNIPERRIFLE: reach = 3000.0f; break;
	case WEAPONCLASS_RIFLE: case WEAPONCLASS_MACHINEGUN: reach = 1600.0f; break;
	case WEAPONCLASS_SUBMACHINEGUN: reach = 900.0f; break;
	case WEAPONCLASS_PISTOL: reach = 700.0f; break;
	case WEAPONCLASS_SHOTGUN: reach = 450.0f; break;
	default: return false;
	}
	if ((pEnemy->pev->origin - pev->origin).IsLengthGreaterThan(reach))
	{
		LsTraceNote("free shot: out of the gun's reach");
		return false;
	}
	float skill = LsSkill();
	float chance = (0.1f + 0.65f * skill) * (0.75f + 0.5f * LsAggro());
	int style = LsStyle();
	if (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER)
		chance *= 0.55f;
	else if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
		chance *= 1.3f;
	int left = GetEnemiesRemaining();
	chance *= left <= 2 ? 1.2f : 0.7f;
	if (RANDOM_FLOAT(0.0f, 1.0f) >= Q_min(0.95f, chance))
	{
		LsTraceNote("free shot: let them pass");
		return false;
	}
	LsTraceNote("free shot: waiting for the moment");
	// (the moment: a newer one fires straight away, a better one lets them come out a little)
	m_lsSaveShotAt = now + RANDOM_FLOAT(0.05f, 0.25f) + RANDOM_FLOAT(0.2f, 0.9f) * skill;
	m_lsSaveNext = now + 0.1f;
	return true;
}

// Deathmatch with nothing but a knife and grenades (Gun Game's HE level): the grenade stays
// out to be thrown, not swapped for the knife
bool CCSBot::LsNadeOnly() const
{
	// (Grenade War: the same, whatever the map's scenario - an he_ map with rounds)
	if (LsNadeWar())
		return true;
	if (!TheCSBots() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEATHMATCH || m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] || !m_rgpPlayerItems[GRENADE_SLOT])
		return false;
	// (Gun Game may hand out a Glock with the grenade: still the grenade level)
	CBasePlayerItem *pPistol = m_rgpPlayerItems[PISTOL_SLOT];
	return !pPistol || pPistol->m_iId == WEAPON_GLOCK18;
}

// The pistol round: not ten vests. Each bot its own way, the same every time (from its name):
// a vest; a Deagle; a better pistol and a flash; grenades; or (a CT) a kit and a flash
bool CCSBot::LsBuyPistolRound()
{
	if (!LsFight() || !LsTeamGame() || LsWeaponMode() || !CSGameRules() || !LsPistolRound() || m_lsPistolBought)
		return false;
	m_lsPistolBought = true;
	float t = LsTrait(47);
	bool ct = m_iTeam == CT;
	// (the careful ones, campers, AWPers and the better players now and then take a spare
	// magazine: fewer run dry and end up with the knife)
	// (after the pistol it buys, not before: bought first they went into the pistol it then
	// dropped)
	// (Loner-Strike: a mode that sells no armor, mp_ls_buy_armor 0: the vest ones take one of the others)
	if (!LsArmorBuyable() && t < 0.35f)
		t = 0.35f + t * (0.65f / 0.35f);
	int style = LsStyle();
	bool spare = (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER || LsSkill() > 0.65f) && LsTrait(49) < 0.5f
		&& TheCSBots()->AllowPistols();
	if (t < 0.35f)
	{
		if (spare)
			ClientCommand("secammo");
		return false;					// the usual: a vest
	}
	// a custom pistol the mode sells, if it's to this bot's taste, instead of a stock one (cs_bot_ls_weapons.cpp)
	if (TheCSBots()->AllowPistols() && LsBuyCustomPistol(m_iAccount))
		return true;
	// (a custom pistol it already holds is kept: no stock pistol over it, S-038)
	bool pistols = TheCSBots()->AllowPistols() && !LsKeptCustomPistol(this);
	// (buys it can pay for: cs_bot_ls_tactics.cpp)
	if (cv_bot_ls_pistol_buy.value > 0.0f)
	{
		LsPistolCombo();
		return true;
	}
	if (t < 0.55f && pistols)
	{
		// (a Deagle comes with one magazine: the money left goes on more, as people do)
		ClientCommand("deagle");
		if (LsAmmoMinded(this))
			ClientCommand("secammo");
	}
	else if (t < 0.7f && pistols)
	{
		ClientCommand(ct ? "fn57" : "p228");
		if (spare)
			ClientCommand("secammo");
		if (TheCSBots()->AllowGrenades())
			ClientCommand("flash");
	}
	else if (t < 0.85f || !ct || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB)
	{
		if (TheCSBots()->AllowGrenades())
		{
			ClientCommand("flash");
			ClientCommand(RANDOM_FLOAT(0.0f, 1.0f) < 0.5f ? "flash" : "hegren");
		}
		else
			return false;
	}
	else
	{
		ClientCommand("defuser");
		if (TheCSBots()->AllowGrenades())
			ClientCommand("flash");
	}
	PrintIfWatched("Pistol round buy.\n");
	return true;
}

// A CT hiding with the bomb down and time to retake it: not one that's saving its gun, or covering
// a teammate who's on the bomb. People who know the game don't sit there: a good player goes after
// a few seconds; newer players and campers wait longer (and some never make it in time)
void CCSBot::LsPostPlantAware()
{
	LS_PROF("LsPostPlantAware");
	if (m_iTeam != CT || !TheCSBots()->IsBombPlanted() || m_lsSaving || IsDefusingBomb() || IsAttacking() || !IsHiding()
		|| LsWeaponMode() || LsOrderActive() || !IsDoingScenario())
	{
		m_lsPlantHideSince = 0.0f;
		return;
	}
	CBasePlayer *pDefuser = TheCSBots()->GetBombDefuser();
	if ((pDefuser && pDefuser != this) || !LsRetakeRush())
	{
		m_lsPlantHideSince = 0.0f;
		return;
	}
	float now = gpGlobals->time;
	if (m_lsPlantHideSince <= 0.0f)
	{
		m_lsPlantHideSince = now;
		return;
	}
	float unskilled = 1.0f - LsSkill();
	float patience = 3.0f + 9.0f * unskilled;
	int style = LsStyle();
	if (style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER)
		patience += 8.0f * unskilled;
	if (now - m_lsPlantHideSince > patience)
	{
		m_lsPlantHideSince = 0.0f;
		LsWhy("post-plant: going for the bomb");
		Idle();
	}
}

// ---- Last Stand: HE grenades into the packs ---------------------------------------------------
// Creatures bunch up at a gate, in a doorway, on the way in: an HE where three or more are close
// together (a big one counts as two, a boss as three) and a throw lands it there - led by where
// they're heading, the fuse's worth. Not at its own feet, one at a time along the line (a
// teammate's just-thrown one covers that pack), and more often the more there are. The better
// players and the ones who like grenades throw more; everyone throws some

static float s_lsLstHeAt = -100.0f;		// the defenders' last HE (any of them)

void CCSBot::LsLstNades()
{
	float now = gpGlobals->time;
	if (!LsHasNade(WEAPON_HEGRENADE) || (now >= s_lsLstHeAt && now - s_lsLstHeAt < 1.2f) || now < m_lsNadeRetryAt)
		return;

	const Vector eye = GetEyePosition();
	struct Near { Vector pos; Vector vel; float weight; };
	Near list[64];
	int count = 0;
	for (int i = 0; i < LsCreatureCount() && count < 64; i++)
	{
		ILsCreature *pCreature = LsCreatureAt(i);
		if (!pCreature || !pCreature->IsAlive() || !pCreature->Entity() || !pCreature->IsHostileTo(this))
			continue;
		entvars_t *pevC = pCreature->Vars();
		if (!pevC || (pevC->origin - pev->origin).IsLengthGreaterThan(1500.0f))
			continue;
		const LsCreatureType *t = pCreature->Type();
		// (not a flier: a grenade doesn't go up to one, and the pack it's over isn't where it is)
		if (t && t->fly)
			continue;
		float hp = pCreature->Health();
		list[count].pos = pevC->origin;
		list[count].vel = pevC->velocity;
		list[count].weight = (t && t->category == LSC_BOSS) || hp > 1200.0f ? 3.0f : hp > 300.0f ? 2.0f : 1.0f;
		count++;
	}
	if (count == 0)
		return;

	// the bunch: the creature with the most weight within 220 of it, at 350-1250 from here
	float best = 0.0f;
	Vector center, heading;
	for (int i = 0; i < count; i++)
	{
		float dist = (list[i].pos - pev->origin).Length();
		if (dist < 460.0f || dist > 1250.0f)
			continue;
		float weight = 0.0f;
		Vector sum(0, 0, 0), vel(0, 0, 0);
		int n = 0;
		for (int j = 0; j < count; j++)
		{
			if ((list[j].pos - list[i].pos).IsLengthGreaterThan(220.0f))
				continue;
			weight += list[j].weight;
			sum = sum + list[j].pos;
			vel = vel + list[j].vel;
			n++;
		}
		if (weight > best)
		{
			best = weight;
			center = sum / float(n);
			heading = vel / float(n);
		}
	}
	if (best < 3.0f)
		return;

	// (how keen: the better and the grenade-minded more, and the bigger the bunch the more)
	float chance = (0.25f + 0.12f * (best - 3.0f)) * (0.6f + 0.8f * LsNadeUse());
	if (RANDOM_FLOAT(0.0f, 1.0f) > chance)
		return;

	// (where they'll be when it goes off: about a second on, not past 250 units)
	heading.z = 0.0f;
	Vector lead = heading * 1.1f;
	if (lead.IsLengthGreaterThan(250.0f))
		lead = lead.Normalize() * 250.0f;
	Vector target = center + lead + Vector(0, 0, 16.0f);

	// (planning works out a lot of throws: not again straight away whatever comes of it)
	m_lsNadeRetryAt = now + RANDOM_FLOAT(1.0f, 2.0f);
	Vector aim, burst;
	if (!LsPlanThrow(WEAPON_HEGRENADE, target, 180.0f, &aim, &burst))
		return;
	// (an HE's blast reaches 350: the burst well clear of its own feet - at 300 the bots' own grenades were 4-11 of
	// their downs a stand, "down by a player" in the log: the bunch walks on toward it while the pin comes out, a bounce
	// off a barricade lands it shorter; and clear of the defenders beside it, friendly fire or not)
	if ((burst - pev->origin).IsLengthLessThan(420.0f) || !LsHeSafe(this, burst))
		return;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (pPlayer && pPlayer != this && pPlayer->IsAlive() && pPlayer->m_iTeam == m_iTeam && (pPlayer->pev->origin - burst).IsLengthLessThan(380.0f))
			return;
	}

	s_lsLstHeAt = now;
	m_lsNadeBurst = burst;
	LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(2.0f, 4.0f));
	LsWhy("last stand: an HE into the pack");
}

// bot_ls_human 2: a CT with a smoke, early in the round, hears two or more of them coming (footsteps or shots within
// 1500 units, fresh): a smoke onto where they're coming from, one a team at a time - the era's rush-stopper
bool CCSBot::LsHumanCtSmoke(int team)
{
	float now = gpGlobals->time;
	if (!LsHasNade(WEAPON_SMOKEGRENADE) || now < m_lsNadeRetryAt || LsWithin(s_lsTeamNadeAt[team][LS_SMOKE], 15.0f)
		|| TheCSBots()->GetElapsedRoundTime() > 75.0f || TheCSBots()->IsBombPlanted())
		return false;
	if (!IsNoiseHeard() || !LsWithin(m_noiseTimestamp, 3.0f) || !GetNoisePosition())
		return false;
	Vector at = *GetNoisePosition();
	float dist = float((at - pev->origin).Length());
	if (dist < 450.0f || dist > 1500.0f || TheCSBots()->IsInsideSmokeCloud(&at))
		return false;
	// (two or more of them: a lone footstep isn't a rush)
	int near = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && p->IsAlive() && p->m_iTeam != m_iTeam && (p->m_iTeam == CT || p->m_iTeam == TERRORIST) && (p->pev->origin - at).IsLengthLessThan(700.0f))
			near++;
	}
	if (near < 2)
		return false;
	m_lsNadeRetryAt = now + RANDOM_FLOAT(2.0f, 4.0f);
	Vector aim, burst;
	if (!LsPlanThrow(WEAPON_SMOKEGRENADE, at, 300.0f, &aim, &burst))
		return false;
	s_lsTeamNadeAt[team][LS_SMOKE] = now;
	m_lsNadeBurst = burst;
	LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(4.0f, 8.0f));
	LsWhy("human: smoke on a rush heard coming");
	return true;
}
