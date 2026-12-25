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
#include <ctime>
#include <thread>
#include <unistd.h>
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
typedef void *HANDLE;
typedef int BOOL;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
typedef void *HIMC;
typedef void *HKL;
struct LOGFONTA { int dummy; };
typedef LOGFONTA *LPLOGFONT;
struct CANDIDATELIST; // imm.h; only ever used behind a pointer here, see docs/WEB_STATUS.md.

struct SYSTEMTIME
{
	WORD wYear;
	WORD wMonth;
	WORD wDayOfWeek;
	WORD wDay;
	WORD wHour;
	WORD wMinute;
	WORD wSecond;
	WORD wMilliseconds;
};
typedef SYSTEMTIME *LPSYSTEMTIME;

struct FILETIME
{
	DWORD dwLowDateTime;
	DWORD dwHighDateTime;
};

// Real wall-clock time (not a monotonic counter like GetTickCount above), for code that wants
// to show or log a date, not measure durations.
inline void GetSystemTime(SYSTEMTIME *out)
{
	using namespace std::chrono;
	const auto now = system_clock::now();
	const std::time_t now_time = system_clock::to_time_t(now);
	std::tm tm_utc{};
	gmtime_r(&now_time, &tm_utc);
	const auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
	out->wYear = static_cast<WORD>(tm_utc.tm_year + 1900);
	out->wMonth = static_cast<WORD>(tm_utc.tm_mon + 1);
	out->wDayOfWeek = static_cast<WORD>(tm_utc.tm_wday);
	out->wDay = static_cast<WORD>(tm_utc.tm_mday);
	out->wHour = static_cast<WORD>(tm_utc.tm_hour);
	out->wMinute = static_cast<WORD>(tm_utc.tm_min);
	out->wSecond = static_cast<WORD>(tm_utc.tm_sec);
	out->wMilliseconds = static_cast<WORD>(ms);
}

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
inline void Sleep(unsigned long milliseconds)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}
inline unsigned long GetCurrentProcessId(void)
{
	return static_cast<unsigned long>(getpid());
}
inline bool SystemParametersInfo(unsigned int action, unsigned int, void *out, unsigned int)
{
	if (action == SPI_GETWHEELSCROLLLINES && out) {
		*static_cast<UINT *>(out) = 3; // Windows' own typical default; nothing to read it from here.
		return true;
	}
	return false;
}

// There is no OS-level "computer name" or "user name" inside a browser tab; these are used
// only for a diagnostics log, where a clear placeholder is the honest answer.
#define MAX_COMPUTERNAME_LENGTH 15
#define UNLEN 256
inline bool GetComputerNameA(char *buffer, DWORD *size)
{
	static const char name[] = "Web Browser";
	strncpy(buffer, name, *size);
	*size = static_cast<DWORD>(sizeof(name) - 1);
	return true;
}
inline bool GetUserNameA(char *buffer, DWORD *size)
{
	static const char name[] = "Player";
	strncpy(buffer, name, *size);
	*size = static_cast<DWORD>(sizeof(name) - 1);
	return true;
}

// winuser.h packing macros, used here only as plain integer packing/unpacking, never for a
// real Windows message.
#define ARRAYSIZE(a) (sizeof(a) / sizeof((a)[0]))
#define LOWORD(l) ((WORD)((uintptr_t)(l) & 0xffff))
#define HIWORD(l) ((WORD)(((uintptr_t)(l) >> 16) & 0xffff))
#define MAKELONG(a, b) ((long)(((WORD)((uintptr_t)(a) & 0xffff)) | (((DWORD)((WORD)((uintptr_t)(b) & 0xffff))) << 16)))
#endif
//#include <mmsystem.h>
//#include	<windowsx.h>
//#include	<winnt.h>
//#include	<winuser.h>

extern bool GameInFocus;

// The game's main window handle. On this platform it is always null for now (no real SDL3
// window is wired up yet - that is milestone M3/M4, see CLAUDE.md); a null RHI backend and a
// null window handle are consistent with each other.
extern HWND MainWindow;

#ifdef _WIN32
extern HINSTANCE	ProgramInstance;

#ifdef _DEBUG

void Print_Win32Error(unsigned int win32Error);

#else // _DEBUG

#define Print_Win32Error

#endif // _DEBUG

#endif // _WIN32

#endif // WIN_H
