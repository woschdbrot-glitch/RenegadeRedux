/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** WebGPU backend: grass (RhiEnhancement::GRASS), the same rules as in the Vulkan backend (../vulkan/vk_grass.cpp),
** without its tiberium crystals and without tracks pressed into the grass.
**
** Where the prelit level shows a grass texture (GRASS_TYPES, by file name), tufts are scattered over the triangles the
** first time they are drawn: one vertex buffer per draw, sorted into cells of a few metres. The painted blend between
** ground layers (vertex alpha) thins them out; steep ground and ground under a floor or road has none. Once the opaque
** world is done, the cells in view are drawn, one instance per tuft; the shader (wg_plant_shaders.h) makes the blades.
** SceneMarks gets a kind of its own for them: shadows and clouds treat a blade like the ground it stands on.
*/

#include "wg_device.h"
#include "wg_plant_shaders.h"

#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace wgrhi {

namespace {

const float GRASS_CELL = 6.0f;			// metres
const float GRASS_COVER_CELL = 4.0f;
const float GRASS_COVER_HEIGHT = 0.9f;	// no grass under anything closer than this above the ground
const size_t GRASS_MAX_TUFTS = 3000000;	// all draws together (32 bytes each, here and on the graphics card)
const uint32_t GRASS_BLADES = 8;		// per tuft
const uint32_t GRASS_BLADE_STRIDE = 16;	// vertex numbers per blade
const uint32_t GRASS_LOD_STRIDE = 128;	// vertex numbers per level of detail
const int GRASS_LODS = 3;
const int GRASS_SEGMENTS[GRASS_LODS] = { 4, 2, 1 };		// (as in the shader)
const float GRASS_DENSITY = 30.0f;		// tufts per square metre
const float GRASS_DISTANCE = 110.0f;	// metres

struct GrassType
{
	const char *name;		// start of the texture's file name
	float height;			// metres
	float density;			// tufts per square metre, relative to GRASS_DENSITY
	float green_low, green_high;	// greenness of the texture where grass starts / is full (below -1: everywhere)
	float tint[3];			// colour the blades are pulled towards (relative to the ground's brightness)
};

const GrassType GRASS_TYPES[] = {
	{ "cc_grass",		0.38f, 1.00f, -2.00f, -1.50f, { 0.82f, 1.24f, 0.30f } },
	{ "l05_grass",		0.38f, 1.00f, -2.00f, -1.50f, { 0.82f, 1.24f, 0.34f } },
	{ "l01-bluegras",	0.20f, 0.45f, -2.00f, -1.50f, { 0.66f, 1.20f, 0.56f } },
	{ "l03_bushes",		0.34f, 1.00f, -2.00f, -1.50f, { 0.82f, 1.22f, 0.30f } },
	{ "grnd1",			0.40f, 1.00f, 0.02f, 0.12f, { 0.80f, 1.25f, 0.34f } },
	{ "l03_mossrock",	0.28f, 1.00f, 0.04f, 0.16f, { 0.84f, 1.20f, 0.38f } },
	{ "l07_dedgrs",		0.22f, 0.70f, 0.07f, 0.20f, { 0.98f, 1.10f, 0.48f } },
};

const GrassType *Grass_Type(const std::string &name)
{
	for (const GrassType &type : GRASS_TYPES) {
		if (name.compare(0, strlen(type.name), type.name) == 0) {
			return &type;
		}
	}
	return nullptr;
}

const size_t TYPES = sizeof(GRASS_TYPES) / sizeof(GRASS_TYPES[0]);

using GrassTuft = Device::GrassTuft;
static_assert(sizeof(GrassTuft) == 32, "GrassTuft is a vertex format");

struct GrassConstants		// struct Grass in wg_plant_shaders.h
{
	D3DMATRIX view, proj;
	float eye[4], limits[4], screen[4], fog_color[4], fog[4], sun[4];
	float types[8][2][4];
};
static_assert(TYPES <= 8, "GrassConstants has room for 8 types");

uint32_t Next_Random(uint32_t &state)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return state;
}

float Unit_Random(uint32_t &state)
{
	return float(Next_Random(state) >> 8) / 16777216.0f;
}

// Share of the tufts kept at a distance (also in grass.vert).
float Grass_Keep(float distance, float full, float limit)
{
	const float keep = distance <= full ? 1.0f : std::pow(full / distance, 1.35f);
	const float t = std::min(std::max((distance - limit * 0.7f) / (limit * 0.3f), 0.0f), 1.0f);
	return keep * (1.0f - t * t * (3.0f - 2.0f * t));
}

int64_t Grid_Cell(float x, float y, float size)
{
	const uint32_t cx = uint32_t(int32_t(std::floor(x / size))), cy = uint32_t(int32_t(std::floor(y / size)));
	return int64_t((uint64_t(cx) << 32) | cy);
}

