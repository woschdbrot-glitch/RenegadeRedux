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
** several samples per pixel. At the end the result is put into the back buffer, and the HUD follows on top.
** With all effects off the world is drawn into the back buffer directly, like in the original.
*/

#include "wg_device.h"

namespace wgrhi {

namespace {

const unsigned ANTIALIASING_SAMPLES = 4;		// the only number WebGPU has besides 1

} // namespace

bool Device::Ensure_Scene_Targets(void)
{
	const GpuImage *back = BackBuffer->Get_Gpu_Image();
	const unsigned samples = Rhi_Get_Enhancement(RhiEnhancement::ANTIALIASING) ? ANTIALIASING_SAMPLES : 1;
	if (samples == 1) {
		Destroy_Scene_Targets();
		return false;
	}
	if (SceneColor.Texture != nullptr && SceneColor.Width == back->Width && SceneColor.Height == back->Height && SceneColor.Samples == samples) {
		return true;
	}
	Destroy_Scene_Targets();
	return Create_Image(SceneColor, back->Format, back->Width, back->Height, 1, WGPUTextureUsage_RenderAttachment, samples) &&
		Create_Image(SceneDepth, WGPUTextureFormat_Depth24PlusStencil8, back->Width, back->Height, 1, WGPUTextureUsage_RenderAttachment, samples);
}

void Device::Destroy_Scene_Targets(void)
{
	Destroy_Image(SceneColor);
	Destroy_Image(SceneDepth);
}

// Averages the samples of the scene into 'target'.
void Device::Resolve_Scene(GpuImage &target)
{
	WGPURenderPassColorAttachment attachment = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
	attachment.view = SceneColor.AttachmentView;
	attachment.resolveTarget = target.AttachmentView;
	attachment.loadOp = WGPULoadOp_Load;
	attachment.storeOp = WGPUStoreOp_Discard;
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

void Device::SetRenderPhase(RhiRenderPhase phase)
{
	if (phase == Phase) {
		return;
	}
	Phase = phase;
	if (phase == RhiRenderPhase::WORLD) {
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
		InScene = false;
		Resolve_Scene(*BackBuffer->Get_Gpu_Image());
		PendingClear = D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL;		// the HUD isn't hidden by the world
		ClearZ = 1.0f;
		ClearStencil = 0;
	}
}

} // namespace wgrhi
