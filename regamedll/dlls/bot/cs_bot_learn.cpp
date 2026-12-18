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

// Loner-Strike tests: bot_ls_learn_dbg "x1 y1 x2 y2" - the learner says why each step out of a node in that box
// failed (a map whose nav stops short: what stopped it)
extern cvar_t cv_bot_ls_nav_drop;
cvar_t cv_bot_ls_learn_dbg = { "bot_ls_learn_dbg", "", FCVAR_SERVER, 0.0f, nullptr };
// Loner-Strike: stairs steeper than the learner's straight look takes - badday's finish stairs rise 16 a tread 8 deep, two up
// for one along, within a step each: the line between two samples 25 apart meets the treads' noses and the slope check reads
// the risers, so no nav went up them though anyone walks them. Walked here as a player would, a few units at a time, a step
// up or down at most each time, room overhead all the way
static bool LsStairWalk(const Vector &from, const Vector &to)
{
	// (with the player's own hull: a ramp too steep to stand on can carry steps of player clip that a point trace never
	// sees - badday's finish ramps read 63 degrees to a line, and players walk up them)
	Vector cur = from;
	Vector2D d = (to - from).Make2D();
	float len = d.Length();
	if (len < 1.0f || Q_fabs(to.z - from.z) > 4.0f * StepHeight)
		return false;
	d = d / len;
	for (float a = 4.0f; ; a += 4.0f)
	{
		bool last = a >= len;
		Vector2D xy = last ? to.Make2D() : from.Make2D() + d * a;
		TraceResult tr;
		// (along at a step's height over where it stands, then down onto the footing)
		float up = cur.z + StepHeight + 1.0f + HalfHumanHeight;
		UTIL_TraceHull(Vector(cur.x, cur.y, up), Vector(xy.x, xy.y, up), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction < 1.0f)
			return false;
		UTIL_TraceHull(Vector(xy.x, xy.y, up), Vector(xy.x, xy.y, cur.z - StepHeight - 1.0f + HalfHumanHeight), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
			return false;
		cur = Vector(xy.x, xy.y, tr.vecEndPos.z - HalfHumanHeight);
		if (last)
			return Q_fabs(cur.z - to.z) <= StepHeight;
	}
}

static bool LsLearnDbg(const Vector &at)
{
	const char *b = cv_bot_ls_learn_dbg.string;
	if (!b || !b[0])
		return false;
	float x1, y1, x2, y2;
	if (sscanf(b, "%f %f %f %f", &x1, &y1, &x2, &y2) != 4)
		return false;
	return at.x >= Q_min(x1, x2) && at.x <= Q_max(x1, x2) && at.y >= Q_min(y1, y2) && at.y <= Q_max(y1, y2);
}

// ---- Loner-Strike: links a player's body makes --------------------------------------------------------------------------
// A nav link up more than a player gets (the far area's lowest corner more than 66 over the near one's highest: no part of
// it within a crouch-jump of any part of the near one) is a move only where something carries the body: a ladder, a
// teleport, a push, a lift, door, platform, train or vehicle, water swum up and climbed out of, or - learned with
// bot_ls_nav_boost - a teammate's head (132 at most). Or the nav's heights are off there: a player's hull set down at each
// end stands within a crouch-jump. Anything else no player does: the bots take it as the short way and stand under the
// wall. The learner checks its own nav with this before saving it (it should find none), and bot_nav_check lists them in
// the nav loaded. The same rules as scripts/navfix/navlinks.py in the app, which checks .nav files offline
extern cvar_t cv_bot_ls_nav_boost;	// (cs_bot_ls_ze.cpp)

const float LsNavLinkRise = 66.0f;		// (the cut: lowest far corner over highest near corner)
const float LsNavLinkJump = 63.0f;		// (a person's crouch-jump)
const float LsNavLinkBoost = 132.0f;	// (a standing teammate's head and a crouch-jump)

struct LsCarry { Vector lo, hi; int kind; };	// kind: 0 ladder, 1 teleport, 2 push, 3 mover, 4 water
static const char *const s_lsCarryName[] = { "ladder", "teleport", "push", "mover", "water" };

static void LsCarryAdd(std::vector<LsCarry> &out, const Vector &lo, const Vector &hi, int kind)
{
	LsCarry c;
	c.lo = lo;
	c.hi = hi;
	c.kind = kind;
	out.push_back(c);
}

static void LsBoxGrow(Vector &lo, Vector &hi, const Vector &lo2, const Vector &hi2)
{
	lo.x = Q_min(lo.x, lo2.x); lo.y = Q_min(lo.y, lo2.y); lo.z = Q_min(lo.z, lo2.z);
	hi.x = Q_max(hi.x, hi2.x); hi.y = Q_max(hi.y, hi2.y); hi.z = Q_max(hi.z, hi2.z);
}

// Where things carry a player: ladders, teleports, pushes, water, and everything that moves with a player on it, over all
// of its travel (a door or lift at both its ends, a train at every stop on its path)
static void LsCarriers(std::vector<LsCarry> &out)
{
	out.clear();
	static const char *const fixed[] = { "func_ladder", "trigger_teleport", "trigger_push", "func_water" };
	static const int fixedKind[] = { 0, 1, 2, 4 };
	for (int k = 0; k < 4; k++)
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, fixed[k])) != nullptr;)
			LsCarryAdd(out, pEnt->pev->absmin, pEnt->pev->absmax, fixedKind[k]);
	// (a crusher carries nobody: ze_mario_tower_lg's 'trampa_mario', a func_door with dmg 9999, stood beside learned links 760 up)
	for (const char *cls : { "func_door", "func_plat", "func_platrot" })
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
		{
			if (pEnt->pev->dmg >= 100.0f)
				continue;
			CBaseToggle *pT = static_cast<CBaseToggle *>(pEnt);
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
			for (const Vector &at : { pT->m_vecPosition1, pT->m_vecPosition2 })
			{
				Vector shift = at - pEnt->pev->origin;
				LsBoxGrow(lo, hi, pEnt->pev->absmin + shift, pEnt->pev->absmax + shift);
			}
			LsCarryAdd(out, lo, hi, 3);
		}
	for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, "func_door_rotating")) != nullptr;)
		if (pEnt->pev->dmg < 100.0f)
			LsCarryAdd(out, pEnt->pev->absmin, pEnt->pev->absmax, 3);
	for (const char *cls : { "func_train", "func_tracktrain" })
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
		{
			if (pEnt->pev->dmg >= 100.0f)
				continue;
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax, size = hi - lo;
			const char *next = FStringNull(pEnt->pev->target) ? nullptr : STRING(pEnt->pev->target);
			edict_t *pFirst = nullptr;
			for (int n = 0; next && next[0] && n < 64; n++)
			{
				edict_t *pStop = FIND_ENTITY_BY_TARGETNAME(nullptr, next);
				if (FNullEnt(pStop) || pStop == pFirst)
					break;
				if (!pFirst)
					pFirst = pStop;
				const Vector &o = pStop->v.origin;
				Vector half(size.x * 0.5f, size.y * 0.5f, size.z * 1.5f);
				LsBoxGrow(lo, hi, o - half, o + half);
				next = FStringNull(pStop->v.target) ? nullptr : STRING(pStop->v.target);
			}
			LsCarryAdd(out, lo, hi, 3);
		}
	for (const char *cls : { "func_vehicle", "func_pushable" })
		for (CBaseEntity *pEnt = nullptr; (pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr;)
			LsCarryAdd(out, pEnt->pev->absmin - Vector(200, 200, 0), pEnt->pev->absmax + Vector(200, 200, 200), 3);
}

