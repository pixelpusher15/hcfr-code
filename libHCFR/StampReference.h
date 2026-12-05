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

// StampReference.h: a reading takes its reference from its own wire stamp.
//
// A reading whose wire stamp (WireSetup.h) says realDrive - the generator put
// exactly the stored stimulus on the screen, and nothing else reached it during
// the read - carries the facts its reference is made from: which RGB was sent,
// and on which encoding. This module is the reader's rule for such a reading,
// written for every page that judges a single reading on its own (the free
// measures page first). It knows nothing about any page:
//
//   1. The decision (DecideStamp / ResolveReadingStamp). A reading is stamped
//      only when its stamp says realDrive. A stimulus alone proves nothing: the
//      measuring code stores one for every read, including the placeholders it
//      records when nothing was displayed (a 50.196% gray for a single measure,
//      0.5% for a continuous one), and those carry realDrive false.
//        STAMP_NONE   no stamp, no stimulus, realDrive false, or a colored
//                     stamp whose codes cannot be decoded. The caller keeps
//                     whatever it did for a reading with no stamp.
//        STAMP_GRAY   realDrive and R = G = B (on the stimulus). The level is
//                     ReadingGrayProp's (Color.h); drive[] holds it too when
//                     it can be decoded.
//        STAMP_COLOR  realDrive, unequal channels, and every channel's drive
//                     decoded.
//      ResolveReadingStamp also applies the transfer-function gate below.
//
//   2. The drive (StampDriveProportions). Each channel's level as a 0..1
//      proportion of the signal range, decoded on the stamp's OWN encoding,
//      never on the current settings: a code goes through WireCodeToProp
//      (Color.h) with the stamp's wireBits and encodingRange, exactly as
//      ReadingWireGrayProp places a gray. A stamp with no codes at all (madVR
//      and Chromecast take a 0..1 fraction and quantize themselves) gives
//      stimulus / 100. Codes present but not decodable (bits or range unknown,
//      or a channel's code missing) give no drive.
//
//   3. The reference (StampedDriveReference), SDR only. Each channel's drive
//      goes through the configured SDR transfer function, then the RGB is
//      placed in the color space with SetRGBValue - the last two steps of
//      CMeasure::GetRefProfileSat (Measure.cpp), the display-profile path,
//      which builds a reference from a drive percent the same way:
//        drive <= 0 -> 0, drive >= 1 -> 1 (the profile path's clamp; a
//        super-white code is judged as white);
//        modes 0-3 (power law)      drive ^ gamma;
//        modes 4, 6, 99 (BT.1886, L*, sRGB)
//                                   getL_EOTF ( drive, white, black, gammaRel,
//                                   split, mode ), the existing curves;
//        then CColor::SetRGBValue ( rgb, colorSpace ).
//      The result is relative XYZ with the color space's white at Y = 1, the
//      same convention as CColorReference::GetRed() and the primaries
//      references: 100% red is the standard's red primary at its luminance
//      share of white.
//      The profile path's earlier steps (2.22 linearize, inner/transport round
//      trip, re-encode and snap to the CURRENT grid) are not applied: they
//      model a patch generated from a percent, and a stamped reading already
//      says which codes went out. Its power-law branch applies neither the
//      gray scale's offset nor black compensation (mode 1), and neither does
//      this one.
//
// The transfer-function gate (StampReferenceModeIsSdr): the stamped reference
// is defined for the SDR modes 0, 1, 2, 3, 4, 6 and 99 (sRGB). PQ (5), HLG (7)
// and the Dolby Vision curves (8, 9) are not SDR: there ResolveReadingStamp
// answers STAMP_NONE for every reading - gray included - and the caller keeps
// its unstamped behavior.
//
// MFC-free; pure functions of their arguments.

#ifndef STAMPREFERENCE_H_INCLUDED
#define STAMPREFERENCE_H_INCLUDED

#include "Color.h"
#include "WireSetup.h"

enum StampKind
{
	STAMP_NONE  = 0,
	STAMP_GRAY  = 1,
	STAMP_COLOR = 2
};

struct StampDecision
{
	int    kind;		// StampKind
	bool   driveKnown;	// drive[] holds the decoded proportions
	double drive[3];	// R, G, B as 0..1 proportions of the signal range
						// (a super-white code decodes above 1); 0 when unknown

	StampDecision () : kind ( STAMP_NONE ), driveKnown ( false )
	{
		drive[0] = drive[1] = drive[2] = 0.0;
	}
};

// Every channel's drive from the stamp's own encoding (see 2 above). FALSE,
// drive untouched, when it cannot be decoded. Ignores realDrive.
bool StampDriveProportions ( const CColorWireSetup & setup, const double stimulus[3], double drive[3] );

// The decision from the stamp's facts. pSetup NULL: the reading has no stamp.
// pStimulus NULL: no stimulus. stimulus is RGB percent (0..100).
StampDecision DecideStamp ( const CColorWireSetup * pSetup, const double * pStimulus );

// True for the transfer-function modes the stamped reference is defined for:
// 0, 1, 2, 3, 4, 6 and 99. eotfMode is m_GammaOffsetType, 99 under the sRGB
// standard.
bool StampReferenceModeIsSdr ( int eotfMode );

// The reader's rule for one reading: DecideStamp on its stamp and stimulus,
// then STAMP_NONE when eotfMode is not SDR.
StampDecision ResolveReadingStamp ( const CColor & aReading, int eotfMode );

// What the reference is built with. Every field is the caller's: nothing here
// reads a setting.
struct StampReferenceParams
{
	CColorReference colorSpace;	// the RGB basis: the color standard, or its
								// transport (ContainerTransportReference) for
								// UHDTV3 / UHDTV4. HDTVa / HDTVb / CC6 are
								// placed in Rec.709 by SetRGBValue itself.
	int    eotfMode;			// m_GammaOffsetType; 99 under the sRGB standard
	double gamma;				// the power law of modes 0-3
	CColor white;				// the gray scale's white and black, for
	CColor black;				// getL_EOTF (BT.1886 uses them)
	double gammaRel;			// BT.1886 relative gamma (m_GammaRel)
	double split;				// BT.1886 split (m_Split)

	explicit StampReferenceParams ( const CColorReference & aColorSpace )
		: colorSpace ( aColorSpace ), eotfMode ( 0 ), gamma ( 2.22 ),
		  white ( noDataColor ), black ( noDataColor ), gammaRel ( 0.0 ), split ( 0.0 ) {}
};

// The reference for a drive (see 3 above). FALSE, *pRef untouched, when
// p.eotfMode is not SDR or drive holds a non-finite value.
bool StampedDriveReference ( const double drive[3], const StampReferenceParams & p, CColor * pRef );

#endif // STAMPREFERENCE_H_INCLUDED
