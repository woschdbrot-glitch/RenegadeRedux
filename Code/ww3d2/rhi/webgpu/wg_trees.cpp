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
** WebGPU backend: trees and bushes (with RhiEnhancement::GRASS), the same rules as in the Vulkan backend
** (../vulkan/vk_trees.cpp).
**
** The game's trees are a trunk and a few large, flat, alpha-tested cards with a picture of a branch, found here by the
** picture's name (TREE_TYPES). Tree_Build makes a fuller crown from the cards once: the cards bent out of their planes,
** and turned, tilted, smaller copies of them around the same trunk, inside the old outline. Draw_Leaves draws that
** instead of the cards, and hands it in as a shadow caster. The whole tree leans with the gusts: a matrix that leaves,
** trunk (TreeSway) and shadows share. Branches and leaves move a little more in the shader (wg_plant_shaders.h).
*/

#include "wg_device.h"

#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace wgrhi {

namespace {

struct TreeType
{
	const char *Name;		// start of the picture's file name
	int Copies;				// added sets of cards
	float Turn;				// degrees around the trunk from one set to the next (Tilt 0: a picture in two halves, turned alike)
	float Tilt;				// degrees, up or down at random
	float Droop;			// degrees, the added sets hang down
	float Size;				// of the first added set, towards Small for the last
	float Small;
	int Twigs;				// small copies of each card along it
	float Bend;				// out of the plane, share of the card's length
	float Inner;			// brightness in the middle of the crown
	float Through;			// light through the leaves
	float Sway;				// lean in a gust (metres per metre of height)
	float Branch;			// movement of the branch tips (share of their length)
	float Flutter;			// of the leaves (m)
	float Shade;			// how much of the sun a ray traced shadow takes away
	float Middle;			// height of the crown's middle, which the light falls off around (half heights above its foot)
	int Conifer;			// boughs in tiers, with needles (tree.frag): 1 with snow on them, 2 green
};

const TreeType TREE_TYPES[] = {
	// name          sets  turn   tilt   droop  size   small  twigs bend   inner  light  sway    branch  flutter shade middle conifer
	{ "leaf_grn.",   3,    37.0f, 16.0f, 0.0f,  0.95f, 0.70f, 3,    0.10f, 0.45f, 1.0f,  0.016f, 0.018f, 0.025f, 1.0f, 0.8f, 0 },
	{ "leaf_yello.", 3,    37.0f, 16.0f, 0.0f,  0.95f, 0.70f, 3,    0.10f, 0.45f, 1.0f,  0.016f, 0.018f, 0.025f, 1.0f, 0.8f, 0 },
	{ "leaf_ded.",   1,    37.0f, 12.0f, 0.0f,  0.90f, 0.90f, 1,    0.08f, 0.60f, 0.6f,  0.014f, 0.014f, 0.015f, 1.0f, 0.8f, 0 },
	{ "pine_green.",  1,    45.0f, 3.0f,  4.0f,  0.62f, 0.62f, 0,    0.03f, 0.35f, 0.5f,  0.012f, 0.012f, 0.010f, 0.6f, 0.2f, 2 },
	{ "pine_snow.",   1,    45.0f, 3.0f,  4.0f,  0.62f, 0.62f, 0,    0.03f, 0.35f, 0.3f,  0.012f, 0.012f, 0.010f, 0.6f, 0.2f, 1 },
	{ "08palm.",     2,    22.0f, 9.0f,  10.0f, 0.95f, 0.82f, 0,    0.05f, 1.00f, 1.0f,  0.022f, 0.045f, 0.020f, 0.45f, -0.4f, 0 },
	{ "l05_pine1.",  1,    40.0f, 8.0f,  20.0f, 0.90f, 0.80f, 2,    0.05f, 0.50f, 0.4f,  0.020f, 0.015f, 0.008f, 1.0f, 0.8f, 0 },
	{ "leaf_bush.",  2,    25.0f, 10.0f, 0.0f,  0.60f, 0.50f, 0,    0.08f, 0.50f, 1.0f,  0.030f, 0.015f, 0.015f, 1.0f, 0.8f, 0 },
	{ "fern.",       1,    25.0f, 8.0f,  0.0f,  0.65f, 0.65f, 0,    0.06f, 0.55f, 1.0f,  0.050f, 0.040f, 0.010f, 1.0f, 0.8f, 0 },
	{ "bush1.",      1,    36.0f, 4.0f,  0.0f,  0.70f, 0.70f, 0,    0.05f, 0.65f, 0.6f,  0.050f, 0.015f, 0.008f, 1.0f, 0.8f, 0 },
	{ "bush3.",      1,    36.0f, 4.0f,  0.0f,  0.70f, 0.70f, 0,    0.05f, 0.65f, 0.9f,  0.050f, 0.015f, 0.008f, 1.0f, 0.8f, 0 },
	{ "bush4",       0,    36.0f, 0.0f,  0.0f,  0.96f, 0.96f, 0,    0.00f, 0.60f, 0.3f,  0.050f, 0.000f, 0.008f, 1.0f, 0.8f, 0 },
};
// Trunks, and the bare twigs inside the large bush: they only sway, and only with leaves at the same place.
const char *const TREE_TRUNKS[] = { "bark_", "08palmbrk", "bush_dead." };

const float TREE_EDGE = 1.3f;				// metres: cards are cut into triangles about this size
const float TREE_TWIG = 0.40f;				// size of a twig, of its card
const float PI = 3.14159265f;

using TreeVertex = Device::TreeVertex;
static_assert(sizeof(TreeVertex) == 28, "TreeVertex is a vertex format");

struct TreeConstants		// struct Tree in wg_plant_shaders.h
{
	D3DMATRIX view, proj, world;
	float eye[4], motion[4], screen[4], fog_color[4], fog[4], sun[4], sun_color[4], ambient[4];
	float light_position[3][4], light_color[3][4], light_attenuation[3][4];
	float tint[4];
	float cover[2][4];
};

struct V3
{
	float x, y, z;
	V3 operator+(const V3 &b) const { return { x + b.x, y + b.y, z + b.z }; }
	V3 operator-(const V3 &b) const { return { x - b.x, y - b.y, z - b.z }; }
	V3 operator*(float s) const { return { x * s, y * s, z * s }; }
};
float Dot(const V3 &a, const V3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(const V3 &a, const V3 &b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
float Length(const V3 &a) { return std::sqrt(Dot(a, a)); }
V3 Unit(const V3 &a) { const float l = Length(a); return l > 1e-6f ? a * (1.0f / l) : V3{ 0.0f, 0.0f, 1.0f }; }

float Random(uint32_t &state)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return float(state >> 8) / 16777216.0f;
}

float Smooth(float a, float b, float x)
{
	const float t = std::min(std::max((x - a) / (b - a), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// 'v' turned by 'angle' around the unit axis 'axis'.
V3 Turned(const V3 &v, const V3 &axis, float angle)
{
	const float c = std::cos(angle), s = std::sin(angle);
	return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1.0f - c));
}

// The grass's gusts (tree.vert), 0..1.
float Gust(float x, float y, float t)
{
	const float along = x * 0.83f + y * 0.56f, across = -x * 0.56f + y * 0.83f;
	const float g = std::sin(along * 0.35f - t * 1.5f + std::sin(across * 0.21f + t * 0.3f) * 1.4f) * 0.5f + 0.5f;
	return g * (0.6f + 0.4f * std::sin(along * 0.11f - t * 0.6f));
}

uint64_t Mix(uint64_t h, uint64_t v)
{
	return h ^ (v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2));
}

// p' = p + lean * (p.z - foot), after the world matrix (D3D layout).
D3DMATRIX Leaning(const D3DMATRIX &world, const float lean[2], float foot)
{
	D3DMATRIX r = world;
	for (int i = 0; i < 4; ++i) {
		const float z = world.m[i][2] - (i == 3 ? foot : 0.0f);
		r.m[i][0] += lean[0] * z;
		r.m[i][1] += lean[1] * z;
	}
	return r;
}

} // namespace

/*
** What a texture is, by its file name: 1 + the index in TREE_TYPES for leaves, -1 for a trunk, 0 for anything else.
*/
int Device::Tree_Kind(const std::string &name)
{
	for (const TreeType &type : TREE_TYPES) {
		if (name.compare(0, strlen(type.Name), type.Name) == 0) {
			return int(&type - TREE_TYPES) + 1;
		}
	}
	for (const char *trunk : TREE_TRUNKS) {
		if (name.compare(0, strlen(trunk), trunk) == 0) {
			return -1;
		}
	}
	return 0;
}

void Device::Forget_Trees(void)
{
	for (auto &entry : TreeMeshes) {
		if (entry.second.Buffer != nullptr) {
			Destroy_Buffer(entry.second.Buffer);
		}
	}
	TreeMeshes.clear();
	TreeSites.clear();
}

// The wind's lean of the tree standing at 'site': metres sideways per metre above its foot.
void Device::Tree_Lean(const TreeSite &site, float lean[2])
{
	if (TreeTimeFrame != Submission) {
		TreeTime = float(std::fmod(emscripten_get_now() / 1000.0, 3600.0));		// one time for all parts of a tree
		TreeTimeFrame = Submission;
	}
	const float phase = site.X * 0.37f + site.Y * 0.61f;
	const float along = site.Sway * (Gust(site.X, site.Y, TreeTime) - 0.15f), across = site.Sway * 0.22f * std::sin(TreeTime * 1.15f + phase);
	lean[0] = along * 0.83f - across * 0.56f;
	lean[1] = along * 0.56f + across * 0.83f;
}

/*
** The tree a draw belongs to: trunk and crown have the same world position. (Bushes that are part of the level have
** none; they are known by the middle of their box.)
*/
Device::TreeSite &Device::Tree_Find_Site(const D3DMATRIX &world, const float lo[3], const float hi[3])
{
	float place[3] = { world._41, world._42, world._43 };
	if (place[0] == 0.0f && place[1] == 0.0f && place[2] == 0.0f) {
		place[0] = std::floor((lo[0] + hi[0]) * 0.5f + 0.5f);
		place[1] = std::floor((lo[1] + hi[1]) * 0.5f + 0.5f);
	}
	uint32_t bits[3];
	memcpy(bits, place, sizeof(bits));
	TreeSite &site = TreeSites[Mix(Mix(bits[0], bits[1]), bits[2])];
	site.X = place[0];
	site.Y = place[1];
	float lowest = world._43;
	for (int k = 0; k < 3; ++k) {
		lowest += std::min(world.m[k][2] * lo[k], world.m[k][2] * hi[k]);
	}
	site.Foot = std::min(site.Foot, lowest);
	return site;
}

/*
** Smaller mips average the leaves' alpha away, and trees get thin in the distance. Per mip the factor for its alpha
** that lets the same share of it pass the alpha test as of the full picture.
*/
void Device::Tree_Coverage(Texture &texture, uint32_t ref, float cover[8])
{
	for (int level = 0; level < 8; ++level) {
		cover[level] = 1.0f;
	}
	double wanted = 0.0;
	ref = std::max(ref, 1u);
	for (UINT level = 0; level < 8; ++level) {
		CpuImage image;
		if (!texture.Get_Level_Image(level, image) || image.Bits == nullptr) {
			return;
		}
		uint32_t counts[256] = {}, total = 0;
		if (image.Format == D3DFMT_A8R8G8B8) {
			for (UINT y = 0; y < image.Height; ++y) {
				const uint8_t *row = image.Bits + size_t(y) * image.Pitch;
				for (UINT x = 0; x < image.Width; ++x) {
					++counts[row[x * 4 + 3]];
				}
			}
			total = image.Width * image.Height;
		} else if (image.Format == D3DFMT_DXT5 || image.Format == D3DFMT_DXT3 || image.Format == D3DFMT_A4R4G4B4) {
			if (image.Format == D3DFMT_A4R4G4B4) {
				for (UINT y = 0; y < image.Height; ++y) {
					const uint8_t *row = image.Bits + size_t(y) * image.Pitch;
					for (UINT x = 0; x < image.Width; ++x) {
						++counts[(row[x * 2 + 1] >> 4) * 17];
					}
				}
				total = image.Width * image.Height;
			} else {
				for (UINT y = 0; y < (image.Height + 3) / 4; ++y) {
					const uint8_t *block = image.Bits + size_t(y) * image.Pitch;
					for (UINT x = 0; x < (image.Width + 3) / 4; ++x, block += 16) {
						uint64_t bits;
						memcpy(&bits, block, 8);
						if (image.Format == D3DFMT_DXT3) {
							for (int i = 0; i < 16; ++i) {
								++counts[((bits >> (i * 4)) & 15) * 17];
							}
						} else {
							const uint32_t a = block[0], b = block[1];
							uint32_t values[8] = { a, b, 0, 0, 0, 0, 0, 255 };
							for (uint32_t i = 1; i < (a > b ? 7u : 5u); ++i) {
								values[i + 1] = a > b ? ((7 - i) * a + i * b) / 7 : ((5 - i) * a + i * b) / 5;
							}
							bits >>= 16;
							for (int i = 0; i < 16; ++i) {
								++counts[values[(bits >> (i * 3)) & 7]];
							}
						}
						total += 16;
					}
				}
			}
		} else {
			return;
		}
		if (total == 0) {
			return;
		}
		uint32_t passing = 0, threshold = 255;
		if (level == 0) {
			for (uint32_t a = ref; a < 256; ++a) {
				passing += counts[a];
			}
			wanted = double(passing) / total;
			continue;
		}
		for (; threshold > ref / 5 + 1; --threshold) {
			passing += counts[threshold];
			if (double(passing) / total >= wanted) {
				break;
			}
		}
		cover[level] = std::max(float(ref) / float(threshold), 1.0f);
		for (int next = int(level) + 1; next < 8; ++next) {
			cover[next] = cover[level];
		}
	}
}

/*
** The fuller crown.
*/
void Device::Tree_Build(TreeMesh &mesh, const uint8_t *vertices, uint32_t stride, uint32_t uv_offset, uint32_t count,
	const uint8_t *indices, bool wide, uint32_t index_count, uint32_t min_index, int kind)
{
	const TreeType &type = TREE_TYPES[kind - 1];
	mesh.Built = true;
	auto position = [&](uint32_t v) { V3 p; memcpy(&p, vertices + size_t(v) * stride, 12); return p; };
	auto index = [&](uint32_t i) {
		const uint32_t value = wide ? reinterpret_cast<const uint32_t *>(indices)[i] : reinterpret_cast<const uint16_t *>(indices)[i];
		return value >= min_index && value - min_index < count ? value - min_index : 0u;
	};
	V3 lo = { 1e30f, 1e30f, 1e30f }, hi = { -1e30f, -1e30f, -1e30f };
	for (uint32_t i = 0; i < index_count; ++i) {
		const V3 p = position(index(i));
		lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) };
		hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
	}
	if (!(hi.x - lo.x < 60.0f && hi.y - lo.y < 60.0f && hi.z - lo.z < 60.0f)) {
		return;		// not one tree
	}
	// Cards: triangles that share vertices.
	std::vector<uint32_t> parent(count);
	for (uint32_t i = 0; i < count; ++i) {
		parent[i] = i;
	}
	auto root_of = [&](uint32_t v) {
		while (parent[v] != v) {
			v = parent[v] = parent[parent[v]];
		}
		return v;
	};
	for (uint32_t i = 0; i + 2 < index_count; i += 3) {
		const uint32_t a = root_of(index(i));
		parent[root_of(index(i + 1))] = a;
		parent[root_of(index(i + 2))] = a;
	}
	struct Card { std::vector<uint32_t> Triangles; V3 Root = {}; V3 Normal = {}; V3 Away = {}; float Long = 0.0f; };
	std::vector<Card> cards;
	std::unordered_map<uint32_t, size_t> card_of;
	for (uint32_t i = 0; i + 2 < index_count; i += 3) {
		const uint32_t root = root_of(index(i));
		auto found = card_of.find(root);
		if (found == card_of.end()) {
			found = card_of.emplace(root, cards.size()).first;
			cards.emplace_back();
		}
		cards[found->second].Triangles.push_back(i);
	}
	if (cards.empty()) {
		return;
	}
	// The trunk: where the cards come closest to each other. Twice, from the middle of the box.
	V3 axis = (lo + hi) * 0.5f;
	for (int pass = 0; pass < 2; ++pass) {
		V3 sum = { 0.0f, 0.0f, 0.0f };
		for (Card &card : cards) {
			float nearest = 1e30f;
			for (uint32_t t : card.Triangles) {
				for (uint32_t k = 0; k < 3; ++k) {
					const V3 p = position(index(t + k));
					const float d = (p.x - axis.x) * (p.x - axis.x) + (p.y - axis.y) * (p.y - axis.y);
					if (d < nearest - 1e-4f || (d < nearest + 1e-4f && p.z < card.Root.z)) {
						nearest = d;
						card.Root = p;
					}
				}
			}
			sum = sum + card.Root;
		}
		axis.x = sum.x / float(cards.size());
		axis.y = sum.y / float(cards.size());
	}
	float longest_card = 0.0f;
	for (Card &card : cards) {
		for (uint32_t t : card.Triangles) {
			const V3 a = position(index(t)), b = position(index(t + 1)), c = position(index(t + 2));
			const V3 n = Cross(b - a, c - a);
			card.Normal = card.Normal + (Dot(n, card.Normal) < 0.0f ? n * -1.0f : n);
			for (const V3 &p : { a, b, c }) {
				card.Long = std::max(card.Long, Length(p - card.Root));
				card.Away = card.Away + (p - card.Root);
			}
		}
		card.Normal = Unit(card.Normal);
		card.Long = std::max(card.Long, 0.05f);
		card.Away.z = 0.0f;
		longest_card = std::max(longest_card, card.Long);
	}
	const V3 half = { std::max((hi.x - lo.x) * 0.5f, 0.1f), std::max((hi.y - lo.y) * 0.5f, 0.1f), std::max((hi.z - lo.z) * 0.5f, 0.1f) };
	const V3 middle = { (lo.x + hi.x) * 0.5f, (lo.y + hi.y) * 0.5f, lo.z + half.z * type.Middle };
	const V3 up = { 0.0f, 0.0f, 1.0f }, trunk = { axis.x, axis.y, 0.0f };
	const bool halves = type.Tilt == 0.0f;

	// The old outline: how far out the cards reach at each height. Twigs stay inside.
	float outline[16] = {};
	auto outline_at = [&](float z) { return std::min(std::max((z - lo.z) / (hi.z - lo.z + 1e-3f) * 15.0f, 0.0f), 14.999f); };
	for (uint32_t i = 0; i + 2 < index_count; i += 3) {
		const V3 a = position(index(i)), b = position(index(i + 1)), c = position(index(i + 2));
		for (int u = 0; u <= 12; ++u) {
			for (int w = 0; w + u <= 12; ++w) {
				const V3 p = a * (float(12 - u - w) / 12.0f) + b * (float(u) / 12.0f) + c * (float(w) / 12.0f) - trunk;
				float &most = outline[int(outline_at(p.z) + 0.5f)];
				most = std::max(most, std::sqrt(p.x * p.x + p.y * p.y));
			}
		}
	}
	auto outside = [&](const V3 &p) {
		const float at = outline_at(p.z), x = p.x - trunk.x, y = p.y - trunk.y;
		const float most = outline[int(at)] + (outline[int(at) + 1] - outline[int(at)]) * (at - float(int(at)));
		return p.z > hi.z || p.z < lo.z - 0.02f * half.z || std::sqrt(x * x + y * y) > most * 0.97f;
	};

	// Bushes: what grows from the ground to above a soldier's head gets its added cards up there. Looking through
	// the lower part must stay as easy as it was.
	const float lift = half.z * 2.0f > 3.0f && lo.z > -1.0f && lo.z < 1.0f ? 1.9f - lo.z : 0.0f;

	std::vector<TreeVertex> out;
	std::vector<uint32_t> out_indices;
	for (int copy = 0; copy <= type.Copies + type.Twigs; ++copy) {
		const bool twig = copy > type.Copies;
		for (size_t n = 0; n < cards.size(); ++n) {
			const Card &card = cards[n];
			uint32_t random = uint32_t(n) * 7919u + uint32_t(copy) * 104729u + 12345u;
			Random(random);
			Random(random);
			// Tilting: around the level line across the card's direction, at its root.
			const V3 across = Length(card.Away) > 0.05f * card.Long ? Unit(Cross(up, Unit(card.Away))) : V3{ 1.0f, 0.0f, 0.0f };
			const float phase = halves ? 0.0f : Random(random);
			float turn = 0.0f, tilt = 0.0f, size = 1.0f, slide = 0.0f;
			V3 seat = { 0.0f, 0.0f, 0.0f };		// a twig's place on its card, from the card's root
			if (twig) {
				bool fits = false;
				for (int attempt = 0; attempt < 12 && !fits; ++attempt) {
					turn = (Random(random) * 2.0f - 1.0f) * 0.9f;
					tilt = ((Random(random) * 2.0f - 1.0f) * (type.Tilt + 12.0f) + type.Droop * (0.4f + 0.9f * Random(random))) * (PI / 180.0f);
					size = TREE_TWIG * (0.8f + 0.4f * Random(random));
					const uint32_t t = card.Triangles[size_t(Random(random) * 0.999f * float(card.Triangles.size()))];
					float b = Random(random), c = Random(random);
					if (b + c > 1.0f) {
						b = 1.0f - b;
						c = 1.0f - c;
					}
					seat = position(index(t)) * (1.0f - b - c) + position(index(t + 1)) * b + position(index(t + 2)) * c - card.Root;
					const float reach = Length(seat) / card.Long;
					fits = reach > 0.25f && reach < 0.62f;
					for (uint32_t i : card.Triangles) {
						for (uint32_t k = 0; k < 3 && fits; ++k) {
							const V3 tip = seat + Turned(Turned(position(index(i + k)) - card.Root, across, tilt) * size, up, turn);
							fits = Length(tip) < card.Long * 0.92f && !outside(card.Root + tip);
						}
					}
				}
				if (!fits) {
					continue;
				}
			} else if (copy > 0) {
				turn = type.Turn * float(copy) * (PI / 180.0f) * (halves ? 1.0f : 0.8f + 0.4f * Random(random));
				tilt = type.Tilt * (Random(random) * 2.0f - 1.0f) * (PI / 180.0f);
				tilt += type.Droop * (0.6f + 0.4f * Random(random)) * (PI / 180.0f);
				size = type.Copies > 1 ? type.Size + (type.Small - type.Size) * float(copy - 1) / float(type.Copies - 1) : type.Size;
				slide = halves ? 0.0f : lift + (Random(random) - 0.35f) * 0.10f * card.Long;
			}
			const V3 wave = { Random(random) * 20.0f, Random(random) * 20.0f, Random(random) * 20.0f };
			auto place = [&](const V3 &p) {
				V3 d = p - card.Root;
				// Bent out of its plane, more towards the tips.
				const float reach = std::min(Length(d) / card.Long, 1.0f), f = 5.0f / card.Long;
				const float bend = std::sin(d.x * f + wave.x) * std::cos(d.y * f + wave.y) + 0.6f * std::sin(d.z * f * 1.3f + wave.z);
				d = d + card.Normal * (bend * type.Bend * card.Long * Smooth(0.05f, 0.6f, reach));
				d.z -= type.Conifer != 0 ? 0.07f * card.Long * reach * reach * reach : 0.0f;
				if (twig) {
					return card.Root + seat + Turned(Turned(d, across, tilt) * size, up, turn);
				}
				V3 q = card.Root + Turned(d, across, tilt) * size - trunk;
				q = Turned(q, up, turn) + trunk;
				q.z += slide;
				return q;
			};
			for (uint32_t t : card.Triangles) {
				const V3 corner[3] = { position(index(t)), position(index(t + 1)), position(index(t + 2)) };
				float uv[3][2];
				for (uint32_t k = 0; k < 3; ++k) {
					memcpy(uv[k], vertices + size_t(index(t + k)) * stride + uv_offset, 8);
				}
				const float longest = std::max(Length(corner[1] - corner[0]), std::max(Length(corner[2] - corner[1]), Length(corner[0] - corner[2])));
				const uint32_t parts = uint32_t(std::min(std::max(int(std::ceil(longest / TREE_EDGE)), 2), twig ? 2 : copy > 0 ? 4 : 6));
				const uint32_t base = uint32_t(out.size());
				for (uint32_t a = 0; a <= parts; ++a) {
					for (uint32_t b = 0; b + a <= parts; ++b) {
						const float wb = float(a) / float(parts), wc = float(b) / float(parts), wa = 1.0f - wb - wc;
						const V3 flat = corner[0] * wa + corner[1] * wb + corner[2] * wc;
						const V3 p = place(flat);
						const V3 r = { (p.x - middle.x) / half.x, (p.y - middle.y) / half.y, (p.z - middle.z) / half.z };
						const V3 level = { r.x / half.x, r.y / half.y, 0.0f };		// (no seam between two halves)
						const V3 normal = halves ? Unit(Unit(level) + up * 0.3f) : Unit(V3{ r.x / half.x, r.y / half.y, r.z / half.z });
						const float depth = halves ? std::sqrt(r.x * r.x + r.y * r.y) : Length(r), reach = std::min((Length(flat - card.Root) * (twig ? size : 1.0f) + Length(seat)) / card.Long, 1.0f);
						const float open = (type.Inner + (1.0f - type.Inner) * Smooth(0.25f, 1.0f, depth)) * (halves ? 0.9f : 0.85f + 0.15f * Smooth(-1.0f, 0.6f, r.z));
						TreeVertex v;
						// Conifers: dark at the trunk, under the next tier, light at the tips; these hang a little.
						const float light = type.Conifer != 0 ? type.Inner + (1.0f - type.Inner) * Smooth(0.15f, 0.8f, reach) : std::min(open, 1.0f);
						memcpy(v.position, &p, 12);
						v.normal[0] = int8_t(normal.x * 127.0f);
						v.normal[1] = int8_t(normal.y * 127.0f);
						v.normal[2] = int8_t(normal.z * 127.0f);
						v.normal[3] = 0;
						v.uv[0] = uv[0][0] * wa + uv[1][0] * wb + uv[2][0] * wc;
						v.uv[1] = uv[0][1] * wa + uv[1][1] * wb + uv[2][1] * wc;
						v.shape[0] = uint8_t(light * 255.0f);
						v.shape[1] = uint8_t(phase * 255.0f);
						v.shape[2] = uint8_t(reach * 255.0f);
						v.shape[3] = 0;
						out.push_back(v);
					}
				}
				auto at = [&](uint32_t a, uint32_t b) { return base + a * (parts + 1) - a * (a - 1) / 2 + b; };
				for (uint32_t a = 0; a < parts; ++a) {
					for (uint32_t b = 0; b + a < parts; ++b) {
						out_indices.insert(out_indices.end(), { at(a, b), at(a + 1, b), at(a, b + 1) });
						if (a + b + 1 < parts) {
							out_indices.insert(out_indices.end(), { at(a + 1, b), at(a + 1, b + 1), at(a, b + 1) });
						}
					}
				}
			}
		}
	}
	mesh.Branch = type.Branch * longest_card;
	mesh.IndexCount = uint32_t(out_indices.size());
	mesh.IndexOffset = uint32_t(out.size() * sizeof(TreeVertex));
	mesh.Buffer = Create_Buffer(size_t(mesh.IndexOffset) + out_indices.size() * 4, WGPUBufferUsage_Vertex | WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst);
	if (mesh.Buffer == nullptr || out_indices.empty()) {
		return;
	}
	wgpuQueueWriteBuffer(Queue, mesh.Buffer, 0, out.data(), size_t(mesh.IndexOffset));
	wgpuQueueWriteBuffer(Queue, mesh.Buffer, mesh.IndexOffset, out_indices.data(), out_indices.size() * 4);
	for (int k = 0; k < 3; ++k) {
		mesh.Lo[k] = 1e30f;
		mesh.Hi[k] = -1e30f;
	}
	for (const TreeVertex &v : out) {
		for (int k = 0; k < 3; ++k) {
			mesh.Lo[k] = std::min(mesh.Lo[k], v.position[k]);
			mesh.Hi[k] = std::max(mesh.Hi[k], v.position[k]);
		}
	}
	static const bool log = getenv("OPENW3D_TREES_LOG") != nullptr;
	if (log) {
		Log("trees: %s: %zu cards, %u triangles become %u, axis %.2f %.2f, %.1f x %.1f x %.1f m\n", type.Name, cards.size(), index_count / 3, mesh.IndexCount / 3,
			axis.x, axis.y, half.x * 2.0f, half.y * 2.0f, half.z * 2.0f);
	}
}

