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
** WebGPU backend: the world pass (RhiRenderPhase::WORLD).
**
** The engine brackets the 3D world of a frame with SetRenderPhase(WORLD) ... SetRenderPhase(DEFAULT). If an effect
** needs it, everything drawn to the back buffer in between goes to SceneColor/SceneDepth instead, which can have
** several samples per pixel and light brighter than white (HDR). At the end the result is put into the back buffer,
** and the HUD follows on top.
** Shadows and darker corners are added to that picture on the way (wg_shadows.cpp).
** With all effects off the world is drawn into the back buffer directly, like in the original.
*/

#include "wg_device.h"
#include "wg_scene_shaders.h"

namespace wgrhi {

namespace {

const unsigned ANTIALIASING_SAMPLES = 4;		// the only number WebGPU has besides 1
const float BLOOM_STRENGTH = 2.0f;
const float BLOOM_THRESHOLD = 0.8f;		// light above this glows
const float TONE_SHOULDER = 0.9f;		// colours below this stay as they are
const float EXPOSURE = 1.0f;

} // namespace

bool Device::Ensure_Scene_Targets(void)
{
	const GpuImage *back = BackBuffer->Get_Gpu_Image();
	const bool hdr = Rhi_Get_Enhancement(RhiEnhancement::HDR);
	const WGPUTextureFormat format = hdr ? WGPUTextureFormat_RGBA16Float : back->Format;
	const unsigned samples = Rhi_Get_Enhancement(RhiEnhancement::ANTIALIASING) ? ANTIALIASING_SAMPLES : 1;
	const bool reflections = Rhi_Get_Enhancement(RhiEnhancement::REFLECTIONS);
	const bool fog = Rhi_Get_Enhancement(RhiEnhancement::VOLUMETRIC_FOG);
	const bool marks = Rhi_Get_Enhancement(RhiEnhancement::SUN_SHADOWS) || Rhi_Get_Enhancement(RhiEnhancement::AMBIENT_OCCLUSION) || Rhi_Get_Enhancement(RhiEnhancement::WEATHER) || fog || reflections;
	const bool soft = Rhi_Get_Enhancement(RhiEnhancement::SOFT_PARTICLES) || fog;		// these read the depth
	const bool water = Rhi_Get_Enhancement(RhiEnhancement::WATER);
	const bool weather = Rhi_Get_Enhancement(RhiEnhancement::WEATHER);
	const bool plants = Rhi_Get_Enhancement(RhiEnhancement::GRASS);
	const bool behind = water || weather || reflections;		// they look at the picture drawn so far
	if (samples == 1 && !hdr && !marks && !soft && !behind && !plants) {
		Destroy_Scene_Targets();
		return false;
	}
	if (SceneColor.Texture != nullptr && SceneColor.Width == back->Width && SceneColor.Height == back->Height && SceneColor.Samples == samples && SceneColor.Format == format && (SceneMarks.Texture != nullptr) == marks &&
		(DepthCopy.Texture != nullptr) == (soft || behind) && (SceneBehind.Texture != nullptr) == behind) {
		return true;
	}
	Destroy_Scene_Targets();
	const WGPUTextureUsage readable = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
	if (hdr && samples > 1 && !Create_Image(SceneResolved, format, back->Width, back->Height, 1, readable)) {
		return false;
	}
	if (marks && !Create_Image(SceneMarks, WGPUTextureFormat_RGBA8Unorm, back->Width, back->Height, 1, readable, samples)) {
		return false;
	}
	if (behind && !Create_Image(SceneBehind, format, back->Width, back->Height, 1, readable)) {
		return false;
	}
	if ((soft || behind) && !Create_Image(DepthCopy, WGPUTextureFormat_R32Float, back->Width, back->Height, 1, readable)) {
		return false;
	}
	return Create_Image(SceneColor, format, back->Width, back->Height, 1, samples > 1 ? WGPUTextureUsage_RenderAttachment : readable, samples) &&
		Create_Image(SceneDepth, WGPUTextureFormat_Depth24PlusStencil8, back->Width, back->Height, 1, marks || soft || behind ? readable : WGPUTextureUsage_RenderAttachment, samples);
}

void Device::Destroy_Scene_Targets(void)
{
	Destroy_Image(SceneColor);
	Destroy_Image(SceneDepth);
	Destroy_Image(SceneResolved);
	Destroy_Image(SceneMarks);
	Destroy_Particle_Targets();
	Destroy_Water_Targets();
	Destroy_Reflection_Targets();
	for (int i = 0; i < BLOOM_LEVELS; ++i) {
		Destroy_Image(BloomDown[i]);
		Destroy_Image(BloomUp[i]);
	}
}

// Averages the samples of the scene into 'target'; 'keep': more will be drawn to it.
void Device::Resolve_Scene(GpuImage &target, bool keep)
{
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = SceneColor.AttachmentView;
	attachment.resolveTarget = target.AttachmentView;
	attachment.loadOp = WGPULoadOp_Load;
	attachment.storeOp = keep ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = &attachment;
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}
	WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	wgpuRenderPassEncoderEnd(pass);
	wgpuRenderPassEncoderRelease(pass);
}

