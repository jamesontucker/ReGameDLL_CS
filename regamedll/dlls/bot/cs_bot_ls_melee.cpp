/*
*
*   Loner-Strike additions to the CZ bots: knife fights the way people fight them on knife
*   arenas (ka_ and 35hp_ maps, a knife round). The stock bot runs straight in and clicks at
*   random; a person who knows the knife:
*
*     - comes in strafing, side to side, not in a straight line it's easy to time
*     - jumps in from just outside reach and slashes on the way down (the jump-knife)
*     - slashes while the other one has health a stab won't finish, and stabs (right click:
*       65, three times that in the back) when it will - steps in to stab, as a stab reaches
*       less far than a slash
*     - punishes a missed stab (a second of nothing for whoever threw it)
*     - backs off out of reach while its own knife is still coming back, more so when one stab
*       would kill it, and keeps to slash range there, outside the other one's stab
*
*   How much of it each bot does is its skill: the newer players strafe less, jump less, and
*   don't wait for the stab.
*
*   bot_ls_melee_team 0   1 / 2 the Terrorists / the CTs only (tests)
*   bot_ls_melee 1   0 off (the stock knife fight); 1 a bot with nothing but a knife against
*                    a knife; 2 any bot with the knife out against one (also with a gun on it)
*
*/

#include "precompiled.h"

cvar_t cv_bot_ls_melee = { "bot_ls_melee", "1", FCVAR_SERVER, 1.0f, nullptr };
cvar_t cv_bot_ls_melee_team = { "bot_ls_melee_team", "0", FCVAR_SERVER, 0.0f, nullptr };	// 1 / 2: the Terrorists / the CTs only (tests: one side against the stock knife)

static bool LsMeleeTeamOk(int team)
{
	float t = cv_bot_ls_melee_team.value;
	return t <= 0.0f || (t == 1.0f && team == TERRORIST) || (t == 2.0f && team == CT);
}

// the reaches, centre to centre on the ground (the knife's trace from the eyes, 48 for a slash
// and 32 for a stab, plus about the other one's half width)
const float LS_MELEE_SLASH = 62.0f;
const float LS_MELEE_STAB = 46.0f;

struct LsMelee
{
	float flipAt = 0.0f;		// next change of strafe side
	int side = 1;				// 1 right, -1 left
	float backUntil = 0.0f;		// backing off out of reach till then
	float jumpAt = 0.0f;		// not another jump-knife before then
	int life = -1;				// (its skill noted in the trace once a life)
	bool boldStab = false;		// this life it goes for the stab whatever their health
};

static LsMelee s_lsMelee[MAX_CLIENTS + 1];

// A knife that can swing (or stab) now, or within slack seconds
static bool LsMeleeReady(CBasePlayerWeapon *pKnife, bool stab, float slack = 0.0f)
{
	if (!pKnife)
		return false;
	return (stab ? pKnife->m_flNextSecondaryAttack : pKnife->m_flNextPrimaryAttack) <= UTIL_WeaponTimeBase() + slack;
}

// Ground a step that way (ka_beams, ka_ maps over a drop or a trigger_hurt): a player trading
// knives on a beam keeps their feet on it - no strafe, back-step or jump off the edge
static bool LsMeleeFooting(CCSBot *me, const Vector &dir, float reach)
{
	Vector from = me->pev->origin + dir * reach;
	TraceResult tr;
	UTIL_TraceLine(me->pev->origin, from, ignore_monsters, me->edict(), &tr);
	if (tr.flFraction < 1.0f)
		return true;	// (a wall there: no drop)
	UTIL_TraceLine(from, from - Vector(0, 0, 36.0f + 48.0f), ignore_monsters, me->edict(), &tr);
	return tr.flFraction < 1.0f;
}