// Is 'point' below the triangle (within GRASS_COVER_HEIGHT)?
bool Covered(const float *t, const float *point)
{
	const float *a = t, *b = t + 3, *c = t + 6;
	const float d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
	if (std::fabs(d) < 1e-8f) {
		return false;
	}
	const float u = ((b[1] - c[1]) * (point[0] - c[0]) + (c[0] - b[0]) * (point[1] - c[1])) / d;
	const float v = ((c[1] - a[1]) * (point[0] - c[0]) + (a[0] - c[0]) * (point[1] - c[1])) / d;
	if (u < 0.0f || v < 0.0f || u + v > 1.0f) {
		return false;
	}
	const float above = u * a[2] + v * b[2] + (1.0f - u - v) * c[2] - point[2];
	return above > 0.015f && above < GRASS_COVER_HEIGHT;
}

// One of a draw's triangles in world space; vertex_of gets the vertex addresses.
void Draw_Triangle(const uint8_t *vertices, const uint8_t *indices, bool wide, uint32_t stride, uint32_t count, uint32_t min_index,
	const D3DMATRIX &w, uint32_t triangle, float out[9], const uint8_t *vertex_of[3])
{
	for (int k = 0; k < 3; ++k) {
		const size_t i = size_t(triangle) * 3 + size_t(k);
		uint32_t index = wide ? reinterpret_cast<const uint32_t *>(indices)[i] : reinterpret_cast<const uint16_t *>(indices)[i];
		index -= min_index;
		const uint8_t *vertex = vertices + size_t(index < count ? index : 0) * stride;
		const float *p = reinterpret_cast<const float *>(vertex);
		for (int c = 0; c < 3; ++c) {
			out[k * 3 + c] = p[0] * w.m[0][c] + p[1] * w.m[1][c] + p[2] * w.m[2][c] + w.m[3][c];
		}
		vertex_of[k] = vertex;
	}
}

} // namespace

// Which piece of geometry, where.
uint64_t Device::Grass_Draw_Key(uint32_t start_index, uint32_t index_count) const
{
	uint32_t place[4] = { start_index, index_count, 0, 0 };
	memcpy(&place[2], &Transforms[D3DTS_WORLD]._41, 8);
	uint64_t key = Stream->Storage.Id * 0x9E3779B97F4A7C15ull;
	for (uint32_t value : place) {
		key = (key ^ value) * 0x100000001B3ull;
		key ^= key >> 31;
	}
	return key;
}

