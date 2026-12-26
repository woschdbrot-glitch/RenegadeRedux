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
** WebGPU backend: the fixed-function draw path. The translation of D3D9 state into shader constants is the same as
** in the Vulkan backend (../vulkan/vk_draw.cpp), without its later additions.
*/

#include "wg_device.h"
#include "wg_shaders.h"
#include "wg_smoke_shader.h"
#include "wg_water_shader.h"
#include "wg_weather_shader.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

namespace wgrhi {

namespace {

const size_t GEOMETRY_RING_SIZE = 16 * 1024 * 1024;
const size_t CONSTANTS_RING_SIZE = 4 * 1024 * 1024;
const size_t CONSTANTS_ALIGNMENT = 256;		// WebGPU's own limit
const size_t MAX_TEXTURE_GROUPS = 4096;

struct Vec4 { float x, y, z, w; };
struct IVec4 { int x, y, z, w; };

struct LightConstants
{
	Vec4 diffuse, specular, ambient, position, direction, attenuation, spot;
};

struct DrawConstants		// struct Draw in wg_shaders.h
{
	D3DMATRIX world_view, proj, normal_matrix, tex_matrix[2];
	Vec4 mat_diffuse, mat_ambient, mat_specular, mat_emissive, global_ambient, fog_params, fog_color, tfactor, misc;
	Vec4 bump_matrix[2], bump_luminance[2];
	IVec4 vs_flags, mat_sources, tex_gen[2], stage_color[2], stage_alpha[2], stage_misc[2], ps_flags;
	LightConstants lights[4];
	Vec4 border_color[2];
	Vec4 sampler_misc;
	Vec4 soft;
	Vec4 mark;
};
static_assert(sizeof(DrawConstants) == 1232, "DrawConstants must match the shader");

enum { VS_LIGHTING = 1, VS_NORMALIZE = 2, VS_LOCAL_VIEWER = 4, VS_SPECULAR = 8, VS_COLOR_VERTEX = 16, VS_RANGE_FOG = 32,
	VS_HAS_NORMAL = 64, VS_HAS_DIFFUSE = 128, VS_HAS_SPECULAR = 256, VS_FOG = 512 };

struct ClearConstants { Vec4 color, depth; };
struct BlitConstants { Vec4 rect, flags; float ramp[64][4]; };
static_assert(sizeof(BlitConstants) <= sizeof(DrawConstants), "all share one bind group");

inline float As_Float(DWORD value)
{
	float f;
	memcpy(&f, &value, 4);
	return f;
}

inline Vec4 To_Vec4(const D3DCOLORVALUE &c) { return { c.r, c.g, c.b, c.a }; }

inline Vec4 To_Vec4(D3DCOLOR c)
{
	return { ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, (c >> 24) / 255.0f };
}

D3DMATRIX Multiply(const D3DMATRIX &a, const D3DMATRIX &b)
{
	D3DMATRIX r;
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 4; ++j) {
			r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
		}
	}
	return r;
}

// Inverse transpose of the upper 3x3 (for normals), as a 4x4 in D3D layout.
D3DMATRIX Normal_Matrix(const D3DMATRIX &m)
{
	const float a = m._11, b = m._12, c = m._13;
	const float d = m._21, e = m._22, f = m._23;
	const float g = m._31, h = m._32, i = m._33;
	const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
	const float det = a * A + b * B + c * C;
	const float s = std::fabs(det) > 1e-20f ? 1.0f / det : 0.0f;
	// inverse = adjugate / det; inverse transpose = cofactor matrix / det
	D3DMATRIX r = {};
	r._11 = A * s;                   r._12 = B * s;                   r._13 = C * s;
	r._21 = -(b * i - c * h) * s;    r._22 = (a * i - c * g) * s;     r._23 = -(a * h - b * g) * s;
	r._31 = (b * f - c * e) * s;     r._32 = -(a * f - c * d) * s;    r._33 = (a * e - b * d) * s;
	r._44 = 1.0f;
	return r;
}

Vec4 Transform_Point(const D3DVECTOR &p, const D3DMATRIX &m)
{
	return { p.x * m._11 + p.y * m._21 + p.z * m._31 + m._41,
			 p.x * m._12 + p.y * m._22 + p.z * m._32 + m._42,
			 p.x * m._13 + p.y * m._23 + p.z * m._33 + m._43, 1.0f };
}

Vec4 Transform_Direction(const D3DVECTOR &d, const D3DMATRIX &m)
{
	Vec4 r = { d.x * m._11 + d.y * m._21 + d.z * m._31,
			   d.x * m._12 + d.y * m._22 + d.z * m._32,
			   d.x * m._13 + d.y * m._23 + d.z * m._33, 0.0f };
	const float len = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
	if (len > 1e-20f) {
		r.x /= len; r.y /= len; r.z /= len;
	}
	return r;
}

uint64_t Hash(uint64_t h, uint64_t value)
{
	h ^= value + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
	h *= 0xFF51AFD7ED558CCDull;
	return h ^ (h >> 32);
}

/*
** D3D -> WebGPU enums
*/
WGPUBlendFactor Blend_Factor(DWORD blend)
{
	switch (blend) {
		case D3DBLEND_ZERO: return WGPUBlendFactor_Zero;
		case D3DBLEND_SRCCOLOR: return WGPUBlendFactor_Src;
		case D3DBLEND_INVSRCCOLOR: return WGPUBlendFactor_OneMinusSrc;
		case D3DBLEND_SRCALPHA: return WGPUBlendFactor_SrcAlpha;
		case D3DBLEND_INVSRCALPHA: return WGPUBlendFactor_OneMinusSrcAlpha;
		case D3DBLEND_DESTALPHA: return WGPUBlendFactor_DstAlpha;
		case D3DBLEND_INVDESTALPHA: return WGPUBlendFactor_OneMinusDstAlpha;
		case D3DBLEND_DESTCOLOR: return WGPUBlendFactor_Dst;
		case D3DBLEND_INVDESTCOLOR: return WGPUBlendFactor_OneMinusDst;
		case D3DBLEND_SRCALPHASAT: return WGPUBlendFactor_SrcAlphaSaturated;
		case D3DBLEND_BLENDFACTOR: return WGPUBlendFactor_Constant;
		case D3DBLEND_INVBLENDFACTOR: return WGPUBlendFactor_OneMinusConstant;
		default: return WGPUBlendFactor_One;
	}
}

WGPUBlendOperation Blend_Op(DWORD op)
{
	switch (op) {
		case D3DBLENDOP_SUBTRACT: return WGPUBlendOperation_Subtract;
		case D3DBLENDOP_REVSUBTRACT: return WGPUBlendOperation_ReverseSubtract;
		case D3DBLENDOP_MIN: return WGPUBlendOperation_Min;
		case D3DBLENDOP_MAX: return WGPUBlendOperation_Max;
		default: return WGPUBlendOperation_Add;
	}
}

WGPUCompareFunction Compare_Op(DWORD func)
{
	switch (func) {
		case D3DCMP_NEVER: return WGPUCompareFunction_Never;
		case D3DCMP_LESS: return WGPUCompareFunction_Less;
		case D3DCMP_EQUAL: return WGPUCompareFunction_Equal;
		case D3DCMP_LESSEQUAL: return WGPUCompareFunction_LessEqual;
		case D3DCMP_GREATER: return WGPUCompareFunction_Greater;
		case D3DCMP_NOTEQUAL: return WGPUCompareFunction_NotEqual;
		case D3DCMP_GREATEREQUAL: return WGPUCompareFunction_GreaterEqual;
		default: return WGPUCompareFunction_Always;
	}
}

