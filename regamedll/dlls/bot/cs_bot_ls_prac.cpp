/*
*
*   Loner-Strike: Practice (2.0.0) - the brain half of gm_practice: exact rethrows from a 20-deep throw
*   history per player, lineups (the person's /savethrow throws in maps/<map>.lsp and the app's library in
*   maps/<map>.lineups.lsp), a path preview whose flight is the engine's own, real paths, lineup marks,
*   bots placed on spots and kept there (hold, strafe, rush, peek), a real C4 plant for retakes, a bot that
*   shows a lineup, flash and hit reports, and training aids (tap, nospread, penetration notes).
*
*   bot_ls_practice  0 off: every hook is one test and does nothing (the stock game). 1: on (gm_practice).
*   ls_prac_ver      1
*   ls_prac_ev       the last answer: "<serial> <word> ..." (as ls_plan_ev)
*   ls_prac_test     0 (bench tests: 1 logs LS_PRAC_MATCH for every throw - the preview's landing against
*                    the real one)
*
*   ls_prac rethrow <pl> [n] | rethrowid <pl> <id> | back <pl> [n] | goto <pl> <id> | mark <pl> <id|0>
*           preview <pl> <0|1> | trail <pl> <secs> | clear [pl]
*           place <bot> x y z yaw pitch <stand|duck> <hold|strafe|rush|peek> <fight 0|1> [react_ms] [width]
*                 [speed=] [pattern=0-5] [jump=0|1] [crouch=0|1] [look=static|player|away]
*           free <bot|all> | plant x y z | break <*N|targetname> | open <*N|targetname> [t|ct] | show <bot> <id>
*           simland <kind> x y z vx vy vz [1.6|1.7] | simland <id>
*           tap|nospread|pen|hits <pl> <0|1> | ev | lineups
*           test god|randspot|throw|bots|sites|tp|where|open|showst|fight|brk|door|stats ... (bench tests only)
*   Answers and events: docs in ~/loner-strike-bench/practice-plan/BUILD-SPEC.md section 1.
*
*   The flight (preview, simland) is GoldSrc's SV_Physics_Bounce step for step (ReHLDS sv_phys.cpp): the
*   think before the move, gravity (the grenade's 0.5/0.55 x sv_gravity) added whole before the move, a point
*   trace, the grenade's BounceTouch (0.8 a touch on the ground, the 10th bounce stops it), the bounce
*   ClipVelocity with backoff 2 - friction (flash/smoke 1.2, HE 1.3), the ground rule (under sv_gravity x
*   frametime up: on the ground; under 30 u/s: stopped; else the rest of the frame again x 0.9), the 0.1 s
*   thinks (smoke: 0.95 a think on the ground, goes off once it's past its time and on the ground; flash/HE:
*   the think after the fuse), at the server's own frame time.
*
*/

#include "precompiled.h"
#include <vector>
#include <string>
#include <deque>
#include <algorithm>

