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
** Web port (M1, see docs/WEB_STATUS.md): the same 4 "Scripts" entry points DLLmain.cpp exports
** for the native shared library build (Create_Script, Destroy_Script, Set_Script_Commands,
** Set_Request_Destroy_Func), minus the Windows DllMain wrapper, so "scripts" can be linked
** statically into the web build instead (see CLAUDE.md: "Skripte: statisch einbinden").
** Combat/scriptman.cpp calls these directly when built with OPENW3D_SCRIPTS_STATIC defined.
*/

#include "scripts.h"
#include "ScriptRegistrar.h"
#include "assert.h"

ScriptClass* Create_Script(const char* name)
{
	return ScriptRegistrar::CreateScript(name);
}

void Destroy_Script(ScriptClass* script)
{
	assert(script != nullptr);
	delete script;
}

bool Set_Script_Commands(ScriptCommandsClass* commands)
{
	assert(commands != nullptr);

	Commands = commands->Commands;

	if ((Commands->Size != sizeof(ScriptCommands)) || (Commands->Version != SCRIPT_COMMANDS_VERSION)) {
		Commands->Debug_Message("******** Incorrect Script Commands Version\n");
		return false;
	}

	return true;
}

void Set_Request_Destroy_Func(void (*function)(ScriptClass*))
{
	assert(function != nullptr);
	ScriptImpClass::Set_Request_Destroy_Func(function);
}
