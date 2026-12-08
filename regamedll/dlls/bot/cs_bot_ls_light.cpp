/*
* Loner-Strike: how lit a spot is, read from the map's own lightmaps
*
* A player's light level (pev->light_level) is what the player's game reports with each move; a bot
* has no game, so the engine gives it 0 - every bot "in the dark", wherever it stands. Anything
* that asks how lit someone is (Hide and Seek's hns_bot_stealth: darkness hides a hider who keeps
* still; the brain's "someone still in the dark far off" pause) treated every bot as in pitch black,
* the brightest yard included. Here the bot's light level is worked out the way a game does it: from
* the lightmap of the floor under it (the map's .bsp, read once a map), and set after each move.
*
*   ls_light <x> <y> <z>   the light level there into the cvar ls_light (for plugins: a hiding spot)
*
* Light styles count as normal ("m"), but for the map's own light (style 0) when a mode darkens the whole
* map - Zombie Plague (zp_lighting), Hide and Seek (hns_lights) set it with a letter, a darkest to z
* brightest, which the engine doesn't tell a game DLL: read from their cvars.
*/

#include "precompiled.h"
#include "bot/cs_bot.h"

cvar_t cv_ls_light = { "ls_light", "0", 0, 0.0f, nullptr };	// (ls_light's answer)

namespace
{
#pragma pack(push, 1)
	struct Lump { int ofs, len; };
	struct Header { int version; Lump lumps[15]; };
	struct Plane { float normal[3]; float dist; int type; };
	struct Node { int plane; short children[2]; short mins[3], maxs[3]; unsigned short firstFace, numFaces; };
	struct TexInfo { float vecs[2][4]; int miptex; int flags; };
	struct Face { short plane, side; int firstEdge; short numEdges, texinfo; unsigned char styles[4]; int lightOfs; };
	struct Edge { unsigned short v[2]; };
	struct Model { float mins[3], maxs[3], origin[3]; int headNode[4]; int visLeafs, firstFace, numFaces; };
#pragma pack(pop)
	enum { L_PLANES = 1, L_VERTS = 3, L_NODES = 5, L_TEXINFO = 6, L_FACES = 7, L_LIGHTING = 8, L_EDGES = 12, L_SURFEDGES = 13, L_MODELS = 14 };

	struct Map
	{
		char name[64] = "";
		bool ok = false;
		std::vector<Plane> planes;
		std::vector<Node> nodes;
		std::vector<TexInfo> texinfo;
		std::vector<Face> faces;
		std::vector<unsigned char> light;
		std::vector<int> minS, minT, extS, extT;	// each face's lightmap place and size (texture units)
		int root = 0;
	};
	Map s_map;

	// style 0's strength now (264 is "m", normal), from a mode's lighting cvar
	int Style0()
	{
		static float s_at = -100.0f;
		static int s_val = 264;
		if (gpGlobals->time >= s_at && gpGlobals->time - s_at < 1.0f)
			return s_val;
		s_at = gpGlobals->time;
		s_val = 264;
		static const char *const names[] = { "zp_lighting", "hns_lights" };
		for (const char *n : names)
		{
			const char *v = CVAR_GET_STRING(n);
			if (v && v[0] >= 'a' && v[0] <= 'z' && !v[1])
			{
				s_val = (v[0] - 'a') * 22;
				break;
			}
		}
		return s_val;
	}

	template <typename T> bool Read(const unsigned char *data, int size, const Lump &l, std::vector<T> *out)
	{
		if (l.ofs < 0 || l.len < 0 || l.ofs + l.len > size || l.len % sizeof(T))
			return false;
		out->resize(l.len / sizeof(T));
		if (l.len)
			Q_memcpy(out->data(), data + l.ofs, l.len);
		return true;
	}

