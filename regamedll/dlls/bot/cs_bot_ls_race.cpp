/*
*
*   Loner-Strike additions to the CZ bots: Racing (the "race" mode, kit gm_race). The course is read
*   from the map, nothing written for one map:
*
*   - the start: where the vehicles stand (a kart map), else where everyone spawns;
*   - the finish: the trigger furthest from the start along the nav (a kart map's end, where its last
*     sound or scene goes off), else the furthest point the nav reaches;
*   - laps: a course that comes back to the start by another way than it went (a circuit) is raced
*     in laps (gm_race_laps), the start line the finish; one way only, it's a run to the finish;
*   - checkpoints: along the way, about every 700 units, written to maps/<map>.lsr for gm_race
*     (its HUD, places and finish order) - each one a point and how close counts as through it.
*   Each bot races itself: to its next checkpoint, at the wheel of a vehicle if the map has them
*   (bot_ls_ride's driving: the nearest free one, a better driver quicker and smoother), on foot
*   otherwise, shooting out what's breakable across the way (a spawn wall), leaving the others be
*   (no fights in a race unless gm_race_pvp), a slower start for a weaker one.
*
*   ls_mode race on | off      (gm_race, each round)
*   ls_mode race status
*
*/

#include "precompiled.h"
#include <vector>
#include <queue>
#include <functional>

static bool s_raceOn = false;
static int s_raceNavFor = -1;
static float s_raceRoundAt = -2.0f;
static bool s_raceRead = false;

struct RaceCp
{
	Vector at;
	float r;
};
static std::vector<RaceCp> s_cps;	// in order; a circuit's last one is the start line
static std::vector<int> s_cpWay;	// (each checkpoint's place in the course's way: the racing line's gates through them)
static bool s_loop = false;
static float s_courseLen = 0.0f;
static bool s_vehicles = false;
static char s_finishWhy[48] = "";

struct RaceBot
{
	int next = 0;
	int lap = 0;
	bool done = false;
	int life = -1;
	float goAt = 0.0f;			// starts moving (a reaction)
	float thinkAt = 0.0f;
	float shootUntil = 0.0f;
	float lostSince = -1.0f;	// below the course with no way back up (a pit) since then
	float lostFor = 6.0f;		// ...how long till it gives up and starts again (a racer's "kill")
	// (2.0.1: the racing line - which of the lines it drives, where it is on it)
	int tier = -1;
	int lineAt = -1;
	float lineSeenAt = -10.0f;	// last on the line (the drive asked it)
	float lineLimLo = -1.0f, lineLimHi = -1.0f;	// (this learning window: where the line's speed held it back, by distance along)
	float lineWinAt = 0.0f;		// (the window's start)
	float lineEventAt = -10.0f;	// last hit something or went off
	// (what happened: the round's stats line)
	bool raced = false;
	int colls = 0, offs = 0, deaths = 0;
	float lapStart = -1.0f, bestLap = 0.0f, finishAt = 0.0f;
	int place = 0;
	int nades = 0, shots = 0;
	int lastFrags = 0;
	bool pitKilled = false;
	float byPlayerAt = -10.0f;	// last hurt by someone
	float wheelAt = -1.0f;		// (first at the wheel this round: the run's driving time, for the yardstick)
	float lifeAt = -100.0f, killAt = -100.0f;	// (this life began; its own last kill)
	Vector aliveAt;
	// (tests: the drive's state a moment ago, for a death's cause; the wheel's going-nowhere watch)
	float dSpeed = 0.0f, dRevAt = -10.0f, dHitAt = -10.0f, dKartAt = -10.0f, dOff = 0.0f, dAllow = 0.0f;
	Vector stuckFrom;
	float stuckSince = -1.0f;
	bool stuckLogged = false;
	int cpFor = -1;				// (the checkpoint it's been getting no nearer to, the nearest it got, since when)
	float cpBest = 1.0e9f, cpBestAt = 0.0f;
	float sBest = -1.0f;		// (the furthest along the line it got toward that checkpoint)
};
static RaceBot s_rb[MAX_CLIENTS + 1];
static int s_finished = 0;
static int s_pitKills = 0;	// racers that fell where there's no way back and started again (ls_mode race status)

extern cvar_t cv_bot_ls_ride;

// bot_ls_race_off: bits, each a race fix off (0: all on, the default; for A/B tests): 1 the drive's way followed
// point by point (every drive, not only a race's),
// 2 someone at the wheel of another vehicle taken for a teammate on foot (held still beside it), 4 a pinned drive backs no longer,
// 8 the finish any trigger with an area's middle in it 60% of the way along (a pickup's too; not the very end's small one),
// 16 a drive turns into a wall right beside it (a start grid's stall), 32 no easing away from a wall closing in ahead,
// 64 no kart jumps (a drop ahead on the way driven like any bend, the wheel turned in the air), 128 no easing away from
// an open edge (lava, a pit), 256 a racer in a pit with no way back stays there, 512 a drive's way runs as close to walls
// and edges as the nav (a body's width), 1024 a jump's landing not waited for (and backed into),
// 2048 a vehicle it couldn't get into tried again at once, 4096 a vehicle hung on a seam held to till it counts as wedged,
// 8192 a racer standing on a kart's body over its seat stays put crouched (no walking to the seat's middle, no sliding in),
// 16384 a drive queued behind stopped karts backs off at once, and kart-against-kart counts toward giving the kart up like a wall,
// 32768 getting in from beside a kart walks straight at its seat (no going round to its front or back, no ducking in),
// 65536 a vehicle counts as under a player by its groundentity alone (stale for a moment after a respawn),
// 131072 no planned hop into a kart's seat (2.0.1: the run-up, the takeoff and the speed flown over the game's hulls first),
// 262144 a kart race's course by nav length alone (2.0.1: where a kart barely fits costs more)
cvar_t cv_bot_ls_race_off = { "bot_ls_race_off", "0", 0, 0.0f, nullptr };

bool LsRaceOff(int bit)
{
	return (int(cv_bot_ls_race_off.value) & bit) != 0;
}

// A new map starts with no race (ServerActivate, before the plugins' plugin_cfg): Racing's plugin turns
// it on again on a race map. Its "ls_mode race off" from plugin_end is queued, and the queue runs while
// the next map loads (InstallGameRules' exec game.cfg), when the brain takes no commands: the race stayed
// on into the next mode's map, and Classic's bots raced instead of fighting (1.2, after Racing)
static void LsRaceLineReset();

void LsRaceMapStart()
{
	s_raceOn = false;
	s_raceRead = false;
	s_raceNavFor = -1;
	s_raceRoundAt = -2.0f;
	s_cps.clear();
	s_loop = false;
	s_courseLen = 0.0f;
	s_vehicles = false;
	s_finishWhy[0] = '\0';
	s_finished = 0;
	s_pitKills = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_rb[i] = RaceBot();
	LsRaceLineReset();
}

bool LsRaceOn()
{
	return s_raceOn && !TheNavAreaList.empty();
}

static int RaceLaps()
{
	if (!s_loop)
		return 1;
	float laps = CVAR_GET_FLOAT("gm_race_laps");
	return laps >= 1.0f ? int(laps) : 3;
}

// Through a checkpoint: within its reach (a little height either way)
static bool Through(const RaceCp &cp, const Vector &pos)
{
	return (cp.at - pos).Make2D().IsLengthLessThan(cp.r) && Q_fabs(cp.at.z - pos.z) < 220.0f;
}

static void RaceWrite()
{
	char gd[256], path[512];
	GET_GAME_DIR(gd);
	Q_snprintf(path, sizeof(path), "%s/maps/%s.lsr", gd, STRING(gpGlobals->mapname));
	FILE *f = fopen(path, "wt");
	if (!f)
		return;
	fprintf(f, "// Loner-Strike race course (bot brain): loop laps count, then a checkpoint a line: x y z reach\n");
	fprintf(f, "%d %d %d\n", s_loop ? 1 : 0, RaceLaps(), int(s_cps.size()));
	for (const RaceCp &cp : s_cps)
		fprintf(f, "%.0f %.0f %.0f %.0f\n", cp.at.x, cp.at.y, cp.at.z, cp.r);
	fclose(f);
}

static float RoadTo(const Vector &c, const Vector2D &ax, float sgn, float maxd, bool *drop = nullptr);
static std::vector<float> s_areaMul;	// (a kart race: each area's cost, dear where a kart barely fits)

// Nav distances from one area over every walkable link (blocked areas skipped); parents for the way back
static void Dijkstra(const std::vector<CNavArea *> &areas, int from, const std::vector<char> &blocked, std::vector<float> &dist, std::vector<int> &parent)
{
	size_t n = areas.size();
	dist.assign(n, 1.0e30f);
	parent.assign(n, -1);
	if (from < 0)
		return;
	std::vector<std::pair<unsigned int, int>> ids(n);
	for (size_t i = 0; i < n; i++)
		ids[i] = { areas[i]->GetID(), int(i) };
	std::sort(ids.begin(), ids.end());
	auto idx = [&](const CNavArea *a) -> int {
		auto it = std::lower_bound(ids.begin(), ids.end(), std::make_pair(a->GetID(), -1));
		return it != ids.end() && it->first == a->GetID() ? it->second : -1;
	};
	typedef std::pair<float, int> QE;
	std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
	dist[from] = 0.0f;
	q.push({ 0.0f, from });
	while (!q.empty())
	{
		QE e = q.top();
		q.pop();
		if (e.first > dist[e.second])
			continue;
		CNavArea *a = areas[e.second];
		for (int d = 0; d < NUM_DIRECTIONS; d++)
		{
			int cnt = a->GetAdjacentCount(NavDirType(d));
			for (int k = 0; k < cnt; k++)
			{
				CNavArea *b = a->GetAdjacentArea(NavDirType(d), k);
				int j = b ? idx(b) : -1;
				if (j < 0 || blocked[j])
					continue;
				float nd = e.first + (*b->GetCenter() - *a->GetCenter()).Length() * (s_areaMul.size() == n ? s_areaMul[j] : 1.0f);
				if (nd < dist[j])
				{
					dist[j] = nd;
					parent[j] = e.second;
					q.push({ nd, j });
				}
			}
		}
	}
}

static void LineBuild(const std::vector<CNavArea *> &areas, const std::vector<int> &way);

