/*
*
*   Loner-Strike additions to the CZ bots: Zombie Plague (ZP 4.3 and ZP 5.0). The kit plugin
*   (gm_zpbots) tells the brain who is a zombie and who has a special class, through the mode's
*   roles: ls_mode role <who> zombie | nemesis | assassin (the zombie side), human | survivor |
*   sniper (the human side; no role is human too). The team never says it - ZP moves players
*   between teams late, and other zombie mods use either team - so the sides here come from the
*   roles alone (BotRelationship asks LsZpTie through LsModeTie).
*
*   Zombies play like people playing zombie: they know roughly where the humans are (the radar,
*   the noise, where humans always camp), not exactly; the pack goes for the one alone or
*   reloading before the group, and comes at them from several sides rather than in a line; the
*   chase runs to where the human is running to; a class that leaps runs straight in on the
*   ground for the mod to launch it; one shot to pieces down a corridor goes round instead.
*
*   Humans play like a good holdout: in groups of three to five (by where they spawned), each at a
*   holdout picked from the nav mesh (no waypoints) near it - ways in the zombies can only take one
*   at a time (a choke, a ladder top, a crouch hole or vent, a ledge they climb), few of them, a way
*   out besides, high ground, room, away from the zombies - and camped tight. A camper doesn't
*   trade, peek, hunt noises or chase; it holds the trigger on one coming in. They hold it (Last Stand's defend station) without
*   chasing out of it, each watching its own way in, and look back at it mid-fight while others
*   are on the same zombie; they reload in turns while a partner fires, the pistol with one
*   close; a frost at the first zombie to reach the way in, fire on a bunch, a flare on a dark
*   map; one leaping in is shot in the air and backed off from. They back off shooting by gun,
*   ammo and numbers, never turning their backs, and within the spot - out along its fallback
*   only once one is inside - then move on to the next holdout when this one falls. In the
*   infection delay they go straight there and don't bunch up. The kit's avoids on each zombie
*   (team 3: the human side) keep their paths off the zombies. The last human runs and hides; a
*   survivor or sniper hunts.
*
*   ls_mode zp on | off                         zombie play (off: the sides by team again)
*   ls_mode zp leap <who> <cooldown | 0>        who leaps (ZP launches bots itself), how often
*   ls_mode zp last <player | 0>                the last human
*   ls_mode zp status
*
*/

#include "precompiled.h"
bool LsZeOn();	// (cs_bot_ls_ze.cpp)
#include <vector>
#include <algorithm>
#include <set>
#include <map>

// (the zombies' climbs: 1 Zombie Plague, 2 Zombie Escape too, 0 off)
cvar_t cv_bot_ls_zp_climb = { "bot_ls_zp_climb", "1", 0, 0.0f, nullptr };
// (zombies run down a human on the run - no flanking, pack or gap waits, sneaking or hidden ways behind one that's
// moving: 1 in Zombie Escape, 2 in every zombie mode, 0 the old way. Zombie Plague's sims lost rounds with it on)
cvar_t cv_bot_ls_zp_chase = { "bot_ls_zp_chase", "1", 0, 1.0f, nullptr };
// (a zombie throws an infection bomb it has into a bunch of humans; 0 never)
cvar_t cv_bot_ls_zp_infbomb = { "bot_ls_zp_infbomb", "1", 0, 1.0f, nullptr };
static bool LsZpClimbsOn() { extern bool LsZeOn(); return cv_bot_ls_zp_climb.value >= (LsZeOn() ? 2.0f : 1.0f); }
static bool s_zpOn = false;
static int s_zpLast = 0;						// the last human (0 none)
static float s_zpLeapCd[MAX_CLIENTS + 1];		// a leap every that many seconds (0 none)
static float s_zpRoundAt = -1.0f;				// the round the holdouts' state is for (its start)
static float s_zpFirstAt = -1.0f;				// when the round's first zombies turned (-1 not yet)
static bool s_zpFirst[MAX_CLIENTS + 1];			// ...who they were

// ---- sides ----------------------------------------------------------------------------------

static bool LsZpRoleIs(int index, const char *role)
{
	return FStrEq(LsModeRole(index), role);
}

static bool LsZpZombieRole(int index)
{
	return LsZpRoleIs(index, "zombie") || LsZpRoleIs(index, "nemesis") || LsZpRoleIs(index, "assassin");
}

// One of ZP's big classes: nemesis, assassin (they wade in), survivor, sniper (they hunt)
static bool LsZpBoss(int index)
{
	return LsZpRoleIs(index, "nemesis") || LsZpRoleIs(index, "assassin");
}

static bool LsZpHero(int index)
{
	return LsZpRoleIs(index, "survivor") || LsZpRoleIs(index, "sniper");
}

bool LsZpOn()
{
	return s_zpOn;
}

// (BotRelationship asks this for every look round: the roles are read once a frame)
int LsZpSide(int index)
{
	static int s_side[MAX_CLIENTS + 1];
	static float s_at = -1.0f;
	if (!s_zpOn || index < 1 || index > MAX_CLIENTS)
		return LS_ZP_HUMAN;
	if (gpGlobals->time != s_at)
	{
		s_at = gpGlobals->time;
		for (int i = 1; i <= MAX_CLIENTS; i++)
			s_side[i] = LsZpZombieRole(i) ? LS_ZP_ZOMBIE : LS_ZP_HUMAN;
	}
	return s_side[index];
}

int LsZpTie(int i, int j)
{
	if (!s_zpOn)
		return -1;
	return LsZpSide(i) == LsZpSide(j) ? 0 : 1;
}

int LsZpPathBits(const CBasePlayer *pPlayer)
{
	if (!s_zpOn || !pPlayer)
		return 0;
	return LsZpSide(const_cast<CBasePlayer *>(pPlayer)->entindex()) == LS_ZP_ZOMBIE ? LS_ZP_PATH_ZOMBIE : LS_ZP_PATH_HUMAN;
}

bool CCSBot::LsZpZombie() const
{
	return s_zpOn && LsZpSide(const_cast<CCSBot *>(this)->entindex()) == LS_ZP_ZOMBIE;
}

// Each living player on a side
template <typename F>
static void LsZpForSide(int side, F f)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(pPlayer) || !pPlayer->IsAlive() || LsZpSide(i) != side)
			continue;
		f(pPlayer);
	}
}

static float LsZpDist2D(const Vector &a, const Vector &b)
{
	return (a - b).Make2D().Length();
}

static Vector LsZpDir2D(const Vector &from, const Vector &to)
{
	Vector d(to.x - from.x, to.y - from.y, 0.0f);
	float len = d.Length();
	return len > 1.0f ? d / len : Vector(1.0f, 0.0f, 0.0f);
}

static Vector LsZpTurn(const Vector &dir, float degrees)
{
	float c = BotCOS(degrees), s = BotSIN(degrees);
	return Vector(dir.x * c - dir.y * s, dir.x * s + dir.y * c, 0.0f);
}

// A spot on the nav mesh near a point (the point itself if there's no mesh)
static Vector LsZpOnMesh(const Vector &pos)
{
	CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&pos, true);
	if (!area)
		return pos;
	Vector spot = pos;
	area->GetClosestPointOnArea(&pos, &spot);
	return spot;
}

Vector LsZpOnMeshPublic(const Vector &pos)
{
	return LsZpOnMesh(pos);
}

// ---- the humans' holdouts (from the nav mesh, once a map) ----------------------------------

const int LS_ZP_SPOTS = 48;
const int LS_ZP_LANES = 6;				// the ways in a holdout keeps (the widest first)
const int LS_ZP_OUTS = 4;				// ...and the ways out they can't come in by (drops)
struct LsZpSpot
{
	Vector at;
	float score = 0.0f;			// how defensible (the map's part of it)
	float r = 250.0f;			// how big it is
	bool fallen = false;		// overrun this round
	int lanes = 0;				// the ways in: where each opens into the spot...
	Vector lane[LS_ZP_LANES];
	float laneW[LS_ZP_LANES];	// ...and how wide it is (a ladder, a vent, a crouch: single file)
	int outs = 0;				// one-way ways out (a drop): a fallback the zombies don't come in by
	Vector out[LS_ZP_OUTS];
	bool raised = false;		// up on something: every way in is a climb (a jump up, a ladder) - kept to its own level
};
static LsZpSpot s_zpSpot[LS_ZP_SPOTS];
static int s_zpSpotCount = 0;
static int s_zpSpotsFor = -1;			// the nav load they were worked out for
static bool s_zpSpotsSight = false;		// ...with the map's sight knowledge (high ground) ready

// The humans split into groups of two to four, each at a holdout of its own: a big group at one
// spot is an open yard of guns all on the same zombie
const int LS_ZP_GROUPS = 4;
struct LsZpGroup
{
	int base = -1;				// its holdout (-1 none to be had yet)
	float serial = -1.0f;		// which pick that is (the bots' goals follow it)
	float pickedAt = -1.0f;
	float r = 250.0f;
	int members = 0;			// humans in it, as of the last upkeep
	float frostAt = -100.0f;	// its last frost, fire and flare (one at a time, not all at once)
	float fireAt = -100.0f;
	float flareAt = -100.0f;
	Vector fallback;			// the way it backs up together once one is inside (as of then)
	float fallbackAt = -100.0f;
};
static LsZpGroup s_zpGroup[LS_ZP_GROUPS];
static int s_zpGroups = 0;
static float s_zpSerial = 0.0f;
static int s_zpGroupOf[MAX_CLIENTS + 1];	// each human's group (-1 none)
static int s_zpLaneOf[MAX_CLIENTS + 1];		// ...and the way in it watches there (-1 none)
static float s_zpCheckAt = 0.0f;

static int LsZpGroupOf(int index)
{
	if (index < 1 || index > MAX_CLIENTS)
		return -1;
	int g = s_zpGroupOf[index];
	return (g >= 0 && g < s_zpGroups) ? g : -1;
}

// The holdout someone holds (null: none)
static const LsZpSpot *LsZpSpotOf(int index, const LsZpGroup **group = nullptr)
{
	int g = LsZpGroupOf(index);
	if (g < 0 || s_zpGroup[g].base < 0)
		return nullptr;
	if (group)
		*group = &s_zpGroup[g];
	return &s_zpSpot[s_zpGroup[g].base];
}

// How defensible an area is, as the middle of a holdout: the ground within a few steps of it, and
// its ways in - how many and how wide (a ladder, a vent, a crouch hole or a ledge they climb up
// to lets them in one at a time; an open side lets them all in at once). It needs a way out too:
// a dead end is a grave once it's breached, a drop they can't climb is the best fallback. High
// ground, a ladder top, room for a group and cover count as well. (out: its ways in and out, kept)
static float LsZpSpotScore(CNavArea *seed, float *radius, LsZpSpot *out = nullptr)
{
	const int REGION = 40, WAYS = 16;
	struct Way
	{
		Vector at;
		float width;
		bool narrow, in;
	};
	CNavArea *region[REGION];
	Way ways[WAYS];
	int nRegion = 0, nWays = 0;
	const Vector *c = seed->GetCenter();
	region[nRegion++] = seed;
	float size = 0.0f, reach = 0.0f;
	int cover = 0;
	bool ladderTop = false;
	int insAll = 0, insClimbed = 0;	// the links in from round about, and those of them climbed up
	bool zeOld = LsZeOn();
	// (the ways in that open side by side - an open side cut into several nav areas - are one wide
	// way, not several narrow ones)
	auto addWay = [&](const Vector &at, float width, bool narrow, bool in) {
		for (int k = 0; k < nWays; k++)
		{
			Way &w = ways[k];
			if (w.in == in && (w.at - at).IsLengthLessThan(130.0f))
			{
				w.width += width;
				w.narrow = w.narrow && narrow && w.width <= 100.0f;
				return;
			}
		}
		if (nWays < WAYS)
			ways[nWays++] = { at, width, narrow, in };
	};
	for (int n = 0; n < nRegion; n++)
	{
		CNavArea *area = region[n];
		size += area->GetSizeX() * area->GetSizeY();
		reach = Q_max(reach, LsZpDist2D(*area->GetCenter(), *c));
		for (auto spot : *area->GetHidingSpotList())
			if (spot->HasGoodCover())
				cover++;
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			for (auto &connect : *area->GetAdjacentList((NavDirType)dir))
			{
				CNavArea *adj = connect.area;
				bool inRegion = false;
				for (int k = 0; k < nRegion && !inRegion; k++)
					inRegion = region[k] == adj;
				if (inRegion)
					continue;
				const Vector *ac = adj->GetCenter();
				Vector portal;
				float half = 0.0f;
				area->ComputePortal(adj, (NavDirType)dir, &portal, &half);
				// (a way in: they can walk back in by it; one they can't - a drop - is only a way out)
				bool in = adj->IsConnected(area, OppositeDirection((NavDirType)dir));
				// (the step at the edge between them: walked both ways, it's the same ground - the holdout goes on over
				// it; jumped up, it's a ledge or a crate they climb one at a time: the holdout ends there)
				float step = area->GetZ(&portal) - adj->GetZ(&portal);
				// (Zombie Escape's humans, when a map gives them no escape to run for, hold as they did)
				bool walk = zeOld || (in && Q_fabs(step) <= StepHeight + 6.0f);
				if (walk && nRegion < REGION && LsZpDist2D(*ac, *c) < 300.0f && Q_fabs(ac->z - c->z) < 90.0f)
				{
					region[nRegion++] = adj;
					continue;
				}
				portal.z = area->GetZ(&portal);
				bool climb = !zeOld && in && step > StepHeight + 6.0f;
				bool narrow = 2.0f * half <= 80.0f || (adj->GetAttributes() & (NAV_CROUCH | NAV_JUMP)) || climb;
				addWay(portal, 2.0f * half, narrow, in);
				// (raised up a jump or a crouch-jump a body makes - the human bots climb onto one by the body's way when the path
				// follower misses it; higher than that is a boost: not a way in)
				if (in)
				{
					insAll++;
					insClimbed += (climb && step <= JumpCrouchHeight + 2.0f) ? 1 : 0;
				}
			}
		}
		// (a ladder down from here: a ladder top - one way up, one at a time; a ladder up from
		// here, one way down, one at a time too)
		const NavLadderList *down = area->GetLadderList(LADDER_DOWN);
		if (down && !down->empty())
		{
			ladderTop = true;
			for (auto ladder : *down)
			{
				addWay(ladder->m_top, 40.0f, true, true);
				insAll++;
				insClimbed++;
			}
		}
		const NavLadderList *up = area->GetLadderList(LADDER_UP);
		if (up)
			for (auto ladder : *up)
			{
				addWay(ladder->m_bottom, 40.0f, true, true);
				insAll++;	// (down it onto them: not a climb up)
			}
	}
	*radius = Q_max(150.0f, Q_min(reach + 50.0f, 350.0f));
	// (up on something - a big crate, a ledge, a ladder's top: every way in is climbed, one at a time, as people camp
	// in Zombie Plague; room for a few there is less than on the floor)
	bool raised = !zeOld && insAll > 0 && insClimbed == insAll;
	// (room for a few: a cupboard isn't a holdout)
	if (size < (raised ? 110.0f * 110.0f : 150.0f * 150.0f))
		return -1.0f;
	// how many ways in, weighed by width: one at a time half, a doorway most of one, an open side
	// more than one
	int ins = 0, outs = 0;
	float load = 0.0f;
	for (int k = 0; k < nWays; k++)
	{
		const Way &w = ways[k];
		if (!w.in)
		{
			outs++;
			continue;
		}
		ins++;
		load += w.narrow ? 0.5f : w.width < 160.0f ? 0.8f : Q_min(2.5f, 1.0f + (w.width - 160.0f) / 200.0f);
	}
	// (no way in at all: nowhere a group could get to, or hold)
	if (ins == 0)
		return -1.0f;
	float score = Q_max(-0.3f, 1.1f - 0.3f * load);
	// how far it sees out along its ways in (from the middle, eye high): a camp shoots them coming
	// down a corridor; one they come round a corner into from close gets a second of fire at
	// each - the humans fired two seconds a round each, the zombies lost a tenth of their health
	float seen = -1.0f;	// (how far down its ways in, on average: -1 none worked out)
	{
		float sight = 0.0f, weight = 0.0f;
		Vector eye = *c + Vector(0, 0, 64.0f);
		for (int k = 0; k < nWays; k++)
		{
			const Way &w = ways[k];
			if (!w.in)
				continue;
			Vector dir = LsZpDir2D(*c, w.at);
			TraceResult tr;
			UTIL_TraceLine(eye, eye + dir * 1500.0f, ignore_monsters, nullptr, &tr);
			float wgt = w.narrow ? 0.5f : 1.0f;
			sight += wgt * tr.flFraction * 1500.0f;
			weight += wgt;
		}
		if (weight > 0.0f)
		{
			sight /= weight;
			seen = sight;
			score += 0.6f * Q_min(1.0f, sight / 1000.0f) - (sight < 350.0f ? 0.3f : 0.0f);
		}
	}
	if (ins > 4)
		score -= 0.1f * (ins - 4);
	// (a way out besides the way they come in by - the best one a drop they can't climb back up)
	if (ins + outs < 2)
		score -= 0.3f;
	else if (outs > 0)
		score += 0.15f;
	score += 0.3f * Q_min(1.0f, size / (400.0f * 400.0f));
	score += 0.05f * Q_min(cover, 5);
	if (ladderTop)
		score += 0.35f;
	// (high ground as players pick it: the climb up in their sights, and somewhere to go when it's lost - a crate in a
	// corner they can't see the way to, or with no drop off it, is a trap, however high)
	if (raised)
	{
		bool covered = seen >= 350.0f, wayOut = outs > 0;
		score += covered && wayOut ? 0.35f : (covered || wayOut) ? 0.1f : -0.2f;
		raised = covered || wayOut;
		if (!raised && size < 150.0f * 150.0f)
			return -1.0f;	// (room for a few only counts up on something worth holding)
	}
	if (LsSightReady())
	{
		const LsAreaKnow *know = LsKnow(seed);
		if (know)
			score += 0.4f * know->high / 255.0f;
	}
	if (out)
	{
		out->raised = raised;
		// (the widest ways in first: they take the most watching)
		out->lanes = out->outs = 0;
		bool used[WAYS] = {};
		while (out->lanes < LS_ZP_LANES)
		{
			int best = -1;
			for (int k = 0; k < nWays; k++)
				if (ways[k].in && !used[k] && (best < 0 || ways[k].width > ways[best].width))
					best = k;
			if (best < 0)
				break;
			used[best] = true;
			out->lane[out->lanes] = ways[best].at;
			out->laneW[out->lanes] = ways[best].narrow ? Q_min(ways[best].width, 60.0f) : ways[best].width;
			out->lanes++;
		}
		for (int k = 0; k < nWays && out->outs < LS_ZP_OUTS; k++)
			if (!ways[k].in)
				out->out[out->outs++] = ways[k].at;
	}
	return score;
}

static void LsZpFindSpots()
{
	// (once a nav, and again once the high ground is known - it's worked out a little each frame)
	if (s_zpSpotsFor == g_lsNavLoads && s_zpSpotCount > 0 && (s_zpSpotsSight || !LsSightReady()))
		return;
	s_zpSpotsFor = g_lsNavLoads;
	s_zpSpotsSight = LsSightReady();
	s_zpSpotCount = 0;
	s_zpGroups = 0;
	int n = 0;
	for (auto area : TheNavAreaList)
	{
		(void)area;
		n++;
	}
	if (n == 0)
		return;
	float *score = new float[n];
	float *radius = new float[n];
	CNavArea **areas = new CNavArea *[n];
	// (only where people get to from the spawns by the nav's links a body takes - a jump up a crouch-jump high at most,
	// ladders: deko2's best-scored holdout was a ledge whose only way in came from nowhere the spawns reach)
	std::set<CNavArea *> reach;
	{
		std::vector<CNavArea *> todo;
		for (const char *cls : { "info_player_start", "info_player_deathmatch" })
			for (CBaseEntity *pS = nullptr; (pS = UTIL_FindEntityByClassname(pS, cls)) != nullptr;)
			{
				Vector o = pS->pev->origin;
				CNavArea *x = TheNavAreaGrid.GetNearestNavArea(&o);
				if (x && reach.insert(x).second)
					todo.push_back(x);
			}
		while (!todo.empty())
		{
			CNavArea *x = todo.back();
			todo.pop_back();
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < x->GetAdjacentCount((NavDirType)dir); k++)
				{
					CNavArea *y = x->GetAdjacentArea((NavDirType)dir, k);
					if (!y || reach.count(y))
						continue;
					Vector pa, pb;
					x->GetClosestPointOnArea(y->GetCenter(), &pa);
					y->GetClosestPointOnArea(&pa, &pb);
					if (pb.z - pa.z > JumpCrouchHeight + 4.0f)
						continue;
					reach.insert(y);
					todo.push_back(y);
				}
			for (int ld = 0; ld < 2; ld++)
			{
				const NavLadderList *ll = x->GetLadderList(ld ? LADDER_DOWN : LADDER_UP);
				for (NavLadderList::const_iterator it = ll->begin(); it != ll->end(); it++)
				{
					CNavArea *ends[5] = { (*it)->m_topForwardArea, (*it)->m_topLeftArea, (*it)->m_topRightArea, (*it)->m_topBehindArea, (*it)->m_bottomArea };
					for (CNavArea *y : ends)
						if (y && reach.insert(y).second)
							todo.push_back(y);
				}
			}
		}
	}
	int i = 0;
	for (auto area : TheNavAreaList)
	{
		areas[i] = area;
		score[i] = ((area->GetAttributes() & (NAV_JUMP | NAV_CROUCH)) || (!LsZeOn() && !reach.empty() && !reach.count(area))) ? -1.0f : LsZpSpotScore(area, &radius[i]);
		// (a hold point in the map's hints: a holdout, and a good one - about the best a map's
		// own gets; the pick still weighs how near it is and where the zombies are)
		if (score[i] > -1.0f && LsHintHoldArea(area))
			score[i] = Q_max(score[i], 0.1f) + 1.0f;
		i++;
	}
	// (the best, apart from each other: the next holdout isn't the next room along)
	while (s_zpSpotCount < LS_ZP_SPOTS)
	{
		int best = -1;
		for (i = 0; i < n; i++)
			if (score[i] > 0.0f && (best < 0 || score[i] > score[best]))
				best = i;
		if (best < 0)
			break;
		LsZpSpot &s = s_zpSpot[s_zpSpotCount++];
		s = LsZpSpot();
		s.at = *areas[best]->GetCenter();
		s.score = score[best];
		s.r = radius[best];
		float r;
		LsZpSpotScore(areas[best], &r, &s);
		for (i = 0; i < n; i++)
			if (score[i] > 0.0f && LsZpDist2D(*areas[i]->GetCenter(), s.at) < 450.0f)
				score[i] = -1.0f;
	}
	delete[] score;
	delete[] radius;
	delete[] areas;
	CONSOLE_ECHO("ls_mode zp: %d holdouts on this map's nav\n", s_zpSpotCount);
}

// A holdout for a group now: a good one near them, away from the zombies, not one that fell and
// not one another group holds or is near (-1 none)
bool LsPlanHoldouts(std::vector<Vector> *out);	// (cs_bot_ls_plans.cpp)

