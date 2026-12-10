/////////////////////////////////////////////////////////////////////////////
// AccuracyTest.cpp: headless "/accuracytest" accuracy-matrix self-test.
//
//   ColorHCFR.exe /accuracytest [quick] [report.txt]
//
// WHAT IT VERIFIES
// ----------------
// For every meaningful combination of bit depth/range grid, color space,
// transfer function, white point and window intensity, this harness checks
// the app-level invariant  reference == wire == sensor-model  (dE ~ 0):
// each patch family's wire codes (the exact percent triplets the patch
// generators emit) are pushed through CSimulatedSensor::MeasureColor with
// error injection off, and the result is compared against the corresponding
// CMeasure reference (GetRefPrimary/GetRefSecondary/GetRefSat/GetRefCC24Sat
// or the grayscale EOTF target) using the SAME normalization chain the
// measures grid uses (CMainView::UpdateGrid + GetItemText: the unified HDR
// GetHDRRefScale reference rescale (= 105.95640 with tone mapping off),
// tmWhite RefWhite normalization, per-mode YWhite source).
//
// A perfectly modeled configuration reads dE ~ 0 for every patch, including
// patches clipped above m_TargetMaxL in PQ (the reference models the same
// per-channel clip). Any dE above the epsilon means the reference no longer
// models the wire for that combination - exactly the class of regression a
// color-math change can introduce.
//
// ...AND WHAT THE dE ~ 0 INVARIANT CANNOT VERIFY
// ----------------------------------------------
// That invariant holds under ANY self-consistent normalization, so it cannot
// tell two CONSUMERS apart when they disagree about a convention - it only
// catches a reference that stopped modeling the wire. Every dE bug that
// reached a user during the 2026-07 HDR rescale unification was of the first
// kind and left all 708 combos green.
//
// The conv* families close that hole with a DIFFERENTIAL check: perturb the
// measurement, then require the measures grid's formula and the 3D viewer's
// formula to produce the SAME dE. convPV runs it at nominal whites, convPVw
// with the stored whites pushed off target and off each other, and convNW with
// no white measured at all. See ConvCheck and tests\ACCURACYTEST.md.
//
// freePQ holds the free-measures page to the primaries and saturation pages
// under PQ: each page's own wire, read as a stamped free measure, must get the
// page's reference and the page's dE. See RunFreePQ.
//
// RELATION TO tests\ColorMathTest
// -------------------------------
// ColorMathTest.exe verify   covers the pure libHCFR layer (patch generators,
// SnapToVideoGrid, EOTF round trips) against golden files - it has no access
// to the app-coupled reference layer. THIS harness covers that layer:
// CMeasure's GetRef* functions are coupled to GetConfig() and to measured
// state (gray array top, OnOffBlack, PrimeWhite), so they can only be
// exercised inside the app. Run both after any color-math change.
//
// DESIGN NOTES
// ------------
// * No windows, no generators, no real measure loops: patches are
//   synthesized with the same construction code the measure loops use
//   (GetGrayPercent ramp, MeasurePrimaries' GenColors incl. the UHDTV3/4
//   ContainerPrimaryLinear chain, GenerateSaturationColors,
//   GenerateCC24Colors).
// * Measured-state bootstrap mirrors real usage ORDER: grayscale first
//   (OnOffWhite/OnOffBlack come from the ramp ends, and HLG/BT.1886
//   reference decodes use the measured gray top as White), then primaries
//   (PrimeWhite), then saturations/CC.
// * Window Intensity is deliberately NOT modeled by the references (it dims
//   the measured white anchor equally and cancels in the white-relative dE).
//   The 90% combos test that CANCELLATION: patches AND the white normalizer
//   are dimmed before the sensor, mirroring GDIGenerator's dimming of every
//   MT_PRIMARY/MT_SECONDARY/MT_SAT_* patch (grayscale MT_IRE and CC patches
//   are not dimmed). The cancellation is exact only for a pure power law;
//   quantization and non-power EOTFs (BT.1886, L*, sRGB) leave a small
//   residual - as does UHDTV3/UHDTV4's second, transport-space
//   quantization under a custom white - so those combos get a looser,
//   documented epsilon.
// * The user's configuration is never touched: all profile reads/writes are
//   redirected to a scratch ini in %TEMP%, every relevant config member is
//   set explicitly per combo, settings are never saved, and the process
//   exits via ExitProcess before any teardown could write.
/////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ColorHCFR.h"
#include "Measure.h"
#include "SimulatedSensor.h"
#include "AccuracyTest.h"
#include "ArchiveExtension.h"
#include "SweepConfirmRule.h"

#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <float.h>

#ifndef ATTACH_PARENT_PROCESS
#define ATTACH_PARENT_PROCESS ((DWORD)-1)
#endif

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

namespace
{

/////////////////////////////////////////////////////////////////////////////
// Matrix dimensions

struct SpaceDef  { ColorStandard cs; const char * name; };
struct EotfDef   { int mode; BOOL toneMap; double maxL; const char * name; };	// maxL 0 = default rule
struct WhiteDef  { WhiteTarget wt; const char * name; };
struct GridDef   { bool b10; bool lim; const char * name; };

static const SpaceDef kSpaces[] =
{
	{ HDTV,   "HDTV"   },	// Rec.709
	{ sRGB,   "sRGB"   },
	{ UHDTV,  "UHDTV"  },	// DCI-P3
	{ UHDTV2, "UHDTV2" },	// BT.2020
	{ UHDTV3, "UHDTV3" },	// P3 in BT.2020
	{ UHDTV4, "UHDTV4" },	// Rec.709 in BT.2020
	{ HDTVa,  "HDTVa"  },	// Rec.709 75%
	{ HDTVb,  "HDTVb"  },	// Rec.709 plasma
	// CC6 (=11) is marked unused in the ColorStandard enum and is not
	// selectable in the UI; not part of the matrix.
};

// UI-selectable transfer functions (ReferencesPropPage kComboToType, minus
// mode 1 "black compensation" which only reshapes the SDR gray target).
// sRGB-the-EOTF is exercised through the sRGB color space (every consumer
// forces mode 99 when m_colorStandard == sRGB), so the sRGB space runs a
// single EOTF entry.
// maxL overrides m_TargetMaxL for the entry (0 = the default rule in
// ApplyComboConfig: 700 for HDR, 300 for tone-mapped HDR, 120 for SDR).
// Tone mapping runs at BOTH knee positions: 300 nits puts BT.2390's knee BELOW
// diffuse white (so the HDR reference-rescale / white-anchor conventions get
// real coverage - see ApplyComboConfig), while 700 nits leaves diffuse white
// untouched and moves the roll-off up among the AXIS patches that CLIP with
// tone mapping off. Without the 700 row the "patches above m_TargetMaxL still
// read dE ~ 0" invariant was only ever checked with tone mapping off.
static const EotfDef kEotfs[] =
{
	{ 0, FALSE,   0.0, "Power2.2"  },
	{ 4, FALSE,   0.0, "BT.1886"   },
	{ 6, FALSE,   0.0, "L-star"    },
	{ 5, FALSE,   0.0, "PQ"        },
	{ 5, TRUE,    0.0, "PQ+TM300"  },
	{ 5, TRUE,  700.0, "PQ+TM700"  },
	{ 7, FALSE,   0.0, "HLG"       },
};

// D65 plus two custom whites that were never hand-tested: DCI white and a
// manual xy point. The Container*Reference functions carry the active white,
// so every reference must follow it.
static const double kManualWhiteX = 0.3067;
static const double kManualWhiteY = 0.3180;
static const WhiteDef kWhites[] =
{
	{ D65,   "D65"    },
	{ DCI,   "DCI"    },
	{ DCUST, "xyCust" },	// manual xy 0.3067, 0.3180
};

static const GridDef kGrids[] =
{
	{ false, true,  "8b-lim"  },	// 219 codes
	{ false, false, "8b-full" },	// 255
	{ true,  true,  "10b-lim" },	// 876
	{ true,  false, "10b-full"},	// 1023
};

/////////////////////////////////////////////////////////////////////////////
// "quick" subset
//
// A reduced run for fast iteration. Only the WHITE and GRID axes shrink -
// every color space, transfer function, generator and intensity still runs,
// because those are the branchy axes. Expressed as a predicate over the axis
// VALUES, not over table positions: a positional subset silently changes
// meaning if kWhites or kGrids is ever reordered or extended, and kGrids
// positions are already load-bearing for the GRID_* known-fail bitmasks.
//
// The subset must keep every kKnownFails entry REACHABLE, or the stale-entry
// sweep turns quick into a permanent exit 1 (see the reachability note in
// RunAccuracyTest). Three separate things depend on the current choice:
//   - DCUST      the custom-white entries (white == 999)
//   - 8b-lim     the PQ half-code tie (GRID_8LIM)
//   - 8b-lim     ALSO the entire manual-generator pass, which is gated on
//                kGrids[].lim - drop the last limited-range grid and all seven
//                GRID_LIM DVD entries go stale at once
//   - D65        ALSO the HDTVa/b HDR primaries entries, which are preempted
//                by the custom-white entries and so only fire at a plain white
// 8b-full is no longer load-bearing for reachability (the full-range gray
// entry it carried is fixed and gone), but it stays in the subset: it is the
// only full-range grid quick runs, so it is the only thing standing between a
// range regression and a green pre-flight.
// What quick gives up is LEVEL dependence: several modeling gaps are worst on
// a grid or white it drops, and a real FAIL confined to those rows is
// invisible. It is a pre-flight, not a substitute.
static bool s_bQuick = false;

static bool QuickSkips ( const WhiteDef & w, const GridDef & g )
{
	return s_bQuick && ( w.wt == DCI || g.b10 );
}

enum Family { FAM_GRAY = 0, FAM_PRIM, FAM_SAT100, FAM_SAT75, FAM_CC_GCD, FAM_CC_AXIS,
			  FAM_CONV, FAM_CONVW, FAM_CONVNW, FAM_FREE, FAM_COUNT };
static const char * kFamilyName[FAM_COUNT] =
	{ "gray", "prim", "sat100", "sat75", "ccGCD", "ccAXIS", "convPV", "convPVw", "convNW", "freePQ" };

// The three convention families are DIFFERENTIAL (|grid dE - viewer dE|), not
// dE ~ 0 invariants - see ConvCheck.
static bool IsConvFamily ( int fam )
{
	return ( fam == FAM_CONV || fam == FAM_CONVW || fam == FAM_CONVNW );
}

struct Combo
{
	ColorStandard	std;
	int				eotf;		// m_GammaOffsetType for the combo
	BOOL			toneMap;
	double			maxL;		// m_TargetMaxL override, 0 = default rule
	WhiteTarget		white;
	bool			b10;
	bool			lim;
	int				gridIdx;	// index into kGrids
	double			intensity;	// 1.0 or 0.9 (GDI window Intensity fraction)
	bool			dvd;		// manual generator (enumManual)
	const char *	eotfName;
	const char *	whiteName;
	const char *	gridName;
	const char *	stdName;
};

/////////////////////////////////////////////////////////////////////////////
// Known failures
//
// Combinations where the reference is KNOWN not to model the wire yet.
// Each entry must state the code-level reason. Matching failures are
// reported but do not fail the run; a matching combo that PASSES is flagged
// as UNEXPECTED-PASS (the entry is stale - remove it).

struct KnownFail
{
	int				std;		// ColorStandard, or -1 = any
	int				white;		// WhiteTarget, or -1 = any / 999 = any custom (non-D65)
	int				eotf;		// -1 = any / 57 = HDR (5 or 7)
	int				family;		// Family, or -1 = any
	int				grids;		// bitmask over kGrids indices (0xF = any)
	int				dvd;		// -1 = any generator, 0 = GDI only, 1 = manual only
	double			ceiling;	// dE above which this is a REAL fail, not the known gap
	const char *	reason;
};

#define GRID_ANY   0xF
#define GRID_8LIM  0x1	// kGrids[0]
#define GRID_LIM   0x5	// kGrids[0] (8b-lim) | kGrids[2] (10b-lim)
// (A GRID_FULL = 0xA - kGrids[1] | kGrids[3] - belongs here if a full-range-only
// gap is ever recorded again; there is none now, so it is not carried dead.)

// The `ceiling` on each entry bounds the known gap: a matching combo is only
// downgraded to KNOWN-FAIL while its worst dE stays <= ceiling; a larger dE is
// a REAL fail (the known issue got WORSE = a regression the entry must not
// mask). Ceilings sit above the first-full-run worst per class (comments give
// the observed max) with headroom, tight enough to still catch a regression.
static const KnownFail kKnownFails[] =
{
	// (UHDTV3/UHDTV4 under custom whites used to be known-failed here:
	// GetRefSat's sweep endpoints were hardcoded xy tables evaluated at D65
	// whose secondary entries are white-point mixtures. GetRefSat now takes
	// those endpoints from ContainerInnerReference, the same reference the
	// wire is built from, so they follow the active white and pass.)
	// HDTVa/HDTVb under custom whites: the wire tables, the pRef/sRef
	// reference endpoints, the simulated sensor's decode space and the dE
	// space are all fixed Rec.709/D65 constructions, while the gray/sat
	// reference targets follow the active custom white - custom whites are
	// outside the special modes' model by design (CC passes because both
	// sides share the same decode chain). (observed worst: gray ~12, sat ~14)
	{ HDTVa, 999, -1, FAM_GRAY,   GRID_ANY, -1, 20.0, "special modes are fixed Rec.709/D65: gray targets follow the custom white, the wire cannot" },
	{ HDTVb, 999, -1, FAM_GRAY,   GRID_ANY, -1, 20.0, "special modes are fixed Rec.709/D65: gray targets follow the custom white, the wire cannot" },
	{ HDTVa, 999, -1, FAM_SAT100, GRID_ANY, -1, 20.0, "75%-mode wire tables and pRef/sRef references are fixed Rec.709/D65 constructions" },
	{ HDTVa, 999, -1, FAM_SAT75,  GRID_ANY, -1, 20.0, "75%-mode wire tables and pRef/sRef references are fixed Rec.709/D65 constructions" },
	{ HDTVb, 999, -1, FAM_SAT100, GRID_ANY, -1, 20.0, "plasma-mode wire tables and pRef/sRef references are fixed Rec.709/D65 constructions" },
	{ HDTVb, 999, -1, FAM_SAT75,  GRID_ANY, -1, 20.0, "plasma-mode wire tables and pRef/sRef references are fixed Rec.709/D65 constructions" },
	// HDTVa/b custom-white primaries overlap the HDR-analog gap below when
	// the EOTF is PQ/HLG, so this entry (which matches first) must clear the
	// same ~70 dE. (observed worst ~68 dE)
	{ HDTVa, 999, -1, FAM_PRIM,   GRID_ANY, -1, 90.0, "75%-mode wire tables and pRef/sRef references are fixed Rec.709/D65 constructions" },
	{ HDTVb, 999, -1, FAM_PRIM,   GRID_ANY, -1, 90.0, "plasma-mode wire tables and pRef/sRef references are fixed Rec.709/D65 constructions" },
	// HDTVa/b primaries under PQ/HLG: WireModeledPrimaryReference
	// deliberately returns the ANALOG color for modes 5/7 (legacy behavior,
	// see its header comment) while the wire re-encodes the 75% tables with
	// the active EOTF - the two conventions are far apart (dE ~70 on blue).
	{ HDTVa, -1, 57, FAM_PRIM, GRID_ANY, -1, 90.0, "legacy analog primaries reference under HDR (WireModeledPrimaryReference modes 5/7 early-out)" },
	{ HDTVb, -1, 57, FAM_PRIM, GRID_ANY, -1, 90.0, "legacy analog primaries reference under HDR (WireModeledPrimaryReference modes 5/7 early-out)" },
	// HDTVa/b PQ reduced-stim 100%-saturation point, 8-bit limited grid
	// only: the PQ 50% anchor is exactly code 110/219, so 0.75 stim lands
	// the encoded signal on an exact half-code (82.5). The generator and
	// the reference reach that value through different matrix round trips
	// whose sub-1e-9 dust falls on opposite sides of the tie -> a one-code
	// split on two channels (constant dE 0.74 at yellow). No other
	// grid/level combination lands on a half-code. (observed worst 0.74)
	{ HDTVa, -1, 5, FAM_SAT75, GRID_8LIM, -1, 2.0, "PQ 50% anchor (code 110/219) x 0.75 stim = exact half-code tie; generator/reference dust splits it" },
	{ HDTVb, -1, 5, FAM_SAT75, GRID_8LIM, -1, 2.0, "PQ 50% anchor (code 110/219) x 0.75 stim = exact half-code tie; generator/reference dust splits it" },
	// (The FULL-range grayscale entry that used to sit here is GONE: the gray
	// pipeline now takes is16_235 and quantizes against 219/255/876/1023 like
	// SnapToVideoGrid, so gray reads dE ~ 0 on every grid.)
	// MANUAL GENERATOR: the measures grid and the 3D viewer genuinely disagree.
	// GetItemText keeps the legacy DVD conventions for mode 5 - the Mascior
	// disc's 92.254965-nit white in place of TmDiffuseWhiteNits, the fixed
	// 105.95640 reference rescale in place of GetHDRRefScale, and (in its
	// second sub-branch) the extra YWhite * 94.37844 / tmWhite measured-white
	// rescale - while C3DColorView::BuildScene has NO manual-generator branch
	// at all and always uses the unified GetHDRRefScale/GetColorDEWhiteY pair.
	// So the same patch reports one dE in the pane and another in the 3D
	// viewer whenever the user is measuring from a disc. This is the same class
	// of bug the 2026-07 unification fixed for the GDI wire; DVD was
	// deliberately left legacy there, and closing it means deciding WHICH
	// convention wins (a user-visible number change on a legacy path), so it is
	// recorded rather than silently changed.
	//
	// Two magnitudes, matching GetItemText's two sub-branches. Branch A (sat
	// modes for HDTV/UHDTV, and UHDTV2's last saturation column) leaves the
	// measured white alone, so the full 105.95640-vs-10000/92.254965 reference
	// offset - 2.25% - survives: observed 0.49-0.70. Branch B additionally
	// rescales YWhite by 94.37844/tmWhite, which very nearly cancels it:
	// observed 0.02-0.07.
	//
	// LIMITATION, deliberately recorded rather than papered over: these ceilings
	// are keyed on color SPACE, but the two sub-branches are selected by
	// displayMode - and RunSats and RunCC both accumulate into the SAME
	// stats[FAM_CONV]/[FAM_CONVW], which keeps only the worst. So for
	// HDTV/UHDTV/UHDTV2, where branch A reaches ~0.70, a branch-B (color
	// checker) regression is hidden until it exceeds 1.5. Separating them needs
	// per-displayMode FamStats, which is a bigger change than this entry table.
	// The four spaces that only ever take branch B get the tight 0.3 ceiling and
	// are fully protected.
	{ HDTV,   -1, 5, -1, GRID_LIM, 1, 1.5, "manual generator: grid keeps the legacy DVD HDR conventions, the 3D viewer has no DVD branch (GetItemText ~3103 vs Color3DView BuildScene)" },
	{ UHDTV,  -1, 5, -1, GRID_LIM, 1, 1.5, "manual generator: grid keeps the legacy DVD HDR conventions, the 3D viewer has no DVD branch (GetItemText ~3103 vs Color3DView BuildScene)" },
	{ UHDTV2, -1, 5, -1, GRID_LIM, 1, 1.5, "manual generator: grid keeps the legacy DVD HDR conventions, the 3D viewer has no DVD branch (GetItemText ~3103 vs Color3DView BuildScene)" },
	{ UHDTV3, -1, 5, -1, GRID_LIM, 1, 0.3, "manual generator: DVD YWhite * 94.37844/tmWhite rescale nearly cancels the fixed 105.95640, the 3D viewer applies neither" },
	{ UHDTV4, -1, 5, -1, GRID_LIM, 1, 0.3, "manual generator: DVD YWhite * 94.37844/tmWhite rescale nearly cancels the fixed 105.95640, the 3D viewer applies neither" },
	{ HDTVa,  -1, 5, -1, GRID_LIM, 1, 0.3, "manual generator: DVD YWhite * 94.37844/tmWhite rescale nearly cancels the fixed 105.95640, the 3D viewer applies neither" },
	{ HDTVb,  -1, 5, -1, GRID_LIM, 1, 0.3, "manual generator: DVD YWhite * 94.37844/tmWhite rescale nearly cancels the fixed 105.95640, the 3D viewer applies neither" },
};

static bool s_knownFailFired[sizeof(kKnownFails)/sizeof(kKnownFails[0])] = { false };

/////////////////////////////////////////////////////////////////////////////
// Result bookkeeping

struct FamStat
{
	double	worst;			// worst dE seen, -1 = family not run
	char	desc[160];		// description of the worst patch