/*
** Called for every draw with a tree's leaves. True: done, not to be drawn as it is.
*/
bool Device::Draw_Leaves(size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count)
{
	Texture *texture = static_cast<Texture *>(Textures[0]);
	const bool shadow_only = TraceMode == RhiTraceMode::SHADOW_ONLY;
	if (!Rhi_Get_Enhancement(RhiEnhancement::GRASS) || !World_Redirect() || !WorldCameraKnown || TraceMode == RhiTraceMode::VIEW_MODEL ||
		(FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ || (FVF >> 16) != 0 || (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0 ||
		RenderStates[D3DRS_LIGHTING] == 0 || RenderStates[D3DRS_ALPHATESTENABLE] == 0 || RenderStates[D3DRS_ALPHABLENDENABLE] != 0 ||
		RenderStates[D3DRS_ZWRITEENABLE] == 0 || (RenderStates[D3DRS_COLORWRITEENABLE] & 0xF) == 0 ||
		(RenderStates[D3DRS_ALPHAFUNC] != D3DCMP_GREATEREQUAL && RenderStates[D3DRS_ALPHAFUNC] != D3DCMP_GREATER) ||
		(StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] & 0xFF) != 0 || memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0) {
		return false;
	}
	uint32_t color_offset = 12;
	if (FVF & D3DFVF_NORMAL) color_offset += 12;
	if (FVF & D3DFVF_PSIZE) color_offset += 4;
	uint32_t uv_offset;
	if (!Uv_Offset(FVF, StageStates[0][D3DTSS_TEXCOORDINDEX], uv_offset)) {
		return false;
	}
	const D3DMATRIX world = Transforms[D3DTS_WORLD];
	for (int i = 0; i < 16; ++i) {
		if (!std::isfinite((&world._11)[i])) {
			return false;
		}
	}
	GpuImage *image = texture->Prepare_For_Sampling();
	if (image == nullptr) {
		return false;
	}
	const bool wide = Indices->Desc.Format == D3DFMT_INDEX32;
	const uint8_t *vertices = Stream->Storage.Data.data() + vertex_begin;
	const uint8_t *indices = Indices->Storage.Data.data() + size_t(start_index) * (wide ? 4 : 2);
	uint64_t key = Mix(Mix(0, uint64_t(Stream->Storage.Id) << 32 | Stream->Storage.Get_Version()), uint64_t(Indices->Storage.Id) << 32 | Indices->Storage.Get_Version());
	key = Mix(Mix(Mix(key, uint64_t(vertex_begin) << 32 | num_vertices), uint64_t(start_index) << 32 | index_count), uint64_t(texture->Tree));
	TreeMesh &mesh = TreeMeshes[key];
	if (!mesh.Built) {
		Tree_Build(mesh, vertices, StreamStride, uv_offset, num_vertices, indices, wide, index_count, min_index, texture->Tree);
		if ((FVF & D3DFVF_DIFFUSE) && num_vertices > 0) {
			float sum[3] = {};
			for (UINT v = 0; v < num_vertices; ++v) {
				const uint8_t *c = vertices + size_t(v) * StreamStride + color_offset;		// BGRA
				for (int k = 0; k < 3; ++k) {
					sum[k] += float(c[2 - k]) / 255.0f;
				}
			}
			for (int k = 0; k < 3; ++k) {
				mesh.Color[k] = sum[k] / float(num_vertices);
			}
		}
	}
	if (mesh.Buffer == nullptr || mesh.IndexCount == 0) {
		return false;
	}
	if (mesh.CoverOf != texture || mesh.CoverSize != texture->Width) {
		mesh.CoverOf = texture;
		mesh.CoverSize = texture->Width;
		Tree_Coverage(*texture, uint32_t(RenderStates[D3DRS_ALPHAREF] & 0xFF), mesh.Cover);
	}
	const TreeType &type = TREE_TYPES[texture->Tree - 1];
	TreeSite &site = Tree_Find_Site(world, mesh.Lo, mesh.Hi);
	site.Sway = type.Sway;
	site.Leaves = true;
	float lean[2];
	Tree_Lean(site, lean);
	const D3DMATRIX leaning = Leaning(world, lean, site.Foot);
	const WGPUSampler sampler = Get_Sampler(0);

	if (Marks(SceneColor) && SunValid) {
		ShadowCaster caster;
		caster.Vertices = caster.Indices = mesh.Buffer;
		caster.Stride = sizeof(TreeVertex);
		caster.UvOffset = offsetof(TreeVertex, uv);
		caster.FirstIndex = mesh.IndexOffset / 4;
		caster.IndexCount = mesh.IndexCount;
		caster.Wide = caster.Moving = true;
		caster.Alpha[0] = float(RenderStates[D3DRS_ALPHAFUNC]);
		caster.Alpha[1] = float(RenderStates[D3DRS_ALPHAREF] & 0xFF);
		caster.World = leaning;
		float square = 0.0f, scale = 0.0f;
		for (int k = 0; k < 3; ++k) {
			caster.Centre[k] = leaning.m[3][k];
			for (int i = 0; i < 3; ++i) {
				caster.Centre[k] += (mesh.Lo[i] + mesh.Hi[i]) * 0.5f * leaning.m[i][k];
			}
			square += (mesh.Hi[k] - mesh.Lo[k]) * (mesh.Hi[k] - mesh.Lo[k]) * 0.25f;
			scale = std::max(scale, world.m[k][0] * world.m[k][0] + world.m[k][1] * world.m[k][1] + world.m[k][2] * world.m[k][2]);
		}
		caster.Radius = std::sqrt(square * scale);
		uint32_t place[3];
		memcpy(place, &world._41, sizeof(place));
		if (NotedCasters.insert(Mix(Mix(Mix(key, place[0]), place[1]), place[2])).second) {
			Mark_Used(image->UsedIn);
			caster.Textures = Get_Texture_Group(*image, Dummy, sampler, sampler);
			wgpuBindGroupAddRef(caster.Textures);
			PendingCasters.push_back(caster);
		}
	}
	if (shadow_only) {
		return true;
	}

	TreeConstants c = {};
	c.view = WorldView;
	c.proj = Transforms[D3DTS_PROJECTION];
	c.world = leaning;
	const D3DMATRIX &v = WorldView;
	for (int k = 0; k < 3; ++k) {
		c.eye[k] = -(v.m[3][0] * v.m[k][0] + v.m[3][1] * v.m[k][1] + v.m[3][2] * v.m[k][2]);
	}
	c.eye[3] = TreeTime;
	c.motion[0] = mesh.Branch;
	c.motion[1] = type.Flutter;
	c.motion[2] = SceneColor.Samples > 1 ? 1.0f : 0.0f;
	D3DVIEWPORT9 area = Viewport;
	area.X = std::min<DWORD>(area.X, SceneColor.Width);
	area.Y = std::min<DWORD>(area.Y, SceneColor.Height);
	area.Width = std::min<DWORD>(area.Width, SceneColor.Width - area.X);
	area.Height = std::min<DWORD>(area.Height, SceneColor.Height - area.Y);
	if (area.Width == 0 || area.Height == 0) {
		return true;
	}
	c.screen[0] = 1.0f / float(area.Width);		// as DrawIndexedPrimitive
	c.screen[1] = -1.0f / float(area.Height);
	c.screen[2] = type.Shade;
	c.screen[3] = float(type.Conifer);
	const DWORD fog_color = RenderStates[D3DRS_FOGCOLOR];
	for (int k = 0; k < 3; ++k) {
		c.fog_color[k] = float((fog_color >> (16 - 8 * k)) & 0xFF) / 255.0f;
	}
	memcpy(&c.fog[0], &RenderStates[D3DRS_FOGSTART], 4);
	memcpy(&c.fog[1], &RenderStates[D3DRS_FOGEND], 4);
	memcpy(&c.fog[2], &RenderStates[D3DRS_FOGDENSITY], 4);
	const DWORD mode = RenderStates[D3DRS_FOGTABLEMODE] != D3DFOG_NONE ? RenderStates[D3DRS_FOGTABLEMODE] : RenderStates[D3DRS_FOGVERTEXMODE];
	c.fog[3] = RenderStates[D3DRS_FOGENABLE] != 0 ? float(mode + (RenderStates[D3DRS_RANGEFOGENABLE] ? 4 : 0)) : 0.0f;
	c.ambient[3] = float(RenderStates[D3DRS_ALPHAREF] & 0xFF) / 255.0f;
	memcpy(c.cover, mesh.Cover, sizeof(c.cover));

	// The engine's light on this object, as the fixed-function pipeline would use it.
	const bool vertex_colors = RenderStates[D3DRS_COLORVERTEX] != 0 && (FVF & D3DFVF_DIFFUSE) != 0;
	float diffuse[3] = { Material.Diffuse.r, Material.Diffuse.g, Material.Diffuse.b }, ambient[3] = { Material.Ambient.r, Material.Ambient.g, Material.Ambient.b };
	if (vertex_colors && RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] == D3DMCS_COLOR1) {
		memcpy(diffuse, mesh.Color, sizeof(diffuse));
	}
	if (vertex_colors && RenderStates[D3DRS_AMBIENTMATERIALSOURCE] == D3DMCS_COLOR1) {
		memcpy(ambient, mesh.Color, sizeof(ambient));
	}
	const DWORD global = RenderStates[D3DRS_AMBIENT];
	float around[3] = { float((global >> 16) & 0xFF) / 255.0f, float((global >> 8) & 0xFF) / 255.0f, float(global & 0xFF) / 255.0f };
	int lamps = 0;
	bool sunlit = false;
	for (int i = 0; i < 8; ++i) {
		if (!LightEnabled[i]) {
			continue;
		}
		const D3DLIGHT9 &light = Lights[i];
		around[0] += light.Ambient.r;
		around[1] += light.Ambient.g;
		around[2] += light.Ambient.b;
		const V3 direction = Unit(V3{ light.Direction.x, light.Direction.y, light.Direction.z });
		if (light.Type == D3DLIGHT_DIRECTIONAL && WaterSun[3] > 0.0f && !sunlit &&
			-(direction.x * WaterSun[0] + direction.y * WaterSun[1] + direction.z * WaterSun[2]) > 0.99f) {
			sunlit = true;
			memcpy(c.sun, WaterSun, 12);
			c.sun[3] = 1.0f;
			c.sun_color[0] = light.Diffuse.r;
			c.sun_color[1] = light.Diffuse.g;
			c.sun_color[2] = light.Diffuse.b;
		} else if (lamps < 3) {
			float *at = c.light_position[lamps], *color = c.light_color[lamps], *fade = c.light_attenuation[lamps];
			++lamps;
			if (light.Type == D3DLIGHT_DIRECTIONAL) {
				at[0] = -direction.x;
				at[1] = -direction.y;
				at[2] = -direction.z;
				at[3] = 3.0f;
			} else {
				memcpy(at, &light.Position, 12);
				at[3] = 1.0f;
			}
			color[0] = light.Diffuse.r;
			color[1] = light.Diffuse.g;
			color[2] = light.Diffuse.b;
			color[3] = light.Range;
			fade[0] = light.Attenuation0;
			fade[1] = light.Attenuation1;
			fade[2] = light.Attenuation2;
		}
	}
	c.sun_color[3] = type.Through;
	for (int k = 0; k < 3; ++k) {
		c.tint[k] = diffuse[k];
		c.ambient[k] = around[k] * ambient[k];
	}

	if (!Fits(0)) {
		Flush();
	}
	WGPURenderPipeline pipeline = Get_Plant_Pipeline(true);
	if (pipeline == nullptr || !Begin_Rendering()) {
		return false;
	}
	Mark_Used(image->UsedIn);
	uint32_t offset;
	memcpy(Allocate(Constants, CONSTANTS_SIZE, 256, offset), &c, sizeof(c));
	wgpuRenderPassEncoderSetPipeline(Pass, pipeline);
	wgpuRenderPassEncoderSetBindGroup(Pass, 0, ConstantsGroup, 1, &offset);
	wgpuRenderPassEncoderSetBindGroup(Pass, 1, Get_Texture_Group(*image, Dummy, sampler, sampler), 0, nullptr);
	wgpuRenderPassEncoderSetVertexBuffer(Pass, 0, mesh.Buffer, 0, mesh.IndexOffset);
	wgpuRenderPassEncoderSetIndexBuffer(Pass, mesh.Buffer, WGPUIndexFormat_Uint32, mesh.IndexOffset, WGPU_WHOLE_SIZE);
	wgpuRenderPassEncoderSetViewport(Pass, float(area.X), float(area.Y), float(area.Width), float(area.Height), std::clamp(area.MinZ, 0.0f, 1.0f), std::clamp(area.MaxZ, area.MinZ, 1.0f));
	wgpuRenderPassEncoderDrawIndexed(Pass, mesh.IndexCount, 1, 0, 0, 0);
	const DWORD stencil = BoundStencilRef, blend = BoundBlendFactor;
	Forget_Bindings();
	BoundStencilRef = stencil;
	BoundBlendFactor = blend;
	return true;
}