static void RaceRead()
{
	s_cps.clear();
	s_cpWay.clear();
	s_loop = false;
	s_courseLen = 0.0f;
	s_raceRead = true;
	std::vector<CNavArea *> areas(TheNavAreaList.begin(), TheNavAreaList.end());
	size_t n = areas.size();
	if (n < 2)
		return;
	// the start: the vehicles, else the spawns
	Vector sum(0, 0, 0);
	int cnt = 0;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "func_vehicle")) != nullptr)
	{
		sum = sum + (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f;
		cnt++;
	}
	s_vehicles = cnt > 0;
	if (!cnt)
	{
		const char *spawns[] = { "info_player_start", "info_player_deathmatch" };
		for (const char *cls : spawns)
		{
			pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
			{
				sum = sum + pEnt->pev->origin;
				cnt++;
			}
		}
	}
	if (!cnt)
		return;
	Vector start = sum * (1.0f / float(cnt));
	// (the floor under it: a spawn high in the sky over the karts drops onto it)
	CNavArea *pStart = TheNavAreaGrid.GetNavArea(&start, 2000.0f);
	if (!pStart)
		pStart = TheNavAreaGrid.GetNearestNavArea(&start, true);
	int si = -1;
	for (size_t i = 0; i < n; i++)
		if (areas[i] == pStart)
			si = int(i);
	if (si < 0)
		return;
	std::vector<char> blocked(n, 0);
	std::vector<float> dist;
	std::vector<int> parent;
	// (a kart race: the course where a kart fits - an area whose road there is narrower than a kart and a hand either side,
	// by the same floor and wall traces as the line's gates, costs six times its length. The live pack nav's lower lane has
	// a 60-wide gap between a rock and the lava as its shortest way; the way over the hump beside the rock is the kart's)
	s_areaMul.clear();
	if (s_vehicles && !LsRaceOff(262144))
	{
		s_areaMul.assign(n, 1.0f);
		static const Vector2D axes[4] = { Vector2D(1, 0), Vector2D(0, 1), Vector2D(0.7071f, 0.7071f), Vector2D(0.7071f, -0.7071f) };
		for (size_t i = 0; i < n; i++)
		{
			Vector c = *areas[i]->GetCenter();
			float narrow = 1.0e9f;
			for (const Vector2D &ax : axes)
				narrow = Q_min(narrow, RoadTo(c, ax, -1.0f, 96.0f) + RoadTo(c, ax, 1.0f, 96.0f));
			if (narrow < 84.0f)
				s_areaMul[i] = 6.0f;
		}
	}
	// (the weighted way only picks the route; the finish, the far end and a circuit are judged by plain nav length, as before:
	// weighted, the end pad behind its narrow doors looked further than it is and the course stopped short of it)
	std::vector<float> distW;
	std::vector<int> parentW;
	if (!s_areaMul.empty())
		Dijkstra(areas, si, blocked, distW, parentW);
	std::vector<float> mulKeep;
	mulKeep.swap(s_areaMul);
	Dijkstra(areas, si, blocked, dist, parent);
	mulKeep.swap(s_areaMul);
	int far = si;
	for (size_t i = 0; i < n; i++)
		if (dist[i] < 1.0e29f && dist[i] > dist[far])
			far = int(i);
	// the finish: the trigger furthest along, if it's most of the way. (Not a pickup's: he_kart-race's item box
	// trigger, 32 units across, sat on an area's middle three quarters of the way along and was raced to as the
	// finish - two more stretches of the track after it. A finish is a line across the way: an area under it
	// counts, not only one whose middle is in it)
	// And any trigger at the very end of the way (19/20 of it or more), however small: he_kart-race's real
	// finish is an 80-unit pad past the lower course, end_scene's trigger
	bool oldFin = LsRaceOff(8);
	int fin = far;
	Vector finLo(0, 0, 0), finHi(0, 0, 0);
	Q_strlcpy(s_finishWhy, "the furthest the nav goes");
	float bestTrig = -1.0f;
	const char *trigs[] = { "trigger_multiple", "trigger_once" };
	for (const char *cls : trigs)
	{
		pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
		{
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
			bool small = !oldFin && Q_max(hi.x - lo.x, hi.y - lo.y) < 96.0f;
			for (size_t i = 0; i < n; i++)
			{
				const Vector *c = areas[i]->GetCenter();
				if (dist[i] > 1.0e29f || c->z + 40.0f < lo.z || c->z > hi.z + 20.0f)
					continue;
				if (oldFin)
				{
					if (c->x < lo.x || c->x > hi.x || c->y < lo.y || c->y > hi.y)
						continue;
				}
				else
				{
					const Extent *e = areas[i]->GetExtent();
					if (e->hi.x < lo.x || e->lo.x > hi.x || e->hi.y < lo.y || e->lo.y > hi.y)
						continue;
				}
				if (small && dist[i] < 0.95f * dist[far])
					continue;
				if (dist[i] > bestTrig)
				{
					bestTrig = dist[i];
					if (dist[i] >= (oldFin ? 0.6f : 0.75f) * dist[far])
					{
						fin = int(i);
						finLo = lo;
						finHi = hi;
						Q_snprintf(s_finishWhy, sizeof(s_finishWhy), "a %s at the end", cls);
					}
				}
			}
		}
	}
	// the way there (where a kart fits, in a kart race)
	std::vector<int> way;
	const std::vector<int> &wayParent = parentW.size() == parent.size() && distW[fin] < 1.0e29f ? parentW : parent;
	for (int i = fin; i >= 0; i = wayParent[i])
		way.push_back(i);
	std::reverse(way.begin(), way.end());
	// a circuit: back from the far end to the start another way (the way out kept out of, bar its ends)
	float out = dist[fin];
	{
		std::vector<char> block(n, 0);
		for (size_t k = 3; k + 3 < way.size(); k++)
			block[way[k]] = 1;
		std::vector<float> d2;
		std::vector<int> p2;
		std::vector<float> mulKeep2;
		mulKeep2.swap(s_areaMul);
		Dijkstra(areas, far, block, d2, p2);
		mulKeep2.swap(s_areaMul);
		float back = d2[si];
		if (back < 1.0e29f && back > 0.5f * dist[far] && back < 2.5f * dist[far] && dist[far] > 1500.0f)
		{
			s_loop = true;
			way.clear();
			for (int i = far; i >= 0; i = parent[i])
				way.push_back(i);
			std::reverse(way.begin(), way.end());
			std::vector<int> ret;
			for (int i = si; i >= 0; i = p2[i])
				ret.push_back(i);	// (parents point back toward the far end: si ... far)
			std::reverse(ret.begin(), ret.end());	// far ... si
			for (size_t k = 1; k < ret.size(); k++)
				way.push_back(ret[k]);
			out = dist[far] + back;
			Q_strlcpy(s_finishWhy, "a circuit: back at the start");
		}
	}
	// checkpoints along it
	float step = 700.0f, run = 0.0f;
	s_courseLen = out;
	float reach = s_vehicles ? 300.0f : 220.0f;
	for (size_t k = 1; k < way.size(); k++)
	{
		Vector a = *areas[way[k - 1]]->GetCenter(), b = *areas[way[k]]->GetCenter();
		run += (b - a).Length();
		// (no checkpoint where a jump lands: a kart flies far past the foot of the lip, over it too high to count, and
		// was sent back for it - the next one a stretch on from the drop)
		Vector lip, land;
		areas[way[k - 1]]->GetClosestPointOnArea(&b, &lip);
		areas[way[k]]->GetClosestPointOnArea(&lip, &land);
		if (lip.z - land.z > 150.0f && (lip - land).Make2D().IsLengthLessThan(64.0f) && k + 1 < way.size() && !LsRaceOff(64))
		{
			run = 0.0f;
			continue;
		}
		if (run >= step || k + 1 == way.size())
		{
			RaceCp cp;
			cp.at = b;
			// (the area's width counts: a wide road's checkpoint is wider)
			const Extent *e = areas[way[k]]->GetExtent();
			cp.r = Q_max(reach, 0.5f * Q_min(e->SizeX(), e->SizeY()));
			// (the finish of a one-way course on a trigger: in it, not near it - a pad behind doors that shut once
			// someone's in is won by getting in, not by driving up to the doors)
			if (k + 1 == way.size() && !s_loop && finHi.x > finLo.x && Q_max(finHi.x - finLo.x, finHi.y - finLo.y) < 96.0f && !LsRaceOff(8))
			{
				cp.at = Vector((finLo.x + finHi.x) * 0.5f, (finLo.y + finHi.y) * 0.5f, b.z);
				cp.r = Q_max(48.0f, 0.5f * Q_min(finHi.x - finLo.x, finHi.y - finLo.y) + 24.0f);
			}
			s_cps.push_back(cp);
			s_cpWay.push_back(int(k));
			run = 0.0f;
		}
	}
	RaceWrite();
	LineBuild(areas, way);
	CONSOLE_ECHO("ls_mode race: %s course, %.0f units, %d checkpoints, the finish %s%s\n", s_loop ? "a circuit" : "a one-way", s_courseLen, int(s_cps.size()), s_finishWhy,
		s_vehicles ? ", in vehicles" : ", on foot");
}

static void RaceStatsLog();
static void LearnSave();
static void LineLearnTick(CCSBot *me, RaceBot &r);
static float LineSOf(const RaceBot &r);
bool LsRaceFightOwns(CCSBot *me);
bool LsRaceNew(CBasePlayer *p);
void LsRaceLineEvent(CBasePlayer *bot, int what);
bool LsDriveState(CBasePlayer *bot, float *speed, Vector *at, bool *reversing, float *hitAt);
struct RFight;
static void RFightReset(int i);

static void RaceUpkeep()
{
	float roundAt = CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
	if (s_raceNavFor != g_lsNavLoads || !s_raceRead)
	{
		s_raceNavFor = g_lsNavLoads;
		RaceRead();
	}
	if (roundAt != s_raceRoundAt)
	{
		// (the round that ended: its results in the log, what was learned kept)
		RaceStatsLog();
		LearnSave();
		s_raceRoundAt = roundAt;
		s_finished = 0;
		for (int i = 0; i <= MAX_CLIENTS; i++)
		{
			s_rb[i] = RaceBot();
			RFightReset(i);
		}
	}
}

// The race leaves the others be (gm_race_pvp 0): no fights
bool LsRaceLetsBe()
{
	return LsRaceOn() && CVAR_GET_FLOAT("gm_race_pvp") <= 0.0f;
}

// Each think: on to its next checkpoint (true: the race ran its think)
bool CCSBot::LsRaceTick()
{
	if (!LsRaceOn() || !IsAlive())
		return false;
	RaceUpkeep();
	if (s_cps.empty())
		return false;
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	RaceBot &r = s_rb[me];
	float now = gpGlobals->time;
	float skill = GetProfile() ? GetProfile()->GetSkill() : 0.5f;
	r.raced = true;
	if (r.life != m_iDeaths)
	{
		// (a death on the way: off the course - a fall, the lava - unless someone killed it)
		if (r.life >= 0)
		{
			r.deaths++;
			if (r.pitKilled)
				r.pitKilled = false;
			else if (r.byPlayerAt < r.lineSeenAt - 2.0f)
			{
				UTIL_LogPrintf("ls_race_death \"%s\" arm %s at %.0f %.0f %.0f line %d speed %.0f allow %.0f off %.0f rev %.1f hit %.1f kart %.1f online %.1f\n", STRING(pev->netname),
					LsRaceNew(this) ? "new" : "old", r.aliveAt.x, r.aliveAt.y, r.aliveAt.z, r.lineAt, r.dSpeed, r.dAllow, r.dOff, now - r.dRevAt, now - r.dHitAt, now - r.dKartAt, now - r.lineSeenAt);
				r.lineSeenAt = now;	// (the line where it was when it died: learned from)
				LsRaceLineEvent(this, 2);
			}
		}
		// (a new life: the race from where it is - the checkpoints it got through stand; the clock on getting nearer the next
		// starts again: it didn't, and each respawn was killed again at once, every three seconds)
		r.cpFor = -1;
		r.lostSince = -1.0f;
		r.lifeAt = now;
		r.life = m_iDeaths;
		r.goAt = now + RANDOM_FLOAT(0.15f, 0.4f) + (1.0f - skill) * RANDOM_FLOAT(0.2f, 1.0f);
	}
	// (a racer's own kill - from a pit, or a checkpoint it can't get back to - never in a life's first 12 s and never twice in
	// 20 s: a respawn is a fresh start, not another kill. The live pack navs had bots killed again 3 s after a respawn)
	bool mayKill = now - r.lifeAt > 12.0f && now - r.killAt > 20.0f;
	if (GetAttacker() && GetTimeSinceAttacked() < 1.5f)
		r.byPlayerAt = now;
	r.aliveAt = pev->origin;	// (where it last was alive: a death's place, for the log)
	// (tests: the wheel's state, and stuck at it - under 100 units in 10 s at the wheel, once an episode, in the log)
	{
		float sp;
		Vector vat;
		bool rev;
		float hit;
		if (LsDriveState(this, &sp, &vat, &rev, &hit))
		{
			r.dSpeed = sp;
			if (rev)
				r.dRevAt = now;
			r.dHitAt = hit;
			if (r.stuckSince < 0.0f || (vat - r.stuckFrom).Make2D().IsLengthGreaterThan(100.0f))
			{
				r.stuckFrom = vat;
				r.stuckSince = now;
				r.stuckLogged = false;
			}
			else if (now - r.stuckSince > 10.0f && !r.stuckLogged && !r.done)
			{
				r.stuckLogged = true;
				UTIL_LogPrintf("ls_race_stuck \"%s\" arm %s at %.0f %.0f %.0f next %d line %d off %.0f speed %.0f rev %d hit %.1f\n", STRING(pev->netname), LsRaceNew(this) ? "new" : "old",
					vat.x, vat.y, vat.z, r.next, r.lineAt, r.dOff, sp, rev ? 1 : 0, now - hit);
			}
		}
		else
			r.stuckSince = -1.0f;
	}
	if (now < r.goAt || IsOnLadder())
		return true;
	// (the clock from the end of the countdown on the line)
	if (r.lapStart < 0.0f && CSGameRules() && !CSGameRules()->IsFreezePeriod())
		r.lapStart = now;
	// fallen where there's no way back to the course - a pit beside he_kart-race's lower track, no nav anywhere at its
	// level: a racer types kill and starts again from the start (the checkpoints got through stand), after a few seconds
	// of looking for a way out. (Stuck there, they sat out the rest of the race)
	if (!LsRaceOff(256) && now >= r.thinkAt)
	{
		Vector at = pev->origin;
		CNavArea *under = TheNavAreaGrid.GetNavArea(&at, 120.0f);
		CNavArea *nearest = under ? under : TheNavAreaGrid.GetNearestNavArea(&at, false);
		// (below the nearest of the nav: a racer waiting up in a spawn tower, or on a trapdoor the nav has no area on, isn't lost)
		bool lost = !under && nearest && nearest->GetCenter()->z > at.z + 90.0f;
		if (!lost)
			r.lostSince = -1.0f;
		else if (r.lostSince < 0.0f)
		{
			r.lostSince = now;
			r.lostFor = RANDOM_FLOAT(4.0f, 9.0f);
		}
		else if (now - r.lostSince > r.lostFor && (pev->flags & FL_ONGROUND) && mayKill)
		{
			r.lostSince = -1.0f;
			r.killAt = now;
			UTIL_LogPrintf("ls_race_kill \"%s\" why pit at %.0f %.0f %.0f next %d life %.0f\n", STRING(pev->netname), at.x, at.y, at.z, r.next, now - r.lifeAt);
			s_pitKills++;
			r.offs++;
			r.pitKilled = true;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_mode race: %.1f %s fell where there's no way back (%.0f %.0f %.0f): kill, from the start again\n", now, STRING(pev->netname), at.x, at.y, at.z);
			ClientKill(edict());
			return true;
		}
	}
	// (2.0.1: no nearer its next checkpoint in 30 s - one it went past wide on a one-way course with a drop, no way back up:
	// a racer types kill and starts again with what it got through, as it does from a pit. A bot circled at the end of
	// he_kart-race's lower course for minutes with checkpoint 8, up on the top track, still to get)
	// (only at the wheel: on foot - a wrecked kart in a race with fights, every kart taken - the straight line to the next
	// checkpoint can stay as long as that while the way there winds, and respawning only put it back on foot at the start:
	// a kill every 30 s, 50 a server in fights)
	if (!r.done && LsRaceNew(this) && !LsRaceOff(256) && !LsDriving(this))
		r.cpFor = -1;
	else if (!r.done && LsRaceNew(this) && !LsRaceOff(256))
	{
		float dcp = (s_cps[Q_min(r.next, int(s_cps.size()) - 1)].at - pev->origin).Length();
		// (and along the line: back from the start after a respawn, the course runs away from a checkpoint far round it for
		// longer than that - stalled kills fired at the start on the live pack nav's 37-checkpoint course)
		float sOn = now - r.lineSeenAt < 1.0f ? LineSOf(r) : -1.0f;
		int key = r.next + 1000 * r.lap;
		if (r.cpFor != key)
		{
			r.cpFor = key;
			r.cpBest = dcp;
			r.sBest = sOn;
			r.cpBestAt = now;
		}
		else if (dcp < r.cpBest - 300.0f || (sOn >= 0.0f && sOn > r.sBest + 300.0f))
		{
			r.cpBest = Q_min(r.cpBest, dcp);
			r.sBest = Q_max(r.sBest, sOn);
			r.cpBestAt = now;
		}
		else if (now - r.cpBestAt > 30.0f && (pev->flags & FL_ONGROUND) && mayKill)
		{
			r.cpBestAt = now;
			r.killAt = now;
			UTIL_LogPrintf("ls_race_kill \"%s\" why stalled at %.0f %.0f %.0f next %d life %.0f\n", STRING(pev->netname), pev->origin.x, pev->origin.y, pev->origin.z, r.next, now - r.lifeAt);
			s_pitKills++;
			r.offs++;
			r.pitKilled = true;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_mode race: %.1f %s no nearer checkpoint %d in 30 s: kill, from the start again\n", now, STRING(pev->netname), r.next);
			ClientKill(edict());
			return true;
		}
	}
	// through the next one (and any it skipped past, nearer the one after)
	int n = int(s_cps.size());
	if (!r.done)
	{
		Vector at = pev->origin;
		while (!r.done && Through(s_cps[r.next], at))
		{
			r.next++;
			if (r.next >= n)
			{
				r.lap++;
				r.next = 0;
				if (r.lapStart > 0.0f)
				{
					float lt = now - r.lapStart;
					r.bestLap = r.bestLap > 0.0f ? Q_min(r.bestLap, lt) : lt;
					UTIL_LogPrintf("ls_race_lap \"%s\" team %d arm %s lap %d secs %.2f colls %d offs %d\n", STRING(pev->netname), m_iTeam, LsRaceNew(this) ? "new" : "old", r.lap, lt, r.colls, r.offs);
				}
				r.lapStart = now;
				if (r.lap >= RaceLaps())
				{
					r.done = true;
					s_finished++;
					r.place = s_finished;
					r.finishAt = now;
					if (cv_bot_ls_trace.value > 0.0f)
						CONSOLE_ECHO("ls_mode race: %.1f %s finished, %d%s\n", now, STRING(pev->netname), s_finished, s_finished == 1 ? "st" : s_finished == 2 ? "nd" : s_finished == 3 ? "rd" : "th");
				}
			}
		}
	}
	if (r.done)
	{
		if (cv_bot_ls_ride.value > 0.0f)
			LsDriveStop(this);
		return false;	// (over the line: free to do as it likes)
	}
	// (2.0.1: what's learned of the line; fights on the way, with fights on)
	LineLearnTick(this, r);
	if (LsRaceFightOwns(this))
		LsRaceFight();
	if (now < r.thinkAt)
		return true;
	r.thinkAt = now + RANDOM_FLOAT(0.2f, 0.35f);
	const RaceCp &cp = s_cps[r.next];
	// at the wheel if there's a vehicle for it
	if (s_vehicles && cv_bot_ls_ride.value > 0.0f)
	{
		LsDriveGoal(this, cp.at, true);
		if (LsDriving(this))
			return true;
	}
	// on foot: running for it, shooting out what's breakable across the way
	if (now < r.shootUntil)
		return true;
	Vector eye = EyePosition();
	Vector ahead = m_pathLength > 0 && m_pathIndex < m_pathLength ? m_path[m_pathIndex].pos : cp.at;
	ahead.z = eye.z - 10.0f;
	TraceResult tr;
	UTIL_TraceLine(eye, eye + (ahead - eye).Normalize() * 160.0f, dont_ignore_monsters, ignore_glass, ENT(pev), &tr);
	CBaseEntity *pHit = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
	if (pHit && FClassnameIs(pHit->pev, "func_breakable") && pHit->pev->takedamage != DAMAGE_NO && pHit->pev->health < 3000.0f)
	{
		Vector at = tr.vecEndPos;
		SetLookAt("Loner-Strike: race - shoot it out", &at, PRIORITY_HIGH, 0.6f);
		if (IsUsingKnife() || IsUsingGrenade())
			EquipBestWeapon(MUST_EQUIP);
		if (IsUsingKnife())
			PrimaryAttack();
		else
			PrimaryAttack();
		r.shootUntil = now + 0.25f;
		LsWhy("race: shooting the way open");
		return true;
	}
	if (LsModeMove(cp.at, true))
		LsWhy("race: on to the next checkpoint");
	ForceRun(0.5f);
	return true;
}

