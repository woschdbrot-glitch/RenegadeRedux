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
** WebGPU backend: soft particles (RhiEnhancement::SOFT_PARTICLES).
**
** Smoke, dust and fire are flat pictures. Where one cuts into a wall or the ground a hard line shows; it goes away if
** the picture fades out the closer it is to what lies behind it. For that the depth of the opaque world is copied once
** per frame, before the first particle (DepthCopy, one value per pixel), and fragment_soft in wg_shaders.h
** compares with it. The rules are those of the Vulkan backend (../vulkan/vk_draw.cpp). Smoke is lit as well: wg_smoke.cpp.
*/

#include "wg_device.h"

#include <cstring>
#include <string>

namespace wgrhi {

namespace {

const float SOFT_FADE = 0.75f;		// m

const char OneSampleDepth[] = R"wgsl(
@group(0) @binding(0) var depth : texture_depth_2d;
fn farthest(p : vec2i) -> f32 { return textureLoad(depth, p, 0); }
)wgsl";

// The farthest sample: at the edge of something in front, the particle belongs to what is behind it.
const char MultiSampleDepth[] = R"wgsl(
@group(0) @binding(0) var depth : texture_depth_multisampled_2d;
fn farthest(p : vec2i) -> f32 {
	return max(max(textureLoad(depth, p, 0), textureLoad(depth, p, 1)), max(textureLoad(depth, p, 2), textureLoad(depth, p, 3)));
}
)wgsl";

const char CopyDepthShader[] = R"wgsl(
@vertex fn vertex_main(@builtin(vertex_index) i : u32) -> @builtin(position) vec4f {
	return vec4f(f32((i << 1u) & 2u) * 2.0 - 1.0, f32(i & 2u) * 2.0 - 1.0, 0.0, 1.0);
}
@fragment fn fragment_main(@builtin(position) position : vec4f) -> @location(0) vec4f {
	return vec4f(farthest(vec2i(position.xy)), 0.0, 0.0, 1.0);
}
)wgsl";

} // namespace

WGPUBindGroupLayout Create_Texture_Layout(WGPUDevice device, WGPUTextureSampleType type, bool multisampled)
{
	WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
	entry.visibility = WGPUShaderStage_Fragment;
	entry.texture.sampleType = type;
	entry.texture.viewDimension = WGPUTextureViewDimension_2D;
	entry.texture.multisampled = multisampled;
	WGPUBindGroupLayoutDescriptor desc = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
	desc.entryCount = 1;
	desc.entries = &entry;
	return wgpuDeviceCreateBindGroupLayout(device, &desc);
}

WGPUBindGroup Create_Texture_Group(WGPUDevice device, WGPUBindGroupLayout layout, WGPUTextureView view)
{
	WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
	entry.textureView = view;
	WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
	desc.layout = layout;
	desc.entryCount = 1;
	desc.entries = &entry;
	return wgpuDeviceCreateBindGroup(device, &desc);
}

int Surface_Of_Name(const std::string &name);		// wg_reflections.cpp

void Device::SetTextureName(RhiBaseTexture *texture, const char *name)
{
	if (texture == nullptr || name == nullptr || texture->GetType() != D3DRTYPE_TEXTURE) {
		return;
	}
	std::string lower(name);
	for (char &c : lower) {
		c = c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
	}
	auto has = [&lower](const char *word) { return lower.find(word) != std::string::npos; };
	Texture &named = *static_cast<Texture *>(texture);
	named.Name = lower;
	named.Tree = Tree_Kind(lower);
	named.Water = (has("water") || has("wtr") || has("ocean")) && !has("fall") && !has("tib");	// (tiberium pools stay as they are)
	named.Shine = Surface_Of_Name(lower);
	named.WaterMirror = named.Water && has("bump");
	named.Sky = lower.compare(0, 10, "cloudlayer") == 0 ? 1 : lower.compare(0, 4, "sun.") == 0 ? 2 : 0;
	named.Halo = has("halo") || has("flare") || has("flar0");
	if (named.Tree == 0) {			// (Tree_Coverage reads leaves)
		named.Drop_Cpu_Copy();		// the name comes when the picture is complete
	}
}

// Layouts, also needed by the pipelines of the particles.
bool Device::Create_Particle_Resources(void)
{
	if (SoftLayout != nullptr) {
		return true;
	}
	SceneDepthLayout = Create_Texture_Layout(Dev, WGPUTextureSampleType_UnfilterableFloat, false);
	const WGPUBindGroupLayout layouts[3] = { ConstantsLayout, TexturesLayout, SceneDepthLayout };
	WGPUPipelineLayoutDescriptor desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
	desc.bindGroupLayoutCount = 3;
	desc.bindGroupLayouts = layouts;
	SoftLayout = wgpuDeviceCreatePipelineLayout(Dev, &desc);
	return SoftLayout != nullptr;
}

