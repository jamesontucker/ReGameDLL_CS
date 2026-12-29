/*
*   Loner-Strike: Zombie Escape's moves that help in every mode, shared (round 47)
*
*   - stuck-link cuts: a link a bot stands at getting nowhere (a player clip the nav was learned across, a teleport's
*     link it can't get into, a drop over a railing, any link it's stood at long enough) is out of every path for a while,
*     for everyone; outside Zombie Escape it is back the moment anybody crosses it, never where a door or other brush
*     entity stands across, and a clip must be higher than a crouch-jump
*   - soft-floor crouch: across a floor that breaks when run over, crouched
*   - breakable aim: the nearest part of a breakable's brush in sight (not its box's middle), no shot that lands on a
*     fragile floor behind it, careful shots near one (outside Zombie Escape: only
*     the aim point moves - the middle as before where every other shot would land on a fragile floor)
*   - the fragile-floor path cost (one at a time at a ladder stays Zombie Escape's: bot_ls_ze_ladder_queue)
*
*   Each skill is on per mode (one bit a mode, LSK_*): bot_ls_stuck_cut, bot_ls_soft_crouch, bot_ls_break_aim,
*   bot_ls_fragile_cost (+ bot_ls_fragile_amount). Zombie Escape keeps its own switches (bot_ls_ze_off's bits,
*   bot_ls_ze_fragile_cost, bot_ls_ze_ladder_queue) and calls these from cs_bot_ls_ze.cpp: its bits here are ignored.
*/
#include "precompiled.h"
#include <vector>

// Mode bits: 1 Classic on a stock map, 2 Classic on any other de_/cs_/as_/es_ map, 4 Fun (map I/O on: fun_ maps), 8 Jailbreak
// (jail_/jb_ maps), 16 Zombie Plague, 32 Deathrun, 64 Zombie Escape (its own switches), 128 anything else, 256 Last Stand
// Defaults by the A/B sims (round 47): stock Classic maps exactly as they were (no cut was ever called for there); stuck-link
// cuts on custom Classic maps and Zombie Plague - not Fun (no win shown: once doors and jumpable walls were left alone
// it hardly ever cut), not Jailbreak (prisoners at their shut cells are waiting, and cut
// links had more of them leave the cells) nor Deathrun (its course code owns gaps, drops and waits); soft floors and the
// breakable aim in every mode but stock Classic and the rest. 0 off everywhere.
// Last Stand (256, its own bit since the ls_lab pass: it was "the rest", 128, where both skills are off) has the stuck-link
// cuts and the ladder queue on: no conflict - its holds (defend / capture goals) count as waiting, its barricades are
// brush entities a cut never goes across, and creatures aren't bots. Its stuck lines log there now (bot_ls_stuck_log)
cvar_t cv_bot_ls_stuck_cut = { "bot_ls_stuck_cut", "274", 0, 274.0f, nullptr };
cvar_t cv_bot_ls_soft_crouch = { "bot_ls_soft_crouch", "62", 0, 62.0f, nullptr };
cvar_t cv_bot_ls_break_aim = { "bot_ls_break_aim", "62", 0, 62.0f, nullptr };
cvar_t cv_bot_ls_fragile_cost = { "bot_ls_fragile_cost", "0", 0, 0.0f, nullptr };
// (what a path pays there, outside Zombie Escape - its own is bot_ls_ze_fragile_cost)
cvar_t cv_bot_ls_fragile_amount = { "bot_ls_fragile_amount", "6000", 0, 6000.0f, nullptr };
// (one at a time at a ladder a teammate's on, gun back the way it came - Zombie Escape's bot_ls_ze_ladder_queue: custom
// Classic maps (bit 2) - de_rats4_final's ladders 19 crowdings in 10 min to 3, stuck time 501 s to 229, rounds and kills
// holding; a link across a gap costs 250 + 4 x its width, unless it's a teleport or a ride - Zombie Escape's
// bot_ls_ze_gap_cost: off everywhere, de_rats4_final's bots took long ways round (stuck 266 s to 657, kills 36 to 19))
cvar_t cv_bot_ls_ladder_queue = { "bot_ls_ladder_queue", "258", 0, 258.0f, nullptr };
cvar_t cv_bot_ls_gap_cost = { "bot_ls_gap_cost", "0", 0, 0.0f, nullptr };
// (flat nav ladders - no height from the nav's generation - get their func_ladder's height back, once a nav: Zombie
// Escape's bot_ls_ze_ladder_mend, by mode; off by default)
cvar_t cv_bot_ls_ladder_mend = { "bot_ls_ladder_mend", "0", 0, 0.0f, nullptr };
// (tests: 1 cuts and links crossed after a cut go to the log - "ls_stuck_cut", "ls_stuck_recross"; 2 also cuts only
// logged, never made - a dry run; 3 as 1, and bots still 30 s logged with what they're doing)
cvar_t cv_bot_ls_stuck_log = { "bot_ls_stuck_log", "0", 0, 0.0f, nullptr };
// (a breakable across a ladder's shaft - a sewer's or a vent's grate over the ladder down, de_cpl_mill's (and de_clan1_mill's)
// two, func_breakable health 1 - stopped at and shot out first, as a person does: LsLadderBreak. By mode: all but Deathrun
// (its course code owns its breakables) and Zombie Escape (its own). Off, bots stood on mill's grate at the ladder's top
// the ladder's 10 s, gave the ladder up for 25 s and came back: nobody ever got into the sewer)
cvar_t cv_bot_ls_ladder_break = { "bot_ls_ladder_break", "415", 0, 415.0f, nullptr };

void LsStuckRegister()
{
	CVAR_REGISTER(&cv_bot_ls_stuck_cut);
	CVAR_REGISTER(&cv_bot_ls_soft_crouch);
	CVAR_REGISTER(&cv_bot_ls_break_aim);
	CVAR_REGISTER(&cv_bot_ls_fragile_cost);
	CVAR_REGISTER(&cv_bot_ls_fragile_amount);
	CVAR_REGISTER(&cv_bot_ls_ladder_queue);
	CVAR_REGISTER(&cv_bot_ls_gap_cost);
	CVAR_REGISTER(&cv_bot_ls_ladder_mend);
	CVAR_REGISTER(&cv_bot_ls_stuck_log);
	CVAR_REGISTER(&cv_bot_ls_ladder_break);
}

int LsZeOff();		// (cs_bot_ls_ze.cpp)
extern cvar_t cv_bot_ls_ze_fragile_cost;
extern cvar_t cv_bot_ls_mapio;
bool LsZeOn();
bool LsIoOn();

// ---- which mode ------------------------------------------------------------------------------

static bool LsStockMap(const char *map)
{
	static const char *const stock[] = { "as_oilrig", "cs_747", "cs_assault", "cs_backalley", "cs_estate", "cs_havana", "cs_italy",
		"cs_militia", "cs_office", "cs_siege", "de_airstrip", "de_aztec", "de_cbble", "de_chateau", "de_dust", "de_dust2", "de_inferno",
		"de_nuke", "de_piranesi", "de_prodigy", "de_storm", "de_survivor", "de_torn", "de_train", "de_vertigo",
		// (Condition Zero's own)
		"cs_downed", "cs_assault_upc", "cs_climb", "de_corruption", "de_fastline", "de_sienna", "de_stadium", "de_tides", "de_truth",
		"de_vostok", "de_secretcamp", "de_dust2_long" };
	char name[64];
	Q_strlcpy(name, map);
	size_t n = Q_strlen(name);
	if (n > 3 && !Q_strcmp(name + n - 3, "_cz"))
		name[n - 3] = '\0';
	for (const char *s : stock)
		if (!Q_stricmp(name, s))
			return true;
	return false;
}

int LsModeKind()
{
	static float s_at = -1.0f;
	static int s_kind = LSK_OTHER;
	if (gpGlobals->time == s_at)
		return s_kind;
	s_at = gpGlobals->time;
	const char *map = STRING(gpGlobals->mapname);
	if (LsZeOn())
		s_kind = LSK_ZE;
	else if (LsLastStand())
		s_kind = LSK_LST;
	else if (LsZpOn())
		s_kind = LSK_ZP;
	else if (LsDrOn())
		s_kind = LSK_DR;
	else if (!Q_strnicmp(map, "jail_", 5) || !Q_strnicmp(map, "jb_", 3))
		s_kind = LSK_JAIL;
	else if (!Q_strnicmp(map, "fun_", 4) || (cv_bot_ls_mapio.value > 0.5f && cv_bot_ls_mapio.value < 1.5f))
		s_kind = LSK_FUN;
	else if (LsStockMap(map))
		s_kind = LSK_CLASSIC_STOCK;
	else if (!Q_strnicmp(map, "de_", 3) || !Q_strnicmp(map, "cs_", 3) || !Q_strnicmp(map, "as_", 3) || !Q_strnicmp(map, "es_", 3))
		s_kind = LSK_CLASSIC_CUSTOM;
	else
		s_kind = LSK_OTHER;
	return s_kind;
}