	void Load()
	{
		const char *map = STRING(gpGlobals->mapname);
		if (!Q_strcmp(s_map.name, map))
			return;
		s_map = Map();
		Q_strlcpy(s_map.name, map);
		char path[128];
		Q_snprintf(path, sizeof(path), "maps/%s.bsp", map);
		int size = 0;
		unsigned char *data = LOAD_FILE_FOR_ME(path, &size);
		if (!data)
			return;
		const Header *h = reinterpret_cast<const Header *>(data);
		std::vector<float> verts;
		std::vector<Edge> edges;
		std::vector<int> surfEdges;
		std::vector<Model> models;
		bool ok = size > (int)sizeof(Header) && h->version == 30
			&& Read(data, size, h->lumps[L_PLANES], &s_map.planes) && Read(data, size, h->lumps[L_NODES], &s_map.nodes)
			&& Read(data, size, h->lumps[L_TEXINFO], &s_map.texinfo) && Read(data, size, h->lumps[L_FACES], &s_map.faces)
			&& Read(data, size, h->lumps[L_LIGHTING], &s_map.light) && Read(data, size, h->lumps[L_VERTS], &verts)
			&& Read(data, size, h->lumps[L_EDGES], &edges) && Read(data, size, h->lumps[L_SURFEDGES], &surfEdges)
			&& Read(data, size, h->lumps[L_MODELS], &models) && !models.empty() && !s_map.nodes.empty();
		FREE_FILE(data);
		if (!ok)
			return;
		s_map.root = models[0].headNode[0];
		// each face's lightmap extents, as the engine works them out
		size_t n = s_map.faces.size();
		s_map.minS.resize(n); s_map.minT.resize(n); s_map.extS.resize(n); s_map.extT.resize(n);
		for (size_t f = 0; f < n; f++)
		{
			const Face &face = s_map.faces[f];
			if (face.texinfo < 0 || face.texinfo >= (int)s_map.texinfo.size())
				return;
			const TexInfo &tex = s_map.texinfo[face.texinfo];
			float mins[2] = { 999999.0f, 999999.0f }, maxs[2] = { -999999.0f, -999999.0f };
			for (int e = 0; e < face.numEdges; e++)
			{
				int idx = face.firstEdge + e;
				if (idx < 0 || idx >= (int)surfEdges.size())
					return;
				int se = surfEdges[idx];
				int ei = se >= 0 ? se : -se;
				if (ei >= (int)edges.size())
					return;
				int v = se >= 0 ? edges[ei].v[0] : edges[ei].v[1];
				if (v * 3 + 2 >= (int)verts.size())
					return;
				const float *p = &verts[v * 3];
				for (int j = 0; j < 2; j++)
				{
					float val = p[0] * tex.vecs[j][0] + p[1] * tex.vecs[j][1] + p[2] * tex.vecs[j][2] + tex.vecs[j][3];
					mins[j] = Q_min(mins[j], val);
					maxs[j] = Q_max(maxs[j], val);
				}
			}
			int bmin[2], bmax[2];
			for (int j = 0; j < 2; j++)
			{
				bmin[j] = (int)floorf(mins[j] / 16.0f);
				bmax[j] = (int)ceilf(maxs[j] / 16.0f);
			}
			s_map.minS[f] = bmin[0] * 16; s_map.minT[f] = bmin[1] * 16;
			s_map.extS[f] = (bmax[0] - bmin[0]) * 16; s_map.extT[f] = (bmax[1] - bmin[1]) * 16;
		}
		s_map.ok = true;
	}

