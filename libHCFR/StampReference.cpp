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

// StampReference.cpp: a reading takes its reference from its own wire stamp.
// See StampReference.h.

#include "StampReference.h"
#include <math.h>
#include <float.h>

bool StampDriveProportions ( const CColorWireSetup & setup, const double stimulus[3], double drive[3] )
{
	const bool anyCode = ( setup.wireCode[0] >= 0 || setup.wireCode[1] >= 0 || setup.wireCode[2] >= 0 );
	double d[3];
	for ( int ch = 0; ch < 3; ch++ )
	{
		if ( ! anyCode )
			d[ch] = stimulus[ch] / 100.0;		// a fraction handed to madVR / Chromecast
		else if ( setup.wireCode[ch] < 0
				  || ! WireCodeToProp ( setup.wireCode[ch], setup.wireBits, setup.encodingRange, & d[ch] ) )
			return false;						// codes that do not say what was sent
		if ( ! _finite ( d[ch] ) )
			return false;
	}
	drive[0] = d[0];
	drive[1] = d[1];
	drive[2] = d[2];
	return true;
}

StampDecision DecideStamp ( const CColorWireSetup * pSetup, const double * pStimulus )
{
	StampDecision out;
	if ( pSetup == NULL || pStimulus == NULL || ! pSetup->realDrive )
		return out;								// not a patch HCFR displayed
	out.driveKnown = StampDriveProportions ( *pSetup, pStimulus, out.drive );
	if ( pStimulus[0] == pStimulus[1] && pStimulus[1] == pStimulus[2] )
		out.kind = STAMP_GRAY;
	else if ( out.driveKnown )
		out.kind = STAMP_COLOR;
	return out;
}

bool StampReferenceModeIsSdr ( int eotfMode )
{
	switch ( eotfMode )
	{
		case 0: case 1: case 2: case 3:		// power law and its offset variants
		case 4:								// BT.1886
		case 6:								// L*
		case 99:							// sRGB
			return true;
		default:							// 5 PQ, 7 HLG, 8/9 Dolby Vision, unknown
			return false;
	}
}

bool StampColorModeIsKnown ( int eotfMode )
{
	return StampReferenceModeIsSdr ( eotfMode ) || eotfMode == 5;
}

StampDecision ResolveReadingStamp ( const CColor & aReading, int eotfMode )
{
	if ( ! aReading.HasWireSetup () || ! aReading.HasStimulusValue () )
		return StampDecision ();
	const CColorWireSetup setup = aReading.GetWireSetup ();
	const ColorRGBDisplay s = aReading.GetStimulusValue ();
	const double stimulus[3] = { s[0], s[1], s[2] };
	const StampDecision d = DecideStamp ( & setup, stimulus );
	if ( StampReferenceModeIsSdr ( eotfMode ) )
		return d;
	// PQ, HLG, Dolby Vision: a gray is a gray by its stamp when the stamp
	// places its level (the level the caller's gray branch decodes with the
	// mode's own curve). Under PQ a color is stamped when its stamp carries
	// the codes that went out (DecideStamp decoded every one of them); a
	// no-codes color (madVR, Chromecast) is not, nor any color under HLG or
	// Dolby Vision, nor a gray with no stamped level.
	double level;
	if ( d.kind == STAMP_GRAY && ReadingWireGrayProp ( aReading, & level ) )
		return d;
	if ( d.kind == STAMP_COLOR && eotfMode == 5
		 && ( setup.wireCode[0] >= 0 || setup.wireCode[1] >= 0 || setup.wireCode[2] >= 0 ) )
		return d;
	return StampDecision ();
}

bool StampedDriveReference ( const double drive[3], const StampReferenceParams & p, CColor * pRef )
{
	if ( ! StampColorModeIsKnown ( p.eotfMode ) )
		return false;
	double rgb[3];
	for ( int ch = 0; ch < 3; ch++ )
	{
		const double v = drive[ch];
		if ( ! _finite ( v ) )
			return false;
		if ( p.eotfMode == 5 )
		{
			// PQ: the HDR pages' forward decode, called at 0 as well (the
			// tone-mapped black), the drive clamped to 1 (getL_EOTF returns
			// 10000 cd/m2 unclipped above 1); /100 to 1.0 = 10000 cd/m2.
			const double q = ( v < 0.0 ) ? 0.0 : ( ( v > 1.0 ) ? 1.0 : v );
			rgb[ch] = getL_EOTF ( q, p.white, p.black, p.gammaRel, p.split, 5, p.diffuseL, p.masterMinL, p.masterMaxL,
								  p.targetMinL, p.targetMaxL, p.useToneMap, FALSE, p.targetSysGamma,
								  p.bt2390BS, p.bt2390WS, p.bt2390WS1 ) / 100.0;
		}
		else if ( v <= 0.0 )
			rgb[ch] = 0.0;
		else if ( v >= 1.0 )
			rgb[ch] = 1.0;
		else if ( p.eotfMode < 4 )
			rgb[ch] = pow ( v, p.gamma );
		else
			rgb[ch] = getL_EOTF ( v, p.white, p.black, p.gammaRel, p.split, p.eotfMode );
	}
	CColor ref;
	ref.SetRGBValue ( ColorRGB ( rgb[0], rgb[1], rgb[2] ), p.colorSpace );
	*pRef = ref;
	return true;
}

