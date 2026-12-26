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
** The browser's side of holding the mouse while playing.
*/

#include "mouselock.h"

#include <emscripten/html5.h>

bool Browser_Took_Mouse_Lock(bool wanted)
{
	static bool was_locked = false;
	EmscriptenPointerlockChangeEvent status = {};
	const bool locked = emscripten_get_pointerlock_status(&status) == EMSCRIPTEN_RESULT_SUCCESS && status.isActive;
	const bool taken = wanted && was_locked && !locked;
	was_locked = locked;
	return taken;
}
