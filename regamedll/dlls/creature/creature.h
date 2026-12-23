/*
*
*   This program is free software; you can redistribute it and/or modify it
*   under the terms of the GNU General Public License as published by the
*   Free Software Foundation; either version 2 of the License, or (at
*   your option) any later version.
*
*   This program is distributed in the hope that it will be useful, but
*   WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
*   General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program; if not, write to the Free Software Foundation,
*   Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*
*   In addition, as a special exception, the author gives permission to
*   link the code of this program with the Half-Life Game Engine ("HL
*   Engine") and Modified Game Libraries ("MODs") developed by Valve,
*   L.L.C ("Valve").  You must obey the GNU General Public License in all
*   respects for all of the code used other than the HL Engine and MODs
*   from Valve.  If you modify this file, you may extend this exception
*   to your version of the file, but you are not obligated to do so.  If
*   you do not wish to do so, delete this exception statement from your
*   version.
*
*/

// Loner-Strike creatures: one framework, providers behind it.
//
// A creature is anything a mode puts in the world to fight or flee from that isn't a player:
// zombies, aliens, wildlife, turrets. Every creature, whoever provides it, is reached through
// ILsCreature (registered in one list), so the bots, the commands and the plugins treat them
// alike. Providers:
//   native  - our own ls_creature entity (CLsCreature): moves on the bot nav mesh with
//             CCreatureImprov (the hostage AI's locomotion, as a sibling class, so hostages
//             don't change), sees and hears players, runs simple behaviours
//   adopted - entities some other code made (MonsterMod's monster_*), wrapped by classname so
//             they're in the list too: alive, health, hostility; they keep their own brain
// Types (health, speed, attack, behaviour...) come from creatures.ini (see CREATURES.md in the
// Loner-Strike tools repo). Nothing here runs until a creature exists: no creatures, stock game.

#pragma once

#include "hostage/hostage_improv.h"

class CLsCreature;
class CCreatureImprov;
class CCreatureFly;

enum LsCreatureCategory
{
	LSC_INFECTED = 0,	// zombies, headcrab-likes, carriers
	LSC_ALIEN,			// hostile aliens: ranged, melee
	LSC_WILDLIFE,		// passive, territorial, predators
	LSC_MECHANICAL,		// turrets, drones, robots, security
	LSC_BOSS,			// big, multi-phase (phases later)
	LSC_SPECIAL,		// flying, teleporting, support, summoning (later)
	LSC_CATEGORY_COUNT
};

// What it does when it has nobody to fight (its "home" behaviour), plus the two it switches to
// What plugins read in pev->iuser3 of an ls_creature (ls_creature_ver 2): what it's doing now
enum LsCreatureState
{
	LSST_NONE = 0,
	LSST_IDLE, LSST_WANDER, LSST_PATROL, LSST_GUARD, LSST_CHASE, LSST_FLEE, LSST_ATTACK, LSST_SEARCH, LSST_DEAD
};

enum LsCreatureBehaviour
{
	LSB_IDLE = 0,		// stand where it is
	LSB_WANDER,			// stroll around its home spot
	LSB_PATROL,			// walk a path_corner chain (or the nav areas around home without one)
	LSB_GUARD,			// hold its home spot, fight only what comes close
	LSB_CHASE,			// hunt: go for the nearest player it knows of, even unseen
	LSB_FLEE,			// run from the threat (hurt, or a passive animal)
	LSB_COUNT
};

// A wave hunter's way of coming at the defenders (key "style"; with none given, one is picked at spawn for a
// spreading hunter while ls_creature_styles is on): plain - straight for them; pusher - straight in without
// a lane of its own, bunching up with others before the rush, never giving up the chase; lurker - walks up
// quietly to a spot near the defenders none of them can see, waits there for a gap (a defender reloading or
// looking away, the wave thinning) and then charges; flanker - comes in wide, from a side
enum LsCreatureStyle
{
	LSY_AUTO = 0, LSY_PLAIN, LSY_PUSHER, LSY_LURKER, LSY_FLANKER, LSY_COUNT
};

enum LsCreatureAttackType
{
	LSA_NONE = 0,
	LSA_MELEE,			// claw, bite: a hit at close range after a wind-up
	LSA_RANGED,			// spit, shot: a trace with spread at range (a turret is ranged and doesn't move)
	LSA_SHOCKWAVE,		// the houndeye's sonic blast: a wind-up, then everyone in sight within blast_radius
						// is hit, less with distance (more with packmates near by: pack_bonus)
};

enum LsCreatureTargeting
{
	LST_NEAREST = 0,
	LST_WEAKEST,		// lowest health it can see
	LST_ATTACKER,		// whoever hurt it last, else the nearest
	LST_RANDOM,
};

enum LsCreatureAnim
{
	LSAN_IDLE = 0,
	LSAN_WALK,
	LSAN_RUN,
	LSAN_ATTACK,
	LSAN_FLINCH,
	LSAN_DIE,
	LSAN_ROOST,			// a flier hanging from a ceiling (by activity: the model's idle)
	LSAN_COUNT
};

enum LsCreatureSound
{
	LSS_IDLE = 0,
	LSS_ALERT,			// noticed someone
	LSS_ATTACK,			// the swing / the shot
	LSS_HIT,			// the swing landed
	LSS_MISS,
	LSS_PAIN,
	LSS_DIE,
	LSS_FLY,			// a flier's wings, now and then while it flies (bots hear it and look up)
	LSS_COUNT
};