bool LsSkillOn(const cvar_t &cv)
{
	int kind = LsModeKind();
	return kind != LSK_ZE && LsFight() && (int(cv.value) & kind) != 0;
}

// ---- stuck-link cuts ---------------------------------------------------------------------------

struct LsCut { unsigned int from, to; float at, until; bool recrossed; };
// (a spot - the area a cut link leaves from - cut 3 times this map, or where a cut was crossed again: no more cuts there
// this map. de_westwood's one clip corner was cut 89 times in 10 min, 12 of them crossed again)
struct LsCutSpot { unsigned int area; int cuts; bool done; };
static std::vector<LsCutSpot> s_cutSpots;
static bool s_cutRefused = false;
static std::vector<LsCut> s_cuts;	// out of the paths now (64 at most)
static std::vector<LsCut> s_cutLog;	// (tests: every cut this map, to see who crosses it after)
static int s_cutsFor = -1;
static int s_cutsMade = 0, s_cutsRecrossed = 0;

static void LsCutsFresh()
{
	if (s_cutsFor != g_lsNavLoads)
	{
		s_cuts.clear();
		s_cutLog.clear();
		s_cutSpots.clear();
		s_cutsFor = g_lsNavLoads;
	}
}

bool LsStuckCutHas(const CNavArea *from, const CNavArea *to)
{
	LsCutsFresh();
	for (auto &c : s_cuts)
		if (c.from == from->GetID() && c.to == to->GetID())
			return true;
	return false;
}

int LsStuckCutCount()
{
	LsCutsFresh();
	return int(s_cuts.size());
}

void LsStuckCutAdd(const CNavArea *from, const CNavArea *to, float secs)
{
	if (!from || !to)
		return;
	LsCutsFresh();
	float now = gpGlobals->time;
	for (auto &c : s_cuts)
		if (c.from == from->GetID() && c.to == to->GetID())
		{
			c.at = now;
			c.until = now + secs;
			return;
		}
	if (s_cuts.size() >= 64)
		s_cuts.erase(s_cuts.begin());
	s_cuts.push_back({ from->GetID(), to->GetID(), now, now + secs, false });
}

bool LsStuckCutOut(const CNavArea *from, const CNavArea *to)
{
	if (s_cuts.empty() || s_cutsFor != g_lsNavLoads || !from || !to)
		return false;
	float now = gpGlobals->time;
	for (auto &c : s_cuts)
		if (c.from == from->GetID() && c.to == to->GetID())
			return now < c.until && now >= c.at - 1.0f;
	return false;
}

bool LsStuckCuts()
{
	return !s_cuts.empty() && s_cutsFor == g_lsNavLoads;
}

// a cut the generic check made (not Zombie Escape's: its own echo): logged for the tests
static float s_cutSecs = 90.0f;
static const char *s_cutWhy = "";
static LsCutSpot *LsCutSpotOf(unsigned int area)
{
	for (auto &c : s_cutSpots)
		if (c.area == area)
			return &c;
	if (s_cutSpots.size() >= 512)
		return nullptr;
	s_cutSpots.push_back({ area, 0, false });
	return &s_cutSpots.back();
}
static void LsStuckCutLink(const CNavArea *from, const CNavArea *to)
{
	LsCutsFresh();
	LsCutSpot *spot = LsCutSpotOf(from->GetID());
	if (spot && spot->done)
	{
		s_cutRefused = true;
		return;
	}
	if (spot && ++spot->cuts >= 3)
		spot->done = true;
	bool dry = cv_bot_ls_stuck_log.value > 1.5f && cv_bot_ls_stuck_log.value < 2.5f;
	if (!dry)
		LsStuckCutAdd(from, to, s_cutSecs);
	s_cutsMade++;
	if (cv_bot_ls_stuck_log.value > 0.0f)
	{
		bool have = false;
		for (auto &c : s_cutLog)
			if (c.from == from->GetID() && c.to == to->GetID())
			{
				c.at = gpGlobals->time;
				c.until = gpGlobals->time + s_cutSecs;
				have = true;
			}
		if (!have && s_cutLog.size() < 512)
			s_cutLog.push_back({ from->GetID(), to->GetID(), gpGlobals->time, gpGlobals->time + s_cutSecs, false });
		UTIL_LogPrintf("ls_stuck_cut %u %u (why \"%s\") (kind %d) (dry %d) (at %.0f %.0f %.0f)\n", from->GetID(), to->GetID(), s_cutWhy, LsModeKind(),
			int(dry), from->GetCenter()->x, from->GetCenter()->y, from->GetCenter()->z);
	}
}

// (tests: a bot going from one area into the next over a link that was cut - the cut was wrong, or the way was
// only blocked a moment)
static unsigned int s_prevArea[MAX_CLIENTS + 1];	// (by id: never a pointer into a nav that's gone)
static void LsStuckWatch(CCSBot *me, const CNavArea *now)
{
	int i = me->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return;
	unsigned int was = s_prevArea[i], is = now ? now->GetID() : 0u;
	s_prevArea[i] = is;
	if (!was || !is || was == is || s_cutsFor != g_lsNavLoads)
		return;
	// (somebody got across a link that's out: it was only blocked a while - back in the paths. Every mode but Zombie
	// Escape, whose tick doesn't come here)
	for (size_t k = 0; k < s_cuts.size(); k++)
		if (s_cuts[k].from == was && s_cuts[k].to == is)
		{
			s_cuts.erase(s_cuts.begin() + k);
			LsCutSpot *spot = LsCutSpotOf(was);
			if (spot)
				spot->done = true;
			if (cv_bot_ls_stuck_log.value > 0.0f)
				UTIL_LogPrintf("ls_stuck_uncut %u %u (by %d)\n", was, is, i);
			break;
		}
	for (auto &c : s_cutLog)
		if (c.from == was && c.to == is && !c.recrossed)
		{
			c.recrossed = true;
			s_cutsRecrossed++;
			float t = gpGlobals->time;
			UTIL_LogPrintf("ls_stuck_recross %u %u (by %d) (after %.0f) (during %d)\n", c.from, c.to, i, t - c.at, int(t < c.until));
		}
}

// Each think (Zombie Escape's humans: from its own tick): a bot standing still on its path at the same link. A body's
// hull blocked toward the next point where a line isn't (a clip) takes the link out; so does a teleport's link it can't
// get into, a drop it stands at without going over, or any link it's stood at long enough
static float s_softUntil[MAX_CLIENTS + 1];	// (crouched till then: a floor that breaks at a run, or a low gap - LsSoftCrouch)
static float s_stillSince[MAX_CLIENTS + 1];
static Vector s_stillAt[MAX_CLIENTS + 1];
static unsigned int s_stillLink[MAX_CLIENTS + 1];	// (the link it's been at all that time: a new one restarts the clock)
// (a step a crouch-jump should take that no body gets up - a clip over it, an overhang, a ledge higher than the nav
// says: out like a clip, every mode; 0 the old way - a step up is never a bad link)
cvar_t cv_bot_ls_stuck_nobody = { "bot_ls_stuck_nobody", "1", 0, 1.0f, nullptr };
bool LsBodyFloodMove(const Vector &from, const Vector &to2, Vector *out, bool *crouch);	// (cs_bot_ls_ze.cpp)
// (one try: from a standing origin toward a point on the area, a little past its near edge)
static bool LsBodyCrossFrom(const Vector &at, const CNavArea *to, const Vector &aim)
{
	Vector d = aim - at;
	d.z = 0.0f;
	float len = d.Length();
	if (len < 1.0f)
		return true;
	Vector dir = d * (1.0f / len);
	// (something the map moves or breaks in the way - a door, a gate, a barricade - is the door code's, not a wall)
	TraceResult tr;
	for (float up : { 0.0f, JumpCrouchHeight })
	{
		UTIL_TraceHull(at + Vector(0, 0, up), Vector(aim.x, aim.y, at.z + up), ignore_monsters, head_hull, nullptr, &tr);
		if (!tr.fStartSolid && tr.flFraction < 1.0f && tr.pHit && tr.pHit != ENT(0))
			return true;
	}
	for (float extra : { 16.0f, 40.0f, 72.0f })
	{
		if (len + extra > 240.0f)
			break;
		Vector b = at + dir * (len + extra), out;
		bool crouch = false;
		if (!LsBodyFloodMove(at, b, &out, &crouch))
			continue;
		float feet = out.z - (crouch ? 18.0f : HalfHumanHeight);
		if (to->IsOverlapping(&out) && Q_fabs(to->GetZ(&out) - feet) < 40.0f)
			return true;
	}
	return false;
}

