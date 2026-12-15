// Zombie Escape's gap code exactly as cut9 had it (ls-120cut9 e68adb15, cs_bot_ls_deathrun.cpp: the nav repair, the gap and floor
// checks, the path tick, the gap jump's drive), every name of its own prefixed Z9. Deathrun's code grew past it a long way (holds for a
// floor, teleport queues, lining up for jumps, door waits, nav links made at every pace): run for Zombie Escape's humans - CTs - it held
// them at gaps while the zombies came, Jurassic 0 rounds of 30 with 3+ humans out against cut9's 45%. Generated from cut9's file by
// a script; not edited by hand. Included at the end of cs_bot_ls_deathrun.cpp; LsZe9Mode() picks it (drtest3 256: Zombie Escape on
// deathrun's code instead).
static bool Z9LsDrSeparated(const CNavArea *a, const CNavArea *b);
static bool Z9LsDrJumps();

struct Z9Box { Vector lo, hi; };

// A trigger_hurt that's always on and kills (or near enough): a pit's floor, a laser grid that
// never stops. Switched ones (a name, or starting off) are traps, not the map
static void Z9DeadlyHurts(std::vector<Z9Box> &out)
{
	out.clear();
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
	{
		if (pEnt->pev->dmg < 50.0f || (pEnt->pev->spawnflags & 2) || !FStringNull(pEnt->pev->targetname))
			continue;
		// (its own box: absmin/absmax are padded a unit all round, and on a floor a unit decides)
		Z9Box b;
		b.lo = pEnt->pev->origin + pEnt->pev->mins;
		b.hi = pEnt->pev->origin + pEnt->pev->maxs;
		out.push_back(b);
	}
}

// A player standing on this floor spot is in one (feet to head overlapping the trigger, as the
// engine tests it: both boxes padded a unit, so a floor 2 units over a deadly trigger still touches it)
static bool Z9DeadlyAt(const std::vector<Z9Box> &boxes, const Vector &floor)
{
	for (const Z9Box &b : boxes)
		if (floor.x >= b.lo.x && floor.x <= b.hi.x && floor.y >= b.lo.y && floor.y <= b.hi.y && floor.z <= b.hi.z + 2.0f && floor.z + HumanHeight >= b.lo.z - 2.0f)
			return true;
	return false;
}

static bool Z9InBoxes(const std::vector<Z9Box> &boxes, const Vector &p, float pad = 0.0f)
{
	for (const Z9Box &b : boxes)
		if (p.x >= b.lo.x - pad && p.x <= b.hi.x + pad && p.y >= b.lo.y - pad && p.y <= b.hi.y + pad && p.z >= b.lo.z - pad && p.z <= b.hi.z + pad)
			return true;
	return false;
}

// ---- learning --------------------------------------------------------------------------------

struct Z9Link { Vector from, to; int dir; };
static std::vector<unsigned char> Z9s_slid;		// nodes looked down a slope from (each way)
static int Z9s_slideSeeds = 0;
static std::vector<Vector> Z9s_body;				// where a player's body gets (LsBodyFlood), from what, crouched
static std::vector<int> Z9s_bodyFrom;
static std::vector<char> Z9s_bodyCrouch;
static size_t Z9s_bodyAt = 0;
static bool Z9s_bodyDone = false;
static int Z9s_bodySeeds = 0;
static std::vector<Z9Link> Z9s_learnLinks;			// gaps found while learning (linked when the areas are made)
static std::vector<unsigned char> Z9s_scanned;	// node id -> directions looked across for a gap
static std::vector<Z9Box> Z9s_learnHurts;
static std::vector<int> Z9s_teleSeeded;			// trigger_teleports whose destination has been seeded
static std::vector<int> Z9s_ioSeeded;			// teleport destinations seeded for the map I/O (bot_ls_mapio)
static int Z9s_gapSeeds = 0, Z9s_teleSeeds = 0;

// The ground under a point, by a trace down from it (doors that are floors count)
static bool Z9GroundBelow(const Vector &from, float depth, float *z, Vector *normal, edict_t **hit = nullptr)
{
	TraceResult tr;
	Vector to = from - Vector(0, 0, depth);
	edict_t *ignore = nullptr;
	Vector start = from;
	for (int tries = 0; tries < 4; tries++)
	{
		UTIL_TraceLine(start, to, ignore_monsters, dont_ignore_glass, ignore, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f)
			return false;
		if (tr.pHit && IsEntityWalkable(VARS(tr.pHit), WALK_THRU_DOORS | WALK_THRU_BREAKABLES) && !LsFloorTop(tr))
		{
			ignore = tr.pHit;
			start = tr.vecEndPos - Vector(0, 0, 1.0f);
			continue;
		}
		*z = tr.vecEndPos.z;
		*normal = tr.vecPlaneNormal;
		if (hit)
			*hit = tr.pHit;
		return true;
	}
	return false;
}

// A running jump from a node's edge one way: the nearest grid point it lands on, if any.
// The jump: 240 units/s along (a knife or pistol run, a little short of 250), 268 up (45 units
// high), feet tucked 18 more for a landing higher up (a duck-jump); a hull that fits all the way;
// a floor to land on that's flat enough, not a deadly trigger, not a fall that hurts much
static bool Z9GapJumpVec(const Vector &p, Vector2D d, bool runup, Vector *land, Vector *landNormal, bool say);
static bool Z9s_jumpRelaxed = false;	// (a runner with no other way: the full running jump's landing isn't checked)
static float Z9s_jumpSpeed = 0.0f;		// (a hop at this speed along rather than a full running jump: 0 = full)

static bool Z9GapJumpAt(const Vector &p, int dir, bool runup, Vector *land, Vector *landNormal, bool say)
{
	Vector2D d;
	DirectionToVector2D((NavDirType)dir, &d);
	return Z9GapJumpVec(p, d, runup, land, landNormal, say);
}

