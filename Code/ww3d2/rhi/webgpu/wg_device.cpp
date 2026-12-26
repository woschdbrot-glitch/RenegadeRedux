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
** WebGPU backend: device, recording, clears, copies and presentation. State, copies between CPU images and resource
** creation work like in the Vulkan backend (../vulkan/vk_device.cpp).
*/

#include "wg_device.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace wgrhi {

/*
** State
*/
void Device::Set_Default_State(void)
{
	for (D3DMATRIX &m : Transforms) {
		memset(&m, 0, sizeof(m));
		m._11 = m._22 = m._33 = m._44 = 1.0f;
	}
	memset(RenderStates, 0, sizeof(RenderStates));
	const float one = 1.0f, sixty_four = 64.0f;
	DWORD one_bits, sixty_four_bits;
	memcpy(&one_bits, &one, 4);
	memcpy(&sixty_four_bits, &sixty_four, 4);
	RenderStates[D3DRS_ZENABLE] = Params.EnableAutoDepthStencil ? D3DZB_TRUE : D3DZB_FALSE;
	RenderStates[D3DRS_FILLMODE] = D3DFILL_SOLID;
	RenderStates[D3DRS_SHADEMODE] = D3DSHADE_GOURAUD;
	RenderStates[D3DRS_ZWRITEENABLE] = TRUE;
	RenderStates[D3DRS_LASTPIXEL] = TRUE;
	RenderStates[D3DRS_SRCBLEND] = D3DBLEND_ONE;
	RenderStates[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
	RenderStates[D3DRS_CULLMODE] = D3DCULL_CCW;
	RenderStates[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
	RenderStates[D3DRS_ALPHAFUNC] = D3DCMP_ALWAYS;
	RenderStates[D3DRS_FOGEND] = one_bits;
	RenderStates[D3DRS_FOGDENSITY] = one_bits;
	RenderStates[D3DRS_STENCILFAIL] = D3DSTENCILOP_KEEP;
	RenderStates[D3DRS_STENCILZFAIL] = D3DSTENCILOP_KEEP;
	RenderStates[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
	RenderStates[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
	RenderStates[D3DRS_STENCILMASK] = 0xFFFFFFFF;
	RenderStates[D3DRS_STENCILWRITEMASK] = 0xFFFFFFFF;
	RenderStates[D3DRS_TEXTUREFACTOR] = 0xFFFFFFFF;
	RenderStates[D3DRS_LIGHTING] = TRUE;
	RenderStates[D3DRS_COLORVERTEX] = TRUE;
	RenderStates[D3DRS_LOCALVIEWER] = TRUE;
	RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
	RenderStates[D3DRS_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
	RenderStates[D3DRS_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
	RenderStates[D3DRS_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
	RenderStates[D3DRS_POINTSIZE] = one_bits;
	RenderStates[D3DRS_POINTSIZE_MIN] = one_bits;
	RenderStates[D3DRS_POINTSCALE_A] = one_bits;
	RenderStates[D3DRS_POINTSIZE_MAX] = sixty_four_bits;
	RenderStates[D3DRS_MULTISAMPLEANTIALIAS] = TRUE;
	RenderStates[D3DRS_MULTISAMPLEMASK] = 0xFFFFFFFF;
	RenderStates[D3DRS_COLORWRITEENABLE] = 0xF;
	RenderStates[D3DRS_BLENDOP] = D3DBLENDOP_ADD;
	RenderStates[D3DRS_CCW_STENCILFAIL] = D3DSTENCILOP_KEEP;
	RenderStates[D3DRS_CCW_STENCILZFAIL] = D3DSTENCILOP_KEEP;
	RenderStates[D3DRS_CCW_STENCILPASS] = D3DSTENCILOP_KEEP;
	RenderStates[D3DRS_CCW_STENCILFUNC] = D3DCMP_ALWAYS;
	RenderStates[D3DRS_COLORWRITEENABLE1] = 0xF;
	RenderStates[D3DRS_COLORWRITEENABLE2] = 0xF;
	RenderStates[D3DRS_COLORWRITEENABLE3] = 0xF;
	RenderStates[D3DRS_BLENDFACTOR] = 0xFFFFFFFF;
	RenderStates[D3DRS_SRCBLENDALPHA] = D3DBLEND_ONE;
	RenderStates[D3DRS_DESTBLENDALPHA] = D3DBLEND_ZERO;
	RenderStates[D3DRS_BLENDOPALPHA] = D3DBLENDOP_ADD;

	memset(StageStates, 0, sizeof(StageStates));
	for (DWORD stage = 0; stage < 8; ++stage) {
		DWORD *ts = StageStates[stage];
		ts[D3DTSS_COLOROP] = stage == 0 ? D3DTOP_MODULATE : D3DTOP_DISABLE;
		ts[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
		ts[D3DTSS_COLORARG2] = D3DTA_CURRENT;
		ts[D3DTSS_ALPHAOP] = stage == 0 ? D3DTOP_SELECTARG1 : D3DTOP_DISABLE;
		ts[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
		ts[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
		ts[D3DTSS_TEXCOORDINDEX] = stage;
		ts[D3DTSS_TEXTURETRANSFORMFLAGS] = D3DTTFF_DISABLE;
		ts[D3DTSS_COLORARG0] = D3DTA_CURRENT;
		ts[D3DTSS_ALPHAARG0] = D3DTA_CURRENT;
		ts[D3DTSS_RESULTARG] = D3DTA_CURRENT;
	}
	memset(SamplerStates, 0, sizeof(SamplerStates));
	for (DWORD sampler = 0; sampler < 8; ++sampler) {
		DWORD *ss = SamplerStates[sampler];
		ss[D3DSAMP_ADDRESSU] = D3DTADDRESS_WRAP;
		ss[D3DSAMP_ADDRESSV] = D3DTADDRESS_WRAP;
		ss[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
		ss[D3DSAMP_MAGFILTER] = D3DTEXF_POINT;
		ss[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
		ss[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
		ss[D3DSAMP_MAXANISOTROPY] = 1;
	}
	memset(&Material, 0, sizeof(Material));
	memset(Lights, 0, sizeof(Lights));
	memset(LightEnabled, 0, sizeof(LightEnabled));
}

/*
** Device: creation / destruction
*/
Device::Device(WGPUDevice device, D3DPRESENT_PARAMETERS *params, HRESULT *result) :
	Dev(device),
	Params(*params)
{
	for (int i = 0; i < 64; ++i) {
		Ramp[i][0] = Ramp[i][1] = Ramp[i][2] = Ramp[i][3] = float(i) / 63.0f;
	}
	Set_Default_State();
	*result = D3DERR_NOTAVAILABLE;
	if (Dev == nullptr) {
		return;
	}
	Queue = wgpuDeviceGetQueue(Dev);
	HasBc = wgpuDeviceHasFeature(Dev, WGPUFeatureName_TextureCompressionBC) != 0;

	Instance = wgpuCreateInstance(nullptr);
	WGPUEmscriptenSurfaceSourceCanvasHTMLSelector selector = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
	selector.selector = { "#canvas", WGPU_STRLEN };
	WGPUSurfaceDescriptor surface = WGPU_SURFACE_DESCRIPTOR_INIT;
	surface.nextInChain = &selector.chain;
	Canvas = wgpuInstanceCreateSurface(Instance, &surface);

	if (Canvas != nullptr && Create_Draw_Resources() && Create_Default_Targets()) {
		*params = Params;
		*result = D3D_OK;
		Log("%u x %u, compressed textures %s\n", Params.BackBufferWidth, Params.BackBufferHeight, HasBc ? "yes" : "no");
	}
}

Device::~Device()
{
	if (Dev == nullptr) {
		return;
	}
	Flush();
	for (DWORD stage = 0; stage < 8; ++stage) {
		SetTexture(stage, nullptr);
	}
	for (Surface *surface : { RenderTarget, DepthStencil, BackBuffer, AutoDepth }) {
		if (surface != nullptr) {
			surface->Release();
		}
	}
	RenderTarget = DepthStencil = nullptr;
	Destroy_Image(FittingDepth);
	Destroy_Scene_Targets();
	Destroy_Shadow_Resources();
	Destroy_Draw_Resources();
	Flush();
	if (Canvas != nullptr) {
		wgpuSurfaceRelease(Canvas);
	}
	wgpuInstanceRelease(Instance);
	wgpuQueueRelease(Queue);
}

ULONG Device::Release(void)
{
	const ULONG refs = --Refs;
	if (refs == 0) {
		Refs = 0x40000000;		// the resources let go below refer to the device
		delete this;
	}
	return refs;
}

bool Device::Create_Default_Targets(void)
{
	if (Params.BackBufferWidth == 0 || Params.BackBufferHeight == 0) {
		Get_Canvas_Size(Params.BackBufferWidth, Params.BackBufferHeight);
	}
	D3DSURFACE_DESC desc = {};
	desc.Format = Params.BackBufferFormat;
	desc.Type = D3DRTYPE_SURFACE;
	desc.Usage = D3DUSAGE_RENDERTARGET;
	desc.Pool = D3DPOOL_DEFAULT;
	desc.Width = Params.BackBufferWidth;
	desc.Height = Params.BackBufferHeight;
	if (BackBuffer != nullptr) {
		BackBuffer->Resize_Gpu(desc);
	} else {
		BackBuffer = new Surface(this, desc, true, true);
	}
	if (Params.EnableAutoDepthStencil) {
		desc.Format = Params.AutoDepthStencilFormat;
		desc.Usage = D3DUSAGE_DEPTHSTENCIL;
		if (AutoDepth != nullptr) {
			AutoDepth->Resize_Gpu(desc);
		} else {
			AutoDepth = new Surface(this, desc, true, true);
		}
	}
	// D3D9: after creation and reset the default targets are bound and the viewport covers them.
	SetRenderTarget(0, BackBuffer);
	SetDepthStencilSurface(AutoDepth);
	return BackBuffer->Get_Gpu_Image()->Texture != nullptr;
}

HRESULT Device::Reset(D3DPRESENT_PARAMETERS *params)
{
	Flush();
	InScene = false;
	Marking = false;
	Phase = RhiRenderPhase::DEFAULT;
	Params = *params;
	Set_Default_State();
	if (!Create_Default_Targets()) {
		return D3DERR_DEVICELOST;
	}
	*params = Params;
	return D3D_OK;
}

HRESULT Device::GetDisplayMode(UINT, D3DDISPLAYMODE *mode)
{
	*mode = { Params.BackBufferWidth, Params.BackBufferHeight, 60, D3DFMT_X8R8G8B8 };
	return D3D_OK;
}

void Device::SetGammaRamp(UINT, DWORD, const D3DGAMMARAMP *ramp)
{
	for (int i = 0; i < 64; ++i) {
		const int entry = i * 255 / 63;
		Ramp[i][0] = ramp->red[entry] / 65535.0f;
		Ramp[i][1] = ramp->green[entry] / 65535.0f;
		Ramp[i][2] = ramp->blue[entry] / 65535.0f;
	}
}

/*
** GPU objects
*/
bool Device::Create_Image(GpuImage &image, WGPUTextureFormat format, unsigned width, unsigned height, unsigned levels, WGPUTextureUsage usage, unsigned samples)
{
	WGPUTextureDescriptor desc = WGPU_TEXTURE_DESCRIPTOR_INIT;
	desc.usage = usage;
	desc.dimension = WGPUTextureDimension_2D;
	desc.size = { width, height, 1 };
	desc.format = format;
	desc.mipLevelCount = levels;
	desc.sampleCount = samples;
	image = GpuImage();
	image.Texture = wgpuDeviceCreateTexture(Dev, &desc);
	if (image.Texture == nullptr) {
		return false;
	}
	image.Format = format;
	image.Width = width;
	image.Height = height;
	image.Levels = levels;
	image.Samples = samples;
	image.Id = NextImageId++;
	if (usage & WGPUTextureUsage_TextureBinding) {
		image.View = wgpuTextureCreateView(image.Texture, nullptr);
	}
	if (usage & WGPUTextureUsage_RenderAttachment) {
		WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
		view.mipLevelCount = 1;
		image.AttachmentView = wgpuTextureCreateView(image.Texture, &view);
	}
	return true;
}

void Device::Destroy_Image(GpuImage &image)
{
	if (image.View != nullptr) {
		wgpuTextureViewRelease(image.View);
	}
	if (image.AttachmentView != nullptr) {
		wgpuTextureViewRelease(image.AttachmentView);
	}
	if (image.Texture != nullptr) {
		DeadTextures.push_back(image.Texture);
	}
	image = GpuImage();
}

WGPUBuffer Device::Create_Buffer(size_t size, WGPUBufferUsage usage)
{
	WGPUBufferDescriptor desc = WGPU_BUFFER_DESCRIPTOR_INIT;
	desc.usage = usage;
	desc.size = std::max<size_t>(4, size);
	return wgpuDeviceCreateBuffer(Dev, &desc);
}

void Device::Destroy_Buffer(WGPUBuffer buffer)
{
	if (buffer != nullptr) {
		DeadBuffers.push_back(buffer);
	}
}

/*
** Recording
*/
GpuImage *Device::Color_Target(void)
{
	return World_Redirect() ? &SceneColor : RenderTarget != nullptr ? RenderTarget->Get_Gpu_Image() : nullptr;
}

GpuImage *Device::Depth_Target(void)
{
	if (World_Redirect()) {
		return DepthStencil != nullptr ? &SceneDepth : nullptr;
	}
	GpuImage *color = Color_Target();
	GpuImage *depth = DepthStencil != nullptr ? DepthStencil->Get_Gpu_Image() : nullptr;
	if (depth == nullptr || color == nullptr || (depth->Width == color->Width && depth->Height == color->Height)) {
		return depth;
	}
	if (FittingDepth.Width != color->Width || FittingDepth.Height != color->Height) {
		Destroy_Image(FittingDepth);
		Create_Image(FittingDepth, WGPUTextureFormat_Depth24PlusStencil8, color->Width, color->Height, 1, WGPUTextureUsage_RenderAttachment);
	}
	return &FittingDepth;
}

void Device::Forget_Bindings(void)
{
	BoundPipeline = nullptr;
	BoundTextures = nullptr;
	BoundConstants = ~0u;
	BoundVertices = BoundIndices = nullptr;
	BoundSceneCopies = nullptr;
	BoundViewport = {};
	BoundStencilRef = 0;		// what a new pass starts with
	BoundBlendFactor = 0;
}

bool Device::Begin_Rendering(void)
{
	if (Pass != nullptr) {
		return true;
	}
	GpuImage *color = Color_Target();
	if (color == nullptr || color->AttachmentView == nullptr) {
		return false;
	}
	GpuImage *depth = Depth_Target();
	if (Encoder == nullptr) {
		Encoder = wgpuDeviceCreateCommandEncoder(Dev, nullptr);
	}

	WGPURenderPassColorAttachment color_attachments[2] = { WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT, WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT };
	WGPURenderPassColorAttachment &color_attachment = color_attachments[0];
	color_attachment.view = color->AttachmentView;
	color_attachment.loadOp = (PendingClear & D3DCLEAR_TARGET) ? WGPULoadOp_Clear : WGPULoadOp_Load;
	color_attachment.storeOp = WGPUStoreOp_Store;
	color_attachment.clearValue = { ((ClearColor >> 16) & 255) / 255.0, ((ClearColor >> 8) & 255) / 255.0, (ClearColor & 255) / 255.0, (ClearColor >> 24) / 255.0 };
	WGPURenderPassDepthStencilAttachment depth_attachment = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
	if (depth != nullptr) {
		depth_attachment.view = depth->AttachmentView;
		depth_attachment.depthLoadOp = (PendingClear & D3DCLEAR_ZBUFFER) ? WGPULoadOp_Clear : WGPULoadOp_Load;
		depth_attachment.depthStoreOp = WGPUStoreOp_Store;
		depth_attachment.depthClearValue = std::clamp(ClearZ, 0.0f, 1.0f);
		depth_attachment.stencilLoadOp = (PendingClear & D3DCLEAR_STENCIL) ? WGPULoadOp_Clear : WGPULoadOp_Load;
		depth_attachment.stencilStoreOp = WGPUStoreOp_Store;
		depth_attachment.stencilClearValue = ClearStencil & 255;
	}
	WGPURenderPassDescriptor desc = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
	desc.colorAttachmentCount = 1;
	desc.colorAttachments = color_attachments;
	if (Marks(*color)) {
		color_attachments[1].view = SceneMarks.AttachmentView;
		color_attachments[1].loadOp = ClearMarks ? WGPULoadOp_Clear : WGPULoadOp_Load;
		color_attachments[1].storeOp = WGPUStoreOp_Store;
		desc.colorAttachmentCount = 2;
		ClearMarks = false;
	}
	desc.depthStencilAttachment = depth != nullptr ? &depth_attachment : nullptr;
	Pass = wgpuCommandEncoderBeginRenderPass(Encoder, &desc);
	PendingClear = 0;
	Forget_Bindings();
	return true;
}

void Device::End_Rendering(void)
{
	if (PendingClear != 0) {
		Begin_Rendering();		// a clear nothing was drawn after
		PendingClear = 0;
	}
	if (Pass != nullptr) {
		wgpuRenderPassEncoderEnd(Pass);
		wgpuRenderPassEncoderRelease(Pass);
		Pass = nullptr;
	}
}

void Device::Flush(void)
{
	End_Rendering();
	Render_Casters(false);		// their vertices may be in the ring
	for (Ring *ring : { &Geometry, &Constants, &Casters }) {
		if (ring->Used != 0) {
			wgpuQueueWriteBuffer(Queue, ring->Gpu, 0, ring->Cpu.data(), (ring->Used + 3) & ~size_t(3));
			ring->Used = 0;
		}
	}
	LastConstants = ~0u;
	if (Encoder != nullptr) {
		WGPUCommandBuffer commands = wgpuCommandEncoderFinish(Encoder, nullptr);
		wgpuCommandEncoderRelease(Encoder);
		Encoder = nullptr;
		wgpuQueueSubmit(Queue, 1, &commands);
		wgpuCommandBufferRelease(commands);
	}
	++Submission;
	for (WGPUTexture texture : DeadTextures) {
		wgpuTextureDestroy(texture);
		wgpuTextureRelease(texture);
	}
	DeadTextures.clear();
	for (WGPUBuffer buffer : DeadBuffers) {
		wgpuBufferDestroy(buffer);
		wgpuBufferRelease(buffer);
	}
	DeadBuffers.clear();
}

HRESULT Device::Clear(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil)
{
	GpuImage *target = Color_Target();
	if (target == nullptr) {
		return D3D_OK;
	}
	if (DepthStencil == nullptr) {
		flags &= D3DCLEAR_TARGET;
	}
	flags &= D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL;
	if (flags == 0) {
		return D3D_OK;
	}
	// D3D9 clears are limited to the viewport (and to the rects, if given).
	const LONG width = LONG(target->Width), height = LONG(target->Height);
	const D3DRECT area = { LONG(Viewport.X), LONG(Viewport.Y), std::min(LONG(Viewport.X + Viewport.Width), width), std::min(LONG(Viewport.Y + Viewport.Height), height) };
	const D3DRECT whole = { 0, 0, width, height };
	if (count == 0 || rects == nullptr) {
		rects = &whole;
		count = 1;
	}
	for (DWORD i = 0; i < count; ++i) {
		const D3DRECT part = { std::max(rects[i].x1, area.x1), std::max(rects[i].y1, area.y1), std::min(rects[i].x2, area.x2), std::min(rects[i].y2, area.y2) };
		if (part.x2 <= part.x1 || part.y2 <= part.y1) {
			continue;
		}
		if (part.x1 == 0 && part.y1 == 0 && part.x2 == width && part.y2 == height) {
			if (Pass != nullptr) {
				End_Rendering();
			}
			PendingClear |= flags;
			if (flags & D3DCLEAR_TARGET) ClearColor = color;
			if (flags & D3DCLEAR_ZBUFFER) ClearZ = z;
			if (flags & D3DCLEAR_STENCIL) ClearStencil = stencil;
		} else {
			Clear_Part(part, flags, color, z, stencil);
		}
	}
	return D3D_OK;
}

/*
** Presentation
*/
HRESULT Device::Present(const RECT *, const RECT *, HWND, const RGNDATA *)
{
	End_Rendering();
	unsigned width, height;
	Get_Canvas_Size(width, height);
	if (width != CanvasWidth || height != CanvasHeight) {
		WGPUSurfaceConfiguration config = WGPU_SURFACE_CONFIGURATION_INIT;
		config.device = Dev;
		config.format = WGPUTextureFormat_BGRA8Unorm;
		config.usage = WGPUTextureUsage_RenderAttachment;
		config.width = CanvasWidth = width;
		config.height = CanvasHeight = height;
		config.alphaMode = WGPUCompositeAlphaMode_Opaque;
		config.presentMode = WGPUPresentMode_Fifo;
		wgpuSurfaceConfigure(Canvas, &config);
	}
	WGPUSurfaceTexture shown = WGPU_SURFACE_TEXTURE_INIT;
	wgpuSurfaceGetCurrentTexture(Canvas, &shown);
	if (shown.texture != nullptr) {
		WGPUTextureView view = wgpuTextureCreateView(shown.texture, nullptr);
		GpuImage &source = *BackBuffer->Get_Gpu_Image();
		Blit(view, WGPUTextureFormat_BGRA8Unorm, width, height, nullptr, source, nullptr, source.Width != width || source.Height != height, true);
		wgpuTextureViewRelease(view);
	}
	Flush();		// the browser shows the canvas when the game gives control back
	if (shown.texture != nullptr) {
		wgpuTextureRelease(shown.texture);
	}
	return D3D_OK;
}

/*
** Copies
*/
HRESULT Device::GetRenderTargetData(RhiSurface *, RhiSurface *)
{
	return D3DERR_NOTAVAILABLE;		// would have to wait for the GPU, which a web page can't
}

HRESULT Device::GetFrontBufferData(UINT, RhiSurface *)
{
	return D3DERR_NOTAVAILABLE;
}

HRESULT Device::StretchRect(RhiSurface *src_surface, const RECT *src_rect, RhiSurface *dst_surface, const RECT *dst_rect, D3DTEXTUREFILTERTYPE filter)
{
	Surface *src = static_cast<Surface *>(src_surface);
	Surface *dst = static_cast<Surface *>(dst_surface);
	GpuImage *src_image = src->Get_Gpu_Image();
	GpuImage *dst_image = dst->Get_Gpu_Image();
	if (src_image != nullptr && dst_image != nullptr) {
		if (src_image == dst_image || src_image->View == nullptr || dst_image->View == nullptr) {
			return D3DERR_INVALIDCALL;
		}
		End_Rendering();
		Blit(dst_image->AttachmentView, dst_image->Format, dst_image->Width, dst_image->Height, dst_rect, *src_image, src_rect,
			filter != D3DTEXF_POINT && filter != D3DTEXF_NONE, false);
		return D3D_OK;
	}
	return LoadSurfaceFromSurface(dst_surface, dst_rect, src_surface, src_rect, filter == D3DTEXF_POINT ? RHI_FILTER_POINT : RHI_FILTER_LINEAR, 0);
}

HRESULT Device::UpdateSurface(RhiSurface *src_surface, const RECT *src_rect, RhiSurface *dst_surface, const POINT *dst_point)
{
	Surface *src = static_cast<Surface *>(src_surface);
	Surface *dst = static_cast<Surface *>(dst_surface);
	CpuImage s, d;
	if (!src->Get_Cpu_Image(s) || !dst->Get_Cpu_Image(d)) {
		return D3DERR_INVALIDCALL;
	}
	RECT sr = src_rect ? *src_rect : RECT{ 0, 0, LONG(s.Width), LONG(s.Height) };
	const LONG dx = dst_point ? dst_point->x : 0, dy = dst_point ? dst_point->y : 0;
	RECT dr = { dx, dy, dx + (sr.right - sr.left), dy + (sr.bottom - sr.top) };
	const HRESULT hr = Load_Image_From_Image(d, &dr, s, &sr, RHI_FILTER_NONE, 0);
	dst->Mark_Cpu_Dirty();
	return hr;
}

HRESULT Device::UpdateTexture(RhiBaseTexture *src_texture, RhiBaseTexture *dst_texture)
{
	Texture *src = static_cast<Texture *>(src_texture);
	Texture *dst = static_cast<Texture *>(dst_texture);
	const UINT levels = std::min(src->Levels, dst->Levels);
	for (UINT level = 0; level < levels; ++level) {
		CpuImage s, d;
		if (!src->Get_Level_Image(level, s) || !dst->Get_Level_Image(level, d)) {
			return D3DERR_INVALIDCALL;
		}
		Load_Image_From_Image(d, nullptr, s, nullptr, RHI_FILTER_NONE, 0);
	}
	dst->Mark_Dirty();
	return D3D_OK;
}

HRESULT Device::LoadSurfaceFromSurface(RhiSurface *dst_surface, const RECT *dst_rect, RhiSurface *src_surface, const RECT *src_rect, DWORD filter, D3DCOLOR color_key)
{
	Surface *dst = static_cast<Surface *>(dst_surface);
	CpuImage s, d;
	if (!static_cast<Surface *>(src_surface)->Get_Cpu_Image(s) || !dst->Get_Cpu_Image(d)) {
		return E_NOTIMPL;
	}
	const HRESULT hr = Load_Image_From_Image(d, dst_rect, s, src_rect, filter, color_key);
	dst->Mark_Cpu_Dirty();
	return hr;
}

HRESULT Device::SaveSurfaceToFile(const char *, RhiImageFileFormat, RhiSurface *)
{
	return E_NOTIMPL;
}

/*
** Resource creation
*/
HRESULT Device::CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture, HANDLE *)
{
	if (width == 0 || height == 0 || !Get_Format_Info(format).Known) {
		*texture = nullptr;
		return D3DERR_INVALIDCALL;
	}
	*texture = new Texture(this, width, height, levels, usage, format, pool);
	return D3D_OK;
}

HRESULT Device::CreateTextureChecked(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture)
{
	// D3DXCreateTexture: fix up unsupported formats and sizes instead of failing.
	if (!Reference_Supports_Format(D3DFMT_X8R8G8B8, usage & D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, format)) {
		format = (usage & D3DUSAGE_RENDERTARGET) ? D3DFMT_X8R8G8B8 : D3DFMT_A8R8G8B8;
	}
	const D3DCAPS9 &caps = Reference_Caps();
	width = std::min<UINT>(std::max(1u, width), caps.MaxTextureWidth);
	height = std::min<UINT>(std::max(1u, height), caps.MaxTextureHeight);
	if (Get_Format_Info(format).Compressed) {
		width = (width + 3) & ~3u;
		height = (height + 3) & ~3u;
	}
	if (levels == RHI_DEFAULT) {
		levels = 0;
	}
	return CreateTexture(width, height, levels, usage, format, pool, texture, nullptr);
}

HRESULT Device::CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, RhiVertexBuffer **buffer, HANDLE *)
{
	*buffer = new VertexBuffer(this, length, usage, fvf, pool);
	return D3D_OK;
}

HRESULT Device::CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiIndexBuffer **buffer, HANDLE *)
{
	*buffer = new IndexBuffer(this, length, usage, format, pool);
	return D3D_OK;
}

HRESULT Device::CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, DWORD, BOOL, RhiSurface **surface, HANDLE *)
{
	D3DSURFACE_DESC desc = {};
	desc.Format = format;
	desc.Type = D3DRTYPE_SURFACE;
	desc.Usage = D3DUSAGE_RENDERTARGET;
	desc.Pool = D3DPOOL_DEFAULT;
	desc.Width = width;
	desc.Height = height;
	*surface = new Surface(this, desc, true);
	return D3D_OK;
}

HRESULT Device::CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, RhiSurface **surface, HANDLE *)
{
	if (!Get_Format_Info(format).Known) {
		*surface = nullptr;
		return D3DERR_INVALIDCALL;
	}
	D3DSURFACE_DESC desc = {};
	desc.Format = format;
	desc.Type = D3DRTYPE_SURFACE;
	desc.Pool = pool;
	desc.Width = width;
	desc.Height = height;
	*surface = new Surface(this, desc, false);
	return D3D_OK;
}

HRESULT Device::FilterTexture(RhiBaseTexture *texture_in, UINT src_level, DWORD filter)
{
	Texture *texture = static_cast<Texture *>(texture_in);
	if (Get_Format_Info(texture->Format).Compressed) {
		return D3D_OK;	// keep the precomputed DXT mips
	}
	for (UINT level = src_level + 1; level < texture->Levels; ++level) {
		CpuImage src, dst;
		if (!texture->Get_Level_Image(level - 1, src) || !texture->Get_Level_Image(level, dst)) {
			return D3DERR_INVALIDCALL;
		}
		Load_Image_From_Image(dst, nullptr, src, nullptr, (filter & 0xFF) ? filter : RHI_FILTER_BOX, 0);
	}
	texture->Mark_Dirty();
	return D3D_OK;
}

/*
** Targets
*/
HRESULT Device::GetBackBuffer(UINT, UINT, D3DBACKBUFFER_TYPE, RhiSurface **surface)
{
	BackBuffer->AddRef();
	*surface = BackBuffer;
	return D3D_OK;
}

HRESULT Device::GetRenderTarget(DWORD index, RhiSurface **surface)
{
	if (index != 0 || RenderTarget == nullptr) {
		*surface = nullptr;
		return D3DERR_NOTFOUND;
	}
	RenderTarget->AddRef();
	*surface = RenderTarget;
	return D3D_OK;
}

HRESULT Device::SetRenderTarget(DWORD index, RhiSurface *surface_in)
{
	if (index != 0 || surface_in == nullptr) {
		return D3DERR_INVALIDCALL;
	}
	Surface *surface = static_cast<Surface *>(surface_in);
	if (surface != RenderTarget) {
		End_Rendering();
		surface->AddRef();
		if (RenderTarget) {
			RenderTarget->Release();
		}
		RenderTarget = surface;
	}
	// D3D9 resets the viewport to the whole new target.
	Viewport = { 0, 0, surface->Desc.Width, surface->Desc.Height, 0.0f, 1.0f };
	return D3D_OK;
}

HRESULT Device::GetDepthStencilSurface(RhiSurface **surface)
{
	if (DepthStencil == nullptr) {
		*surface = nullptr;
		return D3DERR_NOTFOUND;
	}
	DepthStencil->AddRef();
	*surface = DepthStencil;
	return D3D_OK;
}

HRESULT Device::SetDepthStencilSurface(RhiSurface *surface_in)
{
	Surface *surface = static_cast<Surface *>(surface_in);
	if (surface != DepthStencil) {
		End_Rendering();
		if (surface) {
			surface->AddRef();
		}
		if (DepthStencil) {
			DepthStencil->Release();
		}
		DepthStencil = surface;
	}
	return D3D_OK;
}

/*
** Fixed-function state (recorded; consumed by the draw path)
*/
HRESULT Device::SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *matrix)
{
	if (unsigned(state) >= 512) {
		return D3DERR_INVALIDCALL;
	}
	Transforms[state] = *matrix;
	return D3D_OK;
}

HRESULT Device::GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix)
{
	if (unsigned(state) >= 512) {
		return D3DERR_INVALIDCALL;
	}
	*matrix = Transforms[state];
	return D3D_OK;
}

HRESULT Device::SetLight(DWORD index, const D3DLIGHT9 *light)
{
	if (index >= 8) {
		return D3DERR_INVALIDCALL;
	}
	Lights[index] = *light;
	return D3D_OK;
}

HRESULT Device::LightEnable(DWORD index, BOOL enable)
{
	if (index >= 8) {
		return D3DERR_INVALIDCALL;
	}
	LightEnabled[index] = enable;
	return D3D_OK;
}

HRESULT Device::SetRenderState(D3DRENDERSTATETYPE state, DWORD value)
{
	if (unsigned(state) >= 256) {
		return D3DERR_INVALIDCALL;
	}
	RenderStates[state] = value;
	return D3D_OK;
}

HRESULT Device::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value)
{
	if (stage >= 8 || unsigned(type) >= 33) {
		return D3DERR_INVALIDCALL;
	}
	StageStates[stage][type] = value;
	return D3D_OK;
}

HRESULT Device::SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value)
{
	if (sampler >= 8 || unsigned(type) >= 14) {
		return D3DERR_INVALIDCALL;
	}
	SamplerStates[sampler][type] = value;
	return D3D_OK;
}

HRESULT Device::SetTexture(DWORD stage, RhiBaseTexture *texture)
{
	if (stage >= 8) {
		return D3DERR_INVALIDCALL;
	}
	if (texture) {
		texture->AddRef();
	}
	if (Textures[stage]) {
		Textures[stage]->Release();
	}
	Textures[stage] = texture;
	return D3D_OK;
}

HRESULT Device::SetStreamSource(UINT stream, RhiVertexBuffer *buffer, UINT offset, UINT stride)
{
	if (stream != 0) {
		return D3DERR_INVALIDCALL;
	}
	VertexBuffer *vb = static_cast<VertexBuffer *>(buffer);
	if (vb) {
		vb->AddRef();
	}
	if (Stream) {
		Stream->Release();
	}
	Stream = vb;
	StreamOffset = offset;
	StreamStride = stride;
	return D3D_OK;
}

HRESULT Device::SetIndices(RhiIndexBuffer *buffer)
{
	IndexBuffer *ib = static_cast<IndexBuffer *>(buffer);
	if (ib) {
		ib->AddRef();
	}
	if (Indices) {
		Indices->Release();
	}
	Indices = ib;
	return D3D_OK;
}

} // namespace wgrhi