	FamStat() : worst(-1.0) { desc[0] = 0; }

	void Add ( double dE, const char * fmt, ... )
	{
		if ( _isnan(dE) )
			dE = 999.0;		// NaN in a dE is always a failure
		if ( dE > worst )
		{
			worst = dE;
			va_list ap;
			va_start(ap, fmt);
			_vsnprintf(desc, sizeof(desc)-1, fmt, ap);
			desc[sizeof(desc)-1] = 0;
			va_end(ap);
		}
	}
};

static FILE *	s_fReport = NULL;
static int		s_nCombos = 0, s_nPass = 0, s_nFail = 0, s_nKnownFail = 0, s_nUnexpectedPass = 0;
static CString	s_failDetail;		// accumulated failure detail block

static void Detail ( const char * fmt, ... )
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	_vsnprintf(buf, sizeof(buf)-1, fmt, ap);
	buf[sizeof(buf)-1] = 0;
	va_end(ap);
	s_failDetail += buf;
}

/////////////////////////////////////////////////////////////////////////////
// Helpers

static void ScaleXYZ ( CColor & c, double s )
{
	c.SetX(c.GetX() * s);
	c.SetY(c.GetY() * s);
	c.SetZ(c.GetZ() * s);
}

// Replicates the ApplySettings reference rebuild (ColorHCFRConfig.cpp
// ~968-998) for the target combinations this harness uses.
static void RebuildColorReference ()
{
	CColorHCFRConfig * cfg = GetConfig();
	if ( GetColorApp()->m_pColorReference )
	{
		delete GetColorApp()->m_pColorReference;
		GetColorApp()->m_pColorReference = NULL;
	}
	if ( cfg->m_whiteTarget == DCUST && cfg->m_colorStandard != CUSTOM )
	{
		ColorxyY whitecolor(cfg->m_manualWhitex, cfg->m_manualWhitey);
		GetColorApp()->m_pColorReference = new CColorReference(cfg->m_colorStandard, cfg->m_whiteTarget, -1, " modified", ColorXYZ(whitecolor));
	}
	else
		GetColorApp()->m_pColorReference = new CColorReference(cfg->m_colorStandard, cfg->m_whiteTarget, -1);
}

// One synthetic sensor read. 'dim' mirrors GDIGenerator's window-Intensity
// scaling: the percent triplet is dimmed BEFORE the sensor (i.e. before the
// sensor's SnapToVideoGrid), exactly where the real wire dims it.
static CColor Meas ( CSimulatedSensor & sensor, const ColorRGBDisplay & rgb, double dim )
{
	ColorRGBDisplay p(rgb);
	p[0] *= dim;
	p[1] *= dim;
	p[2] *= dim;
	return sensor.MeasureColor(p);
}

// Single source for the pane-side HDR-10 (mode 5) reference rescale the
// measures grid applies to non-Mascior sat/CC references (UpdateGrid ~4294):
// the unified CMeasure::GetHDRRefScale() (= 10000 / tone-mapped diffuse
// white; reduces to the legacy 105.95640 with tone mapping off), the same
// scale the 3D viewer uses. FAM_CONV below locks that unification: swapping
// this back to the fixed 105.95640 makes convPV nonzero on the tone-map-ON
// combos (measured 0.015-0.023 dE at TargetMaxL=300 - small because a
// common normalizer shift largely cancels inside a dE difference, hence
// FAM_CONV's dedicated 0.005 tolerance in TolFor).
// Replicates CMainView::GetItemText's color-mode dE (MainView.cpp
// ~3097-3154) for the non-grayscale families. displayMode: 1 = primaries,
// 5..10 = saturation sweeps, 11 = color checker. Both generator branches are
// modeled: the manual-generator (DVD) side keeps its own 92.254965 white and
// 94.37844/tmWhite measured-white rescale.
// The dE evaluation spaces, rebuilt once per combo by ApplyComboConfig.
// Constructing a CColorReference is not cheap (matrix inversion + secondary
// derivation) and these appear in the innermost dE loops; ContainerTransportReference
// in particular builds a whole new reference on every call.
static CColorReference *	s_pGridDERef = NULL;	// GetItemText's bRef
static CColorReference *	s_pViewDERef = NULL;	// AppendMeasure's dERef

// UpdateGrid's sat/CC YWhite selection, whole chain (MainView.cpp ~3686-3706
// then ~3814-3826): the special standards read the ON/OFF white, everyone else
// the prime white - but prime falls back to ON/OFF when it was never measured,
// and both fall back to m_TargetMaxL. Reading GetPrimeWhite().GetY() directly
// (as this used to) skips both fallbacks and would return FX_NODATA (-99999.99)
// for the common "contrast run done, primaries not run, sweep measured" state,
// while the viewer's GetColorDEWhiteY handles it - a phantom divergence.
static double GridYWhite ( const CMeasure & m, bool bSpecial, bool bCC )
{
	CColor prime = m.GetPrimeWhite();
	CColor onoff = m.GetOnOffWhite();
	double yOnOff = onoff.isValid() ? onoff.GetY() : -1.0;
	double yPrime = prime.isValid() ? prime.GetY() : yOnOff;
	double y = bSpecial ? yOnOff : yPrime;
	if ( y == -1.0 )
		y = GetConfig()->m_TargetMaxL;
	// CC only, SDR only: a primaries run made below 90% stimulus (UpdateGrid
	// ~3819-3826).
	// Mirrors GetColorDEWhiteY's gate exactly, m_bOnOffWhiteMeasured included:
	// the ctor's placeholder on/off white is isValid() at m_TargetMaxL, so
	// without this the harness would keep applying an override production no
	// longer applies -- a phantom grid-vs-viewer split in the convPV families.
	if ( bCC && m.IsOnOffWhiteMeasured() && onoff.isValid() && GetConfig()->m_GammaOffsetType != 5
		 && yOnOff > 0 && yPrime / yOnOff < 0.9 )
		y = yOnOff;
	return y;
}

// UpdateGrid's mode-5 sat/CC reference rescale (MainView.cpp ~4313-4333):
// * 100 for the Mascior-style HDR CC sets, the legacy fixed 105.95640 for the
// manual generator, the tone-map-aware GetHDRRefScale otherwise.
static double PaneRefScale ( const CMeasure & m, bool mascior )
{
	if ( mascior )
		return 100.;
	if ( GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual )
		return 105.95640;
	return m.GetHDRRefScale();
}

static double GridColorDE ( const CMeasure & m, const CColor & aMeasure, const CColor & aReference,
							double YWhiteIn, int displayMode, int nCol, int satsize )
{
	CColorHCFRConfig * cfg = GetConfig();
	BOOL isHDR = ( cfg->m_GammaOffsetType == 5 && (displayMode == 1 || (displayMode >= 5 && displayMode <= 11)) );
	double YWhite = YWhiteIn, RefWhite = 1.0;
	const CColorReference & cRef = GetColorReference();

	if ( isHDR && displayMode == 1 )
	{
		// the grid's primaries normalisation itself, not a mirror of it
		PrimaryDENorm pn = m.GetPrimaryDENorm(YWhite, nCol);
		YWhite = pn.yWhite;
		RefWhite = pn.refWhite;
	}
	else if ( isHDR )
	{
		CColor White = m.GetGrayScaleWhite();
		CColor Black = m.GetGrayScaleBlack();
		BOOL DVD = ( cfg->GetGeneratorType() == CColorHCFRConfig::enumManual );
		double tmWhite;
		if ( DVD )
		{
			// The Mascior disc redefines white as its level-502 (50.0%) patch =
			// 92.254965 nits, un-snapped, instead of the GDI wire's 50.22831%
			// code -> TmDiffuseWhiteNits. (MainView.cpp ~3103-3126.)
			tmWhite = getL_EOTF(0.50, White, Black, cfg->m_GammaRel, cfg->m_Split, 5, cfg->m_DiffuseL,
								cfg->m_MasterMinL, cfg->m_MasterMaxL, cfg->m_TargetMinL, cfg->m_TargetMaxL,
								cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
								cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1) * 100.0;
			if ( ( (cRef.m_standard == UHDTV2 && nCol == satsize) || cRef.m_standard == HDTV || cRef.m_standard == UHDTV ) && displayMode != 11 )
				RefWhite = YWhite / tmWhite;
			else
			{
				RefWhite = YWhite / tmWhite;
				YWhite = YWhite * 94.37844 / tmWhite;
			}
		}
		else
		{
			if ( IsMasciorCC(cfg->m_CCMode) && displayMode == 11 )
				YWhite = m.GetGray(m.GetGrayScaleSize() - 1).GetY();
			else
			{
				// Unified convention (GetItemText sat/CC, non-DVD): reference is
				// GetHDRRefScale-scaled, measured white stays unrescaled.
				tmWhite = TmDiffuseWhiteNits(White, Black);
				RefWhite = YWhite / tmWhite;
			}
		}
	}

	return aMeasure.GetDeltaE(YWhite, aReference, RefWhite, *s_pGridDERef, cfg->m_dE_form, false,
							  cfg->m_GammaOffsetType == 5 ? 3 : cfg->gw_Weight);
}

