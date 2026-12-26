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
** Null RHI backend (M1, web port): does not draw anything. Its only job is to let the engine start,
** create "a device" successfully and run far enough to reach its first attempt to read game data
** (see docs/WEB_STATUS.md, milestone M1). It stands in until the WebGPU backend (M3) exists.
**
** Resources keep just enough state (a byte buffer, a ref count) for callers that lock/unlock them
** to not crash; nothing is ever actually presented or sampled by a GPU here.
*/

#include "../rhi.h"

#include <atomic>
#include <cstring>
#include <vector>

namespace nullrhi {

static ULONG AddRefCounter(std::atomic<ULONG> &refs)
{
	return ++refs;
}

template <typename Base>
class RefCounted : public Base
{
public:
	ULONG AddRef(void) override { return AddRefCounter(Refs); }
	ULONG Release(void) override
	{
		ULONG left = --Refs;
		if (left == 0) {
			delete this;
		}
		return left;
	}

protected:
	~RefCounted() override = default;
	std::atomic<ULONG> Refs{1};
};

// A plain host-memory buffer standing in for a surface/texture level/vertex or index buffer.
class Surface : public RefCounted<RhiSurface>
{
public:
	Surface(UINT width, UINT height, D3DFORMAT format) : Width(width), Height(height), Format(format)
	{
		// Generous: callers compute their own pitch assumptions per format; 4 bytes/pixel covers them,
		// nothing ever reads the bytes back for real use.
		Bytes.resize(size_t(width) * size_t(height) * 4 + 64);
	}

	HRESULT GetDesc(D3DSURFACE_DESC *desc) override
	{
		if (!desc) {
			return E_POINTER;
		}
		desc->Format = Format;
		desc->Type = D3DRTYPE_SURFACE;
		desc->Usage = 0;
		desc->Pool = D3DPOOL_SYSTEMMEM;
		desc->MultiSampleType = D3DMULTISAMPLE_NONE;
		desc->MultiSampleQuality = 0;
		desc->Width = Width;
		desc->Height = Height;
		return S_OK;
	}

	HRESULT LockRect(D3DLOCKED_RECT *locked, const RECT *, DWORD) override
	{
		if (!locked) {
			return E_POINTER;
		}
		locked->Pitch = int(Width) * 4;
		locked->pBits = Bytes.data();
		return S_OK;
	}

	HRESULT UnlockRect(void) override { return S_OK; }

	UINT Width, Height;
	D3DFORMAT Format;
	std::vector<unsigned char> Bytes;
};

class Texture : public RefCounted<RhiTexture>
{
public:
	Texture(UINT width, UINT height, UINT levels, D3DFORMAT format) : Format(format)
	{
		if (levels == 0) {
			levels = 1;
			for (UINT w = width, h = height; w > 1 || h > 1;) {
				w = w > 1 ? w / 2 : 1;
				h = h > 1 ? h / 2 : 1;
				++levels;
			}
		}
		Levels.reserve(levels);
		for (UINT level = 0; level < levels; ++level) {
			Levels.emplace_back(new Surface(width > 1 ? width : 1, height > 1 ? height : 1, format));
			width = width > 1 ? width / 2 : 1;
			height = height > 1 ? height / 2 : 1;
		}
	}

	~Texture() override
	{
		for (Surface *level : Levels) {
			level->Release();
		}
	}

	D3DRESOURCETYPE GetType(void) override { return D3DRTYPE_TEXTURE; }
	DWORD GetLevelCount(void) override { return DWORD(Levels.size()); }
	DWORD SetLOD(DWORD) override { return 0; }
	DWORD GetLOD(void) override { return 0; }
	DWORD SetPriority(DWORD priority) override { return Priority = priority; }
	DWORD GetPriority(void) override { return Priority; }

	HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC *desc) override
	{
		if (level >= Levels.size()) {
			return D3DERR_INVALIDCALL;
		}
		return Levels[level]->GetDesc(desc);
	}

	HRESULT GetSurfaceLevel(UINT level, RhiSurface **surface) override
	{
		if (!surface || level >= Levels.size()) {
			return D3DERR_INVALIDCALL;
		}
		Levels[level]->AddRef();
		*surface = Levels[level];
		return S_OK;
	}

	HRESULT LockRect(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override
	{
		if (level >= Levels.size()) {
			return D3DERR_INVALIDCALL;
		}
		return Levels[level]->LockRect(locked, rect, flags);
	}

	HRESULT UnlockRect(UINT level) override
	{
		if (level >= Levels.size()) {
			return D3DERR_INVALIDCALL;
		}
		return Levels[level]->UnlockRect();
	}

	std::vector<Surface *> Levels;
	D3DFORMAT Format;
	DWORD Priority = 0;
};

class VertexBuffer : public RefCounted<RhiVertexBuffer>
{
public:
	VertexBuffer(UINT length, DWORD fvf) : Length(length), Fvf(fvf) { Bytes.resize(length); }

