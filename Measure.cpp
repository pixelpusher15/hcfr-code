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
//	Francois-Xavier CHABOUD
//	Georges GALLERAND
/////////////////////////////////////////////////////////////////////////////

// Measure.cpp: implementation of the CMeasure class.
//
//////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "ColorHCFR.h"
#include "MainFrm.h"
#include "Measure.h"
#include "AsyncMeasurer.h"
#include "ArchiveExtension.h"
#include "Generator.h"
#include "LuxScaleAdvisor.h"
#include "DataSetDoc.h"
#include "Views\MainView.h"
#include "MeasurePerf.h"
#include "FailedReadingRule.h"
#include "SweepConfirmRule.h"
#include "SummarySources.h"
#include "CCStampProvenance.h"

#include <math.h>
#include <sstream>

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

#define PATTERN_SIZE (RANDOM250 * 100)
// Base slot of the USER band inside m_cc24SatMeasureArray_master - the same
// expression every CC read/write site uses for m_CCMode == USER.
#define USER_BAND_BASE (PATTERN_SIZE + 250 + 500)

//////////////////////////////////////////////////////////////////////
// Grayscale level presets
//////////////////////////////////////////////////////////////////////

static const double s_grayLevels5[]  = { 0,25,50,75,100 };
static const double s_grayLevels6[]  = { 0,20,40,60,80,100 };
static const double s_grayLevels11[] = { 0,10,20,30,40,50,60,70,80,90,100 };
static const double s_grayLevels12[] = { 0,5,10,20,30,40,50,60,70,80,90,100 };	// non-uniform: 5% near-black
static const double s_grayLevels16[] = { 0,1,2,3,4,5,10,20,30,40,50,60,70,80,90,100 };	// 12-point + 1-4 IRE
static const double s_grayLevels21[] = { 0,5,10,15,20,25,30,35,40,45,50,55,60,65,70,75,80,85,90,95,100 };
static const double s_grayLevels25[] = { 0,1,2,3,4,5,10,15,20,25,30,35,40,45,50,55,60,65,70,75,80,85,90,95,100 };	// 21-point + 1-4 IRE

static const GrayScalePreset s_grayPresets[] =
{
	{ "5-point (25%)",                  5,  s_grayLevels5  },
	{ "6-point (20%)",                  6,  s_grayLevels6  },
	{ "11-point (10%)",                11,  s_grayLevels11 },
	{ "12-point (5% near-black)",      12,  s_grayLevels12 },
	{ "16-point (1-5% near black)",    16,  s_grayLevels16 },
	{ "21-point (5%)",                 21,  s_grayLevels21 },
	{ "25-point (1-5% near black)",    25,  s_grayLevels25 },
};

const GrayScalePreset * GetGrayScalePresets ()    { return s_grayPresets; }
int                     GetGrayScalePresetCount () { return sizeof(s_grayPresets) / sizeof(s_grayPresets[0]); }

// Fill 'levels' with a uniform ramp of 'nPoints' nominal IRE percentages (0..100).
// A Custom selection of N steps maps to nPoints = N+1.
static void FillUniformGrayLevels(CArray<double,double> & levels, int nPoints)
{
	levels.SetSize(nPoints);
	for (int i = 0; i < nPoints; i++)
		levels[i] = ( nPoints > 1 ) ? ( i * 100.0 / (nPoints - 1) ) : 0.0;
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

static volatile BOOL g_bMeasureSweepActive = FALSE;
BOOL IsMeasureSweepActive() { return g_bMeasureSweepActive; }
namespace {

// ---------------------------------------------------------------------------
// Measurement performance logging (baseline profiling).
//
// Splits each measured patch into phases and writes ONE summary line per sweep
// to "hcfr_perf.log" next to the app's INI. Phases (per measured patch, averaged
// over the sweep):
//   read  - sensor integration          (PumpedRead)
//   disp  - patch generation + display  (CGDIGenerator::DisplayRGBColor, incl.
//           the generator's built-in pattern settle)
//   iris  - latency / dynamic-iris wait (CMeasure::WaitForDynamicIris, m_latencyTime)
//   view  - chart/grid refresh          (CMeasure::UpdateViews)
//   other - sweep setup/teardown + misc (= total - read - disp - iris - view).
//           total/other also include any time spent in modal prompts during
//           the sweep (sensor Init prompts, retry / lux message boxes), so
//           compare the four timed phases across runs, not total/other.
// Per-patch times are accumulated in memory (no per-patch file I/O), so the
// logging does not perturb the numbers. Enable with [Debug] PerfLog=1 (default off).
// ---------------------------------------------------------------------------
struct PerfState
{
    bool          enabled;
    bool          inSweep;
    LARGE_INTEGER freq;
    LARGE_INTEGER sweepStart;
    const char *  name;
    int           displayMode;
    int           realtime;
    int           readCount;
    double        readSumMs;
    double        readMaxMs;
    double        dispSumMs;
    double        dispMaxMs;
    double        settleSumMs;
    double        viewSumMs;
};
static PerfState g_perf = { false };

static CString PerfLogPath()
{
    // Alongside the app's INI, which is by definition writable (the app writes
    // settings there) and easy for the user to find.
    CString ini = GetConfig()->m_iniFileName;
    int slash = ini.ReverseFind('\\');
    CString dir = (slash >= 0) ? ini.Left(slash) : CString(".");
    return dir + "\\hcfr_perf.log";
}

static void PerfWriteLine(LPCTSTR text)
{
    FILE * f = fopen(PerfLogPath(), "a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d  %s\n",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, text);
    fclose(f);
}

static void PerfSweepBegin(const char * name)
{
    g_perf.enabled = GetConfig()->GetProfileInt("Debug", "PerfLog", 0) != 0;
    if (!g_perf.enabled) return;
    QueryPerformanceFrequency(&g_perf.freq);
    QueryPerformanceCounter(&g_perf.sweepStart);
    g_perf.inSweep     = true;
    g_perf.name        = name;
    g_perf.displayMode = GetConfig()->GetProfileInt("GDIGenerator", "DisplayMode", 0);
    g_perf.realtime    = GetConfig()->bDisplayRT ? 1 : 0;
    g_perf.readCount   = 0;
    g_perf.readSumMs   = 0.0;
    g_perf.readMaxMs   = 0.0;
    g_perf.dispSumMs   = 0.0;
    g_perf.dispMaxMs   = 0.0;
    g_perf.settleSumMs = 0.0;
    g_perf.viewSumMs   = 0.0;
}

static void PerfRecordRead(double ms)
{
    if (!g_perf.enabled || !g_perf.inSweep) return;
    if (ms > g_perf.readMaxMs) g_perf.readMaxMs = ms;
    g_perf.readSumMs += ms;
    g_perf.readCount++;
}

static void PerfRecordView(double ms)
{
    if (!g_perf.enabled || !g_perf.inSweep) return;
    g_perf.viewSumMs += ms;
}

static void PerfRecordSettle(double ms)
{
    if (!g_perf.enabled || !g_perf.inSweep) return;
    g_perf.settleSumMs += ms;
}

static void PerfSweepEnd()
{
    if (!g_perf.enabled || !g_perf.inSweep) return;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    double totalMs = 1000.0 * (double)(now.QuadPart - g_perf.sweepStart.QuadPart)
                            / (double)g_perf.freq.QuadPart;
    int    n         = g_perf.readCount;
    double inv       = n ? 1.0 / n : 0.0;
    double perMeas   = totalMs            * inv;
    double readAvg   = g_perf.readSumMs   * inv;
    double dispAvg   = g_perf.dispSumMs   * inv;
    double settleAvg = g_perf.settleSumMs * inv;
    double viewAvg   = g_perf.viewSumMs   * inv;
    double otherAvg  = (totalMs - g_perf.readSumMs - g_perf.dispSumMs
                        - g_perf.settleSumMs - g_perf.viewSumMs) * inv;
    CString line;
    line.Format("SWEEP %-20s mode=%d rt=%d n=%3d total=%8.2fs avg/meas=%6.3fs | "
                "read=%6.3fs disp=%6.3fs iris=%6.3fs view=%6.3fs other=%6.3fs | "
                "read_max=%6.3fs disp_max=%6.3fs",
                g_perf.name, g_perf.displayMode, g_perf.realtime, n,
                totalMs / 1000.0, perMeas / 1000.0,
                readAvg / 1000.0, dispAvg / 1000.0, settleAvg / 1000.0,
                viewAvg / 1000.0, otherAvg / 1000.0,
                g_perf.readMaxMs / 1000.0, g_perf.dispMaxMs / 1000.0);
    PerfWriteLine(line);
    g_perf.inSweep = false;
}

struct SweepActiveGuard
{
    BOOL m_owned;
    CMeasure * m_pMeasure;
    SweepActiveGuard(CMeasure * p, const char * name) : m_owned(!g_bMeasureSweepActive), m_pMeasure(p)
    {
        if (m_owned) { g_bMeasureSweepActive = TRUE; p->m_bAbortSweep = FALSE; p->m_sweepShown.Reset(); PerfSweepBegin(name); }
    }
    // Clearing m_binMeasure here covers every early return (ESC cancel, sensor
    // abort, init failure); success paths still clear it explicitly before
    // their final UpdateViews so views repaint with the flag already down.
    // m_bAbortSweep is cleared for the same reason: an abort request belongs to
    // the sweep it interrupted. Clearing it only on the NEXT sweep's entry left
    // it TRUE in between, which was harmless while it was read only inside sweep
    // loops but is not now that WaitForDynamicIris consults it -- that runs
    // outside any sweep as well (PerformSimultaneousMeasures, MultiFrm), where a
    // stale TRUE would cancel the next measurement before it started.
    ~SweepActiveGuard()
    {
        if (m_owned)
        {
            PerfSweepEnd();
            m_pMeasure->m_binMeasure = FALSE;
            m_pMeasure->m_bCCSweepLive = FALSE;
            // Every exit, success or not: the CIE chart shows every slot of
            // every series again (SweepShownRule.h).
            m_pMeasure->m_sweepShown.Reset();
            m_pMeasure->m_bAbortSweep = FALSE;
            m_pMeasure->m_bProfileCapturing = FALSE;
            g_bMeasureSweepActive = FALSE;
            RefreshCCStateAfterSweep(m_pMeasure);
        }
    }
    BOOL Owned() const { return m_owned; }
};
} // anonymous namespace

// External linkage (declared in MeasurePerf.h): the generator TU records patch-
// generation time here via PerfDisplayScope. Runs on the UI thread, same as the
// rest of the sweep, so the shared g_perf needs no locking.
void HcfrPerfRecordDisplay(double ms)
{
    if (!g_perf.enabled || !g_perf.inSweep) return;
    if (ms > g_perf.dispMaxMs) g_perf.dispMaxMs = ms;
    g_perf.dispSumMs += ms;
}

static CColor PumpedRead(CAsyncMeasurer & am, CSensor * pSensor, const ColorRGBDisplay & rgb, int displaymode = 0)
{
	CColor c;
	LARGE_INTEGER t0, t1, fr;
	QueryPerformanceFrequency(&fr);
	QueryPerformanceCounter(&t0);
	if (am.IsRunning())
		am.MeasurePumped(rgb, c, displaymode);
	else
		c = pSensor->MeasureColor(rgb, displaymode);
	QueryPerformanceCounter(&t1);
	PerfRecordRead(1000.0 * (double)(t1.QuadPart - t0.QuadPart) / (double)fr.QuadPart);
	return c;
}

// NOTE on the window Intensity setting: GDI-family generators scale
// primary/secondary/saturation patches (INCLUDING the white anchor) by
// Intensity at emission. Because every dE/delta-L in the grids is normalised
// to the MEASURED white, and a power-law gamma satisfies
// (I*s)^g / (I*w)^g == (s/w)^g, the dimming cancels in the ratio - so neither
// the sensor read nor the references model Intensity. (Modeling it on either
// side alone shows up as a uniform ~1/I^g delta-L error.) Intensity is also
// disabled by the generator UI for HDR (GammaOffsetType 5/7), where absolute
// targets would break the cancellation.

double TmDiffuseWhiteNits(const CColor & White, const CColor & Black)
{
	return TmDiffuseWhiteNits ( White, Black, GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
}

// The PQ diffuse white in cd/m2: the 50.22831% white code, the level the
// primaries run drives its diffuse-white patches at (PrimaryPatchIRELevel),
// snapped on the given grid and decoded. The code lands on a different step
// of each grid, so the anchor of a stored reading is evaluated on the grid of
// that reading's reference, not on whatever the setting is now.
double TmDiffuseWhiteNits(const CColor & White, const CColor & Black, bool b10bit, bool is16_235)
{
	return getL_EOTF(SnapToVideoGrid(0.5022283, b10bit, is16_235), White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, 5, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL, GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) * 100.0;
}

// The stimulus MeasurePrimaries drives its primary/secondary patches at: 100% in
// SDR, the 50.22831% diffuse-white code in PQ -- close enough to the 0.5022283
// TmDiffuseWhiteNits evaluates that both land on the same 8- and 10-bit code, so
// the reading is a diffuse white and not peak -- and 50.00% for Mascior's HDR
// disc on the manual generator. pGenerator may be NULL (the accuracy harness).
static double PrimaryPatchIRELevel(CGenerator * pGenerator)
{
	double primaryIRELevel = 100.0;
	if ( GetConfig()->m_GammaOffsetType == 5 )
	{
		primaryIRELevel = 50.22831;
	//Special Case white for Mascior's HDR disk
		CString strDVD;
		strDVD.LoadString ( IDS_MANUALDVDGENERATOR_NAME );
		ColorStandard cstd = GetColorReference().m_standard;
		if ( pGenerator && pGenerator->GetName() == strDVD &&
			 ( cstd == UHDTV4 || cstd == UHDTV3 || cstd == UHDTV2 || cstd == UHDTV || cstd == HDTV ) )
			primaryIRELevel = 50.00;
	}
	return primaryIRELevel;
}

// The stimulus the PRIME white is measured at: the patch level above, except
// under the HDTVa special standard, whose primaries sweep anchors its white at
// 75%. Used only through BuildPrimarySecondaryColors, the one patch list every
// primaries/secondaries sweep and the display profile's prologue drive.
static double PrimeWhiteIRELevel(CGenerator * pGenerator)
{
	if ( GetColorReference().m_standard == HDTVa )
		return 75.0;
	return PrimaryPatchIRELevel ( pGenerator );
}

// The EXACT percent triplets the sweeps send for the special standards
// (R,G,B,Y,C,M) - the reference must decode these actual wire codes:
// re-encoding the analog color lands up to half a code away from the
// 2-decimal-rounded tables (~0.4 dE). BuildPrimarySecondaryColors sends them.
static const double kHDTVaWireCodes[6][3] =
{
	{ 68.04,20.09,20.09 }, { 27.85,73.06,27.85 }, { 19.18,19.18,50.22 },
	{ 73.9726,73.9726,33.3333 }, { 36.07,73.06,73.06 }, { 64.3836,29.2237,64.3836 },
};
static const double kHDTVbWireCodes[6][3] =
{
	{ 79.9087,10.0457,10.0457 }, { 30.137,79.9087,30.137 }, { 50.2283,50.2283,79.9087 },
	{ 79.9087,79.9087,10.0457 }, { 10.0457,79.9087,79.9087 }, { 79.9087,10.0457,79.9087 },
};

// The patch list the secondaries sweep drives, in its order: R, G, B, Y, C, M,
// white, black. THE one definition: MeasurePrimaries (R/G/B/white/black),
// MeasureSecondaries, MeasureGrayScaleAndColors and the display profile's
// reference prologue all build from it, so a profile's primary/secondary
// readings are by construction the ones a primaries run would take and can be
// published as such.
void CMeasure::BuildPrimarySecondaryColors(CGenerator * pGenerator, ColorRGBDisplay GenColors [ 8 ])
{
	BOOL isSpecial = FALSE;
	double		primaryIRELevel = PrimaryPatchIRELevel ( pGenerator );
	double		whiteIRELevel = PrimeWhiteIRELevel ( pGenerator );	// == 75.0 under HDTVa
	int mode = GetConfig()->m_GammaOffsetType;

	GenColors [ 0 ] = ColorRGBDisplay(primaryIRELevel,0,0);
	GenColors [ 1 ] = ColorRGBDisplay(0,primaryIRELevel,0);
	GenColors [ 2 ] = ColorRGBDisplay(0,0,primaryIRELevel);
	GenColors [ 3 ] = ColorRGBDisplay(primaryIRELevel,primaryIRELevel,0);
	GenColors [ 4 ] = ColorRGBDisplay(0,primaryIRELevel,primaryIRELevel);
	GenColors [ 5 ] = ColorRGBDisplay(primaryIRELevel,0,primaryIRELevel);
	GenColors [ 6 ] = ColorRGBDisplay(whiteIRELevel,whiteIRELevel,whiteIRELevel);
	GenColors [ 7 ] = ColorRGBDisplay(0,0,0);

	if (GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)
	{
		const double (*codes)[3] = (GetColorReference().m_standard == HDTVa) ? kHDTVaWireCodes : kHDTVbWireCodes;
		for (int ci = 0; ci < 6; ci++)
			GenColors [ ci ] = ColorRGBDisplay(codes[ci][0], codes[ci][1], codes[ci][2]);
		isSpecial = TRUE;
	}
	else if ( GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4 ) //P3/Rec709 in BT.2020
	{
		// GenColors[0..5] are computed from ContainerPrimaryLinear below
		// (all transfer functions).
		if (!(mode == 5 || mode == 7))
			isSpecial = TRUE;
	}

	// Pseudo color spaces: build the primary/secondary patches from the inner
	// primaries mapped into the transport container, encoded with the ACTIVE
	// transfer function (2.22 SDR, PQ, HLG OETF) - the same chain GetRefSat
	// models. Left unquantized: the wire and the reference each snap ONCE to
	// the active grid and land on the same code. (The old hardcoded HDR tables
	// were pre-quantized on the 8-bit LIMITED grid - double-quantizing them
	// onto the full/10-bit grids left patches a code off the reference - and
	// predate the transport-space references entirely, which is why HLG read
	// several dE.)
	if (GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)
	{
		CColor tmW = GetGrayScaleWhite ();
		CColor tmB = GetGrayScaleBlack();
		for (int ci = 0; ci < 6; ci++)
		{
			ColorRGB clin = ContainerPrimaryLinear(GetColorReference(), ci);
			for (int ck = 0; ck < 3; ck++)
			{
				double cv = clin[ck];
				if (mode == 5)
					cv = (cv <= 0.0) ? 0.0 : getL_EOTF(cv / 105.95640, tmW, tmB, GetConfig()->m_GammaRel, GetConfig()->m_Split, -5);
				else if (mode == 7)
					cv = (cv <= 0.0) ? 0.0 : getL_EOTF(cv, tmW, tmB, GetConfig()->m_GammaRel, GetConfig()->m_Split, -7);
				else
					cv = (cv <= 0.0 || cv >= 1.0) ? min(max(cv, 0.0), 1.0) : pow(cv, 1.0 / 2.22);
				GenColors[ci][ck] = min(max(cv, 0.0), 1.0) * 100.0;
			}
		}
	}

	if ( (mode == 5 || mode  == 7) && isSpecial)
	{
		for (int i=0;i<=5;i++)
		{
			GenColors[i][0]= 100. * getL_EOTF(pow(GenColors[i][0] / 100.,2.22), noDataColor, noDataColor,0,0,-1*mode);
			GenColors[i][1]= 100. * getL_EOTF(pow(GenColors[i][1] / 100.,2.22), noDataColor, noDataColor,0,0,-1*mode);
			GenColors[i][2]= 100. * getL_EOTF(pow(GenColors[i][2] / 100.,2.22), noDataColor, noDataColor,0,0,-1*mode);
		}
	}
}

// The nominal whites the constructor pre-loads so the charts always have
// something to draw. Built here and nowhere else, because IsPlaceholderWhite
// has to recognise them by value: files written before the white-was-measured
// flags existed (every version-19/20 document) store the placeholder verbatim,
// and its exact signature is the only thing that tells it from a reading.
static ColorXYZ PlaceholderOnOffWhite()
{
	return ColorXYZ ( 95.047, GetConfig()->m_TargetMaxL, 108.883 );
}

static ColorXYZ PlaceholderPrimeWhite()
{
	double L = GetConfig()->m_TargetMaxL;
	return ColorXYZ ( L * 0.95047, L, L * 1.08883 );
}

// Matches on the parts of the signature m_TargetMaxL cannot have moved since the
// file was saved: the on/off placeholder's fixed X and Z (bit-exact -- CColor
// serializes the doubles verbatim), the prime placeholder's exact D65 ratios. A
// meter reading lands on either only by coincidence far below its own noise.
bool CMeasure::IsPlaceholderWhite ( const CColor & c, bool bOnOff )
{
	if ( ! c.isValid() )
		return false;
	ColorXYZ v = c.GetXYZValue();
	if ( bOnOff )
		return v[0] == 95.047 && v[2] == 108.883;
	double y = v[1];
	return y > 0.0 && fabs ( v[0] - y * 0.95047 ) <= 1e-9 * y && fabs ( v[2] - y * 1.08883 ) <= 1e-9 * y;
}

// The nominal on/off black the constructor pre-loads. Its Z factor, 1.08833, is
// a long-standing slip for D65's 1.08883; it stays, because every document saved
// without a black measurement stores this value verbatim, and the odd ratio is
// what makes the placeholder unmistakable (IsRawlessPlaceholder).
static ColorXYZ PlaceholderOnOffBlack()
{
	double L = GetConfig()->m_TargetMinL;
	return ColorXYZ ( L * 0.95047, L, L * 1.08833 );
}

// A constructor placeholder the recalibration walks must neither recompute nor
// count as a raw-less reading: the top gray slot (PlaceholderPrimeWhite) or the
// on/off black (PlaceholderOnOffBlack). The test is "no raw value AND the
// placeholder's exact chromaticity ratios", which cannot take a real reading:
// - every reading this build takes carries raw (CSensor::MeasureColor is the only
//   caller of SetRawXYZValue), so it is never even compared;
// - a raw-less reading (an older file, or a hand edit) would have to hit X/Y and
//   Z/Y to 1e-9 relative. A meter's noise is orders of magnitude coarser, and the
//   ratios are HCFR's own constants (D65 from x,y 0.3127,0.3290 gives X/Y
//   0.950456, not 0.95047), so not even a modeled reading lands on them. The
//   black's Z/Y of 1.08833 exists nowhere else; the synthetic blacks MainView and
//   m_userBlack build use 1.0883, 3e-5 away;
// - an all-zero black (the placeholder when m_TargetMinL is 0) is not stranded
//   under any matrix, since M * 0 = 0, so leaving it out of the count is true
//   for a real zero reading too.
// Ratios, not values, so a later m_TargetMinL/MaxL change does not unmask it.
bool CMeasure::IsRawlessPlaceholder ( const CColor & c, bool bBlack )
{
	if ( ! c.isValid() || c.HasRawXYZValue() )
		return false;
	if ( ! bBlack )
		return IsPlaceholderWhite ( c, false );
	ColorXYZ v = c.GetXYZValue();
	double y = v[1];
	if ( v[0] == 0.0 && y == 0.0 && v[2] == 0.0 )
		return true;
	return y > 0.0 && fabs ( v[0] - y * 0.95047 ) <= 1e-9 * y && fabs ( v[2] - y * 1.08833 ) <= 1e-9 * y;
}

IMPLEMENT_SERIAL(CMeasure, CObject, 1)

CMeasure::CMeasure()
{
	m_NMeasurements = 0;
	m_isModified = FALSE;
	m_bpreV10 = 0;
	m_binMeasure = FALSE;
	m_bCCSweepLive = FALSE;
	m_bAbortSweep = FALSE;
	bDisplayRT = TRUE;
	m_primariesArray.SetSize(3);
	m_secondariesArray.SetSize(3);
	{
		// Grayscale levels: prefer an explicit preset index saved in the registry;
		// otherwise apply the legacy mapping of the saved step count
		// (4->5-point, 10->11-point, 20->21-point, any other N -> Custom with N steps).
		CArray<double,double> levels;
		const GrayScalePreset * pPresets = GetGrayScalePresets();
		int nPresetCount = GetGrayScalePresetCount();
		int nPreset = GetConfig()->GetProfileInt("Scale Sizes","GrayPreset",-99);
		if ( nPreset >= 0 && nPreset < nPresetCount )
		{
			levels.SetSize(pPresets[nPreset].count);
			for (int i = 0; i < pPresets[nPreset].count; i++)
				levels[i] = pPresets[nPreset].levels[i];
		}
		else
		{
			int nGray = GetConfig()->GetProfileInt("Scale Sizes","Gray",10);	// legacy step count (points-1)
			// Legacy step counts map onto s_grayPresets by index: 4 -> [0] 5-point,
			// 10 -> [2] 11-point, 20 -> [5] 21-point. Reached only when the INI has
			// no "GrayPreset" key (a profile written before the preset list existed)
			// and "Gray" holds one of those three values; 20 used to land on [4],
			// the 16-point near-black preset, so an upgrader's 21-point gray scale
			// silently became a 16-point one.
			int nLegacy = ( nGray == 4 ) ? 0 : ( nGray == 10 ) ? 2 : ( nGray == 20 ) ? 5 : -1;
			if ( nLegacy >= 0 )
			{
				levels.SetSize(pPresets[nLegacy].count);
				for (int i = 0; i < pPresets[nLegacy].count; i++)
					levels[i] = pPresets[nLegacy].levels[i];
			}
			else
				FillUniformGrayLevels(levels, nGray + 1);	// Custom N steps -> N+1 points
		}
		m_grayMeasureArray.SetSize(levels.GetSize());
		m_grayIRELevelArray.Copy(levels);
	}
	m_nearBlackMeasureArray.SetSize( GetConfig()->GetProfileInt("Scale Sizes","Near Black",4)+1);
	m_nearWhiteMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Near White",4)+1);
	m_redSatMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Saturations",4)+1);
	m_greenSatMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Saturations",4)+1);
	m_blueSatMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Saturations",4)+1);
	m_yellowSatMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Saturations",4)+1);
	m_cyanSatMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Saturations",4)+1);
	m_magentaSatMeasureArray.SetSize(GetConfig()->GetProfileInt("Scale Sizes","Saturations",4)+1);

	//need to limit size to current cc size needs or compress saved file
    m_cc24SatMeasureArray.SetSize(MAX_USER_CC_PATCH_SIZE);
	m_cc24SatMeasureArray_master.SetSize(5 * MAX_USER_CC_PATCH_SIZE);

	m_activeSatLevel = 1.0;
	m_activeUserSet = -1;

	m_profileGeneration = 0;
	ClearProfileMeasures();
	m_bProfilePause = FALSE;
	m_bProfileMeasuringRefs = FALSE;
	m_profileRefIndex = 0;
	m_profileRefCount = 0;
	m_profileShownRGB = ColorRGBDisplay ( 0.0 );
	m_bProfileCapturing = FALSE;
	m_profileCurrentDrift = 0.0;

	m_primariesArray[0]=m_primariesArray[1]=m_primariesArray[2]=noDataColor;
	m_secondariesArray[0]=m_secondariesArray[1]=m_secondariesArray[2]=noDataColor;

	for(int i=0;i<m_grayMeasureArray.GetSize();i++)	// Init default values: by default m_grayMeasureArray init to D65, Y=1
		m_grayMeasureArray[i]=GetPrimary(0);	

	m_grayMeasureArray[m_grayMeasureArray.GetSize()-1].SetXYZValue(PlaceholderPrimeWhite());	// a placeholder (IsRawlessPlaceholder)

	for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
		m_nearBlackMeasureArray[i]=noDataColor;	

	for(int  i=0;i<m_nearWhiteMeasureArray.GetSize();i++)
		m_nearWhiteMeasureArray[i]=noDataColor;	

	for(int  i=0;i<m_redSatMeasureArray.GetSize();i++)
	{
		m_redSatMeasureArray[i]=noDataColor;
		m_greenSatMeasureArray[i]=noDataColor;
		m_blueSatMeasureArray[i]=noDataColor;
		m_yellowSatMeasureArray[i]=noDataColor;
		m_cyanSatMeasureArray[i]=noDataColor;
		m_magentaSatMeasureArray[i]=noDataColor;
	}	
	for ( int i=0;i<m_cc24SatMeasureArray.GetSize();i++ )	m_cc24SatMeasureArray[i]=noDataColor;
	for ( int i=0;i<m_cc24SatMeasureArray_master.GetSize();i++ )	m_cc24SatMeasureArray_master[i]=noDataColor;
//pre-load typical display values
	m_OnOffWhite.SetXYZValue(PlaceholderOnOffWhite());
	m_bOnOffWhiteMeasured = FALSE;	// likewise a placeholder
	m_PrimeWhite.SetXYZValue(PlaceholderPrimeWhite());
	m_bPrimeWhiteMeasured = FALSE;	// the line above is a placeholder for the charts, not a reading
	m_OnOffBlack.SetXYZValue(PlaceholderOnOffBlack());	// a placeholder too (IsRawlessPlaceholder)
	m_AnsiBlack=m_AnsiWhite=noDataColor;
	m_CCStr = (CString)"";
	m_bCCStrStale = FALSE;
	SetInfoString((CString)"Calibration by: \r\nDisplay: \r\nNote: \r\n");
	m_currentIndex = 0;
	m_bIREScaleMode = GetConfig()->GetProfileInt("References","IRELevels",FALSE);

	m_hThread = NULL;
	m_hEventRun = NULL;
	m_hEventDone = NULL;
	m_bTerminateThread = FALSE;
	m_bErrorOccurred = FALSE;
	m_nBkMeasureStep = 0;
	m_clrToMeasure = ColorRGBDisplay(0.0);
	m_nBkMeasureStepCount = 0;
	m_pBkMeasureSensor = NULL;
	m_pBkMeasuredColor = NULL;

	m_nbMaxMeasurements = GetConfig()->GetProfileInt("General","MaxMeasurements",2500);
	if ( m_nbMaxMeasurements < 100 )
		m_nbMaxMeasurements = 100;
	else if ( m_nbMaxMeasurements > 30000 )
		m_nbMaxMeasurements = 30000;

	m_bOverRideBlack = GetConfig()->GetProfileDouble("References","Use Black Level",0);
	double YBlack = GetConfig()->GetProfileDouble("References","Manual Black Level",0);
	m_userBlack = CColor(ColorXYZ(YBlack*.95047,YBlack,YBlack*1.0883));
	m_NearWhiteClipCol = 101;
}

CMeasure::~CMeasure()
{

}

void CMeasure::Copy(CMeasure * p,UINT nId)
{
	switch (nId)
	{
		case DUPLGRAYLEVEL:		// Gray scale measure
			m_grayMeasureArray.SetSize(p->m_grayMeasureArray.GetSize());
			m_grayIRELevelArray.Copy(p->m_grayIRELevelArray);
			m_bIREScaleMode=p->m_bIREScaleMode;
			m_OnOffWhite=p->m_OnOffWhite;
			m_bOnOffWhiteMeasured=p->m_bOnOffWhiteMeasured;
			for(int i=0;i<m_grayMeasureArray.GetSize();i++)
    			m_grayMeasureArray[i]=p->m_grayMeasureArray[i];
			break;

		case DUPLNEARBLACK:		// Near black measure
			m_nearBlackMeasureArray.SetSize(p->m_nearBlackMeasureArray.GetSize());
			for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
	    		m_nearBlackMeasureArray[i]=p->m_nearBlackMeasureArray[i];
			break;

		case DUPLNEARWHITE:		// Near white measure
			m_nearWhiteMeasureArray.SetSize(p->m_nearWhiteMeasureArray.GetSize());
			for(int i=0;i<m_nearWhiteMeasureArray.GetSize();i++)
		    	m_nearWhiteMeasureArray[i]=p->m_nearWhiteMeasureArray[i];
			break;

		case DUPLPRIMARIESSAT:		// Primaries saturation measure
			m_redSatMeasureArray.SetSize(p->m_redSatMeasureArray.GetSize());
			m_greenSatMeasureArray.SetSize(p->m_greenSatMeasureArray.GetSize());
			m_blueSatMeasureArray.SetSize(p->m_blueSatMeasureArray.GetSize());
			m_yellowSatMeasureArray.SetSize(p->m_yellowSatMeasureArray.GetSize());
			m_cyanSatMeasureArray.SetSize(p->m_cyanSatMeasureArray.GetSize());
			m_magentaSatMeasureArray.SetSize(p->m_magentaSatMeasureArray.GetSize());
			m_cc24SatMeasureArray.SetSize(p->m_cc24SatMeasureArray.GetSize());
			m_cc24SatMeasureArray_master.SetSize(p->m_cc24SatMeasureArray_master.GetSize());
			for(int i=0;i<m_redSatMeasureArray.GetSize();i++)
			{
				m_redSatMeasureArray[i]=p->m_redSatMeasureArray[i];
				m_greenSatMeasureArray[i]=p->m_greenSatMeasureArray[i];
				m_blueSatMeasureArray[i]=p->m_blueSatMeasureArray[i];
			}
			for(int i=0;i<m_cc24SatMeasureArray.GetSize();i++)
				m_cc24SatMeasureArray[i]=p->m_cc24SatMeasureArray[i];
			for(int i=0;i<m_cc24SatMeasureArray_master.GetSize();i++)
				m_cc24SatMeasureArray_master[i]=p->m_cc24SatMeasureArray_master[i];
			m_userPatchSets = p->m_userPatchSets;
			m_activeUserSet = p->m_activeUserSet;
			break;

		case DUPLSECONDARIESSAT:		// Secondaries saturation measure
			m_redSatMeasureArray.SetSize(p->m_redSatMeasureArray.GetSize());
			m_greenSatMeasureArray.SetSize(p->m_greenSatMeasureArray.GetSize());
			m_blueSatMeasureArray.SetSize(p->m_blueSatMeasureArray.GetSize());
			m_yellowSatMeasureArray.SetSize(p->m_yellowSatMeasureArray.GetSize());
			m_cyanSatMeasureArray.SetSize(p->m_cyanSatMeasureArray.GetSize());
			m_magentaSatMeasureArray.SetSize(p->m_magentaSatMeasureArray.GetSize());
			m_cc24SatMeasureArray.SetSize(p->m_cc24SatMeasureArray.GetSize());
			m_cc24SatMeasureArray_master.SetSize(p->m_cc24SatMeasureArray_master.GetSize());
			for(int i=0;i<m_yellowSatMeasureArray.GetSize();i++)
			{
				m_yellowSatMeasureArray[i]=p->m_yellowSatMeasureArray[i];
				m_cyanSatMeasureArray[i]=p->m_cyanSatMeasureArray[i];
				m_magentaSatMeasureArray[i]=p->m_magentaSatMeasureArray[i];
			}
			for(int i=0;i<m_cc24SatMeasureArray.GetSize();i++)
				m_cc24SatMeasureArray[i]=p->m_cc24SatMeasureArray[i];
			for(int i=0;i<m_cc24SatMeasureArray_master.GetSize();i++)
				m_cc24SatMeasureArray_master[i]=p->m_cc24SatMeasureArray_master[i];
			m_userPatchSets = p->m_userPatchSets;
			m_activeUserSet = p->m_activeUserSet;
			break;

		case DUPLPRIMARIESCOL:		// Primaries measure
			for(int i=0;i<m_primariesArray.GetSize();i++)
				m_primariesArray[i]=p->m_primariesArray[i];	
				m_PrimeWhite = p->m_PrimeWhite;
				m_bPrimeWhiteMeasured = p->m_bPrimeWhiteMeasured;
			break;

		case DUPLSECONDARIESCOL:		// Secondaries measure
			for(int i=0;i<m_secondariesArray.GetSize();i++)
				m_secondariesArray[i]=p->m_secondariesArray[i];
				m_PrimeWhite = p->m_PrimeWhite;
				m_bPrimeWhiteMeasured = p->m_bPrimeWhiteMeasured;
			break;

		case DUPLCONTRAST:		// Contrast measure
			m_OnOffBlack=p->m_OnOffBlack;
			m_OnOffWhite=p->m_OnOffWhite;
			m_bOnOffWhiteMeasured=p->m_bOnOffWhiteMeasured;
			m_AnsiBlack=p->m_AnsiBlack;
			m_AnsiBlack=p->m_AnsiBlack;
			break;

		case DUPLINFO:		// Info
			m_infoStr=p->m_infoStr;
			break;

		case DUPLPROFILE:	// Display profile (whole capture + metadata + drift anchors)
			m_profileCubeSize      = p->m_profileCubeSize;
			m_profileGrayExtras    = p->m_profileGrayExtras;
			m_profileDriftComp     = p->m_profileDriftComp;
			m_profileCaptureSeconds= p->m_profileCaptureSeconds;
			m_profileMeasureArray.Copy(p->m_profileMeasureArray);
			m_profileDriftAnchors  = p->m_profileDriftAnchors;
			m_profileDriftAnchorIdx= p->m_profileDriftAnchorIdx;
			m_profileGenCacheKey   = -1;	// force regen of the stimulus cache
			// The cube is scored against the document's whites (prime, or on/off
			// under HDTVa/HDTVb and the sub-90% fallback) and its references are
			// built from the gray white and on/off black -- all of which a capture
			// publishes. They travel with the profile, or the copy is scored
			// differently from the original. Only into a document that lacks them:
			// the caller copies the dialog's ticked sections first, so a grayscale
			// or primaries run the user chose to copy wins.
			if ( p->m_bOnOffWhiteMeasured && ! m_bOnOffWhiteMeasured )
			{
				Copy ( p, DUPLGRAYLEVEL );	// grays + on/off white and its flag
				m_OnOffBlack = p->m_OnOffBlack;
			}
			if ( p->m_bPrimeWhiteMeasured && ! m_bPrimeWhiteMeasured )
			{
				m_PrimeWhite = p->m_PrimeWhite;
				m_bPrimeWhiteMeasured = TRUE;
			}
			m_profileGeneration++;
			break;

		default:
			break;
	}
}

void CMeasure::Serialize(CArchive& ar)
{
	CObject::Serialize(ar) ;
	CColor MarkerColor(0.123,0.456,0.789);

	if (ar.IsStoring())
	{
		// Version 22 (issue #193): the v21 layout with the display-profile block
		// always present (empty when there is no profile, the two white-was-
		// measured flags at its end either way), then an extension trailer. One
		// version from here on: new fields go in the trailer.
	    int version = 22;
		ar << version;

		StoreActiveSatLevel();	// capture the bound sweeps before writing the store
		SyncActiveUserPatchSetFromBand();	// harvest the active set's measures from the USER band

		ar << GetConfig()->m_BT2390_BS;
		ar << GetConfig()->m_BT2390_WS;
		ar << GetConfig()->m_BT2390_WS1;

		ar << GetConfig()->m_TargetSysGamma;

		ar << GetConfig()->m_MasterMinL;
		ar << GetConfig()->m_MasterMaxL;
		ar << GetConfig()->m_TargetMinL;
		ar << GetConfig()->m_TargetMaxL;
		ar << GetConfig()->m_ContentMaxL;
		ar << GetConfig()->m_FrameAvgMaxL;
		ar << GetConfig()->m_useToneMap;
		ar << GetConfig()->m_bOverRideTargs;
		ar << GetConfig()->m_DiffuseL;

		ar << m_NearWhiteClipCol;
		ar << (int)GetConfig()->m_whiteTarget; //new in 12
		ar << (int)GetConfig()->m_CCMode;
		ar << (int)GetConfig()->m_colorStandard;
		ar << GetConfig()->m_dE_form;
		ar << GetConfig()->m_dE_gray;
		ar << GetConfig()->gw_Weight;
		ar << GetConfig()->m_GammaOffsetType;
		ar << GetConfig()->m_GammaRef;
		ar << GetConfig()->m_GammaRel;
		ar << GetConfig()->m_Split;
		ar << GetConfig()->m_manualWhitex;
		ar << GetConfig()->m_manualWhitey;
		ar << GetConfig()->m_useMeasuredGamma;
		ar << GetConfig()->m_manualBluex;
		ar << GetConfig()->m_manualRedx;
		ar << GetConfig()->m_manualGreenx;
		ar << GetConfig()->m_manualBluey;
		ar << GetConfig()->m_manualRedy;
		ar << GetConfig()->m_manualGreeny;

		ar << m_bOverRideBlack; //new in 11
		m_userBlack.Serialize(ar);

		ar << m_grayMeasureArray.GetSize();
		for(int i=0;i<m_grayMeasureArray.GetSize();i++)
			m_grayMeasureArray[i].Serialize(ar);

		// Version 18: explicit grayscale IRE levels (supports non-uniform presets)
		ar << m_grayIRELevelArray.GetSize();
		for(int i=0;i<m_grayIRELevelArray.GetSize();i++)
			ar << m_grayIRELevelArray[i];

		// Version 3: near black and near white added
		ar << m_nearBlackMeasureArray.GetSize();
		for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
			m_nearBlackMeasureArray[i].Serialize(ar);

		ar << m_nearWhiteMeasureArray.GetSize();
		for(int i=0;i<m_nearWhiteMeasureArray.GetSize();i++)
			m_nearWhiteMeasureArray[i].Serialize(ar);

		// Version 2: color saturation added
		ar << m_redSatMeasureArray.GetSize();
		for(int i=0;i<m_redSatMeasureArray.GetSize();i++)
			m_redSatMeasureArray[i].Serialize(ar);

		ar << m_greenSatMeasureArray.GetSize();
		for(int i=0;i<m_greenSatMeasureArray.GetSize();i++)
			m_greenSatMeasureArray[i].Serialize(ar);

		ar << m_blueSatMeasureArray.GetSize();
		for(int i=0;i<m_blueSatMeasureArray.GetSize();i++)
			m_blueSatMeasureArray[i].Serialize(ar);

		ar << m_yellowSatMeasureArray.GetSize();
		for(int i=0;i<m_yellowSatMeasureArray.GetSize();i++)
			m_yellowSatMeasureArray[i].Serialize(ar);

		ar << m_cyanSatMeasureArray.GetSize();
		for(int i=0;i<m_cyanSatMeasureArray.GetSize();i++)
			m_cyanSatMeasureArray[i].Serialize(ar);

		ar << m_magentaSatMeasureArray.GetSize();
		for(int i=0;i<m_magentaSatMeasureArray.GetSize();i++)
			m_magentaSatMeasureArray[i].Serialize(ar);

		//write end marker to limit storage size to real data limits version 13
		ar << m_cc24SatMeasureArray.GetSize();
		for(int i=0;i<m_cc24SatMeasureArray.GetSize();i++)
		{
			if (m_cc24SatMeasureArray[i].isValid())
			{
				m_cc24SatMeasureArray[i].Serialize(ar);
				ar << i;
			}
		}
		MarkerColor.Serialize(ar);

		ar << m_cc24SatMeasureArray_master.GetSize();
		for(int i=0;i<m_cc24SatMeasureArray_master.GetSize();i++)
		{
			if (m_cc24SatMeasureArray_master[i].isValid())
			{
				m_cc24SatMeasureArray_master[i].Serialize(ar);
				ar << i;
			}
		}
		MarkerColor.Serialize(ar);

		// Version 1 again
		ar << m_measurementsArray.GetSize();
		for(int i=0;i<m_measurementsArray.GetSize();i++)
			m_measurementsArray[i].Serialize(ar);

		m_primariesArray[0].Serialize(ar);
		m_primariesArray[1].Serialize(ar);
		m_primariesArray[2].Serialize(ar);

		m_secondariesArray[0].Serialize(ar);
		m_secondariesArray[1].Serialize(ar);
		m_secondariesArray[2].Serialize(ar);

		m_OnOffBlack.Serialize(ar);
		m_OnOffWhite.Serialize(ar);
		m_AnsiBlack.Serialize(ar);
		m_AnsiWhite.Serialize(ar);
//version 9
		// Stored verbatim, placeholder included. Substituting noDataColor for an
		// unmeasured white would collapse it onto the "primaries were deleted"
		// state, which loads as INVALID -- and Export's unguarded
		// GetPrimeWhite().GetY() sites would then read FX_NODATA (-99999.99) where
		// they used to read the placeholder. m_bPrimeWhiteMeasured travels as its
		// own field in version 21 instead (see the profile block below).
		m_PrimeWhite.Serialize(ar);

		ar << m_infoStr;

		ar << m_bIREScaleMode;

		// Version 19: multi-level saturation store
		ar << m_activeSatLevel;
		ar << (int) m_satLevelStore.size();
		for ( size_t s = 0; s < m_satLevelStore.size(); s++ )
		{
			ar << m_satLevelStore[s].stimLevel;
			for ( int c = 0; c < 6; c++ )
			{
				ar << (int) m_satLevelStore[s].sat[c].size();
				for ( size_t i = 0; i < m_satLevelStore[s].sat[c].size(); i++ )
					m_satLevelStore[s].sat[c][i].Serialize(ar);
			}
		}

		// Version 20: display profile capture. Since version 22 the block is
		// always written; without a profile it is the settings, an empty
		// measure list (just the end marker) and no anchors.
		if ( ! HasProfileMeasures() )
		{
			ar << m_profileCubeSize;
			ar << m_profileGrayExtras;
			ar << m_profileDriftComp;
			ar << m_profileCaptureSeconds;
			ar << (int) 0;
			MarkerColor.Serialize(ar);
			ar << (int) 0;
			// The loader reads the flags at the end of every version 21+ profile
			// block, and since version 22 that block is always present.
			ar << m_bPrimeWhiteMeasured;
			ar << m_bOnOffWhiteMeasured;
		}
		else
		{
			ar << m_profileCubeSize;
			ar << m_profileGrayExtras;
			ar << m_profileDriftComp;
			ar << m_profileCaptureSeconds;

			ar << (int) m_profileMeasureArray.GetSize();	// loader reads an int; match the sibling counts + x64 width
			for(int i=0;i<m_profileMeasureArray.GetSize();i++)
			{
				if (m_profileMeasureArray[i].isValid())
				{
					m_profileMeasureArray[i].Serialize(ar);
					ar << i;
				}
			}
			MarkerColor.Serialize(ar);

			ar << (int) m_profileDriftAnchors.size();
			for ( size_t i = 0; i < m_profileDriftAnchors.size(); i++ )
			{
				ar << m_profileDriftAnchorIdx[i];
				m_profileDriftAnchors[i].Serialize(ar);
			}

			// Version 21: the two white-was-measured flags, appended so a version-20
			// profile still reads. Without them a reload falls back to recognising
			// the placeholder by its signature (IsPlaceholderWhite), which is right
			// for every white this build writes but is a value match, not a record.
			// Only profile documents carry the flags; see Measure.h.
			ar << m_bPrimeWhiteMeasured;
			ar << m_bOnOffWhiteMeasured;
		}

		// The trailer carries the user patch set collection (tag
		// MEASURE_USER_PATCH_SETS, libHCFR/UserPatchSetStream.h) when there is
		// one; the active set's measures were harvested from the USER band at
		// the top of the store.
		StoreMeasureTrailer ( ar, m_userPatchSets, m_activeUserSet );
	}
	else
	{
	    int version;
		ar >> version;

		if ( version > 22 )
			throw new CNewerSchemaException ( "CMeasure", version );


		if ( version > 16)
		{
			ar >> GetConfig()->m_BT2390_BS;
			ar >> GetConfig()->m_BT2390_WS;
			ar >> GetConfig()->m_BT2390_WS1;
		}

		if ( version > 15)
			ar >> GetConfig()->m_TargetSysGamma;

		if ( version > 14 )
		{
			ar >> GetConfig()->m_MasterMinL;
			ar >> GetConfig()->m_MasterMaxL;
			ar >> GetConfig()->m_TargetMinL;
			ar >> GetConfig()->m_TargetMaxL;
			ar >> GetConfig()->m_ContentMaxL;
			ar >> GetConfig()->m_FrameAvgMaxL;
			ar >> GetConfig()->m_useToneMap;
			ar >> GetConfig()->m_bOverRideTargs;
			ar >> GetConfig()->m_DiffuseL;
		}

		if ( version > 13 )
			ar >> m_NearWhiteClipCol;

		if ( version > 11)
		{
			BOOL over = FALSE;
			int in[8];
			double in2[11];

			for (int i=0;i<7;i++)
				ar >> in[i];

			for (int i=0;i<5;i++)
				ar >> in2[i];

			ar >> in[7];

			for (int i=5;i<11;i++)
				ar >> in2[i];

			if ( in[0] != (int)GetConfig()->m_whiteTarget ||
					 in[1] != (int)GetConfig()->m_CCMode ||
					 in[2] != (int)GetConfig()->m_colorStandard ||
					 in[3] != GetConfig()->m_dE_form ||
					 in[4] != GetConfig()->m_dE_gray ||
					 in[5] != GetConfig()->gw_Weight ||
					 in[6] != GetConfig()->m_GammaOffsetType || 
					 in2[0] != GetConfig()->m_GammaRef ||
					 in2[1] != GetConfig()->m_GammaRel ||
					 in2[2] != GetConfig()->m_Split ||
					 in2[3] != GetConfig()->m_manualWhitex || 
					 in2[4] != GetConfig()->m_manualWhitey || 
					 in[7] != GetConfig()->m_useMeasuredGamma ||
					 in2[5] != GetConfig()->m_manualBluex ||
					 in2[6] != GetConfig()->m_manualRedx ||
					 in2[7] != GetConfig()->m_manualGreenx ||
					 in2[8] != GetConfig()->m_manualBluey ||
					 in2[9] != GetConfig()->m_manualRedy ||
					 in2[10] != GetConfig()->m_manualGreeny )
				over = TRUE;

			if (over)
			{
				CString msg;
				msg.SetString("Preferences in saved file differ from active preferences, overwrite?");
				if (GetColorApp()->InMeasureMessageBox(msg,"Warning", MB_YESNO | MB_ICONWARNING) != IDYES )
					over = FALSE;
			}

			if (over)
			{
				GetConfig()->m_whiteTarget = WhiteTarget(in[0]);
				GetConfig()->m_CCMode = CCPatterns(in[1]);
				GetConfig()->m_colorStandard = ColorStandard(in[2]);
				// Read the old white before freeing the reference: the "Custom Color
				// only" branch below passes it, as ApplySettings does (SHELL-016), and
				// used to read it from the freed object. The constructor only uses it
				// for a custom white, which that branch excludes.
				ColorXYZ savedRefWhite;
				if (GetColorApp()->m_pColorReference)
				{
					savedRefWhite = GetColorApp()->m_pColorReference->GetWhite();
					delete GetColorApp()->m_pColorReference;
					GetColorApp()->m_pColorReference = NULL;
				}
				if (WhiteTarget(in[0]) == DCUST && in[2] != CUSTOM) //Custom White only
				{
					ColorxyY whitecolor = ColorxyY(in2[3], in2[4]);
					GetColorApp()->m_pColorReference = new CColorReference(ColorStandard(in[2]), WhiteTarget(in[0]), -1, " modified", ColorXYZ(whitecolor));
				}
				else if (in[2] == CUSTOM && in[0] != DCUST) 	//Custom Color only
				{
					ColorxyY redcolor = ColorxyY(in2[6], in2[9]);
					ColorxyY greencolor = ColorxyY(in2[7], in2[10]);
					ColorxyY bluecolor = ColorxyY(in2[5], in2[8]);
					GetColorApp()->m_pColorReference = new CColorReference(ColorStandard(in[2]), WhiteTarget(in[0]), -1, " modified", savedRefWhite, redcolor, greencolor, bluecolor);
				}
				else if (in[2] == CUSTOM && in[0] == DCUST)	//Both
				{
					ColorxyY whitecolor = ColorxyY(in2[3], in2[4]);
					ColorxyY redcolor = ColorxyY(in2[6], in2[9]);
					ColorxyY greencolor = ColorxyY(in2[7], in2[10]);
					ColorxyY bluecolor = ColorxyY(in2[5], in2[8]);
					GetColorApp()->m_pColorReference = new CColorReference(ColorStandard(in[2]), WhiteTarget(in[0]), -1, " modified", ColorXYZ(whitecolor), redcolor, greencolor, bluecolor);
				}
				else
					GetColorApp()->m_pColorReference = new CColorReference(ColorStandard(in[2]), WhiteTarget(in[0]), in[6]);
				GetConfig()->m_dE_form = in[3];
				GetConfig()->m_dE_gray = in[4];
				GetConfig()->gw_Weight = in[5];
				GetConfig()->m_GammaOffsetType = in[6];

				GetConfig()->m_GammaRef = in2[0];
				GetConfig()->m_GammaRel = in2[1];
				GetConfig()->m_Split = in2[2];
				GetConfig()->m_manualWhitex = in2[3];
				GetConfig()->m_manualWhitey = in2[4];

				GetConfig()->m_useMeasuredGamma = in[7];

				GetConfig()->m_manualBluex = in2[5];
				GetConfig()->m_manualRedx = in2[6];
				GetConfig()->m_manualGreenx = in2[7];
				GetConfig()->m_manualBluey = in2[8];
				GetConfig()->m_manualRedy = in2[9];
				GetConfig()->m_manualGreeny = in2[10];
			}

		}

		if (version > 10)
		{
			ar >> m_bOverRideBlack;
			m_userBlack.Serialize(ar);
		}

		int size, gsize;

		ar >> gsize;
		m_grayMeasureArray.SetSize(gsize);
		for(int i=0;i<m_grayMeasureArray.GetSize();i++)
			m_grayMeasureArray[i].Serialize(ar);

		// Version 18: explicit grayscale IRE levels (else fall back to even distribution)
		m_grayIRELevelArray.RemoveAll();
		if ( version > 17 )
		{
			int lsize;
			ar >> lsize;
			m_grayIRELevelArray.SetSize(lsize);
			for(int i=0;i<m_grayIRELevelArray.GetSize();i++)
				ar >> m_grayIRELevelArray[i];
		}

		if ( version > 2 )
		{
			ar >> size;
			m_nearBlackMeasureArray.SetSize(size);
			for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
				m_nearBlackMeasureArray[i].Serialize(ar);

			ar >> size;
			m_nearWhiteMeasureArray.SetSize(size);
			for(int i=0;i<m_nearWhiteMeasureArray.GetSize();i++)
				m_nearWhiteMeasureArray[i].Serialize(ar);
		}
		else
		{
			m_nearBlackMeasureArray.SetSize(5);
			m_nearWhiteMeasureArray.SetSize(5);
			for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
			{
				m_nearBlackMeasureArray[i]=noDataColor;
				m_nearWhiteMeasureArray[i]=noDataColor;
			}
		}

		if ( version > 1 )
		{
			ar >> size;
			m_redSatMeasureArray.SetSize(size);
			for(int i=0;i<m_redSatMeasureArray.GetSize();i++)
				m_redSatMeasureArray[i].Serialize(ar);

			ar >> size;
			m_greenSatMeasureArray.SetSize(size);
			for(int i=0;i<m_greenSatMeasureArray.GetSize();i++)
				m_greenSatMeasureArray[i].Serialize(ar);

			ar >> size;
			m_blueSatMeasureArray.SetSize(size);
			for(int i=0;i<m_blueSatMeasureArray.GetSize();i++)
				m_blueSatMeasureArray[i].Serialize(ar);

			ar >> size;
			m_yellowSatMeasureArray.SetSize(size);
			for(int i=0;i<m_yellowSatMeasureArray.GetSize();i++)
				m_yellowSatMeasureArray[i].Serialize(ar);

			ar >> size;
			m_cyanSatMeasureArray.SetSize(size);
			for(int i=0;i<m_cyanSatMeasureArray.GetSize();i++)
				m_cyanSatMeasureArray[i].Serialize(ar);

			ar >> size;
			m_magentaSatMeasureArray.SetSize(size);
			for(int i=0;i<m_magentaSatMeasureArray.GetSize();i++)
				m_magentaSatMeasureArray[i].Serialize(ar);

			if ( version >= 8 )
			{
				ar >> size;
				m_cc24SatMeasureArray.SetSize(max(size, MAX_USER_CC_PATCH_SIZE));
				if ( version <= 12)
				{
					for(int i=0;i<size;i++)
						m_cc24SatMeasureArray[i].Serialize(ar);
				} else
				{
					for(int i=0;i<size;i++)
					{
						CColor inColor;
						int j = 0;
						inColor.Serialize(ar);
						if (inColor.GetX() == 0.123 && inColor.GetY() == 0.456 && inColor.GetZ() == 0.789)
							break;
						else
						{
							ar >> j;
							m_cc24SatMeasureArray[j] = inColor;
						}
					}
				}
				if ( version >= 10)
				{
					ar >> size;
					m_cc24SatMeasureArray_master.SetSize(max(size, 5 * MAX_USER_CC_PATCH_SIZE));
					if (version <= 12)
					{
						for(int i=0;i<size;i++)
							m_cc24SatMeasureArray_master[i].Serialize(ar);
						m_CCStr=GetCCStr();
					}
					else //version for smaller save files (doesn't save/restore nodata values)
					{
						for(int i=0;i<size;i++)
						{
							CColor inColor;
							int j = 0;
							inColor.Serialize(ar);
							if (inColor.GetX() == 0.123 && inColor.GetY() == 0.456 && inColor.GetZ() == 0.789)
								break;
							else
							{
								ar >> j;
								m_cc24SatMeasureArray_master[j] = inColor;
							}
							m_CCStr=GetCCStr();
						}
					}
				}
				else
					m_bpreV10 = 1;
			}
			else
				m_bpreV10 = 1;			
		}
		else
		{
			m_redSatMeasureArray.SetSize(5);
			m_greenSatMeasureArray.SetSize(5);
			m_blueSatMeasureArray.SetSize(5);
			m_yellowSatMeasureArray.SetSize(5);
			m_cyanSatMeasureArray.SetSize(5);
			m_magentaSatMeasureArray.SetSize(5);
			m_cc24SatMeasureArray.SetSize(RANDOM250);
			for(int i=0;i<m_cc24SatMeasureArray.GetSize();i++) 
				m_cc24SatMeasureArray[i]=noDataColor;
			for(int i=0;i<m_redSatMeasureArray.GetSize();i++)
			{
				m_redSatMeasureArray[i]=noDataColor;
				m_greenSatMeasureArray[i]=noDataColor;
				m_blueSatMeasureArray[i]=noDataColor;
				m_yellowSatMeasureArray[i]=noDataColor;
				m_cyanSatMeasureArray[i]=noDataColor;
				m_magentaSatMeasureArray[i]=noDataColor;
			}
		}
		
		ar >> size;
		m_measurementsArray.SetSize(size);
		for(int i=0;i<m_measurementsArray.GetSize();i++)
			m_measurementsArray[i].Serialize(ar);

		m_primariesArray[0].Serialize(ar);
		m_primariesArray[1].Serialize(ar);
		m_primariesArray[2].Serialize(ar);

		m_secondariesArray[0].Serialize(ar);
		m_secondariesArray[1].Serialize(ar);
		m_secondariesArray[2].Serialize(ar);

		m_OnOffBlack.Serialize(ar);
		if (!m_OnOffBlack.isValid() && gsize > 0)
			m_OnOffBlack = 	m_grayMeasureArray[0];
		m_OnOffWhite.Serialize(ar);
		m_AnsiBlack.Serialize(ar);
		m_AnsiWhite.Serialize(ar);
		if ( version > 8 )
			m_PrimeWhite.Serialize(ar);
		else
		{
			m_PrimeWhite = m_OnOffWhite;
			if (gsize > 0)
				m_OnOffWhite = m_grayMeasureArray[gsize-1];
		}
		// Provisional: version 21 overwrites both from the file at the end of the
		// profile block. Every other version stores the constructor's placeholder
		// verbatim when nothing was measured, so recognise it by its signature.
		// isValid() alone would read it as measured -- and then the sub-90% CC
		// override swaps a real prime white for the nominal on/off one, so the
		// same document's dE changes just by being saved and reopened.
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid() && ! IsPlaceholderWhite ( m_PrimeWhite, false );
		m_bOnOffWhiteMeasured = m_OnOffWhite.isValid() && ! IsPlaceholderWhite ( m_OnOffWhite, true );

		ar >> m_infoStr;
		if (m_infoStr.Find("\n") < 1)
			SetInfoString((CString)"Calibration by: \r\nDisplay: \r\nNote: \r\n");

		if ( version > 4 && version < 7 )
		{
            BOOL bUseAdjustmentMatrix;
            Matrix XYZAdjustmentMatrix;
            CString XYZAdjustmentComment;
			ar >> bUseAdjustmentMatrix;
			XYZAdjustmentMatrix.Serialize(ar);
			ar >> XYZAdjustmentComment;
		}

		if ( version > 5 )
			ar >> m_bIREScaleMode;
		else
			m_bIREScaleMode = FALSE;

		// Version 19: multi-level saturation store
		m_satLevelStore.clear();
		m_activeSatLevel = 1.0;
		if ( version > 18 )
		{
			int nLevels;
			ar >> m_activeSatLevel;
			ar >> nLevels;
			m_satLevelStore.resize ( nLevels );
			for ( int s = 0; s < nLevels; s++ )
			{
				ar >> m_satLevelStore[s].stimLevel;
				for ( int c = 0; c < 6; c++ )
				{
					int nColors;
					ar >> nColors;
					m_satLevelStore[s].sat[c].resize ( nColors );
					for ( int i = 0; i < nColors; i++ )
						m_satLevelStore[s].sat[c][i].Serialize(ar);
				}
			}
		}

		// Version 20: display profile capture
		ClearProfileMeasures();
		if ( version > 19 )
		{
			ar >> m_profileCubeSize;
			ar >> m_profileGrayExtras;
			ar >> m_profileDriftComp;
			ar >> m_profileCaptureSeconds;
			// 0 is "no profile"; anything else must be a size GenerateProfileColors
			// itself accepts. Unchecked, a garbage N reaches the 3D viewer, whose
			// N^3 overflows int and indexes the array out of bounds.
			if ( m_profileCubeSize != 0 && GenerateProfileColors ( NULL, 0, m_profileCubeSize, false ) < 0 )
				AfxThrowArchiveException ( CArchiveException::badIndex, NULL );

			ar >> size;
			// a count outside what the app can ever write means the stream is
			// corrupt: abort the load (standard archive error) instead of
			// attempting a multi-GB SetSize from a garbage value
			if ( size < 0 || size > MAX_USER_CC_PATCH_SIZE )
				AfxThrowArchiveException ( CArchiveException::badIndex, NULL );
			m_profileMeasureArray.SetSize(size);
			for(int i=0;i<size;i++)
				m_profileMeasureArray[i]=noDataColor;
			// size+1 iterations: a fully-valid array writes size pairs and THEN the
			// end marker, which must still be consumed to keep the stream in sync
			for(int i=0;i<size+1;i++)
			{
				CColor inColor;
				int j = 0;
				inColor.Serialize(ar);
				if (inColor.GetX() == 0.123 && inColor.GetY() == 0.456 && inColor.GetZ() == 0.789)
					break;
				else
				{
					ar >> j;
					// index comes straight from the archive; guard against a
					// corrupt/hand-edited file writing out of bounds
					if ( j >= 0 && j < size )
						m_profileMeasureArray[j] = inColor;
				}
			}

			int nAnchors;
			ar >> nAnchors;
			// anchors are written every kProfileAnchorInterval patches, so the
			// legit ceiling is tiny; same corrupt-stream guard as above
			if ( nAnchors < 0 || nAnchors > 1024 )
				AfxThrowArchiveException ( CArchiveException::badIndex, NULL );
			m_profileDriftAnchors.resize(nAnchors);
			m_profileDriftAnchorIdx.resize(nAnchors);
			for ( int i = 0; i < nAnchors; i++ )
			{
				ar >> m_profileDriftAnchorIdx[i];
				m_profileDriftAnchors[i].Serialize(ar);
			}

			// Version 21: the stored flags replace the signature match made above.
			if ( version > 20 )
			{
				ar >> m_bPrimeWhiteMeasured;
				ar >> m_bOnOffWhiteMeasured;
			}
			m_profileGeneration++;
		}

		// Version 22: extension trailer, the last thing in the block. A
		// document without the MEASURE_USER_PATCH_SETS tag (every one before
		// version 22, and any saved without a loaded set) has no sets.
		m_userPatchSets.clear();
		m_activeUserSet = -1;
		if ( version >= 22 )
		{
			std::vector<CUserPatchSet> sets;
			int active = -1;
			LoadMeasureTrailer ( ar, sets, active );
			m_userPatchSets.swap ( sets );
			m_activeUserSet = active;
		}

		// A set-less document whose USER band holds readings gets them wrapped
		// into one active set here, whatever its version: with no set loaded,
		// GetCColors shows USER as empty ("No sequence loaded") and the
		// readings would sit under no definition. No-op when sets were loaded
		// or the band is empty.
		MigrateLegacyUserBand ();

		// Labels are not stored: every color-checker reading that kept its
		// provenance gets its label back from its stimulus (RelabelReading).
		RelabelLoadedReadings ();

		// The sweeps-active text names the user patch sets, which arrive with
		// the trailer above - after the band was read and the text first built.
		m_CCStr = GetCCStr ();

		StoreActiveSatLevel();	// seed/sync the active entry from the bound sweeps

	}
	m_isModified = FALSE;
}

CColor CMeasure::GetProfileMeasure(int i) const
{
	ASSERT(i >= 0 && i < m_profileMeasureArray.GetSize());
	return m_profileMeasureArray[i];
}

void CMeasure::ClearProfileMeasures()
{
	m_profileMeasureArray.SetSize(0);
	m_profileDriftAnchors.clear();
	m_profileDriftAnchorIdx.clear();
	m_profileCubeSize = 0;
	m_profileGrayExtras = FALSE;
	m_profileDriftComp = FALSE;
	m_profileCaptureSeconds = 0.0;
	m_profileGenCache.clear();
	m_profileGenCacheKey = -1;
	m_profileGeneration++;
}

ColorRGBDisplay CMeasure::GetProfilePatchRGB(int i)
{
	int key = m_profileCubeSize * 2 + ( m_profileGrayExtras ? 1 : 0 );
	if ( key != m_profileGenCacheKey )
	{
		int n = GenerateProfileColors ( NULL, 0, m_profileCubeSize, m_profileGrayExtras != FALSE );
		m_profileGenCache.assign ( ( n > 0 ) ? n : 0, ColorRGBDisplay(0.0) );
		if ( n > 0 )
			GenerateProfileColors ( &m_profileGenCache[0], n, m_profileCubeSize, m_profileGrayExtras != FALSE );
		m_profileGenCacheKey = key;
	}
	if ( i < 0 || i >= (int)m_profileGenCache.size() )
		return ColorRGBDisplay(0.0);
	return m_profileGenCache[i];
}

// Theoretical reference for profile patch i: the same signal-path model the
// grid applies to color-checker patches (GetRefCC24Sat's generic branch) --
// gamma-decode, XYZ round-trip through the working color space, clamp, 8-bit
// video quantization, then the configured gamma/EOTF -- sourced from the
// generated patch stimulus instead of a CC table.
void CMeasure::GetRefProfileSat(int i, CColor & ccRef)
{
	ColorRGBDisplay rgbd = GetProfilePatchRGB ( i );
	CColorReference cRef = GetColorReference();
	CColor White = GetGrayScaleWhite ();
	CColor Black = GetGrayScaleBlack();
	double gamma = GetConfig()->m_useMeasuredGamma?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef);
	CColor tempColor;
	int mode = GetConfig()->m_GammaOffsetType;
	if (GetConfig()->m_colorStandard == sRGB) mode = 99;

	// Snap the reference onto the SAME native video grid the generators and the
	// (simulated) sensor use, so patch == reference == sensor -> 0 dE. Formerly a
	// hardcoded floor(v*219+0.5)/219 (8-bit limited only); use SnapToVideoGrid so
	// 10-bit / full-range configs land on 876 / 1023 / 255 instead of 219.
	// The grid is the one patch i's reading went out on when its stamp proves
	// it (ReadingReferenceGrid, StampReference.h), else the current setting.
	// The capture sends the cube as generated (GenerateProfileColors) unless
	// RemapProfileToTransport snapped it, so a reading whose stimulus is exactly
	// the generated patch was not quantized before the generator encoded it.
	const CColor * pReading = ( i >= 0 && i < m_profileMeasureArray.GetSize() ) ? & m_profileMeasureArray[i] : NULL;
	bool unquantized = false;
	if ( pReading != NULL && pReading->HasStimulusValue() )
	{
		const ColorRGBDisplay s = pReading->GetStimulusValue();
		unquantized = ( s[0] == rgbd[0] && s[1] == rgbd[1] && s[2] == rgbd[2] );
	}
	const StampReferenceGridResult grid = ReadingReferenceGrid ( pReading, GetConfig()->GetUse10bitLevels() != FALSE,
																 GetConfig()->GetRGB16_235() != FALSE, unquantized );
	bool b10 = grid.b10bit;
	bool lim = grid.is16_235;

	// Linearize the drive percents. The profile is a NON-RECALC set (the cube is
	// displayed as-is, modulo the pseudo-space remap below): in modes 5/7 the
	// percents are EOTF-encoded signals, so linearize with the pure signal EOTF
	// exactly as GetRefCC24Sat's non-recalc pseudo-space branch and
	// RemapProfileToTransport do -- PQ with m_TargetMaxL = 10000 passed explicitly
	// (the display's tone clip belongs to the decode below, never to the signal
	// round trip; /100 puts it on the 1.0 = 10000 nits scale the -5 encoder
	// expects), HLG via the display-independent inverse OETF. Using pow(2.22)
	// here in PQ blew the reference luminance up to peak on every mid patch.
	double r, g, b;
	if ( mode == 5 || mode == 7 )
	{
		double sr = rgbd[0] / 100., sg = rgbd[1] / 100., sb = rgbd[2] / 100.;
		if ( mode == 7 )
		{
			r = HLG_SignalToScene(sr);
			g = HLG_SignalToScene(sg);
			b = HLG_SignalToScene(sb);
		}
		else
		{
			r = (sr <= 0.0) ? 0.0 : getL_EOTF(sr, noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
			g = (sg <= 0.0) ? 0.0 : getL_EOTF(sg, noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
			b = (sb <= 0.0) ? 0.0 : getL_EOTF(sb, noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
		}
	}
	else
	{
		r = pow(rgbd[0]/100.,2.22);
		g = pow(rgbd[1]/100.,2.22);
		b = pow(rgbd[2]/100.,2.22);
	}

	// UHDTV3/4 (P3-in-2020): define the patch in INNER (content, e.g. P3) space,
	// then read it back as the TRANSPORT (BT.2020) wire encoding -- the exact
	// GetRefCC24Sat model. The capture remaps the DISPLAYED cube the same way
	// (RemapProfileToTransport), so measured == reference and both land inside the
	// inner (P3) gamut. For plain (non-container) standards the round trip is an
	// identity, so this reduces to the raw-wire model.
	tempColor.SetRGBValue(ColorRGB(r,g,b), (GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerInnerReference(GetColorReference()):cRef);
	ColorRGB aRGBColor = tempColor.GetRGBValue((GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerTransportReference(GetColorReference()):cRef);
	r = aRGBColor[0];
	g = aRGBColor[1];
	b = aRGBColor[2];

	// same NaN guard as GetRefCC24Sat: round-trip can go fractionally negative
	if (r < 0.) r = 0.;
	if (g < 0.) g = 0.;
	if (b < 0.) b = 0.;

	double qr,qg,qb;
	if (mode == 5 || mode == 7)
	{
		// r,g,b are the inner->transport-remapped LINEAR values (SET inner / GET
		// transport above), so PQ/HLG-encode them to the wire signal, snap on the
		// native grid, then decode -- the identical chain as GetRefCC24Sat's
		// (non-rawWire) HDR branch. The capture applies the matching remap+encode
		// (RemapProfileToTransport), so reference == displayed signal.
		qr = getL_EOTF(r,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode);
		qg = getL_EOTF(g,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode);
		qb = getL_EOTF(b,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode);
		qr = SnapToVideoGrid( qr, b10, lim );
		qg = SnapToVideoGrid( qg, b10, lim );
		qb = SnapToVideoGrid( qb, b10, lim );
		r = getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
		g = getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
		b = getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
	}
	// mode 99 (sRGB standard) must take this branch too: without it the sRGB
	// reference stayed 2.22-decoded and UNQUANTIZED while the wire/sensor are
	// sRGB-decoded and grid-snapped -- same omission GetRefCC24Sat fixed
	// (see its "|| mode == 99" and comment; worst on dark patches).
	if ( mode == 6 || mode == 4 || mode == 8 || mode == 99 )
	{
		qr = (r==0)?0:pow(r, 1.0 / 2.22);
		qg = (g==0)?0:pow(g, 1.0 / 2.22);
		qb = (b==0)?0:pow(b, 1.0 / 2.22);
		qr = SnapToVideoGrid( qr, b10, lim );
		qg = SnapToVideoGrid( qg, b10, lim );
		qb = SnapToVideoGrid( qb, b10, lim );
		// Inputs here are generated in [0,1] (never EXTENDED/WTW); the super-white reference extrapolation lives in GetRefCC24Sat only.
		r=(r<=0||r>=1)?min(max(r,0),1):getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
		g=(g<=0||g>=1)?min(max(g,0),1):getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
		b=(b<=0||b>=1)?min(max(b,0),1):getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
	}
	else if ( mode < 4 )
	{
		qr = (r==0)?0:pow(r, 1.0 / 2.22);
		qg = (g==0)?0:pow(g, 1.0 / 2.22);
		qb = (b==0)?0:pow(b, 1.0 / 2.22);
		qr = SnapToVideoGrid( qr, b10, lim );
		qg = SnapToVideoGrid( qg, b10, lim );
		qb = SnapToVideoGrid( qb, b10, lim );
		r=(qr<=0||qr>=1)?min(max(qr,0),1):pow(qr, gamma);
		g=(qg<=0||qg>=1)?min(max(qg,0),1):pow(qg, gamma);
		b=(qb<=0||qb>=1)?min(max(qb,0),1):pow(qb, gamma);
	}

	ccRef.ClearSpectrumLux();
	ccRef.SetRGBValue(ColorRGB(r,g,b),(GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerTransportReference(GetColorReference()):cRef);
}

// dE for a measured profile patch against its theoretical reference, using the
// SAME conventions as the measures grid (CMainView::GetItemText, CC24 branch):
// bRef standard selection, gw_Weight, and -- crucially -- the PQ-HDR bridge
// (mode 5) that scales the normalized reference to absolute nits and adjusts
// YWhite/RefWhite via tmWhite. SDR (mode != 5) keeps the plain relative path.
// Returns -1.0 to skip (invalid / blackish / non-finite).
//
// pdL/pdC/pdH optionally receive the component split of the SAME dE. They are
// filled here, sharing the reference and white derived below, because a caller
// that re-derived them would have to duplicate the white-selection chain and the
// mode-5 nits bridge -- exactly the divergence GetColorDENorm was introduced to
// stop. Pass NULL (via the ComputeProfileDE wrapper) to skip the extra work.
double CMeasure::ComputeProfileDEEx(const CColor & c, int i, ProfileDEParts * pParts)
{
	// Reset the breakdown up front: every skip path below returns -1.0 early, and
	// a caller that folded an untouched component into a running sum would be
	// accumulating whatever the struct happened to hold.
	if ( pParts )
		*pParts = ProfileDEParts();

	if ( !c.isValid() )
		return -1.0;
	ColorXYZ xyz = c.GetXYZValue();

	// White reference: the SHARED chain, not a copy of it. This used to re-derive
	// prime-white-then-on/off-then-sub-90% by hand and, in doing so, had dropped
	// the special-standard (HDTVa/HDTVb) branch that every other consumer of a
	// profile patch applies - RGBLevelWnd gates it on `m_displayMode > 4`, which
	// includes profile mode 13 (RGBLevelWnd.cpp ~220). The dE printed for a patch
	// and the RGB-levels bars drawn beside it therefore normalised by DIFFERENT
	// whites under those two standards.
	//
	// bCC = true because mode 13 shares the color-checker white chain: the
	// sub-90%-stimulus fallback is gated on `m_displayMode == 11 || 13` in
	// RGBLevelWnd, not on 11 alone.
	//
	// The call is guarded rather than unconditional because GetColorDEWhiteY ends
	// in the grid's m_TargetMaxL fallback, which would pre-empt the profile-cube
	// fallback below - a nominal luminance must not stand in for the cube's own
	// measured white.
	CColor prime = GetPrimeWhite();
	CColor onoff = GetOnOffWhite();
	bool bSpecial = ( GetConfig()->m_colorStandard == HDTVa || GetConfig()->m_colorStandard == HDTVb );
	double ywForDE = 0.0;
	if ( ( prime.isValid() && prime.GetY() > 0.0 ) || ( onoff.isValid() && onoff.GetY() > 0.0 ) )
		ywForDE = GetColorDEWhiteY( bSpecial, true, false );

	// Neither white usable -- NOT the standalone-capture case: the constructor
	// pre-loads a placeholder for both and a capture now publishes its own prime
	// white. It takes a deleted primaries run (prime white set to noDataColor) on a
	// document whose on/off white is also invalid, e.g. one loaded from an old
	// file. Fall back to the measured white cube node (stimulus 100/100/100 = last
	// grid patch) so dE still shows.
	if ( ywForDE <= 0.0 && m_profileCubeSize >= 2 )
	{
		int wi = m_profileCubeSize * m_profileCubeSize * m_profileCubeSize - 1;
		if ( wi >= 0 && wi < m_profileMeasureArray.GetSize() &&
			 m_profileMeasureArray[wi].isValid() && m_profileMeasureArray[wi].GetY() > 0.0 )
			ywForDE = m_profileMeasureArray[wi].GetY();
	}

	// (near-)black has no defined chromaticity; a chroma dE against it is bogus
	// dE ITP in PQ HDR10 needs no white (IsDEWhiteFree): only the near-black
	// guard applies to it.
	const bool bItpWhiteFree = IsDEWhiteFree ( DEITP_REF_PROFILE, 0, false );
	if ( ( xyz[0] + xyz[1] + xyz[2] ) < 1e-6 || ( ywForDE <= 0.0 && ! bItpWhiteFree ) )
		return -1.0;

	CColor refC;
	GetRefProfileSat( i, refC );
	if ( !refC.isValid() )
		return -1.0;

	CColorReference cRef = GetColorReference();
	CColorReference bRef = ( cRef.m_standard == UHDTV3 || cRef.m_standard == UHDTV4 ) ? ContainerTransportReference( cRef )
						 : ( cRef.m_standard == HDTVa  || cRef.m_standard == HDTVb  ) ? CColorReference( HDTV )
						 : cRef;
	int mode = GetConfig()->m_GammaOffsetType;
	int gw = ( mode == 5 ) ? 3 : GetConfig()->gw_Weight;

	double YWhite = ywForDE, RefWhite = 1.0;
	double itpRefScale = 0.0;	// the reference's scale over raw, for dE ITP
	if ( mode == 5 )	// PQ HDR: match the grid's absolute-nits bridge
	{
		// Same chain as the grid's CC24 dE (GetItemText): reference rescaled
		// from the 1.0 = 10000 nits convention by GetHDRRefScale (the unified,
		// tone-map-aware form the 3D viewer also uses; = 105.95640 with tone
		// mapping off), measurement anchored to the measured white as-is.
		double tmWhite = TmDiffuseWhiteNits( GetGrayScaleWhite(), GetGrayScaleBlack() );
		if ( tmWhite > 0.0 )
		{
			// 10000/tmWhite IS GetHDRRefScale() here (mode-5 getL_EOTF ignores
			// White/Black), and the guard above already covers its <= 0 case -
			// calling it would re-run the PQ + BT.2390 chain on every patch, and
			// this is per-patch code (a 21-cube is 9261 of them).
			double s = 10000. / tmWhite;
			refC.SetX( refC.GetX() * s );
			refC.SetY( refC.GetY() * s );
			refC.SetZ( refC.GetZ() * s );
			RefWhite = YWhite / tmWhite;
			itpRefScale = s;
		}
	}
	// dE ITP in PQ HDR10: no measured white enters (DEItpSpendWhites).
	DEItpSpendWhites ( bItpWhiteFree, itpRefScale, YWhite, RefWhite );

	double dE = c.GetDeltaE( YWhite, refC, RefWhite, bRef, GetConfig()->m_dE_form, false, gw );
	if ( !( dE == dE ) || dE < 0.0 || dE > 1.0e6 )	// NaN / negative / absurd
		return -1.0;

	// Component split on request. GetDeltaLCH redoes the Lab/Luv conversion, so
	// this is gated: the per-patch hot paths (3D viewer rebuild, Export) pass NULL
	// and pay nothing. The costly part -- GetRefProfileSat above -- is shared.
	//
	// Caveat for callers, NOT correctable here: dChrom/dHue are only genuinely
	// chroma and hue for dE_form 2..5. Form 0 (CIE76uv) fills them with |du|/|dv|
	// and form 1 (CIE76ab) with |da|/|db|, so a UI labelling them "chroma"/"hue"
	// under those forms would be lying; combine them into a single colour term
	// instead. Form 6 (ICtCp) carries its own 240x scaling.
	if ( pParts )
	{
		double dC = 0.0, dH = 0.0;
		double dL = c.GetDeltaLCH( YWhite, refC, RefWhite, bRef, GetConfig()->m_dE_form, false, gw, dC, dH );
		// same shape of guard as the total: a non-finite component fed into a
		// running sum-of-squares would poison every later statistic
		if ( !( dL == dL ) || dL < 0.0 || dL > 1.0e6 ) dL = 0.0;
		if ( !( dC == dC ) || dC < 0.0 || dC > 1.0e6 ) dC = 0.0;
		if ( !( dH == dH ) || dH < 0.0 || dH > 1.0e6 ) dH = 0.0;
		pParts->dL = dL; pParts->dC = dC; pParts->dH = dH;
	}
	return dE;
}

void CMeasure::SetGrayScaleSize(int steps)
{
	int OldSize = m_grayMeasureArray.GetSize ();

	m_grayMeasureArray.SetSize(steps);

	if ( steps != OldSize )
	{
		// Purge all actual results
		for(int i=0;i<m_grayMeasureArray.GetSize();i++)	// Init default values: by default m_grayMeasureArray init to D65, Y=1
		{
			m_grayMeasureArray[i]=noDataColor;
		}

		// A genuine resize drops any explicit (preset) level set; fall back to the
		// legacy even distribution computed live by ArrayIndexToGrayLevel().
		// A same-size call (e.g. from the background measure validators) leaves an
		// explicit, possibly non-uniform, level set intact.
		m_grayIRELevelArray.RemoveAll();
	}
}

// Whether a level set moves the effective gray measurement points: the count changes, or any
// level differs from the current effective level. SetGrayScaleLevels purges the gray readings
// exactly when this is true, so a caller can ask before it applies (the Scale Sizes dialog).
bool CMeasure::GrayScaleLevelsDiffer(const double * pLevels, int count) const
{
	int OldSize = m_grayMeasureArray.GetSize ();

	if ( count != OldSize )
		return true;

	for (int i = 0; i < count; i++)
	{
		double cur = ( m_grayIRELevelArray.GetSize() == count )
					 ? m_grayIRELevelArray[i]
					 : ( ( count > 1 ) ? ( i * 100.0 / (count - 1) ) : 0.0 );	// implied uniform ramp
		if ( fabs(cur - pLevels[i]) > 1e-9 )
			return true;
	}
	return false;
}

void CMeasure::SetGrayScaleLevels(const double * pLevels, int count)
{
	// Purge measured results only when the effective measurement points move
	// (count changed, or any level differs from the current effective level).
	bool bChanged = GrayScaleLevelsDiffer ( pLevels, count );

	m_grayMeasureArray.SetSize(count);
	m_grayIRELevelArray.SetSize(count);
	for (int i = 0; i < count; i++)
		m_grayIRELevelArray[i] = pLevels[i];

	if ( bChanged )
	{
		for (int i = 0; i < count; i++)
			m_grayMeasureArray[i] = noDataColor;
	}
}

double CMeasure::GetGrayPercent(int index, bool bUseRoundDown, bool b10bit, bool is16_235) const
{
	// Snap the stored nominal IRE % to the active output grid. The stored
	// levels are nominal percentages, never codes, so this is the one place
	// the grid is applied to them - GrayLevelToGrayProp is the same snap
	// expressed as a 0..1 proportion, so route through it and there is a
	// single definition of the grid rounding. Without one nominal level per
	// slot, the even ramp (ArrayIndexToGrayLevel); for a uniform level set the
	// two agree exactly. The arithmetic is libHCFR's GrayScaleSlotLevel, which
	// the series accessors below also use, so slot i has one definition.
	//
	// THE RULE: this is the level the NEXT measurement of gray slot i is
	// driven at, on the CURRENT grid (range and bit depth); the sweeps, the
	// background measure and the test-pattern window use it for exactly that.
	// A reading that already exists is described by its wire stamp when the
	// stamp says realDrive (GetGrayReadingLevel / Prop below, and THE RULE in
	// libHCFR/Color.cpp), and by this value only otherwise - a file saved
	// before the stamp, a placeholder, a manual or external generator. So a
	// .chc measured on a full-range wire keeps its 10.196% (code 26 of 255)
	// when opened on a limited-range setup, where the next sweep will drive
	// 10.046% (code 22 of 219 above 16). m_grayIRELevelArray serializes the
	// NOMINAL levels, so nothing on disk depends on the grid either way.
	return GrayScaleSlotLevel ( index, m_grayMeasureArray.GetSize(), m_grayIRELevelArray.GetData(), m_grayIRELevelArray.GetSize(), bUseRoundDown, b10bit, is16_235 );
}

GraySeriesView CMeasure::GetGraySeriesView(GraySeries series) const
{
	GraySeriesView v;
	v.series = series;
	v.nominalLevels = NULL;
	v.nominalCount = 0;
	v.nearWhiteClipCol = (int) m_NearWhiteClipCol;
	v.pqNearBlack = ( GetConfig()->m_GammaOffsetType == 5 );
	v.bUseRoundDown = ( GetConfig()->m_bUseRoundDown != FALSE );
	v.b10bit = ( GetConfig()->GetUse10bitLevels() != FALSE );
	v.is16_235 = ( GetConfig()->GetRGB16_235() != FALSE );
	switch ( series )
	{
		case GRAY_SERIES_NEAR_BLACK:
			v.readings = m_nearBlackMeasureArray.GetData();
			v.size = m_nearBlackMeasureArray.GetSize();
			break;
		case GRAY_SERIES_NEAR_WHITE:
			v.readings = m_nearWhiteMeasureArray.GetData();
			v.size = m_nearWhiteMeasureArray.GetSize();
			break;
		default:
			v.series = GRAY_SERIES_GRAYSCALE;
			v.readings = m_grayMeasureArray.GetData();
			v.size = m_grayMeasureArray.GetSize();
			v.nominalLevels = m_grayIRELevelArray.GetData();
			v.nominalCount = m_grayIRELevelArray.GetSize();
			break;
	}
	return v;
}

bool CMeasure::GetGrayReadingDrive(GraySeries series, int index, double * pProp) const
{
	return GraySeriesDriveProp ( GetGraySeriesView ( series ), index, pProp );
}

double CMeasure::GetGrayReadingLevel(GraySeries series, int index) const
{
	return GraySeriesLevel ( GetGraySeriesView ( series ), index );
}

double CMeasure::GetGrayReadingProp(GraySeries series, int index) const
{
	return GraySeriesProp ( GetGraySeriesView ( series ), index );
}

// The live "Use Black Level" preference's black, as MainView builds it, when
// the preference is on: it writes this into the first gray and near black slot
// whatever the document's flag says. NULL when the preference is off.
static const CColor * LivePreferenceBlack ( CColor & storage )
{
	if ( GetConfig () -> GetProfileDouble ( "References", "Use Black Level", 0 ) == 0 )
		return NULL;
	double Yblack = GetConfig () -> GetProfileDouble ( "References", "Manual Black Level", 0 );
	storage = CColor ( ColorXYZ ( Yblack * .95047, Yblack, Yblack * 1.0883 ) );	// as MainView builds it
	return & storage;
}

bool CMeasure::GraySweepHoldsReading() const
{
	CColor prefBlack;
	SweepConfirmRule::SeriesSlots gray = { SweepConfirmRule::S_GRAY, m_grayMeasureArray.GetData (), (int) m_grayMeasureArray.GetSize (),
	                                       IsConstructorPlaceholder, &m_userBlack, LivePreferenceBlack ( prefBlack ) };
	return SweepConfirmRule::SlotsHoldData ( gray );
}

GrayRamp CMeasure::GetGrayGraphRamp() const
{
	GrayRamp sweep;
	BuildSweepGrayRamp ( GetGraySeriesView ( GRAY_SERIES_GRAYSCALE ), & sweep );
	const bool sweepHolds = GraySweepHoldsReading ();
	const CsvPatchRow * rows = NULL;
	const CColor * stored = NULL;
	int nRows = 0, nStored = 0;
	ListReadings shown;
	const bool haveBand = ! sweepHolds && GetShownUserBand ( & rows, & nRows, & shown, & stored, & nStored );
	// The choice is libHCFR's (BuildGrayGraphRamp / ChooseShownGrayRampSource):
	// during a run of the list a ramp with no gray read yet but the previous
	// run's white carried stays the list's.
	GrayRamp ramp;
	BuildGrayGraphRamp ( sweep, sweepHolds, haveBand, rows, nRows, shown, stored, nStored, & ramp );
	return ramp;
}

bool CMeasure::GetActiveUserBand(const CsvPatchRow ** pRows, int * pRowCount, const CColor ** pReadings, int * pReadingCount) const
{
	if ( m_bpreV10 > 0 || m_activeUserSet < 0 || m_activeUserSet >= (int) m_userPatchSets.size () )
		return false;

	// The active set's readings are the USER band of the master array (the
	// band-as-window, see the user patch set collection below), slot i paired
	// with row i of the set's own definition.
	const CUserPatchSet & set = m_userPatchSets[m_activeUserSet];
	int nBand = (int) m_cc24SatMeasureArray_master.GetSize () - USER_BAND_BASE;
	if ( nBand > MAX_USER_CC_PATCH_SIZE )
		nBand = MAX_USER_CC_PATCH_SIZE;
	if ( nBand <= 0 || set.rows.empty () )
		return false;
	*pRows = & set.rows[0];
	*pRowCount = (int) set.rows.size ();
	*pReadings = m_cc24SatMeasureArray_master.GetData () + USER_BAND_BASE;
	*pReadingCount = nBand;
	return true;
}

bool CMeasure::UserListRunReadings(const CColor ** pReadings, int * pReadingCount) const
{
	if ( ! m_binMeasure || ! m_bCCSweepLive || GetConfig()->m_CCMode != USER )
		return false;
	const CsvPatchRow * rows = NULL;
	const CColor * stored = NULL;
	int nRows = 0, nStored = 0;
	if ( ! GetActiveUserBand ( & rows, & nRows, & stored, & nStored ) )
		return false;
	int n = (int) m_cc24SatMeasureArray.GetSize ();
	if ( n > MAX_USER_CC_PATCH_SIZE )
		n = MAX_USER_CC_PATCH_SIZE;
	if ( n <= 0 )
		return false;
	*pReadings = m_cc24SatMeasureArray.GetData ();
	*pReadingCount = n;
	return true;
}

bool CMeasure::GetShownUserBand(const CsvPatchRow ** pRows, int * pRowCount, ListReadings * pShown, const CColor ** pStored, int * pStoredCount) const
{
	if ( ! GetActiveUserBand ( pRows, pRowCount, pStored, pStoredCount ) )
		return false;
	const CColor * live = NULL;
	int nLive = 0;
	const bool run = UserListRunReadings ( & live, & nLive );
	*pShown = ChooseListReadings ( run, live, nLive, *pStored, *pStoredCount );
	return true;
}

bool CMeasure::UserListRunInProgress() const
{
	const CColor * live = NULL;
	int nLive = 0;
	return UserListRunReadings ( & live, & nLive );
}

CColor CMeasure::GetGrayGraphWhite(const GrayRamp & ramp) const
{
	if ( ramp.source == GRAY_RAMP_SWEEP )
		return GetGrayScaleWhite ();
	CColor w = GrayRampWhite ( ramp, noDataColor );
	if ( GrayRampWhiteUsable ( w ) )
		return w;
	if ( m_bOnOffWhiteMeasured && HoldsReading ( m_OnOffWhite ) && GrayRampWhiteUsable ( m_OnOffWhite ) )
		return m_OnOffWhite;
	return noDataColor;
}

CColor CMeasure::GetGrayGraphBlack(const GrayRamp & ramp) const
{
	if ( ramp.source == GRAY_RAMP_SWEEP || BlackOverrideInEffect () )
		return GetGrayScaleBlack ();
	return GrayRampBlack ( ramp, GetGrayScaleBlack () );
}

bool CMeasure::HoldsGrayGraphBlack(const GrayRamp & ramp) const
{
	if ( ramp.source == GRAY_RAMP_SWEEP )
		return HoldsGrayScaleBlack ();
	return FailedReadingRule::HoldsBlackReading ( GetGrayGraphBlack ( ramp ), BlackOverrideInEffect (), IsConstructorPlaceholder );
}

CColor CMeasure::GetGrayGraphTop(const GrayRamp & ramp) const
{
	if ( ramp.source == GRAY_RAMP_SWEEP )
	{
		const int n = (int) m_grayMeasureArray.GetSize ();
		return ( n > 0 && ! IsRawlessPlaceholder ( m_grayMeasureArray[n-1], false ) ) ? m_grayMeasureArray[n-1] : noDataColor;
	}
	return GrayRampWhite ( ramp, noDataColor );
}

bool CMeasure::PrimariesHoldReading() const
{
	SweepConfirmRule::SeriesSlots s = { SweepConfirmRule::S_PRIMARIES, m_primariesArray.GetData (), (int) m_primariesArray.GetSize (), NULL };
	return SweepConfirmRule::SlotsHoldData ( s );
}

bool CMeasure::SecondariesHoldReading() const
{
	SweepConfirmRule::SeriesSlots s = { SweepConfirmRule::S_SECONDARIES, m_secondariesArray.GetData (), (int) m_secondariesArray.GetSize (), NULL };
	return SweepConfirmRule::SlotsHoldData ( s );
}

ListPrimarySet CMeasure::GetListPrimarySet() const
{
	ListPrimarySet s;
	const CsvPatchRow * rows = NULL;
	const CColor * stored = NULL;
	int nRows = 0, nStored = 0;
	ListReadings shown;
	if ( GetShownUserBand ( & rows, & nRows, & shown, & stored, & nStored ) )
		BuildListPrimarySet ( rows, nRows, shown.readings, shown.count, & s );
	return s;
}

ListPrimarySet CMeasure::GetListPrimarySetAtLevel(double level) const
{
	ListPrimarySet s;
	const CsvPatchRow * rows = NULL;
	const CColor * stored = NULL;
	int nRows = 0, nStored = 0;
	ListReadings shown;
	if ( GetShownUserBand ( & rows, & nRows, & shown, & stored, & nStored ) )
		BuildListPrimarySetAtLevel ( rows, nRows, shown.readings, shown.count, level, & s );
	return s;
}

// The signal HCFR's own primaries run drives (BuildPrimarySecondaryColors):
// PrimaryPatchIRELevel, 100 except under HDR10, on single and paired
// channels, which the 75% gamuts (HDTVa, HDTVb: wire tables) and P3 / Rec.709
// inside BT.2020 (UHDTV3, UHDTV4: the inner primary encoded in the container)
// do not drive.
static void OwnPrimariesRunSignal(double * pLevel, bool * pPure)
{
	const ColorStandard s = GetColorReference().m_standard;
	*pPure = ! ( s == HDTVa || s == HDTVb || s == UHDTV3 || s == UHDTV4 );
	*pLevel = PrimaryPatchIRELevel ( NULL );
}

PrimarySetChoice CMeasure::GetShownPrimaryChoice(bool bSecondaries, ListPrimarySet * pSet) const
{
	double runLevel = 100.0;
	bool pure = true;
	OwnPrimariesRunSignal ( & runLevel, & pure );
	const bool dedicated = bSecondaries ? SecondariesHoldReading () : PrimariesHoldReading ();
	ListPrimarySet full, atRun;
	if ( ! dedicated )
	{
		full = GetListPrimarySet ();
		atRun = GetListPrimarySetAtLevel ( runLevel );
	}
	const PrimarySetChoice c = ChoosePrimarySetShown ( dedicated,
		bSecondaries ? atRun.HasSecondary () : atRun.HasPrimary (),
		bSecondaries ? full.HasSecondary () : full.HasPrimary (), runLevel, pure );
	if ( pSet != NULL )
		*pSet = c.runLevelRows ? atRun : full;
	return c;
}

CColor CMeasure::GetShownPrimary(int i) const
{
	if ( PrimariesHoldReading () )
		return GetPrimary ( i );
	ListPrimarySet s;
	if ( GetShownPrimaryChoice ( false, & s ).source == PRIMARY_SET_LIST )
		return s.entries[i].reading;
	return GetPrimary ( i );
}

CColor CMeasure::GetShownSecondary(int i) const
{
	if ( SecondariesHoldReading () )
		return GetSecondary ( i );
	ListPrimarySet s;
	if ( GetShownPrimaryChoice ( true, & s ).source == PRIMARY_SET_LIST )
		return s.entries[3 + i].reading;
	return GetSecondary ( i );
}

ShownPrimaryState CMeasure::GetShownPrimaryState() const
{
	ShownPrimaryState s;
	s.primKey = PrimarySetShownKey ( GetShownPrimaryChoice ( false, NULL ) );
	s.secKey = PrimarySetShownKey ( GetShownPrimaryChoice ( true, NULL ) );
	for ( int i = 0; i < 3; i++ )
	{
		s.primaries[i] = GetShownPrimary ( i );
		s.secondaries[i] = GetShownSecondary ( i );
	}
	s.whiteSource = GetShownPrimaryWhiteSource ( & s.white );
	return s;
}

bool CMeasure::GetShownPrimaryChosenWhite(CColor * pWhite) const
{
	return ShownWhiteIsChosen ( GetShownPrimaryWhiteSource ( pWhite ) );
}

ShownWhiteSource CMeasure::GetShownPrimaryWhiteSource(CColor * pWhite) const
{
	// A measured prime white is the dedicated run's: every caller keeps it.
	if ( m_bPrimeWhiteMeasured )
		return SHOWN_WHITE_CALLER;
	const bool anyList = GetShownPrimaryChoice ( false, NULL ).source == PRIMARY_SET_LIST
					  || GetShownPrimaryChoice ( true, NULL ).source == PRIMARY_SET_LIST;
	return ResolveShownWhite ( false, anyList, pWhite );
}

ShownWhiteSource CMeasure::GetListPointWhiteSource(CColor * pWhite) const
{
	// A measured prime white is the dedicated run's: every view keeps it -
	// except under HDTVa / HDTVb, whose list points are judged against a 100%
	// white, which their 75% prime white is not (ChooseListPointWhite).
	const ColorStandard standard = GetColorReference().m_standard;
	if ( m_bPrimeWhiteMeasured && standard != HDTVa && standard != HDTVb )
		return SHOWN_WHITE_CALLER;
	return ResolveShownWhite ( true, false, pWhite );
}

bool CMeasure::GetListPointDENorm(ColorDENorm * pNorm) const
{
	CColor w = noDataColor;
	const ShownWhiteSource ws = GetListPointWhiteSource ( & w );
	double y = 0.0;	// 0: GetColorDENorm's own white (SHOWN_WHITE_CALLER)
	if ( ! ListPointDEWhiteY ( ws, w, 0.0, & y ) )
		return false;
	*pNorm = GetColorDENorm ( 11, y );
	return true;
}

ShownWhiteSource CMeasure::ResolveShownWhite(bool bListPoints, bool anyGroupFromList, CColor * pWhite) const
{
	const bool anyList = anyGroupFromList;
	CColor w = noDataColor;
	bool listHasWhite = false;
	const CsvPatchRow * rows = NULL;
	const CColor * readings = NULL;
	int nRows = 0, nReadings = 0;
	// The list's points: the user set shown (the color checker page and
	// markers read the USER band) with an active band behind it. The shown
	// primaries: a group shown from the list.
	bool haveBand = false;
	if ( bListPoints ? ( GetConfig()->m_CCMode == USER ) : anyList )
		haveBand = GetActiveUserBand ( & rows, & nRows, & readings, & nReadings );
	const bool userList = bListPoints && haveBand;
	if ( haveBand )
	{
		// The list's white while a run of the list is in progress: the white of
		// the live readings - the ones the page, the gray graphs and the shown
		// groups read (GetShownUserBand) - once they hold one, else the stored
		// (previous run's) white; outside a run the stored one only. The same
		// for the list's points and the shown groups, so a reading judged as a
		// list point and as a primary marker gets the same white.
		const CColor * live = NULL;
		int nLive = 0;
		const bool runLive = UserListRunReadings ( & live, & nLive );
		// The white level: the prime white's - except for the list's own points
		// under HDTVa / HDTVb, judged against a 100% white (ChooseListPointWhite).
		const ColorStandard whiteStandard = GetColorReference().m_standard;
		const double whiteLevel = ( bListPoints && ( whiteStandard == HDTVa || whiteStandard == HDTVb ) ) ? 100.0 : PrimeWhiteIRELevel ( NULL );
		listHasWhite = BuildListPointWhite ( rows, nRows, live, nLive, readings, nReadings, runLive, whiteLevel, & w ) != LIST_WHITE_BAND_NONE;
	}
	// A white the document measured, for a run whose white is its 100% white:
	// the gray scale's top slot unless it is the constructor's placeholder, and
	// the on/off white only when flagged measured and holding a reading.
	const bool whiteLevelIsFull = PrimarySetLevelCode ( PrimeWhiteIRELevel ( NULL ) ) == PrimarySetLevelCode ( 100.0 );
	const CColor grayWhite = GrayScaleWhite ( m_grayMeasureArray.GetData (), (int) m_grayMeasureArray.GetSize (), noDataColor, IsConstructorPlaceholder );
	const bool grayMeasured = grayWhite.isValid () && GrayRampWhiteUsable ( grayWhite );
	const bool onOffMeasured = m_bOnOffWhiteMeasured && HoldsReading ( m_OnOffWhite ) && GrayRampWhiteUsable ( m_OnOffWhite );
	const ColorStandard standard = GetColorReference().m_standard;
	const ShownWhiteSource r = bListPoints
		? ChooseListPointWhite ( userList, standard == HDTVa || standard == HDTVb, m_bPrimeWhiteMeasured != FALSE, listHasWhite, whiteLevelIsFull, grayMeasured, onOffMeasured )
		: ChooseShownPrimaryWhite ( m_bPrimeWhiteMeasured != FALSE, anyList, listHasWhite, whiteLevelIsFull, grayMeasured, onOffMeasured );
	if ( r == SHOWN_WHITE_LIST )
		*pWhite = w;
	else if ( r == SHOWN_WHITE_GRAY_SCALE )
		*pWhite = grayWhite;
	else if ( r == SHOWN_WHITE_ON_OFF )
		*pWhite = m_OnOffWhite;
	return r;
}

CColor CMeasure::GetShownPrimaryWhite(const CColor & callerWhite) const
{
	CColor w;
	return GetShownPrimaryChosenWhite ( & w ) ? w : callerWhite;
}

CString CMeasure::GetInfoString() const
{
	return m_infoStr + GetGeneratedInfoString ();
}

CString CMeasure::GetGeneratedInfoString() const
{
	if ( m_bCCStrStale )
	{
		// cleared before the rebuild, so a write landing during it raises it again
		m_bCCStrStale = FALSE;
		m_CCStr = GetCCStr ();
	}
	return m_CCStr + GetGrayGraphAnchorStr ();
}

// "<Y> cd/m2" at the precision SummaryLuminanceDecimals gives.
static CString SummaryLuminanceText ( double y )
{
	CString s;
	s.Format ( "%.*f cd/m\xB2", SummaryLuminanceDecimals ( y ), y );
	return s;
}

CString CMeasure::GetGrayGraphAnchorStr() const
{
	// The facts, each by the same test the code that takes the white and the
	// black applies (GetGrayGraphWhite / GetGrayGraphBlack, GetGrayScaleWhite /
	// GetGrayScaleBlack); the decision is SummarySources.h's, the value the
	// one those functions return.
	const GrayRamp ramp = GetGrayGraphRamp ();
	const bool listRamp = ( ramp.source == GRAY_RAMP_LIST );
	const CColor * gray = m_grayMeasureArray.GetData ();
	const int nGray = (int) m_grayMeasureArray.GetSize ();

	GrayGraphWhiteFacts wf;
	wf.listRamp = listRamp;
	wf.sweepTopUsable = GrayScaleWhite ( gray, nGray, noDataColor, IsConstructorPlaceholder ).isValid ();
	wf.listWhiteUsable = GrayRampWhiteUsable ( GrayRampWhite ( ramp, noDataColor ) );
	wf.contrastValid = m_OnOffWhite.isValid ();
	wf.contrastMeasured = m_bOnOffWhiteMeasured && HoldsReading ( m_OnOffWhite );
	wf.contrastUsable = GrayRampWhiteUsable ( m_OnOffWhite );
	wf.listWhiteCarried = listRamp && GrayRampWhiteIsCarried ( ramp );
	const GrayGraphWhiteSource ws = ChooseGrayGraphWhiteSource ( wf );

	// The override's synthetic black: the document's m_userBlack, or the live
	// "Use Black Level" preference's black MainView writes (the two
	// SweepConfirmRule recognizes in the first gray slot).
	CColor prefStorage;
	const CColor * pPref = LivePreferenceBlack ( prefStorage );
	auto synthetic = [&] ( const CColor & c ) {
		return SweepConfirmRule::IsSyntheticBlack ( c, m_userBlack ) || ( pPref && SweepConfirmRule::IsSyntheticBlack ( c, *pPref ) );
	};
	GrayGraphBlackFacts bf;
	bf.listRamp = listRamp;
	bf.overrideInEffect = BlackOverrideInEffect ();
	bf.docOverride = GrayScaleBlackIsOverride ();
	bf.listBlackUsable = GrayRampBlack ( ramp, noDataColor ).isValid ();
	bf.sweepBlackUsable = GrayScaleBlack ( gray, nGray, noDataColor ).isValid ();
	bf.sweepBlackSynthetic = nGray > 0 && synthetic ( m_grayMeasureArray[0] );
	bf.contrastValid = m_OnOffBlack.isValid ();
	bf.contrastSynthetic = synthetic ( m_OnOffBlack );
	bf.contrastNominal = IsRawlessPlaceholder ( m_OnOffBlack, true );
	const GrayGraphBlackSource bs = ChooseGrayGraphBlackSource ( bf );

	CString str, line, fmt, src;
	if ( ws == GRAY_WHITE_NONE )
		line.LoadString ( listRamp ? IDS_GRAYGRAPH_WHITE_NONE_LIST : IDS_GRAYGRAPH_WHITE_NONE );
	else
	{
		src.LoadString ( ws == GRAY_WHITE_SWEEP_TOP ? IDS_GRAYGRAPH_SRC_SWEEP_WHITE
		               : ws == GRAY_WHITE_LIST ? IDS_GRAYGRAPH_SRC_LIST_WHITE
		               : ws == GRAY_WHITE_LIST_PREVIOUS ? IDS_GRAYGRAPH_SRC_LIST_WHITE_PREV
		               : ws == GRAY_WHITE_CONTRAST ? IDS_GRAYGRAPH_SRC_CONTRAST
		               : IDS_GRAYGRAPH_SRC_NOMINAL );
		fmt.LoadString ( IDS_GRAYGRAPH_WHITE_LINE );
		line.Format ( fmt, (LPCTSTR) SummaryLuminanceText ( GetGrayGraphWhite ( ramp ).GetY () ), (LPCTSTR) src );
	}
	str = line + "\r\n";

	if ( bs == GRAY_BLACK_NONE )
		line.LoadString ( IDS_GRAYGRAPH_BLACK_NONE );
	else
	{
		src.LoadString ( bs == GRAY_BLACK_OVERRIDE ? IDS_GRAYGRAPH_SRC_OVERRIDE
		               : bs == GRAY_BLACK_SWEEP_ZERO ? IDS_GRAYGRAPH_SRC_SWEEP_BLACK
		               : bs == GRAY_BLACK_LIST ? IDS_GRAYGRAPH_SRC_LIST_BLACK
		               : bs == GRAY_BLACK_CONTRAST ? IDS_GRAYGRAPH_SRC_CONTRAST
		               : IDS_GRAYGRAPH_SRC_NOMINAL );
		fmt.LoadString ( IDS_GRAYGRAPH_BLACK_LINE );
		line.Format ( fmt, (LPCTSTR) SummaryLuminanceText ( GetGrayGraphBlack ( ramp ).GetY () ), (LPCTSTR) src );
	}
	str += line + "\r\n";
	return str;
}

int CMeasure::GetGrayScalePreset() const
{
	const GrayScalePreset *	pPresets = GetGrayScalePresets();
	int						nPresetCount = GetGrayScalePresetCount();
	int						size = m_grayMeasureArray.GetSize ();
	bool					bHasExplicit = ( m_grayIRELevelArray.GetSize() == size );

	for (int k = 0; k < nPresetCount; k++)
	{
		if ( pPresets[k].count != size )
			continue;

		bool match = true;
		for (int i = 0; i < size && match; i++)
		{
			// Compare against stored nominal levels, or the implied uniform ramp.
			double level = bHasExplicit ? m_grayIRELevelArray[i]
										: ( ( size > 1 ) ? ( i * 100.0 / (size - 1) ) : 0.0 );
			if ( fabs(level - pPresets[k].levels[i]) > 1e-9 )
				match = false;
		}
		if ( match )
			return k;
	}
	return -1;	// custom
}

void CMeasure::SetIREScaleMode(BOOL bIRE)
{
	if ( bIRE != m_bIREScaleMode )
	{
		m_bIREScaleMode = bIRE;

		// Purge all actual results
		for(int i=0;i<m_grayMeasureArray.GetSize();i++)	// Init default values: by default m_grayMeasureArray init to D65, Y=1
		{
			m_grayMeasureArray[i]=noDataColor;	
		}
	}
}

void CMeasure::SetNearBlackScaleSize(int steps)
{
	int OldSize = m_nearBlackMeasureArray.GetSize ();

	m_nearBlackMeasureArray.SetSize(steps);

	if ( steps != OldSize )
	{
		// Purge all actual results
		for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
		{
			m_nearBlackMeasureArray[i]=noDataColor;	
		}
	}
}

void CMeasure::SetNearWhiteScaleSize(int steps)
{
	int OldSize = m_nearWhiteMeasureArray.GetSize ();

	m_nearWhiteMeasureArray.SetSize(steps);

	if ( steps != OldSize )
	{
		// Purge all actual results
		for(int i=0;i<m_nearWhiteMeasureArray.GetSize();i++)
		{
			m_nearWhiteMeasureArray[i]=noDataColor;	
		}
	}
}

void CMeasure::SetSaturationSize(int steps)
{
	int OldSize = m_redSatMeasureArray.GetSize ();

	m_redSatMeasureArray.SetSize(steps);
	m_greenSatMeasureArray.SetSize(steps);
	m_blueSatMeasureArray.SetSize(steps);
	m_yellowSatMeasureArray.SetSize(steps);
	m_cyanSatMeasureArray.SetSize(steps);
	m_magentaSatMeasureArray.SetSize(steps);

	if ( steps != OldSize )
	{
		// Purge all actual results
		for(int i=0;i<m_redSatMeasureArray.GetSize();i++)	// Init default values
		{
			m_redSatMeasureArray[i]=noDataColor;
			m_greenSatMeasureArray[i]=noDataColor;
			m_blueSatMeasureArray[i]=noDataColor;
			m_yellowSatMeasureArray[i]=noDataColor;
			m_cyanSatMeasureArray[i]=noDataColor;
			m_magentaSatMeasureArray[i]=noDataColor;
		}

		// The step count changed, so every stored level's sweeps are stale too
		for ( size_t s = 0; s < m_satLevelStore.size(); s++ )
			for ( int c = 0; c < 6; c++ )
				m_satLevelStore[s].sat[c].assign ( steps, noDataColor );
	}
}

// ---- Multi-level saturation store --------------------------------------

static int FindSatLevelIndex ( const std::vector<CSatLevelSet> & store, double level )
{
	for ( size_t s = 0; s < store.size(); s++ )
		if ( fabs ( store[s].stimLevel - level ) < 1e-4 )
			return (int) s;
	return -1;
}

void CMeasure::StoreActiveSatLevel()
{
	int idx = FindSatLevelIndex ( m_satLevelStore, m_activeSatLevel );
	if ( idx < 0 )
	{
		CSatLevelSet emptySet;
		emptySet.stimLevel = m_activeSatLevel;

		// keep the store sorted by level so dropdowns list naturally
		idx = 0;
		while ( idx < (int) m_satLevelStore.size () && m_satLevelStore[idx].stimLevel < m_activeSatLevel )
			idx ++;
		m_satLevelStore.insert ( m_satLevelStore.begin () + idx, emptySet );
	}

	CSatLevelSet & set = m_satLevelStore[idx];
	const CArray<CColor,CColor> * pArrays[6] =
		{ &m_redSatMeasureArray, &m_greenSatMeasureArray, &m_blueSatMeasureArray,
		  &m_yellowSatMeasureArray, &m_cyanSatMeasureArray, &m_magentaSatMeasureArray };
	for ( int c = 0; c < 6; c++ )
	{
		set.sat[c].resize ( pArrays[c]->GetSize () );
		for ( int i = 0; i < pArrays[c]->GetSize (); i++ )
			set.sat[c][i] = pArrays[c]->GetAt ( i );
	}
}

BOOL CMeasure::BindSatLevel(double level)
{
	if ( fabs ( level - m_activeSatLevel ) < 1e-4 )
		return FALSE;

	StoreActiveSatLevel ();

	int nSize = m_redSatMeasureArray.GetSize ();
	CArray<CColor,CColor> * pArrays[6] =
		{ &m_redSatMeasureArray, &m_greenSatMeasureArray, &m_blueSatMeasureArray,
		  &m_yellowSatMeasureArray, &m_cyanSatMeasureArray, &m_magentaSatMeasureArray };

	int idx = FindSatLevelIndex ( m_satLevelStore, level );
	for ( int c = 0; c < 6; c++ )
	{
		for ( int i = 0; i < nSize; i++ )
		{
			if ( idx >= 0 && i < (int) m_satLevelStore[idx].sat[c].size () )
				pArrays[c]->SetAt ( i, m_satLevelStore[idx].sat[c][i] );
			else
				pArrays[c]->SetAt ( i, noDataColor );
		}
	}

	m_activeSatLevel = level;
	StoreActiveSatLevel ();	// materialize the entry (and heal a size mismatch)
	m_isModified = TRUE;
	return TRUE;
}

int CMeasure::GetSatLevelCount()
{
	StoreActiveSatLevel ();
	return (int) m_satLevelStore.size ();
}

double CMeasure::GetSatLevelAt(int idx)
{
	return m_satLevelStore[idx].stimLevel;
}

const CSatLevelSet & CMeasure::GetSatLevelSet(int idx)
{
	// Callers iterate by index after GetSatLevelCount() (which syncs the active
	// entry), so no per-call StoreActiveSatLevel is needed here -- and re-storing
	// mid-iteration could reallocate the vector and invalidate a returned reference.
	return m_satLevelStore[idx];
}

void GetSatStimLevelPercents ( std::vector<int> & pcts )
{
	pcts.clear ();
	CString strLevels = GetConfig () -> GetProfileString ( "Scale Sizes", "SatStimLevels", "25 50 75 100" );
	LPCSTR p = (LPCSTR) strLevels;
	while ( *p )
	{
		char * pEnd;
		long v = strtol ( p, &pEnd, 10 );
		if ( pEnd == p ) { p ++; continue; }
		if ( v >= 1 && v <= 100 )
			pcts.push_back ( (int) v );
		p = pEnd;
	}
}


void CMeasure::StartLuxMeasure ()
{
	GetColorApp () -> BeginLuxMeasure ();
}

UINT CMeasure::GetLuxMeasure ( double * pValue )
{
	UINT	nRet = LUX_NOMEASURE;
	UINT	nLuxRetCode;
	BOOL	bContinue;
	double	dLuxValue;
	CString	Msg, Title;
	CLuxScaleAdvisor *	pDlg = NULL;

	do
	{
		bContinue = FALSE;
		nLuxRetCode = GetColorApp () -> GetLuxMeasure ( & dLuxValue );
		switch ( nLuxRetCode )
		{
			case LUXMETER_OK:
				 * pValue = dLuxValue;
				 nRet = LUX_OK;
				 break;
			
			case LUXMETER_NOT_RUNNING:
				 * pValue = 0.0;
				 nRet = LUX_NOMEASURE;
				 break;

			case LUXMETER_SCALE_TOO_HIGH:
			case LUXMETER_SCALE_TOO_LOW:
				 // Request scale adjustment
				 bContinue = TRUE;
				 if ( pDlg == NULL )
				 {
					// Create advisor dialog
					pDlg = new CLuxScaleAdvisor;
					pDlg -> Create ( pDlg -> IDD, NULL );
					pDlg -> UpdateWindow ();
				 }
				 else
				 {
					// Test if advisor button has been clicked
					if ( pDlg -> m_bCancel )
					{
						 * pValue = 0.0;
						 nRet = LUX_CANCELED;
						 bContinue = FALSE;
					}
					else if ( pDlg -> m_bContinue )
					{
						 * pValue = 0.0;
						 nRet = LUX_NOMEASURE;
						 bContinue = FALSE;
					}
				 }
				 break;

			case LUXMETER_SCALE_TOO_HIGH_MIN:
			case LUXMETER_SCALE_TOO_LOW_MAX:
				 Title.LoadString ( IDS_ERROR );
				 Msg.LoadString ( IDS_LUXMETER_OUTOFRANGE );
				 GetColorApp()->InMeasureMessageBox(Msg,Title,MB_OK | MB_ICONINFORMATION);
				 * pValue = 0.0;
				 nRet = LUX_NOMEASURE;
				 break;

			case LUXMETER_NEW_SCALE_OK:
				 bContinue = TRUE;
				 if ( pDlg )
				 {
					// Advisor dialog has been opened: close it
					pDlg -> DestroyWindow ();
					delete pDlg;
					pDlg = NULL;
					GetColorApp()->BringPatternWindowToTop ();
				 }
				 
				 // Reset measures
				 * pValue = 0.0;
				 WaitForDynamicIris ( TRUE );
				 GetColorApp () -> BeginLuxMeasure ();
				 break;
		}

		if ( bContinue )
		{
			// Sleep 50 ms while dispatching messages to the advisor dialog
			Sleep(50);
			
			MSG	Msg;
			while(PeekMessage(&Msg, NULL, NULL, NULL, PM_REMOVE))
			{
				TranslateMessage( &Msg );
				DispatchMessage( &Msg );
			}
		}
	} while ( bContinue );

	if ( pDlg )
	{
		// This case should not occur
		ASSERT ( 0 );

		// Advisor dialog has been opened: close it
		pDlg -> DestroyWindow ();
		delete pDlg;
		pDlg = NULL;
		GetColorApp()->BringPatternWindowToTop ();
		GetColorApp () -> BeginLuxMeasure ();
	}

	return nRet;
}
bool doSettling = FALSE;

BOOL CMeasure::MeasureGrayScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "GrayScale");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	int		size=m_grayMeasureArray.GetSize();
	CString	strMsg, Title;
	double	dLuxValue;

	CArray<CColor,int> measuredColor;
//	CColor previousColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_IRE, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);
	
	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::GRAY );	// the CIE chart: this run's readings only (SweepShownRule.h)
	for(int i=(CheckBlackOverride()?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 0);
		
		if (!i && (GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide) )
			UpdateTstWnd(pDoc, -1);
		if( pGenerator->DisplayGray(GetGrayPercent ( i, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235()),CGenerator::MT_IRE ,!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(GetGrayPercent ( i, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())));

				// A failed reading never becomes data (FailedReadingRule.h): it is replaced
				// by the slot's previous reading before the live write below and the commit
				// loop after the sweep, so Abort and Ignore leave that reading in place.
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_grayMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_grayMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::GRAY, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			if ( bUseLuxValues && ! bEscape && i == 0 && ! kept.IsKept ( i ) )	// a kept black: no lux re-measure
			{
				int		nNbLoops = 0;
				BOOL	bContinue;
				
				// Measuring black: ask and reask luxmeter value until it stabilizes
				do
				{
					bContinue = FALSE;
					nNbLoops ++;
					
					StartLuxMeasure ();
					
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 if ( dLuxValue < measuredLux[0] )
							 {
								measuredLux[0] = dLuxValue;
								bContinue = TRUE;
							 }
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				} while ( bContinue && nNbLoops < 10 );
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_IRE,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}
	GetConfig()->m_isSettling = doSettling;

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		GetColorApp()->InMeasureMessageBox(pGenerator->GetRetryMessage(), NULL, MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		if (!i && m_bOverRideBlack)
			m_grayMeasureArray[i] = m_userBlack;
		else
			m_grayMeasureArray[i] = measuredColor[i];

		if ( bUseLuxValues )
			m_grayMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_grayMeasureArray[i].ResetLuxValue ();
	}

	// The fields derived from a slot come only from a slot that passed: a kept
	// slot is skipped (FailedReadingRule.h).
	if ( ! kept.IsKept ( size-1 ) )
	{
		m_OnOffWhite = measuredColor[size-1];
		m_bOnOffWhiteMeasured = m_OnOffWhite.isValid();
		if ( bUseLuxValues )
			m_OnOffWhite.SetLuxValue ( measuredLux[size-1] );
		else
			m_OnOffWhite.ResetLuxValue ();
	}
	if ( ! kept.IsKept ( 0 ) )
	{
		if (m_bOverRideBlack)
			m_OnOffBlack = m_userBlack;
		else
			m_OnOffBlack = measuredColor[0];
		if ( bUseLuxValues )
			m_OnOffBlack.SetLuxValue ( measuredLux[0] );
		else
			m_OnOffBlack.ResetLuxValue ();
	}

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 0);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureGrayScaleAndColors(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "GrayScale+Colors");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	int		size=m_grayMeasureArray.GetSize();
	CString	strMsg, Title;
	double	dLuxValue;

	CArray<CColor,int> measuredColor;
//	CColor previousColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size+6+GetConfig()->m_BWColorsToAdd);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size+6+GetConfig()->m_BWColorsToAdd);

	if(pGenerator->Init(size+6+GetConfig()->m_BWColorsToAdd) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayGrayAndColorsSeries() != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::GRAY );	// the CIE chart: this run's readings only (SweepShownRule.h)
	for(int i=(CheckBlackOverride()?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;
		
		UpdateViews(pDoc, 0);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayGray(GetGrayPercent ( i, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235()),CGenerator::MT_IRE ,!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(GetGrayPercent ( i, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() )));
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_grayMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_grayMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::GRAY, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			if ( bUseLuxValues && ! bEscape && i == 0 && ! kept.IsKept ( i ) )	// a kept black: no lux re-measure
			{
				int		nNbLoops = 0;
				BOOL	bContinue;
				
				// Measuring black: ask and reask luxmeter value until it stabilizes
				do
				{
					bContinue = FALSE;
					nNbLoops ++;
					
					StartLuxMeasure ();
					
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 if ( dLuxValue < measuredLux[0] )
							 {
								measuredLux[0] = dLuxValue;
								bContinue = TRUE;
							 }
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				} while ( bContinue && nNbLoops < 10 );
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release(size - 1 - i);
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
		
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_IRE,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}
	
	// Generator init to change pattern series if necessary
	if ( !pGenerator->ChangePatternSeries())
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	// Measure primary and secondary colors
	ColorRGBDisplay	GenColors [ 8 ];
	BuildPrimarySecondaryColors ( pGenerator, GenColors );

	m_currentIndex = 0;
	for (int i = 0; i < 6 + GetConfig()->m_BWColorsToAdd ; i ++ )
	{
		UpdateViews(pDoc, 1);
		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SECONDARY,i,TRUE,TRUE) )
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[size+i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				kept.Note ( size+i, FailedReadingRule::KeepPassedReading ( measuredColor[size+i], PreviousReading ( i < 3 ? m_primariesArray[i] : i < 6 ? m_secondariesArray[i-3] : i == 6 ? MeasuredPrimeWhite () : noDataColor ), pSensor->IsMeasureValid() != FALSE ) );
				if (i<3 && ! kept.IsKept ( size+i ))	// the live array: a passed reading only
					m_primariesArray[i] = measuredColor[size+i];
				if (i>=3&&i<6 && ! kept.IsKept ( size+i ))
					m_secondariesArray[i-3] = measuredColor[size+i];
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[size+i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[size+i];
	
				if (!pGenerator->HasPatternChanged(CGenerator::MT_SECONDARY,previousColor,lastColor))
				{
					i--;
					bPatternRetry = TRUE;
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		if (!i && m_bOverRideBlack)
			m_grayMeasureArray[i] = m_userBlack;
		else
			m_grayMeasureArray[i] = measuredColor[i];

		if ( bUseLuxValues )
			m_grayMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_grayMeasureArray[i].ResetLuxValue ();
	}

	for(int i=0;i<3;i++)
	{
		if ( kept.IsKept ( i+size ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_primariesArray[i] = measuredColor[i+size];

		if ( bUseLuxValues )
			m_primariesArray[i].SetLuxValue ( measuredLux[i+size] );
		else
			m_primariesArray[i].ResetLuxValue ();
	}

	for(int i=0;i<3;i++)
	{
		if ( kept.IsKept ( i+size+3 ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_secondariesArray[i] = measuredColor[i+size+3];

		if ( bUseLuxValues )
			m_secondariesArray[i].SetLuxValue ( measuredLux[i+size+3] );
		else
			m_secondariesArray[i].ResetLuxValue ();
	}

	// The fields derived from a slot come only from a slot that passed: a kept
	// slot is skipped (FailedReadingRule.h).
	if ( ! kept.IsKept ( size-1 ) )
	{
		m_OnOffWhite = measuredColor[size-1];
		m_bOnOffWhiteMeasured = m_OnOffWhite.isValid();
		if ( bUseLuxValues )
			m_OnOffWhite.SetLuxValue ( measuredLux[size-1] );
		else
			m_OnOffWhite.ResetLuxValue ();
	}
	if ( ! kept.IsKept ( 0 ) )
	{
		if (m_bOverRideBlack)
			m_OnOffBlack = m_userBlack;
		else
			m_OnOffBlack = measuredColor[0];
		if ( bUseLuxValues )
			m_OnOffBlack.SetLuxValue ( measuredLux[0] );
//		else
//			m_OnOffBlack.ResetLuxValue ();
	}

	if ( GetConfig () -> m_BWColorsToAdd > 0 && ! kept.IsKept ( size+6 ) )
	{
		m_PrimeWhite = measuredColor[size+6];                
		if ( bUseLuxValues )
			m_PrimeWhite.SetLuxValue ( measuredLux[size+6] );
		else
			m_PrimeWhite.ResetLuxValue ();
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid();
	}
	GetConfig()->m_isSettling = doSettling;
		
	m_binMeasure = FALSE;
	UpdateViews(pDoc, 1);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureNearBlackScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "NearBlack");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	int		size=m_nearBlackMeasureArray.GetSize();
	CString	strMsg, Title;
	double	dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_NEARBLACK, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);


	m_binMeasure = TRUE;
	m_currentIndex = 0;
	for(int i=(CheckBlackOverride()?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 3);
		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		int nCol = i * (GetConfig()->m_GammaOffsetType == 5 ? 2 : 1);
		if( pGenerator->DisplayGray((ArrayIndexToGrayLevel ( nCol, 101, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())),CGenerator::MT_NEARBLACK,!bRetry) )
		{
			// The grid column is the measurement index i (CTargetWnd::Refresh
			// maps it to the 2% PQ level itself), not the level nCol.
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(ArrayIndexToGrayLevel ( nCol, 101, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())));
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_nearBlackMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
					m_nearBlackMeasureArray[i] = measuredColor[i];
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			if ( bUseLuxValues && ! bEscape && i == 0 && ! kept.IsKept ( i ) )	// a kept black: no lux re-measure
			{
				int		nNbLoops = 0;
				BOOL	bContinue;
				
				// Measuring black: ask and reask luxmeter value until it stabilizes
				do
				{
					bContinue = FALSE;
					nNbLoops ++;
					
					StartLuxMeasure ();
					
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 if ( dLuxValue < measuredLux[0] )
							 {
								measuredLux[0] = dLuxValue;
								bContinue = TRUE;
							 }
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				} while ( bContinue && nNbLoops < 10 );
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_NEARBLACK,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		if (!i && m_bOverRideBlack)
			m_nearBlackMeasureArray[i] = m_userBlack;
		else
			m_nearBlackMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_nearBlackMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_nearBlackMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 3);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureNearWhiteScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "NearWhite");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	int		size=m_nearWhiteMeasureArray.GetSize();
	CString	strMsg, Title;
	double	dLuxValue;
	double	YMax = 10000.;

	if (m_OnOffWhite.GetY() > 0)
		YMax = m_OnOffWhite.GetY();

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_NEARWHITE, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}
	
	if(pSensor->Init(pSensor->isSimulated()?TRUE:FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_currentSequence = 4;
	for(int i=0;i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 4);
		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		//Autoscale range for clipped white in HDR mode
		double tmWhite = TmDiffuseWhiteNits(noDataColor, noDataColor) / 94.37844;

		double PMax = getL_EOTF(YMax / 10000. / tmWhite, noDataColor, noDataColor, 0, 0, -5, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL,  GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1);

		if (GetConfig()->m_GammaOffsetType == 5)
			m_NearWhiteClipCol = int(101*PMax) + 1;
		else
			m_NearWhiteClipCol = 101;

		if( pGenerator->DisplayGray( (ArrayIndexToGrayLevel ( m_NearWhiteClipCol - size + i, 101, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235()) ),CGenerator::MT_NEARWHITE,!bRetry ) )
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(ArrayIndexToGrayLevel ( m_NearWhiteClipCol - size+i, 101, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())));
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_nearWhiteMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
					m_nearWhiteMeasureArray[i] = measuredColor[i];
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];

				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_NEARWHITE,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_nearWhiteMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_nearWhiteMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_nearWhiteMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 4);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureRedSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "RedSaturation");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 256 ];
	double		dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_RED, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	// Generate saturation colors for red
	GenerateSaturationColors (GetColorReference(), GenColors,size, true, false, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::SAT_RED );	// the CIE chart: this run's readings only (SweepShownRule.h)
    for(int i=((GetConfig()->m_CCMode == MCD && pGenerator->GetName() == str && GetConfig()->m_GammaOffsetType != 5 )?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;
		
		UpdateViews(pDoc, 5);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);
		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SAT_RED,100*i/(size - 1),!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_redSatMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_redSatMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::SAT_RED, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_SAT_RED,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_redSatMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_redSatMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_redSatMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 5);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureGreenSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "GreenSaturation");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 256 ];
	double		dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_GREEN, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);
	// Generate saturation colors for green
	GenerateSaturationColors (GetColorReference(), GenColors,size, false, true, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::SAT_GREEN );	// the CIE chart: this run's readings only (SweepShownRule.h)
	for(int i=((GetConfig()->m_CCMode == MCD && pGenerator->GetName() == str && GetConfig()->m_GammaOffsetType != 5)?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;
		UpdateViews(pDoc, 6);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SAT_GREEN,100*i/(size - 1),!bRetry) )
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_greenSatMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_greenSatMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::SAT_GREEN, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_SAT_GREEN,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_greenSatMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_greenSatMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_greenSatMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 6);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureBlueSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "BlueSaturation");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 256 ];
	double		dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_BLUE, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	// Generate saturation colors for blue
		GenerateSaturationColors (GetColorReference(), GenColors,size, false, false, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::SAT_BLUE );	// the CIE chart: this run's readings only (SweepShownRule.h)
    for(int i=((GetConfig()->m_CCMode == MCD && pGenerator->GetName() == str && GetConfig()->m_GammaOffsetType != 5)?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 7);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SAT_BLUE,100*i/(size - 1),!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_blueSatMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_blueSatMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::SAT_BLUE, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_SAT_BLUE,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_blueSatMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_blueSatMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_blueSatMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 7);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureYellowSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "YellowSaturation");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 256 ];
	double		dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_YELLOW, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	// Generate saturation colors for yellow
	GenerateSaturationColors (GetColorReference(), GenColors,size, true, true, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::SAT_YELLOW );	// the CIE chart: this run's readings only (SweepShownRule.h)
    for(int i=((GetConfig()->m_CCMode == MCD && pGenerator->GetName() == str && GetConfig()->m_GammaOffsetType != 5)?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 8);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);
		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SAT_YELLOW,100*i/(size - 1),!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_yellowSatMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_yellowSatMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::SAT_YELLOW, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_SAT_YELLOW,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}

		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_yellowSatMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_yellowSatMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_yellowSatMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 8);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureCyanSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "CyanSaturation");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 256 ];
	double		dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_CYAN, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	// Generate saturation colors for cyan
	GenerateSaturationColors (GetColorReference(), GenColors,size, false, true, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::SAT_CYAN );	// the CIE chart: this run's readings only (SweepShownRule.h)
    for(int i=((GetConfig()->m_CCMode == MCD && pGenerator->GetName() == str && GetConfig()->m_GammaOffsetType != 5)?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 9);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SAT_CYAN,100*i/(size - 1),!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_cyanSatMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_cyanSatMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::SAT_CYAN, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_SAT_CYAN,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}

		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_cyanSatMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_cyanSatMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_cyanSatMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 9);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureMagentaSatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "MagentaSaturation");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 256 ];
	double		dLuxValue;

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_MAGENTA, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	// Generate saturation colors for magenta
	GenerateSaturationColors (GetColorReference(), GenColors,size, true, false, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	m_sweepShown.BeginSeries ( SweepShownRule::SAT_MAGENTA );	// the CIE chart: this run's readings only (SweepShownRule.h)
    for(int i=((GetConfig()->m_CCMode == MCD && pGenerator->GetName() == str && GetConfig()->m_GammaOffsetType != 5)?1:0);i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 10);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SAT_MAGENTA,100*i/(size - 1) ,!bRetry))
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				if ( kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( m_magentaSatMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) ) )	// the live array: a passed reading only
				{
					m_magentaSatMeasureArray[i] = measuredColor[i];
					m_sweepShown.NoteWritten ( SweepShownRule::SAT_MAGENTA, i );
				}
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(CGenerator::MT_SAT_MAGENTA,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_magentaSatMeasureArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_magentaSatMeasureArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_magentaSatMeasureArray[i].ResetLuxValue ();
	}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 10);
	m_isModified=TRUE;
	return TRUE;
}

// USER with no rows has nothing to drive, and the sweep's closing band copy would
// still wipe every reading the USER band holds. Refused, with the reason, before
// the sweep touches anything.
static BOOL RefuseEmptyUserSweep ( int nPatches )
{
	if ( GetConfig()->m_CCMode != USER || nPatches > 0 )
		return FALSE;
	CString strMsg, Title;
	Title.LoadString ( IDS_ERROR );
	strMsg.LoadString ( IDS_USERSET_NONE_LOADED );
	GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
	return TRUE;
}

bool CMeasure::IsConstructorPlaceholder ( const CColor & c )
{
	return IsRawlessPlaceholder ( c, false ) || IsRawlessPlaceholder ( c, true )
		|| ( ! c.HasRawXYZValue() && IsPlaceholderWhite ( c, true ) );
}

bool CMeasure::BlackOverrideInEffect () const
{
	// The live preference read as CheckBlackOverride reads it.
	return GrayScaleBlackIsOverride ()
		|| GetConfig()->GetProfileDouble ( "References", "Use Black Level", 0 ) != 0;
}

bool CMeasure::HoldsGrayScaleBlack () const
{
	return FailedReadingRule::HoldsBlackReading ( GetGrayScaleBlack (), BlackOverrideInEffect (), IsConstructorPlaceholder );
}

const CColor & CMeasure::PreviousReading ( const CColor & slot ) const
{
	return FailedReadingRule::PreviousReading ( slot, noDataColor, [] ( const CColor & c ) { return CMeasure::IsConstructorPlaceholder ( c ); } );
}

CArray<CColor,CColor> & CMeasure::SatArray ( int hue )
{
	CArray<CColor,CColor> * arrays [ 6 ] = { & m_redSatMeasureArray, & m_greenSatMeasureArray, & m_blueSatMeasureArray,
										  & m_yellowSatMeasureArray, & m_cyanSatMeasureArray, & m_magentaSatMeasureArray };
	return * arrays [ hue ];
}

const CArray<CColor,CColor> & CMeasure::SatArray ( int hue ) const
{
	return const_cast<CMeasure *> ( this ) -> SatArray ( hue );
}

const CColor & CMeasure::SatSlotReading ( int hue, int slot ) const
{
	return SatArray ( hue ) [ slot ];
}

int CMeasure::CC24MasterBandBase ( int iCC )
{
	return iCC <= RANDOM250 ? iCC * 100 : ( iCC == RANDOM500 ? PATTERN_SIZE + 250 : USER_BAND_BASE );
}

int CMeasure::CC24MasterBandSize ( int iCC )
{
	return iCC < RANDOM250 ? 100 : iCC == RANDOM250 ? 250 : iCC == RANDOM500 ? 500 : iCC == USER ? MAX_USER_CC_PATCH_SIZE : 0;
}

int CMeasure::CC24MCDSlot ( int iCC, int iter )
{
	return ( iCC != MCD ) ? iter : ( iter < 18 ? iter + 6 : 23 - iter );
}

int CMeasure::CC24MCDIter ( int iCC, int slot )
{
	return ( iCC != MCD ) ? slot : ( slot >= 6 ? slot - 6 : 23 - slot );
}

const CColor & CMeasure::CC24MasterSlotReading ( int slot ) const
{
	int i = slot + CC24MasterBandBase ( GetConfig()->m_CCMode );
	if ( slot < 0 || i >= m_cc24SatMeasureArray_master.GetSize() )
		return noDataColor;
	return m_cc24SatMeasureArray_master[i];
}

// Shared stamp for every path that commits a measured CC patch (foreground
// sweep, all-saturations sweep, background validate, single-slot re-measure).
// Rides alongside the stimulus/raw-XYZ the sensor already captured; label
// provenance only exists for file-backed sets, so inline modes no-op here.
// A user list's row comes from THIS document's active set, not the target
// cache: the cache follows the document in front, and continuous measures
// commit readings for their own document while another is active (#260).
void CMeasure::StampCCProvenance ( CColor & c, int slotIndex )
{
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);
	if ( !isExtPat )
		return;
	const bool bUser = ( GetConfig()->m_CCMode == USER );
	c.SetProvenance ( CCStampProvenance::ForSlot ( bUser, bUser ? GetActiveUserPatchSet () : NULL, slotIndex,
		bUser ? CColorProvenance () : GetConfig()->GetCColorsProvenance(slotIndex) ) );
}

BOOL CMeasure::MeasureCC24SatScale(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "ColorChecker");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	CCPatterns	ccPat = GetConfig()->m_CCMode;
	int			size = ccPat == CCSG?96:(ccPat == CMS || ccPat ==CPS)?19:(ccPat==AXIS?71:24);
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [MAX_USER_CC_PATCH_SIZE + 10];
	double		dLuxValue;
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);

    if (isExtPat) size = GetConfig()->GetCColorsSize();
	if ( RefuseEmptyUserSweep ( size ) )
		return FALSE;

    CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size);

	if(pGenerator->Init(size) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}
	// Generate saturation colors for color checker
	CGenerator::MeasureType nPattern;
	switch (GetConfig()->m_CCMode)
	{
	case GCD:
		 nPattern=CGenerator::MT_SAT_CC24_GCD;
		 break;
	case MCD:
		 nPattern=CGenerator::MT_SAT_CC24_MCD;		
		 break;
	case CMC:
		 nPattern=CGenerator::MT_SAT_CC24_CMC;		
		 break;
	case CMS:
		 nPattern=CGenerator::MT_SAT_CC24_CMS;		
		 break;
	case CPS:
		 nPattern=CGenerator::MT_SAT_CC24_CPS;		
		 break;
	case SKIN:
		 nPattern=CGenerator::MT_SAT_CC24_SKIN;
		 break;
	case AXIS:
		 nPattern=CGenerator::MT_SAT_CC24_AXIS;
		 break;
	case CCSG:
		 nPattern=CGenerator::MT_SAT_CC24_CCSG;
		 break;
	default:
		 nPattern=CGenerator::MT_SAT_CC24_USER;
		 break;
	}

	if(pGenerator->CanDisplayScale ( nPattern, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

    if(pGenerator->GetName() == str&&( (GetConfig()->m_CCMode==USER && size > 100) ) )
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		strMsg.Append(" not a supported DVD sequence.");
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}

    if (!GenerateCC24Colors (GetColorReference(), GenColors, GetConfig()->m_CCMode, GetConfig()->m_GammaOffsetType, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235()))
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	for (int i=0;i<MAX_USER_CC_PATCH_SIZE;i++)
		m_cc24SatMeasureArray[i] = noDataColor;
	m_binMeasure = TRUE;
	m_bCCSweepLive = TRUE;	// the live array is this run's (Measure.h)
	m_sweepShown.BeginSeries ( SweepShownRule::CC24 );	// the CIE chart renders once without the previous run (SweepShownRule.h)
	m_currentIndex = 0;
	for(int i=0;i<size;i++)
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		// MCD displays its patches permuted: iteration i's reading lands in
		// measuredColor slot i+6 / 23-i. All per-patch live-array traffic must
		// use THAT slot -- the unpermuted [i] mirrored a default-constructed
		// (thus "valid") placeholder for slots 0-5, which the live display
		// showed mid-sweep and the abort salvage would publish.
		int nSlot = CC24MCDSlot ( GetConfig()->m_CCMode, i );

		UpdateViews(pDoc, 11);

		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);
		if( pGenerator->DisplayRGBColor(GenColors[i], nPattern , i, !bRetry))
		{
			// UpdateTstWnd drives GRID-side state: minCol/last_minCol (which feed
			// the realtime refresh column and the comparator's reference pick),
			// the measuring-column highlight, and CTargetWnd::Refresh -- and all
			// of those index by SLOT (TargetWnd's mode-11 branch takes a slot
			// column and derives the display index with the inverse of the
			// permutation below). Passing the ITERATION put every one of them six
			// columns off under MCD and made TargetWnd permute an already-
			// permuted index. The generator still gets the display index i.
			UpdateTstWnd(pDoc, nSlot);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();
				if (GetConfig()->m_CCMode != MCD)
				{
					measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				}
				else
				{
					if (i < 18)
						measuredColor[i+6] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
					else
						measuredColor[23-i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				}

				// Stamp provenance HERE (during the sweep), not only in the final commit loop, so the
				// live point display shows Driven/unclamped as each patch reads - not the clamped Reference.
				// Addressed by SLOT, like the store below: MCD permutes iteration and slot.
				// The live array was wiped at the start: the set's previous reading
				// for this slot is in the master (FailedReadingRule.h).
				kept.Note ( nSlot, FailedReadingRule::KeepPassedReading ( measuredColor[nSlot], PreviousReading ( CC24MasterSlotReading ( nSlot ) ), pSensor->IsMeasureValid() != FALSE ) );
				if ( ! kept.IsKept ( nSlot ) )	// only a reading that passed is stamped and written live
				{
					StampCCProvenance ( measuredColor[nSlot], nSlot );
					m_cc24SatMeasureArray[nSlot] = measuredColor[nSlot];
					m_sweepShown.NoteWritten ( SweepShownRule::CC24, nSlot );
				}

				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 // no lux captured for this patch; keep salvage from
							 // stamping the array-default 0.0 on it
							 measuredLux[i] = -1.0;
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				if ( SalvageCC24SatPartial ( bUseLuxValues, measuredLux, & kept ) && pDoc )
					pDoc->SetModifiedFlag ( TRUE );
				// the loop clears m_isSettling from patch 1 on and the config is
				// persisted, so an abort that skipped this left the user's settling
				// preference permanently off (completion path restores it below)
				GetConfig()->m_isSettling = doSettling;
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					// The failed patch is not this sweep's reading: out of the live band,
					// so the salvage (which publishes only the slots this sweep read)
					// leaves the set's previous reading in that slot, lux included.
					m_cc24SatMeasureArray[nSlot] = noDataColor;
					if ( SalvageCC24SatPartial ( bUseLuxValues, measuredLux, & kept ) && pDoc )
						pDoc->SetModifiedFlag ( TRUE );
					GetConfig()->m_isSettling = doSettling;
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				// same permutation as nSlot: the unpermuted [i] handed the selected-
				// color widget (UpdateViews -> SetSelectedColor) and the generator's
				// pattern-change check a default-constructed color for MCD's first
				// six patches -- two of those in a row read as "pattern unchanged"
				// and forced a retry on input that had in fact changed
				lastColor = measuredColor[nSlot];
	
				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(nPattern,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			if ( SalvageCC24SatPartial ( bUseLuxValues, measuredLux, & kept ) && pDoc )
				pDoc->SetModifiedFlag ( TRUE );
			GetConfig()->m_isSettling = doSettling;
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	int iCC=GetConfig()->m_CCMode;

	for(int i=0;i<size;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_cc24SatMeasureArray[i] = measuredColor[i];
		// measuredColor and the live array are addressed by SLOT (see nSlot in
		// the sweep loop), but measuredLux is filled by ITERATION, and MCD
		// permutes the two. Reading measuredLux straight through paired every
		// patch with another patch's lux: a six-position shift for slots 6-23,
		// reversed for slots 0-5. Invert the permutation with the same expression
		// SalvageCC24SatPartial uses, so an aborted sweep and a completed one
		// agree on the lux column. (Unlike the salvage this loop needs no
		// "lux canceled" test: LUX_CANCELED sets bEscape, which returns through
		// the salvage path and never reaches here.)
		int nIter = CC24MCDIter ( iCC, i );
		if ( bUseLuxValues )
			m_cc24SatMeasureArray[i].SetLuxValue ( measuredLux[nIter] );
		else
			m_cc24SatMeasureArray[i].ResetLuxValue ();
		// Stamp per-patch label provenance (patch#/name/bit-depth/range) so the measurement stays
		// self-describing independent of the patch-list file it came from - this rides alongside the
		// stimulus/raw-XYZ the sensor already stamped. File-backed sets only (isExtPat); inline modes
		// (GCD/MCD/...) carry no patch list. sequenceIndex records the order measured.
		StampCCProvenance ( m_cc24SatMeasureArray[i], i );
	}

	GetConfig()->m_isSettling = doSettling;

	{
		// The active set's band of the master (CC24MasterBandBase / Size).
		const int base = CC24MasterBandBase ( iCC ), n = CC24MasterBandSize ( iCC );
		for ( int i = 0; i < n; i++ )
			if ( ! kept.IsKept ( i ) )	// a kept slot: the master holds its reading already
				m_cc24SatMeasureArray_master[base + i] = m_cc24SatMeasureArray[i];
	}

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 11);
	m_isModified=TRUE;
	m_CCStr=GetCCStr();
	return TRUE;
}

static const int kProfileAnchorInterval = 64;	// patches between drift-compensation white anchors

// Rescale the XYZ of profile patches [fromIdx, toIdx) by the reciprocal of a
// drift factor interpolated linearly from fFrom (at the previous anchor) to
// fTo (at the anchor just measured). Luminance-only correction: all three
// components share the factor, so chromaticity is preserved. Spectral data,
// when present, is intentionally left raw.
void CMeasure::ApplyProfileDriftSegment(int fromIdx, int toIdx, double fFrom, double fTo)
{
	for ( int j = fromIdx; j < toIdx && j < m_profileMeasureArray.GetSize(); j++ )
	{
		if ( ! m_profileMeasureArray[j].isValid() )
			continue;
		double t = (double)( j - fromIdx + 1 ) / (double)( toIdx - fromIdx );
		double f = fFrom + t * ( fTo - fFrom );
		if ( f <= 0.0 )
			continue;
		// Scalar drift compensation: write it through the stored raw as well
		// (a scalar commutes with the correction matrix), so the raw stays in
		// step with the corrected value it is supposed to reproduce.
		m_profileMeasureArray[j].ScaleXYZ ( 1.0 / f );
	}
	m_profileGeneration++;
}

// Measure a full-white drift anchor before patch patchIdx. A valid anchor
// closes the previous segment (retroactive correction) and becomes the new
// segment start; an invalid sensor read is skipped rather than aborting an
// hours-long capture. Returns false only when the generator itself fails.
// bIgnoreAbort is for the closing anchor after a Stop, which must still run:
// m_bAbortSweep is TRUE there until the SweepActiveGuard destructor, so the
// settle below would return immediately and the anchor would be skipped,
// leaving the last segment raw while every earlier one is drift-corrected.
// It also makes the settle itself uninterruptible, which is required -- an
// anchor read before the display settles becomes the drift factor and
// rescales the whole previous segment, the very corruption the abort check
// below exists to prevent. One latency window, on the last patch of a run.
bool CMeasure::MeasureProfileDriftAnchor(CAsyncMeasurer & am, CSensor * pSensor, CGenerator * pGenerator, CDataSetDoc * pDoc, int patchIdx, double & firstAnchorY, double & prevFactor, int & prevIdx, BOOL bIgnoreAbort)
{
	ColorRGBDisplay whiteRGB ( 100.0, 100.0, 100.0 );
	m_profileShownRGB = whiteRGB;
	if ( ! pGenerator->DisplayRGBColor ( whiteRGB, CGenerator::MT_SAT_CC24_USER, patchIdx, TRUE ) )
		return false;
	if ( WaitForDynamicIris ( bIgnoreAbort, pDoc ) )
	{
		// Aborted mid-settle: return without reading. Measuring anyway yielded an
		// unsettled anchor that, if it passed the validity gate below, became the
		// drift factor and retroactively rescaled the whole previous segment --
		// corrupting the partial capture the abort is meant to preserve. The
		// caller breaks on m_bAbortSweep right after this returns.
		m_bAbortSweep = TRUE;
		return true;
	}
	CColor anchor = PumpedRead ( am, pSensor, whiteRGB, displaymode );
	// The sensor's rule for a reading (FailedReadingRule::SensorReadingPassed), not
	// isValid: after the sensor matrix a good reading can have a component below -1.
	if ( ! FailedReadingRule::SensorReadingPassed ( pSensor->IsMeasureValid() != FALSE, anchor.GetX(), anchor.GetY(), anchor.GetZ() )
	     || anchor.GetY() <= 0.0 )
		return true;

	if ( firstAnchorY <= 0.0 )
	{
		firstAnchorY = anchor.GetY();
		prevFactor = 1.0;
		prevIdx = patchIdx;
	}
	else
	{
		double f = anchor.GetY() / firstAnchorY;
		ApplyProfileDriftSegment ( prevIdx, patchIdx, prevFactor, f );
		prevFactor = f;
		prevIdx = patchIdx;
		m_profileCurrentDrift = f - 1.0;
	}
	m_profileDriftAnchors.push_back ( anchor );
	m_profileDriftAnchorIdx.push_back ( patchIdx );
	return true;
}

BOOL CMeasure::MeasureDisplayProfile(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc, int cubeN, BOOL bGrayExtras, BOOL bDriftComp)
{
	SweepActiveGuard _sweepGuard(this, "DisplayProfile");
	if (!_sweepGuard.Owned()) return FALSE;
	MSG			Msg;
	BOOL		bEscape = FALSE;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	CString		strMsg, Title;
	double		dLuxValue;

	int size = GenerateProfileColors ( NULL, 0, cubeN, bGrayExtras != FALSE );
	if ( size <= 0 || size > MAX_USER_CC_PATCH_SIZE )
		return FALSE;

	std::vector<ColorRGBDisplay> GenColors ( size );
	if ( GenerateProfileColors ( &GenColors[0], size, cubeN, bGrayExtras != FALSE ) != size )
		return FALSE;

	// UHDTV3/4 (e.g. "P3 in Rec.2020"): GenerateProfileColors is container-agnostic,
	// so remap the DISPLAYED patches inner->transport here -- exactly as
	// GenerateCC24Colors/GenerateSaturationColors do -- so the wire carries the P3
	// content through the 2020 container and the sensor recovers P3 colors. The
	// references (GetProfilePatchRGB/GetRefProfileSat) stay on the raw inner cube,
	// mirroring the CC24 inner-target model, so measured == reference in P3 space.
	RemapProfileToTransport ( &GenColors[0], size, GetColorReference(),
							  GetConfig()->m_GammaOffsetType,
							  GetConfig()->GetUse10bitLevels() != FALSE,
							  GetConfig()->GetRGB16_235() != FALSE );

	BOOL	bUseLuxValues = TRUE;

	// Disc-based generators can show neither an arbitrary cube nor the prologue's
	// colors on demand (navigation prompts, missing chapters): refuse them up
	// front -- before Init, which for CKiGenerator opens its COM port and shows
	// its own device error -- rather than fail part-way through a capture.
	CString strKi, strDVD;
	strKi.LoadString ( IDS_KIGENERATOR_NAME );
	strDVD.LoadString ( IDS_MANUALDVDGENERATOR_NAME );
	if ( pGenerator->GetName() == strKi || pGenerator->GetName() == strDVD )
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_PP_DISCGENERATOR );
		GetColorApp()->InMeasureMessageBox ( strMsg, Title, MB_ICONERROR | MB_OK );
		return FALSE;
	}

	if(pGenerator->Init(size + GetProfileRefReadCount()) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	CGenerator::MeasureType nPattern = CGenerator::MT_SAT_CC24_USER;

	if(pGenerator->CanDisplayScale ( nPattern, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	// a new capture replaces the document's profile
	ClearProfileMeasures();
	m_profileCubeSize = cubeN;
	m_profileGrayExtras = bGrayExtras;
	m_profileDriftComp = bDriftComp;
	m_profileMeasureArray.SetSize(size);
	for (int i=0;i<size;i++)
		m_profileMeasureArray[i] = noDataColor;
	m_bProfilePause = FALSE;
	m_bProfileCapturing = TRUE;
	m_profileCurrentDrift = 0.0;
	// the pane shows this capture's prologue from Go, not the last one's count
	m_profileRefIndex = 0;
	m_profileRefCount = GetProfileRefReadCount();
	m_profileShownRGB = ColorRGBDisplay ( 0.0 );
	m_bProfileMeasuringRefs = TRUE;

	double	firstAnchorY = 0.0;
	double	prevAnchorFactor = 1.0;
	int		prevAnchorIdx = 0;
	DWORD	startTick = GetTickCount();
	int		nDone = 0;

	m_binMeasure = TRUE;
	m_currentIndex = 0;

	// Reference prologue. Before the cube, run the grayscale sweep's and the
	// secondaries sweep's own patch lists -- the same stimuli from the same
	// builders (GetGrayPercent, BuildPrimarySecondaryColors), on the same pattern
	// types -- and publish the readings as the document's grayscale, on/off
	// white/black, primaries, secondaries and prime white. A profile then IS a
	// grayscale run and a secondaries run plus a cube, rather than a second set
	// of measurements the document has to reconcile with the first:
	//
	//  - Every white-relative consumer of the cube (ComputeProfileDE, the 3D
	//    viewer, RGB levels, Export) normalises by the prime white -- or, under
	//    HDTVa/HDTVb and the sub-90% fallback, the on/off white -- so a
	//    standalone capture is scored against whites it measured itself, never
	//    the constructor's placeholder.
	//  - The pattern TYPE matters, not just the level: GDI generators scale
	//    MT_PRIMARY/MT_SECONDARY patches by the window Intensity setting and leave
	//    MT_IRE and the cube's MT_SAT_CC24_USER alone. Reading the colors as
	//    MT_SECONDARY is what makes the white the one a primaries run would take;
	//    a dimmed prime white then sends the cube to the undimmed gray white
	//    through GetColorDEWhiteY's sub-90% fallback, exactly as for a CC sweep.
	//    (GDI ignores Intensity in PQ/HLG, and in Window mode, which paints every
	//    patch undimmed, so there the white and the cube match as they do in a
	//    Window-mode primaries run. In SDR at 96-99% Intensity the white
	//    stays above the 0.9 threshold and the cube is scored against it, as a
	//    CC sweep is after a primaries run; the real fix -- Intensity as a
	//    stimulus level with its own targets, not a hidden generator scale --
	//    is a separate change.)
	//  - Grays first, then colors, as MeasureGrayScaleAndColors does.
	//  - The latest measurement wins. Whatever an earlier sweep or capture wrote
	//    is replaced, because a re-profile usually follows a display adjustment
	//    and the cube must be scored against today's whites.
	//  - A group (grays; colors) is published only when every read in it
	//    succeeded: Ignore on a failed read leaves that group's previous values
	//    alone. The colors also need the grays published, so a dimmed white
	//    never lands without the gray white its fallback needs -- when they were
	//    not, the color reads are skipped. Stop, ESC or Abort during the
	//    prologue discards the capture.
	//
	// RestoreRefs puts the published state back when the capture ends with NO
	// cube patches, so stopping right after the prologue does not leave its
	// readings behind as the document's measurements. Called on each of the
	// three exits that discard the capture entirely.
	CArray<CColor,CColor> savedGrays, savedPrimaries, savedSecondaries;
	savedGrays.Copy ( m_grayMeasureArray );
	savedPrimaries.Copy ( m_primariesArray );
	savedSecondaries.Copy ( m_secondariesArray );
	const CColor	savedOnOffWhite = m_OnOffWhite;
	const CColor	savedOnOffBlack = m_OnOffBlack;
	const CColor	savedPrimeWhite = m_PrimeWhite;
	const BOOL		savedOnOffWhiteMeasured = m_bOnOffWhiteMeasured;
	const BOOL		savedPrimeWhiteMeasured = m_bPrimeWhiteMeasured;
	bool	bGraysPublished = false, bColorsPublished = false;
	doSettling = GetConfig()->m_isSettling;
	auto RestoreRefs = [&] ()
	{
		if ( bGraysPublished )
		{
			m_grayMeasureArray.Copy ( savedGrays );
			m_OnOffWhite = savedOnOffWhite;
			m_OnOffBlack = savedOnOffBlack;
			m_bOnOffWhiteMeasured = savedOnOffWhiteMeasured;
		}
		if ( bColorsPublished )
		{
			m_primariesArray.Copy ( savedPrimaries );
			m_secondariesArray.Copy ( savedSecondaries );
			m_PrimeWhite = savedPrimeWhite;
			m_bPrimeWhiteMeasured = savedPrimeWhiteMeasured;
		}
		GetConfig()->m_isSettling = doSettling;
	};

	// Pane-driven pause: idle between patches. We must pump mouse + paint so the
	// pane's Resume/Stop buttons (which notify via synchronous SendMessage from
	// their own OnLButtonUp) work and repaint -- but we DROP queued WM_COMMAND /
	// WM_SYSCOMMAND / WM_CLOSE so a menu/accelerator can't reenter
	// OnSelchangeComboMode or tear the document down mid-capture (the mode combo
	// itself is disabled by StartProfileCapture). Sweep guard keeps
	// IsMeasureSweepActive() TRUE throughout. Honoured before every prologue read
	// and every cube patch.
	auto WaitWhilePaused = [&] ()
	{
		while ( m_bProfilePause && ! m_bAbortSweep )
		{
			while ( PeekMessage ( & Msg, NULL, 0, 0, PM_REMOVE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					m_bAbortSweep = TRUE;
				if ( Msg.message == WM_COMMAND || Msg.message == WM_SYSCOMMAND || Msg.message == WM_CLOSE )
					continue;	// don't let it reenter the capture / free the doc
				TranslateMessage ( & Msg );
				DispatchMessage ( & Msg );
			}
			Sleep(50);
		}
	};

	// One prologue read, with the sweeps' Stop/ESC, pause, lux, Abort/Retry/Ignore and
	// pattern-change handling. Returns 1 with a reading in out, 0 when a failed
	// read was ignored, -1 when the capture must stop (m_bAbortSweep is then set)
	// and -2 when the generator failed. k / nRefs drive the pane's progress;
	// patternInfo is the index the source sweep would pass the generator.
	auto ReadRef = [&] ( int k, int nRefs, const ColorRGBDisplay & rgb, CGenerator::MeasureType type, UINT patternInfo, CColor & out ) -> int
	{
		m_profileRefIndex = k;
		m_profileRefCount = nRefs;
		BOOL bRetryRef = FALSE;
		for ( ;; )
		{
			WaitWhilePaused ();
			if ( m_bAbortSweep )
				return -1;
			if ( k > 0 )
				GetConfig()->m_isSettling = FALSE;	// only the first displayed patch settles
			m_profileShownRGB = rgb;
			UpdateViews ( pDoc, 13 );
			BOOL bShown = ( type == CGenerator::MT_IRE ) ? pGenerator->DisplayGray ( rgb[0], type, ! bRetryRef )
														 : pGenerator->DisplayRGBColor ( rgb, type, patternInfo, ! bRetryRef );
			if ( ! bShown )
				return -2;
			bRetryRef = FALSE;
			if ( WaitForDynamicIris ( FALSE, pDoc ) )
			{
				m_bAbortSweep = TRUE;
				return -1;
			}
			if ( bUseLuxValues )
				StartLuxMeasure ();
			// grays read with display mode 0, colors with the current one -- as the sweeps do
			out = PumpedRead ( asyncMeasure, pSensor, rgb, type == CGenerator::MT_IRE ? 0 : displaymode );
			if ( bUseLuxValues )
			{
				switch ( GetLuxMeasure ( & dLuxValue ) )
				{
					case LUX_NOMEASURE:
						 bUseLuxValues = FALSE;
						 break;

					case LUX_OK:
						 out.SetLuxValue ( dLuxValue );
						 break;

					case LUX_CANCELED:
						 m_bAbortSweep = TRUE;
						 break;
				}
			}
			if ( ! bUseLuxValues )
				out.ResetLuxValue ();

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					m_bAbortSweep = TRUE;
			}
			if ( m_bAbortSweep )
				return -1;

			// The sensor's rule for a reading (FailedReadingRule::SensorReadingPassed),
			// not isValid: after the sensor matrix a good reading of a bright saturated
			// patch can have a component below -1.
			if ( ! FailedReadingRule::SensorReadingPassed ( pSensor->IsMeasureValid() != FALSE, out.GetX(), out.GetY(), out.GetZ() ) )
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result = GetColorApp()->InMeasureMessageBox ( strMsg + pSensor->GetErrorString(), Title, MB_ABORTRETRYIGNORE | MB_ICONERROR );
				if ( result == IDABORT )
				{
					m_bAbortSweep = TRUE;	// no cube patch yet, so this discards the capture
					return -1;
				}
				if ( result == IDRETRY )
				{
					bRetryRef = TRUE;
					continue;
				}
				out = noDataColor;
				return 0;
			}

			previousColor = lastColor;
			lastColor = out;
			if ( k > 0 && ! pGenerator->HasPatternChanged ( type, previousColor, lastColor ) )
			{
				bPatternRetry = TRUE;
				continue;
			}
			return 1;
		}
	};

	if ( GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide )
		UpdateTstWnd(pDoc, -1);

	const int	nGrays = m_grayMeasureArray.GetSize();
	const bool	bBlackOverride = ( CheckBlackOverride() != FALSE );	// the grayscale sweep skips black then, and so do we
	const int	nRefs = GetProfileRefReadCount();
	int			k = 0, rc = 1;

	std::vector<CColor> grays ( nGrays, noDataColor );
	bool bGraysOK = true;
	for ( int g = ( bBlackOverride ? 1 : 0 ); g < nGrays && rc >= 0; g++, k++ )
	{
		double lvl = GetGrayPercent ( g, GetConfig()->m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
		rc = ReadRef ( k, nRefs, ColorRGBDisplay ( lvl ), CGenerator::MT_IRE, g, grays[g] );
		if ( rc == 0 )
			bGraysOK = false;
	}
	if ( rc >= 0 && bGraysOK && nGrays > 0 )
	{
		for ( int g = 0; g < nGrays; g++ )
			m_grayMeasureArray[g] = ( g == 0 && bBlackOverride ) ? m_userBlack : grays[g];
		m_OnOffWhite = m_grayMeasureArray[nGrays-1];
		m_bOnOffWhiteMeasured = m_OnOffWhite.isValid();
		m_OnOffBlack = m_grayMeasureArray[0];
		bGraysPublished = true;
		m_isModified = TRUE;
	}

	if ( rc >= 0 && bGraysPublished )
	{
		// R, G, B, Y, C, M, white. Black came from the grays: the same 0/0/0
		// stimulus, which Intensity scales to 0 either way.
		ColorRGBDisplay colors [ 8 ];
		BuildPrimarySecondaryColors ( pGenerator, colors );
		CColor	readings [ 7 ];
		bool	bColorsOK = true;
		for ( int j = 0; j < 7 && rc >= 0; j++, k++ )
		{
			rc = ReadRef ( k, nRefs, colors[j], CGenerator::MT_SECONDARY, j, readings[j] );
			if ( rc == 0 )
				bColorsOK = false;
		}
		if ( rc >= 0 && bColorsOK && readings[6].GetY() > 0.0 )
		{
			for ( int j = 0; j < 3; j++ )
			{
				m_primariesArray[j] = readings[j];
				m_secondariesArray[j] = readings[j+3];
			}
			m_PrimeWhite = readings[6];
			m_bPrimeWhiteMeasured = TRUE;
			bColorsPublished = true;
			m_isModified = TRUE;
		}
	}
	m_bProfileMeasuringRefs = FALSE;
	UpdateViews(pDoc, 13);		// drop the prologue label before patch 0

	if ( rc == -2 )
	{
		RestoreRefs ();	// the capture is being thrown away whole: put the references back too
		pSensor->Release();
		pGenerator->Release();
		ClearProfileMeasures();
		return FALSE;
	}

	for(int i=0;i<size;i++)
	{
		GetConfig()->m_isSettling = FALSE;	// the prologue's first read took the settle

		WaitWhilePaused ();
		if ( m_bAbortSweep )
			break;


		// white drift anchor at capture start and every kProfileAnchorInterval patches
		if ( bDriftComp && ( i % kProfileAnchorInterval ) == 0 && ! bRetry )
		{
			if ( ! MeasureProfileDriftAnchor ( asyncMeasure, pSensor, pGenerator, pDoc, i, firstAnchorY, prevAnchorFactor, prevAnchorIdx ) )
			{
				RestoreRefs ();	// the capture is being thrown away whole: put the references back too
				pSensor->Release();
				pGenerator->Release();
				ClearProfileMeasures();
				return FALSE;
			}
			if ( m_bAbortSweep )
				break;
		}

		m_currentIndex = i;
		m_profileShownRGB = GenColors[i];	// after the container remap: what goes on the wire
		UpdateViews(pDoc, 13);

		if( pGenerator->DisplayRGBColor(GenColors[i], nPattern , i, !bRetry))
		{
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				CColor measured = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);

				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measured.SetLuxValue ( dLuxValue );
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
				if ( ! bUseLuxValues )
					measured.ResetLuxValue ();

				// A failed patch keeps the slot's placeholder (FailedReadingRule.h).
				// nDone is the index past the last patch that passed, so an Abort on a
				// failed patch keeps the patches before it (a failed one among them
				// stays a placeholder), and an Abort with no patch passed yet discards
				// the capture.
				if ( FailedReadingRule::KeepPassedReading ( measured, PreviousReading ( m_profileMeasureArray[i] ), pSensor->IsMeasureValid() != FALSE ) )
				{
					nDone = i + 1;
					m_profileMeasureArray[i] = measured;	// a passed reading only
					m_profileGeneration++;
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
				break;		// Stop / ESC keeps the partial capture

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
					break;	// keep the partial capture
				if(result == IDRETRY)
				{
					m_profileMeasureArray[i] = noDataColor;
					m_profileGeneration++;
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;
				lastColor = m_profileMeasureArray[i];

				if(i != 0)
				{
					if (!pGenerator->HasPatternChanged(nPattern,previousColor,lastColor))
					{
						i--;
						bPatternRetry = TRUE;
					}
				}
			}
		}
		else
		{
			RestoreRefs ();	// the capture is being thrown away whole: put the references back too
			pSensor->Release();
			pGenerator->Release();
			ClearProfileMeasures();
			return FALSE;
		}
	}

	// Final drift anchor closes the last open segment (also after Stop, hence
	// bIgnoreAbort -- see the helper: m_bAbortSweep is still TRUE here and would
	// otherwise short-circuit this call into a no-op, and ESC would take the
	// anchor while Stop would not, giving the same user intent different data).
	if ( bDriftComp && firstAnchorY > 0.0 && nDone > prevAnchorIdx )
		MeasureProfileDriftAnchor ( asyncMeasure, pSensor, pGenerator, pDoc, nDone, firstAnchorY, prevAnchorFactor, prevAnchorIdx, TRUE );

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	GetConfig()->m_isSettling = doSettling;
	m_profileCaptureSeconds = (GetTickCount() - startTick) / 1000.0;
	m_profileDriftComp = bDriftComp && m_profileDriftAnchors.size() >= 2;
	m_binMeasure = FALSE;
	m_bProfileCapturing = FALSE;
	m_bProfilePause = FALSE;
	m_currentIndex = nDone;

	if ( nDone == 0 )
	{
		RestoreRefs ();	// the capture is being thrown away whole: put the references back too
		ClearProfileMeasures();
		UpdateViews(pDoc, 13);
		return FALSE;
	}

	UpdateViews(pDoc, 13);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureAllSaturationScales(CSensor *pSensor, CGenerator *pGenerator, BOOL bPrimaryOnly, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "AllSaturations");
	if (!_sweepGuard.Owned()) return FALSE;
	int			i, j;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CCPatterns	ccPat = GetConfig()->m_CCMode;
	int			ccSize = ccPat == CCSG?96:(ccPat == CMS || ccPat == CPS)?19:(ccPat==AXIS?71:24);
	CString		strMsg, Title;
	std::vector<ColorRGBDisplay> GenColors ( size * 6 + MAX_USER_CC_PATCH_SIZE );

	double		dLuxValue;
	CGenerator::MeasureType nPattern;
	switch (GetConfig()->m_CCMode)
	{
	case MCD:
		 nPattern=CGenerator::MT_SAT_CC24_MCD;
		 break;
	case GCD:
		 nPattern=CGenerator::MT_SAT_CC24_GCD;		
		 break;
	case CMC:
		 nPattern=CGenerator::MT_SAT_CC24_CMC;		
		 break;
	case CMS:
		 nPattern=CGenerator::MT_SAT_CC24_CMS;		
		 break;
	case CPS:
		 nPattern=CGenerator::MT_SAT_CC24_CPS;		
		 break;
	case SKIN:
		 nPattern=CGenerator::MT_SAT_CC24_SKIN;
         break;
	case AXIS:
		 nPattern=CGenerator::MT_SAT_CC24_AXIS;
         break;
	case CCSG:
		 nPattern=CGenerator::MT_SAT_CC24_CCSG;		
         break;
	default:
		 nPattern=CGenerator::MT_SAT_CC24_CCSG;		
         ccSize = GetConfig()->GetCColorsSize();
		 break;
	}
	if ( ! bPrimaryOnly && RefuseEmptyUserSweep ( ccSize ) )
		return FALSE;
	
	CGenerator::MeasureType	SaturationType [ 7 ] =
							{
								CGenerator::MT_SAT_RED,
								CGenerator::MT_SAT_GREEN,
								CGenerator::MT_SAT_BLUE,
								CGenerator::MT_SAT_YELLOW,
								CGenerator::MT_SAT_CYAN,
								CGenerator::MT_SAT_MAGENTA,
								nPattern
							};

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

    measuredColor.SetSize(size*6+(ccSize));
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size*6+(ccSize));

	if(pGenerator->Init(size*(bPrimaryOnly?3:6) + ccSize) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_ALL, ccSize ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);
	if(pGenerator->GetName() == str&&( (GetConfig()->m_CCMode==USER && ccSize > 100) ))
	{		
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		strMsg.Append(" not a supported DVD sequence.");
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}


	// Generate saturations for all colors
	GenerateSaturationColors (GetColorReference(), &GenColors[0], size, true, false, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());			// Red
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 1 ], size, false, true, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Green
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 2 ], size, false, false, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Blue
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 3 ], size, true, true, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Yellow
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 4 ], size, false, true, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Cyan
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 5 ], size, true, false, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Magenta

	if (!GenerateCC24Colors (GetColorReference(), & GenColors [ size * 6 ], GetConfig()->m_CCMode, GetConfig()->m_GammaOffsetType, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())) //color checker
	{		
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	for (i=0;i<MAX_USER_CC_PATCH_SIZE;i++)
	m_cc24SatMeasureArray[i] = noDataColor;

	m_binMeasure = TRUE;
	for ( j = 0 ; j < ( bPrimaryOnly ? 3 : 7 ) ; j ++ )
	{
		// The color checker's leg: from here the live array is this run's
		// (Measure.h). The saturation legs before it leave it as wiped above.
		if ( j == 6 )
			m_bCCSweepLive = TRUE;
		m_currentIndex = 0;
		// The CIE chart: from here this leg's series shows this run's readings
		// only (SweepShownRule.h; SAT_RED + hue follows SatArray's order).
		m_sweepShown.BeginSeries ( j < 6 ? SweepShownRule::SAT_RED + j : (int) SweepShownRule::CC24 );
		if (j>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;
		if (!j && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		for ( i = 0 ; i < ( j == 6 ? ccSize : size ) ; i ++ )
		{
			if (bPrimaryOnly)
			{
				if (j < 3)
					UpdateViews(pDoc, j+5);
				else
					UpdateViews(pDoc, 11);
			}
			else
			{
				if (j < 6)
					UpdateViews(pDoc, j+5);
				else
					UpdateViews(pDoc, 11);
			}

			if( pGenerator->DisplayRGBColor(GenColors[(j*size)+i],SaturationType[j],(j == 6 ? i:100*i/(size - 1)),!bRetry,(j>0)) )
			{
				UpdateTstWnd(pDoc, i);
				bEscape = WaitForDynamicIris (FALSE, pDoc);
				bRetry = FALSE;

				if ( ! bEscape )
				{
					if ( bUseLuxValues )
						StartLuxMeasure ();

					measuredColor[(j*size)+i] = PumpedRead(asyncMeasure, pSensor, GenColors[(j*size)+i], displaymode);
					// The color checker's slot for this patch: MCD permutes it, as in the
					// commit below and MeasureCC24SatScale.
					int ccSlot = CC24MCDSlot ( GetConfig()->m_CCMode, i );
					kept.Note ( (j*size)+i, FailedReadingRule::KeepPassedReading ( measuredColor[(j*size)+i], PreviousReading ( j < 6 ? SatSlotReading ( j, i )
						: CC24MasterSlotReading ( ccSlot ) ), pSensor->IsMeasureValid() != FALSE ) );
					if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size)
						m_redSatMeasureArray[i] = measuredColor[j*size+i];
					if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<2*size&&(i+j*size)>=size)
						m_greenSatMeasureArray[i] = measuredColor[j*size+i];
					if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<3*size&&(i+j*size)>=2*size)
						m_blueSatMeasureArray[i] = measuredColor[j*size+i];
					if (!bPrimaryOnly)
					{
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<4*size&&(i+j*size)>=3*size)
							m_yellowSatMeasureArray[i] = measuredColor[j*size+i];
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<5*size&&(i+j*size)>=4*size)
							m_cyanSatMeasureArray[i] = measuredColor[j*size+i];
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<6*size&&(i+j*size)>=5*size)
							m_magentaSatMeasureArray[i] = measuredColor[j*size+i];
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)>=6*size)
							{ m_cc24SatMeasureArray[ccSlot] = measuredColor[j*size+i]; if ( ! kept.IsKept ( j*size+i ) ) StampCCProvenance ( m_cc24SatMeasureArray[ccSlot], ccSlot ); }
					} else
					{
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)>=3*size)
							{ m_cc24SatMeasureArray[ccSlot] = measuredColor[j*size+i]; if ( ! kept.IsKept ( j*size+i ) ) StampCCProvenance ( m_cc24SatMeasureArray[ccSlot], ccSlot ); }
					}
					if ( ! kept.IsKept ( j*size+i ) )	// the slot written live above
						m_sweepShown.NoteWritten ( j < 6 ? SweepShownRule::SAT_RED + j : (int) SweepShownRule::CC24, j < 6 ? i : ccSlot );
					if ( bUseLuxValues )
					{
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 measuredLux[(j*size)+i] = dLuxValue;
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					}
				}

				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}
				if ( m_bAbortSweep ) bEscape = TRUE;

				if ( bEscape )
				{
					pSensor->Release();
					pGenerator->Release(size - i - 1);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return FALSE;
				}

				if(!pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						pSensor->Release();
						pGenerator->Release();
						return FALSE;
					}
					if(result == IDRETRY)
					{
						i--;
						bRetry = TRUE;
					}
				}
				else
				{
					previousColor = lastColor;			
					lastColor = measuredColor[(j*size)+i];

					if(i != 0)
					{
						if (!pGenerator->HasPatternChanged(SaturationType[j],previousColor,lastColor))
						{
							i--;
							bPatternRetry = TRUE;
						}
					}
				}
			}
			else
			{
				pSensor->Release();
				pGenerator->Release();
				return FALSE;
			}
		}
		// Generator init to change pattern series if necessary
		if (j < ( bPrimaryOnly ? 3 : 6 ) - 1)
		{
			if ( !pGenerator->ChangePatternSeries())
			{
				pSensor->Release();
				pGenerator->Release();
				return FALSE;
			}
		}

	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	// One pass: a kept slot is not written, not stamped, not reset
	// (FailedReadingRule.h).
	for ( i = 0 ; i < size ; i ++ )
		for ( int h = 0 ; h < ( bPrimaryOnly ? 3 : 6 ) ; h ++ )
		{
			const int b = h*size + i;
			if ( kept.IsKept ( b ) )
				continue;
			SatArray ( h ) [ i ] = measuredColor[b];
			if ( bUseLuxValues )
				SatArray ( h ) [ i ].SetLuxValue ( measuredLux[b] );
			else
				SatArray ( h ) [ i ].ResetLuxValue ();
		}
	// The color checker, by slot (CC24MCDSlot); provenance outside MCD only, as
	// before.
	for ( i = 0 ; i < ccSize && ! bPrimaryOnly ; i ++ )
	{
		const int b = 6*size + i;
		if ( kept.IsKept ( b ) )
			continue;
		const int slot = CC24MCDSlot ( GetConfig()->m_CCMode, i );
		m_cc24SatMeasureArray[slot] = measuredColor[b];
		if ( GetConfig()->m_CCMode != MCD )
			StampCCProvenance ( m_cc24SatMeasureArray[slot], slot );
		if ( bUseLuxValues )
			m_cc24SatMeasureArray[slot].SetLuxValue ( measuredLux[b] );
		else
			m_cc24SatMeasureArray[slot].ResetLuxValue ();
	}

	GetConfig()->m_isSettling = doSettling;
	int iCC=GetConfig()->m_CCMode;
	// The color checker's band only when this sweep read it: with bPrimaryOnly
	// the live band holds only the sweep-start wipe, which is not data.
	if ( ! bPrimaryOnly )
	{
		// The active set's band of the master (CC24MasterBandBase / Size).
		const int base = CC24MasterBandBase ( iCC ), n = CC24MasterBandSize ( iCC );
		for ( int i = 0; i < n; i++ )
			if ( i >= ccSize || ! kept.IsKept ( 6*size + CC24MCDIter ( iCC, i ) ) )	// a kept slot: the master holds it
				m_cc24SatMeasureArray_master[base + i] = m_cc24SatMeasureArray[i];
	}

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 11);
	m_isModified=TRUE;
	m_CCStr=GetCCStr();
	return TRUE;
}

BOOL CMeasure::MeasurePrimarySecondarySaturationScales(CSensor *pSensor, CGenerator *pGenerator, BOOL bPrimaryOnly, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "PrimSecSaturations");
	if (!_sweepGuard.Owned()) return FALSE;
	int			i, j;
	MSG			Msg;
	BOOL		bEscape;
	BOOL		bPatternRetry = FALSE;
	BOOL		bRetry = FALSE;
	int			size = GetSaturationSize ();
	CString		strMsg, Title;
	ColorRGBDisplay	GenColors [ 6 * 256 ];

	double		dLuxValue;
	
	CGenerator::MeasureType	SaturationType [ 6 ] =
							{
								CGenerator::MT_SAT_RED,
								CGenerator::MT_SAT_GREEN,
								CGenerator::MT_SAT_BLUE,
								CGenerator::MT_SAT_YELLOW,
								CGenerator::MT_SAT_CYAN,
								CGenerator::MT_SAT_MAGENTA
							};

	CArray<CColor,int> measuredColor;

	BOOL	bUseLuxValues = TRUE;
	CArray<double,int> measuredLux;

	measuredColor.SetSize(size*6);
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( measuredColor.GetSize() );
	measuredLux.SetSize(size*6);

	if(pGenerator->Init(size*(bPrimaryOnly?3:6)) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pGenerator->CanDisplayScale ( CGenerator::MT_SAT_ALL, size ) != TRUE)
	{
		pGenerator->Release();
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);


	// Generate saturations for all colors
	GenerateSaturationColors (GetColorReference(), GenColors, size, true, false, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());				// Red
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 1 ], size, false, true, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Green
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 2 ], size, false, false, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Blue
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 3 ], size, true, true, false, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Yellow
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 4 ], size, false, true, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Cyan
	GenerateSaturationColors (GetColorReference(), & GenColors [ size * 5 ], size, true, false, true, GetConfig()->m_GammaOffsetType, m_activeSatLevel, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());	// Magenta

	m_binMeasure = TRUE;
	for ( j = 0 ; j < ( bPrimaryOnly ? 3 : 6 ) ; j ++ )
	{
		m_currentIndex = 0;
		// The CIE chart: from here this leg's series shows this run's readings
		// only (SweepShownRule.h; SAT_RED + hue follows SatArray's order).
		m_sweepShown.BeginSeries ( SweepShownRule::SAT_RED + j );
		for ( i = 0 ; i < size  ; i ++ )
		{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

			UpdateViews(pDoc, j+5);
			if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
				UpdateTstWnd(pDoc, -1);

			if( pGenerator->DisplayRGBColor(GenColors[(j*size)+i],SaturationType[j],100*i/(size - 1),!bRetry,(j>0)) )
			{
				UpdateTstWnd(pDoc, i);
				bEscape = WaitForDynamicIris (FALSE, pDoc);
				bRetry = FALSE;

				if ( ! bEscape )
				{
					if ( bUseLuxValues )
						StartLuxMeasure ();

					measuredColor[(j*size)+i] = PumpedRead(asyncMeasure, pSensor, GenColors[(j*size)+i], displaymode);
					kept.Note ( (j*size)+i, FailedReadingRule::KeepPassedReading ( measuredColor[(j*size)+i], PreviousReading ( SatSlotReading ( j, i ) ), pSensor->IsMeasureValid() != FALSE ) );
					if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size)
						m_redSatMeasureArray[i] = measuredColor[i];
					if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size*2&&(i+j*size)>=size)
						m_greenSatMeasureArray[i] = measuredColor[size+i];
					if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size*3&&(i+j*size)>=2*size)
						m_blueSatMeasureArray[i] = measuredColor[2*size+i];
					if (!bPrimaryOnly)
					{
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size*4&&(i+j*size)>=3*size)
							m_yellowSatMeasureArray[i] = measuredColor[3*size+i];
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size*5&&(i+j*size)>=4*size)
							m_cyanSatMeasureArray[i] = measuredColor[4*size+i];
						if ( ! kept.IsKept ( j*size+i ) && (i+j*size)<size*6&&(i+j*size)>=5*size)
							m_magentaSatMeasureArray[i] = measuredColor[5*size+i];
					}
					if ( ! kept.IsKept ( j*size+i ) )	// the slot written live above
						m_sweepShown.NoteWritten ( SweepShownRule::SAT_RED + j, i );
					
					if ( bUseLuxValues )
					{
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 measuredLux[(j*size)+i] = dLuxValue;
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					}
				}

				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}
				if ( m_bAbortSweep ) bEscape = TRUE;

				if ( bEscape )
				{
					pSensor->Release();
					pGenerator->Release(size - i - 1);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return FALSE;
				}

				if(!pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						pSensor->Release();
						pGenerator->Release();
						return FALSE;
					}
					if(result == IDRETRY)
					{
						i--;
						bRetry = TRUE;
					}
				}
				else
				{
					previousColor = lastColor;			
					lastColor = measuredColor[(j*size)+i];
		
					if(i != 0)
					{
						if (!pGenerator->HasPatternChanged(SaturationType[j],previousColor,lastColor))
						{
							i--;
							bPatternRetry = TRUE;
						}
					}
				}
			}
			else
			{
				pSensor->Release();
				pGenerator->Release();
				return FALSE;
			}
		}
		// Generator init to change pattern series if necessary
		if (j < ( bPrimaryOnly ? 3 : 6 ) - 1)
		{
			if ( !pGenerator->ChangePatternSeries())
			{
				pSensor->Release();
				pGenerator->Release();
				return FALSE;
			}
		}

	}

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	// One pass: a kept slot is not written, not stamped, not reset
	// (FailedReadingRule.h).
	for ( i = 0 ; i < size ; i ++ )
		for ( int h = 0 ; h < ( bPrimaryOnly ? 3 : 6 ) ; h ++ )
		{
			const int b = h*size + i;
			if ( kept.IsKept ( b ) )
				continue;
			SatArray ( h ) [ i ] = measuredColor[b];
			if ( bUseLuxValues )
				SatArray ( h ) [ i ].SetLuxValue ( measuredLux[b] );
			else
				SatArray ( h ) [ i ].ResetLuxValue ();
		}
	GetConfig()->m_isSettling = doSettling;

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 10);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasurePrimaries(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "Primaries");
	if (!_sweepGuard.Owned()) return FALSE;
	int		i;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	CColor	measuredColor[5];
	CString	strMsg, Title;
	double	dLuxValue;

	BOOL	bUseLuxValues = TRUE;
	double	measuredLux[5];
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( 5 );

	if(pGenerator->Init(3 + GetConfig () -> m_BWColorsToAdd) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);

	if(pGenerator->GetName() == str&&GetConfig()->m_colorStandard == HDTVb)
	{		
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		strMsg.Append(" not a supported DVD sequence.");
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}


	// The secondaries sweep's patch list, less C/M/Y: R, G, B, white, black.
	ColorRGBDisplay	AllColors [ 8 ];
	BuildPrimarySecondaryColors ( pGenerator, AllColors );
	ColorRGBDisplay	GenColors [ 5 ] = { AllColors[0], AllColors[1], AllColors[2], AllColors[6], AllColors[7] };

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	for ( i = 0; i < ( 3 + GetConfig () -> m_BWColorsToAdd ) ; i ++ )
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

//		if (i<3)
//			m_currentIndex = i;
//		else
//			m_currentIndex = i;

		UpdateViews(pDoc, 1);
		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_PRIMARY, i) )
		{
			UpdateTstWnd(pDoc, i<3?i:i+3);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( i < 3 ? m_primariesArray[i] : i == 3 ? MeasuredPrimeWhite () : m_OnOffBlack ), pSensor->IsMeasureValid() != FALSE ) );
				if (i < 3 && ! kept.IsKept ( i ))	// the live array: a passed reading only
					m_primariesArray[i] = measuredColor[i];
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if (!pGenerator->HasPatternChanged(CGenerator::MT_PRIMARY,previousColor,lastColor))
				{
					i--;
					bPatternRetry = TRUE;
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}

	for(int i=0;i<3;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_primariesArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_primariesArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_primariesArray[i].ResetLuxValue ();
	}

	// The fields derived from a slot come only from a slot that passed: a kept
	// white or black is skipped, its "measured" flag untouched (FailedReadingRule.h).
	const bool bWhiteKept = GetConfig () -> m_BWColorsToAdd > 0 && kept.IsKept ( 3 );
	if ( ! bWhiteKept && GetConfig () -> m_BWColorsToAdd > 0 )
	{
		m_PrimeWhite = measuredColor[3];                
		if ( bUseLuxValues )
			m_PrimeWhite.SetLuxValue ( measuredLux[3] );
		else
			m_PrimeWhite.ResetLuxValue ();
	}
	else if ( ! bWhiteKept )
	{
		m_PrimeWhite=noDataColor;
	}
	// covers both branches: a measured white is valid, noDataColor is not
	if ( ! bWhiteKept )
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid();

	if ( GetConfig () -> m_BWColorsToAdd > 1 && ! kept.IsKept ( 4 ) )
	{
		if (m_bOverRideBlack)
			m_OnOffBlack = m_userBlack;
		else
			m_OnOffBlack = measuredColor[4];                
		if ( bUseLuxValues )
			m_OnOffBlack.SetLuxValue ( measuredLux[4] );
		else
			m_OnOffBlack.ResetLuxValue ();
	}
	else
	{
//		m_OnOffBlack=noDataColor;
	}
	GetConfig()->m_isSettling = doSettling;

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 1);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureSecondaries(CSensor *pSensor, CGenerator *pGenerator, CDataSetDoc *pDoc)
{
	SweepActiveGuard _sweepGuard(this, "Secondaries");
	if (!_sweepGuard.Owned()) return FALSE;
	int		i;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	CColor	measuredColor[8];
	CString	strMsg, Title;
	double	dLuxValue;

	BOOL	bUseLuxValues = TRUE;
	double	measuredLux[8];
	// The slots this sweep keeps (FailedReadingRule.h), for the lux they keep.
	FailedReadingRule::KeptSlots kept ( 8 );

	if(pGenerator->Init(6+GetConfig()->m_BWColorsToAdd) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);
	ColorRGBDisplay	GenColors [ 8 ];
	BuildPrimarySecondaryColors ( pGenerator, GenColors );

	m_binMeasure = TRUE;
	m_currentIndex = 0;
	for ( i = 0; i < ( 6 + GetConfig () -> m_BWColorsToAdd ); i ++ )
	{
		if (i>0)
			GetConfig()->m_isSettling=FALSE;
		else
			doSettling = GetConfig()->m_isSettling;

		UpdateViews(pDoc, 1);
		if (!i && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
			UpdateTstWnd(pDoc, -1);

		if( pGenerator->DisplayRGBColor(GenColors[i],CGenerator::MT_SECONDARY, i) )
		{
			UpdateTstWnd(pDoc, i);
			bEscape = WaitForDynamicIris (FALSE, pDoc);
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measuredColor[i] = PumpedRead(asyncMeasure, pSensor, GenColors[i], displaymode);
				kept.Note ( i, FailedReadingRule::KeepPassedReading ( measuredColor[i], PreviousReading ( i < 3 ? m_primariesArray[i] : i < 6 ? m_secondariesArray[i-3] : i == 6 ? MeasuredPrimeWhite () : m_OnOffBlack ), pSensor->IsMeasureValid() != FALSE ) );
				
				if (i<3 && ! kept.IsKept ( i ))	// the live array: a passed reading only
					m_primariesArray[i] = measuredColor[i];
				if (i>=3&&i<6 && ! kept.IsKept ( i ))
					m_secondariesArray[i-3] = measuredColor[i];
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[i] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				previousColor = lastColor;			
				lastColor = measuredColor[i];
	
				if (!pGenerator->HasPatternChanged(CGenerator::MT_SECONDARY,previousColor,lastColor))
				{
					i--;
					bPatternRetry = TRUE;
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}
	for(int i=0;i<3;i++)
	{
		if ( kept.IsKept ( i ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_primariesArray[i] = measuredColor[i];
		if ( bUseLuxValues )
			m_primariesArray[i].SetLuxValue ( measuredLux[i] );
		else
			m_primariesArray[i].ResetLuxValue ();
	}

	for(int i=0;i<3;i++)
	{
		if ( kept.IsKept ( i+3 ) )
			continue;	// a kept slot is not written (FailedReadingRule.h)
		m_secondariesArray[i] = measuredColor[i+3];
		if ( bUseLuxValues )
			m_secondariesArray[i].SetLuxValue ( measuredLux[i+3] );
		else
			m_secondariesArray[i].ResetLuxValue ();
	}

	// The fields derived from a slot come only from a slot that passed: a kept
	// white or black is skipped, its "measured" flag untouched (FailedReadingRule.h).
	const bool bWhiteKept = GetConfig () -> m_BWColorsToAdd > 0 && kept.IsKept ( 6 );
	if ( ! bWhiteKept && GetConfig () -> m_BWColorsToAdd > 0 )
	{
		m_PrimeWhite = measuredColor[6];                
		if ( bUseLuxValues )
			m_PrimeWhite.SetLuxValue ( measuredLux[6] );
		else
			m_PrimeWhite.ResetLuxValue ();
	}
	else if ( ! bWhiteKept )
	{
		m_PrimeWhite=noDataColor;
	}
	// covers both branches: a measured white is valid, noDataColor is not
	if ( ! bWhiteKept )
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid();

	if ( GetConfig () -> m_BWColorsToAdd > 1 && ! kept.IsKept ( 7 ) )
	{
		if (m_bOverRideBlack)
			m_OnOffBlack = m_userBlack;
		else
			m_OnOffBlack = measuredColor[7];
		if ( bUseLuxValues )
			m_OnOffBlack.SetLuxValue ( measuredLux[7] );
		else
			m_OnOffBlack.ResetLuxValue ();
	}
	else
	{
//		m_OnOffBlack=noDataColor;
	}
	GetConfig()->m_isSettling = doSettling;

	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	m_binMeasure = FALSE;
	UpdateViews(pDoc, 1);
	m_isModified=TRUE;
	return TRUE;
}

BOOL CMeasure::MeasureContrast(CSensor *pSensor, CGenerator *pGenerator)
{
	SweepActiveGuard _sweepGuard(this, "Contrast");
	if (!_sweepGuard.Owned()) return FALSE;
	int		i;
	MSG		Msg;
	BOOL	bEscape;
	BOOL	bPatternRetry = FALSE;
	BOOL	bRetry = FALSE;
	CString	strMsg, Title;
	double	dLuxValue;

	BOOL	bUseLuxValues = TRUE;
	double	measuredLux[4];

	
	if(pGenerator->Init(4, TRUE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		if (pGenerator->m_initShowedError) return FALSE;
		strMsg.LoadString ( IDS_ERRINITGENERATOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		return FALSE;
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
		pGenerator->Release();
		return FALSE;
	}
	CAsyncMeasurer asyncMeasure;
	asyncMeasure.Start(pSensor);

	double BlackIRELevel=0.0;	
	double WhiteIRELevel=100.0;	
	double NearBlackIRELevel=10.0;	
	double NearWhiteIRELevel=90.0;	
	
	CColor measure;
	// Measure black for on/off contrast, uses GDI if detached window is selected
	m_binMeasure = TRUE;
	m_currentIndex = 0;

	doSettling = GetConfig()->m_isSettling;
	if (GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
	{
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.ShowWindow(SW_HIDE);
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> EnableWindow ( FALSE );
	}

	if (!CheckBlackOverride())
	{
		for ( i = 0; i < 1 ; i ++ )
		{
			if( pGenerator->DisplayGray(BlackIRELevel,CGenerator::MT_CONTRAST,!bRetry ) )
			{
				bEscape = WaitForDynamicIris (FALSE);
				bRetry = FALSE;

				if ( ! bEscape )
				{
					if ( bUseLuxValues )
						StartLuxMeasure ();

						measure = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(BlackIRELevel));
				
					if ( bUseLuxValues )
					{
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 measuredLux[0] = dLuxValue;
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					}
				}

				if ( bUseLuxValues && ! bEscape )
				{
					int		nNbLoops = 0;
					BOOL	bContinue;
				
					// Measuring black: ask and reask luxmeter value until it stabilizes
					do
					{
						bContinue = FALSE;
						nNbLoops ++;
					
						StartLuxMeasure ();
					
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 if ( dLuxValue < measuredLux[0] )
								 {
									measuredLux[0] = dLuxValue;
									bContinue = TRUE;
								 }
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					} while ( bContinue && nNbLoops < 10 );
				}

				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}
				if ( m_bAbortSweep ) bEscape = TRUE;

				if ( bEscape )
				{
					pSensor->Release();
					pGenerator->Release();
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return FALSE;
				}

				if(!pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						pSensor->Release();
						pGenerator->Release();
						return FALSE;
					}
					if(result == IDRETRY)
					{
						i--;
						bRetry = TRUE;
					}
				}
				else
				{
						m_OnOffBlack = measure;
				}
			}
			else
			{
				pSensor->Release();
				pGenerator->Release();
				return FALSE;
			}
		}
		GetConfig()->m_isSettling = FALSE;
	} else
		m_OnOffBlack = m_userBlack;

	// Measure white for on/off contrast
	for ( i = 0; i < 1 ; i ++ )
	{
		if( pGenerator->DisplayGray(WhiteIRELevel,CGenerator::MT_CONTRAST,!bRetry ))
		{
			bEscape = WaitForDynamicIris ();
			bRetry = FALSE;

			if ( ! bEscape )
			{
				if ( bUseLuxValues )
					StartLuxMeasure ();

				measure = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(WhiteIRELevel));
				
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[1] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}
			}

			while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
			{
				if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
					bEscape = TRUE;
			}
			if ( m_bAbortSweep ) bEscape = TRUE;

			if ( bEscape )
			{
				pSensor->Release();
				pGenerator->Release();
				strMsg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
				return FALSE;
			}

			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				if(result == IDABORT)
				{
					pSensor->Release();
					pGenerator->Release();
					return FALSE;
				}
				if(result == IDRETRY)
				{
					i--;
					bRetry = TRUE;
				}
			}
			else
			{
				lastColor = measure;
	
				if (!pGenerator->HasPatternChanged(CGenerator::MT_CONTRAST,m_OnOffBlack,lastColor))
				{
					i--;
					bPatternRetry = TRUE;
				}
				else
				{
					m_OnOffWhite = measure;
					m_bOnOffWhiteMeasured = m_OnOffWhite.isValid();

					if ( bUseLuxValues )
					{
						m_OnOffBlack.SetLuxValue ( measuredLux[0] );
						m_OnOffWhite.SetLuxValue ( measuredLux[1] );
					}
					else
					{
						m_OnOffBlack.ResetLuxValue ();
						m_OnOffWhite.ResetLuxValue ();
					}
				}
			}
		}
		else
		{
			pSensor->Release();
			pGenerator->Release();
			return FALSE;
		}
	}
	GetConfig()->m_isSettling = FALSE;
		
	if(pGenerator->CanDisplayAnsiBWRects())
	{
		// Measure a color for ansi contrast (black or white, don't know)
		for ( i = 0; i < 1 ; i ++ )
		{
			if( pGenerator->DisplayAnsiBWRects(FALSE) )
			{
				bEscape = WaitForDynamicIris ();

				if ( ! bEscape )
				{
					if ( bUseLuxValues )
						StartLuxMeasure ();
						measure = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(NearBlackIRELevel));	// Assume Black
					
					if ( bUseLuxValues )
					{
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 measuredLux[2] = dLuxValue;
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					}
				}

				if ( bUseLuxValues && ! bEscape )
				{
					int		nNbLoops = 0;
					BOOL	bContinue;
					
					// Measuring black: ask and reask luxmeter value until it stabilizes
					do
					{
						bContinue = FALSE;
						nNbLoops ++;
						
						StartLuxMeasure ();
						
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 if ( dLuxValue < measuredLux[2] )
								 {
									measuredLux[2] = dLuxValue;
									bContinue = TRUE;
								 }
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					} while ( bContinue && nNbLoops < 10 );
				}

				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}
				if ( m_bAbortSweep ) bEscape = TRUE;

				if ( bEscape )
				{
					pSensor->Release();
					pGenerator->Release();
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return FALSE;
				}

				if(!pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
						if(result == IDABORT)
						{
							pSensor->Release();
							pGenerator->Release();
							return FALSE;
						}
						if(result == IDRETRY)
							i--;
				}
				else
				{
					m_AnsiBlack = measure;
				}
			}
			else
			{
				pSensor->Release();
				pGenerator->Release();

				return FALSE;
			}
		}
		
		// Measure the other color for ansi contrast (black or white, don't know)
		for ( i = 0; i < 1 ; i ++ )
		{
			if( pGenerator->DisplayAnsiBWRects(TRUE) )
			{
				bEscape = WaitForDynamicIris ();

				if ( bUseLuxValues )
					StartLuxMeasure ();

				measure = PumpedRead(asyncMeasure, pSensor, ColorRGBDisplay(NearWhiteIRELevel));	// Assume White
				
				pGenerator->DisplayGray(0, CGenerator::MT_NEARBLACK, FALSE); //flush ccast

				bEscape = FALSE;
			
				if ( bUseLuxValues )
				{
					switch ( GetLuxMeasure ( & dLuxValue ) )
					{
						case LUX_NOMEASURE:
							 bUseLuxValues = FALSE;
							 break;

						case LUX_OK:
							 measuredLux[3] = dLuxValue;
							 break;

						case LUX_CANCELED:
							 bEscape = TRUE;
							 break;
					}
				}

				if ( bUseLuxValues && ! bEscape )
				{
					int		nNbLoops = 0;
					BOOL	bContinue;
					
					// Measuring black: ask and reask luxmeter value until it stabilizes
					do
					{
						bContinue = FALSE;
						nNbLoops ++;
						
						StartLuxMeasure ();
						
						switch ( GetLuxMeasure ( & dLuxValue ) )
						{
							case LUX_NOMEASURE:
								 bUseLuxValues = FALSE;
								 break;

							case LUX_OK:
								 if ( dLuxValue < measuredLux[3] )
								 {
									measuredLux[3] = dLuxValue;
									bContinue = TRUE;
								 }
								 break;

							case LUX_CANCELED:
								 bEscape = TRUE;
								 break;
						}
					} while ( bContinue && nNbLoops < 10 );
				}

				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}
				if ( m_bAbortSweep ) bEscape = TRUE;

				if ( bEscape )
				{
					pSensor->Release();
					pGenerator->Release();
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return FALSE;
				}

				if(!pSensor->IsMeasureValid())
				{
				Title.LoadString ( IDS_ERROR );
				strMsg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(strMsg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						pSensor->Release();
						pGenerator->Release();
						return FALSE;
					}
					if(result == IDRETRY)
						i--;
				}
				else
				{
					m_AnsiWhite = measure;

					if ( bUseLuxValues )
					{
						m_AnsiBlack.SetLuxValue ( measuredLux[2] );
						m_AnsiWhite.SetLuxValue ( measuredLux[3] );
					}
					else
					{
						m_AnsiBlack.ResetLuxValue ();
						m_AnsiWhite.ResetLuxValue ();
					}
				}
			}
			else
			{
				pSensor->Release();
				pGenerator->Release();
				return FALSE;
			}
		}

		if ( m_AnsiBlack.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter) > m_AnsiWhite.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter) )
		{
			// Exchange colors
			measure = m_AnsiBlack;
			m_AnsiBlack = m_AnsiWhite;
			m_AnsiWhite = measure;
		}
	}
	
	pSensor->Release();
	pGenerator->Release();

	if (bPatternRetry)
		AfxMessageBox(pGenerator->GetRetryMessage(), MB_OK | MB_ICONWARNING);

	if (GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) == DISPLAY_GDI_Hide)
	{
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.ShowWindow(SW_SHOW);
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> EnableWindow ( TRUE );
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetForegroundWindow();
	}

	GetConfig()->m_isSettling = doSettling;
	m_binMeasure = FALSE;
	m_isModified=TRUE;
	return TRUE;
}

double CMeasure::GetOnOffContrast ()
{
	double	black = m_OnOffBlack.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter);
	double	white = m_OnOffWhite.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter);
	
	// No measured light is the sensor floor's placeholder, not a black level:
	// against a white that has light, report it as the zero it stands for
	// (-1, printed as Infinite). With no measured white there is no ratio.
	if ( HasMeasuredLight ( black ) && white > black )
		return ( white / black );
	else
		if ( black >= 0.0 && !HasMeasuredLight ( black ) && HasMeasuredLight ( white ) )
			return -1.0;
		else
			return -2.0;
}

double CMeasure::GetAnsiContrast ()
{
	double	black = m_AnsiBlack.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter);
	double	white = m_AnsiWhite.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter);
	
	// Same contract as GetOnOffContrast.
	if ( HasMeasuredLight ( black ) && white > black )
		return ( white / black );
	else
		if ( black >= 0.0 && !HasMeasuredLight ( black ) && HasMeasuredLight ( white ) )
			return -1.0;
		else
			return -2.0;
}

double CMeasure::GetContrastMinLum ()
{
	double	black = m_OnOffBlack.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter);
	if ( black > 0.000001 )
		return black;
	else
		return -1.0;
}

double CMeasure::GetContrastMaxLum ()
{
	double	white = m_OnOffWhite.GetPreferedLuxValue (GetConfig () -> m_bPreferLuxmeter);

	if ( white > 0.000001 )
		return white;
	else
		return -1.0;
}

void CMeasure::DeleteContrast ()
{
	m_AnsiBlack = noDataColor;
	m_AnsiWhite = noDataColor;

	m_isModified=TRUE; 
}

BOOL CMeasure::AddMeasurement(CSensor *pSensor, CGenerator *pGenerator,  CGenerator::MeasureType MT, int isPrimary, int last_minCol, int m_d)
{
	BOOL		bDisplayColor = GetConfig () -> m_bDisplayTestColors;
	BOOL		bOk;
	ColorRGBDisplay	clr;
	CColor		measuredColor;
	CString	Msg, Title;

	if ( bDisplayColor )
	{
		if(pGenerator->Init() != TRUE)
		{
			Title.LoadString ( IDS_ERROR );
			if (pGenerator->m_initShowedError) return FALSE;	// Init already said why
			Msg.LoadString ( IDS_ERRINITGENERATOR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return FALSE;
		}
	}

	if(pSensor->Init(FALSE) != TRUE)
	{
		Title.LoadString ( IDS_ERROR );
		Msg.LoadString ( IDS_ERRINITSENSOR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
		if ( bDisplayColor )
			pGenerator->Release(-99);
		return FALSE;
	}

	if ( bDisplayColor ) 
	{
		// Display test color
		clr = ( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) ->m_wndTestColorWnd.GetTestColor ();
		bOk = pGenerator->DisplayRGBColor(clr, MT);
		if ( bOk )
			WaitForDynamicIris ( TRUE );
	}
	else
	{
        // don't know the color to measure so default value to mid gray...
		clr = ColorRGBDisplay(RGB(128,128,128));
		// Nothing displayed this placeholder: drop any display record so the
		// read can never be stamped as a real patch (WireSetup.h).
		WireDisplayRecord::Invalidate();
		bOk = TRUE;
	}

	if ( bOk )
	{
		// A free measure has no slot to keep (FailedReadingRule.h): Retry reads
		// again, Ignore appends nothing, Abort leaves.
		for ( ;; )
		{
			measuredColor=pSensor->MeasureColor(clr, m_d);
			FailedReadingRule::Answer answer = FailedReadingRule::ANSWER_IGNORE;
			if(!pSensor->IsMeasureValid())
			{
				Title.LoadString ( IDS_ERROR );
				Msg.LoadString ( IDS_ANERROROCCURED );
				int result=GetColorApp()->InMeasureMessageBox(Msg+pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
				answer = ( result == IDABORT ) ? FailedReadingRule::ANSWER_ABORT
					   : ( result == IDRETRY ) ? FailedReadingRule::ANSWER_RETRY : FailedReadingRule::ANSWER_IGNORE;
			}
			FailedReadingRule::FreeMeasureStep step = FailedReadingRule::FreeMeasureOutcome ( pSensor->IsMeasureValid() != FALSE, answer );
			if ( step == FailedReadingRule::FREE_READ_AGAIN )
				continue;
			if ( step == FailedReadingRule::FREE_APPEND_NOTHING )
			{
				pSensor->Release();
				if ( bDisplayColor )
					pGenerator->Release(-99);
				return FALSE;
			}
			break;
		}
	}
	else
	{
		pSensor->Release();
		if ( bDisplayColor )
			pGenerator->Release(-99);
		return FALSE;
	}

	CColor measurement;
	measurement = measuredColor;
	m_measurementsArray.InsertAt(m_measurementsArray.GetSize(),measurement);
	m_isModified=TRUE;	
	FreeMeasurementAppended(isPrimary, last_minCol);

	pSensor->Release();
	if ( bDisplayColor )
		pGenerator->Release(-99);

	return TRUE;
}

// Recalibrates a single stored measurement. When the measurement retains its
// original raw (uncorrected) sensor reading, fullMatrix is applied to that raw
// value directly; otherwise (legacy data recorded before raw-value capture was
// added) fall back to composing deltaMatrix onto the already-corrected value,
// matching this function's previous behavior. deltaMatrix and fullMatrix must
// be equivalent (deltaMatrix = fullMatrix * inverse(previous full matrix)) -
// passing the same matrix for both is fine when there is no meaningful "delta"
// (e.g. a freshly loaded calibration file replacing everything wholesale).
// bComposeLegacy false: the raw-less value embodies an untracked matrix (the sensor
// was on Bodner, which skipped it) - leave it and count it, as the Bodner path does.
static void ReapplyAdjustmentMatrix(CColor& color, const Matrix& deltaMatrix, const Matrix& fullMatrix, bool bComposeLegacy, int& nSkipped)
{
	if ( color.HasRawXYZValue() )
		color.SetXYZValue(ColorXYZ(fullMatrix * color.GetRawXYZValue()));
	else if ( !bComposeLegacy )
	{
		if ( color.isValid() )
			nSkipped++;
	}
	else
		color.applyAdjustmentMatrix(deltaMatrix);
}

// Recalibrates a single stored measurement under Bodner's per-sub-gamut method.
// Requires the raw sensor reading (there is no meaningful delta-compose fallback
// for a per-sub-gamut method); returns false only when the slot actually holds a
// measurement (isValid()) but has no raw value (legacy data). Slots that were
// simply never measured (still noDataColor) are left alone and don't count as a
// recalibration failure.
static bool ReapplyBodnerMatrix(CColor& color, const Matrix rawInv[3], const bool rawOk[3], const Matrix calMatrix[3])
{
	if ( !color.isValid() )
		return true;

	if ( !color.HasRawXYZValue() )
		return false;

	color.SetXYZValue(SelectAndApplyBodnerMatrixInv(color.GetRawXYZValue(), rawInv, rawOk, calMatrix));
	return true;
}

// Two slots holding one raw-less reading: a grayscale run copies its black and
// white into the on/off contrast slots, and a version <= 8 file seeds the prime
// white from the on/off one. Both copies are recomputed, but the reading is
// counted once. Bit-identical XYZ with no raw on either side: two separate meter
// readings never agree to the last bit, and both copies take the same transform
// in every walk, so they stay identical. (Two all-zero blacks would match too;
// a zero is not stranded under any matrix, so the count stays true.)
static bool SameRawlessReading ( const CColor & a, const CColor & b )
{
	if ( ! a.isValid() || ! b.isValid() || a.HasRawXYZValue() || b.HasRawXYZValue() )
		return false;
	ColorXYZ va = a.GetXYZValue(), vb = b.GetXYZValue();
	return va[0] == vb[0] && va[1] == vb[1] && va[2] == vb[2];
}

// Which copies of the mirrored readings a walk counts (both are recomputed):
// - color checker: the array GetCC24Sat serves - the live array for a pre-3.3.0
//   file (m_bpreV10, no per-set master), else the master; the live array is
//   then a working copy of one master band.
// - saturation: the live m_*SatMeasureArray sweeps; m_satLevelStore's entry for
//   the active level is their mirror (StoreActiveSatLevel). Every other level
//   is counted from the store.
// - on/off black and white, prime white: unless they hold the same raw-less
//   reading as the slot they were copied from (SameRawlessReading).
// - the top gray slot and the on/off black are not walked at all while they
//   hold the constructor's placeholder (IsRawlessPlaceholder).
int CMeasure::ApplySensorAdjustmentMatrix(const Matrix& deltaMatrix, const Matrix& fullMatrix, bool bComposeLegacy)
{
	int nSkipped = 0;
	int nMirror = 0;	// skips in a copy whose reading is counted elsewhere
	const int nGray = m_grayMeasureArray.GetSize();
	// Taken before the walk: a composed placeholder would lose its signature.
	const bool bGrayTopPlaceholder = nGray > 0 && IsRawlessPlaceholder ( m_grayMeasureArray[nGray-1], false );
	const bool bBlackPlaceholder = IsRawlessPlaceholder ( m_OnOffBlack, true );
	const bool bBlackCopy = nGray > 0 && SameRawlessReading ( m_OnOffBlack, m_grayMeasureArray[0] );
	const bool bOnOffWhiteCopy = nGray > 0 && SameRawlessReading ( m_OnOffWhite, m_grayMeasureArray[nGray-1] );
	const bool bPrimeWhiteCopy = SameRawlessReading ( m_PrimeWhite, m_OnOffWhite )
		|| ( nGray > 0 && SameRawlessReading ( m_PrimeWhite, m_grayMeasureArray[nGray-1] ) );
	for(int i=0;i<nGray;i++)  // Preserve sensor values
	{
				if (!i && m_bOverRideBlack)
					m_grayMeasureArray[i] = m_userBlack;
				else if ( i == nGray-1 && bGrayTopPlaceholder )
					;	// the constructor's placeholder, not a reading
				else
					ReapplyAdjustmentMatrix(m_grayMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}

	for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_nearBlackMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_nearWhiteMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_nearWhiteMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_redSatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_redSatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_greenSatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_greenSatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_blueSatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_blueSatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_yellowSatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_yellowSatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_cyanSatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_cyanSatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<m_magentaSatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_magentaSatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	int & nCountLiveCC = ( m_bpreV10 > 0 ) ? nSkipped : nMirror;
	int & nCountMasterCC = ( m_bpreV10 > 0 ) ? nMirror : nSkipped;
	for(int i=0;i<m_cc24SatMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_cc24SatMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nCountLiveCC);
	}
	for(int i=0;i<m_cc24SatMeasureArray_master.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_cc24SatMeasureArray_master[i], deltaMatrix, fullMatrix, bComposeLegacy, nCountMasterCC);
	}
	for(int i=0;i<m_profileMeasureArray.GetSize();i++)  // Preserve sensor values
	{
		ReapplyAdjustmentMatrix(m_profileMeasureArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<3;i++)
	{
		ReapplyAdjustmentMatrix(m_primariesArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}
	for(int i=0;i<3;i++)
	{
		ReapplyAdjustmentMatrix(m_secondariesArray[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	}

	// The on/off black placeholder is left out like the unmeasured whites below.
	if (!m_bOverRideBlack && !bBlackPlaceholder)
		ReapplyAdjustmentMatrix(m_OnOffBlack, deltaMatrix, fullMatrix, bComposeLegacy, bBlackCopy ? nMirror : nSkipped);

	// An unmeasured white is the constructor's placeholder (nominal D65 at the
	// target luminance), not a reading: neither recalibrate it nor count it as a
	// skipped raw-less reading - counted, it kept nSkipped above 0 on every walk,
	// so a stranded state never re-armed and each walk showed the skip notice.
	if ( m_bOnOffWhiteMeasured )
		ReapplyAdjustmentMatrix(m_OnOffWhite, deltaMatrix, fullMatrix, bComposeLegacy, bOnOffWhiteCopy ? nMirror : nSkipped);

	if ( m_bPrimeWhiteMeasured )
		ReapplyAdjustmentMatrix(m_PrimeWhite, deltaMatrix, fullMatrix, bComposeLegacy, bPrimeWhiteCopy ? nMirror : nSkipped);

	ReapplyAdjustmentMatrix(m_AnsiBlack, deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);

	ReapplyAdjustmentMatrix(m_AnsiWhite, deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);

	// Every measured saturation level, not only the one bound into the six arrays
	// above (the bound level is mirrored there, so both copies are recomputed,
	// and that level is counted from the arrays above).
	const int nActiveSat = FindSatLevelIndex ( m_satLevelStore, m_activeSatLevel );
	for ( size_t s = 0; s < m_satLevelStore.size(); s++ )
		for ( int c = 0; c < 6; c++ )
			for ( size_t i = 0; i < m_satLevelStore[s].sat[c].size(); i++ )
				ReapplyAdjustmentMatrix(m_satLevelStore[s].sat[c][i], deltaMatrix, fullMatrix, bComposeLegacy,
					( (int) s == nActiveSat ) ? nMirror : nSkipped);
	// Every user patch set the USER band is not holding. The active set's readings
	// live in the band, walked above; its own copy is replaced by the next harvest
	// (SyncActiveUserPatchSetFromBand), so it is neither walked nor counted here.
	for ( size_t s = 0; s < m_userPatchSets.size(); s++ )
		if ( (int) s != m_activeUserSet )
			for ( size_t i = 0; i < m_userPatchSets[s].measures.size(); i++ )
				ReapplyAdjustmentMatrix(m_userPatchSets[s].measures[i], deltaMatrix, fullMatrix, bComposeLegacy, nSkipped);
	// The walk rewrote every profile cube entry: honor the m_profileGeneration
	// contract (Measure.h), or Color3DView keeps the gamut volume and coverage it
	// cached for the cube as it was before the recalibration.
	if ( m_profileMeasureArray.GetSize() > 0 )
		m_profileGeneration++;
	return nSkipped;
}

int CMeasure::ApplySensorBodnerRecalibration(const Matrix rawMatrix[3], const Matrix calMatrix[3])
{
	int nSkipped = 0;
	// The sub-gamut inverses are invariant across the whole sweep - compute
	// them once instead of per measurement (Gauss-Jordan per call).
	Matrix rawInv[3];
	bool rawOk[3];
	for ( int k = 0; k < 3; k++ )
	{
		rawOk[k] = ( rawMatrix[k].Determinant() != 0.0 );
		rawInv[k] = rawOk[k] ? rawMatrix[k].GetInverse() : Matrix::IdentityMatrix(3);
	}
	// Counts and mirrors as in ApplySensorAdjustmentMatrix (see the note above it).
	// BODNER_REAPPLY_COUNT's bCount false: a copy whose reading is counted elsewhere.
	#define BODNER_REAPPLY_COUNT(color, bCount) if (!ReapplyBodnerMatrix((color), rawInv, rawOk, calMatrix) && (bCount)) nSkipped++;
	#define BODNER_REAPPLY(color) BODNER_REAPPLY_COUNT(color, true)
	const int nGray = m_grayMeasureArray.GetSize();
	// A placeholder has no raw, so the walk leaves it as it is; it is only not counted.
	const bool bGrayTopPlaceholder = nGray > 0 && IsRawlessPlaceholder ( m_grayMeasureArray[nGray-1], false );
	const bool bBlackPlaceholder = IsRawlessPlaceholder ( m_OnOffBlack, true );
	const bool bBlackCopy = nGray > 0 && SameRawlessReading ( m_OnOffBlack, m_grayMeasureArray[0] );
	const bool bOnOffWhiteCopy = nGray > 0 && SameRawlessReading ( m_OnOffWhite, m_grayMeasureArray[nGray-1] );
	const bool bPrimeWhiteCopy = SameRawlessReading ( m_PrimeWhite, m_OnOffWhite )
		|| ( nGray > 0 && SameRawlessReading ( m_PrimeWhite, m_grayMeasureArray[nGray-1] ) );
	const bool bCountLiveCC = ( m_bpreV10 > 0 );

	for(int i=0;i<nGray;i++)  // Preserve sensor values
	{
				if (!i && m_bOverRideBlack)
					m_grayMeasureArray[i] = m_userBlack;
				else
					BODNER_REAPPLY_COUNT(m_grayMeasureArray[i], !( i == nGray-1 && bGrayTopPlaceholder ));
	}

	for(int i=0;i<m_nearBlackMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_nearBlackMeasureArray[i]);
	for(int i=0;i<m_nearWhiteMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_nearWhiteMeasureArray[i]);
	for(int i=0;i<m_redSatMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_redSatMeasureArray[i]);
	for(int i=0;i<m_greenSatMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_greenSatMeasureArray[i]);
	for(int i=0;i<m_blueSatMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_blueSatMeasureArray[i]);
	for(int i=0;i<m_yellowSatMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_yellowSatMeasureArray[i]);
	for(int i=0;i<m_cyanSatMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_cyanSatMeasureArray[i]);
	for(int i=0;i<m_magentaSatMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_magentaSatMeasureArray[i]);
	for(int i=0;i<m_cc24SatMeasureArray.GetSize();i++)
		BODNER_REAPPLY_COUNT(m_cc24SatMeasureArray[i], bCountLiveCC);
	for(int i=0;i<m_cc24SatMeasureArray_master.GetSize();i++)
		BODNER_REAPPLY_COUNT(m_cc24SatMeasureArray_master[i], !bCountLiveCC);
	for(int i=0;i<m_profileMeasureArray.GetSize();i++)
		BODNER_REAPPLY(m_profileMeasureArray[i]);
	for(int i=0;i<3;i++)
		BODNER_REAPPLY(m_primariesArray[i]);
	for(int i=0;i<3;i++)
		BODNER_REAPPLY(m_secondariesArray[i]);

	if (!m_bOverRideBlack)
		BODNER_REAPPLY_COUNT(m_OnOffBlack, !bBlackPlaceholder && !bBlackCopy);

	// Unmeasured whites are placeholders - see ApplySensorAdjustmentMatrix.
	if ( m_bOnOffWhiteMeasured )
		BODNER_REAPPLY_COUNT(m_OnOffWhite, !bOnOffWhiteCopy);
	if ( m_bPrimeWhiteMeasured )
		BODNER_REAPPLY_COUNT(m_PrimeWhite, !bPrimeWhiteCopy);
	BODNER_REAPPLY(m_AnsiBlack);
	BODNER_REAPPLY(m_AnsiWhite);
	// Every measured saturation level - see ApplySensorAdjustmentMatrix; the
	// active level's entry mirrors the arrays above and is not counted again.
	const int nActiveSat = FindSatLevelIndex ( m_satLevelStore, m_activeSatLevel );
	for ( size_t s = 0; s < m_satLevelStore.size(); s++ )
		for ( int c = 0; c < 6; c++ )
			for ( size_t i = 0; i < m_satLevelStore[s].sat[c].size(); i++ )
				BODNER_REAPPLY_COUNT(m_satLevelStore[s].sat[c][i], (int) s != nActiveSat);
	// Every user patch set the USER band is not holding - see ApplySensorAdjustmentMatrix.
	for ( size_t s = 0; s < m_userPatchSets.size(); s++ )
		if ( (int) s != m_activeUserSet )
			for ( size_t i = 0; i < m_userPatchSets[s].measures.size(); i++ )
				BODNER_REAPPLY(m_userPatchSets[s].measures[i]);
	// Same contract as ApplySensorAdjustmentMatrix: the cube was rewritten.
	if ( m_profileMeasureArray.GetSize() > 0 )
		m_profileGeneration++;

	#undef BODNER_REAPPLY
	#undef BODNER_REAPPLY_COUNT
	return nSkipped;
}

BOOL CMeasure::WaitForDynamicIris ( BOOL bIgnoreEscape, CDataSetDoc *pDoc )
{
	LARGE_INTEGER _st0, _st1, _sfr;
	QueryPerformanceFrequency(&_sfr);
	QueryPerformanceCounter(&_st0);
	BOOL bEscape = FALSE;
	int nLatencyTime = GetConfig()->m_latencyTime;
	UINT nLoopTime = 10;
	m_NMeasurements++;

	if (nLatencyTime < 0) 
		nLoopTime = -1 * nLatencyTime;
	else
	{
		nLoopTime = nLatencyTime;
		if (pDoc)
			if (pDoc->GetSensor()->isSimulated())
				nLoopTime = 10;
	}

	if ( nLoopTime > 0 )
	{
		// Wait nLoopTime ms (the user's "Patch delay" setting) while dispatching
		// messages. This delay (plus the ~80ms WaitAfterDisplayPattern that only the
		// madVR/Chromecast/rPI outputs add) is the settle before the meter integrates.
		// The wait is exactly the setting (no hidden padding); the 400ms default is the
		// old 300ms plus the hidden 100ms it replaced, so normal sweep patches keep their
		// 4.1 total. A setting of 0 skips the wait entirely, as in 4.1.
		MSG	Msg;
		DWORD dwStart = GetTickCount();
		DWORD dwNow = dwStart;

		while((!bEscape) && ((dwNow - dwStart) < nLoopTime))
		{
			Sleep(0);
			while(PeekMessage(&Msg, NULL, NULL, NULL, TRUE ))
			{
				if (!bIgnoreEscape )
				{
					if ( Msg.message == WM_KEYDOWN )
					{
						if ( Msg.wParam == VK_ESCAPE )
							bEscape = TRUE;
					}
				}

				TranslateMessage ( & Msg );
				DispatchMessage ( & Msg );
			}

			// A Stop-button click dispatched just above sets the abort flag;
			// honor it here exactly like ESC. Without this the wait ran its full
			// latency window and the sweep still displayed and measured the
			// current patch before noticing the abort, so Stop felt unresponsive
			// (and invited repeat presses) where ESC was immediate. Gated on
			// bIgnoreEscape so the callers that opt out of user interruption
			// keep their current behavior.
			if ( ! bIgnoreEscape && m_bAbortSweep )
				bEscape = TRUE;

			dwNow = GetTickCount();
		}
	}

	if ( GetConfig () -> m_bLatencyBeep && ! bEscape )
		MessageBeep (-1);

	QueryPerformanceCounter(&_st1);
	PerfRecordSettle(1000.0 * (double)(_st1.QuadPart - _st0.QuadPart) / (double)_sfr.QuadPart);
	return bEscape;
}

// Reads the display profile's reference prologue takes (MeasureDisplayProfile):
// the grayscale sweep's levels, less black when the manual black level stands in
// for it, plus R, G, B, C, M, Y and white. Shared with the pane's estimate.
int CMeasure::GetProfileRefReadCount() const
{
	bool bBlackOverride = GetConfig()->GetProfileDouble("References","Use Black Level",0) != 0;
	return GetGrayScaleSize() - ( bBlackOverride ? 1 : 0 ) + 7;
}

BOOL CMeasure::CheckBlackOverride ( )
{
	m_bOverRideBlack = GetConfig()->GetProfileDouble("References","Use Black Level",0);
	double YBlack = GetConfig()->GetProfileDouble("References","Manual Black Level",0);
	m_userBlack = CColor(ColorXYZ(YBlack*.95047,YBlack,YBlack*1.0883));
	return m_bOverRideBlack;
}

void CMeasure::UpdateViews ( CDataSetDoc *pDoc, int Sequence )
{
	LARGE_INTEGER _vt0, _vt1, _vfr;
	QueryPerformanceFrequency(&_vfr);
	QueryPerformanceCounter(&_vt0);
	if (pDoc )
	{
		POSITION pos = pDoc -> GetFirstViewPosition ();
		CView *pView = pDoc->GetNextView(pos);
		if (!m_currentIndex)
			((CMainView*)pView)->SetSelectedColor(noDataColor, TRUE);
		else
			((CMainView*)pView)->SetSelectedColor(lastColor, TRUE);

		if (GetConfig()->bDisplayRT)
		{
			pDoc ->SetModifiedFlag(TRUE);
			pDoc ->UpdateAllViews(NULL, UPD_REALTIME + Sequence);
		}
		else if ( ((CMainView*)pView)->m_displayMode != Sequence )
		{
			pDoc ->UpdateAllViews(NULL, UPD_REALTIME + Sequence);
		}
		else if ( Sequence == 13 )
		{
			// Real-time display off spares the views a per-patch refresh, but the
			// profile pane is a capture's only progress readout: without this it
			// stayed on its first paint for the whole run. Poke it alone -- the
			// pane that is running, which with Window > New Window need not be
			// the first view's.
			POSITION posPane = pDoc -> GetFirstViewPosition ();
			while ( posPane )
			{
				CView * pPaneView = pDoc -> GetNextView ( posPane );
				if ( pPaneView->IsKindOf ( RUNTIME_CLASS ( CMainView ) ) )
				{
					CProfilePane & pane = ((CMainView*)pPaneView)->m_profilePane;
					if ( pane.GetSafeHwnd () && pane.IsRunning () )
						pane.OnCaptureProgress ();
				}
			}
		}
	}
	QueryPerformanceCounter(&_vt1);
	PerfRecordView(1000.0 * (double)(_vt1.QuadPart - _vt0.QuadPart) / (double)_vfr.QuadPart);
}

void CMeasure::UpdateTstWnd (CDataSetDoc *pDoc, int i )
{
	if (i == -1)
	{
		GetConfig()->WriteProfileInt("GDIGenerator","DisplayMode", DISPLAY_GDI_Hide);
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.ShowWindow(SW_SHOW);
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> EnableWindow ( TRUE );
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetForegroundWindow();
		if (GetConfig()->m_isSettling && GetConfig()->bDisplayRT)
		{
			for (int j=0;j<255;j+=3)
			{
				( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) ->m_wndTestColorWnd.SetTestColor ( RGB(j,j,j) );
				Sleep(55);
			}
		}
	}
	else
	{
		POSITION pos = pDoc->GetFirstViewPosition ();
		CView *pView = pDoc->GetNextView(pos);
		((CMainView*)pView)->m_Target.Refresh(pDoc->GetGenerator()->m_b16_235,  i+1, ((CMainView*)pView)->target_Size, ((CMainView*)pView)->m_displayMode, pDoc, CTargetWnd::TARGET_TESTWINDOW);
		((CMainView*)pView)->minCol = i+1;
		((CMainView*)pView)->last_minCol = i;
		m_currentIndex = i+1;
		((CMainView*)pView)->HighlightMeasuringColumn(i+1);
		displaymode = ((CMainView*)pView)->m_displayMode;
	}
}

static DWORD WINAPI BkGndMeasureThreadFunc ( LPVOID lpParameter )
{
    CrashDump useInThisThread;
    try
    {
	    CMeasure *		pMeasure = (CMeasure *) lpParameter;
	    CSensor *		pSensor = pMeasure -> m_pBkMeasureSensor;	// Assume sensor is initialized
    	
	    do
	    {
		    // Wait for execution request
		    WaitForSingleObject ( pMeasure -> m_hEventRun, INFINITE );
		    ResetEvent ( pMeasure -> m_hEventRun );

		    if ( pMeasure -> m_bTerminateThread )
		    {
			    // Exit thread
			    break;
		    }

		    // Perform one measure
		    ( * pMeasure -> m_pBkMeasuredColor ) [ pMeasure -> m_nBkMeasureStep ] = pSensor -> MeasureColor ( pMeasure -> m_clrToMeasure );

		    if ( ! pSensor -> IsMeasureValid () )
		    {
			    // Register error
			    pMeasure -> m_bErrorOccurred = TRUE;
		    }

		    // Indicate measure is done
		    SetEvent ( pMeasure -> m_hEventDone );

	    } while ( TRUE );

	    // Release sensor
	    pSensor -> Release ();
    }
    catch(std::exception& e)
    {
        std::cerr << "Exception in measurement thread : " << e.what() << std::endl;
    }
    catch(...)
    {
        std::cerr << "Unexpected Exception in measurement thread" << std::endl;
    }
	return 0;
}

HANDLE CMeasure::InitBackgroundMeasures ( CSensor *pSensor, int nSteps )
{
	DWORD	dw;

	m_bTerminateThread = FALSE;
	m_bErrorOccurred = FALSE;
	m_nBkMeasureStep = 0;
	m_clrToMeasure = ColorRGBDisplay(0.0);
	m_hEventRun = NULL;
	m_hEventDone = NULL;
	
	// Initialise sensor
	if ( pSensor -> Init (TRUE) )
	{
		m_nBkMeasureStepCount = nSteps;
		m_pBkMeasureSensor = pSensor;

		m_pBkMeasuredColor = new CArray<CColor,int>;
		m_pBkMeasuredColor -> SetSize ( m_nBkMeasureStepCount );

		// Create manual event in non signaled state
		m_hEventRun = CreateEvent ( NULL, TRUE, FALSE, NULL );

		// Create manual event in non signaled state
		m_hEventDone = CreateEvent ( NULL, TRUE, FALSE, NULL );

		if ( m_hEventRun && m_hEventDone )
		{
            ResetEvent ( m_hEventDone );
            ResetEvent ( m_hEventRun );
            m_hThread = CreateThread ( NULL, 0, BkGndMeasureThreadFunc, this, 0, & dw );

			if ( ! m_hThread )
			{
				CloseHandle ( m_hEventDone );
				CloseHandle ( m_hEventRun );
				m_hEventDone = NULL;
				m_hEventRun = NULL;
			}
		}

		if ( ! m_hThread )
		{
			delete m_pBkMeasuredColor;
			m_pBkMeasuredColor = NULL;
			m_pBkMeasureSensor = NULL;

			pSensor -> Release ();
		}
	}

	// Return NULL when initialization failed, or the event to wait for after measure request
	return m_hEventDone;
}

BOOL CMeasure::BackgroundMeasureColor ( int nCurStep, const ColorRGBDisplay& aRGBValue )
{
	if ( m_hThread )
	{
		// Reset event indicating that a measure is ready
		ResetEvent ( m_hEventDone );
		ResetEvent ( m_hEventRun );
		
		// Request a new background measure
		m_nBkMeasureStep = nCurStep;
		m_clrToMeasure = aRGBValue;
		
		SetEvent ( m_hEventRun );
		return TRUE;
	}

	return FALSE;
}

void CMeasure::CancelBackgroundMeasures ()
{
	if ( m_hThread )
	{
		// Terminate thread
		m_bTerminateThread = TRUE;
		SetEvent ( m_hEventRun );

		// Close thread
		WaitForSingleObject ( m_hThread, INFINITE );
		CloseHandle ( m_hThread );
		m_hThread = NULL;

		// Close events
		CloseHandle ( m_hEventDone );
		CloseHandle ( m_hEventRun );
		m_hEventDone = NULL;
		m_hEventRun = NULL;

		// Delete temporary list of measures
		delete m_pBkMeasuredColor;
		m_pBkMeasuredColor = NULL;

		m_pBkMeasureSensor = NULL;
	}
}

BOOL CMeasure::ValidateBackgroundGrayScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetGrayScaleSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			if (!i && m_bOverRideBlack)
				m_grayMeasureArray[i] = m_userBlack;
			else
				m_grayMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_grayMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_grayMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundSingleMeasurement ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;
				
		CColor measurement;

		measurement = (*m_pBkMeasuredColor)[0];

		if ( bUseLuxValues )
			measurement.SetLuxValue ( pLuxValues[0] );
		else
			measurement.ResetLuxValue ();

		m_measurementsArray.InsertAt(m_measurementsArray.GetSize(),measurement);
		
		FreeMeasurementAppended (0, 0);
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();
	Sleep(abs(GetConfig()->m_latencyTime));
	return bOk;
}

void CMeasure::FreeMeasurementAppended(int isPrimary, int last_minCol)
{
	//update grid
	int	n = GetMeasurementsSize();
	CColor LastMeasure;
	if ( GetConfig () -> m_bDetectPrimaries  && last_minCol < 1 )
	{
		if ( n > 0 )
		{
			LastMeasure=GetMeasurement(n-1);

			if ( LastMeasure.GetDeltaxy ( GetRefPrimary(0), GetColorReference()) < 0.03 )
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
				SetRedPrimary ( m_measurementsArray[n-1] );
			}
			else if ( LastMeasure.GetDeltaxy ( GetRefPrimary(1), GetColorReference() ) < 0.03 )
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
				SetGreenPrimary ( m_measurementsArray[n-1] );
			}
			else if ( LastMeasure.GetDeltaxy ( GetRefPrimary(2), GetColorReference() ) < 0.03 )
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
				SetBluePrimary ( m_measurementsArray[n-1] );
			}
			else if ( LastMeasure.GetDeltaxy (GetRefSecondary(0), GetColorReference() ) < 0.03)
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
				SetYellowSecondary ( m_measurementsArray[n-1] );
			}
			else if ( LastMeasure.GetDeltaxy ( GetRefSecondary(1), GetColorReference() ) < 0.03)
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
				SetCyanSecondary ( m_measurementsArray[n-1] );
			}
			else if ( LastMeasure.GetDeltaxy ( GetRefSecondary(2), GetColorReference() ) < 0.03)
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
				SetMagentaSecondary ( m_measurementsArray[n-1] );
			}
			else if ( LastMeasure.GetDeltaxy ( GetColorReference().GetWhite(), GetColorReference() ) < 0.03 )
			{
				// Copy real color to primary (not LastMeasure which may have been adjusted)
//				SetPrimeWhite ( m_measurementsArray[n-1] ); //do not futz with white reference during measures
			}
		}
	} 
	else if (n > 0) 
	{
		LastMeasure = GetMeasurement(n-1);
		switch (isPrimary)
		{
		case 1:
			switch (last_minCol)
			{
				case 1:
				SetRedPrimary ( m_measurementsArray[n-1] );
				break;
				case 2:
				SetGreenPrimary ( m_measurementsArray[n-1] );
				break;
				case 3:
				SetBluePrimary ( m_measurementsArray[n-1] );
				break;
				case 4:
				SetYellowSecondary ( m_measurementsArray[n-1] );
				break;
				case 5:
				SetCyanSecondary ( m_measurementsArray[n-1] );
				break;
				case 6:
				SetMagentaSecondary ( m_measurementsArray[n-1] );
				break;
				case 7:
				SetPrimeWhite ( m_measurementsArray[n-1] );
				break;
				case 8:
				m_OnOffBlack = m_measurementsArray[n-1];
				break;
			}
			break;
		case 3:
			SetNearBlack(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 4:
			SetNearWhite(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 5:
			SetRedSat(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 6:
			SetGreenSat(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 7:
			SetBlueSat(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 8:
			SetYellowSat(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 9:
			SetCyanSat(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 10:
			SetMagentaSat(last_minCol - 1, m_measurementsArray[n-1]);
			break;
		case 11: //color checker
			SetCC24Sat(last_minCol - 1, m_measurementsArray[n-1]);
			// A re-measured slot gets its label provenance back (the free-measure
			// record itself stays unlabeled); the master copies below then carry it.
			StampCCProvenance ( m_cc24SatMeasureArray[last_minCol - 1], last_minCol - 1 );
			int iCC=GetConfig()->m_CCMode, i;
			if (iCC < RANDOM250)
			{
				i = 0 + 100*iCC + last_minCol - 1;
						m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[last_minCol - 1];
			}
			else if (iCC == RANDOM250)
			{
				i = PATTERN_SIZE + last_minCol -1;
						m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[last_minCol - 1];
			}
			else if (iCC == RANDOM500)
			{
				i = PATTERN_SIZE + 250 + last_minCol -1;
						m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[last_minCol - 1];
			}
			else if (iCC == USER) 
			{
				i = PATTERN_SIZE + 250 + 500 + last_minCol - 1;
						m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[last_minCol - 1];
			}
			m_bCCStrStale = TRUE;	// the set may have gained its first reading
			break;
		}
		m_isModified=TRUE;
	}
	Sleep(abs(GetConfig()->m_latencyTime));
}

BOOL CMeasure::ValidateBackgroundNearBlack ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetNearBlackScaleSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			if (!i && m_bOverRideBlack)
				m_nearBlackMeasureArray[i] = m_userBlack;
			else
				m_nearBlackMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_nearBlackMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_nearBlackMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundNearWhite ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetNearWhiteScaleSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_nearWhiteMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_nearWhiteMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_nearWhiteMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundPrimaries ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		ASSERT ( m_nBkMeasureStepCount == 3 || m_nBkMeasureStepCount == 4 || m_nBkMeasureStepCount == 5 );
		for ( int i = 0; i < 3 ; i++ )
		{
			m_primariesArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_primariesArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_primariesArray[i].ResetLuxValue ();
		}
		if ( m_nBkMeasureStepCount >= 4 )
		{
			// Store reference white for primaries
			m_PrimeWhite = (*m_pBkMeasuredColor)[3];

			if ( bUseLuxValues )
				m_PrimeWhite.SetLuxValue ( pLuxValues[3] );
			else
				m_PrimeWhite.ResetLuxValue ();
		}
		else
			m_PrimeWhite = noDataColor;
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid();

		if ( m_nBkMeasureStepCount >= 5 )
		{
			if (m_bOverRideBlack)
				m_OnOffBlack = m_userBlack;
			else
				m_OnOffBlack = (*m_pBkMeasuredColor)[4];

			if ( bUseLuxValues )
				m_OnOffBlack.SetLuxValue ( pLuxValues[4] );
			else
				m_OnOffBlack.ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundSecondaries ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		ASSERT ( m_nBkMeasureStepCount == 6 || m_nBkMeasureStepCount == 7 || m_nBkMeasureStepCount == 8 );
		for ( int i = 0; i < 3 ; i++ )
		{
			m_primariesArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_primariesArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_primariesArray[i].ResetLuxValue ();
		}
		for (int i = 0; i < 3 ; i++ )
		{
			m_secondariesArray[i] = (*m_pBkMeasuredColor)[i+3];

			if ( bUseLuxValues )
				m_secondariesArray[i].SetLuxValue ( pLuxValues[i+3] );
			else
				m_secondariesArray[i].ResetLuxValue ();
		}

		if ( m_nBkMeasureStepCount >= 7 )
		{
			// Store reference white for primaries
			m_PrimeWhite = (*m_pBkMeasuredColor)[6];

			if ( bUseLuxValues )
				m_PrimeWhite.SetLuxValue ( pLuxValues[6] );
			else
				m_PrimeWhite.ResetLuxValue ();
		}
		else
			m_PrimeWhite = noDataColor;
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid();

		if ( m_nBkMeasureStepCount >= 8 )
		{
			if (m_bOverRideBlack)
				m_OnOffBlack = m_userBlack;				
			else
				m_OnOffBlack = (*m_pBkMeasuredColor)[7];

			if ( bUseLuxValues )
				m_OnOffBlack.SetLuxValue ( pLuxValues[7] );
			else
				m_OnOffBlack.ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundGrayScaleAndColors ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetGrayScaleSize(m_nBkMeasureStepCount-6);
		for ( int i = 0; i < m_nBkMeasureStepCount-6 ; i++ )
		{
			if (!i && m_bOverRideBlack)
				m_grayMeasureArray[i] = m_userBlack;
			else
				m_grayMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_grayMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_grayMeasureArray[i].ResetLuxValue ();
		}
		for (int i = 0; i < 3 ; i++ )
		{
			m_primariesArray[i] = (*m_pBkMeasuredColor)[m_nBkMeasureStepCount-6+i];

			if ( bUseLuxValues )
				m_primariesArray[i].SetLuxValue ( pLuxValues[m_nBkMeasureStepCount-6+i] );
			else
				m_primariesArray[i].ResetLuxValue ();
		}
		for (int i = 0; i < 3 ; i++ )
		{
			m_secondariesArray[i] = (*m_pBkMeasuredColor)[m_nBkMeasureStepCount-3+i];

			if ( bUseLuxValues )
				m_secondariesArray[i].SetLuxValue ( pLuxValues[m_nBkMeasureStepCount-3+i] );
			else
				m_secondariesArray[i].ResetLuxValue ();
		}

		m_PrimeWhite = (*m_pBkMeasuredColor)[m_nBkMeasureStepCount-7];
		m_bPrimeWhiteMeasured = m_PrimeWhite.isValid();
		if (m_bOverRideBlack)
			m_OnOffBlack = m_userBlack;
		else
			m_OnOffBlack = (*m_pBkMeasuredColor)[0];

		if ( bUseLuxValues )
		{
			m_PrimeWhite.SetLuxValue ( pLuxValues[m_nBkMeasureStepCount-7] );
			m_OnOffBlack.SetLuxValue ( pLuxValues[0] );
		}
		else
		{
			m_PrimeWhite.ResetLuxValue ();
//			m_OnOffBlack.ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundRedSatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_redSatMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_redSatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_redSatMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundGreenSatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_greenSatMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_greenSatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_greenSatMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundBlueSatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_blueSatMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_blueSatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_blueSatMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundYellowSatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_yellowSatMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_yellowSatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_yellowSatMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundCyanSatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_cyanSatMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_cyanSatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_cyanSatMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundMagentaSatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i < m_nBkMeasureStepCount ; i++ )
		{
			m_magentaSatMeasureArray[i] = (*m_pBkMeasuredColor)[i];

			if ( bUseLuxValues )
				m_magentaSatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_magentaSatMeasureArray[i].ResetLuxValue ();
		}
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

BOOL CMeasure::ValidateBackgroundCC24SatScale ( BOOL bUseLuxValues, double * pLuxValues )
{
	BOOL	bOk = FALSE;

	if ( ! m_bErrorOccurred )
	{
		bOk = TRUE;
		m_isModified=TRUE;

//		SetSaturationSize(m_nBkMeasureStepCount);
		for ( int i = 0; i<m_cc24SatMeasureArray.GetSize() ; i++ )
		{
			m_cc24SatMeasureArray[i] = (*m_pBkMeasuredColor)[i];
			StampCCProvenance ( m_cc24SatMeasureArray[i], i );

			if ( bUseLuxValues )
				m_cc24SatMeasureArray[i].SetLuxValue ( pLuxValues[i] );
			else
				m_cc24SatMeasureArray[i].ResetLuxValue ();
		}
		int iCC=GetConfig()->m_CCMode;
		if (iCC < RANDOM250)
			for (int i=0+100*iCC;i<100*(iCC+1);i++)
					m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[i-iCC*100];
		else if (iCC == RANDOM250) 
			for (int i=PATTERN_SIZE;i<PATTERN_SIZE+250;i++)
					m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[i-PATTERN_SIZE];
		else if (iCC == RANDOM500) 
			for (int i=PATTERN_SIZE+250;i<PATTERN_SIZE+250+500;i++)
					m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[i-(PATTERN_SIZE+250)];
		else if (iCC == USER) 
			for (int i=PATTERN_SIZE+250+500;i<PATTERN_SIZE+250+500+MAX_USER_CC_PATCH_SIZE;i++)
					m_cc24SatMeasureArray_master[i] = m_cc24SatMeasureArray[i-(PATTERN_SIZE+250+500)];
	}

	// Close background thread and event objects
	CancelBackgroundMeasures ();

	return bOk;
}

CColor CMeasure::GetGray(int i) const 
{
	return m_grayMeasureArray[i]; 
} 

CColor CMeasure::GetNearBlack(int i) const 
{ 
	return m_nearBlackMeasureArray[i]; 
} 

CColor CMeasure::GetNearWhite(int i) const 
{ 
	return m_nearWhiteMeasureArray[i]; 
} 

CColor CMeasure::GetRedSat(int i) const 
{ 
	return m_redSatMeasureArray[i]; 
} 

CColor CMeasure::GetGreenSat(int i) const 
{ 
	return m_greenSatMeasureArray[i]; 
} 

CColor CMeasure::GetBlueSat(int i) const 
{ 
	return m_blueSatMeasureArray[i]; 
} 

CColor CMeasure::GetYellowSat(int i) const 
{ 
	return m_yellowSatMeasureArray[i]; 
} 

CColor CMeasure::GetCyanSat(int i) const 
{ 
	return m_cyanSatMeasureArray[i]; 
} 

CColor CMeasure::GetMagentaSat(int i) const 
{ 
	return m_magentaSatMeasureArray[i]; 
} 

CColor CMeasure::GetCC24MasterSat(int i) const 
{ 
	return m_cc24SatMeasureArray_master[i]; 
} 

// Whether a sweep writing the SweepConfirmRule mask 'sweep' would overwrite at
// least one reading of this measure (the rule: SweepConfirmRule.h).
BOOL CMeasure::SweepOverwritesData ( unsigned int sweep ) const
{
	using namespace SweepConfirmRule;

	// The color checker slots a sweep of the active set overwrites: the band
	// GetCC24Sat reads, whole, because a sweep's completion (and its abort
	// salvage) copies the whole live band into it. A pre-3.3.0 file's data is
	// still in the live array, which GetCC24Sat reads for it and the sweep wipes.
	const CColor * ccSlots = NULL;
	int ccCount = 0;
	if ( m_bpreV10 > 0 )
	{
		ccSlots = m_cc24SatMeasureArray.GetData ();
		ccCount = (int) m_cc24SatMeasureArray.GetSize ();
	}
	else
	{
		int iCC = GetConfig () -> m_CCMode;
		int base = CC24MasterBandBase ( iCC ), width = CC24MasterBandSize ( iCC );
		int size = (int) m_cc24SatMeasureArray_master.GetSize ();
		if ( base >= 0 && base < size )
		{
			ccSlots = m_cc24SatMeasureArray_master.GetData () + base;
			ccCount = min ( width, size - base );
		}
	}

	// The first gray and near black slot and the on/off black: a synthetic
	// override black is not a reading (SweepConfirmRule::IsSyntheticBlack) -
	// the document's m_userBlack, which the sweeps copy there, and, while the
	// live "Use Black Level" preference is on, the preference's black, which
	// MainView writes into all three whatever the document's flag says
	// (CMainView::UpdateGrid, the "store/retrieve real black measurements"
	// block). A real black there is a reading.
	CColor prefBlack;
	const CColor * liveBlack = LivePreferenceBlack ( prefBlack );

	// The placeholders: CMeasure::IsConstructorPlaceholder. The gray top can hold
	// the on/off white's placeholder too: the luminance and gamma graphers copy
	// the on/off white there whenever a gray point is valid
	// (CLuminanceGrapher / CGammaGrapher::AddPointtoLumGraph).
	const SeriesSlots table [] =
	{
		{ S_GRAY,			m_grayMeasureArray.GetData (),			(int) m_grayMeasureArray.GetSize (),		IsConstructorPlaceholder,	&m_userBlack,	liveBlack },
		{ S_NEARBLACK,		m_nearBlackMeasureArray.GetData (),		(int) m_nearBlackMeasureArray.GetSize (),	NULL,						&m_userBlack,	liveBlack },
		{ S_NEARWHITE,		m_nearWhiteMeasureArray.GetData (),		(int) m_nearWhiteMeasureArray.GetSize (),	NULL },
		{ S_PRIMARIES,		m_primariesArray.GetData (),			(int) m_primariesArray.GetSize (),			NULL },
		{ S_SECONDARIES,	m_secondariesArray.GetData (),			(int) m_secondariesArray.GetSize (),		NULL },
		// the whites count only once measured (Measure.h, m_bPrimeWhiteMeasured), and never as a placeholder
		{ S_PRIMEWHITE,		&m_PrimeWhite,							m_bPrimeWhiteMeasured ? 1 : 0,				IsConstructorPlaceholder },
		{ S_ONOFFWHITE,		&m_OnOffWhite,							m_bOnOffWhiteMeasured ? 1 : 0,				IsConstructorPlaceholder },
		{ S_ONOFFBLACK,		&m_OnOffBlack,							1,											IsConstructorPlaceholder,	&m_userBlack,	liveBlack },
		{ S_ANSI,			&m_AnsiBlack,							1,											NULL },
		{ S_ANSI,			&m_AnsiWhite,							1,											NULL },
		{ S_SAT_RED,		m_redSatMeasureArray.GetData (),		(int) m_redSatMeasureArray.GetSize (),		NULL },
		{ S_SAT_GREEN,		m_greenSatMeasureArray.GetData (),		(int) m_greenSatMeasureArray.GetSize (),	NULL },
		{ S_SAT_BLUE,		m_blueSatMeasureArray.GetData (),		(int) m_blueSatMeasureArray.GetSize (),		NULL },
		{ S_SAT_YELLOW,		m_yellowSatMeasureArray.GetData (),		(int) m_yellowSatMeasureArray.GetSize (),	NULL },
		{ S_SAT_CYAN,		m_cyanSatMeasureArray.GetData (),		(int) m_cyanSatMeasureArray.GetSize (),		NULL },
		{ S_SAT_MAGENTA,	m_magentaSatMeasureArray.GetData (),	(int) m_magentaSatMeasureArray.GetSize (),	NULL },
		{ S_CC24,			ccSlots,								ccCount,									NULL },
	};
	return HoldsData ( sweep, table, (int) ( sizeof ( table ) / sizeof ( table[0] ) ) ) ? TRUE : FALSE;
}

CColor CMeasure::GetCC24Sat(int i) 
{ 
	int iCC=GetConfig()->m_CCMode;

	if (m_binMeasure)
		return m_cc24SatMeasureArray[i]; 

	if (m_bpreV10 > 0)
	{
		if (i == 0 && m_bpreV10 == 1)
		{
			CString msg;
			BOOL isExtPat =( iCC == USER || iCC == CM10SAT || iCC == CM10SAT75 || iCC == CM5SAT || iCC == CM5SAT75 || iCC == CM4SAT || iCC == CM4SAT75 || iCC == CM4LUM || iCC == CM5LUM || iCC == CM10LUM || iCC == RANDOM250 || iCC == RANDOM500 || iCC == CM6NB || iCC == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
			isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);

			msg.SetString("File contains old style colorchecker data, load into slot ");
			msg+=(iCC == GCD?"Classic GCD":(GetConfig()->m_CCMode==MCD?"Classic MCD":(GetConfig()->m_CCMode==SKIN?"Pantone skin tones":(GetConfig()->m_CCMode==CCSG?"CalMan SG":isExtPat?GetConfig()->GetCColorsN(-1).c_str():(GetConfig()->m_CCMode==CMS?"CalMAN SG skin tones":(GetConfig()->m_CCMode==CPS?"ChromaPure skin tones":(GetConfig()->m_CCMode==CMC?"Classic CalMAN":"RGB Luminance Ramps")))))));
			msg+="?\r\n\r\nClick no if this is not the correct series and choose another from advanced preferences.";
			if (GetColorApp()->InMeasureMessageBox(msg,"Pre 3.3.0 file format dialog",MB_YESNO | MB_ICONQUESTION) == IDYES)			
			{
				CDataSetDoc *	pCurrentDocument = NULL;
				CMDIChildWnd *  pMDIFrameWnd = ( ( CMDIFrameWnd * ) AfxGetMainWnd () ) -> MDIGetActive ();

				pCurrentDocument = (CDataSetDoc *) pMDIFrameWnd->GetActiveDocument();
				for (int j = 0;j < m_cc24SatMeasureArray.GetSize();j++)
					m_cc24SatMeasureArray_master[j + (iCC<=RANDOM250?(iCC * 100):(iCC==RANDOM500?PATTERN_SIZE+250:PATTERN_SIZE+250+500))] = m_cc24SatMeasureArray[j];
				if (GetColorApp()->InMeasureMessageBox("Save to new  file?","Pre 3.3.0 file format save dialog",MB_YESNO | MB_ICONQUESTION) == IDYES)
				{
					CFileDialog fileSaveDialog ( FALSE, ".chc", NULL, OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT, "HCFR Save File (*.chc)|*.chc||" );
					if ( fileSaveDialog.DoModal () == IDOK )
					{
						pCurrentDocument->OnSaveDocument(fileSaveDialog.GetPathName());
					}
				}
				m_bpreV10 = 0;
				pCurrentDocument->SetModifiedFlag();
//				pCurrentDocument->UpdateAllViews();
			}
			else
				m_bpreV10++;
		}
		else
			m_bpreV10++;

		if (m_bpreV10 == 5)
			m_bpreV10 = 1;

		return m_cc24SatMeasureArray[i]; 
	}

	return m_cc24SatMeasureArray_master[i + (iCC<=RANDOM250?(iCC * 100):(iCC==RANDOM500?PATTERN_SIZE+250:PATTERN_SIZE+250+500))];  //index increments by 100 until slot 19 (then 250 & 500 & user MAX_USER_CC_PATCH_SIZE & 2020_50)
} 

// The write-side mirror of GetCC24Sat (Measure.h). CC24MasterBandBase is the
// offset GetCC24Sat's master read adds. A slot past the set's band is not
// written to the master: it would land in the next set's band.
void CMeasure::SetCC24SatShown ( int i, const CColor & aColor )
{
	SetCC24Sat ( i, aColor );
	int iCC = GetConfig()->m_CCMode;
	int j = i + CC24MasterBandBase ( iCC );
	if ( i >= 0 && i < CC24MasterBandSize ( iCC ) && j < m_cc24SatMeasureArray_master.GetSize() )
		m_cc24SatMeasureArray_master[j] = aColor;
	m_bCCStrStale = TRUE;	// the set may have gained its first reading or lost its last
}

// An aborted color-checker sweep leaves its measured patches only in the live
// array: SweepActiveGuard clears m_binMeasure on every early return, after
// which GetCC24Sat reads the per-set master array -- whose band is copied from
// the live array only on sweep COMPLETION. The partial data was therefore
// unreachable (grid went blank on stop). Publish the slots this sweep read to
// the master before an abort return. A slot it did not read is noDataColor in
// the live band (the sweep start wiped it; the patch was never reached, or
// failed and was answered Abort) and keeps the set's previous reading, as
// every other sweep leaves the slots it did not read (FailedReadingRule.h).
// Band mapping mirrors the completion copy at the end of MeasureCC24SatScale.
// Returns TRUE when partial data was published (the caller then owns marking
// the DOCUMENT modified -- the measure-level m_isModified set below never
// reaches the doc on an aborted sweep, whose FALSE return skips the doc's
// SetModifiedFlag call, so without this the salvaged data drew no save prompt
// when realtime display was off).
BOOL CMeasure::SalvageCC24SatPartial(BOOL bUseLuxValues, const CArray<double,int> & measuredLux, const FailedReadingRule::KeptSlots * kept)
{
	int iCC = GetConfig()->m_CCMode;

	// Nothing measured -> leave the master untouched and the document
	// unmodified (generator failure at patch 0, escape during the first iris
	// wait, Abort on a failed first patch).
	BOOL bAnyValid = FALSE;
	for (int i = 0; i < m_cc24SatMeasureArray.GetSize(); i++)
	{
		// A slot this sweep kept is the set's previous reading, not a reading
		// this sweep took: not counted, not stamped, not published.
		if ( ! m_cc24SatMeasureArray[i].isValid() || ( kept && kept->IsKept ( i ) ) )
			continue;
		bAnyValid = TRUE;
		// measuredLux is filled by ITERATION index while the live array is
		// addressed by SLOT index, and MCD permutes the two (iteration j lands
		// in slot j+6 / 23-j). Invert that permutation here: reading straight
		// through paired each salvaged patch with another patch's lux and, past
		// the point the sweep reached, stamped the zero-filled tail (CArray
		// SetSize zero-fills doubles) as a real 0.0 reading.
		int nIter = CC24MCDIter ( iCC, i );
		// measuredLux < 0 marks a patch whose lux capture was canceled
		if ( bUseLuxValues && nIter < measuredLux.GetSize() && measuredLux[nIter] >= 0.0 )
			m_cc24SatMeasureArray[i].SetLuxValue ( measuredLux[nIter] );
		else
			m_cc24SatMeasureArray[i].ResetLuxValue ();
	}
	if ( ! bAnyValid )
		return FALSE;

	{
		const int base = CC24MasterBandBase ( iCC ), n = CC24MasterBandSize ( iCC );
		for ( int i = 0; i < n; i++ )
			if ( m_cc24SatMeasureArray[i].isValid() && ! ( kept && kept->IsKept ( i ) ) )
				m_cc24SatMeasureArray_master[base + i] = m_cc24SatMeasureArray[i];
	}

	// Same bookkeeping as the completion path: the master changed, so the
	// document must learn it is modified (save prompt on close) and the
	// sweeps-active info string must reflect the new contents.
	m_isModified = TRUE;
	m_CCStr = GetCCStr();
	return TRUE;
}

CString CMeasure::GetCCStr() const
{
	CString mStr("Color Checker sweeps active:\r\n");
	char *sweeps[37]={"GCD Classic \r\n","MCD Classic \r\n","Pantone Skin \r\n",
		"CalMAN Classic \r\n",
		"CalMAN Skin \r\n",
		"Chromapure Skin \r\n",
		"CalMAN SG \r\n",
		"RGB Luminance Axis \r\n",
		"CalMAN 4 pt Lum. \r\n",
		"CalMAN 5 pt Lum. \r\n",
		"CalMAN 10 pt Lum. \r\n",
		"CalMAN 4 pt Sat.(100AMP) \r\n",
		"CalMAN 4 pt Sat.(75AMP) \r\n",
		"CalMAN 5 pt Sat.(100AMP) \r\n",
		"CalMAN 5 pt Sat.(75AMP) \r\n",
		"CalMAN 10 pt Sat.(100AMP) \r\n",
		"CalMAN 10 pt Sat.(75AMP) \r\n",
		"CalMAN near black \r\n",
		"CalMan dynamic range \r\n",
		"BT2020_50 HDR\r\n",
		"LG_540_2016 HDR\r\n",
		"LG_540_2017 HDR\r\n",
		"LG_1000_2017 HDR\r\n",
		"LG_4000_2017 HDR\r\n",
		"LG_UK65xx_2018 HDR\r\n",
		"LG_OLED_V1_2018 HDR\r\n",
		"LG_OLED_V2_2018 HDR\r\n",
		"LG_OLED_V3_2018 HDR\r\n",
		"LG_OLED_10P_2019 HDR\r\n",
		"LG_OLED_22P_2019 HDR\r\n",
		"LG_OLED_10P_2020 HDR\r\n",
		"LG_OLED_22P_2020 HDR\r\n",
		"LG_OLED_10P_2021 HDR\r\n",
		"LG_OLED_22P_2021 HDR\r\n",
		"Random 250 \r\n",
		"Random 500 \r\n",
		"User\r\n"
	};
	// Band bases follow the enum via PATTERN_SIZE (= RANDOM250*100). The old
	// hardcoded 2300-based literals froze the pre-LG enum layout (RANDOM250==24
	// in 2018), so after the LG sets grew the enum these probes landed inside
	// LG bands and the RANDOM250/RANDOM500/User lines reported wrong slots.
	for (int i=0;i<=USER;i++)
	{
		if (i<RANDOM250)
		{
			// ANY measured patch marks the set as present. Probing only the
			// band's first slot missed MCD, which stores its darkest gray there
			// and writes it on the sweep's LAST iteration: a sweep stopped
			// partway salvaged real data that this string then denied. Same
			// patch-0 assumption the grid's dE header carried. The band is 100
			// slots wide, matching the copy that fills it; every slot past the
			// set size is noDataColor from the sweep-start wipe.
			for (int j=0;j<100;j++)
				if (m_cc24SatMeasureArray_master[i*100+j].isValid())
				{
					mStr+=sweeps[i];
					break;
				}
		}
		if (i==RANDOM250)
			if (m_cc24SatMeasureArray_master[PATTERN_SIZE].isValid())
				mStr+=sweeps[i];
		if (i==RANDOM500)
			if (m_cc24SatMeasureArray_master[PATTERN_SIZE+250].isValid())
				mStr+=sweeps[i];
		if (i==USER)
		{
			// Every user patch set that holds a valid reading, by its own name
			// (UserSetSummaryListed): the active set's readings are the USER band
			// (its live storage), every other set's its stored readings
			// (CUserPatchSet::measures, refreshed from the band on every switch).
			// Any valid reading counts, as for the built-in sets above. Readings in
			// the band with no active set (a document part-way through loading,
			// before MigrateLegacyUserBand wraps them) keep the old "User" line.
			int nBand = (int)m_cc24SatMeasureArray_master.GetSize() - USER_BAND_BASE;
			if (nBand > MAX_USER_CC_PATCH_SIZE)
				nBand = MAX_USER_CC_PATCH_SIZE;
			const CColor * band = ( nBand > 0 ) ? m_cc24SatMeasureArray_master.GetData() + USER_BAND_BASE : NULL;
			if ( nBand < 0 )
				nBand = 0;
			const bool bActiveSet = ( m_activeUserSet >= 0 && m_activeUserSet < (int)m_userPatchSets.size() );
			if ( ! bActiveSet && AnyValidReading ( band, nBand ) )
				mStr+=sweeps[i];
			for ( int s = 0; s < (int)m_userPatchSets.size(); s++ )
			{
				const CUserPatchSet & set = m_userPatchSets[s];
				if ( ! UserSetSummaryListed ( s == m_activeUserSet, band, nBand, set.measures.empty() ? NULL : &set.measures[0], (int)set.measures.size() ) )
					continue;
				CString line;
				if ( PatchListNameIsEmpty ( set.name ) )
					line.LoadString ( IDS_CCSTR_PATCHLIST_UNNAMED );
				else
				{
					CString fmt;
					fmt.LoadString ( IDS_CCSTR_PATCHLIST );
					line.Format ( fmt, set.name.c_str() );
				}
				mStr += line + "\r\n";
			}
		}
	}
	return mStr+="\r\n";
}

//////////////////////////////////////////////////////////////////////
// User patch set collection (multi-set picker)
//
// The USER band of m_cc24SatMeasureArray_master (and the working array,
// which mirrors it after every sweep) stays the live storage for whichever
// set is active, so all sweep/commit/stamp/reapply paths work unchanged.
// The collection only touches the band when the active set changes and
// when the document is saved.
//////////////////////////////////////////////////////////////////////

CUserPatchSet * CMeasure::GetUserPatchSet(int idx)
{
	if ( idx < 0 || idx >= (int)m_userPatchSets.size() )
		return NULL;
	return &m_userPatchSets[idx];
}

CUserPatchSet * CMeasure::GetActiveUserPatchSet()
{
	return GetUserPatchSet ( m_activeUserSet );
}

int CMeasure::AddUserPatchSet(const CUserPatchSet & set)
{
	int pos = 0;
	while ( pos < (int)m_userPatchSets.size() && _stricmp ( m_userPatchSets[pos].name.c_str(), set.name.c_str() ) < 0 )
		pos++;
	m_userPatchSets.insert ( m_userPatchSets.begin() + pos, set );
	if ( m_activeUserSet >= pos )
		m_activeUserSet++;
	m_isModified = TRUE;
	m_CCStr = GetCCStr();	// the Summary names every set that holds a reading
	return pos;
}

void CMeasure::SyncActiveUserPatchSetFromBand()
{
	if ( m_activeUserSet < 0 || m_activeUserSet >= (int)m_userPatchSets.size() )
		return;
	CUserPatchSet & set = m_userPatchSets[m_activeUserSet];
	// Harvest at least the definition's worth of slots, plus anything valid
	// beyond it (defensive: migration can leave more measures than rows).
	int n = (int)set.rows.size();
	if ( n > MAX_USER_CC_PATCH_SIZE )
		n = MAX_USER_CC_PATCH_SIZE;
	for ( int i = n; i < MAX_USER_CC_PATCH_SIZE; i++ )
		if ( m_cc24SatMeasureArray_master[USER_BAND_BASE + i].isValid() )
			n = i + 1;
	set.measures.assign ( n, noDataColor );
	for ( int i = 0; i < n; i++ )
		set.measures[i] = m_cc24SatMeasureArray_master[USER_BAND_BASE + i];
}

void CMeasure::ActivateUserPatchSet(int idx)
{
	if ( idx == m_activeUserSet )
		return;
	if ( idx < 0 || idx >= (int)m_userPatchSets.size() )
		return;

	SyncActiveUserPatchSetFromBand ();	// harvest the outgoing set (no-op when none active)
	m_activeUserSet = idx;

	// Mimic post-sweep state: both the working array and the USER band hold
	// the incoming set's measures, so every consumer (with or without
	// m_binMeasure, single-slot re-measure, reapply passes) sees the same data.
	const CUserPatchSet & set = m_userPatchSets[idx];
	for ( int i = 0; i < MAX_USER_CC_PATCH_SIZE; i++ )
	{
		const CColor & c = ( i < (int)set.measures.size() ) ? set.measures[i] : noDataColor;
		m_cc24SatMeasureArray[i] = c;
		m_cc24SatMeasureArray_master[USER_BAND_BASE + i] = c;
	}
	m_isModified = TRUE;
	m_CCStr = GetCCStr();	// the USER line follows the band
}

// The size check behind Open patch list...: the trailer as it would be saved
// with `set` in the collection, plus one stored reading for every row of every
// set that has none yet, so a list that fits now still fits once it is measured.
// A definition already past the cap is reported as past it: the trailer writer
// refuses it by throwing, which is the answer here, not an error.
// A projected reading is the size of the largest first reading of any set in
// the document (spectral readings make a set several times larger), or, in a
// document with none, of a reading stamped the way a colorimeter sweep stamps
// it. A set's index (4 bytes) is counted with each reading.
ULONGLONG CMeasure::ProjectedUserPatchSetTrailerBytes(const CUserPatchSet & set, int replaceIdx)
{
	SyncActiveUserPatchSetFromBand ();	// the active set's readings live in the band
	std::vector<CUserPatchSet> trial ( m_userPatchSets );
	if ( replaceIdx >= 0 && replaceIdx < (int)trial.size() )
		trial[replaceIdx] = set;
	else
		trial.push_back ( set );

	ULONGLONG reading = 0;
	for ( size_t s = 0; s < trial.size(); s++ )
		for ( size_t i = 0; i < trial[s].measures.size(); i++ )
			if ( trial[s].measures[i].isValid() )
			{
				ULONGLONG n = SerializedColorBytes ( trial[s].measures[i] );
				if ( n > reading )
					reading = n;
				break;
			}
	if ( reading == 0 )
	{
		size_t longest = 0;
		for ( size_t s = 0; s < trial.size(); s++ )
			for ( size_t i = 0; i < trial[s].rows.size(); i++ )
				if ( trial[s].rows[i].name.size() > longest )
					longest = trial[s].rows[i].name.size();
		CColor c ( 1.0, 1.0, 1.0 );
		c.SetLuxValue ( 1.0 );
		c.SetRawXYZValue ( ColorXYZ ( 1.0, 1.0, 1.0 ) );
		c.SetStimulusValue ( ColorRGBDisplay ( 1.0, 1.0, 1.0 ) );
		c.SetTimestamp ( 1.0 );
		c.SetWireSetup ( CColorWireSetup () );	// every reading this build takes carries one
		CColorProvenance prov;
		prov.name.assign ( longest, 'n' );
		c.SetProvenance ( prov );
		reading = SerializedColorBytes ( c );
	}

	ULONGLONG unmeasured = 0;
	for ( size_t s = 0; s < trial.size(); s++ )
		for ( size_t i = 0; i < trial[s].rows.size(); i++ )
			if ( i >= trial[s].measures.size() || !trial[s].measures[i].isValid() )
				unmeasured++;

	ULONGLONG trailer;
	try
	{
		trailer = MeasureTrailerBytes ( trial, m_activeUserSet );
	}
	catch ( CArchiveException * e )
	{
		e -> Delete ();
		return (ULONGLONG) kMaxExtensionBytes + 1;
	}
	return trailer + unmeasured * ( 4 + reading );
}

// A display name only, stored in the file as it stands when the set is made: a
// document saved under any language or older build keeps the name it was saved
// with, and nothing compares it.
static std::string MigratedSetName ()
{
	CString name;
	name.LoadString ( IDS_USERSET_MIGRATED );
	return std::string ( (LPCTSTR) name );
}

void CMeasure::MigrateLegacyUserBand()
{
	// Wrap USER-band measures that belong to no set into one set so they
	// appear in the picker and stay bound to a definition. Called when a
	// document loads with no sets (any version), and before the first
	// AddUserPatchSet of a document that measured USER data with no set
	// loaded in this session, so opening a file can never discard them. The
	// band stays in place - it is now the active set's window.
	if ( !m_userPatchSets.empty() )
		return;

	int count = 0;
	for ( int i = 0; i < MAX_USER_CC_PATCH_SIZE; i++ )
		if ( m_cc24SatMeasureArray_master[USER_BAND_BASE + i].isValid() )
			count = i + 1;
	if ( count == 0 )
		return;

	CUserPatchSet set;
	set.measures.assign ( count, noDataColor );
	for ( int i = 0; i < count; i++ )
		set.measures[i] = m_cc24SatMeasureArray_master[USER_BAND_BASE + i];

	// Definition reconstruction, best source first.
	// 1) Every valid point carries label provenance + its driven stimulus
	//    (documents measured since the provenance work): rebuild the rows from
	//    the measurements themselves - authoritative, survives file drift.
	bool allStamped = true;
	for ( int i = 0; i < count && allStamped; i++ )
		if ( set.measures[i].isValid() && ( !set.measures[i].HasProvenance() || !set.measures[i].HasStimulusValue() ) )
			allStamped = false;
	if ( allStamped )
	{
		CColorProvenance firstProv;
		for ( int i = 0; i < count; i++ )
			if ( set.measures[i].isValid() ) { firstProv = set.measures[i].GetProvenance(); break; }
		set.name = MigratedSetName ();
		set.bits = ( firstProv.srcBits == 10 ) ? 10 : 8;
		set.range = firstProv.srcRange;
		set.rows.resize ( count );
		for ( int i = 0; i < count; i++ )
		{
			CsvPatchRow & row = set.rows[i];
			if ( set.measures[i].isValid() )
			{
				CColorProvenance prov = set.measures[i].GetProvenance();
				ColorRGBDisplay stim = set.measures[i].GetStimulusValue();
				row.patch = prov.patchNumber;
				row.name = prov.name;
				row.r = CsvPercentToCode ( stim[0], set.bits, set.range );
				row.g = CsvPercentToCode ( stim[1], set.bits, set.range );
				row.b = CsvPercentToCode ( stim[2], set.bits, set.range );
			}
			else
			{
				row.patch = i;
				row.r = row.g = row.b = 0;
			}
		}
	}
	else
	{
		// 2) usercolors.csv still describes this data (the pre-collection
		//    definition source) when it has a row for every reading; 3) otherwise
		//    rebuild one row per reading, from its stimulus where it kept one and
		//    a black placeholder where not: a set with fewer rows than readings
		//    hides them from the grid, and with none a sweep could erase them.
		CString userPath;
		std::vector<CsvPatchRow> rows;
		int bits = 8, range = CSV_RANGE_NONE;
		int nRows = -1;
		if ( ResolveCCSetPath ( USER, userPath, NULL ) )
			nRows = ReadCsvPatchRows ( userPath, rows, MAX_USER_CC_PATCH_SIZE, &bits, &range );
		if ( nRows >= count )
		{
			set.name = CsvSetNameFromPath ( userPath );
			set.srcPath = (LPCTSTR)userPath;
			set.bits = bits;
			set.range = range;
			set.rows = rows;
		}
		else
		{
			set.name = MigratedSetName ();
			set.rows.resize ( count );
			for ( int i = 0; i < count; i++ )
			{
				CsvPatchRow & row = set.rows[i];
				row.patch = i;
				row.r = row.g = row.b = 0;
				if ( set.measures[i].isValid() && set.measures[i].HasStimulusValue() )
				{
					ColorRGBDisplay stim = set.measures[i].GetStimulusValue();
					row.r = CsvPercentToCode ( stim[0], set.bits, set.range );
					row.g = CsvPercentToCode ( stim[1], set.bits, set.range );
					row.b = CsvPercentToCode ( stim[2], set.bits, set.range );
				}
			}
		}
	}

	LabelPatchRows ( set.rows, set.bits, set.range );
	m_userPatchSets.push_back ( set );
	m_activeUserSet = 0;
	// The band's readings are now this set's: the Summary names it, not "User".
	// An import that wraps them and then refreshes this same set (or stops on a
	// size or count check) activates nothing, so the text is rebuilt here.
	m_CCStr = GetCCStr();
}

void CMeasure::RelabelLoadedReadings()
{
	for ( int i = 0; i < m_cc24SatMeasureArray.GetSize(); i++ )
		RelabelReading ( m_cc24SatMeasureArray[i] );
	for ( int i = 0; i < m_cc24SatMeasureArray_master.GetSize(); i++ )
		RelabelReading ( m_cc24SatMeasureArray_master[i] );
	for ( size_t s = 0; s < m_userPatchSets.size(); s++ )
		for ( size_t i = 0; i < m_userPatchSets[s].measures.size(); i++ )
			RelabelReading ( m_userPatchSets[s].measures[i] );
}

CColor CMeasure::GetPrimary(int i) const
{ 
	return m_primariesArray[i]; 
} 

CColor CMeasure::GetRedPrimary() const 
{ 
	return GetPrimary(0);
} 

CColor CMeasure::GetGreenPrimary() const 
{ 
	return GetPrimary(1);
} 

CColor CMeasure::GetBluePrimary() const 
{ 
	return GetPrimary(2);
} 

CColor CMeasure::GetSecondary(int i) const 
{ 
	return m_secondariesArray[i]; 
} 

CColor CMeasure::GetYellowSecondary() const 
{ 
	return GetSecondary(0);
} 

CColor CMeasure::GetCyanSecondary() const 
{ 
	return GetSecondary(1);
} 

CColor CMeasure::GetMagentaSecondary() const 
{ 
	return GetSecondary(2);
} 

CColor CMeasure::GetAnsiBlack() const 
{ 
	CColor clr;

	clr = m_AnsiBlack; 

	return clr;
} 

CColor CMeasure::GetAnsiWhite() const 
{ 
	CColor clr;

	clr = m_AnsiWhite; 

	return clr;
} 

CColor CMeasure::GetOnOffBlack() const 
{ 
	CColor clr;

	clr = m_OnOffBlack; 

	return clr;
} 

CColor CMeasure::GetOnOffWhite() const 
{ 
	CColor clr;

	clr = m_OnOffWhite; 

	return clr;
} 

CColor CMeasure::GetGrayScaleWhite() const
{
	// A constructor placeholder in the top slot is no top (IsConstructorPlaceholder,
	// the one placeholder test).
	return GrayScaleWhite ( m_grayMeasureArray.GetData (), (int) m_grayMeasureArray.GetSize (), m_OnOffWhite, IsConstructorPlaceholder );
}

CColor CMeasure::GetGrayScaleBlack() const
{
	// The user's black override is the user's decision above both readings. The
	// test is the DOCUMENT's recorded decision, m_bOverRideBlack: loaded from the
	// file and refreshed from the preference by CheckBlackOverride at each sweep -
	// not the live preference. A gray scale swept under the override holds the
	// override black in slot 0 together with the lux measured beside it (the
	// sweep writes m_userBlack plus the lux there), so that slot is returned when
	// it holds the override black: valid, with NO raw value (the sweep writes no
	// raw reading for it) and the override's Y exactly. X and Z are not compared:
	// a pass re-derives them with other white-point constants, so the stored
	// slot does not hold m_userBlack's X/Z bit for bit, while Y is untouched. A
	// slot 0 with a raw value is a black measured before the override was turned
	// on and is not returned; m_userBlack (no lux) is returned then.
	if ( GrayScaleBlackIsOverride () )
	{
		if ( m_grayMeasureArray.GetSize () > 0 && SweepConfirmRule::IsSyntheticBlack ( m_grayMeasureArray[0], m_userBlack ) )
			return m_grayMeasureArray[0];
		return m_userBlack;
	}
	return GrayScaleBlack ( m_grayMeasureArray.GetData (), (int) m_grayMeasureArray.GetSize (), m_OnOffBlack );
}

CColor CMeasure::GetPrimeWhite() const
{
	CColor clr;

	clr = m_PrimeWhite;

	return clr;
}

// Scale from the internal HDR-10 reference convention (1.0 = 10000 nits, the
// scale GetRefSat/GetRefCC24Sat produce in mode 5) to the diffuse-white-
// relative convention their consumers normalise with (RefWhite = YWhite /
// tmWhite). With tone mapping the diffuse white is compressed, so the correct
// factor is 10000 / TONE-MAPPED white; without tone mapping this reduces to
// the legacy 105.95640 (= 10000 / 94.37844).
double CMeasure::GetHDRRefScale() const
{
	return GetHDRRefScaleOnGrid ( GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
}

// GetHDRRefScale with the diffuse white on the given grid: the scale a
// reference built on that grid carries (GetRefPrimaryOnGrid, UHDTV3/UHDTV4).
double CMeasure::GetHDRRefScaleOnGrid(bool b10bit, bool is16_235) const
{
	// mode-5 getL_EOTF is absolute PQ - it ignores White/Black entirely - so
	// pass noDataColor like the other ~13 tmWhite sites. (Reading
	// GetGray(GetGrayScaleSize()-1) here would be an unchecked, unguarded
	// CArray index into a possibly-empty gray array.)
	double tmWhite = TmDiffuseWhiteNits(noDataColor, noDataColor, b10bit, is16_235);
	if ( tmWhite <= 0.0 )
		tmWhite = 94.37844;
	return 10000. / tmWhite;
}

// The white the measures grid normalises saturation / color-checker dE by
// (UpdateGrid's YWhite source + GetItemText's HDR block): the MEASURED prime
// white, the ON/OFF white for the special 75%/plasma standards, or the
// grayscale top for the Mascior-style HDR CC sets. The <90% fallback (a
// primaries run made at reduced stimulus) is SDR- and COLOR-CHECKER-only in
// the grid, hence bCC.
//
// Consumers must normalise dE by THIS white, not by the theoretical
// TmDiffuseWhiteNits: both are self-consistent (a perfect measurement reads
// dE 0 either way, which is why the /accuracytest invariant cannot tell them
// apart), but they diverge as soon as the display's white misses its target -
// dE scales roughly with (YWhite / tmWhite)^(1/3), so a 3.5%-low white shifted
// the 3D viewer ~1% away from the grid before this was shared.
double CMeasure::GetColorDEWhiteY(bool bSpecial, bool bCC, bool bMasciorCC) const
{
	BOOL isHDR = ( GetConfig()->m_GammaOffsetType == 5 );

	// The > 0.0 test matters as much as isValid(): ColorTriplet::isValid only
	// rejects values below -1.0 (it is a FX_NODATA sentinel check), so a gray
	// top that measured - or was typed into the grid as - zero luminance is
	// "valid" with GetY() == 0. Returning it would skip the m_TargetMaxL
	// fallback below and hand every consumer a zero dE white, which the 3D
	// viewer turns into a 100x reference/marker mismatch and /accuracytest into
	// a 999 convention failure.
	if ( isHDR && bCC && bMasciorCC )
	{
		const CColor w = GetGrayScaleWhite();
		if ( w.isValid() && w.GetY() > 0.0 )
			return w.GetY();
	}

	CColor prime = GetPrimeWhite();
	CColor onoff = GetOnOffWhite();
	double yPrime = prime.isValid() ? prime.GetY() : 0.0;
	double yOnOff = onoff.isValid() ? onoff.GetY() : 0.0;

	// UpdateGrid's chain: prime white, falling back to on/off white, then to
	// m_TargetMaxL when neither was measured (MainView.cpp ~3708-3722). The
	// special standards read the on/off white directly and do NOT fall back to
	// prime - the grid goes straight from a missing on/off white to TargetMaxL.
	double y = bSpecial ? yOnOff : ( yPrime > 0.0 ? yPrime : yOnOff );
	// m_bOnOffWhiteMeasured, not isValid(): the constructor's placeholder passes
	// isValid() at m_TargetMaxL, so on a document with no grayscale or contrast
	// run this override used to swap a REAL prime white for a nominal 120 nits
	// whenever the display measured more than 10% below target -- which is most
	// of them, and exactly the state a standalone display profile starts in.
	if ( bCC && m_bOnOffWhiteMeasured && onoff.isValid() && !isHDR && yOnOff > 0.0 && yPrime / yOnOff < 0.9 )
		y = yOnOff;

	if ( y <= 0.0 )
		y = GetConfig()->m_TargetMaxL;
	return y;
}

// The WHOLE saturation / color-checker dE normalisation in one place: the dE
// white, the reference rescale, and the YWhiteRef that pairs with it.
// displayMode follows CMainView: 5..10 saturation sweeps, 11 color checker.
//
// This exists because the normalisation had been re-derived at roughly a dozen
// sites - the measures grid, the 3D viewer, three Export blocks, RGBLevelWnd,
// SatLumShiftView, the CIE tooltip and the /accuracytest harness - and they had
// already drifted apart twice: the viewer normalised by the THEORETICAL
// tone-mapped white where the grid uses the MEASURED one, and Export lost the
// grid's manual-generator carve-out. A dE ~ 0 self-test cannot see that class of
// split (it holds under any self-consistent normalisation), so the guard has to
// be structural: one definition, no copies.
//
// SCOPE: the unified (automatic-generator) convention. The measures grid keeps a
// legacy carve-out for the MANUAL generator - the Mascior disc's 92.254965-nit
// white, a fixed 105.95640 rescale, and an extra YWhite * 94.37844 / tmWhite -
// which is deliberately NOT modelled here, for two reasons. It is legacy the
// 2026-07 unification chose to leave alone, and it is not even expressible as a
// per-family normalisation: one of its branches keys off the patch's COLUMN
// (UHDTV2's last saturation step), so it cannot be hoisted out of a patch loop
// the way this can. Sites that must byte-match the grid's on-screen numbers for
// a disc capture (Export) therefore keep an explicit, commented DVD branch. The
// resulting grid-vs-viewer split is tracked by the manual-generator entries in
// /accuracytest's kKnownFails.
ColorDENorm CMeasure::GetColorDENorm(int displayMode, double whiteYOverride) const
{
	// 5..10 saturation, 11 color checker. Nothing else is modelled: the grid
	// normalises grayscale (0..4), primaries (1) and the profile cube (13)
	// differently, and silently handing one of those the SATURATION convention
	// would double-scale its reference (GetRefPrimary already applies
	// GetHDRRefScale internally). Assert rather than guess.
	ASSERT( displayMode >= 5 && displayMode <= 11 );

	CColorHCFRConfig * cfg = GetConfig();
	bool bCC      = ( displayMode == 11 );
	bool bSpecial = ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb );
	bool mascior  = ( bCC && IsMasciorCC(cfg->m_CCMode) );

	ColorDENorm n;
	// A white given by the caller (the list point white, GetListPointDENorm)
	// takes the place of GetColorDEWhiteY; everything below follows from it.
	n.whiteY    = ( whiteYOverride > 0.0 ) ? whiteYOverride : GetColorDEWhiteY(bSpecial, bCC, mascior);
	n.refWhite  = 1.0;
	n.markScale = 1.0;
	n.deScale   = 1.0;

	// SDR: references are already white-relative and the measured white does all
	// the work, so every scale stays 1.0.
	if ( cfg->m_GammaOffsetType != 5 )
		return n;

	// Mascior-style HDR CC sets keep their own convention: references land on the
	// HDR-100 scale and are normalised against the grayscale top (which
	// GetColorDEWhiteY already returned), with YWhiteRef 1.0.
	if ( mascior )
	{
		n.markScale = 100.;
		n.deScale   = 100.;
		return n;
	}

	// HDR-10: GetRefSat/GetRefCC24Sat produce the 1.0 = 10000 nits convention.
	// markScale brings that to diffuse-white-relative (tone-map aware, = the
	// legacy 105.95640 with tone mapping off); refWhite then expresses the
	// measured white against the same diffuse white.
	// ONE tmWhite for all three members, and it comes from GetHDRRefScale so that
	// its "<= 0 -> 94.37844" clamp applies to every one of them: refWhite is
	// whiteY / tmWhite, and tmWhite == 10000 / markScale by construction.
	// Recomputing TmDiffuseWhiteNits separately here (which this used to do) both
	// dropped that clamp on refWhite alone - making deScale != markScale /
	// refWhite in exactly the degenerate case the clamp exists for, i.e. the two
	// documented spellings of this struct disagreeing - and paid a second full
	// PQ/BT.2390 evaluation plus four CColor deep copies per call, for a number
	// that is only equal to markScale's because mode-5 getL_EOTF happens to
	// ignore White/Black.
	n.markScale = GetHDRRefScale();
	n.refWhite  = ( n.whiteY > 0.0 ) ? n.whiteY * n.markScale / 10000. : 1.0;
	// deScale == markScale / refWhite in every branch, including whiteY <= 0
	// (where refWhite is 1.0 and deScale falls back to markScale). Computed
	// directly so a zero white cannot become a division by zero here instead of
	// inside GetDeltaE.
	n.deScale   = ( n.whiteY > 0.0 ) ? 10000. / n.whiteY : n.markScale;
	return n;
}

// The primaries/secondaries page's dE normalisation (displayMode 1), from the
// prime white's Y. It had been copied into the measures grid, RGBLevelWnd, three
// Export blocks and /accuracytest; the copies drifted when P3/709-in-2020 joined
// the diffuse-white branch (95f0a4ec reached the grid only), which left the RGB
// levels pane and the PDF report up to ~10 dE off the grid for those standards
// in PQ. One definition now, as GetColorDENorm is for sat/CC.
//
// PQ only: the reference (GetRefPrimary/GetRefSecondary) is diffuse-white
// relative. Standards whose primaries sweep anchors at diffuse white (and the
// white column itself) normalise the measured white by the tone-mapped diffuse
// white; the others also rescale the measurement by 94.37844 / tmWhite. The
// manual generator keeps the Mascior disc's 92.254965-nit white (its level-502
// 50.0% patch) unless the diffuse white was moved.
PrimaryDENorm CMeasure::GetPrimaryDENorm(double yPrimeWhite, int nCol) const
{
	return GetPrimaryDENormOnGrid ( yPrimeWhite, nCol, GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
}

// For one stored reading: its column's patch is the same run's, on the same
// wire, as the diffuse white the reference is anchored to, so both take the
// grid of that reading's reference.
PrimaryDENorm CMeasure::GetPrimaryDENorm(double yPrimeWhite, int nCol, const CColor & reading) const
{
	const StampReferenceGridResult g = PrimaryColumnGrid ( nCol, reading );
	return GetPrimaryDENormOnGrid ( yPrimeWhite, nCol, g.b10bit, g.is16_235 );
}

double CMeasure::GetPrimaryHDRRefScale(int nCol, const CColor & reading) const
{
	const StampReferenceGridResult g = PrimaryColumnGrid ( nCol, reading );
	return GetHDRRefScaleOnGrid ( g.b10bit, g.is16_235 );
}

double CMeasure::GetPrimaryReadingDE(int nCol, const CColor & reading, const CColor & ref, double yPrimeWhite, bool itpWhiteFree, const CColorReference & bRef) const
{
	const PrimaryDENorm pn = GetPrimaryDENorm ( yPrimeWhite, nCol, reading );
	const double s = GetPrimaryHDRRefScale ( nCol, reading );
	return reading.GetDeltaE ( DEItpSpendYWhite ( itpWhiteFree, s, pn.yWhite ), ref, DEItpSpendYWhiteRef ( itpWhiteFree, s, pn.refWhite ),
							   bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
}

PrimaryDENorm CMeasure::GetPrimaryDENormOnGrid(double yPrimeWhite, int nCol, bool b10bit, bool is16_235) const
{
	CColorHCFRConfig * cfg = GetConfig();
	PrimaryDENorm n;
	n.yWhite   = yPrimeWhite;
	n.refWhite = 1.0;
	n.gwWeight = ( cfg->m_GammaOffsetType == 5 ) ? 3 : cfg->gw_Weight;
	if ( cfg->m_GammaOffsetType != 5 )
		return n;

	CColor White = GetGrayScaleWhite();
	CColor Black = GetGrayScaleBlack();
	bool bDiffuseAnchored = IsPrimaryDiffuseAnchored ( nCol );
	double tmWhite;
	if ( cfg->GetGeneratorType() == CColorHCFRConfig::enumManual )
	{
		tmWhite = getL_EOTF(0.50, White, Black, cfg->m_GammaRel, cfg->m_Split, 5, cfg->m_DiffuseL,
							cfg->m_MasterMinL, cfg->m_MasterMaxL, cfg->m_TargetMinL, cfg->m_TargetMaxL,
							cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
							cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1) * 100.0;
		if ( bDiffuseAnchored )
		{
			bool shiftDiffuse = ( fabs(cfg->m_DiffuseL - 94.0) > 0.5 );
			n.refWhite = yPrimeWhite / ( !shiftDiffuse ? 92.254965 : tmWhite );
			return n;
		}
	}
	else
	{
		tmWhite = TmDiffuseWhiteNits(White, Black, b10bit, is16_235);
		if ( bDiffuseAnchored )
		{
			n.refWhite = yPrimeWhite / tmWhite;
			return n;
		}
	}
	n.refWhite = yPrimeWhite / tmWhite;
	n.yWhite   = yPrimeWhite * 94.37844 / tmWhite;
	return n;
}

bool CMeasure::IsPrimaryDiffuseAnchored(int nCol) const
{
	ColorStandard standard = GetColorReference().m_standard;
	return ( standard == UHDTV2 || standard == HDTV || standard == UHDTV
			 || standard == UHDTV3 || standard == UHDTV4 || nCol == 7 );
}

// The facts DEItpReferenceKnown needs, from the configuration. The rule, and
// why each reference is or is not established in cd/m2, is in DeltaEITP.h.
bool CMeasure::IsDEFigureShown(int kind, int nCol, bool manualConvention) const
{
	CColorHCFRConfig * cfg = GetConfig();
	return DEFigureShownFor ( cfg->m_dE_form, kind, cfg->m_GammaOffsetType == 5,
							  manualConvention && cfg->GetGeneratorType() == CColorHCFRConfig::enumManual,
							  IsMasciorCC ( cfg->m_CCMode ), DEItpPrimaryTargetKnown ( GetColorReference().m_standard, nCol ) );
}

bool CMeasure::IsDEWhiteFree(int kind, int nCol, bool manualConvention) const
{
	CColorHCFRConfig * cfg = GetConfig();
	return DEItpWhiteFree ( cfg->m_dE_form, kind, cfg->m_GammaOffsetType == 5,
						   manualConvention && cfg->GetGeneratorType() == CColorHCFRConfig::enumManual,
						   IsMasciorCC ( cfg->m_CCMode ), DEItpPrimaryTargetKnown ( GetColorReference().m_standard, nCol ) );
}

/////////////////////////////////////////////////////////////////////////////
// The measures grid's dE figure for one reading (GridDEFigure), for a view
// that shows the same reading elsewhere: the CIE chart's hover. Each function
// is UpdateGrid's set-up for its page (the reading, its reference, YWhite)
// followed by GetItemText's dE cell for it (the whites, the reference
// standard, the gray-world weight, dE ITP's white-free spend), and the shown
// rule of the page's dE row (bPageRowBlank / bItpRefill). The view prints the
// result and computes nothing of its own, so one reading has one dE.
/////////////////////////////////////////////////////////////////////////////

// GetItemText's bRef: the container for a subset carried in BT.2020, Rec.709
// for the special 75% / plasma standards, else the active reference.
static CColorReference GridDEColorReference()
{
	const CColorReference & active = GetColorReference();
	if ( active.m_standard == UHDTV3 || active.m_standard == UHDTV4 )
		return ContainerTransportReference ( active );
	if ( active.m_standard == HDTVa || active.m_standard == HDTVb )
		return CColorReference ( HDTV );
	return active;
}

// GetItemText's dE (and its dL / dC / dH) on the arguments it passes.
static GridDEFigure GridDEFigureFor ( const CColor & c, double YWhite, const CColor & ref, double YWhiteRef,
									  const CColorReference & cref, bool isGS, int gw )
{
	GridDEFigure f;
	const int form = GetConfig()->m_dE_form;
	f.shown = true;
	f.dE = c.GetDeltaE ( YWhite, ref, YWhiteRef, cref, form, isGS, gw );
	f.dL = c.GetDeltaLCH ( YWhite, ref, YWhiteRef, cref, form, isGS, gw, f.dC, f.dH );
	return f;
}

ColorDENorm CMeasure::GetGridColorDENorm(int displayMode, int nCol, double whiteYOverride) const
{
	CColorHCFRConfig * cfg = GetConfig();
	ColorDENorm n = GetColorDENorm ( displayMode, whiteYOverride );
	if ( cfg->m_GammaOffsetType != 5 || cfg->GetGeneratorType() != CColorHCFRConfig::enumManual )
		return n;
	// The manual generator in PQ: UpdateGrid carries the reference at the fixed
	// 105.95640 (x 100 for a Mascior set, which it checks first), and
	// GetItemText's DVD branch (checked before its Mascior one) normalizes
	// UpdateGrid's white by the disc's 0.50-code white: YWhiteRef = W / tm, and
	// YWhite = W * 94.37844 / tm except on the saturation pages of the standards
	// whose sweep anchors at diffuse white (UHDTV2's last step, HDTV, UHDTV).
	const bool bCC = ( displayMode == 11 );
	const bool bSpecial = ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb );
	const double y = ( whiteYOverride > 0.0 ) ? whiteYOverride : GetColorDEWhiteY ( bSpecial, bCC, false );
	const double tmWhite = getL_EOTF ( 0.50, GetGrayScaleWhite(), GetGrayScaleBlack(), cfg->m_GammaRel, cfg->m_Split, 5, cfg->m_DiffuseL,
									   cfg->m_MasterMinL, cfg->m_MasterMaxL, cfg->m_TargetMinL, cfg->m_TargetMaxL,
									   cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
									   cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1 ) * 100.0;
	const ColorStandard cstd = GetColorReference().m_standard;
	const bool anchored = ( ( cstd == UHDTV2 && nCol == GetSaturationSize() ) || cstd == HDTV || cstd == UHDTV ) && ! bCC;
	n.markScale = ( bCC && IsMasciorCC ( cfg->m_CCMode ) ) ? 100. : 105.95640;
	n.refWhite  = y / tmWhite;
	n.whiteY    = anchored ? y : y * 94.37844 / tmWhite;
	n.deScale   = n.markScale / n.refWhite;
	return n;
}

GridDEFigure CMeasure::GetGrayPageDE(int i, double gammaOffset) const
{
	GridDEFigure f;
	CColorHCFRConfig * cfg = GetConfig();
	const int nCol = i + 1;
	if ( i < 0 || i >= GetGrayScaleSize() || ! IsDEFigureShown ( DEItpKindForDisplayMode ( 0, false ), nCol, true ) )
		return f;
	const CColor c = GetGray ( i );
	if ( ! c.isValid() )
		return f;
	// UpdateGrid mode 0: YWhite is the gray scale's white, else m_TargetMaxL
	const CColor White = GetGrayScaleWhite();
	const CColor Black = GetGrayScaleBlack();
	double YWhite = White.isValid() ? White [ 1 ] : cfg->m_TargetMaxL;
	CColor ref = GetColorReference().GetWhite();
	if ( cfg->m_dE_gray > 0 || cfg->m_dE_form == 5 )
	{
		int mode = cfg->m_GammaOffsetType;
		if ( cfg->m_colorStandard == sRGB )
			mode = 99;
		double valy;
		if ( mode >= 4 )
		{
			const double valx = GetGrayReadingProp ( GRAY_SERIES_GRAYSCALE, i );
			valy = getL_EOTF ( valx, White, Black, cfg->m_GammaRel, cfg->m_Split, mode, cfg->m_DiffuseL, cfg->m_MasterMinL, cfg->m_MasterMaxL,
							   cfg->m_TargetMinL, cfg->m_TargetMaxL, cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
							   cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1 );
			valy = min ( valy, cfg->m_TargetMaxL );
		}
		else
		{
			const double valx = ( GetGrayReadingProp ( GRAY_SERIES_GRAYSCALE, i ) + gammaOffset ) / ( 1.0 + gammaOffset );
			valy = pow ( valx, cfg->m_useMeasuredGamma ? cfg->m_GammaAvg : cfg->m_GammaRef );
			if ( mode == 1 )	// black compensation target
				valy = ( Black.GetY() + ( valy * ( YWhite - Black.GetY() ) ) ) / YWhite;
		}
		ColorxyY tmpColor ( GetColorReference().GetWhite() );
		tmpColor[2] = ( mode == 5 ) ? valy * 100. / YWhite : valy;
		if ( cfg->m_dE_gray == 2 || cfg->m_dE_form == 5 )
			tmpColor[2] = c [ 1 ] / YWhite;	// perfect gamma
		ref.SetxyYValue ( tmpColor );
	}
	else
		YWhite = c [ 1 ];	// relative Y: chromaticity only
	const int gw = ( cfg->m_GammaOffsetType == 5 ) ? 3 : cfg->gw_Weight;
	if ( nCol == 1 )
	{
		// black: GetItemText's dE against BlackTargetReference, for a patch
		// with light in it
		if ( ! HasMeasuredLight ( c.GetY() ) )
			return f;
		const CColor blackRef = BlackTargetReference ( c, YWhite, ref, GetColorReference().GetWhite() );
		if ( ! blackRef.isValid() )
			return f;
		return GridDEFigureFor ( c, YWhite, blackRef, 1.0, GetColorReference(), true, gw );
	}
	return GridDEFigureFor ( c, YWhite, ref, 1.0, GetColorReference(), true, gw );
}

GridDEFigure CMeasure::GetPrimaryPageDE(int j) const
{
	GridDEFigure f;
	if ( j < 0 || j > 5 )
		return f;
	const int nCol = j + 1;
	ListPrimarySet set[2];
	PrimarySetChoice choice[2];
	choice[0] = GetShownPrimaryChoice ( false, & set[0] );
	choice[1] = GetShownPrimaryChoice ( true, & set[1] );
	// the page's white (PrimaryPageWhite): the chosen one, else the prime chain
	CColor pageWhite;
	const ShownWhiteSource ws = GetShownPrimaryWhiteSource ( & pageWhite );
	const bool bChosen = ShownWhiteIsChosen ( ws );
	const bool bNoWhite = ( ws == SHOWN_WHITE_NONE );
	const bool sec = ( j >= 3 );
	const PrimaryPageColumnRead read = PrimaryPageColumnSource ( j, choice[0], choice[1] );
	const CColor c = ( read == PRIMARY_PAGE_DEDICATED ) ? ( sec ? GetSecondary ( j - 3 ) : GetPrimary ( j ) )
														: set[sec ? 1 : 0].entries[j].reading;
	const CColor ref = ( read == PRIMARY_PAGE_LIST_NO_REF ) ? noDataColor
														   : ( sec ? GetRefSecondary ( j - 3, c ) : GetRefPrimary ( j, c ) );
	const int kind = DEItpKindForDisplayMode ( 1, false );
	const bool bWhiteFree = IsDEWhiteFree ( kind, nCol, true );
	if ( ! PrimaryPageDEShown ( PrimaryPageColumnSource ( j, choice[0], choice[1], bChosen, bNoWhite ),
								IsDEFigureShown ( kind, nCol, true ), bWhiteFree )
		 || ! c.isValid() || ! ref.isValid() )
		return f;
	// UpdateGrid mode 1: the prime white, else the on/off white, else
	// m_TargetMaxL; the chosen white in their place when there is one
	const CColor pw = GetPrimeWhite();
	const CColor ow = GetOnOffWhite();
	double YWhite = pw.isValid() ? pw [ 1 ] : ( ow.isValid() ? ow [ 1 ] : -1.0 );
	if ( YWhite == -1.0 )
		YWhite = GetConfig()->m_TargetMaxL;
	if ( bChosen )
		YWhite = pageWhite [ 1 ];
	// the reading's own diffuse white, on the grid its reference uses
	const PrimaryDENorm pn = GetPrimaryDENorm ( YWhite, nCol, c );
	const double s = GetPrimaryHDRRefScale ( nCol, c );
	return GridDEFigureFor ( c, DEItpSpendYWhite ( bWhiteFree, s, pn.yWhite ), ref, DEItpSpendYWhiteRef ( bWhiteFree, s, pn.refWhite ),
							 GridDEColorReference(), false, pn.gwWeight );
}

// The saturation and color checker pages' cell: the reference carried at the
// page's scale, the page's whites, dE ITP's white-free spend.
static GridDEFigure GridColorPageDE ( const CColor & c, const CColor & rawRef, const ColorDENorm & n, bool whiteFree, double hdrRefScale )
{
	CColor ref = rawRef;
	ref.SetX ( rawRef.GetX() * n.markScale );
	ref.SetY ( rawRef.GetY() * n.markScale );
	ref.SetZ ( rawRef.GetZ() * n.markScale );
	double yw = n.whiteY, ywr = n.refWhite;
	DEItpSpendWhites ( whiteFree, hdrRefScale, yw, ywr );
	return GridDEFigureFor ( c, yw, ref, ywr, GridDEColorReference(), false, GetConfig()->m_GammaOffsetType == 5 ? 3 : GetConfig()->gw_Weight );
}

GridDEFigure CMeasure::GetSatPageDE(int hue, int i) const
{
	GridDEFigure f;
	const int N = GetSaturationSize();
	if ( hue < 0 || hue > 5 || i < 0 || i >= N )
		return f;
	const int displayMode = 5 + hue;
	const int nCol = i + 1;
	const int kind = DEItpKindForDisplayMode ( displayMode, false );
	CColor c;
	switch ( hue )
	{
		case 0: c = GetRedSat ( i ); break;
		case 1: c = GetGreenSat ( i ); break;
		case 2: c = GetBlueSat ( i ); break;
		case 3: c = GetYellowSat ( i ); break;
		case 4: c = GetCyanSat ( i ); break;
		default: c = GetMagentaSat ( i ); break;
	}
	const bool bSpecial = ( GetConfig()->m_colorStandard == HDTVa || GetConfig()->m_colorStandard == HDTVb );
	const CColor raw = GetRefSat ( hue, (double)i / (double)( N - 1 ), bSpecial );
	if ( ! IsDEFigureShown ( kind, nCol, true ) || ! c.isValid() || ! raw.isValid() )
		return f;
	return GridColorPageDE ( c, raw, GetGridColorDENorm ( displayMode, nCol ), IsDEWhiteFree ( kind, nCol, true ), GetHDRRefScale() );
}

GridColorPageContext CMeasure::GetColorCheckerPageDEContext() const
{
	// Nothing here depends on the column: on the color checker page
	// GetGridColorDENorm's column test (a saturation sweep's last step) and
	// the dE ITP rule's (the primaries' white column) do not apply.
	GridColorPageContext ctx;
	const int kind = DEItpKindForDisplayMode ( 11, false );
	// The patch-list page (the user set): the list point white in UpdateGrid's
	// chain's place when the rule chooses one; with none, no dE but where dE
	// ITP needs no white. Every other set: the chain.
	double whiteY = 0.0;
	if ( GetConfig()->m_CCMode == USER )
	{
		CColor listWhite;
		const ShownWhiteSource ws = GetListPointWhiteSource ( & listWhite );
		if ( ShownWhiteIsChosen ( ws ) )
			whiteY = listWhite [ 1 ];
		ctx.listNoWhite = ( ws == SHOWN_WHITE_NONE );
	}
	ctx.norm = GetGridColorDENorm ( 11, 0, whiteY );
	ctx.figureShown = IsDEFigureShown ( kind, 0, true );
	ctx.whiteFree = IsDEWhiteFree ( kind, 0, true );
	ctx.hdrRefScale = GetHDRRefScale();
	return ctx;
}

GridDEFigure CMeasure::GetColorCheckerPageDE(int i, const GridColorPageContext & ctx)
{
	GridDEFigure f;
	const CColor c = GetCC24Sat ( i );
	CColor raw;
	GetRefCC24Sat ( i, raw );
	if ( ! PatchListPointDEShown ( ctx.listNoWhite, ctx.figureShown, ctx.whiteFree ) || ! c.isValid() || ! raw.isValid() )
		return f;
	return GridColorPageDE ( c, raw, ctx.norm, ctx.whiteFree, ctx.hdrRefScale );
}

// UpdateGrid case 2: each free measure on its own - no white match, the gray
// scale's white, no tint or reference carried over from the columns before
// it. The one free-measures rule (GetFreeMeasureReference) picks the
// reference: a gray takes the gray branch at the level its stamp, else its
// column, gives it; a reading not displayed near the white is a white-balance
// reading, the white at its own luminance (chromaticity only, whatever
// m_dE_gray says); a color the reference of its stimulus or of the 100%
// primary or secondary it matches; anything else none. A color under PQ is
// judged on the rule's white basis (FreeMeasureReference::hdrColorBasis: the
// primaries and saturation pages' whites) instead of the gray scale's white.
FreeMeasurePageSetup CMeasure::GetFreeMeasurePageSetup(int i, double gammaOffset) const
{
	FreeMeasurePageSetup s;
	CColorHCFRConfig * cfg = GetConfig();
	const CColor White = GetGrayScaleWhite();
	const CColor Black = GetGrayScaleBlack();
	// UpdateGrid's YWhiteGray: the gray scale's white, else m_TargetMaxL
	double YWhite = White.isValid() ? White [ 1 ] : cfg->m_TargetMaxL;
	// the level a reading without a stamped drive is given: its column's
	const double x = ArrayIndexToGrayLevel ( i, GetMeasurementsSize(), cfg->m_bUseRoundDown, cfg->GetUse10bitLevels(), cfg->GetRGB16_235() );
	s.reading = GetMeasurement ( i );
	s.ref = GetFreeMeasureReference ( s.reading );
	if ( s.ref.kind == FREE_REF_GRAY )
	{
		s.specialRef = false;
		s.isGS = true;
		s.reference = GetColorReference().GetWhite();
		double valy;
		ColorxyY tmpColor ( GetColorReference().GetWhite() );
		int mode = cfg->m_GammaOffsetType;
		if ( cfg->m_colorStandard == sRGB )
			mode = 99;
		if ( mode >= 4 )
		{
			const double valx = ReadingGrayProp ( s.reading, x, cfg->m_bUseRoundDown, cfg->GetUse10bitLevels(), cfg->GetRGB16_235() );
			valy = getL_EOTF ( valx, White, Black, cfg->m_GammaRel, cfg->m_Split, mode, cfg->m_DiffuseL, cfg->m_MasterMinL, cfg->m_MasterMaxL,
							   cfg->m_TargetMinL, cfg->m_TargetMaxL, cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
							   cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1 );
		}
		else
		{
			const double valx = ( ReadingGrayProp ( s.reading, x, cfg->m_bUseRoundDown, cfg->GetUse10bitLevels(), cfg->GetRGB16_235() ) + gammaOffset ) / ( 1.0 + gammaOffset );
			valy = pow ( valx, cfg->m_useMeasuredGamma ? cfg->m_GammaAvg : cfg->m_GammaRef );
			if ( mode == 1 )	// black compensation target
				valy = ( Black.GetY() + ( valy * ( YWhite - Black.GetY() ) ) ) / YWhite;
		}
		if ( mode == 5 )
			tmpColor[2] = valy * 100. / YWhite;
		else
			tmpColor[2] = valy;
		s.grayTarget = tmpColor;
		if ( cfg->m_dE_gray > 0 || cfg->m_dE_form == 5 )
		{
			if ( cfg->m_dE_gray == 2 || cfg->m_dE_form == 5 )
				tmpColor[2] = s.reading [ 1 ] / YWhite;	// perfect gamma
			s.reference.SetxyYValue ( tmpColor );
		}
		else
			YWhite = s.reading [ 1 ];	// relative Y: chromaticity only
	}
	else if ( s.ref.kind == FREE_REF_WHITE_BALANCE )
	{
		s.specialRef = false;
		s.isGS = true;
		s.reference = WhiteBalanceReference ( GetColorReference().GetWhite(), s.reading [ 1 ], YWhite );
	}
	else if ( s.ref.kind == FREE_REF_COLOR )
	{
		s.reference = s.ref.reference;
		if ( s.ref.hdrColorBasis )
		{
			YWhite = s.ref.yWhite;
			s.refWhite = s.ref.refWhite;
		}
	}
	s.yWhite = YWhite;
	return s;
}

// The free-measures page's dE cell (GetItemText, display mode 2) on the
// set-up above: a gray or white-balance reading on the gray branch (no white
// spend; a free measure is never the black column), a color on the color
// branch (its reference already carried at the page's scale, its whites the
// set-up's yWhite / refWhite; dE ITP's white-free spend), and the row blank
// where dE ITP's reference is not established in cd/m2.
GridDEFigure CMeasure::GetFreeMeasurePageDE(int i, double gammaOffset) const
{
	GridDEFigure f;
	if ( i < 0 || i >= GetMeasurementsSize() )
		return f;
	const int nCol = i + 1;
	const FreeMeasurePageSetup s = GetFreeMeasurePageSetup ( i, gammaOffset );
	if ( ! IsDEFigureShown ( DEItpKindForDisplayMode ( 2, ! s.specialRef ), nCol, true )
		 || ! s.reading.isValid() || ! s.reference.isValid() )
		return f;
	const int gw = ( GetConfig()->m_GammaOffsetType == 5 ) ? 3 : GetConfig()->gw_Weight;
	if ( s.isGS )
		return GridDEFigureFor ( s.reading, s.yWhite, s.reference, 1.0, GetColorReference(), true, gw );
	const bool bWhiteFree = IsDEWhiteFree ( DEItpKindForDisplayMode ( 2, false ), nCol, true );
	const double sc = GetHDRRefScale();
	return GridDEFigureFor ( s.reading, DEItpSpendYWhite ( bWhiteFree, sc, s.yWhite ), s.reference, DEItpSpendYWhiteRef ( bWhiteFree, sc, s.refWhite ),
							 GridDEColorReference(), false, gw );
}

// The measures grid's luminance rows for one reading: GetItemText's luminance
// block (components 5/6, 7/8 with a data reference document) and the rows
// UpdateGrid blanks, for a view that shows the grid's figure (the 3D viewer).
GridLumaPage CMeasure::GetGridLumaPage(int displayMode, int nCol, const CColor * pReading) const
{
	GridLumaPage page;
	CColorHCFRConfig * cfg = GetConfig();
	const bool pq = ( cfg->m_GammaOffsetType == 5 );
	const bool DVD = ( cfg->GetGeneratorType() == CColorHCFRConfig::enumManual );
	const bool isHDR = pq && ( displayMode == 1 || ( displayMode >= 5 && displayMode <= 11 ) );
	if ( ! ( displayMode == 1 || ( displayMode >= 5 && displayMode <= 11 ) ) )
		return page;

	// UpdateGrid's blanks: the primaries page's rows its column cannot fill
	// (PrimaryPageCellShown; the luminance rows are components 5 and 6 without
	// a data reference document, 7 and 8 with one, the same rule), the
	// patch-list page's white-relative rows with no list white (outside HDR10).
	CColor listWhite = noDataColor;
	bool bListChosen = false;
	if ( displayMode == 1 )
	{
		CColor pageWhite;
		const ShownWhiteSource ws = GetShownPrimaryWhiteSource ( & pageWhite );
		const PrimaryPageColumnRead read = PrimaryPageColumnSource ( nCol - 1, GetShownPrimaryChoice ( false, NULL ), GetShownPrimaryChoice ( true, NULL ),
																	 ShownWhiteIsChosen ( ws ), ws == SHOWN_WHITE_NONE );
		if ( ! PrimaryPageCellShown ( read, 5, false ) || ! PrimaryPageCellShown ( read, 6, false ) )
			return page;
	}
	if ( displayMode == 11 && cfg->m_CCMode == USER )
	{
		const ShownWhiteSource ws = GetListPointWhiteSource ( & listWhite );
		bListChosen = ShownWhiteIsChosen ( ws );
		if ( ws == SHOWN_WHITE_NONE && PatchListRowUsesWhite ( 5, false, pq ) )
			return page;
	}

	// The reference luminance as the page carries it (UpdateGrid's HDR10
	// scale of the color checker reference; GetItemText's of the saturation one).
	if ( pq && displayMode >= 5 && displayMode <= 10 )
		page.refScale = DVD ? 105.95640 : GetHDRRefScale();
	else if ( pq && displayMode == 11 )
		page.refScale = IsMasciorCC ( cfg->m_CCMode ) ? 100. : ( DVD ? 105.95640 : GetHDRRefScale() );

	// The page's white (GetItemText): the prime white (the shown white on the
	// primaries page), a gray when it is missing in HDR10, else the gray
	// scale's white; the on/off white for the special standards and for a
	// primaries run below 90% on the SDR color checker; the list point white.
	const CColor White = GetGrayScaleWhite();
	const CColor Black = GetGrayScaleBlack();
	CColor white = GetPrimeWhite();
	if ( displayMode == 1 )
		white = GetShownPrimaryWhite ( white );
	if ( ! white.isValid() && isHDR && GetGrayScaleSize() > 0 )
		white = GetGray ( ( GetGrayScaleSize() - 1 ) / 2 );
	if ( ! white.isValid() )
		white = GetGrayScaleWhite();
	if ( displayMode > 4 && ( cfg->m_colorStandard == HDTVa || cfg->m_colorStandard == HDTVb ) )
		white = GetOnOffWhite();
	if ( IsOnOffWhiteMeasured() && GetOnOffWhite().isValid() )
		if ( ( GetPrimeWhite()[1] / GetOnOffWhite()[1] < 0.9 ) && displayMode == 11 && ! pq )
			white = GetOnOffWhite();
	if ( displayMode == 11 && cfg->m_CCMode == USER && bListChosen && listWhite.isValid() && ! isHDR )
		white = listWhite;
	if ( isHDR )
	{
		const ColorStandard cstd = GetColorReference().m_standard;
		const bool shiftDiffuse = ( abs ( cfg->m_DiffuseL - 94.0 ) > 0.5 );	// GetItemText's own spelling
		double tmWhite = TmDiffuseWhiteNits ( White, Black );
		// The primaries page's white for one reading: its own run's diffuse
		// white, on the grid its reference uses.
		if ( displayMode == 1 && pReading )
		{
			const StampReferenceGridResult g = PrimaryColumnGrid ( nCol, *pReading );
			tmWhite = TmDiffuseWhiteNits ( White, Black, g.b10bit, g.is16_235 );
		}
		if ( DVD )
		{
			tmWhite = getL_EOTF ( 0.50, White, Black, cfg->m_GammaRel, cfg->m_Split, 5, cfg->m_DiffuseL, cfg->m_MasterMinL, cfg->m_MasterMaxL,
								  cfg->m_TargetMinL, cfg->m_TargetMaxL, cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
								  cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1 ) * 100.0;
			if ( displayMode == 1 )
			{
				if ( cstd == UHDTV || cstd == UHDTV2 || cstd == HDTV || cstd == UHDTV3 || cstd == UHDTV4 || nCol == 7 )
					white.SetY ( ! shiftDiffuse ? 92.254965 : tmWhite );
				else
					white.SetY ( 94.37844 );
			}
			else
			{
				if ( ( ( cstd == UHDTV2 && nCol == GetSaturationSize() ) || cstd == HDTV || cstd == UHDTV ) && displayMode != 11 )
					white.SetY ( 92.25496 );
				else
					white.SetY ( 94.37844 );
			}
		}
		else
		{
			if ( displayMode == 1 )
			{
				if ( cstd == UHDTV2 || cstd == HDTV || cstd == UHDTV || cstd == UHDTV3 || cstd == UHDTV4 || nCol == 7 )
					white.SetY ( tmWhite );
				else
					white.SetY ( 94.37844 );
			}
			else if ( IsMasciorCC ( cfg->m_CCMode ) && displayMode == 11 )
				white.SetY ( GetGrayScaleWhite().GetY() );
			else
				white.SetY ( tmWhite );
		}
	}

	page.white = white;
	page.isHDR = isHDR;
	page.valid = true;
	return page;
}

GridLumaRows CMeasure::GetGridColorLumaRows(int displayMode, int nCol, const CColor & reading, double refLuma) const
{
	return GetGridColorLumaRows ( GetGridLumaPage ( displayMode, nCol, & reading ), displayMode, nCol, reading, refLuma );
}

GridLumaRows CMeasure::GetGridColorLumaRows(const GridLumaPage & page, int displayMode, int nCol, const CColor & reading, double refLuma) const
{
	GridLumaRows f;
	if ( ! page.valid )
		return f;
	const CColor & white = page.white;
	refLuma = refLuma * page.refScale;
	const bool prefer = ( GetConfig()->m_bPreferLuxmeter != FALSE );
	const int limit = ( displayMode > 11 || displayMode < 5 ) ? 7 : ( MAX_USER_CC_PATCH_SIZE + 1 );
	if ( ! ( ( nCol < limit || ( nCol == 7 && page.isHDR ) ) && white.isValid() && white.GetPreferedLuxValue ( prefer ) > 0.0001 ) )
		return f;
	// Both rows need a reading (GetItemText's outer test for them).
	if ( ! reading.isValid() )
		return f;
	f.shown = true;
	f.targetY = GridColorTargetY ( white.GetPreferedLuxValue ( prefer ), refLuma );
	f.targetLux = ( prefer && white.HasLuxValue() );
	f.hasDelta = true;
	FormatGridDeltaL ( reading.GetPreferedLuxValue ( prefer ), white.GetPreferedLuxValue ( prefer ), refLuma, f.deltaL, (int) sizeof ( f.deltaL ) );
	return f;
}

GridLumaRows CMeasure::GetGridGrayLumaRow(int displayMode, int nCol, double gammaOffset) const
{
	GridLumaRows f;
	CColorHCFRConfig * cfg = GetConfig();
	if ( displayMode != 0 && displayMode != 3 && displayMode != 4 )
		return f;
	const int size = ( displayMode == 0 ) ? GetGrayScaleSize() : ( displayMode == 3 ? GetNearBlackScaleSize() : GetNearWhiteScaleSize() );
	if ( nCol < 1 || nCol > size )
		return f;
	const CColor White = GetGrayScaleWhite();
	const CColor Black = ( displayMode != 3 ) ? GetGrayScaleBlack() : GetNearBlack ( 0 );
	if ( ! White.isValid() || ! Black.isValid() )
		return f;
	const double yblack = ( cfg->m_GammaOffsetType == 1 ) ? Black.GetY() : 0.0;
	const GraySeries series = ( displayMode == 0 ) ? GRAY_SERIES_GRAYSCALE : ( displayMode == 3 ? GRAY_SERIES_NEAR_BLACK : GRAY_SERIES_NEAR_WHITE );
	double valx = GetGrayReadingProp ( series, nCol - 1 );
	int mode = cfg->m_GammaOffsetType;
	if ( cfg->m_colorStandard == sRGB )
		mode = 99;
	double curve;
	if ( mode >= 4 )
		curve = getL_EOTF ( valx, White, Black, cfg->m_GammaRel, cfg->m_Split, mode, cfg->m_DiffuseL, cfg->m_MasterMinL, cfg->m_MasterMaxL,
							cfg->m_TargetMinL, cfg->m_TargetMaxL, cfg->m_useToneMap, FALSE, cfg->m_TargetSysGamma,
							cfg->m_BT2390_BS, cfg->m_BT2390_WS, cfg->m_BT2390_WS1 );
	else
	{
		if ( displayMode == 0 )
			valx = ( valx + gammaOffset ) / ( 1.0 + gammaOffset );
		curve = pow ( valx, cfg->m_useMeasuredGamma ? ( cfg->m_GammaAvg ) : ( cfg->m_GammaRef ) );
	}
	f.shown = true;
	f.targetY = GrayTargetYFromCurve ( mode, curve, White.GetY(), yblack );
	return f;
}

CColor CMeasure::GetMeasurement(int i) const
{
	return m_measurementsArray[i]; 
} 

void CMeasure::AppendMeasurements(const CColor & aColor, int isPrimary, int last_minCol) 
{
	if (m_measurementsArray.GetSize() >= m_nbMaxMeasurements )
		m_measurementsArray.RemoveAt(0,1); 
	
	// Using a pointer here is a workaround for a VC++ 6.0 bug, which uses Matrix copy constructor instead of CColor one when using a const CColor ref.
	CColor * pColor = (CColor *) & aColor;
	m_measurementsArray.InsertAt(m_measurementsArray.GetSize(),*pColor); 

	m_isModified=TRUE; 

	FreeMeasurementAppended(isPrimary, last_minCol); 
}

// Shared by GetRefPrimary/GetRefSecondary: turn the analog primary/secondary
// XYZ into the reference the wire actually produces. Plain standards send
// pure 0/100% codes - exact on every grid and under any gamma - so the analog
// color IS the wire-exact reference. The special 75%-style standards send
// fractional codes that must be grid-quantized and decoded: HDTVa/b decode
// the actual hardcoded wire tables (in the HDTV space the sensor/dE path
// uses); CC6 (no wire table) keeps the analog encode->quantize->decode
// chain. 'idx' is the patch index (0-2 primaries, 3-5 secondaries).
// HDR modes 5/7 keep the analog reference (patch levels are recalculated at
// measure time; legacy behavior). Window Intensity is deliberately NOT
// modeled - it dims the measured white anchor equally and cancels in the
// white-relative dE (see the note above TmDiffuseWhiteNits).
static CColor WireModeledPrimaryReference ( const CMeasure & measure, const ColorXYZ & xyz, const CColorReference & cRef, int idx, bool b10, bool lim )
{
	int mode = GetConfig()->m_GammaOffsetType;
	if (GetConfig()->m_colorStandard == sRGB) mode = 99;
	bool isSpecial = ( cRef.m_standard == HDTVa || cRef.m_standard == HDTVb || cRef.m_standard == CC6 );

	if ( !isSpecial || mode == 5 || mode == 7 )
		return xyz;

	CColor White, Black;
	if ( measure.GetGray(0).isValid() )
	{
		White = measure.GetGrayScaleWhite ();
		Black = measure.GetGrayScaleBlack();
	}
	double gamma = GetConfig()->m_useMeasuredGamma ? GetConfig()->m_GammaAvg : GetConfig()->m_GammaRef;

	const double (*pWire)[3] = ( cRef.m_standard == HDTVa ) ? kHDTVaWireCodes
							 : ( cRef.m_standard == HDTVb ) ? kHDTVbWireCodes : NULL;

	CColor aColor;
	ColorRGB rgb;
	if ( !pWire )
	{
		aColor.SetXYZValue ( xyz );
		rgb = aColor.GetRGBValue ( cRef );
	}
	for ( int ch = 0 ; ch < 3 ; ch ++ )
	{
		double q;
		if ( pWire )
			q = pWire[idx][ch] / 100.0;
		else
		{
			q = min ( max ( rgb[ch], 0.0 ), 1.0 );
			q = ( q <= 0.0 || q >= 1.0 ) ? q : pow ( q, 1.0 / 2.22 );
		}
		q = SnapToVideoGrid ( q, b10, lim );
		if ( mode >= 4 )
			rgb[ch] = ( q <= 0.0 || q >= 1.0 ) ? q : getL_EOTF ( q, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode );
		else
			rgb[ch] = ( q <= 0.0 || q >= 1.0 ) ? q : pow ( q, gamma );
	}
	// HDTVa/b wire codes are HDTV-space signals: the sensor and the dE path
	// both operate in plain HDTV for the special modes.
	aColor.SetRGBValue ( rgb, pWire ? CColorReference(HDTV) : cRef );
	ColorXYZ out = aColor.GetXYZValue();

	// HDTVa's white anchor is the 75% patch (MeasurePrimaries GenColors[6] =
	// 75/75/75), and the primaries dE normalizes the measurement to that
	// PrimeWhite while the reference is normalized to 1.0 - so express the
	// reference relative to the decoded 75% white, exactly as the sensor's
	// 75% patch relates to the measured white. (HDTVb's white patch is 100%:
	// no rescale.)
	if ( cRef.m_standard == HDTVa )
	{
		double qw = SnapToVideoGrid ( 0.75, b10, lim );
		double w = ( mode >= 4 ) ? getL_EOTF ( qw, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode )
								 : pow ( qw, gamma );
		if ( w > 0.0 )
		{
			out[0] /= w;
			out[1] /= w;
			out[2] /= w;
		}
	}
	return out;
}

// GetRefPrimary and GetRefSecondary with no reading quantize on the current
// grid: they serve what belongs to the standard rather than to one reading
// (the luma weights, detecting a primary, matching a free measure by
// chromaticity). A caller that judges or draws one stored reading passes it.
CColor CMeasure::GetRefPrimary(int i) const
{
	return GetRefPrimaryOnGrid ( i, GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
}

CColor CMeasure::GetRefSecondary(int i) const
{
	return GetRefSecondaryOnGrid ( i, GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
}

// The primaries run does not snap its patches on the configured grid
// (BuildPrimarySecondaryColors: the fixed HDTVa / HDTVb tables, pure levels,
// UHDTV3 / UHDTV4 left unquantized), so a reading whose stimulus is exactly
// that run's patch was quantized by the generator alone, on its stamped wire.
// Any other reading (a patch-list primary, a free measure kept as a primary)
// takes the rule's own test. idx 6 is the white patch (the page's white
// column), driven by the same run. The grid also places HDTVa's 75% white term
// (WireModeledPrimaryReference): that white is the same run's patch on the
// same wire.
StampReferenceGridResult CMeasure::PrimaryReadingGrid(int idx, const CColor & reading) const
{
	bool unquantized = false;
	if ( idx >= 0 && idx < 7 && reading.HasStimulusValue() && reading.HasWireSetup() && reading.GetWireSetup().realDrive )
	{
		ColorRGBDisplay run [ 8 ];
		const_cast<CMeasure *> ( this ) -> BuildPrimarySecondaryColors ( NULL, run );
		const ColorRGBDisplay s = reading.GetStimulusValue();
		unquantized = ( s[0] == run[idx][0] && s[1] == run[idx][1] && s[2] == run[idx][2] );
	}
	return ReadingReferenceGrid ( & reading, GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE, unquantized );
}

StampReferenceGridResult CMeasure::PrimaryColumnGrid(int nCol, const CColor & reading) const
{
	if ( nCol >= 1 && nCol <= 7 )
		return PrimaryReadingGrid ( nCol - 1, reading );
	return ReadingReferenceGrid ( NULL, GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE, false );
}

CColor CMeasure::GetRefPrimary(int i, const CColor & reading) const
{
	const StampReferenceGridResult grid = PrimaryReadingGrid ( i, reading );
	return GetRefPrimaryOnGrid ( i, grid.b10bit, grid.is16_235 );
}

CColor CMeasure::GetRefSecondary(int i, const CColor & reading) const
{
	const StampReferenceGridResult grid = PrimaryReadingGrid ( i + 3, reading );
	return GetRefSecondaryOnGrid ( i, grid.b10bit, grid.is16_235 );
}

CColor CMeasure::GetRefPrimaryOnGrid(int i, bool b10, bool lim) const
{
	// UHDTV3/4 pseudo-spaces: the wire carries transport-encoded (BT.2020),
	// grid-quantized codes; the fully saturated sweep point GetRefSat(i, 1.0)
	// models that exactly (encode -> SnapToVideoGrid -> decode in the transport
	// space), while the analog primary does not. stimLevel forced to 1.0:
	// primaries are measured at full level regardless of the bound sweep level.
	if ( GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4 )
	{
		CColor ref = GetRefSatOnGrid(i, 1.0, false, 1.0, b10, lim);
		// HDR-10: GetRefSat returns the sat-grid convention (1.0 = 10000 nits);
		// primaries consumers expect the diffuse-white-relative convention.
		// The scale is 10000 / tone-mapped white (= the legacy 105.95640 with
		// tone mapping off) - the primaries view normalises references by
		// RefWhite = YWhite / tmWhite without the sat grid's YWhite rescale.
		if ( GetConfig()->m_GammaOffsetType == 5 )
		{
			// on this reference's grid, so it pairs with the diffuse white
			// GetPrimaryDENorm evaluates for the same reading
			double s = GetHDRRefScaleOnGrid ( b10, lim );
			ref.SetX(ref.GetX() * s);
			ref.SetY(ref.GetY() * s);
			ref.SetZ(ref.GetZ() * s);
		}
		return ref;
	}

	CColorReference cRef = GetColorReference();
	switch ( i )
	{
		case 0:	// red
			return WireModeledPrimaryReference ( *this, ColorXYZ(cRef.GetRed()), cRef, 0, b10, lim );

		case 1:	// green
			return WireModeledPrimaryReference ( *this, ColorXYZ(cRef.GetGreen()), cRef, 1, b10, lim );

		case 2:	// blue
			return WireModeledPrimaryReference ( *this, ColorXYZ(cRef.GetBlue()), cRef, 2, b10, lim );
	}

	// Cannot execute this if "i" is OK.
	ASSERT(0);
	return noDataColor;
}

CColor CMeasure::GetRefSecondaryOnGrid(int i, bool b10, bool lim) const
{
	// UHDTV3/4: model the wire via the fully saturated sweep point - see
	// GetRefPrimary.
	if ( GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4 )
	{
		CColor ref = GetRefSatOnGrid(i + 3, 1.0, false, 1.0, b10, lim);
		// HDR-10 convention rescale - see GetRefPrimary.
		if ( GetConfig()->m_GammaOffsetType == 5 )
		{
			// on this reference's grid, so it pairs with the diffuse white
			// GetPrimaryDENorm evaluates for the same reading
			double s = GetHDRRefScaleOnGrid ( b10, lim );
			ref.SetX(ref.GetX() * s);
			ref.SetY(ref.GetY() * s);
			ref.SetZ(ref.GetZ() * s);
		}
		return ref;
	}

	CColorReference cRef = GetColorReference();
	switch ( i )
	{
		case 0:	// Yellow
			return WireModeledPrimaryReference ( *this, ColorXYZ(cRef.GetYellow()), cRef, 3, b10, lim );

		case 1:	// Cyan
			return WireModeledPrimaryReference ( *this, ColorXYZ(cRef.GetCyan()), cRef, 4, b10, lim );

		case 2:	// Magenta
			return WireModeledPrimaryReference ( *this, ColorXYZ(cRef.GetMagenta()), cRef, 5, b10, lim );
	}

	// Cannot execute this if "i" is OK.
	ASSERT(0);
	return noDataColor;
}

// The 100% primary or secondary of a FreeMeasureFamily (0..5).
static CColor FreeMeasureFamilyReference ( const CMeasure & measure, int family )
{
	return ( family < 3 ) ? measure.GetRefPrimary ( family ) : measure.GetRefSecondary ( family - 3 );
}

FreeMeasureReference CMeasure::GetFreeMeasureReference ( const CColor & aReading ) const
{
	FreeMeasureReference out;
	const CColorReference cRef = GetColorReference();
	int eotfMode = GetConfig()->m_GammaOffsetType;
	if ( GetConfig()->m_colorStandard == sRGB )
		eotfMode = 99;

	// The reading's own stamp (StampReference.h): the reference of the
	// stimulus it says was on screen, built with the transfer function, color
	// space, gamma and gray scale white/black the rest of the grid uses, and
	// under PQ with the parameter set the HDR pages decode their wire with
	// (GetRefSat: diffuse white, mastering and target levels, BT.2390 tone
	// mapping). Never writes m_bHDR100.
	const StampDecision stamp = ResolveReadingStamp ( aReading, eotfMode );
	int stampKind = stamp.kind;
	CColor stampedRef = noDataColor;
	if ( stampKind == STAMP_COLOR )
	{
		CColorHCFRConfig * cfg = GetConfig();
		StampReferenceParams p ( ( cRef.m_standard == UHDTV3 || cRef.m_standard == UHDTV4 ) ? ContainerTransportReference ( cRef ) : cRef );
		p.eotfMode = eotfMode;
		p.gamma = cfg->m_useMeasuredGamma ? cfg->m_GammaAvg : cfg->m_GammaRef;
		p.white = GetGrayScaleWhite();
		p.black = GetGrayScaleBlack();
		p.gammaRel = cfg->m_GammaRel;
		p.split = cfg->m_Split;
		p.diffuseL = cfg->m_DiffuseL;
		p.masterMinL = cfg->m_MasterMinL;
		p.masterMaxL = cfg->m_MasterMaxL;
		p.targetMinL = cfg->m_TargetMinL;
		p.targetMaxL = cfg->m_TargetMaxL;
		p.useToneMap = ( cfg->m_useToneMap != FALSE );
		p.targetSysGamma = cfg->m_TargetSysGamma;
		p.bt2390BS = cfg->m_BT2390_BS;
		p.bt2390WS = cfg->m_BT2390_WS;
		p.bt2390WS1 = cfg->m_BT2390_WS1;
		if ( ! StampedDriveReference ( stamp.drive, p, &stampedRef ) )
			stampKind = STAMP_NONE;
		else if ( eotfMode == 5 )
		{
			// 1.0 = 10000 cd/m2 (GetRefSat's convention) to the tone-mapped
			// diffuse white at Y = 1, the primaries references' convention
			// (GetRefPrimary) and the chromaticity match's below.
			const double s = GetHDRRefScale();
			stampedRef.SetX ( stampedRef.GetX() * s );
			stampedRef.SetY ( stampedRef.GetY() * s );
			stampedRef.SetZ ( stampedRef.GetZ() * s );
		}
	}

	// No usable stamp: the xy distances on the measures grid's basis, in the
	// ladder's order and only up to the first match, as the grid has always
	// evaluated them. A distance not evaluated stays 1.0, never a match. A
	// reading stamped as not displayed (FREE_STAMP_NOT_DISPLAYED,
	// StampReference.h) is measured against the white only - near it, it is a
	// white-balance reading - and never against a primary or secondary.
	const int stampState = FreeMeasureStampStateOf ( aReading );
	double dxyWhite = 1.0;
	double dxyTargets[6] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
	if ( stampKind == STAMP_NONE || stampState == FREE_STAMP_NOT_DISPLAYED )
	{
		const CColorReference bRef = ( cRef.m_standard == UHDTV3 || cRef.m_standard == UHDTV4 ) ? ContainerTransportReference ( cRef )
								   : ( cRef.m_standard == HDTVa || cRef.m_standard == HDTVb ) ? CColorReference ( HDTV ) : cRef;
		dxyWhite = aReading.GetDeltaxy ( cRef.GetWhite(), bRef );
		if ( stampState != FREE_STAMP_NOT_DISPLAYED && ! ( dxyWhite < kFreeMeasureChromaMatch ) )
		{
			for ( int i = 0; i < 6; i++ )
			{
				dxyTargets[i] = aReading.GetDeltaxy ( FreeMeasureFamilyReference ( *this, i ), bRef );
				if ( dxyTargets[i] < kFreeMeasureChromaMatch )
					break;
			}
		}
	}

	const FreeMeasureMatch m = MatchFreeMeasureReading ( stampState, stampKind, stamp.drive, dxyWhite, dxyTargets );
	out.kind = m.kind;
	out.family = m.family;
	out.stampKind = stampKind;
	if ( m.kind == FREE_REF_GRAY || m.kind == FREE_REF_WHITE_BALANCE )
		out.reference = cRef.GetWhite();
	else if ( m.kind == FREE_REF_COLOR )
	{
		out.reference = ( stampKind == STAMP_COLOR ) ? stampedRef : FreeMeasureFamilyReference ( *this, m.family );
		// PQ: a color is judged on the saturation pages' white basis - the
		// reading by their white (the prime white chain), the reference, carried
		// with the tone-mapped diffuse white at Y = 1, by that white over the
		// tone-mapped diffuse white - so a patch on target scores on this page
		// what it scores on the primaries and saturation pages. The gray kinds
		// keep the gray scale's white (the caller's).
		if ( eotfMode == 5 )
		{
			const ColorDENorm n = GetColorDENorm ( 5 );
			out.hdrColorBasis = true;
			out.yWhite = n.whiteY;
			out.refWhite = n.refWhite;
		}
	}
	return out;
}

const CColor * CMeasure::SatRatioReading(int hue, double sat_ratio, double stimLevel) const
{
	const int size = GetSaturationSize();
	if ( hue < 0 || hue > 5 || size < 2 )
		return NULL;
	// A slot only when the ratio is exactly slot j's, as every sweep page
	// computes it; any other ratio names no reading.
	int slot = -1;
	for ( int j = 0; j < size; j++ )
	{
		if ( (double) j / (double) ( size - 1 ) == sat_ratio )
		{
			slot = j;
			break;
		}
	}
	if ( slot < 0 )
		return NULL;
	if ( stimLevel == m_activeSatLevel )
	{
		const CArray<CColor,CColor> & a = SatArray ( hue );
		return ( slot < a.GetSize() ) ? & a [ slot ] : NULL;
	}
	for ( size_t k = 0; k < m_satLevelStore.size(); k++ )
	{
		if ( m_satLevelStore[k].stimLevel == stimLevel )
			return ( slot < (int) m_satLevelStore[k].sat[hue].size() ) ? & m_satLevelStore[k].sat[hue][slot] : NULL;
	}
	return NULL;
}

// The reference of saturation step sat_ratio of hue i at stimLevel, quantized
// on the grid of the reading stored for that step when its stamp proves one
// (ReadingReferenceGrid, StampReference.h: the sweep snaps every patch on the
// configured grid, GenerateSaturationColors), else on the current setting.
CColor CMeasure::GetRefSat(int i, double sat_ratio, bool special, double stimLevel) const
{
	if ( stimLevel < 0.0 )
		stimLevel = m_activeSatLevel;	// default: track the bound sweep level
	const StampReferenceGridResult grid = ReadingReferenceGrid ( SatRatioReading ( i, sat_ratio, stimLevel ),
																 GetConfig()->GetUse10bitLevels() != FALSE,
																 GetConfig()->GetRGB16_235() != FALSE, false );
	return GetRefSatOnGrid ( i, sat_ratio, special, stimLevel, grid.b10bit, grid.is16_235 );
}

CColor CMeasure::GetRefSatOnGrid(int i, double sat_ratio, bool special, double stimLevel, bool b10, bool lim) const
{
	CColor	refColor;

	if ( stimLevel < 0.0 )
		stimLevel = m_activeSatLevel;	// default: track the bound sweep level
	ColorxyY	refWhite(GetColorReference().GetWhite());
	double	x, y;
	double	xstart = refWhite[0];
	double	ystart = refWhite[1];
	double	YLuma=1.0;
	// Window Intensity is deliberately NOT modeled here: it dims the measured
	// white anchor equally, so it cancels in the white-relative dE (see the
	// note above TmDiffuseWhiteNits).
	int mode = GetConfig()->m_GammaOffsetType;

	GetConfig()->m_bHDR100 = FALSE;
	
	CColor pRef[3];
	pRef[0].SetxyYValue(ColorxyY(0.6400, 0.3300));
	pRef[1].SetxyYValue(ColorxyY(0.3000, 0.6000));
	pRef[2].SetxyYValue(ColorxyY(0.1500, 0.0600));
	CColor sRef[3];
	sRef[0].SetxyYValue(ColorxyY(0.419314,0.505251));
	sRef[1].SetxyYValue(ColorxyY(0.224650,0.328741));
	sRef[2].SetxyYValue(ColorxyY(0.320913, 0.154177));
	int m_cRef=GetColorReference().m_standard;
	// One basis for the endpoint below AND the YLuma switch further down.
	// Both used to build this reference independently, which cost an extra
	// matrix inversion + secondary solve on every call - and GetRefSat runs
	// per hue per saturation step on the CIE-chart and 3D-viewer redraw paths.
	const CColorReference basis = special ? CColorReference(HDTV)
										  : ContainerInnerReference(GetColorReference());
	//display rec709 sat points in special colorspace modes
	if (!special)
	{
		if (m_cRef == UHDTV3 || m_cRef == UHDTV4)
		{
			// UHDTV3/UHDTV4 are containers: the sweep runs from the active
			// white out to the INNER gamut's corner (P3 inside 2020, Rec.709
			// inside 2020). Take that corner from ContainerInnerReference -
			// the same reference GenerateSaturationColors builds the wire
			// patches in (its cRef) and the same one ContainerPrimaryLinear
			// indexes for the primaries wire - so reference and wire follow
			// one white. Note the sat wire derives its corner as the primary
			// SUM, ColorXYZ(ColorRGB(1,1,0), cRef), while this reads
			// UpdateSecondary's line intersection: equal by construction
			// (R+G = white-B lies on both lines), but two formulas - a change
			// to either must keep them in step.
			// These endpoints used to be hardcoded xy tables
			// (p3Ref/p3sRef/rRef/rsRef) evaluated at D65: the primaries are
			// white-independent so they were merely duplicated, but the
			// secondaries are white-point MIXTURES (see UpdateSecondary) and
			// so were wrong under any custom white.
			//
			// GetRefPrimary/GetRefSecondary route these two standards BACK
			// through here (GetRefSat(i, 1.0)), so this must not call them.
			switch (i)
			{
				case 0:	refColor.SetXYZValue(basis.GetRed());		break;
				case 1:	refColor.SetXYZValue(basis.GetGreen());		break;
				case 2:	refColor.SetXYZValue(basis.GetBlue());		break;
				case 3:	refColor.SetXYZValue(basis.GetYellow());	break;
				case 4:	refColor.SetXYZValue(basis.GetCyan());		break;
				case 5:	refColor.SetXYZValue(basis.GetMagenta());	break;
				// Fail the way GetRefPrimary/GetRefSecondary do rather than
				// returning a plausible-looking chromaticity for a bad index.
				default: ASSERT(0); return noDataColor;
			}
		}
		else
		{
			if ( i < 3 )
				refColor = GetRefPrimaryOnGrid(i, b10, lim);
			else
				refColor = GetRefSecondaryOnGrid(i-3, b10, lim);
		}
	}
	else
	{
		if ( i < 3 )
			refColor = pRef[i];
		else
			refColor = sRef[i-3];
	}

	switch (i)
	{
		case 0:
			YLuma = basis.GetRedReferenceLuma(true);
			break;
		case 1:
			YLuma = basis.GetGreenReferenceLuma(true);
			break;
		case 2:
			YLuma = basis.GetBlueReferenceLuma(true);
			break;
		case 3:
			YLuma = basis.GetYellowReferenceLuma(true);
			break;
		case 4:
			YLuma = basis.GetCyanReferenceLuma(true);
			break;
		case 5:
			YLuma = basis.GetMagentaReferenceLuma(true);
			break;
	}
	
	double	xend = refColor.GetxyYValue()[0];
	double	yend = refColor.GetxyYValue()[1];

	x = xstart + ( (xend - xstart) * sat_ratio );
	y = ystart + ( (yend - ystart) * sat_ratio );

	CColor	aColor;
    CColor White = CMeasure::GetGrayScaleWhite ();
//	CColor Black = CMeasure::GetGray ( 0 );
	CColor Black = CMeasure::GetGrayScaleBlack();
    double gamma=GetConfig()->m_useMeasuredGamma?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef);

	// The 100% step's luminance is the primary's share of the diffuse-white
	// code, which lands on this reference's grid.
	double tmWhite = TmDiffuseWhiteNits(White, Black, b10, lim);

	// 100%-saturation luma convention for the analog (unquantized) HDR-10
	// reference. Full-stimulus only: at reduced stimLevel the quantize gate
	// below opens and the wire (GenerateSaturationColors) encodes the plain
	// K-luma color - carrying this scale into that encode lands the
	// reference up to a code away from the signal.
	if (mode == 5 && sat_ratio == 1 && stimLevel >= 1.0 && GetConfig()->m_colorStandard != UHDTV3 && GetConfig()->m_colorStandard != UHDTV4)
		YLuma = YLuma * tmWhite / 94.37844;

	aColor.SetxyYValue (x, y, YLuma);

	ColorRGB rgb;

	if (mode == 5)
	{
		aColor.SetX(aColor.GetX()/105.95640);
		aColor.SetY(aColor.GetY()/105.95640);
		aColor.SetZ(aColor.GetZ()/105.95640);
		GetConfig()->m_bHDR100 = TRUE;
	}

	// UHDTV3/4: the wire carries the TRANSPORT (BT.2020) encoding - the patch
	// generators quantize the transport triplet - so the reference must encode,
	// quantize and decode in the transport space too, or the two sides land up
	// to a code apart per channel.
	if (!special)
		rgb = aColor.GetRGBValue (((m_cRef == UHDTV3||m_cRef == UHDTV4)?ContainerTransportReference(GetColorReference()):GetColorReference()));
	else
		rgb=aColor.GetRGBValue(CColorReference(HDTV));

	double r=rgb[0],g=rgb[1],b=rgb[2];
	double qr,qg,qb;

	if (stimLevel < 1.0 || sat_ratio < 1 || (sat_ratio == 1 && (GetConfig()->m_GammaOffsetType != 5 || GetConfig()->m_colorStandard == UHDTV3 || GetConfig()->m_colorStandard == UHDTV4)) ) // adjust references locations for difference between target gamma and 2.2
	{
		if (GetConfig()->m_colorStandard == sRGB) mode = 99;
		if ( mode >= 4 )
		{
			if (mode == 5 || mode == 7)
			{
				qr = getL_EOTF(r,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode) * stimLevel;
				qg = getL_EOTF(g,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode) * stimLevel;
				qb = getL_EOTF(b,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode) * stimLevel;
				qr = SnapToVideoGrid( qr, b10, lim );
				qg = SnapToVideoGrid( qg, b10, lim );
				qb = SnapToVideoGrid( qb, b10, lim );

				r = getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
				g = getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
				b = getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
			}
			else
			{
				qr = ((r<=0||r>=1)?min(max(r,0),1):pow(r, 1.0 / 2.22)) * stimLevel;
				qg = ((g<=0||g>=1)?min(max(g,0),1):pow(g, 1.0 / 2.22)) * stimLevel;
				qb = ((b<=0||b>=1)?min(max(b,0),1):pow(b, 1.0 / 2.22)) * stimLevel;
				qr = SnapToVideoGrid( qr, b10, lim );
				qg = SnapToVideoGrid( qg, b10, lim );
				qb = SnapToVideoGrid( qb, b10, lim );
			    r = getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
			    g = getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
			    b = getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
			}
		}
		else
		{
			qr = ((r<=0||r>=1)?min(max(r,0),1):pow(r, 1.0 / 2.22)) * stimLevel;
			qg = ((g<=0||g>=1)?min(max(g,0),1):pow(g, 1.0 / 2.22)) * stimLevel;
			qb = ((b<=0||b>=1)?min(max(b,0),1):pow(b, 1.0 / 2.22)) * stimLevel;
			qr = SnapToVideoGrid( qr, b10, lim );
			qg = SnapToVideoGrid( qg, b10, lim );
			qb = SnapToVideoGrid( qb, b10, lim );
			// Inputs here are generated in [0,1] (never EXTENDED/WTW); the super-white reference extrapolation lives in GetRefCC24Sat only.
			r=(qr<=0||qr>=1)?min(max(qr,0),1):pow(qr,gamma);
			g=(qg<=0||qg>=1)?min(max(qg,0),1):pow(qg,gamma);
			b=(qb<=0||qb>=1)?min(max(qb,0),1):pow(qb,gamma);
		}

	if (!special)
			aColor.SetRGBValue (ColorRGB(r,g,b), ((m_cRef == UHDTV3||m_cRef == UHDTV4)?ContainerTransportReference(GetColorReference()):GetColorReference()));
		else
			aColor.SetRGBValue (ColorRGB(r,g,b), CColorReference(HDTV));	
	}

	return aColor;
}

ColorRGB RGB[MAX_USER_CC_PATCH_SIZE];

const CColor * CMeasure::CC24ShownReading(int i) const
{
	// GetCC24Sat's choice without its pre-3.3.0 prompt: the live array during a
	// run and for a pre-3.3.0 file, else the active set's band of the master.
	// Both are indexed by slot (MCD's display order is undone on store).
	if ( i < 0 )
		return NULL;
	if ( m_binMeasure || m_bpreV10 > 0 )
		return ( i < m_cc24SatMeasureArray.GetSize() ) ? & m_cc24SatMeasureArray[i] : NULL;
	const int j = i + CC24MasterBandBase ( GetConfig()->m_CCMode );
	return ( j < m_cc24SatMeasureArray_master.GetSize() ) ? & m_cc24SatMeasureArray_master[j] : NULL;
}

void CMeasure::GetRefCC24Sat(int i, CColor& ccRef) const
{
    CColorReference cRef = GetColorReference();
	bool const_XYZ = FALSE;
	GetConfig()->m_bHDR100 = FALSE;

	switch (GetConfig()->m_CCMode)
	{
//GCD
    	case GCD:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
            RGB[0] = ColorRGB(0, 0, 0);
			RGB[1] = ColorRGB(.6210,.6210,.6210) ;
			RGB[2] = ColorRGB(.7306,.7306,.7306) ;
			RGB[3] = ColorRGB(.8219,.8219,.8219) ;
			RGB[4] = ColorRGB(.8995,.8995,.8995) ;
			RGB[5] = ColorRGB(1.0,1.0,1.0) ;
			RGB[6] = ColorRGB(.452,.3196,.2603);
			RGB[7] = ColorRGB(.758,.589,.5114);
			RGB[8] = ColorRGB(.3699,.4795,.6119);
			RGB[9] = ColorRGB(.3516,.4201,.2603);
			RGB[10] = ColorRGB(.5114,.5023,.6895);
			RGB[11] = ColorRGB(.3881,.7397,.6621);
			RGB[12] = ColorRGB(.8493,.4703,.1598);
			RGB[13] = ColorRGB(.2922,.3607,.6393);
			RGB[14] = ColorRGB(.7580,.3288,.3790);
			RGB[15] = ColorRGB(.3607,.2420,.4201);
			RGB[16] = ColorRGB(.6210,.7306,.2511);
			RGB[17] = ColorRGB(.8995,.6301,.1781);
			RGB[18] = ColorRGB(.2009,.2420,.5890);
			RGB[19] = ColorRGB(.2785,.5799,.2785);
			RGB[20] = ColorRGB(.6895,.1918,.2283);
			RGB[21] = ColorRGB(.9315,.7808,.1279);
			RGB[22] = ColorRGB(.7306,.3288,.5708);
			RGB[23] = ColorRGB(  0.0, .5205,.6393);
		break;
		}
//MCD
    	case MCD:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
			RGB[0] = ColorRGB(.21,.2055,.21);
			RGB[1] = ColorRGB(.3288,.3288,.3288);
			RGB[2] = ColorRGB(.4749,.4749,.4703);
			RGB[3] = ColorRGB(.6256,.6256,.6256);
			RGB[4] = ColorRGB(.7854,.7854,.7808);
			RGB[5] = ColorRGB(.9498,.9452,.9269);
			RGB[6] = ColorRGB(.4474,.3151,.2603);
			RGB[7] = ColorRGB(.7580,.5845,.5068);
			RGB[8] = ColorRGB(.3699,.4795,.6073);
			RGB[9] = ColorRGB(.3470,.4247,.2648);
			RGB[10] = ColorRGB(.5068,.5022,.6849);
			RGB[11] = ColorRGB(.3927,.7397,.6621);
			RGB[12] = ColorRGB(.8447,.4749,.1644);
			RGB[13] = ColorRGB(.2877,.3562,.6438);
			RGB[14] = ColorRGB(.7580,.3333,.3836);
			RGB[15] = ColorRGB(.3607,.2420,.4201);
			RGB[16] = ColorRGB(.6210,.7306,.2466);
			RGB[17] = ColorRGB(.8995,.6347,.1826);
			RGB[18] = ColorRGB(.1963,.2420,.5936);
			RGB[19] = ColorRGB(.2831,.5799,.2785);
			RGB[20] = ColorRGB(.6895,.1918,.2283);
			RGB[21] = ColorRGB(.9315,.7808,.1279);
			RGB[22] = ColorRGB(.7261,.3242,.5753);
			RGB[23] = ColorRGB(.1187,.5160,.5982);
		break;
		}
		//CalMAN classic steps
	    case CMC:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
			RGB[0] = ColorRGB(1, 1, 1 );
			RGB[1] = ColorRGB(0.8995, 0.8995, 0.8995 );
			RGB[2] = ColorRGB(0.8329, 0.8329, 0.8329 );
			RGB[3] = ColorRGB(0.7306, 0.7306, 0.7306 );
			RGB[4] = ColorRGB(0.6210, 0.6210, 0.6210 );
			RGB[5] = ColorRGB(0.0, 0.0, 0.0 );
			RGB[6] = ColorRGB(0.4521,	0.3196,	0.2603);
			RGB[7] = ColorRGB(0.7580,	0.5890,	0.5114);
			RGB[8] = ColorRGB(  0.3699,	0.4795,	0.6119);
			RGB[9] = ColorRGB(  0.3516,	0.4201,	0.2603);
			RGB[10] = ColorRGB(  0.5114,	0.5023,	0.6895);
			RGB[11] = ColorRGB(  0.3881,	0.7397,	0.6621);
			RGB[12] = ColorRGB(  0.8493,	0.4703,	0.1598);
			RGB[13] = ColorRGB(  0.2922,	0.3607,	0.6393);
			RGB[14] = ColorRGB(  0.7580,	0.3288,	0.3790);
			RGB[15] = ColorRGB(  0.3607,	0.2420,	0.4201);
			RGB[16] = ColorRGB(  0.6210,	0.7306,	0.2511);
			RGB[17] = ColorRGB(  0.8995,	0.6301,	0.1781);
			RGB[18] = ColorRGB(  0.2009,	0.2420,	0.5890);
			RGB[19] = ColorRGB(  0.2785,	0.5799,	0.2785);
			RGB[20] = ColorRGB(  0.6895,	0.1918,	0.2283);
			RGB[21] = ColorRGB(  0.9315,	0.7808,	0.1279);
			RGB[22] = ColorRGB(  0.7306,	0.3288,	0.5708);
			RGB[23] = ColorRGB(  0.0000,	0.5205,	0.6393);
		break;		
        }
	    case CMS:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
			RGB[0] = ColorRGB(1.0000,	1.0000,	1.0000);
			RGB[1] = ColorRGB(0.0000,	0.0000,	0.0000);
			RGB[2] = ColorRGB(0.4384,	0.2511,	0.1507);
			RGB[3] = ColorRGB(0.7991,	0.5388,	0.4018);
			RGB[4] = ColorRGB(1.0000,	0.7808,	0.5982);
			RGB[5] = ColorRGB(1.0000,	0.7808,	0.6712);
			RGB[6] = ColorRGB(0.9680,	0.6712,	0.4886);
			RGB[7] = ColorRGB(0.7808,	0.5479,	0.3607);
			RGB[8] = ColorRGB( 0.5616,	0.3607,	0.2009);
			RGB[9] = ColorRGB(0.8082,	0.5890,	0.4521);
			RGB[10] = ColorRGB( 0.6301,	0.3379,	0.1279);
			RGB[11] = ColorRGB( 0.8402,	0.5205,	0.3607);
			RGB[12] = ColorRGB( 0.8219,	0.5388,	0.4110);
			RGB[13] = ColorRGB( 0.9817,	0.5982,	0.4521);
			RGB[14] = ColorRGB( 0.7808,	0.5616,	0.4201);
			RGB[15] = ColorRGB( 0.7900,	0.5479,	0.4201);
			RGB[16] = ColorRGB( 0.7991,	0.5616,	0.4110);
			RGB[17] = ColorRGB( 0.4795,	0.2922,	0.1507);
			RGB[18] = ColorRGB( 0.8493,	0.5479,	0.3699);
		break;		
        }
	    case CPS:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
			RGB[0] = ColorRGB(1, 1, 1 );
			RGB[1] = ColorRGB(0.8447,	0.4932,	0.3425);
			RGB[2] = ColorRGB(0.7900,	0.5525,	0.4840);
			RGB[3] = ColorRGB(0.9361,	0.6758,	0.5799);
			RGB[4] = ColorRGB(0.9452,	0.6119,	0.5297);
			RGB[5] = ColorRGB(0.7534,	0.5616,	0.4292);
			RGB[6] = ColorRGB(0.7489,	0.5708,	0.4932);
			RGB[7] = ColorRGB(0.5525,	0.3653,	0.2466);
			RGB[8] = ColorRGB(0.7626,	0.5662,	0.4977);
			RGB[9] = ColorRGB(0.7580,	0.5890,	0.5114);
			RGB[10] = ColorRGB(0.7717,	0.5662,	0.4886);
			RGB[11] = ColorRGB(0.6210,	0.3425,	0.1781);
			RGB[12] = ColorRGB(0.4703,	0.2968,	0.1872);
			RGB[13] = ColorRGB(0.8174,	0.5297,	0.4247);
			RGB[14] = ColorRGB(0.8265,	0.5616,	0.4384);
			RGB[15] = ColorRGB(0.9315,	0.6849,	0.4840);
			RGB[16] = ColorRGB(0.8174,	0.6027,	0.4247);
			RGB[17] = ColorRGB(0.4521,	0.3196,	0.2648);
			RGB[18] = ColorRGB(0.7626,	0.5890,	0.5114);
		break;		
        }
        //Pantone skin set
	    case SKIN:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
			RGB[0] = ColorRGB(1,0.876712329,0.767123288);
			RGB[1] = ColorRGB(0.940639269,0.835616438,0.744292237);
			RGB[2] = ColorRGB(0.931506849,0.808219178,0.703196347);
			RGB[3] = ColorRGB(0.881278539,0.721461187,0.598173516);
			RGB[4] = ColorRGB(0.899543379,0.762557078,0.598173516);
			RGB[5] = ColorRGB(1,0.863013699,0.698630137);
			RGB[6] = ColorRGB(0.899543379,0.721461187,0.561643836);
			RGB[7] = ColorRGB(0.899543379,0.625570776,0.452054795);
			RGB[8] = ColorRGB(0.904109589,0.621004566,0.429223744);
			RGB[9] = ColorRGB(0.858447489,0.566210046,0.397260274);
			RGB[10] = ColorRGB(0.808219178,0.589041096,0.484018265);
			RGB[11] = ColorRGB(0.776255708,0.470319635,0.337899543);
			RGB[12] = ColorRGB(0.730593607,0.424657534,0.287671233);
			RGB[13] = ColorRGB(0.648401826,0.447488584,0.342465753);
			RGB[14] = ColorRGB(0.940639269,0.785388128,0.789954338);
			RGB[15] = ColorRGB(0.867579909,0.657534247,0.625570776);
			RGB[16] = ColorRGB(0.726027397,0.484018265,0.429223744);
			RGB[17] = ColorRGB(0.657534247,0.456621005,0.424657534);
			RGB[18] = ColorRGB(0.680365297,0.392694064,0.319634703);
			RGB[19] = ColorRGB(0.360730594,0.219178082,0.210045662);
			RGB[20] = ColorRGB(0.794520548,0.515981735,0.260273973);
			RGB[21] = ColorRGB(0.739726027,0.447488584,0.237442922);
			RGB[22] = ColorRGB(0.438356164,0.255707763,0.223744292);
			RGB[23] = ColorRGB(0.639269406,0.525114155,0.415525114);
            break;
        }
		case AXIS:
		{
			int j;
			RGB[0] = ColorRGB(0,0,0);
			for (j=0;j<10;j++) {RGB[j+1] = ColorRGB((j+1) * 0.1,(j+1) * 0.1,(j+1) * 0.1);}
			for (j=0;j<10;j++) {RGB[j+11] = ColorRGB((j+1) * 0.1,0.0,0.0);}
			for (j=0;j<10;j++) {RGB[j+21] = ColorRGB(0.0, (j+1) * 0.1,0.0);}
			for (j=0;j<10;j++) {RGB[j+31] = ColorRGB(0.0, 0.0, (j+1) * 0.1);}
			for (j=0;j<10;j++) {RGB[j+61] = ColorRGB((j+1) * 0.1, (j+1) * 0.1, 0.0);}
			for (j=0;j<10;j++) {RGB[j+41] = ColorRGB(0.0, (j+1) * 0.1, (j+1) * 0.1);}
			for (j=0;j<10;j++) {RGB[j+51] = ColorRGB((j+1) * 0.1, 0.0, (j+1) * 0.1);}
            break;
        }
        //Color checker SG 96 colors
		case CCSG:
		{
			const_XYZ = TRUE;
			GetConfig()->m_bHDR100 = TRUE;
            RGB[0] = ColorRGB(1,1,1);
            RGB[1] = ColorRGB(0.872146119,0.872146119,0.872146119);
            RGB[2] = ColorRGB(0.771689498,0.771689498,0.771689498);
            RGB[3] = ColorRGB(0.721461187,0.721461187,0.721461187);
            RGB[4] = ColorRGB(0.671232877,0.671232877,0.671232877);
            RGB[5] = ColorRGB(0.611872146,0.611872146,0.611872146);
            RGB[6] = ColorRGB(0.561643836,0.561643836,0.561643836);
            RGB[7] = ColorRGB(0.461187215,0.461187215,0.461187215);
            RGB[8] = ColorRGB(0.420091324,0.420091324,0.420091324);
            RGB[9] = ColorRGB(0.369863014,0.369863014,0.369863014);
            RGB[10] = ColorRGB(0.328767123,0.328767123,0.328767123);
            RGB[11] = ColorRGB(0.292237443,0.292237443,0.292237443);
            RGB[12] = ColorRGB(0.210045662,0.210045662,0.210045662);
            RGB[13] = ColorRGB(0.168949772,0.168949772,0.168949772);
            RGB[14] = ColorRGB(0,0,0);
            RGB[15] = ColorRGB(0.570776256,0.109589041,0.328767123);
            RGB[16] = ColorRGB(0.292237443,0.178082192,0.278538813);
            RGB[17] = ColorRGB(0.849315068,0.821917808,0.757990868);
            RGB[18] = ColorRGB(0.438356164,0.251141553,0.150684932);
            RGB[19] = ColorRGB(0.799086758,0.538812785,0.401826484);
            RGB[20] = ColorRGB(0.351598174,0.438356164,0.511415525);
            RGB[21] = ColorRGB(0.328767123,0.378995434,0.118721461);
            RGB[22] = ColorRGB(0.502283105,0.461187215,0.570776256);
            RGB[23] = ColorRGB(0.420091324,0.707762557,0.561643836);
            RGB[24] = ColorRGB(1,0.780821918,0.598173516);
            RGB[25] = ColorRGB(0.388127854,0.109589041,0.159817352);
            RGB[26] = ColorRGB(0.748858447,0.118721461,0.292237443);
            RGB[27] = ColorRGB(0.739726027,0.502283105,0.611872146);
            RGB[28] = ColorRGB(0.429223744,0.351598174,0.538812785);
            RGB[29] = ColorRGB(0.99086758,0.780821918,0.707762557);
            RGB[30] = ColorRGB(0.908675799,0.438356164,0);
            RGB[31] = ColorRGB(0.242009132,0.310502283,0.561643836);
            RGB[32] = ColorRGB(0.780821918,0.251141553,0.269406393);
            RGB[33] = ColorRGB(0.319634703,0.150684932,0.319634703);
            RGB[34] = ColorRGB(0.662100457,0.707762557,0);
            RGB[35] = ColorRGB(0.917808219,0.589041096,0);
            RGB[36] = ColorRGB(0.840182648,0.908675799,0.707762557);
            RGB[37] = ColorRGB(0.799086758,0,0.082191781);
            RGB[38] = ColorRGB(0.337899543,0.127853881,0.210045662);
            RGB[39] = ColorRGB(0.461187215,0.118721461,0.438356164);
            RGB[40] = ColorRGB(0,0.210045662,0.351598174);
            RGB[41] = ColorRGB(0.739726027,0.858447489,0.721461187);
            RGB[42] = ColorRGB(0.050228311,0.168949772,0.461187215);
            RGB[43] = ColorRGB(0.260273973,0.547945205,0.159817352);
            RGB[44] = ColorRGB(0.698630137,0,0.100456621);
            RGB[45] = ColorRGB(0.96803653,0.748858447,0);
            RGB[46] = ColorRGB(0.757990868,0.260273973,0.479452055);
            RGB[47] = ColorRGB(0,0.502283105,0.547945205);
            RGB[48] = ColorRGB(0.908675799,0.799086758,0.748858447);
            RGB[49] = ColorRGB(0.840182648,0.461187215,0.470319635);
            RGB[50] = ColorRGB(0.748858447,0,0.150684932);
            RGB[51] = ColorRGB(0,0.488584475,0.680365297);
            RGB[52] = ColorRGB(0.328767123,0.598173516,0.680365297);
            RGB[53] = ColorRGB(1,0.780821918,0.671232877);
            RGB[54] = ColorRGB(0.748858447,0.840182648,0.757990868);
            RGB[55] = ColorRGB(0.872146119,0.461187215,0.401826484);
            RGB[56] = ColorRGB(0.940639269,0.200913242,0.150684932);
            RGB[57] = ColorRGB(0.191780822,0.630136986,0.648401826);
            RGB[58] = ColorRGB(0,0.228310502,0.269406393);
            RGB[59] = ColorRGB(0.858447489,0.831050228,0.520547945);
            RGB[60] = ColorRGB(1,0.401826484,0);
            RGB[61] = ColorRGB(1,0.630136986,0);
            RGB[62] = ColorRGB(0,0.228310502,0.200913242);
            RGB[63] = ColorRGB(0.461187215,0.579908676,0.689497717);
            RGB[64] = ColorRGB(0.858447489,0.479452055,0.278538813);
            RGB[65] = ColorRGB(0.96803653,0.671232877,0.488584475);
            RGB[66] = ColorRGB(0.780821918,0.547945205,0.360730594);
            RGB[67] = ColorRGB(0.561643836,0.360730594,0.200913242);
            RGB[68] = ColorRGB(0.808219178,0.589041096,0.452054795);
            RGB[69] = ColorRGB(0.630136986,0.337899543,0.127853881);
            RGB[70] = ColorRGB(0.840182648,0.520547945,0.360730594);
            RGB[71] = ColorRGB(0.780821918,0.698630137,0);
            RGB[72] = ColorRGB(1,0.748858447,0);
            RGB[73] = ColorRGB(0,0.630136986,0.561643836);
            RGB[74] = ColorRGB(0,0.547945205,0.461187215);
            RGB[75] = ColorRGB(0.821917808,0.538812785,0.410958904);
            RGB[76] = ColorRGB(0.98173516,0.598173516,0.452054795);
            RGB[77] = ColorRGB(0.780821918,0.561643836,0.420091324);
            RGB[78] = ColorRGB(0.789954338,0.547945205,0.420091324);
            RGB[79] = ColorRGB(0.799086758,0.561643836,0.410958904);
            RGB[80] = ColorRGB(0.479452055,0.292237443,0.150684932);
            RGB[81] = ColorRGB(0.849315068,0.547945205,0.369863014);
            RGB[82] = ColorRGB(0.721461187,0.561643836,0.091324201);
            RGB[83] = ColorRGB(0.730593607,0.698630137,0);
            RGB[84] = ColorRGB(0.251141553,0.210045662,0.141552511);
            RGB[85] = ColorRGB(0.351598174,0.630136986,0.351598174);
            RGB[86] = ColorRGB(0,0.538812785,0.310502283);
            RGB[87] = ColorRGB(0.118721461,0.251141553,0.159817352);
            RGB[88] = ColorRGB(0.228310502,0.630136986,0.429223744);
            RGB[89] = ColorRGB(0.479452055,0.611872146,0.219178082);
            RGB[90] = ColorRGB(0.200913242,0.538812785,0.100456621);
            RGB[91] = ColorRGB(0.292237443,0.662100457,0.159817352);
            RGB[92] = ColorRGB(0.789954338,0.520547945,0.168949772);
            RGB[93] = ColorRGB(0.621004566,0.589041096,0.100456621);
            RGB[94] = ColorRGB(0.648401826,0.730593607,0);
            RGB[95] = ColorRGB(0.301369863,0.168949772,0.100456621);
            break;
        } 
        //Custom color checker as default
		default:
			RGB [ i ] = GetConfig()->GetCColorsT(i);
			if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
				GetConfig()->m_bHDR100 = TRUE;
			break;
    } 

    CColor White = CMeasure::GetGrayScaleWhite ();
//	CColor Black = CMeasure::GetGray ( 0 );
	CColor Black = CMeasure::GetGrayScaleBlack();
    double gamma=GetConfig()->m_useMeasuredGamma?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef);
	CColor tempColor;
	int mode = GetConfig()->m_GammaOffsetType;
	if (GetConfig()->m_colorStandard == sRGB) mode = 99;
	
	
	// Sets the generator does NOT recalc for HDR (m_bRecalc = FALSE in
	// GenerateCC24Colors: AXIS, luminance/near-black/clipping CSVs, random and
	// user sets). In modes 5/7 their stored triplets are EOTF-encoded signals,
	// not SDR-2.22 ones: plain standards send them to the wire verbatim (model
	// the raw signal below), pseudo-spaces remap them inner->transport with the
	// active EOTF (mirror GenerateCC24Colors' chain, incl. the 1=100nits ->
	// 1=10000nits /100 rescale between getL_EOTF(+5) and the -5 encoder).
	int ccm = GetConfig()->m_CCMode;
	bool nonRecalcSet = ( ccm == AXIS || ccm == CM4LUM || ccm == CM5LUM ||
		ccm == CM10LUM || ccm == CM6NB || ccm == CMDNR ||
		ccm == RANDOM250 || ccm == RANDOM500 || ccm == USER );
	bool pseudoSpace = ( GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4 );
	bool rawWireHDR = nonRecalcSet && !pseudoSpace && ( mode == 5 || mode == 7 );

	// These paths produce references on the HDR-100 scale (1.0 = 10000 nits
	// after the /100 decode); tell the consumers (grid header swatches, 3D
	// viewer) to apply their * 100 display rescale.
	if ( nonRecalcSet && mode == 5 )
		GetConfig()->m_bHDR100 = TRUE;

	double r,g,b;
	if ( nonRecalcSet && pseudoSpace && ( mode == 5 || mode == 7 ) )
	{
		// mirror GenerateCC24Colors: pure PQ decode with m_TargetMaxL = 10000
		// passed explicitly (the 700-nit default would tone-clip the
		// linearization - clipping belongs to the display model, never to the
		// signal round trip); HLG linearizes to SCENE light via the
		// display-independent inverse OETF.
		if ( mode == 7 )
		{
			r = HLG_SignalToScene(RGB[i][0]);
			g = HLG_SignalToScene(RGB[i][1]);
			b = HLG_SignalToScene(RGB[i][2]);
		}
		else
		{
			r = (RGB[i][0] <= 0.0) ? 0.0 : getL_EOTF(RGB[i][0], noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
			g = (RGB[i][1] <= 0.0) ? 0.0 : getL_EOTF(RGB[i][1], noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
			b = (RGB[i][2] <= 0.0) ? 0.0 : getL_EOTF(RGB[i][2], noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) / 100.;
		}
	}
	else
	{
		r = pow(RGB[i][0],2.22), g = pow(RGB[i][1],2.22), b = pow(RGB[i][2],2.22);
	}

	if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
	{
		r=RGB[i][0],g=RGB[i][1],b=RGB[i][2];
		double PeakWhite = 700; //default 2017 LGs
		
		if (White.isValid())
			PeakWhite = White.GetY();

		switch (GetConfig()->m_CCMode) //Special HDR sequences
		{
			case MASCIOR50:
				{
					r = getL_EOTF(r,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / 100.;
					g = getL_EOTF(g,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / 100.;
					b = getL_EOTF(b,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / 100.;
				}
			break;
			case LG54016: 
				{
					double levels[21] = {0.0,0.0033,0.0059,0.0168,0.0418,0.0636,0.0941,0.1138,
					0.1356,0.1632,0.1936,0.2319,0.2741,0.3271,0.3856,0.4588,0.5394,0.6403,0.7514,0.8905,1.0};
					r = levels[i] / 100., g=levels[i] / 100., b=levels[i] / 100.;
				break;
				}
			case LG54017: //2017 specified as PQ L normalized to 10000.
				{
					double levels1[21] = {0.0,0.00041568721,0.0010963512,0.0025700175,0.0036186520,0.0051448577,0.0059534422,0.0068068908,0.0080930827,0.0095057554,0.010926765,0.012793139,0.014811335,0.016962938,0.019784122,0.023048520,0.026571914,0.030322742,0.034906582,0.040533540,PeakWhite/10000.};
					r = levels1[i] * 10000. / PeakWhite / 100., g=levels1[i] * 10000. / PeakWhite / 100., b=levels1[i] * 10000. / PeakWhite / 100.;
				break;
				}
			case LG100017:
				{
					double levels2[21] = {0,0.00068780816,0.0015811979,0.0033531274,0.0047793624,0.0067374526,0.0080930827,0.0093174258,0.011035500,0.012668243,0.014811335,0.016799930,0.019408523,0.022187297,0.025104679,0.028928159,0.032997985,0.038327360,0.044075792,0.050192776,PeakWhite/10000.};
					r = levels2[i] * 10000. / PeakWhite / 100., g=levels2[i] * 10000. / PeakWhite / 100., b=levels2[i] * 10000. / PeakWhite / 100.;
				break;
				}
			case LG400017:
				{
					double levels3[21] = {0.,0.00090633254,0.0021676269,0.0046300845,0.0067374526,0.0092245709,0.010819026,0.012793139,0.014956038,0.017127426,0.020360505,0.023048520,0.027079017,0.031190355,0.036578259,0.042072311,0.048815980,0.055573426,0.063244199,0.063358607,PeakWhite/10000.};
					r = levels3[i] * 10000. / PeakWhite /  100., g=levels3[i] * 10000. / PeakWhite / 100., b=levels3[i] * 10000. / PeakWhite / 100.;
				break;
				}
			default:
				{
					r = getL_EOTF(r, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL, GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / PeakWhite;
					g = getL_EOTF(g, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL, GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / PeakWhite;
					b = getL_EOTF(b, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL, GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / PeakWhite;
				}
			break;
		}
	}
	else
	{

		// linearize R'G'B'
		if (const_XYZ && (mode == 5 || mode == 7))
		{
			tempColor.SetRGBValue(ColorRGB(r,g,b), CColorReference((GetConfig()->m_CCMode == MASCIOR50)?UHDTV:HDTV));
			if (mode == 5)
			{
				tempColor.SetX(tempColor.GetX() / 105.95640 ); //50% reference for HDR-10
				tempColor.SetY(tempColor.GetY() / 105.95640 );
				tempColor.SetZ(tempColor.GetZ() / 105.95640 );
			}
		}
		else
			tempColor.SetRGBValue(ColorRGB(r,g,b), (GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerInnerReference(GetColorReference()):cRef);

		// UHDTV3/4: GenerateCC24Colors remaps the patch inner->transport and the
		// wire carries the transport (BT.2020) encoding, so model the wire here:
		// convert to transport RGB, then encode/quantize/decode in that space.
		ColorRGB aRGBColor = tempColor.GetRGBValue((GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerTransportReference(GetColorReference()):cRef);
		r = aRGBColor[0];
		g = aRGBColor[1];
		b = aRGBColor[2];

		// Pure-primary patches (100% saturations) can round-trip through XYZ to a
		// tiny negative channel value; pow()/EOTF below turn that into NaN, which
		// invalidates the reference (blank dE, garbage Y target). Clamp to zero.
		if (r < 0.) r = 0.;
		if (g < 0.) g = 0.;
		if (b < 0.) b = 0.;

		double qr,qg,qb;
		// The grid slot i's shown reading went out on when its stamp proves it
		// (ReadingReferenceGrid, StampReference.h), else the current setting.
		const StampReferenceGridResult grid = ReadingReferenceGrid ( CC24ShownReading ( i ), GetConfig()->GetUse10bitLevels() != FALSE,
																	 GetConfig()->GetRGB16_235() != FALSE, false );
		bool b10 = grid.b10bit;
		bool lim = grid.is16_235;
		// EXTENDED (whiter-than-white) sets: extrapolate the SDR reference EOTF past
		// 100% instead of pinning the reference to flat white. Assumes the device
		// tracks its curve through super-white (LG-style panels); a reference monitor
		// that hard-clips at 100% will legitimately show rising dE on WTW patches.
		// SDR relative modes only; PQ/HLG keep the clip. Bounded at 1.1 stimulus
		// (importer max: 8-bit 255 = 109.1%, 10-bit 1023 = 109.5%).
		bool extWTW = ( GetConfig()->m_CCMode == USER &&
		                GetConfig()->GetCColorsProvenance(i).srcRange == CSV_RANGE_EXTENDED );
		if (mode == 5 || mode == 7)
		{
			// rawWireHDR (plain-standard non-recalc sets): the stored triplet
			// IS the wire signal - snap it and EOTF-decode, instead of the
			// SDR-2.22 -> EOTF re-encode chain that models the recalc'd sets.
			// (Pseudo-space non-recalc sets took the EOTF linearize above and
			// flow through the normal inner->transport remap.)
			if (rawWireHDR)
			{
				qr = RGB[i][0];
				qg = RGB[i][1];
				qb = RGB[i][2];
			}
			else
			{
				qr = getL_EOTF(r,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode);
				qg = getL_EOTF(g,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode);
				qb = getL_EOTF(b,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, -1*mode);
			}
			qr = SnapToVideoGrid( qr, b10, lim );
			qg = SnapToVideoGrid( qg, b10, lim );
			qb = SnapToVideoGrid( qb, b10, lim );
			// WTW does not exist in PQ/HLG (absolute EOTF / hybrid): clip an EXTENDED
			// set's super-white wire signal to max signal so it gets the tone-mapped/capped
			// 100% target, not the valx>1 guard flat 10,000 nits. Other sets are untouched.
			if (extWTW)
			{
				qr = min(qr, 1.0);
				qg = min(qg, 1.0);
				qb = min(qb, 1.0);
			}
			r = getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
			g = getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
			b = getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / (mode==5?100.:1.0);
		}
		// mode 99 (sRGB standard) belongs here too: the wire quantizes the
		// 2.22-encoded signal and the sensor/gray targets decode it with the
		// sRGB curve via getL_EOTF(99) - same chain GetRefSat models. It
		// previously fell through every branch, leaving CC references
		// unquantized AND 2.22-decoded (up to ~5 dE on dark AXIS steps).
		if ( mode == 6 || mode == 4 || mode == 8 || mode == 99 )
		{
			qr = (r==0)?0:pow(r, 1.0 / 2.22);
			qg = (g==0)?0:pow(g, 1.0 / 2.22);
			qb = (b==0)?0:pow(b, 1.0 / 2.22);
			qr = SnapToVideoGrid( qr, b10, lim );
			qg = SnapToVideoGrid( qg, b10, lim );
			qb = SnapToVideoGrid( qb, b10, lim );
			if (extWTW && r > 1)
				r = getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1, TRUE);
			else
				r=(r<=0||r>=1)?min(max(r,0),1):getL_EOTF(qr,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
			if (extWTW && g > 1)
				g = getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1, TRUE);
			else
				g=(g<=0||g>=1)?min(max(g,0),1):getL_EOTF(qg,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
			if (extWTW && b > 1)
				b = getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1, TRUE);
			else
				b=(b<=0||b>=1)?min(max(b,0),1):getL_EOTF(qb,White,Black,GetConfig()->m_GammaRel, GetConfig()->m_Split, mode);
		}
		else if ( mode < 4 )
		{
			qr = (r==0)?0:pow(r, 1.0 / 2.22);
			qg = (g==0)?0:pow(g, 1.0 / 2.22);
			qb = (b==0)?0:pow(b, 1.0 / 2.22);
			qr = SnapToVideoGrid( qr, b10, lim );
			qg = SnapToVideoGrid( qg, b10, lim );
			qb = SnapToVideoGrid( qb, b10, lim );
			r=(qr<=0||qr>=1)?((extWTW && qr>1)?pow(min(qr,1.1),gamma):min(max(qr,0),1)):pow(qr, gamma);
			g=(qg<=0||qg>=1)?((extWTW && qg>1)?pow(min(qg,1.1),gamma):min(max(qg,0),1)):pow(qg, gamma);
			b=(qb<=0||qb>=1)?((extWTW && qb>1)?pow(min(qb,1.1),gamma):min(max(qb,0),1)):pow(qb, gamma);
		}

	}

	ccRef.ClearSpectrumLux();
	ccRef.SetRGBValue(ColorRGB(r,g,b),(GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerTransportReference(GetColorReference()):cRef);

	//Special case White redefined on Mascior disk to level 502 50.0% 92.254965 nits
	bool DVD = (GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual);
	double level = (abs(GetConfig()->m_DiffuseL-94.0)<0.5?92.254965:GetConfig()->m_DiffuseL) / 10000.;
	if (!i && GetConfig()->m_CCMode == CPS && mode == 5 && DVD)
		ccRef.SetRGBValue(ColorRGB(level,level,level),(GetColorReference().m_standard==UHDTV3||GetColorReference().m_standard==UHDTV4)?ContainerTransportReference(GetColorReference()):cRef);
}