/////////////////////////////////////////////////////////////////////////////
// The convention families: pane-vs-viewer dE equality.
//
// The 3D viewer computes sat/CC dE as
//   measured.GetDeltaE( norm.whiteY, ref * norm.deScale, 1.0, ... )
// (Color3DView BuildScene + AppendMeasure). The measures grid uses the
// GridColorDE chain above with the GetHDRRefScale reference rescale. With the
// ideal sensor a perfect patch reads dE ~ 0 under EITHER convention, so the
// wire-model families cannot see a convention mismatch. This check perturbs
// the measured color (fixed asymmetric XYZ gains -> a few dE of luminance +
// chroma error) and requires both formulas to yield the SAME dE.
//
// Three families run this same comparison under different measured state:
//   convPV   nominal whites (the ideal sensor's prime white lands exactly on
//            TmDiffuseWhiteNits, so the white SOURCE cannot be told apart)
//   convPVw  the three stored whites pulled apart and off target (RunConvWhite)
//   convNW   no white measured at all (RunConvNoWhite)
// norm is CMeasure::GetColorDENorm for this family - PRODUCTION code, not an
// emulation. That asymmetry is the whole point: the pane side below is the
// harness's own UpdateGrid/GetItemText emulation, so the check is "the grid's
// normalization == the shared helper every other consumer uses". Editing
// C3DColorView::BuildScene without touching AccuracyTest.cpp can no longer
// read 0.000, because the viewer's numbers now come from the same call.
// It is passed in rather than re-read per patch because it reads CColor copies
// internally, and BuildScene hoists it out of its patch loops for that reason.
static void ConvCheck ( const CMeasure & m, const CColor & aColor, const CColor & refRaw,
						double YWhite, const ColorDENorm & norm, int displayMode, int nCol, int satsize,
						FamStat & stat, const char * name, int idx )
{
	CColorHCFRConfig * cfg = GetConfig();
	if ( !aColor.isValid() || !refRaw.isValid() )
		return;

	bool isHDR = ( cfg->m_GammaOffsetType == 5 );
	bool bCC = ( displayMode == 11 );
	bool mascior = ( bCC && IsMasciorCC(cfg->m_CCMode) );

	CColor pert = aColor;
	pert.SetX(pert.GetX() * 1.07);
	pert.SetY(pert.GetY() * 1.05);
	pert.SetZ(pert.GetZ() * 1.03);

	// Pane side: the Mascior HDR CC sets keep their * 100 convention on BOTH
	// sides (RunCC applies it too) - scaling only the viewer side here would
	// report a ~1.06x phantom mismatch. SDR rescales neither side (UpdateGrid's
	// rescale block and the viewer's hdr10Refs are both mode-5 gated).
	CColor refPane = refRaw;
	if ( isHDR )
		ScaleXYZ(refPane, PaneRefScale(m, mascior));
	double dEpane = GridColorDE(m, pert, refPane, YWhite, displayMode, nCol, satsize);

	// Viewer side, as C3DColorView::BuildScene builds it: the reference scaled
	// to the SHARED normalization (CMeasure::GetColorDENorm) with YWhiteRef 1.0,
	// and the grid's dE evaluation space. Scaling by 10000/white with
	// YWhiteRef 1.0 is algebraically the grid's (ref * GetHDRRefScale(),
	// RefWhite = YWhite/tmWhite) pair, so any drift between the two - a
	// reference rescale, a white source, or a dE space - shows up here.
	if ( norm.whiteY <= 0.0 )
	{
		// Unreachable while GetColorDEWhiteY ends in its m_TargetMaxL fallback,
		// and it must FAIL loudly if that ever stops being true: the grid would
		// keep printing numbers off m_TargetMaxL while the viewer's
		// AppendMeasure treats ywForDE <= 0 as "blackish" and drops the dE
		// entirely - a real two-consumer divergence. Recording 0.0 here (which
		// this used to do) promoted the family from the -1.0 "not run" sentinel
		// to a 0.000 PASS: it failed OPEN on exactly the state convNW exists for.
		stat.Add(999.0, "%s %d (no dE white: GetColorDENorm returned whiteY %.3f)", name, idx, norm.whiteY);
		return;
	}
	CColor refView = refRaw;
	ScaleXYZ(refView, norm.deScale);
	// AppendMeasure's gw: 3 in mode 5, the configured weight otherwise.
	int gw = isHDR ? 3 : cfg->gw_Weight;
	double dEview = pert.GetDeltaE(norm.whiteY, refView, 1.0, *s_pViewDERef, cfg->m_dE_form, false, gw);

	// ColorDENorm advertises TWO equivalent spellings - the viewer's
	// (ref * deScale, YWhiteRef 1.0) just used, and the grid's
	// (ref * markScale, YWhiteRef refWhite) - equal because deScale ==
	// markScale / refWhite. Nothing else in the tree reads markScale or
	// refWhite (the pane side above deliberately re-derives its own scale via
	// PaneRefScale, because a differential test whose two sides call the same
	// function tests nothing), so without this a mutation of either member
	// escapes the whole 876-combo matrix while still moving the 3D viewer's
	// HDR color-checker markers. Cheap: one extra GetDeltaE per patch.
	CColor refMark = refRaw;
	ScaleXYZ(refMark, norm.markScale);
	double dEmark = pert.GetDeltaE(norm.whiteY, refMark, norm.refWhite, *s_pViewDERef,
								   cfg->m_dE_form, false, gw);
	stat.Add(fabs(dEmark - dEview), "%s %d (ColorDENorm markScale form %.3f vs deScale form %.3f)",
			 name, idx, dEmark, dEview);

	stat.Add(fabs(dEpane - dEview), "%s %d (pane %.3f vs viewer %.3f)", name, idx, dEpane, dEview);
}

// Measured patch + raw reference kept from the sat/CC runs so the white-source
// families can REPLAY the convention comparison under different stored whites
// without re-measuring (the whites are CMeasure state, not per-patch state).
struct ConvSample
{
	CColor			meas;
	CColor			ref;
	int				displayMode;	// 5..10 saturation, 11 color checker
	int				nCol;
	const char *	name;
	int				idx;
};
static const int kMaxConvSamples = 48;	// high-water mark is 36 (30 sat + 6 stratified CC)
static ConvSample	s_convSamples[kMaxConvSamples];
static int			s_nConvSamples = 0;

static void KeepConvSample ( const CColor & meas, const CColor & ref, int displayMode,
							 int nCol, const char * name, int idx )
{
	if ( s_nConvSamples >= kMaxConvSamples )
		return;
	ConvSample & s = s_convSamples[s_nConvSamples ++];
	s.meas = meas; s.ref = ref; s.displayMode = displayMode;
	s.nCol = nCol; s.name = name; s.idx = idx;
}

/////////////////////////////////////////////////////////////////////////////
// Per-combo configuration

static void ApplyComboConfig ( const Combo & c )
{
	CColorHCFRConfig * cfg = GetConfig();

	cfg->m_colorStandard = c.std;
	cfg->m_whiteTarget = c.white;
	if ( c.white == DCUST )
	{
		cfg->m_manualWhitex = kManualWhiteX;
		cfg->m_manualWhitey = kManualWhiteY;
	}
	cfg->m_CCMode = GCD;

	cfg->m_GammaOffsetType = c.eotf;
	cfg->m_useToneMap = c.toneMap;
	cfg->m_GammaRef = 2.2;
	cfg->m_GammaAvg = 2.2;
	cfg->m_useMeasuredGamma = FALSE;
	cfg->m_GammaRel = 0.0;
	cfg->m_Split = 100.0;
	cfg->m_manualGOffset = 0.099;

	cfg->m_MasterMinL = 0.0;
	cfg->m_MasterMaxL = 4000.0;
	cfg->m_DiffuseL = 94.37844;
	cfg->m_TargetSysGamma = 1.20;
	cfg->m_BT2390_BS = 1.0;
	cfg->m_BT2390_WS = 0.0;
	cfg->m_BT2390_WS1 = 25.0;

	// A realistic 700-nit display target so PQ actually clips/tone-maps the
	// upper patches (the harness asserts clipped patches STILL read dE ~ 0).
	// Tone-map-ON combos target 300 nits instead: BT.2390's knee
	// (KS = 1.5*PQ(Lmax) - 0.5) then falls BELOW the 50.23% diffuse-white
	// code, so tone mapping actually compresses diffuse white and the HDR
	// reference-rescale/white-anchor conventions get real coverage - at 700
	// nits the knee sits ~245 nits and diffuse white passes through untouched
	// (TM-off PQ keeps 700 for hard-clip coverage).
	// TargetMinL stays 0: the references target ideal black (Y=0), while the
	// sensor pins the black patch to TargetMinL - a nonzero floor is a
	// modeled DISPLAY property that would show up as a constant black-patch
	// dE, not a wire-modeling error. (With black 0, BT.1886 degenerates to a
	// pure 2.4 power - consistent on both sides.)
	BOOL bHdr = ( c.eotf == 5 || c.eotf == 7 );
	cfg->m_TargetMaxL = ( c.maxL > 0.0 ) ? c.maxL : ( bHdr ? ( c.toneMap ? 300.0 : 700.0 ) : 120.0 );
	cfg->m_TargetMinL = 0.0;
	cfg->m_bOverRideTargs = FALSE;
	cfg->m_userBlack = FALSE;

	// Generator FIRST: SetGeneratorType calls RefreshUse10bitLevels(), which
	// re-derives the cached grid flags from the scratch ini's generator keys.
	// Setting it after the flags below would silently reset every combo to the
	// ini's 8-bit-limited default - which is exactly what it did until a
	// half-code known-fail started firing on all four grids instead of one.
	// Guarded because SetGeneratorType also does a WriteProfileString (a full
	// ini rewrite) plus several reads whose results the flags below overwrite:
	// unguarded, that is ~876 file rewrites per run for ~168 real changes.
	CColorHCFRConfig::GeneratorType wantGen = c.dvd ? CColorHCFRConfig::enumManual
													: CColorHCFRConfig::enumAutomatic;
	if ( cfg->GetGeneratorType() != wantGen )
		cfg->SetGeneratorType(wantGen);

	// Grid flags: set the CACHED flags directly (RefreshUse10bitLevels would
	// re-derive them from the scratch ini's generator keys).
	cfg->m_bUseRoundDown = FALSE;
	cfg->m_bUse10bit = c.b10;
	cfg->m_bUse10bitLevels = c.b10;
	cfg->m_bRGB16_235 = c.lim;

	// dE settings: CIE2000 with the gamma-predicted gray luminance target
	// (m_dE_gray = 1) so grayscale luminance errors are visible; the default
	// dE_form 5 / dE_gray 2 substitute the measured luminance into the gray
	// reference, which would blind this test to EOTF regressions.
	cfg->m_dE_form = 3;
	cfg->m_dE_gray = 1;
	cfg->gw_Weight = 0;
	cfg->m_bHDR100 = FALSE;

	RebuildColorReference();

	// Cache the two dE evaluation spaces for the combo (see s_pGridDERef).
	// GetItemText's bRef: transport space for the UHDTV3/4 pseudo-spaces,
	// Rec.709 for the special standards, the active reference otherwise.
	// AppendMeasure's dERef: transport for the pseudo-spaces, active otherwise
	// (HDTVa/b need no branch - GetDeltaE forces Rec.709 for them internally).
	// NULL between the delete and the new: if a CColorReference construction
	// throws (its ctor inverts a matrix), the next call must not free a stale
	// pointer, and GridColorDE/ConvCheck must fault on a NULL rather than on
	// freed memory.
	const CColorReference & aRef = GetColorReference();
	bool pseudo = ( aRef.m_standard == UHDTV3 || aRef.m_standard == UHDTV4 );
	delete s_pGridDERef;	s_pGridDERef = NULL;
	delete s_pViewDERef;	s_pViewDERef = NULL;
	s_pGridDERef = new CColorReference( pseudo ? ContainerTransportReference(aRef)
						 : ( aRef.m_standard == HDTVa || aRef.m_standard == HDTVb ) ? CColorReference(HDTV) : aRef );
	s_pViewDERef = new CColorReference( pseudo ? ContainerTransportReference(aRef) : aRef );
}

/////////////////////////////////////////////////////////////////////////////
// Family runners. Each mirrors the corresponding measure-loop patch
// construction and the UpdateGrid reference/YWhite conventions.

static const int kGraySize = 11;
static const int kSatSize  = 5;

// Grayscale ramp; also bootstraps OnOffWhite/OnOffBlack (MeasureGrayScale
// stores the ramp ends there) and mirrors UpdateGrid's HDR target refresh.
// UpdateGrid ~3840: refresh the HDR targets from the measured on/off pair.
static void RefreshHdrTargets ( CMeasure & m )
{
	CColorHCFRConfig * cfg = GetConfig();
	CColor White = m.GetGrayScaleWhite();
	CColor Black = m.GetGrayScaleBlack();
	if ( !cfg->m_bOverRideTargs && Black.isValid() && White.isValid() && (cfg->m_GammaOffsetType == 5 || cfg->m_GammaOffsetType == 7) )
	{
		if ( Black.GetY() < White.GetY() )
			cfg->m_TargetMinL = HasMeasuredLight ( Black.GetY() ) ? Black.GetY() : 0.0;	// mirrors MainView::UpdateGrid
		else
			cfg->m_TargetMinL = 0.0;
		if ( White.GetY() > 0 )
			cfg->m_TargetMaxL = White.GetY();
		cfg->m_TargetSysGamma = floor((1.2 + 0.42 * log10(cfg->m_TargetMaxL / 1000.)) * 100. + 0.5) / 100.0;
	}
}

