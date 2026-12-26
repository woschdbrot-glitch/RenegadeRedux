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
** WebGPU backend: sun shadows (RhiEnhancement::SUN_SHADOWS) and darker corners (AMBIENT_OCCLUSION).
**
** While the opaque world is drawn, a second picture (SceneMarks) notes for every pixel what the sun gave it, and
** every draw that can cast a shadow is noted as a caster. OpaqueWorldDone, called before the transparent things
** follow, renders the casters into shadow maps, works out the occlusion from the depth buffer, and multiplies both
** onto the picture.
**
**  - Three maps of growing size follow the camera (cascades), each in two layers: the prelit level, and everything
**    else. The level's own shadows are in its colours already, so only the other layer darkens it.
**  - The engine draws what the camera sees only. Pieces of the level that were seen before stay casters for a while
**    (Kept); things that move are handed in by the engine even when out of sight (WantsShadowCastersFirst).
**  - A submission in the middle of the world (Flush) loses the vertices in the ring, so it renders the casters noted
**    so far first.
*/

#include "wg_device.h"
#include "wg_shadow_shaders.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

namespace wgrhi {

namespace {

const unsigned MAP_SIZE = 2048;
const unsigned LAYERS = Device::CASCADES * 2;
const float CASCADE_NEAR[Device::CASCADES] = { 0.0f, 10.0f, 38.0f };
const float CASCADE_FAR[Device::CASCADES] = { 12.0f, 45.0f, 160.0f };
const float TOWARDS_SUN = 150.0f, BEYOND = 30.0f;	// metres of depth in front of and behind what is seen
const float OCCLUSION_STRENGTH = 0.6f;		// the values of the Vulkan backend
const float OCCLUSION_RADIUS = 2.0f;
const uint64_t KEEP_FRAMES = 600;
const size_t MAX_CASTERS = 16384;		// per submission

struct CasterConstants { D3DMATRIX World; float Alpha[4]; };
struct ShadingConstants		// struct Shading in wg_shadow_shaders.h
{
	D3DMATRIX CameraToWorld, Cascades[Device::CASCADES];
	float Sun[4], Projection[4], Size[4], Texels[4], Params[4];
};

float Dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void Cross(const float *a, const float *b, float *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

void Normalize(float *v)
{
	const float length = std::max(std::sqrt(Dot(v, v)), 1e-12f);
	v[0] /= length; v[1] /= length; v[2] /= length;
}

uint64_t Mix(uint64_t h, uint64_t value)
{
	h ^= value + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
	h *= 0xFF51AFD7ED558CCDull;
	return h ^ (h >> 32);
}

WGPUBindGroupLayoutEntry Layout_Entry(uint32_t binding, WGPUShaderStage visibility)
{
	WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
	entry.binding = binding;
	entry.visibility = visibility;
	return entry;
}

WGPUBindGroupLayout Create_Layout(WGPUDevice device, const WGPUBindGroupLayoutEntry *entries, size_t count)
{
	WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
	desc.entryCount = count;
	desc.entries = entries;
	return wgpuDeviceCreateBindGroupLayout(device, &desc);
}

WGPUPipelineLayout Create_Pipeline_Layout(WGPUDevice device, const WGPUBindGroupLayout *groups, size_t count)
{
	WGPUPipelineLayoutDescriptor desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
	desc.bindGroupLayoutCount = count;
	desc.bindGroupLayouts = groups;
	return wgpuDeviceCreatePipelineLayout(device, &desc);
}

} // namespace

/*
** What the engine tells
*/
void Device::SetWorldCamera(const D3DMATRIX &view, const D3DMATRIX &projection)
{
	WorldView = view;
	WorldProjection = projection;
	const bool perspective = std::fabs(projection._34) == 1.0f && projection._43 != 0.0f && projection._11 != 0.0f && projection._22 != 0.0f;
	WorldCameraKnown = InScene && perspective;
	if (!InScene || !perspective || SceneMarks.Texture == nullptr || (!Rhi_Get_Enhancement(RhiEnhancement::SUN_SHADOWS) && !Rhi_Get_Enhancement(RhiEnhancement::AMBIENT_OCCLUSION) && !Rhi_Get_Enhancement(RhiEnhancement::WEATHER) && !Rhi_Get_Enhancement(RhiEnhancement::VOLUMETRIC_FOG) && !Rhi_Get_Enhancement(RhiEnhancement::REFLECTIONS))) {
		return;
	}
	if (Pass != nullptr) {
		End_Rendering();		// the pass that follows has one target more
	}
	Marking = true;
	ClearMarks = true;
	++ShadowFrame;
	SunValid = false;			// until SetSunLight, which follows
}

void Device::SetSunLight(const float *toward_sun)
{
	const bool sun = toward_sun != nullptr && std::isfinite(toward_sun[0]) && std::isfinite(toward_sun[1]) && std::isfinite(toward_sun[2]);
	for (int i = 0; i < 3; ++i) {
		WaterSun[i] = sun ? toward_sun[i] : 0.0f;
	}
	WaterSun[3] = sun ? 1.0f : 0.0f;
	SunValid = Marking && toward_sun != nullptr && std::isfinite(toward_sun[0]) && std::isfinite(toward_sun[1]) && std::isfinite(toward_sun[2]) &&
		(Rhi_Get_Enhancement(RhiEnhancement::SUN_SHADOWS) || Rhi_Get_Enhancement(RhiEnhancement::VOLUMETRIC_FOG)) && Create_Shadow_Resources();
	if (!SunValid) {
		return;
	}
	memcpy(SunDirection, toward_sun, sizeof(SunDirection));
	Place_Cascades();
	ClearedLayers = 0;
}

void Device::LevelChanged(void)
{
	Forget_Kept_Casters();
	CasterBounds.clear();
	WaterBoxes.clear();
	Forget_Grass();
	Forget_Trees();
}

void Device::Forget_Kept_Casters(void)
{
	for (auto &item : Kept) {
		Release_Kept(item.second);
	}
	Kept.clear();
}

void Device::Release_Kept(KeptCaster &kept)
{
	kept.Vertices->Release();
	kept.Indices->Release();
	if (kept.Image != nullptr) {
		kept.Image->Release();
	}
}

// Each map covers a slice of what the camera sees. A sphere around the slice keeps its size when the camera turns, and
// it moves in whole texels, so that the edges of shadows don't crawl.
void Device::Place_Cascades(void)
{
	const float *sun = SunDirection;
	const float up[3] = { 0.0f, std::fabs(sun[2]) > 0.99f ? 1.0f : 0.0f, std::fabs(sun[2]) > 0.99f ? 0.0f : 1.0f };
	float right[3], above[3];
	Cross(up, sun, right);
	Normalize(right);
	Cross(sun, right, above);

	const D3DMATRIX &v = WorldView;
	const float side = WorldProjection._34;		// the camera looks along +z or -z
	const float forward[3] = { v._13 * side, v._23 * side, v._33 * side };
	const float eye[3] = { -(v._41 * v._11 + v._42 * v._12 + v._43 * v._13), -(v._41 * v._21 + v._42 * v._22 + v._43 * v._23), -(v._41 * v._31 + v._42 * v._32 + v._43 * v._33) };
	const float tan2 = 1.0f / (WorldProjection._11 * WorldProjection._11) + 1.0f / (WorldProjection._22 * WorldProjection._22);

	float middle[CASCADES], radius[CASCADES], largest = 0.0f;
	for (int i = 0; i < CASCADES; ++i) {
		const float n = CASCADE_NEAR[i], f = CASCADE_FAR[i];
		middle[i] = std::min(f, (n + f) * 0.5f * (1.0f + tan2));
		radius[i] = std::ceil(std::sqrt((f - middle[i]) * (f - middle[i]) + f * f * tan2));
		largest = std::max(largest, radius[i]);
	}
	ShadowDepth = 2.0f * largest + TOWARDS_SUN + BEYOND;
	for (int i = 0; i < CASCADES; ++i) {
		const float texel = 2.0f * radius[i] / float(MAP_SIZE);
		const float centre[3] = { eye[0] + forward[0] * middle[i], eye[1] + forward[1] * middle[i], eye[2] + forward[2] * middle[i] };
		const float x = std::floor(Dot(centre, right) / texel) * texel, y = std::floor(Dot(centre, above) / texel) * texel;
		const float front = Dot(centre, sun) + largest + TOWARDS_SUN;
		D3DMATRIX &m = CascadeFromWorld[i];
		memset(&m, 0, sizeof(m));
		for (int k = 0; k < 3; ++k) {
			m.m[k][0] = right[k] / radius[i];
			m.m[k][1] = above[k] / radius[i];
			m.m[k][2] = -sun[k] / ShadowDepth;
		}
		m._41 = -x / radius[i];
		m._42 = -y / radius[i];
		m._43 = front / ShadowDepth;
		m._44 = 1.0f;
		CascadeRadius[i] = radius[i];
		uint8_t data[256] = {};
		memcpy(data, &m, sizeof(m));
		wgpuQueueWriteBuffer(Queue, CascadeBuffer, uint64_t(i) * 256, data, sizeof(data));
	}
}

/*
** Resources
*/
bool Device::Create_Shading_Layouts(void)
{
	if (ShadingLayouts[0] != nullptr) {
		return true;
	}
	for (int several = 0; several < 2; ++several) {		// one or several samples per pixel
		WGPUBindGroupLayoutEntry entries[6];
		for (uint32_t i = 0; i < 6; ++i) {
			entries[i] = Layout_Entry(i, WGPUShaderStage_Fragment);
		}
		entries[0].buffer.type = WGPUBufferBindingType_Uniform;
		for (uint32_t i = 1; i < 5; ++i) {
			entries[i].texture.viewDimension = i == 4 ? WGPUTextureViewDimension_2DArray : WGPUTextureViewDimension_2D;
			entries[i].texture.sampleType = i == 1 || i == 4 ? WGPUTextureSampleType_Depth : WGPUTextureSampleType_UnfilterableFloat;
			entries[i].texture.multisampled = i < 3 && several != 0;
		}
		entries[5].sampler.type = WGPUSamplerBindingType_Comparison;
		ShadingLayouts[several] = Create_Layout(Dev, entries, 6);
		ShadingPipelineLayouts[several] = Create_Pipeline_Layout(Dev, &ShadingLayouts[several], 1);
	}
	ShadingBuffer = Create_Buffer(sizeof(ShadingConstants), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
	WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
	sampler.magFilter = sampler.minFilter = WGPUFilterMode_Linear;
	sampler.compare = WGPUCompareFunction_LessEqual;
	sampler.maxAnisotropy = 1;
	ShadowSampler = wgpuDeviceCreateSampler(Dev, &sampler);
	return ShadingBuffer != nullptr;
}

bool Device::Create_Shadow_Maps(unsigned size)
{
	if (ShadowMaps != nullptr && ShadowMapSize >= size) {
		return true;
	}
	if (ShadowMaps != nullptr) {
		Forget_Smoke_Group();
		Forget_Fog_Groups();
		DeadTextures.push_back(ShadowMaps);
		wgpuTextureViewRelease(ShadowMapsView);
		for (WGPUTextureView &view : ShadowLayerViews) {
			wgpuTextureViewRelease(view);
		}
	}
	WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
	desc.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
	desc.dimension = WGPUTextureDimension_2D;
	desc.size = { size, size, LAYERS };
	desc.format = WGPUTextureFormat_Depth16Unorm;
	ShadowMaps = wgpuDeviceCreateTexture(Dev, &desc);
	ShadowMapSize = size;
	ShadingGroupsFor = 0;
	WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
	view.dimension = WGPUTextureViewDimension_2DArray;
	ShadowMapsView = wgpuTextureCreateView(ShadowMaps, &view);
	view.dimension = WGPUTextureViewDimension_2D;
	view.arrayLayerCount = 1;
	for (uint32_t i = 0; i < LAYERS; ++i) {
		view.baseArrayLayer = i;
		ShadowLayerViews[i] = wgpuTextureCreateView(ShadowMaps, &view);
	}
	return ShadowMaps != nullptr;
}

bool Device::Create_Shadow_Resources(void)
{
	if (!Create_Shading_Layouts() || !Create_Shadow_Maps(MAP_SIZE)) {
		return false;
	}
	if (CasterGroup != nullptr) {
		return true;
	}
	WGPUBindGroupLayoutEntry entries[2] = { Layout_Entry(0, WGPUShaderStage_Vertex), Layout_Entry(1, WGPUShaderStage_Vertex) };
	entries[0].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
	entries[1].buffer.type = WGPUBufferBindingType_Uniform;
	entries[1].buffer.hasDynamicOffset = true;
	CasterLayout = Create_Layout(Dev, entries, 2);
	const WGPUBindGroupLayout groups[2] = { CasterLayout, TexturesLayout };
	CasterPipelineLayout = Create_Pipeline_Layout(Dev, groups, 2);
	ShadowModule = Create_Module(Dev, ShadowMapShader);

	Casters.Gpu = Create_Buffer(MAX_CASTERS * sizeof(CasterConstants), WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
	Casters.Cpu.resize(MAX_CASTERS * sizeof(CasterConstants));
	CascadeBuffer = Create_Buffer(256 * CASCADES, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
	WGPUBindGroupEntry bound[2] = { WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT };
	bound[0].buffer = Casters.Gpu;
	bound[0].size = MAX_CASTERS * sizeof(CasterConstants);
	bound[1].binding = 1;
	bound[1].buffer = CascadeBuffer;
	bound[1].size = sizeof(D3DMATRIX);
	WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
	desc.layout = CasterLayout;
	desc.entryCount = 2;
	desc.entries = bound;
	CasterGroup = wgpuDeviceCreateBindGroup(Dev, &desc);
	return CasterGroup != nullptr;
}

void Device::Destroy_Shadow_Resources(void)
{
	Forget_Kept_Casters();
	Drop_Pending_Casters();
	Destroy_Image(Occlusion[0]);
	Destroy_Image(Occlusion[1]);
	for (auto &item : ShadowPipelines) wgpuRenderPipelineRelease(item.second);
	ShadowPipelines.clear();
	for (WGPUBindGroup group : { ShadingGroups[0], ShadingGroups[1], CasterGroup }) if (group != nullptr) wgpuBindGroupRelease(group);
	for (WGPUPipelineLayout layout : { ShadingPipelineLayouts[0], ShadingPipelineLayouts[1], CasterPipelineLayout }) if (layout != nullptr) wgpuPipelineLayoutRelease(layout);
	for (WGPUBindGroupLayout layout : { ShadingLayouts[0], ShadingLayouts[1], CasterLayout }) if (layout != nullptr) wgpuBindGroupLayoutRelease(layout);
	for (auto &item : ShadingModules) wgpuShaderModuleRelease(item.second);
	ShadingModules.clear();
	if (ShadowModule != nullptr) wgpuShaderModuleRelease(ShadowModule);
	if (ShadowSampler != nullptr) wgpuSamplerRelease(ShadowSampler);
	for (WGPUBuffer buffer : { ShadingBuffer, CascadeBuffer, Casters.Gpu }) if (buffer != nullptr) Destroy_Buffer(buffer);
	if (ShadowMaps != nullptr) {
		DeadTextures.push_back(ShadowMaps);
		wgpuTextureViewRelease(ShadowMapsView);
		for (WGPUTextureView view : ShadowLayerViews) wgpuTextureViewRelease(view);
	}
}

/*
** Casters
*/
// A draw of the opaque world, with the GPU buffers it was drawn from.
void Device::Note_Caster(ShadowCaster &caster, size_t vertex_begin, UINT num_vertices)
{
	const DWORD *rs = RenderStates;
	if (!SunValid || (caster.Topology != D3DPT_TRIANGLELIST && caster.Topology != D3DPT_TRIANGLESTRIP && caster.Topology != D3DPT_TRIANGLEFAN) ||
		TraceMode == RhiTraceMode::VIEW_MODEL || (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW || StreamStride < 12 || StreamStride % 4 != 0 ||
		rs[D3DRS_ZWRITEENABLE] == 0 || rs[D3DRS_ALPHABLENDENABLE] != 0 || (rs[D3DRS_COLORWRITEENABLE] & 0xF) == 0 ||
		memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0) {
		return;
	}
	const D3DMATRIX &world = Transforms[D3DTS_WORLD];
	for (int i = 0; i < 16; ++i) {
		if (!std::isfinite((&world._11)[i])) {
			return;
		}
	}
	Texture *image = nullptr;
	WGPUSampler sampler = nullptr;
	caster.UvOffset = ~0u;
	caster.Alpha[0] = caster.Alpha[1] = 0.0f;
	if (rs[D3DRS_ALPHATESTENABLE] != 0) {
		const DWORD set = StageStates[0][D3DTSS_TEXCOORDINDEX];
		image = static_cast<Texture *>(Textures[0]);
		GpuImage *gpu = image != nullptr ? image->Prepare_For_Sampling() : nullptr;		// up to date already: it was just drawn with
		if (gpu == nullptr || !Uv_Offset(FVF, set, caster.UvOffset) || caster.UvOffset + 8 > StreamStride || StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] != 0) {
			return;			// can't tell where its holes are
		}
		sampler = Get_Sampler(0);
		caster.Alpha[0] = float(rs[D3DRS_ALPHAFUNC]);
		caster.Alpha[1] = float(rs[D3DRS_ALPHAREF] & 0xFF);
		caster.Textures = Get_Texture_Group(*gpu, Dummy, sampler, sampler);
	}
	caster.World = world;
	caster.Stride = StreamStride;
	const bool fixed = caster.Vertices != Geometry.Gpu && caster.Indices != Geometry.Gpu;
	caster.Moving = DrawLighting == RhiDrawLighting::DYNAMIC || (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0 || TraceMode == RhiTraceMode::SHADOW_ONLY;

	uint64_t shape = Mix(Mix(0, uint64_t(Stream->Storage.Id) << 32 | Stream->Storage.Get_Version()), uint64_t(Indices->Storage.Id) << 32 | Indices->Storage.Get_Version());
	shape = Mix(Mix(shape, uint64_t(vertex_begin) << 32 | num_vertices), uint64_t(caster.FirstIndex) << 32 | caster.IndexCount);

	// The sphere around it, in its own space.
	Sphere sphere;
	const auto known = fixed ? CasterBounds.find(shape) : CasterBounds.end();
	if (known != CasterBounds.end()) {
		sphere = known->second;
	} else {
		float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
		const uint8_t *source = Stream->Storage.Data.data() + vertex_begin;
		for (UINT i = 0; i < num_vertices; ++i, source += StreamStride) {
			float p[3];
			memcpy(p, source, sizeof(p));
			for (int k = 0; k < 3; ++k) {
				low[k] = std::min(low[k], p[k]);
				high[k] = std::max(high[k], p[k]);
			}
		}
		float square = 0.0f;
		for (int k = 0; k < 3; ++k) {
			sphere.Centre[k] = (low[k] + high[k]) * 0.5f;
			square += (high[k] - low[k]) * (high[k] - low[k]) * 0.25f;
		}
		sphere.Radius = std::sqrt(square);
		if (fixed) {
			if (CasterBounds.size() > 65536) {
				CasterBounds.clear();
			}
			CasterBounds.emplace(shape, sphere);
		}
	}
	float scale = 0.0f;
	for (int k = 0; k < 3; ++k) {
		caster.Centre[k] = sphere.Centre[0] * world.m[0][k] + sphere.Centre[1] * world.m[1][k] + sphere.Centre[2] * world.m[2][k] + world.m[3][k];
		scale = std::max(scale, Dot(world.m[k], world.m[k]));
	}
	caster.Radius = sphere.Radius * std::sqrt(scale);
	if (!std::isfinite(caster.Radius) || !std::isfinite(Dot(caster.Centre, caster.Centre))) {
		return;
	}

	// A material's further passes draw the same again.
	uint64_t instance = Mix(shape, caster.UvOffset);
	for (int i = 0; i < 16; ++i) {
		uint32_t bits;
		memcpy(&bits, &(&world._11)[i], 4);
		instance = Mix(instance, bits);
	}
	if (fixed && !NotedCasters.insert(instance).second) {
		return;
	}

	if (fixed && !caster.Moving && DrawLighting == RhiDrawLighting::BAKED) {
		// Named by the mesh rather than its place: a door that moves stays one caster.
		KeptCaster &kept = Kept[Mix(shape, uint64_t(uintptr_t(DrawObject)))];
		if (kept.Vertices == nullptr) {
			kept.Vertices = Stream;
			kept.Indices = Indices;
			kept.Image = image;
			Stream->AddRef();
			Indices->AddRef();
			if (image != nullptr) {
				image->AddRef();
			}
		} else if (kept.Image != image) {
			if (image != nullptr) image->AddRef();
			if (kept.Image != nullptr) kept.Image->Release();
			kept.Image = image;
		}
		kept.VertexVersion = Stream->Storage.Get_Version();
		kept.IndexVersion = Indices->Storage.Get_Version();
		kept.Sampler = sampler;
		kept.Caster = caster;
		kept.LastFrame = ShadowFrame;
	}
	if (caster.Textures != nullptr) {
		wgpuBindGroupAddRef(caster.Textures);
	}
	PendingCasters.push_back(caster);
}

// Pieces of the level that were seen lately, but not in this frame.
void Device::Add_Kept_Casters(void)
{
	for (auto it = Kept.begin(); it != Kept.end();) {
		KeptCaster &kept = it->second;
		if (kept.LastFrame == ShadowFrame) {
			++it;
			continue;
		}
		if (kept.LastFrame + KEEP_FRAMES < ShadowFrame || kept.Vertices->Storage.Get_Version() != kept.VertexVersion || kept.Indices->Storage.Get_Version() != kept.IndexVersion) {
			Release_Kept(kept);
			it = Kept.erase(it);
			continue;
		}
		++it;
		if (!Reaches_Shadows(kept.Caster)) {
			continue;
		}
		ShadowCaster caster = kept.Caster;
		caster.Vertices = kept.Vertices->Storage.Get_Static(WGPUBufferUsage_Vertex);
		caster.Indices = kept.Indices->Storage.Get_Static(WGPUBufferUsage_Index);
		caster.Textures = nullptr;
		if (caster.Vertices == nullptr || caster.Indices == nullptr) {
			continue;
		}
		if (kept.Image != nullptr) {
			GpuImage *gpu = kept.Image->Prepare_For_Sampling();
			if (gpu == nullptr) {
				continue;
			}
			Mark_Used(gpu->UsedIn);
			caster.Textures = Get_Texture_Group(*gpu, Dummy, kept.Sampler, kept.Sampler);
			wgpuBindGroupAddRef(caster.Textures);
		}
		PendingCasters.push_back(caster);
	}
}

bool Device::In_Cascade(const ShadowCaster &caster, int cascade) const
{
	const D3DMATRIX &m = CascadeFromWorld[cascade];
	const float *c = caster.Centre;
	const float x = c[0] * m._11 + c[1] * m._21 + c[2] * m._31 + m._41, y = c[0] * m._12 + c[1] * m._22 + c[2] * m._32 + m._42;
	const float z = c[0] * m._13 + c[1] * m._23 + c[2] * m._33 + m._43;
	const float r = caster.Radius / CascadeRadius[cascade];
	return std::fabs(x) < 1.0f + r && std::fabs(y) < 1.0f + r && z - caster.Radius / ShadowDepth < 1.0f && r * float(MAP_SIZE) > 1.0f;
}

bool Device::Reaches_Shadows(const ShadowCaster &caster) const
{
	for (int i = 0; i < CASCADES; ++i) {
		if (In_Cascade(caster, i)) {
			return true;
		}
	}
	return false;
}

WGPURenderPipeline Device::Get_Shadow_Pipeline(const ShadowCaster &caster)
{
	const bool strip = caster.Topology == D3DPT_TRIANGLESTRIP;
	const bool alpha = caster.Textures != nullptr;
	const uint64_t key = uint64_t(caster.Stride) << 32 | uint64_t(alpha ? caster.UvOffset + 1 : 0) << 4 | uint64_t(strip) << 2 | uint64_t(strip && caster.Wide) << 1 | 1;
	const auto found = ShadowPipelines.find(key);
	if (found != ShadowPipelines.end()) {
		return found->second;
	}
	WGPUVertexAttribute attributes[2] = { WGPU_VERTEX_ATTRIBUTE_INIT, WGPU_VERTEX_ATTRIBUTE_INIT };
	attributes[0].format = WGPUVertexFormat_Float32x3;
	attributes[1].format = WGPUVertexFormat_Float32x2;
	attributes[1].offset = caster.UvOffset;
	attributes[1].shaderLocation = 1;
	WGPUVertexBufferLayout buffer = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
	buffer.stepMode = WGPUVertexStepMode_Vertex;
	buffer.arrayStride = caster.Stride;
	buffer.attributeCount = alpha ? 2 : 1;
	buffer.attributes = attributes;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = ShadowModule;
	fragment.entryPoint = { "fragment_alpha", WGPU_STRLEN };
	WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
	depth.format = WGPUTextureFormat_Depth16Unorm;
	depth.depthWriteEnabled = WGPUOptionalBool_True;
	depth.depthCompare = WGPUCompareFunction_Less;
	depth.depthBias = 1;
	depth.depthBiasSlopeScale = 1.5f;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = CasterPipelineLayout;
	desc.vertex.module = ShadowModule;
	desc.vertex.entryPoint = { alpha ? "vertex_alpha" : "vertex_solid", WGPU_STRLEN };
	desc.vertex.bufferCount = 1;
	desc.vertex.buffers = &buffer;
	desc.primitive.topology = strip ? WGPUPrimitiveTopology_TriangleStrip : WGPUPrimitiveTopology_TriangleList;
	desc.primitive.stripIndexFormat = !strip ? WGPUIndexFormat_Undefined : caster.Wide ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16;
	desc.primitive.cullMode = WGPUCullMode_None;
	desc.multisample.count = 1;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.depthStencil = &depth;
	desc.fragment = alpha ? &fragment : nullptr;
	WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	ShadowPipelines.emplace(key, pipeline);
	return pipeline;
}

void Device::Drop_Pending_Casters(void)
{
	for (const ShadowCaster &caster : PendingCasters) {
		if (caster.Textures != nullptr) {
			wgpuBindGroupRelease(caster.Textures);
		}
	}
	PendingCasters.clear();
	NotedCasters.clear();
}

// Records the noted casters into the shadow maps. No other pass may be open. 'all': layers without casters too.
void Device::Render_Casters(bool all)
{
	if (PendingCasters.empty() && !all) {
		return;
	}
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	size_t first = Casters.Used / sizeof(CasterConstants);
	const size_t count = std::min(PendingCasters.size(), MAX_CASTERS - first);
	if (count < PendingCasters.size()) {
		Log("too many shadow casters\n");
	}
	Casters.Used += count * sizeof(CasterConstants);
	CasterConstants *constants = reinterpret_cast<CasterConstants *>(Casters.Cpu.data()) + first;
	for (size_t i = 0; i < count; ++i) {
		constants[i] = { PendingCasters[i].World, { PendingCasters[i].Alpha[0], PendingCasters[i].Alpha[1], 0.0f, 0.0f } };
	}
	std::vector<uint32_t> &order = CasterOrder;
	for (unsigned layer = 0; layer < LAYERS; ++layer) {
		const int cascade = int(layer / 2);
		order.clear();
		for (size_t i = 0; i < count; ++i) {
			if (PendingCasters[i].Moving == ((layer & 1) != 0) && In_Cascade(PendingCasters[i], cascade)) {
				order.push_back(uint32_t(i));
			}
		}
		const bool cleared = (ClearedLayers >> layer & 1) != 0;
		if (order.empty() && (cleared || !all)) {
			continue;
		}
		WGPURenderPassDepthStencilAttachment attachment = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
		attachment.view = ShadowLayerViews[layer];
		attachment.depthLoadOp = cleared ? WGPULoadOp_Load : WGPULoadOp_Clear;
		attachment.depthStoreOp = WGPUStoreOp_Store;
		attachment.depthClearValue = 1.0f;
		WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
		desc.depthStencilAttachment = &attachment;
		WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
		ClearedLayers |= 1u << layer;
		if (!order.empty()) {
			const uint32_t offset = uint32_t(cascade) * 256;
			wgpuRenderPassEncoderSetBindGroup(pass, 0, CasterGroup, 1, &offset);
			const WGPUSampler sampler = Get_Clamp_Sampler(true);
			wgpuRenderPassEncoderSetBindGroup(pass, 1, Get_Texture_Group(Dummy, Dummy, sampler, sampler), 0, nullptr);
		}
		WGPURenderPipeline pipeline = nullptr;
		WGPUBindGroup textures = nullptr;
		WGPUBuffer vertices = nullptr, indices = nullptr;
		uint32_t vertex_offset = 0;
		bool wide = false;
		for (uint32_t i : order) {
			const ShadowCaster &caster = PendingCasters[i];
			WGPURenderPipeline wanted = Get_Shadow_Pipeline(caster);
			if (wanted != pipeline) {
				wgpuRenderPassEncoderSetPipeline(pass, wanted);
				pipeline = wanted;
			}
			if (caster.Textures != nullptr && caster.Textures != textures) {
				wgpuRenderPassEncoderSetBindGroup(pass, 1, caster.Textures, 0, nullptr);
				textures = caster.Textures;
			}
			if (caster.Vertices != vertices || caster.VertexOffset != vertex_offset) {
				wgpuRenderPassEncoderSetVertexBuffer(pass, 0, caster.Vertices, caster.VertexOffset, WGPU_WHOLE_SIZE);
				vertices = caster.Vertices;
				vertex_offset = caster.VertexOffset;
			}
			if (caster.Indices != indices || caster.Wide != wide) {
				wgpuRenderPassEncoderSetIndexBuffer(pass, caster.Indices, caster.Wide ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16, 0, WGPU_WHOLE_SIZE);
				indices = caster.Indices;
				wide = caster.Wide;
			}
			wgpuRenderPassEncoderDrawIndexed(pass, caster.IndexCount, 1, caster.FirstIndex, caster.FirstVertex, uint32_t(first + i));
		}
		wgpuRenderPassEncoderEnd(pass);
		wgpuRenderPassEncoderRelease(pass);
	}
	Drop_Pending_Casters();
}

/*
** Putting it onto the picture
*/
WGPURenderPipeline Device::Get_Shading_Pipeline(const char *code, const char *entry, WGPUTextureFormat format, unsigned samples, bool multiply)
{
	const bool several = SceneColor.Samples > 1;
	const uint64_t key = Mix(Mix(Mix(uint64_t(uintptr_t(code)), uint64_t(uintptr_t(entry))), format), uint64_t(samples) << 1 | uint64_t(several)) << 1;
	const auto found = ShadowPipelines.find(key);
	if (found != ShadowPipelines.end()) {
		return found->second;
	}
	WGPUShaderModule &module = ShadingModules[uint64_t(uintptr_t(code)) << 1 | uint64_t(several)];
	if (module == nullptr) {
		module = Create_Module(Dev, (std::string(several ? MultiSampleHeader : OneSampleHeader) + code).c_str());
	}
	WGPUBlendState blending = WGPU_BLEND_STATE_INIT;
	blending.color.operation = WGPUBlendOperation_Add;
	blending.color.srcFactor = WGPUBlendFactor_Zero;
	blending.color.dstFactor = WGPUBlendFactor_Src;
	blending.alpha.operation = WGPUBlendOperation_Add;
	blending.alpha.srcFactor = WGPUBlendFactor_Zero;
	blending.alpha.dstFactor = WGPUBlendFactor_One;
	WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
	target.format = format;
	target.blend = multiply ? &blending : nullptr;
	target.writeMask = WGPUColorWriteMask_All;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = module;
	fragment.entryPoint = { entry, WGPU_STRLEN };
	fragment.targetCount = 1;
	fragment.targets = &target;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = ShadingPipelineLayouts[several];
	desc.vertex.module = module;
	desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
	desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	desc.primitive.cullMode = WGPUCullMode_None;
	desc.multisample.count = samples;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.fragment = &fragment;
	WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	ShadowPipelines.emplace(key, pipeline);
	return pipeline;
}

// Both groups read the picture's depth and marks and the shadow maps; group i also reads Occlusion[i].
bool Device::Prepare_Shading_Groups(bool occlusion)
{
	const unsigned width = (SceneColor.Width + 1) / 2, height = (SceneColor.Height + 1) / 2;
	if (occlusion && (Occlusion[0].Width != width || Occlusion[0].Height != height)) {
		ShadingGroupsFor = 0;
		for (GpuImage &image : Occlusion) {
			Destroy_Image(image);
			if (!Create_Image(image, WGPUTextureFormat_RG16Float, width, height, 1, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding)) {
				return false;
			}
		}
	}
	const uint64_t wanted = uint64_t(SceneColor.Id) << 1 | uint64_t(occlusion);
	if (ShadingGroupsFor == wanted) {
		return true;
	}
	WGPUTextureViewDescriptor depth_only = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
	depth_only.aspect = WGPUTextureAspect_DepthOnly;
	WGPUTextureView depth = wgpuTextureCreateView(SceneDepth.Texture, &depth_only);
	for (int i = 0; i < 2; ++i) {
		if (ShadingGroups[i] != nullptr) {
			wgpuBindGroupRelease(ShadingGroups[i]);
		}
		WGPUBindGroupEntry entries[6];
		for (uint32_t k = 0; k < 6; ++k) {
			entries[k] = WGPU_BIND_GROUP_ENTRY_INIT;
			entries[k].binding = k;
		}
		entries[0].buffer = ShadingBuffer;
		entries[0].size = sizeof(ShadingConstants);
		entries[1].textureView = depth;
		entries[2].textureView = SceneMarks.View;
		entries[3].textureView = occlusion ? Occlusion[i].View : Dummy.View;
		entries[4].textureView = ShadowMapsView;
		entries[5].sampler = ShadowSampler;
		WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		desc.layout = ShadingLayouts[SceneColor.Samples > 1];
		desc.entryCount = 6;
		desc.entries = entries;
		ShadingGroups[i] = wgpuDeviceCreateBindGroup(Dev, &desc);
	}
	wgpuTextureViewRelease(depth);
	ShadingGroupsFor = wanted;
	return ShadingGroups[0] != nullptr && ShadingGroups[1] != nullptr;
}

void Device::Shade(GpuImage &target, WGPUBindGroup group, WGPURenderPipeline first, WGPURenderPipeline second)
{
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = target.AttachmentView;
	attachment.loadOp = &target == &SceneColor ? WGPULoadOp_Load : WGPULoadOp_Clear;
	attachment.storeOp = WGPUStoreOp_Store;
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 0, nullptr);
	for (WGPURenderPipeline pipeline : { first, second }) {
		if (pipeline != nullptr) {
			wgpuRenderPassEncoderSetPipeline(pass, pipeline);
			wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
		}
	}
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
}

void Device::OpaqueWorldDone(void)
{
	if (WorldCameraKnown && !OpaqueDone && TraceMode != RhiTraceMode::SHADOW_ONLY && World_Redirect()) {
		Draw_Grass();
	}
	Shade_World();
	if (OpaqueDone) {
		Draw_Waiting_Water();
	}
}

void Device::Shade_World(void)
{
	// (also called for the sky, before the world's camera is known, and for casters handed in before the world)
	OpaqueDone = OpaqueDone || (WorldCameraKnown && TraceMode != RhiTraceMode::SHADOW_ONLY && World_Redirect());
	if (!Marking || TraceMode == RhiTraceMode::SHADOW_ONLY || !World_Redirect()) {
		return;
	}
	if (SunValid) {
		Add_Kept_Casters();
	}
	End_Rendering();
	Marking = false;
	if (SunValid) {
		Render_Casters(true);
	}
	const bool occlusion = Rhi_Get_Enhancement(RhiEnhancement::AMBIENT_OCCLUSION);
	const bool weather = Weather_On_Ground();
	const bool reflections = Rhi_Get_Enhancement(RhiEnhancement::REFLECTIONS);
	const bool shadows = SunValid && Rhi_Get_Enhancement(RhiEnhancement::SUN_SHADOWS);		// or the maps are only for the fog
	if ((!shadows && !occlusion && !weather && !reflections) || !Create_Shading_Layouts() || !Create_Shadow_Maps(1) || !Prepare_Shading_Groups(occlusion)) {
		return;
	}
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}

	ShadingConstants c = {};
	const D3DMATRIX &v = WorldView;
	for (int row = 0; row < 3; ++row) {			// the inverse of a rotation and a shift
		for (int column = 0; column < 3; ++column) {
			c.CameraToWorld.m[row][column] = v.m[column][row];
		}
		c.CameraToWorld.m[3][row] = -(v._41 * v.m[row][0] + v._42 * v.m[row][1] + v._43 * v.m[row][2]);
	}
	c.CameraToWorld._44 = 1.0f;
	for (int i = 0; i < CASCADES; ++i) {
		c.Cascades[i] = CascadeFromWorld[i];
		c.Texels[i] = 2.0f * CascadeRadius[i] / float(MAP_SIZE);
		c.Sun[i] = SunDirection[i];
	}
	c.Sun[3] = shadows ? 1.0f : 0.0f;
	c.Texels[3] = std::max(ShadowDepth, 1.0f);
	const D3DMATRIX &p = WorldProjection;
	const float projection[4] = { p._11, p._22, p._34, p._43 };
	const float size[4] = { float(SceneColor.Width), float(SceneColor.Height), p._34 * p._33, occlusion ? OCCLUSION_STRENGTH : 0.0f };
	memcpy(c.Projection, projection, sizeof(projection));
	memcpy(c.Size, size, sizeof(size));
	c.Params[0] = OCCLUSION_RADIUS;
	c.Params[1] = CASCADE_FAR[CASCADES - 1];
	static const bool debug = getenv("OPENW3D_REFLECTION_DEBUG") != nullptr;		// 1: only what is mirrored
	c.Params[3] = debug ? 1.0f : 0.0f;
	wgpuQueueWriteBuffer(Queue, ShadingBuffer, 0, &c, sizeof(c));

	if (occlusion) {
		const WGPUTextureFormat format = Occlusion[0].Format;
		Shade(Occlusion[0], ShadingGroups[1], Get_Shading_Pipeline(OcclusionShader, "fragment_main", format, 1, false), nullptr);
		Shade(Occlusion[1], ShadingGroups[0], Get_Shading_Pipeline(OcclusionBlurXShader, "fragment_main", format, 1, false), nullptr);
		Shade(Occlusion[0], ShadingGroups[1], Get_Shading_Pipeline(OcclusionBlurYShader, "fragment_main", format, 1, false), nullptr);
	}
	if (shadows || occlusion) {
		Shade(SceneColor, ShadingGroups[0], Get_Shading_Pipeline(ApplyShader, "fragment_pixels", SceneColor.Format, SceneColor.Samples, true),
			SceneColor.Samples > 1 ? Get_Shading_Pipeline(ApplyShader, "fragment_samples", SceneColor.Format, SceneColor.Samples, true) : nullptr);
	}
	if (weather) {
		Draw_Weather_On_Ground();
	}
	if (reflections) {
		Draw_Reflections();
	}
}

} // namespace wgrhi