// ---- 2.0.1: the racing line, speed by the vehicle's own physics, learned per map ------------------------------------
//
// How a func_vehicle drives (vehicle.cpp, the same for everyone): it goes where its nose points (no slip); the wheel has
// 8 notches each way and turns the nose 10 degrees a second a notch whatever the speed (80 at full lock), so the
// tightest bend at speed v has a radius of v / 1.4; each command with the gas down adds a step of speed (a table by
// speed and the map's acceleration), each with the brake down takes 1.25% of top speed off, and off both it coasts
// down 200 a second. A notch is a press of the key at most every 0.05 s, and a wheel let go comes back a notch a
// tenth. So a racer's game that sends a command a frame gets up to speed and brakes three times as hard as one
// sending 30 a second - the bots' old rate (LsDriveFast: a command a frame at the wheel, as a person's game).
//
// The line: through the gates between the course's areas (each widened to the road's real width by traces at a
// kart's height, a kart's half and a hand in from a wall or an open edge), pulled tight (the inside of every bend)
// and then smoothed for the least bending (out, in to the apex, out again). The best racers drive that line; weaker
// ones a line nearer the middle of the road. Speed: each point's safe speed is the turn rate it can hold times the
// radius of the line there; braking comes before it from how hard the vehicle brakes, and the racer's reaction.
// Learned per map (maps/<map>.lsrl, a factor per gate): a racer that hits something or goes off takes the bend before
// it slower next time; one held back by the line's speed with nothing going wrong a little faster.

cvar_t cv_bot_ls_race_ab = { "bot_ls_race_ab", "0", 0, 0.0f, nullptr };	// tests: 0 all racers the 2.0.1 driver, 1 T old / CT new, 2 T new / CT old, 3 all old
cvar_t cv_bot_ls_race_learn = { "bot_ls_race_learn", "1", 0, 1.0f, nullptr };	// 1 learn each map's braking points and corner speeds (maps/<map>.lsrl), 2 learn but don't read the file, 0 neither

// The 2.0.1 driver for this player (bot_ls_race_ab splits a server for head-to-head tests)
bool LsRaceNew(CBasePlayer *p)
{
	int ab = int(cv_bot_ls_race_ab.value);
	if (ab <= 0)
		return true;
	if (ab >= 3)
		return false;
	// (by team; Death Race has everyone on one team: by odd and even slots)
	bool t = p && (LsDraceOn() ? (p->entindex() & 1) != 0 : p->m_iTeam == TERRORIST);
	return ab == 1 ? !t : t;
}

struct RGate
{
	Vector c;			// the portal's middle
	Vector2D ax;		// along the gate
	float lo = 0.0f, hi = 0.0f;	// where the line may cross it (along ax from c)
	float t = 0.0f;		// where it does
	bool fixed = false;	// (a jump's lip or its landing: the line goes through that point)
	bool air = false;	// (from here to the next gate it's in the air)
	float cpR = 0.0f;	// (a checkpoint's gate: no wider than this either way)
};
struct RPt
{
	Vector p;
	float s = 0.0f;		// along the line
	float r = 1.0e5f;	// the line's radius here
	int g = 0;			// the gate it's after
	bool air = false;
	float room = 0.0f;	// (the road's width here, the gate's usable span: a narrow place - a choke - for a grenade)
	bool crest = false;	// (the top of a rise: fast over it, a kart flies and lands off its line)
};
static const int LINE_TIERS = 3;
static const float s_tierW[LINE_TIERS] = { 0.5f, 0.78f, 1.0f };
static std::vector<RGate> s_gates;
static std::vector<RPt> s_line[LINE_TIERS];
static float s_lineLen[LINE_TIERS];
static std::vector<float> s_cpS[LINE_TIERS];	// each checkpoint's place along each line
static bool s_lineOk = false;
static std::vector<float> s_learn;	// per gate
static bool s_learnDirty = false;
static float s_lineHalf = 28.0f;
static float s_lineTop = 0.0f, s_lineAccel = 5.0f;	// (the map's vehicles: top speed, acceleration key)
static float s_idealLap = 0.0f;
static unsigned int s_lineSig = 0;
struct RPick { Vector at; float r; float s; };	// an item box on the way (a trigger that hands out a grenade or a gun), where along the best line
static std::vector<RPick> s_picks;
struct RHurt { Vector lo, hi; };
static std::vector<RHurt> s_hurts;

// A floor that's no road: in a liquid (he_kart-race's lower course runs beside lava pools - func_water, the engine's own
// contents) or under a hurt that's on
static bool Liquid(const Vector &floor)
{
	int c = UTIL_PointContents(floor + Vector(0, 0, 1.0f));	// (just over the floor: a pool 24 deep whose floor rises to 2 under its top still counts)
	return c == CONTENTS_WATER || c == CONTENTS_SLIME || c == CONTENTS_LAVA;
}

// A floor that can go: a door, a breakable, a moving brush under it (the live nav's pool bend has a trapdoor over lava; he's
// middle has glass) - no road, however solid it is now
static bool Unsafe(const TraceResult &tr)
{
	if (!tr.pHit || tr.pHit == INDEXENT(0))
		return false;
	const char *c = STRING(tr.pHit->v.classname);
	return !Q_strncmp(c, "func_door", 9) || !Q_strcmp(c, "func_breakable") || !Q_strcmp(c, "func_plat") || !Q_strncmp(c, "func_train", 10)
		|| !Q_strcmp(c, "func_pendulum") || !Q_strcmp(c, "func_rotating") || !Q_strcmp(c, "func_pushable");
}

static bool InHurt(const Vector &p)
{
	for (const RHurt &h : s_hurts)
		if (p.x >= h.lo.x && p.x <= h.hi.x && p.y >= h.lo.y && p.y <= h.hi.y && p.z >= h.lo.z - 8.0f && p.z <= h.hi.z + 8.0f)
			return true;
	return false;
}

// How far the road goes from a gate's middle one way along it, at a kart's height: to a wall, an open edge or a hurt
static float RoadTo(const Vector &c, const Vector2D &ax, float sgn, float maxd, bool *drop)
{
	if (drop)
		*drop = false;
	Vector base = c + Vector(0, 0, 30.0f), dir(ax.x * sgn, ax.y * sgn, 0.0f);
	TraceResult tr;
	// (walls drawn invisible - a map's clip brushes, rendered see-through - are as solid to a kart: seen here)
	UTIL_TraceLine(base, base + dir * maxd, ignore_monsters, dont_ignore_glass, nullptr, &tr);
	if (tr.fStartSolid)
		return 0.0f;
	// (a wall stops it; a slope it runs into - a hump's rise - is for the floor steps below to judge)
	float free = tr.vecPlaneNormal.z < 0.6f ? maxd * tr.flFraction : maxd;
	// (and low down: a kerb or a block lower than a kart's middle stops it too - its own front feels at 16)
	UTIL_TraceLine(c + Vector(0, 0, 14.0f), c + Vector(0, 0, 14.0f) + dir * free, ignore_monsters, dont_ignore_glass, nullptr, &tr);
	if (!tr.fStartSolid && tr.vecPlaneNormal.z < 0.6f)
		free *= tr.flFraction;
	// (the floor each 16 along: a road edge is no floor, a liquid (the live pack nav's lower course runs between lava pools),
	// an active hurt, or a step down or up a kart can't take in 16 - more than 18, a slope steeper than about 45 degrees.
	// A gentle hump is road: the way round the rock on the lower lane goes over one 30 high)
	float prevZ = c.z;
	for (float r = 16.0f; r <= free + 0.1f; r += 16.0f)
	{
		Vector p = base + dir * r;
		p.z = Q_max(base.z, prevZ + 30.0f);
		UTIL_TraceLine(p, p - Vector(0, 0, 30.0f + 48.0f), ignore_monsters, ignore_glass, nullptr, &tr);
		if (tr.flFraction >= 1.0f || tr.fStartSolid || tr.vecEndPos.z < prevZ - 18.0f || InHurt(tr.vecEndPos) || Liquid(tr.vecEndPos) || Unsafe(tr))
		{
			if (drop)
				*drop = true;
			// (a floor that can open - the pool bend's trapdoor - a kart's width more: karts alongside shove each other onto it)
			if (tr.flFraction < 1.0f && !tr.fStartSolid && Unsafe(tr))
				return Q_max(0.0f, r - 16.0f - 40.0f);
			return Q_max(0.0f, r - 16.0f);
		}
		if (tr.vecEndPos.z > prevZ + 18.0f)
			return Q_max(0.0f, r - 16.0f);
		prevZ = tr.vecEndPos.z;
	}
	return free;
}

static Vector GatePt(const RGate &g, float t)
{
	return Vector(g.c.x + g.ax.x * t, g.c.y + g.ax.y * t, g.c.z);
}

// Where the line from a to b crosses the gate's line (false: about parallel)
static bool CrossGate(const RGate &g, const Vector2D &a, const Vector2D &b, float *t)
{
	Vector2D d = b - a;
	float den = d.x * g.ax.y - d.y * g.ax.x;
	if (Q_fabs(den) < 1.0e-3f)
		return false;
	Vector2D w = g.c.Make2D() - a;
	*t = -(w.x * d.y - w.y * d.x) / den;
	return true;
}

static void LineSample(int tier, bool loop)
{
	std::vector<RPt> &L = s_line[tier];
	L.clear();
	int n = int(s_gates.size());
	float w = s_tierW[tier];
	std::vector<Vector> P(n);
	for (int i = 0; i < n; i++)
	{
		const RGate &g = s_gates[i];
		float mid = 0.5f * (g.lo + g.hi);
		P[i] = GatePt(g, g.fixed ? g.t : mid + (g.t - mid) * w);
	}
	int segs = loop ? n : n - 1;
	float s = 0.0f;
	for (int i = 0; i < segs; i++)
	{
		Vector a = P[i], b = P[(i + 1) % n];
		float len = (b - a).Make2D().Length();
		int k = Q_max(1, int(len / 32.0f));
		for (int j = 0; j < k; j++)
		{
			RPt pt;
			float u = float(j) / float(k);
			pt.p = a + (b - a) * u;
			pt.s = s + len * u;
			pt.g = i;
			pt.air = s_gates[i].air;
			pt.room = s_gates[i].hi - s_gates[i].lo;
			L.push_back(pt);
		}
		s += len;
	}
	if (!loop)
	{
		RPt pt;
		pt.p = P[n - 1];
		pt.s = s;
		pt.g = n - 1;
		L.push_back(pt);
	}
	s_lineLen[tier] = s;
	// the radius at each point: the circle through the points 64 back and 64 on (the air: no bend)
	int m = int(L.size());
	std::vector<float> r(m, 1.0e5f);
	for (int j = 0; j < m; j++)
	{
		if (L[j].air)
			continue;
		int ja = j - 2, jb = j + 2;
		if (loop)
		{
			ja = (ja + m) % m;
			jb = jb % m;
		}
		else if (ja < 0 || jb >= m)
			continue;
		Vector2D a = L[ja].p.Make2D(), b = L[j].p.Make2D(), c = L[jb].p.Make2D();
		float ab = (b - a).Length(), bc = (c - b).Length(), ca = (a - c).Length();
		float cross = Q_fabs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
		if (cross > 1.0e-2f)
			r[j] = Q_min(1.0e5f, ab * bc * ca / (2.0f * cross));
	}
	// (crests: the line higher here than halfway between 64 back and 64 on - the hump beside the lower lane's rock threw
	// karts off it into the lava; the real floor under the line, not the gates' straight interpolation)
	std::vector<float> fz(m, 0.0f);
	for (int j = 0; j < m; j++)
	{
		TraceResult tr;
		UTIL_TraceLine(L[j].p + Vector(0, 0, 60.0f), L[j].p - Vector(0, 0, 60.0f), ignore_monsters, ignore_glass, nullptr, &tr);
		fz[j] = tr.flFraction < 1.0f && !tr.fStartSolid ? tr.vecEndPos.z : L[j].p.z;
	}
	for (int j = 2; j + 2 < m; j++)
		if (!L[j].air && fz[j] - 0.5f * (fz[j - 2] + fz[j + 2]) > 6.0f)
			L[j].crest = true;
	for (int j = 0; j < m; j++)
	{
		float best = r[j];
		for (int d = -1; d <= 1; d += 2)
		{
			int k = j + d;
			if (loop)
				k = (k + m) % m;
			if (k >= 0 && k < m)
				best = Q_min(best, r[k]);
		}
		L[j].r = best;
	}
}