static void RunGray ( const Combo & c, CMeasure & m, CSimulatedSensor & sensor, FamStat & stat )
{
	CColorHCFRConfig * cfg = GetConfig();

	// Bootstrap pass: measure the on/off pair and refresh the HDR targets
	// BEFORE the ramp. In the real app UpdateGrid has already converged
	// m_TargetMinL/MaxL/m_TargetSysGamma from earlier measurements by the
	// time a sweep runs, and the sensor reads those at measure time (HLG's
	// OOTF uses TargetSysGamma) - measuring the ramp with the un-refreshed
	// system gamma would skew every HLG mid-gray by ~2 dE.
	m.SetOnOffWhite(Meas(sensor, ColorRGBDisplay(100, 100, 100), 1.0));
	m.SetOnOffBlack(Meas(sensor, ColorRGBDisplay(0, 0, 0), 1.0));
	RefreshHdrTargets(m);

	m.SetGrayScaleSize(kGraySize);
	double lv[kGraySize];
	int i;
	for ( i = 0 ; i < kGraySize ; i ++ )
		lv[i] = i * 100.0 / (kGraySize - 1);
	m.SetGrayScaleLevels(lv, kGraySize);

	for ( i = 0 ; i < kGraySize ; i ++ )
	{
		double x = m.GetGrayPercent(i, cfg->m_bUseRoundDown != FALSE, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE);
		// MT_IRE patches are never Intensity-dimmed
		m.SetGray(i, Meas(sensor, ColorRGBDisplay(x, x, x), 1.0));
	}
	m.SetOnOffBlack(m.GetGray(0));					// MeasureGrayScale: measuredColor[0]
	m.SetOnOffWhite(m.GetGray(kGraySize - 1));		// MeasureGrayScale: measuredColor[size-1]
	RefreshHdrTargets(m);							// converges (same values as bootstrap)

	CColor White = m.GetGrayScaleWhite();
	CColor Black = m.GetGrayScaleBlack();

	// dE per UpdateGrid case 0 + GetItemText grayscale branch. Black (the
	// first column) is skipped: the grid prints its dE through
	// BlackTargetReference but keeps it out of the grayscale average, and this
	// harness pins TargetMinL to 0, so neither that path nor the HLG black lift
	// in getL_EOTF is exercised here.
	double YWhite = m.GetGray(kGraySize - 1).GetY();
	for ( i = 1 ; i < kGraySize ; i ++ )
	{
		CColor aColor = m.GetGray(i);
		double x = m.GetGrayPercent(i, cfg->m_bUseRoundDown != FALSE, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE);
		int mode = cfg->m_GammaOffsetType;
		if ( cfg->m_colorStandard == sRGB ) mode = 99;
		double valy;
		if ( mode >= 4 )
		{
			double valx = GrayLevelToGrayProp(x, cfg->m_bUseRoundDown != FALSE, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE);
			valy = getL_EOTF(valx, White, Black, cfg->m_GammaRel, cfg->m_Split, mode, cfg->m_DiffuseL, cfg->m_MasterMinL, cfg->m_MasterMaxL, cfg->m_TargetMinL, cfg->m_TargetMaxL, cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma, cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1);
			valy = min(valy, cfg->m_TargetMaxL);
		}
		else
		{
			double valx = GrayLevelToGrayProp(x, cfg->m_bUseRoundDown != FALSE, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE);	// Offset = 0
			valy = pow(valx, cfg->m_GammaRef);
		}

		ColorxyY tmpColor(GetColorReference().GetWhite());
		tmpColor[2] = ( mode == 5 ) ? valy * 100. / YWhite : valy;
		CColor refColor;
		refColor.SetxyYValue(tmpColor);

		double dE = aColor.GetDeltaE(YWhite, refColor, 1.0, GetColorReference(), cfg->m_dE_form, true,
									 cfg->m_GammaOffsetType == 5 ? 3 : cfg->gw_Weight);
		stat.Add(dE, "gray %d%% (code %.4f%%)", i * 10, x);
	}
}

// Primaries + secondaries + white/black rows: the sweeps' own patches
// (CMeasure::BuildPrimarySecondaryColors), so the harness checks the codes
// the sweeps and the test-window preview send. NULL generator: the
// manual-DVD Mascior 50.00 white is not modeled here.
static void RunPrimaries ( const Combo & c, CMeasure & m, CSimulatedSensor & sensor, FamStat & stat )
{
	ColorRGBDisplay GenColors[8];
	m.BuildPrimarySecondaryColors ( NULL, GenColors );

	// MT_PRIMARY/MT_SECONDARY patches (incl. the white anchor) are dimmed by
	// the window Intensity on the real wire.
	int i;
	for ( i = 0 ; i < 3 ; i ++ )
		m.SetPrimary(i, Meas(sensor, GenColors[i], c.intensity));
	for ( i = 3 ; i < 6 ; i ++ )
		m.SetSecondary(i - 3, Meas(sensor, GenColors[i], c.intensity));
	m.SetPrimeWhite(Meas(sensor, GenColors[6], c.intensity));

	// dE per UpdateGrid case 1 (j = 0..6; the black row has no reference)
	for ( int j = 0 ; j < 7 ; j ++ )
	{
		CColor aColor, refColor;
		double YWhite = m.GetPrimeWhite().GetY();
		if ( j < 3 )
		{
			aColor = m.GetPrimary(j);
			refColor = m.GetRefPrimary(j);
		}
		else if ( j < 6 )
		{
			aColor = m.GetSecondary(j - 3);
			refColor = m.GetRefSecondary(j - 3);
		}
		else
		{
			refColor = GetColorReference().GetWhite();
			aColor = m.GetPrimeWhite();
			YWhite = aColor.GetY();
		}
		// No 105.95640 rescale here: UpdateGrid's HDR block (~4219) only
		// covers displayMode 5..11 - primaries references are already
		// self-scaled (GetRefPrimary applies GetHDRRefScale internally for
		// the pseudo-spaces).

		static const char * names[7] = { "red", "green", "blue", "yellow", "cyan", "magenta", "white" };
		double dE = GridColorDE(m, aColor, refColor, YWhite, 1, j + 1, kSatSize);
		stat.Add(dE, "%s", names[j]);
	}
}

// Six saturation sweeps at one stimulus level.
static void RunSats ( const Combo & c, CMeasure & m, CSimulatedSensor & sensor, double stim, FamStat & stat, FamStat & convStat )
{
	CColorHCFRConfig * cfg = GetConfig();
	bool special = ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb );
	static const char * names[6] = { "red", "green", "blue", "yellow", "cyan", "magenta" };
	static const bool flags[6][3] =
	{
		{ true,false,false }, { false,true,false }, { false,false,true },
		{ true,true,false }, { false,true,true }, { true,false,true },
	};

	m.SetSaturationSize(kSatSize);
	// Loop invariants, hoisted exactly as C3DColorView::BuildScene hoists them.
	double YWhite = GridYWhite(m, special, false);
	ColorDENorm norm = m.GetColorDENorm(5);	// same for every saturation mode
	for ( int s = 0 ; s < 6 ; s ++ )
	{
		ColorRGBDisplay GenColors[kSatSize];
		GenerateSaturationColors(GetColorReference(), GenColors, kSatSize, flags[s][0], flags[s][1], flags[s][2],
								 cfg->m_GammaOffsetType, stim, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE);
		for ( int j = 0 ; j < kSatSize ; j ++ )
		{
			// MT_SAT_* patches are Intensity-dimmed on the real wire
			CColor aColor = Meas(sensor, GenColors[j], c.intensity);
			CColor refColor = m.GetRefSat(s, (double)j / (double)(kSatSize - 1), special, stim);
			ConvCheck(m, aColor, refColor, YWhite, norm, 5 + s, j + 1, kSatSize, convStat, names[s], j);
			// Only the 100% sweep feeds the white-source replays: the 75% sweep
			// exercises the same normalization with a different reference, so
			// keeping both would double the replay cost for no new convention.
			if ( stim >= 1.0 )
				KeepConvSample(aColor, refColor, 5 + s, j + 1, names[s], j);
			if ( cfg->m_GammaOffsetType == 5 )
				ScaleXYZ(refColor, PaneRefScale(m, false));	// UpdateGrid ~4313
			double dE = GridColorDE(m, aColor, refColor, YWhite, 5 + s, j + 1, kSatSize);
			stat.Add(dE, "%s sat %d%% stim %.0f%%", names[s], j * 25, stim * 100.);
		}
	}
}

// One color-checker set (GCD 24 or AXIS 71).
static void RunCC ( const Combo & c, CMeasure & m, CSimulatedSensor & sensor, CCPatterns ccMode, int count, FamStat & stat, FamStat & convStat )
{
	CColorHCFRConfig * cfg = GetConfig();
	cfg->m_CCMode = ccMode;

	ColorRGBDisplay GenColors[128];
	if ( !GenerateCC24Colors(GetColorReference(), GenColors, ccMode, cfg->m_GammaOffsetType,
							 cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE) )
	{
		stat.Add(999.0, "GenerateCC24Colors failed for mode %d", (int)ccMode);
		return;
	}

	// UpdateGrid's default-case YWhite, including the CC-only sub-90%-stimulus
	// fallback - see GridYWhite. Omitting the special-standard selection here
	// would normalize HDTVa/b CC dE by the 75% PrimeWhite instead of peak white
	// and diverge from the grid.
	bool special = ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb );
	double YWhite = GridYWhite(m, special, true);
	bool mascior = IsMasciorCC(ccMode);
	ColorDENorm norm = m.GetColorDENorm(11);

	for ( int j = 0 ; j < count ; j ++ )
	{
		// CC patches are NOT in GDIGenerator's Intensity-dimmed pattern types
		CColor aColor = Meas(sensor, GenColors[j], 1.0);
		CColor refColor;
		m.GetRefCC24Sat(j, refColor);
		ConvCheck(m, aColor, refColor, YWhite, norm, 11, j + 1, kSatSize, convStat, "patch", j);
		// One CC set feeds the replays (the GCD run, which is also the CC mode
		// left active afterwards - see RunConvWhite), stratified every 4th
		// patch: a white-source split shows on every patch, so the replay only
		// needs a spread across the luminance range, not all 24.
		if ( ccMode == GCD && (j % 4) == 0 )
			KeepConvSample(aColor, refColor, 11, j + 1, "patch", j);
		if ( cfg->m_GammaOffsetType == 5 )
			ScaleXYZ(refColor, PaneRefScale(m, mascior));	// UpdateGrid ~4313-4333
		double dE = GridColorDE(m, aColor, refColor, YWhite, 11, j + 1, kSatSize);
		stat.Add(dE, "patch %d (%.2f/%.2f/%.2f%%)", j, GenColors[j][0], GenColors[j][1], GenColors[j][2]);
	}

	cfg->m_CCMode = GCD;
}

/////////////////////////////////////////////////////////////////////////////
// FAM_CONVW: the same pane-vs-viewer comparison with the measured whites
// pulled OFF their theoretical values, and off EACH OTHER.
//
// This is coverage gap 1. With the ideal sensor the measured prime white lands
// exactly on TmDiffuseWhiteNits (the 50.22831% wire code and the helper's
// snapped 0.5022283 reach the same grid code on all four grids), so every
// candidate white - prime, ON/OFF, grayscale top, theoretical tmWhite - has
// the SAME value and a consumer normalizing by the wrong one is invisible.
// That is exactly how the 3D viewer shipped a ~1% dE offset against the grid
// (grid 8.80 vs viewer 8.72 on a display 3.5% below target).
//
// The perturbation is applied to the STORED whites rather than to the sensor:
// both consumers read the same CMeasure, so a differential check only needs
// the state to differ, and scaling the three whites by DIFFERENT factors makes
// them mutually distinguishable - a consumer reading prime where the grid
// reads ON/OFF (or the theoretical white) cannot hide behind a common factor.
// A real display cannot have its grayscale top and its ON/OFF white disagree;
// that is deliberate, and it is why this family asserts only the differential,
// never dE ~ 0.
//
// The gains are otherwise arbitrary; 0.965 on prime white reproduces the
// 3.5%-low display that surfaced the original bug.
// Only two whites are perturbed. A third gain on the grayscale TOP was
// dropped: that white is read only through GetColorDEWhiteY's Mascior branch,
// and RunCC restores m_CCMode = GCD before this runs, so it was inert - it
// changed no computed value and gave the false impression that this family
// locks the Mascior white source. Covering that source needs a Mascior CC set
// in the matrix (ACCURACYTEST.md coverage gap 3).
static const double kPrimeWhiteGain = 0.965;
static const double kOnOffWhiteGain = 0.982;

// The sub-90%-stimulus override, both directions, on a document whose ON/OFF
// white is the constructor's placeholder - the state a standalone display
// profile starts in, and the one the whole m_bOnOffWhiteMeasured gate exists for.
//
// The perturbation family above cannot reach it: its gains put the ratio at
// 0.965/0.982 = 0.983, and the only combos where the ratio does drop below 0.9
// are HDTVa/HDTVb, where bSpecial has already selected the on/off white so the
// override is a no-op. So before this, deleting the gate from EITHER
// GetColorDEWhiteY or GridYWhite left the whole 834-combo run unchanged.
//
// Asserting the VALUE and not just pane/viewer agreement is the point: the two
// are mirrors, so a gate deleted from both would still agree - on the wrong
// white. Case 1 pins "unmeasured on/off white does NOT override a real prime
// white", case 2 pins "a measured one still does".
static void CheckSub90Override ( FamStat & stat )
{
	CColorHCFRConfig * cfg = GetConfig();
	// The override is SDR-only and never fires for the special standards.
	if ( cfg->m_GammaOffsetType == 5 )
		return;
	if ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb )
		return;

	// Fresh CMeasure: both whites are the ctor placeholder at m_TargetMaxL and
	// BOTH flags are FALSE. That state is not reachable through the public
	// setters - SetOnOffWhite derives the flag from isValid() - which is exactly
	// why this case needs its own CMeasure rather than perturbing the shared one.
	CMeasure m;
	const double yOnOff = m.GetOnOffWhite().GetY();
	if ( !( yOnOff > 0.0 ) )
		return;

	// A real prime white 20% below the placeholder: ratio 0.8, comfortably under
	// the 0.9 threshold, so the override is armed in both cases below.
	const double yPrime = yOnOff * 0.8;
	CColor prime;
	prime.SetXYZValue(ColorXYZ(yPrime * 0.95047, yPrime, yPrime * 1.08883));
	m.SetPrimeWhite(prime);

	// Case 1: on/off white never measured -> the override must NOT fire.
	double gridY = GridYWhite(m, false, true);
	double paneY = m.GetColorDEWhiteY(false, true, false);
	if ( fabs(gridY - yPrime) > 1e-6 || fabs(paneY - yPrime) > 1e-6 )
		stat.Add(999.0, "sub90 override fired on an UNMEASURED on/off white "
						"(grid %.4f, pane %.4f, want prime %.4f)", gridY, paneY, yPrime);

	// Case 2: same numbers, on/off white now a reading -> the override must fire.
	m.SetOnOffWhite(m.GetOnOffWhite());		// same value, but now flagged measured
	gridY = GridYWhite(m, false, true);
	paneY = m.GetColorDEWhiteY(false, true, false);
	if ( fabs(gridY - yOnOff) > 1e-6 || fabs(paneY - yOnOff) > 1e-6 )
		stat.Add(999.0, "sub90 override did NOT fire on a MEASURED on/off white "
						"(grid %.4f, pane %.4f, want on/off %.4f)", gridY, paneY, yOnOff);
}

