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

// Loner-Strike creatures: fliers (the controller, the stukabat, and any type with movement = fly)
// and the projectile a ranged type fires with projectile = 1.
//
// GoldSrc has no nav in the air, so a flier flies the ground nav at a height band (the floor plus
// its cruise height, capped by the ceiling less its hull), straight in 3D when its hull fits all
// the way, with hull feelers, room from other fliers and a slight bob. It's moved only by velocity
// on MOVETYPE_FLY (the engine moves it each frame and clips it on the world; players' games smooth
// it), never by setting its origin each think. The world sees it with the player hull that fits
// its size (32 wide: 72 tall the standing hull, 36 the crouched one).

#include "precompiled.h"

cvar_t ls_creature_flylog = { "ls_creature_flylog", "0", 0, 0.0f, nullptr };	// 1: "LSFLY" lines in the log (sims)

// ---- stats (ls_creature stats) ----------------------------------------------------------------

static struct LsFlyStats
{
	int spawned;
	int engaged;			// attacked someone
	int engaged20;			// ...within 20 s of spawning
	int escapes;			// no headway: off to a free spot
	int removed;			// stuck 20 s: removed
	int sentHome;			// stuck 20 s, one that comes back (the map's, persistent or respawning): sent home
	int solidChecks;		// hull traces at the origin (once a second each)
	int solidStarts;		// ...that started inside something
	int died;
	int diedToPlayers;
	int fired;				// projectiles
	int hits;
	int strafeShots;		// fired at someone moving across the line (over 100 u/s)
	int strafeHits;
	int refused;			// projectiles not made (the cap or the edicts)
	int maxLive;
} s_fly;

void LsFlyStatsReset()
{
	Q_memset(&s_fly, 0, sizeof(s_fly));
}

void LsFlyNoteEngaged(float after)
{
	s_fly.engaged++;
	if (after <= 20.0f)
		s_fly.engaged20++;
}

void LsFlyStatsPrint()
{
	CONSOLE_ECHO("ls_creature fliers: %d spawned, %d engaged (%d within 20 s), %d died (%d to players), %d escapes, %d removed stuck, %d sent home stuck\n",
		s_fly.spawned, s_fly.engaged, s_fly.engaged20, s_fly.died, s_fly.diedToPlayers, s_fly.escapes, s_fly.removed, s_fly.sentHome);
	CONSOLE_ECHO("ls_creature fliers: hull checks %d, started solid %d\n", s_fly.solidChecks, s_fly.solidStarts);
	CONSOLE_ECHO("ls_creature projectiles: %d fired, %d hit (%.0f%%); at a moving target %d, hit %d (%.0f%%); %d refused; %d in flight at most (now %d)\n",
		s_fly.fired, s_fly.hits, s_fly.fired ? 100.0f * s_fly.hits / s_fly.fired : 0.0f, s_fly.strafeShots, s_fly.strafeHits,
		s_fly.strafeShots ? 100.0f * s_fly.strafeHits / s_fly.strafeShots : 0.0f, s_fly.refused, s_fly.maxLive, LsProjectilesLive());
}

// A sequence's name in the entity's model ("" when there's none)
const char *LsSequenceName(CBaseEntity *pEntity, int seq)
{
	studiohdr_t *hdr = pEntity ? (studiohdr_t *)GET_MODEL_PTR(pEntity->edict()) : nullptr;
	if (!hdr || seq < 0 || seq >= hdr->numseq)
		return "";
	mstudioseqdesc_t *desc = (mstudioseqdesc_t *)((byte *)hdr + hdr->seqindex);
	return desc[seq].label;
}

// ---- CCreatureFly: the mover --------------------------------------------------------------------

// The ground nav's cost for a flier: no ledges, crouch or jump spots to mind (it's over them), and a
// ladder is a shaft it can fly up - by its length
class FlyPathCost
{
public:
	float operator()(CNavArea *area, CNavArea *fromArea, const CNavLadder *ladder)
	{
		if (!fromArea)
			return 0.0f;
		if (ladder)
			return ladder->m_length + fromArea->GetCostSoFar();
		return (*area->GetCenter() - *fromArea->GetCenter()).Length() + fromArea->GetCostSoFar();
	}
};

CCreatureFly::CCreatureFly(CLsCreature *pCreature, CCreatureImprov *pImprov)
{
	m_creature = pCreature;
	m_improv = pImprov;
	Reset();
}

void CCreatureFly::Reset()
{
	entvars_t *pev = m_creature->pev;
	m_vel = Vector(0, 0, 0);
	m_air = false;
	m_direct = false;
	m_directAt = 0.0f;
	m_sensesAt = 0.0f;
	m_floorZ = pev->origin.z - 128.0f;
	m_ceilZ = pev->origin.z + 256.0f;
	m_avoid = Vector(0, 0, 0);
	m_avoidUntil = 0.0f;
	m_sep = Vector(0, 0, 0);
	m_gateUntil = 0.0f;
	m_goalBand = 0.0f;
	m_goalBandFor = Vector(0, 0, -99999.0f);
	m_goalBandAt = 0.0f;
	m_phase = RANDOM_FLOAT(0.0f, 6.28f);
	m_holdUntil = 0.0f;
	m_speedScale = 1.0f;
	m_pathCount = 0;
	m_pathIndex = 0;
	m_pathGoal = Vector(0, 0, 0);
	m_pullAt = 0.0f;
	m_repathAt = 0.0f;
	m_pathFails = 0;
}

int CCreatureFly::HullType() const
{
	entvars_t *pev = m_creature->pev;
	return (pev->maxs.z - pev->mins.z > 36.5f) ? human_hull : head_hull;
}

Vector CCreatureFly::Center(const Vector &origin) const
{
	entvars_t *pev = m_creature->pev;
	return origin + Vector(0, 0, (pev->mins.z + pev->maxs.z) * 0.5f);
}

bool CCreatureFly::HullClear(const Vector &from, const Vector &to) const
{
	TraceResult tr;
	UTIL_TraceHull(Center(from), Center(to), ignore_monsters, HullType(), m_creature->edict(), &tr);
	return !tr.fStartSolid && !tr.fAllSolid && tr.flFraction >= 1.0f;
}

bool CCreatureFly::HullFree(const Vector &at) const
{
	TraceResult tr;
	Vector c = Center(at);
	UTIL_TraceHull(c, c, dont_ignore_monsters, HullType(), m_creature->edict(), &tr);
	return !tr.fStartSolid && !tr.fAllSolid;
}

