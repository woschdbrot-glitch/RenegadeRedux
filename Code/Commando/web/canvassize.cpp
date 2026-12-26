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
** The game draws as many pixels as its canvas has on the screen, so that nothing is scaled.
*/

#include "canvassize.h"

#include "combat.h"
#include "dlgconfigvideotab.h"
#include "ww3d.h"

#include <emscripten/emscripten.h>
#include <emscripten/html5.h>

void Follow_Canvas_Size(void)
{
	static int seen_width = 0, seen_height = 0;
	static double seen_since = 0.0;

	double css_width = 0.0, css_height = 0.0;
	emscripten_get_element_css_size("#canvas", &css_width, &css_height);
	const double ratio = emscripten_get_device_pixel_ratio();
	const int width = int(css_width * ratio + 0.5) & ~1, height = int(css_height * ratio + 0.5) & ~1;
	const double now = emscripten_get_now();
	if (width != seen_width || height != seen_height) {		// still being dragged
		seen_width = width;
		seen_height = height;
		seen_since = now;
		return;
	}
	if (now - seen_since < 250.0 || width < 640 || height < 480 || CombatManager::Is_Loading_Level()) {
		return;
	}
	int current_width = 0, current_height = 0, bits = 0;
	bool windowed = false;
	WW3D::Get_Device_Resolution(current_width, current_height, bits, windowed);
	if (current_width != width || current_height != height) {
		DlgConfigVideoTabClass::Request_Resolution(width, height);
		seen_since = now + 1000.0;		// not again at once should it fail
	}
}
