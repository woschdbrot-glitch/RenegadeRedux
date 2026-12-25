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

// IME (East Asian text input) is Win32-only here (see IMEManager_stub.cpp), so the real
// IMECandidateCtrl.cpp (which calls into IME::IMECandidate, itself a Win32 <imm.h> type) does
// not build for this platform. EditCtrlClass still holds a direct (non-pointer) member of this
// class, so it needs a real constructor/destructor and overrides for every pure-virtual
// DialogControlClass method; every one is a safe no-op because mCandidate is always nullptr
// here (nothing ever calls Init() with a real candidate list).

#include "IMECandidateCtrl.h"

IMECandidateCtrl::IMECandidateCtrl() :
		mFullRect(0,0,0,0),
		mCellSize(0,0),
		mCurrSel(-1),
		mScrollPos(0),
		mCellsPerPage(0),
		mCandidate(nullptr)
	{
	}

IMECandidateCtrl::~IMECandidateCtrl()
	{
	}

void IMECandidateCtrl::Init(IME::IMECandidate *)
	{
	}

void IMECandidateCtrl::Changed(IME::IMECandidate *)
	{
	}

void IMECandidateCtrl::Reset(void)
	{
	}

void IMECandidateCtrl::CreateControlRenderer(void)
	{
	}

void IMECandidateCtrl::CreateTextRenderer(void)
	{
	}

void IMECandidateCtrl::SetCurrSel(int)
	{
	}

int IMECandidateCtrl::EntryFromPos(const Vector2 &)
	{
	return -1;
	}

void IMECandidateCtrl::UpdateScrollPos(void)
	{
	}

void IMECandidateCtrl::CalculateCandidatePageExtent(Vector2 &outExtent, Vector2 &outCellSize)
	{
	outExtent.X = 0.0f;
	outExtent.Y = 0.0f;
	outCellSize.X = 0.0f;
	outCellSize.Y = 0.0f;
	}

void IMECandidateCtrl::Render(void)
	{
	}

void IMECandidateCtrl::Update_Client_Rect(void)
	{
	}

void IMECandidateCtrl::On_Set_Cursor(const Vector2 &)
	{
	}

void IMECandidateCtrl::On_LButton_Down(const Vector2 &)
	{
	}

void IMECandidateCtrl::On_LButton_Up(const Vector2 &)
	{
	}

void IMECandidateCtrl::On_Add_To_Dialog(void)
	{
	}

void IMECandidateCtrl::On_Remove_From_Dialog(void)
	{
	}

void IMECandidateCtrl::On_VScroll(ScrollBarCtrlClass *, int, int)
	{
	}
