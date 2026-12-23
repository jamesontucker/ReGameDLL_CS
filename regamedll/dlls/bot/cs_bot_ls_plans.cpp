/*
*
*   Loner-Strike: Tactics (maps/<map>.lsp) - plans people make for a map, that the bots carry out
*   (with none: maps/<map>.<bot_ls_plans_fallback>.lsp when that's set - the app's era playbooks for the top bot styles;
*   a file of the person's with only /savethrow throws in it plays that book too, with their throws. A side at a time:
*   the person's plans for one side leave the other side the book's, unless their file says "replace both")
*   (bot_ls_plans_file <name>: maps/<map>.<name>.lsp instead, read only - Career's per-night file)
*   (the app's Tactics page; docs/notes/Tactics.md). No file, or bot_ls_plans 0: the bots play as
*   they always did.
*
*   bot_ls_plans  0 never, 1 some rounds (default), 2 every round one fits
*
*   lsp 1
*   throw id=1 kind=smoke at=x,y,z view=pitch,yaw vel=x,y,z pv=x,y,z land=x,y,z how=stand|duck|jump|run name=...
*   plan t|ct [when=any|pistol|broke] [often=never|rarely|normal|often] [modes=a,b] [size=] [min=]
*        [extras=big|even|free|1-5] [buy=save|force] [deadline=secs] [limit=times a half] [hit=x,y,z hits=2] name=Long split
*   group 3 [for=awp|entry|support|lurk|bomb|caller|anchor|rotator] [pri=1-9] [need=1] [gun=awp|rifle|smg|cheap|save]
*        [move=walk] [knife=1] [job=entry|trade|flank|bait|alive] [rotate=never] name=Long
*   who name=...                        (the group before it: a bot by name, if it's there)
*   stop x y z [do=go|wait|hold] [for=secs] [until=secs into the round] [group=1-5] [or=contact,kill,smoke]
*        [throw=flash,smoke,he,#1] [on=contact] [yaw=]       (a group's first: where it sets off from)
*   post x y z [yaw=]                   (the group's spots once the bomb's down: Ts hold them, CTs meet there first)
*   finish name=...                     (the plan's an early part: the caller picks one of these after it)
*   else name=...                       (the plan for when the deadline's gone by)
*   if awp|died=2|kills=1|contact|quiet=50 [at=x,y,z] name=...   (found out - about there - it becomes that plan)
*   book t|ct order|mix                 (the side's playbook: how its gun rounds go)
*   book t|ct pistol|won|lost|gun|slump|last [name=...]   (no name: a round of normal play)
*   replace both|sides                  (the file's plans replace the fallback book on both sides, or - the default -
*                                        only on the sides it has plans or a book for)
*   Anything else - another side, a word it doesn't know - is left alone.
*
*   ls_plan list | reload | throws | call <t|ct> <odds 0-100> <words> | go <t|ct> | forget <t|ct>
*           force <t|ct> <plan|none|book|off> [rounds] | sim <rounds> <t> <ct> | simstop
*           savethrow <player> [name] | delthrow <name>
*   Answers: the cvar ls_plan_ev "<serial> <what> <result> <text>". Log lines: LS_PLAN ..., LS_PLANSIM {json}
*
*   Who does what: LsPlans::Step (every side, a few times a second): the pick, the groups, the meetings,
*   when it's dropped. CCSBot::LsPlanTick (each bot): to its next stop, unless anything matters more.
*
*/

#include "precompiled.h"
#include <vector>
#include <string>
#include <algorithm>

cvar_t cv_bot_ls_plans = { "bot_ls_plans", "1", FCVAR_SERVER, 0.0f, nullptr };
// a map with no maps/<map>.lsp of its own plays maps/<map>.<this>.lsp when it's set and there (the app's era
// playbooks for the top bot styles: "era"; the person's own Tactics always win, a side at a time: ReadFile)
cvar_t cv_bot_ls_plans_fallback = { "bot_ls_plans_fallback", "", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_throw_fix = { "bot_ls_throw_fix", "1", 0, 0.0f, nullptr };	// (testing: 0, a saved throw leaves as the bot's hand threw it)
// (another plan file for this map: maps/<map>.<this>.lsp instead of maps/<map>.lsp, letters, digits and
// underscores only; empty: the map's own. Career writes a night's two clans' plans there, one file a half)
cvar_t cv_bot_ls_plans_file = { "bot_ls_plans_file", "", FCVAR_SERVER, 0.0f, nullptr };
// bot friends (gm_tactics): "<odds> <id> <id> ...": the listed bots go along with a person's call at these odds
// instead of the team's (still never a guarantee; "" for no friends)
cvar_t cv_bot_ls_plan_friends = { "bot_ls_plan_friends", "", 0, 0.0f, nullptr };

// A bot friend's odds of going along with a person's call (bot_ls_plan_friends), else the team's
static int FriendOdds(CCSBot *me, int teamOdds)
{
	const char *c = cv_bot_ls_plan_friends.string;
	if (teamOdds >= 100 || !c || !*c)
		return teamOdds;
	char buf[128];
	Q_strlcpy(buf, c);
	char *tok = strtok(buf, " ");
	if (!tok)
		return teamOdds;
	int odds = clamp(Q_atoi(tok), 0, 100);
	int me_id = me->entindex();
	while ((tok = strtok(nullptr, " ")) != nullptr)
		if (Q_atoi(tok) == me_id)
			return odds;
	return teamOdds;
}
cvar_t cv_ls_plan_t = { "ls_plan_t", "", 0, 0.0f, nullptr };		// what each side is running ("!...": a person called it), for plugins
cvar_t cv_ls_plan_ct = { "ls_plan_ct", "", 0, 0.0f, nullptr };
// (a round over: "<serial> <1 won, 0 lost> <the plan it began with>", for gm_tactics' record)
cvar_t cv_ls_plan_done_t = { "ls_plan_done_t", "", 0, 0.0f, nullptr };
cvar_t cv_ls_plan_done_ct = { "ls_plan_done_ct", "", 0, 0.0f, nullptr };
cvar_t cv_ls_plan_route = { "ls_plan_route", "", 0, 0.0f, nullptr };	// ls_plan route's answer (longer than ls_plan_ev's)
cvar_t cv_ls_plan_mode = { "ls_plan_mode", "", 0, 0.0f, nullptr };	// the game mode's id (gm_tactics): plans made for some modes only
cvar_t cv_ls_plan_ev = { "ls_plan_ev", "", 0, 0.0f, nullptr };
// Career's caller and the person's spot (gm_scrim sets them on a Career night):
// bot_ls_caller: the callers' names, comma-separated (one a team): the one who picks the finish and
// says the calls; empty, the best mix of skill and teamwork as before.
// bot_ls_you_kind: the person's starting position (awp, entry, support, lurk, anchor): a plan's group
// of that kind is theirs and the bots fill the rest; empty, a person's just counted where they are.
cvar_t cv_bot_ls_caller = { "bot_ls_caller", "", 0, 0.0f, nullptr };
// The caller's game sense (LsCallers): his skill, his calling experience (ls_bot caller) and his personality shape the
// round's call - how much he reads into the other side, how often he repeats himself, his style. 0: r14's calls
cvar_t cv_bot_ls_caller_read = { "bot_ls_caller_read", "1", FCVAR_SERVER, 0.0f, nullptr };
// Chemistry (ls_bot chem, Career's rounds played together): mates who know each other swing a trade and go from a
// meeting a little more together and cover each other's angles a little better; a new face misses a trade, hesitates
// on a mid-round call and goes along with a person's call a little more often. 0: ignored
cvar_t cv_bot_ls_chem = { "bot_ls_chem", "1", FCVAR_SERVER, 0.0f, nullptr };
// (testing only - a sim's arms: "<t> <ct>" every caller's read 0-1 / -1 his own, and optionally a style for each,
// aggressive|careful|creative|balanced; bot_ls_chem_test "<t> <ct>" every bot's chemistry 0-100 / -1 its own)
cvar_t cv_bot_ls_caller_test = { "bot_ls_caller_test", "", 0, 0.0f, nullptr };
// A plan's own team play, each a switch (for measuring it against plain play): the CTs' rotation on info (Rotate), its fall
// back when well down on the hit site, the CTs keeping their setup with two or more left, the CTs meeting at the plan's
// posts after a plant, the plan's trades. 1: on (as before)
// (bot_ls_plan_rotate off by default: tactics5's books, 120 rounds an arm, CT win with it off against on - mirage 51.7% against
// 39.2%, contra 37.5% against 33.6%; plain play 36.7% and 45.4%. On, a full rotation went at nearly every round's first
// sight of two Ts - 123 in 120 rounds on mirage - and fakes pulled the setup off its sites; off, the brain's own read of a
// hit (LsTeamTick: two down by a site, decided by who each CT is) still sends the free ones)
cvar_t cv_bot_ls_plan_rotate = { "bot_ls_plan_rotate", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_plan_fallback = { "bot_ls_plan_fallback", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_plan_cthold = { "bot_ls_plan_cthold", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_plan_ctposts = { "bot_ls_plan_ctposts", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_plan_trade = { "bot_ls_plan_trade", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_ls_chem_test = { "bot_ls_chem_test", "", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_you_kind = { "bot_ls_you_kind", "", 0, 0.0f, nullptr };
// (for plugins: "<serial> <group> <place>" the person's group this round and the place it goes to;
// "<serial> <caller>|<call>|<place>" a call the caller makes mid-round: rotate, save, plant)
cvar_t cv_ls_you_t = { "ls_you_t", "", 0, 0.0f, nullptr };
cvar_t cv_ls_you_ct = { "ls_you_ct", "", 0, 0.0f, nullptr };
cvar_t cv_ls_call_t = { "ls_call_t", "", 0, 0.0f, nullptr };
cvar_t cv_ls_call_ct = { "ls_call_ct", "", 0, 0.0f, nullptr };
static int s_callSerial = 0;
// Co-op Career: up to five people on a clan, each with their own group. bot_ls_people
// "<name>/<kind>,<name>/<kind>,..." (gm_scrim sets it from who's connected: the host first); each
// entry's group goes to ls_you_t_<i> / ls_you_ct_<i> in ls_you_t's format, and the first also to
// ls_you_t / ls_you_ct. Empty: bot_ls_you_kind and ls_you_t / ls_you_ct alone, as before (the one
// person is then mirrored to ls_you_t_0 / ls_you_ct_0).
// bot_ls_people_bots 1 (bench testing only): a listed name may be a bot's
static const int LS_PEOPLE = 5;
cvar_t cv_bot_ls_people = { "bot_ls_people", "", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_people_bots = { "bot_ls_people_bots", "0", 0, 0.0f, nullptr };
cvar_t cv_ls_you_slot[2][LS_PEOPLE] = {
	{ { "ls_you_t_0", "", 0, 0.0f, nullptr }, { "ls_you_t_1", "", 0, 0.0f, nullptr }, { "ls_you_t_2", "", 0, 0.0f, nullptr },
	  { "ls_you_t_3", "", 0, 0.0f, nullptr }, { "ls_you_t_4", "", 0, 0.0f, nullptr } },
	{ { "ls_you_ct_0", "", 0, 0.0f, nullptr }, { "ls_you_ct_1", "", 0, 0.0f, nullptr }, { "ls_you_ct_2", "", 0, 0.0f, nullptr },
	  { "ls_you_ct_3", "", 0, 0.0f, nullptr }, { "ls_you_ct_4", "", 0, 0.0f, nullptr } }
};
// Career practice: how well each bot knows each plan (bot_ls_knows <name>: maps/<name>.knows, lines
// "<bot>\t<plan>\t<0-100>"; none, or a bot or plan not in it: as well as can be). Less known: a hand
// further off on the plan's throws, less patience at its meetings, waits kept less exactly.
cvar_t cv_bot_ls_knows = { "bot_ls_knows", "", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_dryrun = { "bot_ls_dryrun", "0", 0, 0.0f, nullptr };
// (a round's practice record for plugins: "<serial> <meetings made> <timed out> <throws> <missed>")
cvar_t cv_ls_plan_rec_t = { "ls_plan_rec_t", "", 0, 0.0f, nullptr };
cvar_t cv_ls_plan_rec_ct = { "ls_plan_rec_ct", "", 0, 0.0f, nullptr };
static std::vector<std::pair<std::string, int>> s_knows;	// "<bot>\n<plan>" (lowercase), level
static unsigned int s_knowsHash = 1;
static int s_recSerial = 0;
// A person's trail (gm_trail draws it, for them only): ls_plan trail <player> answers in ls_plan_trail
// (the format is at the command); ls_trail_ver goes up whenever what a person was told may have changed
// (a plan picked, switched, finished, dropped, a rotation, the bomb down), so a plugin asks again then
cvar_t cv_ls_trail_ver = { "ls_trail_ver", "0", 0, 0.0f, nullptr };
cvar_t cv_ls_plan_trail = { "ls_plan_trail", "", 0, 0.0f, nullptr };
static int s_trailVer = 0, s_planSerial = 0;
static void TrailBump()
{
	char v[16];
	Q_snprintf(v, sizeof(v), "%d", ++s_trailVer);
	CVAR_SET_STRING("ls_trail_ver", v);
}

enum { PA_GO, PA_WAIT, PA_HOLD };							// what's done at a stop
enum { PW_ANY, PW_PISTOL, PW_BROKE };						// when a plan is used
enum { PB_PISTOL, PB_WON, PB_LOST, PB_GUN, PB_SLUMP, PB_LAST, PB_SLOTS };
enum { PH_NONE, PH_GO, PH_WAIT, PH_HOLD, PH_DONE, PH_OUT };	// where a bot is in it
enum { SV_NONE, SV_WALK, SV_SETTLE, SV_AIM, SV_RUN, SV_AIR, SV_OUT };	// a throw on its way
enum { HOW_STAND, HOW_DUCK, HOW_JUMP, HOW_RUN };
enum { K_ANY, K_AWP, K_ENTRY, K_SUPPORT, K_LURK, K_BOMB, K_CALLER, K_ANCHOR, K_ROTATOR };
static const char *const s_kindName[] = { "any", "awp", "entry", "support", "lurk", "bomb", "caller", "anchor", "rotator" };
enum { G_ANY, G_AWP, G_RIFLE, G_SMG, G_CHEAP, G_SAVE };
static const char *const s_gunName[] = { "any", "awp", "rifle", "smg", "cheap", "save" };
enum { J_NONE, J_ENTRY, J_TRADE, J_FLANK, J_BAIT, J_ALIVE };
static const char *const s_jobName[] = { "none", "entry", "trade", "flank", "bait", "alive" };
enum { OR_CONTACT = 1, OR_KILL = 2, OR_SMOKE = 4 };
enum { IF_AWP, IF_DIED, IF_KILLS, IF_CONTACT, IF_QUIET, IF_KINDS };
static const char *const s_ifName[IF_KINDS] = { "awp", "died", "kills", "contact", "quiet" };
static const int MAX_IFS = 8;
enum { X_AUTO, X_BIG, X_EVEN, X_FREE, X_GROUP };			// (X_GROUP + a group)
static const char *const s_howName[] = { "stand", "duck", "jump", "run" };
static const char *const s_slotName[PB_SLOTS] = { "pistol", "won", "lost", "gun", "slump", "last" };

static const int MAX_PLANS = 128, MAX_GROUPS = 5, MAX_STOPS = 12, MAX_THROWS = 64, MAX_FINISH = 6, MAX_BOOK = 64;	// (a group a player; the era books hold 64+ plans)
static const int MAX_FILE = 256 * 1024;
static const int MAX_SWITCHES = 3;	// (else and if switches a side makes in a round - STAB BR-3)
static const int NAME_LEN = 40;

struct LsPlans
{
	struct Stop
	{
		Vector at;
		int act = PA_GO;
		int thr[3] = {};			// weapon ids (flash, smoke, he), or -id of a saved throw
		bool onContact = false;		// (thrown at the first sign of them)
		float secs = 0.0f, until = 0.0f;	// a wait: that long; till then in the round
		int group = -1;				// a wait for that group only
		int orBits = 0;				// what else ends a wait
		int meet = -1;				// which of the plan's meetings a wait is (the last stop's is none)
		bool hasYaw = false, foundYaw = false;	// (found: worked out, not the plan's word)
		bool hasLook = false;
		Vector look;				// a hold: where they'd come from, the first place round the corner
		bool hasPair = false;		// a hold: the spot the first one there kept for its crossfire partner
		Vector pairAt;
		float yaw = 0.0f;
	};
	struct Group
	{
		int count = 1;
		std::string name;
		std::vector<Stop> stops, post;
		int site = -1;				// the bomb site its last stop is in
		int near = -1;				// (the site its last stop is nearest, in the zone or round it: a CT's spot by a site)
		int kind = 0, pri = 5, gun = 0, job = 0;
		bool need = false, walk = false, knife = false, stays = false;
		std::string who;			// a bot by name
	};
	// something found out that turns it into another plan
	struct If
	{
		int kind = 0;
		float n = 0.0f;
		bool placed = false, done = false;
		Vector at;					// (about there)
		std::string name;
	};
	struct Plan
	{
		int team = 0, when = PW_ANY, often = 2;
		std::string name;
		std::vector<Group> groups;
		std::vector<std::string> finish;
		std::vector<If> ifs;
		bool hasHit = false;		// only when the rounds have been going on at that site
		Vector hit;
		int hits = 2;
		std::string other, modes;	// the plan for past its deadline; the modes it's for
		int site = -1;				// where most of it goes
		int least = 0, extras = 0, buy = 0, limit = 0;
		float deadline = 0.0f;
		// (what a caller reads into it - worked out once it's read: how fast it goes, -1 a slow, patient one, 1 a rush
		// (for CTs, 1 a forward, aggressive setup, -1 a passive one or a stack); the site a small part of it shows itself
		// at while the rest goes to the other (a fake, a show), -1 none; how many end up at each site)
		float pace = 0.0f;
		int fake = -1;
		int heads[4] = {};
		int at = -1;				// (the site most of it ends nearest, inside the bomb zone or not: a CT setup's spots
									// are round a site, seldom in it)
	};
	struct Throw
	{
		int id = 0, kind = 0, how = HOW_STAND;
		Vector at, vel, pv, land;	// where they stood, the grenade's speed, theirs, where it went off
		float pitch = 0.0f, yaw = 0.0f;
		std::string name;
		// (newer keys, all optional: the grenade's real start point, a how-to, the "landed" radius, the era
		// count, the callouts, the side and where it came from - era, book, mine or community)
		bool hasSrc = false;
		Vector src;
		bool hasRel = false;		// (a jump throw: rel=, the thrower's origin when it left the hand, in the air)
		Vector rel;
		std::string tip, from, to, lib;
		float r = 0.0f;
		int n = 0, side = 0;
	};
	struct BookLine { int slot; std::string name; };
	struct Book { bool order = false; std::vector<BookLine> lines; };
	struct Result { std::string name; int team; int won, lost, lostRow, uses; bool wonLast; };

	// a side's round
	struct Side
	{
		bool on = false, assigned = false;
		Plan plan;
		std::string first;			// the plan it began with (a finish has its own name)
		std::string why;
		float startAt = 0.0f;
		int startAlive = 0;
		int odds = 100;				// a person's call: how likely each bot goes along
		int meets = 0;				// meetings behind it
		float meetUntil = 0.0f;
		unsigned char thrown[MAX_GROUPS][MAX_STOPS] = {};	// (a bit for each of a stop's throws)
		int reached[MAX_GROUPS] = {}, had[MAX_GROUPS] = {};
		Vector lostAt[MAX_GROUPS];	// where and when a group's last one down died (a job not passed into his killer)
		float lostTime[MAX_GROUPS] = {};
		float contactAt = -1.0f, killAt = -1.0f, smokeAt = -1.0f, goAt = -1.0f, looseAt = -1.0f;
		bool post = false, rotated = false;
		float balanceAt = 0.0f;
		// for the record
		std::vector<float> syncs;
		int throws = 0, missed = 0, deaths = 0;
		bool died = false;
		Vector deathAt;
		float deathTime = 0.0f;
		std::string drop;
		float dropTime = 0.0f;
		Vector dropAt;
		std::vector<Vector> deathSpots;
		// (a person's trail: which plan this is - a finish, a switch, the bomb down each a new one - and the
		// site a CT rotation went to)
		int planSerial = 0, rotSite = -1;
		// each person's group (bot_ls_you_kind; bot_ls_people's entry i in slot i), where it goes, and
		// whether they went (-1 not judged)
		int you[LS_PEOPLE] = { -1, -1, -1, -1, -1 }, youUid[LS_PEOPLE] = {}, youWent[LS_PEOPLE] = { -1, -1, -1, -1, -1 }, youSerial[LS_PEOPLE] = {};
		int timeouts = 0;			// meetings given up on (the practice record)
		std::string youPlace[LS_PEOPLE];
		// when each person was told (the judging counts from then), where they stood then, and whether their
		// call is settled for the round (judged, or overtaken: a rotation called before they could be judged)
		float youAt[LS_PEOPLE] = {};
		Vector youFrom[LS_PEOPLE];
		bool youDone[LS_PEOPLE] = {}, youKept[LS_PEOPLE] = {};
		// (the plans this round has run, by plain name, and the switches it made: a switch never goes back to
		// one, and there are only so many - two plans whose else is each other flipped five times a second)
		std::vector<std::string> used;
		int switches = 0;
		// what this side found out about the other this round, for the caller's read of them (LsCallers below): the
		// ones it saw at each site before the plant (bits by player), kills and deaths there, its first contact
		unsigned int seen[4] = {};
		int siteKills[4] = {}, siteDeaths[4] = {};
		float firstContact = -1.0f;
		// the caller's pick, for the record: who, how well he reads the game, his style, why, and what was a poor call
		std::string caller, callStyle, callWhy, callBad;
		float callQ = -1.0f;
	};
	// what it remembers from round to round
	struct Memory
	{
		int pistolRound = -100, losses = 0, orderAt = 0;
		bool won = false;
		int force = 0;				// 1 a plan, 2 none, 3 the book
		std::string forceName;
		int forceLeft = 0;			// rounds (-1 till told otherwise)
		std::string call;			// a person's, for the next round
		int callOdds = 100;
	};
	struct Bot
	{
		int uid = 0, round = -1, team = 0, phase = PH_NONE;
		int group = 0, slot = 0, stop = 0, tries = 0;
		Vector dest;
		float startAt = 0.0f, nextTry = 0.0f, until = 0.0f, best = 1e9f, hereAt = 0.0f, progAt = 0.0f, helpAt = 0.0f, tradeUntil = 0.0f;
		int forgot = -1;			// (a stop whose throw it didn't think of)
		int reserve = 0;			// (a group's gun wish: the group + 1)
		float stamp = -1.0f;		// the state it was put in (its time): still in it?
		// a throw
		int sv = SV_NONE, svStop = 0, svKind = 0, svSaved = 0, svBit = 0, svTry = 0, failed = 0;
		bool svOnGo = false, letGo = false, svUnsafe = false;
		bool svCareful = false, svBlinds = false;	// (a flash: it won't throw one that blinds it; and one would)
		bool svSpotTried = false, svSpotOn = false;	// (a flash: a spot by cover looked for; going there)
		Vector svSpot;
		float svAt = 0.0f, svUntil = 0.0f, svPhaseAt = 0.0f, svPickAt = 0.0f;
		float errYaw = 0.0f, errPitch = 0.0f, errSpeed = 1.0f;
		Vector svTo;
		bool holdSpot = false;
		Vector holdAt;				// a hold: its own spot
		// a trade or a crossfire swing: where it peeks from (and when it goes), the fight it's in on
		float swingAt = 0.0f, xfSince = 0.0f;
		Vector swingTo, swingLook;
		int xfFoe = 0;
		int pathLogged = -1;		// (bot_ls_trace: the stop whose way there it logged)
		Throw thr;					// the throw itself: the saved one, or one worked out on the spot
	};
	// the last throw of each player
	struct Thrown
	{
		int uid = 0, kind = 0, how = 0;
		float time = -100.0f;
		Vector at, vel, pv, pos, want, src;
		float pitch = 0.0f, yaw = 0.0f;
		bool flying = false, landed = false, planned = false, popped = false;
		float landedAt = -100.0f;
		int saved = 0;
		float away = 0.0f, err = 0.0f;
		EntityHandle<CBaseEntity> ent;
	};

	static void Note(const char *fmt, ...);
	static void Answer(const char *fmt, ...);
	static int Slot(int team) { return team == CT ? 1 : 0; }
	static int TeamOf(int slot) { return slot ? CT : TERRORIST; }
	static const char *TeamName(int team) { return team == CT ? "CT" : "T"; }
	static float RoundTime() { return TheCSBots() ? TheCSBots()->GetElapsedRoundTime() : 0.0f; }

	static bool ReadFile(std::string *out);
	static bool ReadOwn(std::string *out);
	static bool WriteFile(const std::string &text);
	static void Parse(const std::string &text);
	static void Load();
	static Plan *Find(int team, const std::string &name);
	static Plan *Match(int team, const char *words);
	static Throw *FindThrow(int id);
	static bool ReadThrow(const std::vector<std::string> &w, const std::string &name, Throw *t);
	static void LoadLib();

	static const char *WhyNot(int team);
	static bool Usable(int team);
	static bool Fits(const Plan &p, int kind);
	static float Weight(const Plan &p, int kind);
	static Plan *PickWeighted(int team, int kind);
	static bool PickBook(int team, int kind, Plan **out, std::string *why);
	static void Pick(int team);
	static void Start(int team, const Plan &p, const char *why, bool keepRecord);
	static void Assign(int team, bool midRound);
	static void Drop(int team, const char *why);
	static void Meetings(int team);
	static void Balance(int team);
	static void Reserve(int team);
	static void PassOn(int team);
	static void Join(int team);
	static void Rotate(CCSBot **bots, int n);
	static bool Post(int team);
	static bool Ifs(int team, CCSBot **bots, int n);
	static bool SwitchTo(int team, const std::string &name, const char *why);
	static float KindScore(CCSBot *me, int kind, const std::string &who);
	static bool WaitOver(CCSBot *me, Bot *b);
	static bool Ended(const Side &s, int bits, float since);
	static int Heads(int team);
	static void Finish(int team, bool must = false);
	static void SideStep(int team);
	static void NewRound();
	static void EndRound(int winner);
	static void Step();
	static void NewMap();
	static void Flights();
	static bool LastRound();

	static Bot *Of(const CCSBot *me);
	static int Members(int team, CCSBot **out, int most);
	static Vector Spread(const Vector &at, int slot);
	static void Out(CCSBot *me, Bot *b, const char *why);
	static void SendGo(CCSBot *me, Bot *b);
	static void Next(CCSBot *me, Bot *b);
	static void Arrive(CCSBot *me, Bot *b);
	static void Wait(CCSBot *me, Bot *b);
	static void Hold(CCSBot *me, Bot *b);
	static Vector CrossfireSpot(CCSBot *me, Bot *b, Stop &st);
	static bool Drive(CCSBot *me, Bot *b);
	static bool FlashSpot(CCSBot *me, const Stop &st, const Stop *to, Vector *out);
	static bool ClaimThrow(CCSBot *me, Bot *b);
	static bool ThrowTick(CCSBot *me, Bot *b);
	static void ThrowEnd(CCSBot *me, Bot *b, const char *how);
	static bool StretchTarget(CCSBot *me, const Stop &from, const Stop *to, float frac, Vector *out);
	static bool Busy(CCSBot *me);
	static void Trade(CBasePlayer *victim, CBasePlayer *killer);
	static Vector AppearAt(CCSBot *me, const Vector &foe);
	static bool SwingSpot(CCSBot *me, const Vector &foe, const Vector &mate, float most, Vector *out);
	static Vector PreAim(CCSBot *me, const Vector &at);

	static void CmdSave();
	static void CmdDelete();
	static void SimLine(const char *winner);
};

typedef LsPlans P;

static std::vector<P::Plan> s_plans;
static std::vector<P::Throw> s_throws;
// the map's lineup library (maps/<map>.lineups.lsp: the app's era and book lineups, ids from 5000, never written
// here): plans and practice use its ids as they do the person's own saved throws, outside their cap
static const int LIB_FIRST = 5000, MAX_LIB = 256;
static std::vector<P::Throw> s_lib;
static unsigned int s_libHash = 0;
static P::Book s_book[2];
static std::vector<P::Result> s_results;
static P::Side s_side[2];
static P::Memory s_mem[2];
static P::Bot s_bots[MAX_CLIENTS + 1];
static P::Thrown s_thrown[MAX_CLIENTS + 1];
static char s_map[64] = "";
static unsigned int s_hash = 0;
static int s_round = -1;
static int s_navLoads = -1;
static float s_nextStep = 0.0f, s_beganAt = 0.0f;
static bool s_picked = false, s_ended = true;
static int s_flying = 0;
static int s_evSerial = 0;
static int s_fought[3] = { -1, -1, -1 };	// the site the last rounds were about (-1 neither)
static int s_planted = -1;		// the site the bomb went down at this round
static float s_plantedAt = -1.0f;	// and when, in the round
// each person's last parts on each side (the way and the end of the group they were given, newest first): a part
// they just played is less likely to come up again, the way a real team moves its entry and support around
static const int YOU_HIST = 3;
static std::string s_youHist[2][LS_PEOPLE][YOU_HIST];
// a round restarted before it ended (a Career night's extra restart after LIVE, the engine's "Game Commencing",
// an sv_restart mid-round): the round is played again with the plan each side had and the parts people had,
// not a new draw - the person isn't given a second job for the same round
static std::string s_keepPlan[2];
static int s_endedBy = -1;		// how the last round ended: its winner, 0 nobody (a draw or a restart), -1 not yet
static int s_keepYou[2][LS_PEOPLE] = { { -1, -1, -1, -1, -1 }, { -1, -1, -1, -1, -1 } };
// the simulator
static int s_simLeft = 0, s_simDone = 0, s_simWins[2] = {}, s_simRuns[2] = {};
static bool s_simWait = false;

// ---- small helpers -------------------------------------------------------------------------

void P::Note(const char *fmt, ...)
{
	char text[700];
	va_list ap;
	va_start(ap, fmt);
	Q_vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	UTIL_LogPrintf("LS_PLAN %s\n", text);
}

void P::Answer(const char *fmt, ...)
{
	char text[160], out[192];
	va_list ap;
	va_start(ap, fmt);
	Q_vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	Q_snprintf(out, sizeof(out), "%d %s", ++s_evSerial, text);
	CVAR_SET_STRING("ls_plan_ev", out);
	CONSOLE_ECHO("ls_plan: %s\n", text);
}

// a name from a file or chat: no control characters, quotes or anything a console or JSON minds
static std::string CleanName(const char *s)
{
	std::string out;
	for (; *s && (int)out.size() < NAME_LEN; s++)
	{
		unsigned char c = (unsigned char)*s;
		if (c < 32 || c == 127 || c == '"' || c == '\\' || c == ';' || c == '%')
			continue;
		out += char(c);
	}
	while (!out.empty() && out[out.size() - 1] == ' ')
		out.erase(out.size() - 1);
	while (!out.empty() && out[0] == ' ')
		out.erase(0, 1);
	// (cut mid-letter: the rest of a UTF-8 letter goes)
	size_t k = out.size();
	while (k > 0 && ((unsigned char)out[k - 1] & 0xC0) == 0x80)
		k--;
	if (k > 0 && ((unsigned char)out[k - 1] & 0xC0) == 0xC0)
	{
		unsigned char lead = (unsigned char)out[k - 1];
		size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
		if (out.size() - (k - 1) < need)
			out.erase(k - 1);
	}
	return out;
}

// letters and digits, single spaces, lowercase: how names are compared
static std::string Plain(const char *s)
{
	std::string out;
	for (; *s; s++)
	{
		unsigned char c = (unsigned char)*s;
		if (c == '\'')
			continue;
		if (c >= 'A' && c <= 'Z')
			out += char(c + 32);
		else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 128)
			out += char(c);
		else if (!out.empty() && out[out.size() - 1] != ' ')
			out += ' ';
	}
	while (!out.empty() && out[out.size() - 1] == ' ')
		out.erase(out.size() - 1);
	return out;
}

// and as it's heard: a plural is the same word ("tunnels rush", by voice)
static std::string Heard(const char *s)
{
	std::string p = Plain(s) + " ", out;
	for (size_t i = 0; i < p.size(); i++)
		if (!(p[i] == 's' && i + 1 < p.size() && p[i + 1] == ' ' && i > 1 && p[i - 1] != ' '))
			out += p[i];
	out.erase(out.size() - 1);
	return out;
}

static const char *NadeName(int id)
{
	return id == WEAPON_FLASHBANG ? "flash" : id == WEAPON_SMOKEGRENADE ? "smoke" : id == WEAPON_HEGRENADE ? "he" : "none";
}

static int NadeId(const char *s)
{
	return !Q_stricmp(s, "flash") ? WEAPON_FLASHBANG : !Q_stricmp(s, "smoke") ? WEAPON_SMOKEGRENADE : !Q_stricmp(s, "he") ? WEAPON_HEGRENADE : 0;
}

static int WordIn(const char *v, const char *const *names, int n)
{
	for (int i = 0; i < n; i++)
		if (!Q_stricmp(v, names[i]))
			return i;
	return 0;
}
#define WORD_IN(v, names) WordIn(v, names, (int)(sizeof(names) / sizeof(names[0])))

// a word in a comma list
static bool InList(const std::string &list, const char *word)
{
	std::string want = std::string(",") + word + ",";
	return word[0] && (("," + list + ",").find(want) != std::string::npos);
}

// How a plan is carried out in the game mode that's on (gm_tactics says which: ls_plan_mode): as a normal
// round; as a post to hold, through the mode's own goals (the mode comes first); not at all
// (MK_LAYER: the mode's own plugin moves the bots - Hide and Seek's; the plan only says who goes where,
// read with ls_plan route)
enum { MK_NORMAL, MK_POSTS, MK_NONE, MK_LAYER };
static int ModeKind(int team = 0)
{
	// (Jailbreak's prisoners: gm_jail moves them - a breakout plan says where)
	if (team == TERRORIST && cv_ls_plan_mode.string && !Q_stricmp(cv_ls_plan_mode.string, "jailbreak"))
		return MK_LAYER;
	// (Zombie Plague's humans: its holdout code moves them - a plan says which holdouts)
	if (team == CT && cv_ls_plan_mode.string && (!Q_stricmp(cv_ls_plan_mode.string, "zombie") || !Q_stricmp(cv_ls_plan_mode.string, "zp5")))
		return MK_LAYER;
	// (Base Builder's builders: gm_botbuild builds and moves them - a plan says where the base goes)
	if (team == CT && cv_ls_plan_mode.string && !Q_stricmp(cv_ls_plan_mode.string, "basebuilder"))
		return MK_LAYER;
	const char *id = cv_ls_plan_mode.string ? cv_ls_plan_mode.string : "";
	static const char *const posts[] = { "laststand", "jailbreak" };
	static const char *const none[] = { "ze", "zombie", "zp5", "deathrun", "soccerjam", "surf", "kreedz", "race", "csdm", "csdm_ffa", "gungame",
		"gungame_solo", "gungame_team", "knife", "grenadewar", "fun", "paintball", "basebuilder", "br", "br_duo", "br_squads" };
	for (const char *m : posts)
		if (!Q_stricmp(id, m))
			return MK_POSTS;
	if (!Q_stricmp(id, "hns"))
		return MK_LAYER;
	for (const char *m : none)
		if (!Q_stricmp(id, m))
			return MK_NONE;
	return MK_NORMAL;
}

static int TeamWord(const char *s)
{
	// (a mode's own name for a side: the side it plays on)
	if (!Q_stricmp(s, "defenders") || !Q_stricmp(s, "guards") || !Q_stricmp(s, "seekers"))
		return CT;
	if (!Q_stricmp(s, "hiders"))
		return TERRORIST;
	if (!Q_stricmp(s, "prisoners"))
		return TERRORIST;
	if (!Q_stricmp(s, "builders") || !Q_stricmp(s, "humans"))
		return CT;
	return !Q_stricmp(s, "t") ? TERRORIST : !Q_stricmp(s, "ct") ? CT : 0;
}

static bool GoodNum(float f)
{
	return f > -16384.0f && f < 16384.0f;	// (nan is neither)
}

static bool ReadFloats(const char *s, float *out, int n)
{
	for (int i = 0; i < n; i++)
	{
		char *end = nullptr;
		out[i] = strtof(s, &end);
		if (end == s || !GoodNum(out[i]))
			return false;
		s = end;
		if (i + 1 < n)
		{
			if (*s != ',')
				return false;
			s++;
		}
	}
	return *s == '\0';
}

static bool ReadVec(const char *s, Vector *v)
{
	float f[3];
	if (!ReadFloats(s, f, 3))
		return false;
	*v = Vector(f[0], f[1], f[2]);
	return true;
}

static int ZoneAt(const Vector &at)
{
	if (!TheCSBots() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB)
		return -1;
	int best = -1;
	float bestD = 500.0f;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		const CCSBotManager::Zone *zone = TheCSBots()->GetZone(z);
		float d = zone->m_extent.Contains(&at) ? 0.0f : float((zone->m_center - at).Length2D());
		if (d < bestD && Q_fabs(zone->m_center.z - at.z) < 300.0f)
		{
			bestD = d;
			best = z;
		}
	}
	return best;
}

// Stops found to have no way there on this map (by the nav when a plan starts, or by a bot that tried for 15 s):
// passed over at once after that, said once
// (by its nav area: a stop on a box top the mesh doesn't join up had banned the sites' reachable stops round it,
// 90 units off, and dust2's A was left empty in every CT plan that held it)
// (the areas are the loaded nav's: a reload - the same map again, or its nav rebuilt - makes new ones, and an
// old pointer could now be any area)
static std::vector<const CNavArea *> s_noWay;
static int s_noWayNavLoads = -1;

static void NoWayFresh()
{
	if (s_noWayNavLoads != g_lsNavLoads)
	{
		s_noWay.clear();
		s_noWayNavLoads = g_lsNavLoads;
	}
}

static bool NoWay(const Vector &at)
{
	NoWayFresh();
	const CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&at);
	for (const CNavArea *v : s_noWay)
		if (v == area)
			return true;
	return false;
}

static void NoWayAdd(const CNavArea *area)
{
	NoWayFresh();
	if (area && std::find(s_noWay.begin(), s_noWay.end(), area) == s_noWay.end())
		s_noWay.push_back(area);
}

// (what Start's searches found for a stop - a way to it from the side's spawn, a spot moved to, none - kept for
// the nav it was found on: each Start used to search again, up to about 55 a side, every round and on every
// switch, finish and call; the answer only changes with the nav. STAB BR-6)
enum { SWAY_OK, SWAY_MOVED, SWAY_NONE };
struct StopWay
{
	Vector at, to;
	const CNavArea *home, *area;
	int kind;
};
static std::vector<StopWay> s_stopWays;
static int s_stopWaysNavLoads = -1;

static StopWay *StopWayFind(const Vector &at, const CNavArea *home)
{
	if (s_stopWaysNavLoads != g_lsNavLoads)
	{
		s_stopWays.clear();
		s_stopWaysNavLoads = g_lsNavLoads;
	}
	for (StopWay &w : s_stopWays)
		if (w.home == home && w.at == at)
			return &w;
	return nullptr;
}

static void StopWayAdd(const Vector &at, const CNavArea *home, int kind, const Vector &to, const CNavArea *area)
{
	if (StopWayFind(at, home) || s_stopWays.size() >= 4096)
		return;
	StopWay w;
	w.at = at;
	w.to = to;
	w.home = home;
	w.area = area;
	w.kind = kind;
	s_stopWays.push_back(w);
}

static Vector OnNav(const Vector &at)
{
	CNavArea *area = TheNavAreaGrid.GetNavArea(&at);
	if (!area)
		area = TheNavAreaGrid.GetNearestNavArea(&at);
	if (!area)
		return at;
	Vector out;
	area->GetClosestPointOnArea(&at, &out);
	return out;
}

static void Publish(int slot, const char *name, bool called)
{
	char out[64];
	Q_snprintf(out, sizeof(out), "%s%s", called ? "!" : "", name);
	CVAR_SET_STRING(slot ? "ls_plan_ct" : "ls_plan_t", out);
}

// a line for the app's simulator: in the log and on the console
static void SimPrint(const char *what, const std::string &json)
{
	UTIL_LogPrintf("%s %s\n", what, json.c_str());
	SERVER_PRINT((std::string(what) + " " + json + "\n").c_str());
}

static int Uid(CBasePlayer *p)
{
	return p ? GETPLAYERUSERID(p->edict()) : 0;
}

static bool OnTeam(CBasePlayer *p, int team)
{
	return p && !FNullEnt(p->pev) && p->m_iTeam == team && p->IsAlive();
}

// The nav's place name at a spot ("BombsiteA", "MiddleDoors"; "" none), letters and digits only
static std::string PlaceName(const Vector &at)
{
	Vector p = at;
	CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&p);
	if (!a || !a->GetPlace())
		return "";
	// (as the nav loaded it: the fallback table only when there are no phrases - with them loaded, a miss in their
	// list read the fallback's name for that number, another place. STAB BR-13)
	const char *name = LsPlaceName(a->GetPlace());
	std::string out;
	for (const char *c = name; c && *c && out.size() < 40; c++)
		if (isalnum((unsigned char)*c))
			out += *c;
	return out;
}

// Co-op Career's people (bot_ls_people "<name>/<kind>,..."): the names and positions, in order (up to
// LS_PEOPLE; a name is everything before an entry's last '/')
struct LsPerson { std::string name; int kind = 0; };
static int LsPeople(LsPerson *out)
{
	int n = 0;
	std::string list = cv_bot_ls_people.string;
	size_t at = 0;
	while (at <= list.size() && n < LS_PEOPLE)
	{
		size_t end = list.find(',', at);
		if (end == std::string::npos)
			end = list.size();
		std::string e = list.substr(at, end - at);
		at = end + 1;
		size_t slash = e.rfind('/');
		std::string name = slash == std::string::npos ? e : e.substr(0, slash);
		if (name.empty())
			continue;
		out[n].name = name;
		out[n].kind = slash == std::string::npos ? 0 : WORD_IN(e.substr(slash + 1).c_str(), s_kindName);
		n++;
	}
	return n;
}

// A person by name on that side, alive (a bot's only with bot_ls_people_bots: bench tests)
static CBasePlayer *LsPersonNamed(const std::string &name, int team)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!OnTeam(p, team) || (p->IsBot() && cv_bot_ls_people_bots.value <= 0.0f))
			continue;
		if (!Q_strcmp(STRING(p->pev->netname), name.c_str()))
			return p;
	}
	return nullptr;
}

// A person's starting position: their bot_ls_people entry's, else bot_ls_you_kind (0 none)
static int LsPersonKind(CBasePlayer *p)
{
	if (cv_bot_ls_people.string[0])
	{
		LsPerson ps[LS_PEOPLE];
		int n = LsPeople(ps);
		for (int i = 0; p && i < n; i++)
			if (!Q_strcmp(STRING(p->pev->netname), ps[i].name.c_str()))
				return ps[i].kind;
		return 0;
	}
	return cv_bot_ls_you_kind.string[0] ? WORD_IN(cv_bot_ls_you_kind.string, s_kindName) : 0;
}

// A person's ls_you cvars: slot i's own, and ls_you_t / ls_you_ct for the first
static void LsYouSet(int team, int slot, const char *value)
{
	bool ct = team == CT;
	if (slot >= 0 && slot < LS_PEOPLE)
		CVAR_SET_STRING(cv_ls_you_slot[ct ? 1 : 0][slot].name, value);
	if (slot == 0)
		CVAR_SET_STRING(ct ? "ls_you_ct" : "ls_you_t", value);
}

// How well a group suits a person's starting position (bot_ls_you_kind / bot_ls_people), 0-100; -1 not theirs
// to take (a group for a bot by name). A group of their kind is theirs outright; a plan without one (most T
// plays have no "entry" or "anchor" group) is read the way a team would hand it out: the entry goes in
// first where the hit is, a support trades and flashes in a group of two or more, a lurker goes alone and
// off to a flank, an AWPer takes the AWP's group, an anchor on T plays the steady part away from the bomb
// (the other site, mid, the cat hold), on CT a spot that stays put. The bomb's group and the AWP's are kept
// for their own players where the plan has another job fit for the position.
static int PartFit(const P::Group &gr, int kind, int team)
{
	if (!gr.who.empty())
		return -1;
	// (their own kind suits best, but isn't the only part: an anchor isn't on B every round - 2026-12-18, "hold
	// bombsite b" all six CT rounds - nor a lurker on the one lurk; the AWP's part is the AWPer's outright)
	if (kind > 0 && gr.kind == kind)
		return kind == K_AWP ? 100 : 80;
	bool bomb = gr.kind == K_BOMB, awp = gr.kind == K_AWP || gr.gun == G_AWP;
	int fit = 30;
	switch (kind)
	{
	case K_ENTRY:
		fit += (gr.job == J_ENTRY ? 35 : 0) + (bomb ? 20 : 0) + Q_min(gr.count, 4) * 4 - (gr.count == 1 && !bomb ? 15 : 0);
		break;
	case K_SUPPORT:
		fit += (gr.job == J_TRADE ? 35 : 0) + (gr.count >= 2 ? 20 : -10) + (bomb ? 5 : 0);
		break;
	case K_LURK:
		fit += (gr.job == J_FLANK ? 35 : 0) + (gr.count == 1 ? 25 : 0) + (bomb ? -20 : 0);
		break;
	case K_ANCHOR:
		if (team == CT)
			fit += (gr.stays ? 35 : 0) + (gr.site >= 0 ? 25 : 0) + (gr.count == 1 ? 5 : 0) + (gr.kind == K_ROTATOR ? -15 : 0);
		else
			fit += (bomb ? -5 : 20) + (gr.job == J_FLANK || gr.job == J_TRADE ? 10 : 0) + (gr.count >= 2 ? 5 : 0);
		break;
	case K_ROTATOR:
		fit += gr.stays ? -20 : 10;
		break;
	case K_AWP:
		// (the AWPer's part is the AWP's, wherever the plan has one)
		fit -= awp ? 0 : 15;
		break;
	default:
		fit += Q_min(gr.count, 4) * 3;
		break;
	}
	// (the AWP's part needs the gun; a lurk is a lurker's)
	if (awp && kind != K_AWP)
		fit -= 30;
	else if (awp)
		fit += 40;
	if (gr.kind == K_LURK && kind != K_LURK)
		fit -= 15;
	return Q_max(fit, 1);
}

// The 2D distance from a point to a segment
static float SegDist2D(const Vector &p, const Vector &a, const Vector &b)
{
	float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
	float t = len > 1.0f ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len : 0.0f;
	t = Q_max(0.0f, Q_min(1.0f, t));
	float ex = a.x + t * dx - p.x, ey = a.y + t * dy - p.y;
	return sqrtf(ex * ex + ey * ey);
}

// Whether a person is doing the part they were given: at its end or one of its holds, or on its way there - by
// one of its stops or between two of them, and a good bit nearer the end than where they were told. A long
// part's first stops (long doors, the tunnels' mouth) are where it waits for the others: going there is going.
static bool OnTheWay(const Vector &me, const Vector &from, const P::Group &gr)
{
	const std::vector<P::Stop> &st = gr.stops;
	if (st.empty())
		return false;
	const Vector &to = st.back().at;
	float d = float((me - to).Length2D());
	if (d < 700.0f)
		return true;
	for (const P::Stop &p : gr.post)
		if ((me - p.at).Length2D() < 450.0f)
			return true;
	if (d > 0.8f * float((from - to).Length2D()))
		return false;
	for (size_t i = 1; i < st.size(); i++)
		if (SegDist2D(me, st[i - 1].at, st[i].at) < 450.0f)
			return true;
	return false;
}

// Whether a bot is one of bot_ls_caller's names
static bool NamedCaller(CCSBot *b)
{
	if (!b || !cv_bot_ls_caller.string[0])
		return false;
	std::string list = cv_bot_ls_caller.string, me = STRING(b->pev->netname);
	size_t at = 0;
	while (at <= list.size())
	{
		size_t end = list.find(',', at);
		if (end == std::string::npos)
			end = list.size();
		if (!Q_stricmp(list.substr(at, end - at).c_str(), me.c_str()))
			return true;
		at = end + 1;
	}
	return false;
}

// A call for the plugins to say (the caller's name, the call, where)
static void Call(int slot, const char *caller, const char *call, const std::string &place)
{
	char out[128];
	Q_snprintf(out, sizeof(out), "%d %s|%s|%s", ++s_callSerial, caller, call, place.c_str());
	CVAR_SET_STRING(slot ? "ls_call_ct" : "ls_call_t", out);
}

// The same for the rest of the brain (cs_bot_ls_team.cpp: a person sitting on the bomb): "plant" (the site's
// held, come plant it), "hunt" (no bomb coming: going for the kills); at: where, or none
void LsPlanCall(int team, CBasePlayer *pCaller, const char *call, const Vector *at)
{
	if (!pCaller || (team != CT && team != TERRORIST))
		return;
	Call(team == CT ? 1 : 0, STRING(pCaller->pev->netname), call, at ? PlaceName(*at) : std::string());
}

// Reads bot_ls_knows' file again when it changed (each round's start)
static void LoadKnows()
{
	char name[40];
	size_t n = 0;
	for (const char *c = cv_bot_ls_knows.string; c && *c && n + 1 < sizeof(name) && n < 32; c++)
		if (isalnum((unsigned char)*c) || *c == '_')
			name[n++] = *c;
	name[n] = '\0';
	if (!name[0])
	{
		s_knows.clear();
		s_knowsHash = 1;
		return;
	}
	char rel[96];
	Q_snprintf(rel, sizeof(rel), "maps/%s.knows", name);
	int len = 0;
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	std::string text = data ? std::string((const char *)data, (size_t)Q_max(0, Q_min(len, 65536))) : "";
	if (data)
		FREE_FILE(data);
	unsigned int h = 2166136261u;
	for (char ch : text)
		h = (h ^ (unsigned char)ch) * 16777619u;
	if (h == s_knowsHash)
		return;
	s_knowsHash = h;
	s_knows.clear();
	size_t at = 0;
	while (at < text.size() && s_knows.size() < 2048)
	{
		size_t end = text.find('\n', at);
		if (end == std::string::npos)
			end = text.size();
		std::string line = text.substr(at, end - at);
		at = end + 1;
		size_t t1 = line.find('\t'), t2 = t1 == std::string::npos ? t1 : line.find('\t', t1 + 1);
		if (t2 == std::string::npos)
			continue;
		std::string key = line.substr(0, t1) + "\n" + line.substr(t1 + 1, t2 - t1 - 1);
		for (char &ch : key)
			ch = (char)tolower((unsigned char)ch);
		s_knows.push_back({ key, clamp(atoi(line.c_str() + t2 + 1), 0, 100) });
	}
}

// How well a bot knows a plan, 0-1 (1 when nobody said)
static float Knows(CCSBot *b, const std::string &plan)
{
	if (s_knows.empty() || !b)
		return 1.0f;
	std::string key = std::string(STRING(b->pev->netname)) + "\n" + plan;
	for (char &ch : key)
		ch = (char)tolower((unsigned char)ch);
	for (const auto &k : s_knows)
		if (k.first == key)
			return float(k.second) / 100.0f;
	return 1.0f;
}

// ---- the file ------------------------------------------------------------------------------

// The other plan file's name from bot_ls_plans_file, cleaned ("" when it's unset or has nothing usable)
static void OtherFile(char *out, size_t size)
{
	size_t n = 0;
	for (const char *c = cv_bot_ls_plans_file.string; c && *c && n + 1 < size && n < 32; c++)
	{
		if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_')
			out[n++] = *c;
	}
	out[n] = '\0';
}

static bool LoadText(const char *rel, std::string *out)
{
	int len = 0;
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	if (!data)
		return false;
	out->assign((const char *)data, (size_t)Q_max(0, Q_min(len, MAX_FILE)));
	FREE_FILE(data);
	size_t nul = out->find('\0');
	if (nul != std::string::npos)
		out->resize(nul);
	return true;
}

// The line's first word ("" for a blank line or a comment)
static std::string FirstWord(const std::string &text, size_t pos, size_t end)
{
	size_t s = text.find_first_not_of(" \t\r", pos);
	if (s == std::string::npos || s >= end || text.compare(s, 2, "//") == 0)
		return "";
	size_t e = text.find_first_of(" \t\r\n", s);
	return text.substr(s, (e == std::string::npos || e > end ? end : e) - s);
}

// A file with plans or a playbook in it (not only the saved throws of /savethrow)
static bool HasPlans(const std::string &text)
{
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		size_t end = nl == std::string::npos ? text.size() : nl;
		std::string w = FirstWord(text, pos, end);
		if (w == "plan" || w == "book")
			return true;
		pos = end + 1;
	}
	return false;
}

// The line's second word ("" when there's none)
static std::string SecondWord(const std::string &text, size_t pos, size_t end)
{
	size_t s = text.find_first_not_of(" \t\r", pos);
	if (s == std::string::npos || s >= end)
		return "";
	s = text.find_first_of(" \t\r", s);
	if (s == std::string::npos || s >= end)
		return "";
	s = text.find_first_not_of(" \t\r", s);
	if (s == std::string::npos || s >= end)
		return "";
	size_t e = text.find_first_of(" \t\r\n", s);
	return text.substr(s, (e == std::string::npos || e > end ? end : e) - s);
}

// A side's bit (1 T, 2 CT) by a plan or book line's side word (a mode's own name for a side too: TeamWord)
static int SideBit(const std::string &word)
{
	int team = TeamWord(word.c_str());
	return team == TERRORIST ? 1 : team == CT ? 2 : 0;
}

// The sides a file has plans or a playbook for (bit 1 T, 2 CT: a plan or book line of that side), and whether
// it says "replace both": then its plans replace the fallback book for both sides, as before 2.0's per-side rule
static int PlanSides(const std::string &text, bool *both)
{
	int sides = 0;
	*both = false;
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		size_t end = nl == std::string::npos ? text.size() : nl;
		std::string w = FirstWord(text, pos, end);
		if (w == "plan" || w == "book")
			sides |= SideBit(SecondWord(text, pos, end));
		else if (w == "replace")
			*both = SecondWord(text, pos, end) == "both";
		pos = end + 1;
	}
	return sides;
}

