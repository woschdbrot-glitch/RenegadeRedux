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

// GameSpy's own HTTP SDK (ghttp.h, used by the real gamespyadmin.cpp, excluded for this
// platform, see docs/WEB_STATUS.md) does not compile here. Dozens of otherwise single-player
// files (player.cpp, team.cpp, gameinitmgr.cpp, ...) still call cGameSpyAdmin::Is_Gamespy_Game()
// unconditionally as a routine "are we a GameSpy-launched match" check, which is correctly
// always false here - matchmaking is milestone M7, after the campaign.

#include "gamespyadmin.h"
#include "wwstring.h"

bool cGameSpyAdmin::DetectingBandwidth = false;
bool cGameSpyAdmin::IsUnderGamespyMenuing = false;
bool cGameSpyAdmin::IsLaunchFromGamespyRequested = false;
bool cGameSpyAdmin::IsLaunchedFromGamespy = false;
bool cGameSpyAdmin::IsServerGamespyListed = false;
unsigned cGameSpyAdmin::GameHostIp = 0;
uint16_t cGameSpyAdmin::GameHostPort = 0;
WideStringClass cGameSpyAdmin::PasswordAttempt;

void cGameSpyAdmin::Think(void)
{
}

void cGameSpyAdmin::Reset(void)
{
}

void cGameSpyAdmin::Set_Game_Host_Ip(unsigned ip)
{
	GameHostIp = ip;
}

void cGameSpyAdmin::Set_Game_Host_Port(uint16_t port)
{
	GameHostPort = port;
}

bool cGameSpyAdmin::Is_Gamespy_Game(void)
{
	return false;
}

bool cGameSpyAdmin::Is_Nickname_Collision(WideStringClass &)
{
	return false;
}

void cGameSpyAdmin::HandleNotification(DlgWOLWaitEvent &)
{
}

void cGameSpyAdmin::Join_Server(void)
{
}

void cGameSpyAdmin::Connect_To_Game_Server(void)
{
}
