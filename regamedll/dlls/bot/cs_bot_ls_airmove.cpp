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

extern int g_lsNavLoads;

cvar_t cv_bot_ls_airmove_hop = { "bot_ls_airmove_hop", "0", 0, 0.0f, nullptr };	// hopping along: 1 low gravity with air control (scoutzknivez), 2 zombie modes (3 both)
cvar_t cv_bot_ls_airmove = { "bot_ls_airmove", "0", 0, 0.0f, nullptr };

bool LsDrDeadlySpot(const Vector &floor);
bool LsDrHolding(int idx);
void LsDrHurtsRead();
bool LsDrShortcut(const CNavArea *from, const CNavArea *to);
bool LsDrOn();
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

enum Kind { NONE, PLAIN, STRAFE, LONGJUMP };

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
	float gap = 0.0f, spare = 0.0f;	// edge to edge, and what the jump has over it
	Kind kind = NONE;
	int strafes0 = 0;
	bool checked = false, abort = false, link = false;	// link: a path's, let go when the path doesn't keep asking
	bool hop = false, chain = false;	// hopping along to j.land: one flight, or hop after hop
	int hops = 0;
	Vector hop0;						// where its first hop went, and when (ls_air's count)
	float hop0At = 0.0f;
	float cap = 9999.0f;
	bool rush = false;	// a knife rush's flight
	bool zombie = false;	// a zombie mode's hop (no shooting in the air)
	bool asked = false, freed = false, fight = false;	// fight: a flight in a fight (low gravity)
	int most = 99;						// (hops at most)
	float ready = 0.0f, skill = 1.0f;	// (its next jump off the ground: how late)
	float keepAt = 0.0f, backTo = 0.0f, stuckAt = 0.0f, fastSecs = 0.0f;
	float msec = 0.0f;
};

static Jump s_jump[MAX_CLIENTS + 1];

// ---- which jump ---------------------------------------------------------------------------------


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
static Kind Plan(CBasePlayer *bot, const Hands &h, float gap, float dz, float room, bool narrow, float *spare, float *time)
{
	// (no bot: a fresh runner with a knife)
	float top = Q_max(1.0f, Q_min(bot ? bot->pev->maxspeed : 250.0f, CVAR_GET_FLOAT("sv_maxspeed")));
	float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (bot && bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f));
	// (the last jump's slowdown: what's left of it after the run-up)
	float tired = bot ? Q_max(0.0f, bot->pev->fuser2 - 1000.0f * Q_min(room, 200.0f) / top) : 0.0f;
	float up = 268.3f * (1.0f - 0.00019f * tired);
	float aa = CVAR_GET_FLOAT("sv_airaccelerate");
	*spare = -999.0f;
	for (int k = PLAIN; k <= LONGJUMP; k++)
	{
		if ((k >= STRAFE && h.strafes <= 0) || (k == LONGJUMP && (!h.prestrafe || room < 200.0f || narrow)))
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
	float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (bot && bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f));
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
		UTIL_TraceHull(prev, cur, ignore_monsters, i >= 6 ? head_hull : human_hull, bot ? bot->edict() : nullptr, &tr);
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
	// (hop after hop: never over the speed the next jump would cut)
	bool more = carry < dist + 10.0f && !(j.chain && speed > j.cap);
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
	// (brought there as fast as a hand turns, no faster)
	float far = Norm(j.yaw - heading), pull = far - Clamp(far, -5.0f, 5.0f);
	j.yaw = Norm(j.yaw - Clamp(pull, -700.0f * dt, 700.0f * dt));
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
	// (changed its mind: stopping short of the edge)
	if (j.abort)
	{
		k.forward = along > 30.0f ? -1.0f : 0.0f;
		TurnTo(j, YawOf(j.d), 300.0f, dt);
		return k;
	}
	// back for a run-up, facing the jump
	if (j.backTo > 0.0f)
	{
		if (toMark < j.backTo && now - j.startAt < 2.0f)
		{
			k.forward = -1.0f;
			TurnTo(j, YawOf(j.d), 300.0f, dt);
			return k;
		}
		j.backTo = 0.0f;
	}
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
	j.gap = (land - edge).Make2D().Length() - 24.0f;
	j.strafes0 = j.h.strafes;
	j.keepAt = gpGlobals->time;
	if (j.h.strafes > 0)
		j.h.strafes = Q_max(1, int(float(j.h.strafes) * airTime / 0.7f + 0.5f));
}

// ---- the test bench -----------------------------------------------------------------------------

struct Lane { char name[24]; float x, y, z, gap, dz, width; };
static std::vector<Lane> s_lanes;
struct Try { int lane = -1; int left = 0; int phase = 0; float at = 0.0f; float cmds = 0, msec = 0, mark = 0; };	// phase 0 idle, 1 placed, 2 running
static Try s_try[MAX_CLIENTS + 1];
static float s_testSkill = -1.0f;	// (-2: the old deathrun jump)
static float s_skillAs = -1.0f;	// (every bot's hands as this skill: -1 its own)
static int s_kind[MAX_CLIENTS + 1], s_force = 0;
static int s_hopTest = 0;
static float s_run = 300.0f, s_speed = 0.0f, s_tired = 0.0f;	// the test's run-up room, weapon speed and slowdown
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
		if (s_speed > 0.0f)
			SET_CLIENT_MAXSPEED(bot->edict(), bot->pev->maxspeed = s_speed);
		UTIL_SetOrigin(bot->pev, Vector(l.x - s_run, l.y, l.z + 37.0f));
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
	if (s_hopTest)
	{
		// (along the pit's floor: 1000 units from where it's at speed, run or hopped)
		if (t.phase == 1)
		{
			UTIL_SetOrigin(bot->pev, Vector(-470.0f, l.y, -320.0f + 37.0f));
			t.phase = 2;
			t.at = now;
			t.mark = 0.0f;
			Arm(bot, HandsFor(Q_max(0.0f, s_testSkill)), 0.6f, Vector(-470.0f, l.y, -320.0f), Vector(3000.0f, l.y, -320.0f), 40.0f);
			j.hop = j.chain = true;
			j.h.tuck = false;
			if (j.h.strafes <= 0)
				j.h.strafes = 2;
			j.skill = Q_max(0.0f, s_testSkill);
			j.abort = s_testSkill < 0.0f;	// (just runs)
			return true;
		}
		if (t.mark <= 0.0f && bot->pev->origin.x > -300.0f)
			t.mark = now;
		if (bot->pev->origin.x > 700.0f || now - t.at > 10.0f)
		{
			FILE *f = fopen("lshop.csv", "a");
			if (f)
			{
				fprintf(f, "%s,%.2f,%.2f,%d,%.0f\n", s_label, s_testSkill, now - t.mark, j.hops, j.msec);
				fclose(f);
			}
			j.on = false;
			t.phase = 0;
		}
		return true;
	}
	if (t.phase == 1)
	{
		if (now - t.at < 0.5f)
			return true;
		t.phase = 2;
		t.at = now;
		if (s_tired > 0.0f)
			bot->pev->fuser2 = s_tired;
		t.cmds = t.msec = 0;
		Hands h = HandsFor(Q_max(0.0f, s_testSkill));
		float spare, T = 0.7f;
		Kind kind = Plan(bot, h, l.gap, l.dz, s_run, l.width < 100.0f, &spare, &T);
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
		j.kind = kind;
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
	if (over || fell || now - t.at > 8.0f || (j.abort && bot->pev->velocity.Make2D().Length() < 20.0f))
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
	if (!s_fast || !Active(bot->entindex()))
		return false;
	// (only the run-up's end and the flight: the rest at a bot's own pace)
	const Jump &j = s_jump[bot->entindex()];
	return j.air || j.hop || (j.backTo <= 0.0f && DotProduct(j.edge.Make2D() - bot->pev->origin.Make2D(), j.d) < 200.0f);
}

// (hopping, and somebody to look at: the view's the fight's, the keys still fly it)
static bool ViewFree(CBasePlayer *bot)
{
	Jump &j = s_jump[bot->entindex()];
	if (j.hop && bot->IsBot() && s_testSkill == -1.0f && static_cast<CCSBot *>(bot)->IsEnemyVisible())
		j.freed = true;	// (and it stays the fight's till it's down: the view isn't yanked back)
	return j.hop && j.freed;
}

bool LsAirView(CBasePlayer *bot)
{
	return Active(bot->entindex()) && !ViewFree(bot);
}

// ---- gaps in the map ------------------------------------------------------------------------------

