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

// Move towards currently heard noise
void InvestigateNoiseState::AttendCurrentNoise(CCSBot *me)
{
	if (!me->IsNoiseHeard() && me->GetNoisePosition())
		return;

	// Loner-Strike: no noise left to go to (forgotten before this state ran): nothing to attend, and the next update
	// goes idle with no path. The stock check let that through and read the position through a null pointer - a test
	// server crashed here mid-round (de_mirage, Windows, 2026-12-17)
	if (!me->GetNoisePosition())
	{
		m_checkNoisePosition = me->pev->origin;
		me->DestroyPath();
		return;
	}

	// remember where the noise we heard was
	m_checkNoisePosition = *me->GetNoisePosition();

	// tell our teammates (unless the noise is obvious, like gunfire)
	if (me->IsWellPastSafe() && me->HasNotSeenEnemyForLongTime() && me->GetNoisePriority() != PRIORITY_HIGH)
		me->GetChatter()->HeardNoise(me->GetNoisePosition());

	// figure out how to get to the noise
	me->PrintIfWatched("Attending to noise...\n");
	me->ComputePath(me->GetNoiseArea(), &m_checkNoisePosition, SAFEST_ROUTE);

	// consume the noise
	me->ForgetNoise();
}

void InvestigateNoiseState::OnEnter(CCSBot *me)
{
	AttendCurrentNoise(me);
}

// Use TravelDistance instead of distance...
void InvestigateNoiseState::OnUpdate(CCSBot *me)
{
	LS_PROF("OnUpdate");
	float newNoiseDist;
	if (me->ShouldInvestigateNoise(&newNoiseDist))
	{
		Vector toOldNoise = m_checkNoisePosition - me->pev->origin;
		const float muchCloserDist = 100.0f;
		if (toOldNoise.IsLengthGreaterThan(newNoiseDist + muchCloserDist))
		{
			// new sound is closer
			AttendCurrentNoise(me);
		}
	}

	// if the pathfind fails, give up
	if (!me->HasPath())
	{
		me->Idle();
		return;
	}

	// get distance remaining on our path until we reach the source of the noise
	float noiseDist = (m_checkNoisePosition - me->pev->origin).Length();

	// Loner-Strike: closing in, a good player keeps the crosshair where it'll come out (the
	// map's angles toward the sound), now and then; a newer one just runs at it
	if (LsFight() && !LsSolo() && noiseDist < 900.0f && gpGlobals->time >= me->m_lsInvestAimAt)
	{
		me->m_lsInvestAimAt = gpGlobals->time + RANDOM_FLOAT(1.2f, 2.0f);
		if (RANDOM_FLOAT(0.0f, 1.0f) < 0.2f + 0.7f * me->LsSkill())
			me->LsPreAim(m_checkNoisePosition, RANDOM_FLOAT(0.8f, 1.3f));
	}

	// look around
	me->UpdateLookAround();

	if (me->IsUsingKnife())
	{
		if (me->IsHurrying())
			me->Run();
		else
			me->Walk();
	}
	else
	{
		const float closeToNoiseRange = 1500.0f;
		// Loner-Strike: the last stretch, a good or careful player goes quietly; rushers, the bold
		// and newer players run in (or anyone in a hurry)
		int lsStyle = me->LsStyle();
		if (LsFight() && !LsSolo() && noiseDist < 700.0f && !me->IsHurrying() && me->LsSkill() > 0.45f && me->LsAggro() < 0.75f
			&& lsStyle != LS_STYLE_RUSHER && lsStyle != LS_STYLE_KNIFER)
		{
			me->Walk();
		}
		else if (LsFight() && LsSolo())
		{
			// (deathmatch: nobody creeps up on a sound)
			me->Run();
		}
		else if (noiseDist < closeToNoiseRange)
		{
			// if we dont have many friends left, or we are alone, and we are near noise source, sneak quietly
			if (me->GetFriendsRemaining() <= 2 && !me->IsHurrying())
			{
				me->Walk();
			}
			else
			{
				me->Run();
			}
		}
		else
		{
			me->Run();
		}
	}

	// if we can see the noise position and we're close enough to it and looking at it,
	// we don't need to actually move there (it's checked enough)
	const float closeRange = 200.0f;
	if (noiseDist < closeRange)
	{
		if (me->IsLookingAtPosition(&m_checkNoisePosition) && me->IsVisible(&m_checkNoisePosition))
		{
			// can see noise position
			me->PrintIfWatched("Noise location is clear.\n");
			//me->ForgetNoise();
			// (Loner-Strike: a moment there, listening, eyes on where it came from; the
			// careful longer)
			if (LsFight() && !LsSolo() && !me->IsHurrying() && me->GetHostageEscortCount() == 0)
			{
				float secs = RANDOM_FLOAT(0.8f, 1.5f) + 2.0f * (1.0f - me->LsAggro());
				Vector look = m_checkNoisePosition + Vector(0, 0, HalfHumanHeight);
				me->SetLookAt("Loner-Strike: listening", &look, PRIORITY_MEDIUM, secs);
				Vector here = me->pev->origin;
				me->Hide(&here, secs, true);
				return;
			}
			me->Idle();
			return;
		}
	}

	// move towards noise
	if (me->UpdatePathMovement() != CCSBot::PROGRESSING)
	{
		me->Idle();
	}
}

void InvestigateNoiseState::OnExit(CCSBot *me)
{
	// reset to run mode in case we were sneaking about
	me->Run();
}