// The same check any way along the ground (d: a unit vector)
static bool Z9GapJumpVec(const Vector &p, Vector2D d, bool runup, Vector *land, Vector *landNormal, bool say)
{

	// room to stand where it takes off, and a step behind it to run up from
	TraceResult tr;
	Vector stand(p.x, p.y, p.z + HalfHumanHeight + 1.0f);
	UTIL_TraceHull(stand, stand, ignore_monsters, human_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
	{
		if (say)
			CONSOLE_ECHO("  no room to stand at the takeoff\n");
		return false;
	}
	if (!runup)
	{
		if (say)
			CONSOLE_ECHO("  no step behind to run up from\n");
		return false;
	}

	const float vh = Z9s_jumpSpeed > 0.0f ? Z9s_jumpSpeed : 240.0f, vz = 268.0f, g = 800.0f;
	for (float L = 2.0f * GenerationStepSize; L <= 9.0f * GenerationStepSize + 0.1f; L += GenerationStepSize)
	{
		Vector col(p.x + d.x * L, p.y + d.y * L, p.z + 64.0f);
		float gz;
		Vector n;
		if (!Z9GroundBelow(col, 64.0f + 200.0f, &gz, &n) || n.z < 0.7f)
		{
			if (say)
				CONSOLE_ECHO("  %.0f: no floor\n", L);
			continue;
		}
		float dz = gz - p.z;
		// (a step it could just walk onto isn't a gap: the learner would have walked it)
		if (L <= 2.0f * GenerationStepSize + 0.1f && Q_fabs(dz) < StepHeight)
		{
			float midZ;
			Vector midN;
			Vector mid(p.x + d.x * GenerationStepSize, p.y + d.y * GenerationStepSize, p.z + 32.0f);
			if (Z9GroundBelow(mid, 32.0f + 60.0f, &midZ, &midN) && !Z9DeadlyAt(Z9s_learnHurts, Vector(mid.x, mid.y, midZ)))
			{
				if (say)
					CONSOLE_ECHO("  %.0f: floor in between (walkable)\n", L);
				continue;
			}
		}
		// flight: takes off at the node's edge (half a step out), lands a little way in
		float flight = L - 0.5f * GenerationStepSize + 8.0f;
		float t = flight / vh;
		float zAt = vz * t - 0.5f * g * t * t;
		bool duck = false;
		if (zAt < dz + 2.0f)
		{
			if (zAt + 18.0f < dz + 2.0f)
			{
				if (say)
					CONSOLE_ECHO("  %.0f: too high (%.0f up)\n", L, dz);
				continue;
			}
			duck = true;
		}
		if (dz < -180.0f)
			continue;
		// where a full running jump really comes down at that height (it doesn't stop at the near
		// edge: a jump onto a small block overshoots it) - floor there too: about that height, or a
		// little lower (it lands on a lip or a step and drops onto the floor behind: dojo's walkways
		// have a raised edge), or a wall it's stopped by (it comes down at the wall's foot) - not a hole
		{
			float disc = vz * vz - 2.0f * g * (dz - (duck ? 18.0f : 0.0f));
			float tDown = disc > 0.0f ? (vz + sqrtf(disc)) / g : t;
			float reach = 0.5f * GenerationStepSize + vh * tDown;
			bool solid = true;
			for (float off = -16.0f; off <= 16.0f && solid; off += 16.0f)
			{
				float rz;
				Vector rn;
				Vector rc(p.x + d.x * (reach + off), p.y + d.y * (reach + off), gz + 40.0f);
				if (UTIL_PointContents(rc) == CONTENTS_SOLID)
					continue;	// (a wall there: it's stopped short of it)
				if (!Z9GroundBelow(rc, 40.0f + 120.0f, &rz, &rn) || rz > gz + 20.0f || rz < gz - 120.0f || Z9DeadlyAt(Z9s_learnHurts, Vector(rc.x, rc.y, rz)))
					solid = false;
			}
			if (!solid && Z9s_jumpRelaxed)
				solid = true;	// (no other way: the near-edge landing will do, a person would try it)
			if (!solid)
			{
				if (say)
					CONSOLE_ECHO("  %.0f: a full jump comes down %.0f out, and there's no floor there\n", L, reach);
				continue;
			}
		}
		// the landing has room for a standing player, and isn't deadly
		Vector at(col.x, col.y, gz + HalfHumanHeight + 1.0f);
		UTIL_TraceHull(at, at, ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.fAllSolid)
		{
			if (say)
				CONSOLE_ECHO("  %.0f: no room to land (floor %.0f)\n", L, gz);
			continue;
		}
		if (Z9DeadlyAt(Z9s_learnHurts, Vector(col.x, col.y, gz)))
		{
			if (say)
				CONSOLE_ECHO("  %.0f: deadly landing\n", L);
			continue;
		}
		// the arc, in short straight pieces, with the hull it has in the air (tucked: the short one)
		bool clear = true;
		// (the hull's centre is 37 above the feet either way: standing, or tucked 18 up in the short hull)
		const float centre = HalfHumanHeight + 1.0f;
		Vector prev(p.x + d.x * 0.5f * GenerationStepSize, p.y + d.y * 0.5f * GenerationStepSize, p.z + centre);
		const int pieces = 6;
		for (int k = 1; k <= pieces && clear; k++)
		{
			float tk = t * float(k) / float(pieces);
			float zk = vz * tk - 0.5f * g * tk * tk;
			if (k == pieces)
				zk = Q_max(zk, dz);
			Vector cur(p.x + d.x * (0.5f * GenerationStepSize + vh * tk), p.y + d.y * (0.5f * GenerationStepSize + vh * tk), p.z + zk + centre);
			UTIL_TraceHull(prev, cur, ignore_monsters, duck ? head_hull : human_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.flFraction < 1.0f)
			{
				clear = false;
				if (say)
					CONSOLE_ECHO("  %.0f: the arc hits %s at piece %d (%.0f %.0f %.0f)\n", L, tr.pHit ? STRING(tr.pHit->v.classname) : "?", k, tr.vecEndPos.x, tr.vecEndPos.y, tr.vecEndPos.z);
			}
			prev = cur;
		}
		if (!clear)
			continue;
		*land = Vector(col.x, col.y, gz);
		*landNormal = n;
		if (say)
			CONSOLE_ECHO("  %.0f: lands at %.0f %.0f %.0f%s\n", L, col.x, col.y, gz, duck ? " (duck-jump)" : "");
		return true;
	}
	return false;
}

static bool Z9GapJump(const CNavNode *node, int dir, Vector *land, Vector *landNormal)
{
	// (a run-up: two steps behind it, straight)
	const CNavNode *back = node->GetConnectedNode(OppositeDirection((NavDirType)dir));
	bool runup = back && back->GetConnectedNode(OppositeDirection((NavDirType)dir)) != nullptr;
	// (a full running jump, or a hop at walking pace where a full one carries past the landing - a
	// ledge or a lip just across, lava beyond: the runner hops it the same way)
	static const float paces[] = { 0.0f, 150.0f, 130.0f, 110.0f };
	for (float pace : paces)
	{
		Z9s_jumpSpeed = pace;
		bool ok = Z9GapJumpAt(*node->GetPosition(), dir, runup, land, landNormal, false);
		Z9s_jumpSpeed = 0.0f;
		if (ok)
			return true;
	}
	// (or a strafe or a long jump's: bot_ls_airmove, cs_bot_ls_airmove.cpp - the link's only for those who make it)
	Vector far;
	Vector2D d;
	DirectionToVector2D((NavDirType)dir, &d);
	const Vector &p = *node->GetPosition();
	if (runup && LsAirLongGap(p, d, &far))
	{
		float L = GenerationStepSize * ceilf(((far - p).Make2D().Length() - 8.0f) / GenerationStepSize);
		float gz;
		Vector n, col(p.x + d.x * L, p.y + d.y * L, far.z + 24.0f);
		if (Z9GroundBelow(col, 48.0f, &gz, &n) && n.z >= 0.7f && Q_fabs(gz - far.z) < 18.0f && !Z9DeadlyAt(Z9s_learnHurts, Vector(col.x, col.y, gz)))
		{
			*land = Vector(col.x, col.y, gz);
			*landNormal = n;
			return true;
		}
	}
	return false;
}


const int Z9MAX_PARTS = 12;

struct Z9Trap
{
	EntityHandle<CBaseEntity> button;
	Vector btn;							// the button's middle
	Vector spot;						// where the activator stands to press it (on the nav)
	int spotIdx = -1;					// ...its area
	bool reachT = false;				// the terrorist's side of the map gets there
	Z9Box parts[Z9MAX_PARTS];				// what it moves, breaks or switches on (and where a door goes)
	int partCount = 0;
	Vector mid;							// the middle of all that
	float progress = -1.0f;				// how far along the course it is (walking from the CT start)
	bool usedThisRound = false;
	int kills = 0;						// runners it got this map
};

struct Z9Tele { int from, to; Vector at; };

// A door between two learned floors (nav generation doesn't connect through a closed door): linked,
// and the button that opens it (a trap whose wiring moves it), if a runner can get to that button
struct Z9DoorLink { int from, to; EntityHandle<CBaseEntity> door; Vector at; int trap = -1; };

struct Z9Death { Vector at; int count; bool trap; float when; };

static char Z9s_map[64] = "";
static int Z9s_navLoads = -1;
static const void *Z9s_navFront = nullptr;
static size_t Z9s_navSize = 0;
static bool Z9s_ready = false;

static std::vector<CNavArea *> Z9s_areas;
static std::vector<int> Z9s_idx;				// area id -> index (-1 none)
static std::vector<std::vector<int>> Z9s_out;	// index -> areas it leads to
static std::vector<float> Z9s_prog;			// walking distance from the CT start (-1 unreached)
static std::vector<float> Z9s_progT;			// ...from the T start
static std::vector<float> Z9s_toEnd;			// to the course end
static std::vector<int> Z9s_next;				// the next area toward the end
static std::vector<char> Z9s_deadly;
static std::vector<Z9Box> Z9s_hurts;
static std::vector<Z9Trap> Z9s_traps;
static std::vector<Z9Tele> Z9s_teles;
static std::vector<Z9DoorLink> Z9s_doorLinks;

// A ledge a jump climbs from A onto B (touching areas): 0 if it does, else which check fails
// (1 not side by side, 2 not 20-56 up, 3 already linked, 4 deadly on top, 5 no room on top, 6 the way up blocked);
// dir: the way across. Used at map start and by "ls_dr ledge".
static int Z9LedgeClimb(CNavArea *A, CNavArea *B, Vector *dirOut, Vector *landOut)
{
	const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
	float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	if (dx > 4.0f || dy > 4.0f || (dx > 0.5f && dy > 0.5f))
		return 1;
	Vector ca = *A->GetCenter(), cb = *B->GetCenter();
	Vector pa, pb;
	A->GetClosestPointOnArea(&cb, &pa);
	B->GetClosestPointOnArea(&pa, &pb);
	float rise = pb.z - pa.z;
	if (rise < 20.0f || rise > 56.0f)
		return 2;
	if (A->IsConnected(B, NUM_DIRECTIONS))
		return 3;
	if (Z9DeadlyAt(Z9s_hurts, cb))
		return 4;
	Vector dir2 = (pb - pa).Make2D().IsLengthLessThan(1.0f) ? (cb - ca) : (pb - pa);
	dir2.z = 0.0f;
	dir2 = dir2.Normalize();
	Vector land = pb + dir2 * 24.0f;
	land.z = B->GetZ(&land);
	// (a duck-jump goes up tucked: the crouched hull, so a low corridor over the ledge is fine)
	TraceResult tr;
	Vector up(pa.x, pa.y, pb.z + HalfHumanHeight * 0.5f + 2.0f), top(land.x, land.y, land.z + HalfHumanHeight * 0.5f + 2.0f);
	UTIL_TraceHull(top, top, ignore_monsters, head_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return 5;
	UTIL_TraceHull(up, top, ignore_monsters, head_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.flFraction < 1.0f)
		return 6;
	if (dirOut)
		*dirOut = dir2;
	if (landOut)
		*landOut = land;
	return 0;
}

// A walkable seam A -> B the nav left unlinked: side by side, level within a step where they meet,
// and a standing player gets across (no wall between) - starwars' start corridor, ramps whose
// centres are 48 apart but meet level
static bool Z9SeamWalk(CNavArea *A, CNavArea *B)
{
	const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
	float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	if (dx > 2.0f || dy > 2.0f || A->IsConnected(B, NUM_DIRECTIONS))
		return false;
	// (a shared stretch of edge, or only a corner - a hole in the nav beside them leaves the way on
	// diagonal: the hull trace below decides whether a player gets across)
	Vector cb = *B->GetCenter(), pa, pb;
	A->GetClosestPointOnArea(&cb, &pa);
	B->GetClosestPointOnArea(&pa, &pb);
	if (Q_fabs(pb.z - pa.z) > StepHeight || Z9DeadlyAt(Z9s_hurts, cb))
		return false;
	Vector d = (cb - *A->GetCenter());
	d.z = 0.0f;
	d = d.Normalize();
	// (just above the floor - a low corridor has little room over a standing player - and the step's
	// height higher at the low end)
	Vector from = pa - d * 16.0f, to = pb + d * 16.0f;
	float za = A->GetZ(&from), zb = B->GetZ(&to), top = Q_max(za, zb);
	from.z = top + HalfHumanHeight + 2.0f;
	to.z = top + HalfHumanHeight + 2.0f;
	TraceResult tr;
	UTIL_TraceHull(from, to, ignore_monsters, human_hull, nullptr, &tr);
	return !tr.fStartSolid && tr.flFraction >= 1.0f;
}

// Is the door of this link in the way right now (a hull between the two floors hits it)
static bool Z9DoorShut(const Z9DoorLink &dl)
{
	CBaseEntity *pDoor = dl.door;
	if (!pDoor || dl.from < 0 || dl.to < 0 || size_t(dl.from) >= Z9s_areas.size() || size_t(dl.to) >= Z9s_areas.size())
		return false;
	Vector a = *Z9s_areas[dl.from]->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
	Vector b = *Z9s_areas[dl.to]->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
	TraceResult tr;
	UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tr);
	return tr.flFraction < 1.0f && tr.pHit == pDoor->edict();
}

static std::vector<Z9Death> Z9s_deaths;
static int Z9s_endIdx = -1, Z9s_startIdx = -1, Z9s_tStartIdx = -1;
static Vector Z9s_end;
static float Z9s_course = 0.0f;
static float Z9s_lastPressAt = -99.0f;		// a trap button went down (anyone)
static float Z9s_roundStart = -1.0f;

static int Z9Index(const CNavArea *area)
{
	// (only for the nav it was read from: on a new map's first frames, before the read, the old one's areas are gone -
	// a ZE map's upkeep asked about its links 2 s after ze_jurassicpark4 loaded and read freed memory)
	if (!area || Z9s_navLoads != g_lsNavLoads)
		return -1;
	unsigned int id = area->GetID();
	return id < Z9s_idx.size() ? Z9s_idx[id] : -1;
}

static float Z9Dist(int a, int b)
{
	return (*Z9s_areas[a]->GetCenter() - *Z9s_areas[b]->GetCenter()).Length();
}

static CNavArea *Z9AreaAt(const Vector &pos, float below = 400.0f)
{
	CNavArea *area = TheNavAreaGrid.GetNavArea(&pos, below);
	if (!area)
		area = TheNavAreaGrid.GetNearestNavArea(&pos);
	return area;
}

// Dijkstra from one area (forward, or over the links backwards), deadly areas left out
static void Z9Flood(int from, bool backwards, std::vector<float> &dist, std::vector<int> *parent)
{
	size_t n = Z9s_areas.size();
	dist.assign(n, -1.0f);
	if (parent)
		parent->assign(n, -1);
	if (from < 0)
		return;
	std::vector<std::vector<int>> in;
	if (backwards)
	{
		in.resize(n);
		for (size_t i = 0; i < n; i++)
			for (int j : Z9s_out[i])
				in[j].push_back(int(i));
	}
	const std::vector<std::vector<int>> &adj = backwards ? in : Z9s_out;
	typedef std::pair<float, int> QI;
	std::vector<QI> heap;
	dist[from] = 0.0f;
	heap.push_back(QI(0.0f, from));
	while (!heap.empty())
	{
		std::pop_heap(heap.begin(), heap.end(), std::greater<QI>());
		QI top = heap.back();
		heap.pop_back();
		int i = top.second;
		if (top.first > dist[i])
			continue;
		for (int j : adj[i])
		{
			if (Z9s_deadly[j])
				continue;
			float nd = top.first + Z9Dist(i, j);
			if (dist[j] < 0.0f || nd < dist[j])
			{
				dist[j] = nd;
				if (parent)
					(*parent)[j] = i;
				heap.push_back(QI(nd, j));
				std::push_heap(heap.begin(), heap.end(), std::greater<QI>());
			}
		}
	}
}

static void Z9AddBox(Z9Trap &t, const Vector &lo, const Vector &hi)
{
	if (t.partCount >= Z9MAX_PARTS)
		return;
	t.parts[t.partCount].lo = lo;
	t.parts[t.partCount].hi = hi;
	t.partCount++;
}

// What a button's target sets off, through multi_managers and relays (as dr_bot_traps does it)
static void Z9Resolve(Z9Trap &t, const char *name, int depth)
{
	if (!name || !name[0] || depth > 4 || t.partCount >= Z9MAX_PARTS)
		return;
	CBaseEntity *pEnt = nullptr;
	int guard = 0;
	while ((pEnt = UTIL_FindEntityByTargetname(pEnt, name)) != nullptr && guard++ < 32)
	{
		if (FClassnameIs(pEnt->pev, "func_button") || FClassnameIs(pEnt->pev, "func_rot_button") || pEnt->IsPlayer())
			continue;
		if (FClassnameIs(pEnt->pev, "multi_manager"))
		{
			CMultiManager *pMM = static_cast<CMultiManager *>(pEnt);
			for (int i = 0; i < pMM->m_cTargets && i < MAX_MM_TARGETS; i++)
			{
				const char *one = STRING(pMM->m_iTargetName[i]);
				if (one && one[0] && Q_strcmp(one, name))
					Z9Resolve(t, one, depth + 1);
			}
			continue;
		}
		const char *model = STRING(pEnt->pev->model);
		if (model && model[0] == '*')
		{
			Vector lo = pEnt->pev->absmin, hi = pEnt->pev->absmax;
			Z9AddBox(t, lo, hi);
			// (a door: where it goes too)
			if (FClassnameIs(pEnt->pev, "func_door") || FClassnameIs(pEnt->pev, "func_water"))
			{
				CBaseToggle *pDoor = static_cast<CBaseToggle *>(pEnt);
				Vector move = pDoor->m_vecPosition2 - pDoor->m_vecPosition1;
				if (move.Length() > 8.0f && move.Length() < 2048.0f)
					Z9AddBox(t, lo + move, hi + move);
			}
		}
		const char *target = STRING(pEnt->pev->target);
		if (target && target[0] && Q_strcmp(target, name)
			&& (FClassnameIs(pEnt->pev, "trigger_relay") || FClassnameIs(pEnt->pev, "multisource") || FClassnameIs(pEnt->pev, "env_render")))
			Z9Resolve(t, target, depth + 1);
	}
}

static bool Z9InTrap(const Z9Trap &t, const Vector &p, float pad)
{
	for (int i = 0; i < t.partCount; i++)
	{
		const Z9Box &b = t.parts[i];
		if (p.x >= b.lo.x - pad && p.x <= b.hi.x + pad && p.y >= b.lo.y - pad && p.y <= b.hi.y + pad
			&& p.z >= b.lo.z - pad - 72.0f && p.z <= b.hi.z + pad + 72.0f)
			return true;
	}
	return false;
}

static bool Z9s_btnDown[160];
static void Z9ResetBots();

// The nav's areas, indexed, with where each leads (Z9s_areas, Z9s_idx, Z9s_out)
static size_t Z9IndexNav()
{
	unsigned int maxId = 0;
	for (CNavArea *area : TheNavAreaList)
	{
		maxId = Q_max(maxId, area->GetID());
		Z9s_areas.push_back(area);
	}
	size_t n = Z9s_areas.size();
	if (!n)
		return 0;
	Z9s_idx.assign(maxId + 1, -1);
	for (size_t i = 0; i < n; i++)
		Z9s_idx[Z9s_areas[i]->GetID()] = int(i);
	Z9s_out.assign(n, std::vector<int>());
	for (size_t i = 0; i < n; i++)
	{
		CNavArea *area = Z9s_areas[i];
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			for (int k = 0; k < area->GetAdjacentCount((NavDirType)dir); k++)
			{
				int j = Z9Index(area->GetAdjacentArea((NavDirType)dir, k));
				if (j >= 0)
					Z9s_out[i].push_back(j);
			}
		const NavLadderList *up = area->GetLadderList(LADDER_UP);
		for (NavLadderList::const_iterator it = up->begin(); it != up->end(); it++)
		{
			const CNavLadder *l = *it;
			CNavArea *tops[4] = { l->m_topForwardArea, l->m_topLeftArea, l->m_topRightArea, l->m_topBehindArea };
			for (int k = 0; k < 4; k++)
				if (Z9Index(tops[k]) >= 0)
					Z9s_out[i].push_back(Z9Index(tops[k]));
		}
		const NavLadderList *down = area->GetLadderList(LADDER_DOWN);
		for (NavLadderList::const_iterator it = down->begin(); it != down->end(); it++)
			if (Z9Index((*it)->m_bottomArea) >= 0)
				Z9s_out[i].push_back(Z9Index((*it)->m_bottomArea));
	}
	return n;
}

// Links the nav generation left out: ledges a jump climbs, walkable seams, gaps a running jump clears
static void Z9RepairLinks(size_t n, const char *who)
{
	// ledges a jump climbs: touching areas the next one 20-56 units up (over a step, within a duck-jump),
	// the arc's hull clear - nav generation leaves them unlinked and the course stopped below them
	// (starwars' start corridor: a channel, then a 36-48 unit ledge)
	{
		int made = 0, seams = 0;
		for (size_t i = 0; i < n; i++)
		{
			CNavArea *A = Z9s_areas[i];
			const Extent *ea = A->GetExtent();
			if (Z9DeadlyAt(Z9s_hurts, *A->GetCenter()))
				continue;
			for (size_t j = 0; j < n; j++)
			{
				if (i == j)
					continue;
				CNavArea *B = Z9s_areas[j];
				const Extent *eb = B->GetExtent();
				float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
				if (dx > 4.0f || dy > 4.0f)
					continue;	// (touching: side by side, or corner to corner for a seam)
				Vector dir2;
				if (Z9LedgeClimb(A, B, &dir2, nullptr) != 0)
				{
					if (Z9SeamWalk(A, B))
					{
						Vector d = *B->GetCenter() - *A->GetCenter();
						A->ConnectTo(B, Q_fabs(d.x) > Q_fabs(d.y) ? (d.x > 0 ? EAST : WEST) : (d.y > 0 ? SOUTH : NORTH));
						Z9s_out[i].push_back(int(j));
						seams++;
					}
					continue;
				}
				// (Zombie Escape: a ramp's side - walked up, not jumped at)
				if (LsZeOn() && LsNavStroll(A, B))
					continue;
				NavDirType dir = Q_fabs(dir2.x) > Q_fabs(dir2.y) ? (dir2.x > 0 ? EAST : WEST) : (dir2.y > 0 ? SOUTH : NORTH);
				A->ConnectTo(B, dir);
				Z9s_out[i].push_back(int(j));
				made++;
			}
		}
		if (made || seams)
			CONSOLE_ECHO("Loner-Strike deathrun: %d ledges a jump climbs and %d walkable seams linked\n", made, seams);
	}

	// gaps a running jump clears, linked on this nav too (a nav learned without course learning -
	// or by hand - has none): from every edge of every area, every step along it, the jump check
	// the learner uses; a landing on another area not linked yet gets a one-way link
	{
		Z9s_learnHurts = Z9s_hurts;
		int made = 0;
		for (size_t i = 0; i < n && made < 2000; i++)
		{
			CNavArea *area = Z9s_areas[i];
			if (Z9DeadlyAt(Z9s_hurts, *area->GetCenter()))
				continue;
			const Extent *e = area->GetExtent();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				bool ns = dir == NORTH || dir == SOUTH;
				// (a run-up: the area's depth that way)
				float depth = ns ? e->hi.y - e->lo.y : e->hi.x - e->lo.x;
				if (depth < 2.0f * GenerationStepSize - 1.0f)
					continue;
				float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
				CNavArea *lastTo = nullptr;
				for (float t = from + 0.5f * GenerationStepSize; t < to; t += GenerationStepSize)
				{
					Vector p;
					p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x) - (dir == EAST ? 1.0f : -1.0f) * 0.5f * GenerationStepSize;
					p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) - (dir == SOUTH ? 1.0f : -1.0f) * 0.5f * GenerationStepSize : t;
					p.z = area->GetZ(&p);
					Vector land, nrm;
					// (floor just past the edge: no gap here)
					Vector2D dv;
					DirectionToVector2D((NavDirType)dir, &dv);
					float gz;
					Vector past(p.x + dv.x * GenerationStepSize, p.y + dv.y * GenerationStepSize, p.z + 24.0f);
					if (Z9GroundBelow(past, 84.0f, &gz, &nrm) && !Z9DeadlyAt(Z9s_hurts, Vector(past.x, past.y, gz)))
						continue;
					if (!Z9GapJumpAt(p, dir, true, &land, &nrm, false))
						continue;
					Vector at = land + Vector(0, 0, 8.0f);
					CNavArea *dest = TheNavAreaGrid.GetNavArea(&at);
					if (!dest || dest == area || dest == lastTo || area->IsConnected(dest, NUM_DIRECTIONS) || Z9DeadlyAt(Z9s_hurts, *dest->GetCenter()))
						continue;
					// (only across a real gap: the areas don't touch)
					const Extent *f = dest->GetExtent();
					float sep = Q_max(Q_max(f->lo.x - e->hi.x, e->lo.x - f->hi.x), Q_max(f->lo.y - e->hi.y, e->lo.y - f->hi.y));
					if (sep <= 10.0f)
						continue;
					area->ConnectTo(dest, (NavDirType)dir);
					int j = Z9Index(dest);
					if (j >= 0)
						Z9s_out[i].push_back(j);
					lastTo = dest;
					made++;
				}
			}
		}
		if (made)
			CONSOLE_ECHO("Loner-Strike deathrun: %d gap links made on this nav\n", made);
	}

	// wider ones, a strafe or a long jump's (cs_bot_ls_airmove.cpp): for the bots who can make them
	LsAirLinksClear();
	{
		// (worked out again on the same nav: the ones made last time are linked already, kept as they were by LsAirLinksClear,
		// and out of the course's own links - Z9s_out never has them)
		std::vector<LsAirMadeLink> kept;
		LsAirLinksMade(&kept);
		for (const LsAirMadeLink &m : kept)
		{
			int a = (m.from >= 0 && size_t(m.from) < Z9s_idx.size()) ? Z9s_idx[m.from] : -1;
			int b = (m.to >= 0 && size_t(m.to) < Z9s_idx.size()) ? Z9s_idx[m.to] : -1;
			if (a >= 0 && b >= 0)
				Z9s_out[a].erase(std::remove(Z9s_out[a].begin(), Z9s_out[a].end(), b), Z9s_out[a].end());
		}
		int made = 0;
		for (size_t i = 0; i < n && made < 400; i++)
		{
			CNavArea *area = Z9s_areas[i];
			if (Z9DeadlyAt(Z9s_hurts, *area->GetCenter()))
				continue;
			const Extent *e = area->GetExtent();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				bool ns = dir == NORTH || dir == SOUTH;
				Vector2D dv;
				DirectionToVector2D((NavDirType)dir, &dv);
				float from = ns ? e->lo.x : e->lo.y, to = ns ? e->hi.x : e->hi.y;
				CNavArea *lastTo = nullptr;
				for (float t = from + 0.5f * GenerationStepSize; t < to; t += GenerationStepSize)
				{
					Vector p, land;
					p.x = ns ? t : (dir == EAST ? e->hi.x : e->lo.x) - dv.x * 12.0f;
					p.y = ns ? (dir == SOUTH ? e->hi.y : e->lo.y) - dv.y * 12.0f : t;
					p.z = area->GetZ(&p);
					if (!LsAirLongGap(p, dv, &land))
						continue;
					Vector at = land + Vector(0, 0, 8.0f);
					CNavArea *dest = TheNavAreaGrid.GetNavArea(&at);
					if (!dest || dest == area || dest == lastTo || Z9DeadlyAt(Z9s_hurts, *dest->GetCenter()) || Q_fabs(dest->GetZ(&at) - land.z) > 24.0f)
						continue;
					if (area->IsConnected(dest, NUM_DIRECTIONS))
					{
						// (linked already - learned with the strafe jumps on: still only for those who make it)
						if (Z9LsDrSeparated(area, dest) && (land - p).Make2D().Length() > 210.0f && !LsAirLongHas(area->GetID(), dest->GetID()))
							LsAirLongAdd(area->GetID(), dest->GetID(), p, dv);
						lastTo = dest;
						continue;
					}
					// (not in the course's own links, Z9s_out: where the course goes is worked out without them)
					area->ConnectTo(dest, (NavDirType)dir);
					LsAirLongAdd(area->GetID(), dest->GetID(), p, dv, true);
					lastTo = dest;
					made++;
				}
			}
		}
		if (made)
			CONSOLE_ECHO("Loner-Strike: %d links only a strafe jump makes\n", made);
	}
}


