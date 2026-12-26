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
** WebGPU backend resources: surfaces, textures and buffers with CPU-side contents.
*/

#include "wg_device.h"

#include <algorithm>
#include <cstring>

namespace wgrhi {

namespace {

const WGPUTextureUsage TARGET_USAGE = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;

D3DSURFACE_DESC Make_Desc(D3DFORMAT format, DWORD usage, D3DPOOL pool, UINT width, UINT height)
{
	D3DSURFACE_DESC desc = {};
	desc.Format = format;
	desc.Type = D3DRTYPE_SURFACE;
	desc.Usage = usage;
	desc.Pool = pool;
	desc.Width = width;
	desc.Height = height;
	return desc;
}

void Create_Surface_Image(Device *device, GpuImage &image, const D3DSURFACE_DESC &desc)
{
	if (Get_Format_Info(desc.Format).Depth) {
		device->Create_Image(image, WGPUTextureFormat_Depth24PlusStencil8, desc.Width, desc.Height, 1, WGPUTextureUsage_RenderAttachment);
	} else {
		device->Create_Image(image, WGPUTextureFormat_BGRA8Unorm, desc.Width, desc.Height, 1, TARGET_USAGE);
	}
}

size_t Lock_Offset(D3DFORMAT format, unsigned pitch, const RECT *rect)
{
	if (rect == nullptr) {
		return 0;
	}
	const FormatInfo info = Get_Format_Info(format);
	const unsigned block = info.Compressed ? 4 : 1;
	return size_t(rect->top / block) * pitch + size_t(rect->left / block) * info.BytesPerBlock;
}

// The format a texture has on the GPU. Compressed ones are unpacked if the card or the size doesn't allow them.
WGPUTextureFormat Upload_Format(const Device &device, D3DFORMAT format, unsigned width, unsigned height)
{
	const bool compressed = device.Has_Bc() && width % 4 == 0 && height % 4 == 0;
	switch (format) {
		case D3DFMT_DXT1: return compressed ? WGPUTextureFormat_BC1RGBAUnorm : WGPUTextureFormat_BGRA8Unorm;
		case D3DFMT_DXT2:
		case D3DFMT_DXT3: return compressed ? WGPUTextureFormat_BC2RGBAUnorm : WGPUTextureFormat_BGRA8Unorm;
		case D3DFMT_DXT4:
		case D3DFMT_DXT5: return compressed ? WGPUTextureFormat_BC3RGBAUnorm : WGPUTextureFormat_BGRA8Unorm;
		// Bump (du/dv) maps keep their signed values.
		case D3DFMT_V8U8: return WGPUTextureFormat_RG8Snorm;
		case D3DFMT_L6V5U5:
		case D3DFMT_X8L8V8U8:
		case D3DFMT_Q8W8V8U8: return WGPUTextureFormat_RGBA8Snorm;
		default: return WGPUTextureFormat_BGRA8Unorm;
	}
}

} // namespace

/*
** Surface
*/
Surface::Surface(Device *device, const D3DSURFACE_DESC &desc, bool gpu_only, bool owned_by_device) :
	Desc(desc),
	Dev(device),
	GpuOnly(gpu_only),
	OwnedByDevice(owned_by_device)
{
	if (!OwnedByDevice) {
		Dev->AddRef();
	}
	if (GpuOnly) {
		Create_Surface_Image(Dev, Gpu, Desc);
	} else {
		Pitch = Get_Pitch(Desc.Format, Desc.Width);
		Cpu.assign(Get_Level_Size(Desc.Format, Desc.Width, Desc.Height), 0);
	}
}

Surface::Surface(Texture *parent, UINT level, const D3DSURFACE_DESC &desc) :
	Desc(desc),
	Dev(nullptr),
	Parent(parent),
	Level(level)
{
}

Surface::~Surface()
{
	if (Parent == nullptr) {
		Dev->Destroy_Image(Gpu);
		if (!OwnedByDevice) {
			Dev->Release();
		}
	}
}

ULONG Surface::AddRef(void)
{
	return Parent != nullptr ? Parent->AddRef() : ULONG(++Refs);
}

ULONG Surface::Release(void)
{
	if (Parent != nullptr) {
		return Parent->Release();
	}
	const ULONG refs = --Refs;
	if (refs == 0) {
		delete this;
	}
	return refs;
}

HRESULT Surface::LockRect(D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags)
{
	if (Parent != nullptr) {
		return Parent->LockRect(Level, locked, rect, flags);
	}
	if (GpuOnly) {
		return D3DERR_INVALIDCALL;
	}
	locked->pBits = Cpu.data() + Lock_Offset(Desc.Format, Pitch, rect);
	locked->Pitch = INT(Pitch);
	return D3D_OK;
}

HRESULT Surface::UnlockRect(void)
{
	return Parent != nullptr ? Parent->UnlockRect(Level) : D3D_OK;
}

bool Surface::Get_Cpu_Image(CpuImage &out)
{
	if (Parent != nullptr) {
		return Parent->Get_Level_Image(Level, out);
	}
	if (GpuOnly) {
		return false;
	}
	out = { Desc.Format, Desc.Width, Desc.Height, Pitch, Cpu.data() };
	return true;
}

GpuImage *Surface::Get_Gpu_Image(void)
{
	if (Parent != nullptr) {
		return Parent->Is_Render_Target() ? &Parent->Gpu : nullptr;
	}
	return GpuOnly ? &Gpu : nullptr;
}

void Surface::Mark_Cpu_Dirty(void)
{
	if (Parent != nullptr) {
		Parent->Mark_Dirty();
	}
}

void Surface::Resize_Gpu(const D3DSURFACE_DESC &desc)
{
	Desc = desc;
	Dev->Destroy_Image(Gpu);
	Create_Surface_Image(Dev, Gpu, Desc);
}

/*
** Texture
*/
Texture::Texture(Device *device, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool) :
	Format(format),
	Width(width),
	Height(height),
	Levels(levels),
	Usage(usage),
	Pool(pool),
	Dev(device)
{
	Dev->AddRef();
	UINT full_chain = 1;
	for (UINT size = std::max(width, height); size > 1; size >>= 1) {
		++full_chain;
	}
	if (Levels == 0 || Levels > full_chain) {
		Levels = full_chain;
	}

	LevelSurfaces.resize(Levels, nullptr);
	for (UINT level = 0; level < Levels; ++level) {
		LevelSurfaces[level] = new Surface(this, level, Make_Desc(Format, Usage, Pool, std::max(1u, Width >> level), std::max(1u, Height >> level)));
	}

	if (Is_Render_Target()) {
		Dev->Create_Image(Gpu, WGPUTextureFormat_BGRA8Unorm, Width, Height, Levels, TARGET_USAGE);
	} else {
		Allocate_Cpu_Levels();
	}
}

void Texture::Allocate_Cpu_Levels(void)
{
	Dropped = false;
	CpuLevels.resize(Levels);
	for (UINT level = 0; level < Levels; ++level) {
		const D3DSURFACE_DESC &d = LevelSurfaces[level]->Desc;
		CpuLevels[level].assign(Get_Level_Size(Format, d.Width, d.Height), 0);
	}
}

void Texture::Drop_Cpu_Copy(void)
{
	const size_t BIG = 256 * 1024;
	if (Is_Render_Target() || CpuLevels.empty() || OpenLocks != 0 || !Get_Format_Info(Format).Compressed || CpuLevels[0].size() < BIG) {
		return;
	}
	if (Prepare_For_Sampling() != nullptr) {
		std::vector<std::vector<uint8_t>>().swap(CpuLevels);
		Dropped = true;
	}
}

Texture::~Texture()
{
	for (Surface *surface : LevelSurfaces) {
		delete surface;
	}
	Dev->Destroy_Image(Gpu);
	Dev->Release();
}

ULONG Texture::Release(void)
{
	const ULONG refs = --Refs;
	if (refs == 0) {
		delete this;
	}
	return refs;
}

HRESULT Texture::GetLevelDesc(UINT level, D3DSURFACE_DESC *desc)
{
	if (level >= Levels) {
		return D3DERR_INVALIDCALL;
	}
	*desc = LevelSurfaces[level]->Desc;
	return D3D_OK;
}

HRESULT Texture::GetSurfaceLevel(UINT level, RhiSurface **surface)
{
	if (level >= Levels) {
		*surface = nullptr;
		return D3DERR_INVALIDCALL;
	}
	AddRef();
	*surface = LevelSurfaces[level];
	return D3D_OK;
}

HRESULT Texture::LockRect(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD)
{
	CpuImage image;
	if (!Get_Level_Image(level, image)) {
		return D3DERR_INVALIDCALL;
	}
	++OpenLocks;
	locked->pBits = image.Bits + Lock_Offset(Format, image.Pitch, rect);
	locked->Pitch = INT(image.Pitch);
	return D3D_OK;
}

HRESULT Texture::UnlockRect(UINT level)
{
	if (level >= Levels) {
		return D3DERR_INVALIDCALL;
	}
	--OpenLocks;
	Dirty = true;
	return D3D_OK;
}

bool Texture::Get_Level_Image(UINT level, CpuImage &out)
{
	if (level >= Levels || (CpuLevels.empty() && !Dropped)) {
		return false;
	}
	if (Dropped) {
		Log("texture %s is used by the processor again, its picture is gone\n", Name.c_str());
		Allocate_Cpu_Levels();
	}
	const D3DSURFACE_DESC &d = LevelSurfaces[level]->Desc;
	out = { Format, d.Width, d.Height, Get_Pitch(Format, d.Width), CpuLevels[level].data() };
	return true;
}

GpuImage *Texture::Prepare_For_Sampling(void)
{
	if (!Is_Render_Target() && Dirty) {
		const WGPUTextureFormat format = Upload_Format(*Dev, Format, Width, Height);
		if (Gpu.Texture == nullptr) {
			if (!Dev->Create_Image(Gpu, format, Width, Height, Levels, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst)) {
				return nullptr;
			}
		} else {
			Dev->Before_Change(Gpu.UsedIn);
		}
		Dirty = false;

		const bool compressed = Get_Format_Info(Format).Compressed && format != WGPUTextureFormat_BGRA8Unorm;
		const bool bump = format == WGPUTextureFormat_RG8Snorm || format == WGPUTextureFormat_RGBA8Snorm;
		std::vector<uint8_t> converted;
		for (UINT level = 0; level < Levels; ++level) {
			CpuImage image;
			Get_Level_Image(level, image);
			WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
			destination.texture = Gpu.Texture;
			destination.mipLevel = level;
			WGPUTexelCopyBufferLayout layout = {};
			WGPUExtent3D size = { image.Width, image.Height, 1 };
			const uint8_t *bits = image.Bits;
			if (compressed) {
				// Small levels are stored as whole 4x4 blocks.
				size.width = (image.Width + 3) & ~3u;
				size.height = (image.Height + 3) & ~3u;
				layout.bytesPerRow = image.Pitch;
				layout.rowsPerImage = Get_Rows(Format, image.Height);
			} else {
				layout.bytesPerRow = image.Width * Get_Upload_Bytes(Format);
				layout.rowsPerImage = image.Height;
				if (Format != D3DFMT_A8R8G8B8) {
					converted.assign(size_t(layout.bytesPerRow) * image.Height, 0);
					if (bump) {
						for (unsigned y = 0; y < image.Height; ++y) {
							Convert_Bump_Row(Format, image.Bits + size_t(y) * image.Pitch, converted.data() + size_t(y) * layout.bytesPerRow, image.Width);
						}
					} else if (!Decode_Image(Format, image.Bits, image.Pitch, image.Width, image.Height, reinterpret_cast<uint32_t *>(converted.data()))) {
						Log("Texture format %d can't be converted\n", int(Format));
					}
					bits = converted.data();
				}
			}
			wgpuQueueWriteTexture(Dev->Get_Queue(), &destination, bits, size_t(layout.bytesPerRow) * layout.rowsPerImage, &layout, &size);
		}
	}
	return Gpu.View != nullptr ? &Gpu : nullptr;
}

/*
** Buffers
*/
static uint32_t NextBufferId = 1;

Buffer::Buffer(Device *device, UINT length, DWORD usage) :
	Data((size_t(length) + 3) & ~size_t(3)),
	Id(NextBufferId++),
	Dev(device),
	Streamed((usage & D3DUSAGE_DYNAMIC) != 0)
{
	Dev->AddRef();
}

Buffer::~Buffer()
{
	Dev->Destroy_Buffer(Gpu);
	Dev->Release();
}

HRESULT Buffer::Lock(UINT offset, UINT size, void **data)
{
	if (offset > Data.size() || (size != 0 && size_t(offset) + size > Data.size())) {
		return D3DERR_INVALIDCALL;
	}
	++Version;
	*data = Data.data() + offset;
	return D3D_OK;
}

WGPUBuffer Buffer::Get_Static(WGPUBufferUsage usage)
{
	if (Streamed) {
		return nullptr;
	}
	if (Gpu == nullptr) {
		Gpu = Dev->Create_Buffer(Data.size(), usage | WGPUBufferUsage_CopyDst);
		GpuVersion = Version - 1;
	}
	if (GpuVersion != Version) {
		if (++Changes > 8) {
			Streamed = true;		// changes all the time
			Dev->Destroy_Buffer(Gpu);
			Gpu = nullptr;
			return nullptr;
		}
		Dev->Before_Change(UsedIn);
		wgpuQueueWriteBuffer(Dev->Get_Queue(), Gpu, 0, Data.data(), Data.size());
		GpuVersion = Version;
	}
	Dev->Mark_Used(UsedIn);
	return Gpu;
}

} // namespace wgrhi
