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

// CCStampProvenance.h: which list row's identity a color checker / patch-list
// reading receives when it is committed to slot `index` of a document
// (CMeasure::StampCCProvenance). Header only, no MFC, so ColorMathTest (T69)
// checks the same function the stamp calls.
//
// The target cache (CColorHCFRConfig::GetCColorsProvenance) holds the list of
// the document in front, not necessarily the document the reading belongs
// to: continuous measures commit readings for their own document while
// another one is active (issue #260, item 4). So on a user list the row comes
// from the committing document's own active set; with none active, or past
// its last row, the reading gets the default (unknown) provenance. A built-in
// CSV set is the same file for every document, so its row still comes from
// the cache. Either way sequenceIndex is the slot.

#if !defined(CCSTAMPPROVENANCE_H_INCLUDED)
#define CCSTAMPPROVENANCE_H_INCLUDED

#include "Color.h"	// CColorProvenance, CsvPatchRow, ClassifyPatch
#include "UserPatchSetStream.h"	// CUserPatchSet

namespace CCStampProvenance
{
    // Row `index` of a user set, built field for field as the target cache
    // builds it from the same set (GetCColorsFrom + GetCColorsProvenance).
    inline CColorProvenance OfUserSetRow ( const CUserPatchSet * pSet, int index )
    {
        CColorProvenance p;
        if ( pSet != NULL && index >= 0 && index < (int) pSet -> rows.size () )
        {
            const CsvPatchRow & row = pSet -> rows[index];
            p.patchNumber = row.patch;
            p.srcBits = pSet -> bits;
            p.srcRange = pSet -> range;
            p.name = row.name;
            p.label = ClassifyPatch ( row.r, row.g, row.b, pSet -> bits, pSet -> range );
        }
        return p;
    }

    // The provenance a reading committed to slot `index` receives. userMode:
    // the CC mode is USER; pOwnActive: the committing document's active set
    // (NULL = none); builtInCacheProv: the cache's provenance for the slot,
    // used only when userMode is false.
    inline CColorProvenance ForSlot ( bool userMode, const CUserPatchSet * pOwnActive, int index, const CColorProvenance & builtInCacheProv )
    {
        CColorProvenance p = userMode ? OfUserSetRow ( pOwnActive, index ) : builtInCacheProv;
        p.sequenceIndex = index;
        return p;
    }
}

#endif // CCSTAMPPROVENANCE_H_INCLUDED