static float Z9Progress(const Vector &pos)
{
	int i = Z9Index(Z9AreaAt(pos, 200.0f));
	return i >= 0 ? Z9s_prog[i] : -1.0f;
}

static bool Z9ButtonReady(const Z9Trap &t)
{
	CBaseEntity *pBtn = t.button;
	if (!pBtn)
		return false;
	CBaseToggle *pToggle = static_cast<CBaseToggle *>(pBtn);
	return pToggle->m_toggle_state == TS_AT_BOTTOM && !pToggle->IsLockedByMaster();
}

// ---- each bot's run, and the activator's round ------------------------------------------------

struct Z9Runner
{
	float roundStart = -1.0f;
	float startAt = 0.0f;			// leaves then
	bool done = false;				// got to the end: the plain brain from here
	int waypoint = -1;				// the area it's walking to now (a stretch of the course at a time)
	float moveState = -1.0f;		// the MoveTo it sent (its state time)
	float airAt = -9.0f;			// a strafe jump ahead (cs_bot_ls_airmove.cpp)
	float holdUntil = 0.0f;			// standing still till then
	Vector holdLook;
	int waitTrap = -1;				// the trap it's waiting at (or waited at: then it goes)
	int passedTrap = -1;
	float floorWaitSince = 0.0f;	// waiting for a floor that isn't there
	float teleWaitSince = 0.0f;		// standing in a teleport that doesn't send it anywhere
	int openDoor = -1;				// a shut door on its way (Z9s_doorLinks): its button, or a wait
	float pressSince = 0.0f;		// at that door's button since
	int gaveUpArea = -1;			// the floor it last gave up on (another way) and when: back at it soon
	float gaveUpAt = -99.0f;		// after means there is no other way
	Vector gaveUpPos;
	float noWayLogAt = -99.0f;
	float noWayTryAt = -99.0f;
	float noWayJumpUntil = 0.0f;		// a no-other-way jump armed: kept armed till then
	// a jump across a gap, armed by the path
	bool gapArmed = false;
	Vector takeoff, landing;
	Vector2D gapDir;
	float edge = 0.0f;				// the takeoff edge along gapDir
	float jumpedAt = -9.0f;
	float armedAt = -9.0f;			// (the path armed it then: a jump not re-armed lately is let go)
	bool duckJump = false;
	float backUntil = 0.0f;			// backing up for a run-up
	bool tele = false;				// walking into a teleport rather than jumping
	float hopSpeed = 0.0f;			// a hop at this pace (small blocks), 0: a full running jump
	bool climb = false;				// a jump up onto a ledge: from right at its foot
	Vector paceFor;					// the learned gap whose pace was worked out, and that pace
	float paceCached = 0.0f;
	Vector lastGround;
	bool lastGroundSet = false;
	bool alive = false;
	float lastNavAt = 0.0f;
};