const int LS_CREATURE_MAX_TYPES = 48;
const int LS_CREATURE_MAX_SOUNDS = 6;		// per kind
const int LS_CREATURE_MAX_LIST = 512;		// registered creatures (alive, and bodies until they go), all providers

// One creature type: what creatures.ini says about it (or the built-in defaults)
struct LsCreatureType
{
	char name[32];
	char display[48];
	int category;

	float health;
	float speed;			// running
	float walkSpeed;
	float aggression;		// 0 never starts a fight (fights back or flees), 1 attacks anyone it notices
	float detectRadius;		// how far it sees
	float detectFov;		// degrees (360 = all round)
	float hearScale;		// times the bots' hearing ranges (0 = deaf)

	int attack;				// LsCreatureAttackType
	float damage;
	float attackRange;
	float attackRate;		// attacks a second
	float attackDelay;		// wind-up before the hit lands
	float spread;			// ranged: degrees
	float blastRadius;		// shockwave: how far the blast reaches (attack_range is how close it gets first)
	float packBonus;		// shockwave: more damage for each packmate (same type) near by, times (up to 3 of them)

	float fleeHealth;		// flee below this part of its health (0 = never)
	bool fleeHome;			// a flee heads back toward its home (where it spawned), not just away
	int behaviour;			// LsCreatureBehaviour at home
	float guardRadius;		// guard/wander/patrol: how far from home it goes
	int targeting;			// LsCreatureTargeting
	int hates;				// 0 everyone, 1 terrorists only, 2 CTs only; a class filter above (LsHatesFromString)
	float respawn;			// seconds after death it comes back at home (0 = never)
	float corpseTime;		// seconds the body stays
	bool moves;				// false: a turret
	bool friendly;			// on the players' side (a bought turret): attacks creatures only, creatures attack it
	int shotFx;				// ranged shot drawn as: 0 a tracer, 1 an electric zap (vortigaunt), 2 nothing
	float hops;				// chance a second of a sideways hop while chasing (assassin; 0 = never)
	bool flank;				// comes at its target from the side, not straight on
	bool canClimb;			// may path up and down ladders (no built-in type does)
	int frags;				// score for the killer
	int money;				// money for the killer

	char models[256];		// candidates, first that exists wins (space separated)
	char model[96];			// the one chosen
	int skin;
	int body;
	float scale;
	Vector hullMin, hullMax;
	bool glow;
	Vector glowColor;
	bool fallbackGlow;		// only when a later model candidate was chosen (a tinted stand-in)
	Vector fallbackGlowColor;
	int bloodColor;

	// enraged below this part of its health (0 = never): faster, harder hits, quicker animation,
	// with a tell (a deep roar and a pulsing red shell)
	float enrageBelow;
	float enrageSpeed;		// times its speeds
	float enrageDamage;		// times its damage
	float enrageAnim;		// times its attack rate and animation speed
	// fliers (creature_fly.cpp): moved by velocity on MOVETYPE_FLY, the ground nav flown at a height
	bool fly;				// movement = fly
	float cruiseHeight;		// how high over the floor it flies (capped by the ceiling)
	float hoverMin;			// hover_range: the distance it keeps from its target (0 0 = it closes in)
	float hoverMax;
	bool roost;				// hangs from a ceiling while it has nobody to fight, drops when it notices someone
	int flockMin;			// flock: how many a wave brings together (the plugins read it with ls_creature info)
	int flockMax;
	// ranged: a visible ball with travel time (ls_creature_ball) instead of a hit the moment it's made
	bool projectile;
	float projectileSpeed;
	char projectileSprite[64];
	int volley;				// shots an attack, about a fifth of a second apart
	float headDamage;		// times damage to the head (Half-Life's own monsters take 3)

	// tiers 2 and 3 (tougher variants a mode asks for, spawn key tier=2|3): the same look on every
	// type (tier 2 a yellow shell, tier 3 a red-orange shell and a little bigger), a skin or body
	// where the model has one, and health times (1 = the mode decides)
	int tierSkin[2];		// -1 = its own
	int tierBody[2];
	float tierHealth[2];

	char anim[LSAN_COUNT][32];			// sequence names ("" = by activity)
	char sound[LSS_COUNT][160];			// space separated lists, files that exist are kept
	char say[LSS_COUNT][24];			// a sentence group instead (sentences.txt: HG_IDLE...): no precache slots

	// filled in at precache
	bool precached;
	bool usingFallback;		// the first model candidate wasn't there
	bool disabled;			// the file dropped it on a reload: no new spawns (the slot stays for live ones)
	string_t iszName;
	string_t iszModel;		// engine strings: the engine keeps the pointers it's given at precache
	string_t iszSound[LSS_COUNT][LS_CREATURE_MAX_SOUNDS];
	int projectileIndex;	// its projectile's sprite (0: none, the attack hits at once)
	string_t iszProjectile;
	int soundCount[LSS_COUNT];
	char soundFile[LSS_COUNT][LS_CREATURE_MAX_SOUNDS][64];
};

// What every creature exposes, whoever provides it
class ILsCreature
{
public:
	virtual ~ILsCreature() {}