static float CornerRate(float skill)
{
	// (the turn rate it can hold through a bend: full lock is 80 degrees a second; a little in hand to correct with,
	// more for a weaker racer)
	return (6.6f + 1.0f * skill) * 10.0f * float(M_PI / 180.0);
}

// The vehicle's gas: how much speed a command with the gas down adds at this speed (CFuncVehicle::Use)
static float GasStep(float speed, float top, float accel)
{
	static const float lim[] = { 10, 20, 30, 45, 60, 80, 100, 150, 225, 300, 400, 550, 800 };
	static const float mul[] = { 0.0006f, 0.0007f, 0.0007f, 0.0007f, 0.0008f, 0.0008f, 0.0009f, 0.0008f, 0.0007f, 0.0006f, 0.0005f, 0.0005f, 0.0005f };
	static const float add[] = { VEHICLE_SPEED1_ACCELERATION, VEHICLE_SPEED2_ACCELERATION, VEHICLE_SPEED3_ACCELERATION, VEHICLE_SPEED4_ACCELERATION,
		VEHICLE_SPEED5_ACCELERATION, VEHICLE_SPEED6_ACCELERATION, VEHICLE_SPEED7_ACCELERATION, VEHICLE_SPEED8_ACCELERATION, VEHICLE_SPEED9_ACCELERATION,
		VEHICLE_SPEED10_ACCELERATION, VEHICLE_SPEED11_ACCELERATION, VEHICLE_SPEED12_ACCELERATION, VEHICLE_SPEED13_ACCELERATION };
	for (int i = 0; i < 13; i++)
		if (speed < lim[i])
			return (accel * mul[i] + add[i]) * top;
	return 0.0f;
}

// The best lap on the best line with this vehicle, a command every 0.01 s (the yardstick the racers are measured against)
static float IdealLap(int tier)
{
	const std::vector<RPt> &L = s_line[tier];
	int m = int(L.size());
	if (m < 4 || s_lineTop <= 0.0f)
		return 0.0f;
	float top = s_lineTop * 0.98f, brake = 0.0125f * s_lineTop / 0.01f, w = CornerRate(1.0f);
	std::vector<float> cap(m);
	for (int j = 0; j < m; j++)
		cap[j] = L[j].air ? top : Q_min(top, w * L[j].r * (j < int(s_learn.size()) ? 1.0f : 1.0f));
	// (twice round for a circuit: the speed carried over the line)
	std::vector<float> v(cap);
	for (int pass = 0; pass < 2; pass++)
		for (int j = m - 1; j >= 0; j--)
		{
			int k = j + 1 < m ? j + 1 : 0;
			float ds = (L[k].p - L[j].p).Make2D().Length();
			v[j] = Q_min(cap[j], sqrtf(v[k] * v[k] + 2.0f * brake * ds));
		}
	// forward with the gas table, from a standing start
	float speed = 0.0f, t = 0.0f;
	for (int j = 0; j + 1 < m; j++)
	{
		float ds = (L[j + 1].p - L[j].p).Make2D().Length();
		float run = 0.0f;
		while (run < ds && t < 3600.0f)
		{
			float dt = 0.01f;
			speed = Q_min(Q_min(speed + GasStep(speed, s_lineTop, s_lineAccel), v[j + 1] > speed ? 1.0e9f : speed), top);
			speed = Q_min(speed, Q_max(v[j], v[j + 1]));
			speed = Q_max(speed, 20.0f);
			run += speed * dt;
			t += dt;
		}
	}
	return t;
}

static void LearnPath(char *path, int len)
{
	char gd[256];
	GET_GAME_DIR(gd);
	Q_snprintf(path, len, "%s/maps/%s.lsrl", gd, STRING(gpGlobals->mapname));
}

static void LearnSave()
{
	if (!s_learnDirty || !s_lineOk || cv_bot_ls_race_learn.value <= 0.0f)
		return;
	s_learnDirty = false;
	char path[512];
	LearnPath(path, sizeof(path));
	FILE *f = fopen(path, "wt");
	if (!f)
		return;
	fprintf(f, "// Loner-Strike race line (bot brain): what the racers learned of this map - signature, gates, then each gate's speed factor\n");
	fprintf(f, "%u %d\n", s_lineSig, int(s_learn.size()));
	for (float x : s_learn)
		fprintf(f, "%.3f\n", x);
	fclose(f);
}

static void LearnLoad()
{
	s_learn.assign(s_gates.size(), 1.0f);
	if (cv_bot_ls_race_learn.value != 1.0f)
		return;
	char path[512];
	LearnPath(path, sizeof(path));
	FILE *f = fopen(path, "rt");
	if (!f)
		return;
	char line[256];
	unsigned int sig = 0;
	int cnt = -1, i = 0;
	while (fgets(line, sizeof(line), f))
	{
		if (line[0] == '/' || line[0] == '\n')
			continue;
		if (cnt < 0)
		{
			if (sscanf(line, "%u %d", &sig, &cnt) != 2 || sig != s_lineSig || cnt != int(s_gates.size()))
				break;
			continue;
		}
		if (i < cnt)
			s_learn[i++] = Q_max(0.5f, Q_min(1.5f, float(atof(line))));
	}
	fclose(f);
	if (cnt == int(s_gates.size()))
		CONSOLE_ECHO("ls_mode race: the line's learned speeds read (%d gates)\n", cnt);
}

