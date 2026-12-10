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

// DeltaEITP.cpp: dE ITP per Recommendation ITU-R BT.2124-0. See DeltaEITP.h.
// Every constant below is quoted from the Recommendation's text; the clause
// it comes from is named beside it.

#include "DeltaEITP.h"
#include <math.h>

namespace
{
	// BT.2124 Annex 1 step 2 (= BT.2100 Table 4)
	const double kM1 = 2610.0 / 16384.0;          // 0.1593017578125
	const double kM2 = 2523.0 / 4096.0 * 128.0;   // 78.84375
	const double kC1 = 3424.0 / 4096.0;           // 0.8359375
	const double kC2 = 2413.0 / 4096.0 * 32.0;    // 18.8515625
	const double kC3 = 2392.0 / 4096.0 * 32.0;    // 18.6875
	const double kPeak = 10000.0;                 // Y = F / 10000
}

double ItpPQInverseEOTF ( double nits )
{
	// Annex 4 section 2: do not clamp negatives; carry the sign through.
	const double sign = ( nits < 0.0 ) ? -1.0 : 1.0;
	const double Ym1 = pow ( fabs ( nits ) / kPeak, kM1 );
	return sign * pow ( ( kC1 + kC2 * Ym1 ) / ( 1.0 + kC3 * Ym1 ), kM2 );
}

double ItpPQEOTF ( double signal )
{
	// Annex 2 conversion 3: EOTF(E') = 10000 (max[E'^(1/m2) - c1, 0] / (c2 - c3 E'^(1/m2)))^(1/m1)
	const double sign = ( signal < 0.0 ) ? -1.0 : 1.0;
	const double Ep = pow ( fabs ( signal ), 1.0 / kM2 );
	double num = Ep - kC1;
	if ( num < 0.0 )
		num = 0.0;
	return sign * kPeak * pow ( num / ( kC2 - kC3 * Ep ), 1.0 / kM1 );
}

void ItpXYZToBT2100RGB ( double X, double Y, double Z, double & R, double & G, double & B )
{
	// Annex 2, conversion 1
	R =  1.716651187971268 * X - 0.355670783776392 * Y - 0.253366281373660 * Z;
	G = -0.666684351832489 * X + 1.616481236634939 * Y + 0.015768545813911 * Z;
	B =  0.017639857445311 * X - 0.042770613257809 * Y + 0.942103121235474 * Z;
}

void ItpBT2100RGBToITP ( double R, double G, double B, double & I, double & T, double & P )
{
	// Annex 1 step 1: linear R, G, B -> linear L, M, S
	const double L = ( 1688.0 * R + 2146.0 * G +  262.0 * B ) / 4096.0;
	const double M = (  683.0 * R + 2951.0 * G +  462.0 * B ) / 4096.0;
	const double S = (   99.0 * R +  309.0 * G + 3688.0 * B ) / 4096.0;

	// Annex 1 step 2: PQ non-linearity (sign-preserving, Annex 4)
	const double Lp = ItpPQInverseEOTF ( L );
	const double Mp = ItpPQInverseEOTF ( M );
	const double Sp = ItpPQInverseEOTF ( S );

	// Annex 1 step 3: L', M', S' -> I, Ct, Cp
	const double Ct = (  6610.0 * Lp - 13613.0 * Mp + 7003.0 * Sp ) / 4096.0;
	const double Cp = ( 17933.0 * Lp - 17390.0 * Mp -  543.0 * Sp ) / 4096.0;

	// Annex 1 step 4: I = I, T = 0.5 Ct, P = Cp
	I = 0.5 * Lp + 0.5 * Mp;
	T = 0.5 * Ct;
	P = Cp;
}

void XYZNitsToITP ( double X, double Y, double Z, double & I, double & T, double & P )
{
	double R, G, B;
	ItpXYZToBT2100RGB ( X, Y, Z, R, G, B );
	ItpBT2100RGBToITP ( R, G, B, I, T, P );
}

double DeltaEITPFromITP ( const double itp1[3], const double itp2[3] )
{
	// Annex 1 step 5
	const double dI = itp1[0] - itp2[0];
	const double dT = itp1[1] - itp2[1];
	const double dP = itp1[2] - itp2[2];
	return 720.0 * sqrt ( dI * dI + dT * dT + dP * dP );
}

double DeltaEITP ( const double measuredXYZNits[3], const double referenceXYZNits[3] )
{
	double m[3], r[3];
	XYZNitsToITP ( measuredXYZNits[0], measuredXYZNits[1], measuredXYZNits[2], m[0], m[1], m[2] );
	XYZNitsToITP ( referenceXYZNits[0], referenceXYZNits[1], referenceXYZNits[2], r[0], r[1], r[2] );
	return DeltaEITPFromITP ( m, r );
}

