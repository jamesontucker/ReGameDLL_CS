/*
*
*   Loner-Strike: map hints (maps/<map>.lsh)
*
*   Marks a person put on a map for the bots in the app's Nav fixer or Map editor (or that the
*   app turned from a SyPB / YaPB / E-Bot / PODBot waypoint file): "like waypoints", but only
*   hints on top of the nav - the nav still says where bots can walk, and nothing here changes
*   or saves it. No file (or bot_ls_hints 0): everything plays exactly as it did.
*
*   lsh 1
*   camp x y z [yaw=] [team=t|ct]      one more hiding spot, in cover; looks that way once there
*   sniper x y z [yaw=] [team=]        a sniper spot (ideal) for the ones with a scoped rifle
*   hold x y z [r=] [yaw=] [team=]     a spot to stand when defending (modes that hold a place,
*                                      Zombie Plague holdouts), a hiding spot too
*   use x y z [r=] [ent=*12|name]      a button to press when passing by (the nearest one there)
*   jump x y z [r=] [yaw=]             jump here (moving that way), where the nav doesn't say so
*   duck x y z [r=]                    crouch through here, where the nav doesn't say so
*   avoid x y z [r=]                   routes go round it if they can (a path cost)
*   route x y z ; x y z ; ... [r=] [team=]   a way bots like: routes along it cost a bit less
*
*   Unknown kinds and settings are skipped (a newer file still loads).
*/

#include "precompiled.h"

cvar_t cv_bot_ls_hints = { "bot_ls_hints", "1", FCVAR_SERVER, 1.0f, nullptr };