static float LsCornerZ(const CNavArea *A, bool high)
{
	float z = A->GetCorner(NORTH_WEST)->z;
	for (int c = 1; c < NUM_CORNERS; c++)
		z = high ? Q_max(z, A->GetCorner((NavCornerType)c)->z) : Q_min(z, A->GetCorner((NavCornerType)c)->z);
	return z;
}

// (a link from A up to B that no part of B is within a crouch-jump of any part of A - the course learner's moves make one only up
// a ladder or through a teleport, a push or a lift: the body flood climbs ladders foot to top)
static const char *LsNavLinkKind(const CNavArea *A, const CNavArea *B, const std::vector<LsCarry> &carry, bool boosts, float *riseOut);
static std::vector<LsCarry> s_lsCarryLearn;
void LsNavLinkCarriersRead()
{
	LsCarriers(s_lsCarryLearn);
}
bool LsNavLinkTooHigh(const CNavArea *A, const CNavArea *B)
{
	if (LsCornerZ(B, false) - LsCornerZ(A, true) <= LsNavLinkRise)
		return false;
	const char *kind = LsNavLinkKind(A, B, s_lsCarryLearn, cv_bot_ls_nav_boost.value > 0.0f, nullptr);
	return kind && FStrEq(kind, "none");
}

static bool LsCarryTouches(const CNavArea *A, const LsCarry &c, float m, float zm)
{
	const Extent *e = A->GetExtent();
	return e->lo.x - m <= c.hi.x && c.lo.x <= e->hi.x + m && e->lo.y - m <= c.hi.y && c.lo.y <= e->hi.y + m
		&& LsCornerZ(A, false) - zm <= c.hi.z && c.lo.z <= LsCornerZ(A, true) + zm;
}

static bool LsWetAt(const Vector &p, const std::vector<LsCarry> &carry)
{
	int c = POINT_CONTENTS(p);
	if (c == CONTENTS_WATER || c == CONTENTS_SLIME || c == CONTENTS_LAVA)
		return true;
	for (const LsCarry &w : carry)
		if (w.kind == 4 && p.x > w.lo.x && p.x < w.hi.x && p.y > w.lo.y && p.y < w.hi.y && p.z > w.lo.z && p.z < w.hi.z)
			return true;
	return false;
}