// The load path re-derives both white-was-measured flags for every pre-21 file
// by recognising the constructor's placeholders by value. Pin both directions at
// this combo's m_TargetMaxL: the ctor's own whites must match (or a reopened
// document reads them as measured again and the sub-90 override returns), and a
// white a hair off the signature must not (or a real reading is discarded on
// reload).
static void CheckPlaceholderSignature ( FamStat & stat )
{
	CMeasure m;
	if ( ! CMeasure::IsPlaceholderWhite(m.GetPrimeWhite(), false) )
		stat.Add(999.0, "ctor prime-white placeholder not recognised by IsPlaceholderWhite");
	if ( ! CMeasure::IsPlaceholderWhite(m.GetOnOffWhite(), true) )
		stat.Add(999.0, "ctor on/off-white placeholder not recognised by IsPlaceholderWhite");

	CColor p = m.GetPrimeWhite(), o = m.GetOnOffWhite();
	ColorXYZ pv = p.GetXYZValue(), ov = o.GetXYZValue();
	p.SetXYZValue(ColorXYZ(pv[0] * 1.0001, pv[1], pv[2]));
	o.SetXYZValue(ColorXYZ(ov[0] * 1.0001, ov[1], ov[2]));
	if ( CMeasure::IsPlaceholderWhite(p, false) || CMeasure::IsPlaceholderWhite(o, true) )
		stat.Add(999.0, "a non-placeholder white matched the placeholder signature");
}

// Both recalibration walks return the count the "N measurement(s) have no raw
// sensor reading" notice shows, and a single-matrix walk that returns 0 re-arms
// the sensor's RawlessReadingsState. Pin that count: the constructor's
// placeholders (top gray slot, on/off black) are not readings, and a reading
// held in two slots (the active saturation level and its m_satLevelStore entry,
// the live color-checker array and its master band, a grayscale black and its
// on/off copy) is one reading. Each case runs on its own fresh CMeasure, with
// identity matrices, so only the count is under test.
static int RawlessWalk ( CMeasure & m, bool bBodner )
{
	if ( bBodner )
	{
		Matrix raw[3] = { Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3) };
		Matrix cal[3] = { Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3) };
		return m.ApplySensorBodnerRecalibration(raw, cal);
	}
	return m.ApplySensorAdjustmentMatrix(Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3), false);
}

static CColor RawlessReading ( double x, double y, double z )
{
	CColor c;
	c.SetXYZValue(ColorXYZ(x, y, z));	// no SetRawXYZValue: a pre-raw or hand-edited value
	return c;
}

static CColor RawReading ( double x, double y, double z )
{
	CColor c = RawlessReading(x, y, z);
	c.SetRawXYZValue(ColorXYZ(x, y, z));
	return c;
}

static void CheckRawlessSkipCount ( FamStat & stat )
{
	for ( int w = 0; w < 2; w++ )
	{
		const bool bBodner = ( w == 1 );
		const char * name = bBodner ? "Bodner" : "single-matrix";

		// 1. Fresh document: only placeholders are left raw-less.
		{
			CMeasure m;
			if ( ! CMeasure::IsRawlessPlaceholder(m.GetGray(m.GetGrayScaleSize()-1), false)
				|| ! CMeasure::IsRawlessPlaceholder(m.GetOnOffBlack(), true) )
				stat.Add(999.0, "ctor gray-top / on-off-black placeholder not recognised by IsRawlessPlaceholder");
			int n = RawlessWalk(m, bBodner);
			if ( n != 0 )
				stat.Add(999.0, "%s walk counted %d raw-less readings in a fresh document (want 0)", name, n);
		}

		// 2. Primaries and white measured (they carry raw), black left at the
		// placeholder: nothing is skipped, so a stranded state re-arms.
		{
			CMeasure m;
			m.SetRedPrimary(RawReading(41.0, 21.0, 2.0));
			m.SetGreenPrimary(RawReading(36.0, 72.0, 12.0));
			m.SetBluePrimary(RawReading(18.0, 7.0, 95.0));
			m.SetPrimeWhite(RawReading(95.0, 100.0, 109.0));
			int n = RawlessWalk(m, bBodner);
			if ( n != 0 )
				stat.Add(999.0, "%s walk counted %d raw-less readings with primaries+white measured (want 0)", name, n);
			RawlessReadingsState s;
			s.MatrixSetWithoutWalk();
			s.SingleMatrixWalked(n);
			if ( ! bBodner && ! s.ComposeOntoRawless() )
				stat.Add(999.0, "RawlessReadingsState did not re-arm after a walk with nothing to skip");
		}

		// 3. One raw-less reading in each mirrored pair: counted once each.
		{
			CMeasure m;
			CColor sat = RawlessReading(30.0, 20.0, 5.0);
			m.SetRedSat(0, sat);
			m.GetSatLevelCount();	// mirrors the active level into m_satLevelStore
			CColor cc = RawlessReading(12.0, 11.0, 9.0);
			m.SetCC24Sat(0, cc);
			m.SetCC24MasterSat(0, cc);
			CColor black = RawlessReading(0.031, 0.033, 0.034);
			m.SetGray(0, black);
			m.SetOnOffBlack(black);
			int n = RawlessWalk(m, bBodner);
			if ( n != 3 )
				stat.Add(999.0, "%s walk counted %d raw-less readings for 3 mirrored ones (want 3)", name, n);
		}

		// 4. A raw-less black a hair off the placeholder signature is a reading.
		{
			CMeasure m;
			ColorXYZ v = m.GetOnOffBlack().GetXYZValue();
			double y = v[1] > 0.0 ? v[1] : 0.05;
			m.SetOnOffBlack(RawlessReading(y * 0.95047 * 1.0001, y, y * 1.08833));
			if ( CMeasure::IsRawlessPlaceholder(m.GetOnOffBlack(), true) )
				stat.Add(999.0, "a non-placeholder black matched the placeholder signature");
			int n = RawlessWalk(m, bBodner);
			if ( n != 1 )
				stat.Add(999.0, "%s walk counted %d for one raw-less on/off black (want 1)", name, n);
		}
	}
}

// The sweep-start confirmation's data test (CMeasure::SweepOverwritesData; the
// rule is libHCFR/SweepConfirmRule.h, its engine ColorMathTest T52). Pinned on
// real CMeasure objects: a fresh document holds no data for any sweep; one
// reading answers TRUE for exactly the masks that name its slot; the
// constructor placeholders - including a flagged on/off white holding the
// prime placeholder and the gray top holding the on/off one - and the black
// override's synthetic black (no raw, the user's Y) are not data; a real black
// under the override (raw, or another Y) is.
static void ExpectSweepData ( FamStat & stat, CMeasure & m, const char * what, unsigned int named )
{
	using namespace SweepConfirmRule;
	static const unsigned int bits[16] = { S_GRAY, S_NEARBLACK, S_NEARWHITE, S_PRIMARIES, S_SECONDARIES,
		S_PRIMEWHITE, S_ONOFFBLACK, S_ONOFFWHITE, S_ANSI, S_SAT_RED, S_SAT_GREEN, S_SAT_BLUE,
		S_SAT_YELLOW, S_SAT_CYAN, S_SAT_MAGENTA, S_CC24 };
	for ( int k = 0 ; k < 16 ; k ++ )
	{
		bool want = ( bits[k] & named ) != 0;
		bool got = m.SweepOverwritesData(bits[k]) != FALSE;
		if ( got != want )
			stat.Add(999.0, "sweep data: %s: series 0x%04X answers %s (want %s)", what, bits[k], got ? "data" : "no data", want ? "data" : "no data");
	}
	bool wantAll = ( named != 0 );
	if ( ( m.SweepOverwritesData(FullRun(2, true)) != FALSE ) != wantAll )
		stat.Add(999.0, "sweep data: %s: the full run answers %s", what, wantAll ? "no data" : "data");
}

static void CheckSweepOverwritesData ( FamStat & stat )
{
	using namespace SweepConfirmRule;
	CColorHCFRConfig * cfg = GetConfig();
	const CCPatterns savedCC = cfg->m_CCMode;
	cfg->m_CCMode = GCD;

	{ CMeasure m; ExpectSweepData(stat, m, "fresh document", 0); }
	{ CMeasure m; m.SetGray(3, RawReading(20, 21, 22)); ExpectSweepData(stat, m, "one gray reading", S_GRAY); }
	{ CMeasure m; m.SetOnOffWhite(RawReading(95, 100, 108)); ExpectSweepData(stat, m, "on/off white reading", S_ONOFFWHITE); }
	{ CMeasure m; m.SetOnOffBlack(RawReading(0.05, 0.06, 0.07)); ExpectSweepData(stat, m, "on/off black reading", S_ONOFFBLACK); }
	{ CMeasure m; m.SetPrimeWhite(RawReading(94, 99, 107)); ExpectSweepData(stat, m, "prime white reading", S_PRIMEWHITE); }
	{ CMeasure m; m.SetNearBlack(1, RawReading(0.5, 0.5, 0.6)); ExpectSweepData(stat, m, "near black reading", S_NEARBLACK); }
	{ CMeasure m; m.SetRedSat(2, RawReading(10, 5, 1)); ExpectSweepData(stat, m, "red saturation reading", S_SAT_RED); }

	// the color checker: the active set's master band only
	{
		CMeasure m;
		cfg->m_CCMode = MCD;
		m.SetCC24MasterSat(CMeasure::CC24MasterBandBase(MCD) + 5, RawReading(30, 31, 32));
		ExpectSweepData(stat, m, "MCD band reading, MCD active", S_CC24);
		cfg->m_CCMode = USER;
		ExpectSweepData(stat, m, "MCD band reading, USER active", 0);
		m.SetCC24MasterSat(CMeasure::CC24MasterBandBase(USER) + CMeasure::CC24MasterBandSize(USER) - 1, RawReading(40, 41, 42));
		ExpectSweepData(stat, m, "USER band reading at the band's last slot", S_CC24);
		cfg->m_CCMode = GCD;
		ExpectSweepData(stat, m, "MCD and USER band readings, GCD active", 0);
		cfg->m_CCMode = MCD;
		ExpectSweepData(stat, m, "back to MCD", S_CC24);
		cfg->m_CCMode = GCD;
	}

	// placeholders
	{
		CMeasure m;
		CColor prime = m.GetPrimeWhite();		// the constructor's prime placeholder
		m.SetOnOffWhite(prime);					// flagged measured, holding a placeholder
		if ( ! m.IsOnOffWhiteMeasured() )
			stat.Add(999.0, "sweep data: setup: SetOnOffWhite did not flag the white measured");
		ExpectSweepData(stat, m, "flagged on/off white holding the prime placeholder", 0);
	}
	{
		CMeasure m;
		m.SetGray(m.GetGrayScaleSize()-1, m.GetOnOffWhite());	// what the graphers copy there
		ExpectSweepData(stat, m, "gray top holding the on/off white placeholder", 0);
	}
	{
		CMeasure m;
		m.SetPrimeWhite(m.GetOnOffWhite());	// a version 8 file's prime white
		ExpectSweepData(stat, m, "flagged prime white holding the on/off placeholder", 0);
	}

	// the black override
	{
		CMeasure m;
		m.m_bOverRideBlack = TRUE;
		m.m_userBlack = CColor(ColorXYZ(0.05*.95047, 0.05, 0.05*1.0883));	// as CheckBlackOverride builds it
		m.SetGray(0, m.m_userBlack);
		m.SetNearBlack(0, m.m_userBlack);
		m.SetOnOffBlack(m.m_userBlack);
		ExpectSweepData(stat, m, "override on, synthetic black in gray 0, near black 0, on/off black", 0);
		// as the app holds it after re-deriving X and Z: same Y, no raw
		const CColor rederived(ColorXYZ(0.047523464475027963, 0.05, 0.054448524048047453));
		m.SetGray(0, rederived);
		m.SetNearBlack(0, rederived);
		m.SetOnOffBlack(rederived);
		ExpectSweepData(stat, m, "override on, re-derived synthetic black (same Y, no raw)", 0);
		m.SetNearBlack(0, CColor(ColorXYZ(0.0475, 0.0501, 0.0544)));
		ExpectSweepData(stat, m, "override on, raw-less black of another Y in near black 0", S_NEARBLACK);
		m.SetNearBlack(0, m.m_userBlack);
		m.SetGray(0, RawReading(0.05*.95047, 0.05, 0.05*1.0883));
		ExpectSweepData(stat, m, "override on, real black in gray 0", S_GRAY);
	}
	{
		CMeasure m;
		m.m_bOverRideBlack = TRUE;
		m.m_userBlack = CColor(ColorXYZ(0.05*.95047, 0.05, 0.05*1.0883));
		m.SetOnOffBlack(RawReading(0.02, 0.021, 0.023));
		m.SetNearBlack(0, RawReading(0.02, 0.021, 0.023));
		ExpectSweepData(stat, m, "override on, real on/off and near blacks", S_ONOFFBLACK | S_NEARBLACK);
	}

	cfg->m_CCMode = savedCC;
}

// The user patch set collection's document-side contracts. Run once per process,
// not per combo: none of this depends on the combo's configuration. USER_BAND is
// the USER band base of the master array (USER_BAND_BASE in Measure.cpp).
static const int USER_BAND = RANDOM250 * 100 + 250 + 500;

static CUserPatchSet PatchSetOf ( const char * name, int nRows )
{
	CUserPatchSet s;
	s.name = name;
	s.rows.resize(nRows);
	for ( int i = 0 ; i < nRows ; i ++ )
	{
		s.rows[i].patch = i + 1;
		s.rows[i].r = s.rows[i].g = s.rows[i].b = 16 + i;
	}
	s.measures.assign(nRows, noDataColor);
	return s;
}