struct Z9Activator
{
	float roundStart = -1.0f;
	float react = 0.7f, leadLo = 0.2f, leadHi = 0.5f;
	int greed = 30, patience = 50;
	int target = -1;				// the trap it's working
	float pickAt = 0.0f;
	float seenAt = 0.0f;			// noticed runners coming into it then (0 not yet)
	bool saving = false;
	float nextPressAt = 0.0f;
	float pressAt = -1.0f;			// pressing: look at it, use
	float moveState = -1.0f;
	Vector moveTo;
	bool fighting = false;			// gave up the traps for the round
	float decideFightAt = 0.0f;
};

static Z9Runner Z9s_run[MAX_CLIENTS + 1];
static Z9Activator Z9s_act;

static void Z9ResetBots()
{
	for (int i = 0; i <= MAX_CLIENTS; i++)
	{
		Z9s_run[i].waypoint = Z9s_run[i].waitTrap = Z9s_run[i].passedTrap = -1;
		Z9s_run[i].gapArmed = false;
	}
	Z9s_act.target = -1;
}

static float Z9RoundStart()
{
	return CSGameRules() ? CSGameRules()->m_fRoundStartTime : 0.0f;
}

// Deaths are kept beside the map's knowledge, maps/<map>.lsdr: a text file, a version line then
// "x y z count trap" a line (the next visit's runners know where people fell or were caught)