static void LineBuild(const std::vector<CNavArea *> &areas, const std::vector<int> &way)
{
	s_gates.clear();
	for (int t = 0; t < LINE_TIERS; t++)
	{
		s_line[t].clear();
		s_lineLen[t] = 0.0f;
	}
	s_lineOk = false;
	s_idealLap = 0.0f;
	if (!s_vehicles || way.size() < 6)
		return;
	// the map's vehicles: the widest, the top speed and acceleration of the commonest
	float width = 48.0f;
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "func_vehicle")) != nullptr)
	{
		CFuncVehicle *v = static_cast<CFuncVehicle *>(pEnt);
		width = Q_max(width, float(v->m_width));
		s_lineTop = v->m_speed;
		s_lineAccel = float(v->m_acceleration);
	}
	s_lineHalf = width * 0.5f;
	float margin = s_lineHalf + 14.0f;
	// (the road without the vehicles parked on it: they're solid to the traces, and where they stood at the build made
	// one server's line differ from another's)
	std::vector<std::pair<CBaseEntity *, int>> parked;
	pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "func_vehicle")) != nullptr)
	{
		parked.push_back({ pEnt, pEnt->pev->solid });
		pEnt->pev->solid = SOLID_NOT;
		UTIL_SetOrigin(pEnt->pev, pEnt->pev->origin);
	}
	struct Unpark
	{
		std::vector<std::pair<CBaseEntity *, int>> &list;
		~Unpark()
		{
			for (auto &e : list)
			{
				e.first->pev->solid = e.second;
				UTIL_SetOrigin(e.first->pev, e.first->pev->origin);
			}
		}
	} unpark{ parked };
	s_hurts.clear();
	pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
		if (pEnt->pev->dmg > 20.0f && pEnt->pev->solid != SOLID_NOT)	// (one that's off - he_kart-race's "ouch", the whole map, for its end - isn't a hurt)
			s_hurts.push_back({ pEnt->pev->absmin, pEnt->pev->absmax });
	// the gates
	bool loop = s_loop;
	size_t last = way.size();
	if (loop && way.front() == way.back())
		last--;	// (a circuit's way ends where it began)
	for (size_t k = 1; k <= last; k++)
	{
		if (!loop && k == last)
			break;
		CNavArea *a = areas[way[k - 1]], *b = areas[way[k % way.size()]];
		RGate g;
		int dir = -1;
		for (int d = 0; d < NUM_DIRECTIONS && dir < 0; d++)
			if (a->IsConnected(b, NavDirType(d)))
				dir = d;
		Vector lip, land;
		a->GetClosestPointOnArea(b->GetCenter(), &lip);
		b->GetClosestPointOnArea(&lip, &land);
		bool drop = lip.z - land.z > 150.0f && (lip - land).Make2D().IsLengthLessThan(64.0f);
		if (dir < 0 || drop)
		{
			// (a jump: off the lip, down on the landing - both fixed)
			RGate g1;
			g1.c = lip;
			g1.ax = Vector2D(1, 0);
			g1.fixed = true;
			g1.air = true;
			s_gates.push_back(g1);
			RGate g2;
			g2.c = land;
			g2.ax = Vector2D(1, 0);
			g2.fixed = true;
			s_gates.push_back(g2);
			continue;
		}
		float hw = 0.0f;
		Vector c;
		a->ComputePortal(b, NavDirType(dir), &c, &hw);
		c.z = 0.5f * (a->GetZ(&c) + b->GetZ(&c));
		// (the real floor there: a ramp's nav is a plane, the ramp isn't - he_kart-race's long ramp down was 30+ above
		// its nav in places, the traces started inside it and every gate down it had no width)
		{
			TraceResult tr;
			UTIL_TraceLine(c + Vector(0, 0, 64.0f), c - Vector(0, 0, 64.0f), ignore_monsters, ignore_glass, nullptr, &tr);
			if (!tr.fStartSolid && tr.flFraction < 1.0f)
				c.z = tr.vecEndPos.z;
		}
		g.c = c;
		g.ax = (dir == NORTH || dir == SOUTH) ? Vector2D(1, 0) : Vector2D(0, 1);
		float l = RoadTo(c, g.ax, -1.0f, hw + 256.0f), r = RoadTo(c, g.ax, 1.0f, hw + 256.0f);
		g.lo = -l + margin;
		g.hi = r - margin;
		if (g.lo > g.hi)
			g.lo = g.hi = 0.5f * (g.lo + g.hi);
		g.t = Q_max(g.lo, Q_min(g.hi, 0.0f));
		s_gates.push_back(g);
		// (a checkpoint in this area: a gate of its own across the road through it, no wider than well inside its reach -
		// through every checkpoint, the race's rule and gm_race's)
		for (size_t ci = 0; ci < s_cpWay.size() && ci < s_cps.size(); ci++)
		{
			if (s_cpWay[ci] != int(k) || (!loop && ci + 1 == s_cps.size()))
				continue;
			const RaceCp &cp = s_cps[ci];
			Vector2D along = (cp.at.Make2D() - c.Make2D());
			if (k + 1 < way.size())
				along = areas[way[k + 1]]->GetCenter()->Make2D() - c.Make2D();
			if (along.IsLengthLessThan(1.0f))
				along = Vector2D(1, 0);
			along = along.Normalize();
			RGate gc;
			gc.c = cp.at;
			{
				TraceResult tr;
				UTIL_TraceLine(gc.c + Vector(0, 0, 64.0f), gc.c - Vector(0, 0, 64.0f), ignore_monsters, ignore_glass, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f)
					gc.c.z = tr.vecEndPos.z;
			}
			gc.ax = Vector2D(-along.y, along.x);
			float rr = Q_max(24.0f, cp.r - 48.0f);
			float l2 = RoadTo(gc.c, gc.ax, -1.0f, rr + margin), r2 = RoadTo(gc.c, gc.ax, 1.0f, rr + margin);
			gc.lo = Q_max(-rr, -l2 + margin);
			gc.hi = Q_min(rr, r2 - margin);
			if (gc.lo > gc.hi)
				gc.lo = gc.hi = 0.5f * (gc.lo + gc.hi);
			gc.t = Q_max(gc.lo, Q_min(gc.hi, 0.0f));
			gc.cpR = rr;
			s_gates.push_back(gc);
		}
	}
	// (a one-way course's finish: the line ends in it - a pad past the last area's middle, he_kart-race's)
	if (!loop && !s_cps.empty() && !s_gates.empty() && (s_cps.back().at - s_gates.back().c).Make2D().IsLengthGreaterThan(40.0f))
	{
		RGate g;
		g.c = s_cps.back().at;
		g.ax = Vector2D(1, 0);
		g.fixed = true;
		s_gates.push_back(g);
	}
	// (a jump whose landing is in a liquid - the live nav's drop off the left ramp: the nav lands it in the lava pool below
	// and drives it out through the lava to the pad beyond, where a person jumps the pool: the landing is the first gate past
	// it on dry floor, the gates in the pool dropped, within a kart's flight)
	{
		auto dry = [&](const Vector &c) -> bool {
			TraceResult tr;
			UTIL_TraceLine(c + Vector(0, 0, 40.0f), c - Vector(0, 0, 40.0f), ignore_monsters, ignore_glass, nullptr, &tr);
			Vector f = tr.flFraction < 1.0f && !tr.fStartSolid ? tr.vecEndPos : c;
			return !Liquid(f) && !Liquid(c) && !(tr.flFraction < 1.0f && Unsafe(tr));
		};
		for (size_t i = 0; i + 1 < s_gates.size(); i++)
		{
			if (!s_gates[i].air || dry(s_gates[i + 1].c))
				continue;
			size_t j = i + 2;
			while (j < s_gates.size() && !dry(s_gates[j].c) && (s_gates[j].c - s_gates[i].c).Make2D().IsLengthLessThan(900.0f))
				j++;
			if (j >= s_gates.size() || (s_gates[j].c - s_gates[i].c).Make2D().IsLengthGreaterThan(900.0f))
				continue;
			RGate land = s_gates[j];
			land.fixed = true;
			land.c = GatePt(land, Q_max(land.lo, Q_min(land.hi, 0.0f)));
			land.lo = land.hi = land.t = 0.0f;
			s_gates.erase(s_gates.begin() + (i + 1), s_gates.begin() + (j + 1));
			s_gates.insert(s_gates.begin() + (i + 1), land);
		}
	}
	// (no long stretch without a gate - one every 96 or so between the portals of big areas: a rock in the road between two
	// far portals had no gate beside it to move round it, and the line ran along its face)
	{
		std::vector<RGate> dense;
		size_t ng = s_gates.size();
		for (size_t i = 0; i < ng; i++)
		{
			dense.push_back(s_gates[i]);
			if (s_gates[i].air || (!loop && i + 1 == ng))
				continue;
			const RGate &a = s_gates[i], &b = s_gates[(i + 1) % ng];
			float len = (b.c - a.c).Make2D().Length();
			int extra = int(len / 96.0f);
			for (int k = 1; k <= extra; k++)
			{
				RGate m;
				float u = float(k) / float(extra + 1);
				m.c = a.c + (b.c - a.c) * u;
				TraceResult tr;
				UTIL_TraceLine(m.c + Vector(0, 0, 64.0f), m.c - Vector(0, 0, 64.0f), ignore_monsters, ignore_glass, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f)
					m.c.z = tr.vecEndPos.z;
				m.ax = a.ax;
				dense.push_back(m);
			}
		}
		s_gates.swap(dense);
	}
	int n = int(s_gates.size());
	if (n < 6)
	{
		s_gates.clear();
		return;
	}
	// (every gate across the way the course goes there, not along its portal: a nav of long thin strips laid along the road
	// - the live pack nav's lower course, 25 wide and 400 long - put the portals along the road, so the gates set nothing
	// across it and the line ran down the strips' edge by the lava. The direction: the gates two before to two after)
	for (int i = 0; i < n; i++)
	{
		RGate &g = s_gates[i];
		if (g.fixed)
			continue;
		auto at = [&](int k) -> Vector2D { k = loop ? (k % n + n) % n : Q_max(0, Q_min(n - 1, k)); return s_gates[k].c.Make2D(); };
		Vector2D d = at(i + 2) - at(i - 2);
		if (d.IsLengthLessThan(8.0f))
			d = at(i + 1) - at(i - 1);
		if (d.IsLengthLessThan(1.0f))
			continue;
		d = d.Normalize();
		g.ax = Vector2D(-d.y, d.x);
		// (a drop or a liquid off that side - the lava beside the lower lane - more room than a wall: a kart's tail swings out
		// in a bend, and over an edge is a death, not a bump)
		bool dl = false, dr = false;
		float l = RoadTo(g.c, g.ax, -1.0f, 384.0f, &dl), r = RoadTo(g.c, g.ax, 1.0f, 384.0f, &dr);
		g.lo = -l + margin + (dl ? 32.0f : 0.0f);
		g.hi = r - margin - (dr ? 32.0f : 0.0f);
		if (g.cpR > 0.0f)
		{
			g.lo = Q_max(g.lo, -g.cpR);
			g.hi = Q_min(g.hi, g.cpR);
		}
		// (squeezed - a rock in the road and the portal on its narrow side: the live nav's last stretch passes a pyramid with
		// 75 to its west and the open road to its east, and karts piled into it - the road the other side of what squeezes
		// it, if it's wider: the gate there)
		bool nearCp = false;
		for (const RaceCp &cp : s_cps)
			nearCp = nearCp || ((cp.at - g.c).Make2D().IsLengthLessThan(cp.r + 150.0f) && Q_fabs(cp.at.z - g.c.z) < 200.0f);
		// (not by a checkpoint: the line has to go through it on its side - moved, it zigzagged across the pool bend's trapdoor)
		if (g.hi - g.lo < 30.0f && g.cpR <= 0.0f && !nearCp)
		{
			float bestW = g.hi - g.lo, bestOff = 0.0f;
			for (int sg = -1; sg <= 1; sg += 2)
			{
				float from = (sg > 0 ? r : l) + 8.0f;
				for (float u = from; u <= 400.0f; u += 16.0f)
				{
					Vector q = g.c + Vector(g.ax.x, g.ax.y, 0.0f) * (u * float(sg));
					TraceResult tf;
					UTIL_TraceLine(q + Vector(0, 0, 60.0f), q - Vector(0, 0, 40.0f), ignore_monsters, ignore_glass, nullptr, &tf);
					if (tf.fStartSolid || tf.flFraction >= 1.0f || Q_fabs(tf.vecEndPos.z - g.c.z) > 18.0f || Liquid(tf.vecEndPos) || Unsafe(tf))
						continue;
					Vector qc(q.x, q.y, tf.vecEndPos.z);
					bool d1 = false, d2 = false;
					float l2 = RoadTo(qc, g.ax, -1.0f, 384.0f, &d1), r2 = RoadTo(qc, g.ax, 1.0f, 384.0f, &d2);
					float w2 = (l2 + r2) - 2.0f * margin - (d1 ? 32.0f : 0.0f) - (d2 ? 32.0f : 0.0f);
					// (and on the nav there: a road people use, not a trapdoor's top or a ledge the nav never reached)
					Vector qn = qc + Vector(0, 0, 30.0f);
					CNavArea *na = TheNavAreaGrid.GetNavArea(&qn, 120.0f);
					bool onNav = na && Q_fabs(na->GetZ(&qc) - qc.z) < 24.0f;
					if (w2 > bestW + 40.0f && w2 > 40.0f && onNav && u <= 250.0f)
					{
						bestW = w2;
						bestOff = u * float(sg) + 0.5f * (r2 - l2);
					}
					break;	// (the first floor past what squeezes it, this side)
				}
			}
			if (bestOff != 0.0f)
			{
				g.c = g.c + Vector(g.ax.x, g.ax.y, 0.0f) * bestOff;
				bool d1 = false, d2 = false;
				float l2 = RoadTo(g.c, g.ax, -1.0f, 384.0f, &d1), r2 = RoadTo(g.c, g.ax, 1.0f, 384.0f, &d2);
				g.lo = -l2 + margin + (d1 ? 32.0f : 0.0f);
				g.hi = r2 - margin - (d2 ? 32.0f : 0.0f);
			}
		}
		if (g.lo > g.hi)
			g.lo = g.hi = 0.5f * (g.lo + g.hi);
		g.t = Q_max(g.lo, Q_min(g.hi, 0.0f));
	}
	auto idx = [&](int i) -> int { return loop ? (i % n + n) % n : Q_max(0, Q_min(n - 1, i)); };
	auto P = [&](int i) -> Vector2D { const RGate &g = s_gates[idx(i)]; return (g.c.Make2D() + g.ax * g.t); };
	int clipWall = 0, clipNav = 0, rounds = 0;
	for (int round = 0; round < 5; round++)
	{
		rounds = round + 1;
		// pulled tight: each gate where the line between its neighbours crosses it
		for (int it = 0; it < 80; it++)
			for (int i = 0; i < n; i++)
			{
				RGate &g = s_gates[i];
				if (g.fixed || (!loop && (i == 0 || i == n - 1)))
					continue;
				float t;
				if (CrossGate(g, P(i - 1), P(i + 1), &t))
					g.t = Q_max(g.lo, Q_min(g.hi, t));
			}
		// then the least bending: each gate toward the cubic through its two neighbours each side (by distance along)
		for (int it = 0; it < 160; it++)
			for (int i = 0; i < n; i++)
			{
				RGate &g = s_gates[i];
				if (g.fixed || (!loop && (i < 2 || i > n - 3)))
					continue;
				Vector2D p[5];
				for (int k = -2; k <= 2; k++)
					p[k + 2] = P(i + k);
				float s0 = -(p[1] - p[0]).Length() - (p[2] - p[1]).Length(), s1 = -(p[2] - p[1]).Length();
				float s3 = (p[3] - p[2]).Length(), s4 = s3 + (p[4] - p[3]).Length();
				Vector2D want;
				if (s1 - s0 < 4.0f || -s1 < 4.0f || s3 < 4.0f || s4 - s3 < 4.0f)
					want = (p[1] + p[3]) * 0.5f;
				else
				{
					// (Lagrange at 0 through s0, s1, s3, s4)
					float l0 = (s1 * s3 * s4) / ((s0 - s1) * (s0 - s3) * (s0 - s4));
					float l1 = (s0 * s3 * s4) / ((s1 - s0) * (s1 - s3) * (s1 - s4));
					float l3 = (s0 * s1 * s4) / ((s3 - s0) * (s3 - s1) * (s3 - s4));
					float l4 = (s0 * s1 * s3) / ((s4 - s0) * (s4 - s1) * (s4 - s3));
					l0 = -l0; l1 = -l1; l3 = -l3; l4 = -l4;	// (the products above have one sign too many: (0 - sk))
					want = p[0] * l0 + p[1] * l1 + p[3] * l3 + p[4] * l4;
				}
				float t = DotProduct(want - g.c.Make2D(), g.ax);
				g.t = Q_max(g.lo, Q_min(g.hi, g.t + 0.4f * (t - g.t)));
			}
		// nothing in the way of the line at a kart's width: where there is, those gates nearer their portal's middle, again
		bool clear = true;
		for (int i = 0; i < (loop ? n : n - 1); i++)
		{
			if (s_gates[i].air)
				continue;
			const RGate &ga = s_gates[i], &gb = s_gates[idx(i + 1)];
			Vector a = GatePt(ga, ga.t) + Vector(0, 0, 30.0f), b = GatePt(gb, gb.t) + Vector(0, 0, 30.0f);
			Vector2D d = (b - a).Make2D();
			float dl = d.Length();
			if (dl < 1.0f)
				continue;
			d = d / dl;
			Vector side(-d.y * s_lineHalf, d.x * s_lineHalf, 0.0f);
			bool hit = false;
			Vector why;
			for (int sg = -1; sg <= 1 && !hit; sg++)
				for (float hz = 0.0f; hz >= -16.0f && !hit; hz -= 16.0f)
				{
					TraceResult tr;
					UTIL_TraceLine(a + side * float(sg) + Vector(0, 0, hz), b + side * float(sg) + Vector(0, 0, hz), ignore_monsters, dont_ignore_glass, nullptr, &tr);
					hit = tr.flFraction < 1.0f && !tr.fStartSolid && tr.vecPlaneNormal.z < 0.7f;
					if (hit)
						why = tr.vecEndPos;
				}
			// (and over the nav all the way: off it is where nobody walks - a block in the middle of the road, a pool, a pit.
			// he_kart-race's line cut across the block in the middle of the bottom-left bend, and karts hit it every lap)
			// (a seam or a sliver between two areas isn't off it: the point or one 24 to a side on an area at about its height)
			bool wallHit = hit;
			for (float u = 16.0f; u < dl && !hit; u += 32.0f)
			{
				Vector p = a + Vector(d.x, d.y, 0.0f) * u;
				p.z = a.z + (b.z - a.z) * (u / dl);
				bool on = false;
				static const float offs[5][2] = { { 0, 0 }, { 24, 0 }, { -24, 0 }, { 0, 24 }, { 0, -24 } };
				for (int k = 0; k < 5 && !on; k++)
				{
					Vector q = p + Vector(offs[k][0], offs[k][1], 0.0f);
					CNavArea *area = TheNavAreaGrid.GetNavArea(&q, 120.0f);
					on = area && Q_fabs(area->GetZ(&q) - (p.z - 30.0f)) < 60.0f;
				}
				// (and the kart's two sides there over a floor, not a liquid or a bank sloping away into one)
				for (int sg = -1; sg <= 1 && on; sg += 2)
				{
					Vector q = p + side * float(sg);
					TraceResult tf;
					UTIL_TraceLine(q, q - Vector(0, 0, 30.0f + 48.0f), ignore_monsters, ignore_glass, nullptr, &tf);
					on = tf.flFraction < 1.0f && !tf.fStartSolid && tf.vecEndPos.z >= p.z - 30.0f - 40.0f && tf.vecEndPos.z <= p.z - 30.0f + 40.0f
						&& !Liquid(tf.vecEndPos) && !InHurt(tf.vecEndPos) && !Unsafe(tf);
				}
				hit = !on;
				if (hit)
					why = p;
			}
			if (hit)
			{
				(wallHit ? clipWall : clipNav)++;
				if (cv_bot_ls_trace.value > 0.0f && clipWall + clipNav <= 24)
					CONSOLE_ECHO("ls_mode race: line round %d, gates %d-%d clipped (%s) at %.0f %.0f %.0f\n", round, i, idx(i + 1), wallHit ? "wall" : "off the nav", why.x, why.y, why.z);
			}
			if (hit)
			{
				clear = false;
				for (int k = 0; k <= 1; k++)
				{
					RGate &g = s_gates[idx(i + k)];
					if (g.fixed)
						continue;
					// (toward the portal's middle - on the nav, between two areas a person walks - not the road's: the road's
					// middle can be the block in it)
					float mid = Q_max(g.lo, Q_min(g.hi, 0.0f));
					g.lo = mid + (g.lo - mid) * 0.6f;
					g.hi = mid + (g.hi - mid) * 0.6f;
					g.t = Q_max(g.lo, Q_min(g.hi, g.t));
				}
			}
		}
		if (clear)
			break;
	}
	// the signature: the gates (a nav or a map that changed gets a new one)
	unsigned int sig = 2166136261u;
	for (const RGate &g : s_gates)
	{
		int v[3] = { int(g.c.x), int(g.c.y), int(g.c.z) };
		for (int k = 0; k < 3; k++)
			sig = (sig ^ unsigned(v[k])) * 16777619u;
	}
	s_lineSig = sig;
	for (int t = 0; t < LINE_TIERS; t++)
	{
		LineSample(t, loop);
		// (each checkpoint's place on the line: the nearest point after the one before's)
		s_cpS[t].clear();
		const std::vector<RPt> &L = s_line[t];
		int from = 0;
		for (const RaceCp &cp : s_cps)
		{
			int best = from;
			float bestD = 1.0e18f;
			for (int j = from; j < int(L.size()); j++)
			{
				if (Q_fabs(L[j].p.z - cp.at.z) > 200.0f)
					continue;
				float d = (L[j].p - cp.at).Make2D().LengthSquared();
				if (d < bestD)
				{
					bestD = d;
					best = j;
				}
				else if (bestD < 1.0e17f && d > bestD + 2000.0f * 2000.0f)
					break;
			}
			from = best;
			s_cpS[t].push_back(L.empty() ? 0.0f : L[best].s);
		}
	}
	LearnLoad();
	s_lineOk = s_line[LINE_TIERS - 1].size() > 8;
	s_idealLap = s_lineOk ? IdealLap(LINE_TIERS - 1) : 0.0f;
	// item boxes near the line: a trigger that fires a game_player_equip handing out a grenade or a gun (he_kart-race's
	// twelve grenade boxes)
	s_picks.clear();
	const char *trigs[] = { "trigger_multiple", "trigger_once" };
	for (const char *cls : trigs)
	{
		pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)) != nullptr)
		{
			if (FStringNull(pEnt->pev->target))
				continue;
			bool gives = false;
			CBaseEntity *pEq = nullptr;
			while (!gives && (pEq = UTIL_FindEntityByTargetname(pEq, STRING(pEnt->pev->target))) != nullptr)
			{
				if (!FClassnameIs(pEq->pev, "game_player_equip"))
					continue;
				CGamePlayerEquip *eq = static_cast<CGamePlayerEquip *>(pEq);
				for (int k = 0; k < MAX_EQUIP && !gives; k++)
				{
					string_t w = eq->LsWeaponName(k);
					gives = !FStringNull(w) && !Q_strncmp(STRING(w), "weapon_", 7) && Q_strcmp(STRING(w), "weapon_knife");
				}
			}
			if (!gives)
				continue;
			RPick pk;
			pk.at = (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f;
			pk.r = 0.5f * Q_min(pEnt->pev->absmax.x - pEnt->pev->absmin.x, pEnt->pev->absmax.y - pEnt->pev->absmin.y);
			pk.s = -1.0f;
			float best = 260.0f * 260.0f;
			for (const RPt &pt : s_line[LINE_TIERS - 1])
			{
				float d = (pt.p - pk.at).Make2D().LengthSquared();
				if (d < best && Q_fabs(pt.p.z - pk.at.z) < 120.0f)
				{
					best = d;
					pk.s = pt.s;
				}
			}
			if (pk.s >= 0.0f)
				s_picks.push_back(pk);
		}
	}
	float minR = 1.0e9f;
	for (const RPt &pt : s_line[LINE_TIERS - 1])
		minR = Q_min(minR, pt.r);
	CONSOLE_ECHO("ls_mode race: the line: %d gates, %.0f units (%.0f / %.0f / %.0f by tier), tightest radius %.0f, vehicles top %.0f accel %.0f, ideal lap %.1f s, %d item boxes by it; %d rounds, clipped by a wall %d, off the nav %d\n", n,
		s_lineLen[LINE_TIERS - 1], s_lineLen[0], s_lineLen[1], s_lineLen[2], minR, s_lineTop, s_lineAccel, s_idealLap, int(s_picks.size()), rounds, clipWall, clipNav);
}