cvar_t cv_bot_ls_practice = { "bot_ls_practice", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_ls_prac_ver = { "ls_prac_ver", "1", 0, 1.0f, nullptr };
cvar_t cv_ls_prac_ev = { "ls_prac_ev", "", 0, 0.0f, nullptr };
cvar_t cv_ls_prac_test = { "ls_prac_test", "0", 0, 0.0f, nullptr };

namespace
{

enum { HOW_STAND, HOW_DUCK, HOW_JUMP, HOW_RUN };
const char *const s_how[] = { "stand", "duck", "jump", "run" };
enum { ST_HOLD, ST_STRAFE, ST_RUSH, ST_PEEK };
const char *const s_style[] = { "hold", "strafe", "rush", "peek" };
enum { LOOK_STATIC, LOOK_PLAYER, LOOK_AWAY };
const int HIST = 20, MAX_FLIGHTS = 64, MAX_EVENTS = 64, MAX_PREVIEWS = 4;

const char *Kind(int id)
{
	return id == WEAPON_FLASHBANG ? "flash" : id == WEAPON_SMOKEGRENADE ? "smoke" : id == WEAPON_HEGRENADE ? "he" : "none";
}

int KindId(const char *s)
{
	return !Q_stricmp(s, "flash") ? WEAPON_FLASHBANG : !Q_stricmp(s, "smoke") ? WEAPON_SMOKEGRENADE : !Q_stricmp(s, "he") ? WEAPON_HEGRENADE : 0;
}

const char *ItemName(int id)
{
	return id == WEAPON_FLASHBANG ? "weapon_flashbang" : id == WEAPON_SMOKEGRENADE ? "weapon_smokegrenade" : "weapon_hegrenade";
}

bool IsNade(int id)
{
	return id == WEAPON_FLASHBANG || id == WEAPON_SMOKEGRENADE || id == WEAPON_HEGRENADE;
}

struct Throw
{
	int kind = 0, how = HOW_STAND;
	unsigned short ev = 0;
	Vector src, vel, at, pv, land;
	float pitch = 0.0f, yaw = 0.0f, time = 0.0f;
	float secs = 0.0f;			// (how long it flew: 1.6 or 1.7 s - which think the fuse fell on)
	bool landed = false;
};

// a player's practice state (belongs to the userid; a new player in the slot starts clean)
struct Player
{
	int uid = 0;
	Throw hist[HIST];
	int count = 0, head = 0;	// (head: where the next one goes)
	bool preview = false;
	float nextPreview = 0.0f;
	float trail = 0.0f;			// seconds a real path stays up (0 off)
	bool marked = false;
	LsLineup mark;
	float nextMark = 0.0f;
	bool tap = false, tapHeld = false, nospread = false, pen = false, hits = false;
};

struct Flight
{
	EntityHandle<CBaseEntity> ent;
	int pl = 0, uid = 0, kind = 0;
	int hist = -1;				// (the history slot it's in, -1 a rethrow's)
	float nextSample = 0.0f, born = 0.0f;
	std::vector<Vector> samples;
	bool hasPred = false;
	Vector pred, src, vel;
	float dsrc = 0.0f, dvel = 0.0f;
	int how = 0;
	bool on = false;
};

struct Placed
{
	int uid = 0;
	bool on = false;
	Vector spot;
	float yaw = 0.0f, pitch = 0.0f;
	bool duck = false;
	int style = ST_HOLD, fight = 0, react = -1, pattern = 0, look = LOOK_STATIC;
	float width = 0.0f, speed = 250.0f;
	bool jump = false, crouch = false;
	// the moment
	int serial = -1;
	bool wasAlive = false;
	float settleUntil = 0.0f;	// (just put there: back on it if anything moved it)
	int phase = 0, dir = 1, counter = 0;
	float phaseUntil = 0.0f, offset = 0.0f, goalOffset = 0.0f;
	Vector goal, peekAt;
	float lookYaw = 0.0f, lookPitch = 0.0f, nextLook = 0.0f;
	float nextJump = 0.0f, crouchUntil = 0.0f, nextCrouch = 0.0f, nextPath = 0.0f, counterUntil = 0.0f, nextGun = 0.0f;
	bool jumpNow = false;
	// for the tests
	float maxDrift = 0.0f, maxOver = 0.0f, maxSide = 0.0f;
	int frames = 0, stanceOk = 0, shots = 0;
};

enum { SH_NONE, SH_WALK, SH_SETTLE, SH_AIM, SH_GO, SH_AIR, SH_OUT };

struct Show
{
	int uid = 0, state = SH_NONE;
	LsLineup l;
	bool natural = false;		// (a test throw: from its own hand, nothing put right)
	bool exact = true;
	float until = 0.0f, phaseAt = 0.0f, nextTry = 0.0f, pickAt = 0.0f;
	Vector to;
	bool letGo = false;
	float fuse = 1.45f;			// (the fuse that pops it on the same think as the saved one)
	Vector takeoff, dir;		// (a jump throw: where the jump starts, and the run-up's way)
	bool runup = false, jumped = false, jumpSent = false;
	float jumpAt = 0.0f;
};

Player s_pl[MAX_CLIENTS + 1];
Flight s_fl[MAX_FLIGHTS];
Placed s_pb[MAX_CLIENTS + 1];
Show s_sh[MAX_CLIENTS + 1];
std::deque<std::string> s_ev;
int s_serial = 0;
char s_map[64] = "";
bool s_anyPlaced = false, s_anyShow = false;
// the server's frame time: the last 128 frames' start times
double s_frameAt[128] = {};
int s_frames = 0;
struct Rethrow { int pl, uid, kind, hist; unsigned short ev; Vector src, vel; float fuse; };
// doors held open (ls_prac open) till the round ends: the door, the side it opens away from, its crush damage
struct HeldDoor { EntityHandle<CBaseEntity> door; EntityHandle<CBaseEntity> from; float dmg; };
std::vector<HeldDoor> s_doors;
int s_doorSerial = -1;
std::vector<Rethrow> s_queue;

int Uid(CBasePlayer *p)
{
	return p ? GETPLAYERUSERID(p->edict()) : 0;
}

CBasePlayer *PlayerArg(int i)
{
	int n = Q_atoi(CMD_ARGV(i));
	CBasePlayer *p = (n >= 1 && n <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(n) : nullptr;
	return UTIL_IsValidPlayer(p) ? p : nullptr;
}

Player &Of(CBasePlayer *p)
{
	int i = p->entindex();
	Player &pl = s_pl[i];
	int uid = Uid(p);
	if (pl.uid != uid)
	{
		pl = Player();
		pl.uid = uid;
	}
	return pl;
}

// (null: nothing set for that player)
Player *Has(const CBasePlayer *p)
{
	if (!p)
		return nullptr;
	int i = const_cast<CBasePlayer *>(p)->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	Player &pl = s_pl[i];
	return pl.uid && pl.uid == Uid(const_cast<CBasePlayer *>(p)) ? &pl : nullptr;
}

Placed *PlacedOf(const CBasePlayer *p)
{
	if (!s_anyPlaced || !p)
		return nullptr;
	int i = const_cast<CBasePlayer *>(p)->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	Placed &b = s_pb[i];
	return b.on && b.uid == Uid(const_cast<CBasePlayer *>(p)) ? &b : nullptr;
}

Show *ShowOf(const CBasePlayer *p)
{
	if (!s_anyShow || !p)
		return nullptr;
	int i = const_cast<CBasePlayer *>(p)->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	Show &s = s_sh[i];
	return s.state != SH_NONE && s.uid == Uid(const_cast<CBasePlayer *>(p)) ? &s : nullptr;
}

// (echo false: the answer is set, nothing is printed - ev's "none", asked ten times a second)
void AnswerEcho(bool echo, const char *fmt, va_list ap)
{
	char text[1024], out[1100];
	Q_vsnprintf(text, sizeof(text), fmt, ap);
	Q_snprintf(out, sizeof(out), "%d %s", ++s_serial, text);
	CVAR_SET_STRING("ls_prac_ev", out);
	if (echo)
		CONSOLE_ECHO("ls_prac: %s\n", text);
}

void Answer(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	AnswerEcho(true, fmt, ap);
	va_end(ap);
}

void AnswerQuiet(bool echo, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	AnswerEcho(echo, fmt, ap);
	va_end(ap);
}

void Event(const char *fmt, ...)
{
	char text[200];
	va_list ap;
	va_start(ap, fmt);
	Q_vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	if ((int)s_ev.size() >= MAX_EVENTS)
		s_ev.pop_front();
	s_ev.push_back(text);
}

// the server's frame time, measured (the flight's step is the engine's host_frametime)
float FrameTime()
{
	int n = Q_min(s_frames, 128) - 1;
	if (n < 8)
		return 0.01f;
	int last = (s_frames - 1) % 128, first = (s_frames - 1 - n) % 128;
	double dt = (s_frameAt[last] - s_frameAt[first]) / n;
	return dt > 0.0005 && dt < 0.1 ? float(dt) : 0.01f;
}

int HowOf(CBasePlayer *p)
{
	return !(p->pev->flags & FL_ONGROUND) ? HOW_JUMP : (p->pev->flags & FL_DUCKING) ? HOW_DUCK
		: p->pev->velocity.Make2D().IsLengthGreaterThan(100.0f) ? HOW_RUN : HOW_STAND;
}

// GoldSrc's AngleVectors forward
Vector Forward(float pitch, float yaw)
{
	double p = pitch * (M_PI / 180.0), y = yaw * (M_PI / 180.0);
	float sp = float(sin(p)), cp = float(cos(p)), sy = float(sin(y)), cy = float(cos(y));
	return Vector(cp * cy, cp * sy, -sp);
}

// The 1.6 throw (wpn_flashbang.cpp WeaponIdle): from a view and the thrower's eyes and speed
void ThrowFrom(const Vector &eyes, float vpitch, float vyaw, const Vector &pv, Vector *src, Vector *vel)
{
	float x = vpitch;
	if (x < 0)
		x = -10 + x * ((90 - 10) / 90.0);
	else
		x = -10 + x * ((90 + 10) / 90.0);
	float speed = (90.0f - x) * 6.0f;
	if (speed > 750.0f)
		speed = 750.0f;
	Vector f = Forward(x, vyaw);
	*src = eyes + f * 16;
	*vel = f * speed + pv;
}

// ---- the flight ------------------------------------------------------------------------------

struct Sim
{
	Vector pop;
	float secs = 0.0f;
	bool popped = false;
	int bounces = 0;
	std::vector<Vector> path;
};

void ClipVel(Vector &v, const Vector &n, float overbounce)
{
	float backoff = DotProduct(v, n) * overbounce;
	for (int i = 0; i < 3; i++)
	{
		float out = v[i] - n[i] * backoff;
		if (out > -0.1f && out < 0.1f)
			out = 0.0f;
		v[i] = out;
	}
}

void CheckVel(Vector &v)
{
	float m = g_psv_maxvelocity ? g_psv_maxvelocity->value : 2000.0f;
	for (int i = 0; i < 3; i++)
		v[i] = clamp(float(v[i]), -m, m);
}

// SV_Physics_Bounce for a grenade, frame by frame, from its spawn at spawnTime
bool Simulate(int kind, const Vector &src, const Vector &vel, float spawnTime, edict_t *owner, Sim *out, int keepPath = 0, float fuse = 1.5f)
{
	const float grav = kind == WEAPON_HEGRENADE ? 0.55f : 0.5f;
	const float fric = kind == WEAPON_HEGRENADE ? 0.7f : 0.8f;
	const float svg = g_psv_gravity ? g_psv_gravity->value : 800.0f;
	const float maxvel = g_psv_maxvelocity ? g_psv_maxvelocity->value : 2000.0f;
	const bool smoke = kind == WEAPON_SMOKEGRENADE;
	const float dt = FrameTime();
	Vector o = src, v = vel;
	bool onground = false, ground = false, groundClient = false, detonate = false;
	int bounces = 0;
	float nextthink = spawnTime + 0.1f, dmgtime = spawnTime + fuse;
	double ft = spawnTime;
	int most = int((smoke ? 30.0f : 4.0f) / dt);
	if (keepPath)
		out->path.push_back(o);

	// (a grenade that touches a see-through breakable - a vent grate, a window - breaks it: the
	// breakable's BreakTouch. Its own BounceTouch has already turned it round at twice the speed, and the
	// clip after turns it back on through the gap: from then on the flight goes through where it was)
	std::vector<edict_t *> broke;
	auto trace = [&](const Vector &a, const Vector &b, TraceResult *tr) {
		UTIL_TraceLine(a, b, dont_ignore_monsters, owner, tr);
		for (int k = 0; k < 4 && tr->pHit && std::find(broke.begin(), broke.end(), tr->pHit) != broke.end(); k++)
		{
			float f = tr->flFraction;
			edict_t *gone = tr->pHit;
			Vector from = tr->vecEndPos;
			UTIL_TraceLine(from, b, dont_ignore_monsters, gone, tr);
			tr->flFraction = f + (1.0f - f) * tr->flFraction;
			tr->fStartSolid = tr->fAllSolid = 0;
		}
	};
	auto touch = [&](TraceResult &tr) {
		CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
		if (pHit && FClassnameIs(pHit->pev, "func_breakable") && pHit->pev->rendermode != kRenderNormal)
		{
			if (pHit->pev->solid != SOLID_NOT && std::find(broke.begin(), broke.end(), tr.pHit) == broke.end())
				broke.push_back(tr.pHit);
			v = v * -2.0f;
			return;
		}
		if (onground)
			v = v * 0.8f;
		else
		{
			if (bounces >= 10)
			{
				ground = true;
				groundClient = false;
				onground = true;
				v = g_vecZero;
			}
			bounces++;
		}
	};

	for (int k = 0; k < most; k++)
	{
		// the think, before the move
		if (nextthink > 0.0f && nextthink <= ft + dt)
		{
			float tt = nextthink < ft ? float(ft) : nextthink;
			if (detonate)
			{
				out->pop = o;
				out->secs = tt - spawnTime;
				out->popped = true;
				out->bounces = bounces;
				if (keepPath)
					out->path.push_back(o);
				return true;
			}
			if (v.IsLengthGreaterThan(maxvel))
				v = v.Normalize() * maxvel;
			for (int i = 0; i < 3; i++)
				if (o[i] >= 4096.0f || o[i] <= -4096.0f || v[i] > maxvel || v[i] < -maxvel)
					return false;	// (out of the world: removed)
			if (smoke && onground)
				v = v * 0.95f;
			nextthink = tt + 0.1f;
			if (dmgtime <= tt && (!smoke || onground))
				detonate = true;
			int c = POINT_CONTENTS(o + Vector(0, 0, 1));
			if (c <= CONTENTS_WATER && c > CONTENTS_TRANSLUCENT)
				v = v * 0.5f;
		}
		// the move
		if (v.z > 0.0f || !ground || groundClient)
			onground = false;
		if (onground && v == g_vecZero)
		{
			ft += dt;
			continue;
		}
		CheckVel(v);
		v.z -= grav * svg * dt;
		CheckVel(v);
		Vector move = v * dt;
		TraceResult tr;
		trace(o, o + move, &tr);
		if (tr.flFraction != 0.0f)
			o = tr.vecEndPos;
		if (tr.flFraction < 1.0f || tr.fStartSolid)
			touch(tr);
		CheckVel(v);
		ft += dt;
		if (tr.fAllSolid)
		{
			v = g_vecZero;
			continue;
		}
		if (tr.flFraction == 1.0f)
		{
			if (keepPath)
				out->path.push_back(o);
			continue;
		}
		ClipVel(v, tr.vecPlaneNormal, 2.0f - fric);
		if (tr.vecPlaneNormal.z > 0.7f)
		{
			CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			bool client = pHit && (pHit->pev->flags & (FL_MONSTER | FL_CLIENT));
			if (v.z < svg * dt)
			{
				onground = true;
				v.z = 0.0f;
				ground = true;
				groundClient = client;
			}
			if (DotProduct(v, v) < 900.0f)
			{
				onground = true;
				ground = true;
				groundClient = client;
				v = g_vecZero;
			}
			else
			{
				float scale = (1.0f - tr.flFraction) * dt * 0.9f;
				TraceResult tr2;
				trace(o, o + v * scale, &tr2);
				if (tr2.flFraction != 0.0f)
					o = tr2.vecEndPos;
				if (tr2.flFraction < 1.0f || tr2.fStartSolid)
					touch(tr2);
			}
		}
		if (keepPath)
			out->path.push_back(o);
	}
	return false;
}

// ---- drawing (to one player, unreliable; gm_trail's limits) ------------------------------------

void Beam(CBasePlayer *to, const Vector &a, const Vector &b, int life, int width, int r, int g, int bl, int bright)
{
	MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, SVC_TEMPENTITY, nullptr, to->pev);
		WRITE_BYTE(TE_BEAMPOINTS);
		WRITE_COORD(a.x);
		WRITE_COORD(a.y);
		WRITE_COORD(a.z);
		WRITE_COORD(b.x);
		WRITE_COORD(b.y);
		WRITE_COORD(b.z);
		WRITE_SHORT(g_sModelIndexLaser);
		WRITE_BYTE(0);
		WRITE_BYTE(0);
		WRITE_BYTE(clamp(life, 1, 255));
		WRITE_BYTE(width);
		WRITE_BYTE(0);
		WRITE_BYTE(r);
		WRITE_BYTE(g);
		WRITE_BYTE(bl);
		WRITE_BYTE(bright);
		WRITE_BYTE(0);
	MESSAGE_END();
}

void Glow(CBasePlayer *to, const Vector &at, int life, int scale, int bright)
{
	MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, SVC_TEMPENTITY, nullptr, to->pev);
		WRITE_BYTE(TE_GLOWSPRITE);
		WRITE_COORD(at.x);
		WRITE_COORD(at.y);
		WRITE_COORD(at.z);
		WRITE_SHORT(g_sModelIndexLaserDot);
		WRITE_BYTE(clamp(life, 1, 255));
		WRITE_BYTE(clamp(scale, 1, 255));
		WRITE_BYTE(bright);
	MESSAGE_END();
}

void KindColor(int kind, int *r, int *g, int *b)
{
	if (kind == WEAPON_HEGRENADE)
		*r = 255, *g = 90, *b = 60;
	else if (kind == WEAPON_SMOKEGRENADE)
		*r = 120, *g = 255, *b = 140;
	else
		*r = 235, *g = 235, *b = 255;
}

// A path cut to at most `most` points: the ends, then whichever point is furthest off the line so far
std::vector<Vector> Simplify(const std::vector<Vector> &pts, int most)
{
	std::vector<Vector> out;
	if (pts.size() < 2)
		return pts;
	std::vector<int> keep = { 0, int(pts.size()) - 1 };
	while ((int)keep.size() < most)
	{
		float best = 1.0f;
		int bi = -1, at = -1;
		for (size_t k = 0; k + 1 < keep.size(); k++)
		{
			const Vector &a = pts[keep[k]], &b = pts[keep[k + 1]];
			Vector ab = b - a;
			float len2 = DotProduct(ab, ab);
			for (int j = keep[k] + 1; j < keep[k + 1]; j++)
			{
				Vector ap = pts[j] - a;
				float t = len2 > 0.0f ? clamp(DotProduct(ap, ab) / len2, 0.0f, 1.0f) : 0.0f;
				float d = (pts[j] - (a + ab * t)).Length();
				if (d > best)
				{
					best = d;
					bi = j;
					at = int(k) + 1;
				}
			}
		}
		if (bi < 0)
			break;
		keep.insert(keep.begin() + at, bi);
	}
	for (int k : keep)
		out.push_back(pts[k]);
	return out;
}

// A ring on the floor (segments, every other one left out for a dashed one)
void Ring(CBasePlayer *to, const Vector &c, float radius, int segs, bool dashed, int life, int r, int g, int b)
{
	for (int k = 0; k < segs; k++)
	{
		if (dashed && (k & 1))
			continue;
		float a0 = float(k) / segs * 2.0f * float(M_PI), a1 = float(k + 1) / segs * 2.0f * float(M_PI);
		Beam(to, c + Vector(cosf(a0) * radius, sinf(a0) * radius, 0), c + Vector(cosf(a1) * radius, sinf(a1) * radius, 0), life, 3, r, g, b, 200);
	}
}

Vector Floor(const Vector &at, float down = 512.0f)
{
	TraceResult tr;
	UTIL_TraceLine(at + Vector(0, 0, 2), at - Vector(0, 0, down), ignore_monsters, nullptr, &tr);
	return tr.vecEndPos + Vector(0, 0, 2);
}

void DrawPreview(CBasePlayer *p, int kind)
{
	Vector src, vel;
	ThrowFrom(p->pev->origin + p->pev->view_ofs, float(p->pev->v_angle.x + p->pev->punchangle.x), float(p->pev->v_angle.y + p->pev->punchangle.y),
		p->pev->velocity, &src, &vel);
	Sim sim;
	Simulate(kind, src, vel, gpGlobals->time, p->edict(), &sim, 1);
	if (sim.path.size() < 2)
		return;
	int r, g, b;
	KindColor(kind, &r, &g, &b);
	std::vector<Vector> pts = Simplify(sim.path, 23);
	// (dashes: each piece a little short of its ends)
	for (size_t k = 0; k + 1 < pts.size(); k++)
	{
		Vector a = pts[k], c = pts[k + 1], d = c - a;
		Beam(p, a + d * 0.12f, c - d * 0.12f, 2, 4, r, g, b, 190);
	}
	Vector end = sim.popped ? sim.pop : sim.path.back();
	Beam(p, end - Vector(10, 0, 0), end + Vector(10, 0, 0), 2, 6, r, g, b, 255);
	Beam(p, end - Vector(0, 10, 0), end + Vector(0, 10, 0), 2, 6, r, g, b, 255);
}

void DrawMark(CBasePlayer *p, const LsLineup &l)
{
	const int life = 21;
	// where to stand: a ring under its feet
	Vector feet = Floor(l.at, 80.0f);
	Ring(p, feet, 14.0f, 8, false, life, 80, 200, 255);
	// where to aim: a dot along the saved view, on the first thing it meets
	float eye = l.how == HOW_DUCK ? 12.0f : 17.0f;
	Vector eyes = l.at + Vector(0, 0, eye);
	Vector f = Forward(l.pitch, l.yaw);
	TraceResult tr;
	UTIL_TraceLine(eyes, eyes + f * 2048.0f, ignore_monsters, p->edict(), &tr);
	float d = tr.flFraction < 1.0f ? (tr.vecEndPos - eyes).Length() - 4.0f : 400.0f;
	Glow(p, eyes + f * d, life, clamp(int(d / 60.0f), 2, 30), 220);
	// where it lands: a dashed ring of its radius (and a post up to a burst in the air)
	int r, g, b;
	KindColor(l.kind, &r, &g, &b);
	Vector floor = Floor(l.land, 600.0f);
	Ring(p, floor, l.r > 0.0f ? l.r : 64.0f, 16, true, life, r, g, b);
	if (l.land.z - floor.z > 24.0f)
		Beam(p, floor, l.land, life, 2, r, g, b, 150);
}

void SendTrail(CBasePlayer *p, Flight &f, const Vector &pop, float secs)
{
	f.samples.push_back(pop);
	std::vector<Vector> pts = Simplify(f.samples, 31);
	int r, g, b;
	KindColor(f.kind, &r, &g, &b);
	int life = clamp(int(secs * 10.0f + 0.5f), 1, 255);
	for (size_t k = 0; k + 1 < pts.size(); k++)
		Beam(p, pts[k], pts[k + 1], life, 3, r, g, b, 200);
}

// ---- the history and the flights ---------------------------------------------------------------

Throw *HistAt(Player &pl, int n)
{
	if (n < 0 || n >= pl.count)
		return nullptr;
	int k = (pl.head - 1 - n + HIST * 2) % HIST;
	return &pl.hist[k];
}

Flight *NewFlight()
{
	for (Flight &f : s_fl)
		if (!f.on || !(CBaseEntity *)f.ent)
		{
			f = Flight();
			f.on = true;
			return &f;
		}
	return nullptr;
}

void Track(CBasePlayer *p, CBaseEntity *pGrenade, int kind, int hist)
{
	Flight *f = pGrenade ? NewFlight() : nullptr;
	if (!f)
		return;
	f->ent = pGrenade;
	f->pl = p->entindex();
	f->uid = Uid(p);
	f->kind = kind;
	f->hist = hist;
	f->born = gpGlobals->time;
	f->nextSample = gpGlobals->time;
	f->samples.reserve(64);
}

CGrenade *Spawn(CBasePlayer *p, int kind, const Vector &src, const Vector &vel, unsigned short ev, float fuse)
{
	switch (kind)
	{
	case WEAPON_HEGRENADE: return CGrenade::ShootTimed2(p->pev, src, vel, fuse, p->m_iTeam, ev);
	case WEAPON_FLASHBANG: return CGrenade::ShootTimed(p->pev, src, vel, fuse);
	case WEAPON_SMOKEGRENADE: return CGrenade::ShootSmokeGrenade(p->pev, src, vel, fuse, ev);
	}
	return nullptr;
}

// The fuse is 1.5 s, looked at on the grenade's 0.1 s thinks and set off on the think after: the
// thinks' float sums fall either side of it, so the same throw pops at 1.6 s or at 1.7 s (and a
// rolling one 20 u further) depending on when it's thrown. A rethrow takes the coin out: a fuse half a
// think before the think the saved one was looked at on pops it on the same think every time.
float FuseFor(float secs)
{
	int k = secs > 0.0f ? int(secs * 10.0f + 0.5f) : 16;
	return clamp((k - 1) * 0.1f - 0.05f, 0.95f, 2.95f);
}

// a lineup with no flight time saved: whichever of the two pops comes down nearer its saved landing
float FuseNear(int kind, const Vector &src, const Vector &vel, const Vector &land, edict_t *owner)
{
	if (land.IsZero())
		return FuseFor(0.0f);
	float best = FuseFor(1.6f), bd = 1e18f;
	for (float secs : { 1.6f, 1.7f })
	{
		Sim sim;
		if (!Simulate(kind, src, vel, gpGlobals->time, owner, &sim, 0, FuseFor(secs)))
			continue;
		float d = (sim.pop - land).LengthSquared();
		if (d < bd)
		{
			bd = d;
			best = FuseFor(secs);
		}
	}
	return best;
}

// the weapons' own explosion events (an HE's and a smoke's effects come from them)
unsigned short EventFor(CBasePlayer *p, int kind)
{
	Player *pl = Has(p);
	for (int n = 0; pl && n < pl->count; n++)
	{
		Throw *t = HistAt(*pl, n);
		if (t->kind == kind && t->ev)
			return t->ev;
	}
	if (kind == WEAPON_HEGRENADE)
		return PRECACHE_EVENT(1, "events/createexplo.sc");
	if (kind == WEAPON_SMOKEGRENADE)
		return PRECACHE_EVENT(1, "events/createsmoke.sc");
	return 0;
}

// ---- placed bots ---------------------------------------------------------------------------------

CBasePlayer *NearestHuman(CBasePlayer *me)
{
	CBasePlayer *best = nullptr;
	float bd = 1e18f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || p == me || p->IsBot() || !p->IsAlive() || (p->m_iTeam != CT && p->m_iTeam != TERRORIST))
			continue;
		float d = (p->pev->origin - me->pev->origin).LengthSquared();
		if (d < bd)
		{
			bd = d;
			best = p;
		}
	}
	return best;
}

