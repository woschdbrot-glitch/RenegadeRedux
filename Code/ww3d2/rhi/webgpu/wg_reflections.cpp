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
** WebGPU backend: reflections on metal, polished floors and glass (RhiEnhancement::REFLECTIONS). What the Vulkan backend
** does with ray tracing (../vulkan/shaders/rt_reflect.comp), without it.
**
**  - What a surface is made of is guessed from the name of its texture, as there (Surface_Of_Name). SceneMarks carries it.
**  - After the opaque world is lit, one pass at half the size looks for the mirror image in the picture drawn so far
**    (fragment_find), one puts it on (reflection_*). What is out of sight can't be mirrored and is left out.
** Water and puddles have reflections of their own (wg_water.cpp, wg_weather.cpp).
*/

#include "wg_device.h"
#include "wg_shadow_shaders.h"
#include "wg_water_shader.h"
#include "wg_reflections_shader.h"

#include <string>

namespace wgrhi {

WGPUShaderModule Create_Module(WGPUDevice device, const char *code);		// wg_draw.cpp
WGPUBindGroupLayout Create_Texture_Layout(WGPUDevice device, WGPUTextureSampleType type, bool multisampled);		// wg_particles.cpp
WGPUBindGroup Create_Texture_Group(WGPUDevice device, WGPUBindGroupLayout layout, WGPUTextureView view);

// 0 nothing that reflects, 1 metal, 2 polished, 3 glass; 'name' in lower case. Words as in Rt_Classify_Surface
// (../vulkan/vk_raytrace.cpp).
int Surface_Of_Name(const std::string &name)
{
	auto has = [&name](std::initializer_list<const char *> words) {
		for (const char *word : words) {
			if (name.find(word) != std::string::npos) {
				return true;
			}
		}
		return false;
	};
	if (has({ "rust", "dirt", "drt", "earth", "stone", "wood", "conc", "terra", "grass", "sand", "rock", "mud", "dust", "carpet", "cloth", "bush",
			"tree", "grate", "dmg", "damage", "burn", "scorch", "decal", "rubble", "brick" })) {
		return 0;
	}
	return has({ "glas", "windw", "window" }) ? 3 : has({ "metal", "metl", "mtl", "steel", "chrome", "plate", "alum" }) ? 1 :
		has({ "tile", "flr", "flor", "floor", "marble", "polish" }) ? 2 : 0;
}

// For a of SceneMarks: surface_of in wg_reflections_shader.h. (Rain takes everything above a half as ground.)
float Device::Surface_Mark(void) const
{
	if (Textures[0] == nullptr || Textures[0]->GetType() != D3DRTYPE_TEXTURE) {
		return 1.0f;
	}
	const Texture &texture = *static_cast<const Texture *>(Textures[0]);
	return texture.Water ? 0.0f : texture.Shine == 0 || RenderStates[D3DRS_ALPHATESTENABLE] != 0 ? 1.0f : 0.9f - 0.1f * float(texture.Shine);
}

WGPURenderPipeline Device::Get_Reflection_Pipeline(const char *entry, bool apply)
{
	const bool several = SceneColor.Samples > 1;
	WGPURenderPipeline &pipeline = ReflectionPipelines[std::string(entry) + (several ? "4" : "1") + std::to_string(apply ? int(SceneColor.Format) : 0)];
	if (pipeline != nullptr) {
		return pipeline;
	}
	if (ReflectionModules[several] == nullptr) {
		ReflectionModules[several] = Create_Module(Dev, (std::string(several ? MultiSampleHeader : OneSampleHeader) + ShadingHeader + SceneBehindShader + ReflectionShader).c_str());
		const WGPUBindGroupLayout groups[3] = { ShadingLayouts[several], ReflectionGroupLayout, WaterGroupLayout };
		WGPUPipelineLayoutDescriptor layout = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
		layout.bindGroupLayoutCount = 3;
		layout.bindGroupLayouts = groups;
		ReflectionLayouts[several] = wgpuDeviceCreatePipelineLayout(Dev, &layout);
	}
	WGPUBlendState blending = WGPU_BLEND_STATE_INIT;		// colour + what was there * alpha
	blending.color.operation = blending.alpha.operation = WGPUBlendOperation_Add;
	blending.color.srcFactor = WGPUBlendFactor_One;
	blending.color.dstFactor = WGPUBlendFactor_SrcAlpha;
	blending.alpha.srcFactor = WGPUBlendFactor_Zero;
	blending.alpha.dstFactor = WGPUBlendFactor_One;
	WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
	target.format = apply ? SceneColor.Format : ReflectionHalf.Format;
	target.blend = apply ? &blending : nullptr;
	target.writeMask = WGPUColorWriteMask_All;
	WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
	fragment.module = ReflectionModules[several];
	fragment.entryPoint = { entry, WGPU_STRLEN };
	fragment.targetCount = 1;
	fragment.targets = &target;
	WGPURenderPipelineDescriptor desc = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
	desc.layout = ReflectionLayouts[several];
	desc.vertex.module = ReflectionModules[several];
	desc.vertex.entryPoint = { "vertex_main", WGPU_STRLEN };
	desc.primitive.topology = WGPUPrimitiveTopology_TriangleList;
	desc.multisample.count = apply ? SceneColor.Samples : 1;
	desc.multisample.mask = 0xFFFFFFFF;
	desc.fragment = &fragment;
	pipeline = wgpuDeviceCreateRenderPipeline(Dev, &desc);
	return pipeline;
}

// The camera is in ShadingBuffer already (Shade_World).
void Device::Draw_Reflections(void)
{
	if (!Prepare_Water(true)) {
		return;
	}
	WaterReady = false;			// what follows changes the picture
	const unsigned width = (SceneColor.Width + 1) / 2, height = (SceneColor.Height + 1) / 2;
	if (ReflectionGroupLayout == nullptr) {
		ReflectionGroupLayout = Create_Texture_Layout(Dev, WGPUTextureSampleType_UnfilterableFloat, false);
	}
	if (ReflectionHalf.Width != width || ReflectionHalf.Height != height || ReflectionGroups[1] == nullptr) {
		Destroy_Reflection_Targets();
		if (!Create_Image(ReflectionHalf, WGPUTextureFormat_RGBA16Float, width, height, 1, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding)) {
			return;
		}
		ReflectionGroups[0] = Create_Texture_Group(Dev, ReflectionGroupLayout, Dummy.View);
		ReflectionGroups[1] = Create_Texture_Group(Dev, ReflectionGroupLayout, ReflectionHalf.View);
	}
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	for (const bool apply : { false, true }) {
		WGPURenderPipeline pipelines[2] = { Get_Reflection_Pipeline(apply ? "reflection_pixels" : "fragment_find", apply),
			apply && SceneColor.Samples > 1 ? Get_Reflection_Pipeline("reflection_samples", true) : nullptr };
		WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
		attachment.view = apply ? SceneColor.AttachmentView : ReflectionHalf.AttachmentView;
		attachment.loadOp = apply ? WGPULoadOp_Load : WGPULoadOp_Clear;
		attachment.storeOp = WGPUStoreOp_Store;
		WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
		desc.colorAttachmentCount = 1;
		desc.colorAttachments = &attachment;
		WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
		wgpuRenderPassEncoderSetBindGroup(pass, 0, ShadingGroups[0], 0, nullptr);
		wgpuRenderPassEncoderSetBindGroup(pass, 1, ReflectionGroups[apply], 0, nullptr);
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
}

void Device::Destroy_Reflection_Targets(void)
{
	Destroy_Image(ReflectionHalf);
	for (WGPUBindGroup &group : ReflectionGroups) {
		if (group != nullptr) {
			wgpuBindGroupRelease(group);
			group = nullptr;
		}
	}
}

void Device::Destroy_Reflections(void)
{
	Destroy_Reflection_Targets();
	for (auto &item : ReflectionPipelines) wgpuRenderPipelineRelease(item.second);
	ReflectionPipelines.clear();
	for (int several = 0; several < 2; ++several) {
		if (ReflectionModules[several] != nullptr) wgpuShaderModuleRelease(ReflectionModules[several]);
		if (ReflectionLayouts[several] != nullptr) wgpuPipelineLayoutRelease(ReflectionLayouts[several]);
		ReflectionModules[several] = nullptr;
		ReflectionLayouts[several] = nullptr;
	}
	if (ReflectionGroupLayout != nullptr) {
		wgpuBindGroupLayoutRelease(ReflectionGroupLayout);
		ReflectionGroupLayout = nullptr;
	}
}

} // namespace wgrhi