namespace LsAir
{

// Floor at a spot, no more than a step up or down from z (a trace down, the world and solid movers)
static bool FloorAt(float x, float y, float z, float up, float down, float *at)
{
	TraceResult tr;
	Vector top(x, y, z + up);
	UTIL_TraceLine(top, top - Vector(0, 0, up + down), ignore_monsters, dont_ignore_glass, nullptr, &tr);
	if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
		return false;
	*at = tr.vecEndPos.z;
	return !LsDrDeadlySpot(tr.vecEndPos);
}

static bool Stands(const Vector &floor)
{
	TraceResult tr;
	Vector at = floor + Vector(0, 0, 37.0f);
	UTIL_TraceHull(at, at, ignore_monsters, human_hull, nullptr, &tr);
	return !tr.fStartSolid && !tr.fAllSolid;
}

struct GapInfo { Vector edge, land; float gap, depth, room; bool narrow; };

// The gap ahead of a floor spot, one way: where the floor really ends, where it starts again, the room to run
// up and to land. False: none, or none a jump could cross
static bool Measure(const Vector &p, const Vector2D &d, GapInfo *g)
{
	float z = p.z, at = 0.0f, e = -1.0f;
	for (float a = 0.0f; a <= 64.0f; a += 4.0f)
	{
		if (!FloorAt(p.x + d.x * a, p.y + d.y * a, z, 18.0f, 20.0f, &at))
		{
			e = a;
			break;
		}
		z = at;
	}
	if (e <= 0.0f)
		return false;
	g->edge = Vector(p.x + d.x * (e - 2.0f), p.y + d.y * (e - 2.0f), z);
	bool found = false;
	for (float a = 40.0f; a <= 300.0f; a += 4.0f)
	{
		if (!FloorAt(g->edge.x + d.x * a, g->edge.y + d.y * a, z, 56.0f, 180.0f, &at))
			continue;
		g->gap = a;
		found = true;
		break;
	}
	if (!found)
		return false;
	// (floor to come down on)
	float lz = at;
	g->depth = 0.0f;
	for (float a = 4.0f; a <= 220.0f; a += 4.0f)
	{
		float q;
		if (!FloorAt(g->edge.x + d.x * (g->gap + a), g->edge.y + d.y * (g->gap + a), lz, 18.0f, 20.0f, &q))
			break;
		lz = q;
		g->depth = a;
	}
	if (g->depth < 24.0f)
		return false;
	float in = Q_min(24.0f, 0.5f * g->depth);
	g->land = Vector(g->edge.x + d.x * (g->gap + in), g->edge.y + d.y * (g->gap + in), at);
	if (!FloorAt(g->land.x, g->land.y, at, 18.0f, 20.0f, &at) || !Stands(Vector(g->land.x, g->land.y, at)))
		return false;
	g->land.z = at;
	g->depth -= in;
	// room to run up: floor back from the edge, a body's width clear above it
	float rz = z;
	g->room = 0.0f;
	for (float a = 8.0f; a <= 240.0f; a += 8.0f)
	{
		float q;
		Vector b(g->edge.x - d.x * a, g->edge.y - d.y * a, rz);
		if (!FloorAt(b.x, b.y, rz, 18.0f, 20.0f, &q) || !Stands(Vector(b.x, b.y, Q_max(q, rz) + 2.0f)))
			break;
		rz = q;
		g->room = a;
	}
	// wide enough to curve the run-up
	g->narrow = false;
	for (float a = 8.0f; a <= 170.0f && a <= g->room && !g->narrow; a += 40.0f)
	{
		for (float s : { -40.0f, 40.0f })
		{
			float q;
			if (!FloorAt(g->edge.x - d.x * a - d.y * s, g->edge.y - d.y * a + d.x * s, z, 24.0f, 40.0f, &q))
				g->narrow = true;
		}
	}
	return true;
}

// What the path's jumps came to
struct Link { int from, to; GapInfo g; bool course; float askedAt[MAX_CLIENTS + 1]; bool can[MAX_CLIENTS + 1]; };
static std::vector<Link> s_long;		// links only a strafe or a long jump makes (made at map start)
static std::vector<Link> s_linked;		// (the ones this process linked in the nav itself, this nav load's: s_linkedFor)
static int s_linkedFor = -1;
struct Fail { int to = -1, n = 0, drops = 0; float at = -99.0f, askAt = -99.0f, off = -99.0f, dropAt = -99.0f, seen = -99.0f; };
static Fail s_fail[MAX_CLIENTS + 1];
static std::vector<char> s_longFrom;	// (by area id: has one of those links)
static bool s_anyTeam = false;			// (fun and hide and seek maps: both teams')
static int s_longFor = -1;				// (the nav load they're for)
static float s_hopDist = 0.0f, s_hopTime = 0.0f;
static int s_rushLanded = 0, s_rushKnife = 0, s_rushClose = 0;
static int s_fights = 0, s_rushes = 0, s_rushTry = 0, s_rushNoLand = 0;
static int s_hopped = 0, s_hopRuns = 0;
static int s_took[4], s_made[4], s_missed[4], s_aborted, s_dropped;
static double s_fastTime = 0.0, s_fastCmds = 0.0;

static float SkillOf(CCSBot *me)
{
	if (s_skillAs >= 0.0f)
		return s_skillAs;
	return me->LsSkill() + 0.2f * (me->LsTrait(0xa1) - 0.5f);
}

static Link *LongLink(int from, int to)
{
	if (s_longFor != g_lsNavLoads || from < 0 || size_t(from) >= s_longFrom.size() || !s_longFrom[from])
		return nullptr;
	for (Link &l : s_long)
		if (l.from == from && l.to == to)
			return &l;
	return nullptr;
}

// Each gap's strafe jumps this map, everyone's: made and missed, by where it takes off (a 32-unit cell)
struct GapRecord { int x, y, z, made, missed; };
static std::vector<GapRecord> s_gapRec;
static int s_gapRecFor = -1;

static GapRecord *GapRec(const Vector &edge, bool add)
{
	if (s_gapRecFor != g_lsNavLoads)
	{
		s_gapRec.clear();
		s_gapRecFor = g_lsNavLoads;
	}
	int x = int(floorf(edge.x / 32.0f)), y = int(floorf(edge.y / 32.0f)), z = int(floorf(edge.z / 32.0f));
	for (GapRecord &g : s_gapRec)
		if (abs(g.x - x) <= 1 && abs(g.y - y) <= 1 && abs(g.z - z) <= 1)
			return &g;
	if (!add || s_gapRec.size() >= 512)
		return nullptr;
	s_gapRec.push_back(GapRecord{ x, y, z, 0, 0 });
	return &s_gapRec.back();
}

// A gap the strafe jump keeps missing here (people watching would see it): at least 4 tries, under 3 in 4 made
static bool GapBad(const Vector &edge)
{
	GapRecord *g = GapRec(edge, false);
	return g && g->made + g->missed >= 4 && g->made * 4 < (g->made + g->missed) * 3;
}

static void Note(CCSBot *me, int idx, bool ok)
{
	Jump &j = s_jump[idx];
	(ok ? s_made : s_missed)[j.kind]++;
	if (GapRecord *g = GapRec(j.edge, true))
		(ok ? g->made : g->missed)++;
	if (ok)
		s_fail[idx].n = 0;
	else
	{
		s_fail[idx].n++;
		s_fail[idx].at = gpGlobals->time;
	}
	if (cv_bot_ls_airmove.value > 1.0f)
		UTIL_LogPrintf("[air] %s %s kind %d skill %.2f gap %.0f dz %.0f v0 %.0f off %.1f at %.0f %.0f %.0f\n", STRING(me->pev->netname), ok ? "made" : "missed", j.kind, SkillOf(me), j.gap,
			j.land.z - j.edge.z, j.vFrom.Make2D().Length(), DotProduct(j.from.Make2D() - j.edge.Make2D(), j.d), j.edge.x, j.edge.y, j.edge.z);
}

} // namespace LsAir

// A nav's links that only a strafe or a long jump makes: cleared when the nav's links are worked out, then one for
// each gap found. True: a long one (none of today's jumps makes it, the best hands do), kept
// (worked out again on the same nav - Death Race's course built again once the rides' links are read - the links made
// last time are in the nav already, and a scan finds them linked: they're kept as they were made)
void LsAirLinksClear()
{
	s_long.clear();
	s_longFrom.clear();
	if (s_linkedFor != g_lsNavLoads)
	{
		s_linked.clear();
		s_linkedFor = g_lsNavLoads;
	}
	for (const Link &l : s_linked)
	{
		s_long.push_back(l);
		for (float &t : s_long.back().askedAt)
			t = -99.0f;
		if (size_t(l.from) >= s_longFrom.size())
			s_longFrom.resize(l.from + 1, 0);
		s_longFrom[l.from] = 1;
	}
	s_longFor = g_lsNavLoads;
	s_anyTeam = false;
	for (Fail &f : s_fail)
		f = Fail();
}

// The links kept from the last time on this nav (LsAirLinksClear): their areas' ids, and whether each is a course link
void LsAirLinksMade(std::vector<LsAirMadeLink> *out)
{
	out->clear();
	if (s_linkedFor != g_lsNavLoads)
		return;
	for (const Link &l : s_linked)
		out->push_back(LsAirMadeLink{ l.from, l.to, l.course });
}

// One of those links already (made, or kept from the last time on this nav)
bool LsAirLongHas(int from, int to)
{
	return LongLink(from, to) != nullptr;
}