namespace
{
enum
{
	H_CAMP, H_SNIPER, H_HOLD, H_USE, H_JUMP, H_DUCK, H_AVOID, H_ROUTE, H_KINDS
};
const char *const s_kindNames[H_KINDS] = { "camp", "sniper", "hold", "use", "jump", "duck", "avoid", "route" };
const float s_kindRadius[H_KINDS] = { 32.0f, 32.0f, 160.0f, 120.0f, 32.0f, 40.0f, 160.0f, 96.0f };

const int MAX_HINTS = 2000;
const int MAX_ROUTE_POINTS = 64;
const float AVOID_COST = 5.0f;		// (an avoid zone: as if five times as long - round it, unless there's no other way)
const float ROUTE_COST = 0.65f;		// (along a liked route: a third cheaper)

struct Hint
{
	int kind;
	Vector at;					// its point (a route: its first)
	float r;
	float yaw;
	bool hasYaw;
	int team;					// 0 both, TERRORIST, CT
	int firstPoint, points;		// a route's points in s_pts
	char ent[64];
	int entIndex;				// use: the button (0 not looked for yet, -1 none)
};

struct State
{
	char map[64];
	int navLoads = -1;
	bool tried = false;
	std::vector<Hint> hints;
	std::vector<Vector> pts;
	// by nav area id: what touches it for each side (bit 0 a liked route, bit 1 an avoid zone;
	// T in the low two bits, CT in the next two)
	std::vector<unsigned char> costs;
	int costed = 0;
	int spots = 0;
} s_h;

int TeamOf(const char *v)
{
	if (!Q_stricmp(v, "t"))
		return TERRORIST;
	if (!Q_stricmp(v, "ct"))
		return CT;
	return 0;
}

// the next word in a line (cut off in place), null at its end
char *NextWord(char **at)
{
	char *p = *at;
	while (*p == ' ' || *p == '\t' || *p == '\r')
		p++;
	if (!*p)
		return nullptr;
	char *w = p;
	while (*p && *p != ' ' && *p != '\t' && *p != '\r')
		p++;
	if (*p)
		*p++ = '\0';
	*at = p;
	return w;
}

bool ParseLine(char *line, Hint *h)
{
	// (a note runs to the end of the line: cut it off first)
	char *note = Q_strstr(line, " note=");
	if (note)
		*note = '\0';
	char *save = line;
	char *w = NextWord(&save);
	if (!w)
		return false;
	int kind = -1;
	for (int k = 0; k < H_KINDS; k++)
		if (!Q_strcmp(w, s_kindNames[k]))
			kind = k;
	if (kind < 0)
		return false;
	Q_memset(h, 0, sizeof(*h));
	h->kind = kind;
	h->r = s_kindRadius[kind];
	h->firstPoint = (int)s_h.pts.size();
	float cur[3];
	int n = 0;
	bool ok = true;
	auto flush = [&]() {
		if (n == 0)
			return;
		if (n != 3 || (kind != H_ROUTE && h->points >= 1) || h->points >= MAX_ROUTE_POINTS)
			ok = false;
		else
		{
			s_h.pts.push_back(Vector(cur[0], cur[1], cur[2]));
			h->points++;
		}
		n = 0;
	};
	while (ok && (w = NextWord(&save)) != nullptr)
	{
		if (!Q_strcmp(w, ";"))
		{
			flush();
			continue;
		}
		char *eq = Q_strchr(w, '=');
		if (eq)
		{
			*eq = '\0';
			const char *v = eq + 1;
			// (values from a file anyone can make: a radius or a yaw that isn't a plain number
			// - nan, inf, 1e38 - drops the line; AngleDifference's loops never end on inf or
			// a yaw too big for 360 to change it)
			if (!Q_strcmp(w, "r"))
			{
				float r = (float)Q_atof(v);
				if (!std::isfinite(r))
				{
					ok = false;
					break;
				}
				h->r = M_clamp(r, 8.0f, 4096.0f);
			}
			else if (!Q_strcmp(w, "yaw"))
			{
				float yaw = (float)Q_atof(v);
				if (!std::isfinite(yaw) || Q_fabs(yaw) > 100000.0f)
				{
					ok = false;
					break;
				}
				yaw = fmodf(yaw, 360.0f);
				if (yaw > 180.0f)
					yaw -= 360.0f;
				else if (yaw < -180.0f)
					yaw += 360.0f;
				h->yaw = yaw;
				h->hasYaw = true;
			}
			else if (!Q_strcmp(w, "team"))
				h->team = TeamOf(v);
			else if (!Q_strcmp(w, "ent"))
				Q_strlcpy(h->ent, v);
			continue;
		}
		char *end = nullptr;
		float f = strtof(w, &end);
		if (!end || *end || n >= 3 || !(f > -16384.0f && f < 16384.0f))
		{
			ok = false;
			break;
		}
		cur[n++] = f;
	}
	flush();
	if (!ok || h->points < (kind == H_ROUTE ? 2 : 1))
	{
		s_h.pts.resize(h->firstPoint);
		return false;
	}
	h->at = s_h.pts[h->firstPoint];
	return true;
}

float Dist2DToSegment(const Vector &p, const Vector &a, const Vector &b)
{
	Vector2D ab = (b - a).Make2D(), ap = (p - a).Make2D();
	float len2 = ab.x * ab.x + ab.y * ab.y;
	float t = len2 > 0.0f ? M_clamp((ap.x * ab.x + ap.y * ab.y) / len2, 0.0f, 1.0f) : 0.0f;
	Vector2D d = ap - ab * t;
	return d.Length();
}

// the areas avoid zones and routes touch, for each side
void BuildCosts()
{
	s_h.costs.clear();
	s_h.costed = 0;
	unsigned int top = 0;
	for (auto area : TheNavAreaList)
		top = Q_max(top, area->GetID());
	// (ids from a downloaded nav far out of range: no costs rather than a huge table)
	if (top > 16 * TheNavAreaList.size() + 1024)
		return;
	bool any = false;
	for (const Hint &h : s_h.hints)
		any = any || h.kind == H_AVOID || h.kind == H_ROUTE;
	if (!any)
		return;
	s_h.costs.assign(top + 1, 0);
	for (const Hint &h : s_h.hints)
	{
		if (h.kind != H_AVOID && h.kind != H_ROUTE)
			continue;
		for (auto area : TheNavAreaList)
		{
			const Vector *c = area->GetCenter();
			bool in = false;
			if (h.kind == H_AVOID)
				in = (*c - h.at).Make2D().IsLengthLessThan(h.r) && Q_fabs(c->z - h.at.z) < Q_max(h.r, 96.0f);
			else
			{
				for (int i = 0; i + 1 < h.points && !in; i++)
				{
					const Vector &a = s_h.pts[h.firstPoint + i], &b = s_h.pts[h.firstPoint + i + 1];
					in = Dist2DToSegment(*c, a, b) < h.r && c->z > Q_min(a.z, b.z) - 96.0f && c->z < Q_max(a.z, b.z) + 96.0f;
				}
			}
			if (!in)
				continue;
			unsigned char bit = h.kind == H_AVOID ? 2 : 1;
			unsigned char &v = s_h.costs[area->GetID()];
			if (!v)
				s_h.costed++;
			if (h.team != CT)
				v |= bit;
			if (h.team != TERRORIST)
				v |= bit << 2;
		}
	}
}

// camp, sniper and hold hints: hiding spots of their own in the nav area under them (flagged, so
// a nav saved from the game never keeps them)
void AddSpots()
{
	s_h.spots = 0;
	for (const Hint &h : s_h.hints)
	{
		if (h.kind != H_CAMP && h.kind != H_SNIPER && h.kind != H_HOLD)
			continue;
		Vector pos = h.at;
		CNavArea *area = TheNavAreaGrid.GetNavArea(&pos);
		if (!area)
			area = TheNavAreaGrid.GetNearestNavArea(&pos);
		if (!area || (*area->GetCenter() - pos).Make2D().IsLengthGreaterThan(Q_max(area->GetSizeX(), area->GetSizeY()) + 128.0f))
			continue;
		if (area->GetHidingSpotList()->size() >= 250)
			continue;
		unsigned char flags = HidingSpot::IN_COVER | LS_SPOT_HINT;
		if (h.kind == H_SNIPER)
			flags |= HidingSpot::GOOD_SNIPER_SPOT | HidingSpot::IDEAL_SNIPER_SPOT;
		if (h.kind == H_HOLD)
			flags |= LS_SPOT_HOLD;
		if (h.team == TERRORIST)
			flags |= LS_SPOT_T;
		else if (h.team == CT)
			flags |= LS_SPOT_CT;
		// (on the floor: a hint placed in the air or a little under it)
		pos.z = area->GetZ(&pos);
		area->LsAddHidingSpot(new HidingSpot(&pos, flags));
		s_h.spots++;
	}
}

void Load()
{
	s_h.hints.clear();
	s_h.pts.clear();
	s_h.costs.clear();
	s_h.costed = 0;
	s_h.spots = 0;
	if (cv_bot_ls_hints.value <= 0.0f || TheNavAreaList.empty())
		return;
	char rel[128];
	Q_snprintf(rel, sizeof(rel), "maps/%s.lsh", s_h.map);
	int len = 0;
	byte *data = LOAD_FILE_FOR_ME(rel, &len);
	if (!data)
		return;
	int size = Q_max(0, Q_min(len, 1 << 20));
	std::vector<char> text(data, data + size);
	FREE_FILE(data);
	text.push_back('\0');
	int bad = 0;
	bool head = false;
	char *p = text.data();
	while (*p && (int)s_h.hints.size() < MAX_HINTS)
	{
		char *line = p;
		while (*p && *p != '\n')
			p++;
		if (*p)
			*p++ = '\0';
		while (*line == ' ' || *line == '\t' || *line == '\r')
			line++;
		if (!*line || (line[0] == '/' && line[1] == '/'))
			continue;
		if (!head)
		{
			// (the first line says it's a hints file, and its version)
			if (Q_strncmp(line, "lsh ", 4) != 0)
			{
				CONSOLE_ECHO("Loner-Strike: %s isn't a hints file; no hints.\n", rel);
				return;
			}
			head = true;
			continue;
		}
		Hint h;
		if (ParseLine(line, &h))
			s_h.hints.push_back(h);
		else
			bad++;
	}
	if (s_h.hints.empty())
		return;
	AddSpots();
	BuildCosts();
	int n[H_KINDS] = {};
	for (const Hint &h : s_h.hints)
		n[h.kind]++;
	CONSOLE_ECHO("Loner-Strike: %d map hints for %s (%d camp, %d sniper, %d hold, %d use, %d jump, %d duck, %d avoid, %d route; %d spots, %d areas costed%s).\n",
		(int)s_h.hints.size(), s_h.map, n[H_CAMP], n[H_SNIPER], n[H_HOLD], n[H_USE], n[H_JUMP], n[H_DUCK], n[H_AVOID], n[H_ROUTE], s_h.spots,
		s_h.costed, bad ? ", some lines skipped" : "");
}

bool On()
{
	return !s_h.hints.empty() && cv_bot_ls_hints.value > 0.0f;
}

bool SideOk(const Hint &h, int team)
{
	return !h.team || h.team == team;
}

Vector BrushMiddle(CBaseEntity *pEnt)
{
	return (pEnt->pev->absmin + pEnt->pev->absmax) * 0.5f;
}

// the button a use hint means: named (its model "*12" or name), else the nearest one to it
CBaseEntity *ButtonOf(Hint &h)
{
	if (h.entIndex < 0)
		return nullptr;
	if (h.entIndex > 0)
	{
		CBaseEntity *pEnt = CBaseEntity::Instance(INDEXENT(h.entIndex));
		if (pEnt)
			return pEnt;
	}
	static const char *cls[] = { "func_button", "func_rot_button", "button_target", "momentary_rot_button", "func_door", "func_door_rotating" };
	CBaseEntity *pBest = nullptr;
	float bestD = Q_max(h.r, 96.0f) + 64.0f;
	for (const char *c : cls)
	{
		CBaseEntity *pEnt = nullptr;
		while ((pEnt = UTIL_FindEntityByClassname(pEnt, c)) != nullptr)
		{
			bool door = !Q_strncmp(c, "func_door", 9);
			// (a door only when it's pressed itself to open)
			if (door && !(pEnt->pev->spawnflags & SF_DOOR_USE_ONLY))
				continue;
			if (h.ent[0])
			{
				bool named = (!FStringNull(pEnt->pev->model) && !Q_strcmp(STRING(pEnt->pev->model), h.ent))
					|| (!FStringNull(pEnt->pev->targetname) && !Q_strcmp(STRING(pEnt->pev->targetname), h.ent));
				if (!named)
					continue;
				pBest = pEnt;
				bestD = 0.0f;
				break;
			}
			float d = float((BrushMiddle(pEnt) - h.at).Length());
			if (d < bestD)
			{
				bestD = d;
				pBest = pEnt;
			}
		}
		if (pBest && bestD == 0.0f)
			break;
	}
	h.entIndex = pBest ? pBest->entindex() : -1;
	return pBest;
}
} // namespace