bool Sees(const Vector &from, CBasePlayer *p, edict_t *skip)
{
	TraceResult tr;
	UTIL_TraceLine(from, p->pev->origin + p->pev->view_ofs, ignore_monsters, skip, &tr);
	return tr.flFraction >= 1.0f;
}

// The spot under a point: where a standing (or crouched) player's origin goes. A point given a little
// in the floor or a slope - or a floor height - is lifted out first, the least it takes, then put down
// on what's under it (a trace from well above landed on top of a car or a box beside the spot). A
// point in a wall: the nearest free place beside it (a few units), not left stuck in it.
Vector StandAt(const Vector &at, edict_t *skip, bool duck = false)
{
	int hull = duck ? head_hull : human_hull;
	// (a step's height up first, the nearest place sideways; only then higher - onto a ledge or a rail)
	for (int pass = 0; pass < 2; pass++)
	for (float r = 0.0f; r <= 32.0f; r += 4.0f)
	{
		int dirs = r > 0.0f ? 8 : 1;
		for (int k = 0; k < dirs; k++)
		{
			float ang = k * (float(M_PI) / 4.0f);
			Vector base = at + Vector(cosf(ang) * r, sinf(ang) * r, 0.0f);
			for (float up = pass ? 20.0f : 0.0f; up <= (pass ? 40.0f : 18.0f); up += 2.0f)
			{
				Vector p = base + Vector(0, 0, up);
				TraceResult tr;
				UTIL_TraceHull(p, p, ignore_monsters, hull, skip, &tr);
				if (tr.fStartSolid || tr.fAllSolid)
					continue;
				UTIL_TraceHull(p, p - Vector(0, 0, 80.0f + up), ignore_monsters, hull, skip, &tr);
				return (tr.fStartSolid || tr.fAllSolid) ? p : tr.vecEndPos;
			}
		}
	}
	// (no room to stand anywhere near: crouched, if that fits)
	return duck ? at : StandAt(at - Vector(0, 0, 18), skip, true);
}

void Teleport(CBasePlayer *p, const Vector &origin, float pitch, float yaw, bool duck)
{
	if (duck)
	{
		p->pev->flags |= FL_DUCKING;
		p->pev->view_ofs = VEC_DUCK_VIEW;
		UTIL_SetSize(p->pev, VEC_DUCK_HULL_MIN, VEC_DUCK_HULL_MAX);
		UTIL_SetOrigin(p->pev, origin);
	}
	else
		UTIL_SetOrigin(p->pev, origin);
	p->pev->velocity = g_vecZero;
	p->pev->basevelocity = g_vecZero;
	p->pev->v_angle = Vector(pitch, yaw, 0);
	p->pev->angles = Vector(-pitch / 3.0f, yaw, 0);
	p->pev->punchangle = g_vecZero;
	p->pev->fixangle = 1;
	if (p->IsBot())
	{
		CCSBot *b = static_cast<CCSBot *>(p);
		b->SetLookAngles(yaw, pitch);
		b->DestroyPath();
		b->ResetStuckMonitor();
	}
}

void PutBack(CBasePlayer *p, Placed &b)
{
	Teleport(p, b.spot, b.pitch, b.yaw, b.duck);
	b.settleUntil = gpGlobals->time + 1.0f;
	b.phase = 0;
	b.phaseUntil = gpGlobals->time + RANDOM_FLOAT(0.3f, 1.2f);
	b.offset = b.goalOffset = 0.0f;
	b.goal = b.spot;
	b.serial = LsRoundSerial();
}

// ADAD rhythms: strafe seconds and stop seconds (min, max)
const float s_rhythm[6][4] = {
	{ 0.15f, 0.70f, 0.10f, 0.60f },		// 0 random
	{ 0.20f, 0.25f, 0.15f, 0.20f },		// 1 quick taps
	{ 0.35f, 0.45f, 0.25f, 0.35f },		// 2 even steps
	{ 0.60f, 0.80f, 0.30f, 0.50f },		// 3 long ones
	{ 0.25f, 0.35f, 0.00f, 0.05f },		// 4 ADAD with no stop
	{ 0.40f, 0.60f, 0.70f, 1.00f },		// 5 a strafe and a hold
};

Vector Right(float yaw)
{
	float y = yaw * float(M_PI) / 180.0f;
	return Vector(sinf(y), -cosf(y), 0.0f);
}

// a world-space wish (2D) as the bot's keys for its current view
void Keys(CBasePlayer *me, const Vector &wish, float *forward, float *strafe, unsigned short *buttons)
{
	float y = float(me->pev->v_angle.y) * float(M_PI) / 180.0f;
	Vector f(cosf(y), sinf(y), 0.0f), r(sinf(y), -cosf(y), 0.0f);
	*forward = DotProduct(wish, f);
	*strafe = DotProduct(wish, r);
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
	if (*forward > 1.0f)
		*buttons |= IN_FORWARD;
	else if (*forward < -1.0f)
		*buttons |= IN_BACK;
	if (*strafe > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (*strafe < -1.0f)
		*buttons |= IN_MOVELEFT;
}

// toward a point: full speed far off, easing in, nothing once there
Vector Toward(CBasePlayer *me, const Vector &goal, float top)
{
	Vector d = goal - me->pev->origin;
	d.z = 0.0f;
	float len = d.Length();
	if (len < 1.5f)
		return g_vecZero;
	float want = Q_min(top, len * 7.0f + 15.0f);
	// (braking: what it's already doing toward it counts)
	Vector v = me->pev->velocity;
	v.z = 0.0f;
	float toward = DotProduct(v, d) / len;
	if (toward > want + 60.0f)
		return d * (-top / len);
	return d * (want / len);
}

// Duck held down. The game's duck starts on a press only: a player stood up while the key stays down
// (a respawn, a new round, a teleport) stays standing for good. So when it's standing with the key
// already down, the key goes up for a frame and comes down again - a fresh press, as a person would.
float s_duckPress[MAX_CLIENTS + 1];
void HoldDuck(CBasePlayer *me, unsigned short *buttons)
{
	int i = me->entindex();
	float now = gpGlobals->time;
	bool down = (me->pev->oldbuttons & IN_DUCK) != 0;
	if (!(me->pev->flags & FL_DUCKING) && down && now - s_duckPress[i] > 0.6f)
	{
		*buttons &= ~IN_DUCK;
		s_duckPress[i] = now;		// (down again next frame)
		return;
	}
	if (!down && !(me->pev->flags & FL_DUCKING))
		s_duckPress[i] = now;
	*buttons |= IN_DUCK;
}

} // namespace

// ---- the game's hooks ------------------------------------------------------------------------

void LsPracRegister()
{
	CVAR_REGISTER(&cv_bot_ls_practice);
	CVAR_REGISTER(&cv_ls_prac_ver);
	CVAR_REGISTER(&cv_ls_prac_ev);
	CVAR_REGISTER(&cv_ls_prac_test);
}

bool LsPracOn()
{
	return LS_PRAC;
}

void LsPracMapStart()
{
	for (int i = 0; i <= MAX_CLIENTS; i++)
	{
		s_pl[i] = Player();
		s_pb[i] = Placed();
		s_sh[i] = Show();
	}
	for (Flight &f : s_fl)
		f = Flight();
	s_ev.clear();
	s_queue.clear();
	s_doors.clear();
	s_doorSerial = -1;
	s_anyPlaced = s_anyShow = false;
	s_frames = 0;
	Q_strlcpy(s_map, gpGlobals->mapname ? STRING(gpGlobals->mapname) : "");
}

// Before the grenade's made: a shown lineup leaves with its saved start point and speed (error 0)
void LsPracThrow(CBasePlayer *pPlayer, int kind, Vector *src, Vector *vel)
{
	Show *s = ShowOf(pPlayer);
	if (!s || s->natural || s->l.kind != kind || s->state < SH_AIM)
		return;
	if (s->l.hasSrc)
		*src = s->l.src;	// (with rel= and no src=: worked out in CmdShow)
	*vel = s->l.vel;
}

void LsPracThrown(CBasePlayer *pPlayer, int kind, const Vector &src, const Vector &vel, unsigned short usEvent, CBaseEntity *pGrenade)
{
	int i = pPlayer->entindex();
	if (i < 1 || i > MAX_CLIENTS || !IsNade(kind))
		return;
	Player &pl = Of(pPlayer);
	Throw &t = pl.hist[pl.head];
	t = Throw();
	t.kind = kind;
	t.ev = usEvent;
	t.src = src;
	t.vel = vel;
	t.at = pPlayer->pev->origin;
	t.pv = pPlayer->pev->velocity;
	t.pitch = float(pPlayer->pev->v_angle.x + pPlayer->pev->punchangle.x);
	t.yaw = NormalizeAngle(float(pPlayer->pev->v_angle.y + pPlayer->pev->punchangle.y));
	t.how = HowOf(pPlayer);
	t.time = gpGlobals->time;
	int slot = pl.head;
	pl.head = (pl.head + 1) % HIST;
	pl.count = Q_min(pl.count + 1, HIST);
	Track(pPlayer, pGrenade, kind, slot);

	Show *s = ShowOf(pPlayer);
	if (s && s->state >= SH_AIM && s->l.kind == kind)
	{
		if (!s->natural && pGrenade)
			pGrenade->pev->dmgtime = gpGlobals->time + s->fuse;
		if (!s->natural)
			Event("shown %d %d", i, s->l.id);
		s->state = SH_NONE;
		static_cast<CCSBot *>(pPlayer)->LsPracNadeClear();
	}

	// (bench: what the preview would have said, from this player's view and speed this frame)
	if (cv_ls_prac_test.value > 0.0f && pGrenade)
	{
		for (Flight &f : s_fl)
		{
			if (!f.on || (CBaseEntity *)f.ent != pGrenade)
				continue;
			Vector psrc, pvel;
			ThrowFrom(pPlayer->pev->origin + pPlayer->pev->view_ofs, t.pitch, float(pPlayer->pev->v_angle.y + pPlayer->pev->punchangle.y), t.pv, &psrc, &pvel);
			Sim sim;
			if (Simulate(kind, psrc, pvel, gpGlobals->time, pPlayer->edict(), &sim))
			{
				f.hasPred = true;
				f.pred = sim.pop;
			}
			f.dsrc = (psrc - src).Length();
			f.dvel = (pvel - vel).Length();
			f.how = t.how;
			f.src = src;
			f.vel = vel;
		}
	}
}

