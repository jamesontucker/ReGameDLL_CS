// Loner-Strike surf: a player's own movement run ahead, to plan and follow surf lines for bots.
// A port of the sim's step (~/loner-strike-sim/surfsim.py, itself pm_shared's: friction, ground
// and air acceleration with the air wish speed capped at 30, gravity in two halves, the four-bump
// fly move clipping off planes), checked against real servers there. The world and solid brush
// entities come from the engine's own hull traces; trigger_teleport, trigger_push and deadly
// trigger_hurt from the map's entities, as the game's touch functions treat them.
//
// ls_surfcheck <x> <y> <z> <yaw> [walk frames]: a fixed run from there (stand, walk off at yaw,
// then ride whatever ramp it lands on along its level line, or let go in the air), printing
// where it is every second - the same run the sim does, to check the two agree.

#include "precompiled.h"
#include <vector>
#include <cstdarg>
#include <cmath>
#include <map>
#include <algorithm>
// (steady_clock on Windows only: on Linux it needs a newer libstdc++ than the server build allows)
#ifdef _WIN32
#include <chrono>
#else
#include <sys/time.h>
#endif

// (triggers.cpp keeps this to itself)
#ifndef SF_TELEPORT_KEEP_VELOCITY
#define SF_TELEPORT_KEEP_VELOCITY 512
#endif

namespace LsSurf
{

const float DT = 0.01f;				// a frame (the sim's 100 a second)
const float SURF_STOP_EPSILON = 0.1f;	// (pm_shared.h has STOP_EPSILON as a macro)

struct Trigger
{
	Vector lo, hi;
	int kind;						// 0 teleport, 1 push, 2 deadly hurt
	Vector to;						// teleport: where to (the destination's origin)
	bool keep;						// teleport: keeps velocity
	Vector push;					// push: speed * direction
	bool once;						// push: once (adds to velocity) or a base velocity while inside
};

static std::vector<Trigger> s_triggers;

// Exact angles: the bot code's BotCOS/BotSIN are a table in 1.4 degree steps and the engine's
// UTIL_VecToYaw rounds to whole degrees - a surf line needs better than either
static float Cos(float deg) { return float(cos(deg * (M_PI / 180.0))); }
static float Sin(float deg) { return float(sin(deg * (M_PI / 180.0))); }
static float Yaw(float x, float y) { return float(atan2(y, x) * (180.0 / M_PI)); }

// A trigger's own box (absmin/absmax are padded by a unit all round; the engine touches by the
// brush itself)
static void Box(CBaseEntity *pEnt, Trigger *t)
{
	t->lo = pEnt->pev->origin + pEnt->pev->mins;
	t->hi = pEnt->pev->origin + pEnt->pev->maxs;
}

struct Consts
{
	float gravity, accel, airaccel, friction, stopspeed, maxvel, maxspeed, edgefriction;
};

static Consts ReadConsts()
{
	Consts c;
	c.gravity = CVAR_GET_FLOAT("sv_gravity");
	c.accel = CVAR_GET_FLOAT("sv_accelerate");
	c.airaccel = CVAR_GET_FLOAT("sv_airaccelerate");
	c.friction = CVAR_GET_FLOAT("sv_friction");
	c.stopspeed = CVAR_GET_FLOAT("sv_stopspeed");
	c.maxvel = CVAR_GET_FLOAT("sv_maxvelocity");
	c.edgefriction = CVAR_GET_FLOAT("sv_edgefriction");
	// (a knife's top speed, under the server's cap)
	c.maxspeed = Q_min(250.0f, CVAR_GET_FLOAT("sv_maxspeed"));
	return c;
}

// The map's teleports, pushes and deadly hurts (turned-off ones left out)
static void LoadTriggers()
{
	s_triggers.clear();
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_teleport")) != nullptr)
	{
		if (pEnt->pev->solid != SOLID_TRIGGER || FStringNull(pEnt->pev->target))
			continue;
		edict_t *pDest = FIND_ENTITY_BY_TARGETNAME(nullptr, STRING(pEnt->pev->target));
		if (FNullEnt(pDest))
			continue;
		Trigger t;
		Box(pEnt, &t); t.kind = 0;
		t.to = VARS(pDest)->origin;
#ifdef REGAMEDLL_ADD
		t.keep = (pEnt->pev->spawnflags & SF_TELEPORT_KEEP_VELOCITY) != 0;
#else
		t.keep = false;
#endif
		t.once = false;
		s_triggers.push_back(t);
	}
	pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_push")) != nullptr)
	{
		if (pEnt->pev->solid != SOLID_TRIGGER)
			continue;
		Trigger t;
		Box(pEnt, &t); t.kind = 1;
		t.push = pEnt->pev->speed * pEnt->pev->movedir;
		t.once = (pEnt->pev->spawnflags & SF_TRIGGER_PUSH_ONCE) != 0;
		t.keep = false;
		s_triggers.push_back(t);
	}
	pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
	{
		if (pEnt->pev->solid != SOLID_TRIGGER || pEnt->pev->dmg < 50.0f)
			continue;
		Trigger t;
		Box(pEnt, &t); t.kind = 2;
		t.keep = t.once = false;
		s_triggers.push_back(t);
	}
}

struct Player
{
	Vector o, v, base;
	bool onground = false, dead = false;
	int teleported = -1;			// the trigger it was just teleported by, this frame
	Vector touched[4];
	int numTouched = 0;
	Consts c;
	float dt = DT;					// a step: the sim's 1/100 s, or a bot command's 1/30

	static void Trace(const Vector &a, const Vector &b, TraceResult *tr)
	{
		UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, tr);
	}

	static Vector Clip(const Vector &v, const Vector &n)
	{
		float back = DotProduct(v, n);
		Vector out = v - n * back;
		for (int i = 0; i < 3; i++)
		{
			if (out[i] > -SURF_STOP_EPSILON && out[i] < SURF_STOP_EPSILON)
				out[i] = 0.0f;
		}
		return out;
	}

	void Categorize()
	{
		if (v.z > 180.0f)
		{
			onground = false;
			return;
		}
		TraceResult tr;
		Trace(o, o - Vector(0, 0, 2), &tr);
		onground = tr.flFraction < 1.0f && tr.vecPlaneNormal.z >= 0.7f;
		if (onground && !tr.fStartSolid && !tr.fAllSolid)
			o = tr.vecEndPos;
	}

	void FlyMove()
	{
		Vector planes[5];
		int numPlanes = 0;
		Vector primal = v, orig = v;
		float left = dt, allFrac = 0.0f;
		for (int bump = 0; bump < 4; bump++)
		{
			if (v.x == 0.0f && v.y == 0.0f && v.z == 0.0f)
				break;
			TraceResult tr;
			Trace(o, o + v * left, &tr);
			allFrac += tr.flFraction;
			if (tr.fAllSolid)
			{
				v = g_vecZero;
				return;
			}
			if (tr.flFraction > 0.0f)
			{
				o = tr.vecEndPos;
				orig = v;
				numPlanes = 0;
			}
			if (tr.flFraction == 1.0f)
				break;
			if (numTouched < 4)
				touched[numTouched++] = tr.vecPlaneNormal;
			left -= left * tr.flFraction;
			if (numPlanes >= 5)
			{
				v = g_vecZero;
				break;
			}
			planes[numPlanes++] = tr.vecPlaneNormal;
			if (numPlanes == 1 && !onground)
			{
				v = Clip(orig, planes[0]);
				orig = v;
			}
			else
			{
				int i;
				for (i = 0; i < numPlanes; i++)
				{
					v = Clip(orig, planes[i]);
					int j;
					for (j = 0; j < numPlanes; j++)
					{
						if (j != i && DotProduct(v, planes[j]) < 0.0f)
							break;
					}
					if (j == numPlanes)
						break;
				}
				if (i == numPlanes)
				{
					if (numPlanes != 2)
					{
						v = g_vecZero;
						break;
					}
					Vector dir = CrossProduct(planes[0], planes[1]);
					v = dir * DotProduct(dir, v);
				}
				if (DotProduct(v, primal) <= 0.0f)
				{
					v = g_vecZero;
					break;
				}
			}
		}
		if (allFrac == 0.0f)
			v = g_vecZero;
	}

	void Accelerate(const Vector &wishdir, float wishspeed, float accel, bool air)
	{
		float wsp = air ? Q_min(wishspeed, 30.0f) : wishspeed;
		float add = wsp - DotProduct(v, wishdir);
		if (add <= 0.0f)
			return;
		float a = Q_min(accel * wishspeed * dt, add);
		v = v + wishdir * a;
	}

	bool InBox(const Trigger &t) const
	{
		return o.x + 16.0f > t.lo.x && o.x - 16.0f < t.hi.x && o.y + 16.0f > t.lo.y && o.y - 16.0f < t.hi.y
			&& o.z + 36.0f > t.lo.z && o.z - 36.0f < t.hi.z;
	}

	void Triggers()
	{
		teleported = -1;
		for (const Trigger &t : s_triggers)
		{
			if (t.kind == 2 && InBox(t))
			{
				dead = true;
				return;
			}
		}
		for (size_t k = 0; k < s_triggers.size(); k++)
		{
			const Trigger &t = s_triggers[k];
			if (t.kind == 0 && InBox(t))
			{
				o = t.to + Vector(0, 0, 36.0f + 1.0f);
				if (!t.keep)
					v = g_vecZero;
				onground = false;
				teleported = int(k);
				return;
			}
		}
		const Trigger *push = nullptr;
		for (const Trigger &t : s_triggers)
		{
			if (t.kind == 1 && InBox(t))
			{
				if (t.once)
					v = v + t.push;
				else
					push = &t;
				break;
			}
		}
		// (left the push: its momentum kept, as the engine does)
		if (!push && (base.x != 0.0f || base.y != 0.0f || base.z != 0.0f))
			v = v + base * (1.0f + dt * 0.5f);
		base = push ? push->push : g_vecZero;
	}