// How far along its line it was when last on it (-1 none)
static float LineSOf(const RaceBot &r)
{
	if (r.tier < 0 || r.tier >= LINE_TIERS || r.lineAt < 0 || r.lineAt >= int(s_line[r.tier].size()))
		return -1.0f;
	return s_line[r.tier][r.lineAt].s;
}

// Where it is on its line (nearest point near where it last was; anywhere if that's far): -1 off it
static int LineFind(RaceBot &r, const Vector &at, float *off)
{
	const std::vector<RPt> &L = s_line[r.tier];
	int m = int(L.size());
	int best = -1;
	float bestD = 1.0e18f;
	auto look = [&](int j) {
		const RPt &pt = L[j];
		if (Q_fabs(pt.p.z - at.z) > 220.0f)
			return;
		float d = (pt.p - at).Make2D().LengthSquared();
		if (d < bestD)
		{
			bestD = d;
			best = j;
		}
	};
	if (r.lineAt >= 0 && r.lineAt < m)
		for (int k = -10; k <= 60; k++)
		{
			int j = r.lineAt + k;
			if (s_loop)
				j = (j + m) % m;
			if (j >= 0 && j < m)
				look(j);
		}
	if (best < 0 || bestD > 260.0f * 260.0f)
	{
		best = -1;
		bestD = 1.0e18f;
		for (int j = 0; j < m; j++)
			look(j);
	}
	*off = best >= 0 ? sqrtf(bestD) : 1.0e9f;
	return best;
}

static int LineNext(int j, int m)
{
	return s_loop ? (j + 1) % m : Q_min(m - 1, j + 1);
}

// The line's say at the wheel (cs_bot_ls_ride.cpp, LsRideDrive): where to steer (a point ahead on it) and the speed it
// allows here. False: not racing on a line (off it by a way: back to it by the nav's way)
bool LsRaceLineDrive(CBasePlayer *bot, CFuncVehicle *v, float skill, Vector2D *aim, float *allow, float *look)
{
	if (!LsRaceOn() || !s_lineOk || !LsRaceNew(bot))
		return false;
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	RaceBot &r = s_rb[me];
	if (r.done)
		return false;
	if (r.tier < 0)
		r.tier = skill < 0.45f ? 0 : skill < 0.8f ? 1 : 2;
	const std::vector<RPt> &L = s_line[r.tier];
	int m = int(L.size());
	float off;
	Vector at = v->pev->origin;
	int j = LineFind(r, at, &off);
	// (well off it - a bounce, a spin, a shove - but near: back to it straight, slowly, if the way there is floor and clear:
	// the nav's way back ran down the strips at the lava's edge on the live nav's lower course, and racers 200 off the line
	// drove into the lava)
	bool rejoin = false;
	if (j >= 0 && off > 240.0f)
	{
		if (off > 640.0f)
			return false;
		int k = j;
		for (int guard = 0; guard < 6; guard++)
			k = LineNext(k, m);
		Vector to = L[k].p;
		Vector2D d = (to - at).Make2D();
		float dl = d.Length();
		if (dl < 1.0f)
			return false;
		d = d / dl;
		bool ok = true;
		TraceResult tr;
		Vector side(-d.y * s_lineHalf, d.x * s_lineHalf, 0.0f);
		for (int sg = -1; sg <= 1 && ok; sg++)
		{
			UTIL_TraceLine(at + Vector(0, 0, 24.0f) + side * float(sg), Vector(to.x, to.y, at.z + 24.0f) + side * float(sg), ignore_monsters, dont_ignore_glass, v->edict(), &tr);
			ok = tr.flFraction >= 1.0f || tr.vecPlaneNormal.z >= 0.7f;
		}
		float prevZ = at.z + v->pev->mins.z;
		for (float u = 24.0f; u < dl && ok; u += 24.0f)
		{
			Vector p = at + Vector(d.x, d.y, 0.0f) * u;
			p.z = prevZ + 40.0f;
			UTIL_TraceLine(p, p - Vector(0, 0, 80.0f), ignore_monsters, ignore_glass, v->edict(), &tr);
			ok = tr.flFraction < 1.0f && !tr.fStartSolid && Q_fabs(tr.vecEndPos.z - prevZ) < 24.0f && !Liquid(tr.vecEndPos) && !InHurt(tr.vecEndPos);
			prevZ = tr.vecEndPos.z;
		}
		if (!ok)
			return false;
		rejoin = true;
		j = k;
	}
	if (j < 0)
		return false;
	// (its next checkpoint behind it on the line - passed wide, or a lap's wrong end: off the line, back for it by the nav)
	if (r.next >= 0 && r.next < int(s_cpS[r.tier].size()))
	{
		float ahead = s_cpS[r.tier][r.next] - L[j].s;
		float len = s_lineLen[r.tier];
		if (s_loop && len > 1.0f)
		{
			while (ahead > 0.5f * len)
				ahead -= len;
			while (ahead < -0.5f * len)
				ahead += len;
		}
		if (ahead < -150.0f)
			return false;
	}
	r.lineAt = j;
	r.lineSeenAt = gpGlobals->time;
	r.dOff = off;
	if (r.wheelAt < 0.0f)
		r.wheelAt = gpGlobals->time;
	float speed = Q_max(0.0f, float(v->pev->speed));
	// the point ahead it steers for: far enough for the wheel's lag, nearer when it's off the line (back onto it)
	float ld = Q_max(100.0f, Q_min(330.0f, 80.0f + 0.42f * speed)) * (off > 80.0f ? 0.75f : 1.0f);
	float run = 0.0f;
	int k = j;
	for (int guard = 0; guard < m && run < ld; guard++)
	{
		int nk = LineNext(k, m);
		if (nk == k)
			break;
		run += (L[nk].p - L[k].p).Make2D().Length();
		k = nk;
	}
	*aim = L[k].p.Make2D();
	*look = Q_max(run, 40.0f);
	// the speed it allows: each bend ahead's safe speed, less what it can brake by then (and its reaction)
	float top = Q_max(100.0f, float(v->m_speed)) * 0.98f;
	float cmd = Q_max(0.0095f, float(gpGlobals->frametime));
	float brake = 0.0125f * float(v->m_speed) / Q_max(cmd, LsRaceNew(bot) ? 0.0095f : 1.0f / 30.0f) * (0.55f + 0.35f * skill);
	float w = CornerRate(skill) * (0.85f + 0.15f * skill);
	float react = speed * (0.06f + 0.14f * (1.0f - skill));
	float horizon = speed * speed / (2.0f * brake) + react + 160.0f;
	float best = top, dist = 0.0f;
	int q = j;
	for (int guard = 0; guard < m && dist < horizon; guard++)
	{
		const RPt &pt = L[q];
		if (!pt.air)
		{
			float f = pt.g < int(s_learn.size()) ? s_learn[pt.g] : 1.0f;
			// (the bend's speed, and a narrow place's - threading a gap little wider than the kart wants it slow, whatever
			// the line's radius: the live pack nav's lower lane squeezes between a rock and the lava to about 60 across)
			float cap = Q_min(top, w * pt.r);
			if (pt.room < 40.0f)
				cap = Q_min(cap, 220.0f + 7.0f * pt.room);
			if (pt.crest)
				cap = Q_min(cap, 230.0f);
			// (what was learned: the bend's speed or the straight's, slower or faster)
			cap = Q_min(top, cap * f);
			float d = Q_max(0.0f, dist - react);
			best = Q_min(best, sqrtf(cap * cap + 2.0f * brake * d));
		}
		int nq = LineNext(q, m);
		if (nq == q)
			break;
		dist += (L[nq].p - L[q].p).Make2D().Length();
		q = nq;
	}
	*allow = Q_max(90.0f, best);
	if (rejoin)
	{
		*aim = L[j].p.Make2D();
		*look = Q_max(40.0f, (L[j].p - at).Make2D().Length());
		*allow = Q_min(*allow, 200.0f);
	}
	r.dAllow = *allow;
	// (fights on and nothing to throw or shoot: through an item box just ahead and beside the line - a small swerve, slower
	// for the swerve's own bend)
	if (!s_picks.empty() && CVAR_GET_FLOAT("gm_race_pvp") > 0.0f && !bot->HasNamedPlayerItem("weapon_hegrenade") && !bot->HasNamedPlayerItem("weapon_flashbang"))
	{
		float sNow = L[j].s * (s_lineLen[LINE_TIERS - 1] / Q_max(1.0f, s_lineLen[r.tier]));
		for (const RPick &pk : s_picks)
		{
			float ahead = pk.s - sNow;
			if (s_loop && ahead < 0.0f)
				ahead += s_lineLen[LINE_TIERS - 1];
			Vector2D to = pk.at.Make2D() - at.Make2D();
			float d = to.Length();
			if (ahead < 60.0f || ahead > 650.0f || d < 40.0f || Q_fabs(pk.at.z - at.z) > 100.0f)
				continue;
			// (how far off its heading it is: the arc to it)
			Vector2D dir = (*aim - at.Make2D());
			if (dir.IsLengthLessThan(1.0f))
				continue;
			dir = dir.Normalize();
			float lat = Q_fabs(to.x * dir.y - to.y * dir.x);
			if (lat > 220.0f || DotProduct(to, dir) < 0.0f)
				continue;
			// (nothing between: a trace at a kart's height)
			TraceResult tr;
			UTIL_TraceLine(at + Vector(0, 0, 30.0f), Vector(pk.at.x, pk.at.y, at.z + 30.0f), ignore_monsters, ignore_glass, v->edict(), &tr);
			if (tr.flFraction < 1.0f)
				continue;
			*aim = pk.at.Make2D();
			*look = d;
			float rad = lat > 1.0f ? (d * d) / (2.0f * lat) : 1.0e5f;
			*allow = Q_min(*allow, Q_max(140.0f, CornerRate(skill) * rad));
			break;
		}
	}
	// (the learning window: where the line's speed held it back)
	if (best < top * 0.97f && speed > best * 0.93f)
	{
		float s = L[j].s;
		if (r.lineLimLo < 0.0f)
			r.lineLimLo = s;
		r.lineLimHi = s;
	}
	return true;
}

// The line's room to spare where this racer is on it (1e9 when it isn't on one)
float LsRaceLineRoom(CBasePlayer *bot)
{
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS || !s_lineOk)
		return 1.0e9f;
	const RaceBot &r = s_rb[me];
	if (r.tier < 0 || r.lineAt < 0 || r.lineAt >= int(s_line[r.tier].size()) || gpGlobals->time - r.lineSeenAt > 0.5f)
		return 1.0e9f;
	return s_line[r.tier][r.lineAt].room;
}

// Something went wrong at the wheel on the line: 1 hit something hard, 2 off the course (a fall, a pit), 3 hit another vehicle
void LsRaceLineEvent(CBasePlayer *bot, int what)
{
	int me = bot->entindex();
	if (me < 1 || me > MAX_CLIENTS || !LsRaceOn())
		return;
	RaceBot &r = s_rb[me];
	if (what == 1 || what == 3)
		r.colls++;
	else
		r.offs++;
	float now = gpGlobals->time;
	// (tests: where, for a map of them)
	{
		bool kart = what == 3;
		// (an off is noted at the respawn: where it was on its line when it went)
		Vector at = bot->pev->origin;
		if (what != 1 && r.tier >= 0 && r.lineAt >= 0 && r.lineAt < int(s_line[r.tier].size()))
			at = s_line[r.tier][r.lineAt].p;
		UTIL_LogPrintf("ls_race_hit \"%s\" arm %s kind %s at %.0f %.0f %.0f line %d tier %d seen %.1f\n", STRING(bot->pev->netname), LsRaceNew(bot) ? "new" : "old",
			what != 2 ? (kart ? "kart" : "wall") : "off", at.x, at.y, at.z, r.lineAt, r.tier, now - r.lineSeenAt);
	}
	if (what == 3)
	{
		r.dKartAt = now;
		return;	// (traffic: nothing for the line to learn)
	}
	r.lineEventAt = now;
	r.lineLimLo = r.lineLimHi = -1.0f;
	r.lineWinAt = now;
	// (learned only from the new driver on the line, a moment ago)
	if (!s_lineOk || cv_bot_ls_race_learn.value <= 0.0f || !LsRaceNew(bot) || r.tier < 0 || now - r.lineSeenAt > 1.0f || r.lineAt < 0)
		return;
	const std::vector<RPt> &L = s_line[r.tier];
	int m = int(L.size());
	if (r.lineAt >= m)
		return;
	// the bend before it: from about where it braked (a kart's braking from top speed) to here, a little slower
	float back = s_lineTop * s_lineTop / (2.0f * 0.0125f * s_lineTop / 0.01f * 0.7f) + 120.0f;
	float dist = 0.0f;
	int j = r.lineAt, lastG = -1;
	for (int guard = 0; guard < m && dist < back; guard++)
	{
		int g = L[j].g;
		if (g != lastG && g < int(s_learn.size()))
		{
			s_learn[g] = Q_max(0.55f, s_learn[g] * (what == 1 ? 0.95f : 0.92f));
			lastG = g;
			s_learnDirty = true;
		}
		int pj = s_loop ? (j - 1 + m) % m : Q_max(0, j - 1);
		if (pj == j)
			break;
		dist += (L[j].p - L[pj].p).Make2D().Length();
		j = pj;
	}
}

