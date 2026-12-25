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

// The real AutoStart.cpp (excluded for this platform, see docs/WEB_STATUS.md) implements
// "relaunch the game process and auto-rejoin the WOL server it was on before a crash",
// using the Windows registry to remember the flag across the relaunch and the full WWOnline
// session stack to log back in. Both are unavailable here, and there is no process-relaunch
// mechanism for a browser tab anyway. A handful of core, non-multiplayer files (init.cpp,
// gameinitmgr.cpp, mainloop.cpp, singletoninstancekeeper.cpp, consolefunction.cpp) still call
// AutoRestart.Set_Restart_Flag()/Get_Restart_Flag() routinely, so this stub keeps the flag in
// memory only - correctly never set to true here, since nothing can ever set it without WOL.

#include "AutoStart.h"

AutoRestartClass AutoRestart;

const char *AutoRestartClass::REG_VALUE_AUTO_RESTART_FLAG = "AutoRestartFlag";
const char *AutoRestartClass::REG_VALUE_AUTO_RESTART_TYPE = "AutoRestartType";

namespace {
bool RestartFlag = false;
}

AutoRestartClass::AutoRestartClass(void)
{
	RestartState = STATE_DONE;
	CancelRequest = false;
	GameMode = 0;
	NumChannelCreateTries = 0;
}

void AutoRestartClass::Restart_Game(void)
{
}

void AutoRestartClass::Think(void)
{
}

void AutoRestartClass::Cancel(void)
{
}

void AutoRestartClass::Set_Restart_Flag(bool enable)
{
	RestartFlag = enable;
}

bool AutoRestartClass::Get_Restart_Flag(void)
{
	return RestartFlag;
}

void AutoRestartClass::HandleNotification(WOLLogonAction &)
{
}

void AutoRestartClass::HandleNotification(WWOnline::ServerError &)
{
}

void AutoRestartClass::ReceiveSignal(WolGameModeClass &)
{
}
