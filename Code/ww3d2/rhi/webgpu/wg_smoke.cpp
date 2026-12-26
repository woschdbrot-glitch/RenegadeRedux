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
** WebGPU backend: lit smoke, the second half of RhiEnhancement::SOFT_PARTICLES (see wg_particles.cpp).
**
** Smoke and dust are drawn in the colours they were painted in, as bright in a shadow as in the sun. Here their corners
** are lit instead (wg_smoke_shader.h). The sun is only taken away where there are shadow maps to say so
** (RhiEnhancement::SUN_SHADOWS); lamps and flashes light smoke without them too. OPENW3D_PARTICLE_LIGHT=0 turns it off.
*/

#include "wg_device.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace wgrhi {

namespace {

const size_t MAX_LAMPS = 96, MAX_FLASHES = 48;		// together the size of the array in the shader
const float SPREAD = 0.3f;		// m
const float DEPTH_OFFSET = 0.05f;

struct SmokeConstants		// struct Smoke in wg_smoke_shader.h
{
	D3DMATRIX CameraToWorld, Cascades[Device::CASCADES];
	float Sky[4], Sun[4], Spread[4];
	uint32_t Count[4];
	Device::SmokeLight Lights[MAX_LAMPS + MAX_FLASHES];
};

bool To_Smoke_Light(const RhiLightSource &source, Device::SmokeLight &light)
{
	if (source.type == RhiLightSource::NONE || !(source.atten_end > source.atten_start)) {
		return false;
	}
	light = {};
	for (int i = 0; i < 3; ++i) {
		light.Position[i] = source.position[i];
		light.Color[i] = source.diffuse[i];
		light.Spot[i] = source.type == RhiLightSource::SPOT ? source.spot_direction[i] : 0.0f;
	}
	light.Position[3] = source.atten_start;
	light.Color[3] = source.atten_end;
	light.Spot[3] = source.type == RhiLightSource::SPOT ? source.spot_cos : -2.0f;
	return true;
}

} // namespace

void Device::SetSceneLights(UINT count, const RhiLightSource *lights)
{
	SmokeLamps.clear();
	if (!Rhi_Get_Enhancement(RhiEnhancement::SOFT_PARTICLES) && !Rhi_Get_Enhancement(RhiEnhancement::VOLUMETRIC_FOG)) {
		return;
	}
	SmokeLight light;
	for (UINT i = 0; i < count && lights != nullptr; ++i) {
		if (std::max(lights[i].diffuse[0], std::max(lights[i].diffuse[1], lights[i].diffuse[2])) >= 0.02f && To_Smoke_Light(lights[i], light)) {
			SmokeLamps.push_back(light);
		}
	}
}

void Device::SetDynamicLights(UINT count, const RhiLightSource *lights)
{
	SmokeFlashes.clear();
	SmokeLight light;
	for (UINT i = 0; i < count && lights != nullptr && SmokeFlashes.size() < MAX_FLASHES; ++i) {
		if (To_Smoke_Light(lights[i], light)) {
			SmokeFlashes.push_back(light);
		}
	}
}