// The fallback book's lines for some sides only (bit 1 T, 2 CT): each plan of those sides with every line under
// it (its groups, stops, posts, who, finish, else and if lines: a plan's hand-offs name plans of its own side, so
// they stay in the book), that side's book lines, and the book's throws (a throw id both have is the person's).
// Its "lsp" line, the other side's plans and book, and anything else are left out.
static void BookSides(const std::string &book, int want, std::string *out)
{
	int in = 0;		// (the side of the plan the lines belong to; 0: another side's, or none yet)
	size_t pos = 0;
	while (pos < book.size())
	{
		size_t nl = book.find('\n', pos);
		size_t end = nl == std::string::npos ? book.size() : nl;
		std::string w = FirstWord(book, pos, end);
		bool keep = false;
		if (w == "plan")
		{
			in = SideBit(SecondWord(book, pos, end)) & want;
			keep = in != 0;
		}
		else if (w == "group" || w == "stop" || w == "post" || w == "who" || w == "finish" || w == "else" || w == "if")
			keep = in != 0;
		else if (w == "book")
			keep = (SideBit(SecondWord(book, pos, end)) & want) != 0;
		else if (w == "throw")
			keep = true;
		if (keep)
		{
			out->append(book, pos, end - pos);
			*out += "\n";
		}
		pos = end + 1;
	}
}

// Where each side's plans come from now (ReadFile; for the log and ls_plan list): "own", "book", "file" (another
// plan file: bot_ls_plans_file), "" none
static std::string s_from[2];
static std::string s_fromBook;

// The map's own file, maps/<map>.lsp: the person's (the app's Tactics page; /savethrow and /delthrow write it)
bool P::ReadOwn(std::string *out)
{
	char rel[128];
	Q_snprintf(rel, sizeof(rel), "maps/%s.lsp", STRING(gpGlobals->mapname));
	return LoadText(rel, out);
}

// The plans in play: bot_ls_plans_file's, else the map's own file, else the fallback book, a side at a time.
// The person's own file has plans for a side (a plan or book line of it): that side plays only theirs, and the
// other side plays the fallback book's (its plans, their hand-offs and its book lines, never mixed with the
// person's within a side). A file that says "replace both" plays only itself on both sides once it has plans
// (before 2.0's per-side rule, every file did). A file of the person's with no plans in it - only throws saved
// with /savethrow - doesn't turn the book off: its throws are played with the book's plans (the book's lines
// after them; a throw id both have is the person's)
bool P::ReadFile(std::string *out)
{
	char rel[128], other[40];
	s_from[0] = s_from[1] = "";
	s_fromBook = "";
	OtherFile(other, sizeof(other));
	if (other[0])
	{
		Q_snprintf(rel, sizeof(rel), "maps/%s.%s.lsp", STRING(gpGlobals->mapname), other);
		bool there = LoadText(rel, out);
		if (there)
			s_from[0] = s_from[1] = "file";
		return there;
	}
	bool own = ReadOwn(out);
	bool both = false;
	int ownSides = own ? PlanSides(*out, &both) : 0;
	bool plans = own && HasPlans(*out);
	if (plans)
	{
		// (a plan line of another mode's side the brain doesn't know counts as no side: the book plays both)
		for (int k = 0; k < 2; k++)
			s_from[k] = (both || (ownSides & (1 << k))) ? "own" : "";
		if (both || ownSides == 3)
			return true;
	}
	const char *fb = cv_bot_ls_plans_fallback.string;
	std::string book;
	if (!fb || !fb[0] || Q_strlen(fb) >= 32 || Q_strchr(fb, '/') || Q_strchr(fb, '\\') || Q_strchr(fb, '.'))
		return own;
	Q_snprintf(rel, sizeof(rel), "maps/%s.%s.lsp", STRING(gpGlobals->mapname), fb);
	if (!LoadText(rel, &book))
		return own;
	s_fromBook = fb;
	if (!own)
	{
		*out = book;
		s_from[0] = s_from[1] = "book";
		return true;
	}
	if (plans)
	{
		// the sides the person has no plans for: the book's, after the person's file
		int want = 3 & ~ownSides;
		if (!out->empty() && (*out)[out->size() - 1] != '\n')
			*out += "\n";
		BookSides(book, want, out);
		for (int k = 0; k < 2; k++)
			if (want & (1 << k))
				s_from[k] = "book";
		return true;
	}
	s_from[0] = s_from[1] = "book";
	// (the book's body after the person's throws: its own "lsp" line left out; not a tactics file, not used)
	size_t pos = 0;
	while (pos < book.size())
	{
		size_t nl = book.find('\n', pos);
		size_t end = nl == std::string::npos ? book.size() : nl;
		std::string w = FirstWord(book, pos, end);
		pos = end + 1;
		if (w.empty())
			continue;
		if (w != "lsp")
			return true;
		break;
	}
	if (pos >= book.size())
		return true;
	if (!out->empty() && (*out)[out->size() - 1] != '\n')
		*out += "\n";
	out->append(book, pos, std::string::npos);
	return true;
}

bool P::WriteFile(const std::string &text)
{
	// (another plan file is in use: written by the app for tonight, it isn't the map's to keep; a saved
	// throw now would land in it and be lost, or worse, its text would go over the map's own file)
	char other[40];
	OtherFile(other, sizeof(other));
	if (other[0])
		return false;
	char gd[64] = "", path[MAX_OSPATH], tmp[MAX_OSPATH];
	GET_GAME_DIR(gd);
	Q_snprintf(path, sizeof(path), "%s/maps/%s.lsp", gd, STRING(gpGlobals->mapname));
	Q_snprintf(tmp, sizeof(tmp), "%s.part", path);
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return false;
	bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
	ok = fclose(f) == 0 && ok;
	if (!ok)
	{
		remove(tmp);
		return false;
	}
	remove(path);
	if (rename(tmp, path) != 0)
	{
		remove(tmp);
		return false;
	}
	return true;
}

P::Plan *P::Find(int team, const std::string &name)
{
	std::string want = Plain(name.c_str());
	for (Plan &p : s_plans)
		if (p.team == team && Plain(p.name.c_str()) == want)
			return &p;
	return nullptr;
}

P::Throw *P::FindThrow(int id)
{
	for (Throw &t : s_throws)
		if (t.id == id)
			return &t;
	for (Throw &t : s_lib)
		if (t.id == id)
			return &t;
	return nullptr;
}

static const char *KeyOf(const std::vector<std::string> &w, const char *k)
{
	size_t n = Q_strlen(k);
	for (size_t j = 1; j < w.size(); j++)
		if (w[j].size() > n && w[j].compare(0, n, k) == 0 && w[j][n] == '=')
			return w[j].c_str() + n + 1;
	return "";
}

// A throw line's words (name= already cut off): false when it isn't one that can be used
bool P::ReadThrow(const std::vector<std::string> &w, const std::string &name, Throw *pt)
{
	Throw &t = *pt;
	auto key = [&](const char *k) { return KeyOf(w, k); };
	t.id = Q_atoi(key("id"));
	t.kind = NadeId(key("kind"));
	float view[2] = {};
	const char *h = key("how");
	for (int j = 0; j < 4; j++)
		if (!Q_stricmp(h, s_howName[j]))
			t.how = j;
	bool ok = t.id > 0 && t.kind && !name.empty() && ReadVec(key("at"), &t.at)
		&& ReadFloats(key("view"), view, 2) && ReadVec(key("vel"), &t.vel) && ReadVec(key("land"), &t.land)
		&& Q_fabs(view[0]) <= 90.0f && Q_fabs(view[1]) <= 360.0f && t.vel.Length() < 2000.0f;
	if (!ok)
		return false;
	if (!ReadVec(key("pv"), &t.pv) || t.pv.Length() > 1000.0f)
		t.pv = Vector(0, 0, 0);
	t.pitch = view[0];
	t.yaw = view[1];
	t.name = name;
	// (src: within reach of where they stood - or, a jump throw, of where they were when it left the hand)
	t.hasRel = ReadVec(key("rel"), &t.rel) && (t.rel - t.at).Length() < 600.0f;
	t.hasSrc = ReadVec(key("src"), &t.src) && ((t.src - t.at).Length() < 120.0f || (t.hasRel && (t.src - t.rel).Length() < 48.0f));
	t.tip = CleanName(key("tip"));
	std::replace(t.tip.begin(), t.tip.end(), '_', ' ');
	t.from = CleanName(key("from"));
	t.to = CleanName(key("to"));
	t.lib = CleanName(key("lib"));
	float r = 0.0f;
	t.r = ReadFloats(key("r"), &r, 1) && r > 0.0f && r < 1000.0f ? r : t.kind == WEAPON_SMOKEGRENADE ? 64.0f : t.kind == WEAPON_FLASHBANG ? 96.0f : 48.0f;
	t.n = Q_max(0, Q_atoi(key("n")));
	t.side = TeamWord(key("side"));
	return true;
}

// The plan some words mean: its whole name, else all of its name's words said in order
P::Plan *P::Match(int team, const char *words)
{
	std::string said = Heard(words);
	if (said.empty())
		return nullptr;
	Plan *best = nullptr;
	size_t bestLen = 0;
	for (Plan &p : s_plans)
	{
		std::string name = Heard(p.name.c_str());
		if (p.team != team || name.empty())
			continue;
		if (said == name)
			return &p;
		if ((" " + said + " ").find(" " + name + " ") != std::string::npos && name.size() > bestLen)
		{
			best = &p;
			bestLen = name.size();
		}
	}
	return best;
}

// ---- what a caller reads into a plan ----------------------------------------------------------

// a whole word of a name (Plain)
static bool HasWord(const std::string &plain, const char *const *words)
{
	std::string padded = " " + plain + " ";
	for (; *words; words++)
		if (padded.find(std::string(" ") + *words + " ") != std::string::npos)
			return true;
	return false;
}

static int NearSite(const Vector &at, float within);

// Plan::pace, fake, heads, at: by the words people name plans with first (the era books say "rush", "slow", "fake",
// "stack", "push"), then by its shape - its waits and meetings, its walkers, its deadline
static void PlanRead(P::Plan &p)
{
	static const char *const fastT[] = { "rush", "fast", "blitz", "storm", "quick", "early", "zerg", nullptr };
	static const char *const slowT[] = { "slow", "default", "spread", "wait", "creep", "late", "contain", "collapse", "pick", nullptr };
	static const char *const fakeT[] = { "fake", "show", "diversion", "feint", "decoy", nullptr };
	static const char *const pushCT[] = { "push", "aggressive", "forward", "control", "early", "squeeze", "rush", "fast", nullptr };
	static const char *const backCT[] = { "stack", "passive", "retake", "conservative", "save", "hugging", "hug", "back", "heavy", "hold", nullptr };
	std::string n = Plain(p.name.c_str());
	float pace = 0.0f;
	for (int z = 0; z < 4; z++)
		p.heads[z] = 0;
	float waits = 0.0f;
	int meets = 0, walkers = 0, size = 0;
	for (P::Group &g : p.groups)
	{
		size += g.count;
		int z = g.site >= 0 ? g.site : NearSite(g.stops.back().at, 1600.0f);
		g.near = z;
		if (z >= 0 && z < 4)
			p.heads[z] += g.count;
		walkers += g.walk ? g.count : 0;
		for (size_t k = 1; k < g.stops.size(); k++)
		{
			const P::Stop &st = g.stops[k];
			if (st.act != PA_WAIT)
				continue;
			if (st.meet >= 0)
				meets++;
			waits += st.secs + (st.until > 0.0f ? Q_min(st.until, 40.0f) * 0.5f : 0.0f);
		}
	}
	if (p.team == CT)
	{
		pace += HasWord(n, pushCT) ? 0.7f : 0.0f;
		pace -= HasWord(n, backCT) ? 0.6f : 0.0f;
	}
	else
	{
		pace += HasWord(n, fastT) ? 0.7f : 0.0f;
		pace -= HasWord(n, slowT) ? 0.6f : 0.0f;
		pace -= Q_min(0.6f, waits / 25.0f + 0.12f * float(meets));
		pace -= size > 0 ? 0.4f * float(walkers) / float(size) : 0.0f;
		if (!meets && waits <= 0.0f)
			pace += 0.3f;
		if (p.deadline > 0.0f)
			pace += p.deadline <= 45.0f ? 0.2f : p.deadline >= 80.0f ? -0.2f : 0.0f;
	}
	p.pace = clamp(pace, -1.0f, 1.0f);
	p.at = p.site;
	for (int z = 0; z < 4; z++)
		if (p.heads[z] > 0 && (p.at < 0 || p.heads[z] > p.heads[p.at]))
			p.at = z;
	// (a fake: a few show themselves at one site while the plan's weight goes to the other - by name or by its shape)
	p.fake = -1;
	if (p.team == TERRORIST && p.at >= 0)
	{
		for (const P::Group &g : p.groups)
		{
			int z = g.site >= 0 ? g.site : NearSite(g.stops.back().at, 1600.0f);
			if (z >= 0 && z != p.at && g.count <= 2 && size >= 4)
				p.fake = z;
		}
		if (p.fake < 0 && HasWord(n, fakeT) && TheCSBots() && TheCSBots()->GetZoneCount() == 2)
			p.fake = 1 - p.at;
	}
}

// A side's plans read so far (the cap is a side's: the person's T plans and the book's CT ones together can be more
// than one file's 128)
static int Plans(int team)
{
	int n = 0;
	for (const P::Plan &p : s_plans)
		n += p.team == team;
	return n;
}

void P::Parse(const std::string &text)
{
	s_plans.clear();
	s_throws.clear();
	s_book[0] = Book();
	s_book[1] = Book();
	int bad = 0, lineNo = 0;
	bool head = false;
	Plan *plan = nullptr;		// (the plan the lines belong to: null once one couldn't be read)
	Group *group = nullptr;
	bool other = false;			// (in a plan for a side this game doesn't have: its lines are left alone)
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
		pos = nl == std::string::npos ? text.size() : nl + 1;
		lineNo++;
		// its name runs to the end of the line
		std::string name;
		size_t at = line.find(" name=");
		if (at != std::string::npos)
		{
			name = CleanName(line.c_str() + at + 6);
			line.resize(at);
		}
		std::vector<std::string> w;
		size_t i = 0;
		while (i < line.size())
		{
			size_t s = line.find_first_not_of(" \t\r", i);
			if (s == std::string::npos)
				break;
			size_t e = line.find_first_of(" \t\r", s);
			w.push_back(line.substr(s, e == std::string::npos ? std::string::npos : e - s));
			i = e == std::string::npos ? line.size() : e;
		}
		if (w.empty() || w[0].compare(0, 2, "//") == 0)
			continue;
		if (!head)
		{
			if (w[0] != "lsp")
			{
				CONSOLE_ECHO("Loner-Strike: maps/%s.lsp isn't a tactics file; no plans.\n", s_map);
				return;
			}
			head = true;
			continue;
		}
		auto key = [&](const char *k) -> const char * {
			size_t n = Q_strlen(k);
			for (size_t j = 1; j < w.size(); j++)
				if (w[j].size() > n && w[j].compare(0, n, k) == 0 && w[j][n] == '=')
					return w[j].c_str() + n + 1;
			return "";
		};
		bool ok = true;
		const std::string &what = w[0];
		if (other && (what == "group" || what == "stop" || what == "post" || what == "who" || what == "finish" || what == "else" || what == "if"))
			continue;
		if (what == "plan")
		{
			plan = nullptr;
			group = nullptr;
			int team = w.size() > 1 ? TeamWord(w[1].c_str()) : 0;
			other = !team && w.size() > 1;
			if (other)
				continue;
			if (!team || name.empty() || Plans(team) >= MAX_PLANS || Find(team, name))
				ok = false;
			else
			{
				Plan p;
				p.team = team;
				p.name = name;
				const char *v = key("when");
				p.when = !Q_stricmp(v, "pistol") ? PW_PISTOL : !Q_stricmp(v, "broke") ? PW_BROKE : PW_ANY;
				v = key("often");
				p.often = !Q_stricmp(v, "never") ? 0 : !Q_stricmp(v, "rarely") ? 1 : !Q_stricmp(v, "often") ? 3 : 2;
				p.modes = key("modes");
				p.least = clamp(Q_atoi(key("min")), 0, 32);
				v = key("extras");
				p.extras = !Q_stricmp(v, "big") ? X_BIG : !Q_stricmp(v, "even") ? X_EVEN : !Q_stricmp(v, "free") ? X_FREE
					: (v[0] >= '1' && v[0] < '1' + MAX_GROUPS && !v[1]) ? X_GROUP + v[0] - '1' : X_AUTO;
				v = key("buy");
				p.buy = !Q_stricmp(v, "save") ? G_SAVE : !Q_stricmp(v, "force") ? G_CHEAP : G_ANY;
				p.hasHit = ReadVec(key("hit"), &p.hit);
				p.hits = key("hits")[0] ? clamp(Q_atoi(key("hits")), 1, 3) : 2;
				p.limit = clamp(Q_atoi(key("limit")), 0, 99);
				if (!ReadFloats(key("deadline"), &p.deadline, 1) || p.deadline < 0.0f)
					p.deadline = 0.0f;
				s_plans.push_back(p);
				plan = &s_plans.back();
			}
		}
		else if (what == "group")
		{
			group = nullptr;
			int n = w.size() > 1 ? Q_atoi(w[1].c_str()) : 0;
			if (!plan || n < 1 || n > 16 || (int)plan->groups.size() >= MAX_GROUPS)
				ok = false;
			else
			{
				plan->groups.push_back(Group());
				group = &plan->groups.back();
				group->count = n;
				group->name = name;
				group->kind = WORD_IN(key("for"), s_kindName);
				group->pri = key("pri")[0] ? clamp(Q_atoi(key("pri")), 1, 9) : 5;
				group->need = Q_atoi(key("need")) > 0;
				group->gun = WORD_IN(key("gun"), s_gunName);
				group->walk = !Q_stricmp(key("move"), "walk");
				group->knife = Q_atoi(key("knife")) > 0;
				group->job = WORD_IN(key("job"), s_jobName);
				group->stays = !Q_stricmp(key("rotate"), "never");
			}
		}
		else if (what == "stop" || what == "post")
		{
			float f[3];
			std::vector<Stop> *list = !group ? nullptr : what == "post" ? &group->post : &group->stops;
			ok = list && (int)list->size() < MAX_STOPS && w.size() >= 4;
			for (int j = 0; ok && j < 3; j++)
				ok = ReadFloats(w[j + 1].c_str(), &f[j], 1);
			if (ok)
			{
				Stop s;
				s.at = Vector(f[0], f[1], f[2]);
				const char *v = key("do");
				s.act = !Q_stricmp(v, "wait") ? PA_WAIT : !Q_stricmp(v, "hold") ? PA_HOLD : PA_GO;
				std::string list2 = key("throw");
				for (size_t a = 0, n = 0; a < list2.size() && n < 3;)
				{
					size_t e = list2.find(',', a);
					std::string one = list2.substr(a, e == std::string::npos ? std::string::npos : e - a);
					a = e == std::string::npos ? list2.size() : e + 1;
					int id = one[0] == '#' ? -Q_max(0, Q_atoi(one.c_str() + 1)) : NadeId(one.c_str());
					if (id)
						s.thr[n++] = id;
				}
				s.onContact = !Q_stricmp(key("on"), "contact");
				if (!ReadFloats(key("for"), &s.secs, 1) || s.secs < 0.0f || s.secs > 600.0f)
					s.secs = 0.0f;
				if (!ReadFloats(key("until"), &s.until, 1) || s.until < 0.0f || s.until > 600.0f)
					s.until = 0.0f;
				v = key("group");
				s.group = (v[0] >= '1' && v[0] < '1' + MAX_GROUPS && !v[1]) ? v[0] - '1' : -1;
				std::string ors = key("or");
				s.orBits = (InList(ors, "contact") ? OR_CONTACT : 0) | (InList(ors, "kill") ? OR_KILL : 0) | (InList(ors, "smoke") ? OR_SMOKE : 0);
				v = key("yaw");
				if (v[0] && ReadFloats(v, &s.yaw, 1) && Q_fabs(s.yaw) <= 720.0f)
					s.hasYaw = true;
				list->push_back(s);
			}
		}
		else if (what == "who")
		{
			ok = group != nullptr;
			if (ok)
				group->who = name;
		}
		else if (what == "if")
		{
			If c;
			c.name = name;
			c.kind = -1;
			const char *v = w.size() > 1 ? w[1].c_str() : "";
			for (int j = 0; j < IF_KINDS; j++)
			{
				size_t n = Q_strlen(s_ifName[j]);
				if (Q_strncmp(v, s_ifName[j], n) || (v[n] && v[n] != '='))
					continue;
				c.kind = j;
				c.n = v[n] == '=' ? clamp(float(Q_atof(v + n + 1)), 0.0f, 600.0f) : j == IF_QUIET ? 50.0f : j == IF_DIED ? 2.0f : 1.0f;
			}
			c.placed = ReadVec(key("at"), &c.at);
			// (a kind it doesn't know: a newer app's)
			if (plan && c.kind < 0)
				continue;
			ok = plan && !name.empty() && (int)plan->ifs.size() < MAX_IFS;
			if (ok)
				plan->ifs.push_back(c);
		}
		else if (what == "else")
		{
			ok = plan != nullptr;
			if (ok)
				plan->other = name;
		}
		else if (what == "finish")
		{
			if (!plan || name.empty() || (int)plan->finish.size() >= MAX_FINISH)
				ok = false;
			else
				plan->finish.push_back(name);
		}
		else if (what == "book")
		{
			int team = w.size() > 1 ? TeamWord(w[1].c_str()) : 0;
			const char *v = w.size() > 2 ? w[2].c_str() : "";
			Book &b = s_book[Slot(team)];
			int slot = -1;
			for (int j = 0; j < PB_SLOTS; j++)
				if (!Q_stricmp(v, s_slotName[j]))
					slot = j;
			if (!team)
				ok = false;
			else if (!Q_stricmp(v, "order") || !Q_stricmp(v, "mix"))
				b.order = !Q_stricmp(v, "order");
			else if (slot >= 0)
			{
				ok = (int)b.lines.size() < MAX_BOOK;
				if (ok)
					b.lines.push_back({ slot, name });
			}
		}
		else if (what == "throw")
		{
			Throw t;
			ok = ReadThrow(w, name, &t) && t.id < LIB_FIRST && (int)s_throws.size() < MAX_THROWS && !FindThrow(t.id);
			if (ok)
				s_throws.push_back(t);
		}
		// (anything else: a newer app's; left alone)
		if (!ok)
		{
			bad++;
			if (bad <= 10)
				CONSOLE_ECHO("Loner-Strike: maps/%s.lsp line %d isn't right; skipped.\n", s_map, lineNo);
		}
	}
	// a group with nowhere to go, a plan with no groups: out; the meetings counted; the sites
	for (Plan &p : s_plans)
	{
		p.groups.erase(std::remove_if(p.groups.begin(), p.groups.end(), [](const Group &g) { return g.stops.empty(); }), p.groups.end());
		int most = 0, size = 0;
		for (Group &g : p.groups)
		{
			size += g.count;
			int meet = 0;
			for (size_t k = 0; k + 1 < g.stops.size(); k++)
				if (k > 0 && g.stops[k].act == PA_WAIT && g.stops[k].secs <= 0.0f && g.stops[k].until <= 0.0f && g.stops[k].group < 0)
					g.stops[k].meet = meet++;
			g.site = ZoneAt(g.stops.back().at);
			if (g.site >= 0 && g.count > most)
			{
				most = g.count;
				p.site = g.site;
			}
		}
		// (a plan for a few isn't picked for one, unless it says so)
		if (p.least <= 0)
			p.least = Q_min(2, size);
		PlanRead(p);
	}
	s_plans.erase(std::remove_if(s_plans.begin(), s_plans.end(), [](const Plan &p) { return p.groups.empty(); }), s_plans.end());
	// (an else that comes back round to its own plan - A's else B, B's else A - is cut where the loop closes, at
	// the plan that's first in the file; the rest of the chain stays. STAB BR-3)
	int loops = 0;
	for (Plan &p : s_plans)
	{
		Plan *at = p.other.empty() ? nullptr : Find(p.team, p.other);
		for (size_t steps = 0; at && steps <= s_plans.size(); steps++)
		{
			if (at == &p)
			{
				if (++loops <= 10)
					CONSOLE_ECHO("Loner-Strike: maps/%s.lsp plan \"%s\": its else comes back round to it; that else is left out.\n", s_map, p.name.c_str());
				p.other.clear();
				break;
			}
			at = at->other.empty() ? nullptr : Find(at->team, at->other);
		}
	}
	CONSOLE_ECHO("Loner-Strike: tactics for %s: %d plans, %d saved throws%s.\n", s_map, (int)s_plans.size(), (int)s_throws.size(),
		bad ? UTIL_VarArgs(", %d lines skipped", bad) : "");
}

