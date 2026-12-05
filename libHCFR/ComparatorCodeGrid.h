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

// ComparatorCodeGrid.h: the code grid the selected-color comparator prints
// its Measure and Reference triplets on (CMainView::RefreshSelection). Header
// only, no MFC, so ColorMathTest (T67) checks the same function the view
// calls.
//
// Both halves of the comparator describe one patch, so both are printed on
// the grid of the reading itself (issue #260, item 3): the bit depth and range
// of the list it was measured from (its provenance, set by StampCCProvenance
// on the color checker / patch-list page), and the generator's settings only
// for a reading without provenance. The Reference half used to take the
// generator's settings always, so an 8-bit list on a 10-bit output printed
// 235 beside 940.
//
// Rules, unchanged from the Measure half:
// - bits: the provenance's srcBits when it has one (> 0), else 10 when the
//   generator uses 10-bit levels, else 8;
// - video (16-235 / 64-940) or PC levels: the provenance's srcRange when it
//   declares one (>= 0: FULL gives PC levels, LEGAL and EXTENDED video
//   levels), else the generator's 16-235 setting.
// A reading WITHOUT provenance that HCFR drove itself (its wire stamp,
// WireSetup.h, says realDrive) is printed on the grid it was driven on, field
// for field: the stamp's wireBits when 8 or 10, its encodingRange when known
// (WIRE_RANGE_FULL gives PC levels, WIRE_RANGE_LIMITED video levels); a field
// the stamp does not carry falls back to the generator's setting, as above. So
// a gray measured at 10-bit still prints 10-bit codes after the generator is
// switched to 8-bit. The wire stamp is not consulted for a reading with
// provenance: the list's grid wins there, as before.

#if !defined(COMPARATORCODEGRID_H_INCLUDED)
#define COMPARATORCODEGRID_H_INCLUDED

namespace ComparatorCodeGrid
{
    struct Grid
    {
        int  bits;      // 8 or 10 (any other srcBits is passed through)
        bool video;     // true = 16-235 / 64-940, false = 0-255 / 0-1023
    };

    inline Grid ForReading ( bool hasProvenance, int srcBits, int srcRange, bool generator10bit, bool generator16_235 )
    {
        Grid g;
        g.bits = ( hasProvenance && srcBits > 0 ) ? srcBits : ( generator10bit ? 10 : 8 );
        g.video = ( hasProvenance && srcRange >= 0 ) ? ( srcRange != 0 ) : generator16_235;
        return g;
    }

    // The same, for a reading that may carry a wire stamp: wireRealDrive,
    // wireBits and wireRange are its CColorWireSetup's realDrive, wireBits and
    // encodingRange (-1 unknown, 0 full, 1 limited).
    inline Grid ForReading ( bool hasProvenance, int srcBits, int srcRange,
                             bool wireRealDrive, int wireBits, int wireRange,
                             bool generator10bit, bool generator16_235 )
    {
        if ( hasProvenance || ! wireRealDrive )
            return ForReading ( hasProvenance, srcBits, srcRange, generator10bit, generator16_235 );
        Grid g;
        g.bits = ( wireBits == 8 || wireBits == 10 ) ? wireBits : ( generator10bit ? 10 : 8 );
        g.video = ( wireRange == 0 || wireRange == 1 ) ? ( wireRange == 1 ) : generator16_235;
        return g;
    }
}

#endif // COMPARATORCODEGRID_H_INCLUDED