bool CCSBot::LsMeleeOn(CBasePlayer *pEnemy) const
{
	float mode = cv_bot_ls_melee.value;
	// (SoccerJam: everyone holds a knife, but the ball is the game - the moves go at the one
	// with the ball, or one it's in a short scrap with (LsSjLetsBe), and no longer)
	if (mode <= 0.0f || !pEnemy || !pEnemy->IsAlive() || !IsUsingKnife() || !LsMeleeTeamOk(m_iTeam) || (LsSjOn() && !LsSjHasBall(pEnemy) && !LsSjScrapping(const_cast<CCSBot *>(this), pEnemy)))
		return false;
	CBasePlayerWeapon *pTheirs = static_cast<CBasePlayerWeapon *>(pEnemy->m_pActiveItem);
	return pTheirs && pTheirs->m_iId == WEAPON_KNIFE && (mode >= 2.0f || LsKnifeOnly());
}

// A knife fight the brain's own way (one running off chased at a run, a little ahead of him; no
// backing off from people who can't hurt it; out of sight, after where he was last seen, not where he
// is): with its fight on - and for Hide and Seek's seekers, where its fight is off (gm_botnav walks them
// round the hiding spots) but the chase, once it's found someone, is the brain's. The stock knife chase
// walked after a hider running off (he wasn't facing it: "sneak up"), backed away from the hiders it
// was "outnumbered" by, and went for where he was through walls
extern cvar_t cv_ls_plan_mode;
bool LsHnsOn()
{
	return cv_ls_plan_mode.string && !Q_stricmp(cv_ls_plan_mode.string, "hns");
}

bool CCSBot::LsKnifeChase() const
{
	return LsFight() || (LsHnsOn() && m_iTeam == CT);
}

// Running away from it with its back to it: on the ground or in the air, faster than a walk, and
// away (people chase a runner flat out: no creeping up on someone who's off)
bool CCSBot::LsRunningOff(CBasePlayer *pEnemy)
{
	if (!pEnemy || !pEnemy->IsAlive() || IsPlayerFacingMe(pEnemy))
		return false;
	Vector vel = pEnemy->pev->velocity;
	vel.z = 0.0f;
	Vector to = pEnemy->pev->origin - pev->origin;
	to.z = 0.0f;
	return vel.IsLengthGreaterThan(150.0f) && DotProduct(vel, to) > 0.5f * vel.Length() * to.Length();
}

