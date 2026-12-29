/*
*
*   Loner-Strike additions to the CZ bots: a person's fun orders and party games (gm_botchat
*   sends them). Each family has its own switch (0: the command is ignored):
*
*   bot_ls_conga       1  follow <id> ... gap <units>: single file on the leader's own trail
*   bot_ls_exact_aim   1  aimat / shootmate: an exact aim, no aim error
*   bot_ls_face        1  face
*   bot_ls_weaponlock  1  weaponlock: only that gun or kind of gun
*   bot_ls_stunts      1  buy, backward, headstand, highspot, pickup, followfoe
*   bot_ls_boost       1  boost
*   bot_ls_duel        1  duel, spectate
*   bot_ls_sprint      1  sprint (race)
*   bot_ls_shadow      1  shadow (trade)
*   bot_ls_hidespot    1  hide
*   bot_ls_seek        1  seek
*
*   ls_bot <id> aimat <x> <y> <z> [secs 3]          exact aim at a point (shot at: it ends)
*   ls_bot <id> shootmate <player> [secs 2]         aim low on their body and fire when on them
*   ls_bot <id> face <player> [secs 3]              look them in the eyes (a bow, a duel to watch)
*   ls_bot <id> weaponlock <what> [secs]            only that: pistol, shotgun, smg, rifle, sniper,
*                                                   machinegun, or one gun by name (deagle, awp,
*                                                   knife, hegren...); off ends it; no secs: the round
*   ls_bot <id> buy <alias> [alias...]              its own buy (hegren, flash, sgren, deagle,
*                                                   vesthelm, ak47...; allnades: 2 flashes, HE, smoke)
*   ls_bot <id> backward [secs 6]                   walks facing away from where it's going
*   ls_bot <id> headstand <player> [secs 15]        onto their head and stays there
*   ls_bot <id> highspot [radius 800] [hold 10]     the highest place it can walk to nearby
*   ls_bot <id> hide [secs 60] [radius 1500]        a hiding spot away from everyone, out of
*                                                   sight; crouched and silent, holding fire
*   ls_bot <id> pickup [radius 800]                 the nearest gun it can see (its own primary
*                                                   dropped for a primary)
*   ls_bot <id> followfoe <player> [secs 20]        follows anyone, an enemy too, holding fire
*   ls_bot <id> boost <player> [secs 30]            over to them, crouched dead still for them to
*                                                   stand on; ends a second after they step off
*                                                   (10 s to get on), or when it's shot at
*   ls_bot <id> duel <player> [secs 60]             a knife fight with only them; nobody else
*                                                   shoots either of them meanwhile; each hit is
*                                                   an event (real 0: a teammate with ff off -
*                                                   the swing only, the plugin keeps score)
*   ls_bot <id> spectate <player> [radius <u>] [secs 30]   circles them at a distance, watching
*   ls_bot <id> sprint <x> <y> <z> [secs 90]        (also: race) knife out, the fastest way
*                                                   there, no fights; the arrival is an event
*   ls_bot <id> shadow <player> [secs 60]           (also: trade) 150-300 behind them watching
*                                                   where they look; they die: onto the killer
*   ls_bot <id> seek [secs 90] [radius 4000]        searches the hiding spots, nearest unvisited
*                                                   first, holding fire; each find is an event
*   ls_bot <id> stunt_stop                          all of the above off (so do release, release bc)
*
*   Durations also take "for <secs>" (300 at most). Events (the server log, and the cvar
*   ls_bot_ev "<serial> <what> ..." for plugins that poll):
*     "<seeker>" triggered "ls_found" against "<player>"           found <seeker> <player>
*     "<racer>" triggered "ls_race_done" (time "12.34")            race <racer> <secs>
*     "<bot>" triggered "ls_duel_hit" against "<player>" (real "1")   duelhit <bot> <player> <real>
*     "<bot>" triggered "ls_stunt_end" (what "boost") (why "off")  end <bot> <what> <why>
*
*/

#include "precompiled.h"
#include <map>
#include <vector>
#include <algorithm>