// The height it flies at over a spot on the ground: the floor there plus its cruise height, as far
// as its hull goes up from there (a ceiling, a beam, a CLIP lid: a hull trace sees them all), never
// so low its feet touch the floor
float CCreatureFly::BandZ(const Vector &ground)
{
	entvars_t *pev = m_creature->pev;
	const LsCreatureType *t = m_creature->GetType();
	float cruise = t ? t->cruiseHeight : 128.0f;
	float low = ground.z - pev->mins.z + 12.0f;
	float high = ground.z + Q_max(cruise, 24.0f);

	TraceResult tr;
	Vector from(ground.x, ground.y, low);
	UTIL_TraceHull(Center(from), Center(Vector(ground.x, ground.y, high)), ignore_monsters, HullType(), m_creature->edict(), &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return low;

	float reached = tr.vecEndPos.z - (Center(from).z - from.z);
	return Q_max(low, (tr.flFraction < 1.0f) ? reached - 6.0f : reached);
}

void CCreatureFly::OnNewGoal(bool air)
{
	m_air = air;
	m_directAt = 0.0f;
	m_goalBandAt = 0.0f;
	m_holdUntil = 0.0f;
}

Vector CCreatureFly::GoalPoint() const
{
	const Vector &goal = m_improv->m_moveGoal;
	if (m_air)
		return goal;

	// (a spot on the ground: flown at the band over it; the band is a hull trace, kept a moment)
	CCreatureFly *self = const_cast<CCreatureFly *>(this);
	if (gpGlobals->time >= m_goalBandAt || (goal - m_goalBandFor).IsLengthGreaterThan(24.0f))
	{
		self->m_goalBandAt = gpGlobals->time + 0.5f;
		self->m_goalBandFor = goal;
		self->m_goalBand = self->BandZ(goal);
	}
	return Vector(goal.x, goal.y, m_goalBand);
}

bool CCreatureFly::ComputePath(const Vector &goal)
{
	entvars_t *pev = m_creature->pev;
	if (TheNavAreaList.empty())
		return false;

	// from the floor under it, to the floor under the goal
	Vector start(pev->origin.x, pev->origin.y, m_floorZ + 2.0f);
	Vector end = goal;
	if (m_air)
	{
		TraceResult tr;
		UTIL_TraceLine(goal, goal - Vector(0, 0, 2048), ignore_monsters, m_creature->edict(), &tr);
		end.z = tr.vecEndPos.z + 2.0f;
	}

	static CNavPath s_path;
	FlyPathCost cost;
	LsMark("flier path", m_creature->entindex());
	bool found = s_path.Compute(&start, &end, cost);
	LsMark("flier path end", m_creature->entindex());
	if (!found || s_path.GetSegmentCount() < 1)
		return false;

	m_pathCount = Q_min(s_path.GetSegmentCount(), int(MAX_FLY_PATH));
	for (int i = 0; i < m_pathCount; i++)
	{
		const CNavPath::PathSegment *seg = s_path[i];
		m_path[i] = seg ? seg->pos : end;
		m_band[i] = -1e9f;
	}
	// (a long route cut short: its last corner is the goal's direction anyway)
	m_pathIndex = (m_pathCount > 1) ? 1 : 0;
	m_pathGoal = goal;
	m_pathFails = 0;
	m_pullAt = 0.0f;
	return true;
}

// Where it steers now: the goal itself when its hull fits all the way there; else the route's next
// corner at the band (a later one as soon as that one's in reach: it doesn't fly every corner)
Vector CCreatureFly::AimPoint()
{
	entvars_t *pev = m_creature->pev;
	float now = gpGlobals->time;
	Vector goal = GoalPoint();

	if (now >= m_directAt)
	{
		m_directAt = now + 0.2f;
		m_direct = HullClear(pev->origin, goal);
	}
	if (m_direct || TheNavAreaList.empty())
		return goal;

	bool stale = !m_pathCount || (m_air ? (goal - m_pathGoal).Length() : (goal - m_pathGoal).Make2D().Length()) > 96.0f;
	if (stale && now >= m_repathAt && LsCreaturePathBudget())
	{
		if (!ComputePath(m_air ? goal : m_improv->m_moveGoal))
		{
			// (no way there: a longer wait each time, straight at it meanwhile - the stuck watch helps)
			m_pathCount = 0;
			m_repathAt = now + float(1 << Q_min(m_pathFails, 3));
			m_pathFails++;
		}
	}
	if (!m_pathCount)
		return goal;

	auto corner = [&](int i) -> Vector
	{
		if (m_band[i] < -1e8f)
			m_band[i] = BandZ(m_path[i]);
		return Vector(m_path[i].x, m_path[i].y, m_band[i]);
	};

	while (m_pathIndex < m_pathCount - 1 && (m_path[m_pathIndex] - pev->origin).Make2D().IsLengthLessThan(56.0f))
		m_pathIndex++;

	if (now >= m_pullAt && m_pathIndex < m_pathCount - 1)
	{
		m_pullAt = now + 0.2f;
		if (HullClear(pev->origin, corner(m_pathIndex + 1)))
			m_pathIndex++;
	}

	if (m_pathIndex >= m_pathCount - 1 && (m_path[m_pathCount - 1] - pev->origin).Make2D().IsLengthLessThan(64.0f))
		return goal;

	return corner(m_pathIndex);
}

// The floor and ceiling round it, the feelers, room from other fliers: 10 a second
void CCreatureFly::Senses()
{
	entvars_t *pev = m_creature->pev;
	float now = gpGlobals->time;
	Vector c = Center(pev->origin);
	float half = (pev->maxs.z - pev->mins.z) * 0.5f;
	int hull = HullType();
	TraceResult tr;

	UTIL_TraceHull(c, c - Vector(0, 0, 2048), ignore_monsters, hull, m_creature->edict(), &tr);
	m_floorZ = tr.fStartSolid ? pev->origin.z + pev->mins.z : tr.vecEndPos.z - half;
	UTIL_TraceHull(c, c + Vector(0, 0, 1024), ignore_monsters, hull, m_creature->edict(), &tr);
	m_ceilZ = tr.fStartSolid ? pev->origin.z + pev->maxs.z : tr.vecEndPos.z + half;

	if (!TheNavAreaList.empty())
	{
		Vector below(pev->origin.x, pev->origin.y, m_floorZ + 4.0f);
		CNavArea *area = TheNavAreaGrid.GetNavArea(&below);
		if (area)
			m_improv->m_lastKnownArea = area;
	}

	// a feeler ahead with its hull; shut: the most open of four ways round (up, down, left, right)
	float speed = m_vel.Length();
	if (speed > 30.0f)
	{
		Vector dir = m_vel / speed;
		float look = clamp(speed * 0.45f, 48.0f, 180.0f);
		UTIL_TraceHull(c, c + dir * look, ignore_monsters, hull, m_creature->edict(), &tr);
		if (!tr.fStartSolid && tr.flFraction < 1.0f)
		{
			// (a mode's barricade - a gate - in the way: it presses on it like the walkers, the mode's
			// gate takes the hits; that isn't stuck)
			if (tr.pHit && FClassnameIs(tr.pHit, "ls_barricade"))
				m_gateUntil = now + 0.6f;
			Vector push = tr.vecPlaneNormal * (1.0f - tr.flFraction);
			Vector right = CrossProduct(dir, Vector(0, 0, 1));
			if (right.IsLengthLessThan(0.1f))
				right = Vector(1, 0, 0);
			right.NormalizeInPlace();
			Vector up = CrossProduct(right, dir);
			const float c40 = 0.766f, s40 = 0.643f;
			Vector alts[4] = { dir * c40 + up * s40, dir * c40 - up * s40, dir * c40 + right * s40, dir * c40 - right * s40 };
			float best = tr.flFraction;
			Vector bestDir(0, 0, 0);
			for (int i = 0; i < 4; i++)
			{
				TraceResult alt;
				UTIL_TraceHull(c, c + alts[i] * look, ignore_monsters, hull, m_creature->edict(), &alt);
				if (!alt.fStartSolid && alt.flFraction > best + 0.05f)
				{
					best = alt.flFraction;
					bestDir = alts[i];
				}
			}
			m_avoid = push + bestDir * 0.9f;
			m_avoidUntil = now + 0.35f;
		}
	}

	// room from other fliers (a flock spreads out a little)
	m_sep = Vector(0, 0, 0);
	for (int i = 0; i < LsCreatureCount(); i++)
	{
		ILsCreature *pOther = LsCreatureAt(i);
		if (!pOther || !pOther->IsAlive() || pOther->Entity() == m_creature)
			continue;
		const LsCreatureType *t = pOther->Type();
		entvars_t *pevO = pOther->Vars();
		if (!t || !t->fly || !pevO)
			continue;
		Vector away = pev->origin - pevO->origin;
		float d = away.Length();
		if (d >= 80.0f || d < 0.1f)
			continue;
		m_sep = m_sep + away * ((80.0f - d) / (80.0f * d));
	}
}

void CCreatureFly::Update(float deltaT)
{
	entvars_t *pev = m_creature->pev;
	float now = gpGlobals->time;
	const LsCreatureType *t = m_creature->GetType();

	if (now >= m_sensesAt)
	{
		m_sensesAt = now + 0.1f;
		Senses();
	}

	if (m_creature->Roosting())
	{
		// (hanging: still)
		m_vel = Vector(0, 0, 0);
		pev->velocity = m_vel;
		return;
	}

	float speed = Q_max(m_improv->CurrentMaxSpeed(), 40.0f) * m_speedScale;
	Vector desired(0, 0, 0);
	bool moving = m_improv->m_hasGoal && m_improv->m_moveType != CCreatureImprov::Stopped && now >= m_holdUntil;

	if (moving)
	{
		Vector goal = GoalPoint();
		float toGoal = (goal - pev->origin).Length();
		if (toGoal < 20.0f)
		{
			m_improv->OnMoveToSuccess(m_improv->m_moveGoal);
		}
		else
		{
			Vector aim = AimPoint();
			Vector to = aim - pev->origin;
			float d = to.NormalizeInPlace();
			// (slows into the goal, not past it; a corner of the route is flown through)
			float slow = (d >= toGoal - 1.0f) ? clamp(toGoal / 160.0f, 0.2f, 1.0f) : 1.0f;
			desired = to * speed * slow;
		}
	}

	// off the floor and the ceiling
	float feet = pev->origin.z + pev->mins.z;
	float head = pev->origin.z + pev->maxs.z;
	if (feet - m_floorZ < 10.0f)
		desired.z += 80.0f;
	if (m_ceilZ - head < 4.0f)
		desired.z -= 60.0f;

	if (now < m_avoidUntil)
		desired = desired + m_avoid * Q_max(speed, 150.0f);
	desired = desired + m_sep * 140.0f;

	// a slight bob (6 units, a little over a second each way)
	const float w = 2.6f;
	desired.z += 6.0f * w * cosf(now * w + m_phase);

	// eased: no snapping from one heading to another
	float accel = speed * 2.5f + 150.0f;
	Vector dv = desired - m_vel;
	float dl = dv.Length();
	float most = accel * deltaT;
	if (dl > most)
		dv = dv * (most / dl);
	m_vel = m_vel + dv;

	float cap = Q_max(speed, 60.0f) * 1.25f;
	float len = m_vel.Length();
	if (len > cap)
		m_vel = m_vel * (cap / len);

	pev->velocity = m_vel;

	// the body: at whom it's after (a face-to or a look), else the way it's going
	bool face = false;
	Vector faceAt;
	if (m_improv->m_isFacingTo)
	{
		face = true;
		faceAt = m_improv->m_faceGoal;
	}
	else if (m_improv->m_isLookingAt && m_creature->GetTarget())
	{
		face = true;
		faceAt = m_improv->m_viewGoal;
	}

	// (a face-to - a hoverer on its target, a volley - holds whatever it does; a look only while it
	// isn't going anywhere: a swoop's pull-up flies forwards, not backwards at them)
	float yawGoal = m_improv->m_moveAngle;
	bool going = m_vel.Make2D().IsLengthGreaterThan(80.0f);
	if (face && (m_improv->m_isFacingTo || !going))
		yawGoal = UTIL_VecToYaw(faceAt - pev->origin);
	else if (m_vel.Make2D().IsLengthGreaterThan(40.0f))
		yawGoal = UTIL_VecToYaw(Vector(m_vel.x, m_vel.y, 0.0f));

	float diff = NormalizeAngle(yawGoal - m_improv->m_moveAngle);
	float step = 300.0f * deltaT;
	m_improv->m_moveAngle = NormalizeAngle(m_improv->m_moveAngle + clamp(diff, -step, step));
	pev->angles.y = m_improv->m_moveAngle;
	if (m_improv->m_isFacingTo && Q_fabs(diff) < 8.0f)
		m_improv->m_isFacingTo = false;

	// a little pitch into a dive or a climb (models' pitch: up is positive)
	float pitch = (len > 60.0f) ? clamp(m_vel.z / Q_max(speed, 1.0f) * 18.0f, -18.0f, 18.0f) : 0.0f;
	float pd = pitch - pev->angles.x;
	float ps = 90.0f * deltaT;
	pev->angles.x += clamp(pd, -ps, ps);

	(void)t;
}

// ---- the flier's mind (CLsCreature) -----------------------------------------------------------

void CLsCreature::FlyLog(const char *fmt, ...)
{
	if (ls_creature_flylog.value <= 0.0f)
		return;
	char text[256];
	va_list args;
	va_start(args, fmt);
	Q_vsnprintf(text, sizeof(text), fmt, args);
	va_end(args);
	UTIL_LogPrintf("LSFLY %.1f %s %d %s\n", gpGlobals->time, GetType()->name, entindex(), text);
}

bool CLsCreature::FlyFree(const Vector &spot) const
{
	CCreatureFly *fly = m_improv ? m_improv->Fly() : nullptr;
	return fly ? fly->HullFree(spot) : FreeSpot(spot);
}

// A free spot in the air round here (and one it can fly straight to; and out of their sight, given
// whose): a few random tries
bool CLsCreature::FindFlySpot(Vector *spot, float minR, float maxR, const Vector *hiddenFrom) const
{
	CCreatureFly *fly = m_improv ? m_improv->Fly() : nullptr;
	if (!fly)
		return false;

	Vector from = *spot;
	bool fromFree = fly->HullFree(from);
	for (int i = 0; i < 16; i++)
	{
		float yaw = RANDOM_FLOAT(0.0f, 360.0f);
		float pitch = RANDOM_FLOAT(-30.0f, 45.0f);
		float r = RANDOM_FLOAT(minR, maxR);
		Vector dir(BotCOS(pitch) * BotCOS(yaw), BotCOS(pitch) * BotSIN(yaw), BotSIN(pitch));
		Vector to = from + dir * r;
		if (!fly->HullFree(to))
			continue;
		if (fromFree && !fly->HullClear(from, to))
			continue;
		if (hiddenFrom)
		{
			TraceResult tr;
			UTIL_TraceLine(*hiddenFrom, fly->Center(to), ignore_monsters, ignore_glass, ENT(pev), &tr);
			if (tr.flFraction >= 1.0f)
				continue;
		}
		*spot = to;
		return true;
	}
	return false;
}

// Somewhere to hang: the ceiling over a spot (a hull trace up, as the barnacle finds its own), not
// the sky, high enough over the floor to be out of reach
bool CLsCreature::FindRoost(const Vector &from, Vector *spot) const
{
	CCreatureFly *fly = m_improv ? m_improv->Fly() : nullptr;
	if (!fly)
		return false;

	TraceResult tr;
	Vector c = fly->Center(from);
	UTIL_TraceHull(c, c + Vector(0, 0, 1024), ignore_monsters, fly->HullType(), ENT(pev), &tr);
	if (tr.fStartSolid || tr.flFraction >= 1.0f)
		return false;

	Vector top = tr.vecEndPos + Vector(0, 0, (pev->maxs.z - pev->mins.z) * 0.5f - 2.0f);
	TraceResult up;
	UTIL_TraceLine(top, top + Vector(0, 0, 32), ignore_monsters, ENT(pev), &up);
	if (up.flFraction < 1.0f)
	{
		const char *tex = TRACE_TEXTURE(up.pHit ? up.pHit : ENT(0), top, top + Vector(0, 0, 32));
		if (tex && !Q_stricmp(tex, "sky"))
			return false;
	}
	else
		return false;		// (a CLIP lid with open air over it: no ceiling to grip)

	Vector hang = tr.vecEndPos - Vector(0, 0, (pev->mins.z + pev->maxs.z) * 0.5f) - Vector(0, 0, 1.0f);
	if (hang.z - fly->FloorZ() < 96.0f)
		return false;

	*spot = hang;
	return true;
}

void CLsCreature::SetFlyGoal(const Vector &spot, bool air)
{
	m_flyGoal = spot;
	m_flyGoalAt = gpGlobals->time;
	if (air)
		m_improv->MoveToAir(spot);
	else
		m_improv->MoveTo(spot);
}

// Setup's part for a flier (spawn and respawn)
void CLsCreature::FlySetup()
{
	const LsCreatureType *t = GetType();
	float now = gpGlobals->time;

	pev->movetype = MOVETYPE_FLY;
	pev->flags |= FL_FLY;
	pev->flags &= ~FL_ONGROUND;
	pev->gravity = 0.0f;
	m_improv->SetFly(true);

	m_roosting = false;
	m_hasRoost = false;
	m_roostUntil = 0.0f;
	m_flyPhase = 0;
	m_flyPhaseAt = now;
	m_flyPoint = pev->origin;
	m_flyGoal = pev->origin;
	m_flyGoalAt = 0.0f;
	m_flyStuckSecs = 0;
	m_flyLastDist = 1e9f;
	m_flyLastPos = pev->origin;
	m_flyEscapeUntil = 0.0f;
	m_flyEscapes = 0;
	m_flySpawnAt = now;
	m_flyEngaged = false;
	m_nextFlap = now + RANDOM_FLOAT(0.5f, 1.5f);
	m_solidCheckAt = now + 1.0f;
	m_volleyLeft = 0;
	m_orbit = (entindex() & 1) ? 1.0f : -1.0f;
	m_dropUntil = 0.0f;
	m_headBone = -2;
	m_dirResolved = false;
	m_hangSince = 0.0f;

	// (a spot inside something - a spawner's random point by a wall: the nearest free one in the air)
	if (!FlyFree(pev->origin))
	{
		Vector spot = pev->origin;
		if (FindFlySpot(&spot, 16.0f, 160.0f))
			UTIL_SetOrigin(pev, spot);
	}

	// one that roosts and isn't hunting starts on its ceiling, when there's one right over it
	if (t->roost && m_behaviour != LSB_CHASE && FindRoost(pev->origin, &m_roostSpot))
	{
		m_hasRoost = true;
		if ((m_roostSpot - pev->origin).IsLengthLessThan(96.0f) && FlyFree(m_roostSpot))
		{
			UTIL_SetOrigin(pev, m_roostSpot);
			m_roosting = true;
			m_hangSince = now - 10.0f;
		}
	}

	s_fly.spawned++;
	FlyLog("spawn %.0f %.0f %.0f", pev->origin.x, pev->origin.y, pev->origin.z);
	if (!m_friendly)
		LsModeFlierSpawned(pev->origin);
}

// Roosting and someone noticed: it lets go and drops into the air
void CLsCreature::FlyNoticed()
{
	if (!m_roosting)
		return;
	m_roosting = false;
	m_hasRoost = false;
	m_roostUntil = 0.0f;
	m_dropUntil = gpGlobals->time + 0.4f;
	if (m_improv->Fly())
		m_improv->Fly()->SetVelocity(Vector(0, 0, -200.0f));
	m_flyPhase = 0;
	m_flyPhaseAt = gpGlobals->time;
}

void CLsCreature::FlyKilled(CBaseEntity *pKiller)
{
	// it falls out of the air (a body on the floor, not hanging there)
	m_roosting = false;
	pev->movetype = MOVETYPE_TOSS;
	pev->flags &= ~FL_FLY;
	pev->gravity = 1.0f;
	Vector v = m_improv && m_improv->Fly() ? m_improv->Fly()->Velocity() : pev->velocity;
	pev->velocity = Vector(v.x * 0.5f, v.y * 0.5f, Q_min(v.z * 0.5f, 0.0f));

	s_fly.died++;
	if (pKiller && pKiller->IsPlayer())
		s_fly.diedToPlayers++;
	// (who: a bot, a person, a creature on the players' side - a bought turret - or anything else)
	const char *by = "other";
	if (pKiller && pKiller->IsPlayer())
		by = static_cast<CBasePlayer *>(pKiller)->IsBot() ? "bot" : "human";
	else if (pKiller && LsCreatureOf(pKiller))
		by = "turret";
	FlyLog("died %.0f %s", gpGlobals->time - m_flySpawnAt, by);
}

// Wings now and then while it flies: a sound (snd_fly) and the noise the bots hear and look up at
void CLsCreature::FlyFlap()
{
	float now = gpGlobals->time;
	if (now < m_nextFlap || m_roosting)
		return;
	CCreatureFly *fly = m_improv->Fly();
	float speed = fly ? fly->Velocity().Length() : 0.0f;
	m_nextFlap = now + RANDOM_FLOAT(1.1f, 1.9f);

	const LsCreatureType *t = GetType();
	if (t->soundCount[LSS_FLY] > 0 && speed > 80.0f)
		EMIT_SOUND_DYN(edict(), CHAN_BODY, STRING(t->iszSound[LSS_FLY][RANDOM_LONG(0, t->soundCount[LSS_FLY] - 1)]), 0.7f, ATTN_NORM, 0, RANDOM_LONG(78, 96));

	// (heard even where the server has no sound files: the bots go by this, not the file)
	MakeNoise(speed > 80.0f ? 900.0f : 600.0f);
}

// The rest of a volley: a shot every fifth of a second (any ranged type with volley > 1)
void CLsCreature::FlyVolley()
{
	if (m_volleyLeft <= 0 || gpGlobals->time < m_volleyAt)
		return;

	CBaseEntity *pTarget = m_target;
	if (!pTarget || !IsHostileTo(pTarget) || m_mode == MODE_DEAD)
	{
		m_volleyLeft = 0;
		return;
	}

	m_volleyLeft--;
	m_volleyAt = gpGlobals->time + 0.2f;
	LandAttack();
}

void CLsCreature::FireProjectile(CBaseEntity *pTarget)
{
	const LsCreatureType *t = GetType();
	if (!pTarget || !t->projectile || !t->projectileIndex)
		return;

	Vector from = pev->origin + pev->view_ofs - Vector(0, 0, 10.0f);
	Vector body = pTarget->pev->origin + pTarget->pev->view_ofs * 0.4f;
	Vector dir = body - from;
	dir.NormalizeInPlace();
	Vector angles = UTIL_VecToAngles(dir);
	angles.x = -angles.x;
	angles.x += RANDOM_FLOAT(-t->spread, t->spread);
	angles.y += RANDOM_FLOAT(-t->spread, t->spread);
	UTIL_MakeVectors(angles);
	dir = gpGlobals->v_forward;

	// (from just in front of it: not inside its own box)
	from = from + dir * 12.0f;

	CLsProjectile *pBall = CLsProjectile::Fire(this, from, dir, t->projectileSpeed, m_damage, t->projectileIndex, pev->team);
	if (!pBall)
	{
		s_fly.refused++;
		return;
	}

	// (for the stats: how fast they were moving across the line - a strafing target)
	Vector v = pTarget->pev->velocity;
	v.z = 0.0f;
	Vector along = dir * DotProduct(v, dir);
	pBall->m_aimedAt = pTarget;
	pBall->m_aimedSpeed = (v - along).Make2D().Length();
	s_fly.fired++;
	if (pBall->m_aimedSpeed > 100.0f)
		s_fly.strafeShots++;
}

// (case-insensitive "contains")
static bool LsHasWord(const char *text, const char *word)
{
	int n = Q_strlen(word);
	for (const char *p = text; *p; p++)
		if (!Q_strnicmp(p, word, n))
			return true;
	return false;
}

// A hit near the head bone, for a model whose hitboxes have no groups (Half-Life's controller: the
// engine never says "head" for it)
bool CLsCreature::HeadHit(const TraceResult *ptr)
{
	if (m_headBone == -2)
	{
		m_headBone = -1;
		studiohdr_t *hdr = (studiohdr_t *)GET_MODEL_PTR(edict());
		if (hdr)
		{
			mstudiobone_t *bones = (mstudiobone_t *)((byte *)hdr + hdr->boneindex);
			for (int i = 0; i < hdr->numbones; i++)
			{
				if (LsHasWord(bones[i].name, "head"))
				{
					m_headBone = i;
					break;
				}
			}
		}
	}
	if (m_headBone < 0)
		return false;

	Vector bone, angles;
	GetBonePosition(m_headBone, bone, angles);
	return (ptr->vecEndPos - bone).IsLengthLessThan(24.0f);
}

// The mode updates for a flier (CreatureThinkBody, ten a second)
void CLsCreature::FlyThink()
{
	float now = gpGlobals->time;
	CCreatureFly *fly = m_improv->Fly();
	if (!fly)
		return;

	FlyFlap();

	// once a second: its hull at its origin, the way the engine sees it - never inside anything
	if (now >= m_solidCheckAt)
	{
		m_solidCheckAt = now + 1.0f;
		s_fly.solidChecks++;
		TraceResult tr;
		Vector c = fly->Center(pev->origin);
		UTIL_TraceHull(c, c, ignore_monsters, fly->HullType(), edict(), &tr);
		if (tr.fStartSolid || tr.fAllSolid)
		{
			s_fly.solidStarts++;
			FlyLog("solid %.0f %.0f %.0f", pev->origin.x, pev->origin.y, pev->origin.z);
			Vector spot = pev->origin;
			if (FindFlySpot(&spot, 16.0f, 128.0f))
				UTIL_SetOrigin(pev, spot);
		}
	}

	UpdateFlyStuck();

	// (off to a free spot after no headway: that first)
	if (now < m_flyEscapeUntil)
		return;

	switch (m_mode)
	{
	case MODE_HOME: UpdateFlyHome(); break;
	case MODE_CHASE: UpdateFlyChase(); break;
	case MODE_ATTACK: UpdateFlyAttack(); break;
	case MODE_SEARCH: UpdateSearch(); break;		// (its spots are on the ground: flown at the band)
	case MODE_FLEE: UpdateFlee(); break;
	default: break;
	}
}

void CLsCreature::UpdateFlyHome()
{
	const LsCreatureType *t = GetType();
	float now = gpGlobals->time;
	CCreatureFly *fly = m_improv->Fly();

	if (t->roost)
	{
		if (m_roosting)
		{
			m_improv->Stop();
			return;
		}
		if (!m_hasRoost && now >= m_waitUntil)
		{
			m_waitUntil = now + 3.0f;
			m_hasRoost = FindRoost(pev->origin, &m_roostSpot) || FindRoost(m_home, &m_roostSpot);
		}
		if (m_hasRoost)
		{
			if ((m_roostSpot - pev->origin).IsLengthLessThan(20.0f))
			{
				m_roosting = true;
				m_hangSince = now;
				m_improv->Stop();
				fly->SetVelocity(Vector(0, 0, 0));
				return;
			}
			m_improv->Walk();
			if ((m_roostSpot - m_flyGoal).IsLengthGreaterThan(8.0f) || !m_improv->HasGoal())
				SetFlyGoal(m_roostSpot, true);
			return;
		}
	}

	switch (m_behaviour)
	{
	case LSB_IDLE:
	case LSB_FLEE:
	case LSB_CHASE:
		if (m_improv->HasGoal())
			m_improv->Stop();
		break;

	case LSB_GUARD:
		if ((pev->origin - m_home).Make2D().IsLengthGreaterThan(64.0f) && !m_improv->HasGoal() && now >= m_waitUntil)
		{
			m_improv->Walk();
			SetFlyGoal(m_home, false);
		}
		break;

	default:
		// wander: a nav area near home, flown at the band, and a hover between
		if (!m_improv->HasGoal() && now >= m_waitUntil)
		{
			Vector spot;
			if (PickWanderSpot(&spot, m_guardRadius))
			{
				m_improv->Walk();
				SetFlyGoal(spot, false);
			}
			m_waitUntil = now + RANDOM_FLOAT(6.0f, 12.0f);
		}
		break;
	}

	if (now >= m_nextIdleSound)
	{
		m_nextIdleSound = now + RANDOM_FLOAT(6.0f, 15.0f);
		PlaySound(LSS_IDLE, 0.8f);
	}
}

void CLsCreature::UpdateFlyChase()
{
	const LsCreatureType *t = GetType();
	CBaseEntity *pTarget = m_target;
	float now = gpGlobals->time;
	CCreatureFly *fly = m_improv->Fly();

	if (!pTarget || !IsHostileTo(pTarget))
	{
		m_target = nullptr;
		m_hEnemy = nullptr;
		fly->SetSpeedScale(1.0f);
		if (now - m_targetSeenAt < 10.0f)
		{
			m_searchSpot = m_targetLastSeen;
			m_searchUntil = now + 10.0f;
			m_mode = MODE_SEARCH;
		}
		else
			GoHome();
		return;
	}

	// a short hang between swoops: lets go when it's time
	if (m_roosting)
	{
		if (m_roostUntil > 0.0f && now >= m_roostUntil)
			FlyNoticed();
		else
		{
			m_improv->Stop();
			return;
		}
	}

	float sinceSeen = now - m_targetSeenAt;
	if (sinceSeen > 6.0f && m_behaviour != LSB_CHASE && m_forcedTarget != pTarget)
	{
		m_target = nullptr;
		m_hEnemy = nullptr;
		m_searchSpot = m_targetLastSeen;
		m_searchUntil = now + 10.0f;
		m_mode = MODE_SEARCH;
		return;
	}

	bool seenNow = sinceSeen < 0.4f;
	Vector myCenter = fly->Center(pev->origin);
	Vector chest = pTarget->pev->origin + pTarget->pev->view_ofs * 0.4f;
	float dist3 = (chest - myCenter).Length();
	float dist2 = (chest - myCenter).Make2D().Length();

	m_improv->Run();
	m_improv->LookAt(m_targetLastSeen);

	if (t->attack == LSA_MELEE)
	{
		// the swoop: close in at the band, dive straight at them when the way's clear, bite on the way
		// through, pull up (to the ceiling a moment, or round in a circle) and come again
		switch (m_flyPhase)
		{
		case 0:
			fly->SetSpeedScale(1.0f);
			if (seenNow && dist2 < 480.0f && now >= m_nextAttack - 0.3f && fly->HullClear(pev->origin, chest - (chest - myCenter).Normalize() * 24.0f))
			{
				m_flyPhase = 1;
				m_flyPhaseAt = now;
				PlaySound(LSS_ALERT, 0.8f);
				break;
			}
			if (now >= m_nextRepath || (m_targetLastSeen - m_lastMoveTo).IsLengthGreaterThan(96.0f) || !m_improv->HasGoal())
			{
				m_nextRepath = now + RANDOM_FLOAT(0.4f, 0.7f);
				m_lastMoveTo = m_targetLastSeen;
				// (seen and its hull fits: straight there in 3D, a little above them; else the route)
				Vector over = chest + Vector(0, 0, 64.0f);
				if (seenNow && fly->HullClear(pev->origin, over))
					SetFlyGoal(over, true);
				else
					SetFlyGoal(m_targetLastSeen, false);
			}
			break;

		case 1:
			fly->SetSpeedScale(1.2f);
			SetFlyGoal(chest, true);
			if (dist3 <= t->attackRange + 24.0f && now >= m_nextAttack)
			{
				StartAttack();
				m_mode = MODE_ATTACK;
			}
			else if (now - m_flyPhaseAt > 3.0f || (!seenNow && sinceSeen > 1.0f))
			{
				m_flyPhase = 2;
				m_flyPhaseAt = now;
			}
			break;

		default:
		{
			// pull up: once, where to (the ceiling for a moment, or a point away and up)
			fly->SetSpeedScale(1.0f);
			if (now - m_flyPhaseAt < 0.15f)
			{
				Vector roost;
				if (t->roost && RANDOM_LONG(0, 1) && FindRoost(pev->origin, &roost) && roost.z - pev->origin.z < 320.0f)
				{
					m_roostSpot = roost;
					m_hasRoost = true;
					m_flyPoint = roost;
					m_roostUntil = -1.0f;	// (it hangs once it gets there)
				}
				else
				{
					Vector away = myCenter - chest;
					away.z = 0.0f;
					if (away.IsLengthLessThan(1.0f))
						away = Vector(RANDOM_FLOAT(-1, 1), RANDOM_FLOAT(-1, 1), 0);
					away.NormalizeInPlace();
					float yaw = UTIL_VecToYaw(away) + RANDOM_FLOAT(-50.0f, 50.0f);
					Vector point = pev->origin + Vector(BotCOS(yaw), BotSIN(yaw), 0.0f) * RANDOM_FLOAT(180.0f, 300.0f);
					point.z = fly->BandZ(Vector(point.x, point.y, fly->FloorZ()));
					if (!fly->HullClear(pev->origin, point))
					{
						point = pev->origin;
						if (!FindFlySpot(&point, 120.0f, 260.0f))
							point = pev->origin + Vector(0, 0, 64.0f);
					}
					m_flyPoint = point;
					m_roostUntil = 0.0f;
				}
				SetFlyGoal(m_flyPoint, true);
			}

			if (m_roostUntil < 0.0f && (m_roostSpot - pev->origin).IsLengthLessThan(24.0f))
			{
				m_roosting = true;
				m_hangSince = now;
				m_roostUntil = now + RANDOM_FLOAT(1.0f, 2.5f);
				m_improv->Stop();
				fly->SetVelocity(Vector(0, 0, 0));
				m_flyPhase = 0;
				m_flyPhaseAt = now;
				break;
			}

			bool there = (m_flyPoint - pev->origin).IsLengthLessThan(40.0f) || !m_improv->HasGoal();
			if ((there && now - m_flyPhaseAt > 0.8f) || now - m_flyPhaseAt > (m_roostUntil < 0.0f ? 3.5f : 2.2f))
			{
				m_roostUntil = 0.0f;
				m_flyPhase = 0;
				m_flyPhaseAt = now;
			}
			break;
		}
		}
		return;
	}

	// a hoverer (ranged; anything that isn't a biter): keeps its range from them, drifting round
	// them, a volley when it can see them; after a volley, sometimes out of their sight a moment
	float lo = t->hoverMin, hi = t->hoverMax;
	if (hi <= 0.0f)
	{
		lo = t->attackRange * 0.35f;
		hi = t->attackRange * 0.7f;
	}
	hi = Q_max(hi, lo + 32.0f);

	if (m_flyPhase == 2)
	{
		m_improv->FaceTo(pTarget->pev->origin);
		if (now < m_flyPhaseAt && m_improv->HasGoal())
			return;
		m_flyPhase = 0;
	}

	bool inRange = dist3 <= hi * 1.15f;
	if (!inRange || sinceSeen > 1.0f)
	{
		// closing in: straight when it fits, else the route
		if (now >= m_nextRepath || !m_improv->HasGoal())
		{
			m_nextRepath = now + RANDOM_FLOAT(0.4f, 0.7f);
			Vector toward = (chest - myCenter);
			toward.NormalizeInPlace();
			Vector spot = chest - toward * ((lo + hi) * 0.5f);
			spot.z = Q_max(spot.z, chest.z + 48.0f);
			if (seenNow && fly->HullClear(pev->origin, spot))
				SetFlyGoal(spot, true);
			else
				SetFlyGoal(m_targetLastSeen, false);
		}
		m_flyPhase = 0;
		return;
	}

	m_flyPhase = 1;
	m_improv->FaceTo(pTarget->pev->origin);

	// its spot: on the line from them out to it, kept in range, at the band over them, moving round
	// them a little each time (not a sitting duck)
	if (now >= m_nextRepath || !m_improv->HasGoal())
	{
		m_nextRepath = now + RANDOM_FLOAT(0.4f, 0.6f);
		Vector away = myCenter - chest;
		away.z = 0.0f;
		if (away.IsLengthLessThan(1.0f))
			away = Vector(1, 0, 0);
		away.NormalizeInPlace();
		float yaw = UTIL_VecToYaw(away) + m_orbit * RANDOM_FLOAT(6.0f, 12.0f);
		float r = clamp(dist2, lo, hi);
		Vector spot = chest + Vector(BotCOS(yaw), BotSIN(yaw), 0.0f) * r;
		Vector ground(spot.x, spot.y, pTarget->pev->absmin.z);
		spot.z = Q_max(fly->BandZ(ground), chest.z + 32.0f);
		if (!fly->HullClear(pev->origin, spot))
		{
			m_orbit = -m_orbit;		// (a wall that way: round the other way)
			spot = pev->origin;
		}
		m_improv->Walk();
		SetFlyGoal(spot, true);
	}

	if (seenNow && dist3 <= t->attackRange && now >= m_nextAttack && t->attack != LSA_NONE)
	{
		TraceResult tr;
		Vector eyes = pev->origin + pev->view_ofs;
		UTIL_TraceLine(eyes, chest, ignore_monsters, ignore_glass, ENT(pev), &tr);
		if (tr.flFraction >= 1.0f || tr.pHit == pTarget->edict())
		{
			m_improv->Stop();
			StartAttack();
			m_mode = MODE_ATTACK;
		}
	}
}

void CLsCreature::UpdateFlyAttack()
{
	const LsCreatureType *t = GetType();
	CBaseEntity *pTarget = m_target;
	float now = gpGlobals->time;
	CCreatureFly *fly = m_improv->Fly();

	if (!pTarget || !IsHostileTo(pTarget))
	{
		m_attackStart = 0.0f;
		m_volleyLeft = 0;
		m_mode = MODE_CHASE;
		return;
	}

	Vector chest = pTarget->pev->origin + pTarget->pev->view_ofs * 0.4f;
	Vector myCenter = fly->Center(pev->origin);

	if (t->attack == LSA_MELEE)
	{
		// the bite on the way through: it keeps flying at them, the bite lands after the wind-up if
		// they're still in reach, then it pulls up
		SetFlyGoal(chest, true);
		if (!m_attackLanded && now >= m_attackStart + t->attackDelay / m_animScale)
		{
			LandAttack();
			m_nextAttack = now + 1.0f / (t->attackRate * m_animScale);
		}
		if (m_attackLanded || (chest - myCenter).Length() > t->attackRange * 3.0f)
		{
			m_attackStart = 0.0f;
			m_mode = MODE_CHASE;
			m_flyPhase = 2;
			m_flyPhaseAt = now;
		}
		return;
	}

	// a volley: it holds still in the air, facing them
	m_improv->FaceTo(pTarget->pev->origin);
	if (m_improv->HasGoal())
		m_improv->Stop();

	if (!m_attackLanded && now >= m_attackStart + t->attackDelay / m_animScale)
	{
		LandAttack();
		m_volleyLeft = Q_max(t->volley - 1, 0);
		m_volleyAt = now + 0.2f;
		m_nextAttack = m_attackStart + 1.0f / (t->attackRate * m_animScale);
	}

	if (m_attackLanded && m_volleyLeft <= 0 && (now >= m_attackAnimEnd || now >= m_attackStart + 1.5f))
	{
		m_attackStart = 0.0f;
		m_mode = MODE_CHASE;

		// half the time: out of their sight a moment before the next one
		Vector spot = pev->origin;
		Vector eyes = pTarget->pev->origin + pTarget->pev->view_ofs;
		if (RANDOM_LONG(0, 1) && FindFlySpot(&spot, 140.0f, 320.0f, &eyes))
		{
			m_flyPhase = 2;
			m_flyPhaseAt = now + RANDOM_FLOAT(1.2f, 2.4f);
			m_improv->Run();
			SetFlyGoal(spot, true);
		}
	}
}

// Once a second: trying to get somewhere and getting nowhere. 3 s (and every 3 s after): off to a
// free spot in the air it can fly straight to, then a fresh route. 20 s: one that comes back (the map's,
// persistent or respawning) is sent home, the rest removed (and counted)
void CLsCreature::UpdateFlyStuck()
{
	float now = gpGlobals->time;
	if (now < m_nextProgress)
		return;
	m_nextProgress = now + 1.0f;

	CCreatureFly *fly = m_improv->Fly();
	bool trying = m_improv->HasGoal() && !m_improv->IsStopped() && !m_roosting && m_mode != MODE_DEAD && m_mode != MODE_ATTACK;
	Vector goal = m_improv->GetMoveGoal();
	float d = (goal - pev->origin).Length();
	float moved = (pev->origin - m_flyLastPos).Length();
	bool headway = (m_flyLastDist - d > 16.0f) || moved > 64.0f || fly->AtGate();
	m_flyLastDist = d;
	m_flyLastPos = pev->origin;

	if (!trying || headway)
	{
		m_flyStuckSecs = 0;
		return;
	}

	m_flyStuckSecs++;

	if (m_flyStuckSecs >= 20)
	{
		// (one the map defines, or that respawns, stays one of the map's: back to its spawn spot as at a
		// respawn, rather than gone for every later round. Its spot taken: again in a few seconds)
		if (m_fromMap || m_persist || m_respawn > 0.0f)
		{
			if (!SpawnSpotFree())
			{
				m_flyStuckSecs = 17;
				return;
			}
			s_fly.sentHome++;
			FlyLog("sent home %.0f %.0f %.0f", pev->origin.x, pev->origin.y, pev->origin.z);
			CONSOLE_ECHO("ls_creature: %s#%d stuck 20 s at %.0f %.0f %.0f: sent home\n", GetType()->name, entindex(), pev->origin.x, pev->origin.y, pev->origin.z);
			UTIL_LogPrintf("World triggered \"ls_creature_stuck\" (creature \"%s\") (entity \"%d\")\n", GetType()->name, entindex());
			Setup();
			return;
		}

		s_fly.removed++;
		FlyLog("removed %.0f %.0f %.0f", pev->origin.x, pev->origin.y, pev->origin.z);
		CONSOLE_ECHO("ls_creature: %s#%d stuck 20 s at %.0f %.0f %.0f: removed\n", GetType()->name, entindex(), pev->origin.x, pev->origin.y, pev->origin.z);
		UTIL_LogPrintf("World triggered \"ls_creature_stuck\" (creature \"%s\") (entity \"%d\")\n", GetType()->name, entindex());
		m_mode = MODE_DEAD;
		pev->deadflag = DEAD_DEAD;
		pev->takedamage = DAMAGE_NO;
		pev->solid = SOLID_NOT;
		LsCreatureUnregister(this);
		UTIL_Remove(this);
		return;
	}

	// (no way to whom it's after - a ledge outside a wall, up a ladder's shaft with a CLIP lid: it
	// leaves them be a while; a hunter picks the next one itself)
	if (m_flyStuckSecs == 9 && (m_mode == MODE_CHASE || m_mode == MODE_SEARCH) && (CBaseEntity *)m_forcedTarget != (CBaseEntity *)m_target)
	{
		CBaseEntity *pTarget = m_target;
		if (pTarget)
		{
			m_skipTarget = pTarget;
			m_skipUntil = now + 10.0f;
			FlyLog("gives up on %d", pTarget->entindex());
		}
		GoHome();
	}

	if (m_flyStuckSecs % 3 == 0)
	{
		Vector spot = pev->origin;
		if (FindFlySpot(&spot, 96.0f, 256.0f))
		{
			s_fly.escapes++;
			m_flyEscapes++;
			FlyLog("escape %d %.0f %.0f %.0f", m_flyStuckSecs, pev->origin.x, pev->origin.y, pev->origin.z);
			m_flyEscapeUntil = now + 1.5f;
			m_improv->Run();
			fly->Invalidate();
			m_improv->MoveToAir(spot);
			m_nextRepath = now + 1.5f;
		}
		else
			fly->Invalidate();
	}
}

void CLsCreature::UpdateFlyAnimation()
{
	float now = gpGlobals->time;
	CCreatureFly *fly = m_improv->Fly();
	if (m_mode == MODE_DEAD || !fly)
		return;

	if (m_anim == LSAN_ATTACK && now < m_attackAnimEnd && !m_fSequenceFinished)
	{
		pev->framerate = m_attackFramerate;
		return;
	}
	if (m_anim == LSAN_FLINCH && now < m_flinchUntil && !m_fSequenceFinished)
	{
		pev->framerate = 1.0f;
		return;
	}
	if (m_enraged)
		pev->renderamt = 16.0f + 12.0f * fabs(sinf(now * 5.0f));

	auto setSeq = [&](int seq, int anim, const char *what)
	{
		if (seq < 0)
			return;
		m_anim = anim;
		if (pev->sequence == seq && !(m_fSequenceFinished && !m_fSequenceLoops))
			return;
		pev->sequence = seq;
		pev->frame = 0;
		ResetSequenceInfo();
		if (ls_creature_debug.value > 3.0f)
			CONSOLE_ECHO("ls_creature: %s#%d %s -> sequence %d %s\n", GetType()->name, entindex(), what, seq, LsSequenceName(this, seq));
		FlyLog("seq %s %d %s", what, seq, LsSequenceName(this, seq));
	};

	if (m_roosting)
	{
		// the landing first (a model that has one: the stukabat's Land_ceiling), then its fidgets
		int land = LookupSequence("Land_ceiling");
		if (land >= 0 && m_anim != LSAN_ROOST && now - m_hangSince < 1.0f)
		{
			setSeq(land, LSAN_ROOST, "roost-land");
			pev->framerate = 1.0f;
			return;
		}
		if (m_anim != LSAN_ROOST || m_fSequenceFinished)
		{
			int seq = PickSequence(LSAN_ROOST);
			if (seq >= 0)
			{
				m_anim = -1;
				pev->sequence = -1;
				setSeq(seq, LSAN_ROOST, "roost");
			}
		}
		pev->framerate = 1.0f;
		return;
	}

	if (now < m_dropUntil)
	{
		setSeq(LookupActivity(ACT_FALL), LSAN_IDLE, "drop");
		pev->framerate = 1.0f;
		return;
	}

	// directions of its own (the controller: forward, backward, left, right, up, down)
	if (!m_dirResolved)
	{
		m_dirResolved = true;
		static const char *const names[6] = { "forward", "backward", "left", "right", "up", "down" };
		for (int i = 0; i < 6; i++)
			m_dirSeq[i] = LookupSequence(names[i]);
	}

	Vector v = fly->Velocity();
	float speed = v.Length();
	if (speed < 50.0f)
	{
		setSeq(m_seq[LSAN_IDLE], LSAN_IDLE, "hover");
		pev->framerate = m_animScale;
		return;
	}

	if (m_dirSeq[0] >= 0)
	{
		Vector fwd(BotCOS(pev->angles.y), BotSIN(pev->angles.y), 0.0f);
		Vector right(fwd.y, -fwd.x, 0.0f);
		float f = DotProduct(v, fwd), r = DotProduct(v, right), u = v.z;
		int pick;
		static const char *const what[6] = { "fly-forward", "fly-backward", "fly-left", "fly-right", "fly-up", "fly-down" };
		if (Q_fabs(u) > Q_fabs(f) && Q_fabs(u) > Q_fabs(r))
			pick = (u > 0.0f) ? 4 : 5;
		else if (Q_fabs(f) >= Q_fabs(r))
			pick = (f > 0.0f) ? 0 : 1;
		else
			pick = (r > 0.0f) ? 3 : 2;
		if (m_dirSeq[pick] >= 0)
		{
			setSeq(m_dirSeq[pick], LSAN_RUN, what[pick]);
			pev->framerate = 1.0f;
			return;
		}
	}

	setSeq(m_seq[LSAN_RUN], LSAN_RUN, "fly");
	float ref = Q_max(m_runSpeed, 100.0f);
	pev->framerate = clamp(speed / ref * 1.1f, 0.8f, 1.5f);
}

// ---- the projectile ----------------------------------------------------------------------------

LINK_ENTITY_TO_CLASS(ls_creature_ball, CLsProjectile, CCSEntity)

static int s_projLive = 0;

int LsProjectilesLive()
{
	// (counted for real: a cheap walk of the class)
	int n = 0;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "ls_creature_ball")))
		if (!(pEnt->pev->flags & FL_KILLME))
			n++;
	s_projLive = n;
	return n;
}

