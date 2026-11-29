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

// DeltaEFormulaLabel.cpp: see DeltaEFormulaLabel.h.

#include "DeltaEFormulaLabel.h"

const char * DeltaEFormulaLabel ( int dE_form, int context )
{
	switch ( dE_form )
	{
		case 0: return "CIE76(uv)";
		case 1: return "CIE76(ab)";
		case 2: return "CIE94";
		case 3: return "CIE2000";
		case 4: return "CMC(1:1)";
		case 5:
			if ( context == DE_LABEL_GRAY )
				return "CIE76(uv)";
			if ( context == DE_LABEL_BOTH || context == DE_LABEL_BOTH_AFTER_DE )
				return "CIE2000 / CIE76(uv) gray";
			return "CIE2000";
		case 6: return "dICtCp";
		case 7: return ( context == DE_LABEL_BOTH_AFTER_DE ) ? "ITP" : "dE ITP";
		default: return "CIE2000";	// GetDeltaE's fallback for an unknown index
	}
}

std::string DeltaEFormulaListEntry ( int dE_form, const char * recommendedWord )
{
	if ( dE_form == 5 )
		return std::string ( recommendedWord ? recommendedWord : "" ) + " (" + DeltaEFormulaLabel ( 5, DE_LABEL_BOTH ) + ")";
	return DeltaEFormulaLabel ( dE_form, DE_LABEL_COLOR );
}
