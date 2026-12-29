/*
*
*   Loner-Strike additions to the CZ bots: where the ones with a scoped rifle snipe from.
*
*   The stock way took any of the nav's sniper spots within 2000 units at random - nearly every spot on
*   a big open map is one - and without a bomb or hostages to guard took one only one time in ten; the rest
*   of the time they walked out into the open together. Here:
*
*     - a spot looks (crouched, as they sit there) at where this side has seen enemies, and down long ways
*     - with cover a step to the side of it, not out in the middle of the floor
*     - nobody else on the team at it, on the way to it or close by: it's claimed as it's picked
*     - after a fight from it, somewhere else near; and a spot nobody showed up at is left for a hunt, so a
*       round doesn't end with both teams lying in wait
*     - a spot marked "sniper" in the map's hints counts for more
*
*   bot_ls_snipe 1   0: the stock choice
*
*/

#include "precompiled.h"
#include <vector>
#include <algorithm>
#include <string>

extern cvar_t cv_bot_ls_trace;

cvar_t cv_bot_ls_snipe = { "bot_ls_snipe", "1", 0, 1.0f, nullptr };
// (the opening hold: a sniper on a long line to where the other side walks and holds in the round's first seconds, there
// before them - dust2's mid doors; 0 off, 2 one a side every round - for measuring it)
// (holding an angle scoped: the shot as someone steps into the crosshair; 0 off)
// (off by default: its shots hit 63%, but with it on the snipers got fewer kills - 3.8 a round against 4.3, T opening
// holds 0.17 kills against 0.32 - measured 2026-12-09)
cvar_t cv_bot_ls_snipe_trap = { "bot_ls_snipe_trap", "0", 0, 0.0f, nullptr };
// (a long way off with only an edge of them showing: no shot yet; 0 the shot goes)
cvar_t cv_bot_ls_snipe_edge = { "bot_ls_snipe_edge", "1", 0, 1.0f, nullptr };
// (the CTs' opening hold off the Ts' AWP's line once it's known; 0 stays)
cvar_t cv_bot_ls_snipe_offangle = { "bot_ls_snipe_offangle", "1", 0, 1.0f, nullptr };
cvar_t cv_bot_ls_snipe_open = { "bot_ls_snipe_open", "1", 0, 1.0f, nullptr };
// (running across a long way off, about to be out of view - a gap, a doorway: the shot now rather than waiting for them to
// stop; 0 waits as r13 did - for measuring it)
cvar_t cv_bot_ls_snipe_gap = { "bot_ls_snipe_gap", "1", 0, 1.0f, nullptr };
// (a sniper whose view a hit has knocked lets it settle before the shot; 0 shoots through it, as r13. Off by default: in the
// sniper A/B the view's knock at the shot was 0.5 degrees or less on 143 of 144 shots - it never came into it)
cvar_t cv_bot_ls_snipe_flinch = { "bot_ls_snipe_flinch", "0", 0, 0.0f, nullptr };

namespace
{
const float APART = 260.0f;			// snipers of a side keep this far from each other's spots
const int SEEN_MAX = 64;
const int VIEW_POINTS = 26;				// places a spot is judged by

struct Seen
{
	Vector at[SEEN_MAX];
	int n = 0, next = 0;
};
Seen s_seen[2];
char s_map[64] = "";

struct Claim
{
	Vector spot;
	float until = 0.0f;
	bool stand = false;				// over a sill: sat down it sees nothing
	Vector last;					// the one before: not straight back to it
	float lastAt = -999.0f;
	float seenAt = 0.0f;			// next note of where an enemy is
	float wentAt = 0.0f;
	float holdSince = 0.0f, holdLast = -999.0f;	// a shot waited for
	int peek = 0;					// after a shot: 1 out of sight, 2 back for another look, -1 stays put
	float peekAt = -999.0f;			// ...last thought about then
	float peekFrom = 0.0f;			// ...back from then
	Vector pinAt;					// (unstack: where it was a moment ago, and since when it hasn't left there)
	float pinSince = -1.0f;
	Vector unTo;					// (unstack: the way out it's taking with its keys, till unUntil; how; since; last hop)
	float unUntil = 0.0f;
	int unKind = 0;
	float unSince = -1.0f;
	float unHopAt = 0.0f;
	float tpWaitSince = -1.0f;		// (waiting off a teleport whose landing spot someone's standing on, since)
	float tpNoWaitUntil = 0.0f;		// (waited its 3 s at a teleport: goes through, no more waiting there till then)
	Vector hide, home;
	bool hideDuck = false;
	float clockAt = 0.0f;
	Vector lane[5];					// where someone could come into view, from where it's sat
	float laneWeight[5];
	int lanes = 0;
	Vector laneFrom;
	float lanesAt = -999.0f, lookAt = 0.0f;
	float badSince = 0.0f;			// scoped on nothing since then
	float pressAt = 0.0f, noScope = 0.0f;
	bool opening = false;			// on the opening hold (LsOpeningTick)
	float openUntil = 0.0f;
	float openFrags = 0.0f;
	float resumeAt = 0.0f;
	int openRound = -1;
	Vector openLane[3];
	float openEta[3];				// ...when they'd cross each, round time
	int openLanes = 0;
	bool openThere = false;
	int openClip = -1, openGun = 0;	// (a shot from it: the clip goes down - for the trace)
	int openFoe = 0;				// ...who it was after, last think, their health then, and how much of them was in view
	float openFoeHp = 0.0f;
	int openFoeSeen = 0;
	bool openMoved = false;			// moved off the line of their AWP this round
	bool openTried = false;			// ...or looked for somewhere to (once a round)
	int trapFoe = 0;				// holding an angle scoped: the one about to cross the crosshair, and whether it's ready
	bool trapReady = false;			// ...for them (decided once each time someone comes up to it)
	int trapShotAt = 0;				// (for the trace: the one a trap shot went at, their health then, when)
	float trapShotHp = 0.0f, trapShotTime = 0.0f;
	float openScopeUp = -1.0f;		// ...scoped since then (-1 not)
	float openAtSpot = 0.0f, openScoped = 0.0f;	// ...time on the spot, and of it scoped
	Vector lastPos;					// (a teleport: a jump between thinks)
	int lastLife = -1;
	float arriveUntil = 0.0f;		// just put down by a teleport: a step off the landing spot, toward somewhere free
	Vector stepTo;
	float inSince = 0.0f;			// inside another player since then
	int round = -1;
};
Claim s_claim[MAX_CLIENTS + 1];

void MapCheck()
{
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)))
	{
		Q_strlcpy(s_map, STRING(gpGlobals->mapname));
		s_seen[0] = s_seen[1] = Seen();
		for (Claim &c : s_claim)
			c = Claim();
	}
}

struct Spots
{
	CCSBot *me;
	Vector from;
	float range;
	std::vector<const HidingSpot *> list;

	bool operator()(CNavArea *area)
	{
		for (const HidingSpot *spot : *area->GetHidingSpotList())
		{
			if (!(spot->GetFlags() & (HidingSpot::IN_COVER | HidingSpot::GOOD_SNIPER_SPOT | HidingSpot::IDEAL_SNIPER_SPOT)))
				continue;
			if ((*spot->GetPosition() - from).IsLengthGreaterThan(range) || LsHintSpotWrongSide(me, spot))
				continue;
			list.push_back(spot);
		}
		return list.size() < 400;
	}
};

// Inside a trigger_hurt that's on and hurts (a body's width round it): no place to step to - fun_allinone has one a
// step from two of its teleport landings
bool InHurt(const Vector &p)
{
	CBaseEntity *pEnt = nullptr;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "trigger_hurt")) != nullptr)
	{
		if (pEnt->pev->dmg <= 0.0f || pEnt->pev->solid == SOLID_NOT)
			continue;
		const Vector &lo = pEnt->pev->absmin, &hi = pEnt->pev->absmax;
		if (p.x > lo.x - 20.0f && p.x < hi.x + 20.0f && p.y > lo.y - 20.0f && p.y < hi.y + 20.0f && p.z > lo.z - 40.0f && p.z < hi.z + 40.0f)
			return true;
	}
	return false;
}

bool Clear(const Vector &a, const Vector &b)
{
	TraceResult tr;
	UTIL_TraceLine(a, b, ignore_monsters, ignore_glass, nullptr, &tr);
	return tr.flFraction >= 1.0f && !tr.fStartSolid;
}
}

// How much a scope steadies a bot's shot: none on Easy (nobody new should be picked off from across the map), all of it
// from Normal up; gm_humanbots' bullets go by the same
float LsScopeHelp()
{
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || !TheCSBots())
		return 0.0f;
	int d = int(cv_bot_difficulty.value);
	return d <= 0 ? 0.0f : 1.0f;
}

// ---- the opening hold ----------------------------------------------------------------------------------
// Worked out from the nav once a map, for each side: where the other side walks in its first seconds (its
// spawn to each bomb site and to this side's spawn) and when each bit of that is crossed (how far along, at a
// run), and spots this side can get to before then with a long line to it - a crossing it can only see
// after they've gone by is no use (dust2: the CTs cross to B 4-10 s in; top mid sees the doors, not them, and
// a crawl to the spot got there at 10-14 s). Nothing about where anyone is: only the map

const float OPEN_THEIR_SPEED = 230.0f;		// a run with a rifle or a pistol out
const float OPEN_THEIR_START = 0.8f;		// (a moment to buy and turn)
const float OPEN_MY_SPEED = 215.0f;			// the AWP's run
const float OPEN_MY_START = 1.8f;			// (bought and decided)
const float OPEN_CHEST = 40.0f, OPEN_HEAD = 58.0f;		// above the floor
const float OPEN_EYE = 53.0f, OPEN_EYE_DUCK = 30.0f;
const float OPEN_WINDOW = 10.0f;			// a way's walked by the side over about this long after the first of them
const float OPEN_DWELL = 15.0f;				// ...and a spot they hold, held about this long

struct Opening
{
	char map[64] = "";
	bool built[2] = { false, false };
	std::vector<Vector> spot[2];		// where it's held from
	std::vector<Vector> lane[2];		// ...and what it watches (three per spot)
	std::vector<float> eta[2];			// ...when they'd cross there (round time)
	std::vector<float> score[2];
	std::vector<char> stand[2];			// ...on its feet: sat down it sees less
	std::string note[2];
	std::vector<Vector> crossAt[2];		// where the other side walks early (feet), for moving off an angle
	Vector awpAt[2];					// where the other side's AWP held its opening line, once known (a round it was seen)
	bool awpKnown[2] = { false, false };
};
static Opening s_open;
static int s_openRound[2] = { -1, -1 }, s_openCount[2] = { 0, 0 };

static Vector LsSpawnMid(const char *cls, bool *ok)
{
	Vector sum(0, 0, 0);
	int n = 0;
	CBaseEntity *p = nullptr;
	while ((p = UTIL_FindEntityByClassname(p, cls)) != nullptr)
	{
		sum = sum + p->pev->origin;
		n++;
	}
	*ok = n > 0;
	return n ? sum / float(n) : sum;
}

namespace
{
struct OpenCross { Vector feet; float eta; float weight; float window; };
struct OpenFound { std::vector<Vector> spot, lane, crossAt; std::vector<float> eta, score, myEta; std::vector<char> stand; std::string note; };
struct OpenSeen { int k; float part; };		// a crossing, and how much of them: 1 the chest, 0.5 the head only
// How much of someone on a crossing point it sees from an eye: 1 the chest, 0.5 just the head, 0 none
float OpenSees(const Vector &eye, const OpenCross &x)
{
	if (Clear(eye, x.feet + Vector(0, 0, OPEN_CHEST)))
		return 1.0f;
	return Clear(eye, x.feet + Vector(0, 0, OPEN_HEAD)) ? 0.5f : 0.0f;
}
}