// The floor a player's hull comes to rest on dropped at (x, y) from just over z: false if it starts in solid, falls more
// than 40, or lands more than 24 off z (another floor than the area's)
static bool LsHullFloorNear(float x, float y, float z, float *floor)
{
	for (int h = 0; h < 2; h++)
	{
		const float off = h ? 18.0f : HalfHumanHeight;
		TraceResult tr;
		UTIL_TraceHull(Vector(x, y, z + 8.0f + off), Vector(x, y, z - 40.0f + off), ignore_monsters, h ? head_hull : human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			continue;
		float f = tr.vecEndPos.z - off;
		if (Q_fabs(f - z) <= 24.0f)
		{
			*floor = f;
			return true;
		}
	}
	return false;
}

// Where a player stands on A: spots 16 in from its edges every 8 units, not under `other` (a platform on a big floor area),
// nearest `other` (or `toward`); the first ten tried
static bool LsFloorSpot(const CNavArea *A, const CNavArea *other, const Vector &toward, Vector *spot)
{
	const Extent *e = A->GetExtent();
	float ix = Q_min(16.0f, (e->hi.x - e->lo.x) * 0.5f), iy = Q_min(16.0f, (e->hi.y - e->lo.y) * 0.5f);
	auto rectDist = [](const Vector2D &p, const Extent *r, float pad) -> float {
		float dx = Q_max(Q_max(r->lo.x - pad - p.x, 0.0f), p.x - r->hi.x - pad);
		float dy = Q_max(Q_max(r->lo.y - pad - p.y, 0.0f), p.y - r->hi.y - pad);
		return Vector2D(dx, dy).Length();
	};
	std::vector<std::pair<float, Vector2D>> pts;
	for (int pass = 0; pass < 2 && pts.empty(); pass++)
		for (float x = e->lo.x + ix; x <= e->hi.x - ix + 0.01f; x += 8.0f)
			for (float y = e->lo.y + iy; y <= e->hi.y - iy + 0.01f; y += 8.0f)
			{
				Vector2D p(x, y);
				if (other && pass == 0 && rectDist(p, other->GetExtent(), 16.0f) <= 0.0f)
					continue;
				pts.push_back(std::make_pair(other ? rectDist(p, other->GetExtent(), 0.0f) : (p - toward.Make2D()).Length(), p));
			}
	if (pts.empty())
		return false;
	std::sort(pts.begin(), pts.end(), [](const std::pair<float, Vector2D> &a, const std::pair<float, Vector2D> &b) { return a.first < b.first; });
	for (size_t i = 0; i < pts.size() && i < 10; i++)
	{
		float z = A->GetZ(pts[i].second.x, pts[i].second.y), f;
		if (LsHullFloorNear(pts[i].second.x, pts[i].second.y, z, &f))
		{
			*spot = Vector(pts[i].second.x, pts[i].second.y, f);
			return true;
		}
	}
	*spot = Vector(pts[0].second.x, pts[0].second.y, A->GetZ(pts[0].second.x, pts[0].second.y));
	return false;
}

// What makes the move from A up to B: nullptr for a link that isn't up more than a player gets, "none" for one nothing makes
static const char *LsNavLinkKind(const CNavArea *A, const CNavArea *B, const std::vector<LsCarry> &carry, bool boosts, float *riseOut)
{
	float rise = LsCornerZ(B, false) - LsCornerZ(A, true);
	if (riseOut)
		*riseOut = rise;
	// (down further than a fall a player lives through from full health - PLAYER_FATAL_FALL_SPEED 1100: 1100^2 / 1600, 756 -
	// unless it ends in water or a teleport catches it, or a ladder or a lift takes the body down)
	float drop = LsCornerZ(A, false) - LsCornerZ(B, true);
	if (drop > 756.0f)
	{
		if (riseOut)
			*riseOut = -drop;
		Vector land;
		B->GetClosestPointOnArea(A->GetCenter(), &land);
		if (LsWetAt(land + Vector(0, 0, 8), carry) || LsWetAt(*B->GetCenter() + Vector(0, 0, 8), carry))
			return s_lsCarryName[4];
		for (const LsCarry &c : carry)
			if ((c.kind == 1 && (LsCarryTouches(A, c, 24.0f, drop + 80.0f) || LsCarryTouches(B, c, 24.0f, 80.0f)))
				|| ((c.kind == 0 || c.kind == 3) && LsCarryTouches(A, c, 40.0f, 80.0f) && LsCarryTouches(B, c, 40.0f, 80.0f)))
				return s_lsCarryName[c.kind];
		return "fall";
	}
	if (rise <= LsNavLinkRise)
		return nullptr;
	for (const LsCarry &c : carry)
		if (c.kind == 0 && LsCarryTouches(A, c, 40.0f, 80.0f)
			&& c.lo.z <= LsCornerZ(A, true) + 110.0f && c.hi.z >= LsCornerZ(B, false) - 64.0f)	// (by the near area, where you get on - jail_rehab's floor under its cage wall, 200 off the cage ladder, was linked up to the cage - and spanning the climb: its foot in reach over the near floor - a standing hull is 72 tall, and a jump - its top by the far one)
			return s_lsCarryName[0];
	for (const LsCarry &c : carry)
		if ((c.kind == 1 || c.kind == 2) && LsCarryTouches(A, c, 24.0f, 80.0f))
			return s_lsCarryName[c.kind];
	for (const LsCarry &c : carry)
		if (c.kind == 3 && LsCarryTouches(A, c, 32.0f, 40.0f) && LsCarryTouches(B, c, 32.0f, 40.0f))
			return s_lsCarryName[3];
	Vector qa, qb;
	bool fa = LsFloorSpot(A, B, *B->GetCenter(), &qa);
	bool fb = LsFloorSpot(B, nullptr, qa, &qb);
	(void)fa;
	(void)fb;
	float up = qb.z - qa.z;
	if (riseOut)
		*riseOut = up;
	// (swum up: water - slime, lava - over the near end, and a player at its surface climbs out onto a floor up to about 36
	// over it (PM_CheckWaterJump: a wall at the waist, clear at the head; 40 taken) against a face under the far edge -
	// not off a deck over the water on posts; or the far end wet too)
	if (LsWetAt(qa + Vector(0, 0, 8), carry))
	{
		float s = qa.z + 8.0f;
		while (s < qb.z + 40.0f && LsWetAt(Vector(qa.x, qa.y, s + 1.0f), carry))
			s += 1.0f;
		Vector mid = (qa + qb) * 0.5f;
		while (s < qb.z + 40.0f && LsWetAt(Vector(mid.x, mid.y, s + 1.0f), carry))
			s += 1.0f;
		// (the face at the waist - 8 over the origin of a player at the surface: just under the water or just over it, a
		// grate's bar over a pool counts (ze_blackmesa_cave) - in the world or a brush entity: a line toward the far spot meets it)
		bool face = false;
		static const float off[9][2] = { { 0, 0 }, { 8, 0 }, { -8, 0 }, { 0, 8 }, { 0, -8 }, { 16, 0 }, { -16, 0 }, { 0, 16 }, { 0, -16 } };
		for (int i = 0; i < 9 && !face; i++)
			face = POINT_CONTENTS(Vector(qb.x + off[i][0], qb.y + off[i][1], s - 6.0f)) == CONTENTS_SOLID;
		Vector2D toB = (qb - qa).Make2D();
		toB = toB.IsLengthGreaterThan(1.0f) ? toB.Normalize() : Vector2D(1, 0);
		for (float h : { -6.0f, 8.0f })
		{
			if (face)
				break;
			TraceResult tf;
			Vector from(qa.x, qa.y, s + h), to(qa.x + toB.x * (80.0f + (qb - qa).Make2D().Length()), qa.y + toB.y * (80.0f + (qb - qa).Make2D().Length()), s + h);
			UTIL_TraceLine(from, to, ignore_monsters, nullptr, &tf);
			face = !tf.fStartSolid && tf.flFraction < 1.0f && Q_fabs(tf.vecPlaneNormal.z) < 0.3f;
		}
		if (LsWetAt(qb + Vector(0, 0, 8), carry) || (qb.z <= s + 40.0f && face))
			return s_lsCarryName[4];
	}
	if (up <= LsNavLinkJump + 1.0f)
		return "navz";
	if (boosts && up <= LsNavLinkBoost)
		return "boost";
	return "none";
}

// The nav's links nothing makes: listed (the first `say`), and taken out with fix. Returns how many there were
int LsNavLinkCheck(bool fix, int say, bool boosts)
{
	std::vector<LsCarry> carry;
	LsCarriers(carry);
	std::vector<std::pair<CNavArea *, CNavArea *>> bad;
	static const char *const kindNames[] = { "ladder", "teleport", "push", "mover", "water", "navz", "boost", "none", "fall" };
	int kinds[9] = {};
	int said = 0;
	for (CNavArea *A : TheNavAreaList)
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dir); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dir, k);
				if (!B || B == A)
					continue;
				float up = 0.0f;
				const char *kind = LsNavLinkKind(A, B, carry, boosts, &up);
				if (!kind)
					continue;
				for (int n = 0; n < 9; n++)
					if (FStrEq(kind, kindNames[n]))
						kinds[n]++;
				if (!FStrEq(kind, "none") && !FStrEq(kind, "fall"))
					continue;
				bad.push_back(std::make_pair(A, B));
				if (said++ < say)
					CONSOLE_ECHO(up >= 0.0f ? "  nav check: #%u (%.0f %.0f %.0f) -> #%u (%.0f %.0f %.0f): %.0f up, nothing a player climbs\n" : "  nav check: #%u (%.0f %.0f %.0f) -> #%u (%.0f %.0f %.0f): %.0f down, a fall that kills\n", A->GetID(), A->GetCenter()->x, A->GetCenter()->y, A->GetCenter()->z,
						B->GetID(), B->GetCenter()->x, B->GetCenter()->y, B->GetCenter()->z, up);
			}
	if (fix)
		for (auto &l : bad)
			l.first->Disconnect(l.second);
	char all[256] = "";
	for (int n = 0; n < 7; n++)
		if (kinds[n])
			Q_snprintf(all + Q_strlen(all), sizeof(all) - Q_strlen(all), "%s%s %d", all[0] ? ", " : "", kindNames[n], kinds[n]);
	CONSOLE_ECHO("Loner-Strike nav check: %d areas; links up more than a crouch-jump that a player makes: %s; that nothing a player does makes: %d%s\n", int(TheNavAreaList.size()),
		all[0] ? all : "none", int(bad.size()) - kinds[8], bad.empty() ? "" : (fix ? " - taken out" : ""));
	if (kinds[8])
		CONSOLE_ECHO("Loner-Strike nav check: links down a fall that kills from full health, nothing to catch it: %d%s\n", kinds[8], fix ? " - taken out" : "");
	return int(bad.size());
}

