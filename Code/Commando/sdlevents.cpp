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
** Input with SDL: what Main_Window_Proc (winmain.cpp) does with the messages of a Windows window.
*/

#include "always.h"
#include "sdlevents.h"
#include "sdlkeys.h"
#include "win.h"
#include "combat.h"
#include "dialogcontrol.h"
#include "dialogmgr.h"
#include "directinput.h"
#include "gamemode.h"
#include "input.h"
#include "renegadedialogmgr.h"
#include "wwuiinput.h"
#include "ww3d.h"

#include <SDL3/SDL.h>

#ifdef __EMSCRIPTEN__
#include "web/mouselock.h"
#endif

extern WWUIInputClass *_TheWWUIInput;

static void Send_Message(UINT message, WPARAM param, LPARAM flags = 0)
{
	if (_TheWWUIInput != nullptr && Input::Is_Console_Enabled() == false) {
		LRESULT result = 0;
		if (_TheWWUIInput->ProcessMessage(MainWindow, message, param, flags, result)) {
			return;
		}
	}
	if (message == WM_CHAR) {
		Input::Console_Add_Key(int(param));
	}
}

static void Handle_Key(const SDL_KeyboardEvent &key)
{
	const int vk = SDL_Scancode_To_VK(key.scancode);
	if (vk != 0) {
		Send_Message(key.down ? WM_KEYDOWN : WM_KEYUP, WPARAM(vk), key.repeat ? 0x40000000 : 0);
	}
	if (!key.down) {
		return;
	}
	// Windows sends these as characters too; SDL only sends printable text.
	if (vk == VK_BACK || vk == VK_RETURN || vk == VK_ESCAPE || vk == VK_TAB) {
		Send_Message(WM_CHAR, WPARAM(vk));
	}
}

// What was typed, with shift and the user's keyboard layout applied. The game's characters have 16 bits.
static void Handle_Text(const char *text)
{
	while (const Uint32 code = SDL_StepUTF8(&text, nullptr)) {
		if (code >= 32 && code < 0x10000) {
			Send_Message(WM_CHAR, WPARAM(code));
		}
	}
}

// Text only while there is a place for it: in a browser, keys that may be text keep their other meaning for
// the browser as well (Alt opens Firefox's menu, for example).
static void Update_Text_Input(void)
{
	SDL_Window *window = reinterpret_cast<SDL_Window *>(MainWindow);
	DialogControlClass *focus = DialogMgrClass::Get_Focus();
	const bool wanted = Input::Is_Console_Enabled() || (focus != nullptr && focus->As_EditCtrlClass() != nullptr);
	if (window != nullptr && wanted != SDL_TextInputActive(window)) {
		if (wanted) {
			SDL_StartTextInput(window);
		} else {
			SDL_StopTextInput(window);
		}
	}
}

// Holds the mouse while playing, so that it can turn without end; the menus have it free.
static void Update_Mouse_Lock(void)
{
	SDL_Window *window = reinterpret_cast<SDL_Window *>(MainWindow);
	GameModeClass *combat = GameModeManager::Find("Combat");
	const bool wanted = window != nullptr && GameInFocus && combat != nullptr && combat->Is_Active() &&
		!CombatManager::Is_Loading_Level() && !Input::Is_Menu_Enabled();
#ifdef __EMSCRIPTEN__
	if (Browser_Took_Mouse_Lock(wanted)) {
		SDL_KeyboardEvent escape = {};
		escape.scancode = SDL_SCANCODE_ESCAPE;
		escape.down = true;
		DirectInput::SDL3_Key_Pressed(&escape);
		escape.down = false;
		DirectInput::SDL3_Key_Pressed(&escape);
	}
#endif
	if (window != nullptr && wanted != SDL_GetWindowRelativeMouseMode(window)) {
		SDL_SetWindowRelativeMouseMode(window, wanted);
	}
}

// The window shows the game's picture scaled; the game wants positions in its own pixels.
static void To_Picture(SDL_WindowID window_id, float &x, float &y)
{
	int window_width = 0, window_height = 0, width = 0, height = 0, bits = 0;
	bool windowed = false;
	SDL_GetWindowSize(SDL_GetWindowFromID(window_id), &window_width, &window_height);
	WW3D::Get_Device_Resolution(width, height, bits, windowed);
	if (window_width > 0 && window_height > 0 && width > 0 && height > 0) {
		x *= float(width) / float(window_width);
		y *= float(height) / float(window_height);
	}
}

void Handle_SDL_Events(void)
{
	Update_Text_Input();
	Update_Mouse_Lock();

	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		switch (event.type) {
			case SDL_EVENT_KEY_DOWN:
			case SDL_EVENT_KEY_UP:
				DirectInput::SDL3_Key_Pressed(&event.key);
				Handle_Key(event.key);
				break;

			case SDL_EVENT_TEXT_INPUT:
				Handle_Text(event.text.text);
				break;

			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_MOUSE_BUTTON_UP:
				DirectInput::SDL3_Mouse_Button_Event(&event.button);
				break;

			case SDL_EVENT_MOUSE_MOTION:
				To_Picture(event.motion.windowID, event.motion.x, event.motion.y);
				DirectInput::SDL3_Mouse_Motion_Event(&event.motion);
				break;

			case SDL_EVENT_MOUSE_WHEEL:
				DirectInput::SDL3_Mouse_Wheel_Event(&event.wheel);
				break;

			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				GameInFocus = true;
				break;

			case SDL_EVENT_WINDOW_FOCUS_LOST:
				GameInFocus = false;
				break;

			default:
				break;
		}
	}
}