/*
** A trunk's ordinary draw: leans it with its crown while it is drawn.
*/
Device::TreeSway::TreeSway(Device &device, size_t vertex_begin, UINT num_vertices) : Dev(device)
{
	Texture *texture = static_cast<Texture *>(Dev.Textures[0]);
	if (texture == nullptr || texture->GetType() != D3DRTYPE_TEXTURE || texture->Tree >= 0 || !Rhi_Get_Enhancement(RhiEnhancement::GRASS) ||
		Dev.RenderStates[D3DRS_LIGHTING] == 0 || !Dev.World_Redirect() || !Dev.WorldCameraKnown || Dev.TraceMode == RhiTraceMode::VIEW_MODEL ||
		(Dev.Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0 || (Dev.FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ ||
		memcmp(&Dev.Transforms[D3DTS_VIEW], &Dev.WorldView, sizeof(D3DMATRIX)) != 0) {
		return;
	}
	World = Dev.Transforms[D3DTS_WORLD];
	TreeMesh &mesh = Dev.TreeMeshes[Mix(Mix(Mix(1, uint64_t(Dev.Stream->Storage.Id) << 32 | Dev.Stream->Storage.Get_Version()), vertex_begin), num_vertices)];	// only its box
	if (!mesh.Built) {
		mesh.Built = true;
		for (int k = 0; k < 3; ++k) {
			mesh.Lo[k] = 1e30f;
			mesh.Hi[k] = -1e30f;
		}
		const uint8_t *vertices = Dev.Stream->Storage.Data.data() + vertex_begin;
		for (UINT v = 0; v < num_vertices; ++v) {
			float p[3];
			memcpy(p, vertices + size_t(v) * Dev.StreamStride, 12);
			for (int k = 0; k < 3; ++k) {
				mesh.Lo[k] = std::min(mesh.Lo[k], p[k]);
				mesh.Hi[k] = std::max(mesh.Hi[k], p[k]);
			}
		}
	}
	const TreeSite &site = Dev.Tree_Find_Site(World, mesh.Lo, mesh.Hi);
	if (!site.Leaves) {
		return;
	}
	float lean[2];
	Dev.Tree_Lean(site, lean);
	Dev.Transforms[D3DTS_WORLD] = Leaning(World, lean, site.Foot);
	Leans = true;
}

Device::TreeSway::~TreeSway()
{
	if (Leans) {
		Dev.Transforms[D3DTS_WORLD] = World;
	}
}

} // namespace wgrhi