// (moving: the group's holdout fell and it moves on, zombies about - the run is where it gets caught: a
// spot close by and not past the zombies, the plan's only when it's close too)
static int LsZpPickSpot(const Vector &mid, int group, bool moving = false)
{
	int best = -1;
	float bestScore = 0.0f;
	// (the map's plan for the humans, if there's one this round: the holdouts it names come first)
	std::vector<Vector> planned;
	LsPlanHoldouts(&planned);
	for (int i = 0; i < s_zpSpotCount; i++)
	{
		LsZpSpot &s = s_zpSpot[i];
		if (s.fallen)
			continue;
		bool taken = false;
		for (int g = 0; g < s_zpGroups && !taken; g++)
			taken = g != group && s_zpGroup[g].base >= 0 && LsZpDist2D(s_zpSpot[s_zpGroup[g].base].at, s.at) < 600.0f;
		if (taken)
			continue;
		// (near counts for a lot: the run there is where a group gets caught - people camp
		// the good spot close by, not the best one across the map)
		float far = LsZpDist2D(s.at, mid);
		float score = s.score - far / (moving ? 350.0f : 700.0f) - Q_fabs(s.at.z - mid.z) / 500.0f;
		for (const Vector &p : planned)
			if (LsZpDist2D(p, s.at) < 500.0f && Q_fabs(p.z - s.at.z) < 150.0f && (!moving || far < 1200.0f))
				score += 3.0f;
		bool overrun = false;
		Vector2D way = (s.at - mid).Make2D();
		float wayLen = way.Length();
		if (wayLen > 1.0f)
			way = way / wayLen;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			float d = (pZombie->pev->origin - s.at).Length();
			if (d < 400.0f)
				overrun = true;
			else if (d < 900.0f)
				score -= 0.8f * (900.0f - d) / 900.0f;
			// (one between the group and the spot: the run goes past him)
			if (moving && wayLen > 1.0f)
			{
				Vector2D z = (pZombie->pev->origin - mid).Make2D();
				float along = DotProduct(z, way);
				if (along > 0.0f && along < wayLen)
				{
					float off = (z - way * along).Length();
					if (off < 350.0f)
						score -= 1.5f;
					else if (off < 700.0f)
						score -= 0.6f;
				}
			}
		});
		// (near one that fell: the same zombies are there)
		for (int k = 0; k < s_zpSpotCount; k++)
			if (k != i && s_zpSpot[k].fallen && LsZpDist2D(s_zpSpot[k].at, s.at) < 700.0f)
				score -= 0.4f;
		if (overrun)
			continue;
		// (in reach of another group's guns: a zombie on one is in the other's fire too - two camps
		// across the map are two fights the zombies take one at a time)
		float other = 1.0e9f;
		for (int g = 0; g < s_zpGroups; g++)
			if (g != group && s_zpGroup[g].base >= 0)
				other = Q_min(other, LsZpDist2D(s_zpSpot[s_zpGroup[g].base].at, s.at));
		if (other < 1.0e8f)
		{
			if (other >= 600.0f && other <= 1300.0f)
				score += 0.6f;
			else if (other > 2200.0f)
				score -= 0.6f * Q_min(1.0f, (other - 2200.0f) / 1500.0f);
		}
		if (best < 0 || score > bestScore)
		{
			best = i;
			bestScore = score;
		}
	}
	return best;
}

static void LsZpSetBase(int g, int base, const char *why = "start", int zombies = 0, int humans = 0);

// The round's first holdout for a group, before anyone has turned: one every member can run to before the turn
// (its walk on the nav from where each is, not a straight line), the best of the few best by the usual score; none
// in time, the one the slowest gets to first. On dust2 at the turn half the humans were still on their way
static int LsZpPickReachable(const int *ids, int n, int group, const Vector &mid)
{
	int zombies = 0;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *) { zombies++; });
	int first = LsZpPickSpot(mid, group);
	if (zombies || first < 0 || !TheCSBots())
		return first;
	static cvar_t *s_delay = nullptr;
	if (!s_delay)
		s_delay = CVAR_GET_POINTER("zp_delay");
	float delay = s_delay ? s_delay->value : 10.0f;
	// (the turn came 13 s in with zp_delay 10, measured; a run is 230 a second, the first second or two spent turning round)
	float reach = Q_max(0.0f, delay + 3.0f - TheCSBots()->GetElapsedRoundTime() - 1.5f) * 230.0f;
	// the candidates: the usual pick, then the next best with it ruled out, up to six
	int cand[6], nc = 0;
	std::vector<int> was;
	for (int k = 0; k < 6; k++)
	{
		int c = LsZpPickSpot(mid, group);
		if (c < 0)
			break;
		cand[nc++] = c;
		was.push_back(c);
		s_zpSpot[c].fallen = true;	// (out of the running for the next pick; put back below)
	}
	for (int c : was)
		s_zpSpot[c].fallen = false;
	int best = -1, quickest = -1;
	float quickestWalk = 1.0e9f;
	for (int k = 0; k < nc; k++)
	{
		const LsZpSpot &sp = s_zpSpot[cand[k]];
		CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&sp.at);
		float worst = 0.0f;
		for (int i = 0; i < n && to; i++)
		{
			CBasePlayer *pHuman = UTIL_PlayerByIndex(ids[i]);
			if (!pHuman || LsZpGroupOf(ids[i]) != group)
				continue;
			CNavArea *from = TheNavAreaGrid.GetNearestNavArea(&pHuman->pev->origin);
			ShortestPathCost cost;
			float walk = from ? NavAreaTravelDistance(from, to, cost) : -1.0f;
			worst = Q_max(worst, walk < 0.0f ? 1.0e8f : walk);
		}
		if (worst < quickestWalk)
		{
			quickestWalk = worst;
			quickest = cand[k];
		}
		if (best < 0 && worst <= reach)
			best = cand[k];
	}
	int pick = best >= 0 ? best : quickest >= 0 ? quickest : first;
	if (cv_bot_ls_trace.value > 0.0f)
		UTIL_LogPrintf("LS_ZP reach g=%d reach=%.0f first=%d pick=%d in_time=%d slowest=%.0f\n", group, reach, first, pick, best >= 0 ? 1 : 0, quickestWalk);
	return pick;
}

static void LsZpSetBase(int g, int base, const char *why, int zombies, int humans)
{
	LsZpGroup &grp = s_zpGroup[g];
	// (bot_ls_trace: each holdout pick in the log - why, from where to where - to see which moves get groups caught)
	if (cv_bot_ls_trace.value > 0.0f)
	{
		Vector from = grp.base >= 0 ? s_zpSpot[grp.base].at : Vector(0, 0, 0);
		Vector to = base >= 0 ? s_zpSpot[base].at : Vector(0, 0, 0);
		UTIL_LogPrintf("LS_ZP base g=%d why=%s from=%.0f,%.0f to=%.0f,%.0f dist=%.0f zombies=%d humans=%d members=%d t=%.1f\n", g, why, from.x, from.y, to.x, to.y,
			grp.base >= 0 && base >= 0 ? LsZpDist2D(from, to) : -1.0f, zombies, humans, grp.members, TheCSBots() ? TheCSBots()->GetElapsedRoundTime() : 0.0f);
	}
	grp.base = base;
	grp.pickedAt = gpGlobals->time;
	grp.serial = (s_zpSerial += 1.0f);
	if (base >= 0)
	{
		grp.r = s_zpSpot[base].r;
		if (cv_bot_ls_trace.value > 0.0f)
		{
			// (bot_ls_trace: the holdout, its ways in and out - a zpdbg spot line in the console log)
			const LsZpSpot &s = s_zpSpot[base];
			char buf[512];
			int n = Q_snprintf(buf, sizeof(buf), "zpdbg spot %.1f g%d b%d %.0f %.0f %.0f r%.0f |", gpGlobals->time, g, base, s.at.x, s.at.y, s.at.z, s.r);
			for (int l = 0; l < s.lanes; l++)
				n += Q_snprintf(buf + n, sizeof(buf) - n, " %.0f,%.0f,%.0f", s.lane[l].x, s.lane[l].y, s.laneW[l]);
			n += Q_snprintf(buf + n, sizeof(buf) - n, " |");
			for (int l = 0; l < s.outs; l++)
				n += Q_snprintf(buf + n, sizeof(buf) - n, " %.0f,%.0f", s.out[l].x, s.out[l].y);
			CONSOLE_ECHO("%s\n", buf);
		}
	}
}

// The humans holding (not a survivor or sniper: they hunt)
template <typename F>
static void LsZpForHolders(F f)
{
	LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
		if (!LsZpHero(pHuman->entindex()))
			f(pHuman);
	});
}

// The groups at the start of a round (or when there are none): two to four each, their holdouts
// near everyone and apart, each human to the nearest with room
static void LsZpPlanGroups()
{
	int ids[MAX_CLIENTS];
	int n = 0;
	Vector mid(0, 0, 0);
	LsZpForHolders([&](CBasePlayer *pHuman) {
		if (n < MAX_CLIENTS)
		{
			ids[n++] = pHuman->entindex();
			mid = mid + pHuman->pev->origin;
		}
	});
	s_zpGroups = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_zpGroupOf[i] = s_zpLaneOf[i] = -1;
	if (!n)
		return;
	mid = mid / float(n);
	// (three to five a group: a camp of four or five guns holds; two at a spot are picked off -
	// one camp for everyone did worse: one breach turned the lot)
	int want = n <= 5 ? 1 : Q_min(LS_ZP_GROUPS, (n + 4) / 5);
	// who goes together: by where they are now (the spawns are far apart on most maps, and the
	// middle of everyone is the middle of the map) - the one furthest from the others' picks
	// starts each group, and each human goes with the nearest start that has room
	int seed[LS_ZP_GROUPS];
	seed[0] = 0;
	for (int g = 1; g < want; g++)
	{
		int far = -1;
		float farD = -1.0f;
		for (int k = 0; k < n; k++)
		{
			float d = 1.0e9f;
			for (int j = 0; j < g; j++)
				d = Q_min(d, float((UTIL_PlayerByIndex(ids[k])->pev->origin - UTIL_PlayerByIndex(ids[seed[j]])->pev->origin).Length()));
			if (d > farD)
			{
				farD = d;
				far = k;
			}
		}
		seed[g] = far;
	}
	int room = (n + want - 1) / want + 1;
	int count[LS_ZP_GROUPS] = {};
	for (int left = n; left > 0; left--)
	{
		int who = -1, to = 0;
		float best = 1.0e9f;
		for (int k = 0; k < n; k++)
		{
			if (s_zpGroupOf[ids[k]] >= 0)
				continue;
			CBasePlayer *pHuman = UTIL_PlayerByIndex(ids[k]);
			for (int g = 0; g < want; g++)
			{
				if (count[g] >= room)
					continue;
				float d = (pHuman->pev->origin - UTIL_PlayerByIndex(ids[seed[g]])->pev->origin).Length();
				if (who < 0 || d < best)
				{
					who = k;
					to = g;
					best = d;
				}
			}
		}
		if (who < 0)
			break;
		s_zpGroupOf[ids[who]] = to;
		count[to]++;
	}
	// each group's holdout near where it is
	for (int g = 0; g < want; g++)
	{
		s_zpGroup[g] = LsZpGroup();
		s_zpGroups = g + 1;
		Vector at(0, 0, 0);
		int m = 0;
		for (int k = 0; k < n; k++)
			if (s_zpGroupOf[ids[k]] == g)
			{
				at = at + UTIL_PlayerByIndex(ids[k])->pev->origin;
				m++;
			}
		int base = LsZpPickReachable(ids, n, g, m ? at / float(m) : mid);
		if (base >= 0)
			LsZpSetBase(g, base);
	}
}

// Who is in each group now, and which way in each one watches: by number in the group, the widest
// ways first, two on one once there are more of them than ways in
static void LsZpCountGroups()
{
	for (int g = 0; g < s_zpGroups; g++)
		s_zpGroup[g].members = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_zpLaneOf[i] = -1;
	LsZpForHolders([&](CBasePlayer *pHuman) {
		int i = pHuman->entindex();
		int g = LsZpGroupOf(i);
		if (g < 0)
			return;
		LsZpGroup &grp = s_zpGroup[g];
		if (grp.base >= 0 && s_zpSpot[grp.base].lanes > 0)
			s_zpLaneOf[i] = grp.members % s_zpSpot[grp.base].lanes;
		grp.members++;
	});
	// (a bigger group spreads wider)
	for (int g = 0; g < s_zpGroups; g++)
		if (s_zpGroup[g].base >= 0)
			s_zpGroup[g].r = Q_min(450.0f, s_zpSpot[s_zpGroup[g].base].r + 20.0f * Q_max(0, s_zpGroup[g].members - 3));
}

// The group nearest a spot, but that one (-1 none)
static int LsZpNearestGroup(const Vector &at, int but)
{
	int best = -1;
	float bestD = 1.0e9f;
	for (int g = 0; g < s_zpGroups; g++)
	{
		if (g == but || s_zpGroup[g].base < 0)
			continue;
		float d = (s_zpSpot[s_zpGroup[g].base].at - at).Length();
		if (d < bestD)
		{
			best = g;
			bestD = d;
		}
	}
	return best;
}

static void LsZpWaysReset();	// (the climbs: below)
static void LsZpWaysStatus();
static void LsZpStandUpkeep();

// Once a moment for everyone: a new round starts afresh; someone new on the human side (cured,
// joined) goes to the nearest group, one left on their own joins another; a holdout overrun falls
// (more zombies in it than humans holding it) and that group moves on to the next
static void LsZpBaseUpkeep()
{
	float now = gpGlobals->time;
	if (CSGameRules() && CSGameRules()->m_fRoundStartTime != s_zpRoundAt)
	{
		s_zpRoundAt = CSGameRules()->m_fRoundStartTime;
		s_zpFirstAt = -1.0f;
		for (int i = 0; i < s_zpSpotCount; i++)
			s_zpSpot[i].fallen = false;
		s_zpGroups = 0;
		s_zpLast = 0;
		s_zpCheckAt = 0.0f;
		// (no climb way, climber or give-up left from the last round: a crate he camped then isn't where he is now)
		LsZpWaysReset();
	}
	// (where each human last stood - every frame, ahead of the moment's checks)
	LsZpStandUpkeep();
	if (now < s_zpCheckAt)
		return;
	s_zpCheckAt = now + 0.5f;
	// (worked out afresh - a new nav, the high ground known now - the groups plan again)
	LsZpFindSpots();
	if (s_zpGroups == 0)
	{
		LsZpPlanGroups();
		LsZpCountGroups();
		return;
	}
	LsZpCountGroups();
	LsZpForHolders([&](CBasePlayer *pHuman) {
		int i = pHuman->entindex();
		int g = LsZpGroupOf(i);
		if (g < 0)
		{
			g = LsZpNearestGroup(pHuman->pev->origin, -1);
			s_zpGroupOf[i] = g >= 0 ? g : 0;
		}
		else if (s_zpGroup[g].members == 1 && s_zpGroups > 1)
		{
			// (the last of its group goes over to another only when it's close: a run across the map
			// alone is where they were caught - 357 lone switches on dust2, 150 of them 800+ away)
			int to = LsZpNearestGroup(pHuman->pev->origin, g);
			if (to >= 0 && s_zpGroup[to].base >= 0 && LsZpDist2D(s_zpSpot[s_zpGroup[to].base].at, pHuman->pev->origin) > 900.0f)
				to = -1;
			if (to >= 0)
			{
				if (cv_bot_ls_trace.value > 0.0f)
					UTIL_LogPrintf("LS_ZP lone bot=\"%s\" from_g=%d to_g=%d dist=%.0f t=%.1f\n", STRING(pHuman->pev->netname), g, to,
						s_zpGroup[to].base >= 0 ? LsZpDist2D(s_zpSpot[s_zpGroup[to].base].at, pHuman->pev->origin) : -1.0f,
						TheCSBots() ? TheCSBots()->GetElapsedRoundTime() : 0.0f);
				s_zpGroupOf[i] = to;
				s_zpGroup[g].members--;
				s_zpGroup[to].members++;
			}
		}
	});
	LsZpCountGroups();
	// (the empty groups go: the rest close up)
	for (int g = s_zpGroups - 1; g >= 0 && s_zpGroups > 1; g--)
	{
		if (s_zpGroup[g].members > 0)
			continue;
		for (int k = g; k + 1 < s_zpGroups; k++)
			s_zpGroup[k] = s_zpGroup[k + 1];
		for (int i = 0; i <= MAX_CLIENTS; i++)
			if (s_zpGroupOf[i] > g)
				s_zpGroupOf[i]--;
		s_zpGroups--;
	}

	for (int g = 0; g < s_zpGroups; g++)
	{
		LsZpGroup &grp = s_zpGroup[g];
		Vector mid(0, 0, 0);
		int members = 0;
		LsZpForHolders([&](CBasePlayer *pHuman) {
			if (LsZpGroupOf(pHuman->entindex()) == g)
			{
				mid = mid + pHuman->pev->origin;
				members++;
			}
		});
		if (!members)
			continue;
		mid = mid / float(members);
		if (grp.base < 0)
		{
			int base = LsZpPickSpot(mid, g);
			if (base >= 0)
				LsZpSetBase(g, base, "none yet");
			continue;
		}
		if (now - grp.pickedAt < 6.0f)
			continue;
		const LsZpSpot &s = s_zpSpot[grp.base];
		int zombies = 0, humans = 0;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			if (LsZpDist2D(pZombie->pev->origin, s.at) < 1.3f * grp.r && Q_fabs(pZombie->pev->origin.z - s.at.z) < 150.0f)
				zombies++;
		});
		LsZpForHolders([&](CBasePlayer *pHuman) {
			if (LsZpGroupOf(pHuman->entindex()) == g && LsZpDist2D(pHuman->pev->origin, s.at) < 1.6f * grp.r
				&& Q_fabs(pHuman->pev->origin.z - s.at.z) < 150.0f)
				humans++;
		});
		// (and about to: a pack closing in on a few - more coming at it, a way off still, than the guns there can stop - is
		// left before it's in, as players leave a camp they see is lost)
		int coming = 0;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			float d = LsZpDist2D(pZombie->pev->origin, s.at);
			if (d >= 1.3f * grp.r && d < 2.6f * grp.r + 200.0f && Q_fabs(pZombie->pev->origin.z - s.at.z) < 200.0f
				&& DotProduct(pZombie->pev->velocity.Make2D(), LsZpDir2D(pZombie->pev->origin, s.at).Make2D()) > 100.0f)
				coming++;
		});
		bool aboutTo = humans >= 1 && humans <= 2 && zombies + coming >= Q_max(3, 2 * humans + 1) && !LsZeOn();
		if ((zombies >= 2 && zombies >= humans) || (zombies >= 1 && humans == 0) || aboutTo)
		{
			s_zpSpot[grp.base].fallen = true;
			LsZpSetBase(g, LsZpPickSpot(mid, g, true), aboutTo && !(zombies >= 2 && zombies >= humans) && !(zombies >= 1 && humans == 0) ? "falling" : "fell",
				zombies + coming, humans);
		}
	}
	LsZpCountGroups();
}

// ---- the command ----------------------------------------------------------------------------

void LsZpReset()
{
	LsZpWaysReset();
	s_zpOn = false;
	s_zpLast = 0;
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_zpLeapCd[i] = 0.0f;
	s_zpGroups = 0;
	s_zpRoundAt = -1.0f;
	s_zpSpotsFor = -1;
	s_zpSpotCount = 0;
}

static void LsZpStatus()
{
	CONSOLE_ECHO("ls_mode zp: %s, last human %d, %d holdouts, %d groups\n", s_zpOn ? "on" : "off", s_zpLast, s_zpSpotCount, s_zpGroups);
	LsZpWaysStatus();
	for (int g = 0; g < s_zpGroups; g++)
	{
		const LsZpGroup &grp = s_zpGroup[g];
		if (grp.base < 0)
		{
			CONSOLE_ECHO("  group %d: %d humans, no holdout yet\n", g, grp.members);
			continue;
		}
		const LsZpSpot &s = s_zpSpot[grp.base];
		CONSOLE_ECHO("  group %d: %d humans at holdout %d (%.0f %.0f %.0f) r %.0f, %d ways in, %d drops\n", g, grp.members, grp.base,
			s.at.x, s.at.y, s.at.z, grp.r, s.lanes, s.outs);
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (!UTIL_IsValidPlayer(pPlayer))
			continue;
		CONSOLE_ECHO("  %d %s: %s%s leap %.0f", i, STRING(pPlayer->pev->netname), LsZpSide(i) == LS_ZP_ZOMBIE ? "zombie" : "human",
			LsZpBoss(i) || LsZpHero(i) ? " (special)" : "", s_zpLeapCd[i]);
		if (LsZpSide(i) == LS_ZP_HUMAN && LsZpGroupOf(i) >= 0)
			CONSOLE_ECHO(", group %d lane %d", LsZpGroupOf(i), s_zpLaneOf[i]);
		CONSOLE_ECHO("\n");
	}
}


// (tests: where a player's body gets that the nav doesn't - crate tops, ledges, holes a person climbs to: the body
// flood from the spawns, its spots with no nav area under them, in clumps; each clump's height over the nav floor
// beside it and the biggest step up into it)
void LsBodyFlood(std::vector<Vector> &cells, std::vector<int> &parent, std::vector<char> &crouch, int maxCells, const Vector *from);	// (cs_bot_ls_ze.cpp)
static void LsZpClimbsReport(int show)
{
	std::vector<Vector> cells;
	std::vector<int> parent;
	std::vector<char> crouch;
	LsBodyFlood(cells, parent, crouch, 120000, nullptr);
	struct Clump { Vector sum = Vector(0, 0, 0); Vector at; int n = 0, crouched = 0; float rise = 0.0f, step = 0.0f; std::vector<Vector> members; };
	std::vector<Clump> clumps;
	int off = 0;
	// (a flood spot is a standing body's origin over the feet, crouched or not - LsBodyFloodMove)
	auto feetOf = [&](int i) { return cells[i] - Vector(0, 0, HalfHumanHeight); };
	for (size_t i = 0; i < cells.size(); i++)
	{
		Vector feet = feetOf(int(i));
		Vector probe = feet + Vector(0, 0, 8.0f);
		CNavArea *area = TheNavAreaGrid.GetNavArea(&probe, 60.0f);
		if (area && Q_fabs(area->GetZ(&feet) - feet.z) < 20.0f)
			continue;
		off++;
		// (the nav floor round it, lower down)
		float floorZ = -1.0e9f;
		for (float dx = -96.0f; dx <= 96.0f; dx += 24.0f)
			for (float dy = -96.0f; dy <= 96.0f; dy += 24.0f)
			{
				Vector q(feet.x + dx, feet.y + dy, feet.z - 24.0f);
				CNavArea *a = TheNavAreaGrid.GetNavArea(&q, 400.0f);
				if (a)
				{
					float z = a->GetZ(&q);
					if (z < feet.z - 24.0f)
						floorZ = Q_max(floorZ, z);
				}
			}
		float step = parent[i] >= 0 ? feet.z - feetOf(parent[i]).z : 0.0f;
		Clump *c = nullptr;
		for (auto &k : clumps)
			if (LsZpDist2D(k.at, feet) < 96.0f && Q_fabs(k.at.z - feet.z) < 40.0f)
			{
				c = &k;
				break;
			}
		if (!c)
		{
			clumps.push_back(Clump());
			c = &clumps.back();
			c->at = feet;
		}
		c->sum = c->sum + feet;
		c->members.push_back(feet);
		c->n++;
		c->crouched += crouch[i];
		if (floorZ > -1.0e8f)
			c->rise = Q_max(c->rise, feet.z - floorZ);
		c->step = Q_max(c->step, step);
	}
	std::sort(clumps.begin(), clumps.end(), [](const Clump &a, const Clump &b) { return a.n > b.n; });
	CONSOLE_ECHO("ls_mode zp climbs: %d body spots, %d off the nav in %d clumps\n", int(cells.size()), off, int(clumps.size()));
	int shown = 0;
	for (auto &k : clumps)
	{
		if (shown++ >= show)
			break;
		// (its spot nearest the middle: one a body really stands on)
		Vector m = k.sum * (1.0f / float(k.n)), at = k.members.front();
		for (const Vector &v : k.members)
			if ((v - m).Length() < (at - m).Length())
				at = v;
		CONSOLE_ECHO("ls_mode zp climb: %.0f %.0f %.0f spots %d crouched %d over the nav floor %.0f step up %.0f\n", at.x, at.y, at.z, k.n, k.crouched, k.rise, k.step);
	}
}