// A grenade going off: where (before it moves), told to the thrower, drawn, kept
void LsPracPop(CBaseEntity *pGrenade)
{
	Vector at = pGrenade->pev->origin;
	LsPlansPopped(pGrenade, at);
	for (Flight &f : s_fl)
	{
		if (!f.on || (CBaseEntity *)f.ent != pGrenade)
			continue;
		f.on = false;
		CBasePlayer *p = UTIL_PlayerByIndex(f.pl);
		bool same = UTIL_IsValidPlayer(p) && Uid(p) == f.uid;
		Player *pl = same ? Has(p) : nullptr;
		if (pl && f.hist >= 0 && f.hist < HIST)
		{
			pl->hist[f.hist].land = at;
			pl->hist[f.hist].landed = true;
			pl->hist[f.hist].secs = gpGlobals->time - f.born;
		}
		float dist = -1.0f;
		if (pl && pl->marked && pl->mark.kind == f.kind)
			dist = (at - pl->mark.land).Length();
		Event("land %d %s %.0f %.0f %.0f %.0f", f.pl, Kind(f.kind), at.x, at.y, at.z, dist);
		if (pl && pl->trail > 0.0f && !p->IsBot())
			SendTrail(p, f, at, pl->trail);
		if (f.hasPred)
		{
			char line[400];
			Q_snprintf(line, sizeof(line), "LS_PRAC_MATCH kind=%s how=%s err=%.2f pred=%.1f,%.1f,%.1f real=%.1f,%.1f,%.1f dsrc=%.3f dvel=%.3f secs=%.2f src=%.2f,%.2f,%.2f vel=%.2f,%.2f,%.2f dt=%.5f\n",
				Kind(f.kind), s_how[f.how], (at - f.pred).Length(), f.pred.x, f.pred.y, f.pred.z, at.x, at.y, at.z, f.dsrc, f.dvel,
				gpGlobals->time - f.born, f.src.x, f.src.y, f.src.z, f.vel.x, f.vel.y, f.vel.z, FrameTime());
			UTIL_LogPrintf("%s", line);
			SERVER_PRINT(line);
		}
		return;
	}
}

void LsPracBlind(CBasePlayer *pPlayer, entvars_t *pevAttacker, float fadeTime, float fadeHold, int alpha)
{
	CBaseEntity *by = pevAttacker ? CBaseEntity::Instance(pevAttacker) : nullptr;
	int byIndex = by && by->IsPlayer() ? by->entindex() : 0;
	float secs = Q_max(fadeTime * 0.33f, fadeHold);
	Event("flash %d %d %d %d", byIndex, pPlayer->entindex(), int(secs * 10.0f + 0.5f), alpha >= 255 ? 1 : 0);
}

float LsPracSpread(CBaseEntity *pShooter, float spread)
{
	if (!pShooter->IsPlayer())
		return spread;
	CBasePlayer *p = static_cast<CBasePlayer *>(pShooter);
	if (Placed *b = PlacedOf(p))
		b->shots++;
	Player *pl = Has(p);
	return pl && pl->nospread ? 0.0f : spread;
}

void LsPracPen(CBaseEntity *pShooter, char tex, int damage, int damageWas)
{
	if (!pShooter->IsPlayer())
		return;
	Player *pl = Has(static_cast<CBasePlayer *>(pShooter));
	if (!pl || !pl->pen || damageWas <= 0)
		return;
	char m = (tex >= 'A' && tex <= 'Z') ? tex : '-';
	Event("pen %d %c %d", pShooter->entindex(), m, int(100.0f * damage / damageWas + 0.5f));
}

void LsPracHit(CBasePlayer *pVictim, entvars_t *pevAttacker, int hitgroup, float damage)
{
	CBaseEntity *a = pevAttacker ? CBaseEntity::Instance(pevAttacker) : nullptr;
	if (!a || !a->IsPlayer() || !pVictim->IsBot())
		return;
	Player *pl = Has(static_cast<CBasePlayer *>(a));
	if (!pl || !pl->hits)
		return;
	Event("hit %d %d %d %.0f %.0f", a->entindex(), pVictim->entindex(), hitgroup, damage, float((pVictim->pev->origin - a->pev->origin).Length()));
}

bool LsPracTapHeld(CBasePlayer *pPlayer)
{
	Player *pl = Has(pPlayer);
	return pl && pl->tap && pl->tapHeld;
}

void LsPracTapFired(CBasePlayer *pPlayer)
{
	Player *pl = Has(pPlayer);
	if (pl && pl->tap)
		pl->tapHeld = true;
}

void LsPracTapUp(CBasePlayer *pPlayer)
{
	Player *pl = Has(pPlayer);
	if (pl)
		pl->tapHeld = false;
}

int LsPracThreat(const CBasePlayer *me, const CBasePlayer *pPlayer)
{
	// (a bot showing a lineup is busy with it: a fight would take the grenade out of its hand)
	if (ShowOf(me))
		return 1;
	Placed *b = PlacedOf(me);
	return b && !b->fight ? 1 : 0;
}

bool LsPracHolding(const CBasePlayer *me)
{
	return PlacedOf(me) != nullptr;
}

bool LsPracFightsBack(const CBasePlayer *me)
{
	Placed *b = PlacedOf(me);
	return b && b->fight;
}

float LsPracReaction(const CBasePlayer *me, float reaction)
{
	Placed *b = PlacedOf(me);
	return b && b->react >= 0 ? b->react / 1000.0f : reaction;
}

void LsPracDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!s_anyPlaced && !s_anyShow)
		return;
	static_cast<CCSBot *>(bot)->LsPracDriveMe(forward, strafe, buttons);
}

// ---- the bot's side ------------------------------------------------------------------------------

void CCSBot::LsPracDriveMe(float *forward, float *strafe, unsigned short *buttons)
{
	if (!IsAlive())
		return;
	float now = gpGlobals->time;
	if (Show *s = ShowOf(this))
	{
		*buttons &= ~(IN_JUMP | IN_DUCK);
		Vector wish = g_vecZero;
		if (s->state == SH_SETTLE || (s->state == SH_AIM && !s->natural))
			wish = Toward(this, s->to, (s->to - pev->origin).Length2D() > 70.0f ? 250.0f : 120.0f);
		else if (s->state == SH_GO && s->l.how == HOW_RUN)
		{
			Vector dir = s->l.pv.Make2D().IsLengthGreaterThan(1.0f) ? Vector(s->l.pv.x, s->l.pv.y, 0).Normalize() : Forward(0, s->l.yaw);
			wish = dir * 250.0f;
		}
		else if (s->state >= SH_GO && s->natural && s->l.how == HOW_RUN)
			wish = Forward(0, s->l.yaw) * 250.0f;
		else if (s->state >= SH_GO && s->l.how == HOW_JUMP && s->runup)
			wish = s->dir * 250.0f;
		if (s->state >= SH_SETTLE && s->state != SH_WALK)
			Keys(this, wish, forward, strafe, buttons);
		if (s->l.how == HOW_DUCK && s->state >= SH_AIM)
			HoldDuck(this, buttons);
		if (s->l.how == HOW_JUMP && s->state == SH_GO)
		{
			bool ground = (pev->flags & FL_ONGROUND) != 0;
			// (in the air after its jump - not off a bump on the run-up)
			if (s->jumpSent && !ground)
				s->jumped = true;
			// (off the ground at the jump's start: at once standing, at the take-off spot after a run-up)
			bool go = !s->runup ? now - s->phaseAt < 0.3f
				: s->natural ? now - s->phaseAt > 0.45f
				: DotProduct(pev->origin - s->takeoff, s->dir) > -8.0f || now - s->phaseAt > 1.2f;
			// (held a tenth of a second - a bot's frame can pass without a move - and pressed again if
			// it's still on the ground a moment later)
			if (ground && !s->jumped && go && (!s->jumpSent || now - s->jumpAt > 0.35f))
			{
				s->jumpSent = true;
				s->jumpAt = now;
			}
			if (s->jumpSent && !s->jumped && now - s->jumpAt < 0.1f)
				*buttons |= IN_JUMP;
		}
		return;
	}
	Placed *b = PlacedOf(this);
	if (!b)
		return;
	bool fighting = b->fight && IsEnemyVisible() && GetEnemy();
	if (!b->fight)
		*buttons &= ~(IN_ATTACK | IN_ATTACK2);
	*buttons &= ~IN_JUMP;
	// stance: its own, or a random crouch now and then
	bool duck = b->duck || (b->crouch && now < b->crouchUntil);
	if (duck)
		HoldDuck(this, buttons);
	else
		*buttons &= ~IN_DUCK;
	if (b->jumpNow && (pev->flags & FL_ONGROUND))
	{
		*buttons |= IN_JUMP;
		b->jumpNow = false;
	}
	Vector v = pev->velocity;
	v.z = 0.0f;
	Vector wish = g_vecZero;
	float top = clamp(b->speed, 50.0f, 250.0f);
	switch (b->style)
	{
	case ST_HOLD:
		wish = Toward(this, b->spot, 120.0f);
		break;
	case ST_STRAFE:
	{
		Vector axis = Right(b->yaw);
		float off = DotProduct(pev->origin - b->spot, axis);
		b->offset = off;
		Vector onLine = b->spot + axis * off;
		// (and back onto its line if pushed off it)
		Vector side = Toward(this, onLine, 120.0f);
		if (b->phase == 1)
		{
			float left = (b->goalOffset - off) * b->dir;
			if (left <= Q_max(6.0f, float(v.Length()) * 0.06f) || now >= b->phaseUntil)
			{
				// a stop: a tap the other way when it's quick, as people do
				b->phase = 2;
				// (held till it's about stopped, a tenth of a second at most - a person's counter-strafe)
				b->counter = Q_fabs(DotProduct(v, axis)) > 140.0f ? 1 : 0;
				b->counterUntil = now + 0.1f;
				const float *rh = s_rhythm[clamp(b->pattern, 0, 5)];
				float stop = RANDOM_FLOAT(rh[2], rh[3]);
				if (fighting)
					stop = Q_max(stop, RANDOM_FLOAT(0.35f, 0.7f));
				b->phaseUntil = now + stop;
			}
			else
				wish = axis * (top * b->dir) + side;
		}
		if (b->phase == 2)
		{
			if (b->counter > 0 && DotProduct(v, axis) * b->dir > 40.0f && now < b->counterUntil)
				wish = axis * (-top * b->dir);
			else
				wish = side;
			if (now >= b->phaseUntil)
			{
				// the next strafe: mostly the other way, never past the ends
				const float *rh = s_rhythm[clamp(b->pattern, 0, 5)];
				float secs = RANDOM_FLOAT(rh[0], rh[1]);
				float half = Q_max(b->width * 0.5f, 8.0f);
				int d = (b->pattern == 0 && RANDOM_LONG(0, 9) < 3) ? b->dir : -b->dir;
				float go = top * secs * 0.85f;
				if (off + d * go > half || off + d * go < -half)
				{
					if (Q_fabs(clamp(off + d * go, -half, half) - off) < 16.0f)
						d = -d;
				}
				b->dir = d;
				// (the stop slides on a little: aimed short of the ends)
				float in = Q_min(12.0f, half * 0.25f);
				b->goalOffset = clamp(off + d * go, -half + in, half - in);
				b->phase = 1;
				b->phaseUntil = now + secs + 0.3f;
				if (b->jump && now >= b->nextJump)
				{
					b->jumpNow = true;
					b->nextJump = now + RANDOM_FLOAT(2.0f, 6.0f);
				}
			}
		}
		if (b->phase == 0)
		{
			b->phase = 2;
			b->phaseUntil = now + 0.2f;
		}
		// (stops to shoot: the trigger only once it's slowed)
		if (b->fight && v.Length() > 90.0f)
			*buttons &= ~IN_ATTACK;
		break;
	}
	case ST_PEEK:
	{
		// 0 behind cover, 1 out, 2 out there, 3 back
		if (b->phase == 0 && now >= b->phaseUntil)
		{
			float w = b->width > 0.0f ? b->width : 48.0f;
			Vector axis = Right(b->yaw);
			CBasePlayer *h = NearestHuman(this);
			int pick = 0;
			for (int k = 0; k < 2 && !pick; k++)
			{
				int sgn = ((k == 0) == (b->dir > 0)) ? 1 : -1;
				Vector to = b->spot + axis * (w * sgn);
				TraceResult tr;
				UTIL_TraceHull(b->spot, to, ignore_monsters, human_hull, edict(), &tr);
				if (tr.flFraction < 0.5f)
					continue;
				Vector at = b->spot + (to - b->spot) * (tr.flFraction * 0.95f);
				if (!h || Sees(at + Vector(0, 0, 17), h, edict()))
				{
					pick = sgn;
					b->peekAt = at;
				}
			}
			if (!pick)
			{
				// (nobody to see from either side: out on the side it's on, like someone checking)
				Vector to = b->spot + axis * (w * b->dir);
				TraceResult tr;
				UTIL_TraceHull(b->spot, to, ignore_monsters, human_hull, edict(), &tr);
				b->peekAt = b->spot + (to - b->spot) * (tr.flFraction * 0.95f);
				pick = b->dir;
			}
			b->dir = RANDOM_LONG(0, 3) ? pick : -pick;
			b->phase = 1;
			b->phaseUntil = now + 1.2f;
		}
		if (b->phase == 1)
		{
			wish = Toward(this, b->peekAt, top);
			if ((b->peekAt - pev->origin).Length2D() < 6.0f || now >= b->phaseUntil)
			{
				b->phase = 2;
				b->phaseUntil = now + RANDOM_FLOAT(0.5f, 1.4f);
			}
		}
		else if (b->phase == 2)
		{
			wish = Toward(this, b->peekAt, top);
			if (fighting && now >= b->phaseUntil && now < b->phaseUntil + 0.8f)
				;	// (a fight out there: a moment longer)
			else if (now >= b->phaseUntil)
			{
				b->phase = 3;
				b->phaseUntil = now + 1.2f;
			}
		}
		else if (b->phase == 3)
		{
			wish = Toward(this, b->spot, top);
			if ((b->spot - pev->origin).Length2D() < 6.0f || now >= b->phaseUntil)
			{
				b->phase = 0;
				b->phaseUntil = now + RANDOM_FLOAT(1.2f, 3.5f);
			}
		}
		else
			wish = Toward(this, b->spot, 120.0f);
		if (b->fight && v.Length() > 90.0f)
			*buttons &= ~IN_ATTACK;
		break;
	}
	case ST_RUSH:
	{
		CBasePlayer *h = NearestHuman(this);
		if (!h)
		{
			wish = g_vecZero;
			break;
		}
		bool see = Sees(GetEyePosition(), h, edict());
		if (!see)
			return;		// (the path there: the bot's own MoveTo, from its update)
		float d = float((h->pev->origin - pev->origin).Length2D());
		if (d > 72.0f)
			wish = Toward(this, h->pev->origin, 250.0f);
		else
		{
			// (up close: a jiggle side to side)
			if (now >= b->phaseUntil)
			{
				b->dir = -b->dir;
				b->phaseUntil = now + RANDOM_FLOAT(0.2f, 0.35f);
			}
			Vector to = (h->pev->origin - pev->origin);
			to.z = 0.0f;
			float yaw = UTIL_VecToYaw(to);
			wish = Right(yaw) * (220.0f * b->dir);
		}
		break;
	}
	}
	Keys(this, wish, forward, strafe, buttons);
}