	// the light where a line down from start first meets a lit surface (-1: none on this side)
	int LightDown(int nodeNum, const Vector &start, const Vector &end, int depth)
	{
		if (nodeNum < 0 || nodeNum >= (int)s_map.nodes.size() || depth > 128)
			return -1;
		const Node &node = s_map.nodes[nodeNum];
		if (node.plane < 0 || node.plane >= (int)s_map.planes.size())
			return -1;
		const Plane &pl = s_map.planes[node.plane];
		float front = start.x * pl.normal[0] + start.y * pl.normal[1] + start.z * pl.normal[2] - pl.dist;
		float back = end.x * pl.normal[0] + end.y * pl.normal[1] + end.z * pl.normal[2] - pl.dist;
		int side = front < 0.0f;
		if ((back < 0.0f) == (side != 0))
			return node.children[side] < 0 ? -1 : LightDown(node.children[side], start, end, depth + 1);
		float frac = front / (front - back);
		Vector mid = start + (end - start) * frac;
		int r = node.children[side] < 0 ? -1 : LightDown(node.children[side], start, mid, depth + 1);
		if (r >= 0)
			return r;
		for (int i = 0; i < node.numFaces; i++)
		{
			int fi = node.firstFace + i;
			if (fi >= (int)s_map.faces.size())
				break;
			const Face &face = s_map.faces[fi];
			const TexInfo &tex = s_map.texinfo[face.texinfo];
			if (tex.flags & 1)	// (sky, water: no lightmap)
				continue;
			int s = (int)(mid.x * tex.vecs[0][0] + mid.y * tex.vecs[0][1] + mid.z * tex.vecs[0][2] + tex.vecs[0][3]);
			int t = (int)(mid.x * tex.vecs[1][0] + mid.y * tex.vecs[1][1] + mid.z * tex.vecs[1][2] + tex.vecs[1][3]);
			if (s < s_map.minS[fi] || t < s_map.minT[fi])
				continue;
			int ds = s - s_map.minS[fi], dt = t - s_map.minT[fi];
			if (ds > s_map.extS[fi] || dt > s_map.extT[fi])
				continue;
			if (face.lightOfs < 0)
				return 0;
			ds >>= 4;
			dt >>= 4;
			int smax = (s_map.extS[fi] >> 4) + 1, tmax = (s_map.extT[fi] >> 4) + 1;
			size_t at = size_t(face.lightOfs) + size_t(dt * smax + ds) * 3;
			int sum = 0, style0 = Style0();
			for (int m = 0; m < 4 && face.styles[m] != 255; m++)
			{
				if (at + 2 >= s_map.light.size())
					break;
				// (the others at normal strength: "m", 264/256)
				sum += (s_map.light[at] + s_map.light[at + 1] + s_map.light[at + 2]) * (face.styles[m] == 0 ? style0 : 264) / 3;
				at += size_t(smax * tmax) * 3;
			}
			return Q_min(255, sum >> 8);
		}
		return node.children[!side] < 0 ? -1 : LightDown(node.children[!side], mid, end, depth + 1);
	}
}

// How lit a spot is, 0-255 (the floor's lightmap under it); -1 when the map can't be read
static int LsLightRaw(const Vector &at)
{
	Load();
	if (!s_map.ok)
		return -1;
	int r = LightDown(s_map.root, at, at - Vector(0, 0, 2048.0f), 0);
	return r < 0 ? 0 : r;
}

// (the engine's own reading, a point entity's illumination, is 0 on a dedicated server: what this was
// before - the darkest hiding spot pick, LsOffAngle, chose among equals there)
int LsLightAt(const Vector &pos)
{
	int r = LsLightRaw(pos);
	return r < 0 ? 128 : r;
}

// After a bot's move: its light level, as a game would report it (a few times a second; the engine
// sets 0 with every move, so the last worked-out value is put back each time)
void LsBotLight(CBasePlayer *bot, float *nextAt, int *level)
{
	if (gpGlobals->time >= *nextAt)
	{
		*nextAt = gpGlobals->time + 0.2f;
		*level = LsLightRaw(bot->pev->origin);
	}
	if (*level >= 0)
		bot->pev->light_level = *level;
}

void LsLightCommand()
{
	if (CMD_ARGC() < 4)
	{
		CONSOLE_ECHO("ls_light <x> <y> <z>: the light level there (0-255) into the cvar ls_light\n");
		return;
	}
	Vector at(Q_atof(CMD_ARGV(1)), Q_atof(CMD_ARGV(2)), Q_atof(CMD_ARGV(3)));
	char v[16];
	Q_snprintf(v, sizeof(v), "%d", LsLightRaw(at));
	CVAR_SET_STRING("ls_light", v);
}

void LsLightRegister()
{
	CVAR_REGISTER(&cv_ls_light);
}
