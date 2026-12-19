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
// 131072 a drive's way down a strip narrower than the vehicle stays on the strip (not moved onto the floor beside it the nav lacks)
cvar_t cv_bot_ls_race_off = { "bot_ls_race_off", "0", FCVAR_SERVER, 0.0f, nullptr };

bool LsRaceOff(int bit)
{
	return (int(cv_bot_ls_race_off.value) & bit) != 0;
}

// A new map starts with no race (ServerActivate, before the plugins' plugin_cfg): Racing's plugin turns
// it on again on a race map. Its "ls_mode race off" from plugin_end is queued, and the queue runs while
// the next map loads (InstallGameRules' exec game.cfg), when the brain takes no commands: the race stayed
// on into the next mode's map, and Classic's bots raced instead of fighting (1.2, after Racing)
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
				float nd = e.first + (*b->GetCenter() - *a->GetCenter()).Length();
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

static void RaceRead()
{
	s_cps.clear();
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
	Dijkstra(areas, si, blocked, dist, parent);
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
	// the way there
	std::vector<int> way;
	for (int i = fin; i >= 0; i = parent[i])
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
		Dijkstra(areas, far, block, d2, p2);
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
			run = 0.0f;
		}
	}
	RaceWrite();
	CONSOLE_ECHO("ls_mode race: %s course, %.0f units, %d checkpoints, the finish %s%s\n", s_loop ? "a circuit" : "a one-way", s_courseLen, int(s_cps.size()), s_finishWhy,
		s_vehicles ? ", in vehicles" : ", on foot");
}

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
		s_raceRoundAt = roundAt;
		s_finished = 0;
		for (int i = 0; i <= MAX_CLIENTS; i++)
			s_rb[i] = RaceBot();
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
	if (r.life != m_iDeaths)
	{
		// (a new life: the race from where it is - the checkpoints it got through stand)
		r.life = m_iDeaths;
		r.goAt = now + RANDOM_FLOAT(0.15f, 0.4f) + (1.0f - skill) * RANDOM_FLOAT(0.2f, 1.0f);
	}
	if (now < r.goAt || IsOnLadder())
		return true;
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
		else if (now - r.lostSince > r.lostFor && (pev->flags & FL_ONGROUND))
		{
			r.lostSince = -1.0f;
			s_pitKills++;
			if (cv_bot_ls_trace.value > 0.0f)
				CONSOLE_ECHO("ls_mode race: %.1f %s fell where there's no way back (%.0f %.0f %.0f): kill, from the start again\n", now, STRING(pev->netname), at.x, at.y, at.z);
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
				if (r.lap >= RaceLaps())
				{
					r.done = true;
					s_finished++;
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
		s_raceOn = false;
		s_raceRead = false;
		s_cps.clear();
		return;
	}
	if (FStrEq(what, "status"))
	{
		CONSOLE_ECHO("ls_mode race: %s, %s course, %.0f units, %d checkpoints, %d laps, the finish %s, %d finished this round, %d started again from a pit (map)\n", s_raceOn ? "on" : "off",
			s_loop ? "a circuit" : "a one-way", s_courseLen, int(s_cps.size()), RaceLaps(), s_finishWhy, s_finished, s_pitKills);
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsBot())
				continue;
			const RaceBot &r = s_rb[i];
			CONSOLE_ECHO("  %s: lap %d, checkpoint %d%s, %s at %.0f %.0f %.0f, ride phase %d, deaths %d\n", STRING(p->pev->netname), r.lap + 1, r.next, r.done ? " (finished)" : "",
				p->IsAlive() ? "alive" : "dead", p->pev->origin.x, p->pev->origin.y, p->pev->origin.z, LsRidePhase(static_cast<CCSBot *>(p)), p->m_iDeaths);
		}
		return;
	}
	CONSOLE_ECHO("ls_mode race on | off | status\n");
}