	HRESULT Lock(UINT offset, UINT size, void **data, DWORD) override
	{
		if (!data) {
			return E_POINTER;
		}
		if (size == 0) {
			size = Length - offset;
		}
		if (offset + size > Bytes.size()) {
			Bytes.resize(offset + size);
		}
		*data = Bytes.data() + offset;
		return S_OK;
	}

	HRESULT Unlock(void) override { return S_OK; }

	HRESULT GetDesc(D3DVERTEXBUFFER_DESC *desc) override
	{
		if (!desc) {
			return E_POINTER;
		}
		desc->Format = D3DFMT_VERTEXDATA;
		desc->Type = D3DRTYPE_VERTEXBUFFER;
		desc->Usage = 0;
		desc->Pool = D3DPOOL_MANAGED;
		desc->Size = Length;
		desc->FVF = Fvf;
		return S_OK;
	}

	UINT Length;
	DWORD Fvf;
	std::vector<unsigned char> Bytes;
};

class IndexBuffer : public RefCounted<RhiIndexBuffer>
{
public:
	IndexBuffer(UINT length, D3DFORMAT format) : Length(length), Format(format) { Bytes.resize(length); }

	HRESULT Lock(UINT offset, UINT size, void **data, DWORD) override
	{
		if (!data) {
			return E_POINTER;
		}
		if (size == 0) {
			size = Length - offset;
		}
		if (offset + size > Bytes.size()) {
			Bytes.resize(offset + size);
		}
		*data = Bytes.data() + offset;
		return S_OK;
	}

	HRESULT Unlock(void) override { return S_OK; }

	HRESULT GetDesc(D3DINDEXBUFFER_DESC *desc) override
	{
		if (!desc) {
			return E_POINTER;
		}
		desc->Format = Format;
		desc->Type = D3DRTYPE_INDEXBUFFER;
		desc->Usage = 0;
		desc->Pool = D3DPOOL_MANAGED;
		desc->Size = Length;
		return S_OK;
	}

	UINT Length;
	D3DFORMAT Format;
	std::vector<unsigned char> Bytes;
};

class SwapChain : public RefCounted<RhiSwapChain>
{
public:
	explicit SwapChain(Surface *back_buffer) : BackBuffer(back_buffer) { BackBuffer->AddRef(); }
	~SwapChain() override { BackBuffer->Release(); }

	HRESULT Present(const RECT *, const RECT *, HWND, const RGNDATA *, DWORD) override { return S_OK; }

	HRESULT GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE, RhiSurface **surface) override
	{
		if (!surface || index != 0) {
			return D3DERR_INVALIDCALL;
		}
		BackBuffer->AddRef();
		*surface = BackBuffer;
		return S_OK;
	}

	Surface *BackBuffer;
};

class Device : public RefCounted<RhiDevice>
{
public:
	Device(UINT width, UINT height) : BackBuffer(new Surface(width ? width : 1, height ? height : 1, D3DFMT_A8R8G8B8))
	{
	}

	~Device() override { BackBuffer->Release(); }

	// Device state / presentation
	HRESULT TestCooperativeLevel(void) override { return S_OK; }
	HRESULT Reset(D3DPRESENT_PARAMETERS *) override { return S_OK; }
	HRESULT Present(const RECT *, const RECT *, HWND, const RGNDATA *) override { return S_OK; }
	HRESULT BeginScene(void) override { return S_OK; }
	HRESULT EndScene(void) override { return S_OK; }
	HRESULT Clear(DWORD, const D3DRECT *, DWORD, D3DCOLOR, float, DWORD) override { return S_OK; }
	HRESULT SetViewport(const D3DVIEWPORT9 *) override { return S_OK; }
	void SetGammaRamp(UINT, DWORD, const D3DGAMMARAMP *) override {}

	HRESULT GetDisplayMode(UINT, D3DDISPLAYMODE *mode) override
	{
		if (!mode) {
			return E_POINTER;
		}
		mode->Width = BackBuffer->Width;
		mode->Height = BackBuffer->Height;
		mode->RefreshRate = 60;
		mode->Format = D3DFMT_A8R8G8B8;
		return S_OK;
	}

	HRESULT GetDeviceCaps(D3DCAPS9 *caps) override
	{
		if (!caps) {
			return E_POINTER;
		}
		std::memset(caps, 0, sizeof(*caps));
		caps->MaxTextureWidth = 4096;
		caps->MaxTextureHeight = 4096;
		caps->MaxSimultaneousTextures = 8;
		caps->MaxActiveLights = 8;
		caps->MaxUserClipPlanes = 6;
		caps->MaxVertexBlendMatrices = 4;
		caps->MaxPrimitiveCount = 1u << 20;
		caps->MaxVertexIndex = 1u << 20;
		caps->MaxStreams = 16;
		return S_OK;
	}