// (holds: where the other side would hold from, and from when - a spot they sit at stays in view a while)
static void LsOpeningFind(int side, const std::vector<OpenCross> *holds, OpenFound &out)
{
	bool okMine, okTheirs;
	Vector mine = LsSpawnMid(side ? "info_player_start" : "info_player_deathmatch", &okMine);
	Vector theirs = LsSpawnMid(side ? "info_player_deathmatch" : "info_player_start", &okTheirs);
	CNavArea *from = okTheirs ? TheNavAreaGrid.GetNearestNavArea(&theirs) : nullptr;
	CNavArea *home = okMine ? TheNavAreaGrid.GetNearestNavArea(&mine) : nullptr;
	if (!home || !from)
		return;
	// where they walk early, and when: their spawn to each bomb site (most go to one) and to this side's spawn
	struct Goal { Vector at; float weight; };
	std::vector<Goal> goals;
	goals.push_back({ mine, 0.5f });
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
		goals.push_back({ TheCSBots()->GetZone(z)->m_center, 1.0f });
	std::vector<OpenCross> cross;
	for (const Goal &g : goals)
	{
		CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&g.at);
		ShortestPathCost cost;
		if (!to || !NavAreaBuildPath(from, to, nullptr, cost))
			continue;
		// (the way in order, measured on the floor: the path cost has crouch and jump penalties in it)
		std::vector<CNavArea *> way;
		for (CNavArea *a = to; a && way.size() < 512; a = a->GetParent())
			way.push_back(a);
		std::reverse(way.begin(), way.end());
		float along = 0.0f;
		// (every 80 units along the way, not only area middles: a doorway is a couple of small areas)
		for (size_t w = 1; w < way.size() && along < 3200.0f; w++)
		{
			Vector p0 = *way[w - 1]->GetCenter(), p1 = *way[w]->GetCenter();
			float len = float((p1 - p0).Length());
			for (float u = 0.0f; u < len; u += 80.0f)
			{
				float at = along + u;
				if (at < 250.0f || at > 3200.0f)
					continue;
				OpenCross x;
				x.feet = p0 + (p1 - p0) * (u / Q_max(1.0f, len));
				x.eta = OPEN_THEIR_START + at / OPEN_THEIR_SPEED;
				x.weight = g.weight;
				x.window = OPEN_WINDOW;
				bool dup = false;
				for (OpenCross &c : cross)
					if ((c.feet - x.feet).IsLengthLessThan(70.0f))
					{
						// (ways that share a stretch: the first through it, and it counts for both)
						c.eta = Q_min(c.eta, x.eta);
						c.weight = Q_min(c.weight + x.weight, 2.0f);
						dup = true;
						break;
					}
				if (!dup && cross.size() < 500)
					cross.push_back(x);
			}
			along += len;
		}
	}
	if (holds)
		cross.insert(cross.end(), holds->begin(), holds->end());
	if (cross.empty())
		return;
	// spots a short way from its own spawn, and the crossings they see from a long way off in time: there before
	// them, and not long before (a hold's 10-25 s)
	struct Cand { Vector at; float score; float stand; std::vector<OpenSeen> seen; };
	std::vector<Cand> cands;
	auto judge = [&](Cand &c, float myEta, bool keep) {
		c.score = 0.0f;
		c.seen.clear();
		float duck = 0.0f, up = 0.0f;
		Vector eye = c.at + Vector(0, 0, OPEN_EYE), low = c.at + Vector(0, 0, OPEN_EYE_DUCK);
		for (int k = 0; k < int(cross.size()); k++)
		{
			const OpenCross &x = cross[k];
			// (they don't all come by at once: some are slower, some start further off - less of them the later
			// it's there)
			float left = Q_min(1.0f, (x.eta + x.window - (myEta + 0.5f)) / x.window);
			if (left <= 0.0f || x.eta > myEta + 18.0f)
				continue;
			float d = float((x.feet - c.at).Length());
			if (d < 700.0f || d > 4000.0f)
				continue;
			float part = OpenSees(eye, x);
			if (part <= 0.0f)
				continue;
			float worth = left * x.weight * part * (0.5f + 0.5f * Q_min(d, 2500.0f) / 2500.0f);
			c.score += worth;
			up += worth;
			if (OpenSees(low, x) >= part)
				duck += worth;
			if (keep && c.seen.size() < 64)
				c.seen.push_back({ k, part });
		}
		// (sat down it sees most of it: it sits; else it stands for it)
		c.stand = duck < 0.8f * up ? 1.0f : 0.0f;
	};
	int step = Q_max(1, int(TheNavAreaList.size()) / 1500), k = 0;
	for (CNavArea *a : TheNavAreaList)
	{
		if (k++ % step || (a->GetAttributes() & NAV_CROUCH))
			continue;
		Vector at = *a->GetCenter();
		float straight = float((at - mine).Length2D());
		if (straight > 1800.0f || a->GetSizeX() < 24.0f || a->GetSizeY() < 24.0f)
			continue;
		Cand c;
		c.at = at;
		// (a guess at the walk for now: a straight line's a bit short of it)
		judge(c, OPEN_MY_START + 1.1f * straight / OPEN_MY_SPEED, false);
		if (c.score <= 0.0f)
			continue;
		// (and not stood out in its own spawn's open: something beside it)
		Vector eye = at + Vector(0, 0, OPEN_EYE);
		int open = 0;
		for (int q = 0; q < 8; q++)
			open += Clear(eye, eye + Vector(BotCOS(q * 45.0f), BotSIN(q * 45.0f), 0.0f) * 120.0f) ? 1 : 0;
		if (open >= 8)
			c.score *= 0.7f;
		cands.push_back(c);
	}
	// the best few, apart, judged again by the real walk there
	std::sort(cands.begin(), cands.end(), [](const Cand &x, const Cand &y) { return x.score > y.score; });
	int tried = 0;
	float best = 0.0f;
	for (Cand &c : cands)
	{
		if (out.spot.size() >= 3 || c.score < 1.0f || tried >= 40)
			break;
		bool near = false;
		for (const Vector &o : out.spot)
			near = near || (o - c.at).IsLengthLessThan(300.0f);
		if (near)
			continue;
		tried++;
		ShortestPathCost cost;
		CNavArea *at = TheNavAreaGrid.GetNearestNavArea(&c.at);
		float walk = at ? NavAreaTravelDistance(home, at, cost) : -1.0f;
		if (walk < 0.0f || walk > 2200.0f)
			continue;
		float myEta = OPEN_MY_START + walk / OPEN_MY_SPEED;
		judge(c, myEta, true);
		if (c.score < 1.0f || c.seen.empty() || (!out.spot.empty() && c.score < 0.4f * best))
			continue;
		best = Q_max(best, c.score);
		// what it watches: the three ways (14 degrees apart) with the most in view, each looked down at the
		// time they'd come by
		struct Way { Vector at; float eta, weight; };
		std::vector<Way> ways;
		for (const OpenSeen &o : c.seen)
		{
			const OpenCross &x = cross[o.k];
			Vector to = x.feet - c.at;
			float yaw = atan2f(float(to.y), float(to.x)) * 57.2958f;
			bool merged = false;
			for (Way &w : ways)
			{
				Vector wt = w.at - c.at;
				float off = float(fmod(atan2f(float(wt.y), float(wt.x)) * 57.2958f - yaw + 540.0f, 360.0f)) - 180.0f;
				if (Q_fabs(off) < 14.0f)
				{
					w.weight += x.weight * o.part;
					// (the first they'd come by)
					if (x.eta < w.eta)
					{
						w.eta = x.eta;
						w.at = x.feet + Vector(0, 0, o.part >= 1.0f ? OPEN_CHEST : OPEN_HEAD);
					}
					merged = true;
					break;
				}
			}
			if (!merged)
				ways.push_back({ x.feet + Vector(0, 0, o.part >= 1.0f ? OPEN_CHEST : OPEN_HEAD), x.eta, x.weight * o.part });
		}
		std::sort(ways.begin(), ways.end(), [](const Way &x, const Way &y) { return x.weight > y.weight; });
		while (ways.size() < 3)
			ways.push_back(ways[0]);
		out.spot.push_back(c.at);
		out.score.push_back(c.score);
		out.myEta.push_back(myEta);
		out.stand.push_back(c.stand > 0.0f ? 1 : 0);
		for (int q = 0; q < 3; q++)
		{
			out.lane.push_back(ways[q].at);
			out.eta.push_back(ways[q].eta);
		}
	}
	for (const OpenCross &x : cross)
		out.crossAt.push_back(x.feet);
	out.note = UTIL_VarArgs("%d crossing points, %d places see some in time, best %.1f, %d spots", int(cross.size()), int(cands.size()), cands.empty() ? 0.0f : cands[0].score, int(out.spot.size()));
}

static void LsOpeningBuild(int side)
{
	LS_PROF("LsOpeningBuild");
	s_open.built[side] = true;
	// where the other side would hold from first (worked out the same way, from the ways this side walks), then
	// this side's: their holds are where some of them will be, not just going by - dust2's CTs in the mid doors'
	// corridor 5-25 s into most rounds
	OpenFound theirs, mine;
	LsOpeningFind(1 - side, nullptr, theirs);
	std::vector<OpenCross> holds;
	for (size_t q = 0; q < theirs.spot.size(); q++)
		holds.push_back({ theirs.spot[q], theirs.myEta[q], 1.5f, OPEN_DWELL });
	LsOpeningFind(side, &holds, mine);
	s_open.spot[side] = mine.spot;
	s_open.lane[side] = mine.lane;
	s_open.eta[side] = mine.eta;
	s_open.score[side] = mine.score;
	s_open.stand[side] = mine.stand;
	s_open.crossAt[side] = mine.crossAt;
	s_open.note[side] = mine.note + UTIL_VarArgs(", %d of theirs", int(holds.size()));
	if (cv_bot_ls_trace.value > 0.0f)
	{
		CONSOLE_ECHO("ls_snipe: opening %s: %s\n", side ? "CT" : "T", s_open.note[side].c_str());
		for (size_t q = 0; q < s_open.spot[side].size(); q++)
			CONSOLE_ECHO("ls_snipe: opening %s %d at %.0f %.0f %.0f score %.1f %s; lanes %.0f %.0f at %.1f s, %.0f %.0f at %.1f s, %.0f %.0f at %.1f s\n", side ? "CT" : "T", int(q),
				s_open.spot[side][q].x, s_open.spot[side][q].y, s_open.spot[side][q].z, s_open.score[side][q], s_open.stand[side][q] ? "standing" : "sat",
				s_open.lane[side][q * 3].x, s_open.lane[side][q * 3].y, s_open.eta[side][q * 3], s_open.lane[side][q * 3 + 1].x, s_open.lane[side][q * 3 + 1].y, s_open.eta[side][q * 3 + 1],
				s_open.lane[side][q * 3 + 2].x, s_open.lane[side][q * 3 + 2].y, s_open.eta[side][q * 3 + 2]);
	}
}

// Someone with a sniper rifle out
static bool LsHoldsSniper(CBasePlayer *p)
{
	CBasePlayerItem *w = p ? p->m_pActiveItem : nullptr;
	return w && (w->m_iId == WEAPON_AWP || w->m_iId == WEAPON_SCOUT || w->m_iId == WEAPON_G3SG1 || w->m_iId == WEAPON_SG550);
}

// Their AWP has the line (seen holding it, or a shot from it): off it, as a person would - somewhere near that their
// sniper can't see from there but that still looks at some of the ways the other side walks early; or, nothing like
// that near, back out of its line to wait. True: moving
bool CCSBot::LsOpeningOffAngle(const Vector &threat, const char *how)
{
	Claim &c = s_claim[entindex()];
	c.openTried = true;
	int side = m_iTeam == CT ? 1 : 0;
	const std::vector<Vector> &cross = s_open.crossAt[side];
	Vector base = c.spot;
	CNavArea *from = m_lastKnownArea;
	if (!from)
		return false;
	PathCost cost(this, FASTEST_ROUTE, true);
	Vector best;
	float bestScore = -1.0f;
	int tried = 0;
	for (CNavArea *a : TheNavAreaList)
	{
		Vector at = *a->GetCenter();
		if ((at - base).Make2D().IsLengthGreaterThan(700.0f) || (a->GetAttributes() & NAV_CROUCH) || a->GetSizeX() < 24.0f || a->GetSizeY() < 24.0f)
			continue;
		Vector eye = at + Vector(0, 0, OPEN_EYE), chest = at + Vector(0, 0, OPEN_CHEST), head = at + Vector(0, 0, OPEN_HEAD);
		// (out of its line: neither its chest nor its head in their sniper's view)
		if (Clear(threat, chest) || Clear(threat, head))
			continue;
		if (++tried > 120)
			break;
		float score = 0.0f;
		for (const Vector &x : cross)
		{
			float d = float((x - at).Length());
			if (d < 500.0f || d > 4000.0f)
				continue;
			if (Clear(eye, x + Vector(0, 0, OPEN_CHEST)))
				score += 1.0f;
		}
		// (near is better: less time walking with them about)
		score -= float((at - pev->origin).Length()) / 400.0f;
		if (score > bestScore)
		{
			bestScore = score;
			best = at;
		}
	}
	if (bestScore < 0.0f)
	{
		LsTraceNote(UTIL_VarArgs("opening hold: their AWP (%s), nowhere off its line", how));
		return false;
	}
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&best);
	if (!to || NavAreaTravelDistance(from, to, cost) < 0.0f)
		return false;
	c.openMoved = true;
	c.spot = best;
	c.stand = true;
	c.lanesAt = -999.0f;
	c.openLanes = 0;
	// (watched from there: the ways in it sees, nearest first along them)
	for (size_t k = 0; k < cross.size() && c.openLanes < 3; k++)
	{
		const Vector &x = cross[k];
		if ((x - best).IsLengthLessThan(500.0f) || !Clear(best + Vector(0, 0, OPEN_EYE), x + Vector(0, 0, OPEN_CHEST)))
			continue;
		bool near = false;
		for (int q = 0; q < c.openLanes; q++)
			near = near || (c.openLane[q] - x).IsLengthLessThan(300.0f);
		if (near)
			continue;
		c.openLane[c.openLanes] = x + Vector(0, 0, OPEN_CHEST);
		c.openEta[c.openLanes] = TheCSBots() ? TheCSBots()->GetElapsedRoundTime() : 0.0f;
		c.openLanes++;
	}
	c.openUntil = Q_max(c.openUntil, gpGlobals->time + 12.0f);
	m_repathTimer.Invalidate();
	Hide(&best, c.openUntil - gpGlobals->time, true);
	Hurry(4.0f);
	LsWhy(UTIL_VarArgs("opening hold: their AWP (%s) - off its line to %.0f %.0f, sees %.0f of their ways", how, best.x, best.y, bestScore));
	return true;
}

