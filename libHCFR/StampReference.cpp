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

StampDecision ResolveReadingStamp ( const CColor & aReading, int eotfMode )
{
	if ( ! StampReferenceModeIsSdr ( eotfMode ) || ! aReading.HasWireSetup () || ! aReading.HasStimulusValue () )
		return StampDecision ();
	const CColorWireSetup setup = aReading.GetWireSetup ();
	const ColorRGBDisplay s = aReading.GetStimulusValue ();
	const double stimulus[3] = { s[0], s[1], s[2] };
	return DecideStamp ( & setup, stimulus );
}

bool StampedDriveReference ( const double drive[3], const StampReferenceParams & p, CColor * pRef )
{
	if ( ! StampReferenceModeIsSdr ( p.eotfMode ) )
		return false;
	double rgb[3];
	for ( int ch = 0; ch < 3; ch++ )
	{
		const double v = drive[ch];
		if ( ! _finite ( v ) )
			return false;
		if ( v <= 0.0 )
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