void LsHintsRegister()
{
	CVAR_REGISTER(&cv_bot_ls_hints);
}

// Once a nav: read the map's hints (none: nothing changes)
void LsHintsStep()
{
	if (!gpGlobals->mapname || TheNavAreaList.empty())
		return;
	// (bots learning the map: the nav is still being made; its hiding spots are made again too)
	if (TheCSBots() && (TheCSBots()->IsLearningMap() || TheCSBots()->IsAnalysisRequested()))
		return;
	if (s_h.tried && s_h.navLoads == g_lsNavLoads && !Q_strcmp(s_h.map, STRING(gpGlobals->mapname)))
		return;
	s_h.tried = true;
	s_h.navLoads = g_lsNavLoads;
	Q_strlcpy(s_h.map, STRING(gpGlobals->mapname));
	Load();
}

// for PathCost: the hints change routes (avoid zones, liked routes)
bool LsHintsCosts()
{
	return On() && !s_h.costs.empty();
}

float LsHintAreaCost(const CNavArea *area, int team)
{
	unsigned int id = area->GetID();
	if (id >= s_h.costs.size())
		return 1.0f;
	unsigned char v = s_h.costs[id] >> (team == CT ? 2 : 0);
	// (an avoid zone beats a liked route over it)
	return (v & 2) ? AVOID_COST : (v & 1) ? ROUTE_COST : 1.0f;
}