static int Z9DeathsNear(const Vector &at, float r, bool *trap)
{
	int n = 0;
	*trap = false;
	for (const Z9Death &d : Z9s_deaths)
		if ((d.at - at).IsLengthLessThan(r))
		{
			n += d.count;
			*trap = *trap || d.trap;
		}
	return n;
}

static CBasePlayer *Z9TheActivator()
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && p->IsAlive() && p->m_iTeam == TERRORIST)
			return p;
	}
	return nullptr;
}


static bool Z9s_zeIndexed = false;
static int Z9s_zeIndexedFor = -1;		// (the nav load it was indexed for: a new map's nav isn't these tables)
// A new map: nothing read is kept (ServerActivate, before its nav loads)
static void Z9LsDrMapStart()
{
	Z9s_navLoads = -1;
	Z9s_ready = false;
	Z9s_map[0] = 0;
	Z9s_areas.clear();
	Z9s_idx.clear();
	Z9s_zeIndexed = false;
	Z9s_zeIndexedFor = -1;
	// (the last map's buttons and doors, by handle: a new map's edicts can match one - same slot, same serial; trap indexes
	// the bots hold are checked against the list's size)
	Z9s_traps.clear();
	Z9s_doorLinks.clear();
}

static void Z9LsZeNavRepair()
{
	Z9s_zeIndexed = false;
	if (LsDrOn())
		return;
	Z9s_ready = false;
	Z9s_map[0] = 0;	// (deathrun builds its own when it comes on)
	Z9s_navLoads = g_lsNavLoads;	// (Z9Index answers for this nav)
	Z9s_areas.clear();
	Z9s_idx.clear();
	Z9s_out.clear();
	Z9s_teles.clear();
	Z9s_doorLinks.clear();
	size_t n = Z9IndexNav();
	if (!n)
		return;
	Z9DeadlyHurts(Z9s_hurts);
	Z9RepairLinks(n, "zombie escape");
	Z9s_deadly.assign(n, 0);
	for (size_t i = 0; i < n; i++)
		Z9s_deadly[i] = Z9DeadlyAt(Z9s_hurts, *Z9s_areas[i]->GetCenter()) ? 1 : 0;
	// (no course here: the course tables sized to this nav, empty - the gap jumps read them, LsDrJumpGap)
	Z9s_prog.assign(n, -1.0f);
	Z9s_progT.assign(n, -1.0f);
	Z9s_toEnd.assign(n, -1.0f);
	Z9s_next.assign(n, -1);
	// (the runner's gap jumps use these tables - Z9LsDrJumps)
	Z9s_zeIndexed = true;
	Z9s_zeIndexedFor = g_lsNavLoads;
}

static bool Z9LsDrJumps()
{
	return (LsDrOn() && (Z9s_ready && Z9s_navLoads == g_lsNavLoads)) || (LsZeOn() && Z9s_zeIndexed && Z9s_zeIndexedFor == g_lsNavLoads && !LsDrOn());
}


bool CCSBot::LsZe9JumpArmed() const
{
	int idx = const_cast<CCSBot *>(this)->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return false;
	const Z9Runner &r = Z9s_run[idx];
	if (LsAirJumping(idx) || gpGlobals->time - r.airAt < 0.4f)
		return true;	// (a strafe jump's run-up, or lining up for one)
	return r.gapArmed && !r.tele && gpGlobals->time - r.armedAt < 0.4f;
}

static bool Z9LsDrSeparated(const CNavArea *a, const CNavArea *b)
{
	const Extent *ea = a->GetExtent(), *eb = b->GetExtent();
	float dx = Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x);
	float dy = Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y);
	return Q_max(dx, dy) > 10.0f;
}

// The floor there now (the nearest point pulled a little way in - an area's edge can be a block's
// edge - or its middle); stay: still under that point in that many seconds (a platform moving
// along, a train, something turning: where it'll be by then)
static bool Z9LsDrFloorThere(const CNavArea *area, const Vector &nearPos, float stay = 0.0f)
{
	Vector p;
	area->GetClosestPointOnArea(&nearPos, &p);
	const Vector *c = area->GetCenter();
	Vector flat(c->x, c->y, p.z);
	float toMid = (flat - p).Length();
	Vector in = toMid > 0.5f ? p + (flat - p) * (Q_min(12.0f, toMid) / toMid) : p;
	Vector spots[2] = { in, *c };
	for (int k = 0; k < 2; k++)
	{
		float z;
		Vector n;
		edict_t *hit = nullptr;
		if (!Z9GroundBelow(Vector(spots[k].x, spots[k].y, area->GetZ(&spots[k]) + 40.0f), 100.0f, &z, &n, &hit))
		{
			// (Zombie Escape: a ramp of player clip, over stairs or on its own - a line goes through it, a body stands on it:
			// ze_dustwood_lb's humans waited at the foot of one for its floor)
			if (LsZeOn())
			{
				TraceResult tr;
				float az = area->GetZ(&spots[k]);
				// (or water under where the floor was: dropped into and swum - ze_armyescape_b10_v2's hatch over the pump room
				// (*26, shot out) has only the pool 92 under it. 3bc12458 put this in deathrun's copy only, so on c10/c11 the humans
				// still stood at its edge "waiting for the floor" and dropped in one every 20-40 s: 150 s to 390 s of the round)
				UTIL_TraceLine(Vector(spots[k].x, spots[k].y, az + 8.0f), Vector(spots[k].x, spots[k].y, az - 400.0f), ignore_monsters, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f && POINT_CONTENTS(tr.vecEndPos + Vector(0, 0, 4.0f)) == CONTENTS_WATER)
					return true;
				UTIL_TraceHull(Vector(spots[k].x, spots[k].y, az + 18.0f + 30.0f), Vector(spots[k].x, spots[k].y, az + 18.0f - 30.0f), ignore_monsters, head_hull, nullptr, &tr);
				if (!tr.fStartSolid && tr.flFraction < 1.0f && (FNullEnt(tr.pHit) || tr.pHit == INDEXENT(0)))
					return true;
			}
			continue;
		}
		if (stay <= 0.0f || !hit || FNullEnt(hit) || hit == INDEXENT(0))
			return true;
		entvars_t *pv = VARS(hit);
		if (pv->avelocity.Length() > 1.0f)
		{
			// (spinning about its own upright axis - a turning pillar, a spinning disc - it's floor near the
			// axis all the time: the circle inside it doesn't move. Tipping or swinging: not to jump onto)
			bool yawOnly = Q_fabs(pv->avelocity.x) < 1.0f && Q_fabs(pv->avelocity.z) < 1.0f;
			float inner = 0.35f * Q_min(pv->size.x, pv->size.y) - 4.0f;	// (size may be its turning box: up to 1.41x)
			if (yawOnly && inner > 8.0f && (spots[k] - pv->origin).Make2D().IsLengthLessThan(inner))
				return true;
			continue;
		}
		if (pv->velocity.Length() < 1.0f)
			return true;
		Vector shift = pv->velocity * stay;
		Vector at = spots[k] - shift;
		if (at.x >= pv->absmin.x + 8.0f && at.x <= pv->absmax.x - 8.0f && at.y >= pv->absmin.y + 8.0f && at.y <= pv->absmax.y - 8.0f)
			return true;
	}
	return false;
}

