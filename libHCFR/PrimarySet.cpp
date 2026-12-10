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

// PrimarySet.cpp: the primaries and secondaries a patch list can supply. See
// PrimarySet.h.

#include "PrimarySet.h"
#include "GrayRamp.h"
#include "DeltaEITP.h"	// DEItpRowIsDE
#include <vector>
#include <math.h>
#include <stdio.h>

bool PrimarySetRowCounts ( const CsvPatchRow & row, int color )
{
	if ( color < PATCH_COLOR_RED || color > PATCH_COLOR_MAGENTA || row.label.color != color )
		return false;
	const int kind = ( color <= PATCH_COLOR_BLUE ) ? PATCH_KIND_PRIMARY : PATCH_KIND_SECONDARY;
	// Exactly 100%: CsvCodeToPercent gives exactly 100.0 for the white code in
	// every bit depth and range, and the label's level is that value.
	return row.label.kind == kind && row.label.level == 100.0 && PatchListRoleCounts ( row.role );
}

bool PrimarySetRowCountsAtLevel ( const CsvPatchRow & row, int color, double level )
{
	if ( color < PATCH_COLOR_RED || color > PATCH_COLOR_MAGENTA || row.label.color != color )
		return false;
	const int kind = ( color <= PATCH_COLOR_BLUE ) ? PATCH_KIND_PRIMARY : PATCH_KIND_SECONDARY;
	return row.label.kind == kind && PrimarySetLevelCode ( row.label.level ) == PrimarySetLevelCode ( level )
		&& PatchListRoleCounts ( row.role );
}

int PrimarySetLevelCode ( double level )
{
	return (int) floor ( 64.0 + level * 8.76 + 0.5 );
}

// The six entries from the rows that count: at exactly 100% (atLevel false,
// PrimarySetRowCounts) or at level (PrimarySetRowCountsAtLevel).
static void BuildEntries ( const CsvPatchRow * rows, int nRows, const CColor * readings, int nReadings, bool atLevel, double level, ListPrimarySet * out )
{
	*out = ListPrimarySet ();
	if ( rows == NULL || readings == NULL )
		return;
	const int n = ( nRows < nReadings ) ? nRows : nReadings;

	std::vector<const CColor *> members[6];
	int firstRow[6] = { -1, -1, -1, -1, -1, -1 };
	for ( int i = 0; i < n; i++ )
	{
		const int color = rows[i].label.color;
		const bool counts = atLevel ? PrimarySetRowCountsAtLevel ( rows[i], color, level ) : PrimarySetRowCounts ( rows[i], color );
		if ( ! counts || ! readings[i].isValid() )
			continue;
		members[color].push_back ( & readings[i] );
		if ( firstRow[color] < 0 )
			firstRow[color] = i;
	}

	for ( int c = 0; c < 6; c++ )
	{
		if ( members[c].empty () )
			continue;
		PrimarySetEntry & e = out->entries[c];
		e.reading = AverageGrayReadings ( & members[c][0], (int) members[c].size (), & readings[firstRow[c]] );
		e.present = true;
		e.members = (int) members[c].size ();
		e.firstRow = firstRow[c];
	}
}

void BuildListPrimarySet ( const CsvPatchRow * rows, int nRows, const CColor * readings, int nReadings, ListPrimarySet * out )
{
	BuildEntries ( rows, nRows, readings, nReadings, false, 100.0, out );
}

void BuildListPrimarySetAtLevel ( const CsvPatchRow * rows, int nRows, const CColor * readings, int nReadings, double level, ListPrimarySet * out )
{
	BuildEntries ( rows, nRows, readings, nReadings, true, level, out );
}

PrimarySetChoice ChoosePrimarySetShown ( bool dedicatedHoldsReading, bool listHasRunLevelEntry, bool listHasFullEntry, double runLevel, bool runPureChannels )
{
	PrimarySetChoice c;	// the dedicated measurement, with references
	if ( dedicatedHoldsReading || ! runPureChannels )
		return c;
	if ( PrimarySetLevelCode ( runLevel ) == PrimarySetLevelCode ( 100.0 ) )
	{
		if ( listHasFullEntry )
			c.source = PRIMARY_SET_LIST;
		return c;
	}
	if ( listHasRunLevelEntry )
	{
		c.source = PRIMARY_SET_LIST;
		c.runLevelRows = true;
	}
	else if ( listHasFullEntry )
	{
		// 100% rows under a run below 100% (HDR10): the references are the run
		// level's, and tone mapping (and, on WRGB panels, the white subpixel)
		// moves a real display's 100% primaries away from them - drawn, no dE.
		c.source = PRIMARY_SET_LIST;
		c.referenceApplies = false;
	}
	return c;
}

