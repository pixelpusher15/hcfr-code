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

// DeltaEFormulaLabel.h: one name per dE formula (config "dE_form"), shown
// the same way everywhere - the Preferences list, the measures grid captions,
// the PDF report and the target widget's ring note. Pure C++, no MFC, ASCII.
//
// Each formula is named by what it computes:
//   0 CIE76(uv)   1 CIE76(ab)   2 CIE94   3 CIE2000   4 CMC(1:1)
//   6 dICtCp      7 dE ITP
//   5 ("Recommended") computes CIE76(uv) for a gray and CIE2000 for a color,
//     so its name depends on what the caller grades: a color (CIE2000), a gray
//     (CIE76(uv)), or both at once ("CIE2000 / CIE76(uv) gray").
// An index outside 0..7 is named CIE2000, the formula ColorXYZ::GetDeltaE
// and GetDeltaLCH fall back to for it.
// The names carry balanced parentheses only (the stats bar splits captions
// on brackets and parentheses).

#ifndef DELTAEFORMULALABEL_H_INCLUDED
#define DELTAEFORMULALABEL_H_INCLUDED

#include <string>

const int DE_FORMULA_COUNT = 8;	// the Preferences list's entries, index 0..7

enum DEFormulaContext
{
	DE_LABEL_COLOR = 0,	// what grades a color
	DE_LABEL_GRAY,		// what grades a gray
	DE_LABEL_BOTH,		// a place that stands for both
	DE_LABEL_BOTH_AFTER_DE	// the same, printed right after "dE " (the target
						// widget's ring note, IDS_TARGET_RINGS "Rings: dE %s"):
						// index 7 reads "ITP" so the note is "dE ITP", not
						// "dE dE ITP"; every other index as DE_LABEL_BOTH
};

// The formula's name, without brackets: the callers keep their own format.
const char * DeltaEFormulaLabel ( int dE_form, int context );

// The Preferences list entry for index dE_form: the name (DE_LABEL_COLOR),
// except index 5, which reads "<recommendedWord> (CIE2000 / CIE76(uv) gray)"
// with the localized word for "Recommended".
std::string DeltaEFormulaListEntry ( int dE_form, const char * recommendedWord );

#endif // DELTAEFORMULALABEL_H_INCLUDED