	// One frame with this command (yaw in degrees, forward and side move)
	void Step(float yaw, float fmove, float smove)
	{
		numTouched = 0;
		Categorize();
		v.z -= c.gravity * 0.5f * dt;
		if (onground)
		{
			v.z = 0.0f;
			float sp = v.Length2D();
			if (sp > 0.1f)
			{
				// (at an edge - nothing under a step ahead - friction's doubled: sv_edgefriction,
				// pm_shared's PM_Friction)
				float friction = c.friction;
				Vector ahead(o.x + v.x / sp * 16.0f, o.y + v.y / sp * 16.0f, o.z - 36.0f);
				TraceResult tr;
				Trace(ahead, ahead - Vector(0, 0, 34.0f), &tr);
				if (tr.flFraction == 1.0f)
					friction *= c.edgefriction;
				float drop = Q_max(sp, c.stopspeed) * friction * dt;
				float ns = Q_max(0.0f, sp - drop) / sp;
				v.x *= ns;
				v.y *= ns;
			}
		}
		for (int i = 0; i < 3; i++)
			v[i] = Q_max(-c.maxvel, Q_min(c.maxvel, v[i]));
		float cy = Cos(yaw), sy = Sin(yaw);
		Vector wv(cy * fmove + sy * smove, sy * fmove - cy * smove, 0.0f);
		float ws = wv.Length2D();
		Vector wd = ws > 0.0f ? wv * (1.0f / ws) : g_vecZero;
		ws = Q_min(ws, c.maxspeed);
		Accelerate(wd, ws, onground ? c.accel : c.airaccel, !onground);
		v = v + base;
		FlyMove();
		v = v - base;
		Categorize();
		if (!onground)
			v.z -= c.gravity * 0.5f * dt;
		else
			v.z = 0.0f;
		Triggers();
	}

	// The ramp it's touching (0.05 < normal z < 0.7): this frame's contacts, or a probe
	bool Ramp(Vector *n) const
	{
		for (int i = 0; i < numTouched; i++)
		{
			if (touched[i].z > 0.05f && touched[i].z < 0.7f)
			{
				*n = touched[i];
				return true;
			}
		}
		static const Vector probes[5] = { Vector(0, 0, -1), Vector(1, 0, -0.5f), Vector(-1, 0, -0.5f), Vector(0, 1, -0.5f), Vector(0, -1, -0.5f) };
		for (int k = 0; k < 5; k++)
		{
			TraceResult tr;
			Trace(o, o + probes[k] * 20.0f, &tr);
			if (tr.flFraction < 1.0f && tr.vecPlaneNormal.z > 0.05f && tr.vecPlaneNormal.z < 0.7f)
			{
				*n = tr.vecPlaneNormal;
				return true;
			}
		}
		return false;
	}
};

// The strafe that pushes into a ramp, facing yaw: +400 or -400
static float IntoSide(float yaw, const Vector &n)
{
	float rx = Sin(yaw), ry = -Cos(yaw);
	return (rx * -n.x + ry * -n.y > 0.0f) ? 400.0f : -400.0f;
}

static float VelYaw(const Player &p, float fallback)
{
	return p.v.Length2D() > 1.0f ? Yaw(p.v.x, p.v.y) : fallback;
}

// A move (the sim's act): on a ramp, ride it facing along its level line (the way it's going)
// turned 'angle' degrees down the face (dive) or up it, strafing into it; in the air, turn
// 'angle' degrees a decision (strafing into the turn) or, 'free', let go
enum MoveKind { RIDE, TURN, FREE };
static void Act(const Player &p, bool onRamp, const Vector &n, MoveKind kind, float angle, float lastYaw, float *yaw, float *fmove, float *smove)
{
	float vy = VelYaw(p, lastYaw);
	*fmove = 0.0f;
	if (onRamp)
	{
		float hl = Q_sqrt(n.x * n.x + n.y * n.y);
		float nx = n.x / hl, ny = n.y / hl;
		float rx = -ny, ry = nx;
		if (p.v.x * rx + p.v.y * ry < 0.0f)
		{
			rx = -rx;
			ry = -ry;
		}
		float ly = Yaw(rx, ry);
		float oy = Yaw(nx, ny);
		float d = NormalizeAngle(oy - ly);
		*yaw = ly + (d >= 0.0f ? 1.0f : -1.0f) * angle;
		*smove = IntoSide(*yaw, n);
		return;
	}
	if (kind == FREE || p.v.Length2D() < 50.0f)
	{
		*yaw = vy;
		*smove = 0.0f;
		return;
	}
	float lead = angle == 0.0f ? 0.0f : (angle > 0.0f ? Q_min(3.0f, angle) : -Q_min(3.0f, -angle));
	*yaw = vy + lead;
	*smove = angle == 0.0f ? 0.0f : (angle > 0.0f ? -400.0f : 400.0f);
}

static void Say(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	SERVER_PRINT(buf);
}

} // namespace LsSurf

void LsSurfCheck_f()
{
	using namespace LsSurf;
	if (CMD_ARGC() < 5)
	{
		Say("ls_surfcheck <x> <y> <z> <yaw> [walk frames]\n");
		return;
	}
	LoadTriggers();
	Player p;
	p.c = ReadConsts();
	p.o = Vector(Q_atof(CMD_ARGV(1)), Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)));
	p.v = p.base = g_vecZero;
	float yaw = Q_atof(CMD_ARGV(4));
	int walk = CMD_ARGC() > 5 ? Q_atoi(CMD_ARGV(5)) : 400;
	// (a bad number would hang the angle tables' wrap-around loop; a huge walk, the server)
	if (!std::isfinite(yaw) || !std::isfinite(p.o.x) || !std::isfinite(p.o.y) || !std::isfinite(p.o.z))
	{
		Say("ls_surfcheck: numbers only\n");
		return;
	}
	yaw = fmodf(yaw, 360.0f);
	walk = Q_max(0, Q_min(walk, 2000));
	Say("ls_surfcheck: %d triggers; gravity %g accel %g airaccel %g friction %g stopspeed %g maxvel %g\n",
		int(s_triggers.size()), p.c.gravity, p.c.accel, p.c.airaccel, p.c.friction, p.c.stopspeed, p.c.maxvel);
	for (int i = 0; i < 50; i++)
		p.Step(yaw, 0, 0);
	int f = 0;
	for (; f < walk && (p.onground || f == 0); f++)
		p.Step(yaw, 250.0f, 0.0f);
	Say("  walked %d frames: (%.1f %.1f %.1f)\n", f, p.o.x, p.o.y, p.o.z);
	float last = yaw;
	for (int k = 1; k <= 500; k++)
	{
		Vector n;
		bool ramp = p.Ramp(&n);
		float y, fm, sm;
		Act(p, ramp, n, ramp ? RIDE : FREE, 0.0f, last, &y, &fm, &sm);
		last = y;
		p.Step(y, fm, sm);
		if (k % 100 == 0 || p.teleported >= 0 || p.dead)
			Say("  %.2f s: (%.1f %.1f %.1f) v (%.1f %.1f %.1f) ground %d%s%s\n", k * DT, p.o.x, p.o.y, p.o.z, p.v.x, p.v.y, p.v.z,
				int(p.onground), p.teleported >= 0 ? " TELEPORTED" : "", p.dead ? " DEAD" : "");
		if (p.teleported >= 0 || p.dead)
			break;
	}
}

// ---- surf lines for bots ------------------------------------------------------------------
//
// bot_ls_surf 1 (Surf mode's cfg): the brain steers surf bots (gm_botsurf stands aside).
// bot_ls_surf 2: and says how the exploring's going every 10 s.
//
// The map is explored a little each frame (Go-Explore, as the sim found works): an archive of
// the best state reached in every 128-unit place (by height too: stacked stages apart), from each
// spawn area and every teleport's destination; again and again a place seldom tried is gone back
// to and short random lines flown on from there, moves held a few tenths of a second. A line
// counts only if copies of it a few units off, a little slower or faster, with some noise in the
// aim, all live through it too (lines that only work flown exactly don't survive a real bot).
// Each new place keeps the line that got there. Over open air a line flies on but nothing's kept.
//
// A bot in the air or on a ramp picks a place further on from the ones near it (somewhere new, or
// nearest an enemy), follows the line there (the move of the stretch of it it's on), and when it's
// drifted off by more than a stride, plans a short hop back onto it from where it really is. No
// line: it rides like gm_botsurf (along a ramp diving a little; in the air along its velocity).
// On a platform a couple of seconds: walks off toward the nearest ramp below. While it has an
// enemy it keeps its own aim (it can shoot): the move is turned to match.