bool LsAirLongGap(const Vector &p, const Vector2D &d, Vector *land)
{
	if (cv_bot_ls_airmove.value <= 0.0f)
		return false;
	GapInfo g;
	// (narrower ones too where today's check turned them down: a block a full run carries past is braked for in the air -
	// the landing's depth is in the reach)
	if (!Measure(p, d, &g) || g.gap < 130.0f || g.room < 100.0f || g.depth < 24.0f)
		return false;
	Hands h = HandsFor(1.0f);
	float T = 0.7f, v0 = (g.room >= 200.0f && !g.narrow) ? 264.0f : 235.0f;
	if (v0 < 250.0f)
		h.prestrafe = false;
	float reach = Reach(h, v0, 250.0f, 268.3f, Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity")), CVAR_GET_FLOAT("sv_airaccelerate"), g.land.z - g.edge.z, &T);
	if (reach < 0.0f || reach + 16.0f - 8.0f < g.gap || !ArcClear(nullptr, g.edge, g.land, T))
		return false;
	*land = g.land;
	return true;
}

// 0: not kept (no clear gap there); 1: kept, the best hands' only; 2: kept, and an average runner makes it too - a part of
// the course (deathrun's course is worked out over it: a map built for that jump goes on past it)
int LsAirLongAdd(int from, int to, const Vector &p, const Vector2D &d, bool made)
{
	Link l;
	l.from = from;
	l.to = to;
	for (float &t : l.askedAt)
		t = -99.0f;
	if (!Measure(p, d, &l.g))
		return 0;
	float spare, T;
	l.course = Plan(nullptr, HandsFor(0.5f), l.g.gap, l.g.land.z - l.g.edge.z, l.g.room, l.g.narrow, &spare, &T) != NONE;
	s_long.push_back(l);
	if (size_t(from) >= s_longFrom.size())
		s_longFrom.resize(from + 1, 0);
	s_longFrom[from] = 1;
	// (linked in the nav by the caller: remembered for a rebuild on this nav)
	if (made)
	{
		if (s_linkedFor != g_lsNavLoads)
		{
			s_linked.clear();
			s_linkedFor = g_lsNavLoads;
		}
		s_linked.push_back(l);
	}
	return l.course ? 2 : 1;
}

// A path over a link: one of those this bot's own jumps don't make is no way for it
bool LsAirCantLink(CCSBot *bot, const CNavArea *area, const CNavArea *fromArea)
{
	if (s_long.empty() || !fromArea)
		return false;
	Link *l = LongLink(fromArea->GetID(), area->GetID());
	if (!l)
		return false;
	int idx = bot->entindex();
	// (deathrun: one of the best hands' only, only as a short cut along the course - never onto floor the course doesn't
	// otherwise reach)
	if (LsDrOn() && !l->course && !LsDrShortcut(fromArea, area))
		return true;
	if (cv_bot_ls_airmove.value <= 0.0f || (bot->m_iTeam != CT && !s_anyTeam))
		return true;
	// (missed it twice lately: not again for a while)
	if (s_fail[idx].to == l->to && (s_fail[idx].n >= 2 || s_fail[idx].drops >= 3) && gpGlobals->time - s_fail[idx].seen < 60.0f)
		return true;
	if (Q_fabs(gpGlobals->time - l->askedAt[idx]) > 2.0f)
	{
		float spare, T;
		l->askedAt[idx] = gpGlobals->time;
		l->can[idx] = Plan(bot, HandsFor(SkillOf(bot)), l->g.gap, l->g.land.z - l->g.edge.z, l->g.room, l->g.narrow, &spare, &T) != NONE;
	}
	return !l->can[idx];
}

bool LsAirJumping(int idx)
{
	return idx >= 1 && idx <= MAX_CLIENTS && s_jump[idx].on;
}

void LsAirStop(int idx)
{
	if (idx >= 1 && idx <= MAX_CLIENTS && s_jump[idx].on && !s_jump[idx].air)
	{
		s_jump[idx].on = false;
		s_dropped++;
	}
}

static bool LsAirStart(CBasePlayer *bot, const GapInfo &g, bool link)
{
	int idx = bot->entindex();
	Jump &j = s_jump[idx];
	CCSBot *me = static_cast<CCSBot *>(bot);
	Hands h = HandsFor(SkillOf(me));
	float spare, T = 0.7f;
	Kind kind = Plan(bot, h, g.gap, g.land.z - g.edge.z, g.room, g.narrow, &spare, &T);
	if (kind == NONE || !ArcClear(bot, g.edge, g.land, T))
		return false;
	Vector2D d = (g.land - g.edge).Make2D();
	d.NormalizeInPlace();
	Vector2D back = g.edge.Make2D() - bot->pev->origin.Make2D();
	float toEdge = DotProduct(back, d), aside = Q_fabs(back.x * d.y - back.y * d.x);
	// (lined up, or far enough off to get lined up)
	if (toEdge < -8.0f || toEdge > 330.0f || aside > 12.0f + 0.5f * Q_max(0.0f, toEdge))
		return false;
	float want = kind == LONGJUMP ? 190.0f : 90.0f, along = DotProduct(bot->pev->velocity.Make2D(), d);
	bool slow = along < 0.85f * bot->pev->maxspeed && toEdge < Q_min(want, g.room - 20.0f);
	if ((slow || (kind == LONGJUMP && toEdge < 150.0f)) && aside > 20.0f)
		return false;
	Arm(bot, HandsAs(h, kind), T, g.edge, g.land, g.depth);
	j.kind = kind;
	j.gap = g.gap;
	j.link = link;
	if (slow || (kind == LONGJUMP && toEdge < 150.0f))
		j.backTo = Q_min(want + 10.0f, g.room - 16.0f);
	if (me->IsCrouching())
		me->StandUp();
	s_took[kind]++;
	return true;
}

// A path's link over a gap (a think: LsDrPathTick), p on the floor at the takeoff's edge. 1: on it. 0: today's jump
// for it. -1: a link only a jump of this kind makes, and it isn't making it - another way
int LsAirLink(CCSBot *bot, const CNavArea *A, const CNavArea *B, const Vector &p, const Vector2D &d)
{
	int idx = bot->entindex();
	if (cv_bot_ls_airmove.value <= 0.0f || idx < 1 || idx > MAX_CLIENTS)
		return 0;
	Jump &j = s_jump[idx];
	float now = gpGlobals->time;
	if (j.on)
	{
		j.keepAt = now;
		return 1;
	}
	const Link *l = LongLink(A->GetID(), B->GetID());
	Fail &f = s_fail[idx];
	// (forgotten when it's been away from this gap a minute: not after a minute of anything)
	if (f.to != B->GetID() || now - f.seen > 60.0f)
	{
		float asked = f.to == B->GetID() ? f.askAt : -99.0f;
		f = Fail();
		f.to = B->GetID();
		f.askAt = asked;
	}
	f.seen = now;
	// (a newbie's is a running jump: today's, which times it well enough)
	if (!l && HandsFor(SkillOf(bot)).strafes <= 0)
		return 0;
	// (it let go of this one a moment ago - held up, lined up wrong, stuck behind somebody: not again straight away; let go
	// three times, it's today's jump for this gap - not one started and dropped every think: deathrun_death's runners
	// stood at its end like that)
	if (f.drops >= 3 || now - f.dropAt < 1.5f || LsDrHolding(idx))
		return l ? (f.drops >= 3 ? -1 : 1) : 0;
	if (f.n >= 2)
		return l ? -1 : 0;
	if (!(bot->pev->flags & FL_ONGROUND) || bot->pev->waterlevel >= 2)
		return l ? 1 : 0;
	GapInfo g;
	// (what today's running jump does surely, it does: this is for the ones it doesn't)
	// (a link of its own: what was measured when it was made)
	if (l)
		g = l->g;
	// (deathrun: every gap it can judge - its length, the height, the run-up, the speed its hands get out of it - with just
	// the jump that makes it; elsewhere only past what today's running jump makes surely)
	// (where today's running jump makes it surely - up to about 160 level - it's that jump: the strafe jump on deathrun_death's
	// short stones missed more, 1 in 4 against none)
	float least = 160.0f;
	if (!l && (!Measure(p, d, &g) || (g.gap < least && !(g.land.z - g.edge.z > 20.0f && g.gap > 135.0f))))
		return 0;
	// (this map's own record of the jump here: one that's missed too often isn't taken - today's jump, or for a link
	// only the strafe jump makes, another way)
	if (GapBad(g.edge))
		return l ? -1 : 0;
	if (LsAirStart(bot, g, true))
		return 1;
	if (cv_bot_ls_airmove.value > 1.0f && f.askAt < -50.0f)
	{
		float spare = 0.0f, T = 0.0f;
		Kind k = Plan(bot, HandsFor(SkillOf(bot)), g.gap, g.land.z - g.edge.z, g.room, g.narrow, &spare, &T);
		UTIL_LogPrintf("[air] %s today's jump: gap %.0f dz %.0f room %.0f%s depth %.0f, its best jump %s (%+.0f) at %.0f %.0f %.0f\n", STRING(bot->pev->netname), g.gap, g.land.z - g.edge.z,
			g.room, g.narrow ? " narrow" : "", g.depth, k == NONE ? "doesn't make it" : "makes it, not lined up", spare, g.edge.x, g.edge.y, g.edge.z);
		f.askAt = -40.0f;
	}
	if (l)
	{
		// (a while at it and it can't start: lined up badly, no run-up, a slower gun out)
		if (f.askAt < now - 6.0f)
			f.off = now;
		f.askAt = now;
		return now - f.off > 5.0f ? -1 : 1;
	}
	return 0;
}

// Along the way: hop after hop where a zombie chases or a human runs, one long flight after another where there's
// little gravity and a lot of air control (scoutzknivez). A think
static float s_nextHop[MAX_CLIENTS + 1];
static int s_zr[5];	// zombie modes' hop looks: no zombie/human about as it should be, not running or busy, no open way, a mate in the way, hopped
static float s_landAt[MAX_CLIENTS + 1];	// its last flight came down
static float s_band[3][6];					// under 0.4, 0.4 to 0.7, over: seconds alive, moving, in the air, stuck, in the air on a flight of ours
static float s_askedHop[MAX_CLIENTS + 1];	// asked to hop along (gm_humanbots' gm_hb_bhop: ls_air hop), when
static int s_askedHops[MAX_CLIENTS + 1];

static bool LsAirLowGravity()
{
	return CVAR_GET_FLOAT("sv_gravity") <= 400.0f && CVAR_GET_FLOAT("sv_airaccelerate") >= 50.0f && CVAR_GET_FLOAT("bot_ls_surf") <= 0.0f;
}

// How long a bot stays down between flights
static float LsAirRest(float skill, float keen)
{
	if (skill >= 0.7f)
		return RANDOM_FLOAT(0.15f, 0.6f) + 1.5f * (1.0f - 0.7f * keen) * RANDOM_FLOAT(0.3f, 1.0f);
	// (an average player flies a few times a round, a new one once in a while: most of their jumps are the stock ones)
	float least = skill >= 0.4f ? 14.0f : 45.0f;
	return RANDOM_FLOAT(least, 2.0f * least) * (1.5f - keen);
}

// A flight from here comes down safely there: floor, room to stand, not a long fall, nothing in the way
static bool LsAirCanLand(CBasePlayer *bot, const Vector &feet, const Vector &at, float flight, Vector *spot)
{
	float z;
	if (!FloorAt(at.x, at.y, at.z, 48.0f, 100.0f, &z) || Q_fabs(z - feet.z) > 120.0f)
		return false;
	Vector land(at.x, at.y, z);
	if (!Stands(land + Vector(0, 0, 2.0f)) || !ArcClear(bot, feet + Vector(0, 0, 2.0f), land + Vector(0, 0, 2.0f), flight))
		return false;
	*spot = land;
	return true;
}

static float s_nextDodge[MAX_CLIENTS + 1], s_knifeUntil[MAX_CLIENTS + 1];

// Rushing somebody with the knife (low gravity): the knife stays out (CCSBot::EquipBestWeapon)
bool LsAirKnife(CCSBot *me)
{
	int idx = me->entindex();
	if (idx < 1 || idx > MAX_CLIENTS || s_knifeUntil[idx] <= gpGlobals->time)
		return false;
	CBasePlayer *pEnemy = me->GetEnemy();
	if (s_knifeUntil[idx] > gpGlobals->time + 10.0f || !pEnemy || !pEnemy->IsAlive() || (pEnemy->pev->origin - me->pev->origin).Length() > 1600.0f)
	{
		s_knifeUntil[idx] = 0.0f;
		return false;
	}
	return true;
}

// A knife rush where there's little gravity: one who likes the knife, an enemy not too far, and a moment for it - their
// gun not ready (its bolt, a reload), their back turned, or now and then just because. Flight after flight at them with
// the knife out; the attack's own knife fight once it's down beside them. True: a flight started
static float s_rushCheck[MAX_CLIENTS + 1];

bool CCSBot::LsAirRush(float skill, float flight, const Vector &feet)
{
	int idx = entindex();
	float now = gpGlobals->time;
	CBasePlayer *pEnemy = GetEnemy();
	if (!pEnemy || !pEnemy->IsAlive() || skill < 0.4f)
		return false;
	bool going = LsAirKnife(this);
	Vector2D to = (pEnemy->pev->origin - pev->origin).Make2D();
	float range = to.Length(), reach = 0.95f * pev->maxspeed * flight;
	if (range < 120.0f || range > 2.0f * reach)
		return false;
	if (!going)
	{
		// (looked at once a second a fight; the knife's for the ones who like it)
		if (s_rushCheck[idx] > now + 300.0f)
			s_rushCheck[idx] = 0.0f;
		if (now < s_rushCheck[idx] || LsTrait(0xa3) < 0.35f)
			return false;
		s_rushCheck[idx] = now + 1.0f;
		// (rare, and for a reason: they're nearly dead and close; it's close enough that the knife's there sooner than
		// its own scope and bolt; or it's the cocky sort)
		CBasePlayerWeapon *pMine = GetActiveWeapon();
		bool weak = pEnemy->pev->health <= 40.0f && range < reach;
		bool sooner = range < 0.7f * reach && (IsReloading() || (pMine && pMine->m_flNextPrimaryAttack > UTIL_WeaponTimeBase() + 0.5f));
		bool cocky = LsTrait(0xa3) > 0.85f;
		float chance = weak ? 0.3f : sooner ? 0.12f : cocky ? 0.03f : 0.0f;
		s_rushTry++;
		if (RANDOM_FLOAT(0.0f, 1.0f) > chance)
			return false;
	}
	// (where it comes down: beside them, or as far as a flight goes their way - nearer if that's over a drop)
	to = to / range;
	float want = Q_min(range - 50.0f, reach);
	Vector spot;
	bool found = false;
	for (float f = 1.0f; f >= 0.5f && !found; f -= 0.125f)
	{
		Vector at(pev->origin.x + to.x * want * f, pev->origin.y + to.y * want * f, (range - 50.0f <= reach && f == 1.0f) ? pEnemy->pev->origin.z - 36.0f : feet.z);
		found = LsAirCanLand(this, feet, at, flight, &spot);
	}
	if (!found)
	{
		s_rushNoLand++;
		return false;
	}
	if (!going)
		s_rushes++;
	s_knifeUntil[idx] = now + flight + 2.5f;
	EquipKnife();
	if (cv_bot_ls_airmove.value > 1.0f)
		UTIL_LogPrintf("[air] %s rush %s: holding %s after the switch, %.0f from them\n", STRING(pev->netname), going ? "on" : "starts", m_pActiveItem ? STRING(m_pActiveItem->pev->classname) : "-", range);
	Hands h = HandsFor(skill);
	h.prestrafe = false;
	h.tuck = true;
	if (h.strafes <= 0)
		h.strafes = 2;
	Arm(this, h, flight, feet, spot, 40.0f);
	struct LsAir::Jump &j = s_jump[idx];
	j.hop = j.fight = j.freed = j.rush = true;
	j.skill = skill;
	j.kind = STRAFE;
	j.mark = 0.0f;
	s_hopRuns++;
	s_fights++;
	s_nextDodge[idx] = now + flight + 0.2f;
	LsWhy("air: a knife rush");
	return true;
}

// In a fight where there's little gravity: off the ground while the gun's no use (its bolt, a reload) or shots are
// coming in - aside, or at them with the knife for the ones who like that. True: a flight started
bool CCSBot::LsAirFightFlight(float skill)
{
	int idx = entindex();
	float now = gpGlobals->time;
	CBasePlayer *pEnemy = GetEnemy();
	if (!IsAttacking() || !IsEnemyVisible() || !pEnemy || IsUsingLadder() || IsOnLadder() || pev->waterlevel >= 1 || (pev->flags & (FL_FROZEN | FL_DUCKING)) || IsCrouching())
		return false;
	if (s_nextDodge[idx] > now + 300.0f)
		s_nextDodge[idx] = 0.0f;
	if (now < s_nextDodge[idx])
		return false;
	s_nextDodge[idx] = now + 0.4f;
	float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (pev->gravity > 0.0f ? pev->gravity : 1.0f)), flight = 2.0f * 268.0f / g;
	Vector feet = pev->origin - Vector(0, 0, 36.0f), spot;
	if (LsAirRush(skill, flight, feet))
		return true;
	CBasePlayerWeapon *pGun = GetActiveWeapon();
	bool idle = pGun && !IsUsingKnife() && (IsReloading() || pGun->m_flNextPrimaryAttack > UTIL_WeaponTimeBase() + 0.6f), hit = GetTimeSinceAttacked() < 0.8f;
	if (!idle && !hit && !IsUsingKnife())
		return false;
	if (RANDOM_FLOAT(0.0f, 1.0f) > (skill >= 0.7f ? 0.45f : skill >= 0.4f ? 0.06f : 0.0f))
		return false;
	Vector2D to = (pEnemy->pev->origin - pev->origin).Make2D();
	float range = to.Length();
	if (range < 1.0f)
		return false;
	to = to / range;
	bool found = false;
	// aside (or aside and nearer): the first of a few that has a floor to come down on
	if (!found && !IsUsingKnife())
	{
		float first = RANDOM_LONG(0, 1) ? 1.0f : -1.0f;
		for (int n = 0; n < 6 && !found; n++)
		{
			float turn = first * ((n & 1) ? -1.0f : 1.0f) * (90.0f - 20.0f * float(n / 2));
			float far = 420.0f - 90.0f * float(n / 2);
			Vector2D d = Dir(YawOf(to) + turn);
			found = LsAirCanLand(this, feet, feet + Vector(d.x * far, d.y * far, 0.0f), flight, &spot);
		}
	}
	if (!found)
		return false;
	Hands h = HandsFor(skill);
	h.prestrafe = false;
	h.tuck = true;
	if (h.strafes <= 0)
		h.strafes = 2;
	Arm(this, h, flight, feet, spot, 40.0f);
	struct LsAir::Jump &j = s_jump[idx];
	j.hop = j.fight = j.freed = true;
	j.skill = skill;
	j.kind = STRAFE;
	j.mark = 0.0f;
	s_hopRuns++;
	s_fights++;
	s_nextDodge[idx] = now + flight + LsAirRest(skill, LsTrait(0xa2));
	LsWhy("air: a flight in a fight");
	return true;
}

