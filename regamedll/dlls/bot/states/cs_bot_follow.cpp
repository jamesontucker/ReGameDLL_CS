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

#include "precompiled.h"

// Follow our leader
void FollowState::OnEnter(CCSBot *me)
{
	me->StandUp();
	me->Run();
	me->DestroyPath();

	m_isStopped = false;
	m_stoppedTimestamp = 0.0f;

	// to force immediate repath
	m_lastLeaderPos.x = -99999999.9f;
	m_lastLeaderPos.y = -99999999.9f;
	m_lastLeaderPos.z = -99999999.9f;

	m_lastSawLeaderTime = 0;

	// set re-pathing frequency
	m_repathInterval.Invalidate();

	m_lsFrom = me->pev->origin;
	m_lsFromAt = gpGlobals->time;
	m_lsStalls = 0;
	me->m_lsFollowFreeUntil = 0.0f;

	m_isSneaking = false;

	m_walkTime.Invalidate();
	m_isAtWalkSpeed = false;

	m_leaderMotionState = INVALID;
	m_idleTimer.Start(RANDOM_FLOAT(2.0f, 5.0f));
}

// Determine the leader's motion state by tracking his speed
void FollowState::ComputeLeaderMotionState(float leaderSpeed)
{
	// walk = 130, run = 250
	const float runWalkThreshold = 140.0f;
	const float walkStopThreshold = 10.0f;
	LeaderMotionStateType prevState = m_leaderMotionState;
	if (leaderSpeed > runWalkThreshold)
	{
		m_leaderMotionState = RUNNING;
		m_isAtWalkSpeed = false;
	}
	else if (leaderSpeed > walkStopThreshold)
	{
		// track when began to walk
		if (!m_isAtWalkSpeed)
		{
			m_walkTime.Start();
			m_isAtWalkSpeed = true;
		}

		const float minWalkTime = 0.25f;
		if (m_walkTime.GetElapsedTime() > minWalkTime)
		{
			m_leaderMotionState = WALKING;
		}
	}
	else
	{
		m_leaderMotionState = STOPPED;
		m_isAtWalkSpeed = false;
	}

	// track time spent in this motion state
	if (prevState != m_leaderMotionState)
	{
		m_leaderMotionStateTime.Start();
		m_waitTime = RANDOM_FLOAT(1.0f, 3.0f);
	}
}

// Loner-Strike: left behind by a leader who's gone on, and not getting anywhere (a step it has to
// jump, a teammate in the doorway). The path made again twice a second here started everything
// over each time - the stuck check, the give-up time, the wait behind a friend - so none of them
// ever came of anything, and it stood there for good. For a few seconds the path it has is kept and
// it's let get free of it the usual way (a second go: another way round); true meanwhile
bool FollowState::LsStalled(CCSBot *me, float away)
{
	float now = gpGlobals->time;
	if (!LsFight())
		return false;
	// (close by, getting somewhere, or standing for a reason: nothing to get free of)
	if (away < 400.0f || (me->pev->origin - m_lsFrom).Make2D().IsLengthGreaterThan(80.0f) || me->LsHeldStill())
	{
		m_lsFrom = me->pev->origin;
		m_lsFromAt = now;
		m_lsStalls = 0;
		me->m_lsFollowFreeUntil = 0.0f;
		return false;
	}
	if (now < me->m_lsFollowFreeUntil)
		return true;
	if (now - m_lsFromAt > 1.2f + 3.2f * m_lsStalls)
	{
		m_lsStalls++;
		me->m_lsFollowFreeUntil = now + 3.0f;
		me->LsFollowUnstick(away, m_lsStalls);
		return true;
	}
	return false;
}