WGPUStencilOperation Stencil_Op(DWORD op)
{
	switch (op) {
		case D3DSTENCILOP_ZERO: return WGPUStencilOperation_Zero;
		case D3DSTENCILOP_REPLACE: return WGPUStencilOperation_Replace;
		case D3DSTENCILOP_INCRSAT: return WGPUStencilOperation_IncrementClamp;
		case D3DSTENCILOP_DECRSAT: return WGPUStencilOperation_DecrementClamp;
		case D3DSTENCILOP_INVERT: return WGPUStencilOperation_Invert;
		case D3DSTENCILOP_INCR: return WGPUStencilOperation_IncrementWrap;
		case D3DSTENCILOP_DECR: return WGPUStencilOperation_DecrementWrap;
		default: return WGPUStencilOperation_Keep;
	}
}

WGPUAddressMode Address_Mode(DWORD mode)
{
	switch (mode) {
		case D3DTADDRESS_MIRROR: return WGPUAddressMode_MirrorRepeat;
		case D3DTADDRESS_CLAMP:
		case D3DTADDRESS_BORDER:			// the shader puts the border colour in
		case D3DTADDRESS_MIRRORONCE: return WGPUAddressMode_ClampToEdge;
		default: return WGPUAddressMode_Repeat;
	}
}

WGPUPrimitiveTopology Topology(D3DPRIMITIVETYPE type)
{
	switch (type) {
		case D3DPT_POINTLIST: return WGPUPrimitiveTopology_PointList;
		case D3DPT_LINELIST: return WGPUPrimitiveTopology_LineList;
		case D3DPT_LINESTRIP: return WGPUPrimitiveTopology_LineStrip;
		case D3DPT_TRIANGLESTRIP: return WGPUPrimitiveTopology_TriangleStrip;
		default: return WGPUPrimitiveTopology_TriangleList;
	}
}

UINT Index_Count(D3DPRIMITIVETYPE type, UINT primitives)
{
	switch (type) {
		case D3DPT_POINTLIST: return primitives;
		case D3DPT_LINELIST: return primitives * 2;
		case D3DPT_LINESTRIP: return primitives + 1;
		case D3DPT_TRIANGLESTRIP:
		case D3DPT_TRIANGLEFAN: return primitives + 2;
		default: return primitives * 3;
	}
}

/*
** FVF -> vertex input
*/
struct VertexLayout
{
	WGPUVertexAttribute Attributes[8];
	uint32_t AttributeCount = 0;
	uint32_t Size = 0;
	int TexCoordCounts[8] = {};
	bool HasNormal = false;
	bool HasDiffuse = false;
	bool HasSpecular = false;
};

// Values for components the vertex format lacks (second vertex buffer, the same for every vertex).
struct DefaultAttributeData
{
	float Normal[3];
	uint32_t Diffuse;
	uint32_t Specular;
	float Tex[4];
};

void Add_Attribute(WGPUVertexAttribute &attribute, uint32_t location, WGPUVertexFormat format, uint32_t offset)
{
	attribute = WGPU_VERTEX_ATTRIBUTE_INIT;
	attribute.shaderLocation = location;
	attribute.format = format;
	attribute.offset = offset;
}

VertexLayout Decode_FVF(DWORD fvf)
{
	VertexLayout layout;
	uint32_t offset = 0;
	auto add = [&](uint32_t location, WGPUVertexFormat format, uint32_t size) {
		Add_Attribute(layout.Attributes[layout.AttributeCount++], location, format, offset);
		offset += size;
	};
	switch (fvf & D3DFVF_POSITION_MASK) {
		case D3DFVF_XYZRHW:
		case D3DFVF_XYZB1: add(0, WGPUVertexFormat_Float32x3, 16); break;
		case D3DFVF_XYZB2: add(0, WGPUVertexFormat_Float32x3, 20); break;
		case D3DFVF_XYZB3: add(0, WGPUVertexFormat_Float32x3, 24); break;
		case D3DFVF_XYZB4: add(0, WGPUVertexFormat_Float32x3, 28); break;
		case D3DFVF_XYZB5: add(0, WGPUVertexFormat_Float32x3, 32); break;
		default: add(0, WGPUVertexFormat_Float32x3, 12); break;
	}
	if (fvf & D3DFVF_NORMAL) { add(1, WGPUVertexFormat_Float32x3, 12); layout.HasNormal = true; }
	if (fvf & D3DFVF_PSIZE) { offset += 4; }
	if (fvf & D3DFVF_DIFFUSE) { add(2, WGPUVertexFormat_Unorm8x4, 4); layout.HasDiffuse = true; }		// B, G, R, A
	if (fvf & D3DFVF_SPECULAR) { add(3, WGPUVertexFormat_Unorm8x4, 4); layout.HasSpecular = true; }

	const int tex_count = std::min(8, int((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT));
	for (int i = 0; i < tex_count; ++i) {
		const unsigned size_code = (fvf >> (16 + i * 2)) & 3;
		const int count = size_code == D3DFVF_TEXTUREFORMAT1 ? 1 : size_code == D3DFVF_TEXTUREFORMAT3 ? 3 :
			size_code == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
		layout.TexCoordCounts[i] = count;
		if (i < 4) {
			add(uint32_t(4 + i), count == 1 ? WGPUVertexFormat_Float32 : count == 2 ? WGPUVertexFormat_Float32x2 :
				count == 3 ? WGPUVertexFormat_Float32x3 : WGPUVertexFormat_Float32x4, uint32_t(count) * 4);
		} else {
			offset += uint32_t(count) * 4;
		}
	}
	layout.Size = offset;
	return layout;
}

} // namespace

// Where the vertices of a format have a set of (two or more) texture coordinates.
bool Device::Uv_Offset(DWORD fvf, DWORD set, uint32_t &offset)
{
	const VertexLayout layout = Decode_FVF(fvf);
	if (set >= 4 || layout.TexCoordCounts[set] < 2) {
		return false;
	}
	for (uint32_t i = 0; i < layout.AttributeCount; ++i) {
		if (layout.Attributes[i].shaderLocation == 4 + set) {
			offset = uint32_t(layout.Attributes[i].offset);
			return true;
		}
	}
	return false;
}

WGPUShaderModule Create_Module(WGPUDevice device, const char *code)
{
	WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
	source.code = { code, WGPU_STRLEN };
	WGPUShaderModuleDescriptor desc = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
	desc.nextInChain = &source.chain;
	return wgpuDeviceCreateShaderModule(device, &desc);
}

