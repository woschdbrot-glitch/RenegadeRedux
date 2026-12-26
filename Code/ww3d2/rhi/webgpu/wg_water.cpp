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
** WebGPU backend: water (RhiEnhancement::WATER).
**
** Water surfaces are known by the names of their textures. Opaque ones hide the bottom, so they are held back until the
** rest of the opaque world is drawn and shaded (Defer_Water, Draw_Waiting_Water). Then the picture and its depth are
** copied, and fragment_water (wg_water_shader.h) draws the surfaces from these: waves, the bottom seen through them, what
** they mirror, foam at the shore and the sun's glint. The see-through ones come later anyway and are drawn in their turn.
** The game lays several textures over one surface; the painted reflection among them is left out.
** Waterfalls and creeks stay as in the original.
*/

#include "wg_device.h"

#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace wgrhi {

namespace {

const float CLARITY = 4.0f;		// m

struct WaterConstants		// struct Water in wg_water_shader.h
{
	D3DMATRIX ToWorld, ViewProjection;
	float Eye[4], Sun[4], SunColor[4], Depth[4];
};

} // namespace

bool Device::Is_Water(void) const
{
	return Rhi_Get_Enhancement(RhiEnhancement::WATER) && SceneBehind.Texture != nullptr && WorldCameraKnown && World_Redirect() && DepthStencil != nullptr && TraceMode == RhiTraceMode::NORMAL &&
		RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		static_cast<Texture *>(Textures[0])->Water && (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZ &&
		memcmp(&Transforms[D3DTS_PROJECTION], &WorldProjection, sizeof(D3DMATRIX)) == 0 &&
		memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) == 0;
}

// Exchanges the state of the device with that of a waiting draw.
void Device::Swap_State(WaterDraw &draw)
{
	std::swap(Transforms[D3DTS_WORLD], draw.World);
	std::swap(Transforms[D3DTS_VIEW], draw.View);
	std::swap(Transforms[D3DTS_PROJECTION], draw.Projection);
	std::swap(Transforms[D3DTS_TEXTURE0], draw.TextureTransforms[0]);
	std::swap(Transforms[D3DTS_TEXTURE1], draw.TextureTransforms[1]);
	std::swap(RenderStates, draw.RenderStates);
	for (int stage = 0; stage < 2; ++stage) {
		std::swap(StageStates[stage], draw.StageStates[stage]);
		std::swap(SamplerStates[stage], draw.SamplerStates[stage]);
		std::swap(Textures[stage], draw.Textures[stage]);
	}
	std::swap(Material, draw.Material);
	std::swap(Lights, draw.Lights);
	std::swap(LightEnabled, draw.LightEnabled);
	std::swap(Stream, draw.Stream);
	std::swap(Indices, draw.Indices);
	std::swap(StreamOffset, draw.StreamOffset);
	std::swap(StreamStride, draw.StreamStride);
	std::swap(FVF, draw.FVF);
	std::swap(DrawLighting, draw.Lighting);
	std::swap(Viewport, draw.Viewport);
}

void Device::Defer_Water(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count)
{
	WaitingWater.emplace_back();
	WaterDraw &draw = WaitingWater.back();
	draw.World = Transforms[D3DTS_WORLD];
	draw.View = Transforms[D3DTS_VIEW];
	draw.Projection = Transforms[D3DTS_PROJECTION];
	draw.TextureTransforms[0] = Transforms[D3DTS_TEXTURE0];
	draw.TextureTransforms[1] = Transforms[D3DTS_TEXTURE1];
	memcpy(draw.RenderStates, RenderStates, sizeof(RenderStates));
	memcpy(draw.StageStates, StageStates, sizeof(draw.StageStates));
	memcpy(draw.SamplerStates, SamplerStates, sizeof(draw.SamplerStates));
	draw.Material = Material;
	memcpy(draw.Lights, Lights, sizeof(Lights));
	memcpy(draw.LightEnabled, LightEnabled, sizeof(LightEnabled));
	for (int stage = 0; stage < 2; ++stage) {
		draw.Textures[stage] = Textures[stage];
		if (Textures[stage] != nullptr) {
			Textures[stage]->AddRef();
		}
	}
	draw.Stream = Stream;
	draw.Indices = Indices;
	Stream->AddRef();
	Indices->AddRef();
	draw.StreamOffset = StreamOffset;
	draw.StreamStride = StreamStride;
	draw.FVF = FVF;
	draw.Lighting = DrawLighting;
	draw.Viewport = Viewport;
	draw.Type = type;
	draw.BaseVertex = base_vertex;
	draw.MinIndex = min_index;
	draw.NumVertices = num_vertices;
	draw.StartIndex = start_index;
	draw.PrimCount = prim_count;
}

void Device::Drop_Waiting_Water(void)
{
	for (WaterDraw &draw : WaitingWater) {
		for (RhiBaseTexture *texture : draw.Textures) {
			if (texture != nullptr) {
				texture->Release();
			}
		}
		draw.Stream->Release();
		draw.Indices->Release();
	}
	WaitingWater.clear();
}