int PrimarySetShownKey ( const PrimarySetChoice & c )
{
	if ( c.source != PRIMARY_SET_LIST )
		return 0;
	return c.runLevelRows ? 2 : 1;
}

PrimaryPageColumnRead PrimaryPageColumnSource ( int col, const PrimarySetChoice & primaries, const PrimarySetChoice & secondaries )
{
	if ( col < 0 || col > 5 )
		return PRIMARY_PAGE_DEDICATED;	// the white, the black, outside the page
	const PrimarySetChoice & c = ( col < 3 ) ? primaries : secondaries;
	if ( c.source != PRIMARY_SET_LIST )
		return PRIMARY_PAGE_DEDICATED;
	return c.referenceApplies ? PRIMARY_PAGE_LIST : PRIMARY_PAGE_LIST_NO_REF;
}

bool PrimaryPageColumnWritesDedicated ( int col, const PrimarySetChoice & primaries, const PrimarySetChoice & secondaries )
{
	return PrimaryPageColumnSource ( col, primaries, secondaries ) == PRIMARY_PAGE_DEDICATED;
}

bool PrimaryPageRowUsesReference ( int component, bool hasDataRef )
{
	if ( component == 3 || component == 4 )
		return true;
	return hasDataRef ? ( component == 7 || component == 8 ) : ( component == 5 || component == 6 );
}

PrimaryPageNote PrimaryPageSourceNote ( const PrimarySetChoice & primaries, const PrimarySetChoice & secondaries )
{
	const bool p = ( primaries.source == PRIMARY_SET_LIST );
	const bool s = ( secondaries.source == PRIMARY_SET_LIST );
	if ( p && s )
		return PRIMARY_PAGE_NOTE_BOTH;
	if ( p )
		return PRIMARY_PAGE_NOTE_PRIMARIES;
	return s ? PRIMARY_PAGE_NOTE_SECONDARIES : PRIMARY_PAGE_NOTE_NONE;
}

bool BuildListWhiteAtLevel ( const CsvPatchRow * rows, int nRows, const CColor * readings, int nReadings, double level, CColor * out )
{
	if ( rows == NULL || readings == NULL )
		return false;
	const int n = ( nRows < nReadings ) ? nRows : nReadings;
	const int code = PrimarySetLevelCode ( level );
	std::vector<const CColor *> members;
	int first = -1;
	for ( int i = 0; i < n; i++ )
	{
		if ( ! GrayRampRowCounts ( rows[i] ) || ! readings[i].isValid() || PrimarySetLevelCode ( rows[i].label.level ) != code )
			continue;
		members.push_back ( & readings[i] );
		if ( first < 0 )
			first = i;
	}
	if ( members.empty () )
		return false;
	const CColor w = AverageGrayReadings ( & members[0], (int) members.size (), & readings[first] );
	if ( ! GrayRampWhiteUsable ( w ) )
		return false;
	*out = w;
	return true;
}

ShownWhiteSource ChooseShownWhite ( bool primeWhiteMeasured, bool anyGroupFromList, bool listHasWhite, bool callerWhiteMeasured )
{
	if ( primeWhiteMeasured || ! anyGroupFromList )
		return SHOWN_WHITE_CALLER;
	if ( listHasWhite )
		return SHOWN_WHITE_LIST;
	return callerWhiteMeasured ? SHOWN_WHITE_CALLER : SHOWN_WHITE_NONE;
}

ShownWhiteSource ChooseShownPrimaryWhite ( bool primeWhiteMeasured, bool anyGroupFromList, bool listHasWhite, bool whiteLevelIsFull, bool grayScaleWhiteMeasured, bool onOffWhiteMeasured )
{
	const ShownWhiteSource r = ChooseShownWhite ( primeWhiteMeasured, anyGroupFromList, listHasWhite, false );
	if ( r != SHOWN_WHITE_NONE )
		return r;	// the caller's own white, or the list's
	if ( whiteLevelIsFull && grayScaleWhiteMeasured )
		return SHOWN_WHITE_GRAY_SCALE;
	if ( whiteLevelIsFull && onOffWhiteMeasured )
		return SHOWN_WHITE_ON_OFF;
	return SHOWN_WHITE_NONE;
}

