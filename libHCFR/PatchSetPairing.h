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

// PatchSetPairing.h: which reading of the data-reference document a color
// checker / patch-list reading of this document is compared with (issue #260,
// item 2). Header only, no MFC, so ColorMathTest (T66) checks the same
// function the grid's data-reference rows and the PDF report call.
//
// The CC mode is one setting for the whole application, so two documents are
// always on the same built-in set, or both on their own user lists. A user
// list's readings are its rows, in row order; two documents may have
// different lists active (one patch-set collection per document).
//
// The rule:
// - The same built-in set on both sides: reading i with reading i, as before.
// - Different built-in sets, or a built-in set against a user list: no
//   comparison for any reading.
// - Two user lists: a row is compared with the row of the other list that
//   drives the same patch. Two rows drive the same patch when every channel
//   sits at the same place between the black and the white of its own list's
//   grid - the stimulus percent CsvCodeToPercent gives it - so 235 on an 8-bit
//   legal list is the same patch as 940 on a 10-bit legal list and as 255 on
//   an 8-bit full list. Under LEGAL and no header a code past black or white is
//   clamped first, as the drive path clamps it. The comparison is exact
//   (integers), never a tolerance. Identical lists therefore pair row i with
//   row i. A code that repeats pairs in order: its first occurrence here with
//   its first occurrence there, the second with the second; an occurrence the
//   other list does not have gets no comparison.
// - A side with no list definition (user mode with no set active), or a list
//   whose bit depth is not 8 or 10: no comparison.
// No comparison means the caller shows nothing (noDataColor), never the
// reading at the same index.

#if !defined(PATCHSETPAIRING_H_INCLUDED)
#define PATCHSETPAIRING_H_INCLUDED

#include <map>
#include <vector>
#include "Color.h"	// CsvPatchRow, CSV_RANGE_*
#include "UserPatchSetStream.h"	// CUserPatchSet

namespace PatchSetPairing
{
    // What one document's color checker readings are readings of.
    struct SetIdentity
    {
        int builtInMode;                        // the CC mode of a built-in set; -1 = a user list
        int count;                              // built-in: how many readings the set has
        const std::vector<CsvPatchRow> * rows;  // user list: its rows; NULL = no definition
        int bits;                               // user list: declared bit depth (8 or 10)
        int range;                              // user list: CSV_RANGE_*
    };

    inline SetIdentity BuiltIn ( int ccMode, int count )
    {
        SetIdentity s = { ccMode, count, NULL, 0, CSV_RANGE_NONE };
        return s;
    }

    inline SetIdentity UserList ( const std::vector<CsvPatchRow> * rows, int bits, int range )
    {
        SetIdentity s = { -1, rows ? (int) rows -> size () : 0, rows, bits, range };
        return s;
    }

    // A document's identity: the built-in set when the CC mode is not USER
    // (builtInCount readings), else its active user set (NULL = none active).
    inline SetIdentity OfDocument ( bool userMode, int ccMode, int builtInCount, const CUserPatchSet * pActive )
    {
        if ( ! userMode )
            return BuiltIn ( ccMode, builtInCount );
        if ( pActive == NULL )
            return UserList ( NULL, 0, CSV_RANGE_NONE );
        return UserList ( & pActive -> rows, pActive -> bits, pActive -> range );
    }

    // 4 * 3 * 5 * 17 * 11 * 31 * 73: a multiple of every black-to-white span a
    // list grid has (255, 1023, 219, 876), so each code's place on its grid
    // becomes an exact integer on one common scale.
    static const long long kCommonSpan = 25390860LL;

    // A code's place between its grid's black (0) and white (kCommonSpan).
    // FALSE for a bit depth other than 8 or 10.
    inline bool DriveKey ( int code, int bits, int range, long long * pKey )
    {
        if ( bits != 8 && bits != 10 )
            return false;
        int black, white;
        if ( range == CSV_RANGE_FULL )
        {
            black = 0;
            white = ( 1 << bits ) - 1;
        }
        else
        {
            black = 16 << ( bits - 8 );
            white = 235 << ( bits - 8 );
            if ( range != CSV_RANGE_EXTENDED )
                code = ( code < black ) ? black : ( code > white ? white : code );
        }
        *pKey = (long long) ( code - black ) * ( kCommonSpan / ( white - black ) );
        return true;
    }

    struct PatchKey
    {
        long long c[3];
        bool operator< ( const PatchKey & o ) const
        {
            for ( int k = 0; k < 3; k++ )
                if ( c[k] != o.c[k] )
                    return c[k] < o.c[k];
            return false;
        }
    };

    inline bool RowKey ( const CsvPatchRow & row, int bits, int range, PatchKey * pKey )
    {
        return DriveKey ( row.r, bits, range, & pKey -> c[0] )
            && DriveKey ( row.g, bits, range, & pKey -> c[1] )
            && DriveKey ( row.b, bits, range, & pKey -> c[2] );
    }

    // One entry per reading of `mine`: the index of the reading of `ref` it is
    // compared with, or -1 for none.
    inline std::vector<int> Pair ( const SetIdentity & mine, const SetIdentity & ref )
    {
        const int n = ( mine.count > 0 ) ? mine.count : 0;
        std::vector<int> result ( n, -1 );

        if ( mine.builtInMode >= 0 || ref.builtInMode >= 0 )
        {
            if ( mine.builtInMode == ref.builtInMode )
                for ( int i = 0; i < n && i < ref.count; i++ )
                    result[i] = i;
            return result;
        }

        if ( mine.rows == NULL || ref.rows == NULL )
            return result;

        // The rows of ref for each patch, in row order, and how many of them
        // the rows of mine have taken so far.
        std::map< PatchKey, std::vector<int> > refRows;
        for ( int i = 0; i < (int) ref.rows -> size (); i++ )
        {
            PatchKey key;
            if ( RowKey ( ( *ref.rows )[i], ref.bits, ref.range, & key ) )
                refRows[key].push_back ( i );
        }
        std::map< PatchKey, size_t > taken;
        for ( int i = 0; i < n; i++ )
        {
            PatchKey key;
            if ( ! RowKey ( ( *mine.rows )[i], mine.bits, mine.range, & key ) )
                continue;
            std::map< PatchKey, std::vector<int> >::const_iterator it = refRows.find ( key );
            if ( it == refRows.end () )
                continue;
            size_t & k = taken[key];
            if ( k < it -> second.size () )
                result[i] = it -> second[k++];
        }
        return result;
    }

    // The entry for reading i, -1 when Pair gave none or i is past its end.
    inline int RefIndex ( const std::vector<int> & pairs, int i )
    {
        return ( i >= 0 && i < (int) pairs.size () ) ? pairs[i] : -1;
    }
}

#endif // PATCHSETPAIRING_H_INCLUDED