// The round's first seconds: a sniper on its side's long line to their first crossing, now and then
void CCSBot::LsOpeningTick()
{
	Claim &c = s_claim[entindex()];
	int round = LsRoundSerial();
	// (a kill from it: noted, for the trace)
	if (c.opening && c.openRound == round && pev->frags > c.openFrags)
	{
		c.openFrags = pev->frags;
		LsWhy("opening hold: kill");
	}
	// (their AWP on the line: seen with one, or hit by one - off its line, to where it still sees their ways in)
	// (the CTs' hold: the Ts' AWP at mid is the one taking that fight; theirs stays on its line)
	if (c.opening && c.openRound == round && IsAlive() && !c.openTried && m_iTeam == CT && cv_bot_ls_snipe_offangle.value > 0.0f)
	{
		CBasePlayer *awp = nullptr;
		CBasePlayer *hitBy = GetAttacker();
		if (hitBy && GetTimeSinceAttacked() < 0.5f && hitBy->IsAlive() && LsHoldsSniper(hitBy))
			awp = hitBy;
		else if (m_enemy.IsValid() && IsEnemyVisible() && m_enemy->IsAlive() && LsHoldsSniper(m_enemy))
			awp = m_enemy;
		if (awp)
		{
			int side = m_iTeam == CT ? 1 : 0;
			s_open.awpAt[side] = awp->pev->origin;
			s_open.awpKnown[side] = true;
			LsOpeningOffAngle(awp->pev->origin + awp->pev->view_ofs, "seen");
		}
	}
	// (over: another round, its time's up, or it was hit - the crossing knows it's there; hit by their AWP, it moved
	// off the line instead, above)
	if (c.opening && (c.openRound != round || gpGlobals->time > c.openUntil || c.openUntil > gpGlobals->time + 90.0f || (GetTimeSinceAttacked() < 0.3f && !c.openMoved) || !IsAlive()))
	{
		if (c.opening && c.openRound == round)
		{
			LsWhy(!IsAlive() ? "opening hold: done (dead)" : GetTimeSinceAttacked() < 0.3f ? "opening hold: done (hit)" : "opening hold: done (time)");
			LsTraceNote(UTIL_VarArgs("opening hold: on the spot %.1f s, scoped %.1f s", c.openAtSpot, c.openScoped));
		}
		c.opening = false;
	}
	// (each shot from it: noted, for the trace - at whom and how far)
	if (c.opening && c.openRound == round && cv_bot_ls_trace.value > 0.0f)
	{
		CBasePlayerWeapon *gun = GetActiveWeapon();
		int clip = gun ? gun->m_iClip : -1, id = gun ? gun->m_iId : 0;
		if (clip >= 0 && c.openClip >= 0 && clip < c.openClip && id == c.openGun && IsUsingSniperRifle())
		{
			// (hit: the one it was after lost health since the last think, or died)
			CBaseEntity *foe = c.openFoe ? UTIL_PlayerByIndex(c.openFoe) : nullptr;
			bool hit = foe && (!foe->IsAlive() || foe->pev->health < c.openFoeHp);
			LsWhy(UTIL_VarArgs("opening hold: fired (%s %.0f, %s, %s, %s)", m_enemy.IsValid() && IsEnemyVisible() ? "seen" : "not seen",
				m_enemy.IsValid() ? float((m_enemy->pev->origin - pev->origin).Length()) : 0.0f, (IsUsingScope() || m_bResumeZoom) ? "scoped" : "unscoped",	// (the shot drops the scope till the bolt's back)
				c.openFoeSeen == 2 ? "chest in view" : c.openFoeSeen == 1 ? "head only" : "body hidden", hit ? "hit" : "missed"));
			LsTraceNote(UTIL_VarArgs("opening hold: shot scoped %.1f s, seen %.1f s", c.openScopeUp < 0.0f ? -1.0f : gpGlobals->time - c.openScopeUp, GetTimeSinceAcquiredCurrentEnemy()));
		}
		c.openClip = clip;
		c.openGun = id;
		// (scoped since when, and how much of its time on the spot)
		bool up = IsUsingScope() || m_bResumeZoom;
		if (!up)
			c.openScopeUp = -1.0f;
		else if (c.openScopeUp < 0.0f)
			c.openScopeUp = gpGlobals->time;
		if (c.openThere && (pev->origin - c.spot).Make2D().IsLengthLessThan(60.0f))
		{
			c.openAtSpot += gpGlobals->frametime;
			if (up)
				c.openScoped += gpGlobals->frametime;
		}
		c.openFoe = 0;
		if (m_enemy.IsValid() && m_enemy->IsAlive())
		{
			Vector eye = GetEyePosition(), o = m_enemy->pev->origin;
			c.openFoe = m_enemy->entindex();
			c.openFoeHp = m_enemy->pev->health;
			c.openFoeSeen = Clear(eye, o) ? 2 : Clear(eye, o + Vector(0, 0, 22.0f)) ? 1 : 0;
		}
	}
	// (there: noted, for the trace - when it got there against when they'd come by)
	if (c.opening && c.openRound == round && !c.openThere && (pev->origin - c.spot).Make2D().IsLengthLessThan(40.0f))
	{
		c.openThere = true;
		LsWhy(UTIL_VarArgs("opening hold: there at %.1f s (they'd cross at %.1f s)", TheCSBots() ? TheCSBots()->GetElapsedRoundTime() : 0.0f, c.openEta[0]));
	}
	// (on it, and something else sent it somewhere: back to the spot, once a second)
	if (c.opening && c.openRound == round && !IsAttacking() && gpGlobals->time >= c.resumeAt && gpGlobals->time < c.openUntil - 2.0f)
	{
		const Vector *goal = LsHideGoal();
		if (!goal || (*goal - c.spot).Make2D().IsLengthGreaterThan(100.0f))
		{
			c.resumeAt = gpGlobals->time + 1.0f;
			LsOpeningResume();
		}
	}
	if (cv_bot_ls_snipe.value <= 0.0f || cv_bot_ls_snipe_open.value <= 0.0f || !LsFight() || LsSolo() || !LsTeamGame() || !IsAlive() || c.openRound == round)
		return;
	if (!TheCSBots() || TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEATHMATCH || (CSGameRules() && CSGameRules()->IsFreezePeriod()))
		return;
	float t = TheCSBots()->GetElapsedRoundTime();
	if (t > 14.0f || IsBuying())
		return;
	c.openRound = round;
	if (!IsSniper() || m_iTeam < TERRORIST || m_iTeam > CT)
		return;
	// (a person's order, or the side's plan - Tactics - comes first)
	if (IsCarryingBomb() || LsOrderActive() || LsPuppetActive() || IsAttacking() || IsFollowing() || LsPlanOn())
	{
		LsTraceNote(UTIL_VarArgs("opening: busy (bomb %d order %d puppet %d fight %d follow %d plan %d)", IsCarryingBomb(), LsOrderActive(), LsPuppetActive(), IsAttacking(), IsFollowing(), LsPlanOn()));
		return;
	}
	if (Q_strcmp(s_open.map, STRING(gpGlobals->mapname)))
	{
		Q_strlcpy(s_open.map, STRING(gpGlobals->mapname));
		s_open.built[0] = s_open.built[1] = false;
		s_open.awpKnown[0] = s_open.awpKnown[1] = false;
	}
	int side = m_iTeam == CT ? 1 : 0;
	if (!s_open.built[side])
		LsOpeningBuild(side);
	if (s_open.spot[side].empty())
	{
		LsTraceNote(UTIL_VarArgs("opening: no spot on this map (%s)", s_open.note[side].c_str()));
		return;
	}
	if (s_openRound[side] != round)
	{
		s_openRound[side] = round;
		s_openCount[side] = 0;
	}
	// one most rounds on the T side, fewer on the CTs' (they have sites to get to); a second now and then
	float skill = LsSkill(), aggro = LsAggro();
	float odds = (side ? 0.35f : 0.6f) + 0.25f * skill - 0.3f * (aggro - 0.5f) + (LsStyle() == LS_STYLE_AWPER ? 0.2f : 0.0f);
	if (s_openCount[side] >= 1)
		odds = s_openCount[side] >= 2 ? 0.0f : 0.15f * skill;
	// (bot_ls_snipe_open 2, for measuring it: one a side every round)
	else if (cv_bot_ls_snipe_open.value >= 2.0f)
		odds = 1.0f;
	if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
	{
		LsTraceNote(UTIL_VarArgs("opening: not this round (%.2f)", odds));
		return;
	}
	// a spot nobody else on the side has
	int pick = -1;
	for (size_t q = 0; q < s_open.spot[side].size() && pick < 0; q++)
	{
		bool taken = false;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && p != this && p->IsAlive() && p->m_iTeam == m_iTeam && s_claim[i].opening && (s_claim[i].spot - s_open.spot[side][q]).IsLengthLessThan(200.0f))
				taken = true;
		}
		if (!taken)
			pick = int(q);
	}
	if (pick < 0)
		return;
	Vector spot = s_open.spot[side][pick];
	PathCost cost(this, FASTEST_ROUTE, true);
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&spot);
	float way = m_lastKnownArea && to ? NavAreaTravelDistance(m_lastKnownArea, to, cost) : -1.0f;
	// (too far to be there before the last of them cross: the spot's no use this round)
	float there = t + way / OPEN_MY_SPEED, last = 0.0f;
	for (int q = 0; q < 3; q++)
		last = Q_max(last, s_open.eta[side][pick * 3 + q]);
	if (way < 0.0f || there > last + OPEN_WINDOW - 2.0f)
	{
		LsTraceNote(UTIL_VarArgs("opening: too far (%.0f, there at %.1f s, they'd cross by %.1f s)", way, there, last));
		return;
	}
	s_openCount[side]++;
	c.opening = true;
	c.openThere = false;
	c.openMoved = c.openTried = false;
	c.openAtSpot = c.openScoped = 0.0f;
	c.openScopeUp = -1.0f;
	c.spot = spot;
	c.stand = s_open.stand[side][pick] != 0;
	c.until = gpGlobals->time + 40.0f;
	c.openLanes = 3;
	for (int q = 0; q < 3; q++)
	{
		c.openLane[q] = s_open.lane[side][pick * 3 + q];
		c.openEta[q] = s_open.eta[side][pick * 3 + q];
	}
	c.lanesAt = -999.0f;
	SetTask(MOVE_TO_SNIPER_SPOT);
	Run();
	// (there, then 10-20 s on it as before, or till a while after the last of them'd be by if that's later: some hold
	// a spot of their own, some come late)
	c.openFrags = pev->frags;
	c.openUntil = gpGlobals->time + Q_max(way / OPEN_MY_SPEED + RANDOM_FLOAT(10.0f, 20.0f), last + OPEN_WINDOW - t + RANDOM_FLOAT(0.0f, 5.0f));
	// (a path worked out this same think - the CT perch's - holds the next one back half a second, and a Hide with no
	// path drops to idle: this one goes ahead)
	m_repathTimer.Invalidate();
	Hide(&spot, c.openUntil - gpGlobals->time, true);
	// (in a hurry till it's there: no going quiet near where they could first be, no pauses on the way - it got
	// there 4-8 s late without)
	Hurry(way / OPEN_MY_SPEED + 1.5f);
	// (their AWP held a line onto this spot in an earlier round: somewhere off it from the start)
	if (s_open.awpKnown[side] && side == 1 && cv_bot_ls_snipe_offangle.value > 0.0f)
	{
		Vector threat = s_open.awpAt[side] + Vector(0, 0, 17.0f);
		if (Clear(threat, spot + Vector(0, 0, OPEN_CHEST)) || Clear(threat, spot + Vector(0, 0, OPEN_HEAD)))
			LsOpeningOffAngle(threat, "known from before");
	}
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy(UTIL_VarArgs("opening hold %d at %.0f %.0f there by %.1f s, lanes at %.1f %.1f %.1f s (%s)", pick, spot.x, spot.y, there, c.openEta[0], c.openEta[1], c.openEta[2], s_open.note[side].c_str()));
}

bool CCSBot::LsOpeningOn() const
{
	const Claim &c = s_claim[ENTINDEX(ENT(pev))];
	return c.opening && c.openRound == LsRoundSerial();
}

// Back to the opening hold when something else took it off it (a grenade to get away from, the buy's end, a
// look round): from the idle state. True: on its way back
bool CCSBot::LsOpeningResume()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (!c.opening || c.openRound != LsRoundSerial() || now > c.openUntil - 2.0f || IsCarryingBomb() || LsOrderActive() || LsPlanOn())
	{
		c.opening = false;
		return false;
	}
	SetTask(MOVE_TO_SNIPER_SPOT);
	m_repathTimer.Invalidate();
	Hide(&c.spot, c.openUntil - now, true);
	if (!IsHiding())
	{
		c.opening = false;
		return false;
	}
	if (!c.openThere)
		Hurry(3.0f);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("opening hold: back to it");
	return true;
}

// Where this side has seen enemies (each think)
// ---- ls_snipe holdtest: a still, visible target at mid and long range has to get the shot -------------------------------
// A T bot with an AWP, scoped, and a CT bot standing still in plain view of it, at about 800 units and then about 1400
// (two nav spots that see each other's chest and head, found on the map): the hold-fire rules must let the shot go within
// a moment of the crosshair being on the chest (three shots at each range, the bolt between), and the shot must hit. Both
// are held in place and can't be hurt by anyone else while it runs; the target's health is put back after each shot.
// Run it with mp_freezetime 0 mid-round on a test server: "ls_snipe holdtest", the result in the console (PASS/FAIL)
namespace
{
struct HoldTest
{
	int s = 0, e = 0;				// sniper, target (entindex)
	int stage = -1;					// 0 mid, 1 long, -1 not running
	Vector sAt[2], eAt[2];
	float range[2] = {};
	float shotAt = 0.0f, t0 = 0.0f, firstAt[2] = { -1.0f, -1.0f };
	float readyAt = -1.0f;			// (AWP out, scoped, bolt back, crosshair on the chest: the clock for the shot starts)
	int shots[2] = {}, hits[2] = {}, taken[2] = {};
	float sTake = 0.0f, eTake = 0.0f;
};
HoldTest s_ht;
bool s_htCalling = false;	// (the test's own call to the hold rules; the bot's own shots wait while it runs)

bool HtPair(float lo, float hi, Vector *a, Vector *b)
{
	int n = 0;
	for (CNavArea *x : TheNavAreaList)
	{
		if ((x->GetAttributes() & (NAV_CROUCH | NAV_JUMP)) || x->GetSizeX() < 32.0f || x->GetSizeY() < 32.0f || ++n > 400)
			continue;
		Vector p = *x->GetCenter();
		for (CNavArea *y : TheNavAreaList)
		{
			if ((y->GetAttributes() & (NAV_CROUCH | NAV_JUMP)) || y->GetSizeX() < 32.0f || y->GetSizeY() < 32.0f)
				continue;
			Vector q = *y->GetCenter();
			float d = float((q - p).Length());
			if (d < lo || d > hi || Q_fabs(q.z - p.z) > 120.0f)
				continue;
			Vector eye = p + Vector(0, 0, HalfHumanHeight + 17.0f);
			if (Clear(eye, q + Vector(0, 0, HalfHumanHeight)) && Clear(eye, q + Vector(0, 0, HalfHumanHeight + 22.0f))
				&& Clear(eye, q + Vector(0, 0, HalfHumanHeight - 26.0f)))
			{
				*a = p;
				*b = q;
				return true;
			}
		}
	}
	return false;
}

// Standing upright on the floor under a nav spot, still, on the ground
void HtStand(CBasePlayer *p, const Vector &feet)
{
	if (p->pev->flags & FL_DUCKING)
	{
		p->pev->flags &= ~FL_DUCKING;
		UTIL_SetSize(p->pev, VEC_HULL_MIN, VEC_HULL_MAX);
		p->pev->view_ofs = VEC_VIEW;
	}
	p->pev->button &= ~IN_DUCK;
	TraceResult tr;
	Vector top = feet + Vector(0, 0, HalfHumanHeight + 24.0f), bottom = feet + Vector(0, 0, HalfHumanHeight - 64.0f);
	UTIL_TraceHull(top, bottom, ignore_monsters, human_hull, p->edict(), &tr);
	UTIL_SetOrigin(p->pev, tr.fStartSolid ? feet + Vector(0, 0, HalfHumanHeight) : tr.vecEndPos);
	p->pev->velocity = g_vecZero;
	p->pev->flags |= FL_ONGROUND;
}

void HtEnd(const char *why)
{
	CBasePlayer *S = UTIL_PlayerByIndex(s_ht.s), *E = UTIL_PlayerByIndex(s_ht.e);
	if (S)
		S->pev->takedamage = s_ht.sTake;
	if (E)
	{
		E->pev->takedamage = s_ht.eTake;
		E->pev->health = Q_max(E->pev->health, 100.0f);
	}
	bool pass = !why;
	for (int k = 0; k < 2; k++)
		pass = pass && s_ht.taken[k] == 3 && s_ht.hits[k] == 3;
	CONSOLE_ECHO("ls_snipe holdtest: mid %.0f u: taken %d/3 (first after %.2f s), hit %d/%d; long %.0f u: taken %d/3 (first after %.2f s), hit %d/%d%s%s - %s\n",
		s_ht.range[0], s_ht.taken[0], s_ht.firstAt[0], s_ht.hits[0], s_ht.shots[0], s_ht.range[1], s_ht.taken[1], s_ht.firstAt[1], s_ht.hits[1], s_ht.shots[1],
		why ? ": " : "", why ? why : "", pass ? "PASS" : "FAIL");
	s_ht.stage = -1;
}
} // namespace