// a hint's hiding spot that isn't for this player's side
bool LsHintSpotWrongSide(CBaseEntity *me, const HidingSpot *spot)
{
	unsigned char f = spot->GetFlags();
	if (!(f & LS_SPOT_HINT) || !(f & (LS_SPOT_T | LS_SPOT_CT)) || !me || !me->IsPlayer())
		return false;
	int team = static_cast<CBasePlayer *>(me)->m_iTeam;
	return ((f & LS_SPOT_T) && team != TERRORIST) || ((f & LS_SPOT_CT) && team != CT);
}

// the way a camp, sniper or hold hint at this spot says to look
bool LsHintSpotYaw(const Vector &spot, float *yaw)
{
	if (!On())
		return false;
	for (const Hint &h : s_h.hints)
	{
		if ((h.kind == H_CAMP || h.kind == H_SNIPER || h.kind == H_HOLD) && h.hasYaw && (h.at - spot).Make2D().IsLengthLessThan(40.0f) && Q_fabs(h.at.z - spot.z) < 72.0f)
		{
			*yaw = h.yaw;
			return true;
		}
	}
	return false;
}

// a use hint's button close by, not pressed lately (null: none)
CBaseEntity *LsHintButtonNear(CCSBot *me, float (*pressedAt)(int))
{
	if (!On())
		return nullptr;
	Vector feet = me->pev->origin;
	for (Hint &h : s_h.hints)
	{
		if (h.kind != H_USE || !SideOk(h, me->m_iTeam))
			continue;
		if ((h.at - feet).Make2D().IsLengthGreaterThan(h.r) || Q_fabs(h.at.z - feet.z) > 96.0f)
			continue;
		CBaseEntity *pButton = ButtonOf(h);
		if (!pButton)
			continue;
		// (pressed in the last little while, by anyone's bot: it's working, not again)
		if (gpGlobals->time - pressedAt(pButton->entindex()) < 12.0f)
			continue;
		// (a button already in or on its way: someone pressed it)
		if ((FClassnameIs(pButton->pev, "func_button") || FClassnameIs(pButton->pev, "func_rot_button"))
			&& static_cast<CBaseToggle *>(pButton)->m_toggle_state != TS_AT_BOTTOM)
			continue;
		return pButton;
	}
	return nullptr;
}

