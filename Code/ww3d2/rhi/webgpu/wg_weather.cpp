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
** WebGPU backend: sky and weather (RhiEnhancement::WEATHER). What the Vulkan backend does with ray tracing
** (../vulkan/vk_weather.cpp), without it.
**
**  - Clouds: of the engine's two scrolling pictures ("CloudLayer.tga") the first is left out, the second is drawn with
**    fragment_clouds (wg_weather_shader.h). The sun's disc and its glare get weaker behind them.
**  - Their shadows and wet ground: a pass over the opaque world after its shading (Draw_Weather_On_Ground). SceneMarks
**    tells what kind of surface a pixel is.
**  - Roofs: the game measures with its collision rays what lies highest in each cell around the camera
**    (Combat/skyweather.cpp). Below that no rain falls, and clouds take no sun away. Farther away all is open.
**  - Puddles mirror what is in the picture, like the water does (SceneBehindShader).
** How wet it is, how cloudy and the wind come from the game (SetWeather).
*/

#include "wg_device.h"
#include "wg_shadow_shaders.h"
#include "wg_water_shader.h"
#include "wg_weather_shader.h"

#include <emscripten/html5.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <string>

namespace wgrhi {

namespace {

const unsigned NOISE = 512;				// CloudShader
const unsigned COARSE = 128;			// the copy for the CPU
const size_t MAX_WATER_BOXES = 16;
const float SHADOW_STRENGTH = 0.62f;
const size_t SHELTER_BYTES = size_t(RhiWeather::SHELTER_SIZE) * RhiWeather::SHELTER_SIZE * sizeof(float);

struct WeatherConstants		// struct Weather in wg_weather_shader.h
{
	D3DMATRIX ToWorld;
	float Cloud[4], Air[4], Warm[4], Cold[4], Horizon[4], Sky[4], Sun[4], SunColor[4], Wet[4];
	int32_t Shelter[4];
	float WaterBoxes[MAX_WATER_BOXES][4];		// from x, y to x, y
	float WaterTops[MAX_WATER_BOXES][4];		// x: height
};

// The noise is that of the Vulkan backend.
uint32_t Mix(uint32_t x)
{
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

uint32_t Cell(int x, int y, int period, uint32_t seed)
{
	x = ((x % period) + period) % period;
	y = ((y % period) + period) % period;
	return Mix(uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ seed * 83492791u);
}

// Gradient noise over the unit square with 'px' x 'py' cells, tiling.
float Gradient(float u, float v, int px, int py, uint32_t seed)
{
	const float x = u * float(px), y = v * float(py);
	const int cx = int(std::floor(x)), cy = int(std::floor(y));
	const float fx = x - float(cx), fy = y - float(cy);
	const float sx = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f), sy = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
	float corner[4];
	for (int k = 0; k < 4; ++k) {
		const int ix = k & 1, iy = k >> 1;
		const int wx = (((cx + ix) % px) + px) % px, wy = (((cy + iy) % py) + py) % py;
		const uint32_t h = Mix(uint32_t(wx) * 73856093u ^ uint32_t(wy) * 19349663u ^ seed * 83492791u);
		const float angle = float(h & 0xFFFF) * (6.2831853f / 65536.0f);
		corner[k] = std::cos(angle) * (fx - float(ix)) + std::sin(angle) * (fy - float(iy));
	}
	const float a = corner[0] + (corner[1] - corner[0]) * sx, b = corner[2] + (corner[3] - corner[2]) * sx;
	return a + (b - a) * sy;
}

// 1 at scattered points, falling to 0 between them: round billows.
float Billow(float u, float v, int period, uint32_t seed)
{
	const float x = u * float(period), y = v * float(period);
	const int cx = int(std::floor(x)), cy = int(std::floor(y));
	float nearest = 4.0f;
	for (int j = -1; j <= 1; ++j) {
		for (int i = -1; i <= 1; ++i) {
			const uint32_t h = Cell(cx + i, cy + j, period, seed);
			const float dx = float(cx + i) + float(h & 0xFFFF) / 65536.0f - x, dy = float(cy + j) + float(h >> 16) / 65536.0f - y;
			nearest = std::min(nearest, dx * dx + dy * dy);
		}
	}
	return std::max(1.0f - nearest, 0.0f);
}

// Spreads the values evenly over 0..1, so that a share of them can be picked by a threshold.
void Spread(std::vector<float> &values)
{
	std::vector<uint32_t> order(values.size());
	std::iota(order.begin(), order.end(), 0u);
	std::sort(order.begin(), order.end(), [&values](uint32_t a, uint32_t b) { return values[a] < values[b]; });
	const float scale = 1.0f / float(values.size() - 1);
	for (size_t i = 0; i < order.size(); ++i) {
		values[order[i]] = float(i) * scale;
	}
}

std::vector<uint8_t> Make_Noise(void)	// R, G, B, A per texel
{
	std::vector<float> channel[4];
	for (std::vector<float> &c : channel) {
		c.resize(NOISE * NOISE);
	}
	for (unsigned y = 0; y < NOISE; ++y) {
		for (unsigned x = 0; x < NOISE; ++x) {
			const float u = (float(x) + 0.5f) / float(NOISE), v = (float(y) + 0.5f) / float(NOISE);
			const size_t i = size_t(y) * NOISE + x;
			float broad = 0.0f, amount = 1.0f;
			for (int octave = 0, period = 4; octave < 6; ++octave, period *= 2, amount *= 0.52f) {
				broad += Gradient(u, v, period, period, 11u + uint32_t(octave)) * amount;
			}
			channel[0][i] = broad;
			channel[1][i] = Billow(u, v, 10, 31u) * 0.58f + Billow(u, v, 23, 37u) * 0.28f + Billow(u, v, 51, 41u) * 0.14f;
			// Streaks: bent by a broad noise, much finer across than along.
			const float bend = Gradient(u, v, 3, 3, 53u) * 0.10f + Gradient(u, v, 7, 7, 59u) * 0.035f;
			float streak = Gradient(u, v, 4, 4, 61u) * 1.1f;
			amount = 0.8f;
			for (int octave = 0, period = 7; octave < 5; ++octave, period *= 2, amount *= 0.62f) {
				streak += Gradient(u + bend * 0.4f, v + bend, std::max(period / 4, 1), period, 67u + uint32_t(octave)) * amount;
			}
			channel[2][i] = streak;
			channel[3][i] = Gradient(u, v, 12, 12, 83u) + Gradient(u, v, 25, 25, 89u) * 0.6f + Gradient(u, v, 51, 51, 97u) * 0.36f + Gradient(u, v, 103, 103, 101u) * 0.2f;
		}
	}
	std::vector<uint8_t> texels(size_t(NOISE) * NOISE * 4);
	for (int c = 0; c < 4; ++c) {
		Spread(channel[c]);
		for (size_t i = 0; i < channel[c].size(); ++i) {
			texels[i * 4 + size_t(c)] = uint8_t(channel[c][i] * 255.0f + 0.5f);
		}
	}
	return texels;
}


float Luma(const float *c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }

float Ramp_Between(float low, float high, float x)
{
	const float t = std::min(std::max((x - low) / (high - low), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

} // namespace

// 1: clouds, 2: wet ground, 4: where roofs are, also without rain.
int Device::WantsWeather(void) const
{
	return Rhi_Get_Enhancement(RhiEnhancement::WEATHER) && !WeatherFailed ? 1 | 2 | 4 : 0;
}

void Device::SetWeather(const RhiWeather &weather)
{
	Weather = weather;
	// Gloomy levels with a good deal of cloud are overcast: no bright gaps.
	Weather.cloud_cover += (1.0f - weather.cloud_cover) * 0.95f * std::min(std::max(weather.cloud_gloom, 0.0f), 1.0f) * Ramp_Between(0.3f, 0.7f, weather.cloud_cover);
	WeatherValid = Create_Weather();
	WeatherFailed = !WeatherValid;
}

bool Device::Create_Weather(void)
{
	if (CloudGroup != nullptr) {
		return true;
	}
	unsigned levels = 1;
	while ((NOISE >> levels) != 0) {
		++levels;
	}
	if (!Create_Image(CloudNoise, WGPUTextureFormat_RGBA8Unorm, NOISE, NOISE, levels, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst)) {
		return false;
	}
	std::vector<uint8_t> texels = Make_Noise();
	for (unsigned level = 0, size = NOISE; level < levels; ++level, size /= 2) {
		WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
		destination.texture = CloudNoise.Texture;
		destination.mipLevel = level;
		WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
		layout.bytesPerRow = size * 4;
		layout.rowsPerImage = size;
		const WGPUExtent3D extent = { size, size, 1 };
		wgpuQueueWriteTexture(Queue, &destination, texels.data(), texels.size(), &layout, &extent);
		if (size == COARSE) {
			CloudCoarse = texels;
		}
		const unsigned half = size / 2;
		std::vector<uint8_t> smaller(size_t(half) * half * 4);
		for (size_t i = 0; i < smaller.size(); ++i) {
			const size_t x = (i / 4) % half, y = (i / 4) / half, c = i % 4;
			const uint8_t *from = texels.data() + (y * 2 * size + x * 2) * 4 + c;
			smaller[i] = uint8_t((from[0] + from[4] + from[size * 4] + from[size * 4 + 4] + 2) / 4);
		}
		texels.swap(smaller);
	}

	WGPUBindGroupLayoutEntry entries[4];
	for (uint32_t i = 0; i < 4; ++i) {
		entries[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
		entries[i].binding = i;
		entries[i].visibility = WGPUShaderStage_Fragment;
	}
	entries[0].buffer.type = WGPUBufferBindingType_Uniform;
	entries[1].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
	entries[2].texture.sampleType = WGPUTextureSampleType_Float;
	entries[2].texture.viewDimension = WGPUTextureViewDimension_2D;
	entries[3].sampler.type = WGPUSamplerBindingType_Filtering;
	WGPUBindGroupLayoutDescriptor group_layout = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
	group_layout.entryCount = 4;
	group_layout.entries = entries;
	CloudGroupLayout = wgpuDeviceCreateBindGroupLayout(Dev, &group_layout);
	const WGPUBindGroupLayout layouts[3] = { ConstantsLayout, TexturesLayout, CloudGroupLayout };
	WGPUPipelineLayoutDescriptor layout = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
	layout.bindGroupLayoutCount = 3;
	layout.bindGroupLayouts = layouts;
	CloudLayout = wgpuDeviceCreatePipelineLayout(Dev, &layout);

	WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
	sampler.addressModeU = sampler.addressModeV = WGPUAddressMode_Repeat;
	sampler.magFilter = sampler.minFilter = WGPUFilterMode_Linear;
	sampler.mipmapFilter = WGPUMipmapFilterMode_Linear;
	sampler.maxAnisotropy = 1;
	CloudSampler = wgpuDeviceCreateSampler(Dev, &sampler);
	WeatherBuffer = Create_Buffer(sizeof(WeatherConstants), WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
	ShelterBuffer = Create_Buffer(SHELTER_BYTES, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
	WGPUBindGroupEntry bound[4];
	for (uint32_t i = 0; i < 4; ++i) {
		bound[i] = WGPU_BIND_GROUP_ENTRY_INIT;
		bound[i].binding = i;
	}
	bound[0].buffer = WeatherBuffer;
	bound[0].size = sizeof(WeatherConstants);
	bound[1].buffer = ShelterBuffer;
	bound[1].size = SHELTER_BYTES;
	bound[2].textureView = CloudNoise.View;
	bound[3].sampler = CloudSampler;
	WGPUBindGroupDescriptor group = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
	group.layout = CloudGroupLayout;
	group.entryCount = 4;
	group.entries = bound;
	CloudGroup = wgpuDeviceCreateBindGroup(Dev, &group);
	return CloudGroup != nullptr;
}

void Device::Destroy_Weather(void)
{
	Destroy_Image(CloudNoise);
	for (auto &item : GroundPipelines) wgpuRenderPipelineRelease(item.second);
	GroundPipelines.clear();
	for (int several = 0; several < 2; ++several) {
		if (GroundModules[several] != nullptr) wgpuShaderModuleRelease(GroundModules[several]);
		if (GroundLayouts[several] != nullptr) wgpuPipelineLayoutRelease(GroundLayouts[several]);
		GroundModules[several] = nullptr;
		GroundLayouts[several] = nullptr;
	}
	if (CloudGroup != nullptr) {
		wgpuBindGroupRelease(CloudGroup);
		wgpuPipelineLayoutRelease(CloudLayout);
		wgpuBindGroupLayoutRelease(CloudGroupLayout);
		wgpuSamplerRelease(CloudSampler);
		Destroy_Buffer(WeatherBuffer);
		Destroy_Buffer(ShelterBuffer);
		CloudGroup = nullptr;
	}
	WeatherValid = false;
}

// How much of the sun the clouds leave at 'eye' (nullptr: where the sky was last seen from), 0..1: the field of CloudShader.
float Device::GetSunThroughClouds(const float *eye) const
{
	if (!Rhi_Get_Enhancement(RhiEnhancement::WEATHER) || !WeatherValid || CloudCoarse.empty() || WaterSun[3] == 0.0f || Weather.cloud_cover <= 0.001f) {
		return 1.0f;
	}
	if (eye == nullptr) {
		eye = WeatherEye;
	}
	auto noise = [this](float x, float y, float tile, int channel) {
		const float u = x / tile * float(COARSE) - 0.5f, v = y / tile * float(COARSE) - 0.5f;
		const int cx = int(std::floor(u)), cy = int(std::floor(v));
		const float fx = u - float(cx), fy = v - float(cy);
		auto at = [this, channel](int px, int py) {
			return float(CloudCoarse[(size_t(py & int(COARSE - 1)) * COARSE + size_t(px & int(COARSE - 1))) * 4 + size_t(channel)]) / 255.0f;
		};
		const float a = at(cx, cy) + (at(cx + 1, cy) - at(cx, cy)) * fx, b = at(cx, cy + 1) + (at(cx + 1, cy + 1) - at(cx, cy + 1)) * fx;
		return a + (b - a) * fy;
	};
	const float z = std::max(WaterSun[2], 0.35f), up = std::max(420.0f - eye[2], 120.0f);
	const float x = eye[0] + WaterSun[0] / z * up - Weather.cloud_offset[0], y = eye[1] + WaterSun[1] / z * up - Weather.cloud_offset[1];
	const float t = Weather.cloud_time;
	const float s = noise(x, y, 1700.0f, 0) * 0.6f + noise(0.8f * x + 0.6f * y, 0.8f * y - 0.6f * x + t * 1.3f, 1070.0f, 0) * 0.4f;
	const float field = s * s * (3.0f - 2.0f * s) +
		(noise(0.28f * x - 0.96f * y + t * 0.9f, 0.96f * x + 0.28f * y, 610.0f, 1) - 0.5f) * 0.36f +
		(noise(0.94f * x + 0.34f * y, 0.94f * y - 0.34f * x + t * 0.8f, 383.0f, 3) - 0.5f) * 0.28f;
	const float cover = Weather.cloud_cover;
	const float over = field - (1.15f - cover - 0.45f * std::pow(cover, 8.0f));
	const float shade = std::min(std::max((over + 0.05f) / 0.27f, 0.0f), 1.0f);
	return 1.0f - 0.9f * shade * shade * (3.0f - 2.0f * shade);
}

// A draw of the engine's sky: 0 nothing special, 1 leave it out, 2 the clouds, 3 the sun's disc.
int Device::Sky_Draw(void)
{
	if (Textures[0] == nullptr || Textures[0]->GetType() != D3DRTYPE_TEXTURE || static_cast<Texture *>(Textures[0])->Sky == 0 ||
		!Rhi_Get_Enhancement(RhiEnhancement::WEATHER) || !WeatherValid || !World_Redirect() || Marking) {
		return 0;
	}
	if (static_cast<Texture *>(Textures[0])->Sky == 2) {
		return 3;
	}
	if (!CloudsDrawn) {
		CloudsDrawn = true;
		return 1;
	}
	return 2;
}

bool Device::Prepare_Clouds(void)
{
	Write_Weather(Transforms[D3DTS_VIEW]);
	return true;
}

// Few clouds: clear shadows. A closed cover lets only diffuse light through, and by night there is little to take away.
float Device::Cloud_Shadow_Strength(void) const
{
	if (WaterSun[3] == 0.0f) {
		return 0.0f;
	}
	return SHADOW_STRENGTH * Ramp_Between(0.0f, 0.12f, Weather.cloud_cover) * (1.0f - 0.72f * Ramp_Between(0.45f, 0.95f, Weather.cloud_cover)) *
		(Weather.night ? 0.35f : 1.0f) * Ramp_Between(0.05f, 0.25f, Luma(SunColor));
}

void Device::Write_Weather(const D3DMATRIX &v)
{
	static const int debug = getenv("OPENW3D_WEATHER_DEBUG") ? atoi(getenv("OPENW3D_WEATHER_DEBUG")) : 0;		// 1: red cloud shadow, green wet, blue puddle
	WeatherConstants c = {};
	for (int row = 0; row < 3; ++row) {			// the inverse of a rotation and a shift
		for (int column = 0; column < 3; ++column) {
			c.ToWorld.m[row][column] = v.m[column][row];
		}
		c.ToWorld.m[3][row] = WeatherEye[row] = -(v._41 * v.m[row][0] + v._42 * v.m[row][1] + v._43 * v.m[row][2]);
	}
	c.ToWorld._44 = 1.0f;
	const DWORD ambient = RenderStates[D3DRS_AMBIENT];
	const float ambient_rgb[3] = { float((ambient >> 16) & 0xFF) / 255.0f, float((ambient >> 8) & 0xFF) / 255.0f, float(ambient & 0xFF) / 255.0f };
	const float cloud[4] = { Weather.cloud_cover, Weather.cloud_gloom, Weather.cloud_time, Cloud_Shadow_Strength() };
	const float air[4] = { Weather.cloud_offset[0], Weather.cloud_offset[1], RhiWeather::SHELTER_CELL, Luma(ambient_rgb) };
	const float wet[4] = { std::min(std::max(Weather.wetness, 0.0f), 1.0f), std::min(std::max(Weather.puddles, 0.0f), 1.0f),
		std::min(std::max(Weather.rain, 0.0f), 1.0f), float(std::fmod(emscripten_get_now() / 1000.0, 3600.0)) };
	memcpy(c.Cloud, cloud, sizeof(cloud));
	memcpy(c.Air, air, sizeof(air));
	memcpy(c.Wet, wet, sizeof(wet));
	memcpy(c.Warm, Weather.cloud_warm, sizeof(Weather.cloud_warm));
	memcpy(c.Cold, Weather.cloud_cold, sizeof(Weather.cloud_cold));
	memcpy(c.Horizon, Weather.horizon, sizeof(Weather.horizon));
	c.Horizon[3] = float(debug);
	memcpy(c.Sky, Weather.sky, sizeof(Weather.sky));
	memcpy(c.Sun, WaterSun, sizeof(WaterSun));
	memcpy(c.SunColor, SunColor, sizeof(SunColor));
	if (Weather.shelter != nullptr) {
		c.Shelter[0] = Weather.shelter_first[0];
		c.Shelter[1] = Weather.shelter_first[1];
		c.Shelter[2] = 1;
	}
	c.Shelter[3] = int32_t(WaterBoxes.size());
	for (size_t i = 0; i < WaterBoxes.size(); ++i) {
		const WaterBox &box = WaterBoxes[i];
		const float area[4] = { box.Low[0], box.Low[1], box.High[0], box.High[1] };
		memcpy(c.WaterBoxes[i], area, sizeof(area));
		c.WaterTops[i][0] = box.Top;
	}
	wgpuQueueWriteBuffer(Queue, WeatherBuffer, 0, &c, sizeof(c));
}

// Remembers where water lies: no puddles on its bottom. (See-through water comes after the ground is done, so what counts
// is the frame before.)
void Device::Note_Water_Surface(size_t vertex_begin, UINT num_vertices)
{
	if (!WeatherValid || !WorldCameraKnown || !World_Redirect() || Textures[0] == nullptr || Textures[0]->GetType() != D3DRTYPE_TEXTURE ||
		!static_cast<Texture *>(Textures[0])->Water || (FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ || num_vertices > 4096) {
		return;
	}
	const D3DMATRIX &world = Transforms[D3DTS_WORLD];
	float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
	const uint8_t *source = Stream->Storage.Data.data() + vertex_begin;
	for (UINT i = 0; i < num_vertices; ++i, source += StreamStride) {
		float p[3];
		memcpy(p, source, sizeof(p));
		for (int k = 0; k < 3; ++k) {
			const float x = p[0] * world.m[0][k] + p[1] * world.m[1][k] + p[2] * world.m[2][k] + world.m[3][k];
			low[k] = std::min(low[k], x);
			high[k] = std::max(high[k], x);
		}
	}
	const float extent = std::max(high[0] - low[0], high[1] - low[1]);
	if (!(high[2] - low[2] <= 0.05f * extent + 0.05f)) {
		return;			// not lying
	}
	for (const WaterBox &box : WaterBoxes) {
		if (std::fabs(box.Low[0] - low[0]) + std::fabs(box.Low[1] - low[1]) + std::fabs(box.High[0] - high[0]) + std::fabs(box.High[1] - high[1]) < 0.5f && std::fabs(box.Top - high[2]) < 0.05f) {
			return;
		}
	}
	if (WaterBoxes.size() >= MAX_WATER_BOXES) {
		WaterBoxes.erase(WaterBoxes.begin());
	}
	WaterBoxes.push_back({ { low[0], low[1] }, { high[0], high[1] }, high[2] });
}

bool Device::Weather_On_Ground(void) const
{
	return Rhi_Get_Enhancement(RhiEnhancement::WEATHER) && WeatherValid && SceneBehind.Texture != nullptr && (Weather.wetness > 0.0f || Cloud_Shadow_Strength() > 0.0f);
}

WGPURenderPipeline Device::Get_Ground_Pipeline(const char *entry)
{
	const bool several = SceneColor.Samples > 1;
	WGPURenderPipeline &pipeline = GroundPipelines[(uint64_t(SceneColor.Format) << 2 | uint64_t(several) << 1) ^ (uint64_t(strlen(entry)) << 32)];
	if (pipeline != nullptr) {
		return pipeline;
	}
	if (GroundModules[several] == nullptr) {
		GroundModules[several] = Create_Module(Dev, (std::string(several ? MultiSampleHeader : OneSampleHeader) + ShadingHeader + GroundBindings + SceneBehindShader + CloudShader + GroundShader).c_str());
		const WGPUBindGroupLayout groups[3] = { ShadingLayouts[several], CloudGroupLayout, WaterGroupLayout };
		WGPUPipelineLayoutDescriptor layout = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		layout.bindGroupLayoutCount = 3;
		layout.bindGroupLayouts = groups;
		GroundLayouts[several] = wgpuDeviceCreatePipelineLayout(Dev, &layout);
	}
	WGPUBlendState blending = WGPU_BLEND_STATE_INIT;		// colour + what was there * alpha
	blending.color.operation = WGPUBlendOperation_Add;
	blending.color.srcFactor = WGPUBlendFactor_One;
	blending.color.dstFactor = WGPUBlendFactor_SrcAlpha;
	blending.alpha.operation = WGPUBlendOperation_Add;
	blending.alpha.srcFactor = WGPUBlendFactor_Zero;
	blending.alpha.dstFactor = WGPUBlendFactor_One;
	WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
	target.format = SceneColor.Format;
	target.blend = &blending;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = GroundModules[several];
	fragment.entryPoint = { entry, WGPU_STRLEN };
	fragment.targetCount = 1;
	fragment.targets = &target;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = GroundLayouts[several];
	desc.vertex.module = GroundModules[several];
	desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
	desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	desc.multisample.count = SceneColor.Samples;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.fragment = &fragment;
	pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	return pipeline;
}

// Cloud shadows and wet ground. The camera is in ShadingBuffer already (Shade_World).
void Device::Draw_Weather_On_Ground(void)
{
	const bool wet = Weather.wetness > 0.0f;
	if (!Prepare_Water(wet)) {
		return;
	}
	WaterReady = false;			// what follows changes the picture
	Write_Weather(WorldView);
	if (Weather.shelter != nullptr) {
		wgpuQueueWriteBuffer(Queue, ShelterBuffer, 0, Weather.shelter, SHELTER_BYTES);
	}
	WGPURenderPipeline pipelines[2] = { Get_Ground_Pipeline("ground_pixels"), SceneColor.Samples > 1 ? Get_Ground_Pipeline("ground_samples") : nullptr };
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = SceneColor.AttachmentView;
	attachment.loadOp = WGPULoadOp_Load;
	attachment.storeOp = WGPUStoreOp_Store;
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	wgpuRenderPassEncoderSetBindGroup(pass, 0, ShadingGroups[0], 0, nullptr);
	wgpuRenderPassEncoderSetBindGroup(pass, 1, CloudGroup, 0, nullptr);
	wgpuRenderPassEncoderSetBindGroup(pass, 2, WaterGroup, 0, nullptr);
	for (WGPURenderPipeline pipeline : pipelines) {
		if (pipeline != nullptr) {
			wgpuRenderPassEncoderSetPipeline(pass, pipeline);
			wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
		}
	}
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
}

} // namespace wgrhi
