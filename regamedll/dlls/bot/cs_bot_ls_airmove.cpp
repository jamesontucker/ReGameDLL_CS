// Loner-Strike air movement (bot_ls_airmove): jumps people make with the strafe keys.
//
// Given a takeoff edge and a landing, a bot runs up (curving into it for a little more than its run
// speed: a prestrafe), jumps at the edge, lets go of forward, and holds a strafe key while turning the
// view the same way, side to side, steering by the same strafes; crouched for the landing. Only keys and
// view angles, through the engine's own player movement: the weapon's speed, the slowdown after a jump and
// the bunnyhop cap are pm_shared's, the same as for a person.
//
// A person's game sends a command a frame (100 a second); a bot's brain sends 25-30, too coarse to air
// strafe or to jump at an edge. While a bot is on one of these jumps its commands run every server frame
// (LsAirFast), each with its own time and no more.
//
// ls_air: the test bench (see LsAirCommand).

#include "precompiled.h"
#include <vector>
#include <cmath>

cvar_t cv_bot_ls_airmove = { "bot_ls_airmove", "0", FCVAR_SERVER, 0.0f, nullptr };

void LsDrTestArm(int idx, const Vector &takeoff, const Vector &landing, const Vector2D &dir, bool on);	// (cs_bot_ls_deathrun.cpp)

