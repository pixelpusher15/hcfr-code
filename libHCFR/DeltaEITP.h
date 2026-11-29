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
//                  primaries - automatic generator and a primary whose PQ
//                  target is established (primaryDiffuseAnchored, from
//                  DEItpPrimaryTargetKnown);
//                  free measures matched to a primary - no.
// Why, under the rule of DeltaEITPNitsFromDEArgs (reference * YWhite /
// YWhiteRef) and, in PQ, the whites of DEItpSpendWhites: in PQ the saturation,
// color checker and profile references are raw 1.0 = 10000 cd/m2 rescaled by
// 10000/tm (tm = the tone-mapped diffuse white), so they land on raw * 10000;
// the gray target is entered as target/YWhite; a primary is its luminance
// share (white = 1) of the diffuse-white code it is driven at, so it lands on
// share * tm (see DEItpPrimaryTargetKnown). The manual generator's branches
// (fixed 105.9564, 92.254965 and 94.37844 conventions), the Mascior sets
// (* 100 against the gray top) and a free measure's primary (diffuse relative
// times the peak gray white) do not reduce to the PQ target, so they are not
// shown.
// manualGenerator: the manual generator is in use AND the site spends a
// manual-generator (DVD) normalisation branch for it. primaryDiffuseAnchored:
// the primary's PQ target is its share times the tone-mapped diffuse white
// (DEItpPrimaryTargetKnown).
bool DEItpReferenceKnown ( int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored );

// Whether a primaries-page column's PQ target is its reference's luminance
// share times the tone-mapped diffuse white tm (so dE ITP's reference lands on
// it through DEItpSpendWhites): CMeasure::BuildPrimarySecondaryColors drives
// every primary and secondary of a plain standard as pure channels at the
// 50.22831% code (PrimaryPatchIRELevel), the code TmDiffuseWhiteNits evaluates,
// and GetRefPrimary/GetRefSecondary return the analog color relative to white
// = 1 (WireModeledPrimaryReference keeps the analog color in PQ), so the
// display's target for it is share * getL_EOTF(that code) * 100 = share * tm,
// tone mapping and the diffuse white shift included. That holds for every
// standard except: HDTVa (3), whose primaries are its 75%-style wire codes and
// whose prime white is measured at 75%; HDTVb (4), whose primaries are wire
// codes (its white, nCol 7, is driven at the diffuse code: established); CC6
// (11), unused and built by the special-mode path. colorStandard is a
// ColorStandard (libHCFR/Color.h); nCol 1..8, 7 = the white column.
bool DEItpPrimaryTargetKnown ( int colorStandard, int nCol );

// Where the target widget (Controls/TargetWnd) takes its dE from. Formulas
// 0-6, as it always has: the RGB levels pane's value when it is positive,
// else the plain xy formula (CColor::GetDeltaE(CColor), GetOldDeltaE) against
// the current target. dE ITP: the levels pane's figure when it has one
// (levelsHasFigure, CRGBLevelWnd::m_bDEFigure), else none - never the plain
// fallback, which is not a dE ITP.
enum DETargetSource { DE_TARGET_LEVELS = 0, DE_TARGET_PLAIN_FALLBACK = 1, DE_TARGET_NONE = 2 };
int DETargetWidgetSource ( int dE_form, bool levelsHasFigure, double levelsValue );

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

/////////////////////////////////////////////////////////////////////////////
// No measured white under dE ITP in PQ HDR10.
//
// The formulas 0-6 divide by a white, so a site with no measured white shows
// no dE (the patch-list rule of #284/#287, ListPointDEWhiteY). Under dE ITP in
// PQ HDR10 the target is the absolute PQ value and no white enters: for a
// reference whose cd/m2 is established (DEItpReferenceKnown) and that is not
// entered relative to a white (the gray scale is: its target is handed as
// target / gray white), the figure is shown with or without a white, and is
// the same number either way. Everywhere else (SDR and the other non-PQ
// modes, where dE ITP is anchored to the measured white; formulas 0-6) the
// sites keep their rules exactly.
/////////////////////////////////////////////////////////////////////////////

// True when the figure needs no measured white: dE ITP, PQ HDR10, an
// established reference, and a kind other than DEITP_REF_GRAY.
bool DEItpWhiteFree ( int dE_form, int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored );

// Whether a site shows its dE figure, whitePresent telling whether the site
// has the measured white it otherwise needs: DEFigureShownFor, and either a
// white or DEItpWhiteFree.
bool DEFigureShownWithWhite ( int dE_form, int kind, bool pqHdr10, bool manualGenerator, bool masciorCC, bool primaryDiffuseAnchored, bool whitePresent );

// The whites a site hands GetDeltaE. whiteFree (DEItpWhiteFree): the site's
// reference carries refScale over the raw 1.0 = 10000 cd/m2 convention
// (CMeasure::GetHDRRefScale for the saturation, color checker and profile
// references and the diffuse-white-relative primaries), and YWhite = 10000,
// YWhiteRef = refScale make DeltaEITPNitsFromDEArgs give
// reference * (10000 / refScale) = raw * 10000 (to rounding) from values no
// measured white enters, so the result is bit-identical whatever white the
// site had, or none. Not whiteFree, or refScale not positive: the whites are
// left exactly as the site computed them.
void DEItpSpendWhites ( bool whiteFree, double refScale, double & YWhite, double & YWhiteRef );
// The same, one white at a time, for a call written inline:
//   GetDeltaE ( DEItpSpendYWhite ( f, s, YWhite ), ref, DEItpSpendYWhiteRef ( f, s, YWhiteRef ), ... )
double DEItpSpendYWhite ( bool whiteFree, double refScale, double YWhite );
double DEItpSpendYWhiteRef ( bool whiteFree, double refScale, double YWhiteRef );

// Whether a grid row (GetItemText's component) is a dE: the dE (3), and with
// a data reference document the dE against it (5). The rows a missing white
// blanks that are not a dE (luminance against the white, ...) stay blank.
bool DEItpRowIsDE ( int component, bool hasDataRef );

#endif // DELTAEITP_H_INCLUDED