	virtual CBaseEntity *Entity() const = 0;					// for identity (and our own: everything); null once gone
	virtual entvars_t *Vars() const = 0;						// its entvars: the safe way to read position etc. for any provider
	virtual const char *Provider() const = 0;					// "ls", "adopted"
	virtual const LsCreatureType *Type() const = 0;				// may be null (an adopted one without a type)
	virtual int Category() const = 0;
	virtual bool IsAlive() const = 0;
	virtual float Health() const = 0;
	virtual void SetTarget(CBaseEntity *pTarget) = 0;			// null = let it choose
	virtual CBaseEntity *GetTarget() const = 0;
	virtual void SetBehaviour(int behaviour, const Vector *spot) = 0;	// spot = new home (guard, wander)
	virtual int GetBehaviour() const = 0;
	virtual float Threat() const = 0;							// how dangerous, for a bot choosing whom to shoot (0..1)
	virtual bool IsHostileTo(CBaseEntity *pOther) const = 0;	// would it attack this player
	virtual bool LastNoise(Vector *pos, float *when, float *range) const = 0;	// the last sound it made
	virtual void Kill() = 0;									// dies as if killed by the world
};

// A provider: who can make creatures of a type
class ILsCreatureProvider
{
public:
	virtual ~ILsCreatureProvider() {}

	virtual const char *Name() const = 0;
	virtual bool Available() const = 0;
	virtual CBaseEntity *Spawn(int typeIndex, const Vector &origin, float yaw, const char *keys) = 0;
};

// The hostage AI's locomotion for a creature: nav mesh paths (CNavPathFollower), ladders, jumps
// over ledges, local obstacle feelers, unsticking, doors and breakables in the way, keeping its
// distance from others. A sibling of CHostageImprov (the code is the same where it can be), so
// hostages keep their exact behaviour. Without a nav mesh it walks straight at its goal.
class CCreatureImprov: public CImprov
{
public:
	CCreatureImprov(CLsCreature *pCreature);
	~CCreatureImprov();

	virtual void OnMoveToSuccess(const Vector &goal);
	virtual void OnMoveToFailure(const Vector &goal, MoveToFailureType reason);
	virtual void OnInjury(float amount) {}
	virtual bool IsAlive() const;
	virtual void MoveTo(const Vector &goal);
	virtual void LookAt(const Vector &target) { m_isLookingAt = true; m_viewGoal = target; }
	virtual void ClearLookAt() { m_isLookingAt = false; }
	virtual void FaceTo(const Vector &goal) { m_isFacingTo = true; m_faceGoal = goal; }
	virtual void ClearFaceTo() { m_isFacingTo = false; }
	virtual bool IsAtMoveGoal(float error = 20.0f) const;
	virtual bool HasLookAt() const { return m_isLookingAt; }
	virtual bool HasFaceTo() const { return m_isFacingTo; }
	virtual bool IsAtFaceGoal() const { return false; }
	virtual bool IsFriendInTheWay(const Vector &goalPos) const { return false; }
	virtual bool IsFriendInTheWay(CBaseEntity *myFriend, const Vector &goalPos) const { return false; }
	virtual void MoveForward() {}
	virtual void MoveBackward() {}
	virtual void StrafeLeft() {}
	virtual void StrafeRight() {}
	virtual bool Jump();
	virtual void Crouch();
	virtual void StandUp();
	virtual void TrackPath(const Vector &pathGoal, float deltaT);
	virtual void StartLadder(const CNavLadder *ladder, NavTraverseType how, const Vector *approachPos, const Vector *departPos) { m_traversingLadder = true; }
	virtual bool TraverseLadder(const CNavLadder *ladder, NavTraverseType how, const Vector *approachPos, const Vector *departPos, float deltaT);
	virtual bool GetSimpleGroundHeightWithFloor(const Vector *pos, float *height, Vector *normal = nullptr);
	virtual void Run() { m_moveType = Running; }
	virtual void Walk() { m_moveType = Walking; }
	virtual void Stop();
	virtual float GetMoveAngle() const { return m_moveAngle; }
	virtual float GetFaceAngle() const { return m_moveAngle; }
	virtual const Vector &GetFeet() const;
	virtual const Vector &GetCentroid() const;
	virtual const Vector &GetEyes() const;
	virtual bool IsRunning() const { return m_moveType == Running; }
	virtual bool IsWalking() const { return m_moveType == Walking; }
	virtual bool IsStopped() const { return m_moveType == Stopped; }
	virtual bool IsCrouching() const { return m_isCrouching; }
	virtual bool IsJumping() const { return !m_jumpTimer.IsElapsed(); }
	virtual bool IsUsingLadder() const { return false; }
	virtual bool IsOnGround() const;
	virtual bool IsMoving() const { return m_actualVel.IsLengthGreaterThan(10.0f); }
	virtual bool CanRun() const { return true; }
	virtual bool CanCrouch() const { return true; }
	virtual bool CanJump() const { return true; }
	virtual bool IsVisible(const Vector &pos, bool testFOV = false) const;
	virtual bool IsPlayerLookingAtMe(CBasePlayer *pOther, float cosTolerance = 0.95f) const { return false; }
	virtual CBasePlayer *IsAnyPlayerLookingAtMe(int team = 0, float cosTolerance = 0.95f) const { return nullptr; }
	virtual CBasePlayer *GetClosestPlayerByTravelDistance(int team = 0, float *range = nullptr) const { return nullptr; }
	virtual CNavArea *GetLastKnownArea() const { return m_lastKnownArea; }
	virtual void OnUpdate(float deltaT) {}
	virtual void OnUpkeep(float deltaT);
	virtual void OnReset();
	virtual void OnGameEvent(GameEventType event, CBaseEntity *pEntity = nullptr, CBaseEntity *pOther = nullptr) {}
	virtual void OnTouch(CBaseEntity *pOther);

public:
	enum MoveType { Stopped, Walking, Running };