namespace LsAir
{

static float Rad(float deg) { return deg * float(M_PI / 180.0); }
static float YawOf(const Vector2D &v) { return float(atan2(v.y, v.x) * (180.0 / M_PI)); }	// (exact: UTIL_VecToYaw rounds)
static Vector2D Dir(float yaw) { return Vector2D(cosf(Rad(yaw)), sinf(Rad(yaw))); }
static float Norm(float a)
{
	while (a > 180.0f) a -= 360.0f;
	while (a < -180.0f) a += 360.0f;
	return a;
}
static float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// How a bot jumps: its hands
struct Hands
{
	float turn = 0.0f;			// fastest view turn in the air (degrees a second)
	float flick = 6000.0f;		// how quickly the turn starts and reverses (degrees a second, a second)
	int strafes = 0;			// in a whole jump
	bool prestrafe = false;
	float early = 2.0f;			// how far before its mark it jumps, give or take
	float slip = 0.0f;			// the chance it runs off the edge
	bool tuck = true;			// crouches for the landing
};

static Hands HandsFor(float skill)
{
	Hands h;
	skill = Clamp(skill, 0.0f, 1.0f);
	h.turn = 90.0f + 190.0f * skill;
	h.flick = 5000.0f + 9000.0f * skill;
	h.strafes = skill < 0.3f ? 0 : skill < 0.55f ? 2 : skill < 0.85f ? 3 : 5;
	h.prestrafe = skill >= 0.55f;
	h.early = 2.0f + 10.0f * (1.0f - skill);
	h.slip = 0.05f * (1.0f - skill);
	h.tuck = skill >= 0.2f;
	return h;
}

// The last test's dials, over the hands (ls_air set): -1 leaves them
static float s_mark = 2.0f;			// where past the edge (the origin) a perfect jump goes
static float s_noise = 1.0f;		// the human error, 0 none
static float s_lean = 30.0f, s_curve = 36.0f;	// the prestrafe's lean and how far round it goes
static float s_turn = 0.0f, s_flick = 0.0f; static int s_n = 0;
static int s_fast = 1;				// commands every server frame

struct Jump
{
	bool on = false;
	Hands h;
	Vector edge, land;			// floor points: the takeoff edge, the landing aimed at
	Vector2D d;					// from one to the other
	float depth = 0.0f;			// floor past the landing point
	float mark = 0.0f;			// this jump's own takeoff, past the edge
	bool slip = false;
	bool air = false;			// it's jumped
	int side = 1;				// strafing left (+1) or right
	float sideAt = 0.0f, turnVel = 0.0f, yaw = 0.0f;
	bool yawSet = false;
	float startAt = 0.0f, jumpAt = 0.0f, airTime = 0.7f;
	// what came of it
	Vector from, vFrom;
	float top = 0.0f;
	int flips = 0, cmds = 0;
	float msec = 0.0f;
};

static Jump s_jump[MAX_CLIENTS + 1];

// ---- which jump ---------------------------------------------------------------------------------

enum Kind { NONE, PLAIN, STRAFE, LONGJUMP };

// One kind of jump with these hands, no more than they can do
static Hands HandsAs(Hands h, Kind kind)
{
	if (kind == PLAIN)
		h.strafes = 0;
	if (kind != LONGJUMP)
		h.prestrafe = false;
	return h;
}

// How far a jump goes (the origin's way along), flown in the open by the same keys pm_shared would be
// given: v0 at the takeoff, dz the landing's height over it. The flight's time in *time; -1 can't get that high
static float Reach(const Hands &h, float v0, float maxspeed, float up, float gravity, float airaccel, float dz, float *time)
{
	float disc = up * up - 2.0f * gravity * (dz - (h.tuck ? 18.0f : 0.0f));
	if (disc <= 0.0f)
		return -1.0f;
	float T = (up + sqrtf(disc)) / gravity;
	if (time)
		*time = T;
	if (h.strafes <= 0)
		return v0 * T;
	const float dt = 0.01f;
	float half = 0.5f * h.turn * T / Q_max(1.0f, float(h.strafes) * T / 0.7f);
	Vector2D v(v0, 0.0f), o(0.0f, 0.0f);
	float yaw = 0.0f, vel = 0.0f, at = -1.0f;
	int side = 1;
	for (float t = 0.0f; t < T; t += dt)
	{
		float head = YawOf(v);
		if (t - at > 0.07f && float(side) * head > half * Q_min(1.0f, (T - t) / 0.2f))
		{
			side = -side;
			at = t;
		}
		float most = h.flick * dt;
		vel += Clamp(float(side) * h.turn - vel, -most, most);
		yaw = head + Clamp(Norm(yaw + vel * dt - head), -5.0f, 5.0f);
		float wishspeed = T - t < 0.1f ? maxspeed / 3.0f : maxspeed;
		Vector2D w = Dir(yaw + 90.0f * float(side));
		float add = Q_min(30.0f, wishspeed) - DotProduct(v, w);
		if (add > 0.0f)
			v = v + w * Q_min(add, airaccel * wishspeed * dt);
		o = o + v * dt;
	}
	return o.x;
}

// The least jump that makes it with room to spare, of those these hands know: NONE, no jump does. gap: edge
// to edge; room: floor to run up on
static Kind Plan(CBasePlayer *bot, const Hands &h, float gap, float dz, float room, float *spare, float *time)
{
	float top = Q_max(1.0f, Q_min(bot->pev->maxspeed, CVAR_GET_FLOAT("sv_maxspeed")));
	float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f));
	float up = 268.3f * (bot->pev->fuser2 > 0.0f ? 1.0f - 0.00019f * bot->pev->fuser2 : 1.0f);
	float aa = CVAR_GET_FLOAT("sv_airaccelerate");
	*spare = -999.0f;
	for (int k = PLAIN; k <= LONGJUMP; k++)
	{
		if ((k >= STRAFE && h.strafes <= 0) || (k == LONGJUMP && (!h.prestrafe || room < 200.0f)))
			break;
		Hands use = HandsAs(h, Kind(k));
		float v0 = (k == LONGJUMP ? 1.055f : 0.97f) * top * Q_min(1.0f, sqrtf(Q_max(room, 8.0f) / 90.0f));
		float T = 0.7f, reach = Reach(use, v0, top, up, g, aa, dz, &T);
		// (off the edge by its mark, half a body over the other one; a typical early jump taken off)
		float over = reach < 0.0f ? -999.0f : reach + 2.0f + 14.0f - s_noise * 0.33f * h.early - gap;
		if (over > *spare)
		{
			*spare = over;
			*time = T;
		}
		if (over >= 6.0f)
			return Kind(k);
	}
	return NONE;
}

