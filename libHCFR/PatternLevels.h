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

// PatternLevels.h: one pattern-levels value per output.
//
// "Pattern levels" is the grid HCFR computes its patch codes and its targets
// on: 8-bit or 10-bit (CColorHCFRConfig::GetUse10bitLevels). It is not the
// generator's OUTPUT bit depth, which is a device setting. Each output owns
// exactly one stored value, and every place that shows or edits pattern levels
// reads and writes that value:
//
//   manual / no generator   References/Use10bit      (the General page box)
//   PGenerator   (mode 6)   GDIGenerator/TenBitPGen
//   madVR        (mode 2)   GDIGenerator/TenBitMadvr
//   SEVEN-G      (mode 9)   GDIGenerator/Muri10bitLevels
//   every other output      always 8-bit (GDI renders 8-bit, Chromecast
//                           streams 8-bit, the SIX-G takes 8-bit triplets)
//
// Before this rule the global References/Use10bit was ORed into every
// 10-bit-capable output, and the SEVEN-G used its output bit depth
// (GDIGenerator/MuriBitDepth == 1) as its pattern levels. Migrate() carries an
// old configuration over once (see its comment for the two deliberate
// exceptions).
//
// No MFC: the config, the pages and tests/ColorMathTest (T94) all call this.

#pragma once

namespace PatternLevels
{
	// Output modes, mirroring the DISPLAY_* values in Generators/FullScreenWindow.h
	// (checked there by static_assert in gdigeneproppage.cpp).
	enum
	{
		MODE_MADVR   = 2,
		MODE_PGEN    = 6,
		MODE_SEVENG  = 9,
		MODE_SIXG    = 10
	};

	// THE switch for the SEVEN-G. Whether the SEVEN-G accepts a patch whose depth
	// byte disagrees with its output bit depth has not been measured yet; this
	// waits on that bench check. While it returns false the SEVEN-G's pattern
	// levels follow its output bit depth (MuriBitDepth == 1 means 10-bit), the
	// stored Muri10bitLevels is kept equal to that, and its generator-page box is
	// shown disabled - the SEVEN-G behaves exactly as before. Flipped to true, the
	// box is enabled and the stored value alone decides the codes and the patch
	// command's depth byte (both already come from GetUse10bitLevels()).
	inline bool SevenGLevelsIndependentOfOutput() { return false; }

	// The stored values, as read from the configuration.
	struct Stored
	{
		bool manual10;		// References/Use10bit
		bool pgen10;		// GDIGenerator/TenBitPGen
		bool madvr10;		// GDIGenerator/TenBitMadvr
		bool sevenG10;		// GDIGenerator/Muri10bitLevels
		int  muriBitDepth;	// GDIGenerator/MuriBitDepth (0 = 8, 1 = 10, 2 = 12 bit; else unknown)
	};

	// True when the SEVEN-G's output bit depth is 10-bit.
	inline bool SevenGOutputIs10(int muriBitDepth) { return muriBitDepth == 1; }

	// The value Muri10bitLevels must hold: while the SEVEN-G is not independent
	// it is kept equal to the output depth; once independent it is the user's own.
	inline bool SevenGStoredValue(bool independent, bool stored, int muriBitDepth)
	{
		return independent ? stored : SevenGOutputIs10(muriBitDepth);
	}

	// Pattern levels for the selected output: true = the 10-bit grid.
	// manualGenerator: the generator type is "manual" (patterns from a disc), in
	// which case displayMode is ignored.
	inline bool Resolve(bool manualGenerator, int displayMode, const Stored& s, bool independent)
	{
		if (manualGenerator)
			return s.manual10;
		switch (displayMode)
		{
		case MODE_PGEN:   return s.pgen10;
		case MODE_MADVR:  return s.madvr10;
		case MODE_SEVENG: return SevenGStoredValue(independent, s.sevenG10, s.muriBitDepth);
		default:          return false;
		}
	}

	// True when the output can be set to 10-bit pattern levels at all.
	inline bool OutputHas10bitLevels(bool manualGenerator, int displayMode)
	{
		return manualGenerator || displayMode == MODE_PGEN || displayMode == MODE_MADVR
			|| displayMode == MODE_SEVENG;
	}

	// The configuration keys before the one-time migration.
	struct OldSettings
	{
		bool use10bit;		// References/Use10bit (ORed into modes 2, 6 and 9)
		bool tenBitPGen;	// GDIGenerator/TenBitPGen
		bool tenBitMadvr;	// GDIGenerator/TenBitMadvr
		int  muriBitDepth;	// GDIGenerator/MuriBitDepth
	};

	// The old rule, kept as the reference the migration is judged against
	// (ColorHCFRConfig.cpp before this change).
	inline bool ResolveOld(bool manualGenerator, int displayMode, const OldSettings& o)
	{
		if (manualGenerator)
			return o.use10bit;
		const bool capable = (displayMode == MODE_MADVR || displayMode == MODE_PGEN || displayMode == MODE_SEVENG);
		return (o.use10bit && capable)
			|| (displayMode == MODE_PGEN && o.tenBitPGen)
			|| (displayMode == MODE_MADVR && o.tenBitMadvr)
			|| (displayMode == MODE_SEVENG && SevenGOutputIs10(o.muriBitDepth));
	}

	// One-time migration (old keys in, new stored values out). References/Use10bit
	// is kept as it is: it stays the manual value, and 4.3.0.0 still reads it.
	//   madVR:      TenBitMadvr |= Use10bit. madVR's wire follows the grid, so this
	//               keeps its behavior exactly.
	//   PGenerator: TenBitPGen untouched. Its codes always followed TenBitPGen alone,
	//               so with Use10bit=1 and TenBitPGen=0 the grid was 10-bit while the
	//               codes sent were 8-bit; that grid now drops to 8-bit and matches
	//               the codes. Deliberate exception (Kyle, 2026-12-27).
	//   SEVEN-G:    Muri10bitLevels = (MuriBitDepth == 1), not from Use10bit. With
	//               Use10bit=1 and an 8- or 12-bit output the levels go from 10-bit
	//               to 8-bit and follow the output depth. Deliberate exception
	//               (Kyle, 2026-12-27).
	inline Stored Migrate(const OldSettings& o)
	{
		Stored s;
		s.manual10     = o.use10bit;
		s.pgen10       = o.tenBitPGen;
		s.madvr10      = o.tenBitMadvr || o.use10bit;
		s.sevenG10     = SevenGOutputIs10(o.muriBitDepth);
		s.muriBitDepth = o.muriBitDepth;
		return s;
	}
}