// Each think: a clean stretch where the line held it back is taken a little faster next time
static void LineLearnTick(CCSBot *me, RaceBot &r)
{
	float now = gpGlobals->time;
	if (now - r.lineWinAt < 1.5f)
		return;
	float lo = r.lineLimLo, hi = r.lineLimHi;
	r.lineWinAt = now;
	r.lineLimLo = r.lineLimHi = -1.0f;
	if (!s_lineOk || cv_bot_ls_race_learn.value <= 0.0f || !LsRaceNew(me) || r.tier < 0 || lo < 0.0f || now - r.lineEventAt < 2.5f || now - r.lineSeenAt > 0.5f)
		return;
	const std::vector<RPt> &L = s_line[r.tier];
	int lastG = -1;
	for (const RPt &pt : L)
	{
		bool in = hi >= lo ? (pt.s >= lo && pt.s <= hi) : (pt.s >= lo || pt.s <= hi);
		if (!in || pt.g == lastG || pt.g >= int(s_learn.size()))
			continue;
		lastG = pt.g;
		s_learn[pt.g] = Q_min(1.45f, s_learn[pt.g] * 1.015f);
		s_learnDirty = true;
	}
}

// ---- fights while racing (gm_race_pvp 1; Death Race's crate grenades through the same throw) ------------------------
//
// A racer doesn't stop to fight: it keeps on its line and uses what it has when it's worth it - a grenade where a rival
// will be when it goes off (ahead of it on the course, a narrow place better), one dropped on its own line for the one
// right behind; a gun at a rival in reach. Never a grenade where it will be itself when it goes off; never a throw that
// lands far from them. At the wheel the hands are free (the gas and the wheel are keys): a driver throws and shoots as
// it drives, and a grenade leaves a driver's hand with none of the vehicle's speed (a driver's own velocity is nil,
// PreThink) - a runner's carries its own.

// Where someone will be in t seconds: along the line if they're racing on it, else along how they move (not through a wall)
static Vector RivalAt(CBasePlayer *p, float t)
{
	CBaseEntity *g = p->pev->groundentity ? CBaseEntity::Instance(p->pev->groundentity) : nullptr;
	bool driving = g && g->Classify() == CLASS_VEHICLE;
	Vector vel = driving ? g->pev->velocity : p->pev->velocity;
	Vector from = driving ? g->pev->origin : p->pev->origin;
	float speed = vel.Make2D().Length();
	int i = p->entindex();
	if (driving && s_lineOk && i >= 1 && i <= MAX_CLIENTS)
	{
		// (the best line's nearest point to them, then on along it as far as they'll go)
		const std::vector<RPt> &L = s_line[LINE_TIERS - 1];
		int m = int(L.size()), best = -1;
		float bestD = 250.0f * 250.0f;
		for (int j = 0; j < m; j++)
		{
			float d = (L[j].p - from).Make2D().LengthSquared();
			if (d < bestD && Q_fabs(L[j].p.z - from.z) < 200.0f)
			{
				bestD = d;
				best = j;
			}
		}
		if (best >= 0)
		{
			float go = speed * t, run = 0.0f;
			int k = best;
			for (int guard = 0; guard < m && run < go; guard++)
			{
				int nk = LineNext(k, m);
				if (nk == k)
					break;
				run += (L[nk].p - L[k].p).Make2D().Length();
				k = nk;
			}
			Vector at = L[k].p;
			at.z += 4.0f;
			return at;
		}
	}
	Vector at = from + Vector(vel.x, vel.y, 0.0f) * t;
	TraceResult tr;
	UTIL_TraceLine(from + Vector(0, 0, 8), at + Vector(0, 0, 8), ignore_monsters, p->edict(), &tr);
	if (tr.flFraction < 1.0f)
		at = from + (at - from) * (0.85f * tr.flFraction);
	UTIL_TraceLine(at + Vector(0, 0, 20.0f), at - Vector(0, 0, 200.0f), ignore_monsters, p->edict(), &tr);
	return tr.flFraction < 1.0f ? tr.vecEndPos + Vector(0, 0, 4.0f) : from;
}

// Where it will be itself in t seconds (a driver along its vehicle's way; a runner along how it moves)
static Vector SelfAt(CCSBot *me, float t)
{
	return RivalAt(me, t);
}

Vector LsNadeFlightFrom(CCSBot *me, int id, Vector pos, Vector vel, float t0);

// The throw that puts the burst nearest the spot: from an eye that's moving (the release a moment off), with the
// thrower's own velocity in the grenade. *aim: a point to look at; *err how far off the best lands
static bool RacerPlan(CCSBot *me, int id, const Vector &spot, Vector *aim, Vector *burst, float *err, float *pitchAt = nullptr)
{
	CBaseEntity *g = me->pev->groundentity ? CBaseEntity::Instance(me->pev->groundentity) : nullptr;
	bool driving = (me->m_afPhysicsFlags & PFLAG_ONTRAIN) || (g && g->Classify() == CLASS_VEHICLE);
	Vector carry = g && g->Classify() == CLASS_VEHICLE ? g->pev->velocity : Vector(0, 0, 0);
	Vector own = driving ? Vector(0, 0, 0) : me->pev->velocity;
	// (the release comes at the next think: on average 0.05 s from now)
	Vector eye = me->EyePosition() + (driving ? carry : own) * 0.05f;
	float yaw0 = float(atan2f(spot.y - eye.y, spot.x - eye.x) * (180.0f / M_PI));
	static const float yaws[] = { 0.0f, -5.0f, 5.0f, -10.0f, 10.0f };
	float best = 1.0e9f;
	// (a throw already lined up: only near the pitch it had, straight at the spot - the plan again each think, cheaply)
	bool near = pitchAt && *pitchAt > -90.0f;
	float hi = near ? *pitchAt + 6.0f : 20.0f, lo = near ? *pitchAt - 6.0f : -60.0f, step = near ? 2.0f : 4.0f;
	int nyaw = near ? 1 : 5;
	float bestPitch = -99.0f;
	for (int yi = 0; yi < nyaw; yi++)
		for (float pitch = hi; pitch >= lo; pitch -= step)
		{
			float dy = yaws[yi];
			float tp = pitch < 0.0f ? -10.0f + pitch * (80.0f / 90.0f) : -10.0f + pitch * (100.0f / 90.0f);
			float sp = Q_min(750.0f, (90.0f - tp) * 6.0f);
			UTIL_MakeVectors(Vector(tp, yaw0 + dy, 0.0f));
			Vector fwd = gpGlobals->v_forward;
			Vector end = LsNadeFlightFrom(me, id, eye + fwd * 16.0f, fwd * sp + own, 0.0f);
			float d = (end - spot).Length();
			if (d < best)
			{
				best = d;
				bestPitch = pitch;
				*burst = end;
				UTIL_MakeVectors(Vector(pitch, yaw0 + dy, 0.0f));
				*aim = me->EyePosition() + gpGlobals->v_forward * 400.0f;
			}
		}
	*err = best;
	if (pitchAt)
		*pitchAt = bestPitch;
	return best < 1.0e8f;
}

struct RFight
{
	float nextAt = 0.0f;
	int target = 0;
	int weapon = 0;
	float until = 0.0f;
	bool throwing = false;
	float throwSince = 0.0f;
	Vector aim, burst;
	float err = 1.0e9f;
	float aimErrAt = 0.0f;
	Vector2D aimErr;
	int nadeId = 0;
	float pitch = -99.0f;	// (the throw's pitch when last planned)
};
static RFight s_rf[MAX_CLIENTS + 1];

static void RFightReset(int i)
{
	s_rf[i] = RFight();
}

static void LsRaceLineReset()
{
	s_gates.clear();
	for (int t = 0; t < LINE_TIERS; t++)
		s_line[t].clear();
	s_lineOk = false;
	s_picks.clear();
	for (int t = 0; t < LINE_TIERS; t++)
		s_cpS[t].clear();
	s_learn.clear();
	s_learnDirty = false;
	s_idealLap = 0.0f;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_rf[i] = RFight();
}

// Racing with fights on, at its own wheel or on foot: true while this racer's fights are the racer's own (no stopping
// to fight: the stock attack is off for it)
bool LsRaceFightOwns(CCSBot *me)
{
	if (!LsRaceOn() || LsRaceLetsBe() || !LsRaceNew(me))
		return false;
	int i = me->entindex();
	return i >= 1 && i <= MAX_CLIENTS && !s_rb[i].done;
}

// A grenade throw of a racer's is out: let go when the plan says (cs_bot_update.cpp's toss)
bool LsRacerLetGo(CCSBot *me, bool *hold)
{
	int i = me->entindex();
	*hold = false;
	if (i < 1 || i > MAX_CLIENTS)
		return false;
	RFight &F = s_rf[i];
	if (!F.throwing)
		return false;
	CBasePlayerWeapon *pNade = me->GetActiveWeapon();
	float pin = (pNade && pNade->m_flStartThrow > 0.0f) ? gpGlobals->time - pNade->m_flStartThrow : -1.0f;
	// (never before the pin's out: let go early, the button's down again before it leaves)
	if (pin < 0.5f)
	{
		*hold = true;
		return false;
	}
	float tol = 2.0f + 4.0f * (1.0f - me->LsUtility());
	if (F.err < 150.0f + 100.0f * (1.0f - me->LsUtility()) && me->IsLookingAtPosition(&F.aim, tol))
	{
		F.throwing = false;
		return true;
	}
	// (not good enough any more and held a while: put it off - a racer doesn't hold a grenade for ever)
	if (gpGlobals->time - F.throwSince > 2.6f)
	{
		F.throwing = false;
		return true;
	}
	*hold = true;
	return false;
}

// A racer's grenade being thrown: the plan again from where it is now and where the rival will be, the look kept on it
// (true while one is on its way out)
bool CCSBot::LsRacerThrowTick()
{
	CCSBot *me = this;
	int i = entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return false;
	RFight &F = s_rf[i];
	float now = gpGlobals->time;
	if (!F.throwing)
		return false;
	// (the plan again from where it is now, the look kept on it)
	CBasePlayer *pT = F.target ? UTIL_PlayerByIndex(F.target) : nullptr;
	// (the rival gone, the grenade not in hand after a moment, or held too long without the plan coming good: off)
	if (!pT || !pT->IsAlive() || (!me->IsUsingGrenade() && now - F.throwSince > 0.6f) || now - F.throwSince > 3.2f)
	{
		F.throwing = false;
		m_isWaitingToTossGrenade = false;
		me->EquipBestWeapon(MUST_EQUIP);
		return false;
	}
	// (the grenade out but the throw not started - the switch took a moment)
	if (me->IsUsingGrenade() && !m_isWaitingToTossGrenade)
		ThrowGrenade(&F.aim);
	float t = 1.6f;
	Vector spot = RivalAt(pT, t);
	Vector aim, burst;
	float err;
	if (RacerPlan(me, F.nadeId, spot, &aim, &burst, &err, &F.pitch) && (SelfAt(me, t) - burst).IsLengthGreaterThan(330.0f))
	{
		// (a weaker hand: a little off, the same way for a moment)
		if (now >= F.aimErrAt)
		{
			F.aimErrAt = now + 0.6f;
			float bad = 1.0f - me->LsUtility();
			F.aimErr = Vector2D(RANDOM_FLOAT(-6.0f, 6.0f), RANDOM_FLOAT(-4.0f, 4.0f)) * bad;
		}
		Vector ang = UTIL_VecToAngles(aim - me->EyePosition());
		ang.x = -ang.x + F.aimErr.y;
		ang.y += F.aimErr.x;
		UTIL_MakeVectors(ang);
		F.aim = me->EyePosition() + gpGlobals->v_forward * 400.0f;
		F.burst = burst;
		F.err = err;
	}
	else
		F.err = 1.0e9f;
	me->SetLookAt("GrenadeThrow", &F.aim, PRIORITY_UNINTERRUPTABLE, 0.5f, false, 1.0f);
	return true;
}

// A racer's grenade at a rival, started if a throw lands near enough where they'll be and not by itself (true: started)
bool CCSBot::LsRacerThrowStart(int nade, CBasePlayer *target, float within)
{
	int i = entindex();
	if (i < 1 || i > MAX_CLIENTS || !target)
		return false;
	RFight &F = s_rf[i];
	if (F.throwing || m_isWaitingToTossGrenade)
		return F.throwing;
	Vector spot = RivalAt(target, 1.6f);
	Vector aim, burst;
	float err;
	float radius = nade == WEAPON_HEGRENADE ? 330.0f : 230.0f;
	float pitch = -99.0f;
	if (!RacerPlan(this, nade, spot, &aim, &burst, &err, &pitch) || err > within || (SelfAt(this, 1.6f) - burst).IsLengthLessThan(radius)
		|| (nade == WEAPON_HEGRENADE && !LsDraceOn() && !LsHeSafe(this, burst)))
		return false;
	F.target = target->entindex();
	F.weapon = nade;
	F.nadeId = nade;
	F.aim = aim;
	F.burst = burst;
	F.err = err;
	F.throwing = true;
	F.throwSince = gpGlobals->time;
	F.aimErrAt = 0.0f;
	F.pitch = pitch;
	SelectItem(nade == WEAPON_HEGRENADE ? "weapon_hegrenade" : "weapon_flashbang");
	ThrowGrenade(&F.aim);
	if (cv_bot_ls_trace.value > 0.0f)
		CONSOLE_ECHO("ls_mode race: %.1f %s throws at %s, the plan %.0f off\n", gpGlobals->time, STRING(pev->netname), STRING(target->pev->netname), err);
	return true;
}