// HDR: puts the scene, plus a glow around its bright parts, into the back buffer's 0..1. Same steps and values as
// in the Vulkan backend (../vulkan/vk_hdr.cpp).
bool Device::Tone_Map(GpuImage &source, GpuImage &target)
{
	if (ToneMapModule == nullptr) {
		BloomDownModule = Create_Module(Dev, BloomDownShader);
		BloomUpModule = Create_Module(Dev, BloomUpShader);
		ToneMapModule = Create_Module(Dev, ToneMapShader);
	}
	int levels = 0;
	for (unsigned w = source.Width, h = source.Height; levels < BLOOM_LEVELS && w >= 16 && h >= 16; ++levels) {
		w = (w + 1) / 2;
		h = (h + 1) / 2;
		if (BloomDown[levels].Texture == nullptr) {
			const WGPUTextureUsage usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
			if (!Create_Image(BloomDown[levels], WGPUTextureFormat_RGBA16Float, w, h, 1, usage) || !Create_Image(BloomUp[levels], WGPUTextureFormat_RGBA16Float, w, h, 1, usage)) {
				return false;
			}
		}
	}
	if (levels < 2) {
		return false;
	}
	for (int i = 0; i < levels; ++i) {
		Filter(BloomDownModule, BloomDown[i], i == 0 ? source : BloomDown[i - 1], Dummy, i == 0 ? 1.0f : 0.0f, BLOOM_THRESHOLD, BLOOM_THRESHOLD * 0.5f, 0.0f);
	}
	for (int i = levels - 2; i >= 0; --i) {
		Filter(BloomUpModule, BloomUp[i], i == levels - 2 ? BloomDown[levels - 1] : BloomUp[i + 1], BloomDown[i], 1.0f, 0.0f, 0.0f, 0.0f);
	}
	Filter(ToneMapModule, target, source, BloomUp[0], BLOOM_STRENGTH / float(BLOOM_LEVELS), TONE_SHOULDER, EXPOSURE, 0.5f);
	return true;
}

void Device::SetRenderPhase(RhiRenderPhase phase)
{
	if (phase == Phase) {
		return;
	}
	Draw_Fog();			// over the world, if that is what ends here
	Phase = phase;
	WorldCameraKnown = OpaqueDone = DepthCopyReady = SmokeReady = WaterReady = CloudsDrawn = false;
	Drop_Waiting_Water();
	GrassDraws.clear();
	if (phase == RhiRenderPhase::WORLD) {
		LevelFogValid = false;
		if (RenderTarget != BackBuffer || !Ensure_Scene_Targets()) {
			return;
		}
		if (Pass != nullptr) {
			End_Rendering();
		}
		// What was cleared in the back buffer is cleared here instead; anything else in it is taken along.
		// The depth can't be copied, but the world always starts with an empty one.
		const DWORD cleared = PendingClear;
		if (!(cleared & D3DCLEAR_TARGET)) {
			PendingClear = 0;
			Blit(SceneColor.AttachmentView, SceneColor.Format, SceneColor.Width, SceneColor.Height, nullptr, *BackBuffer->Get_Gpu_Image(), nullptr, false, false, SceneColor.Samples);
		}
		if (!(cleared & D3DCLEAR_ZBUFFER)) {
			ClearZ = 1.0f;
		}
		if (!(cleared & D3DCLEAR_STENCIL)) {
			ClearStencil = 0;
		}
		PendingClear = cleared | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL;
		InScene = true;
	} else if (InScene) {
		End_Rendering();
		InScene = Marking = false;
		GpuImage &back = *BackBuffer->Get_Gpu_Image();
		if (SceneColor.Format != back.Format) {
			if (SceneColor.Samples > 1) {
				Resolve_Scene(SceneResolved);
			}
			Tone_Map(SceneColor.Samples > 1 ? SceneResolved : SceneColor, back);
		} else if (SceneColor.Samples == 1) {
			Blit(back.AttachmentView, back.Format, back.Width, back.Height, nullptr, SceneColor, nullptr, false, false);
		} else {
			Resolve_Scene(back);
		}
		PendingClear = D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL;		// the HUD isn't hidden by the world
		ClearZ = 1.0f;
		ClearStencil = 0;
	}
}

} // namespace wgrhi
