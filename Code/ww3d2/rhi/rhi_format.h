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

#pragma once

/*
** What every backend needs, whatever graphics API it draws with: D3D9 pixel formats on the CPU, and the
** abilities of the reference D3D9 card that the backends report.
*/

#include "rhi.h"

#include <cstdint>

namespace rhishared {

/*
** Formats (rhi_format.cpp)
*/
struct FormatInfo
{
	unsigned BytesPerBlock;	// bytes per pixel, or per 4x4 block when Compressed
	bool Compressed;		// DXT1-5
	bool Depth;
	bool Known;
};

FormatInfo Get_Format_Info(D3DFORMAT format);
unsigned Get_Pitch(D3DFORMAT format, unsigned width);		// bytes per row (per block row when compressed)
unsigned Get_Rows(D3DFORMAT format, unsigned height);		// rows (block rows when compressed)
unsigned Get_Level_Size(D3DFORMAT format, unsigned width, unsigned height);

unsigned Get_Upload_Bytes(D3DFORMAT format);	// bytes per texel of an uncompressed format on the GPU
bool Convert_Bump_Row(D3DFORMAT format, const uint8_t *src, uint8_t *dst, unsigned width);	// bump formats -> SNORM upload

// Converts one row of 'width' pixels to/from 0xAARRGGBB (D3DCOLOR). False if unsupported.
bool Decode_Row(D3DFORMAT format, const uint8_t *src, uint32_t *dst, unsigned width);
bool Encode_Row(D3DFORMAT format, const uint32_t *src, uint8_t *dst, unsigned width);

// Decodes a full level (handles DXT) into 0xAARRGGBB. False if unsupported.
bool Decode_Image(D3DFORMAT format, const uint8_t *src, unsigned pitch, unsigned width, unsigned height, uint32_t *dst);
bool Encode_Image(D3DFORMAT format, const uint32_t *src, unsigned width, unsigned height, uint8_t *dst, unsigned pitch);

// D3DXLoadSurfaceFromSurface semantics on CPU memory.
struct CpuImage
{
	D3DFORMAT Format;
	unsigned Width;
	unsigned Height;
	unsigned Pitch;
	uint8_t *Bits;
};
HRESULT Load_Image_From_Image(const CpuImage &dst, const RECT *dst_rect, const CpuImage &src, const RECT *src_rect, DWORD filter, D3DCOLOR color_key);

/*
** Reference D3D9 profile (rhi_reference.cpp)
*/
const D3DCAPS9 &Reference_Caps(void);
bool Reference_Supports_Format(D3DFORMAT display, DWORD usage, D3DRESOURCETYPE type, D3DFORMAT format);
bool Reference_Supports_Depth_Match(D3DFORMAT display, D3DFORMAT render_target, D3DFORMAT depth);
void Reference_Identity(D3DADAPTER_IDENTIFIER9 &id);	// the reference driver and card

} // namespace rhishared
