/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2012 Association Homecinema Francophone.  All rights reserved.
/////////////////////////////////////////////////////////////////////////////
//
//  This file is subject to the terms of the GNU General Public License as
//  published by the Free Software Foundation.  A copy of this license is
//  included with this software distribution in the file COPYING.htm. If you
//  do not have a copy, you may obtain a copy by writing to the Free
//  Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
//
//  This software is distributed in the hope that it will be useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details
/////////////////////////////////////////////////////////////////////////////
//  Author(s):
//  PhoenixF15E
/////////////////////////////////////////////////////////////////////////////

// DEAverageRule.h: which graded patches enter a dE average and maximum.
//
// A patch whose target is black has no color to grade a reading against, so
// it never enters an average or a maximum - the grid page captions (and the
// report figures read from them) and the 3D viewer's header alike. Its own dE
// is still shown where it is shown today.
//
// What makes a target black:
//  - a gray series that starts at black (the gray scale, near black): its 0%
//    slot, whatever luminance the target curve gives it there (black
//    compensation, BT.1886, HLG and a tone-mapped PQ target all lift it). That
//    is the exclusion the gray-scale page has always made by column, so its
//    numbers do not move;
//  - any other target: a luminance that is not above zero (a 0,0,0 patch in a
//    color checker set or a patch list, in SDR).
//
// Pure C++, no MFC, header only. ColorMathTest T68 checks every branch.

#if !defined(DEAVERAGERULE_H_INCLUDED_)
#define DEAVERAGERULE_H_INCLUDED_

#include <cmath>

namespace DEAverageRule
{
	// A target luminance with no light in it: zero, negative, or not a number.
	inline bool IsBlackTarget ( double targetY )
	{
		return ! ( targetY > 0.0 );
	}

	// The 0% slot of a gray series. slot is 0-based (grid column - 1);
	// startsAtBlack is true for the gray scale and near black, false for near
	// white, whose first slot is a light gray.
	inline bool IsGraySeriesBlackSlot ( bool startsAtBlack, int slot )
	{
		return startsAtBlack && slot == 0;
	}

	// The target half of the rule: a patch with a target that is not black.
	// The grid's running sums call this one; how they carry a dE that is not
	// a number is their own existing convention, unchanged.
	inline bool TargetCounts ( bool targetValid, bool blackTarget )
	{
		return targetValid && ! blackTarget;
	}

	// The whole rule: the target half and a finite dE.
	inline bool Counts ( bool targetValid, double dE, bool blackTarget )
	{
		return TargetCounts ( targetValid, blackTarget ) && std::isfinite ( dE );
	}

	// A page's average and maximum when it has graded patches (a reading with
	// a target and a dE) but none of them counts - say a patch list whose only
	// measured patches are black targets: absent, as before any measure, not
	// the figure an earlier pass left behind. A page with nothing graded at
	// all is not this case (the caller keeps its last figure there).
	inline bool FigureAbsent ( int graded, int counted )
	{
		return graded > 0 && counted == 0;
	}
}

#endif // !defined(DEAVERAGERULE_H_INCLUDED_)