// Whether a body gets from that area onto the next at all: from where the stuck one stands, and straight across the
// link at three places along its edge (a corner the stuck one's own line clips isn't a wall) - each a walk, a step,
// a crouch-jump up and across, or over and down; player clips count, as in play. One no body makes any of those ways
// goes, whatever it is (ze_dustwood_lb: humans jumped at a wall for minutes). Zombie Escape's own check and, with
// bot_ls_stuck_nobody, every mode's step rule use it
bool LsBodyCrosses(CCSBot *me, const CNavArea *from, const CNavArea *to)
{
	Vector at = me->pev->origin;
	if (me->pev->flags & FL_DUCKING)
		at.z += HalfHumanHeight - 18.0f;	// (LsBodyFloodMove takes a standing origin)
	Vector p;
	to->GetClosestPointOnArea(&at, &p);
	if (LsBodyCrossFrom(at, to, p))
		return true;
	// (across the edge the two share, or face each other by)
	const Extent *ea = from->GetExtent(), *eb = to->GetExtent();
	float ox0 = Q_max(ea->lo.x, eb->lo.x), ox1 = Q_min(ea->hi.x, eb->hi.x), oy0 = Q_max(ea->lo.y, eb->lo.y), oy1 = Q_min(ea->hi.y, eb->hi.y);
	for (float t : { 0.5f, 0.25f, 0.75f })
	{
		Vector edge(ox0 <= ox1 ? ox0 + (ox1 - ox0) * t : (ox0 + ox1) * 0.5f, oy0 <= oy1 ? oy0 + (oy1 - oy0) * t : (oy0 + oy1) * 0.5f, 0.0f);
		Vector a2, b2;
		from->GetClosestPointOnArea(&edge, &a2);
		to->GetClosestPointOnArea(&edge, &b2);
		Vector way = b2 - a2;
		way.z = 0.0f;
		Vector back = way.IsLengthGreaterThan(1.0f) ? way.Normalize() * 24.0f : Vector(0, 0, 0);
		Vector start(a2.x - back.x, a2.y - back.y, from->GetZ(&a2) + HalfHumanHeight + 1.0f);
		if (!from->IsOverlapping(&start))
			start = Vector(a2.x, a2.y, start.z);
		if (LsBodyCrossFrom(start, to, Vector(b2.x + back.x, b2.y + back.y, b2.z)))
			return true;
	}
	return false;
}

bool LsStuckCheck(CCSBot *me, const LsStuckRules &r)
{
	int mi = me->entindex();
	if (mi < 1 || mi > MAX_CLIENTS || !me->HasPath() || !(me->pev->flags & FL_ONGROUND) || me->IsOnLadder())
		return false;
	float now = gpGlobals->time;
	// (a jiggle on the spot is still still: where it was when the clock started)
	if ((me->pev->origin - s_stillAt[mi]).Make2D().IsLengthGreaterThan(48.0f) || (r.resetWhenWaiting && r.waiting))
	{
		s_stillSince[mi] = now;
		s_stillAt[mi] = me->pev->origin;
		return false;
	}
	if (now - s_stillSince[mi] < r.clipSecs || now < s_stillSince[mi])
		return false;
	int i = me->LsPathIndex();
	if (i < 1 || i >= me->LsPathLength())
		return false;
	// (standing on the next point and getting no further: it's the link on from there it can't take)
	if (r.advanceWhenAt && i + 1 < me->LsPathLength() && (me->LsPathPos(i) - me->pev->origin).Make2D().IsLengthLessThan(32.0f))
		i++;
	CNavArea *from = me->LsPathArea(i - 1), *to = me->LsPathArea(i);
	Vector next = me->LsPathPos(i);
	unsigned int linkKey = (from ? from->GetID() * 65536u : 0u) + (to ? to->GetID() : 0u);
	if (linkKey != s_stillLink[mi])
	{
		s_stillLink[mi] = linkKey;
		s_stillSince[mi] = now;
		return false;
	}
	Vector d = next - me->pev->origin;
	d.z = 0.0f;
	float dist = d.Length();
	float still = now - s_stillSince[mi];
	// (a door, a gate, a breakable or a mover in the way - shut cell doors, a door the map opens later: waiting on it, the
	// door code's or the mode's to deal with, never a bad link - jb_temple's prisoners had their cell door's links cut)
	if (r.skipMovers && still >= Q_min(r.clipSecs, 3.0f) && dist > 1.0f)
	{
		Vector dir = d * (1.0f / dist);
		TraceResult tm;
		Vector a = me->pev->origin, b = a + dir * Q_min(dist + 16.0f, 120.0f);
		UTIL_TraceHull(a, b, ignore_monsters, (me->pev->flags & FL_DUCKING) ? head_hull : human_hull, me->edict(), &tm);
		if (!tm.fStartSolid && tm.flFraction < 1.0f && tm.pHit && tm.pHit != ENT(0) && tm.pHit->v.solid == SOLID_BSP)
		{
			s_stillSince[mi] = now;
			return false;
		}
	}
	// (a body in the way - a creature at the gate, a teammate in the doorway - is a crowd, not a bad link: the clock starts
	// again. Last Stand's defenders stood behind creatures and each other at the gates and inside the base, and the
	// link they waited at went out for two minutes; a quarter of those cuts were crossed again as soon as the crowd moved.
	// Last Stand only: the other modes' cuts are as their sims set them)
	if (LsModeKind() == LSK_LST && still >= Q_min(r.clipSecs, 3.0f) && dist > 1.0f)
	{
		Vector dir = d * (1.0f / dist);
		TraceResult tb;
		Vector a = me->pev->origin, b = a + dir * Q_min(dist + 16.0f, 96.0f);
		UTIL_TraceHull(a, b, dont_ignore_monsters, (me->pev->flags & FL_DUCKING) ? head_hull : human_hull, me->edict(), &tb);
		if (!tb.fStartSolid && tb.flFraction < 1.0f && tb.pHit && tb.pHit != ENT(0) && (tb.pHit->v.flags & (FL_MONSTER | FL_CLIENT)))
		{
			s_stillSince[mi] = now;
			return false;
		}
	}
	auto cut = [&](const char *note) {
		s_stillSince[mi] = now;
		s_cutWhy = note;
		s_cutRefused = false;
		r.cut(from, to);
		if (s_cutRefused)
			return false;
		if (cv_bot_ls_trace.value > 1.0f)
		{
			char buf[96];
			Q_snprintf(buf, sizeof(buf), "%s %s", r.tag, note);
			me->LsTraceNote(buf);
		}
		if (!r.dry)
			me->DestroyPath();
		return true;
	};
	// (a teleport's link - the next point far off - it stands still at: the trigger isn't where a body gets.
	// ze_mario_tower_lg's lower level links to the end through the fall catcher under the map, over a player clip)
	if (r.teleSecs > 0.0f && from && to && from != to && dist > 600.0f && still >= r.teleSecs && !r.waiting)
		return cut("teleport link: can't get in, link out");
	// (any link at all it's been at that long, getting nowhere: a gap jump it doesn't make - ze_blackmesa_cave's catwalk)
	if (r.levelSecs > 0.0f && from && to && from != to && dist <= 300.0f && still >= r.levelSecs && !r.waiting && !me->IsAttacking())
		return cut("link: stuck at it, link out");
	// (a drop - the next area far below - it stands at without going over: over a railing, or a clip above it)
	if (r.dropSecs > 0.0f && from && to && from != to && dist <= 300.0f && still >= r.dropSecs && to->GetZ(&next) < me->GetFeetZ() - 100.0f && !r.waiting)
		return cut("drop: stuck at it, link out");
	if (!r.clip || (r.waiting && r.resetWhenWaiting) || !from || !to || from == to || dist < 8.0f || dist > 300.0f || Q_fabs(next.z - me->GetFeetZ()) > 20.0f)
		return false;
	// (a step jumped up - the next area's edge that much higher - isn't a clip, however long the queue at it:
	// ze_jurassicpark4's only way up its rocks went out for everyone)
	Vector edge;
	to->GetClosestPointOnArea(&me->pev->origin, &edge);
	if (edge.z > me->GetFeetZ() + StepHeight && edge.z < me->GetFeetZ() + JumpCrouchHeight + 6.0f)
	{
		// (unless no body gets up it at all, from here or across the link: the jump at it would go on for ever)
		if (cv_bot_ls_stuck_nobody.value <= 0.0f || (r.waiting && r.resetWhenWaiting) || LsBodyCrosses(me, from, to))
			return false;
		return cut("step no body gets up: link out");
	}
	Vector dir = d * (1.0f / dist);
	bool ducked = (me->pev->flags & FL_DUCKING) != 0;
	Vector a = me->pev->origin, b = a + dir * Q_min(dist, 64.0f);
	TraceResult th, tl;
	UTIL_TraceHull(a, b, ignore_monsters, ducked ? head_hull : human_hull, me->edict(), &th);
	if (th.fStartSolid || th.flFraction >= 1.0f || !th.pHit || th.pHit != ENT(0))
		return false;
	// (a slope a body walks up - the clip ramp a mapper lays over stairs - isn't a wall)
	if (th.vecPlaneNormal.z >= 0.7f)
		return false;
	// (not a step or a sill: a step up higher, still blocked)
	Vector up(0, 0, StepHeight + 2.0f);
	UTIL_TraceHull(a + up, b + up, ignore_monsters, ducked ? head_hull : human_hull, me->edict(), &th);
	if (!th.fStartSolid && (th.flFraction >= 1.0f || th.vecPlaneNormal.z >= 0.7f))
		return false;
	// (nor a low gap a crouched body gets through - ze_glacial_facility_dp's way out of the spawn is one: the cut took it
	// out two minutes at a time, and its first switch got pressed half as often)
	if (!ducked)
	{
		Vector ca(a.x, a.y, me->GetFeetZ() + 18.0f + 1.0f), cb(b.x, b.y, ca.z);
		UTIL_TraceHull(ca, cb, ignore_monsters, head_hull, me->edict(), &th);
		if (!th.fStartSolid && th.flFraction >= 1.0f)
		{
			// (crouched through it, then)
			s_softUntil[mi] = now + 1.5f;
			s_stillSince[mi] = now;
			me->Crouch();
			if (cv_bot_ls_trace.value > 1.0f)
			{
				char buf[96];
				Q_snprintf(buf, sizeof(buf), "%s low gap: crouched through", r.tag);
				me->LsTraceNote(buf);
			}
			return false;
		}
	}
	// (and not something to jump onto or over: a clip stands higher than a crouch-jump - fun_allinone's low walls
	// the bots jump were taken out, and crossed while out)
	if (r.clipNeedsTall)
	{
		Vector hi(0, 0, JumpCrouchHeight + 2.0f);
		UTIL_TraceHull(a + hi, b + hi, ignore_monsters, head_hull, me->edict(), &th);
		if (!th.fStartSolid && th.flFraction >= 1.0f)
			return false;
	}
	Vector eyeLow(a.x, a.y, me->GetFeetZ() + 24.0f);
	UTIL_TraceLine(eyeLow, eyeLow + dir * Q_min(dist, 64.0f), ignore_monsters, me->edict(), &tl);
	// (a wall it can see is a clip only if a body could get over it: one higher than a crouch-jump that the link runs through
	// is the nav's mistake all the same - as_oilrig's areas 1600/1599 meet across a 72-high block, and CTs pressed into it on
	// their way to the VIP's zone for over a minute)
	bool tallWall = false;
	if (tl.flFraction < 1.0f)
	{
		Vector hi(0, 0, JumpCrouchHeight + 2.0f);
		TraceResult tt;
		UTIL_TraceHull(a + hi, b + hi, ignore_monsters, head_hull, me->edict(), &tt);
		tallWall = tt.fStartSolid || (tt.flFraction < 1.0f && tt.vecPlaneNormal.z < 0.7f);
		if (!tallWall)
			return false;
	}
	s_stillSince[mi] = now;
	s_cutWhy = tallWall ? "wall: link out, going round" : "clip: link out, going round";
	s_cutRefused = false;
	r.cut(from, to);
	if (s_cutRefused)
		return false;
	// (and the nav's other links across the same wall from round here - a clip wall the nav crossed in several places)
	for (CNavArea *A : TheNavAreaList)
	{
		if ((*A->GetCenter() - me->pev->origin).Make2D().IsLengthGreaterThan(250.0f))
			continue;
		for (int dr = 0; dr < NUM_DIRECTIONS; dr++)
			for (int k = 0; k < A->GetAdjacentCount((NavDirType)dr); k++)
			{
				CNavArea *B = A->GetAdjacentArea((NavDirType)dr, k);
				if (!B || B == A || (A == from && B == to))
					continue;
				Vector pb;
				B->GetClosestPointOnArea(&me->pev->origin, &pb);
				Vector d2 = pb - me->pev->origin;
				d2.z = 0.0f;
				float l2 = d2.Length();
				if (l2 < 8.0f || l2 > 400.0f || Q_fabs(pb.z - me->GetFeetZ()) > 20.0f || DotProduct(d2 * (1.0f / l2), dir) < 0.5f)
					continue;
				Vector dir2 = d2 * (1.0f / l2);
				TraceResult t2, t3;
				UTIL_TraceHull(a, a + dir2 * Q_min(l2, 64.0f), ignore_monsters, ducked ? head_hull : human_hull, me->edict(), &t2);
				if (t2.fStartSolid || t2.flFraction >= 1.0f || t2.pHit != ENT(0) || t2.vecPlaneNormal.z >= 0.7f)
					continue;
				UTIL_TraceLine(eyeLow, eyeLow + dir2 * Q_min(l2, 64.0f), ignore_monsters, me->edict(), &t3);
				if (t3.flFraction < 1.0f)
					continue;
				r.cut(A, B);
			}
	}
	if (cv_bot_ls_trace.value > 1.0f)
	{
		char buf[96];
		Q_snprintf(buf, sizeof(buf), "%s clip: link out, going round", r.tag);
		me->LsTraceNote(buf);
	}
	if (!r.dry)
		me->DestroyPath();
	return true;
}

