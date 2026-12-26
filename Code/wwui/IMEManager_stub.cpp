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

// IME (East Asian text input) is a Win32-only feature (IMEManager.cpp, IMECandidate.cpp,
// IMECandidateCtrl.cpp) that this platform does not build; see docs/WEB_STATUS.md. Every
// caller already handles IMEManager::Create() returning nullptr (real Windows can fail to
// create one too, e.g. no IME available), so "no IME support here" is correct behavior,
// not a stand-in for missing behavior.

#include "IMEManager.h"

namespace IME {

IMEManager* IMEManager::Create(HWND)
{
	return nullptr;
}

// Create() always returns nullptr here, so none of these ever run in practice; they only
// need to exist because calling code holds an IMEManager* and compiles a call through it.
void IMEManager::Activate(void)
{
}

void IMEManager::Deactivate(void)
{
}

void IMEManager::Disable(void)
{
}

void IMEManager::Enable(void)
{
}

bool IMEManager::ProcessMessage(HWND, UINT, WPARAM, LPARAM, LRESULT &)
{
	return false;
}

void IMEManager::GetTargetClause(unsigned int &start, unsigned int &end)
{
	start = 0;
	end = 0;
}

unsigned int IMEManager::GetGuideline(unichar_t *outString, int length)
{
	if (outString != nullptr && length > 0) {
		outString[0] = 0;
	}
	return 0;
}

} // namespace IME