bool CCSBot::LsMeleeTick(CBasePlayer *pEnemy)
{
	LS_PROF("LsMeleeTick");
	float mode = cv_bot_ls_melee.value;
	if (!LsFight() || mode <= 0.0f || (LsSjOn() && !LsSjHasBall(pEnemy) && !LsSjScrapping(this, pEnemy)) || !LsMeleeTeamOk(m_iTeam) || !pEnemy || !pEnemy->IsAlive() || !IsUsingKnife() || IsOnLadder() || !IsEnemyVisible())
		return false;
	CBasePlayerWeapon *pTheirs = static_cast<CBasePlayerWeapon *>(pEnemy->m_pActiveItem);
	if (!pTheirs || pTheirs->m_iId != WEAPON_KNIFE || (mode < 2.0f && !LsKnifeOnly()))
		return false;
	Vector to = pEnemy->pev->origin - pev->origin;
	float range = to.Length2D();
	if (range > 400.0f || Q_abs(to.z) > 60.0f)
		return false;
	// (only with a clear run at them: something in the way and the path goes round it, as stock)
	if (range > 90.0f)
	{
		TraceResult tr;
		UTIL_TraceHull(pev->origin, pEnemy->pev->origin, ignore_monsters, human_hull, edict(), &tr);
		if (tr.flFraction < 1.0f)
			return false;
	}

	int index = entindex();
	if (index < 1 || index > MAX_CLIENTS)
		return false;
	LsMelee &m = s_lsMelee[index];
	float now = gpGlobals->time;
	float skill = LsSkill();
	CBasePlayerWeapon *pMine = GetActiveWeapon();
	float hp = pev->health, theirHp = pEnemy->pev->health;
	bool behind = !IsPlayerFacingMe(pEnemy);
	bool slashReady = LsMeleeReady(pMine, false), stabReady = LsMeleeReady(pMine, true);
	// (their stab thrown and missed or landed: a long recovery - both buttons out for a while)
	bool theyRecover = !LsMeleeReady(pTheirs, false, 0.45f) && !LsMeleeReady(pTheirs, true, 0.45f);
	// the stab when it finishes them (from behind always), or into a recovery; the better
	// players wait for it, the newer ones just click
	// (and when their stab's spent - it can't come back at it for a moment - or a bold one
	// just goes for the big hit now and then)
	bool theirStabOut = !LsMeleeReady(pTheirs, true, 0.2f);
	if (m.life != m_iNumSpawns)
	{
		m.life = m_iNumSpawns;
		m.boldStab = RANDOM_FLOAT(0.0f, 1.0f) < 0.35f * LsAggro();
		LsTraceNote(UTIL_VarArgs("melee: skill %.2f %s", skill, STRING(pev->netname)));
	}
	bool wantStab = (behind || theirHp <= 65.0f || (theyRecover && theirHp <= 100.0f) || (theirStabOut && skill > 0.45f) || m.boldStab) && skill > 0.25f;
	// (one stab from them and it's over: keep at slash reach, out of their stab's)
	bool fragile = hp <= 65.0f && LsMeleeReady(pTheirs, true) && skill > 0.35f;
	// (they can hit it now and it can't hit back yet: out of reach for a moment)
	if (range < LS_MELEE_SLASH + 8.0f && LsMeleeReady(pTheirs, false) && !slashReady && !theyRecover && skill > 0.3f
		&& RANDOM_FLOAT(0.0f, 1.0f) < 0.3f + 0.6f * skill)
		m.backUntil = Q_max(m.backUntil, now + 0.25f);

	// (hurt and behind in the trade: a step back out of reach, then in again - not a run to
	// cover; the better ones time it while the other one's knife is still coming back)
	if (hp <= 40.0f && theirHp > hp + 25.0f && range < LS_MELEE_SLASH + 30.0f && skill > 0.35f && now >= m.backUntil + 1.0f
		&& RANDOM_FLOAT(0.0f, 1.0f) < 0.08f + 0.12f * skill)
		m.backUntil = now + RANDOM_FLOAT(0.4f, 0.9f);

	ForceRun(1.0f);
	if (now >= m.flipAt)
	{
		m.side = RANDOM_LONG(0, 1) ? 1 : -1;
		m.flipAt = now + RANDOM_FLOAT(0.25f, 0.6f) + 0.4f * (1.0f - skill);
	}

	// (the footing round it: what's a drop - checked once a think, each way it might step)
	Vector fwd = Vector(to.x, to.y, 0.0f);
	fwd = fwd.IsLengthGreaterThan(1.0f) ? fwd.Normalize() : Vector(1, 0, 0);
	Vector right(fwd.y, -fwd.x, 0.0f);
	bool okBack = LsMeleeFooting(this, -fwd, 40.0f), okRight = LsMeleeFooting(this, right, 40.0f), okLeft = LsMeleeFooting(this, -right, 40.0f);
	bool narrow = !okRight || !okLeft;

	// footwork: in to the reach it wants, out of theirs while backing off
	bool back = now < m.backUntil && okBack;
	float want = wantStab ? LS_MELEE_STAB - 6.0f : fragile ? LS_MELEE_SLASH - 6.0f : LS_MELEE_SLASH - 10.0f;
	if (back)
	{
		MoveBackward();
		if (range > LS_MELEE_SLASH + 50.0f)
			m.backUntil = 0.0f;
	}
	else if (range > want)
		MoveForward();
	else if (range < want - 14.0f && okBack)
		MoveBackward();
	// (side to side all the way in and while trading - a newer player only some of the time)
	if (skill > 0.3f || (range > 120.0f && RANDOM_FLOAT(0.0f, 1.0f) < 0.5f))
	{
		// (not off an edge: the other way, or none on a beam)
		if ((m.side > 0 && !okRight) || (m.side < 0 && !okLeft))
			m.side = -m.side;
		if (m.side > 0 && okRight)
			StrafeRight();
		else if (m.side < 0 && okLeft)
			StrafeLeft();
	}

	// the jump-knife: from just out of reach, closing, the slash ready to come down with it
	// (not on a beam or with a drop ahead of the landing: nobody jumps there)
	if (!back && !narrow && range > LS_MELEE_SLASH + 15.0f && range < 135.0f && now >= m.jumpAt && (pev->flags & FL_ONGROUND) && slashReady
		&& LsMeleeFooting(this, fwd, 90.0f))
	{
		m.jumpAt = now + RANDOM_FLOAT(1.2f, 3.0f);
		if (RANDOM_FLOAT(0.0f, 1.0f) < 0.15f + 0.45f * skill)
			Jump(MUST_JUMP);
	}

	// the hits
	if (range <= LS_MELEE_STAB && wantStab && stabReady)
	{
		SecondaryAttack();
		// (its own knife out for a second now: back off out of their reach, the better ones
		// sooner)
		m.backUntil = now + 0.5f + 0.4f * skill;
	}
	else if (range <= LS_MELEE_SLASH && slashReady)
	{
		// (a skilled one doesn't throw away the stab it's stepping in for with a slash)
		bool saving = wantStab && stabReady && range > LS_MELEE_STAB && skill > 0.5f && !back;
		if (!saving)
			PrimaryAttack();
	}
	return true;
}