static void CheckUserPatchSets ( FamStat & stat )
{
	static bool s_bDone = false;
	if ( s_bDone )
		return;
	s_bDone = true;

	Matrix doubled = Matrix::IdentityMatrix(3) * 2.0;

	// Both recalibration walks reach a set that is not in the USER band. The
	// active set shares its first raw reading, so the band's result is the expected
	// value whatever the walk's formula. Each set has one raw-less reading: the
	// inactive one counts, and the active one counts once (the band), not twice.
	for ( int w = 0; w < 2; w++ )
	{
		const bool bBodner = ( w == 1 );
		const char * name = bBodner ? "Bodner" : "single-matrix";
		CMeasure m;
		CUserPatchSet a = PatchSetOf("a", 2), b = PatchSetOf("b", 2);
		a.measures[0] = RawReading(10.0, 20.0, 30.0);
		a.measures[1] = RawlessReading(1.0, 2.0, 3.0);
		b.measures[0] = RawReading(10.0, 20.0, 30.0);
		b.measures[1] = RawlessReading(4.0, 5.0, 6.0);
		int ia = m.AddUserPatchSet(a);
		int ib = m.AddUserPatchSet(b);
		ia = ( ib == 0 ) ? 1 : 0;
		m.ActivateUserPatchSet(ib);
		const double before = m.GetUserPatchSet(ia)->measures[0].GetXYZValue()[1];
		int n;
		if ( bBodner )
		{
			Matrix raw[3] = { Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3), Matrix::IdentityMatrix(3) };
			Matrix cal[3] = { doubled, doubled, doubled };
			n = m.ApplySensorBodnerRecalibration(raw, cal);
		}
		else
			n = m.ApplySensorAdjustmentMatrix(doubled, doubled, false);
		const double band = m.GetCC24MasterSat(USER_BAND).GetXYZValue()[1];
		const double after = m.GetUserPatchSet(ia)->measures[0].GetXYZValue()[1];
		if ( band == before )
			stat.Add(999.0, "%s walk left the USER band alone", name);
		if ( after != band )
			stat.Add(999.0, "%s walk: inactive set reads Y %.6f, the band %.6f", name, after, band);
		if ( n != 2 )
			stat.Add(999.0, "%s walk counted %d raw-less readings over two sets (want 2)", name, n);
	}

	// A raw-less reading only an inactive set holds keeps a stranded state stranded.
	{
		CMeasure m;
		CUserPatchSet a = PatchSetOf("a", 1), b = PatchSetOf("b", 1);
		a.measures[0] = RawlessReading(1.0, 2.0, 3.0);
		m.AddUserPatchSet(a);
		m.ActivateUserPatchSet(m.AddUserPatchSet(b));
		RawlessReadingsState s;
		s.MatrixSetWithoutWalk();
		s.SingleMatrixWalked(m.ApplySensorAdjustmentMatrix(doubled, doubled, false));
		if ( s.ComposeOntoRawless() )
			stat.Add(999.0, "a raw-less reading in an inactive set let RawlessReadingsState re-arm");
	}

	// The size projection counts the unmeasured rows of every set, not only the
	// new one: a list that fits only until an older set is measured is refused.
	{
		CUserPatchSet a = PatchSetOf("a", 100), cand = PatchSetOf("c", 10);
		CMeasure m0, m1;
		ULONGLONG alone = m0.ProjectedUserPatchSetTrailerBytes(cand, -1);
		std::vector<CUserPatchSet> trial;
		trial.push_back(cand);
		ULONGLONG perRow = ( alone - MeasureTrailerBytes(trial, -1) ) / 10;
		m1.AddUserPatchSet(a);
		trial.insert(trial.begin(), a);
		ULONGLONG want = MeasureTrailerBytes(trial, -1) + 110 * perRow;
		ULONGLONG got = m1.ProjectedUserPatchSetTrailerBytes(cand, -1);
		if ( got != want )
			stat.Add(999.0, "projection %I64u bytes, want %I64u (110 unmeasured rows of %I64u each)", got, want, perRow);
	}

	// A definition alone past the cap is an answer, not an exception out of the
	// import. 10000 rows with 7000-byte names: 70 MB against the 64 MB cap.
	{
		CMeasure m;
		CUserPatchSet huge = PatchSetOf("huge", MAX_USER_CC_PATCH_SIZE);
		for ( size_t i = 0 ; i < huge.rows.size() ; i ++ )
			huge.rows[i].name.assign(7000, 'n');
		try
		{
			ULONGLONG n = m.ProjectedUserPatchSetTrailerBytes(huge, -1);
			if ( n <= kMaxExtensionBytes )
				stat.Add(999.0, "a 70 MB definition projected to %I64u bytes", n);
		}
		catch ( CArchiveException * e )
		{
			e->Delete();
			stat.Add(999.0, "the size projection threw on a definition past the cap");
		}
	}

	// m_CCStr follows the active set: GetInfoString quotes it on every activation.
	{
		CMeasure m;
		CUserPatchSet a = PatchSetOf("a", 1), b = PatchSetOf("b", 1);
		a.measures[0] = RawReading(10.0, 20.0, 30.0);
		int ia = m.AddUserPatchSet(a);
		int ib = m.AddUserPatchSet(b);
		ia = ( ib == 0 ) ? 1 : 0;
		m.ActivateUserPatchSet(ia);
		if ( m.GetInfoString().Find(m.GetCCStr()) < 0 )
			stat.Add(999.0, "info string does not carry the sweeps of the set just activated");
		m.ActivateUserPatchSet(ib);
		if ( m.GetInfoString().Find(m.GetCCStr()) < 0 )
			stat.Add(999.0, "info string still claims the sweeps of the set just left");
	}

	// Readings with no usable definition become a set the grid can show: one row
	// per reading at least, each driving the reading's own stimulus when it has one.
	{
		std::vector<CsvPatchRow> csv;
		CString userPath;
		int nCsv = -1;
		if ( ResolveCCSetPath(USER, userPath, NULL) )
			nCsv = ReadCsvPatchRows(userPath, csv, MAX_USER_CC_PATCH_SIZE, NULL, NULL);
		const int nShort = ( nCsv > 0 ? nCsv : 0 ) + 2;	// more readings than any file row
		CMeasure m;
		for ( int i = 0 ; i < nShort ; i ++ )
		{
			CColor c = RawlessReading(1.0 + i, 2.0, 3.0);
			if ( i == 1 )
				c.SetStimulusValue(ColorRGBDisplay(50.0, 25.0, 75.0));
			m.SetCC24MasterSat(USER_BAND + i, c);
		}
		m.MigrateLegacyUserBand();
		CUserPatchSet * s = m.GetActiveUserPatchSet();
		if ( s == NULL )
			stat.Add(999.0, "migration left no active set");
		else
		{
			if ( (int) s->rows.size() < nShort )
				stat.Add(999.0, "migration: %d rows for %d readings", (int) s->rows.size(), nShort);
			else
			{
				const int want = CsvPercentToCode(50.0, s->bits, s->range);
				if ( s->rows[1].r != want )
					stat.Add(999.0, "migration: row 1 drives %d, its reading's stimulus is code %d", s->rows[1].r, want);
			}
			if ( (int) s->measures.size() != nShort || ! s->measures[nShort - 1].isValid() )
				stat.Add(999.0, "migration lost a reading");
		}

		// A file with more rows than the readings still defines them.
		if ( nCsv >= 2 )
		{
			CMeasure m2;
			m2.SetCC24MasterSat(USER_BAND, RawlessReading(1.0, 2.0, 3.0));
			m2.MigrateLegacyUserBand();
			CUserPatchSet * s2 = m2.GetActiveUserPatchSet();
			if ( s2 == NULL || (int) s2->rows.size() != nCsv )
				stat.Add(999.0, "migration: one reading, %d file rows, set has %d rows", nCsv, s2 ? (int) s2->rows.size() : -1);
		}
	}
}

static void RunConvWhite ( CMeasure & m, FamStat & stat )
{
	CColorHCFRConfig * cfg = GetConfig();
	bool special = ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb );

	// Independent of the perturbation below (it builds its own CMeasure), so run
	// it before the no-samples bail-out - every combo gets the gate checked.
	CheckSub90Override(stat);
	CheckPlaceholderSignature(stat);
	CheckRawlessSkipCount(stat);
	CheckSweepOverwritesData(stat);
	CheckUserPatchSets(stat);

	if ( s_nConvSamples == 0 )
		return;

	CColor savePrime = m.GetPrimeWhite();
	CColor saveOnOff = m.GetOnOffWhite();

	CColor p = savePrime; ScaleXYZ(p, kPrimeWhiteGain); m.SetPrimeWhite(p);
	CColor o = saveOnOff; ScaleXYZ(o, kOnOffWhiteGain); m.SetOnOffWhite(o);

	// Deliberately NO RefreshHdrTargets here: leaving m_TargetMaxL (and with it
	// tmWhite / GetHDRRefScale) at its converged value is what DECOUPLES the
	// measured white from the theoretical one. Refreshing would drag the
	// theoretical white along and restore the accidental equality.

	// UpdateGrid's YWhite recomputed from the PERTURBED state, plus the matching
	// shared normalization - one pair for saturation samples, one for CC samples.
	double YWhiteSat = GridYWhite(m, special, false);
	double YWhiteCC  = GridYWhite(m, special, true);
	ColorDENorm normSat = m.GetColorDENorm(5);
	ColorDENorm normCC  = m.GetColorDENorm(11);

	for ( int i = 0 ; i < s_nConvSamples ; i ++ )
	{
		const ConvSample & s = s_convSamples[i];
		bool bCC = ( s.displayMode == 11 );
		ConvCheck(m, s.meas, s.ref, bCC ? YWhiteCC : YWhiteSat, bCC ? normCC : normSat,
				  s.displayMode, s.nCol, kSatSize, stat, s.name, s.idx);
	}

	m.SetPrimeWhite(savePrime);
	m.SetOnOffWhite(saveOnOff);
}

/////////////////////////////////////////////////////////////////////////////
// FAM_CONVNW: a saturation sweep with NO grayscale and NO primaries run.
//
// Coverage gap 5: the matrix always runs gray -> primaries -> sat/CC, so
// PrimeWhite and OnOffWhite are always valid and neither the grid's
// m_TargetMaxL fallback (MainView.cpp ~3699-3706) nor GetColorDEWhiteY's
// matching fallback is ever reached. A user who measures a saturation sweep
// first hits exactly this state. The wire-model dE is meaningless here (the
// references are normalized by a white that was never measured), so this
// family asserts only the pane/viewer agreement - and that nothing produces a
// NaN, which is what an unguarded divide by a missing white looks like.
static void RunConvNoWhite ( const Combo & c, CSimulatedSensor & sensor, FamStat & stat )
{
	CColorHCFRConfig * cfg = GetConfig();
	bool special = ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb );
	static const char * names[6] = { "red", "green", "blue", "yellow", "cyan", "magenta" };
	static const bool flags[6][3] =
	{
		{ true,false,false }, { false,true,false }, { false,false,true },
		{ true,true,false }, { false,true,true }, { true,false,true },
	};

	// A default-constructed CMeasure is NOT white-less: the constructor
	// pre-loads m_PrimeWhite, m_OnOffWhite and the grayscale top to plausible
	// display values at Y = m_TargetMaxL (Measure.cpp ~203, ~223-225), and
	// isValid() only rejects components <= -1.0 - so all three read as
	// measured. Invalidating the two whites explicitly is what actually
	// reaches the missing-white path; without it this family silently tested
	// nothing, because the ctor's Y happens to equal the m_TargetMaxL the pane
	// side falls back to, so both sides agreed for the wrong reason.
	// The gray array is deliberately left alone: GetRefSat indexes
	// GetGray(GetGrayScaleSize()-1) unguarded.
	CMeasure m;
	m.SetSaturationSize(kSatSize);
	m.SetPrimeWhite(noDataColor);
	m.SetOnOffWhite(noDataColor);

	// Both whites are now invalid, so UpdateGrid falls all the way through to
	// m_TargetMaxL (MainView.cpp ~3699-3706) and GetColorDEWhiteY must land on
	// the same fallback. Note m_TargetMaxL is whatever RefreshHdrTargets left
	// after RunGray (the measured on/off white on HDR combos), NOT the value
	// ApplyComboConfig set - which is fine, both sides read the same config.
	double YWhite = cfg->m_TargetMaxL;
	ColorDENorm norm = m.GetColorDENorm(5);

	for ( int s = 0 ; s < 6 ; s ++ )
	{
		ColorRGBDisplay GenColors[kSatSize];
		GenerateSaturationColors(GetColorReference(), GenColors, kSatSize, flags[s][0], flags[s][1], flags[s][2],
								 cfg->m_GammaOffsetType, 1.0, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE);
		for ( int j = 0 ; j < kSatSize ; j ++ )
		{
			CColor aColor = Meas(sensor, GenColors[j], c.intensity);
			CColor refColor = m.GetRefSat(s, (double)j / (double)(kSatSize - 1), special, 1.0);
			ConvCheck(m, aColor, refColor, YWhite, norm, 5 + s, j + 1, kSatSize,
					  stat, names[s], j);
		}
	}
}

/////////////////////////////////////////////////////////////////////////////
// FAM_FREE (freePQ): the free-measures page against the primaries and
// saturation pages under PQ (HDR10), with tone mapping off and on.
//
// Each page's own wire - BuildPrimarySecondaryColors' R, G, B, Y, C, M and
// GenerateSaturationColors' six sweeps at 100% stimulus - is read as a FREE
// measure stamped the way a PGenerator patch is (realDrive, the combo's bits
// and range, PiPercentToCode's codes) and goes through the production rule
// (CMeasure::GetFreeMeasurePageSetup / GetFreeMeasurePageDE). Two checks per
// patch, both scored as a dE:
//   reference  the free page's target in cd/m2 (reference * yWhite /
//              refWhite) against the page's own (GetRefPrimary/Secondary with
//              GetPrimaryDENorm's whites; GetRefSat * the pane's scale with
//              the grid's YWhite / tmWhite), as the dE of a reading exactly on
//              the free target, on the page's white;
//   white      a perturbed reading (ConvCheck's gains) scores the same dE on
//              the free page (production) as on the page (GridColorDE, the
//              harness's grid emulation).
// Tolerance: the default 0.05, the prim / sat100 families' own. The stamped
// reference decodes the wire codes exactly as CSimulatedSensor does (per
// channel getL_EOTF with the full parameter set), so it can be no closer to
// a page than that page's reference is to its wire - which those families
// already hold to 0.05. Where the page reference is quantized (every
// saturation step below 100%, the UHDTV3/4 primaries) both sides decode the
// same code; at the analog 100% points (the primaries page on HDTV, UHDTV,
// UHDTV2, and the 100% saturation point on those standards) the page takes
// the analog diffuse white and the stamp the code it lands on (50.22831% and
// the 0.5022283 TmDiffuseWhiteNits evaluates share a code on all four grids,
// Measure.cpp PrimaryPatchIRELevel), so agreement there is to quantization,
// expected far below 0.05.
// Skipped: the manual generator (no stamps), HDTVa / HDTVb primaries (their
// PQ primaries reference is the legacy analog one, ~70 dE off the wire: see
// kKnownFails), and HDTVa / HDTVb saturations off D65 (their fixed Rec.709 /
// D65 wire, kKnownFails).
static CColorWireSetup FreeStampFor ( const ColorRGBDisplay & pct )
{
	CColorHCFRConfig * cfg = GetConfig();
	const int bits = cfg->GetUse10bitLevels() ? 10 : 8;
	const bool lim = ( cfg->GetRGB16_235() != FALSE );
	CColorWireSetup w;
	w.realDrive = true;
	w.wireBits = bits;
	w.encodingRange = lim ? WIRE_RANGE_LIMITED : WIRE_RANGE_FULL;
	w.generatorId = WIRE_GENERATOR_GDI;
	for ( int ch = 0 ; ch < 3 ; ch ++ )
		w.wireCode[ch] = PiPercentToCode ( pct[ch], lim, bits );
	return w;
}