// (nav pack build: ls_mode zp navadd - where a player's body gets and the nav has no area (crate tops, beams, ledges,
// crouch holes, walkways), areas of their own: the body flood's spots off the nav, in rectangles a level and a stance
// each (crouched ones NAV_CROUCH), linked to the nav round them by the flood's own steps - up only a crouch-jump high, down
// any drop it took - so the human bots can plan to camp up there and the zombies path up. Then bot_nav_analyze for its
// hiding spots and the map knowledge again. The nav's own areas aren't touched)
bool SaveNavigationMap(const char *filename);
bool LsBodyFloodMove(const Vector &from, const Vector &to2, Vector *out, bool *crouch);	// (cs_bot_ls_ze.cpp)
static void LsZpNavAdd()
{
	if (!TheCSBots())
		return;
	std::vector<Vector> cells;
	std::vector<int> parent;
	std::vector<char> crouch;
	LsBodyFlood(cells, parent, crouch, 150000, nullptr);
	const float G = GenerationStepSize;
	auto feetOf = [&](int i) { return cells[i] - Vector(0, 0, HalfHumanHeight); };
	auto onNav = [&](const Vector &feet) -> CNavArea * {
		Vector probe = feet + Vector(0, 0, 8.0f);
		CNavArea *a = TheNavAreaGrid.GetNavArea(&probe, 60.0f);
		return (a && Q_fabs(a->GetZ(&feet) - feet.z) < 20.0f) ? a : nullptr;
	};
	// (the off-nav spots, one a grid step, by level and stance)
	struct Spot { int gx, gy; float z; bool cr; bool used; };
	std::vector<Spot> spots;
	std::map<long long, int> at;
	auto key = [](int gx, int gy, int zb, int cr) -> long long {
		return ((long long)(gx + 4000) << 36) | ((long long)(gy + 4000) << 22) | ((long long)(zb + 2000) << 2) | (long long)cr;
	};
	for (size_t i = 0; i < cells.size(); i++)
	{
		Vector f = feetOf(int(i));
		if (onNav(f))
			continue;
		int gx = int(floorf(f.x / G + 0.5f)), gy = int(floorf(f.y / G + 0.5f)), zb = int(floorf(f.z / 16.0f + 0.5f));
		long long k = key(gx, gy, zb, crouch[i] ? 1 : 0);
		if (at.count(k))
			continue;
		// (a body really stands on it there, at the grid point: the area's middle stays on its floor)
		Vector o(gx * G, gy * G, f.z + (crouch[i] ? 18.0f : HalfHumanHeight) + 1.0f);
		TraceResult tr;
		UTIL_TraceHull(o, o - Vector(0, 0, 24.0f), ignore_monsters, crouch[i] ? head_hull : human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f)
			continue;
		float z = tr.vecEndPos.z - (crouch[i] ? 18.0f : HalfHumanHeight);
		at[k] = int(spots.size());
		spots.push_back({ gx, gy, z, crouch[i] != 0, false });
	}
	auto find = [&](int gx, int gy, float z, bool cr) -> int {
		for (int zb = int(floorf(z / 16.0f + 0.5f)) - 1; zb <= int(floorf(z / 16.0f + 0.5f)) + 1; zb++)
		{
			auto it = at.find(key(gx, gy, zb, cr ? 1 : 0));
			if (it != at.end() && !spots[it->second].used && Q_fabs(spots[it->second].z - z) <= 8.0f)
				return it->second;
		}
		return -1;
	};
	// (rectangles: as long a row as goes on level, then as many such rows - 8 spots a side at most)
	int made = 0;
	std::vector<CNavArea *> added;
	for (size_t i = 0; i < spots.size(); i++)
	{
		if (spots[i].used)
			continue;
		Spot &s0 = spots[i];
		int w = 1;
		while (w < 8 && find(s0.gx + w, s0.gy, s0.z, s0.cr) >= 0)
			w++;
		int h = 1;
		for (; h < 8; h++)
		{
			bool row = true;
			for (int x = 0; x < w && row; x++)
				row = find(s0.gx + x, s0.gy + h, s0.z, s0.cr) >= 0;
			if (!row)
				break;
		}
		float zs = 0.0f;
		int n = 0;
		for (int y = 0; y < h; y++)
			for (int x = 0; x < w; x++)
			{
				int j = (x == 0 && y == 0) ? int(i) : find(s0.gx + x, s0.gy + y, s0.z, s0.cr);
				if (j < 0)
					continue;
				spots[j].used = true;
				zs += spots[j].z;
				n++;
			}
		float z = zs / float(Q_max(1, n));
		Vector lo(s0.gx * G - G * 0.5f, s0.gy * G - G * 0.5f, z), hi((s0.gx + w - 1) * G + G * 0.5f, (s0.gy + h - 1) * G + G * 0.5f, z);
		CNavArea *area = new CNavArea(&lo, &hi);
		if (s0.cr)
			area->SetAttributes(NAV_CROUCH);
		TheNavAreaList.push_back(area);
		TheNavAreaGrid.AddNavArea(area);
		added.push_back(area);
		made++;
	}
	std::set<CNavArea *> isNew(added.begin(), added.end());
	// (links: each step of the flood between two areas the nav doesn't link, one of them new - up a crouch-jump at most)
	int links = 0;
	auto areaOf = [&](int i) -> CNavArea * {
		Vector f = feetOf(i);
		Vector probe = f + Vector(0, 0, 8.0f);
		CNavArea *a = TheNavAreaGrid.GetNavArea(&probe, 60.0f);
		return (a && Q_fabs(a->GetZ(&f) - f.z) < 24.0f) ? a : nullptr;
	};
	auto link = [&](CNavArea *A, CNavArea *B) {
		if (!A || !B || A == B || A->IsConnected(B, NUM_DIRECTIONS) || (!isNew.count(A) && !isNew.count(B)))
			return;
		Vector pa, pb;
		A->GetClosestPointOnArea(B->GetCenter(), &pa);
		B->GetClosestPointOnArea(&pa, &pb);
		if (pb.z - pa.z > JumpCrouchHeight + 4.0f || (pb - pa).Make2D().IsLengthGreaterThan(80.0f))
			return;
		Vector c = *B->GetCenter() - *A->GetCenter();
		A->ConnectTo(B, Q_fabs(c.x) > Q_fabs(c.y) ? (c.x > 0 ? EAST : WEST) : (c.y > 0 ? SOUTH : NORTH));
		links++;
	};
	for (size_t i = 0; i < cells.size(); i++)
	{
		int p = parent[i];
		if (p < 0)
			continue;
		CNavArea *A = areaOf(p), *B = areaOf(int(i));
		link(A, B);
		// (and back where a body goes back: a step down or a crouch-jump up again)
		Vector back;
		bool cr;
		if (A && B && LsBodyFloodMove(cells[i], cells[p], &back, &cr))
			link(B, A);
	}
	// (new areas side by side on one level: walked between)
	for (CNavArea *A : added)
		for (CNavArea *B : added)
			if (A != B && (A->GetCenter()->z - B->GetCenter()->z) < 20.0f && (B->GetCenter()->z - A->GetCenter()->z) < 20.0f)
			{
				const Extent *ea = A->GetExtent(), *eb = B->GetExtent();
				bool touch = ea->lo.x <= eb->hi.x + 1.0f && eb->lo.x <= ea->hi.x + 1.0f && ea->lo.y <= eb->hi.y + 1.0f && eb->lo.y <= ea->hi.y + 1.0f;
				if (touch)
					link(A, B);
			}
	char gd[64]{};
	GET_GAME_DIR(gd);
	char filename[MAX_OSPATH];
	Q_snprintf(filename, sizeof(filename), "%s\\%s", gd, TheCSBots()->GetNavMapFilename());
	bool ok = made > 0 ? SaveNavigationMap(filename) : true;
	CONSOLE_ECHO("ls_mode zp navadd: %d body spots, %d off the nav; %d areas added, %d links%s - now bot_nav_analyze for hiding spots\n",
		int(cells.size()), int(spots.size()), made, links, made > 0 ? (ok ? ", nav saved" : ", SAVE FAILED") : "");
}

void LsZpCommand()
{
	const char *what = CMD_ARGV(2);
	if (FStrEq(what, "on") || FStrEq(what, "off"))
	{
		bool on = FStrEq(what, "on");
		if (on && !s_zpOn)
			s_zpRoundAt = -1.0f;
		s_zpOn = on;
		if (!on)
			s_zpLast = 0;
		return;
	}
	if (FStrEq(what, "leap"))
	{
		int who = Q_atoi(CMD_ARGV(3));
		float cd = Q_atof(CMD_ARGV(4));
		if (who < 1 || who > gpGlobals->maxClients || cd != cd || cd < 0.0f || cd > 600.0f)
		{
			CONSOLE_ECHO("ls_mode zp leap <player> <cooldown secs | 0>\n");
			return;
		}
		s_zpLeapCd[who] = cd;
		return;
	}
	if (FStrEq(what, "last"))
	{
		int who = Q_atoi(CMD_ARGV(3));
		s_zpLast = (who >= 1 && who <= gpGlobals->maxClients) ? who : 0;
		return;
	}
	if (FStrEq(what, "status"))
	{
		LsZpStatus();
		return;
	}
	if (FStrEq(what, "spots"))
	{
		LsZpFindSpots();
		for (int i = 0; i < s_zpSpotCount; i++)
		{
			const LsZpSpot &sp = s_zpSpot[i];
			CONSOLE_ECHO("ls_mode zp spot %d: %.0f %.0f %.0f score %.2f r %.0f, %d ways in, %d drops%s%s\n", i, sp.at.x, sp.at.y, sp.at.z, sp.score, sp.r,
				sp.lanes, sp.outs, sp.raised ? ", raised" : "", sp.fallen ? ", fallen" : "");
		}
		return;
	}
	// (nav pack build: ls_mode zp floodlink [cells] - the body flood's steps the nav doesn't link, all of them, shortcuts
	// too, linked; the nav saved. Bots off first)
	if (FStrEq(what, "floodlink"))
	{
		void LsZeFloodLink(int maxCells, bool all);
		LsZeFloodLink(CMD_ARGC() >= 4 ? Q_atoi(CMD_ARGV(3)) : 120000, true);
		return;
	}
	if (FStrEq(what, "navadd"))
	{
		LsZpNavAdd();
		return;
	}
	if (FStrEq(what, "climbs"))
	{
		LsZpClimbsReport(CMD_ARGC() >= 4 ? Q_atoi(CMD_ARGV(3)) : 40);
		return;
	}
	CONSOLE_ECHO("ls_mode zp on | off | leap <player> <cooldown> | last <player | 0> | status | spots | climbs [n] | floodlink [cells] | navadd\n");
}

// ---- each think -----------------------------------------------------------------------------

void CCSBot::LsZpTick()
{
	LS_PROF("LsZpTick");
	m_lsZpHolding = false;
	// (a raised holdout's level, only while it holds one)
	if (!s_zpOn || m_lsZpBaseFor < 0.0f)
		m_lsModeStationZ = 250.0f;
	if (!s_zpOn || !LsFight() || !IsAlive() || (CSGameRules() && CSGameRules()->IsFreezePeriod()))
		return;
	LsZpBaseUpkeep();
	// (how fast it's being hurt: a share of its health a second, smoothed)
	float now = gpGlobals->time;
	if (now - m_lsZpHurtMarkAt > 2.0f)
	{
		m_lsZpHurtMark = pev->health;
		m_lsZpHurtMarkAt = now;
		m_lsZpHurtRate = 0.0f;
	}
	else if (now - m_lsZpHurtMarkAt >= 0.5f)
	{
		float top = Q_max(100.0f, Q_max(float(pev->max_health), m_lsZpHurtMark));
		float rate = Q_max(0.0f, m_lsZpHurtMark - float(pev->health)) / top / (now - m_lsZpHurtMarkAt);
		m_lsZpHurtRate = 0.6f * m_lsZpHurtRate + 0.4f * rate;
		m_lsZpHurtMark = pev->health;
		m_lsZpHurtMarkAt = now;
	}
	if (LsZpZombie())
	{
		// (just turned: the holdout is the humans' business now)
		if (m_lsZpBaseFor >= 0.0f)
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZpBaseFor = -1.0f;
		}
		void LsZeClimbJump(CCSBot *me);
		LsZeClimbJump(this);
		LsZpZombieTick();
	}
	else
	{
		// (bot_ls_trace: the rounds it fires, from the clip going down)
		CBasePlayerWeapon *pGun = GetActiveWeapon();
		if (pGun && pGun->m_iId == m_lsZpClipId && pGun->m_iClip < m_lsZpClip)
			m_lsZpShots += m_lsZpClip - pGun->m_iClip;
		m_lsZpClipId = pGun ? pGun->m_iId : 0;
		m_lsZpClip = pGun ? pGun->m_iClip : 0;
		m_lsZpTarget = 0;
		m_lsZpFlankUntil = 0.0f;
		m_lsZpStyleFor = -1.0f;
		LsZpHumanTick();
	}
}

// ---- zombies --------------------------------------------------------------------------------

bool CCSBot::LsZpLeapReady() const
{
	int me = const_cast<CCSBot *>(this)->entindex();
	return me >= 1 && me <= MAX_CLIENTS && s_zpLeapCd[me] > 0.0f && gpGlobals->time >= m_lsZpNextLeap;
}

// ZP launches a bot itself (running, on the ground, someone in sight close by): it notices its own
// leap by the launch, and knows when it's back
void CCSBot::LsZpLeapWatch()
{
	int me = entindex();
	bool ground = (pev->flags & FL_ONGROUND) != 0;
	if (me >= 1 && me <= MAX_CLIENTS && s_zpLeapCd[me] > 0.0f && m_lsZpGrounded && !ground && !IsOnLadder()
		&& pev->velocity.Length2D() > 400.0f && pev->velocity.z > 150.0f)
	{
		m_lsZpNextLeap = gpGlobals->time + s_zpLeapCd[me];
		// (the trace: a "#zab" line - time,id,ability,how far its target was)
		if (cv_bot_ls_trace.value > 0.0f)
		{
			extern void LsTraceLine(const char *line);
			CBasePlayer *pT = GetEnemy() ? GetEnemy() : (m_lsZpTarget > 0 ? UTIL_PlayerByIndex(m_lsZpTarget) : nullptr);
			char line[96];
			Q_snprintf(line, sizeof(line), "#zab,%.2f,%d,leap,%.0f", gpGlobals->time, me, pT ? float((pT->pev->origin - pev->origin).Length()) : -1.0f);
			LsTraceLine(line);
		}
	}
	m_lsZpGrounded = ground;
}


// ---- climbing up to a human: where the nav doesn't go but a player's body does ------------------------------
// (1.1 players on a crate, a ledge or in a hole the nav has no area on - or no way up to - had the zombie bots stand
// on the floor under them till they shot them all. A person gets up there by walking, jumping, crouch-jumping and
// crouching through: those moves (the body flood's, LsBodyFloodMove) searched from the nav floor round the human to
// where he stands - once for everyone going for him; each zombie walks the nav to its foot and climbs it)
bool LsBodyFloodMove(const Vector &from, const Vector &to2, Vector *out, bool *crouch);	// (cs_bot_ls_ze.cpp)

struct LsZpWay
{
	Vector goal;					// the feet it was worked out for
	float at = -100.0f;				// when it was asked for
	int state = 0;					// 0 none, 1 looking, 2 found, 3 none (no way a body gets there alone)
	int fails = 0;					// zombies that set off up it and didn't get there
	float failedAt = -100.0f;		// ...when the third did (it's looked for again a while after that, not at once)
	int uid = 0;					// the human it's for (a slot someone else takes later isn't his)
	std::vector<Vector> way;		// origins along it (a standing body's height over the feet), the first on the nav
	std::vector<char> low;			// ...crouched there (1), up a ladder to there (2), through a teleport to there (3)
	std::vector<Vector> lad;		// ...that ladder's middle at its foot (a teleport: its box's middle)
	struct Node { Vector o; int parent; float g; char low; Vector lad; };
	std::vector<std::pair<Vector, Vector>> ladders;	// the map's ladders (absmin, absmax), read at the start
	struct Tele { Vector lo, hi, to; };
	std::vector<Tele> teles;		// ...its teleports that send a body near him (trigger box, where it lands)
	std::vector<Node> nodes;
	std::vector<std::pair<float, int>> open;	// a min-heap on g + the guess left
	std::set<long long> seen;
	int expanded = 0;
	float stepAt = -100.0f;			// the search last worked on then (one nobody works on isn't live)
};
// (per human - a zombie's way up to him - then per holdout: a human's way up onto a raised one)
const int LS_ZP_WAY_SPOT0 = MAX_CLIENTS + 1;
const int LS_ZP_WAY_ALT0 = LS_ZP_WAY_SPOT0 + LS_ZP_SPOTS;	// (then per human again: a second way up, from elsewhere)
const int LS_ZP_WAYS = LS_ZP_WAY_ALT0 + MAX_CLIENTS + 1;
static LsZpWay s_zpWay[LS_ZP_WAYS];
static float s_zpWayFrameAt = -1.0f;			// the frame the search budget is for...
static int s_zpWayBudget = 0;					// ...and what's left of it
const int LS_ZP_WAY_PER_FRAME = 48;				// body moves tried a frame (each a few hull traces)
const int LS_ZP_WAY_MAX = 6000;					// ...and in all, for one way (zod_labtest's walkways: a stair run 300-400 up)
const int LS_ZP_WAY_NODES = 48000;				// spots one search holds at most (each spot searched adds 12 at most)
static float s_zpWayStartFrame = -1.0f;			// a new search started in this frame already (one a frame: each walks the nav)

// Teleports a zombie stood in and wasn't sent anywhere (switched off by the map now): left out of the searches a while
struct LsZpDeadTele { Vector to; float until; };
static LsZpDeadTele s_zpDeadTele[16];
static bool LsZpTeleDead(const Vector &to)
{
	for (const LsZpDeadTele &d : s_zpDeadTele)
		if (gpGlobals->time < d.until && (d.to - to).IsLengthLessThan(32.0f))
			return true;
	return false;
}
static void LsZpTeleDeadAdd(const Vector &to)
{
	int k = 0;
	for (int i = 1; i < 16; i++)
		if (s_zpDeadTele[i].until < s_zpDeadTele[k].until)
			k = i;
	s_zpDeadTele[k].to = to;
	s_zpDeadTele[k].until = gpGlobals->time + 60.0f;
}

static long long LsZpWayKey(const Vector &o)
{
	const float G = GenerationStepSize;
	return ((long long)(floorf(o.x / G + 0.5f) + 4000) << 32) | ((long long)(floorf(o.y / G + 0.5f) + 4000) << 14) | (long long)(floorf(o.z / 32.0f) + 4000);
}

static float LsZpWayGuess(const Vector &o, const Vector &goal)
{
	return LsZpDist2D(o, goal) + Q_fabs(o.z - HalfHumanHeight - goal.z);
}

// (with the map's teleports: the cheaper of straight there and into a teleport's box, then from where it lands - so the
// search heads for a teleporter when the way up is through one: zod_labtest's walkways)
template <typename W>
static float LsZpWayGuessT(const W &w, const Vector &o)
{
	float g = LsZpWayGuess(o, w.goal);
	for (auto &t : w.teles)
	{
		Vector c(Q_max(t.lo.x, Q_min(o.x, t.hi.x)), Q_max(t.lo.y, Q_min(o.y, t.hi.y)), Q_max(t.lo.z, Q_min(o.z, t.hi.z)));
		g = Q_min(g, (c - o).Length() + LsZpWayGuess(t.to, w.goal));
	}
	return g;
}

// (there: at the human's own level, beside him - a knife's reach; his own spot is taken by him)
static bool LsZpWayAt(const Vector &o, const Vector &goal)
{
	return LsZpDist2D(o, goal) < 56.0f && Q_fabs(o.z - HalfHumanHeight - goal.z) < 20.0f;
}

// (a new search: started from the nav floor round the human - every area near it the nav takes a zombie to, below him,
// level with him a way off or above him, at its point nearest him)
static void LsZpWayStart(LsZpWay &w, const Vector &goal, CNavArea *from, const Vector *avoid = nullptr, CBaseEntity *who = nullptr)
{
	// (only from floor the nav takes a zombie to - from where the one asking is: the nav's own crate top or ledge it
	// has no way up to is no start; and how far its walk there is, so a way starts where the zombies are, not on a ledge
	// the nav reaches only the long way round: deko2's ways began 162 over the floor they stood on)
	std::map<CNavArea *, float> reach;
	if (from)
	{
		// (bounded: done once every area a way could start from is settled, or past a long walk - not the whole map's
		// nav each time on a big zm_ map; a start further than that is no start a zombie close by takes)
		std::set<CNavArea *> want;
		for (auto area : TheNavAreaList)
			if (LsZpDist2D(*area->GetCenter(), goal) <= 700.0f)
				want.insert(area);
		size_t settled = 0;
		const float cap = Q_max(6000.0f, 3.0f * float((*from->GetCenter() - goal).Length()) + 2000.0f);
		std::vector<std::pair<float, CNavArea *>> heap(1, std::make_pair(-0.0f, from));
		reach[from] = 0.0f;
		while (!heap.empty() && !want.empty())
		{
			std::pop_heap(heap.begin(), heap.end());
			float dx = -heap.back().first;
			CNavArea *x = heap.back().second;
			heap.pop_back();
			if (dx > reach[x] + 0.5f)
				continue;
			if (want.count(x) && ++settled >= want.size())
				break;
			if (dx > cap)
				break;
			auto visit = [&](CNavArea *y, float len) {
				float d = dx + len;
				auto it = reach.find(y);
				if (it != reach.end() && it->second <= d)
					return;
				reach[y] = d;
				heap.push_back(std::make_pair(-d, y));
				std::push_heap(heap.begin(), heap.end());
			};
			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
				for (int k = 0; k < x->GetAdjacentCount((NavDirType)dir); k++)
				{
					CNavArea *y = x->GetAdjacentArea((NavDirType)dir, k);
					if (!y)
						continue;
					// (a link up more than a crouch-jump isn't a way a body goes, whatever the nav says)
					Vector pa, pb;
					x->GetClosestPointOnArea(y->GetCenter(), &pa);
					y->GetClosestPointOnArea(&pa, &pb);
					if (pb.z - pa.z > JumpCrouchHeight + 4.0f)
						continue;
					visit(y, (*y->GetCenter() - *x->GetCenter()).Length());
				}
			for (int ld = 0; ld < 2; ld++)
			{
				const NavLadderList *ll = x->GetLadderList(ld ? LADDER_DOWN : LADDER_UP);
				for (NavLadderList::const_iterator it = ll->begin(); it != ll->end(); it++)
				{
					CNavArea *ends[5] = { (*it)->m_topForwardArea, (*it)->m_topLeftArea, (*it)->m_topRightArea, (*it)->m_topBehindArea, (*it)->m_bottomArea };
					for (CNavArea *y : ends)
						if (y)
							visit(y, (*it)->m_length + 40.0f);
				}
			}
		}
	}
	// (a fresh search: everything from the last one dropped, and when it was asked for kept - a new one a second at most)
	w = LsZpWay();
	w.goal = goal;
	w.at = gpGlobals->time;
	w.state = 1;
	for (CBaseEntity *pL = nullptr; (pL = UTIL_FindEntityByClassname(pL, "func_ladder")) != nullptr;)
		if (LsZpDist2D((pL->pev->absmin + pL->pev->absmax) * 0.5f, goal) < 2000.0f)
			w.ladders.push_back(std::make_pair(pL->pev->absmin, pL->pev->absmax));
	for (CBaseEntity *pT = nullptr; (pT = UTIL_FindEntityByClassname(pT, "trigger_teleport")) != nullptr;)
	{
		// (one that sends a player now: switched on, not a no-players one, its master (a button, a team) letting this
		// body through - one the map turns on later is no way yet)
		if (pT->pev->solid != SOLID_TRIGGER || (pT->pev->spawnflags & SF_TRIGGER_NOCLIENTS) || FStringNull(pT->pev->target)
			|| !UTIL_IsMasterTriggered(static_cast<CBaseToggle *>(pT)->m_sMaster, who))
			continue;
		CBaseEntity *pD = FStringNull(pT->pev->target) ? nullptr : UTIL_FindEntityByTargetname(nullptr, STRING(pT->pev->target));
		if (!pD)
			continue;
		TraceResult tr;
		Vector d = pD->pev->origin;
		UTIL_TraceHull(d + Vector(0, 0, 8), d - Vector(0, 0, 300), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || LsZpDist2D(tr.vecEndPos, goal) > 1400.0f || LsZpTeleDead(tr.vecEndPos))
			continue;
		w.teles.push_back({ pT->pev->absmin, pT->pev->absmax, tr.vecEndPos });
	}
	struct Seed { float d; Vector o; float walk; bool high; };
	std::vector<Seed> seeds;
	for (auto area : TheNavAreaList)
	{
		if (LsZpDist2D(*area->GetCenter(), goal) > 700.0f || (from && !reach.count(area)))
			continue;
		// (a second way: not from round the first one's foot)
		if (avoid && LsZpDist2D(*area->GetCenter(), *avoid) < 220.0f && Q_fabs(area->GetCenter()->z - avoid->z + HalfHumanHeight) < 80.0f)
			continue;
		float walk = from ? reach[area] : 0.0f;
		Vector cp;
		area->GetClosestPointOnArea(&goal, &cp);
		cp.z = area->GetZ(&cp);
		float d2 = LsZpDist2D(cp, goal);
		// (above him too: the way into a hole can be a drop in from a ledge over it)
		if (d2 > 600.0f || cp.z > goal.z + 300.0f || cp.z < goal.z - 450.0f || (d2 < 48.0f && Q_fabs(cp.z - goal.z) < 24.0f))
			continue;
		// (a little way into the area from its edge: an edge's point is often the wall's foot)
		Vector in = *area->GetCenter() - cp;
		in.z = 0.0f;
		if (in.IsLengthGreaterThan(1.0f))
			cp = cp + in.Normalize() * Q_min(16.0f, float(in.Length()));
		cp.z = area->GetZ(&cp);
		Vector o(cp.x, cp.y, cp.z + HalfHumanHeight + 1.0f);
		TraceResult tr;
		UTIL_TraceHull(o, o - Vector(0, 0, 24.0f), ignore_monsters, human_hull, nullptr, &tr);
		if (tr.fStartSolid)
		{
			Vector c(cp.x, cp.y, cp.z + 18.0f + 1.0f);
			UTIL_TraceHull(c, c - Vector(0, 0, 24.0f), ignore_monsters, head_hull, nullptr, &tr);
			if (tr.fStartSolid || tr.flFraction >= 1.0f)
				continue;
			o = Vector(cp.x, cp.y, tr.vecEndPos.z + HalfHumanHeight - 18.0f);
		}
		else if (tr.flFraction < 1.0f)
			o = tr.vecEndPos;
		// (from its own level, or a jump above: a seed up by him that the nav says it walks to is often a ladder or a
		// link the path follower misses - deko2's roof: 545 up, its foot never got to; the body's way climbs that itself)
		bool high = from && cp.z > from->GetCenter()->z + 64.0f;
		seeds.push_back({ d2 + Q_fabs(cp.z - goal.z), o, walk, high });
	}
	// (the high ones only when there's nothing lower to start from)
	if (std::any_of(seeds.begin(), seeds.end(), [](const Seed &x) { return !x.high; }))
		seeds.erase(std::remove_if(seeds.begin(), seeds.end(), [](const Seed &x) { return x.high; }), seeds.end());
	std::sort(seeds.begin(), seeds.end(), [](const Seed &a, const Seed &b) { return a.d < b.d; });
	for (size_t i = 0; i < seeds.size() && i < 64; i++)
	{
		if (!w.seen.insert(LsZpWayKey(seeds[i].o)).second)
			continue;
		// (a seed's cost is the walk there from where the asking zombie is - the rest of the pack is mostly about too)
		w.nodes.push_back({ seeds[i].o, -1, seeds[i].walk, 0, Vector(0, 0, 0) });
		w.open.push_back(std::make_pair(-(seeds[i].walk + LsZpWayGuessT(w, seeds[i].o)), int(w.nodes.size()) - 1));
		std::push_heap(w.open.begin(), w.open.end());
	}
	if (w.open.empty())
		w.state = 3;
}