// Follow our leader
// TODO: Clean up this nasty mess
void FollowState::OnUpdate(CCSBot *me)
{
	LS_PROF("OnUpdate");
	// if we lost our leader, give up
	if (!m_leader || !m_leader->IsAlive())
	{
		me->Idle();
		return;
	}

	float lsAway = float((m_leader->pev->origin - me->pev->origin).Length());
	bool lsStalled = LsStalled(me, lsAway);

	// Loner-Strike: a conga line - single file on the leader's own trail, a set gap behind
	if (me->LsCongaTick(m_leader))
		return;

	// if we are carrying the bomb and at a bombsite, plant
	if (me->IsCarryingBomb() && me->IsAtBombsite())
	{
		// plant it
		me->SetTask(CCSBot::PLANT_BOMB);
		me->PlantBomb();

		// radio to the team
		me->GetChatter()->PlantingTheBomb(me->GetPlace());
		return;
	}

	// look around
	me->UpdateLookAround();

	// if we are moving, we are not idle
	if (me->IsNotMoving() == false)
		m_idleTimer.Start(RANDOM_FLOAT(2.0f, 5.0f));

	// compute the leader's speed
	float leaderSpeed = Vector2D(m_leader->pev->velocity.x, m_leader->pev->velocity.y).Length();

	// determine our leader's movement state
	ComputeLeaderMotionState(leaderSpeed);

	// track whether we can see the leader
	bool isLeaderVisible;
	if (me->IsVisible(&m_leader->pev->origin))
	{
		m_lastSawLeaderTime = gpGlobals->time;
		isLeaderVisible = true;
	}
	else
	{
		isLeaderVisible = false;
	}

	// determine whether we should sneak or not
	const float farAwayRange = 750.0f;
	if ((m_leader->pev->origin - me->pev->origin).IsLengthGreaterThan(farAwayRange))
	{
		// far away from leader - run to catch up
		m_isSneaking = false;
	}
	else if (isLeaderVisible)
	{
		// if we see leader walking and we are nearby, walk
		if (m_leaderMotionState == WALKING)
			m_isSneaking = true;

		// if we are sneaking and our leader starts running, stop sneaking
		if (m_isSneaking && m_leaderMotionState == RUNNING)
			m_isSneaking = false;
	}

	// if we haven't seen the leader for a long time, run
	const float longTime = 20.0f;
	if (gpGlobals->time - m_lastSawLeaderTime > longTime)
		m_isSneaking = false;

	// (Loner-Strike: a trade partner falling past 280 behind runs to close up, whatever pace its entry keeps)
	if (m_isSneaking && me->LsPairMate() && (m_leader->pev->origin - me->pev->origin).IsLengthGreaterThan(280.0f))
		m_isSneaking = false;
	if (m_isSneaking)
		me->Walk();
	else
		me->Run();

	bool repath = false;

	// if the leader has stopped, hide nearby
	const float nearLeaderRange = 250.0f;
	if (!me->HasPath() && m_leaderMotionState == STOPPED && m_leaderMotionStateTime.GetElapsedTime() > m_waitTime)
	{
		// throttle how often this check occurs
		m_waitTime += RANDOM_FLOAT(1.0f, 3.0f);

		// the leader has stopped - if we are close to him, take up a hiding spot
		if ((m_leader->pev->origin - me->pev->origin).IsLengthLessThan(nearLeaderRange))
		{
			const float hideRange = 250.0f;
			if (me->TryToHide(nullptr, -1.0f, hideRange, false, USE_NEAREST))
			{
				me->ResetStuckMonitor();
				return;
			}
		}
	}

	// if we have been idle for awhile, move
	if (m_idleTimer.IsElapsed())
	{
		repath = true;

		// always walk when we move such a short distance
		if (!LsFight() || lsAway < 600.0f)
			m_isSneaking = true;
	}

	// if our leader has moved, repath (don't repath if leading is stopping)
	if (leaderSpeed > 100.0f && m_leaderMotionState != STOPPED)
	{
		repath = true;
	}
	// (Loner-Strike: a leader crouch-walking or walking slowly away: kept up with once the gap
	// opens past personal space, not left until it's 450 off)
	else if (LsFight() && leaderSpeed > 40.0f && (m_leader->pev->origin - me->pev->origin).IsLengthGreaterThan(me->LsPairMate() ? 220.0f : 300.0f))
	{
		repath = true;
	}

	if (LsFight() && lsAway > 600.0f)
	{
		// (Loner-Strike: left well behind with no path, the leader standing or not: after them now,
		// not when it gets bored)
		if (!me->HasPath())
			repath = true;
		// (and one that still leads to about where they are is kept: not made again twice a second
		// the whole way across the map)
		else if ((m_leader->pev->origin - m_lastLeaderPos).IsLengthLessThan(0.25f * lsAway))
			repath = false;
	}
	if (lsStalled && me->HasPath())
		repath = false;

	// move along our path
	if (me->UpdatePathMovement(NO_SPEED_CHANGE) != CCSBot::PROGRESSING)
	{
		me->DestroyPath();
	}

	// recompute our path if necessary
	if (repath && m_repathInterval.IsElapsed())
	{
		// recompute our path to keep us near our leader
		m_lastLeaderPos = m_leader->pev->origin;

		// (Loner-Strike: not one that's trying to get free)
		if (!lsStalled)
			me->ResetStuckMonitor();

		// (Loner-Strike: already a few steps off a leader who's hardly moving: it stays and looks
		// round, rather than shuffling up to them)
		float lsGap = float((m_leader->pev->origin - me->pev->origin).Length2D());
		if (LsFight() && leaderSpeed < 40.0f && lsGap > 150.0f && lsGap < (me->LsPairMate() ? 330.0f : 450.0f))
		{
			me->DestroyPath();
			m_repathInterval.Start(0.5f);
			m_idleTimer.Reset();
			return;
		}

		const float runSpeed = 200.0f;
		const float collectRange = (leaderSpeed > runSpeed) ? 600.0f : 400.0f;
		FollowTargetCollector collector(m_leader);
		SearchSurroundingAreas(TheNavAreaGrid.GetNearestNavArea(&m_lastLeaderPos), &m_lastLeaderPos, collector, collectRange);

		if (cv_bot_debug.value > 0.0f)
		{
			for (int i = 0; i < collector.m_targetAreaCount; i++)
				collector.m_targetArea[i]->Draw(255, 0, 0, 2);
		}

		// move to one of the collected areas
		if (collector.m_targetAreaCount)
		{
			CNavArea *target = nullptr;
			Vector targetPos;

			// Loner-Strike: personal space - places a few steps from the leader, not on top of
			// them (it kept closing right in, then wandering off when bored, then back)
			CNavArea *spaced[FollowTargetCollector::MAX_TARGET_AREAS];
			int spacedCount = 0;
			if (LsFight())
			{
				for (int a = 0; a < collector.m_targetAreaCount; a++)
				{
					float d = float((*collector.m_targetArea[a]->GetCenter() - m_leader->pev->origin).Length2D());
					// (a trade partner closer: a second behind, not three - at 480 behind most of its entry's
					// killers were out of its reach when he went down)
					if (d > (me->LsPairMate() ? 130.0f : 180.0f) && d < (me->LsPairMate() ? 320.0f : 500.0f))
						spaced[spacedCount++] = collector.m_targetArea[a];
				}
			}
			CNavArea **pool = spacedCount ? spaced : collector.m_targetArea;
			int poolCount = spacedCount ? spacedCount : collector.m_targetAreaCount;

			// if we are idle, pick a random area
			if (m_idleTimer.IsElapsed() && !(LsFight() && lsAway > 600.0f))
			{
				target = pool[RANDOM_LONG(0, poolCount - 1)];
				targetPos = *target->GetCenter();
				me->PrintIfWatched("%4.1f: Bored. Repathing to a new nearby area\n", gpGlobals->time);
			}
			else
			{
				me->PrintIfWatched("%4.1f: Repathing to stay with leader.\n", gpGlobals->time);

				// find closest area to where we are
				CNavArea *area;
				float closeRangeSq = 9999999999.9f;
				Vector close;

				for (int a = 0; a < poolCount; a++)
				{
					area = pool[a];
					area->GetClosestPointOnArea(&me->pev->origin, &close);

					real_t rangeSq = (me->pev->origin - close).LengthSquared();
					if (rangeSq < closeRangeSq)
					{
						target = area;
						targetPos = close;
						closeRangeSq = rangeSq;
					}
				}
			}

			if (!me->ComputePath(target, nullptr, FASTEST_ROUTE))
			{
				me->PrintIfWatched("Pathfind to leader failed.\n");
			}

			// throttle how often we repath
			m_repathInterval.Start(0.5f);
			m_idleTimer.Reset();
		}
		// (Loner-Strike: nowhere ahead of them - running at a wall, into a dead end: to them)
		else if (LsFight() && lsAway > 400.0f)
		{
			me->ComputePath(TheNavAreaGrid.GetNearestNavArea(&m_lastLeaderPos), &m_lastLeaderPos, FASTEST_ROUTE);
			m_repathInterval.Start(0.5f);
		}
	}
}

void FollowState::OnExit(CCSBot *me)
{
	;
}