const float updateTimesliceDuration = 0.5f;

unsigned int _generationIndex = 0; // used for iterating nav areas during generation process

inline CNavNode *LadderEndSearch(CBaseEntity *pEntity, const Vector *pos, NavDirType mountDir)
{
	Vector center = *pos;
	AddDirectionVector(&center, mountDir, HalfHumanWidth);

	// Test the ladder dismount point first, then each cardinal direction one and two steps away
	for (int dir = (-1); dir < 2 * NUM_DIRECTIONS; dir++)
	{
		Vector tryPos = center;

		if (dir >= NUM_DIRECTIONS)
			AddDirectionVector(&tryPos, (NavDirType)(dir - NUM_DIRECTIONS), GenerationStepSize * 2.0f);
		else if (dir >= 0)
			AddDirectionVector(&tryPos, (NavDirType)dir, GenerationStepSize);

		// step up a rung, to ensure adjacent floors are below us
		tryPos.z += GenerationStepSize;
		SnapToGrid(&tryPos);

		// adjust height to account for sloping areas
		Vector tryNormal;
		if (GetGroundHeight(&tryPos, &tryPos.z, &tryNormal) == false)
			continue;

		// make sure this point is not on the other side of a wall
		const float fudge = 2.0f;
		TraceResult result;
		UTIL_TraceLine(center + Vector(0, 0, fudge), tryPos + Vector(0, 0, fudge), ignore_monsters, dont_ignore_glass, ENT(pEntity->pev), &result);

		if (result.flFraction != 1.0f
#ifdef REGAMEDLL_FIXES
			|| result.fStartSolid
#endif
		)
			continue;

		// if no node exists here, create one and continue the search
		if (!CNavNode::GetNode(&tryPos))
		{
			return new CNavNode(&tryPos, &tryNormal, nullptr);
		}
	}

	return nullptr;
}

// Loner-Strike: a spawn point the search never reached (a wall, cage or barrier between it
// and the rest, as on Base Builder's zombie side or a Deathrun booth) becomes a seed of its own,
// so every spawn gets a nav. Of the four grid points round the spawn, one already on the nav
// means the spawn is reached; otherwise the first with the spawn's own floor under it (a
// harmless drop below, not a pit far down or a crate or wall top) and a clear line
// to it from the spawn (not the room through the wall) is the seed. A seeded spawn has its node
// next time, so each spawn seeds at most once and the search still ends.
inline CNavNode *SpawnSeedSearchPass(bool report)
{
	static const char *const spawnClasses[] = { "info_player_start", "info_player_deathmatch", "info_vip_start", "info_spawn_point" };
	for (auto cls : spawnClasses)
	{
		CBaseEntity *spot = nullptr;
		while ((spot = UTIL_FindEntityByClassname(spot, cls)) != nullptr)
		{
			const Vector origin = spot->pev->origin;
			const float cx = floorf(origin.x / GenerationStepSize) * GenerationStepSize;
			const float cy = floorf(origin.y / GenerationStepSize) * GenerationStepSize;

			Vector seed, seedNormal;
			bool reached = false, found = false;
			char why[4][48];
			for (int k = 0; k < 4 && !reached; k++)
			{
				Vector pos(cx + (k & 1) * GenerationStepSize, cy + (k >> 1) * GenerationStepSize, origin.z);
				Q_snprintf(why[k], sizeof(why[k]), "ok");

				Vector normal;
				if (!GetGroundHeight(&pos, &pos.z, &normal))
				{
					Q_snprintf(why[k], sizeof(why[k]), "no floor");
					continue;
				}

				// the spawn's own floor: below its origin by no more than a fall a player survives with
				// little or no harm (mappers float spawns 50-100 units up, and Deathrun maps stack them
				// 240-340 up so a crowd drops in; a pit is far deeper)
				float drop = origin.z - pos.z;
				if (drop < 0.0f || drop > 400.0f)
				{
					Q_snprintf(why[k], sizeof(why[k]), "floor %.0f below", drop);
					continue;
				}

				if (CNavNode::GetNode(&pos))
				{
					reached = true;
					break;
				}

				// in the spawn's own room: nothing between the spawn and the point
				// (to a step above the floor: a crouched spawn in a vent has its ceiling at head height)
				// (doors and breakables don't count, as for the ground below: a Deathrun crowd waits on a
				// trapdoor that opens at round start)
				TraceResult result;
				Vector from = origin;
				edict_t *skip = nullptr;
				for (int tries = 0; tries < 4; tries++)
				{
					UTIL_TraceLine(from, pos + Vector(0, 0, StepHeight), ignore_monsters, dont_ignore_glass, skip, &result);
					if (result.flFraction == 1.0f || result.fStartSolid || !result.pHit
						|| !IsEntityWalkable(VARS(result.pHit), WALK_THRU_DOORS | WALK_THRU_BREAKABLES))
						break;
					skip = result.pHit;
					from = result.vecEndPos;
				}
				if (result.flFraction != 1.0f || result.fStartSolid)
				{
					Q_snprintf(why[k], sizeof(why[k]), "%s (%s)", result.fStartSolid ? "spawn in solid" : "blocked",
						result.pHit ? STRING(result.pHit->v.classname) : "world");
					continue;
				}

				if (!found)
				{
					seed = pos;
					seedNormal = normal;
					found = true;
				}
			}

			if (!reached && found && !report)
				return new CNavNode(&seed, &seedNormal, nullptr);

			// (the last pass, nothing left to seed: why a spawn still has no nav, for the log)
			if (report && !reached && !found)
				CONSOLE_ECHO("Loner-Strike: no nav at %s %.0f %.0f %.0f: %s / %s / %s / %s\n", cls, origin.x, origin.y, origin.z, why[0], why[1], why[2], why[3]);
		}
	}

	return nullptr;
}