// jump and duck hints where the bot is: only where the nav doesn't already say so
void CCSBot::LsHintMoveTick()
{
	bool wantDuck = false;
	if (On() && LsFight() && IsAlive() && !IsUsingLadder() && !IsAttacking())
	{
		const CNavArea *area = m_lastKnownArea;
		int attr = area ? area->GetAttributes() : 0;
		float now = gpGlobals->time;
		float speed = pev->velocity.Length2D();
		for (const Hint &h : s_h.hints)
		{
			if (h.kind != H_JUMP && h.kind != H_DUCK)
				continue;
			if ((h.at - pev->origin).Make2D().IsLengthGreaterThan(h.r) || Q_fabs(h.at.z - (pev->origin.z - HalfHumanHeight)) > 64.0f)
				continue;
			if (h.kind == H_DUCK)
			{
				if (!(attr & NAV_CROUCH))
					wantDuck = true;
				continue;
			}
			if ((attr & (NAV_JUMP | NAV_NO_JUMP)) || !(pev->flags & FL_ONGROUND) || speed < 90.0f || now < m_lsHintJumpAt || IsJumping())
				continue;
			// (going the hint's way, if it has one)
			if (h.hasYaw)
			{
				float move = UTIL_VecToYaw(pev->velocity);
				float off = Q_fabs(AngleDifference(move, h.yaw));
				if (off > 50.0f)
					continue;
			}
			if (Jump(MUST_JUMP))
			{
				m_lsHintJumpAt = now + 1.0f;
				LsWhy("map hint: jump");
			}
		}
	}
	if (wantDuck)
	{
		if (!m_lsHintDuck)
			LsWhy("map hint: duck");
		m_lsHintDuck = true;
		Crouch();
	}
	else if (m_lsHintDuck)
	{
		m_lsHintDuck = false;
		StandUp();
	}
}

// for the modes that hold a place: a hold hint's spot counts for more
float LsHintHoldBonus(const Vector &pos, int team)
{
	if (!On())
		return 0.0f;
	for (const Hint &h : s_h.hints)
		if (h.kind == H_HOLD && SideOk(h, team) && (h.at - pos).Make2D().IsLengthLessThan(48.0f) && Q_fabs(h.at.z - pos.z) < 72.0f)
			return 1.0f;
	return 0.0f;
}

// Zombie Plague holdouts: the nav areas a hold hint is in or by
bool LsHintHoldArea(const CNavArea *area)
{
	if (!On())
		return false;
	for (const Hint &h : s_h.hints)
		if (h.kind == H_HOLD && !h.team && (h.at - *area->GetCenter()).Make2D().IsLengthLessThan(Q_max(h.r, 64.0f)) && Q_fabs(h.at.z - area->GetCenter()->z) < 96.0f)
			return true;
	return false;
}

int LsHintCount()
{
	return On() ? (int)s_h.hints.size() : 0;
}
