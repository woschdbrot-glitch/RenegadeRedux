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

// GameSpy's heartbeat/query-reporting SDK (GameSpy_QnR.cpp, excluded for this platform, see
// docs/WEB_STATUS.md) is not built here - matchmaking is milestone M7, after the single-player
// campaign, and the GameSpy SDK itself does not compile for this platform. A few otherwise
// single-player files still call this object unconditionally as part of normal init/shutdown,
// so this stub reports reporting as permanently offline/disabled, which is correct here.

#include "GameSpy_QnR.h"

const char *CGameSpyQnR::gamename = "ccrenegade";
const char *CGameSpyQnR::bname = "Web";
const int CGameSpyQnR::prodid = 10064;
const int CGameSpyQnR::cdkey_id = 0;
const char *CGameSpyQnR::default_heartbeat_list = "";

CGameSpyQnR::CGameSpyQnR(void) :
	m_GSInit(false),
	m_GSEnabled(false),
	m_Offline(true),
	StartTime(0)
{
	secret_key[0] = '\0';
}

CGameSpyQnR::~CGameSpyQnR(void)
{
}

void CGameSpyQnR::Init(void)
{
}

void CGameSpyQnR::LaunchArcade(void)
{
}

void CGameSpyQnR::Shutdown(void)
{
}

bool CGameSpyQnR::Parse_HeartBeat_List(const char *, bool)
{
	return false;
}

void CGameSpyQnR::Think()
{
}

void CGameSpyQnR::DoGameStuff(void)
{
}

bool CGameSpyQnR::Append_InfoKey_Pair(char *, int, const char *, const char *)
{
	return false;
}

bool CGameSpyQnR::Append_InfoKey_Pair(char *, int, const char *, const StringClass &)
{
	return false;
}

bool CGameSpyQnR::Append_InfoKey_Pair(char *, int, const char *, const WideStringClass &)
{
	return false;
}

void CGameSpyQnR::basic_callback(char *, int)
{
}

void CGameSpyQnR::info_callback(char *, int)
{
}

void CGameSpyQnR::rules_callback(char *, int)
{
}

void CGameSpyQnR::players_callback(char *, int)
{
}

CGameSpyQnR GameSpyQnR;