// Loner-Strike: the ground beside what moves, that nothing reached - a kart map drops its players into
// the karts from chutes far above (too far a fall for the search), so the track is only reached from the
// karts; a train's or a lift's platform may only be reached by riding it (a Zombie Escape's escape train).
// Each vehicle's front and back; each train's, track train's and lift's four sides, where it stands and
// at each corner a func_train waits at
static CNavNode *SeedBeside(CBaseEntity *pEnt, const Vector &mid, float halfX, float halfY, float floorZ, float topZ, int sides, const Vector &fwd)
{
	Vector right(fwd.y, -fwd.x, 0.0f);
	for (int kk = 0; kk < sides * 2; kk++)
	{
		int k = kk >> 1;
		Vector off = k == 0 ? fwd * (halfX + 40.0f) : k == 1 ? fwd * -(halfX + 40.0f) : k == 2 ? right * (halfY + 40.0f) : right * -(halfY + 40.0f);
		Vector pos = mid + off;
		// (from about its floor, then from over its top: a cage's door level, a flatbed's platform)
		pos.z = (kk & 1) ? topZ + 30.0f : floorZ + 60.0f;
		pos.x = floorf(pos.x / GenerationStepSize + 0.5f) * GenerationStepSize;
		pos.y = floorf(pos.y / GenerationStepSize + 0.5f) * GenerationStepSize;
		Vector probe = pos;
		Vector normal;
		const char *why = nullptr;
		if (!GetGroundHeight(&pos, &pos.z, &normal) || normal.z < 0.7f)
			why = "no floor";
		// (the ground beside it, about where its floor is: not a wall top, not the pit under it)
		else if (pos.z > topZ + 20.0f || floorZ - pos.z > 160.0f)
			why = "not ground beside it";
		else if (CNavNode::GetNode(&pos))
			continue;
		else
		{
			TraceResult tr;
			UTIL_TraceLine(pos + Vector(0, 0, 10.0f), pos + Vector(0, 0, 60.0f), ignore_monsters, dont_ignore_glass, nullptr, &tr);
			if (tr.flFraction < 1.0f || tr.fStartSolid)
				why = "no room";
		}
		if (why)
		{
			static int s_said = 0;
			if (s_said++ < 80)
				CONSOLE_ECHO("Loner-Strike: no nav seed by %s '%s' at %.0f %.0f %.0f: %s (ground %.0f, its floor %.0f)\n", STRING(pEnt->pev->classname), STRING(pEnt->pev->targetname),
					probe.x, probe.y, probe.z, why, pos.z, floorZ);
			continue;
		}
		return new CNavNode(&pos, &normal, nullptr);
	}
	return nullptr;
}