void LsSnipeCommand()
{
	const char *what = CMD_ARGC() > 1 ? CMD_ARGV(1) : "";
	if (!FStrEq(what, "holdtest"))
	{
		CONSOLE_ECHO("ls_snipe holdtest: a still, visible target at mid and long range has to get the shot (mp_freezetime 0, mid-round)\n");
		return;
	}
	if (s_ht.stage >= 0)
	{
		CONSOLE_ECHO("ls_snipe holdtest: already running\n");
		return;
	}
	s_ht = HoldTest();
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsAlive() || !p->IsBot())
			continue;
		if (p->m_iTeam == TERRORIST && !s_ht.s)
			s_ht.s = i;
		else if (p->m_iTeam == CT && !s_ht.e)
			s_ht.e = i;
	}
	if (!s_ht.s || !s_ht.e)
	{
		CONSOLE_ECHO("ls_snipe holdtest: needs a live T bot and a live CT bot - FAIL\n");
		return;
	}
	if (!HtPair(700.0f, 900.0f, &s_ht.sAt[0], &s_ht.eAt[0]) || !HtPair(1250.0f, 1600.0f, &s_ht.sAt[1], &s_ht.eAt[1]))
	{
		CONSOLE_ECHO("ls_snipe holdtest: no pair of spots in plain view of each other at 700-900 and 1250-1600 units on this map - FAIL\n");
		return;
	}
	for (int k = 0; k < 2; k++)
		s_ht.range[k] = float((s_ht.eAt[k] - s_ht.sAt[k]).Length());
	CBasePlayer *S = UTIL_PlayerByIndex(s_ht.s), *E = UTIL_PlayerByIndex(s_ht.e);
	s_ht.sTake = S->pev->takedamage;
	s_ht.eTake = E->pev->takedamage;
	s_ht.stage = 0;
	s_ht.t0 = gpGlobals->time;
	CONSOLE_ECHO("ls_snipe holdtest: %s with an AWP against %s, %.0f then %.0f units\n", STRING(S->pev->netname), STRING(E->pev->netname), s_ht.range[0], s_ht.range[1]);
}

// Each think of the test's sniper (from LsSnipeTick): both held on their spots, the crosshair on the target's chest; the
// hold-fire rules say when the shot goes, and the shot's checked
void CCSBot::LsSnipeHoldTestTick()
{
	if (s_ht.stage < 0 || entindex() != s_ht.s)
		return;
	CBasePlayer *E = UTIL_PlayerByIndex(s_ht.e);
	float now = gpGlobals->time;
	if (!E || !E->IsAlive() || !IsAlive())
	{
		HtEnd("a player died or left (someone else's shot?)");
		return;
	}
	if (now - s_ht.t0 > 30.0f)
	{
		HtEnd("timed out");
		return;
	}
	int k = s_ht.stage;
	Vector feetS = s_ht.sAt[k], feetE = s_ht.eAt[k];
	pev->takedamage = DAMAGE_NO;
	E->pev->takedamage = DAMAGE_YES;
	// (both standing, on the floor - not crouched with a standing body's height under them, nor a little above the floor:
	// in the air the AWP's spread is 0.85 and every shot misses; the first cut placed them so, and a crouched sniper missed
	// all six shots of a run)
	HtStand(this, feetS);
	HtStand(E, feetE);
	// the AWP out and scoped
	CBasePlayerWeapon *gun = GetActiveWeapon();
	if (!gun || gun->m_iId != WEAPON_AWP)
	{
		// (a rifle in the slot: dropped, or the AWP can't be picked up)
		CBasePlayerItem *prim = m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
		if (prim && prim->m_iId != WEAPON_AWP)
			DropPlayerItem(STRING(prim->pev->classname));
		if (!HasNamedPlayerItem("weapon_awp"))
			GiveNamedItem("weapon_awp");
		SelectItem("weapon_awp");
		s_ht.readyAt = -1.0f;
		return;
	}
	if (gun->m_iClip < 1)
		gun->m_iClip = 10;
	// the crosshair on the chest
	Vector eye = GetEyePosition(), chest = E->pev->origin + Vector(0, 0, 8.0f);
	Vector ang = UTIL_VecToAngles(chest - eye);
	ang.x = -ang.x;
	pev->v_angle = ang;
	pev->angles = Vector(0, ang.y, 0);
	pev->fixangle = 1;
	pev->punchangle = g_vecZero;
	m_lookYawVel = m_lookPitchVel = 0.0f;
	m_enemy = E;
	if (now - s_ht.shotAt < 1.6f || gun->m_flNextPrimaryAttack > UTIL_WeaponTimeBase())
	{
		s_ht.readyAt = -1.0f;
		return;
	}
	if (pev->fov == DEFAULT_FOV || m_iFOV == DEFAULT_FOV)
	{
		m_iFOV = 40;
		pev->fov = 40;
		s_ht.readyAt = -1.0f;
		return;
	}
	// the hold rules: the first frame they let it go, the shot (it must come within a moment of a clean look)
	if (s_ht.readyAt < 0.0f)
		s_ht.readyAt = now;
	float since = now - s_ht.readyAt;
	s_htCalling = true;
	bool hold = LsSnipeHoldFire();
	s_htCalling = false;
	if (!hold)
	{
		if (s_ht.firstAt[k] < 0.0f)
			s_ht.firstAt[k] = since;
		if (since <= 0.35f)
			s_ht.taken[k]++;
		s_ht.shots[k]++;
		E->pev->health = 1000.0f;	// (an AWP hit takes 115 and more: it must live through it to be held for the next)
		E->pev->armorvalue = 0.0f;
		s_htCalling = true;
		gun->PrimaryAttack();	// (the bullet's traced now: a hit shows on the target's health at once)
		s_htCalling = false;
		s_ht.readyAt = -1.0f;
		if (E->pev->health < 1000.0f || !E->IsAlive())
			s_ht.hits[k]++;
		if (E->IsAlive())
			E->pev->health = 100.0f;
		s_ht.shotAt = now;
		if (s_ht.shots[k] >= 3)
		{
			if (k == 1)
				HtEnd(nullptr);
			else
				s_ht.stage = 1;
		}
		return;
	}
	if (since > 2.5f)
	{
		s_ht.shots[k]++;
		s_ht.shotAt = now;
		s_ht.readyAt = -1.0f;
		if (s_ht.shots[k] >= 3)
		{
			if (k == 1)
				HtEnd(nullptr);
			else
				s_ht.stage = 1;
		}
	}
}

void CCSBot::LsSnipeTick()
{
	MapCheck();
	LsSnipeHoldTestTick();
	int team = m_iTeam == CT ? 1 : 0;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	// the clock running down, and nobody to shoot at from here: up, and somewhere else (LsSnipeIdle)
	if (now >= c.clockAt || c.clockAt > now + 5.0f)
	{
		c.clockAt = now + RANDOM_FLOAT(1.0f, 2.0f);
		if (cv_bot_ls_snipe.value > 0.0f && LsFight() && IsAlive() && IsSniping() && IsAtHidingSpot() && !IsAttacking() && LsTimeLeft() < 45.0f
			&& TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEATHMATCH && GetTimeSinceLastSawEnemy() > 6.0f && now - c.wentAt > 6.0f)
			Idle();
	}
	if (!m_isEnemyVisible || !m_enemy.IsValid() || (now < c.seenAt && c.seenAt < now + 5.0f))
		return;
	c.seenAt = now + 2.0f;
	Seen &s = s_seen[team];
	// (where they stood: someone seen in the air - a jump, low gravity - is noted on the floor under them, not up in
	// the air where nobody comes from)
	Vector at = m_enemy->pev->origin;
	CNavArea *under = TheNavAreaGrid.GetNearestNavArea(&at);
	if (under && !(m_enemy->pev->flags & FL_ONGROUND))
	{
		Vector floor;
		under->GetClosestPointOnArea(&at, &floor);
		at = floor + Vector(0, 0, HalfHumanHeight);
	}
	s.at[s.next] = at;
	s.next = (s.next + 1) % SEEN_MAX;
	s.n = Q_min(s.n + 1, SEEN_MAX);
}

// Put down by a teleport where teammates come in too (fun_allinone's arenas: everyone on one spot): a step off it,
// toward the side with nobody there, before the way on - not a queue on the landing pad
void CCSBot::LsArrivalPostUpdate()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (!IsAlive() || !LsFight() || cv_bot_ls_snipe.value <= 0.0f)
	{
		c.lastLife = -1;
		return;
	}
	bool jumped = c.lastLife == m_iNumSpawns && (pev->origin - c.lastPos).IsLengthGreaterThan(400.0f);
	c.lastPos = pev->origin;
	c.lastLife = m_iNumSpawns;
	if (jumped)
	{
		c.arriveUntil = 0.0f;
		// (teammates here or coming: the same landing)
		int mates = 0;
		Vector away(0, 0, 0);
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || BotRelationship(p) != BOT_TEAMMATE)
				continue;
			Vector d = pev->origin - p->pev->origin;
			if (d.IsLengthLessThan(300.0f))
			{
				mates++;
				away = away + d.Normalize() * (300.0f - float(d.Length()));
			}
		}
		if (mates == 0)
			return;
		float best = -1.0e9f;
		for (int k = 0; k < 12; k++)
		{
			float yaw = k * 30.0f + RANDOM_FLOAT(-10.0f, 10.0f);
			Vector dir(BotCOS(yaw), BotSIN(yaw), 0.0f);
			TraceResult tr;
			UTIL_TraceHull(pev->origin, pev->origin + dir * 180.0f, ignore_monsters, human_hull, edict(), &tr);
			float room = 180.0f * tr.flFraction;
			if (room < 70.0f)
				continue;
			Vector to = pev->origin + dir * (room - 16.0f);
			UTIL_TraceLine(to, to - Vector(0, 0, 80.0f), ignore_monsters, edict(), &tr);
			if (tr.flFraction >= 1.0f || InHurt(to) || InHurt(pev->origin + dir * (room * 0.5f)))
				continue;
			float score = room + (away.Make2D().IsLengthGreaterThan(1.0f) ? 120.0f * DotProduct(dir.Make2D(), away.Make2D().Normalize()) : 0.0f) + RANDOM_FLOAT(0.0f, 40.0f);
			if (score > best)
			{
				best = score;
				c.stepTo = to;
			}
		}
		if (best > -1.0e8f)
		{
			c.arriveUntil = now + 1.2f;
			LsWhy("landed: a step off the pad");
		}
		return;
	}
	if (now < c.arriveUntil && !IsAttacking() && (c.stepTo - pev->origin).Make2D().IsLengthGreaterThan(20.0f))
	{
		Run();
		MoveTowardsPosition(&c.stepTo);
	}
}

// Teleported onto the spot someone else was just put down on (fun_allinone's sniper towers: everyone lands on
// the one spot): stuck inside each other, neither able to move - whole rounds stood there in a stack. After a
// moment the bot's put beside them, on the same floor, with nothing between
extern cvar_t cv_bot_ls_drtest2, cv_bot_ls_drtest3;	// (cs_bot_ls_deathrun.cpp)
bool LsDrDeadlySpot(const Vector &floor);
bool LsZePass(edict_t *pA, edict_t *pB);	// (cs_bot_ls_ze.cpp)