bool ShownWhiteIsChosen ( ShownWhiteSource ws )
{
	return ws == SHOWN_WHITE_LIST || ws == SHOWN_WHITE_GRAY_SCALE || ws == SHOWN_WHITE_ON_OFF;
}

bool PrimarySetHasWhite ( const PrimarySetChoice & c, ShownWhiteSource ws )
{
	return ! ( ws == SHOWN_WHITE_NONE && c.source == PRIMARY_SET_LIST );
}

bool CallerWhiteIsMeasured ( bool primeValid, bool primeMeasured, bool fallbackValid, bool fallbackMeasured )
{
	if ( primeValid )
		return primeMeasured;
	return fallbackValid && fallbackMeasured;
}

PrimaryPageColumnRead PrimaryPageColumnSource ( int col, const PrimarySetChoice & primaries, const PrimarySetChoice & secondaries, bool whiteFromList, bool noWhite )
{
	if ( col == 6 && whiteFromList )
		return PRIMARY_PAGE_LIST;
	if ( whiteFromList || ! noWhite )
		return PrimaryPageColumnSource ( col, primaries, secondaries );
	if ( col == 6 )
		return PRIMARY_PAGE_WHITE_NONE;
	const PrimaryPageColumnRead r = PrimaryPageColumnSource ( col, primaries, secondaries );
	return ( r == PRIMARY_PAGE_LIST ) ? PRIMARY_PAGE_LIST_NO_WHITE : r;
}

bool PrimaryPageColumnWritesDedicated ( int col, const PrimarySetChoice & primaries, const PrimarySetChoice & secondaries, bool whiteFromList, bool noWhite )
{
	return PrimaryPageColumnSource ( col, primaries, secondaries, whiteFromList, noWhite ) == PRIMARY_PAGE_DEDICATED;
}

bool PrimaryPageRowUsesWhite ( int component, bool hasDataRef )
{
	if ( component == 3 || component == 5 )
		return true;
	return hasDataRef ? ( component == 7 || component == 8 ) : ( component == 6 );
}

bool PrimaryPageRowShown ( PrimaryPageColumnRead read, int component, bool hasDataRef )
{
	switch ( read )
	{
		case PRIMARY_PAGE_LIST_NO_REF:   return ! PrimaryPageRowUsesReference ( component, hasDataRef );
		case PRIMARY_PAGE_LIST_NO_WHITE: return ! PrimaryPageRowUsesWhite ( component, hasDataRef );
		case PRIMARY_PAGE_WHITE_NONE:    return false;
		default:                         return true;
	}
}

bool PrimaryPageCellShown ( PrimaryPageColumnRead read, int component, bool hasDataRef )
{
	if ( read == PRIMARY_PAGE_LIST_NO_REF && hasDataRef && ( component == 5 || component == 6 ) )
		return false;
	return PrimaryPageRowShown ( read, component, hasDataRef );
}

ShownWhiteSource ChooseListPointWhite ( bool userList, bool specialStandard, bool primeWhiteMeasured, bool listHasWhite, bool whiteLevelIsFull, bool grayScaleWhiteMeasured, bool onOffWhiteMeasured )
{
	if ( ! userList )
		return SHOWN_WHITE_CALLER;
	// HDTVa / HDTVb judge a color checker point against the on/off white, a
	// 100% white (CMeasure::GetColorDEWhiteY), never the prime white's 75%
	// level. A list's own points there: the list's own 100% white (the caller
	// builds listHasWhite at 100% for these standards), else a measured on/off
	// white, else none - never a white nobody measured. A measured prime white,
	// the gray scale and the white level do not enter.
	if ( specialStandard )
	{
		if ( listHasWhite )
			return SHOWN_WHITE_LIST;
		return onOffWhiteMeasured ? SHOWN_WHITE_ON_OFF : SHOWN_WHITE_NONE;
	}
	// The list's points are shown from the list: the shown primaries' rule
	// with a group from the list.
	return ChooseShownPrimaryWhite ( primeWhiteMeasured, true, listHasWhite, whiteLevelIsFull, grayScaleWhiteMeasured, onOffWhiteMeasured );
}