int StampDriveFamily ( const double drive[3] )
{
	const double r = drive[0], g = drive[1], b = drive[2];
	if ( r > 0.0 && g <= 0.0 && b <= 0.0 )
		return FREE_FAMILY_RED;
	if ( g > 0.0 && r <= 0.0 && b <= 0.0 )
		return FREE_FAMILY_GREEN;
	if ( b > 0.0 && r <= 0.0 && g <= 0.0 )
		return FREE_FAMILY_BLUE;
	if ( r > 0.0 && r == g && b <= 0.0 )
		return FREE_FAMILY_YELLOW;
	if ( g > 0.0 && g == b && r <= 0.0 )
		return FREE_FAMILY_CYAN;
	if ( r > 0.0 && r == b && g <= 0.0 )
		return FREE_FAMILY_MAGENTA;
	return FREE_FAMILY_NONE;
}

FreeMeasureMatch MatchFreeMeasure ( int stampKind, const double drive[3], double dxyWhite, const double dxyTargets[6] )
{
	FreeMeasureMatch m;
	if ( stampKind == STAMP_GRAY )
	{
		m.kind = FREE_REF_GRAY;
		return m;
	}
	if ( stampKind == STAMP_COLOR )
	{
		m.kind = FREE_REF_COLOR;
		m.family = StampDriveFamily ( drive );
		return m;
	}
	if ( dxyWhite < kFreeMeasureChromaMatch )
	{
		m.kind = FREE_REF_GRAY;
		return m;
	}
	for ( int i = 0; i < 6; i++ )
	{
		if ( dxyTargets[i] < kFreeMeasureChromaMatch )
		{
			m.kind = FREE_REF_COLOR;
			m.family = i;
			return m;
		}
	}
	return m;   // no reference
}

int FreeMeasureStampStateOf ( const CColor & aReading )
{
	if ( ! aReading.HasWireSetup () )
		return FREE_STAMP_ABSENT;
	return aReading.GetWireSetup ().realDrive ? FREE_STAMP_DISPLAYED : FREE_STAMP_NOT_DISPLAYED;
}

FreeMeasureMatch MatchFreeMeasureReading ( int stampState, int stampKind, const double drive[3], double dxyWhite, const double dxyTargets[6] )
{
	if ( stampState == FREE_STAMP_NOT_DISPLAYED )
	{
		// Nothing says what was on the screen: near the white it is read for
		// white balance (no level), anywhere else it has no reference.
		FreeMeasureMatch m;
		if ( dxyWhite < kFreeMeasureChromaMatch )
			m.kind = FREE_REF_WHITE_BALANCE;
		return m;
	}
	return MatchFreeMeasure ( stampKind, drive, dxyWhite, dxyTargets );
}

CColor WhiteBalanceReference ( const CColor & white, double readingY, double yWhite )
{
	const ColorxyY w ( white.GetXYZValue () );
	CColor ref;
	ref.SetxyYValue ( ColorxyY ( w[0], w[1], ( yWhite > 0.0 ) ? readingY / yWhite : readingY ) );
	return ref;
}

// The four video code grids as ( b10bit, is16_235 ) and their steps.
static const struct { bool b10; bool lim; double steps; } kStampGrids[4] =
{
	{ false, true,  219.0 },
	{ false, false, 255.0 },
	{ true,  true,  876.0 },
	{ true,  false, 1023.0 }
};

// True when p (a 0..1 proportion) is within kStampGridMatch of a point of the
// grid with this many steps.
static bool StampGridHolds ( double p, double steps )
{
	return fabs ( p - floor ( p * steps + 0.5 ) / steps ) <= kStampGridMatch;
}