inline CNavNode *VehicleSeedSearch()
{
	static const char *const classes[] = { "func_vehicle", "func_train", "func_tracktrain", "func_plat", "func_platrot" };
	for (const char *cls : classes)
	{
		bool vehicle = FStrEq(cls, "func_vehicle");
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
		{
			if (pEnt->pev->solid != SOLID_BSP)
				continue;
			Vector size = pEnt->pev->maxs - pEnt->pev->mins;
			if (size.x < 40.0f || size.y < 40.0f)
				continue;
			UTIL_MakeVectors(pEnt->pev->angles);
			Vector fwd = gpGlobals->v_forward;
			fwd.z = 0.0f;
			fwd = fwd.Normalize();
			Vector mid = (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f;
			float hx = vehicle ? Q_max(pEnt->pev->absmax.x - pEnt->pev->absmin.x, pEnt->pev->absmax.y - pEnt->pev->absmin.y) * 0.5f : size.x * 0.5f;
			float hy = vehicle ? hx : size.y * 0.5f;
			if (!vehicle)
				fwd = Vector(1, 0, 0);
			// (a vehicle's ground is under it; a train's or a lift's floor is about its bottom)
			float floorZ = vehicle ? pEnt->pev->origin.z : pEnt->pev->absmin.z;
			CNavNode *node = SeedBeside(pEnt, mid, hx, hy, floorZ, vehicle ? floorZ : pEnt->pev->absmax.z, vehicle ? 2 : 4, fwd);
			if (node)
				return node;
			// (a func_train: also beside each corner it waits at)
			if (FClassnameIs(pEnt->pev, "func_train"))
			{
				CFuncTrain *pTrain = static_cast<CFuncTrain *>(pEnt);
				entvars_t *c = pTrain->m_pevCurrentTarget;
				for (int n = 0; c && n < 32; n++)
				{
					CBaseEntity *pc = CBaseEntity::Instance(ENT(c));
					if (pc && ((c->spawnflags & 1) || pc->GetDelay() != 0.0f))
					{
						node = SeedBeside(pEnt, c->origin, hx, hy, c->origin.z - size.z * 0.5f, c->origin.z + size.z * 0.5f, 4, fwd);
						if (node)
							return node;
					}
					edict_t *pNext = FStringNull(c->target) ? nullptr : FIND_ENTITY_BY_TARGETNAME(nullptr, STRING(c->target));
					c = FNullEnt(pNext) ? nullptr : VARS(pNext);
					if (c == pTrain->m_pevCurrentTarget)
						break;
				}
			}
		}
	}
	return nullptr;
}

inline CNavNode *SpawnSeedSearch()
{
	CNavNode *node = SpawnSeedSearchPass(false);
	if (!node)
		SpawnSeedSearchPass(true);
	return node;
}

CNavNode *CCSBot::AddNode(const Vector *destPos, const Vector *normal, NavDirType dir, CNavNode *source)
{
	// check if a node exists at this location
	CNavNode *node = const_cast<CNavNode *>(CNavNode::GetNode(destPos));

	// if no node exists, create one
	bool useNew = false;
	if (!node)
	{
		node = new CNavNode(destPos, normal, source);
		useNew = true;
	}

	// connect source node to new node
	source->ConnectTo(node, dir);

	// optimization: if deltaZ changes very little, assume connection is commutative
	const float zTolerance = 10.0f; // 50.0f;
	// (Loner-Strike: Death Race maps - not over a link the node has already: a seed off the grid (12 or so between two grid nodes) stepping
	// onto a grid node took that node's link back toward its real neighbour, the neighbour's link was left one-way, and no closed cell -
	// no area - was made there. abo's slope west of its pit's north end walked fine and came out with no areas on it)
	// (and not from a seed off the grid at all: the grid node then steps that way itself, to its real neighbour)
	const Vector *sp = source->GetPosition();
	bool srcOffGrid = Q_fabs(sp->x - float(SnapToGrid(sp->x))) > 0.5f || Q_fabs(sp->y - float(SnapToGrid(sp->y))) > 0.5f;
	if (LsDraceMap() && Q_fabs(source->GetPosition()->z - destPos->z) < zTolerance
		&& (srcOffGrid || (node->GetConnectedNode(OppositeDirection(dir)) && node->GetConnectedNode(OppositeDirection(dir)) != source)))
	{
	}
	else if (Q_fabs(source->GetPosition()->z - destPos->z) < zTolerance)
	{
		node->ConnectTo(source, OppositeDirection(dir));
		node->MarkAsVisited(OppositeDirection(dir));
	}

	if (useNew)
	{
		// new node becomes current node
		m_currentNode = node;
	}

	Vector ceiling;
	Vector floor;
	TraceResult result;

	bool crouch = false;
	const float epsilon = 0.1f;

	for (float y = -16.0f; y <= 16.0f + epsilon; y += 16.0f)
	{
		for (float x = -16.0f; x <= 16.0f + epsilon; x += 16.0f)
		{
			floor = *destPos + Vector(x, y, 5.0f);
			ceiling = *destPos + Vector(x, y, 72.0f - epsilon);

			UTIL_TraceLine(floor, ceiling, ignore_monsters, dont_ignore_glass, ENT(pev), &result);

			if (result.flFraction != 1.0f)
			{
				crouch = true;
				break;
			}
		}

		if (crouch)
		{
			node->SetAttributes(NAV_CROUCH);
			break;

		}
	}

	return node;
}

void drawProgressMeter(float progress, char *title)
{
	MESSAGE_BEGIN(MSG_ALL, gmsgBotProgress);
		WRITE_BYTE(BOT_PROGGRESS_DRAW);
		WRITE_BYTE(int(progress * 100.0f));
		WRITE_STRING(title);
	MESSAGE_END();
}

void startProgressMeter(const char *title)
{
	MESSAGE_BEGIN(MSG_ALL, gmsgBotProgress);
		WRITE_BYTE(BOT_PROGGRESS_START);
		WRITE_STRING(title);
	MESSAGE_END();
}

void hideProgressMeter()
{
	MESSAGE_BEGIN(MSG_ALL, gmsgBotProgress);
		WRITE_BYTE(BOT_PROGGRESS_HIDE);
	MESSAGE_END();
}

void CCSBot::StartLearnProcess()
{
	startProgressMeter("#CZero_LearningMap");
	drawProgressMeter(0, "#CZero_LearningMap");
	BuildLadders();
	LsCourseLearnStart();	// Loner-Strike: obstacle courses (cs_bot_ls_deathrun.cpp)

	Vector normal;
	Vector pos = pev->origin;

	SnapToGrid(&pos.x);
	SnapToGrid(&pos.y);

	bool lsGround = GetGroundHeight(&pos, &pos.z, &normal);
	// (Loner-Strike: where the bot is isn't somewhere to start from - not spawned yet, stood in something the
	// course learning just opened: a spawn point is)
	for (const char *lsCls : { "info_player_start", "info_player_deathmatch" })
		for (CBaseEntity *pSpot = nullptr; !lsGround && (pSpot = UTIL_FindEntityByClassname(pSpot, lsCls)) != nullptr;)
		{
			pos = pSpot->pev->origin;
			SnapToGrid(&pos.x);
			SnapToGrid(&pos.y);
			lsGround = GetGroundHeight(&pos, &pos.z, &normal);
			if (lsGround)
				CONSOLE_ECHO("Loner-Strike: nav learning starts from a spawn point (%.0f %.0f %.0f): the bot's own spot was no start\n", pos.x, pos.y, pos.z);
		}
	if (!lsGround)
	{
		CONSOLE_ECHO("ERROR: Start position invalid\n\n");
		m_processMode = PROCESS_NORMAL;
		return;
	}

	m_currentNode = new CNavNode(&pos, &normal);
	m_goalPosition = pev->origin;
	m_processMode = PROCESS_LEARN;
}

// Search the world and build a map of possible movements.
// The algorithm begins at the bot's current location, and does a recursive search
// outwards, tracking all valid steps and generating a directed graph of CNavNodes.
// Sample the map one "step" in a cardinal direction to learn the map.
// Returns true if sampling needs to continue, or false if done.
bool CCSBot::LearnStep()
{
	// take a step
	while (true)
	{
		if (!m_currentNode)
		{
			// search is exhausted - continue search from ends of ladders
			for (auto ladder : TheNavLadderList)
			{
				// check ladder bottom
				if ((m_currentNode = LadderEndSearch(ladder->m_entity, &ladder->m_bottom, ladder->m_dir)) != 0)
					break;

				// check ladder top
				if ((m_currentNode = LadderEndSearch(ladder->m_entity, &ladder->m_top, ladder->m_dir)) != 0)
					break;
			}

			// then from spawn points nothing reached (Loner-Strike)
			if (!m_currentNode)
				m_currentNode = SpawnSeedSearch();

			// then beside vehicles nothing reached: a kart map's track (Loner-Strike)
			if (!m_currentNode)
				m_currentNode = VehicleSeedSearch();

			// then past gaps a running jump clears, and where teleports go (Loner-Strike: obstacle
			// courses, bot_ls_nav_course)
			if (!m_currentNode)
				m_currentNode = LsCourseSeedSearch();

			if (!m_currentNode)
			{
				// all seeds exhausted, sampling complete
				// (Loner-Strike: bot_ls_learn_dbg - the nodes in the box as the areas are made from them, then the areas made there)
				if (cv_bot_ls_learn_dbg.string && cv_bot_ls_learn_dbg.string[0])
				{
					for (CNavNode *n = CNavNode::GetFirst(); n; n = n->GetNext())
					{
						const Vector *p = n->GetPosition();
						if (!LsLearnDbg(*p))
							continue;
						char links[64] = "";
						static const char *dn[4] = { "N", "E", "S", "W" };
						for (int d = 0; d < 4; d++)
						{
							const CNavNode *t = n->GetConnectedNode((NavDirType)d);
							Q_snprintf(links + Q_strlen(links), sizeof(links) - Q_strlen(links), " %s%s", dn[d], !t ? "-" : (n->IsBiLinked((NavDirType)d) ? "=" : ">"));
						}
						const CNavNode *te = n->GetConnectedNode(EAST), *tw = n->GetConnectedNode(WEST);
						CONSOLE_ECHO("learn dbg node: %.0f %.0f %.0f attr %d closed %d n.z %.2f%s id %u E->%u (%.0f %.0f %.0f) W->%u\n", p->x, p->y, p->z, int(n->GetAttributes()), n->IsClosedCell() ? 1 : 0,
							n->GetNormal()->z, links, n->GetID(), te ? te->GetID() : 0u, te ? te->GetPosition()->x : 0.0f, te ? te->GetPosition()->y : 0.0f, te ? te->GetPosition()->z : 0.0f, tw ? tw->GetID() : 0u);
					}
				}
				GenerateNavigationAreaMesh();
				// (Loner-Strike: every link a body makes - the learner's own check, before the analysis and the save. It should
				// find none; any it does are taken out, and the line says so)
				LsNavLinkCheck(true, 20, cv_bot_ls_nav_boost.value > 0.0f);
				if (cv_bot_ls_learn_dbg.string && cv_bot_ls_learn_dbg.string[0])
				{
					for (auto area : TheNavAreaList)
					{
						const Extent *e = area->GetExtent();
						Vector c = *area->GetCenter();
						if (LsLearnDbg(c) || LsLearnDbg(e->lo) || LsLearnDbg(e->hi))
							CONSOLE_ECHO("learn dbg area: #%d %.0f %.0f %.0f .. %.0f %.0f %.0f\n", area->GetID(), e->lo.x, e->lo.y, e->lo.z, e->hi.x, e->hi.y, e->hi.z);
					}
				}
				return false;
			}
		}

		// Take a step from this node
		for (int dir = NORTH; dir < NUM_DIRECTIONS; dir++)
		{
			if (!m_currentNode->HasVisited((NavDirType)dir))
			{
				float feetOffset = pev->origin.z - GetFeetZ();

				// start at current node position
				Vector pos = *m_currentNode->GetPosition();

				// snap to grid
				int cx = SnapToGrid(pos.x);
				int cy = SnapToGrid(pos.y);

				// attempt to move to adjacent node
				switch (dir)
				{
				case NORTH: cy -= GenerationStepSize; break;
				case SOUTH: cy += GenerationStepSize; break;
				case EAST:  cx += GenerationStepSize; break;
				case WEST:  cx -= GenerationStepSize; break;
				}

				pos.x = cx;
				pos.y = cy;

				m_generationDir = (NavDirType)dir;

				// mark direction as visited
				m_currentNode->MarkAsVisited(m_generationDir);

				// test if we can move to new position
				TraceResult result;
				Vector from, to;

				// modify position to account for change in ground level during step
				to.x = pos.x;
				to.y = pos.y;
				Vector toNormal;
				if (GetGroundHeight(&pos, &to.z, &toNormal) == false)
				{
					if (LsLearnDbg(*m_currentNode->GetPosition()))
						CONSOLE_ECHO("learn dbg: %.0f %.0f %.0f dir %d: no ground at %.0f %.0f\n", m_currentNode->GetPosition()->x, m_currentNode->GetPosition()->y, m_currentNode->GetPosition()->z, dir, pos.x, pos.y);
					return true;
				}

				from = *m_currentNode->GetPosition();
				bool lsDbg = LsLearnDbg(from);
				// (Loner-Strike, with bot_ls_nav_drop set: the ground search takes the lowest floor unless the next is half a
				// player higher - under a step that floats (a spiral stair, a catwalk's treads) that's the floor below it, and
				// the step was never walked onto. The floor a step's reach from this node's height comes first)
				// (and in Death Race: abo's ramps up to its finish room run over the floor below them with crouch room under - the
				// ground search took that floor, the step up the ramp read as a wall, and the course never got to the finish)
				// (LsDraceOn wants a nav: while one is learned, a Death Race map)
				if ((cv_bot_ls_nav_drop.value > 0.0f || LsDraceMap()) && to.z < from.z - StepHeight)
				{
					TraceResult up;
					Vector top(pos.x, pos.y, from.z + JumpCrouchHeight);
					UTIL_TraceLine(top, Vector(pos.x, pos.y, from.z - StepHeight - 1.0f), ignore_monsters, dont_ignore_glass, nullptr, &up);
					if (lsDbg)
						CONSOLE_ECHO("learn dbg:   under a step? top %.0f: start solid %d, frac %.2f, hit z %.0f, normal %.2f, %s\n", top.z, int(up.fStartSolid), up.flFraction, up.vecEndPos.z, up.vecPlaneNormal.z, up.pHit ? STRING(VARS(up.pHit)->classname) : "-");
					if (!up.fStartSolid && up.flFraction < 1.0f && up.vecPlaneNormal.z >= 0.7f && (!up.pHit || !IsEntityWalkable(VARS(up.pHit), WALK_THRU_EVERYTHING)))
					{
						// (and room over it, crouched at least: a line - a hull there meets the next tread)
						TraceResult room;
						Vector feet(pos.x, pos.y, up.vecEndPos.z + 1.0f);
						UTIL_TraceLine(feet, feet + Vector(0, 0, HalfHumanHeight), ignore_monsters, nullptr, &room);
						if (!room.fStartSolid && room.flFraction >= 1.0f)
						{
							to.z = up.vecEndPos.z;
							toNormal = up.vecPlaneNormal;
						}
					}
				}
				const char *lsWhy = "ok";

				Vector fromOrigin = from + Vector(0, 0, feetOffset);
				Vector toOrigin = to + Vector(0, 0, feetOffset);

				UTIL_SetOrigin(pev, toOrigin);
				UTIL_TraceLine(fromOrigin, toOrigin, ignore_monsters, dont_ignore_glass, ENT(pev), &result);

				bool walkable;

				if (result.flFraction == 1.0f && !result.fStartSolid)
				{
					// the trace didnt hit anything - clear
					float toGround = to.z;
					float fromGround = from.z;

					float epsilon = 0.1f;

					// check if ledge is too high to reach or will cause us to fall to our death
					// (Loner-Strike: deeper with bot_ls_nav_drop - a Zombie Escape's way on is often a drop, into water too)
					if (toGround - fromGround > JumpCrouchHeight + epsilon || fromGround - toGround > LsNavDropTo(to))
					{
						walkable = false;
						lsWhy = toGround > fromGround ? "too high" : "too deep";
					}
					else
					{
						// check surface normals along this step to see if we would cross any impassable slopes
						Vector delta = to - from;
						const float inc = 2.0f;
						float along = inc;
						bool done = false;
						float ground;
						Vector normal;

						walkable = true;

						while (!done)
						{
							Vector p;

							// need to guarantee that we test the exact edges
							if (along >= GenerationStepSize)
							{
								p = to;
								done = true;
							}
							else
							{
								p = from + delta * (along / GenerationStepSize);
							}

							if (GetGroundHeight(&p, &ground, &normal) == false)
							{
								walkable = false;
								lsWhy = "no ground on the way";
								break;
							}

							// check for maximum allowed slope
							if (normal.z < 0.7f)
							{
								walkable = false;
								lsWhy = "steep on the way";
								break;
							}

							along += inc;
						}
					}
				}
				// TraceLine hit something...
				else
				{
					if (IsEntityWalkable(VARS(result.pHit), WALK_THRU_EVERYTHING))
					{
						walkable = true;
					}
					else
					{
						walkable = false;
						lsWhy = result.fStartSolid ? "trace started solid" : result.pHit ? STRING(VARS(result.pHit)->classname) : "trace hit";
					}
				}
				// (Loner-Strike: refused as steep or blocked, and within a few steps' height - walked a tread at a time)
				if (!walkable && Q_fabs(to.z - from.z) > 4.0f && Q_fabs(to.z - from.z) <= 4.0f * StepHeight && LsStairWalk(from, to))
				{
					walkable = true;
					if (lsDbg)
						CONSOLE_ECHO("learn dbg:   %s - but walked as stairs\n", lsWhy);
					lsWhy = "stairs";
				}
#ifdef REGAMEDLL_FIXES
				// if we're incrementally generating, don't overlap existing nav areas
				CNavArea *overlap = TheNavAreaGrid.GetNavArea(&to, HumanHeight);
				if (overlap)
				{
					walkable = false;
				}
#endif
				// Loner-Strike: Death Race - no nav where a player would touch a death crate (cs_bot_ls_deathrace.cpp)
				if (walkable && LsDraceNoNode(to))
				{
					walkable = false;
					lsWhy = "death crate";
				}
				if (lsDbg)
					CONSOLE_ECHO("learn dbg: %.0f %.0f %.0f dir %d -> %.0f %.0f %.0f: %s%s\n", from.x, from.y, from.z, dir, to.x, to.y, to.z, walkable ? "walkable" : lsWhy,
						(walkable && TheNavAreaGrid.GetNavArea(&to, HumanHeight)) ? " (overlap)" : "");
				if (walkable)
				{
					// we can move here
					// create a new navigation node, and update current node pointer
					CNavNode *newNode = AddNode(&to, &toNormal, m_generationDir, m_currentNode);
				}

				return true;
			}
		}

		// all directions have been searched from this node - pop back to its parent and continue
		m_currentNode = m_currentNode->GetParent();
	}
}

void CCSBot::UpdateLearnProcess()
{
	float startTime = g_engfuncs.pfnTime();
	while (g_engfuncs.pfnTime() - startTime < updateTimesliceDuration)
	{
		if (LearnStep() == false)
		{
			StartAnalyzeAlphaProcess();
			return;
		}
	}
}

// Loner-Strike: a line of the nav analysis's progress in the server console and on every player's screen (the
// "saved" hint's place; the 10% steps keep their own console lines), so a long analysis never looks hung - the command comes from the server, not a player
static void LsAnalyzeNote(bool console, const char *fmt, ...)
{
	char msg[256];
	va_list ap;
	va_start(ap, fmt);
	Q_vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);
	if (console)
		CONSOLE_ECHO("%s\n", msg);
	HintMessageToAllPlayers(msg);
}