void CCSBot::LsPracPostUpdate()
{
	if (Show *s = ShowOf(this))
	{
		float now = gpGlobals->time;
		const LsLineup &l = s->l;
		ResetStuckMonitor();
		m_isWaitingToTossGrenade = false;
		if (!IsAlive() || now > s->until)
		{
			if (IsAlive())
			{
				if (!s->natural)
					Event("showfail %d %d %s", entindex(), l.id, "time");
				// (the grenade it was holding: put away, not left in a hand with the pin out)
				ClearPrimaryAttack();
				if (IsUsingGrenade())
					EquipBestWeapon(MUST_EQUIP);
			}
			s->state = SH_NONE;
			m_lsNadePhase = 0;
			return;
		}
		// the grenade out (given one if it has none)
		if (s->state >= SH_SETTLE && now >= s->pickAt)
		{
			s->pickAt = now + 0.8f;
			if (!GetItemByName(ItemName(l.kind)))
				GiveNamedItem(ItemName(l.kind));
			CBasePlayerWeapon *w = GetActiveWeapon();
			if (!w || w->m_iId != l.kind)
				SelectItem(ItemName(l.kind));
			m_lsNadePhase = LS_NADE_PLAN;
		}
		Vector flat = s->to - pev->origin;
		float d = float(flat.Length2D());
		switch (s->state)
		{
		case SH_WALK:
			if (d < 40.0f && Q_fabs(flat.z) < 72.0f)
			{
				DestroyPath();
				s->state = SH_SETTLE;
				s->phaseAt = now;
			}
			// (its own way there; again if anything else of the bot's took it somewhere else)
			else if (now >= s->nextTry && (!IsMovingTo() || !HasPath() || (GetPathEndpoint() - s->to).Length2D() > 64.0f))
			{
				Vector to = s->to;
				MoveTo(&to, FASTEST_ROUTE);
				s->nextTry = now + 1.0f;
			}
			break;
		case SH_SETTLE:
			if (d < 2.0f && pev->velocity.Make2D().IsLengthLessThan(8.0f))
			{
				s->state = SH_AIM;
				s->phaseAt = now;
			}
			else if (now - s->phaseAt > 6.0f)
			{
				Event("showfail %d %d %s", entindex(), l.id, "spot");
				s->state = SH_NONE;
				m_lsNadePhase = 0;
				ClearPrimaryAttack();
				if (IsUsingGrenade())
					EquipBestWeapon(MUST_EQUIP);
			}
			break;
		case SH_AIM:
		{
			CBasePlayerWeapon *w = GetActiveWeapon();
			bool pin = w && w->m_iId == l.kind && w->m_flStartThrow > 0.0f && now - w->m_flStartThrow > 0.6f;
			float off = Q_fabs(NormalizeAngle(float(pev->v_angle.y) - l.yaw)) + Q_fabs(NormalizeAngle(float(pev->v_angle.x) - l.pitch));
			if (pin && (off < 0.6f || now - s->phaseAt > 3.0f) && now - s->phaseAt > 0.4f)
			{
				s->state = SH_GO;
				s->phaseAt = now;
				if (l.how == HOW_STAND || l.how == HOW_DUCK)
					s->letGo = true;
			}
			break;
		}
		case SH_GO:
			if (l.how == HOW_RUN)
			{
				Vector dir = l.pv.Make2D().IsLengthGreaterThan(1.0f) ? Vector(l.pv.x, l.pv.y, 0).Normalize() : Forward(0, l.yaw);
				if (s->natural ? now - s->phaseAt > 0.45f : (DotProduct(pev->origin - l.at, dir) > -8.0f || now - s->phaseAt > 1.2f))
					s->letGo = true;
			}
			else if (l.how == HOW_JUMP)
			{
				if ((s->jumped && !(pev->flags & FL_ONGROUND) && pev->velocity.z <= (s->natural ? RANDOM_FLOAT(-150.0f, 200.0f) : l.pv.z + 60.0f))
					|| now - s->phaseAt > (s->runup ? 2.0f : 0.8f))
					s->letGo = true;
			}
			break;
		}
		return;
	}

	Placed *b = PlacedOf(this);
	if (!b || !IsAlive())
		return;
	float now = gpGlobals->time;
	ResetStuckMonitor();
	// (a held spot is held with the gun: a bot's own "knife out while it's quiet" left a fight-1 holder
	// swinging a knife at someone 200 u off, never firing)
	if (now >= b->nextGun)
	{
		b->nextGun = now + 0.5f;
		// (and a fight-1 holder never runs dry: a drill's bot shoots back for as long as the drill goes -
		// at someone in god mode it emptied its gun in under a minute and stood there with the knife)
		for (int slot = PRIMARY_WEAPON_SLOT; b->fight && slot <= PISTOL_SLOT; slot++)
		{
			CBasePlayerWeapon *w = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[slot]);
			if (w && w->pszAmmo1() && w->m_iPrimaryAmmoType > 0 && w->iMaxAmmo1() > 0 && m_rgAmmo[w->m_iPrimaryAmmoType] == 0)
				GiveAmmo(w->iMaxAmmo1(), w->pszAmmo1(), w->iMaxAmmo1());
		}
		if (IsUsingKnife() || (IsUsingGrenade() && !m_isWaitingToTossGrenade))
			EquipBestWeapon(MUST_EQUIP);
	}
	if (b->duck)
		Crouch();
	else if (!b->crouch || now >= b->crouchUntil)
		StandUp();
	if (b->crouch && now >= b->nextCrouch)
	{
		b->crouchUntil = now + RANDOM_FLOAT(0.3f, 0.8f);
		b->nextCrouch = now + RANDOM_FLOAT(2.0f, 5.0f);
	}
	if (b->jump && b->style != ST_STRAFE && now >= b->nextJump)
	{
		b->jumpNow = true;
		b->nextJump = now + RANDOM_FLOAT(2.0f, 6.0f);
	}
	// a rush: the bot's own way there while it can't see them
	if (b->style == ST_RUSH && now >= b->nextPath)
	{
		b->nextPath = now + 1.0f;
		CBasePlayer *h = NearestHuman(this);
		if (h && !Sees(GetEyePosition(), h, edict()))
		{
			Vector to = h->pev->origin;
			MoveTo(&to, FASTEST_ROUTE);
		}
	}
	else if (b->style != ST_RUSH && HasPath())
		DestroyPath();
}

bool CCSBot::LsPracAimTick()
{
	if (Show *s = ShowOf(this))
	{
		if (s->state < SH_AIM)
			return false;
		SetLookAngles(s->l.yaw, s->l.pitch);
		return true;
	}
	Placed *b = PlacedOf(this);
	if (!b)
		return false;
	if (b->fight && IsAimingAtEnemy())
		return false;
	// (fight 1, shot from outside the angle it holds: it turns to where it came from, as a person
	// would - then it sees them and the fight takes the aim)
	CBasePlayer *by = b->fight ? GetAttacker() : nullptr;
	if (by && by->IsAlive() && GetTimeSinceAttacked() < 2.5f)
	{
		Vector ang = UTIL_VecToAngles(by->pev->origin + by->pev->view_ofs - GetEyePosition());
		SetLookAngles(float(ang.y), -NormalizeAngle(float(ang.x)));
		return true;
	}
	float now = gpGlobals->time;
	if (b->style == ST_RUSH)
	{
		CBasePlayer *h = NearestHuman(this);
		if (!h || !Sees(GetEyePosition(), h, edict()))
			return false;
		Vector to = h->pev->origin + h->pev->view_ofs - GetEyePosition();
		Vector ang = UTIL_VecToAngles(to);
		SetLookAngles(float(ang.y), -NormalizeAngle(float(ang.x)));
		return true;
	}
	float yaw = b->yaw, pitch = b->pitch;
	if (b->look != LOOK_STATIC)
	{
		CBasePlayer *h = NearestHuman(this);
		if (h)
		{
			Vector to = h->pev->origin + h->pev->view_ofs - GetEyePosition();
			Vector ang = UTIL_VecToAngles(to);
			yaw = float(ang.y) + (b->look == LOOK_AWAY ? 180.0f : 0.0f);
			pitch = b->look == LOOK_AWAY ? 0.0f : -NormalizeAngle(float(ang.x));
		}
	}
	// a look round the angle it holds, as a person checks it (inside a cone), and a hand's slight sway
	if (now >= b->nextLook)
	{
		b->nextLook = now + RANDOM_FLOAT(1.5f, 4.0f);
		bool centre = RANDOM_LONG(0, 9) < 4 || b->look != LOOK_STATIC;
		b->lookYaw = centre ? 0.0f : RANDOM_FLOAT(-18.0f, 18.0f);
		b->lookPitch = centre ? 0.0f : RANDOM_FLOAT(-4.0f, 4.0f);
	}
	float sway = float(entindex()) * 37.0f;
	SetLookAngles(yaw + b->lookYaw + 1.2f * BotCOS(33.0f * now + sway), pitch + b->lookPitch + 0.8f * BotSIN(13.0f * now + sway));
	return true;
}

int CCSBot::LsPracToss() const
{
	Show *s = ShowOf(this);
	if (!s)
		return 0;
	return s->letGo ? 1 : -1;
}

// ---- each frame --------------------------------------------------------------------------------