static void LsZpWayDone(LsZpWay &w, int last)
{
	w.way.clear();
	w.low.clear();
	w.lad.clear();
	for (int i = last; i >= 0; i = w.nodes[i].parent)
	{
		w.way.push_back(w.nodes[i].o);
		w.low.push_back(w.nodes[i].low);
		w.lad.push_back(w.nodes[i].lad);
	}
	std::reverse(w.way.begin(), w.way.end());
	std::reverse(w.low.begin(), w.low.end());
	std::reverse(w.lad.begin(), w.lad.end());
	w.ladders.clear();
	w.state = 2;
	w.nodes.clear();
	w.open.clear();
	w.seen.clear();
	if (cv_bot_ls_trace.value > 0.0f)
	{
		const Vector &f = w.way.front();
		CONSOLE_ECHO("ls_mode zp: a way up to %.0f %.0f %.0f from %.0f %.0f %.0f, %d steps (%d searched)\n", w.goal.x, w.goal.y, w.goal.z,
			f.x, f.y, f.z - HalfHumanHeight, int(w.way.size()), w.expanded);
	}
}

// Some of the search, within this frame's budget (the A* over a player's body moves)
static void LsZpWayStep(LsZpWay &w)
{
	LS_PROF("LsZpWayStep");
	if (w.state != 1)
		return;
	if (s_zpWayFrameAt != gpGlobals->time)
	{
		s_zpWayFrameAt = gpGlobals->time;
		s_zpWayBudget = LS_ZP_WAY_PER_FRAME;
	}
	const float G = GenerationStepSize;
	static const float dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 }, dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	w.stepAt = gpGlobals->time;
	// (a body move costs a few traces: the budget counts them)
	auto tryMove = [&](const Vector &a, const Vector &b, Vector *o, bool *c) -> bool {
		s_zpWayBudget--;
		// (a zombie crouch-jumps as high as a person: onto a slab 60 up into the crawl space over a tunnel on ice_attack3)
		extern float g_lsBodyFloodJumpUp;
		float was = g_lsBodyFloodJumpUp;
		g_lsBodyFloodJumpUp = 61.0f;
		bool ok = LsBodyFloodMove(a, b, o, c);
		g_lsBodyFloodJumpUp = was;
		return ok;
	};
	while (s_zpWayBudget > 0 && !w.open.empty())
	{
		std::pop_heap(w.open.begin(), w.open.end());
		int ip = w.open.back().second;
		w.open.pop_back();
		LsZpWay::Node cur = w.nodes[ip];
		if (++w.expanded > LS_ZP_WAY_MAX)
			break;
		auto add = [&](const Vector &out, int kind, const Vector &lad = Vector(0, 0, 0)) -> bool {
			bool inReach = LsZpDist2D(out, w.goal) <= 1400.0f;
			for (size_t t = 0; t < w.teles.size() && !inReach; t++)
				inReach = LsZpDist2D(out, (w.teles[t].lo + w.teles[t].hi) * 0.5f) < 2400.0f;
			if (int(w.nodes.size()) >= LS_ZP_WAY_NODES || !inReach || !w.seen.insert(LsZpWayKey(out)).second)
				return false;
			float rise = out.z - cur.o.z;
			float g = cur.g + (kind == 3 ? 32.0f : (out - cur.o).Length()) + (rise > StepHeight && kind < 2 ? 24.0f : 0.0f) + (kind == 1 ? 12.0f : kind == 2 ? 40.0f : 0.0f);
			w.nodes.push_back({ out, ip, g, char(kind), lad });
			int n = int(w.nodes.size()) - 1;
			if (LsZpWayAt(out, w.goal))
			{
				LsZpWayDone(w, n);
				return true;
			}
			w.open.push_back(std::make_pair(-(g + LsZpWayGuessT(w, out)), n));
			std::push_heap(w.open.begin(), w.open.end());
			return false;
		};
		Vector out;
		bool cr;
		// (close: straight up beside him - his level is seldom on the search's grid)
		if (LsZpDist2D(cur.o, w.goal) < 80.0f)
		{
			Vector side = cur.o - w.goal;
			side.z = 0.0f;
			Vector to = w.goal + (side.IsLengthGreaterThan(1.0f) ? side.Normalize() * 34.0f : Vector(0, 0, 0));
			to.z = cur.o.z;
			if (LsZpDist2D(cur.o, to) <= 40.0f && tryMove(cur.o, to, &out, &cr) && LsZpWayAt(out, w.goal))
			{
				w.nodes.push_back({ out, ip, cur.g, char(cr ? 1 : 0), Vector(0, 0, 0) });
				LsZpWayDone(w, int(w.nodes.size()) - 1);
				return;
			}
		}
		for (int d = 0; d < 8; d++)
		{
			Vector to2(cur.o.x + dx[d] * G, cur.o.y + dy[d] * G, cur.o.z);
			if (tryMove(cur.o, to2, &out, &cr))
			{
				if (add(out, cr ? 1 : 0))
					return;
			}
			else if (d < 4)
			{
				// (a doorway or a gap narrower than the grid lines up with: slid sideways a little - its side traces
				// counted too)
				s_zpWayBudget--;
				Vector perp(dy[d], -dx[d], 0.0f);
				for (float off : { 8.0f, -8.0f, 12.0f, -12.0f })
				{
					Vector f2 = cur.o + perp * off, t2 = to2 + perp * off;
					TraceResult ts;
					UTIL_TraceHull(cur.o, f2, ignore_monsters, cur.low ? head_hull : human_hull, nullptr, &ts);
					if (ts.fStartSolid || ts.flFraction < 1.0f)
						continue;
					if (tryMove(f2, t2, &out, &cr))
					{
						if (add(out, cr ? 1 : 0))
							return;
						break;
					}
				}
			}
		}
		// (in a teleport's box: where it lands - the next step; the drive walks it in)
		for (auto &t : w.teles)
		{
			if (cur.o.x < t.lo.x - 16.0f || cur.o.x > t.hi.x + 16.0f || cur.o.y < t.lo.y - 16.0f || cur.o.y > t.hi.y + 16.0f
				|| cur.o.z + HalfHumanHeight < t.lo.z || cur.o.z - HalfHumanHeight > t.hi.z)
				continue;
			if (add(t.to, 3, (t.lo + t.hi) * 0.5f))
				return;
		}
		// (a ladder it's at: up it, off at the top on the first side a body stands at - the flood's way)
		for (auto &l : w.ladders)
		{
			const Vector &lo = l.first, &hi = l.second;
			float feet = cur.o.z - HalfHumanHeight;
			if (cur.o.x < lo.x - 40.0f || cur.o.x > hi.x + 40.0f || cur.o.y < lo.y - 40.0f || cur.o.y > hi.y + 40.0f || feet > hi.z - 40.0f || feet < lo.z - 24.0f)
				continue;
			s_zpWayBudget--;	// (its four top traces)
			Vector mid = (lo + hi) * 0.5f;
			for (int side = 0; side < 4; side++)
			{
				static const float sx[4] = { 1, -1, 0, 0 }, sy[4] = { 0, 0, 1, -1 };
				Vector top(mid.x + sx[side] * ((hi.x - lo.x) * 0.5f + 20.0f), mid.y + sy[side] * ((hi.y - lo.y) * 0.5f + 20.0f), hi.z + HalfHumanHeight + 4.0f);
				TraceResult tl;
				UTIL_TraceHull(top, top - Vector(0, 0, 120.0f), ignore_monsters, human_hull, nullptr, &tl);
				if (tl.fStartSolid || tl.flFraction >= 1.0f || tl.vecPlaneNormal.z < 0.7f)
					continue;
				if (add(tl.vecEndPos, 2, Vector(mid.x, mid.y, lo.z)))
					return;
			}
		}
	}
	if (w.open.empty() || w.expanded > LS_ZP_WAY_MAX || int(w.nodes.size()) >= LS_ZP_WAY_NODES)
	{
		w.state = 3;
		w.ladders.clear();
		w.nodes.clear();
		w.open.clear();
		w.seen.clear();
		if (cv_bot_ls_trace.value > 0.0f)
			CONSOLE_ECHO("ls_mode zp: no way up to %.0f %.0f %.0f (%d searched)\n", w.goal.x, w.goal.y, w.goal.z, w.expanded);
	}
}

// Each zombie bot on a way: which human's, how far up it, since when it last got on a step
struct LsZpClimber
{
	int h = 0; int i = 0; float stepAt = 0.0f; float jumpAt = -100.0f; float tuckUntil = 0.0f; float needAt = 0.0f; bool need = false; int needFor = 0;
	float forceUntil = 0.0f; int forceFor = 0;
	float drivenAt = -100.0f;		// its think kept it on the way then (the drive lets go a moment after)
	int toFootFor = 0; float toFootSince = -1.0f; float toFootAt = -100.0f;	// on its way to a way's foot: whose, since, which search
	float skipWay = -100.0f, skipUntil = 0.0f;	// a way whose foot it couldn't get to (which search), left till then
	int lookFor = 0; float lookUntil = 0.0f;	// looking for a way up to that human till then (a moment before it goes)
	float wayAt = -100.0f;			// the search the way it's on came from (a new one's steps aren't the old one's)
	float footFailWay = -100.0f; int footFails = 0;	// a way whose foot it didn't get to (which search), how many times
	float backUntil = 0.0f;			// stepping back from a step's face till then (a run-up, or off a lip it hangs on)
	float wedgeSince = -1.0f;		// in the air and not moving since then (hung on a step's lip)
};
static LsZpClimber s_zpClimber[MAX_CLIENTS + 1];

// Humans a zombie bot couldn't get to lately (each bot its own: another may have a way)
static float s_zpUnreachUntil[MAX_CLIENTS + 1][MAX_CLIENTS + 1];

// A way up to that human's feet: asked for (kept while he stays put; none to be had is asked again after a while)
static void LsZpWayAsk(int h, const Vector &feet, CNavArea *from, bool grounded, const Vector *avoid = nullptr, CBaseEntity *who = nullptr)
{
	if (h < 1 || h >= LS_ZP_WAYS)
		return;
	LsZpWay &w = s_zpWay[h];
	float now = gpGlobals->time;
	// (a human's way - his own or the second one - is his: someone new in his slot starts with none)
	int hi = h <= MAX_CLIENTS ? h : h >= LS_ZP_WAY_ALT0 ? h - LS_ZP_WAY_ALT0 : 0;
	CBasePlayer *pH = hi >= 1 && hi <= MAX_CLIENTS ? UTIL_PlayerByIndex(hi) : nullptr;
	int uid = pH ? GETPLAYERUSERID(pH->edict()) : 0;
	if (hi && w.state != 0 && w.uid != uid)
	{
		w = LsZpWay();
		for (int k = 1; k <= MAX_CLIENTS; k++)
			if (s_zpClimber[k].h == h)
				s_zpClimber[k].h = 0;
	}
	// (where he stands, not where he is mid-jump; moved a step or two on the same level, the way still does - a found
	// one ends beside him anyway, a search goes on for the new spot; a new search a second at most)
	bool same = w.state != 0 && LsZpDist2D(w.goal, feet) < 32.0f && Q_fabs(w.goal.z - feet.z) < 20.0f;
	bool near = w.state != 0 && LsZpDist2D(w.goal, feet) < 96.0f && Q_fabs(w.goal.z - feet.z) < 20.0f;
	if (grounded && !same && near && w.state == 1)
		w.goal = feet;
	// (given up on by three: looked for again a while after the third gave up - not found again at once and set off
	// up by the pack again, the human held off for good)
	bool restart = (!same && !near) || (!same && w.state == 3) || (w.state == 3 && now - w.at > 20.0f)
		|| (w.state == 2 && w.fails >= 3 && now - w.failedAt > 20.0f);
	// (one new search a frame: a start walks the nav round him and traces its seeds - the others wait a frame)
	if (grounded && restart && now - w.at > 1.0f && s_zpWayStartFrame != now)
	{
		s_zpWayStartFrame = now;
		LsZpWayStart(w, feet, from, avoid, who);
		w.uid = uid;
		// (whoever was on the old way is off it: its steps are another way's)
		for (int k = 1; k <= MAX_CLIENTS; k++)
			if (s_zpClimber[k].h == h)
				s_zpClimber[k].h = 0;
	}
	LsZpWayStep(w);
}