// Read again at every round's start (the app may have saved); parsed only when it changed
void P::Load()
{
	LoadLib();
	std::string text;
	bool there = ReadFile(&text);
	unsigned int h = 2166136261u;
	for (size_t i = 0; i < text.size(); i++)
		h = (h ^ (unsigned char)text[i]) * 16777619u;
	if (!there)
		h = 0;
	if (h == s_hash && s_navLoads == g_lsNavLoads)
		return;
	s_hash = h;
	s_navLoads = g_lsNavLoads;
	if (there)
	{
		Parse(text);
		// (where each side's plans come from: the person's own file, the fallback book, another plan file)
		auto from = [](int k) { return s_from[k] == "book" ? UTIL_VarArgs("book(%s)", s_fromBook.c_str()) : s_from[k].empty() ? "none" : s_from[k].c_str(); };
		std::string t = from(0);
		Note("file map=%s t=%s ct=%s", s_map, t.c_str(), from(1));
		CONSOLE_ECHO("Loner-Strike: tactics for %s: T plays %s, CT plays %s.\n", s_map, t.c_str(), from(1));
	}
	else
	{
		s_plans.clear();
		s_throws.clear();
		s_book[0] = Book();
		s_book[1] = Book();
	}
}

// The lineup library, maps/<map>.lineups.lsp: throw lines only, ids from 5000, read when it changed
void P::LoadLib()
{
	char rel[128];
	Q_snprintf(rel, sizeof(rel), "maps/%s.lineups.lsp", STRING(gpGlobals->mapname));
	int len = 0;
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	std::string text;
	if (data)
	{
		text.assign((const char *)data, (size_t)Q_max(0, Q_min(len, MAX_FILE)));
		FREE_FILE(data);
		size_t nul = text.find('\0');
		if (nul != std::string::npos)
			text.resize(nul);
	}
	unsigned int h = 2166136261u;
	for (size_t i = 0; i < text.size(); i++)
		h = (h ^ (unsigned char)text[i]) * 16777619u;
	if (!data)
		h = 0;
	if (h == s_libHash)
		return;
	s_libHash = h;
	s_lib.clear();
	int bad = 0, lineNo = 0;
	bool head = false;
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
		pos = nl == std::string::npos ? text.size() : nl + 1;
		lineNo++;
		std::string name;
		size_t at = line.find(" name=");
		if (at != std::string::npos)
		{
			name = CleanName(line.c_str() + at + 6);
			line.resize(at);
		}
		std::vector<std::string> w;
		size_t i = 0;
		while (i < line.size())
		{
			size_t st = line.find_first_not_of(" \t\r", i);
			if (st == std::string::npos)
				break;
			size_t e = line.find_first_of(" \t\r", st);
			w.push_back(line.substr(st, e == std::string::npos ? std::string::npos : e - st));
			i = e == std::string::npos ? line.size() : e;
		}
		if (w.empty() || w[0].compare(0, 2, "//") == 0)
			continue;
		if (!head)
		{
			if (w[0] != "lsp")
				break;
			head = true;
			continue;
		}
		if (w[0] != "throw")
			continue;
		Throw t;
		bool ok = ReadThrow(w, name, &t) && t.id >= LIB_FIRST && (int)s_lib.size() < MAX_LIB;
		for (const Throw &o : s_lib)
			ok = ok && o.id != t.id;
		if (ok)
			s_lib.push_back(t);
		else if (++bad <= 5)
			CONSOLE_ECHO("Loner-Strike: maps/%s.lineups.lsp line %d isn't right; skipped.\n", s_map, lineNo);
	}
	if (data)
		CONSOLE_ECHO("Loner-Strike: lineups for %s: %d%s.\n", s_map, (int)s_lib.size(), bad ? UTIL_VarArgs(", %d lines skipped", bad) : "");
}

// ---- the pick ------------------------------------------------------------------------------

// Why a side can't play a plan now (null: it can)
const char *P::WhyNot(int team)
{
	if (s_plans.empty())
		return "no plans on this map";
	if (!TheCSBots() || !CSGameRules() || TheNavAreaList.empty())
		return "no bot navigation";
	int kind = ModeKind(team);
	if (kind == MK_NONE)
		return "a mode that plays its own way";
	// (the mode's plugin moves them: both sides, the brain's fighting habits off or on)
	if (kind == MK_LAYER)
		return nullptr;
	if (!LsFight())
		return "bot_ls_fight is 0";
	// (a mode's posts: the side that holds them)
	if (kind == MK_POSTS)
		return team == CT ? nullptr : "only the CTs hold posts in this mode";
	if (LsSolo())
		return "a deathmatch";
	int sc = TheCSBots()->GetScenario();
	if (sc != CCSBotManager::SCENARIO_DEFUSE_BOMB && sc != CCSBotManager::SCENARIO_RESCUE_HOSTAGES)
		return "no bomb or hostages to play for";
	if (team == CT ? CSGameRules()->m_bCTCantBuy : CSGameRules()->m_bTCantBuy)
		return "no buying on this map";
	if (LsZpOn() || LsZeOn() || LsDrOn() || LsSjOn() || LsLastStand() || LsRaceOn() || LsModeActs())
		return "a scripted mode";
	return nullptr;
}

bool P::Usable(int team)
{
	return !WhyNot(team);
}

// everyone on the side who's alive, people too
int P::Heads(int team)
{
	int n = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
		if (OnTeam(UTIL_PlayerByIndex(i), team))
			n++;
	return n;
}

// the bomb site nearest a spot
static int NearSite(const Vector &at, float within)
{
	if (!TheCSBots() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB)
		return -1;
	int best = -1;
	float bestD = within;
	for (int z = 0; z < TheCSBots()->GetZoneCount(); z++)
	{
		float d = float((TheCSBots()->GetZone(z)->m_center - at).Length2D());
		if (d < bestD)
		{
			bestD = d;
			best = z;
		}
	}
	return best;
}

// Enough of them, the right mode, not used up this half
static bool Allowed(const P::Plan &p)
{
	if (P::Heads(p.team) < p.least)
		return false;
	// (a mode of its own: only plans made for it)
	if (p.modes.empty() && ModeKind() != MK_NORMAL)
		return false;
	if (!p.modes.empty() && !InList(p.modes, cv_ls_plan_mode.string ? cv_ls_plan_mode.string : ""))
		return false;
	// (what the other side's been doing: where the last three rounds were fought)
	if (p.hasHit)
	{
		int site = NearSite(p.hit, 1e9f), n = 0;
		for (int k = 0; k < 3; k++)
			n += s_fought[k] >= 0 && s_fought[k] == site;
		if (site < 0 || n < p.hits)
			return false;
	}
	if (p.limit > 0)
		for (const P::Result &r : s_results)
			if (r.team == p.team && r.name == p.name && r.uses >= p.limit)
				return false;
	return true;
}

// ---- the caller ----------------------------------------------------------------------------
//
// A side's caller reads the other side as a real one does: where they were found or fought at each site, how they
// hit or retake, how fast their rounds go - kept for the half (a new half, a new map: it starts over). How well he
// reads it, and how much he acts on it, is his game sense: skill, calling experience (Career's, ls_bot caller) and
// teamwork. A sharp caller weighs what just happened, counters a stack, fakes toward where he's been read and hits
// the other site, changes the pace after fast rounds, and as a CT adds to a site lost twice; a raw one misreads,
// repeats himself, tilts into forces and gets read. His personality is his style: an aggressive one leans to fast
// hits and forces, a careful one to defaults and late executes, a creative one to fakes and switch-ups. All of it
// tendencies on the book's own weights, never a script: the book's plans are still all it calls.

static const int SITES = 4;
struct LsOpp
{
	int rounds = 0;
	float found[SITES] = {};	// how many of them this side found at each site before the plant (a stack, or where they hit)
	float hit[SITES] = {};		// (CTs) how often the Ts' round went to each site
	float edge[SITES] = {};		// fights at each site: its kills less its deaths there (a weak spot of theirs)
	int lostRow[SITES] = {};	// (CTs) rounds lost in a row at each site
	float theirPace = 0.0f;		// how fast the Ts' rounds have been, -1 slow .. 1 fast (the Ts: their own)
	int mine[3] = { -1, -1, -1 };	// (Ts) the sites of their last rounds, newest first, and whether they won them
	bool mineWon[3] = {};
	std::string lastPlan;		// the plan the side began its last round with, and whether it lost
	bool lastLost = false;
};
static LsOpp s_opp[2];

struct LsCaller
{
	CCSBot *bot = nullptr;
	std::string name;
	float q = 0.5f, xp = 50.0f;					// how well he reads the game 0-1; his calling experience 0-100
	float aggr = 0.5f, care = 0.5f, creative = 0.3f;	// his style, as tendencies 0-1
	bool tilty = false;
	const char *style = "balanced";
};

// What the caller makes of the other side this round: his read of LsOpp, off by more the rawer he is
struct LsRead
{
	float found[SITES] = {}, hit[SITES] = {}, edge[SITES] = {};
	float pace = 0.0f;
	int rounds = 0, zones = 0;
};
static LsCaller s_caller[2];
static LsRead s_read[2];
static int s_callRound[2] = { -1, -1 };
static bool s_calling = false;		// (Weight's: the pick is the caller's)

static bool CallerRead()
{
	return cv_bot_ls_caller_read.value > 0.0f;
}

// ("<t> <ct> [t style] [ct style]": a sim's override, -1 his own)
static void CallerTest(int slot, float *q, std::string *style)
{
	const char *c = cv_bot_ls_caller_test.string;
	if (!c || !*c)
		return;
	char buf[96];
	Q_strlcpy(buf, c);
	char *tok[4] = {};
	int n = 0;
	for (char *t = strtok(buf, " "); t && n < 4; t = strtok(nullptr, " "))
		tok[n++] = t;
	if (n > slot)
	{
		float v = Q_atof(tok[slot]);
		if (v >= 0.0f && v <= 1.0f)
			*q = v;
	}
	if (n > slot + 2)
		*style = tok[slot + 2];
}

static LsCaller CallerOf(int team)
{
	LsCaller c;
	CCSBot *bots[MAX_CLIENTS];
	int n = P::Members(team, bots, MAX_CLIENTS);
	float best = -1.0f;
	for (int i = 0; i < n; i++)
	{
		if (!bots[i]->IsAlive())
			continue;
		float sc = 0.5f * bots[i]->LsSkill() + bots[i]->LsTeamwork() + (NamedCaller(bots[i]) ? 100.0f : 0.0f);
		if (sc > best)
		{
			best = sc;
			c.bot = bots[i];
		}
	}
	if (!c.bot)
		return c;
	CCSBot *b = c.bot;
	c.name = CleanName(STRING(b->pev->netname));
	float skill = b->LsSkill(), team_ = b->LsTeamwork();
	// (not told - outside Career: as much as a player of his level has usually called)
	c.xp = b->LsCallerXp() >= 0.0f ? b->LsCallerXp() : 20.0f + 60.0f * skill;
	c.q = clamp(0.5f * skill + 0.35f * c.xp / 100.0f + 0.15f * team_, 0.0f, 1.0f);
	int style = b->LsStyle();
	bool rusher = style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER;
	bool careful = style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER;
	bool odd = style == LS_STYLE_LURKER || style == LS_STYLE_NINJA || style == LS_STYLE_ROAMER || style == LS_STYLE_NADER || style == LS_STYLE_WEIRDGUN;
	c.aggr = clamp(b->LsAggro() + (rusher ? 0.2f : careful ? -0.2f : 0.0f), 0.0f, 1.0f);
	c.care = clamp(1.0f - c.aggr + (careful ? 0.15f : 0.0f), 0.0f, 1.0f);
	c.creative = clamp(0.25f + (odd ? 0.4f : 0.0f) + (b->LsHumor() >= 2 ? 0.15f : 0.0f) + 0.2f * (b->LsTrait(141) - 0.5f), 0.0f, 1.0f);
	c.tilty = b->LsTemper() >= 2;
	std::string forced;
	CallerTest(P::Slot(team), &c.q, &forced);
	if (forced == "aggressive")
		c.aggr = 0.9f, c.care = 0.1f, c.creative = 0.25f;
	else if (forced == "careful")
		c.aggr = 0.15f, c.care = 0.9f, c.creative = 0.25f;
	else if (forced == "creative")
		c.aggr = 0.5f, c.care = 0.5f, c.creative = 0.9f;
	else if (forced == "balanced")
		c.aggr = 0.5f, c.care = 0.5f, c.creative = 0.3f;
	float dA = c.aggr - 0.5f, dC = c.care - 0.5f, dK = c.creative - 0.5f;
	c.style = dK >= 0.1f && dK >= dA && dK >= dC ? "creative" : dA >= 0.12f && dA >= dC ? "aggressive" : dC >= 0.12f ? "careful" : "balanced";
	return c;
}

// The caller's read, made once a round: what he makes of each number is off by up to (1 - his read) of it
static void MakeRead(int team)
{
	int k = P::Slot(team);
	const LsOpp &o = s_opp[k];
	LsRead &r = s_read[k];
	const LsCaller &c = s_caller[k];
	r = LsRead();
	r.rounds = o.rounds;
	r.zones = TheCSBots() ? Q_min(TheCSBots()->GetZoneCount(), SITES) : 0;
	float off = 1.0f - c.q;
	for (int z = 0; z < SITES; z++)
	{
		r.found[z] = Q_max(0.0f, o.found[z] + RANDOM_FLOAT(-1.1f, 1.1f) * off);
		r.hit[z] = clamp(o.hit[z] + RANDOM_FLOAT(-0.45f, 0.45f) * off, 0.0f, 1.0f);
		r.edge[z] = o.edge[z] + RANDOM_FLOAT(-1.0f, 1.0f) * off;
	}
	r.pace = clamp(o.theirPace + RANDOM_FLOAT(-0.6f, 0.6f) * off, -1.0f, 1.0f);
}

// (the other site a plan doesn't go to with the most on it, by the read; -1 none)
static int ReadOther(const LsRead &r, int site, const float *v)
{
	int best = -1;
	for (int z = 0; z < r.zones; z++)
		if (z != site && (best < 0 || v[z] > v[best]))
			best = z;
	return best;
}

// A site's letter as people call it (ls_sites: "<letter> <x> <y> ..."; the zone's own number as a letter without it)
static char SiteLetter(int z)
{
	if (!TheCSBots() || z < 0 || z >= TheCSBots()->GetZoneCount())
		return '?';
	const Vector c = TheCSBots()->GetZone(z)->m_center;
	static cvar_t *sites = nullptr;
	if (!sites)
		sites = CVAR_GET_POINTER("ls_sites");
	char best = char('a' + z);
	float bestD = 1e9f;
	if (sites && sites->string)
	{
		char buf[128];
		Q_strlcpy(buf, sites->string);
		char *letter = strtok(buf, " ");
		while (letter)
		{
			char *x = strtok(nullptr, " "), *y = x ? strtok(nullptr, " ") : nullptr;
			if (!y)
				break;
			float d = Q_fabs(Q_atof(x) - c.x) + Q_fabs(Q_atof(y) - c.y);
			if (d < bestD)
			{
				bestD = d;
				best = letter[0];
			}
			letter = strtok(nullptr, " ");
		}
	}
	return best;
}

// How much the caller's game sense and style make of a plan, on top of its book weight (why: the reasons, each with
// the factor it came to, for the log)
static float CallFactor(int team, const P::Plan &p, int kind, std::string *why)
{
	int k = P::Slot(team);
	const LsCaller &c = s_caller[k];
	const LsRead &r = s_read[k];
	const LsOpp &o = s_opp[k];
	const P::Memory &m = s_mem[k];
	float q = c.q, f = 1.0f;
	auto add = [&](const char *reason, int site, float x) {
		x = Q_max(0.05f, x);
		f *= x;
		if (why && (x > 1.08f || x < 0.92f))
		{
			char one[64];
			char at[3] = { ':', SiteLetter(site), 0 };
			Q_snprintf(one, sizeof(one), "%s%s%s*%.2f", why->empty() ? "" : ",", reason, site >= 0 ? at : "", x);
			*why += one;
		}
	};
	// what it did last time it ran, read as well as he reads (a sharp one keeps a winner, drops a loser; a raw one
	// shrugs either off and goes back to what he knows)
	for (const P::Result &res : s_results)
	{
		if (res.team != team || res.name != p.name || !res.uses)
			continue;
		// (its record on this map: a sharp one goes back to what's been winning and away from what hasn't - a raw one
		// hardly looks)
		if (res.won + res.lost >= 2)
			add("record", -1, powf(2.0f * float(res.won + 1) / float(res.won + res.lost + 2), 1.6f * q));
		if (res.wonLast)
			add("kept-winner", -1, 1.0f + 0.3f * q);
		else if (res.lostRow >= 2)
			add("dropped-loser", -1, 1.0f - 0.45f * q);
	}
	if (!o.lastPlan.empty() && o.lastPlan == p.name)
		add("habit", -1, 1.0f + 1.0f * (1.0f - q) - (o.lastLost ? 0.3f * q : 0.0f));
	// his style: the pace he likes, fakes and switch-ups
	float a = c.aggr - c.care;
	if (Q_fabs(p.pace) > 0.15f)
		add(p.pace * a > 0.0f ? "style-pace" : "off-style-pace", -1, 1.0f + 0.45f * a * p.pace);
	if (p.fake >= 0)
		add("creative-fake", -1, 1.0f + 0.7f * Q_max(0.0f, c.creative - 0.3f));
	bool ran = false;
	for (const P::Result &res : s_results)
		ran |= res.team == team && res.name == p.name && res.uses > 0;
	if (!ran && r.rounds >= 3)
		add("switch-up", -1, 1.0f + 0.35f * c.creative);
	// a broke round: force or save, by temper - and a raw or tilty one two rounds down forces and rushes
	if (kind == PW_BROKE && p.buy == G_CHEAP)
		add("force", -1, 1.0f + 0.6f * Q_max(0.0f, a));
	if (kind == PW_BROKE && p.buy == G_SAVE)
		add("save", -1, 1.0f + 0.5f * Q_max(0.0f, -a));
	if (m.losses >= 2 && (c.tilty || q < 0.4f))
	{
		float t = 1.0f - q;
		if (p.buy == G_CHEAP)
			add("tilt-force", -1, 1.0f + 1.2f * t);
		else if (p.buy == G_SAVE)
			add("tilt-nosave", -1, 1.0f - 0.5f * t);
		if (p.pace > 0.2f)
			add("tilt-fast", -1, 1.0f + 0.6f * t);
	}
	// the read: nothing to go on for the first two rounds of a half
	if (r.rounds < 2 || r.zones < 2 || p.at < 0 || p.at >= r.zones)
		return clamp(f, 0.25f, 3.0f);
	if (team == TERRORIST)
	{
		// (a stack: more of them found at one site than at the other - hit the other, or fake toward it first)
		int other = ReadOther(r, p.at, r.found);
		float d = r.found[p.at] - r.found[other];
		if (d >= 0.9f)
			add("avoid-stack", p.at, 1.0f - 0.55f * q);
		else if (d <= -0.9f)
		{
			add("counter-stack", other, 1.0f + 1.2f * q);
			if (p.fake == other)
				add("fake-into-read", other, 1.0f + q * (0.6f + 0.8f * c.creative));
		}
		// (read: the last two rounds at one site, both lost - they're waiting there now)
		if (o.mine[0] >= 0 && o.mine[0] == o.mine[1] && !o.mineWon[0] && !o.mineWon[1])
		{
			int z = o.mine[0];
			if (p.at == z)
				add("were-read", z, 1.0f - 0.4f * q);
			else if (p.fake == z)
				add("fake-where-read", z, 1.0f + 0.6f * q * (0.5f + c.creative));
			else
				add("away-from-read", z, 1.0f + 0.3f * q);
		}
		// (a site where they've been losing their fights)
		if (r.edge[p.at] > 1.0f)
			add("weak-side", p.at, 1.0f + 0.3f * q * Q_min(2.0f, r.edge[p.at]) / 2.0f);
		// (the pace: slow after fast rounds, fast after slow; a raw one keeps going the same way)
		if (r.pace > 0.35f && p.pace < -0.2f)
			add("slow-after-fast", -1, 1.0f + 0.8f * q);
		else if (r.pace < -0.35f && p.pace > 0.2f)
			add("fast-after-slow", -1, 1.0f + 0.8f * q);
		else if (Q_fabs(r.pace) > 0.35f && p.pace * r.pace > 0.04f)
			add("same-pace", -1, 1.0f + 0.4f * (1.0f - q));
	}
	else
	{
		int other = ReadOther(r, p.at, r.hit);
		int more = p.heads[p.at] - p.heads[other];
		// (a site lost twice in a row: more on it - a raw one only after the third)
		for (int z = 0; z < r.zones; z++)
		{
			if (o.lostRow[z] < (q >= 0.5f ? 2 : 3))
				continue;
			int zo = ReadOther(r, z, r.hit);
			if (p.heads[z] > p.heads[zo])
				add("stack-lost-site", z, 1.0f + 1.3f * q);
			else if (p.heads[z] <= 1)
				add("thin-on-lost-site", z, 1.0f - 0.5f * q);
		}
		// (where they've been hitting)
		float dh = r.hit[p.at] - r.hit[other];
		if (dh > 0.3f && more > 0)
			add("read-hits", p.at, 1.0f + 0.8f * q * dh);
		// (their pace: against rushes a setup that sits back, against slow rounds one that takes space early)
		if (r.pace > 0.35f && p.pace < -0.2f)
			add("vs-rush", -1, 1.0f + 0.5f * q);
		else if (r.pace < -0.35f && p.pace > 0.2f)
			add("push-vs-slow", -1, 1.0f + 0.6f * q);
		if (c.creative > 0.5f && (p.heads[p.at] >= 4))
			add("creative-stack", p.at, 1.0f + 0.4f * c.creative);
	}
	// (a tendency, never a script: however strong the read, every play in the slot keeps a chance)
	return clamp(f, 0.25f, 3.0f);
}

// What was a poor call, by what was really known (for the record and the tests, never for the pick): a plan that
// lost its last two run again; Ts into the site the other side has been stacking; CTs not adding to a site lost twice
static std::string BadCall(int team, const P::Plan &p)
{
	int k = P::Slot(team);
	const LsOpp &o = s_opp[k];
	std::string bad;
	for (const P::Result &res : s_results)
		if (res.team == team && res.name == p.name && res.lostRow >= 2)
			bad += "repeat-loser";
	int zones = TheCSBots() ? Q_min(TheCSBots()->GetZoneCount(), SITES) : 0;
	if (o.rounds >= 2 && zones >= 2 && p.at >= 0 && p.at < zones)
	{
		if (team == TERRORIST)
		{
			for (int z = 0; z < zones; z++)
				if (z != p.at && o.found[p.at] - o.found[z] >= 1.0f)
				{
					bad += bad.empty() ? "into-stack" : "+into-stack";
					break;
				}
		}
		else
			for (int z = 0; z < zones; z++)
				if (o.lostRow[z] >= 2)
				{
					int more = 0;
					for (int y = 0; y < zones; y++)
						if (y != z)
							more = Q_max(more, p.heads[y]);
					if (p.heads[z] <= more)
						bad += bad.empty() ? "no-adjust" : "+no-adjust";
				}
	}
	return bad;
}

// The round's caller and his read (once a round a side)
static void CallerReady(int team)
{
	int k = P::Slot(team);
	if (s_callRound[k] == LsRoundSerial() && s_caller[k].bot)
		return;
	s_callRound[k] = LsRoundSerial();
	s_caller[k] = CallerOf(team);
	MakeRead(team);
}

// The pick from here is the caller's (bot_ls_caller_read; a side with no bot to call it: as before)
static void CallerOn(int team)
{
	s_calling = false;
	if (!CallerRead())
		return;
	CallerReady(team);
	s_calling = s_caller[P::Slot(team)].bot != nullptr;
}

// A round's end: what each side found out goes into its read of the other
static void OppRound(int winner)
{
	if (!winner || !TheCSBots())
		return;
	int zones = Q_min(TheCSBots()->GetZoneCount(), SITES);
	const P::Side &t = s_side[0], &ct = s_side[1];
	auto pop = [](unsigned int v) { int n = 0; for (; v; v &= v - 1) n++; return n; };
	// (where the Ts' round went: the plant, else where the CTs saw the most of them, else the first death's site)
	int hit = s_planted;
	if (hit < 0)
	{
		int most = 0;
		for (int z = 0; z < zones; z++)
			if (pop(ct.seen[z]) > most)
			{
				most = pop(ct.seen[z]);
				hit = z;
			}
	}
	if (hit < 0)
		hit = s_fought[0];
	// (how fast the Ts' round was: the plant's time, else their first contact)
	float pace = 0.0f;
	if (s_planted >= 0 && s_plantedAt > 0.0f)
		pace = clamp((55.0f - s_plantedAt) / 15.0f, -1.0f, 1.0f);
	else if (t.firstContact >= 0.0f)
		pace = clamp((33.5f - t.firstContact) / 11.5f, -1.0f, 1.0f);
	for (int k = 0; k < 2; k++)
	{
		LsOpp &o = s_opp[k];
		const P::Side &s = s_side[k];
		o.rounds++;
		for (int z = 0; z < zones; z++)
		{
			// (the Ts only learn about a site they went to or saw them at: one they never went near tells them
			// nothing, it isn't empty; the CTs see the Ts' every round - none at a site is news too)
			if (k == 1 || z == hit || pop(s.seen[z]) > 0)
				o.found[z] = 0.55f * o.found[z] + 0.45f * float(pop(s.seen[z]));
			o.edge[z] = 0.6f * o.edge[z] + 0.4f * float(s.siteKills[z] - s.siteDeaths[z]);
			if (k == 1)
				o.hit[z] = 0.6f * o.hit[z] + 0.4f * (z == hit ? 1.0f : 0.0f);
		}
		o.theirPace = 0.5f * o.theirPace + 0.5f * pace;
		bool won = winner == P::TeamOf(k);
		// (a loss at a site adds to its run and ends the other's; a win there ends its run)
		if (k == 1 && hit >= 0 && hit < zones)
		{
			if (!won)
				for (int z = 0; z < zones; z++)
					o.lostRow[z] = z == hit ? o.lostRow[z] + 1 : 0;
			else
				o.lostRow[hit] = 0;
		}
		if (k == 0)
		{
			o.mine[2] = o.mine[1], o.mineWon[2] = o.mineWon[1];
			o.mine[1] = o.mine[0], o.mineWon[1] = o.mineWon[0];
			o.mine[0] = hit, o.mineWon[0] = won;
		}
		o.lastPlan = s.first;
		o.lastLost = !won;
	}
}

// A new half or map: the read starts over
static void OppReset(int slot)
{
	s_opp[slot] = LsOpp();
	// (the Ts expect the usual two a site till they've seen otherwise)
	if (slot == 0)
		for (int z = 0; z < SITES; z++)
			s_opp[slot].found[z] = 2.0f;
}

// ---- chemistry -------------------------------------------------------------------------------

// How well a bot knows tonight's mates, as an edge: -0.12 (a new face) .. 0.18 (a core that's played for years),
// 0 when nobody said (outside Career) or it's off
static float ChemE(CBasePlayer *p)
{
	if (!p || !p->IsBot() || cv_bot_ls_chem.value <= 0.0f)
		return 0.0f;
	float c = static_cast<CCSBot *>(p)->LsChemRaw();
	const char *t = cv_bot_ls_chem_test.string;
	if (t && *t && (p->m_iTeam == CT || p->m_iTeam == TERRORIST))
	{
		// ("<t> <ct> [name=value ...]": a side's, then a bot's by a part of its name)
		char buf[160];
		Q_strlcpy(buf, t);
		int side = 0;
		std::string me = Plain(STRING(p->pev->netname));
		for (char *tok = strtok(buf, " "); tok; tok = strtok(nullptr, " "))
		{
			char *eq = strchr(tok, '=');
			if (!eq)
			{
				float v = Q_atof(tok);
				if (side++ == P::Slot(p->m_iTeam) && v >= 0.0f)
					c = Q_min(100.0f, v);
				continue;
			}
			*eq = '\0';
			std::string who = Plain(tok);
			if (!who.empty() && me.find(who) != std::string::npos && Q_atof(eq + 1) >= 0.0f)
				c = Q_min(100.0f, (float)Q_atof(eq + 1));
		}
	}
	if (!(c >= 0.0f))
		return 0.0f;
	// (a little: full chemistry against none is worth a few points of rounds, about what a few points of skill are -
	// a much better recruit is still worth bringing in. At 1.0 it was 8-11 points on dust2 and inferno: too much)
	return (c / 100.0f - 0.4f) * 0.3f;
}

// between two: the two's together
static float PairChem(CBasePlayer *a, CBasePlayer *b)
{
	return 0.5f * (ChemE(a) + ChemE(b));
}


bool P::Fits(const Plan &p, int kind)
{
	return p.often > 0 && (p.when == PW_ANY || p.when == kind) && Allowed(p);
}

float P::Weight(const Plan &p, int kind)
{
	if (!Fits(p, kind))
		return 0.0f;
	float w = float(p.often) * (p.when == PW_ANY ? 1.0f : 2.0f) * (p.hasHit ? 3.0f : 1.0f);
	// (the caller's pick: his read of the last rounds instead of the same for everyone, and the sharper he is the
	// fewer long shots he takes)
	if (s_calling)
		return powf(w * CallFactor(p.team, p, kind, nullptr), 0.7f + 0.8f * s_caller[Slot(p.team)].q);
	for (const Result &r : s_results)
	{
		if (r.team != p.team || r.name != p.name)
			continue;
		w *= r.wonLast ? 1.4f : r.lostRow >= 2 ? 0.35f : 0.8f;
	}
	return w;
}

P::Plan *P::PickWeighted(int team, int kind)
{
	float total = 0.0f;
	for (const Plan &p : s_plans)
		if (p.team == team)
			total += Weight(p, kind);
	if (total <= 0.0f)
		return nullptr;
	float roll = RANDOM_FLOAT(0.0f, total);
	Plan *last = nullptr;
	for (Plan &p : s_plans)
	{
		float w = p.team == team ? Weight(p, kind) : 0.0f;
		if (w <= 0.0f)
			continue;
		last = &p;
		if (roll < w)
			break;
		roll -= w;
	}
	return last;
}

// the half's or the match's last round, or either side one win from it
bool P::LastRound()
{
	// (a match run by gm_scrim keeps mp_maxrounds at 0 and says so itself: its half's last round or a match point)
	static cvar_t *scrimLast = nullptr;
	if (!scrimLast)
		scrimLast = CVAR_GET_POINTER("gm_scrim_last");
	if (scrimLast && scrimLast->value > 0.0f)
		return true;
	CHalfLifeMultiplay *g = CSGameRules();
	if (g->m_iMaxRounds > 0 && g->m_iMaxRounds - g->m_iTotalRoundsPlayed == 1)
		return true;
	return g->m_iMaxRoundsWon > 1 && (g->m_iNumTerroristWins == g->m_iMaxRoundsWon - 1 || g->m_iNumCTWins == g->m_iMaxRoundsWon - 1);
}

// The side's playbook for this round (true: it says; a null plan is "play normally")
bool P::PickBook(int team, int kind, Plan **out, std::string *why)
{
	Memory &m = s_mem[Slot(team)];
	const Book &b = s_book[Slot(team)];
	// (a line fits when its plan is allowed and made for this kind of round: an eco plan isn't a full buy's, a gun plan
	// isn't a broke round's; on a broke round the slot's broke plans come first)
	auto fits = [&](const BookLine &l, bool brokeOnly) {
		if (l.name.empty())
			return !brokeOnly;
		Plan *p = Find(team, l.name);
		if (!p || !Allowed(*p) || !(p->when == PW_ANY || p->when == kind))
			return false;
		return !brokeOnly || p->when == PW_BROKE;
	};
	auto has = [&](int slot) {
		for (const BookLine &l : b.lines)
			if (l.slot == slot && fits(l, false))
				return true;
		return false;
	};
	int slot = PB_GUN;
	if (kind == PW_PISTOL)
		slot = PB_PISTOL;
	else if (LastRound() && has(PB_LAST))
		slot = PB_LAST;
	else if (LsRoundSerial() == m.pistolRound + 1 && has(m.won ? PB_WON : PB_LOST))
		slot = m.won ? PB_WON : PB_LOST;
	else if (m.losses >= 2 && has(PB_SLUMP))
		slot = PB_SLUMP;
	if (!has(slot))
		return false;
	// (a broke round takes only the slot's broke plans when one of them is a normal or often one; broke plans the
	// book only has at "rarely" - a CT save, say - go into the draw with the rest at their weight instead)
	bool brokeOnly = false;
	if (kind == PW_BROKE)
		for (const BookLine &l : b.lines)
			if (l.slot == slot && fits(l, true))
			{
				Plan *p = Find(team, l.name);
				if (p && p->often >= 2)
					brokeOnly = true;
			}
	std::vector<const BookLine *> lines;
	for (const BookLine &l : b.lines)
		if (l.slot == slot && fits(l, brokeOnly))
			lines.push_back(&l);
	const BookLine *pick = nullptr;
	if (slot == PB_GUN && b.order)
		pick = lines[(size_t)(m.orderAt++) % lines.size()];
	else
	{
		float total = 0.0f;
		auto weight = [&](const BookLine *l) {
			Plan *p = l->name.empty() ? nullptr : Find(team, l->name);
			float w = p ? (float)Q_max(1, p->often) : 2.0f;
			// (the caller's pick: LsCallers)
			if (s_calling)
				w = powf(w * (p ? CallFactor(team, *p, kind, nullptr) : 1.0f), 0.7f + 0.8f * s_caller[Slot(team)].q);
			return w;
		};
		for (const BookLine *l : lines)
			total += weight(l);
		float roll = RANDOM_FLOAT(0.0f, total);
		for (const BookLine *l : lines)
		{
			pick = l;
			roll -= weight(l);
			if (roll < 0.0f)
				break;
		}
	}
	*out = pick->name.empty() ? nullptr : Find(team, pick->name);
	*why = std::string("book-") + s_slotName[slot];
	return true;
}

void P::Pick(int team)
{
	Memory &m = s_mem[Slot(team)];
	if (!Usable(team))
		return;
	int kind = LsRoundMoney(team);		// 0 any, 1 pistol, 2 broke
	// (a pistol round is a half's first: the playbook starts over)
	if (kind == PW_PISTOL)
	{
		m.pistolRound = LsRoundSerial();
		m.losses = 0;
		m.orderAt = 0;
		OppReset(Slot(team));
		s_fought[0] = s_fought[1] = s_fought[2] = -1;
		for (Result &r : s_results)
			if (r.team == team)
				r.uses = 0;
	}
	CCSBot *bots[MAX_CLIENTS];
	if (!Members(team, bots, MAX_CLIENTS))
		return;
	Plan *plan = nullptr;
	std::string why;
	// (the round restarted before it ended: the same plan again)
	if (!s_keepPlan[Slot(team)].empty() && (plan = Find(team, s_keepPlan[Slot(team)])) != nullptr)
		why = "kept (the round restarted)";
	else if (m.force)
	{
		if (m.forceLeft > 0)
			m.forceLeft--;
		int force = m.force;
		if (m.forceLeft == 0)
			m.force = 0;
		if (force == 1)
		{
			plan = Find(team, m.forceName);
			why = "forced";
		}
		else if (force == 3)
		{
			CallerOn(team);
			if (!PickBook(team, kind, &plan, &why))
			{
				plan = PickWeighted(team, kind);
				why = "weighted";
			}
		}
	}
	else if (!m.call.empty())
	{
		plan = Find(team, m.call);
		why = "called";
		m.call.clear();
		s_side[Slot(team)].odds = m.callOdds;
	}
	else if (cv_bot_ls_plans.value > 0.0f)
	{
		bool always = cv_bot_ls_plans.value >= 2.0f;
		bool strict = LsMatch() && !s_book[Slot(team)].lines.empty();
		if (always || strict || RANDOM_FLOAT(0.0f, 1.0f) < 0.6f)
		{
			CallerOn(team);
			// (a match keeps to its playbook; on a pub it's a habit, not a rule)
			if (!((strict || RANDOM_FLOAT(0.0f, 1.0f) < 0.7f) && PickBook(team, kind, &plan, &why)))
			{
				plan = PickWeighted(team, kind);
				why = "weighted";
			}
		}
	}
	// (the caller's reasons for it, for the log and the record)
	Side &cs = s_side[Slot(team)];
	if (s_calling)
	{
		const LsCaller &c = s_caller[Slot(team)];
		cs.caller = c.name;
		cs.callQ = c.q;
		cs.callStyle = c.style;
		cs.callWhy.clear();
		cs.callBad.clear();
		if (plan)
		{
			CallFactor(team, *plan, kind, &cs.callWhy);
			cs.callBad = BadCall(team, *plan);
		}
	}
	s_calling = false;
	if (plan)
	{
		Start(team, *plan, why.c_str(), false);
		Reserve(team);
	}
	else
		Note("none team=%s kind=%d%s", TeamName(team), kind, why.compare(0, 4, "book") == 0 ? " (the playbook says so)" : "");
}