void CLsProjectile::Spawn()
{
	pev->movetype = MOVETYPE_FLY;
	pev->solid = SOLID_BBOX;
	pev->rendermode = kRenderTransAdd;
	pev->renderamt = 255;
	pev->rendercolor = Vector(255, 255, 255);
	pev->scale = 0.5f;
	pev->gravity = 0.0f;
}

CLsProjectile *CLsProjectile::Fire(CLsCreature *pOwner, const Vector &from, const Vector &dir, float speed, float damage, int sprite, int team)
{
	if (!pOwner || !sprite)
		return nullptr;

	// a cap on how many are in flight, and a margin of free edicts (the players' items, effects)
	if (LsProjectilesLive() >= LS_PROJECTILE_MAX || NUMBER_OF_ENTITIES() > gpGlobals->maxEntities - 120)
		return nullptr;

	edict_t *pEdict = CREATE_NAMED_ENTITY(MAKE_STRING("ls_creature_ball"));
	if (FNullEnt(pEdict))
		return nullptr;
	CLsProjectile *pBall = GET_PRIVATE<CLsProjectile>(pEdict);
	if (!pBall)
	{
		REMOVE_ENTITY(pEdict);
		return nullptr;
	}

	pBall->Spawn();
	MAKE_STRING_CLASS("ls_creature_ball", pBall->pev);
	pBall->pev->modelindex = sprite;
	pBall->pev->model = pOwner->GetType()->iszProjectile;
	UTIL_SetSize(pBall->pev, Vector(-2, -2, -2), Vector(2, 2, 2));
	UTIL_SetOrigin(pBall->pev, from);
	pBall->pev->velocity = dir * speed;
	pBall->pev->angles = UTIL_VecToAngles(dir);
	pBall->pev->owner = pOwner->edict();
	pBall->pev->team = team;
	pBall->m_owner = pOwner;
	pBall->m_damage = damage;
	pBall->m_team = team;
	pBall->m_frames = float(MODEL_FRAMES(sprite));
	pBall->m_dieAt = gpGlobals->time + clamp(2200.0f / Q_max(speed, 50.0f), 1.0f, 6.0f);
	pBall->m_aimedAt = nullptr;
	pBall->m_aimedSpeed = 0.0f;
	pBall->SetThink(&CLsProjectile::BallThink);
	pBall->SetTouch(&CLsProjectile::BallTouch);
	pBall->pev->nextthink = gpGlobals->time + 0.1f;

	int live = LsProjectilesLive();
	s_fly.maxLive = Q_max(s_fly.maxLive, live);
	if (ls_creature_flylog.value > 1.0f)
		UTIL_LogPrintf("LSFLY %.1f ball %d fired at %.0f %.0f %.0f vel %.0f %.0f %.0f solid %d move %d\n", gpGlobals->time, pBall->entindex(),
			from.x, from.y, from.z, pBall->pev->velocity.x, pBall->pev->velocity.y, pBall->pev->velocity.z, pBall->pev->solid, pBall->pev->movetype);
	return pBall;
}

