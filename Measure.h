/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2011 Association Homecinema Francophone.  All rights reserved.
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
//	François-Xavier CHABOUD
//	Georges GALLERAND
/////////////////////////////////////////////////////////////////////////////

// Measure.h: interface for the CMeasure class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_MEASURE_H__4A61BBE7_7779_4FCD_90B5_E9F22517DFBD__INCLUDED_)
#define AFX_MEASURE_H__4A61BBE7_7779_4FCD_90B5_E9F22517DFBD__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#include "Color.h"
#include "libHCFR\DeltaEITP.h"	// dE ITP (formula 7)
#include "UserPatchSetStream.h"	// CUserPatchSet
#include "GrayRamp.h"			// GrayRamp
#include "PrimarySet.h"			// ListPrimarySet
#include "Sensors\Sensor.h"
#include "Generators\Generator.h"
#include <vector>
BOOL IsMeasureSweepActive();

class CAsyncMeasurer;
// Tone-mapped diffuse-white luminance (nits) for the active HDR-10 target:
// getL_EOTF of the grid-snapped 50.22831% signal, *100. Centralizes the ~400-char
// expression that was copy-pasted across the measure/view/export tmWhite sites.
// Pass noDataColor for White/Black at the sites that do not have a measured
// White/Black (mode-5 PQ ignores them anyway).
double TmDiffuseWhiteNits(const CColor & White, const CColor & Black);
// The same on a given video grid (10-bit, limited range). The two-argument
// form is this on the current setting. A site that anchors ONE stored reading
// passes the grid that reading's reference uses: the anchor models the white
// patch of the same run on the same wire.
double TmDiffuseWhiteNits(const CColor & White, const CColor & Black, bool b10bit, bool is16_235);

// The complete saturation / color-checker dE normalisation, so that every
// consumer asks CMeasure for it instead of re-deriving it. See
// CMeasure::GetColorDENorm.
//
// Two equivalent ways to spend it, giving the SAME dE:
//   measures grid  measured.GetDeltaE( whiteY, ref * markScale, refWhite, ... )
//   3D viewer      measured.GetDeltaE( whiteY, ref * deScale,   1.0,      ... )
// because deScale == markScale / refWhite by construction. Use markScale for
// anything that also has to PLOT the reference (marker geometry, swatches) so
// the reference lands in the same units as the measurement; use deScale when
// only a dE is wanted.
//
// CAVEAT: that equivalence holds for dE_form 0..5, whose Lab/Luv constructors
// DIVIDE by the white they are handed, so a common factor cancels. dE_form 6
// (dICtCp) does not qualify - ColorXYZ::GetDeltaE case 6 SWAPS the two whites
// and ColorICtCp MULTIPLIES by its white through the non-linear PQ curve, so
// the two forms give different numbers there. Anything that must match the
// measures grid under dICtCp has to spend the grid's (markScale, refWhite)
// form, not deScale.
//
// All four members are 1.0 / measured-white in SDR: nothing rescales there.
//
// SCOPE: the unified (automatic-generator) convention only. The measures grid
// keeps a legacy manual-generator (DVD) carve-out that is deliberately NOT
// modelled here - see CMeasure::GetColorDENorm - so a site that must byte-match
// the grid's on-screen numbers for a disc capture needs its own DVD branch.
struct ColorDENorm
{
	double	whiteY;		// measured white the MEASUREMENT is normalised by
	double	refWhite;	// YWhiteRef to pass alongside a markScale-scaled reference
	double	markScale;	// reference rescale into diffuse-white-relative units
	double	deScale;	// reference rescale for the YWhiteRef = 1.0 form

	// Defaulted so a partially-filled instance degrades to "no rescale" and
	// trips the <= 0.0 white guards consumers already have, rather than feeding
	// indeterminate doubles into GetDeltaE as a divisor.
	ColorDENorm() : whiteY(0.0), refWhite(1.0), markScale(1.0), deScale(1.0) {}
};

// The primaries/secondaries page's dE normalisation (displayMode 1), so the
// measures grid, the RGB levels pane, the PDF report and /accuracytest spend
// the same numbers. See CMeasure::GetPrimaryDENorm. Usage:
//   measured.GetDeltaE( yWhite, ref, refWhite, ..., gwWeight )
struct PrimaryDENorm
{
	double	yWhite;		// white the MEASUREMENT is normalised by
	double	refWhite;	// YWhiteRef for the reference
	int		gwWeight;	// gray-world weight to pass (none in PQ)

	PrimaryDENorm() : yWhite(0.0), refWhite(1.0), gwWeight(0) {}
};

// The dE figure the measures grid prints for one reading (UpdateGrid's set-up
// for the page plus GetItemText's dE cell), for a view that shows the same
// reading elsewhere (the CIE chart's hover). shown false: the grid's dE cell
// for the reading is empty, and the view shows no dE either. dL, dC, dH are
// GetDeltaLCH's components on the same arguments.
struct GridDEFigure
{
	bool	shown;
	double	dE, dL, dC, dH;

	GridDEFigure() : shown(false), dE(0.0), dL(0.0), dC(0.0), dH(0.0) {}
};

// What the color checker / patch-list page's dE takes from the document and
// the configuration rather than from the point: the same for every column of
// the page, so a view that walks a long list asks for it once
// (CMeasure::GetColorCheckerPageDEContext) instead of once per point.
struct GridColorPageContext
{
	ColorDENorm	norm;			// GetGridColorDENorm ( 11, .. ), the list point white in its place
	bool		listNoWhite;	// the user list's points have no white
	bool		figureShown;	// IsDEFigureShown ( DEITP_REF_CC, .. )
	bool		whiteFree;		// IsDEWhiteFree ( DEITP_REF_CC, .. )
	double		hdrRefScale;	// GetHDRRefScale ()

	GridColorPageContext() : listNoWhite(false), figureShown(false), whiteFree(false), hdrRefScale(1.0) {}
};

// The measures grid's luminance rows for one reading (GetItemText), for a view
// that shows the same reading (the 3D viewer's inspect panel). shown false:
// the grid's rows are empty for it. Color readings carry "Y target" and, with
// a reading, "delta L"; the gray pages carry "Y target" only.
struct GridLumaRows
{
	bool	shown;
	double	targetY;		// "Y target": cd/m2, or lux when targetLux
	bool	targetLux;		// the page white's value was its luxmeter reading
	bool	hasDelta;		// "delta L" in deltaL
	char	deltaL[24];

	GridLumaRows() : shown(false), targetY(0.0), targetLux(false), hasDelta(false) { deltaL[0] = 0; }
};

// The page's part of GridLumaRows (CMeasure::GetGridLumaPage): the white the
// page divides by (after its HDR10 substitution), the scale of its reference
// luminance, and whether the page blanks the rows. On the color checker page
// none of it depends on the column, so a view walking a long list asks once.
struct GridLumaPage
{
	bool	valid;		// a color page whose rows are not blanked; false: no rows
	bool	isHDR;		// GetItemText's isHDR (PQ, a color page)
	double	refScale;	// the reference luminance's HDR10 scale (1.0 outside)
	CColor	white;		// the page's white, after its HDR10 substitution

	GridLumaPage() : valid(false), isHDR(false), refScale(1.0), white(noDataColor) {}
};

#define	DUPLGRAYLEVEL		0
#define	DUPLNEARBLACK		1
#define	DUPLNEARWHITE		2
#define	DUPLPRIMARIESSAT	3
#define	DUPLSECONDARIESSAT	4
#define	DUPLPRIMARIESCOL	5
#define	DUPLSECONDARIESCOL	6
#define	DUPLCONTRAST		7
#define	DUPLINFO			8
#define	DUPLPROFILE			9


#define LUX_NOMEASURE	0
#define LUX_OK			1
#define LUX_CANCELED	2


