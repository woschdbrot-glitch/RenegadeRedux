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

// The real bandwidthcheck.cpp (excluded for this platform, see docs/WEB_STATUS.md) pings a
// Westwood server (long gone) on a worker thread to auto-detect upload/download speed for
// WOL matchmaking. A few otherwise single-player files (useroptions.cpp, bandwidth.cpp,
// dialogtests.cpp's QA menu) still reference the class' always-false "detection" state
// unconditionally, so this stub provides that: no bandwidth is ever auto-detected here.

#include "bandwidthcheck.h"

BandwidthCheckerClass::BandwidthCheckerThreadClass BandwidthCheckerClass::Thread;
bool BandwidthCheckerClass::GotBandwidth = false;

RefPtr<WaitCondition> BandwidthCheckerClass::Detect(void)
{
	return RefPtr<WaitCondition>();
}

unsigned int BandwidthCheckerClass::Get_Upstream_Bandwidth(void)
{
	return 0;
}

void BandwidthCheckerClass::Check(void)
{
}