bool PatchListRowUsesWhite ( int component, bool hasDataRef, bool absoluteLuminance )
{
	if ( component == 3 || ( hasDataRef && component == 5 ) )
		return true;	// a dE
	const bool luminanceRow = hasDataRef ? ( component == 7 || component == 8 ) : ( component == 5 || component == 6 );
	return luminanceRow && ! absoluteLuminance;
}

bool PatchListLevelsHidden ( ShownWhiteSource ws, bool absoluteLuminance )
{
	return ws == SHOWN_WHITE_NONE && ! absoluteLuminance;
}

bool PatchListLevelsDEHidden ( ShownWhiteSource ws, bool absoluteLuminance )
{
	return ws == SHOWN_WHITE_NONE && absoluteLuminance;
}

bool ListPointDEWhiteY ( ShownWhiteSource ws, const CColor & chosenWhite, double callerWhiteY, double * whiteY )
{
	if ( ws == SHOWN_WHITE_NONE )
		return false;
	if ( ! ShownWhiteIsChosen ( ws ) )
	{
		*whiteY = callerWhiteY;	// the output's own chain, unchanged
		return true;
	}
	const double y = chosenWhite.GetY ();
	if ( ! ( y > 0.0 ) )
		return false;
	*whiteY = y;
	return true;
}

ListPointWhiteBand ChooseListPointWhiteBand ( bool runInProgress, bool liveHasWhite, bool masterHasWhite )
{
	if ( runInProgress && liveHasWhite )
		return LIST_WHITE_BAND_LIVE;
	if ( masterHasWhite )
		return LIST_WHITE_BAND_MASTER;
	return LIST_WHITE_BAND_NONE;
}

ListPointWhiteBand BuildListPointWhite ( const CsvPatchRow * rows, int nRows, const CColor * liveReadings, int nLive, const CColor * masterReadings, int nMaster, bool runInProgress, double level, CColor * out )
{
	CColor live = noDataColor, master = noDataColor;
	const bool liveHas = runInProgress && liveReadings != NULL
		&& BuildListWhiteAtLevel ( rows, nRows, liveReadings, nLive, level, & live );
	const bool masterHas = masterReadings != NULL
		&& BuildListWhiteAtLevel ( rows, nRows, masterReadings, nMaster, level, & master );
	const ListPointWhiteBand band = ChooseListPointWhiteBand ( runInProgress, liveHas, masterHas );
	if ( band == LIST_WHITE_BAND_LIVE )
		*out = live;
	else if ( band == LIST_WHITE_BAND_MASTER )
		*out = master;
	return band;
}

bool ListPointWhiteChanged ( ShownWhiteSource before, const CColor & whiteBefore, ShownWhiteSource now, const CColor & whiteNow )
{
	if ( before != now )
		return true;
	if ( ! ShownWhiteIsChosen ( now ) )
		return false;
	return whiteBefore.GetX () != whiteNow.GetX () || whiteBefore.GetY () != whiteNow.GetY () || whiteBefore.GetZ () != whiteNow.GetZ ();
}

ListReadings ChooseListReadings ( bool runInProgress, const CColor * live, int nLive, const CColor * stored, int nStored )
{
	ListReadings r;
	if ( runInProgress && live != NULL && nLive > 0 )
	{
		r.readings = live;
		r.count = nLive;
		r.run = true;
	}
	else
	{
		r.readings = stored;
		r.count = nStored;
	}
	return r;
}

void BuildShownListGrayRamp ( const CsvPatchRow * rows, int nRows, const ListReadings & shown, const CColor * stored, int nStored, GrayRamp * out )
{
	BuildListGrayRamp ( rows, nRows, shown.readings, shown.count, out );
	if ( ! shown.run )
		return;
	const bool runHasWhite = GrayRampWhiteUsable ( GrayRampWhite ( *out, noDataColor ) );
	// With a white of its own the band is the run's whatever the stored
	// readings hold, so they are read only without one.
	CColor storedWhite = noDataColor;
	bool storedHasWhite = false;
	if ( ! runHasWhite && stored != NULL )
	{
		GrayRamp previous;
		BuildListGrayRamp ( rows, nRows, stored, nStored, & previous );
		storedWhite = GrayRampWhite ( previous, noDataColor );
		storedHasWhite = GrayRampWhiteUsable ( storedWhite );
	}
	if ( ChooseListPointWhiteBand ( true, runHasWhite, storedHasWhite ) == LIST_WHITE_BAND_MASTER )
		out->carriedWhite = storedWhite;
}