#ifdef REGAMEDLL_API
void CLsProjectile::OnDestroy()
{
	if (ls_creature_flylog.value > 1.0f)
		UTIL_LogPrintf("LSFLY %.1f ball %d gone at %.0f %.0f %.0f\n", gpGlobals->time, entindex(), pev->origin.x, pev->origin.y, pev->origin.z);
	CBaseEntity::OnDestroy();
}
#endif

void CLsProjectile::BallThink()
{
	pev->nextthink = gpGlobals->time + 0.1f;
	if (ls_creature_flylog.value > 1.0f)
		UTIL_LogPrintf("LSFLY %.1f ball %d think at %.0f %.0f %.0f\n", gpGlobals->time, entindex(), pev->origin.x, pev->origin.y, pev->origin.z);
	if (m_frames > 1.0f)
		pev->frame = Q_fmod(pev->frame + 1.0f, m_frames);
	if (gpGlobals->time >= m_dieAt)
	{
		if (ls_creature_flylog.value > 0.0f)
			UTIL_LogPrintf("LSFLY %.1f ball %d proj 0 %.0f expired\n", gpGlobals->time, entindex(), m_aimedSpeed);
		SetTouch(nullptr);
		UTIL_Remove(this);
	}
}

void CLsProjectile::BallTouch(CBaseEntity *pOther)
{
	if (ls_creature_flylog.value > 1.0f)
		UTIL_LogPrintf("LSFLY %.1f ball %d touch %s %d kill %d\n", gpGlobals->time, entindex(), pOther ? STRING(pOther->pev->classname) : "-",
			pOther ? pOther->entindex() : -1, (pev->flags & FL_KILLME) ? 1 : 0);
	if (pev->flags & FL_KILLME)
		return;

	CBaseEntity *pOwner = m_owner;
	entvars_t *pevOwner = pOwner ? pOwner->pev : pev;

	// its own side: through them (the collision rule lets it pass; this is the safety net)
	ILsCreature *pCreature = LsCreatureOf(pOther);
	bool sameSide = pCreature && pOther->pev->team == m_team;

	if (!sameSide && pOther && pOther->pev->takedamage != DAMAGE_NO && pOther->IsAlive())
	{
		// (a friendly creature's ball never hurts a player)
		bool skip = pOther->IsPlayer() && m_team == 1;
		if (!skip)
		{
			pOther->TakeDamage(pev, pevOwner, m_damage, DMG_ENERGYBEAM);
			if (pOther->IsPlayer())
			{
				pOther->pev->punchangle.x = RANDOM_FLOAT(-3.0f, 3.0f);
				pOther->pev->punchangle.z = RANDOM_FLOAT(-3.0f, 3.0f);
			}
			if (pOther == (CBaseEntity *)m_aimedAt || pOther->IsPlayer())
			{
				s_fly.hits++;
				if (m_aimedSpeed > 100.0f)
					s_fly.strafeHits++;
			}
			CLsCreature *pShooter = pOwner ? static_cast<CLsCreature *>(pOwner) : nullptr;
			if (pShooter && LsCreatureOf(pShooter))
			{
				const LsCreatureType *t = pShooter->GetType();
				if (t && t->soundCount[LSS_HIT] > 0)
					EMIT_SOUND_DYN(edict(), CHAN_WEAPON, STRING(t->iszSound[LSS_HIT][RANDOM_LONG(0, t->soundCount[LSS_HIT] - 1)]), VOL_NORM, ATTN_NORM, 0, PITCH_NORM);
			}
		}
	}
	else if (sameSide)
		return;

	if (ls_creature_flylog.value > 0.0f)
		UTIL_LogPrintf("LSFLY %.1f ball %d proj %d %.0f %s\n", gpGlobals->time, entindex(),
			(!sameSide && pOther && pOther->IsPlayer()) ? 1 : 0, m_aimedSpeed, pOther ? STRING(pOther->pev->classname) : "world");

	// a small flash where it ends
	MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, pev->origin);
		WRITE_BYTE(TE_SPRITE);
		WRITE_COORD(pev->origin.x);
		WRITE_COORD(pev->origin.y);
		WRITE_COORD(pev->origin.z);
		WRITE_SHORT(pev->modelindex);
		WRITE_BYTE(8);		// scale
		WRITE_BYTE(200);	// brightness
	MESSAGE_END();

	SetTouch(nullptr);
	SetThink(nullptr);
	pev->velocity = Vector(0, 0, 0);
	UTIL_Remove(this);
}