// ---- Hide and Seek: no walking off a roof ---------------------------------------------------------------------
// A seeker's chase is the brain's (LsKnifeChase): straight at a hider across a roof, the path's corner cut at its
// edge, a jump-knife or a strafe - and off the edge it went. On hns_floppytown, once seekers got up on the roofs,
// falls to death in a chase came to more than one a round. A person running someone down on a roof keeps to it:
// the move that way stops at an edge with a drop that would hurt badly (or one the brain's path doesn't mean to
// take), as LsIoNoFall does on fun maps. Water below is fine. bot_ls_hns_ledge 0 turns it off (tests)
cvar_t cv_bot_ls_hns_ledge = { "bot_ls_hns_ledge", "1", FCVAR_SERVER, 1.0f, nullptr };

// What's below a step that way: the drop to the floor there (9999: none within 1000), 0 for a wall
static float LsHnsDropAhead(CCSBot *me, const Vector2D &dir)
{
	float feet = me->pev->origin.z - ((me->pev->flags & FL_DUCKING) ? 18.0f : HalfHumanHeight);
	const float steps[] = { 28.0f, 52.0f };
	float worst = 0.0f;
	for (float d : steps)
	{
		Vector low(me->pev->origin.x, me->pev->origin.y, feet + 20.0f);
		Vector out = low + Vector(dir.x, dir.y, 0.0f) * d;
		TraceResult tr;
		UTIL_TraceLine(low, out, ignore_monsters, me->edict(), &tr);
		if (tr.flFraction < 1.0f || tr.fStartSolid)
			return worst;	// (a wall: no further)
		// (the hull's edge, not its middle: 16 out from where the middle would stand)
		Vector edge = out + Vector(dir.x, dir.y, 0.0f) * 16.0f;
		UTIL_TraceLine(edge, edge - Vector(0, 0, 1000.0f), ignore_monsters, me->edict(), &tr);
		if (tr.flFraction >= 1.0f)
			return 9999.0f;
		if (POINT_CONTENTS(tr.vecEndPos + Vector(0, 0, 8.0f)) == CONTENTS_WATER)
			continue;	// (into water: no harm)
		worst = Q_max(worst, feet - tr.vecEndPos.z);
	}
	return worst;
}