static Vector LsZpFeet(CBasePlayer *p)
{
	return p->pev->origin - Vector(0, 0, (p->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
}

// A way up for that human that a zombie can take now (found, and not given up on by three)
static const LsZpWay *LsZpWayFor(int h)
{
	if (h < 1 || h >= LS_ZP_WAYS)
		return nullptr;
	const LsZpWay &w = s_zpWay[h];
	return (w.state == 2 && w.fails < 3 && !w.way.empty()) ? &w : nullptr;
}

// Where each human last stood (on the ground or a ladder): mid-jump he's where he jumped from - a bunny hop on open
// floor isn't him up on the crate he camped last round, a hop on his crate is still him on it
static Vector s_zpStandFeet[MAX_CLIENTS + 1];
static float s_zpStandAt[MAX_CLIENTS + 1];
static int s_zpStandUid[MAX_CLIENTS + 1];
static float s_zpStandFrame = -1.0f;
static void LsZpStandUpkeep()
{
	float now = gpGlobals->time;
	if (s_zpStandFrame == now)
		return;
	s_zpStandFrame = now;
	for (int i = 1; i <= gpGlobals->maxClients && i <= MAX_CLIENTS; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || !((p->pev->flags & FL_ONGROUND) || p->IsOnLadder()))
			continue;
		s_zpStandFeet[i] = LsZpFeet(p);
		s_zpStandAt[i] = now;
		s_zpStandUid[i] = GETPLAYERUSERID(p->edict());
	}
}

// (his feet for a way up: where he stands, or stood a moment ago when he's in the air; *known: either of those)
static Vector LsZpStandFeet(CBasePlayer *p, bool *known)
{
	int i = p->entindex();
	*known = true;
	if ((p->pev->flags & FL_ONGROUND) || p->IsOnLadder())
		return LsZpFeet(p);
	if (i >= 1 && i <= MAX_CLIENTS && s_zpStandUid[i] == GETPLAYERUSERID(p->edict()) && gpGlobals->time - s_zpStandAt[i] < 3.0f
		&& gpGlobals->time >= s_zpStandAt[i])
		return s_zpStandFeet[i];
	*known = false;
	return LsZpFeet(p);
}

// (a way worked out for where he stands now - beside his spot on its level, not one for a crate he's left)
static bool LsZpWayFits(const LsZpWay *w, const Vector &feet)
{
	return w && LsZpDist2D(w->goal, feet) < 96.0f && feet.z - w->goal.z > -20.0f && feet.z - w->goal.z < 80.0f;
}

// A way up for him being looked for, or there for this zombie to take: not one whose foot it couldn't get to and has
// left a while, not one for where he no longer is (its give-up isn't held off by a way it isn't using)
static bool LsZpWayLiveFor(int me, int h, const Vector &feet)
{
	if (h < 1 || h > MAX_CLIENTS)
		return false;
	float now = gpGlobals->time;
	for (int k : { h, LS_ZP_WAY_ALT0 + h })
	{
		const LsZpWay &w = s_zpWay[k];
		if (w.state == 1 && now - w.stepAt < 2.0f)
			return true;
		const LsZpWay *f = LsZpWayFor(k);
		if (!LsZpWayFits(f, feet))
			continue;
		if (me >= 1 && me <= MAX_CLIENTS && s_zpClimber[me].skipWay == f->at && now < s_zpClimber[me].skipUntil)
			continue;
		return true;
	}
	return false;
}

// Does a zombie need a body's way up to him: he's off the nav, or the nav's way there goes a long way round (the nav
// has no link up the crate he jumped on) or nowhere
static bool LsZpNeedsClimb(CCSBot *me, const Vector &tf)
{
	Vector probe = tf + Vector(0, 0, 8.0f);
	CNavArea *tA = TheNavAreaGrid.GetNavArea(&probe, 60.0f);
	if (!tA || Q_fabs(tA->GetZ(&tf) - tf.z) > 24.0f)
		return true;
	CNavArea *mine = me->GetLastKnownArea();
	if (!mine || mine == tA)
		return false;
	// (on the nav and not up from here: the nav's way does - the costly check only for one up on something)
	if (tf.z - me->GetFeetZ() < 24.0f)
		return false;
	// (up on something close by: climbed with a body's own moves, as a person does - the path follower misses the
	// crouch-jumps the nav now has up onto crates and ledges: zm_tehina's reaches fell from 98% to 50% on its new nav)
	if (tf.z - me->GetFeetZ() > 40.0f && LsZpDist2D(tf, me->pev->origin) < 500.0f)
		return true;
	ShortestPathCost cost;
	float d = NavAreaTravelDistance(mine, tA, cost);
	float straight = (tf - Vector(me->pev->origin.x, me->pev->origin.y, me->GetFeetZ())).Length();
	return d < 0.0f || d > 2.5f * straight + 500.0f;
}


// The climb to the human it's after, when the nav can't take it there (true: it's on it - to the foot by the nav, then
// up step by step: the moves are LsZpClimbDrive's)
bool CCSBot::LsZpClimbTo(CBasePlayer *pT, bool fight)
{
	CCSBot *me = this;
	int mi = me->entindex(), h = pT ? pT->entindex() : 0;
	// (Zombie Escape's zombies have their own climbing on the escape's way - cs_bot_ls_ze.cpp - and its balance)
	if (mi < 1 || mi > MAX_CLIENTS || h < 1 || h > MAX_CLIENTS || !pT->IsAlive() || !LsZpClimbsOn())
		return false;
	LsZpClimber &c = s_zpClimber[mi];
	float now = gpGlobals->time;
	// (where he stands - mid-jump, where he jumped from)
	bool grounded;
	Vector tf = LsZpStandFeet(pT, &grounded);
	if (c.needFor != h || now >= c.needAt)
	{
		c.needFor = h;
		c.needAt = now + RANDOM_FLOAT(1.2f, 1.8f);
		// (the nav's way there didn't get it any closer: a body's way tried too)
		c.need = (c.forceFor == h && now < c.forceUntil) || LsZpNeedsClimb(me, tf);
	}
	if (!c.need)
	{
		c.h = 0;
		c.lookFor = 0;
		return false;
	}
	LsZpWayAsk(h, tf, me->GetLastKnownArea(), grounded, nullptr, me);
	// (a moment to see how to get up there, as a person stands and looks for a way - the newer ones longer; on its way
	// already, none)
	if (c.lookFor != h)
	{
		c.lookFor = h;
		c.lookUntil = now + RANDOM_FLOAT(0.3f, 1.0f) + 2.0f * (1.0f - LsSkill()) * RANDOM_FLOAT(0.3f, 1.0f);
	}
	if (now < c.lookUntil && c.h != h)
	{
		Vector look = pT->pev->origin;
		SetLookAt("Loner-Strike: zp looking for a way up", &look, PRIORITY_MEDIUM, 0.5f);
		LsWhy("zp: looking for a way up");
		return false;
	}
	// (a pack spreads over the ways up: with two of it on the first already, a second way from elsewhere if there is one)
	// (only a way for where he is now)
	const LsZpWay *mine = LsZpWayFits(LsZpWayFor(h), tf) ? LsZpWayFor(h) : nullptr;
	if (const LsZpWay *first = mine)
	{
		int on = 0;
		for (int i = 1; i <= MAX_CLIENTS; i++)
			if (i != mi && s_zpClimber[i].h == h && now - s_zpClimber[i].drivenAt < 1.0f)
				on++;
		int alt = LS_ZP_WAY_ALT0 + h;
		bool useAlt = c.h == alt || (c.h != h && on >= 2);
		if (useAlt)
		{
			Vector avoid = first->way.front();
			LsZpWayAsk(alt, tf, me->GetLastKnownArea(), grounded, &avoid, me);
			if (LsZpWayFits(LsZpWayFor(alt), tf) && LsZpClimbWay(alt, STRING(pT->pev->netname), pT->pev->origin, fight))
				return true;
		}
	}
	if (!mine)
	{
		static float s_noneNoteAt[MAX_CLIENTS + 1];
		if (cv_bot_ls_trace.value > 0.0f && s_zpWay[h].state == 3 && now - s_noneNoteAt[mi] > 5.0f)
		{
			s_noneNoteAt[mi] = now;
			char note[128];
			Q_snprintf(note, sizeof(note), "zp: no way a body climbs to %s (%.0f %.0f %.0f, %d searched, %d failed)", STRING(pT->pev->netname), tf.x, tf.y, tf.z,
				s_zpWay[h].expanded, s_zpWay[h].fails);
			me->LsTraceNote(note);
		}
		c.h = 0;
		return false;
	}
	return LsZpClimbWay(h, STRING(pT->pev->netname), pT->pev->origin, fight);
}

// Up a way that's there (a zombie's to its human, a human's onto its raised holdout): to its foot by the nav, then step by
// step - the moves are LsZpClimbDrive's (true: on it)
bool CCSBot::LsZpClimbWay(int h, const char *who, const Vector &lookAt, bool fight)
{
	CCSBot *me = this;
	int mi = me->entindex();
	if (mi < 1 || mi > MAX_CLIENTS)
		return false;
	LsZpClimber &c = s_zpClimber[mi];
	float now = gpGlobals->time;
	const LsZpWay *w = LsZpWayFor(h);
	if (w && c.skipWay == w->at && now < c.skipUntil)
	{
		c.h = 0;
		return false;
	}
	if (!w)
	{
		c.h = 0;
		return false;
	}
	// (on an older way for him: a new search's steps aren't the old one's - on again from where it stands)
	if (c.h == h && c.wayAt != w->at)
		c.h = 0;
	// (its feet as the game has them - the drive crouches it, the bot's own crouch flag doesn't know)
	float feet = me->pev->origin.z - ((me->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	// (on it already: the drive climbs; given up on when a step isn't got onto in a few seconds)
	if (c.h == h)
	{
		if (c.i >= int(w->way.size()))
		{
			c.h = 0;
			return false;
		}
		// (another of its side on the step it's going for: its turn next - waiting isn't being stuck)
		bool queued = false;
		LsZpForSide(LsZpSide(mi), [&](CBasePlayer *pZ) {
			if (pZ != me && (pZ->pev->origin - w->way[c.i]).IsLengthLessThan(48.0f))
				queued = true;
		});
		if (queued)
			c.stepAt = Q_max(c.stepAt, now - 1.0f);
		// (in a teleport's box and not sent anywhere - the map has it off now, or it isn't for players: the way's dropped
		// and that teleport left out of the searches a while, not queued into again)
		if (w->low[c.i] == 3 && !queued && now - c.stepAt > 1.2f && me->pev->velocity.Make2D().IsLengthLessThan(40.0f)
			&& LsZpDist2D(w->lad[c.i], me->pev->origin) < 128.0f)
		{
			LsZpTeleDeadAdd(w->way[c.i]);
			if (cv_bot_ls_trace.value > 0.0f)
			{
				char note[160];
				Q_snprintf(note, sizeof(note), "zp: the teleport on the way up to %s sends nobody (lands %.0f %.0f %.0f) - left out", who,
					w->way[c.i].x, w->way[c.i].y, w->way[c.i].z - HalfHumanHeight);
				me->LsTraceNote(note);
			}
			s_zpWay[h] = LsZpWay();
			for (int k = 1; k <= MAX_CLIENTS; k++)
				if (s_zpClimber[k].h == h)
					s_zpClimber[k].h = 0;
			return false;
		}
		// (a few seconds a step - a jump or two missed is retried)
		if (now - c.stepAt > (c.i < int(w->way.size()) && w->way[c.i].z - me->pev->origin.z > StepHeight ? 5.0f : 3.0f))
		{
			if (++s_zpWay[h].fails == 3)
				s_zpWay[h].failedAt = now;
			c.h = 0;
			// (a human holds where it is a while rather than keep at a climb it missed: the holdout's floor is half a holdout)
			if (LsZpSide(mi) == LS_ZP_HUMAN)
			{
				c.skipWay = w->at;
				c.skipUntil = now + 30.0f;
			}
			if (cv_bot_ls_trace.value > 0.0f)
			{
				char note[128];
				Q_snprintf(note, sizeof(note), "zp: stuck climbing to %s at step %d of %d", who, c.i, int(w->way.size()));
				me->LsTraceNote(note);
			}
			return false;
		}
		// (in a fight no path of its own; out of one, its move order's path is left - the drive's moves come after it)
		if (fight)
		{
			me->DestroyPath();
			me->ClearMovement();
		}
		Vector look = lookAt;
		me->SetLookAt("Loner-Strike: zp climbing to them", &look, PRIORITY_HIGH, 0.5f);
		me->LsWhy("zp: climbing up to them");
		c.drivenAt = now;
		return true;
	}
	// (at it: on from the furthest step it's standing on, or from its foot when it's close)
	int from = -1;
	for (int i = int(w->way.size()) - 1; i >= 0 && from < 0; i--)
	{
		const Vector &p = w->way[i];
		if (LsZpDist2D(p, me->pev->origin) < 30.0f && Q_fabs(p.z - HalfHumanHeight - feet) < 20.0f)
			from = i + 1;
	}
	float footD = LsZpDist2D(w->way.front(), me->pev->origin), footZ = w->way.front().z - HalfHumanHeight - feet;
	if (from < 0 && footD < 48.0f && Q_fabs(footZ) < 30.0f)
		from = 0;
	// (under it, a jump below: the nav's link up there is one the path follower misses - the drive jumps it, its first step)
	else if (from < 0 && footD < 110.0f && footZ >= 30.0f && footZ <= 61.0f)
		from = 0;
	else if (from < 0 && footD < 160.0f && Q_fabs(footZ) < 30.0f)
	{
		// (nothing in the way to its foot: a body walked there - a step up the way on - or the move order got it this close
		// and stopped)
		TraceResult tr;
		Vector a(me->pev->origin.x, me->pev->origin.y, feet + HalfHumanHeight + StepHeight), b(w->way.front().x, w->way.front().y, a.z);
		UTIL_TraceHull(a, b, ignore_monsters, human_hull, me->edict(), &tr);
		if ((!tr.fStartSolid && tr.flFraction >= 1.0f) || (footD < 110.0f && !me->IsMovingTo()))
			from = 0;
	}
	if (from >= 0)
	{
		c.h = h;
		c.wayAt = w->at;
		c.i = from;
		c.stepAt = now;
		c.drivenAt = now;
		c.toFootFor = 0;
		if (cv_bot_ls_trace.value > 0.0f)
		{
			char note[400];
			int n = Q_snprintf(note, sizeof(note), "zp: climbing to %s from step %d of %d:", who, from, int(w->way.size()));
			for (int i = 0; i < int(w->way.size()) && i < 12 && n < int(sizeof(note)) - 32; i++)
				n += Q_snprintf(note + n, sizeof(note) - n, " %.0f/%.0f/%.0f%s", w->way[i].x, w->way[i].y, w->way[i].z - HalfHumanHeight,
					w->low[i] == 1 ? "c" : w->low[i] == 2 ? "L" : w->low[i] == 3 ? "T" : "");
			me->LsTraceNote(note);
		}
		if (fight)
		{
			me->DestroyPath();
			me->ClearMovement();
		}
		me->LsWhy("zp: climbing up to them");
		return true;
	}
	// (to its foot by the nav - in a fight its own path, not a move order: that would leave the fight; a foot it doesn't
	// get to in 15 s counts against the way, as a step it can't get onto does)
	Vector foot = w->way.front() - Vector(0, 0, HalfHumanHeight);
	c.h = 0;
	if (c.toFootFor != h || c.toFootAt != w->at)
	{
		c.toFootFor = h;
		c.toFootAt = w->at;
		c.toFootSince = now;
	}
	else if (now - c.toFootSince > 15.0f)
	{
		// (its own trouble getting there, not the way's: another of the pack may well get to it)
		c.skipWay = w->at;
		c.skipUntil = now + 10.0f;
		c.toFootSince = now;
		if (c.footFailWay != w->at)
		{
			c.footFailWay = w->at;
			c.footFails = 0;
		}
		// (the second time on the same way: it gives that human up a while and goes for another, as a person stops
		// walking at a wall - not 15 s at the foot, 10 s under him, round and round)
		int hi = h <= MAX_CLIENTS ? h : h >= LS_ZP_WAY_ALT0 ? h - LS_ZP_WAY_ALT0 : 0;
		bool giveUp = ++c.footFails >= 2 && hi >= 1 && hi <= MAX_CLIENTS && LsZpSide(mi) == LS_ZP_ZOMBIE;
		if (giveUp)
		{
			s_zpUnreachUntil[mi][hi] = now + 25.0f;
			CBasePlayer *pH = UTIL_PlayerByIndex(hi);
			if (IsAttacking() && pH && GetEnemy() == pH)
				StopAttacking();
			m_lsZpThinkAt = now;
		}
		if (cv_bot_ls_trace.value > 0.0f)
		{
			char note[224];
			Q_snprintf(note, sizeof(note), "zp: can't get to the foot of the way up to %s (%.0f off %.0f up - foot %.0f %.0f %.0f)%s", who, footD, footZ,
				w->way.front().x, w->way.front().y, w->way.front().z - HalfHumanHeight, giveUp ? " - gives them up a while" : "");
			me->LsTraceNote(note);
		}
		return false;
	}
	if (fight)
	{
		if (now >= m_lsZpRepathAt || !HasPath() || (GetPathEndpoint() - foot).IsLengthGreaterThan(40.0f))
		{
			ComputePath(TheNavAreaGrid.GetNearestNavArea(&foot), &foot, FASTEST_ROUTE);
			m_lsZpRepathAt = now + 0.5f;
		}
		if (UpdatePathMovement(NO_SPEED_CHANGE) != PROGRESSING)
		{
			DestroyPath();
			MoveTowardsPosition(&foot);
		}
	}
	else
		me->LsModeMove(foot, true);
	me->ForceRun(1.0f);
	me->LsWhy("zp: to the way up to them");
	return true;
}

// The moves up the way (game_shared/bot/bot.cpp, after the path's): at each step, run at it; a jump where it's higher
// than a stair, tucked in the air (the crouch-jump), crouched where the way is
void LsZpClimbDrive(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	int mi = bot->entindex();
	if (!s_zpOn || mi < 1 || mi > MAX_CLIENTS || !bot->IsAlive())
		return;
	LsZpClimber &c = s_zpClimber[mi];
	if (c.h < 1 || c.i < 0)
		return;
	const LsZpWay *w = LsZpWayFor(c.h);
	float now = gpGlobals->time;
	// (a new search for him since it got on: the steps are another way's - its think puts it on again)
	if (w && c.wayAt != w->at)
	{
		c.h = 0;
		return;
	}
	// (left off: its human gone, no longer a zombie itself, not on a step for a while - its think didn't keep it on)
	// (a zombie's way: to a live human; a holdout's: a human's own)
	bool toHuman = c.h <= MAX_CLIENTS || c.h >= LS_ZP_WAY_ALT0;
	int hIdx = c.h >= LS_ZP_WAY_ALT0 ? c.h - LS_ZP_WAY_ALT0 : c.h;
	CBasePlayer *pT = toHuman ? UTIL_PlayerByIndex(hIdx) : nullptr;
	if (!w || c.i >= int(w->way.size()) || (toHuman && (!pT || !pT->IsAlive() || LsZpSide(hIdx) != LS_ZP_HUMAN || LsZpSide(mi) != LS_ZP_ZOMBIE))
		|| (!toHuman && LsZpSide(mi) != LS_ZP_HUMAN) || now - c.stepAt > 5.5f || now - c.drivenAt > 0.35f)
	{
		c.h = 0;
		return;
	}
	bool ground = (bot->pev->flags & FL_ONGROUND) != 0;
	float feet = bot->pev->origin.z - ((bot->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	// (on this step: the next; past the last, done - the knife's run takes it from there)
	while (c.i < int(w->way.size()))
	{
		const Vector &p = w->way[c.i];
		bool last = c.i == int(w->way.size()) - 1;
		bool level = Q_fabs(p.z - HalfHumanHeight - feet) < 20.0f && (ground || bot->pev->movetype == MOVETYPE_FLY);
		// (on it, or past it on its level - nearer the next than it is: crowded by the pack, it needn't stand on it)
		bool past = !last && level && LsZpDist2D(bot->pev->origin, w->way[c.i + 1]) < LsZpDist2D(p, w->way[c.i + 1])
			&& w->low[c.i + 1] < 2;
		if ((LsZpDist2D(p, bot->pev->origin) < (last ? 24.0f : c.i == 0 ? 30.0f : 18.0f) && level) || past)
		{
			c.i++;
			c.stepAt = now;
		}
		else
			break;
	}
	if (c.i >= int(w->way.size()))
	{
		c.h = 0;
		return;
	}
	const Vector &p = w->way[c.i];
	float rise = (p.z - HalfHumanHeight) - feet;
	// (up a ladder: to its middle at the foot, then on it pushing toward the top's side - the game climbs a body
	// pushing into a ladder - and off at the top)
	bool onLadder = bot->pev->movetype == MOVETYPE_FLY;
	if (onLadder && bot->pev->velocity.z > 40.0f)
		c.stepAt = now;	// (getting up it)
	Vector aim = p;
	// (through a teleport: on into its box, no jump - the game moves it)
	if (w->low[c.i] == 3)
	{
		rise = 0.0f;
		aim = w->lad[c.i];
	}
	if (w->low[c.i] == 2)
	{
		if (!onLadder && rise > 40.0f)
		{
			aim = w->lad[c.i];
			if ((aim - bot->pev->origin).Make2D().IsLengthLessThan(6.0f))
				aim = p;
		}
		rise = 0.0f;	// (no jump: the ladder takes it up)
	}
	Vector2D to = (aim - bot->pev->origin).Make2D();
	float d = to.Length();
	Vector2D wish = d > 1.0f ? to * (1.0f / d) : Vector2D(0, 0);
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP | IN_DUCK);
	// (hung on a step's lip - in the air, not falling, not moving: zm_deko2's holdout at -2111 1516 had humans "climbing" there
	// 30 s and more, pressed into the face): back off it, as a player does, and come at it again
	Vector2D vel2 = bot->pev->velocity.Make2D();
	if (!ground && !onLadder && Q_fabs(bot->pev->velocity.z) < 8.0f && vel2.Length() < 30.0f)
	{
		if (c.wedgeSince < 0.0f)
			c.wedgeSince = now;
		else if (now - c.wedgeSince > 0.25f)
		{
			c.backUntil = now + 0.35f;
			c.wedgeSince = -1.0f;
		}
	}
	else
		c.wedgeSince = -1.0f;
	// (a step higher than a jump's 45 - a crouch-jump's, up to its 63: the duck in the air lifts the feet 18 - is made with a run
	// at it, the jump when the face is as far off as the run carries it while the feet climb past the lip; from a standstill
	// at the face the body only creeps over in the air and comes down on the lip's edge or short. Too close and slow: back up
	// for the run first)
	float faceD = 999.0f, tClear = -1.0f;
	bool high = rise > 43.0f && w->low[c.i] != 2 && w->low[c.i] != 3 && d > 1.0f;
	if (high)
	{
		float need = rise + 2.0f - 18.0f, disc = 268.3f * 268.3f - 4.0f * 400.0f * need;
		if (disc >= 0.0f)
			tClear = (268.3f - sqrtf(disc)) / 800.0f;
		TraceResult tf;
		Vector a(bot->pev->origin.x, bot->pev->origin.y, feet + HalfHumanHeight + StepHeight);
		UTIL_TraceHull(a, a + Vector(wish.x, wish.y, 0.0f) * 96.0f, ignore_monsters, human_hull, bot->edict(), &tf);
		faceD = tf.fStartSolid ? 0.0f : tf.flFraction < 1.0f ? tf.flFraction * 96.0f : 999.0f;
		if (ground && now >= c.backUntil && faceD < 12.0f && DotProduct(vel2, wish) < 80.0f && now - c.jumpAt > 0.5f)
			c.backUntil = now + 0.3f;
	}
	bool backing = now < c.backUntil;
	if (backing)
		wish = wish * -1.0f;
	// (the jump: at the face of what it climbs, or close under the step - not from a way back, where it comes down short
	// on a narrow beam or under a shelf)
	bool atFace = false;
	if (rise > StepHeight + 2.0f && ground && d < 64.0f && d > 1.0f)
	{
		TraceResult tr;
		Vector a(bot->pev->origin.x, bot->pev->origin.y, feet + HalfHumanHeight + StepHeight);
		Vector b = a + Vector(wish.x, wish.y, 0.0f) * 20.0f;
		UTIL_TraceHull(a, b, ignore_monsters, human_hull, bot->edict(), &tr);
		atFace = tr.fStartSolid || tr.flFraction < 1.0f;
	}
	// (from standing: a crouched body's jump is a tuck short - a 60-unit ledge on deko2 wasn't got onto from a crouch)
	bool standing = !(bot->pev->flags & FL_DUCKING) || rise <= 40.0f;
	// (the high step's jump: running at it, when the face is about where the run gets to as the feet clear the lip)
	bool timed = high && tClear > 0.0f ? DotProduct(vel2, wish) >= 100.0f && faceD <= DotProduct(vel2, wish) * tClear + 4.0f
		: (d < 30.0f || atFace);
	if (rise > StepHeight + 2.0f && ground && standing && !backing && timed && now - c.jumpAt > 0.5f)
	{
		*buttons |= IN_JUMP;
		c.jumpAt = now;
		c.tuckUntil = now + 0.7f;
	}
	else if (!ground && now < c.tuckUntil)
		*buttons |= IN_DUCK;
	if (w->low[c.i] == 1 || (c.i > 0 && w->low[c.i - 1] == 1 && ground && rise <= StepHeight))
		*buttons |= IN_DUCK;
	float yaw = bot->pev->v_angle.y * float(M_PI / 180.0);
	float cy = cosf(yaw), sy = sinf(yaw);
	float sp = 250.0f;
	float wx = wish.x * sp, wy = wish.y * sp;
	*forward = wx * cy + wy * sy;
	*strafe = wx * sy - wy * cy;
	if (*forward > 1.0f)
		*buttons |= IN_FORWARD;
	else if (*forward < -1.0f)
		*buttons |= IN_BACK;
	if (*strafe > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (*strafe < -1.0f)
		*buttons |= IN_MOVELEFT;
}

// On a body's way up (the stuck checks leave it be: it's off the nav on purpose)
bool LsZpClimbing(CBasePlayer *bot)
{
	int mi = bot->entindex();
	return s_zpOn && mi >= 1 && mi <= MAX_CLIENTS && s_zpClimber[mi].h > 0 && gpGlobals->time - s_zpClimber[mi].drivenAt < 0.35f;
}

// (ls_mode zp status: the climb searches - how many there are, the most spots any holds, ways found and given up)
static void LsZpWaysStatus()
{
	int searching = 0, found = 0, none = 0;
	size_t nodes = 0, open = 0, seen = 0, way = 0;
	for (int i = 0; i < LS_ZP_WAYS; i++)
	{
		const LsZpWay &w = s_zpWay[i];
		searching += w.state == 1;
		found += w.state == 2;
		none += w.state == 3;
		nodes = Q_max(nodes, w.nodes.size());
		open = Q_max(open, w.open.size());
		seen = Q_max(seen, w.seen.size());
		way = Q_max(way, w.way.size());
	}
	CONSOLE_ECHO("ls_mode zp ways: %d searching, %d found, %d none; most held: %d spots, %d open, %d seen, %d steps (cap %d)\n", searching, found, none,
		int(nodes), int(open), int(seen), int(way), LS_ZP_WAY_NODES);
}

// (a new map, ls_mode reset: no way or climb left from the last)
static void LsZpWaysReset()
{
	for (int i = 0; i < LS_ZP_WAYS; i++)
		s_zpWay[i] = LsZpWay();
	for (int i = 0; i <= MAX_CLIENTS; i++)
	{
		s_zpClimber[i] = LsZpClimber();
		s_zpStandAt[i] = -100.0f;
		s_zpStandUid[i] = 0;
		for (int k = 0; k <= MAX_CLIENTS; k++)
			s_zpUnreachUntil[i][k] = 0.0f;
	}
	for (LsZpDeadTele &d : s_zpDeadTele)
		d.until = 0.0f;
	s_zpWayStartFrame = -1.0f;
	s_zpStandFrame = -1.0f;
}


static bool ZpUnreach(int me, int h)
{
	float now = gpGlobals->time;
	return me >= 1 && me <= MAX_CLIENTS && h >= 1 && h <= MAX_CLIENTS && now < s_zpUnreachUntil[me][h] && now >= s_zpUnreachUntil[me][h] - 30.0f;
}

void CCSBot::LsZpZombieTick()
{
	LsZpLeapWatch();
	if (LsZeOn())
	{
		void LsZeZombieStuck(CCSBot *me);	// (cs_bot_ls_ze.cpp)
		LsZeZombieStuck(this);
	}
	float now = gpGlobals->time;
	int me = entindex();
	// a human it can't get to - up on something, in a hole the map's nav doesn't reach, over water: as a player gives up
	// walking into a wall, given up on for a while - another one gone for, or, with none to go for, waited for where it
	// would come out (a 1.1 player hid in a hole zombie bots never reached and pressed into the wall under it for good)
	static float s_closest[MAX_CLIENTS + 1], s_closestAt[MAX_CLIENTS + 1];
	static int s_closestOf[MAX_CLIENTS + 1];
	int chasing = IsAttacking() && GetEnemy() ? GetEnemy()->entindex() : m_lsZpTarget;
	if (me >= 1 && me <= MAX_CLIENTS && chasing > 0 && chasing <= MAX_CLIENTS)
	{
		CBasePlayer *pT = UTIL_PlayerByIndex(chasing);
		if (pT && pT->IsAlive() && LsZpSide(chasing) == LS_ZP_HUMAN)
		{
			float d3 = (pT->pev->origin - pev->origin).Length();
			if (s_closestOf[me] != chasing || now < s_closestAt[me] || d3 < s_closest[me] - 40.0f)
			{
				s_closestOf[me] = chasing;
				s_closest[me] = d3;
				s_closestAt[me] = now;
			}
			// (close by, 10 s without getting any closer, not within a knife's reach: it can't)
			// (and up out of reach, or where no nav goes - not one it's only being knocked back from, as Zombie Escape's
			// holdouts do)
			Vector tp = pT->pev->origin;
			CNavArea *tA = TheNavAreaGrid.GetNavArea(&tp, 120.0f);
			bool offMesh = !tA || Q_fabs(tA->GetZ(&tp) - (tp.z - HalfHumanHeight)) > 40.0f;
			bool above = tp.z - pev->origin.z > 64.0f;
			// (not while there's a way up a body takes, or one being looked for: it's climbing - a way it can't use itself
			// (its foot left, given up on) doesn't hold it, as a person goes for someone else)
			bool standKnown;
			Vector standFeet = LsZpStandFeet(pT, &standKnown);
			bool stalled = d3 < 600.0f && d3 > 96.0f && now - s_closestAt[me] > 10.0f && (offMesh || above) && !LsZpWayLiveFor(me, chasing, standFeet);
			// (the nav's way not getting it closer: a body's way looked for first)
			LsZpClimber &cl = s_zpClimber[me];
			if (stalled && LsZpClimbsOn() && (cl.forceFor != chasing || now > cl.forceUntil + 30.0f))
			{
				cl.forceFor = chasing;
				cl.forceUntil = now + 20.0f;
				cl.needAt = 0.0f;
				s_closestAt[me] = now;
				stalled = false;
			}
			// (pressed in one spot 8 s after them with no way there from where it stands: a one-way teleport's landing - ze_dustwood_lb's
			// first teleport put zombies down past a wall from the humans it was after; the way it computed ended at that wall, x 336,
			// and it stood there, the attack never over, 170 s at a time. A player knows the way back is gone: someone else, or the way on)
			static Vector s_stillAt[MAX_CLIENTS + 1];
			static float s_stillSince[MAX_CLIENTS + 1];
			static int s_stillOf[MAX_CLIENTS + 1];
			if (s_stillOf[me] != chasing || now < s_stillSince[me] || (pev->origin - s_stillAt[me]).Make2D().IsLengthGreaterThan(48.0f))
			{
				s_stillOf[me] = chasing;
				s_stillAt[me] = pev->origin;
				s_stillSince[me] = now;
			}
			else if (!stalled && now - s_stillSince[me] > 8.0f && d3 > 120.0f && (pev->flags & FL_ONGROUND) && !IsOnLadder())
			{
				s_stillSince[me] = now;
				CNavArea *from = m_lastKnownArea, *to = TheNavAreaGrid.GetNearestNavArea(&tp);
				ShortestPathCost cost;
				// (out of sight, the chase runs for where they were last seen: on the far side of a one-way teleport that's
				// a place with no way back - the trail's gone; it thinks again from where they are now, as a player who
				// comes out of a teleporter looks for them ahead, not behind the wall)
				Vector last = GetLastKnownEnemyPosition();
				CNavArea *lastA = (IsAttacking() && GetEnemy() == pT && !IsEnemyVisible()) ? TheNavAreaGrid.GetNearestNavArea(&last) : nullptr;
				if (from && to && from != to && !NavAreaBuildPath(from, to, &tp, cost))
				{
					stalled = true;
					DestroyPath();
					if (cv_bot_ls_trace.value > 0.0f)
						LsTraceNote("zp: no way to them from here");
				}
				else if (from && lastA && from != lastA && !NavAreaBuildPath(from, lastA, &last, cost))
				{
					StopAttacking();
					DestroyPath();
					m_lsZpThinkAt = now;
					s_closestAt[me] = now;
					if (cv_bot_ls_trace.value > 0.0f)
						LsTraceNote("zp: no way back to where they were seen - thinks again");
				}
			}
			if (stalled)
			{
				s_zpUnreachUntil[me][chasing] = now + 25.0f;
				if (IsAttacking() && GetEnemy() == pT)
					StopAttacking();
				s_closestAt[me] = now;
				m_lsZpThinkAt = now;
				if (cv_bot_ls_trace.value > 0.0f)
				{
					char note[96];
					Q_snprintf(note, sizeof(note), "zp: can't get to %s (%.0f away, %.0f up)", STRING(pT->pev->netname), d3, pT->pev->origin.z - pev->origin.z);
					LsTraceNote(note);
				}
			}
		}
	}

	if (IsAttacking())
	{
		CBasePlayer *pEnemy = GetEnemy();
		if (pEnemy)
			LsZpCorridorCheck(pEnemy);
		return;
	}
	// going round the side of a corridor's shooter: there, then in again
	if (now < m_lsZpFlankUntil)
	{
		if (LsZpDist2D(pev->origin, m_lsZpFlankTo) < 120.0f)
			m_lsZpFlankUntil = 0.0f;
		else
		{
			LsModeMove(m_lsZpFlankTo, true);
			ForceRun(1.0f);
			return;
		}
	}
	if (IsOnLadder() || !LsFree())
		return;

	// (up to the one it's after where the nav doesn't go, by the body's way - once it knows where they are: in sight,
	// or close by and heard)
	if (m_lsZpTarget > 0 && m_lsZpTarget <= MAX_CLIENTS && !ZpUnreach(me, m_lsZpTarget))
	{
		CBasePlayer *pT = UTIL_PlayerByIndex(m_lsZpTarget);
		if (pT && pT->IsAlive() && LsZpSide(m_lsZpTarget) == LS_ZP_HUMAN && ((pT->pev->origin - pev->origin).IsLengthLessThan(700.0f) || IsVisible(pT))
			&& LsZpClimbTo(pT, false))
		{
			m_lsZpGoOn = false;
			return;
		}
	}

	// whom to go for, now and then: the near, the lone, the reloading, the hurt - not the one the
	// whole pack is on already, and not a survivor unless it's a nemesis
	if (now >= m_lsZpThinkAt)
	{
		m_lsZpThinkAt = now + RANDOM_FLOAT(1.2f, 2.2f);
		bool boss = LsZpBoss(me);
		int shared = 0;
		Vector sharedAt;
		int best = 0;
		float bestScore = 0.0f;
		LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
			int h = pHuman->entindex();
			Vector at = pHuman->pev->origin;
			float d = (at - pev->origin).Length() + 1.5f * Q_fabs(at.z - pev->origin.z);
			float score = d;
			bool alone = true;
			LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pOther) {
				if (pOther != pHuman && (pOther->pev->origin - at).IsLengthLessThan(450.0f))
					alone = false;
			});
			if (alone)
				score -= 450.0f;
			// (a reload is heard, close enough)
			if (d < 1200.0f && pHuman->IsReloading())
				score -= 250.0f;
			if (pHuman->pev->health < 50.0f)
				score -= 150.0f;
			if (LsZpHero(h) && !boss)
				score += 700.0f;
			int pack = 0;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *pZombie = UTIL_PlayerByIndex(i);
				if (pZombie && pZombie != this && pZombie->IsBot() && pZombie->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE
					&& static_cast<CCSBot *>(pZombie)->m_lsZpTarget == h)
					pack++;
			}
			if (pack >= 3)
				score += 250.0f * (pack - 2);
			// (one a packmate close by is fighting - it can see the fight, hear the shooting: that
			// one, where it is, as players pile onto the human their mate found)
			bool fought = false;
			for (int i = 1; i <= gpGlobals->maxClients && !fought; i++)
			{
				CBasePlayer *pZombie = UTIL_PlayerByIndex(i);
				if (pZombie && pZombie != this && pZombie->IsBot() && pZombie->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE
					&& (pZombie->pev->origin - pev->origin).IsLengthLessThan(900.0f)
					&& static_cast<CCSBot *>(pZombie)->IsAttacking() && static_cast<CCSBot *>(pZombie)->GetEnemy() == pHuman)
					fought = true;
			}
			if (fought)
			{
				score -= 350.0f;
				if (h == m_lsZpTarget || !m_lsZpTarget)
					sharedAt = pHuman->pev->origin, shared = h;
			}
			if (h == m_lsZpTarget)
				score -= 300.0f;
			// (one it couldn't get to lately: last of all)
			if (ZpUnreach(me, h))
				score += 100000.0f;
			if (!best || score < bestScore)
			{
				best = h;
				bestScore = score;
			}
		});
		if (best != m_lsZpTarget)
			m_lsZpBeliefAt = -100.0f;
		m_lsZpTarget = best;
		// (only ones it can't get to: waited for, off to the side of where it'd come out - out of their sight line,
		// not pressed into the wall under them)
		if (best && ZpUnreach(me, best) && !boss)
		{
			CBasePlayer *pU = UTIL_PlayerByIndex(best);
			Vector out = LsZpOnMesh(pU->pev->origin);
			Vector away = pev->origin - out;
			away.z = 0.0f;
			Vector wait = LsZpOnMesh(out + (away.IsLengthGreaterThan(1.0f) ? away.Normalize() : Vector(1, 0, 0)) * 260.0f);
			m_lsZpGoOn = false;
			if (LsZpDist2D(wait, pev->origin) > 80.0f)
				LsModeMove(wait, false);
			else
			{
				DestroyPath();
				ClearMovement();
			}
			Vector look = pU->pev->origin;
			SetLookAt("Loner-Strike: zp waiting for them to come out", &look, PRIORITY_LOW, 1.0f);
			LsWhy("zp: waiting where they'd come out");
			return;
		}
		// where it thinks they are: right when it sees them, else roughly (the less skilled, the
		// rougher), and only every few seconds
		CBasePlayer *pTarget = best ? UTIL_PlayerByIndex(best) : nullptr;
		if (pTarget)
		{
			float refresh = 2.0f + 2.0f * (1.0f - LsSkill());
			if (IsVisible(pTarget) || shared == best)
			{
				m_lsZpBelief = shared == best && !IsVisible(pTarget) ? LsZpOnMesh(sharedAt) : pTarget->pev->origin;
				m_lsZpBeliefAt = now;
			}
			else if (now - m_lsZpBeliefAt > refresh)
			{
				float off = (100.0f + 250.0f * (1.0f - LsSkill())) * ((pTarget->pev->origin - pev->origin).IsLengthGreaterThan(1500.0f) ? 1.5f : 1.0f);
				Vector rough = pTarget->pev->origin + LsZpTurn(Vector(1, 0, 0), RANDOM_FLOAT(0.0f, 360.0f)) * RANDOM_FLOAT(0.0f, off);
				m_lsZpBelief = LsZpOnMesh(rough);
				m_lsZpBeliefAt = now;
			}
		}
		if (!pTarget)
		{
			m_lsZpGoOn = false;
			return;
		}

		// its side of them: the nearest of the pack straight in, the others round to either side
		// (wider the more there are) - and straight in once round, or with a leap ready close by
		Vector target = m_lsZpBelief;
		float dT = LsZpDist2D(target, pev->origin);
		int rank = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *pZombie = UTIL_PlayerByIndex(i);
			if (pZombie && pZombie != this && pZombie->IsBot() && pZombie->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE
				&& static_cast<CCSBot *>(pZombie)->m_lsZpTarget == best && LsZpDist2D(pZombie->pev->origin, target) < dT)
				rank++;
		}
		Vector go = target;
		// (a human on the run - Zombie Escape's runners, a holdout's human running for the next one, Zombie Plague's last
		// human - is run down the way they went: round their side only at a hold, where they've stopped; a detour off the
		// way they're running only loses ground)
		// (Zombie Plague's humans back off while they shoot - moving, but camping: round their side still pays there;
		// bot_ls_zp_chase 2 every zombie mode, 1 Zombie Escape)
		bool zeRunning = (cv_bot_ls_zp_chase.value >= 2.0f || (cv_bot_ls_zp_chase.value > 0.0f && LsZeOn())) && pTarget->pev->velocity.Length2D() > 80.0f;
		if (rank > 0 && dT > 350.0f && !(LsZpLeapReady() && dT < 600.0f) && !boss && !zeRunning)
		{
			float sign = (rank & 1) ? 1.0f : -1.0f;
			float wobble = 30.0f * (LsTrait(301) - 0.5f);
			float angle = sign * Q_min(150.0f, 55.0f + 40.0f * float((rank - 1) / 2)) + wobble;
			Vector dir = LsZpTurn(LsZpDir2D(target, pev->origin), angle);
			Vector want = target + dir * Q_min(450.0f, 0.6f * dT);
			Vector spot = LsZpOnMesh(want);
			if (LsZpDist2D(spot, want) < 200.0f && Q_fabs(spot.z - target.z) < 150.0f && LsZpDist2D(spot, pev->origin) > 150.0f)
				go = spot;
		}
		// how it plays this life, as people mix it up: the new and the hot-headed mostly run
		// straight in; the better ones sometimes wait for the pack and go in together, or sneak
		// round quietly and wait out of sight for a gap (a reload heard, the shooting turned
		// elsewhere) - only from what a player knows: its rough idea of where they are, who it
		// can see, what it hears. Never a boss
		if (m_lsZpStyleFor < 0.0f)
		{
			m_lsZpStyleFor = now;
			float skill = LsSkill(), aggro = LsAggro();
			int style = LsStyle();
			float rush = Q_min(0.9f, Q_max(0.25f, 0.85f - 0.6f * skill + 0.4f * (aggro - 0.5f)));
			if (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER)
				rush = Q_max(rush, 0.8f);
			float r = RANDOM_FLOAT(0.0f, 1.0f);
			bool sneaky = style == LS_STYLE_LURKER || style == LS_STYLE_NINJA || style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER;
			m_lsZpStyle = (boss || r < rush) ? 0 : (RANDOM_FLOAT(0.0f, 1.0f) < (sneaky ? 0.65f : 0.35f) ? 2 : 1);
			m_lsZpWaitSince = 0.0f;
		}
		bool hold = false;
		// (and nobody waits for the pack or a gap, or sneaks in, behind humans running away: they'd be gone)
		if (zeRunning && m_lsZpStyle != 0)
			m_lsZpStyle = 0;
		if (m_lsZpStyle != 0 && dT > 450.0f && dT < 1300.0f)
		{
			// (out of sight of all of them, as far as it can tell: it sees none)
			bool seen = false;
			LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
				if (!seen && IsVisible(pHuman, false))
					seen = true;
			});
			float waited = m_lsZpWaitSince > 0.0f ? now - m_lsZpWaitSince : 0.0f;
			if (!seen && waited < (m_lsZpStyle == 1 ? 9.0f : 12.0f))
			{
				if (m_lsZpStyle == 1)
				{
					// (the pack: two more on the same one, close by, and in they go)
					int near = 0;
					for (int i = 1; i <= gpGlobals->maxClients; i++)
					{
						CBasePlayer *pZombie = UTIL_PlayerByIndex(i);
						if (pZombie && pZombie != this && pZombie->IsAlive() && LsZpSide(i) == LS_ZP_ZOMBIE
							&& (pZombie->pev->origin - pev->origin).IsLengthLessThan(700.0f))
							near++;
					}
					hold = near < 2 && dT < 900.0f;
				}
				else
				{
					// (the lurker: close enough to hear them, it waits for a reload)
					bool gap = pTarget->IsReloading() || (pTarget->IsBot() && !static_cast<CCSBot *>(pTarget)->IsAttacking() && waited > 4.0f);
					hold = dT < 800.0f && !gap;
				}
			}
			if (hold && m_lsZpWaitSince <= 0.0f)
				m_lsZpWaitSince = now;
			if (!hold && m_lsZpWaitSince > 0.0f)
				m_lsZpStyle = 0;	// (gone in: in for good)
		}
		m_lsZpGoTo = go;
		m_lsZpGoOn = !hold;
		if (hold)
		{
			DestroyPath();
			ClearMovement();
			LsWhy(m_lsZpStyle == 1 ? "zp: waiting for the pack" : "zp: waiting for a gap");
			return;
		}
		if (LsModeMove(go, true))
			LsWhy(go == target ? "zp: going for them" : "zp: coming round their side");
	}
	else if (m_lsZpGoOn && !IsMovingTo() && LsZpDist2D(pev->origin, m_lsZpGoTo) > 100.0f)
		LsModeMove(m_lsZpGoTo, true);
	if (m_lsZpGoOn)
	{
		// (a lurker walks the last stretch in: no footsteps)
		if (m_lsZpStyle == 2 && LsZpDist2D(pev->origin, m_lsZpGoTo) < 900.0f)
		{
			Walk();
			LsWhy("zp: sneaking in");
		}
		else
			ForceRun(1.0f);
	}
}