void CCSBot::LsUnstackTick()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	bool in = false;
	// (not mid-fight with someone it sees: two Hide and Seek seekers on one hider share a spot, and one
	// was put a step off him, out of reach)
	// (still across the floor - the fall speed of one wedged on another's head never settles: deathrun_temple's runners
	// piled into the spawn corner three deep, each "falling" at 280 units a second, for whole rounds)
	bool still = !pev->velocity.IsLengthGreaterThan(40.0f) || ((pev->flags & FL_ONGROUND) && !pev->velocity.Make2D().IsLengthGreaterThan(40.0f));
	extern cvar_t cv_bot_ls_drtest;
	if (int(cv_bot_ls_drtest.value) & 4)
		still = !pev->velocity.IsLengthGreaterThan(40.0f);
	// (or not getting anywhere for a second, whatever its velocity says: two wedged in each other on a floor that pushes keep the
	// push's speed and go nowhere - deathrun_temple's spawn conveyor held two runners in one spot at its wall for 250 s, read
	// at 50 units a second; drtest2 1024 off)
	{
		extern cvar_t cv_bot_ls_drtest2;
		float t = gpGlobals->time;
		if (c.pinSince < 0.0f || c.pinSince > t || (pev->origin - c.pinAt).IsLengthGreaterThan(6.0f))
		{
			c.pinAt = pev->origin;
			c.pinSince = t;
		}
		else if (t - c.pinSince > 1.0f && !(int(cv_bot_ls_drtest2.value) & 1024))
			still = true;
	}
	// (Zombie Escape: as cut9 had it - still by velocity alone, no pinned-for-a-second rule)
	if (LsZeOn())
		still = !pev->velocity.IsLengthGreaterThan(40.0f);
	if (IsAlive() && pev->solid == SOLID_SLIDEBOX && still && !(IsAttacking() && IsEnemyVisible()))
	{
		for (int i = 1; i <= gpGlobals->maxClients && !in; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || p->pev->solid != SOLID_SLIDEBOX)
				continue;
			// (Deathrun's runners pass through each other - deathrun_semiclip - so two on one spot, waiting at a trap, aren't stuck)
			if (LsDrOn() && BotRelationship(p) == BOT_TEAMMATE)
				continue;
			// (two Zombie Escape players who pass through each other aren't stuck: humans walk through each other there, and
			// one was set down 36-108 units aside whenever it met another: "out of a stack" in 5-11% of the humans' traced thinks on
			// ze_armyescape_b10_v2, ze_moon_palace_b3 and ze_jurassicpark4)
			if (LsZePass(edict(), p->edict()))
				continue;
			in = pev->absmin.x + 4.0f < p->pev->absmax.x - 4.0f && pev->absmax.x - 4.0f > p->pev->absmin.x + 4.0f
				&& pev->absmin.y + 4.0f < p->pev->absmax.y - 4.0f && pev->absmax.y - 4.0f > p->pev->absmin.y + 4.0f
				&& pev->absmin.z + 4.0f < p->pev->absmax.z - 4.0f && pev->absmax.z - 4.0f > p->pev->absmin.z + 4.0f;
		}
	}
	// (deathrun: stood on another runner's head and getting nowhere - a pile-up at a gap's edge, three runners high at temple's
	// first gap for the rest of the round - counts as a stack too; not in other modes: Zombie Escape's boosts stand on heads)
	if (!in && IsAlive() && still && LsDrOn() && !(int(cv_bot_ls_drtest2.value) & 1048576))
	{
		edict_t *g = pev->groundentity;
		if (g && !FNullEnt(g) && g != INDEXENT(0) && (VARS(g)->flags & FL_CLIENT))
			in = true;
	}
	// (Death Race: on another runner's head by a death crate - come down off it now, on a safe spot, not slid off onto the crate: toronto's
	// runners dropping off its start walkway onto the heads of the queue below slid off onto crates #40/#41, F9; drtest3 536870912 off)
	bool headByDeath = false;
	if (!in && IsAlive() && LsDraceOn() && !(int(cv_bot_ls_drtest3.value) & 536870912))
	{
		edict_t *g = pev->groundentity;
		if (g && !FNullEnt(g) && g != INDEXENT(0) && (VARS(g)->flags & FL_CLIENT)
			&& LsDraceNearDeath(Vector(pev->origin.x, pev->origin.y, VARS(g)->absmin.z), 48.0f))
			in = headByDeath = true;
	}
	// (deathrun: getting nowhere inside a brush - a trap's turning door swept it off the course and shut on it: temple's rotate1 left
	// runners inside it on the ledge west of the corridor for a minute and more, every key going nowhere; drtest3 64 off)
	bool inBrush = false;
	if (!in && IsAlive() && still && LsDrOn() && !(int(cv_bot_ls_drtest3.value) & 64))
	{
		TraceResult st;
		UTIL_TraceHull(pev->origin, pev->origin, ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, edict(), &st);
		if ((st.fStartSolid || st.fAllSolid) && c.pinSince >= 0.0f && now - c.pinSince > 1.0f)
			in = inBrush = true;
	}
	if (!in)
	{
		c.inSince = 0.0f;
		return;
	}
	if (c.inSince <= 0.0f || c.inSince > now)
		c.inSince = now + 0.001f;
	// (one at a time: the lower one may be walking off already)
	if (now - c.inSince < 0.4f + 0.05f * entindex() && !headByDeath)
		return;
	c.inSince = 0.0f;
	int hull = (pev->flags & FL_DUCKING) ? head_hull : human_hull;
	float turn = RANDOM_FLOAT(0.0f, 360.0f);
	// (the way out by keys, as a person gets out: it was set down 36-108 aside here, which nobody can do. Off the one it's
	// in, away from its middle first; the spot the checks below find is where it walks, strafes or hops to)
	int kind = inBrush ? 3 : (pev->groundentity && !FNullEnt(pev->groundentity) && (VARS(pev->groundentity)->flags & FL_CLIENT)) ? 2 : 1;
	Vector away(0, 0, 0);
	if (kind == 1)
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (p && p != this && p->IsAlive() && (p->pev->origin - pev->origin).Make2D().IsLengthLessThan(40.0f))
				away = away + (pev->origin - p->pev->origin);
		}
	if (away.Make2D().IsLengthGreaterThan(1.0f))
		turn = UTIL_VecToYaw(away);
	if (c.unSince < 0.0f)
	{
		c.unSince = now;
		if (cv_bot_ls_stuck_log.value > 0.0f)
			UTIL_LogPrintf("ls_unstack (by %d) (kind %d) (at %.0f %.0f %.0f)\n", entindex(), kind, pev->origin.x, pev->origin.y, pev->origin.z);
	}
	c.unKind = kind;
	c.unUntil = now + 1.2f;
	c.unTo = pev->origin + Vector(BotCOS(turn), BotSIN(turn), 0.0f) * 48.0f;
	for (float out = 36.0f; out <= 108.0f; out += 24.0f)
		for (int k = 0; k < 8; k++)
		{
			Vector to = pev->origin + Vector(BotCOS(turn + k * 45.0f), BotSIN(turn + k * 45.0f), 0.0f) * out;
			TraceResult tr;
			// (out of a brush: the line from inside it says nothing - the spot itself, its floor, and not onto a deadly one)
			if (!inBrush)
			{
				UTIL_TraceLine(pev->origin, to, ignore_monsters, edict(), &tr);
				if (tr.flFraction < 1.0f)
					continue;
			}
			UTIL_TraceHull(to, to, dont_ignore_monsters, hull, edict(), &tr);
			if (tr.fStartSolid || tr.fAllSolid)
				continue;
			UTIL_TraceLine(to, to - Vector(0, 0, 160.0f), ignore_monsters, edict(), &tr);
			if (tr.flFraction >= 1.0f || InHurt(to) || InHurt(tr.vecEndPos))
				continue;
			if (inBrush && LsDrDeadlySpot(tr.vecEndPos))
				continue;
			// (Death Race: never set down on or by a death crate, nor over a hurt - toronto's runners stacked in the queue under its start
			// walkway were put 36-108 aside onto the death crates #40/#41 beside it, the one crate death a round there (V1, V2, F9 - a top-skill
			// runner among them); drtest3 536870912 off)
			if (!inBrush && LsDraceOn() && !(int(cv_bot_ls_drtest3.value) & 536870912) && LsDrDeadlySpot(tr.vecEndPos))
				continue;
			c.unTo = to;
			LsWhy(kind == 2 ? "off a head" : kind == 3 ? "out of a brush" : "out of a stack");
			return;
		}
	LsWhy(kind == 2 ? "off a head" : kind == 3 ? "out of a brush" : "out of a stack");
}

// The keys for the way out LsUnstackTick picked, after the path's moves so they're the ones that count: toward it,
// running; in someone or in a brush crouched and hopping - the game's own player physics (pm_shared PM_CheckStuck) nudges a
// player out of another while jump or duck is held, and a crouched body fits through less; off a head a hop to the side.
// Free (nothing to get out of for a moment): logged with how long it took
void CCSBot::LsUnstackPostUpdate()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	// (the cause, first: a teleport puts everyone on its one spot, and two put down on each other are stuck in each other - five
	// in a pile on fun_allinone's arena pad. Walking into one whose landing spot someone's still on, it waits off it a moment)
	// (3 s at most, then through - as a player steps through and the unstack walks them apart - and no more waiting at a
	// teleport for 15 s after: ze_dustwood_lb's zombies waited at a landing their own pack stood on, 473 s once)
	if ((now >= c.tpNoWaitUntil || c.tpNoWaitUntil - now > 20.0f) && LsTpPadWait())
	{
		if (c.tpWaitSince < 0.0f || c.tpWaitSince > now)
			c.tpWaitSince = now;
		if (now - c.tpWaitSince < 3.0f)
		{
			ClearMovement();
			LsWhy("waiting for a teleport's landing to clear");
			return;
		}
		c.tpWaitSince = -1.0f;
		c.tpNoWaitUntil = now + 15.0f;
	}
	else
		c.tpWaitSince = -1.0f;
	// (shut inside a trap's brush 20 s and every key going nowhere: what a person does there, the kill command - the game's own
	// "kill", once; it was set down outside the brush before, which nobody can do)
	if (c.unSince >= 0.0f && c.unKind == 3 && now - c.unSince > 20.0f && IsAlive())
	{
		if (cv_bot_ls_stuck_log.value > 0.0f)
			UTIL_LogPrintf("ls_unstack_kill (by %d) (secs %.0f)\n", entindex(), now - c.unSince);
		c.unSince = -1.0f;
		c.unUntil = 0.0f;
		ClientKill(edict());
		return;
	}
	if (c.unSince >= 0.0f && (now > c.unUntil + 0.6f || now < c.unSince || !IsAlive()))
	{
		if (cv_bot_ls_stuck_log.value > 0.0f && IsAlive())
			UTIL_LogPrintf("ls_unstack_free (by %d) (kind %d) (secs %.1f)\n", entindex(), c.unKind, now - c.unSince - 0.6f);
		c.unSince = -1.0f;
	}
	if (!IsAlive() || now >= c.unUntil || now < c.unUntil - 3.0f || (IsAttacking() && IsEnemyVisible()))
		return;
	// (there: no more keys - running on past the spot it picked, hopping, took it off the course's edge: deathrun_temple's
	// runners piled at its gaps ran and hopped on past the way out into the pits, on ls34 twice the trap deaths of ls32)
	if ((pev->origin - c.unTo).Make2D().IsLengthLessThan(12.0f) && c.unKind != 3)
	{
		c.unUntil = now;
		return;
	}
	// (Deathrun: a walk off, crouched - the game's own unstick nudges a crouched body out of another - not a run with hops, next
	// to a trap's pit; out of a brush as before)
	bool careful = LsDrOn() && c.unKind != 3;
	if (careful)
		Walk();
	else
		Run();
	MoveTowardsPosition(&c.unTo);
	if (c.unKind != 2)
	{
		Crouch();
		if (!careful && now - c.unHopAt > 0.5f)
		{
			c.unHopAt = now;
			Jump(MUST_JUMP);
		}
	}
	else if (!careful && (pev->flags & FL_ONGROUND) && now - c.unHopAt > 1.0f)
	{
		c.unHopAt = now;
		Jump(MUST_JUMP);
	}
}

// Teleports with one landing spot (a trigger_teleport whose target names one entity), read once a map
struct LsTpPad { EHANDLE trig; Vector dest; };
static std::vector<LsTpPad> s_tpPads;
static char s_tpMap[64] = "";
static float s_tpAt = -1.0f;

static void LsTpPadsFresh()
{
	if (!Q_strcmp(s_tpMap, STRING(gpGlobals->mapname)) && gpGlobals->time >= s_tpAt)
		return;
	Q_strlcpy(s_tpMap, STRING(gpGlobals->mapname));
	s_tpAt = gpGlobals->time;
	s_tpPads.clear();
	for (CBaseEntity *t = nullptr; (t = UTIL_FindEntityByClassname(t, "trigger_teleport")) != nullptr && s_tpPads.size() < 256;)
	{
		if (FStringNull(t->pev->target))
			continue;
		int n = 0;
		CBaseEntity *d = nullptr, *dOne = nullptr;
		while ((d = UTIL_FindEntityByTargetname(d, STRING(t->pev->target))) != nullptr && n < 2)
		{
			dOne = d;
			n++;
		}
		if (n != 1)
			continue;
		LsTpPad pad;
		pad.trig = t;
		pad.dest = dOne->pev->origin;
		s_tpPads.push_back(pad);
	}
}

// About to walk into a teleport (outside it, its box within 40 and the next quarter second's walk) whose landing spot a live
// player stands on (within 40 across, 80 up or down of where your feet go)
bool CCSBot::LsTpPadWait()
{
	if (!LsFight() || !IsAlive() || (IsAttacking() && IsEnemyVisible()))
		return false;
	LsTpPadsFresh();
	float reach = 40.0f + 0.25f * float(pev->velocity.Length2D());
	for (const LsTpPad &pad : s_tpPads)
	{
		CBaseEntity *t = pad.trig;
		if (!t || (t->pev->solid == SOLID_NOT))
			continue;
		const Vector &lo = t->pev->absmin, &hi = t->pev->absmax;
		bool inside = pev->absmax.x > lo.x && pev->absmin.x < hi.x && pev->absmax.y > lo.y && pev->absmin.y < hi.y && pev->absmax.z > lo.z && pev->absmin.z < hi.z;
		if (inside)
			continue;
		bool near = pev->absmax.x + reach > lo.x && pev->absmin.x - reach < hi.x && pev->absmax.y + reach > lo.y && pev->absmin.y - reach < hi.y
			&& pev->absmax.z + 8.0f > lo.z && pev->absmin.z - 8.0f < hi.z;
		if (!near)
			continue;
		// (at the landing itself - just put down there, or come round to it - it's the one in the way, not waiting for it)
		Vector me = pev->origin - pad.dest;
		if (me.Make2D().IsLengthLessThan(160.0f) && me.z > -80.0f && me.z < 110.0f)
			continue;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive())
				continue;
			Vector d = p->pev->origin - pad.dest;
			if (!(d.Make2D().IsLengthLessThan(40.0f) && d.z > -80.0f && d.z < 110.0f))
				continue;
			// (only one stepping off it is worth a moment: one standing there - or itself waiting on a teleport, a deadlock - isn't
			// going to clear it)
			if (p->pev->velocity.Make2D().IsLengthLessThan(40.0f) || (i <= MAX_CLIENTS && s_claim[i].tpWaitSince >= 0.0f))
				continue;
			return true;
		}
	}
	return false;
}

// How far it can see down the middle of its view and just round it: false a wall, the floor or the sky
static bool LsViewOpen(CCSBot *me, float *dist)
{
	static const float at[5][2] = { { 0.0f, 0.0f }, { 1.5f, 0.0f }, { -1.5f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f } };
	Vector eye = me->GetEyePosition();
	float middle = 0.0f;
	int open = 0;
	for (int k = 0; k < 5; k++)
	{
		Vector ang(me->pev->v_angle.x + at[k][1], me->pev->v_angle.y + at[k][0], 0.0f);
		UTIL_MakeVectors(ang);
		TraceResult tr;
		UTIL_TraceLine(eye, eye + gpGlobals->v_forward * 4096.0f, ignore_monsters, ignore_glass, me->edict(), &tr);
		float d = 4096.0f * tr.flFraction;
		// (over everything, into the sky)
		bool sky = tr.flFraction < 1.0f && me->pev->v_angle.x < -6.0f && UTIL_PointContents(tr.vecEndPos + gpGlobals->v_forward * 2.0f) == CONTENTS_SKY;
		// (the floor not far off's a floor)
		if (d > 500.0f && !sky && !(tr.flFraction < 1.0f && tr.vecPlaneNormal.z > 0.7f && me->pev->v_angle.x > 12.0f && d < 900.0f))
			open++;
		if (k == 0)
			middle = d;
	}
	*dist = middle;
	return open >= 3 && me->pev->v_angle.x < 30.0f && me->pev->v_angle.x > -30.0f;
}

