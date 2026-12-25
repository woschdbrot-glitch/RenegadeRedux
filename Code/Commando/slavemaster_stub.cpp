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

// "Slave" dedicated servers are a Windows-only process-spawning feature (slavemaster.cpp,
// excluded for this platform, see docs/WEB_STATUS.md) for hosting several game servers from
// one master; a browser client is never a slave or a master of one. Only the handful of
// methods a few core, otherwise single-player files still call unconditionally (as part of
// normal cleanup/status checks, not multiplayer-specific logic) are implemented here, all as
// "no slaves exist" - correct behavior for this platform, not a stand-in for missing behavior.

#include "slavemaster.h"

SlaveServerClass::SlaveServerClass(void)
{
	NickName[0] = '\0';
	Serial[0] = '\0';
	Password[0] = '\0';
	Port = 0;
	SettingsFileName[0] = '\0';
	IniPath[0] = '\0';
	Enable = false;
	IsRunning = false;
	ControlPort = 0;
	Bandwidth = 0;
	ProcessInfo = nullptr;
}

SlaveServerClass::~SlaveServerClass(void)
{
}

SlaveMasterClass::SlaveMasterClass(void) :
	NumSlaveServers(0),
	SlaveMode(false)
{
}

SlaveMasterClass::~SlaveMasterClass(void)
{
}

void SlaveMasterClass::Shutdown_Slaves(void)
{
}

bool SlaveMasterClass::Shutdown_Slave(char *)
{
	return false;
}

char *SlaveMasterClass::Get_Slave_Info(char *buffer, int buflen)
{
	if (buffer != nullptr && buflen > 0) {
		buffer[0] = '\0';
	}
	return buffer;
}

void SlaveMasterClass::Load(void)
{
}

void SlaveMasterClass::Save(void)
{
}

void SlaveMasterClass::Reset(void)
{
	NumSlaveServers = 0;
}

int SlaveMasterClass::Get_Num_Enabled_Slaves(void)
{
	return 0;
}

void SlaveMasterClass::Add_Slave(bool, const char *, const char *, unsigned short, const char *, int, const char *)
{
}

SlaveServerClass *SlaveMasterClass::Get_Slave(int)
{
	return nullptr;
}

void SlaveMasterClass::Startup_Slaves(void)
{
}

SlaveMasterClass SlaveMaster;