// A zombie's way to its human: out of their view where it can, as a player comes round by the
// back ways rather than down the corridor they're watching - from its rough idea of where they
// are (and the map: what can be seen from where). The better ones and the sneaky ones much more;
// a rusher hardly; a boss not at all
float CCSBot::LsZpCoverCost(const CNavArea **eye, Vector *at)
{
	if (!s_zpOn || !LsFight() || !LsZpZombie() || !m_lsZpTarget || LsZpBoss(entindex()) || !LsSightReady())
		return 0.0f;
	// (a human on the run: the quick way after them, not the hidden one)
	if (cv_bot_ls_zp_chase.value >= 2.0f || (cv_bot_ls_zp_chase.value > 0.0f && LsZeOn()))
	{
		CBasePlayer *pT = UTIL_PlayerByIndex(m_lsZpTarget);
		if (pT && pT->pev->velocity.Length2D() > 80.0f)
			return 0.0f;
	}
	*at = m_lsZpBelief;
	*eye = TheNavAreaGrid.GetNearestNavArea(&m_lsZpBelief, true);
	if (!*eye)
		return 0.0f;
	float hide = 0.4f + 1.6f * LsSkill();
	if (m_lsZpStyle == 0)
		hide *= 0.3f;
	return hide;
}

// (a leap pressed: crouched till it's in the air, and not pressed again for a moment if the plugin didn't launch it)
static float s_zpLeapPressAt[MAX_CLIENTS + 1];
static bool s_zpLeapDucked[MAX_CLIENTS + 1];
bool CCSBot::LsZpLeapTry(CBasePlayer *pEnemy, const Vector &at, float range)
{
	int me = entindex();
	float now = gpGlobals->time;
	if (me < 1 || me > MAX_CLIENTS)
		return false;
	if (s_zpLeapPressAt[me] > now + 5.0f)
		s_zpLeapPressAt[me] = 0.0f;	// (a new map's clock)
	// (up again once it's off the ground, or the press came to nothing)
	if (s_zpLeapDucked[me] && (!(pev->flags & FL_ONGROUND) || now - s_zpLeapPressAt[me] > 0.3f))
	{
		s_zpLeapDucked[me] = false;
		StandUp();
	}
	if (!LsZpLeapReady() || !(pev->flags & FL_ONGROUND) || IsOnLadder() || now - s_zpLeapPressAt[me] < 1.5f || pev->waterlevel >= 2)
		return false;
	// (in range of a leap - not so close the claw's there already - running, and facing them)
	if (range < 180.0f || range > 520.0f || Q_fabs(at.z - pev->origin.z) > 40.0f || pev->velocity.Length2D() < 120.0f)
		return false;
	Vector to2 = at - pev->origin;
	to2.z = 0.0f;
	float len = to2.Length();
	if (len < 1.0f)
		return false;
	Vector dir = to2 * (1.0f / len);
	UTIL_MakeVectors(pev->v_angle);
	Vector fwd = gpGlobals->v_forward;
	fwd.z = 0.0f;
	if (fwd.IsLengthLessThan(0.5f) || DotProduct(fwd.Normalize(), dir) < 0.95f || Q_fabs(pev->v_angle.x) > 20.0f)
		return false;
	// (a body's straight way there, and floor under all of the flight - a leap carries about 380)
	TraceResult tr;
	UTIL_TraceHull(pev->origin, Vector(at.x, at.y, pev->origin.z), ignore_monsters, head_hull, ENT(pev), &tr);
	if (tr.fStartSolid || tr.flFraction < 0.95f)
		return false;
	float reach = Q_min(len - 40.0f, 380.0f);
	for (int k = 1; k <= 4; k++)
	{
		Vector p = pev->origin + dir * (reach * float(k) / 4.0f);
		UTIL_TraceHull(p, p - Vector(0, 0, 120.0f), ignore_monsters, head_hull, ENT(pev), &tr);
		if (!tr.fStartSolid && tr.flFraction >= 1.0f)
			return false;
		// (nor down into anything that hurts)
		if (LsZeOn() && UTIL_PointContents(tr.vecEndPos) == CONTENTS_LAVA)
			return false;
	}
	s_zpLeapPressAt[me] = now;
	s_zpLeapDucked[me] = true;
	Crouch();
	Jump(true);
	return true;
}

// Pushing into fire crouched: where the mod scales a crouched zombie's knockback down (Zombie Escape's gm_ze_knockback_duck,
// else Zombie Plague's zp_knockback_ducking; below 1), a zombie player crouches while it's being hit, or while a gun is
// on it from within about 900, trading crouch-walk speed for staying in the push - on the ground only, never by a ledge
// or a jump, up again within knife reach or about a second after the fire stops (bot_ls_zp_duck: 1 Zombie Escape, 2 every
// zombie mode, 0 off)
cvar_t cv_bot_ls_zp_duck = { "bot_ls_zp_duck", "1", 0, 1.0f, nullptr };
static float s_zpDuckSeen[MAX_CLIENTS + 1];		// (last under fire or a gun on it, for the duck)
static bool s_zpDucked[MAX_CLIENTS + 1];
static float ZpDuckScale()
{
	cvar_t *c = CVAR_GET_POINTER("gm_ze_knockback_duck");
	if (!c || !LsZeOn())
		c = CVAR_GET_POINTER("zp_knockback_ducking");
	return c ? c->value : 1.0f;
}

void CCSBot::LsZpDuckUnderFire(CBasePlayer *pEnemy, bool seen, float range)
{
	int me = entindex();
	if (me < 1 || me > MAX_CLIENTS)
		return;
	float now = gpGlobals->time;
	if (s_zpDuckSeen[me] > now + 5.0f)
		s_zpDuckSeen[me] = -100.0f;	// (a new map's clock)
	bool on = cv_bot_ls_zp_duck.value >= 2.0f || (cv_bot_ls_zp_duck.value > 0.0f && LsZeOn());
	float scale = on ? ZpDuckScale() : 1.0f;
	auto up = [&]() {
		if (s_zpDucked[me])
		{
			s_zpDucked[me] = false;
			StandUp();
		}
	};
	if (scale >= 0.99f || IsOnLadder() || pev->waterlevel >= 2)
	{
		up();
		return;
	}
	// (being hit, or a gun on it: a human in sight within 900 looking straight at it)
	bool fire = GetTimeSinceAttacked() < 0.5f;
	if (!fire && seen && pEnemy && range < 900.0f)
	{
		UTIL_MakeVectors(pEnemy->pev->v_angle);
		Vector to = (pev->origin - (pEnemy->pev->origin + pEnemy->pev->view_ofs)).Normalize();
		fire = DotProduct(gpGlobals->v_forward, to) > 0.985f;
	}
	if (fire)
		s_zpDuckSeen[me] = now;
	// (up: in knife reach, a second without fire, in the air)
	if (range < 110.0f || now - s_zpDuckSeen[me] > 1.0f || !(pev->flags & FL_ONGROUND))
	{
		up();
		return;
	}
	if (s_zpDucked[me])
	{
		Crouch();
		return;
	}
	// (never by a ledge or a jump: floor under its next steps, and no jump on the nav where it is)
	if (m_lastKnownArea && (m_lastKnownArea->GetAttributes() & (NAV_JUMP | NAV_PRECISE)))
		return;
	Vector dir = pev->velocity;
	dir.z = 0.0f;
	if (dir.IsLengthGreaterThan(20.0f))
	{
		dir = dir.Normalize();
		for (float a : { 48.0f, 96.0f })
		{
			Vector p = pev->origin + dir * a;
			TraceResult tr;
			UTIL_TraceHull(p, p - Vector(0, 0, 60.0f), ignore_monsters, head_hull, ENT(pev), &tr);
			if (!tr.fStartSolid && tr.flFraction >= 1.0f)
				return;
		}
	}
	s_zpDucked[me] = true;
	Crouch();
}

// The run at someone in sight (the attack state's knife part): to where they're running to - the
// skilled lead them more - on the ground and straight, so a class that leaps gets launched at them
// (ZP launches bots itself); a weave while it can't leap and they're facing it
bool CCSBot::LsZpChase(CBasePlayer *pEnemy)
{
	if (!s_zpOn || !pEnemy || !LsZpZombie())
		return false;
	float now = gpGlobals->time;
	ForceRun(5.0f);
	Hurry(5.0f);
	bool seen = IsEnemyVisible();
	Vector at = seen ? pEnemy->pev->origin : GetLastKnownEnemyPosition();
	float range = (at - pev->origin).Length();
	if (seen && range > 120.0f)
	{
		Vector vel = pEnemy->pev->velocity;
		vel.z = 0.0f;
		float t = Q_min(range / Q_max(float(pev->maxspeed), 200.0f), 0.9f) * (0.4f + 0.6f * LsSkill());
		Vector lead = at + vel * t;
		CNavArea *area = TheNavAreaGrid.GetNavArea(&lead);
		if (area && Q_fabs(area->GetZ(&lead) - (at.z - 36.0f)) < 60.0f)
			at = lead;
	}

	FireWeaponAtEnemy();

	// (pushing into fire crouched, as zombie players do where the mod makes a crouched zombie take less knockback)
	LsZpDuckUnderFire(pEnemy, seen, range);

	// (up there where the nav doesn't go: the body's way up - unless it's in reach already)
	if (!(seen && range < 72.0f && Q_fabs(at.z - pev->origin.z) < 40.0f) && LsZpClimbTo(pEnemy, true))
		return true;

	// in reach - seen, near the same height, nothing in the way for a body (where they'll be a
	// moment from now): straight at them, no path, as anyone runs at the one in front of them
	if (seen && range < 700.0f && Q_fabs(at.z - pev->origin.z) < 62.0f)
	{
		TraceResult tr;
		UTIL_TraceHull(pev->origin, Vector(at.x, at.y, pev->origin.z), ignore_monsters, head_hull, ENT(pev), &tr);
		if (tr.flFraction >= 1.0f && !tr.fStartSolid)
		{
			DestroyPath();
			MoveTowardsPosition(&at);
			// (the leap, as a person uses it: crouch + jump on the run, at the one in front with a straight run to them and
			// floor all the way to where it comes down - never off a ledge, over a pit or at someone right on it. ZP's leap
			// plugin launches it from the buttons, as it does a player's)
			if (LsZpLeapTry(pEnemy, at, range))
				return true;
			// (shot in the face and slowed to a crawl on the ground - the hits' pain slows a body only while it's on its
			// feet: a hop at them, as zombie players jump through the bullets; a lone first zombie walked into one
			// backpedaling gunner's fire 48-90 away for half a minute and never got its knife on him)
			bool hurt = GetTimeSinceAttacked() < 0.8f;
			int me = entindex();
			static float s_hopAt[MAX_CLIENTS + 1];
			bool slot = me >= 1 && me <= MAX_CLIENTS;
			if (slot && s_hopAt[me] > now + 5.0f)
				s_hopAt[me] = 0.0f;	// (a new map's clock)
			if (hurt && slot && seen && !LsZeOn() && range > 40.0f && range < 420.0f && (pev->flags & FL_ONGROUND)
				&& pev->velocity.Length2D() < 0.6f * Q_max(float(pev->maxspeed), 150.0f) && now >= s_hopAt[me])
			{
				// (not every time, and the less skilled less often and later)
				s_hopAt[me] = now + RANDOM_FLOAT(0.5f, 0.9f) + 0.6f * (1.0f - LsSkill());
				if (RANDOM_FLOAT(0.0f, 1.0f) < 0.35f + 0.6f * LsSkill())
					Jump(true);
			}
			// (stuck against something on the way in: a duck and a push - not when it's only the hits slowing it: ducked,
			// it's slower still)
			else if (!hurt && pev->velocity.Length2D() < 60.0f && range > 80.0f)
				Crouch();
			return true;
		}
	}

	if (now >= m_lsZpRepathAt && (!HasPath() || (GetPathEndpoint() - at).IsLengthGreaterThan(range < 400.0f ? 48.0f : 100.0f)))
	{
		ComputePath(TheNavAreaGrid.GetNearestNavArea(&at), &at, FASTEST_ROUTE);
		m_lsZpRepathAt = now + (range < 400.0f ? 0.25f : 0.5f);
	}
	if (UpdatePathMovement(NO_SPEED_CHANGE) != PROGRESSING)
	{
		DestroyPath();
		if (seen && range < 250.0f)
			MoveTowardsPosition(&pEnemy->pev->origin);
	}

	// (a weave closing in on someone facing it, when there's no leap to line up: not a nemesis)
	int me = entindex();
	if (seen && range > 250.0f && range < 700.0f && !LsZpLeapReady() && !LsZpBoss(me) && IsPlayerFacingMe(pEnemy)
		&& LsSkill() > 0.3f)
	{
		if (now >= m_lsZpSideStepUntil)
		{
			m_lsZpSideStepUntil = now + RANDOM_FLOAT(0.35f, 0.8f);
			m_lsZpSideLeft = !m_lsZpSideLeft;
		}
		if (m_lsZpSideLeft)
			StrafeLeft();
		else
			StrafeRight();
	}
	return true;
}