void P::Start(int team, const Plan &p, const char *why, bool keepRecord)
{
	Side &s = s_side[Slot(team)];
	if (!keepRecord)
		s.first = p.name;
	s.plan = p;
	s.plan.deadline = LsDoctrineDeadline(team, p.when != PW_ANY || p.buy != 0, p.deadline);	// (era timing: cs_bot_ls_doctrine.cpp)
	// (a plan started after its deadline - a switch or a finish late in the round - has none: it would be gone by
	// at its first step and hand straight on again. STAB BR-3)
	if (s.plan.deadline > 0.0f && RoundTime() > s.plan.deadline)
		s.plan.deadline = 0.0f;
	std::string used = Plain(p.name.c_str());
	if (std::find(s.used.begin(), s.used.end(), used) == s.used.end())
		s.used.push_back(used);
	s.on = true;
	s.assigned = false;
	// (a stop the nav has no way to from the side's spawn - a post inside a shut cell block, a typo: noted once,
	// passed over by the bots)
	const Vector *home = LsEnemySpawn(team == CT ? TERRORIST : CT);
	CNavArea *homeArea = home ? TheNavAreaGrid.GetNearestNavArea(home) : nullptr;
	// (one on a ledge or a box top the mesh has no way onto - a person drawing a stop puts it where he'd stand -
	// is held from the nearest spot there is a way to, 250 off at most, at about its height)
	for (int g = 0; homeArea && g < (int)s.plan.groups.size(); g++)
		for (int k = 1; k < (int)s.plan.groups[g].stops.size(); k++)
		{
			Vector at = s.plan.groups[g].stops[k].at;
			if (NoWay(at))
				continue;
			if (const StopWay *w = StopWayFind(at, homeArea))
			{
				if (w->kind == SWAY_MOVED)
					s.plan.groups[g].stops[k].at = w->to;
				else if (w->kind == SWAY_NONE)
					NoWayAdd(w->area);
				continue;
			}
			CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&at);
			Vector on = OnNav(at);
			ShortestPathCost cost;
			bool far = (on - at).IsLengthGreaterThan(300.0f);
			if (!far && area && (area == homeArea || NavAreaBuildPath(homeArea, area, &on, cost)))
			{
				StopWayAdd(at, homeArea, SWAY_OK, at, area);
				continue;
			}
			CNavArea *best = nullptr;
			Vector bestAt;
			float bestD = 250.0f;
			int tries = 0;
			std::vector<std::pair<float, CNavArea *>> near;
			for (auto a : TheNavAreaList)
			{
				if (a == area)
					continue;
				Vector c;
				a->GetClosestPointOnArea(&at, &c);
				float d = float((c - at).Length2D()) + 1.5f * Q_fabs(c.z - at.z);
				if (d < bestD)
					near.push_back({ d, a });
			}
			std::sort(near.begin(), near.end(), [](const std::pair<float, CNavArea *> &x, const std::pair<float, CNavArea *> &y) { return x.first < y.first; });
			for (auto &n : near)
			{
				if (++tries > 12)
					break;
				Vector c;
				n.second->GetClosestPointOnArea(&at, &c);
				if (n.second == homeArea || NavAreaBuildPath(homeArea, n.second, &c, cost))
				{
					best = n.second;
					bestAt = c;
					break;
				}
			}
			if (best)
			{
				StopWayAdd(at, homeArea, SWAY_MOVED, bestAt, best);
				s.plan.groups[g].stops[k].at = bestAt;
				Note("moved team=%s plan=\"%s\" group=%d stop=%d at=%.0f,%.0f,%.0f to=%.0f,%.0f,%.0f (no way onto it)", TeamName(team), p.name.c_str(), g, k,
					at.x, at.y, at.z, bestAt.x, bestAt.y, bestAt.z);
				continue;
			}
			NoWayAdd(area);
			StopWayAdd(at, homeArea, SWAY_NONE, at, area);
			Note("unreachable team=%s plan=\"%s\" group=%d stop=%d at=%.0f,%.0f,%.0f (%s)", TeamName(team), p.name.c_str(), g, k, at.x, at.y, at.z,
				far ? "off the nav" : "no way from the spawn");
		}
	s.why = why;
	s.startAt = gpGlobals->time;
	s.planSerial = ++s_planSerial;
	TrailBump();
	Publish(Slot(team), p.name.c_str(), !Q_strcmp(why, "called"));
	s.meets = 0;
	s.meetUntil = 0.0f;
	s.balanceAt = 0.0f;
	s.drop.clear();
	s.post = false;
	for (int g = 0; g < MAX_GROUPS; g++)
	{
		s.reached[g] = s.had[g] = 0;
		s.lostTime[g] = 0.0f;
		for (int k = 0; k < MAX_STOPS; k++)
			s.thrown[g][k] = 0;
	}
	for (int i = 1; i <= MAX_CLIENTS; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (pPlayer && pPlayer->m_iTeam == team)
			s_bots[i] = Bot();
	}
	// (the team's site for the round is the plan's: everything else goes by that)
	if (team == TERRORIST && p.site >= 0)
		LsTSiteSet(p.site);
	if (!keepRecord && s.callQ >= 0.0f)
		Note("pick team=%s plan=\"%s\" why=%s kind=%d time=%.1f caller=\"%s\" q=%.2f style=%s pace=%.2f site=%d heads=%d/%d fake=%d call=%s bad=%s", TeamName(team), p.name.c_str(), why,
			LsRoundMoney(team), RoundTime(), s.caller.c_str(), s.callQ, s.callStyle.c_str(), p.pace, p.at, p.heads[0], p.heads[1], p.fake, s.callWhy.empty() ? "-" : s.callWhy.c_str(),
			s.callBad.empty() ? "-" : s.callBad.c_str());
	else
		Note("pick team=%s plan=\"%s\" why=%s kind=%d time=%.1f", TeamName(team), p.name.c_str(), why, LsRoundMoney(team), RoundTime());
}

// ---- who goes where ------------------------------------------------------------------------

int P::Members(int team, CCSBot **out, int most)
{
	int n = 0;
	for (int i = 1; i <= gpGlobals->maxClients && n < most; i++)
	{
		CBasePlayer *pPlayer = UTIL_PlayerByIndex(i);
		if (OnTeam(pPlayer, team) && pPlayer->IsBot())
			out[n++] = static_cast<CCSBot *>(pPlayer);
	}
	return n;
}

P::Bot *P::Of(const CCSBot *me)
{
	int i = const_cast<CCSBot *>(me)->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	Bot &b = s_bots[i];
	if (b.phase == PH_NONE || b.round != LsRoundSerial() || b.uid != Uid(const_cast<CCSBot *>(me)) || (me->m_iTeam != CT && me->m_iTeam != TERRORIST))
		return nullptr;
	// (moved to the other side mid-round: that plan isn't its own)
	const std::vector<Group> &gs = s_side[Slot(me->m_iTeam)].plan.groups;
	if (b.team != me->m_iTeam || b.group >= (int)gs.size() || b.stop >= (int)gs[b.group].stops.size())
		return nullptr;
	return &b;
}

// how far one can see from the group's stops (an AWPer goes where it's furthest)
static float GroupView(const P::Group &g)
{
	float best = 0.0f;
	for (size_t k = g.stops.size() > 1 ? 1 : 0; k < g.stops.size(); k++)
	{
		Vector eye = OnNav(g.stops[k].at) + Vector(0, 0, 54.0f);
		for (int d = 0; d < 16; d++)
		{
			float a = float(d) * float(M_PI) / 8.0f;
			TraceResult tr;
			UTIL_TraceLine(eye, eye + Vector(cosf(a), sinf(a), 0.0f) * 4000.0f, ignore_monsters, ignore_glass, nullptr, &tr);
			best = Q_max(best, float(tr.flFraction) * 4000.0f);
		}
	}
	return best;
}

// How well a bot suits a job asked for by kind (the best there is gets it, whoever's on)
float P::KindScore(CCSBot *me, int kind, const std::string &who)
{
	int style = me->LsStyle();
	float score = RANDOM_FLOAT(0.0f, 0.1f);
	if (!who.empty() && Plain(STRING(me->pev->netname)).find(Plain(who.c_str())) != std::string::npos)
		return 100.0f;
	switch (kind)
	{
	case K_AWP:
		return score + (LsGunClass(me) == LSG_SNIPER ? 3.0f : 0.0f) + (style == LS_STYLE_AWPER ? 2.0f : 0.0f) + (me->m_iAccount >= 4750 ? 1.0f : 0.0f) + me->LsSkill();
	case K_ENTRY:
		return score + me->LsEntryScore();
	case K_SUPPORT:
		return score + me->LsTeamwork() + (me->HasGrenade() ? 0.5f : 0.0f) + (style == LS_STYLE_NADER ? 1.0f : 0.0f);
	case K_LURK:
		return score + (style == LS_STYLE_LURKER || style == LS_STYLE_NINJA ? 2.0f : 0.0f) + 0.5f * me->LsSkill() + 0.5f * (1.0f - me->LsTeamwork());
	case K_BOMB:
		return score + (me->IsCarryingBomb() ? 10.0f : 0.0f);
	case K_CALLER:
		return score + 0.5f * me->LsSkill() + me->LsTeamwork();
	case K_ANCHOR:
		return score + (style == LS_STYLE_CAMPER || style == LS_STYLE_CAREFUL ? 1.5f : 0.0f) + 0.5f * me->LsSkill() + 0.5f * (1.0f - me->LsAggro());
	case K_ROTATOR:
		return score + me->LsTeamwork() + 0.5f * me->LsAggro();
	}
	return score;
}

// A group's gun wish, as the round starts: whoever suits it buys that (LsPlansBuy)
void P::Reserve(int team)
{
	Side &s = s_side[Slot(team)];
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	for (int g = 0; g < (int)s.plan.groups.size(); g++)
	{
		const Group &gr = s.plan.groups[g];
		if (gr.gun == G_ANY && gr.kind != K_AWP)
			continue;
		for (int k = 0; k < gr.count; k++)
		{
			CCSBot *best = nullptr;
			float bestScore = -1e9f;
			for (int i = 0; i < n; i++)
			{
				Bot &b = s_bots[bots[i]->entindex()];
				if (b.reserve)
					continue;
				float sc = KindScore(bots[i], gr.kind == K_ANY && gr.gun == G_AWP ? (int)K_AWP : gr.kind, gr.who);
				if (sc > bestScore)
				{
					bestScore = sc;
					best = bots[i];
				}
			}
			if (best)
				s_bots[best->entindex()].reserve = g + 1;
		}
	}
}

// Where one sent on mid-round (a finish, a switch) joins its group's way, and what that way costs from where it
// stands: the stop from which the rest of the way is shortest (to it, then on along the stops), not stop 1 by rote.
// Stop 1 sent a spread's players back toward their spawn exit before the finish: on cpl_fire the spread's finishes
// were dropped at their deadline on that walk back (76-88% of those rounds ran out the clock). A stop is passed
// over only when that saves 150 units, so a wait or a throw on the way in is still kept.
static int JoinStop(const P::Group &g, const Vector &from, float *cost)
{
	int n = (int)g.stops.size();
	if (n < 2)
	{
		*cost = n ? float((g.stops[0].at - from).Length2D()) : 0.0f;
		return 0;
	}
	std::vector<float> rest(n, 0.0f);
	for (int k = n - 2; k >= 1; k--)
		rest[k] = rest[k + 1] + float((g.stops[k + 1].at - g.stops[k].at).Length2D());
	int best = 1;
	float bestCost = float((g.stops[1].at - from).Length2D()) + rest[1];
	for (int k = 2; k < n; k++)
	{
		float c = float((g.stops[k].at - from).Length2D()) + rest[k];
		if (c < bestCost - 150.0f)
		{
			bestCost = c;
			best = k;
		}
	}
	*cost = bestCost;
	return best;
}

void P::Assign(int team, bool midRound)
{
	Side &s = s_side[Slot(team)];
	s.assigned = true;
	s.startAlive = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
		if (OnTeam(UTIL_PlayerByIndex(i), team))
			s.startAlive++;
	CCSBot *all[MAX_CLIENTS];
	int total = Members(team, all, MAX_CLIENTS);
	std::vector<CCSBot *> bots;
	for (int i = 0; i < total; i++)
	{
		CCSBot *me = all[i];
		me->LsPlanNoTail();
		// (under a person's order, or going its own way on this call: not in it)
		if (me->LsOrderActive() || me->LsStuntActive() || me->m_bIsVIP)
			continue;
		int odds = FriendOdds(me, s.odds);
		// (one who knows the team goes along with its call a little more often; a new face a little less)
		if (odds < 100)
			odds = clamp(odds + int(20.0f * ChemE(me)), 0, 100);
		if (odds < 100 && RANDOM_LONG(1, 100) > odds)
			continue;
		bots.push_back(me);
	}
	std::vector<Group> &gs = s.plan.groups;
	int n = (int)bots.size(), ng = (int)gs.size();
	// the people with a starting position (Career): bot_ls_people's, in its order, else the one person
	// with bot_ls_you_kind. Co-op's people count in the heads the groups are shared out by, then each
	// takes their place in theirs; the one person of a solo night is fitted in afterwards, as before
	CBasePlayer *who[LS_PEOPLE] = {};
	int wantKind[LS_PEOPLE] = {};
	bool many = cv_bot_ls_people.string[0] != '\0';
	int heads = 0;
	for (int k = 0; k < LS_PEOPLE; k++)
	{
		s.you[k] = -1;
		s.youWent[k] = -1;
	}
	if (!midRound && ng > 0 && many)
	{
		LsPerson ps[LS_PEOPLE];
		int np = LsPeople(ps);
		for (int k = 0; k < np; k++)
		{
			who[k] = LsPersonNamed(ps[k].name, team);
			wantKind[k] = ps[k].kind;
			if (who[k])
				heads++;
		}
	}
	else if (!midRound && ng > 0 && cv_bot_ls_you_kind.string[0])
	{
		for (int i = 1; i <= gpGlobals->maxClients && !who[0]; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (OnTeam(p, team) && !p->IsBot())
				who[0] = p;
		}
		wantKind[0] = WORD_IN(cv_bot_ls_you_kind.string, s_kindName);
		if (wantKind[0] <= 0)
			who[0] = nullptr;
	}
	// how many each group gets: the biggest first when there are too few; evenly when more
	int room[MAX_GROUPS] = {};
	int order[MAX_GROUPS];
	for (int g = 0; g < ng; g++)
		order[g] = g;
	std::stable_sort(order, order + ng, [&](int a, int b) { return gs[a].pri != gs[b].pri ? gs[a].pri < gs[b].pri : gs[a].count > gs[b].count; });
	int left = n + heads;
	// (one on each job it can't do without, first)
	for (int k = 0; k < ng && left > 0; k++)
	{
		if (gs[order[k]].need)
		{
			room[order[k]] = 1;
			left--;
		}
	}
	for (int k = 0; k < ng; k++)
	{
		int g = order[k];
		int more = Q_min(left, gs[g].count - room[g]);
		room[g] += more;
		left -= more;
	}
	// the extras: by the plan's rule (Ts with the biggest group, CTs spread out, unless it says)
	int extras = s.plan.extras == X_AUTO ? (team == CT ? X_EVEN : X_BIG) : s.plan.extras;
	if (left > 0 && extras == X_FREE)
		left = 0;
	else if (extras == X_BIG || (extras >= X_GROUP && extras - X_GROUP < ng))
	{
		int big = extras == X_BIG ? 0 : extras - X_GROUP;
		for (int g = 1; extras == X_BIG && g < ng; g++)
			if (gs[g].count > gs[big].count)
				big = g;
		room[big] += left;
		left = 0;
	}
	for (int k = 0; left > 0; k = (k + 1) % ng, left--)
		room[order[k]]++;
	// each person's group: the part that suits their position (PartFit: their position's group best; a play
	// without one - most T plays have no entry or anchor group - used to hand them the biggest group, the same one
	// each play, long A on dust2 most rounds; and an anchor was on B every CT round), one no other person has;
	// else shared. Among parts that suit them about as well, one is drawn: a part they just played
	// less likely, one starting near where they stand more. A bot fewer goes there
	bool held[MAX_GROUPS] = {};
	int histSide = Slot(team);
	// (a part by the way it goes and where it ends: "LongDoors>BombsiteA")
	auto partKey = [&](int g) -> std::string {
		const std::vector<Stop> &st = gs[g].stops;
		return st.empty() ? std::string() : PlaceName(st[st.size() / 2].at) + ">" + PlaceName(st.back().at);
	};
	auto pickPart = [&](int k, int pass) -> int {
		int fit[MAX_GROUPS], best = 0;
		for (int g = 0; g < ng; g++)
		{
			fit[g] = (pass == 2 || !held[g]) ? PartFit(gs[g], wantKind[k], team) : -1;
			best = Q_max(best, fit[g]);
		}
		if (best <= 0)
			return -1;
		float w[MAX_GROUPS] = {}, sum = 0.0f;
		for (int g = 0; g < ng; g++)
		{
			if (fit[g] <= 0 || fit[g] < best - 40)
				continue;
			w[g] = float(fit[g] * fit[g]);
			std::string key = partKey(g);
			for (int h = 0; h < YOU_HIST; h++)
				if (!key.empty() && s_youHist[histSide][k][h] == key)
				{
					w[g] *= h == 0 ? 0.25f : h == 1 ? 0.5f : 0.75f;
					break;
				}
			const std::vector<Stop> &st = gs[g].stops;
			if (st.size() > 1)
			{
				float d = float((st[1].at - who[k]->pev->origin).Length2D());
				w[g] /= 1.0f + Q_max(0.0f, d - 600.0f) / 1500.0f;
			}
			sum += w[g];
		}
		float r = RANDOM_FLOAT(0.0f, sum);
		int g = -1;
		for (int j = 0; j < ng; j++)
		{
			int c = order[j];
			if (w[c] <= 0.0f)
				continue;
			g = c;
			if ((r -= w[c]) <= 0.0f)
				break;
		}
		return g;
	};
	for (int pass = 0; pass < 3; pass++)
	{
		for (int k = 0; k < LS_PEOPLE; k++)
		{
			if (!who[k] || s.you[k] >= 0)
				continue;
			int kind = wantKind[k], g = -1;
			// (the round restarted before it ended: the part they had, when the plan is the same)
			int kept = s_keepYou[histSide][k];
			if (pass == 0 && kept >= 0 && kept < ng && s.first == s_keepPlan[histSide] && !held[kept])
				g = kept;
			else
				g = pickPart(k, pass);
			if (g < 0)
				continue;
			held[g] = true;
			s.you[k] = g;
			s.youUid[k] = Uid(who[k]);
			const std::vector<Stop> &st = gs[g].stops;
			s.youPlace[k] = st.empty() ? "" : PlaceName(st.back().at);
			// (a T part that waits on its way says where: "take long doors", "take catwalk" - every A part ends on
			// the site, and "take bombsite a" doesn't tell long from short)
			for (size_t j = 1; team == TERRORIST && j + 1 < st.size(); j++)
				if (st[j].act == PA_WAIT)
				{
					std::string way = PlaceName(st[j].at);
					if (!way.empty())
						s.youPlace[k] = way;
					break;
				}
			s.youAt[k] = gpGlobals->time;
			s.youFrom[k] = who[k]->pev->origin;
			s.youDone[k] = false;
			// (the round's first part for them goes in their history; a switch mid-round doesn't, nor a part kept
			// from a round that restarted - it's in there already)
			if (!s.youKept[k] && !(kept >= 0 && g == kept))
			{
				s.youKept[k] = true;
				for (int h = YOU_HIST - 1; h > 0; h--)
					s_youHist[histSide][k][h] = s_youHist[histSide][k][h - 1];
				s_youHist[histSide][k][0] = partKey(g);
			}
			if (!many)
			{
				if (room[g] > 0)
				{
					room[g]--;
					// (that bot goes to the next group by the plan's order)
					for (int j = 0; j < ng; j++)
						if (order[j] != g)
						{
							room[order[j]]++;
							break;
						}
					if (ng == 1)
						room[g]++;
				}
			}
			else
			{
				// (counted in the heads: their place is taken from their group, else where there's most room)
				int from = room[g] > 0 ? g : -1;
				for (int j = 0; j < ng && from < 0; j++)
					if (room[j] > 0)
						from = j;
				for (int j = 0; j < ng && from >= 0 && from != g; j++)
					if (room[j] > room[from])
						from = j;
				if (from >= 0)
					room[from]--;
			}
			char out[96];
			static int s_youSerial = 0;
			s.youSerial[k] = ++s_youSerial;
			Q_snprintf(out, sizeof(out), "%d %d %s -1", s.youSerial[k], g, s.youPlace[k].empty() ? "-" : s.youPlace[k].c_str());
			LsYouSet(team, k, out);
			TrailBump();
			Note("you team=%s group=%d part=%s place=%s kind=%s slot=%d name=%s", TeamName(team), g, gs[g].name.c_str(), s.youPlace[k].c_str(), s_kindName[kind], k,
				STRING(who[k]->pev->netname));
		}
	}

	int put[MAX_CLIENTS];
	int taken[MAX_GROUPS] = {};
	for (int i = 0; i < n; i++)
		put[i] = -1;
	auto place = [&](int i, int g) {
		put[i] = g;
		room[g]--;
		taken[g]++;
	};
	// jobs asked for by kind or by name: whoever suits each best (a gun bought for one first)
	for (int i = 0; i < n && !midRound; i++)
	{
		int g = s_bots[bots[i]->entindex()].reserve - 1;
		if (g >= 0 && g < ng && room[g] > 0)
			place(i, g);
	}
	for (int pass = 0; pass < 2; pass++)
	{
		for (int k = 0; k < ng; k++)
		{
			int g = order[k];
			if (gs[g].who.empty() != (pass == 1) || (pass == 1 && gs[g].kind == K_ANY))
				continue;
			while (room[g] > 0)
			{
				int best = -1;
				float bestScore = pass == 0 ? 50.0f : -1e9f;
				for (int i = 0; i < n; i++)
				{
					if (put[i] >= 0)
						continue;
					// (the bomb isn't sent off on someone else's job away from a site)
					if (bots[i]->IsCarryingBomb() && gs[g].site < 0 && gs[g].kind != K_BOMB && s.plan.site >= 0)
						continue;
					float sc = KindScore(bots[i], gs[g].kind, gs[g].who);
					if (sc > bestScore)
					{
						bestScore = sc;
						best = i;
					}
				}
				if (best < 0)
					break;
				place(best, g);
			}
		}
	}
	// the carrier with a group headed for a site (the plan's first)
	for (int i = 0; i < n && team == TERRORIST; i++)
	{
		if (!bots[i]->IsCarryingBomb() || put[i] >= 0)
			continue;
		int best = -1;
		for (int g = 0; g < ng; g++)
			if (room[g] > 0 && gs[g].site >= 0 && (best < 0 || (gs[g].site == s.plan.site && gs[best].site != s.plan.site)
				|| (gs[g].site == gs[best].site && gs[g].count > gs[best].count)))
				best = g;
		if (best >= 0)
			place(i, best);
	}
	if (!midRound && ng > 1)
	{
		float view[MAX_GROUPS];
		for (int g = 0; g < ng; g++)
			view[g] = GroupView(gs[g]);
		for (int i = 0; i < n; i++)
		{
			if (put[i] >= 0)
				continue;
			int style = bots[i]->LsStyle();
			int best = -1;
			if (LsGunClass(bots[i]) == LSG_SNIPER)
			{
				for (int g = 0; g < ng; g++)
					if (room[g] > 0 && (best < 0 || view[g] > view[best]))
						best = g;
			}
			else if (style == LS_STYLE_LURKER || style == LS_STYLE_NINJA)
			{
				for (int g = 0; g < ng; g++)
					if (room[g] > 0 && gs[g].count == 1 && best < 0)
						best = g;
			}
			if (best >= 0)
				place(i, best);
		}
	}
	// the rest: each the group whose first stop is nearest it
	for (;;)
	{
		int bi = -1, bg = -1;
		float bd = 1e9f;
		for (int i = 0; i < n; i++)
		{
			if (put[i] >= 0)
				continue;
			for (int g = 0; g < ng; g++)
			{
				if (room[g] <= 0)
					continue;
				// (mid-round: what the rest of the group's way costs from here)
				float d;
				if (midRound)
					JoinStop(gs[g], bots[i]->pev->origin, &d);
				else
					d = float((gs[g].stops[0].at - bots[i]->pev->origin).Length2D());
				if (d < bd)
				{
					bd = d;
					bi = i;
					bg = g;
				}
			}
		}
		if (bi < 0)
			break;
		place(bi, bg);
	}

	float now = gpGlobals->time;
	// (setting off so they get to their first meeting together: the walk there for each group, and the ones
	// with the shorter way go that much later. Not for one sent on mid-round)
	float late[MAX_GROUPS] = {};
	if (!midRound)
	{
		float walk[MAX_GROUPS] = {}, most = 0.0f;
		for (int g = 0; g < ng; g++)
		{
			walk[g] = -1.0f;
			for (size_t k = 1; k < gs[g].stops.size(); k++)
			{
				if (gs[g].stops[k].meet != 0)
					continue;
				float d = 0.0f;
				for (size_t j = 1; j <= k; j++)
				{
					Vector a = OnNav(gs[g].stops[j - 1].at), z = OnNav(gs[g].stops[j].at);
					ShortestPathCost cost;
					float leg = NavAreaTravelDistance(&a, TheNavAreaGrid.GetNearestNavArea(&a), &z, cost);
					d += leg > 0.0f ? leg : float((z - a).Length2D()) * 1.3f;
				}
				walk[g] = d;
				most = Q_max(most, d);
				break;
			}
		}
		for (int g = 0; g < ng; g++)
			if (walk[g] >= 0.0f)
				late[g] = Q_min(20.0f, (most - walk[g]) / 230.0f);
	}
	for (int g = 0; g < ng; g++)
	{
		// the rushers first, the bomb behind
		std::vector<CCSBot *> in;
		for (int i = 0; i < n; i++)
			if (put[i] == g)
				in.push_back(bots[i]);
		std::stable_sort(in.begin(), in.end(), [](CCSBot *a, CCSBot *b) { return a->LsEntryScore() > b->LsEntryScore(); });
		s.had[g] = (int)in.size();
		// (an entry or a bait goes first, a trader a beat behind, one staying alive last)
		float behind = gs[g].job == J_TRADE ? 0.8f : gs[g].job == J_ALIVE ? 2.0f : 0.0f;
		std::string who;
		for (size_t k = 0; k < in.size(); k++)
		{
			CCSBot *me = in[k];
			Bot &b = s_bots[me->entindex()];
			b = Bot();
			b.uid = Uid(me);
			b.team = team;
			b.round = LsRoundSerial();
			b.phase = PH_GO;
			b.group = g;
			b.slot = (int)k;
			float cost;
			b.stop = midRound ? JoinStop(gs[g], me->pev->origin, &cost) : gs[g].stops.size() > 1 ? 1 : 0;
			b.dest = Spread(gs[g].stops[b.stop].at, b.slot);
			// (a group with nowhere to go - only where it sets off from: a null setup, "stay in spawn" - is done from the
			// start. Walking it to that spot first kept its players "on the plan" through the round's first seconds, when
			// the brain's own once-a-round habits are decided (the AWPer's opening hold, the trade pairs): a null CT plan
			// lost 11-16 points to plain play on mirage and contra)
			if (!midRound && gs[g].stops.size() <= 1)
			{
				b.phase = PH_DONE;
				Note("done team=%s bot=\"%s\" group=%d time=%.1f (nowhere to go)", TeamName(team), STRING(me->pev->netname), g, RoundTime());
			}
			b.startAt = now + late[g] + behind + (k == 0 ? 0.0f : RANDOM_FLOAT(0.15f, 0.45f) * float(Q_min((int)k, 4)));
			// (a call mid-round: a new face takes a moment longer to take it in)
			if (midRound)
				b.startAt += Q_max(0.0f, -ChemE(me)) * RANDOM_FLOAT(0.5f, 2.0f);
			who += (k ? "," : "") + std::string(STRING(me->pev->netname));
		}
		Note("group team=%s group=%d \"%s\" bots=%d who=%s", TeamName(team), g, gs[g].name.c_str(), (int)in.size(), who.c_str());
	}
	// a grenade the plan calls for that nobody in the group has, bought if there's still time
	for (int g = 0; g < ng && !midRound; g++)
	{
		for (const Stop &st : gs[g].stops)
		for (int thr : st.thr)
		{
			const Throw *t = thr < 0 ? FindThrow(-thr) : nullptr;
			int kind = thr > 0 ? thr : t ? t->kind : 0;
			if (!kind)
				continue;
			bool have = false;
			CCSBot *buyer = nullptr;
			for (int i = 0; i < n; i++)
			{
				if (put[i] != g)
					continue;
				have = have || bots[i]->LsHasNade(kind);
				if (bots[i]->m_iAccount >= 300 && bots[i]->CanPlayerBuy(false) && (!buyer || bots[i]->m_iAccount > buyer->m_iAccount))
					buyer = bots[i];
			}
			if (!have && buyer)
				buyer->ClientCommand(kind == WEAPON_FLASHBANG ? "flash" : kind == WEAPON_SMOKEGRENADE ? "sgren" : "hegren");
		}
	}
}

// People count in the group they walk with: early on, a group with more than its number and a person
// along lets one of its bots (still on its first leg) go to a group that's short
void P::Balance(int team)
{
	Side &s = s_side[Slot(team)];
	float now = gpGlobals->time;
	if (now < s.balanceAt || RoundTime() > 12.0f || RoundTime() < 3.0f || s.plan.groups.size() < 2)
		return;
	s.balanceAt = now + 2.0f;
	int ng = (int)s.plan.groups.size();
	int have[MAX_GROUPS] = {}, people[MAX_GROUPS] = {};
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	for (int i = 0; i < n; i++)
	{
		Bot *b = Of(bots[i]);
		if (b && b->phase < PH_DONE)
			have[b->group]++;
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!OnTeam(p, team) || p->IsBot())
			continue;
		float best = 500.0f;
		int with = -1;
		for (int k = 0; k < n; k++)
		{
			Bot *b = Of(bots[k]);
			float d = float((bots[k]->pev->origin - p->pev->origin).Length());
			if (b && b->phase < PH_DONE && d < best)
			{
				best = d;
				with = b->group;
			}
		}
		if (with >= 0)
		{
			have[with]++;
			people[with]++;
		}
	}
	for (int from = 0; from < ng; from++)
	{
		if (!people[from] || have[from] <= s.plan.groups[from].count)
			continue;
		for (int to = 0; to < ng; to++)
		{
			if (have[to] >= s.plan.groups[to].count)
				continue;
			for (int i = n - 1; i >= 0; i--)
			{
				Bot *b = Of(bots[i]);
				if (!b || b->group != from || b->phase != PH_GO || b->stop > 1 || bots[i]->IsCarryingBomb())
					continue;
				Note("balance bot=\"%s\" from=%d to=%d (a person's with them)", STRING(bots[i]->pev->netname), from, to);
				// (a throw it had claimed is its old group's: given up before it moves, as PassOn does - its svStop
				// was read against the new group's stops, one past the end of a group with one - STAB BR-5)
				if (b->sv != SV_NONE)
					ThrowEnd(bots[i], b, "another group");
				b->group = to;
				b->slot = have[to];
				b->stop = s.plan.groups[to].stops.size() > 1 ? 1 : 0;
				b->dest = Spread(s.plan.groups[to].stops[b->stop].at, b->slot);
				b->stamp = -1.0f;
				b->nextTry = 0.0f;
				b->best = 1e9f;
				return;
			}
		}
	}
}

// ---- the round -----------------------------------------------------------------------------

void P::Drop(int team, const char *why)
{
	Side &s = s_side[Slot(team)];
	if (!s.on)
		return;
	s.on = false;
	Publish(Slot(team), "", false);
	s.drop = why;
	s.dropTime = RoundTime();
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	Vector mid(0, 0, 0);
	for (int i = 0; i < n; i++)
	{
		mid = mid + bots[i]->pev->origin * (1.0f / float(n));
		Bot *b = Of(bots[i]);
		if (!b)
			continue;
		bool mine = b->stamp >= 0.0f && bots[i]->GetStateTimestamp() == b->stamp;
		bool still = (b->phase == PH_WAIT || b->phase == PH_HOLD) && mine && bots[i]->IsHiding();
		if (b->sv != SV_NONE)
			ThrowEnd(bots[i], b, "dropped");
		b->phase = PH_NONE;
		// (what the plan had it doing is over: its own game; one fighting carries on)
		if ((still || (mine && bots[i]->IsMovingTo())) && !bots[i]->IsAttacking())
			bots[i]->Idle();
	}
	s.dropAt = mid;
	TrailBump();
	Note("drop team=%s plan=\"%s\" why=\"%s\" time=%.1f", TeamName(team), s.plan.name.c_str(), why, s.dropTime);
}

// Something that ends a wait early has happened since (a person's "go" always does)
bool P::Ended(const Side &s, int bits, float since)
{
	return s.goAt >= since || ((bits & OR_CONTACT) && s.contactAt >= since) || ((bits & OR_KILL) && s.killAt >= since)
		|| ((bits & OR_SMOKE) && s.smokeAt >= since);
}

// A wait of its own (so long, till a time, for one group) is over
bool P::WaitOver(CCSBot *me, Bot *b)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	const Stop &st = s.plan.groups[b->group].stops[b->stop];
	float now = gpGlobals->time;
	if (st.meet >= 0)
		return s.meets > st.meet;
	if (Ended(s, st.orBits, b->hereAt))
		return true;
	// (a timed wait, kept as exactly as the plan is known: off by up to 40% when it isn't)
	if (st.secs > 0.0f)
	{
		float k = Knows(me, s.plan.name);
		float off = (1.0f - k) * 0.4f * (float((b->uid * 7 + b->stop * 13) % 21) / 10.0f - 1.0f) * clamp(1.0f - 0.6f * ChemE(me), 0.5f, 1.3f);
		if (now - b->hereAt >= st.secs * (1.0f + off))
			return true;
	}
	if (st.until > 0.0f && RoundTime() >= st.until)
		return true;
	if (st.group >= 0)
	{
		if (now - b->hereAt > 25.0f)
			return true;
		CCSBot *bots[MAX_CLIENTS];
		int n = Members(me->m_iTeam, bots, MAX_CLIENTS);
		for (int i = 0; i < n; i++)
		{
			Bot *o = Of(bots[i]);
			if (o && o->group == st.group && o->phase == PH_GO)
				return false;
		}
		return true;
	}
	// (nothing to wait by: the plan's last word was "wait")
	return st.secs <= 0.0f && st.until <= 0.0f;
}

// CTs reading a push: what they've seen and heard of the Ts at each site over the last few seconds - one seen
// (the carrier counts two), one heard running within earshot of a CT (half), a flash, smoke or HE going off
// there (most of one). Two seen, or enough of it all together, and it's a hit: everyone not told to stay goes
// there but for one left on each other site; and the ones on the hit site, two or more down on numbers, fall
// back out of its sight toward the help coming and take it back with them, rather than dying one at a time
static float s_noticedAt[MAX_CLIENTS + 1][CCSBotManager::MAX_ZONES];
static bool s_noticedSeen[MAX_CLIENTS + 1][CCSBotManager::MAX_ZONES];
static int s_noticedRound = -1;

static bool CtHears(const Vector &at, float within)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (p && !FNullEnt(p->pev) && p->IsAlive() && p->m_iTeam == CT && (p->pev->origin - at).IsLengthLessThan(within))
			return true;
	}
	return false;
}

