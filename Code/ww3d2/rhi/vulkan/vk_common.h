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
** Shared declarations of the Vulkan RHI backend.
**
** Model:
**  - Every resource keeps its contents in CPU memory in its D3D9 format, so Lock/Unlock and the
**    D3DX-style helpers behave exactly like D3D9. GPU copies are created/updated lazily when a
**    resource is used for drawing ("dirty" tracking), on the main thread.
**  - Render targets and depth buffers are GPU-only; reading them goes through explicit readback.
**  - All images we own stay in VK_IMAGE_LAYOUT_GENERAL; ordering is done with memory barriers.
*/

#ifdef _WIN32
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#endif

#include "../rhi.h"
#include "../rhi_format.h"

#include <volk.h>

// VMA fetches Vulkan entry points at runtime (volk provides the loader).
#ifndef VMA_STATIC_VULKAN_FUNCTIONS
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#endif
#include <vk_mem_alloc.h>

#include <atomic>
#include <cstdint>
#include <vector>

namespace vkrhi {

class Device;

using namespace rhishared;	// formats and reference profile (../rhi_format.h)

// The GPU format a D3D9 format is uploaded as. Uncompressed formats are converted to B8G8R8A8.
VkFormat Get_Upload_Format(D3DFORMAT format);

/*
** GPU image owned by a resource.
*/
struct GpuImage
{
	VkImage Image = VK_NULL_HANDLE;
	VmaAllocation Allocation = nullptr;
	VkImageView View = VK_NULL_HANDLE;				// all levels (sampling)
	VkImageView AttachmentView = VK_NULL_HANDLE;	// level 0 (render target / depth)
	VkFormat Format = VK_FORMAT_UNDEFINED;
	bool Initialized = false;						// transitioned UNDEFINED -> GENERAL
	unsigned Width = 0;
	unsigned Height = 0;
	unsigned Levels = 0;
	VkImageAspectFlags Aspect = 0;
	bool WrittenByGpu = false;	// written as attachment / transfer since the last read barrier
};

/*
** Logging
*/
void Log(const char *format, ...);

} // namespace vkrhi
