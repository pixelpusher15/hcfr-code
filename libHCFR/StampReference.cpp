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