// Where people fell or burned to death this map (zombie modes: no hopping by those places)
struct FallSpot { Vector at; float when; };
static std::vector<FallSpot> s_falls;
static int s_fallsFor = -1;
static bool s_wasAlive[MAX_CLIENTS + 1];
static Vector s_lastGround[MAX_CLIENTS + 1];

static void LsAirFallsStep()
{
	if (s_fallsFor != g_lsNavLoads)
	{
		s_falls.clear();
		s_fallsFor = g_lsNavLoads;
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		bool alive = p && p->IsAlive();
		if (alive && (p->pev->flags & FL_ONGROUND))
			s_lastGround[i] = p->pev->origin;
		if (s_wasAlive[i] && !alive && p)
		{
			// (killed by the world or a hurt, not a player: a fall, lava, a pit)
			edict_t *infl = p->pev->dmg_inflictor;
			bool byPlayer = infl && !FNullEnt(infl) && (infl->v.flags & FL_CLIENT) && infl != p->edict();
			if (!byPlayer && s_falls.size() < 128)
				s_falls.push_back(FallSpot{ s_lastGround[i], gpGlobals->time });
		}
		s_wasAlive[i] = alive;
	}
}

static bool LsAirNearFall(const Vector &at)
{
	for (const FallSpot &f : s_falls)
		if ((f.at - at).Make2D().IsLengthLessThan(320.0f) && Q_fabs(f.at.z - at.z) < 160.0f)
			return true;
	return false;
}