// Standing still on purpose - not stuck: camping at its spot, planting, defusing, holding, on an order or a stunt,
// following, riding, a mode's hold, a deathrun runner waiting at a trap
bool CCSBot::LsStuckWaiting() const
{
	float now = gpGlobals->time;
	// (not LsFree: carrying the bomb to a site, or a task, is going somewhere - only what has it stand still is a wait)
	if (IsAttacking() || IsBuying() || IsDefusingBomb() || m_state == &m_plantBombState || m_state == &m_defuseBombState || IsSniping()
		|| LsPuppetActive() || LsOrderActive() || m_lsSaving || m_isWaitingToTossGrenade || IsUsingLadder() || IsAtHidingSpot()
		|| m_state == &m_followState || IsFollowing() || LsStuntActive() || LsZpHolds() || m_lsZeHoldFor != 0
		|| now - m_lsStillOnPurposeAt < 1.5f || m_isWaitingForHostage || IsActiveWeaponReloading())
		return true;
	int g = LsModeGoalNow();
	// (a capture station too: Last Stand's raised holds stand at their gaps on one)
	if (g == LS_GOAL_HOLD || g == LS_GOAL_DEFEND || g == LS_GOAL_CAPTURE || g == LS_GOAL_MEETING || g == LS_GOAL_RIDE)
		return true;
	CCSBot *me = const_cast<CCSBot *>(this);
	// (Zombie Plague: a zombie up a body's way off the nav - cs_bot_ls_zombie.cpp)
	bool LsZpClimbing(CBasePlayer *bot);
	return LsRidePhase(me) != 0 || LsDriving(me) || LsZpClimbing(me);
}

// (the rules by mode: Classic waits longer before it calls a link bad, and keeps it out less long)
static LsStuckRules LsStuckRulesFor(int kind)
{
	LsStuckRules r;
	r.tag = "stuck";
	r.cut = LsStuckCutLink;
	r.resetWhenWaiting = true;
	r.advanceWhenAt = true;
	r.skipMovers = true;
	r.clipNeedsTall = true;
	r.clip = true;
	switch (kind)
	{
	case LSK_CLASSIC_STOCK:
	case LSK_CLASSIC_CUSTOM:
		r.clipSecs = 5.0f; r.teleSecs = 10.0f; r.levelSecs = 20.0f; r.dropSecs = 12.0f; r.cutSecs = 90.0f;
		break;
	case LSK_DR:
		// (a course: its gaps, drops and teleports are the deathrun code's - only a clip and a link stood at long)
		r.clipSecs = 3.0f; r.teleSecs = 0.0f; r.levelSecs = 15.0f; r.dropSecs = 0.0f; r.cutSecs = 60.0f;
		break;
	default:
		r.clipSecs = 3.0f; r.teleSecs = 6.0f; r.levelSecs = 12.0f; r.dropSecs = 8.0f; r.cutSecs = 120.0f;
		break;
	}
	return r;
}

// ---- soft floors -------------------------------------------------------------------------------

// A floor that breaks when run over (a func_breakable "breakable by touch": it breaks when something touches it at a
// speed of 100 times its health or more) is crossed crouched - slow enough that it holds. ze_mario_tower_lg's bridge
// past the 2000-health wall, health 1: the humans ran on, it dropped them 700 units down to a dead end
static bool LsTouchFloor(CBaseEntity *p)
{
	// (not a Death Race crate: it breaks at a touch by design, and it's a crate, not a floor - toronto's runners on its last
	// pad crouched "across" the random crate past it and never jumped for the bank)
	return p && FClassnameIs(p->pev, "func_breakable") && (p->pev->spawnflags & SF_BREAK_TOUCH) && p->pev->takedamage != DAMAGE_NO
		&& p->pev->health <= 2.4f && p->pev->solid != SOLID_NOT && !LsDraceCrateEnt(p->pev);
}

static CBaseEntity *LsTouchFloorAt(CCSBot *me, const Vector &at)
{
	TraceResult tr;
	Vector a(at.x, at.y, me->GetFeetZ() + 8.0f), b(at.x, at.y, me->GetFeetZ() - 40.0f);
	UTIL_TraceLine(a, b, ignore_monsters, me->edict(), &tr);
	// (Death Race: a floor is under the feet: a line that starts inside the breakable is a box standing there, not a floor - Death Race's
	// crates are touch-breakables of health 1, and its runners went ducked wherever one stood within 260 ahead: jailbreak_b2's
	// crouched under its staircase's stringer beside the good crates at its foot)
	if (tr.flFraction >= 1.0f || !tr.pHit || (LsDraceOn() && (tr.fStartSolid || tr.fAllSolid)))
		return nullptr;
	CBaseEntity *p = CBaseEntity::Instance(tr.pHit);
	if (p && LsDraceOn() && LsDraceCrateEnt(p->pev))
		return nullptr;	// (a crate: Death Race's own rules for them)
	return LsTouchFloor(p) ? p : nullptr;
}