// ---- Grayscale level presets (shared by CMeasure and the Measure-parameters dialog) ----
// Each preset is an explicit array of nominal IRE percentages (0..100); one is non-uniform.
struct GrayScalePreset
{
	LPCSTR			name;	// dropdown label
	int				count;	// number of IRE points
	const double *	levels;	// 'count' entries, 0..100
};

const GrayScalePreset *	GetGrayScalePresets ();		// fixed table (excludes the "Custom..." entry)
int						GetGrayScalePresetCount ();

// Configured stimulus-capture levels as integer percentages (1..100), parsed from
// the "SatStimLevels" registry list. Shared by the grid dropdown and the
// measure-all-levels commands.
void					GetSatStimLevelPercents ( std::vector<int> & pcts );

#define GRAYSCALE_DEFAULT_PRESET	2	// 11-point (10%) is the default selection


// ---- Multi-level saturation store ----
// One entry per measured stimulus level: the signal-domain amplitude (0..1]
// the sweep patterns were scaled to, plus its six hue sweeps. The active
// level's set is mirrored in the six m_*SatMeasureArray members so every
// existing consumer (grid, charts, dE math) reads it unchanged.
struct CSatLevelSet
{
	double stimLevel;
	std::vector<CColor> sat[6];	// R,G,B,Y,C,M — GetSaturationSize() entries each
};


#include "FailedReadingRule.h"
#include "SweepShownRule.h"
#include "StampReference.h"     // FreeMeasureRefKind, FreeMeasureFamily

// The reference one free measure is judged against
// (CMeasure::GetFreeMeasureReference).
struct FreeMeasureReference
{
	int    kind;        // FreeMeasureRefKind
	int    family;      // FreeMeasureFamily: the 100% primary or secondary it
						// matched, or the one its stamped drive names
	int    stampKind;   // the StampKind that decided it: STAMP_COLOR only when
						// the stamped reference was built
	CColor reference;   // FREE_REF_GRAY: the color standard's white, Y = 1 (the
						// caller's gray branch places the level);
						// FREE_REF_WHITE_BALANCE: the same white, Y = 1 (the
						// caller takes WhiteBalanceReference at the reading's
						// own luminance: no level, chromaticity only);
						// FREE_REF_COLOR: the reference, white at Y = 1 - under
						// PQ (HDR10) the tone-mapped diffuse white at Y = 1, the
						// convention of the primaries references, whether it
						// came from the stamp or from the chromaticity match;
						// FREE_REF_NONE: noDataColor
	// The white basis a FREE_REF_COLOR reading is judged on under PQ
	// (hdrColorBasis): the saturation pages' (CMeasure::GetColorDENorm), which
	// is the primaries page's for every standard whose primaries anchor at
	// diffuse white. The reading is normalized by yWhite - the measured prime
	// white, else the on/off white (the on/off white alone for HDTVa/HDTVb),
	// else m_TargetMaxL - and the reference by refWhite = yWhite / tone-mapped
	// diffuse white: GetDeltaE ( yWhite, reference, refWhite, ... ). So the
	// reference's luminance in cd/m2 is reference.Y times the tone-mapped
	// diffuse white, as on the primaries and saturation pages. Every consumer
	// of the rule (the measures grid, the RGB levels pane, the 3D viewer, the
	// measures history, the CIE chart's hover through GetFreeMeasurePageDE)
	// takes these two numbers. Outside PQ, and for every gray kind,
	// hdrColorBasis is false and the caller keeps the gray scale's white
	// (yWhite 0, refWhite 1).
	bool   hdrColorBasis;
	double yWhite;
	double refWhite;

	FreeMeasureReference () : kind ( FREE_REF_NONE ), family ( FREE_FAMILY_NONE ), stampKind ( STAMP_NONE ), reference ( noDataColor ),
							  hdrColorBasis ( false ), yWhite ( 0.0 ), refWhite ( 1.0 ) {}
};

// The free-measures page's set-up for its column i + 1 (UpdateGrid case 2):
// the reading, its reference (GetFreeMeasureReference) as the dE cell gets
// it, and the white the cell is judged against. The measures grid builds the
// column from it and CMeasure::GetFreeMeasurePageDE the figure from it, so
// the grid and the CIE chart cannot judge one reading two ways.
struct FreeMeasurePageSetup
{
	CColor               reading;     // GetMeasurement ( i )
	FreeMeasureReference ref;         // GetFreeMeasureReference ( reading )
	CColor               reference;   // the dE reference: a gray's target at its
	                                  // level (with m_dE_gray 0 and dE formula
	                                  // not 5, the white at Y = 1), the
	                                  // white-balance reference, a color's;
	                                  // noDataColor: none, no dE
	ColorxyY             grayTarget;  // FREE_REF_GRAY: the w/gamma target before
	                                  // the perfect-gamma override (the comparator's)
	double               yWhite;      // the cell's YWhite: the gray scale's white,
	                                  // else m_TargetMaxL; a gray judged on
	                                  // chromaticity only: the reading's own Y;
	                                  // a color under PQ: ref.yWhite
	double               refWhite;    // the cell's YWhiteRef: 1, except a color
	                                  // under PQ: ref.refWhite
	bool                 isGS;        // judged as a gray (GRAY, WHITE_BALANCE)
	bool                 specialRef;  // the page's bSpecialRef: not judged as a gray

	FreeMeasurePageSetup () : reading ( noDataColor ), reference ( noDataColor ), yWhite ( 0.0 ), refWhite ( 1.0 ), isGS ( false ), specialRef ( true ) {}
};