// A door (or a door that's a floor's edge, a gate) near a spot
static bool LsAirNearDoor(const Vector &at)
{
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityInSphere(pEnt, at, 110.0f)) != nullptr)
	{
		const char *c = STRING(pEnt->pev->classname);
		if (!Q_strncmp(c, "func_door", 9) || FStrEq(c, "func_ladder") || FStrEq(c, "func_breakable") || FStrEq(c, "func_wall_toggle"))
			return true;
	}
	return false;
}

static bool LsAirSees(CCSBot *me, CBasePlayer *p)
{
	Vector eye = p->pev->origin + p->pev->view_ofs;
	return me->IsVisible(&eye, false);
}

// Zombie modes: worth hopping now? A human: a zombie it knows about close (under 700 units) and not in front of where
// it's going. A zombie: a human it sees, ahead, 250-1200 off (*chase, *to: run straight at them)
bool CCSBot::LsAirZombieHop(bool *chase, Vector *to)
{
	*chase = false;
	bool zombie = LsZeOn() ? m_iTeam == TERRORIST : LsZpZombie();
	Vector2D way = HasPath() && m_pathLength >= 2 ? (m_goalPosition - pev->origin).Make2D() : pev->velocity.Make2D();
	if (way.IsLengthLessThan(1.0f))
		way = pev->velocity.Make2D();
	way.NormalizeInPlace();
	float best = 1e9f;
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (!p || p == this || !p->IsAlive() || p->m_iTeam == m_iTeam || p->pev->iuser1)
			continue;
		Vector2D off = (p->pev->origin - pev->origin).Make2D();
		float d = off.Length();
		if (Q_fabs(p->pev->origin.z - pev->origin.z) > 160.0f || !LsAirSees(this, p))
			continue;
		if (!zombie && d < 700.0f && DotProduct(off, way) < 0.3f * d)
			return true;
		if (zombie && d > 250.0f && d < 1200.0f && DotProduct(off, way) > 0.7f * d && d < best)
		{
			best = d;
			*to = p->pev->origin - Vector(0, 0, 36.0f);
			*chase = true;
		}
	}
	return *chase;
}

void CCSBot::LsAirHopTick()
{
	int idx = entindex(), which = int(cv_bot_ls_airmove_hop.value);
	if (idx < 1 || idx > MAX_CLIENTS || !IsAlive() || s_testSkill != -1.0f)
		return;
	// (ls_air's count: on the move, in the air and stuck, by how good they are)
	{
		int band = SkillOf(this) >= 0.7f ? 2 : SkillOf(this) >= 0.4f ? 1 : 0;
		bool up = !(pev->flags & FL_ONGROUND) && !IsOnLadder();
		s_band[band][0] += 0.1f;
		if (up || pev->velocity.Make2D().Length() > 100.0f)
			s_band[band][1] += 0.1f;
		if (up)
			s_band[band][2] += 0.1f;
		if (m_isStuck)
			s_band[band][3] += 0.1f;
		if (up && s_jump[idx].on)
			s_band[band][4] += 0.1f;
		// (stuck on a flight, or within 3 s of coming down from one)
		if (m_isStuck && (s_jump[idx].on || gpGlobals->time - s_landAt[idx] < 3.0f))
			s_band[band][5] += 0.1f;
	}
	struct LsAir::Jump &j = s_jump[idx];
	float now = gpGlobals->time;
	if (cv_bot_ls_airmove.value <= 0.0f)
		which = 0;
	bool low = (which & 1) && LsAirLowGravity();
	bool zombies = !low && (which & 2) && (LsZpOn() || LsZeOn());
	// (asked: a good player's few hops on a quiet run, whatever the mode - nobody about, not the last one left)
	bool asked = !low && !zombies && ((j.on && j.hop && j.asked) || Q_fabs(now - s_askedHop[idx]) < 0.6f);
	if ((!low && !zombies && !asked) || (j.on && !j.hop))
		return;
	if (asked && !j.on)
	{
		int mates = 0;
		for (int c = 1; c <= gpGlobals->maxClients; c++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(c);
			if (p && p != this && p->IsAlive() && p->m_iTeam == m_iTeam)
				mates++;
		}
		if (!mates || !LsCalm() || !IsRunning())
			return;
	}
	// (bot_ls_airmove_hop + 4: terrorists only, 8: counter-terrorists only - to measure one side against the other)
	if (!asked && (((which & 4) && m_iTeam != TERRORIST) || ((which & 8) && m_iTeam != CT)))
		return;
	if (s_nextHop[idx] > now + 300.0f)
		s_nextHop[idx] = 0.0f;	// (a new map's clock)
	float skill = Clamp(SkillOf(this), 0.0f, 1.0f);
	bool ground = (pev->flags & FL_ONGROUND) != 0;
	// (a fight has its own pace: a dodge or a knife rush doesn't wait for the travel's rest)
	if (low && !j.on && ground && LsAirFightFlight(skill))
		return;
	if (!j.on && ((now < s_nextHop[idx] && !asked) || (!low && skill < (zombies ? 0.5f : 0.7f))))	// (from 0.5 a chain pays: 276 u/s against 250 on the bench)
		return;
	if (j.on && !ground && !j.chain)
		return;
	// (zombie modes: a human with a zombie close behind it, a zombie with a human ahead - the only times hops pay)
	Vector chaseTo;
	bool chase = false;
	if (zombies && !j.on && !LsAirZombieHop(&chase, &chaseTo))
	{
		s_zr[0]++;
		return;
	}
	if (zombies && j.on)
		LsAirZombieHop(&chase, &chaseTo);
	int zr = 1;
	if (chase && !j.on && (!HasPath() || m_pathLength < 2))
	{
		// (a zombie running at somebody, no path: straight at them)
		;
	}
	if (((!HasPath() || m_pathLength < 2) && !chase) || (IsAttacking() && !zombies) || IsUsingLadder() || IsOnLadder() || IsCrouching() || (!j.on && !ground) || pev->waterlevel >= 1 || IsUsingScope() || m_bIsDefusing
		|| (pev->flags & FL_FROZEN) || (!j.on && pev->velocity.Make2D().Length() < (low ? 0.5f : 0.8f) * pev->maxspeed) || LsNarrowFooting() || (IsEnemyVisible() && !zombies) || (CSGameRules() && CSGameRules()->IsFreezePeriod()))
	{
		if (zombies && !j.on)
			s_zr[zr]++;
		return;
	}
	// the farthest point of its path it can go straight to (a flight: one about as far as it flies)
	float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (pev->gravity > 0.0f ? pev->gravity : 1.0f));
	float flight = 2.0f * 268.0f / g, most = low ? 1.05f * pev->maxspeed * flight : 1200.0f, least = low ? 260.0f : 600.0f;	// (hops pay from about three: one jump's slowdown costs what it gains)
	if (j.on)
		least = 200.0f;
	Vector feet = pev->origin - Vector(0, 0, (pev->flags & FL_DUCKING) ? 18.0f : 36.0f);
	Vector2D vel = pev->velocity.Make2D();
	Vector spot;
	int best = -1;
	if (low)
	{
		// (anywhere along its path that far off: the farthest it can fly to)
		float farthest = 220.0f;
		for (int i = m_pathIndex; i < m_pathLength && i <= m_pathIndex + 8 && !m_path[i].ladder; i++)
		{
			Vector a = i == m_pathIndex ? feet : m_path[i - 1].pos, b = m_path[i].pos;
			float len = (b - a).Make2D().Length();
			int parts = Q_max(1, Q_min(10, int(len / 110.0f)));
			for (int n = 1; n <= parts; n++)
			{
				Vector at = a + (b - a) * (float(n) / float(parts));
				Vector2D to = at.Make2D() - feet.Make2D();
				float dist = to.Length();
				if (dist <= farthest + 40.0f || dist > most || DotProduct(to, vel) < 0.6f * dist * vel.Length())
					continue;
				if (LsAirCanLand(this, feet, at, flight, &at))
				{
					farthest = dist;
					spot = at;
					best = i;
				}
			}
		}
	}
	int pathFirst = HasPath() ? Q_min(m_pathLength - 1, m_pathIndex + 10) : -1;
	for (int i = chase ? pathFirst + 1 : pathFirst; !low && i >= (HasPath() ? m_pathIndex : 0) && best < 0; i--)
	{
		bool ladder = false;
		for (int k = m_pathIndex; k <= i && k < m_pathLength && HasPath(); k++)
			ladder = ladder || m_path[k].ladder != nullptr;
		Vector point = (i > pathFirst) ? chaseTo : m_path[i].pos;
		Vector2D to = point.Make2D() - feet.Make2D();
		float dist = to.Length();
		if (ladder || dist < least || dist > most || DotProduct(to, vel) < 0.9f * dist * vel.Length())
			continue;
		// (floor all the way, about level, room over it for a jump)
		TraceResult tr;
		Vector a(pev->origin.x, pev->origin.y, feet.z + 56.0f), b(point.x, point.y, point.z + 56.0f);
		UTIL_TraceHull(a, b, ignore_monsters, human_hull, edict(), &tr);
		if (tr.fStartSolid || tr.flFraction < 1.0f)
			continue;
		bool floor = true;
		float z = feet.z;
		to = to / dist;
		for (float s = 48.0f; s < dist && floor; s += 48.0f)
		{
			float at, side;
			Vector q(feet.x + to.x * s, feet.y + to.y * s, z);
			floor = FloorAt(q.x, q.y, z, 30.0f, 40.0f, &at);
			z = at;
			// (zombie modes: no drop beside the way - a hop that drifts doesn't go off a ledge - and no door or ladder by it)
			if (floor && zombies)
				floor = !LsAirNearFall(q) && FloorAt(q.x - to.y * 56.0f, q.y + to.x * 56.0f, z, 30.0f, 40.0f, &side) && FloorAt(q.x + to.y * 56.0f, q.y - to.x * 56.0f, z, 30.0f, 40.0f, &side) && !LsAirNearDoor(q);
		}
		if (floor)
		{
			best = i;
			spot = point;
		}
	}
	if (best < 0)
	{
		if (zombies && !j.on)
			s_zr[2]++;
		return;
	}
	// (nobody on its side in the way)
	Vector2D to = spot.Make2D() - feet.Make2D();
	to.NormalizeInPlace();
	for (int c = 1; c <= gpGlobals->maxClients; c++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(c);
		if (!p || p == this || !p->IsAlive() || p->m_iTeam != m_iTeam)
			continue;
		Vector2D off = (p->pev->origin - pev->origin).Make2D();
		float ahead = DotProduct(off, to);
		if (ahead > 0.0f && ahead < 220.0f && Q_fabs(off.x * to.y - off.y * to.x) < 48.0f && Q_fabs(p->pev->origin.z - pev->origin.z) < 100.0f)
		{
			if (zombies && !j.on)
				s_zr[3]++;
			return;
		}
	}
	if (j.on)
	{
		j.land = spot;
		j.keepAt = now;
		return;
	}
	Hands h = HandsFor(skill);
	h.prestrafe = false;
	h.tuck = low;
	if (h.strafes <= 0)
		h.strafes = 2;
	Arm(this, h, flight, feet, spot, 40.0f);
	j.hop = true;
	j.chain = !low;
	j.zombie = zombies;
	if (zombies)
	{
		s_zr[4]++;
		if (cv_bot_ls_airmove.value > 1.0f)
			UTIL_LogPrintf("[air] %s hops at %.0f %.0f %.0f toward %.0f %.0f %.0f\n", STRING(pev->netname), pev->origin.x, pev->origin.y, pev->origin.z, spot.x, spot.y, spot.z);
	}
	j.asked = asked;
	j.most = asked ? Q_max(3, s_askedHops[idx]) : 99;
	if (asked)
		s_askedHop[idx] = -99.0f;
	j.skill = skill;
	j.kind = STRAFE;
	j.mark = 0.0f;
	s_hopRuns++;
	// (how often: a keen one's most of the time, nobody's every time)
	// (low gravity's the mode: the good ones are up again about as soon as they're down, an average player now and then, a
	// new one rarely)
	if (low)
		s_nextHop[idx] = now + flight + LsAirRest(skill, LsTrait(0xa2));
	else
		s_nextHop[idx] = now + flight + RANDOM_FLOAT(0.5f, 2.0f) + 3.0f * (1.0f - LsTrait(0xa2)) * RANDOM_FLOAT(0.4f, 1.2f);
	LsWhy(low ? "air: a long flight" : "air: hops along");
}

