/*
**	Command & Conquer Renegade(tm)
**	Copyright 2026 OpenW3D.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <iostream>

#include "directinput.h"
#include "debug.h"
#include "timemgr.h"
#include <SDL3/SDL_events.h>

char						DirectInput::DIKeyboardButtons[NUM_KEYBOARD_BUTTONS];
char						DirectInput::DIMouseButtons[NUM_MOUSE_BUTTONS];
int						DirectInput::DIMouseAxis[NUM_MOUSE_AXIS];
char						DirectInput::DIJoystickButtons[NUM_MOUSE_BUTTONS];
float						DirectInput::ButtonLastHitTime[NUM_KEYBOARD_BUTTONS];
Vector3					DirectInput::CursorPos (0, 0, 0);
bool						DirectInput::EatMouseHeld = false;
bool						DirectInput::Captured = false;
void *					DirectInput::DirectInputLibrary = nullptr;
int						DirectInput::LastKeyPressed = 0;
bool						DirectInput::RawMouseWanted = false;
bool						DirectInput::RawMouse = false;

#define		BUTTON_BIT_DOUBLE				8
#define		BUTTON_DOUBLE_THRESHHOLD	0.25f

// What the events since the last Read did to the buttons and axes; Read makes it the state of the frame.
static char	PendingKeys[DirectInput::NUM_KEYBOARD_BUTTONS];
static char	PendingMouse[DirectInput::NUM_MOUSE_BUTTONS];
static float	PendingAxis[DirectInput::NUM_MOUSE_AXIS];
static const int	WHEEL_STEP = 120;		// Windows' WHEEL_DELTA

bool						DirectInput::MouseLock = true;		// OpenW3D: lock mouse to window (not implemented for SDL3)
bool						DirectInput::MenuMode = false;
bool						DirectInput::Passive = false;

// SDL3 reads the mouse itself; raw input is not used here.
void DirectInput::Process_Raw_Input( void * ) {}

// OpenW3D: lock mouse to window option: stored only, SDL3 doesn't capture the mouse differently.
void DirectInput::Set_Mouse_Lock( bool onoff ) { MouseLock = onoff; }
void DirectInput::Set_Menu_Mode( bool onoff ) { MenuMode = onoff; }

// Notes a press or release. A button pressed and released between two reads is hit and released in that frame.
static void Note_Button( char &pending, bool down )
{
	if ( down ) {
		pending |= DirectInput::DI_BUTTON_HIT | DirectInput::DI_BUTTON_HELD;
	} else {
		pending |= DirectInput::DI_BUTTON_RELEASED;
		pending &= ~DirectInput::DI_BUTTON_HELD;
	}
}

// Moves the noted changes into the state: HIT and RELEASED are for one frame, HELD lasts.
static void Take_Buttons( char *state, char *pending, int count )
{
	for ( int i = 0; i < count; i++ ) {
		state[i] = pending[i];
		pending[i] &= DirectInput::DI_BUTTON_HELD;
	}
}

void DirectInput::Init( void )
{
	WWDEBUG_SAY(("DirectInput[SDL3]: Init\n"));
}

void DirectInput::Shutdown( void )
{
	WWDEBUG_SAY(("DirectInput[SDL3]: Shutdown\n"));
}

void DirectInput::Flush( void )
{
	memset( DIKeyboardButtons, 0, sizeof(DIKeyboardButtons) );
	memset( DIMouseButtons, 0, sizeof(DIMouseButtons) );
	memset( DIMouseAxis, 0, sizeof(DIMouseAxis) );
	memset( DIJoystickButtons, 0, sizeof(DIJoystickButtons) );
	memset( PendingKeys, 0, sizeof(PendingKeys) );
	memset( PendingMouse, 0, sizeof(PendingMouse) );
	memset( PendingAxis, 0, sizeof(PendingAxis) );
}

void DirectInput::Acquire(void)
{
	WWDEBUG_SAY(("DirectInput[SDL3]: Acquire\n"));
}

void DirectInput::Unacquire(void)
{
	WWDEBUG_SAY(("DirectInput[SDL3]: Unacquire\n"));
}

void DirectInput::ReadKeyboard( void )
{
	Take_Buttons( DIKeyboardButtons, PendingKeys, NUM_KEYBOARD_BUTTONS );

	// Set Dupe Keys
	DIKeyboardButtons[ DIK_CONTROL ]	= DIKeyboardButtons[ DIK_LCONTROL ]	| DIKeyboardButtons[ DIK_RCONTROL ];
	DIKeyboardButtons[ DIK_SHIFT ]	= DIKeyboardButtons[ DIK_LSHIFT ]	| DIKeyboardButtons[ DIK_RSHIFT ];
	DIKeyboardButtons[ DIK_ALT ]		= DIKeyboardButtons[ DIK_LALT ]		| DIKeyboardButtons[ DIK_RALT ];
	DIKeyboardButtons[ DIK_WIN ]		= DIKeyboardButtons[ DIK_LWIN ]		| DIKeyboardButtons[ DIK_RWIN ];
}

void DirectInput::ReadMouse( void )
{
	Take_Buttons( DIMouseButtons, PendingMouse, NUM_MOUSE_BUTTONS );

	for ( int i = 0; i < NUM_MOUSE_AXIS; i++ ) {
		DIMouseAxis[i] = (int)PendingAxis[i];
		PendingAxis[i] -= (float)DIMouseAxis[i];	// parts of a step count next time
	}

	//
	//	"Eat" the left mouse button as necessary
	//
	if ( DIMouseButtons[ BUTTON_MOUSE_LEFT & 0xFF ] & DI_BUTTON_RELEASED ) {
		EatMouseHeld = false;
	}
	if ( EatMouseHeld ) {
		DIMouseButtons[ BUTTON_MOUSE_LEFT & 0xFF ] = DI_BUTTON_RELEASED;
	}
}

void DirectInput::Read( void )
{
	ReadKeyboard();
	ReadMouse();
	Update_Double_Clicks();
}

void DirectInput::Update_Double_Clicks( void )
{
	const float time_delta = TimeManager::Get_Frame_Real_Seconds();
	for ( int index = 0; index < NUM_KEYBOARD_BUTTONS; index++ ) {
		ButtonLastHitTime[index] += time_delta;
		if ( DIKeyboardButtons[index] & DI_BUTTON_HIT ) {
			if ( ButtonLastHitTime[index] <= BUTTON_DOUBLE_THRESHHOLD ) {
				DIKeyboardButtons[index] |= BUTTON_BIT_DOUBLE;
			}
			ButtonLastHitTime[index] = 0;
		}
	}
}

void DirectInput::Eat_Mouse_Held_States (void)
{
	if (	(DIMouseButtons[BUTTON_MOUSE_LEFT & 0xFF] & DI_BUTTON_HELD) ||
			(DIMouseButtons[BUTTON_MOUSE_LEFT & 0xFF] & DI_BUTTON_HIT))
	{
		EatMouseHeld = true;
	}

	return ;
}

int	DirectInput::Get_Joystick_Axis_State( JoystickAxis axis )
{
	return 0;
}

void DirectInput::SDL3_Key_Pressed( SDL_KeyboardEvent *evt )
{
	if ( evt->repeat || evt->scancode <= SDL_SCANCODE_UNKNOWN || evt->scancode >= DIK_SHIFT ) return;
	Note_Button( PendingKeys[ evt->scancode ], evt->down );
	if ( evt->down ) {
		LastKeyPressed = evt->scancode;
	}
}

// The event's position must be in pixels of the game's picture (Commando/sdlevents.cpp).
void DirectInput::SDL3_Mouse_Motion_Event( SDL_MouseMotionEvent *evt )
{
	CursorPos.X = evt->x;
	CursorPos.Y = evt->y;
	PendingAxis[ MOUSE_X_AXIS ] += evt->xrel;
	PendingAxis[ MOUSE_Y_AXIS ] += evt->yrel;
}

void DirectInput::SDL3_Mouse_Button_Event( SDL_MouseButtonEvent *evt )
{
	int index = 0;
	switch ( evt->button ) {
		case SDL_BUTTON_LEFT:	index = BUTTON_MOUSE_LEFT; break;
		case SDL_BUTTON_RIGHT:	index = BUTTON_MOUSE_RIGHT; break;
		case SDL_BUTTON_MIDDLE:	index = BUTTON_MOUSE_CENTER; break;
		default: return;
	}
	Note_Button( PendingMouse[ index & 0xFF ], evt->down );
}

void DirectInput::SDL3_Mouse_Wheel_Event( SDL_MouseWheelEvent *evt )
{
	const float steps = evt->direction == SDL_MOUSEWHEEL_FLIPPED ? -evt->y : evt->y;
	PendingAxis[ MOUSE_Z_AXIS ] += steps * WHEEL_STEP;
	CursorPos.Z += steps * WHEEL_STEP * 2;		// as the Windows version counts it
}