// Each race think with fights on: what it has, at whom
void CCSBot::LsRaceFight()
{
	CCSBot *me = this;
	int i = me->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return;
	RaceBot &r = s_rb[i];
	RFight &F = s_rf[i];
	float now = gpGlobals->time;
	bool he = me->HasNamedPlayerItem("weapon_hegrenade"), fl = me->HasNamedPlayerItem("weapon_flashbang");
	CBasePlayerWeapon *pAct = me->GetActiveWeapon();
	// a throw on: the plan again from where it is now, the look kept on it
	if (LsRacerThrowTick())
		return;
	int gun = 0;
	for (int slot = PRIMARY_WEAPON_SLOT; slot <= PISTOL_SLOT && !gun; slot++)
		for (CBasePlayerItem *item = me->m_rgpPlayerItems[slot]; item && !gun; item = item->m_pNext)
		{
			CBasePlayerWeapon *w = static_cast<CBasePlayerWeapon *>(item);
			int ammo = w->m_iPrimaryAmmoType >= 0 ? me->m_rgAmmo[w->m_iPrimaryAmmoType] : 0;
			if (w->m_iClip > 0 || ammo > 0)
				gun = w->m_iId;
		}
	if (!he && !fl && !gun)
		return;
	if (now < F.nextAt)
	{
		// (a gun fight on: the aim kept on them, a shot when it's on)
		CBasePlayer *pT = F.target ? UTIL_PlayerByIndex(F.target) : nullptr;
		if (F.weapon > 0 && pT && pT->IsAlive() && now < F.until && me->IsVisible(pT))
		{
			if (!pAct || pAct->m_iId != F.weapon)
				return;
			if (now >= F.aimErrAt)
			{
				F.aimErrAt = now + 0.3f;
				float bad = (1.0f - me->LsSkill()) * LsVehAimMul(me);
				F.aimErr = Vector2D(RANDOM_FLOAT(-1.0f, 1.0f), RANDOM_FLOAT(-1.0f, 1.0f)) * (6.0f + 22.0f * bad);
			}
			CBaseEntity *tg = pT->pev->groundentity ? CBaseEntity::Instance(pT->pev->groundentity) : nullptr;
			Vector tv = tg && tg->Classify() == CLASS_VEHICLE ? tg->pev->velocity : pT->pev->velocity;
			Vector at = pT->pev->origin + Vector(0, 0, 8.0f) + tv * 0.06f + Vector(F.aimErr.x, F.aimErr.y, 0.0f);
			me->SetLookAt("Loner-Strike: race aim", &at, PRIORITY_HIGH, 0.4f, false, 2.0f);
			float d = (at - me->EyePosition()).Length();
			UTIL_MakeVectors(me->pev->v_angle + me->pev->punchangle);
			Vector to = (at - me->EyePosition()).Normalize();
			float tol = Q_max(1.2f, float(atanf(16.0f / Q_max(1.0f, d)) * (180.0f / M_PI)));
			if (DotProduct(to, gpGlobals->v_forward) > cosf(tol * float(M_PI / 180.0)))
			{
				me->PrimaryAttack();
				r.shots++;
			}
		}
		return;
	}
	F.nextAt = now + RANDOM_FLOAT(0.25f, 0.45f);
	F.weapon = 0;
	F.target = 0;
	float aggro = me->LsAggro(), skill = me->LsSkill();
	float myS = -1.0f;
	// (its place in the race: rivals ahead are worth more)
	int myIdx = i;
	auto progress = [&](int pi) -> float {
		const RaceBot &o = s_rb[pi];
		return float(o.lap) * 1.0e5f + float(o.next) * 1000.0f;
	};
	myS = progress(myIdx);
	CBasePlayer *best = nullptr;
	float bestScore = 1.0e9f;
	for (int k = 1; k <= gpGlobals->maxClients; k++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(k);
		if (!p || p == me || !p->IsAlive() || p->pev->takedamage == DAMAGE_NO || me->BotRelationship(p) == CCSBot::BOT_TEAMMATE)
			continue;
		float d = (p->pev->origin - me->pev->origin).Length();
		if (d > 1500.0f || !me->IsVisible(p))
			continue;
		bool ahead = progress(k) > myS;
		float score = d * (ahead ? 0.6f : 1.0f);
		if (score < bestScore)
		{
			bestScore = score;
			best = p;
		}
	}
	if (!best)
		return;
	float d = (best->pev->origin - me->pev->origin).Length();
	// (a grenade: at a rival where it'll be when it goes off - the throw has to land near, and not by itself)
	int nade = he ? WEAPON_HEGRENADE : fl ? WEAPON_FLASHBANG : 0;
	if (nade && d > 200.0f && d < 1400.0f && RANDOM_FLOAT(0.0f, 1.0f) < 0.35f + 0.5f * aggro + 0.3f * skill)
	{
		if (LsRacerThrowStart(nade, best, (nade == WEAPON_HEGRENADE ? 330.0f : 230.0f) * (0.45f + 0.25f * (1.0f - skill))))
		{
			r.nades++;
			LsWhy("race: a grenade where a rival will be");
			return;
		}
	}
	// (a gun: a rival in reach, while it's in sight)
	if (gun && d < 900.0f)
	{
		F.target = best->entindex();
		F.weapon = gun;
		F.until = now + RANDOM_FLOAT(1.0f, 2.0f) + skill;
		F.nextAt = F.until;
		if (!pAct || pAct->m_iId != gun)
		{
			for (int slot = PRIMARY_WEAPON_SLOT; slot <= PISTOL_SLOT; slot++)
				for (CBasePlayerItem *item = me->m_rgpPlayerItems[slot]; item; item = item->m_pNext)
					if (item->m_iId == gun)
						me->SelectItem(STRING(item->pev->classname));
		}
		me->LsWhy("race: shoots a rival");
	}
}

// Race status: the line and the learning
static void LineStatus()
{
	if (!s_lineOk)
	{
		CONSOLE_ECHO("  the line: none (%s)\n", s_vehicles ? "too short a way" : "on foot");
		return;
	}
	float lo = 9.0f, hi = 0.0f, sum = 0.0f;
	for (float f : s_learn)
	{
		lo = Q_min(lo, f);
		hi = Q_max(hi, f);
		sum += f;
	}
	CONSOLE_ECHO("  the line: %d gates, %.0f units, ideal lap %.1f s; learned speed %.2f-%.2f (mean %.3f)\n", int(s_gates.size()), s_lineLen[LINE_TIERS - 1], s_idealLap,
		lo, hi, s_learn.empty() ? 1.0f : sum / float(s_learn.size()));
}

// The round's results, a line a racer in the log (tests: who was on which driver - bot_ls_race_ab)
static void RaceStatsLog()
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		RaceBot &r = s_rb[i];
		// (not the countdown on the line: the round's start time moves at its end, and that came here as a round of its own)
		if (!p || !r.raced || r.lapStart < 0.0f)
			continue;
		UTIL_LogPrintf("ls_race_stat \"%s\" bot %d team %d arm %s laps %d next %d done %d place %d time %.1f best_lap %.1f colls %d offs %d deaths %d nades %d shots %d ideal %.1f skill %.2f drive %.1f\n",
			STRING(p->pev->netname), p->IsBot() ? 1 : 0, p->m_iTeam, LsRaceNew(p) ? "new" : "old", r.lap, r.next, r.done ? 1 : 0, r.place, r.done ? r.finishAt - s_raceRoundAt : 0.0f,
			r.bestLap, r.colls, r.offs, r.deaths, r.nades, r.shots, s_idealLap, p->IsBot() ? static_cast<CCSBot *>(p)->LsSkill() : 0.0f,
			r.done && r.wheelAt > 0.0f ? r.finishAt - r.wheelAt : 0.0f);
	}
}

void LsRaceCommand()
{
	const char *what = CMD_ARGV(2);
	if (FStrEq(what, "on"))
	{
		if (!s_raceOn)
			s_raceRead = false;
		s_raceOn = true;
		if (!TheNavAreaList.empty())
		{
			s_raceNavFor = g_lsNavLoads;
			RaceRead();
		}
		return;
	}
	if (FStrEq(what, "off"))
	{
		LearnSave();
		s_raceOn = false;
		s_raceRead = false;
		s_cps.clear();
		return;
	}
	if (FStrEq(what, "dump"))
	{
		// (tests: the gates and the best line to maps/<map>.lsrdump - a gate a line "g x y z ax ay lo hi t fixed air", then
		// "p x y z s r g" a point of the line)
		char gd[256], path[512];
		GET_GAME_DIR(gd);
		Q_snprintf(path, sizeof(path), "%s/maps/%s.lsrdump", gd, STRING(gpGlobals->mapname));
		FILE *f = fopen(path, "wt");
		if (f)
		{
			for (const RGate &g : s_gates)
				fprintf(f, "g %.0f %.0f %.0f %.2f %.2f %.0f %.0f %.0f %d %d\n", g.c.x, g.c.y, g.c.z, g.ax.x, g.ax.y, g.lo, g.hi, g.t, g.fixed ? 1 : 0, g.air ? 1 : 0);
			for (int t = 0; t < LINE_TIERS; t++)
				for (const RPt &pt : s_line[t])
					fprintf(f, "p%d %.0f %.0f %.0f %.0f %.0f %d\n", t, pt.p.x, pt.p.y, pt.p.z, pt.s, pt.r, pt.g);
			for (size_t i = 0; i < s_cps.size(); i++)
				fprintf(f, "c %.0f %.0f %.0f %.0f\n", s_cps[i].at.x, s_cps[i].at.y, s_cps[i].at.z, s_cps[i].r);
			for (CNavArea *a : TheNavAreaList)
				fprintf(f, "a %.0f %.0f %.0f %.0f %.0f\n", a->GetExtent()->lo.x, a->GetExtent()->lo.y, a->GetExtent()->hi.x, a->GetExtent()->hi.y, a->GetCenter()->z);
			fclose(f);
			CONSOLE_ECHO("ls_mode race: dumped to %s\n", path);
		}
		return;
	}
	if (FStrEq(what, "gate"))
	{
		// (tests: why a gate is as wide as it is - the traces each way from its middle)
		int gi = Q_atoi(CMD_ARGV(3));
		if (gi < 0 || gi >= int(s_gates.size()))
			return;
		const RGate &g = s_gates[gi];
		CONSOLE_ECHO("gate %d: c %.0f %.0f %.0f ax %.1f %.1f lo %.0f hi %.0f t %.0f\n", gi, g.c.x, g.c.y, g.c.z, g.ax.x, g.ax.y, g.lo, g.hi, g.t);
		for (int sg = -1; sg <= 1; sg += 2)
		{
			Vector base = g.c + Vector(0, 0, 30.0f), dir(g.ax.x * sg, g.ax.y * sg, 0.0f);
			TraceResult tr;
			UTIL_TraceLine(base, base + dir * 400.0f, ignore_monsters, ignore_glass, nullptr, &tr);
			CBaseEntity *h = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			CONSOLE_ECHO("  side %d at 30: frac %.2f solid %d all %d hit %s n %.2f\n", sg, tr.flFraction, tr.fStartSolid, tr.fAllSolid, h ? STRING(h->pev->classname) : "-", tr.vecPlaneNormal.z);
			UTIL_TraceLine(g.c + Vector(0, 0, 14.0f), g.c + Vector(0, 0, 14.0f) + dir * 400.0f, ignore_monsters, ignore_glass, nullptr, &tr);
			h = tr.pHit ? CBaseEntity::Instance(tr.pHit) : nullptr;
			CONSOLE_ECHO("  side %d at 14: frac %.2f solid %d hit %s n %.2f\n", sg, tr.flFraction, tr.fStartSolid, h ? STRING(h->pev->classname) : "-", tr.vecPlaneNormal.z);
			for (float r = 16.0f; r <= 160.0f; r += 48.0f)
			{
				Vector p = base + dir * r;
				UTIL_TraceLine(p, p - Vector(0, 0, 78.0f), ignore_monsters, ignore_glass, nullptr, &tr);
				CONSOLE_ECHO("    down at %.0f: frac %.2f solid %d z %.0f hurt %d\n", r, tr.flFraction, tr.fStartSolid, tr.vecEndPos.z, InHurt(tr.vecEndPos) ? 1 : 0);
			}
		}
		return;
	}
	if (FStrEq(what, "probe"))
	{
		// (tests: the floor over a box - ls_mode race probe x0 y0 x1 y1 step ztop: each spot's floor under ztop, 'L' a liquid,
		// '-' none within 400; rows from y1 down)
		float x0 = Q_atof(CMD_ARGV(3)), y0 = Q_atof(CMD_ARGV(4)), x1 = Q_atof(CMD_ARGV(5)), y1 = Q_atof(CMD_ARGV(6)), st = Q_max(8.0f, float(Q_atof(CMD_ARGV(7)))), zt = Q_atof(CMD_ARGV(8));
		for (float y = y1; y >= y0; y -= st)
		{
			char line[1024];
			Q_snprintf(line, sizeof(line), "y%6.0f ", y);
			for (float x = x0; x <= x1 && Q_strlen(line) < 1000; x += st)
			{
				TraceResult tr;
				UTIL_TraceLine(Vector(x, y, zt), Vector(x, y, zt - 400.0f), ignore_monsters, ignore_glass, nullptr, &tr);
				char c[16];
				if (tr.fStartSolid)
					Q_strlcpy(c, "    S");
				else if (tr.flFraction >= 1.0f)
					Q_strlcpy(c, "    -");
				else if (Liquid(tr.vecEndPos))
					Q_snprintf(c, sizeof(c), " L%3d", int(tr.vecEndPos.z) % 1000);
				else
					Q_snprintf(c, sizeof(c), " %4d", int(tr.vecEndPos.z));
				Q_strlcat(line, c, sizeof(line));
			}
			CONSOLE_ECHO("%s\n", line);
		}
		return;
	}
	if (FStrEq(what, "save"))
	{
		s_learnDirty = true;
		LearnSave();
		return;
	}
	if (FStrEq(what, "status"))
	{
		CONSOLE_ECHO("ls_mode race: %s, %s course, %.0f units, %d checkpoints, %d laps, the finish %s, %d finished this round, %d started again from a pit (map)\n", s_raceOn ? "on" : "off",
			s_loop ? "a circuit" : "a one-way", s_courseLen, int(s_cps.size()), RaceLaps(), s_finishWhy, s_finished, s_pitKills);
		LineStatus();
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot())
				continue;
			const RaceBot &r = s_rb[i];
			CONSOLE_ECHO("  %s: lap %d, checkpoint %d%s, %s at %.0f %.0f %.0f, ride phase %d, deaths %d; %s driver, line %d at %d, hits %d, offs %d, best lap %.1f, grenades %d, shots %d\n", STRING(p->pev->netname), r.lap + 1, r.next, r.done ? " (finished)" : "",
				p->IsAlive() ? "alive" : "dead", p->pev->origin.x, p->pev->origin.y, p->pev->origin.z, LsRidePhase(static_cast<CCSBot *>(p)), p->m_iDeaths,
				LsRaceNew(p) ? "new" : "old", r.tier, r.lineAt, r.colls, r.offs, r.bestLap, r.nades, r.shots);
		}
		return;
	}
	CONSOLE_ECHO("ls_mode race on | off | status | save\n");
}