void P::Rotate(CCSBot **bots, int n)
{
	Side &s = s_side[1];
	int zones = TheCSBots()->GetZoneCount();
	if (TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB || zones < 2 || s.rotated || cv_bot_ls_plan_rotate.value <= 0.0f)
		return;
	zones = Q_min(zones, (int)CCSBotManager::MAX_ZONES);
	float now = gpGlobals->time;
	if (s_noticedRound != LsRoundSerial())
	{
		s_noticedRound = LsRoundSerial();
		for (int i = 0; i <= MAX_CLIENTS; i++)
			for (int z = 0; z < CCSBotManager::MAX_ZONES; z++)
			{
				s_noticedAt[i][z] = -100.0f;
				s_noticedSeen[i][z] = false;
			}
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *e = UTIL_PlayerByIndex(i);
		if (!OnTeam(e, TERRORIST))
			continue;
		// (on its way in counts: B's tunnels are 1500 from the site)
		int z = NearSite(e->pev->origin, 1800.0f);
		if (z < 0 || z >= zones)
			continue;
		bool known = false;
		for (int k = 0; k < n && !known; k++)
			known = bots[k]->IsEnemyVisible() && bots[k]->GetEnemy() == e;
		// (running on the ground: footsteps a CT close enough hears)
		bool running = (e->pev->flags & FL_ONGROUND) && !(e->pev->flags & FL_DUCKING) && e->pev->velocity.Make2D().IsLengthGreaterThan(150.0f);
		if (known || (running && CtHears(e->pev->origin, 1100.0f)))
		{
			s_noticedSeen[i][z] = known || (s_noticedSeen[i][z] && now - s_noticedAt[i][z] < 4.0f);
			s_noticedAt[i][z] = now;
		}
	}
	float score[CCSBotManager::MAX_ZONES] = {};
	int seen[CCSBotManager::MAX_ZONES] = {}, count[CCSBotManager::MAX_ZONES] = {};
	for (int z = 0; z < zones; z++)
	{
		float heard = 0.0f;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			if (now - s_noticedAt[i][z] > 4.0f)
				continue;
			count[z]++;
			if (s_noticedSeen[i][z])
			{
				CBasePlayer *e = UTIL_PlayerByIndex(i);
				seen[z] += (e && e->m_bHasC4 && e->IsAlive()) ? 2 : 1;
			}
			else
				heard += 0.5f;
		}
		score[z] = float(seen[z]) + Q_min(2.0f, heard);
	}
	// (their flashes, smokes and HEs going off at a site, within sight or sound of a CT)
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		const Thrown &t = s_thrown[i];
		CBasePlayer *by = UTIL_PlayerByIndex(i);
		if (!t.landed || now - t.landedAt > 5.0f || now < t.landedAt || !by || by->m_iTeam != TERRORIST)
			continue;
		int z = NearSite(t.pos, 1600.0f);
		if (z >= 0 && z < zones && CtHears(t.pos, 1500.0f))
			score[z] += 0.75f;
	}
	int hot = -1;
	for (int z = 0; z < zones; z++)
		if ((seen[z] >= 2 || score[z] >= 2.5f) && (hot < 0 || score[z] > score[hot]))
			hot = z;
	if (hot < 0)
		return;
	s.rotated = true;
	s.rotSite = hot;
	TrailBump();
	Note("hit team=CT site=%d seen=%d score=%.1f ts=%d time=%.1f", hot, seen[hot], score[hot], count[hot], RoundTime());
	{
		// (the caller says it: "rotate B")
		CCSBot *caller = nullptr;
		for (int i = 0; i < n && !caller; i++)
			if (NamedCaller(bots[i]))
				caller = bots[i];
		if (caller)
			Call(1, STRING(caller->pev->netname), "rotate", PlaceName(TheCSBots()->GetZone(hot)->m_center));
	}
	// (one stays on each other site: a bot told to stay, or the first of the ones there)
	bool kept[CCSBotManager::MAX_ZONES] = {};
	for (int i = 0; i < n; i++)
	{
		const Bot *b = Of(bots[i]);
		if (b && b->phase < PH_DONE && b->group < (int)s.plan.groups.size())
		{
			const Group &gr = s.plan.groups[b->group];
			if (gr.stays && gr.near >= 0 && gr.near < zones)
				kept[gr.near] = true;
		}
	}
	int here = 0;
	for (int i = 0; i < n; i++)
	{
		Bot *b = Of(bots[i]);
		if (!b || b->phase >= PH_DONE || b->group >= (int)s.plan.groups.size())
			continue;
		// (a CT's spot is by a site, seldom in its bomb zone: the site it's nearest. By the zone alone, a setup's players
		// round the other site never counted as kept there and all rotated, and the hit site's own were sent to it)
		const Group &gr = s.plan.groups[b->group];
		if (gr.near == hot)
		{
			here++;
			continue;
		}
		if (gr.stays || Busy(bots[i]))
			continue;
		if (gr.near >= 0 && gr.near < zones && !kept[gr.near])
		{
			kept[gr.near] = true;
			continue;
		}
		// (a newer player doesn't always read it)
		if (RANDOM_FLOAT(0.0f, 1.0f) > 0.55f + 0.45f * Q_max(bots[i]->LsSkill(), bots[i]->LsTeamwork()))
			continue;
		bots[i]->LsPlanRotate(hot);
		Out(bots[i], b, "rotating on info");
	}
	// (the ones on the hit site, well down on numbers: back toward the help, out of its sight)
	if (count[hot] < here + 2 || cv_bot_ls_plan_fallback.value <= 0.0f)
		return;
	const CCSBotManager::Zone *zone = TheCSBots()->GetZone(hot);
	const Vector *spawn = LsEnemySpawn(TERRORIST);
	if (!zone || !spawn)
		return;
	Vector site = zone->m_center;
	CNavArea *siteArea = TheNavAreaGrid.GetNearestNavArea(&site);
	for (int i = 0; i < n; i++)
	{
		CCSBot *me = bots[i];
		Bot *b = Of(me);
		if (!b || b->phase >= PH_DONE || b->group >= (int)s.plan.groups.size() || s.plan.groups[b->group].near != hot
			|| s.plan.groups[b->group].stays || me->IsAttacking() || me->IsEnemyVisible())
			continue;
		int style = me->LsStyle();
		float odds = (style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER) ? 0.85f : (style == LS_STYLE_RUSHER || style == LS_STYLE_KNIFER) ? 0.25f : 0.55f + 0.3f * me->LsSkill();
		if (RANDOM_FLOAT(0.0f, 1.0f) > odds)
			continue;
		// (along its way back to its spawn: the first spot 500+ from where it is that the site can't see)
		Vector here = me->pev->origin;
		CNavArea *from = TheNavAreaGrid.GetNearestNavArea(spawn);
		CNavArea *mine = me->GetLastKnownArea();
		ShortestPathCost cost;
		if (!from || !mine || from == mine || !NavAreaBuildPath(from, mine, &here, cost))
			continue;
		Vector back = here;
		bool found = false;
		int guard = 0;
		for (CNavArea *a = mine->GetParent(); a && guard < 300; a = a->GetParent(), guard++)
		{
			Vector c = *a->GetCenter();
			if ((c - here).IsLengthLessThan(500.0f))
				continue;
			back = c;
			if (!siteArea || !LsSees(a, siteArea) || (c - here).IsLengthGreaterThan(1100.0f))
			{
				found = true;
				break;
			}
		}
		if (!found && (back - here).IsLengthLessThan(500.0f))
			continue;
		Out(me, b, "falling back");
		me->SetTask(CCSBot::HOLD_POSITION);
		me->Hide(&back, RANDOM_FLOAT(8.0f, 12.0f), true);
		me->LsWhy("plan: falling back to retake");
	}
}

// A job it can't do without (or a lone one that matters) whose bot is down: the nearest of a group that
// can spare one takes it over
void P::PassOn(int team)
{
	Side &s = s_side[Slot(team)];
	int ng = (int)s.plan.groups.size();
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	int live[MAX_GROUPS] = {};
	for (int i = 0; i < n; i++)
	{
		Bot *b = Of(bots[i]);
		if (b && b->phase != PH_OUT)
			live[b->group]++;
	}
	for (int g = 0; g < ng; g++)
	{
		const Group &gr = s.plan.groups[g];
		if (live[g] || !s.had[g] || !(gr.need || gr.pri == 1))
			continue;
		s.had[g] = 0;
		CCSBot *best = nullptr;
		float bestD = 1e9f;
		int at = clamp(s.reached[g] + 1, 0, (int)gr.stops.size() - 1);
		// (its one died at it, or on his way there, a moment ago: whoever killed him is there - the next one sent
		// walks into the same gun. On dust2 the mid holder fell early and a B holder sent to mid fell after him)
		if (s.lostTime[g] > 0.0f && gpGlobals->time - s.lostTime[g] < 30.0f
			&& (s.lostAt[g] - gr.stops[at].at).IsLengthLessThan(1000.0f))
		{
			Note("not passed team=%s group=%d \"%s\" (its one died there %.0fs ago)", TeamName(team), g, gr.name.c_str(), gpGlobals->time - s.lostTime[g]);
			continue;
		}
		for (int i = 0; i < n; i++)
		{
			Bot *b = Of(bots[i]);
			if (!b || b->phase >= PH_DONE || live[b->group] < 2 || Busy(bots[i]) || (bots[i]->IsCarryingBomb() && gr.site < 0))
				continue;
			float d = float((gr.stops[at].at - bots[i]->pev->origin).Length2D());
			if (d < bestD)
			{
				bestD = d;
				best = bots[i];
			}
		}
		if (!best)
			continue;
		Bot *b = Of(best);
		if (b->sv != SV_NONE)
			ThrowEnd(best, b, "another job");
		b->group = g;
		b->slot = 0;
		b->stop = at;
		b->phase = PH_GO;
		b->tries = 0;
		b->best = 1e9f;
		b->stamp = -1.0f;
		b->nextTry = 0.0f;
		b->dest = Spread(gr.stops[at].at, 0);
		s.had[g] = 1;
		Note("passed team=%s group=%d \"%s\" to=\"%s\" stop=%d time=%.1f", TeamName(team), g, gr.name.c_str(), STRING(best->pev->netname), at, RoundTime());
	}
}

// A mode where people come in late or come back: into the group that's shortest
void P::Join(int team)
{
	Side &s = s_side[Slot(team)];
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS), ng = (int)s.plan.groups.size();
	int live[MAX_GROUPS] = {};
	for (int i = 0; i < n; i++)
		if (Bot *b = Of(bots[i]))
			live[b->group]++;
	for (int i = 0; i < n; i++)
	{
		if (Of(bots[i]) || bots[i]->LsOrderActive())
			continue;
		int best = -1;
		float bestShort = 0.0f;
		for (int g = 0; g < ng; g++)
		{
			float gap = float(s.plan.groups[g].count - live[g]) / float(s.plan.groups[g].count);
			if (gap > bestShort)
			{
				bestShort = gap;
				best = g;
			}
		}
		if (best < 0)
			return;
		Bot &b = s_bots[bots[i]->entindex()];
		b = Bot();
		b.uid = Uid(bots[i]);
		b.team = team;
		b.round = LsRoundSerial();
		b.phase = PH_GO;
		b.group = best;
		b.slot = live[best]++;
		b.stop = s.plan.groups[best].stops.size() > 1 ? 1 : 0;
		b.dest = Spread(s.plan.groups[best].stops[b.stop].at, b.slot);
		Note("joined team=%s bot=\"%s\" group=%d", TeamName(team), STRING(bots[i]->pev->netname), best);
	}
}

// The bomb's down: the plan's spots for after it (Ts hold them; CTs meet there, then go together)
bool P::Post(int team)
{
	Side &s = s_side[Slot(team)];
	if (s.post || (team == CT && (TheCSBots()->GetBombTimeLeft() < 28.0f || cv_bot_ls_plan_ctposts.value <= 0.0f)))
		return false;
	Plan after;
	after.team = team;
	after.name = s.plan.name;
	after.least = 1;
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	int to[MAX_CLIENTS + 1], count = 0;
	for (int i = 0; i < n; i++)
	{
		to[i] = -1;
		Bot *b = Of(bots[i]);
		if (!b || b->phase == PH_OUT || s.plan.groups[b->group].post.empty())
			continue;
		// (CTs: only the group's posts on the planted site's side - the site nearest the post is the one the bomb is at;
		// a group with none goes straight to the retake. Each group used to walk to its own posts whichever site the
		// bomb was at: B's anchors went to B with the bomb at A, and on piranesi and russka the CT books lost 83-94% of
		// the planted rounds against 56-69% for plain CTs. The site not known: no posts)
		std::vector<const Stop *> mine;
		for (const Stop &q : s.plan.groups[b->group].post)
			if (team != CT || (s_planted >= 0 && NearSite(q.at, 1e9f) == s_planted))
				mine.push_back(&q);
		if (mine.empty())
			continue;
		const Stop &p = *mine[(size_t)b->slot % mine.size()];
		if ((p.at - bots[i]->pev->origin).IsLengthGreaterThan(team == CT ? 2600.0f : 2000.0f))
			continue;
		// (each spot a group of its own; more than four: shared)
		int g = -1;
		for (size_t k = 0; k < after.groups.size(); k++)
			if (after.groups[k].stops.back().at == p.at)
				g = (int)k;
		if (g < 0 && (int)after.groups.size() < MAX_GROUPS)
		{
			Group ng;
			Stop start = p;
			start.act = PA_GO;
			ng.stops.push_back(start);
			Stop st = p;
			st.act = team == CT ? PA_WAIT : PA_HOLD;
			st.meet = team == CT ? 0 : -1;
			ng.stops.push_back(st);
			after.groups.push_back(ng);
			g = (int)after.groups.size() - 1;
		}
		to[i] = g >= 0 ? g : 0;
		count++;
	}
	if (!count)
		return false;
	std::string why = s.why;
	s.plan = after;
	s.post = true;
	s.planSerial = ++s_planSerial;
	TrailBump();
	s.meets = 0;
	s.meetUntil = 0.0f;
	for (int i = 0; i < n; i++)
	{
		Bot &b = s_bots[bots[i]->entindex()];
		if (to[i] < 0)
		{
			b.phase = PH_NONE;
			continue;
		}
		int uid = b.uid;
		b = Bot();
		b.uid = uid;
		b.team = team;
		b.round = LsRoundSerial();
		b.phase = PH_GO;
		b.group = to[i];
		b.stop = 1;
		b.dest = Spread(after.groups[to[i]].stops[1].at, 0);
	}
	Note("post team=%s plan=\"%s\" bots=%d time=%.1f", TeamName(team), after.name.c_str(), count, RoundTime());
	return true;
}

void P::Meetings(int team)
{
	Side &s = s_side[Slot(team)];
	float now = gpGlobals->time;
	int k = s.meets;
	int need = 0, there = 0, later = 0, bits = 0, fighting = 0;
	float far_ = 0.0f, since = 1e9f;
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	for (int i = 0; i < n; i++)
	{
		Bot *b = Of(bots[i]);
		if (!b || b->phase >= PH_DONE)
			continue;
		const Group &g = s.plan.groups[b->group];
		int at = -1;
		for (size_t j = 0; j < g.stops.size(); j++)
		{
			if (g.stops[j].meet == k)
				at = (int)j;
			if (g.stops[j].meet > k && (int)j >= b->stop)
				later++;
		}
		if (at < 0)
			continue;
		if (b->stop > at)
			continue;
		need++;
		if (b->stop == at && b->phase == PH_WAIT)
		{
			there++;
			bits |= g.stops[at].orBits;
			since = Q_min(since, b->hereAt);
		}
		else if (bots[i]->IsAttacking() || bots[i]->IsEnemyVisible() || bots[i]->GetTimeSinceLastSawEnemy() < 4.0f || bots[i]->GetTimeSinceAttacked() < 4.0f)
			fighting++;
		else
			far_ = Q_max(far_, float((g.stops[at].at - bots[i]->pev->origin).Length2D()));
	}
	if (!need)
	{
		// (nobody left to meet: on to the next one, if any)
		if (later)
		{
			s.meets++;
			s.meetUntil = 0.0f;
		}
		return;
	}
	if (!there)
		return;
	// (how long it's worth waiting: as long as the last of those on their way needs to walk it, and a little;
	// the ones in a fight aren't on their way, and nobody stands about for them for long)
	if (s.meetUntil <= 0.0f)
	{
		// (a plan they don't know well: they don't wait for each other as long)
		float k = 0.0f;
		int kn = 0;
		for (int i = 0; i < n; i++)
			if (Of(bots[i]))
			{
				k += Knows(bots[i], s.plan.name);
				kn++;
			}
		k = kn ? k / kn : 1.0f;
		s.meetUntil = now + (s.post ? 8.0f : clamp(far_ * 1.5f / 220.0f + 5.0f, 6.0f, 24.0f)) * (0.45f + 0.55f * k);
	}
	bool rest = need > there && there + fighting == need && there * 2 >= need && now - since > 4.0f;
	bool early = Ended(s, bits, since);
	if (there == need || early || rest || now >= s.meetUntil)
	{
		s.syncs.push_back(RoundTime());
		if (!(there == need || early || rest))
			s.timeouts++;
		Note("sync team=%s plan=\"%s\" meet=%d there=%d of=%d%s time=%.1f", TeamName(team), s.plan.name.c_str(), k, there, need,
			there == need ? "" : early ? " (early)" : rest ? " (the rest are fighting)" : " (timeout)", RoundTime());
		s.meets++;
		s.meetUntil = 0.0f;
	}
}

// The early part's over: the caller picks how to finish, by what the team has found out
void P::Finish(int team, bool must)
{
	Side &s = s_side[Slot(team)];
	if (s.plan.finish.empty() || !s.assigned)
		return;
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS), in = 0, there = 0;
	CCSBot *caller = nullptr;
	float bestCall = -1.0f;
	for (int i = 0; i < n; i++)
	{
		Bot *b = Of(bots[i]);
		if (!b || b->phase == PH_OUT)
			continue;
		in++;
		if (b->phase == PH_DONE || (b->phase == PH_HOLD && b->stop + 1 >= (int)s.plan.groups[b->group].stops.size()))
			there++;
		float c = 0.5f * bots[i]->LsSkill() + bots[i]->LsTeamwork() + (NamedCaller(bots[i]) ? 100.0f : 0.0f);
		if (c > bestCall)
		{
			bestCall = c;
			caller = bots[i];
		}
	}
	if (!in || !caller)
		return;
	if (!must && there < in && !(there * 2 >= in && RoundTime() > 50.0f) && LsTimeLeft() > 65.0f)
		return;
	Plan *best = nullptr;
	float bestScore = -1e9f;
	// (the caller's game sense: his read of the game and his calling experience, not his aim, decide how much is
	// guesswork; and his read of the other side and his style come into it - LsCallers)
	bool read = CallerRead();
	LsCaller cr;
	if (read)
	{
		CallerReady(team);
		cr = s_caller[Slot(team)].bot == caller ? s_caller[Slot(team)] : CallerOf(team);
		if (cr.bot != caller)
			read = false;
	}
	const LsRead &rd = s_read[Slot(team)];
	const Plan *from = Find(team, s.first);
	std::string bestWhy;
	for (const std::string &name : s.plan.finish)
	{
		Plan *p = Find(team, name);
		if (!p || p->name == s.plan.name)
			continue;
		float noise = RANDOM_FLOAT(0.0f, 0.8f) * (1.3f - (read ? cr.q : caller->LsSkill()));
		float score = noise + 0.2f * float(p->often);
		char parts[200];
		Q_snprintf(parts, sizeof(parts), "guess:%.2f,often:%.2f", noise, 0.2f * float(p->often));
		std::string why = parts;
		if (p->site >= 0)
		{
			const Vector c = TheCSBots()->GetZone(p->site)->m_center;
			float known = 0.0f, walk = 0.0f;
			for (int i = 0; i < n; i++)
			{
				if (bots[i]->GetTimeSinceLastSawEnemy() < 30.0f && (bots[i]->GetLastKnownEnemyPosition() - c).IsLengthLessThan(1500.0f))
					known += 1.0f;
				walk += float((bots[i]->pev->origin - c).Length2D()) / float(n);
			}
			// (Ts: away from where they're known to be, and where mates died; CTs: to it)
			for (const Vector &d : s.deathSpots)
				if ((d - c).IsLengthLessThan(1300.0f))
					known += 1.5f;
			// (enemies down there: fewer left to hold it)
			if (team == TERRORIST)
				for (const Vector &d : s_side[1].deathSpots)
					if ((d - c).IsLengthLessThan(1300.0f))
						known -= 1.0f;
			score += (team == TERRORIST ? -0.8f : 0.8f) * known - walk / 4000.0f;
			Q_snprintf(parts, sizeof(parts), ",known:%.2f,walk:%.2f", (team == TERRORIST ? -0.8f : 0.8f) * known, -walk / 4000.0f);
			why += parts;
			if (read && rd.rounds >= 2 && rd.zones >= 2 && p->site < rd.zones)
			{
				int other = ReadOther(rd, p->site, rd.found);
				float add = 0.0f;
				if (team == TERRORIST)
				{
					// (the read of the half: away from a stack; from a fake or a show toward it, the other site)
					float d = rd.found[p->site] - rd.found[other];
					add -= 0.35f * cr.q * clamp(d, -2.0f, 2.0f);
					if (from && from->site >= 0 && from->site != p->site && from->site == other && d <= -0.9f)
						add += 0.4f * cr.q * (0.5f + cr.creative);
					// (a creative one likes to switch it up; an aggressive one goes the fast way)
					if (from && from->site >= 0 && from->site != p->site)
						add += 0.2f * cr.creative;
					add += 0.15f * (cr.aggr - cr.care) * p->pace;
				}
				else
				{
					// (CTs: toward a site lost twice in a row)
					if (s_opp[1].lostRow[p->site] >= 2)
						add += 0.3f * cr.q;
				}
				score += add;
				Q_snprintf(parts, sizeof(parts), ",read:%.2f", add);
				why += parts;
			}
		}
		if (score > bestScore)
		{
			bestScore = score;
			best = p;
			bestWhy = why;
		}
	}
	if (!best)
	{
		s.plan.finish.clear();
		return;
	}
	Plan to = *best;
	Note("finish team=%s from=\"%s\" to=\"%s\" caller=\"%s\" time=%.1f q=%.2f why=%s", TeamName(team), s.plan.name.c_str(), to.name.c_str(),
		STRING(caller->pev->netname), RoundTime(), read ? cr.q : caller->LsSkill(), bestWhy.c_str());
	Start(team, to, "finish", true);
	Assign(team, true);
}

// The rest of the round by another plan
bool P::SwitchTo(int team, const std::string &name, const char *why)
{
	Side &s = s_side[Slot(team)];
	Plan *p = Find(team, name);
	if (!p || p->name == s.plan.name)
		return false;
	// (never back to a plan this round has run, and only so many switches a round: a loop through elses or ifs,
	// whatever the file says, can't reset the side every step - STAB BR-3)
	if (s.switches >= MAX_SWITCHES || std::find(s.used.begin(), s.used.end(), Plain(p->name.c_str())) != s.used.end())
	{
		Note("switch-refused team=%s from=\"%s\" to=\"%s\" why=%s switches=%d time=%.1f", TeamName(team), s.plan.name.c_str(), p->name.c_str(), why,
			s.switches, RoundTime());
		return false;
	}
	s.switches++;
	Plan to = *p;
	Note("switch team=%s from=\"%s\" to=\"%s\" why=%s time=%.1f", TeamName(team), s.plan.name.c_str(), to.name.c_str(), why, RoundTime());
	Start(team, to, why, true);
	Assign(team, true);
	return true;
}

// Something found out that the plan has an answer to
bool P::Ifs(int team, CCSBot **bots, int n)
{
	Side &s = s_side[Slot(team)];
	const float about = 900.0f;
	for (If &c : s.plan.ifs)
	{
		if (c.done)
			continue;
		bool yes = false;
		auto near_ = [&](const Vector &v) { return !c.placed || (v - c.at).IsLengthLessThan(about); };
		switch (c.kind)
		{
		case IF_AWP:
		case IF_CONTACT:
			for (int i = 0; i < n && !yes; i++)
			{
				CBasePlayer *e = bots[i]->IsEnemyVisible() ? bots[i]->GetEnemy() : nullptr;
				yes = e && near_(e->pev->origin) && (c.kind == IF_CONTACT || LsGunClass(e) == LSG_SNIPER);
			}
			break;
		case IF_DIED:
		case IF_KILLS:
		{
			int k = 0;
			for (const Vector &v : s_side[c.kind == IF_DIED ? Slot(team) : 1 - Slot(team)].deathSpots)
				k += near_(v) ? 1 : 0;
			yes = float(k) >= c.n;
			break;
		}
		case IF_QUIET:
			yes = RoundTime() >= c.n && s.contactAt < 0.0f;
			break;
		}
		if (!yes)
			continue;
		c.done = true;
		if (SwitchTo(team, c.name, (std::string("if ") + s_ifName[c.kind]).c_str()))
			return true;
	}
	return false;
}

void P::SideStep(int team)
{
	Side &s = s_side[Slot(team)];
	if (!s.on)
		return;
	if (cv_bot_ls_plans.value <= 0.0f && !s_simLeft && s.why != "forced")
	{
		Drop(team, "turned off");
		return;
	}
	if (CSGameRules()->IsFreezePeriod())
		return;
	if (!s.assigned)
		Assign(team, false);
	// did each person do the part they were given? Yes as soon as they're on it (OnTheWay: at its end or a hold,
	// or on its way - a long part's first stops are where it waits); no only when they had 20 s from the call,
	// alive, and weren't. A call a newer one took over before then (a CT rotation, for a part that doesn't stay)
	// isn't judged, nor one whose person died first, nor one that came too late in the round
	for (int k = 0; k < LS_PEOPLE; k++)
	{
		int g = s.you[k];
		if (g < 0 || s.youDone[k] || g >= (int)s.plan.groups.size() || s.plan.groups[g].stops.empty())
			continue;
		const Group &gr = s.plan.groups[g];
		float since = gpGlobals->time - s.youAt[k];
		if (team == CT && s.rotated && !gr.stays && (s.rotSite < 0 || gr.site != s.rotSite))
		{
			s.youDone[k] = true;
			Note("you overtaken team=%s slot=%d (a rotation after %.0f s)", TeamName(team), k, since);
			continue;
		}
		if (since < 2.0f)
			continue;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!OnTeam(p, team) || (p->IsBot() && cv_bot_ls_people_bots.value <= 0.0f) || Uid(p) != s.youUid[k])
				continue;
			bool on = OnTheWay(p->pev->origin, s.youFrom[k], gr);
			if (!on && since <= 20.0f)
				break;
			s.youWent[k] = on ? 1 : 0;
			s.youDone[k] = true;
			Note("you went=%d team=%s dist=%.0f after=%.0f slot=%d", s.youWent[k], TeamName(team), float((p->pev->origin - gr.stops.back().at).Length2D()), since, k);
			char out[96];
			Q_snprintf(out, sizeof(out), "%d %d %s %d", s.youSerial[k], g, s.youPlace[k].empty() ? "-" : s.youPlace[k].c_str(), s.youWent[k]);
			LsYouSet(team, k, out);
		}
	}
	int alive = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
		if (OnTeam(UTIL_PlayerByIndex(i), team))
			alive++;
	if (TheCSBots()->IsRoundOver())
		return;
	float now = gpGlobals->time;
	if (ModeKind(team) == MK_LAYER)
	{
		Join(team);
		return;
	}
	if (ModeKind(team) == MK_POSTS)
	{
		Join(team);
		Meetings(team);
		PassOn(team);
		return;
	}
	// (they've met the other side)
	CCSBot *bots[MAX_CLIENTS];
	int n = Members(team, bots, MAX_CLIENTS);
	for (int i = 0; i < n; i++)
		if (bots[i]->IsEnemyVisible() || bots[i]->GetTimeSinceAttacked() < 1.0f)
			s.contactAt = now;
	if (s.post)
	{
		// (after the plant: till a defuse, or till they've met and go)
		if (!TheCSBots()->IsBombPlanted() || TheCSBots()->GetBombDefuser() || (team == CT && (s.meets > 0 || TheCSBots()->GetBombTimeLeft() < 24.0f)))
			Drop(team, "after the plant: on to it");
		else
			Meetings(team);
		return;
	}
	// (a dropped bomb: one fetches it; nobody has in ten seconds, it's over)
	bool loose = team == TERRORIST && RoundTime() > 1.0f && TheCSBots()->GetLooseBomb() && !LsBombGiftHeld();
	s.looseAt = !loose ? -1.0f : s.looseAt < 0.0f ? now : s.looseAt;
	if (TheCSBots()->IsBombPlanted())
	{
		if (!Post(team))
			Drop(team, "planted");
	}
	// (CTs keep their setup with two or more left: holding their spots, trading, and once the bomb's down
	// meeting at the plan's posts to take it back together - not each on its own from wherever it was)
	else if (alive * 2 < s.startAlive && !(team == CT && alive >= 2 && ModeKind(team) == MK_NORMAL && cv_bot_ls_plan_cthold.value > 0.0f))
		Drop(team, "half down");
	// (the only Ts left are people nobody's seen or heard in a while - one afk at his spawn: holding the setup
	// for the rest of the clock is five minutes of nothing; they go looking - LsStalemateTick)
	else if (team == CT && ModeKind(team) == MK_NORMAL && LsQuietPeopleLeft(15.0f))
		Drop(team, "the last Ts quiet");
	else if (loose && now - s.looseAt > 10.0f)
		Drop(team, "bomb dropped");
	else if (team == TERRORIST && LsTimeLeft() < 35.0f)
		Drop(team, "time short");
	if (!s.on || s.post)
		return;
	if (s.plan.deadline > 0.0f && RoundTime() > s.plan.deadline)
	{
		// (gone by with some of them not on their way in yet)
		bool going = true;
		for (int i = 0; i < n; i++)
		{
			Bot *b = Of(bots[i]);
			if (b && b->phase < PH_DONE && b->stop + 1 < (int)s.plan.groups[b->group].stops.size())
				going = false;
		}
		s.plan.deadline = going ? s.plan.deadline : 0.0f;
		// (a switch it may not make - back to a plan it ran, or past the round's switches - finishes or drops)
		Plan *o = s.plan.other.empty() ? nullptr : Find(team, s.plan.other);
		if (!going && o && SwitchTo(team, s.plan.other, "deadline"))
			return;
		if (!going && s.plan.finish.empty())
		{
			Drop(team, "deadline");
			return;
		}
		if (!going)
		{
			Finish(team, true);
			return;
		}
	}
	if (Ifs(team, bots, n))
		return;
	Balance(team);
	PassOn(team);
	if (team == CT)
		Rotate(bots, n);
	Meetings(team);
	Finish(team);
}

void P::NewRound()
{
	// (a restart ends a round with nobody winning - sv_restart, the engine's "Game Commencing" - or not at all)
	bool restarted = !s_ended || s_endedBy == 0;
	if (!s_ended)
		EndRound(0);
	for (int k = 0; k < 2; k++)
	{
		// (the plan the round began with, dropped since or not)
		s_keepPlan[k] = restarted ? s_side[k].first : std::string();
		for (int j = 0; j < LS_PEOPLE; j++)
			s_keepYou[k][j] = restarted && !s_side[k].first.empty() ? s_side[k].you[j] : -1;
	}
	s_round = LsRoundSerial();
	s_beganAt = gpGlobals->time;
	s_picked = false;
	// (the teams swapped sides - a half with no pistol round to mark it, a sim's swap: each side's read of the other
	// starts over, it's someone else now)
	{
		static std::vector<int> s_wasT;
		std::vector<int> nowT;
		int same = 0;
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!p || FNullEnt(p->edict()) || p->m_iTeam != TERRORIST)
				continue;
			nowT.push_back(Uid(p));
			same += std::find(s_wasT.begin(), s_wasT.end(), Uid(p)) != s_wasT.end() ? 1 : 0;
		}
		if (s_wasT.size() >= 2 && nowT.size() >= 2 && same * 2 < (int)nowT.size())
		{
			OppReset(0);
			OppReset(1);
			Note("read-reset (the sides swapped: %d of %d Ts were Ts last round)", same, (int)nowT.size());
		}
		s_wasT = nowT;
	}
	// (each bot once a map, for the record: who it is - a sim's numbers by skill and style)
	static std::vector<int> s_told;
	static int s_toldFor = -1;
	if (s_toldFor != s_navLoads)
	{
		s_told.clear();
		s_toldFor = s_navLoads;
	}
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsBot() || FNullEnt(p->edict()) || (p->m_iTeam != CT && p->m_iTeam != TERRORIST))
			continue;
		int uid = Uid(p);
		if (std::find(s_told.begin(), s_told.end(), uid) != s_told.end())
			continue;
		s_told.push_back(uid);
		CCSBot *b = static_cast<CCSBot *>(p);
		Note("who bot=\"%s\" skill=%.2f aggro=%.2f team=%.2f style=%d util=%.2f", STRING(p->pev->netname), b->LsSkill(), b->LsAggro(), b->LsTeamwork(), b->LsStyle(), b->LsUtility());
	}
	s_ended = false;
	s_planted = -1;
	s_plantedAt = -1.0f;
	for (int k = 0; k < 2; k++)
	{
		if (s_side[k].on || (k ? cv_ls_plan_ct : cv_ls_plan_t).string[0])
			Publish(k, "", false);
		s_side[k] = Side();
	}
	TrailBump();
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_bots[i] = Bot();
	Load();
	LoadKnows();
	if (s_simWait)
		s_simWait = false;
}

static std::string Json(const P::Side &s)
{
	if (s.first.empty())
		return "null";
	char buf[200];
	std::string out = "{\"plan\":\"" + s.first + "\"";
	if (s.plan.name != s.first)
		out += ",\"finish\":\"" + s.plan.name + "\"";
	out += ",\"why\":\"" + s.why + "\",\"sync\":[";
	for (size_t i = 0; i < s.syncs.size(); i++)
	{
		Q_snprintf(buf, sizeof(buf), "%s%.1f", i ? "," : "", s.syncs[i]);
		out += buf;
	}
	Q_snprintf(buf, sizeof(buf), "],\"throws\":%d,\"missed\":%d,\"deaths\":%d", s.throws, s.missed, s.deaths);
	out += buf;
	if (s.you[0] >= 0)
	{
		Q_snprintf(buf, sizeof(buf), ",\"you\":{\"group\":%d,\"place\":\"%s\",\"went\":%d}", s.you[0], s.youPlace[0].c_str(), s.youWent[0]);
		out += buf;
	}
	// (co-op: every bot_ls_people slot, [group, place, went], -1 for one not given a group)
	if (cv_bot_ls_people.string[0])
	{
		out += ",\"yous\":[";
		for (int k = 0; k < LS_PEOPLE; k++)
		{
			Q_snprintf(buf, sizeof(buf), "%s[%d,\"%s\",%d]", k ? "," : "", s.you[k], s.you[k] >= 0 ? s.youPlace[k].c_str() : "", s.youWent[k]);
			out += buf;
		}
		out += "]";
	}
	if (s.died)
	{
		Q_snprintf(buf, sizeof(buf), ",\"first_death\":[%.0f,%.0f,%.0f],\"first_death_at\":%.1f", s.deathAt.x, s.deathAt.y, s.deathAt.z, s.deathTime);
		out += buf;
	}
	if (!s.drop.empty())
	{
		Q_snprintf(buf, sizeof(buf), ",\"drop\":\"%s\",\"drop_at\":%.1f,\"drop_spot\":[%.0f,%.0f,%.0f]", s.drop.c_str(), s.dropTime, s.dropAt.x, s.dropAt.y, s.dropAt.z);
		out += buf;
	}
	// (the caller's pick: who, his read, his style, why, a poor call; and what this side found at each site)
	if (s.callQ >= 0.0f)
	{
		Q_snprintf(buf, sizeof(buf), ",\"caller\":\"%s\",\"q\":%.2f,\"style\":\"%s\",\"bad\":\"%s\",\"call\":\"", s.caller.c_str(), s.callQ, s.callStyle.c_str(), s.callBad.c_str());
		out += buf + s.callWhy + "\"";
	}
	auto pop = [](unsigned int v) { int n = 0; for (; v; v &= v - 1) n++; return n; };
	Q_snprintf(buf, sizeof(buf), ",\"seen\":[%d,%d],\"contact\":%.1f", pop(s.seen[0]), pop(s.seen[1]), s.firstContact);
	out += buf;
	return out + "}";
}

// The round's over (winner 0: nobody, a restart or a draw)
void P::EndRound(int winner)
{
	if (s_ended)
		return;
	s_ended = true;
	s_endedBy = winner;
	if (winner)
	{
		const Side &first = s_side[0].died && (!s_side[1].died || s_side[0].deathTime < s_side[1].deathTime) ? s_side[0] : s_side[1];
		s_fought[2] = s_fought[1];
		s_fought[1] = s_fought[0];
		s_fought[0] = s_planted >= 0 ? s_planted : first.died ? NearSite(first.deathAt, 1500.0f) : -1;
		OppRound(winner);
	}
	for (int k = 0; k < 2; k++)
	{
		const Side &s = s_side[k];
		if (s.first.empty())
			continue;
		char rec[96];
		Q_snprintf(rec, sizeof(rec), "%d %d %d %d %d", ++s_recSerial, (int)s.syncs.size() - s.timeouts, s.timeouts, s.throws, s.missed);
		CVAR_SET_STRING(k ? "ls_plan_rec_ct" : "ls_plan_rec_t", rec);
	}
	for (int k = 0; k < 2; k++)
	{
		Side &s = s_side[k];
		Memory &m = s_mem[k];
		if (!winner)
			continue;
		m.won = winner == TeamOf(k);
		m.losses = m.won ? 0 : m.losses + 1;
		if (s.first.empty())
			continue;
		Result *r = nullptr;
		for (Result &x : s_results)
			if (x.team == TeamOf(k) && x.name == s.first)
				r = &x;
		if (!r)
		{
			s_results.push_back({ s.first, TeamOf(k), 0, 0, 0, 0, false });
			r = &s_results.back();
		}
		r->wonLast = m.won;
		r->uses++;
		if (!s_simLeft)
		{
			char done[96];
			Q_snprintf(done, sizeof(done), "%d %d %s", ++s_evSerial, m.won ? 1 : 0, s.first.c_str());
			CVAR_SET_STRING(k ? "ls_plan_done_ct" : "ls_plan_done_t", done);
		}
		r->won += m.won ? 1 : 0;
		r->lost += m.won ? 0 : 1;
		r->lostRow = m.won ? 0 : r->lostRow + 1;
	}
	bool sim = s_simLeft > 0 && !s_simWait && winner;
	if (sim || !s_side[0].first.empty() || !s_side[1].first.empty())
	{
		char head[200];
		if (sim)
		{
			s_simDone++;
			s_simWins[winner == CT ? 1 : 0]++;
			s_simLeft--;
		}
		Q_snprintf(head, sizeof(head), "{\"round\":%d,\"map\":\"%s\",\"winner\":\"%s\",\"secs\":%.1f,\"planted\":%d,\"t\":",
			sim ? s_simDone : s_round, s_map, winner == CT ? "ct" : winner == TERRORIST ? "t" : "none", RoundTime(), s_planted);
		std::string j = std::string(head) + Json(s_side[0]) + ",\"ct\":" + Json(s_side[1]) + "}";
		if (sim)
			SimPrint("LS_PLANSIM", j);
		else
			UTIL_LogPrintf("LS_PLANROUND %s\n", j.c_str());
		if (sim && s_simLeft <= 0)
		{
			SimPrint("LS_PLANSIM_END", UTIL_VarArgs("{\"rounds\":%d,\"t\":%d,\"ct\":%d}", s_simDone, s_simWins[0], s_simWins[1]));
			s_mem[0].force = s_mem[1].force = 0;
			s_simLeft = 0;
			Answer("sim done %d %d %d", s_simDone, s_simWins[0], s_simWins[1]);
		}
	}
	for (int k = 0; k < 2; k++)
		s_side[k].on = false;
}

