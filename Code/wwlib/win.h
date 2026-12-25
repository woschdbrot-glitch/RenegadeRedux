/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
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

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : Command & Conquer                                            *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/wwlib/win.h                                  $*
 *                                                                                             *
 *                      $Author:: Ian_l                                                       $*
 *                                                                                             *
 *                     $Modtime:: 10/16/01 2:42p                                              $*
 *                                                                                             *
 *                    $Revision:: 11                                                          $*
 *                                                                                             *
 *---------------------------------------------------------------------------------------------*
 * Functions:                                                                                  *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */
#if _MSC_VER >= 1000
#pragma once
#endif // _MSC_VER >= 1000

#ifndef WIN_H
#define WIN_H

/*
**	This header file includes the Windows headers. If there are any special pragmas that need
**	to occur around this process, they are performed here. Typically, certain warnings will need
**	to be disabled since the Windows headers are repleat with illegal and dangerous constructs.
**
**	Within the windows headers themselves, Microsoft has disabled the warnings 4290, 4514,
**	4069, 4200, 4237, 4103, 4001, 4035, 4164. Makes you wonder, eh?
*/

#ifdef _WIN32
#include	<windows.h>
#else
#include <cstdint>
#include <cstring>
#include <chrono>
// Minimal stand-ins for the Win32 message-pump types a few headers still declare in their
// public interface (e.g. wwui's IME support). Nothing on this platform sends real Windows
// messages; these exist only so such headers still parse. See docs/WEB_STATUS.md.
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef intptr_t LRESULT;
typedef void *HWND;
typedef void *HIMC;
typedef void *HKL;
struct LOGFONTA { int dummy; };
typedef LOGFONTA *LPLOGFONT;
struct CANDIDATELIST; // imm.h; only ever used behind a pointer here, see docs/WEB_STATUS.md.

// No real keyboard/mouse polling here yet (input wiring is milestone M4, see CLAUDE.md);
// these keep wwui's existing Windows-style polling calls compiling with an honest "nothing
// is pressed" answer until that's replaced with real SDL3 input.
inline unsigned long GetTickCount(void)
{
	using namespace std::chrono;
	static const auto start = steady_clock::now();
	return static_cast<unsigned long>(duration_cast<milliseconds>(steady_clock::now() - start).count());
}
inline bool GetKeyboardState(uint8_t *state)
{
	memset(state, 0, 256);
	return true;
}
inline short GetAsyncKeyState(int)
{
	return 0;
}
inline bool SystemParametersInfo(unsigned int action, unsigned int, void *out, unsigned int)
{
	if (action == SPI_GETWHEELSCROLLLINES && out) {
		*static_cast<UINT *>(out) = 3; // Windows' own typical default; nothing to read it from here.
		return true;
	}
	return false;
}

// winuser.h packing macros, used here only as plain integer packing/unpacking, never for a
// real Windows message.
#define LOWORD(l) ((WORD)((uintptr_t)(l) & 0xffff))
#define HIWORD(l) ((WORD)(((uintptr_t)(l) >> 16) & 0xffff))
#define MAKELONG(a, b) ((long)(((WORD)((uintptr_t)(a) & 0xffff)) | (((DWORD)((WORD)((uintptr_t)(b) & 0xffff))) << 16)))
#endif
//#include <mmsystem.h>
//#include	<windowsx.h>
//#include	<winnt.h>
//#include	<winuser.h>

extern bool GameInFocus;

#ifdef _WIN32
extern HINSTANCE	ProgramInstance;
extern HWND			MainWindow;

#ifdef _DEBUG

void Print_Win32Error(unsigned int win32Error);

#else // _DEBUG

#define Print_Win32Error

#endif // _DEBUG

#endif // _WIN32

#endif // WIN_H