// The way through the air is clear: the arc in short pieces, the standing hull (tucked near the end)
static bool ArcClear(CBasePlayer *bot, const Vector &edge, const Vector &land, float T)
{
	float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f));
	float up = (land.z - edge.z) / T + 0.5f * g * T;
	Vector prev = edge + Vector(0, 0, 37.0f);
	for (int i = 1; i <= 8; i++)
	{
		float f = float(i) / 8.0f, t = f * T;
		Vector cur = edge + (land - edge) * f;
		cur.z = edge.z + Q_min(up, 268.0f) * t - 0.5f * g * t * t + 37.0f;
		if (i == 8)
			cur.z = Q_max(cur.z, land.z + 37.0f);
		TraceResult tr;
		UTIL_TraceHull(prev, cur, ignore_monsters, i >= 6 ? head_hull : human_hull, bot->edict(), &tr);
		if (tr.fStartSolid || tr.flFraction < 1.0f)
			return false;
		prev = cur;
	}
	return true;
}

struct Keys { float forward = 0.0f, side = 0.0f; bool duck = false, jump = false; };	// -1, 0, 1 (side: right +)

// The view turned towards a rate, a hand's way: no jerks
static void Turn(Jump &j, float rate, float dt)
{
	float most = j.h.flick * dt;
	j.turnVel += Clamp(rate - j.turnVel, -most, most);
	j.yaw = Norm(j.yaw + j.turnVel * dt);
}

static void TurnTo(Jump &j, float yaw, float most, float dt)
{
	Turn(j, Clamp(Norm(yaw - j.yaw) * 10.0f, -most, most), dt);
}

static Keys AirKeys(Jump &j, const Vector &o, const Vector &v, float gravity, float now, float dt)
{
	Keys k;
	const float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (gravity > 0.0f ? gravity : 1.0f));
	// the time left: down to the landing's height (crouched, the feet are 18 higher)
	float drop = o.z - (j.land.z + (j.h.tuck ? 18.0f : 36.0f));
	float disc = v.z * v.z + 2.0f * g * drop;
	float T = disc > 0.0f ? (v.z + sqrtf(disc)) / g : 0.0f;
	T = Q_max(T, 0.02f);

	Vector2D vel = v.Make2D(), to = j.land.Make2D() - o.Make2D();
	float speed = vel.Length(), dist = to.Length();
	float heading = speed > 20.0f ? YawOf(vel) : YawOf(j.d);
	float bearing = dist > 8.0f ? YawOf(to) : heading;
	float err = Norm(bearing - heading);
	if (dist < 24.0f)
		err *= dist / 24.0f;
	j.top = Q_max(j.top, speed);

	// crouched for the last of it, or where the feet need to clear the edge
	if (j.h.tuck && v.z < 0.0f && T < 0.1f)
		k.duck = true;
	// (onto something higher: as the feet come over its edge - crouched in the air the keys push a third as hard)
	if (j.land.z > j.edge.z + 12.0f && dist < 44.0f + 0.1f * speed)
		k.duck = true;

	float carry = speed * T;
	// (too far: back on the stick)
	// (at sv_airaccelerate 100 one tap stops it dead: there it's tapped over the landing, and it drops)
	float tap = Q_min(CVAR_GET_FLOAT("sv_airaccelerate") * 250.0f * dt, 30.0f + speed);
	if (dist > 16.0f && (Q_fabs(err) >= 75.0f || speed < 40.0f) && T > 0.1f)
	{
		// past it, or stopped short: the key that goes back to it
		Vector2D f = Dir(j.yaw);
		float ahead = DotProduct(to, f) / dist, right = (to.x * f.y - to.y * f.x) / dist;
		k.forward = ahead > 0.4f ? 1.0f : ahead < -0.4f ? -1.0f : 0.0f;
		k.side = right > 0.4f ? 1.0f : right < -0.4f ? -1.0f : 0.0f;
		Turn(j, 0.0f, dt);
		return k;
	}
	bool early = (speed - tap) * T < dist - 16.0f && dist > 16.0f + speed * dt;
	if (carry > dist + Q_max(16.0f, 0.5f * j.depth) && Q_fabs(err) < 75.0f)
	{
		if (early)
		{
			TurnTo(j, Q_fabs(err) > 3.0f ? heading + Clamp(err, -20.0f, 20.0f) : heading, 200.0f, dt);
			if (Q_fabs(err) > 3.0f)
				k.side = err > 0.0f ? -1.0f : 1.0f;
			return k;
		}
		k.forward = -1.0f;
		TurnTo(j, heading, 200.0f, dt);
		return k;
	}
	if (j.h.strafes <= 0)
	{
		k.forward = 1.0f;
		TurnTo(j, bearing, 120.0f, dt);
		return k;
	}
	bool more = carry < dist + 10.0f;
	if (!more && Q_fabs(err) < 2.5f)
	{
		TurnTo(j, heading, 100.0f, dt);
		return k;
	}
	float rate = j.h.turn;
	float swing = 0.5f * j.h.turn * j.airTime / float(j.h.strafes);
	int was = j.side;
	if (!more)
	{
		int want = err > 0.0f ? 1 : -1;
		if (want != j.side && now - j.sideAt < 0.1f)
		{
			TurnTo(j, heading, 150.0f, dt);	// (no jiggling: let go till it's worth a strafe)
			return k;
		}
		j.side = want;
		rate = Q_min(rate, Q_fabs(err) / Q_max(0.5f * T, 0.06f));
	}
	else if (now - j.sideAt > 0.07f && -float(j.side) * err > swing * Q_min(1.0f, T / 0.2f))
		j.side = -j.side;
	if (j.side != was)
	{
		j.sideAt = now;
		j.flips++;
	}
	Turn(j, float(j.side) * rate, dt);
	// (hand and eye together: never far off the way it's flying)
	j.yaw = heading + Clamp(Norm(j.yaw - heading), -5.0f, 5.0f);
	k.side = -float(j.side);
	return k;
}