// Where the grenades in the air go off
void P::Flights()
{
	int flying = 0;
	for (int i = 1; i <= MAX_CLIENTS; i++)
	{
		Thrown &t = s_thrown[i];
		if (!t.flying)
			continue;
		CBaseEntity *e = t.ent;
		// (the clock checks first: a throw from before a map change never has its handle followed)
		bool gone = gpGlobals->time < t.time || gpGlobals->time - t.time > 12.0f || !e || (e->pev->effects & EF_NODRAW) || (e->pev->flags & FL_KILLME);
		// (practice: the exact point it went off, from the grenade's own detonation)
		if (t.popped)
			gone = true;
		if (!gone)
		{
			t.pos = e->pev->origin;
			// (a smoke: where it went off - the game kicks it up and away then, but the cloud stays
			// where it popped)
			CGrenade *g = static_cast<CGrenade *>(e);
			if (t.kind == WEAPON_SMOKEGRENADE && g->m_bDetonated)
			{
				t.pos = g->m_vSmokeDetonate;
				gone = true;
			}
			else
				gone = t.kind == WEAPON_SMOKEGRENADE ? (gpGlobals->time > e->pev->dmgtime + 0.2f && e->pev->velocity.IsLengthLessThan(1.0f))
					: gpGlobals->time >= e->pev->dmgtime + 0.05f;
		}
		if (!gone)
		{
			flying++;
			continue;
		}
		t.flying = false;
		t.landed = true;
		t.landedAt = gpGlobals->time;
		CBasePlayer *by = UTIL_PlayerByIndex(i);
		if (t.kind == WEAPON_SMOKEGRENADE && by && (by->m_iTeam == CT || by->m_iTeam == TERRORIST))
			s_side[Slot(by->m_iTeam)].smokeAt = gpGlobals->time;
		if (t.planned)
			Note("landed who=%d kind=%s saved=%d how=%s away=%.1f err=%.1f at=%.0f,%.0f,%.0f off=%.0f", i, NadeName(t.kind), t.saved, s_howName[t.how], t.away, t.err,
				t.pos.x, t.pos.y, t.pos.z, float((t.pos - t.want).Length()));
	}
	s_flying = flying;
}

// Another map: everything from the last one goes (asked by the commands too, which can come before the first
// bot's here)
void P::NewMap()
{
	if (Q_strcmp(s_map, STRING(gpGlobals->mapname)) != 0)
	{
		Q_strlcpy(s_map, STRING(gpGlobals->mapname));
		s_noWay.clear();
		s_hash = 0;
		s_navLoads = -1;
		s_round = -1;
		s_nextStep = 0.0f;
		s_ended = true;
		s_simLeft = 0;
		s_fought[0] = s_fought[1] = s_fought[2] = -1;
		OppReset(0);
		OppReset(1);
		s_callRound[0] = s_callRound[1] = -1;
		s_flying = 0;
		s_plans.clear();
		s_throws.clear();
		s_lib.clear();
		s_libHash = 0;
		s_results.clear();
		for (int k = 0; k < 2; k++)
		{
			s_book[k] = Book();
			s_side[k] = Side();
			s_mem[k] = Memory();
		}
		for (int i = 0; i <= MAX_CLIENTS; i++)
		{
			s_bots[i] = Bot();
			s_thrown[i] = Thrown();
		}
	}
}

// What each side sees of the other at the sites before the plant (the first minute), plan or no plan: for its
// caller's read of them (LsCallers)
static void Observe()
{
	if (!TheCSBots() || TheCSBots()->IsRoundOver() || CSGameRules()->IsFreezePeriod() || TheCSBots()->GetScenario() != CCSBotManager::SCENARIO_DEFUSE_BOMB)
		return;
	float t = P::RoundTime();
	bool early = !TheCSBots()->IsBombPlanted() && t < 60.0f;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || !p->IsBot() || !p->IsAlive() || (p->m_iTeam != CT && p->m_iTeam != TERRORIST))
			continue;
		CCSBot *me = static_cast<CCSBot *>(p);
		if (!me->IsEnemyVisible())
			continue;
		CBasePlayer *e = me->GetEnemy();
		if (!e || !e->IsPlayer())
			continue;
		P::Side &s = s_side[P::Slot(p->m_iTeam)];
		if (s.firstContact < 0.0f)
			s.firstContact = t;
		if (!early)
			continue;
		int z = NearSite(e->pev->origin, 1400.0f);
		if (z >= 0 && z < SITES)
			s.seen[z] |= 1u << (e->entindex() & 31);
	}
}

void P::Step()
{
	if (!gpGlobals->mapname || !TheCSBots() || !CSGameRules())
		return;
	float now = gpGlobals->time;
	NewMap();
	if (s_flying)
		Flights();
	if (s_nextStep > now + 1.0f)
		s_nextStep = 0.0f;
	if (now < s_nextStep || TheNavAreaList.empty())
		return;
	s_nextStep = now + 0.2f;
	if (s_round != LsRoundSerial())
		NewRound();
	if (s_plans.empty())
		return;
	if (!s_picked && now - s_beganAt > 0.3f)
	{
		s_picked = true;
		for (int k = 0; k < 2; k++)
			if (!s_side[k].on)
				Pick(TeamOf(k));
	}
	if (!s_picked)
		return;
	Observe();
	for (int k = 0; k < 2; k++)
		SideStep(TeamOf(k));
}

// ---- one bot -------------------------------------------------------------------------------

// a spot at the stop for each of the group: the first right on it, the others round it
Vector P::Spread(const Vector &at, int slot)
{
	Vector base = OnNav(at);
	if (slot == 0)
		return base;
	for (int k = 0; k < 6; k++)
	{
		float a = RANDOM_FLOAT(0.0f, 2.0f * float(M_PI)), r = RANDOM_FLOAT(50.0f, 140.0f);
		Vector p = base + Vector(cosf(a) * r, sinf(a) * r, 16.0f);
		CNavArea *area = TheNavAreaGrid.GetNavArea(&p);
		if (!area || (area->GetAttributes() & NAV_JUMP))
			continue;
		p.z = area->GetZ(&p);
		if (Q_fabs(p.z - base.z) > 48.0f)
			continue;
		TraceResult tr;
		UTIL_TraceLine(base + Vector(0, 0, 40.0f), p + Vector(0, 0, 40.0f), ignore_monsters, nullptr, &tr);
		if (tr.flFraction >= 1.0f)
			return p;
	}
	return base;
}

void P::Out(CCSBot *me, Bot *b, const char *why)
{
	if (b->sv != SV_NONE)
		ThrowEnd(me, b, "out");
	b->phase = PH_OUT;
	Note("out team=%s bot=\"%s\" why=\"%s\" time=%.1f", TeamName(me->m_iTeam), STRING(me->pev->netname), why, RoundTime());
}

// A mode's own way of sending a bot somewhere and keeping it there: a goal, which its fights, revives and
// errands come before (it runs out by itself, and is given again while the plan's on)
static bool PostGoal(CCSBot *me, P::Bot *b, bool hold)
{
	if (ModeKind() != MK_POSTS)
		return false;
	me->LsModeSetGoal(hold ? LS_GOAL_DEFEND : LS_GOAL_HOLD, b->dest, hold ? 140.0f : 96.0f, 0, 58, 8.0f, 0.2f);
	LsModeWake();
	b->stamp = -1.0f;
	b->nextTry = gpGlobals->time + 4.0f;
	return true;
}

// (bot_ls_trace) its way to a stop against the shortest one: the places it goes through, and when it's a detour,
// what made the shortest one dear for it - the steps of that one its own path cost charged most for
static void LogWay(CCSBot *me, int group, int stop, const Vector &dest)
{
	int n = me->LsPathLength();
	if (n < 2)
		return;
	float len = 0.0f;
	std::string places;
	Place last = UNDEFINED_PLACE;
	for (int i = 0; i < n; i++)
	{
		if (i)
			len += float((me->LsPathPos(i) - me->LsPathPos(i - 1)).Length());
		CNavArea *a = me->LsPathArea(i);
		Place pl = a ? a->GetPlace() : UNDEFINED_PLACE;
		if (pl != UNDEFINED_PLACE && pl != last)
		{
			const char *nm = LsPlaceName(pl);
			places += places.empty() ? "" : ">";
			places += nm ? nm : "?";
			last = pl;
		}
	}
	CNavArea *from = me->LsPathArea(0), *to = me->LsPathArea(n - 1);
	Vector goal = dest;
	ShortestPathCost sc;
	float shortest = -1.0f;
	std::string why;
	if (from && to && from != to && NavAreaBuildPath(from, to, &goal, sc))
	{
		std::vector<CNavArea *> way;
		for (CNavArea *a = to; a; a = a->GetParent())
			way.push_back(a);
		std::reverse(way.begin(), way.end());
		shortest = 0.0f;
		for (size_t i = 1; i < way.size(); i++)
			shortest += float((*way[i]->GetCenter() - *way[i - 1]->GetCenter()).Length());
		if (len > 1.25f * shortest + 200.0f)
		{
			// (each step of the shortest way on its own: what the bot's cost adds over the walk)
			PathCost pc(me, FASTEST_ROUTE, true);
			struct Step { float extra; CNavArea *a; };
			std::vector<Step> steps;
			for (size_t i = 1; i < way.size(); i++)
			{
				float keep = way[i - 1]->GetCostSoFar();
				way[i - 1]->SetCostSoFar(0.0f);
				float c = pc(way[i], way[i - 1], nullptr);
				way[i - 1]->SetCostSoFar(keep);
				float walk = float((*way[i]->GetCenter() - *way[i - 1]->GetCenter()).Length());
				steps.push_back({ c < 0.0f ? 1.0e6f : c - walk, way[i] });
			}
			std::sort(steps.begin(), steps.end(), [](const Step &x, const Step &y) { return x.extra > y.extra; });
			for (size_t i = 0; i < steps.size() && i < 3; i++)
			{
				const CNavArea *a = steps[i].a;
				char buf[160];
				Q_snprintf(buf, sizeof(buf), " %u@%.0f,%.0f+%.0f(%s%s%s%s%s friends=%d)", a->GetID(), a->GetCenter()->x, a->GetCenter()->y, steps[i].extra,
					me->LsBadArea(a) ? "bad " : "", LsHintAreaCost(a, me->m_iTeam) != 1.0f ? "hint " : "", (a->GetAttributes() & NAV_CROUCH) ? "crouch " : "",
					(a->GetAttributes() & NAV_JUMP) ? "jump " : "", LsOverFragile(a) ? "fragile " : "", a->GetPlayerCount(me->m_iTeam, me));
				why += buf;
			}
		}
	}
	UTIL_LogPrintf("LS_PLAN way team=%s bot=\"%s\" group=%d stop=%d len=%.0f shortest=%.0f places=%s%s%s\n", P::TeamName(me->m_iTeam), STRING(me->pev->netname),
		group, stop, len, shortest, places.c_str(), why.empty() ? "" : " dear:", why.c_str());
}

void P::SendGo(CCSBot *me, Bot *b)
{
	if (PostGoal(me, b, false))
		return;
	Side &s = s_side[Slot(me->m_iTeam)];
	const Group &g = s.plan.groups[b->group];
	bool last = b->stop + 1 >= (int)g.stops.size();
	// (a T's last leg into the site: the team's push, the same as their own)
	if (last && me->m_iTeam == TERRORIST && g.site >= 0 && g.stops[b->stop].act != PA_HOLD && s.plan.finish.empty()
		&& TheCSBots()->GetZone(g.site) == LsTSite())
		me->LsPlanPush(TheCSBots()->GetZone(g.site), b->dest);
	else if (me->GetTask() != CCSBot::SEEK_AND_DESTROY)
		me->SetTask(CCSBot::SEEK_AND_DESTROY);
	me->SetDisposition(CCSBot::ENGAGE_AND_INVESTIGATE);
	// (the plan's way between its stops is the shortest: not round the danger of where teammates died - through them)
	me->LsMoveToRoute(&b->dest, FASTEST_ROUTE);
	me->Run();
	b->stamp = me->GetStateTimestamp();
	// (its path lost - a teammate in the way as they all leave the spawn: off again straight away)
	b->nextTry = gpGlobals->time + 0.4f;
	me->LsWhy("plan: to its next stop");
}

void P::Next(CCSBot *me, Bot *b)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	const Group &g = s.plan.groups[b->group];
	if (b->stop + 1 >= (int)g.stops.size())
	{
		b->phase = PH_DONE;
		Note("done team=%s bot=\"%s\" group=%d time=%.1f", TeamName(me->m_iTeam), STRING(me->pev->netname), b->group, RoundTime());
		me->Idle();
		return;
	}
	b->stop++;
	b->holdSpot = false;
	b->phase = PH_GO;
	b->tries = 0;
	b->best = 1e9f;
	b->progAt = 0.0f;
	b->dest = Spread(g.stops[b->stop].at, b->slot);
	SendGo(me, b);
}

void P::Wait(CCSBot *me, Bot *b)
{
	if (PostGoal(me, b, true))
		return;
	me->SetTask(CCSBot::HOLD_POSITION);
	// (where it is: each came to a spot of its own)
	Vector here = OnNav(me->pev->origin);
	me->Hide(&here, 40.0f, true);
	me->SetDisposition(CCSBot::OPPORTUNITY_FIRE);
	b->stamp = me->GetStateTimestamp();
	b->nextTry = gpGlobals->time + 1.5f;
	me->LsWhy("plan: waiting for everyone");
}

// Holding a stop, its eyes on the way the other side comes
// A crossfire: two holding the same way in from spots 200-400 apart, each seeing the entry (the first place
// round the corner) from another angle (30 degrees at least) and seeing the other, so whoever comes round
// and shoots one is in the other's sight - the trade. The first there picks its spot with a partner's spot
// that goes with it, and keeps that one for the next of its group; one holding near it for another group
// is a partner too when this spot sees where that one looks. Near the stop is better. None: the stop
Vector P::CrossfireSpot(CCSBot *me, Bot *b, Stop &st)
{
	Vector stop = OnNav(st.at);
	if (!st.hasLook)
		return stop;
	const Vector eyeUp(0, 0, 54.0f);
	struct Mate { Vector at, look; bool same, seesMine; float chem; };
	std::vector<Mate> mates;
	int coming = 0;
	Side &side = s_side[Slot(me->m_iTeam)];
	TraceResult tr;
	auto clear = [&](const Vector &a, const Vector &z) {
		UTIL_TraceLine(a, z, ignore_monsters, ignore_glass, nullptr, &tr);
		return tr.flFraction >= 1.0f;
	};
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!p || p == me || !p->IsBot() || !p->IsAlive() || p->m_iTeam != me->m_iTeam)
			continue;
		const Bot *o = Of(static_cast<CCSBot *>(p));
		if (!o || o->phase == PH_DONE)
			continue;
		if (o->group == b->group && o->stop <= b->stop && !(o->stop == b->stop && o->holdSpot))
			coming++;
		else if (o->group == b->group && o->stop == b->stop && o->holdSpot)
			mates.push_back({ o->holdAt, st.look, true, true, PairChem(me, p) });
		else if (o->holdSpot && o->group < (int)side.plan.groups.size() && o->stop < (int)side.plan.groups[o->group].stops.size()
			&& (o->holdAt - stop).IsLengthLessThan(1000.0f))
		{
			const Stop &their = side.plan.groups[o->group].stops[o->stop];
			Mate m = { o->holdAt, their.hasLook ? their.look : o->holdAt + eyeUp, false, false, PairChem(me, p) };
			m.seesMine = clear(o->holdAt + eyeUp, st.look);
			mates.push_back(m);
		}
	}
	// the spots that see the way in
	std::vector<Vector> cand;
	auto add = [&](const Vector &at) {
		if ((at - stop).Length2D() > 450.0f || Q_fabs(at.z - stop.z) > 120.0f)
			return;
		for (const Vector &c : cand)
			if ((c - at).IsLengthLessThan(24.0f))
				return;
		if (clear(at + eyeUp, st.look))
			cand.push_back(at);
	};
	add(stop);
	for (HidingSpotList::iterator it = TheHidingSpotList.begin(); it != TheHidingSpotList.end(); it++)
		add(*(*it)->GetPosition());
	for (auto area : TheNavAreaList)
		if ((*area->GetCenter() - stop).Make2D().IsLengthLessThan(450.0f))
			add(*area->GetCenter());
	if (cand.empty())
		return stop;
	auto dir = [&](const Vector &from) {
		Vector2D d = (st.look - from).Make2D();
		d.NormalizeInPlace();
		return d;
	};
	// (a partner's spot for a first one: 200-400 off, another angle, in each other's sight)
	int traces = 0;
	auto pairFor = [&](const Vector &a, Vector *out) {
		Vector2D da = dir(a);
		float best = -1e9f;
		for (const Vector &c : cand)
		{
			float d = (c - a).Length2D();
			if (d < 200.0f || d > 400.0f || DotProduct(da, dir(c)) > 0.866f || traces > 1500)
				continue;
			float sc = -float((c - stop).Length2D());
			if (sc <= best)
				continue;
			traces++;
			if (!clear(a + eyeUp, c + eyeUp))
				continue;
			best = sc;
			*out = c;
		}
		return best > -1e8f;
	};
	Vector best = stop, bestPair;
	bool bestHasPair = false;
	float bestScore = -1e9f;
	for (const Vector &at : cand)
	{
		float fromStop = float((at - stop).Length2D());
		float score = -fromStop - 0.3f * float((at - st.look).Length2D()) + RANDOM_FLOAT(0.0f, 60.0f);
		Vector2D mine = dir(at);
		bool skip = false;
		for (const Mate &m : mates)
		{
			float d = (m.at - at).Length2D();
			if (d < 200.0f)
			{
				skip = true;
				break;
			}
			// (mates who know each other cover each other's angle a little more surely)
			float was = score;
			if (m.same)
			{
				if (DotProduct(mine, dir(m.at)) > 0.866f)
					score -= 400.0f;
				else if (d <= 400.0f)
					score += 350.0f;
				else if (d <= 600.0f)
					score += 120.0f;
				if (d <= 600.0f && clear(at + eyeUp, m.at + eyeUp))
					score += 100.0f;
			}
			else if (clear(at + eyeUp, m.look))
			{
				// (it sees where that one looks: whoever takes him on is in its sight)
				score += 150.0f;
				if (m.seesMine)
					score += 100.0f;
				if (d <= 400.0f)
					score += 100.0f;
			}
			if (score > was)
				score = was + (score - was) * (1.0f + 0.5f * m.chem);
		}
		if (skip)
			continue;
		// (the spot kept for it by the first of its group)
		if (st.hasPair && (st.pairAt - at).IsLengthLessThan(24.0f))
			score += 300.0f;
		Vector pair;
		bool hasPair = false;
		if (mates.empty() && coming > 0 && score + 350.0f > bestScore)
		{
			hasPair = pairFor(at, &pair);
			if (hasPair)
				score += 350.0f;
		}
		if (score > bestScore)
		{
			bestScore = score;
			best = at;
			bestHasPair = hasPair;
			bestPair = pair;
		}
	}
	if (bestHasPair)
	{
		st.hasPair = true;
		st.pairAt = bestPair;
	}
	Note("crossfire team=%s bot=\"%s\" group=%d spot=%.0f,%.0f,%.0f from_stop=%.0f mates=%d coming=%d pair=%d", TeamName(me->m_iTeam),
		STRING(me->pev->netname), b->group, best.x, best.y, best.z, float((best - stop).Length2D()), int(mates.size()), coming, bestHasPair ? 1 : 0);
	return best;
}

void P::Hold(CCSBot *me, Bot *b)
{
	if (PostGoal(me, b, true))
		return;
	Side &s = s_side[Slot(me->m_iTeam)];
	Stop &st = s.plan.groups[b->group].stops[b->stop];
	bool told = st.hasYaw && !st.foundYaw;
	if (!st.hasLook)
	{
		st.hasLook = true;
		Vector here = OnNav(st.at);
		const Vector *from = LsEnemySpawn(me->m_iTeam);
		CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&here);
		CNavArea *start = from ? TheNavAreaGrid.GetNearestNavArea(from) : nullptr;
		Vector look = from ? *from : here + Vector(100, 0, 0);
		ShortestPathCost cost;
		if (start && to && start != to && NavAreaBuildPath(start, to, &here, cost))
		{
			Vector eye = here + Vector(0, 0, 50.0f);
			int guard = 0;
			for (CNavArea *a = to->GetParent(); a && guard < 400; a = a->GetParent(), guard++)
			{
				Vector c = *a->GetCenter() + Vector(0, 0, 50.0f);
				TraceResult tr;
				UTIL_TraceLine(eye, c, ignore_monsters, ignore_glass, nullptr, &tr);
				if (tr.flFraction < 1.0f && (look - here).IsLengthGreaterThan(200.0f) && guard > 0)
					break;
				look = c;
			}
		}
		st.look = look;
		if (!st.hasYaw)
		{
			st.hasYaw = st.foundYaw = true;
			st.yaw = UTIL_VecToYaw(look - here);
		}
	}
	bool last = b->stop + 1 >= (int)s.plan.groups[b->group].stops.size();
	float secs = last ? clamp(LsTimeLeft() + 10.0f, 10.0f, 180.0f) : Q_max(2.0f, b->until - gpGlobals->time);
	bool bombCt = me->m_iTeam == CT && TheCSBots()->GetScenario() == CCSBotManager::SCENARIO_DEFUSE_BOMB;
	me->SetTask(bombCt ? CCSBot::GUARD_BOMB_ZONE : CCSBot::HOLD_POSITION);
	// (each a spot of its own that sees the way in, apart from the others' and at another angle onto it: a
	// crossfire - whoever comes round the corner is seen by two; the stop itself when the plan says how to look)
	if (!b->holdSpot)
	{
		b->holdSpot = true;
		b->holdAt = (b->slot == 0 && told) ? OnNav(st.at) : CrossfireSpot(me, b, st);
	}
	me->Hide(&b->holdAt, secs, true);
	me->SetDisposition(CCSBot::OPPORTUNITY_FIRE);
	b->stamp = me->GetStateTimestamp();
	b->nextTry = gpGlobals->time + 3.0f;
	me->LsWhy("plan: holding");
}

void P::Arrive(CCSBot *me, Bot *b)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	const Group &g = s.plan.groups[b->group];
	const Stop &st = g.stops[b->stop];
	float now = gpGlobals->time;
	bool last = b->stop + 1 >= (int)g.stops.size();
	Note("at team=%s bot=\"%s\" group=%d stop=%d time=%.1f", TeamName(me->m_iTeam), STRING(me->pev->netname), b->group, b->stop, RoundTime());
	b->hereAt = now;
	s.reached[b->group] = Q_max(s.reached[b->group], b->stop);
	if (!st.onContact)
		ClaimThrow(me, b);
	if (st.act == PA_WAIT && !last && !WaitOver(me, b))
	{
		b->phase = PH_WAIT;
		// (a newer player doesn't always think of it)
		float skill = me->LsSkill();
		float forget = (skill < 0.35f ? 0.5f : skill < 0.6f ? 0.12f : 0.0f) * (LsMatch() ? 0.4f : 1.0f);
		b->until = RANDOM_FLOAT(0.0f, 1.0f) < forget ? now + RANDOM_FLOAT(0.5f, 2.0f) : 0.0f;
		if (b->sv == SV_NONE || b->svOnGo)
			Wait(me, b);
		return;
	}
	bool hold = st.act == PA_HOLD || (last && !s.plan.finish.empty());
	// (the bomb's carrier doesn't sit on it at the end of the plan)
	if (hold && !(last && me->IsCarryingBomb() && s.plan.finish.empty()))
	{
		b->phase = PH_HOLD;
		b->until = now + (st.secs > 0.0f ? st.secs : 15.0f);
		b->tries = 0;
		if (b->sv == SV_NONE)
			Hold(me, b);
		return;
	}
	if (b->sv == SV_NONE)
		Next(me, b);
}

// Where someone at foe would first come into its sight on his way to it: along his shortest way here, the
// furthest bit it sees without a break from where it stands (him, when it sees him there already)
Vector P::AppearAt(CCSBot *me, const Vector &foe)
{
	Vector eye = me->pev->origin + me->pev->view_ofs;
	Vector foeEye = foe + Vector(0, 0, HalfHumanHeight);
	TraceResult tr;
	UTIL_TraceLine(eye, foeEye, ignore_monsters, ignore_glass, nullptr, &tr);
	if (tr.flFraction >= 1.0f)
		return foeEye;
	Vector here = me->pev->origin;
	Vector there = foe;
	CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&here);
	CNavArea *start = TheNavAreaGrid.GetNearestNavArea(&there);
	Vector look = foeEye;
	ShortestPathCost cost;
	if (start && to && start != to && NavAreaBuildPath(start, to, &here, cost))
	{
		int guard = 0;
		bool any = false;
		for (CNavArea *a = to->GetParent(); a && guard < 200; a = a->GetParent(), guard++)
		{
			Vector c = *a->GetCenter() + Vector(0, 0, HalfHumanHeight);
			UTIL_TraceLine(eye, c, ignore_monsters, ignore_glass, nullptr, &tr);
			if (tr.flFraction < 1.0f)
			{
				if (any)
					break;
				continue;
			}
			look = c;
			any = true;
		}
	}
	return look;
}

// A spot to peek him from, a short run away: it sees where he is from there, isn't out in front of the one he
// just shot (nor on the line he was shooting along: his crosshair's on it), the nearer the better
bool P::SwingSpot(CCSBot *me, const Vector &foe, const Vector &mate, float most, Vector *out)
{
	Vector foeEye = foe + Vector(0, 0, HalfHumanHeight);
	Vector2D shotLine = (mate - foe).Make2D();
	bool hasLine = shotLine.IsLengthGreaterThan(1.0f);
	if (hasLine)
		shotLine.NormalizeInPlace();
	float myDist = float((me->pev->origin - foe).Length2D());
	float bestCost = 1e9f;
	for (auto area : TheNavAreaList)
	{
		const Vector &c = *area->GetCenter();
		float run = float((c - me->pev->origin).Length2D());
		if (run > most || Q_fabs(c.z - me->pev->origin.z) > 100.0f || (area->GetAttributes() & (NAV_JUMP | NAV_CROUCH)))
			continue;
		float fromFoe = float((c - foe).Length2D());
		if (fromFoe < 250.0f)
			continue;
		float cost = run + 0.5f * Q_max(0.0f, myDist - fromFoe);
		if (hasLine)
		{
			Vector2D mine = (c - foe).Make2D();
			mine.NormalizeInPlace();
			if (DotProduct(mine, shotLine) > 0.9f)
				cost += 250.0f;
		}
		if (cost >= bestCost)
			continue;
		TraceResult tr;
		UTIL_TraceLine(c + Vector(0, 0, HalfHumanHeight), foeEye, ignore_monsters, ignore_glass, nullptr, &tr);
		if (tr.flFraction < 1.0f)
			continue;
		bestCost = cost;
		*out = c;
	}
	return bestCost < 1e8f;
}

// Its crosshair put there before it sees him: the better ones nearer the head (no wall-hack: the spot he was
// called at, or the corner he has to come round)
Vector P::PreAim(CCSBot *me, const Vector &at)
{
	float err = 6.0f + 40.0f * (1.0f - me->LsSkill());
	return at + Vector(RANDOM_FLOAT(-err, err), RANDOM_FLOAT(-err, err), RANDOM_FLOAT(-0.5f, 0.5f) * err);
}

// Something that comes before any plan
// A teammate on the plan just died: the ones close by and free trade him - the killer has just shown where he
// is. Each one's crosshair goes where he'll come into its sight; the bold peek him from a spot a short run
// away that sees where he is (from their own angle, not along the line he shot along), and the ones peeking
// the same man go together - the nearer leaving a moment later - so he can't take them one at a time. The
// careful and the far hold the corner he has to come round. A few seconds, then back to the plan
void P::Trade(CBasePlayer *victim, CBasePlayer *killer)
{
	// (not where a mode's own code moves the bots - Jailbreak's prisoners, Hide and Seek, Zombie Plague's
	// humans, Base Builder's builders: they fight its way)
	int kind = ModeKind(victim->m_iTeam);
	if (kind == MK_LAYER || kind == MK_NONE)
		return;
	float now = gpGlobals->time;
	if (victim->IsBot() && (victim->m_iTeam == TERRORIST || victim->m_iTeam == CT))
	{
		const Bot *vb = Of(static_cast<CCSBot *>(victim));
		Side &vs = s_side[Slot(victim->m_iTeam)];
		if (vb && vs.on && vb->phase > PH_NONE && vb->phase < PH_OUT && vb->group < (int)vs.plan.groups.size())
		{
			vs.lostAt[vb->group] = victim->pev->origin;
			vs.lostTime[vb->group] = now;
		}
	}
	CCSBot *swing[MAX_CLIENTS];
	float eta[MAX_CLIENTS];
	int swings = 0;
	Vector foe = killer->pev->origin;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *p = UTIL_PlayerByIndex(i);
		if (!OnTeam(p, victim->m_iTeam) || p == victim || !p->IsBot())
			continue;
		CCSBot *me = static_cast<CCSBot *>(p);
		Bot *b = Of(me);
		float d = float((me->pev->origin - victim->pev->origin).Length());
		// (mates who've played together a long time know where the other one is, and trade him a little more surely)
		float pc = PairChem(me, victim);
		if (d > 1100.0f || !me->IsAlive())
			continue;
		// (the ones near that don't: why, for the record)
		const char *no = !b ? "not on the plan" : b->phase >= PH_DONE ? "done" : me->IsAttacking() ? "fighting" : me->IsEnemyVisible() ? "sees one"
			: b->sv != SV_NONE ? "throwing" : nullptr;
		float skill = me->LsSkill();
		// (a newer one doesn't always take it in)
		// (a new face, who doesn't know where the other one plays, takes it in a little less often)
		if (!no && RANDOM_FLOAT(0.0f, 1.0f) > 0.45f + 0.5f * skill + 0.2f * Q_min(0.0f, pc))
			no = "missed it";
		if (no)
		{
			Note("trade team=%s bot=\"%s\" for=\"%s\" dist=%.0f no (%s)", TeamName(me->m_iTeam), STRING(me->pev->netname), STRING(victim->pev->netname), d, no);
			continue;
		}
		b->tradeUntil = now + RANDOM_FLOAT(3.0f, 4.5f);
		b->swingAt = 0.0f;
		int style = me->LsStyle();
		bool careful = style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER || me->LsAggro() < 0.35f;
		Vector corner = AppearAt(me, foe);
		Vector aim = PreAim(me, corner);
		me->ClearLookAt();
		me->SetLookAt("Loner-Strike: trading the angle", &aim, PRIORITY_HIGH, b->tradeUntil - now);
		me->SetDisposition(CCSBot::ENGAGE_AND_INVESTIGATE);
		Vector spot;
		bool peek = false;
		bool sees = (corner - (foe + Vector(0, 0, HalfHumanHeight))).IsLengthLessThan(1.0f);
		// (a run of up to about two seconds; a careful one only a step out)
		float most = careful ? 180.0f : 450.0f;
		if (!sees && SwingSpot(me, foe, victim->pev->origin, most, &spot))
		{
			b->swingTo = spot;
			b->swingLook = PreAim(me, foe + Vector(0, 0, HalfHumanHeight));
			peek = true;
			swing[swings] = me;
			eta[swings++] = float((spot - me->pev->origin).Length2D()) / 240.0f;
			me->LsWhy("plan: trading (a peek)");
		}
		else
		{
			// (it holds the corner: one at its spot stays there; one on its way goes on, eyes on it)
			if (b->phase == PH_HOLD || b->phase == PH_WAIT)
			{
				Vector here = me->pev->origin;
				me->Hide(&here, b->tradeUntil - now, true);
			}
			else
				b->tradeUntil = 0.0f;
			me->LsWhy("plan: trading (the angle)");
		}
		b->stamp = -1.0f;
		Note("trade team=%s bot=\"%s\" for=\"%s\" dist=%.0f %s", TeamName(me->m_iTeam), STRING(me->pev->netname), STRING(victim->pev->netname), d,
			peek ? "peek" : sees ? "sees" : "hold");
	}
	// (the ones peeking him go together: the nearer waits for the further, up to a second)
	float far = 0.0f;
	for (int k = 0; k < swings; k++)
		far = Q_max(far, eta[k]);
	for (int k = 0; k < swings; k++)
	{
		Bot *b = Of(swing[k]);
		b->swingAt = now + Q_min(1.0f, far - eta[k]) + RANDOM_FLOAT(0.0f, 0.15f) + Q_max(0.0f, 0.3f * (1.0f - swing[k]->LsSkill()) - 0.25f * PairChem(swing[k], victim));
		b->tradeUntil = Q_max(b->tradeUntil, b->swingAt + eta[k] + 2.0f);
		Vector here = swing[k]->pev->origin;
		swing[k]->Hide(&here, b->swingAt - now + 0.1f, true);
	}
}

// The peek, when it's time
static void LsSwingTick(CCSBot *me, P::Bot *b)
{
	float now = gpGlobals->time;
	if (b->swingAt <= 0.0f || now < b->swingAt)
		return;
	b->swingAt = 0.0f;
	if (me->IsAttacking() || me->IsEnemyVisible())
		return;
	me->ClearLookAt();
	me->SetLookAt("Loner-Strike: the peek", &b->swingLook, PRIORITY_HIGH, Q_max(1.0f, b->tradeUntil - now));
	me->SetTask(CCSBot::SEEK_AND_DESTROY);
	me->SetDisposition(CCSBot::ENGAGE_AND_INVESTIGATE);
	me->LsMoveToRoute(&b->swingTo, FASTEST_ROUTE);
	me->Run();
	b->stamp = -1.0f;
}

bool P::Busy(CCSBot *me)
{
	float now = gpGlobals->time;
	// (trading a teammate)
	if (const Bot *b = Of(me))
		if (now < b->tradeUntil)
			return true;
	// (something a plugin or a mode has it doing)
	if (me->LsModeGoalNow() && ModeKind() != MK_POSTS)
		return true;
	if (me->IsAttacking() || me->IsEnemyVisible() || me->IsBlind() || me->IsOnLadder() || me->IsUsingLadder() || me->IsBuying()
		|| me->IsEscapingFromBomb() || me->IsDefusingBomb() || me->GetHostageEscortCount() > 0
		|| me->m_state == &me->m_plantBombState || me->m_state == &me->m_fetchBombState)
		return true;
	if (me->GetTimeSinceLastSawEnemy() < 3.0f || me->GetTimeSinceAttacked() < 3.0f)
		return true;
	// (gone to help a teammate, taking cover, seeing to a noise: for a moment)
	if (now - me->m_lsTradeAt < 4.0f && now >= me->m_lsTradeAt)
		return true;
	if (me->m_state == &me->m_investigateNoiseState && now - me->GetStateTimestamp() < 5.0f)
		return true;
	return false;
}