cvar_t cv_bot_ls_surf = { "bot_ls_surf", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_surf_land = { "bot_ls_surf_land", "0", FCVAR_SERVER, 0.0f, nullptr };	// landing-aware air control: off (1 to try it - side by side on surf_ski_2 it halved the long runs: judged only at touchdown, it beats the line's own robust air moves)
// bot_ls_surf_build 1 (making the lines a map ships with, on a test server): explores four times as long with a bigger share of
// each frame, then saves maps/<map>.lss whatever's there (a normal server never saves over one)
cvar_t cv_bot_ls_surf_build = { "bot_ls_surf_build", "0", FCVAR_SERVER, 0.0f, nullptr };

static double NowMs()
{
#ifdef _WIN32
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
#else
	timeval tv;
	gettimeofday(&tv, nullptr);
	return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0;
#endif
}

namespace LsSurf
{

const int CHUNK = 3;					// commands a move is held at the least
const float CELL = 128.0f;
const int ROBUST = 3;					// noisy copies every line must keep alive
const float NOISE = 1.0f;				// their aim noise, degrees a command
const int MAX_NODES = 30000;
const int MAX_ITERS = 4000;
const float HEIGHT_W = 1.5f, SPEED_W = 0.5f;
const float LEAD = 2.0f;				// a target's lines go on at least this long (seconds)
const float SLOW = 100.0f;			// slower than this on a ramp: let it run first
const float LOST = 160.0f;			// further off its line than this: a new line

static float s_cmdDt = 0.04f;			// a bot command's time, as measured (25-30 a second)

// the moves: 0-9 ride a ramp at an angle down (+) or up (-) its face, 10-16 turn in the air, 17 let go
static const float RIDE_ANG[10] = { -20.0f, -10.0f, -5.0f, 0.0f, 4.0f, 8.0f, 12.0f, 18.0f, 25.0f, 35.0f };
static const float TURN_ANG[7] = { -12.0f, -6.0f, -3.0f, 0.0f, 3.0f, 6.0f, 12.0f };
const int MOVE_FREE = 17;

static void ApplyMove(const Player &p, int m, float lastYaw, float *yaw, float *fm, float *sm)
{
	Vector n;
	bool ramp = p.Ramp(&n);
	MoveKind kind = m < 10 ? RIDE : m < 17 ? TURN : FREE;
	float ang = m < 10 ? RIDE_ANG[m] : m < 17 ? TURN_ANG[m - 10] : 0.0f;
	Act(p, ramp, n, kind, ang, lastYaw, yaw, fm, sm);
}

// One move, held a chunk; false if it died or was teleported on the way
static bool StepChunk(Player &p, int m, float *lastYaw, float noise)
{
	for (int f = 0; f < CHUNK; f++)
	{
		float y, fm, sm;
		ApplyMove(p, m, *lastYaw, &y, &fm, &sm);
		*lastYaw = y;
		p.Step(noise > 0.0f ? y + RANDOM_FLOAT(-noise, noise) : y, fm, sm);
		if (p.dead || p.teleported >= 0)
			return false;
	}
	return true;
}

struct Node
{
	int parent;				// the place it was flown from (-1: a start)
	int firstAct, numActs;	// its moves from there, in s_acts
	float t;				// seconds from its start
	float reach;			// the latest time any line on from here gets to (how far it leads)
	Player st;				// where it was, how fast
	bool landed;			// came to rest there (a place to stop)
	int root;				// the start it was flown from
};

struct Cell
{
	int node;
	int visits;
};

static std::vector<Node> s_nodes;
static std::vector<unsigned char> s_acts;
// where each move started from (position, velocity): a path is these, copied
struct Sample
{
	Vector o, v;
	unsigned char move;
};
static std::vector<Sample> s_samples;
static std::vector<std::vector<int>> s_children;
static std::map<long long, Cell> s_cells;
static std::vector<Vector> s_roots;			// start points: spawn areas, teleport destinations
static int s_rootsDone = 0;
// (where bots really were when no line was near: the explorer starts from there too)
static std::vector<Player> s_seeds;
static int s_seedsTaken = 0;
static std::vector<int> s_forced;			// seed nodes to explore from first (not left to the weighted pick)
static std::map<long long, bool> s_seeded;	// cells already seeded (once each)
static int s_iters = 0;
static float s_floorZ = -4096.0f;
static char s_map[64] = "";
static Consts s_consts;
static float s_constsAt = 0.0f;
static int s_replansLeft = 0, s_buildsLeft = 0, s_picksLeft = 0;
static bool s_fromFile = false;			// the lines came from maps/<map>.lss
static bool s_saved = false;			// (this map's lines written once)
static double s_driveMs = 0.0;			// spent steering bots this frame (taken off the exploring)
// (how line picking goes, for bot_ls_surf 2: since the last report)
static int s_nPick = 0, s_nNoNear = 0, s_nNoTarget = 0, s_nBuilt = 0, s_nEnded = 0, s_nLost = 0, s_nReplan = 0, s_nLand = 0;

// ---- a bot's surfing


struct SurfBot
{
	std::vector<Sample> path;		// a chunk apart
	int idx = 0;
	std::vector<unsigned char> plan;	// a hop back onto the line: moves a chunk each
	int planStep = 0;
	float lastYaw = 0.0f;
	float nextPick = 0.0f, nextReplan = 0.0f, nextLand = 0.0f;
	bool landPlan = false;		// the plan is air control for a landing: dropped on touching down
	float groundSince = 0.0f, exitYaw = 0.0f, exitUntil = 0.0f, exitNext = 0.0f;
	float walkUntil = 0.0f;		// no way off this platform found: the game's own bot walks it meanwhile
	Vector lastPos;
	bool driven = false;		// steered last command (let go: the leftover move is cleared)
	// (bot_ls_surf 3: what it did, said twice a second)
	float sayAt = 0.0f, off = 0.0f;
	int move = -1;
	char why = '-';
	char pick = '-';		// its last line pick: n none near, t nothing ahead, b built, e ended, l lost
	// (which way along a ramp it rides with no line, worked out a few times a second)
	float senseAt = -1.0f;
	Vector senseN, senseDir;
};
static SurfBot s_bots[33];

static long long Key(const Vector &o)
{
	long long x = (long long)floorf(o.x / CELL + 0.5f), y = (long long)floorf(o.y / CELL + 0.5f), z = (long long)floorf(o.z / 256.0f);
	return ((x + 1000) * 2000 + (y + 1000)) * 100 + (z + 50);
}

static float Energy(const Player &p)
{
	return HEIGHT_W * (p.o.z - s_floorZ) + SPEED_W * p.v.Length2D();
}

// Something solid under it short of the floor (not over open air, falling to it)
static bool Under(const Player &p)
{
	if (p.o.z <= s_floorZ + 20.0f)
		return false;
	TraceResult tr;
	Player::Trace(p.o, Vector(p.o.x, p.o.y, s_floorZ + 20.0f), &tr);
	return tr.flFraction < 1.0f && !tr.fStartSolid;
}

// A player as the explorer flies it: the map's physics at a bot's command rate
static Player NewPlayer()
{
	Player p;
	p.c = s_consts;
	p.dt = s_cmdDt;
	p.v = p.base = g_vecZero;
	return p;
}

// The best way off a platform onto a ramp below (gm_botsurf's walk-off): 16 ways out, as far as 600
// units, looking down past the edge for a ramp - the nearest that goes on that way a while
static bool FindExit(const Vector &o, float *yaw)
{
	float best = 99999.0f;
	bool found = false;
	// (no ramp that goes on with room: the nearest ramp below at all, as before - a landing at the bottom of
	// surf_ski_2's ski has only a narrow one, and a bot with no way off stood there for the round)
	float nearest = 99999.0f;
	float nearYaw = 0.0f;
	TraceResult tr;
	for (int i = 0; i < 16; i++)
	{
		float a = i * 22.5f;
		Vector dir(Cos(a), Sin(a), 0.0f);
		for (int step = 1; step <= 12; step++)
		{
			float d = step * 50.0f;
			Vector to = o + dir * d;
			Player::Trace(o, to, &tr);
			if (tr.flFraction < 1.0f)
				break;
			Player::Trace(to, to - Vector(0, 0, 2000.0f), &tr);
			if (tr.flFraction >= 1.0f)
				break;
			if (tr.vecPlaneNormal.z >= 0.7f && tr.flFraction * 2000.0f < 40.0f)
				continue;
			if (tr.vecPlaneNormal.z > 0.05f && tr.vecPlaneNormal.z < 0.7f)
			{
				if (d < nearest)
				{
					nearest = d;
					nearYaw = a;
				}
				// (a ramp that goes on that way: a landing well on it, not at its edge - the nearest ramp
				// at a slant off surf_ski_2's start walkway was its side, and bots slid off it)
				int on = 0;
				for (int k = 1; k <= 6; k++)
				{
					Vector further = to + dir * (k * 50.0f);
					TraceResult t2;
					Player::Trace(further, further - Vector(0, 0, 2000.0f), &t2);
					if (t2.flFraction >= 1.0f || t2.fStartSolid || t2.vecPlaneNormal.z <= 0.05f || t2.vecPlaneNormal.z >= 0.7f)
						break;
					on++;
				}
				// (and room either side of where it lands: dropped at a ramp's side edge, it slides off)
				int sides = 0;
				for (int side = -1; side <= 1; side += 2)
				{
					Vector beside = to + Vector(-dir.y, dir.x, 0.0f) * (side * 64.0f) + dir * 50.0f;
					TraceResult t3;
					Player::Trace(beside, beside - Vector(0, 0, 2000.0f), &t3);
					if (t3.flFraction < 1.0f && !t3.fStartSolid && t3.vecPlaneNormal.z > 0.05f && t3.vecPlaneNormal.z < 0.7f)
						sides++;
				}
				float score = d - 40.0f * on - 60.0f * sides;
				if (on >= 2 && sides >= 1 && score < best)
				{
					best = score;
					found = true;
					*yaw = a;
				}
			}
			break;
		}
	}
	if (!found && nearest < 99999.0f)
	{
		*yaw = nearYaw;
		return true;
	}
	return found;
}

// A start (apart from the others by at least minDist: spawns closer - each walks off its own way)
static void AddRoot(const Vector &at, float minDist = 384.0f)
{
	for (const Vector &r : s_roots)
	{
		if ((r - at).Length() < minDist)
			return;
	}
	if (s_roots.size() < 32)
		s_roots.push_back(at);
}

// A start: settle there; on a platform, walk off the way FindExit says. The state once moving
// in the air or on a ramp (a teleport on the way: its destination's another start)
static bool RootState(Vector at, Player *out)
{
	Player p = NewPlayer();
	p.o = at;
	for (int i = 0; i < 15 && !p.dead && p.teleported < 0; i++)
		p.Step(0.0f, 0.0f, 0.0f);
	if (p.dead)
		return false;
	if (p.teleported >= 0)
	{
		AddRoot(p.o);
		return false;
	}
	if (!p.onground)
	{
		*out = p;
		return true;
	}
	float yaw;
	if (!FindExit(p.o, &yaw))
		return false;
	for (int i = 0; i < 300 && p.onground; i++)
		p.Step(yaw, 250.0f, 0.0f);
	if (p.teleported >= 0 && !p.dead)
		AddRoot(p.o);
	if (p.onground || p.dead || p.teleported >= 0)
		return false;
	*out = p;
	return true;
}

static int AddNode(int parent, int firstAct, int numActs, float t, const Player &st, bool landed)
{
	Node n;
	n.parent = parent; n.firstAct = firstAct; n.numActs = numActs; n.t = t; n.reach = t; n.st = st; n.landed = landed;
	n.root = parent >= 0 ? s_nodes[parent].root : (int)s_nodes.size();
	s_nodes.push_back(n);
	s_children.push_back(std::vector<int>());
	int id = int(s_nodes.size()) - 1;
	if (parent >= 0)
		s_children[parent].push_back(id);
	// (every place it came by now leads at least this far)
	for (int p = parent; p >= 0 && s_nodes[p].reach < t; p = s_nodes[p].parent)
		s_nodes[p].reach = t;
	return id;
}

// a rollout under way (exploring stops and goes on mid-rollout, to keep to its time)
static struct Rollout
{
	bool active;
	int from, rolloutsLeft;
	Player q, twins[ROBUST];
	float qYaw, tw[ROBUST], t;
	int firstAct, numActs, m, hold, chunk;
} s_roll;

static bool LoadLines();

static void Reset()
{
	s_nodes.clear(); s_acts.clear(); s_samples.clear(); s_children.clear(); s_cells.clear(); s_roots.clear();
	s_rootsDone = 0; s_iters = 0;
	s_seeds.clear(); s_seedsTaken = 0; s_forced.clear(); s_seeded.clear();
	s_roll.active = false; s_roll.rolloutsLeft = 0;
	for (int i = 0; i < 33; i++)
		s_bots[i] = SurfBot();
	Q_strncpy(s_map, STRING(gpGlobals->mapname), sizeof(s_map) - 1);
	s_map[sizeof(s_map) - 1] = '\0';
	LoadTriggers();
	s_consts = ReadConsts();
	s_constsAt = gpGlobals->time;
	// the map's extent (the world entity's own bounds are always zero): every brush entity and spawn
	Vector wlo(1e9f, 1e9f, 1e9f), whi(-1e9f, -1e9f, -1e9f);
	float lowestSpawn = 1e9f;
	for (int i = 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEdict = INDEXENT(i);
		if (!pEdict || pEdict->free || FStringNull(pEdict->v.model) || STRING(pEdict->v.model)[0] != '*')
			continue;
		for (int k = 0; k < 3; k++)
		{
			wlo[k] = Q_min(wlo[k], pEdict->v.absmin[k]);
			whi[k] = Q_max(whi[k], pEdict->v.absmax[k]);
		}
	}
	const char *spawnNames[2] = { "info_player_start", "info_player_deathmatch" };
	for (int k = 0; k < 2; k++)
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, spawnNames[k])) != nullptr)
		{
			lowestSpawn = Q_min(lowestSpawn, pEnt->pev->origin.z);
			for (int j = 0; j < 3; j++)
			{
				wlo[j] = Q_min(wlo[j], pEnt->pev->origin[j]);
				whi[j] = Q_max(whi[j], pEnt->pev->origin[j]);
			}
		}
	}
	if (wlo.x > whi.x)
	{
		wlo = Vector(-4096, -4096, -4096);
		whi = Vector(4096, 4096, 4096);
	}
	float area = Q_max(1.0f, (whi.x - wlo.x) * (whi.y - wlo.y));
	// the floor: a teleport or deadly hurt under most of the map, below the spawns (the jail, a
	// kill floor); else the bottom of the map
	s_floorZ = wlo.z - 64.0f;
	for (const Trigger &t : s_triggers)
	{
		if (t.kind != 1 && t.hi.z < lowestSpawn && (t.hi.x - t.lo.x) * (t.hi.y - t.lo.y) > 0.25f * area)
			s_floorZ = Q_max(s_floorZ, t.hi.z);
	}
	// starts: every spawn area, every teleport's destination above the floor
	for (int k = 0; k < 2; k++)
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, spawnNames[k])) != nullptr)
			AddRoot(pEnt->pev->origin, 160.0f);
	}
	for (const Trigger &t : s_triggers)
	{
		if (t.kind == 0 && t.to.z > s_floorZ + 64.0f)
			AddRoot(t.to + Vector(0, 0, 37.0f));
	}
	// the lines this map ships with (or saved here before), when they're for it and these physics
	s_fromFile = LoadLines();
	s_saved = s_fromFile && cv_bot_ls_surf_build.value <= 0.0f;
}