// (any such floor on the map at all - looked for every few seconds: none, and nothing here costs a trace)
static bool LsSoftFloorsHere()
{
	static float s_at = -100.0f;
	static bool s_any = false;
	float now = gpGlobals->time;
	if (now - s_at > 5.0f || now < s_at)
	{
		s_at = now;
		s_any = false;
		for (CBaseEntity *pB = nullptr; !s_any && (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
			s_any = LsTouchFloor(pB);
	}
	return s_any;
}

bool LsSoftCrouch(CCSBot *me)
{
	int mi = me->entindex();
	// (a tick that stopped - the mode changed - doesn't keep it from jumping)
	float now = gpGlobals->time;
	return mi >= 1 && mi <= MAX_CLIENTS && s_softUntil[mi] > 0.0f && now < s_softUntil[mi] + 1.0f && now > s_softUntil[mi] - 5.0f;
}

void LsSoftFloorTick(CCSBot *me, const char *tag)
{
	int mi = me->entindex();
	if (mi < 1 || mi > MAX_CLIENTS)
		return;
	float now = gpGlobals->time;
	bool soft = false;
	if ((me->pev->flags & FL_ONGROUND) && !me->IsOnLadder())
	{
		Vector v = me->pev->velocity;
		v.z = 0.0f;
		Vector dir = v.IsLengthGreaterThan(20.0f) ? v.Normalize() : Vector(0, 0, 0);
		// (looked for far enough ahead to slow down in time: at a run a crouch takes a quarter second and more to bring
		// it under 100 - ze_mario_tower_lg's humans ran out of the broken wall onto the bridge at 220)
		soft = LsTouchFloorAt(me, me->pev->origin);
		for (float ahead : { 48.0f, 110.0f, 180.0f, 260.0f })
			soft = soft || (dir.Length() > 0.5f && LsTouchFloorAt(me, me->pev->origin + dir * ahead));
	}
	if (soft)
	{
		char note[128];
		if (s_softUntil[mi] <= 0.0f && cv_bot_ls_trace.value > 1.0f)
		{
			Q_snprintf(note, sizeof(note), "%s soft floor: crouched across", tag);
			me->LsTraceNote(note);
		}
		if (s_softUntil[mi] <= 0.0f && cv_bot_ls_stuck_log.value > 0.0f)
			UTIL_LogPrintf("ls_soft_crouch (by %d) (speed %.0f) (at %.0f %.0f %.0f)\n", mi, me->pev->velocity.Length2D(), me->pev->origin.x, me->pev->origin.y, me->pev->origin.z);
		s_softUntil[mi] = now + 0.6f;
		me->Crouch();
		static float s_noteAt[MAX_CLIENTS + 1];
		if (cv_bot_ls_trace.value > 1.0f && !(me->pev->flags & FL_DUCKING) && now - s_noteAt[mi] > 0.25f)
		{
			s_noteAt[mi] = now;
			Q_snprintf(note, sizeof(note), "%s soft floor: not ducked, speed %.0f crouching %d button %d", tag, me->pev->velocity.Length2D(), int(me->IsCrouching()),
				int((me->pev->button & IN_DUCK) != 0));
			me->LsTraceNote(note);
		}
	}
	else if (s_softUntil[mi] > 0.0f && (now >= s_softUntil[mi] || now < s_softUntil[mi] - 5.0f))
	{
		s_softUntil[mi] = 0.0f;
		me->StandUp();
	}
}

// ---- breakables: where to shoot, and what not to ----------------------------------------------

Vector LsBreakMid(CBaseEntity *p)
{
	return (p->pev->absmin + p->pev->absmax) * 0.5f;
}

// In sight - a brush's middle is inside it: a line from the eye that gets there or hits the brush itself (IsVisible
// stopped on the brush's own face, so no barricade, board or glass was ever "seen" and shot)
bool LsSeesBrush(CCSBot *me, CBaseEntity *p, const Vector &at)
{
	TraceResult tr;
	UTIL_TraceLine(me->GetEyePosition(), at, ignore_monsters, me->edict(), &tr);
	return tr.flFraction >= 1.0f || tr.pHit == p->edict();
}

// A floor any hit breaks (a breakable, flat, of a few health) - a shot through a barricade or past it that lands on one drops
// whoever's on it, or the way on with it. ze_mario_tower_lg's bridge behind the 2000-health wall, health 1: the wall's
// shooters broke it through the wall, round after round, before anyone crossed
bool LsFragileFloor(CBaseEntity *p)
{
	if (!p || !FClassnameIs(p->pev, "func_breakable") || p->pev->takedamage == DAMAGE_NO || p->pev->health <= 0.0f || p->pev->health > 60.0f
		|| (p->pev->spawnflags & SF_BREAK_TRIGGER_ONLY) || p->pev->solid == SOLID_NOT)
		return false;
	Vector sz = p->pev->absmax - p->pev->absmin;
	return sz.z <= 40.0f && Q_min(sz.x, sz.y) >= 64.0f;
}

// a shot from the eye at a point of the barricade, on through it (bullets go through walls) and past it: is it a fragile
// floor it lands on?
bool LsShotSafe(CCSBot *me, CBaseEntity *p, const Vector &at)
{
	if (LsZeOff() & 67108864)
		return true;
	Vector eye = me->GetEyePosition();
	Vector dir = at - eye;
	if (dir.IsLengthLessThan(1.0f))
		return true;
	dir = dir.Normalize();
	TraceResult tr;
	UTIL_TraceLine(eye, eye + dir * 2000.0f, ignore_monsters, p->edict(), &tr);
	if (tr.flFraction >= 1.0f || !tr.pHit)
		return true;
	CBaseEntity *pHit = CBaseEntity::Instance(tr.pHit);
	if (pHit && pHit->edict() == me->edict())
		return true;
	return !LsFragileFloor(pHit);
}

// (a fragile floor this near: shots at a barricade only at a walk or slower, and spaced - a moving gun's spread sprayed the floor
// beside the line: ze_mario_tower_lg's shooters, pacing at the wall, broke the bridge 150 units off, never on the line)
static std::vector<EHANDLE> s_fragile;
static float s_fragileAt = -1.0f;
bool LsFragileNear(const Vector &pos, float r)
{
	if (LsZeOff() & 134217728)
		return false;
	float now = gpGlobals->time;
	if (s_fragileAt < 0.0f || now - s_fragileAt > 3.0f || now < s_fragileAt)
	{
		s_fragileAt = now;
		s_fragile.clear();
		for (CBaseEntity *pB = nullptr; (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
			if (LsFragileFloor(pB))
			{
				EHANDLE h;
				h = pB;
				s_fragile.push_back(h);
			}
	}
	for (EHANDLE &h : s_fragile)
	{
		CBaseEntity *pB = h;
		if (!pB || !LsFragileFloor(pB))
			continue;
		const Vector &lo = pB->pev->absmin, &hi = pB->pev->absmax;
		float dx = Q_max(0.0f, Q_max(lo.x - pos.x, pos.x - hi.x)), dy = Q_max(0.0f, Q_max(lo.y - pos.y, pos.y - hi.y)), dz = Q_max(0.0f, Q_max(lo.z - pos.z, pos.z - hi.z));
		if (dx * dx + dy * dy + dz * dz < r * r)
			return true;
	}
	return false;
}

static float s_carefulShotAt[MAX_CLIENTS + 1];
bool LsCarefulShot(CCSBot *me)
{
	if (!LsFragileNear(me->pev->origin, 450.0f))
		return true;
	int i = me->entindex();
	float now = gpGlobals->time;
	if (i < 1 || i > MAX_CLIENTS || me->pev->velocity.Length() > 150.0f)
		return false;
	if (now < s_carefulShotAt[i] && now > s_carefulShotAt[i] - 2.0f)
		return false;
	s_carefulShotAt[i] = now + 0.15f;
	return true;
}

// Where to shoot a breakable from here: the nearest point of its box to the eye, a little inside - a big brush entity's
// middle can be deep inside it or behind another part (ze_mario_tower_lg's 2000-health wall, 1056 x 624: nobody saw
// its middle, nobody shot); its middle if that's the one in sight. *unsafe: no point found a shot at keeps off a fragile floor
Vector LsBreakAimFor(CCSBot *me, CBaseEntity *p, bool *unsafe)
{
	*unsafe = false;
	Vector mid = LsBreakMid(p);
	if (LsZeOff() & 1048576)
		return mid;
	Vector eye = me->GetEyePosition();
	const Vector &lo = p->pev->absmin, &hi = p->pev->absmax;
	Vector near(Q_max(lo.x + 4.0f, Q_min(hi.x - 4.0f, eye.x)), Q_max(lo.y + 4.0f, Q_min(hi.y - 4.0f, eye.y)), Q_max(lo.z + 4.0f, Q_min(hi.z - 4.0f, eye.z)));
	// (the eye inside the box - an odd-shaped brush entity's box takes in the floor in front of its walls: the nearest box
	// point is the eye itself, and the bot aimed at nothing - so look round for the brush itself, the nearest part of it
	// a line from the eye hits)
	if ((near - eye).IsLengthLessThan(48.0f) && !(LsZeOff() & 8388608))
	{
		float best = 1.0e9f;
		Vector hit = mid;
		for (int k = 0; k < 16; k++)
		{
			float yaw = k * (M_PI / 8.0f);
			for (int up = -1; up <= 1; up++)
			{
				Vector dir(Q_cos(yaw), Q_sin(yaw), up * 0.35f);
				TraceResult tr;
				UTIL_TraceLine(eye, eye + dir * 400.0f, ignore_monsters, me->edict(), &tr);
				if (tr.flFraction < 1.0f && tr.pHit == p->edict() && tr.flFraction < best && LsShotSafe(me, p, tr.vecEndPos))
				{
					best = tr.flFraction;
					// (a point a hand's width off is no point to look at - the bot's aim never settled on it, it never
					// fired: further along the same line, through the brush)
					hit = eye + dir.Normalize() * Q_max(float(tr.flFraction * 400.0f * dir.Length()), 160.0f);
				}
			}
		}
		if (best < 1.0f)
			return hit;
		*unsafe = !LsShotSafe(me, p, mid);
		return mid;
	}
	if (LsSeesBrush(me, p, near) && LsShotSafe(me, p, near))
		return near;
	*unsafe = !LsShotSafe(me, p, mid);
	return mid;
}

// ---- the fragile-floor path cost ---------------------------------------------------------------

// Areas over a floor any touch at a run or any hit breaks (LsFragileFloor): dear while it stands - the long way round
// if there's one
static std::vector<std::pair<unsigned int, EHANDLE>> s_fragileAreas;
static int s_fragileAreasFor = -1;
bool LsOverFragile(const CNavArea *area)
{
	if (s_fragileAreasFor != g_lsNavLoads)
	{
		s_fragileAreasFor = g_lsNavLoads;
		s_fragileAreas.clear();
		std::vector<CBaseEntity *> fr;
		for (CBaseEntity *pB = nullptr; (pB = UTIL_FindEntityByClassname(pB, "func_breakable")) != nullptr;)
			if (LsFragileFloor(pB))
				fr.push_back(pB);
		if (!fr.empty())
			for (CNavArea *A : TheNavAreaList)
			{
				for (CBaseEntity *pB : fr)
				{
					const Vector &lo = pB->pev->absmin, &hi = pB->pev->absmax;
					Vector c = *A->GetCenter();
					if (c.x < lo.x || c.x > hi.x || c.y < lo.y || c.y > hi.y || Q_fabs(c.z - hi.z) > 24.0f)
						continue;
					EHANDLE h;
					h = pB;
					s_fragileAreas.push_back({ A->GetID(), h });
					break;
				}
			}
	}
	for (auto &f : s_fragileAreas)
		if (f.first == area->GetID())
		{
			CBaseEntity *pB = f.second;
			return pB && LsFragileFloor(pB);
		}
	return false;
}

bool LsFragileCosts()
{
	return s_fragileAreasFor != g_lsNavLoads || !s_fragileAreas.empty();
}

// ---- the gap cost -----------------------------------------------------------------------------

// A jump across a gap - areas apart, no floor between - costs more than the walk, a long one a lot more: people take the
// floor when there is one (Zombie Escape's rule, bot_ls_ze_gap_cost; Deathrun's own is LsDrLinkCost)
float LsGapCost(const CNavArea *area, const CNavArea *fromArea)
{
	const Extent *ea = fromArea->GetExtent(), *eb = area->GetExtent();
	float sep = Q_max(Q_max(eb->lo.x - ea->hi.x, ea->lo.x - eb->hi.x), Q_max(eb->lo.y - ea->hi.y, ea->lo.y - eb->hi.y));
	if (sep <= 10.0f || LsIoTeleport(area, fromArea) || LsRideLink(area, fromArea))
		return 0.0f;
	return 250.0f + 4.0f * sep;
}

// ---- flat nav ladders mended ---------------------------------------------------------------------

static void LsLadderMend()
{
	static int s_for = -1;
	if (s_for == g_lsNavLoads)
		return;
	s_for = g_lsNavLoads;
	int mended = 0;
	for (CNavLadder *L : TheNavLadderList)
	{
		if (L->m_top.z - L->m_bottom.z >= 32.0f)
			continue;
		for (CBaseEntity *pL = nullptr; (pL = UTIL_FindEntityByClassname(pL, "func_ladder")) != nullptr;)
		{
			const Vector &lo = pL->pev->absmin, &hi = pL->pev->absmax;
			if (L->m_top.x < lo.x - 24.0f || L->m_top.x > hi.x + 24.0f || L->m_top.y < lo.y - 24.0f || L->m_top.y > hi.y + 24.0f
				|| L->m_top.z < lo.z - 24.0f || L->m_top.z > hi.z + 24.0f || hi.z - lo.z < 48.0f)
				continue;
			float bottom = lo.z;
			if (L->m_bottomArea)
				bottom = Q_max(bottom, float(L->m_bottomArea->GetZ(&L->m_bottom)));
			L->m_bottom.z = bottom;
			L->m_top.z = Q_max(float(L->m_top.z), float(hi.z));
			L->m_length = L->m_top.z - L->m_bottom.z;
			mended++;
			break;
		}
	}
	if (mended)
		CONSOLE_ECHO("ls: %d ladders given their height back (the nav had them flat)\n", mended);
}

// ---- one at a time at a ladder -------------------------------------------------------------------

// a ladder a few steps on with a teammate on it or at its foot first: wait back from it, gun the way we came, up to 12 s
// (Zombie Escape's queue, LsZeHumanTick, for any team). True while it waits
bool CCSBot::LsLadderQueue(bool log)
{
	float now = gpGlobals->time;
	const CNavLadder *lad = nullptr;
	Vector entry;
	if (HasPath() && !IsOnLadder())
		for (int k = Q_max(1, m_pathIndex); k < m_pathLength && k <= m_pathIndex + 3 && !lad; k++)
			if (m_path[k].ladder)
			{
				lad = m_path[k].ladder;
				entry = (lad->m_top - pev->origin).Length() < (lad->m_bottom - pev->origin).Length() ? lad->m_top : lad->m_bottom;
			}
	bool busy = false;
	if (lad && (entry - pev->origin).Make2D().IsLengthLessThan(260.0f))
	{
		float myD = (entry - pev->origin).Make2D().Length();
		for (int i = 1; i <= gpGlobals->maxClients && !busy; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || p == this || !p->IsAlive() || p->m_iTeam != m_iTeam)
				continue;
			bool onIt = p->IsOnLadder() && (p->pev->origin - lad->m_bottom).Make2D().IsLengthLessThan(64.0f);
			float hisD = (entry - p->pev->origin).Make2D().Length();
			busy = onIt || (hisD < 48.0f && hisD < myD && Q_fabs(p->pev->origin.z - pev->origin.z) < 60.0f);
		}
	}
	if (busy && !IsAttacking() && (!LsPuppetActive() || !Q_strcmp(m_lsPuppet.holdTag, "lq")))
	{
		if (!m_lsLadQueued)
		{
			m_lsLadQueued = true;
			m_lsLadQueueSince = now;
			LsWhy("waiting my turn at the ladder");
			if (log)
				UTIL_LogPrintf("ls_ladder_wait (by %d) (at %.0f %.0f %.0f)\n", entindex(), entry.x, entry.y, entry.z);
		}
		if (now - m_lsLadQueueSince < 12.0f)
		{
			// (standing where it is a moment at a time - the hold the team code uses, given up the moment anything happens)
			m_lsPuppet.any = true;
			m_lsPuppet.holdUntil = now + 0.8f;
			Q_strlcpy(m_lsPuppet.holdTag, "lq");
			Vector look = pev->origin + (pev->origin - entry).Normalize() * 300.0f;
			look.z = pev->origin.z + HalfHumanHeight;
			SetLookAt("Loner-Strike: ladder queue", &look, PRIORITY_MEDIUM, 0.6f);
			m_lsStillOnPurposeAt = now;
			return true;
		}
	}
	if (m_lsLadQueued && (!busy || IsAttacking() || now - m_lsLadQueueSince >= 12.0f))
	{
		m_lsLadQueued = false;
		if (!Q_strcmp(m_lsPuppet.holdTag, "lq"))
			m_lsPuppet.holdUntil = 0.0f;
	}
	return false;
}

// ---- each think, every mode but Zombie Escape --------------------------------------------------

void CCSBot::LsStuckTick()
{
	LS_PROF("LsStuckTick");
	if (!IsAlive())
		return;
	int mi = entindex();
	if (mi < 1 || mi > MAX_CLIENTS)
		return;
	// (stock Classic maps and Zombie Escape, where links aren't cut for everyone - ze_dustwood_lb's zombies, put down by its first
	// teleport, walked back west and stood against the wall at x 336 for minutes, the brain planning nothing new: a bot pressed at one spot 8 s on its path, getting nowhere and
	// not waiting or fighting, keeps off the area it's trying to get into a while and goes another way - its own detour, as a
	// player who walks into a wall turns. as_oilrig's areas 1600/1599 meet across a 72-high block with a gap a body slips
	// through only along one edge; CTs on their way to the VIP's zone stood there 37-112 s)
	// (trace 2, Zombie Escape: what a bot standing 8 s in one spot is doing - the path, the area ahead, what counts as a wait)
	if (LsZeOn() && cv_bot_ls_trace.value > 1.0f)
	{
		static Vector s_zdAt[MAX_CLIENTS + 1];
		static float s_zdSince[MAX_CLIENTS + 1];
		float tnow = gpGlobals->time;
		if ((pev->origin - s_zdAt[mi]).Make2D().IsLengthGreaterThan(48.0f) || tnow < s_zdSince[mi])
		{
			s_zdAt[mi] = pev->origin;
			s_zdSince[mi] = tnow;
		}
		else if (tnow - s_zdSince[mi] > 8.0f)
		{
			s_zdSince[mi] = tnow;
			int i = LsPathIndex(), n = LsPathLength();
			CNavArea *to = (i >= 1 && i < n) ? LsPathArea(i) : nullptr;
			Vector tp = to ? LsPathPos(i) : Vector(0, 0, 0);
			char note[240];
			Q_snprintf(note, sizeof(note), "ze still 8 s: fight %d ground %d ladder %d path %d %d/%d next %d at %.0f %.0f %.0f here %d wait %d att %d zp %d zehold %d goal %d onpurpose %d puppet %d order %d mt %d",
				LsFight() ? 1 : 0, (pev->flags & FL_ONGROUND) ? 1 : 0, IsOnLadder() ? 1 : 0, HasPath() ? 1 : 0, i, n, to ? to->GetID() : -1, tp.x, tp.y, tp.z,
				m_lastKnownArea ? m_lastKnownArea->GetID() : -1, LsStuckWaiting() ? 1 : 0, IsAttacking() ? 1 : 0, LsZpHolds() ? 1 : 0, m_lsZeHoldFor,
				LsModeGoalNow(), tnow - m_lsStillOnPurposeAt < 1.5f ? 1 : 0, LsPuppetActive() ? 1 : 0, LsOrderActive() ? 1 : 0, IsMovingTo() ? 1 : 0);
			LsTraceNote(note);
		}
	}
	if ((LsModeKind() == LSK_CLASSIC_STOCK || LsZeOn()) && LsFight() && (pev->flags & FL_ONGROUND) && !IsOnLadder())
	{
		static Vector s_detAt[MAX_CLIENTS + 1];
		static float s_detSince[MAX_CLIENTS + 1];
		float tnow = gpGlobals->time;
		if ((pev->origin - s_detAt[mi]).Make2D().IsLengthGreaterThan(48.0f) || tnow < s_detSince[mi] || IsAttacking() || LsStuckWaiting())
		{
			s_detAt[mi] = pev->origin;
			s_detSince[mi] = tnow;
		}
		else if (tnow - s_detSince[mi] > 8.0f && !HasPath() && IsMovingTo())
		{
			// (on its way somewhere with no path at all, 8 s on one spot - put down by a teleport where its old way doesn't reach, and
			// the new path never came: it thinks again from where it is)
			Idle();
			LsWhy("stood with no path: thinks again");
			s_detSince[mi] = tnow;
		}
		else if (tnow - s_detSince[mi] > 8.0f && HasPath())
		{
			int i = LsPathIndex();
			CNavArea *to = (i >= 1 && i < LsPathLength()) ? LsPathArea(i) : nullptr;
			if (to && to != m_lastKnownArea && (LsPathPos(i) - pev->origin).Make2D().IsLengthLessThan(300.0f))
			{
				LsForceBadArea(to, 20.0f);
				DestroyPath();
				if (cv_bot_ls_trace.value > 0.0f)
				{
					char note[96];
					Q_snprintf(note, sizeof(note), "stuck 8 s getting into area %d: another way", to->GetID());
					LsTraceNote(note);
				}
			}
			s_detSince[mi] = tnow;
		}
	}
	if (LsZeOn())
		return;
	LsStuckWatch(this, m_lastKnownArea);
	if (LsSkillOn(cv_bot_ls_ladder_mend))
		LsLadderMend();
	if ((LsSkillOn(cv_bot_ls_soft_crouch) && LsSoftFloorsHere()) || s_softUntil[mi] > 0.0f)
		LsSoftFloorTick(this, "ls");
	bool ladder = LsSkillOn(cv_bot_ls_ladder_queue) || m_lsLadQueued;
	if (!LsSkillOn(cv_bot_ls_stuck_cut) && !ladder)
		return;
	static float s_nextAt[MAX_CLIENTS + 1];
	float now = gpGlobals->time;
	if (now < s_nextAt[mi] && now > s_nextAt[mi] - 2.0f)
		return;
	s_nextAt[mi] = now + RANDOM_FLOAT(0.35f, 0.6f);
	if (ladder && LsLadderQueue(cv_bot_ls_stuck_log.value > 0.0f))
		return;
	if (!LsSkillOn(cv_bot_ls_stuck_cut))
		return;
	LsStuckRules r = LsStuckRulesFor(LsModeKind());
	r.waiting = LsStuckWaiting();
	// (tests, bot_ls_stuck_log 3: a bot still 30 s and more, what it's doing - why no cut)
	if (cv_bot_ls_stuck_log.value >= 3.0f)
	{
		static Vector s_dAt[MAX_CLIENTS + 1];
		static float s_dSince[MAX_CLIENTS + 1], s_dLog[MAX_CLIENTS + 1];
		if ((pev->origin - s_dAt[mi]).Make2D().IsLengthGreaterThan(48.0f) || now < s_dSince[mi])
		{
			s_dAt[mi] = pev->origin;
			s_dSince[mi] = now;
		}
		else if (now - s_dSince[mi] > 30.0f && now - s_dLog[mi] > 10.0f)
		{
			s_dLog[mi] = now;
			int pi = m_pathIndex;
			float dn = (HasPath() && pi >= 0 && pi < m_pathLength) ? (m_path[pi].pos - pev->origin).Length2D() : -1.0f;
			UTIL_LogPrintf("ls_stuck_still (by %d) (secs %.0f) (state %s) (path %d %d/%d) (next %.0f) (ground %d) (ladder %d %d) (free %d) (hide %d) (follow %d) (stunt %d) (goal %d) (attack %d) (busy %d) (bomb %d) (at %.0f %.0f %.0f)\n",
				mi, now - s_dSince[mi], m_state ? m_state->GetName() : "-", int(HasPath()), pi, m_pathLength, dn, int((pev->flags & FL_ONGROUND) != 0),
				int(IsOnLadder()), int(IsUsingLadder()), int(LsFree()), int(IsAtHidingSpot()), int(IsFollowing()), int(LsStuntActive()), LsModeGoalNow(),
				int(IsAttacking()), int(IsBusy()), int(IsCarryingBomb()), pev->origin.x, pev->origin.y, pev->origin.z);
		}
	}
	r.dry = cv_bot_ls_stuck_log.value > 1.5f && cv_bot_ls_stuck_log.value < 2.5f;
	// (tests: a ladder a few steps on with a teammate on it or at its foot first - is crowding at ladders common enough
	// in this mode to queue? - "ls_ladder_crowd" once a ladder a bot)
	if (cv_bot_ls_stuck_log.value > 0.0f && HasPath())
	{
		static const CNavLadder *s_crowdAt[MAX_CLIENTS + 1];
		const CNavLadder *lad = nullptr;
		Vector entry;
		for (int k = Q_max(1, LsPathIndex()); k < LsPathLength() && k <= LsPathIndex() + 3 && !lad; k++)
			if (LsPathLadder(k))
			{
				lad = LsPathLadder(k);
				entry = (lad->m_top - pev->origin).Length() < (lad->m_bottom - pev->origin).Length() ? lad->m_top : lad->m_bottom;
			}
		if (lad && lad != s_crowdAt[mi] && (entry - pev->origin).Make2D().IsLengthLessThan(260.0f))
		{
			float myD = (entry - pev->origin).Make2D().Length();
			bool busy = false;
			for (int i = 1; i <= gpGlobals->maxClients && !busy; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!p || p == this || !p->IsAlive() || p->m_iTeam != m_iTeam)
					continue;
				bool onIt = p->IsOnLadder() && (p->pev->origin - lad->m_bottom).Make2D().IsLengthLessThan(64.0f);
				float hisD = (entry - p->pev->origin).Make2D().Length();
				busy = onIt || (hisD < 48.0f && hisD < myD && Q_fabs(p->pev->origin.z - pev->origin.z) < 60.0f);
			}
			if (busy)
			{
				s_crowdAt[mi] = lad;
				UTIL_LogPrintf("ls_ladder_crowd (by %d) (at %.0f %.0f %.0f)\n", mi, entry.x, entry.y, entry.z);
			}
		}
	}
	s_cutSecs = r.cutSecs;
	LsStuckCheck(this, r);
}

// ---- a grate across a ladder's shaft ------------------------------------------------------------

// when each such breakable was last given up on (it doesn't break: not tried again for a while)
static float s_ladderBrkGaveUp[MAX_EDICTS];

// The breakable across this ladder's run, if any: a line down its length (on its middle, and a climber's half-width out
// either way, so a pillar the ladder's on doesn't hide it), from a little over its top to a little over its foot - one that
// really breaks (not unbreakable glass, not a wall with a mountain of health, not one only the map can break, not a Death
// Race crate)
static CBaseEntity *LsLadderBlocker(const CNavLadder *lad, CCSBot *me)
{
	if (!lad)
		return nullptr;
	Vector out(lad->m_dirVector.x, lad->m_dirVector.y, 0.0f);
	const float offs[] = { 0.0f, HalfHumanWidth, -HalfHumanWidth };
	for (float o : offs)
	{
		Vector top = lad->m_top + out * o + Vector(0.0f, 0.0f, HalfHumanHeight);
		Vector bottom = lad->m_bottom + out * o + Vector(0.0f, 0.0f, 8.0f);
		TraceResult tr;
		UTIL_TraceLine(top, bottom, ignore_monsters, dont_ignore_glass, me->edict(), &tr);
		if (tr.fStartSolid || tr.flFraction >= 1.0f || !tr.pHit || FNullEnt(tr.pHit))
			continue;
		CBaseEntity *p = CBaseEntity::Instance(tr.pHit);
		if (!p || !FClassnameIs(p->pev, "func_breakable"))
			continue;
		CBreakable *pB = static_cast<CBreakable *>(p);
		if (p->pev->takedamage == DAMAGE_NO || (p->pev->spawnflags & SF_BREAK_TRIGGER_ONLY) || p->pev->health <= 0.0f
			|| p->pev->health > 300.0f || p->pev->solid == SOLID_NOT || !pB->IsBreakable())
			continue;
		if (LsDraceOn() && LsDraceCrateEnt(p->pev))
			continue;
		return p;
	}
	return nullptr;
}

// A breakable across the shaft of the ladder its path takes (a grate over a ladder down into a sewer or a vent): once it's
// in sight and close (the nearest part of it within 160 of its eyes), it stands still, gets a gun out and shoots it out -
// a newer player after a moment, its shots a little sloppier - then on down (or up) the ladder; the ladder's 10 s clock
// starts again after. Not with an enemy seen in the last 2 s or a fight on; 6 s at it and it's left (not tried again for
// 20 s) and the ladder is given up as before. True while it's at it (the ladder's own moves and view wait)
bool CCSBot::LsLadderBreak()
{
	m_lsLadderBrkOn = false;
	if (!m_pathLadder || !LsSkillOn(cv_bot_ls_ladder_break) || IsAttacking() || GetTimeSinceLastSawEnemy() < 2.0f)
	{
		m_lsLadderBrkSince = 0.0f;
		return false;
	}
	float now = gpGlobals->time;
	if (m_lsLadderBrkFor != m_pathLadder || now >= m_lsLadderBrkCheckAt || now < m_lsLadderBrkCheckAt - 1.0f)
	{
		if (m_lsLadderBrkFor != m_pathLadder)
			m_lsLadderBrkSince = 0.0f;
		m_lsLadderBrkFor = m_pathLadder;
		m_lsLadderBrkCheckAt = now + 0.5f;
		m_lsLadderBrk = LsLadderBlocker(m_pathLadder, this);
	}
	CBaseEntity *p = m_lsLadderBrk;
	bool broken = !p || p->pev->health <= 0.0f || p->pev->solid == SOLID_NOT;
	if (broken)
	{
		if (m_lsLadderBrkSince > 0.0f && cv_bot_ls_stuck_log.value > 0.0f)
			UTIL_LogPrintf("ls_ladder_break_done (by %d) (secs %.1f)\n", entindex(), now - m_lsLadderBrkSince);
		m_lsLadderBrkSince = 0.0f;
		return false;
	}
	int ei = p->entindex();
	if (s_ladderBrkGaveUp[ei] > 0.0f && s_ladderBrkGaveUp[ei] <= now && now - s_ladderBrkGaveUp[ei] < 20.0f)
		return false;
	if (m_lsLadderBrkSince > 0.0f && now - m_lsLadderBrkSince > 6.0f)
	{
		s_ladderBrkGaveUp[ei] = now;
		m_lsLadderBrkSince = 0.0f;
		if (cv_bot_ls_stuck_log.value > 0.0f)
			UTIL_LogPrintf("ls_ladder_break_gave_up (by %d) (ent %d) (health %.0f)\n", entindex(), ei, p->pev->health);
		return false;
	}
	// close, and in sight
	bool unsafe = false;
	Vector at = LsBreakAimFor(this, p, &unsafe);
	if (unsafe)
		at = LsBreakMid(p);
	Vector eye = GetEyePosition();
	// (from under it: lined up on the ladder first - where a climber stands - and the shot straight up the shaft from there;
	// off to one side at the shaft's foot the nearest part of the grate's box is over the floor round the shaft, and the
	// shots hit that: de_cpl_mill's B-side grate, 6 s at it from beside the ladder, no break)
	if (eye.z < p->pev->absmin.z)
	{
		Vector line = m_pathLadder->m_bottom + Vector(m_pathLadder->m_dirVector.x, m_pathLadder->m_dirVector.y, 0.0f) * HalfHumanWidth;
		if ((pev->origin - line).Make2D().IsLengthGreaterThan(24.0f))
			return false;
		at = Vector(line.x, line.y, p->pev->absmin.z + 2.0f);
	}
	if ((at - eye).IsLengthGreaterThan(160.0f))
		return false;
	if (m_lsLadderBrkSince <= 0.0f)
	{
		TraceResult tr;
		UTIL_TraceLine(eye, at, ignore_monsters, dont_ignore_glass, edict(), &tr);
		if (tr.flFraction < 0.98f && tr.pHit != p->edict())
			return false;
		m_lsLadderBrkSince = now;
		m_lsLadderBrkStartAt = now + RANDOM_FLOAT(0.3f, 1.4f) * (1.0f - LsSkill());
		LsWhy("shooting out the grate on the ladder");
		if (cv_bot_ls_stuck_log.value > 0.0f)
			UTIL_LogPrintf("ls_ladder_break (by %d) (ent %d) (health %.0f) (at %.0f %.0f %.0f)\n", entindex(), ei, p->pev->health, pev->origin.x, pev->origin.y, pev->origin.z);
	}
	m_lsLadderBrkOn = true;
	m_lsLadderBrkLast = now;
	if (now < m_lsLadderBrkStartAt)
		return true;
	// (a gun out for it - the knife or a grenade won't reach a floor grate)
	if ((IsUsingKnife() || IsUsingGrenade()))
		EquipBestWeapon(MUST_EQUIP);
	// (the name starts "Loner-Strike: breaking": a look that does something - SetLookAt otherwise levels a look steeper than
	// about 40 degrees up, and from under the grate the view never got there: that, not the aim, left 4 in 18 unbroken)
	SetLookAt("Loner-Strike: breaking the grate on the ladder", &at, PRIORITY_HIGH, 0.4f);
	// (on target by the angle between the view and the line to it: IsLookingAtPosition checks yaw and pitch apart, and
	// straight up or down the yaw means nothing - from the shaft's foot under de_cpl_mill's grate it never said yes, and
	// 4 of 18 goes gave up without a shot)
	Vector to = at - GetEyePosition();
	float toLen = float(to.Length());
	UTIL_MakeVectors(pev->v_angle);
	float tol = (6.0f + 14.0f * (1.0f - LsSkill())) * float(M_PI) / 180.0f;
	bool aimed = toLen > 1.0f && DotProduct(gpGlobals->v_forward, to * (1.0f / toLen)) > Q_cos(tol);
	if (aimed && !IsActiveWeaponReloading() && !IsActiveWeaponClipEmpty() && !IsFriendInLineOfFire()
		&& !IsUsingKnife() && !IsUsingGrenade())
	{
		// (a pistol or a pump needs the trigger let go between shots)
		bool semi = IsUsingPistol() || IsUsingShotgun();
		if (!semi || LsTriggerTap())
			PrimaryAttack();
	}
	return true;
}

// ls_mode stuck: what's been cut (tests)
void LsStuckReport()
{
	CONSOLE_ECHO("ls stuck: kind %d, %d cuts made, %d out now, %d crossed after\n", LsModeKind(), s_cutsMade, LsStuckCutCount(), s_cutsRecrossed);
}