	void SetSpeeds(float walk, float run) { m_walkSpeed = walk; m_runSpeed = run; }
	bool FaceTowards(const Vector &target, float deltaT);	// turn the body; true when facing it
	void ApplyForce(const Vector &force) { m_vel.x += force.x; m_vel.y += force.y; }
	const Vector &GetActualVelocity() const { return m_actualVel; }
	const Vector &GetMoveGoal() const { return m_moveGoal; }
	bool HasPath() const { return m_path.IsValid(); }
	bool HasGoal() const { return m_hasGoal; }
	void ForceRepath();
	bool IsStuck() const { return m_follower.IsStuck() || (m_directStuckTimer.HasStarted() && m_directStuckTimer.GetElapsedTime() > 1.5f); }
	void SetMoveAngle(float angle) { m_moveAngle = angle; }
	void ClearTraffic();				// its planned route no longer counts in the shared traffic (spread)

	// a flier (creature_fly.cpp): the same goals, flown. MoveTo's goal is a spot on the ground,
	// flown at the type's height band; MoveToAir's is a point in the air, flown to as it is
	void SetFly(bool on);
	CCreatureFly *Fly() const { return m_fly; }
	void MoveToAir(const Vector &goal);
	float RunSpeed() const { return m_runSpeed; }
	float WalkSpeed() const { return m_walkSpeed; }
	float CurrentMaxSpeed() const { return MaxSpeed(); }
	friend class CCreatureFly;

private:
	void UpdatePosition(float deltaT);
	void MoveTowards(const Vector &pos, float deltaT);
	bool DiscontinuityJump(float ground, bool onlyJumpDown = false, bool mustJump = false);
	void ResetJump();
	void Wiggle();
	void ClearPath();
	float MaxSpeed() const;

	CLsCreature *m_creature;
	CNavArea *m_lastKnownArea;
	mutable Vector m_centroid;
	mutable Vector m_eye;

	Vector2D m_vel;
	Vector m_actualVel;
	Vector m_lastPosition;
	Vector m_moveGoal;
	bool m_hasGoal;
	MoveType m_moveType;
	float m_walkSpeed;
	float m_runSpeed;
	float m_moveAngle;
	bool m_isCrouching;
	CountdownTimer m_minCrouchTimer;

	Vector m_viewGoal;
	bool m_isLookingAt;
	Vector m_faceGoal;
	bool m_isFacingTo;

	CNavPath m_path;
	CNavPathFollower m_follower;
	CountdownTimer m_repathTimer;		// a failed path isn't tried again every tick
	int m_repathFails;					// failures in a row to about the same goal: the wait doubles (1, 2, 4, 8 s)
	Vector m_failedGoal;
	CountdownTimer m_directCheckTimer;	// the "straight at it" sight check, a few times a second
	bool m_directOk;
	IntervalTimer m_directStuckTimer;	// no path: how long it's made no headway

	NavRelativeDirType m_wiggleDirection;
	CountdownTimer m_wiggleTimer;
	CountdownTimer m_wiggleJumpTimer;
	CountdownTimer m_inhibitObstacleAvoidance;
	CountdownTimer m_jumpTimer;
	bool m_hasJumped;
	bool m_hasJumpedIntoAir;
	Vector m_jumpTarget;
	CountdownTimer m_clearPathTimer;
	bool m_traversingLadder;

	CCreatureFly *m_fly;				// a flier's mover (null: it walks)

	// spread: the nav areas of its planned route, counted in the shared traffic other spreaders avoid
	enum { MAX_TRAFFIC_AREAS = 48 };
	unsigned int m_trafficArea[MAX_TRAFFIC_AREAS];
	int m_trafficCount;
};


// A flier's mover (creature_fly.cpp), beside CCreatureImprov: MOVETYPE_FLY + FL_FLY, moved only by
// velocity (the engine moves it each frame and clips it on the world; players' games smooth it),
// never by setting the origin. Where it goes:
//   route   - the ground nav path, each corner flown at the height band: the floor there plus the
//             type's cruise height, capped by the ceiling (a trace up) less its hull. Air over
//             walkable ground is nearly always open, so there's no air nav
//   direct  - straight in 3D when its hull fits all the way (a trace with its own hull)
//   avoid   - hull feelers ahead (and four ways round when the way ahead is shut), room from
//             other fliers, and a slight bob
// The creature's stuck watch (UpdateFlyStuck) turns it to a free spot when it makes no headway.
class CCreatureFly
{
public:
	CCreatureFly(CLsCreature *pCreature, CCreatureImprov *pImprov);