// Fun and hide and seek maps (deathrun and Zombie Escape have their own: cs_bot_ls_deathrun.cpp): the wide gaps
// linked once a nav, a few areas a frame, and the path's jumps over them. Never on the classic maps
static int s_linkFor = -1;
static size_t s_linkAt = 0;

static bool LsAirMapKind()
{
	if (LsDrOn() || LsZeOn())
		return false;
	const char *map = STRING(gpGlobals->mapname);
	return !Q_strnicmp(map, "fun_", 4) || !Q_strnicmp(map, "hns_", 4);
}

// Each frame (CCSBotManager::StartFrame)
void LsAirStep()
{
	if (cv_bot_ls_airmove.value > 0.0f && (LsZpOn() || LsZeOn()))
		LsAirFallsStep();
	// (after the map's first seconds: its mode's settings, its nav and the map I/O's own links are in by then)
	if (cv_bot_ls_airmove.value <= 0.0f || gpGlobals->time < 8.0f || TheNavAreaList.empty() || !LsAirMapKind() || (s_linkFor == g_lsNavLoads && s_linkAt >= TheNavAreaList.size()))
		return;
	if (s_linkFor != g_lsNavLoads)
	{
		s_linkFor = g_lsNavLoads;
		s_linkAt = 0;
		LsAirLinksClear();
		s_anyTeam = true;
		LsDrHurtsRead();
	}
	size_t i = 0, until = s_linkAt + 2;
	for (CNavArea *area : TheNavAreaList)
	{
		if (i++ < s_linkAt)
			continue;
		if (i > until)
			break;
		if (s_long.size() >= 200)
			continue;
		const Extent *e = area->GetExtent();
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			bool ns = dir == NORTH || dir == SOUTH;
			Vector2D dv;
			DirectionToVector2D((NavDirType)dir, &dv);
			float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
			CNavArea *lastTo = nullptr;
			for (float t = from + 12.5f; t < to; t += 25.0f)
			{
				Vector p, land;
				p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x) - dv.x * 12.0f;
				p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) - dv.y * 12.0f : t;
				p.z = area->GetZ(&p);
				if (!LsAirLongGap(p, dv, &land))
					continue;
				Vector at = land + Vector(0, 0, 8.0f);
				CNavArea *dest = TheNavAreaGrid.GetNavArea(&at);
				if (!dest || dest == area || dest == lastTo || Q_fabs(dest->GetZ(&at) - land.z) > 24.0f)
					continue;
				if (area->IsConnected(dest, NUM_DIRECTIONS))
				{
					// (linked already - in the nav file, learned with the strafe jumps on, or made on this nav before: still only for
					// those who make it, where the areas are apart and today's running jump falls short - as deathrun's)
					const Extent *f = dest->GetExtent();
					float sep = Q_max(Q_max(f->lo.x - e->hi.x, e->lo.x - f->hi.x), Q_max(f->lo.y - e->hi.y, e->lo.y - f->hi.y));
					if (sep > 10.0f && (land - p).Make2D().Length() > 210.0f && !LsAirLongHas(area->GetID(), dest->GetID()))
						LsAirLongAdd(area->GetID(), dest->GetID(), p, dv);
					lastTo = dest;
					continue;
				}
				// (kept first: a link the path search can't look up would be anyone's)
				size_t had = s_long.size();
				LsAirLongAdd(area->GetID(), dest->GetID(), p, dv, true);
				if (s_long.size() > had)
					area->ConnectTo(dest, (NavDirType)dir);
				lastTo = dest;
			}
		}
	}
	s_linkAt = until;
	if (s_linkAt >= TheNavAreaList.size() && !s_long.empty())
	{
		CONSOLE_ECHO("Loner-Strike: %d links only a strafe jump makes\n", int(s_long.size()));
		LsIoNavChanged();
	}
}