// Floors that come and go (platforms, trap floors, turning stones), per area, by anyone this map:
// when it was last there, when it went, the longest it's been seen gone before it came back, and
// whether it was seen moving. A wait lasts as long as the evidence says it comes back: its own
// cycle (and a bit), 8 s for a floor never seen to move or return - then it's gone: another way
struct Z9FloorLog { float there = -999.0f, goneSince = -1.0f, cycle = 0.0f; bool moves = false, breaks = false; };
static std::vector<Z9FloorLog> Z9s_floorLog;

static void Z9LsDrFloorSeen(const CNavArea *area, bool there, bool moving = false, bool breaks = false)
{
	int i = Z9Index(area);
	if (i < 0)
		return;
	if (Z9s_floorLog.size() != Z9s_areas.size())
		Z9s_floorLog.assign(Z9s_areas.size(), Z9FloorLog());
	Z9FloorLog &f = Z9s_floorLog[i];
	float now = gpGlobals->time;
	if (f.there > now)
		f = Z9FloorLog();	// (a new map: the clock went back)
	f.moves = f.moves || moving;
	f.breaks = f.breaks || breaks;
	if (there)
	{
		if (f.goneSince >= 0.0f && !f.breaks)	// (a breakable's back at the next round: no cycle)
		{
			f.cycle = Q_max(f.cycle, now - f.goneSince);
			f.moves = true;
		}
		f.goneSince = -1.0f;
		f.there = now;
	}
	else if (f.goneSince < 0.0f)
		f.goneSince = now;
}

static float Z9LsDrFloorPatience(const CNavArea *area)
{
	int i = Z9Index(area);
	if (i < 0 || size_t(i) >= Z9s_floorLog.size())
		return 8.0f;
	const Z9FloorLog &f = Z9s_floorLog[i];
	if (f.breaks)
		return 2.0f;	// (a broken floor doesn't come back this round: no waiting for it)
	if (f.cycle > 0.0f)
		return Q_min(30.0f, 1.3f * f.cycle + 1.0f);
	return 8.0f;
}

static bool Z9LsDrFloorBroke(const CNavArea *area)
{
	int i = Z9Index(area);
	return i >= 0 && size_t(i) < Z9s_floorLog.size() && Z9s_floorLog[i].breaks;
}

// Is the floor under this area a breakable (a trap floor that, once broken, is gone for the round)
static bool Z9LsDrFloorBreakable(const CNavArea *area)
{
	const Vector *c = area->GetCenter();
	float z;
	Vector n;
	edict_t *hit = nullptr;
	if (!Z9GroundBelow(Vector(c->x, c->y, c->z + 40.0f), 100.0f, &z, &n, &hit) || !hit || FNullEnt(hit) || hit == INDEXENT(0))
		return false;
	return FClassnameIs(VARS(hit), "func_breakable");
}

// Is the floor under this spot a moving thing right now (a train, a turning door)
static bool Z9LsDrFloorMoving(const CNavArea *area)
{
	const Vector *c = area->GetCenter();
	float z;
	Vector n;
	edict_t *hit = nullptr;
	if (!Z9GroundBelow(Vector(c->x, c->y, c->z + 40.0f), 100.0f, &z, &n, &hit) || !hit || FNullEnt(hit) || hit == INDEXENT(0))
		return false;
	return VARS(hit)->velocity.Length() > 1.0f || VARS(hit)->avelocity.Length() > 1.0f;
}

void CCSBot::LsZe9PathTick()
{
	int idx = entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	Z9Runner &r = Z9s_run[idx];
	float now = gpGlobals->time;
	if (!Z9LsDrJumps() || m_pathLength < 2)
	{
		r.gapArmed = false;
		return;
	}
	// (in the air on a jump: keep steering for the landing)
	if (r.gapArmed && !(pev->flags & FL_ONGROUND) && now - r.jumpedAt < 1.5f)
	{
		m_goalPosition = r.landing;
		return;
	}
	if (LsAirJumping(idx) && !(pev->flags & FL_ONGROUND))
		return;	// (in the air on a strafe jump)
	r.gapArmed = false;
	r.tele = false;
	for (int i = Q_max(1, m_pathIndex - 1); i < m_pathLength && i <= m_pathIndex + 3; i++)
	{
		const ConnectInfo &to = m_path[i];
		const CNavArea *A = m_path[i - 1].area, *B = to.area;
		if (to.ladder || to.how > GO_WEST || A == B)
			continue;
		if (m_lastKnownArea == B)
			break;
		// a door between the two (a linked door, whichever pair of areas the path crosses it by): shut, its
		// button or a wait (LsDrTick)
		if (!Z9s_doorLinks.empty() && (pev->origin - *B->GetCenter()).Make2D().IsLengthLessThan(400.0f))
		{
			Vector a = *A->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f), b = *B->GetCenter() + Vector(0, 0, HalfHumanHeight + 4.0f);
			TraceResult tr;
			UTIL_TraceHull(a, b, ignore_monsters, human_hull, nullptr, &tr);
			if (tr.flFraction < 1.0f && tr.pHit)
			{
				for (size_t k = 0; k < Z9s_doorLinks.size(); k++)
				{
					CBaseEntity *pDoor = Z9s_doorLinks[k].door;
					if (pDoor && pDoor->edict() == tr.pHit)
					{
						r.openDoor = int(k);
						return;
					}
				}
			}
		}
		// (a ledge a jump climbs: touching, but higher than a step - jumped like a gap, tucked)
		bool climb = false;
		if (!Z9LsDrSeparated(A, B))
		{
			Vector pa, pb;
			const Vector *cb = B->GetCenter();
			A->GetClosestPointOnArea(cb, &pa);
			B->GetClosestPointOnArea(&pa, &pb);
			climb = pb.z - pa.z > 20.0f && pb.z - pa.z <= 56.0f;
			if (!climb)
				continue;
		}
		// a teleport link: walk into the trigger
		int ia = Z9Index(A), ib = Z9Index(B);
		for (const Z9Tele &tl : Z9s_teles)
			if (tl.from == ia && tl.to == ib)
			{
				r.tele = true;
				m_goalPosition = tl.at;
				// (one at a time: Deathrun Manager's semiclip makes runners within 128 units of each other
				// not solid, and what isn't solid doesn't touch triggers - two together in a teleport stay
				// put. The one nearer it goes; the others keep their distance till it's gone)
				float mine = (pev->origin - tl.at).Make2D().Length();
				if (mine < 320.0f)
				{
					bool wait = false, crowded = false;
					for (int c = 1; c <= gpGlobals->maxClients; c++)
					{
						CBasePlayer *p = UTIL_PlayerByIndex(c);
						if (!p || p == this || !p->IsAlive() || p->m_iTeam != CT)
							continue;
						float apart = (p->pev->origin - pev->origin).Make2D().Length();
						if (apart > 170.0f)
							continue;
						crowded = true;
						if ((p->pev->origin - tl.at).Make2D().Length() < mine)
							wait = true;
					}
					if (wait)
					{
						// (back the way it came along its path - on the floor, not off the side - or hold)
						Vector back = m_path[Q_max(0, m_pathIndex - 1)].pos;
						if ((back - pev->origin).Make2D().IsLengthLessThan(40.0f) && m_pathIndex >= 2)
							back = m_path[m_pathIndex - 2].pos;
						m_goalPosition = back;
						r.holdLook = tl.at;
						r.teleWaitSince = 0.0f;
						LsWhy("deathrun: lets one through the teleport");
						return;
					}
					if (crowded)
						r.teleWaitSince = 0.0f;
				}
				// (close: walked straight into it, Z9LsDrDrive - not round the edge of a hole beside it)
				if ((pev->origin - tl.at).Make2D().IsLengthLessThan(200.0f))
				{
					r.gapArmed = true;
					r.hopSpeed = 0.0f;
					r.climb = false;
					r.armedAt = now;
					r.landing = tl.at;
					r.jumpedAt = -9.0f;
				}
				// (in it a while and still here: it's switched off - another way for a while)
				if ((pev->origin - tl.at).Make2D().IsLengthLessThan(40.0f))
				{
					if (r.teleWaitSince <= 0.0f)
						r.teleWaitSince = now;
					else if (now - r.teleWaitSince > 2.5f)
					{
						LsForceBadArea(A, 30.0f);
						DestroyPath();
						r.teleWaitSince = 0.0f;
						LsWhy("deathrun: teleport off");
					}
				}
				else
					r.teleWaitSince = 0.0f;
				break;
			}
		if (r.tele)
			return;
		// a gap: run at the edge, jump, land a little way in
		Vector2D d;
		DirectionToVector2D((NavDirType)to.how, &d);
		const Extent *e = A->GetExtent();
		float edgeAlong = (to.how == NORTH) ? -e->lo.y : (to.how == SOUTH) ? e->hi.y : (to.how == EAST) ? e->hi.x : -e->lo.x;
		Vector takeoff = to.pos;
		if (to.how == NORTH || to.how == SOUTH)
			takeoff.y = (to.how == NORTH) ? e->lo.y : e->hi.y;
		else
			takeoff.x = (to.how == EAST) ? e->hi.x : e->lo.x;
		Vector land;
		B->GetClosestPointOnArea(&takeoff, &land);
		land.x += d.x * 24.0f;
		land.y += d.y * 24.0f;
		land.z = B->GetZ(&land);
		// (the floor over there isn't there right now - a platform away, a trap floor open: wait)
		bool there = Z9LsDrFloorThere(B, land);
		Z9LsDrFloorSeen(B, there, there && Z9LsDrFloorMoving(B), there && Z9LsDrFloorBreakable(B));
		// (and still there by the time it lands: a moving platform's timed, not jumped at blindly)
		if (there && !Z9LsDrFloorThere(B, land, 0.6f))
			there = false;
		if (!there)
		{
			if ((pev->origin - takeoff).Make2D().IsLengthLessThan(150.0f))
			{
				if (r.floorWaitSince <= 0.0f)
					r.floorWaitSince = now;
				if (now - r.floorWaitSince > Z9LsDrFloorPatience(B))
				{
					// (gone: a jump over it if there's one, else another way - or, none, a jump / keep waiting)
					if (LsZe9JumpGap(i) || LsZe9FloorGone(i, B))
						return;
				}
				r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
				r.holdLook = land;
				if (r.floorWaitSince == now && cv_bot_ls_trace.value > 0.0f)
				{
					// (what it's waiting for: the gap's far area and the point looked at)
					char note[160];
					Q_snprintf(note, sizeof(note), "deathrun: floor gap wait: area %d -> %d, land %.0f %.0f %.0f", A->GetID(), B->GetID(), land.x, land.y, land.z);
					LsTraceNote(note);
				}
				LsWhy("deathrun: waits for the floor");
			}
			return;
		}
		r.floorWaitSince = 0.0f;
		// (the pace the learned jump needs: full, or a hop where a full run carries past the landing;
		// worked out once per gap)
		if ((land - r.paceFor).IsLengthGreaterThan(1.0f))
		{
			r.paceFor = land;
			r.paceCached = 0.0f;
			static const float paces[] = { 0.0f, 150.0f, 130.0f, 110.0f };
			Vector l2, n2;
			Z9s_learnHurts = Z9s_hurts;
			for (float sp : paces)
			{
				Z9s_jumpSpeed = sp;
				bool ok = Z9GapJumpVec(Vector(takeoff.x - d.x * 12.0f, takeoff.y - d.y * 12.0f, A->GetZ(&takeoff)), d, true, &l2, &n2, false);
				Z9s_jumpSpeed = 0.0f;
				if (ok)
				{
					r.paceCached = sp;
					break;
				}
			}
		}
		// (wider than a running jump surely makes: a strafe jump, if it's this one's to make; else today's jump)
		if (!climb && r.paceCached <= 0.0f && (pev->origin - takeoff).Make2D().IsLengthLessThan(340.0f))
		{
			Vector p(takeoff.x - d.x * 12.0f, takeoff.y - d.y * 12.0f, 0.0f);
			p.z = A->GetZ(&p);
			int air = LsAirLink(this, A, B, p, d);
			if (air < 0)
			{
				LsForceBadArea(B, 45.0f);
				DestroyPath();
				LsWhy("deathrun: can't make that jump, another way");
				return;
			}
			if (air > 0)
			{
				r.armedAt = r.airAt = now;
				m_goalPosition = land;
				if (LsAirJumping(idx))
				{
					LsWhy("deathrun: a strafe jump");
					ResetStuckMonitor();
				}
				else
					m_goalPosition = takeoff - Vector(d.x * 40.0f, d.y * 40.0f, 0.0f);	// (lines up first)
				return;
			}
		}
		r.gapArmed = true;
		r.hopSpeed = climb ? 150.0f : r.paceCached;
		r.climb = climb;
		r.armedAt = now;
		r.takeoff = takeoff;
		r.landing = land;
		r.gapDir = d;
		r.edge = edgeAlong;
		r.duckJump = land.z > A->GetZ(&takeoff) + 12.0f;
		m_goalPosition = land;
		SetLookAt("Loner-Strike: the jump", &land, PRIORITY_HIGH, 0.3f);
		return;
	}
	// (the floor along the next stretch isn't there now: wait at the edge)
	for (int i = m_pathIndex; i < m_pathLength && i <= m_pathIndex + 1; i++)
	{
		const CNavArea *B = m_path[i].area;
		if (B == m_lastKnownArea || m_path[i].ladder)
			continue;
		if ((pev->origin - m_path[i].pos).Make2D().IsLengthGreaterThan(120.0f))
			break;
		bool there = Z9LsDrFloorThere(B, m_path[i].pos);
		Z9LsDrFloorSeen(B, there, there && Z9LsDrFloorMoving(B), there && Z9LsDrFloorBreakable(B));
		if (there && !Z9LsDrFloorThere(B, m_path[i].pos, 0.4f))
			there = false;
		if (!there)
		{
			// a gap it can jump (a trap floor gone, a broken stretch): the next floor further along
			// within a running jump - jumped, after a moment's look (the careful look longer)
			if (r.floorWaitSince > 0.0f && now - r.floorWaitSince > 0.6f + 1.5f * (1.0f - LsAggro()) && LsZe9JumpGap(i))
				return;
			if (r.floorWaitSince <= 0.0f)
				r.floorWaitSince = now;
			if (now - r.floorWaitSince > Z9LsDrFloorPatience(B) && LsZe9FloorGone(i, B))
				return;
			r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
			r.holdLook = m_path[i].pos;
			if (r.floorWaitSince == now && cv_bot_ls_trace.value > 0.0f)
			{
				char note[160];
				Q_snprintf(note, sizeof(note), "deathrun: floor stretch wait: area %d, at %.0f %.0f %.0f", B->GetID(), m_path[i].pos.x, m_path[i].pos.y, m_path[i].pos.z);
				LsTraceNote(note);
			}
			LsWhy("deathrun: waits for the floor");
			return;
		}
	}
	r.floorWaitSince = 0.0f;
}