	void Reset();
	void Update(float deltaT);					// the improv's upkeep (30 a second)
	void OnNewGoal(bool air);					// MoveTo / MoveToAir
	void Invalidate() { m_pathCount = 0; m_pathFails = 0; m_repathAt = 0.0f; }
	bool HasPath() const { return m_pathCount > 0; }
	bool Direct() const { return m_direct; }
	float FloorZ() const { return m_floorZ; }	// the floor under it now (a trace down, 10 a second)
	float CeilingZ() const { return m_ceilZ; }	// the ceiling over it (or how far a trace up got)
	float BandZ(const Vector &ground);			// the height it flies at over this spot on the ground
	bool HullClear(const Vector &from, const Vector &to) const;	// its hull fits all the way
	bool HullFree(const Vector &at) const;		// its hull fits here (the world and players)
	Vector Center(const Vector &origin) const;	// its hull's middle for an origin
	Vector AimPoint();							// where it's steering now (the route's next corner, or the goal)
	const Vector &Velocity() const { return m_vel; }
	bool AtGate() const { return gpGlobals->time < m_gateUntil; }	// pressed against a mode's barricade (a gate: not stuck)
	void SetVelocity(const Vector &v) { m_vel = v; }
	void Hold(float seconds) { m_holdUntil = gpGlobals->time + seconds; }	// hover in place a moment
	float SpeedScale() const { return m_speedScale; }
	void SetSpeedScale(float s) { m_speedScale = s; }
	int HullType() const;

private:
	void Senses();								// floor, ceiling, feelers (10 a second)
	bool ComputePath(const Vector &goal);
	Vector GoalPoint() const;					// the goal as it's flown (MoveTo's: on the band)

	CLsCreature *m_creature;
	CCreatureImprov *m_improv;
	Vector m_vel;
	bool m_air;							// the goal is a point in the air (MoveToAir)
	bool m_direct;
	float m_directAt;
	float m_sensesAt;
	float m_floorZ, m_ceilZ;
	Vector m_avoid;						// the feelers' push, fading
	float m_avoidUntil;
	Vector m_sep;						// room from other fliers
	float m_gateUntil;
	float m_goalBand;					// a ground goal's flying height (a hull trace: kept a moment)
	Vector m_goalBandFor;
	float m_goalBandAt;
	float m_phase;						// the bob
	float m_holdUntil;
	float m_speedScale;					// a swoop's burst (1 = its speed)

	enum { MAX_FLY_PATH = 64 };
	Vector m_path[MAX_FLY_PATH];			// the route's corners on the ground
	float m_band[MAX_FLY_PATH];				// each corner's flying height (lazily; -1e9 = not yet)
	int m_pathCount;
	int m_pathIndex;
	Vector m_pathGoal;					// what the route was made for
	float m_pullAt;
	float m_repathAt;
	int m_pathFails;
};

// The energy ball a ranged creature fires with "projectile = 1" (the controller's; spitters can):
// a sprite moved by velocity that hits the first solid thing or player in its way, never one of
// its own side. One edict each, at most LS_PROJECTILE_MAX in flight
class CLsProjectile: public CBaseEntity
{
public:
	virtual void Spawn();
	virtual int ObjectCaps() { return (CBaseEntity::ObjectCaps() & ~FCAP_ACROSS_TRANSITION) | FCAP_MUST_RELEASE; }
#ifdef REGAMEDLL_API
	virtual void OnDestroy();
#endif
	void EXPORT BallThink();
	void EXPORT BallTouch(CBaseEntity *pOther);

	static CLsProjectile *Fire(CLsCreature *pOwner, const Vector &from, const Vector &dir, float speed, float damage, int sprite, int team);

	EHANDLE m_owner;
	float m_damage;
	float m_dieAt;
	float m_frames;
	int m_team;							// its side (pev->team of the creature): never hits that side
	EHANDLE m_aimedAt;					// for the stats: whom it was fired at
	float m_aimedSpeed;					// how fast they were moving across the line when it was fired
};
const int LS_PROJECTILE_MAX = 64;
int LsProjectilesLive();

// Our own creature entity, "ls_creature". A map can place it (keys below), the server command
// and plugins can make it (create_entity + keys + DispatchSpawn, or ls_creature spawn).
// Keys: type, behaviour, path (first path_corner of a patrol; "patrol" also works), radius,
//       respawn, health, speed, damage, aggression, detect, hates, persist (1 = survives round
//       restarts), plus the usual origin/angles
class CLsCreature: public CBaseMonster
{
public:
	virtual void Spawn();
	virtual void Precache();
	virtual void KeyValue(KeyValueData *pkvd);
	virtual int ObjectCaps();
	virtual void Restart();
	virtual int Classify() { return CLASS_ALIEN_MONSTER; }
	virtual void TraceAttack(entvars_t *pevAttacker, float flDamage, Vector vecDir, TraceResult *ptr, int bitsDamageType);
	virtual BOOL TakeDamage(entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType);
	virtual void Killed(entvars_t *pevAttacker, int iGib);
	virtual BOOL IsAlive() { return pev->deadflag == DEAD_NO && pev->health > 0.0f; }
	virtual int BloodColor() { return m_bloodColor; }
	virtual void Touch(CBaseEntity *pOther);
#ifdef REGAMEDLL_API
	virtual void OnDestroy();
#endif

public:
	void EXPORT CreatureThink();
	void CreatureThinkBody();

	// what the framework asks of it (LsNativeCreature forwards here)
	const LsCreatureType *GetType() const;
	int GetTypeIndex() const { return m_type; }
	void SetTarget(CBaseEntity *pTarget);
	CBaseEntity *GetTarget() const { return m_target; }
	void SetBehaviour(int behaviour, const Vector *spot);
	int GetBehaviour() const { return m_behaviour; }
	bool IsHostileTo(CBaseEntity *pOther) const;
	bool LastNoise(Vector *pos, float *when, float *range) const;
	void KillQuietly();

	// for the locomotion
	void OnMoveToSuccess(const Vector &goal);
	void OnMoveToFailure(const Vector &goal, int reason);