/*
** Resources
*/
bool Device::Create_Draw_Resources(void)
{
	FfpModule = Create_Module(Dev, (std::string(FfpShader) + SmokeShader + SceneBehindShader + WaterShader + SkyBindings + CloudShader + SkyShader).c_str());
	ClearModule = Create_Module(Dev, ClearShader);
	BlitModule = Create_Module(Dev, BlitShader);

	WGPUBindGroupLayoutEntry constants = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
	constants.visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
	constants.buffer.type = WGPUBufferBindingType_Uniform;
	constants.buffer.hasDynamicOffset = true;
	WGPUBindGroupLayoutDescriptor layout = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
	layout.entryCount = 1;
	layout.entries = &constants;
	ConstantsLayout = wgpuDeviceCreateBindGroupLayout(Dev, &layout);

	WGPUBindGroupLayoutEntry textures[4];
	for (uint32_t i = 0; i < 4; ++i) {
		textures[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
		textures[i].binding = i;
		textures[i].visibility = WGPUShaderStage_Fragment;
		if (i < 2) {
			textures[i].texture.sampleType = WGPUTextureSampleType_Float;
			textures[i].texture.viewDimension = WGPUTextureViewDimension_2D;
		} else {
			textures[i].sampler.type = WGPUSamplerBindingType_Filtering;
		}
	}
	layout.entryCount = 4;
	layout.entries = textures;
	TexturesLayout = wgpuDeviceCreateBindGroupLayout(Dev, &layout);

	const WGPUBindGroupLayout layouts[2] = { ConstantsLayout, TexturesLayout };
	WGPUPipelineLayoutDescriptor pipeline_layout = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
	pipeline_layout.bindGroupLayoutCount = 2;
	pipeline_layout.bindGroupLayouts = layouts;
	Layout = wgpuDeviceCreatePipelineLayout(Dev, &pipeline_layout);

	Geometry.Gpu = Create_Buffer(GEOMETRY_RING_SIZE, WGPUBufferUsage_Vertex | WGPUBufferUsage_Index | WGPUBufferUsage_CopyDst);
	Geometry.Cpu.resize(GEOMETRY_RING_SIZE);
	Constants.Gpu = Create_Buffer(CONSTANTS_RING_SIZE, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
	Constants.Cpu.resize(CONSTANTS_RING_SIZE);

	WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
	entry.buffer = Constants.Gpu;
	entry.size = sizeof(DrawConstants);
	WGPUBindGroupDescriptor group = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
	group.layout = ConstantsLayout;
	group.entryCount = 1;
	group.entries = &entry;
	ConstantsGroup = wgpuDeviceCreateBindGroup(Dev, &group);

	const DefaultAttributeData defaults = { { 0.0f, 0.0f, 0.0f }, 0xFFFFFFFF, 0, { 0.0f, 0.0f, 0.0f, 1.0f } };
	DefaultAttributes = Create_Buffer(sizeof(defaults), WGPUBufferUsage_Vertex | WGPUBufferUsage_CopyDst);
	wgpuQueueWriteBuffer(Queue, DefaultAttributes, 0, &defaults, sizeof(defaults));

	Create_Image(Dummy, WGPUTextureFormat_BGRA8Unorm, 1, 1, 1, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst);
	WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
	destination.texture = Dummy.Texture;
	WGPUTexelCopyBufferLayout data = {};
	data.bytesPerRow = 4;
	data.rowsPerImage = 1;
	const uint32_t white = 0xFFFFFFFF;
	const WGPUExtent3D size = { 1, 1, 1 };
	wgpuQueueWriteTexture(Queue, &destination, &white, 4, &data, &size);
	return FfpModule != nullptr && Layout != nullptr && Dummy.View != nullptr;
}

void Device::Destroy_Draw_Resources(void)
{
	if (Layout == nullptr) {
		return;
	}
	Destroy_Fog();
	Destroy_Smoke_Resources();
	Destroy_Particle_Resources();
	Destroy_Water_Resources();
	Destroy_Weather();
	Destroy_Plants();
	for (auto &item : Pipelines) wgpuRenderPipelineRelease(item.second);
	for (auto &item : TextureGroups) wgpuBindGroupRelease(item.second);
	for (auto &item : Samplers) wgpuSamplerRelease(item.second);
	Pipelines.clear();
	TextureGroups.clear();
	Samplers.clear();
	Destroy_Image(Dummy);
	Destroy_Buffer(DefaultAttributes);
	Destroy_Buffer(Geometry.Gpu);
	Destroy_Buffer(Constants.Gpu);
	wgpuBindGroupRelease(ConstantsGroup);
	wgpuPipelineLayoutRelease(Layout);
	wgpuBindGroupLayoutRelease(TexturesLayout);
	wgpuBindGroupLayoutRelease(ConstantsLayout);
	wgpuShaderModuleRelease(FfpModule);
	wgpuShaderModuleRelease(ClearModule);
	wgpuShaderModuleRelease(BlitModule);
	for (WGPUShaderModule module : { BloomDownModule, BloomUpModule, ToneMapModule }) {
		if (module != nullptr) {
			wgpuShaderModuleRelease(module);
		}
	}
}

// Space in a ring; the caller has made sure that it fits (Fits).
uint8_t *Device::Allocate(Ring &ring, size_t size, size_t alignment, uint32_t &offset)
{
	ring.Used = (ring.Used + alignment - 1) & ~(alignment - 1);
	offset = uint32_t(ring.Used);
	ring.Used += size;
	return ring.Cpu.data() + offset;
}

bool Device::Fits(size_t geometry_bytes) const
{
	return Geometry.Used + geometry_bytes + 32 <= GEOMETRY_RING_SIZE &&
		Constants.Used + sizeof(DrawConstants) + CONSTANTS_ALIGNMENT <= CONSTANTS_RING_SIZE;
}

WGPUBindGroup Device::Get_Texture_Group(GpuImage &image0, GpuImage &image1, WGPUSampler sampler0, WGPUSampler sampler1)
{
	const TextureGroupKey key = { image0.Id, image1.Id, sampler0, sampler1 };
	const auto found = TextureGroups.find(key);
	if (found != TextureGroups.end()) {
		return found->second;
	}
	if (TextureGroups.size() >= MAX_TEXTURE_GROUPS) {		// most belong to textures that are gone
		for (auto &item : TextureGroups) {
			wgpuBindGroupRelease(item.second);
		}
		TextureGroups.clear();
		BoundTextures = nullptr;
	}
	WGPUBindGroupEntry entries[4];
	for (uint32_t i = 0; i < 4; ++i) {
		entries[i] = WGPU_BIND_GROUP_ENTRY_INIT;
		entries[i].binding = i;
	}
	entries[0].textureView = image0.View;
	entries[1].textureView = image1.View;
	entries[2].sampler = sampler0;
	entries[3].sampler = sampler1;
	WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
	desc.layout = TexturesLayout;
	desc.entryCount = 4;
	desc.entries = entries;
	WGPUBindGroup group = wgpuDeviceCreateBindGroup(Dev, &desc);
	TextureGroups.emplace(key, group);
	return group;
}

WGPUSampler Device::Get_Sampler(unsigned stage)
{
	const DWORD *s = SamplerStates[stage];
	const bool aniso = s[D3DSAMP_MINFILTER] == D3DTEXF_ANISOTROPIC || s[D3DSAMP_MAGFILTER] == D3DTEXF_ANISOTROPIC;
	const DWORD anisotropy = aniso ? std::max<DWORD>(1, std::min<DWORD>(16, s[D3DSAMP_MAXANISOTROPY])) : 1;
	uint64_t key = Hash(0, s[D3DSAMP_ADDRESSU]);
	key = Hash(key, s[D3DSAMP_ADDRESSV]);
	key = Hash(key, s[D3DSAMP_MAGFILTER]);
	key = Hash(key, s[D3DSAMP_MINFILTER]);
	key = Hash(key, s[D3DSAMP_MIPFILTER]);
	key = Hash(key, anisotropy);
	key = Hash(key, s[D3DSAMP_MAXMIPLEVEL]);
	const auto found = Samplers.find(key);
	if (found != Samplers.end()) {
		return found->second;
	}
	WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
	desc.addressModeU = Address_Mode(s[D3DSAMP_ADDRESSU]);
	desc.addressModeV = Address_Mode(s[D3DSAMP_ADDRESSV]);
	desc.addressModeW = WGPUAddressMode_Repeat;
	desc.magFilter = s[D3DSAMP_MAGFILTER] <= D3DTEXF_POINT ? WGPUFilterMode_Nearest : WGPUFilterMode_Linear;
	desc.minFilter = s[D3DSAMP_MINFILTER] <= D3DTEXF_POINT ? WGPUFilterMode_Nearest : WGPUFilterMode_Linear;
	desc.mipmapFilter = s[D3DSAMP_MIPFILTER] == D3DTEXF_LINEAR ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
	if (anisotropy > 1) {		// WebGPU allows it with linear filters only
		desc.magFilter = desc.minFilter = WGPUFilterMode_Linear;
		desc.mipmapFilter = WGPUMipmapFilterMode_Linear;
	}
	desc.maxAnisotropy = uint16_t(anisotropy);
	desc.lodMinClamp = float(std::min<DWORD>(s[D3DSAMP_MAXMIPLEVEL], 31));
	desc.lodMaxClamp = s[D3DSAMP_MIPFILTER] == D3DTEXF_NONE ? desc.lodMinClamp : 32.0f;
	WGPUSampler sampler = wgpuDeviceCreateSampler(Dev, &desc);
	Samplers.emplace(key, sampler);
	return sampler;
}

/*
** Pipelines
*/
// Holes cut by the alpha test (leaves, fences) get smooth edges too: the alpha says how much of the pixel is covered.
bool Device::Alpha_To_Coverage(const GpuImage &target) const
{
	return target.Samples > 1 && RenderStates[D3DRS_ALPHATESTENABLE] != 0 && RenderStates[D3DRS_ALPHABLENDENABLE] == 0 &&
		(RenderStates[D3DRS_ALPHAFUNC] == D3DCMP_GREATER || RenderStates[D3DRS_ALPHAFUNC] == D3DCMP_GREATEREQUAL);
}

WGPURenderPipeline Device::Get_Pipeline(D3DPRIMITIVETYPE type, const GpuImage &color_target, Special special)
{
	const WGPUPrimitiveTopology topology = Topology(type);
	const bool triangles = topology == WGPUPrimitiveTopology_TriangleList || topology == WGPUPrimitiveTopology_TriangleStrip;
	const bool strip = topology == WGPUPrimitiveTopology_TriangleStrip || topology == WGPUPrimitiveTopology_LineStrip;
	const bool wide = strip && Indices->Desc.Format == D3DFMT_INDEX32;
	const DWORD *rs = RenderStates;
	const bool blend = rs[D3DRS_ALPHABLENDENABLE] != 0;
	const bool has_depth = DepthStencil != nullptr;
	const bool z_test = has_depth && rs[D3DRS_ZENABLE] != D3DZB_FALSE;
	const bool stencil = has_depth && rs[D3DRS_STENCILENABLE] != 0;
	const DWORD cull = triangles ? rs[D3DRS_CULLMODE] : DWORD(D3DCULL_NONE);
	// D3D9's bias is in depth units, WebGPU's in steps of a 24 bit buffer.
	const int bias = triangles ? int(std::lround(As_Float(rs[D3DRS_DEPTHBIAS]) * 16777216.0f)) : 0;
	const float slope = triangles ? As_Float(rs[D3DRS_SLOPESCALEDEPTHBIAS]) : 0.0f;
	uint32_t slope_bits;
	memcpy(&slope_bits, &slope, 4);

	uint64_t key = Hash(0, uint64_t(FVF) << 32 | StreamStride);
	key = Hash(key, uint64_t(topology) << 16 | uint64_t(wide) << 8 | uint64_t(cull) << 4 | uint64_t(rs[D3DRS_COLORWRITEENABLE] & 0xF));
	key = Hash(key, blend ? 1 | uint64_t(rs[D3DRS_SRCBLEND]) << 8 | uint64_t(rs[D3DRS_DESTBLEND]) << 16 | uint64_t(rs[D3DRS_BLENDOP]) << 24 : 0);
	key = Hash(key, uint64_t(has_depth) | (z_test ? 2 | uint64_t(rs[D3DRS_ZWRITEENABLE] != 0) << 2 | uint64_t(rs[D3DRS_ZFUNC]) << 4 : 0));
	key = Hash(key, uint64_t(uint32_t(bias)) << 32 | slope_bits);
	const bool coverage = Alpha_To_Coverage(color_target);
	const bool marks = Marks(color_target);
	const bool write_marks = marks && z_test && rs[D3DRS_ZWRITEENABLE] != 0 && !blend && (rs[D3DRS_COLORWRITEENABLE] & 0xF) != 0;
	key = Hash(key, uint64_t(special) << 40 | uint64_t(color_target.Format) << 8 | uint64_t(write_marks) << 7 | uint64_t(marks) << 6 | uint64_t(color_target.Samples) << 1 | uint64_t(coverage));
	if (stencil) {
		key = Hash(key, uint64_t(rs[D3DRS_STENCILFAIL]) | uint64_t(rs[D3DRS_STENCILZFAIL]) << 4 | uint64_t(rs[D3DRS_STENCILPASS]) << 8 |
			uint64_t(rs[D3DRS_STENCILFUNC]) << 12 | uint64_t(rs[D3DRS_STENCILMASK] & 255) << 16 | uint64_t(rs[D3DRS_STENCILWRITEMASK] & 255) << 24);
	}
	const auto found = Pipelines.find(key);
	if (found != Pipelines.end()) {
		return found->second;
	}

	const VertexLayout layout = Decode_FVF(FVF);
	if (layout.Size > StreamStride || StreamStride % 4 != 0) {
		Log("vertex format 0x%lx doesn't fit its stride %u\n", (unsigned long)FVF, StreamStride);
		Pipelines.emplace(key, nullptr);
		return nullptr;
	}
	WGPUVertexAttribute defaults[8];
	uint32_t default_count = 0;
	if (!layout.HasNormal) Add_Attribute(defaults[default_count++], 1, WGPUVertexFormat_Float32x3, offsetof(DefaultAttributeData, Normal));
	if (!layout.HasDiffuse) Add_Attribute(defaults[default_count++], 2, WGPUVertexFormat_Unorm8x4, offsetof(DefaultAttributeData, Diffuse));
	if (!layout.HasSpecular) Add_Attribute(defaults[default_count++], 3, WGPUVertexFormat_Unorm8x4, offsetof(DefaultAttributeData, Specular));
	for (uint32_t i = 0; i < 4; ++i) {
		if (layout.TexCoordCounts[i] == 0) {
			Add_Attribute(defaults[default_count++], 4 + i, WGPUVertexFormat_Float32x4, offsetof(DefaultAttributeData, Tex));
		}
	}
	WGPUVertexBufferLayout buffers[2] = { WGPU_VERTEX_BUFFER_LAYOUT_INIT, WGPU_VERTEX_BUFFER_LAYOUT_INIT };
	buffers[0].stepMode = WGPUVertexStepMode_Vertex;
	buffers[0].arrayStride = StreamStride;
	buffers[0].attributeCount = layout.AttributeCount;
	buffers[0].attributes = layout.Attributes;
	buffers[1].stepMode = WGPUVertexStepMode_Instance;		// one instance: the same values for every vertex
	buffers[1].arrayStride = sizeof(DefaultAttributeData);
	buffers[1].attributeCount = default_count;
	buffers[1].attributes = defaults;

	WGPUBlendState blending = WGPU_BLEND_STATE_INIT;
	blending.color.operation = Blend_Op(rs[D3DRS_BLENDOP]);
	blending.color.srcFactor = Blend_Factor(rs[D3DRS_SRCBLEND]);
	blending.color.dstFactor = Blend_Factor(rs[D3DRS_DESTBLEND]);
	if (rs[D3DRS_SRCBLEND] == D3DBLEND_BOTHSRCALPHA) {
		blending.color.srcFactor = WGPUBlendFactor_SrcAlpha;
		blending.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
	} else if (rs[D3DRS_SRCBLEND] == D3DBLEND_BOTHINVSRCALPHA) {
		blending.color.srcFactor = WGPUBlendFactor_OneMinusSrcAlpha;
		blending.color.dstFactor = WGPUBlendFactor_SrcAlpha;
	}
	if (blending.color.operation == WGPUBlendOperation_Min || blending.color.operation == WGPUBlendOperation_Max) {
		blending.color.srcFactor = blending.color.dstFactor = WGPUBlendFactor_One;		// ignored, but has to be so
	}
	blending.alpha = blending.color;		// D3D9 without separate alpha blending
	WGPUColorTargetState targets[2] = { WGPU_COLOR_TARGET_STATE_INIT, WGPU_COLOR_TARGET_STATE_INIT };
	WGPUColorTargetState &target = targets[0];
	target.format = color_target.Format;
	target.blend = blend ? &blending : nullptr;
	target.writeMask = rs[D3DRS_COLORWRITEENABLE] & 0xF;		// same bits
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	targets[1].format = WGPUTextureFormat_RGBA8Unorm;		// SceneMarks
	targets[1].writeMask = write_marks ? WGPUColorWriteMask_All : WGPUColorWriteMask_None;
	fragment.module = FfpModule;
	fragment.entryPoint = { marks ? "fragment_marked" : special == Special::PARTICLE || special == Special::SMOKE ? "fragment_soft" : special == Special::WATER ? "fragment_water" : special == Special::CLOUDS ? "fragment_clouds" : "fragment_main", WGPU_STRLEN };
	fragment.targetCount = marks ? 2 : 1;
	fragment.targets = targets;

	WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
	depth.format = WGPUTextureFormat_Depth24PlusStencil8;
	depth.depthWriteEnabled = z_test && rs[D3DRS_ZWRITEENABLE] != 0 ? WGPUOptionalBool_True : WGPUOptionalBool_False;
	depth.depthCompare = z_test ? Compare_Op(rs[D3DRS_ZFUNC]) : WGPUCompareFunction_Always;
	depth.depthBias = bias;
	depth.depthBiasSlopeScale = slope;
	if (stencil) {
		depth.stencilFront.compare = Compare_Op(rs[D3DRS_STENCILFUNC]);
		depth.stencilFront.failOp = Stencil_Op(rs[D3DRS_STENCILFAIL]);
		depth.stencilFront.depthFailOp = Stencil_Op(rs[D3DRS_STENCILZFAIL]);
		depth.stencilFront.passOp = Stencil_Op(rs[D3DRS_STENCILPASS]);
		depth.stencilReadMask = rs[D3DRS_STENCILMASK] & 255;
		depth.stencilWriteMask = rs[D3DRS_STENCILWRITEMASK] & 255;
	} else {
		depth.stencilFront.compare = WGPUCompareFunction_Always;
		depth.stencilFront.failOp = depth.stencilFront.depthFailOp = depth.stencilFront.passOp = WGPUStencilOperation_Keep;
	}
	depth.stencilBack = depth.stencilFront;

	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = special == Special::PARTICLE ? SoftLayout : special == Special::SMOKE ? SmokeLayout : special == Special::WATER ? WaterLayout : special == Special::CLOUDS ? CloudLayout : Layout;
	desc.vertex.module = FfpModule;
	desc.vertex.entryPoint = { special == Special::SMOKE ? "vertex_smoke" : "vertex_main", WGPU_STRLEN };
	desc.vertex.bufferCount = default_count != 0 ? 2 : 1;
	desc.vertex.buffers = buffers;
	desc.primitive.topology = topology;
	desc.primitive.stripIndexFormat = !strip ? WGPUIndexFormat_Undefined : wide ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16;
	desc.primitive.frontFace = WGPUFrontFace_CW;
	desc.primitive.cullMode = cull == D3DCULL_CCW ? WGPUCullMode_Back : cull == D3DCULL_CW ? WGPUCullMode_Front : WGPUCullMode_None;
	desc.multisample.count = color_target.Samples;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.multisample.alphaToCoverageEnabled = coverage;
	desc.depthStencil = has_depth ? &depth : nullptr;
	desc.fragment = &fragment;
	WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	Pipelines.emplace(key, pipeline);
	return pipeline;
}

// Pipelines of the clears and copies: one triangle over the whole viewport.
WGPURenderPipeline Device::Create_Pass_Pipeline(WGPUShaderModule module, WGPUTextureFormat format, unsigned samples, WGPUColorWriteMask mask, bool has_depth, bool write_z, bool write_stencil, bool marks)
{
	const uint64_t key = Hash(Hash(1, uint64_t(uintptr_t(module)) << 32 | uint64_t(format)), uint64_t(marks) << 16 | uint64_t(samples) << 8 | uint64_t(mask) << 3 | uint64_t(has_depth) << 2 | uint64_t(write_z) << 1 | uint64_t(write_stencil));
	const auto found = Pipelines.find(key);
	if (found != Pipelines.end()) {
		return found->second;
	}
	WGPUColorTargetState targets[2] = { WGPU_COLOR_TARGET_STATE_INIT, WGPU_COLOR_TARGET_STATE_INIT };
	targets[0].format = format;
	targets[0].writeMask = mask;
	targets[1].format = WGPUTextureFormat_RGBA8Unorm;		// SceneMarks, left as it is
	targets[1].writeMask = WGPUColorWriteMask_None;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = module;
	fragment.entryPoint = { "fragment_main", WGPU_STRLEN };
	fragment.targetCount = marks ? 2 : 1;
	fragment.targets = targets;
	WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
	depth.format = WGPUTextureFormat_Depth24PlusStencil8;
	depth.depthWriteEnabled = write_z ? WGPUOptionalBool_True : WGPUOptionalBool_False;
	depth.depthCompare = WGPUCompareFunction_Always;
	depth.stencilFront.compare = WGPUCompareFunction_Always;
	depth.stencilFront.failOp = depth.stencilFront.depthFailOp = WGPUStencilOperation_Keep;
	depth.stencilFront.passOp = write_stencil ? WGPUStencilOperation_Replace : WGPUStencilOperation_Keep;
	depth.stencilBack = depth.stencilFront;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = Layout;
	desc.vertex.module = module;
	desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
	desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	desc.primitive.frontFace = WGPUFrontFace_CW;
	desc.primitive.cullMode = WGPUCullMode_None;
	desc.multisample.count = samples;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.depthStencil = has_depth ? &depth : nullptr;
	desc.fragment = &fragment;
	WGPURenderPipeline pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	Pipelines.emplace(key, pipeline);
	return pipeline;
}

void Device::Clear_Part(const D3DRECT &area, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	if (!Fits(0)) {
		Flush();
	}
	if (!Begin_Rendering()) {
		return;
	}
	uint32_t offset;
	ClearConstants constants = { To_Vec4(color), { std::clamp(z, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f } };
	memcpy(Allocate(Constants, sizeof(DrawConstants), CONSTANTS_ALIGNMENT, offset), &constants, sizeof(constants));
	wgpuRenderPassEncoderSetPipeline(Pass, Create_Pass_Pipeline(ClearModule, Color_Target()->Format, Color_Target()->Samples,
		(flags & D3DCLEAR_TARGET) ? WGPUColorWriteMask_All : WGPUColorWriteMask_None, DepthStencil != nullptr, (flags & D3DCLEAR_ZBUFFER) != 0, (flags & D3DCLEAR_STENCIL) != 0, Marks(*Color_Target())));
	wgpuRenderPassEncoderSetBindGroup(Pass, 0, ConstantsGroup, 1, &offset);
	wgpuRenderPassEncoderSetBindGroup(Pass, 1, Get_Texture_Group(Dummy, Dummy, Get_Sampler(0), Get_Sampler(0)), 0, nullptr);
	wgpuRenderPassEncoderSetStencilReference(Pass, stencil & 255);
	wgpuRenderPassEncoderSetViewport(Pass, float(area.x1), float(area.y1), float(area.x2 - area.x1), float(area.y2 - area.y1), 0.0f, 1.0f);
	wgpuRenderPassEncoderDraw(Pass, 3, 1, 0, 0);
	const DWORD blend_factor = BoundBlendFactor;
	Forget_Bindings();
	BoundBlendFactor = blend_factor;
	BoundStencilRef = stencil & 255;
}

WGPUSampler Device::Get_Clamp_Sampler(bool linear)
{
	WGPUSampler &sampler = Samplers[Hash(2, linear)];
	if (sampler == nullptr) {
		WGPUSamplerDescriptor desc = WGPU_SAMPLER_DESCRIPTOR_INIT;
		desc.addressModeU = desc.addressModeV = desc.addressModeW = WGPUAddressMode_ClampToEdge;
		desc.magFilter = desc.minFilter = linear ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
		desc.mipmapFilter = WGPUMipmapFilterMode_Nearest;
		desc.maxAnisotropy = 1;
		sampler = wgpuDeviceCreateSampler(Dev, &desc);
	}
	return sampler;
}

// Fills 'target' with what the shader makes of two images, in a pass of its own (none may be open).
void Device::Filter(WGPUShaderModule module, GpuImage &target, GpuImage &source0, GpuImage &source1, float p0, float p1, float p2, float p3)
{
	if (!Fits(0)) {
		Flush();
	}
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	const Vec4 constants[2] = { { 1.0f / float(target.Width), 1.0f / float(target.Height), 1.0f / float(source0.Width), 1.0f / float(source0.Height) }, { p0, p1, p2, p3 } };
	uint32_t offset;
	memcpy(Allocate(Constants, sizeof(DrawConstants), CONSTANTS_ALIGNMENT, offset), constants, sizeof(constants));
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = target.AttachmentView;
	attachment.loadOp = WGPULoadOp_Clear;
	attachment.storeOp = WGPUStoreOp_Store;
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	wgpuRenderPassEncoderSetPipeline(pass, Create_Pass_Pipeline(module, target.Format, 1, WGPUColorWriteMask_All, false, false, false));
	wgpuRenderPassEncoderSetBindGroup(pass, 0, ConstantsGroup, 1, &offset);
	const WGPUSampler sampler = Get_Clamp_Sampler(true);
	wgpuRenderPassEncoderSetBindGroup(pass, 1, Get_Texture_Group(source0, source1, sampler, sampler), 0, nullptr);
	wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
}

// Draws one image onto another in a pass of its own (none may be open).
void Device::Blit(WGPUTextureView target, WGPUTextureFormat format, unsigned width, unsigned height, const RECT *area, GpuImage &source, const RECT *source_area, bool linear, bool gamma, unsigned samples)
{
	if (!Fits(0)) {
		Flush();
	}
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	const float w = float(source.Width), h = float(source.Height);
	BlitConstants constants;
	constants.rect = { 0.0f, 0.0f, 1.0f, 1.0f };
	if (source_area != nullptr) {
		constants.rect = { source_area->left / w, source_area->top / h, (source_area->right - source_area->left) / w, (source_area->bottom - source_area->top) / h };
	}
	constants.flags = { gamma ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
	memcpy(constants.ramp, Ramp, sizeof(Ramp));
	uint32_t offset;
	memcpy(Allocate(Constants, sizeof(DrawConstants), CONSTANTS_ALIGNMENT, offset), &constants, sizeof(constants));

	const WGPUSampler sampler = Get_Clamp_Sampler(linear);

	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = target;
	attachment.loadOp = area != nullptr ? WGPULoadOp_Load : WGPULoadOp_Clear;
	attachment.storeOp = WGPUStoreOp_Store;
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	wgpuRenderPassEncoderSetPipeline(pass, Create_Pass_Pipeline(BlitModule, format, samples, WGPUColorWriteMask_All, false, false, false));
	wgpuRenderPassEncoderSetBindGroup(pass, 0, ConstantsGroup, 1, &offset);
	wgpuRenderPassEncoderSetBindGroup(pass, 1, Get_Texture_Group(source, Dummy, sampler, sampler), 0, nullptr);
	if (area != nullptr) {
		const float x0 = float(std::max<LONG>(0, area->left)), y0 = float(std::max<LONG>(0, area->top));
		const float x1 = std::min(float(width), float(area->right)), y1 = std::min(float(height), float(area->bottom));
		wgpuRenderPassEncoderSetViewport(pass, x0, y0, std::max(0.0f, x1 - x0), std::max(0.0f, y1 - y0), 0.0f, 1.0f);
	}
	wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
	Mark_Used(source.UsedIn);
}

/*
** Draw
*/
HRESULT Device::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count)
{
	GpuImage *target = Color_Target();
	if (Stream == nullptr || Indices == nullptr || target == nullptr || prim_count == 0 || num_vertices == 0 || StreamStride == 0) {
		return D3D_OK;
	}
	const UINT index_size = Indices->Desc.Format == D3DFMT_INDEX32 ? 4 : 2;
	UINT index_count = Index_Count(type, prim_count);
	const size_t vertex_begin = size_t(StreamOffset) + size_t(int64_t(base_vertex) + min_index) * StreamStride;
	const size_t vertex_bytes = size_t(num_vertices) * StreamStride;
	const size_t index_begin = size_t(start_index) * index_size;
	const size_t index_bytes = size_t(index_count) * index_size;
	if (vertex_begin + vertex_bytes > Stream->Storage.Data.size() || index_begin + index_bytes > Indices->Storage.Data.size()) {
		Log("draw outside of its buffers\n");
		return D3DERR_INVALIDCALL;
	}

	// Leaves are drawn fuller, a trunk sways while it is drawn.
	if (type == D3DPT_TRIANGLELIST && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Tree > 0 &&
		Draw_Leaves(vertex_begin, num_vertices, min_index, start_index, index_count)) {
		return D3D_OK;
	}
	const TreeSway sway(*this, vertex_begin, num_vertices);

	Note_Water_Surface(vertex_begin, num_vertices);
	const bool water = Is_Water();
	if (water) {
		if (static_cast<Texture *>(Textures[0])->WaterMirror) {
			return D3D_OK;		// the painted reflection: there is a real one now
		}
		if (!OpaqueDone) {
			Defer_Water(type, base_vertex, min_index, num_vertices, start_index, prim_count);
			return D3D_OK;
		}
	}

	const int sky = Sky_Draw();
	if (sky == 1) {
		return D3D_OK;		// one of the two painted cloud layers: both are drawn in one go
	}

	// The visible part of the viewport (WebGPU doesn't allow one that sticks out of the target).
	D3DVIEWPORT9 viewport = Viewport;
	viewport.X = std::min<DWORD>(viewport.X, target->Width);
	viewport.Y = std::min<DWORD>(viewport.Y, target->Height);
	viewport.Width = std::min<DWORD>(viewport.Width, target->Width - viewport.X);
	viewport.Height = std::min<DWORD>(viewport.Height, target->Height - viewport.Y);
	viewport.MinZ = std::clamp(viewport.MinZ, 0.0f, 1.0f);
	viewport.MaxZ = std::clamp(viewport.MaxZ, viewport.MinZ, 1.0f);
	if (viewport.Width == 0 || viewport.Height == 0) {
		return D3D_OK;
	}

	// Everything that may submit what is recorded comes first: new contents of textures and buffers, full rings.
	GpuImage *images[2] = { nullptr, nullptr };
	for (unsigned stage = 0; stage < 2 && StageStates[stage][D3DTSS_COLOROP] != D3DTOP_DISABLE; ++stage) {
		if (Textures[stage] != nullptr) {
			images[stage] = static_cast<Texture *>(Textures[stage])->Prepare_For_Sampling();
			if (images[stage] == target) {
				images[stage] = nullptr;		// can't read what is being drawn to
			}
		}
	}
	const bool fan = type == D3DPT_TRIANGLEFAN;		// WebGPU has none: made into a list
	WGPUBuffer vertices = Stream->Storage.Get_Static(WGPUBufferUsage_Vertex);
	WGPUBuffer indices = fan ? nullptr : Indices->Storage.Get_Static(WGPUBufferUsage_Index);
	const size_t geometry_bytes = (vertices == nullptr ? vertex_bytes : 0) + (indices == nullptr ? (fan ? size_t(prim_count) * 3 * index_size : index_bytes) : 0);
	if (geometry_bytes + 32 > GEOMETRY_RING_SIZE) {
		Log("draw with %zu bytes is too large\n", geometry_bytes);
		return D3DERR_INVALIDCALL;
	}
	if (!Fits(geometry_bytes)) {
		Flush();
	}
	// (after the flush, which would make these count for the submission before)
	for (GpuImage *image : images) {
		if (image != nullptr) {
			Mark_Used(image->UsedIn);
		}
	}
	if (vertices != nullptr) Stream->Storage.Get_Static(WGPUBufferUsage_Vertex);
	if (indices != nullptr) Indices->Storage.Get_Static(WGPUBufferUsage_Index);

	uint32_t vertex_offset = StreamOffset;
	int32_t first_vertex = base_vertex;
	if (vertices == nullptr) {
		memcpy(Allocate(Geometry, vertex_bytes, 16, vertex_offset), Stream->Storage.Data.data() + vertex_begin, vertex_bytes);
		vertices = Geometry.Gpu;
		first_vertex = -int32_t(min_index);		// ring vertex 0 is buffer vertex base_vertex + min_index
	}
	uint32_t first_index = start_index;
	if (indices == nullptr) {
		uint32_t index_offset;
		const uint8_t *src = Indices->Storage.Data.data() + index_begin;
		if (fan) {
			index_count = prim_count * 3;
			uint8_t *dst = Allocate(Geometry, size_t(index_count) * index_size, 16, index_offset);
			for (UINT i = 0; i < prim_count; ++i) {
				memcpy(dst + size_t(i) * 3 * index_size, src, index_size);
				memcpy(dst + (size_t(i) * 3 + 1) * index_size, src + size_t(i + 1) * index_size, size_t(index_size) * 2);
			}
		} else {
			memcpy(Allocate(Geometry, index_bytes, 16, index_offset), src, index_bytes);
		}
		indices = Geometry.Gpu;
		first_index = index_offset / index_size;
	}

	if (type == D3DPT_TRIANGLELIST && vertex_begin % StreamStride == 0) {
		Grass_Record_Draw(UINT(vertex_begin / StreamStride), num_vertices, min_index, start_index, index_count);
	}
	const bool marks = Marks(*target);
	if (marks) {
		if (RenderStates[D3DRS_FOGENABLE] != 0 && RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && RenderStates[D3DRS_ZWRITEENABLE] != 0) {	// for wg_fog.cpp (blended layers have a fog colour of their own)
			LevelFogColor = RenderStates[D3DRS_FOGCOLOR];
			LevelFogStart = As_Float(RenderStates[D3DRS_FOGSTART]);
			LevelFogEnd = As_Float(RenderStates[D3DRS_FOGEND]);
			LevelFogValid = true;
		}
		ShadowCaster caster;
		caster.Vertices = vertices;
		caster.Indices = indices;
		caster.VertexOffset = vertex_offset;
		caster.FirstIndex = first_index;
		caster.IndexCount = index_count;
		caster.FirstVertex = first_vertex;
		caster.Topology = type;
		caster.Wide = index_size == 4;
		Note_Caster(caster, vertex_begin, num_vertices);
	}
	if (TraceMode == RhiTraceMode::SHADOW_ONLY) {
		return D3D_OK;
	}
	int kind = 0;			// Draw.soft.y in the shader
	Special special = Special::NONE;
	if (sky == 2 && Prepare_Clouds()) {
		special = Special::CLOUDS;
	} else if (sky == 3) {
		kind = 6;
	} else if (water && Prepare_Water()) {
		special = Special::WATER;
		kind = RenderStates[D3DRS_ALPHABLENDENABLE] == 0 ? 3 : RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE ? 4 : 5;
	} else if (!water && Particle_Kind() != 0 && Copy_Scene_Depth()) {
		special = Prepare_Smoke() ? Special::SMOKE : Special::PARTICLE;
		kind = Particle_Kind();
	}
	WGPURenderPipeline pipeline = Get_Pipeline(type, *target, special);
	if (pipeline == nullptr) {
		return D3D_OK;
	}

	/*
	** Constants
	*/
	DrawConstants c;
	memset(&c, 0, sizeof(c));
	const D3DMATRIX &view = Transforms[D3DTS_VIEW];
	c.world_view = Multiply(Transforms[D3DTS_WORLD], view);
	c.proj = Transforms[D3DTS_PROJECTION];
	c.normal_matrix = Normal_Matrix(c.world_view);
	c.tex_matrix[0] = Transforms[D3DTS_TEXTURE0];
	c.tex_matrix[1] = Transforms[D3DTS_TEXTURE1];
	c.mat_diffuse = To_Vec4(Material.Diffuse);
	c.mat_ambient = To_Vec4(Material.Ambient);
	c.mat_specular = To_Vec4(Material.Specular);
	c.mat_emissive = To_Vec4(Material.Emissive);
	c.global_ambient = To_Vec4(D3DCOLOR(RenderStates[D3DRS_AMBIENT]));
	c.fog_params = { As_Float(RenderStates[D3DRS_FOGSTART]), As_Float(RenderStates[D3DRS_FOGEND]), As_Float(RenderStates[D3DRS_FOGDENSITY]), 0.0f };
	c.fog_color = To_Vec4(D3DCOLOR(RenderStates[D3DRS_FOGCOLOR]));
	c.tfactor = To_Vec4(D3DCOLOR(RenderStates[D3DRS_TEXTUREFACTOR]));
	c.misc = { Material.Power, float(RenderStates[D3DRS_ALPHAREF] & 0xFF), 1.0f / float(viewport.Width), -1.0f / float(viewport.Height) };

	const VertexLayout layout = Decode_FVF(FVF);
	int vs = 0;
	if (RenderStates[D3DRS_LIGHTING]) vs |= VS_LIGHTING;
	if (RenderStates[D3DRS_NORMALIZENORMALS]) vs |= VS_NORMALIZE;
	if (RenderStates[D3DRS_LOCALVIEWER]) vs |= VS_LOCAL_VIEWER;
	if (RenderStates[D3DRS_SPECULARENABLE]) vs |= VS_SPECULAR;
	if (RenderStates[D3DRS_COLORVERTEX]) vs |= VS_COLOR_VERTEX;
	if (RenderStates[D3DRS_RANGEFOGENABLE]) vs |= VS_RANGE_FOG;
	if (layout.HasNormal) vs |= VS_HAS_NORMAL;
	if (layout.HasDiffuse) vs |= VS_HAS_DIFFUSE;
	if (layout.HasSpecular) vs |= VS_HAS_SPECULAR;
	const bool fog = RenderStates[D3DRS_FOGENABLE] != 0;
	const DWORD fog_mode = RenderStates[D3DRS_FOGTABLEMODE] != D3DFOG_NONE ? RenderStates[D3DRS_FOGTABLEMODE] : RenderStates[D3DRS_FOGVERTEXMODE];
	if (fog && fog_mode != D3DFOG_NONE) vs |= VS_FOG;

	if ((vs & VS_LIGHTING) && DrawLighting == RhiDrawLighting::DYNAMIC) {
		WorldAmbient = RenderStates[D3DRS_AMBIENT];		// for smoke, which isn't lit by the engine
	}
	int light_count = 0;		// in camera space
	int sun = -1;
	if (vs & VS_LIGHTING) {
		for (int i = 0; i < 8 && light_count < 4; ++i) {
			if (!LightEnabled[i]) {
				continue;
			}
			const D3DLIGHT9 &l = Lights[i];
			if (marks && WaterSun[3] > 0.0f && l.Type == D3DLIGHT_DIRECTIONAL) {
				const float length = std::sqrt(l.Direction.x * l.Direction.x + l.Direction.y * l.Direction.y + l.Direction.z * l.Direction.z);
				if (length > 1e-6f && -(l.Direction.x * WaterSun[0] + l.Direction.y * WaterSun[1] + l.Direction.z * WaterSun[2]) > 0.99f * length) {
					sun = light_count;
				}
			}
			LightConstants &out = c.lights[light_count++];
			out.diffuse = To_Vec4(l.Diffuse);
			out.specular = To_Vec4(l.Specular);
			out.ambient = To_Vec4(l.Ambient);
			out.position = Transform_Point(l.Position, view);
			out.position.w = float(l.Type);
			out.direction = Transform_Direction(l.Direction, view);
			out.direction.w = l.Type == D3DLIGHT_DIRECTIONAL ? 1e30f : l.Range;
			out.attenuation = { l.Attenuation0, l.Attenuation1, l.Attenuation2, l.Falloff };
			out.spot = { std::cos(l.Theta * 0.5f), std::cos(l.Phi * 0.5f), 0.0f, 0.0f };
		}
	}
	c.vs_flags = { vs, int(fog_mode), light_count, 0 };
	c.mat_sources = { int(RenderStates[D3DRS_AMBIENTMATERIALSOURCE]), int(RenderStates[D3DRS_DIFFUSEMATERIALSOURCE]),
		int(RenderStates[D3DRS_SPECULARMATERIALSOURCE]), int(RenderStates[D3DRS_EMISSIVEMATERIALSOURCE]) };

	for (int stage = 0; stage < 2; ++stage) {
		const DWORD *ts = StageStates[stage];
		const DWORD *ss = SamplerStates[stage];
		const DWORD index = ts[D3DTSS_TEXCOORDINDEX] & 0xFFFF;
		const int input_count = index < 8 && layout.TexCoordCounts[index] ? layout.TexCoordCounts[index] : 2;
		c.tex_gen[stage] = { int(index), int(ts[D3DTSS_TEXCOORDINDEX] >> 16), int(ts[D3DTSS_TEXTURETRANSFORMFLAGS]), input_count };
		c.stage_color[stage] = { int(ts[D3DTSS_COLOROP]), int(ts[D3DTSS_COLORARG1]), int(ts[D3DTSS_COLORARG2]), int(ts[D3DTSS_COLORARG0]) };
		c.stage_alpha[stage] = { int(ts[D3DTSS_ALPHAOP]), int(ts[D3DTSS_ALPHAARG1]), int(ts[D3DTSS_ALPHAARG2]), int(ts[D3DTSS_ALPHAARG0]) };
		c.stage_misc[stage] = { int(ts[D3DTSS_RESULTARG]), images[stage] != nullptr ? 1 : 0,
			(ss[D3DSAMP_ADDRESSU] == D3DTADDRESS_BORDER ? 1 : 0) | (ss[D3DSAMP_ADDRESSV] == D3DTADDRESS_BORDER ? 2 : 0), 0 };
		c.bump_matrix[stage] = { As_Float(ts[D3DTSS_BUMPENVMAT00]), As_Float(ts[D3DTSS_BUMPENVMAT01]), As_Float(ts[D3DTSS_BUMPENVMAT10]), As_Float(ts[D3DTSS_BUMPENVMAT11]) };
		c.bump_luminance[stage] = { As_Float(ts[D3DTSS_BUMPENVLSCALE]), As_Float(ts[D3DTSS_BUMPENVLOFFSET]), 0.0f, 0.0f };
		c.border_color[stage] = To_Vec4(D3DCOLOR(ss[D3DSAMP_BORDERCOLOR]));
	}
	c.sampler_misc = { As_Float(SamplerStates[0][D3DSAMP_MIPMAPLODBIAS]), As_Float(SamplerStates[1][D3DSAMP_MIPMAPLODBIAS]), 0.0f, 0.0f };
	c.soft = { Soft_Fade(), float(kind), kind == 6 ? GetSunThroughClouds(nullptr) : kind == 5 && StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] == 0 ? 1.0f : 0.0f,
		Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Water ? 1.0f : 0.0f };
	if (marks) {
		// (the weapon in first person is drawn with a camera of its own: its depth says nothing about where it is)
		const bool in_world = TraceMode == RhiTraceMode::NORMAL && memcmp(&view, &WorldView, sizeof(view)) == 0;
		const bool lit_now = DrawLighting == RhiDrawLighting::DYNAMIC || (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0;
		c.mark = { float(sun), !in_world ? 0.0f : lit_now ? 1.0f : 0.5f, 0.5f, !lit_now || (vs & VS_LIGHTING) ? 1.0f : 0.0f };
	}
	c.ps_flags = { RenderStates[D3DRS_ALPHATESTENABLE] ? int(RenderStates[D3DRS_ALPHAFUNC]) : 0, fog ? 1 : 0, RenderStates[D3DRS_SPECULARENABLE] ? 1 : 0, Alpha_To_Coverage(*target) ? 1 : 0 };

	uint32_t constants_offset = LastConstants;
	if (LastConstants == ~0u || memcmp(Constants.Cpu.data() + LastConstants, &c, sizeof(c)) != 0) {
		memcpy(Allocate(Constants, sizeof(c), CONSTANTS_ALIGNMENT, constants_offset), &c, sizeof(c));
		LastConstants = constants_offset;
	}

	/*
	** Record
	*/
	if (!Begin_Rendering()) {
		return D3D_OK;
	}
	if (pipeline != BoundPipeline) {
		wgpuRenderPassEncoderSetPipeline(Pass, pipeline);
		BoundPipeline = pipeline;
	}
	if (constants_offset != BoundConstants) {
		wgpuRenderPassEncoderSetBindGroup(Pass, 0, ConstantsGroup, 1, &constants_offset);
		BoundConstants = constants_offset;
	}
	WGPUBindGroup textures = Get_Texture_Group(images[0] != nullptr ? *images[0] : Dummy, images[1] != nullptr ? *images[1] : Dummy, Get_Sampler(0), Get_Sampler(1));
	if (textures != BoundTextures) {
		wgpuRenderPassEncoderSetBindGroup(Pass, 1, textures, 0, nullptr);
		BoundTextures = textures;
	}
	if (special != Special::NONE) {
		WGPUBindGroup copies = special == Special::WATER ? WaterGroup : special == Special::CLOUDS ? CloudGroup : special == Special::SMOKE ? SmokeGroup : DepthCopyGroup;
		if (copies != BoundSceneCopies) {
			wgpuRenderPassEncoderSetBindGroup(Pass, 2, copies, 0, nullptr);
			BoundSceneCopies = copies;
		}
	}
	if (vertices != BoundVertices || vertex_offset != BoundVertexOffset) {
		if (BoundVertices == nullptr) {
			wgpuRenderPassEncoderSetVertexBuffer(Pass, 1, DefaultAttributes, 0, WGPU_WHOLE_SIZE);
		}
		wgpuRenderPassEncoderSetVertexBuffer(Pass, 0, vertices, vertex_offset, WGPU_WHOLE_SIZE);
		BoundVertices = vertices;
		BoundVertexOffset = vertex_offset;
	}
	if (indices != BoundIndices || (index_size == 4) != BoundWideIndices) {
		wgpuRenderPassEncoderSetIndexBuffer(Pass, indices, index_size == 4 ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16, 0, WGPU_WHOLE_SIZE);
		BoundIndices = indices;
		BoundWideIndices = index_size == 4;
	}
	if (memcmp(&viewport, &BoundViewport, sizeof(viewport)) != 0) {
		wgpuRenderPassEncoderSetViewport(Pass, float(viewport.X), float(viewport.Y), float(viewport.Width), float(viewport.Height), viewport.MinZ, viewport.MaxZ);
		BoundViewport = viewport;
	}
	if (RenderStates[D3DRS_STENCILENABLE] && (RenderStates[D3DRS_STENCILREF] & 255) != BoundStencilRef) {
		BoundStencilRef = RenderStates[D3DRS_STENCILREF] & 255;
		wgpuRenderPassEncoderSetStencilReference(Pass, BoundStencilRef);
	}
	if (RenderStates[D3DRS_ALPHABLENDENABLE] && RenderStates[D3DRS_BLENDFACTOR] != BoundBlendFactor) {
		BoundBlendFactor = RenderStates[D3DRS_BLENDFACTOR];
		const Vec4 factor = To_Vec4(D3DCOLOR(BoundBlendFactor));
		const WGPUColor constant = { factor.x, factor.y, factor.z, factor.w };
		wgpuRenderPassEncoderSetBlendConstant(Pass, &constant);
	}
	wgpuRenderPassEncoderDrawIndexed(Pass, index_count, 1, first_index, first_vertex, 0);
	return D3D_OK;
}

} // namespace wgrhi