/*
** Every indexed draw: keeps the static, prelit, textured level geometry of the world camera.
*/
void Device::Grass_Record_Draw(UINT first_vertex, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count)
{
	if (!Rhi_Get_Enhancement(RhiEnhancement::GRASS) || !WorldCameraKnown || OpaqueDone || !World_Redirect() || TraceMode != RhiTraceMode::NORMAL ||
		(FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ || (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0 ||
		RenderStates[D3DRS_ALPHATESTENABLE] != 0 || Textures[0] == nullptr || Textures[0]->GetType() != D3DRTYPE_TEXTURE ||
		(RenderStates[D3DRS_COLORWRITEENABLE] & 0xF) == 0 || memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0) {
		return;
	}
	if (RenderStates[D3DRS_LIGHTING] != 0 || DrawLighting != RhiDrawLighting::BAKED) {
		return;
	}
	const bool blend = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	if (blend ? (RenderStates[D3DRS_SRCBLEND] != D3DBLEND_SRCALPHA || RenderStates[D3DRS_DESTBLEND] != D3DBLEND_INVSRCALPHA) :
		RenderStates[D3DRS_ZWRITEENABLE] == 0) {
		return;
	}
	// Vertex order: position, normal, point size, diffuse, specular, texture coordinates (2 floats each here).
	uint32_t offset = 12;
	if (FVF & D3DFVF_NORMAL) offset += 12;
	if (FVF & D3DFVF_PSIZE) offset += 4;
	GrassDraw draw;
	draw.ColorOffset = (FVF & D3DFVF_DIFFUSE) ? offset : 0;
	if (FVF & D3DFVF_DIFFUSE) offset += 4;
	if (FVF & D3DFVF_SPECULAR) offset += 4;
	const DWORD tci = StageStates[0][D3DTSS_TEXCOORDINDEX];
	const uint32_t uv_count = (FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
	draw.UvOffset = (tci >> 16) == 0 && (tci & 0xFFFF) < uv_count && (FVF >> 16) == 0 ? offset + (tci & 0xFFFF) * 8 : 0;
	Texture *texture = static_cast<Texture *>(Textures[0]);
	const GrassType *type = draw.UvOffset != 0 ? Grass_Type(texture->Name) : nullptr;
	draw.Type = type != nullptr ? int(type - GRASS_TYPES) : -1;
	const D3DMATRIX &w = Transforms[D3DTS_WORLD];
	draw.Shape = (Stream->Storage.Id * 0x9E3779B97F4A7C15ull) ^ (uint64_t(start_index) << 32) ^ index_count;
	draw.Key = Grass_Draw_Key(start_index, index_count);
	draw.Blend = blend;
	draw.Ground = texture;
	draw.Vertices = &Stream->Storage;
	draw.Indices = &Indices->Storage;
	draw.Wide = Indices->Desc.Format == D3DFMT_INDEX32;
	draw.Stride = StreamStride;
	draw.FirstVertex = first_vertex;
	draw.NumVertices = num_vertices;
	draw.MinIndex = min_index;
	draw.StartIndex = start_index;
	draw.IndexCount = index_count;
	draw.World = w;
	GrassDraws.push_back(draw);
	if (draw.Type >= 0) {
		GrassViewport = Viewport;
		GrassFogColor = RenderStates[D3DRS_FOGCOLOR];
		memcpy(&GrassFog[0], &RenderStates[D3DRS_FOGSTART], 4);
		memcpy(&GrassFog[1], &RenderStates[D3DRS_FOGEND], 4);
		memcpy(&GrassFog[2], &RenderStates[D3DRS_FOGDENSITY], 4);
		const DWORD mode = RenderStates[D3DRS_FOGTABLEMODE] != D3DFOG_NONE ? RenderStates[D3DRS_FOGTABLEMODE] : RenderStates[D3DRS_FOGVERTEXMODE];
		GrassFog[3] = RenderStates[D3DRS_FOGENABLE] != 0 ? float(mode + (RenderStates[D3DRS_RANGEFOGENABLE] ? 4 : 0)) : 0.0f;
	}
}

// Level geometry that is not grass: what lies just above grass keeps it from growing (floors, roads, slabs).
void Device::Grass_Add_Cover(const GrassDraw &draw)
{
	const uint8_t *vertices = draw.Vertices->Data.data() + size_t(draw.FirstVertex) * draw.Stride;
	const uint8_t *indices = draw.Indices->Data.data() + size_t(draw.StartIndex) * (draw.Wide ? 4 : 2);
	for (uint32_t t = 0; t < draw.IndexCount / 3; ++t) {
		GrassTriangle triangle;
		const uint8_t *vertex_of[3];
		float *p = triangle.P;
		Draw_Triangle(vertices, indices, draw.Wide, draw.Stride, draw.NumVertices, draw.MinIndex, draw.World, t, p, vertex_of);
		const float area = std::fabs((p[3] - p[0]) * (p[7] - p[1]) - (p[4] - p[1]) * (p[6] - p[0])) * 0.5f;
		const float lo_x = std::min(p[0], std::min(p[3], p[6])), hi_x = std::max(p[0], std::max(p[3], p[6]));
		const float lo_y = std::min(p[1], std::min(p[4], p[7])), hi_y = std::max(p[1], std::max(p[4], p[7]));
		if (!(area > 0.01f) || !(hi_x - lo_x < 400.0f) || !(hi_y - lo_y < 400.0f)) {
			continue;
		}
		const uint32_t id = uint32_t(GrassCover.size());
		GrassCover.push_back(triangle);
		const int x0 = int(std::floor(lo_x / GRASS_COVER_CELL)), x1 = int(std::floor(hi_x / GRASS_COVER_CELL));
		const int y0 = int(std::floor(lo_y / GRASS_COVER_CELL)), y1 = int(std::floor(hi_y / GRASS_COVER_CELL));
		for (int y = y0; y <= y1; ++y) {
			for (int x = x0; x <= x1; ++x) {
				GrassCoverCells[Grid_Cell((float(x) + 0.5f) * GRASS_COVER_CELL, (float(y) + 0.5f) * GRASS_COVER_CELL, GRASS_COVER_CELL)].push_back(id);
			}
		}
		// Grass already planted there goes.
		for (auto &entry : GrassPatches) {
			GrassPatch &patch = entry.second;
			if (patch.Buffer == nullptr || patch.Hi[0] < lo_x || patch.Lo[0] > hi_x || patch.Hi[1] < lo_y || patch.Lo[1] > hi_y) {
				continue;
			}
			for (const GrassCell &cell : patch.Cells) {
				if (cell.Centre[0] + cell.Radius < lo_x || cell.Centre[0] - cell.Radius > hi_x ||
					cell.Centre[1] + cell.Radius < lo_y || cell.Centre[1] - cell.Radius > hi_y) {
					continue;
				}
				for (uint32_t i = cell.First; i < cell.First + cell.Count; ++i) {
					GrassTuft &tuft = patch.Tufts[i];
					if (tuft.color != 0 && Covered(p, tuft.position)) {
						tuft.color = 0;		// the shader drops it
						patch.Touched = true;
					}
				}
			}
		}
	}
}

// Scatters tufts over one grass layer. 'later' are the layers blended over it (same geometry).
void Device::Grass_Plant(GrassPatch &patch, const GrassDraw &draw, const std::vector<const GrassDraw *> &later)
{
	const GrassType &type = GRASS_TYPES[draw.Type];
	const uint8_t *vertices = draw.Vertices->Data.data() + size_t(draw.FirstVertex) * draw.Stride;
	const uint8_t *indices = draw.Indices->Data.data() + size_t(draw.StartIndex) * (draw.Wide ? 4 : 2);
	const double start = emscripten_get_now();
	std::vector<GrassTuft> tufts;
	uint32_t random = uint32_t(draw.Key ^ (draw.Key >> 32)) | 1u;
	const float density = GRASS_DENSITY * type.density;
	for (uint32_t t = 0; t < draw.IndexCount / 3 && GrassTufts + tufts.size() < GRASS_MAX_TUFTS; ++t) {
		float p[9];
		const uint8_t *vertex_of[3];
		Draw_Triangle(vertices, indices, draw.Wide, draw.Stride, draw.NumVertices, draw.MinIndex, draw.World, t, p, vertex_of);
		const float e[3] = { p[3] - p[0], p[4] - p[1], p[5] - p[2] }, f[3] = { p[6] - p[0], p[7] - p[1], p[8] - p[2] };
		float n[3] = { e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0] };
		const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		if (!(length > 1e-6f) || !std::isfinite(length)) {
			continue;
		}
		for (float &c : n) {
			c /= length;
		}
		// The visible side of the ground faces up. Steep faces carry no grass.
		const float slope = std::min(std::max((n[2] - 0.50f) / 0.22f, 0.0f), 1.0f);
		if (slope <= 0.0f) {
			continue;
		}
		float weight_of[3];
		for (int k = 0; k < 3; ++k) {
			// The same corner's alpha in a layer's own vertices.
			auto alpha_of = [&](const GrassDraw &layer) {
				if (layer.ColorOffset == 0) {
					return 1.0f;
				}
				float q[9];
				const uint8_t *corner[3];
				Draw_Triangle(layer.Vertices->Data.data() + size_t(layer.FirstVertex) * layer.Stride,
					layer.Indices->Data.data() + size_t(layer.StartIndex) * (layer.Wide ? 4 : 2), layer.Wide, layer.Stride,
					layer.NumVertices, layer.MinIndex, layer.World, t, q, corner);
				return float(corner[k][layer.ColorOffset + 3]) / 255.0f;
			};
			weight_of[k] = draw.Blend ? alpha_of(draw) : 1.0f;
			for (const GrassDraw *layer : later) {
				weight_of[k] *= 1.0f - alpha_of(*layer);
			}
		}
		if (std::max(weight_of[0], std::max(weight_of[1], weight_of[2])) < 0.2f) {
			continue;
		}
		const float wanted = length * 0.5f * density * slope;
		const uint32_t count = uint32_t(wanted) + (Unit_Random(random) < wanted - std::floor(wanted) ? 1u : 0u);
		for (uint32_t i = 0; i < count && GrassTufts + tufts.size() < GRASS_MAX_TUFTS; ++i) {
			float u = Unit_Random(random), v = Unit_Random(random);
			if (u + v > 1.0f) {
				u = 1.0f - u;
				v = 1.0f - v;
			}
			const float b[3] = { 1.0f - u - v, u, v };
			const float weight = b[0] * weight_of[0] + b[1] * weight_of[1] + b[2] * weight_of[2];
			if (weight < 0.15f) {
				continue;
			}
			GrassTuft tuft = {};
			float color[3] = {};
			for (int k = 0; k < 3; ++k) {
				for (int c = 0; c < 3; ++c) {
					tuft.position[c] += b[k] * p[k * 3 + c];
					color[c] += b[k] * (draw.ColorOffset != 0 ? float(vertex_of[k][draw.ColorOffset + c]) : 255.0f);
				}
				const float *uv = reinterpret_cast<const float *>(vertex_of[k] + draw.UvOffset);
				tuft.uv[0] += b[k] * uv[0];
				tuft.uv[1] += b[k] * uv[1];
			}
			bool covered = false;
			const auto cell = GrassCoverCells.find(Grid_Cell(tuft.position[0], tuft.position[1], GRASS_COVER_CELL));
			if (cell != GrassCoverCells.end()) {
				for (uint32_t id : cell->second) {
					if (Covered(GrassCover[id].P, tuft.position)) {
						covered = true;
						break;
					}
				}
			}
			if (covered) {
				continue;
			}
			for (int c = 0; c < 3; ++c) {
				tuft.normal[c] = int8_t(std::lround(n[c] * 127.0f));
			}
			tuft.normal[3] = int8_t(draw.Type);
			tuft.color = uint32_t(color[0]) | (uint32_t(color[1]) << 8) | (uint32_t(color[2]) << 16) |
				(uint32_t(std::min(weight, 1.0f) * 255.0f) << 24);
			tuft.seed = uint16_t(Next_Random(random) >> 8);
			tufts.push_back(tuft);
		}
	}
	Grass_Store(patch, tufts, random);
	static const bool log = getenv("OPENW3D_GRASS_LOG") != nullptr;
	if (log && !patch.Cells.empty()) {
		const GrassCell &most = *std::max_element(patch.Cells.begin(), patch.Cells.end(), [](const GrassCell &a, const GrassCell &b) { return a.Count < b.Count; });
		Log("grass: %zu tufts on %s, densest (%u) at %.1f %.1f %.1f, %zu in all, %.1f ms\n", patch.Tufts.size(), draw.Ground->Name.c_str(),
			most.Count, most.Centre[0], most.Centre[1], most.Centre[2], GrassTufts, emscripten_get_now() - start);
	}
}

// Into cells, in random order within each (distant cells draw only the first ones).
void Device::Grass_Store(GrassPatch &patch, std::vector<GrassTuft> &tufts, uint32_t random)
{
	if (tufts.empty()) {
		return;
	}
	for (size_t i = tufts.size(); i > 1; --i) {
		std::swap(tufts[i - 1], tufts[Next_Random(random) % i]);
	}
	std::unordered_map<int64_t, std::vector<uint32_t>> cells;
	for (size_t i = 0; i < tufts.size(); ++i) {
		cells[Grid_Cell(tufts[i].position[0], tufts[i].position[1], GRASS_CELL)].push_back(uint32_t(i));
	}
	patch.Buffer = Create_Buffer(tufts.size() * sizeof(GrassTuft), WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst);
	if (patch.Buffer == nullptr) {
		return;
	}
	patch.Tufts.resize(tufts.size());
	uint32_t written = 0;
	for (int c = 0; c < 2; ++c) {
		patch.Lo[c] = 1e30f;
		patch.Hi[c] = -1e30f;
	}
	for (const auto &entry : cells) {
		GrassCell cell;
		cell.First = written;
		cell.Count = uint32_t(entry.second.size());
		float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
		for (uint32_t i = 0; i < cell.Count; ++i) {
			GrassTuft tuft = tufts[entry.second[i]];
			tuft.rank = uint16_t(uint64_t(i) * 65535u / cell.Count);
			patch.Tufts[written++] = tuft;
			for (int c = 0; c < 3; ++c) {
				lo[c] = std::min(lo[c], tuft.position[c]);
				hi[c] = std::max(hi[c], tuft.position[c]);
			}
		}
		float radius = 0.0f;
		for (int c = 0; c < 3; ++c) {
			cell.Centre[c] = (lo[c] + hi[c]) * 0.5f;
			radius += (hi[c] - lo[c]) * (hi[c] - lo[c]) * 0.25f;
		}
		cell.Radius = std::sqrt(radius) + 0.8f;
		for (int c = 0; c < 2; ++c) {
			patch.Lo[c] = std::min(patch.Lo[c], lo[c]);
			patch.Hi[c] = std::max(patch.Hi[c], hi[c]);
		}
		patch.Cells.push_back(cell);
	}
	patch.Touched = true;
	GrassTufts += written;
}

void Device::Forget_Grass(void)
{
	for (auto &entry : GrassPatches) {
		if (entry.second.Buffer != nullptr) {
			Destroy_Buffer(entry.second.Buffer);
		}
	}
	for (auto &entry : GrassGrounds) {
		wgpuBindGroupRelease(entry.second);
	}
	GrassPatches.clear();
	GrassGrounds.clear();
	GrassSeen.clear();
	GrassPlaces.clear();
	GrassCover.clear();
	GrassCoverCells.clear();
	GrassDraws.clear();
	GrassTufts = 0;
}

void Device::Destroy_Plants(void)
{
	Forget_Grass();
	Forget_Trees();
	for (auto &entry : PlantPipelines) wgpuRenderPipelineRelease(entry.second);
	PlantPipelines.clear();
	if (GrassIndices != nullptr) Destroy_Buffer(GrassIndices);
	if (GrassLayout != nullptr) wgpuPipelineLayoutRelease(GrassLayout);
	if (GrassGroundLayout != nullptr) wgpuBindGroupLayoutRelease(GrassGroundLayout);
	if (GrassSampler != nullptr) wgpuSamplerRelease(GrassSampler);
	for (WGPUShaderModule module : PlantModules) if (module != nullptr) wgpuShaderModuleRelease(module);
}

bool Device::Create_Grass_Resources(void)
{
	if (GrassIndices != nullptr) {
		return true;
	}
	WGPUBindGroupLayoutEntry entries[2] = { WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT };
	entries[0].visibility = entries[1].visibility = WGPUShaderStage_Vertex;
	entries[0].texture.sampleType = WGPUTextureSampleType_Float;
	entries[0].texture.viewDimension = WGPUTextureViewDimension_2D;
	entries[1].binding = 1;
	entries[1].sampler.type = WGPUSamplerBindingType_Filtering;
	WGPUBindGroupLayoutDescriptor group = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
	group.entryCount = 2;
	group.entries = entries;
	GrassGroundLayout = wgpuDeviceCreateBindGroupLayout(Dev, &group);
	const WGPUBindGroupLayout layouts[2] = { ConstantsLayout, GrassGroundLayout };
	WGPUPipelineLayoutDescriptor layout = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
	layout.bindGroupLayoutCount = 2;
	layout.bindGroupLayouts = layouts;
	GrassLayout = wgpuDeviceCreatePipelineLayout(Dev, &layout);
	WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
	sampler.addressModeU = sampler.addressModeV = WGPUAddressMode_Repeat;
	sampler.magFilter = sampler.minFilter = WGPUFilterMode_Linear;
	sampler.mipmapFilter = WGPUMipmapFilterMode_Linear;
	sampler.maxAnisotropy = 1;
	GrassSampler = wgpuDeviceCreateSampler(Dev, &sampler);

	// One index list per level of detail: the blades of a tuft, two vertices per joint and the tip.
	std::vector<uint16_t> indices;
	for (int lod = 0; lod < GRASS_LODS; ++lod) {
		GrassFirstIndex[lod] = uint32_t(indices.size());
		const uint32_t segments = uint32_t(GRASS_SEGMENTS[lod]);
		for (uint32_t blade = 0; blade < GRASS_BLADES; ++blade) {
			const uint32_t base = uint32_t(lod) * GRASS_LOD_STRIDE + blade * GRASS_BLADE_STRIDE;
			for (uint32_t s = 0; s + 1 < segments; ++s) {
				for (uint32_t corner : { 0u, 1u, 2u, 2u, 1u, 3u }) {
					indices.push_back(uint16_t(base + s * 2 + corner));
				}
			}
			for (uint32_t corner : { 0u, 1u, 2u }) {
				indices.push_back(uint16_t(base + (segments - 1) * 2 + corner));
			}
		}
		GrassIndexCount[lod] = uint32_t(indices.size()) - GrassFirstIndex[lod];
	}
	if (indices.size() % 2 != 0) {
		indices.push_back(0);		// writes come in steps of 4 bytes
	}
	GrassIndices = Create_Buffer(indices.size() * 2, WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst);
	wgpuQueueWriteBuffer(Queue, GrassIndices, 0, indices.data(), indices.size() * 2);
	return GrassIndices != nullptr && GrassLayout != nullptr;
}

// Pipelines of the blades and of the leaves (wg_trees.cpp).
WGPURenderPipeline Device::Get_Plant_Pipeline(bool leaves)
{
	const bool marks = Marks(SceneColor);
	const uint64_t key = uint64_t(SceneColor.Format) << 8 | uint64_t(SceneColor.Samples) << 2 | uint64_t(marks) << 1 | uint64_t(leaves);
	const auto found = PlantPipelines.find(key);
	if (found != PlantPipelines.end()) {
		return found->second;
	}
	WGPUShaderModule &module = PlantModules[leaves];
	if (module == nullptr) {
		module = Create_Module(Dev, leaves ? TreeShader : GrassShader);
	}
	WGPUVertexAttribute attributes[5];
	auto attribute = [&attributes](uint32_t location, WGPUVertexFormat format, size_t offset) {
		attributes[location] = WGPU_VERTEX_ATTRIBUTE_INIT;
		attributes[location].shaderLocation = location;
		attributes[location].format = format;
		attributes[location].offset = offset;
	};
	WGPUVertexBufferLayout buffer = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
	if (leaves) {
		attribute(0, WGPUVertexFormat_Float32x3, offsetof(TreeVertex, position));
		attribute(1, WGPUVertexFormat_Snorm8x4, offsetof(TreeVertex, normal));
		attribute(2, WGPUVertexFormat_Float32x2, offsetof(TreeVertex, uv));
		attribute(3, WGPUVertexFormat_Unorm8x4, offsetof(TreeVertex, shape));
	} else {
		attribute(0, WGPUVertexFormat_Float32x3, offsetof(GrassTuft, position));
		attribute(1, WGPUVertexFormat_Sint8x4, offsetof(GrassTuft, normal));
		attribute(2, WGPUVertexFormat_Float32x2, offsetof(GrassTuft, uv));
		attribute(3, WGPUVertexFormat_Unorm8x4, offsetof(GrassTuft, color));
		attribute(4, WGPUVertexFormat_Uint16x2, offsetof(GrassTuft, rank));
	}
	buffer.stepMode = leaves ? WGPUVertexStepMode_Vertex : WGPUVertexStepMode_Instance;
	buffer.arrayStride = leaves ? sizeof(TreeVertex) : sizeof(GrassTuft);
	buffer.attributeCount = leaves ? 4 : 5;
	buffer.attributes = attributes;
	WGPUColorTargetState targets[2] = { WGPU_COLOR_TARGET_STATE_INIT, WGPU_COLOR_TARGET_STATE_INIT };
	targets[0].format = SceneColor.Format;
	targets[0].writeMask = WGPUColorWriteMask_All;
	targets[1].format = WGPUTextureFormat_RGBA8Unorm;		// SceneMarks
	targets[1].writeMask = WGPUColorWriteMask_All;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = module;
	fragment.entryPoint = { marks ? "fragment_marked" : "fragment_main", WGPU_STRLEN };
	fragment.targetCount = marks ? 2 : 1;
	fragment.targets = targets;
	WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
	depth.format = WGPUTextureFormat_Depth24PlusStencil8;
	depth.depthWriteEnabled = WGPUOptionalBool_True;
	depth.depthCompare = WGPUCompareFunction_LessEqual;
	depth.stencilFront.compare = WGPUCompareFunction_Always;
	depth.stencilFront.failOp = depth.stencilFront.depthFailOp = depth.stencilFront.passOp = WGPUStencilOperation_Keep;
	depth.stencilBack = depth.stencilFront;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = leaves ? Layout : GrassLayout;
	desc.vertex.module = module;
	desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
	desc.vertex.bufferCount = 1;
	desc.vertex.buffers = &buffer;
	desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	desc.primitive.cullMode = WGPUCullMode_None;
	desc.multisample.count = SceneColor.Samples;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.multisample.alphaToCoverageEnabled = leaves && SceneColor.Samples > 1;
	desc.depthStencil = &depth;
	desc.fragment = &fragment;
	WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	PlantPipelines.emplace(key, pipeline);
	return pipeline;
}

/*
** The opaque part of the world has been drawn: plant what is new, draw the grass in view.
*/
void Device::Draw_Grass(void)
{
	if (GrassDraws.empty() || !Create_Grass_Resources()) {
		GrassDraws.clear();
		return;
	}
	// Layers of the same geometry belong together, in drawing order.
	std::unordered_map<uint64_t, std::vector<size_t>> surfaces;		// with grass among them
	for (const GrassDraw &draw : GrassDraws) {
		if (draw.Type >= 0) {
			surfaces[draw.Key];
		}
	}
	for (size_t i = 0; i < GrassDraws.size(); ++i) {
		const GrassDraw &draw = GrassDraws[i];
		const auto surface = surfaces.find(draw.Key);
		if (surface != surfaces.end()) {
			surface->second.push_back(i);
		} else if (!draw.Blend && GrassSeen.insert(draw.Key).second && ++GrassPlaces[draw.Shape] <= 64) {
			Grass_Add_Cover(draw);		// (something seen at ever new places moves: a lift, a door)
		}
	}
	struct Visible { GrassPatch *Patch; GpuImage *Ground; };
	std::vector<Visible> visible;
	for (const auto &surface : surfaces) {
		for (size_t n = 0; n < surface.second.size(); ++n) {
			const GrassDraw &draw = GrassDraws[surface.second[n]];
			if (draw.Type < 0) {
				continue;
			}
			const uint64_t key = draw.Key * 31u + uint64_t(draw.Type) * 2u + (draw.Blend ? 1u : 0u);
			auto found = GrassPatches.find(key);
			if (found == GrassPatches.end()) {
				std::vector<const GrassDraw *> later;
				for (size_t m = n + 1; m < surface.second.size(); ++m) {
					if (GrassDraws[surface.second[m]].Blend) {
						later.push_back(&GrassDraws[surface.second[m]]);
					}
				}
				found = GrassPatches.emplace(key, GrassPatch()).first;
				Grass_Plant(found->second, draw, later);
			}
			GpuImage *ground = found->second.Buffer != nullptr ? draw.Ground->Prepare_For_Sampling() : nullptr;
			if (ground != nullptr) {
				visible.push_back({ &found->second, ground });
			}
		}
	}
	GrassDraws.clear();
	const D3DVIEWPORT9 &area = GrassViewport;
	if (visible.empty() || area.Width == 0 || area.Height == 0 || area.X + area.Width > SceneColor.Width || area.Y + area.Height > SceneColor.Height) {
		return;
	}
	if (!Fits(0)) {
		Flush();
	}
	WGPURenderPipeline pipeline = Get_Plant_Pipeline(false);
	if (pipeline == nullptr || !Begin_Rendering()) {
		return;
	}
	const D3DMATRIX &v = WorldView, &proj = WorldProjection;
	const float full = GRASS_DISTANCE * 0.16f;
	GrassConstants c = {};
	c.view = v;
	c.proj = proj;
	float *eye = c.eye;
	for (int k = 0; k < 3; ++k) {
		eye[k] = -(v.m[3][0] * v.m[k][0] + v.m[3][1] * v.m[k][1] + v.m[3][2] * v.m[k][2]);
	}
	eye[3] = float(std::fmod(emscripten_get_now() / 1000.0, 3600.0));
	c.limits[0] = GRASS_DISTANCE;
	c.limits[1] = full;
	c.screen[0] = 1.0f / float(area.Width);		// as DrawIndexedPrimitive
	c.screen[1] = -1.0f / float(area.Height);
	c.screen[2] = 2.0f / std::max(proj.m[1][1] * float(area.Height), 1e-3f);
	for (int k = 0; k < 3; ++k) {
		c.fog_color[k] = float((GrassFogColor >> (16 - 8 * k)) & 0xFF) / 255.0f;
	}
	memcpy(c.fog, GrassFog, sizeof(c.fog));
	memcpy(c.sun, WaterSun, sizeof(c.sun));
	for (size_t i = 0; i < TYPES; ++i) {
		const GrassType &type = GRASS_TYPES[i];
		const float shape[4] = { type.height, type.green_low, type.green_high, 0.0f };
		memcpy(c.types[i][0], shape, sizeof(shape));
		memcpy(c.types[i][1], type.tint, sizeof(type.tint));
	}
	uint32_t offset;
	memcpy(Allocate(Constants, CONSTANTS_SIZE, 256, offset), &c, sizeof(c));

	wgpuRenderPassEncoderSetPipeline(Pass, pipeline);
	wgpuRenderPassEncoderSetBindGroup(Pass, 0, ConstantsGroup, 1, &offset);
	wgpuRenderPassEncoderSetIndexBuffer(Pass, GrassIndices, WGPUIndexFormat_Uint16, 0, WGPU_WHOLE_SIZE);
	wgpuRenderPassEncoderSetViewport(Pass, float(area.X), float(area.Y), float(area.Width), float(area.Height), std::clamp(area.MinZ, 0.0f, 1.0f), std::clamp(area.MaxZ, area.MinZ, 1.0f));
	const float side_x = std::sqrt(1.0f + proj.m[0][0] * proj.m[0][0]), side_y = std::sqrt(1.0f + proj.m[1][1] * proj.m[1][1]);
	uint64_t drawn = 0, triangles = 0;
	unsigned calls = 0;
	if (GrassGrounds.size() > 256) {		// most belong to textures that are gone
		for (auto &entry : GrassGrounds) {
			wgpuBindGroupRelease(entry.second);
		}
		GrassGrounds.clear();
	}
	for (const Visible &item : visible) {
		GrassPatch &patch = *item.Patch;
		if (patch.Touched) {
			wgpuQueueWriteBuffer(Queue, patch.Buffer, 0, patch.Tufts.data(), patch.Tufts.size() * sizeof(GrassTuft));
			patch.Touched = false;
		}
		bool bound = false;
		for (const GrassCell &cell : patch.Cells) {
			const float d[3] = { cell.Centre[0] - eye[0], cell.Centre[1] - eye[1], cell.Centre[2] - eye[2] };
			const float distance = std::max(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - cell.Radius, 0.0f);
			if (distance >= GRASS_DISTANCE) {
				continue;
			}
			float p[3];
			for (int k = 0; k < 3; ++k) {
				p[k] = cell.Centre[0] * v.m[0][k] + cell.Centre[1] * v.m[1][k] + cell.Centre[2] * v.m[2][k] + v.m[3][k];
			}
			const float ahead = p[2] * proj.m[2][3];		// W3D's camera looks along -z
			if (ahead < -cell.Radius || std::fabs(p[0] * proj.m[0][0]) > ahead + cell.Radius * side_x ||
				std::fabs(p[1] * proj.m[1][1]) > ahead + cell.Radius * side_y) {
				continue;
			}
			const uint32_t count = std::min(cell.Count, uint32_t(std::ceil(float(cell.Count) * Grass_Keep(distance, full, GRASS_DISTANCE) * 1.15f)));
			if (count == 0) {
				continue;
			}
			if (!bound) {
				bound = true;
				Mark_Used(item.Ground->UsedIn);
				WGPUBindGroup &group = GrassGrounds[item.Ground->Id];
				if (group == nullptr) {
					WGPUBindGroupEntry entries[2] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
					entries[0].textureView = item.Ground->View;
					entries[1].binding = 1;
					entries[1].sampler = GrassSampler;
					WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
					desc.layout = GrassGroundLayout;
					desc.entryCount = 2;
					desc.entries = entries;
					group = wgpuDeviceCreateBindGroup(Dev, &desc);
				}
				wgpuRenderPassEncoderSetBindGroup(Pass, 1, group, 0, nullptr);
				wgpuRenderPassEncoderSetVertexBuffer(Pass, 0, patch.Buffer, 0, WGPU_WHOLE_SIZE);
			}
			const int lod = distance < full ? 0 : distance < full * 2.5f ? 1 : 2;
			wgpuRenderPassEncoderDrawIndexed(Pass, GrassIndexCount[lod], count, GrassFirstIndex[lod], 0, cell.First);
			drawn += count;
			triangles += uint64_t(count) * GrassIndexCount[lod] / 3;
			++calls;
		}
	}
	const DWORD stencil = BoundStencilRef, blend = BoundBlendFactor;
	Forget_Bindings();
	BoundStencilRef = stencil;
	BoundBlendFactor = blend;
	static const bool log = getenv("OPENW3D_GRASS_LOG") != nullptr;
	static unsigned frames = 0;
	if (log && ++frames % 200 == 0) {
		Log("grass: %zu areas, %zu tufts planted, %zu cover triangles; %u tufts, %u triangles, %u calls\n", GrassPatches.size(), GrassTufts, GrassCover.size(), unsigned(drawn), unsigned(triangles), calls);
	}
}

} // namespace wgrhi