static Keys GroundKeys(Jump &j, const Vector &o, const Vector &v, float now, float dt)
{
	Keys k;
	k.forward = 1.0f;
	Vector2D vel = v.Make2D();
	float toMark = DotProduct(j.edge.Make2D() - o.Make2D(), j.d) + j.mark;
	float speed = vel.Length(), along = DotProduct(vel, j.d);
	float heading = speed > 20.0f ? YawOf(vel) : YawOf(j.d);
	Vector2D aim = toMark > 40.0f ? Vector2D(j.edge.x, j.edge.y) - o.Make2D() : j.land.Make2D() - o.Make2D();
	float bearing = YawOf(aim);
	if (toMark <= along * dt * 0.5f && !j.slip)
	{
		k.jump = true;
		TurnTo(j, heading, 300.0f, dt);
		return k;
	}
	// the prestrafe: one smooth curve into the jump - out a little to one side, then forward and a strafe
	// key together, leaning into the turn - ends a little over run speed
	if (j.h.prestrafe && toMark < 165.0f && speed > 200.0f)
	{
		float line = YawOf(j.d), off = float(j.side) * Norm(heading - line);	// (- before the curve, + past it)
		if (toMark > 110.0f)
		{
			TurnTo(j, line - float(j.side) * 24.0f, 400.0f, dt);
			return k;
		}
		if (off < s_curve)
		{
			k.side = -float(j.side);
			// (forward and strafe together push 45 degrees off the view)
			TurnTo(j, heading + float(j.side) * (s_lean - 45.0f), 420.0f, dt);
			return k;
		}
		TurnTo(j, heading, 300.0f, dt);
		return k;
	}
	TurnTo(j, bearing, 360.0f, dt);
	return k;
}

static void Arm(CBasePlayer *bot, const Hands &h, float airTime, const Vector &edge, const Vector &land, float depth)
{
	Jump &j = s_jump[bot->entindex()];
	j = Jump();
	j.on = true;
	j.h = h;
	j.edge = edge;
	j.land = land;
	j.depth = depth;
	j.d = land.Make2D() - edge.Make2D();
	j.d.NormalizeInPlace();
	if (s_turn > 0.0f) j.h.turn = s_turn;
	if (s_flick > 0.0f) j.h.flick = s_flick;
	if (s_n > 0) j.h.strafes = s_n;
	float e1 = RANDOM_FLOAT(0, 1), e2 = RANDOM_FLOAT(0, 1);
	j.mark = s_mark - s_noise * h.early * Q_min(e1, e2);
	j.slip = RANDOM_FLOAT(0, 1) < h.slip * s_noise;
	j.h.turn *= 1.0f + s_noise * RANDOM_FLOAT(-0.12f, 0.08f);
	j.side = RANDOM_LONG(0, 1) ? 1 : -1;
	j.startAt = gpGlobals->time;
	// (a long flight - low gravity, a drop - has room for more strafes)
	j.airTime = airTime;
	if (j.h.strafes > 0)
		j.h.strafes = Q_max(1, int(float(j.h.strafes) * airTime / 0.7f + 0.5f));
}