class CMeasure : public CObject
{
public:
	DECLARE_SERIAL(CMeasure) ;

protected:
	CReferencesPropPage m_referencesPropertiesPage;
	BOOL m_isModified;
	CArray<CColor,CColor> m_primariesArray;
	CArray<CColor,CColor> m_secondariesArray;
	CArray<CColor,CColor> m_grayMeasureArray;
	CArray<double,double> m_grayIRELevelArray;	// explicit nominal IRE % per gray index (empty => legacy even distribution)
	CArray<CColor,CColor> m_measurementsArray;
	CColor m_OnOffBlack;
	CColor m_OnOffWhite;
	// Same placeholder problem as m_bPrimeWhiteMeasured below, for the on/off
	// white. Only the sub-90%-stimulus OVERRIDE consults this: the plain
	// fallbacks are still free to use the placeholder, because standing in for a
	// white nobody measured is what it is for.
	BOOL m_bOnOffWhiteMeasured;
	CColor m_PrimeWhite;
	// TRUE once a real reading has been written to m_PrimeWhite. The constructor
	// pre-loads a nominal D65 at m_TargetMaxL so the charts always have something
	// to draw, and that placeholder is indistinguishable from a measurement --
	// isValid() and GetY() > 0 both pass -- so anything that needs to know whether
	// white was ever MEASURED has to ask this, not the color.
	//
	// PERSISTENCE (both flags): CMeasure v21 (released in 4.2.0.0: the two
	// white-measured flags after the profile block, written only when a display
	// profile exists); v22 = v21 + the extension trailer, with the profile
	// block always written, so every document this build saves carries them.
	// v21 is a released layout and must always be read. A document of version
	// 20 or older has no
	// flags, and they are re-derived on load: valid and NOT the constructor's
	// placeholder, which IsPlaceholderWhite (Measure.cpp) recognises by its exact
	// signature. That is also what recovers documents written before the flags
	// existed. The whites
	// themselves are stored verbatim either way, so nothing downstream ever sees a
	// value it could not already see. An earlier revision tried to encode "unmeasured" by writing
	// noDataColor into the version-19 prime-white slot: that conflated "never
	// measured" with "primaries deleted", which loads as INVALID, and handed
	// Export's unguarded GetPrimeWhite().GetY() sites (Export.cpp ~558/~814)
	// FX_NODATA where they used to get the placeholder. Do not reintroduce it.
	BOOL m_bPrimeWhiteMeasured;
	CColor m_AnsiBlack;
	CColor m_AnsiWhite;
	CArray<CColor,CColor> m_nearBlackMeasureArray;
	CArray<CColor,CColor> m_nearWhiteMeasureArray;
	CArray<CColor,CColor> m_redSatMeasureArray;
	CArray<CColor,CColor> m_greenSatMeasureArray;
	CArray<CColor,CColor> m_blueSatMeasureArray;
	CArray<CColor,CColor> m_yellowSatMeasureArray;
	CArray<CColor,CColor> m_cyanSatMeasureArray;
	CArray<CColor,CColor> m_magentaSatMeasureArray;
	CArray<CColor,CColor> m_cc24SatMeasureArray;
	CArray<CColor,CColor> m_cc24SatMeasureArray_master;
	std::vector<CSatLevelSet> m_satLevelStore;	// all measured stimulus levels (active mirrored in m_*SatMeasureArray)
	double m_activeSatLevel;	// signal-domain amplitude the bound sweeps were measured at
	std::vector<CUserPatchSet> m_userPatchSets;	// document-owned user patch set collection (alphabetical)
	int m_activeUserSet;	// index into m_userPatchSets whose measures occupy the USER band (-1 = none)
	// Display profile capture (serialized as version 20, block written only when data exists)
	CArray<CColor,CColor> m_profileMeasureArray;	// dense RGB-cube characterization, generation order
	std::vector<CColor> m_profileDriftAnchors;		// white drift anchors, capture order
	std::vector<int> m_profileDriftAnchorIdx;		// patch index each anchor was measured before
	int m_profileCubeSize;							// N of the N^3 grid (0 = no profile captured)
	BOOL m_profileGrayExtras;						// extra gray-axis / near-black samples appended
	BOOL m_profileDriftComp;						// drift compensation was applied during capture
	double m_profileCaptureSeconds;					// wall-clock duration of the capture
	std::vector<ColorRGBDisplay> m_profileGenCache;	// GetProfilePatchRGB cache (not serialized)
	int m_profileGenCacheKey;						// cubeSize*2+grayExtras the cache was built for
	int m_profileGeneration;						// bumped on every write to m_profileMeasureArray (not serialized)
	CString m_infoStr;
	// The sweeps-active text (GetCCStr). A write that can change which sets hold
	// a reading and does not rebuild it (SetCC24SatShown, the single-slot
	// re-measure) raises m_bCCStrStale instead; GetGeneratedInfoString, its only
	// reader, rebuilds it then: a Delete costs one rebuild, not one per slot
	// cleared; a paste one per pasted cell, whose edit refreshes the Summary pane.
	mutable CString m_CCStr;
	mutable volatile BOOL m_bCCStrStale;
public:
	BOOL	m_bIREScaleMode;
	BOOL	m_binMeasure;
	// TRUE from the start of a color checker sweep (MeasureCC24SatScale, and
	// the last leg of MeasureAllSaturationScales, which is one) until
	// SweepActiveGuard ends it: the sweep has wiped the live array
	// m_cc24SatMeasureArray and fills it patch by patch, and GetCC24Sat shows it
	// while m_binMeasure is up. Only the two together say the live readings are
	// this run's (the other sweeps raise m_binMeasure too, with the live array
	// left as it was; MeasureAllSaturationScales wipes it at its start but reads
	// the color checker only in its last leg, and never with bPrimaryOnly).
	BOOL	m_bCCSweepLive;
	// What the CIE chart shows of the series a running sweep measures
	// (libHCFR/SweepShownRule.h): the series it has started and the slots it
	// has written with a passed reading in this run. The sweeps record it
	// (BeginSeries where a series starts, NoteWritten beside each live-array
	// write); SweepActiveGuard resets it when a sweep starts and on every exit,
	// so outside a sweep nothing is filtered. Written only by the sweeps and the
	// guard; the chart reads it through the two functions below.
	SweepShownRule::State	m_sweepShown;
	// Whether the CIE chart draws slot 'slot' of 'series' (a SweepShownRule
	// series): always outside a sweep (m_binMeasure off).
	bool SweepSlotShown ( int series, int slot ) const { return m_sweepShown.SlotShown ( m_binMeasure != FALSE, series, slot ); }
	// Changes each time a sweep starts a series: a chart rendered before it
	// still shows that series' previous readings.
	unsigned int SweepShownGeneration () const { return m_sweepShown.Generation (); }
	volatile BOOL	m_bAbortSweep;
	BOOL	bDisplayRT;
	UINT	m_bpreV10;
	UINT	m_NearWhiteClipCol;
	UINT	m_NMeasurements;

	// Internal data used by background measures threads (not serialized)
public:
	HANDLE					m_hThread;
	HANDLE					m_hEventRun;
	HANDLE					m_hEventDone;
	BOOL					m_bTerminateThread;
	BOOL					m_bErrorOccurred;
	int						m_nBkMeasureStepCount;
	int						m_nBkMeasureStep;
	ColorRGBDisplay			m_clrToMeasure;
	CSensor *				m_pBkMeasureSensor;
	CArray<CColor,int> *	m_pBkMeasuredColor;
	int						m_nbMaxMeasurements;

public:
	CMeasure();
	virtual ~CMeasure();

	virtual void Serialize(CArchive& archive); 

	void StartLuxMeasure ();
	UINT GetLuxMeasure ( double * pValue ); 

