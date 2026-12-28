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

// MurideoIdleBlack.h: should the generator page's OK re-send the Murideo idle black?
//
// Between measurements a SEVEN-G or SIX-G shows a black HCFR itself sent (the panel's
// "Patterns off", a settings Apply). Its code follows HCFR's stored pattern range
// (GDIGenerator/RGB_16_235: code 16 for 16 - 235, code 0 for 0 - 255), so when the page's
// Pattern range radios change and OK is pressed, that black belongs to the old range until
// something redraws it. The page re-sends it when ALL of these hold:
//   - the pattern range changed at this OK;
//   - the output is the SEVEN-G (mode 9) or the SIX-G (mode 10);
//   - the page's Murideo status readout last ANSWERED, during this page's life, for the
//     model and transport the page addresses now (the only evidence that the device is
//     reachable that costs no new query: OK never opens a connection that has not worked);
//   - Dolby Vision is not engaged by HCFR (the Dolby Vision black's range belongs to the
//     packet sent at the engage; the range takes effect at the next engage);
//   - no built-in pattern chosen with this page's "Show pattern" is known to be up (it is
//     not replaced by black).
//
// No MFC: the generator page and tests/ColorMathTest (T95) both call this.

#pragma once

namespace MurideoIdleBlack
{
	// Output modes, mirroring the DISPLAY_* values in Generators/FullScreenWindow.h
	// (checked there by static_assert in gdigeneproppage.cpp).
	enum
	{
		MODE_SEVENG = 9,
		MODE_SIXG   = 10
	};

	inline bool ShouldResend(bool rangeChanged, int displayMode, bool readoutAnswered,
		bool dolbyVisionEngaged, bool builtinPatternShownHere)
	{
		if (!rangeChanged) return false;
		if (displayMode != MODE_SEVENG && displayMode != MODE_SIXG) return false;
		if (!readoutAnswered) return false;
		if (dolbyVisionEngaged) return false;
		if (builtinPatternShownHere) return false;
		return true;
	}
}