// In path movement: one of those links next
void CCSBot::LsAirPathTick()
{
	if (cv_bot_ls_airmove.value <= 0.0f || s_long.empty() || !s_anyTeam || !LsAirMapKind() || m_pathLength < 2 || IsAttacking() || IsUsingLadder())
		return;
	for (int i = Q_max(1, m_pathIndex - 1); i < m_pathLength && i <= m_pathIndex + 2; i++)
	{
		const CNavArea *A = m_path[i - 1].area, *B = m_path[i].area;
		if (m_path[i].ladder || !A || !B || m_lastKnownArea == B)
			continue;
		const Link *l = LongLink(A->GetID(), B->GetID());
		if (!l)
			continue;
		if ((pev->origin - l->g.edge).Make2D().IsLengthGreaterThan(340.0f) || Q_fabs(pev->origin.z - l->g.edge.z) > 120.0f)
			return;
		Vector2D d = (l->g.land - l->g.edge).Make2D();
		d.NormalizeInPlace();
		int air = LsAirLink(this, A, B, l->g.edge - Vector(d.x * 10.0f, d.y * 10.0f, 0.0f), d);
		if (air < 0)
		{
			LsForceBadArea(B, 45.0f);
			DestroyPath();
			LsWhy("air: can't make that jump, another way");
		}
		else if (air > 0)
		{
			// (on it: the jump's keys; not yet: lines up behind the edge)
			LsSteer(LsAirJumping(entindex()) ? l->g.land : l->g.edge - Vector(d.x * 60.0f, d.y * 60.0f, 0.0f));
			ResetStuckMonitor();
		}
		return;
	}
}

// A jump from a floor edge to a floor spot, for whoever wants one (a recorded way in): the least jump this bot's
// hands make it with. False, nothing started: no jump of its own makes it from where it stands
bool LsAirJumpTo(CBasePlayer *bot, const Vector &edge, const Vector &land, float depth, float runup)
{
	int idx = bot->entindex();
	if (cv_bot_ls_airmove.value <= 0.0f || !bot->IsBot() || idx < 1 || idx > MAX_CLIENTS || s_jump[idx].on)
		return false;
	GapInfo g;
	g.edge = edge;
	g.land = land;
	g.gap = (land - edge).Make2D().Length() - 24.0f;
	g.depth = depth;
	g.room = runup;
	g.narrow = true;
	return LsAirStart(bot, g, false);
}