// The floor of path stretch i is gone: a jump from its own spot that really works (checked like the
// learner's), toward the path past it, landing nearer the end; armed for Z9LsDrDrive
bool CCSBot::LsZe9JumpGap(int i)
{
	int idx = entindex();
	Z9Runner &r = Z9s_run[idx];
	float now = gpGlobals->time;
	// (people have fallen jumping from here: no, as they'd learn)
	bool trapDeath;
	if (Z9DeathsNear(pev->origin, 150.0f, &trapDeath) >= 2 && !trapDeath)
		return false;
	int here = Z9Index(m_lastKnownArea);
	float hereToEnd = (here >= 0 && size_t(here) < Z9s_toEnd.size()) ? Z9s_toEnd[here] : -1.0f;
	float feet = GetFeetZ();
	// each way toward the path's next points past the missing floor: where the floor under it ends
	// that way, and the jump from there checked as the learner checks one (the arc's hull clear, a
	// floor to land on that's not deadly, a fall it lives through), landing somewhere nearer the end
	for (int k = i + 1; k < m_pathLength && k <= i + 5; k++)
	{
		Vector2D d = (m_path[k].pos - pev->origin).Make2D();
		float len = d.Length();
		if (len < 24.0f)
			continue;
		d = d / len;
		float edge = -1.0f;
		for (float a = 0.0f; a <= 160.0f; a += 8.0f)
		{
			float z;
			Vector n;
			Vector q(pev->origin.x + d.x * a, pev->origin.y + d.y * a, feet + 24.0f);
			if (!Z9GroundBelow(q, 60.0f, &z, &n) || Z9DeadlyAt(Z9s_hurts, Vector(q.x, q.y, z)))
			{
				edge = a;
				break;
			}
		}
		if (edge < 0.0f)
			continue;
		// (takes off half a step short of the edge, from the floor it's on)
		Vector take(pev->origin.x + d.x * Q_max(0.0f, edge - 12.0f), pev->origin.y + d.y * Q_max(0.0f, edge - 12.0f), feet);
		Vector land, n;
		Z9s_learnHurts = Z9s_hurts;
		// a full running jump, or else a hop at walking pace: small blocks with gaps between them (temple's
		// strip) are hopped one at a time - a full run carries past them into the next hole
		static const float speeds[] = { 0.0f, 150.0f, 130.0f, 110.0f };
		float hop = -1.0f;
		for (float sp : speeds)
		{
			Z9s_jumpSpeed = sp;
			bool ok = Z9GapJumpVec(take, d, true, &land, &n, false);
			Z9s_jumpSpeed = 0.0f;
			if (!ok)
				continue;
			Vector at = land + Vector(0, 0, 8.0f);
			int li = Z9Index(TheNavAreaGrid.GetNavArea(&at));
			if (li < 0 || size_t(li) >= Z9s_deadly.size() || size_t(li) >= Z9s_toEnd.size() || Z9s_deadly[li] || (hereToEnd >= 0.0f && Z9s_toEnd[li] >= 0.0f && Z9s_toEnd[li] >= hereToEnd))
				continue;
			hop = sp;
			break;
		}
		if (hop < 0.0f)
			continue;
		r.hopSpeed = hop;
		r.climb = false;
		r.gapArmed = true;
		r.tele = false;
		r.armedAt = now;
		r.landing = land;
		r.gapDir = d;
		r.edge = DotProduct(pev->origin.Make2D(), d) + edge - 4.0f;
		r.duckJump = land.z > feet + 12.0f;
		m_goalPosition = land;
		SetLookAt("Loner-Strike: the jump", &land, PRIORITY_HIGH, 0.3f);
		if (!Z9s_jumpRelaxed)
			LsWhy(hop > 0.0f ? "deathrun: hops the gap" : "deathrun: jumps the gap");	// (no other way: the caller says so)
		return true;
	}
	return false;
}

