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

// DeltaEITP.h: the color difference metric dE ITP of Recommendation
// ITU-R BT.2124-0 (01/2019), "Objective metric for the assessment of the
// potential visibility of colour differences in television". Pure C++, no MFC,
// no dependency on the rest of libHCFR.
//
// Implemented from the text of the Recommendation only:
//   Annex 1 (normative), steps 1-5: display-referred linear BT.2100 R, G, B in
//     cd/m2 -> L, M, S -> PQ inverse EOTF (Y = F / 10000) -> I, Ct, Cp ->
//     I, T = 0.5 Ct, P = Cp -> dE ITP = 720 sqrt(dI^2 + dT^2 + dP^2).
//   Annex 2 (informative), conversion 1: CIE 1931 X, Y, Z to display-referred
//     linear BT.2100 R, G, B; conversion 3 for the PQ EOTF itself.
//   Annex 4 (informative), section 2: an out-of-gamut color gives negative
//     values, and "the negative numbers should not clamp throughout the
//     conversion to ITP". The PQ inverse EOTF here is therefore applied to the
//     magnitude and the sign is carried through: sign(F) * EOTF^-1(|F|).
//
// Units are ABSOLUTE: X, Y, Z and R, G, B are in cd/m2, exactly as a meter
// reports them. Unlike CIE Lab, dE ITP has no white normalization: the same
// pair of colors at a different luminance gives a different value, by design.
//
// This is NOT HCFR's legacy "dICtCp" dE form (ColorXYZ::GetDeltaE case 6, via
// ColorICtCp): that one weights the components differently
// (240 sqrt(4 dI^2 + 0.25 dCt^2 + dCp^2)), uses its own XYZ-to-LMS matrices,
// clamps negatives, and scales each side by the other side's white. It is left
// unchanged.

#ifndef DELTAEITP_H_INCLUDED
#define DELTAEITP_H_INCLUDED

// BT.2100 Table 4 PQ inverse EOTF, made sign-preserving per BT.2124 Annex 4:
// returns sign(nits) * ((c1 + c2 Y^m1) / (1 + c3 Y^m1))^m2 with Y = |nits| / 10000.
// No clamp at either end. Note EOTF^-1(0) = c1^m2 (about 7.3e-7), not 0.
double ItpPQInverseEOTF ( double nits );

// BT.2100 Table 4 PQ EOTF (BT.2124 Annex 2, conversion 3): normalized
// non-linear signal E' (0..1) -> cd/m2. A negative E' is mirrored, the same
// sign convention as ItpPQInverseEOTF.
double ItpPQEOTF ( double signal );

// BT.2124 Annex 2, conversion 1: X, Y, Z in cd/m2 -> display-referred linear
// BT.2100 R, G, B in cd/m2. Out-of-gamut colors give negative components;
// they are returned as they are.
void ItpXYZToBT2100RGB ( double X, double Y, double Z, double & R, double & G, double & B );

// BT.2124 Annex 1, steps 1-4: display-referred linear BT.2100 R, G, B in cd/m2
// -> I, T, P. Nothing is clamped.
void ItpBT2100RGBToITP ( double R, double G, double B, double & I, double & T, double & P );

// Annex 2 conversion 1 followed by Annex 1 steps 1-4.
void XYZNitsToITP ( double X, double Y, double Z, double & I, double & T, double & P );

// BT.2124 Annex 1, step 5, on two I, T, P triplets: 720 * Euclidean distance.
double DeltaEITPFromITP ( const double itp1[3], const double itp2[3] );

// dE ITP between two colors given as X, Y, Z in cd/m2 (each side at its own
// true luminance; nothing is normalized). Symmetric in its two arguments.
double DeltaEITP ( const double measuredXYZNits[3], const double referenceXYZNits[3] );

/////////////////////////////////////////////////////////////////////////////
// dE ITP as HCFR's dE formula 7 (config "dE_form"). Formulas 0-6 are untouched.
/////////////////////////////////////////////////////////////////////////////
const int DE_FORM_ITP = 7;