static Cell *PickCell()
{
	// a start first, by the square root of how many places its lines hold (by place counts alone, a start whose
	// lines spread over much of the map took nearly every try: on surf_ski_2 a teleport's destination high on the
	// map took 96%, and the spawns' lines - every round's start - never got past the ski; each start alike, one
	// stuck bouncing in a corner of surf_water-run took them); then a place of its lines, seldom tried and high or
	// fast ones first
	// (a place it came to rest: nothing to fly on from there - a rollout would just stand)
	auto weight = [](const Cell &c) { const Node &n = s_nodes[c.node]; return n.landed ? 0.0f : (1.0f / Q_sqrt(1.0f + c.visits)) * (1.0f + Q_max(0.0f, Energy(n.st)) / 3000.0f); };
	std::map<int, float> rootTotal;
	std::map<int, int> rootPlaces;
	for (auto &kv : s_cells)
	{
		float w = weight(kv.second);
		if (w > 0.0f)
		{
			int r = s_nodes[kv.second.node].root;
			rootTotal[r] += w;
			rootPlaces[r]++;
		}
	}
	if (rootTotal.empty())
		return nullptr;
	float sum = 0.0f;
	for (auto &kv : rootPlaces)
		sum += Q_sqrt((float)kv.second);
	float at = RANDOM_FLOAT(0.0f, sum);
	auto rt = rootTotal.begin();
	for (auto &kv : rootPlaces)
	{
		at -= Q_sqrt((float)kv.second);
		if (at <= 0.0f)
		{
			rt = rootTotal.find(kv.first);
			break;
		}
	}
	int root = rt->first;
	float pick = RANDOM_FLOAT(0.0f, rt->second);
	Cell *c = nullptr;
	for (auto &kv : s_cells)
	{
		if (s_nodes[kv.second.node].root != root)
			continue;
		float w = weight(kv.second);
		if (w <= 0.0f)
			continue;
		pick -= w;
		c = &kv.second;
		if (pick <= 0.0f)
			break;
	}
	return c;
}

static void StartRollout()
{
	Rollout &r = s_roll;
	r.q = s_nodes[r.from].st;
	r.q.dt = s_cmdDt;
	r.qYaw = 0.0f;
	for (int k = 0; k < ROBUST; k++)
	{
		r.twins[k] = r.q;
		r.tw[k] = 0.0f;
		// (a little slower or faster - the gun in hand sets the top speed - and the command rate a
		// touch off)
		r.twins[k].c.maxspeed = Q_min(RANDOM_FLOAT(200.0f, 260.0f), CVAR_GET_FLOAT("sv_maxspeed"));

		// (a few units off - not inside the ramp it's pressed against: a copy stuck in it would
		// never die and pass anything)
		Vector at = r.q.o + Vector(RANDOM_FLOAT(-3.0f, 3.0f), RANDOM_FLOAT(-3.0f, 3.0f), 0.0f);
		TraceResult tr;
		Player::Trace(at, at, &tr);
		if (!tr.fStartSolid && !tr.fAllSolid)
			r.twins[k].o = at;
	}
	r.t = s_nodes[r.from].t;
	r.firstAct = (int)s_acts.size();
	r.numActs = 0;
	r.m = -1;
	r.hold = 0;
	r.chunk = 0;
	r.active = true;
}

// One chunk of the rollout under way; false when it's over
static bool RolloutChunk()
{
	Rollout &r = s_roll;
	Vector n;
	bool ramp = r.q.Ramp(&n);
	if (r.hold <= 0 || r.m < 0 || (r.m < 10) != ramp)
	{
		r.m = ramp ? RANDOM_LONG(0, 9) : RANDOM_LONG(10, MOVE_FREE);
		r.hold = RANDOM_LONG(3, 8);
	}
	r.hold--;
	Sample smp;
	smp.o = r.q.o; smp.v = r.q.v; smp.move = (unsigned char)r.m;
	s_samples.push_back(smp);
	s_acts.push_back((unsigned char)r.m);
	r.numActs++;
	r.t += CHUNK * r.q.dt;
	if (!StepChunk(r.q, r.m, &r.qYaw, 0.0f))
	{
		// a teleport somewhere that isn't the floor: a new start there
		if (r.q.teleported >= 0 && !r.q.dead && r.q.o.z > s_floorZ + 64.0f)
			AddRoot(r.q.o);
		return false;
	}
	for (int k = 0; k < ROBUST; k++)
	{
		// (a real bot's command time wanders about the average: a little each move)
		r.twins[k].dt = r.q.dt * RANDOM_FLOAT(0.9f, 1.1f);
		if (!StepChunk(r.twins[k], r.m, &r.tw[k], NOISE) || (r.twins[k].o - r.q.o).Length() > 64.0f)
			return false;
	}
	// over open air: flies on, nothing kept
	if (!Under(r.q))
		return ++r.chunk < 20;
	for (int k = 0; k < ROBUST; k++)
	{
		if (!Under(r.twins[k]) && r.q.v.z < -200.0f)
			return false;
	}
	long long key = Key(r.q.o);
	bool landed = r.q.onground && r.q.v.Length2D() < 20.0f;
	auto it = s_cells.find(key);
	// (a better state there: higher or faster by a good margin - not a few units more each bounce, which filled
	// the archive from one corner)
	if (it == s_cells.end() || Energy(r.q) > Energy(s_nodes[it->second.node].st) * 1.05f + 50.0f || (landed && !s_nodes[it->second.node].landed))
	{
		int id = AddNode(r.from, r.firstAct, r.numActs, r.t, r.q, landed);
		if (it == s_cells.end())
			s_cells[key] = { id, 0 };
		else
			it->second.node = id;
	}
	if (landed)
		return false;
	return ++r.chunk < 20;
}

// Tries before the exploring stops (a ship-file build goes on four times as long)
static int ItersCap()
{
	return cv_bot_ls_surf_build.value > 0.0f ? MAX_ITERS * 4 : MAX_ITERS;
}

// Explore for up to budget ms
static void Explore(double budgetMs)
{
	double start = NowMs();
	// new starts first
	while (s_rootsDone < (int)s_roots.size())
	{
		Player st;
		if (RootState(s_roots[s_rootsDone], &st))
		{
			int id = AddNode(-1, 0, 0, 0.0f, st, false);
			long long k = Key(st.o);
			if (s_cells.find(k) == s_cells.end())
				s_cells[k] = { id, 0 };
		}
		s_rootsDone++;
		if (NowMs() - start > budgetMs)
			return;
	}
	// then where bots have been with no line near (lines grow where they really go)
	while (!s_seeds.empty())
	{
		Player st = s_seeds.back();
		s_seeds.pop_back();
		int id = AddNode(-1, 0, 0, 0.0f, st, false);
		long long k = Key(st.o);
		if (s_cells.find(k) == s_cells.end())
			s_cells[k] = { id, 0 };
		s_forced.push_back(id);
	}
	if (s_cells.empty())
		return;
	while (NowMs() - start < budgetMs)
	{
		if (!s_roll.active)
		{
			if (s_roll.rolloutsLeft <= 0 && !s_forced.empty() && (int)s_nodes.size() < MAX_NODES)
			{
				// (a seed from where a bot really was: explored from first, a good few tries)
				s_roll.from = s_forced.back();
				s_forced.pop_back();
				s_roll.rolloutsLeft = 8;
				s_iters++;
			}
			if (s_roll.rolloutsLeft <= 0)
			{
				if (s_iters >= ItersCap() || (int)s_nodes.size() >= MAX_NODES)
					return;
				Cell *c = PickCell();
				if (!c)
					return;
				s_iters++;
				c->visits++;
				s_roll.from = c->node;
				s_roll.rolloutsLeft = 4;
			}
			s_roll.rolloutsLeft--;
			StartRollout();
		}
		if (!RolloutChunk())
			s_roll.active = false;
	}
}