	// heard something (from the bots' game events)
	void OnGameEvent(GameEventType event, CBaseEntity *pEntity, CBaseEntity *pOther);

private:
	enum Mode { MODE_HOME, MODE_CHASE, MODE_ATTACK, MODE_SEARCH, MODE_FLEE, MODE_DEAD };

	void Setup();					// from the type and the keys, at spawn and at each respawn
	void ComeBack();
	bool SpawnSpotFree();			// its spawn spot clear for it (nobody there; a flier's own hull in the air)
	void UpdateSenses();
	void UpdateHome();
	void UpdateChase();
	void UpdateAttack();
	void UpdateSearch();
	void UpdateFlee();
	void UpdateAnimation();
	bool CanSee(CBaseEntity *pOther, bool alert, bool thorough) const;
	bool WantsToFight(CBaseEntity *pOther, float dist) const;
	bool SkipsTarget(CBaseEntity *pOther) const { return pOther == m_skipTarget && gpGlobals->time < m_skipUntil; }
	void Notice(CBaseEntity *pOther, bool alert);
	void StartAttack();
	float MeleeStartRange() const;	// where a melee one starts its swing (a lunger: further, by its speed)
	void LandAttack();
	void StartFlee(const Vector &from);
	void GoHome();
	bool PickWanderSpot(Vector *spot, float radius) const;
	bool PickFleeSpot(Vector *spot, const Vector &from) const;
	CBaseEntity *NextPatrolCorner(CBaseEntity *pFrom) const;
	void SetAnim(int anim, bool restart = false);
	void ResolveAnims();			// idle/walk/run sequences and their ground speeds, once per model
	int PickSequence(int anim);
	void UpdateStuck();				// no headway: jump, repath, then back to an earlier spot unseen
	bool SeenByAnyone(const Vector &spot) const;
	bool FreeSpot(const Vector &spot) const;
	bool FindFreeSpot(Vector *spot) const;
	void PlaySound(int kind, float volume = VOL_NORM);
	void Shockwave();				// LSA_SHOCKWAVE's blast
	int PackNear() const;			// live packmates (same type, same side) within its blast radius
	void MakeNoise(float range);
	void PickStyle();				// a wave hunter's style at spawn (LsCreatureStyle)
	bool LurkTick(CBaseEntity *pTarget, float dist);	// a lurker's approach and wait (true: it's handled this think)
	bool PickLurkSpot(CBaseEntity *pTarget, Vector *spot) const;
	bool PackTick(float dist);		// a pusher far off, waiting for its pack (true: walking this think)
	float Dist2D(CBaseEntity *pOther) const { return (pOther->pev->origin - pev->origin).Make2D().Length(); }

public:
	int m_type;
	int m_behaviour;			// home behaviour now
	int m_homeBehaviour;		// as spawned (round restarts go back to it)
	Vector m_home;
	Vector m_homeAngles;
	Vector m_spawnOrigin;
	Vector m_spawnAngles;
	float m_guardRadius;
	float m_respawn;
	bool m_persist;				// survives round restarts (map-placed ones always do)
	bool m_fromMap;
	string_t m_patrolStart;

	// per-creature overrides from keys (0 = the type's)
	float m_keyHealth, m_keySpeed, m_keyDamage, m_keyAggression, m_keyDetect;
	int m_keyHates;
	int m_tier;					// 1..3 (key "tier"; 0 = 1)
	int m_keyFriendly;			// key "friendly": 0 the type's, 1 no, 2 yes
	bool m_spread;				// key "spread" 1: a hunter that keeps off the routes its kind already takes
	int m_keyStyle;				// key "style": LSY_* + 1 (0 not given: picked at spawn, see LsCreatureStyle)
	int m_style;				// its style now (LSY_PLAIN when off)
	int m_lurkPhase;			// a lurker: 0 not yet near, 1 on its way to its spot, 2 waiting there, 3 sprung
	Vector m_lurkSpot;
	float m_lurkSince;			// ...on its way / waiting since then
	float m_lurkUntil;			// ...waits till then at the most
	float m_packWaitUntil;		// a pusher: walking for its pack to catch up till then
	float m_packDone;			// ...the rush is on (no more waiting) after then
								// and comes in on its own line (waves: several ways in, not one file)
	int m_ownerIndex;			// key "owner": the player who placed it (its kills are theirs)
	float m_keyFleeHp;			// key "flee_hp" + 1 (0 = the type's; flee_hp=0 = never flees, not even a passive one)