// Shot to pieces down a corridor from a way off: off round the side - a spot beside the shooter,
// out of their sight if there is one - rather than run down the barrel (a nemesis wades in; the
// bold do more often)
bool CCSBot::LsZpCorridorCheck(CBasePlayer *pEnemy)
{
	float now = gpGlobals->time;
	int me = entindex();
	if (now < m_lsZpCorridorAt || LsZpBoss(me))
		return false;
	CBasePlayer *pShooter = GetAttacker();
	if (!pShooter || !pShooter->IsAlive() || GetTimeSinceAttacked() > 0.6f || LsZpSide(pShooter->entindex()) != LS_ZP_HUMAN)
		return false;
	float d = (pShooter->pev->origin - pev->origin).Length();
	if (d < 380.0f || m_lsZpHurtRate < 0.12f)
		return false;
	m_lsZpCorridorAt = now + 1.0f;
	// (walls close on both sides of the line to them)
	Vector fwd = LsZpDir2D(pev->origin, pShooter->pev->origin);
	Vector side(-fwd.y, fwd.x, 0.0f);
	Vector eye = EyePosition();
	TraceResult tr;
	UTIL_TraceLine(eye, eye + side * 160.0f, ignore_monsters, ENT(pev), &tr);
	bool wallLeft = tr.flFraction < 1.0f;
	UTIL_TraceLine(eye, eye - side * 160.0f, ignore_monsters, ENT(pev), &tr);
	if (!wallLeft || tr.flFraction >= 1.0f)
		return false;
	if (RANDOM_FLOAT(0.0f, 1.0f) > 0.3f + 0.6f * (1.0f - LsAggro()))
	{
		m_lsZpCorridorAt = now + 4.0f;
		return false;
	}
	Vector best;
	float bestScore = -1.0e9f;
	bool found = false;
	Vector shooterEye = pShooter->EyePosition();
	Vector back = LsZpDir2D(pShooter->pev->origin, pev->origin);
	for (int s = -1; s <= 1; s += 2)
	{
		for (int k = 0; k < 2; k++)
		{
			Vector want = pShooter->pev->origin + LsZpTurn(back, float(s) * (k ? 120.0f : 80.0f)) * 500.0f;
			Vector spot = LsZpOnMesh(want);
			if (LsZpDist2D(spot, want) > 250.0f || Q_fabs(spot.z - pShooter->pev->origin.z) > 200.0f)
				continue;
			float seen = LsClearTo(shooterEye, spot + Vector(0, 0, 40.0f), pShooter->edict());
			float score = 2.0f * (1.0f - seen) - (spot - pev->origin).Length() / 1500.0f;
			if (score > bestScore)
			{
				bestScore = score;
				best = spot;
				found = true;
			}
		}
	}
	if (!found)
		return false;
	m_lsZpFlankTo = best;
	m_lsZpFlankFrom = pShooter->entindex();
	m_lsZpFlankUntil = now + RANDOM_FLOAT(6.0f, 9.0f);
	m_lsZpCorridorAt = now + 8.0f;
	StopAttacking();
	LsModeMove(best, true);
	LsWhy("zp: shot down a corridor: round the side");
	return true;
}

// Someone in sight left be: a zombie going round the side leaves the shooter (and anyone else a
// way off) till it's there; the last human running to hide leaves zombies a way off that aren't
// on it
bool CCSBot::LsZpLetsBe(CBasePlayer *pPlayer)
{
	if (!s_zpOn || !pPlayer)
		return false;
	float now = gpGlobals->time;
	float d = (pPlayer->pev->origin - pev->origin).Length();
	bool hitMe = pPlayer == GetAttacker() && GetTimeSinceAttacked() < 1.5f;
	// (one it can't get to: not run at, unless it's hit by it or it's right there)
	if (LsZpZombie() && ZpUnreach(entindex(), pPlayer->entindex()) && !hitMe && d > 96.0f)
		return true;
	if (LsZpZombie())
		return now < m_lsZpFlankUntil && !hitMe && d > (pPlayer->entindex() == m_lsZpFlankFrom ? 250.0f : 350.0f);
	int me = entindex();
	if (me == s_zpLast && !LsZpHero(me) && IsHiding() && !IsAtHidingSpot())
		return !hitMe && d > 600.0f;
	return false;
}

// ---- humans ---------------------------------------------------------------------------------

void CCSBot::LsZpHumanTick()
{
	float now = gpGlobals->time;
	int me = entindex();
	bool anyZombie = false;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *) { anyZombie = true; });
	// the round's first zombies: everyone who can see one shoots it, at once - a turn in the middle of the humans is
	// the round (on dust2 the first one died in 26 of 42 rounds, but only after it had infected someone; half the
	// humans near it hadn't fired at it 6 s on)
	if (anyZombie && s_zpFirstAt < 0.0f)
	{
		s_zpFirstAt = now;
		for (int i = 0; i <= MAX_CLIENTS; i++)
			s_zpFirst[i] = false;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) { s_zpFirst[pZombie->entindex()] = true; });
	}
	if (s_zpOn && anyZombie && s_zpFirstAt > 0.0f && now - s_zpFirstAt < 8.0f && !LsZpHero(me) && !IsOnLadder())
	{
		CBasePlayer *pFirst = nullptr;
		float best = 1500.0f;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			float d = float((pZombie->pev->origin - pev->origin).Length());
			if (s_zpFirst[pZombie->entindex()] && d < best && IsVisible(pZombie, true))
			{
				best = d;
				pFirst = pZombie;
			}
		});
		if (pFirst && (!IsAttacking() || GetEnemy() != pFirst))
		{
			Attack(pFirst);
			LsWhy("zp: the first one - everyone on him");
		}
	}

	// Zombie Escape: the run for the escape instead of a holdout (cs_bot_ls_ze.cpp)
	if (LsZeHumanTick())
	{
		if (m_lsZpBaseFor >= 0.0f)
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZpBaseFor = -1.0f;
		}
		// (bot_ls_trace: its shooting, as the holdouts' - zpdbg h)
		if (anyZombie)
			LsZpTraceHuman(nullptr);
		return;
	}

	// a survivor or a sniper: out hunting them
	if (LsZpHero(me) || (me == s_zpLast && anyZombie))
	{
		if (m_lsZpBaseFor >= 0.0f)
		{
			LsModeClearGoals(LS_GOAL_DEFEND, 0);
			m_lsZpBaseFor = -1.0f;
		}
		if (!LsZpHero(me))
		{
			LsZpHideTick();
			return;
		}
		if (IsAttacking() || m_isEnemyVisible || IsOnLadder() || !LsFree() || now < m_lsZpHuntAt)
			return;
		m_lsZpHuntAt = now + RANDOM_FLOAT(3.0f, 5.0f);
		CBasePlayer *pNearest = nullptr;
		float nearest = 1.0e9f;
		LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
			float d = (pZombie->pev->origin - pev->origin).Length();
			if (d < nearest)
			{
				nearest = d;
				pNearest = pZombie;
			}
		});
		if (pNearest)
		{
			Vector rough = pNearest->pev->origin + LsZpTurn(Vector(1, 0, 0), RANDOM_FLOAT(0.0f, 360.0f)) * RANDOM_FLOAT(0.0f, 200.0f);
			if (LsModeMove(LsZpOnMesh(rough), true))
				LsWhy("zp: hunting them");
		}
		return;
	}

	// the holdout: with its group (Last Stand's defend station does the holding)
	const LsZpGroup *grp = nullptr;
	const LsZpSpot *spot = LsZpSpotOf(me, &grp);
	if (spot && m_lsZpBaseFor != grp->serial)
	{
		m_lsZpBaseFor = grp->serial;
		// (a tight camp, guns close together on the way in - not spread round a room; up on something, on it)
		m_lsModeStationZ = spot->raised ? 32.0f : 250.0f;
		LsModeSetGoal(LS_GOAL_DEFEND, spot->at, Q_max(150.0f, Q_min(0.6f * grp->r, 220.0f)), 0, 80, 0.0f);
		LsWhy("zp: to the holdout");
	}
	else if (!spot && m_lsZpBaseFor >= 0.0f)
	{
		LsModeClearGoals(LS_GOAL_DEFEND, 0);
		m_lsZpBaseFor = -1.0f;
		m_lsModeStationZ = 250.0f;
	}
	if (!spot)
		return;
	float dist = LsZpDist2D(pev->origin, spot->at);
	// (up on a raised one: its feet on its level - from the floor under it, it isn't holding it)
	float feetZ = pev->origin.z - ((pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	m_lsZpHolding = dist < 1.6f * grp->r && (spot->raised ? Q_fabs(feetZ - spot->at.z) < 24.0f : Q_fabs(pev->origin.z - spot->at.z) < 150.0f) && !IsOnLadder();
	m_lsZpLane = s_zpLaneOf[me];

	// up onto a raised holdout the nav's way doesn't get it onto (a crouch-jump onto a narrow ledge the path follower
	// misses: deko2's humans sent to theirs stood on the floor under them 85-95% of the time) - a body's way up, as the
	// zombies climb; not in a fight, not with a zombie close
	if (spot->raised && !m_lsZpHolding && !IsAttacking() && !IsOnLadder() && !LsZpZombieClose(300.0f) && dist < 400.0f
		&& feetZ < spot->at.z - 24.0f && !LsZeOn())
	{
		int key = LS_ZP_WAY_SPOT0 + int(spot - s_zpSpot);
		LsZpWayAsk(key, spot->at, GetLastKnownArea(), true, nullptr, this);
		Vector look = spot->at + Vector(0, 0, HalfHumanHeight);
		// (a short climb only: a long one is a run round the zombies' side of things)
		const LsZpWay *hw = LsZpWayFor(key);
		if (hw && int(hw->way.size()) <= 12 && LsZpClimbWay(key, "the holdout", look, false))
		{
			ForceRun(1.0f);
			LsZpTraceHuman(spot);
			return;
		}
	}

	// (on its way there with zombies about: running - nobody walks across a zombie map)
	if (anyZombie && !m_lsZpHolding && dist > grp->r && !IsAttacking())
		ForceRun(1.0f);
	// the infection delay (nobody's turned yet): straight there, and not on top of each other -
	// any one of them could be the first zombie; the gun out a couple of seconds before it ends
	if (!anyZombie)
	{
		static cvar_t *s_delay = nullptr;
		if (!s_delay)
			s_delay = CVAR_GET_POINTER("zp_delay");
		float delay = s_delay ? s_delay->value : 10.0f;
		if ((IsUsingKnife() || IsUsingGrenade()) && TheCSBots()->GetElapsedRoundTime() > delay - 2.5f && !IsAttacking())
			EquipBestWeapon(MUST_EQUIP);
		if (dist > grp->r)
			ForceRun(1.0f);
		else if (now >= m_lsZpSpreadAt && !IsAttacking())
		{
			m_lsZpSpreadAt = now + RANDOM_FLOAT(0.8f, 1.6f);
			CBasePlayer *pClose = nullptr;
			LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
				if (pHuman != this && LsZpDist2D(pHuman->pev->origin, pev->origin) < 90.0f && Q_fabs(pHuman->pev->origin.z - pev->origin.z) < 60.0f)
					pClose = pHuman;
			});
			if (pClose)
			{
				Vector away = LsZpDir2D(pClose->pev->origin, pev->origin);
				Vector to = LsZpOnMesh(pev->origin + away * 110.0f);
				if (LsZpDist2D(to, spot->at) < grp->r && LsZpDist2D(to, pev->origin) > 40.0f)
				{
					m_lsModeStepTo = to;
					m_lsModeStepUntil = now + 0.4f;
				}
			}
		}
	}
	if (m_lsZpHolding)
		LsZpWatchLane(spot, LsZpGroupOf(me));
	if (anyZombie)
		LsZpTraceHuman(spot);
}

// bot_ls_trace: twice a second, a human's view against the zombies near it - "zpdbg h" then its
// yaw, holding, lane (and where), look, enemy (seen), weapon, clip, reloading; per zombie within
// 1500: id:dist:angle off its view:line of sight:in its view:which way in (lane, i inside, - none)
void CCSBot::LsZpTraceHuman(const LsZpSpot *spot)
{
	float now = gpGlobals->time;
	if (cv_bot_ls_trace.value <= 0.0f || now < m_lsZpDbgAt)
		return;
	m_lsZpDbgAt = now + 0.5f;
	char buf[1024];
	float yaw = pev->v_angle.y;
	const char *look = (m_lookAtSpotState != NOT_LOOKING_AT_SPOT && m_lookAtDesc) ? m_lookAtDesc : "-";
	Vector lane = (spot && m_lsZpLane >= 0 && m_lsZpLane < spot->lanes) ? spot->lane[m_lsZpLane] : Vector(0, 0, 0);
	CBasePlayer *pEnemy = GetEnemy();
	int n = Q_snprintf(buf, sizeof(buf), "zpdbg h %.0f %d %d %.0f %.0f %s %d %d %d %d %.2f %d %s %.0f %.0f %d |", yaw, m_lsZpHolding ? 1 : 0, m_lsZpLane,
		lane.x, lane.y, look, pEnemy ? pEnemy->entindex() : 0, IsEnemyVisible() ? 1 : 0, IsAttacking() ? 1 : 0,
		GetActiveWeapon() ? GetActiveWeapon()->m_iId : 0, GetActiveWeapon() ? GetActiveWeaponAmmoRatio() : 0.0f,
		IsActiveWeaponReloading() ? 1 : 0, m_state ? m_state->GetName() : "-", spot ? spot->at.x : 0.0f, spot ? spot->at.y : 0.0f,
		LsZpGroupOf(entindex()));
	// (the trigger, and how far its view is off the zombie it's fighting)
	float aimErr = -1.0f;
	if (pEnemy)
	{
		Vector to = (pEnemy->pev->origin - EyePosition()).Normalize();
		UTIL_MakeVectors(pev->v_angle);
		aimErr = acosf(Q_max(-1.0f, Q_min(1.0f, float(DotProduct(gpGlobals->v_forward, to))))) * 180.0f / float(M_PI);
	}
	n += Q_snprintf(buf + n, sizeof(buf) - n, " fire %d aim %.0f ed %.0f |", (pev->button & IN_ATTACK) ? 1 : 0, aimErr,
		pEnemy ? (pEnemy->pev->origin - pev->origin).Length() : 0.0f);
	// (rounds fired and hits so far, how long since it took this enemy on, its speed, ducked)
	// (and where the bullets go: the view plus the recoil, off the enemy's middle, up/down and
	// sideways in degrees; why it last didn't fire)
	float aimUp = 0.0f, aimSide = 0.0f;
	if (pEnemy)
	{
		Vector ang = UTIL_VecToAngles(pEnemy->pev->origin - EyePosition());
		ang.x = -ang.x;
		aimUp = NormalizeAngle(ang.x - (pev->v_angle.x + pev->punchangle.x));
		aimSide = NormalizeAngle((pev->v_angle.y + pev->punchangle.y) - ang.y);
	}
	n += Q_snprintf(buf + n, sizeof(buf) - n, " st %d %d %.1f %.0f %d %d %.1f %.1f %.1f %d |", m_lsZpShots, m_lsZpHits,
		pEnemy ? GetTimeSinceAcquiredCurrentEnemy() : -1.0f, pev->velocity.Make2D().Length(), (pev->flags & FL_DUCKING) ? 1 : 0, IsAttacking() ? 1 : 0,
		aimUp, aimSide, pev->punchangle.x, IsAttacking() ? m_lsZpNoFire : -1);
	if (IsUsingGrenade())
	{
		CBasePlayerWeapon *pNade = GetActiveWeapon();
		n += Q_snprintf(buf + n, sizeof(buf) - n, " nd %d %d %.2f %d %.2f %d |", m_lsNadePhase, m_isWaitingToTossGrenade ? 1 : 0,
			pNade && pNade->m_flStartThrow > 0.0f ? gpGlobals->time - pNade->m_flStartThrow : -1.0f, int(m_lookAtSpotState),
			gpGlobals->time - m_lsNadePhaseAt, (pev->button & IN_ATTACK) ? 1 : 0);
		n += Q_snprintf(buf + n, sizeof(buf) - n, " nd2 %d %d %d %.2f %.2f |", pNade ? pNade->m_iId : 0,
			pNade ? m_rgAmmo[pNade->m_iPrimaryAmmoType] : -1, m_lsNadeAmmo, pNade ? pNade->m_flReleaseThrow : -2.0f,
			pNade ? pNade->m_flTimeWeaponIdle - gpGlobals->time : 0.0f);
	}
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		float d = (pZombie->pev->origin - pev->origin).Length();
		if (d > 1500.0f || n > int(sizeof(buf)) - 64)
			return;
		float off = NormalizeAngle(UTIL_VecToYaw(pZombie->pev->origin - pev->origin) - yaw);
		char way = '-';
		if (spot)
		{
			if (LsZpDist2D(pZombie->pev->origin, spot->at) < 0.8f * spot->r)
				way = 'i';
			else
				for (int l = 0; l < spot->lanes && way == '-'; l++)
					if (LsZpDist2D(pZombie->pev->origin, spot->lane[l]) < 250.0f
						|| (DotProduct(LsZpDir2D(spot->at, spot->lane[l]), LsZpDir2D(spot->at, pZombie->pev->origin)) > 0.9f))
						way = char('0' + l);
		}
		n += Q_snprintf(buf + n, sizeof(buf) - n, " %d:%.0f:%.0f:%d:%d:%c:%.0f", pZombie->entindex(), d, off, IsVisible(pZombie, false) ? 1 : 0,
			IsVisible(pZombie, true) ? 1 : 0, way, pZombie->pev->health);
	});
	LsTraceNote(buf);
}

// Is a spot on that way into a holdout: in line with it from the middle, or right at it (one in the
// holdout already is everyone's)
static bool LsZpOnLane(const LsZpSpot *spot, int lane, const Vector &pos)
{
	if (lane < 0 || lane >= spot->lanes)
		return true;
	if (LsZpDist2D(pos, spot->at) < 0.5f * spot->r)
		return true;
	const Vector &way = spot->lane[lane];
	if (LsZpDist2D(pos, way) < 300.0f)
		return true;
	return DotProduct(LsZpDir2D(spot->at, way), LsZpDir2D(spot->at, pos)) > 0.77f;	// (40 degrees)
}

// How many of its group are on that zombie now (bots by who they're fighting, people by where
// they're aiming)
static int LsZpOnIt(CCSBot *me, CBasePlayer *pZombie, int group)
{
	int on = 0;
	LsZpForHolders([&](CBasePlayer *pHuman) {
		if (pHuman == me || LsZpGroupOf(pHuman->entindex()) != group)
			return;
		if (pHuman->IsBot())
		{
			CCSBot *pMate = static_cast<CCSBot *>(pHuman);
			if (pMate->IsAttacking() && pMate->GetEnemy() == pZombie && pMate->IsEnemyVisible())
				on++;
			return;
		}
		UTIL_MakeVectors(pHuman->pev->v_angle);
		Vector to = (pZombie->pev->origin - pHuman->EyePosition()).Normalize();
		if (DotProduct(gpGlobals->v_forward, to) > 0.97f)
			on++;
	});
	return on;
}

// At the holdout, each watches its own way in (the spot's lanes, shared out in the group): eyes
// on it while nothing's on, now and then a look round; mid-fight, with others already on its
// zombie and that zombie not coming its way, a look back at its own way in now and then - the
// one walking in unwatched while everyone shoots the same zombie is what kills a holdout. A zombie
// seen coming in its way on that look is the one it fights. The newer ones get tunnel vision
void CCSBot::LsZpWatchLane(const LsZpSpot *spot, int group)
{
	if (m_lsZpLane < 0 || m_lsZpLane >= spot->lanes || IsBlind())
		return;
	float now = gpGlobals->time;
	float skill = LsSkill();
	Vector laneEye = spot->lane[m_lsZpLane] + Vector(0, 0, 40.0f);
	if (IsAttacking())
	{
		CBasePlayer *pEnemy = GetEnemy();
		if (!pEnemy)
			return;
		if (now < m_lsZpGlanceUntil)
		{
			CBasePlayer *pComing = nullptr;
			float nearest = 1500.0f;
			LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
				float d = (pZombie->pev->origin - pev->origin).Length();
				if (pZombie != pEnemy && d < nearest && LsZpOnLane(spot, m_lsZpLane, pZombie->pev->origin) && IsVisible(pZombie, true))
				{
					nearest = d;
					pComing = pZombie;
				}
			});
			if (pComing)
			{
				m_lsZpGlanceUntil = 0.0f;
				Attack(pComing);
				LsWhy("zp: one coming in my way");
			}
			return;
		}
		if (now < m_lsZpLaneCheckAt)
			return;
		m_lsZpLaneCheckAt = now + RANDOM_FLOAT(0.7f, 1.4f) * (1.8f - 1.2f * skill);
		if (LsTrait(312) > 0.25f + 0.7f * skill)
			return;
		if ((pEnemy->pev->origin - pev->origin).IsLengthLessThan(300.0f) || LsZpOnLane(spot, m_lsZpLane, pEnemy->pev->origin)
			|| LsZpOnIt(this, pEnemy, group) < 1)
			return;
		LsUrgentTurn(laneEye, RANDOM_FLOAT(0.25f, 0.45f), nullptr);
		m_lsZpGlanceUntil = now + 0.7f;
		LsWhy("zp: a look back at my way in");
		return;
	}
	if (IsEnemyVisible() || m_isWaitingToTossGrenade || LsNadeBusy())
		return;
	// (a look round now and then: the newer ones longer)
	if (now >= m_lsZpWanderAt)
	{
		m_lsZpWanderAt = now + RANDOM_FLOAT(5.0f, 10.0f);
		m_lsZpWanderUntil = now + RANDOM_FLOAT(0.8f, 2.0f) * (1.5f - skill);
	}
	if (now < m_lsZpWanderUntil)
		return;
	SetLookAt("zp: my way in", &laneEye, PRIORITY_MEDIUM, 0.8f, false, 10.0f);
}

bool CCSBot::LsZpIsHero()
{
	return s_zpOn && ::LsZpHero(entindex());
}

bool CCSBot::LsZpZombieClose(float range)
{
	bool close = false;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		if (!close && (pZombie->pev->origin - pev->origin).IsLengthLessThan(range) && IsVisible(pZombie, true))
			close = true;
	});
	return close;
}

// A human with a holdout of its group (not a survivor or sniper, not the last one hiding): no
// trading, peeking out, noise-hunting or door buttons - campers stay with the camp
bool CCSBot::LsZpCamps() const
{
	return s_zpOn && !LsZpZombie() && (m_lsZpBaseFor >= 0.0f || LsZeOn());
}

bool CCSBot::LsZpFacing(CBasePlayer *pEnemy)
{
	return s_zpOn && pEnemy && !LsZpZombie() && LsZpSide(pEnemy->entindex()) == LS_ZP_ZOMBIE
		&& (pEnemy->pev->origin - pev->origin).IsLengthLessThan(700.0f);
}