// ---- the lines on disk ----------------------------------------------------------------------
//
// maps/<map>.lss: the explored lines, so a map's bots surf on lines from the first second instead of
// after the exploring's first minute. Written once a map's exploring is done (never over a file that's
// there: the one a map ships with stays as it came); read at the map's start when it's for this map
// (its .bsp's size) and these physics (gravity, accelerations, friction, speeds - a line flown with
// others isn't the same line), else left alone and the map explored as before. bot_ls_surf_build 1
// (a test server making the file a map ships with) explores four times as long and saves over it.

const unsigned int LSS_MAGIC = 0x3153534C;	// "LSS1"
const unsigned int LSS_VERSION = 1;

#pragma pack(push, 1)
struct LssHead
{
	unsigned int magic, version, bsp;
	float consts[8];
	float cmdDt, floorZ;
	int roots, nodes, acts, cells, iters;
};
struct LssNode
{
	int parent, firstAct, numActs;
	float t, reach;
	float o[3], v[3], base[3];
	unsigned char onground, landed;
};
struct LssSample
{
	float o[3], v[3];
	unsigned char move;
};
struct LssCell
{
	long long key;
	int node, visits;
};
#pragma pack(pop)

static void ConstsOut(const Consts &c, float *out)
{
	const float k[8] = { c.gravity, c.accel, c.airaccel, c.friction, c.stopspeed, c.maxvel, c.maxspeed, c.edgefriction };
	Q_memcpy(out, k, sizeof(k));
}

static unsigned int BspSize()
{
	char bsp[128];
	Q_snprintf(bsp, sizeof(bsp), "maps/%s.bsp", s_map);
	int n = GET_FILE_SIZE(bsp);
	return n > 0 ? (unsigned int)n : 0u;
}

static void LssPath(char *out, size_t len)
{
	char gd[64]{};
	GET_GAME_DIR(gd);
	Q_snprintf(out, len, "%s/maps/%s.lss", gd, s_map);
}

// The lines read from maps/<map>.lss into the archive (before any exploring); false: none, or not for this
// map or these physics, or damaged - nothing taken from it
static bool LoadLines()
{
	char rel[128];
	Q_snprintf(rel, sizeof(rel), "maps/%s.lss", s_map);
	int len = 0;
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	if (!data)
		return false;
	bool ok = false;
	LssHead h;
	static const char PHYSICS[] = "for other physics (gravity, air acceleration...)";
	const char *why = "damaged";
	if ((size_t)len >= sizeof(h))
	{
		Q_memcpy(&h, data, sizeof(h));
		float now[8];
		ConstsOut(s_consts, now);
		// (counts checked against what fits before anything's read by them)
		size_t want = sizeof(h) + (size_t)Q_max(0, h.roots) * sizeof(Vector) + (size_t)Q_max(0, h.nodes) * sizeof(LssNode)
			+ (size_t)Q_max(0, h.acts) * sizeof(LssSample) + (size_t)Q_max(0, h.cells) * sizeof(LssCell);
		if (h.magic != LSS_MAGIC || h.version != LSS_VERSION)
			why = "an older kind";
		else if (h.bsp != BspSize())
			why = "for another version of the map";
		else if (Q_memcmp(now, h.consts, sizeof(now)) != 0)
			why = PHYSICS;
		// (a little over the node cap: the exploring checks it between rollouts)
		else if (h.roots >= 0 && h.roots <= 64 && h.nodes > 0 && h.nodes <= MAX_NODES + 1000 && h.acts >= 0 && h.acts <= MAX_NODES * 64
			&& h.cells > 0 && h.cells <= h.nodes && (size_t)len == want && std::isfinite(h.floorZ) && fabs(h.floorZ - s_floorZ) < 1.0f
			&& std::isfinite(h.cmdDt))
		{
			const byte *p = data + sizeof(h);
			std::vector<Vector> roots(h.roots);
			if (h.roots)
				Q_memcpy(roots.data(), p, h.roots * sizeof(Vector));
			p += h.roots * sizeof(Vector);
			std::vector<LssNode> nodes(h.nodes);
			Q_memcpy(nodes.data(), p, h.nodes * sizeof(LssNode));
			p += h.nodes * sizeof(LssNode);
			std::vector<LssSample> samples(h.acts);
			if (h.acts)
				Q_memcpy(samples.data(), p, h.acts * sizeof(LssSample));
			p += h.acts * sizeof(LssSample);
			std::vector<LssCell> cells(h.cells);
			Q_memcpy(cells.data(), p, h.cells * sizeof(LssCell));
			// (every index and number in it checked: a damaged file isn't trusted - a position or speed that isn't
			// a number would reach the engine's traces)
			auto finite = [](const float *f, int n) { for (int k = 0; k < n; k++) { if (!std::isfinite(f[k]) || fabs(f[k]) > 65536.0f) return false; } return true; };
			ok = true;
			for (int i = 0; i < h.roots && ok; i++)
				ok = finite(&roots[i].x, 1) && finite(&roots[i].y, 1) && finite(&roots[i].z, 1);
			for (int i = 0; i < h.nodes && ok; i++)
			{
				const LssNode &n = nodes[i];
				ok = n.parent >= -1 && n.parent < i && n.numActs >= 0 && n.firstAct >= 0 && (long long)n.firstAct + n.numActs <= h.acts
					&& finite(&n.t, 1) && finite(&n.reach, 1) && finite(n.o, 3) && finite(n.v, 3) && finite(n.base, 3);
			}
			for (int i = 0; i < h.acts && ok; i++)
				ok = samples[i].move <= MOVE_FREE && finite(samples[i].o, 3) && finite(samples[i].v, 3);
			for (int i = 0; i < h.cells && ok; i++)
				ok = cells[i].node >= 0 && cells[i].node < h.nodes && cells[i].visits >= 0;
			if (ok)
			{
				s_nodes.clear(); s_acts.clear(); s_samples.clear(); s_children.clear(); s_cells.clear();
				s_roots = roots;
				s_rootsDone = (int)s_roots.size();
				for (const LssNode &n : nodes)
				{
					Player st = NewPlayer();
					st.o = Vector(n.o[0], n.o[1], n.o[2]);
					st.v = Vector(n.v[0], n.v[1], n.v[2]);
					st.base = Vector(n.base[0], n.base[1], n.base[2]);
					st.onground = n.onground != 0;
					int id = AddNode(n.parent, n.firstAct, n.numActs, n.t, st, n.landed != 0);
					s_nodes[id].reach = n.reach;
				}
				s_acts.resize(h.acts);
				s_samples.resize(h.acts);
				for (int i = 0; i < h.acts; i++)
				{
					s_acts[i] = samples[i].move;
					s_samples[i].o = Vector(samples[i].o[0], samples[i].o[1], samples[i].o[2]);
					s_samples[i].v = Vector(samples[i].v[0], samples[i].v[1], samples[i].v[2]);
					s_samples[i].move = samples[i].move;
				}
				for (const LssCell &c : cells)
					s_cells[c.key] = { c.node, c.visits };
				s_iters = Q_max(0, Q_min(h.iters, ItersCap()));
			}
		}
	}
	FREE_FILE(data);
	if (ok)
		Say("Loner-Strike surf: %s's lines read from maps/%s.lss (%d places, %d lines)\n", s_map, s_map, (int)s_cells.size(), (int)s_nodes.size());
	// (a mode's cfg sets the physics just after the map starts: read again then - said only when reporting)
	else if (why != PHYSICS || cv_bot_ls_surf.value >= 2.0f)
		Say("Loner-Strike surf: maps/%s.lss not used (%s): exploring %s in-game\n", s_map, why, s_map);
	return ok;
}

// The archive written to maps/<map>.lss: only the moves its lines use (a rollout's moves are kept
// whether it led anywhere or not)
static void SaveLines()
{
	char path[MAX_OSPATH], tmp[MAX_OSPATH];
	LssPath(path, sizeof(path));
	bool build = cv_bot_ls_surf_build.value > 0.0f;
	if (!build)
	{
		FILE *there = fopen(path, "rb");
		if (there)
		{
			fclose(there);
			return;
		}
	}
	// each rollout's moves once (its places share them: firstAct the same, numActs up to where each is)
	std::map<int, int> span;		// firstAct -> moves used
	for (const Node &n : s_nodes)
	{
		if (n.numActs > 0)
		{
			int &m = span[n.firstAct];
			m = Q_max(m, n.numActs);
		}
	}
	std::map<int, int> moved;		// firstAct -> where it starts in the file
	std::vector<LssSample> samples;
	for (auto &kv : span)
	{
		moved[kv.first] = (int)samples.size();
		for (int a = 0; a < kv.second; a++)
		{
			const Sample &sm = s_samples[kv.first + a];
			LssSample o;
			o.o[0] = sm.o.x; o.o[1] = sm.o.y; o.o[2] = sm.o.z;
			o.v[0] = sm.v.x; o.v[1] = sm.v.y; o.v[2] = sm.v.z;
			o.move = sm.move;
			samples.push_back(o);
		}
	}
	std::vector<LssNode> nodes(s_nodes.size());
	for (size_t i = 0; i < s_nodes.size(); i++)
	{
		const Node &n = s_nodes[i];
		LssNode &o = nodes[i];
		o.parent = n.parent; o.numActs = n.numActs; o.firstAct = n.numActs > 0 ? moved[n.firstAct] : 0;
		o.t = n.t; o.reach = n.reach;
		for (int k = 0; k < 3; k++)
		{
			o.o[k] = n.st.o[k]; o.v[k] = n.st.v[k]; o.base[k] = n.st.base[k];
		}
		o.onground = n.st.onground ? 1 : 0;
		o.landed = n.landed ? 1 : 0;
	}
	std::vector<LssCell> cells;
	for (auto &kv : s_cells)
		cells.push_back({ kv.first, kv.second.node, kv.second.visits });
	LssHead h;
	h.magic = LSS_MAGIC; h.version = LSS_VERSION; h.bsp = BspSize();
	ConstsOut(s_consts, h.consts);
	h.cmdDt = s_cmdDt; h.floorZ = s_floorZ;
	h.roots = (int)s_roots.size(); h.nodes = (int)nodes.size(); h.acts = (int)samples.size(); h.cells = (int)cells.size(); h.iters = s_iters;
	if (!h.bsp || h.nodes == 0 || h.cells == 0)
		return;
	Q_snprintf(tmp, sizeof(tmp), "%s.part", path);
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return;
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1
		&& (s_roots.empty() || fwrite(s_roots.data(), sizeof(Vector), s_roots.size(), f) == s_roots.size())
		&& fwrite(nodes.data(), sizeof(LssNode), nodes.size(), f) == nodes.size()
		&& (samples.empty() || fwrite(samples.data(), sizeof(LssSample), samples.size(), f) == samples.size())
		&& fwrite(cells.data(), sizeof(LssCell), cells.size(), f) == cells.size();
	fclose(f);
	if (!ok)
	{
		remove(tmp);
		return;
	}
	remove(path);
	if (rename(tmp, path) != 0)
	{
		remove(tmp);
		return;
	}
	Say("Loner-Strike surf: %s's lines saved to maps/%s.lss (%d places, %d lines, %d moves, %d tries)\n", s_map, s_map, h.cells, h.nodes, h.acts, h.iters);
}

