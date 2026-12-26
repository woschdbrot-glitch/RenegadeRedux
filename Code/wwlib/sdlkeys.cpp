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
** The keyboard as Windows describes it, on top of SDL.
*/

#include "sdlkeys.h"

#ifdef OPENW3D_SDL3

#include "win.h"

#include <SDL3/SDL_keyboard.h>
#include <cstring>

int SDL_Scancode_To_VK(int scancode)
{
	if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z) {
		return 'A' + (scancode - SDL_SCANCODE_A);
	}
	if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9) {
		return '1' + (scancode - SDL_SCANCODE_1);
	}
	if (scancode >= SDL_SCANCODE_F1 && scancode <= SDL_SCANCODE_F12) {
		return VK_F1 + (scancode - SDL_SCANCODE_F1);
	}
	switch (scancode) {
		case SDL_SCANCODE_0: return '0';
		case SDL_SCANCODE_RETURN:
		case SDL_SCANCODE_KP_ENTER: return VK_RETURN;
		case SDL_SCANCODE_ESCAPE: return VK_ESCAPE;
		case SDL_SCANCODE_BACKSPACE: return VK_BACK;
		case SDL_SCANCODE_TAB: return VK_TAB;
		case SDL_SCANCODE_SPACE: return VK_SPACE;
		case SDL_SCANCODE_LSHIFT:
		case SDL_SCANCODE_RSHIFT: return VK_SHIFT;
		case SDL_SCANCODE_LCTRL:
		case SDL_SCANCODE_RCTRL: return VK_CONTROL;
		case SDL_SCANCODE_HOME: return VK_HOME;
		case SDL_SCANCODE_END: return VK_END;
		case SDL_SCANCODE_PAGEUP: return VK_PRIOR;
		case SDL_SCANCODE_PAGEDOWN: return VK_NEXT;
		case SDL_SCANCODE_DELETE: return VK_DELETE;
		case SDL_SCANCODE_LEFT: return VK_LEFT;
		case SDL_SCANCODE_UP: return VK_UP;
		case SDL_SCANCODE_RIGHT: return VK_RIGHT;
		case SDL_SCANCODE_DOWN: return VK_DOWN;
		default: return 0;
	}
}

#ifndef _WIN32

bool GetKeyboardState(uint8_t *state)
{
	memset(state, 0, 256);
	int count = 0;
	const bool *keys = SDL_GetKeyboardState(&count);
	for (int scancode = 0; scancode < count; ++scancode) {
		if (keys[scancode]) {
			state[SDL_Scancode_To_VK(scancode)] = 0x80;
		}
	}
	state[0] = 0;
	return true;
}

short GetAsyncKeyState(int key)
{
	uint8_t state[256];
	GetKeyboardState(state);
	return key > 0 && key < 256 && state[key] != 0 ? short(0x8000) : short(0);
}

#endif // !_WIN32

#endif // OPENW3D_SDL3