void LsPracStep()
{
	if (!gpGlobals->mapname)
		return;
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)) != 0)
		LsPracMapStart();
	float now = gpGlobals->time;
	s_frameAt[s_frames % 128] = now;
	s_frames++;

	// rethrows, spawned at the frame's start (as a bot's or a person's throw is): the same thinks
	for (const Rethrow &r : s_queue)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(r.pl);
		if (!UTIL_IsValidPlayer(p) || Uid(p) != r.uid)
			continue;
		CGrenade *g = Spawn(p, r.kind, r.src, r.vel, r.ev, r.fuse);
		Track(p, g, r.kind, -1);
	}
	s_queue.clear();

	// the real paths: every 0.05 s
	for (Flight &f : s_fl)
	{
		if (!f.on)
			continue;
		CBaseEntity *e = f.ent;
		if (!e || now - f.born > 40.0f)
		{
			f.on = false;
			continue;
		}
		if (now >= f.nextSample && f.samples.size() < 800)
		{
			f.samples.push_back(e->pev->origin);
			f.nextSample = now + 0.05f;
		}
	}

	// previews (4 players at most, 10 a second each), marks (re-sent before they go)
	int previews = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		Player &pl = s_pl[i];
		if (!pl.uid || (!pl.preview && !pl.marked))
			continue;
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || Uid(p) != pl.uid || p->IsBot() || !p->IsAlive())
			continue;
		if (pl.preview && now >= pl.nextPreview && previews < MAX_PREVIEWS)
		{
			pl.nextPreview = now + 0.1f;
			CBasePlayerItem *w = p->m_pActiveItem;
			if (w && IsNade(w->m_iId))
			{
				previews++;
				DrawPreview(p, w->m_iId);
			}
		}
		if (pl.marked && now >= pl.nextMark)
		{
			pl.nextMark = now + 2.0f;
			DrawMark(p, pl.mark);
		}
	}

	// placed bots: back on the spot when they're back (a new round, a respawn); the tests' numbers
	if (s_anyPlaced)
	{
		int serial = LsRoundSerial();
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			Placed &b = s_pb[i];
			if (!b.on)
				continue;
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!UTIL_IsValidPlayer(p) || Uid(p) != b.uid)
			{
				b.on = false;
				continue;
			}
			bool alive = p->IsAlive();
			if (alive && (!b.wasAlive || b.serial != serial))
				PutBack(p, b);
			b.wasAlive = alive;
			if (!alive)
				continue;
			float drift = 0.0f;
			if (b.style == ST_HOLD)
				drift = float((p->pev->origin - b.spot).Length2D());
			else if (b.style == ST_STRAFE)
			{
				Vector axis = Right(b.yaw), off = p->pev->origin - b.spot;
				off.z = 0.0f;
				float along = DotProduct(off, axis);
				float over = Q_max(0.0f, Q_fabs(along) - Q_max(b.width * 0.5f, 8.0f));
				float sideOff = float((off - axis * along).Length());
				drift = sqrtf(over * over + sideOff * sideOff);
				if (now >= b.settleUntil)
				{
					b.maxOver = Q_max(b.maxOver, over);
					b.maxSide = Q_max(b.maxSide, sideOff);
				}
			}
			if (now < b.settleUntil)
			{
				if (b.style != ST_RUSH && drift > 32.0f)
					PutBack(p, b);
				continue;
			}
			if (b.style == ST_HOLD || b.style == ST_STRAFE)
				b.maxDrift = Q_max(b.maxDrift, drift);
			if (!b.crouch)
			{
				b.frames++;
				bool ducked = (p->pev->flags & FL_DUCKING) != 0;
				if (ducked == b.duck)
					b.stanceOk++;
			}
		}
	}
	// doors held open: let go at a new round (the game closes them, Restart), else kept open - its
	// close cancelled at the top, opened again the same way if anything shut it
	if (!s_doors.empty())
	{
		if (LsRoundSerial() != s_doorSerial)
		{
			for (HeldDoor &h : s_doors)
				if (CBaseEntity *d = h.door)
					d->pev->dmg = h.dmg;
			s_doors.clear();
		}
		for (HeldDoor &h : s_doors)
		{
			CBaseDoor *d = static_cast<CBaseDoor *>((CBaseEntity *)h.door);
			if (!d)
				continue;
			if (d->m_toggle_state == TS_AT_TOP && d->pev->nextthink > 0.0f)
			{
				d->SetThink(nullptr);
				d->pev->nextthink = -1;
			}
			// (shut: open again once it's all the way shut - turned back mid-swing the game reverses a
			// rotating door's way, and it would open the other way)
			else if (d->m_toggle_state == TS_AT_BOTTOM)
			{
				d->m_hActivator = (CBaseEntity *)h.from;
				d->DoorGoUp();
			}
		}
	}

	if (s_anyShow)
	{
		bool any = false;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
			any = any || s_sh[i].state != SH_NONE;
		s_anyShow = any;
	}
}

// ---- ls_prac -----------------------------------------------------------------------------------

namespace
{

// A lineup's grenade start point. src= is the real one. A jump throw with no src= but its release
// point (rel=): the game's own throw from there, the view and the thrower's speed then - exact too.
// Neither: rebuilt from where they stood and the view (close, not exact). True when exact.
bool LineupSrc(LsLineup &l)
{
	if (l.hasSrc)
		return true;
	Vector vel;
	if (l.hasRel)
	{
		ThrowFrom(l.rel + VEC_VIEW, l.pitch, l.yaw, l.pv, &l.src, &vel);
		l.hasSrc = true;
		return true;
	}
	ThrowFrom(l.at + (l.how == HOW_DUCK ? VEC_DUCK_VIEW : VEC_VIEW), l.pitch, l.yaw, g_vecZero, &l.src, &vel);
	return false;
}

bool LineupOrNone(int id, LsLineup *l, const char *word)
{
	if (id > 0 && LsPlansLineup(id, l))
		return true;
	Answer("%s none", word);
	return false;
}

// where a jump throw left the floor (as /savethrow works it out)
Vector JumpStart(CBasePlayer *p, const Vector &at, const Vector &pv)
{
	float t = clamp((268.0f - float(pv.z)) / 800.0f, 0.0f, 0.7f);
	Vector to = at - Vector(pv.x, pv.y, 0.0f) * t;
	TraceResult tr;
	UTIL_TraceHull(at, Vector(to.x, to.y, at.z), ignore_monsters, head_hull, p->edict(), &tr);
	to = tr.vecEndPos;
	UTIL_TraceHull(to, to - Vector(0, 0, 120.0f), ignore_monsters, head_hull, p->edict(), &tr);
	return tr.vecEndPos + Vector(0, 0, 18.0f);
}

void CmdPlace()
{
	CBasePlayer *p = PlayerArg(2);
	if (!p || !p->IsBot() || !p->IsAlive() || CMD_ARGC() < 11)
	{
		Answer("place none");
		return;
	}
	Placed &b = s_pb[p->entindex()];
	b = Placed();
	b.uid = Uid(p);
	Vector at(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
	b.yaw = NormalizeAngle(float(Q_atof(CMD_ARGV(6))));
	b.pitch = clamp(float(Q_atof(CMD_ARGV(7))), -89.0f, 89.0f);
	b.duck = !Q_stricmp(CMD_ARGV(8), "duck");
	for (int k = 0; k < 4; k++)
		if (!Q_stricmp(CMD_ARGV(9), s_style[k]))
			b.style = k;
	b.fight = Q_atoi(CMD_ARGV(10)) ? 1 : 0;
	b.width = b.style == ST_STRAFE ? 160.0f : b.style == ST_PEEK ? 48.0f : 0.0f;
	int pos = 0;
	for (int i = 11; i < CMD_ARGC(); i++)
	{
		const char *w = CMD_ARGV(i);
		const char *eq = Q_strchr(w, '=');
		if (!eq)
		{
			if (pos == 0)
				b.react = Q_atoi(w) > 0 ? clamp(Q_atoi(w), 0, 1990) : -1;
			else if (pos == 1 && Q_atof(w) > 0.0f)
				b.width = clamp(float(Q_atof(w)), 8.0f, 1024.0f);
			pos++;
			continue;
		}
		std::string k(w, eq - w);
		const char *v = eq + 1;
		if (k == "speed")
			b.speed = clamp(float(Q_atof(v)), 50.0f, 250.0f);
		else if (k == "pattern")
			b.pattern = clamp(Q_atoi(v), 0, 5);
		else if (k == "jump")
			b.jump = Q_atoi(v) != 0;
		else if (k == "crouch")
			b.crouch = Q_atoi(v) != 0;
		else if (k == "look")
			b.look = !Q_stricmp(v, "player") ? LOOK_PLAYER : !Q_stricmp(v, "away") ? LOOK_AWAY : LOOK_STATIC;
		else if (k == "react")
			b.react = Q_atoi(v) > 0 ? clamp(Q_atoi(v), 0, 1990) : -1;
		else if (k == "width" && Q_atof(v) > 0.0f)
			b.width = clamp(float(Q_atof(v)), 8.0f, 1024.0f);
	}
	// (a crouched spot: the crouched origin, put down crouched - it fits under what a standing player doesn't)
	b.spot = StandAt(b.duck ? at - Vector(0, 0, 18) : at, p->edict(), b.duck);
	// (a strafe stays clear of walls: sliding along one would carry it off its line)
	if (b.style == ST_STRAFE)
	{
		float half = b.width * 0.5f;
		for (int sgn = -1; sgn <= 1; sgn += 2)
		{
			TraceResult tr;
			UTIL_TraceHull(b.spot, b.spot + Right(b.yaw) * (half * sgn), ignore_monsters, human_hull, p->edict(), &tr);
			if (!tr.fStartSolid)
				half = Q_min(half, Q_max(8.0f, half * tr.flFraction - 8.0f));
		}
		b.width = half * 2.0f;
	}
	b.on = true;
	b.wasAlive = true;
	b.dir = RANDOM_LONG(0, 1) ? 1 : -1;
	b.nextJump = gpGlobals->time + RANDOM_FLOAT(1.0f, 4.0f);
	b.nextCrouch = gpGlobals->time + RANDOM_FLOAT(1.0f, 4.0f);
	s_anyPlaced = true;
	PutBack(p, b);
	Answer("place ok %d", p->entindex());
}

void CmdShow(bool natural)
{
	CBasePlayer *p = PlayerArg(natural ? 3 : 2);
	LsLineup l;
	if (!natural)
	{
		if (!p || !p->IsBot() || !p->IsAlive() || !LsPlansLineup(Q_atoi(CMD_ARGV(3)), &l))
		{
			Answer("show none");
			return;
		}
	}
	else
	{
		// test throw <bot> <kind> <pitch> <yaw> <stand|duck|run|jump>: its own hand, from where it is
		l.kind = KindId(CMD_ARGV(4));
		if (!p || !p->IsBot() || !p->IsAlive() || !l.kind)
		{
			Answer("throw none");
			return;
		}
		l.pitch = clamp(float(Q_atof(CMD_ARGV(5))), -89.0f, 89.0f);
		l.yaw = NormalizeAngle(float(Q_atof(CMD_ARGV(6))));
		for (int k = 0; k < 4; k++)
			if (!Q_stricmp(CMD_ARGV(7), s_how[k]))
				l.how = k;
		l.at = p->pev->origin;
	}
	// (test throw ... jump run: a running jump - a few steps, then off)
	bool natRun = natural && l.how == HOW_JUMP && FStrEq(CMD_ARGV(8), "run");
	Show &s = s_sh[p->entindex()];
	s = Show();
	s.uid = Uid(p);
	s.l = l;
	s.natural = natural;
	s.until = gpGlobals->time + (natural ? 8.0f : 60.0f);
	s.phaseAt = gpGlobals->time;
	s.pickAt = 0.0f;
	CCSBot *me = static_cast<CCSBot *>(p);
	if (natural)
	{
		s.to = p->pev->origin;
		s.state = SH_AIM;
		s.runup = natRun;
		s.dir = Forward(0, l.yaw);
	}
	else
	{
		s.to = l.at;
		s.exact = LineupSrc(s.l);	// (the grenade leaves from this exactly: LsPracThrow)
		s.fuse = FuseNear(l.kind, s.l.src, l.vel, l.land, p->edict());
		if (l.how == HOW_DUCK)
			s.to.z += 18.0f;	// (a crouched origin: it walks there standing)
		// a running throw: from a few steps back along it, if there's floor
		if (l.how == HOW_RUN && l.pv.Length2D() > 50.0f)
		{
			Vector back = l.at - l.pv * (110.0f / float(l.pv.Length2D()));
			TraceResult tr;
			UTIL_TraceHull(l.at, back, ignore_monsters, human_hull, p->edict(), &tr);
			if (tr.flFraction >= 1.0f && !tr.fStartSolid)
				s.to = back;
		}
		// a jump throw: it really jumps - from where the jump started (worked out from its release point
		// and its speed then, when it has rel=), with a run-up along it when it was a running jump
		if (l.how == HOW_JUMP)
		{
			s.takeoff = l.hasRel ? JumpStart(p, l.rel, l.pv) : l.at;
			s.to = s.takeoff;
			Vector flat(l.pv.x, l.pv.y, 0.0f);
			if (flat.Length() > 50.0f)
			{
				s.dir = flat.Normalize();
				// (the run-up: as long as the speed takes to build, if there's floor)
				float need = clamp(float(flat.Length()) * 0.45f, 40.0f, 130.0f);
				TraceResult tr;
				UTIL_TraceHull(s.takeoff, s.takeoff - s.dir * need, ignore_monsters, human_hull, p->edict(), &tr);
				if (!tr.fStartSolid && tr.flFraction * need >= 32.0f)
				{
					s.to = s.takeoff - s.dir * (need * tr.flFraction - 4.0f);
					s.runup = true;
				}
			}
		}
		s.state = SH_WALK;
		me->DestroyPath();
	}
	s_anyShow = true;
	Placed *b = PlacedOf(p);
	if (b && !natural)
		b->on = false;	// (a shown lineup frees it; a test throw leaves it on its spot after)
	Answer(natural ? "throw ok" : "show ok");
}

// ls_prac break <*N|targetname>: that func_breakable broken now, as a shot breaks it - the gibs, the
// sound, its targets fired - with no explosion damage to anyone. Already broken ones count as broken.
// the func_door / func_door_rotating a word names: its brush model (*N) or its targetname
std::vector<CBaseEntity *> DoorsNamed(const char *w)
{
	std::vector<CBaseEntity *> out;
	for (const char *cls : { "func_door", "func_door_rotating" })
	{
		CBaseEntity *e = nullptr;
		while (*w && (e = UTIL_FindEntityByClassname(e, cls)))
			if (w[0] == '*' ? (!FStringNull(e->pev->model) && FStrEq(STRING(e->pev->model), w))
				: (!FStringNull(e->pev->targetname) && FStrEq(STRING(e->pev->targetname), w)))
				out.push_back(e);
	}
	return out;
}

// ls_prac open <*N|targetname> [t|ct]: that func_door / func_door_rotating open now and kept open till
// the round ends (the game closes it at the next round's start). A rotating door that can swing either
// way swings away from the side named - T (default) or CT: as if someone came through from their spawn.
// Nobody is hurt by it while it's held (its crush damage off). Answers "open ok <n>" (matched) / "open none".
void CmdOpen()
{
	const char *w = CMD_ARGV(2);
	bool ct = FStrEq(CMD_ARGV(3), "ct");
	int found = 0;
	if (LsRoundSerial() != s_doorSerial)
	{
		for (HeldDoor &h : s_doors)
			if (CBaseEntity *d = h.door)
				d->pev->dmg = h.dmg;
		s_doors.clear();
		s_doorSerial = LsRoundSerial();
	}
	for (CBaseEntity *e : DoorsNamed(w))
	{
		found++;
		CBaseDoor *d = static_cast<CBaseDoor *>(e);
		// (the side it opens away from: that team's spawn point nearest the door)
		Vector mid = (d->pev->absmin + d->pev->absmax) * 0.5f;
		CBaseEntity *from = nullptr, *sp = nullptr;
		float best = 1e18f;
		while ((sp = UTIL_FindEntityByClassname(sp, ct ? "info_player_start" : "info_player_deathmatch")))
		{
			float dd = (sp->pev->origin - mid).LengthSquared();
			if (dd < best)
			{
				best = dd;
				from = sp;
			}
		}
		bool held = false;
		for (HeldDoor &h : s_doors)
			if ((CBaseEntity *)h.door == e)
			{
				held = true;
				h.from = from;
			}
		if (!held)
		{
			HeldDoor h;
			h.door = e;
			h.from = from;
			h.dmg = d->pev->dmg;
			s_doors.push_back(h);
		}
		d->pev->dmg = 0.0f;
		if (d->m_toggle_state == TS_AT_BOTTOM)	// (one closing: opened by the hold when it's shut)
		{
			d->m_hActivator = from;
			d->DoorGoUp();
		}
	}
	if (found)
		Answer("open ok %d", found);
	else
		Answer("open none");
}

void CmdBreak()
{
	const char *w = CMD_ARGV(2);
	int found = 0;
	CBaseEntity *e = nullptr;
	while (*w && (e = UTIL_FindEntityByClassname(e, "func_breakable")))
	{
		bool match = w[0] == '*' ? (!FStringNull(e->pev->model) && FStrEq(STRING(e->pev->model), w))
			: (!FStringNull(e->pev->targetname) && FStrEq(STRING(e->pev->targetname), w));
		if (!match)
			continue;
		found++;
		CBreakable *b = static_cast<CBreakable *>(e);
		if (b->pev->solid == SOLID_NOT || b->pev->deadflag == DEAD_DEAD)
			continue;
		int magnitude = b->pev->impulse;
		b->pev->impulse = 0;		// (an explosive one: no blast)
		g_vecAttackDir = Vector(0, 0, -1);
		b->pev->takedamage = DAMAGE_NO;
		b->pev->deadflag = DEAD_DEAD;
		b->pev->effects = EF_NODRAW;
		b->Die();
		b->pev->impulse = magnitude;	// (as it was, for the next round's)
		b->pev->nextthink = b->pev->ltime + 0.1f;
	}
	if (found)
		Answer("break ok %d", found);
	else
		Answer("break none");
}

void CmdPlant()
{
	CHalfLifeMultiplay *rules = CSGameRules();
	if (!rules || CMD_ARGC() < 5 || rules->IsBombPlanted())
	{
		Answer("plant none");
		return;
	}
	// who plants it: the carrier, else any living T
	CBasePlayer *owner = nullptr;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || p->m_iTeam != TERRORIST)
			continue;
		if (!owner || p->m_bHasC4)
			owner = p;
	}
	if (!owner)
	{
		Answer("plant none");
		return;
	}
	if (owner->m_bHasC4)
		owner->RemoveBomb();
	// (a bomb on the floor somewhere: gone too, one bomb a round)
	CBaseEntity *pBox = nullptr;
	while ((pBox = UTIL_FindEntityByClassname(pBox, "weaponbox")))
	{
		CWeaponBox *box = static_cast<CWeaponBox *>(pBox);
		if (box->m_bIsBomb)
			box->Kill();
	}
	rules->m_bBombDropped = FALSE;
	Vector at(Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)));
	at = Floor(at + Vector(0, 0, 16), 256.0f);
	// the bomb target it's in (its entity fires when the bomb goes off)
	edict_t *oldTarget = owner->m_pentCurBombTarget;
	edict_t *target = nullptr;
	CBaseEntity *e = nullptr;
	while (!target && (e = UTIL_FindEntityByClassname(e, "func_bomb_target")))
	{
		if (at.x >= e->pev->absmin.x - 32 && at.x <= e->pev->absmax.x + 32 && at.y >= e->pev->absmin.y - 32 && at.y <= e->pev->absmax.y + 32
			&& at.z >= e->pev->absmin.z - 72 && at.z <= e->pev->absmax.z + 72)
			target = e->edict();
	}
	e = nullptr;
	while (!target && (e = UTIL_FindEntityByClassname(e, "info_bomb_target")))
	{
		if ((e->pev->origin - at).IsLengthLessThan(256.0f))
			target = e->edict();
	}
	owner->m_pentCurBombTarget = target;

	// the plant, as weapon_c4's (wpn_c4.cpp)
	Broadcast("BOMBPL");
	Vector angles(0, owner->pev->angles[1] - 90.0, 0);
	CGrenade *pBomb = CGrenade::ShootSatchelCharge(owner->pev, at, angles);
	owner->m_pentCurBombTarget = oldTarget;
	if (!pBomb)
	{
		Answer("plant none");
		return;
	}
	MESSAGE_BEGIN(MSG_SPEC, SVC_DIRECTOR);
		WRITE_BYTE(9);
		WRITE_BYTE(DRC_CMD_EVENT);
		WRITE_SHORT(owner->entindex());
		WRITE_SHORT(0);
		WRITE_LONG(DRC_FLAG_FACEPLAYER | 11);
	MESSAGE_END();
	MESSAGE_BEGIN(MSG_ALL, gmsgBombDrop);
		WRITE_COORD(pBomb->pev->origin.x);
		WRITE_COORD(pBomb->pev->origin.y);
		WRITE_COORD(pBomb->pev->origin.z);
		WRITE_BYTE(BOMB_FLAG_PLANTED);
	MESSAGE_END();
	UTIL_ClientPrintAll(HUD_PRINTCENTER, "#Bomb_Planted");
	if (TheBots)
		TheBots->OnEvent(EVENT_BOMB_PLANTED, owner, pBomb);
	UTIL_LogPrintf("\"%s<%i><%s><TERRORIST>\" triggered \"Planted_The_Bomb\"\n", STRING(owner->pev->netname), GETPLAYERUSERID(owner->edict()), GETPLAYERAUTHID(owner->edict()));
	rules->m_bBombDropped = FALSE;
	EMIT_SOUND(pBomb->edict(), CHAN_WEAPON, "weapons/c4_plant.wav", VOL_NORM, ATTN_NORM);
	owner->pev->body = 0;
	owner->SetBombIcon(FALSE);
	Answer("plant ok");
}