// Worth a shot in the air: a scout there throws its bullet within about a fifth of the range either way - from up
// close it's a fair chance (4 in 10 at 300 units), past 450 it's a waste. Newer players shoot anyway; a knife always
static bool LsAirShot(CCSBot *me)
{
	CBasePlayer *pEnemy = me->GetEnemy();
	if (me->IsUsingKnife() || !pEnemy)
		return true;
	float skill = SkillOf(me);
	return skill < 0.35f || (pEnemy->pev->origin - me->pev->origin).Length() < 320.0f + 180.0f * me->LsTrait(0xa4);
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
	// (switched off since it started - the mode or the cvar: let go, none of its keys from this frame)
	if (!test && cv_bot_ls_airmove.value <= 0.0f)
	{
		j.on = false;
		s_try[idx].phase = 0;
		return;
	}
	float now = gpGlobals->time, dt = Clamp(msec * 0.001f, 0.001f, 0.1f);
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	if (!j.yawSet)
	{
		j.yaw = bot->pev->v_angle.y;
		j.yawSet = true;
	}
	CCSBot *me = static_cast<CCSBot *>(bot);
	if (!test)
	{
		// landed (or fallen past it), or it's gone on too long
		if (j.hop)
		{
			bool off = me->IsOnLadder() || bot->pev->waterlevel >= 2 || (ground && now - j.jumpAt > 0.15f && ((j.air && (!j.chain || j.hops >= j.most)) || now - j.keepAt > 0.35f || now - j.startAt > 12.0f || (me->IsAttacking() && !(j.fight && !j.air && now - j.startAt < 0.5f))));
			if (off)
			{
				if (j.rush)
				{
					CBasePlayer *pE = me->GetEnemy();
					float range = pE ? (pE->pev->origin - bot->pev->origin).Length() : -1.0f;
					s_rushLanded++;
					if (me->IsUsingKnife())
						s_rushKnife++;
					if (range >= 0.0f && range < 150.0f)
						s_rushClose++;
					if (cv_bot_ls_airmove.value > 1.0f)
						UTIL_LogPrintf("[air] %s rush down: knife %d (%s), %.0f from them (alive %d, hp %.0f)\n", STRING(bot->pev->netname), me->IsUsingKnife() ? 1 : 0, me->m_pActiveItem ? STRING(me->m_pActiveItem->pev->classname) : "-", range, pE && pE->IsAlive() ? 1 : 0, pE ? pE->pev->health : 0.0f);
				}
				s_hopped += j.hops;
				s_landAt[idx] = now;
				if (j.hops >= 2 && j.hop0At > 0.0f && (bot->pev->origin - j.hop0).Make2D().Length() < 450.0f * (now - j.hop0At))
				{
					s_hopDist += (bot->pev->origin - j.hop0).Make2D().Length();
					s_hopTime += now - j.hop0At;
				}
				j.on = false;
				return;
			}
		}
		bool fell = j.air && bot->pev->origin.z < j.land.z - 60.0f && bot->pev->velocity.z < 0.0f;
		if (!j.hop && j.air && ((ground && now - j.jumpAt > 0.15f) || fell || bot->pev->waterlevel >= 2 || me->IsOnLadder()))
		{
			Vector2D past = bot->pev->origin.Make2D() - j.edge.Make2D();
			Note(me, idx, !fell && ground && bot->pev->origin.z > j.land.z + 8.0f && DotProduct(past, j.d) > j.gap - 20.0f);
			j.on = false;
			return;
		}
		// let go on the ground: the path's gone another way, a fight, a wait, a ladder, stuck behind somebody
		if (j.hop)
			;
		else if (!j.air && ground)
		{
			if (bot->pev->velocity.Make2D().Length() > 60.0f || j.stuckAt <= 0.0f)
				j.stuckAt = now;
			bool off = (j.link && now - j.keepAt > 0.35f) || me->IsAttacking() || me->IsOnLadder() || bot->pev->waterlevel >= 2 || LsDrHolding(idx)
				|| now - j.stuckAt > 0.8f || now - j.startAt > 6.0f;
			if (j.abort && bot->pev->velocity.Make2D().Length() < 40.0f)
			{
				s_aborted++;
				off = true;
			}
			if (off)
			{
				s_dropped++;
				if (j.link)
				{
					s_fail[idx].drops++;
					s_fail[idx].dropAt = now;
				}
				j.on = false;
				return;
			}
		}
		else if (!j.air)
		{
			// (off the edge without its jump: a slip, or pushed - it's in the air all the same)
			j.air = true;
			j.jumpAt = now;
			j.from = bot->pev->origin;
			j.vFrom = bot->pev->velocity;
		}
	}
	// (a knife rush keeps the knife in hand all the way down, whatever else picks up the gun meanwhile)
	if (j.rush && !me->IsUsingKnife() && me->m_rgpPlayerItems[KNIFE_SLOT])
		me->SelectItem(STRING(me->m_rgpPlayerItems[KNIFE_SLOT]->pev->classname));
	if (LsAirFast(bot))
	{
		s_fastTime += msec * 0.001;
		s_fastCmds += 1.0;
	}
	Keys k;
	if (j.hop && ground && (!j.air || j.chain) && now - j.jumpAt > 0.1f)
	{
		float top = Q_max(1.0f, bot->pev->maxspeed), speed = bot->pev->velocity.Make2D().Length();
		j.cap = 1.18f * top;
		if (j.air)
		{
			// (down: the next jump, on the very command for the best; a frame or more late costs speed)
			j.air = false;
			// (a mouse wheel's worth of tries at it: on the frame, or one or two late)
			j.ready = now + (RANDOM_FLOAT(0, 1) < Clamp(0.8f + 0.667f * (j.skill - 0.7f), 0.5f, 1.0f) ? 0.0f : 0.01f * float(RANDOM_LONG(1, 2)) - 0.002f);
		}
		Vector2D to = j.land.Make2D() - bot->pev->origin.Make2D();
		k.forward = 1.0f;
		if (j.hops == 0 || now >= j.ready)
			TurnTo(j, YawOf(to), 360.0f, dt);
		if (now >= j.ready && (speed > (j.hops ? 0.5f : j.chain ? 0.9f : 0.5f) * top || (j.fight && now - j.startAt > 0.15f)) && !j.abort)
		{
			k.jump = true;
			k.forward = 0.0f;
			me->Jump(MUST_JUMP);
			if (!j.hops)
			{
				j.hop0 = bot->pev->origin;
				j.hop0At = now;
			}
			j.hops++;
			j.air = true;
			j.edge = bot->pev->origin - Vector(0, 0, 36.0f);
			j.jumpAt = now;
			j.sideAt = now;
			j.from = bot->pev->origin;
			j.vFrom = bot->pev->velocity;
		}
	}
	else if (ground && !j.air)
	{
		// the last word before the edge: fast enough for it? If not it stops (and the path tries again)
		float left = DotProduct(j.edge.Make2D() - bot->pev->origin.Make2D(), j.d);
		if (!j.checked && j.kind != NONE && left < 36.0f && j.backTo <= 0.0f)
		{
			j.checked = true;
			float along = DotProduct(bot->pev->velocity.Make2D(), j.d), top = Q_max(1.0f, bot->pev->maxspeed);
			float g = Q_max(50.0f, CVAR_GET_FLOAT("sv_gravity") * (bot->pev->gravity > 0.0f ? bot->pev->gravity : 1.0f));
			float up = 268.3f * (1.0f - 0.00019f * bot->pev->fuser2);
			Hands h = j.h;
			h.strafes = j.strafes0;
			float reach = Reach(h, Q_min(1.08f * top, along + 250.0f * Q_max(0.0f, left) / Q_max(60.0f, along)), top, up, g, CVAR_GET_FLOAT("sv_airaccelerate"), j.land.z - j.edge.z, nullptr);
			if (reach < 0.0f || reach + j.mark + 14.0f < j.gap - 4.0f)
				j.abort = true;
		}
		k = GroundKeys(j, bot->pev->origin, bot->pev->velocity, now, dt);
		if (k.jump)
		{
			me->Jump(MUST_JUMP);	// (so the rest of it knows it's jumping)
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
	bool freeView = ViewFree(bot);
	if (freeView && (k.forward || k.side))
	{
		// (the same push, by whichever of the keys it has from where it's really looking)
		Vector2D w = Dir(j.yaw) * k.forward + Dir(j.yaw - 90.0f) * k.side;
		float off = Norm(YawOf(w) - bot->pev->v_angle.y);
		int eighth = (int(floorf((off + 22.5f) / 45.0f)) + 8) % 8;
		static const signed char f[] = { 1, 1, 0, -1, -1, -1, 0, 1 }, r[] = { 0, -1, -1, -1, 0, 1, 1, 1 };
		k.forward = f[eighth];
		k.side = r[eighth];
	}
	*forward = k.forward * top;
	*strafe = k.side * top;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK);
	if (!j.hop || (!ground && !j.chain && !LsAirShot(me)) || (!ground && j.zombie && !me->IsUsingKnife()))
		*buttons &= ~(IN_ATTACK | IN_ATTACK2);
	// (a knife rush: the slash comes as it drops in beside them, in reach on the way down - not after it's landed and
	// stood, by when a scout's had its shot: 0 knife kills from the rushes that got there)
	if (j.rush && !ground && me->IsUsingKnife())
	{
		CBasePlayer *pFoe = me->GetEnemy();
		if (pFoe && pFoe->IsAlive() && (pFoe->pev->origin - bot->pev->origin).IsLengthLessThan(80.0f))
			*buttons |= IN_ATTACK;
	}
	if (k.forward > 0.0f) *buttons |= IN_FORWARD;
	if (k.forward < 0.0f) *buttons |= IN_BACK;
	if (k.side > 0.0f) *buttons |= IN_MOVERIGHT;
	if (k.side < 0.0f) *buttons |= IN_MOVELEFT;
	if (k.jump) *buttons |= IN_JUMP;
	if (k.duck) *buttons |= IN_DUCK;
	if (!freeView)
		bot->pev->v_angle.y = j.yaw;
}

// ls_air lanes                  : read the test lanes (ls_air_lanes.txt: name edge-x y floor-z gap dz width; jumps go +x)
// ls_air test <skill> <jumps> <label> : every bot jumps the lanes in turn (skill 0-1; -2 the deathrun jump before this), lsair.csv
// ls_air set mark|noise|fast <value>
// ls_air stop
// ls_air hop <player> <hops>    : that bot hops along its way, if it can and it pays (gm_humanbots)
void LsAirCommand()
{
	const char *what = CMD_ARGC() > 1 ? CMD_ARGV(1) : "";
	if (FStrEq(what, "lanes"))
	{
		s_lanes.clear();
		FILE *f = fopen("ls_air_lanes.txt", "r");
		Lane l;
		while (f && fscanf(f, "%23s %f %f %f %f %f %f", l.name, &l.x, &l.y, &l.z, &l.gap, &l.dz, &l.width) == 7)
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
	else if (FStrEq(what, "hop") && CMD_ARGC() >= 4)
	{
		int idx = Q_atoi(CMD_ARGV(2));
		if (idx >= 1 && idx <= MAX_CLIENTS)
		{
			s_askedHop[idx] = gpGlobals->time;
			s_askedHops[idx] = Q_atoi(CMD_ARGV(3));
		}
		return;
	}
	else if (FStrEq(what, "set") && CMD_ARGC() >= 4)
	{
		float v = Q_atof(CMD_ARGV(3));
		if (FStrEq(CMD_ARGV(2), "hop")) s_hopTest = int(v);
		else if (FStrEq(CMD_ARGV(2), "skill")) s_skillAs = v;
		else if (FStrEq(CMD_ARGV(2), "run")) s_run = v;
		else if (FStrEq(CMD_ARGV(2), "speed")) s_speed = v;
		else if (FStrEq(CMD_ARGV(2), "tired")) s_tired = v;
		else if (FStrEq(CMD_ARGV(2), "force")) s_force = int(v);
		else if (FStrEq(CMD_ARGV(2), "mark")) s_mark = v;
		else if (FStrEq(CMD_ARGV(2), "noise")) s_noise = v;
		else if (FStrEq(CMD_ARGV(2), "lean")) s_lean = v;
		else if (FStrEq(CMD_ARGV(2), "curve")) s_curve = v;
		else if (FStrEq(CMD_ARGV(2), "turn")) s_turn = v;
		else if (FStrEq(CMD_ARGV(2), "n")) s_n = int(v);
		else if (FStrEq(CMD_ARGV(2), "flick")) s_flick = v;
		else if (FStrEq(CMD_ARGV(2), "fast")) s_fast = int(v);
	}
	else if (FStrEq(what, "links"))
	{
		// (every gap link in the nav, how wide it really is)
		int by[12] = { 0 }, odd = 0;
		for (CNavArea *A : TheNavAreaList)
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				const NavConnectList *list = A->GetAdjacentList((NavDirType)dir);
				for (auto &c : *list)
				{
					CNavArea *B = c.area;
					const Extent *e = A->GetExtent(), *f = B->GetExtent();
					if (Q_max(Q_max(f->lo.x - e->hi.x, e->lo.x - f->hi.x), Q_max(f->lo.y - e->hi.y, e->lo.y - f->hi.y)) <= 10.0f)
						continue;
					Vector2D d;
					DirectionToVector2D((NavDirType)dir, &d);
					Vector p, q;
					A->GetClosestPointOnArea(B->GetCenter(), &q);
					B->GetClosestPointOnArea(&q, &p);
					A->GetClosestPointOnArea(&p, &q);
					p = Vector(q.x - d.x * 12.0f, q.y - d.y * 12.0f, 0);
					p.z = A->GetZ(&p);
					GapInfo g;
					if (!Measure(p, d, &g))
					{
						odd++;
						continue;
					}
					by[Q_min(11, int(g.gap / 25.0f))]++;
					if (LongLink(A->GetID(), B->GetID()) || g.gap >= 150.0f)
						CONSOLE_ECHO("  %s #%d -> #%d gap %.0f dz %.0f room %.0f%s depth %.0f at %.0f %.0f %.0f\n", LongLink(A->GetID(), B->GetID()) ? "LONG" : "old", A->GetID(), B->GetID(), g.gap,
							g.land.z - g.edge.z, g.room, g.narrow ? " narrow" : "", g.depth, g.edge.x, g.edge.y, g.edge.z);
				}
			}
		CONSOLE_ECHO("ls_air links by width (25s): %d %d %d %d %d %d %d %d %d %d %d %d; %d no clear gap\n", by[0], by[1], by[2], by[3], by[4], by[5], by[6], by[7], by[8], by[9], by[10], by[11], odd);
	}
	else if (FStrEq(what, "stop"))
		s_testSkill = -1.0f;
	CONSOLE_ECHO("ls_air: %d long links; started plain %d strafe %d long %d; made %d %d %d, missed %d %d %d; stopped short %d, let go %d; hop runs %d (%d in fights, %d knife rushes of %d looks, %d no floor; %d down, %d with the knife out, %d within 150), hops %d at %.0f u/s; a command a frame for %.1f s (%.0f)\n", int(s_long.size()),
		s_took[1], s_took[2], s_took[3], s_made[1], s_made[2], s_made[3], s_missed[1], s_missed[2], s_missed[3], s_aborted, s_dropped, s_hopRuns, s_fights, s_rushes, s_rushTry, s_rushNoLand, s_rushLanded, s_rushKnife, s_rushClose, s_hopped, s_hopDist / Q_max(0.1f, s_hopTime), s_fastTime, s_fastCmds);
	CONSOLE_ECHO("ls_air: zombie-mode hop looks: no chase or flight %d, not running/busy %d, no open way %d, a mate in the way %d, hopped %d\n", s_zr[0], s_zr[1], s_zr[2], s_zr[3], s_zr[4]);
	for (int b = 0; b < 3; b++)
		CONSOLE_ECHO("ls_air: %s: alive %.0f s, moving %.0f, in the air %.0f (%.0f%% of moving; on flights of ours %.0f%%), stuck %.1f (%.1f on or just after a flight)\n", b == 0 ? "under 0.4" : b == 1 ? "0.4-0.7" : "over 0.7", s_band[b][0], s_band[b][1], s_band[b][2], 100.0f * s_band[b][2] / Q_max(1.0f, s_band[b][1]), 100.0f * s_band[b][4] / Q_max(1.0f, s_band[b][1]), s_band[b][3], s_band[b][5]);
	CONSOLE_ECHO("ls_air: test %.2f, %d of %d jumps, mark %.0f noise %.1f fast %d\n", s_testSkill, s_next, s_total, s_mark, s_noise, s_fast);
}