	CCreatureImprov *m_improv;

private:
	Mode m_mode;
	EHANDLE m_target;
	EHANDLE m_forcedTarget;		// told whom to attack (ls_creature target)
	EHANDLE m_skipTarget;		// one it couldn't get to (up a ladder): left alone a while
	float m_skipUntil;
	float m_cantReachSince;		// close below the target and not getting higher, since (0 = not)
	float m_cantReachZ;
	EHANDLE m_lastAttacker;
	EHANDLE m_noticing;			// seen, not yet sure
	float m_noticeStart;
	Vector m_targetLastSeen;
	float m_targetSeenAt;
	Vector m_searchSpot;
	float m_searchUntil;
	Vector m_fleeFrom;
	float m_fleeUntil;
	float m_fleeCooldown;
	EHANDLE m_patrolCorner;
	float m_waitUntil;			// standing still at a wander/patrol stop
	float m_nextSense;
	float m_nextFullThink;
	float m_nextRepath;
	Vector m_lastMoveTo;
	float m_attackStart;		// wind-up started (0 = not attacking)
	bool m_attackLanded;
	float m_nextAttack;
	float m_nextIdleSound;
	float m_painSoundAt;
	float m_flinchUntil;
	float m_deadAt;
	int m_anim;
	int m_seq[3];				// LSAN_IDLE, LSAN_WALK, LSAN_RUN
	float m_seqGround[3];		// their linear speeds (0 = in place)
	bool m_hasRun;
	bool m_animMoving;
	float m_attackFramerate;	// the swing played to fit the attack rate
	float m_attackAnimEnd;
	float m_swingUntil;			// ls_creature swing: held still, facing m_swingSpot, until then
	Vector m_swingSpot;
	Vector m_progressPos;		// stuck watch
	float m_nextProgress;
	int m_stuckSecs;
	Vector m_crumbs[4];			// spots it walked through lately (where it goes back to when stuck)
	int m_crumbCount;
	int m_crumbNext;
	Vector m_noisePos;
	float m_noiseAt;
	float m_noiseRange;
	float m_runSpeed;
	float m_walkSpeed;
	float m_damage;
	float m_aggression;
	float m_detect;
	int m_hates;
	bool m_enraged;
	float m_animScale;			// enraged: attacks and animation this much quicker
	bool m_friendly;
	float m_speedScale;			// ls_creature speed: times its walk and run (until it dies)

	void ApplyLook();
	void Enrage();
public:
	int Tier() const { return m_tier < 2 ? 1 : m_tier; }
	void SetTier(int tier);				// 1..3 (0 = 1), on a live one too
	void SetSpeedScale(float scale);	// times its normal walk and run (0.2..3), until it dies
	void Resume();						// back to its own behaviour and home, no forced target
	void Swing(const Vector &spot);		// ls_creature swing: face the spot and play its attack (no damage)
	void PublishState();				// pev->iuser3 = its state (LsCreatureState), pev->enemy = whom it's after
	bool Friendly() const { return m_friendly; }
	bool Enraged() const { return m_enraged; }

	// fliers (creature_fly.cpp)
	bool Flies() const { const LsCreatureType *t = GetType(); return t && t->fly; }
	bool Roosting() const { return m_roosting; }
	const Vector &SpawnOrigin() const { return m_spawnOrigin; }
	void FireProjectile(CBaseEntity *pTarget);		// a ranged type with projectile = 1: one ball at them
	bool HeadHit(const TraceResult *ptr);			// a hit near its head bone (models whose hitboxes have no groups)
private:
	void FlySetup();				// Setup's part for a flier: MOVETYPE_FLY, FL_FLY, no drop to the floor
	void FlyThink();				// the mode updates for a flier
	void UpdateFlyHome();
	void UpdateFlyChase();
	void UpdateFlyAttack();
	void UpdateFlyStuck();			// no headway: a free spot, then a fresh route; 20 s: removed
	void UpdateFlyAnimation();
	void FlyKilled(CBaseEntity *pKiller);	// falls out of the air
	void FlyNoticed();				// roosting: drops from the ceiling
	void FlyVolley();				// the rest of a volley (volley > 1)
	void FlyFlap();					// wing sounds and the noise bots hear
	bool FlyFree(const Vector &spot) const;
	bool FindFlySpot(Vector *spot, float minR, float maxR, const Vector *hiddenFrom = nullptr) const;
	bool FindRoost(const Vector &from, Vector *spot) const;
	void SetFlyGoal(const Vector &spot, bool air);
	void FlyLog(const char *fmt, ...);

	bool m_roosting;				// hanging from the ceiling
	bool m_hasRoost;
	Vector m_roostSpot;
	float m_roostUntil;				// a short hang between swoops (0: hangs until it notices someone)
	int m_flyPhase;					// a swoop: 0 closing in, 1 diving, 2 pulling up; a hoverer: 0 closing, 1 holding, 2 to cover
	float m_flyPhaseAt;
	Vector m_flyPoint;
	Vector m_flyGoal;				// the last goal given (SetFlyGoal: not again every think)
	float m_flyGoalAt;
	int m_flyStuckSecs;
	float m_flyLastDist;
	Vector m_flyLastPos;
	float m_flyEscapeUntil;
	int m_flyEscapes;
	float m_flySpawnAt;
	bool m_flyEngaged;
	float m_nextFlap;
	float m_solidCheckAt;
	int m_volleyLeft;
	float m_volleyAt;
	int m_headBone;					// -2 not looked up yet, -1 none
	float m_orbit;					// a hoverer drifts round its target this way (+1 / -1)
	float m_dropUntil;				// dropping from the roost
	int m_dirSeq[6];				// a model with forward/backward/left/right/up/down (the controller): -1 none
	bool m_dirResolved;
	float m_hangSince;				// on the roost since (the landing plays first)
};

// A barnacle: a ceiling hazard a mapper places ("ls_barnacle", Half-Life's barnacle.mdl). Its tongue
// hangs to the floor; a player who walks into it is hauled up and chewed until the barnacle is shot
// dead or they are. Keys: health (25), damage (10 a bite), length (longest tongue, 512), speed (haul,
// 80 u/s), hates (all | t | ct). Comes back every round.
class CLsBarnacle: public CBaseMonster
{
public:
	virtual void Spawn();
	virtual void Precache();
	virtual void KeyValue(KeyValueData *pkvd);
	virtual int ObjectCaps() { return (CBaseMonster::ObjectCaps() & ~FCAP_ACROSS_TRANSITION) | FCAP_MUST_RESET; }
	virtual void Restart();
	virtual int Classify() { return CLASS_ALIEN_MONSTER; }
	virtual BOOL TakeDamage(entvars_t *pevInflictor, entvars_t *pevAttacker, float flDamage, int bitsDamageType);
	virtual void Killed(entvars_t *pevAttacker, int iGib);
	virtual int BloodColor() { return BLOOD_COLOR_RED; }