// Every HCFR dE site calls measured.GetDeltaE ( YWhite, reference, YWhiteRef,
// ... ). The Lab/Luv formulas (0-5) compare measured / YWhite with
// reference / YWhiteRef, so the target they judge the measurement against,
// expressed in the measurement's own units (cd/m2), is
//     reference * YWhite / YWhiteRef
// whichever of the equivalent spellings a site uses (the measures grid's
// markScale + refWhite, the 3D viewer's deScale + 1.0, the primaries'
// PrimaryDENorm). dE ITP takes exactly that pair:
//     measuredNits  = measured, unscaled (the meter's reading)
//     referenceNits = reference * YWhite / YWhiteRef
// so every site hands dE ITP the target the other formulas already use, and
// two spellings that agree for the Lab formulas agree for dE ITP too. The
// caller passes the whites as GetDeltaE received them, after its <= 0
// substitutions and BEFORE any gray-world weighting (which dE ITP ignores).
void DeltaEITPNitsFromDEArgs ( const double measured[3], const double reference[3],
							   double YWhite, double YWhiteRef,
							   double measuredNits[3], double referenceNits[3] );

// Document-to-document comparisons (a reading against another document's
// reading of the same patch): both sides are already meter readings in cd/m2,
// so under dE ITP both whites passed to GetDeltaE become 1.0. Any other
// formula: the white is returned unchanged.
double DEItpPairWhite ( int dE_form, double white );

// Whether the reference a site hands GetDeltaE is an established target in
// cd/m2 under the rule above. dE ITP is never shown against a reference that is
// not (the site shows no figure instead). The facts come from the caller
// (CMeasure::IsDEFigureShown gathers them from the configuration).
enum DEItpRefKind
{
	DEITP_REF_GRAY = 0,		// gray scale, near black, near white (any mode)
	DEITP_REF_PRIMARY,		// primaries / secondaries page, white column
	DEITP_REF_SAT,			// saturation sweeps
	DEITP_REF_CC,			// color checker and patch-list points
	DEITP_REF_PROFILE,		// display-profile cube (CMeasure::ComputeProfileDEEx)
	DEITP_REF_FREE_MATCH	// a free measure matched to a primary/secondary
};
//   not PQ HDR10:  every kind - the reference is anchored to the measured white,
//                  as for the other formulas.
//   PQ HDR10:      gray and profile - yes;
//                  saturation - automatic generator only;
//                  color checker - automatic generator, not a Mascior HDR set;
//                  primaries - automatic generator and a diffuse-white-anchored
//                  standard (or the white column);
//                  free measures matched to a primary - no.
// Why, under the rule of DeltaEITPNitsFromDEArgs (reference * YWhite /
// YWhiteRef): in PQ the saturation, color checker and profile references are
// raw 1.0 = 10000 cd/m2 rescaled by 10000/tm (tm = the tone-mapped diffuse
// white) with YWhiteRef = YWhite/tm, or by 10000/YWhite with YWhiteRef = 1, so
// both land on raw * 10000; the gray target is entered as target/YWhite; a
// diffuse-anchored primary is diffuse-white relative with YWhiteRef = W/tm, so
// it lands on relative * tm. The manual generator's branches (fixed 105.9564,
// 92.254965 and 94.37844 conventions), the Mascior sets (* 100 against the
// gray top), the non-anchored primaries (94.37844/tm) and a free measure's
// primary (diffuse relative times the peak gray white) do not reduce to the
// PQ target, so they are not shown.
// manualGenerator: the manual generator is in use AND the site spends a
// manual-generator (DVD) normalisation branch for it.
bool DEItpReferenceKnown ( int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored );

// The kind of reference a measures-grid page (CMainView m_displayMode) hands
// its dE: 0/3/4 gray scale, near black, near white; 1 primaries; 5..10
// saturations; 11 color checker; 13 display profile; anything else (2, free
// measures) a match to a primary/secondary. grayReference: the reference is a
// gray target (a free measure matched to white, or the levels pane's gray
// branch), which makes the kind DEITP_REF_GRAY on any page.
int DEItpKindForDisplayMode ( int displayMode, bool grayReference );

// True when a site shows its dE figure: always for formulas 0-6, and for dE ITP
// only when DEItpReferenceKnown says so.
bool DEFigureShownFor ( int dE_form, int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored );

#endif // DELTAEITP_H_INCLUDED