// ---- the test bench -----------------------------------------------------------------------------

struct Lane { char name[24]; float x, y, z, gap, dz; };
static std::vector<Lane> s_lanes;
struct Try { int lane = -1; int left = 0; int phase = 0; float at = 0.0f; float cmds = 0, msec = 0; };	// phase 0 idle, 1 placed, 2 running
static Try s_try[MAX_CLIENTS + 1];
static float s_testSkill = -1.0f;	// (-2: the old deathrun jump)
static int s_kind[MAX_CLIENTS + 1], s_force = 0;
static int s_next = 0, s_total = 0;
static const char *s_label = "";
static char s_labelBuf[32];

static void TestLog(CBasePlayer *bot, Jump &j, const Lane &l, bool ok)
{
	int idx = bot->entindex();
	Vector o = bot->pev->origin;
	float dt = gpGlobals->time - s_try[idx].at;
	FILE *f = fopen("lsair.csv", "a");
	if (!f)
		return;
	fprintf(f, "%s,%s,%.0f,%.0f,%.2f,%d,%.1f,%.1f,%.1f,%.1f,%.2f,%d,%.0f,%.1f,%.0f,%d,%.0f\n", s_label, l.name, l.gap, l.dz, s_testSkill, ok ? 1 : 0,
		j.from.x - l.x, j.vFrom.Make2D().Length(), j.top, o.x - j.from.x, gpGlobals->time - j.jumpAt, j.flips,
		s_try[idx].cmds / Q_max(dt, 0.01f), s_try[idx].msec / Q_max(1.0f, s_try[idx].cmds), bot->pev->maxspeed, s_kind[idx], j.msec);
	fclose(f);
}

// A tester's command: true when the test has the bot. Placed at the back of a lane, the jump, how it came out
static bool TestTick(CBasePlayer *bot, Jump &j)
{
	int idx = bot->entindex();
	Try &t = s_try[idx];
	float now = gpGlobals->time;
	if (s_testSkill == -1.0f || s_lanes.empty())
		return false;
	if (t.phase == 0)
	{
		if (s_next >= s_total)
			return false;
		t.lane = s_next++ % int(s_lanes.size());
		const Lane &l = s_lanes[t.lane];
		UTIL_SetOrigin(bot->pev, Vector(l.x - 300.0f, l.y, l.z + 37.0f));
		bot->pev->velocity = g_vecZero;
		bot->pev->v_angle = bot->pev->angles = Vector(0, 0, 0);
		bot->pev->fuser2 = 0.0f;
		bot->pev->health = 100.0f;	// (the fall into the pit hurts)
		t.phase = 1;
		t.at = now;
		j.on = false;
		return true;
	}
	const Lane &l = s_lanes[t.lane];
	Vector edge(l.x, l.y, l.z), land(l.x + l.gap + 24.0f, l.y, l.z + l.dz);
	if (t.phase == 1)
	{
		if (now - t.at < 0.5f)
			return true;
		t.phase = 2;
		t.at = now;
		t.cmds = t.msec = 0;
		Hands h = HandsFor(Q_max(0.0f, s_testSkill));
		float spare, T = 0.7f;
		Kind kind = Plan(bot, h, l.gap, l.dz, 300.0f, &spare, &T);
		if (s_testSkill != -2.0f && kind != NONE && !ArcClear(bot, edge, land, T))
			kind = NONE;
		s_kind[idx] = kind;
		// (s_force: tried anyway, the best it has)
		if (kind == NONE && !s_force && s_testSkill != -2.0f)
		{
			FILE *f = fopen("lsair.csv", "a");
			if (f)
			{
				fprintf(f, "%s,%s,%.0f,%.0f,%.2f,-1,0,0,0,%.0f,0,0,0,0,0,0\n", s_label, l.name, l.gap, l.dz, s_testSkill, spare);
				fclose(f);
			}
			t.phase = 0;
			return true;
		}
		Arm(bot, HandsAs(h, kind == NONE ? LONGJUMP : kind), T, edge, land, 200.0f);
		return true;
	}
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	if (!ground && !j.air && s_testSkill == -2.0f)
	{
		j.air = true;
		j.jumpAt = now;
		j.from = bot->pev->origin;
		j.vFrom = bot->pev->velocity;
	}
	if (s_testSkill == -2.0f)
		j.top = Q_max(j.top, bot->pev->velocity.Make2D().Length());
	bool over = bot->pev->origin.x > l.x + l.gap - 18.0f && ground && bot->pev->origin.z > l.z + l.dz + 10.0f;
	bool fell = bot->pev->origin.z < l.z + Q_min(0.0f, l.dz) - 40.0f;
	if (over || fell || now - t.at > 8.0f)
	{
		TestLog(bot, j, l, over);
		if (s_testSkill == -2.0f)
			LsDrTestArm(idx, edge, land, j.d, false);
		j.on = false;
		t.phase = 0;
		return true;
	}
	if (s_testSkill == -2.0f)
		LsDrTestArm(idx, edge, land, j.d, true);
	return true;
}