void CmdTest()
{
	const char *what = CMD_ARGV(2);
	if (FStrEq(what, "god"))
	{
		CBasePlayer *p = PlayerArg(3);
		if (p)
			p->pev->takedamage = Q_atoi(CMD_ARGV(4)) ? DAMAGE_NO : DAMAGE_AIM;
		Answer("god %d", p ? p->entindex() : 0);
	}
	else if (FStrEq(what, "randspot"))
	{
		// a random nav area's middle, with room to stand
		int n = (int)TheNavAreaList.size();
		for (int tries = 0; tries < 50 && n > 0; tries++)
		{
			int k = RANDOM_LONG(0, n - 1);
			auto it = TheNavAreaList.begin();
			std::advance(it, k);
			CNavArea *a = *it;
			if (a->GetSizeX() < 40.0f || a->GetSizeY() < 40.0f)
				continue;
			const Vector *c = a->GetCenter();
			Vector at = *c + Vector(0, 0, 37);
			TraceResult tr;
			UTIL_TraceHull(at, at + Vector(0, 0, 1), ignore_monsters, human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.fAllSolid)
				continue;
			Answer("spot %.1f %.1f %.1f", at.x, at.y, at.z);
			return;
		}
		Answer("spot none");
	}
	else if (FStrEq(what, "throw"))
		CmdShow(true);
	else if (FStrEq(what, "bots"))
	{
		std::string out;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (UTIL_IsValidPlayer(p) && p->IsBot())
				out += UTIL_VarArgs("%s%d:%s:%d", out.empty() ? "" : " ", i, p->m_iTeam == CT ? "ct" : p->m_iTeam == TERRORIST ? "t" : "x", p->IsAlive() ? 1 : 0);
		}
		Answer("bots %s", out.empty() ? "none" : out.c_str());
	}
	else if (FStrEq(what, "sites"))
	{
		// the bomb targets' middles, on the floor
		std::string out;
		CBaseEntity *e = nullptr;
		while ((e = UTIL_FindEntityByClassname(e, "func_bomb_target")))
		{
			Vector c = (e->pev->absmin + e->pev->absmax) * 0.5f;
			Vector f = Floor(c, 600.0f);
			out += UTIL_VarArgs("%s%.0f %.0f %.0f", out.empty() ? "" : ",", f.x, f.y, f.z);
		}
		Answer("sites %s", out.empty() ? "none" : out.c_str());
	}
	else if (FStrEq(what, "tp"))
	{
		CBasePlayer *p = PlayerArg(3);
		if (p)
		{
			Teleport(p, Vector(Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)), Q_atof(CMD_ARGV(6))), float(Q_atof(CMD_ARGV(7))), float(Q_atof(CMD_ARGV(8))), false);
			if (Placed *b = PlacedOf(p))
				b->on = false;
		}
		Answer("tp %d", p ? p->entindex() : 0);
	}
	else if (FStrEq(what, "where"))
	{
		CBasePlayer *p = PlayerArg(3);
		if (p)
			Answer("where %.1f %.1f %.1f %.1f %d duck=%d ground=%d btn=%d", p->pev->origin.x, p->pev->origin.y, p->pev->origin.z, float(p->pev->v_angle.y),
				p->IsAlive() ? 1 : 0, (p->pev->flags & FL_DUCKING) ? 1 : 0, (p->pev->flags & FL_ONGROUND) ? 1 : 0, p->pev->button);
		else
			Answer("where none");
	}
	else if (FStrEq(what, "door"))
	{
		// test door <*N|targetname>: state (0 top/open, 1 bottom/shut, 2 opening, 3 closing) and angles
		std::string out;
		for (CBaseEntity *e : DoorsNamed(CMD_ARGV(3)))
			out += UTIL_VarArgs("%sstate=%d yaw=%.1f", out.empty() ? "" : " ", int(static_cast<CBaseDoor *>(e)->m_toggle_state), float(e->pev->angles.y));
		Answer("door %s", out.empty() ? "none" : out.c_str());
	}
	else if (FStrEq(what, "doorclose"))
	{
		// test doorclose <*N|targetname>: shut it as a person using it would (the hold should open it again)
		int n = 0;
		for (CBaseEntity *e : DoorsNamed(CMD_ARGV(3)))
		{
			CBaseDoor *d = static_cast<CBaseDoor *>(e);
			if (d->m_toggle_state == TS_AT_TOP || d->m_toggle_state == TS_GOING_UP)
			{
				d->DoorGoDown();
				n++;
			}
		}
		Answer("doorclose %d", n);
	}
	else if (FStrEq(what, "brk"))
	{
		// test brk <*N|targetname>: is that breakable whole
		std::string out;
		CBaseEntity *e = nullptr;
		const char *w = CMD_ARGV(3);
		while ((e = UTIL_FindEntityByClassname(e, "func_breakable")))
		{
			bool match = w[0] == '*' ? (!FStringNull(e->pev->model) && FStrEq(STRING(e->pev->model), w))
				: (!FStringNull(e->pev->targetname) && FStrEq(STRING(e->pev->targetname), w));
			if (match)
				out += UTIL_VarArgs("%ssolid=%d dead=%d", out.empty() ? "" : " ", e->pev->solid != SOLID_NOT ? 1 : 0, e->pev->deadflag == DEAD_DEAD ? 1 : 0);
		}
		Answer("brk %s", out.empty() ? "none" : out.c_str());
	}
	else if (FStrEq(what, "showst"))
	{
		// test showst <bot>: where a show or test throw is up to
		CBasePlayer *p = PlayerArg(3);
		Show *s = p ? ShowOf(p) : nullptr;
		CBasePlayerWeapon *w = p ? static_cast<CBasePlayerWeapon *>(p->m_pActiveItem) : nullptr;
		if (!p || !p->IsBot())
			Answer("showst none");
		else
			Answer("showst state=%d wpn=%d pin=%.2f phase=%d view=%.1f,%.1f want=%.1f,%.1f fix=%d d=%.1f", s ? s->state : -1, w ? w->m_iId : 0,
				w && w->m_flStartThrow > 0.0f ? gpGlobals->time - w->m_flStartThrow : -1.0f, static_cast<CCSBot *>(p)->LsNadeBusy() ? 1 : 0,
				float(p->pev->v_angle.x), float(p->pev->v_angle.y), s ? s->l.pitch : 0.0f, s ? s->l.yaw : 0.0f, p->pev->fixangle,
				s ? float((s->to - p->pev->origin).Length2D()) : -1.0f);
	}
	else if (FStrEq(what, "fight"))
	{
		// test fight <bot>: what its fight side is up to
		CBasePlayer *p = PlayerArg(3);
		if (!p || !p->IsBot())
			Answer("fight none");
		else
		{
			CCSBot *me = static_cast<CCSBot *>(p);
			CBasePlayer *e = me->GetEnemy();
			CBasePlayerWeapon *gun = static_cast<CBasePlayerWeapon *>(p->m_rgpPlayerItems[PISTOL_SLOT]);
			CBasePlayerWeapon *prim = static_cast<CBasePlayerWeapon *>(p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
			Answer("fight enemy=%d vis=%d attacking=%d aiming=%d disp=%d wpn=%d pistol=%d:%d:%d primary=%d:%d", e ? e->entindex() : 0, me->IsEnemyVisible() ? 1 : 0,
				me->IsAttacking() ? 1 : 0, me->IsAimingAtEnemy() ? 1 : 0, int(me->GetDisposition()), p->m_pActiveItem ? p->m_pActiveItem->m_iId : 0,
				gun ? gun->m_iId : 0, gun ? gun->m_iClip : -1, gun && gun->m_iPrimaryAmmoType > 0 ? p->m_rgAmmo[gun->m_iPrimaryAmmoType] : -1,
				prim ? prim->m_iId : 0, prim ? prim->m_iClip : -1);
		}
	}
	else if (FStrEq(what, "open"))
	{
		// test open x y z dist: a spot that far off in the open (room to stand, floor about level), and the yaw to it
		Vector at(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		float d = Q_max(32.0f, float(Q_atof(CMD_ARGV(6))));
		for (int k = 0; k < 16; k++)
		{
			float yaw = k * 22.5f;
			Vector to = at + Forward(0.0f, yaw) * d;
			TraceResult tr;
			UTIL_TraceHull(at, to, ignore_monsters, human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.flFraction < 1.0f)
				continue;
			Vector floor = StandAt(to, nullptr);
			if (Q_fabs(floor.z - at.z) > 24.0f)
				continue;
			Answer("open %.1f %.1f %.1f %.1f", floor.x, floor.y, floor.z, yaw);
			return;
		}
		Answer("open none");
	}
	else if (FStrEq(what, "stats"))
	{
		std::string out;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			Placed &b = s_pb[i];
			if (!b.on)
				continue;
			out += UTIL_VarArgs("%s%d:%s:f%d:%s:drift=%.1f:stance=%d/%d:shots=%d:over=%.1f:side=%.1f", out.empty() ? "" : " ", i, s_style[b.style], b.fight,
				b.duck ? "duck" : "stand", b.maxDrift, b.stanceOk, b.frames, b.shots, b.maxOver, b.maxSide);
		}
		Answer("stats %s", out.empty() ? "none" : out.c_str());
	}
	else
		Answer("test ?");
}

} // namespace