static void FreeCheck ( CMeasure & m, CSimulatedSensor & sensor, const ColorRGBDisplay & wire, const CColor & pageRef,
						double yWhiteIn, int displayMode, int nCol, FamStat & stat, const char * page, const char * name, int idx )
{
	CColorHCFRConfig * cfg = GetConfig();
	CColor reading = Meas ( sensor, wire, 1.0 );
	reading.SetStimulusValue ( wire );
	reading.SetWireSetup ( FreeStampFor ( wire ) );
	m.SetMeasurements ( 0, reading );
	const FreeMeasurePageSetup s = m.GetFreeMeasurePageSetup ( 0, 0.0 );
	if ( s.ref.kind != FREE_REF_COLOR || s.ref.stampKind != STAMP_COLOR || ! s.ref.hdrColorBasis
		 || ! s.reference.isValid() || ! pageRef.isValid() || s.refWhite <= 0.0 )
	{
		stat.Add ( 999.0, "%s %s %d: not a stamped color on the PQ basis (kind %d, stamp %d)", page, name, idx, s.ref.kind, s.ref.stampKind );
		return;
	}

	// The page's whites, as the grid normalizes it (GridColorDE, non-DVD).
	double pageYWhite = yWhiteIn, pageRefWhite = 1.0;
	if ( displayMode == 1 )
	{
		const PrimaryDENorm pn = m.GetPrimaryDENorm ( yWhiteIn, nCol );
		pageYWhite = pn.yWhite;
		pageRefWhite = pn.refWhite;
	}
	else
		pageRefWhite = yWhiteIn / TmDiffuseWhiteNits ( m.GetGrayScaleWhite(), m.GetGrayScaleBlack() );

	// reference: the two targets in cd/m2
	CColor tFree = s.reference;
	ScaleXYZ ( tFree, s.yWhite / s.refWhite );
	CColor tPage = pageRef;
	ScaleXYZ ( tPage, pageYWhite / pageRefWhite );
	const double dRef = tFree.GetDeltaE ( pageYWhite, tPage, pageYWhite, *s_pGridDERef, cfg->m_dE_form, false, 3 );
	stat.Add ( dRef, "%s %s %d reference (free Y %.4f vs page Y %.4f cd/m2)", page, name, idx, tFree.GetY(), tPage.GetY() );

	// white: one perturbed reading, both pages' dE
	CColor pert = reading;
	pert.SetX ( pert.GetX() * 1.07 );
	pert.SetY ( pert.GetY() * 1.05 );
	pert.SetZ ( pert.GetZ() * 1.03 );
	m.SetMeasurements ( 0, pert );
	const GridDEFigure f = m.GetFreeMeasurePageDE ( 0, 0.0 );
	const double dPage = GridColorDE ( m, pert, pageRef, yWhiteIn, displayMode, nCol, kSatSize );
	if ( ! f.shown )
		stat.Add ( 999.0, "%s %s %d: the free page shows no dE", page, name, idx );
	else
		stat.Add ( fabs ( f.dE - dPage ), "%s %s %d dE (free %.3f vs page %.3f)", page, name, idx, f.dE, dPage );
}

static void RunFreePQ ( const Combo & c, CMeasure & m, CSimulatedSensor & sensor, FamStat & stat )
{
	CColorHCFRConfig * cfg = GetConfig();
	if ( c.eotf != 5 || c.dvd || c.std == sRGB )
		return;
	const bool special = ( c.std == HDTVa || c.std == HDTVb );
	static const char * names[6] = { "red", "green", "blue", "yellow", "cyan", "magenta" };
	const int nSaved = m.GetMeasurementsSize();
	m.SetMeasurementsSize ( 1 );

	if ( ! special )
	{
		ColorRGBDisplay GenColors[8];
		m.BuildPrimarySecondaryColors ( NULL, GenColors );
		const double yPrime = m.GetPrimeWhite().GetY();		// RunPrimaries' YWhite
		for ( int j = 0 ; j < 6 ; j ++ )
		{
			const CColor pageRef = ( j < 3 ) ? m.GetRefPrimary ( j ) : m.GetRefSecondary ( j - 3 );
			FreeCheck ( m, sensor, GenColors[j], pageRef, yPrime, 1, j + 1, stat, "prim", names[j], j );
		}
	}

	if ( ! special || c.white == D65 )
	{
		static const bool flags[6][3] =
		{
			{ true,false,false }, { false,true,false }, { false,false,true },
			{ true,true,false }, { false,true,true }, { true,false,true },
		};
		const double YWhite = GridYWhite ( m, special, false );		// RunSats' YWhite
		for ( int s = 0 ; s < 6 ; s ++ )
		{
			ColorRGBDisplay GenColors[kSatSize];
			GenerateSaturationColors ( GetColorReference(), GenColors, kSatSize, flags[s][0], flags[s][1], flags[s][2],
									   cfg->m_GammaOffsetType, 1.0, cfg->GetUse10bitLevels() != FALSE, cfg->GetRGB16_235() != FALSE );
			for ( int j = 1 ; j < kSatSize ; j ++ )		// j = 0 is the white: a gray, not a color
			{
				CColor pageRef = m.GetRefSat ( s, (double)j / (double)(kSatSize - 1), special, 1.0 );
				ScaleXYZ ( pageRef, PaneRefScale ( m, false ) );	// UpdateGrid ~4313
				FreeCheck ( m, sensor, GenColors[j], pageRef, YWhite, 5 + s, j + 1, stat, "sat", names[s], j );
			}
		}
	}

	m.SetMeasurementsSize ( nSaved );
}

/////////////////////////////////////////////////////////////////////////////
// Tolerances and known-fail matching

static double TolFor ( const Combo & c, int fam )
{
	// Matched pane/viewer conventions agree to machine precision (identical
	// GetDeltaE arguments), while the legacy 105.95640 pane convention reads
	// 0.015-0.023 under 300-nit tone mapping - the default 0.05 would let a
	// convention regression back in. The white-source families need the same
	// tightness: normalizing by the wrong white moves dE by ~1%, which on a
	// ~5 dE perturbed patch is ~0.05 - exactly the default tolerance.
	if ( IsConvFamily(fam) )
		return 0.005;
	if ( c.intensity < 0.999 )
	{
		// Dimmed combos verify the Intensity CANCELLATION, which is exact
		// only for an ideal power law. Quantization (the dimmed code snaps
		// to a different grid point than the undimmed one) and the non-power
		// EOTFs (BT.1886's black lift, L*'s linear toe, sRGB's linear
		// segment) leave a real residual; it is bounded and level-dependent,
		// not a modeling error. Measured residual ceilings across the full
		// matrix: pure power law ~0.8 (8-bit dark saturation steps, where a
		// one-code snap difference moves chroma most), BT.1886/L*/
		// sRGB ~1.2 (their toes amplify the same one-code difference).
		//
		// UHDTV3/UHDTV4 under a CUSTOM white take the wider ceiling: their
		// transport-space encode quantizes a SECOND time (inner gamut ->
		// 2020 transport), so the dimmed residual tracks CODE DENSITY rather
		// than the transfer function's toe. Measured across the full matrix
		// on the custom whites - only scorable since GetRefSat's endpoints
		// stopped being hardcoded at D65 - worst 1.350 on 8b-full, 1.169 on
		// 8b-lim, 0.929 and 0.893 on the two 10-bit grids. The same patch
		// (UHDTV3 DCI 8b-full, blue sat 25%) reads 1.059 under Power2.2 and
		// 1.052 under BT.1886: one residual, and only the bucket differed -
		// which is what made the 0.9 power-law ceiling the wrong one there.
		// (Only eotf 0 is actually affected: BT.1886/L* already take 1.5,
		// and PQ/HLG have no dimmed rows - Window Intensity is SDR-only.)
		//
		// D65 is deliberately NOT widened. Those rows were never masked by
		// the deleted UHDTV3/4 known-fails (white == 999 = custom only):
		// they were scored at 0.9 before this change and still pass there,
		// so relaxing them would surrender 0.6 dE of regression sensitivity
		// on the DEFAULT white for no measured reason.
		if ( fam == FAM_PRIM || fam == FAM_SAT100 || fam == FAM_SAT75 )
			return ( c.eotf == 0 && c.std != sRGB
					 && !( ( c.std == UHDTV3 || c.std == UHDTV4 )
						   && c.white != D65 ) ) ? 0.9 : 1.5;
	}
	return 0.05;
}

static int MatchKnownFail ( const Combo & c, int fam )	// index into kKnownFails, or -1
{
	for ( int i = 0 ; i < (int)(sizeof(kKnownFails)/sizeof(kKnownFails[0])) ; i ++ )
	{
		const KnownFail & k = kKnownFails[i];
		if ( k.std != -1 && k.std != (int)c.std ) continue;
		if ( k.white == 999 ) { if ( c.white == D65 ) continue; }
		else if ( k.white != -1 && k.white != (int)c.white ) continue;
		if ( k.eotf == 57 ) { if ( c.eotf != 5 && c.eotf != 7 ) continue; }
		else if ( k.eotf != -1 && k.eotf != c.eotf ) continue;
		if ( k.family != -1 && k.family != fam ) continue;
		if ( !( k.grids & (1 << c.gridIdx) ) ) continue;
		if ( k.dvd != -1 && (k.dvd != 0) != c.dvd ) continue;
		return i;
	}
	return -1;
}

/////////////////////////////////////////////////////////////////////////////
// One combo

static void RunCombo ( const Combo & c )
{
	ApplyComboConfig(c);

	CMeasure m;
	CSimulatedSensor sensor;
	sensor.m_doOffsetError = FALSE;
	sensor.m_doGainError = FALSE;
	sensor.m_doGammaError = FALSE;
	sensor.Init(FALSE);

	FamStat stats[FAM_COUNT];
	s_nConvSamples = 0;

	// Order matters and mirrors real usage: grayscale bootstraps
	// OnOffWhite/OnOffBlack (the HLG/BT.1886 reference decode White), then
	// primaries set PrimeWhite (the sat/CC dE normalizer).
	RunGray(c, m, sensor, stats[FAM_GRAY]);
	RunPrimaries(c, m, sensor, stats[FAM_PRIM]);
	RunSats(c, m, sensor, 1.0, stats[FAM_SAT100], stats[FAM_CONV]);
	RunSats(c, m, sensor, 0.75, stats[FAM_SAT75], stats[FAM_CONV]);
	RunCC(c, m, sensor, GCD, 24, stats[FAM_CC_GCD], stats[FAM_CONV]);
	RunCC(c, m, sensor, AXIS, 71, stats[FAM_CC_AXIS], stats[FAM_CONV]);
	RunFreePQ(c, m, sensor, stats[FAM_FREE]);		// PQ only; uses the whites set above

	// White-source coverage, last: RunConvWhite mutates the stored whites (and
	// restores them), RunConvNoWhite builds its own empty CMeasure. Neither
	// must run before the wire-model families above.
	RunConvWhite(m, stats[FAM_CONVW]);
	RunConvNoWhite(c, sensor, stats[FAM_CONVNW]);

	// Manual generator: reference == wire is NOT testable. HCFR generates no
	// patches at all in this mode - the "wire" is the disc the user plays, and
	// the DVD conventions are built for the Mascior disc's 50.0% / 92.254965-nit
	// white, not for the 50.22831% code the simulated sensor is fed. The
	// wire-model families still RUN (they bootstrap the measured whites and
	// collect the convention samples) but their result is not scored; what the
	// DVD combos exist to check is the convention families, which compare two
	// consumers reading the same state.
	if ( c.dvd )
	{
		for ( int f = 0 ; f < FAM_COUNT ; f ++ )
			if ( !IsConvFamily(f) )
				stats[f].worst = -1.0;
	}

	// Evaluate. MSVC's _snprintf returns NEGATIVE on truncation and does not
	// NUL-terminate, and the remaining-space argument is size_t - so a raw
	// `n += _snprintf(line+n, sizeof(line)-1-n, ...)` would write before the
	// buffer AND widen its own bound the moment it overflowed. Clamp n after
	// every append and terminate explicitly.
	char line[512];
	const int kLineMax = (int)sizeof(line) - 1;
	int n = _snprintf(line, kLineMax, "%-8s %-10s %-6s %-8s %3.0f%%  %-4s ",
					  c.stdName, c.eotfName, c.whiteName, c.gridName, c.intensity * 100.,
					  c.dvd ? "DVD" : "GDI");
	if ( n < 0 || n > kLineMax ) n = kLineMax;
	line[n] = 0;
	BOOL bFail = FALSE, bKnown = FALSE;
	for ( int fam = 0 ; fam < FAM_COUNT ; fam ++ )
	{
		double tol = TolFor(c, fam);
		int iKnown = MatchKnownFail(c, fam);
		double w = stats[fam].worst;
		BOOL over = ( w > tol );
		// A known-fail only absorbs the result while it stays within the
		// entry's documented ceiling; beyond that, the known issue has grown
		// = a real regression, so treat it as a hard FAIL.
		BOOL absorbed = ( iKnown >= 0 && w <= kKnownFails[iKnown].ceiling );
		int nAdd = _snprintf(line + n, kLineMax - n, "%7.3f%c", w, over ? (absorbed ? '#' : '*') : ' ');
		n = ( nAdd < 0 || n + nAdd > kLineMax ) ? kLineMax : n + nAdd;
		line[n] = 0;
		if ( over )
		{
			if ( absorbed )
			{
				bKnown = TRUE;
				s_knownFailFired[iKnown] = true;
				Detail("KNOWN-FAIL  %s %s %s %s %.0f%% %s [%s]: worst dE %.3f at %s\n            reason: %s\n",
					   c.stdName, c.eotfName, c.whiteName, c.gridName, c.intensity * 100., c.dvd ? "DVD" : "GDI",
					   kFamilyName[fam], w, stats[fam].desc, kKnownFails[iKnown].reason);
			}
			else if ( iKnown >= 0 )
			{
				bFail = TRUE;
				Detail("FAIL(>ceil) %s %s %s %s %.0f%% %s [%s]: worst dE %.3f exceeds known-fail ceiling %.2f at %s\n            the known gap GREW - likely a regression: %s\n",
					   c.stdName, c.eotfName, c.whiteName, c.gridName, c.intensity * 100., c.dvd ? "DVD" : "GDI",
					   kFamilyName[fam], w, kKnownFails[iKnown].ceiling, stats[fam].desc, kKnownFails[iKnown].reason);
			}
			else
			{
				bFail = TRUE;
				Detail("FAIL        %s %s %s %s %.0f%% %s [%s]: worst dE %.3f (tol %.3f) at %s\n",
					   c.stdName, c.eotfName, c.whiteName, c.gridName, c.intensity * 100., c.dvd ? "DVD" : "GDI",
					   kFamilyName[fam], w, tol, stats[fam].desc);
			}
		}
		// An in-tolerance result on a known-fail-covered family is fine (the
		// gaps are level/grid dependent); an entry is only stale if it never
		// fires across the entire run - checked after the matrix completes.
	}

	const char * verdict = bFail ? "FAIL" : (bKnown ? "KNOWN-FAIL" : "PASS");
	fprintf(s_fReport, "%s %s\n", line, verdict);

	s_nCombos ++;
	if ( bFail )			s_nFail ++;
	else if ( bKnown )		s_nKnownFail ++;
	else					s_nPass ++;
}

} // namespace