	UINT GetAvailableTextureMem(void) override { return 512u * 1024u * 1024u; }
	HRESULT EvictManagedResources(void) override { return S_OK; }
	HRESULT ValidateDevice(DWORD *num_passes) override
	{
		if (num_passes) {
			*num_passes = 1;
		}
		return S_OK;
	}

	// Resource creation
	HRESULT CreateTexture(UINT width, UINT height, UINT levels, DWORD, D3DFORMAT format, D3DPOOL, RhiTexture **texture, HANDLE *) override
	{
		if (!texture) {
			return E_POINTER;
		}
		*texture = new Texture(width, height, levels, format);
		return S_OK;
	}

	HRESULT CreateVertexBuffer(UINT length, DWORD, DWORD fvf, D3DPOOL, RhiVertexBuffer **buffer, HANDLE *) override
	{
		if (!buffer) {
			return E_POINTER;
		}
		*buffer = new VertexBuffer(length, fvf);
		return S_OK;
	}

	HRESULT CreateIndexBuffer(UINT length, DWORD, D3DFORMAT format, D3DPOOL, RhiIndexBuffer **buffer, HANDLE *) override
	{
		if (!buffer) {
			return E_POINTER;
		}
		*buffer = new IndexBuffer(length, format);
		return S_OK;
	}

	HRESULT CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE, DWORD, BOOL, RhiSurface **surface, HANDLE *) override
	{
		if (!surface) {
			return E_POINTER;
		}
		*surface = new Surface(width, height, format);
		return S_OK;
	}

	HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL, RhiSurface **surface, HANDLE *) override
	{
		if (!surface) {
			return E_POINTER;
		}
		*surface = new Surface(width, height, format);
		return S_OK;
	}

	HRESULT CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS *params, RhiSwapChain **swap_chain) override
	{
		if (!swap_chain) {
			return E_POINTER;
		}
		UINT width = params ? params->BackBufferWidth : BackBuffer->Width;
		UINT height = params ? params->BackBufferHeight : BackBuffer->Height;
		*swap_chain = new SwapChain(new Surface(width ? width : 1, height ? height : 1, D3DFMT_A8R8G8B8));
		return S_OK;
	}

	// Copies
	HRESULT UpdateTexture(RhiBaseTexture *, RhiBaseTexture *) override { return S_OK; }
	HRESULT UpdateSurface(RhiSurface *, const RECT *, RhiSurface *, const POINT *) override { return S_OK; }
	HRESULT GetRenderTargetData(RhiSurface *, RhiSurface *) override { return S_OK; }
	HRESULT GetFrontBufferData(UINT, RhiSurface *) override { return S_OK; }
	HRESULT StretchRect(RhiSurface *, const RECT *, RhiSurface *, const RECT *, D3DTEXTUREFILTERTYPE) override { return S_OK; }

	// Render targets
	HRESULT GetBackBuffer(UINT, UINT index, D3DBACKBUFFER_TYPE, RhiSurface **surface) override
	{
		if (!surface || index != 0) {
			return D3DERR_INVALIDCALL;
		}
		BackBuffer->AddRef();
		*surface = BackBuffer;
		return S_OK;
	}

	HRESULT GetRenderTarget(DWORD index, RhiSurface **surface) override
	{
		if (!surface) {
			return E_POINTER;
		}
		if (index == 0) {
			BackBuffer->AddRef();
			*surface = BackBuffer;
			return S_OK;
		}
		*surface = nullptr;
		return D3DERR_NOTFOUND;
	}

	HRESULT SetRenderTarget(DWORD, RhiSurface *) override { return S_OK; }
	HRESULT GetDepthStencilSurface(RhiSurface **surface) override
	{
		if (!surface) {
			return E_POINTER;
		}
		*surface = nullptr;
		return D3DERR_NOTFOUND;
	}
	HRESULT SetDepthStencilSurface(RhiSurface *) override { return S_OK; }

	// Fixed-function state
	HRESULT SetTransform(D3DTRANSFORMSTATETYPE, const D3DMATRIX *) override { return S_OK; }
	HRESULT GetTransform(D3DTRANSFORMSTATETYPE, D3DMATRIX *matrix) override
	{
		if (!matrix) {
			return E_POINTER;
		}
		std::memset(matrix, 0, sizeof(*matrix));
		matrix->_11 = matrix->_22 = matrix->_33 = matrix->_44 = 1.0f;
		return S_OK;
	}
	HRESULT SetMaterial(const D3DMATERIAL9 *) override { return S_OK; }
	HRESULT SetLight(DWORD, const D3DLIGHT9 *) override { return S_OK; }
	HRESULT LightEnable(DWORD, BOOL) override { return S_OK; }
	HRESULT SetRenderState(D3DRENDERSTATETYPE, DWORD) override { return S_OK; }
	HRESULT SetTextureStageState(DWORD, D3DTEXTURESTAGESTATETYPE, DWORD) override { return S_OK; }
	HRESULT SetSamplerState(DWORD, D3DSAMPLERSTATETYPE, DWORD) override { return S_OK; }
	HRESULT SetTexture(DWORD, RhiBaseTexture *) override { return S_OK; }
	HRESULT SetNPatchMode(float) override { return S_OK; }
	HRESULT SetSoftwareVertexProcessing(BOOL) override { return S_OK; }

	// Geometry
	HRESULT SetFVF(DWORD) override { return S_OK; }
	HRESULT SetVertexShader(void *) override { return S_OK; }
	HRESULT SetStreamSource(UINT, RhiVertexBuffer *, UINT, UINT) override { return S_OK; }
	HRESULT SetIndices(RhiIndexBuffer *) override { return S_OK; }
	HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT) override { return S_OK; }

	// D3DX-style helpers
	HRESULT LoadSurfaceFromSurface(RhiSurface *, const RECT *, RhiSurface *, const RECT *, DWORD, D3DCOLOR) override { return S_OK; }
	HRESULT SaveSurfaceToFile(const char *, RhiImageFileFormat, RhiSurface *) override { return S_OK; }
	HRESULT CreateTextureChecked(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture) override
	{
		return CreateTexture(width, height, levels, usage, format, pool, texture, nullptr);
	}
	HRESULT CreateTextureFromFile(const char *, UINT, RhiTexture **texture) override
	{
		if (!texture) {
			return E_POINTER;
		}
		*texture = new Texture(1, 1, 1, D3DFMT_A8R8G8B8);
		return S_OK;
	}
	HRESULT FilterTexture(RhiBaseTexture *, UINT, DWORD) override { return S_OK; }

	Surface *BackBuffer;
};