void Device::Draw_Waiting_Water(void)
{
	if (WaitingWater.empty()) {
		return;
	}
	for (WaterDraw &draw : WaitingWater) {
		Swap_State(draw);
		DrawIndexedPrimitive(draw.Type, draw.BaseVertex, draw.MinIndex, draw.NumVertices, draw.StartIndex, draw.PrimCount);
		Swap_State(draw);
	}
	Drop_Waiting_Water();
	DepthCopyReady = false;		// the particles fade out in front of the water too
}

// Copies the picture and its depth, once per frame, and tells the shader about camera, sun and time.
// 'picture': false if only the depth is of interest (wg_weather.cpp).
bool Device::Prepare_Water(bool picture)
{
	if (WaterReady) {
		return true;
	}
	if (!Copy_Scene_Depth()) {
		return false;
	}
	End_Rendering();
	if (!picture) {
		// (the copy has something old in it)
	} else if (SceneColor.Samples > 1) {
		Resolve_Scene(SceneBehind, true);
	} else {
		Blit(SceneBehind.AttachmentView, SceneBehind.Format, SceneBehind.Width, SceneBehind.Height, nullptr, SceneColor, nullptr, false, false);
	}
	if (WaterLayout == nullptr) {
		WGPUBindGroupLayoutEntry entries[4];
		for (uint32_t i = 0; i < 4; ++i) {
			entries[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
			entries[i].binding = i;
			entries[i].visibility = WGPUShaderStage_Fragment;
		}
		entries[0].texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
		entries[0].texture.viewDimension = WGPUTextureViewDimension_2D;
		entries[1].texture.sampleType = WGPUTextureSampleType_Float;
		entries[1].texture.viewDimension = WGPUTextureViewDimension_2D;
		entries[2].buffer.type = WGPUBufferBindingType_Uniform;
		entries[3].sampler.type = WGPUSamplerBindingType_Filtering;
		WGPUBindGroupLayoutDescriptor group_layout = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
		group_layout.entryCount = 4;
		group_layout.entries = entries;
		WaterGroupLayout = wgpuDeviceCreateBindGroupLayout(Dev, &group_layout);
		const WGPUBindGroupLayout layouts[3] = { ConstantsLayout, TexturesLayout, WaterGroupLayout };
		WGPUPipelineLayoutDescriptor layout = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		layout.bindGroupLayoutCount = 3;
		layout.bindGroupLayouts = layouts;
		WaterLayout = wgpuDeviceCreatePipelineLayout(Dev, &layout);
		WaterBuffer = Create_Buffer(sizeof(WaterConstants), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
	}
	if (WaterGroup == nullptr) {
		WGPUBindGroupEntry entries[4];
		for (uint32_t i = 0; i < 4; ++i) {
			entries[i] = WGPU_BIND_GROUP_ENTRY_INIT;
			entries[i].binding = i;
		}
		entries[0].textureView = DepthCopy.View;
		entries[1].textureView = SceneBehind.View;
		entries[2].buffer = WaterBuffer;
		entries[2].size = sizeof(WaterConstants);
		entries[3].sampler = Get_Clamp_Sampler(true);
		WGPUBindGroupDescriptor group = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		group.layout = WaterGroupLayout;
		group.entryCount = 4;
		group.entries = entries;
		WaterGroup = wgpuDeviceCreateBindGroup(Dev, &group);
	}
	WaterConstants c = {};
	const D3DMATRIX &v = WorldView, &p = WorldProjection;
	for (int row = 0; row < 3; ++row) {			// the inverse of a rotation and a shift
		for (int column = 0; column < 3; ++column) {
			c.ToWorld.m[row][column] = v.m[column][row];
		}
		c.ToWorld.m[3][row] = c.Eye[row] = -(v._41 * v.m[row][0] + v._42 * v.m[row][1] + v._43 * v.m[row][2]);
	}
	c.ToWorld._44 = 1.0f;
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 4; ++j) {
			for (int k = 0; k < 4; ++k) {
				c.ViewProjection.m[i][j] += v.m[i][k] * p.m[k][j];
			}
		}
	}
	c.Eye[3] = float(std::fmod(emscripten_get_now() / 1000.0, 3600.0));
	memcpy(c.Sun, WaterSun, sizeof(c.Sun));
	memcpy(c.SunColor, SunColor, sizeof(SunColor));
	c.SunColor[3] = CLARITY;
	c.Depth[0] = p._33 * p._34;
	c.Depth[1] = p._43;
	wgpuQueueWriteBuffer(Queue, WaterBuffer, 0, &c, sizeof(c));
	const bool ready = WaterGroup != nullptr && WaterLayout != nullptr;
	WaterReady = ready && picture;
	return ready;
}

void Device::Destroy_Water_Targets(void)
{
	Destroy_Image(SceneBehind);
	if (WaterGroup != nullptr) {
		wgpuBindGroupRelease(WaterGroup);
		WaterGroup = nullptr;
	}
}

void Device::Destroy_Water_Resources(void)
{
	Drop_Waiting_Water();
	Destroy_Water_Targets();
	if (WaterLayout != nullptr) {
		wgpuPipelineLayoutRelease(WaterLayout);
		wgpuBindGroupLayoutRelease(WaterGroupLayout);
		Destroy_Buffer(WaterBuffer);
		WaterLayout = nullptr;
	}
}

} // namespace wgrhi