// ---- following ------------------------------------------------------------------------------

// The archive place to start a line from: near this state, going its way, and leading somewhere
// (a place whose lines go on further is worth a little more distance)
static int NearestNode(const Vector &o, const Vector &v)
{
	int best = -1;
	float bestScore = 1e9f;
	float sp = v.Length2D();
	for (int i = 0; i < (int)s_nodes.size(); i++)
	{
		const Node &nd = s_nodes[i];
		float ahead = nd.reach - nd.t;
		if (ahead < 1.5f)
			continue;
		float d = (nd.st.o - o).Length();
		if (d >= 250.0f)
			continue;
		// (the same way: a line the other way along a ramp is no use)
		float sp2 = nd.st.v.Length2D();
		if (sp > 100.0f && sp2 > 100.0f && (nd.st.v.x * v.x + nd.st.v.y * v.y) / (sp * sp2) < 0.5f)
			continue;
		float score = d - 40.0f * Q_min(ahead, 10.0f);
		if (score < bestScore)
		{
			bestScore = score;
			best = i;
		}
	}
	return best;
}

// A place further on from 'from' to head for: nearest the enemy it's after, else somewhere new to
// it - a few to fifteen seconds on (breadth first: every way on from here gets a look)
static int PickTarget(int from, const Vector *enemy)
{
	std::vector<int> queue(1, from);
	int best = -1;
	float bestScore = -1e9f;
	float t0 = s_nodes[from].t;
	// (at least most of the way it leads - one to three seconds on)
	float minAhead = Q_max(1.0f, Q_min(3.0f, 0.6f * (s_nodes[from].reach - t0)));
	for (size_t q = 0; q < queue.size() && q < 3000; q++)
	{
		int n = queue[q];
		float dt = s_nodes[n].t - t0;
		if (dt < 15.0f)
		{
			for (int c : s_children[n])
				queue.push_back(c);
		}
		if (dt < minAhead)
			continue;
		// (never somewhere it comes to rest: a surfer keeps going - a line that ends standing on a
		// flat with no ramp in reach leaves it standing there)
		if (s_nodes[n].landed)
			continue;
		// (nor a dead end: a place no line goes on from for a couple of seconds - everything flown on
		// from there died or came down over nothing - is where a bot that gets there falls; on
		// surf_ski_2 and surf_water-run most falls were bots heading for one)
		if (s_nodes[n].reach - s_nodes[n].t < LEAD)
			continue;
		float score = enemy ? -(s_nodes[n].st.o - *enemy).Length() : dt + RANDOM_FLOAT(0.0f, 8.0f);
		if (score > bestScore)
		{
			bestScore = score;
			best = n;
		}
	}
	return best;
}

// The path from node 'from' to node 'to' (a descendant): the samples its moves were flown from
static void BuildPath(SurfBot &b, int from, int to)
{
	std::vector<int> chain;
	for (int n = to; n != from && n >= 0; n = s_nodes[n].parent)
		chain.push_back(n);
	b.path.clear();
	b.idx = 0;
	b.plan.clear();
	for (int c = (int)chain.size() - 1; c >= 0; c--)
	{
		const Node &n = s_nodes[chain[c]];
		for (int a = 0; a < n.numActs; a++)
			b.path.push_back(s_samples[n.firstAct + a]);
	}
	// (and where it ends)
	if (!chain.empty())
	{
		Sample end;
		end.o = s_nodes[to].st.o; end.v = s_nodes[to].st.v; end.move = MOVE_FREE;
		b.path.push_back(end);
	}
}

// A short hop back onto the line: a small beam search from where it really is to the line's point
// a little ahead (position, and velocity a bit). Nothing found: the best part-way one
static void Replan(SurfBot &b, const Player &me, const Sample &target)
{
	static const int RAMP_MOVES[5] = { 1, 3, 5, 7, 9 }, AIR_MOVES[4] = { 11, 13, 15, MOVE_FREE };
	struct Beam { Player p; float yaw; unsigned char moves[4]; int n; float score; };
	std::vector<Beam> beams(1);
	beams[0].p = me; beams[0].yaw = b.lastYaw; beams[0].n = 0; beams[0].score = 1e9f;
	const int depth = 4, width = 3;
	for (int d = 0; d < depth; d++)
	{
		std::vector<Beam> next;
		for (const Beam &bm : beams)
		{
			Vector n;
			bool ramp = bm.p.Ramp(&n);
			const int *moves = ramp ? RAMP_MOVES : AIR_MOVES;
			int count = ramp ? 5 : 4;
			for (int k = 0; k < count; k++)
			{
				Beam x = bm;
				if (!StepChunk(x.p, moves[k], &x.yaw, 0.0f))
					continue;
				x.moves[d] = (unsigned char)moves[k];
				x.n = d + 1;
				x.score = (x.p.o - target.o).Length() + 0.3f * (x.p.v - target.v).Length();
				next.push_back(x);
			}
		}
		if (next.empty())
			break;
		std::sort(next.begin(), next.end(), [](const Beam &a, const Beam &c) { return a.score < c.score; });
		if ((int)next.size() > width)
			next.resize(width);
		beams = next;
	}
	if (beams[0].n > 0)
	{
		b.plan.assign(beams[0].moves, beams[0].moves + beams[0].n);
		b.planStep = 0;
	}
}

// In the air, where the line next comes down on a ramp: the first sample on from 'from' that rides
// one after air (-1: none within reach)
static int LandingAhead(const SurfBot &b, int from, int most)
{
	bool air = false;
	for (int i = from; i < (int)b.path.size() && i <= from + most; i++)
	{
		if (b.path[i].move >= 10)
			air = true;
		else if (air)
			return i;
	}
	return -1;
}

// Where it'll come down flying the line's air moves from where it really is (or where it is at
// the end of 'chunks')
static Vector PredictLanding(const SurfBot &b, const Player &me, int from, int chunks)
{
	Player q = me;
	float yaw = b.lastYaw;
	for (int k = 0; k < chunks; k++)
	{
		int i = Q_min((int)b.path.size() - 1, from + k);
		if (!StepChunk(q, b.path[i].move, &yaw, 0.0f))
			break;
		Vector n;
		if (q.Ramp(&n))
			break;
	}
	return q.o;
}

// Air control to come down where the line does: a small beam search over air moves, each line
// judged where it first touches a ramp - how far from the line's landing, and how its speed
// matches there (landing on the right ramp, going the right way, is what keeps a run going)
static void LandPlan(SurfBot &b, const Player &me, int landIdx, int depth)
{
	static const int MOVES[6] = { 10, 11, 13, 15, 16, MOVE_FREE };
	const Sample &land = b.path[landIdx];
	// (after touching down, flown on with the line's own moves: still on it a few moves later?)
	const int after = Q_min(4, (int)b.path.size() - 1 - landIdx);
	auto onAfter = [&](const Player &p, float yaw) -> float {
		Player q = p;
		for (int k = 0; k < after; k++)
		{
			if (!StepChunk(q, b.path[landIdx + k].move, &yaw, 0.0f))
				return 2000.0f;
		}
		const Sample &t = b.path[landIdx + after];
		return (q.o - t.o).Length() + 0.3f * (q.v - t.v).Length();
	};
	struct Beam { Player p; float yaw; unsigned char moves[10]; int n; float score; bool down; };
	depth = Q_max(1, Q_min(depth, 10));
	std::vector<Beam> beams(1);
	beams[0].p = me; beams[0].yaw = b.lastYaw; beams[0].n = 0; beams[0].score = 1e9f; beams[0].down = false;
	std::vector<Beam> done;
	const int width = 2;
	for (int d = 0; d < depth && !beams.empty(); d++)
	{
		std::vector<Beam> next;
		for (const Beam &bm : beams)
		{
			for (int k = 0; k < 6; k++)
			{
				Beam x = bm;
				if (!StepChunk(x.p, MOVES[k], &x.yaw, 0.0f))
					continue;
				x.moves[d] = (unsigned char)MOVES[k];
				x.n = d + 1;
				x.score = (x.p.o - land.o).Length() + 0.3f * (x.p.v - land.v).Length();
				Vector n;
				if (x.p.Ramp(&n))
				{
					x.down = true;
					x.score = 0.5f * x.score + onAfter(x.p, x.yaw);
					done.push_back(x);
				}
				else
					next.push_back(x);
			}
		}
		std::sort(next.begin(), next.end(), [](const Beam &a, const Beam &c) { return a.score < c.score; });
		if ((int)next.size() > width)
			next.resize(width);
		beams = next;
	}
	// the best that came down; else the best still flying
	for (const Beam &x : beams)
		done.push_back(x);
	if (done.empty())
		return;
	// (by how close it comes, a line still flying at the end counting as further: one that turned
	// straight back into the ramp it left is far from the landing and loses anyway)
	const Beam *best = nullptr;
	float bestScore = 1e9f;
	for (const Beam &x : done)
	{
		float score = x.score + (x.down ? 0.0f : 200.0f);
		if (score < bestScore)
		{
			bestScore = score;
			best = &x;
		}
	}
	if (best && best->n > 0)
	{
		b.plan.assign(best->moves, best->moves + best->n);
		b.planStep = 0;
		b.landPlan = true;
	}
}

// Where on its path the bot is: the stretch between samples it's nearest (a sample a chunk apart
// is 100+ units at speed), and how far off it
static void Locate(SurfBot &b, const Vector &o, float *off)
{
	int lo = Q_max(0, b.idx - 2), hi = Q_min((int)b.path.size() - 2, b.idx + 8);
	*off = 1e9f;
	int at = b.idx;
	for (int i = lo; i <= hi; i++)
	{
		Vector a = b.path[i].o, seg = b.path[i + 1].o - a;
		float len2 = float(DotProduct(seg, seg));
		float k = len2 > 0.01f ? Q_max(0.0f, Q_min(1.0f, float(DotProduct(o - a, seg)) / len2)) : 0.0f;
		float d = (a + seg * k - o).Length();
		if (d < *off)
		{
			*off = d;
			at = i;
		}
	}
	b.idx = at;
}

} // namespace LsSurf