// ---- the drive ----------------------------------------------------------------------------------

// Can the key's command go out this frame: a bot on one of these jumps, a server frame apart
static bool Active(int idx)
{
	return idx >= 1 && idx <= MAX_CLIENTS && s_jump[idx].on && s_testSkill != -2.0f;
}

} // namespace LsAir

using namespace LsAir;

bool LsAirFast(CBasePlayer *bot)
{
	return s_fast && Active(bot->entindex());
}

bool LsAirView(CBasePlayer *bot)
{
	return Active(bot->entindex());
}

// A jump from a floor edge to a floor spot, for whoever wants one (a path's gap link, a recorded way in): the
// least jump this bot's hands make it with. False, nothing started: no jump of its own makes it
bool LsAirJumpTo(CBasePlayer *bot, const Vector &edge, const Vector &land, float depth, float runup)
{
	int idx = bot->entindex();
	if (cv_bot_ls_airmove.value <= 0.0f || !bot->IsBot() || idx < 1 || idx > MAX_CLIENTS || s_jump[idx].on)
		return false;
	CCSBot *me = static_cast<CCSBot *>(bot);
	Hands h = HandsFor(me->LsSkill() + 0.2f * (me->LsTrait(0xa1) - 0.5f));
	float spare, T = 0.7f, gap = (land - edge).Make2D().Length() - 24.0f;
	Kind kind = Plan(bot, h, gap, land.z - edge.z, runup, &spare, &T);
	if (kind == NONE || !ArcClear(bot, edge, land, T))
		return false;
	Arm(bot, HandsAs(h, kind), T, edge, land, depth);
	return true;
}