// A drop it won't step off: one that kills it or near enough, one that hurts badly in a fight or chase, or
// any that hurts when its path doesn't mean to go down there
static bool LsHnsBadDrop(CCSBot *me, float drop, bool meant)
{
	if (drop >= 9999.0f)
		return true;
	float dmg = me->GetApproximateFallDamage(drop);
	if (dmg <= 0.0f)
		return false;
	if (dmg + 15.0f >= me->pev->health)
		return true;
	if (!meant)
		return dmg >= 10.0f;
	return dmg >= 40.0f;
}

void LsHnsNoFall(CBasePlayer *bot, float *forward, float *strafe, unsigned short *buttons)
{
	if (cv_bot_ls_hns_ledge.value <= 0.0f || !LsHnsOn() || !bot->IsBot() || !bot->IsAlive() || (*forward == 0.0f && *strafe == 0.0f))
		return;
	CCSBot *me = static_cast<CCSBot *>(bot);
	if (!(me->pev->flags & FL_ONGROUND) || me->IsOnLadder())
		return;
	// (down a drop its path means - and not mid-chase: there the edge is the hider's, not the path's)
	bool meant = !(me->IsAttacking() || me->IsEnemyVisible()) && me->LsIoDropMeant();
	float yaw = me->pev->v_angle.y * float(M_PI / 180.0);
	float c = cosf(yaw), s = sinf(yaw);
	Vector2D fw(c, s), rt(s, -c);
	float f = *forward, r = *strafe;
	if (f != 0.0f && LsHnsBadDrop(me, LsHnsDropAhead(me, fw * (f > 0.0f ? 1.0f : -1.0f)), meant))
		f = 0.0f;
	if (r != 0.0f && LsHnsBadDrop(me, LsHnsDropAhead(me, rt * (r > 0.0f ? 1.0f : -1.0f)), meant))
		r = 0.0f;
	// (and the two together: a diagonal off a corner)
	if (f != 0.0f && r != 0.0f)
	{
		Vector2D both = fw * f + rt * r;
		both.NormalizeInPlace();
		if (LsHnsBadDrop(me, LsHnsDropAhead(me, both), meant))
			r = 0.0f;
	}
	if (f == *forward && r == *strafe)
		return;
	if (cv_bot_ls_trace.value > 0.0f)
		me->LsTraceNote(UTIL_VarArgs("hns ledge: held back at %.0f %.0f %.0f (forward %.0f strafe %.0f)", me->pev->origin.x, me->pev->origin.y, me->pev->origin.z, *forward, *strafe));
	// (still running at the edge: the other key, as a person stops - letting go alone slid a bot at a run the
	// last few units over it)
	Vector2D vel(me->pev->velocity.x, me->pev->velocity.y);
	if (f == 0.0f && *forward != 0.0f && DotProduct(vel, fw * (*forward > 0.0f ? 1.0f : -1.0f)) > 80.0f)
		f = (*forward > 0.0f ? -1.0f : 1.0f) * Q_fabs(*forward) * 0.5f;
	if (r == 0.0f && *strafe != 0.0f && DotProduct(vel, rt * (*strafe > 0.0f ? 1.0f : -1.0f)) > 80.0f)
		r = (*strafe > 0.0f ? -1.0f : 1.0f) * Q_fabs(*strafe) * 0.5f;
	*forward = f;
	*strafe = r;
	*buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT | IN_JUMP);
	if (f > 1.0f)
		*buttons |= IN_FORWARD;
	else if (f < -1.0f)
		*buttons |= IN_BACK;
	if (r > 1.0f)
		*buttons |= IN_MOVERIGHT;
	else if (r < -1.0f)
		*buttons |= IN_MOVELEFT;
}