// What the plan has it doing now (true: that's what it's doing; false: something else comes first)
bool P::Drive(CCSBot *me, Bot *b)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	float now = gpGlobals->time;
	if (b->phase >= PH_DONE || b->phase == PH_NONE)
		return false;
	if (b->swingAt > 0.0f)
		LsSwingTick(me, b);
	if (Busy(me))
	{
		b->progAt = now;
		if (b->sv != SV_NONE && !(b->svOnGo && b->sv == SV_WALK))
			ThrowEnd(me, b, "a fight");
		return false;
	}
	const Group &g = s.plan.groups[b->group];
	const Stop &st = g.stops[b->stop];
	bool mine = b->stamp >= 0.0f && me->GetStateTimestamp() == b->stamp;
	// (in cover on its own account after a fight: left there a while)
	if (!mine && me->IsHiding() && Q_min(me->GetTimeSinceLastSawEnemy(), me->GetTimeSinceAttacked()) < 9.0f)
		return false;
	if (b->sv != SV_NONE && ThrowTick(me, b))
		return true;
	switch (b->phase)
	{
	case PH_GO:
	{
		if (now < b->startAt)
		{
			me->ResetStuckMonitor();
			return true;
		}
		Vector to = b->dest - me->pev->origin;
		float d = float(to.Length2D());
		if (d < 110.0f && Q_fabs(to.z) < 90.0f)
		{
			Arrive(me, b);
			return true;
		}
		// (the carrier's in the site: that'll do)
		if (b->stop + 1 >= (int)g.stops.size() && me->IsCarryingBomb() && me->IsAtBombsite() && g.site >= 0)
		{
			Next(me, b);
			return true;
		}
		if (b->progAt <= 0.0f || d < b->best - 100.0f)
		{
			b->best = d;
			b->progAt = now;
		}
		if (!(mine && me->IsMovingTo()) && now >= b->nextTry)
		{
			// (fifteen seconds of trying and no nearer, no fight on: this one gives up on it, the next stop. Only a
			// stop the nav has no way to from where it stands is passed over by everyone for the rest of the map -
			// one bot stuck in a doorway had put dust2's sites off limits to every bot, every round after)
			if (now - b->progAt > 15.0f || NoWay(g.stops[b->stop].at))
			{
				bool noWay = NoWay(g.stops[b->stop].at);
				if (!noWay)
				{
					// (no way from where it stands nor from the side's spawn - one standing somewhere odd, on a
					// ledge or in a doorway the mesh doesn't join up, isn't proof)
					Vector on = OnNav(g.stops[b->stop].at);
					CNavArea *from = me->GetLastKnownArea();
					CNavArea *to = TheNavAreaGrid.GetNearestNavArea(&on);
					const Vector *spawn = LsEnemySpawn(me->m_iTeam == CT ? TERRORIST : CT);
					CNavArea *home = spawn ? TheNavAreaGrid.GetNearestNavArea(spawn) : nullptr;
					ShortestPathCost cost;
					auto way = [&](CNavArea *a) { return a && to && (a == to || NavAreaBuildPath(a, to, &on, cost)); };
					if (to && !way(from) && !way(home))
					{
						NoWayAdd(to);
						noWay = true;
					}
				}
				Note("skip team=%s bot=\"%s\" group=%d stop=%d (%s) dist=%.0f", TeamName(me->m_iTeam), STRING(me->pev->netname), b->group, b->stop,
					noWay ? "no way there" : "gave up on it", d);
				Next(me, b);
				return true;
			}
			SendGo(me, b);
		}
		else if (cv_bot_ls_trace.value > 0.0f && b->pathLogged != b->stop && mine && me->IsMovingTo() && me->LsPathLength() > 1
			&& (me->LsPathPos(me->LsPathLength() - 1) - b->dest).IsLengthLessThan(200.0f))
		{
			b->pathLogged = b->stop;
			LogWay(me, b->group, b->stop, b->dest);
		}
		// (quietly till they've met someone; the knife out to run, if asked)
		if (s.contactAt < 0.0f)
		{
			if (g.walk)
				me->Walk();
			else if (g.knife && !me->IsUsingKnife() && !me->LsNadeBusy())
			{
				me->m_lsKnifeOkUntil = now + 2.0f;
				me->EquipKnife();
			}
			if (g.knife)
				me->m_lsKnifeOkUntil = now + 2.0f;
		}
		return true;
	}
	case PH_WAIT:
		if (WaitOver(me, b) || (b->until > 0.0f && now >= b->until))
		{
			// (everyone to their own moment: the better ones are quick)
			if (b->startAt < now - 3.0f)
				b->startAt = now + RANDOM_FLOAT(0.05f, 0.3f) + RANDOM_FLOAT(0.0f, 0.8f) * (1.0f - me->LsSkill()) * clamp(1.0f - 0.5f * ChemE(me), 0.7f, 1.2f);
			if (now < b->startAt)
				return true;
			if (b->sv != SV_NONE && b->svOnGo)
			{
				b->svOnGo = false;
				b->svAt = now;
				b->svUntil = now + 8.0f;
				return true;
			}
			Next(me, b);
			return true;
		}
		if (!(mine && me->IsHiding()) && now >= b->nextTry)
		{
			// (drawn off it by a fight: back to the spot first)
			if ((b->dest - me->pev->origin).Make2D().IsLengthGreaterThan(350.0f))
			{
				me->MoveTo(&b->dest, FASTEST_ROUTE);
				b->stamp = -1.0f;
				b->nextTry = now + 2.0f;
			}
			else
				Wait(me, b);
		}
		// (one of theirs in a fight close by: over to help, rather than standing there hearing it)
		if (now >= b->helpAt && !me->IsCarryingBomb())
		{
			b->helpAt = now + 1.0f;
			CBasePlayer *pMate = nullptr;
			float bestD = 1100.0f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!OnTeam(p, me->m_iTeam) || p == me || !p->IsBot() || !static_cast<CCSBot *>(p)->IsAttacking())
					continue;
				float d = float((p->pev->origin - me->pev->origin).Length());
				if (d > 250.0f && d < bestD)
				{
					bestD = d;
					pMate = p;
				}
			}
			if (pMate && RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.5f * me->LsTeamwork())
			{
				Vector to = pMate->pev->origin;
				me->SetTask(CCSBot::SEEK_AND_DESTROY);
				me->SetDisposition(CCSBot::ENGAGE_AND_INVESTIGATE);
				me->MoveTo(&to, FASTEST_ROUTE);
				me->LsWhy("plan: helping one of theirs");
				b->stamp = -1.0f;
				b->nextTry = now + 4.0f;
				b->helpAt = now + 6.0f;
				return true;
			}
		}
		// (its throw went to someone who didn't live to make it)
		if (b->sv == SV_NONE && !st.onContact && now - b->hereAt > 2.0f)
			ClaimThrow(me, b);
		return true;
	case PH_HOLD:
	{
		bool last = b->stop + 1 >= (int)g.stops.size();
		// (its crossfire partner in a fight: eyes on the corner the one he's fighting comes round, the moment the
		// shooting starts - not when he's already down; still at it a moment later and out of its sight, it
		// peeks him too, so he has two to deal with)
		if (now >= b->helpAt && ModeKind(me->m_iTeam) == MK_NORMAL)
		{
			b->helpAt = now + 0.3f;
			CCSBot *mate = nullptr;
			CBasePlayer *foe = nullptr;
			for (int i = 1; i <= gpGlobals->maxClients && !foe; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!OnTeam(p, me->m_iTeam) || p == me || !p->IsBot())
					continue;
				mate = static_cast<CCSBot *>(p);
				const Bot *mb = Of(mate);
				CBasePlayer *f = mate->IsAttacking() ? mate->GetEnemy() : nullptr;
				// (whoever's holding near it on the plan, its own group or not: Long and Short both hold A)
				if (mb && mb->phase > PH_NONE && mb->phase < PH_DONE && f && f->IsAlive() && (mate->pev->origin - me->pev->origin).IsLengthLessThan(900.0f))
					foe = f;
			}
			if (!foe)
				b->xfFoe = 0;
			else if (b->xfFoe != foe->entindex())
			{
				b->xfFoe = foe->entindex();
				b->xfSince = now + 0.35f + 0.6f * (1.0f - me->LsSkill()) + RANDOM_FLOAT(0.0f, 0.3f);
				Vector aim = PreAim(me, AppearAt(me, foe->pev->origin));
				me->SetLookAt("Loner-Strike: the crossfire", &aim, PRIORITY_HIGH, 2.0f);
			}
			else if (now >= b->xfSince && b->swingAt <= 0.0f && now >= b->tradeUntil)
			{
				b->xfSince = now + 60.0f;
				int style = me->LsStyle();
				bool careful = style == LS_STYLE_CAREFUL || style == LS_STYLE_CAMPER || style == LS_STYLE_AWPER;
				Vector spot;
				if (SwingSpot(me, foe->pev->origin, mate->pev->origin, careful ? 150.0f : 350.0f, &spot))
				{
					b->swingTo = spot;
					b->swingLook = PreAim(me, foe->pev->origin + Vector(0, 0, HalfHumanHeight));
					b->swingAt = now;
					b->tradeUntil = now + float((spot - me->pev->origin).Length2D()) / 240.0f + 2.5f;
					Note("swing team=%s bot=\"%s\" with=\"%s\"", TeamName(me->m_iTeam), STRING(me->pev->netname), STRING(mate->pev->netname));
					LsSwingTick(me, b);
					return true;
				}
			}
		}
		// (a throw kept for when they come)
		if (st.onContact && b->sv == SV_NONE && now - s.contactAt < 6.0f && s.contactAt > 0.0f && (g.stops[b->stop].at - me->pev->origin).IsLengthLessThan(600.0f))
			ClaimThrow(me, b);
		if (!last && st.until > 0.0f && RoundTime() >= st.until)
			b->until = now;
		if (!last && now >= b->until)
		{
			Next(me, b);
			return true;
		}
		if (!(mine && me->IsHiding()) && now >= b->nextTry)
		{
			// (no way to hold there: it plays on as it likes)
			if (++b->tries > 8 && ModeKind() == MK_NORMAL)
				b->phase = PH_DONE;
			else
				Hold(me, b);
		}
		return true;
	}
	}
	return false;
}

// ---- throws --------------------------------------------------------------------------------

// The stop's throw: this one takes it, if it has the grenade and thinks of it
bool P::ClaimThrow(CCSBot *me, Bot *b)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	const Stop &st = s.plan.groups[b->group].stops[b->stop];
	// (its utility: Career's grenade rating, else its skill)
	float skill = me->LsUtility(), now = gpGlobals->time;
	const Throw *t = nullptr;
	int kind = 0, bit = 0;
	if (b->forgot == b->stop || (b->failed >= 2 && b->svStop == b->stop))
		return false;
	for (int k = 0; k < 3 && !kind; k++)
	{
		unsigned char &done = s.thrown[b->group][b->stop];
		if (!st.thr[k] || (done & (1 << k)))
			continue;
		t = st.thr[k] < 0 ? FindThrow(-st.thr[k]) : nullptr;
		int id = st.thr[k] > 0 ? st.thr[k] : t ? t->kind : 0;
		if (!id || !me->LsHasNade(id) || (t && (t->at - me->pev->origin).IsLengthGreaterThan(1200.0f)))
			continue;
		bit = 1 << k;
		done = (unsigned char)(done | bit);
		kind = id;
	}
	if (!kind)
		return false;
	float miss = (skill < 0.35f ? 0.3f : skill < 0.7f ? 0.12f : 0.02f) * (LsMatch() ? 0.6f : 1.0f);
	if (RANDOM_FLOAT(0.0f, 1.0f) < miss)
	{
		// (someone else may think of it)
		b->forgot = b->stop;
		s.thrown[b->group][b->stop] = (unsigned char)(s.thrown[b->group][b->stop] & ~bit);
		Note("forgot team=%s bot=\"%s\" kind=%s stop=%d", TeamName(me->m_iTeam), STRING(me->pev->netname), NadeName(kind), b->stop);
		return false;
	}
	b->svBit = bit;
	b->sv = SV_WALK;
	b->svStop = b->stop;
	b->svKind = kind;
	b->svSaved = t ? t->id : 0;
	b->thr = t ? *t : Throw();
	// (a flash or HE at a meeting goes when they do; a smoke as soon as it's there)
	b->svOnGo = st.meet >= 0 && s.meets <= st.meet && kind != WEAPON_SMOKEGRENADE;
	b->svAt = now + RANDOM_FLOAT(0.1f, 0.4f) + (skill < 0.5f ? RANDOM_FLOAT(0.5f, 3.0f) * (1.0f - skill) : 0.0f);
	b->svUntil = now + (t ? 14.0f : 9.0f);
	b->svPhaseAt = now;
	b->svTry = 0;
	b->svUnsafe = false;
	b->svBlinds = false;
	b->svSpotTried = b->svSpotOn = false;
	b->svCareful = RANDOM_FLOAT(0.0f, 1.0f) < 0.5f + 0.45f * skill;
	b->letGo = false;
	// (how well it throws: its hand is off by this much, the same way as any of its grenades)
	float bad = me->LsNadeHand();
	// (a plan it hasn't practised: further off; one it knows by heart: a little closer)
	{
		float k = Knows(me, s.plan.name);
		bad = bad * (1.5f - 0.7f * k) + (1.0f - k) * 0.15f;
	}
	b->errYaw = RANDOM_FLOAT(-6.0f, 6.0f) * bad;
	b->errPitch = RANDOM_FLOAT(-4.0f, 4.0f) * bad;
	b->errSpeed = 1.0f + RANDOM_FLOAT(-0.05f, 0.05f) * bad;
	return true;
}

void P::ThrowEnd(CCSBot *me, Bot *b, const char *how)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	bool done = !Q_strcmp(how, "thrown");
	Note("throw team=%s bot=\"%s\" kind=%s saved=%d stop=%d how=\"%s\" time=%.1f", TeamName(me->m_iTeam), STRING(me->pev->netname), NadeName(b->svKind),
		b->svSaved, b->svStop, how, RoundTime());
	if (done)
		s.throws++;
	else
	{
		s.missed++;
		b->failed++;
		// (called off by a fight: someone else may still throw it)
		if (b->svBit && b->group < MAX_GROUPS && b->svStop < MAX_STOPS)
			s.thrown[b->group][b->svStop] = (unsigned char)(s.thrown[b->group][b->svStop] & ~b->svBit);
		b->svBit = 0;
	}
	b->sv = SV_NONE;
	b->letGo = false;
	b->svOnGo = false;
	b->nextTry = 0.0f;
	b->stamp = -1.0f;
	if (me->m_lsNadePhase == CCSBot::LS_NADE_PLAN)
		me->m_lsNadePhase = 0;
	if (!me->m_lsNadePhase && me->IsUsingGrenade())
		me->EquipBestWeapon(MUST_EQUIP);
	me->StandUp();
}

// Where a flash thrown from these eyes at the target goes off (the closest of its arcs, within 260)
static bool FlashFrom(CCSBot *me, const Vector &eye, const Vector &target, Vector *burst)
{
	float yaw = float(atan2f(target.y - eye.y, target.x - eye.x) * (180.0f / 3.14159265f));
	float best = 260.0f;
	bool found = false;
	for (float pitch = 15.0f; pitch >= -55.0f; pitch -= 5.0f)
	{
		Vector end = LsNadeFlightAt(me, WEAPON_FLASHBANG, eye, pitch, yaw);
		float d = float((end - target).Length());
		if (d < best)
		{
			best = d;
			*burst = end;
			found = true;
		}
	}
	return found;
}

// Somewhere a step from there (within reach, not toward it) a head is out of that pop's sight
static bool HiddenNear(CNavArea *start, const Vector &at, const Vector &pop, float reach)
{
	CNavArea *queue[32];
	int head = 0, tail = 0;
	queue[tail++] = start;
	float popD = float((at - pop).Length());
	TraceResult tr;
	while (head < tail)
	{
		CNavArea *area = queue[head++];
		Vector c = *area->GetCenter();
		float d = float((c - at).Length2D());
		if (d > reach)
			continue;
		if (d >= 32.0f && (c - pop).Length() > popD - 100.0f)
		{
			UTIL_TraceLine(pop + Vector(0, 0, 17.0f), c + Vector(0, 0, 62.0f), ignore_monsters, ignore_glass, nullptr, &tr);
			if (tr.flFraction < 1.0f)
				return true;
		}
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			for (int i = 0; i < area->GetAdjacentCount((NavDirType)dir) && tail < 32; i++)
			{
				CNavArea *adj = area->GetAdjacentArea((NavDirType)dir, i);
				bool seen = false;
				for (int j = 0; j < tail && !seen; j++)
					seen = queue[j] == adj;
				if (adj && !seen)
					queue[tail++] = adj;
			}
		}
	}
	return false;
}

// A flash from where it stands would blind it (in its sight, no cover a step away): a spot close by - the
// edge of a corner or wall - that still gets the flash there and has cover a step back from it
bool P::FlashSpot(CCSBot *me, const Stop &st, const Stop *to, Vector *out)
{
	Vector target, burst;
	if (!StretchTarget(me, st, to, 1.0f, &target) || !FlashFrom(me, me->GetEyePosition(), target, &burst) || !me->LsFlashBlindsMe(burst))
		return false;
	CNavArea *start = me->GetLastKnownArea();
	if (!start)
		return false;
	CNavArea *queue[24];
	int head = 0, tail = 0;
	queue[tail++] = start;
	float eyeUp = float(me->pev->view_ofs.z);
	while (head < tail)
	{
		CNavArea *area = queue[head++];
		Vector c = *area->GetCenter();
		float d = float((c - me->pev->origin).Length2D());
		if (area != start && d <= 220.0f && !me->LsBadArea(area)
			&& FlashFrom(me, c + Vector(0, 0, eyeUp), target, &burst) && me->LsFlashSafe(burst, false) && HiddenNear(area, c, burst, 170.0f))
		{
			*out = c;
			return true;
		}
		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			for (int i = 0; i < area->GetAdjacentCount((NavDirType)dir) && tail < 24; i++)
			{
				CNavArea *adj = area->GetAdjacentArea((NavDirType)dir, i);
				if (!adj || (*adj->GetCenter() - me->pev->origin).Length2D() > 260.0f)
					continue;
				bool seen = false;
				for (int j = 0; j < tail && !seen; j++)
					seen = queue[j] == adj;
				if (!seen)
					queue[tail++] = adj;
			}
		}
	}
	return false;
}

// A spot some way along the next stretch (as the app draws it)
bool P::StretchTarget(CCSBot *me, const Stop &from, const Stop *to, float frac, Vector *out)
{
	Vector a = OnNav(from.at);
	Vector z;
	if (to)
		z = OnNav(to->at);
	else
	{
		// (the last stop: the way the other side comes)
		const Vector *enemy = LsEnemySpawn(me->m_iTeam);
		if (!enemy)
			return false;
		z = *enemy;
	}
	CNavArea *sa = TheNavAreaGrid.GetNearestNavArea(&a), *za = TheNavAreaGrid.GetNearestNavArea(&z);
	if (!sa || !za)
		return false;
	std::vector<Vector> way;
	ShortestPathCost cost;
	if (sa != za && NavAreaBuildPath(sa, za, &z, cost))
	{
		int guard = 0;
		for (CNavArea *p = za->GetParent(); p && p != sa && guard < 500; p = p->GetParent(), guard++)
			way.push_back(*p->GetCenter());
		std::reverse(way.begin(), way.end());
	}
	way.push_back(z);
	float total = 0.0f;
	Vector prev = a;
	for (const Vector &p : way)
	{
		total += float((p - prev).Length2D());
		prev = p;
	}
	float left = Q_min(total * 0.55f, 850.0f) * frac;
	prev = a;
	for (const Vector &p : way)
	{
		float l = float((p - prev).Length2D());
		if (left <= l && l > 1.0f)
		{
			*out = prev + (p - prev) * (left / l) + Vector(0, 0, 10.0f);
			return true;
		}
		left -= l;
		prev = p;
	}
	*out = z + Vector(0, 0, 10.0f);
	return true;
}

// Its throw, a step on (true: that's what it's doing; false: nothing to do yet, carry on)
bool P::ThrowTick(CCSBot *me, Bot *b)
{
	Side &s = s_side[Slot(me->m_iTeam)];
	const Group &g = s.plan.groups[b->group];
	float now = gpGlobals->time;
	if (b->svOnGo)
		return false;
	if (now > b->svUntil)
	{
		ThrowEnd(me, b, "took too long");
		return false;
	}
	Throw *t = &b->thr;
	if (!b->svSaved && b->sv == SV_WALK)
	{
		// ---- just a flash, smoke or HE toward the next stretch: the grenade out, where it is
		if (now < b->svAt)
			return true;
		// (a rated thrower's flash that would blind it from here: from the edge of cover nearby
		// instead, where a step back takes it out of the pop's sight)
		if (b->svKind == WEAPON_FLASHBANG && !b->svSpotTried && me->LsUtilityRated() && b->svCareful)
		{
			b->svSpotTried = true;
			const Stop &st = g.stops[b->svStop];
			const Stop *to = b->svStop + 1 < (int)g.stops.size() ? &g.stops[b->svStop + 1] : nullptr;
			b->svSpotOn = FlashSpot(me, st, to, &b->svSpot);
			if (b->svSpotOn)
			{
				me->MoveTo(&b->svSpot, FASTEST_ROUTE);
				b->nextTry = now + 1.0f;
				b->svUntil = now + 9.0f;
				Note("flashspot team=%s bot=\"%s\" dist=%.0f", TeamName(me->m_iTeam), STRING(me->pev->netname), float((b->svSpot - me->pev->origin).Length2D()));
			}
		}
		if (b->svSpotOn && (b->svSpot - me->pev->origin).Length2D() > 24.0f && now < b->svUntil - 4.0f)
		{
			if (!me->IsMovingTo() && now >= b->nextTry)
			{
				me->MoveTo(&b->svSpot, FASTEST_ROUTE);
				b->nextTry = now + 1.0f;
			}
			return true;
		}
		me->SelectItem(b->svKind == WEAPON_FLASHBANG ? "weapon_flashbang" : b->svKind == WEAPON_SMOKEGRENADE ? "weapon_smokegrenade" : "weapon_hegrenade");
		me->m_lsNadePhase = CCSBot::LS_NADE_PLAN;
		*t = Throw();
		t->kind = b->svKind;
		t->at = b->svTo = me->pev->origin;
		me->DestroyPath();
		b->sv = SV_SETTLE;
		b->svPhaseAt = now;
		b->svUntil = now + 7.0f;
		return true;
	}
	if (!b->svSaved && b->sv == SV_SETTLE)
	{
		// (up from a crouch first: the arc's worked out from where its eyes will be)
		if (now - b->svPhaseAt < 0.35f)
			return true;
		const Stop &st = g.stops[b->svStop];
		const Stop *to = b->svStop + 1 < (int)g.stops.size() ? &g.stops[b->svStop + 1] : nullptr;
		static const float fracs[] = { 1.0f, 0.75f, 1.3f, 0.5f };
		Vector target, aim, burst;
		// (as near the spot as it can; failing that, somewhere about it; one try a think: each works out
		// a dozen arcs)
		int k = b->svTry++;
		bool ok = StretchTarget(me, st, to, fracs[k % 4], &target) && me->LsPlanThrow(b->svKind, target, k < 4 ? 260.0f : 480.0f, &aim, &burst);
		if (ok && ((b->svKind == WEAPON_FLASHBANG && !me->LsFlashSafe(burst, false)) || (b->svKind == WEAPON_HEGRENADE && !LsHeSafe(me, burst))))
		{
			ok = false;
			b->svUnsafe = true;
		}
		// (a flash that would blind it - in its sight, near, no cover a short run away: another spot
		// along the stretch, else kept; the better its utility, the more surely)
		if (ok && b->svKind == WEAPON_FLASHBANG && b->svCareful && me->LsFlashBlindsMe(burst))
		{
			ok = false;
			b->svBlinds = true;
		}
		if (!ok)
		{
			// (a teammate in the way of it: once more round, then never mind)
			if (k < (b->svUnsafe ? 31 : 7))
				return true;
			ThrowEnd(me, b, b->svUnsafe ? "a teammate's there" : b->svBlinds ? "it would blind itself" : "no throw lands there");
			return false;
		}
		Vector ang = UTIL_VecToAngles(aim - me->GetEyePosition());
		t->yaw = float(ang.y);
		t->pitch = -NormalizeAngle(float(ang.x));
		t->land = burst;
		b->svAt = now;
		b->sv = SV_AIM;
		b->svPhaseAt = now;
		me->LsWhy("plan: throwing");
		return true;
	}

	// (something else put it away - settling into cover gets the gun out: out again)
	if (b->sv > SV_WALK && b->sv < SV_OUT && now >= b->svPickAt)
	{
		b->svPickAt = now + 0.8f;
		CBasePlayerWeapon *w = me->GetActiveWeapon();
		if (!w || w->m_iId != b->svKind)
			me->SelectItem(b->svKind == WEAPON_FLASHBANG ? "weapon_flashbang" : b->svKind == WEAPON_SMOKEGRENADE ? "weapon_smokegrenade" : "weapon_hegrenade");
	}

	// ---- a saved one: to the very spot, the same view, and let go the same way
	Vector flat = t->at - me->pev->origin;
	float d = float(flat.Length2D());
	if (b->sv > SV_WALK && me->m_lsNadePhase != CCSBot::LS_NADE_PLAN)
	{
		ThrowEnd(me, b, "called off");
		return false;
	}
	switch (b->sv)
	{
	case SV_WALK:
		if (now < b->svAt && d > 60.0f)
			b->svAt = now;
		if (d < 50.0f && Q_fabs(flat.z) < 72.0f)
		{
			me->SelectItem(b->svKind == WEAPON_FLASHBANG ? "weapon_flashbang" : b->svKind == WEAPON_SMOKEGRENADE ? "weapon_smokegrenade" : "weapon_hegrenade");
			me->m_lsNadePhase = CCSBot::LS_NADE_PLAN;
			b->svTo = t->at;
			// (a running throw: from a few steps back, if there's floor)
			if (t->how == HOW_RUN && t->pv.Length2D() > 50.0f)
			{
				Vector back = t->at - t->pv * (110.0f / float(t->pv.Length2D()));
				TraceResult tr;
				UTIL_TraceHull(t->at, back, ignore_monsters, human_hull, me->edict(), &tr);
				if (tr.flFraction >= 1.0f && !tr.fStartSolid && TheNavAreaGrid.GetNavArea(&back))
					b->svTo = back;
			}
			me->DestroyPath();
			b->sv = SV_SETTLE;
			b->svPhaseAt = now;
			return true;
		}
		if (!(b->stamp >= 0.0f && me->GetStateTimestamp() == b->stamp && me->IsMovingTo()) && now >= b->nextTry)
		{
			Vector to = OnNav(t->at);
			me->MoveTo(&to, FASTEST_ROUTE);
			b->stamp = me->GetStateTimestamp();
			b->nextTry = now + 1.0f;
		}
		return true;
	case SV_SETTLE:
	{
		// (right on it; or close, after a moment; a teammate standing there: not from beside it)
		float off = float((b->svTo - me->pev->origin).Length2D()), waited = now - b->svPhaseAt;
		// (and stopped: it slides a step from a run)
		bool still = me->pev->velocity.Make2D().IsLengthLessThan(25.0f);
		if (still && (off < 5.0f || (waited > 2.0f && off < 16.0f)))
		{
			b->sv = SV_AIM;
			b->svPhaseAt = now;
		}
		else if (waited > 4.0f)
		{
			Note("spot off=%.0f speed=%.0f z=%.0f state=%.0f why=%s", off, float(me->pev->velocity.Length2D()), float(me->pev->origin.z - t->at.z),
				now - me->GetStateTimestamp(), me->m_lsWhy ? me->m_lsWhy : "");
			ThrowEnd(me, b, "couldn't get on the spot");
			return false;
		}
		return true;
	}
	case SV_AIM:
	{
		CBasePlayerWeapon *w = me->GetActiveWeapon();
		bool pin = w && w->m_iId == b->svKind && w->m_flStartThrow > 0.0f && now - w->m_flStartThrow > 0.6f;
		float off = Q_fabs(NormalizeAngle(me->pev->v_angle.y - (t->yaw + b->errYaw))) + Q_fabs(NormalizeAngle(me->pev->v_angle.x - (t->pitch + b->errPitch)));
		if (pin && now >= b->svAt && (off < 1.0f || now - b->svPhaseAt > 3.0f))
		{
			b->svPhaseAt = now;
			if (t->how == HOW_RUN)
				b->sv = SV_RUN;
			else if (t->how == HOW_JUMP)
			{
				b->sv = SV_AIR;
			}
			else
			{
				b->letGo = true;
				b->sv = SV_OUT;
			}
		}
		return true;
	}
	case SV_RUN:
	{
		Vector dir = t->pv.Make2D().IsLengthGreaterThan(1.0f) ? t->pv * (1.0f / float(t->pv.Length2D())) : Vector(1, 0, 0);
		if (DotProduct(me->pev->origin - t->at, dir) > -20.0f || now - b->svPhaseAt > 1.2f)
		{
			b->letGo = true;
			b->sv = SV_OUT;
		}
		return true;
	}
	case SV_AIR:
		if ((!(me->pev->flags & FL_ONGROUND) && me->pev->velocity.z <= t->pv.z + 60.0f) || now - b->svPhaseAt > 0.7f)
		{
			b->letGo = true;
			b->sv = SV_OUT;
		}
		return true;
	}
	return true;
}

// ---- the bot's own hooks -------------------------------------------------------------------

bool CCSBot::LsPlanOn() const
{
	if (!s_side[P::Slot(m_iTeam)].on || (m_iTeam != CT && m_iTeam != TERRORIST))
		return false;
	const P::Bot *b = P::Of(this);
	return b && b->phase < PH_DONE && const_cast<CCSBot *>(this)->IsAlive();
}

bool CCSBot::LsPlanMoving() const
{
	const P::Bot *b = LsPlanOn() ? P::Of(this) : nullptr;
	return b && b->phase != PH_HOLD;
}

bool CCSBot::LsPlanThrowing() const
{
	const P::Bot *b = LsPlanOn() ? P::Of(this) : nullptr;
	return b && b->sv >= SV_SETTLE;
}

// Over to the site that's being hit, and staying there
void CCSBot::LsPlanRotate(int zone)
{
	const CCSBotManager::Zone *z = TheCSBots()->GetZone(zone);
	const Vector *pos = z ? TheCSBots()->GetRandomPositionInZone(z) : nullptr;
	if (!pos)
		return;
	m_lsRotateZone = zone;
	m_lsRotateZoneUntil = gpGlobals->time + 45.0f;
	SetTask(SEEK_AND_DESTROY);
	LsMoveToRoute(pos, FASTEST_ROUTE);
	LsWhy("plan: rotating");
}

// Following another bot of its own accord (a clan mate, as the round starts; a radio "follow me"): not while
// the team's on a plan. A person's "stick with Ethan" is theirs
void CCSBot::LsPlanNoTail()
{
	CBasePlayer *pLeader = m_lsOrder.leader;
	if (m_lsOrder.kind == 2 && pLeader && pLeader->IsBot() && LsClanMates(this, pLeader) && P::RoundTime() < 8.0f && LsCongaGap() <= 0.0f)
	{
		m_lsOrder = LsOrder();
		pev->vuser1.x = 0.0f;
		m_lsPuppet.followUntil = 0.0f;
	}
	if (m_lsOrder.kind == 0 && IsFollowing() && GetFollowLeader() && GetFollowLeader()->IsBot())
	{
		StopFollowing();
		if (m_state == &m_followState && !IsAttacking())
			Idle();
	}
}

void CCSBot::LsPlanTick()
{
	if (!LsPlanOn() || CSGameRules()->IsFreezePeriod() || TheCSBots()->IsRoundOver() || ModeKind(m_iTeam) == MK_LAYER)
		return;
	LS_PROF("LsPlanTick");
	P::Bot *b = P::Of(this);
	float now = gpGlobals->time;
	int round = LsRoundSerial();
	// (tagging along with another bot - a clan mate, a radio "follow me": the plan's what they're both on)
	LsPlanNoTail();
	// a person's order takes it out of the plan; so does going with someone, or its own rotation
	const char *why = nullptr;
	// (the bomb's lying there: the one nearest goes for it, then it's back on the plan)
	if (m_iTeam == TERRORIST && TheCSBots()->GetLooseBomb() && m_state != &m_fetchBombState && !P::Busy(this) && NoticeLooseBomb() && LsFetchesBomb())
	{
		FetchBomb();
		return;
	}
	if (LsOrderActive() || LsStuntActive() || m_lsPlantOrderRound == round || m_lsCallRound == round || m_lsGiveTo.IsValid()
		|| (FStrEq(m_lsPuppet.holdTag, "bc") && now < m_lsPuppet.holdUntil))
		why = "order";
	else if (ModeKind() == MK_POSTS)
		why = nullptr;
	else if (IsFollowing())
		why = "following";
	else if (m_lsSaving)
		why = "saving";
	else if (m_lsRotateZone >= 0 && now < m_lsRotateZoneUntil)
		why = "rotating";
	else if (GetGameState()->IsLooseBombLocationKnown() && m_iTeam == CT)
		why = "bomb's down";
	// (the bomb's with a person who never moved: the site's been held for him long enough, it's the kills now)
	else if (LsAfkHunting())
		why = "no bomb coming";
	if (why)
	{
		P::Out(this, b, why);
		return;
	}
	// (gone out of sight of its own flash: the plan waits there till it has popped, then goes in)
	if (now < m_lsOwnFlashHideUntil)
		return;
	P::Drive(this, b);
}

// Told to stay at its post: no rotating to the other site
bool CCSBot::LsPlanStays() const
{
	const P::Bot *b = LsPlanOn() ? P::Of(this) : nullptr;
	return b && s_side[P::Slot(m_iTeam)].plan.groups[b->group].stays;
}

// The gun its part of the plan wants (as it starts to buy)
void CCSBot::LsPlanGun()
{
	if ((m_iTeam != CT && m_iTeam != TERRORIST) || !s_side[P::Slot(m_iTeam)].on)
		return;
	const P::Plan &p = s_side[P::Slot(m_iTeam)].plan;
	int g = s_bots[entindex()].reserve - 1;
	int gun = (g >= 0 && g < (int)p.groups.size()) ? p.groups[g].gun : (int)G_ANY;
	if (g >= 0 && g < (int)p.groups.size() && gun == G_ANY && p.groups[g].kind == K_AWP)
		gun = G_AWP;
	if (gun == G_ANY)
		gun = p.buy;
	bool ct = m_iTeam == CT;
	switch (gun)
	{
	case G_SAVE:  m_lsBuyPlan = 1; break;
	case G_CHEAP: m_lsBuyPlan = 2; break;
	case G_AWP:   if (!m_bHasPrimary && m_iAccount >= 4750) BuyWeaponByWeaponID(this, WEAPON_AWP); break;
	case G_RIFLE: if (!m_bHasPrimary && m_iAccount >= (ct ? 3100 : 2500)) BuyWeaponByWeaponID(this, ct ? WEAPON_M4A1 : WEAPON_AK47); break;
	case G_SMG:   if (!m_bHasPrimary && m_iAccount >= 1500) BuyWeaponByWeaponID(this, WEAPON_MP5N); break;
	}
}

// Nothing on: the plan's next step rather than something of its own (true: it's on it)
bool CCSBot::LsPlanIdle()
{
	if (!LsPlanOn() || CSGameRules()->IsFreezePeriod() || LsOrderActive())
		return false;
	// (a mode's goals, or its plugin, do the moving)
	if (ModeKind(m_iTeam) == MK_POSTS || ModeKind(m_iTeam) == MK_LAYER)
		return false;
	// (gone out of sight of its own flash: it waits there till it has popped - LsPlanTick too)
	if (gpGlobals->time < m_lsOwnFlashHideUntil)
		return true;
	return P::Drive(this, P::Of(this));
}

// After the state machine: standing still for a throw, the last steps to its spot
void CCSBot::LsPlanPostUpdate()
{
	if (!LsPlanThrowing())
		return;
	P::Bot *b = P::Of(this);
	const P::Throw *t = &b->thr;
	ResetStuckMonitor();
	LsHoldStill();
	if (b->sv == SV_AIR && (pev->flags & FL_ONGROUND) && gpGlobals->time - b->svPhaseAt < 0.4f)
		Jump(MUST_JUMP);
	if (t->how == HOW_DUCK && b->sv >= SV_AIM)
		Crouch();
	else
		StandUp();
	if (b->sv == SV_SETTLE || b->sv == SV_AIM)
	{
		float d = float((b->svTo - pev->origin).Length2D());
		// (brakes in time: a walk for the last steps, the keys up right by it)
		float speed = float(pev->velocity.Length2D());
		if (d > 3.0f && b->sv == SV_SETTLE && d > speed * 0.06f)
		{
			if (d < 70.0f)
				Walk();
			MoveTowardsPosition(&b->svTo);
			// (the last steps slower and slower: a tap of the key, not a run past it)
			LsSlow(clamp(d / 50.0f, 0.2f, 1.0f));
		}
	}
	else if (b->sv == SV_RUN || (b->sv >= SV_AIR && t->how != HOW_STAND && t->how != HOW_DUCK && t->pv.Length2D() > 50.0f))
	{
		Run();
		Vector to = pev->origin + Vector(t->pv.x, t->pv.y, 0.0f);
		MoveTowardsPosition(&to);
	}
	if (IsUsingGrenade() && !b->letGo)
		PrimaryAttack();
}

// Upkeep: a saved throw's view, held
bool CCSBot::LsPlanAimTick()
{
	if (!LsPlanThrowing())
		return false;
	P::Bot *b = P::Of(this);
	const P::Throw *t = &b->thr;
	if (b->sv < SV_AIM)
		return false;
	SetLookAngles(t->yaw + b->errYaw, t->pitch + b->errPitch);
	return true;
}

// Its own flash is on its way: as with any it throws, its back to it till it pops (LsOwnFlashWatch)
void CCSBot::LsPlanFlashed(int kind, const Vector &burst)
{
	if (kind != WEAPON_FLASHBANG || LsZpOn())
		return;
	m_lsNadeBurst = burst;
	m_lsNadePhase = 3;
	m_lsNadePhaseAt = gpGlobals->time;
}

bool CCSBot::LsPlanLetGo() const
{
	const P::Bot *b = LsPlanThrowing() ? P::Of(this) : nullptr;
	return b && b->letGo;
}

bool CCSBot::LsPlanHoldYaw(float *yaw) const
{
	const P::Bot *b = LsPlanOn() ? P::Of(this) : nullptr;
	if (!b || b->phase != PH_HOLD)
		return false;
	const P::Stop &st = s_side[P::Slot(m_iTeam)].plan.groups[b->group].stops[b->stop];
	// (from its own spot onto the way in)
	if (st.hasLook && b->holdSpot && !(st.hasYaw && !st.foundYaw))
	{
		*yaw = UTIL_VecToYaw(st.look - b->holdAt);
		return true;
	}
	*yaw = st.yaw;
	return st.hasYaw;
}

// ---- the game's hooks ----------------------------------------------------------------------

void LsPlansRegister()
{
	CVAR_REGISTER(&cv_bot_ls_plans);
	CVAR_REGISTER(&cv_bot_ls_plans_fallback);
	CVAR_REGISTER(&cv_bot_ls_throw_fix);
	CVAR_REGISTER(&cv_bot_ls_plans_file);
	CVAR_REGISTER(&cv_bot_ls_plan_friends);
	CVAR_REGISTER(&cv_bot_ls_caller);
	CVAR_REGISTER(&cv_bot_ls_caller_read);
	CVAR_REGISTER(&cv_bot_ls_chem);
	CVAR_REGISTER(&cv_bot_ls_caller_test);
	CVAR_REGISTER(&cv_bot_ls_plan_rotate);
	CVAR_REGISTER(&cv_bot_ls_plan_fallback);
	CVAR_REGISTER(&cv_bot_ls_plan_cthold);
	CVAR_REGISTER(&cv_bot_ls_plan_ctposts);
	CVAR_REGISTER(&cv_bot_ls_plan_trade);
	CVAR_REGISTER(&cv_bot_ls_chem_test);
	CVAR_REGISTER(&cv_bot_ls_knows);
	CVAR_REGISTER(&cv_bot_ls_dryrun);
	CVAR_REGISTER(&cv_ls_plan_rec_t);
	CVAR_REGISTER(&cv_ls_plan_rec_ct);
	CVAR_REGISTER(&cv_bot_ls_you_kind);
	CVAR_REGISTER(&cv_ls_you_t);
	CVAR_REGISTER(&cv_ls_you_ct);
	CVAR_REGISTER(&cv_bot_ls_people);
	CVAR_REGISTER(&cv_bot_ls_people_bots);
	for (int t = 0; t < 2; t++)
		for (int k = 0; k < LS_PEOPLE; k++)
			CVAR_REGISTER(&cv_ls_you_slot[t][k]);
	CVAR_REGISTER(&cv_ls_call_t);
	CVAR_REGISTER(&cv_ls_call_ct);
	CVAR_REGISTER(&cv_ls_trail_ver);
	CVAR_REGISTER(&cv_ls_plan_trail);
	CVAR_REGISTER(&cv_ls_plan_ev);
	CVAR_REGISTER(&cv_ls_plan_t);
	CVAR_REGISTER(&cv_ls_plan_done_t);
	CVAR_REGISTER(&cv_ls_plan_done_ct);
	CVAR_REGISTER(&cv_ls_plan_ct);
	CVAR_REGISTER(&cv_ls_plan_mode);
	CVAR_REGISTER(&cv_ls_plan_route);
}

void LsPlansStep()
{
	LS_PROF("LsPlansStep");
	P::Step();
}

bool LsPlansActive(int team)
{
	return (team == CT || team == TERRORIST) && s_side[P::Slot(team)].on;
}

// The site a side's plan this round goes to (-1: no plan, or not to one)
int LsPlanSite(int team)
{
	return LsPlansActive(team) ? s_side[P::Slot(team)].plan.site : -1;
}