// Each command (CBot::ExecuteCommand), msec its time: the keys and the view while on a jump
void LsAirDrive(CBasePlayer *bot, float msec, float *forward, float *strafe, unsigned short *buttons)
{
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	Jump &j = s_jump[idx];
	if (!bot->IsAlive())
	{
		j.on = false;
		s_try[idx].phase = 0;
		return;
	}
	bool test = TestTick(bot, j);
	s_try[idx].cmds += 1;
	s_try[idx].msec += msec;
	if (j.on && j.air)
		j.msec = Q_max(j.msec, msec);	// (the test's log: a slow frame spoils a jump)
	if (test && s_testSkill == -2.0f)
	{
		// (what's armed there moves it: run here, so a run without a course can be measured)
		bot->pev->v_angle.y = 0.0f;
		*buttons &= IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_DUCK | IN_JUMP;
		if (s_try[idx].phase < 2)
			*forward = *strafe = 0.0f, *buttons = 0;
		else
			LsDrDrive(bot, forward, strafe, buttons);
		return;
	}
	if (!j.on)
	{
		if (test)
			*forward = *strafe = 0.0f, *buttons = 0;
		return;
	}
	float now = gpGlobals->time, dt = Clamp(msec * 0.001f, 0.001f, 0.1f);
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	if (!j.yawSet)
	{
		j.yaw = bot->pev->v_angle.y;
		j.yawSet = true;
	}
	// (over: landed, or it's gone on too long)
	if (!test && ((j.air && ground && now - j.jumpAt > 0.15f) || now - j.startAt > 6.0f))
	{
		j.on = false;
		return;
	}
	Keys k;
	if (ground && !j.air)
	{
		k = GroundKeys(j, bot->pev->origin, bot->pev->velocity, now, dt);
		if (k.jump)
		{
			j.air = true;
			j.jumpAt = now;
			j.sideAt = now;
			if (j.h.prestrafe)
				j.side = -j.side;	// (back the other way out of the curve)
			j.from = bot->pev->origin;
			j.vFrom = bot->pev->velocity;
		}
	}
	else if (!ground || now - j.jumpAt < 0.1f)
		k = AirKeys(j, bot->pev->origin, bot->pev->velocity, bot->pev->gravity, now, dt);

	float top = Q_max(1.0f, Q_min(bot->pev->maxspeed, CVAR_GET_FLOAT("sv_maxspeed")));
	*forward = k.forward * top;
	*strafe = k.side * top;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK | IN_ATTACK | IN_ATTACK2);
	if (k.forward > 0.0f) *buttons |= IN_FORWARD;
	if (k.forward < 0.0f) *buttons |= IN_BACK;
	if (k.side > 0.0f) *buttons |= IN_MOVERIGHT;
	if (k.side < 0.0f) *buttons |= IN_MOVELEFT;
	if (k.jump) *buttons |= IN_JUMP;
	if (k.duck) *buttons |= IN_DUCK;
	bot->pev->v_angle.y = j.yaw;
}

// ls_air lanes                  : read the test lanes (ls_air_lanes.txt: name edge-x y floor-z gap dz; jumps go +x)
// ls_air test <skill> <jumps> <label> : every bot jumps the lanes in turn (skill 0-1; -2 the deathrun jump before this), lsair.csv
// ls_air set mark|noise|fast <value>
// ls_air stop
void LsAirCommand()
{
	const char *what = CMD_ARGC() > 1 ? CMD_ARGV(1) : "";
	if (FStrEq(what, "lanes"))
	{
		s_lanes.clear();
		FILE *f = fopen("ls_air_lanes.txt", "r");
		Lane l;
		while (f && fscanf(f, "%23s %f %f %f %f %f", l.name, &l.x, &l.y, &l.z, &l.gap, &l.dz) == 6)
			s_lanes.push_back(l);
		if (f)
			fclose(f);
		CONSOLE_ECHO("ls_air: %d lanes\n", int(s_lanes.size()));
	}
	else if (FStrEq(what, "test") && CMD_ARGC() >= 4)
	{
		s_testSkill = Q_atof(CMD_ARGV(2));
		s_total = Q_atoi(CMD_ARGV(3));
		s_next = 0;
		for (Try &t : s_try)
			t = Try();
		Q_strlcpy(s_labelBuf, CMD_ARGC() > 4 ? CMD_ARGV(4) : "");
		s_label = s_labelBuf;
	}
	else if (FStrEq(what, "set") && CMD_ARGC() >= 4)
	{
		float v = Q_atof(CMD_ARGV(3));
		if (FStrEq(CMD_ARGV(2), "force")) s_force = int(v);
		else if (FStrEq(CMD_ARGV(2), "mark")) s_mark = v;
		else if (FStrEq(CMD_ARGV(2), "noise")) s_noise = v;
		else if (FStrEq(CMD_ARGV(2), "lean")) s_lean = v;
		else if (FStrEq(CMD_ARGV(2), "curve")) s_curve = v;
		else if (FStrEq(CMD_ARGV(2), "turn")) s_turn = v;
		else if (FStrEq(CMD_ARGV(2), "n")) s_n = int(v);
		else if (FStrEq(CMD_ARGV(2), "flick")) s_flick = v;
		else if (FStrEq(CMD_ARGV(2), "fast")) s_fast = int(v);
	}
	else if (FStrEq(what, "stop"))
		s_testSkill = -1.0f;
	CONSOLE_ECHO("ls_air: test %.2f, %d of %d jumps, mark %.0f noise %.1f fast %d\n", s_testSkill, s_next, s_total, s_mark, s_noise, s_fast);
}