void LsPracCommand()
{
	if (!gpGlobals->mapname)
		return;
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)) != 0)
		LsPracMapStart();
	const char *what = CMD_ARGV(1);
	if (!LS_PRAC && !FStrEq(what, "ev"))
	{
		Answer("off");
		return;
	}
	if (FStrEq(what, "rethrow") || FStrEq(what, "rethrowid"))
	{
		CBasePlayer *p = PlayerArg(2);
		if (!p)
		{
			Answer("rethrow none");
			return;
		}
		Rethrow r;
		r.pl = p->entindex();
		r.uid = Uid(p);
		bool exact = true;
		if (FStrEq(what, "rethrow"))
		{
			Player *pl = Has(p);
			Throw *t = pl ? HistAt(*pl, Q_max(0, Q_atoi(CMD_ARGV(3)))) : nullptr;
			if (!t)
			{
				Answer("rethrow none");
				return;
			}
			r.kind = t->kind;
			r.src = t->src;
			r.vel = t->vel;
			r.ev = t->ev;
			r.fuse = FuseFor(t->landed ? t->secs : 0.0f);
		}
		else
		{
			LsLineup l;
			if (!LineupOrNone(Q_atoi(CMD_ARGV(3)), &l, "rethrow"))
				return;
			r.kind = l.kind;
			r.vel = l.vel;
			exact = LineupSrc(l);
			r.src = l.src;
			r.ev = EventFor(p, r.kind);
			r.fuse = FuseNear(r.kind, r.src, r.vel, l.land, p->edict());
		}
		r.hist = -1;
		s_queue.push_back(r);
		Answer("rethrow ok %s%s", Kind(r.kind), exact ? "" : " inexact");
		return;
	}
	if (FStrEq(what, "back"))
	{
		CBasePlayer *p = PlayerArg(2);
		Player *pl = p ? Has(p) : nullptr;
		Throw *t = pl && p->IsAlive() ? HistAt(*pl, Q_max(0, Q_atoi(CMD_ARGV(3)))) : nullptr;
		if (!t)
		{
			Answer("back none");
			return;
		}
		Vector at = t->how == HOW_JUMP ? JumpStart(p, t->at, t->pv) : t->at;
		Teleport(p, at, t->pitch, t->yaw, t->how == HOW_DUCK);
		Answer("back ok %s %s", Kind(t->kind), s_how[t->how]);
		return;
	}
	if (FStrEq(what, "goto"))
	{
		CBasePlayer *p = PlayerArg(2);
		LsLineup l;
		if (!p || !p->IsAlive())
		{
			Answer("goto none");
			return;
		}
		if (!LineupOrNone(Q_atoi(CMD_ARGV(3)), &l, "goto"))
			return;
		Teleport(p, l.at, l.pitch, l.yaw, l.how == HOW_DUCK);
		Answer("goto ok %s %s", Kind(l.kind), s_how[l.how]);
		return;
	}
	if (FStrEq(what, "mark"))
	{
		CBasePlayer *p = PlayerArg(2);
		if (!p)
		{
			Answer("mark none");
			return;
		}
		Player &pl = Of(p);
		int id = Q_atoi(CMD_ARGV(3));
		if (!id)
		{
			pl.marked = false;
			Answer("mark off");
			return;
		}
		if (!LineupOrNone(id, &pl.mark, "mark"))
		{
			pl.marked = false;
			return;
		}
		pl.marked = true;
		pl.nextMark = 0.0f;
		Answer("mark ok %d", id);
		return;
	}
	if (FStrEq(what, "preview") || FStrEq(what, "tap") || FStrEq(what, "nospread") || FStrEq(what, "pen") || FStrEq(what, "hits"))
	{
		CBasePlayer *p = PlayerArg(2);
		if (!p)
		{
			Answer("%s none", what);
			return;
		}
		Player &pl = Of(p);
		bool on = Q_atoi(CMD_ARGV(3)) != 0;
		bool *flag = FStrEq(what, "preview") ? &pl.preview : FStrEq(what, "tap") ? &pl.tap : FStrEq(what, "nospread") ? &pl.nospread
			: FStrEq(what, "pen") ? &pl.pen : &pl.hits;
		*flag = on;
		Answer("%s %s", what, on ? "on" : "off");
		return;
	}
	if (FStrEq(what, "trail"))
	{
		CBasePlayer *p = PlayerArg(2);
		if (!p)
		{
			Answer("trail none");
			return;
		}
		Player &pl = Of(p);
		pl.trail = clamp(float(Q_atof(CMD_ARGV(3))), 0.0f, 25.5f);
		Answer("trail %.1f", pl.trail);
		return;
	}
	if (FStrEq(what, "clear"))
	{
		CBasePlayer *p = CMD_ARGC() > 2 ? PlayerArg(2) : nullptr;
		if (CMD_ARGC() > 2 && !p)
		{
			Answer("clear 0");
			return;
		}
		int n = 0;
		CBaseEntity *e = nullptr;
		while ((e = UTIL_FindEntityByClassname(e, "grenade")))
		{
			CGrenade *g = static_cast<CGrenade *>(e);
			if (g->m_bIsC4 || g->m_bDetonated || g->pev->solid == SOLID_NOT || FStringNull(g->pev->model))
				continue;
			if (p && g->pev->owner != p->edict())
				continue;
			UTIL_Remove(g);
			n++;
		}
		Answer("clear %d", n);
		return;
	}
	if (FStrEq(what, "place"))
	{
		CmdPlace();
		return;
	}
	if (FStrEq(what, "free"))
	{
		int n = 0;
		bool all = FStrEq(CMD_ARGV(2), "all");
		int only = all ? 0 : Q_atoi(CMD_ARGV(2));
		for (int i = 1; i <= MAX_CLIENTS; i++)
		{
			if ((all || i == only) && (s_pb[i].on || s_sh[i].state != SH_NONE))
			{
				s_pb[i].on = false;
				s_sh[i].state = SH_NONE;
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (UTIL_IsValidPlayer(p) && p->IsBot())
					static_cast<CCSBot *>(p)->LsPracNadeClear();
				n++;
			}
		}
		Answer("free %d", n);
		return;
	}
	if (FStrEq(what, "plant"))
	{
		CmdPlant();
		return;
	}
	if (FStrEq(what, "break"))
	{
		CmdBreak();
		return;
	}
	if (FStrEq(what, "open"))
	{
		CmdOpen();
		return;
	}
	if (FStrEq(what, "show"))
	{
		CmdShow(false);
		return;
	}
	if (FStrEq(what, "simland") && CMD_ARGC() == 3 && !KindId(CMD_ARGV(2)))
	{
		// simland <throwid>: a lineup's landing as a rethrowid of it flies (its own start point and speed)
		LsLineup l;
		if (!LineupOrNone(Q_atoi(CMD_ARGV(2)), &l, "simland"))
			return;
		bool exact = LineupSrc(l);
		Sim sim;
		if (!Simulate(l.kind, l.src, l.vel, gpGlobals->time, nullptr, &sim, 0, FuseNear(l.kind, l.src, l.vel, l.land, nullptr)))
		{
			Answer("simland none");
			return;
		}
		Answer("simland %.1f %.1f %.1f %.2f%s", sim.pop.x, sim.pop.y, sim.pop.z, sim.secs, exact ? "" : " inexact");
		return;
	}
	if (FStrEq(what, "simland"))
	{
		int kind = KindId(CMD_ARGV(2));
		Vector src(Q_atof(CMD_ARGV(3)), Q_atof(CMD_ARGV(4)), Q_atof(CMD_ARGV(5)));
		Vector vel(Q_atof(CMD_ARGV(6)), Q_atof(CMD_ARGV(7)), Q_atof(CMD_ARGV(8)));
		Sim sim;
		// (with a rethrow's fuse: the pop a rethrowid of it gives; [secs] 1.7 for the later think)
		float secs = CMD_ARGC() > 9 ? float(Q_atof(CMD_ARGV(9))) : 1.6f;
		if (!kind || CMD_ARGC() < 9 || !Simulate(kind, src, vel, gpGlobals->time, nullptr, &sim, 0, FuseFor(secs)))
		{
			Answer("simland none");
			return;
		}
		Answer("simland %.1f %.1f %.1f %.2f", sim.pop.x, sim.pop.y, sim.pop.z, sim.secs);
		return;
	}
	if (FStrEq(what, "ev"))
	{
		std::string out;
		while (!s_ev.empty() && (out.empty() || out.size() + 1 + s_ev.front().size() <= 200))
		{
			out += (out.empty() ? "" : "|") + s_ev.front();
			s_ev.pop_front();
		}
		// (gm_practice asks ten times a second: "none" is printed once, when it stops having events,
		// not every time - it filled qconsole.log 7 lines a second, 2026-12-18)
		static bool s_lastNone = false;
		bool none = out.empty();
		AnswerQuiet(!none || !s_lastNone, "%s", none ? "none" : out.c_str());
		s_lastNone = none;
		return;
	}
	if (FStrEq(what, "lineups"))
	{
		int ids[400];
		int n = LsPlansLineupIds(ids, 400);
		std::string out;
		for (int k = 0; k < n && out.size() < 900; k++)
			out += (k ? "," : "") + std::to_string(ids[k]);
		Answer("lineups %d %s", n, out.c_str());
		return;
	}
	if (FStrEq(what, "test"))
	{
		CmdTest();
		return;
	}
	Answer("usage rethrow|rethrowid|back|goto|mark|preview|trail|clear|place|free|plant|break|open|show|simland|tap|nospread|pen|hits|ev|lineups");
}