class Interface : public RefCounted<RhiInterface>
{
public:
	UINT GetAdapterCount(void) override { return 1; }

	HRESULT GetAdapterIdentifier(UINT adapter, DWORD, D3DADAPTER_IDENTIFIER9 *identifier) override
	{
		if (!identifier || adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		std::memset(identifier, 0, sizeof(*identifier));
		std::strncpy(identifier->Driver, "null", sizeof(identifier->Driver) - 1);
		std::strncpy(identifier->Description, "OpenW3D null renderer (web port, M1)", sizeof(identifier->Description) - 1);
		return S_OK;
	}

	UINT GetAdapterModeCount(UINT, D3DFORMAT) override { return 1; }

	HRESULT EnumAdapterModes(UINT, D3DFORMAT format, UINT mode, D3DDISPLAYMODE *display_mode) override
	{
		if (!display_mode || mode != 0) {
			return D3DERR_INVALIDCALL;
		}
		display_mode->Width = 1280;
		display_mode->Height = 720;
		display_mode->RefreshRate = 60;
		display_mode->Format = format;
		return S_OK;
	}

	HRESULT GetAdapterDisplayMode(UINT, D3DDISPLAYMODE *mode) override
	{
		if (!mode) {
			return E_POINTER;
		}
		mode->Width = 1280;
		mode->Height = 720;
		mode->RefreshRate = 60;
		mode->Format = D3DFMT_X8R8G8B8;
		return S_OK;
	}

	HRESULT GetDeviceCaps(UINT, D3DDEVTYPE, D3DCAPS9 *caps) override
	{
		if (!caps) {
			return E_POINTER;
		}
		std::memset(caps, 0, sizeof(*caps));
		caps->MaxTextureWidth = 4096;
		caps->MaxTextureHeight = 4096;
		return S_OK;
	}

	HRESULT CheckDeviceFormat(UINT, D3DDEVTYPE, D3DFORMAT, DWORD, D3DRESOURCETYPE, D3DFORMAT) override { return S_OK; }
	HRESULT CheckDepthStencilMatch(UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, D3DFORMAT) override { return S_OK; }

	HRESULT CreateDevice(UINT adapter, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *params, RhiDevice **device) override
	{
		if (!device || adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		UINT width = params ? params->BackBufferWidth : 1280;
		UINT height = params ? params->BackBufferHeight : 720;
		*device = new Device(width, height);
		return S_OK;
	}
};

} // namespace nullrhi

bool Rhi_Supports_Enhancement(RhiEnhancement) { return false; }
bool Rhi_Supports_Ray_Tracing(void) { return false; }
bool Rhi_Supports_Upscalers(void) { return false; }
bool Rhi_Size_Follows_Window(void) { return false; }

RhiInterface *Rhi_Create_Interface(void)
{
	return new nullrhi::Interface();
}
