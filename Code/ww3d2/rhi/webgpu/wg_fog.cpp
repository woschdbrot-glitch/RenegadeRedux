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
** WebGPU backend: fog that light shows up in (RhiEnhancement::VOLUMETRIC_FOG): shafts of sunlight, halos around lamps.
**
** When the 3D world is complete, two passes put a thin medium over it: one at half the size walks from the eye to what
** each pixel shows and adds up the light on the way (fragment_march), one puts that onto the picture. How thick the
** medium is and its colour come from the level's own fog, which stays as it is.
**
**  - What the sun reaches is in its shadow maps (wg_shadows.cpp), which are rendered for the fog too when the shadows
**    themselves are off.
**  - Lamps shine through walls in it, unlike with the Vulkan backend: there are no shadow maps for them.
*/

#include "wg_device.h"
#include "wg_fog_shader.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace wgrhi {

WGPUShaderModule Create_Module(WGPUDevice device, const char *code);		// wg_draw.cpp

namespace {

const size_t MAX_LAMPS = 1024;
const int COLUMNS = 16, ROWS = 9;	// the fields in the shader
const size_t LIST_BYTES = (COLUMNS * ROWS + 1 + COLUMNS * ROWS * MAX_LAMPS) * sizeof(uint32_t);
const float STRENGTH = 2.0f;		// the values of the Vulkan backend
const float DEPTH_OFFSET = 0.05f;

struct FogConstants		// struct Fog in wg_fog_shader.h
{
	D3DMATRIX CameraToWorld, Cascades[Device::CASCADES];
	float Projection[4], Size[4], Eye[4], Sun[4], SunColor[4], Color[4], Medium[4];
};

// Which of 'count' fields a ball covers along one axis of the picture: 'side' beside and 'ahead' in front of the camera,
// 'zoom' from the projection.
void Fields_Covered(float side, float ahead, float radius, float zoom, int count, int &first, int &last)
{
	first = 0;
	last = count - 1;
	const float distance = std::sqrt(side * side + ahead * ahead);
	if (distance <= radius) {
		return;
	}
	const float middle = std::atan2(side, ahead), half = std::asin(radius / distance), limit = 1.55f;
	auto field = [&](float angle) {
		const float place = (std::tan(std::min(std::max(angle, -limit), limit)) * zoom * 0.5f + 0.5f) * float(count);
		return int(std::floor(std::min(std::max(place, -1.0f), float(count))));
	};
	first = std::max(field(middle - half), 0);
	last = std::min(field(middle + half), count - 1);
}

} // namespace