// The surf maps' exploring, a little each frame (CCSBotManager::StartFrame)
void LsSurfStep()
{
	LS_PROF("LsSurfStep");
	using namespace LsSurf;
	if (cv_bot_ls_surf.value <= 0.0f || !gpGlobals->mapname)
		return;
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)) != 0)
		Reset();
	// (the physics changed - a mode's cfg ran after the map started: explored again with it)
	if (gpGlobals->time - s_constsAt > 1.0f || gpGlobals->time < s_constsAt)
	{
		s_constsAt = gpGlobals->time;
		Consts c = ReadConsts();
		if (c.gravity != s_consts.gravity || c.airaccel != s_consts.airaccel || c.accel != s_consts.accel || c.friction != s_consts.friction
			|| c.stopspeed != s_consts.stopspeed || c.maxvel != s_consts.maxvel || c.maxspeed != s_consts.maxspeed || c.edgefriction != s_consts.edgefriction)
			Reset();
	}
	static double s_lastFrame = 0.0;
	double nowMs = NowMs(), since = s_lastFrame > 0.0 ? nowMs - s_lastFrame : 10.0;
	s_lastFrame = nowMs;
	bool build = cv_bot_ls_surf_build.value > 0.0f;
	Explore(Q_max(0.3, Q_min(build ? 8.0 : 3.0, (build ? 0.5 : 0.25) * since) - s_driveMs));
	// the exploring's done: its lines saved for next time (once)
	if (!s_saved && (s_iters >= ItersCap() || (int)s_nodes.size() >= LsSurf::MAX_NODES) && !s_roll.active && s_forced.empty() && s_seeds.empty())
	{
		s_saved = true;
		SaveLines();
	}
	s_driveMs = 0.0;
	s_replansLeft = 1;
	s_buildsLeft = 1;
	s_picksLeft = 2;
	static float s_reportAt = 0.0f;
	if (cv_bot_ls_surf.value >= 2.0f && (gpGlobals->time >= s_reportAt || gpGlobals->time < s_reportAt - 20.0f))
	{
		s_reportAt = gpGlobals->time + 10.0f;
		int following = 0, alive = 0;
		for (int i = 1; i <= 32; i++)
		{
			if (!s_bots[i].path.empty())
				following++;
			if (s_bots[i].driven)
				alive++;
		}
		Say("LSSURF %s: floor %.0f, command %.3f s; %d starts, %d places, %d lines kept, %d tries; steering %d, %d following a line; "
			"picks %d (none near %d, nothing ahead %d, built %d), lines ended %d, lost %d, hops %d, landings steered %d\n",
			s_map, s_floorZ, s_cmdDt, (int)s_roots.size(), (int)s_cells.size(), (int)s_nodes.size(), s_iters, alive, following,
			s_nPick, s_nNoNear, s_nNoTarget, s_nBuilt, s_nEnded, s_nLost, s_nReplan, s_nLand);
		s_nPick = s_nNoNear = s_nNoTarget = s_nBuilt = s_nEnded = s_nLost = s_nReplan = s_nLand = 0;
	}
}

namespace LsSurf
{
// How much face there is below o on the ramp n: stepping down it (the way its normal leans), how far
// before it ends - the edge riders go off. Up to 512
static float FaceRoom(const Vector &o, const Vector &n)
{
	float hl = Q_sqrt(n.x * n.x + n.y * n.y);
	if (hl < 0.01f)
		return 512.0f;
	Vector down(n.x / hl, n.y / hl, 0.0f);
	for (int k = 1; k <= 16; k++)
	{
		Vector at = o + down * (k * 32.0f);
		TraceResult tr;
		Player::Trace(at + Vector(0, 0, 16.0f), at - Vector(0, 0, 256.0f + k * 40.0f), &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || DotProduct(tr.vecPlaneNormal, n) < 0.9f)
			return (k - 1) * 32.0f;
	}
	return 512.0f;
}

// The angle down (+) or up (-) a face for riding it with no line: the middle of it - climb when its edge
// is close, a little down with room, more with plenty (diving on and on takes a rider off the edge)
static float RideAngle(const Player &p, const Vector &n)
{
	float room = FaceRoom(p.o, n);
	return room < 128.0f ? -12.0f : room < 256.0f ? 4.0f : 15.0f;
}

// How far a ramp runs from o along a level direction (dx, dy): stepping along it, the ramp face still
// under the hull (a little lower each step is fine: the ramp's going down that way)
static float RampRun(const Vector &o, float dx, float dy)
{
	Vector at = o;
	float run = 0.0f;
	for (int k = 1; k <= 16; k++)
	{
		Vector next = at + Vector(dx, dy, 0.0f) * 64.0f;
		TraceResult tr;
		Player::Trace(next + Vector(0, 0, 32.0f), next - Vector(0, 0, 256.0f), &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z <= 0.05f || tr.vecPlaneNormal.z >= 0.7f)
			break;
		at = tr.vecEndPos;
		run += 64.0f;
	}
	return run;
}

// Which way along a ramp to ride with no line: its own way, unless the ramp ends just ahead that way and runs
// on the other (surf_ski_2's start: landed on the ski's crest, bounced toward its top end, and slid off under the
// walkway); hardly moving, the way the ramp runs longer. Worked out a few times a second (kept for the same face)
static Vector RideSense(SurfBot &b, const Player &p, const Vector &n)
{
	float now = gpGlobals->time;
	if (now - b.senseAt < 0.25f && now >= b.senseAt && DotProduct(n, b.senseN) > 0.98f)
		return b.senseDir;
	float hl = Q_sqrt(n.x * n.x + n.y * n.y);
	Vector r(-n.y / hl, n.x / hl, 0.0f);
	float along = p.v.x * r.x + p.v.y * r.y;
	if (along < 0.0f)
		r = r * -1.0f;
	float ahead = RampRun(p.o, r.x, r.y);
	if (fabs(along) <= 40.0f ? RampRun(p.o, -r.x, -r.y) > ahead : (ahead < 128.0f && RampRun(p.o, -r.x, -r.y) >= 256.0f))
		r = r * -1.0f;
	b.senseAt = now;
	b.senseN = n;
	b.senseDir = r;
	return r;
}

// A no-line surfer's yaw on a ramp: along it (RideSense) turned 'dive' degrees down the face (- up it)
static float RideYaw(SurfBot &b, const Player &p, const Vector &n, float dive)
{
	Vector r = RideSense(b, p, n);
	float hl = Q_sqrt(n.x * n.x + n.y * n.y);
	float ly = Yaw(r.x, r.y);
	float d = NormalizeAngle(Yaw(n.x / hl, n.y / hl) - ly);
	return ly + (d >= 0.0f ? 1.0f : -1.0f) * dive;
}

// A slow surfer's yaw on a ramp: along it, diving down the face to get going (less when its edge is close;
// level, it would never get going)
static float SlowRide(SurfBot &b, const Player &p, const Vector &n)
{
	return RideYaw(b, p, n, FaceRoom(p.o, n) < 160.0f ? 20.0f : 35.0f);
}
} // namespace LsSurf