cvar_t cv_bot_ls_conga      = { "bot_ls_conga", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_exact_aim  = { "bot_ls_exact_aim", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_weaponlock = { "bot_ls_weaponlock", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_stunts     = { "bot_ls_stunts", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_face       = { "bot_ls_face", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_boost      = { "bot_ls_boost", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_duel       = { "bot_ls_duel", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_sprint     = { "bot_ls_sprint", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_shadow     = { "bot_ls_shadow", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_hidespot   = { "bot_ls_hidespot", "1", 0, 0.0f, nullptr };
cvar_t cv_bot_ls_seek       = { "bot_ls_seek", "1", 0, 0.0f, nullptr };
cvar_t cv_ls_bot_ev         = { "ls_bot_ev", "", 0, 0.0f, nullptr };

enum LsStuntMode
{
	ST_NONE, ST_HEADSTAND, ST_HIDE, ST_PICKUP, ST_FOE, ST_BOOST, ST_DUEL, ST_SPECTATE, ST_RACE, ST_TRADE, ST_SEEK
};
static const char *const s_stModeName[] = { "", "headstand", "hide", "pickup", "followfoe", "boost", "duel", "spectate", "race", "trade", "seek" };

enum LsAimKind { AIM_NONE, AIM_POINT, AIM_MATE, AIM_FACE };
// (a kind of gun; LOCK_WEAPON + a weapon id: that gun)
enum LsLockKind { LOCK_NONE, LOCK_PISTOL, LOCK_SHOTGUN, LOCK_SMG, LOCK_RIFLE, LOCK_SNIPER, LOCK_MACHINEGUN, LOCK_WEAPON = 1000 };

struct LsStunt
{
	int userid = 0;
	// aim
	int aim = AIM_NONE;
	Vector aimAt;
	int aimWho = 0, aimUid = 0;
	float aimUntil = 0.0f, aimStart = 0.0f;
	// weapon lock
	int lock = LOCK_NONE;
	float lockUntil = 0.0f;				// -1: the round
	int lockRound = -1;
	float lockSwitchAt = 0.0f;
	// walking backwards
	float backUntil = 0.0f;
	// the movement stunt / game
	int mode = ST_NONE;
	int who = 0, whoUid = 0;
	Vector at;
	float until = 0.0f, start = 0.0f, next = 0.0f, lastOn = 0.0f, radius = 0.0f, ang = 0.0f;
	int phase = 0;
	float yaw = 0.0f, pitch = 0.0f;
	EntityHandle<CBaseEntity> ent;
	// trade: the killer
	int killer = 0, killerUid = 0;
	float killerUntil = 0.0f;
	// seek
	std::vector<unsigned int> seen;
	std::vector<int> found;
	unsigned int seekSpot = 0;
	// conga
	float gap = 0.0f;
	int congaLeader = 0;
	Vector crumb[64];
	int crumbHead = 0, crumbCount = 0;
	float congaBest = 1e9f, congaBestAt = 0.0f, congaPathUntil = 0.0f, congaRepathAt = 0.0f;
};

static LsStunt s_lsStunt[MAX_CLIENTS + 1];
static int s_lsEvSerial = 0;

static int LsStUid(const CBasePlayer *p)
{
	return p ? GETPLAYERUSERID(const_cast<CBasePlayer *>(p)->edict()) : 0;
}

static LsStunt *LsStOf(const CBasePlayer *p)
{
	int i = p ? const_cast<CBasePlayer *>(p)->entindex() : 0;
	if (i < 1 || i > MAX_CLIENTS || !s_lsStunt[i].userid || s_lsStunt[i].userid != LsStUid(p))
		return nullptr;
	return &s_lsStunt[i];
}

static LsStunt *LsStFor(CBasePlayer *p)
{
	int i = p->entindex();
	if (i < 1 || i > MAX_CLIENTS)
		return nullptr;
	LsStunt &s = s_lsStunt[i];
	int uid = LsStUid(p);
	if (s.userid != uid)
	{
		s = LsStunt();
		s.userid = uid;
	}
	return &s;
}

static CBasePlayer *LsStPlayer(int idx, int uid)
{
	CBasePlayer *p = (idx >= 1 && idx <= gpGlobals->maxClients) ? UTIL_PlayerByIndex(idx) : nullptr;
	if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || LsStUid(p) != uid)
		return nullptr;
	return p;
}

void LsStuntRegisterCVars()
{
	CVAR_REGISTER(&cv_bot_ls_conga);
	CVAR_REGISTER(&cv_bot_ls_exact_aim);
	CVAR_REGISTER(&cv_bot_ls_weaponlock);
	CVAR_REGISTER(&cv_bot_ls_stunts);
	CVAR_REGISTER(&cv_bot_ls_face);
	CVAR_REGISTER(&cv_bot_ls_boost);
	CVAR_REGISTER(&cv_bot_ls_duel);
	CVAR_REGISTER(&cv_bot_ls_sprint);
	CVAR_REGISTER(&cv_bot_ls_shadow);
	CVAR_REGISTER(&cv_bot_ls_hidespot);
	CVAR_REGISTER(&cv_bot_ls_seek);
	CVAR_REGISTER(&cv_ls_bot_ev);
}

void LsStuntMapStart()
{
	for (int i = 0; i <= MAX_CLIENTS; i++)
		s_lsStunt[i] = LsStunt();
}

// ---- small helpers -------------------------------------------------------------------------

static bool LsIsNum(const char *s)
{
	if (!s || !s[0])
		return false;
	char *end = nullptr;
	strtod(s, &end);
	return end && *end == '\0';
}

// The number at that place (else the fallback: a word, or nothing there)
static float LsStNum(int i, float fallback)
{
	return (CMD_ARGC() > i && LsIsNum(CMD_ARGV(i))) ? float(Q_atof(CMD_ARGV(i))) : fallback;
}

// "<key> <number>" anywhere after the verb (else the fallback)
static float LsStKey(const char *key, float fallback)
{
	for (int i = 3; i + 1 < CMD_ARGC(); i++)
	{
		if (FStrEq(CMD_ARGV(i), key) && LsIsNum(CMD_ARGV(i + 1)))
			return float(Q_atof(CMD_ARGV(i + 1)));
	}
	return fallback;
}

// A duration: "for <secs>" first, else the number at that place, else the default; 300 at most
static float LsStSecs(int i, float fallback)
{
	float v = LsStKey("for", LsStNum(i, fallback));
	return clamp(v, 0.1f, 300.0f);
}

static void LsStEvent(const char *fmt, ...)
{
	char text[160], out[192];
	va_list ap;
	va_start(ap, fmt);
	Q_vsnprintf(text, sizeof(text), fmt, ap);
	va_end(ap);
	Q_snprintf(out, sizeof(out), "%d %s", ++s_lsEvSerial, text);
	CVAR_SET_STRING("ls_bot_ev", out);
}

static void LsStLogName(CBasePlayer *p, char *out, size_t size)
{
	Q_snprintf(out, size, "\"%s<%d><%s><%s>\"", STRING(p->pev->netname), LsStUid(p), GETPLAYERAUTHID(p->edict()), GetTeam(p->m_iTeam));
}

// A spot on the nav near a point (the point itself when the nav covers it)
static bool LsStOnNav(const Vector &pos, Vector *out)
{
	CNavArea *pArea = TheNavAreaGrid.GetNearestNavArea(&pos);
	if (!pArea)
		return false;
	pArea->GetClosestPointOnArea(&pos, out);
	return true;
}

static float LsStYaw(const Vector &from, const Vector &to)
{
	return UTIL_VecToYaw(to - from);
}

// ---- state ---------------------------------------------------------------------------------

bool CCSBot::LsStuntHoldFire() const
{
	const LsStunt *s = LsStOf(this);
	if (!s || s->mode == ST_NONE || gpGlobals->time >= s->until)
		return false;
	return s->mode == ST_HIDE || s->mode == ST_FOE || s->mode == ST_BOOST || s->mode == ST_DUEL || s->mode == ST_SPECTATE
		|| s->mode == ST_RACE || s->mode == ST_SEEK;
}

bool CCSBot::LsStuntActive() const
{
	const LsStunt *s = LsStOf(this);
	float now = gpGlobals->time;
	return s && ((s->mode != ST_NONE && now < s->until) || now < s->backUntil || s->gap > 0.0f);
}

bool CCSBot::LsStuntSilent() const
{
	const LsStunt *s = LsStOf(this);
	return s && s->mode == ST_HIDE && gpGlobals->time < s->until;
}

// Who this bot's enemy search takes (0 as usual, 1 not at all, 2 first): the duelists are left
// to each other by everyone; a bot holding fire for a game notices nobody; a trader's killer
int CCSBot::LsStuntThreat(const CBasePlayer *pPlayer) const
{
	float now = gpGlobals->time;
	// (someone else's duel: not ours to shoot)
	int j = const_cast<CBasePlayer *>(pPlayer)->entindex();
	if (j >= 1 && j <= MAX_CLIENTS)
	{
		const LsStunt &o = s_lsStunt[j];
		if (o.userid && o.mode == ST_DUEL && now < o.until && o.who != const_cast<CCSBot *>(this)->entindex() && LsStOf(pPlayer) == &o)
			return 1;
	}
	const LsStunt *s = LsStOf(this);
	if (!s)
		return 0;
	if (LsStuntHoldFire())
		return 1;
	if (s->killer && now < s->killerUntil && j == s->killer && LsStUid(pPlayer) == s->killerUid)
		return 2;
	return 0;
}

void CCSBot::LsStuntClear(const char *why)
{
	LsStunt *s = LsStOf(this);
	if (!s)
		return;
	if (s->mode != ST_NONE && why)
	{
		char me[96];
		LsStLogName(this, me, sizeof(me));
		UTIL_LogPrintf("%s triggered \"ls_stunt_end\" (what \"%s\") (why \"%s\")\n", me, s_stModeName[s->mode], why);
		LsStEvent("end %d %s %s", entindex(), s_stModeName[s->mode], why);
	}
	if (s->mode == ST_HIDE || s->mode == ST_BOOST || s->mode == ST_HEADSTAND)
		StandUp();
	if (s->mode == ST_FOE && IsFollowing())
		StopFollowing();
	s->mode = ST_NONE;
	s->until = 0.0f;
	s->aim = AIM_NONE;
	s->backUntil = 0.0f;
	s->seen.clear();
	s->found.clear();
}

// ---- weapon lock ---------------------------------------------------------------------------

static bool LsLockFits(int lock, int id)
{
	if (lock > LOCK_WEAPON)
		return id == lock - LOCK_WEAPON;
	WeaponClassType c = WeaponIDToWeaponClass(id);
	switch (lock)
	{
	case LOCK_PISTOL: return c == WEAPONCLASS_PISTOL;
	case LOCK_SHOTGUN: return c == WEAPONCLASS_SHOTGUN;
	case LOCK_SMG: return c == WEAPONCLASS_SUBMACHINEGUN;
	case LOCK_RIFLE: return c == WEAPONCLASS_RIFLE;
	case LOCK_SNIPER: return c == WEAPONCLASS_SNIPERRIFLE;
	case LOCK_MACHINEGUN: return c == WEAPONCLASS_MACHINEGUN;
	}
	return false;
}

// The gun it's locked to and has (nullptr: no lock, or none of that kind on it); a race or a
// duel is the knife's
CBasePlayerItem *CCSBot::LsStuntLockItem()
{
	return LsStuntLockItemOf(this);
}

// (any player: the game's SelectItem asks it too, so nothing else comes out of a locked bot's hands)
CBasePlayerItem *LsStuntLockItemOf(CBasePlayer *pPlayer)
{
	LsStunt *s = LsStOf(pPlayer);
	if (!s)
		return nullptr;
	float now = gpGlobals->time;
	CBasePlayerItem **m_rgpPlayerItems = pPlayer->m_rgpPlayerItems;
	if ((s->mode == ST_DUEL || s->mode == ST_RACE) && now < s->until)
		return m_rgpPlayerItems[KNIFE_SLOT];
	if (s->lock == LOCK_NONE || cv_bot_ls_weaponlock.value <= 0.0f)
		return nullptr;
	if (s->lockUntil < 0.0f ? s->lockRound != LsRoundSerial() : now >= s->lockUntil)
	{
		s->lock = LOCK_NONE;
		return nullptr;
	}
	for (int slot = 0; slot < MAX_ITEM_TYPES; slot++)
	{
		for (CBasePlayerItem *pItem = m_rgpPlayerItems[slot]; pItem; pItem = pItem->m_pNext)
		{
			if (LsLockFits(s->lock, pItem->m_iId))
				return pItem;
		}
	}
	return nullptr;
}

// ---- the exact aim (Upkeep, every frame) ---------------------------------------------------

bool CCSBot::LsStuntAimTick()
{
	LsStunt *s = LsStOf(this);
	if (!s)
		return false;
	float now = gpGlobals->time;
	// (crouched for a boost: not a twitch)
	if (s->mode == ST_BOOST && s->phase == 1 && now < s->until)
	{
		SetLookAngles(s->yaw, s->pitch);
		return true;
	}
	Vector at;
	bool recoil = false;
	if (s->mode == ST_DUEL && now < s->until)
	{
		CBasePlayer *pFoe = LsStPlayer(s->who, s->whoUid);
		if (!pFoe)
			return false;
		at = pFoe->pev->origin;
	}
	else if (s->aim != AIM_NONE && now < s->aimUntil && (s->aim == AIM_FACE ? cv_bot_ls_face.value : cv_bot_ls_exact_aim.value) > 0.0f)
	{
		if (s->aim == AIM_POINT)
		{
			at = s->aimAt;
			recoil = true;
		}
		else
		{
			CBasePlayer *pWho = LsStPlayer(s->aimWho, s->aimUid);
			if (!pWho)
			{
				s->aim = AIM_NONE;
				return false;
			}
			// (shooting a teammate: low on the body; facing: the eyes)
			at = (s->aim == AIM_MATE) ? pWho->pev->origin - Vector(0, 0, 10) : pWho->pev->origin + pWho->pev->view_ofs;
			recoil = s->aim == AIM_MATE;
		}
	}
	else
		return false;

	Vector ang = UTIL_VecToAngles(at - GetGunPosition());
	ang.x = 360.0f - ang.x;
	if (recoil)
	{
		ang.x -= pev->punchangle.x;
		ang.y -= pev->punchangle.y;
	}
	SetLookAngles(ang.y, ang.x);
	return true;
}

// On target within that many degrees (the shot's own direction, recoil and all)
static bool LsStOnTarget(CCSBot *me, const Vector &at, float degrees)
{
	UTIL_MakeVectors(me->pev->v_angle + me->pev->punchangle);
	Vector to = (at - me->GetGunPosition()).Normalize();
	return DotProduct(gpGlobals->v_forward, to) > cosf(degrees * float(M_PI) / 180.0f);
}

static void LsStFire(CCSBot *me)
{
	// (a pistol: pressed and let go in turn - a toggle of the buttons, which start over every think,
	// held it)
	if (!me->IsUsingPistol() || me->LsTriggerTap())
		me->PrimaryAttack();
}

// ---- conga: single file on the leader's trail (FollowState) --------------------------------

// A link down (one way) with a wall at its edge too high to step over: several followers at once
// jumped at dust2's over the tunnel ramp and got in each other's way, with the ramp round the corner.
// Worked out once a link per map
float LsLipCost(CNavArea *area, CNavArea *fromArea)
{
	if (area->IsConnected(fromArea, NUM_DIRECTIONS))
		return 0.0f;
	static std::map<unsigned int, bool> s_lip;
	static int s_for = -1;
	if (s_for != g_lsNavLoads)
	{
		s_for = g_lsNavLoads;
		s_lip.clear();
	}
	unsigned int key = fromArea->GetID() * 65536u + area->GetID();
	auto it = s_lip.find(key);
	if (it != s_lip.end())
		return it->second ? 2500.0f : 0.0f;
	bool lip = false;
	Vector a, b;
	fromArea->GetClosestPointOnArea(area->GetCenter(), &a);
	area->GetClosestPointOnArea(&a, &b);
	fromArea->GetClosestPointOnArea(&b, &a);
	a.z = fromArea->GetZ(&a);
	b.z = area->GetZ(&b);
	Vector dir = b - a;
	dir.z = 0.0f;
	if (dir.NormalizeInPlace() < 1.0f)
	{
		dir = *area->GetCenter() - *fromArea->GetCenter();
		dir.z = 0.0f;
		dir.NormalizeInPlace();
	}
	if (b.z < a.z - 30.0f)
	{
		Vector from = a - dir * 32.0f, to = b + dir * 32.0f;
		from.z = to.z = a.z + StepHeight + 4.0f;
		TraceResult tr;
		UTIL_TraceLine(from, to, ignore_monsters, ignore_glass, nullptr, &tr);
		lip = tr.fStartSolid || (tr.flFraction < 1.0f && tr.vecPlaneNormal.z < 0.7f);
	}
	s_lip[key] = lip;
	return lip ? 2500.0f : 0.0f;
}

// (a jump down is two spots on the path in the area below: the edge, and the bottom)
static bool LsDropAt(const Vector &edge, const Vector &bottom, float feet)
{
	return bottom.z < feet - 30.0f && bottom.z < edge.z - 30.0f;
}

bool CCSBot::LsAtDrop() const
{
	int i = m_pathIndex;
	return i > 0 && i + 1 < m_pathLength && m_path[i].area == m_path[i + 1].area && !m_path[i].ladder
		&& LsDropAt(m_path[i].pos, m_path[i + 1].pos, GetFeetZ()) && (m_path[i].pos - pev->origin).Make2D().IsLengthLessThan(40.0f);
}

// Pushing at a low wall along the edge of a drop it means to jump down (too high to step up, and the
// nav doesn't say to jump): jumped, as a person would, not found out by getting stuck on it
void CCSBot::LsLipJump()
{
	float now = gpGlobals->time;
	// (Zombie Escape: a step up too high to walk onto, on the path - a stair's side the nav enters from the floor beside it.
	// ze_dustwood_lb's stair at x -499..-462 has 36-wide steps, each linked from the floor beside it (area 53, z 65): the
	// path went in at the step 28 up and zombies "going for them" pressed at its side for minutes. Hopped up, as a player does)
	if (LsZeOn() && LsFight() && (pev->flags & FL_ONGROUND) && !IsUsingLadder() && !IsJumping())
	{
		int mi = entindex();
		static float s_stepAt[MAX_CLIENTS + 1];
		int i = m_pathIndex;
		if (mi >= 1 && mi <= MAX_CLIENTS && (now >= s_stepAt[mi] || s_stepAt[mi] > now + 1.0f) && i >= 1 && i < m_pathLength && !m_path[i].ladder
			&& pev->velocity.Make2D().IsLengthLessThan(40.0f))
		{
			s_stepAt[mi] = now + 0.25f;
			float feet = GetFeetZ();
			Vector np = m_path[i].pos;
			float rise = np.z - feet;
			Vector dir = np - pev->origin;
			dir.z = 0.0f;
			float far2 = dir.NormalizeInPlace();
			if (rise > StepHeight + 2.0f && rise < 44.0f && far2 < 64.0f)
			{
				Vector at(pev->origin.x, pev->origin.y, feet);
				TraceResult low, high;
				UTIL_TraceLine(at + Vector(0, 0, StepHeight - 2.0f), at + Vector(0, 0, StepHeight - 2.0f) + dir * 40.0f, ignore_monsters, edict(), &low);
				UTIL_TraceLine(at + Vector(0, 0, JumpCrouchHeight + 4.0f), at + Vector(0, 0, JumpCrouchHeight + 4.0f) + dir * 40.0f, ignore_monsters, edict(), &high);
				if (low.flFraction < 1.0f && high.flFraction >= 1.0f)
				{
					s_stepAt[mi] = now + 0.9f;
					StandUp();
					if (Jump(MUST_JUMP) && cv_bot_ls_trace.value > 0.0f)
					{
						char note[96];
						Q_snprintf(note, sizeof(note), "a hop up a step %.0f high onto area %d", rise, m_path[i].area ? m_path[i].area->GetID() : -1);
						LsTraceNote(note);
					}
				}
			}
		}
	}
	if ((now >= m_lsLipAt || m_lsLipAt > now + 1.0f) && LsFight() && !LsZeOn() && !LsDrRunner() && (pev->flags & FL_ONGROUND) && !IsUsingLadder())
	{
		m_lsLipAt = now + 0.2f;
		int i = m_pathIndex;
		if (i <= 0 || i >= m_pathLength || pev->velocity.Make2D().IsLengthGreaterThan(100.0f))
			return;
		float feet = GetFeetZ();
		bool edge = i + 1 < m_pathLength && m_path[i].area == m_path[i + 1].area && LsDropAt(m_path[i].pos, m_path[i + 1].pos, feet);
		bool bottom = m_path[i - 1].area == m_path[i].area && LsDropAt(m_path[i - 1].pos, m_path[i].pos, feet);
		if (!edge && !bottom)
			return;
		Vector dir = m_goalPosition - pev->origin;
		dir.z = 0.0f;
		if (dir.NormalizeInPlace() < 4.0f)
			return;
		Vector at(pev->origin.x, pev->origin.y, feet);
		TraceResult low, high;
		UTIL_TraceLine(at + Vector(0, 0, StepHeight + 2.0f), at + Vector(0, 0, StepHeight + 2.0f) + dir * 40.0f, ignore_monsters, edict(), &low);
		UTIL_TraceLine(at + Vector(0, 0, JumpCrouchHeight), at + Vector(0, 0, JumpCrouchHeight) + dir * 60.0f, ignore_monsters, edict(), &high);
		if (low.flFraction < 1.0f && low.vecPlaneNormal.z < 0.7f && high.flFraction >= 1.0f)
			Jump(MUST_JUMP);
	}
}

bool CCSBot::LsHeldStill() const
{
	float now = gpGlobals->time;
	return now < m_lsPuppet.holdUntil || IsAttacking() || IsUsingLadder() || m_isWaitingToTossGrenade || (CSGameRules() && CSGameRules()->IsFreezePeriod());
}

void CCSBot::LsFollowUnstick(float away, int n)
{
	char note[120];
	Q_snprintf(note, sizeof(note), "follow: stalled %d, leader %.0f off (path %d of %d, behind a friend %d)", n, away, m_pathIndex, m_pathLength, m_isWaitingBehindFriend ? 1 : 0);
	LsTraceNote(note);
	// the way again from here (it may have dropped or been pushed off the one it has); that didn't
	// help either: not through the next spot on it for a while
	CNavArea *pNext = m_pathIndex > 0 && m_pathIndex < m_pathLength ? m_path[m_pathIndex].area : nullptr;
	if (n >= 2 && pNext && pNext != m_lastKnownArea)
		LsForceBadArea(pNext, 10.0f);
	DestroyPath();
}

bool CCSBot::LsCongaTick(CBasePlayer *pLeader)
{
	LsStunt *s = LsStOf(this);
	// (only under a person's follow order: the brain's own follows - the carrier's, a rescue - as ever)
	if (!s || s->gap <= 0.0f || cv_bot_ls_conga.value <= 0.0f || !pLeader || !LsOrderActive() || m_lsOrder.kind != 2)
		return false;
	float now = gpGlobals->time;
	const int N = 64;
	if (s->congaLeader != pLeader->entindex())
	{
		s->congaLeader = pLeader->entindex();
		s->crumbHead = s->crumbCount = 0;
		s->congaBest = 1e9f;
		s->congaBestAt = now;
	}
	// the leader's trail: a crumb every 24 units they move (on the ground or in the air: a jump's
	// arc is followed too)
	Vector lead = pLeader->pev->origin;
	if (s->crumbCount == 0 || (s->crumb[(s->crumbHead + s->crumbCount - 1) % N] - lead).IsLengthGreaterThan(24.0f))
	{
		if (s->crumbCount == N)
		{
			s->crumbHead = (s->crumbHead + 1) % N;
			s->crumbCount--;
		}
		s->crumb[(s->crumbHead + s->crumbCount) % N] = lead;
		s->crumbCount++;
	}
	// crumbs reached go; and any crumb further on that's closer and in a straight line skips the
	// ones before it (a corner cut a little, never through a wall)
	while (s->crumbCount > 1)
	{
		Vector c = s->crumb[s->crumbHead];
		if ((c - pev->origin).Make2D().IsLengthLessThan(28.0f) && fabs(c.z - pev->origin.z) < 48.0f)
		{
			s->crumbHead = (s->crumbHead + 1) % N;
			s->crumbCount--;
			s->congaBest = 1e9f;
			s->congaBestAt = now;
			continue;
		}
		break;
	}

	float toLeader = float((lead - pev->origin).Make2D().Length());
	float leaderSpeed = float(pLeader->pev->velocity.Make2D().Length());

	// close enough: stands, facing the leader; backs off if they come back down the line
	if (toLeader < s->gap && fabs(lead.z - pev->origin.z) < 72.0f)
	{
		DestroyPath();
		ClearMovement();
		ResetStuckMonitor();
		m_lookAheadAngle = LsStYaw(pev->origin, lead);
		Vector away = pev->origin - lead;
		if (toLeader < s->gap * 0.6f && DotProduct(pLeader->pev->velocity.Make2D(), away.Make2D()) > 0.0f)
		{
			Vector back = pev->origin + away.Normalize() * 64.0f;
			MoveTowardsPosition(&back);
		}
		return true;
	}

	// the spot on the leader's trail a gap behind them: the path finder takes it there, so it
	// goes the way they went (through the same door, after the one ahead of it), never the
	// leader's own spot
	Vector target = lead;
	float acc = 0.0f;
	Vector prev = lead;
	for (int k = s->crumbCount - 1; k >= 0; k--)
	{
		Vector c = s->crumb[(s->crumbHead + k) % N];
		acc += float((c - prev).Length());
		prev = c;
		target = c;
		if (acc >= s->gap)
			break;
	}
	// (one that's stuck keeps the path it has, to get free of it: FollowState)
	// (and far behind, one that still ends about where they are is kept)
	if (HasPath() && (now < m_lsFollowFreeUntil || (toLeader > 600.0f && (target - GetPathEndpoint()).IsLengthLessThan(0.25f * toLeader))))
		s->congaRepathAt = now + 0.1f;
	else if (now >= s->congaRepathAt || !HasPath() || (target - s->crumb[(s->crumbHead + s->crumbCount - 1) % N]).IsLengthGreaterThan(1e6f))
	{
		s->congaRepathAt = now + 0.4f;
		CNavArea *pArea = TheNavAreaGrid.GetNearestNavArea(&target);
		if (!ComputePath(pArea, &target, FASTEST_ROUTE))
			ComputePath(TheNavAreaGrid.GetNearestNavArea(&lead), &lead, FASTEST_ROUTE);
	}
	// (its pace: a run to catch up, the leader's walk once in line)
	if (toLeader > s->gap + 150.0f || leaderSpeed > 150.0f)
		Run();
	else
		Walk();
	if (UpdatePathMovement(NO_SPEED_CHANGE) != PROGRESSING)
	{
		DestroyPath();
		MoveTowardsPosition(&target);
	}
	return true;
}

float CCSBot::LsCongaGap() const
{
	const LsStunt *s = LsStOf(this);
	return (s && cv_bot_ls_conga.value > 0.0f) ? s->gap : 0.0f;
}

void CCSBot::LsCongaSet(float gap)
{
	LsStunt *s = LsStFor(this);
	if (!s)
		return;
	s->gap = cv_bot_ls_conga.value > 0.0f ? clamp(gap, 0.0f, 400.0f) : 0.0f;
	s->congaLeader = 0;
	s->congaPathUntil = 0.0f;
}

// ---- hiding and seeking --------------------------------------------------------------------

// A hiding spot for this bot: away from everyone, out of their sight, not another hider's,
// with cover if it can be; nullptr none
static const HidingSpot *LsStPickHide(CCSBot *me, float radius)
{
	const HidingSpot *best = nullptr;
	float bestScore = -1e9f;
	for (HidingSpotList::iterator it = TheHidingSpotList.begin(); it != TheHidingSpotList.end(); it++)
	{
		const HidingSpot *spot = *it;
		Vector pos = *spot->GetPosition();
		float mine = float((pos - me->pev->origin).Length());
		if (mine > radius)
			continue;
		float nearest = 1500.0f;
		bool seen = false, taken = false;
		for (int i = 1; i <= gpGlobals->maxClients && !seen && !taken; i++)
		{
			CBasePlayer *p = UTIL_PlayerByIndex(i);
			if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || p == me)
				continue;
			float d = float((p->pev->origin - pos).Length());
			nearest = Q_min(nearest, d);
			// (another hider's spot, or close to it)
			const LsStunt *o = LsStOf(p);
			if (o && o->mode == ST_HIDE && (o->at - pos).IsLengthLessThan(200.0f))
				taken = true;
			// (in someone's view from where they stand)
			TraceResult tr;
			Vector eye = p->pev->origin + p->pev->view_ofs;
			UTIL_TraceLine(eye, pos + Vector(0, 0, 20), ignore_monsters, ignore_glass, p->edict(), &tr);
			if (tr.flFraction == 1.0f && d < 1500.0f)
				seen = true;
		}
		if (seen || taken)
			continue;
		float score = nearest - 0.3f * mine + (spot->HasGoodCover() ? 200.0f : 0.0f) + RANDOM_FLOAT(0.0f, 150.0f);
		if (score > bestScore)
		{
			bestScore = score;
			best = spot;
		}
	}
	return best;
}

static bool LsStSeekerOf(const CBasePlayer *p)
{
	const LsStunt *o = LsStOf(p);
	return o && o->mode == ST_SEEK && gpGlobals->time < o->until;
}

// ---- commands ------------------------------------------------------------------------------

// ls_bot <id> <one of the verbs above>: true when it was one (taken or not)
bool CCSBot::LsStuntCommand(const char *what)
{
	static const char *const verbs[] = { "aimat", "shootmate", "face", "weaponlock", "buy", "backward", "headstand", "highspot",
		"hide", "pickup", "followfoe", "boost", "duel", "spectate", "race", "sprint", "trade", "shadow", "seek", "stunt_stop" };
	bool known = false;
	for (const char *v : verbs)
		known = known || FStrEq(what, v);
	if (!known)
		return false;
	LsStunt *s = LsStFor(this);
	if (!s)
		return true;
	float now = gpGlobals->time;
	bool stunts = cv_bot_ls_stunts.value > 0.0f, aim = cv_bot_ls_exact_aim.value > 0.0f;
	auto on = [](const cvar_t &cv) { return cv.value > 0.0f; };
	int idx = Q_atoi(CMD_ARGV(3));
	CBasePlayer *pWho = (idx >= 1 && idx <= gpGlobals->maxClients && idx != entindex()) ? UTIL_PlayerByIndex(idx) : nullptr;
	if (pWho && (!UTIL_IsValidPlayer(pWho) || !pWho->IsAlive()))
		pWho = nullptr;
	auto setMode = [&](int mode, float until) {
		if (s->mode != ST_NONE && s->mode != mode)
			LsStuntClear("replaced");
		s->mode = mode;
		s->until = until;
		s->start = now;
		s->next = 0.0f;
		s->phase = 0;
		s->who = pWho ? pWho->entindex() : 0;
		s->whoUid = pWho ? LsStUid(pWho) : 0;
		pev->fuser4 = now;	// (taken: gm_botchat reads it)
		m_lsOrderFields = true;
		pev->vuser1.x = until;
		if (LsPuppetActive())
			LsPuppetRelease();
		LsWhy(s_stModeName[mode]);
	};

	if (FStrEq(what, "stunt_stop"))
	{
		LsStuntClear("stop");
		s->lock = LOCK_NONE;
		s->gap = 0.0f;
		return true;
	}
	if (FStrEq(what, "aimat") && aim)
	{
		s->aim = AIM_POINT;
		s->aimAt = Vector(LsStNum(3, 0.0f), LsStNum(4, 0.0f), LsStNum(5, 0.0f));
		s->aimStart = now;
		s->aimUntil = now + LsStSecs(6, 3.0f);
		pev->fuser4 = now;
	}
	else if (((FStrEq(what, "shootmate") && aim) || (FStrEq(what, "face") && on(cv_bot_ls_face))) && pWho)
	{
		s->aim = FStrEq(what, "face") ? AIM_FACE : AIM_MATE;
		s->aimWho = pWho->entindex();
		s->aimUid = LsStUid(pWho);
		s->aimStart = now;
		s->aimUntil = now + LsStSecs(4, s->aim == AIM_FACE ? 3.0f : 2.0f);
		if (s->aim == AIM_MATE && (IsUsingKnife() || IsUsingGrenade()))
			EquipBestWeapon(MUST_EQUIP);
		pev->fuser4 = now;
	}
	else if (FStrEq(what, "weaponlock") && cv_bot_ls_weaponlock.value > 0.0f)
	{
		const char *k = CMD_ARGV(3);
		// (a kind - pistol, shotgun, smg, rifle, sniper, machinegun - or one gun by its name: deagle,
		// awp, ak47, knife, weapon_m3...)
		s->lock = FStrEq(k, "pistol") ? LOCK_PISTOL : FStrEq(k, "shotgun") ? LOCK_SHOTGUN : FStrEq(k, "smg") ? LOCK_SMG
			: FStrEq(k, "rifle") ? LOCK_RIFLE : FStrEq(k, "sniper") ? LOCK_SNIPER : FStrEq(k, "machinegun") ? LOCK_MACHINEGUN : LOCK_NONE;
		if (s->lock == LOCK_NONE && !FStrEq(k, "off"))
		{
			WeaponIdType id = AliasToWeaponID(!Q_strnicmp(k, "weapon_", 7) ? k + 7 : k);
			if (id != WEAPON_NONE)
				s->lock = LOCK_WEAPON + int(id);
		}
		bool timed = LsStNum(4, -1.0f) > 0.0f || LsStKey("for", -1.0f) > 0.0f;
		s->lockUntil = timed ? now + LsStSecs(4, 30.0f) : -1.0f;
		s->lockRound = LsRoundSerial();
		s->lockSwitchAt = 0.0f;
		if (s->lock == LOCK_NONE)
			EquipBestWeapon(MUST_EQUIP);
		pev->fuser4 = now;
	}
	else if (FStrEq(what, "buy") && stunts)
	{
		for (int i = 3; i < CMD_ARGC(); i++)
		{
			const char *alias = CMD_ARGV(i);
			bool ok = alias[0] != '\0' && Q_strlen(alias) < 16;
			for (const char *c = alias; ok && *c; c++)
				ok = isalnum((unsigned char)*c) != 0;
			if (!ok)
				continue;
			if (FStrEq(alias, "allnades"))
			{
				ClientCommand("flash");
				ClientCommand("flash");
				ClientCommand("hegren");
				ClientCommand("sgren");
			}
			else
				ClientCommand(alias);
		}
		pev->fuser4 = now;
	}
	else if (FStrEq(what, "backward") && stunts)
	{
		s->backUntil = now + LsStSecs(3, 6.0f);
		pev->fuser4 = now;
	}
	else if (FStrEq(what, "headstand") && stunts && pWho)
		setMode(ST_HEADSTAND, now + LsStSecs(4, 15.0f));
	else if (FStrEq(what, "highspot") && stunts)
	{
		// the highest places it can walk to nearby, the highest first
		float radius = clamp(LsStNum(3, 800.0f), 100.0f, 3000.0f);
		float hold = LsStSecs(4, 10.0f);
		std::vector<std::pair<float, CNavArea *>> high;
		for (NavAreaList::iterator it = TheNavAreaList.begin(); it != TheNavAreaList.end(); it++)
		{
			CNavArea *pArea = *it;
			const Vector *c = pArea->GetCenter();
			if (c->z > pev->origin.z + 32.0f && (*c - pev->origin).IsLengthLessThan(radius))
				high.push_back(std::make_pair(-c->z, pArea));
		}
		std::sort(high.begin(), high.end(), [](const std::pair<float, CNavArea *> &a, const std::pair<float, CNavArea *> &b) { return a.first < b.first; });
		// (the highest it can really walk to: a crate top or a roof the nav has but no path
		// reaches is skipped - a path whose end isn't there)
		for (size_t k = 0; k < high.size() && k < 40; k++)
		{
			Vector to = *high[k].second->GetCenter();
			if (!ComputePath(high[k].second, &to, SAFEST_ROUTE) || (GetPathEndpoint() - to).IsLengthGreaterThan(64.0f))
				continue;
			MoveTo(&to, SAFEST_ROUTE);
			if (!HasPath())
				continue;
			m_lsOrder = LsOrder();
			m_lsOrder.kind = 1;
			m_lsOrder.at = to;
			m_lsOrder.until = now + hold + 30.0f;
			m_lsOrder.holdSecs = hold;
			m_lsOrder.nextTry = now + 2.0f;
			pev->fuser4 = now;
			m_lsOrderFields = true;
			pev->vuser1.x = m_lsOrder.until;
			LsWhy("high-spot");
			break;
		}
	}
	else if (FStrEq(what, "hide") && on(cv_bot_ls_hidespot))
	{
		const HidingSpot *spot = LsStPickHide(this, clamp(LsStNum(4, 1500.0f), 200.0f, 6000.0f));
		if (spot)
		{
			setMode(ST_HIDE, now + LsStSecs(3, 60.0f));
			s->at = *spot->GetPosition();
			Hide(&s->at, s->until - now, true);
			LsWhy("hide-game");
		}
	}
	else if (FStrEq(what, "pickup") && stunts)
	{
		// the nearest gun lying where it can see it
		float radius = clamp(LsStNum(3, 800.0f), 100.0f, 3000.0f);
		CBaseEntity *pBest = nullptr;
		float best = radius;
		const char *const classes[] = { "weaponbox", "armoury_entity" };
		for (const char *cls : classes)
		{
			CBaseEntity *pEnt = nullptr;
			while ((pEnt = UTIL_FindEntityByClassname(pEnt, cls)))
			{
				if ((pEnt->pev->effects & EF_NODRAW) || FStrEq(STRING(pEnt->pev->model), "models/w_backpack.mdl"))
					continue;
				float d = float((pEnt->pev->origin - pev->origin).Length());
				if (d < best && IsVisible(&pEnt->pev->origin))
				{
					best = d;
					pBest = pEnt;
				}
			}
		}
		if (pBest)
		{
			setMode(ST_PICKUP, now + 15.0f);
			s->ent = pBest;
			s->at = pBest->pev->origin;
			MoveTo(&s->at, FASTEST_ROUTE);
			LsWhy("pickup-gun");
		}
	}
	else if (FStrEq(what, "followfoe") && stunts && pWho)
	{
		setMode(ST_FOE, now + LsStSecs(4, 20.0f));
		Follow(pWho);
	}
	else if (FStrEq(what, "boost") && on(cv_bot_ls_boost) && pWho)
		setMode(ST_BOOST, now + LsStSecs(4, 30.0f));
	else if (FStrEq(what, "duel") && on(cv_bot_ls_duel) && pWho)
	{
		setMode(ST_DUEL, now + LsStSecs(4, 60.0f));
		EquipKnife();
	}
	else if (FStrEq(what, "spectate") && on(cv_bot_ls_duel) && pWho)
	{
		float radius = LsStKey("radius", LsStNum(4, 300.0f));
		float secs = LsIsNum(CMD_ARGV(4)) ? LsStSecs(5, 30.0f) : LsStSecs(6, 30.0f);
		setMode(ST_SPECTATE, now + secs);
		s->radius = clamp(radius, 120.0f, 1000.0f);
		s->ang = LsStYaw(pWho->pev->origin, pev->origin) * float(M_PI) / 180.0f;
	}
	else if ((FStrEq(what, "race") || FStrEq(what, "sprint")) && on(cv_bot_ls_sprint))
	{
		Vector to(LsStNum(3, 0.0f), LsStNum(4, 0.0f), LsStNum(5, 0.0f));
		Vector snapped;
		if (LsStOnNav(to, &snapped))
		{
			setMode(ST_RACE, now + LsStSecs(6, 90.0f));
			s->at = snapped;
			EquipKnife();
			Run();
			MoveTo(&s->at, FASTEST_ROUTE);
		}
	}
	else if ((FStrEq(what, "trade") || FStrEq(what, "shadow")) && on(cv_bot_ls_shadow) && pWho)
	{
		setMode(ST_TRADE, now + LsStSecs(4, 60.0f));
		s->killer = 0;
	}
	else if (FStrEq(what, "seek") && on(cv_bot_ls_seek))
	{
		setMode(ST_SEEK, now + LsStSecs(3, 90.0f));
		s->radius = clamp(LsStNum(4, 4000.0f), 300.0f, 16000.0f);
		s->seen.clear();
		s->found.clear();
		s->seekSpot = 0;
	}
	return true;
}

// ---- every think, after the state machine --------------------------------------------------

void CCSBot::LsStuntPostUpdate()
{
	LsStunt *s = LsStOf(this);
	if (!s || !IsAlive())
		return;
	float now = gpGlobals->time;

	// shot at (by anyone but a teammate it's been told to shoot): the aim, a boost, a hide end
	bool shot = GetTimeSinceAttacked() < 0.3f;
	CBasePlayer *pAttacker = GetAttacker();

	// the weapon lock (and the knife for a race or a duel)
	CBasePlayerItem *pLock = LsStuntLockItem();
	if (pLock && m_pActiveItem != pLock && now >= s->lockSwitchAt)
	{
		s->lockSwitchAt = now + 0.5f;
		SelectItem(STRING(pLock->pev->classname));
	}

	// the aim: shot at ends it (but the mate it's shooting shooting back)
	if (s->aim != AIM_NONE)
	{
		if (now >= s->aimUntil)
			s->aim = AIM_NONE;
		else if (shot && now - s->aimStart > 0.3f && !(s->aim == AIM_MATE && pAttacker && pAttacker->entindex() == s->aimWho))
			s->aim = AIM_NONE;
		else if (s->aim == AIM_MATE)
		{
			CBasePlayer *pMate = LsStPlayer(s->aimWho, s->aimUid);
			Vector at = pMate ? pMate->pev->origin - Vector(0, 0, 10) : Vector(0, 0, 0);
			if (!pMate)
				s->aim = AIM_NONE;
			else if (IsVisible(&at) && LsStOnTarget(this, at, 2.5f))
				LsStFire(this);
		}
	}

	// walking backwards: facing away from where it's going
	if (now < s->backUntil)
	{
		Vector dir(0, 0, 0);
		if (pev->velocity.Make2D().IsLengthGreaterThan(30.0f))
			dir = pev->velocity;
		else if (HasPath() && LsPathIndex() < LsPathLength())
			dir = LsPathPos(LsPathIndex()) - pev->origin;
		dir.z = 0.0f;
		if (dir.IsLengthGreaterThan(1.0f))
		{
			Vector at = GetEyePosition() - dir.Normalize() * 300.0f;
			SetLookAt("Loner-Strike: walking backwards", &at, PRIORITY_UNINTERRUPTABLE, 0.3f);
		}
	}

	if (s->mode == ST_NONE)
		return;
	if (now >= s->until)
	{
		LsStuntClear("time");
		return;
	}
	CBasePlayer *pWho = s->who ? LsStPlayer(s->who, s->whoUid) : nullptr;
	if (s->who && !pWho && s->mode != ST_TRADE)
	{
		LsStuntClear("gone");
		return;
	}

	switch (s->mode)
	{
	case ST_HEADSTAND:
	{
		// up onto their head: walked over, then a crouch-jump onto them; once there, kept on top
		Vector top = pWho->pev->origin;
		float flat = float((top - pev->origin).Make2D().Length());
		bool onHead = pev->groundentity == pWho->edict();
		if (onHead)
		{
			LsHoldStill();
			if (flat > 6.0f)
				MoveTowardsPosition(&top);
			ResetStuckMonitor();
		}
		else if (flat > 90.0f)
		{
			if (now >= s->next)
			{
				s->next = now + 0.7f;
				MoveTo(&top, FASTEST_ROUTE);
			}
		}
		else
		{
			MoveTowardsPosition(&top);
			if (pev->flags & FL_ONGROUND)
				Jump(MUST_JUMP);
			else
				Crouch();
			ResetStuckMonitor();
		}
		break;
	}
	case ST_HIDE:
	{
		// there: crouched and still; sent off it (a noise, a state change): back to it
		float d = float((s->at - pev->origin).Make2D().Length());
		if (d < 48.0f)
		{
			Crouch();
			LsHoldStill();
			ResetStuckMonitor();
		}
		else if (!IsHiding() && now >= s->next)
		{
			s->next = now + 2.0f;
			Hide(&s->at, s->until - now, true);
		}
		// (a run while it's far, the last bit walked: no footsteps near the spot)
		if (d >= 48.0f && d < 500.0f)
			Walk();
		else if (d >= 500.0f)
			Run();
		break;
	}
	case ST_PICKUP:
	{
		CBaseEntity *pGun = s->ent;
		if (!pGun || (pGun->pev->effects & EF_NODRAW))
		{
			LsStuntClear("picked");
			break;
		}
		float d = float((pGun->pev->origin - pev->origin).Length());
		if (d < 64.0f && s->phase == 0)
		{
			// a primary lying there and one in its hands: its own goes, the floor's is taken
			bool primary = false;
			if (FClassnameIs(pGun->pev, "weaponbox"))
				primary = static_cast<CWeaponBox *>(pGun)->m_rgpPlayerItems[PRIMARY_WEAPON_SLOT] != nullptr;
			else
			{
				int item = static_cast<CArmoury *>(pGun)->m_iItem;
				primary = item <= ARMOURY_M249 || item == ARMOURY_FAMAS || item == ARMOURY_SG550 || item == ARMOURY_GALIL || item == ARMOURY_UMP45;
				primary = primary && item != ARMOURY_FLASHBANG && item != ARMOURY_HEGRENADE;
			}
			CBasePlayerItem *pMine = m_rgpPlayerItems[PRIMARY_WEAPON_SLOT];
			if (primary && pMine)
				DropPlayerItem(STRING(pMine->pev->classname));
			s->phase = 1;
		}
		else if (d >= 64.0f && !IsMovingTo() && now >= s->next)
		{
			s->next = now + 1.0f;
			MoveTo(&pGun->pev->origin, FASTEST_ROUTE);
		}
		else if (d < 40.0f)
			MoveTowardsPosition(&pGun->pev->origin);
		break;
	}
	case ST_FOE:
		if ((!IsFollowing() || GetFollowLeader() != pWho) && now >= s->next)
		{
			s->next = now + 1.0f;
			Follow(pWho);
		}
		break;
	case ST_BOOST:
	{
		if (shot && pAttacker != pWho)
		{
			LsStuntClear("shot");
			break;
		}
		float flat = float((pWho->pev->origin - pev->origin).Make2D().Length());
		if (s->phase == 0)
		{
			if (flat < 60.0f)
			{
				// there: crouched, dead still, facing as it is (and 5 s for them to get on)
				s->phase = 1;
				s->yaw = pev->v_angle.y;
				s->pitch = 0.0f;
				s->lastOn = now + 5.0f;
				s->ang = 0.0f;	// (been on its head yet)
				DestroyPath();
			}
			else if (now >= s->next)
			{
				s->next = now + 0.7f;
				MoveTo(&pWho->pev->origin, FASTEST_ROUTE);
			}
		}
		else
		{
			Crouch();
			LsHoldStill();
			ResetStuckMonitor();
			// (on its head: kept; stepped off - a second off once they've been up - or never up in
			// 10 s: done)
			if (pWho->pev->groundentity == edict())
			{
				s->lastOn = now;
				s->ang = 1.0f;
			}
			else if (now - s->lastOn > (s->ang > 0.0f ? 1.0f : 5.0f))
				LsStuntClear("off");
		}
		break;
	}
	case ST_DUEL:
	{
		// the knife, at them: straight at them in sight and close, the path finder when not
		float d = float((pWho->pev->origin - pev->origin).Length());
		bool see = IsVisible(&pWho->pev->origin);
		if (see && d < 600.0f)
		{
			MoveTowardsPosition(&pWho->pev->origin);
			ResetStuckMonitor();
			if (d < 75.0f && IsUsingKnife())
			{
				PrimaryAttack();
				// a hit, for the plugin to count (a teammate's duel with friendly fire off does
				// no damage: the swing and its sound only - the plugin keeps score and stages the
				// loser); one a swing, 0.5 s apart
				if (d < 64.0f && now >= s->next && LsStOnTarget(this, pWho->pev->origin, 25.0f))
				{
					s->next = now + 0.5f;
					bool real = BotRelationship(pWho) != BOT_TEAMMATE || CVAR_GET_FLOAT("mp_friendlyfire") > 0.0f;
					char me[96], them[96];
					LsStLogName(this, me, sizeof(me));
					LsStLogName(pWho, them, sizeof(them));
					UTIL_LogPrintf("%s triggered \"ls_duel_hit\" against %s (real \"%d\")\n", me, them, real ? 1 : 0);
					LsStEvent("duelhit %d %d %d", entindex(), pWho->entindex(), real ? 1 : 0);
				}
			}
		}
		else if (now >= s->ang)
		{
			s->ang = now + 0.7f;
			MoveTo(&pWho->pev->origin, FASTEST_ROUTE);
		}
		Run();
		break;
	}
	case ST_SPECTATE:
	{
		// round them at the distance asked, watching them
		if (now >= s->next)
		{
			s->next = now + 0.5f;
			s->ang += 0.22f;
			Vector p = pWho->pev->origin + Vector(cosf(s->ang), sinf(s->ang), 0.0f) * s->radius;
			Vector to;
			if (LsStOnNav(p, &to))
				MoveTo(&to, SAFEST_ROUTE);
		}
		Walk();
		Vector eyes = pWho->pev->origin + pWho->pev->view_ofs;
		SetLookAt("Loner-Strike: watching", &eyes, PRIORITY_HIGH, 0.6f);
		break;
	}
	case ST_RACE:
	{
		if ((s->at - pev->origin).Make2D().IsLengthLessThan(64.0f) && fabs(s->at.z - pev->origin.z) < 72.0f)
		{
			char me[96];
			LsStLogName(this, me, sizeof(me));
			UTIL_LogPrintf("%s triggered \"ls_race_done\" (time \"%.2f\")\n", me, now - s->start);
			LsStEvent("race %d %.2f", entindex(), now - s->start);
			s->mode = ST_NONE;
			s->until = 0.0f;
			Idle();
			break;
		}
		Run();
		if (!IsMovingTo() && now >= s->next)
		{
			s->next = now + 1.0f;
			MoveTo(&s->at, FASTEST_ROUTE);
		}
		break;
	}
	case ST_TRADE:
	{
		// the killer: on them (in sight: the fight; not: where they are)
		CBasePlayer *pKiller = s->killer ? LsStPlayer(s->killer, s->killerUid) : nullptr;
		if (s->killer && (!pKiller || now >= s->killerUntil))
		{
			LsStuntClear(pKiller ? "time" : "traded");
			break;
		}
		if (pKiller)
		{
			if (!IsAttacking())
			{
				if (IsVisible(pKiller, false))
					Attack(pKiller);
				else if (now >= s->next)
				{
					s->next = now + 0.7f;
					MoveTo(&pKiller->pev->origin, FASTEST_ROUTE);
				}
			}
			break;
		}
		if (!pWho)
		{
			LsStuntClear("gone");
			break;
		}
		if (IsAttacking())
			break;
		// 150-300 behind them, eyes where they're looking
		UTIL_MakeVectors(pWho->pev->v_angle);
		Vector eye = pWho->pev->origin + pWho->pev->view_ofs;
		TraceResult tr;
		UTIL_TraceLine(eye, eye + gpGlobals->v_forward * 2000.0f, ignore_monsters, pWho->edict(), &tr);
		Vector watch = tr.vecEndPos;
		// (the follow keeps it a few steps off them, 180-500 - behind, as they lead)
		if ((m_state != &m_followState || GetFollowLeader() != pWho) && now >= s->next)
		{
			s->next = now + 1.0f;
			Follow(pWho);
		}
		SetLookAt("Loner-Strike: covering", &watch, PRIORITY_MEDIUM, 0.6f);
		break;
	}
	case ST_SEEK:
	{
		// anyone it sees (not another seeker): found
		if (now >= s->next)
		{
			s->next = now + 0.25f;
			for (int i = 1; i <= gpGlobals->maxClients; i++)
			{
				CBasePlayer *p = UTIL_PlayerByIndex(i);
				if (!UTIL_IsValidPlayer(p) || !p->IsAlive() || p == this || LsStSeekerOf(p))
					continue;
				int uid = LsStUid(p);
				if (std::find(s->found.begin(), s->found.end(), uid) != s->found.end())
					continue;
				if ((p->pev->origin - pev->origin).IsLengthGreaterThan(1500.0f) || !IsVisible(p, true))
					continue;
				s->found.push_back(uid);
				char me[96], them[96];
				LsStLogName(this, me, sizeof(me));
				LsStLogName(p, them, sizeof(them));
				UTIL_LogPrintf("%s triggered \"ls_found\" against %s\n", me, them);
				LsStEvent("found %d %d", entindex(), i);
				Vector at = p->pev->origin + p->pev->view_ofs;
				SetLookAt("Loner-Strike: found you", &at, PRIORITY_HIGH, 1.0f);
			}
			// the spots: one seen from close is done; the next is the nearest not yet seen
			const HidingSpot *target = nullptr;
			float best = 1e9f;
			for (HidingSpotList::iterator it = TheHidingSpotList.begin(); it != TheHidingSpotList.end(); it++)
			{
				const HidingSpot *spot = *it;
				Vector pos = *spot->GetPosition();
				float d = float((pos - pev->origin).Length());
				if (d > s->radius || std::find(s->seen.begin(), s->seen.end(), spot->GetID()) != s->seen.end())
					continue;
				if (d < 90.0f || (d < 260.0f && IsVisible(&pos)))
				{
					s->seen.push_back(spot->GetID());
					continue;
				}
				if (d < best)
				{
					best = d;
					target = spot;
				}
			}
			if (!target)
			{
				// every spot seen: round again
				s->seen.clear();
			}
			else if (target->GetID() != s->seekSpot || !IsMovingTo())
			{
				s->seekSpot = target->GetID();
				Vector to = *target->GetPosition();
				MoveTo(&to, SAFEST_ROUTE);
				if (!HasPath())
					s->seen.push_back(target->GetID());
			}
		}
		break;
	}
	}
}

// Someone died: a trader's leader - onto the killer straight away
void CCSBot::LsStuntOnDeath(CBasePlayer *pVictim, CBasePlayer *pKiller)
{
	LsStunt *s = LsStOf(this);
	if (!s || s->mode != ST_TRADE || gpGlobals->time >= s->until || !pVictim || pVictim->entindex() != s->who
		|| LsStUid(pVictim) != s->whoUid)
		return;
	if (!pKiller || pKiller == this || pKiller == pVictim || !pKiller->IsAlive())
	{
		LsStuntClear("no killer");
		return;
	}
	s->killer = pKiller->entindex();
	s->killerUid = LsStUid(pKiller);
	s->killerUntil = gpGlobals->time + 10.0f;
	s->until = Q_max(s->until, s->killerUntil);
	s->next = 0.0f;
	if (IsVisible(pKiller, false))
		Attack(pKiller);
	else
		MoveTo(&pKiller->pev->origin, FASTEST_ROUTE);
	LsWhy("trade-killer");
}