// Waited the floor's patience and no jump that's sure: another way (the floor marked bad for a minute).
// But if it gave up on this same floor lately and the new path brought it straight back, there is no
// other way: then the best jump there is (the landing at the near edge, not where a full running jump
// comes down), and failing that it keeps waiting, for as long as the floor's been seen to take to come
// back if it has, else till it does - no more marking and coming back. Says why in the trace.
// True: handled (another way, a jump, or holding on).
bool CCSBot::LsZe9FloorGone(int i, const CNavArea *B)
{
	Z9Runner &r = Z9s_run[entindex()];
	float now = gpGlobals->time;
	int b = Z9Index(B);
	// (the same floor, or the same spot: a new path round the bad area can come back to the same gap
	// by the area next to it)
	bool cameBack = now - r.gaveUpAt < 90.0f && ((b >= 0 && b == r.gaveUpArea) || (pev->origin - r.gaveUpPos).Make2D().IsLengthLessThan(200.0f));
	if (!cameBack)
	{
		r.gaveUpArea = b;
		r.gaveUpAt = now;
		r.gaveUpPos = pev->origin;
		LsForceBadArea(B, 60.0f);
		DestroyPath();
		r.floorWaitSince = 0.0f;
		LsWhy("deathrun: floor gone, another way");
		return true;
	}
	r.gaveUpAt = now;	// (still no other way)
	// (a jump found is kept armed every think while it runs up and goes - an arm not renewed within
	// 0.35 s is let go; looked for again once a second while there's none)
	if (now < r.noWayJumpUntil || now - r.noWayTryAt > 1.0f)
	{
		r.noWayTryAt = now;
		Z9s_jumpRelaxed = true;
		bool jumped = LsZe9JumpGap(i);
		Z9s_jumpRelaxed = false;
		if (jumped)
		{
			if (now >= r.noWayJumpUntil)
				r.noWayJumpUntil = now + 3.0f;
			LsWhy("deathrun: no other way, best jump there is");
			return true;
		}
		r.noWayJumpUntil = 0.0f;
	}
	// (keep waiting: the floor's own cycle if it's been seen, else till it comes back)
	if (now - r.noWayLogAt > 3.0f)
	{
		bool trapDeath;
		bool fell = Z9DeathsNear(pev->origin, 150.0f, &trapDeath) >= 2 && !trapDeath;
		int fi = Z9Index(B);
		bool seen = fi >= 0 && size_t(fi) < Z9s_floorLog.size() && Z9s_floorLog[fi].cycle > 0.0f;
		LsWhy(Z9LsDrFloorBroke(B) ? "deathrun: no other way, the floor's broken for the round"
			: fell ? "deathrun: no other way, people fell jumping here: waits for the floor"
			: seen ? "deathrun: no other way, no jump in reach: waits out the floor's cycle"
			: "deathrun: no other way, no jump in reach: waits till the floor comes back");
		r.noWayLogAt = now;
	}
	r.holdUntil = Q_max(r.holdUntil, now + 0.3f);
	return true;
}

// For the strafe jumps (cs_bot_ls_airmove.cpp): a deadly spot; a runner told to wait
static bool Z9LsDrDeadlySpot(const Vector &floor)
{
	return Z9DeadlyAt(Z9s_hurts, floor);
}

// A link that's a short cut along the course: both ends on it without the link, the far one a good way on
static bool Z9LsDrShortcut(const CNavArea *from, const CNavArea *to)
{
	int a = Z9Index(from), b = Z9Index(to);
	if (a < 0 || b < 0 || size_t(a) >= Z9s_toEnd.size() || size_t(b) >= Z9s_toEnd.size() || Z9s_deadly[b])
		return false;
	return Z9s_prog[a] >= 0.0f && Z9s_prog[b] >= 0.0f && Z9s_toEnd[a] >= 0.0f && Z9s_toEnd[b] >= 0.0f && Z9s_toEnd[b] < Z9s_toEnd[a] - 300.0f;
}

// (a map with no course of its own: its deadly triggers read for the strafe jumps)
static void Z9LsDrHurtsRead()
{
	Z9DeadlyHurts(Z9s_hurts);
}

static bool Z9LsDrHolding(int idx)
{
	return LsDrOn() && Z9s_ready && gpGlobals->time < Z9s_run[idx].holdUntil;
}

// The test bench's jump over a lane (ls_air test -2): armed as the path would

static bool Z9s_drTest = false;
static void Z9LsDrTestArm(int idx, const Vector &takeoff, const Vector &landing, const Vector2D &dir, bool on)
{
	Z9s_drTest = on;
	Z9Runner &r = Z9s_run[idx];
	r.gapArmed = on;
	r.tele = r.climb = false;
	r.hopSpeed = 0.0f;
	r.armedAt = gpGlobals->time;
	r.takeoff = takeoff;
	r.landing = landing;
	r.gapDir = dir;
	r.edge = DotProduct(takeoff.Make2D(), dir);
	r.duckJump = landing.z > takeoff.z + 12.0f;
}

// Each command: the jump across a gap, timed at the edge (a think is too coarse for that), with a
// run-up if it got there slowly, steered at the landing, tucked for one that's higher up
static void Z9LsDrDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (!bot->IsBot() || !bot->IsAlive())
		return;
	int idx = bot->entindex();
	if (idx < 1 || idx > MAX_CLIENTS)
		return;
	Z9Runner &r = Z9s_run[idx];
	if (!r.gapArmed || (!Z9LsDrJumps() && !Z9s_drTest))
		return;
	if (LsAirJumping(idx) && !Z9s_drTest)
		return;	// (a strafe jump's keys: cs_bot_ls_airmove.cpp)
	CCSBot *me = static_cast<CCSBot *>(bot);
	float now = gpGlobals->time;
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	// (only while the path keeps arming it, or in the air on the jump; not in a fight)
	bool fresh = now - r.armedAt < 0.35f || (!ground && now - r.jumpedAt < 1.5f);
	if (!fresh || (bot->m_iTeam != CT && !Z9s_drTest) || me->IsAttacking() || me->IsOnLadder())
	{
		r.gapArmed = false;
		return;
	}
	Vector2D o = bot->pev->origin.Make2D();
	Vector2D wish;
	if (r.tele)
	{
		// (into the teleport: straight at its middle, no jump)
		wish = r.landing.Make2D() - o;
		float len = wish.Length();
		if (len < 4.0f)
			return;
		wish = wish / len;
	}
	else if (ground)
	{
		float toEdge = r.edge - DotProduct(o, r.gapDir);
		float speed = DotProduct(bot->pev->velocity.Make2D(), r.gapDir);
		if (now < r.backUntil)
		{
			wish = -r.gapDir;
			// (backing up for a run-up only onto floor: off a narrow catwalk the jump crosses from its side, the run-up
			// went off the back edge - ze_blackmesa_cave's humans fell from the catwalks by its heli pad)
			Vector behind(bot->pev->origin.x - r.gapDir.x * 28.0f, bot->pev->origin.y - r.gapDir.y * 28.0f, bot->pev->origin.z);
			TraceResult tb;
			UTIL_TraceHull(behind, behind - Vector(0, 0, 60.0f), ignore_monsters, human_hull, bot->edict(), &tb);
			if (LsZeOn() && (tb.fStartSolid || tb.flFraction >= 1.0f))
				r.backUntil = 0.0f;
		}
		else
		{
			wish = (r.landing.Make2D() - o);
			float len = wish.Length();
			wish = len > 1.0f ? wish / len : r.gapDir;
			// (takes off as late as the jump needs: a long one - stepping stones near a running jump's
			// limit - from the very edge; a short one may go early, with room to spare)
			float pace = r.hopSpeed > 0.0f ? r.hopSpeed : 250.0f;
			float need = DotProduct(r.landing.Make2D(), r.gapDir) - r.edge;
			float slack = 0.66f * pace - need;
			float early = Q_min(14.0f + 0.06f * Q_max(0.0f, speed), Q_max(3.0f, 0.5f * slack));
			if (r.climb)
				early = 6.0f;	// (up onto a ledge: from its foot, or the jump meets the wall on the way up)
			if (toEdge < early && toEdge > -20.0f && now - r.jumpedAt > 0.8f)
			{
				// (a full jump wants a run at it; a hop its own pace, give or take)
				// (a full jump: fast enough for the gap it is - air time about two thirds of a second - not always a full run;
				// a short gap off a narrow catwalk has no room for the run)
				float needSpeed = LsZeOn() ? Q_max(120.0f, Q_min(200.0f, need / 0.6f)) : 200.0f;	// (Zombie Escape only: deathrun's courses keep the full run)
				bool paced = r.hopSpeed > 0.0f ? (speed > 0.6f * r.hopSpeed && speed < 1.35f * r.hopSpeed) : speed > needSpeed;
				if (paced)
				{
					if (me->IsCrouching())
						me->StandUp();
					if (me->Jump(MUST_JUMP))
						r.jumpedAt = now;
				}
				else if (toEdge < 6.0f)
					r.backUntil = now + 0.45f;
			}
		}
	}
	else
	{
		if (now - r.jumpedAt > 1.5f)
			return;
		wish = (r.landing.Make2D() - o);
		float len = wish.Length();
		wish = len > 1.0f ? wish / len : r.gapDir;
		if (r.duckJump)
			*buttons |= IN_DUCK;
	}
	// the move in the world, into forward and strafe for where it's looking
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	float speed = (!r.tele && r.hopSpeed > 0.0f) ? r.hopSpeed : 250.0f;
	float wx = wish.x * speed, wy = wish.y * speed;
	*forward = wx * c + wy * s;
	*strafe = wx * s - wy * c;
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

// ---- ls_dr ------------------------------------------------------------------------------------