// A surf bot's move this command, if it steers it (LsSurfDrive)
static bool LsSurfSteer(CBasePlayer *bot, LsSurf::SurfBot &b, float msec, float *forward, float *strafe, unsigned short *buttons)
{
	using namespace LsSurf;
	float now = gpGlobals->time;
	Player me;
	me.c = s_consts;
	me.c.maxspeed = Q_min(bot->pev->maxspeed > 0.0f ? bot->pev->maxspeed : 250.0f, CVAR_GET_FLOAT("sv_maxspeed"));
	me.dt = msec > 0.0f ? msec / 1000.0f : s_cmdDt;
	me.o = bot->pev->origin;
	me.v = bot->pev->velocity;
	me.base = bot->pev->basevelocity;
	me.onground = (bot->pev->flags & FL_ONGROUND) != 0;
	Vector n;
	bool ramp = !me.onground && me.Ramp(&n);
	float speed = me.v.Length2D();
	int move = -1;

	// a teleport (it moved far in a command): the line's gone, pick again now
	if ((me.o - b.lastPos).Length() > 300.0f && !b.path.empty())
	{
		b.path.clear();
		b.plan.clear();
		b.nextPick = now;
	}
	b.lastPos = me.o;

	// no way off this platform: the game's own bot walks it somewhere for a while (to a teleport pad, a
	// push, another edge)
	if (me.onground && now < b.walkUntil)
	{
		b.path.clear();
		b.plan.clear();
		b.why = 'h';
		return false;
	}
	// on the ground: at speed it's crossing a landing (on with the line); slow, it's on a platform:
	// a couple of seconds, then walk off toward the nearest ramp below
	if (me.onground && now < b.exitUntil)
	{
		// (walking off: on until it's off the edge, however fast)
		b.path.clear();
		b.plan.clear();
		b.why = 'W';
		bot->pev->v_angle = Vector(0, b.exitYaw, 0);
		*forward = 250.0f;
		*strafe = 0.0f;
		*buttons = (*buttons | IN_FORWARD) & ~(IN_BACK | IN_JUMP | IN_DUCK);
		return true;
	}
	if (me.onground && speed < 150.0f)
	{
		b.path.clear();
		b.plan.clear();
		b.why = 'G';
		if (b.groundSince == 0.0f || now < b.groundSince - 1.0f)
			b.groundSince = now + RANDOM_FLOAT(0.0f, 1.0f);
		else if (now - b.groundSince > 2.0f && now >= b.exitNext)
		{
			float yaw;
			if (FindExit(me.o, &yaw))
			{
				b.exitYaw = yaw;
				b.exitUntil = now + 3.0f;
				b.exitNext = now + 4.0f;
			}
			else
			{
				b.exitNext = now + 5.0f + RANDOM_FLOAT(0.0f, 3.0f);
				b.walkUntil = b.exitNext;
			}
		}
		// (meanwhile it stands - a look round before it goes: the game's own bot wandering here walked
		// off the platform's far edges into the drop, on surf_water-run a fifth of its deaths)
		*forward = 0.0f;
		*strafe = 0.0f;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_JUMP | IN_DUCK | IN_MOVELEFT | IN_MOVERIGHT);
		return true;
	}
	if (!me.onground)
	{
		b.exitUntil = 0.0f;
		b.walkUntil = 0.0f;
		b.groundSince = 0.0f;
	}
	else if (b.path.empty())
	{
		// fast on the ground with no line (crossing a landing, or just come off one): it glides on and
		// friction slows it; then it stands and looks for the way off (not the game's own walking)
		b.why = 'g';
		*forward = 0.0f;
		*strafe = 0.0f;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_JUMP | IN_DUCK | IN_MOVELEFT | IN_MOVERIGHT);
		return true;
	}

	// slow on a ramp (landed on it from above, or stalled on its crest): no line fits a bot that's
	// hardly moving, and pressing into the ramp along its level line keeps it there till it slips
	// off. It lets the ramp run first: diving down the face the way the ramp goes on longest
	if (ramp && speed < SLOW && b.plan.empty())
	{
		b.path.clear();
		float yaw = SlowRide(b, me, n);
		b.lastYaw = yaw;
		b.why = 'S';
		b.move = -1;
		float sm = IntoSide(yaw, n);
		// (fighting - the start of a round, often - it keeps its aim and the push is turned to match, as below;
		// stalled on the ramp while it shot back was where most of surf_ski_2's start falls were)
		CCSBot *pFighter = static_cast<CCSBot *>(bot);
		if (pFighter->IsAttacking() && pFighter->IsEnemyVisible())
		{
			float aim = bot->pev->v_angle.y;
			float wx = Sin(yaw) * sm, wy = -Cos(yaw) * sm;
			*forward = wx * Cos(aim) + wy * Sin(aim);
			*strafe = wx * Sin(aim) - wy * Cos(aim);
			*buttons &= ~(IN_FORWARD | IN_BACK | IN_JUMP | IN_DUCK | IN_MOVELEFT | IN_MOVERIGHT);
			return true;
		}
		bot->pev->v_angle = Vector(0, yaw, 0);
		*forward = 0.0f;
		*strafe = sm;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_JUMP | IN_DUCK | IN_MOVELEFT | IN_MOVERIGHT | IN_ATTACK);
		return true;
	}

	// a line to follow: from the archive place nearest it (a couple of picks a frame, all bots)
	if (b.path.empty() && now >= b.nextPick && s_buildsLeft > 0 && s_picksLeft > 0 && !s_nodes.empty())
	{
		s_picksLeft--;
		b.nextPick = now + 1.0f;
		int from = NearestNode(me.o, me.v);
		s_nPick++;
		if (from < 0)
		{
			s_nNoNear++;
			b.pick = 'n';
			// (no line near yet: another look soon - riding with none is where most falls were)
			b.nextPick = now + 0.3f;
			// (somewhere no line goes yet: the explorer starts from here too, a few at a time)
			// (once exploring's mostly done - early on it's going everywhere anyway - and once a place)
			long long seedKey = Key(me.o);
			if (!me.onground && Under(me) && s_iters >= ItersCap() * 3 / 4 && s_seeds.size() < 8 && s_seedsTaken < 200
				&& (int)s_nodes.size() < LsSurf::MAX_NODES && s_seeded.find(seedKey) == s_seeded.end())
			{
				s_seeded[seedKey] = true;
				Player seed = me;
				seed.c = s_consts;
				seed.dt = s_cmdDt;
				seed.numTouched = 0;
				s_seeds.push_back(seed);
				s_seedsTaken++;

			}
		}
		if (from >= 0)
		{
			// chasing, half the time: the nearest enemy alive within reach
			const Vector *enemy = nullptr;
			Vector ePos;
			float bestD = 3000.0f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *pl = UTIL_PlayerByIndex(i);
				if (!pl || pl == bot || !pl->IsAlive() || pl->m_iTeam == bot->m_iTeam)
					continue;
				float d = (pl->pev->origin - me.o).Length();
				if (d < bestD)
				{
					bestD = d;
					ePos = pl->pev->origin;
					enemy = &ePos;
				}
			}
			int to = PickTarget(from, RANDOM_FLOAT(0.0f, 1.0f) < 0.5f ? enemy : nullptr);
			if (to >= 0)
			{
				s_buildsLeft--;
				BuildPath(b, from, to);
				s_nBuilt++;
				b.pick = 'b';
			}
			else
			{
				s_nNoTarget++;
				b.pick = 't';
				b.nextPick = now + 0.3f;
			}
		}
	}

	if (b.path.size() >= 2)
	{
		float off;
		Locate(b, me.o, &off);
		// (well off it - a hop back didn't bring it back - a fresh line from where it really is fits better)
		if (b.idx >= (int)b.path.size() - 2 || off > LOST)
		{
			// the end of it, or lost it: ride on, and pick again in a moment
			if (off > LOST)
				s_nLost++;
			else
				s_nEnded++;
			b.pick = off > LOST ? 'l' : 'e';
			b.path.clear();
			b.plan.clear();
			b.nextPick = now + 0.2f;
		}
		else
		{
			// (a landing's air control ends on touching down, early or not)
			if (b.planStep >= (int)b.plan.size() * CHUNK || (b.landPlan && (ramp || me.onground)))
			{
				b.plan.clear();
				b.landPlan = false;
			}
			// in the air: will it come down where the line does? If not, steer for that landing
			// (only while the line's in the air there too)
			if (cv_bot_ls_surf_land.value > 0.0f && b.plan.empty() && !ramp && !me.onground && b.path[b.idx].move >= 10 && s_replansLeft > 0 && now >= b.nextLand && s_driveMs < 1.5)
			{
				b.nextLand = now + 0.3f;
				int land = LandingAhead(b, b.idx, 12);
				if (land > b.idx)
				{
					Vector at = PredictLanding(b, me, b.idx, land - b.idx + 2);
					if ((at - b.path[land].o).Length() > 48.0f)
					{
						s_replansLeft--;
						s_nLand++;
						LandPlan(b, me, land, land - b.idx + 2);
					}
				}
			}
			if (b.plan.empty() && off > 40.0f && s_replansLeft > 0 && now >= b.nextReplan && s_driveMs < 1.5)
			{
				s_replansLeft--;
				s_nReplan++;
				// (half a second at a ride's pace; quicker the faster it goes - at 1000 u/s half a second is 500 units off)
				b.nextReplan = now + Q_max(0.15f, Q_min(0.5f, 150.0f / Q_max(1.0f, speed)));
				Replan(b, me, b.path[Q_min((int)b.path.size() - 1, b.idx + 4)]);
				b.landPlan = false;
			}
			b.why = !b.plan.empty() ? 'P' : 'L';
			b.off = off;
			move = !b.plan.empty() ? b.plan[b.planStep++ / CHUNK] : b.path[b.idx].move;
		}
	}
	else
		b.path.clear();

	// no line: ride along the ramp in the middle of its face (RideAngle), in the air along its velocity
	if (move < 0)
		b.why = ramp ? 'R' : 'A';
	b.move = move;
	float yaw, fm, sm;
	if (move >= 0)
		ApplyMove(me, move, b.lastYaw, &yaw, &fm, &sm);
	else if (ramp)
	{
		yaw = RideYaw(b, me, n, RideAngle(me, n));
		fm = 0.0f;
		sm = IntoSide(yaw, n);
	}
	else
		Act(me, false, n, FREE, 0.0f, b.lastYaw, &yaw, &fm, &sm);
	b.lastYaw = yaw;

	// with an enemy, it keeps its own aim (it can shoot) and the move's turned to match: the same
	// push, from where it's looking; else it looks the way it's going
	CCSBot *pBot = static_cast<CCSBot *>(bot);
	if (pBot->IsAttacking() && pBot->IsEnemyVisible())
	{
		float aim = bot->pev->v_angle.y;
		float wx = Cos(yaw) * fm + Sin(yaw) * sm, wy = Sin(yaw) * fm - Cos(yaw) * sm;
		*forward = wx * Cos(aim) + wy * Sin(aim);
		*strafe = wx * Sin(aim) - wy * Cos(aim);
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_JUMP | IN_DUCK | IN_MOVELEFT | IN_MOVERIGHT);
		return true;
	}
	if (yaw > 180.0f)
		yaw -= 360.0f;
	else if (yaw < -180.0f)
		yaw += 360.0f;
	bot->pev->v_angle = Vector(0, yaw, 0);
	*forward = fm;
	*strafe = sm;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_JUMP | IN_DUCK | IN_MOVELEFT | IN_MOVERIGHT | IN_ATTACK);
	return true;
}

// A surf bot's movement this command (CBot::ExecuteCommand, msec its time): true if it set it
bool LsSurfDrive(CBasePlayer *bot, float msec, float *forward, float *strafe, unsigned short *buttons)
{
	using namespace LsSurf;
	if (cv_bot_ls_surf.value <= 0.0f)
		return false;
	int idx = bot->entindex();
	if (idx < 1 || idx > 32)
		return false;
	SurfBot &b = s_bots[idx];
	if (!bot->IsAlive() || Q_strcmp(s_map, STRING(gpGlobals->mapname)) != 0)
	{
		b = SurfBot();
		return false;
	}
	// (the command's real time, for the exploring: a bot thinks on a server frame, so 25-30 a second)
	if (msec > 0.0f && msec < 100.0f)
		s_cmdDt = 0.98f * s_cmdDt + 0.02f * (msec / 1000.0f);
	double t0 = NowMs();
	bool drove = LsSurfSteer(bot, b, msec, forward, strafe, buttons);
	s_driveMs += NowMs() - t0;
	// (bot_ls_surf 3: each bot twice a second - W walking off, G/g standing, L on a line, P hopping back onto it,
	// R/A no line on a ramp / in the air)
	if (cv_bot_ls_surf.value >= 3.0f && gpGlobals->time >= b.sayAt)
	{
		b.sayAt = gpGlobals->time + 0.5f;
		Say("LSSURFB %.2f %d %c o %.0f %.0f %.0f v %.0f %.0f %.0f g %d line %d/%d off %.0f move %d pick %c\n", gpGlobals->time, idx, b.why,
			bot->pev->origin.x, bot->pev->origin.y, bot->pev->origin.z, bot->pev->velocity.x, bot->pev->velocity.y, bot->pev->velocity.z,
			(bot->pev->flags & FL_ONGROUND) ? 1 : 0, b.idx, (int)b.path.size(), b.path.empty() ? 0.0f : b.off, b.move, b.pick);
	}
	// (let go after steering: its last strafe and forward aren't left running)
	if (!drove && b.driven)
	{
		*forward = 0.0f;
		*strafe = 0.0f;
		*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
	}
	b.driven = drove;
	return drove;
}
