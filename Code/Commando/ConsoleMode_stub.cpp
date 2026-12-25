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

// ConsoleMode.cpp (excluded for this platform, see docs/WEB_STATUS.md) opens a real Win32
// console window to run the dedicated/master/slave server with no graphics - there is no such
// thing as a separate text console window in a browser. This stub keeps the same public
// interface so the ~30 other files that call ConsoleBox still link; it is never "exclusive"
// (a browser tab always has its normal UI) and plain text goes to stdout, which Emscripten
// already forwards to the browser's own developer console.

#include "ConsoleMode.h"
#include "wwstring.h"
#include <cstdio>
#include <cstdarg>

ConsoleModeClass ConsoleBox;

ConsoleModeClass::ConsoleModeClass(void) :
	ConsoleInputHandle(nullptr),
	ConsoleOutputHandle(nullptr),
	ConsoleWindow(nullptr),
	LastKeypressTime(0),
	Pos(0),
	IsExclusive(false),
	ProfileMode(false),
	LastProfileCRC(0),
	LastProfilePrint(0)
{
	Title[0] = '\0';
}

ConsoleModeClass::~ConsoleModeClass(void)
{
}

void ConsoleModeClass::Init(void)
{
}

void ConsoleModeClass::Set_Title(char *, char *)
{
}

void ConsoleModeClass::Think()
{
}

void ConsoleModeClass::Wait_For_Keypress(void)
{
}

void ConsoleModeClass::Print(char const *string, ...)
{
	va_list args;
	va_start(args, string);
	vprintf(string, args);
	va_end(args);
}

void ConsoleModeClass::Print_Maybe(char const *string, ...)
{
	va_list args;
	va_start(args, string);
	vprintf(string, args);
	va_end(args);
}

void ConsoleModeClass::Static_Print_Maybe(char const *string, ...)
{
	va_list args;
	va_start(args, string);
	vprintf(string, args);
	va_end(args);
}

void ConsoleModeClass::Add_Message(WideStringClass *, Vector3 *, bool)
{
}

void ConsoleModeClass::Update_Profile(StringClass)
{
}

void ConsoleModeClass::Handle_Profile_Key(int)
{
}

HWND ConsoleModeClass::Get_Slave_Window_By_Title(char *, char *)
{
	return nullptr;
}

StringClass ConsoleModeClass::Compose_Window_Title(char *, char *, bool)
{
	return StringClass("");
}

void ConsoleModeClass::cprintf(char const *string, ...)
{
	va_list args;
	va_start(args, string);
	vprintf(string, args);
	va_end(args);
}

void ConsoleModeClass::Log_To_Disk(const char *)
{
}

const char *ConsoleModeClass::Get_Log_File_Name(void)
{
	return "";
}

void ConsoleModeClass::Apply_Attributes(void)
{
}