void CCSBot::StartAnalyzeAlphaProcess()
{
	m_processMode    = PROCESS_ANALYZE_ALPHA;
	_generationIndex = 0;

	ApproachAreaAnalysisPrep();
	DestroyHidingSpots();

	startProgressMeter("#CZero_AnalyzingHidingSpots");
	drawProgressMeter(0, "#CZero_AnalyzingHidingSpots");

	// Loner-Strike: say it started - nothing else shows until the first 10%, minutes in on a big nav (br_port: ~9 min)
	LsAnalyzeNote(true, "Analyzing the nav: %d areas, in 2 steps. This can take several minutes on big maps; progress shows every 10%%.", int(TheNavAreaList.size()));
}

bool CCSBot::AnalyzeAlphaStep()
{
	_generationIndex++;

	if (_generationIndex < 0 || _generationIndex >= TheNavAreaList.size())
		return false;

	// TODO: Pretty ugly and very slow way to access element by index
	// There is no reason not to use a vector instead of a linked list
	const NavAreaList::const_iterator &iter = std::next(TheNavAreaList.begin(), _generationIndex - 1);

	CNavArea *area = (*iter);
	area->ComputeHidingSpots();
	area->ComputeApproachAreas();

	// Loner-Strike: progress in the console (this step can take long on big navs)
	const int n = int(TheNavAreaList.size());
	if (n >= 20 && _generationIndex % (n / 10) == 0)
	{
		CONSOLE_ECHO("  Analyzing approach areas and hiding spots: %d of %d areas\n", _generationIndex, n);
		LsAnalyzeNote(false, "Analyzing the nav, step 1 of 2 (hiding spots): %d%%", _generationIndex * 100 / n);
	}

	return true;
}