// Someone of its group close by keeping the zombies busy: firing and not reloading (people by
// their trigger)
static bool LsZpCovered(CCSBot *me, bool *mateReloading)
{
	bool covered = false;
	*mateReloading = false;
	int group = LsZpGroupOf(me->entindex());
	LsZpForHolders([&](CBasePlayer *pHuman) {
		if (pHuman == me || (pHuman->pev->origin - me->pev->origin).IsLengthGreaterThan(600.0f))
			return;
		if (group >= 0 && LsZpGroupOf(pHuman->entindex()) != group)
			return;
		CBasePlayerWeapon *pGun = static_cast<CBasePlayerWeapon *>(pHuman->m_pActiveItem);
		bool reloading = pGun && pGun->m_fInReload;
		if (reloading)
			*mateReloading = true;
		bool firing;
		if (pHuman->IsBot())
		{
			CCSBot *pMate = static_cast<CCSBot *>(pHuman);
			firing = pMate->IsAttacking() && pMate->IsEnemyVisible() && !pMate->IsUsingKnife() && !pMate->IsUsingGrenade();
		}
		else
			firing = (pHuman->pev->button & IN_ATTACK) != 0;
		if (firing && !reloading)
			covered = true;
	});
	return covered;
}

// Reloads staggered with the group, as a good holdout does: with zombies about it reloads while a
// partner is firing (and not reloading too); a zombie close and the gun dry, the pistol out
// instead - never a reload with one on top of it; otherwise the gun stays up while it has rounds.
// A lull (none seen for a while) is the usual habit. The newer ones don't think about it
bool CCSBot::LsZpReload()
{
	if (!s_zpOn || LsZpZombie() || IsActiveWeaponReloading() || IsUsingGrenade() || !GetActiveWeapon())
		return false;
	// (on the pistol or the knife while the main gun still has rounds: back to it once none is
	// close - a quarter of the humans' fighting was with a pistol they'd swapped to and kept)
	// (its clip dry, only once none's within 650 - there it reloads; the swap back and forth with
	// one at 450-650, the dry gun out, then the pistol again, never fired or reloaded either)
	CBasePlayerWeapon *pMain = static_cast<CBasePlayerWeapon *>(m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]);
	if ((IsUsingPistol() || IsUsingKnife()) && pMain && !IsPrimaryWeaponEmpty() && !LsZpZombieClose(pMain->m_iClip > 0 ? 450.0f : 650.0f))
	{
		EquipBestWeapon(MUST_EQUIP);
		LsWhy("zp: the main gun again");
		return true;
	}
	if (IsUsingKnife())
		return false;
	float skill = LsSkill();
	if (skill < 0.3f && LsTrait(313) < 0.6f)
		return false;
	if (!GetEnemy() || GetTimeSinceLastSawEnemy() > 6.0f || LsZpSide(GetEnemy()->entindex()) != LS_ZP_ZOMBIE)
		return false;
	float near = (GetLastKnownEnemyPosition() - pev->origin).Length();
	if (IsEnemyVisible())
		near = (GetEnemy()->pev->origin - pev->origin).Length();
	if (near > 1500.0f)
		return false;
	bool empty = IsActiveWeaponClipEmpty();
	float ratio = GetActiveWeaponAmmoRatio();
	bool pistol = !IsUsingPistol() && !IsPistolEmpty();
	// (close and dry: the pistol)
	if ((empty || ratio < 0.12f) && near < 300.0f + 60.0f * skill)
	{
		if (pistol)
		{
			EquipPistol();
			LsWhy("zp: dry with one close: the pistol");
			return true;
		}
		return false;
	}
	bool mateReloading;
	bool covered = LsZpCovered(this, &mateReloading);
	if (empty)
	{
		if (covered || near > 650.0f || !pistol)
		{
			Reload();
			LsWhy(covered ? "zp: reloading, covered" : "zp: reloading");
			return true;
		}
		EquipPistol();
		LsWhy("zp: dry, nobody covering: the pistol");
		return true;
	}
	// (a reload in a gap, while a partner keeps them busy - or with the nearest further off than it
	// covers in the time a reload takes: topped up before the next one comes, not run dry with it on
	// top. Waiting for none to be in sight left it reloading only when dry - on a map the zombies keep
	// coming back to, most of the infected had just run dry with one close)
	CBasePlayerWeapon *pGun = GetActiveWeapon();
	float reloadSecs = (pGun && pGun->m_iId == WEAPON_M249) ? 4.7f : 3.0f;
	float safe = reloadSecs * 230.0f + 150.0f;
	float nearest = near;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		nearest = Q_min(nearest, float((pZombie->pev->origin - pev->origin).Length()));
	});
	if ((covered && !mateReloading && ratio < 0.5f && nearest > 450.0f)
		|| (ratio < 0.6f && nearest > safe && (!IsEnemyVisible() || !mateReloading)))
	{
		Reload();
		LsWhy(covered ? "zp: reloading while covered" : "zp: reloading in a gap");
		return true;
	}
	// (Zombie Escape: topped up whenever none is close - the run is long, the zombies always in sight down it, and a clip
	// run dry with one on top of it is a human gone: most of ze_armyescape_b10_v2's early losses had the pistol out)
	if (LsZeOn() && ratio < 0.55f && !LsZpZombieClose(near < 1500.0f ? 600.0f : 400.0f) && near > 600.0f)
	{
		Reload();
		LsWhy("ze: topping up, none close");
		return true;
	}
	// (the gun stays up: no reload while a partner's dry, nor alone with them coming)
	return true;
}

// The holdout's grenades, as a group uses them: a frost at the first zombie to reach the way in
// (or get inside), or at one that just leapt in; a fire grenade at two or more bunched up (the
// frozen ones most of all); a flare out along its way in on a dark map while it's quiet. One
// of each at a time in a group. Only zombies it can see; its own aim (LsPlanThrow) and its own
// throw (LsNadeStart)
bool CCSBot::LsZpNades()
{
	if (!s_zpOn)
		return false;
	// a zombie's infection bomb (ZP's, bought by gm_zpbots for a camp or a bunch): thrown into three or more humans
	// close together, in sight and a throw away, as a player lobs it into the camp - never at a lone runner
	if (LsZpZombie())
	{
		float now = gpGlobals->time;
		if (cv_bot_ls_zp_infbomb.value <= 0.0f)
			return false;
		if (!LsHasNade(WEAPON_HEGRENADE) || IsOnLadder() || IsBlind() || m_isWaitingToTossGrenade || now < m_lsNadeNextAt)
			return true;
		CBasePlayer *seen[MAX_CLIENTS];
		int nSeen = 0;
		LsZpForSide(LS_ZP_HUMAN, [&](CBasePlayer *pHuman) {
			if (nSeen < MAX_CLIENTS && (pHuman->pev->origin - pev->origin).IsLengthLessThan(1100.0f) && IsVisible(pHuman, true))
				seen[nSeen++] = pHuman;
		});
		for (int k = 0; k < nSeen; k++)
		{
			Vector mid(0, 0, 0);
			int bunch = 0;
			for (int j = 0; j < nSeen; j++)
				if ((seen[j]->pev->origin - seen[k]->pev->origin).IsLengthLessThan(260.0f))
				{
					mid = mid + seen[j]->pev->origin;
					bunch++;
				}
			if (bunch < 3)
				continue;
			mid = mid / float(bunch);
			float d = (mid - pev->origin).Length();
			if (d < 300.0f || d > 1000.0f)
				continue;
			Vector aim, burst;
			if (LsPlanThrow(WEAPON_HEGRENADE, mid, 200.0f, &aim, &burst))
			{
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(3.0f, 5.0f));
				LsWhy("zp: infection bomb into the bunch");
				if (cv_bot_ls_trace.value > 0.0f)
				{
					extern void LsTraceLine(const char *line);
					char line[96];
					Q_snprintf(line, sizeof(line), "#zab,%.2f,%d,infbomb,%.0f", now, entindex(), d);
					LsTraceLine(line);
				}
				return true;
			}
			m_lsNadeNextAt = now + RANDOM_FLOAT(0.8f, 1.5f);
			break;
		}
		// (and no other throw of it: the stock throw would spend it on whoever's in front)
		return true;
	}
	// (one out it isn't throwing: away again)
	if (IsUsingGrenade() && !m_isWaitingToTossGrenade)
	{
		EquipBestWeapon(MUST_EQUIP);
		return true;
	}
	float now = gpGlobals->time;
	int me = entindex();
	const LsZpGroup *grpc = nullptr;
	const LsZpSpot *spot = LsZpSpotOf(me, &grpc);
	if (!spot || !m_lsZpHolding || IsOnLadder() || IsBlind() || IsActiveWeaponReloading() || m_isWaitingToTossGrenade || now < m_lsNadeNextAt)
		return true;
	LsZpGroup *grp = const_cast<LsZpGroup *>(grpc);
	bool frost = LsHasNade(WEAPON_FLASHBANG), fire = LsHasNade(WEAPON_HEGRENADE), flare = LsHasNade(WEAPON_SMOKEGRENADE);
	if (!frost && !fire && !flare)
		return true;
	float skill = LsSkill();
	// (how quick on it: a moment to see and decide, the newer ones slower and less often)
	if (RANDOM_FLOAT(0.0f, 1.0f) > 0.35f + 0.55f * skill)
		return true;

	CBasePlayer *seen[MAX_CLIENTS];
	int nSeen = 0;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		if (nSeen < MAX_CLIENTS && (pZombie->pev->origin - pev->origin).IsLengthLessThan(1200.0f) && IsVisible(pZombie, true))
			seen[nSeen++] = pZombie;
	});

	// a frost: the first at the way in, one inside, or one that just leapt at it
	if (frost && nSeen && now - grp->frostAt > 3.5f)
	{
		CBasePlayer *pFirst = nullptr;
		float first = 1.0e9f;
		for (int k = 0; k < nSeen; k++)
		{
			CBasePlayer *pZombie = seen[k];
			float d = (pZombie->pev->origin - pev->origin).Length();
			bool leapt = pZombie->entindex() == m_lsZpLeaper && now - m_lsZpLeaperAt < 1.5f;
			// (a throw takes over a second with the gun down: not at one that'll be on it first)
			if (d < (leapt ? 300.0f : 450.0f) || d > 950.0f)
				continue;
			bool atWay = LsZpDist2D(pZombie->pev->origin, spot->at) < grp->r;
			for (int l = 0; l < spot->lanes && !atWay; l++)
				atWay = LsZpDist2D(pZombie->pev->origin, spot->lane[l]) < 220.0f;
			// (or just running in at the camp, whichever way it comes: a frost isn't saved for
			// the doorway - most of the humans who were bitten still had theirs)
			Vector vel = pZombie->pev->velocity;
			bool coming = DotProduct(Vector(vel.x, vel.y, 0.0f), LsZpDir2D(pZombie->pev->origin, pev->origin)) > 120.0f;
			if ((atWay || leapt || coming) && d < first)
			{
				first = d;
				pFirst = pZombie;
			}
		}
		if (pFirst)
		{
			// (where it'll be when the frost goes off: on its way in, short of here)
			Vector vel = pFirst->pev->velocity;
			vel.z = 0.0f;
			Vector target = pFirst->pev->origin + vel * 0.6f;
			if (LsZpDist2D(target, pev->origin) < 150.0f)
				target = (pFirst->pev->origin + pev->origin) * 0.5f;
			Vector aim, burst;
			if (LsPlanThrow(WEAPON_FLASHBANG, target, 200.0f, &aim, &burst))
			{
				grp->frostAt = now;
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_FLASHBANG, aim, RANDOM_FLOAT(1.5f, 2.5f));
				LsWhy("zp: frost at the way in");
				return true;
			}
			// (no throw from here: not worked out again straight away)
			m_lsNadeNextAt = now + RANDOM_FLOAT(0.8f, 1.5f);
		}
	}

	// a fire grenade: two or more bunched up (frozen ones stay put for it) - or the first one
	// running in when there's no frost to hand (it burns and slows them)
	if (fire && nSeen == 1 && (!frost || now - grp->frostAt < 3.0f) && now - grp->fireAt > 6.0f)
	{
		CBasePlayer *pZombie = seen[0];
		float d = (pZombie->pev->origin - pev->origin).Length();
		Vector vel = pZombie->pev->velocity;
		bool coming = DotProduct(Vector(vel.x, vel.y, 0.0f), LsZpDir2D(pZombie->pev->origin, pev->origin)) > 120.0f;
		Vector aim, burst;
		if (coming && d > 480.0f && d < 900.0f && LsPlanThrow(WEAPON_HEGRENADE, pZombie->pev->origin + Vector(vel.x, vel.y, 0.0f) * 0.6f, 220.0f, &aim, &burst))
		{
			grp->fireAt = now;
			m_lsNadeBurst = burst;
			LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(1.0f, 2.0f));
			LsWhy("zp: fire at the one running in");
			return true;
		}
	}
	if (fire && nSeen >= 2 && now - grp->fireAt > 4.0f)
	{
		for (int k = 0; k < nSeen; k++)
		{
			Vector mid(0, 0, 0);
			int bunch = 0;
			for (int j = 0; j < nSeen; j++)
				if ((seen[j]->pev->origin - seen[k]->pev->origin).IsLengthLessThan(220.0f))
				{
					mid = mid + seen[j]->pev->origin;
					bunch++;
				}
			if (bunch < 2)
				continue;
			mid = mid / float(bunch);
			float d = (mid - pev->origin).Length();
			if (d < 480.0f || d > 1000.0f)
				continue;
			Vector aim, burst;
			if (LsPlanThrow(WEAPON_HEGRENADE, mid, 220.0f, &aim, &burst))
			{
				grp->fireAt = now;
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_HEGRENADE, aim, RANDOM_FLOAT(1.0f, 2.0f));
				LsWhy("zp: fire on the bunch");
				return true;
			}
			m_lsNadeNextAt = now + RANDOM_FLOAT(0.8f, 1.5f);
			break;
		}
	}

	// a flare out along its way in, on a dark map, while it's quiet
	if (flare && !nSeen && GetTimeSinceLastSawEnemy() > 3.0f && now - grp->flareAt > 40.0f && m_lsZpLane >= 0 && m_lsZpLane < spot->lanes)
	{
		const char *light = CVAR_GET_STRING("zp_lighting");
		bool dark = light && light[0] >= 'a' && light[0] <= 'h' && light[1] == '\0';
		if (dark)
		{
			const Vector &way = spot->lane[m_lsZpLane];
			Vector target = LsZpOnMesh(way + LsZpDir2D(spot->at, way) * 250.0f);
			Vector aim, burst;
			grp->flareAt = now;
			if (LsPlanThrow(WEAPON_SMOKEGRENADE, target, 250.0f, &aim, &burst))
			{
				m_lsNadeBurst = burst;
				LsNadeStart(WEAPON_SMOKEGRENADE, aim, RANDOM_FLOAT(2.0f, 4.0f));
				LsWhy("zp: a flare on my way in");
			}
		}
	}
	return true;
}

// The last human: somewhere far from the zombies that it can get to before them, and on again when
// they come near
bool CCSBot::LsZpHideTick()
{
	float now = gpGlobals->time;
	if (IsAttacking())
	{
		CBasePlayer *pEnemy = GetEnemy();
		if (pEnemy && (pEnemy->pev->origin - pev->origin).IsLengthLessThan(400.0f))
			return false;
	}
	float nearest = 1.0e9f;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		nearest = Q_min(nearest, float((pZombie->pev->origin - pev->origin).Length()));
	});
	bool pressed = nearest < 700.0f && IsAtHidingSpot();
	if (now < m_lsZpHideAt && !pressed)
		return false;
	m_lsZpHideAt = now + RANDOM_FLOAT(6.0f, 10.0f);
	if (nearest > 1500.0f && IsHiding())
		return false;
	if (IsOnLadder() || !m_repathTimer.IsElapsed())
		return false;
	Vector best;
	float bestScore = -1.0e9f;
	bool found = false;
	for (auto area : TheNavAreaList)
	{
		const Vector *c = area->GetCenter();
		float dc = LsZpDist2D(*c, pev->origin);
		if (dc > 2500.0f || dc < 300.0f)
			continue;
		for (auto spot : *area->GetHidingSpotList())
		{
			const Vector &at = *spot->GetPosition();
			float mine = (at - pev->origin).Length();
			float theirs = 1.0e9f;
			LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
				theirs = Q_min(theirs, float((pZombie->pev->origin - at).Length()));
			});
			// (they'd be there first)
			if (theirs < 0.8f * mine)
				continue;
			float score = Q_min(theirs, 2000.0f) - 0.4f * mine + (spot->HasGoodCover() ? 150.0f : 0.0f);
			if (score > bestScore)
			{
				bestScore = score;
				best = at;
				found = true;
			}
		}
	}
	if (!found)
		return false;
	Hide(&best, RANDOM_FLOAT(8.0f, 14.0f), false);
	ForceRun(3.0f);
	LsWhy("zp: the last human: hiding");
	return true;
}

// How far it keeps from a zombie it's shooting: by its gun (a shotgun lets them close, a sniper
// rifle doesn't), more reloading or low on ammo, more with several coming or a nemesis; a survivor
// or sniper stands its ground more
float CCSBot::LsZpKeep(CBasePlayer *pEnemy)
{
	if (!s_zpOn || !pEnemy || LsZpZombie() || LsZpSide(pEnemy->entindex()) != LS_ZP_ZOMBIE || IsUsingKnife() || IsUsingGrenade())
		return 0.0f;
	// (by the gun, as campers keep it: a shotgun lets them closer, a sniper rifle not at all;
	// more with more of them coming, more reloading or low in the clip)
	float keep = IsUsingShotgun() ? 350.0f : IsUsingSniperRifle() ? 600.0f : IsUsingPistol() ? 380.0f : 400.0f;
	int coming = 0;
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		if ((pZombie->pev->origin - pev->origin).IsLengthLessThan(900.0f))
			coming++;
	});
	if (coming >= 6)
		keep += 120.0f;
	else if (coming >= 3)
		keep += 70.0f;
	float clip = GetActiveWeaponAmmoRatio();
	if (IsActiveWeaponReloading())
		keep *= 1.5f;
	else if (clip < 0.2f)
		keep *= 1.6f;
	else if (clip < 0.4f)
		keep *= 1.4f;
	else if (clip < 0.6f)
		keep *= 1.2f;
	if (LsZpBoss(pEnemy->entindex()))
		keep += 150.0f;
	// (one leaping at it: shot in the air, then a step back as it lands - and a frost, LsZpNades)
	Vector vel = pEnemy->pev->velocity;
	if (!(pEnemy->pev->flags & FL_ONGROUND) && vel.Length2D() > 350.0f && IsEnemyVisible()
		&& DotProduct(LsZpDir2D(Vector(0, 0, 0), vel), LsZpDir2D(pEnemy->pev->origin, pev->origin)) > 0.7f)
	{
		m_lsZpLeaper = pEnemy->entindex();
		m_lsZpLeaperAt = gpGlobals->time;
	}
	if (m_lsZpLeaper == pEnemy->entindex() && gpGlobals->time - m_lsZpLeaperAt < 1.2f)
		keep += 200.0f;
	keep *= 0.85f + 0.3f * (1.0f - LsAggro());
	// (Zombie Escape: a zombie with thousands of health isn't shot dead, only pushed back - kept
	// further off, the knockback has room to work)
	if (LsZeOn())
		keep *= 1.6f;
	if (LsZpHero(entindex()))
		keep *= 0.5f;
	return keep;
}

// A step that way is open floor: no wall, no drop, no other zombie there (backing into one)
static bool LsZpStepClear(CCSBot *me, const Vector &dir)
{
	Vector to = me->pev->origin + dir * 70.0f;
	TraceResult tr;
	UTIL_TraceHull(me->pev->origin, to, ignore_monsters, head_hull, ENT(me->pev), &tr);
	if (tr.flFraction < 1.0f)
		return false;
	bool zombie = false;
	CBasePlayer *pEnemy = me->GetEnemy();
	LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
		if (pZombie != pEnemy && (pZombie->pev->origin - to).IsLengthLessThan(220.0f))
			zombie = true;
	});
	if (zombie)
		return false;
	CNavArea *area = TheNavAreaGrid.GetNavArea(&to);
	return area && area->GetZ(&to) > me->GetFeetZ() - 40.0f;
}

// Backing off from a zombie while shooting it (it faces them: back is away), with a sidestep now
// and then; a wall or a drop behind, sideways instead. Holding a holdout it stays in it: with the
// zombie still outside, back but not out of the spot; with one inside, back along the spot's
// fallback - the way out furthest from the zombies, a drop they can't climb the best - and from
// there on to the next holdout when this one falls. Never a turn of its back on it
bool CCSBot::LsZpBackOff(CBasePlayer *pEnemy)
{
	float now = gpGlobals->time;
	Vector away = LsZpDir2D(pEnemy->pev->origin, pev->origin);
	Vector left(away.y, -away.x, 0.0f);	// (its left, facing them)
	Run();
	if (now >= m_lsZpSideStepUntil)
	{
		m_lsZpSideStepUntil = now + RANDOM_FLOAT(0.7f, 1.3f);
		m_lsZpSideLeft = RANDOM_FLOAT(0.0f, 1.0f) < 0.5f;
	}
	bool step = RANDOM_FLOAT(0.0f, 1.0f) < 0.35f;

	// (which way it wants to go, holding a spot: back, or along the fallback)
	const LsZpGroup *grp = nullptr;
	const LsZpSpot *spot = m_lsZpHolding ? LsZpSpotOf(entindex(), &grp) : nullptr;
	if (spot)
	{
		Vector want = away;
		float mine = LsZpDist2D(pev->origin, spot->at);
		if (LsZpDist2D(pEnemy->pev->origin, spot->at) < 0.8f * grp->r)
		{
			Vector fallback;
			float bestScore = -1.0e9f;
			auto consider = [&](const Vector &way, float bonus) {
				float theirs = 1.0e9f;
				LsZpForSide(LS_ZP_ZOMBIE, [&](CBasePlayer *pZombie) {
					theirs = Q_min(theirs, float((pZombie->pev->origin - way).Length()));
				});
				float score = Q_min(theirs, 1500.0f) + bonus - 0.3f * (way - pev->origin).Length();
				if (score > bestScore)
				{
					bestScore = score;
					fallback = way;
				}
			};
			for (int k = 0; k < spot->outs; k++)
				consider(spot->out[k], 300.0f);
			for (int k = 0; k < spot->lanes; k++)
				consider(spot->lane[k], 0.0f);
			// (the group backs up the same way, together - one picks it, the rest follow it a
			// second; the next pick may change it as they come)
			LsZpGroup *g = const_cast<LsZpGroup *>(grp);
			if (gpGlobals->time - g->fallbackAt < 1.5f)
				fallback = g->fallback, bestScore = 0.0f;
			else if (bestScore > -1.0e9f)
			{
				g->fallback = fallback;
				g->fallbackAt = gpGlobals->time;
			}
			if (bestScore > -1.0e9f)
				want = LsZpDir2D(pev->origin, fallback);
		}
		else if (mine > 0.6f * grp->r)
		{
			// (near the edge of the spot: back toward the middle, not out of it)
			float pull = Q_min(1.0f, (mine - 0.6f * grp->r) / (0.6f * grp->r));
			Vector in = LsZpDir2D(pev->origin, spot->at);
			want = LsZpDir2D(Vector(0, 0, 0), away * (1.0f - pull) + in * (pull + 0.01f));
		}
		// (as keys, still facing it: back, a side, or both - never a step at it)
		float back = DotProduct(want, away), side = DotProduct(want, left);
		bool moved = false;
		if (back > 0.3f && LsZpStepClear(this, away))
		{
			MoveBackward();
			moved = true;
		}
		if (side > 0.3f && LsZpStepClear(this, left))
		{
			StrafeLeft();
			moved = true;
		}
		else if (side < -0.3f && LsZpStepClear(this, -left))
		{
			StrafeRight();
			moved = true;
		}
		if (moved)
			return true;
	}

	if (LsZpStepClear(this, away))
	{
		MoveBackward();
		if (step && LsZpStepClear(this, m_lsZpSideLeft ? left : -left))
		{
			if (m_lsZpSideLeft)
				StrafeLeft();
			else
				StrafeRight();
		}
		return true;
	}
	if (LsZpStepClear(this, left))
	{
		StrafeLeft();
		return true;
	}
	if (LsZpStepClear(this, -left))
	{
		StrafeRight();
		return true;
	}
	return false;
}