StampReferenceGridResult StampReferenceGrid ( const CColorWireSetup * pSetup, const double * pStimulus,
											  bool currentB10bit, bool currentIs16_235, bool stimulusUnquantized )
{
	StampReferenceGridResult current;
	current.b10bit = currentB10bit;
	current.is16_235 = currentIs16_235;
	current.fromStamp = false;

	if ( pSetup == NULL || pStimulus == NULL || ! pSetup->realDrive )
		return current;							// not a patch HCFR displayed
	if ( ! ( pSetup->wireBits == 8 || pSetup->wireBits == 10 ) )
		return current;
	if ( ! ( pSetup->encodingRange == WIRE_RANGE_FULL || pSetup->encodingRange == WIRE_RANGE_LIMITED ) )
		return current;
	if ( pSetup->wireCode[0] < 0 || pSetup->wireCode[1] < 0 || pSetup->wireCode[2] < 0 )
		return current;							// the stamp does not say what was sent
	double drive[3];
	if ( ! StampDriveProportions ( *pSetup, pStimulus, drive ) )
		return current;
	double p[3];
	for ( int ch = 0; ch < 3; ch++ )
	{
		p[ch] = pStimulus[ch] / 100.0;
		if ( ! _finite ( p[ch] ) )
			return current;
	}

	StampReferenceGridResult stamp;
	stamp.b10bit = ( pSetup->wireBits == 10 );
	stamp.is16_235 = ( pSetup->encodingRange == WIRE_RANGE_LIMITED );
	stamp.fromStamp = true;

	// The wire carried exactly the stimulus.
	if ( fabs ( drive[0] - p[0] ) <= kStampGridMatch && fabs ( drive[1] - p[1] ) <= kStampGridMatch
		 && fabs ( drive[2] - p[2] ) <= kStampGridMatch )
		return stamp;
	if ( stimulusUnquantized )
		return stamp;
	// The stimulus sits on another grid: the patch was quantized there and
	// re-rounded by the generator.
	for ( int k = 0; k < 4; k++ )
	{
		if ( kStampGrids[k].b10 == stamp.b10bit && kStampGrids[k].lim == stamp.is16_235 )
			continue;
		if ( StampGridHolds ( p[0], kStampGrids[k].steps ) && StampGridHolds ( p[1], kStampGrids[k].steps )
			 && StampGridHolds ( p[2], kStampGrids[k].steps ) )
			return current;
	}
	return stamp;								// never quantized before the generator
}

StampReferenceGridResult ReadingReferenceGrid ( const CColor * pReading, bool currentB10bit, bool currentIs16_235,
												bool stimulusUnquantized )
{
	if ( pReading == NULL || ! pReading->isValid () || ! pReading->HasWireSetup () || ! pReading->HasStimulusValue () )
		return StampReferenceGrid ( NULL, NULL, currentB10bit, currentIs16_235, stimulusUnquantized );
	const CColorWireSetup setup = pReading->GetWireSetup ();
	const ColorRGBDisplay s = pReading->GetStimulusValue ();
	const double stimulus[3] = { s[0], s[1], s[2] };
	return StampReferenceGrid ( & setup, stimulus, currentB10bit, currentIs16_235, stimulusUnquantized );
}

StampSignal StampSignalOf ( const CColorWireSetup * pSetup )
{
	StampSignal s;
	s.known = false;
	s.bits = 0;
	s.limited = false;
	if ( pSetup == NULL || ! pSetup->realDrive )
		return s;
	if ( ! ( pSetup->wireBits == 8 || pSetup->wireBits == 10 ) )
		return s;
	if ( ! ( pSetup->encodingRange == WIRE_RANGE_FULL || pSetup->encodingRange == WIRE_RANGE_LIMITED ) )
		return s;
	if ( pSetup->wireCode[0] < 0 || pSetup->wireCode[1] < 0 || pSetup->wireCode[2] < 0 )
		return s;
	s.known = true;
	s.bits = pSetup->wireBits;
	s.limited = ( pSetup->encodingRange == WIRE_RANGE_LIMITED );
	return s;
}

// The flag from a known signal and the grid the reading is judged on: only a
// grid taken from the stamp can differ from the current setting.
static StampSignalCompare SignalCompareOnGrid ( const StampSignal & signal, const StampReferenceGridResult & grid,
												bool currentB10bit, bool currentIs16_235 )
{
	if ( ! signal.known )
		return STAMP_SIGNAL_UNKNOWN;
	if ( grid.fromStamp && ( grid.b10bit != currentB10bit || grid.is16_235 != currentIs16_235 ) )
		return STAMP_SIGNAL_DIFFERS;
	return STAMP_SIGNAL_SAME;
}

StampSignalCompare CompareStampSignal ( const CColorWireSetup * pSetup, const double * pStimulus,
										bool currentB10bit, bool currentIs16_235, bool stimulusUnquantized )
{
	if ( pSetup == NULL || pStimulus == NULL )
		return STAMP_SIGNAL_UNKNOWN;
	return SignalCompareOnGrid ( StampSignalOf ( pSetup ),
								 StampReferenceGrid ( pSetup, pStimulus, currentB10bit, currentIs16_235, stimulusUnquantized ),
								 currentB10bit, currentIs16_235 );
}

StampSignalCompare ReadingSignalOnGrid ( const CColor * pReading, const StampReferenceGridResult & grid,
										 bool currentB10bit, bool currentIs16_235 )
{
	if ( pReading == NULL || ! pReading->isValid () || ! pReading->HasWireSetup () || ! pReading->HasStimulusValue () )
		return STAMP_SIGNAL_UNKNOWN;
	const CColorWireSetup setup = pReading->GetWireSetup ();
	return SignalCompareOnGrid ( StampSignalOf ( & setup ), grid, currentB10bit, currentIs16_235 );
}

StampSignalCompare ReadingSignalCompare ( const CColor * pReading, bool currentB10bit, bool currentIs16_235,
										  bool stimulusUnquantized )
{
	return ReadingSignalOnGrid ( pReading, ReadingReferenceGrid ( pReading, currentB10bit, currentIs16_235, stimulusUnquantized ),
								 currentB10bit, currentIs16_235 );
}