// Call for draws that are particles. Smoke that fades by its alpha is lit; what adds light (fire) shines by itself.
bool Device::Prepare_Smoke(void)
{
	static const char *wanted = getenv("OPENW3D_PARTICLE_LIGHT");
	if ((wanted != nullptr && atoi(wanted) == 0) || Particle_Kind() != 1 || RenderStates[D3DRS_LIGHTING] != 0) {
		return false;
	}
	// The engine hands over particles and trails in camera space; rings, spheres and the like come with a camera.
	// (The Vulkan backend asks for vertices without normals, but particles have that field too, unused.)
	const D3DMATRIX &view = Transforms[D3DTS_VIEW];
	for (int row = 0; row < 4; ++row) {
		for (int column = 0; column < 4; ++column) {
			if (view.m[row][column] != (row == column ? 1.0f : 0.0f)) {
				return false;
			}
		}
	}
	if (SmokeReady) {
		return true;
	}
	if (!Create_Shading_Layouts() || !Create_Shadow_Maps(1)) {
		return false;
	}
	if (SmokeLayout == nullptr) {
		WGPUBindGroupLayoutEntry entries[4];
		for (uint32_t i = 0; i < 4; ++i) {
			entries[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
			entries[i].binding = i;
			entries[i].visibility = i == 0 ? WGPUShaderStage_Fragment : WGPUShaderStage_Vertex;
		}
		entries[0].texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
		entries[0].texture.viewDimension = WGPUTextureViewDimension_2D;
		entries[1].buffer.type = WGPUBufferBindingType_Uniform;
		entries[2].texture.sampleType = WGPUTextureSampleType_Depth;
		entries[2].texture.viewDimension = WGPUTextureViewDimension_2DArray;
		entries[3].sampler.type = WGPUSamplerBindingType_Comparison;
		WGPUBindGroupLayoutDescriptor group = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
		group.entryCount = 4;
		group.entries = entries;
		SmokeGroupLayout = wgpuDeviceCreateBindGroupLayout(Dev, &group);
		const WGPUBindGroupLayout layouts[3] = { ConstantsLayout, TexturesLayout, SmokeGroupLayout };
		WGPUPipelineLayoutDescriptor desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		desc.bindGroupLayoutCount = 3;
		desc.bindGroupLayouts = layouts;
		SmokeLayout = wgpuDeviceCreatePipelineLayout(Dev, &desc);
		SmokeBuffer = Create_Buffer(sizeof(SmokeConstants), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
	}
	if (SmokeGroup == nullptr) {
		WGPUBindGroupEntry entries[4];
		for (uint32_t i = 0; i < 4; ++i) {
			entries[i] = WGPU_BIND_GROUP_ENTRY_INIT;
			entries[i].binding = i;
		}
		entries[0].textureView = DepthCopy.View;
		entries[1].buffer = SmokeBuffer;
		entries[1].size = sizeof(SmokeConstants);
		entries[2].textureView = ShadowMapsView;
		entries[3].sampler = ShadowSampler;
		WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
		desc.layout = SmokeGroupLayout;
		desc.entryCount = 4;
		desc.entries = entries;
		SmokeGroup = wgpuDeviceCreateBindGroup(Dev, &desc);
	}

	static SmokeConstants c;
	c = {};
	const D3DMATRIX &v = WorldView;
	for (int row = 0; row < 3; ++row) {			// the inverse of a rotation and a shift
		for (int column = 0; column < 3; ++column) {
			c.CameraToWorld.m[row][column] = v.m[column][row];
		}
		c.CameraToWorld.m[3][row] = -(v._41 * v.m[row][0] + v._42 * v.m[row][1] + v._43 * v.m[row][2]);
	}
	c.CameraToWorld._44 = 1.0f;
	for (int i = 0; i < 3; ++i) {
		c.Sky[i] = float((WorldAmbient >> (16 - 8 * i)) & 0xFF) / 255.0f;
		c.Sun[i] = SunColor[i];
	}
	c.Sun[3] = WaterSun[3] <= 0.0f ? 0.0f : SunValid ? 2.0f : 1.0f;
	if (SunValid) {
		for (int i = 0; i < CASCADES; ++i) {
			c.Cascades[i] = CascadeFromWorld[i];
			c.Spread[i] = SPREAD * 0.5f / CascadeRadius[i];
		}
		c.Spread[3] = DEPTH_OFFSET / ShadowDepth;
	}
	// The lamps whose light comes closest to the camera.
	const float *eye = c.CameraToWorld.m[3];
	const size_t lamps = std::min(SmokeLamps.size(), MAX_LAMPS);
	auto distance = [eye](const SmokeLight &light) {
		const float x = light.Position[0] - eye[0], y = light.Position[1] - eye[1], z = light.Position[2] - eye[2];
		return std::sqrt(x * x + y * y + z * z) - light.Color[3];
	};
	if (lamps < SmokeLamps.size()) {
		std::nth_element(SmokeLamps.begin(), SmokeLamps.begin() + lamps, SmokeLamps.end(),
			[&distance](const SmokeLight &a, const SmokeLight &b) { return distance(a) < distance(b); });
	}
	std::copy_n(SmokeLamps.begin(), lamps, c.Lights);
	std::copy(SmokeFlashes.begin(), SmokeFlashes.end(), c.Lights + lamps);
	c.Count[0] = uint32_t(lamps);
	c.Count[1] = uint32_t(SmokeFlashes.size());
	wgpuQueueWriteBuffer(Queue, SmokeBuffer, 0, &c, sizeof(c));
	static const bool log = getenv("OPENW3D_PARTICLE_LOG") != nullptr;
	if (log && ++SmokeFrames % 60 == 1) {
		Log("smoke: sun %.0f (%.2f %.2f %.2f), sky %.2f %.2f %.2f, %u of %u lamps, %u flashes\n", c.Sun[3], c.Sun[0], c.Sun[1], c.Sun[2],
			c.Sky[0], c.Sky[1], c.Sky[2], unsigned(lamps), unsigned(SmokeLamps.size()), unsigned(SmokeFlashes.size()));
	}
	SmokeReady = true;
	return true;
}

// The shadow maps or the depth copy it reads are gone.
void Device::Forget_Smoke_Group(void)
{
	if (SmokeGroup != nullptr) {
		wgpuBindGroupRelease(SmokeGroup);
		SmokeGroup = nullptr;
	}
	SmokeReady = false;
}

void Device::Destroy_Smoke_Resources(void)
{
	Forget_Smoke_Group();
	if (SmokeLayout != nullptr) {
		wgpuPipelineLayoutRelease(SmokeLayout);
		wgpuBindGroupLayoutRelease(SmokeGroupLayout);
		Destroy_Buffer(SmokeBuffer);
		SmokeLayout = nullptr;
	}
}

} // namespace wgrhi