/////////////////////////////////////////////////////////////////////////////
// Entry point

int RunAccuracyTest ( const char * pReportPath, bool bQuick )
{
	s_bQuick = bQuick;

	// Show progress/summary when launched from a console
	BOOL bConsole = AttachConsole(ATTACH_PARENT_PROCESS);
	if ( bConsole )
	{
		freopen("CONOUT$", "w", stdout);
		freopen("CONOUT$", "w", stderr);
		printf("\n");
	}

	CColorHCFRConfig * cfg = GetConfig();

	// Profile traffic is already on the scratch ini: the config was built with
	// CColorHCFRConfig::s_bHeadless set (see the InitInstance hook), so its
	// constructor never touched the user's real config and put m_iniFileName on
	// this same scratch path. Re-assert it here (idempotent) as defense in
	// depth, and because the process exits via ExitProcess, no settings-saving
	// teardown ever runs either.
	char tmpPath[MAX_PATH];
	GetTempPathA(MAX_PATH, tmpPath);
	_snprintf(cfg->m_iniFileName, MAX_PATH - 1, "%saccuracytest_scratch.ini", tmpPath);
	cfg->m_iniFileName[MAX_PATH - 1] = 0;
	DeleteFileA(cfg->m_iniFileName);

	// Non-manual generator: DVD-specific reference conventions stay off and
	// the wire is the GDI-family model this harness reproduces.
	cfg->SetGeneratorType(CColorHCFRConfig::enumAutomatic);

	CSimulatedSensor::s_bInstantMeasure = TRUE;

	// Distinct default for a quick run: sharing the default path lets a 2-minute
	// pre-flight silently overwrite the full-matrix report someone is diffing
	// against. The contents say [QUICK subset]; the FILE should too.
	const char * pPath = pReportPath && pReportPath[0] ? pReportPath
					   : ( s_bQuick ? "accuracytest_report_quick.txt" : "accuracytest_report.txt" );
	s_fReport = fopen(pPath, "w");
	if ( !s_fReport )
	{
		if ( bConsole ) printf("accuracytest: cannot open report file '%s'\n", pPath);
		return 2;
	}

	fprintf(s_fReport, "ColorHCFR /accuracytest - reference == wire == sensor-model matrix\n");
	if ( s_bQuick )
	{
		// Derived from the predicate, never hardcoded: a banner that describes
		// a subset the run did not actually use is worse than no banner, and
		// this is the one place whose job is to stop a truncated report being
		// misread.
		int i;
		fprintf(s_fReport, "*** QUICK subset. Whites:");
		for ( i = 0 ; i < (int)(sizeof(kWhites)/sizeof(kWhites[0])) ; i ++ )
			if ( !QuickSkips(kWhites[i], kGrids[0]) ) fprintf(s_fReport, " %s", kWhites[i].name);
		fprintf(s_fReport, "   Grids:");
		for ( i = 0 ; i < (int)(sizeof(kGrids)/sizeof(kGrids[0])) ; i ++ )
			if ( !QuickSkips(kWhites[0], kGrids[i]) ) fprintf(s_fReport, " %s", kGrids[i].name);
		fprintf(s_fReport, "\n"
			"*** All spaces/EOTFs/generators/intensities run. A FAIL here is as real as\n"
			"*** in a full run - but the converse does NOT hold: a regression confined to\n"
			"*** a dropped white or grid (several modeling gaps are level-dependent) is\n"
			"*** invisible, so exit 0 here is weaker than exit 0 on the full matrix.\n"
			"*** A pre-flight, not a substitute. Run the FULL matrix before committing.\n");
	}
	fprintf(s_fReport, "Columns are the worst dE per patch family; '*' = over tolerance (FAIL),\n");
	fprintf(s_fReport, "'#' = over tolerance but documented KNOWN-FAIL (see detail below).\n");
	fprintf(s_fReport, "Tolerance: 0.05; Intensity-90%% combos: 0.9 (power law) / 1.5 (other EOTFs,\n");
	fprintf(s_fReport, "and UHDTV3/UHDTV4 at a custom white); conv*: 0.005\n");
	fprintf(s_fReport, "dE settings: dE_form=3 (CIE2000), dE_gray=1 (gamma-predicted gray target), gw_Weight=0\n");
	fprintf(s_fReport, "conv* families are DIFFERENTIAL: |grid dE - 3D-viewer dE| for a perturbed patch\n");
	fprintf(s_fReport, "(-1.000 = family not run). convPV = nominal whites; convPVw = the three stored\n");
	fprintf(s_fReport, "whites pulled off target and off each other; convNW = no white measured at all.\n");
	fprintf(s_fReport, "freePQ (PQ only): the primaries / 100%% saturation wire read as stamped free measures -\n");
	fprintf(s_fReport, "the free page's reference and dE against each page's own (tolerance 0.05).\n");
	fprintf(s_fReport, "gen: GDI = automatic generator, DVD = manual generator. DVD combos score ONLY the\n");
	fprintf(s_fReport, "conv* columns - HCFR emits no patches in that mode, so reference == wire has no\n");
	fprintf(s_fReport, "meaning; what they check is that the grid's DVD conventions and the viewer agree.\n\n");
	fprintf(s_fReport, "%-8s %-10s %-6s %-8s %-5s %-4s %8s %7s %7s %7s %7s %7s %7s %7s %7s %7s  %s\n",
			"space", "eotf", "white", "grid", "inten", "gen",
			"gray", "prim", "sat100", "sat75", "ccGCD", "ccAXIS", "convPV", "convPVw", "convNW", "freePQ", "result");

	int iSpace, iEotf, iWhite, iGrid, iInt;
	for ( iSpace = 0 ; iSpace < (int)(sizeof(kSpaces)/sizeof(kSpaces[0])) ; iSpace ++ )
	{
		const SpaceDef & sp = kSpaces[iSpace];
		int nEotfs = ( sp.cs == sRGB ) ? 1 : (int)(sizeof(kEotfs)/sizeof(kEotfs[0]));

		for ( iEotf = 0 ; iEotf < nEotfs ; iEotf ++ )
		{
			// sRGB space: every consumer forces mode 99; run it once as
			// its own transfer function.
			const EotfDef & e = kEotfs[iEotf];
			int eotf = ( sp.cs == sRGB ) ? 0 : e.mode;
			BOOL bSdr = !( eotf == 5 || eotf == 7 );

			for ( iWhite = 0 ; iWhite < (int)(sizeof(kWhites)/sizeof(kWhites[0])) ; iWhite ++ )
			{
				for ( iGrid = 0 ; iGrid < (int)(sizeof(kGrids)/sizeof(kGrids[0])) ; iGrid ++ )
				{
					if ( QuickSkips(kWhites[iWhite], kGrids[iGrid]) )
						continue;
					// Window Intensity is SDR-only (the generator UI
					// disables it for modes 5/7). HDTVa/b are also
					// excluded: their saturation dE normalizes to the
					// UNdimmed OnOff white (UpdateGrid isSpecial branch),
					// so the cancellation the 90% combos verify does not
					// exist for them by construction (dE ~5).
					int nInt = ( bSdr && sp.cs != HDTVa && sp.cs != HDTVb ) ? 2 : 1;
					for ( iInt = 0 ; iInt < nInt ; iInt ++ )
					{
						Combo c;
						c.std = sp.cs;
						c.eotf = eotf;
						c.toneMap = ( sp.cs == sRGB ) ? FALSE : e.toneMap;
						c.maxL = ( sp.cs == sRGB ) ? 0.0 : e.maxL;
						c.white = kWhites[iWhite].wt;
						c.b10 = kGrids[iGrid].b10;
						c.lim = kGrids[iGrid].lim;
						c.gridIdx = iGrid;
						c.intensity = iInt ? 0.9 : 1.0;
						c.dvd = false;
						c.eotfName = ( sp.cs == sRGB ) ? "sRGB" : e.name;
						c.whiteName = kWhites[iWhite].name;
						c.gridName = kGrids[iGrid].name;
						c.stdName = sp.name;
						RunCombo(c);

						// Manual-generator pass. Every DVD carve-out in
						// GetItemText / UpdateGrid sits inside the mode-5 HDR
						// block, so only PQ combos differ at all; and the
						// carve-outs are white-independent (they swap the
						// diffuse-white CONSTANT, not the chromaticity), so
						// D65 covers them - running all three whites would
						// triple the cost for identical branches.
						// LIMITED-RANGE grids only: RefreshUse10bitLevels
						// forces m_bRGB16_235 = TRUE for the manual generator
						// ("consumer disc video is 16-235 by definition"), so a
						// full-range DVD combo models a wire the app cannot
						// emit - and would calibrate the DVD known-fail
						// ceilings on unreachable rows.
						if ( eotf == 5 && kWhites[iWhite].wt == D65 && iInt == 0 && kGrids[iGrid].lim )
						{
							c.dvd = true;
							RunCombo(c);
						}
					}
				}
			}
			if ( bConsole )
			{
				printf("accuracytest:%s %-8s %-10s done (%d combos so far, %d fail)\n",
					   s_bQuick ? " [QUICK]" : "",
					   sp.name, (sp.cs == sRGB) ? "sRGB" : e.name, s_nCombos, s_nFail);
				fflush(stdout);
			}
		}
	}

	// A known-fail entry that never fired anywhere in the matrix is stale.
	//
	// In the QUICK subset an entry may be UNREACHABLE rather than stale: it can
	// be keyed to a white or a grid the subset drops, in which case it could not
	// possibly have fired and "remove it" is destructive advice - deleting a
	// valid entry would turn a documented gap into a hard FAIL on the full
	// matrix. Report those separately and do not fail the run on them. Every
	// current entry IS reachable in the subset (verified: 0 stale), so this is a
	// guard for the next entry someone adds, not a live exemption.
	for ( int k = 0 ; k < (int)(sizeof(kKnownFails)/sizeof(kKnownFails[0])) ; k ++ )
	{
		if ( s_knownFailFired[k] )
			continue;
		bool reachable = true;
		if ( s_bQuick )
		{
			reachable = false;
			for ( int w = 0 ; w < (int)(sizeof(kWhites)/sizeof(kWhites[0])) && !reachable ; w ++ )
				for ( int g = 0 ; g < (int)(sizeof(kGrids)/sizeof(kGrids[0])) && !reachable ; g ++ )
				{
					if ( QuickSkips(kWhites[w], kGrids[g]) ) continue;
					if ( !( kKnownFails[k].grids & (1 << g) ) ) continue;
					if ( kKnownFails[k].white == 999 ) { if ( kWhites[w].wt == D65 ) continue; }
					else if ( kKnownFails[k].white != -1 && kKnownFails[k].white != (int)kWhites[w].wt ) continue;
					reachable = true;
				}
		}
		if ( reachable )
		{
			s_nUnexpectedPass ++;
			Detail("STALE KNOWN-FAIL entry %d never fired - remove it: %s\n", k, kKnownFails[k].reason);
		}
		else
			Detail("NOT REACHABLE in the quick subset, entry %d (not stale, do NOT remove -\n            re-run the full matrix to judge it): %s\n", k, kKnownFails[k].reason);
	}

	fprintf(s_fReport, "\n");
	if ( !s_failDetail.IsEmpty() )
		fprintf(s_fReport, "---- DETAIL ----\n%s\n", (LPCSTR)s_failDetail);
	fprintf(s_fReport, "SUMMARY:%s %d combos: %d pass, %d FAIL, %d known-fail%s\n",
			s_bQuick ? " [QUICK subset]" : "",
			s_nCombos, s_nPass, s_nFail, s_nKnownFail,
			s_nUnexpectedPass ? " (stale known-fail entries present!)" : "");
	fclose(s_fReport);

	// Fail the run on stale known-fail entries too: a never-fired entry means
	// a combo was dropped or an issue was fixed (and the entry now sits ready
	// to mask a NEW nearby regression) - a coverage regression CI must catch,
	// not a silent exit 0.
	int rc = ( s_nFail > 0 || s_nUnexpectedPass > 0 ) ? 1 : 0;
	if ( bConsole )
	{
		// The console line is what a developer pastes into a PR and what CI
		// captures, so it must carry the subset marker too - not just the report.
		printf("accuracytest:%s %d combos: %d pass, %d FAIL, %d known-fail, %d stale -> exit %d (report: %s)\n",
			   s_bQuick ? " [QUICK subset]" : "",
			   s_nCombos, s_nPass, s_nFail, s_nKnownFail, s_nUnexpectedPass, rc, pPath);
		fflush(stdout);
	}
	return rc;
}