void DeltaEITPNitsFromDEArgs ( const double measured[3], const double reference[3],
							   double YWhite, double YWhiteRef,
							   double measuredNits[3], double referenceNits[3] )
{
	const double scale = YWhite / YWhiteRef;
	for ( int k = 0; k < 3; ++k )
	{
		measuredNits[k]  = measured[k];
		referenceNits[k] = reference[k] * scale;
	}
}

bool DEItpPrimaryTargetKnown ( int colorStandard, int nCol )
{
	// ColorStandard values (libHCFR/Color.h; T64 ties them to the enum)
	const int kHDTVa = 3, kHDTVb = 4, kCC6 = 11;
	if ( colorStandard == kHDTVa || colorStandard == kCC6 )
		return false;
	if ( colorStandard == kHDTVb )
		return nCol == 7;
	return true;
}

int DETargetWidgetSource ( int dE_form, bool levelsHasFigure, double levelsValue )
{
	if ( dE_form == DE_FORM_ITP )
		return levelsHasFigure ? DE_TARGET_LEVELS : DE_TARGET_NONE;
	return ( levelsValue > 0.0 ) ? DE_TARGET_LEVELS : DE_TARGET_PLAIN_FALLBACK;
}

double DEItpPairWhite ( int dE_form, double white )
{
	return ( dE_form == DE_FORM_ITP ) ? 1.0 : white;
}

int DEItpKindForDisplayMode ( int displayMode, bool grayReference )
{
	if ( grayReference )
		return DEITP_REF_GRAY;
	switch ( displayMode )
	{
		case 0:
		case 3:
		case 4:
			return DEITP_REF_GRAY;
		case 1:
			return DEITP_REF_PRIMARY;
		case 5: case 6: case 7: case 8: case 9: case 10:
			return DEITP_REF_SAT;
		case 11:
			return DEITP_REF_CC;
		case 13:
			return DEITP_REF_PROFILE;
		default:
			return DEITP_REF_FREE_MATCH;
	}
}

bool DEItpReferenceKnown ( int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored )
{
	if ( !pqHdr10 )
		return true;
	switch ( kind )
	{
		case DEITP_REF_GRAY:
		case DEITP_REF_PROFILE:
			return true;
		case DEITP_REF_SAT:
			return !manualGenerator;
		case DEITP_REF_CC:
			return !manualGenerator && !masciorCC;
		case DEITP_REF_PRIMARY:
			return !manualGenerator && primaryDiffuseAnchored;
		default:	// DEITP_REF_FREE_MATCH, or an unknown kind
			return false;
	}
}

bool DEFigureShownFor ( int dE_form, int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored )
{
	if ( dE_form != DE_FORM_ITP )
		return true;
	return DEItpReferenceKnown ( kind, pqHdr10, manualGenerator, masciorCC, primaryDiffuseAnchored );
}

bool DEItpWhiteFree ( int dE_form, int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored )
{
	if ( dE_form != DE_FORM_ITP || !pqHdr10 || kind == DEITP_REF_GRAY )
		return false;
	return DEItpReferenceKnown ( kind, pqHdr10, manualGenerator, masciorCC, primaryDiffuseAnchored );
}

bool DEFigureShownWithWhite ( int dE_form, int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored, bool whitePresent )
{
	if ( !DEFigureShownFor ( dE_form, kind, pqHdr10, manualGenerator, masciorCC, primaryDiffuseAnchored ) )
		return false;
	return whitePresent || DEItpWhiteFree ( dE_form, kind, pqHdr10, manualGenerator, masciorCC, primaryDiffuseAnchored );
}

double DEItpSpendYWhite ( bool whiteFree, double refScale, double YWhite )
{
	return ( whiteFree && refScale > 0.0 ) ? 10000.0 : YWhite;
}

double DEItpSpendYWhiteRef ( bool whiteFree, double refScale, double YWhiteRef )
{
	return ( whiteFree && refScale > 0.0 ) ? refScale : YWhiteRef;
}

void DEItpSpendWhites ( bool whiteFree, double refScale, double & YWhite, double & YWhiteRef )
{
	const double yw = DEItpSpendYWhite ( whiteFree, refScale, YWhite );
	YWhiteRef = DEItpSpendYWhiteRef ( whiteFree, refScale, YWhiteRef );
	YWhite = yw;
}

bool DEItpRowIsDE ( int component, bool hasDataRef )
{
	return component == 3 || ( hasDataRef && component == 5 );
}