	void EXPORT BarnacleThink();

private:
	void Setup();
	void Release();
	void SetTongue(float length);
	bool Wants(CBasePlayer *pPlayer) const;

	float m_maxHealth;
	float m_bite;
	float m_maxLength;
	float m_haul;
	int m_hates;
	float m_tongue;				// how far it hangs now
	EHANDLE m_victim;
	float m_nextBite;
	bool m_ready;				// its model and sounds got precache slots
};

// The registry and what the rest of the game DLL calls
void LsCreatures_RegisterCVars();
void LsCreaturesPrecache();										// CWorld::Precache: types in ls_creature_precache
void LsCreaturesServerActivate();								// the map runs: spawning by command allowed
void LsCreaturesServerDeactivate();
void LsCreaturesOnEvent(GameEventType event, CBaseEntity *pEntity, CBaseEntity *pOther);	// from CBotManager::OnEvent
void LsCreature_f();											// "ls_creature" server command

int LsCreatureTypeIndex(const char *name);						// -1 when unknown
LsCreatureType *LsCreatureTypeAt(int index);
bool LsCreaturePrecacheType(int index);							// only during map load; true when ready
CBaseEntity *LsCreatureSpawn(const char *type, const Vector &origin, float yaw, const char *keys);

bool LsCreatureRegister(ILsCreature *pCreature);				// the list owns it (false: the list is full, it was deleted)
void LsCreatureUnregister(CBaseEntity *pEntity);
void LsCreatureTrafficReset();									// spread: no routes counted (map start)
float LsCreatureTraffic(unsigned int areaId);					// spreaders' planned routes through this nav area
int LsCreatureCount();											// registered, alive or dead (iterate with LsCreatureAt)
ILsCreature *LsCreatureAt(int i);								// null for a gone one
ILsCreature *LsCreatureOf(CBaseEntity *pEntity);				// null when it isn't a creature
bool LsCreaturesExist();										// cheap: anything registered at all
int LsCreatureShouldCollide(edict_t *pentTouched, edict_t *pentOther);	// NEW_DLL_FUNCTIONS: creatures pass through each other

extern cvar_t ls_creature_debug;
extern cvar_t ls_creature_styles;
const char *LsCreatureStyleName(int style);

// Loner-Strike watchdog: where the game DLL was when a server frame stops coming (a hang). The main
// thread leaves cheap marks (a string and an entity index) in a ring; a second thread notices
// when frames stop for ls_watchdog seconds and writes the last marks to ls_watchdog.log in the
// game folder. A last mark that's an "end" means the time went outside the game DLL (the engine
// or a plugin).
void LsMark(const char *where, int ent = 0);
void LsMarkText(const char *text);				// a short copy kept beside the newest mark (a command's name)
void LsWatchdogFrame();
double LsPerfClock();							// ls_perf: now in seconds (0 while ls_perf is off)
void LsPerfAddCreature(double seconds);
void LsPerfAddBots(double seconds);
void LsPerfFrame();
float LsCreatureCapNow();
bool LsCreaturePathBudget();									// path searches across all creatures: two a frame
extern cvar_t ls_creature_flylog;
void LsFlyStatsReset();
void LsFlyStatsPrint();
void LsFlyNoteEngaged(float after);
bool LsCmdDirect();
void LsModeFlierSpawned(const Vector &at);		// bot/cs_bot_ls_modes.cpp: the Last Stand air watch looks there							// inside an ls_cmd call (cs_bot_ls_api.cpp): the answer goes in a cvar, not the console
const char *LsSequenceName(CBaseEntity *pEntity, int seq);
bool LsCreatureIsFriendly(CBaseEntity *pEntity);			// a creature on the players' side (pev->team 1): bots never shoot it						// ls_creature_max, lowered while the server's fps is low (ls_creature_adaptive)						// StartFrame: a frame came

// ls_perf sections: time spent in a named piece of code, summed over a report window (LS_PROF("name")
// at the top of a block). Nothing is measured while ls_perf is 0 (the clock isn't read).
int LsProfRegister(const char *name);
void LsProfAdd(int slot, double seconds);
class LsProfScope
{
public:
	LsProfScope(int slot) : m_slot(slot), m_t0(LsPerfClock()) {}
	~LsProfScope() { if (m_t0 > 0.0) LsProfAdd(m_slot, LsPerfClock() - m_t0); }
private:
	int m_slot;
	double m_t0;
};
#define LS_PROF_CAT2(a, b) a##b
#define LS_PROF_CAT(a, b) LS_PROF_CAT2(a, b)
#define LS_PROF(name) static int LS_PROF_CAT(s_lsProfSlot, __LINE__) = LsProfRegister(name); LsProfScope LS_PROF_CAT(lsProfScope, __LINE__)(LS_PROF_CAT(s_lsProfSlot, __LINE__))
void LsWatchdogStart();						// GameDLLInit
void LsWatchdogStop();						// GameShutdown, before the engine unloads the DLL