void Device::Destroy_Particle_Targets(void)
{
	Forget_Smoke_Group();
	Forget_Fog_Groups();
	Destroy_Image(DepthCopy);
	for (WGPUBindGroup *group : { &CopyDepthGroup, &DepthCopyGroup }) {
		if (*group != nullptr) {
			wgpuBindGroupRelease(*group);
			*group = nullptr;
		}
	}
}

void Device::Destroy_Particle_Resources(void)
{
	Destroy_Particle_Targets();
	for (int several = 0; several < 2; ++several) {
		if (CopyDepthPipelines[several] != nullptr) {
			wgpuRenderPipelineRelease(CopyDepthPipelines[several]);
			wgpuBindGroupLayoutRelease(CopyDepthLayouts[several]);
			CopyDepthPipelines[several] = nullptr;
		}
	}
	if (SoftLayout != nullptr) {
		wgpuPipelineLayoutRelease(SoftLayout);
		wgpuBindGroupLayoutRelease(SceneDepthLayout);
		SoftLayout = nullptr;
	}
}

// 1: fades by its alpha, 2: fades by its colour (adds light), 0: the draw is no particle.
int Device::Particle_Kind(void) const
{
	const DWORD *rs = RenderStates;
	if (!Rhi_Get_Enhancement(RhiEnhancement::SOFT_PARTICLES) || !OpaqueDone || !World_Redirect() || DepthStencil == nullptr || DepthCopy.Texture == nullptr || Marking) {
		return 0;
	}
	// Not glows (dazzles, lens flares), drawn over everything, nor meshes, nor decals (depth bias).
	if (rs[D3DRS_ALPHABLENDENABLE] == 0 || rs[D3DRS_ZWRITEENABLE] != 0 || rs[D3DRS_ZENABLE] == D3DZB_FALSE || rs[D3DRS_ZFUNC] == D3DCMP_ALWAYS ||
		rs[D3DRS_DEPTHBIAS] != 0 || rs[D3DRS_SLOPESCALEDEPTHBIAS] != 0 || DrawLighting != RhiDrawLighting::UNKNOWN) {
		return 0;
	}
	if (Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Halo) {
		return 0;
	}
	// The weapon in first person has a projection of its own, in which the world's depths mean something else.
	if (memcmp(&Transforms[D3DTS_PROJECTION], &WorldProjection, sizeof(D3DMATRIX)) != 0) {
		return 0;
	}
	return rs[D3DRS_DESTBLEND] == D3DBLEND_ONE ? 2 : rs[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA ? 1 : 0;
}

float Device::Soft_Fade(void) { return SOFT_FADE; }

// Copies the world's depth (once per frame, unless something changes it).
bool Device::Copy_Scene_Depth(void)
{
	if (DepthCopyReady) {
		return true;
	}
	if (!Create_Particle_Resources()) {
		return false;
	}
	const bool several = SceneDepth.Samples > 1;
	WGPURenderPipeline &pipeline = CopyDepthPipelines[several];
	if (pipeline == nullptr) {
		CopyDepthLayouts[several] = Create_Texture_Layout(Dev, WGPUTextureSampleType_Depth, several);
		WGPUPipelineLayoutDescriptor layout_desc = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		layout_desc.bindGroupLayoutCount = 1;
		layout_desc.bindGroupLayouts = &CopyDepthLayouts[several];
		WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(Dev, &layout_desc);
		WGPUShaderModule module = Create_Module(Dev, (std::string(several ? MultiSampleDepth : OneSampleDepth) + CopyDepthShader).c_str());
		WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
		target.format = DepthCopy.Format;
		WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
		fragment.module = module;
		fragment.entryPoint = { "fragment_main", WGPU_STRLEN };
		fragment.targetCount = 1;
		fragment.targets = &target;
		WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
		desc.layout = layout;
		desc.vertex.module = module;
		desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
		desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
		desc.multisample.count = 1;
		desc.multisample.mask = 0xFFFFFFFF;
		desc.fragment = &fragment;
		pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
		wgpuShaderModuleRelease(module);
		wgpuPipelineLayoutRelease(layout);
	}
	if (CopyDepthGroup == nullptr) {
		WGPUTextureViewDescriptor depth_only = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
		depth_only.aspect = WGPUTextureAspect_DepthOnly;
		WGPUTextureView depth = wgpuTextureCreateView(SceneDepth.Texture, &depth_only);
		CopyDepthGroup = Create_Texture_Group(Dev, CopyDepthLayouts[several], depth);
		wgpuTextureViewRelease(depth);
		DepthCopyGroup = Create_Texture_Group(Dev, SceneDepthLayout, DepthCopy.View);
	}
	End_Rendering();
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = DepthCopy.AttachmentView;
	attachment.loadOp = WGPULoadOp_Clear;
	attachment.storeOp = WGPUStoreOp_Store;
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	wgpuRenderPassEncoderSetPipeline(pass, pipeline);
	wgpuRenderPassEncoderSetBindGroup(pass, 0, CopyDepthGroup, 0, nullptr);
	wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
	DepthCopyReady = true;
	return true;
}

} // namespace wgrhi