void LsPlansEvent(GameEventType event, CBaseEntity *pEntity, CBaseEntity *pOther)
{
	switch (event)
	{
	case EVENT_TERRORISTS_WIN:
		P::EndRound(TERRORIST);
		break;
	case EVENT_CTS_WIN:
		P::EndRound(CT);
		break;
	case EVENT_ROUND_DRAW:
		P::EndRound(0);
		break;
	case EVENT_BOMB_PLANTED:
		if (pEntity)
		{
			s_planted = ZoneAt(pEntity->pev->origin);
			s_plantedAt = P::RoundTime();
		}
		break;
	case EVENT_PLAYER_DIED:
	{
		CBasePlayer *p = (pEntity && pEntity->IsPlayer()) ? static_cast<CBasePlayer *>(pEntity) : nullptr;
		if (!p || s_ended || (p->m_iTeam != CT && p->m_iTeam != TERRORIST))
			break;
		P::Side &s = s_side[P::Slot(p->m_iTeam)];
		s.deaths++;
		s.deathSpots.push_back(p->pev->origin);
		// (a fight at a site: for each caller's read of the other side)
		int fz = NearSite(p->pev->origin, 1400.0f);
		if (fz >= 0 && fz < SITES)
		{
			s.siteDeaths[fz]++;
			s_side[1 - P::Slot(p->m_iTeam)].siteKills[fz]++;
		}
		if (s.firstContact < 0.0f)
			s.firstContact = P::RoundTime();
		if (s_side[1 - P::Slot(p->m_iTeam)].firstContact < 0.0f)
			s_side[1 - P::Slot(p->m_iTeam)].firstContact = P::RoundTime();
		s_side[1 - P::Slot(p->m_iTeam)].killAt = gpGlobals->time;
		s.contactAt = gpGlobals->time;
		// (its throw dies with it: someone else's now)
		if (p->IsBot())
		{
			P::Bot &b = s_bots[p->entindex()];
			if (b.sv != SV_NONE && b.round == LsRoundSerial() && b.svBit && b.group < MAX_GROUPS)
				s.thrown[b.group][b.svStop] = (unsigned char)(s.thrown[b.group][b.svStop] & ~b.svBit);
			b.sv = SV_NONE;
		}
		if (!s.died)
		{
			s.died = true;
			s.deathAt = p->pev->origin;
			s.deathTime = P::RoundTime();
		}
		// (the ones near on its side trade it: the killer's just shown where he is)
		CBasePlayer *k = (pOther && pOther->IsPlayer()) ? static_cast<CBasePlayer *>(pOther) : nullptr;
		if (k && k->IsAlive() && k->m_iTeam != p->m_iTeam && s.on && cv_bot_ls_plan_trade.value > 0.0f)
			P::Trade(p, k);
		break;
	}
	default:
		break;
	}
}

// A grenade leaving someone's hand: noted (for /savethrow), and a bot's saved throw given the speed it
// was saved with, off by the bot's own error. (It's on the very spot, so its own hand would be close;
// the frame it lets go on isn't a person's.)
Vector LsPlansThrow(CBasePlayer *pPlayer, int kind, const Vector &vel, Vector *src)
{
	Vector out = vel;
	int i = pPlayer->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return out;
	P::Thrown &th = s_thrown[i];
	th = P::Thrown();
	if (pPlayer->IsBot())
	{
		CCSBot *me = static_cast<CCSBot *>(pPlayer);
		P::Bot *b = me->LsPlanOn() ? P::Of(me) : nullptr;
		if (b && b->sv >= SV_SETTLE && b->svKind == kind)
		{
			th.planned = true;
			const P::Throw t = b->thr;
			th.want = t.land;
			float away = float((t.at - pPlayer->pev->origin).Length2D());
			if (b->svSaved)
				P::Note("release saved=%d how=%s away=%.1f speed_off=%.0f err=%.1f,%.1f", t.id, s_howName[t.how], away, float((vel - t.vel).Length()), b->errYaw, b->errPitch);
			if (b->svSaved && cv_bot_ls_throw_fix.value > 0.0f && away < (t.how == HOW_RUN || t.how == HOW_JUMP ? 90.0f : 48.0f))
			{
				float a = b->errYaw * float(M_PI) / 180.0f;
				out = Vector(t.vel.x * cosf(a) - t.vel.y * sinf(a), t.vel.x * sinf(a) + t.vel.y * cosf(a), t.vel.z);
				out.z -= float(t.vel.Length2D()) * sinf(b->errPitch * float(M_PI) / 180.0f);
				out = out * b->errSpeed;
				// (a few units off the spot: from the spot, if nothing's in between)
				Vector shift(t.at.x - pPlayer->pev->origin.x, t.at.y - pPlayer->pev->origin.y, 0.0f);
				if (away < (t.how == HOW_STAND || t.how == HOW_DUCK ? 20.0f : 48.0f))
				{
					TraceResult tr;
					UTIL_TraceLine(*src, *src + shift, ignore_monsters, pPlayer->edict(), &tr);
					if (tr.flFraction >= 1.0f && !tr.fStartSolid)
						*src = *src + shift;
				}
			}
			th.saved = b->svSaved;
			th.away = away;
			th.err = Q_fabs(b->errYaw) + Q_fabs(b->errPitch);
			th.how = t.how;
			P::ThrowEnd(me, b, "thrown");
			me->LsPlanFlashed(kind, t.land);
		}
	}
	th.uid = Uid(pPlayer);
	th.kind = kind;
	th.time = gpGlobals->time;
	th.at = pPlayer->pev->origin;
	th.pv = pPlayer->pev->velocity;
	th.vel = out;
	th.pitch = float(pPlayer->pev->v_angle.x + pPlayer->pev->punchangle.x);
	th.yaw = NormalizeAngle(float(pPlayer->pev->v_angle.y + pPlayer->pev->punchangle.y));
	th.how = !(pPlayer->pev->flags & FL_ONGROUND) ? HOW_JUMP : (pPlayer->pev->flags & FL_DUCKING) ? HOW_DUCK
		: th.pv.Make2D().IsLengthGreaterThan(100.0f) ? HOW_RUN : HOW_STAND;
	th.src = *src;
	return out;
}

void LsPlansThrown(CBasePlayer *pPlayer, CBaseEntity *pGrenade)
{
	int i = pPlayer->entindex();
	if (i < 1 || i > MAX_CLIENTS || !pGrenade)
		return;
	s_thrown[i].ent = pGrenade;
	s_thrown[i].pos = pGrenade->pev->origin;
	s_thrown[i].flying = true;
	s_flying++;
}

// Practice (bot_ls_practice): a grenade went off - the exact point for /savethrow's land=
void LsPlansPopped(CBaseEntity *pGrenade, const Vector &at)
{
	for (int i = 1; i <= MAX_CLIENTS; i++)
	{
		P::Thrown &t = s_thrown[i];
		if (t.flying && !t.popped && (CBaseEntity *)t.ent == pGrenade)
		{
			t.pos = at;
			t.popped = true;
		}
	}
}

static void ToLineup(const P::Throw &t, LsLineup *out)
{
	out->id = t.id;
	out->kind = t.kind;
	out->how = t.how;
	out->at = t.at;
	out->vel = t.vel;
	out->pv = t.pv;
	out->land = t.land;
	out->src = t.src;
	out->hasSrc = t.hasSrc;
	out->rel = t.rel;
	out->hasRel = t.hasRel;
	out->pitch = t.pitch;
	out->yaw = t.yaw;
	out->r = t.r;
	out->n = t.n;
	out->side = t.side;
	Q_strlcpy(out->name, t.name.c_str());
	Q_strlcpy(out->tip, t.tip.c_str());
}

// A saved throw or library lineup by id (read again first if its file changed)
bool LsPlansLineup(int id, LsLineup *out)
{
	if (!gpGlobals->mapname)
		return false;
	P::NewMap();
	P::Load();
	const P::Throw *t = P::FindThrow(id);
	if (!t)
		return false;
	ToLineup(*t, out);
	return true;
}

// The ids of all of them: the person's, then the library's
int LsPlansLineupIds(int *ids, int most)
{
	if (!gpGlobals->mapname)
		return 0;
	P::NewMap();
	P::Load();
	int n = 0;
	for (const P::Throw &t : s_throws)
		if (n < most)
			ids[n++] = t.id;
	for (const P::Throw &t : s_lib)
		if (n < most)
			ids[n++] = t.id;
	return n;
}

// ---- ls_plan -------------------------------------------------------------------------------

// the rest of the command's words, from one on
static std::string Rest(int from, int to = 99)
{
	std::string out;
	for (int i = from; i < CMD_ARGC() && i < to; i++)
		out += (out.empty() ? "" : " ") + std::string(CMD_ARGV(i));
	return out;
}

// A throw line with this id in the text (the map's own file: one of the person's saved throws)
static bool HasThrowLine(const std::string &text, int id)
{
	char tag[32];
	Q_snprintf(tag, sizeof(tag), " id=%d ", id);
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		size_t end = nl == std::string::npos ? text.size() : nl + 1;
		std::string line = text.substr(pos, end - pos);
		pos = end;
		size_t s = line.find_first_not_of(" \t");
		size_t nm = line.find(" name="), tg = line.find(tag);
		if (s != std::string::npos && line.compare(s, 6, "throw ") == 0 && tg != std::string::npos && (nm == std::string::npos || tg < nm))
			return true;
	}
	return false;
}

// savethrow <player> [name]: their last throw, kept in the map's own file (a fallback book in play isn't
// copied into it: the file holds the person's throws, and the book plays on with them - ReadFile)
void P::CmdSave()
{
	int i = Q_atoi(CMD_ARGV(2));
	CBasePlayer *p = (i >= 1 && i <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(i) : nullptr;
	Thrown *th = p ? &s_thrown[i] : nullptr;
	if (!th || th->uid != Uid(p) || th->time > gpGlobals->time || gpGlobals->time - th->time > 60.0f)
	{
		Answer("savethrow none");
		return;
	}
	if (!th->landed)
	{
		Answer("savethrow flying");
		return;
	}
	std::string text;
	bool there = ReadOwn(&text);
	if (there && (int)text.size() >= MAX_FILE - 1024)
	{
		Answer("savethrow full");
		return;
	}
	// (the throws loaded now: the person's and any of the book's, so the new id is unique among them; the
	// full and name checks count only the person's own)
	Load();
	int ownThrows = 0;
	for (const Throw &t : s_throws)
		if (there && HasThrowLine(text, t.id))
			ownThrows++;
	if (ownThrows >= MAX_THROWS)
	{
		Answer("savethrow full");
		return;
	}
	// where they stood: off the floor, where the jump began
	Vector at = th->at;
	if (th->how == HOW_JUMP)
	{
		float t = clamp((268.0f - float(th->pv.z)) / 800.0f, 0.0f, 0.7f);
		at = at - Vector(th->pv.x, th->pv.y, 0.0f) * t;
		TraceResult tr;
		UTIL_TraceHull(th->at, Vector(at.x, at.y, th->at.z), ignore_monsters, head_hull, p->edict(), &tr);
		at = tr.vecEndPos;
		UTIL_TraceHull(at, at - Vector(0, 0, 120.0f), ignore_monsters, head_hull, p->edict(), &tr);
		at = tr.vecEndPos + Vector(0, 0, 18.0f);
	}
	// somewhere a bot can stand
	CNavArea *area = TheNavAreaGrid.GetNearestNavArea(&at);
	Vector on;
	if (area)
		area->GetClosestPointOnArea(&at, &on);
	if (!area || (on - at).Make2D().IsLengthGreaterThan(32.0f) || Q_fabs(on.z - at.z) > 80.0f)
	{
		Answer("savethrow nonav");
		return;
	}
	std::string name = CleanName(Rest(3).c_str());
	int id = 1;
	for (const Throw &t : s_throws)
		id = Q_max(id, t.id + 1);
	if (Plain(name.c_str()).empty())
	{
		const char *kind = th->kind == WEAPON_FLASHBANG ? "Flash" : th->kind == WEAPON_SMOKEGRENADE ? "Smoke" : "HE";
		name = UTIL_VarArgs("%s %d", kind, id);
	}
	for (const Throw &t : s_throws)
	{
		if (there && Plain(t.name.c_str()) == Plain(name.c_str()) && HasThrowLine(text, t.id))
		{
			Answer("savethrow taken %s", name.c_str());
			return;
		}
	}
	// (src: where the grenade really left the hand, for an exact rethrow; the speed to the hundredth for the same)
	char line[520];
	// (a jump throw: at= is where the jump started - where to stand - and rel= where they were when it left the hand)
	char rel[64] = "";
	if (th->how == HOW_JUMP)
		Q_snprintf(rel, sizeof(rel), " rel=%.2f,%.2f,%.2f", th->at.x, th->at.y, th->at.z);
	Q_snprintf(line, sizeof(line), "throw id=%d kind=%s at=%.1f,%.1f,%.1f view=%.2f,%.2f vel=%.2f,%.2f,%.2f pv=%.1f,%.1f,%.1f land=%.0f,%.0f,%.0f how=%s src=%.2f,%.2f,%.2f%s name=%s\n",
		id, NadeName(th->kind), at.x, at.y, at.z, th->pitch, th->yaw, th->vel.x, th->vel.y, th->vel.z, th->pv.x, th->pv.y, th->pv.z,
		th->pos.x, th->pos.y, th->pos.z, s_howName[th->how], th->src.x, th->src.y, th->src.z, rel, name.c_str());
	if (!there)
		text = "lsp 1\n// Loner-Strike tactics (the app's Tactics page; /savethrow in a game)\n";
	if (!text.empty() && text[text.size() - 1] != '\n')
		text += "\n";
	// (a throw line anywhere but in the middle of a plan's lines reads the same: at the end is fine)
	text += line;
	if (!WriteFile(text))
	{
		Answer("savethrow write");
		return;
	}
	Load();
	Note("savethrow by=%d id=%d kind=%s how=%s name=\"%s\"", i, id, NadeName(th->kind), s_howName[th->how], name.c_str());
	Answer("savethrow ok %s", name.c_str());
}

// delthrow <name>: one of the person's saved throws out of the map's own file (a book's throws aren't theirs)
void P::CmdDelete()
{
	std::string want = Plain(Rest(2).c_str());
	std::string text, out;
	if (!ReadOwn(&text))
	{
		Answer("delthrow none");
		return;
	}
	Load();
	int id = 0;
	std::string name;
	for (const Throw &t : s_throws)
	{
		if (Plain(t.name.c_str()) == want && HasThrowLine(text, t.id))
		{
			id = t.id;
			name = t.name;
		}
	}
	if (!id)
	{
		Answer("delthrow none");
		return;
	}
	char tag[32];
	Q_snprintf(tag, sizeof(tag), " id=%d ", id);
	size_t pos = 0;
	while (pos < text.size())
	{
		size_t nl = text.find('\n', pos);
		size_t end = nl == std::string::npos ? text.size() : nl + 1;
		std::string line = text.substr(pos, end - pos);
		pos = end;
		size_t s = line.find_first_not_of(" \t");
		size_t nm = line.find(" name="), tg = line.find(tag);
		if (s != std::string::npos && line.compare(s, 6, "throw ") == 0 && tg != std::string::npos && (nm == std::string::npos || tg < nm))
			continue;
		out += line;
	}
	if (!WriteFile(out))
	{
		Answer("delthrow write");
		return;
	}
	Load();
	Answer("delthrow ok %s", name.c_str());
}

// ---- a person's trail ----------------------------------------------------------------------
// The way to their part of the side's plan, for gm_trail to draw on the floor for them: the nav's shortest
// way from where they stand through the stops still ahead to the last one (the spot), what a wait there
// is, and the plan's and part's names. A person in Career with a position (bot_ls_you_kind) has their
// group; anyone else is shown the part a bot fewer than it wants is on (where one more helps most; their
// position's kind first), no bot moved for it. A bot is shown its own part, or with "person" what a person
// in its place would be shown (a bench check: there's no person on a bench). A CT rotation: the hit site,
// unless the part's told to stay.

struct TrailState
{
	int uid = 0, team = 0, round = -1, plan = -1, group = -1, stop = 1;
	bool rot = false;
	float hereAt = 0.0f;
	char said[96] = "";			// (what was last logged for them)
};
static TrailState s_trail[MAX_CLIENTS + 1];
static const int TRAIL_POINTS = 40;

static int TrailSuggest(int team, CBasePlayer *p)
{
	const P::Side &s = s_side[P::Slot(team)];
	const std::vector<P::Group> &gs = s.plan.groups;
	int ng = Q_min((int)gs.size(), MAX_GROUPS);
	if (ng <= 0)
		return -1;
	int in[MAX_GROUPS] = {};
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CBasePlayer *o = UTIL_PlayerByIndex(i);
		if (!OnTeam(o, team) || o == p)
			continue;
		if (o->IsBot())
		{
			const P::Bot *b = P::Of(static_cast<CCSBot *>(o));
			if (b && b->phase != PH_OUT && b->group < ng)
				in[b->group]++;
		}
		else
		{
			// (another person: the group that's theirs, else the one their trail showed them)
			int og = -1;
			for (int k = 0; k < LS_PEOPLE && og < 0; k++)
				if (s.you[k] >= 0 && s.you[k] < ng && s.youUid[k] == Uid(o))
					og = s.you[k];
			if (og >= 0)
				in[og]++;
			else if (s_trail[i].uid == Uid(o) && s_trail[i].plan == s.planSerial && s_trail[i].group >= 0 && s_trail[i].group < ng)
				in[s_trail[i].group]++;
		}
	}
	int kind = LsPersonKind(p);
	int best = -1;
	float bestScore = -1e9f;
	for (int g = 0; g < ng; g++)
	{
		if (gs[g].stops.empty() || NoWay(gs[g].stops.back().at))
			continue;
		// (short of what it wants most; then its position; then the plan's order: priority, the bigger)
		float score = 10.0f * float(gs[g].count - in[g]) + (kind > 0 && gs[g].kind == kind ? 25.0f : 0.0f) - 0.5f * float(gs[g].pri) + 0.1f * float(gs[g].count);
		if (score > bestScore)
		{
			bestScore = score;
			best = g;
		}
	}
	return best;
}

static bool TrailWaitOver(const P::Side &s, const P::Stop &st, float hereAt)
{
	if (st.until > 0.0f && P::RoundTime() >= st.until)
		return true;
	if (hereAt <= 0.0f)
		return false;
	if (st.meet >= 0)
		return s.meets > st.meet;
	if (P::Ended(s, st.orBits, hereAt))
		return true;
	if (st.secs > 0.0f && gpGlobals->time - hereAt >= st.secs)
		return true;
	if (st.group >= 0)
		return gpGlobals->time - hereAt > 25.0f;
	return st.secs <= 0.0f && st.until <= 0.0f;
}

// A floor spot for a point of the way: on the nav there, at its height
static Vector TrailFloor(CNavArea *area, const Vector &at)
{
	Vector out = at;
	if (area)
		out.z = area->GetZ(&out);
	return out;
}

// The nav's shortest way between two spots, as the middles of the edges it crosses (the end included)
static void TrailLeg(const Vector &from, const Vector &to, std::vector<Vector> &pts)
{
	Vector f = from, t = to;
	CNavArea *a = TheNavAreaGrid.GetNearestNavArea(&f);
	CNavArea *b = TheNavAreaGrid.GetNearestNavArea(&t);
	ShortestPathCost cost;
	if (!a || !b || a == b || !NavAreaBuildPath(a, b, &t, cost))
	{
		pts.push_back(TrailFloor(b, to));
		return;
	}
	std::vector<Vector> back;
	back.push_back(TrailFloor(b, to));
	int guard = 0;
	for (CNavArea *area = b; area && area != a && area->GetParent() && guard < 500; area = area->GetParent(), guard++)
	{
		CNavArea *prev = area->GetParent();
		NavTraverseType how = area->GetParentHow();
		Vector c = *area->GetCenter();
		if (how <= GO_WEST)
		{
			// (where along the edge: the nearest to the point after it, off the walls - a big area's edge
			// middle zigzags)
			float half;
			prev->ComputePortal(area, (NavDirType)how, &c, &half);
			float room = half > 24.0f ? half - 16.0f : 0.0f;
			const Vector &after = back.back();
			if (how == GO_NORTH || how == GO_SOUTH)
				c.x = clamp(after.x, c.x - room, c.x + room);
			else
				c.y = clamp(after.y, c.y - room, c.y + room);
			c = TrailFloor(prev, c);
		}
		back.push_back(c);
	}
	for (auto it = back.rbegin(); it != back.rend(); ++it)
		pts.push_back(*it);
}

static std::string TrailClean(const std::string &in)
{
	std::string out;
	for (char c : in)
		if (c != '|' && c != '"' && c != ';' && (unsigned char)c >= 32 && out.size() < 40)
			out += c;
	return out;
}

// ls_plan trail <player> [person] -> ls_plan_trail
//   "<player> <ver> none <why>"  (dead, noplan, nogroup)
//   "<player> <ver> <state> <stop>/<stops> <wait> <value>|<plan>|<part>|<place>|<x y z of the spot>|<x y z>..."
//   state: go (on the way), wait (at a wait of the plan's), there (at the spot), rotate (CTs, to the hit site);
//   wait (the stop they're going to or at): u <secs into the round it's over>, s <secs left>, m (the team
//   meets there), g (a group's coming), - none; the points: the way from their feet, 40 at most
static void TrailAnswer(int i, bool asPerson)
{
	char head[160];
	CBasePlayer *p = (i >= 1 && i <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(i) : nullptr;
	auto none = [&](const char *why)
	{
		Q_snprintf(head, sizeof(head), "%d %d none %s", i, s_trailVer, why);
		CVAR_SET_STRING("ls_plan_trail", head);
	};
	if (!p || FNullEnt(p->pev) || !p->IsAlive() || (p->m_iTeam != CT && p->m_iTeam != TERRORIST))
		return none("dead");
	int team = p->m_iTeam;
	P::Side &s = s_side[P::Slot(team)];
	int ng = Q_min((int)s.plan.groups.size(), MAX_GROUPS);
	if (!s.on || ng <= 0 || !s.assigned)
		return none("noplan");
	TrailState &t = s_trail[i];
	int uid = Uid(p);
	if (t.uid != uid || t.round != LsRoundSerial() || t.plan != s.planSerial || t.team != team)
	{
		char said[96];
		Q_strlcpy(said, t.said);
		t = TrailState();
		Q_strlcpy(t.said, said);
		t.uid = uid;
		t.round = LsRoundSerial();
		t.plan = s.planSerial;
		t.team = team;
	}
	int g = -1;
	if (p->IsBot() && !asPerson)
	{
		const P::Bot *b = P::Of(static_cast<CCSBot *>(p));
		g = b ? b->group : -1;
	}
	else
		for (int k = 0; k < LS_PEOPLE && g < 0; k++)
			if (s.you[k] >= 0 && s.you[k] < ng && s.youUid[k] == uid)
				g = s.you[k];
	if (g < 0)
		g = (t.group >= 0 && t.group < ng) ? t.group : TrailSuggest(team, p);
	if (g < 0 || s.plan.groups[g].stops.empty())
		return none("nogroup");
	const P::Group &gr = s.plan.groups[g];
	if (g != t.group)
	{
		t.group = g;
		t.stop = gr.stops.size() > 1 ? 1 : 0;
		t.hereAt = 0.0f;
	}
	// what's still ahead
	std::vector<P::Stop> ahead;
	const char *state = "go";
	bool rot = team == CT && s.rotated && s.rotSite >= 0 && s.rotSite < TheCSBots()->GetZoneCount() && gr.site != s.rotSite && !gr.stays;
	Vector me = p->pev->origin;
	if (rot)
	{
		P::Stop st;
		st.at = OnNav(TheCSBots()->GetZone(s.rotSite)->m_center);
		st.act = PA_HOLD;
		ahead.push_back(st);
		state = "rotate";
	}
	else
	{
		int n = (int)gr.stops.size();
		while (t.stop < n - 1)
		{
			const P::Stop &st = gr.stops[t.stop];
			const Vector &next = gr.stops[t.stop + 1].at;
			float d = float((me - st.at).Length2D());
			bool at = d < 140.0f && Q_fabs(me.z - st.at.z) < 100.0f;
			// (gone by it: off it, and nearer the next one than it is)
			bool past = !at && d > 250.0f && float((me - next).Length2D()) < 0.7f * float((st.at - next).Length2D());
			if (st.act == PA_WAIT && !past)
			{
				if (at && t.hereAt <= 0.0f)
					t.hereAt = gpGlobals->time;
				if (!TrailWaitOver(s, st, t.hereAt))
				{
					if (at)
						state = "wait";
					break;
				}
			}
			else if (!at && !past)
				break;
			t.stop++;
			t.hereAt = 0.0f;
		}
		for (int k = t.stop; k < n; k++)
			ahead.push_back(gr.stops[k]);
		const Vector &spot = gr.stops.back().at;
		if (t.stop >= n - 1 && (me - spot).Length2D() < 160.0f && Q_fabs(me.z - spot.z) < 100.0f)
			state = "there";
	}
	// the way, from their feet
	std::vector<Vector> pts;
	Vector from = me;
	CNavArea *mine = TheNavAreaGrid.GetNearestNavArea(&from);
	pts.push_back(TrailFloor(mine, me));
	for (const P::Stop &st : ahead)
	{
		TrailLeg(from, st.at, pts);
		from = st.at;
		if ((int)pts.size() > TRAIL_POINTS * 3)
			break;
	}
	// (points under 48 apart dropped; the nearest 40 kept - it's asked for again as they walk)
	std::vector<Vector> way;
	for (const Vector &v : pts)
		if (way.empty() || (v - way.back()).IsLengthGreaterThan(48.0f))
			way.push_back(v);
	if ((int)way.size() > TRAIL_POINTS)
		way.resize(TRAIL_POINTS);
	// the wait at the stop they're going to (or at)
	char wait = '-';
	float value = 0.0f;
	if (!rot && !ahead.empty() && ahead.front().act == PA_WAIT)
	{
		const P::Stop &st = ahead.front();
		if (st.until > 0.0f)
			wait = 'u', value = st.until;
		else if (st.secs > 0.0f)
			wait = 's', value = t.hereAt > 0.0f ? Q_max(0.0f, st.secs - (gpGlobals->time - t.hereAt)) : st.secs;
		else if (st.meet >= 0)
			wait = 'm';
		else if (st.group >= 0)
			wait = 'g';
	}
	const Vector spot = ahead.empty() ? gr.stops.back().at : ahead.back().at;
	std::string place = PlaceName(spot);
	std::string part = TrailClean(gr.name);
	std::string out;
	Q_snprintf(head, sizeof(head), "%d %d %s %d/%d %c %.0f|", i, s_trailVer, state, rot ? 0 : t.stop, (int)gr.stops.size() - 1, wait, value);
	out = head;
	out += TrailClean(s.plan.name) + "|" + part + "|" + (place.empty() ? "-" : place) + "|";
	char buf[48];
	Q_snprintf(buf, sizeof(buf), "%.0f %.0f %.0f|", spot.x, spot.y, spot.z);
	out += buf;
	for (size_t k = 0; k < way.size(); k++)
	{
		Q_snprintf(buf, sizeof(buf), "%s%.0f %.0f %.0f", k ? " " : "", way[k].x, way[k].y, way[k].z);
		out += buf;
	}
	CVAR_SET_STRING("ls_plan_trail", out.c_str());
	// (logged when what they're told changes: a bench check sees it per round)
	char said[96];
	Q_snprintf(said, sizeof(said), "%d %d %s %d %d", t.plan, g, state, t.stop, rot ? 1 : 0);
	if (Q_strcmp(said, t.said))
	{
		Q_strlcpy(t.said, said);
		P::Note("trail team=%s player=\"%s\" plan=\"%s\" group=%d part=\"%s\" place=%s state=%s stop=%d/%d wait=%c%.0f points=%d len=%d ver=%d%s time=%.1f",
			P::TeamName(team), STRING(p->pev->netname), s.plan.name.c_str(), g, part.c_str(), place.c_str(), state, rot ? 0 : t.stop,
			(int)gr.stops.size() - 1, wait, value, (int)way.size(), (int)out.size(), s_trailVer, p->IsBot() ? (asPerson ? " (a bot as a person)" : " (a bot)") : "", P::RoundTime());
	}
}

void Bot_LsPlanCommand()
{
	const char *what = CMD_ARGV(1);
	if (!TheCSBots() || !CSGameRules() || !gpGlobals->mapname)
		return;
	P::NewMap();
	if (FStrEq(what, "list"))
	{
		P::Load();
		for (const P::Plan &p : s_plans)
			CONSOLE_ECHO("%s  %s  (%d groups, %s%s)\n", P::TeamName(p.team), p.name.c_str(), (int)p.groups.size(),
				p.when == PW_PISTOL ? "pistol rounds" : p.when == PW_BROKE ? "when broke" : "any round", p.often == 0 ? ", only when asked" : "");
		for (int k = 0; k < 2 && !s_plans.empty(); k++)
			if (const char *why = P::WhyNot(P::TeamOf(k)))
				CONSOLE_ECHO("%s can't use plans now: %s\n", P::TeamName(P::TeamOf(k)), why);
		CONSOLE_ECHO("Plans from: T %s, CT %s\n", s_from[0].empty() ? "none" : s_from[0] == "book" ? s_fromBook.c_str() : s_from[0].c_str(),
			s_from[1].empty() ? "none" : s_from[1] == "book" ? s_fromBook.c_str() : s_from[1].c_str());
		CONSOLE_ECHO("%d plans. Now: T %s, CT %s\n", (int)s_plans.size(), s_side[0].on ? s_side[0].plan.name.c_str() : "none", s_side[1].on ? s_side[1].plan.name.c_str() : "none");
		return;
	}
	if (FStrEq(what, "reload"))
	{
		s_hash = 1;
		P::Load();
		return;
	}
	if (FStrEq(what, "throws"))
	{
		P::Load();
		std::string all;
		for (const P::Throw &t : s_throws)
		{
			CONSOLE_ECHO("%s (%s, %s)\n", t.name.c_str(), NadeName(t.kind), s_howName[t.how]);
			if (all.size() + t.name.size() < 120)
				all += (all.empty() ? "" : ", ") + t.name;
		}
		P::Answer("throws %d %s", (int)s_throws.size(), all.c_str());
		return;
	}
	// route <player>: the part of the side's plan this one has, for a mode's plugin that moves its bots itself
	// (ls_plan_route "<serial> <group> <in it> <its place in it> <stops>", a stop "x y z do secs": do g go,
	// w wait, h hold; secs its for=, else its until= as a negative number, else 0; "<serial> none": no part)
	if (FStrEq(what, "route"))
	{
		int i = Q_atoi(CMD_ARGV(2));
		CBasePlayer *p = (i >= 1 && i <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(i) : nullptr;
		const P::Bot *b = (p && p->IsBot()) ? P::Of(static_cast<CCSBot *>(p)) : nullptr;
		std::string out = std::to_string(++s_evSerial);
		if (!b || !s_side[P::Slot(p->m_iTeam)].on)
			out += " none";
		else
		{
			const P::Group &g = s_side[P::Slot(p->m_iTeam)].plan.groups[b->group];
			int in = 0;
			for (int k = 1; k <= gpGlobals->maxClients; k++)
			{
				CBasePlayer *o = UTIL_PlayerByIndex(k);
				const P::Bot *ob = (o && o->IsBot() && o->m_iTeam == p->m_iTeam) ? P::Of(static_cast<CCSBot *>(o)) : nullptr;
				in += ob && ob->group == b->group ? 1 : 0;
			}
			char buf[96];
			Q_snprintf(buf, sizeof(buf), " %d %d %d", b->group, in, b->slot);
			out += buf;
			for (size_t k = 0; k < g.stops.size(); k++)
			{
				const P::Stop &st = g.stops[k];
				Q_snprintf(buf, sizeof(buf), " %.0f %.0f %.0f %c %.0f", st.at.x, st.at.y, st.at.z, st.act == PA_WAIT ? 'w' : st.act == PA_HOLD ? 'h' : 'g',
					st.secs > 0.0f ? st.secs : st.until > 0.0f ? -st.until : 0.0f);
				out += buf;
			}
		}
		CVAR_SET_STRING("ls_plan_route", out.c_str());
		return;
	}
	// trail <player> [person]: the way to their part of the plan, for gm_trail (ls_plan_trail; TrailAnswer)
	if (FStrEq(what, "trail"))
	{
		TrailAnswer(Q_atoi(CMD_ARGV(2)), FStrEq(CMD_ARGV(3), "person"));
		return;
	}
	if (FStrEq(what, "savethrow"))
	{
		P::CmdSave();
		return;
	}
	if (FStrEq(what, "delthrow"))
	{
		P::CmdDelete();
		return;
	}
	if (FStrEq(what, "simstop"))
	{
		s_simLeft = 0;
		s_simWait = false;
		for (int k = 0; k < 2; k++)
			s_mem[k].force = 0;
		P::Answer("sim stopped");
		return;
	}
	if (FStrEq(what, "sim"))
	{
		int rounds = Q_atoi(CMD_ARGV(2));
		P::Load();
		if (CMD_ARGC() < 5 || rounds < 1 || rounds > 500)
		{
			P::Answer("sim usage ls_plan sim <rounds> <T plan|none|book> <CT plan|none|book>");
			return;
		}
		for (int k = 0; k < 2; k++)
		{
			const char *v = CMD_ARGV(3 + k);
			if (!FStrEq(v, "none") && !FStrEq(v, "book") && !P::Find(P::TeamOf(k), v))
			{
				P::Answer("sim noplan %s", v);
				return;
			}
		}
		for (int k = 0; k < 2; k++)
		{
			const char *v = CMD_ARGV(3 + k);
			P::Memory m;
			m.force = FStrEq(v, "none") ? 2 : FStrEq(v, "book") ? 3 : 1;
			m.forceName = v;
			m.forceLeft = -1;
			s_mem[k] = m;
		}
		s_results.clear();
		s_simLeft = rounds;
		s_simDone = s_simWins[0] = s_simWins[1] = 0;
		s_simWait = true;
		// (this round doesn't count; a fresh start)
		s_ended = true;
		CVAR_SET_FLOAT("sv_restart", 1.0f);
		SimPrint("LS_PLANSIM_START", UTIL_VarArgs("{\"rounds\":%d,\"map\":\"%s\",\"t\":\"%s\",\"ct\":\"%s\"}", rounds, s_map,
			CleanName(CMD_ARGV(3)).c_str(), CleanName(CMD_ARGV(4)).c_str()));
		P::Answer("sim started");
		return;
	}
	int team = TeamWord(CMD_ARGV(2));
	if (!team)
	{
		P::Answer("usage list | reload | throws | call <t|ct> <odds> <words> | forget <t|ct> | force <t|ct> <plan|none|book|off> [rounds] | sim <rounds> <t> <ct> | simstop | savethrow <player> [name] | delthrow <name>");
		return;
	}
	P::Memory &m = s_mem[P::Slot(team)];
	if (FStrEq(what, "forget"))
	{
		bool had = s_side[P::Slot(team)].on || !m.call.empty();
		m.call.clear();
		P::Drop(team, "told to");
		P::Answer("forget %s", had ? "ok" : "none");
	}
	else if (FStrEq(what, "go"))
	{
		bool on = s_side[P::Slot(team)].on;
		s_side[P::Slot(team)].goAt = gpGlobals->time;
		P::Answer("go %s", on ? "ok" : "none");
	}
	else if (FStrEq(what, "force"))
	{
		P::Load();
		std::string v = CleanName(CMD_ARGV(3));
		int kind = FStrEq(v.c_str(), "off") ? 0 : FStrEq(v.c_str(), "none") ? 2 : FStrEq(v.c_str(), "book") ? 3 : 1;
		if (kind == 1 && !P::Find(team, v))
		{
			P::Answer("force noplan %s", v.c_str());
			return;
		}
		m.force = kind;
		m.forceName = v;
		m.forceLeft = CMD_ARGC() > 4 && Q_atoi(CMD_ARGV(4)) > 0 ? Q_atoi(CMD_ARGV(4)) : -1;
		P::Answer("force ok %s", v.c_str());
	}
	else if (FStrEq(what, "call"))
	{
		// a person's "let's do long split": now, or next round when this one's over
		P::Load();
		P::Plan *p = (P::Usable(team) && cv_bot_ls_plans.value > 0.0f) ? P::Match(team, Rest(4).c_str()) : nullptr;
		if (!p)
		{
			P::Answer("call none");
			return;
		}
		P::Plan plan = *p;
		int odds = clamp(Q_atoi(CMD_ARGV(3)), 0, 100);
		if (TheCSBots()->IsRoundOver() || TheCSBots()->IsBombPlanted() || !s_picked)
		{
			m.call = plan.name;
			m.callOdds = odds;
			P::Answer("call next %s", plan.name.c_str());
			return;
		}
		P::Drop(team, "another was called");
		P::Side &s = s_side[P::Slot(team)];
		s.odds = odds;
		P::Start(team, plan, "called", false);
		// (the newest word from a person wins over what they said before)
		CCSBot::LsPlanCalled(team);
		if (!CSGameRules()->IsFreezePeriod())
			P::Assign(team, P::RoundTime() > 4.0f);
		P::Answer("call ok %s", plan.name.c_str());
	}
	else
		P::Answer("usage");
}

// A plan called by a person: the site call and orders from before it are over
void CCSBot::LsPlanCalled(int team)
{
	CCSBot *bots[MAX_CLIENTS];
	int n = P::Members(team, bots, MAX_CLIENTS);
	for (int i = 0; i < n; i++)
	{
		CCSBot *me = bots[i];
		me->m_lsCallRound = -1;
		me->m_lsCallSkipRound = -1;
		me->m_lsPushRound = -1;
		me->m_lsPlantOrderRound = -1;
		if (me->m_lsOrder.kind)
		{
			me->m_lsOrder = LsOrder();
			me->pev->vuser1.x = 0.0f;
			me->m_lsPuppet.followUntil = 0.0f;
			if (me->IsFollowing())
				me->StopFollowing();
		}
	}
}

// Where the CTs' plan this round holds (Zombie Plague's humans: the holdouts it names): the last stop of
// each group and any hold on the way. False: no plan this round
bool LsPlanHoldouts(std::vector<Vector> *out)
{
	out->clear();
	if (!s_side[1].on)
		return false;
	for (const P::Group &g : s_side[1].plan.groups)
		for (size_t k = 1; k < g.stops.size(); k++)
			if (k + 1 == g.stops.size() || g.stops[k].act == PA_HOLD)
				out->push_back(OnNav(g.stops[k].at));
	return !out->empty();
}

bool LsTradeSwingSpot(CCSBot *me, const Vector &foe, const Vector &mate, float most, Vector *out)
{
	return P::SwingSpot(me, foe, mate, most, out);
}

bool LsPlanTrading(CCSBot *me)
{
	const P::Bot *b = P::Of(me);
	return b && gpGlobals->time < b->tradeUntil;
}
