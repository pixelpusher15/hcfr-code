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

#endif // DELTAEITP_H_INCLUDED