// Down the line to the floor where the one it's after was last seen (not the air over it, nor across a gap nobody
// walks), 500 units off or more, clear, within 6 degrees
static bool LsScopeAtTheirFloor(CCSBot *me)
{
	Vector where = me->GetLastKnownEnemyPosition();
	CNavArea *under = TheNavAreaGrid.GetNearestNavArea(&where);
	if (!under)
		return false;
	Vector floor;
	under->GetClosestPointOnArea(&where, &floor);
	where = floor + Vector(0, 0, HalfHumanHeight);
	Vector eye = me->GetEyePosition(), to = where - eye;
	float len = float(to.Length());
	UTIL_MakeVectors(me->pev->v_angle);
	return len >= 500.0f && DotProduct(gpGlobals->v_forward, to / len) > 0.9945f && Clear(eye, where);
}

// The scope's some use now: someone in view, or a way they'd come
bool CCSBot::LsScopeUseful()
{
	float dist;
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f)
		return true;
	// (off the ground, or someone close - a scout in low gravity, a knife fight's range: the rifle unscoped)
	if (!(pev->flags & FL_ONGROUND))
		return false;
	if (m_enemy.IsValid() && (m_enemy->pev->origin - pev->origin).IsLengthLessThan(LsSkill() > 0.4f ? 500.0f : 350.0f))
		return false;
	// (on the move: stopped first, then the scope - nobody walks about looking down one)
	if (pev->velocity.Make2D().IsLengthGreaterThan(60.0f))
		return false;
	if (IsEnemyVisible())
		return true;
	// (just come out of it - a wall, the move: not straight back in)
	const Claim &c = s_claim[entindex()];
	if (gpGlobals->time < c.noScope && c.noScope < gpGlobals->time + 10.0f)
		return false;
	// (someone gone from view: down the line they went, if it's a long clear one - not the wall they went behind - and
	// at the floor where they were, not up in the air they jumped through or across a gap nobody walks)
	return LsViewOpen(this, &dist) && dist >= 500.0f && LsScopeAtTheirFloor(this);
}

bool CCSBot::LsSnipeScopes() const
{
	return LsFight() && cv_bot_ls_snipe.value > 0.0f;
}

// Where someone could come into view from where it's sat: the ways they've been seen, the ways in, the floor a
// long way off on the enemy's side - only ones with a clear line to them, each a different way
static void LsSnipeLanes(CCSBot *me, Claim &c, const Vector *ways, int nWays)
{
	c.lanes = 0;
	Vector eye = me->GetEyePosition();
	Vector theirs(0, 0, 0), mine(0, 0, 0);
	int nTheirs = 0, nMine = 0;
	CBaseEntity *p = nullptr;
	while ((p = UTIL_FindEntityByClassname(p, me->m_iTeam == CT ? "info_player_deathmatch" : "info_player_start")) != nullptr && nTheirs < 8)
	{
		theirs = theirs + p->pev->origin;
		nTheirs++;
	}
	p = nullptr;
	while ((p = UTIL_FindEntityByClassname(p, me->m_iTeam == CT ? "info_player_start" : "info_player_deathmatch")) != nullptr && nMine < 8)
	{
		mine = mine + p->pev->origin;
		nMine++;
	}
	if (nTheirs)
		theirs = theirs / float(nTheirs);
	if (nMine)
		mine = mine / float(nMine);
	struct Found { Vector at; float weight; };
	std::vector<Found> found;
	auto look = [&](const Vector &at, float weight) {
		float d = float((at - eye).Length());
		if (d < 500.0f || d > 4000.0f || Q_fabs(at.z - eye.z) > 0.45f * d || !Clear(eye, at))
			return;
		Found f;
		f.at = at;
		f.weight = weight * (0.5f + Q_min(d, 1500.0f) / 1500.0f);
		found.push_back(f);
	};
	const Seen &s = s_seen[me->m_iTeam == CT ? 1 : 0];
	for (int k = 0; k < s.n; k++)
		look(s.at[k], 3.0f);
	for (int k = 0; k < nWays; k++)
		look(ways[k] + Vector(0, 0, HalfHumanHeight + 12.0f), 2.0f);
	int step = Q_max(1, int(TheNavAreaList.size()) / 160), n = RANDOM_LONG(0, step - 1);
	for (CNavArea *area : TheNavAreaList)
	{
		if (n++ % step)
			continue;
		Vector at = *area->GetCenter() + Vector(0, 0, HalfHumanHeight + 12.0f);
		// (their side of it)
		bool ahead = nTheirs && nMine && (at - theirs).Length() - (at - mine).Length() < (eye - theirs).Length() - (eye - mine).Length();
		look(at, ahead ? 1.0f : 0.4f);
	}
	while (c.lanes < 5 && !found.empty())
	{
		size_t top = 0;
		for (size_t k = 1; k < found.size(); k++)
			if (found[k].weight > found[top].weight)
				top = k;
		Vector to = found[top].at - eye;
		float yaw = atan2f(float(to.y), float(to.x)) * 57.2958f, weight = 0.0f;
		c.lane[c.lanes] = found[top].at;
		for (size_t k = found.size(); k-- > 0; )
		{
			Vector o = found[k].at - eye;
			float off = atan2f(float(o.y), float(o.x)) * 57.2958f - yaw;
			off = float(fmod(off + 540.0f, 360.0f)) - 180.0f;
			if (Q_fabs(off) < 14.0f)
			{
				weight += found[k].weight;
				found.erase(found.begin() + k);
			}
		}
		c.laneWeight[c.lanes++] = Q_min(weight, 12.0f);
	}
}

// Holding a spot with a scoped rifle: eyes on a way someone could come, another now and then; the scope up only
// with a clear long view down one (near: the first zoom, a long lane: the second), and down off a wall, the
// floor, or on the move
void CCSBot::LsScopeTick()
{
	if (!LsSnipeScopes() || !IsAlive() || !IsUsingSniperRifle())
		return;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	bool holding = IsAtHidingSpot() && !IsAttacking() && !IsEnemyVisible();
	bool scoped = IsUsingScope();
	if (c.lookAt > now + 20.0f || c.pressAt > now + 5.0f || c.noScope > now + 10.0f || c.lanesAt > now)
	{
		c.lookAt = c.pressAt = c.noScope = 0.0f;
		c.lanesAt = -999.0f;
	}
	if (holding && !IsLookingAtSpot(PRIORITY_HIGH))
	{
		if ((pev->origin - c.laneFrom).IsLengthGreaterThan(48.0f) || now - c.lanesAt > 25.0f)
		{
			c.laneFrom = pev->origin;
			c.lanesAt = now;
			c.lookAt = 0.0f;
			if (c.opening)
			{
				c.lanes = c.openLanes;
				for (int q = 0; q < c.openLanes; q++)
				{
					c.lane[q] = c.openLane[q];
					c.laneWeight[q] = 1.0f;
				}
			}
			else
				LsSnipeLanes(this, c, m_approachPoint, m_approachPointCount);
		}
		// (the opening hold: down the way they'd be coming by about now, till the next one's due)
		if (c.opening && c.openRound == LsRoundSerial() && c.openLanes > 0 && now >= c.lookAt && GetTimeSinceLastSawEnemy() > 2.0f && TheCSBots())
		{
			float t = TheCSBots()->GetElapsedRoundTime();
			int pick = -1;
			for (int q = 0; q < c.openLanes; q++)
				if (c.openEta[q] > t - 3.0f && (pick < 0 || c.openEta[q] < c.openEta[pick]))
					pick = q;
			if (pick < 0)
				pick = RANDOM_LONG(0, c.openLanes - 1);
			float next = 99.0f;
			for (int q = 0; q < c.openLanes; q++)
				if (c.openEta[q] > c.openEta[pick] + 1.0f)
					next = Q_min(next, c.openEta[q]);
			float hold = clamp(next - t - 1.0f, 3.0f, 9.0f);
			c.lookAt = now + hold;
			ClearLookAt();
			SetLookAt("Loner-Strike: lane", &c.openLane[pick], PRIORITY_MEDIUM, hold, false, 3.0f);
		}
		else if (c.lanes > 0 && now >= c.lookAt && GetTimeSinceLastSawEnemy() > 2.0f)
		{
			float sum = 0.0f;
			for (int k = 0; k < c.lanes; k++)
				sum += c.laneWeight[k];
			float roll = RANDOM_FLOAT(0.0f, sum);
			int pick = 0;
			while (pick < c.lanes - 1 && roll > c.laneWeight[pick])
				roll -= c.laneWeight[pick++];
			float hold = RANDOM_FLOAT(4.0f, 9.0f);
			c.lookAt = now + hold;
			ClearLookAt();
			SetLookAt("Loner-Strike: lane", &c.lane[pick], PRIORITY_MEDIUM, hold, false, 3.0f);
		}
	}
	// (the bolt's coming back and it's moving, or the fight's over: the scope isn't to come back up with it - it came up
	// on the run after nearly every shot on scoutzknivez)
	if (m_bResumeZoom && (pev->velocity.Make2D().IsLengthGreaterThan(60.0f) || !(pev->flags & FL_ONGROUND) || !IsAttacking()))
	{
		m_bResumeZoom = false;
		m_iLastZoom = DEFAULT_FOV;
	}
	// (holding an angle scoped and still - a gap, a doorway, a lane: someone stepping into the crosshair gets the shot
	// then, as a person who's pre-aimed clicks on the shoulder showing, not after a look at who it is; the better
	// ones are ready for it more often)
	if (c.trapShotAt && gpGlobals->time - c.trapShotTime > 0.1f)
	{
		CBaseEntity *foe = UTIL_PlayerByIndex(c.trapShotAt);
		LsTraceNote(foe && (!foe->IsAlive() || foe->pev->health < c.trapShotHp) ? "trap shot: hit" : "trap shot: missed");
		c.trapShotAt = 0;
	}
	if (cv_bot_ls_snipe_trap.value > 0.0f && scoped && !m_bResumeZoom && IsAtHidingSpot() && !IsViewMoving(2.0f) && LsSkill() >= 0.45f && !IsActiveWeaponReloading() && IsNotMoving())
	{
		CBasePlayerWeapon *gun = GetActiveWeapon();
		Vector eye = GetEyePosition();
		UTIL_MakeVectors(pev->v_angle);
		Vector fwd = gpGlobals->v_forward;
		for (int i = 1; i <= gpGlobals->maxClients && gun && gun->m_flNextPrimaryAttack <= UTIL_WeaponTimeBase(); i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsAlive() || BotRelationship(p) != BOT_ENEMY)
				continue;
			Vector o = p->pev->origin, v = o - eye;
			float along = DotProduct(v, fwd);
			if (along < 500.0f || along > 4000.0f)
				continue;
			Vector on = eye + fwd * along, off = o - on;
			float side = float(off.Make2D().Length());
			if (side > 80.0f)
			{
				if (c.trapFoe == i)
					c.trapFoe = 0;
				continue;
			}
			// (coming up to it: ready for them or not, once)
			if (c.trapFoe != i)
			{
				c.trapFoe = i;
				c.trapReady = RANDOM_FLOAT(0.0f, 1.0f) < 1.2f * (LsSkill() - 0.3f);
			}
			// (and their middle or head in view, not an edge past a door: traced, those were nearly all misses)
			if (!c.trapReady || side > 12.0f || on.z < o.z - 30.0f || on.z > o.z + 26.0f || !Clear(eye, on)
				|| (!Clear(eye, o) && !Clear(eye, o + Vector(0, 0, 22.0f))))
				continue;
			c.trapReady = false;
			c.trapShotAt = i;
			c.trapShotHp = p->pev->health;
			c.trapShotTime = gpGlobals->time;
			LsShotTag("trap");
			PrimaryAttack();
			LsWhy(UTIL_VarArgs("trap shot (%.0f)", along));
			break;
		}
	}
	if (!scoped && !holding)
	{
		c.badSince = 0.0f;
		return;
	}
	float dist = 0.0f;
	bool open = LsViewOpen(this, &dist);
	// (looking down one of its lanes, within so many degrees)
	auto onLane = [&](float deg) {
		Vector eye = GetEyePosition();
		UTIL_MakeVectors(pev->v_angle);
		float cosMax = cosf(deg * 0.0174533f);
		for (int k = 0; k < c.lanes; k++)
		{
			Vector to = c.lane[k] - eye;
			float len = float(to.Length());
			if (len > 1.0f && DotProduct(gpGlobals->v_forward, to / len) > cosMax)
				return true;
		}
		return false;
	};
	// (in the air, or them right there: out of the scope at once - straight out, not round the zoom levels)
	if (scoped && !m_bResumeZoom && now >= c.pressAt && (!(pev->flags & FL_ONGROUND)
		|| (m_enemy.IsValid() && IsEnemyVisible() && (m_enemy->pev->origin - pev->origin).IsLengthLessThan(LsSkill() > 0.4f ? 500.0f : 350.0f))))
	{
		m_iFOV = pev->fov = DEFAULT_FOV;
		ResetMaxSpeed();
		c.pressAt = now + 0.3f;
		c.noScope = now + 0.8f;
		return;
	}
	if (scoped && !IsEnemyVisible() && !m_bResumeZoom)
	{
		// (and the far zoom's for a long way off)
		bool moving = pev->velocity.Make2D().IsLengthGreaterThan(60.0f);
		// (a wall filling the scope: anyone sees that at once)
		bool wall = dist < 300.0f;
		// (sat holding a spot, the scope off its lanes - a noise, a glance: nobody comes from there; in a fight with them
		// gone from view, off the floor where they went)
		bool offWay = holding ? !onLane(8.0f) : !LsScopeAtTheirFloor(this);
		bool bad = !open || wall || offWay || (GetZoomLevel() == HIGH_ZOOM && dist < 1000.0f) || moving || IsActiveWeaponReloading();
		if (!bad)
			c.badSince = 0.0f;
		else if ((wall || moving) && now >= c.pressAt)
			c.badSince = now - 10.0f;
		else if (c.badSince <= 0.0f || c.badSince > now)
			c.badSince = now;
		if (bad && now - c.badSince > (moving || wall ? 0.0f : 0.2f + 0.35f * (1.0f - LsSkill())) && now >= c.pressAt)
		{
			// (the button goes round: near zoom, far zoom, out)
			c.pressAt = now + 0.3f;
			c.noScope = now + 1.5f;
			c.lookAt = Q_min(c.lookAt, now + 0.2f);
			// (straight out: the button would go through the far zoom first)
			m_iFOV = pev->fov = DEFAULT_FOV;
			ResetMaxSpeed();
		}
		if (bad)
			return;
	}
	else
		c.badSince = 0.0f;
	// up, or the other zoom (the newer ones wait till they see someone)
	if (!holding || !open || dist < 700.0f || IsSafe() || IsActiveWeaponReloading() || IsViewMoving() || LsSkill() < 0.4f || now < c.noScope || now < c.pressAt
		|| !IsNotMoving())
		return;
	// (and only looking right down a way they'd come - one of its lanes - not somewhere in between)
	if (!onLane(4.0f))
		return;
	int have = int(GetZoomLevel());
	int want = dist > (have == int(HIGH_ZOOM) ? 1500.0f : 2000.0f) ? int(HIGH_ZOOM) : int(LOW_ZOOM);
	if (have != want)
	{
		c.pressAt = now + 0.4f;
		SecondaryAttack();
	}
}