GrayRampSource ChooseShownGrayRampSource ( bool sweepHoldsReading, const GrayRamp & listRamp, bool runInProgress )
{
	if ( sweepHoldsReading )
		return GRAY_RAMP_SWEEP;
	if ( ! listRamp.points.empty () )
		return GRAY_RAMP_LIST;
	if ( runInProgress && GrayRampWhiteUsable ( listRamp.carriedWhite ) )
		return GRAY_RAMP_LIST;
	return GRAY_RAMP_SWEEP;
}

void BuildGrayGraphRamp ( const GrayRamp & sweep, bool sweepHoldsReading, bool haveBand, const CsvPatchRow * rows, int nRows, const ListReadings & shown, const CColor * stored, int nStored, GrayRamp * out )
{
	if ( sweepHoldsReading || ! haveBand )
	{
		*out = sweep;
		return;
	}
	GrayRamp list;
	BuildShownListGrayRamp ( rows, nRows, shown, stored, nStored, & list );
	*out = ( ChooseShownGrayRampSource ( sweepHoldsReading, list, shown.run ) == GRAY_RAMP_LIST ) ? list : sweep;
}

static bool SameShownColor ( const CColor & a, const CColor & b )
{
	if ( a.isValid () != b.isValid () )
		return false;
	if ( ! a.isValid () )
		return true;
	return a.GetX () == b.GetX () && a.GetY () == b.GetY () && a.GetZ () == b.GetZ ();
}

bool ShownPrimaryStateChanged ( const ShownPrimaryState & before, const ShownPrimaryState & now )
{
	if ( before.primKey != now.primKey || before.secKey != now.secKey )
		return true;
	for ( int i = 0; i < 3; i++ )
		if ( ! SameShownColor ( before.primaries[i], now.primaries[i] ) || ! SameShownColor ( before.secondaries[i], now.secondaries[i] ) )
			return true;
	return ListPointWhiteChanged ( before.whiteSource, before.white, now.whiteSource, now.white );
}

bool ListRunViewStale ( bool drewDuringRun, bool runInProgress )
{
	return drewDuringRun && ! runInProgress;
}

bool PrimaryPageDEShown ( PrimaryPageColumnRead read, bool figureShown, bool whiteFree )
{
	// component 3 is the dE; whether a data reference document is open does
	// not change that cell (only its rows 5 and 6)
	if ( PrimaryPageCellShown ( read, 3, false ) )
		return figureShown;
	return read == PRIMARY_PAGE_LIST_NO_WHITE && DEItpRowIsDE ( 3, false ) && figureShown && whiteFree;
}

bool PatchListPointDEShown ( bool listNoWhite, bool figureShown, bool whiteFree )
{
	if ( ! ( listNoWhite && PatchListRowUsesWhite ( 3, false, false ) ) )
		return figureShown;
	return DEItpRowIsDE ( 3, false ) && figureShown && whiteFree;
}

void FormatGridDeltaL ( double measValue, double whiteValue, double refLuma, char * buf, int n )
{
	if ( buf == NULL || n <= 0 )
		return;
	const double d = measValue / whiteValue;
	if ( fabs ( ( refLuma - d ) / refLuma ) < 0.001 )
		_snprintf_s ( buf, n, _TRUNCATE, "=" );
	else if ( d < refLuma )
		_snprintf_s ( buf, n, _TRUNCATE, "-%.1f %%", 100.0 * ( refLuma - d ) / refLuma );
	else
		_snprintf_s ( buf, n, _TRUNCATE, "+%.1f %%", 100.0 * ( d - refLuma ) / refLuma );
}

double GridColorTargetY ( double whiteValue, double refLuma )
{
	return whiteValue * ( refLuma );
}

double GrayTargetYFromCurve ( int mode, double curve, double whiteY, double yblack )
{
	if ( mode >= 4 )
		return ( mode == 5 ) ? curve * 100. : curve * whiteY;
	return yblack + ( curve * ( whiteY - yblack ) );
}
