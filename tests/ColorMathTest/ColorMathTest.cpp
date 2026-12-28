// ColorMathTest — 8-bit golden-master regression harness for libHCFR.
// See TEN-BIT-PIPELINE-PLAN.md (repo root), PR 1.
//
// Usage:
//   ColorMathTest gen    [goldenDir]   regenerate golden files (run ONLY on a known-good build)
//   ColorMathTest verify [goldenDir]   compare current libHCFR output against golden files
// goldenDir defaults to "golden" relative to the current directory.
// Exit code 0 = all pass, nonzero = mismatch/failure.
//
// T2/T3/T4/T6 dump deterministic tables and compare them exactly against checked-in goldens.
// Everything else is a self-contained oracle needing no golden file: T1 carries a frozen
// copy of the legacy quantizer, T5/T7/T8/T9 assert quantizer and generator invariants,
// T10 asserts gamut-basis consistency, T11 asserts BT.2390 tone-map monotonicity,
// T12 asserts the BT.2390 inverse LUT round-trips and never faults on an empty table,
// T14 asserts the CsvPercentToCode inverse round-trips every code the decode distinguishes,
// T18 asserts the whiter-than-white reference EOTF extension (bExtendSDR),
// T19 asserts the #193 archive extension trailer: round trip, unknown-tag skip,
// legacy bytes, rejections, the primitives, append-only values, and the legacy store,
// T22 asserts the test-color window paints each patch's own code, and T41 asserts the
// saturation-tracking hue/luminance errors and anchor transform. T44 writes a synthetic
// set with the .ti3 export writer and reads it back through the in-tree CGATS reader.
// T45 asserts that the #256 spectral-correction sync ends the same whichever comes
// first, a measurement or the sensor sheet, and pins its rules.
// T65 reads CSV files back through the export's own CSpreadSheet reader and pins
// their row and column counts (#257: a header-only sheet read as 0 columns).
// The .chc round-trip originally planned for the T7
// slot needs app-level linkage and is deliberately still not in this console harness.

#include <afx.h>
#include "../../libHCFR/Color.h"
#include "../../libHCFR/ArchiveExtension.h"
#include "../../libHCFR/ArchiveTags.h"
#include "../../libHCFR/SpectralCorrection.h"
#include <limits>
#include "../../libHCFR/SaturationTracking.h"
#include "../../libHCFR/Ti3Export.h"
#include "../../libHCFR/DeltaEITP.h"
#include "../../libHCFR/DeltaEFormulaLabel.h"
#include "../../Tools/spectro/cgats.h"
#include "../../CSpreadSheet.h"

#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <direct.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/utime.h>

static int g_failures = 0;

static void Fail(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf("FAIL: ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    ++g_failures;
}

//////////////////////////////////////////////////////////////////////////
// T1 — quantizer oracle.
// Frozen verbatim copy of ColorRGBDisplay::ConvertPercentToBYTE as of the
// PR-1 baseline (libHCFR/Color.cpp:1037-1067). DO NOT UPDATE this copy when
// the live function is refactored — it IS the 8-bit contract.
//////////////////////////////////////////////////////////////////////////
static BYTE Legacy_ConvertPercentToBYTE(double percent, bool is16_235)
{
    double coef;
    double offset;

    if (is16_235)
    {
        coef = (235.0 - 16.0) / 100.0;
        offset = 16.0;
    }
    else
    {
        coef = 255.0 / 100.0;
        offset = 0.0;
    }

    int result((int)floor(offset + percent * coef + 0.5));

    if(result < 0)
    {
        return 0;
    }
    else if(result > 255)
    {
        return 255;
    }
    else
    {
        return (BYTE)result;
    }
}

static void CheckT1Value(double pct, bool r)
{
    BYTE expected = Legacy_ConvertPercentToBYTE(pct, r);
    BYTE actual = ColorRGBDisplay::ConvertPercentToBYTE(pct, r);
    if (expected != actual)
        Fail("T1 pct=%.17g range=%d: legacy=%d live=%d", pct, (int)r, (int)expected, (int)actual);
}

static void RunT1()
{
    printf("T1 quantizer oracle...\n");
    for (int r = 0; r < 2; ++r)
    {
        bool lim = (r != 0);
        // dense sweep 0..100 step 1e-4 (1,000,001 points)
        for (int i = 0; i <= 1000000; ++i)
            CheckT1Value(i * 1e-4, lim);
        // exact 8-bit grid points, both conventions
        for (int c = 0; c <= 255; ++c)
        {
            CheckT1Value(c / 2.55, lim);
            CheckT1Value(c * 100.0 / 219.0, lim);
        }
        // clamping / out-of-range
        static const double edges[] = { -100.0, -5.0, -0.0001, 0.0, 100.0, 100.0001, 105.0, 200.0 };
        for (int e = 0; e < sizeof(edges)/sizeof(edges[0]); ++e)
            CheckT1Value(edges[e], lim);
    }
}

//////////////////////////////////////////////////////////////////////////
// T1b — ConvertPercentToCode (added by PR 2 of the 10-bit plan):
// bits=8 must equal the frozen legacy oracle at every input; bits=10 is
// checked structurally (endpoints, clamps, monotonicity, limited grid).
//////////////////////////////////////////////////////////////////////////
static void RunT1b()
{
    printf("T1b ConvertPercentToCode...\n");
    for (int r = 0; r < 2; ++r)
    {
        bool lim = (r != 0);
        // bits=8 == legacy oracle, dense sweep + grid + clamps
        for (int i = 0; i <= 1000000; ++i)
        {
            double pct = i * 1e-4;
            int code = ColorRGBDisplay::ConvertPercentToCode(pct, lim, 8);
            BYTE expected = Legacy_ConvertPercentToBYTE(pct, lim);
            if (code != (int)expected)
                Fail("T1b8 pct=%.17g range=%d: legacy=%d code=%d", pct, r, (int)expected, code);
        }
        static const double edges[] = { -100.0, -5.0, 0.0, 100.0, 105.0, 200.0 };
        for (int e = 0; e < sizeof(edges)/sizeof(edges[0]); ++e)
        {
            int code = ColorRGBDisplay::ConvertPercentToCode(edges[e], lim, 8);
            if (code != (int)Legacy_ConvertPercentToBYTE(edges[e], lim))
                Fail("T1b8 edge pct=%.17g range=%d", edges[e], r);
        }

        // bits=10: monotonic non-decreasing over the sweep, codes in range
        int prev = -1;
        for (int i = 0; i <= 1000000; ++i)
        {
            int code = ColorRGBDisplay::ConvertPercentToCode(i * 1e-4, lim, 10);
            if (code < prev)
                Fail("T1b10 non-monotonic at pct=%.17g range=%d (%d -> %d)", i * 1e-4, r, prev, code);
            if (code < 0 || code > 1023)
                Fail("T1b10 out of range at pct=%.17g range=%d: %d", i * 1e-4, r, code);
            prev = code;
        }
    }

    // bits=10 endpoints
    if (ColorRGBDisplay::ConvertPercentToCode(0.0, false, 10) != 0)    Fail("T1b10 full 0%% != 0");
    if (ColorRGBDisplay::ConvertPercentToCode(100.0, false, 10) != 1023) Fail("T1b10 full 100%% != 1023");
    if (ColorRGBDisplay::ConvertPercentToCode(0.0, true, 10) != 64)    Fail("T1b10 limited 0%% != 64");
    if (ColorRGBDisplay::ConvertPercentToCode(100.0, true, 10) != 940) Fail("T1b10 limited 100%% != 940");
    // bits=10 clamps (full-range convention: clamp to 0..maxCode)
    if (ColorRGBDisplay::ConvertPercentToCode(-5.0, false, 10) != 0)     Fail("T1b10 full clamp low");
    if (ColorRGBDisplay::ConvertPercentToCode(200.0, false, 10) != 1023) Fail("T1b10 full clamp high");

    // limited 10-bit grid: exactly 877 distinct codes (64..940) over 0..100%
    {
        std::vector<char> seen(1024, 0);
        for (int i = 0; i <= 1000000; ++i)
            seen[ColorRGBDisplay::ConvertPercentToCode(i * 1e-4, true, 10)] = 1;
        int distinct = 0;
        for (int c = 0; c < 1024; ++c) distinct += seen[c];
        if (distinct != 877)
            Fail("T1b10 limited grid: %d distinct codes, expected 877", distinct);
        if (!seen[64] || !seen[940] || seen[63] || seen[941])
            Fail("T1b10 limited grid bounds wrong");
    }
}

//////////////////////////////////////////////////////////////////////////
// T22 - test-color window oracle (pure assertion, no golden file): the code
// the window paints for a patch (TestWindowShownCode of TestWindowPickerCode)
// must be the patch's own 8-bit code in the range, the code the references
// snap to. The picker holds full-range codes and the window maps them to
// 16-235 for a limited generator; quantizing in full range first is a code
// off for ~1 in 5 levels.
//////////////////////////////////////////////////////////////////////////
static void RunT22()
{
    printf("T22 test-color window oracle...\n");
    for (int r = 0; r < 2; ++r)
    {
        bool lim = (r != 0);
        for (int i = -50000; i <= 1050000; ++i)
        {
            double pct = i * 1e-4;
            int want = ColorRGBDisplay::ConvertPercentToCode(pct, lim, 8);
            if (lim)
                want = want < 16 ? 16 : (want > 235 ? 235 : want);
            int picker = ColorRGBDisplay::TestWindowPickerCode(pct, lim);
            if (picker < 0 || picker > 255)
                Fail("T22 pct=%.17g range=%d: picker code %d out of 0..255", pct, r, picker);
            int shown = ColorRGBDisplay::TestWindowShownCode(picker, lim);
            if (shown != want)
                Fail("T22 pct=%.17g range=%d: window shows %d, patch code %d", pct, r, shown, want);
        }
    }
}

//////////////////////////////////////////////////////////////////////////
// Golden-file plumbing. Tables are built as strings (LF line endings,
// %.17g doubles) and either written (gen) or compared exactly (verify).
//////////////////////////////////////////////////////////////////////////
static bool g_genMode = false;
static std::string g_goldenDir;

static void HandleTable(const char* name, const std::string& content)
{
    std::string path = g_goldenDir + "\\" + name;
    if (g_genMode)
    {
        FILE* f = fopen(path.c_str(), "wb");
        if (!f) { Fail("%s: cannot write %s", name, path.c_str()); return; }
        fwrite(content.data(), 1, content.size(), f);
        fclose(f);
        printf("wrote %s (%u bytes)\n", path.c_str(), (unsigned)content.size());
        return;
    }
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) { Fail("%s: missing golden file %s (run 'gen' on a known-good build)", name, path.c_str()); return; }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    std::vector<char> buf(len > 0 ? (size_t)len : 1);
    size_t got = fread(&buf[0], 1, (size_t)len, f);
    fclose(f);
    if ((long)got != len || (size_t)len != content.size() ||
        (len > 0 && memcmp(&buf[0], content.data(), (size_t)len) != 0))
    {
        // locate the first differing line for a useful message
        size_t line = 1, i = 0, n = content.size() < (size_t)len ? content.size() : (size_t)len;
        while (i < n && buf[i] == content[(unsigned)i]) { if (content[(unsigned)i] == '\n') ++line; ++i; }
        Fail("%s: mismatch vs golden at line %u (golden %ld bytes, current %u bytes)",
             name, (unsigned)line, len, (unsigned)content.size());
    }
    else
        printf("%s OK\n", name);
}

static void AppendF(std::string& s, const char* fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    _vsnprintf(line, sizeof(line) - 1, fmt, ap);
    va_end(ap);
    line[sizeof(line) - 1] = 0;
    s += line;
}

//////////////////////////////////////////////////////////////////////////
// T2 — ArrayIndexToGrayLevel over all sizes x three rounding modes x both
// wire ranges. The range column selects the native code grid (219 limited /
// 255 full at 8 bits, 876 / 1023 at 10) exactly as SnapToVideoGrid does; the
// lim=1 rows are the historic values and must never move.
//////////////////////////////////////////////////////////////////////////
static void RunT2()
{
    printf("T2 grey-level tables...\n");
    std::string out;
    static const int sizes[] = { 2, 5, 6, 11, 12, 16, 21, 25, 101 };
    out += "# ArrayIndexToGrayLevel: size,mode,is16_235,index,%.17g\n";
    for (int s = 0; s < sizeof(sizes)/sizeof(sizes[0]); ++s)
    {
        int size = sizes[s];
        for (int mode = 0; mode < 3; ++mode)   // 0=normal, 1=roundDown, 2=10bit
        {
            bool rd  = (mode == 1);
            bool b10 = (mode == 2);
            for (int lim = 1; lim >= 0; --lim)
                for (int i = 0; i < size; ++i)
                    AppendF(out, "%d,%d,%d,%d,%.17g\n", size, mode, lim, i,
                            ArrayIndexToGrayLevel(i, size, rd, b10, lim != 0));
        }
    }
    HandleTable("T2_graylevels.txt", out);
}

//////////////////////////////////////////////////////////////////////////
// T3 — GrayLevelToGrayProp over a dense level sweep x three rounding modes x
// both wire ranges (see T2 on the range column).
//////////////////////////////////////////////////////////////////////////
static void RunT3()
{
    printf("T3 grey-level props...\n");
    std::string out;
    out += "# GrayLevelToGrayProp: mode,is16_235,i,%.17g, level = i*0.25\n";
    for (int mode = 0; mode < 3; ++mode)
    {
        bool rd  = (mode == 1);
        bool b10 = (mode == 2);
        for (int lim = 1; lim >= 0; --lim)
            for (int i = 0; i <= 400; ++i)      // 0..100 step 0.25
                AppendF(out, "%d,%d,%d,%.17g\n", mode, lim, i,
                        GrayLevelToGrayProp(i * 0.25, rd, b10, lim != 0));
    }
    HandleTable("T3_graylevelprop.txt", out);
}

//////////////////////////////////////////////////////////////////////////
// T4 — pattern-generation freeze: GenerateSaturationColors and the
// hardcoded (non-CSV) GenerateCC24Colors modes.
//////////////////////////////////////////////////////////////////////////
static void DumpTriplets(std::string& out, const ColorRGBDisplay* c, int n)
{
    for (int i = 0; i < n; ++i)
        AppendF(out, "%d,%.17g,%.17g,%.17g\n", i, c[i][0], c[i][1], c[i][2]);
}

static void RunT4()
{
    printf("T4 pattern generation...\n");
    std::string out;
    static const ColorStandard stds[] = { HDTV, UHDTV, UHDTV2, UHDTV3, UHDTV4 };
    static const bool combos[6][3] = {
        {true,false,false},{false,true,false},{false,false,true},
        {true,true,false},{false,true,true},{true,false,true} };
    static const int steps[] = { 4, 8, 10 };
    static const int eotfs[] = { 0, 5, 7 };

    out += "# GenerateSaturationColors(std,combo,steps,eotf) then triplets %.17g\n";
    for (int s = 0; s < sizeof(stds)/sizeof(stds[0]); ++s)
    {
        CColorReference ref(stds[s]);
        for (int c = 0; c < 6; ++c)
            for (int st = 0; st < sizeof(steps)/sizeof(steps[0]); ++st)
                for (int e = 0; e < sizeof(eotfs)/sizeof(eotfs[0]); ++e)
                {
                    std::vector<ColorRGBDisplay> buf(steps[st]);
                    GenerateSaturationColors(ref, &buf[0], steps[st],
                        combos[c][0], combos[c][1], combos[c][2], eotfs[e]);
                    AppendF(out, "SAT,%d,%d,%d,%d\n", (int)stds[s], c, steps[st], eotfs[e]);
                    DumpTriplets(out, &buf[0], steps[st]);
                }
    }

    out += "# GenerateCC24Colors(std,ccmode,eotf) hardcoded modes only\n";
    static const int ccmodes[]  = { GCD, MCD, CCSG, AXIS };
    static const int ccsizes[]  = { 24, 24, 96, 71 };	// AXIS = black + 7 ramps x 10
    // UHDTV3/UHDTV4 freeze the SDR inner->transport pseudo-space remap.
    static const ColorStandard ccstds[] = { HDTV, UHDTV2, UHDTV3, UHDTV4 };
    for (int s = 0; s < sizeof(ccstds)/sizeof(ccstds[0]); ++s)
    {
        CColorReference ref(ccstds[s]);
        for (int m = 0; m < sizeof(ccmodes)/sizeof(ccmodes[0]); ++m)
            for (int e = 0; e < 2; ++e)
            {
                int eotf = e ? 5 : 0;
                std::vector<ColorRGBDisplay> buf(96);
                bool ok = GenerateCC24Colors(ref, &buf[0], ccmodes[m], eotf);
                AppendF(out, "CC,%d,%d,%d,%d\n", (int)ccstds[s], ccmodes[m], eotf, ok ? 1 : 0);
                DumpTriplets(out, &buf[0], ccsizes[m]);
            }
    }

    // Full-range 8-bit variants (b10bit=false, is16_235=false): freezes the
    // native 255-grid quantization (PC levels), which the frozen limited rows
    // above do NOT exercise. Tags: SAT8F / CC8F.
    out += "# GenerateSaturationColors 8-bit full (std,combo,steps,eotf) then triplets %.17g\n";
    for (int s = 0; s < sizeof(stds)/sizeof(stds[0]); ++s)
    {
        CColorReference ref(stds[s]);
        for (int c = 0; c < 6; ++c)
            for (int st = 0; st < sizeof(steps)/sizeof(steps[0]); ++st)
                for (int e = 0; e < sizeof(eotfs)/sizeof(eotfs[0]); ++e)
                {
                    std::vector<ColorRGBDisplay> buf(steps[st]);
                    GenerateSaturationColors(ref, &buf[0], steps[st],
                        combos[c][0], combos[c][1], combos[c][2], eotfs[e], 1.0, false, false);
                    AppendF(out, "SAT8F,%d,%d,%d,%d\n", (int)stds[s], c, steps[st], eotfs[e]);
                    DumpTriplets(out, &buf[0], steps[st]);
                }
    }
    out += "# GenerateCC24Colors 8-bit full (std,ccmode,eotf) hardcoded modes only\n";
    for (int s = 0; s < sizeof(ccstds)/sizeof(ccstds[0]); ++s)
    {
        CColorReference ref(ccstds[s]);
        for (int m = 0; m < sizeof(ccmodes)/sizeof(ccmodes[0]); ++m)
            for (int e = 0; e < 2; ++e)
            {
                int eotf = e ? 5 : 0;
                std::vector<ColorRGBDisplay> buf(96);
                bool ok = GenerateCC24Colors(ref, &buf[0], ccmodes[m], eotf, false, false);
                AppendF(out, "CC8F,%d,%d,%d,%d\n", (int)ccstds[s], ccmodes[m], eotf, ok ? 1 : 0);
                DumpTriplets(out, &buf[0], ccsizes[m]);
            }
    }

    // Native 10-bit grid variants (b10bit=true), for BOTH output ranges:
    // limited/16-235 (876 grid) and full/PC (1023 grid). Freezes the range-aware
    // single-rounding native quantization; appended so the 8-bit rows stay
    // byte-identical. Tags: SAT10/CC10 (limited), SAT10F/CC10F (full).
    for (int rng = 0; rng < 2; ++rng)
    {
        bool lim = (rng == 0);
        const char* satTag = lim ? "SAT10" : "SAT10F";
        const char* ccTag  = lim ? "CC10"  : "CC10F";
        AppendF(out, "# GenerateSaturationColors 10-bit %s (std,combo,steps,eotf) then triplets %%.17g\n", lim ? "limited" : "full");
        for (int s = 0; s < sizeof(stds)/sizeof(stds[0]); ++s)
        {
            CColorReference ref(stds[s]);
            for (int c = 0; c < 6; ++c)
                for (int st = 0; st < sizeof(steps)/sizeof(steps[0]); ++st)
                    for (int e = 0; e < sizeof(eotfs)/sizeof(eotfs[0]); ++e)
                    {
                        std::vector<ColorRGBDisplay> buf(steps[st]);
                        GenerateSaturationColors(ref, &buf[0], steps[st],
                            combos[c][0], combos[c][1], combos[c][2], eotfs[e], 1.0, true, lim);
                        AppendF(out, "%s,%d,%d,%d,%d\n", satTag, (int)stds[s], c, steps[st], eotfs[e]);
                        DumpTriplets(out, &buf[0], steps[st]);
                    }
        }

        AppendF(out, "# GenerateCC24Colors 10-bit %s (std,ccmode,eotf) hardcoded modes only\n", lim ? "limited" : "full");
        for (int s = 0; s < sizeof(ccstds)/sizeof(ccstds[0]); ++s)
        {
            CColorReference ref(ccstds[s]);
            for (int m = 0; m < sizeof(ccmodes)/sizeof(ccmodes[0]); ++m)
                for (int e = 0; e < 2; ++e)
                {
                    int eotf = e ? 5 : 0;
                    std::vector<ColorRGBDisplay> buf(96);
                    bool ok = GenerateCC24Colors(ref, &buf[0], ccmodes[m], eotf, true, lim);
                    AppendF(out, "%s,%d,%d,%d,%d\n", ccTag, (int)ccstds[s], ccmodes[m], eotf, ok ? 1 : 0);
                    DumpTriplets(out, &buf[0], ccsizes[m]);
                }
        }
    }
    HandleTable("T4_patterns.txt", out);
}

//////////////////////////////////////////////////////////////////////////
// T5 — rPI (PGenerator) emission quantizers (added by PR 3): bits=8 must
// reproduce the legacy DisplayRGBColorrPI wire math exactly; bits=10 is
// checked structurally.
//////////////////////////////////////////////////////////////////////////
static void RunT5()
{
    printf("T5 rPI emission quantizers...\n");
    // bits=8 patch == frozen legacy formulas
    // sweep 0..120% so super-white (>100%) is covered: limited now clamps at the
    // code max (255), not legal white (235); full is unchanged.
    for (int i = 0; i <= 1200000; ++i)
    {
        double pct = i * 1e-4;
        int lgFull = (int)floor(pct / 100.0 * 255.0 + 0.5);
        lgFull = lgFull < 0 ? 0 : (lgFull > 255 ? 255 : lgFull);
        if (PiPercentToCode(pct, false, 8) != lgFull)
            Fail("T5 full8 pct=%.17g", pct);
        int lgLim = (int)floor(pct / 100.0 * 219.0 + 16.5);
        lgLim = lgLim < 0 ? 0 : (lgLim > 255 ? 255 : lgLim);
        if (PiPercentToCode(pct, true, 8) != lgLim)
            Fail("T5 lim8 pct=%.17g", pct);
    }
    // bits=8 background == frozen legacy formulas (v in the 0..255 domain)
    for (int i = 0; i <= 255000; ++i)
    {
        double v = i * 1e-3;
        if (PiBackground8ToCode(v, false, 8) != (int)v)
            Fail("T5 bgfull8 v=%.17g", v);
        if (PiBackground8ToCode(v, true, 8) != (int)floor(v / 255.0 * 219.0 + 16.5))
            Fail("T5 bglim8 v=%.17g", v);
    }
    // bits=10 endpoints and clamps
    if (PiPercentToCode(0.0, false, 10) != 0)      Fail("T5 full10 0%%");
    if (PiPercentToCode(100.0, false, 10) != 1023) Fail("T5 full10 100%%");
    if (PiPercentToCode(0.0, true, 10) != 64)      Fail("T5 lim10 0%%");
    if (PiPercentToCode(100.0, true, 10) != 940)   Fail("T5 lim10 100%%");
    if (PiPercentToCode(-5.0, false, 10) != 0)     Fail("T5 full10 clamp low");
    if (PiPercentToCode(200.0, false, 10) != 1023) Fail("T5 full10 clamp high");
    if (PiPercentToCode(200.0, true, 10) != 1023)  Fail("T5 lim10 clamp high");
    if (PiBackground8ToCode(0.0, true, 10) != 64)    Fail("T5 bglim10 0");
    if (PiBackground8ToCode(255.0, true, 10) != 940) Fail("T5 bglim10 255");
    if (PiBackground8ToCode(255.0, false, 10) != 1023) Fail("T5 bgfull10 255");
    // bits=10 monotonic + limited grid = 877 distinct codes
    for (int r = 0; r < 2; ++r)
    {
        bool lim = (r != 0);
        int prev = -1;
        std::vector<char> seen(1024, 0);
        for (int i = 0; i <= 1200000; ++i)
        {
            int code = PiPercentToCode(i * 1e-4, lim, 10);
            if (code < prev) Fail("T5 10bit non-monotonic range=%d pct=%.17g", r, i * 1e-4);
            prev = code;
            seen[code] = 1;
        }
        int distinct = 0;
        for (int c = 0; c < 1024; ++c) distinct += seen[c];
        if (lim && distinct != 960) Fail("T5 lim10 grid: %d distinct, expected 960", distinct);
        if (!lim && distinct != 1024) Fail("T5 full10 grid: %d distinct, expected 1024", distinct);
    }
}

//////////////////////////////////////////////////////////////////////////
// T6 — GetColorRef COLORREF packing.
//////////////////////////////////////////////////////////////////////////
static void RunT6()
{
    printf("T6 COLORREF packing...\n");
    std::string out;
    out += "# GetColorRef(r%%,g%%,b%%,is16_235) -> 0xXXXXXXXX\n";
    static const double pcts[] = { 0.0, 1.0, 10.5, 25.3, 50.0, 62.1, 75.5, 99.0, 100.0 };
    const int n = sizeof(pcts)/sizeof(pcts[0]);
    for (int r = 0; r < 2; ++r)
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j)
            {
                ColorRGBDisplay c(pcts[i], pcts[j], pcts[(i + j) % n]);
                AppendF(out, "%d,%.17g,%.17g,%.17g,0x%08lX\n", r,
                        c[0], c[1], c[2], (unsigned long)c.GetColorRef(r != 0));
            }
    HandleTable("T6_colorref.txt", out);
}

//////////////////////////////////////////////////////////////////////////
// T7 — GenerateProfileColors (display-profiling cube patch set). The whole
// feature relies on this being DETERMINISTIC: a saved .chc stores only the
// cube size + gray-extras flag and regenerates the exact patch list on load,
// and the reference / export paths index it by position. If the ordering or
// count ever changes, saved profiles silently mis-map. Locks the exact counts
// (which also drive the pane's preset labels) and the ordering contract. No
// golden file: all values are asserted inline.
//////////////////////////////////////////////////////////////////////////
static void RunT7()
{
    printf("T7 GenerateProfileColors determinism...\n");
    // { cube N, count WITH gray/near-black extras } — must match the pane presets
    static const int cases[5][2] = { {5,150}, {9,754}, {11,1350}, {17,4938}, {21,9270} };
    for (int c = 0; c < 5; ++c)
    {
        int N = cases[c][0], expExt = cases[c][1];
        int plain = GenerateProfileColors(NULL, 0, N, false);
        if (plain != N*N*N) Fail("T7 cube %d plain count %d != %d", N, plain, N*N*N);
        int ext = GenerateProfileColors(NULL, 0, N, true);
        if (ext != expExt) Fail("T7 cube %d extras count %d != %d", N, ext, expExt);

        std::vector<ColorRGBDisplay> a(ext), b(ext);
        int fa = GenerateProfileColors(&a[0], ext, N, true);
        int fb = GenerateProfileColors(&b[0], ext, N, true);
        if (fa != ext || fb != ext) Fail("T7 cube %d fill count mismatch (%d/%d)", N, fa, fb);
        for (int i = 0; i < ext; ++i)
            if (a[i][0] != b[i][0] || a[i][1] != b[i][1] || a[i][2] != b[i][2])
            { Fail("T7 cube %d non-deterministic at index %d", N, i); break; }
    }

    // ordering: r slowest, b fastest; first = black, last cube node = white
    std::vector<ColorRGBDisplay> g(125);
    GenerateProfileColors(&g[0], 125, 5, false);
    if (g[0][0] != 0.0 || g[0][1] != 0.0 || g[0][2] != 0.0) Fail("T7 patch 0 not black");
    if (g[1][0] != 0.0 || g[1][1] != 0.0 || fabs(g[1][2] - 25.0) > 1e-9) Fail("T7 patch 1 not (0,0,25)");
    if (fabs(g[124][0] - 100.0) > 1e-9 || fabs(g[124][2] - 100.0) > 1e-9) Fail("T7 last cube node not white");

    // bad cube sizes rejected; buffer overflow caught
    if (GenerateProfileColors(NULL, 0, 1, false)  != -1) Fail("T7 cube size 1 not rejected");
    if (GenerateProfileColors(NULL, 0, 22, false) != -1) Fail("T7 cube size 22 not rejected");
    std::vector<ColorRGBDisplay> tiny(10);
    if (GenerateProfileColors(&tiny[0], 10, 5, false) != -1) Fail("T7 buffer overflow not caught");
}

// T8 — SnapToVideoGrid oracle: the shared patch/reference/sensor grid
// quantizer must hit the exact native grid for every (bit depth, range)
// combo: 219 / 255 (8-bit limited/full), 876 / 1023 (10-bit limited/full).
// 8-bit limited must equal the historical floor(v*219+0.5)/219 form exactly.
//////////////////////////////////////////////////////////////////////////
static void RunT8()
{
    printf("T8 SnapToVideoGrid oracle...\n");
    static const struct { bool b10, lim; double grid; } combos[] = {
        { false, true,  219.  }, { false, false, 255.  },
        { true,  true,  876.  }, { true,  false, 1023. },
    };
    for (int c = 0; c < 4; ++c)
    {
        const double grid = combos[c].grid;
        for (int i = 0; i <= 1000000; ++i)      // v = 0..1 step 1e-6
        {
            double v = i * 1e-6;
            double got = SnapToVideoGrid(v, combos[c].b10, combos[c].lim);
            // contract includes the 1e-9 tie-breaker: exact half-code ties
            // round up deterministically (see SnapToVideoGrid in Color.cpp)
            double want = floor(v * grid + 0.5 + 1e-9) / grid;
            if (got != want)
                Fail("T8 b10=%d lim=%d v=%.17g got=%.17g want=%.17g",
                     combos[c].b10, combos[c].lim, v, got, want);
            // result must sit on an integer code of its grid (allow last-ULP
            // noise from the /grid*grid round trip; a wrong grid is off by ~0.2+)
            double code = got * grid;
            if (fabs(code - floor(code + 0.5)) > 1e-6)
                Fail("T8 off-grid b10=%d lim=%d v=%.17g code=%.17g",
                     combos[c].b10, combos[c].lim, v, code);
        }
        // legacy byte-identity spot check for 8-bit limited
        if (!combos[c].b10 && combos[c].lim)
            for (int i = 0; i <= 1000; ++i)
            {
                double v = i * 1e-3;
                if (SnapToVideoGrid(v, false, true) != floor((v * 219.) + 0.5) / 219.)
                    Fail("T8 legacy219 v=%.17g", v);
            }
    }
}

//////////////////////////////////////////////////////////////////////////
// T9 — quantizer equivalence oracle (pure assertion, no golden file).
// Freezes two invariants that let the generators, the shared SnapToVideoGrid
// signal/reference quantizer, and the rPI wire emitter all agree on a single
// code for every (bit depth, range) combo: 219/255 (8-bit limited/full),
// 876/1023 (10-bit limited/full).
//   1. Generator grid-form floor(v*grid+0.5+1e-9) selects the SAME integer
//      code as SnapToVideoGrid(v)*grid for a dense deterministic sweep of v:
//      every code center k/grid, every half-code tie (k+0.5)/grid, that tie
//      +/- 1e-12 and +/- 2e-10 of dust, and a golden-ratio low-discrepancy
//      sweep. For 8-bit limited the historical /2.19 percent form is also
//      shown to be the same code (k/2.19/100 == k/219 to 1e-12).
//   2. Emitter stability: an on-grid signal snapped by SnapToVideoGrid passes
//      through PiPercentToCode without moving a code — code == k + black
//      offset (16/0/64/0 for lim8/full8/lim10/full10).
//////////////////////////////////////////////////////////////////////////
static void RunT9()
{
    printf("T9 quantizer equivalence oracle...\n");
    static const struct { bool b10, lim; double grid; int bits; int offset; } combos[] = {
        { false, true,  219.,  8,  16 }, { false, false, 255.,  8,  0 },
        { true,  true,  876.,  10, 64 }, { true,  false, 1023., 10, 0 },
    };
    for (int c = 0; c < 4; ++c)
    {
        const double grid   = combos[c].grid;
        const bool   b10    = combos[c].b10;
        const bool   lim    = combos[c].lim;
        const int    bits   = combos[c].bits;
        const int    offset = combos[c].offset;
        const int    gi     = (int)grid;

        // ---- Part 1: generator grid-form code == SnapToVideoGrid code.
        // Each closure input asserts the two integer codes are identical, and
        // (8-bit limited only) the /2.19 percent form is the same code.
        struct Local {
            static void checkCode(double v, double grid, bool b10, bool lim)
            {
                int genCode  = (int)floor(v * grid + 0.5 + 1e-9);
                int snapCode = (int)floor(SnapToVideoGrid(v, b10, lim) * grid + 0.5);
                if (genCode != snapCode)
                    Fail("T9 code mismatch grid=%.0f v=%.17g gen=%d snap=%d",
                         grid, v, genCode, snapCode);
                if (!b10 && lim)   // /2.19 percent form: same code as k/219
                {
                    double a = floor(v * 219. + 0.5 + 1e-9) / 2.19 / 100.;
                    double b = SnapToVideoGrid(v, false, true);
                    if (fabs(a - b) > 1e-12)
                        Fail("T9 pct-form grid=219 v=%.17g /2.19/100=%.17g snap=%.17g",
                             v, a, b);
                }
            }
        };
        for (int k = 0; k <= gi; ++k)
        {
            Local::checkCode((double)k / grid, grid, b10, lim);        // code center
            double tie = ((double)k + 0.5) / grid;                     // half-code tie
            Local::checkCode(tie,          grid, b10, lim);
            Local::checkCode(tie + 1e-12,  grid, b10, lim);
            Local::checkCode(tie - 1e-12,  grid, b10, lim);
            Local::checkCode(tie + 2e-10,  grid, b10, lim);
            Local::checkCode(tie - 2e-10,  grid, b10, lim);
        }
        for (int n = 1; n <= 2000; ++n)                               // golden-ratio sweep
            Local::checkCode(fmod(0.6180339887498949 * n, 1.0), grid, b10, lim);

        // ---- Part 2: emitter stability for on-grid inputs.
        for (int k = 0; k <= gi; ++k)
        {
            double p = SnapToVideoGrid((double)k / grid, b10, lim) * 100.;
            int code = PiPercentToCode(p, lim, bits);
            if (code != k + offset)
                Fail("T9 emitter grid=%.0f k=%d p=%.17g: PiPercentToCode=%d expected=%d",
                     grid, k, p, code, k + offset);
        }
    }
}

//////////////////////////////////////////////////////////////////////////
// T10 — gamut-basis consistency oracle (pure assertion, no golden file).
//
// Closes a real gap: dE-based tests are blind to which BASIS a consumer plots
// against, because a point can be drawn in completely the wrong place while its
// dE reads exactly 0.000. The 3D viewer built its gamut solid straight from
// CColorReference::GetRed/Green/Blue, but HDTVa/HDTVb do not carry a gamut
// there - HDTVa holds the 75% saturation/amplitude PATCH chromaticities and
// HDTVb the plasma-optimized color-checker ones, both far inside Rec.709. So
// the solid was a small desaturated triangle while the references themselves
// are manufactured in real Rec.709 by SetRGBValue's substitution, and a perfect
// simulated display plotted its own targets outside the solid at dE 0.00.
//
// The invariant: the basis a consumer uses for GEOMETRY must be the same basis
// the references were BUILT in. Two legs, over every standard in the enum
// except CUSTOM (see the carve-outs below):
//   1. Round trip. SetRGBValue(rgb, S) is how the app manufactures a reference;
//      decoding that XYZ in SpecialModeGamutReference(S) must return rgb. Any
//      standard whose geometry basis disagrees with its construction basis
//      lands outside the unit cube here. Verified by mutation: reverting the
//      helper to a plain `return active` fails 600 assertions - 240 on HDTVa
//      (red decodes to 1.267,-0.072,-0.071 instead of 1,0,0), 240 on HDTVb,
//      120 on CC6, and none at all on the other eight standards.
//   2. Helper agreement. SpecialModeGamutReference must reproduce GetRGBValue's
//      own inline substitution exactly, so the two cannot drift apart.
//
// Each standard runs under three white targets, and that is load-bearing rather
// than thoroughness for its own sake: the special modes' construction basis is a
// FIXED Rec.709/D65 (SetRGBValue builds CColorReference(HDTV) unconditionally),
// so a helper that carried the active white over would pass every default-white
// case and fail 270 assertions the moment a non-D65 white is selected. The first
// version of this helper did exactly that.
//
// SCOPE: this pins the helper's CONTRACT, not its application. Nothing here can
// see C3DColorView - if the viewer stopped calling SpecialModeGamutReference, T10
// would stay green. That call site is funnelled through a single
// SceneGamutReference() in Color3DView.cpp to keep the blast radius of such a
// regression to one line; the display itself is still only checked on screen.
//
// CUSTOM is deliberately absent: CColorReference's CUSTOM branch writes its
// primaries THROUGH the default `primaries` pointer, which still aims at the
// global primariesRec601 array, so merely constructing one corrupts SDTV for
// the rest of the process. Constructing it here would poison later tests.
// CC6 (the unused enum slot) runs leg 1 only: GetRGBValue's substitution
// predicate omits CC6 while SetRGBValue's and GetDeltaE's include it, a latent
// inconsistency in dead-but-present code that leg 2 would trip over.
//////////////////////////////////////////////////////////////////////////
static void RunT10()
{
    printf("T10 gamut-basis consistency oracle...\n");
    static const struct { ColorStandard cs; const char* name; } stds[] = {
        { PALSECAM, "PALSECAM" }, { SDTV,   "SDTV"   }, { HDTV,   "HDTV"   },
        { HDTVa,    "HDTVa"    }, { HDTVb,  "HDTVb"  }, { sRGB,   "sRGB"   },
        { UHDTV,    "UHDTV"    }, { UHDTV2, "UHDTV2" }, { UHDTV3, "UHDTV3" },
        { UHDTV4,   "UHDTV4"   }, { CC6,    "CC6"    },
    };
    // cube corners, face centres, grey, and a few off-axis points
    static const double rgbs[][3] = {
        {0,0,0}, {1,0,0}, {0,1,0}, {0,0,1}, {1,1,0}, {0,1,1}, {1,0,1}, {1,1,1},
        {0.5,0,0}, {0,0.5,0}, {0,0,0.5}, {0.5,0.5,0.5},
        {0.75,0.25,0.10}, {0.10,0.75,0.25}, {0.25,0.10,0.75},
    };
    // White targets matter: the special standards' construction basis is a FIXED
    // Rec.709/D65 (SetRGBValue builds CColorReference(HDTV) unconditionally), so a
    // geometry basis that tracked the active white instead would break leg 1 for
    // every non-D65 white while passing under the default.
    enum { W_DEFAULT, W_NAMED, W_CUSTOM, W_COUNT };
    static const char * wName[W_COUNT] = { "D65", "D75", "custom" };

    const int nStd = (int)(sizeof(stds) / sizeof(stds[0]));
    const int nRGB = (int)(sizeof(rgbs) / sizeof(rgbs[0]));

    for (int s = 0; s < nStd; ++s)
    for (int w = 0; w < W_COUNT; ++w)
    {
        CColorReference ref =
            (w == W_NAMED)  ? CColorReference(stds[s].cs, D75) :
            (w == W_CUSTOM) ? CColorReference(stds[s].cs, DCUST, -1.0, " modified",
                                              ColorXYZ(ColorxyY(0.2900, 0.3000)))
                            : CColorReference(stds[s].cs);
        CColorReference gref = SpecialModeGamutReference(ref);
        char tag[48];
        _snprintf(tag, sizeof(tag) - 1, "%s/%s", stds[s].name, wName[w]);
        tag[sizeof(tag) - 1] = 0;

        // Ordinary standards must come back untouched - the helper is only ever
        // allowed to act on the special ones.
        bool special = (stds[s].cs == HDTVa || stds[s].cs == HDTVb || stds[s].cs == CC6);
        if (!special)
            for (int k = 0; k < 3; ++k)
                if (fabs(ref.GetWhite()[k] - gref.GetWhite()[k]) > 1e-12)
                    Fail("T10 %s: helper altered a non-special reference, white component "
                         "%d: %.17g -> %.17g", tag, k, ref.GetWhite()[k], gref.GetWhite()[k]);

        for (int i = 0; i < nRGB; ++i)
        {
            ColorRGB rgb(rgbs[i][0], rgbs[i][1], rgbs[i][2]);
            CColor c;
            c.SetRGBValue(rgb, ref);

            // ---- Leg 1: construction basis == geometry basis.
            ColorRGB back(c.GetXYZValue(), gref);
            for (int k = 0; k < 3; ++k)
                if (fabs(back[k] - rgb[k]) > 1e-9)
                    Fail("T10 %s rgb=(%.2f,%.2f,%.2f): reference is outside the plotted "
                         "gamut basis, channel %d came back %.6f (expected %.6f)",
                         tag, rgb[0], rgb[1], rgb[2], k, back[k], rgb[k]);

            // ---- Leg 2: helper == GetRGBValue's own inline substitution.
            if (stds[s].cs == CC6)
                continue;
            ColorRGB viaGetter = c.GetRGBValue(ref);
            for (int k = 0; k < 3; ++k)
                if (fabs(viaGetter[k] - back[k]) > 1e-9)
                    Fail("T10 %s rgb=(%.2f,%.2f,%.2f): SpecialModeGamutReference disagrees "
                         "with GetRGBValue, channel %d: %.17g vs %.17g",
                         tag, rgb[0], rgb[1], rgb[2], k, back[k], viaGetter[k]);
        }
    }
}

//////////////////////////////////////////////////////////////////////////
// T11 - BT.2390 tone-map monotonicity oracle (pure assertion, no golden file).
//
// Closes the near-black half of the tone-mapping curve, which no dE-based
// harness can see: /accuracytest runs every tone-map combo with MasterMinL and
// TargetMinL pinned to 0, and a reference that is wrong in exactly the same way
// as the modelled sensor still reads dE 0.000.
//
// The bug this pins: BT2390ToneMap normalises the signal against the mastering
// display's black (E1 = (E - PQ(MinML)) / d), runs the knee, and then only
// applies BT.2390's black lift when E2 landed inside [0,1]. Anything that fell
// out of that window dropped to the raw, UN-tone-mapped PQ curve, so near-black
// got no lift at all while the highlights were still rolled off - Y target at 0%
// (which returns the display black target directly) could come out ABOVE Y
// target at 1-5%. Two inputs land in that dead zone: a signal below the
// mastering black (negative E1, so negative E2), and a target peak below a third
// of the mastering range (negative KS, so the knee itself returns a negative
// E2). The E2 floor in Color.cpp covers both.
//
// The invariant is the weakest thing that catches it and stays true of any sane
// EOTF: an electro-optical transfer function must be non-decreasing in the
// signal. Verified by mutation - dropping the E2 floor in Color.cpp fails 2880
// of the 4320 configurations swept here (and 54 of T12's 72). Four more
// mutations of the same block are killed from this test: writing the floor as
// max(E2, 0.0) fails 240 (the NaN at TargetMaxL == MasterMaxL == 10000 becomes
// 0, so full white reads as black), clamping E1's top end fails 600 on the peak
// check below, dropping the d > 0 guard fails 10 of the 18 degenerate configs,
// and flooring E1 rather than E2 - the narrower fix, which covers only the
// sub-black half - still fails 92.
//
// The grid deliberately mixes MasterMinL above and below TargetMinL: the
// sub-black dead zone only opens when the mastering black is nonzero, and
// BT2390ToneMap's own `if (m_MinML > m_MinTL) m_MinML = m_MinTL` clamp shrinks
// it again from the other side.
//
// Where the grid deliberately does NOT go. The invariant below is stated
// absolutely, but it is only swept over a band where it currently holds: the
// black lift's exponent p = min(1/b, 4*BS) falls under 1 when Black Slope drops
// below 0.25, or when b exceeds 1 from a high target black against a low
// diffuse white. p < 1 makes the lift's slope diverge as E2 -> 1 and turns the
// curve over MID-SCALE - a third non-monotonic band, distinct from both
// near-black mechanisms above, pre-existing and untouched by the E2 floor (225
// of 5760 UI-reachable configurations, every one at BS = 0.1, and identical on
// main). BS is pinned to {1.0, 2.0} and diffuse to {94.37844, 203} to stay
// clear of both entrances; widen either and T11 becomes a test of that band
// instead of this fix. (203 is BT.2408's reference white and sits just above
// the References page's own DiffuseL cap of 200, so it reaches libHCFR only
// through an INI - a separate question from what this test covers.)
//////////////////////////////////////////////////////////////////////////
static void RunT11()
{
    printf("T11 BT.2390 tone-map monotonicity oracle...\n");

    static const double minMLs[] = { 0.0, 0.0001, 0.001, 0.005, 0.05, 0.5 };
    static const double maxMLs[] = { 1000.0, 4000.0, 10000.0 };
    static const double minTLs[] = { 0.0, 0.005, 0.05, 0.1, 0.3 };
    // Three of these columns exist for a specific regime, not for coverage:
    //  - 2000 is above the 1000-nit mastering peak, the EXPANSION region (a
    //    display brighter than the disc), where a clamp on E1's top end
    //    flat-lines the whole top of the curve.
    //  - 30 is low enough against these mastering peaks to drive
    //    KS = 1.5*maxL - 0.5 NEGATIVE, which lets the Hermite knee return a
    //    negative E2 at signal 0 and, before the E2 floor, dropped the bottom
    //    of the curve to raw PQ - the same 0%-above-1% inversion from a second
    //    mechanism. Without this column every config here has KS > 0.
    //  - 10000 equals a mastering peak AND is the top of the PQ range, the one
    //    place E1, KS and maxL all land on exactly 1 at full signal, so the knee
    //    runs with T = 0/0 and E2 comes out NaN. That NaN has to keep falling
    //    through to raw PQ; a floor written as max(E2, 0.0) answers 0 for it and
    //    full white reads as black. 1000 is the same equality lower down, where
    //    PQ(MasterMaxL) < 1 keeps E1 away from the singular point.
    static const double maxTLs[] = { 30.0, 120.0, 400.0, 1000.0, 2000.0, 10000.0 };
    // Both pinned clear of the p < 1 band described above, not for coverage.
    static const double diffuses[] = { 94.37844, 203.0 };
    static const double bFacts[] = { 1.0, 2.0 };          // m_BT2390_BS
    static const double e2Facts[] = { 0.0, 1.0 };         // m_BT2390_WS

    // Sample on the inverse LUT's own 1/1024 grid rather than a coarser one, so
    // the oracle's resolution is not the thing that decides what it can see.
    const int steps = 1024;
    int configs = 0;

    for (int a = 0; a < _countof(minMLs); a++)
    for (int b = 0; b < _countof(maxMLs); b++)
    for (int c = 0; c < _countof(minTLs); c++)
    for (int d = 0; d < _countof(maxTLs); d++)
    for (int e = 0; e < _countof(diffuses); e++)
    for (int f = 0; f < _countof(bFacts); f++)
    for (int g = 0; g < _countof(e2Facts); g++)
    {
        configs++;
        double prev = -1.0;
        for (int i = 0; i <= steps; i++)
        {
            const double valx = (double)i / steps;
            const double y = getL_EOTF(valx, noDataColor, noDataColor, 0.0, 0.0, 5,
                                       diffuses[e], minMLs[a], maxMLs[b],
                                       minTLs[c], maxTLs[d], true, false, 1.2,
                                       bFacts[f], e2Facts[g], 25.0) * 100.0;
            if (y < prev - 1e-9)
            {
                Fail("T11 MasterMin=%g MasterMax=%g TargetMin=%g TargetMax=%g "
                     "diffuse=%g BS=%g WS=%g: tone-mapped PQ target falls from "
                     "%.6f to %.6f cd/m2 at signal %.4f",
                     minMLs[a], maxMLs[b], minTLs[c], maxTLs[d], diffuses[e],
                     bFacts[f], e2Facts[g], prev, y, valx);
                break;      // one report per configuration
            }
            prev = y;
        }

        // Peak reach. Monotonicity alone cannot see a curve that goes FLAT
        // early - that is still non-decreasing - so pin the endpoint too: full
        // signal must land on the display's peak, whatever the mastering peak
        // was. Clamping E1's top end broke exactly this, pinning everything
        // above the mastering peak to PQ(MasterMaxL): a 1000-nit-mastered disc
        // on a 2000-nit target returned 1000 here instead of 2000, flat across
        // the whole top of the grid, with T11 none the wiser.
        const double peak = getL_EOTF(1.0, noDataColor, noDataColor, 0.0, 0.0, 5,
                                      diffuses[e], minMLs[a], maxMLs[b],
                                      minTLs[c], maxTLs[d], true, false, 1.2,
                                      bFacts[f], e2Facts[g], 25.0) * 100.0;
        if (fabs(peak - maxTLs[d]) > 1e-6 * maxTLs[d])
            Fail("T11 MasterMin=%g MasterMax=%g TargetMin=%g TargetMax=%g "
                 "diffuse=%g BS=%g WS=%g: full signal reaches %.4f cd/m2, "
                 "expected the display peak %.4f",
                 minMLs[a], maxMLs[b], minTLs[c], maxTLs[d], diffuses[e],
                 bFacts[f], e2Facts[g], peak, maxTLs[d]);
    }
    printf("  %d tone-map configurations swept\n", configs);

    // Degenerate mastering metadata. MasterMaxL = 0 makes the PQ span d zero or
    // negative, so E1, minL and maxL all come out +/-inf or NaN. The References
    // page cannot produce it - it validates MasterMaxL to [100, 10000] and
    // MasterMinL to [0, 0.5], and the smallest d over the corners of all four
    // luminance fields is 0.0733 - so it arrives from a hand-edited INI, which
    // is read back without re-validation, or from a direct caller of the public
    // getL_EOTF. The E2 floor has to stay OFF for those: an infinite
    // b turns the black lift into a NaN, and min(NaN, cap) resolves to the full
    // target peak, so a signal of 1e-7 returned the whole 1000-nit target peak
    // while 1e-5 next door returned 4e-9. Sampled on a sub-grid ladder because
    // that is where it lives - the coarsest failing signal is well under 1/1024 -
    // and starting above 0, since x = 0 takes the early return at the top of
    // getL_EOTF and is the separate, pre-existing 0%-above-1% case this does not
    // touch.
    {
        static const double degenMinMLs[] = { 0.0, 0.05, 0.5 };
        static const double degenMinTLs[] = { 0.0, 0.005, 0.05 };
        static const double degenMaxTLs[] = { 120.0, 1000.0 };
        static const double ladder[] = { 1e-9, 1e-8, 1e-7, 1e-6, 1e-5, 1e-4, 1e-3 };
        int degen = 0;
        for (int a = 0; a < _countof(degenMinMLs); a++)
        for (int c = 0; c < _countof(degenMinTLs); c++)
        for (int d = 0; d < _countof(degenMaxTLs); d++)
        {
            degen++;
            double prev = -1.0;
            for (int i = 0; i < _countof(ladder); i++)
            {
                const double y = getL_EOTF(ladder[i], noDataColor, noDataColor, 0.0, 0.0, 5,
                                           94.37844, degenMinMLs[a], 0.0,
                                           degenMinTLs[c], degenMaxTLs[d], true, false, 1.2,
                                           1.0, 0.0, 25.0) * 100.0;
                if (y < prev - 1e-12)
                {
                    Fail("T11 degenerate MasterMin=%g MasterMax=0 TargetMin=%g TargetMax=%g: "
                         "target falls from %.9f to %.9f cd/m2 at signal %g",
                         degenMinMLs[a], degenMinTLs[c], degenMaxTLs[d], prev, y, ladder[i]);
                    break;
                }
                prev = y;
            }
        }
        printf("  %d degenerate-metadata configurations swept\n", degen);
    }
}

//////////////////////////////////////////////////////////////////////////
// T12 - BT.2390 inverse-LUT oracle (pure assertion, no golden file).
//
// T11 only reaches the FORWARD direction: its getL_EOTF call passes a positive
// mode, so case -10 - the LUT build and the nearest-neighbour search over it -
// had no coverage at all. This closes that. The per-signal math is now one
// shared BT2390ToneMap, so both oracles pin the same curve rather than two
// copies of it, but everything around it on the inverse side is only reachable
// from here, and it gets two things wrong on its own:
//
// 1. MATH-008, the empty-LUT fault. case -10 used to build the table by
//    re-entering getL_EOTF with mode 5 and cBT2390 = TRUE, which meant the
//    build had to survive the guards at the top of that function and the
//    `ToneMap && mode == 5` promotion to case 10. Two ways through without a
//    table: a valx of 0 tripped the `valx == 0` PQ early return and
//    came back BEFORE the cBT2390 branch ran, and a caller arriving at mode
//    -10 with ToneMap false skipped the promotion entirely. Either way the
//    vectors held whatever they held - empty on the first such call - and the
//    nearest-neighbour search read BT2390y[0] out of bounds. It went unnoticed
//    because the dead tmWhite call in the forward branch happened to leave
//    exactly one entry behind on every forward tone-mapped call; deleting that
//    dead code (same commit) exposed the fault, so this test is what keeps it
//    dead. case -10 now calls BuildBT2390Table directly, past both guards.
//    Verified by mutation: deleting that build call aborts this test with
//    "vector subscript out of range" on the first configuration.
//
// 2. Round trip, stated in LUMINANCE: forward(inverse(y)) == y. Signal ->
//    signal is the wrong invariant here, because the tone curve is not
//    injective - the clamp deliberately maps every signal below the mastering
//    black onto the black target, and the peak cap flattens the highlights the
//    same way, so several signals share one luminance and the inverse is
//    legitimately free to return any of them. What must hold is that whichever
//    it returns lands back on the luminance asked for. The LUT stores
//    nits/10000 while mode 5 returns nits/100, hence the /100 bridge below.
//////////////////////////////////////////////////////////////////////////
static void RunT12()
{
    printf("T12 BT.2390 inverse-LUT oracle...\n");

    static const double minMLs[] = { 0.0, 0.005, 0.05 };
    static const double maxMLs[] = { 1000.0, 4000.0 };
    static const double minTLs[] = { 0.0, 0.005, 0.05, 0.1 };
    // 30 against a 1000/4000-nit master is the KS < 0 regime, where the forward
    // curve is deliberately flat across the bottom - the inverse is then free to
    // return any signal in that run, which is exactly why the round trip below is
    // stated in luminance.
    static const double maxTLs[] = { 30.0, 120.0, 1000.0 };

    int configs = 0;

    for (int a = 0; a < _countof(minMLs); a++)
    for (int b = 0; b < _countof(maxMLs); b++)
    for (int c = 0; c < _countof(minTLs); c++)
    for (int d = 0; d < _countof(maxTLs); d++)
    {
        configs++;

        // (1) MATH-008 guard. Deliberately the FIRST getL_EOTF call for this
        // configuration, so the LUT is stale or empty exactly as it would be
        // when something inverts before anything has run the forward curve.
        const double zero = getL_EOTF(0.0, noDataColor, noDataColor, 0.0, 0.0, -5,
                                      94.37844, minMLs[a], maxMLs[b], minTLs[c], maxTLs[d],
                                      true, false, 1.2, 1.0, 0.0, 25.0);
        if (zero != 0.0)
            Fail("T12 MasterMin=%g MasterMax=%g TargetMin=%g TargetMax=%g: inverse of 0 "
                 "returned %.6f, expected 0 (the signal that produces black)",
                 minMLs[a], maxMLs[b], minTLs[c], maxTLs[d], zero);

        // (2) forward -> inverse round trip over near black
        for (int i = 0; i <= 40; i++)
        {
            const double sig = (double)i / 1024.0;
            const double raw = getL_EOTF(sig, noDataColor, noDataColor, 0.0, 0.0, 5,
                                         94.37844, minMLs[a], maxMLs[b], minTLs[c], maxTLs[d],
                                         true, false, 1.2, 1.0, 0.0, 25.0);
            const double y    = raw / 100.0;                  // LUT units, nits/10000
            const double back = getL_EOTF(y, noDataColor, noDataColor, 0.0, 0.0, -5,
                                          94.37844, minMLs[a], maxMLs[b], minTLs[c], maxTLs[d],
                                          true, false, 1.2, 1.0, 0.0, 25.0);
            const double y2   = getL_EOTF(back, noDataColor, noDataColor, 0.0, 0.0, 5,
                                          94.37844, minMLs[a], maxMLs[b], minTLs[c], maxTLs[d],
                                          true, false, 1.2, 1.0, 0.0, 25.0) / 100.0;
            // sig sits on the LUT's own grid, so the search should land on an
            // exact table entry; only floating-point dust is allowed.
            const double tol = 1e-12 + 1e-6 * fabs(y);
            if (fabs(y2 - y) > tol)
            {
                Fail("T12 MasterMin=%g MasterMax=%g TargetMin=%g TargetMax=%g: signal %.6f "
                     "-> %.8f -> inverse %.6f -> %.8f (off by %.3g, tolerance %.3g)",
                     minMLs[a], maxMLs[b], minTLs[c], maxTLs[d], sig, y, back, y2,
                     fabs(y2 - y), tol);
                break;      // one report per configuration
            }
        }
    }
    // (3) The old diffuse-white fast path. Building the table used to short to a
    // SINGLE entry whenever the signal handed to the builder landed within 5e-4
    // of 0.5022283, leaving the nearest-neighbour search one candidate and making
    // it hand back its own input as the answer. The window is a real luminance -
    // the LUT is in nits/10000, so it is ~5022 cd/m2, inside a 10000-nit target -
    // and it was reachable from the near-white autoscale in Measure.cpp, where the
    // inverted value is a free-ranging measured luminance. Walk straight across it.
    {
        const double lo = 0.5022283 - 8e-4, hi = 0.5022283 + 8e-4;
        for (int i = 0; i <= 16; i++)
        {
            const double y = lo + (hi - lo) * i / 16.0;
            const double sig = getL_EOTF(y, noDataColor, noDataColor, 0.0, 0.0, -5,
                                         94.37844, 0.0, 10000.0, 0.0, 10000.0,
                                         true, false, 1.2, 1.0, 0.0, 25.0);
            const double y2 = getL_EOTF(sig, noDataColor, noDataColor, 0.0, 0.0, 5,
                                        94.37844, 0.0, 10000.0, 0.0, 10000.0,
                                        true, false, 1.2, 1.0, 0.0, 25.0) / 100.0;
            // one LUT step is 1/1024 in signal; allow the luminance that spans
            if (fabs(y2 - y) > 0.02 * y)
                Fail("T12 fast-path window: inverse of %.7f returned signal %.6f, "
                     "which forwards to %.7f (off by %.3g) - one-entry table?",
                     y, sig, y2, fabs(y2 - y));
        }
    }

    printf("  %d inverse configurations swept\n", configs);
}

//////////////////////////////////////////////////////////////////////////
// T14 - CsvPercentToCode inverse oracle (pure assertion, no golden file).
// CsvPercentToCode must be the exact round-trip inverse of CsvCodeToPercent
// over every code the decode can distinguish: the whole grid for FULL, the
// legal span (black..white) for LEGAL and the no-header legacy default (whose
// decode clamps codes outside it), and black..maxCode for EXTENDED (whose
// super-white percentages stay linear on the legal slope). 8-bit and 10-bit.
//////////////////////////////////////////////////////////////////////////
static void RunT14()
{
    printf("T14 CsvPercentToCode inverse oracle...\n");
    static const int bitsList[] = { 8, 10 };
    static const int ranges[]   = { CSV_RANGE_FULL, CSV_RANGE_LEGAL, CSV_RANGE_EXTENDED, CSV_RANGE_NONE };
    for (int b = 0; b < 2; ++b)
    {
        const int bits    = bitsList[b];
        const int maxCode = (1 << bits) - 1;
        const int black   = 16  << (bits - 8);
        const int white   = 235 << (bits - 8);
        for (int r = 0; r < 4; ++r)
        {
            const int range = ranges[r];
            int lo = (range == CSV_RANGE_FULL) ? 0 : black;
            int hi = (range == CSV_RANGE_FULL || range == CSV_RANGE_EXTENDED) ? maxCode : white;
            for (int code = lo; code <= hi; ++code)
            {
                int back = CsvPercentToCode(CsvCodeToPercent(code, bits, range), bits, range);
                if (back != code)
                    Fail("T14 bits=%d range=%d code=%d back=%d", bits, range, code, back);
            }
        }
        // clamped ends: out-of-span codes decode to the span edge and must map back onto it
        if (CsvPercentToCode(CsvCodeToPercent(0, bits, CSV_RANGE_LEGAL), bits, CSV_RANGE_LEGAL) != black)
            Fail("T14 bits=%d legal sub-black clamp", bits);
        if (CsvPercentToCode(CsvCodeToPercent(maxCode, bits, CSV_RANGE_LEGAL), bits, CSV_RANGE_LEGAL) != white)
            Fail("T14 bits=%d legal super-white clamp", bits);
    }
}

//////////////////////////////////////////////////////////////////////////
// T18 - WTW (whiter-than-white) reference EOTF extension oracle (pure
// assertion, no golden file).
//
// EXTENDED-range patch sets drive stimulus up to ~109.5% (10-bit code 1023).
// getL_EOTF gained a defaulted bExtendSDR flag: when TRUE and the mode is a
// relative SDR curve (BT.1886=4, L*=6, sRGB=99), a stimulus above 1.0 is
// capped at 1.1 and fed through the normal formula instead of returning flat
// white, so a WTW reference follows the extrapolated curve. Everything else -
// every existing call site (flag defaults FALSE), PQ, HLG, inverse modes -
// must be bit-identical to the old clip behavior. This oracle pins:
//   (a) the default-arg contract: no flag => exactly the old clip values;
//       HLG stays clipped even WITH the flag (scope guard);
//   (b) seam continuity at 1.0 (the formulas equal 1.0 there, so the strict
//       valx>1 gate cannot introduce a step), and for relative BT.1886
//       the step stays within the exponent refinement's last correction;
//   (c) monotone growth over (1, 1.1] and a hard cap binding above 1.1;
//   (d) known closed-form values for each extended curve;
//   (e) the importer chain: real EXTENDED max codes decode below the 1.1
//       cap, so the cap never distorts a real patch list.
//////////////////////////////////////////////////////////////////////////
static double EotfPlain(double v, int mode, double split = 0.0)
{
    return getL_EOTF(v, noDataColor, noDataColor, 0.0, split, mode);
}
static double EotfExt(double v, int mode, double split = 0.0)
{
    return getL_EOTF(v, noDataColor, noDataColor, 0.0, split, mode,
                     94.37844, 0.0, 4000.0, 0.00, 700.0, false, false,
                     1.2, 1.0, 0.0, 1.1, true);
}
// The relative-BT.1886 exponent refinement of getL_EOTF, reproduced only to
// read out its last correction: e8 is the exponent the final a,b were built
// from, e9 the one Lbt uses. maxL/minL are noDataColor's 100 / 0.012.
static void RelBt1886Refine(double g_rel, double split, double& b, double& e8, double& e9)
{
    const double maxL = 100.0, minL = 0.012;
    double yh = maxL * pow(0.5, g_rel), off = split / 100.0 * minL, e = g_rel, a;
    a = pow(pow(maxL, 1.0 / e) - pow(off, 1.0 / e), e);
    b = pow(off, 1.0 / e) / (pow(maxL, 1.0 / e) - pow(off, 1.0 / e));
    e = (log(yh) - log(a)) / log(0.5 + b);
    e8 = e;
    for (int i = 0; i < 9; i++)
    {
        e8 = e;
        a = pow(pow(maxL, 1.0 / e) - pow(off, 1.0 / e), e);
        b = pow(off, 1.0 / e) / (pow(maxL, 1.0 / e) - pow(off, 1.0 / e));
        e = (log(yh) - log(a)) / log(0.5 + b);
    }
    e9 = e;
}

static void RunT18()
{
    printf("T18 WTW reference EOTF extension oracle...\n");

    static const int sdrModes[] = { 4, 6, 99 };   // BT.1886, L*, sRGB

    // (a) default-arg regression: without the flag, >1 still clips exactly
    static const double overs[] = { 1.0 + 1e-9, 1.05, 1.09, 5.0 };
    for (int m = 0; m < _countof(sdrModes); m++)
        for (int v = 0; v < _countof(overs); v++)
            if (EotfPlain(overs[v], sdrModes[m]) != 1.0)
                Fail("T18a mode=%d valx=%g: unflagged over-range no longer clips to 1.0",
                     sdrModes[m], overs[v]);
    for (int v = 0; v < _countof(overs); v++)
    {
        if (EotfPlain(overs[v], 5) != 100.0)
            Fail("T18a PQ valx=%g: over-range no longer returns 100", overs[v]);
        if (EotfExt(overs[v], 7) != 1.0)
            Fail("T18a HLG valx=%g: over-range extended flag must stay clipped", overs[v]);
    }

    // (b) seam continuity at 1.0: extended value just above the seam matches
    // the unflagged value at exactly 1.0 (formula equals 1.0 there)
    for (int m = 0; m < _countof(sdrModes); m++)
    {
        double at1  = EotfPlain(1.0, sdrModes[m]);
        double just = EotfExt(1.0 + 1e-9, sdrModes[m]);
        if (fabs(just - at1) > 1e-6)
            Fail("T18b mode=%d: seam step %.9f -> %.9f", sdrModes[m], at1, just);
    }
    // BT.1886 with a black-offset split engaged: seam still continuous
    {
        double at1  = EotfPlain(1.0, 4, 75.0);
        double just = EotfExt(1.0 + 1e-9, 4, 75.0);
        if (fabs(just - at1) > 1e-6)
            Fail("T18b BT.1886 split=75: seam step %.9f -> %.9f", at1, just);
    }
    // Relative BT.1886 (g_rel != 0; the app default is 0, absolute). getL_EOTF
    // refines the exponent in a fixed 9-pass loop with no convergence test, so
    // the curve meets white only to that loop's last correction. For the a,b
    // built from e8, a*(1+b)^e8 == maxL exactly (algebra), and Lbt(1) uses e9,
    // so f(1) - 1 = maxL*((1+b)^(e9-e8) - 1) / (maxL + minL*(1 - split/100)).
    // The unflagged path clips to exactly 1.0 at the seam, so f(1) - 1 is the
    // step the extended branch adds there. Bound: first order in (e9-e8), with
    // a 1e-6 relative margin for the dropped higher-order terms plus 16 ulp
    // of rounding in the a/b/pow chain:
    //   |step| <= |e9-e8| * ln(1+b) * maxL/(maxL+c) * (1 + 1e-6) + 16*eps.
    {
        static const double grels[]  = { 2.4, 2.2 };
        static const double splits[] = { 0.0, 75.0, 100.0 };
        const double eps = std::numeric_limits<double>::epsilon();
        for (int g = 0; g < _countof(grels); g++)
            for (int s = 0; s < _countof(splits); s++)
            {
                double step = getL_EOTF(1.0, noDataColor, noDataColor, grels[g], splits[s], 4) - 1.0;
                double b, e8, e9;
                RelBt1886Refine(grels[g], splits[s], b, e8, e9);
                double c = 0.012 * (1.0 - splits[s] / 100.0);
                double bound = fabs(e9 - e8) * log(1.0 + b) * 100.0 / (100.0 + c) * (1.0 + 1e-6) + 16.0 * eps;
                printf("  T18b rel BT.1886 g_rel=%.1f split=%3.0f: seam step %.3e (bound %.3e)\n",
                       grels[g], splits[s], step, bound);
                if (!(fabs(step) <= bound))
                    Fail("T18b rel BT.1886 g_rel=%g split=%g: seam step %.3e exceeds %.3e",
                         grels[g], splits[s], step, bound);
                // and the extended branch just above the seam continues from it
                double just = getL_EOTF(1.0 + 1e-9, noDataColor, noDataColor, grels[g], splits[s], 4,
                                        94.37844, 0.0, 4000.0, 0.00, 700.0, false, false,
                                        1.2, 1.0, 0.0, 1.1, true);
                if (!(just > 1.0 + step) || just - (1.0 + step) > 1e-8)
                    Fail("T18b rel BT.1886 g_rel=%g split=%g: extended f(1+1e-9)=%.15f not continuous with f(1)=%.15f",
                         grels[g], splits[s], just, 1.0 + step);
            }
    }

    // (c) monotone over (1, 1.1], capped and bounded above 1.1
    for (int m = 0; m < _countof(sdrModes); m++)
    {
        double prev = EotfExt(1.0 + 1e-9, sdrModes[m]);
        for (double v = 1.005; v <= 1.1 + 1e-12; v += 0.005)
        {
            double y = EotfExt(v, sdrModes[m]);
            if (y < prev - 1e-12)
            {
                Fail("T18c mode=%d: extended curve falls %.9f -> %.9f at %.3f",
                     sdrModes[m], prev, y, v);
                break;
            }
            if (y <= 1.0 - 1e-9 || y >= 2.0)
            {
                Fail("T18c mode=%d: extended value %.9f out of (1,2) at %.3f",
                     sdrModes[m], y, v);
                break;
            }
            prev = y;
        }
        if (EotfExt(1.12, sdrModes[m]) != EotfExt(1.1, sdrModes[m]))
            Fail("T18c mode=%d: 1.1 cap not binding above 1.1", sdrModes[m]);
    }

    // (d) known closed-form values (formulas from getL_EOTF with noDataColor:
    // maxL=100, minL=0.012, split=0, exp0=2.4)
    {
        double v = 1.087;
        double want = pow((v + 0.055) / 1.055, 2.4);
        if (fabs(EotfExt(v, 99) - want) > 1e-12)
            Fail("T18d sRGB(%g): %.15f != %.15f", v, EotfExt(v, 99), want);
        v = 1.05;
        want = pow((v * 100.0 + 16.0) / 116.0, 3.0);
        if (fabs(EotfExt(v, 6) - want) > 1e-12)
            Fail("T18d L*(%g): %.15f != %.15f", v, EotfExt(v, 6), want);
        want = (100.0 * pow(v, 2.4) + 0.012) / 100.012;
        if (fabs(EotfExt(v, 4) - want) > 1e-12)
            Fail("T18d BT.1886(%g): %.15f != %.15f", v, EotfExt(v, 4), want);
    }

    // (e) importer chain: real EXTENDED max codes stay under the 1.1 cap and
    // extend through the curve
    {
        double v8  = CsvCodeToPercent(255, 8, CSV_RANGE_EXTENDED) / 100.0;   // (255-16)/219
        double v10 = CsvCodeToPercent(1023, 10, CSV_RANGE_EXTENDED) / 100.0; // (1023-64)/876
        if (fabs(v8 - (255.0 - 16.0) / 219.0) > 1e-12 || v8 >= 1.1)
            Fail("T18e 8-bit extended max decodes to %.9f (cap would bind)", v8);
        if (fabs(v10 - (1023.0 - 64.0) / 876.0) > 1e-12 || v10 >= 1.1)
            Fail("T18e 10-bit extended max decodes to %.9f (cap would bind)", v10);
        double want = pow((v8 + 0.055) / 1.055, 2.4);
        if (fabs(EotfExt(v8, 99) - want) > 1e-12)
            Fail("T18e sRGB chain: %.15f != %.15f", EotfExt(v8, 99), want);
        if (pow(min(v8, 1.1), 2.4) <= 1.0)   // the mode<4 call-site shape
            Fail("T18e power-gamma chain not above white");
    }
}

//////////////////////////////////////////////////////////////////////////
// T19 - archive extension trailer oracle (issue #193).
//
// Every versioned block in a .chc / .thc stream now ends with a length-
// prefixed, tagged extension region (libHCFR/ArchiveExtension.h). CColor is
// the one block that lives in libHCFR, so it is the block this console
// harness can pin end to end:
//   (a) a color carrying every optional field (provenance with a role
//       included) round-trips exactly, and the stream's version is base + 100;
//   (b) a trailer with an unknown tag is skipped by byte count and the NEXT
//       color in the stream still decodes - the whole point of the design;
//   (c) legacy streams captured from the pre-trailer writer (bases 1/3/5/6,
//       with the two 92-byte dead "ignore" matrices) still load, and so do
//       hand-built base-2/4 streams (int bandwidth) which the writer never
//       emitted but real old documents contain;
//   (d) Bodner-era tens-digit versions (10..99) and versions from a newer
//       build (>= 200) are rejected as CNewerSchemaException, bases outside
//       1..6 as badSchema, and a truncated or malformed trailer throws
//       without changing the target color at all (it is loaded into a
//       temporary and assigned only on success);
//   (e) the writer and reader primitives themselves: ordering, the empty
//       trailer, exact value extents, and discard-on-Close;
//   (f) append-only within a tag: a known value longer than this build
//       reads is consumed whole and the next tag still decodes; a color
//       without a TIMESTAMP or PROVENANCE tag has none; a PROVENANCE value
//       that ends after its five original fields reads with role UNKNOWN,
//       one with the role reads it, and one with a further int reads the
//       role and drops the rest - also when the fields fill the archive
//       buffer exactly - and one with 3 stray bytes after the name reads
//       with role UNKNOWN;
//   (g) the legacy store (CColorLegacyStoreScope, used by the
//       SaveOldCalibrationFile writer) emits exactly the (c) goldens, so a
//       file written for 4.1 is readable there without a 4.1 build.
// Pure assertion; no golden file. All expected bytes are pinned inline.
//////////////////////////////////////////////////////////////////////////
namespace T19Ext
{
    typedef std::vector<unsigned char> Bytes;

    // --- little-endian builders, matching what CArchive writes ---
    static void PutRaw(Bytes& b, const void* p, size_t n)
    {
        const unsigned char* q = (const unsigned char*)p;
        b.insert(b.end(), q, q + n);
    }
    static void PutInt(Bytes& b, int v)      { PutRaw(b, &v, 4); }
    static void PutDword(Bytes& b, DWORD v)  { PutRaw(b, &v, 4); }
    static void PutByte(Bytes& b, BYTE v)    { b.push_back(v); }
    static void PutDouble(Bytes& b, double v){ PutRaw(b, &v, 8); }

    // Matrix::Serialize layout for a 3x1: two headers, version 1, columns, rows,
    // then the elements by column (44 bytes).
    static void PutMatrix3x1(Bytes& b, double x, double y, double z)
    {
        PutInt(b, 0x434d6174);
        PutInt(b, 0x72697843);
        PutInt(b, 1);
        PutInt(b, 1);
        PutInt(b, 3);
        PutDouble(b, x);
        PutDouble(b, y);
        PutDouble(b, z);
    }

    struct Entry
    {
        BYTE  tag;
        Bytes value;
    };

    // One CColor at version 101 (base 1 + trailer): version, XYZ, then the
    // trailer holding `entries` in the order given.
    static void PutColor101(Bytes& b, double x, double y, double z, const std::vector<Entry>& entries)
    {
        PutInt(b, 101);
        PutMatrix3x1(b, x, y, z);
        DWORD cb = 0;
        for (size_t i = 0; i < entries.size(); ++i)
            cb += 5 + (DWORD)entries[i].value.size();
        PutDword(b, cb);
        for (size_t i = 0; i < entries.size(); ++i)
        {
            PutByte(b, entries[i].tag);
            PutDword(b, (DWORD)entries[i].value.size());
            PutRaw(b, entries[i].value.empty() ? NULL : &entries[i].value[0], entries[i].value.size());
        }
    }

    static Bytes Store(CColor& c)
    {
        CMemFile mem;
        {
            CArchive ar(&mem, CArchive::store);
            c.Serialize(ar);
            ar.Flush();
            ar.Close();
        }
        size_t n = (size_t)mem.GetLength();
        BYTE* p = mem.Detach();
        Bytes out(p, p + n);
        free(p);
        return out;
    }

    // Loads `count` colors back to back from one stream. Returns the exception
    // that stopped the load (caller must Delete it), or NULL when all loaded.
    static CException* Load(const Bytes& b, CColor* colors, int count)
    {
        size_t n = b.size();
        BYTE* buf = (BYTE*)malloc(n ? n : 1);
        if (n)
            memcpy(buf, &b[0], n);
        CMemFile mem;
        mem.Attach(buf, (UINT)n);
        CException* caught = NULL;
        {
            CArchive ar(&mem, CArchive::load);
            try
            {
                for (int i = 0; i < count; ++i)
                    colors[i].Serialize(ar);
            }
            catch (CException* e)
            {
                caught = e;
                ar.Abort();
            }
        }
        mem.Detach();
        free(buf);
        return caught;
    }

    static void ExpectXYZ(const char* what, const CColor& c, double x, double y, double z)
    {
        if (c.GetX() != x || c.GetY() != y || c.GetZ() != z)
            Fail("T19 %s: XYZ = (%.17g, %.17g, %.17g), expected (%.17g, %.17g, %.17g)",
                 what, c.GetX(), c.GetY(), c.GetZ(), x, y, z);
    }

    static void ExpectNoOptional(const char* what, const CColor& c)
    {
        if (c.HasSpectrum())      Fail("T19 %s: unexpected spectrum", what);
        if (c.HasLuxValue())      Fail("T19 %s: unexpected lux value", what);
        if (c.HasRawXYZValue())   Fail("T19 %s: unexpected raw XYZ", what);
        if (c.HasStimulusValue()) Fail("T19 %s: unexpected stimulus", what);
        if (c.HasTimestamp())     Fail("T19 %s: unexpected timestamp", what);
        if (c.HasProvenance())    Fail("T19 %s: unexpected provenance", what);
    }

    static void ExpectSpectrum(const char* what, const CColor& c, int rows, int wlMin, int wlMax, double bw, const double* samples)
    {
        if (!c.HasSpectrum())
        {
            Fail("T19 %s: spectrum missing", what);
            return;
        }
        CSpectrum s = c.GetSpectrum();
        if (s.GetRows() != rows || s.m_WaveLengthMin != wlMin || s.m_WaveLengthMax != wlMax || s.m_BandWidth != bw)
            Fail("T19 %s: spectrum header %d/%d/%d/%.17g, expected %d/%d/%d/%.17g",
                 what, s.GetRows(), s.m_WaveLengthMin, s.m_WaveLengthMax, s.m_BandWidth, rows, wlMin, wlMax, bw);
        else
            for (int i = 0; i < rows; ++i)
                if (s[i] != samples[i])
                    Fail("T19 %s: spectrum[%d] = %.17g, expected %.17g", what, i, s[i], samples[i]);
    }

    static void ExpectLux(const char* what, const CColor& c, double lux)
    {
        if (!c.HasLuxValue())
            Fail("T19 %s: lux missing", what);
        else if (c.GetLuxValue() != lux)
            Fail("T19 %s: lux = %.17g, expected %.17g", what, c.GetLuxValue(), lux);
    }

    static void ExpectRaw(const char* what, const CColor& c, double x, double y, double z)
    {
        if (!c.HasRawXYZValue())
        {
            Fail("T19 %s: raw XYZ missing", what);
            return;
        }
        ColorXYZ r = c.GetRawXYZValue();
        if (r[0] != x || r[1] != y || r[2] != z)
            Fail("T19 %s: raw XYZ = (%.17g, %.17g, %.17g), expected (%.17g, %.17g, %.17g)",
                 what, r[0], r[1], r[2], x, y, z);
    }

    static void ExpectStimulus(const char* what, const CColor& c, double r, double g, double b)
    {
        if (!c.HasStimulusValue())
        {
            Fail("T19 %s: stimulus missing", what);
            return;
        }
        ColorRGBDisplay s = c.GetStimulusValue();
        if (s[0] != r || s[1] != g || s[2] != b)
            Fail("T19 %s: stimulus = (%.17g, %.17g, %.17g), expected (%.17g, %.17g, %.17g)",
                 what, s[0], s[1], s[2], r, g, b);
    }

    // Bit-exact: the timestamp is a double on the wire, so any rounding (a
    // float, whole seconds) is a defect, not noise.
    static void ExpectTimestamp(const char* what, const CColor& c, double t)
    {
        if (!c.HasTimestamp())
        {
            Fail("T19 %s: timestamp missing", what);
            return;
        }
        double got = c.GetTimestamp();
        if (memcmp(&got, &t, sizeof t) != 0)
            Fail("T19 %s: timestamp = %.17g, expected %.17g bit-exact", what, got, t);
    }

    static void ExpectProvenance(const char* what, const CColor& c, int patch, int seq, int bits,
                                 int range, const std::string& name, int role)
    {
        if (!c.HasProvenance())
        {
            Fail("T19 %s: provenance missing", what);
            return;
        }
        CColorProvenance p = c.GetProvenance();
        if (p.patchNumber != patch || p.sequenceIndex != seq || p.srcBits != bits || p.srcRange != range)
            Fail("T19 %s: provenance %d/%d/%d/%d, expected %d/%d/%d/%d", what,
                 p.patchNumber, p.sequenceIndex, p.srcBits, p.srcRange, patch, seq, bits, range);
        if (p.name != name)
            Fail("T19 %s: provenance name of %u chars, expected %u chars", what,
                 (unsigned)p.name.size(), (unsigned)name.size());
        if (p.role != role)
            Fail("T19 %s: provenance role %d, expected %d", what, p.role, role);
    }

    // CArchive's ANSI CString layout: a BYTE length below 255, else 0xFF and
    // a WORD length (below 0xFFFE), then the characters.
    static void PutCString(Bytes& b, const std::string& s)
    {
        if (s.size() < 255)
            PutByte(b, (BYTE)s.size());
        else
        {
            PutByte(b, 0xFF);
            WORD n = (WORD)s.size();
            PutRaw(b, &n, 2);
        }
        PutRaw(b, s.data(), s.size());
    }

    // A PROVENANCE value: the five fields csv-provenance first wrote, then
    // `extra` trailing ints (the role first).
    static Entry ProvenanceEntry(const std::string& name, const std::vector<int>& extra)
    {
        Entry e;
        e.tag = (BYTE)ArchiveTag::COLOR_PROVENANCE;
        PutInt(e.value, 42);
        PutInt(e.value, 7);
        PutInt(e.value, 10);
        PutInt(e.value, 1);
        PutCString(e.value, name);
        for (size_t i = 0; i < extra.size(); ++i)
            PutInt(e.value, extra[i]);
        return e;
    }

    static void ExpectBytes(const char* what, const Bytes& got, const unsigned char* want, size_t n)
    {
        if (got.size() != n)
        {
            Fail("T19 %s: %u bytes, expected %u", what, (unsigned)got.size(), (unsigned)n);
            return;
        }
        for (size_t i = 0; i < n; ++i)
            if (got[i] != want[i])
            {
                Fail("T19 %s: byte %u = 0x%02X, expected 0x%02X", what, (unsigned)i, got[i], want[i]);
                return;
            }
    }

    // Reports and frees an exception the caller did not expect. Named by
    // runtime class and archive cause, not GetErrorMessage: that loads an
    // MFC string resource this console harness does not carry, and the
    // missing string is an ASSERT (abort) in a Debug build.
    static void FailUnexpected(const char* what, CException* e)
    {
        int cause = -1;
        if (e->IsKindOf(RUNTIME_CLASS(CArchiveException)))
            cause = ((CArchiveException*)e)->m_cause;
        Fail("T19 %s: unexpected exception %s (archive cause %d)", what,
             e->GetRuntimeClass()->m_lpszClassName, cause);
        e->Delete();
    }

    static const double kSamples[3] = { 0.1, 0.2, 0.3 };
    static const double kTimestamp = 1789000000.123456;

    //////////////////////////////////////////////////////////////////////
    // (c) Legacy streams, captured 2026-09-05 from the pre-trailer
    // CColor::Serialize on the stand-in base (Bodner 6326187c + #191),
    // inputs XYZ = (0.25, 0.5, 0.75), lux = 123.456, spectrum
    // CSpectrum(3, 380, 780, 200.0) with samples (0.1, 0.2, 0.3).
    // Layout: int base; XYZ (44); two 3x3 "ignore" matrices (92 each);
    // [spectrum: rows, min, max, double bandwidth, Matrix (44)]; [double lux].
    //////////////////////////////////////////////////////////////////////
    static const unsigned char kGoldenBase1[232] = {
        0x01,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,
        0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xD0,0x3F,
        0x00,0x00,0x00,0x00,0x00,0x00,0xE0,0x3F,0x00,0x00,0x00,0x00,0x00,0x00,0xE8,0x3F,
        0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,
        0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    };
    static const unsigned char kGoldenBase3[240] = {
        0x03,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,
        0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xD0,0x3F,
        0x00,0x00,0x00,0x00,0x00,0x00,0xE0,0x3F,0x00,0x00,0x00,0x00,0x00,0x00,0xE8,0x3F,
        0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,
        0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x77,0xBE,0x9F,0x1A,0x2F,0xDD,0x5E,0x40,
    };
    static const unsigned char kGoldenBase5[300] = {
        0x05,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,
        0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xD0,0x3F,
        0x00,0x00,0x00,0x00,0x00,0x00,0xE0,0x3F,0x00,0x00,0x00,0x00,0x00,0x00,0xE8,0x3F,
        0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,
        0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x7C,0x01,0x00,0x00,
        0x0C,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x69,0x40,0x01,0x00,0x00,0x00,
        0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x01,0x00,0x00,0x00,
        0x03,0x00,0x00,0x00,0x9A,0x99,0x99,0x99,0x99,0x99,0xB9,0x3F,0x9A,0x99,0x99,0x99,
        0x99,0x99,0xC9,0x3F,0x33,0x33,0x33,0x33,0x33,0x33,0xD3,0x3F,
    };
    static const unsigned char kGoldenBase6[308] = {
        0x06,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,
        0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xD0,0x3F,
        0x00,0x00,0x00,0x00,0x00,0x00,0xE0,0x3F,0x00,0x00,0x00,0x00,0x00,0x00,0xE8,0x3F,
        0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x74,0x61,0x4D,0x43,
        0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x03,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
        0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x7C,0x01,0x00,0x00,
        0x0C,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x69,0x40,0x01,0x00,0x00,0x00,
        0x74,0x61,0x4D,0x43,0x43,0x78,0x69,0x72,0x01,0x00,0x00,0x00,0x01,0x00,0x00,0x00,
        0x03,0x00,0x00,0x00,0x9A,0x99,0x99,0x99,0x99,0x99,0xB9,0x3F,0x9A,0x99,0x99,0x99,
        0x99,0x99,0xC9,0x3F,0x33,0x33,0x33,0x33,0x33,0x33,0xD3,0x3F,0x77,0xBE,0x9F,0x1A,
        0x2F,0xDD,0x5E,0x40,
    };

    // Offsets inside the base-5/6 goldens: the spectrum header starts right
    // after the 232-byte legacy prefix, and its double bandwidth sits after
    // rows/min/max.
    static const size_t kLegacyPrefix = 4 + 44 + 92 + 92;
    static const size_t kBandwidthOff = kLegacyPrefix + 12;

    // A base-2 (from base 5) or base-4 (from base 6) stream: the same layout
    // with the bandwidth stored as an int, which is what old documents hold.
    static Bytes MakeIntBandwidth(const unsigned char* golden, size_t n, int newBase)
    {
        Bytes b(golden, golden + kBandwidthOff);
        b[0] = (unsigned char)newBase;
        PutInt(b, 200);
        b.insert(b.end(), golden + kBandwidthOff + 8, golden + n);
        return b;
    }

    static void CheckRoundTrip()
    {
        CColor src(0.25, 0.5, 0.75);
        double samples[3] = { 0.1, 0.2, 0.3 };
        CSpectrum spec(3, 380, 780, 200.0, samples);
        src.SetSpectrum(spec);
        src.SetLuxValue(123.456);
        src.SetRawXYZValue(ColorXYZ(0.2, 0.4, 0.6));
        src.SetStimulusValue(ColorRGBDisplay(10.0, 20.0, 30.0));
        src.SetTimestamp(kTimestamp);
        CColorProvenance prov;
        prov.patchNumber = 42;
        prov.sequenceIndex = 7;
        prov.srcBits = 10;
        prov.srcRange = 1;
        prov.name = "Skin tone (light)";
        prov.role = PROVENANCE_ROLE_ANCHOR;
        src.SetProvenance(prov);

        Bytes b = Store(src);
        if (b.size() < 4)
        {
            Fail("T19 (a): stored %u bytes", (unsigned)b.size());
            return;
        }
        int version;
        memcpy(&version, &b[0], 4);
        if (version != 106)
            Fail("T19 (a): stream version %d, expected 106 (base 6 + 100)", version);

        CColor dst;
        CException* e = Load(b, &dst, 1);
        if (e)
        {
            FailUnexpected("(a) round trip", e);
            return;
        }
        ExpectXYZ("(a)", dst, 0.25, 0.5, 0.75);
        ExpectSpectrum("(a)", dst, 3, 380, 780, 200.0, kSamples);
        ExpectLux("(a)", dst, 123.456);
        ExpectRaw("(a)", dst, 0.2, 0.4, 0.6);
        ExpectStimulus("(a)", dst, 10.0, 20.0, 30.0);
        ExpectTimestamp("(a)", dst, kTimestamp);
        ExpectProvenance("(a)", dst, 42, 7, 10, 1, "Skin tone (light)", PROVENANCE_ROLE_ANCHOR);

        // The base-only color (no optional field) must carry an empty trailer,
        // never no trailer: pin its exact bytes so a "write it only when
        // non-empty" regression shows here, not only in (b).
        CColor plain(0.25, 0.5, 0.75);
        Bytes p = Store(plain);
        Bytes want;
        PutColor101(want, 0.25, 0.5, 0.75, std::vector<Entry>());
        ExpectBytes("(a) base-only stream", p, want.empty() ? NULL : &want[0], want.size());
    }

    static void CheckForwardCompat()
    {
        Entry unknown;
        unknown.tag = 200;
        unknown.value.assign(37, 0xA5);
        Entry raw;
        raw.tag = 1;
        PutMatrix3x1(raw.value, 0.2, 0.4, 0.6);

        std::vector<Entry> second;
        second.push_back(raw);

        // Three shapes for the first color's trailer: unknown only, known then
        // unknown, unknown then known. The second color is always the same.
        for (int shape = 0; shape < 3; ++shape)
        {
            std::vector<Entry> first;
            if (shape == 0)      { first.push_back(unknown); }
            else if (shape == 1) { first.push_back(raw); first.push_back(unknown); }
            else                 { first.push_back(unknown); first.push_back(raw); }

            Bytes b;
            PutColor101(b, 0.25, 0.5, 0.75, first);
            PutColor101(b, 0.11, 0.22, 0.33, second);

            char what[64];
            sprintf(what, "(b) shape %d", shape);

            CColor c[2];
            CException* e = Load(b, c, 2);
            if (e)
            {
                FailUnexpected(what, e);
                continue;
            }
            ExpectXYZ(what, c[0], 0.25, 0.5, 0.75);
            if (shape == 0)
                ExpectNoOptional(what, c[0]);
            else
                ExpectRaw(what, c[0], 0.2, 0.4, 0.6);
            if (c[0].HasStimulusValue() || c[0].HasSpectrum() || c[0].HasLuxValue())
                Fail("T19 %s: first color grew a field it was never given", what);

            ExpectXYZ(what, c[1], 0.11, 0.22, 0.33);
            ExpectRaw(what, c[1], 0.2, 0.4, 0.6);
            if (c[1].HasStimulusValue() || c[1].HasSpectrum() || c[1].HasLuxValue())
                Fail("T19 %s: second color grew a field it was never given", what);
        }
    }

    static void CheckLegacy()
    {
        struct Case
        {
            const char*          name;
            const unsigned char* bytes;
            size_t               size;
            bool                 spectrum;
            bool                 lux;
        };
        static const Case cases[] = {
            { "(c) base 1", kGoldenBase1, sizeof kGoldenBase1, false, false },
            { "(c) base 3", kGoldenBase3, sizeof kGoldenBase3, false, true  },
            { "(c) base 5", kGoldenBase5, sizeof kGoldenBase5, true,  false },
            { "(c) base 6", kGoldenBase6, sizeof kGoldenBase6, true,  true  },
        };
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
        {
            Bytes b(cases[i].bytes, cases[i].bytes + cases[i].size);
            CColor c;
            CException* e = Load(b, &c, 1);
            if (e)
            {
                FailUnexpected(cases[i].name, e);
                continue;
            }
            ExpectXYZ(cases[i].name, c, 0.25, 0.5, 0.75);
            if (cases[i].spectrum)
                ExpectSpectrum(cases[i].name, c, 3, 380, 780, 200.0, kSamples);
            else if (c.HasSpectrum())
                Fail("T19 %s: unexpected spectrum", cases[i].name);
            if (cases[i].lux)
                ExpectLux(cases[i].name, c, 123.456);
            else if (c.HasLuxValue())
                Fail("T19 %s: unexpected lux", cases[i].name);
            if (c.HasRawXYZValue() || c.HasStimulusValue())
                Fail("T19 %s: legacy stream produced a trailer field", cases[i].name);
        }

        // Bases 2 and 4: int bandwidth. The writer never emitted these, real
        // old documents contain them, and the version gate must be 1..6, not
        // the writer's {1,3,5,6}.
        {
            Bytes b2 = MakeIntBandwidth(kGoldenBase5, sizeof kGoldenBase5, 2);
            CColor c;
            CException* e = Load(b2, &c, 1);
            if (e)
                FailUnexpected("(c) base 2", e);
            else
            {
                ExpectXYZ("(c) base 2", c, 0.25, 0.5, 0.75);
                ExpectSpectrum("(c) base 2", c, 3, 380, 780, 200.0, kSamples);
                if (c.HasLuxValue())
                    Fail("T19 (c) base 2: unexpected lux");
            }
        }
        {
            Bytes b4 = MakeIntBandwidth(kGoldenBase6, sizeof kGoldenBase6, 4);
            CColor c;
            CException* e = Load(b4, &c, 1);
            if (e)
                FailUnexpected("(c) base 4", e);
            else
            {
                ExpectXYZ("(c) base 4", c, 0.25, 0.5, 0.75);
                ExpectSpectrum("(c) base 4", c, 3, 380, 780, 200.0, kSamples);
                ExpectLux("(c) base 4", c, 123.456);
            }
        }
    }

    static void ExpectNewerSchema(const char* what, CException* e, int version, bool unreleased)
    {
        if (!e)
        {
            Fail("T19 %s: loaded without an exception", what);
            return;
        }
        if (!e->IsKindOf(RUNTIME_CLASS(CNewerSchemaException)))
        {
            FailUnexpected(what, e);
            return;
        }
        CNewerSchemaException* n = (CNewerSchemaException*)e;
        if (n->m_block != "CColor")
            Fail("T19 %s: block '%s', expected 'CColor'", what, (LPCSTR)n->m_block);
        if (n->m_version != version)
            Fail("T19 %s: version %d, expected %d", what, n->m_version, version);
        if (n->m_unreleased != unreleased)
            Fail("T19 %s: unreleased = %d, expected %d", what, (int)n->m_unreleased, (int)unreleased);
        if (n->m_cause != CArchiveException::badSchema)
            Fail("T19 %s: m_cause %d, expected badSchema so unaware handlers still see a schema error", what, n->m_cause);
        e->Delete();
    }

    static void ExpectArchiveCause(const char* what, CException* e, int cause)
    {
        if (!e)
        {
            Fail("T19 %s: loaded without an exception", what);
            return;
        }
        if (e->IsKindOf(RUNTIME_CLASS(CNewerSchemaException)))
        {
            Fail("T19 %s: got CNewerSchemaException, expected a plain archive error", what);
            e->Delete();
            return;
        }
        if (!e->IsKindOf(RUNTIME_CLASS(CArchiveException)))
        {
            FailUnexpected(what, e);
            return;
        }
        int got = ((CArchiveException*)e)->m_cause;
        if (got != cause)
            Fail("T19 %s: archive cause %d, expected %d", what, got, cause);
        e->Delete();
    }

    // The target of a refused load: every field differs from what the
    // rejected streams carry (XYZ (0.25, 0.5, 0.75), and a raw XYZ when they
    // get that far), and it holds the optional fields a careless load would
    // reset before reading the trailer.
    static void MakeTarget(CColor& c)
    {
        c = CColor(0.9, 0.8, 0.7);
        c.SetRawXYZValue(ColorXYZ(0.3, 0.2, 0.1));
        c.SetStimulusValue(ColorRGBDisplay(40.0, 50.0, 60.0));
        c.SetLuxValue(77.5);
    }

    static void ExpectTargetIntact(const char* what, const CColor& c)
    {
        ExpectXYZ(what, c, 0.9, 0.8, 0.7);
        ExpectRaw(what, c, 0.3, 0.2, 0.1);
        ExpectStimulus(what, c, 40.0, 50.0, 60.0);
        ExpectLux(what, c, 77.5);
        if (c.HasSpectrum())
            Fail("T19 %s: target grew a spectrum", what);
        if (c.HasTimestamp())
            Fail("T19 %s: target grew a timestamp", what);
    }

    static void CheckRejections()
    {
        // 10 and 99 are the edges of the unreleased tens-digit range.
        static const int unreleased[] = { 10, 13, 46, 99 };
        for (int i = 0; i < 4; ++i)
        {
            Bytes b;
            PutInt(b, unreleased[i]);
            CColor c;
            char what[64];
            sprintf(what, "(d) version %d", unreleased[i]);
            ExpectNewerSchema(what, Load(b, &c, 1), unreleased[i], true);
        }
        // 200 is the first version from a newer build; it must not fall
        // through to the base check and become a plain badSchema.
        static const int newer[] = { 200, 250 };
        for (int i = 0; i < 2; ++i)
        {
            Bytes b;
            PutInt(b, newer[i]);
            CColor c;
            char what[64];
            sprintf(what, "(d) version %d", newer[i]);
            ExpectNewerSchema(what, Load(b, &c, 1), newer[i], false);
        }
        // Bases 0 and 7 at the trailer version: not a known layout, and not
        // a newer one either.
        static const int badBase[] = { 100, 107 };
        for (int i = 0; i < 2; ++i)
        {
            Bytes b;
            PutInt(b, badBase[i]);
            CColor c;
            char what[64];
            sprintf(what, "(d) version %d", badBase[i]);
            ExpectArchiveCause(what, Load(b, &c, 1), CArchiveException::badSchema);
        }

        // Truncated trailer: cbExtension claims 1000 bytes, 10 are present
        // (tag 1, cbValue 44, then 5 bytes of the 44). The stream's XYZ differs
        // from the target's and the target carries raw, stimulus and lux, so
        // "nothing changed" is a real assertion: XYZ is read before the
        // trailer, and a load that reset the optional fields up front would
        // lose them.
        {
            Bytes b;
            PutInt(b, 101);
            PutMatrix3x1(b, 0.25, 0.5, 0.75);
            PutDword(b, 1000);
            PutByte(b, 1);
            PutDword(b, 44);
            for (int i = 0; i < 5; ++i)
                PutByte(b, 0x00);
            CColor c;
            MakeTarget(c);
            ExpectArchiveCause("(d) truncated trailer", Load(b, &c, 1), CArchiveException::endOfFile);
            ExpectTargetIntact("(d) truncated trailer", c);
        }

        // Malformed trailer: an entry that does not fit inside cbExtension is a
        // schema error, distinct from the stream simply ending early.
        {
            Bytes b;
            PutInt(b, 101);
            PutMatrix3x1(b, 0.25, 0.5, 0.75);
            PutDword(b, 7);
            PutByte(b, 1);
            PutDword(b, 44);
            for (int i = 0; i < 2 + 44; ++i)
                PutByte(b, 0x00);
            CColor c;
            MakeTarget(c);
            ExpectArchiveCause("(d) malformed trailer", Load(b, &c, 1), CArchiveException::badSchema);
            ExpectTargetIntact("(d) malformed trailer", c);
        }

        // Malformed known value: a well-formed trailer whose RAW_XYZ value is
        // 7 bytes, too short for the 44-byte matrix. The value is read whole,
        // the matrix runs off its end (endOfFile), and the target is untouched.
        {
            Entry raw;
            raw.tag = (BYTE)ArchiveTag::COLOR_RAW_XYZ;
            for (int i = 0; i < 7; ++i)
                raw.value.push_back(0x00);
            std::vector<Entry> entries;
            entries.push_back(raw);
            Bytes b;
            PutColor101(b, 0.25, 0.5, 0.75, entries);
            CColor c;
            MakeTarget(c);
            ExpectArchiveCause("(d) short RAW_XYZ value", Load(b, &c, 1), CArchiveException::endOfFile);
            ExpectTargetIntact("(d) short RAW_XYZ value", c);
        }

        // A corrupt cbExtension (near 4 GB) is a schema error at once, never
        // an allocation or a long skip toward the end of the file.
        {
            Bytes b;
            PutInt(b, 101);
            PutMatrix3x1(b, 0.25, 0.5, 0.75);
            PutDword(b, 0xFFFFFFF0);
            CColor c;
            MakeTarget(c);
            ExpectArchiveCause("(d) oversized cbExtension", Load(b, &c, 1), CArchiveException::badSchema);
            ExpectTargetIntact("(d) oversized cbExtension", c);
        }
    }

    //////////////////////////////////////////////////////////////////////
    // (f) Append-only within a tag, and the timestamp tag on the wire.
    //////////////////////////////////////////////////////////////////////
    static void CheckAppendOnly()
    {
        Entry raw;
        raw.tag = (BYTE)ArchiveTag::COLOR_RAW_XYZ;
        PutMatrix3x1(raw.value, 0.2, 0.4, 0.6);

        // No TIMESTAMP tag: none on the loaded color.
        {
            std::vector<Entry> entries;
            entries.push_back(raw);
            Bytes b;
            PutColor101(b, 0.25, 0.5, 0.75, entries);
            CColor c;
            CException* e = Load(b, &c, 1);
            if (e)
                FailUnexpected("(f) no timestamp", e);
            else
            {
                ExpectRaw("(f) no timestamp", c, 0.2, 0.4, 0.6);
                if (c.HasTimestamp())
                    Fail("T19 (f) no timestamp: HasTimestamp() is true");
                if (c.HasProvenance())
                    Fail("T19 (f) no provenance: HasProvenance() is true");
            }
        }

        // TIMESTAMP (tag 5) placed before RAW_XYZ: both decode.
        {
            Entry ts;
            ts.tag = (BYTE)ArchiveTag::COLOR_TIMESTAMP;
            PutDouble(ts.value, kTimestamp);
            std::vector<Entry> entries;
            entries.push_back(ts);
            entries.push_back(raw);
            Bytes b;
            PutColor101(b, 0.25, 0.5, 0.75, entries);
            CColor c;
            CException* e = Load(b, &c, 1);
            if (e)
                FailUnexpected("(f) timestamp then raw", e);
            else
            {
                ExpectTimestamp("(f) timestamp then raw", c, kTimestamp);
                ExpectRaw("(f) timestamp then raw", c, 0.2, 0.4, 0.6);
            }
        }

        // A KNOWN tag whose value is longer than this build reads: RAW_XYZ
        // carries its 44 bytes plus 8 of 0xA5 a newer build appended. The
        // extra bytes are discarded with the value and the STIMULUS tag after
        // it still decodes.
        {
            Entry longRaw = raw;
            for (int i = 0; i < 8; ++i)
                longRaw.value.push_back(0xA5);
            Entry stim;
            stim.tag = (BYTE)ArchiveTag::COLOR_STIMULUS;
            PutMatrix3x1(stim.value, 10.0, 20.0, 30.0);
            std::vector<Entry> entries;
            entries.push_back(longRaw);
            entries.push_back(stim);
            Bytes b;
            PutColor101(b, 0.25, 0.5, 0.75, entries);
            CColor c;
            CException* e = Load(b, &c, 1);
            if (e)
                FailUnexpected("(f) long RAW_XYZ value", e);
            else
            {
                ExpectXYZ("(f) long RAW_XYZ value", c, 0.25, 0.5, 0.75);
                ExpectRaw("(f) long RAW_XYZ value", c, 0.2, 0.4, 0.6);
                ExpectStimulus("(f) long RAW_XYZ value", c, 10.0, 20.0, 30.0);
            }
        }

        // PROVENANCE (tag 3) with (i) the five original fields only, (ii) the
        // role, (iii) the role and one more int a newer build appended, each
        // followed by RAW_XYZ; (iv) and (v) repeat (i) and (ii) with a 4077-
        // character name, so the five fields end exactly at CArchive's 4096-
        // byte buffer (16 + 3 + 4077): a role check that watched the buffer
        // instead of the value would find it empty and drop (v)'s role.
        {
            struct Case { const char* name; size_t nameLen; int nExtra; int role; };
            static const Case cases[] = {
                { "(f) provenance, five fields",        17,   0, PROVENANCE_ROLE_UNKNOWN },
                { "(f) provenance with role",           17,   1, PROVENANCE_ROLE_VERIFICATION },
                { "(f) provenance with role and more",  17,   2, PROVENANCE_ROLE_VERIFICATION },
                { "(f) long-name provenance, five",     4077, 0, PROVENANCE_ROLE_UNKNOWN },
                { "(f) long-name provenance with role", 4077, 1, PROVENANCE_ROLE_VERIFICATION },
            };
            for (int i = 0; i < (int)(sizeof cases / sizeof cases[0]); ++i)
            {
                std::string name = (cases[i].nameLen == 17) ? std::string("Skin tone (light)")
                                                            : std::string(cases[i].nameLen, 'n');
                std::vector<int> extra;
                if (cases[i].nExtra >= 1) extra.push_back(PROVENANCE_ROLE_VERIFICATION);
                if (cases[i].nExtra >= 2) extra.push_back(77);
                std::vector<Entry> entries;
                entries.push_back(ProvenanceEntry(name, extra));
                entries.push_back(raw);
                Bytes b;
                PutColor101(b, 0.25, 0.5, 0.75, entries);
                CColor c;
                CException* e = Load(b, &c, 1);
                if (e)
                    FailUnexpected(cases[i].name, e);
                else
                {
                    ExpectProvenance(cases[i].name, c, 42, 7, 10, 1, name, cases[i].role);
                    ExpectRaw(cases[i].name, c, 0.2, 0.4, 0.6);
                }
            }
        }

        // The five fields and then 3 stray bytes, too few for a role: the
        // role reads as UNKNOWN, the bytes are discarded with the value, and
        // RAW_XYZ after it still decodes.
        {
            Entry prov = ProvenanceEntry("Skin tone (light)", std::vector<int>());
            for (int i = 0; i < 3; ++i)
                prov.value.push_back(0xA5);
            std::vector<Entry> entries;
            entries.push_back(prov);
            entries.push_back(raw);
            Bytes b;
            PutColor101(b, 0.25, 0.5, 0.75, entries);
            CColor c;
            CException* e = Load(b, &c, 1);
            if (e)
                FailUnexpected("(f) provenance with 3 trailing bytes", e);
            else
            {
                ExpectProvenance("(f) provenance with 3 trailing bytes", c, 42, 7, 10, 1, "Skin tone (light)", PROVENANCE_ROLE_UNKNOWN);
                ExpectRaw("(f) provenance with 3 trailing bytes", c, 0.2, 0.4, 0.6);
            }
        }
    }

    //////////////////////////////////////////////////////////////////////
    // (g) The legacy store. The SaveOldCalibrationFile writer stores the
    // colors of a v1 CCalibrationInfo under CColorLegacyStoreScope; the
    // bytes must be exactly what the pre-trailer writer emitted, i.e. the
    // (c) goldens, which is the proof a 4.1 build can read them. Each color
    // also carries raw XYZ, stimulus and a timestamp, which have no legacy
    // encoding: they must be dropped, not leak into the stream.
    //////////////////////////////////////////////////////////////////////
    static void CheckLegacyStore()
    {
        struct Case
        {
            const char*          name;
            const unsigned char* golden;
            size_t               size;
            int                  base;
            bool                 spectrum;
            bool                 lux;
        };
        static const Case cases[] = {
            { "(g) base 1", kGoldenBase1, sizeof kGoldenBase1, 1, false, false },
            { "(g) base 3", kGoldenBase3, sizeof kGoldenBase3, 3, false, true  },
            { "(g) base 5", kGoldenBase5, sizeof kGoldenBase5, 5, true,  false },
            { "(g) base 6", kGoldenBase6, sizeof kGoldenBase6, 6, true,  true  },
        };
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
        {
            CColor c(0.25, 0.5, 0.75);
            if (cases[i].spectrum)
            {
                double samples[3] = { 0.1, 0.2, 0.3 };
                CSpectrum spec(3, 380, 780, 200.0, samples);
                c.SetSpectrum(spec);
            }
            if (cases[i].lux)
                c.SetLuxValue(123.456);
            c.SetRawXYZValue(ColorXYZ(0.2, 0.4, 0.6));
            c.SetStimulusValue(ColorRGBDisplay(10.0, 20.0, 30.0));
            c.SetTimestamp(kTimestamp);

            Bytes legacy;
            try
            {
                CColorLegacyStoreScope scope;
                legacy = Store(c);
            }
            catch (CException* e)
            {
                FailUnexpected(cases[i].name, e);
                continue;
            }
            ExpectBytes(cases[i].name, legacy, cases[i].golden, cases[i].size);
            if (CColor::s_bStoreLegacy)
                Fail("T19 %s: the scope did not restore s_bStoreLegacy", cases[i].name);

            // The same color stored outside the scope is the current layout:
            // the scope, and only the scope, is what switches.
            Bytes current = Store(c);
            int version = 0;
            if (current.size() >= 4)
                memcpy(&version, &current[0], 4);
            if (version != cases[i].base + 100)
                Fail("T19 %s: stored without the scope as version %d, expected %d",
                     cases[i].name, version, cases[i].base + 100);
        }
    }

    static Bytes WriteTrailer(CExtensionWriter& w)
    {
        CMemFile mem;
        {
            CArchive ar(&mem, CArchive::store);
            w.Write(ar);
            ar.Flush();
            ar.Close();
        }
        size_t n = (size_t)mem.GetLength();
        BYTE* p = mem.Detach();
        Bytes out(p, p + n);
        free(p);
        return out;
    }

    static void CheckPrimitives()
    {
        // Writer: tags begun as 3, 1, 2 come out as 1, 2, 3.
        try
        {
            CExtensionWriter w;
            w.BeginTag(3) << (BYTE)0x33;
            w.EndTag();
            w.BeginTag(1) << (int)0x11111111;
            w.EndTag();
            w.BeginTag(2) << (WORD)0x2222;
            w.EndTag();
            Bytes got = WriteTrailer(w);
            static const unsigned char want[] = {
                22,0,0,0,
                1, 4,0,0,0, 0x11,0x11,0x11,0x11,
                2, 2,0,0,0, 0x22,0x22,
                3, 1,0,0,0, 0x33,
            };
            ExpectBytes("(e) writer ordering", got, want, sizeof want);
        }
        catch (CException* e)
        {
            FailUnexpected("(e) writer ordering", e);
        }

        // Writer: nothing begun -> exactly four zero bytes.
        try
        {
            CExtensionWriter w;
            Bytes got = WriteTrailer(w);
            static const unsigned char want[] = { 0,0,0,0 };
            ExpectBytes("(e) empty writer", got, want, sizeof want);
        }
        catch (CException* e)
        {
            FailUnexpected("(e) empty writer", e);
        }

        // Reader: a value of 7 bytes exposes exactly 7, the eighth read throws,
        // and the entry after it is still reachable. Then an entry never asked
        // for is discarded by Close() so the stream continues where it should.
        {
            Bytes b;
            PutDword(b, 12 + 8);
            PutByte(b, 7);
            PutDword(b, 7);
            for (int i = 1; i <= 7; ++i)
                PutByte(b, (BYTE)i);
            PutByte(b, 9);
            PutDword(b, 3);
            PutByte(b, 0xAA); PutByte(b, 0xBB); PutByte(b, 0xCC);
            PutInt(b, 0x5A5A5A5A);				// the next block's first field

            size_t n = b.size();
            BYTE* buf = (BYTE*)malloc(n);
            memcpy(buf, &b[0], n);
            CMemFile mem;
            mem.Attach(buf, (UINT)n);
            {
                CArchive ar(&mem, CArchive::load);
                try
                {
                    CExtensionReader r(ar);
                    BYTE tag = 0;
                    DWORD cb = 0;
                    if (!r.Next(tag, cb) || tag != 7 || cb != 7)
                        Fail("T19 (e) reader: first entry tag %d cb %u, expected 7/7", tag, (unsigned)cb);
                    else
                    {
                        CArchive& v = r.Value();
                        for (int i = 1; i <= 7; ++i)
                        {
                            BYTE x;
                            v >> x;
                            if (x != i)
                                Fail("T19 (e) reader: value byte %d = %d", i, x);
                        }
                        bool threw = false;
                        try
                        {
                            BYTE extra;
                            v >> extra;
                        }
                        catch (CArchiveException* ex)
                        {
                            threw = (ex->m_cause == CArchiveException::endOfFile);
                            ex->Delete();
                        }
                        if (!threw)
                            Fail("T19 (e) reader: an eighth byte was readable from a 7-byte value");
                    }
                    if (!r.Next(tag, cb) || tag != 9 || cb != 3)
                        Fail("T19 (e) reader: second entry tag %d cb %u, expected 9/3", tag, (unsigned)cb);
                    r.Close();							// never asked for the second value
                    int next = 0;
                    ar >> next;
                    if (next != 0x5A5A5A5A)
                        Fail("T19 (e) reader: after Close the stream is at 0x%08X, expected 0x5A5A5A5A", next);
                }
                catch (CException* e)
                {
                    FailUnexpected("(e) reader", e);
                }
                ar.Abort();
            }
            mem.Detach();
            free(buf);
        }

        // SkipArchiveBytes: exact count is fine; one more than the stream holds
        // throws endOfFile rather than returning short.
        {
            static const unsigned char six[] = { 1,2,3,4,5,6 };
            for (int pass = 0; pass < 2; ++pass)
            {
                BYTE* buf = (BYTE*)malloc(sizeof six);
                memcpy(buf, six, sizeof six);
                CMemFile mem;
                mem.Attach(buf, sizeof six);
                {
                    CArchive ar(&mem, CArchive::load);
                    bool threw = false;
                    try
                    {
                        SkipArchiveBytes(ar, pass == 0 ? 6 : 7);
                    }
                    catch (CArchiveException* ex)
                    {
                        threw = (ex->m_cause == CArchiveException::endOfFile);
                        ex->Delete();
                    }
                    catch (CException* e)
                    {
                        FailUnexpected("(e) skip", e);
                        threw = true;
                    }
                    if (pass == 0 && threw)
                        Fail("T19 (e) skip: skipping exactly the available bytes threw");
                    if (pass == 1 && !threw)
                        Fail("T19 (e) skip: skipping past the end did not throw endOfFile");
                    ar.Abort();
                }
                mem.Detach();
                free(buf);
            }
        }
        // Close() without iterating: the whole region is discarded when it is
        // there, and a region claiming more than the stream holds is an
        // endOfFile, never a silent short read. This is the one path the
        // CColor loop cannot reach (it iterates to the end), so pin it here.
        for (int pass = 0; pass < 2; ++pass)
        {
            Bytes b;
            if (pass == 0)
            {
                PutDword(b, 8);
                PutByte(b, 5);
                PutDword(b, 3);
                PutByte(b, 1); PutByte(b, 2); PutByte(b, 3);
                PutInt(b, 0x5A5A5A5A);
            }
            else
            {
                PutDword(b, 20);
                for (int i = 0; i < 10; ++i)
                    PutByte(b, 0x00);
            }
            size_t n = b.size();
            BYTE* buf = (BYTE*)malloc(n);
            memcpy(buf, &b[0], n);
            CMemFile mem;
            mem.Attach(buf, (UINT)n);
            {
                CArchive ar(&mem, CArchive::load);
                bool threw = false;
                try
                {
                    CExtensionReader r(ar);
                    r.Close();
                    if (pass == 0)
                    {
                        int next = 0;
                        ar >> next;
                        if (next != 0x5A5A5A5A)
                            Fail("T19 (e) close-only: stream at 0x%08X after Close, expected 0x5A5A5A5A", next);
                    }
                }
                catch (CArchiveException* ex)
                {
                    threw = (ex->m_cause == CArchiveException::endOfFile);
                    ex->Delete();
                }
                catch (CException* e)
                {
                    FailUnexpected("(e) close-only", e);
                    threw = true;
                }
                if (pass == 0 && threw)
                    Fail("T19 (e) close-only: Close over a complete region threw");
                if (pass == 1 && !threw)
                    Fail("T19 (e) close-only: Close over a short region did not throw endOfFile");
                ar.Abort();
            }
            mem.Detach();
            free(buf);
        }
    }
}

static void RunT19()
{
    printf("T19 archive extension trailer oracle...\n");
    T19Ext::CheckRoundTrip();
    T19Ext::CheckForwardCompat();
    T19Ext::CheckLegacy();
    T19Ext::CheckRejections();
    T19Ext::CheckPrimitives();
    T19Ext::CheckAppendOnly();
    T19Ext::CheckLegacyStore();
}

//////////////////////////////////////////////////////////////////////////
// T32 — spectral correction (ccss) as a correction method
// (libHCFR/SpectralCorrection.h): the derivation and its exact
// interconversion, the refusals, the file hash, the record's trailer payload,
// and the persisted numbers. Pure assertions, no goldens.
//////////////////////////////////////////////////////////////////////////
namespace T32Spectral
{
    static Matrix M3(double a00, double a01, double a02,
                     double a10, double a11, double a12,
                     double a20, double a21, double a22)
    {
        Matrix m(0.0, 3, 3);
        m(0,0)=a00; m(0,1)=a01; m(0,2)=a02;
        m(1,0)=a10; m(1,1)=a11; m(1,2)=a12;
        m(2,0)=a20; m(2,1)=a21; m(2,2)=a22;
        return m;
    }

    // Relative to the larger magnitude; exact when both are zero.
    static bool NearRel(double a, double b, double rel)
    {
        double scale = fabs(a) > fabs(b) ? fabs(a) : fabs(b);
        if (scale == 0.0)
            return true;
        return fabs(a - b) <= rel * scale;
    }

    // Every entry within rel * (largest |entry| of want): a matrix tolerance, so an
    // exact zero off the diagonal of a product is allowed its 1e-17 of round-off.
    static void CheckMatrix(const char* what, const Matrix& got, const Matrix& want, double rel)
    {
        if (got.GetRows() != 3 || got.GetColumns() != 3)
        {
            Fail("T32 %s: not 3x3", what);
            return;
        }
        double scale = 0.0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                if (fabs(want(i,j)) > scale)
                    scale = fabs(want(i,j));
        if (scale == 0.0)
        {
            Fail("T32 %s: zero expectation", what);
            return;
        }
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                if (fabs(got(i,j) - want(i,j)) > rel * scale)
                    Fail("T32 %s [%d][%d]: got %.17g want %.17g (rel %g of %g)", what, i, j, got(i,j), want(i,j), rel, scale);
    }

    // An i1d3-like native fit (XYZ per sensor count, small numbers) and a
    // display-specific multiplier D standing in for what a ccss changes, so
    // the expected correction is known exactly: current = D * native.
    static Matrix Native()  { return M3(0.0152, 0.0031, 0.0007,  0.0049, 0.0198, 0.0012,  0.0003, 0.0027, 0.0251); }
    static Matrix Delta()   { return M3(1.03, -0.02, 0.01,  -0.01, 1.02, 0.0,  0.02, 0.01, 0.97); }
    static Matrix Current() { return Delta() * Native(); }

    // (a) The derivation and the exact interconversion it promises.
    static void CheckDerivation()
    {
        Matrix corr, toNative;
        std::string why;
        bool ok = DeriveSpectralCorrection(Native(), Current(), true, corr, toNative, why);
        if (!ok)
        {
            Fail("T32 (a) derivation refused: %s", why.c_str());
            return;
        }
        if (!why.empty())
            Fail("T32 (a) why not empty on success: %s", why.c_str());
        CheckMatrix("(a) correction == D", corr, Delta(), 1e-10);
        CheckMatrix("(a) correction*native == current", corr * Native(), Current(), 1e-10);
        CheckMatrix("(a) toNative*current == native", toNative * Current(), Native(), 1e-10);
        CheckMatrix("(a) correction*toNative == I", corr * toNative, Matrix::IdentityMatrix(3), 1e-10);

        // On a reading: the driver's corrected XYZ, undone to native by the
        // wrapper, re-corrected by HCFR, is the driver's XYZ again, and the
        // native value equals the native fit applied to the same sensor triple.
        Matrix rgb(0.0, 3, 1);
        rgb(0,0) = 123456.7; rgb(1,0) = 98765.4; rgb(2,0) = 45678.9;
        Matrix xyzCur       = Current() * rgb;
        Matrix xyzNat       = toNative * xyzCur;
        Matrix xyzNatDirect = Native() * rgb;
        Matrix xyzBack      = corr * xyzNat;
        for (int i = 0; i < 3; ++i)
        {
            if (!NearRel(xyzNat(i,0), xyzNatDirect(i,0), 1e-10))
                Fail("T32 (a) native[%d]: via undo %.17g, direct %.17g", i, xyzNat(i,0), xyzNatDirect(i,0));
            if (!NearRel(xyzBack(i,0), xyzCur(i,0), 1e-10))
                Fail("T32 (a) round trip[%d]: %.17g vs %.17g", i, xyzBack(i,0), xyzCur(i,0));
        }
    }

    static void ExpectRefused(const char* what, const Matrix& n, const Matrix& c, bool distinct)
    {
        Matrix corr = Delta(), toNative = Delta();   // must be reset to identity by a refusal
        std::string why;
        bool ok = DeriveSpectralCorrection(n, c, distinct, corr, toNative, why);
        if (ok)
            Fail("T32 (b) %s: accepted", what);
        if (why.empty())
            Fail("T32 (b) %s: no reason given", what);
        if (!corr.IsIdentity() || !toNative.IsIdentity())
            Fail("T32 (b) %s: outputs not reset to identity", what);
    }

    // (b) Refusals, and the equality tolerance pinned from both sides.
    static void CheckRejections()
    {
        Matrix bad = Current();
        bad(1,1) = std::numeric_limits<double>::quiet_NaN();
        ExpectRefused("NaN entry", Native(), bad, true);
        Matrix inf = Native();
        inf(0,2) = std::numeric_limits<double>::infinity();
        ExpectRefused("Inf entry", inf, Current(), true);
        Matrix sing = Native();
        for (int j = 0; j < 3; ++j)
            sing(2,j) = sing(1,j);   // two equal rows
        ExpectRefused("singular native", sing, Current(), true);
        ExpectRefused("singular current", Native(), sing, true);
        ExpectRefused("zero matrix", Matrix(0.0, 3, 3), Current(), true);
        ExpectRefused("not 3x3", Matrix(1.0, 2, 2), Current(), true);
        ExpectRefused("equal, distinct required", Native(), Native(), true);
        // A one-part-in-1e12 nudge is still "equal" (tolerance 1e-9 relative).
        Matrix nudged = Native();
        nudged(0,0) *= (1.0 + 1e-12);
        ExpectRefused("equal within tolerance, distinct required", Native(), nudged, true);

        // Equal without the requirement: accepted, identity outputs, no reason.
        Matrix corr = Delta(), toNative = Delta();
        std::string why;
        if (!DeriveSpectralCorrection(Native(), Native(), false, corr, toNative, why))
            Fail("T32 (b) equal, distinct not required: refused: %s", why.c_str());
        if (!corr.IsIdentity() || !toNative.IsIdentity())
            Fail("T32 (b) equal, distinct not required: outputs not identity");
        if (!why.empty())
            Fail("T32 (b) equal, distinct not required: why = %s", why.c_str());

        // A 0.1% scaled copy is distinct: the tolerance is on the entries.
        if (!DeriveSpectralCorrection(Native(), Native() * 1.001, true, corr, toNative, why))
            Fail("T32 (b) 0.1%% scaled copy refused as equal: %s", why.c_str());
        CheckMatrix("(b) scaled correction", corr, Matrix::IdentityMatrix(3) * 1.001, 1e-10);

        if (!SpectralMatricesEqual(Native(), nudged))
            Fail("T32 (b) SpectralMatricesEqual: 1e-12 nudge not equal");
        if (SpectralMatricesEqual(Native(), Native() * 1.001))
            Fail("T32 (b) SpectralMatricesEqual: 0.1%% scale reported equal");
        if (SpectralMatricesEqual(Native(), Matrix(1.0, 2, 2)))
            Fail("T32 (b) SpectralMatricesEqual: a 2x2 reported equal");
    }

    // (c) FNV-1a 64 against the published vectors, and the file variant.
    static void CheckHash()
    {
        unsigned long long h0 = Fnv1a64("", 0);
        if (h0 != 0xcbf29ce484222325ULL)
            Fail("T32 (c) fnv1a64(\"\") = %016llx", h0);
        unsigned long long ha = Fnv1a64("a", 1);
        if (ha != 0xaf63dc4c8601ec8cULL)
            Fail("T32 (c) fnv1a64(\"a\") = %016llx", ha);
        unsigned long long hf = Fnv1a64("foobar", 6);
        if (hf != 0x85944171f73967e8ULL)
            Fail("T32 (c) fnv1a64(\"foobar\") = %016llx", hf);

        const char* tmp = "t32_hash_probe.tmp";
        FILE* f = fopen(tmp, "wb");
        if (!f)
            Fail("T32 (c) cannot create %s", tmp);
        else
        {
            fwrite("foobar", 1, 6, f);
            fclose(f);
            unsigned long long hfile = 0;
            if (!Fnv1a64File(tmp, hfile))
                Fail("T32 (c) Fnv1a64File refused an existing file");
            if (hfile != 0x85944171f73967e8ULL)
                Fail("T32 (c) Fnv1a64File = %016llx", hfile);
            remove(tmp);
        }
        unsigned long long hmiss = 1;
        if (Fnv1a64File("t32_no_such_file.tmp", hmiss))
            Fail("T32 (c) Fnv1a64File accepted a missing file");
        if (hmiss != 0)
            Fail("T32 (c) Fnv1a64File left hash %016llx for a missing file", hmiss);
    }

    // (d) The record: defaults, equality, and its trailer payload byte for byte.
    static void CheckRecord()
    {
        SpectralCorrectionRecord d;
        if (d.IsPresent())
            Fail("T32 (d) default record present");
        if (d.source != SPECTRAL_SOURCE_NONE || d.fileHash != 0 || d.observer != -1
            || !d.description.empty() || !d.meterSerial.empty())
            Fail("T32 (d) default scalar fields");
        if (!d.nativeCal.IsIdentity() || !d.currentCal.IsIdentity() || !d.correction.IsIdentity())
            Fail("T32 (d) default matrices not identity");
        if (d.basis != FIT_BASIS_UNKNOWN)
            Fail("T32 (d) default basis %d", d.basis);

        SpectralCorrectionRecord r;
        r.source      = SPECTRAL_SOURCE_FILE;
        r.description = "LG OLED C9 (WOLED)";     // 18 chars
        r.fileHash    = 0x85944171f73967e8ULL;
        r.observer    = 3;
        r.meterSerial = "I1D3-12345";             // 10 chars
        r.nativeCal   = Native();
        r.currentCal  = Current();
        r.correction  = Delta();
        r.basis       = FIT_BASIS_NATIVE;
        if (!r.IsPresent())
            Fail("T32 (d) filled record not present");
        if (!(r == r) || r != r)
            Fail("T32 (d) equality not reflexive");
        SpectralCorrectionRecord r2 = r;
        r2.fileHash ^= 1;
        if (r2 == r)
            Fail("T32 (d) equality ignores the hash");
        r2 = r;
        r2.correction(0,0) += 1e-15;
        if (r2 == r)
            Fail("T32 (d) equality is not exact on matrices");
        r2 = r;
        r2.basis = FIT_BASIS_DRIVER_CORRECTED;
        if (r2 == r)
            Fail("T32 (d) equality ignores the basis");

        // Through the trailer exactly as the SensorCalibrationStream codec writes it: one tag.
        // Payload = int 4 + CString(1+18) + DWORD 4 + DWORD 4 + int 4 + CString(1+10)
        //         + 3 x Matrix::Serialize 3x3 (8+4+4+4+72 = 92) + int 4 = 326;
        // region = DWORD cb 4 + tag 1 + DWORD cbValue 4 + 326 = 335.
        CMemFile mem;
        {
            CArchive ar(&mem, CArchive::store);
            CExtensionWriter ext;
            r.Serialize(ext.BeginTag(ArchiveTag::SENSOR_SPECTRAL_CORRECTION));
            ext.EndTag();
            ext.Write(ar);
            ar.Flush();
            ar.Close();
        }
        ULONGLONG len = mem.GetLength();
        if (len != 335)
            Fail("T32 (d) trailer bytes %llu, want 335", len);

        mem.SeekToBegin();
        SpectralCorrectionRecord back;
        bool sawTag = false;
        {
            CArchive ar(&mem, CArchive::load);
            CExtensionReader ext(ar);
            BYTE tag; DWORD cb;
            while (ext.Next(tag, cb))
            {
                if (tag == ArchiveTag::SENSOR_SPECTRAL_CORRECTION)
                {
                    sawTag = true;
                    if (cb != 326)
                        Fail("T32 (d) cbValue %lu, want 326", (unsigned long)cb);
                    back.Serialize(ext.Value());
                }
                else
                    ext.Skip();
            }
            ext.Close();
            ar.Close();
        }
        if (!sawTag)
            Fail("T32 (d) tag SENSOR_SPECTRAL_CORRECTION not found");
        if (back != r)
            Fail("T32 (d) record did not round-trip");
        if (back.description != r.description || back.meterSerial != r.meterSerial)
            Fail("T32 (d) strings: '%s' / '%s'", back.description.c_str(), back.meterSerial.c_str());
        if (back.fileHash != r.fileHash)
            Fail("T32 (d) hash %016llx", back.fileHash);
        if (back.basis != FIT_BASIS_NATIVE)
            Fail("T32 (d) basis %d", back.basis);

        // A truncated payload is a short read (an exception), never a silent default.
        {
            CMemFile shortMem;
            {
                CArchive ar(&shortMem, CArchive::store);
                ar << (int)SPECTRAL_SOURCE_FILE;
                ar << CString("x");
                ar.Flush();
                ar.Close();
            }
            shortMem.SeekToBegin();
            SpectralCorrectionRecord s;
            bool threw = false;
            CArchive ar(&shortMem, CArchive::load);
            TRY
            {
                s.Serialize(ar);
            }
            CATCH_ALL(e)
            {
                threw = true;
                e->Delete();
            }
            END_CATCH_ALL
            ar.Abort();
            if (!threw)
                Fail("T32 (d) truncated payload loaded without an exception");
        }
    }

    // (e) The persisted numbers: the method value, the tag numbers, the enums.
    static void CheckPersistedNumbers()
    {
        if ((int)CALIB_SPECTRAL_SAMPLE != 4)
            Fail("T32 (e) CALIB_SPECTRAL_SAMPLE = %d, want 4", (int)CALIB_SPECTRAL_SAMPLE);
        if ((int)ArchiveTag::SENSOR_FIT_BASIS != 4)
            Fail("T32 (e) SENSOR_FIT_BASIS = %d, want 4", (int)ArchiveTag::SENSOR_FIT_BASIS);
        if ((int)ArchiveTag::SENSOR_SPECTRAL_CORRECTION != 5)
            Fail("T32 (e) SENSOR_SPECTRAL_CORRECTION = %d, want 5", (int)ArchiveTag::SENSOR_SPECTRAL_CORRECTION);
        if (FIT_BASIS_UNKNOWN != 0 || FIT_BASIS_NATIVE != 1 || FIT_BASIS_DRIVER_CORRECTED != 2)
            Fail("T32 (e) SpectralFitBasis values moved");
        if (SPECTRAL_SOURCE_NONE != 0 || SPECTRAL_SOURCE_FILE != 1 || SPECTRAL_SOURCE_DISPLAY_TYPE != 2)
            Fail("T32 (e) SpectralCorrectionSource values moved");
    }

    // (f) The sensor's dispatch, EffectiveSensorMatrix, over the whole
    // (method, basis, record present) table. The method's matrix M and the
    // record's correction D do not commute, so a composition in the wrong
    // order (D * M) fails here, not only a missing or an extra one. The
    // absent record still carries D in its correction field, so a dispatch
    // that ignored IsPresent() would compose and fail too.
    static Matrix MethodMatrix() { return M3(1.05, 0.02, -0.01,  0.03, 0.98, 0.01,  -0.02, 0.04, 1.01); }

    static void CheckDispatch()
    {
        const Matrix M = MethodMatrix();
        const Matrix D = Delta();
        // The canary's premise: the two orders really differ (well beyond 1e-12).
        Matrix md = M * D, dm = D * M;
        double maxDiff = 0.0;
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                if (fabs(md(i,j) - dm(i,j)) > maxDiff)
                    maxDiff = fabs(md(i,j) - dm(i,j));
        if (maxDiff < 1e-4)
            Fail("T32 (f) M and D commute (max diff %g): the order would not be pinned", maxDiff);

        SpectralCorrectionRecord present;
        present.source     = SPECTRAL_SOURCE_FILE;
        present.correction = D;
        present.basis      = FIT_BASIS_NATIVE;
        SpectralCorrectionRecord absent;      // source NONE, but a non-identity correction
        absent.correction  = D;

        const int methods[] = { CALIB_CLASSIC_NIST, CALIB_HCFR_DEFAULT, CALIB_BODNER_THREEMATRIX,
                                CALIB_FCMM_NO_LUM, CALIB_SPECTRAL_SAMPLE };
        const int bases[]   = { FIT_BASIS_UNKNOWN, FIT_BASIS_NATIVE, FIT_BASIS_DRIVER_CORRECTED };
        int cells = 0;
        for (int mi = 0; mi < 5; ++mi)
            for (int bi = 0; bi < 3; ++bi)
                for (int p = 0; p < 2; ++p)
                {
                    const int method = methods[mi], basis = bases[bi];
                    const SpectralCorrectionRecord& rec = p ? present : absent;
                    // The table, stated independently of the implementation:
                    //   Bodner                                  -> identity (callers branch on it first)
                    //   spectral method                         -> M (M IS the correction: never composed)
                    //   other, basis != NATIVE, record present  -> M * D
                    //   otherwise                               -> M
                    Matrix want;
                    const char* rule;
                    if (method == CALIB_BODNER_THREEMATRIX)                          { want = Matrix::IdentityMatrix(3); rule = "identity"; }
                    else if (method == CALIB_SPECTRAL_SAMPLE)                        { want = M;     rule = "M"; }
                    else if (basis != FIT_BASIS_NATIVE && p)                         { want = M * D; rule = "M*D"; }
                    else                                                             { want = M;     rule = "M"; }

                    Matrix got = EffectiveSensorMatrix(method, basis, rec, M);
                    char what[96];
                    sprintf_s(what, "(f) method %d basis %d present %d -> %s", method, basis, p, rule);
                    // Same arithmetic on both sides: 1e-14 relative is round-off only.
                    CheckMatrix(what, got, want, 1e-14);
                    ++cells;
                }
        if (cells != 30)
            Fail("T32 (f) table has %d cells, want 30", cells);

        // The record's own basis does not drive the dispatch: the method's basis does.
        SpectralCorrectionRecord drv = present;
        drv.basis = FIT_BASIS_DRIVER_CORRECTED;
        CheckMatrix("(f) native method basis, driver-corrected record -> M",
                    EffectiveSensorMatrix(CALIB_HCFR_DEFAULT, FIT_BASIS_NATIVE, drv, M), M, 1e-14);
    }

    // (g) The matrix-calibration refusal (PR #237 review R1). A record the driver
    // applies itself (basis DRIVER_CORRECTED) means the meter reports corrected
    // readings: a matrix fitted on them would be applied to native readings once
    // the record is cleared, so every matrix calibration entry point refuses. Every
    // source x basis cell, stated independently: refused only for a present record
    // with basis DRIVER_CORRECTED. The absent record carries DRIVER_CORRECTED as
    // its basis, so a predicate that ignored IsPresent() fails here.
    static void CheckMatrixCalibrationAllowed()
    {
        const int sources[] = { SPECTRAL_SOURCE_NONE, SPECTRAL_SOURCE_FILE, SPECTRAL_SOURCE_DISPLAY_TYPE };
        const int bases[]   = { FIT_BASIS_UNKNOWN, FIT_BASIS_NATIVE, FIT_BASIS_DRIVER_CORRECTED };
        int cells = 0, refused = 0;
        for (int si = 0; si < 3; ++si)
            for (int bi = 0; bi < 3; ++bi)
            {
                SpectralCorrectionRecord rec;
                rec.source = sources[si];
                rec.basis  = bases[bi];
                const bool want = !( sources[si] != SPECTRAL_SOURCE_NONE && bases[bi] == FIT_BASIS_DRIVER_CORRECTED );
                const bool got  = MatrixCalibrationAllowed(rec);
                if (got != want)
                    Fail("T32 (g) source %d basis %d: MatrixCalibrationAllowed %d, want %d",
                         sources[si], bases[bi], (int) got, (int) want);
                if (!got)
                    ++refused;
                ++cells;
            }
        if (cells != 9 || refused != 2)
            Fail("T32 (g) table has %d cells and %d refusals, want 9 and 2", cells, refused);
        // A default-constructed record (no spectral correction at all) allows it,
        // and so does a cleared driver-corrected one.
        SpectralCorrectionRecord none;
        if (!MatrixCalibrationAllowed(none))
            Fail("T32 (g) a default record refuses a matrix calibration");
        SpectralCorrectionRecord cleared;
        cleared.source = SPECTRAL_SOURCE_FILE;
        cleared.basis  = FIT_BASIS_DRIVER_CORRECTED;
        cleared.Clear();
        if (!MatrixCalibrationAllowed(cleared))
            Fail("T32 (g) a cleared driver-corrected record still refuses a matrix calibration");
    }
}

static void RunT32()
{
    printf("T32 spectral correction (ccss as a method) oracle...\n");
    T32Spectral::CheckDerivation();
    T32Spectral::CheckRejections();
    T32Spectral::CheckHash();
    T32Spectral::CheckRecord();
    T32Spectral::CheckPersistedNumbers();
    T32Spectral::CheckDispatch();
    T32Spectral::CheckMatrixCalibrationAllowed();
}

//////////////////////////////////////////////////////////////////////////
// T13 - HLG black oracle (pure assertion, no golden file). At a signal of 0
// HLG returns its OOTF black lift, m_MinTL / White.Y (BT.2100: F_D = L_B at
// E' = 0). It must be exact there, finite for a system gamma below 1 (the
// OOTF would take pow(0, gamma - 1)), independent of PQ's tone-mapping
// switch, continuous with the curve just above 0, and a negative signal
// must land on the same value. The accuracy harness pins TargetMinL to 0
// and skips gray 0%, so this is the only test that reaches it.
//////////////////////////////////////////////////////////////////////////
static void RunT13()
{
    printf("T13 HLG black oracle...\n");

    static const double whites[] = { 100.0, 227.66, 1000.0 };
    static const double minTLs[] = { 0.0, 0.005, 0.05 };
    static const double gammas[] = { 0.93, 1.0, 1.2, 1.4 };

    int cases = 0;
    for (int w = 0; w < _countof(whites); w++)
    for (int m = 0; m < _countof(minTLs); m++)
    for (int g = 0; g < _countof(gammas); g++)
    for (int tm = 0; tm < 2; tm++)
    {
        const double Y = whites[w];
        CColor White(ColorXYZ(0.9505 * Y, Y, 1.089 * Y));
        const double want = minTLs[m] / Y;
        const bool toneMap = (tm != 0);

        const double at0 = getL_EOTF(0.0, White, noDataColor, 0.0, 0.0, 7, 100.0, 0.0, 1000.0,
                                     minTLs[m], Y, toneMap, false, gammas[g], 0.0, 0.0, 0.0);
        const double neg = getL_EOTF(-0.1, White, noDataColor, 0.0, 0.0, 7, 100.0, 0.0, 1000.0,
                                     minTLs[m], Y, toneMap, false, gammas[g], 0.0, 0.0, 0.0);
        const double above = getL_EOTF(1e-6, White, noDataColor, 0.0, 0.0, 7, 100.0, 0.0, 1000.0,
                                       minTLs[m], Y, toneMap, false, gammas[g], 0.0, 0.0, 0.0);

        if (!(at0 == at0) || at0 != want)
            Fail("T13 white=%g minTL=%g gamma=%g tm=%d: f(0)=%.17g, want %.17g", Y, minTLs[m], gammas[g], tm, at0, want);
        if (!(neg == neg) || neg != want)
            Fail("T13 white=%g minTL=%g gamma=%g tm=%d: f(-0.1)=%.17g, want %.17g", Y, minTLs[m], gammas[g], tm, neg, want);
        if (!(above == above) || fabs(above - at0) > 1e-9)
            Fail("T13 white=%g minTL=%g gamma=%g tm=%d: f(1e-6)=%.17g not continuous with f(0)=%.17g", Y, minTLs[m], gammas[g], tm, above, at0);
        cases++;
    }
    printf("  %d HLG black cases checked\n", cases);
}

//////////////////////////////////////////////////////////////////////////
// T41 - saturation-tracking oracle (pure assertion, no golden file). The
// "Saturation - shifts" view's hue error, luminance error and anchor-preview
// transform (libHCFR/SaturationTracking). Synthetic points about a D65-like
// white in u'v': a known rotation must read back as that many degrees, wrapped
// to -180..180; the anchor transform must put the anchor point itself on its
// target (that is what the knob settings are chosen for); a point with no
// error must come back unchanged; an anchor with no defined hue (target on the
// white) must be the identity.
//////////////////////////////////////////////////////////////////////////
namespace T41
{
    const double kUw = 0.1978, kVw = 0.4683;    // u'v' of the synthetic white
    const double kPi = 3.14159265358979323846;

    // A point at polar (r, deg) about the white, as XYZ with luminance Y
    static void Polar(double r, double deg, double Y, double xyz[3])
    {
        double u = kUw + r * cos(deg * kPi / 180.0);
        double v = kVw + r * sin(deg * kPi / 180.0);
        double X, Yo, Z;
        SatTrackUvYToXYZ(u, v, Y, X, Yo, Z);
        xyz[0] = X; xyz[1] = Yo; xyz[2] = Z;
    }

    static void Uv(const double xyz[3], double & u, double & v)
    {
        SatTrackXYZToUv(xyz[0], xyz[1], xyz[2], u, v);
    }
}

static void RunT41()
{
    printf("T41 saturation-tracking oracle...\n");
    using namespace T41;
    int checks = 0;

    // 1. Hue error of a known rotation, both signs and across the wrap
    static const double rotations[] = { 5.0, -5.0, 0.0, 37.5, 175.0, 190.0, -190.0 };
    static const double expected[]  = { 5.0, -5.0, 0.0, 37.5, 175.0, -170.0, 170.0 };
    for (int i = 0; i < _countof(rotations); i++)
    {
        const double base = 20.0;                   // target direction, degrees
        double t[3], m[3], ut, vt, um, vm;
        Polar(0.08, base, 30.0, t);
        Polar(0.08, base + rotations[i], 30.0, m);
        Uv(t, ut, vt);
        Uv(m, um, vm);
        double h = SatTrackHueErrorDeg(um, vm, ut, vt, kUw, kVw);
        if (fabs(h - expected[i]) > 1e-9)
            Fail("T41 rotation %g: hue error %.12f, want %.12f +/- 1e-9", rotations[i], h, expected[i]);
        checks++;
    }
    // A point on the white has no hue: 0 by definition
    if (SatTrackHueErrorDeg(kUw, kVw, kUw + 0.05, kVw, kUw, kVw) != 0.0)
        Fail("T41 measured on the white: hue error not 0");
    if (SatTrackHueErrorDeg(kUw + 0.05, kVw, kUw, kVw, kUw, kVw) != 0.0)
        Fail("T41 target on the white: hue error not 0");
    checks += 2;

    // 2. Radial and luminance errors of known ratios
    {
        double e = SatTrackRadialErrorPct(kUw + 0.066, kVw, kUw + 0.06, kVw, kUw, kVw);
        if (fabs(e - 10.0) > 1e-9)
            Fail("T41 radial 0.066/0.060: %.12f, want 10 +/- 1e-9", e);
        double l = SatTrackLuminanceErrorPct(33.0, 30.0);
        if (fabs(l - 10.0) > 1e-9)
            Fail("T41 luminance 33/30: %.12f, want 10 +/- 1e-9", l);
        if (SatTrackLuminanceErrorPct(5.0, 0.0) != 0.0)
            Fail("T41 luminance against a zero target: not 0");
        checks += 3;
    }

    // 3. The anchor point lands on its target, and the anchor reads the
    //    errors that were put in
    static const struct { double dHue, kSat, kLum; } errs[] =
    {
        { 7.0, 1.12, 0.93 }, { -4.5, 0.85, 1.08 }, { 0.0, 1.0, 1.0 }, { 30.0, 1.5, 0.5 }
    };
    for (int i = 0; i < _countof(errs); i++)
    {
        double t[3], m[3], out[3];
        Polar(0.07, 112.0, 25.0, t);
        Polar(0.07 * errs[i].kSat, 112.0 + errs[i].dHue, 25.0 * errs[i].kLum, m);
        SatTrackAnchor a = SatTrackComputeAnchor(m, t, kUw, kVw);
        if (!a.valid)
        {
            Fail("T41 anchor case %d: not valid", i);
            continue;
        }
        if (fabs(a.hueDeg - errs[i].dHue) > 1e-9
            || fabs(a.satPct - 100.0 * (errs[i].kSat - 1.0)) > 1e-9
            || fabs(a.lumPct - 100.0 * (errs[i].kLum - 1.0)) > 1e-9)
            Fail("T41 anchor case %d: errors H %.12f S %.12f L %.12f, want %g %g %g (+/- 1e-9)", i,
                 a.hueDeg, a.satPct, a.lumPct, errs[i].dHue, 100.0 * (errs[i].kSat - 1.0), 100.0 * (errs[i].kLum - 1.0));
        if (!SatTrackApplyAnchor(a, m, out))
            Fail("T41 anchor case %d: apply failed", i);
        double uo, vo, ut, vt;
        Uv(out, uo, vo);
        Uv(t, ut, vt);
        if (fabs(uo - ut) > 1e-9 || fabs(vo - vt) > 1e-9 || fabs(out[1] - t[1]) > 1e-9)
            Fail("T41 anchor case %d: anchor point lands at u'v'Y (%.12f %.12f %.12f), target (%.12f %.12f %.12f) +/- 1e-9",
                 i, uo, vo, out[1], ut, vt, t[1]);
        checks += 2;
    }

    // 4. A point with zero error is unchanged: an anchor that measured no
    //    error (anchor point == target) moves no other point either
    {
        double t[3], p[3], q[3], out[3];
        Polar(0.07, 250.0, 12.0, t);
        SatTrackAnchor a = SatTrackComputeAnchor(t, t, kUw, kVw);
        if (!a.valid || a.hueDeg != 0.0 || a.satPct != 0.0 || a.lumPct != 0.0)
            Fail("T41 zero-error anchor: valid %d H %.17g S %.17g L %.17g, want valid and exactly 0",
                 (int)a.valid, a.hueDeg, a.satPct, a.lumPct);
        Polar(0.03, 247.0, 4.0, p);
        Polar(0.11, 255.0, 20.0, q);
        const double * pts[3] = { t, p, q };
        for (int k = 0; k < 3; k++)
        {
            SatTrackApplyAnchor(a, pts[k], out);
            for (int c = 0; c < 3; c++)
                if (fabs(out[c] - pts[k][c]) > 1e-9)
                    Fail("T41 zero-error anchor moved point %d component %d: %.12f -> %.12f (+/- 1e-9)",
                         k, c, pts[k][c], out[c]);
            checks++;
        }
    }

    // 5. No defined hue at the anchor (target on the white): the identity, exactly
    {
        double w[3], m[3], out[3];
        Polar(0.0, 0.0, 50.0, w);
        Polar(0.05, 10.0, 40.0, m);
        SatTrackAnchor a = SatTrackComputeAnchor(m, w, kUw, kVw);
        if (a.valid)
            Fail("T41 target on the white: anchor reported valid");
        SatTrackApplyAnchor(a, m, out);
        if (out[0] != m[0] || out[1] != m[1] || out[2] != m[2])
            Fail("T41 invalid anchor is not the identity");
        checks += 2;
    }

    // 6. A correction that pushes a point past the spectrum locus (Z < 0) is
    //    refused, and the output is the unchanged input. Yellow-like point at
    //    u'v' (0.2027, 0.5662), Z ~ 3% of Y (a measured BT.2020 yellow), with
    //    an anchor that reads 10 percent undersaturated: scaling its radius by
    //    1.1 puts 12 - 3u - 20v below 0
    {
        double t[3], m[3], y[3], out[3];
        Polar(0.08, 90.0, 30.0, t);
        Polar(0.08 / 1.1, 90.0, 30.0, m);           // anchor: 1/1.1 of the target radius
        SatTrackAnchor a = SatTrackComputeAnchor(m, t, kUw, kVw);
        double X, Yo, Z;
        SatTrackUvYToXYZ(0.2027, 0.5662, 81.6, X, Yo, Z);
        y[0] = X; y[1] = Yo; y[2] = Z;
        if (!(Z > 0.0))
            Fail("T41 locus case: synthetic yellow has Z %.6f, want > 0", Z);
        bool ok = SatTrackApplyAnchor(a, y, out);
        if (ok)
            Fail("T41 locus case: correction past the locus was accepted");
        if (out[0] != y[0] || out[1] != y[1] || out[2] != y[2])
            Fail("T41 locus case: refused correction did not return the input");
        checks += 3;
    }

    // 7. An anchor ON the locus is accepted: a target with Z exactly 0 (the
    //    BT.2020 red corner, xy 0.708 0.292) and a measured point that is also
    //    on the locus (Z = 0, as a simulated sensor reports a pure red) at
    //    another x and Y. The anchor point must land on the target; its Z comes
    //    back as round-off of either sign (about a quarter of this 8 x 5 x 5
    //    grid goes negative, at -1e-14 or so), and that must not refuse it.
    {
        int refused = 0, cases = 0;
        for (int iy = 0; iy < 8; iy++)
        for (int im = 0; im < 5; im++)
        for (int ix = 0; ix < 5; ix++)
        {
            const double ty = 3.0 + 2.5 * iy;
            double t[3] = { ty * 0.708 / 0.292, ty, 0.0 };
            double ut, vt, out[3];
            Uv(t, ut, vt);
            const double my = ty * (0.80 + 0.05 * im), mx = 0.708 + 0.01 * ix;
            double m[3] = { my * mx / (1.0 - mx), my, 0.0 };
            SatTrackAnchor a = SatTrackComputeAnchor(m, t, kUw, kVw);
            cases++;
            if (!a.valid || !SatTrackApplyAnchor(a, m, out))
            {
                refused++;
                continue;
            }
            double uo, vo;
            Uv(out, uo, vo);
            if (fabs(uo - ut) > 1e-9 || fabs(vo - vt) > 1e-9 || fabs(out[1] - ty) > 1e-9 || out[2] < 0.0 || out[2] > 1e-9 * ty)
                Fail("T41 locus target Y %g: lands at u'v'Y (%.12f %.12f %.12f) Z %.3g, target (%.12f %.12f %.12f) Z 0",
                     ty, uo, vo, out[1], out[2], ut, vt, ty);
        }
        if (refused)
            Fail("T41 locus target: %d of %d anchor points refused", refused, cases);

        // Deterministic form of the same round-off: a valid, zero-error anchor
        // applied to a locus color whose Z is -1e-13 * Y (what the u'v' round
        // trip can return for Z = 0) is accepted with Z clamped to exactly 0;
        // at -1e-6 * Y, far beyond round-off, it is refused
        const double ty = 26.27;
        double t[3] = { ty * 0.708 / 0.292, ty, 0.0 };
        SatTrackAnchor a = SatTrackComputeAnchor(t, t, kUw, kVw);
        double y1[3] = { t[0], ty, -1e-13 * ty }, y2[3] = { t[0], ty, -1e-6 * ty }, out[3] = { 0.0, 0.0, 0.0 };
        if (!a.valid || !SatTrackApplyAnchor(a, y1, out) || out[2] != 0.0 || fabs(out[1] - ty) > 1e-9)
            Fail("T41 locus round-off: Z = -1e-13 Y not accepted and clamped (valid %d, Z out %.3g)", (int)a.valid, out[2]);
        if (SatTrackApplyAnchor(a, y2, out))
            Fail("T41 locus round-off: Z = -1e-6 Y accepted");
        cases += 2;
        checks += cases;
    }

    printf("  %d saturation-tracking checks\n", checks);
}

// T42 - user patch set definition helpers (pure assertion, no golden file).
// CsvPatchCodesMatch decides whether re-opening a patch list may keep the
// readings of the set of that name: only when every row still drives the same
// code. CsvSetNameFromPath names the set from the file.
static void RunT42()
{
    printf("T42 user patch set definition helpers...\n");

    std::vector<CsvPatchRow> a(3);
    for (int i = 0; i < 3; i++)
    {
        a[i].patch = i + 1;
        a[i].r = 16 + i; a[i].g = 32 + i; a[i].b = 64 + i;
        a[i].name = "row";
    }
    std::vector<CsvPatchRow> b(a);
    if (!CsvPatchCodesMatch(a, b))
        Fail("T42 identical rows: not a match");
    b[1].name = "renamed";
    b[1].patch = 99;
    if (!CsvPatchCodesMatch(a, b))
        Fail("T42 a new label on the same codes: not a match");
    for (int c = 0; c < 3; c++)
    {
        std::vector<CsvPatchRow> d(a);
        (c == 0 ? d[2].r : c == 1 ? d[2].g : d[2].b) += 1;
        if (CsvPatchCodesMatch(a, d))
            Fail("T42 last row, channel %d one code off: reported a match", c);
    }
    std::vector<CsvPatchRow> shorter(a.begin(), a.begin() + 2);
    if (CsvPatchCodesMatch(a, shorter))
        Fail("T42 different row counts: reported a match");

    static const struct { const char * path; const char * name; } kNames[] =
    {
        { "C:\\lists\\ramp.csv",     "ramp" },
        { "C:\\lists\\ramp.CSV",     "ramp" },
        { "C:\\lists\\Ramp.Csv",     "Ramp" },
        { "ramp.csv",                    "ramp" },
        { "C:\\lists\\ramp.csv.bak", "ramp.csv.bak" },
        { "C:\\a.csv\\ramp",         "ramp" },
        { "C:\\lists\\ramp",         "ramp" },
    };
    for (size_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); i++)
    {
        std::string got = CsvSetNameFromPath(kNames[i].path);
        if (got != kNames[i].name)
            Fail("T42 name of %s: '%s', want '%s'", kNames[i].path, got.c_str(), kNames[i].name);
    }
}

//////////////////////////////////////////////////////////////////////////
// T44 - CGATS CTI3 (.ti3) export round trip.
// Writes synthetic tables with WriteTi3File (libHCFR/Ti3Export, the writer the
// app's Export > Measures to ti3 file uses) and reads them back through the
// in-tree CGATS reader (Tools/spectro/cgats.c, linked from the spectro library).
// Header keywords, table type, field names and types, and every number are
// compared. The library writes reals at 6 significant digits, so the exact
// cases use values that print exactly at that precision (dyadic fractions of
// at most 6 significant digits, white Y = 200 so the 100/Y_white scale is 0.5);
// one case states the 6-digit bound for values that do not.
//////////////////////////////////////////////////////////////////////////
namespace T44
{
    // white (absolute cd/m2) and three readings with a gap in SAMPLE_ID (slot 3, 4 skipped)
    static const double kWhite[3] = { 190.0, 200.0, 217.5 };
    static const int    kIds[3]   = { 1, 2, 5 };
    static const double kRgb[3][3] = { { 100.0, 100.0, 100.0 }, { 50.0, 25.0, 0.0 }, { 6.25, 12.5, 75.0 } };
    static const double kXyz[3][3] = { { 190.0, 200.0, 217.5 }, { 41.25, 30.5, 8.75 }, { 12.125, 9.5, 60.25 } };
    static const double kSpec[3][4] = { { 2.5, 4.0, 8.25, 1.125 }, { 0.5, 1.75, 3.0, 0.25 }, { 6.0, 0.125, 0.0, 9.5 } };

    static Ti3Table Make(bool withSpectra)
    {
        Ti3Table t;
        t.descriptor = "T44 synthetic set";
        t.originator = "ColorMathTest";
        for (int c = 0; c < 3; c++)
            t.whiteXYZ[c] = kWhite[c];
        t.specBands = 4;
        t.specStartNm = 380.0;
        t.specEndNm = 680.0;
        for (int r = 0; r < 3; r++)
        {
            Ti3Reading rd;
            rd.sampleId = kIds[r];
            for (int c = 0; c < 3; c++)
            {
                rd.rgb[c] = kRgb[r][c];
                rd.xyz[c] = kXyz[r][c];
            }
            if (withSpectra || r != 1)  // without spectra: the middle reading lacks one
                rd.spectrum.assign(kSpec[r], kSpec[r] + 4);
            t.readings.push_back(rd);
        }
        return t;
    }

    static std::string TempPath(const char* name)
    {
        char dir[MAX_PATH];
        DWORD n = GetTempPathA(MAX_PATH, dir);
        return std::string((n > 0 && n < MAX_PATH) ? dir : ".\\") + name;
    }

    static const char* Kw(cgats* p, const char* k)
    {
        int i = p->find_kword(p, 0, k);
        return (i >= 0) ? p->t[0].kdata[i] : NULL;
    }

    static void CheckKw(cgats* p, const char* tag, const char* k, const char* want)
    {
        const char* got = Kw(p, k);
        if (want == NULL)
        {
            if (got != NULL)
                Fail("T44 %s: keyword %s present ('%s'), want absent", tag, k, got);
        }
        else if (got == NULL || strcmp(got, want) != 0)
            Fail("T44 %s: keyword %s = '%s', want '%s'", tag, k, got ? got : "(absent)", want);
    }

    // Read path back; returns NULL (after a Fail) when the reader refuses it.
    static cgats* ReadBack(const char* tag, const std::string& path)
    {
        cgats* p = new_cgats();
        if (p == NULL)
        {
            Fail("T44 %s: new_cgats failed", tag);
            return NULL;
        }
        p->add_other(p, "CTI3");
        if (p->read_name(p, path.c_str()) < 0)
        {
            Fail("T44 %s: CGATS reader refused %s: %s", tag, path.c_str(), p->e.m);
            p->del(p);
            return NULL;
        }
        return p;
    }

    static void CheckRoundTrip(bool withSpectra)
    {
        const char* tag = withSpectra ? "spectral" : "no-spectra";
        Ti3Table t = Make(withSpectra);
        std::string path = TempPath(withSpectra ? "HCFR_T44_spectral.ti3" : "HCFR_T44_plain.ti3");
        std::string err;
        if (!WriteTi3File(path.c_str(), t, err))
        {
            Fail("T44 %s: WriteTi3File failed: %s", tag, err.c_str());
            return;
        }
        cgats* p = ReadBack(tag, path);
        if (p == NULL)
            return;

        if (p->ntables != 1)
            Fail("T44 %s: %d tables, want 1", tag, p->ntables);
        if (p->t[0].tt != tt_other || p->t[0].oi < 0 || p->t[0].oi >= p->nothers
         || strcmp(p->others[p->t[0].oi], "CTI3") != 0)
            Fail("T44 %s: table type is not CTI3", tag);

        CheckKw(p, tag, "DESCRIPTOR", "T44 synthetic set");
        CheckKw(p, tag, "ORIGINATOR", "ColorMathTest");
        CheckKw(p, tag, "DEVICE_CLASS", "DISPLAY");
        CheckKw(p, tag, "COLOR_REP", "RGB_XYZ");
        CheckKw(p, tag, "NORMALIZED_TO_Y_100", "YES");
        CheckKw(p, tag, "LUMINANCE_XYZ_CDM2", "190.000000 200.000000 217.500000");
        CheckKw(p, tag, "INSTRUMENT_TYPE_SPECTRAL", withSpectra ? "YES" : "NO");
        CheckKw(p, tag, "SPECTRAL_BANDS", withSpectra ? "4" : NULL);
        CheckKw(p, tag, "SPECTRAL_START_NM", withSpectra ? "380.000000" : NULL);
        CheckKw(p, tag, "SPECTRAL_END_NM", withSpectra ? "680.000000" : NULL);
        if (Kw(p, "CREATED") == NULL)
            Fail("T44 %s: no CREATED keyword", tag);
        // the luminance keyword parses back to the absolute white exactly
        const char* lum = Kw(p, "LUMINANCE_XYZ_CDM2");
        double lx = 0, ly = 0, lz = 0;
        if (lum == NULL || sscanf(lum, "%lf %lf %lf", &lx, &ly, &lz) != 3
         || lx != kWhite[0] || ly != kWhite[1] || lz != kWhite[2])
            Fail("T44 %s: LUMINANCE_XYZ_CDM2 does not parse back to the white", tag);

        static const char* kNames[11] = { "SAMPLE_ID", "RGB_R", "RGB_G", "RGB_B", "XYZ_X", "XYZ_Y", "XYZ_Z",
                                          "SPEC_380", "SPEC_480", "SPEC_580", "SPEC_680" };
        const int nf = withSpectra ? 11 : 7;
        if (p->t[0].nfields != nf)
            Fail("T44 %s: %d fields, want %d", tag, p->t[0].nfields, nf);
        else
            for (int f = 0; f < nf; f++)
            {
                if (strcmp(p->t[0].fsym[f], kNames[f]) != 0)
                    Fail("T44 %s: field %d is %s, want %s", tag, f, p->t[0].fsym[f], kNames[f]);
                data_type want = (f == 0) ? nqcs_t : r_t;
                if (p->t[0].ftype[f] != want)
                    Fail("T44 %s: field %s has type %d, want %d", tag, kNames[f], (int)p->t[0].ftype[f], (int)want);
            }

        if (p->t[0].nsets != 3)
            Fail("T44 %s: %d sets, want 3", tag, p->t[0].nsets);
        else if (p->t[0].nfields == nf)
        {
            const double scale = 100.0 / kWhite[1];
            for (int r = 0; r < 3; r++)
            {
                char id[16];
                sprintf(id, "%d", kIds[r]);
                if (p->t[0].ftype[0] == nqcs_t && strcmp((char*)p->t[0].fdata[r][0], id) != 0)
                    Fail("T44 %s: set %d SAMPLE_ID '%s', want '%s'", tag, r, (char*)p->t[0].fdata[r][0], id);
                for (int f = 1; f < nf; f++)
                {
                    if (p->t[0].ftype[f] != r_t)
                        continue;
                    double got = *(double*)p->t[0].fdata[r][f];
                    double want = (f <= 3) ? kRgb[r][f - 1]
                                : (f <= 6) ? kXyz[r][f - 4] * scale
                                :            kSpec[r][f - 7] * scale;
                    if (got != want)  // exact: every value prints exactly at 6 significant digits
                        Fail("T44 %s: set %d %s = %.17g, want %.17g", tag, r, kNames[f], got, want);
                }
            }
        }
        p->del(p);
        remove(path.c_str());
    }

    // Values that do not print exactly come back within the library's
    // 6-significant-digit rounding: |back - v| <= 5e-6 * |v|.
    static void CheckPrecisionBound()
    {
        Ti3Table t;
        t.whiteXYZ[0] = 87.123456; t.whiteXYZ[1] = 93.7; t.whiteXYZ[2] = 101.987654;
        Ti3Reading rd;
        rd.sampleId = 7;
        rd.rgb[0] = 100.0 / 3.0; rd.rgb[1] = 512.0 * 100.0 / 1023.0; rd.rgb[2] = 0.0123456789;
        rd.xyz[0] = 12.3456789; rd.xyz[1] = 0.0987654321; rd.xyz[2] = 87.654321;
        t.readings.push_back(rd);
        std::string path = TempPath("HCFR_T44_precision.ti3"), err;
        if (!WriteTi3File(path.c_str(), t, err))
        {
            Fail("T44 precision: WriteTi3File failed: %s", err.c_str());
            return;
        }
        cgats* p = ReadBack("precision", path);
        if (p == NULL)
            return;
        if (p->t[0].nsets != 1 || p->t[0].nfields != 7)
            Fail("T44 precision: %d sets x %d fields, want 1 x 7", p->t[0].nsets, p->t[0].nfields);
        else
            for (int f = 1; f < 7; f++)
            {
                double want = (f <= 3) ? rd.rgb[f - 1] : rd.xyz[f - 4] * (100.0 / t.whiteXYZ[1]);
                double got = (p->t[0].ftype[f] == r_t) ? *(double*)p->t[0].fdata[0][f] : -1.0;
                if (fabs(got - want) > 5e-6 * fabs(want))
                    Fail("T44 precision: field %d = %.17g, want %.17g within 5e-6 relative", f, got, want);
            }
        p->del(p);
        remove(path.c_str());
    }

    static void CheckRefusals()
    {
        std::string err;
        Ti3Table t = Make(true);
        t.whiteXYZ[1] = 0.0;
        if (WriteTi3File(TempPath("HCFR_T44_refused.ti3").c_str(), t, err) || err.empty())
            Fail("T44 white Y = 0: written, want refused with a message");
        t = Make(true);
        t.readings.clear();
        if (WriteTi3File(TempPath("HCFR_T44_refused.ti3").c_str(), t, err) || err.empty())
            Fail("T44 no readings: written, want refused with a message");
        t = Make(true);
        if (WriteTi3File(TempPath("HCFR_T44_no_such_dir\\x.ti3").c_str(), t, err) || err.empty())
            Fail("T44 unwritable path: reported success, want the library's error");
        remove(TempPath("HCFR_T44_refused.ti3").c_str());

        // spectral layout rules: whole-nm bands only, every reading on the layout
        t = Make(true);
        if (!Ti3HasSpectralColumns(t))
            Fail("T44 380-680 nm, 4 bands, all readings: no spectral columns");
        t.specEndNm = 685.0;   // 101.667 nm steps
        if (Ti3HasSpectralColumns(t))
            Fail("T44 fractional-nm bands: spectral columns, want none");
        t = Make(true);
        t.readings[2].spectrum.pop_back();
        if (Ti3HasSpectralColumns(t))
            Fail("T44 one spectrum short a band: spectral columns, want none");
        if (Ti3SpectralFieldName(Make(true), 0) != "SPEC_380" || Ti3SpectralFieldName(Make(true), 3) != "SPEC_680")
            Fail("T44 spectral field names");
        const double w[3] = { 95.0471, 100.0, 108.883 };
        if (Ti3LuminanceKeyword(w) != "95.047100 100.000000 108.883000")
            Fail("T44 LUMINANCE_XYZ_CDM2 format: '%s'", Ti3LuminanceKeyword(w).c_str());
    }
}

static void RunT44()
{
    printf("T44 CGATS .ti3 export round trip...\n");
    T44::CheckRoundTrip(true);
    T44::CheckRoundTrip(false);
    T44::CheckPrecisionBound();
    T44::CheckRefusals();
}

//////////////////////////////////////////////////////////////////////////
// T46 - the per-reading wire-setup stamp (CColor trailer tag
// COLOR_WIRE_SETUP = 6, libHCFR/WireSetup.h) and the display record it is
// taken from. Pure assertion; no golden file. Every expectation is exact:
// the stamp is integers and a bool, so there is no tolerance anywhere.
//   (a) every field survives Serialize store -> load;
//   (b) a shorter value (an older writer) loads with the defaults after the
//       ints it holds, and a longer one (a newer writer) loads the nine it
//       knows; realDrive is true only for exactly 1;
//   (c) a reading without the entry loads as unknown (no stamp, defaults);
//   (d) the entry's bytes are pinned, and a load + re-save is byte-exact;
//   (e) copy, assignment and Clear keep the stamp deep and separate, and the
//       4.1 legacy store drops it;
//   (f) WireDisplayRecord: a stamp is real only for exactly the recorded
//       stimulus with nothing displayed since.
//////////////////////////////////////////////////////////////////////////
namespace T46Wire
{
    using T19Ext::Bytes;
    using T19Ext::Entry;

    static CColorWireSetup Sample()
    {
        CColorWireSetup s;
        s.realDrive = true;
        s.wireBits = 10;
        s.encodingRange = WIRE_RANGE_LIMITED;
        s.deviceRange = WIRE_RANGE_FULL;
        s.generatorId = WIRE_GENERATOR_GDI;
        s.outputMode = 6;
        s.wireCode[0] = 64;
        s.wireCode[1] = 502;
        s.wireCode[2] = 940;
        return s;
    }

    static void Describe(char* buf, size_t n, const CColorWireSetup& s)
    {
        _snprintf_s(buf, n, _TRUNCATE, "{%d, %d, %d, %d, %d, %d, %d/%d/%d}",
                    s.realDrive ? 1 : 0, s.wireBits, s.encodingRange, s.deviceRange,
                    s.generatorId, s.outputMode, s.wireCode[0], s.wireCode[1], s.wireCode[2]);
    }

    static void ExpectSetup(const char* what, const CColorWireSetup& got, const CColorWireSetup& want)
    {
        if (got != want)
        {
            char g[160], e[160];
            Describe(g, sizeof(g), got);
            Describe(e, sizeof(e), want);
            Fail("T46 %s: stamp %s, expected %s", what, g, e);
        }
    }

    // A 101 color, XYZ (0.25, 0.5, 0.75), whose trailer holds one tag-6 entry
    // made of `ints`, then `extraBytes` stray bytes.
    static Bytes ColorWithWireValue(const std::vector<int>& ints, int extraBytes)
    {
        Entry e;
        e.tag = (BYTE)ArchiveTag::COLOR_WIRE_SETUP;
        for (size_t i = 0; i < ints.size(); ++i)
            T19Ext::PutInt(e.value, ints[i]);
        for (int i = 0; i < extraBytes; ++i)
            e.value.push_back((unsigned char)(0xA0 + i));
        std::vector<Entry> entries(1, e);
        Bytes b;
        T19Ext::PutColor101(b, 0.25, 0.5, 0.75, entries);
        return b;
    }

    static bool LoadOne(const char* what, const Bytes& b, CColor& out)
    {
        CException* e = T19Ext::Load(b, &out, 1);
        if (e)
        {
            int cause = -1;
            if (e->IsKindOf(RUNTIME_CLASS(CArchiveException)))
                cause = ((CArchiveException*)e)->m_cause;
            Fail("T46 %s: load threw %s (archive cause %d)", what,
                 e->GetRuntimeClass()->m_lpszClassName, cause);
            e->Delete();
            return false;
        }
        return true;
    }

    // What a generator records: Sample()'s setup with all three codes = code.
    static void Display(double r, double g, double b, int code, unsigned long* pSerial)
    {
        const double stim[3] = { r, g, b };
        CColorWireSetup s = Sample();
        s.realDrive = false;
        s.wireCode[0] = s.wireCode[1] = s.wireCode[2] = code;
        WireDisplayRecord::Record(stim, s);
        if (pSerial)
            WireDisplayRecord::StampFor(stim, pSerial);
    }
}

static void RunT46()
{
    printf("T46 per-reading wire-setup stamp (tag 6)...\n");
    using namespace T46Wire;
    const CColorWireSetup kDefault;
    const CColorWireSetup kSample = Sample();

    // the defaults the reader fills in, as ArchiveTags.h states them
    if (kDefault.realDrive || kDefault.wireBits != 0 || kDefault.encodingRange != -1
        || kDefault.deviceRange != -1 || kDefault.generatorId != 0 || kDefault.outputMode != -1
        || kDefault.wireCode[0] != -1 || kDefault.wireCode[1] != -1 || kDefault.wireCode[2] != -1)
        Fail("T46 defaults: not (false, 0, -1, -1, 0, -1, -1, -1, -1)");

    // (a) round trip of every field, with realDrive true and false
    for (int k = 0; k < 2; ++k)
    {
        CColor c(0.25, 0.5, 0.75);
        CColorWireSetup s = kSample;
        if (k == 1)
        {
            s.realDrive = false;
            s.wireBits = 8;
            s.encodingRange = WIRE_RANGE_FULL;
            s.deviceRange = WIRE_RANGE_UNKNOWN;
            s.outputMode = 0;
            s.wireCode[0] = 0; s.wireCode[1] = 128; s.wireCode[2] = 255;
        }
        c.SetWireSetup(s);
        Bytes b = T19Ext::Store(c);
        CColor back;
        if (LoadOne("(a) round trip", b, back))
        {
            if (!back.HasWireSetup())
                Fail("T46 (a) round trip %d: no stamp after load", k);
            ExpectSetup(k ? "(a) round trip, realDrive false" : "(a) round trip, realDrive true",
                        back.GetWireSetup(), s);
        }
    }

    // (b) shorter values: n ints, every n from 0 to 9; then longer ones
    {
        const int full[9] = { 1, 10, 1, 0, 1, 6, 64, 502, 940 };
        for (int n = 0; n <= 9; ++n)
        {
            std::vector<int> ints(full, full + n);
            CColor back;
            char what[64];
            _snprintf_s(what, sizeof(what), _TRUNCATE, "(b) a value of %d ints", n);
            if (!LoadOne(what, ColorWithWireValue(ints, 0), back))
                continue;
            if (!back.HasWireSetup())
                Fail("T46 %s: no stamp after load", what);
            CColorWireSetup want = kDefault;
            if (n > 0) want.realDrive = true;
            if (n > 1) want.wireBits = 10;
            if (n > 2) want.encodingRange = 1;
            if (n > 3) want.deviceRange = 0;
            if (n > 4) want.generatorId = 1;
            if (n > 5) want.outputMode = 6;
            if (n > 6) want.wireCode[0] = 64;
            if (n > 7) want.wireCode[1] = 502;
            if (n > 8) want.wireCode[2] = 940;
            ExpectSetup(what, back.GetWireSetup(), want);
        }
        // fields a newer writer appends are skipped; a partial int is not an int
        static const int kExtra[] = { 2, 4, 7 };
        for (int j = 0; j < 3; ++j)
        {
            std::vector<int> ints(full, full + 9);
            CColor back;
            char what[64];
            _snprintf_s(what, sizeof(what), _TRUNCATE, "(b) nine ints then %d more bytes", kExtra[j]);
            if (LoadOne(what, ColorWithWireValue(ints, kExtra[j]), back))
                ExpectSetup(what, back.GetWireSetup(), kSample);
        }
        {
            std::vector<int> ints(full, full + 3);
            CColor back;
            if (LoadOne("(b) three ints then 3 bytes", ColorWithWireValue(ints, 3), back))
            {
                CColorWireSetup want = kDefault;
                want.realDrive = true; want.wireBits = 10; want.encodingRange = 1;
                ExpectSetup("(b) three ints then 3 bytes", back.GetWireSetup(), want);
            }
        }
        static const int kNotOne[] = { 0, 2, -1, 0x7FFFFFFF };
        for (int j = 0; j < 4; ++j)
        {
            std::vector<int> ints(full, full + 9);
            ints[0] = kNotOne[j];
            CColor back;
            if (LoadOne("(b) realDrive not 1", ColorWithWireValue(ints, 0), back)
                && back.GetWireSetup().realDrive)
                Fail("T46 (b) a stored realDrive of %d read as true", kNotOne[j]);
        }
    }

    // (c) no stamp: a stored color without one, and a hand-built trailer
    {
        CColor c(0.25, 0.5, 0.75);
        c.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        CColor back;
        back.SetWireSetup(kSample);		// a load replaces it
        if (LoadOne("(c) stored without a stamp", T19Ext::Store(c), back))
        {
            if (back.HasWireSetup())
                Fail("T46 (c) stored without a stamp: the load kept a stamp");
            ExpectSetup("(c) stored without a stamp", back.GetWireSetup(), kDefault);
        }
        Bytes b;
        T19Ext::PutColor101(b, 0.25, 0.5, 0.75, std::vector<Entry>());
        CColor bare;
        if (LoadOne("(c) empty trailer", b, bare) && bare.HasWireSetup())
            Fail("T46 (c) empty trailer: a stamp appeared");
        CColor fresh;
        if (fresh.HasWireSetup())
            Fail("T46 (c) a new CColor carries a stamp");
    }

    // (d) the bytes: a color whose only optional field is the stamp stores
    // exactly version 101, XYZ, then one 41-byte entry (tag, cb = 36, 9 ints),
    // and a load + re-save gives the same bytes
    {
        CColor c(0.25, 0.5, 0.75);
        c.SetWireSetup(kSample);
        Bytes got = T19Ext::Store(c);
        const int ints[9] = { 1, 10, 1, 0, 1, 6, 64, 502, 940 };
        Bytes want = ColorWithWireValue(std::vector<int>(ints, ints + 9), 0);
        if (got != want)
            Fail("T46 (d) stored bytes: %u bytes, expected the %u-byte pinned layout",
                 (unsigned)got.size(), (unsigned)want.size());
        CColor back;
        if (LoadOne("(d) re-save", got, back) && T19Ext::Store(back) != got)
            Fail("T46 (d) load + re-save is not byte-exact");

        // with every other optional field present too
        CColor full(0.25, 0.5, 0.75);
        full.SetRawXYZValue(ColorXYZ(1.0, 2.0, 3.0));
        full.SetStimulusValue(ColorRGBDisplay(10.0, 20.0, 30.0));
        full.SetTimestamp(1789000000.5);
        CColorProvenance p;
        p.patchNumber = 3; p.sequenceIndex = 2; p.srcBits = 10; p.srcRange = 1;
        p.name = "gray 50"; p.role = PROVENANCE_ROLE_COLOR;
        full.SetProvenance(p);
        full.SetWireSetup(kSample);
        Bytes b1 = T19Ext::Store(full);
        CColor back2;
        if (LoadOne("(d) re-save with every field", b1, back2))
        {
            ExpectSetup("(d) re-save with every field", back2.GetWireSetup(), kSample);
            if (T19Ext::Store(back2) != b1)
                Fail("T46 (d) load + re-save with every field is not byte-exact");
        }
    }

    // (e) copies are deep; Clear and ClearSpectrumLux drop the stamp; the
    // legacy (4.1) store writes no trailer, so the stamp is dropped there
    {
        CColor a(0.25, 0.5, 0.75);
        a.SetWireSetup(kSample);
        CColor b(a);
        CColor c;
        c = a;
        a.ClearWireSetup();
        if (a.HasWireSetup())
            Fail("T46 (e) ClearWireSetup left a stamp");
        ExpectSetup("(e) copy constructor", b.GetWireSetup(), kSample);
        ExpectSetup("(e) assignment", c.GetWireSetup(), kSample);
        c = a;
        if (c.HasWireSetup())
            Fail("T46 (e) assigning a color without a stamp kept the old one");
        b.ClearSpectrumLux();
        if (b.HasWireSetup())
            Fail("T46 (e) ClearSpectrumLux left the stamp");

        CColor plain(0.25, 0.5, 0.75), stamped(0.25, 0.5, 0.75);
        stamped.SetWireSetup(kSample);
        Bytes lp, ls;
        {
            CColorLegacyStoreScope legacy;
            lp = T19Ext::Store(plain);
            ls = T19Ext::Store(stamped);
        }
        if (lp != ls)
            Fail("T46 (e) the legacy store wrote the stamp (%u bytes against %u)",
                 (unsigned)ls.size(), (unsigned)lp.size());
    }

    // (f) the display record
    {
        unsigned long serial = 0;
        const double gray[3] = { 50.0, 50.0, 50.0 };
        WireDisplayRecord::Invalidate();
        ExpectSetup("(f) no record", WireDisplayRecord::StampFor(gray, &serial), kDefault);

        Display(50.0, 50.0, 50.0, 128, NULL);
        CColorWireSetup want = kSample;
        want.wireCode[0] = want.wireCode[1] = want.wireCode[2] = 128;
        ExpectSetup("(f) recorded stimulus", WireDisplayRecord::StampFor(gray, &serial), want);
        if (!WireDisplayRecord::StillCurrent(serial))
            Fail("T46 (f) nothing displayed, yet the record is not current");

        // exactly this stimulus: one channel one ulp away is not it
        const double offByUlp[3] = { 50.0, 50.0, nextafter(50.0, 51.0) };
        ExpectSetup("(f) one ulp off", WireDisplayRecord::StampFor(offByUlp, NULL), kDefault);
        const double placeholder[3] = { 0.5, 0.5, 0.5 };
        ExpectSetup("(f) the 0.5% placeholder", WireDisplayRecord::StampFor(placeholder, NULL), kDefault);

        // a display during the read moves the serial, even back to the same patch
        WireDisplayRecord::StampFor(gray, &serial);
        Display(50.0, 50.0, 50.0, 128, NULL);
        if (WireDisplayRecord::StillCurrent(serial))
            Fail("T46 (f) a display during the read left the read's serial current");
        WireDisplayRecord::StampFor(gray, &serial);
        WireDisplayRecord::Invalidate();
        if (WireDisplayRecord::StillCurrent(serial))
            Fail("T46 (f) an invalidation during the read left the serial current");
        ExpectSetup("(f) after Invalidate", WireDisplayRecord::StampFor(gray, NULL), kDefault);

        // the surface check: the recorded codes on the recorded surface keep the
        // record, other codes there drop it, another surface is ignored
        Display(50.0, 50.0, 50.0, 128, &serial);
        const int same[3] = { 128, 128, 128 }, other[3] = { 127, 128, 128 };
        WireDisplayRecord::NoteSurfacePaint(6, same);
        if (!WireDisplayRecord::StillCurrent(serial) || !WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) a repaint with the recorded codes dropped the record");
        WireDisplayRecord::NoteSurfacePaint(5, other);
        if (!WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) a repaint of another surface dropped the record");
        WireDisplayRecord::NoteSurfacePaint(6, other);
        if (WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) a repaint with other codes on the recorded surface kept the record");

        // Intensity re-key: only from the displayed stimulus, and only when the
        // codes on the wire are the requested stimulus's own
        const double dimmed[3] = { 50.0, 50.0, nextafter(50.0, 49.0) };
        const int c128[3] = { 128, 128, 128 }, c127[3] = { 128, 128, 127 };
        Display(dimmed[0], dimmed[1], dimmed[2], 128, NULL);
        WireDisplayRecord::RekeyToRequested(gray, gray, c128);		// not the displayed stimulus
        if (WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) re-key from a stimulus that was not displayed");
        WireDisplayRecord::RekeyToRequested(dimmed, gray, c127);	// other codes
        if (WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) re-key with codes that differ");
        WireDisplayRecord::RekeyToRequested(dimmed, gray, c128);
        if (!WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) re-key with the requested stimulus's own codes did not take");
        if (WireDisplayRecord::StampFor(dimmed, NULL).realDrive)
            Fail("T46 (f) the re-keyed record still answers for the displayed stimulus");
        Display(dimmed[0], dimmed[1], dimmed[2], -1, NULL);			// codes unknown
        WireDisplayRecord::RekeyToRequested(dimmed, gray, c128);
        if (WireDisplayRecord::StampFor(gray, NULL).realDrive)
            Fail("T46 (f) re-key of a record without codes");

        // Peek, and a recorder's realDrive is never stored
        double seen[3];
        CColorWireSetup peeked;
        if (!WireDisplayRecord::Peek(seen, &peeked) || seen[2] != dimmed[2] || peeked.realDrive)
            Fail("T46 (f) Peek: not the current record, or realDrive stored as true");
        WireDisplayRecord::Invalidate();
        if (WireDisplayRecord::Peek(seen, &peeked))
            Fail("T46 (f) Peek found a record after Invalidate");
    }
}

// =============================================================================
// T48 - the near-black / near-white log charts in the camera-gamma modes
// (GammaOffsetType 2 and 3). The reference curve beside the points evaluates
// its level as ( V + o ) / ( 1 + o ); a point divides by the same level
// (PointGammaLevel, o from PointGammaEffectiveOffset). Every other mode has
// offset 0, where the level must be the point's proportion bit for bit on all
// four grids, so those charts draw exactly as before. Pure assertions.
// =============================================================================
static void RunT48()
{
    printf("T48 near-chart point level in the camera-gamma modes...\n");
    // the effective offset: the fit below mode 4, 0 at mode >= 4 and under sRGB
    for (int type = 0; type <= 7; ++type)
    {
        const double want = (type < 4) ? 0.099 : 0.0;
        if (PointGammaEffectiveOffset(type, false, 0.099) != want)
            Fail("T48 GammaOffsetType %d: effective offset %.17g, expected %.17g", type, PointGammaEffectiveOffset(type, false, 0.099), want);
        if (PointGammaEffectiveOffset(type, true, 0.055) != 0.0)
            Fail("T48 GammaOffsetType %d under sRGB: offset not 0", type);
    }
    // the level, bit for bit ( V + o ) / ( 1 + o ) written out here, on every
    // near-chart slot and gray ramp slot of the four grids, both roundings, at
    // o = 0 (modes 0/1/4+: the level is the proportion itself), 0.099 and 0.055
    {
        int bad = 0;
        const double offsets[3] = { 0.0, 0.099, 0.055 };
        for (int rd = 0; rd < 2; ++rd)
            for (int b = 0; b < 2; ++b)
                for (int g = 0; g < 2; ++g)
                    for (int k = 0; k < 3; ++k)
                    {
                        const double o = offsets[k];
                        for (int n = 0; n <= 101; ++n)
                        {
                            const double p = GrayLevelToGrayProp((double)n, rd != 0, b != 0, g != 0);
                            if (PointGammaLevel(p, o) != (p + o) / (1.0 + o)) ++bad;
                            if (o == 0.0 && PointGammaLevel(p, o) != p) ++bad;
                        }
                        for (int n = 0; n <= 20; ++n)
                        {
                            const double p = ArrayIndexToGrayLevel(n, 21, rd != 0, b != 0, g != 0) / 100.0;
                            if (PointGammaLevel(p, o) != (p + o) / (1.0 + o)) ++bad;
                            if (o == 0.0 && PointGammaLevel(p, o) != p) ++bad;
                        }
                    }
        if (bad)
            Fail("T48 %d levels are not ( V + o ) / ( 1 + o ) bit for bit", bad);
    }
    // A noise-free display tracking the camera-gamma target, built independently
    // of the code under test: Y / Y_white = pow ( ( V + 0.099 ) / 1.099, 2.22 ).
    // Its point, log ( Y / Y_white ) / log ( PointGammaLevel ( V, o ) ), sits on
    // the reference (2.22) within 1e-12 at every near-black level 1..99% of the
    // 8-bit full grid. Dividing by log ( V ), as before, put it well off.
    {
        const double gamma = 2.22;
        double worst = 0.0;
        for (int n = 1; n <= 99; ++n)
        {
            const double v = GrayLevelToGrayProp((double)n, false, false, false);
            const double yRel = pow((v + 0.099) / 1.099, gamma);
            const double pg = log(yRel) / log(PointGammaLevel(v, PointGammaEffectiveOffset(2, false, 0.099)));
            worst = (std::max)(worst, fabs(pg - gamma));
        }
        if (worst > 1e-12)
            Fail("T48 ideal camera-gamma display: off the reference by %.3g", worst);
        const double v = 13.0 / 255.0;		// 5.1%
        const double lvl = PointGammaLevel(v, 0.099);
        const double before = log(pow((v + 0.099) / 1.099, gamma)) / log(v);
        if (fabs(lvl * 100.0 - 13.65) > 0.01 || fabs(before - 1.485) > 0.002)
            Fail("T48 5.1%%: level %.4f%% (want 13.65), old point gamma %.4f (want 1.485)", lvl * 100.0, before);
    }
}

// =============================================================================
// T49 - PQ near-black / near-white log points in the reference's own
// definition (NearChartPointGamma): Y relative to the gray scale's 100% reading,
// V the level the point is drawn at, V_white = 1. Synthetic display: an ideal
// SMPTE ST 2084 EOTF clipping at 1000 cd/m2 (the gray scale's 100% reads 1000),
// 8-bit full, near white with clip column 76 (65..75%). The reference beside
// the points plots log ( L ( V ) / L_white ) / log ( V ). The views' choice of
// white and V_white (NearChartWhite and the series-top fallback in the near
// charts) has no oracle here; it is exercised on the bench only.
// =============================================================================
static double T49PQEotf(double e)
{
    // SMPTE ST 2084 EOTF, cd/m2
    const double m1 = 2610.0 / 16384.0, m2 = 2523.0 / 4096.0 * 128.0;
    const double c1 = 3424.0 / 4096.0, c2 = 2413.0 / 4096.0 * 32.0, c3 = 2392.0 / 4096.0 * 32.0;
    const double p = pow(e, 1.0 / m2);
    return 10000.0 * pow((std::max)(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);
}

static void RunT49()
{
    printf("T49 PQ near-chart log points on the reference's white and level...\n");
    const double peak = 1000.0;
    auto Y = [&](double v) { return (std::min)(T49PQEotf(v), peak); };
    auto V = [](int n) { return GrayLevelToGrayProp((double)n, false, false, false); };
    // near white, clip column 76, size 11: 65..75%
    const int clip = 76, size = 11;
    const double vTop = V(clip - 1), yTop = Y(vTop);
    for (int i = 0; i < size - 1; ++i)
    {
        const int n = clip - size + i;
        const double v = V(n), y = Y(v);
        const double ref = log(y / peak) / log(v);
        double pg = 0.0;
        if (!NearChartPointGamma(y, v, peak, 1.0, 0.0, &pg))
        {
            Fail("T49 near white %d%%: no point", n);
            continue;
        }
        if (fabs(pg - ref) > 1e-12)
            Fail("T49 near white %d%%: %.17g off the reference %.17g", n, pg, ref);
        // the series' top (at 75%) taken as the white at V_white = 1 sits
        // 0.07..0.09 low here (it reads less than the 100% white unless the
        // display clips at the top), and main's level counted back from 101
        // puts the point far off
        double pgTop = 0.0;
        NearChartPointGamma(y, v, yTop, 1.0, 0.0, &pgTop);
        const double pgMain = log(y / yTop) / log(V(i + 101 - size));
        if (n >= 71 && n <= 74 && !(ref - pgTop > 0.07 && ref - pgTop < 0.09))
            Fail("T49 near white %d%%: series-top white %.4f vs reference %.4f, expected 0.07..0.09 low", n, pgTop, ref);
        if (n >= 71 && n <= 74 && fabs(pgMain - ref) < 0.5)
            Fail("T49 near white %d%%: main's form %.4f unexpectedly near the reference %.4f", n, pgMain, ref);
    }
    // near black in PQ: the level drawn is 2k%; on the reference at every step
    for (int k = 1; k < 50; ++k)
    {
        const double v = V(2 * k), y = Y(v);
        double pg = 0.0;
        if (!NearChartPointGamma(y, v, peak, 1.0, 0.0, &pg) || fabs(pg - log(y / peak) / log(v)) > 1e-12)
            Fail("T49 near black %d%%: %.6f, reference %.6f", 2 * k, pg, log(y / peak) / log(v));
    }
    // a 100% point below the top (clip column 102) and V = 0: no point; no white: no point
    double pg = 0.0;
    if (NearChartPointGamma(500.0, 1.0, peak, 1.0, 0.0, &pg) || NearChartPointGamma(0.1, 0.0, peak, 1.0, 0.0, &pg)
        || NearChartPointGamma(500.0, 0.5, 0.0, 1.0, 0.0, &pg) || NearChartPointGamma(0.0, 0.5, peak, 1.0, 0.0, &pg))
        Fail("T49 a point at V = 1, V = 0, without a white or at Y = 0 was drawn");
    // a white standing in at its own level: Y and V normalized to the same reading
    if (!NearChartPointGamma(Y(0.3), 0.3, Y(0.6), 0.6, 0.0, &pg) || fabs(pg - log(Y(0.3) / Y(0.6)) / log(0.5)) > 1e-12)
        Fail("T49 white at its own level: %.17g", pg);
    // V_white outside ( 0, 1 ]: no point (V_white = 0 used to give a finite 0)
    if (NearChartPointGamma(Y(0.3), 0.3, Y(0.6), 0.0, 0.0, &pg) || NearChartPointGamma(Y(0.3), 0.3, Y(0.6), 1.0117647058823529, 0.0, &pg)
        || NearChartPointGamma(Y(0.3), 0.3, Y(0.6), -0.5, 0.0, &pg))
        Fail("T49 a white at level 0, 258/255 or below 0 was used");
    if (!NearChartPointGamma(Y(0.3), 0.3, peak, 1.0, 0.0, &pg))
        Fail("T49 a white at level 1 was refused");
}

// =============================================================================
// T43 - where an existing gray reading sits on a gray-level axis (libHCFR
// ReadingWireGrayProp / ReadingGrayProp and the GraySeries
// accessor core behind CMeasure::GetGrayReadingLevel / Prop). Pure assertions,
// no golden files. Every comparison is exact (==): the rule has no tolerance,
// and the fallback must be bit for bit the value the describing sites computed
// before the stamp existed.
// =============================================================================
namespace T43Drive
{
    // A reading of a gray stimulus `level` (%) with a wire stamp.
    static CColor Stamped(double level, bool realDrive, int bits, int range, int code,
                          int deviceRange = WIRE_RANGE_UNKNOWN)
    {
        CColor c(0.3, 0.4, 0.5);
        c.SetStimulusValue(ColorRGBDisplay(level));
        CColorWireSetup w;
        w.realDrive = realDrive;
        w.wireBits = bits;
        w.encodingRange = range;
        w.deviceRange = deviceRange;
        w.generatorId = WIRE_GENERATOR_GDI;
        w.outputMode = 0;
        w.wireCode[0] = w.wireCode[1] = w.wireCode[2] = code;
        c.SetWireSetup(w);
        return c;
    }

    static double Black(int bits, int range)
    {
        return range == WIRE_RANGE_LIMITED ? (bits == 10 ? 64.0 : 16.0) : 0.0;
    }
    static double Grid(int bits, int range)
    {
        return bits == 10 ? (range == WIRE_RANGE_LIMITED ? 876.0 : 1023.0)
                          : (range == WIRE_RANGE_LIMITED ? 219.0 : 255.0);
    }
    // The code a sweep sends for nominal level n on a grid (round to nearest).
    static int CodeFor(int n, int bits, int range)
    {
        return (int)(floor(n / 100.0 * Grid(bits, range) + 0.5) + Black(bits, range));
    }

    // r as the only reading of a near-white series whose one slot is nominal n
    // (clip column n + 1): GraySeriesLevel / Prop of index 0 is the accessor's
    // level for r, and GraySeriesSlotLevel the slot it falls back to.
    static GraySeriesView OneSlot(const CColor* r, int n, bool rd, bool b10, bool lim)
    {
        GraySeriesView v;
        v.series = GRAY_SERIES_NEAR_WHITE; v.readings = r; v.size = 1;
        v.nominalLevels = NULL; v.nominalCount = 0; v.nearWhiteClipCol = n + 1; v.pqNearBlack = false;
        v.bUseRoundDown = rd; v.b10bit = b10; v.is16_235 = lim;
        return v;
    }

    // Expect the reading at exactly `wantProp` (stamped drive taken) under the
    // current grid flags, whatever slot level the site passes.
    static void ExpectDrive(const char* what, const CColor& r, double slotLevel,
                            bool rd, bool b10, bool lim, double wantProp)
    {
        double p = -1.0;
        if (!ReadingWireGrayProp(r, &p))
            Fail("T43 %s: stamped drive not taken", what);
        else if (p != wantProp)
            Fail("T43 %s: drive %.17g, expected %.17g", what, p, wantProp);
        const double lvl = GraySeriesLevel(OneSlot(&r, 50, rd, b10, lim), 0);
        if (lvl != wantProp * 100.0)
            Fail("T43 %s: level %.17g, expected %.17g", what, lvl, wantProp * 100.0);
        const double prop = ReadingGrayProp(r, slotLevel, rd, b10, lim);
        if (prop != wantProp)
            Fail("T43 %s: prop %.17g, expected %.17g", what, prop, wantProp);
    }

    // Expect the fallback: the slot level and GrayLevelToGrayProp of it.
    static void ExpectFallback(const char* what, const CColor& r, double slotLevel,
                               bool rd, bool b10, bool lim)
    {
        double p = -1.0;
        if (ReadingWireGrayProp(r, &p))
            Fail("T43 %s: a drive (%.17g) was taken; expected the fallback", what, p);
        // the series accessor, with its one slot at the caller's nominal level,
        // must give back the caller's independently computed slotLevel
        const GraySeriesView one = OneSlot(&r, (int)floor(slotLevel + 0.5), rd, b10, lim);
        const double lvl = GraySeriesLevel(one, 0);
        if (lvl != slotLevel)
            Fail("T43 %s: level %.17g, expected the caller's slot %.17g", what, lvl, slotLevel);
        if (GraySeriesProp(one, 0) != GrayLevelToGrayProp(slotLevel, rd, b10, lim))
            Fail("T43 %s: series prop is not the caller's slot's", what);
        const double want = GrayLevelToGrayProp(slotLevel, rd, b10, lim);
        const double prop = ReadingGrayProp(r, slotLevel, rd, b10, lim);
        if (prop != want)
            Fail("T43 %s: prop %.17g, expected the slot's %.17g", what, prop, want);
    }
}

// T43 (nbw) - the near charts' white in the point's quantity (libHCFR
// NearChartWhite, near black's charts and near white's luma and lux traces).
// Luminance curve mode 1 shows a reading's lux when it carries one, its Y
// otherwise; main divided every near-black point by the gray top's
// GetLuxOrLumaValue, so a point read without the luxmeter (cd/m2) was divided
// by lux. The rule: a point in lux takes a white carrying lux, its lux; any
// other point takes the white's Y, whatever its lux status. Synthetic whites:
// Y 100 cd/m2 reading 300 lux (lux about 3x nits), near white's top Y 95 with
// or without 285 lux.
static void T43NearChartWhite()
{
    printf("T43 (nbw) near-chart white in the point's quantity...\n");
    CColor grayLux(95.0, 100.0, 108.0), grayNits(95.0, 100.0, 108.0);
    grayLux.SetLuxValue(300.0);
    CColor nwLux(90.0, 95.0, 103.0), nwNits(90.0, 95.0, 103.0);
    nwLux.SetLuxValue(285.0);
    CColor grayZero(0.0, 0.0, 0.0);
    struct Case { const char* what; int cs, mode; bool ptLux; const CColor* g; const CColor* nw; double want; bool fromGray; };
    const Case cases[] = {
        // the defect: mode 1, a point without lux, the gray top with lux -> its Y
        { "mode 1 luma trace, point nits, gray top lux -> its Y", 1, 1, false, &grayLux, &nwNits, 100.0, true },
        { "mode 1 luma trace, point nits, both whites lux -> gray top Y", 1, 1, false, &grayLux, &nwLux, 100.0, true },
        { "mode 1 luma trace, point lux, gray top lux", 1, 1, true, &grayLux, &nwNits, 300.0, true },
        { "mode 1 luma trace, point lux, gray top nits -> near white lux", 1, 1, true, &grayNits, &nwLux, 285.0, false },
        { "mode 1 luma trace, point lux, no lux white -> none", 1, 1, true, &grayNits, &nwNits, 0.0, false },
        { "mode 1 luma trace, point nits, gray top nits", 1, 1, false, &grayNits, &nwLux, 100.0, true },
        // R/G/B traces: the white's luma, whatever its lux (the deliberate luma normalization)
        { "mode 1 RGB trace, gray top lux -> its Y", 0, 1, false, &grayLux, &nwLux, 100.0, true },
        { "mode 1 RGB trace, point lux, gray top lux -> its Y", 0, 1, true, &grayLux, &nwLux, 100.0, true },
        // outside mode 1 every luma trace is Y on both sides: main's value
        { "mode 0 luma trace, gray top lux -> its Y", 1, 0, true, &grayLux, &nwLux, 100.0, true },
        { "mode 2 luma trace, gray top lux -> its Y", 1, 2, false, &grayLux, &nwLux, 100.0, true },
        { "mode 0 RGB trace", 0, 0, false, &grayNits, &nwNits, 100.0, true },
        // the lux trace: a white carrying lux (main: the gray top's lux, else near white's)
        { "lux trace, gray top lux", 2, 2, true, &grayLux, &nwLux, 300.0, true },
        { "lux trace, gray top nits -> near white lux", 2, 2, true, &grayNits, &nwLux, 285.0, false },
        { "lux trace, no lux white -> none", 2, 2, true, &grayNits, &nwNits, 0.0, false },
        // fallbacks
        { "no gray top -> near white", 1, 0, false, &noDataColor, &nwNits, 95.0, false },
        { "gray top Y 0 -> near white", 1, 0, false, &grayZero, &nwNits, 95.0, false },
        { "no white at all -> none", 1, 0, false, &noDataColor, &noDataColor, 0.0, false },
    };
    for (const Case& c : cases)
    {
        bool fromGray = !c.fromGray;
        const double w = NearChartWhite(c.cs, c.mode, c.ptLux, *c.g, *c.nw, &fromGray);
        if (w != c.want || fromGray != c.fromGray)
            Fail("T43 (nbw) %s: white %.17g (gray top %d), expected %.17g (gray top %d)", c.what, w, (int)fromGray, c.want, (int)c.fromGray);
    }
    // Every non-lux document, every curve mode, luma and RGB traces: main's
    // value bit for bit, the gray top's GetLuxOrLumaValue ( mode ) (= Y).
    for (int mode = 0; mode < 3; ++mode)
        for (int cs = 0; cs < 2; ++cs)
            if (NearChartWhite(cs, mode, false, grayNits, nwNits) != grayNits.GetLuxOrLumaValue(mode))
                Fail("T43 (nbw) non-lux document, mode %d, colorSpace %d: not main's white", mode, cs);
    // The shift the defect caused at 5%: a point at Y 5% of white, divided by
    // 300 lux instead of 100 cd/m2, plotted log(3)/-log(0.05) = 0.367 gamma higher.
    {
        const double y = 100.0 * pow(0.05, 2.2);
        const double right = log(y / NearChartWhite(1, 1, false, grayLux, nwNits)) / log(0.05);
        const double wrong = log(y / grayLux.GetLuxOrLumaValue(1)) / log(0.05);
        if (fabs(right - 2.2) > 1e-12 || fabs((wrong - right) - 0.36672) > 1e-4)
            Fail("T43 (nbw) 5%% shift: right %.6f wrong %.6f", right, wrong);
    }
}

static void RunT43()
{
    printf("T43 gray reading level: stamped drive or the slot (wire stamp)...\n");
    T43NearChartWhite();
    using namespace T43Drive;
    const int F = WIRE_RANGE_FULL, L = WIRE_RANGE_LIMITED;

    // (a) Dominic's case: near white 95..99% measured on an 8-bit FULL wire
    //     (codes 242/245/247/250/252) and viewed with LIMITED selected. Each
    //     reading sits at its own code/255, never at the limited grid's
    //     94.98/95.89/96.80/98.17/99.09%.
    {
        const int codes[5] = { 242, 245, 247, 250, 252 };
        const double shown[5] = { 94.90, 96.08, 96.86, 98.04, 98.82 };	// 2 decimals, as the brief states them
        for (int k = 0; k < 5; ++k)
        {
            const int n = 95 + k;
            if (CodeFor(n, 8, F) != codes[k])
                Fail("T43 (a) code for %d%% on 8-bit full: %d, expected %d", n, CodeFor(n, 8, F), codes[k]);
            const double stim = ArrayIndexToGrayLevel(n, 101, false, false, false);	// what the full-range sweep drove
            const CColor r = Stamped(stim, true, 8, F, codes[k]);
            const double slotLimited = ArrayIndexToGrayLevel(n, 101, false, false, true);
            char what[64];
            _snprintf_s(what, sizeof(what), _TRUNCATE, "(a) full 8-bit code %d viewed limited", codes[k]);
            ExpectDrive(what, r, slotLimited, false, false, true, codes[k] / 255.0);
            const double lvl = GraySeriesLevel(OneSlot(&r, n, false, false, true), 0);
            if (floor(lvl * 100.0 + 0.5) / 100.0 != shown[k])
                Fail("T43 %s: %.4f%% does not read %.2f%%", what, lvl, shown[k]);
            if (lvl == slotLimited)
                Fail("T43 %s: placed on the limited grid (%.4f%%)", what, slotLimited);
        }
    }

    // (b) the reverse: 8-bit LIMITED codes viewed with FULL selected, and the
    //     10-bit pairs both ways. Decoded on the stamp's own encoding.
    {
        struct Case { int bits, range; bool viewB10, viewLim; const char* name; };
        const Case cases[] = {
            {  8, L, false, false, "8-bit limited viewed full" },
            { 10, F, true,  true,  "10-bit full viewed limited" },
            { 10, L, true,  false, "10-bit limited viewed full" },
            {  8, F, true,  true,  "8-bit full viewed 10-bit limited" },
            { 10, L, false, false, "10-bit limited viewed 8-bit full" },
        };
        for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); ++c)
            for (int n = 95; n <= 99; ++n)
            {
                const Case& k = cases[c];
                const int code = CodeFor(n, k.bits, k.range);
                const CColor r = Stamped(ArrayIndexToGrayLevel(n, 101, false, k.bits == 10, k.range == L),
                                         true, k.bits, k.range, code);
                const double slot = ArrayIndexToGrayLevel(n, 101, false, k.viewB10, k.viewLim);
                const double want = (code - Black(k.bits, k.range)) / Grid(k.bits, k.range);
                char what[96];
                _snprintf_s(what, sizeof(what), _TRUNCATE, "(b) %s, %d%% code %d", k.name, n, code);
                ExpectDrive(what, r, slot, false, k.viewB10, k.viewLim, want);
            }
        // the limited reading named in Color.cpp's comment
        ExpectDrive("(b) limited code 224 viewed full", Stamped(208.0 / 219.0 * 100.0, true, 8, L, 224),
                    95.0, false, false, false, 208.0 / 219.0);
    }

    // (c) Kyle's limited setup: HCFR limited, TV limited, PGenerator output FULL.
    //     The stamp says encodingRange limited, deviceRange full; the level is
    //     decoded on encodingRange, (code - 16) / 219, never code / 255.
    {
        const CColor r = Stamped(208.0 / 219.0 * 100.0, true, 8, L, 224, F);
        ExpectDrive("(c) HCFR limited / PGen full, viewed limited", r, 95.0, false, false, true, 208.0 / 219.0);
        ExpectDrive("(c) HCFR limited / PGen full, viewed full", r, 95.0, false, false, false, 208.0 / 219.0);
        double p = 0.0;
        if (ReadingWireGrayProp(r, &p) && p == 224.0 / 255.0)
            Fail("T43 (c) decoded on deviceRange");
        const CColor r10 = Stamped(832.0 / 876.0 * 100.0, true, 10, L, 896, F);
        ExpectDrive("(c) 10-bit HCFR limited / PGen full", r10, 95.0, false, true, true, 832.0 / 876.0);
    }

    // (d) no stamp falls back: a bare reading, one with a stimulus but no
    //     stamp (a file written between the stimulus and the stamp), noDataColor.
    for (int lim = 0; lim < 2; ++lim)
        for (int b10 = 0; b10 < 2; ++b10)
        {
            const double slot = ArrayIndexToGrayLevel(30, 101, false, b10 != 0, lim != 0);
            CColor bare(0.3, 0.4, 0.5);
            ExpectFallback("(d) no stamp, no stimulus", bare, slot, false, b10 != 0, lim != 0);
            CColor stim(0.3, 0.4, 0.5);
            stim.SetStimulusValue(ColorRGBDisplay(31.0));
            ExpectFallback("(d) a stimulus, no stamp", stim, slot, false, b10 != 0, lim != 0);
            ExpectFallback("(d) noDataColor", noDataColor, slot, false, b10 != 0, lim != 0);
        }

    // (e) realDrive false falls back: the 0.5% and 50.196% (128/255)
    //     placeholders written into a 30% slot - as CSensor stamps them (the
    //     defaults) and with stale code fields beside realDrive false.
    {
        const double slot = ArrayIndexToGrayLevel(30, 101, false, false, true);
        CColor p05(0.3, 0.4, 0.5);
        p05.SetStimulusValue(ColorRGBDisplay(0.5));
        p05.SetWireSetup(CColorWireSetup());
        ExpectFallback("(e) 0.5% placeholder, default stamp", p05, slot, false, false, true);
        CColor p50(0.3, 0.4, 0.5);
        p50.SetStimulusValue(ColorRGBDisplay(128.0 / 255.0 * 100.0));
        p50.SetWireSetup(CColorWireSetup());
        ExpectFallback("(e) 50.196% placeholder, default stamp", p50, slot, false, false, true);
        ExpectFallback("(e) 50.196% realDrive false with codes",
                       Stamped(128.0 / 255.0 * 100.0, false, 8, F, 128), slot, false, false, true);
        ExpectFallback("(e) 0.5% realDrive false, no codes",
                       Stamped(0.5, false, 0, WIRE_RANGE_UNKNOWN, -1), slot, false, false, true);
    }

    // (f) a real drive with unequal channels is not a gray patch: falls back.
    {
        const double slot = ArrayIndexToGrayLevel(30, 101, false, false, false);
        CColor s(0.3, 0.4, 0.5);
        s.SetStimulusValue(ColorRGBDisplay(30.0, 30.0, 31.0));
        CColorWireSetup w;
        w.realDrive = true; w.wireBits = 8; w.encodingRange = F;
        w.wireCode[0] = w.wireCode[1] = w.wireCode[2] = 77;
        s.SetWireSetup(w);
        ExpectFallback("(f) unequal stimulus, equal codes", s, slot, false, false, false);

        CColor nocode(0.3, 0.4, 0.5);
        nocode.SetStimulusValue(ColorRGBDisplay(30.0, 31.0, 30.0));
        CColorWireSetup wn;
        wn.realDrive = true;
        nocode.SetWireSetup(wn);
        ExpectFallback("(f) unequal stimulus, no codes", nocode, slot, false, false, false);

        CColor c = Stamped(30.0, true, 8, F, 77);
        CColorWireSetup wc = c.GetWireSetup();
        wc.wireCode[2] = 78;
        c.SetWireSetup(wc);
        ExpectFallback("(f) equal stimulus, unequal codes", c, slot, false, false, false);
        wc.wireCode[2] = 77; wc.wireCode[1] = -1;
        c.SetWireSetup(wc);
        ExpectFallback("(f) codes partly unknown", c, slot, false, false, false);
    }

    // (g) a real drive without codes (madVR, Chromecast, overlay): the stimulus
    //     fraction itself. Codes that cannot be decoded: falls back.
    {
        CColor m(0.3, 0.4, 0.5);
        m.SetStimulusValue(ColorRGBDisplay(30.0));
        CColorWireSetup w;
        w.realDrive = true; w.outputMode = 2;
        m.SetWireSetup(w);
        ExpectDrive("(g) madVR, no codes", m, 29.0, false, false, true, 30.0 / 100.0);
        const double slot = ArrayIndexToGrayLevel(30, 101, false, false, false);
        ExpectFallback("(g) codes with unknown bits", Stamped(30.0, true, 0, F, 77), slot, false, false, false);
        ExpectFallback("(g) codes with unknown range", Stamped(30.0, true, 8, WIRE_RANGE_UNKNOWN, 77), slot, false, false, false);
        ExpectFallback("(g) codes with 12 bits", Stamped(30.0, true, 12, F, 1229), slot, false, false, false);
    }

    // (h) on the setup it was measured on, a stamped reading is described bit
    //     for bit as before: every nominal 0..100 on all four grids.
    {
        int bad = 0;
        for (int b = 0; b < 2; ++b)
            for (int g = 0; g < 2; ++g)
                for (int n = 0; n <= 100; ++n)
                {
                    const bool b10 = b != 0, lim = g != 0;
                    const int bits = b10 ? 10 : 8, range = lim ? L : F;
                    const double slot = ArrayIndexToGrayLevel(n, 101, false, b10, lim);
                    const CColor r = Stamped(slot, true, bits, range, CodeFor(n, bits, range));
                    if (GraySeriesLevel(OneSlot(&r, n, false, b10, lim), 0) != slot
                        || ReadingGrayProp(r, slot, false, b10, lim) != GrayLevelToGrayProp(slot, false, b10, lim))
                    {
                        if (bad++ < 5)
                            Fail("T43 (h) %d%% on %d-bit %s: not the grid's value bit for bit", n, bits, lim ? "limited" : "full");
                    }
                }
        if (bad > 5)
            Fail("T43 (h) %d mismatches in all", bad);
    }

    // (i) the two slot forms the sites used are one value: ArrayIndexToGrayLevel
    //     ( n, 101 ) == GrayLevelToGrayProp ( n ) * 100, every n, grid and
    //     rounding (the near-black/white charts used the second form).
    {
        int bad = 0;
        for (int rd = 0; rd < 2; ++rd)
            for (int b = 0; b < 2; ++b)
                for (int g = 0; g < 2; ++g)
                    for (int n = 0; n <= 101; ++n)
                        if (ArrayIndexToGrayLevel(n, 101, rd != 0, b != 0, g != 0)
                            != GrayLevelToGrayProp((double)n, rd != 0, b != 0, g != 0) * 100.)
                            ++bad;
        if (bad)
            Fail("T43 (i) %d slot levels differ between the two forms", bad);
    }

    // (j) the accessor core pairs slot i with reading i, and slot i is the
    //     sweep's level for that series.
    {
        // near white, 5 slots, clip column 99 (not 101), 8-bit full wire viewed
        // limited; reading 2 has no stamp, reading 3 a placeholder.
        CColor nw[5];
        const int clip = 99, size = 5;
        for (int i = 0; i < size; ++i)
        {
            const int n = clip - size + i;
            nw[i] = Stamped(ArrayIndexToGrayLevel(n, 101, false, false, false), true, 8, F, CodeFor(n, 8, F));
        }
        nw[2] = CColor(0.3, 0.4, 0.5);
        nw[3] = Stamped(0.5, false, 0, WIRE_RANGE_UNKNOWN, -1);
        GraySeriesView v;
        v.series = GRAY_SERIES_NEAR_WHITE; v.readings = nw; v.size = size;
        v.nominalLevels = NULL; v.nominalCount = 0; v.nearWhiteClipCol = clip; v.pqNearBlack = false;
        v.bUseRoundDown = false; v.b10bit = false; v.is16_235 = true;
        for (int i = 0; i < size; ++i)
        {
            const int n = clip - size + i;
            const double slot = ArrayIndexToGrayLevel(n, 101, false, false, true);
            if (GraySeriesSlotLevel(v, i) != slot)
                Fail("T43 (j) near white slot %d: %.17g, expected %d%% on the grid (%.17g)", i, GraySeriesSlotLevel(v, i), n, slot);
            const bool stamped = (i != 2 && i != 3);
            const double wantProp = stamped ? CodeFor(n, 8, F) / 255.0 : GrayLevelToGrayProp(slot, false, false, true);
            const double wantLvl = stamped ? CodeFor(n, 8, F) / 255.0 * 100.0 : slot;
            double p;
            if (GraySeriesDriveProp(v, i, &p) != stamped)
                Fail("T43 (j) near white %d: drive %s, expected %s", i, stamped ? "absent" : "taken", stamped ? "taken" : "absent");
            if (GraySeriesLevel(v, i) != wantLvl)
                Fail("T43 (j) near white %d: level %.17g, expected %.17g", i, GraySeriesLevel(v, i), wantLvl);
            if (GraySeriesProp(v, i) != wantProp)
                Fail("T43 (j) near white %d: prop %.17g, expected %.17g", i, GraySeriesProp(v, i), wantProp);
        }
        double p;
        if (GraySeriesDriveProp(v, -1, &p) || GraySeriesDriveProp(v, size, &p))
            Fail("T43 (j) a drive outside the series");

        // near black in PQ: slot i is 2i%, reading i its own drive.
        CColor nb[4];
        for (int i = 0; i < 4; ++i)
            nb[i] = Stamped(ArrayIndexToGrayLevel(2 * i, 101, false, true, false), true, 10, F, CodeFor(2 * i, 10, F));
        nb[1] = CColor(0.3, 0.4, 0.5);
        GraySeriesView b = v;
        b.series = GRAY_SERIES_NEAR_BLACK; b.readings = nb; b.size = 4; b.pqNearBlack = true;
        b.b10bit = true; b.is16_235 = true;
        for (int i = 0; i < 4; ++i)
        {
            const double slot = ArrayIndexToGrayLevel(2 * i, 101, false, true, true);
            if (GraySeriesSlotLevel(b, i) != slot)
                Fail("T43 (j) PQ near black slot %d: not %d%%", i, 2 * i);
            const double want = (i == 1) ? slot : CodeFor(2 * i, 10, F) / 1023.0 * 100.0;
            if (GraySeriesLevel(b, i) != want)
                Fail("T43 (j) PQ near black %d: level %.17g, expected %.17g", i, GraySeriesLevel(b, i), want);
        }
        b.pqNearBlack = false;
        if (GraySeriesSlotLevel(b, 3) != ArrayIndexToGrayLevel(3, 101, false, true, true))
            Fail("T43 (j) SDR near black slot 3: not 3%%");

        // grayscale with nominal levels per slot, and the even ramp without them.
        const double nominal[5] = { 0.0, 10.0, 30.0, 75.0, 100.0 };
        CColor gs[5];
        for (int i = 0; i < 5; ++i)
            gs[i] = CColor(0.3, 0.4, 0.5);
        gs[3] = Stamped(GrayLevelToGrayProp(75.0, false, false, false) * 100.0, true, 8, F, CodeFor(75, 8, F));
        GraySeriesView g = v;
        g.series = GRAY_SERIES_GRAYSCALE; g.readings = gs; g.size = 5;
        g.nominalLevels = nominal; g.nominalCount = 5; g.b10bit = false; g.is16_235 = true;
        for (int i = 0; i < 5; ++i)
        {
            const double slot = GrayLevelToGrayProp(nominal[i], false, false, true) * 100.0;
            if (GraySeriesSlotLevel(g, i) != slot || GrayScaleSlotLevel(i, 5, nominal, 5, false, false, true) != slot)
                Fail("T43 (j) grayscale slot %d: not the nominal %.0f%% on the grid", i, nominal[i]);
            const double want = (i == 3) ? CodeFor(75, 8, F) / 255.0 * 100.0 : slot;
            if (GraySeriesLevel(g, i) != want)
                Fail("T43 (j) grayscale %d: level %.17g, expected %.17g", i, GraySeriesLevel(g, i), want);
        }
        g.nominalCount = 4;		// a count mismatch: the even ramp, as GetGrayPercent
        for (int i = 0; i < 5; ++i)
            if (GraySeriesSlotLevel(g, i) != ArrayIndexToGrayLevel(i, 5, false, false, true))
                Fail("T43 (j) grayscale slot %d without nominal levels: not the even ramp", i);
        g.nominalLevels = NULL; g.nominalCount = 5;
        if (GraySeriesSlotLevel(g, 2) != ArrayIndexToGrayLevel(2, 5, false, false, true))
            Fail("T43 (j) grayscale slot 2 with no nominal array: not the even ramp");
    }
    // (k) The accessor's fallback for a reading with no stamped drive -
    //     GraySeriesProp, which the charts, UpdateGrid's dE references and
    //     GetItemText's reference-Y cells all use - and GraySeriesSlotProp are
    //     one value, quantized ONCE from the level the sweep drives: floor(v)/grid
    //     under round-down, floor(v + 0.5)/grid otherwise, v = the level on the
    //     grid. Every slot of near black (SDR and PQ), near white (clip 101 and
    //     76), the even gray ramp (2, 5, 11, 21 and 101 points) and a nominal-level
    //     gray scale, on all four grids, with and without round-down. Under
    //     round-to-nearest it is also bit for bit main's two-step value,
    //     GrayLevelToGrayProp ( GraySeriesSlotLevel ), so an unstamped document
    //     not using round-down draws exactly as before.
    {
        int bad = 0, badMain = 0, n = 0;
        CColor nb[51], nw[11], gs[101];
        const double nominal[7] = { 0.0, 5.0, 20.0, 48.0, 67.0, 96.0, 100.0 };
        for (int rd = 0; rd < 2; ++rd)
            for (int b = 0; b < 2; ++b)
                for (int g = 0; g < 2; ++g)
                {
                    const double grid = b ? (g ? 876.0 : 1023.0) : (g ? 219.0 : 255.0);
                    // the single-truncation expression, written out here
                    auto once = [&](double x) { return (rd ? floor(x) : floor(x + 0.5)) / grid; };
                    auto check = [&](const GraySeriesView& v, int i, double want) {
                        ++n;
                        const double p = GraySeriesProp(v, i), s = GraySeriesSlotProp(v, i);
                        if (p != want || s != want)
                        {
                            if (bad < 6)
                                Fail("T43 (k) series %d size %d slot %d rd %d grid %.0f: prop %.17g slot prop %.17g, want %.17g",
                                     (int)v.series, v.size, i, rd, grid, p, s, want);
                            ++bad;
                        }
                        if (!rd && p != GrayLevelToGrayProp(GraySeriesSlotLevel(v, i), false, b != 0, g != 0))
                            ++badMain;
                    };
                    for (int pq = 0; pq < 2; ++pq)
                    {
                        GraySeriesView vb = OneSlot(nb, 0, rd != 0, b != 0, g != 0);
                        vb.series = GRAY_SERIES_NEAR_BLACK; vb.size = 51; vb.pqNearBlack = (pq != 0);
                        for (int i = 0; i < 51; ++i)
                            check(vb, i, once((double)(i * (pq ? 2 : 1)) / 100.0 * grid));
                    }
                    const int clips[2] = { 101, 76 };
                    for (int c = 0; c < 2; ++c)
                    {
                        GraySeriesView vw = OneSlot(nw, 0, rd != 0, b != 0, g != 0);
                        vw.size = 11; vw.nearWhiteClipCol = clips[c];
                        for (int i = 0; i < 11; ++i)
                            check(vw, i, once((double)(i + clips[c] - 11) / 100.0 * grid));
                    }
                    const int sizes[5] = { 2, 5, 11, 21, 101 };
                    for (int k = 0; k < 5; ++k)
                    {
                        GraySeriesView vg = OneSlot(gs, 0, rd != 0, b != 0, g != 0);
                        vg.series = GRAY_SERIES_GRAYSCALE; vg.size = sizes[k];
                        for (int i = 0; i < sizes[k]; ++i)
                            check(vg, i, once((double)i / (double)(sizes[k] - 1) * grid));
                    }
                    GraySeriesView vn = OneSlot(gs, 0, rd != 0, b != 0, g != 0);
                    vn.series = GRAY_SERIES_GRAYSCALE; vn.size = 7; vn.nominalLevels = nominal; vn.nominalCount = 7;
                    for (int i = 0; i < 7; ++i)
                        check(vn, i, once(nominal[i] / 100.0 * grid));
                }
        if (bad)
            Fail("T43 (k) %d of %d unstamped slot props are not the single-truncation value", bad, n);
        if (badMain)
            Fail("T43 (k) %d round-to-nearest slot props differ from main's two-step value", badMain);
        // The case that moved: round-down, 219 grid, 5%. The disc shows code 10;
        // main's two truncations evaluated 9/219 (near black, a 21-point and a
        // nominal-5% gray scale alike).
        GraySeriesView vb = OneSlot(nb, 0, true, false, true);
        vb.series = GRAY_SERIES_NEAR_BLACK; vb.size = 51;
        GraySeriesView vg = vb;
        vg.series = GRAY_SERIES_GRAYSCALE; vg.readings = gs; vg.size = 21;
        GraySeriesView vn = vg;
        vn.size = 7; vn.nominalLevels = nominal; vn.nominalCount = 7;
        if (GraySeriesProp(vb, 5) != 10.0 / 219.0 || GraySeriesProp(vg, 1) != 10.0 / 219.0 || GraySeriesProp(vn, 1) != 10.0 / 219.0)
            Fail("T43 (k) round-down 5%% on 219: near black %.17g, ramp %.17g, nominal %.17g; want 10/219 each",
                 GraySeriesProp(vb, 5), GraySeriesProp(vg, 1), GraySeriesProp(vn, 1));
    }
}

//////////////////////////////////////////////////////////////////////////
// T45 - issue #256: order independence of the spectral-correction sync (pure
// assertion, no golden file).
//
// The property: what a session ends with - the readings, the record, the path, the
// raw-less state, what the driver applies - must not depend on whether the first
// Init of the session is a measurement's or the sensor sheet's. The
// CSensor/CArgyllSensor glue needs MFC and a meter, so the harness below is a model
// of it that calls the libHCFR rules the app calls (EffectiveSensorMatrix,
// ReadingsCarryUnrecordedDriverCorrection, EffectiveChangedWithoutWalk,
// SpectralRecordFromPathFile, SpectralRecordApplied, SpectralClearAllowed,
// PlainDisplayTypeEntry, RawlessReadingsState) in the app's order:
//   Init         - CArgyllSensor::Init: the start (connectAndStartMeter, which can
//                  fail and let go of the meter), then ApplyCorrectionStep: the Display Type lookup by
//                  text, the entry the driver is put on, the conversion for a meter
//                  whose matrices are not exposed, the path rule, the re-apply,
//                  SyncSpectralRecordFromMeter's branches (R5 included),
//                  EnforceRecordApplied, the booking outside the sheet.
//   Sheet        - CDataSetDoc::OnConfigureSensor: BeginConfigure (the
//                  measurement-start Init, before the page is filled; a failed one
//                  refuses the sheet), the walk baseline, the page's steps (Display
//                  Type, Spectral Type, Calibrate, Clear - enabled as the page last
//                  refreshed it), OK or Cancel, and the walk of the stored readings.
// Every scenario of the #256 reviews runs in three orders - measurement first,
// sheet first, and a Calibrate-then-Cancel sheet first - with OK, Cancel and Clear,
// and the orders must end identical. Each scenario also runs in main's order (no
// Init at BeginConfigure, nothing booked at a measurement, none of the rules), where
// the reviews say it differs or breaks an invariant: the harness asserts that it
// does, so it is shown to detect the defect. (a) is that table; (b)-(h) pin the
// rules as tables. Readings are column vectors (the correction acts first).
//////////////////////////////////////////////////////////////////////////
namespace T45Order
{
    static Matrix Vec(double x, double y, double z)
    {
        Matrix v(0.0, 3, 1);
        v(0,0) = x; v(1,0) = y; v(2,0) = z;
        return v;
    }

    static Matrix I3() { return Matrix::IdentityMatrix(3); }

    // A deterministic, diagonally dominant correction for (source, unit, observer):
    // what the driver's own fit gives for a ccss/ccmx entry or a browsed file on one
    // unit under one observer. Different arguments give different matrices.
    static Matrix CorrFor(const std::string& source, const std::string& unit, int observer)
    {
        const std::string key = source + "|" + unit + "|" + std::to_string(observer);
        unsigned long long h = Fnv1a64(key.data(), key.size());
        Matrix m = I3();
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
            {
                h = h * 6364136223846793005ULL + 1442695040888963407ULL;
                const double u = (double)((h >> 33) & 0xFFFF) / 65535.0 - 0.5;
                m(i,j) += ( i == j ? 0.08 : 0.03 ) * u;
            }
        return m;
    }

    static Matrix Fcmm()   { return T32Spectral::M3(0.98, 0.03, -0.01,  0.02, 1.01, 0.005,  -0.004, 0.012, 1.05); }
    static Matrix Native() { return Vec(41.2, 43.7, 47.9); }

    // hasBase: the driver finds the entry's base (deriveDisplayTypeCalibration
    // gets past its list checks).
    struct Entry { std::string text; bool corrected; bool hasBase; };
    // content "" = not on disk; parses false = read and hashed, but not a sample.
    struct DiskFile { std::string path; std::string content; bool parses; };

    // The meter and the disk.
    struct World
    {
        bool exposed;                   // canExposeCalibrationMatrices (the i1d3)
        bool holdsSamples;              // doesMeterSupportSpectralSamples (inst2_ccss)
        bool startFails;                // connectAndStartMeter fails (meter unplugged)
        int failObs;                    // ... fails for this Spectral Type only (-1 none)
        int throwEntry;                 // setDisplayType throws for this entry (-1 none):
                                        // the DTP94's set_disp_type is a device command
        bool wrapperDead;               // another document's failed start deleted the
                                        // shared wrapper's driver
        bool needsCalibration;          // a reading asks for a manual calibration
        bool calFails;                  // ... and the calibration always fails
        bool unplugInSheet;             // the meter is unplugged while the sheet is open
        bool calFailsOnce;              // the first calibration fails, the next ones succeed
        bool wrapperDeadInSheet;        // the shared driver is gone by the sheet's commit
                                        // (InitReporting's isMeterStillValid: SILENT)
        std::string serial;
        std::vector<Entry> list;
        std::vector<DiskFile> disk;
        World() : exposed(true), holdsSamples(true), startFails(false), failObs(-1), throwEntry(-1),
                  wrapperDead(false), needsCalibration(false), calFails(false), unplugInSheet(false), calFailsOnce(false),
                  wrapperDeadInSheet(false), serial("A") {}
        const DiskFile* File(const std::string& path) const
        {
            for (size_t i = 0; i < disk.size(); ++i)
                if (disk[i].path == path && !disk[i].content.empty())
                    return &disk[i];
            return NULL;
        }
        int Find(const std::string& text) const
        {
            for (size_t i = 0; i < list.size(); ++i)
                if (list[i].text == text)
                    return (int)i;
            return -1;
        }
        int Plain(int stored) const
        {
            std::vector<bool> corrected;
            for (size_t i = 0; i < list.size(); ++i)
                corrected.push_back(list[i].corrected);
            return PlainDisplayTypeEntry(stored, corrected);
        }
    };

    static unsigned long long HashOf(const std::string& content)
    {
        return Fnv1a64(content.data(), content.size());
    }

    // CSensor + CArgyllSensor correction state, the settings the page commits, and
    // the driver state that matters here.
    struct Sensor
    {
        int method, fitBasis;
        SpectralCorrectionRecord rec;
        Matrix matrix;
        std::string path;
        RawlessReadingsState rawless;
        int displayType, observer;          // members (committed settings)
        int driverObserver;                 // what the driver was last started with
        int driverEntry;                    // the list entry the driver is on (-1 none)
        int dtBaseFor;                      // m_dtBaseFor: the entry the last derive succeeded for
        std::string driverSample;           // what the driver applies itself ("" none)
        bool cacheValid; std::string cachePath, cacheContent;
        bool pathCheckedValid; std::string pathCheckedPath; unsigned long long pathCheckedHash;
        bool pathDropPending;
        bool entryMissing;                  // m_displayTypeRecordEntryMissing
        bool meterGone;                     // a failed Init set m_meter = 0
        bool inSheet;
        bool uiClear;                       // the Clear button as the page last refreshed it
        bool uiBrowse;                      // the Browse button as the page last refreshed it
        bool uiCalibrate;                   // the Calibrate button as the page last refreshed it
        bool hasRow;                        // the page built its spectral row (status, Browse, Clear)
        bool measureValid;                  // m_isMeasureValid: persists between readings
        SpectralCorrectionRecord recAtLoss; // the record when the meter was lost
        Sensor() : method(CALIB_HCFR_DEFAULT), fitBasis(FIT_BASIS_NATIVE), matrix(I3()), displayType(0),
                   observer(3), driverObserver(3), driverEntry(-1), dtBaseFor(-1), cacheValid(false), pathCheckedValid(false),
                   pathCheckedHash(0), pathDropPending(false), entryMissing(false), meterGone(false),
                   inSheet(false), uiClear(false), uiBrowse(false), uiCalibrate(false), hasRow(false), measureValid(true) {}
        Matrix Effective() const { return EffectiveSensorMatrix(method, fitBasis, rec, matrix); }
        bool UsesSpectral() const { return method == CALIB_SPECTRAL_SAMPLE; }
    };

    // One raw-less reading (no raw value: 4.2.2 and earlier, or edited) and,
    // optionally, one raw-carrying reading. unrecorded: the correction the readings
    // carry that no record describes (what the 4.2.2 driver applied).
    struct Doc
    {
        Sensor s;
        Matrix rawless;
        bool hasRaw;
        Matrix raw, rawValue;
        Matrix unrecorded;
        std::vector<int> clearAllowed;      // what the page's Clear did, each time it was pressed
        bool crashed;                       // main: a lost meter dereferenced, or a throw uncaught
        int messages, maxMessages;          // messages in the current user action, and the most
        bool refusedSilently;               // the sheet refused with no message
        bool silentClick;                   // an enabled button clicked, nothing done, nothing shown
        bool settingsDroppedSilently;       // settings confirmed with OK, not kept, not told
        bool loopedForever;                 // a reading that retried a failing calibration
        int iniObserver;                    // the INI's Spectral Type (new documents, a restart)
        int notices;                        // NOT_KEPT / REJECTED notices shown
        bool silentRevert;                  // a commit reverted settings and said nothing
        bool pageStale;                     // the page shows settings the sensor does not have
        bool calFailedOnce;
        bool calibrateEnabledWithoutMeter;  // the page's refresh left Calibrate on with no meter
        bool wrongNotice;                   // a notice that says what did not happen: "rejected"
                                            // for a meter that was unavailable (r8 SILENT), or
                                            // "could not be started" after it started
        Doc() : rawless(Native()), hasRaw(false), raw(Native()), rawValue(Native()), unrecorded(I3()),
                crashed(false), messages(0), maxMessages(0), refusedSilently(false), silentClick(false),
                settingsDroppedSilently(false), loopedForever(false), iniObserver(3),
                notices(0), silentRevert(false), pageStale(false), calFailedOnce(false), calibrateEnabledWithoutMeter(false), wrongNotice(false) {}
    };

    // The order a session runs in. Branch: the step at BeginConfigure on a started
    // driver (else owed to the first change in the sheet), the booking outside the
    // sheet, the rules (the path rule, SpectralRecordApplied, R5, the Clear rule, the
    // refresh after Calibrate). Main: none (origin/main before #256).
    struct Structure { bool presync, books, rules; const char* name; };
    static const Structure kBranch = { true,  true,  true,  "branch" };
    // MeasureColorInternal stops when Calibrate fails (r6#2).
    static const bool kStopOnFailedCalibration = true;
    // RefreshSpectralStatus sets Calibrate before its early return for a page with no
    // spectral row (r7#3).
    static const bool kCalibrateRefreshBeforeRow = true;
    // A failed reading says so: SetMeasureValidity(FALSE) (r7#1).
    static const bool kFailedReadingInvalid = true;
    // CommitPageSettings writes the INI only after the start succeeds and puts the
    // old settings back when it fails (r7#2).
    static const bool kIniAfterStart = true;
    // Each reading starts valid (MeasureColorInternal's SetMeasureValidity(TRUE)) (r8#2).
    static const bool kValidityReset = true;
    // Ignore after an invalid reading keeps the reading CSensor::MeasureColor clamped
    // to XYZ 1e-8, as on main (Kyle's round-9 ruling: the Ignore change is out of
    // #256; the failed-reading design is its own issue). The model states it; no
    // switch, because the branch does not change it.
    // A commit that reverts settings says so, and the page shows the sensor's settings
    // again (r8#3).
    static const bool kNoticeOnRevert = true;
    static const bool kResyncPage = true;
    // A commit whose Init found the meter already unavailable (INIT_FAILED_SILENT)
    // says the settings were not kept, not that the meter rejected them (r8, round 9).
    static const bool kSilentSaysNotKept = true;
    // (Round 9's "setting not applied" switch is gone with its string in round 10:
    // the DTP94's failing select shows the wrapper's own box before it throws, so
    // HCFR's text was never seen. The model counts that box as the one message.)
    // A commit that showed its revert notice returns INIT_FAILED_ANNOUNCED, a SILENT
    // Init included (round 10 #4).
    static const bool kRevertAnnounced = true;
    // The page's Calibrate that finds no meter (the shared driver gone outside the
    // sheet, by a DDE command's start) says so (round 10 #2).
    static const bool kCalibrateSaysUnavailable = true;
    // The continuous thread that stops on an invalid reading shows the sensor's
    // error string once (round 10 #5).
    static const bool kContinuousSaysWhy = true;
    static const Structure kMain   = { false, false, false, "main" };

    // CSensor::ClearSpectralCorrection
    static void ClearRecord(Sensor& s)
    {
        s.rec.Clear();
        if (s.UsesSpectral())
        {
            s.matrix = I3();
            s.method = CALIB_HCFR_DEFAULT;
            s.fitBasis = FIT_BASIS_NATIVE;
        }
    }

    // CArgyllSensor::ClearSpectralCorrection
    static void ClearArgyll(Sensor& s, const World& w)
    {
        if (!w.exposed)
            s.driverSample = ( s.driverEntry >= 0 && w.list[s.driverEntry].corrected )
                           ? "entry:" + w.list[s.driverEntry].text : "";
        s.path.clear();
        s.cacheValid = false;
        ClearRecord(s);
    }

    // DropPathNotRecordFile
    static void DropPath(Sensor& s, const World& w)
    {
        s.path.clear();
        s.cacheValid = false;
        s.pathCheckedValid = false;
        s.pathDropPending = true;
        if (!w.exposed)
            s.driverSample = ( s.driverEntry >= 0 && w.list[s.driverEntry].corrected )
                           ? "entry:" + w.list[s.driverEntry].text : "";
    }

    // KeepPathIfRecordFile
    static bool KeepPath(Sensor& s, const World& w, const Structure& st, bool hashed, unsigned long long hash)
    {
        if (!st.rules || SpectralRecordFromPathFile(s.rec, hashed, hash))
        {
            if (hashed)
            {
                s.pathCheckedPath = s.path;
                s.pathCheckedHash = hash;
                s.pathCheckedValid = true;
            }
            return true;
        }
        DropPath(s, w);
        return false;
    }

    // MakeFileRecord's identity fields
    static SpectralCorrectionRecord FileRecord(const Sensor& s, const World& w, const std::string& content)
    {
        SpectralCorrectionRecord r;
        r.source = SPECTRAL_SOURCE_FILE;
        r.description = content;
        r.fileHash = HashOf(content);
        r.observer = s.driverObserver;
        r.meterSerial = w.serial;
        return r;
    }

    // SyncSpectralRecordFromMeter (the R3 question answered OK).
    static void Sync(Sensor& s, const World& w, const Structure& st, bool dtChanged)
    {
        if (!w.exposed || s.entryMissing)
            return;
        const int obs = s.driverObserver;
        const Entry& e = w.list[s.displayType];
        if (e.corrected)
        {
            if (s.rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE && s.rec.description == e.text
             && s.rec.meterSerial == w.serial && s.rec.observer == obs && s.dtBaseFor == s.displayType)
            {
                s.driverEntry = w.Plain(-1);                // DisplayTypeRecordIsCurrent: the base
                return;
            }
            if (!e.hasBase)
            {
                // The derive stops before its list checks. R5 (rules): the driver is
                // put on a plain entry; main left it on the corrected entry.
                if (st.rules)
                    s.driverEntry = w.Plain(s.displayType);
                if (s.rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE && s.rec.description != e.text)
                    ClearRecord(s);
                return;
            }
            s.driverEntry = w.Plain(-1);                    // the derive leaves the base selected
            s.dtBaseFor = s.displayType;
            SpectralCorrectionRecord r;
            r.source = SPECTRAL_SOURCE_DISPLAY_TYPE;
            r.description = e.text;
            r.observer = obs;
            r.meterSerial = w.serial;
            r.correction = CorrFor("entry:" + e.text, w.serial, obs);
            r.basis = FIT_BASIS_NATIVE;
            if (r != s.rec)
            {
                const bool noFit = ( s.method == CALIB_HCFR_DEFAULT && s.matrix.IsIdentity() );
                bool makeMethod = noFit;
                if (!s.UsesSpectral() && dtChanged)
                    makeMethod = true;
                s.rec = r;
                if (s.UsesSpectral() || makeMethod)
                {
                    s.matrix = r.correction;
                    s.method = CALIB_SPECTRAL_SAMPLE;
                    s.fitBasis = FIT_BASIS_NATIVE;
                }
            }
            return;
        }
        if (s.rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE)
        {
            if (dtChanged)
                ClearRecord(s);
            else if (s.path.empty())
                return;
        }
        if (s.path.empty())
            return;
        const bool fileRecord = ( s.rec.source == SPECTRAL_SOURCE_FILE );
        if (fileRecord && s.rec.meterSerial == w.serial && s.rec.observer == obs)
            return;
        const DiskFile* f = w.File(s.path);
        const bool hashed = ( f != NULL );
        if (!KeepPath(s, w, st, hashed, hashed ? HashOf(f->content) : 0))
            return;
        if (!hashed || !f->parses)
            return;
        SpectralCorrectionRecord r = FileRecord(s, w, f->content);
        r.correction = CorrFor("file:" + f->content, w.serial, obs);
        r.basis = FIT_BASIS_NATIVE;
        const bool noFit = ( s.method == CALIB_HCFR_DEFAULT && s.matrix.IsIdentity() );
        s.rec = r;
        if (s.UsesSpectral() || ( !fileRecord && noFit ))
        {
            s.matrix = r.correction;
            s.method = CALIB_SPECTRAL_SAMPLE;
            s.fitBasis = FIT_BASIS_NATIVE;
        }
    }

    // ReapplyPathSample (also CancelConfigure's way back to the snapshot's path)
    static void Reapply(Sensor& s, const World& w, const Structure& st)
    {
        if (!w.holdsSamples)
            return;                                         // the re-apply warning; nothing loaded
        bool ok = s.cacheValid && s.cachePath == s.path;
        bool dropped = false;
        if (!ok)
        {
            const DiskFile* f = w.File(s.path);
            const bool hashed = ( f != NULL );
            if (!KeepPath(s, w, st, hashed, hashed ? HashOf(f->content) : 0))
                dropped = true;
            else if (hashed && f->parses)
            {
                s.cacheContent = f->content;
                s.cachePath = s.path;
                s.cacheValid = true;
                ok = true;
            }
        }
        if (ok)
            s.driverSample = s.cacheContent;
        if (!dropped && ok && s.rec.source != SPECTRAL_SOURCE_FILE)
        {
            SpectralCorrectionRecord r = FileRecord(s, w, s.cacheContent);
            r.basis = FIT_BASIS_DRIVER_CORRECTED;
            s.rec = r;
            if (s.method == CALIB_HCFR_DEFAULT && s.matrix.IsIdentity())
            {
                s.method = CALIB_SPECTRAL_SAMPLE;
                s.fitBasis = r.basis;
            }
        }
    }

    // EnforceRecordApplied
    static void Enforce(Sensor& s, const World& w, const Structure& st, bool driverAppliedRecord)
    {
        s.pathDropPending = false;
        if (!st.rules)
            return;
        std::string entry;
        if (!w.exposed && s.displayType >= 0 && w.list[s.displayType].corrected)
            entry = w.list[s.displayType].text;
        if (SpectralRecordApplied(s.rec, w.exposed, w.holdsSamples, !s.path.empty(), entry))
            return;
        const bool wasMethod = s.UsesSpectral();
        ClearRecord(s);
        if (driverAppliedRecord && wasMethod)
            s.fitBasis = FIT_BASIS_DRIVER_CORRECTED;
    }

    // CArgyllSensor::ApplyCorrectionStep
    static bool Step(Doc& d, const World& w, const Structure& st, bool dtChanged)
    {
        Sensor& s = d.s;
        const Matrix before = s.Effective();
        const bool through = ReadingsCarryUnrecordedDriverCorrection(s.rec, s.fitBasis);
        const bool driverAppliedRecord = s.rec.IsPresent() && s.rec.basis != FIT_BASIS_NATIVE;
        // The Display Type record anchored to its entry's text (exposed meter).
        s.entryMissing = false;
        int plain = -1;
        if (w.exposed && s.rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE && !dtChanged
         && w.list[s.displayType].text != s.rec.description)
        {
            const int ix = w.Find(s.rec.description);
            if (ix >= 0)
            {
                s.displayType = ix;
                s.dtBaseFor = -1;
            }
            else
            {
                s.entryMissing = true;
                plain = w.Plain(s.displayType);
                if (plain >= 0)
                    s.displayType = plain;
            }
        }
        // The entry the driver is put on (setDisplayType). It throws for the entry the
        // device rejects: the step stops here, after the repair and the lookup.
        if (( s.entryMissing ? plain : s.displayType ) == w.throwEntry)
            return false;
        s.driverEntry = s.entryMissing ? plain : s.displayType;
        if (!w.exposed)
            s.driverSample = w.list[s.displayType].corrected ? "entry:" + w.list[s.displayType].text : "";
        // The conversion for a meter whose matrices are not exposed.
        if (!w.exposed && s.rec.IsPresent() && s.rec.basis == FIT_BASIS_NATIVE)
        {
            s.rec.correction = I3();
            s.rec.basis = FIT_BASIS_DRIVER_CORRECTED;
            if (s.UsesSpectral())
            {
                s.matrix = I3();
                s.fitBasis = FIT_BASIS_DRIVER_CORRECTED;
            }
        }
        // CheckPathAgainstRecord
        if (st.rules && !s.path.empty() && s.rec.source == SPECTRAL_SOURCE_FILE && s.rec.fileHash != 0
         && !( s.pathCheckedValid && s.pathCheckedPath == s.path && s.pathCheckedHash == s.rec.fileHash ))
        {
            const DiskFile* f = w.File(s.path);
            KeepPath(s, w, st, f != NULL, f ? HashOf(f->content) : 0);
        }
        if (!s.path.empty() && !w.exposed)
            Reapply(s, w, st);
        Sync(s, w, st, dtChanged);
        Enforce(s, w, st, driverAppliedRecord);
        if (st.books && !s.inSheet)
            EffectiveChangedWithoutWalk(s.rawless, before, s.Effective(), through);
        return true;
    }

    static void Message(Doc& d)
    {
        ++d.messages;
        if (d.messages > d.maxMessages)
            d.maxMessages = d.messages;
    }

    // CArgyllSensor::Init: the start, then the step.
    // Main: no NULL guard, no isMeterStillValid, no catch - a lost meter or a throw
    // ends in a crash.
    // CArgyllSensor::InitReporting
    enum InitResult { INIT_OK, INIT_FAILED_ANNOUNCED, INIT_FAILED_SILENT };
    static int InitR(Doc& d, const World& w, const Structure& st, bool dtChanged)
    {
        Sensor& s = d.s;
        if (s.meterGone || w.wrapperDead || ( w.wrapperDeadInSheet && s.inSheet ))
        {
            if (!st.rules)
                d.crashed = true;
            if (!s.meterGone)
                s.recAtLoss = s.rec;
            s.meterGone = true;                     // the NULL guard / isMeterStillValid
            return INIT_FAILED_SILENT;              // nothing shown
        }
        if (w.startFails || s.observer == w.failObs || ( w.unplugInSheet && s.inSheet ))
        {
            s.recAtLoss = s.rec;
            s.meterGone = true;                     // m_meter = 0 (the driver is deleted)
            s.driverSample.clear();
            Message(d);                             // the wrapper's box or HCFR's, once
            return INIT_FAILED_ANNOUNCED;
        }
        s.driverObserver = s.observer;
        if (!Step(d, w, st, dtChanged))
        {
            if (!st.rules)
                d.crashed = true;                   // the throw escapes the handler
            Message(d);                             // the wrapper's "Set display type error"
            return INIT_FAILED_ANNOUNCED;           // (errorBoxShown: HCFR adds nothing)
        }
        return INIT_OK;
    }
    static bool Init(Doc& d, const World& w, const Structure& st, bool dtChanged)
    {
        return InitR(d, w, st, dtChanged) == INIT_OK;
    }

    // CArgyllSensor::Calibrate: false when it did not calibrate. inSheet: from the
    // page's button (main: a throw there is uncaught); else from a measurement
    // (main: the throw ends the measurement). *unavailable: no meter and nothing
    // shown (INIT_FAILED_SILENT) - the caller says so.
    static bool Calibrate(Doc& d, const World& w, const Structure& st, bool fromPage, bool* unavailable = NULL)
    {
        Sensor& s = d.s;
        if (unavailable)
            *unavailable = false;
        if (st.rules && s.meterGone)
        {
            if (unavailable)
                *unavailable = true;
            return false;
        }
        const int init = InitR(d, w, st, false);
        if (init != INIT_OK)
        {
            if (!st.rules && !d.crashed)
                Message(d);                         // main: "Meter failed init check"
            if (st.rules && unavailable)
                *unavailable = ( init == INIT_FAILED_SILENT );
            return false;
        }
        if (w.calFails || ( w.calFailsOnce && !d.calFailedOnce ))
        {
            d.calFailedOnce = true;
            Message(d);                             // the wrapper's "Calibration Failed!"
            if (!st.rules && fromPage)
                d.crashed = true;                   // main: uncaught in the handler
            return false;
        }
        return true;
    }

    // The CSensor + CArgyllSensor snapshot, and CancelConfigure.
    struct Snap { Sensor s; };
    static void Cancel(Sensor& s, const World& w, const Structure& st, const Snap& snap, bool reapply)
    {
        bool restoreSample = false;
        if (s.path != snap.s.path)
        {
            if (snap.s.path.empty())
                s.driverSample.clear();
            s.path = snap.s.path;
            s.cacheValid = false;
            restoreSample = reapply && !s.path.empty() && !w.exposed;
        }
        s.displayType = snap.s.displayType;
        s.observer = snap.s.observer;
        s.method = snap.s.method;
        s.matrix = snap.s.matrix;
        s.rec = snap.s.rec;
        s.fitBasis = snap.s.fitBasis;
        if (restoreSample)
        {
            const bool driverAppliedRecord = s.rec.IsPresent() && s.rec.basis != FIT_BASIS_NATIVE;
            if (st.rules)
                Reapply(s, w, st);
            else
            {
                const DiskFile* f = w.File(s.path);
                if (f && f->parses)
                    s.driverSample = f->content;
            }
            Enforce(s, w, st, driverAppliedRecord);
        }
    }

    static bool CorrectionChanged(const Sensor& s, const Snap& snap)
    {
        return s.method != snap.s.method || s.matrix != snap.s.matrix || s.fitBasis != snap.s.fitBasis
            || s.rec != snap.s.rec || s.path != snap.s.path;
    }

    enum StepKind { SET_DT, SET_OBS, CALIBRATE, CLEAR, BROWSE };
    struct Step_ { StepKind kind; int value; };
    enum Outcome { OK, CANCEL };

    // SpectralClearAllowedOnPage; main: a FILE record or a stored path.
    static bool ClearAllowed(const Sensor& s, const World& w, const Structure& st)
    {
        if (!st.rules)
            return s.rec.source == SPECTRAL_SOURCE_FILE || !s.path.empty();
        const bool entrySelected = s.rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE
                                && w.list[s.displayType].corrected && w.list[s.displayType].text == s.rec.description;
        return SpectralClearAllowed(s.rec, !s.path.empty(), true, entrySelected);
    }

    // RefreshSpectralStatus
    static void Refresh(Sensor& s, const World& w, const Structure& st)
    {
        if (st.rules && kCalibrateRefreshBeforeRow)
            s.uiCalibrate = !s.meterGone;                   // HasMeter, every page
        if (!s.hasRow)
            return;                                         // no spectral row: nothing more
        if (st.rules && !kCalibrateRefreshBeforeRow)
            s.uiCalibrate = !s.meterGone;
        s.uiClear = ClearAllowed(s, w, st);
        if (st.rules)
            s.uiBrowse = !s.meterGone && w.holdsSamples;    // MeterSupportsSpectralSamples
    }

    // CArgyllSensor::ApplySpectralCorrection (the R3 question answered OK), when the
    // Browse button is enabled and the selected Display Type does not refuse it.
    static void Browse(Doc& d, const World& w, const Structure& st, int pageDT, int file)
    {
        Sensor& s = d.s;
        if (!s.uiBrowse || w.list[pageDT].corrected)
            return;
        const DiskFile& f = w.disk[file];
        if (f.content.empty() || !f.parses)
            return;
        SpectralCorrectionRecord r;
        r.source = SPECTRAL_SOURCE_FILE;
        r.description = f.content;
        r.fileHash = HashOf(f.content);
        r.observer = s.driverObserver;
        r.meterSerial = s.meterGone ? "" : w.serial;
        if (!s.meterGone && w.exposed)
        {
            r.correction = CorrFor("file:" + f.content, w.serial, s.driverObserver);
            r.basis = FIT_BASIS_NATIVE;
        }
        else
        {
            if (!s.meterGone && w.holdsSamples)
                s.driverSample = f.content;         // loadSpectralSample
            r.basis = FIT_BASIS_DRIVER_CORRECTED;   // identity: the driver applies it
        }
        s.path = f.path;
        s.rec = r;
        s.matrix = r.correction;
        s.method = CALIB_SPECTRAL_SAMPLE;
        s.fitBasis = r.basis;
        s.cacheValid = false;
        if (st.rules)
        {
            // Seeded from the bytes just read (ApplySpectralCorrection).
            s.cacheValid = true; s.cachePath = f.path; s.cacheContent = f.content;
            s.pathCheckedValid = true; s.pathCheckedPath = f.path; s.pathCheckedHash = r.fileHash;
        }
    }

    // GetPropertiesSheetValues: a changed setting is committed and re-inits.
    // CArgyllSensor::CommitPageSettings
    static int Commit(Doc& d, const World& w, const Structure& st, int& pageDT, int& pageObs)
    {
        const bool changed = ( pageDT != d.s.displayType || pageObs != d.s.observer );
        if (d.s.meterGone)
        {
            if (!st.rules)
                d.crashed = true;                   // main: m_meter->getMeterName()
            else if (changed)
                Message(d);                         // IDS_ARGYLL_SETTINGS_NOT_KEPT
            if (changed && d.messages == 0 && !d.crashed)
                d.settingsDroppedSilently = true;
            return ( st.rules && changed ) ? INIT_FAILED_ANNOUNCED : INIT_FAILED_SILENT;
        }
        if (!changed)
            return INIT_OK;
        const bool dtChanged = ( pageDT != d.s.displayType );
        const int oldDT = d.s.displayType, oldObs = d.s.observer;
        d.s.displayType = pageDT;
        d.s.observer = pageObs;
        const bool iniFirst = !( st.rules && kIniAfterStart );
        if (iniFirst)
            d.iniObserver = pageObs;                // main: written before the start
        const int r = InitR(d, w, st, dtChanged);
        if (!iniFirst)
        {
            if (r == INIT_OK)
                d.iniObserver = d.s.observer;
            else
            {
                d.s.displayType = oldDT;            // not kept
                d.s.observer = oldObs;
                if (kNoticeOnRevert)
                {
                    ++d.notices;                    // IDS_ARGYLL_SETTINGS_REJECTED(_STOPPED),
                    if (r == INIT_FAILED_SILENT && !kSilentSaysNotKept)
                        d.wrongNotice = true;       // or NOT_KEPT when nothing rejected them
                }
                else
                    d.silentRevert = true;
                if (kResyncPage)
                {
                    pageDT = d.s.displayType;       // the page shows the sensor's settings
                    pageObs = d.s.observer;
                }
                else
                    d.pageStale = true;
                if (kNoticeOnRevert && kRevertAnnounced)
                    return INIT_FAILED_ANNOUNCED;   // the notice was shown
            }
        }
        return r;
    }

    // CDataSetDoc::OnConfigureSensor
    static void Sheet(Doc& d, const World& w, const Structure& st, const std::vector<Step_>& steps, Outcome out)
    {
        Sensor& s = d.s;
        // CArgyllSensor::BeginConfigure: the measurement-start Init, then Configure,
        // which refuses the sheet when there is no meter, with a message every time
        // (the start's own, or IDS_ARGYLL_METER_UNAVAILABLE). A start that fails with
        // the meter still held opens the sheet with no step applied.
        d.messages = 0;
        if (st.presync)
        {
            const int begin = InitR(d, w, st, false);
            if (s.meterGone)
            {
                // Configure: IDS_ARGYLL_METER_UNAVAILABLE unless the start announced it.
                if (begin != INIT_FAILED_ANNOUNCED)
                    Message(d);
                if (d.messages == 0)
                    d.refusedSilently = true;
                return;                             // OnConfigureSensor: as a Cancel
            }
        }
        else if (s.meterGone || w.startFails || w.wrapperDead)
        {
            // Main: SetPropertiesSheetValues and the page fill reach the meter (a
            // lost one is dereferenced; an unstartable one throws from
            // checkMeterIsInitialized, uncaught).
            d.crashed = true;
            return;
        }
        Snap snap; snap.s = s;
        Matrix mod = s.Effective();                 // SetSensorMatrixMod
        s.inSheet = true;
        // OnInitDialog: the spectral row for a meter that takes samples or a sensor
        // with a correction; the Calibrate button on every page, enabled.
        s.hasRow = w.holdsSamples || s.rec.IsPresent();
        s.uiCalibrate = true;
        s.uiClear = false;
        s.uiBrowse = false;
        if (s.hasRow)
        {
            Refresh(s, w, st);
            s.uiBrowse = !s.meterGone && w.holdsSamples;
        }
        int pageDT = s.displayType, pageObs = s.observer;
        for (size_t i = 0; i < steps.size(); ++i)
        {
            switch (steps[i].kind)
            {
            case SET_DT:  pageDT = steps[i].value; break;
            case SET_OBS: pageObs = steps[i].value; break;
            case BROWSE:
                d.messages = 0;
                Browse(d, w, st, pageDT, steps[i].value);
                break;
            case CALIBRATE:                         // OnCalibrate, when the button is enabled
            {
                if (!s.uiCalibrate)
                    break;
                // The page refreshes Calibrate after each of its own actions, so a meter
                // lost by one of them has disabled it (a loss outside the sheet happens
                // inside this click's Inits in the model, and the click says so).
                if (st.rules && s.meterGone)
                    d.calibrateEnabledWithoutMeter = true;
                d.messages = 0;
                const int r = Commit(d, w, st, pageDT, pageObs);
                bool calibrated = false;
                bool unavailable = false;
                if (!st.rules || r == INIT_OK)      // main calibrated whatever the commit did
                    calibrated = Calibrate(d, w, st, true, &unavailable);
                else if (r == INIT_FAILED_SILENT)
                    unavailable = true;             // the commit found no meter, said nothing
                if (!calibrated && unavailable && kCalibrateSaysUnavailable)
                    Message(d);                     // IDS_ARGYLL_METER_UNAVAILABLE (OnCalibrate)
                if (!calibrated && d.messages == 0 && !d.crashed)
                    d.silentClick = true;
                if (st.rules)
                    Refresh(s, w, st);              // main did not refresh here
                break;
            }
            case CLEAR:                             // OnSpectralClear, when the button is enabled
            {
                d.clearAllowed.push_back(s.uiClear ? 1 : 0);
                if (s.uiClear)
                {
                    // CancelConfigureBeforeClear: the snapshot's sample is not put
                    // back into the driver (main: CancelConfigure re-applied it).
                    Cancel(s, w, st, snap, !st.rules);
                    ClearArgyll(s, w);
                    Refresh(s, w, st);
                }
                break;
            }
            }
        }
        if (out == CANCEL)
            Cancel(s, w, st, snap, true);
        else
        {
            d.messages = 0;
            Commit(d, w, st, pageDT, pageObs);       // the OK
        }
        s.inSheet = false;
        if (out == OK && CorrectionChanged(s, snap))
        {
            const Matrix full = s.Effective();
            int nSkipped = 0;
            if (s.rawless.ComposeOntoRawless())
                d.rawless = full * mod.GetInverse() * d.rawless;
            else
                nSkipped = 1;
            s.rawless.SingleMatrixWalked(nSkipped);
            if (d.hasRaw)
                d.rawValue = full * d.raw;
        }
    }

    // One reading (MeasureColorInternal): IsMeasureValid afterwards. Main: a failed
    // calibration threw, and AsyncMeasurer's catch set the reading invalid.
    static bool Reading(Doc& d, const World& w, const Structure& st)
    {
        Sensor& s = d.s;
        if (st.rules && kValidityReset)
            s.measureValid = true;                  // each reading starts valid
        if (s.meterGone)
        {
            if (!st.rules)
            {
                d.crashed = true;                   // main: Init dereferences m_meter
                return false;
            }
            if (kFailedReadingInvalid)
                s.measureValid = false;
            return s.measureValid;
        }
        if (!w.needsCalibration)
            return s.measureValid;
        if (Calibrate(d, w, st, false))
            return s.measureValid;
        if (!st.rules || kFailedReadingInvalid)
            s.measureValid = false;                 // main: AsyncMeasurer's catch
        return s.measureValid;
    }

    // A sweep of nPatches (Measure.cpp's loop): the measurement start, then each
    // patch; an invalid reading shows the Abort/Retry/Ignore box ("An error
    // occurred:" + the error string); the answer is `answer` (0 abort, 1 retry once
    // then abort, 2 ignore). Abort stores nothing more, Retry reads the patch again,
    // Ignore keeps the clamped reading in the slot, as main does (`clamped`).
    struct SweepResult { int stored, prompts, messages, clamped; };
    static SweepResult Sweep(Doc& d, const World& w, const Structure& st, int nPatches, int answer)
    {
        SweepResult r = { 0, 0, 0, 0 };
        d.messages = 0;
        if (!Init(d, w, st, false))
        {
            r.messages = d.messages;                // IDS_ERRINITSENSOR follows (pre-existing)
            return r;
        }
        int retries = 0;
        for (int i = 0; i < nPatches; ++i)
        {
            if (!Reading(d, w, st))
            {
                ++r.prompts;
                if (answer == 0 || ( answer == 1 && retries > 0 ))
                    break;                          // Abort
                if (answer == 1)
                {
                    ++retries;
                    --i;                            // Retry
                    continue;
                }
                ++r.clamped;                        // Ignore: the clamped reading stays
                continue;
            }
            ++r.stored;
        }
        r.messages = d.messages;
        return r;
    }

    static void Measure(Doc& d, const World& w, const Structure& st)
    {
        d.messages = 0;
        if (!Init(d, w, st, false))
            return;                                 // a lost meter: noDataColor
        if (!w.needsCalibration)
            return;
        // MeasureColorInternal: takeReading asks for a manual calibration until one
        // succeeds. A failed Calibrate ends the reading with no data (main: the
        // throw left the reading). Bounded here at 20 so a loop is visible.
        for (int k = 0; k < 20; ++k)
        {
            const bool ok = Calibrate(d, w, st, false);
            if (ok)
                return;
            if (!st.rules)
                return;                             // main: the throw ended it
            if (kStopOnFailedCalibration)
                return;
        }
        d.loopedForever = true;
    }

    static bool NearVec(const Matrix& a, const Matrix& b, double rel)
    {
        double scale = 0.0;
        for (int i = 0; i < a.GetRows(); ++i)
            for (int j = 0; j < a.GetColumns(); ++j)
                scale = fmax(scale, fmax(fabs(a(i,j)), fabs(b(i,j))));
        for (int i = 0; i < a.GetRows(); ++i)
            for (int j = 0; j < a.GetColumns(); ++j)
                if (fabs(a(i,j) - b(i,j)) > rel * scale)
                    return false;
        return true;
    }

    // What differs between two orders' end states ("" when nothing).
    static std::string Diff(const Doc& a, const Doc& b)
    {
        std::string out;
        if (!NearVec(a.rawless, b.rawless, 1e-12)) out += " readings";
        if (a.hasRaw && !NearVec(a.rawValue, b.rawValue, 1e-12)) out += " raw-carrying";
        if (a.s.rec != b.s.rec) out += " record";
        if (a.s.path != b.s.path) out += " path";
        if (a.s.rawless.Get() != b.s.rawless.Get()) out += " raw-less-state";
        if (a.s.method != b.s.method || a.s.fitBasis != b.s.fitBasis || !NearVec(a.s.matrix, b.s.matrix, 1e-12))
            out += " method";
        if (a.s.driverSample != b.s.driverSample || a.s.driverEntry != b.s.driverEntry) out += " driver";
        if (a.s.displayType != b.s.displayType) out += " display-type";
        return out;
    }

    struct Scenario
    {
        const char* id;                 // the finding it reproduces
        std::string what;
        World w;
        Doc d;
        std::vector<Step_> steps;
        Outcome out;
        bool mainDiffers;               // the reviews' claim: main's order differs
        bool mainViolates;              // the reviews' claim: main breaks an invariant below
        std::string wantRecord;         // the record that must stand ("": no check)
        int wantDisplayType;            // the Display Type the user's OK must leave (-1: no check)
        bool clearSeen;                 // the page's Clear must have been enabled once (else no check)
        bool unrecordedTruth;           // the readings keep a correction no derive can express (R5)
        Scenario() : out(OK), mainDiffers(false), mainViolates(false), wantDisplayType(-1), clearSeen(false), unrecordedTruth(false) {}
    };

    // Measurement first: a measurement's Init, the sheet, the next measurement.
    // Sheet first: the sheet, the next measurement. Calibrate-Cancel first: a sheet
    // in which Calibrate ran and that was cancelled, then the sheet, the next
    // measurement (the driver is started, by a sheet, before the sheet under test).
    static std::string RunOrders(const Scenario& sc, const Structure& st, Doc ends[3])
    {
        std::vector<Step_> calibrate(1);
        calibrate[0].kind = CALIBRATE; calibrate[0].value = 0;
        ends[0] = sc.d;
        Measure(ends[0], sc.w, st);
        Sheet(ends[0], sc.w, st, sc.steps, sc.out);
        Measure(ends[0], sc.w, st);
        ends[1] = sc.d;
        Sheet(ends[1], sc.w, st, sc.steps, sc.out);
        Measure(ends[1], sc.w, st);
        ends[2] = sc.d;
        Sheet(ends[2], sc.w, st, calibrate, CANCEL);
        ends[2].clearAllowed.clear();
        Sheet(ends[2], sc.w, st, sc.steps, sc.out);
        Measure(ends[2], sc.w, st);
        std::string out;
        const std::string d1 = Diff(ends[0], ends[1]), d2 = Diff(ends[0], ends[2]);
        if (!d1.empty()) out += " [sheet first:" + d1 + "]";
        if (!d2.empty()) out += " [calibrate-cancel first:" + d2 + "]";
        if (ends[0].clearAllowed != ends[1].clearAllowed || ends[0].clearAllowed != ends[2].clearAllowed)
            out += " [clear-enabled]";
        return out;
    }

    // The i1d3 list: two plain entries and three ccss/ccmx entries, plus an entry
    // "N" whose base the driver does not find.
    static World I1d3(const char* serial)
    {
        World w;
        w.exposed = true;
        w.serial = serial;
        Entry list[] = { { "Non-Refresh", false, true }, { "Refresh", false, true }, { "E", true, true },
                         { "E2", true, true }, { "L", true, true }, { "N", true, false } };
        w.list.assign(list, list + 6);
        DiskFile disk[] = { { "F.ccss", "F1", true }, { "G.ccss", "G1", true }, { "Fr.ccss", "F2", true },
                            { "Bad.ccss", "BAD", false } };
        w.disk.assign(disk, disk + 4);
        return w;
    }

    // A Spyder: its driver takes samples, and lists the same installed entries.
    static World Spyder()
    {
        World w = I1d3("S");
        w.exposed = false;
        return w;
    }

    static std::vector<Step_> Steps(int n, ...)
    {
        std::vector<Step_> v;
        va_list ap;
        va_start(ap, n);
        for (int i = 0; i < n; ++i)
        {
            Step_ s;
            s.kind = (StepKind)va_arg(ap, int);
            s.value = va_arg(ap, int);
            v.push_back(s);
        }
        va_end(ap);
        return v;
    }

    enum { SAME = 0, DIFFERS = 1 };
    enum { HOLDS = 0, VIOLATES = 1 };
    static Scenario& Add(std::vector<Scenario>& v, const char* id, const std::string& what, const World& w, const Doc& d,
                         const std::vector<Step_>& steps, Outcome out, int mainDiffers, int mainViolates)
    {
        Scenario sc;
        sc.id = id; sc.what = what; sc.w = w; sc.d = d; sc.steps = steps; sc.out = out;
        sc.mainDiffers = ( mainDiffers == DIFFERS ); sc.mainViolates = ( mainViolates == VIOLATES );
        v.push_back(sc);
        return v.back();
    }

    static SpectralCorrectionRecord DtRecord(const char* entry, const char* unit, int obs)
    {
        SpectralCorrectionRecord r;
        r.source = SPECTRAL_SOURCE_DISPLAY_TYPE;
        r.description = entry;
        r.observer = obs;
        r.meterSerial = unit;
        r.correction = CorrFor(std::string("entry:") + entry, unit, obs);
        r.basis = FIT_BASIS_NATIVE;
        return r;
    }

    static SpectralCorrectionRecord FileRec(const char* content, const char* unit, int obs, bool driver)
    {
        SpectralCorrectionRecord r;
        r.source = SPECTRAL_SOURCE_FILE;
        r.description = content;
        r.fileHash = HashOf(content);
        r.observer = obs;
        r.meterSerial = unit;
        r.correction = driver ? I3() : CorrFor(std::string("file:") + content, unit, obs);
        r.basis = driver ? FIT_BASIS_DRIVER_CORRECTED : FIT_BASIS_NATIVE;
        return r;
    }

    // A 4.2.2.0 document (v1 sensor stream: method DEFAULT, basis UNKNOWN, no record)
    // whose readings the i1d3 driver corrected with `through` (an entry or a file).
    static Doc V1Doc(const Matrix& fit, int displayType, const std::string& through)
    {
        Doc d;
        d.s.method = CALIB_HCFR_DEFAULT;
        d.s.fitBasis = FIT_BASIS_UNKNOWN;
        d.s.matrix = fit;
        d.s.displayType = displayType;
        d.unrecorded = CorrFor(through, "A", 3);
        d.rawless = fit * d.unrecorded * Native();
        return d;
    }

    // A document whose sensor uses `rec` as the method. For a driver-applied record
    // the model's native reading is the one the driver corrected.
    static Doc SpectralDoc(const SpectralCorrectionRecord& rec, int displayType, const char* path)
    {
        Doc d;
        d.s.method = CALIB_SPECTRAL_SAMPLE;
        d.s.rec = rec;
        d.s.matrix = rec.correction;
        d.s.fitBasis = rec.basis;
        d.s.displayType = displayType;
        d.s.path = path;
        if (rec.basis == FIT_BASIS_DRIVER_CORRECTED)
            d.s.driverSample = rec.source == SPECTRAL_SOURCE_FILE ? rec.description : "entry:" + rec.description;
        d.rawless = rec.correction * Native();
        return d;
    }

    static std::vector<Scenario> Scenarios()
    {
        std::vector<Scenario> v;
        const World a = I1d3("A"), b = I1d3("B"), sp = Spyder();
        const Matrix fits[2] = { I3(), Fcmm() };
        const char* fitName[2] = { "no fit", "FCMM fit" };
        for (int f = 0; f < 2; ++f)
        {
            // R2: a 4.2.2.0 document whose readings the driver corrected with its
            // entry E. The first Init inside the sheet is a setting change at OK or
            // the page's Calibrate; with neither, main runs no Init in the sheet.
            const Doc v1e = V1Doc(fits[f], 2, "entry:E");
            const std::string w1 = std::string("4.2.2 doc on entry E, ") + fitName[f];
            Add(v, "R2", w1 + ", OK",                         a, v1e, Steps(0), OK, SAME, HOLDS);
            Add(v, "R2", w1 + ", Calibrate, OK",              a, v1e, Steps(1, CALIBRATE, 0), OK, DIFFERS, HOLDS);
            Add(v, "R2", w1 + ", Calibrate, Cancel",          a, v1e, Steps(1, CALIBRATE, 0), CANCEL, SAME, HOLDS);
            Add(v, "R2", w1 + ", Spectral Type changed, OK",  a, v1e, Steps(1, SET_OBS, 4), OK, DIFFERS, HOLDS);
            Add(v, "R2", w1 + ", Display Type -> E2, OK",     a, v1e, Steps(1, SET_DT, 3), OK, DIFFERS, HOLDS);
            Add(v, "r2#3", w1 + ", Display Type -> plain, OK", a, v1e, Steps(1, SET_DT, 0), OK, DIFFERS, HOLDS);
            // r1#3: no record, a browsed sample the driver applied, the page's Clear.
            Doc v1f = V1Doc(fits[f], 0, "file:F1");
            v1f.s.path = "F.ccss";
            const std::string w3 = std::string("no record, sample F applied by the driver, ") + fitName[f];
            Add(v, "r1#3", w3 + ", Clear, OK",     a, v1f, Steps(1, CLEAR, 0), OK, DIFFERS, HOLDS).clearSeen = true;
            Add(v, "r1#3", w3 + ", Clear, Cancel", a, v1f, Steps(1, CLEAR, 0), CANCEL, SAME, HOLDS).clearSeen = true;
            Add(v, "r1#3", w3 + ", OK",            a, v1f, Steps(0), OK, SAME, HOLDS);
            // r2#4: entry E selected and applied by the driver, a stored path too.
            Doc v1ep = v1e;
            v1ep.s.path = "F.ccss";
            const std::string w4 = std::string("no record, entry E applied by the driver, path F, ") + fitName[f];
            Add(v, "r2#4", w4 + ", Clear, OK", a, v1ep, Steps(1, CLEAR, 0), OK, DIFFERS, HOLDS);
            // r2#3: entry L applied by the driver, path F, the user leaves L for a plain entry.
            Doc v1l = V1Doc(fits[f], 4, "entry:L");
            v1l.s.path = "F.ccss";
            const std::string w5 = std::string("no record, entry L applied by the driver, path F, ") + fitName[f];
            Add(v, "r2#3", w5 + ", Display Type -> plain, OK", a, v1l, Steps(1, SET_DT, 0), OK, DIFFERS, HOLDS);
            // r1#8: raw XYZ the driver had already corrected (a field-test build
            // document), re-expressed by an Init in the sheet.
            Doc ft = V1Doc(fits[f], 0, "file:F1");
            ft.s.path = "F.ccss";
            ft.hasRaw = true;
            ft.raw = CorrFor("file:F1", "A", 3) * Native();
            ft.rawValue = fits[f] * ft.raw;
            const std::string w8 = std::string("raw already driver-corrected, path F, ") + fitName[f];
            Add(v, "r1#8", w8 + ", Calibrate, OK", a, ft, Steps(1, CALIBRATE, 0), OK, DIFFERS, HOLDS);
            // R5 / gap: the entry the readings went through has no base entry (the
            // derive stops before selecting anything). Main leaves the driver on it.
            const Doc v1n = V1Doc(fits[f], 5, "entry:N");
            const std::string w9 = std::string("4.2.2 doc on entry N (no base entry), ") + fitName[f];
            Add(v, "R5", w9 + ", Calibrate, OK", a, v1n, Steps(1, CALIBRATE, 0), OK, SAME, VIOLATES).unrecordedTruth = true;
        }
        // R5 with a record for that same entry: main applies it twice (driver and HCFR).
        Doc dtN = SpectralDoc(DtRecord("N", "A", 3), 5, "");
        Add(v, "R5", "entry N record, no base entry, Calibrate, OK", a, dtN, Steps(1, CALIBRATE, 0), OK, SAME, VIOLATES);
        // Gap: the record's entry moved to another index (an installed file added),
        // and the record's entry gone from the list. Main: Calibrate's Init moves the
        // Display Type under the page, and OK commits the stale index as a choice.
        World moved = a;
        std::swap(moved.list[2], moved.list[3]);            // E now at 3, E2 at 2
        const Doc dtE = SpectralDoc(DtRecord("E", "A", 3), 2, "");
        Add(v, "gap", "entry E record, E moved to index 3, Calibrate, OK", moved, dtE, Steps(1, CALIBRATE, 0), OK, DIFFERS, HOLDS);
        World gone = a;
        gone.list[2].text = "X";
        Add(v, "gap", "entry E record, E gone from the list, Calibrate, OK", gone, dtE, Steps(1, CALIBRATE, 0), OK, DIFFERS, HOLDS);
        // Gap: a .ccss that hashes but does not parse, as the stored path.
        Doc bad = V1Doc(I3(), 0, "file:F1");
        bad.s.path = "Bad.ccss";
        Add(v, "gap", "no record, path to a file that does not parse, Calibrate, OK", a, bad, Steps(1, CALIBRATE, 0), OK, SAME, HOLDS).unrecordedTruth = true;
        Doc badSpy = SpectralDoc(SpectralCorrectionRecord(), 0, "Bad.ccss");
        badSpy.s.method = CALIB_HCFR_DEFAULT;
        Add(v, "gap", "Spyder, no record, path to a file that does not parse, Calibrate, OK", sp, badSpy, Steps(1, CALIBRATE, 0), OK, SAME, HOLDS);
        // r1#1 / r2#5: unit B connected; the record was derived on unit A.
        const Doc fileA = SpectralDoc(FileRec("F1", "A", 3, false), 0, "F.ccss");
        Add(v, "r1#1", "unit B, FILE record from unit A, plain -> plain, OK", b, fileA, Steps(1, SET_DT, 1), OK, DIFFERS, HOLDS);
        Add(v, "r1#1", "unit B, FILE record from unit A, OK", b, fileA, Steps(0), OK, SAME, HOLDS);
        Add(v, "r1#1", "unit B, FILE record from unit A, Calibrate, Cancel", b, fileA, Steps(1, CALIBRATE, 0), CANCEL, SAME, HOLDS);
        Add(v, "r2#5", "unit B, FILE record from unit A, -> entry E2, OK", b, fileA, Steps(1, SET_DT, 3), OK, DIFFERS, HOLDS);
        const Doc dtA = SpectralDoc(DtRecord("E", "A", 3), 2, "");
        Add(v, "r2#5", "unit B, entry E record from unit A, -> entry E2, OK", b, dtA, Steps(1, SET_DT, 3), OK, DIFFERS, HOLDS);
        Add(v, "r2#5", "unit B, entry E record from unit A, OK", b, dtA, Steps(0), OK, SAME, HOLDS);
        // r2#1: the Spectral Type changed with Calibrate, then Cancel or OK.
        const Doc fileOwn = SpectralDoc(FileRec("F1", "A", 3, false), 0, "F.ccss");
        Add(v, "r2#1", "FILE record, Spectral Type changed, Calibrate, Cancel", a, fileOwn, Steps(2, SET_OBS, 4, CALIBRATE, 0), CANCEL, SAME, HOLDS);
        Add(v, "r2#1", "FILE record, Spectral Type changed, Calibrate, OK", a, fileOwn, Steps(2, SET_OBS, 4, CALIBRATE, 0), OK, SAME, HOLDS);
        // r3#6: Calibrate commits a Display Type that changes what Clear may do; the
        // page's Clear acts on the state after it.
        Add(v, "r3#6", "FILE record, Display Type -> E, Calibrate, Clear, OK", a, fileOwn, Steps(3, SET_DT, 2, CALIBRATE, 0, CLEAR, 0), OK, SAME, HOLDS);
        // r1#2 / r1#5 / r4#4: a Spyder given an i1d3 document's Display Type record.
        // Its own list has an entry at that index, and the driver applies it: the
        // record's own entry (applied), another corrected entry, or a plain one.
        const Doc dtSpy = SpectralDoc(DtRecord("E", "A", 3), 2, "");
        Add(v, "r1#5", "Spyder, i1d3 entry E record, E at that index, OK", sp, dtSpy, Steps(0), OK, SAME, HOLDS);
        Add(v, "r1#2", "Spyder, i1d3 entry E record, E at that index, Calibrate, Clear, OK", sp, dtSpy, Steps(2, CALIBRATE, 0, CLEAR, 0), OK, DIFFERS, HOLDS);
        Add(v, "r1#2", "Spyder, i1d3 entry E record, E at that index, -> plain, OK", sp, dtSpy, Steps(1, SET_DT, 0), OK, DIFFERS, VIOLATES);
        World spOther = sp;
        spOther.list[2].text = "E9";
        Add(v, "r4#4", "Spyder, i1d3 entry E record, another entry at that index, OK", spOther, dtSpy, Steps(0), OK, SAME, VIOLATES);
        World spPlain = sp;
        spPlain.list[2].corrected = false;
        Add(v, "r1#5", "Spyder, i1d3 entry E record, a plain entry at that index, Clear, OK", spPlain, dtSpy, Steps(1, CLEAR, 0), OK, SAME, VIOLATES);
        // R4 on the i1d3: a FILE record from G (a correction file loaded after the
        // Browse of F). Same unit (main: the path names another file than the record)
        // and another unit (main: F derived again in G's place).
        const Doc yOnF = SpectralDoc(FileRec("G1", "A", 3, false), 0, "F.ccss");
        Add(v, "R4", "record from G, path F, same unit, OK", a, yOnF, Steps(0), OK, SAME, VIOLATES).wantRecord = "G1";
        Add(v, "R4", "record from G, path F, unit B, OK", b, yOnF, Steps(0), OK, SAME, VIOLATES).wantRecord = "G1";
        // r1#6 / r2#2: a Spyder whose path names another file than its record's (a
        // record from G; F rewritten in place after its Browse). Main loads it.
        const Doc spyG = SpectralDoc(FileRec("G1", "S", 3, true), 0, "F.ccss");
        Add(v, "r1#6", "Spyder, record from G, path F, OK", sp, spyG, Steps(0), OK, SAME, VIOLATES);
        const Doc spyR = SpectralDoc(FileRec("F1", "S", 3, true), 0, "Fr.ccss");
        Add(v, "r2#2", "Spyder, path file rewritten after its Browse, OK", sp, spyR, Steps(0), OK, SAME, VIOLATES);
        Add(v, "r2#2", "Spyder, path file rewritten, Calibrate, Cancel", sp, spyR, Steps(1, CALIBRATE, 0), CANCEL, SAME, VIOLATES);
        // r3#3: a meter that takes no sample (a DTP94, a Spyder3) given a Spyder
        // document's FILE record and its path.
        World dtp = sp;
        dtp.holdsSamples = false;
        const Doc spyF = SpectralDoc(FileRec("F1", "S", 3, true), 0, "F.ccss");
        Add(v, "r3#3", "meter without samples, Spyder's FILE record, its path, OK", dtp, spyF, Steps(0), OK, SAME, VIOLATES);
        // r4: a start that fails (the meter unplugged): the sheet is refused cleanly, in
        // every order; main dereferences the lost meter or lets the throw escape.
        World dead = a;
        dead.startFails = true;
        Add(v, "r4", "i1d3 start fails, 4.2.2 doc on entry E, Calibrate, OK", dead, V1Doc(I3(), 2, "entry:E"), Steps(1, CALIBRATE, 0), OK, SAME, VIOLATES).unrecordedTruth = true;
        World deadSpy = sp;
        deadSpy.startFails = true;
        Add(v, "r4", "Spyder start fails, its own browsed file, Clear, OK", deadSpy, SpectralDoc(FileRec("F1", "S", 3, true), 0, "F.ccss"), Steps(1, CLEAR, 0), OK, SAME, VIOLATES);
        // r5#1: a start that fails with the meter still held (the DTP94 rejects the stored
        // Display Type) opens the sheet with no step applied; the user picks another
        // Display Type and the OK's commit Init runs with it. The same change made after
        // a measurement in that state ends the same.
        World dtpThrow = sp;
        dtpThrow.holdsSamples = false;
        dtpThrow.throwEntry = 2;
        Scenario& t1 = Add(v, "r5#1", "DTP94 rejects the stored Display Type, -> plain, OK", dtpThrow, V1Doc(I3(), 2, "entry:E"), Steps(1, SET_DT, 0), OK, SAME, VIOLATES);
        t1.unrecordedTruth = true; t1.wantDisplayType = 0;
        Add(v, "r5#1", "DTP94 rejects the stored Display Type, Calibrate, Cancel", dtpThrow, V1Doc(I3(), 2, "entry:E"), Steps(1, CALIBRATE, 0), CANCEL, SAME, VIOLATES).unrecordedTruth = true;
        World i1Throw = a;
        i1Throw.throwEntry = 2;
        Scenario& t3 = Add(v, "r5#1", "i1d3, 4.2.2 doc on E, the select of E throws, -> plain, Calibrate, OK", i1Throw, V1Doc(Fcmm(), 2, "entry:E"), Steps(2, SET_DT, 0, CALIBRATE, 0), OK, SAME, VIOLATES);
        t3.unrecordedTruth = true; t3.wantDisplayType = 0;
        // r5#6: a setting changed that still fails, then Calibrate: one message.
        Add(v, "r5#6", "DTP94 rejects the stored Display Type, Spectral Type changed, Calibrate, Cancel", dtpThrow, V1Doc(I3(), 2, "entry:E"), Steps(2, SET_OBS, 4, CALIBRATE, 0), CANCEL, SAME, VIOLATES).unrecordedTruth = true;
        // r5#7: a throw after the step moved the Display Type (the record's entry found
        // at another index, and that index rejected): the partial step is the same in
        // both orders.
        World movedThrow = moved;
        movedThrow.throwEntry = 3;
        Add(v, "r5#7", "entry E record, E moved to 3, the select of 3 throws, -> plain, OK", movedThrow, dtE, Steps(1, SET_DT, 0), OK, SAME, VIOLATES).wantDisplayType = 0;
        // r5#2: two documents on one meter; the other one's failed start deleted the
        // shared driver. This one's sheet is refused with a message, no dereference.
        World dead2 = a;
        dead2.wrapperDead = true;
        Add(v, "r5#2", "another document's failed start deleted the driver, OK", dead2, fileOwn, Steps(0), OK, SAME, VIOLATES);
        // r10#2: the same loss while the sheet is open (a DDE command's start in another
        // document): a Calibrate click says the meter is unavailable, not nothing.
        World deadInSheet = a;
        deadInSheet.wrapperDeadInSheet = true;
        Add(v, "r10", "the shared driver lost under the sheet (DDE), Calibrate, OK", deadInSheet, fileOwn, Steps(1, CALIBRATE, 0), OK, DIFFERS, VIOLATES);
        // r5#4: an in-sheet start that fails for the Spectral Type lets go of the meter;
        // Browse is refreshed with the rest and cannot install a record nothing applies.
        World obsFails = a;
        obsFails.failObs = 4;
        Add(v, "r5#4", "Spectral Type the meter fails on, Calibrate, Browse G, OK", obsFails, fileOwn, Steps(3, SET_OBS, 4, CALIBRATE, 0, BROWSE, 1), OK, DIFFERS, VIOLATES);
        // r6#2: a meter whose calibration always fails (an i1Pro whose white tile keeps
        // failing): a reading that asks for it ends with no data and one message, the
        // page's Calibrate shows one message.
        World calBad = a;
        calBad.needsCalibration = true;
        calBad.calFails = true;
        Add(v, "r6#2", "calibration always fails, Calibrate, OK", calBad, fileOwn, Steps(1, CALIBRATE, 0), OK, SAME, VIOLATES);
        // r6#6: after the meter is lost in the sheet, Calibrate is disabled, and settings
        // changed and confirmed with OK are told not kept.
        Add(v, "r6#6", "Spectral Type the meter fails on, Calibrate, Calibrate again, OK", obsFails, fileOwn, Steps(3, SET_OBS, 4, CALIBRATE, 0, CALIBRATE, 0), OK, DIFFERS, VIOLATES);
        Add(v, "r6#6", "Spectral Type the meter fails on, Calibrate, Display Type changed, OK", obsFails, fileOwn, Steps(3, SET_OBS, 4, CALIBRATE, 0, SET_DT, 1), OK, DIFFERS, VIOLATES);
        // r7#3: an i1Pro-like meter (no samples) with no correction has no spectral
        // row; after the meter is lost, Calibrate is disabled all the same.
        World i1pro = obsFails;
        i1pro.exposed = false;
        i1pro.holdsSamples = false;
        Add(v, "r7#3", "no spectral row, Spectral Type the meter fails on, Calibrate, Calibrate again, OK", i1pro, Doc(), Steps(3, SET_OBS, 4, CALIBRATE, 0, CALIBRATE, 0), OK, DIFFERS, VIOLATES);
        // r7#3: the same page, with the meter unplugged while the sheet is open (no
        // setting changed): the second Calibrate is disabled, not a silent click.
        World unplug = i1pro;
        unplug.failObs = -1;
        unplug.unplugInSheet = true;
        Add(v, "r7#3", "no spectral row, unplugged in the sheet, Calibrate, Calibrate again, OK", unplug, Doc(), Steps(2, CALIBRATE, 0, CALIBRATE, 0), OK, DIFFERS, VIOLATES);
        // r7#2: the rejected Spectral Type, then Cancel: neither the INI nor the
        // document keeps it.
        Add(v, "r7#2", "Spectral Type the meter fails on, Calibrate, Cancel", obsFails, fileOwn, Steps(2, SET_OBS, 4, CALIBRATE, 0), CANCEL, DIFFERS, VIOLATES);
        // A Spyder's own browsed file, and an i1d3's: nothing changes in either order.
        Add(v, "-", "Spyder, its own browsed file, Calibrate, OK", sp, spyF, Steps(1, CALIBRATE, 0), OK, SAME, HOLDS);
        Add(v, "-", "i1d3, its own browsed file, Calibrate, OK", a, fileOwn, Steps(1, CALIBRATE, 0), OK, SAME, HOLDS);
        return v;
    }

    // The invariants every end state must hold; "" when it does, else what breaks.
    static std::string Violations(const Scenario& sc, const Doc& e)
    {
        std::string out;
        // The second invariant: no record says a correction is in force that nothing
        // applies - and what applies it is the record's own: its file's sample, or its
        // own Display Type entry (the driver of a meter whose matrices are not exposed).
        // With no meter nothing is measured and nothing applies anything: the record
        // is the document's, kept as it was (a failed start changes nothing).
        if (!e.s.meterGone && e.s.rec.IsPresent() && e.s.rec.basis != FIT_BASIS_NATIVE)
        {
            const std::string want = e.s.rec.source == SPECTRAL_SOURCE_FILE ? e.s.rec.description
                                                                            : "entry:" + e.s.rec.description;
            if (sc.w.exposed || e.s.driverSample != want)
                out += " unapplied-record";
        }
        // A meter whose matrices are exposed measures native: the driver is never left
        // on a corrected entry (R5).
        if (sc.w.exposed && e.s.driverEntry >= 0 && sc.w.list[e.s.driverEntry].corrected)
            out += " driver-on-corrected-entry";
        // A FILE record and a readable path name the same file (the R4 rule).
        const DiskFile* f = sc.w.File(e.s.path);
        if (e.s.rec.source == SPECTRAL_SOURCE_FILE && e.s.rec.fileHash != 0 && f != NULL
         && HashOf(f->content) != e.s.rec.fileHash)
            out += " path-not-record-file";
        // The record the readings went through stands (R4).
        if (!sc.wantRecord.empty() && e.s.rec.description != sc.wantRecord)
            out += " record-replaced";
        // The setting the user changed in the sheet is applied (r5#1: a failed start
        // must not lock the user out of the sheet that changes it).
        if (sc.wantDisplayType >= 0 && e.s.displayType != sc.wantDisplayType)
            out += " setting-not-applied";
        // Removing a record never forgets a correction the readings went through: a
        // driver-applied record that is gone leaves the readings marked as carrying an
        // unrecorded driver correction (r3#2).
        if (sc.d.s.rec.IsPresent() && sc.d.s.rec.basis == FIT_BASIS_DRIVER_CORRECTED && !e.s.rec.IsPresent()
         && !ReadingsCarryUnrecordedDriverCorrection(e.s.rec, e.s.fitBasis))
            out += " forgot-driver-correction";
        // Nothing dereferences a lost meter and no throw escapes (r4, r5).
        if (e.crashed)
            out += " crash";
        // With no meter no record can come to say a correction is in force (r5#4: Browse
        // after the meter was lost would install one).
        if (e.s.meterGone && e.s.rec.IsPresent() && e.s.rec != e.s.recAtLoss)
            out += " record-installed-without-meter";
        // One message per failure per user action; a refused sheet always says why (r5).
        if (e.maxMessages > 1)
            out += " several-messages";
        if (e.refusedSilently)
            out += " refused-silently";
        if (e.silentClick)
            out += " silent-click";
        if (e.settingsDroppedSilently)
            out += " settings-dropped-silently";
        if (e.loopedForever)
            out += " calibration-loop";
        if (e.silentRevert)
            out += " silent-revert";
        if (e.pageStale)
            out += " page-stale";
        if (e.wrongNotice)
            out += " wrong-notice";
        if (e.calibrateEnabledWithoutMeter)
            out += " calibrate-enabled-without-meter";
        // A setting the meter rejected is kept nowhere: a restart starts the meter
        // with the INI's settings (a new document) and the document's (r7#2).
        if (sc.w.failObs >= 0 && ( e.iniObserver == sc.w.failObs || e.s.observer == sc.w.failObs ))
            out += " rejected-setting-kept";
        // A start that fails changes nothing: the sheet is refused, the next
        // measurement gets no data, and the correction state is the document's.
        if (sc.w.startFails && ( e.s.rec != sc.d.s.rec || e.s.path != sc.d.s.path || e.s.method != sc.d.s.method
                              || !NearVec(e.rawless, sc.d.rawless, 0.0) || e.s.rawless.Get() != sc.d.s.rawless.Get() ))
            out += " failed-start-changed-state";
        return out;
    }

    // (i) r7#1: a sweep on a meter whose calibration always fails stores no good
    // reading, shows its Abort/Retry/Ignore box once per failing patch it is asked
    // about, and stops on Abort; Ignore keeps the clamped reading in each slot, as
    // main does (round 9: not changed by #256); a continuous run ends at the first
    // invalid reading.
    static void CheckSweep();

    // (j) round 9: a commit whose Init finds the shared driver already gone
    // (INIT_FAILED_SILENT: InitReporting's isMeterStillValid) keeps nothing and says
    // the settings were not kept - not that the meter rejected them - and returns
    // INIT_FAILED_ANNOUNCED, since it said so (round 10 #4). The driver can be lost
    // under the open sheet: the modal loop still dispatches a DDE command to another
    // document on the meter, and its Init can fail and delete the shared driver
    // (CMultiFrame::DdeCmdExec). The order table has the same world as row r10 (the
    // page's Calibrate then says the meter is unavailable).
    static void CheckSilentCommit()
    {
        World w = I1d3("A");
        w.wrapperDeadInSheet = true;
        Doc d;
        d.s.inSheet = true;
        const int oldDT = d.s.displayType, oldObs = d.s.observer;
        int pageDT = oldDT + 1, pageObs = oldObs;
        const int r = Commit(d, w, kBranch, pageDT, pageObs);
        if (r != INIT_FAILED_ANNOUNCED)
            Fail("T45 (j) commit on a lost driver: result %d, want INIT_FAILED_ANNOUNCED (its notice was shown)", r);
        if (d.s.displayType != oldDT || pageDT != oldDT)
            Fail("T45 (j) commit on a lost driver: Display Type %d, page %d, want %d kept on both",
                 d.s.displayType, pageDT, oldDT);
        if (d.notices != 1 || d.wrongNotice)
            Fail("T45 (j) commit on a lost driver: %d notices, %s, want one NOT_KEPT", d.notices,
                 d.wrongNotice ? "one says the meter rejected the settings" : "none wrong");
    }

    static void CheckSweep()
    {
        World w = I1d3("A");
        w.needsCalibration = true;
        w.calFails = true;
        struct { int answer, wantPrompts, wantMessages, wantClamped; const char* what; } rows[] = {
            { 0, 1, 1, 0, "Abort at the first box" },
            { 1, 2, 2, 0, "Retry once, then Abort" },
            { 2, 21, 21, 21, "Ignore every box (the clamped reading stays, as on main)" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
        {
            Doc d;
            const SweepResult r = Sweep(d, w, kBranch, 21, rows[i].answer);
            if (r.stored != 0)
                Fail("T45 (i) %s: %d good readings stored from a failed calibration", rows[i].what, r.stored);
            if (r.clamped != rows[i].wantClamped)
                Fail("T45 (i) %s: %d clamped readings kept, want %d", rows[i].what, r.clamped, rows[i].wantClamped);
            if (r.prompts != rows[i].wantPrompts)
                Fail("T45 (i) %s: %d Abort/Retry/Ignore boxes, want %d", rows[i].what, r.prompts, rows[i].wantPrompts);
            if (r.messages != rows[i].wantMessages)
                Fail("T45 (i) %s: %d calibration-failure boxes, want %d", rows[i].what, r.messages, rows[i].wantMessages);
        }
        // The continuous thread (datasetdoc.cpp): it ends at the first invalid reading
        // and shows why once, after its cleanup ("An error occurred:" + the sensor's
        // error string, as the sweeps' box), round 10 #5.
        {
            Doc d;
            int readings = 0, posted = 0, stopBoxes = 0;
            Init(d, w, kBranch, false);
            for (int k = 0; k < 50; ++k)
            {
                ++readings;
                if (!Reading(d, w, kBranch))
                {
                    if (kContinuousSaysWhy)
                        ++stopBoxes;                // stopReason, shown once
                    break;                          // "Error: close thread"
                }
                ++posted;
            }
            if (posted != 0 || readings != 1)
                Fail("T45 (i) continuous: %d readings, %d posted, want 1 and 0", readings, posted);
            if (stopBoxes != 1)
                Fail("T45 (i) continuous: %d boxes say why it stopped, want 1", stopBoxes);
        }
        // r8#2: the first calibration fails, Retry succeeds: the reading after the
        // recovery is stored, and so is every later patch (the flag starts each
        // reading valid again).
        {
            World once = I1d3("A");
            once.needsCalibration = true;
            once.calFailsOnce = true;
            Doc d;
            const SweepResult r = Sweep(d, once, kBranch, 21, 1);
            if (r.stored != 21 || r.prompts != 1)
                Fail("T45 (i) fail, Retry, recover: %d stored, %d boxes, want 21 and 1", r.stored, r.prompts);
        }
        // A meter that calibrates: every patch stored, no box.
        {
            World ok = I1d3("A");
            ok.needsCalibration = true;
            Doc d;
            const SweepResult r = Sweep(d, ok, kBranch, 21, 0);
            if (r.stored != 21 || r.prompts != 0)
                Fail("T45 (i) a calibrating meter: %d stored, %d boxes, want 21 and 0", r.stored, r.prompts);
        }
    }

    // (a) the order-independence table.
    static void CheckOrders()
    {
        const std::vector<Scenario> v = Scenarios();
        int nMainDiffers = 0, nMainViolates = 0;
        printf("T45 (a) %d scenarios in three orders (measurement first, sheet first, calibrate-cancel first),\n"
               "        then the invariants:\n", (int)v.size());
        for (size_t i = 0; i < v.size(); ++i)
        {
            const Scenario& sc = v[i];
            Doc be[3], me[3];
            const std::string branch = RunOrders(sc, kBranch, be);
            const std::string onMain = RunOrders(sc, kMain, me);
            std::string mainBroken, branchBroken;
            for (int k = 0; k < 3; ++k)
            {
                mainBroken += Violations(sc, me[k]);
                branchBroken += Violations(sc, be[k]);
            }
            printf("  %-5s %-70s main:%s%s%s | branch:%s%s%s\n", sc.id, sc.what.c_str(),
                   onMain.empty() ? " same" : onMain.c_str(), mainBroken.empty() ? "" : " /", mainBroken.c_str(),
                   branch.empty() ? " same" : branch.c_str(), branchBroken.empty() ? "" : " /", branchBroken.c_str());
            if (!branch.empty())
                Fail("T45 (a) %s %s: the orders differ:%s", sc.id, sc.what.c_str(), branch.c_str());
            if (!branchBroken.empty())
                Fail("T45 (a) %s %s: invariant broken:%s", sc.id, sc.what.c_str(), branchBroken.c_str());
            if (sc.mainDiffers != !onMain.empty())
                Fail("T45 (a) %s %s: main's order %s, the review says it %s", sc.id, sc.what.c_str(),
                     onMain.empty() ? "does not differ" : "differs", sc.mainDiffers ? "does" : "does not");
            if (sc.mainViolates != !mainBroken.empty())
                Fail("T45 (a) %s %s: main %s an invariant, the review says it %s", sc.id, sc.what.c_str(),
                     mainBroken.empty() ? "holds" : "breaks", sc.mainViolates ? "breaks one" : "holds them");
            if (sc.clearSeen && ( be[0].clearAllowed.empty() || be[0].clearAllowed[0] != 1 ))
                Fail("T45 (a) %s %s: the page's Clear was not enabled", sc.id, sc.what.c_str());
            nMainDiffers += onMain.empty() ? 0 : 1;
            nMainViolates += mainBroken.empty() ? 0 : 1;
            for (int k = 0; k < 3; ++k)
            {
                const Doc& e = be[k];
                // Readings marked as embodying the matrix do: a composable raw-less
                // reading is Effective * native, through the correction the readings
                // carry unrecorded where no derive can express it (a 4.2.2 entry
                // without a base, R5). A reading another unit's or
                // another meter's correction went through must be stranded.
                const Matrix u = ( sc.unrecordedTruth && ReadingsCarryUnrecordedDriverCorrection(e.s.rec, e.s.fitBasis) )
                               ? e.unrecorded : I3();
                if (e.s.rawless.ComposeOntoRawless() && !NearVec(e.rawless, e.s.Effective() * u * Native(), 1e-12))
                    Fail("T45 (a) %s %s, order %d: raw-less reading is not Effective * native while marked composable",
                         sc.id, sc.what.c_str(), k);
            }
        }
        printf("T45 (a): main differs in %d of %d scenarios and breaks an invariant in %d\n",
               nMainDiffers, (int)v.size(), nMainViolates);
    }

    static SpectralCorrectionRecord Rec(int source, int basis, unsigned long long hash)
    {
        SpectralCorrectionRecord r;
        r.source = source;
        r.description = "X";
        r.basis = basis;
        r.fileHash = hash;
        return r;
    }

    // (b) ReadingsCarryUnrecordedDriverCorrection
    static void CheckUnrecorded()
    {
        const SpectralCorrectionRecord none, file = Rec(SPECTRAL_SOURCE_FILE, FIT_BASIS_NATIVE, 1),
                                       dt = Rec(SPECTRAL_SOURCE_DISPLAY_TYPE, FIT_BASIS_NATIVE, 0);
        struct { const SpectralCorrectionRecord* rec; int basis; bool want; const char* what; } rows[] = {
            { &none, FIT_BASIS_UNKNOWN,          true,  "no record, UNKNOWN" },
            { &none, FIT_BASIS_DRIVER_CORRECTED, true,  "no record, DRIVER_CORRECTED" },
            { &none, FIT_BASIS_NATIVE,           false, "no record, NATIVE" },
            { &file, FIT_BASIS_UNKNOWN,          false, "FILE record, UNKNOWN" },
            { &dt,   FIT_BASIS_DRIVER_CORRECTED, false, "Display Type record, DRIVER_CORRECTED" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
            if (ReadingsCarryUnrecordedDriverCorrection(*rows[i].rec, rows[i].basis) != rows[i].want)
                Fail("T45 (b) %s: got %d", rows[i].what, (int)!rows[i].want);
    }

    // (c) EffectiveChangedWithoutWalk: exact equality is no change; a change the
    // readings already went through leaves them composable; any other strands them,
    // and a strand is never undone by a later call.
    static void CheckBooking()
    {
        const Matrix c = CorrFor("entry:E", "A", 3), c2 = CorrFor("entry:E", "B", 3);
        struct { Matrix before, after; bool through; bool want; const char* what; } rows[] = {
            { c,    c,  false, true,  "unchanged" },
            { I3(), c,  true,  true,  "re-expressed (the readings went through it)" },
            { c,    c2, false, false, "another unit's correction" },
            { c,    I3(), false, false, "the conversion for a meter whose matrices are not exposed" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
        {
            RawlessReadingsState st;
            EffectiveChangedWithoutWalk(st, rows[i].before, rows[i].after, rows[i].through);
            if (st.ComposeOntoRawless() != rows[i].want)
                Fail("T45 (c) %s: composable %d, want %d", rows[i].what, (int)st.ComposeOntoRawless(), (int)rows[i].want);
        }
        RawlessReadingsState stranded;
        stranded.MatrixSetWithoutWalk();
        EffectiveChangedWithoutWalk(stranded, I3(), c, true);
        if (stranded.ComposeOntoRawless())
            Fail("T45 (c) a re-expression re-armed stranded readings");
    }

    // (d) SpectralRecordFromPathFile (R4)
    static void CheckPathRule()
    {
        const unsigned long long ha = HashOf("F1"), hb = HashOf("G1");
        if (ha == hb)
            Fail("T45 (d) the two files hash alike");
        const SpectralCorrectionRecord file = Rec(SPECTRAL_SOURCE_FILE, FIT_BASIS_NATIVE, ha),
                                       unhashed = Rec(SPECTRAL_SOURCE_FILE, FIT_BASIS_NATIVE, 0),
                                       dt = Rec(SPECTRAL_SOURCE_DISPLAY_TYPE, FIT_BASIS_NATIVE, 0), none;
        struct { const SpectralCorrectionRecord* rec; bool hashed; unsigned long long h; bool want; const char* what; } rows[] = {
            { &file,     true,  ha, true,  "FILE record, its own file" },
            { &file,     true,  hb, false, "FILE record, another file at the path" },
            { &file,     false, 0,  true,  "FILE record, path unreadable" },
            { &unhashed, true,  hb, true,  "FILE record without a hash" },
            { &dt,       true,  hb, true,  "Display Type record" },
            { &none,     true,  hb, true,  "no record" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
            if (SpectralRecordFromPathFile(*rows[i].rec, rows[i].hashed, rows[i].h) != rows[i].want)
                Fail("T45 (d) %s: got %d", rows[i].what, (int)!rows[i].want);
    }

    // (e) SpectralRecordApplied (the second invariant; r3#3, r3#4)
    static void CheckApplied()
    {
        const SpectralCorrectionRecord none, native = Rec(SPECTRAL_SOURCE_DISPLAY_TYPE, FIT_BASIS_NATIVE, 0),
                                       driver = Rec(SPECTRAL_SOURCE_FILE, FIT_BASIS_DRIVER_CORRECTED, 1),
                                       driverDt = Rec(SPECTRAL_SOURCE_DISPLAY_TYPE, FIT_BASIS_DRIVER_CORRECTED, 0);
        // Rec() describes a record "X".
        struct { const SpectralCorrectionRecord* rec; bool exposed, samples, path; const char* entry; bool want; const char* what; } rows[] = {
            { &none,     true,  true,  false, "",  true,  "no record" },
            { &native,   true,  true,  false, "",  true,  "NATIVE record, i1d3 (HCFR applies it)" },
            { &native,   false, true,  false, "",  true,  "NATIVE record, Spyder (before the conversion)" },
            { &driver,   false, true,  true,  "",  true,  "FILE record, Spyder with its path (the re-apply)" },
            { &driver,   false, true,  false, "",  false, "FILE record, Spyder, path dropped (r2#2)" },
            { &driver,   false, false, true,  "",  false, "FILE record, a meter without samples, with a path (r3#3)" },
            { &driver,   true,  true,  true,  "",  false, "DRIVER_CORRECTED on an i1d3 (holds no sample)" },
            { &driverDt, false, true,  false, "X", true,  "Display Type record, its entry selected on a Spyder (r3#4)" },
            { &driverDt, false, false, false, "X", true,  "the same on a meter without samples (a ccmx entry)" },
            { &driverDt, false, true,  false, "Y", false, "Display Type record, another entry selected (r3#4)" },
            { &driverDt, false, true,  false, "",  false, "Display Type record, a plain entry selected (r1#5)" },
            { &driverDt, false, true,  true,  "X", false, "Display Type record under a path's sample" },
            { &driverDt, true,  true,  false, "X", false, "DRIVER_CORRECTED Display Type record on an i1d3" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
            if (SpectralRecordApplied(*rows[i].rec, rows[i].exposed, rows[i].samples, rows[i].path, rows[i].entry) != rows[i].want)
                Fail("T45 (e) %s: got %d", rows[i].what, (int)!rows[i].want);
    }

    // (f) SpectralClearAllowed (the Spyder clear gap; r1#9; r2#4)
    static void CheckClearRule()
    {
        const SpectralCorrectionRecord none, file = Rec(SPECTRAL_SOURCE_FILE, FIT_BASIS_NATIVE, 1),
                                       dt = Rec(SPECTRAL_SOURCE_DISPLAY_TYPE, FIT_BASIS_NATIVE, 0);
        struct { const SpectralCorrectionRecord* rec; bool path, resyncs, selected, want; const char* what; } rows[] = {
            { &none, false, true,  false, false, "nothing" },
            { &none, true,  true,  false, true,  "a stored path, no record" },
            { &file, false, true,  false, true,  "FILE record, i1d3" },
            { &file, false, false, false, true,  "FILE record, Spyder" },
            { &dt,   false, true,  true,  false, "Display Type record, its entry selected, i1d3 (the list removes it)" },
            { &dt,   true,  true,  true,  false, "the same with a stored path (the next Init derives it again)" },
            { &dt,   false, true,  false, true,  "Display Type record, entry not selected (gone, or a plain type)" },
            { &dt,   false, false, false, true,  "Display Type record, a meter that never resyncs, or none" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
            if (SpectralClearAllowed(*rows[i].rec, rows[i].path, rows[i].resyncs, rows[i].selected) != rows[i].want)
                Fail("T45 (f) %s: got %d", rows[i].what, (int)!rows[i].want);
    }

    // (g) PlainDisplayTypeEntry (R5)
    static void CheckPlainEntry()
    {
        std::vector<bool> list;
        list.push_back(false); list.push_back(false); list.push_back(true); list.push_back(true);
        struct { int stored, want; const char* what; } rows[] = {
            { 1,  1, "stored plain entry" },
            { 2,  0, "stored corrected entry" },
            { 7,  0, "stored index past the end" },
            { -1, 0, "no stored entry" },
        };
        for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i)
        {
            const int got = PlainDisplayTypeEntry(rows[i].stored, list);
            if (got != rows[i].want)
                Fail("T45 (g) %s: got %d want %d", rows[i].what, got, rows[i].want);
        }
        std::vector<bool> lateFirst;
        lateFirst.push_back(true); lateFirst.push_back(false);
        if (PlainDisplayTypeEntry(0, lateFirst) != 1)
            Fail("T45 (g) the first plain entry is not entry 0");
        std::vector<bool> allCorrected(3, true), empty;
        if (PlainDisplayTypeEntry(0, allCorrected) != -1 || PlainDisplayTypeEntry(0, empty) != -1)
            Fail("T45 (g) a list with no plain entry");
    }

    // (h) r2#6: identity is the content. A rewrite with the same size and the same
    // modification time (what robocopy/xcopy preserve) is another file to the rule,
    // because the bytes are hashed when they are used.
    static void CheckContentIdentity()
    {
        const char* tmp = "t45_identity.tmp";
        FILE* f = fopen(tmp, "wb");
        if (!f)
        {
            Fail("T45 (h) cannot create %s", tmp);
            return;
        }
        fwrite("CCSS-A", 1, 6, f);
        fclose(f);
        struct _stat64 st0;
        unsigned long long h0 = 0, h1 = 0;
        if (_stat64(tmp, &st0) != 0 || !Fnv1a64File(tmp, h0))
        {
            Fail("T45 (h) cannot read %s back", tmp);
            remove(tmp);
            return;
        }
        SpectralCorrectionRecord rec = Rec(SPECTRAL_SOURCE_FILE, FIT_BASIS_NATIVE, h0);
        f = fopen(tmp, "wb");
        if (f)
        {
            fwrite("CCSS-B", 1, 6, f);
            fclose(f);
        }
        struct __utimbuf64 keep;
        keep.actime = st0.st_atime;
        keep.modtime = st0.st_mtime;
        struct _stat64 st1;
        const bool same = ( _utime64(tmp, &keep) == 0 && _stat64(tmp, &st1) == 0
                         && st1.st_size == st0.st_size && st1.st_mtime == st0.st_mtime );
        if (!same)
            Fail("T45 (h) the rewrite did not keep the size and the time");
        if (!Fnv1a64File(tmp, h1) || h1 == h0)
            Fail("T45 (h) the rewritten file hashes as before: %016llx", h1);
        if (SpectralRecordFromPathFile(rec, true, h1))
            Fail("T45 (h) the rewritten file passes the path rule as the record's file");
        remove(tmp);
    }
}

static void RunT45()
{
    T45Order::CheckOrders();
    T45Order::CheckUnrecorded();
    T45Order::CheckBooking();
    T45Order::CheckPathRule();
    T45Order::CheckApplied();
    T45Order::CheckClearRule();
    T45Order::CheckPlainEntry();
    T45Order::CheckContentIdentity();
    T45Order::CheckSweep();
    T45Order::CheckSilentCommit();
}

//////////////////////////////////////////////////////////////////////////
// T47 - the Argyll sensor page's "Calibrate meter" availability rule and
// the i1Pro white tile question (libHCFR/MeterCalibrationRule.h). Pure
// assertion; no golden file; every expectation is an exact bool or enum.
//   (a) FromDriver: only a NON-DEFERRABLE available calibration counts
//       (the drivers drop the deferrable ones from inst_calt_available);
//       no calibration capability is nothing; a failed query is unknown.
//   (b) CalibrateEnabled: no meter is disabled; a Reading Type or Hi-Res
//       selection that differs from the committed one is enabled whatever
//       the driver says now; so is a driver mode another start has set;
//       otherwise the driver's answer decides, and unknown is enabled.
//   (c) AskSkipWhiteTile: only an i1Pro family meter, Hi-Res off, the
//       driver asking for the white tile, and a dark calibration available.
// The masks below are the driver's inst_cal_type bits (Tools/spectro/inst.h),
// restated: ArgyllMeterWrapper.cpp static_asserts the two the rule uses.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/MeterCalibrationRule.h"

namespace T47Cal
{
    using namespace MeterCalibrationRule;

    const unsigned int CALT_EMIS_OFFSET  = 0x00000100u;  // inst_calt_emis_offset
    const unsigned int CALT_EM_DARK      = 0x00000400u;  // inst_calt_em_dark
    const unsigned int CALT_REF_WHITE    = 0x00000020u;  // inst_calt_ref_white
    const unsigned int CALT_WAVELENGTH   = 0x00000010u;  // inst_calt_wavelength
    const unsigned int CALT_EMIS_INTTIME = 0x00100000u;  // inst_calt_emis_int_time (deferrable)
    const unsigned int CALT_REF_FREQ     = 0x00200000u;  // inst_calt_ref_freq (deferrable)

    static const char* Name(Availability a)
    {
        return a == CAL_SOME ? "SOME" : a == CAL_NONE ? "NONE" : "UNKNOWN";
    }

    static void ExpectAvail(const char* what, Availability got, Availability want)
    {
        if ( got != want )
            Fail("T47 (a) %s: got %s, want %s", what, Name(got), Name(want));
    }

    static void CheckFromDriver()
    {
        // i1d3 / Spyder on a refresh Display Type: ref_freq only (deferrable).
        ExpectAvail("refresh-only list", FromDriver(true, true, CALT_REF_FREQ), CAL_NONE);
        // i1d3 on a plain Display Type, or a driver without calibrate(): nothing.
        ExpectAvail("empty list", FromDriver(true, true, 0u), CAL_NONE);
        // i1Pro emissive spot: dark + integration time.
        ExpectAvail("i1Pro emissive", FromDriver(true, true, CALT_EM_DARK | CALT_EMIS_INTTIME), CAL_SOME);
        // i1Pro 2: wavelength + dark.
        ExpectAvail("i1Pro 2 emissive", FromDriver(true, true, CALT_WAVELENGTH | CALT_EM_DARK), CAL_SOME);
        // SpyderX, not ambient: black offset.
        ExpectAvail("SpyderX display", FromDriver(true, true, CALT_EMIS_OFFSET), CAL_SOME);
        // Only deferrable ones, both kinds.
        ExpectAvail("deferrable only", FromDriver(true, true, CALT_REF_FREQ | CALT_EMIS_INTTIME), CAL_NONE);
        // No calibration capability: CalibrateDevice stops with "No Cals found".
        ExpectAvail("no capability", FromDriver(true, false, CALT_EM_DARK), CAL_NONE);
        // A failed query says nothing, whatever the mask holds.
        ExpectAvail("failed query", FromDriver(false, true, 0u), CAL_UNKNOWN);
        ExpectAvail("failed query, mask set", FromDriver(false, false, CALT_EM_DARK), CAL_UNKNOWN);
        // The mask is exactly inst_calt_n_dfrble_mask: its lowest and highest bits count,
        // the pseudo-types below it and the deferrable ones above it do not.
        ExpectAvail("lowest non-deferrable bit", FromDriver(true, true, 0x00000010u), CAL_SOME);
        ExpectAvail("highest non-deferrable bit", FromDriver(true, true, 0x00008000u), CAL_SOME);
        ExpectAvail("pseudo-type bits", FromDriver(true, true, 0x00000003u), CAL_NONE);
        ExpectAvail("deferrable mask", FromDriver(true, true, 0x00f00000u), CAL_NONE);
    }

    static void ExpectEnabled(const char* what, bool got, bool want)
    {
        if ( got != want )
            Fail("T47 (b) %s: got %s, want %s", what, got ? "enabled" : "disabled", want ? "enabled" : "disabled");
    }

    static void CheckCalibrateEnabled()
    {
        // No meter: disabled, whatever else holds (#256).
        ExpectEnabled("no meter", CalibrateEnabled(false, 0, false, 0, false, true, CAL_SOME), false);
        ExpectEnabled("no meter, settings differ", CalibrateEnabled(false, 2, true, 0, false, false, CAL_UNKNOWN), false);
        // Same selections, the driver's mode is the sensor's: the driver decides.
        ExpectEnabled("same, NONE", CalibrateEnabled(true, 0, false, 0, false, true, CAL_NONE), false);
        ExpectEnabled("same, SOME", CalibrateEnabled(true, 0, false, 0, false, true, CAL_SOME), true);
        ExpectEnabled("same, UNKNOWN", CalibrateEnabled(true, 0, false, 0, false, true, CAL_UNKNOWN), true);
        ExpectEnabled("same Hi-Res on, NONE", CalibrateEnabled(true, 1, true, 1, true, true, CAL_NONE), false);
        // A selection not committed yet: the commit Inits into another mode, which the
        // live answer does not describe - enabled even when the current mode has nothing.
        ExpectEnabled("Reading Type differs", CalibrateEnabled(true, 2, false, 0, false, true, CAL_NONE), true);
        ExpectEnabled("Reading Type back to display", CalibrateEnabled(true, 0, false, 2, false, true, CAL_NONE), true);
        ExpectEnabled("Hi-Res turned on", CalibrateEnabled(true, 0, true, 0, false, true, CAL_NONE), true);
        ExpectEnabled("Hi-Res turned off", CalibrateEnabled(true, 0, false, 0, true, true, CAL_NONE), true);
        ExpectEnabled("empty Reading Type list (CB_ERR)", CalibrateEnabled(true, 0xFFFFFFFFu, false, 0, false, true, CAL_NONE), true);
        // Another document's start set the driver's mode since this sensor's Init.
        ExpectEnabled("mode set by another start", CalibrateEnabled(true, 0, false, 0, false, false, CAL_NONE), true);
    }

    static void ExpectAsk(const char* what, bool got, bool want)
    {
        if ( got != want )
            Fail("T47 (c) %s: got %s, want %s", what, got ? "asks" : "no question", want ? "asks" : "no question");
    }

    static void CheckAskSkipWhiteTile()
    {
        const unsigned int i1Pro2List = CALT_WAVELENGTH | CALT_EM_DARK | CALT_EMIS_INTTIME;
        ExpectAsk("i1Pro 2, Hi-Res off, tile asked", AskSkipWhiteTile(true, false, true, i1Pro2List), true);
        ExpectAsk("i1Pro, hi-res fine cal pending, Hi-Res off", AskSkipWhiteTile(true, false, true, CALT_REF_WHITE | CALT_EM_DARK), true);
        ExpectAsk("Hi-Res on", AskSkipWhiteTile(true, true, true, i1Pro2List), false);
        ExpectAsk("driver asks a dark calibration first", AskSkipWhiteTile(true, false, false, CALT_EM_DARK), false);
        ExpectAsk("no dark calibration on its own", AskSkipWhiteTile(true, false, true, CALT_WAVELENGTH), false);
        ExpectAsk("not an i1Pro", AskSkipWhiteTile(false, false, true, i1Pro2List), false);
    }
}

static void RunT47()
{
    printf("T47 meter calibration availability rule...\n");
    T47Cal::CheckFromDriver();
    T47Cal::CheckCalibrateEnabled();
    T47Cal::CheckAskSkipWhiteTile();
}

// =============================================================================
// T51 - the gray scale's 100% white (libHCFR GrayScaleWhite, Kyle 2026-11-10):
// the measured top gray reading when the series is non-empty and that reading
// is valid, else the on/off white as stored. The fallback cases pass an
// explicit on/off value (in a document it is the stored on/off white, the valid
// placeholder on a new one). Pure assertions.
// =============================================================================
// T51: a top recognized as a placeholder (here: exactly Y 120, the shape of the
// constructor's prime-white placeholder at TargetMaxL 120) is no top.
static bool T51IsPlaceholder(const CColor& c)
{
    return c.GetY() == 120.0 && c.GetX() == 114.0564 && c.GetZ() == 130.6596;
}

static void RunT51()
{
    printf("T51 gray scale 100%% white: measured top, else the on/off white...\n");
    const CColor onoff(95.0, 100.0, 108.0);			// a contrast-measured white
    CColor grays[3] = { CColor(0.1, 0.1, 0.1), CColor(50.0, 52.0, 56.0), CColor(97.0, 102.0, 110.0) };
    // valid top: the top, not the on/off white (they differ: 102 against 100)
    CColor w = GrayScaleWhite(grays, 3, onoff);
    if (w.GetY() != 102.0 || w.GetX() != 97.0 || w.GetZ() != 110.0)
        Fail("T51 valid gray top: Y %.17g, expected the top's 102", w.GetY());
    // a one-point series is its own top
    w = GrayScaleWhite(grays + 1, 1, onoff);
    if (w.GetY() != 52.0)
        Fail("T51 one-point series: Y %.17g, expected 52", w.GetY());
    // invalid top: the on/off white
    CColor withBadTop[3] = { grays[0], grays[1], noDataColor };
    w = GrayScaleWhite(withBadTop, 3, onoff);
    if (w.GetY() != 100.0)
        Fail("T51 invalid gray top: Y %.17g, expected the on/off white's 100", w.GetY());
    // empty series, and no array at all: the on/off white
    w = GrayScaleWhite(grays, 0, onoff);
    if (w.GetY() != 100.0)
        Fail("T51 empty series: Y %.17g, expected the on/off white's 100", w.GetY());
    w = GrayScaleWhite(NULL, 3, onoff);
    if (w.GetY() != 100.0)
        Fail("T51 no readings: Y %.17g, expected the on/off white's 100", w.GetY());
    // both invalid: the on/off white as given (invalid), never a reading
    w = GrayScaleWhite(withBadTop, 3, noDataColor);
    if (w.isValid())
        Fail("T51 invalid top and invalid on/off white: a valid white came back");
    // only the top is looked at: a valid slot below an invalid top is not taken
    w = GrayScaleWhite(withBadTop, 3, onoff);
    if (w.GetY() == 52.0)
        Fail("T51 an inner slot stood in for an invalid top");
    // a valid top whose Y is 0 or not finite is no white: the on/off white
    // (the white test GetColorDEWhiteY and NearChartWhite apply)
    CColor zeroTop[3] = { grays[0], grays[1], CColor(0.0, 0.0, 0.0) };
    CColor nanTop[3] = { grays[0], grays[1], CColor(97.0, std::numeric_limits<double>::quiet_NaN(), 110.0) };
    CColor negTop[3] = { grays[0], grays[1], CColor(97.0, -0.5, 110.0) };
    // (isValid accepts any component > -1, NaN fails it; -0.5 and +inf pass it, so
    // these two exercise the finite / > 0 test itself)
    CColor infTop[3] = { grays[0], grays[1], CColor(97.0, std::numeric_limits<double>::infinity(), 110.0) };
    if (GrayScaleWhite(zeroTop, 3, onoff).GetY() != 100.0)
        Fail("T51 gray top with Y 0: Y %.17g, expected the on/off white's 100", GrayScaleWhite(zeroTop, 3, onoff).GetY());
    if (GrayScaleWhite(nanTop, 3, onoff).GetY() != 100.0)
        Fail("T51 gray top with Y NaN: Y %.17g, expected the on/off white's 100", GrayScaleWhite(nanTop, 3, onoff).GetY());
    if (GrayScaleWhite(negTop, 3, onoff).GetY() != 100.0)
        Fail("T51 gray top with Y < 0: Y %.17g, expected the on/off white's 100", GrayScaleWhite(negTop, 3, onoff).GetY());
    if (GrayScaleWhite(infTop, 3, onoff).GetY() != 100.0)
        Fail("T51 gray top with Y +inf: Y %.17g, expected the on/off white's 100", GrayScaleWhite(infTop, 3, onoff).GetY());
    // a placeholder-shaped top with a measured on/off white: the on/off white;
    // the same top without the predicate is taken (it is valid with Y > 0)
    CColor phTop[3] = { grays[0], grays[1], CColor(114.0564, 120.0, 130.6596) };
    if (GrayScaleWhite(phTop, 3, onoff, T51IsPlaceholder).GetY() != 100.0)
        Fail("T51 placeholder top: Y %.17g, expected the on/off white's 100", GrayScaleWhite(phTop, 3, onoff, T51IsPlaceholder).GetY());
    if (GrayScaleWhite(phTop, 3, onoff).GetY() != 120.0)
        Fail("T51 placeholder-shaped top without a predicate: not taken");
    if (GrayScaleWhite(grays, 3, onoff, T51IsPlaceholder).GetY() != 102.0)
        Fail("T51 a measured top was refused by the placeholder predicate");
    // GrayScaleBlack, the twin: the measured 0% reading when valid with a finite
    // Y (Y 0 is a black), else the on/off black as given
    const CColor onoffBlack(0.30, 0.31, 0.33);
    CColor b = GrayScaleBlack(grays, 3, onoffBlack);
    if (b.GetY() != 0.1)
        Fail("T51 valid gray 0%%: Y %.17g, expected the 0%% reading's 0.1", b.GetY());
    CColor zeroBlack[3] = { CColor(0.0, 0.0, 0.0), grays[1], grays[2] };
    if (GrayScaleBlack(zeroBlack, 3, onoffBlack).GetY() != 0.0)
        Fail("T51 gray 0%% with Y 0: not taken as the black");
    CColor badBlack[3] = { noDataColor, grays[1], grays[2] };
    if (GrayScaleBlack(badBlack, 3, onoffBlack).GetY() != 0.31)
        Fail("T51 invalid gray 0%%: Y %.17g, expected the on/off black's 0.31", GrayScaleBlack(badBlack, 3, onoffBlack).GetY());
    CColor nanBlack[3] = { CColor(0.3, std::numeric_limits<double>::quiet_NaN(), 0.3), grays[1], grays[2] };
    if (GrayScaleBlack(nanBlack, 3, onoffBlack).GetY() != 0.31)
        Fail("T51 gray 0%% with Y NaN: Y %.17g, expected the on/off black's 0.31", GrayScaleBlack(nanBlack, 3, onoffBlack).GetY());
    CColor infBlack[3] = { CColor(0.3, std::numeric_limits<double>::infinity(), 0.3), grays[1], grays[2] };
    if (GrayScaleBlack(infBlack, 3, onoffBlack).GetY() != 0.31)
        Fail("T51 gray 0%% with Y +inf: Y %.17g, expected the on/off black's 0.31", GrayScaleBlack(infBlack, 3, onoffBlack).GetY());
    if (GrayScaleBlack(grays, 0, onoffBlack).GetY() != 0.31 || GrayScaleBlack(NULL, 3, onoffBlack).GetY() != 0.31)
        Fail("T51 empty series or no readings: not the on/off black");
}

//////////////////////////////////////////////////////////////////////////
// T50 - a failed reading never becomes data (libHCFR/FailedReadingRule.h).
// Pure assertion; no golden file; every expectation is exact (XYZ copies
// compared bit for bit, bools, enums, counts).
//   (a) The sweep slot rule, through a model of the Measure.cpp sweep shape:
//       read into the buffer, KeepPassedReading against the document's slot,
//       the live write, the Abort / Retry / Ignore box, Abort returning before
//       the commit loop that copies the buffer into the document and stamps
//       this sweep's lux, skipping every slot KeptSlots noted. A failing
//       patch answered Abort or Ignore leaves the slot's previous reading, on
//       a document with one and on one without (the placeholder stays), with
//       its own lux or none; Abort also leaves every later slot; Retry stores
//       the second read.
//   (b) FreeMeasureOutcome (CMeasure::AddMeasurement): a passed reading is
//       appended, Retry reads again, Ignore and Abort append nothing.
//   (a2) The same with the gray sweep's derived fields: a new document's top
//       placeholder is not a previous reading (PreviousReading), and a kept
//       slot is skipped by the commit, so nothing is derived from it: neither
//       the on/off white nor its flag, nor an on/off black a primaries run
//       measured.
//   (c) GammaFitNoBlack (ComputeGammaAndOffset): an invalid black stops only the
//       relative offset's fit (type 1), with gamma 1.0 and the configured offset
//       (ConfiguredGammaOffset: type 2 0.099 or sRGB 0.055, type 3 the manual
//       one, else 0); every other type fits, and MeanPointGamma gives a
//       synthetic 2.4 power law back to 1e-12 with the black failed. A caller
//       takes the fit only when there is one (FittedGammaOr), and the one black
//       predicate (HoldsReading) refuses a failed and a placeholder black.
//   (d) AnyHeldReading: the charts draw when any slot holds a reading, not
//       only when slot 0 is valid; a new document's placeholder white in the
//       top slot is not a reading.
//   (e) AfterCalibration, through a model of the Argyll read loop
//       (CArgyllSensor::MeasureColorInternal, Calibrate reporting success): a
//       read that asks for calibration right after ONE Calibrate attempt fails,
//       with "still needs calibration" when a calibration ran and "no
//       calibration available" when the driver had none to run; a position
//       prompt in between does not clear the attempt (AttemptAfterRead), only a
//       reading does. Not covered: the out parameter
//       through which CalibrateDevice says whether a calibration ran
//       (ArgyllSensor.cpp, needs a driver).
// Main's behavior (the sweeps store before the test, Retry and Ignore append
// a free measure, no black guard, the slot 0 gate, calibrate again) fails
// (a) on the document with a previous reading, and (b) to (e); so do the
// round-2 cases (lux of a kept slot, offset 0 under the guard, the placeholder
// counted as a reading).
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/FailedReadingRule.h"

namespace T50Fail
{
    using namespace FailedReadingRule;

    // One read of a patch: what the sensor returns, and its verdict.
    struct Read
    {
        CColor color;
        bool passed;
    };

    static CColor Reading(double v) { return CColor(v, v + 1.0, v + 2.0); }

    static bool Same(const CColor& a, const CColor& b)
    {
        return a.GetX() == b.GetX() && a.GetY() == b.GetY() && a.GetZ() == b.GetZ();
    }

    static const char* AnswerName(Answer a)
    {
        return a == ANSWER_ABORT ? "Abort" : a == ANSWER_RETRY ? "Retry" : "Ignore";
    }

    // reads[i]: the successive reads of patch i (a Retry takes the next one).
    // Returns false on Abort (the commit loop never runs), true at the end.
    // The luxmeter value the model's commit stamps on every slot it copies.
    static const double SweepLux = 777.0;

    static bool Sweep(std::vector<CColor>& doc, const std::vector<std::vector<Read> >& reads, Answer answer)
    {
        std::vector<CColor> measured(doc.size(), noDataColor);
        std::vector<size_t> next(doc.size(), 0);
        KeptSlots kept((int)doc.size());
        for (int i = 0; i < (int)doc.size(); i++)
        {
            if (next[i] >= reads[i].size())
            {
                Fail("T50 (a) model: patch %d ran out of reads", i);
                return false;
            }
            const Read& r = reads[i][next[i]++];
            measured[i] = r.color;
            if (kept.Note(i, KeepPassedReading(measured[i], doc[i], r.passed)))
                doc[i] = measured[i];                   // the live write: a passed reading only
            if (!r.passed)
            {
                if (answer == ANSWER_ABORT)
                    return false;
                if (answer == ANSWER_RETRY)
                    i--;
            }
        }
        for (int i = 0; i < (int)doc.size(); i++)      // the commit loop, with its lux stamp
        {
            if (kept.IsKept(i))
                continue;                               // a kept slot is not written
            doc[i] = measured[i];
            doc[i].SetLuxValue(SweepLux);
        }
        return true;
    }

    static void ExpectSlots(const char* what, int failing, Answer answer,
                            const std::vector<CColor>& doc, const std::vector<CColor>& want)
    {
        for (size_t i = 0; i < want.size(); i++)
            if (!Same(doc[i], want[i]))
                Fail("T50 (a) %s, patch %d fails, %s: slot %d holds (%g, %g, %g), want (%g, %g, %g)",
                     what, failing, AnswerName(answer), (int)i, doc[i].GetX(), doc[i].GetY(), doc[i].GetZ(),
                     want[i].GetX(), want[i].GetY(), want[i].GetZ());
    }

    static void CheckSweep()
    {
        const int N = 5;
        const int failing[] = { 0, 2, 4 };
        const Answer answers[] = { ANSWER_ABORT, ANSWER_IGNORE, ANSWER_RETRY };
        for (int f = 0; f < 3; f++)
        {
            const int K = failing[f];
            // Every patch reads Reading(10 (i+1)); patch K fails once first (a failed
            // reading is noDataColor, CSensor::MeasureColor).
            std::vector<std::vector<Read> > reads(N);
            for (int i = 0; i < N; i++)
            {
                if (i == K)
                {
                    Read bad = { noDataColor, false };
                    reads[i].push_back(bad);
                }
                Read good = { Reading(10.0 * (i + 1)), true };
                reads[i].push_back(good);
            }
            for (int d = 0; d < 2; d++)
            {
                const bool hasPrevious = (d == 0);
                std::vector<CColor> before;
                for (int i = 0; i < N; i++)
                {
                    before.push_back(hasPrevious ? Reading(1000.0 + i) : noDataColor);
                    if (hasPrevious && (i % 2) == 0)
                        before[i].SetLuxValue(5.0 + i);     // even slots carry their own lux
                }
                const char* what = hasPrevious ? "document with a previous reading" : "document without one";
                for (int a = 0; a < 3; a++)
                {
                    std::vector<CColor> doc = before;
                    const bool completed = Sweep(doc, reads, answers[a]);
                    std::vector<CColor> want;
                    for (int i = 0; i < N; i++)
                    {
                        if (answers[a] == ANSWER_RETRY || i < K)
                            want.push_back(Reading(10.0 * (i + 1)));
                        else if (i == K || answers[a] == ANSWER_ABORT)
                            want.push_back(before[i]);
                        else
                            want.push_back(Reading(10.0 * (i + 1)));
                    }
                    if (completed != (answers[a] != ANSWER_ABORT))
                        Fail("T50 (a) %s, patch %d fails, %s: sweep %s", what, K, AnswerName(answers[a]),
                             completed ? "completed" : "stopped");
                    ExpectSlots(what, K, answers[a], doc, want);
                    // The lux: a kept slot keeps its own (or none), every slot the commit
                    // stored a passed reading in carries this sweep's.
                    if (completed)
                        for (int i = 0; i < N; i++)
                        {
                            const bool keptSlot = (answers[a] == ANSWER_IGNORE && i == K);
                            const bool wantLux = keptSlot ? before[i].HasLuxValue() : true;
                            const double wantValue = keptSlot ? (wantLux ? before[i].GetLuxValue() : 0.0) : SweepLux;
                            if (doc[i].HasLuxValue() != wantLux || (wantLux && doc[i].GetLuxValue() != wantValue))
                                Fail("T50 (a) %s, patch %d fails, %s: slot %d lux %s %g, want %s %g", what, K,
                                     AnswerName(answers[a]), i, doc[i].HasLuxValue() ? "set" : "none",
                                     doc[i].HasLuxValue() ? doc[i].GetLuxValue() : 0.0, wantLux ? "set" : "none", wantValue);
                        }
                    // Never data: no slot holds the failed reading unless it held the
                    // placeholder before.
                    for (int i = 0; i < N; i++)
                        if (!doc[i].isValid() && before[i].isValid())
                            Fail("T50 (a) %s, patch %d fails, %s: slot %d lost its reading to the failed one",
                                 what, K, AnswerName(answers[a]), i);
                }
            }
        }
    }

    // The AddMeasurement loop. Returns the number of reads taken.
    static int FreeMeasure(std::vector<CColor>& list, const std::vector<Read>& reads, Answer answer)
    {
        int n = 0;
        for (;;)
        {
            if (n >= (int)reads.size())
            {
                Fail("T50 (b) model ran out of reads");
                return n;
            }
            const Read& r = reads[n++];
            FreeMeasureStep step = FreeMeasureOutcome(r.passed, answer);
            if (step == FREE_READ_AGAIN)
                continue;
            if (step == FREE_APPEND)
                list.push_back(r.color);
            return n;
        }
    }

    static void CheckFreeMeasure()
    {
        const Read good = { Reading(42.0), true };
        const Read bad = { noDataColor, false };
        const Answer answers[] = { ANSWER_ABORT, ANSWER_IGNORE, ANSWER_RETRY };
        for (int a = 0; a < 3; a++)
        {
            std::vector<CColor> list(1, Reading(7.0));
            std::vector<Read> reads(1, good);
            int n = FreeMeasure(list, reads, answers[a]);
            if (n != 1 || list.size() != 2 || !Same(list[1], good.color))
                Fail("T50 (b) passed reading, %s: %d reads, %d entries, want 1 read and the reading appended",
                     AnswerName(answers[a]), n, (int)list.size());
        }
        {
            std::vector<CColor> list(1, Reading(7.0));
            std::vector<Read> reads;
            reads.push_back(bad);
            reads.push_back(good);
            int n = FreeMeasure(list, reads, ANSWER_RETRY);
            if (n != 2 || list.size() != 2 || !Same(list[1], good.color))
                Fail("T50 (b) failed then passed, Retry: %d reads, %d entries, want 2 reads and the second appended",
                     n, (int)list.size());
        }
        const Answer leave[] = { ANSWER_ABORT, ANSWER_IGNORE };
        for (int a = 0; a < 2; a++)
        {
            std::vector<CColor> list(1, Reading(7.0));
            std::vector<Read> reads(1, bad);
            int n = FreeMeasure(list, reads, leave[a]);
            if (n != 1 || list.size() != 1 || !Same(list[0], Reading(7.0)))
                Fail("T50 (b) failed reading, %s: %d reads, %d entries, want 1 read and nothing appended",
                     AnswerName(leave[a]), n, (int)list.size());
        }
    }

    static void CheckGammaGuard()
    {
        // The offset the configuration sets: never fitted, so the guard keeps it.
        struct { int type; bool sRGB; double manual; double want; } offsets[] = {
            { 0, false, 0.07, 0.0 }, { 1, false, 0.07, 0.0 },
            { 2, false, 0.07, 0.099 }, { 2, true, 0.07, 0.055 },
            { 3, false, 0.07, 0.07 }, { 4, false, 0.07, 0.0 },
            { 5, false, 0.07, 0.0 }, { 7, false, 0.07, 0.0 } };
        for (int k = 0; k < (int)(sizeof(offsets) / sizeof(offsets[0])); k++)
        {
            double configured = ConfiguredGammaOffset(offsets[k].type, offsets[k].sRGB, offsets[k].manual);
            if (configured != offsets[k].want)
                Fail("T50 (c) offset type %d%s: configured offset %g, want %g", offsets[k].type,
                     offsets[k].sRGB ? " sRGB" : "", configured, offsets[k].want);
            // Only the relative offset (type 1) reads the black: an invalid one stops
            // that fit alone; every other type fits as usual.
            const bool wantStopped = (offsets[k].type == 1);
            double gamma = 2.4, offset = 0.5;
            const bool stopped = GammaFitNoBlack(false, offsets[k].type, configured, &gamma, &offset);
            if (stopped != wantStopped)
                Fail("T50 (c) offset type %d, invalid black: the fit %s, want it %s", offsets[k].type,
                     stopped ? "is stopped" : "goes ahead", wantStopped ? "stopped" : "to go ahead");
            if (stopped && (gamma != 1.0 || offset != offsets[k].want))
                Fail("T50 (c) offset type %d%s, invalid black: gamma %g offset %g, want 1 and the configured %g",
                     offsets[k].type, offsets[k].sRGB ? " sRGB" : "", gamma, offset, offsets[k].want);
            if (!stopped && (gamma != 2.4 || offset != 0.5))
                Fail("T50 (c) offset type %d, invalid black, fit goes ahead: outputs changed to %g, %g",
                     offsets[k].type, gamma, offset);
        }
        for (int type = 0; type <= 7; type++)
        {
            double gamma = 2.4, offset = 0.099;
            if (GammaFitNoBlack(true, type, 0.0, &gamma, &offset))
                Fail("T50 (c) offset type %d, valid black: the fit is stopped", type);
            if (gamma != 2.4 || offset != 0.099)
                Fail("T50 (c) offset type %d, valid black: outputs changed to %g, %g", type, gamma, offset);
        }

        // The fit itself on a synthetic 21-point power law of gamma 2.4 with a
        // failed black (slot 0 FX_NODATA): type 0 reads no black, so the guard
        // lets it through and MeanPointGamma (the loop ComputeGammaAndOffset runs,
        // points 1 .. 18) gives 2.4 back to 1e-12.
        const int N = 21;
        double x[N], lum[N];
        for (int i = 0; i < N; i++)
        {
            x[i] = i / 20.0;
            lum[i] = pow(x[i], 2.4);
        }
        lum[0] = -99999.99;   // the failed black's relative luminance (white 1)
        double gamma = 1.0, offset = 0.0;
        if (GammaFitNoBlack(false, 0, 0.0, &gamma, &offset))
            Fail("T50 (c) synthetic series, type 0, invalid black: the fit is stopped (gamma %g)", gamma);
        else
        {
            if (!MeanPointGamma(N, lum, [&](int i) { return log(lum[i]) / log(x[i]); }, &gamma))
                Fail("T50 (c) synthetic series, type 0, invalid black: no fit");
            if (fabs(gamma - 2.4) > 1e-12)
                Fail("T50 (c) synthetic series, type 0, invalid black: gamma %.15g, want 2.4 (1e-12)", gamma);
        }
        // A caller takes the fit only when there is one: no fit keeps its own
        // fallback (m_GammaRef), never the no-fit 1.0 as a target gamma.
        if (FittedGammaOr(false, NoFitGamma, 2.4) != 2.4)
            Fail("T50 (c) no fit: the caller's gamma is %g, want its fallback 2.4", FittedGammaOr(false, NoFitGamma, 2.4));
        if (FittedGammaOr(true, 2.31, 2.4) != 2.31)
            Fail("T50 (c) a fit: the caller's gamma is %g, want the fit 2.31", FittedGammaOr(true, 2.31, 2.4));
        // The one black predicate (the fit and every black-compensation target): a
        // failed black and a constructor placeholder black hold no reading.
        const CColor placeholderBlack(0.5 * 0.95047, 0.5, 0.5 * 1.08833);     // PlaceholderOnOffBlack
        auto isPlaceholder = [](const CColor& c)
        {
            if (!c.isValid() || c.HasRawXYZValue())
                return false;
            double y = c.GetY();
            return y > 0.0 && fabs(c.GetZ() - y * 1.08833) <= 1e-9 * y && fabs(c.GetX() - y * 0.95047) <= 1e-9 * y;
        };
        if (HoldsReading(noDataColor, isPlaceholder))
            Fail("T50 (c) the black predicate: a failed black holds a reading");
        if (HoldsReading(placeholderBlack, isPlaceholder))
            Fail("T50 (c) the black predicate: the constructor's placeholder black holds a reading");
        CColor measuredBlack = Reading(0.05);
        measuredBlack.SetRawXYZValue(measuredBlack.GetXYZValue());
        if (!HoldsReading(measuredBlack, isPlaceholder))
            Fail("T50 (c) the black predicate: a measured black holds no reading");
        // Points without light are left out of the mean; none at all is no fit.
        double dark[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
        double none = -1.0;
        if (MeanPointGamma(5, dark, [](int) { return 99.0; }, &none))
            Fail("T50 (c) no point with light: reported as a fit (mean %g)", none);
        // The user's black override is a reading by decision: at 0 cd/m2 (an
        // OLED) it has the all-zero placeholder's value and still holds one.
        const CColor zeroBlack(0.0, 0.0, 0.0);
        auto isZeroPlaceholder = [](const CColor& c) { return !c.HasRawXYZValue() && c.GetX() == 0.0 && c.GetY() == 0.0 && c.GetZ() == 0.0; };
        if (!HoldsBlackReading(zeroBlack, true, isZeroPlaceholder))
            Fail("T50 (c) the user's 0 cd/m2 black override: holds no reading");
        if (HoldsBlackReading(zeroBlack, false, isZeroPlaceholder))
            Fail("T50 (c) the all-zero black placeholder without the override: holds a reading");
        if (HoldsBlackReading(noDataColor, true, isZeroPlaceholder))
            Fail("T50 (c) a failed black with the override on: holds a reading");
    }

    // A reading as this build takes it: with its raw XYZ.
    static CColor Measured(double v)
    {
        CColor c = Reading(v);
        c.SetRawXYZValue(c.GetXYZValue());
        return c;
    }

    // CMeasure::IsRawlessPlaceholder's top-gray rule, restated (the app passes
    // the real one): no raw value and the constructor's exact D65 ratios.
    static bool IsPlaceholder(const CColor& c)
    {
        if (!c.isValid() || c.HasRawXYZValue())
            return false;
        double y = c.GetY();
        return y > 0.0 && fabs(c.GetX() - y * 0.95047) <= 1e-9 * y && fabs(c.GetZ() - y * 1.08883) <= 1e-9 * y;
    }

    static bool AnyValid(const std::vector<CColor>& v)
    {
        return AnyHeldReading((int)v.size(), [&v](int i) { return v[i]; },
                              [](const CColor& c) { return IsPlaceholder(c); });
    }

    static void CheckChartGate()
    {
        // The constructor's top gray slot (PlaceholderPrimeWhite at m_TargetMaxL 100).
        const CColor placeholder(95.047, 100.0, 108.883);
        if (!IsPlaceholder(placeholder))
            Fail("T50 (d) model: the placeholder white is not recognised");
        std::vector<CColor> newDocument(21, noDataColor);
        newDocument[20] = placeholder;
        if (AnyValid(newDocument))
            Fail("T50 (d) a new document (only the placeholder white in the top slot): the chart draws");
        std::vector<CColor> placeholderAndOne(21, noDataColor);
        placeholderAndOne[20] = placeholder;
        placeholderAndOne[5] = Measured(5.0);
        if (!AnyValid(placeholderAndOne))
            Fail("T50 (d) one reading beside the placeholder white: the chart is hidden");
        std::vector<CColor> blackFailed(3, Measured(5.0));
        blackFailed[0] = noDataColor;
        if (!AnyValid(blackFailed))
            Fail("T50 (d) an invalid black with valid points: the chart is hidden");
        std::vector<CColor> midFailed(3, Measured(5.0));
        midFailed[1] = noDataColor;
        if (!AnyValid(midFailed))
            Fail("T50 (d) an invalid mid point: the chart is hidden");
        std::vector<CColor> lastOnly(3, noDataColor);
        lastOnly[2] = Measured(5.0);
        if (!AnyValid(lastOnly))
            Fail("T50 (d) only the last slot valid: the chart is hidden");
        std::vector<CColor> none(3, noDataColor);
        if (AnyValid(none))
            Fail("T50 (d) no valid slot: the chart draws");
        std::vector<CColor> empty;
        if (AnyValid(empty))
            Fail("T50 (d) no slot at all: the chart draws");
    }

    // A gray sweep's derived fields (CMeasure::MeasureGrayScale's commit): the
    // on/off white from the top slot with its "measured" flag, the on/off black
    // from slot 0.
    struct Derived
    {
        CColor white;
        bool whiteMeasured;
        CColor black;
    };

    // The MeasureGrayScale shape with its derived fields: the previous reading
    // through PreviousReading (a placeholder is not one), and a commit that
    // skips a kept slot and derives nothing from it.
    static void SweepGray(std::vector<CColor>& gray, Derived& dv, const std::vector<std::vector<Read> >& reads, Answer answer)
    {
        const int n = (int)gray.size();
        std::vector<CColor> measured(n, noDataColor);
        std::vector<size_t> next(n, 0);
        KeptSlots kept(n);
        for (int i = 0; i < n; i++)
        {
            const Read& r = reads[i][next[i]++];
            measured[i] = r.color;
            if (kept.Note(i, KeepPassedReading(measured[i],
                                               PreviousReading(gray[i], noDataColor, [](const CColor& c) { return IsPlaceholder(c); }),
                                               r.passed)))
                gray[i] = measured[i];                  // the live write: a passed reading only
            if (!r.passed)
            {
                if (answer == ANSWER_ABORT)
                    return;
                if (answer == ANSWER_RETRY)
                    i--;
            }
        }
        for (int i = 0; i < n; i++)
            if (!kept.IsKept(i))
                gray[i] = measured[i];
        if (!kept.IsKept(n - 1))                        // derived only from a slot that passed
        {
            dv.white = measured[n - 1];
            dv.whiteMeasured = dv.white.isValid();
        }
        if (!kept.IsKept(0))
            dv.black = measured[0];
    }

    static void CheckDerived()
    {
        const int N = 5;
        const CColor placeholder(95.047, 100.0, 108.883);          // PlaceholderPrimeWhite
        const CColor onOffPlaceholder(95.047, 120.0, 108.883);     // PlaceholderOnOffWhite
        // A new document: every gray slot empty but the top one, the placeholder.
        // The top patch fails and is ignored.
        {
            std::vector<CColor> gray(N, noDataColor);
            gray[N - 1] = placeholder;
            Derived dv = { onOffPlaceholder, false, noDataColor };
            std::vector<std::vector<Read> > reads(N);
            for (int i = 0; i < N; i++)
            {
                if (i == N - 1)
                {
                    Read bad = { noDataColor, false };
                    reads[i].push_back(bad);
                }
                else
                {
                    Read good = { Measured(10.0 * (i + 1)), true };
                    reads[i].push_back(good);
                }
            }
            SweepGray(gray, dv, reads, ANSWER_IGNORE);
            // A kept slot changes nothing: the constructor's placeholder stays where
            // it was (live write included), and nothing is derived from it.
            if (!Same(gray[N - 1], placeholder))
                Fail("T50 (a2) new document, top patch ignored: the top slot changed to (%g, %g, %g), want the placeholder unchanged",
                     gray[N - 1].GetX(), gray[N - 1].GetY(), gray[N - 1].GetZ());
            if (dv.whiteMeasured)
                Fail("T50 (a2) new document, top patch ignored: the on/off white is flagged measured");
            if (!Same(dv.white, onOffPlaceholder))
                Fail("T50 (a2) new document, top patch ignored: the on/off white changed to (%g, %g, %g)",
                     dv.white.GetX(), dv.white.GetY(), dv.white.GetZ());
        }
        // A black measured by a primaries run (the on/off black), no gray black yet;
        // the gray black fails and is ignored.
        {
            std::vector<CColor> gray(N, noDataColor);
            const CColor primariesBlack = Measured(0.05);
            Derived dv = { Measured(300.0), true, primariesBlack };
            std::vector<std::vector<Read> > reads(N);
            for (int i = 0; i < N; i++)
            {
                if (i == 0)
                {
                    Read bad = { noDataColor, false };
                    reads[i].push_back(bad);
                }
                else
                {
                    Read good = { Measured(10.0 * (i + 1)), true };
                    reads[i].push_back(good);
                }
            }
            SweepGray(gray, dv, reads, ANSWER_IGNORE);
            if (!Same(dv.black, primariesBlack))
                Fail("T50 (a2) gray black ignored: the on/off black the primaries run measured became (%g, %g, %g)",
                     dv.black.GetX(), dv.black.GetY(), dv.black.GetZ());
            if (!Same(dv.white, Measured(50.0)) || !dv.whiteMeasured)
                Fail("T50 (a2) gray black ignored: the on/off white is not the new top reading");
        }
    }

    enum State { READY, NEEDS_CALIBRATION, INCORRECT_POSITION };

    enum Outcome { GOOD_READING, FAILS_STILL_NEEDS, FAILS_UNAVAILABLE, MODEL_RAN_OUT };

    static const char* OutcomeName(Outcome o)
    {
        return o == GOOD_READING ? "a reading" : o == FAILS_STILL_NEEDS ? "failed, still needs calibration"
             : o == FAILS_UNAVAILABLE ? "failed, no calibration available" : "the read loop ran out of reads";
    }

    // The CArgyllSensor::MeasureColorInternal loop with a Calibrate that always
    // reports success, and runs a calibration unless calibrationRuns is false (the
    // driver listed nothing to do).
    static Outcome ArgyllRead(const std::vector<State>& states, int& calibrations, bool calibrationRuns = true)
    {
        calibrations = 0;
        CalibrationAttempt attempt = CAL_ATTEMPT_NONE;
        size_t r = 0;
        State state = NEEDS_CALIBRATION;
        while (state != READY)
        {
            if (r >= states.size())
                return MODEL_RAN_OUT;
            state = states[r++];
            ReadAfterCalibration after = AfterCalibration(attempt, state == NEEDS_CALIBRATION);
            if (after == READ_FAILS_STILL_NEEDS)
                return FAILS_STILL_NEEDS;
            if (after == READ_FAILS_UNAVAILABLE)
                return FAILS_UNAVAILABLE;
            attempt = AttemptAfterRead(attempt, state == READY);
            if (state == NEEDS_CALIBRATION)
            {
                calibrations++;
                attempt = calibrationRuns ? CAL_ATTEMPT_RAN : CAL_ATTEMPT_RAN_NOTHING;
            }
        }
        return GOOD_READING;
    }

    static void ExpectRead(const char* what, const State* s, int n, Outcome want, int wantCals, bool calibrationRuns = true)
    {
        std::vector<State> states(s, s + n);
        int cals = -1;
        Outcome got = ArgyllRead(states, cals, calibrationRuns);
        if (got != want || cals != wantCals)
            Fail("T50 (e) %s: %s after %d Calibrate attempts, want %s after %d", what,
                 OutcomeName(got), cals, OutcomeName(want), wantCals);
    }

    static void CheckCalibration()
    {
        const State ready[] = { READY };
        ExpectRead("no calibration asked", ready, 1, GOOD_READING, 0);
        const State once[] = { NEEDS_CALIBRATION, READY };
        ExpectRead("a calibration that ran, next read fine", once, 2, GOOD_READING, 1);
        const State again[] = { NEEDS_CALIBRATION, NEEDS_CALIBRATION, READY };
        ExpectRead("a calibration that ran, the next read asks again", again, 3, FAILS_STILL_NEEDS, 1);
        const State always[] = { NEEDS_CALIBRATION, NEEDS_CALIBRATION, NEEDS_CALIBRATION, NEEDS_CALIBRATION };
        ExpectRead("a calibration that ran, every read asks", always, 4, FAILS_STILL_NEEDS, 1);
        const State between[] = { NEEDS_CALIBRATION, INCORRECT_POSITION, NEEDS_CALIBRATION, READY };
        // A position prompt between the Calibrate and the next ask does not clear
        // the attempt: a meter alternating the two cannot loop.
        ExpectRead("a position prompt between the Calibrate and the next ask", between, 4, FAILS_STILL_NEEDS, 1);
        const State alternating[] = { NEEDS_CALIBRATION, INCORRECT_POSITION, NEEDS_CALIBRATION, INCORRECT_POSITION,
                                      NEEDS_CALIBRATION, INCORRECT_POSITION, NEEDS_CALIBRATION, READY };
        ExpectRead("a meter alternating asks and position prompts", alternating, 8, FAILS_STILL_NEEDS, 1);
        const State positionThenReady[] = { NEEDS_CALIBRATION, INCORRECT_POSITION, READY };
        ExpectRead("a calibration, a position prompt, then a reading", positionThenReady, 3, GOOD_READING, 1);
        // A Calibrate the driver had nothing for: the next ask ends the reading with
        // its own reason, never another silent round (the original B5 loop).
        ExpectRead("ran nothing, the next read asks again", again, 3, FAILS_UNAVAILABLE, 1, false);
        ExpectRead("ran nothing, every read asks", always, 4, FAILS_UNAVAILABLE, 1, false);
        ExpectRead("ran nothing, next read fine", once, 2, GOOD_READING, 1, false);
    }
}

static void RunT50()
{
    printf("T50 failed reading never becomes data...\n");
    T50Fail::CheckSweep();
    T50Fail::CheckFreeMeasure();
    T50Fail::CheckGammaGuard();
    T50Fail::CheckChartGate();
    T50Fail::CheckDerived();
    T50Fail::CheckCalibration();
}

//////////////////////////////////////////////////////////////////////////
// T52 - when a sweep start asks "...? Warning: actual data will be lost..."
// (libHCFR/SweepConfirmRule.h). Pure assertion; no golden file; every
// expectation is an exact bool or bit mask.
//   (a) a series with no slots, or only noDataColor slots, holds no data;
//   (b) one reading in any slot (first, middle, last) is data;
//   (c) a placeholder is not a reading when the series names its test, and
//       is one when it does not (the constructor's gray layout: noDataColor
//       below a valid nominal top slot);
//   (d) the multi-series rule: only the series the sweep's mask names
//       count, any one of them holding data is enough, and two entries for
//       one series (the ANSI black and white) are both looked at;
//   (e) the sweep masks against a table of the slots each sweep body
//       assigns (read from Measure.cpp, lines cited), per B/W patch count;
//   (f) Confirm measures is the master switch: no data or the switch off,
//       no question (SweepStartAsks passes the switch into AskBeforeSweep);
//   (g) the black override's synthetic black in the first slot is not a
//       reading; a real black there, or the value in another slot, is.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/SweepConfirmRule.h"

namespace T52Confirm
{
    using namespace SweepConfirmRule;

    // A synthetic placeholder: valid, recognized by its exact XYZ.
    static bool IsMarker(const CColor & c)
    {
        if ( !c.isValid() )
            return false;
        ColorXYZ v = c.GetXYZValue();
        return v[0] == 1.25 && v[1] == 2.5 && v[2] == 5.0;
    }
    static CColor Marker()              { return CColor(1.25, 2.5, 5.0); }
    static CColor Reading(double y)     { return CColor(0.95 * y, y, 1.09 * y); }

    static void Expect(const char* what, bool got, bool want)
    {
        if ( got != want )
            Fail("T52 %s: got %s, want %s", what, got ? "true" : "false", want ? "true" : "false");
    }

    static void CheckSlots()
    {
        CColor none[5] = { noDataColor, noDataColor, noDataColor, noDataColor, noDataColor };
        SeriesSlots s = { S_GRAY, none, 5, NULL };
        if ( Reading(10.0).isValid() != true || noDataColor.isValid() != false || Marker().isValid() != true )
            Fail("T52 setup: Reading/Marker must be valid and noDataColor invalid");

        // (a)
        SeriesSlots empty = { S_GRAY, none, 0, NULL };
        Expect("(a) zero slots", SlotsHoldData(empty), false);
        SeriesSlots nullSlots = { S_CC24, NULL, 10, NULL };
        Expect("(a) no slot array", SlotsHoldData(nullSlots), false);
        Expect("(a) all noDataColor", SlotsHoldData(s), false);

        // (b) one reading anywhere
        const int where[3] = { 0, 2, 4 };
        for ( int k = 0; k < 3; k++ )
        {
            CColor one[5] = { noDataColor, noDataColor, noDataColor, noDataColor, noDataColor };
            one[where[k]] = Reading(42.0);
            SeriesSlots t = { S_GRAY, one, 5, NULL };
            char what[64];
            sprintf_s(what, "(b) one reading in slot %d of 5", where[k]);
            Expect(what, SlotsHoldData(t), true);
            // a count that stops before the reading does not see it
            SeriesSlots shortT = { S_GRAY, one, where[k], NULL };
            sprintf_s(what, "(b) reading in slot %d, count %d", where[k], where[k]);
            Expect(what, SlotsHoldData(shortT), false);
        }

        // (c) the constructor's gray layout: noDataColor, a valid nominal top slot
        CColor ctorGray[5] = { noDataColor, noDataColor, noDataColor, noDataColor, Marker() };
        SeriesSlots g = { S_GRAY, ctorGray, 5, IsMarker };
        Expect("(c) placeholder top slot, test named", SlotsHoldData(g), false);
        SeriesSlots gNoTest = { S_GRAY, ctorGray, 5, NULL };
        Expect("(c) placeholder top slot, no test (isValid alone)", SlotsHoldData(gNoTest), true);
        CColor allMarkers[3] = { Marker(), Marker(), Marker() };
        SeriesSlots m = { S_GRAY, allMarkers, 3, IsMarker };
        Expect("(c) placeholders only", SlotsHoldData(m), false);
        CColor measured[5] = { Reading(0.05), noDataColor, noDataColor, noDataColor, Marker() };
        SeriesSlots gm = { S_GRAY, measured, 5, IsMarker };
        Expect("(c) a reading below a placeholder", SlotsHoldData(gm), true);
        Expect("(c) IsReading placeholder", IsReading(Marker(), IsMarker), false);
        Expect("(c) IsReading reading", IsReading(Reading(1.0), IsMarker), true);
        Expect("(c) IsReading noDataColor", IsReading(noDataColor, NULL), false);
        // a white flagged measured that holds a placeholder (a version 8 file
        // loads the gray-top placeholder into the on/off white): the entry has
        // count 1 and names the test, so it is still no data
        CColor whitePh = Marker();
        SeriesSlots flaggedPh = { S_ONOFFWHITE, &whitePh, 1, IsMarker };
        Expect("(c) flagged white holding a placeholder", SlotsHoldData(flaggedPh), false);
        CColor whiteReal = Reading(110.0);
        SeriesSlots flaggedReal = { S_ONOFFWHITE, &whiteReal, 1, IsMarker };
        Expect("(c) flagged white holding a reading", SlotsHoldData(flaggedReal), true);
        SeriesSlots unflagged = { S_ONOFFWHITE, &whiteReal, 0, IsMarker };
        Expect("(c) white whose flag is clear", SlotsHoldData(unflagged), false);
    }

    static void CheckMultiSeries()
    {
        CColor gray[4]  = { noDataColor, noDataColor, noDataColor, Marker() };
        CColor prim[3]  = { noDataColor, Reading(20.0), noDataColor };
        CColor red[5]   = { noDataColor, noDataColor, noDataColor, noDataColor, noDataColor };
        CColor ansiB = noDataColor, ansiW = Reading(100.0);
        const SeriesSlots table[] =
        {
            { S_GRAY,      gray, 4, IsMarker },
            { S_PRIMARIES, prim, 3, NULL },
            { S_SAT_RED,   red,  5, NULL },
            { S_ANSI,      &ansiB, 1, NULL },
            { S_ANSI,      &ansiW, 1, NULL },
        };
        const int n = (int) (sizeof(table) / sizeof(table[0]));
        Expect("(d) gray only (placeholder)", HoldsData(S_GRAY, table, n), false);
        Expect("(d) primaries only", HoldsData(S_PRIMARIES, table, n), true);
        Expect("(d) red saturation only", HoldsData(S_SAT_RED, table, n), false);
        Expect("(d) gray + red, neither holds data", HoldsData(S_GRAY | S_SAT_RED, table, n), false);
        Expect("(d) gray + primaries, one holds data", HoldsData(S_GRAY | S_PRIMARIES, table, n), true);
        Expect("(d) a series not in the table", HoldsData(S_NEARBLACK | S_CC24, table, n), false);
        Expect("(d) empty mask", HoldsData(0u, table, n), false);
        Expect("(d) ANSI: the second entry holds the reading", HoldsData(S_ANSI, table, n), true);
        Expect("(d) empty table", HoldsData(0xFFFFFFFFu, table, 0), false);
        // a composite sweep mask sees data in any series it names
        Expect("(d) grayscale+colors over primaries data", HoldsData(GrayScaleAndColors(1), table, n), true);
        Expect("(d) all saturations over no saturation data", HoldsData(AllSaturations, table, n), false);

        // a contrast measured alone is protected from a gray scale sweep,
        // which writes the on/off pair; the simultaneous gray scale does not
        CColor onoffW = Reading(120.0);
        const SeriesSlots contrastOnly[] =
        {
            { S_GRAY,       gray,    4, IsMarker },
            { S_ONOFFWHITE, &onoffW, 1, NULL },
        };
        Expect("(d) gray scale over a lone on/off white", HoldsData(GrayScale, contrastOnly, 2), true);
        Expect("(d) simultaneous gray scale over a lone on/off white", HoldsData(SimGrayScale, contrastOnly, 2), false);
        Expect("(d) contrast over a lone on/off white", HoldsData(Contrast(true), contrastOnly, 2), true);
    }

    // The slots each sweep body assigns, read from Measure.cpp (the line
    // numbers of the writes). Written as slot names, not from the header's
    // masks, so a mask that drops or gains a slot disagrees.
    struct SlotName { const char* name; unsigned int bit; };
    static const SlotName kSlots[] = {
        { "gray", S_GRAY }, { "nb", S_NEARBLACK }, { "nw", S_NEARWHITE },
        { "prim", S_PRIMARIES }, { "sec", S_SECONDARIES }, { "pw", S_PRIMEWHITE },
        { "onoffB", S_ONOFFBLACK }, { "onoffW", S_ONOFFWHITE }, { "ansi", S_ANSI },
        { "satR", S_SAT_RED }, { "satG", S_SAT_GREEN }, { "satB", S_SAT_BLUE },
        { "satY", S_SAT_YELLOW }, { "satC", S_SAT_CYAN }, { "satM", S_SAT_MAGENTA },
        { "cc", S_CC24 } };

    static unsigned int Slots(const char* list)
    {
        unsigned int m = 0;
        std::string s(list);
        size_t i = 0;
        while ( i < s.size() )
        {
            size_t j = s.find(' ', i);
            if ( j == std::string::npos ) j = s.size();
            std::string tok = s.substr(i, j - i);
            bool found = tok.empty();
            for ( size_t k = 0; k < sizeof(kSlots) / sizeof(kSlots[0]); k++ )
                if ( tok == kSlots[k].name ) { m |= kSlots[k].bit; found = true; }
            if ( !found )
                Fail("T52 (e) table: unknown slot name '%s'", tok.c_str());
            i = j + 1;
        }
        return m;
    }

    static void ExpectMask(const char* what, unsigned int got, const char* writes)
    {
        unsigned int want = Slots(writes);
        if ( got != want )
            Fail("T52 (e) %s: header mask 0x%04X, sweep body writes 0x%04X (%s)", what, got, want, writes);
    }

    static void CheckMasks()
    {
        // MeasureGrayScale: gray 2269/2392/2394, on/off white 2406, on/off black 2416/2418.
        ExpectMask("GrayScale", GrayScale, "gray onoffW onoffB");
        // ValidateBackgroundGrayScale: gray 7614/7618/7620 only.
        ExpectMask("SimGrayScale", SimGrayScale, "gray");
        // MeasureGrayScaleAndColors: gray 2507/2737/2739, primaries 2650/2751, secondaries
        // 2652/2763, on/off white 2775, on/off black 2785/2787; white reference 2796
        // only under "m_BWColorsToAdd > 0" (2794).
        ExpectMask("GrayScaleAndColors, no B/W patch", GrayScaleAndColors(0), "gray prim sec onoffW onoffB");
        ExpectMask("GrayScaleAndColors, white patch", GrayScaleAndColors(1), "gray prim sec onoffW onoffB pw");
        ExpectMask("GrayScaleAndColors, white and black", GrayScaleAndColors(2), "gray prim sec onoffW onoffB pw");
        // ValidateBackgroundGrayScaleAndColors: gray 7985-7991, primaries 8000,
        // secondaries 8009, white reference 8017 (unconditional), on/off black 8020/8022.
        ExpectMask("SimGrayScaleAndColors", SimGrayScaleAndColors, "gray prim sec pw onoffB");
        // MeasurePrimaries: primaries 5976/6053, white reference 6065 or noDataColor 6073
        // (both branches of 6063), on/off black 6082/6084 under "> 1" (6079).
        // ValidateBackgroundPrimaries the same: 7872, 7882/7890 (7879), 7896/7898 under
        // ">= 5" steps (7893; 3 + B/W).
        ExpectMask("Primaries, no B/W patch", Primaries(0), "prim pw");
        ExpectMask("Primaries, white patch", Primaries(1), "prim pw");
        ExpectMask("Primaries, white and black", Primaries(2), "prim pw onoffB");
        // MeasureSecondaries: primaries 6176/6254, secondaries 6178/6265, white reference
        // 6277/6285 (both branches of 6275), on/off black 6294/6296 under "> 1" (6291).
        // ValidateBackgroundSecondaries: 7925, 7934, 7945/7953, 7959/7961 under ">= 8" (7956).
        ExpectMask("Secondaries, no B/W patch", Secondaries(0), "prim sec pw");
        ExpectMask("Secondaries, white patch", Secondaries(1), "prim sec pw");
        ExpectMask("Secondaries, white and black", Secondaries(2), "prim sec pw onoffB");
        // MeasurePrimarySecondarySaturationScales(TRUE): red, green, blue 5756-5760 and
        // 5872 (h < 3, 5867); the yellow/cyan/magenta writes sit under "!bPrimaryOnly" (5761).
        ExpectMask("PrimarySaturations", PrimarySaturations, "satR satG satB");
        // ... (FALSE): all six, 5756-5768 and 5872.
        ExpectMask("AllSixSaturations", AllSixSaturations, "satR satG satB satY satC satM");
        // MeasureAllSaturationScales(FALSE): six saturations 5493-5505/5614, the live CC
        // array 5445/5507/5628 and its master band 5647 (under "! bPrimaryOnly", 5641).
        ExpectMask("AllSaturations", AllSaturations, "satR satG satB satY satC satM cc");
        // MeasureContrast: on/off black 6477/6489, on/off white 6569; ANSI 6694/6806/6832
        // only inside "if(pGenerator->CanDisplayAnsiBWRects())" (6594).
        ExpectMask("Contrast, ANSI rectangles", Contrast(true), "onoffB onoffW ansi");
        ExpectMask("Contrast, no ANSI rectangles", Contrast(false), "onoffB onoffW");
        // OnMeasureFullTiltBoogie runs MeasureGrayScaleAndColors, near black (2889/3011/3013),
        // near white (3117/3204), MeasureAllSaturationScales and MeasureContrast.
        ExpectMask("FullRun, no B/W patch", FullRun(0, true),
                   "gray prim sec onoffW onoffB nb nw satR satG satB satY satC satM cc ansi");
        ExpectMask("FullRun, white patch", FullRun(1, true),
                   "gray prim sec onoffW onoffB pw nb nw satR satG satB satY satC satM cc ansi");
        ExpectMask("FullRun, white patch, no ANSI rectangles", FullRun(1, false),
                   "gray prim sec onoffW onoffB pw nb nw satR satG satB satY satC satM cc");
        const unsigned int bits[16] = { S_GRAY, S_NEARBLACK, S_NEARWHITE, S_PRIMARIES, S_SECONDARIES,
            S_PRIMEWHITE, S_ONOFFBLACK, S_ONOFFWHITE, S_ANSI, S_SAT_RED, S_SAT_GREEN, S_SAT_BLUE,
            S_SAT_YELLOW, S_SAT_CYAN, S_SAT_MAGENTA, S_CC24 };
        unsigned int seen = 0;
        for ( int k = 0; k < 16; k++ )
        {
            if ( ( seen & bits[k] ) != 0 || bits[k] == 0 || ( bits[k] & ( bits[k] - 1 ) ) != 0 )
                Fail("T52 (e) series bit %d is not a distinct single bit (0x%04X)", k, bits[k]);
            seen |= bits[k];
        }
    }

    // (g) the black override: the synthetic black (m_userBlack as the sweeps
    // copy it: same XYZ, no raw) in the first slot is not a reading; a real
    // black there is, and so is the synthetic value in any other slot
    static void CheckBlackOverride()
    {
        const CColor userBlack(0.05 * 0.95047, 0.05, 0.05 * 1.0883);   // Measure.cpp CheckBlackOverride
        CColor gray[4] = { userBlack, noDataColor, noDataColor, noDataColor };
        SeriesSlots g = { S_GRAY, gray, 4, NULL, &userBlack };
        Expect("(g) synthetic black in slot 0", SlotsHoldData(g), false);
        SeriesSlots gNo = { S_GRAY, gray, 4, NULL, NULL };
        Expect("(g) synthetic black in slot 0, no override value given", SlotsHoldData(gNo), true);

        // a real black measured before the override was switched on: raw carried
        CColor realRaw = userBlack;
        realRaw.SetRawXYZValue(ColorXYZ(0.05 * 0.95047, 0.05, 0.05 * 1.0883));
        CColor grayRaw[4] = { realRaw, noDataColor, noDataColor, noDataColor };
        SeriesSlots gr = { S_GRAY, grayRaw, 4, NULL, &userBlack };
        Expect("(g) real black (raw) in slot 0", SlotsHoldData(gr), true);
        // a raw-less real black of another value (a pre-raw file)
        CColor grayOther[4] = { Reading(0.07), noDataColor, noDataColor, noDataColor };
        SeriesSlots go = { S_GRAY, grayOther, 4, NULL, &userBlack };
        Expect("(g) another black value in slot 0", SlotsHoldData(go), true);
        // the app re-derives X and Z after the copy: same Y, other X/Z, no raw
        CColor rederived(0.047523464475027963, 0.05, 0.054448524048047453);
        CColor grayRe[4] = { rederived, noDataColor, noDataColor, noDataColor };
        SeriesSlots gre = { S_GRAY, grayRe, 4, NULL, &userBlack };
        Expect("(g) same Y, other X/Z, no raw", SlotsHoldData(gre), false);
        // one ulp away in Y is another value
        CColor nearly(0.05 * 0.95047, nextafter(0.05, 1.0), 0.05 * 1.0883);
        CColor grayNear[4] = { nearly, noDataColor, noDataColor, noDataColor };
        SeriesSlots gn = { S_GRAY, grayNear, 4, NULL, &userBlack };
        Expect("(g) Y one ulp off", SlotsHoldData(gn), true);
        // only the first slot is exempt
        CColor graySecond[4] = { noDataColor, userBlack, noDataColor, noDataColor };
        SeriesSlots g2 = { S_GRAY, graySecond, 4, NULL, &userBlack };
        Expect("(g) synthetic value in slot 1", SlotsHoldData(g2), true);
        // the slots above the black still count
        CColor grayAbove[4] = { userBlack, Reading(5.0), noDataColor, noDataColor };
        SeriesSlots ga = { S_GRAY, grayAbove, 4, NULL, &userBlack };
        Expect("(g) a reading above the synthetic black", SlotsHoldData(ga), true);

        // the on/off black: one slot
        CColor onoffSyn = userBlack;
        SeriesSlots os = { S_ONOFFBLACK, &onoffSyn, 1, NULL, &userBlack };
        Expect("(g) on/off black synthetic", SlotsHoldData(os), false);
        SeriesSlots orr = { S_ONOFFBLACK, &realRaw, 1, NULL, &userBlack };
        Expect("(g) on/off black real", SlotsHoldData(orr), true);
        Expect("(g) IsSyntheticBlack noDataColor", IsSyntheticBlack(noDataColor, userBlack), false);
        Expect("(g) IsSyntheticBlack against noDataColor", IsSyntheticBlack(userBlack, noDataColor), false);
        // the live "Use Black Level" preference: MainView writes ITS black into
        // slot 0 whatever the document flag says, and its Y can differ from the
        // document's m_userBlack (a file saved with another black level)
        const CColor prefBlack(0.08 * 0.95047, 0.08, 0.08 * 1.0883);
        CColor grayPref[4] = { prefBlack, noDataColor, noDataColor, noDataColor };
        SeriesSlots gp = { S_GRAY, grayPref, 4, NULL, &userBlack, &prefBlack };
        Expect("(g) the live preference's black in slot 0", SlotsHoldData(gp), false);
        SeriesSlots gpNo = { S_GRAY, grayPref, 4, NULL, &userBlack, NULL };
        Expect("(g) the preference's black with the preference off", SlotsHoldData(gpNo), true);
        SeriesSlots gpu = { S_GRAY, gray, 4, NULL, &userBlack, &prefBlack };
        Expect("(g) the document's black with the preference on", SlotsHoldData(gpu), false);
        SeriesSlots gpr = { S_GRAY, grayRaw, 4, NULL, &userBlack, &prefBlack };
        Expect("(g) a real black with the preference on", SlotsHoldData(gpr), true);
    }

    static void CheckAsk()
    {
        Expect("(f) switch off, no data", AskBeforeSweep(false, false), false);
        Expect("(f) switch off, data", AskBeforeSweep(false, true), false);
        Expect("(f) switch on, no data", AskBeforeSweep(true, false), false);
        Expect("(f) switch on, data", AskBeforeSweep(true, true), true);
    }
}

static void RunT52()
{
    printf("T52 sweep-start confirmation only over data...\n");
    T52Confirm::CheckSlots();
    T52Confirm::CheckMultiSeries();
    T52Confirm::CheckMasks();
    T52Confirm::CheckBlackOverride();
    T52Confirm::CheckAsk();
}

//////////////////////////////////////////////////////////////////////////
// T53: PGenerator port-85 decisions (libHCFR/PGenProtocol.h). Pure assertions,
// no golden file. The reply strings are the forms the 1.6 daemon and
// PGenerator-Plus send once PgSend has stripped the frame byte; the PID value
// is illustrative.
//   (a) renderer probe classification and the PID-reporting latch;
//   (b) before the batch: an empty probe is asked again, never "unsupported";
//       a renderer that is down is waited for, nothing is sent into it;
//   (c) after the restart: a new PID is up, the old PID or silence is not;
//   (d) RESTARTPGENERATOR refusals;
//   (e) conf integers: no value is not 0; DV needs both flags read cleanly;
//   (f) legal black and the DV range note; the DoVi combo mapping;
//   (g) the closing black is a full-field RECTANGLE patch, exact text;
//   (h) the PGenerator address setting: blank is discovery, a dotted IPv4
//       address is used without leading zeros, anything else is refused;
//   (i) a status query answered with an error is no value;
//   (j) the PGenerator's own RGB range as the readout decides it, and the
//       note on a device that reports Limited.
//   (l) a reply's value through the parse step (ParseReplyValue, which
//       PgenParseVal wraps): an error reply stays an error reply whole.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/PGenProtocol.h"

static void RunT53()
{
    using namespace PGenProtocol;
    printf("T53: PGenerator port-85 decisions\n");

    // (a)
    if (ClassifyExec("") != EXEC_EMPTY || ClassifyExec(NULL) != EXEC_EMPTY || ClassifyExec(" \r\n") != EXEC_EMPTY)
        Fail("T53 (a) empty or blank reply not EXEC_EMPTY");
    if (ClassifyExec("OK:Executed Pid 1234") != EXEC_PID)
        Fail("T53 (a) PID reply not EXEC_PID");
    if (ClassifyExec("OK:Not executed") != EXEC_NOT_EXECUTED)
        Fail("T53 (a) 'Not executed' not EXEC_NOT_EXECUTED");
    if (ClassifyExec("ERR:Unknown command") != EXEC_OTHER)
        Fail("T53 (a) unknown-command reply not EXEC_OTHER");
    if (ConfirmsPidReporting(EXEC_EMPTY) || ConfirmsPidReporting(EXEC_OTHER))
        Fail("T53 (a) empty or other reply latches PID reporting");
    if (!ConfirmsPidReporting(EXEC_PID) || !ConfirmsPidReporting(EXEC_NOT_EXECUTED))
        Fail("T53 (a) PID or 'Not executed' does not latch PID reporting");

    // (b) four probes, as Generator.cpp kPgPreProbes
    const int N = 4;
    for (int p = 1; p < N; p++)
    {
        if (PreRestartStep(EXEC_EMPTY, p, N, false) != PRE_PROBE_AGAIN)
            Fail("T53 (b) empty probe %d of %d on unknown firmware: not asked again", p, N);
        if (PreRestartStep(EXEC_EMPTY, p, N, true) != PRE_PROBE_AGAIN)
            Fail("T53 (b) empty probe %d of %d on known firmware: not asked again", p, N);
    }
    if (PreRestartStep(EXEC_EMPTY, 2, N, false) == PRE_SEND_LEGACY)
        Fail("T53 (b) two empty probes read as firmware without the command");
    if (PreRestartStep(EXEC_EMPTY, N, N, false) != PRE_SEND_UNVERIFIED)
        Fail("T53 (b) all probes empty, unknown firmware: not PRE_SEND_UNVERIFIED");
    if (PreRestartStep(EXEC_EMPTY, N, N, true) != PRE_WAIT_FOR_RENDERER)
        Fail("T53 (b) all probes empty, PID-reporting firmware: not waited for");
    if (PreRestartStep(EXEC_NOT_EXECUTED, 1, N, false) != PRE_WAIT_FOR_RENDERER
        || PreRestartStep(EXEC_NOT_EXECUTED, 1, N, true) != PRE_WAIT_FOR_RENDERER)
        Fail("T53 (b) renderer 'Not executed': batch not held back");
    if (PreRestartStep(EXEC_PID, 1, N, false) != PRE_SEND || PreRestartStep(EXEC_PID, N, N, true) != PRE_SEND)
        Fail("T53 (b) renderer PID: not PRE_SEND");
    if (PreRestartStep(EXEC_OTHER, 1, N, false) != PRE_SEND_LEGACY)
        Fail("T53 (b) firmware without the command: not the legacy grace period");
    if (PreRestartStep(EXEC_OTHER, 1, N, true) != PRE_PROBE_AGAIN)
        Fail("T53 (b) garbled reply on PID-reporting firmware: not asked again");

    // (c)
    if (PostRestartStep(EXEC_PID, true, false, true) != POST_UP)
        Fail("T53 (c) new PID: not POST_UP");
    if (PostRestartStep(EXEC_PID, false, false, true) != POST_KEEP_POLLING)
        Fail("T53 (c) old renderer's PID passed as up");
    if (PostRestartStep(EXEC_PID, false, true, true) != POST_DOWN)
        Fail("T53 (c) only the old PID by the deadline: not POST_DOWN");
    if (PostRestartStep(EXEC_NOT_EXECUTED, true, false, true) != POST_KEEP_POLLING
        || PostRestartStep(EXEC_NOT_EXECUTED, true, true, true) != POST_DOWN)
        Fail("T53 (c) 'Not executed': not polled, then POST_DOWN");
    if (PostRestartStep(EXEC_EMPTY, true, false, false) != POST_KEEP_POLLING
        || PostRestartStep(EXEC_EMPTY, true, true, true) != POST_DOWN)
        Fail("T53 (c) silence: up before the deadline, or not down on PID-reporting firmware");
    if (PostRestartStep(EXEC_EMPTY, true, true, false) != POST_UP_UNVERIFIED)
        Fail("T53 (c) silence on firmware never seen answering: not the legacy assumption");
    if (PostRestartStep(EXEC_OTHER, true, false, false) != POST_UP_UNVERIFIED
        || PostRestartStep(EXEC_OTHER, true, false, true) != POST_KEEP_POLLING)
        Fail("T53 (c) unknown reply: wrong for unknown or PID-reporting firmware");

    // (d)
    const char* refused[] = { "ERR:Refused", "OK:ERR:Refused", "Refused", " ERR:Busy" };
    for (int i = 0; i < 4; i++)
        if (!RestartRefused(refused[i]))
            Fail("T53 (d) '%s' not read as a refusal", refused[i]);
    const char* notRefused[] = { "", "OK", "OK:", "OK:RESTARTPGENERATOR" };
    for (int i = 0; i < 4; i++)
        if (RestartRefused(notRefused[i]))
            Fail("T53 (d) '%s' read as a refusal", notRefused[i]);
    if (RestartRefused(NULL))
        Fail("T53 (d) no reply read as a refusal");

    // (e)
    if (ConfIntOr("", -1) != -1 || ConfIntOr(NULL, -1) != -1 || ConfIntOr("-", -1) != -1 || ConfIntOr("1a", -1) != -1)
        Fail("T53 (e) a reply without a number not read as unknown");
    if (ConfIntOr("0", -1) != 0 || ConfIntOr("2", -1) != 2 || ConfIntOr("1000", -1) != 1000 || ConfIntOr("-3", 7) != -3)
        Fail("T53 (e) a number not read as itself");
    if (!DoviStateFromConf("1", "1", false) || DoviStateFromConf("1", "0", true) || DoviStateFromConf("0", "1", true)
        || DoviStateFromConf("0", "0", true))
        Fail("T53 (e) DV state: both flags not required");
    if (!DoviStateFromConf("", "1", true) || DoviStateFromConf("", "1", false)
        || !DoviStateFromConf("1", "OK", true) || !DoviStateFromConf("2", "1", true))
        Fail("T53 (e) DV state: an unreadable flag changed the known state");
    // Minimum mastering luminance: a whole number is HCFR's unit (0.0001 cd/m2) as before; a
    // reply with a decimal point is cd/m2 (PGen+ 2.16.2 answers "0.005" where the others say "50").
    if (MinLumaUnitsFromConf("50") != 50 || MinLumaUnitsFromConf("0") != 0 || MinLumaUnitsFromConf("5") != 5
        || MinLumaUnitsFromConf("") != 0 || MinLumaUnitsFromConf(NULL) != 0 || MinLumaUnitsFromConf("None") != 0
        || MinLumaUnitsFromConf("50x") != 50)
        Fail("T53 (e) min luminance: a whole-number reply not read as before");
    if (MinLumaUnitsFromConf("0.005") != 50 || MinLumaUnitsFromConf("0.0050") != 50 || MinLumaUnitsFromConf(".005") != 50
        || MinLumaUnitsFromConf("0.0001") != 1 || MinLumaUnitsFromConf("0.1") != 1000 || MinLumaUnitsFromConf("1.0") != 10000
        || MinLumaUnitsFromConf("0.00005") != 1 || MinLumaUnitsFromConf("0.00004") != 0 || MinLumaUnitsFromConf("0.") != 0)
        Fail("T53 (e) min luminance: a decimal reply not read as cd/m2");
    // The stated signal mode decides where a generator reports one. Rampecho 3.0.15, measured
    // 2026-12-01: "dv" with IS_STD_DOVI alone (standard transport) and with IS_LL_DOVI alone
    // (Low Latency); "sdr", "hdr10", "hlg" with both flags 0. PGenerator 1.6 answers "None".
    if (DoviFromSignalMode("dv") != 1 || DoviFromSignalMode("DV") != 1 || DoviFromSignalMode("sdr") != 0
        || DoviFromSignalMode("hdr10") != 0 || DoviFromSignalMode("hlg") != 0)
        Fail("T53 (e) signal mode: one of the four words not read");
    if (DoviFromSignalMode("None") != -1 || DoviFromSignalMode("") != -1 || DoviFromSignalMode(NULL) != -1
        || DoviFromSignalMode("d") != -1 || DoviFromSignalMode("dvx") != -1 || DoviFromSignalMode("hdr10plus") != -1
        || DoviFromSignalMode("1") != -1)
        Fail("T53 (e) signal mode: an unknown reply read as a mode");
    if (!DoviStateFromStatus("dv", "1", "0", false) || !DoviStateFromStatus("dv", "0", "1", false)
        || !DoviStateFromStatus("dv", "", "", false))
        Fail("T53 (e) DV state: a stated Dolby Vision mode not read as Dolby Vision");
    if (DoviStateFromStatus("sdr", "0", "0", true) || DoviStateFromStatus("hdr10", "0", "0", true)
        || DoviStateFromStatus("hlg", "0", "0", true) || DoviStateFromStatus("hdr10", "1", "1", true))
        Fail("T53 (e) DV state: a stated other mode read as Dolby Vision");
    if (!DoviStateFromStatus("None", "1", "1", false) || DoviStateFromStatus("None", "1", "0", true)
        || DoviStateFromStatus("None", "0", "0", true) || !DoviStateFromStatus("", "", "1", true)
        || DoviStateFromStatus("", "", "1", false))
        Fail("T53 (e) DV state: without a stated mode the both-flags rule not kept");

    // (f)
    if (LegalBlackCode(false, 8) != 0 || LegalBlackCode(false, 10) != 0)
        Fail("T53 (f) black outside DV not 0");
    if (LegalBlackCode(true, 8) != 16 || LegalBlackCode(true, 10) != 64)
        Fail("T53 (f) DV black not 16 / 64");
    // DV with 0 - 255 is noted once a session, not refused (maintainer, 2026-12-01): the note
    // is due for Dolby Vision + full range + not yet shown, and for none of the other seven.
    {
        // index = dolbyVision * 4 + limitedRange * 2 + alreadyShown
        static const bool kNoteDue[8] = { false, false, false, false, true, false, false, false };
        for (int c = 0; c < 8; c++)
        {
            const bool dv = (c & 4) != 0, limited = (c & 2) != 0, shown = (c & 1) != 0;
            if (DoviFullRangeNoteDue(dv, limited, shown) != kNoteDue[c])
                Fail("T53 (f) DV range note: dv=%d limited=%d shown=%d should %sbe due",
                     (int)dv, (int)limited, (int)shown, kNoteDue[c] ? "" : "not ");
        }
    }
    if (DoviModeToComboIndex(1) != 0 || DoviModeToComboIndex(2) != 1 || DoviModeToComboIndex(0) != 2
        || DoviModeToComboIndex(-1) != 0)
        Fail("T53 (f) map mode -> combo: 1/2/0/-1 not 0/1/2/0 (unknown shown as Perceptual?)");
    for (int sel = 0; sel < 3; sel++)
        if (DoviModeToComboIndex(ComboIndexToDoviMode(sel)) != sel)
            Fail("T53 (f) combo %d does not round-trip through its map mode", sel);
    if (ComboIndexToDoviMode(0) != 1 || ComboIndexToDoviMode(1) != 2 || ComboIndexToDoviMode(2) != 0)
        Fail("T53 (f) combo -> map mode: 0/1/2 not 1/2/0 (rig-verified values)");
    // The generator page's readout names the Dolby Vision mode, spelled as the
    // settings dialog's combo spells its three entries; an unreported or unknown
    // map mode names none.
    {
        static const char* const comboText[3] = { "Verify / Absolute", "Calibrate / Relative", "Perceptual" };
        for (int sel = 0; sel < 3; sel++)
            if (strcmp(DoviModeName(ComboIndexToDoviMode(sel)), comboText[sel]) != 0)
                Fail("T53 (f) map mode name for combo entry %d is \"%s\", expected \"%s\"", sel, DoviModeName(ComboIndexToDoviMode(sel)), comboText[sel]);
        if (DoviModeName(-1)[0] != 0 || DoviModeName(3)[0] != 0 || DoviModeName(99)[0] != 0)
            Fail("T53 (f) an unreported or unknown map mode has a name (the readout would state a mode nobody reported)");
        // The readout's DoVi mode row: none outside Dolby Vision; the mode's name;
        // "-" in Dolby Vision when the generator reports no mode HCFR knows.
        if (DoviReadoutRow(false, 1) != NULL || DoviReadoutRow(false, 2) != NULL || DoviReadoutRow(false, -1) != NULL)
            Fail("T53 (f) the readout has a DoVi mode row outside Dolby Vision");
        static const struct { int mode; const char* text; } row[] = {
            { 1, "Verify / Absolute" }, { 2, "Calibrate / Relative" }, { 0, "Perceptual" }, { -1, "-" }, { 7, "-" } };
        for (size_t i = 0; i < sizeof(row) / sizeof(row[0]); i++)
        {
            const char* got = DoviReadoutRow(true, row[i].mode);
            if (got == NULL || strcmp(got, row[i].text) != 0)
                Fail("T53 (f) DoVi mode row for map mode %d is \"%s\", expected \"%s\"", row[i].mode, got ? got : "(no row)", row[i].text);
        }
    }

    // (g) the closing black is a full-field RECTANGLE patch, never a template
    {
        char cmd[96];
        if (!FullFieldBlackCommand(cmd, sizeof(cmd), false, 3840, 2160)
            || strcmp(cmd, "RGB=RECTANGLE;3840,2160;100;0,0,0;0,0,0;-1,-1") != 0)
            Fail("T53 (g) closing black outside DV: got \"%s\"", cmd);
        if (!FullFieldBlackCommand(cmd, sizeof(cmd), true, 1920, 1080)
            || strcmp(cmd, "RGB=RECTANGLE;1920,1080;100;16,16,16;16,16,16;-1,-1") != 0)
            Fail("T53 (g) closing black under DV (code 0 is a red field there): got \"%s\"", cmd);
        if (!FullFieldBlackCommand(cmd, sizeof(cmd), false, 0, 0)
            || strcmp(cmd, "RGB=RECTANGLE;1920,1080;100;0,0,0;0,0,0;-1,-1") != 0)
            Fail("T53 (g) closing black with no stored resolution: got \"%s\"", cmd);
        if (strstr(cmd, "TEMPLATE") != NULL)
            Fail("T53 (g) closing black is a template command (Rampecho answers ERR and keeps the patch)");
        char tiny[8] = "x";
        if (FullFieldBlackCommand(tiny, sizeof(tiny), false, 3840, 2160) || tiny[0] != 0)
            Fail("T53 (g) closing black into a too-small buffer did not fail empty");
        if (FullFieldBlackCommand(NULL, 0, false, 3840, 2160))
            Fail("T53 (g) closing black into no buffer did not fail");
    }

    // (h) the address setting (generator page, "rPiAddress"): exact kind and exact text
    {
        char a[16];
        const char* blank[] = { "", " ", "\t", "  \t  " };
        for (int i = 0; i < 4; i++)
        {
            strcpy_s(a, sizeof(a), "x");
            if (AddressFromText(blank[i], a, sizeof(a)) != ADDR_AUTO || a[0] != 0)
                Fail("T53 (h) blank entry %d not automatic with empty text", i);
        }
        strcpy_s(a, sizeof(a), "x");
        if (AddressFromText(NULL, a, sizeof(a)) != ADDR_AUTO || a[0] != 0)
            Fail("T53 (h) no text not automatic");
        static const struct { const char* in; const char* out; } ok[] = {
            { "192.168.1.50", "192.168.1.50" }, { "  10.0.0.7\t", "10.0.0.7" },
            { "010.001.000.255", "10.1.0.255" }, { "0.0.0.0", "0.0.0.0" },
            { "255.255.255.255", "255.255.255.255" }, { "1.2.3.4", "1.2.3.4" } };
        for (size_t i = 0; i < sizeof(ok) / sizeof(ok[0]); i++)
        {
            if (AddressFromText(ok[i].in, a, sizeof(a)) != ADDR_FIXED || strcmp(a, ok[i].out) != 0)
                Fail("T53 (h) \"%s\" not the address \"%s\" (got \"%s\")", ok[i].in, ok[i].out, a);
        }
        static const char* const bad[] = {
            "256.1.1.1", "1.2.3", "1.2.3.4.5", "1.2.3.", ".1.2.3", "1..2.3", "a.b.c.d",
            "pgen.local", "1.2.3.4 5", "1. 2.3.4", "0001.2.3.4", "-1.2.3.4", "1.2.3.4:85",
            "1.2.3.999", "192.168.1.50/24", "1,2,3,4" };
        for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
        {
            strcpy_s(a, sizeof(a), "x");
            if (AddressFromText(bad[i], a, sizeof(a)) != ADDR_INVALID || a[0] != 0)
                Fail("T53 (h) \"%s\" not refused with empty text", bad[i]);
        }
        char short8[8] = "x";
        if (AddressFromText("192.168.1.50", short8, sizeof(short8)) != ADDR_INVALID || short8[0] != 0)
            Fail("T53 (h) an address into a too-small buffer not refused empty");
        if (AddressFromText("1.2.3.4", NULL, 0) != ADDR_INVALID)
            Fail("T53 (h) an address into no buffer not refused");
    }

    // (i) A status query answered with an error is no value (IsErrorValue).
    {
        const char* err[] = { "ERR", "ERR:Unknown command", " ERR", "ERR ", "ERR\r\n", "\tERR:Refused" };
        for (int i = 0; i < (int)(sizeof(err) / sizeof(err[0])); i++)
            if (!IsErrorValue(err[i]))
                Fail("T53 (i) error reply %d not recognized", i);
        const char* val[] = { "", "1", "2", "TedCalibrationDisk", "1.6", "1920x1080", "ERRATIC", "err", "Full", "OK", "0" };
        for (int i = 0; i < (int)(sizeof(val) / sizeof(val[0])); i++)
            if (IsErrorValue(val[i]))
                Fail("T53 (i) value \"%s\" taken for an error reply", val[i]);
        if (IsErrorValue(NULL))
            Fail("T53 (i) no text taken for an error reply");
    }

    // (j) The PGenerator's own RGB range (ReportedRgbRange): the quant range decides
    // where it is 1 or 2, else the output range text ("full" first, then "limit", any
    // case); an error reply is no value. The note on Limited (LimitedRangeNoteDue) is due
    // only for a device that reports Limited and only once; it takes no HCFR range, so it
    // is due with HCFR at 16 - 235 and at 0 - 255 alike (maintainer, 2026-12-05).
    {
        static const struct { const char* quant; const char* outr; RgbRange want; } rr[] = {
            { "1", "", RGB_RANGE_LIMITED }, { "2", "", RGB_RANGE_FULL },
            { "1", "Full", RGB_RANGE_LIMITED }, { "2", "Limited", RGB_RANGE_FULL },
            { "", "Full", RGB_RANGE_FULL }, { "", "Limited", RGB_RANGE_LIMITED },
            { NULL, "FULL RANGE", RGB_RANGE_FULL }, { "", "limited (16-235)", RGB_RANGE_LIMITED },
            { "", "full, not limited", RGB_RANGE_FULL },
            { "ERR", "Limited", RGB_RANGE_LIMITED }, { "ERR:Unknown command", "Full", RGB_RANGE_FULL },
            { "0", "Limited", RGB_RANGE_LIMITED }, { "3", "", RGB_RANGE_UNKNOWN },
            { "", "", RGB_RANGE_UNKNOWN }, { NULL, NULL, RGB_RANGE_UNKNOWN },
            { "ERR", "ERR", RGB_RANGE_UNKNOWN }, { "ERR", "ERR:limited not supported", RGB_RANGE_UNKNOWN },
            { "", "auto", RGB_RANGE_UNKNOWN } };
        for (size_t i = 0; i < sizeof(rr) / sizeof(rr[0]); i++)
        {
            const RgbRange got = ReportedRgbRange(rr[i].quant, rr[i].outr);
            if (got != rr[i].want)
                Fail("T53 (j) quant \"%s\" output \"%s\": range %d, expected %d (0 unknown, 1 full, 2 limited)",
                     rr[i].quant ? rr[i].quant : "(none)", rr[i].outr ? rr[i].outr : "(none)", (int)got, (int)rr[i].want);
        }
        // index = deviceReportsLimited * 2 + alreadyShown
        static const bool kLimNoteDue[4] = { false, false, true, false };
        for (int c = 0; c < 4; c++)
        {
            const bool limited = (c & 2) != 0, shown = (c & 1) != 0;
            if (LimitedRangeNoteDue(limited, shown) != kLimNoteDue[c])
                Fail("T53 (j) limited-range note: limited=%d shown=%d should %sbe due",
                     (int)limited, (int)shown, kLimNoteDue[c] ? "" : "not ");
        }
        // A device that answers both range queries with an error reports no range: no note.
        if (LimitedRangeNoteDue(ReportedRgbRange("ERR", "ERR") == RGB_RANGE_LIMITED, false))
            Fail("T53 (j) error replies to both range queries gave a limited-range note");
        if (!LimitedRangeNoteDue(ReportedRgbRange("1", "ERR") == RGB_RANGE_LIMITED, false))
            Fail("T53 (j) quant range 1 with an error output range gave no limited-range note");
        if (LimitedRangeNoteDue(ReportedRgbRange("2", "Limited") == RGB_RANGE_LIMITED, false))
            Fail("T53 (j) quant range 2 (Full) gave a limited-range note");

        // A YCbCr output is limited range by its format, so Limited there is no RGB range
        // choice and gets no note and no row mark (maintainer, 2026-12-08). Color format 0
        // is RGB, any other number is YCbCr; no value or an error reply is taken as RGB.
        static const struct { const char* fmt; bool ycc; } cfm[] = {
            { "0", false }, { "1", true }, { "2", true }, { "3", true }, { "00", false },
            { "", false }, { NULL, false }, { "ERR", false }, { "ERR:Unknown command", false },
            { "RGB", false }, { "1x", false } };
        for (size_t i = 0; i < sizeof(cfm) / sizeof(cfm[0]); i++)
        {
            const char* nm = cfm[i].fmt ? cfm[i].fmt : "(none)";
            if (YCbCrColorFormat(cfm[i].fmt) != cfm[i].ycc)
                Fail("T53 (j) color format \"%s\" should %sread as YCbCr", nm, cfm[i].ycc ? "" : "not ");
            if (ReportsLimitedRgb(RGB_RANGE_LIMITED, cfm[i].fmt) != !cfm[i].ycc)
                Fail("T53 (j) Limited with color format \"%s\" should %sbe marked", nm, cfm[i].ycc ? "not " : "");
            if (ReportsLimitedRgb(RGB_RANGE_FULL, cfm[i].fmt) || ReportsLimitedRgb(RGB_RANGE_UNKNOWN, cfm[i].fmt))
                Fail("T53 (j) a range that is not Limited was marked with color format \"%s\"", nm);
        }
        // The two devices as captured: a PGenerator 1.6 set to Limited (quant 1, RGB) is
        // marked; a Rampecho 3.0 in low-latency Dolby Vision (quant 1, YCbCr 4:2:2) and in
        // YCbCr 4:4:4 SDR is not; its standard Dolby Vision (quant 2, RGB) is not either.
        if (!LimitedRangeNoteDue(ReportsLimitedRgb(ReportedRgbRange("1", "Limited"), "0"), false))
            Fail("T53 (j) Limited on an RGB output gave no limited-range note");
        if (LimitedRangeNoteDue(ReportsLimitedRgb(ReportedRgbRange("1", ""), "2"), false))
            Fail("T53 (j) Limited on a YCbCr 4:2:2 output gave a limited-range note");
        if (LimitedRangeNoteDue(ReportsLimitedRgb(ReportedRgbRange("1", ""), "1"), false))
            Fail("T53 (j) Limited on a YCbCr 4:4:4 output gave a limited-range note");
        if (LimitedRangeNoteDue(ReportsLimitedRgb(ReportedRgbRange("2", ""), "0"), false))
            Fail("T53 (j) Full on an RGB output gave a limited-range note");
    }

    // (k) The readout's Dynamic range row in Dolby Vision names the transport a device
    // reports ("lldv" or "standard", any case); no value, an error reply or anything else
    // leaves it at "Dolby Vision".
    {
        static const struct { const char* tr; const char* want; } dt[] = {
            { "lldv", "Dolby Vision, low latency" }, { "LLDV", "Dolby Vision, low latency" },
            { "standard", "Dolby Vision, standard" }, { "Standard", "Dolby Vision, standard" },
            { "", "Dolby Vision" }, { NULL, "Dolby Vision" }, { "ERR", "Dolby Vision" },
            { "ERR:Unknown command", "Dolby Vision" }, { "ERR:lldv not supported", "Dolby Vision" },
            { "1", "Dolby Vision" }, { "auto", "Dolby Vision" } };
        for (size_t i = 0; i < sizeof(dt) / sizeof(dt[0]); i++)
        {
            const char* got = DoviStatusText(dt[i].tr);
            if (got == NULL || strcmp(got, dt[i].want) != 0)
                Fail("T53 (k) transport \"%s\": row \"%s\", expected \"%s\"",
                     dt[i].tr ? dt[i].tr : "(none)", got ? got : "(null)", dt[i].want);
        }
    }

    // (l) A reply's value through the parse step every status read takes
    // (ParseReplyValue; Generator.cpp PgenParseVal wraps it), with the real query
    // names. An error reply is kept whole, so IsErrorValue still sees it and its reason
    // is never read as a value: "ERR:limited not supported" is no Limited range,
    // "ERR:lldv not supported" no low-latency transport, "ERR:Unknown command" no host
    // name. Every other reply parses as before: "<name>:" first, then a leading "OK:",
    // then the last ':', then the whole text, each without blanks, the reply cut at its
    // first control character. "<name>:ERR" and "OK:ERR" give "ERR", an error value.
    {
        static const struct { const char* resp; const char* name; const char* want; } pv[] = {
            // error replies, kept whole
            { "ERR:limited not supported", "GET_OUTPUT_RANGE", "ERR:limited not supported" },
            { "ERR:lldv not supported", "GET_PGENERATOR_CONF_DV_TRANSPORT", "ERR:lldv not supported" },
            { "ERR:Unknown command", "GET_HOSTNAME", "ERR:Unknown command" },
            { " ERR:Refused\r\n", "GET_PGENERATOR_CONF_RGB_QUANT_RANGE", "ERR:Refused" },
            { "ERR", "GET_HOSTNAME", "ERR" },
            { "ERR\r\n", "GET_PGENERATOR_VERSION", "ERR" },
            // an error after the name or after OK: the error value itself
            { "GET_HOSTNAME:ERR", "GET_HOSTNAME", "ERR" },
            { "OK:ERR", "GET_OUTPUT_RANGE", "ERR" },
            { "OK:ERR:Refused", "GET_PGENERATOR_CONF_COLOR_FORMAT", "ERR:Refused" },
            // normal replies, as before
            { "OK:value", "GET_HOSTNAME", "value" },
            { "GET_HOSTNAME:pgenerator", "GET_HOSTNAME", "pgenerator" },
            { "OK:GET_PGENERATOR_VERSION:1.6", "GET_PGENERATOR_VERSION", "1.6" },
            { "a:b:value", "GET_MODE", "value" },
            { "OK:2\r\n", "GET_PGENERATOR_CONF_RGB_QUANT_RANGE", "2" },
            { "GET_MODE:1920x1080 60Hz\rtrailing", "GET_MODE", "1920x1080 60Hz" },
            { "   OK:  Full  ", "GET_OUTPUT_RANGE", "Full" },
            { "  GET_RESOLUTION:  1920x1080 \n", "GET_RESOLUTION", "1920x1080" },
            { "plain text", "GET_HOSTNAME", "plain text" },
            { "ERRATIC:x", "GET_HOSTNAME", "x" },
            { "OK:", "GET_HOSTNAME", "" },
            { "GET_HOSTNAME:", "GET_HOSTNAME", "" },
            { "", "GET_HOSTNAME", "" },
            { "   \r\n", "GET_HOSTNAME", "" },
            { "\r\nOK:1", "GET_HOSTNAME", "" },
            { NULL, "GET_HOSTNAME", "" },
            { "x:y:z", NULL, "y:z" } };
        for (size_t i = 0; i < sizeof(pv) / sizeof(pv[0]); i++)
        {
            const std::string got = ParseReplyValue(pv[i].resp, pv[i].name);
            if (got != pv[i].want)
                Fail("T53 (l) reply %d to %s: value \"%s\", expected \"%s\"", (int)i,
                     pv[i].name ? pv[i].name : "(no name)", got.c_str(), pv[i].want);
        }
        // What the callers then decide from the parsed value.
        if (!IsErrorValue(ParseReplyValue("GET_HOSTNAME:ERR", "GET_HOSTNAME").c_str())
            || !IsErrorValue(ParseReplyValue("OK:ERR", "GET_OUTPUT_RANGE").c_str())
            || !IsErrorValue(ParseReplyValue("ERR:Unknown command", "GET_HOSTNAME").c_str()))
            Fail("T53 (l) an error reply parsed into a value IsErrorValue does not recognize");
        if (ReportedRgbRange("", ParseReplyValue("ERR:limited not supported", "GET_OUTPUT_RANGE").c_str()) != RGB_RANGE_UNKNOWN)
            Fail("T53 (l) \"ERR:limited not supported\" to GET_OUTPUT_RANGE read as a range");
        if (ReportedRgbRange(ParseReplyValue("ERR:1", "GET_PGENERATOR_CONF_RGB_QUANT_RANGE").c_str(), "") != RGB_RANGE_UNKNOWN)
            Fail("T53 (l) \"ERR:1\" to GET_PGENERATOR_CONF_RGB_QUANT_RANGE read as a range");
        if (strcmp(DoviStatusText(ParseReplyValue("ERR:lldv not supported", "GET_PGENERATOR_CONF_DV_TRANSPORT").c_str()), "Dolby Vision") != 0)
            Fail("T53 (l) \"ERR:lldv not supported\" to GET_PGENERATOR_CONF_DV_TRANSPORT named a transport");
        if (YCbCrColorFormat(ParseReplyValue("ERR:2", "GET_PGENERATOR_CONF_COLOR_FORMAT").c_str()))
            Fail("T53 (l) \"ERR:2\" to GET_PGENERATOR_CONF_COLOR_FORMAT read as YCbCr");
        if (ReportedRgbRange("", ParseReplyValue("OK:Limited\r\n", "GET_OUTPUT_RANGE").c_str()) != RGB_RANGE_LIMITED)
            Fail("T53 (l) \"OK:Limited\" to GET_OUTPUT_RANGE not read as Limited");
    }
}

//////////////////////////////////////////////////////////////////////////
// T54 - a finite reading with a negative component is a reading
// (libHCFR/FailedReadingRule.h SensorReadingPassed, the rule
// CSensor::MeasureColor applies before its 1e-8 clamps). Pure assertion; no
// golden file; every expectation is an exact bool.
//   (a) The three readings an i1Display 3 returned on a Dolby Vision red patch
//       (2026-11-11, unclamped Argyll path) pass. Only X and Z were recorded
//       for the second and third, so their Y is the first reading's Y/X
//       ratio applied to their X (stated, not measured; Y plays no part in
//       why the old rule failed them).
//   (b) A slightly negative X, Y or Z passes; so does a negative Y of any
//       finite size above the no-data limit (the decision: a finite negative
//       luminance is a reading and MeasureColor floors it at 1e-8, as before
//       e26a1edf).
//   (c) A good XYZ with the driver's flag FALSE fails.
//   (d) NaN, +infinity and -infinity in each component fail.
//   (e) noDataColor fails, and so does one component at FX_NODATA with the
//       other two good, in each position.
//   (f) The margin, NoDataComponentLimit = FX_NODATA / 2: a component exactly
//       at the limit fails, the next double above it passes, and so do
//       -49999.99 and -1e4.
// The old rule (isValid && finite) fails (a) on the full-level red (Z -1.203),
// and (b) on the negative Y and the large negative component.
//////////////////////////////////////////////////////////////////////////
namespace T54Negative
{
    using FailedReadingRule::SensorReadingPassed;
    using FailedReadingRule::NoDataComponentLimit;

    static void Expect(const char* what, bool driverValid, double X, double Y, double Z, bool expected)
    {
        bool got = SensorReadingPassed(driverValid, X, Y, Z);
        if (got != expected)
            Fail("T54 %s: SensorReadingPassed(%d, %.17g, %.17g, %.17g) = %d, expected %d",
                 what, driverValid ? 1 : 0, X, Y, Z, got ? 1 : 0, expected ? 1 : 0);
    }

    static void CheckMeasuredRed()
    {
        const double yOverX = 81.3 / 165.1;
        Expect("red full level", true, 165.1, 81.3, -1.203, true);
        Expect("red second reading", true, 87.8, 87.8 * yOverX, -0.634, true);
        Expect("red third reading", true, 38.0, 38.0 * yOverX, -0.264, true);
    }

    static void CheckNegatives()
    {
        Expect("slightly negative X", true, -0.004, 0.002, 0.003, true);
        Expect("slightly negative Z", true, 12.0, 6.0, -0.01, true);
        Expect("slightly negative Y", true, 0.001, -0.0005, 0.002, true);
        Expect("negative Y below -1", true, 2.0, -3.5, 2.0, true);
        Expect("all three negative", true, -0.2, -0.1, -0.3, true);
        Expect("large negative Z", true, 1500.0, 700.0, -12.0, true);
        Expect("zero", true, 0.0, 0.0, 0.0, true);
    }

    static void CheckDriverFlag()
    {
        Expect("driver flag FALSE on a good reading", false, 50.0, 52.0, 55.0, false);
        Expect("driver flag FALSE on the red", false, 165.1, 81.3, -1.203, false);
    }

    static void CheckNonFinite()
    {
        const double bad[3] = { std::numeric_limits<double>::quiet_NaN(),
                                std::numeric_limits<double>::infinity(),
                                -std::numeric_limits<double>::infinity() };
        const char* badName[3] = { "NaN", "+inf", "-inf" };
        for (int b = 0; b < 3; b++)
        {
            for (int c = 0; c < 3; c++)
            {
                double v[3] = { 50.0, 52.0, 55.0 };
                v[c] = bad[b];
                char what[64];
                sprintf_s(what, sizeof(what), "%s in component %d", badName[b], c);
                Expect(what, true, v[0], v[1], v[2], false);
            }
        }
    }

    static void CheckNoData()
    {
        Expect("noDataColor", true, noDataColor.GetX(), noDataColor.GetY(), noDataColor.GetZ(), false);
        for (int c = 0; c < 3; c++)
        {
            double v[3] = { 50.0, 52.0, 55.0 };
            v[c] = FX_NODATA;
            char what[64];
            sprintf_s(what, sizeof(what), "FX_NODATA in component %d", c);
            Expect(what, true, v[0], v[1], v[2], false);
        }
    }

    static void CheckMargin()
    {
        if (NoDataComponentLimit != FX_NODATA / 2.0)
            Fail("T54 NoDataComponentLimit = %.17g, expected FX_NODATA / 2 = %.17g", NoDataComponentLimit, FX_NODATA / 2.0);
        const double above = nextafter(NoDataComponentLimit, 0.0);
        for (int c = 0; c < 3; c++)
        {
            double atLimit[3] = { 50.0, 52.0, 55.0 };
            double justAbove[3] = { 50.0, 52.0, 55.0 };
            double halfPlus[3] = { 50.0, 52.0, 55.0 };
            double tenK[3] = { 50.0, 52.0, 55.0 };
            atLimit[c] = NoDataComponentLimit;
            justAbove[c] = above;
            halfPlus[c] = -49999.99;
            tenK[c] = -1e4;
            char what[64];
            sprintf_s(what, sizeof(what), "component %d at the limit", c);
            Expect(what, true, atLimit[0], atLimit[1], atLimit[2], false);
            sprintf_s(what, sizeof(what), "component %d one ulp above the limit", c);
            Expect(what, true, justAbove[0], justAbove[1], justAbove[2], true);
            sprintf_s(what, sizeof(what), "component %d at -49999.99", c);
            Expect(what, true, halfPlus[0], halfPlus[1], halfPlus[2], true);
            sprintf_s(what, sizeof(what), "component %d at -1e4", c);
            Expect(what, true, tenK[0], tenK[1], tenK[2], true);
        }
    }
}

static void RunT54()
{
    printf("T54 a finite negative component is a reading...\n");
    T54Negative::CheckMeasuredRed();
    T54Negative::CheckNegatives();
    T54Negative::CheckDriverFlag();
    T54Negative::CheckNonFinite();
    T54Negative::CheckNoData();
    T54Negative::CheckMargin();
}

//////////////////////////////////////////////////////////////////////////
// T55: Dolby Vision on the Murideo SEVEN-G (libHCFR/DolbyVisionTunnel.h).
// Pure assertions, no golden file. Ground truth: the three packets Kyle
// exported from the device (bench release-4.3/seveng-dv-packets/*.hex), the
// run-mode-0 packet the device echoed back (bench panel-records/sevengdv2-
// 20261111-080420.txt), the UART document v2.04 worked examples, the VSIF read
// back from the device, and the rig-measured tunnel pixel layout.
//   (a) CRC-32/MPEG-2 known answers;
//   (b) the packets, byte for byte;
//   (c) frames: 0x007D with the default packet = the manual's example (D2),
//       the manual's 0x007F and 0x0080 examples;
//   (d) the packet's matrices are what they are named;
//   (e) neutral gray, black, and the seven level-0.5 color patches;
//   (f) nibble packing round-trips; (g) out-of-range input clamps;
//   (h) the Dolby VSIF and its checksum; (i) the code -> signal mapping;
//   (j) the settings combo -> run mode; (k) the reply to a read, found in
//       what the device actually sent; ... (x) the BT.2020 container.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/DolbyVisionTunnel.h"

namespace T55Dv
{
    // Kyle's exports, 2026-11-11 (colon hex in the bench files).
    static const char* kDefaultHex =
        "000000005b00002566000039932566f927eee2256643d9000001000000080000"
        "000800000016d525e603450a082fe00619000002a73d59ffff00000000000000"
        "000c00010100000fff002a02000000060100000fff055500000004040fff0fff"
        "0000000000000000000000000000000000000000000000000000000099dfa0ef";
    static const char* kAbsoluteHex =
        "000000006600002566000039932566f927eee2256643d9000001000000080000"
        "000800000016d525e603450a082fe00619000002a73d59ffff00000000000000"
        "000c00010100000fff002a03000000060100000fff055500000004040fff0fff"
        "00000006ff0100000000000000000000000000000000000000000000179b95f9";
    static const char* kRelativeHex =
        "000000006600002566000039932566f927eee2256643d9000001000000080000"
        "000800000016d525e603450a082fe00619000002a73d59ffff00000000000000"
        "000c00010100000fff002a03000000060100000fff055500000004040fff0fff"
        "00000006ff02000000000000000000000000000000000000000000001d4fef89";
    // Run mode 0 as sent and echoed (ECHO OK) on 2026-11-11.
    static const char* kMode0Hex =
        "000000006600002566000039932566f927eee2256643d9000001000000080000"
        "000800000016d525e603450a082fe00619000002a73d59ffff00000000000000"
        "000c00010100000fff002a03000000060100000fff055500000004040fff0fff"
        "00000006ff000000000000000000000000000000000000000000000011d7bc29";
    // UART document v2.04, Set DolbyVision Metadata example ("D2 is checksum").
    static const char* kManual007D =
        "AA0000850000007D00000000005B00002566000039932566F927EEE2256643D9"
        "000001000000080000000800000016D525E603450A082FE00619000002A73D59"
        "FFFF00000000000000000C00010100000FFF002A02000000060100000FFF0555"
        "00000004040FFF0FFF0000000000000000000000000000000000000000000000"
        "000000000099DFA0EFD2";
    // UART document v2.04, Set VSIF Mode example ("to set User") and Set VSIF
    // Packet example.
    static const char* kManual007F = "AA0000060000007F0001D0";
    static const char* kManual0080 =
        "AA00002400000080008101046b030c0000000000000000000000000000000000"
        "0000000000000000B2";
    // 0x8080 read-back, 2026-11-11 (sevengdv2 log, "FOUND VSIF").
    static const char* kFoundVsif =
        "81011B4B46D00002" "0000000000000000000000000000000000000000000000";

    static std::vector<unsigned char> Hex(const char* s)
    {
        std::vector<unsigned char> out;
        int hi = -1;
        for (; *s; s++)
        {
            int v;
            if (*s >= '0' && *s <= '9') v = *s - '0';
            else if (*s >= 'a' && *s <= 'f') v = *s - 'a' + 10;
            else if (*s >= 'A' && *s <= 'F') v = *s - 'A' + 10;
            else continue;
            if (hi < 0) hi = v; else { out.push_back((unsigned char)(hi * 16 + v)); hi = -1; }
        }
        return out;
    }

    static void CheckPacket(const char* what, int runMode, const char* hex)
    {
        std::vector<unsigned char> want = Hex(hex);
        unsigned char got[DolbyVisionTunnel::PACKET_BYTES];
        DolbyVisionTunnel::BuildMetadataPacket(runMode, got);
        if (want.size() != 128)
        {
            Fail("T55 (b) %s: reference hex is %d bytes, not 128", what, (int)want.size());
            return;
        }
        int diffs = 0, first = -1;
        for (int i = 0; i < 128; i++)
            if (got[i] != want[i]) { if (first < 0) first = i; diffs++; }
        if (diffs)
            Fail("T55 (b) %s: %d byte(s) differ from the device's, first at %d (got %02X want %02X)",
                 what, diffs, first, got[first], want[first]);
        // (a) the device's own trailer is the CRC of its first 124 bytes
        const unsigned int crc = DolbyVisionTunnel::Crc32Mpeg2(&want[0], 124);
        const unsigned int tail = ((unsigned int)want[124] << 24) | ((unsigned int)want[125] << 16)
                                | ((unsigned int)want[126] << 8) | want[127];
        if (crc != tail)
            Fail("T55 (a) %s: CRC-32/MPEG-2 of bytes 0..123 = %08X, the device wrote %08X", what, crc, tail);
    }

    static void CheckPatch(const char* what, const double rgb[3], const int y12[3],
                           const unsigned char ev[3], const unsigned char od[3])
    {
        int ycc[3];
        DolbyVisionTunnel::SignalToYcc12(rgb, ycc);
        if (ycc[0] != y12[0] || ycc[1] != y12[1] || ycc[2] != y12[2])
            Fail("T55 (e) %s: 12-bit Y/Cb/Cr %d/%d/%d, want %d/%d/%d",
                 what, ycc[0], ycc[1], ycc[2], y12[0], y12[1], y12[2]);
        unsigned char e[3], o[3];
        DolbyVisionTunnel::EncodePatch(rgb, e, o);
        if (memcmp(e, ev, 3) != 0 || memcmp(o, od, 3) != 0)
            Fail("T55 (e) %s: pixels even (%d,%d,%d) odd (%d,%d,%d), want even (%d,%d,%d) odd (%d,%d,%d)",
                 what, e[0], e[1], e[2], o[0], o[1], o[2], ev[0], ev[1], ev[2], od[0], od[1], od[2]);
    }
}

static void RunT55()
{
    using namespace DolbyVisionTunnel;
    using namespace T55Dv;
    printf("T55: Dolby Vision tunnel for the Murideo SEVEN-G\n");

    // (a) the catalogue check value of CRC-32/MPEG-2, and the empty message
    {
        const unsigned char check[9] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
        if (Crc32Mpeg2(check, 9) != 0x0376E6E7u)
            Fail("T55 (a) CRC of \"123456789\" = %08X, want 0376E6E7", Crc32Mpeg2(check, 9));
        if (Crc32Mpeg2(check, 0) != 0xFFFFFFFFu)
            Fail("T55 (a) CRC of nothing = %08X, want FFFFFFFF", Crc32Mpeg2(check, 0));
    }

    // (b)
    CheckPacket("default (no run-mode block)", RUN_MODE_DEFAULT, kDefaultHex);
    CheckPacket("Absolute / Verify (1)", RUN_MODE_ABSOLUTE, kAbsoluteHex);
    CheckPacket("Relative / Calibrate (2)", RUN_MODE_RELATIVE, kRelativeHex);
    CheckPacket("run mode 0 (Perceptual, echoed)", RUN_MODE_PERCEPTUAL, kMode0Hex);

    // (c)
    {
        unsigned char pkt[PACKET_BYTES], frame[300];
        BuildMetadataPacket(RUN_MODE_DEFAULT, pkt);
        const int n = MurideoFrame(0x007D, pkt, PACKET_BYTES, frame, sizeof(frame));
        std::vector<unsigned char> want = Hex(kManual007D);
        if (want.size() != 138 || n != 138 || memcmp(frame, &want[0], 138) != 0)
            Fail("T55 (c) 0x007D frame of the default packet differs from the manual's example (len %d vs %d)",
                 n, (int)want.size());
        else if (frame[n - 1] != 0xD2)
            Fail("T55 (c) 0x007D frame checksum %02X, want D2", frame[n - 1]);
        const unsigned char user = 1;
        std::vector<unsigned char> w7f = Hex(kManual007F);
        const int n7f = MurideoFrame(0x007F, &user, 1, frame, sizeof(frame));
        if (w7f.size() != 11 || n7f != 11 || memcmp(frame, &w7f[0], 11) != 0)
            Fail("T55 (c) 0x007F VSIF mode User frame differs from the manual's example");
        std::vector<unsigned char> w80 = Hex(kManual0080);
        if (w80.size() != 41)
            Fail("T55 (c) manual 0x0080 example is %d bytes, not 41", (int)w80.size());
        else
        {
            const int n80 = MurideoFrame(0x0080, &w80[9], 31, frame, sizeof(frame));
            if (n80 != 41 || memcmp(frame, &w80[0], 41) != 0)
                Fail("T55 (c) 0x0080 VSIF packet frame differs from the manual's example");
        }
        if (MurideoFrame(0x007D, pkt, 251, frame, sizeof(frame)) != -1 || MurideoFrame(0x007D, pkt, 128, frame, 100) != -1)
            Fail("T55 (c) an over-long frame was built");
    }

    // (d) RGB-to-LMS = D65-normalized Hunt-Pointer-Estevez x (P3-D65 RGB -> XYZ),
    // to 1e-3; YCbCr-to-RGB = video-range luma gain 1.1687, offsets 1/16, 1/2, 1/2.
    {
        const double prim[3][2] = { { 0.680, 0.320 }, { 0.265, 0.690 }, { 0.150, 0.060 } };
        const double wx = 0.3127, wy = 0.3290;
        double P[3][3], Pinv[3][3];
        for (int k = 0; k < 3; k++)
        {
            P[0][k] = prim[k][0] / prim[k][1];
            P[1][k] = 1.0;
            P[2][k] = (1.0 - prim[k][0] - prim[k][1]) / prim[k][1];
        }
        const double W[3] = { wx / wy, 1.0, (1.0 - wx - wy) / wy };
        Detail::Invert3(P, Pinv);
        double S[3];
        for (int r = 0; r < 3; r++) S[r] = Pinv[r][0] * W[0] + Pinv[r][1] * W[1] + Pinv[r][2] * W[2];
        const double HPE[3][3] = { { 0.4002, 0.7076, -0.0808 }, { -0.2263, 1.1653, 0.0457 }, { 0.0, 0.0, 0.9182 } };
        double lms[3][3];
        RgbToLmsMatrix(lms);
        double worst = 0.0;
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 3; k++)
            {
                double v = 0.0;
                for (int i = 0; i < 3; i++) v += HPE[r][i] * P[i][k] * S[k];
                worst = fmax(worst, fabs(v - lms[r][k]));
            }
        if (worst > 1e-3)
            Fail("T55 (d) RGB-to-LMS is not HPE(D65) x P3-D65: worst element off by %.5f", worst);
        double m[3][3], off[3], inv[3][3];
        YccToRgbMatrix(m, off);
        if (fabs(m[0][0] - 1.1687) > 1e-4 || m[0][0] != m[1][0] || m[0][0] != m[2][0])
            Fail("T55 (d) luma gain %.5f / %.5f / %.5f, want 1.1687 on every row", m[0][0], m[1][0], m[2][0]);
        if (off[0] != 1.0 / 16 || off[1] != 0.5 || off[2] != 0.5)
            Fail("T55 (d) offsets %.6f %.6f %.6f, want 1/16 1/2 1/2", off[0], off[1], off[2]);
        if (!Detail::Invert3(m, inv))
            Fail("T55 (d) the YCbCr-to-RGB matrix is singular");
    }

    // (e) neutral gray 104 (the round-3 rig patch), black, the seven colors
    {
        const double s = (104.0 / 256.0 - 1.0 / 16.0) * 1.1687;
        const double gray[3] = { s, s, s };
        const int g12[3] = { 1664, 2048, 2048 };
        const unsigned char gp[3] = { 128, 104, 0 };
        CheckPatch("neutral 104", gray, g12, gp, gp);
        const double zero[3] = { 0, 0, 0 };
        const int k12[3] = { 256, 2048, 2048 };
        const unsigned char kp[3] = { 128, 16, 0 };
        CheckPatch("black (signal 0)", zero, k12, kp, kp);
        // seveng_colorcheck.py --predict (level 0.5) gives the high bytes; byte 3
        // holds the 12-bit values' low bits, the chroma's in the HIGH nibble and
        // luma's in the low one. Measured bit by bit on 2026-11-19 (bench
        // traces/srcrange/byte3-p2.txt: the high nibble tints at constant
        // luminance, the low nibble raises luminance 4% untinted); with this
        // layout nibble-n1.txt and hcfr-rig app-67be8663/SEVEN-DV-diag5-orig.chc
        // match ColourSpace within 0.4% on 13 colors. The swapped order pinned
        // here from 29ecd35a (R12) rested on an 11-17 run taken with the
        // generator's cat-0x70 (BT.2020) setting on (hdrpreset-h1.txt).
        struct Row { const char* name; double u[3]; int y12[3]; unsigned char ev[3], od[3]; };
        static const Row c[7] = {
            { "white",   { 1, 1, 1 }, { 2008, 2048, 2048 }, { 128, 125,   8 }, { 128, 125,   8 } },
            { "red",     { 1, 0, 0 }, {  629, 1843, 2944 }, { 115,  39,  53 }, { 184,  39,   5 } },
            { "green",   { 0, 1, 0 }, { 1509, 1357, 1234 }, {  84,  94, 213 }, {  77,  94,  37 } },
            { "blue",    { 0, 0, 1 }, {  382, 2944, 1966 }, { 184,  23,  14 }, { 122,  23, 238 } },
            { "cyan",    { 0, 1, 1 }, { 1636, 2253, 1152 }, { 140, 102, 212 }, {  72, 102,   4 } },
            { "magenta", { 1, 0, 1 }, {  755, 2739, 2862 }, { 171,  47,  51 }, { 178,  47, 227 } },
            { "yellow",  { 1, 1, 0 }, { 1882, 1152, 2130 }, {  72, 117,  10 }, { 133, 117,  42 } } };
        for (int i = 0; i < 7; i++)
        {
            const double rgb[3] = { 0.5 * c[i].u[0], 0.5 * c[i].u[1], 0.5 * c[i].u[2] };
            CheckPatch(c[i].name, rgb, c[i].y12, c[i].ev, c[i].od);
        }
    }

    // (f) every 12-bit Y against a spread of Cb/Cr round-trips through the pixels
    {
        int bad = 0;
        const int chroma[6] = { 0, 1, 15, 2048, 4080, 4095 };
        for (int y = 0; y < 4096; y++)
            for (int a = 0; a < 6; a++)
            {
                const int in[3] = { y, chroma[a], chroma[5 - a] };
                unsigned char e[3], o[3];
                int back[3];
                TunnelPixels(in, e, o);
                if (!Ycc12FromTunnelPixels(e, o, back) || back[0] != in[0] || back[1] != in[1] || back[2] != in[2])
                {
                    if (bad++ < 5)
                        Fail("T55 (f) %d/%d/%d did not round-trip (back %d/%d/%d)", in[0], in[1], in[2], back[0], back[1], back[2]);
                }
            }
        // luma's low bits differ between the two pixels (byte 3's low nibble)
        const unsigned char e[3] = { 128, 104, 0 }, o[3] = { 128, 104, 1 };
        int back[3];
        if (Ycc12FromTunnelPixels(e, o, back))
            Fail("T55 (f) pixels disagreeing on luma accepted");
        // the rig's nibble probe: luma byte 60, low nibble 15 = 12-bit 975, in byte 3's
        // low nibble on both pixels (byte3-p2.txt, 2026-11-19: 0F/0F = +4% luminance, no tint)
        const int probe[3] = { 60 * 16 + 15, 2048, 2048 };
        unsigned char pe[3], po[3];
        TunnelPixels(probe, pe, po);
        if (pe[0] != 128 || pe[1] != 60 || pe[2] != 0x0F || po[2] != 0x0F)
            Fail("T55 (f) 12-bit 975 not (128, 60, 0x0F): (%d, %d, 0x%02X)", pe[0], pe[1], pe[2]);
        // chroma low bits in the high nibble: Cb 2048 + 15 on the even pixel only
        // (byte3-p2.txt: F0 on the even pixel alone tints toward blue at constant luminance)
        const int cprobe[3] = { 1664, 2048 + 15, 2048 };
        TunnelPixels(cprobe, pe, po);
        if (pe[2] != 0xF0 || po[2] != 0x00 || pe[0] != 128 || po[0] != 128)
            Fail("T55 (f) Cb low bits not in the even pixel's high nibble: even 0x%02X odd 0x%02X", pe[2], po[2]);
    }

    // (g) out-of-range signals and values clamp
    {
        const double lo[3] = { -1, -1, -1 }, hi[3] = { 2, 2, 2 };
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double nn[3] = { nan, nan, nan };
        int y[3];
        SignalToYcc12(lo, y);
        if (y[0] != 0 || y[1] != 2048 || y[2] != 2048)
            Fail("T55 (g) signal -1 gave %d/%d/%d, want 0/2048/2048", y[0], y[1], y[2]);
        SignalToYcc12(hi, y);
        if (y[0] != 4095 || y[1] != 2048 || y[2] != 2048)
            Fail("T55 (g) signal 2 gave %d/%d/%d, want 4095/2048/2048", y[0], y[1], y[2]);
        SignalToYcc12(nn, y);
        if (y[0] != 256 || y[1] != 2048 || y[2] != 2048)
            Fail("T55 (g) NaN signal gave %d/%d/%d, want black 256/2048/2048", y[0], y[1], y[2]);
        const double blue2[3] = { 0, 0, 2 };
        SignalToYcc12(blue2, y);
        if (y[1] != 4095)
            Fail("T55 (g) Cb of signal (0,0,2) = %d, want clamped 4095", y[1]);
        const int wild[3] = { -5, 5000, -1 };
        unsigned char e[3], o[3];
        TunnelPixels(wild, e, o);
        if (e[0] != 255 || e[1] != 0 || e[2] != 0xF0 || o[0] != 0 || o[1] != 0 || o[2] != 0x00)
            Fail("T55 (g) -5/5000/-1 not clamped to 0/4095/0 in the pixels");
    }

    // (h)
    {
        unsigned char v[VSIF_BYTES];
        BuildDolbyVsif(v);
        std::vector<unsigned char> found = Hex(kFoundVsif);
        if (v[3] != 0x4B)
            Fail("T55 (h) VSIF checksum %02X, want 4B", v[3]);
        if (found.size() != 31 || memcmp(v, &found[0], 31) != 0)
            Fail("T55 (h) VSIF differs from the frame read back from the device (%d bytes)", (int)found.size());
        unsigned int sum = 0;
        for (int i = 0; i < VSIF_BYTES; i++) sum += v[i];
        if ((sum & 0xFF) != 0)
            Fail("T55 (h) VSIF bytes do not sum to 0 mod 256 (%02X)", sum & 0xFF);
    }

    // (i)
    if (SignalFromVideoCode(16, 8) != 0.0 || SignalFromVideoCode(235, 8) != 1.0
        || SignalFromVideoCode(64, 10) != 0.0 || SignalFromVideoCode(940, 10) != 1.0
        || fabs(SignalFromVideoCode(126, 8) - 110.0 / 219.0) > 1e-12)
        Fail("T55 (i) video code -> signal: 16/235 at 8 bits, 64/940 at 10 bits are not 0/1");

    // (j) the settings combo: Off engages nothing; the three modes carry the
    // rig-measured run modes (Verify = 1, Calibrate = 2, Perceptual = 0)
    if (SettingEngages(0) || SettingEngages(-1) || SettingEngages(4)
        || !SettingEngages(1) || !SettingEngages(2) || !SettingEngages(3))
        Fail("T55 (j) only settings 1..3 engage Dolby Vision");
    if (RunModeForSetting(1) != RUN_MODE_ABSOLUTE || RunModeForSetting(2) != RUN_MODE_RELATIVE
        || RunModeForSetting(3) != RUN_MODE_PERCEPTUAL || RunModeForSetting(0) != RUN_MODE_DEFAULT
        || RunModeForSetting(9) != RUN_MODE_DEFAULT)
        Fail("T55 (j) setting -> run mode: 1/2/3 not 1/2/0, or Off / unknown not the default");

    // (k) finding the reply to a read in what the device sent (sevengdv2 log,
    // 2026-11-11): two late acknowledgments before the 0x807D reply; a CR LF
    // before it on a fresh connection; the 1-byte 0x807F reply
    {
        std::vector<unsigned char> acks = Hex(
            "AB000008000000FFFF7C0000D3AB000008000000FFFF7D0000D2AB0000850000"
            "007D80000000006600002566000039932566F927EEE2256643D9000001000000"
            "080000000800000016D525E603450A082FE00619000002A73D59FFFF00000000"
            "000000000C00010100000FFF002A03000000060100000FFF055500000004040F"
            "FF0FFF00000006FF010000000000000000000000000000000000000000000017"
            "9B95F906");
        std::vector<unsigned char> crlfFirst = Hex(
            "0D0AAB0000850000007D80000000005B00002566000039932566F927EEE22566"
            "43D9000001000000080000000800000016D525E603450A082FE00619000002A7"
            "3D59FFFF00000000000000000C00010100000FFF002A02000000060100000FFF"
            "055500000004040FFF0FFF000000000000000000000000000000000000000000"
            "0000000000000099DFA0EF51");
        std::vector<unsigned char> mode = Hex("AB0000060000007F80014F");
        unsigned char pkt[PACKET_BYTES];
        int at = -1, len = -1;
        BuildMetadataPacket(RUN_MODE_ABSOLUTE, pkt);
        if (acks.size() != 164 || !MurideoFindReply(&acks[0], (int)acks.size(), 0x807D, &at, &len)
            || at != 35 || len != 128 || memcmp(&acks[at], pkt, 128) != 0)
            Fail("T55 (k) 0x807D reply after two acknowledgments not found as the Absolute packet (at %d len %d)", at, len);
        BuildMetadataPacket(RUN_MODE_DEFAULT, pkt);
        at = len = -1;
        if (crlfFirst.size() != 140 || !MurideoFindReply(&crlfFirst[0], (int)crlfFirst.size(), 0x807D, &at, &len)
            || at != 11 || len != 128 || memcmp(&crlfFirst[at], pkt, 128) != 0)
            Fail("T55 (k) 0x807D reply after CR LF not found as the default packet (at %d len %d)", at, len);
        at = len = -1;
        if (!MurideoFindReply(&mode[0], (int)mode.size(), 0x807F, &at, &len) || len != 1 || mode[at] != 1)
            Fail("T55 (k) 0x807F reply not read as VSIF mode 1 (User)");
        if (MurideoFindReply(&mode[0], (int)mode.size(), 0x807D, &at, &len))
            Fail("T55 (k) a 0x807F reply was taken for 0x807D");
        if (MurideoFindReply(&acks[0], 26, 0x807D, &at, &len) || MurideoFindReply(&acks[0], 163, 0x807D, &at, &len))
            Fail("T55 (k) acknowledgments alone, or a truncated reply, taken as the reply");
        std::vector<unsigned char> bad = crlfFirst;
        bad[60] ^= 0x01;
        if (MurideoFindReply(&bad[0], (int)bad.size(), 0x807D, &at, &len))
            Fail("T55 (k) a reply with a wrong checksum was accepted");

        // five unsolicited acknowledgments before the 0x807D reply (65 bytes of them)
        std::vector<unsigned char> five;
        for (int k = 0; k < 5; k++)
            five.insert(five.end(), acks.begin(), acks.begin() + 13);
        five.insert(five.end(), crlfFirst.begin() + 2, crlfFirst.end());
        at = len = -1;
        if (five.size() != 65 + 138 || !MurideoFindReply(&five[0], (int)five.size(), 0x807D, &at, &len)
            || at != 65 + 9 || len != 128 || memcmp(&five[at], pkt, 128) != 0)
            Fail("T55 (k) 0x807D reply after five acknowledgments not found (at %d len %d)", at, len);

        // (l) acknowledgments: AB 00 00 08 00 00 00 FF FF KWlo KWhi status CKSUM
        if (MurideoFindAck(&acks[0], (int)acks.size(), 0x007C) != 0 || MurideoFindAck(&acks[0], (int)acks.size(), 0x007D) != 0)
            Fail("T55 (l) the device's 0x007C / 0x007D acknowledgments not read as status 0");
        if (MurideoFindAck(&acks[0], (int)acks.size(), 0x007F) != -1 || MurideoFindAck(&mode[0], (int)mode.size(), 0x807F) != -1)
            Fail("T55 (l) an acknowledgment found for a command that has none");
        std::vector<unsigned char> refused(acks.begin(), acks.begin() + 13);
        refused[11] = 3;
        refused[12] = (unsigned char)(refused[12] - 3);		// checksum stays valid
        if (MurideoFindAck(&refused[0], 13, 0x007C) != 3)
            Fail("T55 (l) a refusal (status 3) not read as 3");
        refused[12] ^= 0x10;
        if (MurideoFindAck(&refused[0], 13, 0x007C) != -1)
            Fail("T55 (l) an acknowledgment with a wrong checksum was accepted");
        // R6 (rig 2026-11-17): the late 0x007D acknowledgment arrived as CR LF, then the
        // frame, then the 0x807D reply on the same connection
        std::vector<unsigned char> late = Hex("0D0A");
        late.insert(late.end(), acks.begin() + 13, acks.end());
        if (late.size() != 153 || MurideoFindAck(&late[0], (int)late.size(), 0x007D) != 0)
            Fail("T55 (l) a CR LF-prefixed 0x007D acknowledgment not read as status 0");
        at = len = -1;
        if (!MurideoFindReply(&late[0], (int)late.size(), 0x807D, &at, &len) || at != 2 + 13 + 9 || len != 128)
            Fail("T55 (l) the 0x807D reply behind a CR LF-prefixed acknowledgment not found (at %d len %d)", at, len);
    }

    // (m) HCFR's armed state: VSIF mode User + the Dolby VSIF + one of HCFR's packets
    {
        unsigned char v[VSIF_BYTES], p[PACKET_BYTES];
        BuildDolbyVsif(v);
        const int modes[3] = { RUN_MODE_PERCEPTUAL, RUN_MODE_ABSOLUTE, RUN_MODE_RELATIVE };
        for (int m = 0; m < 3; m++)
        {
            BuildMetadataPacket(modes[m], p);
            if (!IsHcfrArmedState(1, v, p))
                Fail("T55 (m) armed state with run mode %d not recognized", modes[m]);
            if (IsHcfrArmedState(0, v, p) || IsHcfrArmedState(2, v, p))
                Fail("T55 (m) VSIF mode Auto / Stop taken for armed");
        }
        BuildMetadataPacket(RUN_MODE_DEFAULT, p);
        if (IsHcfrArmedState(1, v, p))
            Fail("T55 (m) the device's default packet taken for HCFR's");
        BuildMetadataPacket(RUN_MODE_ABSOLUTE, p);
        std::vector<unsigned char> manual = Hex(kManual0080);
        if (manual.size() != 41)
            Fail("T55 (m) the manual's 0x0080 example is %d bytes, not 41", (int)manual.size());
        else if (IsHcfrArmedState(1, &manual[9], p))
            Fail("T55 (m) another VSIF taken for HCFR's");
        // a device left armed with a full-range packet (round 3) is HCFR's armed state too; a
        // full-range packet without a run-mode block is not one HCFR sends
        for (int m = 0; m < 3; m++)
        {
            BuildMetadataPacket(modes[m], p, true);
            if (!IsHcfrArmedState(1, v, p))
                Fail("T55 (m) armed state with the full-range packet, run mode %d, not recognized", modes[m]);
            if (IsHcfrArmedState(0, v, p))
                Fail("T55 (m) VSIF mode Auto with a full-range packet taken for armed");
        }
        BuildMetadataPacket(RUN_MODE_DEFAULT, p, true);
        if (IsHcfrArmedState(1, v, p))
            Fail("T55 (m) a full-range packet without a run mode taken for HCFR's");
        // VSIF mode User + the Dolby VSIF + the device's default packet - the state after a
        // restore whose 0x007D went back and whose 0x0080 did not - is not armed
        BuildMetadataPacket(RUN_MODE_ABSOLUTE, p);
        unsigned char mixed[PACKET_BYTES];
        BuildMetadataPacket(RUN_MODE_DEFAULT, mixed);
        if (IsHcfrArmedState(1, v, mixed))
            Fail("T55 (m) VSIF User + Dolby VSIF + the default packet (half-restored) taken for armed");
        // The rule: armed = VSIF mode User AND HCFR's VSIF AND one of HCFR's packets. A device
        // that rebooted keeps its stored VSIF and packet but comes back in VSIF mode Auto
        // (UART Table-38), which is not sending HCFR's VSIF: with HCFR's VSIF and packet but
        // mode Auto it is not armed.
        if (IsHcfrArmedState(0, v, p))
            Fail("T55 (m) VSIF mode Auto + HCFR's VSIF + HCFR's Absolute packet taken for armed");
    }

    // (n) the found state's hex form in the INI round-trips; malformed text is refused
    {
        unsigned char all[160], back[160];
        for (int i = 0; i < 160; i++) all[i] = (unsigned char)(i * 37 + 11);
        char hex[321];
        BytesToHex(all, 160, hex);
        if (strlen(hex) != 320 || !HexToBytes(hex, back, 160) || memcmp(all, back, 160) != 0)
            Fail("T55 (n) 160 bytes do not round-trip through hex");
        hex[319] = 0;
        if (HexToBytes(hex, back, 160))
            Fail("T55 (n) a short hex string accepted");
        BytesToHex(all, 160, hex);
        hex[5] = 'G';
        if (HexToBytes(hex, back, 160))
            Fail("T55 (n) a non-hex digit accepted");
        if (HexToBytes("", back, 160))
            Fail("T55 (n) an empty INI value accepted");
        std::string longer = std::string(hex).substr(0, 5) + "0" + std::string(hex).substr(6) + "AB";
        if (HexToBytes(longer.c_str(), back, 160))
            Fail("T55 (n) a hex string longer than the record accepted");
    }

    // (o) SEVEN-G frames are byte-identical to the pre-SIX-G builder. Reference: the
    // MuriBuildFrame of GDIGenerator.cpp at 12f5a0ff (before the SIX-G and DV commits),
    // transcribed. Every keyword the SEVEN-G paths send (category settings 0x61-0x70, the
    // 0x008C triplet, the pattern id, the reads, EDID, the DV commands) at every data length
    // up to the one-byte LEN's limit (250), with fixed-seed data.
    {
        struct Old
        {
            static std::vector<unsigned char> Frame(int keyword, const std::vector<unsigned char>& data)
            {
                std::vector<unsigned char> f;
                f.push_back(0xAA); f.push_back(0x00); f.push_back(0x00);
                f.push_back((unsigned char)(5 + data.size()));
                f.push_back(0x00); f.push_back(0x00); f.push_back(0x00);
                f.push_back((unsigned char)(keyword & 0xFF));
                f.push_back((unsigned char)((keyword >> 8) & 0xFF));
                f.insert(f.end(), data.begin(), data.end());
                int sum = 0; for (size_t i = 0; i < f.size(); ++i) sum += f[i];
                f.push_back((unsigned char)((0x100 - (sum & 0xFF)) & 0xFF));
                return f;
            }
        };
        static const int kws[] = { 0x0061, 0x0062, 0x0063, 0x0064, 0x006F, 0x0070, 0x008C, 0x78FB,
            0x8061, 0x8062, 0x8063, 0x8064, 0x8065, 0x8066, 0x806F, 0x8070, 0xB838,
            0x007C, 0x007D, 0x007F, 0x0080, 0x807D, 0x807F, 0x8080 };
        unsigned int seed = 12345u;
        int bad = 0, checked = 0;
        for (size_t k = 0; k < sizeof(kws) / sizeof(kws[0]); k++)
            for (int n = 0; n <= 250; n++)
            {
                std::vector<unsigned char> d(n);
                for (int i = 0; i < n; i++) { seed = seed * 1103515245u + 12345u; d[i] = (unsigned char)(seed >> 16); }
                const std::vector<unsigned char> want = Old::Frame(kws[k], d);
                unsigned char got[260];
                const int len = MurideoFrame(kws[k], n ? &d[0] : NULL, n, got, (int)sizeof(got));
                checked++;
                if (len != (int)want.size() || memcmp(got, &want[0], want.size()) != 0)
                    if (bad++ < 5)
                        Fail("T55 (o) keyword 0x%04X, %d data bytes: frame differs from the pre-SIX-G builder", kws[k], n);
            }
        if (checked != 24 * 251)
            Fail("T55 (o) %d frames checked, want %d", checked, 24 * 251);
    }

    // (p) R8: a found state that is Dolby Vision ON (VSIF mode User + the Dolby VSIF read back
    // on 11-11) is put back as VSIF mode Auto + the default metadata block; mode Auto or Stop
    // with the Dolby VSIF, or User with another VSIF, is not DV on
    {
        std::vector<unsigned char> dv = Hex(kFoundVsif);
        std::vector<unsigned char> other = Hex(kManual0080);
        if (dv.size() != 31 || other.size() != 41)
            Fail("T55 (p) reference VSIFs are %d / %d bytes, not 31 / 41", (int)dv.size(), (int)other.size());
        else
        {
            if (!FoundStateIsDolbyVisionOn(1, &dv[0]))
                Fail("T55 (p) VSIF mode User + the Dolby VSIF not taken for DV on");
            if (FoundStateIsDolbyVisionOn(0, &dv[0]) || FoundStateIsDolbyVisionOn(2, &dv[0]))
                Fail("T55 (p) VSIF mode Auto / Stop with the Dolby VSIF taken for DV on");
            if (FoundStateIsDolbyVisionOn(1, &other[9]))
                Fail("T55 (p) VSIF mode User with the manual's VSIF taken for DV on");
            unsigned char mode = 1, meta[PACKET_BYTES];
            BuildMetadataPacket(RUN_MODE_ABSOLUTE, meta);
            DolbyVisionOffFoundState(&mode, meta);
            std::vector<unsigned char> want = Hex(kDefaultHex);
            if (mode != 0 || want.size() != 128 || memcmp(meta, &want[0], 128) != 0)
                Fail("T55 (p) DV-on found state not put back as VSIF mode Auto + the device's default packet (mode %d)", mode);
        }
        // The SETs of an Off (real-gen3-r8, 2026-11-19 10:53:43: a device found holding HCFR's
        // armed state got only 0x007F 00). Found armed (restoreAll false): the default packet
        // 0x007D, then 0x007F - no 0x0080, the VSIF stays. A full record: 0x007D, 0x0080, 0x007F.
        int kw[RESTORE_MAX_SETS];
        int n = RestoreKeywords(false, kw);
        if (n != 2 || kw[0] != 0x007D || kw[1] != 0x007F)
            Fail("T55 (p) Off after a found armed state: %d SETs (%04X %04X), want 0x007D then 0x007F",
                 n, n > 0 ? kw[0] : 0, n > 1 ? kw[1] : 0);
        n = RestoreKeywords(true, kw);
        if (n != 3 || kw[0] != 0x007D || kw[1] != 0x0080 || kw[2] != 0x007F)
            Fail("T55 (p) Off with a full record: %d SETs, want 0x007D, 0x0080, 0x007F", n);
        // What a found armed state holds for the 0x007D: HCFR's packet becomes the default one,
        // and the VSIF mode Auto.
        {
            unsigned char v[VSIF_BYTES], armedMeta[PACKET_BYTES];
            BuildDolbyVsif(v);
            BuildMetadataPacket(RUN_MODE_ABSOLUTE, armedMeta);
            unsigned char m = 1;
            if (!IsHcfrArmedState(m, v, armedMeta))
                Fail("T55 (p) HCFR's armed Verify state not recognized");
            DolbyVisionOffFoundState(&m, armedMeta);
            std::vector<unsigned char> want = Hex(kDefaultHex);
            if (m != 0 || want.size() != 128 || memcmp(armedMeta, &want[0], 128) != 0)
                Fail("T55 (p) found armed state not put back as VSIF mode Auto + the default packet");
        }
    }

    // (q) the black a settings Apply / "Patterns off" sends is the black of HCFR's patch range
    // at the frame's depth (rig 2026-11-19 11:20:07: code 0 went out with the page at 16 - 235).
    // 16 - 235: the 0% code of PiPercentToCode at 8 and 10 bits (16, 64), 16 << 4 = 256 at 12;
    // 0 - 255: code 0 at every depth. Exact integers.
    {
        if (MurideoBlackCode(true, 0) != 16 || MurideoBlackCode(true, 0) != PiPercentToCode(0.0, true, 8))
            Fail("T55 (q) 16 - 235 black at 8 bits = %d, want 16", MurideoBlackCode(true, 0));
        if (MurideoBlackCode(true, 1) != 64 || MurideoBlackCode(true, 1) != PiPercentToCode(0.0, true, 10))
            Fail("T55 (q) 16 - 235 black at 10 bits = %d, want 64", MurideoBlackCode(true, 1));
        if (MurideoBlackCode(true, 2) != 256)
            Fail("T55 (q) 16 - 235 black at 12 bits = %d, want 256", MurideoBlackCode(true, 2));
        for (int d = 0; d <= 2; d++)
            if (MurideoBlackCode(false, d) != 0 || PiPercentToCode(0.0, false, (d == 1) ? 10 : 8) != 0)
                Fail("T55 (q) 0 - 255 black at depth byte %d = %d, want 0", d, MurideoBlackCode(false, d));
    }

    // (r) the found state's INI record: VSIF mode, VSIF, metadata, then the generator's cat-0x70
    // setting (0 / 1) and its cat-0x6F HDR mode (0 - 10) found before the first engage, each 0xFF
    // when not recorded - 162 bytes, 324 hex digits. Older records read with the missing fields
    // not recorded, so Off leaves those settings alone: round 3's 161 bytes / 322 digits (cat 0x70
    // only) and the build before it's 160 / 320 (neither). Exact bytes; nothing else is a record.
    {
        unsigned char v[VSIF_BYTES], m[PACKET_BYTES], v2[VSIF_BYTES], m2[PACKET_BYTES], mode2 = 9;
        BuildDolbyVsif(v);
        BuildMetadataPacket(RUN_MODE_RELATIVE, m);
        if (FOUND_RECORD_V1_BYTES != 160 || FOUND_RECORD_V2_BYTES != 161 || FOUND_RECORD_BYTES != 162
            || FOUND_GAMUT_NOT_RECORDED != -1 || FOUND_HDR_NOT_RECORDED != -1)
            Fail("T55 (r) record sizes %d / %d / %d, not-recorded %d / %d: want 160 / 161 / 162 / -1 / -1",
                 (int)FOUND_RECORD_V1_BYTES, (int)FOUND_RECORD_V2_BYTES, (int)FOUND_RECORD_BYTES,
                 (int)FOUND_GAMUT_NOT_RECORDED, (int)FOUND_HDR_NOT_RECORDED);
        char hex[2 * FOUND_RECORD_BYTES + 1];
        struct Rv { int gamut, hdr; const char* tail; };
        const Rv rv[] = {
            { 0, 0, "0000" }, { 1, 0, "0100" }, { 0, 1, "0001" }, { 1, 3, "0103" }, { 0, 10, "000A" },
            { FOUND_GAMUT_NOT_RECORDED, 2, "FF02" }, { 1, FOUND_HDR_NOT_RECORDED, "01FF" },
            { FOUND_GAMUT_NOT_RECORDED, FOUND_HDR_NOT_RECORDED, "FFFF" },
        };
        for (int k = 0; k < (int)(sizeof(rv) / sizeof(rv[0])); k++)
        {
            FoundRecordToHex(1, v, m, rv[k].gamut, rv[k].hdr, hex);
            int g = 77, h = 77; mode2 = 9;
            memset(v2, 0, sizeof(v2)); memset(m2, 0, sizeof(m2));
            if (strlen(hex) != 324 || strcmp(hex + 320, rv[k].tail) != 0)
                Fail("T55 (r) cat-0x70 %d, cat-0x6F %d written as \"%s\", want 324 digits ending %s",
                     rv[k].gamut, rv[k].hdr, hex + 320, rv[k].tail);
            if (!FoundRecordFromHex(hex, &mode2, v2, m2, &g, &h) || mode2 != 1 || g != rv[k].gamut || h != rv[k].hdr
                || memcmp(v, v2, VSIF_BYTES) != 0 || memcmp(m, m2, PACKET_BYTES) != 0)
                Fail("T55 (r) record with cat-0x70 %d, cat-0x6F %d does not round-trip (mode %d, %d, %d)",
                     rv[k].gamut, rv[k].hdr, mode2, g, h);
        }
        // the first 320 digits are the record of two builds ago, the first 322 round 3's, byte for byte
        unsigned char all[161];
        all[0] = 1; memcpy(all + 1, v, VSIF_BYTES); memcpy(all + 1 + VSIF_BYTES, m, PACKET_BYTES);
        char old[321], r3[323];
        BytesToHex(all, 160, old);
        FoundRecordToHex(1, v, m, 1, 2, hex);
        all[160] = 1;
        BytesToHex(all, 161, r3);
        if (strncmp(hex, old, 320) != 0 || strncmp(hex, r3, 322) != 0)
            Fail("T55 (r) the first 320 / 322 digits differ from the earlier builds' records");
        // two builds ago, 320 digits: neither setting recorded
        int g = 5, h = 5; mode2 = 9;
        memset(v2, 0, sizeof(v2)); memset(m2, 0, sizeof(m2));
        if (!FoundRecordFromHex(old, &mode2, v2, m2, &g, &h) || g != FOUND_GAMUT_NOT_RECORDED || h != FOUND_HDR_NOT_RECORDED
            || mode2 != 1 || memcmp(v, v2, VSIF_BYTES) != 0 || memcmp(m, m2, PACKET_BYTES) != 0)
            Fail("T55 (r) a 320-digit record not read with both settings not recorded (%d, %d)", g, h);
        // round 3, 322 digits: cat 0x70 as recorded (00, 01, FF), the HDR mode not recorded
        const int r3g[3] = { 0, 1, 0xFF };
        for (int k = 0; k < 3; k++)
        {
            all[160] = (unsigned char)r3g[k];
            BytesToHex(all, 161, r3);
            const int wantG = (r3g[k] == 0xFF) ? (int)FOUND_GAMUT_NOT_RECORDED : r3g[k];
            g = 5; h = 5; mode2 = 9;
            memset(v2, 0, sizeof(v2)); memset(m2, 0, sizeof(m2));
            if (!FoundRecordFromHex(r3, &mode2, v2, m2, &g, &h) || g != wantG || h != FOUND_HDR_NOT_RECORDED
                || mode2 != 1 || memcmp(v, v2, VSIF_BYTES) != 0 || memcmp(m, m2, PACKET_BYTES) != 0)
                Fail("T55 (r) a 322-digit record ending %02X read as cat-0x70 %d, cat-0x6F %d; want %d, not recorded",
                     r3g[k], g, h, wantG);
        }
        // 321, 323 and 326 digits, a bad last digit, an empty value: refused, outputs untouched
        FoundRecordToHex(1, v, m, 1, 2, hex);
        const std::string s324(hex);
        const std::string bad[5] = { s324.substr(0, 321), s324.substr(0, 323), s324 + "00", s324.substr(0, 323) + "G", std::string() };
        for (int k = 0; k < 5; k++)
        {
            mode2 = 9; g = 5; h = 5;
            if (FoundRecordFromHex(bad[k].c_str(), &mode2, v2, m2, &g, &h) || mode2 != 9 || g != 5 || h != 5)
                Fail("T55 (r) malformed record %d (%d digits) accepted or outputs changed", k, (int)bad[k].size());
        }
    }

    // (s) full range (round 3, HCFR's patch range 0 - 255). Encoder: R'G'B' = code / 255 (or
    // / 1023); Y' = 0.2126 R' + 0.7152 G' + 0.0722 B', Cb' = (B' - Y') / 1.8556, Cr' = (R' - Y')
    // / 1.5748; Y = round(4095 Y'), Cb / Cr = round(2048 + 4095 C'), clamped 0..4095 (BT.2100
    // full-range quantization at 12 bits). Hand-computed, exact integers:
    //   8-bit gray 128:  Y' = 128/255 = 0.501961, 4095 Y' = 2055.53 -> 2056; Cb = Cr = 2048
    //   8-bit red 128:   Y' = 0.2126 x 0.501961 = 0.106717 -> 437.006 -> 437;
    //                    Cb = 2048 - 4095 x 0.106717 / 1.8556 = 1812.494 -> 1812;
    //                    Cr = 2048 + 4095 x 0.395244 / 1.5748 = 3075.765 -> 3076
    //   8-bit black 0:   0, 2048, 2048          8-bit white 255: 4095, 2048, 2048
    //   10-bit gray 512: 4095 x 512/1023 = 2049.501 -> 2050; 10-bit white 1023: 4095
    //   clamp: 8-bit red 255 gives Cr 2048 + 4095 x 0.7874 / 1.5748 = 4095.5 -> 4095, Y 870.597
    //   -> 871, Cb 1578.827 -> 1579; 8-bit blue 255 gives Cb 4095.5 -> 4095, Y 295.659 -> 296,
    //   Cr 1860.256 -> 1860; codes 300 / -5 clamp Y to 4095 / 0.
    {
        struct Fr { const char* name; int code[3]; int bits; int y12[3]; };
        static const Fr f[] = {
            { "8-bit gray 128",   { 128, 128, 128 },     8, { 2056, 2048, 2048 } },
            { "8-bit red 128",    { 128,   0,   0 },     8, {  437, 1812, 3076 } },
            { "8-bit black 0",    {   0,   0,   0 },     8, {    0, 2048, 2048 } },
            { "8-bit white 255",  { 255, 255, 255 },     8, { 4095, 2048, 2048 } },
            { "10-bit gray 512",  { 512, 512, 512 },    10, { 2050, 2048, 2048 } },
            { "10-bit white",     { 1023, 1023, 1023 }, 10, { 4095, 2048, 2048 } },
            { "8-bit red 255",    { 255,   0,   0 },     8, {  871, 1579, 4095 } },
            { "8-bit blue 255",   {   0,   0, 255 },     8, {  296, 4095, 1860 } },
            { "8-bit code 300",   { 300, 300, 300 },     8, { 4095, 2048, 2048 } },
            { "8-bit code -5",    {  -5,  -5,  -5 },     8, {    0, 2048, 2048 } } };
        for (size_t k = 0; k < sizeof(f) / sizeof(f[0]); k++)
        {
            int y[3];
            FullRangeCodeToYcc12(f[k].code, f[k].bits, y);
            if (y[0] != f[k].y12[0] || y[1] != f[k].y12[1] || y[2] != f[k].y12[2])
                Fail("T55 (s) %s: Y/Cb/Cr %d/%d/%d, want %d/%d/%d", f[k].name, y[0], y[1], y[2],
                     f[k].y12[0], f[k].y12[1], f[k].y12[2]);
        }
        // the pixels, in the measured byte-3 layout (chroma low bits high, luma low bits low)
        unsigned char e[3], o[3];
        const int gray[3] = { 128, 128, 128 }, red[3] = { 128, 0, 0 }, black[3] = { 0, 0, 0 };
        EncodeFullRangePatch(gray, 8, e, o);
        if (e[0] != 128 || e[1] != 128 || e[2] != 0x08 || o[0] != 128 || o[1] != 128 || o[2] != 0x08)
            Fail("T55 (s) gray 128 pixels (%d,%d,%d) (%d,%d,%d), want (128,128,8) twice", e[0], e[1], e[2], o[0], o[1], o[2]);
        EncodeFullRangePatch(red, 8, e, o);			// Y 437 = 27:5, Cb 1812 = 113:4, Cr 3076 = 192:4
        if (e[0] != 113 || e[1] != 27 || e[2] != 0x45 || o[0] != 192 || o[1] != 27 || o[2] != 0x45)
            Fail("T55 (s) red 128 pixels (%d,%d,%d) (%d,%d,%d), want (113,27,0x45) (192,27,0x45)", e[0], e[1], e[2], o[0], o[1], o[2]);
        EncodeFullRangePatch(black, 8, e, o);
        if (e[0] != 128 || e[1] != 0 || e[2] != 0 || o[0] != 128 || o[1] != 0 || o[2] != 0)
            Fail("T55 (s) full-range black pixels not (128,0,0) twice");

        // The full-range packet: the matrix from Kr 0.2126, Kb 0.0722 (Kg 0.7152) at 1/8192 -
        // 1 -> 8192; 2(1 - Kr) = 1.5748 -> 12900.76 -> 12901; 2Kb(1 - Kb)/Kg = 0.187324 ->
        // 1534.56 -> -1535; 2Kr(1 - Kr)/Kg = 0.468124 -> 3834.87 -> -3835; 2(1 - Kb) = 1.8556 ->
        // 15201.08 -> 15201 - and offsets luma 0, chroma 1/2 = 0x08000000.
        static const int wantM[9] = { 8192, 0, 12901, 8192, -1535, -3835, 8192, 15201, 0 };
        static const unsigned int wantOff[3] = { 0u, 0x08000000u, 0x08000000u };
        const int modes[4] = { RUN_MODE_DEFAULT, RUN_MODE_PERCEPTUAL, RUN_MODE_ABSOLUTE, RUN_MODE_RELATIVE };
        for (int mi = 0; mi < 4; mi++)
        {
            unsigned char lp[PACKET_BYTES], lp2[PACKET_BYTES], fp[PACKET_BYTES];
            BuildMetadataPacket(modes[mi], lp);
            BuildMetadataPacket(modes[mi], lp2, false);
            BuildMetadataPacket(modes[mi], fp, true);
            if (memcmp(lp, lp2, PACKET_BYTES) != 0)
                Fail("T55 (s) run mode %d: the 16 - 235 packet differs from the default-argument one", modes[mi]);
            for (int k = 0; k < 9; k++)
            {
                const int v = (short)((fp[7 + 2 * k] << 8) | fp[8 + 2 * k]);
                if (v != wantM[k])
                    Fail("T55 (s) run mode %d: full-range matrix element %d = %d, want %d", modes[mi], k, v, wantM[k]);
            }
            for (int k = 0; k < 3; k++)
            {
                const unsigned int v = ((unsigned int)fp[25 + 4 * k] << 24) | ((unsigned int)fp[26 + 4 * k] << 16)
                                     | ((unsigned int)fp[27 + 4 * k] << 8) | fp[28 + 4 * k];
                if (v != wantOff[k])
                    Fail("T55 (s) run mode %d: full-range offset %d = %08X, want %08X", modes[mi], k, v, wantOff[k]);
            }
            // everything else as in the 16 - 235 packet: bytes 0..6 and 37..123
            int diffs = 0;
            for (int b = 0; b < 124; b++)
                if ((b < 7 || b >= 37) && fp[b] != lp[b]) diffs++;
            if (diffs)
                Fail("T55 (s) run mode %d: %d byte(s) outside the matrix and offsets differ from the 16 - 235 packet", modes[mi], diffs);
            if (fp[68] != 1)
                Fail("T55 (s) run mode %d: the \"full range\" byte (68) is %d, want 1 (as in the 16 - 235 packet)", modes[mi], fp[68]);
            // its own CRC
            const unsigned int crc = Crc32Mpeg2(fp, 124);
            const unsigned int tail = ((unsigned int)fp[124] << 24) | ((unsigned int)fp[125] << 16)
                                    | ((unsigned int)fp[126] << 8) | fp[127];
            if (crc != tail)
                Fail("T55 (s) run mode %d: full-range packet CRC %08X, trailer %08X", modes[mi], crc, tail);
        }
        // the 16 - 235 packets are byte for byte the device's (as in (b)), with the argument given
        unsigned char lp[PACKET_BYTES];
        BuildMetadataPacket(RUN_MODE_ABSOLUTE, lp, false);
        std::vector<unsigned char> want = Hex(kAbsoluteHex);
        if (want.size() != 128 || memcmp(lp, &want[0], 128) != 0)
            Fail("T55 (s) the 16 - 235 Verify packet is no longer the device's 128 bytes");
        // the full-range Verify packet is byte for byte the one the rig's full-range run sent and
        // the device echoed (bench traces/srcrange/srcrange-full2.txt, variant X2, 2026-11-19
        // 13:35; gray 0.95 - 1.02 and colors 0.977 - 1.027 of the legal run, srcrange-full2.csv)
        static const char* kFullX2Hex =
            "000000006600002000000032652000fa01f10520003b61000000000000080000"
            "000800000016d525e603450a082fe00619000002a73d59ffff00000000000000"
            "000c00010100000fff002a03000000060100000fff055500000004040fff0fff"
            "00000006ff01000000000000000000000000000000000000000000008f9ed18f";
        BuildMetadataPacket(RUN_MODE_ABSOLUTE, lp, true);
        std::vector<unsigned char> x2 = Hex(kFullX2Hex);
        if (x2.size() != 128 || memcmp(lp, &x2[0], 128) != 0)
            Fail("T55 (s) the full-range Verify packet differs from the rig's X2 packet");
    }

    // (t) the order of a whole restore (RestoreSteps): the DV SETs, the normal black, then the
    // found HDR mode (cat 0x6F), then the found cat-0x70 value LAST - neither before the black
    // (rig 2026-11-19 16:10:36, bench traces/real-gen5-bt2020/transcript.log: HEX70NUM1 then the
    // black read back HEX70NUM0). A value of 0 or not recorded sends no command for that
    // setting. Exact sequences.
    {
        struct Rs { bool all; int gamut; int hdr; int n; int want[RESTORE_MAX_STEPS]; };
        const int B = RESTORE_STEP_NORMAL_BLACK;
        const int NG = FOUND_GAMUT_NOT_RECORDED, NH = FOUND_HDR_NOT_RECORDED;
        const Rs rs[] = {
            { true,  1,  0,  5, { 0x007D, 0x0080, 0x007F, B, 0x0070 } },
            { false, 1,  0,  4, { 0x007D, 0x007F, B, 0x0070 } },
            { true,  0,  0,  4, { 0x007D, 0x0080, 0x007F, B } },
            { true,  NG, NH, 4, { 0x007D, 0x0080, 0x007F, B } },
            { false, 0,  NH, 3, { 0x007D, 0x007F, B } },
            { true,  1,  2,  6, { 0x007D, 0x0080, 0x007F, B, 0x006F, 0x0070 } },
            { false, 1,  10, 5, { 0x007D, 0x007F, B, 0x006F, 0x0070 } },
            { true,  0,  3,  5, { 0x007D, 0x0080, 0x007F, B, 0x006F } },
            { true,  NG, 1,  5, { 0x007D, 0x0080, 0x007F, B, 0x006F } },
            { true,  1,  NH, 5, { 0x007D, 0x0080, 0x007F, B, 0x0070 } },
        };
        for (int k = 0; k < (int)(sizeof(rs) / sizeof(rs[0])); k++)
        {
            int got[RESTORE_MAX_STEPS];
            const int n = RestoreSteps(rs[k].all, rs[k].gamut, rs[k].hdr, got);
            bool same = (n == rs[k].n);
            for (int s = 0; same && s < n; s++) if (got[s] != rs[k].want[s]) same = false;
            if (!same)
                Fail("T55 (t) restore %d (record %s, cat-0x70 %d, cat-0x6F %d): %d steps, last two %d %d, want %d steps ending %d %d",
                     k, rs[k].all ? "full" : "R8", rs[k].gamut, rs[k].hdr, n, n > 1 ? got[n - 2] : 0, n > 0 ? got[n - 1] : 0,
                     rs[k].n, rs[k].want[rs[k].n - 2], rs[k].want[rs[k].n - 1]);
        }
        if (RESTORE_STEP_NORMAL_BLACK >= 0 || RESTORE_MAX_STEPS != 6)
            Fail("T55 (t) black step %d / max steps %d: want a negative marker / 6", (int)RESTORE_STEP_NORMAL_BLACK, (int)RESTORE_MAX_STEPS);
    }

    // (u) the settings Apply, one output item (ApplyItemSends / ApplyItemStores; Kyle,
    // 2026-11-20): sent when the dialog shows a value the device, read at the Apply, does not
    // hold or did not report; stored when shown and the device holds it - it landed, or it was
    // read equal. "(unchanged)" is neither. The stored value is no input: a value equal to it
    // and to what the dialog opened with is still sent when the device differs (rig 2026-11-20
    // 11:05). Exact truth table.
    {
        const int U = APPLY_ITEM_UNCHANGED, X = APPLY_ITEM_UNREADABLE;
        struct Ai { int shown, device; bool landed, send, store; };
        const Ai ai[] = {
            {  1,  0, false, true,  false },   // differs: sent; not taken (a failed Apply): not stored
            {  1,  0, true,  true,  true  },   // differs, sent and taken: stored
            {  1,  1, false, false, true  },   // agrees: not sent, stored all the same
            {  0,  0, false, false, true  },   // agrees at 0 (0 is a value, not "unchanged")
            {  0,  1, true,  true,  true  },
            {  1,  X, false, true,  false },   // not reported: sent; stored only once taken
            {  1,  X, true,  true,  true  },
            {  U,  3, false, false, false },   // "(unchanged)": neither, whatever the device holds
            {  U,  X, false, false, false },
            {  U,  X, true,  false, false },
            { 20, 32, true,  true,  true  },   // timing id 20 (1080p 60Hz) over a device at 32
            { 32, 32, false, false, true  },
        };
        for (int k = 0; k < (int)(sizeof(ai) / sizeof(ai[0])); k++)
        {
            const bool s = ApplyItemSends(ai[k].shown, ai[k].device);
            const bool t = ApplyItemStores(ai[k].shown, ai[k].device, ai[k].landed);
            if (s != ai[k].send || t != ai[k].store)
                Fail("T55 (u) item %d (shown %d, device %d, landed %d): send %d store %d, want %d %d",
                     k, ai[k].shown, ai[k].device, (int)ai[k].landed, (int)s, (int)t, (int)ai[k].send, (int)ai[k].store);
        }
        if (APPLY_ITEM_UNCHANGED >= 0 || APPLY_ITEM_UNREADABLE >= 0)
            Fail("T55 (u) the unchanged / unreadable markers %d / %d are not negative", (int)APPLY_ITEM_UNCHANGED, (int)APPLY_ITEM_UNREADABLE);
    }

    // (v) HcfrArmedMode names the packet on an armed device: each of HCFR's twelve packets
    // (three run modes x two ranges x two containers) under VSIF mode User and the Dolby VSIF
    // gives back its own run mode, range and container; the twelve are distinct; VSIF mode
    // Auto, the default packet or another VSIF is not armed and leaves the outputs as they were.
    // IsHcfrArmedState agrees on each.
    {
        unsigned char v[VSIF_BYTES], p[PACKET_BYTES];
        unsigned char all12[12][PACKET_BYTES];
        BuildDolbyVsif(v);
        const int modes[3] = { RUN_MODE_PERCEPTUAL, RUN_MODE_ABSOLUTE, RUN_MODE_RELATIVE };
        const char* cname[2] = { "P3-D65", "BT.2020" };
        for (int c = 0; c < CONTAINER_COUNT; c++)
        for (int full = 0; full < 2; full++)
            for (int m = 0; m < 3; m++)
            {
                BuildMetadataPacket(modes[m], p, full != 0, c);
                memcpy(all12[c * 6 + full * 3 + m], p, PACKET_BYTES);
                int rm = 99, ct = 99; bool fr = (full == 0);
                if (!HcfrArmedMode(1, v, p, &rm, &fr, &ct) || rm != modes[m] || fr != (full != 0) || ct != c)
                    Fail("T55 (v) run mode %d, %s range, %s: armed state read as run mode %d, %s range, container %d",
                         modes[m], full ? "full" : "video", cname[c], rm, fr ? "full" : "video", ct);
                if (!IsHcfrArmedState(1, v, p))
                    Fail("T55 (v) run mode %d, %s range, %s: IsHcfrArmedState disagrees", modes[m], full ? "full" : "video", cname[c]);
                rm = 99; fr = true; ct = 99;
                if (HcfrArmedMode(0, v, p, &rm, &fr, &ct) || rm != 99 || !fr || ct != 99)
                    Fail("T55 (v) run mode %d, %s range, %s under VSIF mode Auto: taken for armed or outputs touched",
                         modes[m], full ? "full" : "video", cname[c]);
            }
        for (int a = 0; a < 12; a++)
            for (int b = a + 1; b < 12; b++)
                if (memcmp(all12[a], all12[b], PACKET_BYTES) == 0)
                    Fail("T55 (v) packets %d and %d of the twelve are the same bytes", a, b);
        int rm = 99; bool fr = true;
        BuildMetadataPacket(RUN_MODE_DEFAULT, p);
        if (HcfrArmedMode(1, v, p, &rm, &fr) || rm != 99 || !fr)
            Fail("T55 (v) the default packet taken for armed or outputs touched (run mode %d)", rm);
        BuildMetadataPacket(RUN_MODE_ABSOLUTE, p);
        v[5] ^= 0x01;
        if (HcfrArmedMode(1, v, p, &rm, &fr) || rm != 99 || !fr)
            Fail("T55 (v) another VSIF taken for armed or outputs touched (run mode %d)", rm);
    }

    // (w) the Dolby Vision choice at a settings Apply (DvApplyActionFor / DvApplyNeedsRead):
    // compared with the device's state read at the Apply, never with the stored choice. Rig
    // 2026-11-20 11:05: Verify stored and shown, the device not armed - the Apply must engage.
    {
        const int A = DV_DEVICE_ARMED, N = DV_DEVICE_NOT_ARMED, X = DV_DEVICE_UNREADABLE;
        const int PE = RUN_MODE_PERCEPTUAL, AB = RUN_MODE_ABSOLUTE, RE = RUN_MODE_RELATIVE, D = RUN_MODE_DEFAULT;
        const int NOTHING = DV_APPLY_NOTHING, CONFIRM = DV_APPLY_CONFIRM, ENGAGE = DV_APPLY_ENGAGE,
                  OFF = DV_APPLY_OFF, NOREPLY = DV_APPLY_NO_REPLY;
        // cont / devCont: the container the choice would declare and the one on the device. The
        // rows that name none leave both value-initialized: 0 = CONTAINER_P3_D65 (checked below).
        const int P3 = CONTAINER_P3_D65, B2 = CONTAINER_BT2020;
        struct Dv { int setting; bool full; int device, devMode; bool devFull, record; int want; int cont, devCont; };
        const Dv dv[] = {
            { 1, false, N, D,  false, false, ENGAGE  },   // the 11:05 case, no record
            { 1, false, N, D,  false, true,  ENGAGE  },   // the 11:05 case, a record (INI / this session)
            { 1, false, A, AB, false, false, CONFIRM },   // armed this way by an earlier session
            { 1, false, A, AB, false, true,  CONFIRM },
            { 2, false, A, RE, false, true,  CONFIRM },
            { 3, true,  A, PE, true,  true,  CONFIRM },
            { 1, true,  A, AB, true,  false, CONFIRM },
            { 1, false, A, RE, false, true,  ENGAGE  },   // another run mode
            { 2, false, A, AB, false, true,  ENGAGE  },
            { 3, false, A, AB, false, false, ENGAGE  },
            { 1, true,  A, AB, false, true,  ENGAGE  },   // the other range
            { 1, false, A, AB, true,  true,  ENGAGE  },
            { 1, false, X, D,  false, false, NOREPLY },   // engaging, reads unanswered
            { 2, true,  X, D,  false, true,  NOREPLY },
            { 0, false, A, AB, false, true,  OFF     },   // Off, a record
            { 0, false, N, D,  false, true,  OFF     },   // a record: the Off path whatever the device holds
            { 0, false, X, D,  false, true,  OFF     },   // a record: no read made
            { 0, false, A, RE, true,  false, OFF     },   // HCFR's armed state, no record (R8)
            { 0, false, N, D,  false, false, NOTHING },   // nothing of HCFR's
            { 0, true,  N, D,  false, false, NOTHING },
            { 0, false, X, D,  false, false, NOTHING },   // Off, no record, reads unanswered: nothing of
                                                          // HCFR's to undo (Kyle, 2026-12-09; was NO_REPLY)
            { 0, true,  X, D,  false, false, NOTHING },
            { 4, false, N, D,  false, false, NOTHING },   // a value no build wrote reads as Off
            { -1, false, A, AB, false, false, OFF    },
            // the container (Kyle, 2026-11-20): armed with the reference's container confirms;
            // armed with the other one - the reference changed since the engage - arms again
            { 1, false, A, AB, false, true,  CONFIRM, B2, B2 },
            { 2, true,  A, RE, true,  false, CONFIRM, B2, B2 },
            { 1, false, A, AB, false, true,  ENGAGE,  B2, P3 },   // P3 on the device, Rec2020 now
            { 1, false, A, AB, false, true,  ENGAGE,  P3, B2 },
            { 3, true,  A, PE, true,  true,  ENGAGE,  B2, P3 },
            { 1, false, N, D,  false, true,  ENGAGE,  B2, P3 },
            { 0, false, A, AB, false, false, OFF,     P3, B2 },   // Off: a device armed in BT.2020 is HCFR's (R8)
            { 0, false, N, D,  false, false, NOTHING, B2, P3 },
        };
        if (CONTAINER_P3_D65 != 0)
            Fail("T55 (w) CONTAINER_P3_D65 is %d: the rows without a container are not P3-D65", (int)CONTAINER_P3_D65);
        for (int k = 0; k < (int)(sizeof(dv) / sizeof(dv[0])); k++)
        {
            const int got = DvApplyActionFor(dv[k].setting, dv[k].full, dv[k].cont, dv[k].device, dv[k].devMode,
                                             dv[k].devFull, dv[k].devCont, dv[k].record);
            if (got != dv[k].want)
                Fail("T55 (w) row %d (choice %d, %s range, container %d, device %d run mode %d %s container %d, record %d): action %d, want %d",
                     k, dv[k].setting, dv[k].full ? "full" : "video", dv[k].cont, dv[k].device, dv[k].devMode,
                     dv[k].devFull ? "full" : "video", dv[k].devCont, (int)dv[k].record, got, dv[k].want);
        }
        struct Nr { int setting; bool record, want; };
        const Nr nr[] = { { 0, true, false }, { 0, false, true }, { 1, true, true }, { 2, false, true }, { 3, true, true } };
        for (int k = 0; k < (int)(sizeof(nr) / sizeof(nr[0])); k++)
            if (DvApplyNeedsRead(nr[k].setting, nr[k].record) != nr[k].want)
                Fail("T55 (w) needs-read for choice %d, record %d: %d, want %d", nr[k].setting, (int)nr[k].record,
                     (int)!nr[k].want, (int)nr[k].want);
        // an engaging choice whose reads got no reply still sends nothing: the device's state is not
        // known (only Off with no record takes an unreadable device as nothing to undo)
        for (int s = 1; s < DV_SETTING_COUNT; s++)
            for (int r = 0; r < 2; r++)
                for (int c = 0; c < CONTAINER_COUNT; c++)
                {
                    const int got = DvApplyActionFor(s, r != 0, c, X, D, false, P3, r != 0);
                    if (got != NOREPLY)
                        Fail("T55 (w) engaging choice %d, record %d, container %d, reads unanswered: action %d, want %d (no reply)",
                             s, r, c, got, NOREPLY);
                }
        if (NOTHING == CONFIRM || CONFIRM == ENGAGE || ENGAGE == OFF || OFF == NOREPLY || NOTHING == NOREPLY || A == N || N == X || A == X)
            Fail("T55 (w) the action / device markers are not distinct");
    }

    // (x) the BT.2020 container (Kyle, 2026-11-20). The packet declares the TRANSPORT of the
    // active reference: UHDTV (DCI-P3/D65) -> the device's P3-D65 packet; UHDTV2 (Rec2020),
    // with UHDTV3 / UHDTV4 that travel in it -> the BT.2020 packet; anything else -> none.
    // Rig (bench traces/srcrange/container-c1.txt, Verify, A80J): the BT.2020 Verify packet
    // below with the colors re-coded for BT.2020 read like the P3 control (luminance within
    // 1.0%, xy within 0.0008).
    {
        const int P3 = CONTAINER_P3_D65, B2 = CONTAINER_BT2020, NONE = CONTAINER_NONE;
        // (x1) standard -> container, by the transport standard alone
        if ((int)STANDARD_UHDTV_P3 != (int)UHDTV || (int)STANDARD_UHDTV_BT2020 != (int)UHDTV2)
            Fail("T55 (x1) the header's standard numbers %d / %d are not UHDTV / UHDTV2 (%d / %d)",
                 (int)STANDARD_UHDTV_P3, (int)STANDARD_UHDTV_BT2020, (int)UHDTV, (int)UHDTV2);
        for (int s = -1; s <= (int)CC6 + 1; s++)
        {
            const int want = (s == (int)UHDTV) ? P3 : (s == (int)UHDTV2) ? B2 : NONE;
            if (ContainerForTransportStandard(s) != want)
                Fail("T55 (x1) transport standard %d -> container %d, want %d", s, ContainerForTransportStandard(s), want);
        }
        // through ContainerTransportReference, every standard but CUSTOM (constructing one
        // overwrites primariesRec601, MATH-007; T10 leaves it out for the same reason) and CC6
        // (unused); and with other whites (the white never enters the packet)
        struct Cs { ColorStandard std; int want; };
        const Cs cs[] = { { PALSECAM, NONE }, { SDTV, NONE }, { HDTV, NONE }, { HDTVa, NONE }, { HDTVb, NONE },
                          { sRGB, NONE }, { UHDTV, P3 }, { UHDTV2, B2 }, { UHDTV3, B2 }, { UHDTV4, B2 } };
        const WhiteTarget whites[3] = { D65, D50, D93 };
        for (int k = 0; k < (int)(sizeof(cs) / sizeof(cs[0])); k++)
            for (int w = 0; w < 3; w++)
            {
                CColorReference ref(cs[k].std, whites[w]);
                const int got = ContainerForTransportStandard(ContainerTransportReference(ref).m_standard);
                if (got != cs[k].want)
                    Fail("T55 (x1) reference %d, white %d: container %d, want %d", (int)cs[k].std, (int)whites[w], got, cs[k].want);
            }

        // (x2) the BT.2020 packet's YCbCr-to-RGB matrices, from Kr 0.2627, Kb 0.0593 (Kg 0.6780) at
        // 1/8192. Limited, with the device packet's gains (luma 4095/3504, chroma 4095/3584):
        //   luma 1.168664 x 8192 = 9573.70 -> 9574; 2(1 - Kr) x 4095/3584 = 1.684846 -> 13802.26 ->
        //   13802; 2Kb(1 - Kb)/Kg x 4095/3584 = 0.188015 -> 1540.22 -> -1540; 2Kr(1 - Kr)/Kg x
        //   4095/3584 = 0.652816 -> 5347.87 -> -5348; 2(1 - Kb) x 4095/3584 = 2.149647 -> 17609.90
        //   -> 17610. Full: 1 -> 8192; 1.4746 -> 12079.92 -> 12080; 0.164553 -> 1348.02 -> -1348;
        //   0.571353 -> 4680.53 -> -4681; 1.8814 -> 15412.43 -> 15412.
        // Offsets: limited 1/16, 1/2, 1/2; full 0, 1/2, 1/2 (2^-28 units), as in the P3 packets.
        // (x3) its RGB-to-LMS matrix at 1/16384: 7222, 8771, 390 / 2654, 12429, 1300 / 0, 422, 15961.
        static const int wantLim[9] = { 9574, 0, 13802, 9574, -1540, -5348, 9574, 17610, 0 };
        static const int wantFull[9] = { 8192, 0, 12080, 8192, -1348, -4681, 8192, 15412, 0 };
        static const unsigned int offLim[3] = { 0x01000000u, 0x08000000u, 0x08000000u };
        static const unsigned int offFull[3] = { 0u, 0x08000000u, 0x08000000u };
        static const int wantLms[9] = { 7222, 8771, 390, 2654, 12429, 1300, 0, 422, 15961 };
        const int modes[4] = { RUN_MODE_DEFAULT, RUN_MODE_PERCEPTUAL, RUN_MODE_ABSOLUTE, RUN_MODE_RELATIVE };
        for (int mi = 0; mi < 4; mi++)
            for (int full = 0; full < 2; full++)
            {
                unsigned char p3[PACKET_BYTES], b2[PACKET_BYTES];
                BuildMetadataPacket(modes[mi], p3, full != 0, P3);
                BuildMetadataPacket(modes[mi], b2, full != 0, B2);
                const int* wm = full ? wantFull : wantLim;
                const unsigned int* wo = full ? offFull : offLim;
                for (int k = 0; k < 9; k++)
                {
                    const int v = (short)((b2[7 + 2 * k] << 8) | b2[8 + 2 * k]);
                    if (v != wm[k])
                        Fail("T55 (x2) run mode %d, %s: BT.2020 YCbCr-to-RGB element %d = %d, want %d",
                             modes[mi], full ? "full" : "limited", k, v, wm[k]);
                    const int l = (short)((b2[37 + 2 * k] << 8) | b2[38 + 2 * k]);
                    if (l != wantLms[k])
                        Fail("T55 (x3) run mode %d, %s: BT.2020 RGB-to-LMS element %d = %d, want %d",
                             modes[mi], full ? "full" : "limited", k, l, wantLms[k]);
                }
                for (int k = 0; k < 3; k++)
                {
                    const unsigned int v = ((unsigned int)b2[25 + 4 * k] << 24) | ((unsigned int)b2[26 + 4 * k] << 16)
                                         | ((unsigned int)b2[27 + 4 * k] << 8) | b2[28 + 4 * k];
                    if (v != wo[k])
                        Fail("T55 (x2) run mode %d, %s: BT.2020 offset %d = %08X, want %08X",
                             modes[mi], full ? "full" : "limited", k, v, wo[k]);
                }
                // every other byte as in the P3-D65 packet of the same run mode and range: 0..6,
                // the offsets 25..36, 55..123
                int diffs = 0;
                for (int b = 0; b < 124; b++)
                    if ((b < 7 || (b >= 25 && b < 37) || b >= 55) && b2[b] != p3[b]) diffs++;
                if (diffs)
                    Fail("T55 (x2) run mode %d, %s: %d byte(s) outside the two matrices differ from the P3-D65 packet",
                         modes[mi], full ? "full" : "limited", diffs);
                const unsigned int crc = Crc32Mpeg2(b2, 124);
                const unsigned int tail = ((unsigned int)b2[124] << 24) | ((unsigned int)b2[125] << 16)
                                        | ((unsigned int)b2[126] << 8) | b2[127];
                if (crc != tail)
                    Fail("T55 (x2) run mode %d, %s: BT.2020 packet CRC %08X, trailer %08X", modes[mi], full ? "full" : "limited", crc, tail);
            }
        // (x3) the RGB-to-LMS matrix from first principles, as (d) does for P3: D65-normalized
        // Hunt-Pointer-Estevez x (BT.2020 RGB -> XYZ: primaries 0.708 0.292, 0.170 0.797, 0.131
        // 0.046, white D65 0.3127 0.3290). Every element rounds to the packet's integer, and the
        // packet's matrix is within 1e-3 of the derivation.
        {
            const double prim[3][2] = { { 0.708, 0.292 }, { 0.170, 0.797 }, { 0.131, 0.046 } };
            const double wx = 0.3127, wy = 0.3290;
            double Pm[3][3], Pinv[3][3];
            for (int k = 0; k < 3; k++)
            {
                Pm[0][k] = prim[k][0] / prim[k][1];
                Pm[1][k] = 1.0;
                Pm[2][k] = (1.0 - prim[k][0] - prim[k][1]) / prim[k][1];
            }
            const double W[3] = { wx / wy, 1.0, (1.0 - wx - wy) / wy };
            Detail::Invert3(Pm, Pinv);
            double S[3];
            for (int r = 0; r < 3; r++) S[r] = Pinv[r][0] * W[0] + Pinv[r][1] * W[1] + Pinv[r][2] * W[2];
            const double HPE[3][3] = { { 0.4002, 0.7076, -0.0808 }, { -0.2263, 1.1653, 0.0457 }, { 0.0, 0.0, 0.9182 } };
            double lms[3][3];
            RgbToLmsMatrix(lms, B2);
            double worst = 0.0;
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 3; k++)
                {
                    double v = 0.0;
                    for (int i = 0; i < 3; i++) v += HPE[r][i] * Pm[i][k] * S[k];
                    worst = fmax(worst, fabs(v - lms[r][k]));
                    const int rounded = (int)floor(v * 16384.0 + 0.5);
                    if (rounded != wantLms[r * 3 + k])
                        Fail("T55 (x3) HPE(D65) x BT.2020 element %d,%d = %.3f / 16384, rounds to %d, want %d",
                             r, k, v * 16384.0, rounded, wantLms[r * 3 + k]);
                }
            if (worst > 1e-3)
                Fail("T55 (x3) RGB-to-LMS is not HPE(D65) x BT.2020: worst element off by %.5f", worst);
            double m[3][3], off[3], inv[3][3];
            YccToRgbMatrix(m, off, B2);
            if (!Detail::Invert3(m, inv))
                Fail("T55 (x3) the BT.2020 YCbCr-to-RGB matrix is singular");
        }

        // (x4) the limited BT.2020 Verify packet, byte for byte the one the rig sent and the
        // device echoed (container-c1.txt, variant T, 2026-11-20 11:45; CRC B5FA74A5), and the
        // CRC-32/MPEG-2 of the three run modes' limited BT.2020 packets: B3B65D75 (0), B5FA74A5
        // (1), BF2E0ED5 (2). Only the Verify one went to the device; the other two are the
        // orchestrator's figures from the same construction (bench seveng_container.py), which
        // this code reproduces independently.
        {
            static const char* kBt2020VerifyHex =
                "000000006600002566000035ea2566f9fceb1c256644ca00000100000008000000"
                "080000001c36224301860a5e308d0514000001a63e59ffff00000000000000000c"
                "00010100000fff002a03000000060100000fff055500000004040fff0fff000000"
                "06ff0100000000000000000000000000000000000000000000b5fa74a5";
            unsigned char p[PACKET_BYTES];
            BuildMetadataPacket(RUN_MODE_ABSOLUTE, p, false, B2);
            std::vector<unsigned char> want = Hex(kBt2020VerifyHex);
            if (want.size() != 128 || memcmp(p, &want[0], 128) != 0)
                Fail("T55 (x4) the BT.2020 Verify packet differs from the rig's (container-c1.txt, variant T; %d bytes)", (int)want.size());
            const int rm[3] = { RUN_MODE_PERCEPTUAL, RUN_MODE_ABSOLUTE, RUN_MODE_RELATIVE };
            const unsigned int wantCrc[3] = { 0xB3B65D75u, 0xB5FA74A5u, 0xBF2E0ED5u };
            for (int k = 0; k < 3; k++)
            {
                BuildMetadataPacket(rm[k], p, false, B2);
                const unsigned int tail = ((unsigned int)p[124] << 24) | ((unsigned int)p[125] << 16)
                                        | ((unsigned int)p[126] << 8) | p[127];
                if (tail != wantCrc[k])
                    Fail("T55 (x4) limited BT.2020 packet, run mode %d: CRC %08X, want %08X", rm[k], tail, wantCrc[k]);
            }
        }

        // (x5) the limited encoder under the BT.2020 packet: the inverse of its matrix (the
        // integers above / 8192) plus the offsets, x 4096, rounded. The rig's "T red" patch,
        // R'G'B' 0.4743, 0.2376, 0 (container-c1.txt: frame bytes 5E 4E 09 / 9C 4E B9):
        //   Y 1257.29 -> 1257, Cb 1503.63 -> 1504, Cr 2506.52 -> 2507; 1257 = 78:9, 1504 = 94:0,
        //   2507 = 156:11 -> even (94, 78, 0x09), odd (156, 78, 0xB9 = 185).
        // Gray and black have no chroma and the same luma gain and offset as P3: black 256, 2048,
        // 2048; 0.5 gray 2008.37 -> 2008. Green 0.5: 1444.11, 1402.06, 1223.85 -> 1444, 1402, 1224.
        {
            struct Ev { const char* name; double rgb[3]; int y12[3]; unsigned char ev[3], od[3]; };
            static const Ev ev[] = {
                { "rig T red", { 0.4743, 0.2376, 0.0 }, { 1257, 1504, 2507 }, { 94, 78, 9 }, { 156, 78, 185 } },
                { "black",     { 0.0, 0.0, 0.0 },       {  256, 2048, 2048 }, { 128, 16, 0 }, { 128, 16, 0 } },
                { "gray 0.5",  { 0.5, 0.5, 0.5 },       { 2008, 2048, 2048 }, { 128, 125, 8 }, { 128, 125, 8 } },
                { "green 0.5", { 0.0, 0.5, 0.0 },       { 1444, 1402, 1224 }, { 87, 90, 0xA4 }, { 76, 90, 0x84 } } };
            for (int k = 0; k < (int)(sizeof(ev) / sizeof(ev[0])); k++)
            {
                int y[3];
                SignalToYcc12(ev[k].rgb, y, B2);
                if (y[0] != ev[k].y12[0] || y[1] != ev[k].y12[1] || y[2] != ev[k].y12[2])
                    Fail("T55 (x5) BT.2020 %s: Y/Cb/Cr %d/%d/%d, want %d/%d/%d", ev[k].name, y[0], y[1], y[2],
                         ev[k].y12[0], ev[k].y12[1], ev[k].y12[2]);
                unsigned char e[3], o[3];
                EncodePatch(ev[k].rgb, e, o, B2);
                if (memcmp(e, ev[k].ev, 3) != 0 || memcmp(o, ev[k].od, 3) != 0)
                    Fail("T55 (x5) BT.2020 %s: pixels (%d,%d,%d) (%d,%d,%d), want (%d,%d,%d) (%d,%d,%d)", ev[k].name,
                         e[0], e[1], e[2], o[0], o[1], o[2], ev[k].ev[0], ev[k].ev[1], ev[k].ev[2], ev[k].od[0], ev[k].od[1], ev[k].od[2]);
            }
        }

        // (x6) the full-range encoder with BT.2020's Kr, Kb (Cb' = (B' - Y') / 1.8814, Cr' =
        // (R' - Y') / 1.4746), hand-computed:
        //   8-bit gray 128: 2055.53 -> 2056, 2048, 2048 (no chroma: as for P3)
        //   8-bit red 128:  Y' = 0.2627 x 0.501961 = 0.131865 -> 539.99 -> 540; Cb 2048 - 539.99 /
        //                   1.8814 = 1760.99 -> 1761; Cr 2048 + 4095 x 0.370096 / 1.4746 = 3075.76
        //                   -> 3076 (pure red's Cr is R'/2 whatever Kr: as for P3)
        //   8-bit green 128: Y' = 0.6780 x 0.501961 -> 1393.65 -> 1394; Cb 1307.25 -> 1307; Cr
        //                   1102.90 -> 1103
        //   8-bit blue 255: Y 242.83 -> 243; Cb 4095.5 -> clamped 4095; Cr 1883.32 -> 1883
        //   10-bit red 512: 538.40 -> 538, 1761.83 -> 1762, 3072.75 -> 3073
        {
            struct Fr { const char* name; int code[3]; int bits; int y12[3]; };
            static const Fr f[] = {
                { "8-bit gray 128",  { 128, 128, 128 }, 8,  { 2056, 2048, 2048 } },
                { "8-bit red 128",   { 128,   0,   0 }, 8,  {  540, 1761, 3076 } },
                { "8-bit green 128", {   0, 128,   0 }, 8,  { 1394, 1307, 1103 } },
                { "8-bit blue 255",  {   0,   0, 255 }, 8,  {  243, 4095, 1883 } },
                { "10-bit red 512",  { 512,   0,   0 }, 10, {  538, 1762, 3073 } },
                { "8-bit black 0",   {   0,   0,   0 }, 8,  {    0, 2048, 2048 } } };
            for (int k = 0; k < (int)(sizeof(f) / sizeof(f[0])); k++)
            {
                int y[3];
                FullRangeCodeToYcc12(f[k].code, f[k].bits, y, B2);
                if (y[0] != f[k].y12[0] || y[1] != f[k].y12[1] || y[2] != f[k].y12[2])
                    Fail("T55 (x6) BT.2020 %s: Y/Cb/Cr %d/%d/%d, want %d/%d/%d", f[k].name, y[0], y[1], y[2],
                         f[k].y12[0], f[k].y12[1], f[k].y12[2]);
            }
            unsigned char e[3], o[3];
            const int green[3] = { 0, 128, 0 };		// Y 1394 = 87:2, Cb 1307 = 81:11, Cr 1103 = 68:15
            EncodeFullRangePatch(green, 8, e, o, B2);
            if (e[0] != 81 || e[1] != 87 || e[2] != 0xB2 || o[0] != 68 || o[1] != 87 || o[2] != 0xF2)
                Fail("T55 (x6) BT.2020 full-range green 128 pixels (%d,%d,0x%02X) (%d,%d,0x%02X), want (81,87,0xB2) (68,87,0xF2)",
                     e[0], e[1], e[2], o[0], o[1], o[2]);
        }

        // (x7) the P3-D65 bytes do not change: with the container given explicitly - and with
        // CONTAINER_NONE, which the header builds as P3-D65 - the packets are the device's (b)
        // and the rig's X2 (s), and the two encoders give the same pixels as the default
        // argument (which (b), (e), (s) pin to the device's and the rig's bytes) over a grid of
        // 11^3 signals and 9^3 codes. The BT.2020 encoder differs on chromatic ones (it is used).
        {
            const char* hexes[4] = { kDefaultHex, kMode0Hex, kAbsoluteHex, kRelativeHex };
            for (int k = 0; k < 4; k++)
            {
                std::vector<unsigned char> want = Hex(hexes[k]);
                unsigned char p[PACKET_BYTES], q[PACKET_BYTES];
                BuildMetadataPacket(modes[k], p, false, P3);
                BuildMetadataPacket(modes[k], q, false, NONE);
                if (want.size() != 128 || memcmp(p, &want[0], 128) != 0 || memcmp(q, &want[0], 128) != 0)
                    Fail("T55 (x7) run mode %d: the P3-D65 packet with the container given is not the device's", modes[k]);
            }
            static const char* kFullX2Hex =
                "000000006600002000000032652000fa01f10520003b61000000000000080000"
                "000800000016d525e603450a082fe00619000002a73d59ffff00000000000000"
                "000c00010100000fff002a03000000060100000fff055500000004040fff0fff"
                "00000006ff01000000000000000000000000000000000000000000008f9ed18f";
            std::vector<unsigned char> x2 = Hex(kFullX2Hex);
            unsigned char p[PACKET_BYTES];
            BuildMetadataPacket(RUN_MODE_ABSOLUTE, p, true, P3);
            if (x2.size() != 128 || memcmp(p, &x2[0], 128) != 0)
                Fail("T55 (x7) the full-range P3-D65 Verify packet with the container given is not the rig's X2");
            int diff = 0, differs2020 = 0;
            for (int r = 0; r <= 10; r++)
                for (int g = 0; g <= 10; g++)
                    for (int b = 0; b <= 10; b++)
                    {
                        const double rgb[3] = { r / 10.0, g / 10.0, b / 10.0 };
                        unsigned char e1[3], o1[3], e2[3], o2[3], e3[3], o3[3];
                        EncodePatch(rgb, e1, o1);
                        EncodePatch(rgb, e2, o2, P3);
                        EncodePatch(rgb, e3, o3, B2);
                        if (memcmp(e1, e2, 3) || memcmp(o1, o2, 3)) diff++;
                        if (memcmp(e1, e3, 3) || memcmp(o1, o3, 3)) differs2020++;
                    }
            for (int r = 0; r <= 8; r++)
                for (int g = 0; g <= 8; g++)
                    for (int b = 0; b <= 8; b++)
                    {
                        const int code[3] = { r * 32 - (r == 8), g * 32 - (g == 8), b * 32 - (b == 8) };
                        unsigned char e1[3], o1[3], e2[3], o2[3];
                        EncodeFullRangePatch(code, 8, e1, o1);
                        EncodeFullRangePatch(code, 8, e2, o2, P3);
                        if (memcmp(e1, e2, 3) || memcmp(o1, o2, 3)) diff++;
                    }
            if (diff)
                Fail("T55 (x7) %d P3-D65 patches differ between the default and the explicit container", diff);
            if (differs2020 < 1000)
                Fail("T55 (x7) only %d of 1331 signals encode differently under BT.2020", differs2020);
        }
    }

    // (y) the patch-window pattern select sent after every SEVEN-G Dolby Vision patch: the
    // 12 bytes the rig sent (2026-11-20, bench traces/srcrange/pattern-s4.txt), and its
    // acknowledgment read out of the reply the device gave, a status frame behind it
    {
        const std::vector<unsigned char> want = Hex("AA0000070000006200" "1A00D3");
        unsigned char got[PATTERN_SELECT_FRAME_BYTES + 4];
        memset(got, 0xEE, sizeof(got));
        const int n = MurideoPatchWindowSelectFrame(got);
        if (want.size() != 12 || n != 12 || memcmp(got, &want[0], 12) != 0)
            Fail("T55 (y) the 0x0062 1A 00 frame: %d bytes %02X %02X .. %02X %02X %02X, want the rig's AA 00 00 07 00 00 00 62 00 1A 00 D3",
                 n, got[0], got[3], got[7], got[9], got[11]);
        if (PATTERN_SELECT_KEYWORD != 0x0062 || kPatchWindowPattern[0] != 26 || kPatchWindowPattern[1] != 0)
            Fail("T55 (y) the pattern select is not keyword 0x0062 with pattern 26, second byte 0");
        const std::vector<unsigned char> reply = Hex("AB00000800000" "0FFFF620000ED" "AB000007000000" "62801A0052");
        if (reply.size() != 25 || MurideoFindAck(&reply[0], (int)reply.size(), PATTERN_SELECT_KEYWORD) != 0)
            Fail("T55 (y) the rig's 0x0062 acknowledgment not read as status 0");
        if (MurideoFindAck(&reply[0], (int)reply.size(), 0x007C) != -1)
            Fail("T55 (y) the 0x0062 acknowledgment taken for a 0x007C one");
    }

    // (z) the Dolby Vision black at the end of a run (DvEndBlackStep; Kyle, 2026-12-09): a
    // black that did not go out gets one reopen and one more black on serial, and is then
    // reported (Release's PostEndBlackNotSent), as the normal Murideo and DVDO run-end blacks
    // are. One that went out - acknowledged, refused or not acknowledged - is done at once.
    // The network transport has no handle to replace: reported at once, as on the normal path.
    {
        const int DONE = DV_END_BLACK_DONE, RETRY = DV_END_BLACK_RETRY, NOTSENT = DV_END_BLACK_NOT_SENT;
        struct Eb { int attempt; bool wentOut, canReopen; int want; };
        const Eb eb[] = {
            { 0, true,  true,  DONE    },   // the first black went out (serial)
            { 0, true,  false, DONE    },   // ... (network)
            { 0, false, true,  RETRY   },   // not sent or not reachable, serial: reopen once
            { 1, true,  true,  DONE    },   // the black after the reopen went out
            { 1, false, true,  NOTSENT },   // nor after the reopen: reported
            { 0, false, false, NOTSENT },   // network: no handle to replace, reported at once
            { 1, false, false, NOTSENT },
            { 2, false, true,  NOTSENT },   // never a second reopen
        };
        for (int k = 0; k < (int)(sizeof(eb) / sizeof(eb[0])); k++)
        {
            const int got = DvEndBlackStep(eb[k].attempt, eb[k].wentOut, eb[k].canReopen);
            if (got != eb[k].want)
                Fail("T55 (z) row %d (attempt %d, went out %d, can reopen %d): step %d, want %d",
                     k, eb[k].attempt, (int)eb[k].wentOut, (int)eb[k].canReopen, got, eb[k].want);
        }
        if (DONE == RETRY || RETRY == NOTSENT || DONE == NOTSENT)
            Fail("T55 (z) the end-black steps are not distinct");
    }
}

//////////////////////////////////////////////////////////////////////////
// T58: the black-override swap's restore (libHCFR/BlackOverrideRule.h).
// Pure assertions, no golden file. CMainView::InitGrid swaps the override
// into the 0% slots and keeps the document's black; unticking (and a save)
// writes it back. A capture taken before its series held data must not be
// written back over a series a sweep has filled since (it blanked the 0% slot
// and collapsed the gray-scale analysis); every other capture comes back.
//   (a) CapturePredatesData: all four input pairs, exact;
//   (b) RestoresCapture: all four input pairs, exact;
//   (c) the composed scenarios, each named after what the user did.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/BlackOverrideRule.h"

namespace T58Swap
{
    // (captured slot holds a reading, series held a reading at capture, series holds one now)
    static bool Restores(bool capturedHolds, bool seriesThen, bool seriesNow)
    {
        return BlackOverrideRule::RestoresCapture(
            BlackOverrideRule::CapturePredatesData(capturedHolds, seriesThen), seriesNow);
    }

    static void CheckPredates()
    {
        struct { bool captured, series, expect; } rows[] = {
            { false, false, true  },    // empty slot, empty series: before any data
            { false, true,  false },    // empty 0% of a measured series (a failed black)
            { true,  false, false },    // a black reading, nothing else measured
            { true,  true,  false },    // a measured series with its black
        };
        for (auto & r : rows)
        {
            bool got = BlackOverrideRule::CapturePredatesData(r.captured, r.series);
            if (got != r.expect)
                Fail("T58(a) CapturePredatesData(captured=%d, series=%d) = %d, expected %d",
                     r.captured, r.series, got, r.expect);
        }
    }

    static void CheckRestores()
    {
        struct { bool predates, seriesNow, expect; } rows[] = {
            { false, false, true  },
            { false, true,  true  },
            { true,  false, true  },    // still nothing measured: the empty slot comes back
            { true,  true,  false },    // a sweep filled the series since: keep the slot
        };
        for (auto & r : rows)
        {
            bool got = BlackOverrideRule::RestoresCapture(r.predates, r.seriesNow);
            if (got != r.expect)
                Fail("T58(b) RestoresCapture(predates=%d, seriesNow=%d) = %d, expected %d",
                     r.predates, r.seriesNow, got, r.expect);
        }
    }

    static void CheckScenarios()
    {
        struct { const char * what; bool captured, then, now, expect; } rows[] = {
            // P1b: new document, override on, gray scale swept, override unticked:
            // the empty capture must not blank the swept series' 0%.
            { "sweep under the override, then untick", false, false, true,  false },
            // P2b/P4a: a measured black, override ticked, saved: the reading goes back.
            { "measured black, tick, save",            true,  true,  true,  true  },
            // the same after the series was deleted while swapped
            { "measured black, series deleted",        true,  true,  false, true  },
            // override ticked and unticked on a document nothing was measured in
            { "empty document, tick, untick",          false, false, false, true  },
            // a series whose black failed (empty 0%) stays empty
            { "failed black, tick, untick",            false, true,  true,  true  },
            // a near-black series never swept while the gray scale was (P1a's nb[0])
            { "unswept series, other series swept",    false, false, false, true  },
            // a second window opened under the swap captured the override value
            { "second view's capture",                 true,  true,  true,  true  },
        };
        for (auto & r : rows)
        {
            bool got = Restores(r.captured, r.then, r.now);
            if (got != r.expect)
                Fail("T58(c) %s: restores=%d, expected %d", r.what, got, r.expect);
        }
    }
}

static void RunT58()
{
    printf("T58 black-override swap restore...\n");
    T58Swap::CheckPredates();
    T58Swap::CheckRestores();
    T58Swap::CheckScenarios();
}

// T59 - patch-list row labels (libHCFR/PatchLabel.h). Pure assertions, no
// golden files. Every expectation is stated exactly: kind, color, black and
// white flags compare equal; level and desaturation are compared to the value
// written out here within 1e-12 (they are a few double operations away from
// the stated fraction, never an approximation of it).
namespace T59Label
{
    static const double kTol = 1e-12;

    static const char* KindName(int k)
    {
        switch (k)
        {
            case PATCH_KIND_UNLABELED:  return "unlabeled";
            case PATCH_KIND_OTHER:      return "other";
            case PATCH_KIND_GRAY:       return "gray";
            case PATCH_KIND_PRIMARY:    return "primary";
            case PATCH_KIND_SECONDARY:  return "secondary";
            case PATCH_KIND_SATURATION: return "saturation";
        }
        return "?";
    }

    static bool Same(const PatchLabel& a, const PatchLabel& b)
    {
        return a.kind == b.kind && a.color == b.color && a.level == b.level
            && a.desaturation == b.desaturation && a.isBlack == b.isBlack && a.isWhite == b.isWhite;
    }

    static void Expect(const char* what, int r, int g, int b, int bits, int range,
                       int kind, int color, double level, double desat, bool isBlack, bool isWhite)
    {
        PatchLabel l = ClassifyPatch(r, g, b, bits, range);
        if (l.kind != kind || l.color != color || l.isBlack != isBlack || l.isWhite != isWhite
            || fabs(l.level - level) > kTol || fabs(l.desaturation - desat) > kTol)
            Fail("T59 %s (%d,%d,%d) %d-bit range %d: got %s color %d level %.15g desat %.15g black %d white %d;"
                 " expected %s color %d level %.15g desat %.15g black %d white %d",
                 what, r, g, b, bits, range,
                 KindName(l.kind), l.color, l.level, l.desaturation, (int)l.isBlack, (int)l.isWhite,
                 KindName(kind), color, level, desat, (int)isBlack, (int)isWhite);
    }

    static void Gray(const char* w, int c, int bits, int range, double level, bool blk, bool wht)
    { Expect(w, c, c, c, bits, range, PATCH_KIND_GRAY, PATCH_COLOR_NONE, level, 0.0, blk, wht); }
    static void Prim(const char* w, int r, int g, int b, int bits, int range, int color, double level)
    { Expect(w, r, g, b, bits, range, PATCH_KIND_PRIMARY, color, level, 0.0, false, false); }
    static void Sec(const char* w, int r, int g, int b, int bits, int range, int color, double level)
    { Expect(w, r, g, b, bits, range, PATCH_KIND_SECONDARY, color, level, 0.0, false, false); }
    static void Sat(const char* w, int r, int g, int b, int bits, int range, int color, double level, double desat)
    { Expect(w, r, g, b, bits, range, PATCH_KIND_SATURATION, color, level, desat, false, false); }
    static void Other(const char* w, int r, int g, int b, int bits, int range)
    { Expect(w, r, g, b, bits, range, PATCH_KIND_OTHER, PATCH_COLOR_NONE, 0.0, 0.0, false, false); }

    // 8-bit full: black 0, white 255, level = code * 100 / 255.
    static void CheckFull8()
    {
        const int F = CSV_RANGE_FULL;
        Gray("full8 black", 0, 8, F, 0.0, true, false);
        Gray("full8 white", 255, 8, F, 100.0, false, true);
        Gray("full8 mid gray", 128, 8, F, 12800.0 / 255.0, false, false);
        Prim("full8 red 100", 255, 0, 0, 8, F, PATCH_COLOR_RED, 100.0);
        Prim("full8 green 100", 0, 255, 0, 8, F, PATCH_COLOR_GREEN, 100.0);
        Prim("full8 blue 100", 0, 0, 255, 8, F, PATCH_COLOR_BLUE, 100.0);
        Prim("full8 red 191", 191, 0, 0, 8, F, PATCH_COLOR_RED, 19100.0 / 255.0);
        Prim("full8 green 191", 0, 191, 0, 8, F, PATCH_COLOR_GREEN, 19100.0 / 255.0);
        Prim("full8 blue 191", 0, 0, 191, 8, F, PATCH_COLOR_BLUE, 19100.0 / 255.0);
        Sec("full8 yellow 100", 255, 255, 0, 8, F, PATCH_COLOR_YELLOW, 100.0);
        Sec("full8 cyan 100", 0, 255, 255, 8, F, PATCH_COLOR_CYAN, 100.0);
        Sec("full8 magenta 100", 255, 0, 255, 8, F, PATCH_COLOR_MAGENTA, 100.0);
        Sec("full8 yellow 191", 191, 191, 0, 8, F, PATCH_COLOR_YELLOW, 19100.0 / 255.0);
        Sec("full8 cyan 191", 0, 191, 191, 8, F, PATCH_COLOR_CYAN, 19100.0 / 255.0);
        Sec("full8 magenta 191", 191, 0, 191, 8, F, PATCH_COLOR_MAGENTA, 19100.0 / 255.0);
        // The six saturation lines at 100%: desaturation = 128 / 255.
        Sat("full8 red sat", 255, 128, 128, 8, F, PATCH_COLOR_RED, 100.0, 128.0 / 255.0);
        Sat("full8 green sat", 128, 255, 128, 8, F, PATCH_COLOR_GREEN, 100.0, 128.0 / 255.0);
        Sat("full8 blue sat", 128, 128, 255, 8, F, PATCH_COLOR_BLUE, 100.0, 128.0 / 255.0);
        Sat("full8 yellow sat", 255, 255, 128, 8, F, PATCH_COLOR_YELLOW, 100.0, 128.0 / 255.0);
        Sat("full8 cyan sat", 128, 255, 255, 8, F, PATCH_COLOR_CYAN, 100.0, 128.0 / 255.0);
        Sat("full8 magenta sat", 255, 128, 255, 8, F, PATCH_COLOR_MAGENTA, 100.0, 128.0 / 255.0);
        // And at a lower level: upper 191, lower 64, desaturation = 64 / 191.
        Sat("full8 red sat 191", 191, 64, 64, 8, F, PATCH_COLOR_RED, 19100.0 / 255.0, 64.0 / 191.0);
        Sat("full8 cyan sat 191", 64, 191, 191, 8, F, PATCH_COLOR_CYAN, 19100.0 / 255.0, 64.0 / 191.0);
        // Near misses: one code off from equal leaves three different codes.
        Other("full8 gray near miss", 128, 129, 127, 8, F);
        Other("full8 red near miss", 255, 1, 0, 8, F);
        Other("full8 yellow near miss", 255, 254, 0, 8, F);
        Other("full8 red sat near miss", 255, 128, 129, 8, F);
        Other("full8 magenta sat near miss", 255, 128, 254, 8, F);
        Other("full8 cube point", 51, 102, 204, 8, F);
        // One channel of a gray one code off is NOT other: the two upper
        // channels are equal and the third is above black, which is the
        // secondary's line toward white (desaturation 127 / 128).
        Sat("full8 gray one low", 128, 128, 127, 8, F, PATCH_COLOR_YELLOW, 12800.0 / 255.0, 127.0 / 128.0);
        // ...and one code high is on the primary's line (desaturation 128 / 129).
        Sat("full8 gray one high", 128, 129, 128, 8, F, PATCH_COLOR_GREEN, 12900.0 / 255.0, 128.0 / 129.0);
    }

    // 8-bit legal: black 16, white 235, level = (code - 16) * 100 / 219,
    // codes clamped to 16..235 before they are classified.
    static void CheckLegal8()
    {
        const int L = CSV_RANGE_LEGAL;
        Gray("legal8 black", 16, 8, L, 0.0, true, false);
        Gray("legal8 white", 235, 8, L, 100.0, false, true);
        Gray("legal8 mid gray", 126, 8, L, 11000.0 / 219.0, false, false);
        Gray("legal8 code 0 is black", 0, 8, L, 0.0, true, false);
        Gray("legal8 code 255 is white", 255, 8, L, 100.0, false, true);
        Prim("legal8 red 100", 235, 16, 16, 8, L, PATCH_COLOR_RED, 100.0);
        Prim("legal8 green 100", 16, 235, 16, 8, L, PATCH_COLOR_GREEN, 100.0);
        Prim("legal8 blue 100", 16, 16, 235, 8, L, PATCH_COLOR_BLUE, 100.0);
        Prim("legal8 red with sub-black zeros", 235, 0, 0, 8, L, PATCH_COLOR_RED, 100.0);
        Prim("legal8 red 180", 180, 16, 16, 8, L, PATCH_COLOR_RED, 16400.0 / 219.0);
        Sec("legal8 yellow 100", 235, 235, 16, 8, L, PATCH_COLOR_YELLOW, 100.0);
        Sec("legal8 cyan 180", 16, 180, 180, 8, L, PATCH_COLOR_CYAN, 16400.0 / 219.0);
        Sec("legal8 magenta 100", 235, 16, 235, 8, L, PATCH_COLOR_MAGENTA, 100.0);
        Sat("legal8 red sat", 235, 126, 126, 8, L, PATCH_COLOR_RED, 100.0, 110.0 / 219.0);
        Sat("legal8 green sat", 126, 235, 126, 8, L, PATCH_COLOR_GREEN, 100.0, 110.0 / 219.0);
        Sat("legal8 blue sat", 126, 126, 235, 8, L, PATCH_COLOR_BLUE, 100.0, 110.0 / 219.0);
        Sat("legal8 yellow sat", 235, 235, 126, 8, L, PATCH_COLOR_YELLOW, 100.0, 110.0 / 219.0);
        Sat("legal8 cyan sat", 126, 235, 235, 8, L, PATCH_COLOR_CYAN, 100.0, 110.0 / 219.0);
        Sat("legal8 magenta sat", 235, 126, 235, 8, L, PATCH_COLOR_MAGENTA, 100.0, 110.0 / 219.0);
        Sat("legal8 blue sat 180", 71, 71, 180, 8, L, PATCH_COLOR_BLUE, 16400.0 / 219.0, 55.0 / 164.0);
        Other("legal8 gray near miss", 126, 127, 125, 8, L);
        Other("legal8 green near miss", 17, 235, 16, 8, L);
        Other("legal8 cyan near miss", 16, 235, 234, 8, L);
        // Super-white is clamped: (240, 126, 126) drives (235, 126, 126).
        Sat("legal8 clamped red sat", 240, 126, 126, 8, L, PATCH_COLOR_RED, 100.0, 110.0 / 219.0);
    }

    // No header: the loader's legacy default, legal-range codes clamped,
    // 8-bit unless a BITDEPTH header said 10. Same labels as LEGAL, bit for bit.
    static void CheckNone()
    {
        const int codes[][3] = { {16,16,16}, {235,235,235}, {126,126,126}, {0,0,0}, {255,255,255},
                                 {235,16,16}, {16,235,235}, {235,126,126}, {126,127,125}, {240,4,4} };
        for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++)
        {
            PatchLabel n = ClassifyPatch(codes[i][0], codes[i][1], codes[i][2], 8, CSV_RANGE_NONE);
            PatchLabel l = ClassifyPatch(codes[i][0], codes[i][1], codes[i][2], 8, CSV_RANGE_LEGAL);
            if (!Same(n, l))
                Fail("T59 none8 (%d,%d,%d): NONE gives %s level %.15g, LEGAL gives %s level %.15g",
                     codes[i][0], codes[i][1], codes[i][2], KindName(n.kind), n.level, KindName(l.kind), l.level);
        }
        Gray("none10 mid gray", 502, 10, CSV_RANGE_NONE, 50.0, false, false);
        Prim("none10 red", 940, 64, 64, 10, CSV_RANGE_NONE, PATCH_COLOR_RED, 100.0);
    }

    // 10-bit full: black 0, white 1023, level = code * 100 / 1023.
    static void CheckFull10()
    {
        const int F = CSV_RANGE_FULL;
        Gray("full10 black", 0, 10, F, 0.0, true, false);
        Gray("full10 white", 1023, 10, F, 100.0, false, true);
        Gray("full10 mid gray", 512, 10, F, 51200.0 / 1023.0, false, false);
        Prim("full10 red 100", 1023, 0, 0, 10, F, PATCH_COLOR_RED, 100.0);
        Prim("full10 blue 767", 0, 0, 767, 10, F, PATCH_COLOR_BLUE, 76700.0 / 1023.0);
        Sec("full10 magenta 100", 1023, 0, 1023, 10, F, PATCH_COLOR_MAGENTA, 100.0);
        Sec("full10 yellow 767", 767, 767, 0, 10, F, PATCH_COLOR_YELLOW, 76700.0 / 1023.0);
        Sat("full10 green sat", 512, 1023, 512, 10, F, PATCH_COLOR_GREEN, 100.0, 512.0 / 1023.0);
        Sat("full10 yellow sat", 1023, 1023, 512, 10, F, PATCH_COLOR_YELLOW, 100.0, 512.0 / 1023.0);
        Other("full10 gray near miss", 512, 511, 513, 10, F);
        Other("full10 blue near miss", 1, 0, 1023, 10, F);
        // 10-bit codes 255 are not white.
        Gray("full10 code 255", 255, 10, F, 25500.0 / 1023.0, false, false);
    }

    // 10-bit legal: black 64, white 940, level = (code - 64) * 100 / 876.
    static void CheckLegal10()
    {
        const int L = CSV_RANGE_LEGAL;
        Gray("legal10 black", 64, 10, L, 0.0, true, false);
        Gray("legal10 white", 940, 10, L, 100.0, false, true);
        Gray("legal10 mid gray", 502, 10, L, 50.0, false, false);
        Gray("legal10 code 0 is black", 0, 10, L, 0.0, true, false);
        Gray("legal10 code 1023 is white", 1023, 10, L, 100.0, false, true);
        Prim("legal10 red 100", 940, 64, 64, 10, L, PATCH_COLOR_RED, 100.0);
        Prim("legal10 green 50", 64, 502, 64, 10, L, PATCH_COLOR_GREEN, 50.0);
        Sec("legal10 cyan 100", 64, 940, 940, 10, L, PATCH_COLOR_CYAN, 100.0);
        Sec("legal10 yellow 50", 502, 502, 64, 10, L, PATCH_COLOR_YELLOW, 50.0);
        Sat("legal10 magenta sat", 940, 502, 940, 10, L, PATCH_COLOR_MAGENTA, 100.0, 0.5);
        Sat("legal10 red sat", 940, 502, 502, 10, L, PATCH_COLOR_RED, 100.0, 0.5);
        Sat("legal10 blue sat 50", 283, 283, 502, 10, L, PATCH_COLOR_BLUE, 50.0, 0.5);
        Other("legal10 gray near miss", 502, 503, 501, 10, L);
        Other("legal10 red near miss", 940, 65, 64, 10, L);
        // 8-bit black code 16 under a 10-bit legal list is below black: clamped.
        Gray("legal10 code 16 is black", 16, 10, L, 0.0, true, false);
    }

    // Extended: codes as written, below black and above white keep their kind.
    static void CheckExtended()
    {
        const int E = CSV_RANGE_EXTENDED;
        Gray("ext8 black", 16, 8, E, 0.0, true, false);
        Gray("ext8 white", 235, 8, E, 100.0, false, true);
        Gray("ext8 below black", 4, 8, E, -1200.0 / 219.0, false, false);
        Gray("ext8 code 0", 0, 8, E, -1600.0 / 219.0, false, false);
        Gray("ext8 super-white", 250, 8, E, 23400.0 / 219.0, false, false);
        Prim("ext8 red super-white", 250, 16, 16, 8, E, PATCH_COLOR_RED, 23400.0 / 219.0);
        Prim("ext8 red below black", 4, 16, 16, 8, E, PATCH_COLOR_RED, -1200.0 / 219.0);
        Sec("ext8 cyan below black", 16, 4, 4, 8, E, PATCH_COLOR_CYAN, -1200.0 / 219.0);
        Sec("ext8 magenta super-white", 250, 16, 250, 8, E, PATCH_COLOR_MAGENTA, 23400.0 / 219.0);
        Sat("ext8 red sat super-white", 250, 126, 126, 8, E, PATCH_COLOR_RED, 23400.0 / 219.0, 110.0 / 234.0);
        Sat("ext8 yellow sat", 235, 235, 126, 8, E, PATCH_COLOR_YELLOW, 100.0, 110.0 / 219.0);
        // A lower channel below black is off every saturation line.
        Other("ext8 red, others below black", 200, 4, 4, 8, E);
        Other("ext8 cyan pair, red below black", 4, 200, 200, 8, E);
        Other("ext8 gray near miss", 4, 5, 3, 8, E);
        Gray("ext10 black", 64, 10, E, 0.0, true, false);
        Gray("ext10 code 0", 0, 10, E, -6400.0 / 876.0, false, false);
        Prim("ext10 red super-white", 1019, 64, 64, 10, E, PATCH_COLOR_RED, 95500.0 / 876.0);
        Sat("ext10 green sat", 502, 940, 502, 10, E, PATCH_COLOR_GREEN, 100.0, 0.5);
    }

    static void CheckBadDepth()
    {
        PatchLabel l = ClassifyPatch(128, 128, 128, 12, CSV_RANGE_FULL);
        if (l.kind != PATCH_KIND_UNLABELED || l.color != PATCH_COLOR_NONE)
            Fail("T59 12-bit: got %s color %d, expected unlabeled color -1", KindName(l.kind), l.color);
        PatchLabel d;
        if (d.kind != PATCH_KIND_UNLABELED || d.color != PATCH_COLOR_NONE || d.level != 0.0
            || d.desaturation != 0.0 || d.isBlack || d.isWhite)
            Fail("T59 default PatchLabel is not unlabeled/none/0/0/false/false");
    }

    // A mixed list (gray ramp, primaries, secondaries, saturation steps, cube
    // points) labeled in order and again shuffled by a fixed permutation: every
    // row gets the same label wherever it stands.
    static void CheckShuffled()
    {
        const int codes[][3] = {
            {16,16,16}, {235,235,235}, {126,126,126}, {60,60,60}, {180,180,180},
            {235,16,16}, {16,235,16}, {16,16,235}, {180,16,16},
            {235,235,16}, {16,235,235}, {235,16,235}, {180,180,16},
            {235,126,126}, {126,235,126}, {126,126,235}, {235,235,126}, {126,235,235}, {235,126,235},
            {60,120,180}, {16,126,235}, {235,126,16}, {126,127,125} };
        const int n = (int)(sizeof(codes) / sizeof(codes[0]));
        std::vector<CsvPatchRow> ordered(n);
        for (int i = 0; i < n; i++)
        {
            ordered[i].patch = i;
            ordered[i].r = codes[i][0];
            ordered[i].g = codes[i][1];
            ordered[i].b = codes[i][2];
        }
        std::vector<CsvPatchRow> shuffled(ordered);
        // Fisher-Yates with a fixed LCG seed: deterministic, not order-preserving.
        unsigned int seed = 20261121u;
        for (int i = n - 1; i > 0; i--)
        {
            seed = seed * 1664525u + 1013904223u;
            int j = (int)(seed % (unsigned int)(i + 1));
            if (j != i)	// no self-swap: it self-move-assigns the name
                std::swap(shuffled[i], shuffled[j]);
        }
        int moved = 0;
        for (int i = 0; i < n; i++)
            if (shuffled[i].patch != i)
                moved++;
        if (moved < n / 2)
            Fail("T59 shuffle moved only %d of %d rows", moved, n);
        LabelPatchRows(ordered, 8, CSV_RANGE_LEGAL);
        LabelPatchRows(shuffled, 8, CSV_RANGE_LEGAL);
        int counts[5] = { 0, 0, 0, 0, 0 };
        for (int i = 0; i < n; i++)
        {
            const CsvPatchRow& s = shuffled[i];
            const CsvPatchRow& o = ordered[s.patch];
            if (!Same(s.label, o.label))
                Fail("T59 shuffled row %d (patch %d): %s level %.15g, in order %s level %.15g",
                     i, s.patch, KindName(s.label.kind), s.label.level, KindName(o.label.kind), o.label.level);
            if (o.label.kind >= 0 && o.label.kind < 5)
                counts[o.label.kind]++;
        }
        // other, gray, primary, secondary, saturation
        if (counts[0] != 4 || counts[1] != 5 || counts[2] != 4 || counts[3] != 4 || counts[4] != 6)
            Fail("T59 mixed list counts other/gray/primary/secondary/sat = %d/%d/%d/%d/%d, expected 4/5/4/4/6",
                 counts[0], counts[1], counts[2], counts[3], counts[4]);
    }

    // A reading carries the label in memory only: the stored bytes are the
    // same with or without it, a loaded reading has none, and RelabelReading
    // recomputes it from the stored stimulus and provenance.
    static void CheckReading()
    {
        const int bits = 10, range = CSV_RANGE_LEGAL;
        const int r = 940, g = 502, b = 502;	// red saturation step, desaturation 0.5
        CColor c(0.4, 0.3, 0.2);
        c.SetStimulusValue(ColorRGBDisplay(CsvCodeToPercent(r, bits, range),
                                           CsvCodeToPercent(g, bits, range),
                                           CsvCodeToPercent(b, bits, range)));
        CColorProvenance prov;
        prov.patchNumber = 7;
        prov.srcBits = bits;
        prov.srcRange = range;
        c.SetProvenance(prov);
        T19Ext::Bytes plain = T19Ext::Store(c);

        PatchLabel want = ClassifyPatch(r, g, b, bits, range);
        if (want.kind != PATCH_KIND_SATURATION || want.color != PATCH_COLOR_RED)
            Fail("T59 reading: row is %s color %d, expected saturation red", KindName(want.kind), want.color);
        PatchLabel got = PatchLabelFromReading(c);
        if (!Same(got, want))
            Fail("T59 reading: from stimulus %s level %.15g, from codes %s level %.15g",
                 KindName(got.kind), got.level, KindName(want.kind), want.level);

        RelabelReading(c);
        if (!Same(c.GetProvenance().label, want))
            Fail("T59 RelabelReading did not set the label");
        CColor copy(c);
        if (!Same(copy.GetProvenance().label, want))
            Fail("T59 a copied reading lost its label");
        T19Ext::Bytes labeled = T19Ext::Store(c);
        if (labeled != plain)
            Fail("T59 the label changed the stored reading (%u bytes vs %u)",
                 (unsigned)labeled.size(), (unsigned)plain.size());

        CColor back;
        CException* e = T19Ext::Load(labeled, &back, 1);
        if (e)
        {
            e->Delete();
            Fail("T59 reading did not load back");
            return;
        }
        if (back.GetProvenance().label.kind != PATCH_KIND_UNLABELED)
            Fail("T59 a loaded reading has label %s, expected unlabeled", KindName(back.GetProvenance().label.kind));
        RelabelReading(back);
        if (!Same(back.GetProvenance().label, want))
            Fail("T59 RelabelReading after load: %s level %.15g", KindName(back.GetProvenance().label.kind),
                 back.GetProvenance().label.level);

        // No provenance or no stimulus: unlabeled, and RelabelReading adds nothing.
        CColor bare(0.4, 0.3, 0.2);
        if (PatchLabelFromReading(bare).kind != PATCH_KIND_UNLABELED)
            Fail("T59 a reading without provenance got a label");
        RelabelReading(bare);
        if (bare.HasProvenance())
            Fail("T59 RelabelReading gave a bare reading provenance");
        CColor noStim(0.4, 0.3, 0.2);
        noStim.SetProvenance(prov);
        if (PatchLabelFromReading(noStim).kind != PATCH_KIND_UNLABELED)
            Fail("T59 a reading without a stimulus got a label");
    }
}

static void RunT59()
{
    printf("T59 patch-list row labels...\n");
    T59Label::CheckFull8();
    T59Label::CheckLegal8();
    T59Label::CheckNone();
    T59Label::CheckFull10();
    T59Label::CheckLegal10();
    T59Label::CheckExtended();
    T59Label::CheckBadDepth();
    T59Label::CheckShuffled();
    T59Label::CheckReading();
}

// ---------------------------------------------------------------------------
// T60: the gray graph ramp (libHCFR GrayRamp.h). Pure assertions, no golden
// files. Every value comes from integer codes or binary-exact synthetic
// readings, so every comparison is exact (==).
// ---------------------------------------------------------------------------
#include "../../libHCFR/GrayRamp.h"

namespace T60Ramp
{
    static CsvPatchRow Row(int r, int g, int b, int bits, int range, int role = -1)
    {
        CsvPatchRow row;
        row.patch = r * 1000000 + g * 1000 + b;
        row.r = r; row.g = g; row.b = b;
        row.role = role;
        row.label = ClassifyPatch(r, g, b, bits, range);
        return row;
    }
    static CsvPatchRow Gray(int code, int bits, int range, int role = -1)
    { return Row(code, code, code, bits, range, role); }

    // A reading of a gray of `code`, its stimulus the code's percent.
    static CColor Reading(double X, double Y, double Z, int code, int bits, int range)
    {
        CColor c(X, Y, Z);
        const double s = CsvCodeToPercent(code, bits, range);
        c.SetStimulusValue(ColorRGBDisplay(s, s, s));
        return c;
    }
    // The same, stamped: HCFR drove wireCode on an 8-bit wire of wireRange.
    static CColor Stamped(double X, double Y, double Z, int code, int bits, int range, int wireCode, int wireRange)
    {
        CColor c = Reading(X, Y, Z, code, bits, range);
        CColorWireSetup w;
        w.realDrive = true;
        w.wireBits = 8;
        w.encodingRange = wireRange;
        w.generatorId = WIRE_GENERATOR_GDI;
        w.outputMode = 0;
        w.wireCode[0] = w.wireCode[1] = w.wireCode[2] = wireCode;
        c.SetWireSetup(w);
        return c;
    }

    static bool SameXYZ(const CColor& a, const CColor& b)
    {
        const ColorXYZ x = a.GetXYZValue(), y = b.GetXYZValue();
        return x[0] == y[0] && x[1] == y[1] && x[2] == y[2];
    }

    static bool SamePoint(const GrayRampPoint& a, const GrayRampPoint& b)
    {
        return a.level == b.level && a.prop == b.prop && a.nominalProp == b.nominalProp
            && a.stamped == b.stamped && a.isBlack == b.isBlack && a.isWhite == b.isWhite
            && a.members == b.members && SameXYZ(a.reading, b.reading)
            && a.reading.HasLuxValue() == b.reading.HasLuxValue()
            && (!a.reading.HasLuxValue() || a.reading.GetLuxValue() == b.reading.GetLuxValue());
    }

    static GrayRamp Build(const std::vector<CsvPatchRow>& rows, const std::vector<CColor>& readings)
    {
        GrayRamp r;
        BuildListGrayRamp(rows.empty() ? NULL : &rows[0], (int)rows.size(),
                          readings.empty() ? NULL : &readings[0], (int)readings.size(), &r);
        return r;
    }

    // 1. A shuffled list gives the ramp the ordered one does.
    static void CheckShuffled()
    {
        const int L = CSV_RANGE_LEGAL;
        const int codes[6] = { 16, 17, 30, 126, 126, 235 };
        const double ys[6]  = { 0.5, 1.0, 4.0, 40.0, 44.0, 100.0 };
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        for (int i = 0; i < 6; i++)
        {
            rows.push_back(Gray(codes[i], 8, L));
            readings.push_back(Reading(ys[i] * 0.5, ys[i], ys[i] * 2.0, codes[i], 8, L));
        }
        // with colored rows mixed in
        rows.push_back(Row(235, 16, 16, 8, L));
        readings.push_back(Reading(40.0, 20.0, 2.0, 235, 8, L));
        rows.push_back(Row(126, 126, 16, 8, L));
        readings.push_back(Reading(30.0, 35.0, 3.0, 126, 8, L));

        const GrayRamp ordered = Build(rows, readings);
        static const int perm[8] = { 5, 7, 3, 0, 6, 4, 1, 2 };	// fixed, not random
        std::vector<CsvPatchRow> srows;
        std::vector<CColor> sreads;
        for (int i = 0; i < 8; i++)
        {
            srows.push_back(rows[perm[i]]);
            sreads.push_back(readings[perm[i]]);
        }
        const GrayRamp shuffled = Build(srows, sreads);

        if (ordered.points.size() != 5)
            Fail("T60 shuffled: ordered list gave %d points, expected 5", (int)ordered.points.size());
        if (shuffled.points.size() != ordered.points.size())
            Fail("T60 shuffled: %d points, ordered %d", (int)shuffled.points.size(), (int)ordered.points.size());
        else
            for (size_t i = 0; i < ordered.points.size(); i++)
                if (!SamePoint(ordered.points[i], shuffled.points[i]))
                    Fail("T60 shuffled: point %d differs (level %.17g vs %.17g, Y %.17g vs %.17g)", (int)i,
                         ordered.points[i].level, shuffled.points[i].level,
                         ordered.points[i].reading.GetY(), shuffled.points[i].reading.GetY());
        if (shuffled.blackIndex != ordered.blackIndex || shuffled.whiteIndex != ordered.whiteIndex)
            Fail("T60 shuffled: black/white index %d/%d, ordered %d/%d",
                 shuffled.blackIndex, shuffled.whiteIndex, ordered.blackIndex, ordered.whiteIndex);
        for (size_t i = 1; i < ordered.points.size(); i++)
            if (!(ordered.points[i - 1].prop < ordered.points[i].prop))
                Fail("T60 shuffled: points %d and %d not ascending", (int)i - 1, (int)i);
        if (ordered.source != GRAY_RAMP_LIST)
            Fail("T60 shuffled: source %d, expected the list", (int)ordered.source);
    }

    // 2. Each point at its own level, never step i of n.
    static void CheckOwnLevels()
    {
        struct Case { int bits, range; int codes[5]; };
        const Case cases[3] = {
            { 8,  CSV_RANGE_LEGAL, { 16, 17, 30, 126, 235 } },
            { 10, CSV_RANGE_FULL,  { 0, 1, 512, 700, 1023 } },
            { 10, CSV_RANGE_LEGAL, { 64, 65, 300, 502, 940 } },
        };
        for (int c = 0; c < 3; c++)
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            for (int i = 4; i >= 0; i--)	// handed over top down
            {
                const int code = cases[c].codes[i];
                rows.push_back(Gray(code, cases[c].bits, cases[c].range));
                readings.push_back(Reading(1.0, 1.0 + i, 1.0, code, cases[c].bits, cases[c].range));
            }
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 5)
            {
                Fail("T60 own levels case %d: %d points, expected 5", c, (int)r.points.size());
                continue;
            }
            for (int i = 0; i < 5; i++)
            {
                const double want = CsvCodeToPercent(cases[c].codes[i], cases[c].bits, cases[c].range) / 100.0;
                const GrayRampPoint& p = r.points[i];
                if (p.prop != want || p.nominalProp != want || p.level != p.prop * 100.0 || p.stamped)
                    Fail("T60 own levels case %d point %d: prop %.17g nominal %.17g level %.17g stamped %d; expected %.17g",
                         c, i, p.prop, p.nominalProp, p.level, (int)p.stamped, want);
                if (p.reading.GetY() != 1.0 + i)
                    Fail("T60 own levels case %d point %d: reading Y %.17g, expected %d", c, i, p.reading.GetY(), 1 + i);
            }
        }
    }

    // 3. Repeated signals: one averaged point.
    static void CheckDuplicates()
    {
        const int F = CSV_RANGE_FULL;
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            const double ys[3] = { 14.0, 10.0, 12.0 };
            for (int i = 0; i < 3; i++)
            {
                rows.push_back(Gray(128, 8, F));
                CColor c = Reading(ys[i] - 2.0, ys[i], ys[i] + 10.0, 128, 8, F);
                c.SetLuxValue(ys[i] * 0.5);
                readings.push_back(c);
            }
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 1)
                Fail("T60 duplicates: %d points, expected 1", (int)r.points.size());
            else
            {
                const GrayRampPoint& p = r.points[0];
                const ColorXYZ x = p.reading.GetXYZValue();
                if (p.members != 3 || x[0] != 10.0 || x[1] != 12.0 || x[2] != 22.0)
                    Fail("T60 duplicates: members %d XYZ %.17g %.17g %.17g, expected 3 and 10 12 22",
                         p.members, x[0], x[1], x[2]);
                if (!p.reading.HasLuxValue() || p.reading.GetLuxValue() != 6.0)
                    Fail("T60 duplicates: lux %s %.17g, expected 6", p.reading.HasLuxValue() ? "present" : "absent",
                         p.reading.HasLuxValue() ? p.reading.GetLuxValue() : 0.0);
                if (!p.reading.HasStimulusValue() || p.reading.GetStimulusValue()[1] != CsvCodeToPercent(128, 8, F))
                    Fail("T60 duplicates: the average lost its stimulus");
                if (p.firstRow != 0)
                    Fail("T60 duplicates: firstRow %d, expected 0", p.firstRow);
            }
        }
        {
            // a failed reading does not count; a member without lux drops the lux
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(64, 8, F));  readings.push_back(Reading(1.0, 10.0, 1.0, 64, 8, F));
            rows.push_back(Gray(64, 8, F));  readings.push_back(noDataColor);
            rows.push_back(Gray(64, 8, F));  readings.push_back(Reading(3.0, 14.0, 5.0, 64, 8, F));
            readings[0].SetLuxValue(2.0);
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 1 || r.points[0].members != 2 || r.points[0].reading.GetY() != 12.0
                || r.points[0].reading.GetX() != 2.0 || r.points[0].reading.GetZ() != 3.0)
                Fail("T60 duplicates with a failed reading: %d points, members %d, Y %.17g; expected 1, 2, 12",
                     (int)r.points.size(), r.points.empty() ? 0 : r.points[0].members,
                     r.points.empty() ? 0.0 : r.points[0].reading.GetY());
            else if (r.points[0].reading.HasLuxValue())
                Fail("T60 duplicates: lux kept although one member had none");
        }
        {
            // one reading: that reading, unchanged
            std::vector<CsvPatchRow> rows(1, Gray(200, 8, F));
            std::vector<CColor> readings(1, Reading(0.1, 0.3, 0.7, 200, 8, F));
            readings[0].SetLuxValue(0.9);
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 1 || r.points[0].members != 1 || !SameXYZ(r.points[0].reading, readings[0])
                || !r.points[0].reading.HasLuxValue() || r.points[0].reading.GetLuxValue() != 0.9)
                Fail("T60 duplicates: a single reading was not kept unchanged");
        }
    }

    // 4. Codes the list's range clamps to the same code are one signal.
    static void CheckClampedMerge()
    {
        const int L = CSV_RANGE_LEGAL;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        rows.push_back(Gray(10, 8, L));  readings.push_back(Reading(0.25, 0.5, 0.25, 10, 8, L));
        rows.push_back(Gray(16, 8, L));  readings.push_back(Reading(0.75, 1.5, 0.75, 16, 8, L));
        const GrayRamp r = Build(rows, readings);
        if (r.points.size() != 1 || r.points[0].members != 2 || !r.points[0].isBlack
            || r.points[0].level != 0.0 || r.points[0].reading.GetY() != 1.0 || r.blackIndex != 0)
            Fail("T60 clamped codes 10 and 16 (legal): %d points, members %d, black %d, level %.17g, Y %.17g;"
                 " expected one black point of 2 at 0 with Y 1",
                 (int)r.points.size(), r.points.empty() ? 0 : r.points[0].members,
                 r.points.empty() ? 0 : (int)r.points[0].isBlack,
                 r.points.empty() ? 0.0 : r.points[0].level, r.points.empty() ? 0.0 : r.points[0].reading.GetY());
    }

    // 5. Only gray rows with a counted role and a valid reading.
    static void CheckExcluded()
    {
        const int F = CSV_RANGE_FULL;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        // not gray
        rows.push_back(Row(255, 0, 0, 8, F));     readings.push_back(Reading(40, 20, 2, 255, 8, F));
        rows.push_back(Row(255, 255, 0, 8, F));   readings.push_back(Reading(70, 90, 9, 255, 8, F));
        rows.push_back(Row(255, 128, 128, 8, F)); readings.push_back(Reading(60, 50, 40, 255, 8, F));
        rows.push_back(Row(10, 20, 30, 8, F));    readings.push_back(Reading(1, 1, 1, 10, 8, F));
        CsvPatchRow unlabeled = Gray(50, 8, F);
        unlabeled.label = PatchLabel();
        rows.push_back(unlabeled);               readings.push_back(Reading(5, 5, 5, 50, 8, F));
        // gray, excluded roles
        rows.push_back(Gray(60, 8, F, PROVENANCE_ROLE_ANCHOR));         readings.push_back(Reading(6, 6, 6, 60, 8, F));
        rows.push_back(Gray(61, 8, F, PROVENANCE_ROLE_PREROLL));        readings.push_back(Reading(6, 6, 6, 61, 8, F));
        rows.push_back(Gray(62, 8, F, PROVENANCE_ROLE_INTERSTITIAL));   readings.push_back(Reading(6, 6, 6, 62, 8, F));
        rows.push_back(Gray(63, 8, F, PROVENANCE_ROLE_IDENTIFICATION)); readings.push_back(Reading(6, 6, 6, 63, 8, F));
        // gray, no valid reading
        rows.push_back(Gray(70, 8, F));           readings.push_back(noDataColor);
        // gray, counted roles
        rows.push_back(Gray(80, 8, F, PROVENANCE_ROLE_UNKNOWN));        readings.push_back(Reading(8, 8, 8, 80, 8, F));
        rows.push_back(Gray(81, 8, F, PROVENANCE_ROLE_COLOR));          readings.push_back(Reading(8, 8, 8, 81, 8, F));
        rows.push_back(Gray(82, 8, F, PROVENANCE_ROLE_VERIFICATION));   readings.push_back(Reading(8, 8, 8, 82, 8, F));
        const GrayRamp r = Build(rows, readings);
        if (r.points.size() != 3)
            Fail("T60 excluded rows: %d points, expected 3 (codes 80, 81, 82)", (int)r.points.size());
        else
            for (int i = 0; i < 3; i++)
                if (r.points[i].firstRow != 10 + i)
                    Fail("T60 excluded rows: point %d is row %d, expected %d", i, r.points[i].firstRow, 10 + i);
    }

    // 6. A point sits at its stamped drive when every reading agrees on one.
    static void CheckStamped()
    {
        const int F = CSV_RANGE_FULL;
        const double stampedProp = (126.0 - 16.0) / (235.0 - 16.0);
        const double nominal = CsvCodeToPercent(128, 8, F) / 100.0;
        {
            std::vector<CsvPatchRow> rows(1, Gray(128, 8, F));
            std::vector<CColor> readings(1, Stamped(1, 20, 1, 128, 8, F, 126, WIRE_RANGE_LIMITED));
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 1 || !r.points[0].stamped || r.points[0].prop != stampedProp
                || r.points[0].level != stampedProp * 100.0 || r.points[0].nominalProp != nominal)
                Fail("T60 stamped: prop %.17g stamped %d nominal %.17g; expected %.17g, 1, %.17g",
                     r.points.empty() ? 0.0 : r.points[0].prop, r.points.empty() ? 0 : (int)r.points[0].stamped,
                     r.points.empty() ? 0.0 : r.points[0].nominalProp, stampedProp, nominal);
        }
        {
            std::vector<CsvPatchRow> rows(1, Gray(128, 8, F));
            std::vector<CColor> readings(1, Reading(1, 20, 1, 128, 8, F));
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 1 || r.points[0].stamped || r.points[0].prop != nominal)
                Fail("T60 unstamped: prop %.17g stamped %d; expected %.17g, 0",
                     r.points.empty() ? 0.0 : r.points[0].prop, r.points.empty() ? 0 : (int)r.points[0].stamped, nominal);
        }
        {
            // two stamps that disagree, and a stamped reading beside an unstamped one
            std::vector<CsvPatchRow> rows(2, Gray(128, 8, F));
            std::vector<CColor> a;
            a.push_back(Stamped(1, 20, 1, 128, 8, F, 126, WIRE_RANGE_LIMITED));
            a.push_back(Stamped(1, 22, 1, 128, 8, F, 127, WIRE_RANGE_LIMITED));
            std::vector<CColor> b;
            b.push_back(Stamped(1, 20, 1, 128, 8, F, 126, WIRE_RANGE_LIMITED));
            b.push_back(Reading(1, 22, 1, 128, 8, F));
            const GrayRamp ra = Build(rows, a), rb = Build(rows, b);
            if (ra.points.size() != 1 || ra.points[0].stamped || ra.points[0].prop != nominal)
                Fail("T60 disagreeing stamps: the point did not fall back to its nominal level");
            if (rb.points.size() != 1 || rb.points[0].stamped || rb.points[0].prop != nominal)
                Fail("T60 stamped beside unstamped: the point did not fall back to its nominal level");
        }
    }

    // 7. Black and white are the grays at exactly 0% and 100%, by value.
    static void CheckBlackWhite()
    {
        const int F = CSV_RANGE_FULL;
        const CColor fallback(0.25, 0.5, 0.75);
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(255, 8, F)); readings.push_back(Reading(95, 100, 108, 255, 8, F));
            rows.push_back(Gray(128, 8, F)); readings.push_back(Reading(20, 21, 22, 128, 8, F));
            rows.push_back(Gray(0, 8, F));   readings.push_back(Reading(0.05, 0.0625, 0.07, 0, 8, F));
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 3 || r.blackIndex != 0 || r.whiteIndex != 2
                || !r.points[0].isBlack || !r.points[2].isWhite || r.points[1].isBlack || r.points[1].isWhite
                || r.points[2].level != 100.0 || r.points[0].level != 0.0)
                Fail("T60 black/white: black %d white %d over %d points; expected 0, 2 of 3",
                     r.blackIndex, r.whiteIndex, (int)r.points.size());
            if (GrayRampWhite(r, fallback).GetY() != 100.0)
                Fail("T60 black/white: GrayRampWhite gave Y %.17g, expected 100", GrayRampWhite(r, fallback).GetY());
            if (GrayRampBlack(r, fallback).GetY() != 0.0625)
                Fail("T60 black/white: GrayRampBlack gave Y %.17g, expected 0.0625", GrayRampBlack(r, fallback).GetY());
        }
        {
            // no 0% and no 100%: both fall back
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(64, 8, F));  readings.push_back(Reading(5, 6, 7, 64, 8, F));
            rows.push_back(Gray(192, 8, F)); readings.push_back(Reading(50, 52, 56, 192, 8, F));
            const GrayRamp r = Build(rows, readings);
            if (r.blackIndex != -1 || r.whiteIndex != -1)
                Fail("T60 no black/white: indices %d/%d, expected -1/-1", r.blackIndex, r.whiteIndex);
            if (GrayRampWhite(r, fallback).GetY() != 0.5 || GrayRampBlack(r, fallback).GetY() != 0.5)
                Fail("T60 no black/white: the fallback was not returned");
        }
        {
            // a failed 0% reading leaves no black; a 100% reading without light is no white
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(0, 8, F));   readings.push_back(noDataColor);
            rows.push_back(Gray(255, 8, F)); readings.push_back(Reading(0.0, 0.0, 0.0, 255, 8, F));
            const GrayRamp r = Build(rows, readings);
            if (r.blackIndex != -1 || GrayRampBlack(r, fallback).GetY() != 0.5)
                Fail("T60 failed black: blackIndex %d, expected -1 and the fallback", r.blackIndex);
            if (r.whiteIndex < 0 || GrayRampWhite(r, fallback).GetY() != 0.5)
                Fail("T60 dark white: whiteIndex %d, expected a white point and the fallback", r.whiteIndex);
            if (GrayRampWhiteUsable(noDataColor) || GrayRampWhiteUsable(CColor(0.0, 0.0, 0.0)) || !GrayRampWhiteUsable(fallback))
                Fail("T60 GrayRampWhiteUsable: wrong answer");
        }
    }

    // 8. The sweep wins when it holds a reading.
    static void CheckSweepWins()
    {
        if (ChooseGrayRampSource(true, true) != GRAY_RAMP_SWEEP)
            Fail("T60 sweep wins: a sweep reading and a list gave the list");
        if (ChooseGrayRampSource(true, false) != GRAY_RAMP_SWEEP)
            Fail("T60 sweep wins: a sweep reading alone gave the list");
        if (ChooseGrayRampSource(false, true) != GRAY_RAMP_LIST)
            Fail("T60 sweep wins: no sweep reading and a list gave the sweep");
        if (ChooseGrayRampSource(false, false) != GRAY_RAMP_SWEEP)
            Fail("T60 sweep wins: nothing at all gave the list");

        // The sweep's "holds a reading" is the S_GRAY test: the override's
        // synthetic black in slot 0 is not a reading, a measured slot is.
        const CColor userBlack(0.0475, 0.05, 0.0544);
        CColor slots[3] = { userBlack, noDataColor, noDataColor };
        SweepConfirmRule::SeriesSlots s = { SweepConfirmRule::S_GRAY, slots, 3, NULL, &userBlack, NULL };
        if (SweepConfirmRule::SlotsHoldData(s))
            Fail("T60 sweep wins: a synthetic black alone counted as a sweep reading");
        slots[1] = CColor(10.0, 11.0, 12.0);
        slots[1].SetRawXYZValue(ColorXYZ(10.0, 11.0, 12.0));
        if (!SweepConfirmRule::SlotsHoldData(s))
            Fail("T60 sweep wins: a measured slot did not count as a sweep reading");
    }

    // 9. The sweep's ramp is the GraySeries helpers, slot for slot.
    static void CheckSweepParity()
    {
        CColor readings[5];
        for (int i = 0; i < 5; i++)
            readings[i] = CColor(1.0 + i, 2.0 + i, 3.0 + i);
        // slot 2 stamped at full-range code 128, slot 3 stamped with unequal codes
        {
            readings[2].SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
            CColorWireSetup w;
            w.realDrive = true; w.wireBits = 8; w.encodingRange = WIRE_RANGE_FULL;
            w.wireCode[0] = w.wireCode[1] = w.wireCode[2] = 128;
            readings[2].SetWireSetup(w);
            readings[3].SetStimulusValue(ColorRGBDisplay(70.0, 70.0, 70.0));
            w.wireCode[0] = 178; w.wireCode[1] = 179; w.wireCode[2] = 178;
            readings[3].SetWireSetup(w);
        }
        const double nominal[5] = { 0.0, 10.0, 33.3, 80.0, 100.0 };
        for (int variant = 0; variant < 4; variant++)
        {
            GraySeriesView v;
            v.series = GRAY_SERIES_GRAYSCALE;
            v.readings = readings;
            v.size = 5;
            v.nominalLevels = (variant & 1) ? nominal : NULL;
            v.nominalCount = (variant & 1) ? 5 : 0;
            v.nearWhiteClipCol = 101;
            v.pqNearBlack = false;
            v.bUseRoundDown = (variant & 2) != 0;
            v.b10bit = false;
            v.is16_235 = true;
            GrayRamp r;
            BuildSweepGrayRamp(v, &r);
            if (r.source != GRAY_RAMP_SWEEP || r.points.size() != 5 || r.blackIndex != 0 || r.whiteIndex != 4)
            {
                Fail("T60 sweep parity variant %d: source %d, %d points, black %d white %d",
                     variant, (int)r.source, (int)r.points.size(), r.blackIndex, r.whiteIndex);
                continue;
            }
            for (int i = 0; i < 5; i++)
            {
                const GrayRampPoint& p = r.points[i];
                double d;
                const bool stamped = GraySeriesDriveProp(v, i, &d);
                if (p.level != GraySeriesLevel(v, i) || p.prop != GraySeriesProp(v, i)
                    || p.nominalProp != GraySeriesSlotProp(v, i) || p.stamped != stamped
                    || p.isBlack != (i == 0) || p.isWhite != (i == 4) || p.firstRow != i || p.members != 1
                    || !SameXYZ(p.reading, readings[i]))
                    Fail("T60 sweep parity variant %d slot %d: level %.17g/%.17g prop %.17g/%.17g nominal %.17g/%.17g stamped %d/%d",
                         variant, i, p.level, GraySeriesLevel(v, i), p.prop, GraySeriesProp(v, i),
                         p.nominalProp, GraySeriesSlotProp(v, i), (int)p.stamped, (int)stamped);
                if (!GrayRampDraws(r, i))
                    Fail("T60 sweep parity variant %d slot %d: a sweep point is not drawn", variant, i);
            }
            if (!r.points[2].stamped || r.points[3].stamped)
                Fail("T60 sweep parity variant %d: the stamp setup did not take (slot 2 %d, slot 3 %d)",
                     variant, (int)r.points[2].stamped, (int)r.points[3].stamped);
        }
        GraySeriesView empty;
        empty.series = GRAY_SERIES_GRAYSCALE; empty.readings = readings; empty.size = 0;
        empty.nominalLevels = NULL; empty.nominalCount = 0; empty.nearWhiteClipCol = 101;
        empty.pqNearBlack = false; empty.bUseRoundDown = false; empty.b10bit = false; empty.is16_235 = true;
        GrayRamp re;
        BuildSweepGrayRamp(empty, &re);
        if (!re.points.empty() || re.blackIndex != -1 || re.whiteIndex != -1)
            Fail("T60 sweep parity: an empty sweep gave %d points", (int)re.points.size());
    }

    // 10. Short lists, extended range, empty input, unequal counts.
    static void CheckEdges()
    {
        const int F = CSV_RANGE_FULL;
        for (int n = 2; n <= 3; n++)
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            for (int i = 0; i < n; i++)
            {
                const int code = i * 255 / (n - 1);
                rows.push_back(Gray(code, 8, F));
                readings.push_back(Reading(1, 1.0 + i, 1, code, 8, F));
            }
            const GrayRamp r = Build(rows, readings);
            if ((int)r.points.size() != n || r.blackIndex != 0 || r.whiteIndex != n - 1)
                Fail("T60 %d-gray list: %d points, black %d white %d", n, (int)r.points.size(), r.blackIndex, r.whiteIndex);
        }
        {
            const int E = CSV_RANGE_EXTENDED;
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(5, 8, E));   readings.push_back(Reading(0.1, 0.1, 0.1, 5, 8, E));
            rows.push_back(Gray(16, 8, E));  readings.push_back(Reading(0.2, 0.2, 0.2, 16, 8, E));
            rows.push_back(Gray(235, 8, E)); readings.push_back(Reading(90, 95, 99, 235, 8, E));
            rows.push_back(Gray(250, 8, E)); readings.push_back(Reading(95, 100, 105, 250, 8, E));
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 4)
                Fail("T60 extended: %d points, expected 4", (int)r.points.size());
            else
            {
                if (!(r.points[0].prop < 0.0) || r.points[0].isBlack || GrayRampDraws(r, 0))
                    Fail("T60 extended: code 5 prop %.17g black %d drawn %d; expected < 0, 0, 0",
                         r.points[0].prop, (int)r.points[0].isBlack, (int)GrayRampDraws(r, 0));
                if (!(r.points[3].prop > 1.0) || r.points[3].isWhite || GrayRampDraws(r, 3))
                    Fail("T60 extended: code 250 prop %.17g white %d drawn %d; expected > 1, 0, 0",
                         r.points[3].prop, (int)r.points[3].isWhite, (int)GrayRampDraws(r, 3));
                if (!r.points[1].isBlack || !r.points[2].isWhite || r.blackIndex != 1 || r.whiteIndex != 2
                    || !GrayRampDraws(r, 1) || !GrayRampDraws(r, 2))
                    Fail("T60 extended: black/white at 16/235 not found (indices %d/%d)", r.blackIndex, r.whiteIndex);
                // The gamma fit takes no point of this list: below black, black,
                // white and above white each have no per-point gamma.
                for (int i = 0; i < 4; i++)
                {
                    if (GrayRampFitsPoint(r, i))
                        Fail("T60 extended: point %d (prop %.17g) enters the gamma fit", i, r.points[i].prop);
                }
            }
        }
        {
            // The fit over a list is by value, not by position. An extended-range
            // list of a display at gamma 2.2 exactly: codes 5 and 16 (below black,
            // black), 60, 126, 180 (mid grays), 235 and 245, 250 (white and two
            // above). The mean of log(Y/Yw) / log(level) over the points
            // GrayRampFitsPoint admits is 2.2; by position (points 1 .. size-3,
            // the sweep's rule) it would take black (level 0) and white (level 1).
            const int E = CSV_RANGE_EXTENDED;
            const int codes[8] = { 5, 16, 60, 126, 180, 235, 245, 250 };
            const double Yw = 100.0;
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            for (int i = 0; i < 8; i++)
            {
                const double v = (codes[i] - 16) / 219.0;
                const double Y = (v <= 0.0) ? 0.05 : Yw * pow(v, 2.2);
                rows.push_back(Gray(codes[i], 8, E));
                readings.push_back(Reading(Y * 0.95, Y, Y * 1.09, codes[i], 8, E));
            }
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 8 || r.blackIndex != 1 || r.whiteIndex != 5)
                Fail("T60 list fit: %d points, black %d white %d; expected 8, 1, 5", (int)r.points.size(), r.blackIndex, r.whiteIndex);
            else
            {
                double lum[8];
                int nFit = 0;
                for (int i = 0; i < 8; i++)
                {
                    lum[i] = r.points[i].reading.GetY() / Yw;
                    const bool expectFit = (i >= 2 && i <= 4);
                    if (GrayRampFitsPoint(r, i) != expectFit)
                        Fail("T60 list fit: point %d (prop %.17g) fits %d, expected %d", i, r.points[i].prop,
                             (int)GrayRampFitsPoint(r, i), (int)expectFit);
                    if (GrayRampFitsPoint(r, i))
                        nFit++;
                }
                double gamma = 0.0;
                const bool fit = FailedReadingRule::MeanPointGammaOver(8, lum,
                    [&](int i) { return GrayRampFitsPoint(r, i); },
                    [&](int i) { return log(lum[i]) / log(r.points[i].prop); }, &gamma);
                if (!fit || nFit != 3 || fabs(gamma - 2.2) > 1e-9)
                    Fail("T60 list fit: fit %d over %d points, gamma %.17g; expected 1, 3, 2.2 within 1e-9", (int)fit, nFit, gamma);
                // no point admitted is no fit, with the 1 in the divisor
                double none = 7.0;
                if (FailedReadingRule::MeanPointGammaOver(8, lum, [](int) { return false; }, [](int) { return 99.0; }, &none) || none != 0.0)
                    Fail("T60 list fit: no admitted point gave a fit (mean %.17g)", none);
            }
            // A sweep ramp keeps the positional rule: GrayRampFitsPoint admits none.
            GrayRamp sweep = r;
            sweep.source = GRAY_RAMP_SWEEP;
            for (int i = 0; i < (int)sweep.points.size(); i++)
            {
                if (GrayRampFitsPoint(sweep, i))
                    Fail("T60 list fit: sweep point %d admitted by the list rule", i);
            }
            if (GrayRampFitsPoint(r, -1) || GrayRampFitsPoint(r, 8))
                Fail("T60 list fit: an index outside the ramp was admitted");
        }
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            const GrayRamp r = Build(rows, readings);
            if (!r.points.empty() || r.blackIndex != -1 || r.whiteIndex != -1 || r.source != GRAY_RAMP_LIST)
                Fail("T60 empty list: %d points, indices %d/%d", (int)r.points.size(), r.blackIndex, r.whiteIndex);
        }
        {
            // more readings than rows (the band is wider than the list), and fewer
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(0, 8, F));   readings.push_back(Reading(0.1, 0.1, 0.1, 0, 8, F));
            rows.push_back(Gray(255, 8, F)); readings.push_back(Reading(95, 100, 108, 255, 8, F));
            for (int i = 0; i < 3; i++)
                readings.push_back(Reading(5, 5, 5, 128, 8, F));
            const GrayRamp r = Build(rows, readings);
            if (r.points.size() != 2)
                Fail("T60 readings past the rows: %d points, expected 2", (int)r.points.size());
            GrayRamp r2;
            BuildListGrayRamp(&rows[0], 2, &readings[0], 1, &r2);
            if (r2.points.size() != 1 || r2.whiteIndex != -1)
                Fail("T60 rows past the readings: %d points, white %d; expected 1, -1", (int)r2.points.size(), r2.whiteIndex);
        }
    }

    // 11. An average that cannot depend on the order: three readings of one
    // code whose double sum does (0.1 + 0.2 + 0.3 != 0.3 + 0.2 + 0.1), handed
    // over first in one order and then in the reverse one, another gray between
    // them. CheckShuffled's repeated code has two members, and a sum of two is
    // the same in either order, so it cannot see this.
    static void CheckOrderFree()
    {
        const int F = CSV_RANGE_FULL;
        const double v[3] = { 0.1, 0.2, 0.3 };
        if ((v[0] + v[1]) + v[2] == (v[2] + v[1]) + v[0])
            Fail("T60 order-free: the values sum the same in both orders, so the check proves nothing");
        GrayRamp r[2];
        for (int dir = 0; dir < 2; dir++)
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            for (int k = 0; k < 3; k++)
            {
                const double y = v[dir == 0 ? k : 2 - k];
                CColor c = Reading(y, y, y, 128, 8, F);
                c.SetLuxValue(y);
                c.SetRawXYZValue(ColorXYZ(y, y, y));
                rows.push_back(Gray(128, 8, F));
                readings.push_back(c);
                if (k == 0)
                {
                    rows.push_back(Gray(64, 8, F));
                    readings.push_back(Reading(5.0, 5.0, 5.0, 64, 8, F));
                }
            }
            r[dir] = Build(rows, readings);
        }
        if (r[0].points.size() != 2 || r[1].points.size() != 2)
        {
            Fail("T60 order-free: %d and %d points, expected 2 and 2", (int)r[0].points.size(), (int)r[1].points.size());
            return;
        }
        const GrayRampPoint & a = r[0].points[1];
        const GrayRampPoint & b = r[1].points[1];
        const ColorXYZ ra = a.reading.GetRawXYZValue(), rb = b.reading.GetRawXYZValue();
        if (a.members != 3 || b.members != 3 || !SameXYZ(a.reading, b.reading))
            Fail("T60 order-free: XYZ %.17g %.17g %.17g vs %.17g %.17g %.17g (members %d, %d); expected bit-identical",
                 a.reading.GetX(), a.reading.GetY(), a.reading.GetZ(), b.reading.GetX(), b.reading.GetY(), b.reading.GetZ(),
                 a.members, b.members);
        if (!a.reading.HasLuxValue() || !b.reading.HasLuxValue() || a.reading.GetLuxValue() != b.reading.GetLuxValue())
            Fail("T60 order-free: lux %.17g vs %.17g; expected bit-identical",
                 a.reading.HasLuxValue() ? a.reading.GetLuxValue() : -1.0, b.reading.HasLuxValue() ? b.reading.GetLuxValue() : -1.0);
        if (!a.reading.HasRawXYZValue() || !b.reading.HasRawXYZValue() || ra[0] != rb[0] || ra[1] != rb[1] || ra[2] != rb[2])
            Fail("T60 order-free: raw XYZ %.17g vs %.17g; expected bit-identical", ra[1], rb[1]);
    }

    // 12. A point of several readings that all carry the same wire stamp sits
    // at that stamp, and its average keeps the stamp.
    static void CheckStampedMembers()
    {
        const int F = CSV_RANGE_FULL;
        const double stampedProp = (126.0 - 16.0) / (235.0 - 16.0);
        const double nominal = CsvCodeToPercent(128, 8, F) / 100.0;
        std::vector<CsvPatchRow> rows(3, Gray(128, 8, F));
        std::vector<CColor> readings;
        for (int k = 0; k < 3; k++)
            readings.push_back(Stamped(1, 20.0 + k, 1, 128, 8, F, 126, WIRE_RANGE_LIMITED));
        const GrayRamp r = Build(rows, readings);
        if (r.points.size() != 1)
        {
            Fail("T60 stamped members: %d points, expected 1", (int)r.points.size());
            return;
        }
        const GrayRampPoint & p = r.points[0];
        if (p.members != 3 || !p.stamped || p.prop != stampedProp || p.level != stampedProp * 100.0
            || p.nominalProp != nominal || p.reading.GetY() != 21.0)
            Fail("T60 stamped members: members %d stamped %d prop %.17g level %.17g nominal %.17g Y %.17g;"
                 " expected 3, 1, %.17g, %.17g, %.17g, 21",
                 p.members, (int)p.stamped, p.prop, p.level, p.nominalProp, p.reading.GetY(),
                 stampedProp, stampedProp * 100.0, nominal);
        if (!p.reading.HasWireSetup() || p.reading.GetWireSetup() != readings[0].GetWireSetup())
            Fail("T60 stamped members: the average lost the shared wire stamp");
    }

    // 13. The fit's rule on short lists (GrayRampFitsPoint, MeanPointGammaOver):
    // the grays strictly between 0% and 100% enter it, so a list of black and
    // white alone has no fit, black + one mid gray + white fits that gray, and
    // two mid grays fit both. A display at gamma 2.2 exactly; the gamma is
    // compared within 1e-12 (one log ratio, or the mean of two).
    // ComputeRampGammaAndOffset (datasetdoc.cpp) also requires more than two
    // points before it fits at all, which the last case does not reach.
    static void CheckShortFit()
    {
        const int F = CSV_RANGE_FULL;
        struct Case { const char * what; int n; int codes[3]; bool fit; int nFit; };
        const Case cases[3] = {
            { "black and white",           2, { 0, 255, 0 },   false, 0 },
            { "black, one gray and white", 3, { 0, 128, 255 }, true,  1 },
            { "two mid grays",             2, { 64, 192, 0 },  true,  2 } };
        for (int c = 0; c < 3; c++)
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            for (int i = 0; i < cases[c].n; i++)
            {
                const int code = cases[c].codes[i];
                const double prop = CsvCodeToPercent(code, 8, F) / 100.0;
                const double Y = (code == 0) ? 0.05 : 100.0 * pow(prop, 2.2);
                rows.push_back(Gray(code, 8, F));
                readings.push_back(Reading(Y * 0.95, Y, Y * 1.09, code, 8, F));
            }
            const GrayRamp r = Build(rows, readings);
            if ((int)r.points.size() != cases[c].n)
            {
                Fail("T60 short fit, %s: %d points, expected %d", cases[c].what, (int)r.points.size(), cases[c].n);
                continue;
            }
            double lum[3];
            int nFit = 0;
            for (int i = 0; i < cases[c].n; i++)
            {
                lum[i] = r.points[i].reading.GetY() / 100.0;
                if (GrayRampFitsPoint(r, i))
                    nFit++;
            }
            double gamma = 7.0;
            const bool fit = FailedReadingRule::MeanPointGammaOver(cases[c].n, lum,
                [&](int i) { return GrayRampFitsPoint(r, i); },
                [&](int i) { return log(lum[i]) / log(r.points[i].prop); }, &gamma);
            const double want = cases[c].fit ? 2.2 : 0.0;
            if (fit != cases[c].fit || nFit != cases[c].nFit || fabs(gamma - want) > 1e-12)
                Fail("T60 short fit, %s: fit %d over %d points, gamma %.17g; expected %d, %d, %.17g within 1e-12",
                     cases[c].what, (int)fit, nFit, gamma, (int)cases[c].fit, cases[c].nFit, want);
        }
    }

    // 14. A white the ramp carries without a point (carriedWhite, set by
    // BuildShownListGrayRamp during a run of the list): GrayRampWhite takes the
    // white point first, the carried white when the point is missing or not
    // usable, the fallback last. Every builder starts the ramp with none.
    static void CheckCarriedWhite()
    {
        const int F = CSV_RANGE_FULL;
        const CColor fallback(0.25, 0.5, 0.75), carried(91.0, 96.0, 104.0);
        {
            GrayRamp fresh;
            if (fresh.carriedWhite.isValid() || GrayRampWhite(fresh, fallback).GetY() != 0.5)
                Fail("T60 carried white: a new ramp carries a white (valid %d)", (int)fresh.carriedWhite.isValid());
        }
        {
            // a white point wins over the carried white
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(128, 8, F)); readings.push_back(Reading(20, 21, 22, 128, 8, F));
            rows.push_back(Gray(255, 8, F)); readings.push_back(Reading(95, 100, 108, 255, 8, F));
            GrayRamp r = Build(rows, readings);
            r.carriedWhite = carried;
            if (GrayRampWhite(r, fallback).GetY() != 100.0)
                Fail("T60 carried white: with a white point GrayRampWhite gave Y %.17g, expected the point's 100", GrayRampWhite(r, fallback).GetY());
        }
        {
            // no white point: the carried white, bit for bit; a carried white
            // that is not usable: the fallback
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(128, 8, F)); readings.push_back(Reading(20, 21, 22, 128, 8, F));
            GrayRamp r = Build(rows, readings);
            r.carriedWhite = carried;
            if (!SameXYZ(GrayRampWhite(r, fallback), carried))
                Fail("T60 carried white: without a white point GrayRampWhite gave Y %.17g, expected the carried 96", GrayRampWhite(r, fallback).GetY());
            if ((int)r.points.size() != 1)
                Fail("T60 carried white: the carried white became a point (%d points)", (int)r.points.size());
            r.carriedWhite = CColor(91.0, 0.0, 104.0);
            if (GrayRampWhite(r, fallback).GetY() != 0.5)
                Fail("T60 carried white: a carried white with Y 0 was taken (Y %.17g)", GrayRampWhite(r, fallback).GetY());
            r.carriedWhite = noDataColor;
            if (GrayRampWhite(r, fallback).GetY() != 0.5)
                Fail("T60 carried white: no carried white did not give the fallback");
        }
        {
            // a white point without light: the carried white
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(255, 8, F)); readings.push_back(Reading(0.0, 0.0, 0.0, 255, 8, F));
            GrayRamp r = Build(rows, readings);
            r.carriedWhite = carried;
            if (r.whiteIndex < 0 || !SameXYZ(GrayRampWhite(r, fallback), carried))
                Fail("T60 carried white: a dark white point (index %d) did not give the carried white", r.whiteIndex);
        }
        {
            // building into a ramp that carried a white drops it
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Gray(128, 8, F)); readings.push_back(Reading(20, 21, 22, 128, 8, F));
            GrayRamp r;
            r.carriedWhite = carried;
            BuildListGrayRamp(&rows[0], 1, &readings[0], 1, &r);
            if (r.carriedWhite.isValid() || GrayRampWhite(r, fallback).GetY() != 0.5)
                Fail("T60 carried white: BuildListGrayRamp kept a carried white");
        }
    }

    // 15. Every builder starts the ramp with no carried white: the sweep's
    // (BuildSweepGrayRamp) into a ramp that carried one drops it; and which
    // white GrayRampWhite gives is the carried one (GrayRampWhiteIsCarried):
    // only with no usable white point and a usable carried white.
    static void CheckCarriedWhiteReset()
    {
        const CColor carried(91.0, 96.0, 104.0), fallback(0.25, 0.5, 0.75);
        CColor slots[3] = { CColor(0.05, 0.06, 0.07), CColor(20.0, 21.0, 22.0), CColor(95.0, 100.0, 108.0) };
        GraySeriesView v = GraySeriesView();
        v.series = GRAY_SERIES_GRAYSCALE;
        v.readings = slots;
        v.size = 3;
        GrayRamp r;
        r.carriedWhite = carried;
        BuildSweepGrayRamp(v, &r);
        if (r.carriedWhite.isValid())
            Fail("T60 carried white reset: BuildSweepGrayRamp kept a carried white");
        if (GrayRampWhiteIsCarried(r))
            Fail("T60 carried white reset: a sweep ramp reports a carried white");
        GrayRamp empty;
        empty.carriedWhite = carried;
        GraySeriesView none = GraySeriesView();
        none.readings = NULL;
        none.size = 0;
        BuildSweepGrayRamp(none, &empty);
        if (empty.carriedWhite.isValid() || GrayRampWhite(empty, fallback).GetY() != 0.5)
            Fail("T60 carried white reset: an empty sweep kept a carried white");

        // GrayRampWhiteIsCarried, case by case: (white point: none / usable /
        // dark) x (carried: none / usable / dark).
        const int F = CSV_RANGE_FULL;
        const CColor points[3] = { noDataColor, Reading(95, 100, 108, 255, 8, F), Reading(0.0, 0.0, 0.0, 255, 8, F) };
        const CColor carries[3] = { noDataColor, carried, CColor(91.0, 0.0, 104.0) };
        // expected[point][carried], written out
        const bool expected[3][3] = {
            { false, true,  false },	// no white point
            { false, false, false },	// a usable white point
            { false, true,  false },	// a white point without light
        };
        for (int p = 0; p < 3; p++)
            for (int c = 0; c < 3; c++)
            {
                std::vector<CsvPatchRow> rows;
                std::vector<CColor> readings;
                rows.push_back(Gray(128, 8, F)); readings.push_back(Reading(20, 21, 22, 128, 8, F));
                if (p > 0)
                {
                    rows.push_back(Gray(255, 8, F)); readings.push_back(points[p]);
                }
                GrayRamp lr = Build(rows, readings);
                lr.carriedWhite = carries[c];
                if (GrayRampWhiteIsCarried(lr) != expected[p][c])
                    Fail("T60 carried white is carried: point %d, carried %d gives %d, expected %d", p, c, (int)GrayRampWhiteIsCarried(lr), (int)expected[p][c]);
            }
    }
}

static void RunT60()
{
    printf("T60 gray graph ramp...\n");
    T60Ramp::CheckShuffled();
    T60Ramp::CheckOwnLevels();
    T60Ramp::CheckDuplicates();
    T60Ramp::CheckClampedMerge();
    T60Ramp::CheckExcluded();
    T60Ramp::CheckStamped();
    T60Ramp::CheckBlackWhite();
    T60Ramp::CheckSweepWins();
    T60Ramp::CheckSweepParity();
    T60Ramp::CheckEdges();
    T60Ramp::CheckOrderFree();
    T60Ramp::CheckStampedMembers();
    T60Ramp::CheckShortFit();
    T60Ramp::CheckCarriedWhite();
    T60Ramp::CheckCarriedWhiteReset();
}

// ---------------------------------------------------------------------------
// T61: what the Summary and the grid say is in use (SummarySources.h). The
// white and black of the gray graphs and where each comes from, every branch
// of each decision plus the properties that hold over every combination of
// facts; the luminance precision; when the patch-list line shows the average
// gamma; and which user patch sets the Summary names. Pure assertions, no
// golden files; every value is exact.
// ---------------------------------------------------------------------------
#include "../../libHCFR/SummarySources.h"
#include "../../libHCFR/PrimarySet.h"	// ChooseListReadings, BuildShownListGrayRamp (T61 run sources)

namespace T61Summary
{
    static const char * WhiteName(GrayGraphWhiteSource s)
    {
        switch (s)
        {
        case GRAY_WHITE_NONE: return "none";
        case GRAY_WHITE_SWEEP_TOP: return "sweep top";
        case GRAY_WHITE_LIST: return "list 100%";
        case GRAY_WHITE_CONTRAST: return "contrast";
        case GRAY_WHITE_NOMINAL: return "nominal";
        case GRAY_WHITE_LIST_PREVIOUS: return "list 100%, previous run";
        }
        return "?";
    }
    static const char * BlackName(GrayGraphBlackSource s)
    {
        switch (s)
        {
        case GRAY_BLACK_NONE: return "none";
        case GRAY_BLACK_OVERRIDE: return "override";
        case GRAY_BLACK_SWEEP_ZERO: return "sweep 0%";
        case GRAY_BLACK_LIST: return "list 0%";
        case GRAY_BLACK_CONTRAST: return "contrast";
        case GRAY_BLACK_NOMINAL: return "nominal";
        }
        return "?";
    }

    // bits: listRamp, sweepTopUsable, listWhiteUsable, contrastValid, contrastMeasured, contrastUsable
    static GrayGraphWhiteFacts W(int list, int top, int listW, int cValid, int cMeas, int cUse)
    {
        GrayGraphWhiteFacts f;
        f.listRamp = list != 0; f.sweepTopUsable = top != 0; f.listWhiteUsable = listW != 0;
        f.contrastValid = cValid != 0; f.contrastMeasured = cMeas != 0; f.contrastUsable = cUse != 0;
        return f;
    }
    static void ExpectWhite(const char * what, const GrayGraphWhiteFacts & f, GrayGraphWhiteSource want)
    {
        GrayGraphWhiteSource got = ChooseGrayGraphWhiteSource(f);
        if (got != want)
            Fail("T61 white, %s: %s, expected %s", what, WhiteName(got), WhiteName(want));
    }

    static void CheckWhite()
    {
        // A patch list: its 100% gray first, whatever else holds.
        ExpectWhite("list with its 100% gray", W(1, 1, 1, 1, 1, 1), GRAY_WHITE_LIST);
        ExpectWhite("list with its 100% gray, nothing else", W(1, 0, 1, 0, 0, 0), GRAY_WHITE_LIST);
        // ... else a measured, usable on/off white.
        ExpectWhite("list without 100%, measured contrast white", W(1, 0, 0, 1, 1, 1), GRAY_WHITE_CONTRAST);
        // ... never the sweep top, never the nominal white.
        ExpectWhite("list without 100%, sweep top usable only", W(1, 1, 0, 0, 0, 0), GRAY_WHITE_NONE);
        ExpectWhite("list without 100%, nominal contrast white", W(1, 0, 0, 1, 0, 1), GRAY_WHITE_NONE);
        ExpectWhite("list without 100%, measured white with Y <= 0", W(1, 0, 0, 1, 1, 0), GRAY_WHITE_NONE);
        ExpectWhite("list without 100%, nothing", W(1, 0, 0, 0, 0, 0), GRAY_WHITE_NONE);
        // The sweep: its top first.
        ExpectWhite("sweep with its top", W(0, 1, 0, 1, 1, 1), GRAY_WHITE_SWEEP_TOP);
        ExpectWhite("sweep with its top, nominal contrast white", W(0, 1, 0, 1, 0, 1), GRAY_WHITE_SWEEP_TOP);
        // ... else the on/off white as it is.
        ExpectWhite("sweep without top, measured contrast white", W(0, 0, 0, 1, 1, 1), GRAY_WHITE_CONTRAST);
        ExpectWhite("sweep without top, measured white with Y <= 0", W(0, 0, 0, 1, 1, 0), GRAY_WHITE_CONTRAST);
        ExpectWhite("sweep without top, never measured (new document)", W(0, 0, 0, 1, 0, 1), GRAY_WHITE_NOMINAL);
        ExpectWhite("sweep without top, invalid on/off white", W(0, 0, 0, 0, 0, 0), GRAY_WHITE_NONE);
        // A list 100% gray is not the sweep's white.
        ExpectWhite("sweep, list white usable but not drawn", W(0, 0, 1, 1, 0, 1), GRAY_WHITE_NOMINAL);

        // Properties over every combination of the six facts.
        for (int m = 0; m < 64; m++)
        {
            GrayGraphWhiteFacts f = W(m & 1, m & 2, m & 4, m & 8, m & 16, m & 32);
            GrayGraphWhiteSource s = ChooseGrayGraphWhiteSource(f);
            if (f.listRamp && (s == GRAY_WHITE_SWEEP_TOP || s == GRAY_WHITE_NOMINAL))
                Fail("T61 white, facts %d: a list ramp took %s", m, WhiteName(s));
            if (!f.listRamp && s == GRAY_WHITE_LIST)
                Fail("T61 white, facts %d: the sweep took the list's white", m);
            if (s == GRAY_WHITE_NOMINAL && f.contrastMeasured)
                Fail("T61 white, facts %d: a measured on/off white called nominal", m);
            if (s == GRAY_WHITE_CONTRAST && !f.contrastMeasured)
                Fail("T61 white, facts %d: an unmeasured on/off white called a reading", m);
        }
    }

    // bits: listRamp, overrideInEffect, docOverride, listBlackUsable, sweepBlackUsable,
    //       sweepBlackSynthetic, contrastValid, contrastSynthetic, contrastNominal
    static GrayGraphBlackFacts B(int list, int inEffect, int doc, int listB, int sweepB, int sweepSyn, int cValid, int cSyn, int cNom)
    {
        GrayGraphBlackFacts f;
        f.listRamp = list != 0; f.overrideInEffect = inEffect != 0; f.docOverride = doc != 0;
        f.listBlackUsable = listB != 0; f.sweepBlackUsable = sweepB != 0; f.sweepBlackSynthetic = sweepSyn != 0;
        f.contrastValid = cValid != 0; f.contrastSynthetic = cSyn != 0; f.contrastNominal = cNom != 0;
        return f;
    }
    static void ExpectBlack(const char * what, const GrayGraphBlackFacts & f, GrayGraphBlackSource want)
    {
        GrayGraphBlackSource got = ChooseGrayGraphBlackSource(f);
        if (got != want)
            Fail("T61 black, %s: %s, expected %s", what, BlackName(got), BlackName(want));
    }

    static void CheckBlack()
    {
        // A patch list without the override: its 0% gray first.
        ExpectBlack("list with its 0% gray", B(1, 0, 0, 1, 1, 0, 1, 0, 0), GRAY_BLACK_LIST);
        // The override in effect beats the list's 0% gray.
        ExpectBlack("list, document override", B(1, 1, 1, 1, 0, 0, 1, 0, 0), GRAY_BLACK_OVERRIDE);
        ExpectBlack("list, live preference only, synthetic sweep slot", B(1, 1, 0, 1, 1, 1, 1, 0, 0), GRAY_BLACK_OVERRIDE);
        ExpectBlack("list, live preference only, synthetic on/off black", B(1, 1, 0, 1, 0, 0, 1, 1, 0), GRAY_BLACK_OVERRIDE);
        // A list without a 0% gray falls to GetGrayScaleBlack's chain.
        ExpectBlack("list without 0%, measured contrast black", B(1, 0, 0, 0, 0, 0, 1, 0, 0), GRAY_BLACK_CONTRAST);
        ExpectBlack("list without 0%, nominal black", B(1, 0, 0, 0, 0, 0, 1, 0, 1), GRAY_BLACK_NOMINAL);
        ExpectBlack("list without 0%, invalid on/off black", B(1, 0, 0, 0, 0, 0, 0, 0, 0), GRAY_BLACK_NONE);
        // The sweep: the document's override first.
        ExpectBlack("sweep, document override", B(0, 1, 1, 0, 1, 0, 1, 0, 0), GRAY_BLACK_OVERRIDE);
        // ... else the 0% slot: a reading, or the override's synthetic black.
        ExpectBlack("sweep 0% reading", B(0, 0, 0, 0, 1, 0, 1, 0, 0), GRAY_BLACK_SWEEP_ZERO);
        ExpectBlack("sweep 0% reading, live preference on", B(0, 1, 0, 0, 1, 0, 1, 1, 0), GRAY_BLACK_SWEEP_ZERO);
        ExpectBlack("sweep 0% synthetic", B(0, 0, 0, 0, 1, 1, 1, 0, 0), GRAY_BLACK_OVERRIDE);
        // ... else the on/off black.
        ExpectBlack("sweep without 0%, contrast black", B(0, 0, 0, 0, 0, 0, 1, 0, 0), GRAY_BLACK_CONTRAST);
        ExpectBlack("sweep without 0%, synthetic on/off black", B(0, 0, 0, 0, 0, 0, 1, 1, 0), GRAY_BLACK_OVERRIDE);
        ExpectBlack("sweep without 0%, nominal black (new document)", B(0, 0, 0, 0, 0, 0, 1, 0, 1), GRAY_BLACK_NOMINAL);
        ExpectBlack("sweep without 0%, invalid on/off black", B(0, 0, 0, 0, 0, 0, 0, 0, 1), GRAY_BLACK_NONE);
        // A list 0% gray is not the sweep's black.
        ExpectBlack("sweep, list black usable but not drawn", B(0, 0, 0, 1, 0, 0, 1, 0, 0), GRAY_BLACK_CONTRAST);

        // Properties over every combination of the nine facts.
        for (int m = 0; m < 512; m++)
        {
            GrayGraphBlackFacts f = B(m & 1, m & 2, m & 4, m & 8, m & 16, m & 32, m & 64, m & 128, m & 256);
            GrayGraphBlackSource s = ChooseGrayGraphBlackSource(f);
            if (s == GRAY_BLACK_LIST && (!f.listRamp || f.overrideInEffect || !f.listBlackUsable))
                Fail("T61 black, facts %d: the list's 0%% gray taken out of turn", m);
            if (f.docOverride && s != GRAY_BLACK_OVERRIDE)
                Fail("T61 black, facts %d: the document's override lost to %s", m, BlackName(s));
            if (s == GRAY_BLACK_SWEEP_ZERO && (!f.sweepBlackUsable || f.sweepBlackSynthetic))
                Fail("T61 black, facts %d: the sweep's 0%% taken when it is not a reading", m);
            if (s == GRAY_BLACK_NONE && f.sweepBlackUsable)
                Fail("T61 black, facts %d: none with a usable sweep black", m);
        }
    }

    static void CheckDecimals()
    {
        struct { double y; int want; const char * text; } cases[] = {
            { 120.4375, 1, "120.4" }, { 100.0, 1, "100.0" }, { 99.99, 2, "99.99" }, { 10.0, 2, "10.00" },
            { 9.9990, 3, "9.999" }, { 1.0, 3, "1.000" }, { 0.0512, 4, "0.0512" }, { 0.0, 4, "0.0000" },
            { -0.25, 4, "-0.2500" }, { -250.0, 1, "-250.0" } };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        {
            int d = SummaryLuminanceDecimals(cases[i].y);
            char buf[64];
            sprintf_s(buf, "%.*f", d, cases[i].y);
            if (d != cases[i].want || strcmp(buf, cases[i].text) != 0)
                Fail("T61 decimals of %.17g: %d (\"%s\"), expected %d (\"%s\")", cases[i].y, d, buf, cases[i].want, cases[i].text);
        }
        // Just under each boundary: the rule is about the PRINTED number, so a
        // value that rounds up to 100, 10 or 1 prints with that boundary's
        // decimals ("100.0", not "100.00"); one that stays under keeps its own.
        struct { double y; int want; const char * text; } edges[] = {
            { 99.996, 1, "100.0" },    { 9.9996, 2, "10.00" },    { 0.99996, 3, "1.000" },
            { -99.996, 1, "-100.0" },  { -9.9996, 2, "-10.00" },  { -0.99996, 3, "-1.000" },
            { 99.994, 2, "99.99" },    { 9.9994, 3, "9.999" },    { 0.99994, 4, "0.9999" },
            { 99.9999999, 1, "100.0" }, { 0.00004, 4, "0.0000" } };
        for (size_t i = 0; i < sizeof(edges) / sizeof(edges[0]); i++)
        {
            int d = SummaryLuminanceDecimals(edges[i].y);
            char buf[64];
            sprintf_s(buf, "%.*f", d, edges[i].y);
            if (d != edges[i].want || strcmp(buf, edges[i].text) != 0)
                Fail("T61 decimals just under a boundary, %.17g: %d (\"%s\"), expected %d (\"%s\")", edges[i].y, d, buf, edges[i].want, edges[i].text);
        }
        const double inf = std::numeric_limits<double>::infinity();
        const double nan = std::numeric_limits<double>::quiet_NaN();
        if (SummaryLuminanceDecimals(inf) != 4 || SummaryLuminanceDecimals(nan) != 4)
            Fail("T61 decimals of a value that is not finite: %d / %d, expected 4 / 4", SummaryLuminanceDecimals(inf), SummaryLuminanceDecimals(nan));
    }

    static void CheckGammaShown()
    {
        // The ramp is the list's own (GRAY_RAMP_LIST): the gamma graph's gates.
        for (int type = 0; type <= 8; type++)
        {
            const bool lineDrawn = (type != 5 && type != 7);
            if (PatchListGammaShown(true, true, true, type) != lineDrawn)
                Fail("T61 gamma shown, fit and data, offset type %d: %d, expected %d", type, (int)PatchListGammaShown(true, true, true, type), (int)lineDrawn);
            if (PatchListGammaShown(true, false, true, type))
                Fail("T61 gamma shown without a fit, offset type %d", type);
            if (PatchListGammaShown(true, true, false, type))
                Fail("T61 gamma shown without a reading, offset type %d", type);
            if (PatchListGammaShown(true, false, false, type))
                Fail("T61 gamma shown with neither, offset type %d", type);
        }
        // A gray scale sweep supplies the ramp (GRAY_RAMP_SWEEP): its gamma
        // describes the sweep, so the list line never shows one, fit or not.
        for (int type = 0; type <= 8; type++)
            for (int fit = 0; fit <= 1; fit++)
                for (int data = 0; data <= 1; data++)
                    if (PatchListGammaShown(false, fit != 0, data != 0, type))
                        Fail("T61 gamma shown from a sweep ramp, fit %d data %d offset type %d", fit, data, type);
    }

    static void CheckUserSets()
    {
        CColor empty[4] = { noDataColor, noDataColor, noDataColor, noDataColor };
        CColor last[4] = { noDataColor, noDataColor, noDataColor, CColor(1.0, 2.0, 3.0) };
        CColor first[4] = { CColor(1.0, 2.0, 3.0), noDataColor, noDataColor, noDataColor };
        if (AnyValidReading(empty, 4))
            Fail("T61 any valid reading: four unmeasured slots count");
        if (!AnyValidReading(last, 4))
            Fail("T61 any valid reading: a reading in the last slot only is missed");
        if (!AnyValidReading(first, 4))
            Fail("T61 any valid reading: a reading in the first slot is missed");
        if (AnyValidReading(last, 3))
            Fail("T61 any valid reading: a slot past n counted");
        if (AnyValidReading(NULL, 4) || AnyValidReading(last, 0))
            Fail("T61 any valid reading: no readings counted");

        // The active set reads the band, every other set its stored readings.
        if (!UserSetSummaryListed(true, last, 4, NULL, 0))
            Fail("T61 user set: the active set's band reading missed");
        if (UserSetSummaryListed(true, empty, 4, first, 4))
            Fail("T61 user set: the active set listed from stale stored readings");
        if (!UserSetSummaryListed(false, empty, 4, last, 4))
            Fail("T61 user set: an inactive set's stored reading missed");
        if (UserSetSummaryListed(false, first, 4, empty, 4))
            Fail("T61 user set: an inactive set listed from the band");
        if (UserSetSummaryListed(false, first, 4, NULL, 0))
            Fail("T61 user set: an inactive set with no stored readings listed");

        struct { const char * name; bool empty; } names[] = {
            { "", true }, { " ", true }, { " \t\r\n", true }, { "skin tones", false }, { " a ", false }, { "set (2)", false } };
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
            if (PatchListNameIsEmpty(names[i].name) != names[i].empty)
                Fail("T61 name \"%s\": empty %d, expected %d", names[i].name, (int)!names[i].empty, (int)names[i].empty);
    }

    // SummaryUserText: the user's part of the Summary pane is what precedes the
    // generated lines the pane was last written with. A pane left showing an
    // older string than the document's current one (the generated lines
    // changed and the pane was not refreshed yet) must still give back only
    // what the user typed.
    static void CheckUserText()
    {
        const std::string user = "Projector, lamp at 500 h\r\n";
        const std::string genOld = "Patch lists: grays\r\nWhite: 100.0 cd/m\xB2 (gray scale 100%)\r\n";
        const std::string genNew = "Patch lists: grays\r\nWhite: 101.2 cd/m\xB2 (gray scale 100%)\r\n";
        struct { const char * what; std::string pane, shown, want; } cases[] = {
            { "current pane",                 user + genNew,          genNew, user },
            { "stale pane",                   user + genOld,          genOld, user },
            { "typed into a stale pane",      user + "x" + genOld,    genOld, user + "x" },
            { "generated lines edited",       user + genOld + "y",    genOld, user + genOld + "y" },
            { "only the generated lines",     genOld,                 genOld, "" },
            { "nothing generated",            user,                   "",     user },
            { "pane shorter than the string", "W",                    genOld, "W" },
            { "empty pane",                   "",                     genOld, "" } };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
        {
            const std::string got = SummaryUserText(cases[i].pane, cases[i].shown);
            if (got != cases[i].want)
                Fail("T61 user text, %s: \"%s\", expected \"%s\"", cases[i].what, got.c_str(), cases[i].want.c_str());
        }
        // Why the shown string and not the current one: stripping a stale pane
        // against the current string removes nothing, and the old generated
        // lines would be stored as the user's own text.
        if (SummaryUserText(user + genOld, genNew) != user + genOld)
            Fail("T61 user text: a stale pane stripped against the current string changed");
    }

    // 7. The Summary's white and black lines during a run of a patch list
    // (PrimarySet.h ChooseListReadings / BuildShownListGrayRamp, the ramp
    // CMeasure::GetGrayGraphRamp hands GetGrayGraphAnchorStr): this run's
    // readings only, so the black is this run's 0% gray or none from the list;
    // the white is this run's 100% gray once read, else the previous run's
    // stored one, else none from the list. Outside a run, the stored readings.
    // The ramp is the one GetGrayGraphRamp chooses (BuildGrayGraphRamp, with a
    // sweep that holds nothing), and the white carried from the previous run
    // is named as such (GRAY_WHITE_LIST_PREVIOUS).
    static void CheckRunSources()
    {
        // 10-bit legal: black, 50% gray, white.
        std::vector<CsvPatchRow> rows;
        rows.push_back(T60Ramp::Gray(64, 10, CSV_RANGE_LEGAL));
        rows.push_back(T60Ramp::Gray(502, 10, CSV_RANGE_LEGAL));
        rows.push_back(T60Ramp::Gray(940, 10, CSV_RANGE_LEGAL));
        const int n = (int)rows.size();
        const CColor oldB(0.05, 0.06, 0.07), oldM(20.0, 21.0, 22.0), oldW(80.0, 84.0, 90.0);
        const CColor newB(0.08, 0.09, 0.1), newM(22.0, 23.0, 24.0), newW(95.0, 100.0, 108.0);
        struct Step { bool run; bool prior; int filled; GrayGraphWhiteSource ws; double whiteY; GrayGraphBlackSource bs; double blackY; const char* what; };
        const Step steps[] = {
            { true,  true,  0, GRAY_WHITE_LIST_PREVIOUS, 84.0,  GRAY_BLACK_CONTRAST, -1.0, "re-run, nothing read" },
            { true,  true,  1, GRAY_WHITE_LIST_PREVIOUS, 84.0,  GRAY_BLACK_LIST,     0.09, "re-run, the black read" },
            { true,  true,  2, GRAY_WHITE_LIST_PREVIOUS, 84.0,  GRAY_BLACK_LIST,     0.09, "re-run, the 50% gray read" },
            { true,  true,  3, GRAY_WHITE_LIST, 100.0, GRAY_BLACK_LIST,     0.09, "re-run, the white read" },
            { false, true,  2, GRAY_WHITE_LIST, 84.0,  GRAY_BLACK_LIST,     0.06, "re-run's readings outside a run" },
            { true,  false, 2, GRAY_WHITE_NONE, -1.0,  GRAY_BLACK_LIST,     0.09, "first run before its white" },
            { true,  false, 3, GRAY_WHITE_LIST, 100.0, GRAY_BLACK_LIST,     0.09, "first run, the white read" },
            { true,  false, 0, GRAY_WHITE_NOMINAL, -1.0, GRAY_BLACK_CONTRAST, -1.0, "first run, nothing read (the sweep)" },
        };
        const CColor fill[3] = { newB, newM, newW };
        for (int s = 0; s < (int)(sizeof(steps) / sizeof(steps[0])); s++)
        {
            std::vector<CColor> stored(n, noDataColor), live(n, noDataColor);
            if (steps[s].prior)
            {
                stored[0] = oldB; stored[1] = oldM; stored[2] = oldW;
            }
            for (int i = 0; i < steps[s].filled; i++)
                live[i] = fill[i];
            const ListReadings shown = ChooseListReadings(steps[s].run, &live[0], n, &stored[0], n);
            GrayRamp ramp;
            const GrayRamp emptySweep;	// a document without a gray scale
            BuildGrayGraphRamp(emptySweep, false, true, &rows[0], n, shown, &stored[0], n, &ramp);
            // The facts as GetGrayGraphAnchorStr gathers them, with no on/off
            // white measured and a valid on/off black (the document's contrast).
            const bool listRamp = ramp.source == GRAY_RAMP_LIST;
            GrayGraphWhiteFacts wf;
            wf.listRamp = listRamp;
            wf.listWhiteUsable = GrayRampWhiteUsable(GrayRampWhite(ramp, noDataColor));
            wf.contrastValid = true;
            wf.listWhiteCarried = listRamp && GrayRampWhiteIsCarried(ramp);
            GrayGraphBlackFacts bf;
            bf.listRamp = listRamp;
            bf.listBlackUsable = GrayRampBlack(ramp, noDataColor).isValid();
            bf.contrastValid = true;
            const GrayGraphWhiteSource ws = ChooseGrayGraphWhiteSource(wf);
            const GrayGraphBlackSource bs = ChooseGrayGraphBlackSource(bf);
            if (ws != steps[s].ws)
                Fail("T61 run sources, %s: white %s, expected %s", steps[s].what, WhiteName(ws), WhiteName(steps[s].ws));
            if (bs != steps[s].bs)
                Fail("T61 run sources, %s: black %s, expected %s", steps[s].what, BlackName(bs), BlackName(steps[s].bs));
            if (steps[s].whiteY >= 0.0 && GrayRampWhite(ramp, noDataColor).GetY() != steps[s].whiteY)
                Fail("T61 run sources, %s: white Y %.17g, expected %.17g", steps[s].what, GrayRampWhite(ramp, noDataColor).GetY(), steps[s].whiteY);
            if (steps[s].blackY >= 0.0 && GrayRampBlack(ramp, noDataColor).GetY() != steps[s].blackY)
                Fail("T61 run sources, %s: black Y %.17g, expected %.17g", steps[s].what, GrayRampBlack(ramp, noDataColor).GetY(), steps[s].blackY);
        }
    }

    // 8. The wording of the white line when the patch list's 100% gray in use
    // is the previous run's (listWhiteCarried, GRAY_WHITE_LIST_PREVIOUS):
    // only for a list ramp whose 100% gray is usable and carried; the moment
    // the run reads its own white (not carried) it is GRAY_WHITE_LIST again;
    // the sweep and the fallbacks never take it, and the fact changes nothing
    // else.
    static GrayGraphWhiteFacts WC(int list, int top, int listW, int cValid, int cMeas, int cUse, int carried)
    {
        GrayGraphWhiteFacts f = W(list, top, listW, cValid, cMeas, cUse);
        f.listWhiteCarried = carried != 0;
        return f;
    }
    static void CheckCarriedWording()
    {
        ExpectWhite("list, previous run's 100% gray carried", WC(1, 0, 1, 0, 0, 0, 1), GRAY_WHITE_LIST_PREVIOUS);
        ExpectWhite("list, previous run's 100% gray carried, contrast measured", WC(1, 1, 1, 1, 1, 1, 1), GRAY_WHITE_LIST_PREVIOUS);
        ExpectWhite("list, this run's 100% gray", WC(1, 0, 1, 0, 0, 0, 0), GRAY_WHITE_LIST);
        ExpectWhite("list, carried flag but no usable white, contrast measured", WC(1, 0, 0, 1, 1, 1, 1), GRAY_WHITE_CONTRAST);
        ExpectWhite("list, carried flag but no usable white", WC(1, 0, 0, 0, 0, 0, 1), GRAY_WHITE_NONE);
        ExpectWhite("sweep, carried flag set", WC(0, 1, 1, 1, 1, 1, 1), GRAY_WHITE_SWEEP_TOP);
        ExpectWhite("sweep without top, carried flag set", WC(0, 0, 1, 1, 0, 1, 1), GRAY_WHITE_NOMINAL);
        for (int m = 0; m < 128; m++)
        {
            const GrayGraphWhiteFacts f = WC(m & 1, m & 2, m & 4, m & 8, m & 16, m & 32, m & 64);
            const GrayGraphWhiteSource s = ChooseGrayGraphWhiteSource(f);
            const bool wantPrev = f.listRamp && f.listWhiteUsable && f.listWhiteCarried;
            if ((s == GRAY_WHITE_LIST_PREVIOUS) != wantPrev)
                Fail("T61 carried wording, facts %d: %s", m, WhiteName(s));
            // Without the fact, everything else is the 6-fact rule.
            GrayGraphWhiteFacts g = f;
            g.listWhiteCarried = false;
            const GrayGraphWhiteSource s0 = ChooseGrayGraphWhiteSource(g);
            if (!wantPrev && s != s0)
                Fail("T61 carried wording, facts %d: the fact moved %s to %s", m, WhiteName(s0), WhiteName(s));
            if (wantPrev && s0 != GRAY_WHITE_LIST)
                Fail("T61 carried wording, facts %d: the previous run's white is not the list's (%s)", m, WhiteName(s0));
        }
    }
}

static void RunT61()
{
    printf("T61 summary sources...\n");
    T61Summary::CheckWhite();
    T61Summary::CheckBlack();
    T61Summary::CheckDecimals();
    T61Summary::CheckGammaShown();
    T61Summary::CheckUserSets();
    T61Summary::CheckUserText();
    T61Summary::CheckRunSources();
    T61Summary::CheckCarriedWording();
}

// T62: primaries and secondaries from a patch list (libHCFR/PrimarySet.h).
// Pure assertions, no golden files. Every expectation exact.
#include "../../libHCFR/PrimarySet.h"

namespace T62Prim
{
    struct Grid { int bits, range, black, white; const char* name; };
    static const Grid kGrids[4] = {
        { 8,  CSV_RANGE_FULL,  0,  255,  "8-bit full"  },
        { 8,  CSV_RANGE_LEGAL, 16, 235,  "8-bit legal" },
        { 10, CSV_RANGE_FULL,  0,  1023, "10-bit full" },
        { 10, CSV_RANGE_LEGAL, 64, 940,  "10-bit legal" },
    };
    static const char* kColor[6] = { "red", "green", "blue", "yellow", "cyan", "magenta" };

    static CsvPatchRow Row(int r, int g, int b, int bits, int range, int role = -1)
    { return T60Ramp::Row(r, g, b, bits, range, role); }

    // The row of color c (PatchLabelColor) with the lit channels at code `hi`
    // and the others at code `lo`.
    static CsvPatchRow ColorRow(int c, int hi, int lo, int bits, int range, int role = -1)
    {
        static const int lit[6][3] = { {1,0,0}, {0,1,0}, {0,0,1}, {1,1,0}, {0,1,1}, {1,0,1} };
        return Row(lit[c][0] ? hi : lo, lit[c][1] ? hi : lo, lit[c][2] ? hi : lo, bits, range, role);
    }

    static bool SameXYZ(const CColor& a, const CColor& b) { return T60Ramp::SameXYZ(a, b); }

    static ListPrimarySet Build(const std::vector<CsvPatchRow>& rows, const std::vector<CColor>& readings)
    {
        ListPrimarySet s;
        BuildListPrimarySet(rows.empty() ? NULL : &rows[0], (int)rows.size(),
                            readings.empty() ? NULL : &readings[0], (int)readings.size(), &s);
        return s;
    }

    static int Present(const ListPrimarySet& s)
    {
        int n = 0;
        for (int c = 0; c < 6; c++)
            n += s.entries[c].present ? 1 : 0;
        return n;
    }

    // 1. Each of the six colors found at 100% in all four bit/range cases, a
    // single reading unchanged; ramp steps, gray, saturation steps and other
    // rows around them are not taken.
    static void CheckSixAtFull()
    {
        for (int g = 0; g < 4; g++)
        {
            const Grid& G = kGrids[g];
            const int mid = (G.black + G.white) / 2;
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            int rowOf[6];
            for (int c = 0; c < 6; c++)
            {
                rows.push_back(ColorRow(c, mid, G.black, G.bits, G.range));	// a ramp step
                readings.push_back(CColor(90.0 + c, 90.0, 90.0));
                rowOf[c] = (int)rows.size();
                rows.push_back(ColorRow(c, G.white, G.black, G.bits, G.range));
                readings.push_back(CColor(10.0 + c, 20.0 + c, 30.0 + c));
                rows.push_back(ColorRow(c, G.white, mid, G.bits, G.range));	// a saturation step
                readings.push_back(CColor(80.0, 80.0 + c, 80.0));
            }
            rows.push_back(Row(G.white, G.white, G.white, G.bits, G.range));
            readings.push_back(CColor(95.0, 100.0, 108.0));
            rows.push_back(Row(G.white, mid, G.black, G.bits, G.range));	// other
            readings.push_back(CColor(70.0, 60.0, 5.0));

            const ListPrimarySet s = Build(rows, readings);
            for (int c = 0; c < 6; c++)
            {
                const PrimarySetEntry& e = s.entries[c];
                const CColor want(10.0 + c, 20.0 + c, 30.0 + c);
                if (!e.present || e.members != 1 || e.firstRow != rowOf[c] || !SameXYZ(e.reading, want))
                    Fail("T62 %s %s: present %d members %d row %d (want %d) Y %.17g (want %.17g)",
                         G.name, kColor[c], (int)e.present, e.members, e.firstRow, rowOf[c],
                         e.reading.GetY(), want.GetY());
            }
            if (!s.HasPrimary() || !s.HasSecondary())
                Fail("T62 %s: HasPrimary %d HasSecondary %d, expected 1 1", G.name, (int)s.HasPrimary(), (int)s.HasSecondary());
        }
    }

    // 2. A 75% primary alone gives no entry; nor does a ramp without its top.
    static void CheckLowerLevels()
    {
        for (int g = 0; g < 4; g++)
        {
            const Grid& G = kGrids[g];
            const int c75 = G.black + (G.white - G.black) * 3 / 4;
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(ColorRow(PATCH_COLOR_RED, c75, G.black, G.bits, G.range));
            readings.push_back(CColor(30.0, 15.0, 1.0));
            for (int k = 1; k <= 3; k++)	// a green ramp to 75%
            {
                rows.push_back(ColorRow(PATCH_COLOR_GREEN, G.black + (G.white - G.black) * k / 4, G.black, G.bits, G.range));
                readings.push_back(CColor(10.0 * k, 20.0 * k, 3.0 * k));
            }
            rows.push_back(ColorRow(PATCH_COLOR_CYAN, c75, G.black, G.bits, G.range));
            readings.push_back(CColor(20.0, 30.0, 40.0));
            const ListPrimarySet s = Build(rows, readings);
            if (Present(s) != 0 || s.HasPrimary() || s.HasSecondary())
                Fail("T62 %s lower levels: %d entries, HasPrimary %d HasSecondary %d, expected none",
                     G.name, Present(s), (int)s.HasPrimary(), (int)s.HasSecondary());
        }
    }

    // 3. Repeats are one signal, averaged; codes a legal list clamps onto
    // the white drive the same signal and join it.
    static void CheckRepeats()
    {
        const int L = CSV_RANGE_LEGAL;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        rows.push_back(Row(16, 16, 16, 8, L));          readings.push_back(CColor(0.1, 0.1, 0.1));
        rows.push_back(Row(235, 16, 16, 8, L));         readings.push_back(CColor(40.0, 20.0, 2.0));
        rows.push_back(Row(235, 235, 16, 8, L));        readings.push_back(CColor(70.0, 80.0, 10.0));
        rows.push_back(Row(235, 16, 16, 8, L));         readings.push_back(CColor(44.0, 22.0, 2.0));
        rows.push_back(Row(250, 3, 3, 8, L));           readings.push_back(CColor(54.0, 27.0, 5.0));	// clamps to 235,16,16
        const ListPrimarySet s = Build(rows, readings);
        const PrimarySetEntry& r = s.entries[PATCH_COLOR_RED];
        if (!r.present || r.members != 3 || r.firstRow != 1 || !SameXYZ(r.reading, CColor(46.0, 23.0, 3.0)))
            Fail("T62 repeats red: present %d members %d row %d XYZ %.17g %.17g %.17g, expected 1 3 1 46 23 3",
                 (int)r.present, r.members, r.firstRow, r.reading.GetX(), r.reading.GetY(), r.reading.GetZ());
        const PrimarySetEntry& y = s.entries[PATCH_COLOR_YELLOW];
        if (!y.present || y.members != 1 || !SameXYZ(y.reading, CColor(70.0, 80.0, 10.0)))
            Fail("T62 repeats yellow: present %d members %d Y %.17g, expected 1 1 80", (int)y.present, y.members, y.reading.GetY());
        if (Present(s) != 2)
            Fail("T62 repeats: %d entries, expected 2", Present(s));
    }

    // 4. A shuffled list gives bit-identical entries to the ordered one.
    static void CheckShuffled()
    {
        const int F = CSV_RANGE_FULL;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        // values chosen so a sum in another order rounds differently
        const double xs[4] = { 0.1, 0.2, 0.3, 1e16 };
        for (int k = 0; k < 4; k++)
        {
            rows.push_back(ColorRow(PATCH_COLOR_BLUE, 1023, 0, 10, F));
            readings.push_back(CColor(xs[k], 0.7 + xs[k], 3.0 * xs[k]));
            rows.push_back(ColorRow(PATCH_COLOR_MAGENTA, 1023, 0, 10, F));
            readings.push_back(CColor(xs[3 - k] * 2.0, xs[k], xs[k] + 0.05));
        }
        rows.push_back(ColorRow(PATCH_COLOR_BLUE, 512, 0, 10, F));
        readings.push_back(CColor(1.0, 1.0, 1.0));
        rows.push_back(Row(1023, 1023, 1023, 10, F));
        readings.push_back(CColor(95.0, 100.0, 108.0));

        const ListPrimarySet ordered = Build(rows, readings);
        static const int perm[10] = { 7, 2, 9, 0, 5, 3, 8, 1, 6, 4 };	// fixed, not random
        std::vector<CsvPatchRow> srows;
        std::vector<CColor> sreads;
        for (int i = 0; i < 10; i++)
        {
            srows.push_back(rows[perm[i]]);
            sreads.push_back(readings[perm[i]]);
        }
        const ListPrimarySet shuffled = Build(srows, sreads);
        if (Present(ordered) != 2 || !ordered.entries[PATCH_COLOR_BLUE].present || !ordered.entries[PATCH_COLOR_MAGENTA].present)
            Fail("T62 shuffled: ordered list gave %d entries, expected blue and magenta", Present(ordered));
        for (int c = 0; c < 6; c++)
        {
            const PrimarySetEntry& a = ordered.entries[c];
            const PrimarySetEntry& b = shuffled.entries[c];
            if (a.present != b.present || a.members != b.members || !SameXYZ(a.reading, b.reading))
                Fail("T62 shuffled %s: present %d/%d members %d/%d X %.17g/%.17g Y %.17g/%.17g Z %.17g/%.17g",
                     kColor[c], (int)a.present, (int)b.present, a.members, b.members,
                     a.reading.GetX(), b.reading.GetX(), a.reading.GetY(), b.reading.GetY(),
                     a.reading.GetZ(), b.reading.GetZ());
        }
        if (ordered.entries[PATCH_COLOR_BLUE].members != 4)
            Fail("T62 shuffled: blue averaged %d readings, expected 4", ordered.entries[PATCH_COLOR_BLUE].members);
    }

    // 5. Invalid readings are skipped; a color with only invalid ones has no entry.
    static void CheckInvalid()
    {
        const int F = CSV_RANGE_FULL;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        rows.push_back(ColorRow(PATCH_COLOR_RED, 255, 0, 8, F));     readings.push_back(noDataColor);
        rows.push_back(ColorRow(PATCH_COLOR_RED, 255, 0, 8, F));     readings.push_back(CColor(41.0, 21.0, 2.0));
        rows.push_back(ColorRow(PATCH_COLOR_GREEN, 255, 0, 8, F));   readings.push_back(noDataColor);
        rows.push_back(ColorRow(PATCH_COLOR_CYAN, 255, 0, 8, F));    // no reading: beyond the readings' count
        readings.resize(rows.size() - 1);
        const ListPrimarySet s = Build(rows, readings);
        const PrimarySetEntry& r = s.entries[PATCH_COLOR_RED];
        if (!r.present || r.members != 1 || r.firstRow != 1 || !SameXYZ(r.reading, CColor(41.0, 21.0, 2.0)))
            Fail("T62 invalid: red present %d members %d row %d Y %.17g, expected 1 1 1 21",
                 (int)r.present, r.members, r.firstRow, r.reading.GetY());
        if (s.entries[PATCH_COLOR_GREEN].present || s.entries[PATCH_COLOR_CYAN].present)
            Fail("T62 invalid: green present %d cyan present %d, expected 0 0",
                 (int)s.entries[PATCH_COLOR_GREEN].present, (int)s.entries[PATCH_COLOR_CYAN].present);
        if (s.entries[PATCH_COLOR_GREEN].reading.isValid())
            Fail("T62 invalid: green's reading is valid, expected noDataColor");
        ListPrimarySet none;
        BuildListPrimarySet(NULL, 0, NULL, 0, &none);
        if (Present(none) != 0)
            Fail("T62 invalid: empty input gave %d entries", Present(none));
    }

    // 6. Anchor, warm-up, interstitial and identification roles are skipped;
    // the CSV's -1, COLOR and VERIFICATION count.
    static void CheckRoles()
    {
        const int L = CSV_RANGE_LEGAL;
        const int skipped[4] = { PROVENANCE_ROLE_ANCHOR, PROVENANCE_ROLE_PREROLL,
                                 PROVENANCE_ROLE_INTERSTITIAL, PROVENANCE_ROLE_IDENTIFICATION };
        const int counted[3] = { PROVENANCE_ROLE_UNKNOWN, PROVENANCE_ROLE_COLOR, PROVENANCE_ROLE_VERIFICATION };
        for (int k = 0; k < 4; k++)
        {
            std::vector<CsvPatchRow> rows(1, ColorRow(PATCH_COLOR_GREEN, 940, 64, 10, L, skipped[k]));
            std::vector<CColor> readings(1, CColor(30.0, 60.0, 10.0));
            if (Present(Build(rows, readings)) != 0)
                Fail("T62 roles: role %d counted, expected skipped", skipped[k]);
        }
        for (int k = 0; k < 3; k++)
        {
            std::vector<CsvPatchRow> rows(1, ColorRow(PATCH_COLOR_GREEN, 940, 64, 10, L, counted[k]));
            std::vector<CColor> readings(1, CColor(30.0, 60.0, 10.0));
            if (!Build(rows, readings).entries[PATCH_COLOR_GREEN].present)
                Fail("T62 roles: role %d skipped, expected counted", counted[k]);
        }
        for (int c = 0; c < 6; c++)	// the row test against the wrong color
            if (PrimarySetRowCounts(ColorRow(c, 235, 16, 8, L), (c + 1) % 6))
                Fail("T62 roles: a %s row counts as %s", kColor[c], kColor[(c + 1) % 6]);
    }

    // 7. Extended range: a code above white is not 100%; the white code is.
    static void CheckExtended()
    {
        const int E = CSV_RANGE_EXTENDED;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        rows.push_back(ColorRow(PATCH_COLOR_RED, 254, 16, 8, E));      readings.push_back(CColor(50.0, 25.0, 3.0));
        rows.push_back(ColorRow(PATCH_COLOR_RED, 235, 16, 8, E));      readings.push_back(CColor(40.0, 20.0, 2.0));
        rows.push_back(ColorRow(PATCH_COLOR_CYAN, 1019, 64, 10, E));   readings.push_back(CColor(30.0, 50.0, 90.0));
        rows.push_back(ColorRow(PATCH_COLOR_YELLOW, 940, 64, 10, E));  readings.push_back(CColor(70.0, 80.0, 9.0));
        rows.push_back(ColorRow(PATCH_COLOR_BLUE, 235, 4, 8, E));      readings.push_back(CColor(15.0, 6.0, 80.0));	// others below black: other
        const ListPrimarySet s = Build(rows, readings);
        const PrimarySetEntry& r = s.entries[PATCH_COLOR_RED];
        if (!r.present || r.members != 1 || r.firstRow != 1 || !SameXYZ(r.reading, CColor(40.0, 20.0, 2.0)))
            Fail("T62 extended: red present %d members %d row %d Y %.17g, expected the 235 row alone (Y 20)",
                 (int)r.present, r.members, r.firstRow, r.reading.GetY());
        if (s.entries[PATCH_COLOR_CYAN].present)
            Fail("T62 extended: cyan over white (1019) taken as 100%%");
        if (!s.entries[PATCH_COLOR_YELLOW].present || s.entries[PATCH_COLOR_YELLOW].members != 1)
            Fail("T62 extended: yellow at 940 not taken");
        if (s.entries[PATCH_COLOR_BLUE].present)
            Fail("T62 extended: blue with channels below black taken");
        if (Present(s) != 2)
            Fail("T62 extended: %d entries, expected 2", Present(s));
    }

    // 8. The groups (the chooser itself is CheckShownChoice).
    static void CheckChooser()
    {
        // Primaries and secondaries are separate groups: a list with only
        // secondaries has no primary.
        std::vector<CsvPatchRow> rows(1, ColorRow(PATCH_COLOR_MAGENTA, 255, 0, 8, CSV_RANGE_FULL));
        std::vector<CColor> readings(1, CColor(50.0, 25.0, 60.0));
        const ListPrimarySet s = Build(rows, readings);
        if (s.HasPrimary() || !s.HasSecondary())
            Fail("T62 groups: magenta alone gives HasPrimary %d HasSecondary %d, expected 0 1",
                 (int)s.HasPrimary(), (int)s.HasSecondary());
    }

    // HDR10's run level, as Measure.cpp PrimaryPatchIRELevel gives it.
    static const double kHdr10Run = 50.22831;

    static ListPrimarySet BuildAt(const std::vector<CsvPatchRow>& rows, const std::vector<CColor>& readings, double level)
    {
        ListPrimarySet s;
        BuildListPrimarySetAtLevel(rows.empty() ? NULL : &rows[0], (int)rows.size(),
                                   readings.empty() ? NULL : &readings[0], (int)readings.size(), level, &s);
        return s;
    }

    static const char* ChoiceText(const PrimarySetChoice& c, char* buf, size_t n)
    {
        sprintf_s(buf, n, "source %d runLevelRows %d ref %d", (int)c.source, (int)c.runLevelRows, (int)c.referenceApplies);
        return buf;
    }

    static void ExpectChoice(const char* what, const PrimarySetChoice& got, PrimarySetSource source, bool runLevelRows, bool ref)
    {
        if (got.source != source || got.runLevelRows != runLevelRows || got.referenceApplies != ref)
        {
            char a[96], b[96];
            PrimarySetChoice want;
            want.source = source; want.runLevelRows = runLevelRows; want.referenceApplies = ref;
            Fail("T62 %s: %s, expected %s", what, ChoiceText(got, a, sizeof a), ChoiceText(want, b, sizeof b));
        }
    }

    // 9. Levels compared by 10-bit legal code: HDR10's run level is 504, and
    // the codes that drive it in each bit depth and range match it; the codes
    // beside them do not.
    static void CheckLevelCode()
    {
        if (PrimarySetLevelCode(kHdr10Run) != 504)
            Fail("T62 level code of %.17g: %d, expected 504", kHdr10Run, PrimarySetLevelCode(kHdr10Run));
        if (PrimarySetLevelCode(100.0) != 940 || PrimarySetLevelCode(0.0) != 64 || PrimarySetLevelCode(50.0) != 502)
            Fail("T62 level code of 100 / 0 / 50: %d / %d / %d, expected 940 / 64 / 502",
                 PrimarySetLevelCode(100.0), PrimarySetLevelCode(0.0), PrimarySetLevelCode(50.0));
        struct Case { int bits, range, code; bool match; };
        const Case cases[12] = {
            { 10, CSV_RANGE_LEGAL, 504, true  }, { 10, CSV_RANGE_LEGAL, 503, false }, { 10, CSV_RANGE_LEGAL, 505, false },
            { 8,  CSV_RANGE_LEGAL, 126, true  }, { 8,  CSV_RANGE_LEGAL, 125, false }, { 8,  CSV_RANGE_LEGAL, 127, false },
            { 8,  CSV_RANGE_FULL,  128, true  }, { 8,  CSV_RANGE_FULL,  127, false }, { 8,  CSV_RANGE_FULL,  129, false },
            { 10, CSV_RANGE_FULL,  514, true  }, { 10, CSV_RANGE_FULL,  513, false }, { 10, CSV_RANGE_FULL,  515, false },
        };
        for (int k = 0; k < 12; k++)
        {
            const Case& c = cases[k];
            const int black = (c.range == CSV_RANGE_FULL) ? 0 : 16 << (c.bits - 8);
            for (int col = 0; col < 6; col++)
            {
                const CsvPatchRow row = ColorRow(col, c.code, black, c.bits, c.range);
                if (PrimarySetRowCountsAtLevel(row, col, kHdr10Run) != c.match)
                    Fail("T62 level code: %s at %d-bit %s code %d (level %.17g, code %d) counts %d at the HDR10 run, expected %d",
                         kColor[col], c.bits, c.range == CSV_RANGE_FULL ? "full" : "legal", c.code, row.label.level,
                         PrimarySetLevelCode(row.label.level), (int)!c.match, (int)c.match);
                if (PrimarySetRowCountsAtLevel(row, (col + 1) % 6, kHdr10Run))
                    Fail("T62 level code: a %s row counts as %s", kColor[col], kColor[(col + 1) % 6]);
            }
        }
        // The role test applies at the run level as at 100%.
        if (PrimarySetRowCountsAtLevel(ColorRow(PATCH_COLOR_RED, 504, 64, 10, CSV_RANGE_LEGAL, PROVENANCE_ROLE_ANCHOR), PATCH_COLOR_RED, kHdr10Run))
            Fail("T62 level code: an anchor row counts at the HDR10 run");
        // A gray at the run level is no primary.
        if (PrimarySetRowCountsAtLevel(Row(504, 504, 504, 10, CSV_RANGE_LEGAL), PATCH_COLOR_RED, kHdr10Run))
            Fail("T62 level code: a gray at 504 counts as red");
    }

    // 10. A list with both levels: the run-level set takes only the run-level
    // rows, the 100% set only the 100% rows, in all four bit/range cases.
    static void CheckBothLevels()
    {
        const int runCode[4] = { 128, 126, 514, 504 };	// kGrids order
        for (int g = 0; g < 4; g++)
        {
            const Grid& G = kGrids[g];
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            for (int c = 0; c < 6; c++)
            {
                rows.push_back(ColorRow(c, G.white, G.black, G.bits, G.range));
                readings.push_back(CColor(60.0 + c, 70.0 + c, 80.0 + c));
                rows.push_back(ColorRow(c, runCode[g], G.black, G.bits, G.range));
                readings.push_back(CColor(6.0 + c, 7.0 + c, 8.0 + c));
            }
            const ListPrimarySet atRun = BuildAt(rows, readings, kHdr10Run);
            const ListPrimarySet full = Build(rows, readings);
            for (int c = 0; c < 6; c++)
            {
                const PrimarySetEntry& r = atRun.entries[c];
                if (!r.present || r.members != 1 || r.firstRow != 2 * c + 1 || !SameXYZ(r.reading, CColor(6.0 + c, 7.0 + c, 8.0 + c)))
                    Fail("T62 %s %s at the HDR10 run: present %d members %d row %d Y %.17g, expected 1 1 %d %.17g",
                         G.name, kColor[c], (int)r.present, r.members, r.firstRow, r.reading.GetY(), 2 * c + 1, 7.0 + c);
                const PrimarySetEntry& f = full.entries[c];
                if (!f.present || f.members != 1 || f.firstRow != 2 * c || !SameXYZ(f.reading, CColor(60.0 + c, 70.0 + c, 80.0 + c)))
                    Fail("T62 %s %s at 100%%: present %d members %d row %d Y %.17g, expected 1 1 %d %.17g",
                         G.name, kColor[c], (int)f.present, f.members, f.firstRow, f.reading.GetY(), 2 * c, 70.0 + c);
            }
        }
        // A list with only 100% rows has nothing at the run level, and one with
        // only run-level rows nothing at 100%.
        std::vector<CsvPatchRow> rows(1, ColorRow(PATCH_COLOR_GREEN, 940, 64, 10, CSV_RANGE_LEGAL));
        std::vector<CColor> readings(1, CColor(30.0, 60.0, 10.0));
        if (Present(BuildAt(rows, readings, kHdr10Run)) != 0)
            Fail("T62 a 100%% green counts at the HDR10 run");
        rows[0] = ColorRow(PATCH_COLOR_GREEN, 504, 64, 10, CSV_RANGE_LEGAL);
        if (Present(Build(rows, readings)) != 0)
            Fail("T62 a run-level green counts at 100%%");
        // Repeats at the run level are averaged, as at 100%.
        rows.push_back(ColorRow(PATCH_COLOR_GREEN, 126, 16, 8, CSV_RANGE_LEGAL));
        readings.push_back(CColor(34.0, 64.0, 14.0));
        const PrimarySetEntry& e = BuildAt(rows, readings, kHdr10Run).entries[PATCH_COLOR_GREEN];
        if (!e.present || e.members != 2 || e.firstRow != 0 || !SameXYZ(e.reading, CColor(32.0, 62.0, 12.0)))
            Fail("T62 run-level repeats: present %d members %d row %d Y %.17g, expected 1 2 0 62",
                 (int)e.present, e.members, e.firstRow, e.reading.GetY());
    }

    // 11. What a group shows, per bullet of the rule.
    static void CheckShownChoice()
    {
        const PrimarySetSource D = PRIMARY_SET_DEDICATED, L = PRIMARY_SET_LIST;
        // Not HDR10, a run of 100% pure channels: unchanged - the list's 100%
        // rows with references exactly when the dedicated measurement holds no
        // reading and the list has a 100% entry in the group (the behavior the
        // first chooser had), whatever the run-level flag says. A literal table.
        struct { int ded, run, full; PrimarySetSource want; } atFull[8] = {
            { 0, 0, 0, D }, { 0, 0, 1, L }, { 0, 1, 0, D }, { 0, 1, 1, L },
            { 1, 0, 0, D }, { 1, 0, 1, D }, { 1, 1, 0, D }, { 1, 1, 1, D } };
        for (int k = 0; k < 8; k++)
        {
            const PrimarySetChoice c = ChoosePrimarySetShown(atFull[k].ded != 0, atFull[k].run != 0, atFull[k].full != 0, 100.0, true);
            char what[96];
            sprintf_s(what, "shown, run 100%%, dedicated %d run-level %d full %d", atFull[k].ded, atFull[k].run, atFull[k].full);
            ExpectChoice(what, c, atFull[k].want, false, true);
        }
        // HDR10: rows at the run level count, with references; they win over
        // 100% rows.
        ExpectChoice("shown, HDR10, run-level and 100% rows", ChoosePrimarySetShown(false, true, true, kHdr10Run, true), L, true, true);
        ExpectChoice("shown, HDR10, run-level rows only", ChoosePrimarySetShown(false, true, false, kHdr10Run, true), L, true, true);
        // HDR10 and only 100% rows: drawn from them, without references.
        ExpectChoice("shown, HDR10, 100% rows only", ChoosePrimarySetShown(false, false, true, kHdr10Run, true), L, false, false);
        ExpectChoice("shown, HDR10, no rows", ChoosePrimarySetShown(false, false, false, kHdr10Run, true), D, false, true);
        // HDR10 with the dedicated run measured: the dedicated run, with references.
        for (int run = 0; run <= 1; run++)
            for (int full = 0; full <= 1; full++)
                ExpectChoice("shown, HDR10, dedicated measured", ChoosePrimarySetShown(true, run != 0, full != 0, kHdr10Run, true), D, false, true);
        // HDTVa / HDTVb and UHDTV3 / UHDTV4 (mixed channels): nothing from a
        // list, at either run level.
        const double levels[2] = { 100.0, kHdr10Run };
        for (int lv = 0; lv < 2; lv++)
            for (int run = 0; run <= 1; run++)
                for (int full = 0; full <= 1; full++)
                    ExpectChoice("shown, mixed channels", ChoosePrimarySetShown(false, run != 0, full != 0, levels[lv], false), D, false, true);
        // The run level is compared by code too: a level on the 100% code is a
        // 100% run, one on another code is not.
        ExpectChoice("shown, run 99.99%", ChoosePrimarySetShown(false, true, true, 99.99, true), L, false, true);
        ExpectChoice("shown, run 50.00% (code 502), 100% rows only", ChoosePrimarySetShown(false, false, true, 50.0, true), L, false, false);

        // The three things a group can show have three keys.
        PrimarySetChoice ded, full, run;
        full.source = L;
        run.source = L; run.runLevelRows = true;
        const int kd = PrimarySetShownKey(ded), kf = PrimarySetShownKey(full), kr = PrimarySetShownKey(run);
        if (kd == kf || kd == kr || kf == kr)
            Fail("T62 shown keys: dedicated %d, 100%% rows %d, run-level rows %d, expected three different", kd, kf, kr);
        if (PrimarySetShownKey(ChoosePrimarySetShown(false, false, true, kHdr10Run, true)) != kf
            || PrimarySetShownKey(ChoosePrimarySetShown(false, true, true, kHdr10Run, true)) != kr
            || PrimarySetShownKey(ChoosePrimarySetShown(true, true, true, kHdr10Run, true)) != kd)
            Fail("T62 shown keys: the chooser's choices do not map to their keys");
    }

    // 12. One HDR10 list, the groups chosen separately: run-level primaries are
    // shown with references, 100%-only secondaries without.
    static void CheckHdr10Groups()
    {
        const int L = CSV_RANGE_LEGAL;
        std::vector<CsvPatchRow> rows;
        std::vector<CColor> readings;
        for (int c = 0; c < 3; c++)
        {
            rows.push_back(ColorRow(c, 504, 64, 10, L));     readings.push_back(CColor(5.0 + c, 6.0 + c, 7.0 + c));
            rows.push_back(ColorRow(c, 940, 64, 10, L));     readings.push_back(CColor(50.0 + c, 60.0 + c, 70.0 + c));
        }
        for (int c = 3; c < 6; c++)
        {
            rows.push_back(ColorRow(c, 940, 64, 10, L));     readings.push_back(CColor(80.0 + c, 90.0 + c, 20.0 + c));
        }
        const ListPrimarySet atRun = BuildAt(rows, readings, kHdr10Run);
        const ListPrimarySet full = Build(rows, readings);
        const PrimarySetChoice p = ChoosePrimarySetShown(false, atRun.HasPrimary(), full.HasPrimary(), kHdr10Run, true);
        const PrimarySetChoice s = ChoosePrimarySetShown(false, atRun.HasSecondary(), full.HasSecondary(), kHdr10Run, true);
        ExpectChoice("HDR10 groups, primaries", p, PRIMARY_SET_LIST, true, true);
        ExpectChoice("HDR10 groups, secondaries", s, PRIMARY_SET_LIST, false, false);
        const ListPrimarySet& ps = p.runLevelRows ? atRun : full;
        const ListPrimarySet& ss = s.runLevelRows ? atRun : full;
        for (int c = 0; c < 3; c++)
            if (!SameXYZ(ps.entries[c].reading, CColor(5.0 + c, 6.0 + c, 7.0 + c)))
                Fail("T62 HDR10 groups: %s shows Y %.17g, expected the run-level %.17g", kColor[c], ps.entries[c].reading.GetY(), 6.0 + c);
        for (int c = 3; c < 6; c++)
            if (!SameXYZ(ss.entries[c].reading, CColor(80.0 + c, 90.0 + c, 20.0 + c)))
                Fail("T62 HDR10 groups: %s shows Y %.17g, expected the 100%% %.17g", kColor[c], ss.entries[c].reading.GetY(), 90.0 + c);
    }

    // 13. The main grid's primaries page (MainView display mode 1): what each
    // page column reads, which columns an edit may write, which rows are the
    // references', and the caption's note. Page columns 0..2 R,G,B, 3..5 Y,C,M,
    // 6 white, 7 black.
    static void ExpectPage(const char* what, const PrimarySetChoice& p, const PrimarySetChoice& s, const int expected[8])
    {
        for (int col = 0; col < 8; col++)
        {
            const int got = (int)PrimaryPageColumnSource(col, p, s);
            if (got != expected[col])
                Fail("T62 page %s: column %d reads %d, expected %d", what, col, got, expected[col]);
            const bool writes = PrimaryPageColumnWritesDedicated(col, p, s);
            if (writes != (expected[col] == PRIMARY_PAGE_DEDICATED))
                Fail("T62 page %s: column %d writes the dedicated measurement %d, expected %d",
                     what, col, (int)writes, (int)(expected[col] == PRIMARY_PAGE_DEDICATED));
        }
        // Outside the page: the dedicated measurement, writable, as before.
        const int outside[4] = { -1, 8, 9, 100 };
        for (int k = 0; k < 4; k++)
            if (PrimaryPageColumnSource(outside[k], p, s) != PRIMARY_PAGE_DEDICATED || !PrimaryPageColumnWritesDedicated(outside[k], p, s))
                Fail("T62 page %s: column %d outside the page is not the dedicated measurement", what, outside[k]);
    }

    static void CheckPrimaryPage()
    {
        const int D = PRIMARY_PAGE_DEDICATED, L = PRIMARY_PAGE_LIST, N = PRIMARY_PAGE_LIST_NO_REF;
        const double kSdr = 100.0;
        // Both groups measured by the dedicated run, at either run level: the
        // page reads the dedicated measurement everywhere, writable, no note.
        const PrimarySetChoice ded = ChoosePrimarySetShown(true, true, true, kSdr, true);
        const PrimarySetChoice dedHdr = ChoosePrimarySetShown(true, true, true, kHdr10Run, true);
        const int allD[8] = { D, D, D, D, D, D, D, D };
        ExpectPage("dedicated, SDR", ded, ded, allD);
        ExpectPage("dedicated, HDR10", dedHdr, dedHdr, allD);
        // A list-only document under SDR: both groups from the list, with
        // references; the white and the black stay the dedicated measurement's.
        const PrimarySetChoice listSdr = ChoosePrimarySetShown(false, false, true, kSdr, true);
        const int bothL[8] = { L, L, L, L, L, L, D, D };
        ExpectPage("list, SDR", listSdr, listSdr, bothL);
        // The groups separately: dedicated primaries, list secondaries, and the
        // reverse.
        const int secL[8] = { D, D, D, L, L, L, D, D };
        const int primL[8] = { L, L, L, D, D, D, D, D };
        ExpectPage("dedicated primaries, list secondaries", ded, listSdr, secL);
        ExpectPage("list primaries, dedicated secondaries", listSdr, ded, primL);
        // HDR10: run-level primaries with references, 100%-only secondaries
        // without (the HDR10 groups of check 12).
        const PrimarySetChoice runHdr = ChoosePrimarySetShown(false, true, true, kHdr10Run, true);
        const PrimarySetChoice fullHdr = ChoosePrimarySetShown(false, false, true, kHdr10Run, true);
        const int hdr[8] = { L, L, L, N, N, N, D, D };
        ExpectPage("HDR10, run-level primaries, 100% secondaries", runHdr, fullHdr, hdr);
        const int hdrBothN[8] = { N, N, N, N, N, N, D, D };
        ExpectPage("HDR10, 100% rows only", fullHdr, fullHdr, hdrBothN);
        // Mixed channels (HDTVa/b, UHDTV3/4): nothing from the list.
        const PrimarySetChoice mixed = ChoosePrimarySetShown(false, true, true, kSdr, false);
        ExpectPage("mixed channels", mixed, mixed, allD);
        // No list, no dedicated reading: the dedicated measurement, as before.
        const PrimarySetChoice none = ChoosePrimarySetShown(false, false, false, kSdr, true);
        ExpectPage("nothing measured", none, none, allD);

        // The rows the references make, without and with a data reference
        // document (whose dE and xy error take rows 5 and 6).
        const bool noRef[10] = { false, false, false, true, true, true, true, false, false, false };
        const bool withRef[10] = { false, false, false, true, true, false, false, true, true, false };
        for (int comp = 0; comp < 10; comp++)
        {
            if (PrimaryPageRowUsesReference(comp, false) != noRef[comp])
                Fail("T62 page row %d without a data reference: uses the reference %d, expected %d",
                     comp, (int)PrimaryPageRowUsesReference(comp, false), (int)noRef[comp]);
            if (PrimaryPageRowUsesReference(comp, true) != withRef[comp])
                Fail("T62 page row %d with a data reference: uses the reference %d, expected %d",
                     comp, (int)PrimaryPageRowUsesReference(comp, true), (int)withRef[comp]);
        }

        // The caption's note names the groups shown from a list, with or
        // without references.
        struct { const PrimarySetChoice* p; const PrimarySetChoice* s; int note; const char* what; } notes[] = {
            { &ded,     &ded,     PRIMARY_PAGE_NOTE_NONE,        "dedicated" },
            { &none,    &none,    PRIMARY_PAGE_NOTE_NONE,        "nothing measured" },
            { &listSdr, &ded,     PRIMARY_PAGE_NOTE_PRIMARIES,   "list primaries" },
            { &ded,     &listSdr, PRIMARY_PAGE_NOTE_SECONDARIES, "list secondaries" },
            { &listSdr, &listSdr, PRIMARY_PAGE_NOTE_BOTH,        "list, SDR" },
            { &runHdr,  &fullHdr, PRIMARY_PAGE_NOTE_BOTH,        "HDR10 groups" },
            { &mixed,   &mixed,   PRIMARY_PAGE_NOTE_NONE,        "mixed channels" },
        };
        for (int k = 0; k < (int)(sizeof(notes) / sizeof(notes[0])); k++)
        {
            const int got = (int)PrimaryPageSourceNote(*notes[k].p, *notes[k].s);
            if (got != notes[k].note)
                Fail("T62 page note %s: %d, expected %d", notes[k].what, got, notes[k].note);
        }
    }

    // 14. The white the shown primaries and secondaries are judged against:
    // the list's gray at the level HCFR's own run measures its white at (100%,
    // 50.22831% under HDR10), matched by PrimarySetLevelCode.
    static bool WhiteAt(const std::vector<CsvPatchRow>& rows, const std::vector<CColor>& readings, double level, CColor* out)
    {
        return BuildListWhiteAtLevel(rows.empty() ? NULL : &rows[0], (int)rows.size(),
                                     readings.empty() ? NULL : &readings[0], (int)readings.size(), level, out);
    }

    static void CheckShownWhite()
    {
        // The chooser: the list's white only with the prime white unmeasured, a
        // group shown from the list and a white in the list.
        for (int pm = 0; pm <= 1; pm++)
            for (int any = 0; any <= 1; any++)
                for (int has = 0; has <= 1; has++)
                {
                    const int got = (int)ChooseShownWhite(pm != 0, any != 0, has != 0);
                    const int expected = (!pm && any && has) ? SHOWN_WHITE_LIST : SHOWN_WHITE_CALLER;
                    if (got != expected)
                        Fail("T62 white chooser: prime measured %d, list group %d, list white %d gives %d, expected %d",
                             pm, any, has, got, expected);
                }

        // 100%: in every grid the 100% grays are averaged, the 50% gray and a
        // 100% red are not taken, and the white is the gray ramp's white bit for
        // bit.
        for (int g = 0; g < 4; g++)
        {
            const Grid& G = kGrids[g];
            const int mid = (G.black + G.white) / 2;
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Row(mid, mid, mid, G.bits, G.range));                 readings.push_back(CColor(40.0, 42.0, 44.0));
            rows.push_back(Row(G.white, G.white, G.white, G.bits, G.range));     readings.push_back(CColor(90.0, 100.0, 110.0));
            rows.push_back(ColorRow(PATCH_COLOR_RED, G.white, G.black, G.bits, G.range)); readings.push_back(CColor(50.0, 25.0, 5.0));
            rows.push_back(Row(G.white, G.white, G.white, G.bits, G.range));     readings.push_back(CColor(92.0, 102.0, 112.0));
            CColor w = noDataColor;
            if (!WhiteAt(rows, readings, 100.0, &w) || !SameXYZ(w, CColor(91.0, 101.0, 111.0)))
                Fail("T62 white %s at 100%%: Y %.17g, expected the average 101", G.name, w.GetY());
            GrayRamp ramp;
            BuildListGrayRamp(&rows[0], (int)rows.size(), &readings[0], (int)readings.size(), &ramp);
            const CColor rw = GrayRampWhite(ramp, noDataColor);
            if (!SameXYZ(w, rw) || w.GetX() != rw.GetX() || w.GetY() != rw.GetY() || w.GetZ() != rw.GetZ())
                Fail("T62 white %s at 100%%: Y %.17g, the gray ramp's white Y %.17g, expected identical", G.name, w.GetY(), rw.GetY());
        }

        // HDR10: the gray on the run level's code, in every grid (10-bit legal
        // 504, 8-bit legal 126, 8-bit full 128, 10-bit full 514); the 100% gray
        // of the same list is not taken, and is still the white at 100%.
        struct { int bits, range, code; const char* name; } hdr[4] = {
            { 10, CSV_RANGE_LEGAL, 504, "10-bit legal 504" }, { 8, CSV_RANGE_LEGAL, 126, "8-bit legal 126" },
            { 8,  CSV_RANGE_FULL,  128, "8-bit full 128" },   { 10, CSV_RANGE_FULL, 514, "10-bit full 514" },
        };
        for (int k = 0; k < 4; k++)
        {
            const int top = (hdr[k].bits == 8) ? (hdr[k].range == CSV_RANGE_LEGAL ? 235 : 255) : (hdr[k].range == CSV_RANGE_LEGAL ? 940 : 1023);
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Row(top, top, top, hdr[k].bits, hdr[k].range));                         readings.push_back(CColor(570.0, 600.0, 650.0));
            rows.push_back(Row(hdr[k].code, hdr[k].code, hdr[k].code, hdr[k].bits, hdr[k].range)); readings.push_back(CColor(89.0, 94.0, 102.0));
            CColor w = noDataColor;
            if (!WhiteAt(rows, readings, kHdr10Run, &w) || !SameXYZ(w, CColor(89.0, 94.0, 102.0)))
                Fail("T62 white %s at the HDR10 run level: Y %.17g, expected 94", hdr[k].name, w.GetY());
            if (!WhiteAt(rows, readings, 100.0, &w) || !SameXYZ(w, CColor(570.0, 600.0, 650.0)))
                Fail("T62 white %s at 100%%: Y %.17g, expected 600", hdr[k].name, w.GetY());
        }

        // Repeats at the run level are averaged, across grids on the same code.
        {
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            rows.push_back(Row(504, 504, 504, 10, CSV_RANGE_LEGAL)); readings.push_back(CColor(88.0, 93.0, 101.0));
            rows.push_back(Row(126, 126, 126, 8, CSV_RANGE_LEGAL));  readings.push_back(CColor(90.0, 95.0, 103.0));
            CColor w = noDataColor;
            if (!WhiteAt(rows, readings, kHdr10Run, &w) || !SameXYZ(w, CColor(89.0, 94.0, 102.0)))
                Fail("T62 white run-level repeats: Y %.17g, expected the average 94", w.GetY());
        }

        // Nothing at the level: the neighbors 503 and 505, a red on 504, a
        // skipped role, an invalid reading, a zero luminance. FALSE, and the
        // white handed in is untouched.
        {
            struct { CsvPatchRow row; CColor reading; const char* what; } none[6] = {
                { Row(503, 503, 503, 10, CSV_RANGE_LEGAL), CColor(89.0, 94.0, 102.0), "gray 503" },
                { Row(505, 505, 505, 10, CSV_RANGE_LEGAL), CColor(89.0, 94.0, 102.0), "gray 505" },
                { ColorRow(PATCH_COLOR_RED, 504, 64, 10, CSV_RANGE_LEGAL), CColor(40.0, 20.0, 2.0), "red 504" },
                { Row(504, 504, 504, 10, CSV_RANGE_LEGAL, PROVENANCE_ROLE_ANCHOR), CColor(89.0, 94.0, 102.0), "anchor gray 504" },
                { Row(504, 504, 504, 10, CSV_RANGE_LEGAL), noDataColor, "gray 504 without a reading" },
                { Row(504, 504, 504, 10, CSV_RANGE_LEGAL), CColor(0.0, 0.0, 0.0), "gray 504 reading zero" },
            };
            for (int k = 0; k < 6; k++)
            {
                std::vector<CsvPatchRow> rows(1, none[k].row);
                std::vector<CColor> readings(1, none[k].reading);
                CColor w(1.0, 2.0, 3.0);
                if (WhiteAt(rows, readings, kHdr10Run, &w) || !SameXYZ(w, CColor(1.0, 2.0, 3.0)))
                    Fail("T62 white: %s gives a white at the HDR10 run level (Y %.17g), expected none", none[k].what, w.GetY());
            }
            std::vector<CsvPatchRow> rows;
            std::vector<CColor> readings;
            CColor w(1.0, 2.0, 3.0);
            if (WhiteAt(rows, readings, 100.0, &w) || !SameXYZ(w, CColor(1.0, 2.0, 3.0)))
                Fail("T62 white: an empty list gives a white");
        }

        // The page's white column: the list's white makes column 6 a read-only
        // list column; without it the three-argument rule, unchanged.
        const PrimarySetChoice listSdr = ChoosePrimarySetShown(false, false, true, 100.0, true);
        const PrimarySetChoice ded = ChoosePrimarySetShown(true, true, true, 100.0, true);
        for (int col = -1; col < 9; col++)
        {
            const int plain = (int)PrimaryPageColumnSource(col, listSdr, listSdr);
            const int off = (int)PrimaryPageColumnSource(col, listSdr, listSdr, false);
            const int on = (int)PrimaryPageColumnSource(col, listSdr, listSdr, true);
            const int expectedOn = (col == 6) ? PRIMARY_PAGE_LIST : plain;
            if (off != plain || on != expectedOn)
                Fail("T62 page white column %d: without the list white %d (expected %d), with it %d (expected %d)",
                     col, off, plain, on, expectedOn);
            if (PrimaryPageColumnWritesDedicated(col, listSdr, listSdr, true) != (expectedOn == PRIMARY_PAGE_DEDICATED)
                || PrimaryPageColumnWritesDedicated(col, ded, ded, false) != PrimaryPageColumnWritesDedicated(col, ded, ded))
                Fail("T62 page white column %d: the write rule disagrees with the column it reads", col);
        }
        if (PrimaryPageColumnSource(6, listSdr, listSdr, true) != PRIMARY_PAGE_LIST || PrimaryPageColumnWritesDedicated(6, listSdr, listSdr, true)
            || PrimaryPageColumnSource(7, listSdr, listSdr, true) != PRIMARY_PAGE_DEDICATED || !PrimaryPageColumnWritesDedicated(7, listSdr, listSdr, true))
            Fail("T62 page: with the list's white, the white column must read the list read-only and the black stay dedicated");
    }

    // 15. A list without a white: the prime white unmeasured, a group from the
    // list, no gray at the run's white level, and the caller's own chain on no
    // measured white. No stand-in white, no dE.
    static void CheckNoWhite()
    {
        // The chooser, all sixteen cases.
        for (int pm = 0; pm <= 1; pm++)
            for (int any = 0; any <= 1; any++)
                for (int has = 0; has <= 1; has++)
                    for (int cm = 0; cm <= 1; cm++)
                    {
                        const int got = (int)ChooseShownWhite(pm != 0, any != 0, has != 0, cm != 0);
                        int expected = SHOWN_WHITE_CALLER;
                        if (!pm && any && has)
                            expected = SHOWN_WHITE_LIST;
                        else if (!pm && any && !has && !cm)
                            expected = SHOWN_WHITE_NONE;
                        if (got != expected)
                            Fail("T62 no white: chooser prime %d list group %d list white %d caller measured %d gives %d, expected %d",
                                 pm, any, has, cm, got, expected);
                        if (cm && got != (int)ChooseShownWhite(pm != 0, any != 0, has != 0))
                            Fail("T62 no white: the three-argument chooser differs from a measured caller white (%d %d %d)", pm, any, has);
                    }

        // The caller's chain: its first white when valid, else its fallback.
        for (int pv = 0; pv <= 1; pv++)
            for (int pmz = 0; pmz <= 1; pmz++)
                for (int fv = 0; fv <= 1; fv++)
                    for (int fm = 0; fm <= 1; fm++)
                    {
                        const bool expected = pv ? (pmz != 0) : (fv && fm);
                        if (CallerWhiteIsMeasured(pv != 0, pmz != 0, fv != 0, fm != 0) != expected)
                            Fail("T62 no white: caller chain prime valid %d measured %d fallback valid %d measured %d, expected %d",
                                 pv, pmz, fv, fm, (int)expected);
                    }

        // The page's columns.
        const int D = PRIMARY_PAGE_DEDICATED, N = PRIMARY_PAGE_LIST_NO_REF, X = PRIMARY_PAGE_LIST_NO_WHITE, Z = PRIMARY_PAGE_WHITE_NONE;
        const PrimarySetChoice listSdr = ChoosePrimarySetShown(false, false, true, 100.0, true);
        const PrimarySetChoice ded = ChoosePrimarySetShown(true, true, true, 100.0, true);
        const PrimarySetChoice runHdr = ChoosePrimarySetShown(false, true, true, kHdr10Run, true);
        const PrimarySetChoice fullHdr = ChoosePrimarySetShown(false, false, true, kHdr10Run, true);
        struct { const PrimarySetChoice* p; const PrimarySetChoice* s; int cols[8]; const char* what; } pages[4] = {
            { &listSdr, &listSdr, { X, X, X, X, X, X, Z, D }, "list, SDR" },
            { &ded,     &listSdr, { D, D, D, X, X, X, Z, D }, "dedicated primaries, list secondaries" },
            { &runHdr,  &fullHdr, { X, X, X, N, N, N, Z, D }, "HDR10 groups" },
            { &ded,     &ded,     { D, D, D, D, D, D, Z, D }, "dedicated (not a case the chooser gives)" },
        };
        for (int k = 0; k < 4; k++)
            for (int col = 0; col < 8; col++)
            {
                const int got = (int)PrimaryPageColumnSource(col, *pages[k].p, *pages[k].s, false, true);
                if (got != pages[k].cols[col])
                    Fail("T62 no white page %s: column %d reads %d, expected %d", pages[k].what, col, got, pages[k].cols[col]);
                if (PrimaryPageColumnWritesDedicated(col, *pages[k].p, *pages[k].s, false, true) != (pages[k].cols[col] == D))
                    Fail("T62 no white page %s: column %d write rule disagrees", pages[k].what, col);
                // The list's white wins over no white; without either, the plain rule.
                if (PrimaryPageColumnSource(col, *pages[k].p, *pages[k].s, true, true) != PrimaryPageColumnSource(col, *pages[k].p, *pages[k].s, true)
                    || PrimaryPageColumnSource(col, *pages[k].p, *pages[k].s, false, false) != PrimaryPageColumnSource(col, *pages[k].p, *pages[k].s))
                    Fail("T62 no white page %s: column %d, the white flags do not reduce to the earlier rules", pages[k].what, col);
            }

        // The rows the white makes, without and with a data reference document.
        const bool noRef[10] = { false, false, false, true, false, true, true, false, false, false };
        const bool withRef[10] = { false, false, false, true, false, true, false, true, true, false };
        for (int comp = 0; comp < 10; comp++)
        {
            if (PrimaryPageRowUsesWhite(comp, false) != noRef[comp] || PrimaryPageRowUsesWhite(comp, true) != withRef[comp])
                Fail("T62 no white: row %d uses the white %d / %d (data reference), expected %d / %d", comp,
                     (int)PrimaryPageRowUsesWhite(comp, false), (int)PrimaryPageRowUsesWhite(comp, true), (int)noRef[comp], (int)withRef[comp]);
            for (int dr = 0; dr <= 1; dr++)
            {
                const bool hd = dr != 0;
                const bool shown[5] = { true, true, !PrimaryPageRowUsesReference(comp, hd), !(hd ? withRef[comp] : noRef[comp]), false };
                for (int r = 0; r < 5; r++)
                    if (PrimaryPageRowShown((PrimaryPageColumnRead)r, comp, hd) != shown[r])
                        Fail("T62 no white: column kind %d row %d (data reference %d) shown %d, expected %d",
                             r, comp, dr, (int)PrimaryPageRowShown((PrimaryPageColumnRead)r, comp, hd), (int)shown[r]);
            }
        }
        // The xy error (4) stays in a no-white column; the dE (3) does not.
        if (!PrimaryPageRowShown(PRIMARY_PAGE_LIST_NO_WHITE, 4, false) || PrimaryPageRowShown(PRIMARY_PAGE_LIST_NO_WHITE, 3, false))
            Fail("T62 no white: a no-white column must keep its xy error and drop its dE");
    }

    // 16. Whether a shown group has a white: only a group from the list with
    // no white has none; a dedicated group always has one.
    static void CheckGroupWhite()
    {
        const PrimarySetChoice listSdr = ChoosePrimarySetShown(false, false, true, 100.0, true);
        const PrimarySetChoice fullHdr = ChoosePrimarySetShown(false, false, true, kHdr10Run, true);
        const PrimarySetChoice runHdr = ChoosePrimarySetShown(false, true, true, kHdr10Run, true);
        const PrimarySetChoice ded = ChoosePrimarySetShown(true, true, true, 100.0, true);
        struct { const PrimarySetChoice* c; const char* what; bool list; } groups[4] = {
            { &listSdr, "list, SDR", true }, { &fullHdr, "list, HDR10 100% rows (no references)", true },
            { &runHdr, "list, HDR10 run level", true }, { &ded, "dedicated", false },
        };
        const ShownWhiteSource ws[3] = { SHOWN_WHITE_CALLER, SHOWN_WHITE_LIST, SHOWN_WHITE_NONE };
        for (int g = 0; g < 4; g++)
            for (int w = 0; w < 3; w++)
            {
                const bool expected = !(groups[g].list && ws[w] == SHOWN_WHITE_NONE);
                if (PrimarySetHasWhite(*groups[g].c, ws[w]) != expected)
                    Fail("T62 group white: %s with white choice %d has a white %d, expected %d",
                         groups[g].what, (int)ws[w], (int)PrimarySetHasWhite(*groups[g].c, ws[w]), (int)expected);
            }
        // The HDR10 no-reference group keeps its white whenever one exists:
        // only the references are missing there.
        if (!PrimarySetHasWhite(fullHdr, SHOWN_WHITE_LIST) || !PrimarySetHasWhite(fullHdr, SHOWN_WHITE_CALLER) || fullHdr.referenceApplies)
            Fail("T62 group white: the HDR10 100%% rows must keep a white and lack the references");
    }

    // 17. The one white rule every view of the shown groups takes
    // (ChooseShownPrimaryWhite, CMeasure::GetShownPrimaryWhiteSource). With a
    // measured prime white, or no group from the list: the caller's own white.
    // Otherwise the list's white; else, when the run measures its white at
    // 100%, a white the document measured - the gray scale's 100% first, then
    // the on/off white; else none. A placeholder is never "measured": the
    // caller says so through the two flags. All 64 cases.
    static void CheckWhiteRule()
    {
        for (int k = 0; k < 64; k++)
        {
            const bool pm = (k & 1) != 0, any = (k & 2) != 0, has = (k & 4) != 0;
            const bool full = (k & 8) != 0, gray = (k & 16) != 0, onoff = (k & 32) != 0;
            ShownWhiteSource expected;
            if (pm || !any)
                expected = SHOWN_WHITE_CALLER;
            else if (has)
                expected = SHOWN_WHITE_LIST;
            else if (full && gray)
                expected = SHOWN_WHITE_GRAY_SCALE;
            else if (full && onoff)
                expected = SHOWN_WHITE_ON_OFF;
            else
                expected = SHOWN_WHITE_NONE;
            const ShownWhiteSource got = ChooseShownPrimaryWhite(pm, any, has, full, gray, onoff);
            if (got != expected)
                Fail("T62 white rule: prime measured %d, list group %d, list white %d, white level 100%% %d, gray scale %d,"
                     " on/off %d gives %d, expected %d", (int)pm, (int)any, (int)has, (int)full, (int)gray, (int)onoff,
                     (int)got, (int)expected);
        }
        // Which choices put a white of their own in place of the caller's.
        const ShownWhiteSource all[5] = { SHOWN_WHITE_CALLER, SHOWN_WHITE_LIST, SHOWN_WHITE_NONE, SHOWN_WHITE_GRAY_SCALE, SHOWN_WHITE_ON_OFF };
        const bool chosen[5] = { false, true, false, true, true };
        for (int w = 0; w < 5; w++)
            if (ShownWhiteIsChosen(all[w]) != chosen[w])
                Fail("T62 white rule: choice %d chosen %d, expected %d", (int)all[w], (int)ShownWhiteIsChosen(all[w]), (int)chosen[w]);
        // A group from the list has a white under every choice but none.
        const PrimarySetChoice listSdr = ChoosePrimarySetShown(false, false, true, 100.0, true);
        if (!PrimarySetHasWhite(listSdr, SHOWN_WHITE_GRAY_SCALE) || !PrimarySetHasWhite(listSdr, SHOWN_WHITE_ON_OFF))
            Fail("T62 white rule: a list group judged against the gray scale or on/off white has no white");
        // A chosen white is the white column's, read-only, as the list's is.
        const PrimarySetChoice ded = ChoosePrimarySetShown(true, true, true, 100.0, true);
        for (int w = 3; w < 5; w++)
        {
            const bool c = ShownWhiteIsChosen(all[w]);
            if (PrimaryPageColumnSource(6, listSdr, ded, c, all[w] == SHOWN_WHITE_NONE) != PRIMARY_PAGE_LIST
                || PrimaryPageColumnWritesDedicated(6, listSdr, ded, c, all[w] == SHOWN_WHITE_NONE))
                Fail("T62 white rule: choice %d does not make the white column the chosen white, read-only", (int)all[w]);
        }
    }

    // 18. A column of a list's 100% readings shown without references (HDR10)
    // beside a data reference document: the rows comparing it with the other
    // document (its dE and xy error, components 5 and 6) are empty too - they
    // would set the list's 100% readings against that document's run-level
    // primaries. Every other column kind keeps exactly PrimaryPageRowShown.
    static void CheckDataRefRows()
    {
        for (int r = 0; r < 5; r++)
            for (int comp = 0; comp < 10; comp++)
                for (int dr = 0; dr <= 1; dr++)
                {
                    const PrimaryPageColumnRead read = (PrimaryPageColumnRead)r;
                    const bool hd = dr != 0;
                    bool expected = PrimaryPageRowShown(read, comp, hd);
                    if (read == PRIMARY_PAGE_LIST_NO_REF && hd && (comp == 5 || comp == 6))
                        expected = false;
                    if (PrimaryPageCellShown(read, comp, hd) != expected)
                        Fail("T62 data reference rows: column kind %d row %d (data reference %d) shown %d, expected %d",
                             r, comp, dr, (int)PrimaryPageCellShown(read, comp, hd), (int)expected);
                }
        // Spelled out for the HDR10 100% column with a data reference: the
        // values and nothing else.
        const bool want[10] = { true, true, true, false, false, false, false, false, false, true };
        for (int comp = 0; comp < 10; comp++)
            if (PrimaryPageCellShown(PRIMARY_PAGE_LIST_NO_REF, comp, true) != want[comp])
                Fail("T62 data reference rows: HDR10 100%% column row %d shown %d, expected %d",
                     comp, (int)PrimaryPageCellShown(PRIMARY_PAGE_LIST_NO_REF, comp, true), (int)want[comp]);
    }

    // 19. The white a user list's own points are judged against
    // (ChooseListPointWhite): not a user list keeps the caller's white; a user
    // list under a special 75% standard takes its own 100% white, else a
    // measured on/off white, else none (a measured prime white, the gray scale
    // and the white level do not enter); else exactly the shown primaries'
    // rule with a group from the list - a measured prime white keeps the
    // caller's, then the list's own white, then (white level 100% only) the
    // gray scale's measured 100%, then a measured on/off white, else none. All
    // 128 cases, the expectation spelled out independently of
    // ChooseShownPrimaryWhite.
    static void CheckListPointWhite()
    {
        for (int k = 0; k < 128; k++)
        {
            const bool user = (k & 1) != 0, special = (k & 2) != 0, pm = (k & 4) != 0, has = (k & 8) != 0;
            const bool full = (k & 16) != 0, gray = (k & 32) != 0, onoff = (k & 64) != 0;
            ShownWhiteSource expected;
            if (!user)
                expected = SHOWN_WHITE_CALLER;
            else if (special)
                expected = has ? SHOWN_WHITE_LIST : (onoff ? SHOWN_WHITE_ON_OFF : SHOWN_WHITE_NONE);
            else if (pm)
                expected = SHOWN_WHITE_CALLER;
            else if (has)
                expected = SHOWN_WHITE_LIST;
            else if (full && gray)
                expected = SHOWN_WHITE_GRAY_SCALE;
            else if (full && onoff)
                expected = SHOWN_WHITE_ON_OFF;
            else
                expected = SHOWN_WHITE_NONE;
            const ShownWhiteSource got = ChooseListPointWhite(user, special, pm, has, full, gray, onoff);
            if (got != expected)
                Fail("T62 list point white: user list %d, special %d, prime measured %d, list white %d, white level 100%% %d,"
                     " gray scale %d, on/off %d gives %d, expected %d", (int)user, (int)special, (int)pm, (int)has,
                     (int)full, (int)gray, (int)onoff, (int)got, (int)expected);
            // The same white as the shown primaries whenever a group is shown
            // from the list (the agreement the views rely on).
            if (user && !special && got != ChooseShownPrimaryWhite(pm, true, has, full, gray, onoff))
                Fail("T62 list point white: case %d differs from the shown primaries' white", k);
        }
        // The field case: SDR, a user list with its own 100% white, no
        // primaries run: the list's white, as the primary markers get.
        if (ChooseListPointWhite(true, false, false, true, true, false, false) != SHOWN_WHITE_LIST)
            Fail("T62 list point white: SDR list with its own white does not get it");
        // HDR10 (white level 50.22831%): no list white at that level, a
        // measured gray scale and on/off white: none - they are 100% whites.
        if (ChooseListPointWhite(true, false, false, false, false, true, true) != SHOWN_WHITE_NONE)
            Fail("T62 list point white: HDR10 list without a run-level white falls back to a 100%% white");
        // A built-in color checker set keeps the caller's white even with a list white.
        if (ChooseListPointWhite(false, false, false, true, true, true, true) != SHOWN_WHITE_CALLER)
            Fail("T62 list point white: a built-in set does not keep the caller's white");

        // A user list under HDTVa / HDTVb, literally: list 100% white x
        // measured on/off white x measured (75%) prime white, with the gray
        // scale measured and the white level 75% (HDTVa) - neither enters.
        struct { bool has, onoff, pm; ShownWhiteSource expect; const char* what; } sp[] = {
            { false, false, false, SHOWN_WHITE_NONE,   "no list white, no on/off, no prime white" },
            { false, false, true,  SHOWN_WHITE_NONE,   "no list white, no on/off, a measured 75% prime white" },
            { false, true,  false, SHOWN_WHITE_ON_OFF, "no list white, a measured on/off white" },
            { false, true,  true,  SHOWN_WHITE_ON_OFF, "no list white, a measured on/off white and prime white" },
            { true,  false, false, SHOWN_WHITE_LIST,   "the list's 100% white, nothing else" },
            { true,  false, true,  SHOWN_WHITE_LIST,   "the list's 100% white and a measured prime white" },
            { true,  true,  false, SHOWN_WHITE_LIST,   "the list's 100% white and a measured on/off white" },
            { true,  true,  true,  SHOWN_WHITE_LIST,   "the list's 100% white, on/off and prime white" },
        };
        for (auto& r : sp)
            for (int full = 0; full < 2; full++)
            {
                const ShownWhiteSource got = ChooseListPointWhite(true, true, r.pm, r.has, full != 0, true, r.onoff);
                if (got != r.expect)
                    Fail("T62 list point white, special standard (white level 100%% %d): %s gives %d, expected %d",
                         full, r.what, (int)got, (int)r.expect);
            }
        // The field case: list I (black and six colors, no white or gray) under
        // Rec.709 (75%) in a new SDR document: no white at all, so no dE.
        if (ChooseListPointWhite(true, true, false, false, false, false, false) != SHOWN_WHITE_NONE)
            Fail("T62 list point white: a 75%% list with no white of its own and nothing measured gets a white");
        // A built-in color checker set under HDTVa / HDTVb keeps the caller's
        // white (the on/off chain), whatever else holds.
        if (ChooseListPointWhite(false, true, true, true, false, true, true) != SHOWN_WHITE_CALLER
            || ChooseListPointWhite(false, true, false, false, false, false, false) != SHOWN_WHITE_CALLER)
            Fail("T62 list point white: a built-in set under a special standard does not keep the caller's white");
    }

    // 20. The rows of the patch-list page the list point's white makes
    // (PatchListRowUsesWhite), spelled out for every layout: the dE always,
    // the data reference dE (5 with one), the luminance rows unless HDR10's
    // absolute ones. Relative luminance is exactly the primaries page's
    // PrimaryPageRowUsesWhite.
    static void CheckListPointRows()
    {
        const bool want[4][10] = {
            { false, false, false, true, false, true,  true,  false, false, false },	// no data ref, relative
            { false, false, false, true, false, false, false, false, false, false },	// no data ref, HDR10
            { false, false, false, true, false, true,  false, true,  true,  false },	// data ref, relative
            { false, false, false, true, false, true,  false, false, false, false },	// data ref, HDR10
        };
        for (int v = 0; v < 4; v++)
        {
            const bool hd = (v & 2) != 0, abs = (v & 1) != 0;
            for (int comp = 0; comp < 10; comp++)
            {
                const bool got = PatchListRowUsesWhite(comp, hd, abs);
                if (got != want[v][comp])
                    Fail("T62 list point rows: row %d (data reference %d, HDR10 %d) uses the white %d, expected %d",
                         comp, (int)hd, (int)abs, (int)got, (int)want[v][comp]);
                if (!abs && got != PrimaryPageRowUsesWhite(comp, hd))
                    Fail("T62 list point rows: row %d (data reference %d) differs from the primaries page", comp, (int)hd);
            }
        }
        // The RGB levels widget: empty only with no white, and not under HDR10.
        const ShownWhiteSource all[5] = { SHOWN_WHITE_CALLER, SHOWN_WHITE_LIST, SHOWN_WHITE_NONE, SHOWN_WHITE_GRAY_SCALE, SHOWN_WHITE_ON_OFF };
        for (int w = 0; w < 5; w++)
            for (int a = 0; a <= 1; a++)
            {
                const bool expected = (all[w] == SHOWN_WHITE_NONE) && a == 0;
                if (PatchListLevelsHidden(all[w], a != 0) != expected)
                    Fail("T62 list point levels: choice %d (HDR10 %d) hidden %d, expected %d",
                         (int)all[w], a, (int)PatchListLevelsHidden(all[w], a != 0), (int)expected);
            }
    }

    // 21. The list point white while a run of the list is in progress
    // (ChooseListPointWhiteBand / BuildListPointWhite): this run's live
    // readings once they hold a white at the level, else the stored readings
    // (the previous run), else none; outside a run the live readings are never
    // used. The chooser for all 8 cases, then the builder on a first run and a
    // re-run of one list, patch by patch.
    static void CheckListPointWhiteBand()
    {
        for (int k = 0; k < 8; k++)
        {
            const bool run = (k & 1) != 0, live = (k & 2) != 0, master = (k & 4) != 0;
            ListPointWhiteBand expected;
            if (run && live)
                expected = LIST_WHITE_BAND_LIVE;
            else if (master)
                expected = LIST_WHITE_BAND_MASTER;
            else
                expected = LIST_WHITE_BAND_NONE;
            const ListPointWhiteBand got = ChooseListPointWhiteBand(run, live, master);
            if (got != expected)
                Fail("T62 list white band: run %d, live white %d, stored white %d gives %d, expected %d",
                     (int)run, (int)live, (int)master, (int)got, (int)expected);
        }

        // A 10-bit legal list: 50% gray, 100% white, 100% red, 100% white.
        std::vector<CsvPatchRow> rows;
        rows.push_back(Row(502, 502, 502, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(940, 940, 940, 10, CSV_RANGE_LEGAL));
        rows.push_back(ColorRow(PATCH_COLOR_RED, 940, 64, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(940, 940, 940, 10, CSV_RANGE_LEGAL));
        const int n = (int)rows.size();
        const CColor kMid(20.0, 21.0, 22.0), kRed(41.0, 21.0, 2.0);
        const CColor kW1(95.0, 100.0, 108.0), kW2(97.0, 102.0, 110.0);
        const CColor kOld(80.0, 84.0, 90.0);
        const CColor kSentinel(1.0, 2.0, 3.0);
        struct Step { int filled; bool run; int band; const CColor* white; const char* what; };

        // First run in a new document: nothing stored. The live readings fill
        // in list order; the white is there from the first 100% gray read.
        {
            std::vector<CColor> master(n, noDataColor), live(n, noDataColor);
            const CColor fill[4] = { kMid, kW1, kRed, kW2 };
            const CColor avg(96.0, 101.0, 109.0);
            const Step steps[] = {
                { 0, true,  LIST_WHITE_BAND_NONE, NULL,  "first run, nothing read" },
                { 1, true,  LIST_WHITE_BAND_NONE, NULL,  "first run, the 50% gray read" },
                { 2, true,  LIST_WHITE_BAND_LIVE, &kW1,  "first run, the first white read" },
                { 3, true,  LIST_WHITE_BAND_LIVE, &kW1,  "first run, the red read" },
                { 4, true,  LIST_WHITE_BAND_LIVE, &avg,  "first run, both whites read" },
                { 4, false, LIST_WHITE_BAND_NONE, NULL,  "first run's live readings outside a run" },
            };
            for (int s = 0; s < (int)(sizeof(steps) / sizeof(steps[0])); s++)
            {
                for (int i = 0; i < n; i++)
                    live[i] = (i < steps[s].filled) ? fill[i] : noDataColor;
                CColor w = kSentinel;
                const int got = (int)BuildListPointWhite(&rows[0], n, &live[0], n, &master[0], n, steps[s].run, 100.0, &w);
                if (got != steps[s].band)
                    Fail("T62 list white band: %s gives band %d, expected %d", steps[s].what, got, steps[s].band);
                const CColor& want = steps[s].white ? *steps[s].white : kSentinel;
                if (!SameXYZ(w, want))
                    Fail("T62 list white band: %s gives Y %.17g, expected %.17g", steps[s].what, w.GetY(), want.GetY());
            }
        }

        // A re-run: the stored readings are the previous run's (white kOld).
        // Until this run reads a white the stored one stands; once it does,
        // this run's; outside a run the stored one, whatever the live array holds.
        {
            std::vector<CColor> master(n, noDataColor), live(n, noDataColor);
            master[0] = kMid; master[1] = kOld; master[2] = kRed; master[3] = kOld;
            const CColor fill[4] = { kMid, kW1, kRed, kW2 };
            const Step steps[] = {
                { 0, true,  LIST_WHITE_BAND_MASTER, &kOld, "re-run, nothing read" },
                { 1, true,  LIST_WHITE_BAND_MASTER, &kOld, "re-run, the 50% gray read" },
                { 2, true,  LIST_WHITE_BAND_LIVE,   &kW1,  "re-run, the first white read" },
                { 2, false, LIST_WHITE_BAND_MASTER, &kOld, "re-run's live readings outside a run" },
            };
            for (int s = 0; s < (int)(sizeof(steps) / sizeof(steps[0])); s++)
            {
                for (int i = 0; i < n; i++)
                    live[i] = (i < steps[s].filled) ? fill[i] : noDataColor;
                CColor w = kSentinel;
                const int got = (int)BuildListPointWhite(&rows[0], n, &live[0], n, &master[0], n, steps[s].run, 100.0, &w);
                if (got != steps[s].band)
                    Fail("T62 list white band: %s gives band %d, expected %d", steps[s].what, got, steps[s].band);
                if (!SameXYZ(w, *steps[s].white))
                    Fail("T62 list white band: %s gives Y %.17g, expected %.17g", steps[s].what, w.GetY(), steps[s].white->GetY());
            }
            // The live white is BuildListWhiteAtLevel's on the live readings, bit for bit.
            for (int i = 0; i < n; i++)
                live[i] = fill[i];
            CColor viaBand = noDataColor, direct = noDataColor;
            BuildListPointWhite(&rows[0], n, &live[0], n, &master[0], n, true, 100.0, &viaBand);
            WhiteAt(rows, live, 100.0, &direct);
            if (viaBand.GetX() != direct.GetX() || viaBand.GetY() != direct.GetY() || viaBand.GetZ() != direct.GetZ())
                Fail("T62 list white band: the live white Y %.17g is not BuildListWhiteAtLevel's %.17g", viaBand.GetY(), direct.GetY());
        }

        // No live array (NULL) during a run: the stored white.
        {
            std::vector<CColor> master(n, noDataColor);
            master[1] = kOld;
            CColor w = kSentinel;
            if (BuildListPointWhite(&rows[0], n, NULL, 0, &master[0], n, true, 100.0, &w) != LIST_WHITE_BAND_MASTER || !SameXYZ(w, kOld))
                Fail("T62 list white band: no live readings during a run does not give the stored white");
        }
    }

    // 22. When the patch-list page must take a full pass because the list
    // point white moved (ListPointWhiteChanged): a different source always;
    // the same chosen source only when X, Y or Z differ; never for two
    // sources that choose no white, whatever whites they carry.
    static void CheckListPointWhiteChanged()
    {
        const CColor a(95.0, 100.0, 108.0), b(95.0, 100.000001, 108.0), c(95.0, 100.0, 108.5), d(95.5, 100.0, 108.0);
        const ShownWhiteSource all[5] = { SHOWN_WHITE_CALLER, SHOWN_WHITE_LIST, SHOWN_WHITE_NONE, SHOWN_WHITE_GRAY_SCALE, SHOWN_WHITE_ON_OFF };
        for (int p = 0; p < 5; p++)
            for (int q = 0; q < 5; q++)
            {
                const bool chosen = all[q] == SHOWN_WHITE_LIST || all[q] == SHOWN_WHITE_GRAY_SCALE || all[q] == SHOWN_WHITE_ON_OFF;
                const CColor* others[4] = { &a, &b, &c, &d };
                for (int o = 0; o < 4; o++)
                {
                    const bool expected = (p != q) || (chosen && o != 0);
                    if (ListPointWhiteChanged(all[p], a, all[q], *others[o]) != expected)
                        Fail("T62 list white changed: source %d -> %d, white %d: %d, expected %d",
                             (int)all[p], (int)all[q], o, (int)!expected, (int)expected);
                }
            }
        // No white before and after (noDataColor both sides): unchanged.
        if (ListPointWhiteChanged(SHOWN_WHITE_NONE, noDataColor, SHOWN_WHITE_NONE, noDataColor))
            Fail("T62 list white changed: none to none reports a change");
    }

    // 24. The comparator's Driven codes for a column with no reference
    // (DrivenCodesFromStimulus): every code of every grid a list declares
    // (8 / 10 bit, full / legal / extended, and a legacy range -1 as legal)
    // comes back from its own stimulus (CsvCodeToPercent) exactly; a full-range
    // code is not read on the legal grid; other bit depths give nothing.
    static void CheckDrivenCodes()
    {
        const int ranges[4] = { CSV_RANGE_FULL, CSV_RANGE_LEGAL, CSV_RANGE_EXTENDED, -1 };
        for (int bi = 0; bi < 2; bi++)
        {
            const int bits = bi ? 10 : 8, maxCode = (1 << bits) - 1, k = 1 << (bits - 8);
            for (int ri = 0; ri < 4; ri++)
            {
                const int range = ranges[ri];
                // Legal and legacy grids clamp the stimulus to 0..100%, so only
                // their 16..235 codes come back; full and extended take every code.
                const int lo = (range == CSV_RANGE_LEGAL || range == -1) ? 16 * k : 0;
                const int hi = (range == CSV_RANGE_LEGAL || range == -1) ? 235 * k : maxCode;
                int bad = 0;
                for (int c = lo; c <= hi; c++)
                {
                    const double s[3] = { CsvCodeToPercent(c, bits, range), CsvCodeToPercent(hi - (c - lo), bits, range), CsvCodeToPercent(lo, bits, range) };
                    int out[3] = { -7, -7, -7 };
                    if (!DrivenCodesFromStimulus(s, bits, range, out) || out[0] != c || out[1] != hi - (c - lo) || out[2] != lo)
                    {
                        if (bad++ < 3)
                            Fail("T62 driven codes: %d-bit range %d code %d gives %d,%d,%d", bits, range, c, out[0], out[1], out[2]);
                    }
                }
            }
        }
        // 8-bit full 128 is 50.196%: on the legal grid that would be 126, not 128.
        const double half[3] = { CsvCodeToPercent(128, 8, CSV_RANGE_FULL), 0.0, 100.0 };
        int out[3] = { 0, 0, 0 };
        if (!DrivenCodesFromStimulus(half, 8, CSV_RANGE_FULL, out) || out[0] != 128 || out[1] != 0 || out[2] != 255)
            Fail("T62 driven codes: 8-bit full 128,0,255 gives %d,%d,%d", out[0], out[1], out[2]);
        // An extended 8-bit super-white (109.1%) is 255 on the legal slope.
        const double wtw[3] = { CsvCodeToPercent(255, 8, CSV_RANGE_EXTENDED), 100.0, 0.0 };
        if (!DrivenCodesFromStimulus(wtw, 8, CSV_RANGE_EXTENDED, out) || out[0] != 255 || out[1] != 235 || out[2] != 16)
            Fail("T62 driven codes: 8-bit extended 255,235,16 gives %d,%d,%d", out[0], out[1], out[2]);
        // Unknown or other bit depths: nothing, codes untouched.
        const int badBits[3] = { 0, 12, 16 };
        for (int b = 0; b < 3; b++)
        {
            int keep[3] = { -1, -2, -3 };
            if (DrivenCodesFromStimulus(half, badBits[b], CSV_RANGE_FULL, keep) || keep[0] != -1 || keep[1] != -2 || keep[2] != -3)
                Fail("T62 driven codes: %d-bit gives codes", badBits[b]);
        }
    }

    // 23. The RGB levels widget's dE alone empty (PatchListLevelsDEHidden):
    // only with no white under HDR10, where the bars are absolute; never
    // together with the whole widget empty (PatchListLevelsHidden), and with
    // no white exactly one of the two holds.
    static void CheckListPointLevelsDE()
    {
        const ShownWhiteSource all[5] = { SHOWN_WHITE_CALLER, SHOWN_WHITE_LIST, SHOWN_WHITE_NONE, SHOWN_WHITE_GRAY_SCALE, SHOWN_WHITE_ON_OFF };
        for (int w = 0; w < 5; w++)
            for (int a = 0; a <= 1; a++)
            {
                const bool expected = (all[w] == SHOWN_WHITE_NONE) && a == 1;
                const bool got = PatchListLevelsDEHidden(all[w], a != 0);
                if (got != expected)
                    Fail("T62 list point levels dE: choice %d (HDR10 %d) dE hidden %d, expected %d",
                         (int)all[w], a, (int)got, (int)expected);
                const bool whole = PatchListLevelsHidden(all[w], a != 0);
                if (got && whole)
                    Fail("T62 list point levels dE: choice %d (HDR10 %d) hides the dE and the whole widget", (int)all[w], a);
                if (all[w] == SHOWN_WHITE_NONE && got == whole)
                    Fail("T62 list point levels dE: no white (HDR10 %d) gives dE hidden %d and widget hidden %d", a, (int)got, (int)whole);
            }
    }

    // 25. The white a user list point's dE is normalized by outside the main
    // grid - the 3D viewer, the PDF report and the CSV/XLS sheet
    // (ListPointDEWhiteY). SHOWN_WHITE_CALLER: the caller's own white, bit for
    // bit, whatever the chosen white holds; a chosen white: its Y, whatever the
    // caller's; no white, or a chosen white with no positive Y: FALSE and the
    // white untouched. Every built-in set and a measured prime white reach
    // SHOWN_WHITE_CALLER through ChooseListPointWhite, so keep their white.
    static void CheckListPointDEWhite()
    {
        const double kUntouched = -12345.678;
        const CColor listWhite(95.25, 87.5, 101.75);
        const double callers[4] = { 101.3, 0.0, -1.0, 1e-300 };
        for (int c = 0; c < 4; c++)
        {
            double y = kUntouched;
            if (!ListPointDEWhiteY(SHOWN_WHITE_CALLER, listWhite, callers[c], &y) || y != callers[c])
                Fail("T62 list point dE white: caller white %.17g gives %.17g, expected it unchanged", callers[c], y);
            const ShownWhiteSource chosen[3] = { SHOWN_WHITE_LIST, SHOWN_WHITE_GRAY_SCALE, SHOWN_WHITE_ON_OFF };
            for (int w = 0; w < 3; w++)
            {
                y = kUntouched;
                if (!ListPointDEWhiteY(chosen[w], listWhite, callers[c], &y) || y != 87.5)
                    Fail("T62 list point dE white: choice %d (caller %.17g) gives %.17g, expected the chosen 87.5", (int)chosen[w], callers[c], y);
                const CColor noY[2] = { CColor(95.0, 0.0, 108.0), noDataColor };
                for (int z = 0; z < 2; z++)
                {
                    y = kUntouched;
                    if (ListPointDEWhiteY(chosen[w], noY[z], callers[c], &y) || y != kUntouched)
                        Fail("T62 list point dE white: choice %d with a white of no Y (%d) gives a white %.17g", (int)chosen[w], z, y);
                }
            }
            y = kUntouched;
            if (ListPointDEWhiteY(SHOWN_WHITE_NONE, listWhite, callers[c], &y) || y != kUntouched)
                Fail("T62 list point dE white: no white (caller %.17g) gives a white %.17g", callers[c], y);
        }
        // Built-in sets (under any standard, HDTVa/HDTVb included) and a
        // measured prime white under a plain standard: the caller's white, for
        // every other fact.
        for (int f = 0; f < 64; f++)
        {
            const bool has = (f & 1) != 0, full = (f & 2) != 0, gray = (f & 4) != 0, onoff = (f & 8) != 0;
            const bool fixedCases[3][3] = { { false, false, (f & 16) != 0 }, { false, true, (f & 16) != 0 }, { true, false, true } };
            for (int k = 0; k < 3; k++)
            {
                const ShownWhiteSource ws = ChooseListPointWhite(fixedCases[k][0], fixedCases[k][1], fixedCases[k][2], has, full, gray, onoff);
                double y = kUntouched;
                if (!ListPointDEWhiteY(ws, listWhite, 101.3, &y) || y != 101.3)
                    Fail("T62 list point dE white: case %d facts %d gives %.17g, expected the caller's 101.3", k, f, y);
            }
            // A user list under HDTVa/HDTVb, a measured prime white or not: never
            // the caller's white. The chosen white's Y (the list's 100% white or
            // the on/off white) when there is one, else no white at all.
            for (int pm = 0; pm < 2; pm++)
            {
                const ShownWhiteSource ws = ChooseListPointWhite(true, true, pm != 0, has, full, gray, onoff);
                double y = kUntouched;
                const bool ok = ListPointDEWhiteY(ws, listWhite, 101.3, &y);
                if (has || onoff)
                {
                    if (!ok || y != 87.5)
                        Fail("T62 list point dE white: special standard, prime %d, facts %d gives %.17g, expected the chosen 87.5", pm, f, y);
                }
                else if (ok || y != kUntouched)
                    Fail("T62 list point dE white: special standard, prime %d, facts %d gives a white %.17g, expected none", pm, f, y);
            }
        }
    }

    // 26. Which readings the list's views read (ChooseListReadings) and what
    // the gray ramp and the primary set built from them hold during a re-run
    // of one list, patch by patch (BuildShownListGrayRamp, BuildListPrimarySet):
    // during the run this run's readings only - a row it has not read has
    // nothing, never the previous run's reading - and the white alone the
    // previous run's until this run reads one, carried, never a point; outside
    // a run the stored readings, with nothing carried.
    static void CheckListReadings()
    {
        const CColor a(1.0, 2.0, 3.0), b(4.0, 5.0, 6.0);
        const CColor live[2] = { a, a }, stored[3] = { b, b, b };
        struct Case { bool run; const CColor* live; int nLive; bool wantRun; const char* what; };
        const Case cases[] = {
            { true,  live, 2, true,  "a run with live readings" },
            { true,  live, 0, false, "a run with no live readings" },
            { true,  NULL, 2, false, "a run with no live array" },
            { false, live, 2, false, "outside a run" },
        };
        for (int c = 0; c < (int)(sizeof(cases) / sizeof(cases[0])); c++)
        {
            const ListReadings r = ChooseListReadings(cases[c].run, cases[c].live, cases[c].nLive, stored, 3);
            const CColor* want = cases[c].wantRun ? live : stored;
            const int wantN = cases[c].wantRun ? 2 : 3;
            if (r.run != cases[c].wantRun || r.readings != want || r.count != wantN)
                Fail("T62 list readings: %s gives run %d count %d (%s), expected run %d count %d (%s)", cases[c].what,
                     (int)r.run, r.count, r.readings == live ? "live" : r.readings == stored ? "stored" : "other",
                     (int)cases[c].wantRun, wantN, cases[c].wantRun ? "live" : "stored");
        }
        {
            const ListReadings r = ChooseListReadings(false, NULL, 0, NULL, 0);
            if (r.run || r.readings != NULL || r.count != 0)
                Fail("T62 list readings: nothing stored outside a run gives readings");
        }

        // A 10-bit legal list: black, 50% gray, white, red, green.
        std::vector<CsvPatchRow> rows;
        rows.push_back(Row(64, 64, 64, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(502, 502, 502, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(940, 940, 940, 10, CSV_RANGE_LEGAL));
        rows.push_back(ColorRow(PATCH_COLOR_RED, 940, 64, 10, CSV_RANGE_LEGAL));
        rows.push_back(ColorRow(PATCH_COLOR_GREEN, 940, 64, 10, CSV_RANGE_LEGAL));
        const int n = (int)rows.size();
        const CColor oldRow[5] = { CColor(0.05, 0.06, 0.07), CColor(20.0, 21.0, 22.0), CColor(80.0, 84.0, 90.0), CColor(35.0, 18.0, 1.5), CColor(30.0, 60.0, 9.0) };
        const CColor newRow[5] = { CColor(0.08, 0.09, 0.1), CColor(22.0, 23.0, 24.0), CColor(95.0, 100.0, 108.0), CColor(41.0, 21.0, 2.0), CColor(36.0, 72.0, 12.0) };
        const CColor kSentinel(7.0, 8.0, 9.0);
        for (int prior = 0; prior <= 1; prior++)
        {
            std::vector<CColor> st(n, noDataColor), lv(n, noDataColor);
            if (prior)
                for (int i = 0; i < n; i++)
                    st[i] = oldRow[i];
            for (int filled = 0; filled <= n + 1; filled++)
            {
                const bool run = filled <= n;	// filled n + 1: the same readings outside a run
                for (int i = 0; i < n; i++)
                    lv[i] = (i < filled) ? newRow[i] : noDataColor;
                const ListReadings shown = ChooseListReadings(run, &lv[0], n, &st[0], n);
                // What the views read, row by row.
                for (int i = 0; i < n; i++)
                {
                    const CColor& want = run ? ((i < filled) ? newRow[i] : noDataColor) : st[i];
                    if (shown.readings[i].isValid() != want.isValid() || (want.isValid() && !SameXYZ(shown.readings[i], want)))
                        Fail("T62 list readings: prior %d, %d read (run %d), row %d is Y %.17g (valid %d), expected Y %.17g (valid %d)",
                             prior, filled, (int)run, i, shown.readings[i].GetY(), (int)shown.readings[i].isValid(), want.GetY(), (int)want.isValid());
                }
                // The gray ramp: this run's grays only; the white this run's once
                // read, else the stored one carried (re-run), else none.
                GrayRamp ramp;
                BuildShownListGrayRamp(&rows[0], n, shown, &st[0], n, &ramp);
                const int readGrays = run ? (filled < 3 ? filled : 3) : (prior ? 3 : 0);
                if ((int)ramp.points.size() != readGrays)
                    Fail("T62 list readings: prior %d, %d read (run %d), %d gray points, expected %d", prior, filled, (int)run, (int)ramp.points.size(), readGrays);
                for (int p = 0; p < (int)ramp.points.size(); p++)
                {
                    const CColor& want = run ? newRow[ramp.points[p].firstRow] : st[ramp.points[p].firstRow];
                    if (!SameXYZ(ramp.points[p].reading, want))
                        Fail("T62 list readings: prior %d, %d read (run %d), gray point %d is Y %.17g, expected Y %.17g",
                             prior, filled, (int)run, p, ramp.points[p].reading.GetY(), want.GetY());
                }
                const bool runWhite = run && filled >= 3;
                const CColor* wantWhite = runWhite ? &newRow[2] : (prior ? &oldRow[2] : NULL);
                const CColor white = GrayRampWhite(ramp, kSentinel);
                if (!SameXYZ(white, wantWhite ? *wantWhite : kSentinel))
                    Fail("T62 list readings: prior %d, %d read (run %d), gray white Y %.17g, expected %.17g",
                         prior, filled, (int)run, white.GetY(), wantWhite ? wantWhite->GetY() : kSentinel.GetY());
                const bool wantCarried = run && !runWhite && prior;
                if (ramp.carriedWhite.isValid() != wantCarried || (wantCarried && !SameXYZ(ramp.carriedWhite, oldRow[2])))
                    Fail("T62 list readings: prior %d, %d read (run %d), carried white valid %d, expected %d",
                         prior, filled, (int)run, (int)ramp.carriedWhite.isValid(), (int)wantCarried);
                // The primary set: this run's red and green once read, never the
                // previous run's while the run is in progress.
                ListPrimarySet set;
                BuildListPrimarySet(&rows[0], n, shown.readings, shown.count, &set);
                for (int c = 0; c < 2; c++)
                {
                    const int row = 3 + c;
                    const bool has = run ? (filled > row) : (prior != 0);
                    const CColor& want = run ? newRow[row] : oldRow[row];
                    if (set.entries[c].present != has || (has && !SameXYZ(set.entries[c].reading, want)))
                        Fail("T62 list readings: prior %d, %d read (run %d), %s present %d Y %.17g, expected present %d Y %.17g",
                             prior, filled, (int)run, kColor[c], (int)set.entries[c].present, set.entries[c].reading.GetY(), (int)has, has ? want.GetY() : 0.0);
                }
            }
        }
        // A stored white without light is never carried.
        {
            std::vector<CColor> st(n, noDataColor), lv(n, noDataColor);
            st[2] = CColor(80.0, 0.0, 90.0);
            lv[1] = newRow[1];
            GrayRamp ramp;
            BuildShownListGrayRamp(&rows[0], n, ChooseListReadings(true, &lv[0], n, &st[0], n), &st[0], n, &ramp);
            if (ramp.carriedWhite.isValid() || !SameXYZ(GrayRampWhite(ramp, kSentinel), kSentinel))
                Fail("T62 list readings: a stored white with Y 0 was carried");
        }
    }

    // 27. When the CIE chart's realtime pass during a run must be a full render
    // (ShownPrimaryStateChanged): a group's source key, a color's validity or
    // (both valid) any of its X, Y, Z bit for bit, or the white as
    // ListPointWhiteChanged judges it; two invalid colors are the same.
    static void CheckShownPrimaryState()
    {
        ShownPrimaryState base;
        base.primKey = 1; base.secKey = 2;
        for (int i = 0; i < 3; i++)
        {
            base.primaries[i] = CColor(40.0 + i, 20.0 + i, 2.0 + i);
            base.secondaries[i] = CColor(70.0 + i, 80.0 + i, 10.0 + i);
        }
        base.whiteSource = SHOWN_WHITE_LIST;
        base.white = CColor(95.0, 100.0, 108.0);
        if (ShownPrimaryStateChanged(base, base))
            Fail("T62 shown state: an identical state changed");
        {
            ShownPrimaryState s = base; s.primKey = 3;
            if (!ShownPrimaryStateChanged(base, s)) Fail("T62 shown state: a primaries key change not seen");
            s = base; s.secKey = 0;
            if (!ShownPrimaryStateChanged(base, s)) Fail("T62 shown state: a secondaries key change not seen");
        }
        for (int g = 0; g < 2; g++)
            for (int i = 0; i < 3; i++)
                for (int k = 0; k < 4; k++)
                {
                    ShownPrimaryState s = base;
                    CColor& c = g ? s.secondaries[i] : s.primaries[i];
                    if (k == 0) c.SetX(c.GetX() * (1.0 + 1e-15));
                    else if (k == 1) c.SetY(c.GetY() * (1.0 + 1e-15));
                    else if (k == 2) c.SetZ(c.GetZ() * (1.0 + 1e-15));
                    else c = noDataColor;
                    if (!ShownPrimaryStateChanged(base, s))
                        Fail("T62 shown state: %s %d change %d not seen", g ? "secondary" : "primary", i, k);
                    if (!ShownPrimaryStateChanged(s, base))
                        Fail("T62 shown state: %s %d change %d not seen backward", g ? "secondary" : "primary", i, k);
                }
        {
            ShownPrimaryState a = base, b = base;
            a.primaries[1] = noDataColor; b.primaries[1] = noDataColor;
            if (ShownPrimaryStateChanged(a, b)) Fail("T62 shown state: two missing colors compared as different");
        }
        // The white: as ListPointWhiteChanged, for every pair of sources.
        const ShownWhiteSource all[5] = { SHOWN_WHITE_CALLER, SHOWN_WHITE_LIST, SHOWN_WHITE_NONE, SHOWN_WHITE_GRAY_SCALE, SHOWN_WHITE_ON_OFF };
        const CColor w2(95.0, 100.5, 108.0);
        for (int p = 0; p < 5; p++)
            for (int q = 0; q < 5; q++)
                for (int o = 0; o < 2; o++)
                {
                    ShownPrimaryState a = base, b = base;
                    a.whiteSource = all[p]; b.whiteSource = all[q];
                    if (o) b.white = w2;
                    const bool want = ListPointWhiteChanged(all[p], a.white, all[q], b.white);
                    if (ShownPrimaryStateChanged(a, b) != want)
                        Fail("T62 shown state: white %d -> %d (white moved %d) gives %d, expected %d", (int)all[p], (int)all[q], o, (int)!want, (int)want);
                }
        // The same pairs against expectations written out, not derived:
        // [before][after] for an unmoved white, then for a moved one.
        // Order: CALLER, LIST, NONE, GRAY_SCALE, ON_OFF.
        const int sameWhite[5][5] = {
            { 0, 1, 1, 1, 1 },
            { 1, 0, 1, 1, 1 },
            { 1, 1, 0, 1, 1 },
            { 1, 1, 1, 0, 1 },
            { 1, 1, 1, 1, 0 },
        };
        const int movedWhite[5][5] = {
            { 0, 1, 1, 1, 1 },
            { 1, 1, 1, 1, 1 },
            { 1, 1, 0, 1, 1 },
            { 1, 1, 1, 1, 1 },
            { 1, 1, 1, 1, 1 },
        };
        for (int p = 0; p < 5; p++)
            for (int q = 0; q < 5; q++)
                for (int o = 0; o < 2; o++)
                {
                    ShownPrimaryState a = base, b = base;
                    a.whiteSource = all[p]; b.whiteSource = all[q];
                    if (o) b.white = w2;
                    const bool want = (o ? movedWhite[p][q] : sameWhite[p][q]) != 0;
                    if (ShownPrimaryStateChanged(a, b) != want)
                        Fail("T62 shown state (table): white %d -> %d (white moved %d) gives %d, expected %d", (int)all[p], (int)all[q], o, (int)!want, (int)want);
                }
        // A default state differs from one with a key, so a run's first pass is full.
        ShownPrimaryState fresh;
        if (!ShownPrimaryStateChanged(fresh, base))
            Fail("T62 shown state: a default state equals a shown one");
    }

    // 28. When a view that followed a run of the list redraws on an update it
    // would skip (ListRunViewStale): it drew during a run and none is in
    // progress now; never during a run, never for a view that did not draw one.
    static void CheckListRunViewStale()
    {
        for (int k = 0; k < 4; k++)
        {
            const bool drew = (k & 1) != 0, run = (k & 2) != 0;
            if (ListRunViewStale(drew, run) != (drew && !run))
                Fail("T62 list run stale: drew %d, run %d gives %d", (int)drew, (int)run, (int)ListRunViewStale(drew, run));
        }
        // Written out: { drewDuringRun, runInProgress, stale }.
        const int table[4][3] = {
            { 0, 0, 0 },
            { 0, 1, 0 },
            { 1, 0, 1 },
            { 1, 1, 0 },
        };
        for (int k = 0; k < 4; k++)
            if ((int)ListRunViewStale(table[k][0] != 0, table[k][1] != 0) != table[k][2])
                Fail("T62 list run stale (table): drew %d, run %d gives %d, expected %d",
                     table[k][0], table[k][1], (int)ListRunViewStale(table[k][0] != 0, table[k][1] != 0), table[k][2]);
    }

    // 29. Which ramp the gray graphs draw (ChooseShownGrayRampSource, and the
    // whole choice of CMeasure::GetGrayGraphRamp, BuildGrayGraphRamp). The
    // chooser over all 16 facts, written out; then a re-run of a list whose
    // grays come last, patch by patch: before any gray is read the ramp is
    // still the list's, with no point and the previous run's white, so the
    // gray graphs and the Summary keep that white as the list's points and the
    // shown primaries do; a first run with nothing read gives the sweep.
    static void CheckGrayGraphSource()
    {
        // [sweepHolds][listHasPoint][carriedUsable][run]: 1 = the list
        const int want[2][2][2][2] = {
            { { { 0, 0 }, { 0, 1 } }, { { 1, 1 }, { 1, 1 } } },
            { { { 0, 0 }, { 0, 0 } }, { { 0, 0 }, { 0, 0 } } },
        };
        std::vector<CsvPatchRow> one;
        one.push_back(Row(502, 502, 502, 10, CSV_RANGE_LEGAL));
        std::vector<CColor> oneReading(1, CColor(20.0, 21.0, 22.0));
        for (int k = 0; k < 16; k++)
        {
            const int sw = (k >> 3) & 1, pt = (k >> 2) & 1, ca = (k >> 1) & 1, run = k & 1;
            GrayRamp list;
            if (pt)
                BuildListGrayRamp(&one[0], 1, &oneReading[0], 1, &list);
            else
                list.source = GRAY_RAMP_LIST;
            list.carriedWhite = ca ? CColor(80.0, 84.0, 90.0) : noDataColor;
            const GrayRampSource got = ChooseShownGrayRampSource(sw != 0, list, run != 0);
            const GrayRampSource expect = want[sw][pt][ca][run] ? GRAY_RAMP_LIST : GRAY_RAMP_SWEEP;
            if (got != expect)
                Fail("T62 gray graph source: sweep %d, point %d, carried %d, run %d gives %d, expected %d", sw, pt, ca, run, (int)got, (int)expect);
            // Outside a run, exactly ChooseGrayRampSource.
            if (!run && got != ChooseGrayRampSource(sw != 0, pt != 0))
                Fail("T62 gray graph source: outside a run, facts %d differ from ChooseGrayRampSource", k);
        }
        {
            // A carried white with no light is not a white to keep.
            GrayRamp list;
            list.source = GRAY_RAMP_LIST;
            list.carriedWhite = CColor(80.0, 0.0, 90.0);
            if (ChooseShownGrayRampSource(false, list, true) != GRAY_RAMP_SWEEP)
                Fail("T62 gray graph source: a dark carried white kept the empty list ramp");
        }

        // The list: red, green, then black, 50% gray, white (grays last).
        std::vector<CsvPatchRow> rows;
        rows.push_back(ColorRow(PATCH_COLOR_RED, 940, 64, 10, CSV_RANGE_LEGAL));
        rows.push_back(ColorRow(PATCH_COLOR_GREEN, 940, 64, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(64, 64, 64, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(502, 502, 502, 10, CSV_RANGE_LEGAL));
        rows.push_back(Row(940, 940, 940, 10, CSV_RANGE_LEGAL));
        const int n = (int)rows.size();
        const CColor oldRow[5] = { CColor(35.0, 18.0, 1.5), CColor(30.0, 60.0, 9.0), CColor(0.05, 0.06, 0.07), CColor(20.0, 21.0, 22.0), CColor(80.0, 84.0, 90.0) };
        const CColor newRow[5] = { CColor(41.0, 21.0, 2.0), CColor(36.0, 72.0, 12.0), CColor(0.08, 0.09, 0.1), CColor(22.0, 23.0, 24.0), CColor(95.0, 100.0, 108.0) };
        // A sweep ramp that holds nothing (a document without a gray scale):
        // three placeholder slots, as a new document's.
        GrayRamp sweep;
        sweep.source = GRAY_RAMP_SWEEP;
        sweep.points.resize(3);
        struct Step { int prior; int filled; int run; int listSource; int points; double whiteY; int carried; const char* what; };
        const Step steps[] = {
            { 1, 0, 1, 1, 0, 84.0,  1, "re-run, nothing read" },
            { 1, 2, 1, 1, 0, 84.0,  1, "re-run, red and green read" },
            { 1, 3, 1, 1, 1, 84.0,  1, "re-run, the black read" },
            { 1, 5, 1, 1, 3, 100.0, 0, "re-run, all read" },
            { 1, 2, 0, 1, 3, 84.0,  0, "re-run's readings outside a run" },
            { 0, 0, 1, 0, 3, -1.0,  0, "first run, nothing read" },
            { 0, 2, 1, 0, 3, -1.0,  0, "first run, red and green read" },
            { 0, 3, 1, 1, 1, -1.0,  0, "first run, the black read" },
            { 0, 2, 0, 0, 3, -1.0,  0, "first run's readings outside a run" },
        };
        for (int s = 0; s < (int)(sizeof(steps) / sizeof(steps[0])); s++)
        {
            std::vector<CColor> st(n, noDataColor), lv(n, noDataColor);
            if (steps[s].prior)
                for (int i = 0; i < n; i++)
                    st[i] = oldRow[i];
            for (int i = 0; i < steps[s].filled; i++)
                lv[i] = newRow[i];
            const ListReadings shown = ChooseListReadings(steps[s].run != 0, &lv[0], n, &st[0], n);
            GrayRamp ramp;
            BuildGrayGraphRamp(sweep, false, true, &rows[0], n, shown, &st[0], n, &ramp);
            const GrayRampSource expect = steps[s].listSource ? GRAY_RAMP_LIST : GRAY_RAMP_SWEEP;
            if (ramp.source != expect)
                Fail("T62 gray graph ramp: %s gives source %d, expected %d", steps[s].what, (int)ramp.source, (int)expect);
            if ((int)ramp.points.size() != steps[s].points)
                Fail("T62 gray graph ramp: %s gives %d points, expected %d", steps[s].what, (int)ramp.points.size(), steps[s].points);
            if (steps[s].whiteY >= 0.0 && GrayRampWhite(ramp, noDataColor).GetY() != steps[s].whiteY)
                Fail("T62 gray graph ramp: %s gives white Y %.17g, expected %.17g", steps[s].what, GrayRampWhite(ramp, noDataColor).GetY(), steps[s].whiteY);
            if ((int)GrayRampWhiteIsCarried(ramp) != steps[s].carried)
                Fail("T62 gray graph ramp: %s gives carried %d, expected %d", steps[s].what, (int)GrayRampWhiteIsCarried(ramp), steps[s].carried);
        }
        // The sweep when it holds a reading, or without an active band, whatever the list holds.
        {
            std::vector<CColor> st(oldRow, oldRow + n), lv(n, noDataColor);
            const ListReadings shown = ChooseListReadings(true, &lv[0], n, &st[0], n);
            for (int c = 0; c < 2; c++)
            {
                GrayRamp ramp;
                BuildGrayGraphRamp(sweep, c == 0, c == 1 ? false : true, &rows[0], n, shown, &st[0], n, &ramp);
                if (ramp.source != GRAY_RAMP_SWEEP || ramp.points.size() != 3 || ramp.carriedWhite.isValid())
                    Fail("T62 gray graph ramp: %s does not give the sweep", c == 0 ? "a sweep holding a reading" : "no active band");
            }
        }
    }
}

static void RunT62()
{
    printf("T62 primaries and secondaries from a patch list...\n");
    T62Prim::CheckSixAtFull();
    T62Prim::CheckLowerLevels();
    T62Prim::CheckRepeats();
    T62Prim::CheckShuffled();
    T62Prim::CheckInvalid();
    T62Prim::CheckRoles();
    T62Prim::CheckExtended();
    T62Prim::CheckChooser();
    T62Prim::CheckLevelCode();
    T62Prim::CheckBothLevels();
    T62Prim::CheckShownChoice();
    T62Prim::CheckHdr10Groups();
    T62Prim::CheckPrimaryPage();
    T62Prim::CheckShownWhite();
    T62Prim::CheckNoWhite();
    T62Prim::CheckGroupWhite();
    T62Prim::CheckWhiteRule();
    T62Prim::CheckDataRefRows();
    T62Prim::CheckListPointWhite();
    T62Prim::CheckListPointRows();
    T62Prim::CheckListPointWhiteBand();
    T62Prim::CheckListPointWhiteChanged();
    T62Prim::CheckListPointLevelsDE();
    T62Prim::CheckDrivenCodes();
    T62Prim::CheckListPointDEWhite();
    T62Prim::CheckListReadings();
    T62Prim::CheckShownPrimaryState();
    T62Prim::CheckListRunViewStale();
    T62Prim::CheckGrayGraphSource();
}

//////////////////////////////////////////////////////////////////////////
// T63: what a libharu error during the PDF report export tells the user
// (libHCFR/PdfErrorRule.h, called by Export.cpp's error_handler). A box that
// guessed "File already open?" for every error, shown for a missing logo
// (error 1017, detail 0002), is what this replaces.
//   (a) the libharu codes (libharu/include/hpdf_error.h) and the C errno
//       values the mapping is built on, exact;
//   (b) Classify on every row the export can reach, exact.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/PdfErrorRule.h"

namespace T63Pdf
{
    static void CheckConstants()
    {
        struct { const char * name; long got, expect; } rows[] = {
            { "HPDF_FAILD_TO_ALLOC_MEM", HPDF_FAILD_TO_ALLOC_MEM, 0x1015 },
            { "HPDF_FILE_IO_ERROR",      HPDF_FILE_IO_ERROR,      0x1016 },
            { "HPDF_FILE_OPEN_ERROR",    HPDF_FILE_OPEN_ERROR,    0x1017 },
            { "ENOENT",                  ENOENT,                  2 },
            { "EACCES",                  EACCES,                  13 },
        };
        for (auto & r : rows)
            if (r.got != r.expect)
                Fail("T63(a) %s = 0x%lX, expected 0x%lX", r.name, r.got, r.expect);
    }

    static void CheckClassify()
    {
        using namespace PdfErrorRule;
        struct { const char * what; unsigned long errorNo, detailNo; bool saving; Cause expect; } rows[] = {
            { "report open in a PDF viewer (sharing violation)", 0x1017, 13, true,  OutputInUse },
            { "report folder does not exist",                    0x1017, 2,  true,  OutputFolderMissing },
            { "report name refused (EINVAL)",                    0x1017, 22, true,  OutputCannotOpen },
            { "report open failed, no errno",                    0x1017, 0,  true,  OutputCannotOpen },
            { "write to the report failed (ferror flag)",        0x1016, 1,  true,  OutputWriteFailed },
            { "write to the report failed, flag 0",              0x1016, 0,  true,  OutputWriteFailed },
            { "open error outside the save (the old box)",       0x1017, 2,  false, Other },
            { "access error outside the save",                   0x1017, 13, false, Other },
            { "read error outside the save",                     0x1016, 1,  false, Other },
            { "out of memory while building",                    0x1015, 0,  false, OutOfMemory },
            { "out of memory while saving",                      0x1015, 0,  true,  OutOfMemory },
            { "invalid document while saving",                   0x1025, 0,  true,  Other },
            { "damaged PNG",                                     0x103B, 0,  false, Other },
        };
        for (auto & r : rows)
        {
            Cause got = Classify(r.errorNo, r.detailNo, r.saving);
            if (got != r.expect)
                Fail("T63(b) %s: Classify(0x%04lX, 0x%04lX, saving=%d) = %d, expected %d",
                     r.what, r.errorNo, r.detailNo, r.saving, (int)got, (int)r.expect);
        }
    }
}

static void RunT63()
{
    printf("T63 PDF export error causes...\n");
    T63Pdf::CheckConstants();
    T63Pdf::CheckClassify();
}

//////////////////////////////////////////////////////////////////////////
// T64 - dE ITP per ITU-R BT.2124-0 (libHCFR/DeltaEITP.h).
// Pure assertions, no golden file. The expected values come from the
// Recommendation's printed worked example (Annex 4) where our arithmetic
// agrees with that print, and otherwise from literal constants produced by an
// independent implementation of the same text (bench de-itp-2026-11-28,
// itp_spec.py), printed with %.17g. It also pins HCFR's EXISTING dE form 6
// ("dICtCp", ColorXYZ::GetDeltaE case 6), which is a different metric and must
// not move.
//
// The Annex 4 worked example does not reproduce at full precision, and this
// oracle does not pretend it does:
//  - Step 2 prints the normalized codes rounded to 4 digits,
//    [0.2893, 0.1964, 0.5689] (201/1023 = 0.19648 is printed as 0.1964), and
//    step 3's linear RGB [8.753, 2.291, 181.3] is the PQ EOTF of THOSE rounded
//    values. From the exact codes 296/1023, 201/1023, 582/1023 the EOTF gives
//    [8.7582, 2.2942, 181.32]. Both are asserted below, each against its own
//    input.
//  - Step 4 prints the reference ITP as [0.3554, 0.1346, -0.1613]. Only T
//    reproduces. I gives 0.35572 (0.3557) from the exact codes and 0.35570
//    from the printed linear RGB; P gives -0.161395 (-0.1614) from the exact
//    codes and -0.16142 from the printed linear RGB. The printed I and P are
//    treated as unconfirmed, and nothing here is tuned toward them.
//  - The measured ITP [0.3568, 0.1321, -0.1629] reproduces to every printed
//    digit.
//  - So the printed result 2.363 is exactly the step-5 formula applied to the
//    two PRINTED triplets (asserted as such), while the full-precision
//    end-to-end value for the same inputs is 2.2819 (asserted against the
//    independent implementation's literal).
//////////////////////////////////////////////////////////////////////////
namespace T64Itp
{
    // Annex 4: the measured color, X, Y, Z in cd/m2.
    static const double kMeasXYZ[3] = { 36.0, 15.0, 190.0 };
    // Annex 4: the 58% PQ BT.709 blue of BT.2111, 10-bit full range codes.
    static const double kCodes[3] = { 296.0, 201.0, 582.0 };
    // The reference as X, Y, Z in cd/m2: the PQ EOTF of the exact codes taken
    // through the inverse of the Annex 2 conversion 1 matrix (itp_spec.py).
    static const double kRefXYZ[3] = { 36.531539890130624, 14.608682149256083, 192.44016031704678 };

    static bool Near(double got, double want, double tol) { return fabs(got - want) <= tol; }

    static void CheckTriplet(const char* what, const double got[3], const double want[3], double tol)
    {
        for (int k = 0; k < 3; ++k)
            if (!Near(got[k], want[k], tol))
                Fail("T64%s[%d] = %.17g, expected %.17g (tol %g)", what, k, got[k], want[k], tol);
    }

    // (a) Annex 2 conversion 3 / Annex 4 step 3: the PQ EOTF.
    static void CheckLinearRGB()
    {
        // The spec's own step-2 values reproduce its step-3 print to every
        // printed digit (tolerance = half a unit of the last printed digit).
        static const double printedNorm[3] = { 0.2893, 0.1964, 0.5689 };
        static const double printedLin[3]  = { 8.753, 2.291, 181.3 };
        static const double printedTol[3]  = { 0.0005, 0.0005, 0.05 };
        for (int k = 0; k < 3; ++k)
        {
            double v = ItpPQEOTF(printedNorm[k]);
            if (!Near(v, printedLin[k], printedTol[k]))
                Fail("T64(a) PQ EOTF(%.4f) = %.17g, spec prints %.4g (tol %g)", printedNorm[k], v, printedLin[k], printedTol[k]);
        }
        // From the exact codes: literals from itp_spec.py, tol 1e-9 cd/m2.
        static const double exactLin[3] = { 8.7581821143652814, 2.2941560775375138, 181.31806454725231 };
        double lin[3];
        for (int k = 0; k < 3; ++k)
            lin[k] = ItpPQEOTF(kCodes[k] / 1023.0);
        CheckTriplet("(a) PQ EOTF of the exact codes", lin, exactLin, 1e-9);
        // Round trip through the sign-preserving inverse, tol 1e-12 (signal).
        for (int k = 0; k < 3; ++k)
        {
            double back = ItpPQInverseEOTF(lin[k]);
            if (!Near(back, kCodes[k] / 1023.0, 1e-12))
                Fail("T64(a) PQ round trip code %g: %.17g, expected %.17g (tol 1e-12)", kCodes[k], back, kCodes[k] / 1023.0);
        }
    }

    // (b) Annex 4 section 2: the measured ITP.
    static void CheckMeasuredITP()
    {
        double itp[3];
        XYZNitsToITP(kMeasXYZ[0], kMeasXYZ[1], kMeasXYZ[2], itp[0], itp[1], itp[2]);
        static const double printed[3] = { 0.3568, 0.1321, -0.1629 };
        CheckTriplet("(b) measured ITP vs the spec's print", itp, printed, 0.00005);
        static const double exact[3] = { 0.35680193959044193, 0.13209011716295027, -0.16292453794217707 };
        CheckTriplet("(b) measured ITP vs literal", itp, exact, 1e-12);
    }

    // (c) Annex 4 step 4: the reference ITP from the exact codes. Only T
    // agrees with the print; I (0.35572) and P (-0.161395, which rounds to
    // -0.1614) are asserted against the calculation, not the printed 0.3554
    // and -0.1613.
    static void CheckReferenceITP()
    {
        double lin[3], itp[3];
        for (int k = 0; k < 3; ++k)
            lin[k] = ItpPQEOTF(kCodes[k] / 1023.0);
        ItpBT2100RGBToITP(lin[0], lin[1], lin[2], itp[0], itp[1], itp[2]);
        if (!Near(itp[1], 0.1346, 0.00005))
            Fail("T64(c) reference T = %.17g, spec prints 0.1346 (tol 0.00005)", itp[1]);
        static const double exact[3] = { 0.35572052505405283, 0.13464668734492197, -0.16139506957522345 };
        CheckTriplet("(c) reference ITP from codes vs literal", itp, exact, 1e-12);
        // The same reference entered as X, Y, Z (the form the app will pass)
        // lands on the same ITP: the literal kRefXYZ and Annex 2 agree.
        double itp2[3];
        XYZNitsToITP(kRefXYZ[0], kRefXYZ[1], kRefXYZ[2], itp2[0], itp2[1], itp2[2]);
        CheckTriplet("(c) reference ITP from XYZ vs literal", itp2, exact, 1e-12);
    }

    // (d) Annex 1 step 5 on the two PRINTED triplets: the printed 2.363.
    static void CheckFormulaStep()
    {
        static const double ref[3] = { 0.3554, 0.1346, -0.1613 };
        static const double mea[3] = { 0.3568, 0.1321, -0.1629 };
        double dE = DeltaEITPFromITP(ref, mea);
        if (!Near(dE, 2.363, 0.0005))
            Fail("T64(d) dE ITP of the printed triplets = %.17g, spec prints 2.363 (tol 0.0005)", dE);
        if (!Near(dE, 2.362872827724761, 1e-12))
            Fail("T64(d) dE ITP of the printed triplets = %.17g, expected 2.362872827724761 (tol 1e-12)", dE);
    }

    // (e) End to end at full precision: 2.2819, not 2.363 (see the header).
    static void CheckEndToEnd()
    {
        double dE = DeltaEITP(kMeasXYZ, kRefXYZ);
        if (!Near(dE, 2.2819322905434656, 1e-9))
            Fail("T64(e) dE ITP Annex 4 pair end to end = %.17g, expected 2.2819322905434656 (tol 1e-9)", dE);
    }

    // (f) identity and (g) symmetry, exact (no tolerance).
    static void CheckIdentityAndSymmetry()
    {
        static const double colors[4][3] = {
            { 36.0, 15.0, 190.0 },
            { 36.531539890130624, 14.608682149256083, 192.44016031704678 },
            { 95.047, 100.0, 108.883 },
            { -0.02, 0.001, 0.004 },
        };
        for (int a = 0; a < 4; ++a)
        {
            double self = DeltaEITP(colors[a], colors[a]);
            if (self != 0.0)
                Fail("T64(f) dE ITP of color %d with itself = %.17g, expected exactly 0", a, self);
            for (int b = 0; b < 4; ++b)
            {
                double ab = DeltaEITP(colors[a], colors[b]);
                double ba = DeltaEITP(colors[b], colors[a]);
                if (ab != ba)
                    Fail("T64(g) dE ITP(%d,%d) = %.17g but (%d,%d) = %.17g, expected identical", a, b, ab, b, a, ba);
            }
        }
    }

    // (h) Annex 4 section 2: out of the BT.2100 gamut, nothing clamps. A
    // near-black meter reading with a negative X gives L < 0 (R = -0.0357,
    // L = -0.00663, M and S positive). Literals from itp_spec.py; the clamped
    // triplet is the same calculation with L, M, S clamped at 0 before the PQ.
    static void CheckNoClamp()
    {
        static const double oog[3] = { -0.02, 0.001, 0.004 };
        double itp[3];
        XYZNitsToITP(oog[0], oog[1], oog[2], itp[0], itp[1], itp[2]);
        for (int k = 0; k < 3; ++k)
            if (!std::isfinite(itp[k]))
                Fail("T64(h) out-of-gamut ITP[%d] = %.17g, expected finite", k, itp[k]);
        static const double exact[3] = { -0.00099652201911498185, -0.029394718558715352, -0.14360850371275666 };
        CheckTriplet("(h) out-of-gamut ITP vs unclamped literal", itp, exact, 1e-12);
        static const double clamped[3] = { 0.0077275638464219054, -0.015316054600903144, -0.067217374891139006 };
        double dE = DeltaEITPFromITP(itp, clamped);
        if (!(dE > 50.0) || !Near(dE, 56.279517511452589, 1e-9))
            Fail("T64(h) dE ITP unclamped vs clamped = %.17g, expected 56.279517511452589 (tol 1e-9; must not be ~0)", dE);
    }

    // (i) Annex 1 step 5 weights: a pure I, T or P difference d gives 720 d.
    static void CheckPureAxes()
    {
        static const double base[3] = { 0.30, 0.01, -0.02 };
        static const char* axis[3] = { "I", "T", "P" };
        for (int k = 0; k < 3; ++k)
        {
            double other[3] = { base[0], base[1], base[2] };
            other[k] += 0.001;
            double dE = DeltaEITPFromITP(base, other);
            if (!Near(dE, 0.72, 1e-12))
                Fail("T64(i) pure %s difference 0.001: dE ITP = %.17g, expected 0.72 (tol 1e-12)", axis[k], dE);
        }
    }

    // (j) Absolute level matters: the same pair scaled by 1.07 (both sides)
    // gives a different value. Literal from itp_spec.py.
    static void CheckAbsoluteLevel()
    {
        const double k = 1.07;
        double m[3], r[3];
        for (int i = 0; i < 3; ++i) { m[i] = kMeasXYZ[i] * k; r[i] = kRefXYZ[i] * k; }
        double scaled = DeltaEITP(m, r);
        double base = DeltaEITP(kMeasXYZ, kRefXYZ);
        if (!Near(scaled, 2.2956178362714037, 1e-9))
            Fail("T64(j) dE ITP of the pair x1.07 = %.17g, expected 2.2956178362714037 (tol 1e-9)", scaled);
        if (!(fabs(scaled - base) > 0.01))
            Fail("T64(j) dE ITP x1.07 = %.17g vs x1 = %.17g: expected them to differ by > 0.01", scaled, base);
    }

    // (k) Pin of the EXISTING dE form 6 ("dICtCp") on the Annex 4 pair. In
    // GetDeltaE case 6 the measured side is scaled by YWhiteRef and the
    // reference side by YWhite; passing 1.0 for both makes each side enter
    // ColorICtCp in true cd/m2. BT.2020 color reference (UHDTV2), isGS false,
    // no gray-world weight. The value is the one observed from the code as it
    // stands (and agrees with a Python re-reading of case 6 to 1e-15); it is a
    // pin, not a claim of correctness: form 6 is not BT.2124.
    static void CheckForm6Pin()
    {
        CColorReference bt2020(UHDTV2);
        ColorXYZ meas(kMeasXYZ[0], kMeasXYZ[1], kMeasXYZ[2]);
        ColorXYZ ref(kRefXYZ[0], kRefXYZ[1], kRefXYZ[2]);
        const double pinned = 0.88263122266434491;
        double dE6 = meas.GetDeltaE(1.0, ref, 1.0, bt2020, 6, false, 0);
        if (!Near(dE6, pinned, 1e-9))
            Fail("T64(k) form 6 (dICtCp) on the Annex 4 pair = %.17g, pinned %.17g (tol 1e-9)", dE6, pinned);
    }

    // (l) Forms 0-6 frozen. ColorXYZ::GetDeltaE and GetDeltaLCH
    // (dE, dL, dC, dH) over a fixed table - 3 color pairs x 3 color standards
    // (HDTV, UHDTV2, HDTVa) x gray-world weight 0..3 x isGS off/on x forms 0..6
    // = 504 rows - were recorded with %.17g on 83b5fc13, BEFORE form 7 was
    // added to Color.cpp: adding form 7 must not move any of them.
    //
    // Compared to a relative 1e-12, not with ==. The values go through the C
    // runtime's math functions, which are not bit-reproducible across processors:
    // the table was recorded under x86 emulation on an ARM64 machine, and on an
    // Intel i7-14700 the same executable returns 36 of the 2016 values (all dH,
    // forms 3 and 5) up to 18 ulp away, a relative 2.3e-15 at most (measured
    // 2026-12-27 with one binary run on both machines, both ways round). 1e-12
    // is about 400 times that and far below what any change to a formula moves.
    // An exact match passes outright, so a recorded zero must stay a zero.
    struct FrozenPair { double m[3]; double r[3]; double yWhite; double yWhiteRef; };
    static const FrozenPair kFrozenPairs[3] = {
        { { 36.0, 15.0, 190.0 }, { 0.36531539890130624, 0.14608682149256083, 1.9244016031704678 }, 100.0, 1.0 },
        { { 47.5, 50.0, 54.4 },  { 0.4277, 0.45, 0.49 },                                        100.0, 1.0 },
        { { 20.0, 10.0, 5.0 },   { 0.0021, 0.0010, 0.0004 },                                   95.0, 0.87 },
    };
    static const ColorStandard kFrozenStd[3] = { HDTV, UHDTV2, HDTVa };
    static const double kFrozen[] = { 1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        8.6161102902023341, 1.0176317188215336, 7.7209753619067669, 3.6862340781083844,
        1.3328448686058243, 1.0176317188215336, 0.48991275359712644, 0.70773344027259966,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        2.2643363058120589, 0.6892529377570894, 1.6454380094993601, 1.3945189315698112,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        1.0292757917548463, 0.78672752379452149, 0.64257883118256087, 0.16601477197153436,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        8.6161102902023341, 1.0176317188215336, 7.7209753619067669, 3.6862340781083844,
        1.3328448686058243, 1.0176317188215336, 0.48991275359712644, 0.70773344027259966,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        2.2643363058120589, 0.6892529377570894, 1.6454380094993601, 1.3945189315698112,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        1.0292757917548463, 0.78672752379452149, 0.64257883118256087, 0.16601477197153436,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        12.42658136376537, 1.4676789092015383, 11.135573398063912, 5.3164695152043464,
        1.7212129663105435, 1.4676789092015383, 0.49990641098962307, 0.74738629578819327,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        3.0767777691524159, 0.87126166336613253, 2.251129887736234, 1.9078466351464545,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        0.83958989267777873, 0.61597276991931516, 0.53955139616503445, 0.18539963727303377,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        12.42658136376537, 1.4676789092015383, 11.135573398063912, 5.3164695152043464,
        1.7212129663105435, 1.4676789092015383, 0.49990641098962307, 0.74738629578819327,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        3.0767777691524159, 0.87126166336613253, 2.251129887736234, 1.9078466351464545,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        0.83958989267777873, 0.61597276991931516, 0.53955139616503445, 0.18539963727303377,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        0.88263122266434491, 0.51824125334453797, 0.61312207275247221, 0.36680403822415997,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        0.88263122266434491, 0.51824125334453797, 0.61312207275247221, 0.36680403822415997,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        8.6161102902023341, 1.0176317188215336, 7.7209753619067669, 3.6862340781083844,
        1.3328448686058243, 1.0176317188215336, 0.48991275359712644, 0.70773344027259966,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        2.2643363058120589, 0.6892529377570894, 1.6454380094993601, 1.3945189315698112,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        0.69079134360023964, 0.38729106163635674, 0.49280049919461, 0.29042379717087785,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        8.6161102902023341, 1.0176317188215336, 7.7209753619067669, 3.6862340781083844,
        1.3328448686058243, 1.0176317188215336, 0.48991275359712644, 0.70773344027259966,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        2.2643363058120589, 0.6892529377570894, 1.6454380094993601, 1.3945189315698112,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        0.69079134360023964, 0.38729106163635674, 0.49280049919461, 0.29042379717087785,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        12.42658136376537, 1.4676789092015383, 11.135573398063912, 5.3164695152043464,
        1.7212129663105435, 1.4676789092015383, 0.49990641098962307, 0.74738629578819327,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        3.0767777691524159, 0.87126166336613253, 2.251129887736234, 1.9078466351464545,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        0.56444233446504877, 0.30673159495515634, 0.40977491604745175, 0.2378978683614541,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        12.42658136376537, 1.4676789092015383, 11.135573398063912, 5.3164695152043464,
        1.7212129663105435, 1.4676789092015383, 0.49990641098962307, 0.74738629578819327,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        3.0767777691524159, 0.87126166336613253, 2.251129887736234, 1.9078466351464545,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        0.56444233446504877, 0.30673159495515634, 0.40977491604745175, 0.2378978683614541,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        0.88263122266434491, 0.51824125334453797, 0.61312207275247221, 0.36680403822415997,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        0.88263122266434491, 0.51824125334453797, 0.61312207275247221, 0.36680403822415997,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        8.6161102902023341, 1.0176317188215336, 7.7209753619067669, 3.6862340781083844,
        1.3328448686058243, 1.0176317188215336, 0.48991275359712644, 0.70773344027259966,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        2.2643363058120589, 0.6892529377570894, 1.6454380094993601, 1.3945189315698112,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        1.0292757917548463, 0.78672752379452149, 0.64257883118256087, 0.16601477197153436,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        8.6161102902023341, 1.0176317188215336, 7.7209753619067669, 3.6862340781083844,
        1.3328448686058243, 1.0176317188215336, 0.48991275359712644, 0.70773344027259966,
        1.2386178241816477, 0.5850625727630987, 0.49537327280502608, 1.0906826957348634,
        2.2643363058120589, 0.6892529377570894, 1.6454380094993601, 1.3945189315698112,
        3.7538159541156055, 1.0176317188215336, 3.0785959143955708, 1.8915092117375707,
        1.0292757917548463, 0.78672752379452149, 0.64257883118256087, 0.16601477197153436,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        12.42658136376537, 1.4676789092015383, 11.135573398063912, 5.3164695152043464,
        1.7212129663105435, 1.4676789092015383, 0.49990641098962307, 0.74738629578819327,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        3.0767777691524159, 0.87126166336613253, 2.251129887736234, 1.9078466351464545,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        0.83958989267777873, 0.61597276991931516, 0.53955139616503445, 0.18539963727303377,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        12.42658136376537, 1.4676789092015383, 11.135573398063912, 5.3164695152043464,
        1.7212129663105435, 1.4676789092015383, 0.49990641098962307, 0.74738629578819327,
        1.318713612255433, 0.5854283067672017, 0.5055932707330465, 1.1878011585176009,
        3.0767777691524159, 0.87126166336613253, 2.251129887736234, 1.9078466351464545,
        5.7960248341993701, 1.4676789092015383, 4.6369668652685334, 3.1525165802169113,
        0.83958989267777873, 0.61597276991931516, 0.53955139616503445, 0.18539963727303377,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        4.577991716452912, 0.54069753313886082, 4.1023803153889418, 1.9586041155573923,
        0.94021177516348742, 0.54069753313886082, 0.46327186308387525, 0.61402242686112207,
        1.0382701564245049, 0.51492492810064883, 0.46815180556666941, 0.88300165009937315,
        1.4116528062365588, 0.52553748772679698, 0.99950754210109283, 0.8470883470054289,
        1.6239598036159895, 0.54069753313886082, 1.4271238102845718, 0.55516596756004333,
        1.3305615057252669, 1.0729592516710174, 0.78350962982474126, 0.072560490236468489,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        5.9817274766924031, 5.9800333778843253, 0.11666302279211838, 0.081572936193730072,
        5.9817260239194301, 5.9800333778843253, 0.14202779984629074, 0.0086676810720127083,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.5475029787984598, 3.5404926363454114, 0.22249720095885309, 0.013574687228106163,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.9406107325031892, 3.9028206240353214, 0.20855857174721271, 0.50289903944492842,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        5.9817274766924031, 5.9800333778843253, 0.11666302279211838, 0.081572936193730072,
        5.9817260239194301, 5.9800333778843253, 0.14202779984629074, 0.0086676810720127083,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.5475029787984598, 3.5404926363454114, 0.22249720095885309, 0.013574687228106163,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        3.9406107325031892, 3.9028206240353214, 0.20855857174721271, 0.50289903944492842,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        8.6271438829556359, 8.6247005696776284, 0.16825719449253818, 0.11764853217410831,
        8.6271408619268968, 8.6247005696776284, 0.20480058779989588, 0.012500166717864551,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        4.6604805784637779, 4.649387979989938, 0.32076105643217762, 0.019569834942276782,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        3.2865397638219851, 3.2356864018620657, 0.21826463050301337, 0.53295185435400128,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        8.6271438829556359, 8.6247005696776284, 0.16825719449253818, 0.11764853217410831,
        8.6271408619268968, 8.6247005696776284, 0.20480058779989588, 0.012500166717864551,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        4.6604805784637779, 4.649387979989938, 0.32076105643217762, 0.019569834942276782,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        3.2865397638219851, 3.2356864018620657, 0.21826463050301337, 0.53295185435400128,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        4.7823568169091875, 4.782308446449175, 0.017724063167348092, 0.012186256336136347,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        4.7823568169091875, 4.782308446449175, 0.017724063167348092, 0.012186256336136347,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        5.9817274766924031, 5.9800333778843253, 0.11666302279211838, 0.081572936193730072,
        5.9817260239194301, 5.9800333778843253, 0.14202779984629074, 0.0086676810720127083,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.5475029787984598, 3.5404926363454114, 0.22249720095885309, 0.013574687228106163,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.785857576439521, 3.7858191580753875, 0.014072825730531147, 0.0096357153259413186,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        5.9817274766924031, 5.9800333778843253, 0.11666302279211838, 0.081572936193730072,
        5.9817260239194301, 5.9800333778843253, 0.14202779984629074, 0.0086676810720127083,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.5475029787984598, 3.5404926363454114, 0.22249720095885309, 0.013574687228106163,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        3.785857576439521, 3.7858191580753875, 0.014072825730531147, 0.0096357153259413186,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        8.6271438829556359, 8.6247005696776284, 0.16825719449253818, 0.11764853217410831,
        8.6271408619268968, 8.6247005696776284, 0.20480058779989588, 0.012500166717864551,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        4.6604805784637779, 4.649387979989938, 0.32076105643217762, 0.019569834942276782,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        3.1113807915436524, 3.1113491494682943, 0.011588077187811852, 0.0079130624171405706,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        8.6271438829556359, 8.6247005696776284, 0.16825719449253818, 0.11764853217410831,
        8.6271408619268968, 8.6247005696776284, 0.20480058779989588, 0.012500166717864551,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        4.6604805784637779, 4.649387979989938, 0.32076105643217762, 0.019569834942276782,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        3.1113807915436524, 3.1113491494682943, 0.011588077187811852, 0.0079130624171405706,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        4.7823568169091875, 4.782308446449175, 0.017724063167348092, 0.012186256336136347,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        4.7823568169091875, 4.782308446449175, 0.017724063167348092, 0.012186256336136347,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        5.9817274766924031, 5.9800333778843253, 0.11666302279211838, 0.081572936193730072,
        5.9817260239194301, 5.9800333778843253, 0.14202779984629074, 0.0086676810720127083,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.5475029787984598, 3.5404926363454114, 0.22249720095885309, 0.013574687228106163,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.9406107325031892, 3.9028206240353214, 0.20855857174721271, 0.50289903944492842,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        5.9817274766924031, 5.9800333778843253, 0.11666302279211838, 0.081572936193730072,
        5.9817260239194301, 5.9800333778843253, 0.14202779984629074, 0.0086676810720127083,
        2.3411792937369937, 2.3332816655367234, 0.19187734673083268, 0.010011918125808227,
        3.5475029787984598, 3.5404926363454114, 0.22249720095885309, 0.013574687228106163,
        5.9833387494745374, 5.9800333778843253, 0.12387183093503426, 0.15556079150517246,
        3.9406107325031892, 3.9028206240353214, 0.20855857174721271, 0.50289903944492842,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        8.6271438829556359, 8.6247005696776284, 0.16825719449253818, 0.11764853217410831,
        8.6271408619268968, 8.6247005696776284, 0.20480058779989588, 0.012500166717864551,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        4.6604805784637779, 4.649387979989938, 0.32076105643217762, 0.019569834942276782,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        3.2865397638219851, 3.2356864018620657, 0.21826463050301337, 0.53295185435400128,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        8.6271438829556359, 8.6247005696776284, 0.16825719449253818, 0.11764853217410831,
        8.6271408619268968, 8.6247005696776284, 0.20480058779989588, 0.012500166717864551,
        2.3516085559622355, 2.3352943722238977, 0.27614290262048274, 0.014425424309799369,
        4.6604805784637779, 4.649387979989938, 0.32076105643217762, 0.019569834942276782,
        8.6297689095787593, 8.6247005696776284, 0.18421864774361507, 0.2313331060571861,
        3.2865397638219851, 3.2356864018620657, 0.21826463050301337, 0.53295185435400128,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        3.1782669808111343, 3.1773668565034114, 0.061986480438369629, 0.043342089829834229,
        3.1782665705537454, 3.1773668565034114, 0.075478740051788271, 0.0046057022580381444,
        2.3364286879746534, 2.3341871057393107, 0.10218224695709303, 0.0053252040430174013,
        2.4353590250581685, 2.4324747064491721, 0.11827220658191376, 0.0072158552876781541,
        3.1788228686642626, 3.1773668565034114, 0.059919737580470742, 0.075261640859123805,
        4.8807142456653825, 4.8650223270978543, 0.1552217760204444, 0.3589366307991404,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        128.96502877138241, 80.161027552657799, 95.461047827630381, 33.066246466092771,
        90.782065735988468, 80.161027552657799, 42.518369461367293, 2.7895123842775713,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        164.59848280034612, 156.87089540637533, 49.737053563669328, 3.226176898835281,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        73.156773249164246, 72.366775311928464, 6.250662884049933, 8.7116311154946349,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        128.96502877138241, 80.161027552657799, 95.461047827630381, 33.066246466092771,
        90.782065735988468, 80.161027552657799, 42.518369461367293, 2.7895123842775713,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        164.59848280034612, 156.87089540637533, 49.737053563669328, 3.226176898835281,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        73.156773249164246, 72.366775311928464, 6.250662884049933, 8.7116311154946349,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        184.53007178832988, 115.68781851991797, 137.35274582818039, 42.448783890330489,
        124.84252071644016, 115.68781851991797, 46.85985908006365, 2.4773437254231596,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        223.80612182789227, 216.07621994045769, 58.239869319845695, 2.8922250070837294,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        52.136538153156245, 51.386302211945583, 4.9514736121180327, 7.2903679362986704,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        184.53007178832988, 115.68781851991797, 137.35274582818039, 42.448783890330489,
        124.84252071644016, 115.68781851991797, 46.85985908006365, 2.4773437254231596,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        223.80612182789227, 216.07621994045769, 58.239869319845695, 2.8922250070837294,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        52.136538153156245, 51.386302211945583, 4.9514736121180327, 7.2903679362986704,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        114.69880276153762, 110.0755426432504, 2.4067691468223922, 32.146504148942412,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        114.69880276153762, 110.0755426432504, 2.4067691468223922, 32.146504148942412,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        128.96502877138241, 80.161027552657799, 95.461047827630381, 33.066246466092771,
        90.782065735988468, 80.161027552657799, 42.518369461367293, 2.7895123842775713,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        164.59848280034612, 156.87089540637533, 49.737053563669328, 3.226176898835281,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        72.25040731887114, 67.084593717301161, 2.0402511491728403, 26.751000332244104,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        128.96502877138241, 80.161027552657799, 95.461047827630381, 33.066246466092771,
        90.782065735988468, 80.161027552657799, 42.518369461367293, 2.7895123842775713,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        164.59848280034612, 156.87089540637533, 49.737053563669328, 3.226176898835281,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        72.25040731887114, 67.084593717301161, 2.0402511491728403, 26.751000332244104,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        184.53007178832988, 115.68781851991797, 137.35274582818039, 42.448783890330489,
        124.84252071644016, 115.68781851991797, 46.85985908006365, 2.4773437254231596,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        223.80612182789227, 216.07621994045769, 58.239869319845695, 2.8922250070837294,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        51.930376953445816, 47.120779748964353, 1.6994860592176704, 21.760236981960755,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        184.53007178832988, 115.68781851991797, 137.35274582818039, 42.448783890330489,
        124.84252071644016, 115.68781851991797, 46.85985908006365, 2.4773437254231596,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        223.80612182789227, 216.07621994045769, 58.239869319845695, 2.8922250070837294,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        51.930376953445816, 47.120779748964353, 1.6994860592176704, 21.760236981960755,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        114.69880276153762, 110.0755426432504, 2.4067691468223922, 32.146504148942412,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        114.69880276153762, 110.0755426432504, 2.4067691468223922, 32.146504148942412,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        128.96502877138241, 80.161027552657799, 95.461047827630381, 33.066246466092771,
        90.782065735988468, 80.161027552657799, 42.518369461367293, 2.7895123842775713,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        164.59848280034612, 156.87089540637533, 49.737053563669328, 3.226176898835281,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        73.156773249164246, 72.366775311928464, 6.250662884049933, 8.7116311154946349,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        128.96502877138241, 80.161027552657799, 95.461047827630381, 33.066246466092771,
        90.782065735988468, 80.161027552657799, 42.518369461367293, 2.7895123842775713,
        81.186328455992424, 78.203129593384176, 21.730298280648309, 1.812342848000331,
        164.59848280034612, 156.87089540637533, 49.737053563669328, 3.226176898835281,
        255.67315575236827, 80.161027552657799, 242.07994718147651, 18.446446993671966,
        73.156773249164246, 72.366775311928464, 6.250662884049933, 8.7116311154946349,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        184.53007178832988, 115.68781851991797, 137.35274582818039, 42.448783890330489,
        124.84252071644016, 115.68781851991797, 46.85985908006365, 2.4773437254231596,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        223.80612182789227, 216.07621994045769, 58.239869319845695, 2.8922250070837294,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        52.136538153156245, 51.386302211945583, 4.9514736121180327, 7.2903679362986704,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        184.53007178832988, 115.68781851991797, 137.35274582818039, 42.448783890330489,
        124.84252071644016, 115.68781851991797, 46.85985908006365, 2.4773437254231596,
        87.6919752177715, 84.659299298712526, 22.81011859620461, 1.5440367457886057,
        223.80612182789227, 216.07621994045769, 58.239869319845695, 2.8922250070837294,
        366.66319460962922, 115.68781851991797, 346.95102277671293, 26.138376415419582,
        52.136538153156245, 51.386302211945583, 4.9514736121180327, 7.2903679362986704,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        74.608914465755262, 37.732659097269007, 61.029531990447978, 20.44829528920577,
        63.882493160461124, 37.732659097269007, 51.511127514553166, 1.9552779917669476,
        35.446564020488971, 26.084985626280595, 23.96415760502034, 1.3234711999524549,
        99.428037556175454, 73.840820151211361, 66.526518984260207, 2.7731216175207356,
        121.08585055271728, 37.732659097269007, 114.71681691862609, 8.836376948879451,
        117.21754917578933, 116.54623114146338, 7.8556869829323386, 9.7579723060361481 };

    static bool FrozenSame(double got, double want)
    {
        if (got == want)
            return true;
        const double scale = fabs(got) > fabs(want) ? fabs(got) : fabs(want);
        return fabs(got - want) <= 1e-12 * scale;
    }

    static void CheckForms0to6Frozen()
    {
        const int nRows = 3 * 3 * 4 * 2 * 7;
        const bool record = ( sizeof(kFrozen) / sizeof(kFrozen[0]) ) != (size_t)( nRows * 4 );
        if (record)
            Fail("T64(l) frozen table has %d values, expected %d: recording", (int)( sizeof(kFrozen) / sizeof(kFrozen[0]) ), nRows * 4);
        int row = 0;
        for (int p = 0; p < 3; ++p)
            for (int s = 0; s < 3; ++s)
            {
                CColorReference cref(kFrozenStd[s]);
                const FrozenPair & fp = kFrozenPairs[p];
                ColorXYZ meas(fp.m[0], fp.m[1], fp.m[2]);
                ColorXYZ ref(fp.r[0], fp.r[1], fp.r[2]);
                for (int gw = 0; gw <= 3; ++gw)
                    for (int gs = 0; gs <= 1; ++gs)
                        for (int form = 0; form <= 6; ++form, ++row)
                        {
                            double dC = 0.0, dH = 0.0;
                            double dE = meas.GetDeltaE(fp.yWhite, ref, fp.yWhiteRef, cref, form, gs != 0, gw);
                            double dL = meas.GetDeltaLCH(fp.yWhite, ref, fp.yWhiteRef, cref, form, gs != 0, gw, dC, dH);
                            if (record)
                            {
                                printf("T64REC %.17g, %.17g, %.17g, %.17g,\n", dE, dL, dC, dH);
                                continue;
                            }
                            const double * want = &kFrozen[row * 4];
                            if (!FrozenSame(dE, want[0]) || !FrozenSame(dL, want[1]) || !FrozenSame(dC, want[2]) || !FrozenSame(dH, want[3]))
                                Fail("T64(l) pair %d std %d gw %d isGS %d form %d: (%.17g, %.17g, %.17g, %.17g), recorded (%.17g, %.17g, %.17g, %.17g), rel tol 1e-12",
                                     p, s, gw, gs, form, dE, dL, dC, dH, want[0], want[1], want[2], want[3]);
                        }
            }
    }

    // ------------------------------------------------------------------
    // Formula 7 (dE ITP) as wired into the app.
    // ------------------------------------------------------------------

    // (m) The real ColorXYZ::GetDeltaE( ..., 7, ... ) equals DeltaEITP on the
    // true-nits pair, in each spelling the app's dE sites use. The spellings are
    // written out here from the formulas of CMeasure::GetColorDENorm and
    // GetPrimaryDENorm (Measure.cpp; CMeasure is app code, not linked here):
    //   SDR:      reference relative to white = 1, YWhite = measured white,
    //             YWhiteRef = 1.0 (every family).
    //   HDR10:    raw reference 1.0 = 10000 cd/m2, tone-mapped diffuse white tm,
    //             measured white W:
    //             grid / RGB levels / exports / SatLumShift (markScale form):
    //               ref * 10000/tm, YWhite = W, YWhiteRef = W * (10000/tm) / 10000
    //             3D viewer (deScale form): ref * 10000/W, YWhite = W, YWhiteRef = 1
    //             primaries, diffuse-anchored (GetPrimaryDENorm): the reference is
    //               diffuse-white relative (raw * 10000/tm, as GetRefPrimary builds
    //               it for UHDTV3/4), YWhite = W, YWhiteRef = W / tm.
    // Every one must land on the Annex 4 pair in true cd/m2: (e)'s 2.2819.
    static double Form7(double yWhite, const double ref[3], double yWhiteRef, ColorStandard st, bool isGS, int gw)
    {
        CColorReference cref(st);
        ColorXYZ meas(kMeasXYZ[0], kMeasXYZ[1], kMeasXYZ[2]);
        ColorXYZ r(ref[0], ref[1], ref[2]);
        return meas.GetDeltaE(yWhite, r, yWhiteRef, cref, DE_FORM_ITP, isGS, gw);
    }

    struct Spelling { const char* name; double ref[3]; double yWhite; double yWhiteRef; };

    static int MakeSpellings(Spelling out[4])
    {
        const double tm = 94.37844, W = 203.0, ms = 10000.0 / tm;
        out[0].name = "SDR (relative reference, YWhite 100)";
        out[1].name = "HDR10 grid markScale form";
        out[2].name = "HDR10 3D viewer deScale form";
        out[3].name = "HDR10 primaries GetPrimaryDENorm form";
        for (int k = 0; k < 3; ++k)
        {
            const double raw = kRefXYZ[k] / 10000.0;
            out[0].ref[k] = kRefXYZ[k] / 100.0;
            out[1].ref[k] = raw * ms;
            out[2].ref[k] = raw * ( 10000.0 / W );
            out[3].ref[k] = raw * ms;
        }
        out[0].yWhite = 100.0; out[0].yWhiteRef = 1.0;
        out[1].yWhite = W;     out[1].yWhiteRef = W * ms / 10000.0;
        out[2].yWhite = W;     out[2].yWhiteRef = 1.0;
        out[3].yWhite = W;     out[3].yWhiteRef = W / tm;
        return 4;
    }

    static void CheckForm7GetDeltaE()
    {
        Spelling sp[4];
        const int n = MakeSpellings(sp);
        double v[4];
        for (int i = 0; i < n; ++i)
        {
            v[i] = Form7(sp[i].yWhite, sp[i].ref, sp[i].yWhiteRef, UHDTV2, false, 0);
            // the same pair through the pure functions directly
            double refN[3], measN[3];
            DeltaEITPNitsFromDEArgs(kMeasXYZ, sp[i].ref, sp[i].yWhite, sp[i].yWhiteRef, measN, refN);
            double direct = DeltaEITP(measN, refN);
            if (v[i] != direct)
                Fail("T64(m) %s: GetDeltaE form 7 = %.17g, DeltaEITP on its nits = %.17g, expected identical", sp[i].name, v[i], direct);
            if (!Near(v[i], 2.2819322905434656, 1e-9))
                Fail("T64(m) %s: GetDeltaE form 7 = %.17g, expected the true-nits 2.2819322905434656 (tol 1e-9)", sp[i].name, v[i]);
        }
        // the grid and the 3D viewer cannot disagree (they did under form 6)
        if (!Near(v[1], v[2], 1e-12))
            Fail("T64(m) HDR10 grid form %.17g vs 3D viewer form %.17g, expected equal (tol 1e-12)", v[1], v[2]);
    }

    // (n) Gray-world weighting is ignored by formula 7: gw 0..3 identical.
    // (o) isGS and the color standard do not enter formula 7: identical.
    static void CheckForm7Invariance()
    {
        Spelling sp[4];
        const int n = MakeSpellings(sp);
        static const ColorStandard stds[3] = { HDTV, UHDTV2, HDTVa };
        for (int i = 0; i < n; ++i)
        {
            const double base = Form7(sp[i].yWhite, sp[i].ref, sp[i].yWhiteRef, UHDTV2, false, 0);
            for (int gw = 1; gw <= 3; ++gw)
            {
                double v = Form7(sp[i].yWhite, sp[i].ref, sp[i].yWhiteRef, UHDTV2, false, gw);
                if (v != base)
                    Fail("T64(n) %s: form 7 with gw %d = %.17g, gw 0 = %.17g, expected identical", sp[i].name, gw, v, base);
            }
            for (int s = 0; s < 3; ++s)
                for (int gs = 0; gs <= 1; ++gs)
                {
                    double v = Form7(sp[i].yWhite, sp[i].ref, sp[i].yWhiteRef, stds[s], gs != 0, 0);
                    if (v != base)
                        Fail("T64(o) %s: form 7 with std %d isGS %d = %.17g, expected %.17g", sp[i].name, s, gs, v, base);
                }
        }
    }

    // (p) GetDeltaLCH form 7: 720 |dI|, 720 |dT|, 720 |dP| (literals from
    // itp_spec.py on the Annex 4 pair), whose root sum of squares is the dE.
    static void CheckForm7Components()
    {
        Spelling sp[4];
        MakeSpellings(sp);
        CColorReference cref(UHDTV2);
        ColorXYZ meas(kMeasXYZ[0], kMeasXYZ[1], kMeasXYZ[2]);
        for (int i = 0; i < 4; ++i)
        {
            ColorXYZ r(sp[i].ref[0], sp[i].ref[1], sp[i].ref[2]);
            double dC = -1.0, dH = -1.0;
            double dL = meas.GetDeltaLCH(sp[i].yWhite, r, sp[i].yWhiteRef, cref, DE_FORM_ITP, false, 0, dC, dH);
            const double got[3] = { dL, dC, dH };
            static const double want[3] = { 0.77861846620015385, 1.8407305310196209, 1.101217224206601 };
            CheckTriplet("(p) form 7 components", got, want, 1e-9);
            double dE = meas.GetDeltaE(sp[i].yWhite, r, sp[i].yWhiteRef, cref, DE_FORM_ITP, false, 0);
            if (!Near(sqrt(dL * dL + dC * dC + dH * dH), dE, 1e-12))
                Fail("T64(p) %s: components (%.17g, %.17g, %.17g) do not sum to dE %.17g (tol 1e-12)", sp[i].name, dL, dC, dH, dE);
        }
    }

    // (q) An index past the list still falls back to CIE2000, as before.
    static void CheckFormRange()
    {
        CColorReference cref(HDTV);
        ColorXYZ meas(47.5, 50.0, 54.4), ref(0.4277, 0.45, 0.49);
        const double cie2000 = meas.GetDeltaE(100.0, ref, 1.0, cref, 3, false, 0);
        static const int bad[3] = { -1, 8, 99 };
        for (int b = 0; b < 3; ++b)
        {
            double v = meas.GetDeltaE(100.0, ref, 1.0, cref, bad[b], false, 0);
            double dC, dH, dCref, dHref;
            double l = meas.GetDeltaLCH(100.0, ref, 1.0, cref, bad[b], false, 0, dC, dH);
            double lref = meas.GetDeltaLCH(100.0, ref, 1.0, cref, 3, false, 0, dCref, dHref);
            if (v != cie2000 || l != lref || dC != dCref || dH != dHref)
                Fail("T64(q) dE form %d = %.17g (LCH %.17g), expected CIE2000's %.17g (LCH %.17g)", bad[b], v, l, cie2000, lref);
        }
        const double f7 = meas.GetDeltaE(100.0, ref, 1.0, cref, DE_FORM_ITP, false, 0);
        if (f7 == cie2000)
            Fail("T64(q) form 7 = %.17g equals CIE2000: formula 7 is not reached", f7);
    }

    // (r) The pure site functions (DeltaEITP.h), literal expectations.
    static void CheckSiteFunctions()
    {
        // DeltaEITPNitsFromDEArgs: measured unchanged, reference * YWhite / YWhiteRef
        static const double m[3] = { 1.0, 2.0, 3.0 }, r[3] = { 0.1, 0.2, 0.4 };
        double mN[3], rN[3];
        DeltaEITPNitsFromDEArgs(m, r, 150.0, 0.75, mN, rN);
        static const double wantR[3] = { 20.0, 40.0, 80.0 };
        CheckTriplet("(r) DeltaEITPNitsFromDEArgs measured", mN, m, 0.0);
        CheckTriplet("(r) DeltaEITPNitsFromDEArgs reference", rN, wantR, 1e-12);

        // DEItpPairWhite: 1.0 under formula 7 only
        for (int form = 0; form <= 8; ++form)
        {
            double w = DEItpPairWhite(form, 123.4);
            double want = ( form == 7 ) ? 1.0 : 123.4;
            if (w != want)
                Fail("T64(r) DEItpPairWhite(%d, 123.4) = %.17g, expected %.17g", form, w, want);
        }

        // DEItpKindForDisplayMode, modes -1..14
        static const int wantKind[16] = {
            DEITP_REF_FREE_MATCH,                                            // -1
            DEITP_REF_GRAY, DEITP_REF_PRIMARY, DEITP_REF_FREE_MATCH,         // 0 1 2
            DEITP_REF_GRAY, DEITP_REF_GRAY,                                  // 3 4
            DEITP_REF_SAT, DEITP_REF_SAT, DEITP_REF_SAT,                     // 5 6 7
            DEITP_REF_SAT, DEITP_REF_SAT, DEITP_REF_SAT,                     // 8 9 10
            DEITP_REF_CC, DEITP_REF_FREE_MATCH, DEITP_REF_PROFILE,           // 11 12 13
            DEITP_REF_FREE_MATCH };                                          // 14
        for (int mode = -1; mode <= 14; ++mode)
        {
            int k = DEItpKindForDisplayMode(mode, false);
            if (k != wantKind[mode + 1])
                Fail("T64(r) DEItpKindForDisplayMode(%d, false) = %d, expected %d", mode, k, wantKind[mode + 1]);
            k = DEItpKindForDisplayMode(mode, true);
            if (k != DEITP_REF_GRAY)
                Fail("T64(r) DEItpKindForDisplayMode(%d, true) = %d, expected gray (%d)", mode, k, (int)DEITP_REF_GRAY);
        }

        // DEItpReferenceKnown truth table. Index bits: 8 = PQ HDR10, 4 = manual
        // generator convention, 2 = Mascior HDR CC set, 1 = diffuse-anchored
        // primary. Strings from an independent re-statement of the rule
        // (literals2.py), one per kind in DEItpRefKind order.
        static const char * table[6] = {
            "1111111111111111",   // GRAY
            "1111111101010000",   // PRIMARY
            "1111111111110000",   // SAT
            "1111111111000000",   // CC
            "1111111111111111",   // PROFILE
            "1111111100000000" }; // FREE_MATCH
        for (int kind = 0; kind < 6; ++kind)
            for (int idx = 0; idx < 16; ++idx)
            {
                const bool pq = ( idx & 8 ) != 0, man = ( idx & 4 ) != 0, mas = ( idx & 2 ) != 0, anc = ( idx & 1 ) != 0;
                const bool want = table[kind][idx] == '1';
                if (DEItpReferenceKnown(kind, pq, man, mas, anc) != want)
                    Fail("T64(r) DEItpReferenceKnown(kind %d, pq %d, manual %d, mascior %d, anchored %d) = %d, expected %d",
                         kind, pq, man, mas, anc, !want, want);
                for (int form = 0; form <= 8; ++form)
                {
                    const bool wantShown = ( form == 7 ) ? want : true;
                    if (DEFigureShownFor(form, kind, pq, man, mas, anc) != wantShown)
                        Fail("T64(r) DEFigureShownFor(form %d, kind %d, pq %d, manual %d, mascior %d, anchored %d) = %d, expected %d",
                             form, kind, pq, man, mas, anc, !wantShown, wantShown);
                }
            }
        if (DE_FORM_ITP != 7)
            Fail("T64(r) DE_FORM_ITP = %d, expected 7 (the combo's last item in all five satellites)", DE_FORM_ITP);
    }

    // ------------------------------------------------------------------
    // No measured white under dE ITP in PQ HDR10 (DeltaEITP.h, stage 3).
    // ------------------------------------------------------------------

    // (s) Shown or not, by (form, PQ, white present), literal tables from an
    // independent restatement (literals3.py). Per kind, 24 characters: forms
    // 0,3,5,6,7,8 x PQ off/on x white absent/present. Formulas 0-6 (and an
    // out-of-range 8) follow the site's white rule; dE ITP is shown without a
    // white only in PQ, for an established reference that is not the gray scale.
    static void CheckWhiteFreeTables()
    {
        static const int forms[6] = { 0, 3, 5, 6, 7, 8 };
        struct Facts { bool man, mas, anc; const char * table[6]; };
        static const Facts facts[2] = {
            { false, false, true, {
                "010101010101010101010101",   // GRAY
                "010101010101010101110101",   // PRIMARY
                "010101010101010101110101",   // SAT
                "010101010101010101110101",   // CC
                "010101010101010101110101",   // PROFILE
                "010101010101010101000101" } },// FREE_MATCH
            { true, true, false, {
                "010101010101010101010101",   // GRAY
                "010101010101010101000101",   // PRIMARY
                "010101010101010101000101",   // SAT
                "010101010101010101000101",   // CC
                "010101010101010101110101",   // PROFILE
                "010101010101010101000101" } },// FREE_MATCH
        };
        for (int f = 0; f < 2; ++f)
            for (int kind = 0; kind < 6; ++kind)
                for (int fi = 0; fi < 6; ++fi)
                    for (int pq = 0; pq <= 1; ++pq)
                        for (int white = 0; white <= 1; ++white)
                        {
                            const int idx = fi * 4 + pq * 2 + white;
                            const bool want = facts[f].table[kind][idx] == '1';
                            const bool got = DEFigureShownWithWhite(forms[fi], kind, pq != 0, facts[f].man, facts[f].mas, facts[f].anc, white != 0);
                            if (got != want)
                                Fail("T64(s) DEFigureShownWithWhite(form %d, kind %d, pq %d, manual %d, mascior %d, anchored %d, white %d) = %d, expected %d",
                                     forms[fi], kind, pq, facts[f].man, facts[f].mas, facts[f].anc, white, got, want);
                            // white-free = shown without a white under dE ITP, nothing else
                            const bool wantFree = ( forms[fi] == 7 ) && ( white == 0 ) && want;
                            if (white == 0 && DEItpWhiteFree(forms[fi], kind, pq != 0, facts[f].man, facts[f].mas, facts[f].anc) != wantFree)
                                Fail("T64(s) DEItpWhiteFree(form %d, kind %d, pq %d, manual %d, mascior %d, anchored %d) = %d, expected %d",
                                     forms[fi], kind, pq, facts[f].man, facts[f].mas, facts[f].anc, !wantFree, wantFree);
                        }
        // the dE rows of the grid
        for (int c = 0; c <= 8; ++c)
            for (int dr = 0; dr <= 1; ++dr)
            {
                const bool want = ( c == 3 ) || ( dr == 1 && c == 5 );
                if (DEItpRowIsDE(c, dr != 0) != want)
                    Fail("T64(s) DEItpRowIsDE(%d, dataRef %d) = %d, expected %d", c, dr, !want, want);
            }
    }

    // (t) White independence through the real GetDeltaE. Each site family's
    // whites as the site computes them in PQ HDR10 (tm = 94.37844, raw
    // reference 1.0 = 10000 cd/m2, references carried at s = 10000/tm as every
    // PQ site carries them) for a white of 203 cd/m2, the same white 7% high,
    // and no white:
    //   grid / levels / exports (markScale form): (W, W/tm); no white: the
    //     chain's stand-in (1000, the target peak) -> (1000, 1000/tm)
    //   ColorDENorm with whiteY <= 0 (viewer, SatLumShift): (0, 1.0), which
    //     GetDeltaE turns into (120, 1.0)
    //   GetPrimaryDENorm, diffuse-anchored: (W, W/tm); no white: (-1, -1/tm),
    //     which GetDeltaE turns into (120, 1.0)
    //   profile (ComputeProfileDEEx): (W, W/tm); no white: (0, 1.0)
    // After DEItpSpendWhites(true, s) every state must give the SAME double,
    // equal to the true-nits 2.2819322905434656 within 1e-9 (the reference lands
    // on raw * 10000 to rounding: 1e-12 relative is asserted on it). Without the
    // spend (the defect) the no-white state is off by more than 0.01.
    // DEItpSpendWhites(false, ...) leaves the whites exactly as they were.
    static void CheckWhiteIndependence()
    {
        const double tm = 94.37844, s = 10000.0 / tm, W = 203.0;
        double ref[3], raw[3];
        for (int k = 0; k < 3; ++k) { raw[k] = kRefXYZ[k] / 10000.0; ref[k] = raw[k] * s; }
        struct State { double yw, ywr; };
        // defect: the no-white spelling breaks the YWhite / YWhiteRef = tm ratio
        // the white-present one keeps (the grid's stand-in keeps it, so the
        // grid's number only moved by rounding; the others are off by far more).
        struct Family { const char * name; State st[3]; bool defect; };
        const Family fam[4] = {
            { "grid markScale form",       { { W, W / tm }, { 1.07 * W, 1.07 * W / tm }, { 1000.0, 1000.0 / tm } }, false },
            { "ColorDENorm, whiteY <= 0",  { { W, W / tm }, { 1.07 * W, 1.07 * W / tm }, { 0.0, 1.0 } },           true },
            { "GetPrimaryDENorm anchored", { { W, W / tm }, { 1.07 * W, 1.07 * W / tm }, { -1.0, -1.0 / tm } },     true },
            { "profile",                   { { W, W / tm }, { 1.07 * W, 1.07 * W / tm }, { 0.0, 1.0 } },           true },
        };
        static const char * stName[3] = { "white 203", "white 7% high", "no white" };
        for (int f = 0; f < 4; ++f)
        {
            double v[3], raw7[3];
            for (int i = 0; i < 3; ++i)
            {
                double yw = fam[f].st[i].yw, ywr = fam[f].st[i].ywr;
                raw7[i] = Form7(yw, ref, ywr, UHDTV2, false, 0);
                // the inline spelling the sites use must equal the in-place one
                const double ywInline = DEItpSpendYWhite(true, s, yw), ywrInline = DEItpSpendYWhiteRef(true, s, ywr);
                DEItpSpendWhites(true, s, yw, ywr);
                if (ywInline != yw || ywrInline != ywr || yw != 10000.0 || ywr != s)
                    Fail("T64(t) %s, %s: spent whites (%.17g, %.17g), inline (%.17g, %.17g), expected (10000, %.17g)",
                         fam[f].name, stName[i], yw, ywr, ywInline, ywrInline, s);
                v[i] = Form7(yw, ref, ywr, UHDTV2, false, 0);
                double mN[3], rN[3];
                DeltaEITPNitsFromDEArgs(kMeasXYZ, ref, yw, ywr, mN, rN);
                for (int k = 0; k < 3; ++k)
                    if (fabs(rN[k] - raw[k] * 10000.0) > 1e-12 * raw[k] * 10000.0)
                        Fail("T64(t) %s, %s: reference[%d] = %.17g cd/m2, expected raw * 10000 = %.17g (1e-12 relative)",
                             fam[f].name, stName[i], k, rN[k], raw[k] * 10000.0);
                if (!Near(v[i], 2.2819322905434656, 1e-9))
                    Fail("T64(t) %s, %s: form 7 = %.17g, expected the true-nits 2.2819322905434656 (tol 1e-9)", fam[f].name, stName[i], v[i]);
            }
            if (v[1] != v[0] || v[2] != v[0])
                Fail("T64(t) %s: form 7 = %.17g / %.17g / %.17g for %s / %s / %s, expected bit-identical",
                     fam[f].name, v[0], v[1], v[2], stName[0], stName[1], stName[2]);
            if (fam[f].defect && !(fabs(raw7[2] - raw7[0]) > 0.01))
                Fail("T64(t) %s: without the spend, no white %.17g vs white %.17g: expected the defect (> 0.01) to show",
                     fam[f].name, raw7[2], raw7[0]);
        }
        // not white-free: untouched, bit for bit
        double yw = 203.0, ywr = 203.0 / tm;
        DEItpSpendWhites(false, s, yw, ywr);
        if (yw != 203.0 || ywr != 203.0 / tm)
            Fail("T64(t) DEItpSpendWhites(false) moved the whites to (%.17g, %.17g)", yw, ywr);
        if (DEItpSpendYWhite(false, s, 203.0) != 203.0 || DEItpSpendYWhiteRef(false, s, 203.0 / tm) != 203.0 / tm)
            Fail("T64(t) DEItpSpendYWhite/YWhiteRef(false) moved a white");
        yw = 203.0; ywr = 1.0;
        DEItpSpendWhites(true, 0.0, yw, ywr);
        if (yw != 203.0 || ywr != 1.0)
            Fail("T64(t) DEItpSpendWhites(true, refScale 0) moved the whites to (%.17g, %.17g)", yw, ywr);
    }

    // (y) The CIE chart hover's shown rule for a dE line is the measures grid's
    // for the dE row of the same reading (CMeasure::GetPrimaryPageDE /
    // GetColorCheckerPageDE spend these). Literal tables, index figureShown * 2
    // + whiteFree, from UpdateGrid's bPageRowBlank / bItpRefill: a column read
    // with its reference and white shows the figure when it is shown; a list
    // column with no reference never; a list column with no white only under
    // white-free dE ITP; the white column with no white never. Then the same
    // rule through the facts the sites pass (DEFigureShownFor, DEItpWhiteFree)
    // must agree with DEFigureShownWithWhite for a white present / absent.
    static void CheckHoverShownRules()
    {
        static const char * primTable[5] = {
            "0011",   // PRIMARY_PAGE_DEDICATED
            "0011",   // PRIMARY_PAGE_LIST
            "0000",   // PRIMARY_PAGE_LIST_NO_REF
            "0001",   // PRIMARY_PAGE_LIST_NO_WHITE
            "0000" }; // PRIMARY_PAGE_WHITE_NONE
        for (int r = 0; r < 5; ++r)
            for (int fs = 0; fs <= 1; ++fs)
                for (int wf = 0; wf <= 1; ++wf)
                {
                    const bool want = primTable[r][fs * 2 + wf] == '1';
                    const bool got = PrimaryPageDEShown((PrimaryPageColumnRead)r, fs != 0, wf != 0);
                    if (got != want)
                        Fail("T64(y) PrimaryPageDEShown(read %d, figureShown %d, whiteFree %d) = %d, expected %d", r, fs, wf, got, want);
                }
        static const char * listTable[2] = {
            "0011",   // the list's points have a white (or a built-in set)
            "0001" }; // no white
        for (int nw = 0; nw <= 1; ++nw)
            for (int fs = 0; fs <= 1; ++fs)
                for (int wf = 0; wf <= 1; ++wf)
                {
                    const bool want = listTable[nw][fs * 2 + wf] == '1';
                    const bool got = PatchListPointDEShown(nw != 0, fs != 0, wf != 0);
                    if (got != want)
                        Fail("T64(y) PatchListPointDEShown(listNoWhite %d, figureShown %d, whiteFree %d) = %d, expected %d", nw, fs, wf, got, want);
                }
        static const int forms[5] = { 0, 3, 6, 7, 8 };
        for (int kind = DEITP_REF_PRIMARY; kind <= DEITP_REF_CC; kind += DEITP_REF_CC - DEITP_REF_PRIMARY)
            for (int fi = 0; fi < 5; ++fi)
                for (int pq = 0; pq <= 1; ++pq)
                    for (int man = 0; man <= 1; ++man)
                        for (int mas = 0; mas <= 1; ++mas)
                            for (int anc = 0; anc <= 1; ++anc)
                            {
                                const bool fs = DEFigureShownFor(forms[fi], kind, pq != 0, man != 0, mas != 0, anc != 0);
                                const bool wf = DEItpWhiteFree(forms[fi], kind, pq != 0, man != 0, mas != 0, anc != 0);
                                const bool withWhite = DEFigureShownWithWhite(forms[fi], kind, pq != 0, man != 0, mas != 0, anc != 0, true);
                                const bool noWhite = DEFigureShownWithWhite(forms[fi], kind, pq != 0, man != 0, mas != 0, anc != 0, false);
                                const bool got[4] = {
                                    PrimaryPageDEShown(PRIMARY_PAGE_DEDICATED, fs, wf),
                                    PrimaryPageDEShown(PRIMARY_PAGE_LIST_NO_WHITE, fs, wf),
                                    PatchListPointDEShown(false, fs, wf),
                                    PatchListPointDEShown(true, fs, wf) };
                                const bool want[4] = { withWhite, noWhite, withWhite, noWhite };
                                static const char * what[4] = { "PrimaryPageDEShown(DEDICATED)", "PrimaryPageDEShown(LIST_NO_WHITE)",
                                                                 "PatchListPointDEShown(white)", "PatchListPointDEShown(no white)" };
                                for (int k = 0; k < 4; ++k)
                                    if (got[k] != want[k])
                                        Fail("T64(y) %s for form %d, kind %d, pq %d, manual %d, mascior %d, anchored %d = %d, DEFigureShownWithWhite says %d",
                                             what[k], forms[fi], kind, pq, man, mas, anc, got[k], want[k]);
                            }
    }

    // ------------------------------------------------------------------
    // Primaries of the standards not anchored at the diffuse white, in PQ.
    // ------------------------------------------------------------------

    // (u) DEItpPrimaryTargetKnown, literal table: per ColorStandard (enum order
    // PALSECAM..CC6), the columns nCol 1..8. HDTVa and CC6: none; HDTVb: the
    // white column only; every other standard: all. Uses the Color.h enum, so a
    // renumbering of ColorStandard fails here.
    static void CheckPrimaryTargetTable()
    {
        static const struct { ColorStandard st; const char * cols; } rows[12] = {
            { PALSECAM, "11111111" }, { SDTV,   "11111111" }, { HDTV,   "11111111" },
            { HDTVa,    "00000000" }, { HDTVb,  "00000010" }, { sRGB,   "11111111" },
            { UHDTV,    "11111111" }, { UHDTV2, "11111111" }, { UHDTV3, "11111111" },
            { UHDTV4,   "11111111" }, { CUSTOM, "11111111" }, { CC6,    "00000000" } };
        for (int r = 0; r < 12; ++r)
            for (int c = 1; c <= 8; ++c)
            {
                const bool want = rows[r].cols[c - 1] == '1';
                if (DEItpPrimaryTargetKnown((int)rows[r].st, c) != want)
                    Fail("T64(u) DEItpPrimaryTargetKnown(standard %d, nCol %d) = %d, expected %d", (int)rows[r].st, c, !want, want);
            }
    }

    // (v) The PQ target of such a primary, numerically. The primaries run drives
    // the pure channels at 50.22831%, snapped to the active grid (the code
    // TmDiffuseWhiteNits evaluates at 0.5022283); with tone mapping off and the
    // default diffuse white the display's target for that code is its PQ EOTF,
    // here getL_EOTF mode 5 (* 100) and BT.2100's ItpPQEOTF, both against
    // literals from itp_spec.py's pq_eotf. The reference (luminance share,
    // white = 1) with the non-anchored GetPrimaryDENorm whites (W * 94.37844 /
    // tm, W / tm) and DEItpSpendWhites(true, 10000 / tm) must land on
    // share * PQ(code), every component, to 1e-12 relative - while that
    // branch's own implied target, reference * 94.37844, does not equal it on
    // the full-range grids (the forms 0-5 discrepancy reported, not changed).
    // The real GetDeltaE form 7 gives the same double with the anchored and
    // the non-anchored whites, equal to DeltaEITP on the true pair (1e-9).
    static void CheckPrimaryPQTarget()
    {
        struct Grid { const char * name; bool b10, lim; double pq; };
        static const Grid grids[4] = {
            { "8-bit limited",  false, true,  94.378447456599645 },
            { "10-bit limited", true,  true,  94.378447456599645 },
            { "8-bit full",     false, false, 94.074599172327183 },
            { "10-bit full",    true,  false, 94.530266971355886 } };
        static const ColorStandard stds[4] = { PALSECAM, SDTV, sRGB, HDTV };
        const double W = 203.0;
        for (int g = 0; g < 4; ++g)
        {
            const double code = SnapToVideoGrid(0.5022283, grids[g].b10, grids[g].lim);
            const double tm = getL_EOTF(code, noDataColor, noDataColor, 0.0, 0.0, 5, 94.37844, 0.0, 4000.0, 0.0, 10000.0) * 100.0;
            if (!Near(tm, grids[g].pq, 1e-12 * grids[g].pq))
                Fail("T64(v) %s: getL_EOTF of the diffuse code %.17g = %.17g cd/m2, expected PQ %.17g", grids[g].name, code, tm, grids[g].pq);
            if (!Near(ItpPQEOTF(code), grids[g].pq, 1e-12 * grids[g].pq))
                Fail("T64(v) %s: ItpPQEOTF(%.17g) = %.17g, expected %.17g", grids[g].name, code, ItpPQEOTF(code), grids[g].pq);
            const double s = 10000.0 / tm;
            for (int si = 0; si < 4; ++si)
            {
                CColorReference cref(stds[si]);
                const ColorXYZ prim[6] = { ColorXYZ(cref.GetRed()), ColorXYZ(cref.GetGreen()), ColorXYZ(cref.GetBlue()),
                                           ColorXYZ(cref.GetYellow()), ColorXYZ(cref.GetCyan()), ColorXYZ(cref.GetMagenta()) };
                for (int p = 0; p < 6; ++p)
                {
                    const double rel[3] = { prim[p][0], prim[p][1], prim[p][2] };
                    double yw = W * 94.37844 / tm, ywr = W / tm;	// the non-anchored branch
                    const double impliedY = rel[1] * yw / ywr;	// what forms 0-5 judge against
                    DEItpSpendWhites(true, s, yw, ywr);
                    double mN[3], rN[3];
                    DeltaEITPNitsFromDEArgs(kMeasXYZ, rel, yw, ywr, mN, rN);
                    for (int k = 0; k < 3; ++k)
                        if (!Near(rN[k], rel[k] * grids[g].pq, 1e-12 * fabs(rel[k] * grids[g].pq) + 1e-15))
                            Fail("T64(v) %s std %d patch %d: reference[%d] = %.17g cd/m2, expected share * PQ(code) = %.17g",
                                 grids[g].name, (int)stds[si], p, k, rN[k], rel[k] * grids[g].pq);
                    if (!grids[g].lim && !( fabs(impliedY - rel[1] * grids[g].pq) > 1e-3 * rel[1] * grids[g].pq ))
                        Fail("T64(v) %s std %d patch %d: the branch's implied target %.17g equals share * PQ(code) %.17g: expected the reported discrepancy",
                             grids[g].name, (int)stds[si], p, impliedY, rel[1] * grids[g].pq);
                    // through the real GetDeltaE: a reading 2% bright of the true target
                    ColorXYZ r(rel[0], rel[1], rel[2]);
                    ColorXYZ meas(rel[0] * grids[g].pq * 1.02, rel[1] * grids[g].pq * 1.02, rel[2] * grids[g].pq * 1.02);
                    const double vNon = meas.GetDeltaE(DEItpSpendYWhite(true, s, W * 94.37844 / tm), r, DEItpSpendYWhiteRef(true, s, W / tm), cref, DE_FORM_ITP, false, 0);
                    const double vAnc = meas.GetDeltaE(DEItpSpendYWhite(true, s, W), r, DEItpSpendYWhiteRef(true, s, W / tm), cref, DE_FORM_ITP, false, 0);
                    double m3[3] = { meas[0], meas[1], meas[2] }, t3[3];
                    for (int k = 0; k < 3; ++k) t3[k] = rel[k] * grids[g].pq;
                    const double truth = DeltaEITP(m3, t3);
                    if (vNon != vAnc || !Near(vNon, truth, 1e-9))
                        Fail("T64(v) %s std %d patch %d: form 7 non-anchored %.17g, anchored %.17g, true pair %.17g: expected identical, on the true pair (1e-9)",
                             grids[g].name, (int)stds[si], p, vNon, vAnc, truth);
                }
            }
        }
    }

    // (w) DETargetWidgetSource, literal table: forms 0,3,5,6,7,8 x levels
    // figure no/yes x levels value 0 / 0.5. Per form 4 characters, L = the
    // levels pane, F = the plain xy fallback, N = no figure. Formulas 0-6 (and
    // 8): the value decides, as the widget always did; dE ITP: the figure flag
    // decides and never falls back.
    static void CheckTargetWidgetSource()
    {
        static const int forms[6] = { 0, 3, 5, 6, 7, 8 };
        static const char * want[6] = { "FLFL", "FLFL", "FLFL", "FLFL", "NNLL", "FLFL" };
        static const double values[2] = { 0.0, 0.5 };
        for (int fi = 0; fi < 6; ++fi)
            for (int fig = 0; fig <= 1; ++fig)
                for (int v = 0; v <= 1; ++v)
                {
                    const char w = want[fi][fig * 2 + v];
                    const int wantSrc = ( w == 'L' ) ? DE_TARGET_LEVELS : ( w == 'F' ) ? DE_TARGET_PLAIN_FALLBACK : DE_TARGET_NONE;
                    const int got = DETargetWidgetSource(forms[fi], fig != 0, values[v]);
                    if (got != wantSrc)
                        Fail("T64(w) DETargetWidgetSource(form %d, figure %d, value %g) = %d, expected %d",
                             forms[fi], fig, values[v], got, wantSrc);
                }
    }

    // (x) One name per dE formula (libHCFR/DeltaEFormulaLabel.h): the full
    // 8 x 4 table of DeltaEFormulaLabel (color, gray, both, both after "dE ")
    // as literals, the
    // out-of-range fallback (CIE2000, GetDeltaE's clamp), the Preferences list
    // entries with an English and a French "Recommended", and balanced
    // parentheses in every name (the stats bar splits captions on them).
    static void CheckFormulaLabels()
    {
        // contexts: color, gray, both, both printed after "dE " (the ring note)
        static const char * want[DE_FORMULA_COUNT][4] = {
            { "CIE76(uv)", "CIE76(uv)", "CIE76(uv)",                "CIE76(uv)" },
            { "CIE76(ab)", "CIE76(ab)", "CIE76(ab)",                "CIE76(ab)" },
            { "CIE94",     "CIE94",     "CIE94",                    "CIE94" },
            { "CIE2000",   "CIE2000",   "CIE2000",                  "CIE2000" },
            { "CMC(1:1)",  "CMC(1:1)",  "CMC(1:1)",                 "CMC(1:1)" },
            { "CIE2000",   "CIE76(uv)", "CIE2000 / CIE76(uv) gray", "CIE2000 / CIE76(uv) gray" },
            { "dICtCp",    "dICtCp",    "dICtCp",                   "dICtCp" },
            { "dE ITP",    "dE ITP",    "dE ITP",                   "ITP" } };
        static const int ctx[4] = { DE_LABEL_COLOR, DE_LABEL_GRAY, DE_LABEL_BOTH, DE_LABEL_BOTH_AFTER_DE };
        if (DE_FORMULA_COUNT != 8)
            Fail("T64(x) DE_FORMULA_COUNT = %d, expected 8 (the Preferences list's 0..7)", DE_FORMULA_COUNT);
        for (int f = 0; f < DE_FORMULA_COUNT; ++f)
            for (int c = 0; c < 4; ++c)
            {
                const char * got = DeltaEFormulaLabel(f, ctx[c]);
                if (strcmp(got, want[f][c]) != 0)
                    Fail("T64(x) DeltaEFormulaLabel(%d, context %d) = \"%s\", expected \"%s\"", f, c, got, want[f][c]);
                int depth = 0, minDepth = 0;
                for (const char * p = got; *p; ++p)
                {
                    depth += ( *p == '(' ) - ( *p == ')' );
                    if (depth < minDepth) minDepth = depth;
                }
                if (depth != 0 || minDepth < 0 || strchr(got, '[') || strchr(got, ']'))
                    Fail("T64(x) DeltaEFormulaLabel(%d, context %d) = \"%s\": unbalanced parentheses or a bracket", f, c, got);
            }
        static const int bad[3] = { -1, 8, 99 };
        for (int b = 0; b < 3; ++b)
            for (int c = 0; c < 4; ++c)
                if (strcmp(DeltaEFormulaLabel(bad[b], ctx[c]), "CIE2000") != 0)
                    Fail("T64(x) DeltaEFormulaLabel(%d, context %d) = \"%s\", expected the CIE2000 fallback", bad[b], c, DeltaEFormulaLabel(bad[b], ctx[c]));
        static const char * wantList[DE_FORMULA_COUNT] = {
            "CIE76(uv)", "CIE76(ab)", "CIE94", "CIE2000", "CMC(1:1)",
            "Recommended (CIE2000 / CIE76(uv) gray)", "dICtCp", "dE ITP" };
        for (int f = 0; f < DE_FORMULA_COUNT; ++f)
        {
            const std::string e = DeltaEFormulaListEntry(f, "Recommended");
            if (e != wantList[f])
                Fail("T64(x) DeltaEFormulaListEntry(%d, \"Recommended\") = \"%s\", expected \"%s\"", f, e.c_str(), wantList[f]);
        }
        const std::string fr = DeltaEFormulaListEntry(5, "Recommand\xE9");
        if (fr != "Recommand\xE9 (CIE2000 / CIE76(uv) gray)")
            Fail("T64(x) DeltaEFormulaListEntry(5, French) = \"%s\"", fr.c_str());
    }
}

static void RunT64()
{
    printf("T64 dE ITP (BT.2124)...\n");
    T64Itp::CheckLinearRGB();
    T64Itp::CheckMeasuredITP();
    T64Itp::CheckReferenceITP();
    T64Itp::CheckFormulaStep();
    T64Itp::CheckEndToEnd();
    T64Itp::CheckIdentityAndSymmetry();
    T64Itp::CheckNoClamp();
    T64Itp::CheckPureAxes();
    T64Itp::CheckAbsoluteLevel();
    T64Itp::CheckForm6Pin();
    T64Itp::CheckForms0to6Frozen();
    T64Itp::CheckForm7GetDeltaE();
    T64Itp::CheckForm7Invariance();
    T64Itp::CheckForm7Components();
    T64Itp::CheckFormRange();
    T64Itp::CheckSiteFunctions();
    T64Itp::CheckWhiteFreeTables();
    T64Itp::CheckWhiteIndependence();
    T64Itp::CheckHoverShownRules();
    T64Itp::CheckPrimaryTargetTable();
    T64Itp::CheckPrimaryPQTarget();
    T64Itp::CheckTargetWidgetSource();
    T64Itp::CheckFormulaLabels();
}

// ---------------------------------------------------------------------------
// T70 - the measures grid's luminance rows as pure arithmetic (PrimarySet.h:
// FormatGridDeltaL, GridColorTargetY, GrayTargetYFromCurve), which the 3D
// viewer's inspect panel prints for a reading. Literal expectations restated
// from CMainView::GetItemText's luminance block: "delta L" is "=" within 0.1%
// of the reference luminance, else the signed percentage to one decimal;
// "Y target" is white x reference luminance; the gray "Y target" is x 100 for
// PQ (mode 5), x the gray white for the other EOTFs (mode >= 4, sRGB 99), and
// yblack + curve * (white - yblack) for the power laws. Pure, no golden file.
// ---------------------------------------------------------------------------
static void RunT70()
{
    printf("T70 grid luminance rows...\n");
    struct DCase { double meas, white, ref; int n; const char * want; };
    static const DCase dcases[] = {
        { 50.0,    100.0, 0.5,    24, "="       },  // exactly the reference
        { 50.04,   100.0, 0.5,    24, "="       },  // 0.08% off: inside 0.1%
        { 50.06,   100.0, 0.5,    24, "+0.1 %"  },  // 0.12% above
        { 48.85,   100.0, 0.5,    24, "-2.3 %"  },  // 2.3% below
        { 23.386,  100.0, 0.2126, 24, "+10.0 %" },  // 10% above a 709 red
        { 9.0,     200.0, 0.05,   24, "-10.0 %" },  // d = 0.045 against 0.05
        { 23.386,  100.0, 0.2126, 3,  "+1"      },  // truncated to the buffer
    };
    for (int k = 0; k < (int)(sizeof(dcases) / sizeof(dcases[0])); ++k)
    {
        char buf[24];
        memset(buf, 'x', sizeof(buf));
        FormatGridDeltaL(dcases[k].meas, dcases[k].white, dcases[k].ref, buf, dcases[k].n);
        if (strcmp(buf, dcases[k].want) != 0)
            Fail("T70 FormatGridDeltaL(%.17g, %.17g, %.17g, n %d) = \"%s\", expected \"%s\"",
                 dcases[k].meas, dcases[k].white, dcases[k].ref, dcases[k].n, buf, dcases[k].want);
    }
    // "Y target" of a color reading (tolerance 1e-12 absolute)
    if (fabs(GridColorTargetY(120.0, 0.2126) - 25.512) > 1e-12)
        Fail("T70 GridColorTargetY(120, 0.2126) = %.17g, expected 25.512", GridColorTargetY(120.0, 0.2126));
    if (fabs(GridColorTargetY(94.37844, 1.0) - 94.37844) > 1e-12)
        Fail("T70 GridColorTargetY(94.37844, 1) = %.17g, expected 94.37844", GridColorTargetY(94.37844, 1.0));
    struct GCase { int mode; double curve, white, yblack, want; };
    static const GCase gcases[] = {
        { 5,  1.0,  700.0,  0.05, 100.0 },   // PQ: absolute, x 100, white and black ignored
        { 5,  0.92, 120.0,  0.0,  92.0  },
        { 7,  0.5,  1000.0, 0.0,  500.0 },   // HLG: x the gray white
        { 4,  0.2,  100.0,  0.1,  20.0  },   // BT.1886: x the gray white, yblack not added
        { 99, 0.25, 120.0,  0.0,  30.0  },   // sRGB
        { 0,  0.5,  100.0,  0.0,  50.0  },   // power law
        { 1,  0.5,  100.0,  0.1,  50.05 },   // black compensation: laid between black and white
    };
    for (int k = 0; k < (int)(sizeof(gcases) / sizeof(gcases[0])); ++k)
    {
        const double got = GrayTargetYFromCurve(gcases[k].mode, gcases[k].curve, gcases[k].white, gcases[k].yblack);
        if (fabs(got - gcases[k].want) > 1e-9)
            Fail("T70 GrayTargetYFromCurve(mode %d, %.17g, white %.17g, black %.17g) = %.17g, expected %.17g (tol 1e-9)",
                 gcases[k].mode, gcases[k].curve, gcases[k].white, gcases[k].yblack, got, gcases[k].want);
    }
}

// ===========================================================================
// T66: data-reference pairing on the patch-list page (PatchSetPairing.h,
// issue #260 item 2). Which reading of the reference document each reading of
// this document is compared with: by index on the same built-in set, by the
// patch a row drives between two user lists, never when the sets cannot be
// matched. Every expectation is a literal index vector (-1 = no comparison).
// ===========================================================================
#include "../../libHCFR/PatchSetPairing.h"

namespace T66Pair
{
    static CsvPatchRow Row(int r, int g, int b)
    {
        CsvPatchRow row;
        row.patch = 0;
        row.r = r; row.g = g; row.b = b;
        return row;
    }

    static void Expect(const char * what, const std::vector<int> & got, const std::vector<int> & expect)
    {
        bool same = ( got.size() == expect.size() );
        for (size_t i = 0; same && i < got.size(); i++)
            same = ( got[i] == expect[i] );
        if (same)
            return;
        std::string g, e;
        char buf[16];
        for (size_t i = 0; i < got.size(); i++)    { sprintf(buf, "%s%d", i ? "," : "", got[i]);    g += buf; }
        for (size_t i = 0; i < expect.size(); i++) { sprintf(buf, "%s%d", i ? "," : "", expect[i]); e += buf; }
        Fail("T66 %s: pairs {%s}, expected {%s}", what, g.c_str(), e.c_str());
    }

    static std::vector<int> Ints(std::initializer_list<int> v) { return std::vector<int>(v); }

    static void CheckUserLists()
    {
        using namespace PatchSetPairing;
        // Three 8-bit legal patches: white, mid red, blue.
        const std::vector<CsvPatchRow> abc = { Row(235,235,235), Row(126,16,16), Row(16,16,235) };
        const std::vector<CsvPatchRow> abc2 = abc;
        const std::vector<CsvPatchRow> cab = { Row(16,16,235), Row(235,235,235), Row(126,16,16) };
        const std::vector<CsvPatchRow> axb = { Row(235,235,235), Row(200,100,50), Row(16,16,235) };
        const std::vector<CsvPatchRow> ab  = { Row(235,235,235), Row(16,16,235) };
        const std::vector<CsvPatchRow> wawW = { Row(235,235,235), Row(126,16,16), Row(235,235,235), Row(235,235,235) };
        const std::vector<CsvPatchRow> wwa  = { Row(235,235,235), Row(235,235,235), Row(126,16,16) };

        Expect("(a) identical lists",
               Pair(UserList(&abc, 8, CSV_RANGE_LEGAL), UserList(&abc2, 8, CSV_RANGE_LEGAL)), Ints({0, 1, 2}));
        Expect("(b) reordered list",
               Pair(UserList(&abc, 8, CSV_RANGE_LEGAL), UserList(&cab, 8, CSV_RANGE_LEGAL)), Ints({1, 2, 0}));
        Expect("(c) a patch the reference list lacks",
               Pair(UserList(&axb, 8, CSV_RANGE_LEGAL), UserList(&ab, 8, CSV_RANGE_LEGAL)), Ints({0, -1, 1}));
        Expect("(c') the reference list has a patch this list lacks",
               Pair(UserList(&ab, 8, CSV_RANGE_LEGAL), UserList(&axb, 8, CSV_RANGE_LEGAL)), Ints({0, 2}));
        // White three times here, twice there: the first two pair in order,
        // the third has no counterpart.
        Expect("(d) duplicates of one code",
               Pair(UserList(&wawW, 8, CSV_RANGE_LEGAL), UserList(&wwa, 8, CSV_RANGE_LEGAL)), Ints({0, 2, 1, -1}));
    }

    static void CheckGrids()
    {
        using namespace PatchSetPairing;
        // The same three patches on a 10-bit legal grid and on an 8-bit full grid.
        const std::vector<CsvPatchRow> legal8  = { Row(235,235,235), Row(16,16,16), Row(126,16,235) };
        const std::vector<CsvPatchRow> legal10 = { Row(940,940,940), Row(64,64,64), Row(504,64,940) };
        const std::vector<CsvPatchRow> full8   = { Row(255,255,255), Row(0,0,0) };
        const std::vector<CsvPatchRow> raw128  = { Row(128,128,128) };
        Expect("(e) 8-bit legal against 10-bit legal",
               Pair(UserList(&legal8, 8, CSV_RANGE_LEGAL), UserList(&legal10, 10, CSV_RANGE_LEGAL)), Ints({0, 1, 2}));
        Expect("(e') 8-bit legal against 8-bit full",
               Pair(UserList(&legal8, 8, CSV_RANGE_LEGAL), UserList(&full8, 8, CSV_RANGE_FULL)), Ints({0, 1, -1}));
        // The same code number on two bit depths is two different patches.
        Expect("(e'') code 128 at 8 bits against code 128 at 10 bits",
               Pair(UserList(&raw128, 8, CSV_RANGE_LEGAL), UserList(&raw128, 10, CSV_RANGE_LEGAL)), Ints({-1}));

        // Below black: a legal or headerless list drives black, an extended one does not.
        const std::vector<CsvPatchRow> sub  = { Row(8,8,8) };
        const std::vector<CsvPatchRow> blk  = { Row(16,16,16) };
        Expect("(f) legal code under black is black",
               Pair(UserList(&sub, 8, CSV_RANGE_LEGAL), UserList(&blk, 8, CSV_RANGE_LEGAL)), Ints({0}));
        Expect("(f') headerless code under black is black",
               Pair(UserList(&sub, 8, CSV_RANGE_NONE), UserList(&blk, 8, CSV_RANGE_LEGAL)), Ints({0}));
        Expect("(f'') extended code under black is not black",
               Pair(UserList(&sub, 8, CSV_RANGE_EXTENDED), UserList(&blk, 8, CSV_RANGE_EXTENDED)), Ints({-1}));
        // A bit depth no list declares pairs nothing, even with itself.
        Expect("(g) 12-bit list",
               Pair(UserList(&blk, 12, CSV_RANGE_LEGAL), UserList(&blk, 12, CSV_RANGE_LEGAL)), Ints({-1}));
    }

    static void CheckBuiltIn()
    {
        using namespace PatchSetPairing;
        const std::vector<CsvPatchRow> abc = { Row(235,235,235), Row(126,16,16), Row(16,16,235) };
        // Same built-in set: by index, as before (mode numbers are CC modes; 0 and 1 are two sets).
        Expect("(h) same built-in set",
               Pair(BuiltIn(1, 3), BuiltIn(1, 3)), Ints({0, 1, 2}));
        Expect("(h') same built-in set, reference has fewer readings",
               Pair(BuiltIn(1, 3), BuiltIn(1, 2)), Ints({0, 1, -1}));
        Expect("(i) different built-in sets",
               Pair(BuiltIn(0, 3), BuiltIn(1, 3)), Ints({-1, -1, -1}));
        Expect("(j) user list against built-in set",
               Pair(UserList(&abc, 8, CSV_RANGE_LEGAL), BuiltIn(1, 3)), Ints({-1, -1, -1}));
        Expect("(j') built-in set against user list",
               Pair(BuiltIn(1, 3), UserList(&abc, 8, CSV_RANGE_LEGAL)), Ints({-1, -1, -1}));
        Expect("(k) reference in user mode with no set active",
               Pair(UserList(&abc, 8, CSV_RANGE_LEGAL), UserList(NULL, 0, CSV_RANGE_NONE)), Ints({-1, -1, -1}));
        Expect("(k') this document in user mode with no set active",
               Pair(UserList(NULL, 0, CSV_RANGE_NONE), UserList(&abc, 8, CSV_RANGE_LEGAL)), Ints({}));
        if (RefIndex(Ints({4}), 0) != 4 || RefIndex(Ints({4}), 1) != -1 || RefIndex(Ints({4}), -1) != -1)
            Fail("T66 (l) RefIndex: {4}[0]=%d [1]=%d [-1]=%d, expected 4, -1, -1",
                 RefIndex(Ints({4}), 0), RefIndex(Ints({4}), 1), RefIndex(Ints({4}), -1));
    }

    static void CheckOfDocument()
    {
        using namespace PatchSetPairing;
        CUserPatchSet set;
        set.bits = 10;
        set.range = CSV_RANGE_FULL;
        set.rows = { Row(1023,1023,1023), Row(0,0,0) };
        SetIdentity u = OfDocument(true, 36, 24, &set);
        if (u.builtInMode != -1 || u.rows != &set.rows || u.count != 2 || u.bits != 10 || u.range != CSV_RANGE_FULL)
            Fail("T66 (m) OfDocument(user, set): mode %d rows %s count %d bits %d range %d, expected -1, the set's, 2, 10, %d",
                 u.builtInMode, u.rows == &set.rows ? "the set's" : "other", u.count, u.bits, u.range, CSV_RANGE_FULL);
        SetIdentity n = OfDocument(true, 36, 24, NULL);
        if (n.builtInMode != -1 || n.rows != NULL || n.count != 0)
            Fail("T66 (m') OfDocument(user, none): mode %d rows %s count %d, expected -1, NULL, 0",
                 n.builtInMode, n.rows ? "set" : "NULL", n.count);
        SetIdentity b = OfDocument(false, 5, 24, &set);
        if (b.builtInMode != 5 || b.count != 24 || b.rows != NULL)
            Fail("T66 (m'') OfDocument(built-in 5, 24): mode %d count %d rows %s, expected 5, 24, NULL",
                 b.builtInMode, b.count, b.rows ? "set" : "NULL");
    }
}

static void RunT66()
{
    printf("T66 data-reference patch pairing...\n");
    T66Pair::CheckUserLists();
    T66Pair::CheckGrids();
    T66Pair::CheckBuiltIn();
    T66Pair::CheckOfDocument();
}

// ===========================================================================
// T67: the comparator's code grid (ComparatorCodeGrid.h, issue #260 item 3).
// The Measure and the Reference triplets are printed on the grid this decides:
// the reading's own list bit depth and range; without provenance, the grid
// its wire stamp says HCFR drove it on, field for field; the generator's
// settings only for what neither carries. Literal expectations; generator
// settings are given per case (gen10 = 10-bit levels on, gen16 = 16-235 on).
// ===========================================================================
#include "../../libHCFR/ComparatorCodeGrid.h"

namespace T67Grid
{
    static void CheckForReading()
    {
        struct { const char * what; bool prov; int bits, range; bool gen10, gen16; int expBits; bool expVideo; } rows[] = {
            { "8-bit legal list on a 10-bit video output",   true,  8, 1, true,  true,  8,  true  },
            { "8-bit legal list on a 10-bit PC output",      true,  8, 1, true,  false, 8,  true  },
            { "10-bit legal list on an 8-bit video output",  true, 10, 1, false, true,  10, true  },
            { "10-bit full list on an 8-bit video output",   true, 10, 0, false, true,  10, false },
            { "8-bit extended list on a 10-bit PC output",   true,  8, 2, true,  false, 8,  true  },
            { "headerless 8-bit list on a 10-bit PC output", true,  8, -1, true, false, 8,  false },
            { "provenance with no bit depth, legal range",   true,  0, 1, true,  false, 10, true  },
            { "built-in set (no provenance), 10-bit video",  false, 0, -1, true, true,  10, true  },
            { "built-in set (no provenance), 8-bit PC",      false, 0, -1, false, false, 8, false },
            { "no provenance ignores stray fields",          false, 8, 0, true,  true,  10, true  },
        };
        for (auto & r : rows)
        {
            ComparatorCodeGrid::Grid g = ComparatorCodeGrid::ForReading(r.prov, r.bits, r.range, r.gen10, r.gen16);
            if (g.bits != r.expBits || g.video != r.expVideo)
                Fail("T67 %s: ForReading(%d, %d, %d, %d, %d) = %d-bit %s, expected %d-bit %s",
                     r.what, (int)r.prov, r.bits, r.range, (int)r.gen10, (int)r.gen16,
                     g.bits, g.video ? "video" : "PC", r.expBits, r.expVideo ? "video" : "PC");
        }
    }

    // The wire-stamp overload. wire = realDrive, wireBits, wireRange
    // (WireSetup.h: -1 unknown, 0 full, 1 limited).
    static void CheckForReadingWire()
    {
        struct { const char * what; bool prov; int bits, range; bool real; int wBits, wRange; bool gen10, gen16; int expBits; bool expVideo; } rows[] = {
            { "gray driven 10-bit full, generator now 8-bit video",     false, 0, -1, true,  10,  0, false, true,  10, false },
            { "gray driven 8-bit limited, generator now 10-bit PC",     false, 0, -1, true,   8,  1, true,  false, 8,  true  },
            { "wire with no bit depth: generator bits, wire range",    false, 0, -1, true,   0,  1, true,  false, 10, true  },
            { "wire with unknown range: wire bits, generator range",   false, 0, -1, true,  10, -1, false, true,  10, true  },
            { "wire with neither (Murideo DV, madVR): generator 10/PC",  false, 0, -1, true,   0, -1, true,  false, 10, false },
            { "wire with neither (Murideo DV, madVR): generator 8/video", false, 0, -1, true,   0, -1, false, true,  8,  true  },
            { "wire bit depth other than 8/10 is not a grid",          false, 0, -1, true,  12,  0, false, true,  8,  false },
            { "not a real drive: generator settings",                  false, 0, -1, false, 10,  0, false, true,  8,  true  },
            { "no stamp at all (defaults): generator settings",        false, 0, -1, false,  0, -1, true,  false, 10, false },
            { "provenance wins over the wire stamp",                   true,  8,  1, true,  10,  0, true,  false, 8,  true  },
            { "provenance without bits does not take the wire's",      true,  0,  1, true,   8,  0, true,  false, 10, true  },
            { "provenance without range does not take the wire's",     true,  8, -1, true,  10,  1, false, false, 8,  false },
        };
        for (auto & r : rows)
        {
            ComparatorCodeGrid::Grid g = ComparatorCodeGrid::ForReading(r.prov, r.bits, r.range, r.real, r.wBits, r.wRange, r.gen10, r.gen16);
            if (g.bits != r.expBits || g.video != r.expVideo)
                Fail("T67 %s: ForReading(%d, %d, %d, wire %d %d %d, %d, %d) = %d-bit %s, expected %d-bit %s",
                     r.what, (int)r.prov, r.bits, r.range, (int)r.real, r.wBits, r.wRange, (int)r.gen10, (int)r.gen16,
                     g.bits, g.video ? "video" : "PC", r.expBits, r.expVideo ? "video" : "PC");
        }
    }
}

static void RunT67()
{
    printf("T67 comparator code grid...\n");
    T67Grid::CheckForReading();
    T67Grid::CheckForReadingWire();
}

// ===========================================================================
// T69: the row identity a committed color checker / patch-list reading
// receives (CCStampProvenance.h, issue #260 item 4). On a user list it comes
// from the committing document's own active set, never from the target cache,
// which may hold another document's list. Literal expectations.
// ===========================================================================
#include "../../libHCFR/CCStampProvenance.h"

namespace T69Stamp
{
    static CsvPatchRow Row(int patch, int r, int g, int b, const char * name)
    {
        CsvPatchRow row;
        row.patch = patch;
        row.r = r; row.g = g; row.b = b;
        row.name = name;
        return row;
    }

    static void Expect(const char * what, const CColorProvenance & p, int patch, int seq, int bits, int range,
                       const char * name, int kind, int color)
    {
        if (p.patchNumber != patch || p.sequenceIndex != seq || p.srcBits != bits || p.srcRange != range
            || p.name != name || p.label.kind != kind || p.label.color != color)
            Fail("T69 %s: patch %d seq %d bits %d range %d name \"%s\" kind %d color %d, "
                 "expected patch %d seq %d bits %d range %d name \"%s\" kind %d color %d",
                 what, p.patchNumber, p.sequenceIndex, p.srcBits, p.srcRange, p.name.c_str(), p.label.kind, p.label.color,
                 patch, seq, bits, range, name, kind, color);
    }

    static void CheckForSlot()
    {
        using namespace CCStampProvenance;
        // Document A: a 10-bit legal list. Document B (in front, so in the cache): another list.
        CUserPatchSet a;
        a.bits = 10;
        a.range = CSV_RANGE_LEGAL;
        a.rows = { Row(1, 940,940,940, "A white"), Row(7, 940,64,64, "A red"), Row(9, 64,64,940, "A blue") };

        CColorProvenance cacheB;        // what the cache gives for slot 1 while B is in front
        cacheB.patchNumber = 42;
        cacheB.srcBits = 8;
        cacheB.srcRange = CSV_RANGE_FULL;
        cacheB.name = "B cyan";
        cacheB.label = ClassifyPatch(0, 255, 255, 8, CSV_RANGE_FULL);

        Expect("(a) user list: A's own row 1, not the cache's (B's)",
               ForSlot(true, &a, 1, cacheB), 7, 1, 10, CSV_RANGE_LEGAL, "A red", PATCH_KIND_PRIMARY, PATCH_COLOR_RED);
        Expect("(a') user list: A's own row 2",
               ForSlot(true, &a, 2, cacheB), 9, 2, 10, CSV_RANGE_LEGAL, "A blue", PATCH_KIND_PRIMARY, PATCH_COLOR_BLUE);
        Expect("(b) user mode, A has no set active: unknown, not the cache's",
               ForSlot(true, NULL, 1, cacheB), -1, 1, 0, -1, "", PATCH_KIND_UNLABELED, PATCH_COLOR_NONE);
        Expect("(c) user list, slot past A's last row: unknown",
               ForSlot(true, &a, 3, cacheB), -1, 3, 0, -1, "", PATCH_KIND_UNLABELED, PATCH_COLOR_NONE);
        Expect("(c') user list, negative slot: unknown",
               ForSlot(true, &a, -1, cacheB), -1, -1, 0, -1, "", PATCH_KIND_UNLABELED, PATCH_COLOR_NONE);
        // A built-in CSV set is one file for every document: the cache's row.
        Expect("(d) built-in set: the cache's row",
               ForSlot(false, &a, 1, cacheB), 42, 1, 8, CSV_RANGE_FULL, "B cyan", PATCH_KIND_SECONDARY, PATCH_COLOR_CYAN);
    }
}

static void RunT69()
{
    printf("T69 color checker stamp provenance...\n");
    T69Stamp::CheckForSlot();
}

// T68 - which graded patches enter a dE average (libHCFR/DEAverageRule.h).
//   (a) IsBlackTarget: no light in the target luminance, NaN included.
//   (b) IsGraySeriesBlackSlot: the 0% slot of the gray scale and near black
//       only (near white starts at a light gray; a free measure has no slot).
//   (c) TargetCounts and (d) Counts, every combination, exact.
//   (e) The 10-row patch list of the report (white, black, five grays, red,
//       cyan, blue) with its per-column dE as the grid prints them: the black
//       row is left out, so 9 rows count, average 31.1 / 9, maximum 13.5.
//   (f) FigureAbsent: graded patches but none counted -> absent; nothing
//       graded, or any patch counted -> not absent. Includes a list whose only
//       measured patch is its black target.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/DEAverageRule.h"

namespace T68Avg
{
    static void CheckBlackTarget()
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        struct { const char * what; double y; bool expect; } rows[] = {
            { "zero",               0.0,    true },
            { "negative zero",      -0.0,   true },
            { "negative",           -1e-9,  true },
            { "not a number",       nan,    true },
            { "tiny light",         1e-12,  false },
            { "half white",         0.5,    false },
            { "white",              1.0,    false },
            { "infinite",           inf,    false },
        };
        for (auto & r : rows)
            if (DEAverageRule::IsBlackTarget(r.y) != r.expect)
                Fail("T68(a) IsBlackTarget(%s) = %d, expected %d", r.what, !r.expect, r.expect);
    }

    static void CheckGrayBlackSlot()
    {
        struct { const char * what; bool startsAtBlack; int slot; bool expect; } rows[] = {
            { "gray scale 0%",              true,  0,  true },
            { "gray scale second slot",     true,  1,  false },
            { "gray scale 100% of 11",      true,  10, false },
            { "near white first slot",      false, 0,  false },
            { "near white later slot",      false, 5,  false },
            { "free measure (no slot)",     true,  -2, false },
        };
        for (auto & r : rows)
            if (DEAverageRule::IsGraySeriesBlackSlot(r.startsAtBlack, r.slot) != r.expect)
                Fail("T68(b) IsGraySeriesBlackSlot(%s) = %d, expected %d", r.what, !r.expect, r.expect);
    }

    static void CheckCounts()
    {
        struct { bool targetValid, blackTarget, expect; } trows[] = {
            { true,  false, true },
            { true,  true,  false },
            { false, false, false },
            { false, true,  false },
        };
        for (auto & r : trows)
            if (DEAverageRule::TargetCounts(r.targetValid, r.blackTarget) != r.expect)
                Fail("T68(c) TargetCounts(valid=%d, black=%d) = %d, expected %d",
                     r.targetValid, r.blackTarget, !r.expect, r.expect);

        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();
        struct { const char * what; bool targetValid; double dE; bool blackTarget; bool expect; } rows[] = {
            { "graded patch",              true,  3.3, false, true },
            { "perfect patch (dE 0)",      true,  0.0, false, true },
            { "dE not a number",           true,  nan, false, false },
            { "dE infinite",               true,  inf, false, false },
            { "black target",              true,  3.3, true,  false },
            { "black target, dE 0",        true,  0.0, true,  false },
            { "no target",                 false, 3.3, false, false },
        };
        for (auto & r : rows)
            if (DEAverageRule::Counts(r.targetValid, r.dE, r.blackTarget) != r.expect)
                Fail("T68(d) Counts(%s) = %d, expected %d", r.what, !r.expect, r.expect);
    }

    static void CheckPatchListExample()
    {
        // target luminance: white 1, black 0, the five grays, red, cyan, blue
        struct { double dE, targetY; } rows[] = {
            { 0.2, 1.0 }, { 0.0, 0.0 }, { 13.5, 0.05 }, { 2.5, 0.2 }, { 3.6, 0.4 },
            { 2.6, 0.6 }, { 2.0, 0.8 }, { 1.7, 0.2126 }, { 3.3, 0.7874 }, { 1.7, 0.0722 },
        };
        double sum = 0.0, maxv = 0.0;
        int n = 0;
        for (auto & r : rows)
        {
            if (!DEAverageRule::Counts(true, r.dE, DEAverageRule::IsBlackTarget(r.targetY)))
                continue;
            sum += r.dE;
            if (r.dE > maxv)
                maxv = r.dE;
            n++;
        }
        if (n != 9)
            Fail("T68(e) rows counted = %d, expected 9", n);
        // 0.2 + 13.5 + 2.5 + 3.6 + 2.6 + 2.0 + 1.7 + 3.3 + 1.7 = 31.1
        if (n > 0 && fabs(sum / n - 31.1 / 9.0) > 1e-12)
            Fail("T68(e) average = %.12f, expected %.12f (31.1 / 9)", sum / n, 31.1 / 9.0);
        if (maxv != 13.5)
            Fail("T68(e) maximum = %.3f, expected 13.5", maxv);
    }

    static void CheckFigureAbsent()
    {
        struct { const char * what; int graded, counted; bool expect; } rows[] = {
            { "nothing graded",                 0,  0,  false },
            { "graded, none counted",           3,  0,  true },
            { "one graded, none counted",       1,  0,  true },
            { "all graded counted",             3,  3,  false },
            { "some graded counted",            10, 9,  false },
        };
        for (auto & r : rows)
            if (DEAverageRule::FigureAbsent(r.graded, r.counted) != r.expect)
                Fail("T68(f) FigureAbsent(%s) = %d, expected %d", r.what, !r.expect, r.expect);

        // A patch list whose only measured patch is its black target (dE 0.4):
        // one graded, none counted, so the figure is absent.
        struct { double dE, targetY; } list[] = { { 0.4, 0.0 } };
        int graded = 0, counted = 0;
        for (auto & r : list)
        {
            graded++;
            if (DEAverageRule::Counts(true, r.dE, DEAverageRule::IsBlackTarget(r.targetY)))
                counted++;
        }
        if (graded != 1 || counted != 0)
            Fail("T68(f) black-only list: graded %d counted %d, expected 1 and 0", graded, counted);
        if (!DEAverageRule::FigureAbsent(graded, counted))
            Fail("T68(f) black-only list: figure not absent");
    }
}

static void RunT68()
{
    printf("T68 dE average: which patches count...\n");
    T68Avg::CheckBlackTarget();
    T68Avg::CheckGrayBlackSlot();
    T68Avg::CheckCounts();
    T68Avg::CheckPatchListExample();
    T68Avg::CheckFigureAbsent();
}

// T65 - CSV export read-back: CSpreadSheet column count (issue #257).
// CExport::CheckExistingLayout and SaveColorCheckerSheet compare the existing
// colorchecker CSV's GetTotalColumns() with the new header width (8 + 3 per Raw /
// Stimulus option) and refuse an add on a mismatch. The text-file Open() used to
// scan rows with a 0-based index into the 1-based ReadRow (0 = "next row"), so a
// header-only file - what an export writes when the colorchecker was never
// measured - counted 0 columns and every add was refused; the LAST row of a
// longer file was never counted either. Files are written byte for byte as
// CSpreadSheet::AddRow writes them: every cell quoted, joined by the separator.
// Exact integer expectations; no tolerance.
//////////////////////////////////////////////////////////////////////////
namespace T65Csv
{
    static std::string TempPath(const char* name)
    {
        char dir[MAX_PATH];
        DWORD n = GetTempPathA(MAX_PATH, dir);
        return std::string((n > 0 && n < MAX_PATH) ? dir : ".\\") + name;
    }

    // One line of cols quoted cells "<tag>1";"<tag>2";...
    static std::string Line(const char* tag, int cols, const char* sep)
    {
        std::string s;
        for (int c = 1; c <= cols; c++)
        {
            char cell[32];
            sprintf(cell, "\"%s%d\"", tag, c);
            s += cell;
            if (c != cols)
                s += sep;
        }
        return s + "\r\n";
    }

    // widths[0] is the header; returns false (and reports) when the file cannot be written
    static bool WriteCsv(const std::string& path, const int* widths, int nRows, const char* sep)
    {
        FILE* f = fopen(path.c_str(), "wb");
        if (!f)
        {
            Fail("T65 cannot write %s", path.c_str());
            return false;
        }
        for (int r = 0; r < nRows; r++)
        {
            std::string l = Line(r == 0 ? "h" : "v", widths[r], sep);
            fwrite(l.data(), 1, l.size(), f);
        }
        fclose(f);
        return true;
    }

    struct Case
    {
        const char* what;
        const char* sep;
        int nRows;
        int widths[4];
        long expectRows;
        int expectCols;
    };

    static void CheckCounts()
    {
        const Case cases[] =
        {
            // the #257 file: colorchecker never measured, no options (8 columns)
            { "header only, 8 columns",                    ";", 1, { 8 },          1, 8 },
            // header only, Raw + Stimulus (8 + 3 + 3): must still read 14, so a
            // no-option add against it stays refused (14 != 8)
            { "header only, 14 columns (Raw+Stimulus)",    ";", 1, { 14 },         1, 14 },
            { "header only, 11 columns, comma separator",  ",", 1, { 11 },         1, 11 },
            // already right before the fix; kept as the regression floor
            { "header + 1 row, 8 columns",                 ";", 2, { 8, 8 },       2, 8 },
            { "header + 3 rows, 11 columns",               ";", 4, { 11, 11, 11, 11 }, 4, 11 },
            // the widest row is the LAST one: the old scan never read it
            { "header + 2 rows, last row widest",          ";", 3, { 8, 8, 11 },   3, 11 },
        };
        for (int k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++)
        {
            const Case& c = cases[k];
            std::string path = TempPath("HCFR_T65.ColorCheckerSheet.csv");
            if (!WriteCsv(path, c.widths, c.nRows, c.sep))
                continue;
            {
                CSpreadSheet ss(path.c_str(), c.sep, false);
                if (ss.GetTotalRows() != c.expectRows)
                    Fail("T65 %s: GetTotalRows() = %ld, expected %ld", c.what, ss.GetTotalRows(), c.expectRows);
                if ((int)ss.GetTotalColumns() != c.expectCols)
                    Fail("T65 %s: GetTotalColumns() = %d, expected %d", c.what, (int)ss.GetTotalColumns(), c.expectCols);

                // the header is still read whole, cell values unquoted
                CStringArray names;
                ss.GetFieldNames(names);
                if ((int)names.GetSize() != c.widths[0])
                    Fail("T65 %s: GetFieldNames() size = %d, expected %d", c.what, (int)names.GetSize(), c.widths[0]);
                else if (names.GetAt(0) != "h1")
                    Fail("T65 %s: first field name = '%s', expected 'h1'", c.what, (LPCTSTR)names.GetAt(0));

                // an explicit read of every row still works after Open()
                for (int r = 1; r <= c.nRows; r++)
                {
                    CRowArray row;
                    if (!ss.ReadRow(row, r))
                        Fail("T65 %s: ReadRow(%d) failed", c.what, r);
                    else if ((int)row.GetSize() != c.widths[r - 1])
                        Fail("T65 %s: ReadRow(%d) size = %d, expected %d", c.what, r, (int)row.GetSize(), c.widths[r - 1]);
                }
            }
            remove(path.c_str());
        }

        // an empty file and a missing file: no rows, no columns
        {
            std::string path = TempPath("HCFR_T65.empty.csv");
            FILE* f = fopen(path.c_str(), "wb");
            if (f)
                fclose(f);
            {
                CSpreadSheet ss(path.c_str(), ";", false);
                if (ss.GetTotalRows() != 0 || ss.GetTotalColumns() != 0)
                    Fail("T65 empty file: rows %ld, columns %d, expected 0, 0", ss.GetTotalRows(), (int)ss.GetTotalColumns());
            }
            remove(path.c_str());
            {
                CSpreadSheet ss(path.c_str(), ";", false);
                if (ss.GetTotalRows() != 0 || ss.GetTotalColumns() != 0)
                    Fail("T65 missing file: rows %ld, columns %d, expected 0, 0", ss.GetTotalRows(), (int)ss.GetTotalColumns());
            }
        }
    }
}

static void RunT65()
{
    printf("T65 CSV export read-back column counts...\n");
    T65Csv::CheckCounts();
}

#include "../../libHCFR/SweepShownRule.h"

//////////////////////////////////////////////////////////////////////////
// T71 - what the CIE diagram shows of a series while a sweep measures it
// (libHCFR/SweepShownRule.h). Pure assertions, no golden file.
//
// The defect: during a saturation sweep the chart kept the previous run's
// points of the series being measured and added the new ones beside them,
// so a step showed twice until the sweep ended. Before the fix every slot of
// every series was drawn whatever the sweep state, i.e. IsShown was "true"
// for every input; the hidden cases below fail against that. The chart
// re-renders once when a series starts because the generation changes; a
// rule without that change leaves the retained chart, old points and all.
namespace T71Shown
{
    using namespace SweepShownRule;

    // A slot count for the synthetic sweeps: HCFR's default saturation steps.
    const int kSteps = 5;

    static void Expect(bool got, bool want, const char * what, int series, int slot)
    {
        if (got != want)
            Fail("T71 %s: series %d slot %d shown=%d, expected %d", what, series, slot, (int)got, (int)want);
    }

    // The decision itself, every input.
    static void CheckTruthTable()
    {
        struct Row { bool running, started, written, shown; } rows[] =
        {
            { false, false, false, true  },     // no sweep: everything shows
            { false, false, true,  true  },
            { false, true,  false, true  },     // after the sweep: kept readings show
            { false, true,  true,  true  },
            { true,  false, false, true  },     // a series the sweep has not started
            { true,  false, true,  true  },
            { true,  true,  false, false },     // the previous run's reading: hidden
            { true,  true,  true,  true  },     // this run's reading
        };
        for (int k = 0; k < (int)(sizeof(rows) / sizeof(rows[0])); k++)
        {
            bool got = IsShown(rows[k].running, rows[k].started, rows[k].written);
            if (got != rows[k].shown)
                Fail("T71 IsShown(running %d, started %d, written %d) = %d, expected %d",
                     (int)rows[k].running, (int)rows[k].started, (int)rows[k].written, (int)got, (int)rows[k].shown);
        }
    }

    // A fresh state filters nothing, running or not.
    static void CheckFresh()
    {
        State st;
        if (st.Generation() != 0)
            Fail("T71 fresh generation %u, expected 0", st.Generation());
        for (int s = 0; s < SERIES_COUNT; s++)
            for (int i = 0; i < kSteps; i++)
            {
                Expect(st.SlotShown(true, s, i), true, "fresh, running", s, i);
                Expect(st.SlotShown(false, s, i), true, "fresh, idle", s, i);
            }
    }

    // A single-color saturation sweep (MeasureRedSatScale): red starts, its
    // slots appear as they are read; slot 3 fails and keeps the previous
    // reading, which stays hidden mid-sweep and shows again at the end.
    static void CheckSingleSeries()
    {
        State st;
        st.BeginSeries(SAT_RED);
        if (st.Generation() != 1)
            Fail("T71 generation after one series start %u, expected 1", st.Generation());
        for (int i = 0; i < kSteps; i++)
            Expect(st.SlotShown(true, SAT_RED, i), false, "red started, nothing read", SAT_RED, i);
        // The other series are not measured: they stay as they are.
        for (int s = 0; s < SERIES_COUNT; s++)
            if (s != SAT_RED)
                for (int i = 0; i < kSteps; i++)
                    Expect(st.SlotShown(true, s, i), true, "series not in the sweep", s, i);

        st.NoteWritten(SAT_RED, 0);
        st.NoteWritten(SAT_RED, 1);
        st.NoteWritten(SAT_RED, 2);
        Expect(st.SlotShown(true, SAT_RED, 0), true, "red slot read this run", SAT_RED, 0);
        Expect(st.SlotShown(true, SAT_RED, 2), true, "red slot read this run", SAT_RED, 2);
        Expect(st.SlotShown(true, SAT_RED, 3), false, "red slot not read yet", SAT_RED, 3);
        Expect(st.SlotShown(true, SAT_RED, 4), false, "red slot not read yet", SAT_RED, 4);
        // Slot 3 fails (kept, not written); slot 4 passes.
        st.NoteWritten(SAT_RED, 4);
        Expect(st.SlotShown(true, SAT_RED, 3), false, "red slot kept after a failed reading, mid-sweep", SAT_RED, 3);
        Expect(st.SlotShown(true, SAT_RED, 4), true, "red slot read this run", SAT_RED, 4);
        // The sweep ends (m_binMeasure down): every slot shows, the kept one too.
        for (int i = 0; i < kSteps; i++)
            Expect(st.SlotShown(false, SAT_RED, i), true, "red after the sweep", SAT_RED, i);
        // The guard resets the state: nothing filtered even if a later
        // unrelated sweep is running.
        st.Reset();
        for (int i = 0; i < kSteps; i++)
            Expect(st.SlotShown(true, SAT_RED, i), true, "red after reset", SAT_RED, i);
        if (st.Generation() != 1)
            Fail("T71 Reset moved the generation to %u, expected 1", st.Generation());
    }

    // A multi-series sweep (MeasureAllSaturationScales): red, then green ...
    // A series' previous points leave when ITS leg starts, not before; the
    // earlier legs keep this run's readings.
    static void CheckMultiSeries()
    {
        State st;
        st.BeginSeries(SAT_RED);
        for (int i = 0; i < kSteps; i++)
            st.NoteWritten(SAT_RED, i);
        Expect(st.SlotShown(true, SAT_GREEN, 0), true, "green before its leg", SAT_GREEN, 0);
        Expect(st.SlotShown(true, CC24, 0), true, "color checker before its leg", CC24, 0);
        unsigned int g1 = st.Generation();

        st.BeginSeries(SAT_GREEN);
        if (st.Generation() == g1)
            Fail("T71 a second series start left the generation at %u", g1);
        for (int i = 0; i < kSteps; i++)
        {
            Expect(st.SlotShown(true, SAT_RED, i), true, "red leg done, this run's", SAT_RED, i);
            Expect(st.SlotShown(true, SAT_GREEN, i), false, "green leg started", SAT_GREEN, i);
            Expect(st.SlotShown(true, SAT_BLUE, i), true, "blue before its leg", SAT_BLUE, i);
        }
        st.NoteWritten(SAT_GREEN, 0);
        Expect(st.SlotShown(true, SAT_GREEN, 0), true, "green slot read this run", SAT_GREEN, 0);
        Expect(st.SlotShown(true, SAT_GREEN, 1), false, "green slot not read yet", SAT_GREEN, 1);

        // The color checker leg, with a permuted slot (MCD writes slot i+6).
        st.BeginSeries(CC24);
        st.NoteWritten(CC24, 6);
        Expect(st.SlotShown(true, CC24, 6), true, "color checker slot read this run", CC24, 6);
        Expect(st.SlotShown(true, CC24, 0), false, "color checker slot not read yet", CC24, 0);

        // A cancel mid-leg: the guard resets; every slot shows.
        st.Reset();
        for (int s = 0; s < SERIES_COUNT; s++)
            for (int i = 0; i < kSteps; i++)
                Expect(st.SlotShown(true, s, i), true, "after a cancel", s, i);

        // The next sweep's first series start differs from every generation
        // the chart may have recorded in the previous one.
        unsigned int gLast = st.Generation();
        st.BeginSeries(SAT_RED);
        if (st.Generation() <= gLast)
            Fail("T71 next sweep's generation %u not past %u", st.Generation(), gLast);
        // And a series restarted in a new sweep forgets the previous sweep's
        // written slots.
        for (int i = 0; i < kSteps; i++)
            Expect(st.SlotShown(true, SAT_RED, i), false, "red restarted in a new sweep", SAT_RED, i);
    }

    // Bad input is never filtered and never recorded.
    static void CheckBadInput()
    {
        State st;
        st.BeginSeries(-1);
        st.BeginSeries(SERIES_COUNT);
        if (st.Generation() != 0)
            Fail("T71 an unknown series moved the generation to %u", st.Generation());
        Expect(st.SlotShown(true, -1, 0), true, "unknown series", -1, 0);
        Expect(st.SlotShown(true, SERIES_COUNT, 0), true, "unknown series", SERIES_COUNT, 0);
        // A write to a series not started is ignored: it stays unfiltered,
        // and starting it later still hides that slot.
        st.NoteWritten(GRAY, 2);
        Expect(st.SlotShown(true, GRAY, 2), true, "gray not started", GRAY, 2);
        st.BeginSeries(GRAY);
        Expect(st.SlotShown(true, GRAY, 2), false, "gray started after a stray write", GRAY, 2);
        st.NoteWritten(GRAY, -1);
        Expect(st.SlotShown(true, GRAY, -1), false, "negative slot of a started series", GRAY, -1);
        // A slot far past the ones read so far.
        st.NoteWritten(GRAY, 100);
        Expect(st.SlotShown(true, GRAY, 100), true, "gray slot 100 read", GRAY, 100);
        Expect(st.SlotShown(true, GRAY, 99), false, "gray slot 99 not read", GRAY, 99);
        Expect(st.SlotShown(true, GRAY, 101), false, "gray slot 101 not read", GRAY, 101);
    }
}

static void RunT71()
{
    printf("T71 CIE diagram mid-sweep: the swept series shows this run only...\n");
    T71Shown::CheckTruthTable();
    T71Shown::CheckFresh();
    T71Shown::CheckSingleSeries();
    T71Shown::CheckMultiSeries();
    T71Shown::CheckBadInput();
}

//////////////////////////////////////////////////////////////////////////
// T72: a reading takes its reference from its own wire stamp
// (libHCFR/StampReference.h). Pure assertions, no golden files.
//
// The decision: only realDrive makes a reading stamped (a placeholder
// stimulus with realDrive false is not); R = G = B is gray, unequal is a
// color. The drive: decoded on the stamp's OWN bits and range - the API takes
// no current setting at all, so two stamps of one stimulus on different
// encodings must decode differently - or stimulus / 100 with no codes. The
// reference: SDR transfer function per channel, placed in the color space
// with white at Y = 1; under PQ the HDR pages' forward decode per channel
// (getL_EOTF with the full parameter set, / 100: 1.0 = 10000 cd/m2), placed
// in the color space or the UHDTV3/4 transport. HLG and Dolby Vision build no
// stamped color.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/StampReference.h"

namespace T72Stamp
{
    static CColorWireSetup Stamp(bool realDrive, int bits, int range, int r, int g, int b)
    {
        CColorWireSetup w;
        w.realDrive = realDrive;
        w.wireBits = bits;
        w.encodingRange = range;
        w.deviceRange = WIRE_RANGE_UNKNOWN;
        w.generatorId = WIRE_GENERATOR_GDI;
        w.outputMode = 5;
        w.wireCode[0] = r; w.wireCode[1] = g; w.wireCode[2] = b;
        return w;
    }

    static void ExpectKind(const StampDecision& d, int kind, const char* what)
    {
        if (d.kind != kind)
            Fail("T72 %s: kind %d, want %d", what, d.kind, kind);
    }

    // Exact: every expected drive below is the same double expression the
    // decode evaluates ((code - black) / (white - black), or stimulus / 100).
    static void ExpectDrive(const StampDecision& d, double r, double g, double b, const char* what)
    {
        if (!d.driveKnown)
        {
            Fail("T72 %s: drive not decoded", what);
            return;
        }
        if (d.drive[0] != r || d.drive[1] != g || d.drive[2] != b)
            Fail("T72 %s: drive %.12f %.12f %.12f, want %.12f %.12f %.12f",
                 what, d.drive[0], d.drive[1], d.drive[2], r, g, b);
    }

    static void Near(double got, double want, double tol, const char* what)
    {
        if (!(fabs(got - want) <= tol))
            Fail("T72 %s: %.10f, want %.10f (tol %g)", what, got, want, tol);
    }

    static void CheckDecision()
    {
        // A single measure with Display test colors off: the 50.196% gray
        // placeholder, realDrive false. Not stamped, whatever else it holds.
        const double placeholder[3] = { 50.196, 50.196, 50.196 };
        CColorWireSetup off = Stamp(false, 8, WIRE_RANGE_LIMITED, 126, 126, 126);
        ExpectKind(DecideStamp(&off, placeholder), STAMP_NONE, "single-measure placeholder, realDrive false");
        // The continuous-measure placeholder, 0.5%, default (unstamped) setup.
        const double cont[3] = { 0.5, 0.5, 0.5 };
        CColorWireSetup none;
        ExpectKind(DecideStamp(&none, cont), STAMP_NONE, "continuous placeholder, default setup");
        // No stamp at all (a 4.2 file) and no stimulus.
        ExpectKind(DecideStamp(NULL, placeholder), STAMP_NONE, "no stamp");
        CColorWireSetup on = Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 126, 126);
        ExpectKind(DecideStamp(&on, NULL), STAMP_NONE, "no stimulus");

        // realDrive and R = G = B: gray, with its decoded level.
        const double gray[3] = { 50.0, 50.0, 50.0 };
        StampDecision g = DecideStamp(&on, gray);
        ExpectKind(g, STAMP_GRAY, "stamped 50% gray, 8-bit limited");
        ExpectDrive(g, (126.0 - 16.0) / 219.0, (126.0 - 16.0) / 219.0, (126.0 - 16.0) / 219.0, "stamped 50% gray, 8-bit limited");

        // realDrive and unequal channels: a color, every channel decoded.
        const double orange[3] = { 200.0 / 255.0 * 100.0, 120.0 / 255.0 * 100.0, 16.0 / 255.0 * 100.0 };
        CColorWireSetup full8 = Stamp(true, 8, WIRE_RANGE_FULL, 200, 120, 16);
        StampDecision o = DecideStamp(&full8, orange);
        ExpectKind(o, STAMP_COLOR, "stamped orange 200,120,16 full 8-bit");
        ExpectDrive(o, 200.0 / 255.0, 120.0 / 255.0, 16.0 / 255.0, "stamped orange 200,120,16 full 8-bit");

        // A gray whose codes cannot be decoded is still gray (the caller's gray
        // branch places it); a color whose codes cannot be decoded is not
        // stamped (no drive to build a reference from).
        CColorWireSetup noBits = Stamp(true, 0, WIRE_RANGE_UNKNOWN, 126, 126, 126);
        StampDecision gu = DecideStamp(&noBits, gray);
        ExpectKind(gu, STAMP_GRAY, "stamped gray, codes not decodable");
        if (gu.driveKnown)
            Fail("T72 stamped gray, codes not decodable: drive reported known");
        CColorWireSetup noBitsC = Stamp(true, 0, WIRE_RANGE_UNKNOWN, 200, 120, 16);
        ExpectKind(DecideStamp(&noBitsC, orange), STAMP_NONE, "stamped color, bits unknown");
        CColorWireSetup partial = Stamp(true, 8, WIRE_RANGE_FULL, 200, -1, 16);
        ExpectKind(DecideStamp(&partial, orange), STAMP_NONE, "stamped color, one code missing");
    }

    static void CheckEncodings()
    {
        // One stimulus, 75% red, sent on four encodings. Each decodes on its
        // own grid: black..white = 16..235, 64..940, 0..255, 0..1023.
        const double red75[3] = { 75.0, 0.0, 0.0 };
        CColorWireSetup l8 = Stamp(true, 8, WIRE_RANGE_LIMITED, 180, 16, 16);
        CColorWireSetup l10 = Stamp(true, 10, WIRE_RANGE_LIMITED, 721, 64, 64);
        CColorWireSetup f8 = Stamp(true, 8, WIRE_RANGE_FULL, 191, 0, 0);
        CColorWireSetup f10 = Stamp(true, 10, WIRE_RANGE_FULL, 767, 0, 0);
        StampDecision d;
        d = DecideStamp(&l8, red75);
        ExpectKind(d, STAMP_COLOR, "75% red 8-bit limited");
        ExpectDrive(d, (180.0 - 16.0) / 219.0, 0.0, 0.0, "75% red 8-bit limited");
        d = DecideStamp(&l10, red75);
        ExpectKind(d, STAMP_COLOR, "75% red 10-bit limited");
        ExpectDrive(d, (721.0 - 64.0) / 876.0, 0.0, 0.0, "75% red 10-bit limited");
        d = DecideStamp(&f8, red75);
        ExpectKind(d, STAMP_COLOR, "75% red 8-bit full");
        ExpectDrive(d, 191.0 / 255.0, 0.0, 0.0, "75% red 8-bit full");
        d = DecideStamp(&f10, red75);
        ExpectKind(d, STAMP_COLOR, "75% red 10-bit full");
        ExpectDrive(d, 767.0 / 1023.0, 0.0, 0.0, "75% red 10-bit full");
        // The limited code 16 is black on its own grid, never 16/255.
        StampDecision k = DecideStamp(&l8, red75);
        if (k.driveKnown && k.drive[1] != 0.0)
            Fail("T72 8-bit limited code 16 decoded to %.12f, want 0", k.drive[1]);

        // No codes (madVR, Chromecast): stimulus / 100.
        const double odd[3] = { 75.0, 20.0, 5.0 };
        CColorWireSetup madvr = Stamp(true, 0, WIRE_RANGE_UNKNOWN, -1, -1, -1);
        madvr.outputMode = 2;
        d = DecideStamp(&madvr, odd);
        ExpectKind(d, STAMP_COLOR, "no-codes stamp");
        ExpectDrive(d, 75.0 / 100.0, 20.0 / 100.0, 5.0 / 100.0, "no-codes stamp");
    }

    static void CheckModeGate()
    {
        // The stamped reference is SDR only.
        const int sdr[] = { 0, 1, 2, 3, 4, 6, 99 };
        const int notSdr[] = { 5, 7, 8, 9, -1, 10 };
        for (int i = 0; i < (int)(sizeof(sdr) / sizeof(sdr[0])); i++)
            if (!StampReferenceModeIsSdr(sdr[i]))
                Fail("T72 mode %d not taken as SDR", sdr[i]);
        for (int i = 0; i < (int)(sizeof(notSdr) / sizeof(notSdr[0])); i++)
            if (StampReferenceModeIsSdr(notSdr[i]))
                Fail("T72 mode %d taken as SDR", notSdr[i]);

        // The stamped COLOR reference: the SDR modes and PQ, nothing else.
        const int colorKnown[] = { 0, 1, 2, 3, 4, 6, 99, 5 };
        const int colorUnknown[] = { 7, 8, 9, -1, 10 };
        for (int i = 0; i < (int)(sizeof(colorKnown) / sizeof(colorKnown[0])); i++)
            if (!StampColorModeIsKnown(colorKnown[i]))
                Fail("T72 mode %d: no stamped color", colorKnown[i]);
        for (int i = 0; i < (int)(sizeof(colorUnknown) / sizeof(colorUnknown[0])); i++)
            if (StampColorModeIsKnown(colorUnknown[i]))
                Fail("T72 mode %d: a stamped color", colorUnknown[i]);

        // The reader's rule on a reading: a color is stamped under SDR and,
        // when its stamp carries codes, under PQ; not under HLG or Dolby
        // Vision; a gray is stamped in every mode (CheckHdrGray); a reading
        // with no stamp (a 4.2 file) is never stamped.
        CColor reading;
        reading.SetXYZValue(ColorXYZ(20.0, 10.0, 1.0));
        reading.SetStimulusValue(ColorRGBDisplay(75.0, 0.0, 0.0));
        ExpectKind(ResolveReadingStamp(reading, 4), STAMP_NONE, "reading with no stamp, BT.1886");
        ExpectKind(ResolveReadingStamp(reading, 5), STAMP_NONE, "reading with no stamp, PQ");
        reading.SetWireSetup(Stamp(true, 8, WIRE_RANGE_FULL, 191, 0, 0));
        ExpectKind(ResolveReadingStamp(reading, 4), STAMP_COLOR, "stamped reading, BT.1886");
        ExpectKind(ResolveReadingStamp(reading, 99), STAMP_COLOR, "stamped reading, sRGB");
        ExpectKind(ResolveReadingStamp(reading, 5), STAMP_COLOR, "stamped reading, PQ");
        ExpectDrive(ResolveReadingStamp(reading, 5), 191.0 / 255.0, 0.0, 0.0, "stamped reading, PQ");
        ExpectKind(ResolveReadingStamp(reading, 7), STAMP_NONE, "stamped reading, HLG");
        ExpectKind(ResolveReadingStamp(reading, 8), STAMP_NONE, "stamped reading, Dolby Vision 8");
        ExpectKind(ResolveReadingStamp(reading, 9), STAMP_NONE, "stamped reading, Dolby Vision 9");
        // A no-codes color (madVR, Chromecast): stamped under SDR, not under
        // PQ, where nothing says how the renderer mapped the fraction.
        CColor madvrRed = reading;
        CColorWireSetup noCodes = Stamp(true, 0, WIRE_RANGE_UNKNOWN, -1, -1, -1);
        noCodes.outputMode = 2;
        madvrRed.SetWireSetup(noCodes);
        ExpectKind(ResolveReadingStamp(madvrRed, 4), STAMP_COLOR, "no-codes red, BT.1886");
        ExpectKind(ResolveReadingStamp(madvrRed, 5), STAMP_NONE, "no-codes red, PQ");
        ExpectKind(ResolveReadingStamp(madvrRed, 7), STAMP_NONE, "no-codes red, HLG");
        CColor grayReading = reading;
        grayReading.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        grayReading.SetWireSetup(Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        ExpectKind(ResolveReadingStamp(grayReading, 0), STAMP_GRAY, "stamped gray reading, power law");
        ExpectKind(ResolveReadingStamp(grayReading, 5), STAMP_GRAY, "stamped gray reading, PQ");
        ExpectDrive(ResolveReadingStamp(grayReading, 5), (126.0 - 16.0) / 219.0, (126.0 - 16.0) / 219.0, (126.0 - 16.0) / 219.0, "stamped gray reading, PQ");
        CColor placeholder = reading;
        placeholder.SetStimulusValue(ColorRGBDisplay(50.196, 50.196, 50.196));
        placeholder.SetWireSetup(CColorWireSetup());
        ExpectKind(ResolveReadingStamp(placeholder, 4), STAMP_NONE, "placeholder reading");

        // No stamped color reference under HLG or Dolby Vision, and the
        // caller's color untouched; PQ builds one (CheckPqReference has its
        // values).
        const CColorReference hdtv(HDTV);
        StampReferenceParams p(hdtv);
        const double red[3] = { 1.0, 0.0, 0.0 };
        const int noRef[] = { 7, 8, 9, -1 };
        for (int i = 0; i < (int)(sizeof(noRef) / sizeof(noRef[0])); i++)
        {
            p.eotfMode = noRef[i];
            CColor ref = noDataColor;
            if (StampedDriveReference(red, p, &ref) || ref.isValid())
                Fail("T72 a reference was built under mode %d", noRef[i]);
        }
        p.eotfMode = 5;
        CColor pqRef = noDataColor;
        if (!StampedDriveReference(red, p, &pqRef) || !pqRef.isValid())
            Fail("T72 no reference built under PQ");
    }

    // The stamped color reference under PQ (StampedDriveReference, mode 5):
    // per channel exactly the HDR pages' forward decode, getL_EOTF with the
    // full parameter set / 100 (1.0 = 10000 cd/m2), then SetRGBValue in the
    // caller's space. Exact (==) where the expectation is the same double
    // expression on the same inputs; 1e-12 where it is rearranged.
    static StampReferenceParams PqParams(const CColorReference& space, bool toneMap)
    {
        // AccuracyTest's PQ combos (DiffuseL 94.37844, mastering 0..4000,
        // BT.2390 BS 1 / WS 0 / WS1 25; target 700 cd/m2, 300 with tone
        // mapping), with a target black of 0.05 cd/m2 so the tone-mapped
        // black is not zero. White and black are ignored by mode 5.
        StampReferenceParams p(space);
        p.eotfMode = 5;
        p.white = CColor(ColorXYZ(95.047, 100.0, 108.883));
        p.black = CColor(ColorXYZ(0.0475, 0.05, 0.0544));
        p.diffuseL = 94.37844;
        p.masterMinL = 0.0;
        p.masterMaxL = 4000.0;
        p.targetMinL = 0.05;
        p.targetMaxL = toneMap ? 300.0 : 700.0;
        p.useToneMap = toneMap;
        p.targetSysGamma = 1.2;
        p.bt2390BS = 1.0;
        p.bt2390WS = 0.0;
        p.bt2390WS1 = 25.0;
        return p;
    }

    static double PqChannel(double d, const StampReferenceParams& p)
    {
        return getL_EOTF(d, p.white, p.black, p.gammaRel, p.split, 5, p.diffuseL, p.masterMinL, p.masterMaxL,
                         p.targetMinL, p.targetMaxL, p.useToneMap, FALSE, p.targetSysGamma,
                         p.bt2390BS, p.bt2390WS, p.bt2390WS1) / 100.0;
    }

    static CColor PqExpected(double r, double g, double b, const StampReferenceParams& p)
    {
        CColor e;
        e.SetRGBValue(ColorRGB(PqChannel(r, p), PqChannel(g, p), PqChannel(b, p)), p.colorSpace);
        return e;
    }

    static void ExpectSameXYZ(const CColor& got, const CColor& want, const char* what)
    {
        const ColorXYZ g = got.GetXYZValue(), w = want.GetXYZValue();
        if (g[0] != w[0] || g[1] != w[1] || g[2] != w[2])
            Fail("T72 %s: XYZ %.15g %.15g %.15g, want %.15g %.15g %.15g", what, g[0], g[1], g[2], w[0], w[1], w[2]);
    }

    static void CheckPqReference()
    {
        const CColorReference rec2020(UHDTV2);
        const double lvl = (126.0 - 16.0) / 219.0;     // code 126, 8-bit limited: the diffuse-white code
        char what[160];
        for (int tm = 0; tm < 2; tm++)
        {
            const bool toneMap = (tm == 1);
            const char* tmName = toneMap ? "PQ+BT.2390" : "PQ";
            const StampReferenceParams p = PqParams(rec2020, toneMap);
            CColor ref;

            // Per channel: three different drives, one of them 0.
            const double mixed[3] = { 0.6, 0.3, 0.0 };
            sprintf(what, "%s drive 0.6 / 0.3 / 0", tmName);
            if (!StampedDriveReference(mixed, p, &ref))
                Fail("T72 %s: no reference", what);
            else
                ExpectSameXYZ(ref, PqExpected(0.6, 0.3, 0.0, p), what);

            // Drive 0 goes through the EOTF: the tone-mapped target black
            // (targetMinL / 100, then / 100), 0 without tone mapping. Never
            // short-circuited: with tone mapping the zero channels of a red
            // lift its reference above the red channel alone.
            const double zeroWant = toneMap ? (0.05 / 100.0) / 100.0 : 0.0;
            if (PqChannel(0.0, p) != zeroWant)
                Fail("T72 %s drive 0: %.15g, want %.15g", tmName, PqChannel(0.0, p), zeroWant);
            const double red6[3] = { 0.6, 0.0, 0.0 };
            sprintf(what, "%s red 0.6, black channels", tmName);
            if (!StampedDriveReference(red6, p, &ref))
                Fail("T72 %s: no reference", what);
            else
            {
                ExpectSameXYZ(ref, PqExpected(0.6, 0.0, 0.0, p), what);
                CColor redOnly;
                redOnly.SetRGBValue(ColorRGB(PqChannel(0.6, p), 0.0, 0.0), p.colorSpace);
                if (toneMap && !(ref.GetY() > redOnly.GetY()))
                    Fail("T72 %s: Y %.15g not above the red channel alone %.15g (black lift skipped)", what, ref.GetY(), redOnly.GetY());
                if (!toneMap && ref.GetY() != redOnly.GetY())
                    Fail("T72 %s: Y %.15g, want the red channel alone %.15g", what, ref.GetY(), redOnly.GetY());
            }
            // A negative drive is drive 0.
            const double negBlack[3] = { 0.6, -0.02, 0.0 };
            sprintf(what, "%s red 0.6, a channel below black", tmName);
            if (!StampedDriveReference(negBlack, p, &ref))
                Fail("T72 %s: no reference", what);
            else
                ExpectSameXYZ(ref, PqExpected(0.6, 0.0, 0.0, p), what);

            // Above 1 is 1: never getL_EOTF's unclipped 10000 cd/m2.
            const double over[3] = { 1.25, 0.0, 0.0 };
            sprintf(what, "%s red drive 1.25", tmName);
            if (!StampedDriveReference(over, p, &ref))
                Fail("T72 %s: no reference", what);
            else
            {
                ExpectSameXYZ(ref, PqExpected(1.0, 0.0, 0.0, p), what);
                // the red share of white times the target peak at most (plus
                // at most targetMinL / 10000 for the tone-mapped black on G and
                // B), far below the red share times 1.0 (10000 cd/m2) the
                // unclamped drive gives
                const double peakY = rec2020.GetRed()[1] * p.targetMaxL / 10000.0;
                if (!toneMap)
                    Near(ref.GetY(), peakY, 1e-12, "PQ red drive 1.25 Y = red share x 700 / 10000");
                else if (!(ref.GetY() <= peakY + p.targetMinL / 10000.0 + 1e-12))
                    Fail("T72 %s: Y %.15g above the 300 cd/m2 peak %.15g", what, ref.GetY(), peakY);
                if (!(ref.GetY() < 0.1 * rec2020.GetRed()[1]))
                    Fail("T72 %s: Y %.15g, the unclamped 10000 cd/m2", what, ref.GetY());
            }

            // Equal channels: the white's chromaticity, and the gray branch's
            // target (CMeasure::GetFreeMeasurePageSetup, mode 5): valy * 100 /
            // YWhite with valy = getL_EOTF ( level, full set ), equal to the
            // stamped Y in cd/m2 (Y * 10000) over the same YWhite.
            const double gray[3] = { lvl, lvl, lvl };
            sprintf(what, "%s equal channels at code 126", tmName);
            if (!StampedDriveReference(gray, p, &ref))
                Fail("T72 %s: no reference", what);
            else
            {
                const ColorxyY w(rec2020.GetWhite());
                const ColorxyY g(ref.GetXYZValue());
                Near(g[0], w[0], 1e-9, "PQ equal channels x on the white");
                Near(g[1], w[1], 1e-9, "PQ equal channels y on the white");
                const double valy = getL_EOTF(lvl, p.white, p.black, p.gammaRel, p.split, 5, p.diffuseL, p.masterMinL, p.masterMaxL,
                                              p.targetMinL, p.targetMaxL, p.useToneMap, FALSE, p.targetSysGamma,
                                              p.bt2390BS, p.bt2390WS, p.bt2390WS1);
                const double yWhites[2] = { 700.0, 155.0 };
                for (int k = 0; k < 2; k++)
                    Near(ref.GetY() * 10000.0 / yWhites[k], valy * 100.0 / yWhites[k], 1e-12, "PQ equal channels = the gray branch's target");
                ExpectSameXYZ(ref, PqExpected(lvl, lvl, lvl, p), what);
            }

            // UHDTV3 / UHDTV4: placed in the transport (BT.2020), not in the
            // inner gamut: 100% red code lands on BT.2020 red's chromaticity.
            const ColorStandard inner[2] = { UHDTV3, UHDTV4 };
            const char* innerName[2] = { "UHDTV3", "UHDTV4" };
            const double innerRedX[2] = { 0.680, 0.640 };
            for (int s = 0; s < 2; s++)
            {
                const CColorReference transport = ContainerTransportReference(CColorReference(inner[s]));
                const StampReferenceParams pt = PqParams(transport, toneMap);
                const double r[3] = { lvl, 0.0, 0.0 };
                sprintf(what, "%s %s red in the transport", tmName, innerName[s]);
                if (!StampedDriveReference(r, pt, &ref))
                {
                    Fail("T72 %s: no reference", what);
                    continue;
                }
                ExpectSameXYZ(ref, PqExpected(lvl, 0.0, 0.0, pt), what);
                if (!toneMap)
                {
                    // no black lift: the single channel keeps BT.2020 red's xy
                    const ColorxyY xyY(ref.GetXYZValue());
                    Near(xyY[0], 0.708, 1e-9, "PQ UHDTV3/4 red x is BT.2020 red");
                    Near(xyY[1], 0.292, 1e-9, "PQ UHDTV3/4 red y is BT.2020 red");
                    if (!(fabs(xyY[0] - innerRedX[s]) > 0.02))
                        Fail("T72 %s: x %.6f is the inner gamut's red", what, xyY[0]);
                }
            }
        }
    }

    static void CheckReference()
    {
        const CColorReference rec709(HDTV);
        StampReferenceParams p(rec709);
        p.eotfMode = 0;
        p.gamma = 2.2;
        CColor ref;

        // 100% red is the standard's red primary at its luminance share of
        // white (CColorReference::GetRed, white Y = 1). Same matrix, so 1e-12.
        const double red[3] = { 1.0, 0.0, 0.0 };
        const int modes[] = { 0, 4, 6, 99 };
        for (int m = 0; m < 4; m++)
        {
            p.eotfMode = modes[m];
            if (!StampedDriveReference(red, p, &ref))
            {
                Fail("T72 100%% red, mode %d: no reference", modes[m]);
                continue;
            }
            const ColorXYZ want = rec709.GetRed();
            const ColorXYZ got = ref.GetXYZValue();
            for (int c = 0; c < 3; c++)
                Near(got[c], want[c], 1e-12, "100% red XYZ against the red primary");
        }

        // 75% red, power law 2.2, Rec.709 / D65 as HCFR defines them
        // (primaries 0.64,0.33 0.30,0.60 0.15,0.06; white 0.312712,0.329008).
        // Hand derivation: the red luminance share Y_R solves
        // [X_R X_G X_B; Y_R Y_G Y_B; Z_R Z_G Z_B] * S = W with each primary at
        // Y = 1 and W the white at Y = 1: Y_R = S_R = 0.2126575 (to 7 places).
        // 0.75 ^ 2.2 = exp(2.2 * ln 0.75) = 0.5310492. Y = 0.2126575 * 0.5310492
        // = 0.1129316. Chromaticity stays the red primary's: a single channel
        // only scales the red column. Tolerances: Y 5e-7 (7-place literals),
        // xy 1e-9.
        const double red75[3] = { 0.75, 0.0, 0.0 };
        p.eotfMode = 0;
        if (!StampedDriveReference(red75, p, &ref))
            Fail("T72 75%% red power 2.2: no reference");
        else
        {
            const ColorxyY xyY = ref.GetxyYValue();
            Near(xyY[0], 0.64, 1e-9, "75% red power 2.2 x");
            Near(xyY[1], 0.33, 1e-9, "75% red power 2.2 y");
            Near(xyY[2], 0.1129316, 5e-7, "75% red power 2.2 Y");
        }
        // Same drive under sRGB (mode 99): ((0.75 + 0.055) / 1.055) ^ 2.4
        // = 0.5225216; Y = 0.2126575 * 0.5225216 = 0.1111181 (5e-7).
        p.eotfMode = 99;
        if (!StampedDriveReference(red75, p, &ref))
            Fail("T72 75%% red sRGB: no reference");
        else
            Near(ref.GetY(), 0.1111181, 5e-7, "75% red sRGB Y");
        // BT.1886 takes the existing curve with the gray scale's white and
        // black: the reference is Y_R times getL_EOTF itself (1e-12).
        p.eotfMode = 4;
        p.white = CColor(ColorXYZ(95.047, 100.0, 108.883));
        p.black = CColor(ColorXYZ(0.0475, 0.05, 0.0544));
        p.gammaRel = 0.0;
        p.split = 0.0;
        if (!StampedDriveReference(red75, p, &ref))
            Fail("T72 75%% red BT.1886: no reference");
        else
            Near(ref.GetY(), rec709.GetRed()[1] * getL_EOTF(0.75, p.white, p.black, 0.0, 0.0, 4), 1e-12, "75% red BT.1886 Y");

        // A gray drive lies on the color space's white point, for two whites.
        const double gray[3] = { 0.5, 0.5, 0.5 };
        p.eotfMode = 0;
        if (!StampedDriveReference(gray, p, &ref))
            Fail("T72 50%% gray: no reference");
        else
        {
            const ColorxyY w(rec709.GetWhite());
            const ColorxyY g = ref.GetxyYValue();
            Near(g[0], w[0], 1e-9, "50% gray x on the D65 white");
            Near(g[1], w[1], 1e-9, "50% gray y on the D65 white");
            Near(g[2], pow(0.5, 2.2), 1e-12, "50% gray Y = 0.5 ^ 2.2");
        }
        const CColorReference rec709d50(HDTV, D50);
        StampReferenceParams p50(rec709d50);
        p50.eotfMode = 0;
        p50.gamma = 2.4;
        if (!StampedDriveReference(gray, p50, &ref))
            Fail("T72 50%% gray D50: no reference");
        else
        {
            const ColorxyY w(rec709d50.GetWhite());
            const ColorxyY g = ref.GetxyYValue();
            Near(g[0], w[0], 1e-9, "50% gray x on the D50 white");
            Near(g[1], w[1], 1e-9, "50% gray y on the D50 white");
        }

        // The profile path's clamp: below black is black, above white
        // (a super-white code) is white.
        const double out[3] = { 1.05, -0.02, 0.0 };
        p.eotfMode = 0;
        if (!StampedDriveReference(out, p, &ref))
            Fail("T72 out-of-range drive: no reference");
        else
        {
            const ColorXYZ want = rec709.GetRed();
            for (int c = 0; c < 3; c++)
                Near(ref.GetXYZValue()[c], want[c], 1e-12, "super-white red clamps to the red primary");
        }

        // The basis is the caller's: BT.2020 red is not Rec.709 red.
        const CColorReference rec2020(UHDTV2);
        StampReferenceParams p2020(rec2020);
        p2020.eotfMode = 0;
        if (!StampedDriveReference(red, p2020, &ref))
            Fail("T72 BT.2020 red: no reference");
        else
        {
            const ColorxyY xyY = ref.GetxyYValue();
            Near(xyY[0], 0.708, 1e-9, "BT.2020 red x");
            Near(xyY[1], 0.292, 1e-9, "BT.2020 red y");
        }
    }

    // The free-measures rule (MatchFreeMeasure, StampDriveFamily): which
    // reference one free measure is judged against, the answer the measures
    // grid, the RGB levels and target panes and the 3D viewer share
    // (CMeasure::GetFreeMeasureReference gathers the facts). The distances are
    // synthetic stand-ins for CColor::GetDeltaxy; every expectation is an
    // exact integer (kind, family), so there is no tolerance.
    static void ExpectMatch(const FreeMeasureMatch& m, int kind, int family, const char* what)
    {
        if (m.kind != kind || m.family != family)
            Fail("T72 free measure %s: kind %d family %d, want kind %d family %d",
                 what, m.kind, m.family, kind, family);
    }

    static void CheckFreeMeasureRule()
    {
        const double far6[6] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double on6[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
        const double noDrive[3] = { 0.0, 0.0, 0.0 };
        const double red75[3] = { 0.75, 0.0, 0.0 };
        const double orange[3] = { 200.0 / 255.0, 120.0 / 255.0, 16.0 / 255.0 };

        // The drive's family: exactly one channel above 0 is that primary, two
        // EQUAL channels above 0 that secondary, anything else none.
        struct FamilyCase { double d[3]; int family; const char* what; };
        const FamilyCase fam[] =
        {
            { { 0.75, 0.0, 0.0 }, FREE_FAMILY_RED, "75% red" },
            { { 0.0, 1.0, 0.0 }, FREE_FAMILY_GREEN, "100% green" },
            { { 0.0, 0.0, 0.25 }, FREE_FAMILY_BLUE, "25% blue" },
            { { 0.5, 0.5, 0.0 }, FREE_FAMILY_YELLOW, "50% yellow" },
            { { 0.0, 0.8, 0.8 }, FREE_FAMILY_CYAN, "80% cyan" },
            { { 0.6, 0.0, 0.6 }, FREE_FAMILY_MAGENTA, "60% magenta" },
            { { 0.5, -0.01, 0.0 }, FREE_FAMILY_RED, "red with a below-black green" },
            { { 0.6, 0.59, 0.0 }, FREE_FAMILY_NONE, "unequal red and green" },
            { { 200.0 / 255.0, 120.0 / 255.0, 16.0 / 255.0 }, FREE_FAMILY_NONE, "orange" },
            { { 0.5, 0.5, 0.5 }, FREE_FAMILY_NONE, "gray" },
            { { 0.0, 0.0, 0.0 }, FREE_FAMILY_NONE, "black" }
        };
        for (int i = 0; i < (int)(sizeof(fam) / sizeof(fam[0])); i++)
        {
            const int got = StampDriveFamily(fam[i].d);
            if (got != fam[i].family)
                Fail("T72 drive family of %s: %d, want %d", fam[i].what, got, fam[i].family);
        }

        // 1. A stamped gray is a gray, whatever its chromaticity says.
        ExpectMatch(MatchFreeMeasure(STAMP_GRAY, noDrive, 0.5, on6), FREE_REF_GRAY, FREE_FAMILY_NONE, "stamped gray far from white");

        // 2. A stamped color is a color of its drive's family; no distance is
        // read, not even a white match.
        ExpectMatch(MatchFreeMeasure(STAMP_COLOR, red75, 0.0, on6), FREE_REF_COLOR, FREE_FAMILY_RED, "stamped 75% red on the white");
        ExpectMatch(MatchFreeMeasure(STAMP_COLOR, orange, 1.0, far6), FREE_REF_COLOR, FREE_FAMILY_NONE, "stamped orange");

        // 3. No usable stamp: the chromaticity ladder, strict < 0.05.
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 0.0499, far6), FREE_REF_GRAY, FREE_FAMILY_NONE, "white match at 0.0499");
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 0.05, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "white at exactly 0.05");
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 0.04, on6), FREE_REF_GRAY, FREE_FAMILY_NONE, "white before every target");
        const char* names[6] = { "red alone", "green alone", "blue alone", "yellow alone", "cyan alone", "magenta alone" };
        for (int i = 0; i < 6; i++)
        {
            double d[6] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
            d[i] = 0.0499;
            ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 1.0, d), FREE_REF_COLOR, i, names[i]);
        }
        // The first in the ladder's order wins, not the nearest.
        const double greenThenBlue[6] = { 1.0, 0.049, 0.001, 1.0, 1.0, 1.0 };
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 1.0, greenThenBlue), FREE_REF_COLOR, FREE_FAMILY_GREEN, "green before a nearer blue");
        const double blueThenYellow[6] = { 1.0, 1.0, 0.03, 0.0, 1.0, 1.0 };
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 1.0, blueThenYellow), FREE_REF_COLOR, FREE_FAMILY_BLUE, "primaries before secondaries");
        const double edge6[6] = { 0.05, 0.05, 0.05, 0.05, 0.05, 0.05 };
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 0.05, edge6), FREE_REF_NONE, FREE_FAMILY_NONE, "every distance exactly 0.05");
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 1.0, edge6), FREE_REF_NONE, FREE_FAMILY_NONE, "every target exactly 0.05, white far");
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, 1.0, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "no match");
        // An undefined distance (no light, no xy) is never a match.
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const double nan6[6] = { nan, nan, nan, nan, nan, nan };
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, noDrive, nan, nan6), FREE_REF_NONE, FREE_FAMILY_NONE, "NaN distances");
        // Without a usable stamp the drive is not read.
        ExpectMatch(MatchFreeMeasure(STAMP_NONE, red75, 1.0, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "unstamped, drive ignored");
    }

    // The three stamp states (FreeMeasureStampStateOf, MatchFreeMeasureReading):
    // displayed, stamped but not displayed, and no stamp at all - on a reading,
    // across a save and reopen, and in the rule. Every expectation is an exact
    // integer (state, kind, family): no tolerance.
    static void ExpectState(const CColor& c, int state, const char* what)
    {
        const int got = FreeMeasureStampStateOf(c);
        if (got != state)
            Fail("T72 stamp state of %s: %d, want %d", what, got, state);
    }

    static bool Reopen(const T19Ext::Bytes& b, CColor& out, const char* what)
    {
        CException* e = T19Ext::Load(b, &out, 1);
        if (e)
        {
            e->Delete();
            Fail("T72 %s: the load threw", what);
            return false;
        }
        return true;
    }

    static void CheckStampStates()
    {
        const double far6[6] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double on6[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
        const double redOnly[6] = { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double blueOnly[6] = { 1.0, 1.0, 0.0, 1.0, 1.0, 1.0 };
        const double noDrive[3] = { 0.0, 0.0, 0.0 };
        const double red75[3] = { 0.75, 0.0, 0.0 };

        // On a reading.
        CColor fresh;
        ExpectState(fresh, FREE_STAMP_ABSENT, "a new reading");
        CColor unstamped(0.25, 0.5, 0.75);
        unstamped.SetStimulusValue(ColorRGBDisplay(75.0, 0.0, 0.0));
        ExpectState(unstamped, FREE_STAMP_ABSENT, "a stimulus and no stamp");
        CColor placeholder(0.25, 0.5, 0.75);
        placeholder.SetStimulusValue(ColorRGBDisplay(50.196, 50.196, 50.196));
        placeholder.SetWireSetup(CColorWireSetup());
        ExpectState(placeholder, FREE_STAMP_NOT_DISPLAYED, "a placeholder (default stamp)");
        CColor notShown(0.25, 0.5, 0.75);
        notShown.SetStimulusValue(ColorRGBDisplay(75.0, 0.0, 0.0));
        notShown.SetWireSetup(Stamp(false, 8, WIRE_RANGE_FULL, 191, 0, 0));
        ExpectState(notShown, FREE_STAMP_NOT_DISPLAYED, "a stamp with codes, realDrive false");
        CColor shown = notShown;
        shown.SetWireSetup(Stamp(true, 8, WIRE_RANGE_FULL, 191, 0, 0));
        ExpectState(shown, FREE_STAMP_DISPLAYED, "a stamp with realDrive");
        CColor cleared = shown;
        cleared.ClearWireSetup();
        ExpectState(cleared, FREE_STAMP_ABSENT, "a stamp cleared");

        // Across a save and reopen: each state reads back as itself, and a
        // reading from a file written before the stamp (the pre-trailer base-1
        // layout 4.2 stores, T19's kGoldenBase1) stays without one when this
        // build saves it again.
        CColor back;
        if (Reopen(T19Ext::Store(placeholder), back, "placeholder reopened"))
            ExpectState(back, FREE_STAMP_NOT_DISPLAYED, "a placeholder, saved and reopened");
        if (Reopen(T19Ext::Store(notShown), back, "not displayed reopened"))
            ExpectState(back, FREE_STAMP_NOT_DISPLAYED, "realDrive false with codes, saved and reopened");
        if (Reopen(T19Ext::Store(shown), back, "displayed reopened"))
            ExpectState(back, FREE_STAMP_DISPLAYED, "realDrive, saved and reopened");
        if (Reopen(T19Ext::Store(unstamped), back, "unstamped reopened"))
            ExpectState(back, FREE_STAMP_ABSENT, "no stamp, saved and reopened");
        const T19Ext::Bytes old42(T19Ext::kGoldenBase1, T19Ext::kGoldenBase1 + sizeof T19Ext::kGoldenBase1);
        CColor from42;
        if (Reopen(old42, from42, "4.2 reading"))
        {
            ExpectState(from42, FREE_STAMP_ABSENT, "a 4.2 reading");
            CColor resaved;
            if (Reopen(T19Ext::Store(from42), resaved, "4.2 reading re-saved"))
                ExpectState(resaved, FREE_STAMP_ABSENT, "a 4.2 reading saved again by this build");
        }

        // The rule. State 2: on the white, a white-balance reading; anywhere
        // else no reference - never a primary - whatever the stamp kind passed
        // with it (CheckWhiteBalance has the 0.05 edge).
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 0.0, far6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, on the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 1.0, redOnly), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, on 100% red");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 0.0, on6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, every distance 0");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_GRAY, noDrive, 0.0, on6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, gray kind");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_COLOR, red75, 0.0, on6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, color kind");
        // State 3: the chromaticity match, strict < 0.05.
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 0.0, far6), FREE_REF_GRAY, FREE_FAMILY_NONE, "no stamp, on the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 1.0, redOnly), FREE_REF_COLOR, FREE_FAMILY_RED, "no stamp, on 100% red");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 0.05, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "no stamp, white at exactly 0.05");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 1.0, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "no stamp, no match");
        // State 1: the stamp, and the chromaticity match where the stamp gives
        // no reference (a color under HLG or Dolby Vision, a no-codes color
        // under PQ, codes not decodable).
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_GRAY, noDrive, 0.5, on6), FREE_REF_GRAY, FREE_FAMILY_NONE, "displayed gray far from white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_COLOR, red75, 0.0, on6), FREE_REF_COLOR, FREE_FAMILY_RED, "displayed 75% red on the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_NONE, noDrive, 0.0, far6), FREE_REF_GRAY, FREE_FAMILY_NONE, "displayed, no stamped reference, on the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_NONE, noDrive, 1.0, blueOnly), FREE_REF_COLOR, FREE_FAMILY_BLUE, "displayed, no stamped reference, on 100% blue");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_NONE, noDrive, 1.0, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "displayed, no stamped reference, no match");

        // End to end on readings, the kind from ResolveReadingStamp and the
        // distance a stand-in: a gray placeholder on the white is a
        // white-balance reading, before and after a reopen; a displayed gray
        // under PQ (a gray by its stamp) and a 4.2 reading on the white are
        // grays.
        ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(placeholder), ResolveReadingStamp(placeholder, 4).kind, noDrive, 0.0, far6),
                    FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "placeholder gray on the white");
        CColor placeholderBack;
        if (Reopen(T19Ext::Store(placeholder), placeholderBack, "placeholder reopened (rule)"))
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(placeholderBack), ResolveReadingStamp(placeholderBack, 4).kind, noDrive, 0.0, far6),
                        FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "placeholder gray on the white, reopened");
        CColor shownGray(0.25, 0.5, 0.75);
        shownGray.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        shownGray.SetWireSetup(Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(shownGray), ResolveReadingStamp(shownGray, 5).kind, noDrive, 0.0, far6),
                    FREE_REF_GRAY, FREE_FAMILY_NONE, "displayed gray under PQ on the white");
        ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(from42), ResolveReadingStamp(from42, 4).kind, noDrive, 0.0, far6),
                    FREE_REF_GRAY, FREE_FAMILY_NONE, "4.2 reading on the white");

        // A Murideo Dolby Vision patch (GDIGenerator.cpp, DisplayRGBColorMurideo) is
        // recorded as displayed with bits, encoding range and codes unknown - the
        // madVR / Chromecast form - under outputMode 9 (Seven-G) or 10 (SIX-G). It
        // is displayed, before and after a save and reopen, with every field kept.
        // Under Dolby Vision (8, 9) and PQ its gray is a gray by its stamp at the
        // requested level (no codes: stimulus / 100), as in every other mode; a
        // color there has no stamped reference, so the chromaticity match decides.
        // Its gray level and, under SDR, its drive are stimulus / 100. Exact:
        // integers and the same double expression.
        for (int mode = 9; mode <= 10; ++mode)
        {
            CColorWireSetup dv;
            dv.realDrive = true;
            dv.generatorId = WIRE_GENERATOR_GDI;
            dv.outputMode = mode;
            CColor dvGray(0.25, 0.5, 0.75);
            dvGray.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
            dvGray.SetWireSetup(dv);
            ExpectState(dvGray, FREE_STAMP_DISPLAYED, "Murideo DV gray, codes unknown");
            if (Reopen(T19Ext::Store(dvGray), back, "Murideo DV gray reopened"))
            {
                ExpectState(back, FREE_STAMP_DISPLAYED, "Murideo DV gray, saved and reopened");
                if (back.GetWireSetup() != dv)
                    Fail("T72 Murideo DV stamp (outputMode %d) changed across a save and reopen", mode);
            }
            ExpectKind(ResolveReadingStamp(dvGray, 8), STAMP_GRAY, "Murideo DV gray, Dolby Vision 8");
            ExpectDrive(ResolveReadingStamp(dvGray, 8), 50.0 / 100.0, 50.0 / 100.0, 50.0 / 100.0, "Murideo DV gray, Dolby Vision 8");
            ExpectKind(ResolveReadingStamp(dvGray, 9), STAMP_GRAY, "Murideo DV gray, Dolby Vision 9");
            ExpectDrive(ResolveReadingStamp(dvGray, 9), 50.0 / 100.0, 50.0 / 100.0, 50.0 / 100.0, "Murideo DV gray, Dolby Vision 9");
            ExpectKind(ResolveReadingStamp(dvGray, 5), STAMP_GRAY, "Murideo DV gray, PQ");
            ExpectDrive(ResolveReadingStamp(dvGray, 5), 50.0 / 100.0, 50.0 / 100.0, 50.0 / 100.0, "Murideo DV gray, PQ");
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(dvGray), ResolveReadingStamp(dvGray, 8).kind, noDrive, 0.0, far6),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, "Murideo DV gray on the white");
            CColor dvRed = dvGray;
            dvRed.SetStimulusValue(ColorRGBDisplay(75.0, 0.0, 0.0));
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(dvRed), ResolveReadingStamp(dvRed, 9).kind, noDrive, 1.0, redOnly),
                        FREE_REF_COLOR, FREE_FAMILY_RED, "Murideo DV red on 100% red");
            double prop = -1.0;
            if (!ReadingWireGrayProp(dvGray, &prop) || prop != 50.0 / 100.0)
                Fail("T72 Murideo DV gray (outputMode %d): gray level %.12f, want stimulus / 100", mode, prop);
            if (ReadingWireGrayProp(dvRed, &prop))
                Fail("T72 Murideo DV red (outputMode %d): given a gray level", mode);
            const StampDecision sdr = ResolveReadingStamp(dvRed, 4);
            ExpectKind(sdr, STAMP_COLOR, "Murideo DV red, BT.1886");
            ExpectDrive(sdr, 75.0 / 100.0, 0.0 / 100.0, 0.0 / 100.0, "Murideo DV red, BT.1886");
        }
    }

    // Stamped grays in every transfer-function mode (ResolveReadingStamp's
    // gate). Under PQ (5), HLG (7) and Dolby Vision (8, 9) a displayed reading
    // whose stamp places an equal R = G = B level is a gray by its stamp, on
    // the white or far from it, and its level is the stamped one, not its
    // column's. A stamped color with codes is a color by its stamp under PQ
    // and keeps the chromaticity match under HLG and Dolby Vision; a reading
    // stamped as not displayed, and one with no stamp, are unchanged. Every
    // expectation is an exact integer or an exact double: no tolerance.
    static void CheckHdrGray()
    {
        const int modes[4] = { 5, 7, 8, 9 };
        const char* names[4] = { "PQ", "HLG", "DV 8", "DV 9" };
        const double far6[6] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double redOnly[6] = { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double noDrive[3] = { 0.0, 0.0, 0.0 };
        const double lvl = (126.0 - 16.0) / 219.0;     // code 126, 8-bit limited
        char what[160];

        // A stamped 50% gray measured on the white, and one measured far
        // from it (the distances are handed to the rule as the caller
        // measures them: 0 on the white, 0.30 off it and on 100% red).
        CColor onWhite(95.047, 100.0, 108.883);
        onWhite.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        onWhite.SetWireSetup(Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        CColor offWhite(40.0, 20.0, 2.0);
        offWhite.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        offWhite.SetWireSetup(Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        // A stamped 75% red, displayed.
        CColor color(40.0, 20.0, 2.0);
        color.SetStimulusValue(ColorRGBDisplay(75.0, 0.0, 0.0));
        color.SetWireSetup(Stamp(true, 8, WIRE_RANGE_FULL, 191, 0, 0));
        // A gray stamped as not displayed, and a gray with no stamp at all.
        CColor notShown(95.047, 100.0, 108.883);
        notShown.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        notShown.SetWireSetup(Stamp(false, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        CColor noStamp(95.047, 100.0, 108.883);
        noStamp.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        // Grays whose stamp places no level: unequal codes, bits unknown.
        CColor unequal(95.047, 100.0, 108.883);
        unequal.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        unequal.SetWireSetup(Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 127, 126));
        CColor noBits(95.047, 100.0, 108.883);
        noBits.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        noBits.SetWireSetup(Stamp(true, 0, WIRE_RANGE_UNKNOWN, 126, 126, 126));
        // A gray with no codes (madVR, Chromecast): stimulus / 100.
        CColor madvr(40.0, 20.0, 2.0);
        madvr.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        CColorWireSetup mw = Stamp(true, 0, WIRE_RANGE_UNKNOWN, -1, -1, -1);
        mw.outputMode = 2;
        madvr.SetWireSetup(mw);

        for (int i = 0; i < 4; i++)
        {
            const int m = modes[i];
            StampDecision d;

            // The stamped gray on the white: a gray by its stamp, at its level.
            d = ResolveReadingStamp(onWhite, m);
            sprintf(what, "%s stamped gray on the white", names[i]);
            ExpectKind(d, STAMP_GRAY, what);
            ExpectDrive(d, lvl, lvl, lvl, what);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(onWhite), d.kind, d.drive, 0.0, far6),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);

            // The stamped gray far from the white: still a gray, never the
            // primary its chromaticity is on, never no reference.
            d = ResolveReadingStamp(offWhite, m);
            sprintf(what, "%s stamped gray off the white", names[i]);
            ExpectKind(d, STAMP_GRAY, what);
            ExpectDrive(d, lvl, lvl, lvl, what);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(offWhite), d.kind, d.drive, 0.30, redOnly),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);
            sprintf(what, "%s stamped gray off the white, no target near", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(offWhite), d.kind, d.drive, 0.30, far6),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);
            // Its level is the stamped one, not the column's 75% slot.
            const double prop = ReadingGrayProp(offWhite, 75.0, false, false, true);
            if (prop != lvl)
                Fail("T72 %s stamped gray off the white: level %.12f, want the stamped %.12f", names[i], prop, lvl);

            // A stamped color (codes 191, 0, 0): under PQ a color by its
            // stamp, red by its drive wherever it measured; under HLG and
            // Dolby Vision not stamped, so the chromaticity match decides,
            // exactly as before.
            d = ResolveReadingStamp(color, m);
            const bool pq = (m == 5);
            sprintf(what, "%s stamped color", names[i]);
            ExpectKind(d, pq ? STAMP_COLOR : STAMP_NONE, what);
            if (pq)
                ExpectDrive(d, 191.0 / 255.0, 0.0, 0.0, what);
            sprintf(what, "%s stamped color on 100%% red", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(color), d.kind, d.drive, 1.0, redOnly),
                        FREE_REF_COLOR, FREE_FAMILY_RED, what);
            sprintf(what, "%s stamped color on the white", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(color), d.kind, d.drive, 0.0, far6),
                        pq ? FREE_REF_COLOR : FREE_REF_GRAY, pq ? FREE_FAMILY_RED : FREE_FAMILY_NONE, what);
            sprintf(what, "%s stamped color, no match", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(color), d.kind, d.drive, 1.0, far6),
                        pq ? FREE_REF_COLOR : FREE_REF_NONE, pq ? FREE_FAMILY_RED : FREE_FAMILY_NONE, what);

            // Stamped as not displayed: not a gray by its stamp; on the white a
            // white-balance reading (no level), off it no reference.
            d = ResolveReadingStamp(notShown, m);
            sprintf(what, "%s gray not displayed", names[i]);
            ExpectKind(d, STAMP_NONE, what);
            ExpectState(notShown, FREE_STAMP_NOT_DISPLAYED, what);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(notShown), d.kind, d.drive, 0.0, far6),
                        FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, what);

            // No stamp: the chromaticity match.
            d = ResolveReadingStamp(noStamp, m);
            sprintf(what, "%s gray with no stamp", names[i]);
            ExpectKind(d, STAMP_NONE, what);
            ExpectState(noStamp, FREE_STAMP_ABSENT, what);
            sprintf(what, "%s gray with no stamp, on the white", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(noStamp), d.kind, noDrive, 0.0, far6),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);
            sprintf(what, "%s gray with no stamp, off the white", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(noStamp), d.kind, noDrive, 0.30, far6),
                        FREE_REF_NONE, FREE_FAMILY_NONE, what);
            sprintf(what, "%s gray with no stamp, on 100%% red", names[i]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(noStamp), d.kind, noDrive, 0.30, redOnly),
                        FREE_REF_COLOR, FREE_FAMILY_RED, what);

            // A gray stamp that places no level is not stamped here.
            sprintf(what, "%s gray stamp with unequal codes", names[i]);
            ExpectKind(ResolveReadingStamp(unequal, m), STAMP_NONE, what);
            sprintf(what, "%s gray stamp with bits unknown", names[i]);
            ExpectKind(ResolveReadingStamp(noBits, m), STAMP_NONE, what);

            // A no-codes gray: a gray at stimulus / 100.
            d = ResolveReadingStamp(madvr, m);
            sprintf(what, "%s no-codes gray", names[i]);
            ExpectKind(d, STAMP_GRAY, what);
            ExpectDrive(d, 50.0 / 100.0, 50.0 / 100.0, 50.0 / 100.0, what);
        }

        // SDR is unchanged: those two gray stamps stay grays there (the gray
        // branch places them from their column).
        ExpectKind(ResolveReadingStamp(unequal, 4), STAMP_GRAY, "BT.1886 gray stamp with unequal codes");
        ExpectKind(ResolveReadingStamp(noBits, 4), STAMP_GRAY, "BT.1886 gray stamp with bits unknown");
        ExpectKind(ResolveReadingStamp(offWhite, 4), STAMP_GRAY, "BT.1886 stamped gray off the white");
        ExpectKind(ResolveReadingStamp(color, 4), STAMP_COLOR, "BT.1886 stamped color");
    }

    // A reading stamped as not displayed near the white is a white-balance
    // reading (FREE_REF_WHITE_BALANCE): an external gray window read while the
    // RGB bars are watched. The gate is the chromaticity match's, strict
    // < 0.05; off it there is no reference and never a primary. Displayed and
    // unstamped readings are unchanged at the same distances. The reference is
    // the white's chromaticity at the reading's own luminance. Kinds and
    // families are exact integers; the reference's Y is the same double
    // expression (exact), its x and y round-trip through XYZ (1e-12), and the
    // lightness difference of the dE against it is zero to 1e-9.
    static void CheckWhiteBalance()
    {
        const double far6[6] = { 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double on6[6] = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
        const double redOnly[6] = { 0.0, 1.0, 1.0, 1.0, 1.0, 1.0 };
        const double edge6[6] = { 0.05, 0.05, 0.05, 0.05, 0.05, 0.05 };
        const double noDrive[3] = { 0.0, 0.0, 0.0 };
        const double red75[3] = { 0.75, 0.0, 0.0 };
        const double nan = std::numeric_limits<double>::quiet_NaN();
        char what[160];

        // The rule alone, state NOT_DISPLAYED.
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 0.0499, far6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, white at 0.0499");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 0.05, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, white at exactly 0.05");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 0.05, on6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, white at 0.05, every target 0");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 1.0, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, far from everything");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 1.0, edge6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, every target at 0.05");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, 0.30, redOnly), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, on 100% red off the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_NONE, noDrive, nan, on6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, NaN white distance");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_GRAY, noDrive, 0.0499, far6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, gray kind, 0.0499");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_GRAY, noDrive, 0.05, on6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, gray kind, 0.05");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_COLOR, red75, 0.0499, on6), FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, "not displayed, color kind, 0.0499");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_NOT_DISPLAYED, STAMP_COLOR, red75, 1.0, on6), FREE_REF_NONE, FREE_FAMILY_NONE, "not displayed, color kind, far");

        // States DISPLAYED and ABSENT at the same distances: unchanged.
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 0.0499, far6), FREE_REF_GRAY, FREE_FAMILY_NONE, "no stamp, white at 0.0499");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 0.05, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "no stamp, white at exactly 0.05");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_ABSENT, STAMP_NONE, noDrive, 0.30, redOnly), FREE_REF_COLOR, FREE_FAMILY_RED, "no stamp, on 100% red off the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_NONE, noDrive, 0.0499, far6), FREE_REF_GRAY, FREE_FAMILY_NONE, "displayed, no stamped reference, white at 0.0499");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_NONE, noDrive, 0.05, far6), FREE_REF_NONE, FREE_FAMILY_NONE, "displayed, no stamped reference, white at exactly 0.05");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_GRAY, noDrive, 0.30, far6), FREE_REF_GRAY, FREE_FAMILY_NONE, "displayed stamped gray off the white");
        ExpectMatch(MatchFreeMeasureReading(FREE_STAMP_DISPLAYED, STAMP_COLOR, red75, 0.0, on6), FREE_REF_COLOR, FREE_FAMILY_RED, "displayed stamped red on the white");

        // End to end on readings, in an SDR mode (BT.1886, 4; power law, 0) and
        // in PQ (5): a not-displayed gray with codes, the single-measure
        // placeholder (default stamp) and a not-displayed color stimulus are
        // white-balance readings at 0.0499, nothing at 0.05 or on 100% red.
        // A displayed stamped gray and an unstamped reading are not.
        CColor ndGray(95.047, 100.0, 108.883);
        ndGray.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        ndGray.SetWireSetup(Stamp(false, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        CColor ndPlaceholder(95.047, 100.0, 108.883);
        ndPlaceholder.SetStimulusValue(ColorRGBDisplay(50.196, 50.196, 50.196));
        ndPlaceholder.SetWireSetup(CColorWireSetup());
        CColor ndRed(40.0, 20.0, 2.0);
        ndRed.SetStimulusValue(ColorRGBDisplay(75.0, 0.0, 0.0));
        ndRed.SetWireSetup(Stamp(false, 8, WIRE_RANGE_FULL, 191, 0, 0));
        CColor shownGray(40.0, 20.0, 2.0);
        shownGray.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        shownGray.SetWireSetup(Stamp(true, 8, WIRE_RANGE_LIMITED, 126, 126, 126));
        CColor unstamped(95.047, 100.0, 108.883);
        unstamped.SetStimulusValue(ColorRGBDisplay(50.0, 50.0, 50.0));
        const CColor* nd[3] = { &ndGray, &ndPlaceholder, &ndRed };
        const char* ndNames[3] = { "not-displayed gray", "placeholder", "not-displayed red" };
        const int modes[3] = { 4, 0, 5 };
        const char* modeNames[3] = { "BT.1886", "power law", "PQ" };
        for (int mi = 0; mi < 3; mi++)
        {
            const int m = modes[mi];
            for (int k = 0; k < 3; k++)
            {
                const CColor& r = *nd[k];
                const StampDecision d = ResolveReadingStamp(r, m);
                sprintf(what, "%s %s: stamp", modeNames[mi], ndNames[k]);
                ExpectKind(d, STAMP_NONE, what);
                ExpectState(r, FREE_STAMP_NOT_DISPLAYED, what);
                sprintf(what, "%s %s at 0.0499", modeNames[mi], ndNames[k]);
                ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(r), d.kind, d.drive, 0.0499, on6),
                            FREE_REF_WHITE_BALANCE, FREE_FAMILY_NONE, what);
                sprintf(what, "%s %s at exactly 0.05", modeNames[mi], ndNames[k]);
                ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(r), d.kind, d.drive, 0.05, on6),
                            FREE_REF_NONE, FREE_FAMILY_NONE, what);
                sprintf(what, "%s %s on 100%% red", modeNames[mi], ndNames[k]);
                ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(r), d.kind, d.drive, 0.30, redOnly),
                            FREE_REF_NONE, FREE_FAMILY_NONE, what);
            }
            StampDecision d = ResolveReadingStamp(shownGray, m);
            sprintf(what, "%s displayed stamped gray at 0.0499", modeNames[mi]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(shownGray), d.kind, d.drive, 0.0499, far6),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);
            sprintf(what, "%s displayed stamped gray off the white", modeNames[mi]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(shownGray), d.kind, d.drive, 0.30, redOnly),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);
            d = ResolveReadingStamp(unstamped, m);
            sprintf(what, "%s unstamped at 0.0499", modeNames[mi]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(unstamped), d.kind, d.drive, 0.0499, far6),
                        FREE_REF_GRAY, FREE_FAMILY_NONE, what);
            sprintf(what, "%s unstamped at exactly 0.05", modeNames[mi]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(unstamped), d.kind, d.drive, 0.05, far6),
                        FREE_REF_NONE, FREE_FAMILY_NONE, what);
            sprintf(what, "%s unstamped on 100%% red", modeNames[mi]);
            ExpectMatch(MatchFreeMeasureReading(FreeMeasureStampStateOf(unstamped), d.kind, d.drive, 0.30, redOnly),
                        FREE_REF_COLOR, FREE_FAMILY_RED, what);
        }

        // The reference: the white's x, y at Y = readingY / yWhite (readingY
        // itself with no white), for two whites.
        struct RefCase { double readingY, yWhite, wantY; };
        const RefCase rc[4] = { { 37.5, 120.0, 37.5 / 120.0 }, { 120.0, 120.0, 120.0 / 120.0 },
                                { 0.42, 100.0, 0.42 / 100.0 }, { 37.5, 0.0, 37.5 } };
        const CColorReference rec709(HDTV);
        const CColorReference rec709d50(HDTV, D50);
        const CColorReference* refs[2] = { &rec709, &rec709d50 };
        for (int w = 0; w < 2; w++)
        {
            const CColor white(refs[w]->GetWhite());
            const ColorxyY wxy(white.GetXYZValue());
            for (int k = 0; k < 4; k++)
            {
                const CColor wb = WhiteBalanceReference(white, rc[k].readingY, rc[k].yWhite);
                const ColorxyY got(wb.GetXYZValue());
                sprintf(what, "white-balance reference (white %d, case %d) Y", w, k);
                if (wb.GetY() != rc[k].wantY)
                    Fail("T72 %s: %.12f, want %.12f", what, wb.GetY(), rc[k].wantY);
                sprintf(what, "white-balance reference (white %d, case %d) x", w, k);
                Near(got[0], wxy[0], 1e-12, what);
                sprintf(what, "white-balance reference (white %d, case %d) y", w, k);
                Near(got[1], wxy[1], 1e-12, what);
            }
        }

        // Its dE is the chromaticity error alone: a tinted reading at any
        // luminance has no lightness difference against it, and a reading on
        // the white chromaticity has no dE at all - whatever the luminance a
        // gamma target would have asked for.
        const CColor white709(rec709.GetWhite());
        const double yWhite = 120.0;
        const double lums[3] = { 2.0, 37.5, 118.0 };
        for (int k = 0; k < 3; k++)
        {
            CColor tinted;
            tinted.SetxyYValue(ColorxyY(0.3200, 0.3400, lums[k]));
            const CColor wb = WhiteBalanceReference(white709, lums[k], yWhite);
            for (int form = 0; form <= 5; form++)
            {
                double dC = 0.0, dH = 0.0;
                const double dL = tinted.GetDeltaLCH(yWhite, wb, 1.0, rec709, form, true, 0, dC, dH);
                sprintf(what, "white-balance dE, Y %.1f, form %d: lightness difference", lums[k], form);
                Near(dL, 0.0, 1e-9, what);
            }
            CColor onWhite;
            onWhite.SetxyYValue(ColorxyY(ColorxyY(white709.GetXYZValue())[0], ColorxyY(white709.GetXYZValue())[1], lums[k]));
            sprintf(what, "white-balance dE on the white, Y %.1f", lums[k]);
            Near(onWhite.GetDeltaE(yWhite, wb, 1.0, rec709, 3, true, 0), 0.0, 1e-9, what);
            if (!(tinted.GetDeltaE(yWhite, wb, 1.0, rec709, 3, true, 0) > 0.0))
                Fail("T72 white-balance dE of a tinted reading, Y %.1f: not above 0", lums[k]);
        }
    }
}

static void RunT72()
{
    printf("T72 a reading takes its reference from its own wire stamp...\n");
    T72Stamp::CheckDecision();
    T72Stamp::CheckEncodings();
    T72Stamp::CheckModeGate();
    T72Stamp::CheckReference();
    T72Stamp::CheckPqReference();
    T72Stamp::CheckFreeMeasureRule();
    T72Stamp::CheckStampStates();
    T72Stamp::CheckHdrGray();
    T72Stamp::CheckWhiteBalance();
}

//////////////////////////////////////////////////////////////////////////
// T91: a reference for an existing reading quantizes on the code grid its
// wire stamp proves (libHCFR/StampReference.h, StampReferenceGrid and
// ReadingReferenceGrid), never on a bit depth or range selected afterward.
// Pure assertions, no golden files. Exact: every flag is compared with ==,
// and every snapped level with == against the stimulus the sweep stores.
//
// The stamp's grid: realDrive, wireBits 8 or 10, encodingRange full or
// limited, every code present, and either the codes carry the stimulus
// exactly, or the stimulus lies on no other grid, or the caller says the
// stimulus was sent unquantized. The current grid in every other case: no
// reading, an invalid one, no stamp, no stimulus, realDrive false, bits or
// range unknown, a code missing, a stimulus quantized on another grid.
//////////////////////////////////////////////////////////////////////////
namespace T91Grid
{
    struct Grid { double steps; bool b10; bool lim; int black; int bits; int range; const char* name; };
    static const Grid kGrids[4] =
    {
        {  219.0, false, true,  16,  8, WIRE_RANGE_LIMITED, "8-bit limited" },
        {  255.0, false, false,  0,  8, WIRE_RANGE_FULL,    "8-bit full" },
        {  876.0, true,  true,  64, 10, WIRE_RANGE_LIMITED, "10-bit limited" },
        { 1023.0, true,  false,  0, 10, WIRE_RANGE_FULL,    "10-bit full" }
    };

    // Step n of a grid as the sweeps store it (GenerateSaturationColors and
    // GenerateCC24Colors): n / 2.19 on the 8-bit limited grid, n / steps * 100
    // on the others.
    static double SweepPercent(const Grid& g, int n)
    {
        if (!g.b10 && g.lim)
            return (double)n / 2.19;
        return (double)n / g.steps * 100.;
    }

    // The code a generator on grid g sends for a percent: the nearest step.
    static int CodeFor(const Grid& g, double percent)
    {
        return g.black + (int)floor(percent / 100. * g.steps + 0.5);
    }

    static CColorWireSetup Stamp(bool realDrive, int bits, int range, int r, int gg, int b)
    {
        CColorWireSetup w;
        w.realDrive = realDrive;
        w.wireBits = bits;
        w.encodingRange = range;
        w.generatorId = WIRE_GENERATOR_GDI;
        w.outputMode = 6;
        w.wireCode[0] = r; w.wireCode[1] = gg; w.wireCode[2] = b;
        return w;
    }

    // A stamped reading of `stim` sent on grid g with g's codes.
    static CColorWireSetup StampOn(const Grid& g, const double stim[3])
    {
        return Stamp(true, g.bits, g.range, CodeFor(g, stim[0]), CodeFor(g, stim[1]), CodeFor(g, stim[2]));
    }

    static CColor Reading(const double stim[3], const CColorWireSetup* pStamp)
    {
        CColor c;
        c.SetXYZValue(ColorXYZ(0.3, 0.35, 0.4));
        c.SetStimulusValue(ColorRGBDisplay(stim[0], stim[1], stim[2]));
        if (pStamp)
            c.SetWireSetup(*pStamp);
        return c;
    }

    static void Expect(const StampReferenceGridResult& r, bool b10, bool lim, bool fromStamp, const char* what)
    {
        if (r.b10bit != b10 || r.is16_235 != lim || r.fromStamp != fromStamp)
            Fail("T91 %s: grid b10 %d lim %d fromStamp %d, want %d %d %d",
                 what, (int)r.b10bit, (int)r.is16_235, (int)r.fromStamp, (int)b10, (int)lim, (int)fromStamp);
    }

    static void ExpectCurrent(const StampReferenceGridResult& r, bool curB10, bool curLim, const char* what)
    {
        Expect(r, curB10, curLim, false, what);
    }

    // The owner's case: a reading measured at 8-bit full, viewed with 8-bit
    // limited selected, keeps the full grid, and its target snaps back onto
    // exactly the stimulus it was measured with.
    static void CheckStampedFullUnderLimited()
    {
        const Grid& full = kGrids[1];
        const double stim[3] = { SweepPercent(full, 200), SweepPercent(full, 37), SweepPercent(full, 37) };
        const CColorWireSetup w = StampOn(full, stim);
        const CColor c = Reading(stim, &w);
        const StampReferenceGridResult r = ReadingReferenceGrid(&c, false, true, false);
        Expect(r, false, false, true, "8-bit full stamp, current 8-bit limited");
        // A target a third of a code off the measured level: the stamp's grid
        // returns the stimulus bit for bit, the current grid does not.
        const double t = (37.0 + 0.3) / 255.0;
        if (SnapToVideoGrid(t, r.b10bit, r.is16_235) * 100. != stim[1])
            Fail("T91 full under limited: snapped %.12f, want the stimulus %.12f",
                 SnapToVideoGrid(t, r.b10bit, r.is16_235) * 100., stim[1]);
        if (SnapToVideoGrid(t, false, true) * 100. == stim[1])
            Fail("T91 full under limited: the current grid also gives the stimulus (the case proves nothing)");
    }

    // 10-bit against 8-bit, both ways, and range with depth.
    static void CheckDepth()
    {
        {
            const Grid& g = kGrids[2];
            const double stim[3] = { SweepPercent(g, 801), SweepPercent(g, 3), SweepPercent(g, 455) };
            const CColorWireSetup w = StampOn(g, stim);
            const CColor c = Reading(stim, &w);
            Expect(ReadingReferenceGrid(&c, false, true, false), true, true, true, "10-bit limited stamp, current 8-bit limited");
            Expect(ReadingReferenceGrid(&c, false, false, false), true, true, true, "10-bit limited stamp, current 8-bit full");
        }
        {
            const Grid& g = kGrids[1];
            const double stim[3] = { SweepPercent(g, 254), SweepPercent(g, 1), SweepPercent(g, 128) };
            const CColorWireSetup w = StampOn(g, stim);
            const CColor c = Reading(stim, &w);
            Expect(ReadingReferenceGrid(&c, true, false, false), false, false, true, "8-bit full stamp, current 10-bit full");
            Expect(ReadingReferenceGrid(&c, true, true, false), false, false, true, "8-bit full stamp, current 10-bit limited");
        }
        {
            const Grid& g = kGrids[3];
            const double stim[3] = { SweepPercent(g, 1000), SweepPercent(g, 20), SweepPercent(g, 20) };
            const CColorWireSetup w = StampOn(g, stim);
            const CColor c = Reading(stim, &w);
            Expect(ReadingReferenceGrid(&c, false, true, false), true, false, true, "10-bit full stamp, current 8-bit limited");
        }
    }

    // Every case that keeps the current grid, under every current grid.
    static void CheckFallbacks()
    {
        const Grid& full8 = kGrids[1];
        const double stim[3] = { SweepPercent(full8, 200), SweepPercent(full8, 37), SweepPercent(full8, 90) };
        const CColorWireSetup good = StampOn(full8, stim);
        for (int k = 0; k < 4; k++)
        {
            const bool cb = kGrids[k].b10, cl = kGrids[k].lim;
            char what[160];

            sprintf(what, "no reading (current %s)", kGrids[k].name);
            ExpectCurrent(ReadingReferenceGrid(NULL, cb, cl, false), cb, cl, what);
            ExpectCurrent(ReadingReferenceGrid(NULL, cb, cl, true), cb, cl, what);

            {
                CColor c = noDataColor;
                c.SetStimulusValue(ColorRGBDisplay(stim[0], stim[1], stim[2]));
                c.SetWireSetup(good);
                sprintf(what, "invalid reading (current %s)", kGrids[k].name);
                ExpectCurrent(ReadingReferenceGrid(&c, cb, cl, false), cb, cl, what);
            }
            {
                const CColor c = Reading(stim, NULL);
                sprintf(what, "no stamp, a 4.2 file (current %s)", kGrids[k].name);
                ExpectCurrent(ReadingReferenceGrid(&c, cb, cl, false), cb, cl, what);
                ExpectCurrent(ReadingReferenceGrid(&c, cb, cl, true), cb, cl, what);
            }
            {
                CColor c;
                c.SetXYZValue(ColorXYZ(0.3, 0.35, 0.4));
                c.SetWireSetup(good);
                sprintf(what, "no stimulus (current %s)", kGrids[k].name);
                ExpectCurrent(ReadingReferenceGrid(&c, cb, cl, false), cb, cl, what);
            }

            struct Bad { CColorWireSetup w; const char* name; };
            Bad bad[8];
            bad[0].w = good; bad[0].w.realDrive = false;                          bad[0].name = "realDrive false";
            bad[1].w = good; bad[1].w.wireBits = 0;                               bad[1].name = "wireBits 0";
            bad[2].w = good; bad[2].w.wireBits = 12;                              bad[2].name = "wireBits 12";
            bad[3].w = good; bad[3].w.encodingRange = WIRE_RANGE_UNKNOWN;         bad[3].name = "range unknown";
            bad[4].w = Stamp(true, 0, WIRE_RANGE_UNKNOWN, -1, -1, -1);            bad[4].name = "madVR / Chromecast (no codes)";
            bad[5].w = Stamp(true, 0, WIRE_RANGE_FULL, -1, -1, -1);               bad[5].name = "overlay (range, no bits, no codes)";
            bad[6].w = good; bad[6].w.wireCode[2] = -1;                           bad[6].name = "one code missing";
            bad[7].w = Stamp(true, 8, WIRE_RANGE_FULL, -1, -1, -1);               bad[7].name = "bits and range, no codes";
            for (int b = 0; b < 8; b++)
            {
                const CColor c = Reading(stim, &bad[b].w);
                sprintf(what, "%s (current %s)", bad[b].name, kGrids[k].name);
                ExpectCurrent(ReadingReferenceGrid(&c, cb, cl, false), cb, cl, what);
                ExpectCurrent(ReadingReferenceGrid(&c, cb, cl, true), cb, cl, what);
                ExpectCurrent(StampReferenceGrid(&bad[b].w, stim, cb, cl, false), cb, cl, what);
            }

            sprintf(what, "NULL stamp (current %s)", kGrids[k].name);
            ExpectCurrent(StampReferenceGrid(NULL, stim, cb, cl, true), cb, cl, what);
            sprintf(what, "NULL stimulus (current %s)", kGrids[k].name);
            ExpectCurrent(StampReferenceGrid(&good, NULL, cb, cl, true), cb, cl, what);
        }
    }

    // A patch quantized on one grid and sent on another (a PGenerator at 8 bits
    // while the configuration says 10): the codes do not carry the stimulus, the
    // stimulus lies on the 10-bit grid, so the current grid is kept - unless the
    // caller says the stimulus went out unquantized. A stimulus on no grid at
    // all (a color checker table value, a profile cube step) was quantized by
    // the generator alone: the stamp's grid.
    static void CheckQuantizedElsewhere()
    {
        const Grid& ten = kGrids[3];
        const Grid& eight = kGrids[1];
        const double stim[3] = { SweepPercent(ten, 801), SweepPercent(ten, 3), SweepPercent(ten, 455) };
        const CColorWireSetup w = StampOn(eight, stim);
        const CColor c = Reading(stim, &w);
        Expect(ReadingReferenceGrid(&c, true, false, false), true, false, false, "10-bit stimulus sent at 8 bits, current 10-bit full");
        Expect(ReadingReferenceGrid(&c, false, true, false), false, true, false, "10-bit stimulus sent at 8 bits, current 8-bit limited");
        Expect(ReadingReferenceGrid(&c, false, true, true), false, false, true, "10-bit stimulus sent at 8 bits, unquantized by the caller");

        const double table[3] = { 62.1, 73.06, 45.2 };		// on no grid
        for (int k = 0; k < 4; k++)
        {
            const CColorWireSetup wt = StampOn(kGrids[k], table);
            const CColor ct = Reading(table, &wt);
            char what[160];
            sprintf(what, "table value sent on %s, current 8-bit limited", kGrids[k].name);
            Expect(ReadingReferenceGrid(&ct, false, true, false), kGrids[k].b10, kGrids[k].lim, true, what);
        }
    }

    // Stamp grid equal to the current grid: the same two flags as before, so
    // every snap is bit-identical to today's.
    static void CheckSameGrid()
    {
        for (int k = 0; k < 4; k++)
        {
            const Grid& g = kGrids[k];
            const double stim[3] = { SweepPercent(g, 100), SweepPercent(g, 7), SweepPercent(g, 50) };
            const CColorWireSetup w = StampOn(g, stim);
            const CColor c = Reading(stim, &w);
            const StampReferenceGridResult r = ReadingReferenceGrid(&c, g.b10, g.lim, false);
            char what[160];
            sprintf(what, "stamp equals current (%s)", g.name);
            Expect(r, g.b10, g.lim, true, what);
            for (int i = 0; i <= 2000; i++)
            {
                const double v = i / 2000.0;
                if (SnapToVideoGrid(v, r.b10bit, r.is16_235) != SnapToVideoGrid(v, g.b10, g.lim))
                {
                    Fail("T91 %s: snap of %.6f differs", what, v);
                    break;
                }
            }
        }
    }

    // Every step of every grid as a sweep stores it, sent on every grid: the
    // stamp's grid exactly when the stimulus is a point of it (then the codes
    // carry it), else the current grid (the stimulus is a point of the grid it
    // was quantized on). Proves kStampGridMatch takes the stored forms' dust
    // and tells distinct points apart. 8-bit limited points are all points of
    // the 10-bit limited grid (4n / 876): such a patch sent at 10 bits is
    // carried exactly and takes the stamp's grid.
    static void CheckEveryStep()
    {
        for (int a = 0; a < 4; a++)
        {
            const Grid& qa = kGrids[a];
            for (int s = 0; s < 4; s++)
            {
                const Grid& st = kGrids[s];
                int bad = 0;
                for (int n = 0; n <= (int)qa.steps + 20 && bad < 5; n++)	// + 20: super-white codes
                {
                    const double p = SweepPercent(qa, n);
                    const double stim[3] = { p, p, SweepPercent(qa, (int)qa.steps - (n % ((int)qa.steps + 1))) };
                    const CColorWireSetup w = StampOn(st, stim);
                    const StampReferenceGridResult r = StampReferenceGrid(&w, stim, qa.b10, qa.lim, false);
                    // A point of st when n * st.steps is a multiple of qa.steps
                    // (both channels' steps checked).
                    const int m2 = (int)qa.steps - (n % ((int)qa.steps + 1));
                    const bool onSt = (s == a) ||
                        (fmod((double)n * st.steps, qa.steps) == 0.0 && fmod((double)m2 * st.steps, qa.steps) == 0.0);
                    const bool wantB10 = onSt ? st.b10 : qa.b10;
                    const bool wantLim = onSt ? st.lim : qa.lim;
                    if (r.b10bit != wantB10 || r.is16_235 != wantLim || r.fromStamp != onSt)
                    {
                        Fail("T91 step %d of %s sent on %s: grid %d %d stamp %d, want %d %d %d",
                             n, qa.name, st.name, (int)r.b10bit, (int)r.is16_235, (int)r.fromStamp,
                             (int)wantB10, (int)wantLim, (int)onSt);
                        bad++;
                    }
                }
            }
        }
    }
}

static void RunT91()
{
    printf("T91 a reference quantizes on the grid its reading's stamp proves...\n");
    T91Grid::CheckStampedFullUnderLimited();
    T91Grid::CheckDepth();
    T91Grid::CheckFallbacks();
    T91Grid::CheckQuantizedElsewhere();
    T91Grid::CheckSameGrid();
    T91Grid::CheckEveryStep();
}

// T92: the signal flag (StampReference.h, StampSignalCompare). A reading is
// flagged DIFFERS only when its stamp is known (realDrive, 8 or 10 bits, a
// full or limited range, codes recorded) and the grid it is judged on is the
// stamp's and not the current setting's; a stamp that says nothing usable is
// UNKNOWN, never flagged. Pure decisions: exact enum comparisons.
namespace T92Signal
{
    using T91Grid::Grid;
    using T91Grid::kGrids;

    static const char* Name(StampSignalCompare s)
    {
        return s == STAMP_SIGNAL_DIFFERS ? "DIFFERS" : (s == STAMP_SIGNAL_SAME ? "SAME" : "UNKNOWN");
    }

    static void Expect(StampSignalCompare got, StampSignalCompare want, const char* what, const char* stamp, const char* current)
    {
        if (got != want)
            Fail("T92 %s: stamp %s, current %s: got %s, want %s", what, stamp, current, Name(got), Name(want));
    }

    // Every stamped bit/range pair against every current setting: the wire
    // carried exactly the stimulus, so the reading is judged on the stamp's
    // grid and is flagged exactly when that grid is not the current one.
    static void CheckPairs()
    {
        const int steps[3] = { 1, 109, 218 };
        for (int g = 0; g < 4; g++)
        {
            for (int n = 0; n < 3; n++)
            {
                const double stim[3] = { T91Grid::SweepPercent(kGrids[g], steps[n]),
                                         T91Grid::SweepPercent(kGrids[g], steps[n] / 2),
                                         0.0 };
                const CColorWireSetup w = T91Grid::StampOn(kGrids[g], stim);
                const CColor reading = T91Grid::Reading(stim, &w);
                const StampSignal sig = StampSignalOf(&w);
                if (!sig.known || sig.bits != kGrids[g].bits || sig.limited != kGrids[g].lim)
                    Fail("T92 StampSignalOf %s: known %d bits %d limited %d", kGrids[g].name, (int)sig.known, sig.bits, (int)sig.limited);
                for (int c = 0; c < 4; c++)
                {
                    const StampSignalCompare want = (g == c) ? STAMP_SIGNAL_SAME : STAMP_SIGNAL_DIFFERS;
                    Expect(CompareStampSignal(&w, stim, kGrids[c].b10, kGrids[c].lim, false), want,
                           "pair", kGrids[g].name, kGrids[c].name);
                    Expect(CompareStampSignal(&w, stim, kGrids[c].b10, kGrids[c].lim, true), want,
                           "pair, sent unquantized", kGrids[g].name, kGrids[c].name);
                    Expect(ReadingSignalCompare(&reading, kGrids[c].b10, kGrids[c].lim, false), want,
                           "pair, stored reading", kGrids[g].name, kGrids[c].name);
                }
            }
        }
    }

    // Stamps that say nothing usable about the wire, under every current
    // setting (three of which differ from the stamp's 8-bit limited).
    static void CheckUnknown()
    {
        const Grid& g = kGrids[0];
        const double stim[3] = { T91Grid::SweepPercent(g, 109), T91Grid::SweepPercent(g, 54), 0.0 };
        const CColorWireSetup good = T91Grid::StampOn(g, stim);
        struct Bad { CColorWireSetup w; const char* name; };
        Bad bad[8];
        for (int k = 0; k < 8; k++)
            bad[k].w = good;
        bad[0].w.realDrive = false;                     bad[0].name = "realDrive false (not displayed)";
        bad[1].w.encodingRange = WIRE_RANGE_UNKNOWN;    bad[1].name = "unknown range";
        bad[2].w.wireBits = 0;                          bad[2].name = "wireBits 0";
        bad[3].w.wireBits = 9;                          bad[3].name = "wireBits 9";
        bad[4].w.wireBits = 12;                         bad[4].name = "wireBits 12";
        bad[5].w.wireBits = 16;                         bad[5].name = "wireBits 16";
        bad[6].w.wireCode[1] = -1;                      bad[6].name = "codes not recorded";
        bad[7].w.encodingRange = 2;                     bad[7].name = "range out of the enum";
        for (int c = 0; c < 4; c++)
        {
            const bool b10 = kGrids[c].b10, lim = kGrids[c].lim;
            Expect(CompareStampSignal(NULL, stim, b10, lim, false), STAMP_SIGNAL_UNKNOWN, "no stamp", "none", kGrids[c].name);
            Expect(CompareStampSignal(&good, NULL, b10, lim, false), STAMP_SIGNAL_UNKNOWN, "no stimulus", g.name, kGrids[c].name);
            const CColor unstamped = T91Grid::Reading(stim, NULL);
            Expect(ReadingSignalCompare(&unstamped, b10, lim, false), STAMP_SIGNAL_UNKNOWN, "unstamped reading", "none", kGrids[c].name);
            Expect(ReadingSignalCompare(NULL, b10, lim, false), STAMP_SIGNAL_UNKNOWN, "no reading", "none", kGrids[c].name);
            for (int k = 0; k < 8; k++)
            {
                Expect(CompareStampSignal(&bad[k].w, stim, b10, lim, false), STAMP_SIGNAL_UNKNOWN, bad[k].name, g.name, kGrids[c].name);
                Expect(CompareStampSignal(&bad[k].w, stim, b10, lim, true), STAMP_SIGNAL_UNKNOWN, bad[k].name, g.name, kGrids[c].name);
                const CColor reading = T91Grid::Reading(stim, &bad[k].w);
                Expect(ReadingSignalCompare(&reading, b10, lim, false), STAMP_SIGNAL_UNKNOWN, bad[k].name, g.name, kGrids[c].name);
            }
        }
        for (int k = 0; k < 8; k++)
            if (StampSignalOf(&bad[k].w).known)
                Fail("T92 StampSignalOf %s: known", bad[k].name);
        if (StampSignalOf(NULL).known)
            Fail("T92 StampSignalOf NULL: known");
    }

    // PGenerator under a 10-bit setting with 8-bit codes on the wire: the run
    // quantized its patch on the 10-bit limited grid and the generator
    // re-rounded it to 8 bits. The reading is judged on the current setting
    // and a new measurement would go out the same way: not flagged. A patch the
    // run sent unquantized (a primaries run patch) is judged on the stamp's
    // 8-bit grid: flagged while the setting says 10-bit.
    static void CheckPGenerator()
    {
        const Grid& g8 = kGrids[0];
        const Grid& g10 = kGrids[2];
        const double stim[3] = { T91Grid::SweepPercent(g10, 437), T91Grid::SweepPercent(g10, 441), 0.0 };
        const CColorWireSetup w = T91Grid::StampOn(g8, stim);
        Expect(CompareStampSignal(&w, stim, true, true, false), STAMP_SIGNAL_SAME,
               "PGenerator, run quantized on the current grid", g8.name, g10.name);
        Expect(CompareStampSignal(&w, stim, true, true, true), STAMP_SIGNAL_DIFFERS,
               "PGenerator, patch sent unquantized", g8.name, g10.name);
        Expect(CompareStampSignal(&w, stim, false, true, false), STAMP_SIGNAL_SAME,
               "PGenerator, setting moved to the wire's depth", g8.name, g8.name);
        Expect(CompareStampSignal(&w, stim, false, true, true), STAMP_SIGNAL_SAME,
               "PGenerator, setting moved to the wire's depth, unquantized", g8.name, g8.name);
    }

    // A grid the caller resolved (ReadingSignalOnGrid): the flag follows it.
    static void CheckGivenGrid()
    {
        const Grid& g = kGrids[1];
        const double stim[3] = { T91Grid::SweepPercent(g, 100), 0.0, 0.0 };
        const CColorWireSetup w = T91Grid::StampOn(g, stim);
        const CColor reading = T91Grid::Reading(stim, &w);
        const CColor unstamped = T91Grid::Reading(stim, NULL);
        StampReferenceGridResult stampGrid;
        stampGrid.b10bit = false; stampGrid.is16_235 = false; stampGrid.fromStamp = true;
        StampReferenceGridResult currentGrid;
        currentGrid.b10bit = true; currentGrid.is16_235 = true; currentGrid.fromStamp = false;
        Expect(ReadingSignalOnGrid(&reading, stampGrid, true, true), STAMP_SIGNAL_DIFFERS, "given stamp grid", g.name, "10-bit limited");
        Expect(ReadingSignalOnGrid(&reading, stampGrid, false, false), STAMP_SIGNAL_SAME, "given stamp grid", g.name, g.name);
        Expect(ReadingSignalOnGrid(&reading, currentGrid, true, true), STAMP_SIGNAL_SAME, "given current grid", g.name, "10-bit limited");
        Expect(ReadingSignalOnGrid(&unstamped, stampGrid, true, true), STAMP_SIGNAL_UNKNOWN, "given grid, unstamped", "none", "10-bit limited");
        Expect(ReadingSignalOnGrid(NULL, stampGrid, true, true), STAMP_SIGNAL_UNKNOWN, "given grid, no reading", "none", "10-bit limited");
    }
}

static void RunT92()
{
    printf("T92 a reading is flagged when it is judged on a signal other than the current setting...\n");
    T92Signal::CheckPairs();
    T92Signal::CheckUnknown();
    T92Signal::CheckPGenerator();
    T92Signal::CheckGivenGrid();
}

// T93 - the meter correction page's rules (libHCFR/MeterCorrectionStep.h).
// Pure assertion; no golden file; every expectation is an exact int or bool.
//   (a) Classify: the i1d3 list (two plain entries, refresh 0/1) is the split
//       kind; Spyder4/5 (six plain entries) and SpyderX (matrix entries) keep
//       one list; DTP94 (three plain) keeps one list; an empty list is none.
//       A ccss states its own refresh flag (-1: none); a ccmx states the mode
//       of its base entry (cbid == cc_cbid), none without one.
//   (b) Evaluate: only the chosen correction's list is enabled; a spectral
//       correction that states a mode sets it, one that states none leaves the
//       user's mode; a pre-4.3 file offers the compose list only on a meter
//       whose matrices HCFR applies, and refuses it elsewhere; the In force
//       message for every choice; Finish only when the choice is complete.
//   (c) the observer's display name (see CheckObserverNames).
//   (d) SameFilePath / FindSameFilePath: a browsed file is the same file as a
//       listed one by its absolute path, compared without case, slash as
//       backslash, repeated separators as one, "." and ".." resolved and a
//       trailing separator ignored; a different name, folder, drive or share is
//       not; an empty path matches nothing; the first match is the one found.
// The driver tables restated are Tools/spectro/i1d3.c i1d3_disptypesel,
// spyd2.c spyd4_disptypesel, spydX.c, dtp92.c dtp94_disptypesel.
//////////////////////////////////////////////////////////////////////////
#include "../../libHCFR/MeterCorrectionStep.h"

namespace T93Step
{
    using namespace MeterCorrectionStep;

    static Entry E(unsigned int flags, int refr, int cbid, int ccCbid)
    {
        Entry e; e.flags = flags; e.refr = refr; e.cbid = cbid; e.ccCbid = ccCbid;
        return e;
    }

    static void ExpectInt(const char* what, int got, int want)
    {
        if ( got != want )
            Fail("T93 %s: got %d, want %d", what, got, want);
    }

    static void CheckClassify()
    {
        // i1d3: Non-Refresh (cbid 1, refr 0), Refresh (cbid 2, refr 1), then installed
        // files: a ccss stating non-refresh, a ccss stating refresh, a ccss stating
        // nothing, a ccmx on base 1, a ccmx on base 2, a ccmx whose base is absent.
        std::vector<Entry> d3;
        d3.push_back(E(0x1000u, 0, 1, 0));
        d3.push_back(E(0, 1, 2, 0));
        d3.push_back(E(kFlagCcss | 0x40u, 0, 0, 0));
        d3.push_back(E(kFlagCcss | 0x40u, 1, 0, 0));
        d3.push_back(E(kFlagCcss | 0x40u, -1, 0, 0));
        d3.push_back(E(kFlagCcmx | 0x40u, -1, 0, 1));
        d3.push_back(E(kFlagCcmx | 0x40u, -1, 0, 2));
        d3.push_back(E(kFlagCcmx | 0x40u, -1, 0, 9));
        Classified c = Classify(d3);
        ExpectInt("(a) i1d3 kind", c.kind, KIND_SPLIT);
        ExpectInt("(a) i1d3 non-refresh index", c.nonRefreshIndex, 0);
        ExpectInt("(a) i1d3 refresh index", c.refreshIndex, 1);
        const int roles[8] = { ROLE_PLAIN, ROLE_PLAIN, ROLE_CCSS, ROLE_CCSS, ROLE_CCSS, ROLE_CCMX, ROLE_CCMX, ROLE_CCMX };
        const int modes[8] = { 0, 1, 0, 1, MODE_UNSTATED, 0, 1, MODE_UNSTATED };
        for ( int i = 0; i < 8; ++i )
        {
            char what[64];
            sprintf(what, "(a) i1d3 entry %d role", i);
            ExpectInt(what, c.role[i], roles[i]);
            sprintf(what, "(a) i1d3 entry %d stated mode", i);
            ExpectInt(what, c.statedMode[i], modes[i]);
        }

        // Spyder4/5: six built-ins, none flagged (refr 0,1,0,0,0,0), plus a ccss.
        std::vector<Entry> s4;
        s4.push_back(E(0x1000u, 0, 1, 0));
        s4.push_back(E(0, 1, 2, 0));
        for ( int i = 0; i < 4; ++i )
            s4.push_back(E(0, 0, 3 + i, 0));
        s4.push_back(E(kFlagCcss | 0x40u, 0, 0, 0));
        c = Classify(s4);
        ExpectInt("(a) Spyder4 kind", c.kind, KIND_SINGLE);
        ExpectInt("(a) Spyder4 non-refresh index", c.nonRefreshIndex, -1);
        ExpectInt("(a) Spyder4 refresh index", c.refreshIndex, -1);
        ExpectInt("(a) Spyder4 ccss role", c.role[6], ROLE_CCSS);

        // SpyderX: two matrix entries (a pair by refresh, but factory calibrations).
        std::vector<Entry> sx;
        sx.push_back(E(kFlagMtx | 0x1000u, 0, 1, 0));
        sx.push_back(E(kFlagMtx, 1, 2, 0));
        c = Classify(sx);
        ExpectInt("(a) SpyderX kind", c.kind, KIND_SINGLE);
        ExpectInt("(a) SpyderX role", c.role[0], ROLE_FACTORY);

        // DTP94: LCD, CRT, Generic.
        std::vector<Entry> dtp;
        dtp.push_back(E(0x1000u, 0, 1, 0));
        dtp.push_back(E(0, 1, 2, 0));
        dtp.push_back(E(0, 0, 3, 0));
        ExpectInt("(a) DTP94 kind", Classify(dtp).kind, KIND_SINGLE);

        // Two plain entries that are both non-refresh are not a mode pair.
        std::vector<Entry> two;
        two.push_back(E(0x1000u, 0, 1, 0));
        two.push_back(E(0, 0, 2, 0));
        ExpectInt("(a) two non-refresh kind", Classify(two).kind, KIND_SINGLE);

        // No list (a spectrometer, an i1d3 with its diffuser over the sensor).
        std::vector<Entry> none;
        ExpectInt("(a) empty kind", Classify(none).kind, KIND_NONE);

        ExpectInt("(a) refr -1", StatedModeOfRefr(-1), MODE_UNSTATED);
        ExpectInt("(a) refr 0", StatedModeOfRefr(0), MODE_NONREFRESH);
        ExpectInt("(a) refr 1", StatedModeOfRefr(1), MODE_REFRESH);
    }

    // An i1d3 (split, takes samples, matrices exposed), no correction, user mode 0.
    static Inputs D3()
    {
        Inputs in;
        in.kind = KIND_SPLIT;
        in.meterAvailable = true;
        in.holdsSamples = true;
        in.matricesExposed = true;
        in.choice = CHOICE_NONE;
        in.spectralSelected = false;
        in.spectralIsEntry = false;
        in.spectralStatedMode = MODE_UNSTATED;
        in.userMode = MODE_NONREFRESH;
        in.thcState = THC_NOT_SELECTED;
        in.thcBasisUnknown = false;
        in.thcIsBodner = false;
        in.thcIsSpectral = false;
        in.preSelected = false;
        in.preIsEntry = false;
        in.preStatedMode = MODE_UNSTATED;
        return in;
    }

    static void ExpectOut(const char* what, const Outputs& o, bool specList, bool thcList, int pre,
                          bool modeEnabled, int mode, int note, int msg, bool finish)
    {
        char w[128];
        sprintf(w, "(b) %s spectral list", what);  ExpectInt(w, o.spectralListEnabled, specList);
        sprintf(w, "(b) %s thc list", what);       ExpectInt(w, o.thcListEnabled, thcList);
        sprintf(w, "(b) %s pre-4.3 list", what);   ExpectInt(w, o.preState, pre);
        sprintf(w, "(b) %s mode enabled", what);   ExpectInt(w, o.modeEnabled, modeEnabled);
        sprintf(w, "(b) %s mode", what);           ExpectInt(w, o.effectiveMode, mode);
        sprintf(w, "(b) %s mode note", what);      ExpectInt(w, o.modeNote, note);
        sprintf(w, "(b) %s message", what);        ExpectInt(w, o.message, msg);
        sprintf(w, "(b) %s finish", what);         ExpectInt(w, o.finishAllowed, finish);
        sprintf(w, "(b) %s none radio", what);     ExpectInt(w, o.noneEnabled, true);
    }

    static void CheckEvaluate()
    {
        // A: no correction, the mode is the user's (here refresh).
        Inputs in = D3();
        in.userMode = MODE_REFRESH;
        ExpectOut("A none", Evaluate(in), false, false, PRE_HIDDEN, true, MODE_REFRESH, NOTE_NONE, MSG_NONE, true);

        // The spectral choice with nothing selected: Finish waits.
        in = D3();
        in.choice = CHOICE_SPECTRAL;
        ExpectOut("spectral unselected", Evaluate(in), true, false, PRE_HIDDEN, true, MODE_NONREFRESH, NOTE_NONE, MSG_SELECT_SPECTRAL, false);

        // B/C: an installed ccss that states its mode sets it, over the user's.
        in.spectralSelected = true;
        in.spectralIsEntry = true;
        in.spectralStatedMode = MODE_REFRESH;
        ExpectOut("C states refresh", Evaluate(in), true, false, PRE_HIDDEN, false, MODE_REFRESH, NOTE_SET_BY_FILE, MSG_SPECTRAL, true);
        in.spectralStatedMode = MODE_NONREFRESH;
        in.userMode = MODE_REFRESH;
        ExpectOut("B states non-refresh", Evaluate(in), true, false, PRE_HIDDEN, false, MODE_NONREFRESH, NOTE_SET_BY_FILE, MSG_SPECTRAL, true);

        // D: a browsed CSV states none: the user's mode, selectable, with the note.
        in.spectralIsEntry = false;
        in.spectralStatedMode = MODE_UNSTATED;
        ExpectOut("D browsed no mode", Evaluate(in), true, false, PRE_HIDDEN, true, MODE_REFRESH, NOTE_FILE_NO_MODE, MSG_SPECTRAL, true);

        // E: a 4.3 file (basis recorded).
        in = D3();
        in.choice = CHOICE_THC;
        ExpectOut("thc unselected", Evaluate(in), false, true, PRE_HIDDEN, true, MODE_NONREFRESH, NOTE_NONE, MSG_SELECT_THC, false);
        in.thcState = THC_UNREADABLE;
        ExpectOut("thc unreadable", Evaluate(in), false, true, PRE_HIDDEN, true, MODE_NONREFRESH, NOTE_NONE, MSG_THC_UNREADABLE, false);
        in.thcState = THC_READ;
        ExpectOut("E 4.3 file", Evaluate(in), false, true, PRE_HIDDEN, true, MODE_NONREFRESH, NOTE_NONE, MSG_THC, true);

        // F: a pre-4.3 file: offered, None by default (alone); a selection composes,
        // and its stated mode sets the mode.
        in.thcBasisUnknown = true;
        ExpectOut("F pre-4.3 alone", Evaluate(in), false, true, PRE_OFFERED, true, MODE_NONREFRESH, NOTE_NONE, MSG_THC_ALONE, true);
        in.preSelected = true;
        in.preIsEntry = true;
        in.preStatedMode = MODE_REFRESH;
        ExpectOut("F pre-4.3 composed", Evaluate(in), false, true, PRE_OFFERED, false, MODE_REFRESH, NOTE_SET_BY_FILE, MSG_THC_COMPOSED, true);

        // A pre-4.3 Bodner or spectral-method file is never composed.
        in.thcIsBodner = true;
        ExpectOut("pre-4.3 Bodner", Evaluate(in), false, true, PRE_HIDDEN, true, MODE_NONREFRESH, NOTE_NONE, MSG_THC_ALONE, true);
        in.thcIsBodner = false;
        in.thcIsSpectral = true;
        ExpectOut("spectral-method file", Evaluate(in), false, true, PRE_HIDDEN, true, MODE_NONREFRESH, NOTE_NONE, MSG_THC_SPECTRAL, true);

        // A meter that applies spectral corrections in its driver (Spyder4/5): the
        // pre-4.3 list is refused and a selection left in it composes nothing.
        in = D3();
        in.kind = KIND_SINGLE;
        in.matricesExposed = false;
        in.choice = CHOICE_THC;
        in.thcState = THC_READ;
        in.thcBasisUnknown = true;
        in.preSelected = true;
        in.preIsEntry = true;
        ExpectOut("Spyder pre-4.3", Evaluate(in), false, true, PRE_REFUSED, true, MODE_UNSTATED, NOTE_NONE, MSG_THC_ALONE, true);

        // Spyder4/5 spectral: an installed entry is the Display Type (list grayed);
        // a browsed file leaves the built-in list; the meter applies it.
        in = D3();
        in.kind = KIND_SINGLE;
        in.matricesExposed = false;
        in.choice = CHOICE_SPECTRAL;
        in.spectralSelected = true;
        in.spectralIsEntry = true;
        ExpectOut("Spyder entry", Evaluate(in), true, false, PRE_HIDDEN, false, MODE_UNSTATED, NOTE_SET_BY_FILE, MSG_SPECTRAL_DRIVER, true);
        in.spectralIsEntry = false;
        ExpectOut("Spyder browsed", Evaluate(in), true, false, PRE_HIDDEN, true, MODE_UNSTATED, NOTE_NONE, MSG_SPECTRAL_DRIVER, true);
        in.choice = CHOICE_NONE;
        ExpectOut("Spyder none", Evaluate(in), false, false, PRE_HIDDEN, true, MODE_UNSTATED, NOTE_NONE, MSG_DISPTYPE, true);

        // A spectrometer: no list, no spectral corrections. The spectral radio is
        // disabled and a spectral choice left over is none.
        in = D3();
        in.kind = KIND_NONE;
        in.holdsSamples = false;
        in.matricesExposed = false;
        in.choice = CHOICE_SPECTRAL;
        Outputs o = Evaluate(in);
        ExpectInt("(b) spectro spectral radio", o.spectralRadioEnabled, false);
        ExpectInt("(b) spectro choice", o.choice, CHOICE_NONE);
        ExpectOut("spectro", o, false, false, PRE_HIDDEN, false, MODE_UNSTATED, NOTE_NONE, MSG_NONE, true);

        // The meter did not start: none only.
        in = D3();
        in.meterAvailable = false;
        in.choice = CHOICE_THC;
        o = Evaluate(in);
        ExpectInt("(b) unavailable spectral radio", o.spectralRadioEnabled, false);
        ExpectInt("(b) unavailable thc radio", o.thcRadioEnabled, false);
        ExpectInt("(b) unavailable choice", o.choice, CHOICE_NONE);
        ExpectOut("unavailable", o, false, false, PRE_HIDDEN, false, MODE_UNSTATED, NOTE_NONE, MSG_UNAVAILABLE, true);
    }
    // (c) The observer's display name: the two CIE 2015 entries carry the standard,
    // every other name is shown as stored, and stored -> shown -> stored returns the
    // stored name for every name of the driver's list (restated from
    // Tools/spectro/xspect.c standardObserverDescription).
    static void CheckObserverNames()
    {
        if ( strcmp(ObserverDisplayName("CIE 2015 2 degree observer"), "CIE 2015 2\xB0 (CIE 170-2:2015)") != 0 )
            Fail("T93 (c) CIE 2015 2 degree display name: got '%s'", ObserverDisplayName("CIE 2015 2 degree observer"));
        if ( strcmp(ObserverDisplayName("CIE 2015 10 degree observer"), "CIE 2015 10\xB0 (CIE 170-2:2015)") != 0 )
            Fail("T93 (c) CIE 2015 10 degree display name: got '%s'", ObserverDisplayName("CIE 2015 10 degree observer"));
        static const char* const stored[] =
        {
            "Custom observer", "No observer", "Default",
            "CIE 1931 2 degree observer", "CIE 1964 10 degree observer",
            "CIE 2015 2 degree observer", "CIE 2015 10 degree observer",
            "Stiles & Burch 1955 2 degree observer (aligned)",
            "", "A name of a later driver",
        };
        for ( int i = 0; i < (int)(sizeof(stored) / sizeof(stored[0])); ++i )
        {
            const char* shown = ObserverDisplayName(stored[i]);
            const bool isCie2015 = ( i == 5 || i == 6 );
            if ( !isCie2015 && strcmp(shown, stored[i]) != 0 )
                Fail("T93 (c) '%s' must be shown as stored: got '%s'", stored[i], shown);
            if ( isCie2015 && strcmp(shown, stored[i]) == 0 )
                Fail("T93 (c) '%s' must be shown with its standard", stored[i]);
            if ( strcmp(ObserverStoredName(shown), stored[i]) != 0 )
                Fail("T93 (c) '%s' does not round-trip: got '%s'", stored[i], ObserverStoredName(shown));
            // A stored name is never mistaken for a display name.
            if ( strcmp(ObserverStoredName(stored[i]), stored[i]) != 0 )
                Fail("T93 (c) stored name '%s' changed by ObserverStoredName", stored[i]);
        }
        if ( ObserverDisplayName(NULL) != NULL || ObserverStoredName(NULL) != NULL )
            Fail("T93 (c) NULL must pass through");
    }
    // (d) The browsed file that is already listed. The installed path is in the
    // form Argyll's list gives on Windows (the folder from %APPDATA%, the rest
    // joined with '/'); the browsed one is the file dialog's.
    static void CheckSameFilePath()
    {
        struct Case { const char* a; const char* b; bool same; };
        static const Case cases[] =
        {
            { "C:\\Users\\u\\AppData\\Roaming/ArgyllCMS/necpa242w_full.ccss",
              "c:\\users\\U\\appdata\\roaming\\ArgyllCMS\\NECPA242W_FULL.ccss", true },
            { "C:\\Users\\u\\AppData\\Roaming\\color\\a.ccss",
              "C:\\Users\\u\\AppData\\Roaming\\color\\a.ccss", true },
            { "C:\\Users\\u\\AppData\\Roaming\\\\color\\.\\x\\..\\a.ccss",
              "C:/Users/u/AppData/Roaming/color/a.ccss", true },
            { "C:\\Users\\u\\a.ccss\\", "C:\\Users\\u\\a.ccss", true },
            { "\\\\server\\share\\a.ccss", "//SERVER/share/a.ccss", true },
            { "C:\\..\\a.ccss", "C:\\a.ccss", true },
            // Not the same file.
            { "C:\\Users\\u\\AppData\\Roaming\\color\\a.ccss",
              "C:\\Users\\u\\AppData\\Roaming\\ArgyllCMS\\a.ccss", false },
            { "C:\\Users\\u\\a.ccss", "C:\\Users\\u\\a.ccss.bak", false },
            { "C:\\Users\\u\\a.ccss", "C:\\Users\\u\\a.ccs", false },
            { "C:\\Users\\u\\a.ccss", "D:\\Users\\u\\a.ccss", false },
            { "\\\\server\\share\\a.ccss", "\\\\other\\share\\a.ccss", false },
            { "\\\\server\\share\\a.ccss", "C:\\server\\share\\a.ccss", false },
            { "C:\\Users\\u\\x\\a.ccss", "C:\\Users\\u\\a.ccss", false },
            // An empty path (an item with no file) names no file.
            { "", "", false },
            { "", "C:\\a.ccss", false },
            { "C:\\a.ccss", "", false },
        };
        for ( int i = 0; i < (int)(sizeof(cases) / sizeof(cases[0])); ++i )
        {
            if ( SameFilePath(cases[i].a, cases[i].b) != cases[i].same )
                Fail("T93 (d) case %d: SameFilePath('%s', '%s') = %d, want %d", i, cases[i].a, cases[i].b,
                     (int)SameFilePath(cases[i].a, cases[i].b), (int)cases[i].same);
            // The rule is symmetric.
            if ( SameFilePath(cases[i].b, cases[i].a) != cases[i].same )
                Fail("T93 (d) case %d reversed: SameFilePath('%s', '%s') = %d, want %d", i, cases[i].b, cases[i].a,
                     (int)SameFilePath(cases[i].b, cases[i].a), (int)cases[i].same);
        }
        if ( SameFilePath(NULL, NULL) || SameFilePath(NULL, "C:\\a.ccss") || SameFilePath("C:\\a.ccss", NULL) )
            Fail("T93 (d) NULL must match nothing");

        // The list as the page holds it: installed entries (an item with no file
        // has ""), then a file browsed before, then a duplicate of entry 1.
        std::vector<std::string> listed;
        listed.push_back("");
        listed.push_back("C:\\Users\\u\\AppData\\Roaming/ArgyllCMS/necpa242w_full.ccss");
        listed.push_back("C:\\Users\\u\\AppData\\Roaming/color/b.ccss");
        listed.push_back("D:\\cal\\mine.ccss");
        listed.push_back("c:\\users\\u\\appdata\\roaming\\argyllcms\\NECPA242W_FULL.CCSS");
        ExpectInt("(d) installed file browsed", FindSameFilePath(listed, "C:\\Users\\u\\AppData\\Roaming\\ArgyllCMS\\necpa242w_full.ccss"), 1);
        ExpectInt("(d) second installed file browsed", FindSameFilePath(listed, "C:\\Users\\u\\AppData\\Roaming\\color\\B.ccss"), 2);
        ExpectInt("(d) earlier browsed file browsed again", FindSameFilePath(listed, "d:/CAL/mine.ccss"), 3);
        ExpectInt("(d) a file not listed", FindSameFilePath(listed, "D:\\cal\\other.ccss"), -1);
        ExpectInt("(d) empty path", FindSameFilePath(listed, ""), -1);
        ExpectInt("(d) empty list", FindSameFilePath(std::vector<std::string>(), "D:\\cal\\mine.ccss"), -1);
    }
}

static void RunT93()
{
    printf("T93 the meter correction page's rules...\n");
    T93Step::CheckClassify();
    T93Step::CheckEvaluate();
    T93Step::CheckObserverNames();
    T93Step::CheckSameFilePath();
}

// ===========================================================================
// T94: one pattern-levels value per output (libHCFR/PatternLevels.h).
// Pure assertions, exact compares, no golden files. Covers every output mode
// (manual plus display modes 0..10) against every combination of stored
// values, the SEVEN-G's stored-value rule on both sides of its independence
// switch, and the one-time migration: for every old-setting combination the
// migrated values resolve to the grid the OLD formula gave (restated below as
// the reference), except exactly the two deliberate exception states:
//   PGenerator  Use10bit=1, TenBitPGen=0            10-bit -> 8-bit
//   SEVEN-G     Use10bit=1, MuriBitDepth != 1       10-bit -> 8-bit
// ===========================================================================
#include "../../libHCFR/PatternLevels.h"

namespace T94Levels
{
    using namespace PatternLevels;

    static const int kFirstMode = 0, kLastMode = 10;	// DISPLAY_GDI .. DISPLAY_SIXG
    static const int kDepths[] = { -1, 0, 1, 2, 3 };	// unknown, 8, 10, 12 bit, out of range
    static const int kNumDepths = (int)(sizeof(kDepths) / sizeof(kDepths[0]));

    // The pre-migration rule, restated from ColorHCFRConfig.cpp as it was
    // (RefreshUse10bitLevels before this change): the global flag was ORed into
    // modes 2, 6 and 9; each also had its own flag, the SEVEN-G's being its
    // output bit depth.
    static bool OldFormula(bool manual, int mode, bool use10bit, bool tenBitPGen, bool tenBitMadvr, int muriBitDepth)
    {
        if (manual)
            return use10bit;
        const bool capable = (mode == 2 || mode == 6 || mode == 9);
        return (use10bit && capable) || (mode == 6 && tenBitPGen) || (mode == 2 && tenBitMadvr)
            || (mode == 9 && muriBitDepth == 1);
    }

    // The new rule as the maintainer stated it (2026-12-27), written out
    // independently of PatternLevels::Resolve.
    static bool Spec(bool manual, int mode, const Stored& s, bool independent)
    {
        if (manual) return s.manual10;
        if (mode == 6) return s.pgen10;
        if (mode == 2) return s.madvr10;
        if (mode == 9) return independent ? s.sevenG10 : (s.muriBitDepth == 1);
        return false;
    }

    static const char* ModeName(bool manual, int mode)
    {
        static char buf[32];
        if (manual) return "manual";
        sprintf(buf, "mode %d", mode);
        return buf;
    }

    static void CheckResolve()
    {
        int checked = 0;
        for (int m = 0; m < 2; ++m)
        for (int mode = kFirstMode; mode <= kLastMode; ++mode)
        for (int bits = 0; bits < 16; ++bits)
        for (int d = 0; d < kNumDepths; ++d)
        for (int ind = 0; ind < 2; ++ind)
        {
            const bool manual = (m == 1);
            Stored s;
            s.manual10 = (bits & 1) != 0;
            s.pgen10   = (bits & 2) != 0;
            s.madvr10  = (bits & 4) != 0;
            s.sevenG10 = (bits & 8) != 0;
            s.muriBitDepth = kDepths[d];
            const bool got = Resolve(manual, mode, s, ind != 0);
            const bool want = Spec(manual, mode, s, ind != 0);
            if (got != want)
                Fail("T94 resolve %s stored(manual=%d pgen=%d madvr=%d sevenG=%d depth=%d) independent=%d: got %d want %d",
                     ModeName(manual, mode), s.manual10, s.pgen10, s.madvr10, s.sevenG10, s.muriBitDepth, ind, got, want);
            // An output that cannot have 10-bit levels never resolves to them.
            if (!OutputHas10bitLevels(manual, mode) && got)
                Fail("T94 %s is 8-bit only but resolved 10-bit", ModeName(manual, mode));
            ++checked;
        }
        if (checked != 2 * 11 * 16 * kNumDepths * 2)
            Fail("T94 resolve: checked %d combinations, expected %d", checked, 2 * 11 * 16 * kNumDepths * 2);

        // The capable set, exactly: manual, madVR, PGenerator, SEVEN-G.
        for (int mode = kFirstMode; mode <= kLastMode; ++mode)
        {
            const bool want = (mode == 2 || mode == 6 || mode == 9);
            if (OutputHas10bitLevels(false, mode) != want)
                Fail("T94 OutputHas10bitLevels(mode %d) = %d, want %d", mode, OutputHas10bitLevels(false, mode), want);
            if (!OutputHas10bitLevels(true, mode))
                Fail("T94 OutputHas10bitLevels(manual, mode %d) = 0, want 1", mode);
        }

        // Named cases. The SIX-G (10) with everything set is still 8-bit; the
        // SEVEN-G follows its output depth while not independent and its own
        // key once independent; the global no longer reaches any automatic output.
        Stored all; all.manual10 = all.pgen10 = all.madvr10 = all.sevenG10 = true; all.muriBitDepth = 1;
        if (Resolve(false, MODE_SIXG, all, false) || Resolve(false, MODE_SIXG, all, true))
            Fail("T94 SIX-G resolved 10-bit levels");
        Stored sg; sg.manual10 = true; sg.pgen10 = false; sg.madvr10 = false; sg.sevenG10 = true; sg.muriBitDepth = 0;
        if (Resolve(false, MODE_SEVENG, sg, false))
            Fail("T94 SEVEN-G (not independent, output 8-bit, stored 1) resolved 10-bit");
        if (!Resolve(false, MODE_SEVENG, sg, true))
            Fail("T94 SEVEN-G (independent, stored 1) resolved 8-bit");
        if (Resolve(false, MODE_PGEN, sg, false) || Resolve(false, MODE_MADVR, sg, false))
            Fail("T94 the manual value leaked into an automatic output");
        if (!Resolve(true, MODE_PGEN, sg, false))
            Fail("T94 manual generator ignored the manual value");
    }

    static void CheckSevenGStored()
    {
        for (int d = 0; d < kNumDepths; ++d)
        for (int st = 0; st < 2; ++st)
        {
            const int depth = kDepths[d];
            if (SevenGStoredValue(false, st != 0, depth) != (depth == 1))
                Fail("T94 SEVEN-G stored value (not independent, stored %d, depth %d) must equal the output depth", st, depth);
            if (SevenGStoredValue(true, st != 0, depth) != (st != 0))
                Fail("T94 SEVEN-G stored value (independent, stored %d, depth %d) must be the stored value", st, depth);
        }
    }

    static void CheckMigration()
    {
        int combos = 0, diffs = 0, exceptions = 0;
        for (int u = 0; u < 2; ++u)
        for (int p = 0; p < 2; ++p)
        for (int v = 0; v < 2; ++v)
        for (int d = 0; d < kNumDepths; ++d)
        {
            OldSettings o;
            o.use10bit = (u != 0); o.tenBitPGen = (p != 0); o.tenBitMadvr = (v != 0); o.muriBitDepth = kDepths[d];
            const Stored s = Migrate(o);
            ++combos;

            // The migrated values themselves.
            if (s.manual10 != o.use10bit)
                Fail("T94 migrate (u%d p%d v%d d%d): manual10 %d, want %d", u, p, v, o.muriBitDepth, s.manual10, o.use10bit);
            if (s.pgen10 != o.tenBitPGen)
                Fail("T94 migrate (u%d p%d v%d d%d): TenBitPGen changed to %d", u, p, v, o.muriBitDepth, s.pgen10);
            if (s.madvr10 != (o.tenBitMadvr || o.use10bit))
                Fail("T94 migrate (u%d p%d v%d d%d): TenBitMadvr %d, want %d", u, p, v, o.muriBitDepth, s.madvr10, o.tenBitMadvr || o.use10bit);
            if (s.sevenG10 != (o.muriBitDepth == 1))
                Fail("T94 migrate (u%d p%d v%d d%d): Muri10bitLevels %d, want %d", u, p, v, o.muriBitDepth, s.sevenG10, o.muriBitDepth == 1);
            if (s.muriBitDepth != o.muriBitDepth)
                Fail("T94 migrate (u%d p%d v%d d%d): MuriBitDepth changed to %d", u, p, v, o.muriBitDepth, s.muriBitDepth);
            // Right after migration the SEVEN-G sync has nothing to write.
            if (SevenGStoredValue(false, s.sevenG10, s.muriBitDepth) != s.sevenG10)
                Fail("T94 migrate (u%d p%d v%d d%d): SEVEN-G stored value not in sync with its output depth", u, p, v, o.muriBitDepth);

            for (int m = 0; m < 2; ++m)
            for (int mode = kFirstMode; mode <= kLastMode; ++mode)
            {
                const bool manual = (m == 1);
                if (manual && mode != kFirstMode) continue;	// the manual generator ignores the mode
                const bool oldGrid = OldFormula(manual, mode, o.use10bit, o.tenBitPGen, o.tenBitMadvr, o.muriBitDepth);
                if (ResolveOld(manual, mode, o) != oldGrid)
                    Fail("T94 PatternLevels::ResolveOld disagrees with the restated old formula at %s (u%d p%d v%d d%d)",
                         ModeName(manual, mode), u, p, v, o.muriBitDepth);
                const bool newGrid = Resolve(manual, mode, s, false);
                // Flipping the SEVEN-G independent right after migration changes nothing.
                if (Resolve(manual, mode, s, true) != newGrid)
                    Fail("T94 %s (u%d p%d v%d d%d): migrated grid depends on the SEVEN-G switch", ModeName(manual, mode), u, p, v, o.muriBitDepth);

                const bool pgenException  = !manual && mode == 6 && o.use10bit && !o.tenBitPGen;
                const bool sevenGException = !manual && mode == 9 && o.use10bit && o.muriBitDepth != 1;
                const bool exception = pgenException || sevenGException;
                if (exception)
                {
                    ++exceptions;
                    if (!oldGrid || newGrid)
                        Fail("T94 exception %s (u%d p%d v%d d%d): old %d new %d, want old 1 new 0 (10-bit -> 8-bit)",
                             ModeName(manual, mode), u, p, v, o.muriBitDepth, oldGrid, newGrid);
                }
                else if (newGrid != oldGrid)
                    Fail("T94 %s (u%d p%d v%d d%d): migrated grid %d differs from the old grid %d",
                         ModeName(manual, mode), u, p, v, o.muriBitDepth, newGrid, oldGrid);
                if (newGrid != oldGrid) ++diffs;
            }
        }
        // 40 old combinations; the PGenerator exception covers u1 p0 (x2 madVR x5 depths) = 10,
        // the SEVEN-G one u1 with depth != 1 (x2 x2 x4) = 16. Those 26, and nothing else, move.
        if (combos != 40)
            Fail("T94 migrate: %d old combinations, expected 40", combos);
        if (exceptions != 26)
            Fail("T94 migrate: %d exception states, expected 26", exceptions);
        if (diffs != exceptions)
            Fail("T94 migrate: %d grids moved, but only the %d exception states may", diffs, exceptions);
    }
}

static void RunT94()
{
    printf("T94 one pattern-levels value per output, and its one-time migration...\n");
    T94Levels::CheckResolve();
    T94Levels::CheckSevenGStored();
    T94Levels::CheckMigration();
}

// ===========================================================================
// T95: the Murideo idle black at the generator page's OK (libHCFR/MurideoIdleBlack.h).
// Pure assertions, no golden files. Every combination of the five inputs across
// display modes -1..11 (DISPLAY_GDI..DISPLAY_SIXG plus one out of range on each
// side) is checked against the rule restated below, and the count of "send"
// answers must be exactly two (SEVEN-G and SIX-G, all conditions met).
// ===========================================================================
#include "../../libHCFR/MurideoIdleBlack.h"

namespace T95IdleBlack
{
    // The rule, restated: re-send only when the range changed, the output is
    // the SEVEN-G (9) or the SIX-G (10), the page's readout answered for it,
    // Dolby Vision is not engaged, and no built-in pattern shown from the page
    // is known to be up.
    static bool Expected(bool rangeChanged, int mode, bool answered, bool dv, bool shown)
    {
        const bool murideo = (mode == 9 || mode == 10);
        return rangeChanged && murideo && answered && !dv && !shown;
    }

    static void CheckAll()
    {
        int sends = 0, checked = 0;
        for (int mode = -1; mode <= 11; ++mode)
            for (int bits = 0; bits < 16; ++bits)
            {
                const bool rc = (bits & 1) != 0, an = (bits & 2) != 0, dv = (bits & 4) != 0, sh = (bits & 8) != 0;
                const bool got = MurideoIdleBlack::ShouldResend(rc, mode, an, dv, sh);
                const bool want = Expected(rc, mode, an, dv, sh);
                ++checked;
                if (got) ++sends;
                if (got != want)
                    Fail("T95: mode %d rangeChanged %d answered %d dv %d shown %d: got %d, want %d",
                         mode, (int)rc, (int)an, (int)dv, (int)sh, (int)got, (int)want);
            }
        if (checked != 13 * 16) Fail("T95: checked %d combinations, want %d", checked, 13 * 16);
        if (sends != 2) Fail("T95: %d combinations send, want exactly 2", sends);
        if (MurideoIdleBlack::MODE_SEVENG != 9 || MurideoIdleBlack::MODE_SIXG != 10)
            Fail("T95: mode constants %d / %d, want 9 / 10", (int)MurideoIdleBlack::MODE_SEVENG, (int)MurideoIdleBlack::MODE_SIXG);
    }
}

static void RunT95()
{
    printf("T95 Murideo idle black at the generator page's OK...\n");
    T95IdleBlack::CheckAll();
}

int main(int argc, char* argv[])
{
    const char* mode = (argc > 1) ? argv[1] : "verify";
    g_goldenDir = (argc > 2) ? argv[2] : "golden";
    if (strcmp(mode, "gen") == 0)
        g_genMode = true;
    else if (strcmp(mode, "verify") != 0)
    {
        printf("usage: ColorMathTest [gen|verify] [goldenDir]\n");
        return 2;
    }
    if (g_genMode)
        _mkdir(g_goldenDir.c_str());

    RunT1();
    RunT1b();
    RunT2();
    RunT3();
    RunT4();
    RunT5();
    RunT6();
    RunT7();
    RunT8();
    RunT9();
    RunT10();
    RunT11();
    RunT12();
    RunT13();
    RunT14();
    RunT18();
    RunT19();
    RunT32();
    RunT22();
    RunT41();
    RunT42();
    RunT43();
    RunT44();
    RunT45();
    RunT46();
    RunT47();
    RunT48();
    RunT49();
    RunT50();
    RunT51();
    RunT52();
    RunT53();
    RunT54();
    RunT55();
    RunT58();
    RunT59();
    RunT60();
    RunT61();
    RunT62();
    RunT63();
    RunT64();
    RunT70();
    RunT66();
    RunT67();
    RunT69();
    RunT68();
    RunT65();
    RunT71();
    RunT72();
    RunT91();
    RunT92();
    RunT93();
    RunT94();
    RunT95();

    if (g_failures)
    {
        printf("\n%d FAILURE(S)\n", g_failures);
        return 1;
    }
    printf("\nALL TESTS PASSED (%s mode)\n", g_genMode ? "gen" : "verify");
    return 0;
}