// The spot to snipe from, walked to from an area within a range (false: none worth it)
bool CCSBot::LsSnipePick(CNavArea *source, float range, Vector *out)
{
	LS_PROF("LsSnipePick");
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || !source || !IsSniper() || LsZpOn())
		return false;
	MapCheck();
	float now = gpGlobals->time;
	Spots spots;
	spots.me = this;
	spots.from = *source->GetCenter();
	spots.range = range;
	SearchSurroundingAreas(source, source->GetCenter(), spots, range);
	if (spots.list.empty())
		return false;

	// what it's judged by: where enemies have been seen, and (below) where they'd be
	Vector pts[VIEW_POINTS];
	bool seen[VIEW_POINTS];
	int n = 0;
	const Seen &s = s_seen[m_iTeam == CT ? 1 : 0];
	for (int tries = 0; tries < 40 && n < 10 && s.n > 0; tries++)
	{
		Vector at = s.at[RANDOM_LONG(0, s.n - 1)];
		if ((at - pev->origin).IsLengthGreaterThan(4500.0f))
			continue;	// (another room of a fun map)
		seen[n] = true;
		pts[n++] = at;
	}
	// the other side's windows: sniper spots well off (the marked ones first)
	std::vector<Vector> off, offMarked;
	// and round about where they'd be: the floor somewhere near an enemy
	std::vector<Vector> about;
	int skip = 0;
	for (CNavArea *area : TheNavAreaList)
	{
		const Vector &c = *area->GetCenter();
		float d = float((c - spots.from).Length());
		if (d < 700.0f || d > 4000.0f)
			continue;
		for (const HidingSpot *spot : *area->GetHidingSpotList())
			if (spot->IsIdealSniperSpot())
				(spot->GetFlags() & LS_SPOT_HINT ? offMarked : off).push_back(*spot->GetPosition() + Vector(0, 0, HalfHumanHeight));
		CBasePlayer *p = UTIL_PlayerByIndex(1 + skip++ % gpGlobals->maxClients);
		if (p && p->IsAlive() && IsEnemy(p) && (p->pev->origin - c).IsLengthLessThan(700.0f))
			about.push_back(c + Vector(0, 0, HalfHumanHeight));
	}
	for (int q = 0; q < 8 && !(offMarked.empty() && off.empty()); q++)
	{
		std::vector<Vector> &from = offMarked.empty() || (q >= 6 && !off.empty()) ? off : offMarked;
		seen[n] = !offMarked.empty();
		pts[n++] = from[RANDOM_LONG(0, int(from.size()) - 1)];
	}
	for (int q = 0; q < 8 && !about.empty() && n < VIEW_POINTS; q++)
	{
		seen[n] = false;
		pts[n++] = about[RANDOM_LONG(0, int(about.size()) - 1)];
	}

	std::vector<const HidingSpot *> marked;
	for (const HidingSpot *spot : spots.list)
		if ((spot->GetFlags() & LS_SPOT_HINT) && spot->IsIdealSniperSpot())
			marked.push_back(spot);
	int hints = int(marked.size());

	Claim &mine = s_claim[entindex()];
	float skill = LsSkill();
	float best = -1.0e9f;
	const HidingSpot *pBest = nullptr;
	bool bestStand = false;
	for (int k = 0; k < 32; k++)
	{
		const HidingSpot *spot = int(spots.list.size()) <= 32 ? (k < int(spots.list.size()) ? spots.list[k] : nullptr)
			: spots.list[RANDOM_LONG(0, int(spots.list.size()) - 1)];
		if (!spot)
			break;
		// (marked by a person: those first, however many others there are)
		if (hints > 0 && k < 16)
			spot = marked[RANDOM_LONG(0, hints - 1)];
		const Vector &at = *spot->GetPosition();
		float score = RANDOM_FLOAT(0.0f, 0.2f + 0.4f * (1.0f - skill));
		// the others' spots
		float mate = 1.0e9f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || BotRelationship(p) != BOT_TEAMMATE)
				continue;
			float d = float((p->pev->origin - at).Length());
			// (one on the move won't be there by then)
			if (p->pev->velocity.Make2D().IsLengthGreaterThan(100.0f))
				d += 150.0f;
			mate = Q_min(mate, d);
			if (s_claim[i].until > now && s_claim[i].until < now + 120.0f)
				mate = Q_min(mate, float((s_claim[i].spot - at).Length()));
			if (p->IsBot())
				if (const Vector *goal = static_cast<CCSBot *>(p)->LsHideGoal())
					mate = Q_min(mate, float((*goal - at).Length()));
		}
		if (mate < APART)
			score -= 1.5f;
		else if (mate < 600.0f)
			score -= 0.4f * (600.0f - mate) / (600.0f - APART);
		score -= 0.25f * Q_min(2.0f, float((at - pev->origin).Length()) / 1500.0f);
		if (now - mine.lastAt < 45.0f && (at - mine.last).IsLengthLessThan(150.0f))
			score -= 0.6f;
		if (spot->GetFlags() & LS_SPOT_HINT)
			score += 0.5f;
		if (spot->IsIdealSniperSpot())
			score += 0.1f;
		if (score + 2.0f < best)
			continue;
		// what it sees, sat there
		Vector eye = at + Vector(0, 0, 30.0f);
		float sight = 0.0f;
		Vector shown[3];
		int nShown = 0;
		// (nothing from down there: stood up, over a window's sill)
		bool stand = true;
		for (int q = 0; q < n && stand; q++)
			stand = !Clear(eye, pts[q]);
		if (stand)
			eye.z += 23.0f;
		for (int q = 0; q < n; q++)
		{
			float d = float((pts[q] - at).Length());
			if (!Clear(eye, pts[q]))
				continue;
			sight += (seen[q] ? 1.5f : 0.6f) * (d < 500.0f ? 0.2f : d < 900.0f ? 0.6f : 1.0f);
			if (seen[q] ? nShown < 3 : nShown < 2)
				shown[nShown++] = pts[q];
		}
		// (marked by a person: taken at their word)
		if ((spot->GetFlags() & LS_SPOT_HINT) && spot->IsIdealSniperSpot())
			sight = Q_max(sight, 2.5f);
		if (sight <= 0.0f)
			continue;
		score += 2.0f * Q_min(1.0f, sight / 6.0f);
		// a step to the side: out of their sight
		float cover = 0.0f;
		for (int q = 0; q < nShown; q++)
		{
			Vector dir = (shown[q] - at).Normalize();
			Vector side(-dir.y, dir.x, 0.0f);
			bool hid = false;
			for (int way = -1; way <= 1 && !hid; way += 2)
			{
				TraceResult tr;
				UTIL_TraceLine(eye, eye + side * (64.0f * way), ignore_monsters, nullptr, &tr);
				hid = tr.flFraction < 1.0f || !Clear(eye + side * (64.0f * way), shown[q]);
			}
			cover += hid ? 1.0f : 0.0f;
		}
		if (nShown)
			score += 0.8f * cover / nShown;
		// out on the floor
		int open = 0;
		for (int q = 0; q < 8; q++)
			open += Clear(eye, eye + Vector(BotCOS(q * 45.0f), BotSIN(q * 45.0f), 0.0f) * 100.0f) ? 1 : 0;
		if (open >= 7)
			score -= 0.8f;
		if (score > best)
		{
			best = score;
			pBest = spot;
			bestStand = stand;
		}
	}
	// (nothing but crowded or blind ones)
	if (!pBest || best < -0.2f)
		return false;
	*out = *pBest->GetPosition();
	mine.last = out[0];
	mine.lastAt = now;
	mine.spot = *out;
	mine.stand = bestStand;
	mine.until = now + 25.0f;
	return true;
}

// At its spot: on its feet (a sill it can't see over sat down), not crouched
bool CCSBot::LsSnipeStands() const
{
	const Claim &c = s_claim[ENTINDEX(ENT(pev))];	// (entindex() isn't const: Visual Studio)
	return cv_bot_ls_snipe.value > 0.0f && c.stand && IsSniping() && (pev->origin - c.spot).Make2D().IsLengthLessThan(60.0f);
}

// A sniper with no bomb or hostages to mind: to a spot, or (false) hunting
bool CCSBot::LsSnipeIdle()
{
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || !IsSniper() || LsZpOn() || LsZeOn() || !m_lastKnownArea)
		return false;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	int round = LsRoundSerial();
	int style = LsStyle();
	float odds = 0.9f - 0.45f * LsAggro() + (style == LS_STYLE_AWPER || style == LS_STYLE_CAMPER ? 0.15f : style == LS_STYLE_RUSHER ? -0.25f : 0.0f);
	// (sat at one and nobody came: gone looking, mostly; the last one left too)
	if (c.round == round && now - c.wentAt < 60.0f && GetTimeSinceLastSawEnemy() > now - c.wentAt)
		odds *= 0.35f;
	if (!GetFriendsRemaining())
		odds *= 0.6f;
	// (time short: some go in after them where there's a way on foot; the rest have a look from somewhere else)
	float left = LsTimeLeft();
	bool late = left < 45.0f;
	if (late && m_lastKnownArea)
	{
		odds = 1.0f;
		if (RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.5f * LsAggro())
		{
			CBasePlayer *pNear = nullptr;
			float nearest = 1.0e9f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || !p->IsAlive() || !IsEnemy(p) || (p->pev->origin - pev->origin).Length() >= nearest)
					continue;
				nearest = float((p->pev->origin - pev->origin).Length());
				pNear = p;
			}
			PathCost cost(this, FASTEST_ROUTE, true);
			CNavArea *to = pNear ? TheNavAreaGrid.GetNearestNavArea(&pNear->pev->origin) : nullptr;
			if (to && NavAreaTravelDistance(m_lastKnownArea, to, cost) >= 0.0f)
			{
				// (about where they'd be, not a beeline to them)
				Vector at = *to->GetCenter();
				SetTask(SEEK_AND_DESTROY);
				Run();
				MoveTo(&at, FASTEST_ROUTE);
				LsWhy("time's short: goes in");
				return true;
			}
		}
	}
	// (low gravity - a scoutzknivez: the fight's in the air, a spot's only a moment's rest)
	static cvar_t *s_gravity = nullptr;
	if (!s_gravity)
		s_gravity = CVAR_GET_POINTER("sv_gravity");
	bool air = s_gravity && s_gravity->value < 500.0f;
	if (air)
		odds *= 0.35f;
	// (deathmatch: now and then, and not for long; the Fun mode says deathmatch too, but it's rounds)
	bool dm = LsSolo() && !LsIoOn();
	if (dm)
		odds *= 0.4f;
	if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
		return false;
	Vector spot;
	if (!LsSnipePick(m_lastKnownArea, 2000.0f, &spot))
		return false;
	c.round = round;
	c.wentAt = now;
	SetTask(MOVE_TO_SNIPER_SPOT);
	Run();
	Hide(&spot, dm || air || late ? RANDOM_FLOAT(5.0f, 9.0f) : RANDOM_FLOAT(12.0f, 22.0f), true);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("to a sniper spot");
	return true;
}

// Scoped, and the shot not there yet: the crosshair on the sill they're behind, above or below them, still
// swinging, or on someone running across - a person waits for it, the better ones longer; a new player fires
bool CCSBot::LsSnipeHoldFire()
{
	// (ls_snipe holdtest's sniper: only the test fires)
	if (s_ht.stage >= 0 && entindex() == s_ht.s && !s_htCalling)
		return true;
	if (LsScopeHelp() <= 0.0f || !IsUsingScope() || !m_enemy.IsValid() || LsZpOn())
		return false;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time, skill = LsSkill();
	Vector eye = GetEyePosition();
	float range = float((m_enemy->pev->origin - eye).Length());
	if (range < 350.0f)
		return false;
	if (now - c.holdLast > 1.0f)
		c.holdSince = now;
	c.holdLast = now;
	// (Zombie Escape: r13's order, untouched - the settle timer first, the wall after it. There the AWP and scout are for
	// knocking zombies back through fences and gaps, not for a duel: the edge rule and the wall check before the timer were
	// made for classic, and on dustwood they went with fewer escapes - 3 of 9 rounds against r13's 4 of 6)
	if (LsZeOn())
	{
		if (now - c.holdSince > 0.3f + 1.7f * skill)
		{
			c.holdSince = now + 0.2f;
			return false;
		}
		UTIL_MakeVectors(pev->v_angle);
		Vector zf = gpGlobals->v_forward;
		Vector zat = eye + zf * range;
		float zlo = m_enemy->pev->origin.z - 30.0f * (1.0f - 0.6f * skill), zhi = m_enemy->pev->origin.z + m_enemy->pev->view_ofs.z + 6.0f - 8.0f * skill;
		if (zat.z < zlo || zat.z > zhi)
			return true;
		if (Q_fabs(m_lookYawVel) > 12.0f + 30.0f * (1.0f - skill))
			return true;
		if (skill > 0.2f)
		{
			TraceResult tr;
			UTIL_TraceLine(eye, eye + zf * (range - 40.0f), ignore_monsters, edict(), &tr);
			if (tr.flFraction < 1.0f && !(tr.pHit && FClassnameIs(tr.pHit, "func_breakable")))
				return true;
		}
		if (skill > 0.45f && range > 800.0f)
		{
			Vector v = m_enemy->pev->velocity;
			v.z = 0.0f;
			Vector across(-zf.y, zf.x, 0.0f);
			if (Q_fabs(DotProduct(v, across)) > 140.0f && now - c.holdSince < 0.9f)
				return true;
		}
		return false;
	}
	UTIL_MakeVectors(pev->v_angle);
	Vector fwd = gpGlobals->v_forward;
	// the wall, the door in front of them: no shot - however long it's waited (a long wait used to let one go into
	// the mid doors with only an edge of someone showing through the gap)
	if (skill > 0.2f)
	{
		TraceResult tr;
		UTIL_TraceLine(eye, eye + fwd * (range - 40.0f), ignore_monsters, edict(), &tr);
		if (tr.flFraction < 1.0f && !(tr.pHit && FClassnameIs(tr.pHit, "func_breakable")))
		{
			c.holdSince = now;	// (the wait for the crosshair to settle starts once the line's open: r14's first cut let the
								// time spent at a wall count, and fired the instant the line opened, crosshair still moving)
			return true;
		}
	}
	// only an edge of them showing a long way off - a shoulder past a door, a gap: the shot at the middle of them goes into
	// what's in front of them (traced: a third of the long AWP shots, nearly all misses); it waits for more of them
	if (cv_bot_ls_snipe_edge.value > 0.0f && range > 700.0f && skill > 0.2f && !Clear(eye, m_enemy->pev->origin) && !Clear(eye, m_enemy->pev->origin + Vector(0, 0, 22.0f)))
	{
		c.holdSince = now;
		return true;
	}
	// its view knocked by a hit (a flinch: up to 12 degrees, gone in about half a second): the better ones let it settle,
	// not a shot that goes where the flinch put it
	if (cv_bot_ls_snipe_flinch.value > 0.0f && skill > 0.3f && pev->punchangle.Length() > 1.5f + 4.0f * (1.0f - skill))
		return true;
	if (now - c.holdSince > 0.3f + 1.7f * skill)
	{
		c.holdSince = now + 0.2f;	// (long enough: lets it go, and starts over)
		return false;
	}
	// up and down as well as across (the trigger only looked across)
	Vector at = eye + fwd * range;
	// (the crosshair over them or under their feet: the better ones wait till it's on the body)
	float lo = m_enemy->pev->origin.z - 30.0f * (1.0f - 0.6f * skill), hi = m_enemy->pev->origin.z + m_enemy->pev->view_ofs.z + 6.0f - 8.0f * skill;
	if (at.z < lo || at.z > hi)
		return true;
	if (Q_fabs(m_lookYawVel) > 12.0f + 30.0f * (1.0f - skill))
		return true;
	// running across, a long way off: it waits for them to stop or turn - unless they're about to be out of view (a
	// gap, a doorway they're crossing): then the shot's now, with the crosshair on them, or not at all
	if (skill > 0.45f && range > 800.0f)
	{
		Vector v = m_enemy->pev->velocity;
		v.z = 0.0f;
		Vector across(-fwd.y, fwd.x, 0.0f);
		bool going = cv_bot_ls_snipe_gap.value > 0.0f && !Clear(eye, m_enemy->pev->origin + v * 0.3f);
		if (!going && Q_fabs(DotProduct(v, across)) > 140.0f && now - c.holdSince < 0.9f)
			return true;
	}
	return false;
}