void CCSBot::UpdateAnalyzeAlphaProcess()
{
	float startTime = g_engfuncs.pfnTime();
	while (g_engfuncs.pfnTime() - startTime < updateTimesliceDuration)
	{
		if (AnalyzeAlphaStep() == false)
		{
			drawProgressMeter(0.5f, "#CZero_AnalyzingHidingSpots");
			CleanupApproachAreaAnalysisPrep();
			StartAnalyzeBetaProcess();
			return;
		}
	}

	float progress = (double(_generationIndex) / double(TheNavAreaList.size())) * 0.5f;
	drawProgressMeter(progress, "#CZero_AnalyzingHidingSpots");
}

void CCSBot::StartAnalyzeBetaProcess()
{
	m_processMode    = PROCESS_ANALYZE_BETA;
	_generationIndex = 0;
}

bool CCSBot::AnalyzeBetaStep()
{
	_generationIndex++;

	if (_generationIndex < 0 || _generationIndex >= TheNavAreaList.size())
		return false;

	// TODO: Pretty ugly and very slow way to access element by index
	// There is no reason not to use a vector instead of a linked list
	const NavAreaList::const_iterator &iter = std::next(TheNavAreaList.begin(), _generationIndex - 1);

	CNavArea *area = (*iter);
	area->ComputeSpotEncounters();
	area->ComputeSniperSpots();

	// Loner-Strike: progress, as the first step
	const int n = int(TheNavAreaList.size());
	if (n >= 20 && _generationIndex % (n / 10) == 0)
	{
		CONSOLE_ECHO("  Analyzing encounter and sniper spots: %d of %d areas\n", _generationIndex, n);
		LsAnalyzeNote(false, "Analyzing the nav, step 2 of 2 (encounter spots): %d%%", _generationIndex * 100 / n);
	}

	return true;
}

void CCSBot::UpdateAnalyzeBetaProcess()
{
	float startTime = g_engfuncs.pfnTime();
	while (g_engfuncs.pfnTime() - startTime < updateTimesliceDuration)
	{
		if (AnalyzeBetaStep() == false)
		{
			drawProgressMeter(1, "#CZero_AnalyzingApproachPoints");
			StartSaveProcess();
			return;
		}
	}

	float progress = (double(_generationIndex) / double(TheNavAreaList.size()) + 1.0f) * 0.5f;
	drawProgressMeter(progress, "#CZero_AnalyzingApproachPoints");
}

void CCSBot::StartSaveProcess()
{
	m_processMode = PROCESS_SAVE;
}

void CCSBot::UpdateSaveProcess()
{
	char gd[64]{};
	GET_GAME_DIR(gd);

	char filename[MAX_OSPATH];
	Q_snprintf(filename, sizeof(filename), "%s\\%s", gd, TheBots->GetNavMapFilename());
	SaveNavigationMap(filename);

	char msg[256]{};
	Q_snprintf(msg, sizeof(msg), "Navigation file '%s' saved.", filename);
	HintMessageToAllPlayers(msg);
	CONSOLE_ECHO("%s\n", msg);

	hideProgressMeter();
	StartNormalProcess();

	// tell bot manager that the analysis is completed
	if (TheCSBots())
		TheCSBots()->AnalysisCompleted();
}

void CCSBot::StartNormalProcess()
{
	m_processMode = PROCESS_NORMAL;
}
