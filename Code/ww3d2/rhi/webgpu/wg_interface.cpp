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
** WebGPU backend: RhiInterface (adapter, display modes, caps, device creation).
**
** The abilities are those of the reference D3D9 card (../rhi_format.h), so the engine takes the same code paths as
** on Windows. The "monitor" is the page's canvas.
*/

#include "wg_device.h"

#include <emscripten/em_asm.h>
#include <emscripten/html5.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace wgrhi {

void Log(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	fputs("WebGPU: ", stdout);
	vfprintf(stdout, format, args);
	va_end(args);
	fflush(stdout);
}

WGPUDevice Get_Browser_Device(void)
{
	static WGPUDevice device = EM_ASM_INT({ return Module['preinitializedWebGPUDevice'] ? 1 : 0; }) != 0 ? emscripten_webgpu_get_device() : nullptr;
	return device;
}

void Get_Canvas_Size(unsigned &width, unsigned &height)
{
	double css_width = 0.0, css_height = 0.0;
	emscripten_get_element_css_size("#canvas", &css_width, &css_height);
	const double ratio = emscripten_get_device_pixel_ratio();
	width = unsigned(css_width * ratio + 0.5) & ~1u;
	height = unsigned(css_height * ratio + 0.5) & ~1u;
	if (width < 640 || height < 480) {
		width = 1280;
		height = 720;
	}
}

namespace {

struct DisplayMode { UINT Width, Height; };

class Interface final : public RhiInterface
{
public:
	Interface(void)
	{
		unsigned width, height;
		Get_Canvas_Size(width, height);
		Modes = { { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 720 }, { 1280, 1024 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 } };
		Canvas = { width, height };
		bool known = false;
		for (const DisplayMode &mode : Modes) {
			known = known || (mode.Width == width && mode.Height == height);
		}
		if (!known) {
			Modes.push_back(Canvas);
			std::sort(Modes.begin(), Modes.end(), [](const DisplayMode &a, const DisplayMode &b) { return a.Width != b.Width ? a.Width < b.Width : a.Height < b.Height; });
		}
	}

	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override
	{
		const ULONG refs = --Refs;
		if (refs == 0) {
			delete this;
		}
		return refs;
	}

	UINT GetAdapterCount(void) override { return 1; }

	HRESULT GetAdapterIdentifier(UINT adapter, DWORD, D3DADAPTER_IDENTIFIER9 *id) override
	{
		if (adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		memset(id, 0, sizeof(*id));
		Reference_Identity(*id);
		strncpy(id->Description, "WebGPU", sizeof(id->Description) - 1);
		strncpy(id->DeviceName, "canvas", sizeof(id->DeviceName) - 1);
		return D3D_OK;
	}

	UINT GetAdapterModeCount(UINT adapter, D3DFORMAT format) override
	{
		return adapter == 0 && format == D3DFMT_X8R8G8B8 ? UINT(Modes.size()) : 0;
	}

	HRESULT EnumAdapterModes(UINT adapter, D3DFORMAT format, UINT index, D3DDISPLAYMODE *mode) override
	{
		if (adapter != 0 || format != D3DFMT_X8R8G8B8 || index >= Modes.size()) {
			return D3DERR_INVALIDCALL;
		}
		*mode = { Modes[index].Width, Modes[index].Height, 60, D3DFMT_X8R8G8B8 };
		return D3D_OK;
	}

	HRESULT GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE *mode) override
	{
		if (adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		*mode = { Canvas.Width, Canvas.Height, 60, D3DFMT_X8R8G8B8 };
		return D3D_OK;
	}

	HRESULT GetDeviceCaps(UINT adapter, D3DDEVTYPE, D3DCAPS9 *caps) override
	{
		if (adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		*caps = Reference_Caps();
		return D3D_OK;
	}

	HRESULT CheckDeviceFormat(UINT adapter, D3DDEVTYPE, D3DFORMAT adapter_format, DWORD usage, D3DRESOURCETYPE type, D3DFORMAT format) override
	{
		if (adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		return Reference_Supports_Format(adapter_format, usage, type, format) ? D3D_OK : D3DERR_NOTAVAILABLE;
	}

	HRESULT CheckDepthStencilMatch(UINT adapter, D3DDEVTYPE, D3DFORMAT adapter_format, D3DFORMAT render_target, D3DFORMAT depth) override
	{
		if (adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		return Reference_Supports_Depth_Match(adapter_format, render_target, depth) ? D3D_OK : D3DERR_NOTAVAILABLE;
	}

	HRESULT CreateDevice(UINT adapter, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS *params, RhiDevice **device) override
	{
		*device = nullptr;
		if (adapter != 0) {
			return D3DERR_INVALIDCALL;
		}
		HRESULT result = D3DERR_NOTAVAILABLE;
		Device *created = new Device(Get_Browser_Device(), params, &result);
		if (FAILED(result)) {
			created->Release();
			return result;
		}
		*device = created;
		return D3D_OK;
	}

private:
	~Interface() override = default;

	std::vector<DisplayMode> Modes;
	DisplayMode Canvas;
	std::atomic<ULONG> Refs{1};
};

} // namespace

} // namespace wgrhi

bool Rhi_Supports_Enhancement(RhiEnhancement which)
{
	return which == RhiEnhancement::ANTIALIASING || which == RhiEnhancement::HDR ||
		which == RhiEnhancement::SUN_SHADOWS || which == RhiEnhancement::AMBIENT_OCCLUSION ||
		which == RhiEnhancement::SOFT_PARTICLES || which == RhiEnhancement::WATER || which == RhiEnhancement::WEATHER ||
		which == RhiEnhancement::GRASS || which == RhiEnhancement::VOLUMETRIC_FOG || which == RhiEnhancement::REFLECTIONS;
}

bool Rhi_Supports_Ray_Tracing(void) { return false; }
bool Rhi_Supports_Upscalers(void) { return false; }
bool Rhi_Size_Follows_Window(void) { return true; }

RhiInterface *Rhi_Create_Interface(void)
{
	if (wgrhi::Get_Browser_Device() == nullptr) {
		wgrhi::Log("the browser gave no graphics device\n");
		return nullptr;
	}
	return new wgrhi::Interface();
}