// Its shot's gone and the bolt's coming back: a step behind something (or down behind it), as people do who
// want to see the next one. False: nothing to get behind, or it just stands there
bool CCSBot::LsSnipeStepOut()
{
	if (cv_bot_ls_snipe.value <= 0.0f || !m_enemy.IsValid() || IsUsingLadder())
		return false;
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (now - c.peekAt > 1.0f)
		c.peek = 0;
	c.peekAt = now;
	if (c.peek == 0)
	{
		if (c.opening)
			LsWhy("opening hold: shot");
		c.peek = -1;
		if (RANDOM_FLOAT(0.0f, 1.0f) > 0.3f + 0.6f * LsSkill() || !(pev->flags & FL_ONGROUND))
			return false;
		Vector from = m_enemy->pev->origin + m_enemy->pev->view_ofs;
		c.home = pev->origin;
		// down behind it
		TraceResult tr;
		if (!(pev->flags & FL_DUCKING) && !Clear(from, pev->origin + Vector(0, 0, -6.0f)))
		{
			c.peek = 1;
			c.hide = pev->origin;
			c.hideDuck = true;
		}
		float turn = float(RANDOM_LONG(0, 7)) * 45.0f;
		for (float out = 40.0f; out <= 88.0f && c.peek < 0; out += 24.0f)
			for (int k = 0; k < 8; k++)
			{
				Vector to = pev->origin + Vector(BotCOS(turn + k * 45.0f), BotSIN(turn + k * 45.0f), 0.0f) * out;
				if (Clear(from, to + pev->view_ofs) || Clear(from, to))
					continue;
				UTIL_TraceHull(pev->origin, to, dont_ignore_monsters, (pev->flags & FL_DUCKING) ? head_hull : human_hull, edict(), &tr);
				if (tr.flFraction < 1.0f || tr.fStartSolid)
					continue;
				UTIL_TraceLine(to, to - Vector(0, 0, 64.0f), ignore_monsters, edict(), &tr);
				if (tr.flFraction >= 1.0f)
					continue;
				c.peek = 1;
				c.hide = to;
				c.hideDuck = false;
				break;
			}
		if (c.peek == 1)
			LsWhy(c.hideDuck ? "bolt: down" : "bolt: out of sight");
	}
	if (c.peek != 1)
		return false;
	c.peekFrom = now + 0.01f;
	if (c.hideDuck)
		Crouch();
	else if ((c.hide - pev->origin).Make2D().IsLengthGreaterThan(10.0f))
		MoveTowardsPosition(&c.hide);
	return true;
}

// ...and back out for another look, not to quite the same place (true: at it)
bool CCSBot::LsSnipePeekBack()
{
	Claim &c = s_claim[entindex()];
	float now = gpGlobals->time;
	if (c.peek <= 0 || now - c.peekAt > 1.0f)
		return false;
	c.peekAt = now;
	if (c.peek == 1)
	{
		c.peek = 2;
		c.peekFrom = now + RANDOM_FLOAT(0.1f, 0.9f) * (1.3f - LsAggro());
		if (!c.hideDuck)
			c.home = c.home + (c.home - c.hide) * RANDOM_FLOAT(-0.2f, 0.25f);
	}
	if (now < c.peekFrom)
		return true;
	if (IsEnemyVisible() || now - c.peekFrom > 1.5f || (!c.hideDuck && (c.home - pev->origin).Make2D().IsLengthLessThan(12.0f)))
	{
		if (c.hideDuck)
			StandUp();
		c.peek = 0;
		return false;
	}
	if (c.hideDuck)
		StandUp();
	else
	{
		// (back out with the scope down - it came back up with the bolt: up again once it's stood still with them
		// in view)
		if (IsUsingScope() && !m_bResumeZoom)
		{
			m_iFOV = pev->fov = DEFAULT_FOV;
			ResetMaxSpeed();
		}
		MoveTowardsPosition(&c.home);
	}
	return true;
}

// The side's AWP: once there's the money, about one a side buys one - the ones who like it (an AWPer's
// style, a sniper's favourites), else now and then the one on the team who'd most like to. Not every
// round, not on a close map, not on a save. True: it asked for one
static int s_awpRound[2] = { -1, -1 }, s_awpBy[2][2];
bool CCSBot::LsBuyAwp()
{
	if (!LsFight() || cv_bot_ls_snipe.value <= 0.0f || LsSolo() || !TheCSBots()->AllowSnipers() || LsSavingMoney() || m_bHasPrimary
		|| m_iAccount < 4750 + 650 || LsMapLean() < 0 || !LsTeamGame())
		return false;
	int side = m_iTeam == CT ? 1 : 0, round = LsRoundSerial();
	if (s_awpRound[side] != round)
	{
		s_awpRound[side] = round;
		s_awpBy[side][0] = s_awpBy[side][1] = 0;
	}
	// how much this one wants it: its style, its favourites, its own taste, and how good it is
	auto taste = [](CCSBot *b) {
		float t = 0.55f * b->LsTrait(0x5A01) + 0.25f * b->LsSkill();
		if (b->LsStyle() == LS_STYLE_AWPER)
			t += 0.8f;
		const BotProfile *pr = b->GetProfile();
		if (pr && pr->GetWeaponPreferenceCount() && (pr->GetWeaponPreference(0) == WEAPON_AWP || pr->GetWeaponPreference(0) == WEAPON_SCOUT))
			t += 0.6f;
		return t;
	};
	float mine = taste(this);
	// (already one on the side, or on its way: a second only for a keen one, now and then)
	int have = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == this || !p->IsAlive() || p->m_iTeam != m_iTeam)
			continue;
		for (CBasePlayerItem *it = p->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT]; it; it = it->m_pNext)
			have += (it->m_iId == WEAPON_AWP) ? 1 : 0;
	}
	have += (s_awpBy[side][0] != 0) + (s_awpBy[side][1] != 0);
	if (have >= 2 || (have == 1 && !(mine > 1.1f && LsTrait(0x5A02 + round % 7) < 0.3f)))
		return false;
	// (none yet: the keenest bot that could, unless nobody's keen this round)
	if (have == 0 && mine < 0.9f)
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsBot() || !p->IsAlive() || p->m_iTeam != m_iTeam || p->m_bHasPrimary || p->m_iAccount < 4750 + 650)
				continue;
			if (taste(static_cast<CCSBot *>(p)) > mine)
				return false;
		}
		if (mine < 0.45f || LsTrait(0x5A03 + round % 11) > 0.75f)
			return false;
	}
	s_awpBy[side][s_awpBy[side][0] ? 1 : 0] = entindex();
	ClientCommand("awp");
	LsWhy("buys the side's AWP");
	return true;
}

// A fight from a spot is over: another one near by (false: none)
bool CCSBot::LsSnipeMoveOn()
{
	// (the opening hold: they know it's there now - on with the round)
	Claim &o = s_claim[entindex()];
	if (o.opening)
	{
		// (hit, or nearly out of its time: on with the round; else back on the line for the next one through)
		if (GetTimeSinceAttacked() < 3.0f || gpGlobals->time > o.openUntil - 3.0f || !LsOpeningResume())
		{
			o.opening = false;
			Idle();
			LsWhy(GetTimeSinceAttacked() < 3.0f ? "opening hold: done (hit)" : "opening hold: done (time)");
		}
		return true;
	}
	if (TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEATHMATCH || (LsSolo() && !LsIoOn()) || !m_lastKnownArea)
		return false;
	Vector spot;
	if (!LsSnipePick(m_lastKnownArea, 800.0f, &spot))
		return false;
	s_claim[entindex()].wentAt = gpGlobals->time;
	SetTask(MOVE_TO_SNIPER_SPOT);
	Run();
	Hide(&spot, RANDOM_FLOAT(10.0f, 18.0f), true);
	SetDisposition(OPPORTUNITY_FIRE);
	LsWhy("another sniper spot");
	return true;
}

// Trace: each sniper rifle shot - what pulled the trigger (LsShotTag), at whom, how far, and how much of them showed
// from its eyes (the chest, the head, or none: a blind shot)
void CCSBot::LsShotNote()
{
	if (cv_bot_ls_trace.value <= 0.0f || !IsAlive())
		return;
	CBasePlayerWeapon *gun = GetActiveWeapon();
	int clip = gun ? gun->m_iClip : -1, id = gun ? gun->m_iId : 0;
	if (clip >= 0 && m_lsShotClip >= 0 && clip < m_lsShotClip && id == m_lsShotGun && IsUsingSniperRifle())
	{
		const char *why = gpGlobals->time - m_lsShotWhyAt < 0.3f ? m_lsShotWhy : "untagged";
		// (whom: the enemy nearest its crosshair)
		Vector eye = GetEyePosition();
		UTIL_MakeVectors(pev->v_angle);
		CBasePlayer *best = nullptr;
		float bestCos = 0.97f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsAlive() || BotRelationship(p) != BOT_ENEMY)
				continue;
			Vector to = p->pev->origin - eye;
			float len = float(to.Length());
			float cs = len > 1.0f ? float(DotProduct(gpGlobals->v_forward, to / len)) : 0.0f;
			if (cs > bestCos)
			{
				bestCos = cs;
				best = p;
			}
		}
		// (how much of them showed: judged a frame before the shot, on the one it was at - after it, a kill's gone)
		static const char *const shows[] = { "nobody near the crosshair", "none", "legs", "head", "chest" };
		const char *showed = shows[clamp(m_lsShotFoeShow, 0, 4)];
		float range = m_lsShotFoeRange;
		// (hit: the one nearest the crosshair a frame ago lost health)
		CBasePlayer *prev = m_lsShotFoe ? UTIL_PlayerByIndex(m_lsShotFoe) : nullptr;
		bool hit = prev && (!prev->IsAlive() || prev->pev->health < m_lsShotFoeHp);
		best = m_lsShotFoe ? UTIL_PlayerByIndex(m_lsShotFoe) : nullptr;
		LsTraceNote(UTIL_VarArgs("sniper shot: %s, %s %.0f, showed %s, %s, saw them %.1f s ago, punch %.1f, hit %.1f s ago, turning %.0f, speed %.0f, %s", why, best ? "at" : "-", range, showed,
			IsEnemyVisible() ? "enemy in view" : "enemy not in view", GetTimeSinceLastSawEnemy(), m_lsShotPunch, Q_min(99.0f, GetTimeSinceAttacked()), m_lsShotTurn, m_lsShotSpeed, hit ? "hit" : "missed"));
	}
	m_lsShotClip = clip;
	m_lsShotGun = id;
	// (who's nearest the crosshair now, and their health: next frame's shot is judged by it)
	m_lsShotFoe = 0;
	m_lsShotPunch = float(pev->punchangle.Length());
	m_lsShotTurn = Q_fabs(m_lookYawVel);
	m_lsShotSpeed = float(pev->velocity.Length2D());
	if (IsUsingSniperRifle())
	{
		Vector eye = GetEyePosition();
		UTIL_MakeVectors(pev->v_angle);
		float bestCos = 0.97f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || !p->IsAlive() || BotRelationship(p) != BOT_ENEMY)
				continue;
			Vector to = p->pev->origin - eye;
			float len = float(to.Length());
			float cs = len > 1.0f ? float(DotProduct(gpGlobals->v_forward, to / len)) : 0.0f;
			if (cs > bestCos)
			{
				bestCos = cs;
				m_lsShotFoe = i;
				m_lsShotFoeHp = p->pev->health;
			}
		}
		m_lsShotFoeShow = 0;
		CBasePlayer *foe = m_lsShotFoe ? UTIL_PlayerByIndex(m_lsShotFoe) : nullptr;
		if (foe)
		{
			Vector o = foe->pev->origin;
			m_lsShotFoeRange = float((o - eye).Length());
			m_lsShotFoeShow = Clear(eye, o) ? 4 : Clear(eye, o + Vector(0, 0, 22.0f)) ? 3 : Clear(eye, o - Vector(0, 0, 26.0f)) ? 2 : 1;
		}
	}
}