	void Copy(CMeasure * p,UINT nId);
	BOOL MeasureGrayScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureCC24(CSensor *pSensor, CGenerator *pGenerator);
	BOOL MeasureGrayScaleAndColors(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	CColor GetGray(int i) const;
	void SetGray(int i,const CColor & aColor) {m_grayMeasureArray[i]=aColor; m_isModified=TRUE;} 
	int GetGrayScaleSize() const { return m_grayMeasureArray.GetSize(); }
	void SetGrayScaleSize(int steps);
	void SetGrayScaleLevels(const double * pLevels, int count);	// install explicit (possibly non-uniform) IRE levels
	// is16_235 is REQUIRED - see the note on ArrayIndexToGrayLevel in Color.h.
	double GetGrayPercent(int index, bool bUseRoundDown, bool b10bit, bool is16_235) const;	// IRE % for a gray index
	// An EXISTING gray, near-black or near-white reading's level, by index, for
	// every place that describes one (THE RULE in libHCFR/Color.cpp): reading i of
	// the series at its stamped drive, else slot i on the current grid. These own
	// the pairing of index i with its reading and its slot; the grid flags are
	// the current config's, as every describing site passed them.
	GraySeriesView GetGraySeriesView(GraySeries series) const;
	bool GetGrayReadingDrive(GraySeries series, int index, double * pProp) const;	// FALSE: no stamped gray drive
	double GetGrayReadingLevel(GraySeries series, int index) const;	// percent
	double GetGrayReadingProp(GraySeries series, int index) const;	// 0..1
	// The gray graphs' readings (libHCFR GrayRamp.h): the gray sweep when it
	// holds a reading (GraySweepHoldsReading), else the active patch list's
	// grays when one is measured, else the sweep. The list is this document's
	// active set, classified from its own rows, whatever the CC mode is, read
	// as GetShownUserBand says (during a run of the list, this run's readings
	// so far; BuildShownListGrayRamp for the white).
	GrayRamp GetGrayGraphRamp() const;
	// Whether the gray sweep holds a reading: a valid slot that is neither a
	// constructor placeholder nor the black override's synthetic black (the
	// S_GRAY test of SweepOverwritesData).
	bool GraySweepHoldsReading() const;
	// The ramp's white and black. For the sweep exactly GetGrayScaleWhite /
	// GetGrayScaleBlack / HoldsGrayScaleBlack. For a list: its 100% gray when
	// usable, else the on/off white when it holds a reading, else noDataColor
	// (no white: the white-normalized traces are not drawn); the user's black
	// when the override is in effect, else its 0% gray, else GetGrayScaleBlack.
	CColor GetGrayGraphWhite(const GrayRamp & ramp) const;
	CColor GetGrayGraphBlack(const GrayRamp & ramp) const;
	bool HoldsGrayGraphBlack(const GrayRamp & ramp) const;
	// The gray top the near charts take as their white (NearChartWhite): for
	// the sweep its last slot unless that is the rawless placeholder, for a
	// list its usable 100% gray; else noDataColor.
	CColor GetGrayGraphTop(const GrayRamp & ramp) const;
	// The active patch set's rows and readings (the USER band of the master
	// array, slot i paired with row i), as the list graphs take them. FALSE
	// when the document has no active set with rows and a band.
	bool GetActiveUserBand(const CsvPatchRow ** pRows, int * pRowCount, const CColor ** pReadings, int * pReadingCount) const;
	// The active set's rows and the readings the views built from its measured
	// rows read: the gray graphs and the Summary's white and black lines
	// (GetGrayGraphRamp), and the primaries and secondaries shown from the list
	// (GetListPrimarySet, behind GetShownPrimary / GetShownSecondary /
	// GetShownPrimaryChoice). The one place that picks them (libHCFR
	// ChooseListReadings): while a run of the list is in progress
	// (UserListRunReadings) this run's live readings so far - a row the run has
	// not read has none - else the stored band. *pStored / *pStoredCount: the
	// stored band (GetActiveUserBand) either way. FALSE exactly when
	// GetActiveUserBand is.
	bool GetShownUserBand(const CsvPatchRow ** pRows, int * pRowCount, ListReadings * pShown, const CColor ** pStored, int * pStoredCount) const;
	// Whether a run of the active user list is in progress, so GetShownUserBand
	// gives its live readings (UserListRunReadings).
	bool UserListRunInProgress() const;
	// What the CIE chart draws of the shown primaries and secondaries (libHCFR
	// ShownPrimaryState): GetShownPrimaryChoice's keys, GetShownPrimary /
	// GetShownSecondary and GetShownPrimaryWhiteSource.
	ShownPrimaryState GetShownPrimaryState() const;
	// The primaries and secondaries the display views show (libHCFR
	// PrimarySet.h, ChoosePrimarySetShown), per group: the dedicated
	// measurement (GetPrimary / GetSecondary, returned unchanged) when it holds
	// a reading; else, when HCFR's own primaries run drives pure channels, the
	// active patch list's readings at the run's level (100%, or HDR10's
	// 50.22831%) when it has one in the group, else under HDR10 its 100%
	// readings, shown without references (no dE); else the dedicated
	// measurement. i is 0..2 (red, green, blue / yellow, cyan, magenta). A color
	// the chosen list lacks is noDataColor. GetPrimary / GetSecondary are not
	// affected: calibration, exports and the accuracy test read those.
	CColor GetShownPrimary(int i) const;
	CColor GetShownSecondary(int i) const;
	// The choice behind the shown group (bSecondaries: Y,C,M), including whether
	// the references (a dE) apply to it; pSet, when not NULL, receives the list
	// entries the choice reads (empty for the dedicated measurement).
	PrimarySetChoice GetShownPrimaryChoice(bool bSecondaries, ListPrimarySet * pSet) const;
	// The white the shown primaries and secondaries are judged against: the one
	// rule (libHCFR ChooseShownPrimaryWhite) the primaries page, the RGB levels
	// widget and the CIE chart (markers, hover, the a*b* coverage figure) all
	// take. With the prime white measured, or no group shown from the active
	// patch list: SHOWN_WHITE_CALLER, each caller's own white. Otherwise the
	// list's gray at the level HCFR's primaries run measures its white at
	// (PrimeWhiteIRELevel: 100%, 50.22831% under HDR10; BuildListWhiteAtLevel);
	// else, when that level is 100%, the gray scale's measured 100% (its top slot
	// with a finite Y above 0 that is not the constructor's placeholder:
	// GrayScaleWhite with IsConstructorPlaceholder and no fallback), else a
	// measured on/off white (flagged measured, HoldsReading, GrayRampWhiteUsable:
	// the test GetGrayGraphWhite applies); else SHOWN_WHITE_NONE (the groups
	// shown from the list then get no dE). *pWhite receives the white for the
	// three choices that name one (ShownWhiteIsChosen) and is untouched otherwise.
	// While a run of the list is in progress the list's white is the one
	// GetListPointWhiteSource takes (this run's once it holds one, else the
	// stored one), with the groups read from this run's readings
	// (GetShownUserBand).
	ShownWhiteSource GetShownPrimaryWhiteSource(CColor * pWhite) const;
	// GetShownPrimaryWhiteSource's white when it names one (TRUE), else FALSE.
	bool GetShownPrimaryChosenWhite(CColor * pWhite) const;
	// That white, else exactly callerWhite - the white and fallback chain each
	// caller has always used.
	CColor GetShownPrimaryWhite(const CColor & callerWhite) const;
	// The white the active user patch list's OWN points are judged against
	// (libHCFR ChooseListPointWhite): the patch-list page of the main grid
	// (display mode 11 with m_CCMode == USER), its dE average, the CIE chart's
	// list-point markers, the RGB levels widget and the selected-color pane for
	// a list column. The shown primaries' rule, with the list's points always
	// shown from the list, read from the same facts as
	// GetShownPrimaryWhiteSource, so a reading judged as a list point and as a
	// PRIMARY marker meets the same white. SHOWN_WHITE_CALLER (each view's own
	// white chain, unchanged) with the prime white measured, outside the user
	// set (another color checker set, or no active user band) and under HDTVa /
	// HDTVb. *pWhite as GetShownPrimaryWhiteSource.
	// While a run of the user list is in progress (UserListRunReadings) the
	// list's white is the one of this run's live readings - the ones the
	// patch-list page and the CIE chart show - as soon as they hold one, else
	// the stored readings' (the previous run's), else the fallbacks above
	// (libHCFR BuildListPointWhite). Outside a run: the stored readings only.
	ShownWhiteSource GetListPointWhiteSource(CColor * pWhite) const;
	// The color checker dE normalisation (GetColorDENorm(11)) for the points of
	// the set shown, judged against the list point white: GetListPointWhiteSource
	// through libHCFR ListPointDEWhiteY. SHOWN_WHITE_CALLER (every built-in set,
	// the prime white measured): exactly GetColorDENorm(11). A chosen white:
	// GetColorDENorm(11) with that white in place of GetColorDEWhiteY. No white
	// (SHOWN_WHITE_NONE): FALSE, *pNorm untouched, and the points have no dE.
	bool GetListPointDENorm(ColorDENorm * pNorm) const;
	bool PrimariesHoldReading() const;	// a valid dedicated primary (the S_PRIMARIES test of SweepOverwritesData)
	bool SecondariesHoldReading() const;	// the same for the secondaries
	ListPrimarySet GetListPrimarySet() const;	// the active set's, empty without one
	ListPrimarySet GetListPrimarySetAtLevel(double level) const;	// the same, rows at level (BuildListPrimarySetAtLevel)
	int GetGrayScalePreset() const;	// matching preset index, or -1 (custom)
	bool GrayScaleLevelsDiffer(const double * pLevels, int count) const;	// SetGrayScaleLevels with these would purge the gray readings
	void SetIREScaleMode(BOOL bIRE);
	CColor lastColor, previousColor;
	CColor m_userBlack;
	BOOL m_bOverRideBlack;

	BOOL MeasureNearBlackScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	CColor GetNearBlack(int i) const;
	void SetNearBlack(int i,const CColor & aColor) {m_nearBlackMeasureArray[i]=aColor; m_isModified=TRUE;} 
	int GetNearBlackScaleSize() const { return m_nearBlackMeasureArray.GetSize(); }
	void SetNearBlackScaleSize(int steps);

	BOOL MeasureNearWhiteScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	CColor GetNearWhite(int i) const;
	void SetNearWhite(int i,const CColor & aColor) {m_nearWhiteMeasureArray[i]=aColor; m_isModified=TRUE;} 
	int GetNearWhiteScaleSize() const { return m_nearWhiteMeasureArray.GetSize(); }
	void SetNearWhiteScaleSize(int steps);

	BOOL MeasureRedSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureGreenSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureBlueSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureYellowSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureCyanSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureMagentaSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureCC24SatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	BOOL MeasureDisplayProfile(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc, int cubeN, BOOL bGrayExtras, BOOL bDriftComp);
	BOOL MeasureAllSaturationScales(CSensor *pSensor, CGenerator *pGenerator,BOOL bPrimaryOnly, CDataSetDoc *pDoc);
	BOOL MeasurePrimarySecondarySaturationScales(CSensor *pSensor, CGenerator *pGenerator,BOOL bPrimaryOnly, CDataSetDoc *pDoc);
	int GetSaturationSize() const { return m_redSatMeasureArray.GetSize(); }
	int GetCC24MasterSaturationSize() const { return m_cc24SatMeasureArray_master.GetSize(); }
	void SetSaturationSize(int steps);
	CColor GetRedSat(int i) const;
	void SetRedSat(int i,const CColor & aColor) {m_redSatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	CColor GetGreenSat(int i) const;
	void SetGreenSat(int i,const CColor & aColor) {m_greenSatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	CColor GetBlueSat(int i) const;
	void SetBlueSat(int i,const CColor & aColor) {m_blueSatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	CColor GetYellowSat(int i) const;
	void SetYellowSat(int i,const CColor & aColor) {m_yellowSatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	CColor GetCyanSat(int i) const;
	void SetCyanSat(int i,const CColor & aColor) {m_cyanSatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	CColor GetMagentaSat(int i) const;
	void SetMagentaSat(int i,const CColor & aColor) {m_magentaSatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	CColor GetCC24Sat(int i);
	void SetCC24Sat(int i,const CColor & aColor) {m_cc24SatMeasureArray[i]=aColor; m_isModified=TRUE; } 
	// Writes the reading the color checker page shows for slot i of the active
	// set: the live array (what GetCC24Sat reads during a run and for a pre-3.3.0
	// file) and the set's band of the master (what it reads otherwise; the USER
	// band is harvested into the active patch set on a switch and on save). Both,
	// as the single-slot re-measure does, so the write holds whichever GetCC24Sat
	// reads. SetCC24Sat alone writes the live array only.
	void SetCC24SatShown(int i,const CColor & aColor);
	CColor GetCC24MasterSat(int i) const;
	void SetCC24MasterSat(int i,const CColor & aColor) {m_cc24SatMeasureArray_master[i]=aColor; m_isModified=TRUE; }
	CString GetCCStr() const;
	// Publish an aborted color-checker sweep's partial live data to the
	// per-set master array (the post-sweep read source); see Measure.cpp.
	// kept: the slots the sweep kept (FailedReadingRule.h), left out of both.
	BOOL SalvageCC24SatPartial(BOOL bUseLuxValues, const CArray<double,int> & measuredLux, const FailedReadingRule::KeptSlots * kept = NULL);

	// User patch set collection (multi-set picker). The active set's measures
	// live in the USER band of the master array while active; they are
	// harvested back into the set on switch and on save.
	int GetUserPatchSetCount() const { return (int)m_userPatchSets.size(); }
	int GetActiveUserPatchSetIndex() const { return m_activeUserSet; }
	CUserPatchSet * GetUserPatchSet(int idx);
	CUserPatchSet * GetActiveUserPatchSet();
	int AddUserPatchSet(const CUserPatchSet & set);	// alphabetical insert; returns the index; keeps m_activeUserSet pointing at the same set
	void ActivateUserPatchSet(int idx);				// harvest band -> outgoing set, load incoming set -> band + working array
	void SyncActiveUserPatchSetFromBand();			// harvest band -> active set (no-op when none active)
	void MigrateLegacyUserBand();					// wrap USER-band measures that belong to no set into one set (load + first-add safety)
	void RelabelLoadedReadings();					// recompute every CC reading's in-memory patch label after a load (PatchLabel.h)
	// Trailer bytes the document would need with `set` added (replaceIdx < 0)
	// or in place of set replaceIdx, once every unmeasured row of `set` holds
	// a reading; see Measure.cpp.
	ULONGLONG ProjectedUserPatchSetTrailerBytes(const CUserPatchSet & set, int replaceIdx);

	// Display profile capture
	CColor GetProfileMeasure(int i) const;
	int GetProfileMeasureSize() const { return m_profileMeasureArray.GetSize(); }
	// Changes whenever the cube's contents do (capture, drift rescale, load, copy,
	// clear), so a consumer caching a derivative of the cube can key on it
	// instead of guessing from a proxy value.
	int GetProfileGeneration() const { return m_profileGeneration; }
	BOOL HasProfileMeasures() const { return m_profileCubeSize > 0 && m_profileMeasureArray.GetSize() > 0; }
	int GetProfileCubeSize() const { return m_profileCubeSize; }
	BOOL GetProfileGrayExtras() const { return m_profileGrayExtras; }
	BOOL GetProfileDriftComp() const { return m_profileDriftComp; }
	double GetProfileCaptureSeconds() const { return m_profileCaptureSeconds; }
	int GetProfileDriftAnchorCount() const { return (int)m_profileDriftAnchors.size(); }
	CColor GetProfileDriftAnchor(int i) const { return m_profileDriftAnchors[i]; }
	int GetProfileDriftAnchorIndex(int i) const { return m_profileDriftAnchorIdx[i]; }
	void ClearProfileMeasures();
	ColorRGBDisplay GetProfilePatchRGB(int i);		// patch stimulus, regenerated from metadata (cached)
	void GetRefProfileSat(int i, CColor & ccRef);	// theoretical reference for patch i (grid conventions)
	// Breakdown of a profile patch's error, filled on request beside the dE itself:
	// the unsigned lightness/chroma/hue magnitudes the active m_dE_form weights.
	struct ProfileDEParts
	{
		double dL, dC, dH;
		ProfileDEParts() : dL(0.0), dC(0.0), dH(0.0) {}
	};
	// dE for profile patch i, matching the measures grid (SDR + PQ HDR); -1 to skip.
	// The breakdown lives here rather than in the pane so the white selection and
	// the PQ absolute-nits bridge keep ONE definition; pass NULL to skip its cost.
	double ComputeProfileDEEx(const CColor & measured, int i, ProfileDEParts * pParts);
	double ComputeProfileDE(const CColor & measured, int i) { return ComputeProfileDEEx( measured, i, NULL ); }
	double GetColorDEWhiteY(bool bSpecial, bool bCC, bool bMasciorCC) const;	// the white the grid normalises sat/CC dE by (measured, NOT the theoretical tmWhite)
	// whiteYOverride > 0 takes the place of GetColorDEWhiteY as the white (the
	// list point white, GetListPointDENorm); otherwise exactly as before.
	ColorDENorm GetColorDENorm(int displayMode, double whiteYOverride = 0.0) const;	// the whole sat/CC dE normalisation, shared by every consumer
	PrimaryDENorm GetPrimaryDENorm(double yPrimeWhite, int nCol) const;	// the primaries page's dE normalisation; nCol 1..8, 7 = white
	// The same on a given video grid (the diffuse white is evaluated there), and
	// for ONE stored reading of column nCol on the grid its reference uses
	// (PrimaryColumnGrid). The form above is the current setting.
	PrimaryDENorm GetPrimaryDENormOnGrid(double yPrimeWhite, int nCol, bool b10bit, bool is16_235) const;
	PrimaryDENorm GetPrimaryDENorm(double yPrimeWhite, int nCol, const CColor & reading) const;
	// GetHDRRefScale on the grid of ONE stored reading of column nCol
	// (PrimaryColumnGrid): the scale its primaries reference carries, and the
	// one dE ITP's white-free spend pairs with it.
	double GetPrimaryHDRRefScale(int nCol, const CColor & reading) const;
	// The primaries page's dE of ONE reading of column nCol (1..6) against its
	// reference, from the prime white yPrimeWhite: GetPrimaryDENorm and
	// GetPrimaryHDRRefScale for that reading, dE ITP's white-free spend, the
	// configured formula.
	double GetPrimaryReadingDE(int nCol, const CColor & reading, const CColor & ref, double yPrimeWhite, bool itpWhiteFree, const CColorReference & bRef) const;
	// GetPrimaryDENorm's test: the primaries of this standard (or the white
	// column, nCol 7) are judged against the diffuse white in PQ.
	bool IsPrimaryDiffuseAnchored(int nCol) const;
	// Whether a dE site shows its figure: always for formulas 0-6; for dE ITP
	// (formula 7) only when the site's reference is an established target in
	// cd/m2 (DEItpReferenceKnown, DeltaEITP.h). kind is a DEItpRefKind; nCol
	// the primaries page column (1..8, 7 = white) for DEITP_REF_PRIMARY.
	// manualConvention: the site spends a manual-generator (DVD) normalisation
	// when the generator is the manual one (the measures grid, the RGB levels
	// pane, the exports, GetPrimaryDENorm); false for the unified ColorDENorm
	// consumers (the 3D viewer's saturation and color checker points).
	bool IsDEFigureShown(int kind, int nCol, bool manualConvention) const;
	// dE ITP in PQ HDR10 with an established reference that is not entered
	// relative to a white (DEItpWhiteFree, DeltaEITP.h): the figure needs no
	// measured white, is shown without one, and spends the whites
	// DEItpSpendWhites gives for GetHDRRefScale(). Same arguments as above.
	bool IsDEWhiteFree(int kind, int nCol, bool manualConvention) const;
	// The measures grid's sat/CC dE normalization for column nCol (1-based) of
	// page displayMode (5..10 saturation, 11 color checker): GetColorDENorm
	// exactly, except the manual generator in PQ, where it is GetItemText's
	// legacy branch (reference at 105.95640, x 100 for a Mascior set; the 0.50-
	// code white normalizing the white) that GetColorDENorm does not model.
	ColorDENorm GetGridColorDENorm(int displayMode, int nCol, double whiteYOverride = 0.0) const;
	// The grid's dE figure for one reading, page by page (GridDEFigure): the
	// gray scale page's column i + 1 (gammaOffset: the offset UpdateGrid's
	// ComputeGammaAndOffset ( .., 1, 1, gray size, false ) gives), the primaries
	// page's column j + 1 (0..5, the shown primaries and secondaries), saturation
	// hue (0..5 = R, G, B, Y, C, M) step i, and the color checker / patch-list
	// page's column i + 1. Each reads the reading and its reference as the grid
	// does and spends the whites the grid spends, dE ITP's white-free spend and
	// shown rule included.
	GridDEFigure GetGrayPageDE(int i, double gammaOffset) const;
	GridDEFigure GetPrimaryPageDE(int j) const;
	GridDEFigure GetSatPageDE(int hue, int i) const;
	// The color checker page's column-independent part (GridColorPageContext)
	// is asked for once per pass and handed to each point's call.
	GridColorPageContext GetColorCheckerPageDEContext() const;
	GridDEFigure GetColorCheckerPageDE(int i, const GridColorPageContext & ctx);	// not const: GetCC24Sat is not
	// The free-measures page's column i + 1 (0 .. GetMeasurementsSize () - 1;
	// gammaOffset as for GetGrayPageDE): its set-up (FreeMeasurePageSetup),
	// which UpdateGrid's case 2 builds the column from, and its dE figure.
	FreeMeasurePageSetup GetFreeMeasurePageSetup(int i, double gammaOffset) const;
	GridDEFigure GetFreeMeasurePageDE(int i, double gammaOffset) const;
	// The grid's luminance rows (GridLumaRows) for a reading of a color page:
	// displayMode 1 (nCol 1..7, 7 = the white column), 5..10, 11; refLuma the
	// reference's luminance as the page reads it before its HDR10 scale
	// (GetRefPrimary / GetRefSecondary, 1.0 for the white column; GetRefSat;
	// GetRefCC24Sat). The page's white, its HDR10 substitution, the list point
	// white and the rows the page blanks are the grid's.
	GridLumaRows GetGridColorLumaRows(int displayMode, int nCol, const CColor & reading, double refLuma) const;
	// The same from the page's part asked for once (GetGridLumaPage). On the
	// primaries page (displayMode 1) a reading given as pReading places the
	// PQ diffuse white on the grid its reference uses (PrimaryColumnGrid);
	// with none, the current setting.
	GridLumaPage GetGridLumaPage(int displayMode, int nCol, const CColor * pReading = NULL) const;
	GridLumaRows GetGridColorLumaRows(const GridLumaPage & page, int displayMode, int nCol, const CColor & reading, double refLuma) const;
	// The gray pages' "Y target" row: displayMode 0, 3 (near black), 4 (near
	// white), column nCol; gammaOffset the offset UpdateGrid's
	// ComputeGammaAndOffset ( .., 1, 1, gray size, false ) gives.
	GridLumaRows GetGridGrayLumaRow(int displayMode, int nCol, double gammaOffset) const;
	// Live profile-capture state (not serialized): the profiling pane pauses/observes through these
	volatile BOOL m_bProfilePause;
	// The capture is in its reference prologue (grayscale + primaries/secondaries/
	// white, see MeasureDisplayProfile), not on a cube patch: m_currentIndex is
	// still 0, so the pane shows these instead of patch 0.
	volatile BOOL m_bProfileMeasuringRefs;
	int m_profileRefIndex, m_profileRefCount;	// progress through the prologue
	// The stimulus on screen during a capture (percent): prologue patch, cube patch
	// after any container remap, or drift anchor. The pane's swatch and the
	// test-color preview (CTargetWnd) show it; in Window mode the GDI generator
	// paints the patch into that window itself.
	ColorRGBDisplay m_profileShownRGB;
	// TRUE from the start of a capture -- before the reference prologue -- until
	// the closing drift anchor has rescaled the last segment. The array is written
	// in place throughout, so nothing derived from it is final before this drops
	// (m_binMeasure cannot say this: it is raised by every sweep, including ones
	// that leave the cube alone). CTargetWnd's test-window branch relies on it
	// being up through the prologue, so do not raise it later.
	BOOL m_bProfileCapturing;
	double m_profileCurrentDrift;	// last anchor's drift factor minus 1.0

protected:
	// GetShownPrimaryWhiteSource (bListPoints false, anyGroupFromList from the
	// shown groups) and GetListPointWhiteSource (bListPoints true): the facts
	// read once, the choice ChooseShownPrimaryWhite / ChooseListPointWhite.
	ShownWhiteSource ResolveShownWhite(bool bListPoints, bool anyGroupFromList, CColor * pWhite) const;
	// The live readings of a run of the active user list in progress (a color
	// checker sweep on the USER set, m_bCCSweepLive with m_binMeasure): the
	// live array, slot i paired with row i of the set as in the stored band.
	// FALSE outside such a run.
	bool UserListRunReadings(const CColor ** pReadings, int * pReadingCount) const;
	bool MeasureProfileDriftAnchor(CAsyncMeasurer & am, CSensor * pSensor, CGenerator * pGenerator, CDataSetDoc * pDoc, int patchIdx, double & firstAnchorY, double & prevFactor, int & prevIdx, BOOL bIgnoreAbort = FALSE);
	void ApplyProfileDriftSegment(int fromIdx, int toIdx, double fFrom, double fTo);
public:

	// Multi-level saturation store (see CSatLevelSet above)
	double GetActiveSatLevel() const { return m_activeSatLevel; }
	void StoreActiveSatLevel();	// mirror the bound m_*SatMeasureArray sweeps into the store
	BOOL BindSatLevel(double level);	// store the active sweeps, then load (or create empty) 'level'
	int GetSatLevelCount();	// syncs the active entry first
	double GetSatLevelAt(int idx);
	const CSatLevelSet & GetSatLevelSet(int idx);

	BOOL MeasurePrimaries(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	CColor GetPrimary(int i) const;
	CColor GetRedPrimary() const;
	CColor GetGreenPrimary() const;
	CColor GetBluePrimary() const;
	void SetRedPrimary(const CColor & aColor) { m_primariesArray[0]=aColor; m_isModified=TRUE; }
	void SetGreenPrimary(const CColor & aColor) { m_primariesArray[1]=aColor; m_isModified=TRUE; }
	void SetBluePrimary(const CColor & aColor) { m_primariesArray[2]=aColor; m_isModified=TRUE; }
	void SetPrimary(int i, const CColor & aColor) { m_primariesArray[i] = aColor; m_isModified=TRUE; }
 
	BOOL MeasureSecondaries(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc);
	CColor GetSecondary(int i) const;
	CColor GetYellowSecondary() const;
	CColor GetCyanSecondary() const;
	CColor GetMagentaSecondary() const;
	void SetYellowSecondary(const CColor & aColor) { m_secondariesArray[0]=aColor; m_isModified=TRUE; }
	void SetCyanSecondary(const CColor & aColor) { m_secondariesArray[1]=aColor; m_isModified=TRUE; }
	void SetMagentaSecondary(const CColor & aColor) { m_secondariesArray[2]=aColor; m_isModified=TRUE; }
	void SetSecondary(int i, const CColor & aColor) { m_secondariesArray[i] = aColor; m_isModified=TRUE; }

	CColor GetAnsiBlack() const;
	CColor GetAnsiWhite() const;
	void SetAnsiBlack(const CColor & aColor) { m_AnsiBlack=aColor; m_isModified=TRUE; }
	void SetAnsiWhite(const CColor & aColor) { m_AnsiWhite=aColor; m_isModified=TRUE; }

	CColor GetOnOffBlack() const;
	CColor GetOnOffWhite() const;
	// The gray scale's 100% white: its measured top reading, else the on/off
	// white (libHCFR GrayScaleWhite). Every reader that means "100% white"
	// uses this; the on/off white stays with the contrast measurement.
	CColor GetGrayScaleWhite() const;
	// The gray scale's 0% black: its measured 0% reading, else the on/off black
	// (libHCFR GrayScaleBlack). The on/off black stays with the contrast measurement.
	CColor GetGrayScaleBlack() const;
	CColor GetPrimeWhite() const; //white reference for pseudo-color spaces
	double GetHDRRefScale() const; //HDR-10 refs: 1=10000nits -> diffuse-white-relative
	double GetHDRRefScaleOnGrid(bool b10bit, bool is16_235) const; // the same, diffuse white on the given grid
	void SetOnOffBlack(const CColor & aColor) { m_OnOffBlack=aColor; m_isModified=TRUE; }
	void SetOnOffWhite(const CColor & aColor) { m_OnOffWhite=aColor; m_bOnOffWhiteMeasured=aColor.isValid(); m_isModified=TRUE; }
	void SetPrimeWhite(const CColor & aColor) { m_PrimeWhite=aColor; m_bPrimeWhiteMeasured=aColor.isValid(); m_isModified=TRUE; }
	BOOL IsPrimeWhiteMeasured() const { return m_bPrimeWhiteMeasured; }
	BOOL IsOnOffWhiteMeasured() const { return m_bOnOffWhiteMeasured; }
	static bool IsPlaceholderWhite(const CColor & c, bool bOnOff);	// the ctor's nominal white, by value (load-time flag recovery)
	static bool IsRawlessPlaceholder(const CColor & c, bool bBlack);	// the ctor's top-gray (bBlack false) or on/off-black placeholder: the walks neither recompute nor count it
	BOOL SweepOverwritesData(unsigned int sweep) const;	// would a sweep writing this SweepConfirmRule mask overwrite a reading (not a placeholder)

	BOOL MeasureContrast(CSensor *pSensor, CGenerator *pGenerator);
	double GetOnOffContrast ();
	double GetAnsiContrast ();
	double GetContrastMinLum ();
	double GetContrastMaxLum ();
	void DeleteContrast ();
	
	BOOL AddMeasurement(CSensor *pSensor, CGenerator *pGenerator, CGenerator::MeasureType MT, int isPrimary, int last_minCol, int m_d);
	CColor GetMeasurement(int i) const;
	void SetMeasurements(int i,const CColor & aColor) {m_measurementsArray[i]=aColor; m_isModified=TRUE; } 
	void AppendMeasurements(const CColor & aColor, int isPrimary, int last_minCol);
	int GetMeasurementsSize() const { return m_measurementsArray.GetSize(); }
	void SetMeasurementsSize(int size) { m_measurementsArray.SetSize(size); m_isModified=TRUE; }
	void DeleteMeasurements(int i,int count) { m_measurementsArray.RemoveAt(i,count); m_isModified=TRUE; }
	void InsertMeasurement(int i, CColor & aColor) { m_measurementsArray.InsertAt(i,aColor); m_isModified=TRUE; }
	void FreeMeasurementAppended(int isPrimary, int last_minCol);

	// The Summary: the user's text, then the generated lines
	// (GetGeneratedInfoString).
	CString GetInfoString() const;
	// What HCFR appends to the user's text: the color checker sweeps active
	// (m_CCStr) and the gray graphs' white and black (GetGrayGraphAnchorStr).
	CString GetGeneratedInfoString() const;
	// Two lines: the white and the black the gray graphs use right now
	// (GetGrayGraphWhite / GetGrayGraphBlack of GetGrayGraphRamp), each with
	// its luminance and where it comes from (SummarySources.h decides).
	CString GetGrayGraphAnchorStr() const;
	void SetInfoString(CString & aStr) { m_infoStr = aStr; } 

	CColor GetRefPrimary(int i) const;
	CColor GetRefSecondary(int i) const;
	// The reference of primary i (secondary i) for ONE stored reading, the one
	// the caller judges or draws: quantized on the grid that reading's stamp
	// proves (PrimaryReadingGrid), else on the current setting. The forms above,
	// with no reading, keep the current setting.
	CColor GetRefPrimary(int i, const CColor & reading) const;
	CColor GetRefSecondary(int i, const CColor & reading) const;
	// The grid for the reading of patch idx (0..5: R, G, B, Y, C, M; 6 the
	// white): ReadingReferenceGrid (StampReference.h), with the stimulus taken
	// as sent unquantized when it is exactly the primaries run's own patch
	// (BuildPrimarySecondaryColors).
	StampReferenceGridResult PrimaryReadingGrid(int idx, const CColor & reading) const;
	// The same by primaries page column (1..7, 7 the white); any other column
	// takes the current setting.
	StampReferenceGridResult PrimaryColumnGrid(int nCol, const CColor & reading) const;
	// The free-measures rule (StampReference.h, MatchFreeMeasureReading) for
	// one reading under the current settings: none when its stamp says it was
	// not displayed (FREE_STAMP_NOT_DISPLAYED); else the reference of its own
	// stimulus when it carries a real-drive stamp that gives one, else the
	// chromaticity match, else none. The measures grid, the RGB levels and
	// target panes and the 3D viewer all judge a free measure by this one
	// answer.
	FreeMeasureReference GetFreeMeasureReference ( const CColor & aReading ) const;
	CColor GetRefSat(int i, double sat_percent, bool special, double stimLevel = -1.0) const;	// stimLevel < 0 => active level
	void GetRefCC24Sat(int i, CColor &color) const;
	// The references above on an explicit video code grid (b10, lim). The public
	// forms resolve the grid: GetRefSat, GetRefCC24Sat and GetRefProfileSat from
	// the stamp of the stored reading their arguments name (ReadingReferenceGrid,
	// StampReference.h); GetRefPrimary and GetRefSecondary from the reading the
	// caller passes, and from the current setting when it passes none.
	CColor GetRefSatOnGrid(int i, double sat_ratio, bool special, double stimLevel, bool b10, bool lim) const;
	CColor GetRefPrimaryOnGrid(int i, bool b10, bool lim) const;
	CColor GetRefSecondaryOnGrid(int i, bool b10, bool lim) const;
	// The stored reading a reference call names, NULL for none.
	// SatRatioReading: slot j of hue's sweep at stimLevel when sat_ratio is
	// exactly j / ( GetSaturationSize() - 1 ) - the active level's live array,
	// another level's store entry. CC24ShownReading: the reading GetCC24Sat
	// shows for slot i.
	const CColor * SatRatioReading(int hue, double sat_ratio, double stimLevel) const;
	const CColor * CC24ShownReading(int i) const;

	BOOL IsModified() { return m_isModified; }
	void AbortMeasure() { m_bAbortSweep = TRUE; }

    // deltaMatrix is composed onto already-corrected values for legacy measurements
    // that predate raw-value capture (no HasRawXYZValue()); fullMatrix is applied
    // directly to the stored raw value for measurements that have one. The two
    // must be equivalent ways of expressing "what the sensor's correction should
    // now be" - deltaMatrix = fullMatrix * inverse(previousFullMatrix).
    // bComposeLegacy says whether a measurement WITHOUT a raw value embodies that
    // previous full matrix - true after any single-matrix method, false when the
    // sensor was on Bodner: its single matrix is identity and the raw-less values
    // still carry whatever matrix corrected them before Bodner skipped them, so
    // composing the delta would stack the new matrix onto the old one. They are
    // then left alone and counted; the count is returned (0 when composing).
    // No default: the answer is the sensor's RawlessReadings().ComposeOntoRawless()
    // (RawlessReadingsState, Color.h), and a caller that forgot it composed onto
    // readings the state marks stranded.
    int ApplySensorAdjustmentMatrix(const Matrix & deltaMatrix, const Matrix & fullMatrix, bool bComposeLegacy);
    // Recalibrates every stored measurement under Bodner's per-sub-gamut method.
    // Returns the count of measurements that had no stored raw value (predating
    // raw-value capture) and so could not be recalibrated.
    int ApplySensorBodnerRecalibration(const Matrix rawMatrix[3], const Matrix calMatrix[3]);

	BOOL WaitForDynamicIris ( BOOL bIgnoreEscape = FALSE, CDataSetDoc *pDoc = NULL );
	BOOL CheckBlackOverride (  );
	int GetProfileRefReadCount () const;	// reads in a capture's reference prologue
	void BuildPrimarySecondaryColors ( CGenerator * pGenerator, ColorRGBDisplay GenColors [ 8 ] );	// R,G,B,Y,C,M,white,black as the sweeps drive them
	void UpdateViews ( CDataSetDoc *pDoc = NULL, int Sequence = 0 );
	void UpdateTstWnd ( CDataSetDoc *pDoc, int Sequence );
	int m_currentIndex, m_currentSequence, displaymode;

	HANDLE InitBackgroundMeasures ( CSensor *pSensor, int nSteps );
	BOOL BackgroundMeasureColor ( int nCurStep, const ColorRGBDisplay& aRGBValue );
	void CancelBackgroundMeasures ();
	BOOL ValidateBackgroundGrayScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundNearBlack ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundNearWhite ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundPrimaries ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundSecondaries ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundRedSatScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundGreenSatScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundBlueSatScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundYellowSatScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundCyanSatScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundMagentaSatScale ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundCC24SatScale ( BOOL bUseLuxValues, double * pLuxValues );
	// Stamp label provenance (patch#/name/srcBits/srcRange) onto a measured CC
	// patch. File-backed sets only (no-op for the inline GCD/MCD/... modes);
	// slotIndex is the m_cc24SatMeasureArray slot and doubles as sequenceIndex.
	void StampCCProvenance ( CColor & c, int slotIndex );
	// What the document holds in a slot a sweep is about to fill: the reading
	// a failed patch leaves there (FailedReadingRule.h). PreviousReading: the
	// slot, or noDataColor when it holds a constructor placeholder (top gray
	// white, on/off white or black), which no meter measured. SatSlotReading:
	// slot of the hue-th saturation array. CC24MasterSlotReading: slot of the
	// active color-checker set, from the master array, since the sweep wipes the
	// live one when it starts. MeasuredPrimeWhite: the prime white, or noDataColor
	// when none was measured (the constructor's placeholder white passes isValid()).
	const CColor & PreviousReading ( const CColor & slot ) const;
	// A nominal value the constructor pre-loads, not a reading: the rawless top
	// gray / prime white placeholder, the rawless on/off white placeholder, the
	// on/off black placeholder (IsPlaceholderWhite, IsRawlessPlaceholder).
	static bool IsConstructorPlaceholder ( const CColor & c );
	// A reading a target or a fit may take: valid, and not a placeholder
	// (FailedReadingRule.h).
	static bool HoldsReading ( const CColor & c ) { return FailedReadingRule::HoldsReading ( c, IsConstructorPlaceholder ); }
	// Whether the gray scale's black is the user's override (the document's
	// recorded decision, m_bOverRideBlack): GetGrayScaleBlack returns it then.
	bool GrayScaleBlackIsOverride () const { return m_bOverRideBlack && m_userBlack.isValid (); }
	// Whether the user's black override is IN EFFECT: the document's recorded
	// decision (GrayScaleBlackIsOverride) or the live "Use Black Level"
	// preference. The two differ on purpose. The recorded decision picks the
	// VALUE GetGrayScaleBlack returns; "in effect" answers whether the black the
	// views read is the user's: with the live preference on, MainView writes the
	// preference's black into gray[0], near-black[0] and the on/off black
	// whatever the document's flag says, and that slot is what GetGrayScaleBlack
	// returns. Only HoldsGrayScaleBlack asks it.
	bool BlackOverrideInEffect () const;
	// Whether GetGrayScaleBlack holds a reading the fit and the black-compensation
	// targets may take: HoldsReading, except that with the override in effect the
	// black is a reading by decision at any value, 0 cd/m2 included
	// (FailedReadingRule::HoldsBlackReading).
	bool HoldsGrayScaleBlack () const;
	const CColor & SatSlotReading ( int hue, int slot ) const;
	const CColor & CC24MasterSlotReading ( int slot ) const;
	// The hue-th saturation array (0 red, 1 green, 2 blue, 3 yellow, 4 cyan, 5 magenta).
	CArray<CColor,CColor> & SatArray ( int hue );
	const CArray<CColor,CColor> & SatArray ( int hue ) const;
	// The active color-checker set's band in m_cc24SatMeasureArray_master: its
	// first index and its length, for the m_CCMode iCC (the mapping GetCC24Sat reads).
	static int CC24MasterBandBase ( int iCC );
	static int CC24MasterBandSize ( int iCC );
	// The color checker's MCD order: iteration iter of the sweep fills slot
	// CC24MCDSlot, slot fills at iteration CC24MCDIter (identity for every other iCC).
	static int CC24MCDSlot ( int iCC, int iter );
	static int CC24MCDIter ( int iCC, int slot );
	const CColor & MeasuredPrimeWhite () const { return m_bPrimeWhiteMeasured ? m_PrimeWhite : noDataColor; }
	BOOL ValidateBackgroundGrayScaleAndColors ( BOOL bUseLuxValues, double * pLuxValues );
	BOOL ValidateBackgroundSingleMeasurement ( BOOL bUseLuxValues, double * pLuxValues );

};

#endif // !defined(AFX_MEASURE_H__4A61BBE7_7779_4FCD_90B5_E9F22517DFBD__INCLUDED_)