bool Device::Create_Fog(void)
{
	const unsigned width = (SceneColor.Width + 1) / 2, height = (SceneColor.Height + 1) / 2;
	if (FogHalf.Texture == nullptr || FogHalf.Width != width || FogHalf.Height != height) {
		Forget_Fog_Groups();
		Destroy_Image(FogHalf);
		if (!Create_Image(FogHalf, WGPUTextureFormat_RGBA16Float, width, height, 1, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding)) {
			return false;
		}
	}
	if (FogModule == nullptr) {
		WGPUBindGroupLayoutEntry entries[7];
		for (uint32_t i = 0; i < 7; ++i) {
			entries[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
			entries[i].binding = i;
			entries[i].visibility = WGPUShaderStage_Fragment;
		}
		entries[0].buffer.type = WGPUBufferBindingType_Uniform;
		entries[1].texture.sampleType = entries[4].texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
		entries[1].texture.viewDimension = entries[4].texture.viewDimension = WGPUTextureViewDimension_2D;
		entries[2].texture.sampleType = WGPUTextureSampleType_Depth;
		entries[2].texture.viewDimension = WGPUTextureViewDimension_2DArray;
		entries[3].sampler.type = WGPUSamplerBindingType_Comparison;
		entries[5].buffer.type = entries[6].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
		WGPUBindGroupLayoutDescriptor group = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
		group.entryCount = 7;
		group.entries = entries;
		FogGroupLayout = wgpuDeviceCreateBindGroupLayout(Dev, &group);
		WGPUPipelineLayoutDescriptor desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		desc.bindGroupLayoutCount = 1;
		desc.bindGroupLayouts = &FogGroupLayout;
		FogLayout = wgpuDeviceCreatePipelineLayout(Dev, &desc);
		FogBuffer = Create_Buffer(sizeof(FogConstants), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
		FogLampBuffer = Create_Buffer(MAX_LAMPS * sizeof(SmokeLight), WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
		FogListBuffer = Create_Buffer(LIST_BYTES, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
		FogModule = Create_Module(Dev, FogShader);
	}
	for (int apply = 0; apply < 2; ++apply) {
		if (FogGroups[apply] != nullptr) {
			continue;
		}
		WGPUBindGroupEntry entries[7];
		for (uint32_t i = 0; i < 7; ++i) {
			entries[i] = WGPU_BIND_GROUP_ENTRY_INIT;
			entries[i].binding = i;
		}
		entries[0].buffer = FogBuffer;
		entries[0].size = sizeof(FogConstants);
		entries[1].textureView = DepthCopy.View;
		entries[2].textureView = ShadowMapsView;
		entries[3].sampler = ShadowSampler;
		entries[4].textureView = apply != 0 ? FogHalf.View : Dummy.View;
		WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		desc.layout = FogGroupLayout;
		entries[5].buffer = FogLampBuffer;
		entries[5].size = MAX_LAMPS * sizeof(SmokeLight);
		entries[6].buffer = FogListBuffer;
		entries[6].size = LIST_BYTES;
		desc.entryCount = 7;
		desc.entries = entries;
		FogGroups[apply] = wgpuDeviceCreateBindGroup(Dev, &desc);
	}
	return true;
}

WGPURenderPipeline Device::Get_Fog_Pipeline(bool apply)
{
	const uint64_t key = apply ? uint64_t(SceneColor.Format) << 8 | SceneColor.Samples : 0;
	WGPURenderPipeline &pipeline = FogPipelines[key];
	if (pipeline != nullptr) {
		return pipeline;
	}
	WGPUBlendState blending = WGPU_BLEND_STATE_INIT;
	blending.color.operation = blending.alpha.operation = WGPUBlendOperation_Add;
	blending.color.srcFactor = WGPUBlendFactor_One;
	blending.color.dstFactor = WGPUBlendFactor_SrcAlpha;
	blending.alpha.srcFactor = WGPUBlendFactor_Zero;
	blending.alpha.dstFactor = WGPUBlendFactor_One;
	WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
	target.format = apply ? SceneColor.Format : FogHalf.Format;
	target.blend = apply ? &blending : nullptr;
	target.writeMask = WGPUColorWriteMask_All;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = FogModule;
	fragment.entryPoint = { apply ? "fragment_apply" : "fragment_march", WGPU_STRLEN };
	fragment.targetCount = 1;
	fragment.targets = &target;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = FogLayout;
	desc.vertex.module = FogModule;
	desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
	desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	desc.primitive.cullMode = WGPUCullMode_None;
	desc.multisample.count = apply ? SceneColor.Samples : 1;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.fragment = &fragment;
	pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	return pipeline;
}

// The world is complete and still in SceneColor.
void Device::Draw_Fog(void)
{
	if (!Rhi_Get_Enhancement(RhiEnhancement::VOLUMETRIC_FOG) || !InScene || !WorldCameraKnown || DepthCopy.Texture == nullptr ||
		!Create_Shading_Layouts() || !Create_Shadow_Maps(1) || !Copy_Scene_Depth() || !Create_Fog()) {
		return;
	}
	FogConstants c = {};
	const D3DMATRIX &v = WorldView, &p = WorldProjection;
	for (int row = 0; row < 3; ++row) {			// the inverse of a rotation and a shift
		for (int column = 0; column < 3; ++column) {
			c.CameraToWorld.m[row][column] = v.m[column][row];
		}
		c.Eye[row] = c.CameraToWorld.m[3][row] = -(v._41 * v.m[row][0] + v._42 * v.m[row][1] + v._43 * v.m[row][2]);
	}
	c.CameraToWorld._44 = 1.0f;
	const float projection[4] = { p._11, p._22, p._34, p._43 };
	memcpy(c.Projection, projection, sizeof(projection));
	c.Size[0] = float(SceneColor.Width);
	c.Size[1] = float(SceneColor.Height);
	c.Size[2] = p._34 * p._33;
	c.Size[3] = SceneColor.Format == WGPUTextureFormat_RGBA16Float ? 0.0f : 1.0f / 255.0f;
	const float clouds = GetSunThroughClouds(c.Eye);
	for (int i = 0; i < 3; ++i) {
		c.Sun[i] = WaterSun[i];
		c.SunColor[i] = SunColor[i] * clouds;
	}
	c.Sun[3] = SunValid ? 1.0f : 0.0f;
	if (SunValid) {
		for (int i = 0; i < CASCADES; ++i) {
			c.Cascades[i] = CascadeFromWorld[i];
		}
		c.Eye[3] = DEPTH_OFFSET / ShadowDepth;
	}
	// Thin: at the end of the level's fog about half of the picture is left, so that one still does most of the fading.
	if (LevelFogValid && LevelFogEnd > LevelFogStart && LevelFogEnd > 1.0f) {
		c.Medium[0] = std::min(std::max(0.6f / LevelFogEnd, 0.0005f), 0.2f);
		c.Medium[2] = std::min(LevelFogEnd, 500.0f);
		for (int i = 0; i < 3; ++i) {
			c.Color[i] = float((LevelFogColor >> (16 - 8 * i)) & 0xFF) / 255.0f;
		}
		c.Color[3] = 0.299f * c.Color[0] + 0.587f * c.Color[1] + 0.114f * c.Color[2] > 0.02f ? 1.0f : 0.0f;
	} else {
		c.Medium[0] = 0.006f;
		c.Medium[2] = 250.0f;
	}
	c.Medium[1] = STRENGTH;
	const int quality = Rhi_Get_Volumetric_Fog_Quality();
	c.Medium[3] = quality <= 1 ? 8.0f : quality == 2 ? 16.0f : 32.0f;

	// The lamps whose light is in the picture, the closest first.
	const float side[2] = { 1.0f / std::sqrt(p._11 * p._11 + 1.0f), 1.0f / std::sqrt(p._22 * p._22 + 1.0f) };
	std::vector<std::pair<float, const SmokeLight *>> &seen = FogLamps;
	seen.clear();
	for (const std::vector<SmokeLight> *lights : { &SmokeFlashes, &SmokeLamps }) {
		for (const SmokeLight &light : *lights) {
			const float *w = light.Position, reach = light.Color[3];
			const float x = w[0] * v._11 + w[1] * v._21 + w[2] * v._31 + v._41, y = w[0] * v._12 + w[1] * v._22 + w[2] * v._32 + v._42;
			const float z = (w[0] * v._13 + w[1] * v._23 + w[2] * v._33 + v._43) * p._34;
			if (z > -reach && z - reach < c.Medium[2] && (std::fabs(x) * p._11 - z) * side[0] < reach && (std::fabs(y) * p._22 - z) * side[1] < reach) {
				seen.emplace_back(std::sqrt(x * x + y * y + z * z) - reach, &light);
			}
		}
	}
	const size_t count = std::min(seen.size(), MAX_LAMPS);
	std::partial_sort(seen.begin(), seen.begin() + count, seen.end());
	std::vector<SmokeLight> &lamps = FogVisible;
	lamps.clear();
	std::vector<uint32_t> &lists = FogLists;
	lists.assign(COLUMNS * ROWS + 1, 0);
	FogAreas.resize(count);
	for (size_t i = 0; i < count; ++i) {
		const SmokeLight &light = *seen[i].second;
		lamps.push_back(light);
		const float *w = light.Position;
		const float x = w[0] * v._11 + w[1] * v._21 + w[2] * v._31 + v._41, y = w[0] * v._12 + w[1] * v._22 + w[2] * v._32 + v._42;
		const float z = (w[0] * v._13 + w[1] * v._23 + w[2] * v._33 + v._43) * p._34;
		std::array<int, 4> &area = FogAreas[i];
		Fields_Covered(x, z, light.Color[3], p._11, COLUMNS, area[0], area[1]);
		Fields_Covered(-y, z, light.Color[3], p._22, ROWS, area[2], area[3]);
	}
	for (int row = 0; row < ROWS; ++row) {
		for (int column = 0; column < COLUMNS; ++column) {
			lists[row * COLUMNS + column] = uint32_t(lists.size());
			for (size_t i = 0; i < count; ++i) {
				const std::array<int, 4> &area = FogAreas[i];
				if (column >= area[0] && column <= area[1] && row >= area[2] && row <= area[3]) {
					lists.push_back(uint32_t(i));
				}
			}
		}
	}
	lists[COLUMNS * ROWS] = uint32_t(lists.size());
	if (count != 0) {
		wgpuQueueWriteBuffer(Queue, FogLampBuffer, 0, lamps.data(), count * sizeof(SmokeLight));
	}
	wgpuQueueWriteBuffer(Queue, FogListBuffer, 0, lists.data(), lists.size() * sizeof(uint32_t));
	wgpuQueueWriteBuffer(Queue, FogBuffer, 0, &c, sizeof(c));
	static const bool log = getenv("OPENW3D_FOG_LOG") != nullptr;
	if (log && ++FogFrames % 60 == 1) {
		Log("fog: density %.4f to %.0f m, colour %.2f %.2f %.2f (%.0f), sun %.0f (%.2f %.2f %.2f), %u of %u lamps, %.1f per field\n", c.Medium[0], c.Medium[2], c.Color[0], c.Color[1],
			c.Color[2], c.Color[3], c.Sun[3], c.SunColor[0], c.SunColor[1], c.SunColor[2], unsigned(count), unsigned(SmokeLamps.size() + SmokeFlashes.size()),
			float(lists.size() - COLUMNS * ROWS - 1) / float(COLUMNS * ROWS));
	}

	End_Rendering();
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	Shade(FogHalf, FogGroups[0], Get_Fog_Pipeline(false), nullptr);
	Shade(SceneColor, FogGroups[1], Get_Fog_Pipeline(true), nullptr);
}

// The shadow maps or the depth copy they read are gone.
void Device::Forget_Fog_Groups(void)
{
	for (WGPUBindGroup &group : FogGroups) {
		if (group != nullptr) {
			wgpuBindGroupRelease(group);
			group = nullptr;
		}
	}
}

void Device::Destroy_Fog(void)
{
	Forget_Fog_Groups();
	Destroy_Image(FogHalf);
	for (auto &item : FogPipelines) wgpuRenderPipelineRelease(item.second);
	FogPipelines.clear();
	if (FogModule != nullptr) {
		wgpuShaderModuleRelease(FogModule);
		wgpuPipelineLayoutRelease(FogLayout);
		wgpuBindGroupLayoutRelease(FogGroupLayout);
		Destroy_Buffer(FogBuffer);
		Destroy_Buffer(FogLampBuffer);
		Destroy_Buffer(FogListBuffer);
		FogModule = nullptr;
	}
}

} // namespace wgrhi
