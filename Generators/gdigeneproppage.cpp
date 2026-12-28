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

// GDIGenePropPage.cpp : implementation file
//

#include "stdafx.h"
#include "ColorHCFR.h"
#include "GDIGenerator.h"
#include "PGenProtocol.h"
#include "../libHCFR/DolbyVisionTunnel.h"	// Murideo settings: which Dolby Vision choices engage
#include "../libHCFR/PatternLevels.h"
#include "../libHCFR/MurideoIdleBlack.h"	// the generator page's OK: re-send the Murideo idle black?
#include <uxtheme.h>
#include <vsstyle.h>
#pragma comment(lib, "uxtheme.lib")

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif


/////////////////////////////////////////////////////////////////////////////
// CGDIGenePropPage property page

// Local child-control ids for the programmatic DVDO AVLab TPG config panel.
#define IDC_DVDO_STATUS       1705
#define IDC_DVDO_PATCAT_COMBO 1707
#define IDC_DVDO_PAT_COMBO    1708
#define IDC_DVDO_SHOW_BTN     1709
#define IDC_DVDO_OFF_BTN      1710
#define IDC_DVDO_READOUT      1711
#define IDC_DVDO_REFRESH_BTN  1712
#define IDC_DVDO_SETTINGS_BTN 1713
#define IDC_DVDO_DLG_COM      1750
#define IDC_DVDO_DLG_RES      1751
#define IDC_DVDO_DLG_FMT      1752
#define IDC_DVDO_DLG_RANGE    1753
#define IDC_DVDO_DLG_TEST     1754
#define IDC_DVDO_DLG_APPLY    1755
#define IDC_DVDO_DLG_CLOSE    1756
// Murideo Seven-G config panel child-control ids.
#define IDC_MURI_COM_COMBO    1720
#define IDC_MURI_TGRP_COMBO   1721
#define IDC_MURI_TIMING_COMBO 1722
#define IDC_MURI_PGRP_COMBO   1724
#define IDC_MURI_PAT_COMBO    1725
#define IDC_MURI_TEST_BTN     1726
#define IDC_MURI_APPLY_BTN    1727
#define IDC_MURI_SHOW_BTN     1728
#define IDC_MURI_STATUS       1729
#define IDC_MURI_IP_EDIT      1730
#define IDC_MURI_NET_CHECK    1731
#define IDC_MURI_READOUT      1732
#define IDC_MURI_REFRESH_BTN  1733
#define IDC_MURI_HDR_COMBO    1734
#define IDC_MURI_SETTINGS_BTN 1735
#define IDC_MURI_FMT_COMBO    1736
#define IDC_MURI_RANGE_COMBO  1737
#define IDC_MURI_GAMUT_COMBO  1738
#define IDC_MURI_DEPTH_COMBO  1739
#define IDC_MURI_CLOSE_BTN    1740
#define IDC_MURI_EDID_BTN     1741		// main-panel "Sink EDID" button
#define IDC_MURI_EDID_READOUT 1742
#define IDC_MURI_EDID_REFRESH_BTN 1743
#define IDC_MURI_EDID_COPY_BTN    1744
#define IDC_MURI_EDID_CLOSE_BTN   1745
#define IDC_SIXG_SURVEY_BTN       1746		// main-panel "Pattern survey" button (SIX-G only)
#define IDC_MURI_DV_COMBO         1747		// settings dialog: Dolby Vision off / map mode
#define IDC_SIXG_SURVEY_STATUS    1760
#define IDC_SIXG_SURVEY_NAME      1761
#define IDC_SIXG_SURVEY_SKIP      1762
#define IDC_SIXG_SURVEY_BACK      1763
#define IDC_SIXG_SURVEY_RECORD    1764
#define IDC_SIXG_SURVEY_CLOSE     1765
#define IDC_MURI_OFF_BTN      1748		// main-panel "Patterns off" (1746/1747 are taken on seveng-dv/field-test)
// PGenerator settings dialog: the address field and its Refresh (free on every local branch, 2026-12-05).
#define IDC_PGEN_ADDR_EDIT        1766
#define IDC_PGEN_ADDR_REFRESH_BTN 1767

// PatternLevels.h keeps its own copy of the output modes (it has no MFC); they must agree.
static_assert(PatternLevels::MODE_MADVR == DISPLAY_madVR && PatternLevels::MODE_PGEN == DISPLAY_rPI &&
	PatternLevels::MODE_SEVENG == DISPLAY_MURIDEO && PatternLevels::MODE_SIXG == DISPLAY_SIXG,
	"PatternLevels output modes must match DISPLAY_*");
static_assert(MurideoIdleBlack::MODE_SEVENG == DISPLAY_MURIDEO && MurideoIdleBlack::MODE_SIXG == DISPLAY_SIXG,
	"MurideoIdleBlack output modes must match DISPLAY_*");

// Implemented in GDIGenerator.cpp: open the port, run output setup, then close.
extern bool CGDIGenerator_DvdoTestConnection(const CString& comPort, CString& fwOut);
extern CString CGDIGenerator_MuriActivePort();	// port actually open, empty if none
extern CString CGDIGenerator_MuriActiveIp();	// address actually in use, empty if none
// Built-in pattern (command 80) + output format (command 61) tables & actions.
extern int         CGDIGenerator_DvdoCatCount();
extern const char* CGDIGenerator_DvdoCatName(int ci);
extern int         CGDIGenerator_DvdoPatCountInCat(int ci);
extern const char* CGDIGenerator_DvdoPatName(int ci, int pi);
extern int         CGDIGenerator_DvdoPatCode(int ci, int pi);
extern bool        CGDIGenerator_DvdoFindPattern(int code, int& ciOut, int& piOut);
extern bool        CGDIGenerator_DvdoShowPattern(const CString& comPort, int outputFormat, int patternCode, CString& msgOut);
extern bool        CGDIGenerator_DvdoQueryReadout(const CString& comPort, int csConfig, bool lim, CString& out);
extern int         CGDIGenerator_DvdoFmtCount();
extern const char* CGDIGenerator_DvdoFmtName(int i);
extern int         CGDIGenerator_DvdoFmtCode(int i);
extern bool        CGDIGenerator_DvdoApplyOutput(const CString& comPort, int colorSpace, int formatCode, int limitedRange, CString& msgOut);
extern int         CGDIGenerator_DvdoFmtIndexForCode(int code);
// Murideo Seven-G preset tables + actions (GDIGenerator.cpp).
extern int         CGDIGenerator_MuriTimingGroups();
extern const char* CGDIGenerator_MuriTimingGroupName(int gi);
extern int         CGDIGenerator_MuriTimingCount(int gi);
extern const char* CGDIGenerator_MuriTimingName(int gi, int i);
extern int         CGDIGenerator_MuriTimingId(int gi, int i);
extern bool        CGDIGenerator_MuriFindTiming(int id, int& gi, int& ii);
extern int         CGDIGenerator_MuriPatGroups();
extern const char* CGDIGenerator_MuriPatGroupName(int gi);
extern int         CGDIGenerator_MuriPatCount(int gi);
extern const char* CGDIGenerator_MuriPatName(int gi, int i);
extern int         CGDIGenerator_MuriPatId(int gi, int i);
extern int         CGDIGenerator_MuriPatBer(int gi, int i);
extern bool        CGDIGenerator_MuriFindPat(int id, int ber, int& gi, int& ii);
extern int         CGDIGenerator_MuriCsCount();
extern const char* CGDIGenerator_MuriCsName(int i);
extern int         CGDIGenerator_MuriCsId(int i);
extern int         CGDIGenerator_MuriCsIndexForId(int id);
extern bool        CGDIGenerator_MuriTestConnection(bool useNet, const CString& ip, const CString& comPort, CString& msgOut);
extern bool        CGDIGenerator_MuriApplySettings(bool useNet, const CString& ip, const CString& comPort, int timingId, int csId, int bt2020, int hdrMode, int bitDepth, int dvSetting, CString& msgOut, DWORD* landedOut, DWORD* storeOut, int* dvResultOut, CString* dvNoteOut);
extern bool        CGDIGenerator_MuriReadSinkInfo(bool useNet, const CString& ip, const CString& comPort, int tcpPort, CString& summaryOut);
extern bool        CGDIGenerator_MuriShowPattern(bool useNet, const CString& ip, const CString& comPort, int patternId, int patternBer, CString& msgOut);
extern bool        CGDIGenerator_MuriPatternsOff(bool useNet, const CString& ip, const CString& comPort, CString& msgOut);
extern void        CGDIGenerator_MuriTraceNote(const CString& text);
extern bool        CGDIGenerator_MuriQueryReadout(const CString& ip, CString& readoutOut);
extern bool        CGDIGenerator_MuriQueryReadoutSerial(const CString& comPort, CString& readoutOut);
// The SIX-G shares the Seven-G's panel and dialogs; the selected model picks the tables,
// the transport and the config keys (GDIGenerator.cpp).
extern int         CGDIGenerator_MuriModel();
extern void        CGDIGenerator_MuriSetModel(int model);
extern const char* CGDIGenerator_MuriModelName();
extern const char* CGDIGenerator_MuriModelNameOf(int model);
extern CString     CGDIGenerator_MuriKey(LPCSTR muriKey);
#define MURIKEY(key) ((LPCSTR)CGDIGenerator_MuriKey(key))
extern bool        CGDIGenerator_SixGHdrSlots(const CString& comPort, int eotfOut[8]);
extern bool        CGDIGenerator_SixGSurveyStep(const CString& comPort, int id, int& ack, int& readBack, CString* dvMsgOut = NULL);
extern bool        CGDIGenerator_MuriDvFullRangeNote(int dvSetting, BOOL b16_235, CString& msgOut, bool onlyIfNotShown);
extern bool        CGDIGenerator_MuriDvRefusesReference(int dvSetting, CString& msgOut);
extern CString     CGDIGenerator_MuriDvContainerLine();
extern bool        CGDIGenerator_MuriDvTransportCommitted(bool useNet, const CString& ip, const CString& comPort, CString& msgOut);
extern bool        CGDIGenerator_MuriDvEngagedAny();	// HCFR holds Dolby Vision engaged on the live or configured device
extern bool        CGDIGenerator_MuriQueryState(bool useNet, const CString& ip, const CString& comPort, int& timingId, int& csId, int& bt2020, int& hdrMode, int& bitDepth);

IMPLEMENT_DYNCREATE(CGDIGenePropPage, CPropertyPageWithHelp)

CGDIGenePropPage::CGDIGenePropPage() : CPropertyPageWithHelp(CGDIGenePropPage::IDD)
{
	//{{AFX_DATA_INIT(CGDIGenePropPage)
	m_rectSizePercent = 0;
	m_offsetx = 0;
	m_pgenQuerying = FALSE;
	m_muriPickerModel = -1;
	m_dvdoQuerying = FALSE;
	m_muriQuerying = FALSE;
	m_pgenQuerySettle = FALSE;
	m_pgenLastOk = FALSE;
	m_muriReadoutOk = FALSE;
	m_muriReadoutModel = -1;
	m_muriReadoutNet = false;
	m_muriPatternShown = FALSE;
	m_pgenReadoutDovi = FALSE;
	m_offsety =0;
	m_bgStimPercent = 0;
	m_Intensity = 0;
	//}}AFX_DATA_INIT
	m_activeMonitorNum = 0;
	m_pGenerator = NULL;
	m_nDisplayMode = GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE);
	m_b16_235 = FALSE;
	m_busePic = FALSE;
    m_madVR_3d = FALSE;
    m_madVR_vLUT = FALSE;
	m_madVR_HDR = FALSE;
	m_madVR_OSD = FALSE;
	m_bdispTrip = FALSE;
	m_bdispTrip = GetConfig()->GetProfileInt("GDIGenerator","DISPLAYTRIPLETS",1);
	m_brPi_user = FALSE;
	m_b10bitPGen = FALSE;
	m_b10bitMadvr = FALSE;
	m_b10bitMuri = FALSE;
	m_bLinear = FALSE;
	m_bHdr10 = GetConfig()->GetProfileInt("GDIGenerator","EnableHDR10",0);
	m_castHasDevice = false;
	m_doScreenBlanking = FALSE;

	m_grpDisplay = m_grpMadvr = m_grpCast = m_grpPgen = m_grpSignal = m_grpPattern = m_grpBlanking = m_grpDvdo = m_grpMuri = NULL;
	m_lblOutput = m_lblScreen = m_lblSize = m_lblApl = m_lblIntensity = NULL;
	m_lblXoff = m_lblYoff = m_lblCastDev = m_lblRange = m_lblOffset = NULL;
	m_lblDvdoPatCat = m_lblDvdoPat = NULL;
	m_lblMuriPatGrp = m_lblMuriPat = NULL;
}

CGDIGenePropPage::~CGDIGenePropPage()
{
}

void CGDIGenePropPage::DoDataExchange(CDataExchange* pDX)
{
	CPropertyPageWithHelp::DoDataExchange(pDX);
	//{{AFX_DATA_MAP(CGDIGenePropPage)
    DDX_Control(pDX, IDC_MADVR_3D, m_madVREdit);
	DDX_Control(pDX, IDC_MONITOR_COMBO, m_monitorComboCtrl);
	DDX_Control(pDX, IDC_CCAST_COMBO, m_cCastComboCtrl);
    DDX_Control(pDX, IDC_MADVR_3D2, m_madVREdit2);
    DDX_Control(pDX, IDC_MADVR_HDR, m_madVREdit4);
    DDX_Control(pDX, IDC_MADVR_OSD, m_madVREdit3);
    DDX_Control(pDX, IDC_USEPIC, m_usePicEdit);
	DDX_Text(pDX, IDC_PATTERNSIZE_EDIT, m_rectSizePercent);
	DDX_Text(pDX, IDC_BGSTIM_EDIT, m_bgStimPercent);
	DDX_Text(pDX, IDC_INTENSITY_EDIT, m_Intensity);
	DDX_Text(pDX, IDC_XOFFSET_EDIT, m_offsetx);
	DDX_Text(pDX, IDC_YOFFSET_EDIT, m_offsety);
	DDX_Control(pDX, IDC_INTENSITY_EDIT, m_bIntensity);
	DDV_MinMaxUInt(pDX, m_rectSizePercent, 1, 100);
	DDV_MinMaxUInt(pDX, m_bgStimPercent, 0, 100);
	DDV_MinMaxUInt(pDX, m_Intensity, 1, 100);
	DDX_Check(pDX, IDC_MADVR_3D, m_madVR_3d);
	DDX_Check(pDX, IDC_MADVR_3D2, m_madVR_vLUT);
	DDX_Check(pDX, IDC_MADVR_HDR, m_madVR_HDR);
	DDX_Check(pDX, IDC_MADVR_OSD, m_madVR_OSD);
	DDX_Check(pDX, IDC_USEPIC, m_busePic);
	DDX_Check(pDX, IDC_DISP_TRIP, m_bdispTrip);
	DDX_Check(pDX, IDC_DISP_TRIP2, m_bLinear);
	DDX_Check(pDX, IDC_DISP_TRIP3, m_brPi_user);
	DDX_Check(pDX, IDC_ENBL_HDR, m_bHdr10);
	//}}AFX_DATA_MAP
}


#define WM_PGEN_QUERY_DONE (WM_USER + 172)
#define WM_DVDO_QUERY_DONE (WM_USER + 173)
#define WM_MURI_QUERY_DONE (WM_USER + 174)
#define WM_MURI_DLG_READSTATE (WM_USER + 175)	// CMuriSettingsDlg: read the device once the dialog shows

#define IDC_PGEN_FORMAT_COMBO   (IDC_PGEN_AVI_BASE + 1)
#define IDC_PGEN_DYNRANGE_COMBO (IDC_PGEN_AVI_BASE + 5)

BEGIN_MESSAGE_MAP(CGDIGenePropPage, CPropertyPageWithHelp)
	//{{AFX_MSG_MAP(CGDIGenePropPage)
	ON_BN_CLICKED(IDC_OVERLAY, OnTestOverlay)
	//}}AFX_MSG_MAP
	ON_CBN_DROPDOWN(IDC_MONITOR_COMBO, OnDropdownMonitorCombo)
	ON_CBN_SELCHANGE(IDC_GEN_OUTPUT_COMBO, OnSelchangeOutput)
	ON_BN_CLICKED(IDC_DISP_TRIP3, OnUserPatternClick)
	ON_BN_CLICKED(IDC_PGEN_10BIT_CHECK, On10bitClick)
	ON_BN_CLICKED(IDC_PGEN_SETTINGS_BTN, OnPgenSettings)
	ON_BN_CLICKED(IDC_PGEN_REFRESH_BTN, OnPgenRefresh)
	ON_BN_CLICKED(IDC_DVDO_SHOW_BTN, OnDvdoShow)
	ON_BN_CLICKED(IDC_DVDO_OFF_BTN, OnDvdoOff)
	ON_BN_CLICKED(IDC_DVDO_REFRESH_BTN, OnDvdoRefresh)
	ON_BN_CLICKED(IDC_DVDO_SETTINGS_BTN, OnDvdoSettings)
	ON_CBN_SELCHANGE(IDC_DVDO_PATCAT_COMBO, OnDvdoCatChange)
	ON_BN_CLICKED(IDC_MURI_SHOW_BTN, OnMuriShow)
	ON_BN_CLICKED(IDC_MURI_OFF_BTN, OnMuriOff)
	ON_BN_CLICKED(IDC_MURI_REFRESH_BTN, OnMuriRefresh)
	ON_BN_CLICKED(IDC_MURI_SETTINGS_BTN, OnMuriSettings)
	ON_BN_CLICKED(IDC_MURI_EDID_BTN, OnMuriEdid)
	ON_BN_CLICKED(IDC_SIXG_SURVEY_BTN, OnSixGSurvey)
	ON_CBN_SELCHANGE(IDC_MURI_PGRP_COMBO, OnMuriPatGrpChange)
	ON_MESSAGE(WM_PGEN_QUERY_DONE, OnPgenQueryDone)
	ON_MESSAGE(WM_DVDO_QUERY_DONE, OnDvdoQueryDone)
	ON_MESSAGE(WM_MURI_QUERY_DONE, OnMuriQueryDone)
	ON_WM_CTLCOLOR()
	ON_WM_DESTROY()
END_MESSAGE_MAP()

/////////////////////////////////////////////////////////////////////////////
// Runtime-built layout helpers (mirrors the redesigned References page).
// The .rc template positions for IDD_GENERATOR_GDI_PROP_PAGE are ignored;
// every visible control is placed here so all 5 localized templates yield one
// identical layout. Rows inside a group use a fixed pitch and groups are
// stacked top-to-bottom, so no two controls can overlap.
namespace {

// dlu metrics. Group spans the dialog width (x = GRP_X .. GRP_X+GRP_W on a
// 186-dlu page). Rows: a labelled field puts the label at LBL_X and the input
// at FLD_X; checkboxes span the group. ROW_F/ROW_C are the vertical pitches.
const int GRP_X = 3, GRP_W = 180;
const int LBL_X = 10, FLD_X = 98, FLD_W = 26, CHK_W = 168;
const int TOP_INSET = 11, ROW_F = 15, ROW_C = 15, BOT_PAD = 2, GRP_GAP = 4;

struct DlgMap
{
    HWND h;
    CPoint at(int x, int y) { CRect r(x, y, x + 1, y + 1); ::MapDialogRect(h, &r); return CPoint(r.left, r.top); }
    int w(int n)  { CRect r(0, 0, n, 1); ::MapDialogRect(h, &r); return r.right; }
    int ht(int n) { CRect r(0, 0, 1, n); ::MapDialogRect(h, &r); return r.bottom; }
};

static CString LS(UINT id)
{
    CString s;
    if (id) s.LoadString(id);
    return s;
}

// Load a localized format string and format it with one string arg.
static CString LSf(UINT id, LPCTSTR a) { CString s; s.Format(LS(id), a); return s; }

static int CALLBACK PgFontEnumProc(const LOGFONT*, const TEXTMETRIC*, DWORD, LPARAM lp) { *(BOOL*)lp = TRUE; return 0; }
static void PgMakeGlyphFont(CFont& f, int pt = 9)
{
	HDC hdc = ::GetDC(NULL);
	int px = -MulDiv(pt, ::GetDeviceCaps(hdc, LOGPIXELSY), 72);
	LOGFONT lf; ZeroMemory(&lf, sizeof(lf));
	lf.lfHeight = px; lf.lfCharSet = DEFAULT_CHARSET;
	lstrcpy(lf.lfFaceName, _T("Segoe Fluent Icons"));
	BOOL found = FALSE;
	LOGFONT probe; ZeroMemory(&probe, sizeof(probe)); probe.lfCharSet = DEFAULT_CHARSET;
	lstrcpy(probe.lfFaceName, _T("Segoe Fluent Icons"));
	::EnumFontFamiliesEx(hdc, &probe, PgFontEnumProc, (LPARAM)&found, 0);
	if (!found) lstrcpy(lf.lfFaceName, _T("Segoe MDL2 Assets"));
	::ReleaseDC(NULL, hdc);
	f.CreateFontIndirect(&lf);
}
static void PgMakeGlyphBtn(CButton& btn, CWnd* parent, CFont& gf, int id, const wchar_t* glyph, CPoint pt, int w, int h, DWORD exStyle = 0)
{
	{ HWND old = btn.Detach(); if (old) ::DestroyWindow(old); }
	HWND hh = ::CreateWindowExW(exStyle, L"BUTTON", glyph, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, pt.x, pt.y, w, h, parent->GetSafeHwnd(), (HMENU)(INT_PTR)id, AfxGetInstanceHandle(), NULL);
	if (hh) { btn.Attach(hh); ::SendMessageW(hh, WM_SETFONT, (WPARAM)gf.GetSafeHandle(), TRUE); }
}

static void PgHeaderRule(CWnd* parent, CStatic& line, CStatic& lbl, CFont* font, int rightPx, BOOL visible)
{
	CString s; lbl.GetWindowText(s);
	CClientDC dc(parent);
	CFont* of = dc.SelectObject(font);
	CSize sz = dc.GetTextExtent(s);
	dc.SelectObject(of);
	CRect lr; lbl.GetWindowRect(&lr); parent->ScreenToClient(&lr);
	int x1 = lr.left + sz.cx + 6;
	int yc = lr.top + lr.Height() / 2;
	if (line.GetSafeHwnd()) line.DestroyWindow();
	DWORD st = WS_CHILD | SS_ETCHEDHORZ; if (visible) st |= WS_VISIBLE;
	line.Create(_T(""), st, CRect(x1, yc, rightPx, yc + 2), parent);
}

static LRESULT CALLBACK PgReadoutProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref)
{
	if (msg == WM_NCDESTROY) { ::RemoveWindowSubclass(h, PgReadoutProc, id); return ::DefSubclassProc(h, msg, w, l); }
	if (msg == WM_SIZE)
	{
		LRESULT r = ::DefSubclassProc(h, msg, w, l);
		RECT rc; ::GetClientRect(h, &rc);
		RECT fr; fr.left = 7; fr.top = 4; fr.right = rc.right - 5; fr.bottom = rc.bottom;
		::SendMessage(h, EM_SETRECTNP, 0, (LPARAM)&fr);
		return r;
	}
	if (msg == WM_PAINT)
	{
		LRESULT r = ::DefSubclassProc(h, msg, w, l);
		RECT rc; ::GetClientRect(h, &rc);
		HDC dc = ::GetDC(h);
		HBRUSH bbr = ::CreateSolidBrush(RGB(207, 224, 243));
		::FrameRect(dc, &rc, bbr);
		::DeleteObject(bbr);
		::ReleaseDC(h, dc);
		return r;
	}
	return ::DefSubclassProc(h, msg, w, l);
}

static CStatic* AddText(CWnd* pg, CObArray& all, CFont* font, DlgMap& M,
                        const CString& text, int x, int y, int w, int h, DWORD style = SS_LEFT)
{
    CStatic* p = new CStatic();
    CPoint pt = M.at(x, y);
    p->Create(text, WS_CHILD | WS_VISIBLE | style, CRect(pt.x, pt.y, pt.x + M.w(w), pt.y + M.ht(h)), pg);
    p->SetFont(font);
    all.Add(p);
    return p;
}

static CButton* AddGroup(CWnd* pg, CObArray& all, CFont* font, DlgMap& M,
                         UINT ids, int x, int y, int w, int h)
{
    CButton* p = new CButton();
    CPoint pt = M.at(x, y);
    p->Create(LS(ids), WS_CHILD | WS_VISIBLE | BS_GROUPBOX, CRect(pt.x, pt.y, pt.x + M.w(w), pt.y + M.ht(h)), pg, (UINT)IDC_STATIC);
    p->SetFont(font);
    all.Add(p);
    return p;
}

static void MoveWnd(CWnd* c, DlgMap& M, int x, int y, int w, int h)
{
    if (!c || !c->GetSafeHwnd()) return;
    CPoint pt = M.at(x, y);
    c->MoveWindow(pt.x, pt.y, M.w(w), M.ht(h));
}

static void ShowIds(CWnd* pg, const UINT* ids, int n, BOOL show)
{
    for (int i = 0; i < n; i++)
    {
        CWnd* c = pg->GetDlgItem(ids[i]);
        if (c) c->ShowWindow(show ? SW_SHOW : SW_HIDE);
    }
}

// A labelled-field row: localized label at the left column, numeric input at
// the field column.
static void PlaceLF(CStatic* lbl, CWnd* field, DlgMap& M, int cy)
{
    if (lbl) { CPoint p = M.at(LBL_X, cy + 2); lbl->MoveWindow(p.x, p.y, M.w(84), M.ht(9)); lbl->ShowWindow(SW_SHOW); }
    if (field) { CPoint p = M.at(FLD_X, cy); field->MoveWindow(p.x, p.y, M.w(FLD_W), M.ht(12)); field->ShowWindow(SW_SHOW); }
}

// A full-width checkbox row.
static void PlaceChk(CWnd* chk, DlgMap& M, int cy)
{
    if (!chk || !chk->GetSafeHwnd()) return;
    CPoint p = M.at(LBL_X, cy); chk->MoveWindow(p.x, p.y, M.w(CHK_W), M.ht(10)); chk->ShowWindow(SW_SHOW);
}

static void PlaceGroup(CButton* g, DlgMap& M, int top, int h, int rightPx)
{
	if (!g || !g->GetSafeHwnd()) return;
	CPoint tp = M.at(GRP_X, top);
	g->MoveWindow(tp.x, tp.y, rightPx - tp.x, M.ht(h));
	g->ShowWindow(SW_SHOW);
}

// Pattern-output dropdown order <-> stored DISPLAY_* mode.
static const int kComboToMode[9] = { DISPLAY_GDI, DISPLAY_GDI_nBG, DISPLAY_GDI_Hide, DISPLAY_madVR, DISPLAY_ccast, DISPLAY_rPI, DISPLAY_DVDO, DISPLAY_MURIDEO, DISPLAY_SIXG };

} // namespace

int CGDIGenePropPage::ComboToMode(int sel)
{
    if (sel < 0 || sel > 8) return DISPLAY_GDI;
    return kComboToMode[sel];
}

int CGDIGenePropPage::ModeToCombo(int mode)
{
    for (int i = 0; i < 9; i++) if (kComboToMode[i] == mode) return i;
    return 0;
}

/////////////////////////////////////////////////////////////////////////////
// CGDIGenePropPage message handlers

BOOL CGDIGenePropPage::OnInitDialog()
{
	CPropertyPageWithHelp::OnInitDialog();
	// The page object lives as long as the generator, its window only while the sheet is open: the
	// Murideo idle-black evidence (see OnOK) belongs to this opening of the page alone.
	m_muriReadoutOk = FALSE;
	m_muriReadoutModel = -1;
	m_muriPatternShown = FALSE;
	BuildRuntimeLayout();
	Relayout();
	return TRUE;
}

void CGDIGenePropPage::BuildRuntimeLayout()
{
	// Page object is reused across opens: drop any controls from a prior open.
	for (int i = 0; i < m_dynAll.GetSize(); i++)
	{
		CWnd* c = (CWnd*)m_dynAll.GetAt(i);
		if (c) { if (c->GetSafeHwnd()) c->DestroyWindow(); delete c; }
	}
	m_dynAll.RemoveAll();
	m_grpDisplay = m_grpMadvr = m_grpCast = m_grpPgen = m_grpSignal = m_grpPattern = m_grpBlanking = m_grpDvdo = m_grpMuri = NULL;
	m_lblOutput = m_lblScreen = m_lblSize = m_lblApl = m_lblIntensity = NULL;
	m_lblXoff = m_lblYoff = m_lblCastDev = m_lblRange = m_lblOffset = NULL;
	m_lblDvdoPatCat = m_lblDvdoPat = NULL;
	m_lblMuriPatGrp = m_lblMuriPat = NULL;

	DlgMap M; M.h = GetSafeHwnd();
	CFont* font = GetFont();

	// Hide the template decoration (group boxes + labels carry IDC_STATIC).
	for (CWnd* c = GetWindow(GW_CHILD); c != NULL; c = c->GetWindow(GW_HWNDNEXT))
	{
		int id = c->GetDlgCtrlID();
		if (id <= 0 || id == 0xffff) c->ShowWindow(SW_HIDE);
	}
	// Hide the old display-mode radios and the dead "Test Overlay" button.
	static const UINT hideIds[] = { IDC_RADIO1, IDC_RADIO3, IDC_RADIO4, IDC_RADIO5, IDC_RADIO6, IDC_RADIO8, IDC_OVERLAY };
	ShowIds(this, hideIds, sizeof(hideIds) / sizeof(hideIds[0]), FALSE);

	// Relabel the reused template controls with localized strings.
	GetDlgItem(IDC_USEPIC)->SetWindowText(LS(IDS_GEN_USE_IMAGE_BG));
	GetDlgItem(IDC_ENBL_HDR)->SetWindowText(LS(IDS_GEN_HDR10));
	GetDlgItem(IDC_DISP_TRIP2)->SetWindowText(LS(IDS_GEN_BYPASS_VLUT));
	GetDlgItem(IDC_DISP_TRIP)->SetWindowText(LS(IDS_GEN_LOG_TRIPLETS));
	GetDlgItem(IDC_DISP_TRIP3)->SetWindowText(LS(IDS_GEN_USER_PATTERN));
	GetDlgItem(IDC_MADVR_3D)->SetWindowText(LS(IDS_GEN_DISABLE_3DLUT));
	GetDlgItem(IDC_MADVR_3D2)->SetWindowText(LS(IDS_GEN_DISABLE_VLUT));
	GetDlgItem(IDC_MADVR_OSD)->SetWindowText(LS(IDS_GEN_OSD));
	GetDlgItem(IDC_MADVR_HDR)->SetWindowText(LS(IDS_GEN_HDR_PASS));
	GetDlgItem(IDC_RGBLEVEL_RADIO1)->SetWindowText("0 - 255");
	GetDlgItem(IDC_RGBLEVEL_RADIO2)->SetWindowText("16 - 235");

	// Pattern-output dropdown (created at runtime, like the References combo).
	m_lblOutput = AddText(this, m_dynAll, font, M, LS(IDS_GEN_OUTPUT), LBL_X, 9, 60, 9);
	if (m_outputCombo.GetSafeHwnd()) m_outputCombo.DestroyWindow();
	{
		CPoint cpt = M.at(68, 7);
		m_outputCombo.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
			CRect(cpt.x, cpt.y, cpt.x + M.w(115), cpt.y + M.ht(120)), this, IDC_GEN_OUTPUT_COMBO);
		m_outputCombo.SetFont(font);
		m_outputCombo.AddString(LS(IDS_GEN_OUT_FULLSCREEN));
		m_outputCombo.AddString(LS(IDS_GEN_OUT_OVERLAY));
		m_outputCombo.AddString(LS(IDS_GEN_OUT_FLOATING));
		m_outputCombo.AddString(LS(IDS_GEN_OUT_MADVR));
		m_outputCombo.AddString(LS(IDS_GEN_OUT_CAST));
		m_outputCombo.AddString(LS(IDS_GEN_OUT_PGEN));
		m_outputCombo.AddString(_T("DVDO AVLab TPG"));
		m_outputCombo.AddString(CString(CGDIGenerator_MuriModelNameOf(0)));
		m_outputCombo.AddString(CString(CGDIGenerator_MuriModelNameOf(1)) + LS(IDS_DEVICE_UNVERIFIED));	// never run on hardware
	}
	m_outputCombo.SetCurSel(ModeToCombo(m_nDisplayMode));

	if (m_blankCheck.GetSafeHwnd()) m_blankCheck.DestroyWindow();
	{
		CPoint bpt = M.at(LBL_X, 0);
		m_blankCheck.Create(LS(IDS_GEN_BLANK_SCREEN), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
			CRect(bpt.x, bpt.y, bpt.x + M.w(CHK_W), bpt.y + M.ht(10)), this, IDC_BLANKING_CHECK);
		m_blankCheck.SetFont(font);
	}
	m_blankCheck.SetCheck(m_doScreenBlanking ? BST_CHECKED : BST_UNCHECKED);
	if (m_pgenReadout.GetSafeHwnd()) m_pgenReadout.DestroyWindow();
	{
		CPoint rpt = M.at(LBL_X, 40);
		m_pgenReadout.Create(WS_CHILD | ES_MULTILINE | ES_READONLY | WS_TABSTOP, CRect(rpt.x, rpt.y, rpt.x + M.w(166), rpt.y + M.ht(80)), this, IDC_PGEN_READOUT);
		m_pgenReadout.SetFont(font);
		{ int pgtab = 80; m_pgenReadout.SendMessage(EM_SETTABSTOPS, 1, (LPARAM)&pgtab); }
		m_pgenReadout.SetWindowText(LS(IDS_GEN_PGEN_INFO_PLACEHOLDER));
		::SetWindowSubclass(m_pgenReadout.GetSafeHwnd(), PgReadoutProc, 1, 0);
	}
	if (m_pgenDvNote.GetSafeHwnd()) m_pgenDvNote.DestroyWindow();
	m_pgenDvNote.Create(LS(IDS_PGEN_DV_RANGE_NOTE), WS_CHILD | SS_LEFT | SS_NOPREFIX, CRect(0, 0, M.w(166), M.ht(24)), this);
	m_pgenDvNote.SetFont(font);
	if (m_pgenSettingsBtn.GetSafeHwnd()) m_pgenSettingsBtn.DestroyWindow();
	{
		CPoint spt = M.at(LBL_X, 130);
		m_pgenSettingsBtn.Create(LS(IDS_GEN_PGEN_SETTINGS), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(spt.x, spt.y, spt.x + M.w(106), spt.y + M.ht(14)), this, IDC_PGEN_SETTINGS_BTN);
		m_pgenSettingsBtn.SetFont(font);
	if (m_tenBitCheck.GetSafeHwnd()) m_tenBitCheck.DestroyWindow();
	m_tenBitCheck.Create(LS(IDS_GEN_10BIT_PGEN), WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, CRect(0, 0, M.w(140), M.ht(10)), this, IDC_PGEN_10BIT_CHECK);
	m_tenBitCheck.SetFont(font);
	m_tenBitCheck.SetCheck(m_b10bitPGen ? BST_CHECKED : BST_UNCHECKED);
	if (m_tenBitMadvrCheck.GetSafeHwnd()) m_tenBitMadvrCheck.DestroyWindow();
	m_tenBitMadvrCheck.Create(LS(IDS_GEN_10BIT_PGEN), WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, CRect(0, 0, M.w(140), M.ht(10)), this, IDC_MADVR_10BIT_CHECK);
	m_tenBitMadvrCheck.SetFont(font);
	m_tenBitMadvrCheck.SetCheck(m_b10bitMadvr ? BST_CHECKED : BST_UNCHECKED);
	if (m_tenBitMuriCheck.GetSafeHwnd()) m_tenBitMuriCheck.DestroyWindow();
	m_tenBitMuriCheck.Create(LS(IDS_GEN_10BIT_PGEN), WS_CHILD | WS_TABSTOP | BS_AUTOCHECKBOX, CRect(0, 0, M.w(140), M.ht(10)), this, IDC_MURI_10BIT_CHECK);
	m_tenBitMuriCheck.SetFont(font);
	m_tenBitMuriCheck.SetCheck(m_b10bitMuri ? BST_CHECKED : BST_UNCHECKED);
	}
	{
		CPoint rfp = M.at(LBL_X, 130);
		if (!m_glyphFont.GetSafeHandle()) PgMakeGlyphFont(m_glyphFont);
		PgMakeGlyphBtn(m_pgenRefreshBtn, this, m_glyphFont, IDC_PGEN_REFRESH_BTN, L"\xE72C", rfp, M.w(18), M.ht(14));
		if (!m_pageTip.GetSafeHwnd()) { m_pageTip.Create(this); m_pageTip.Activate(TRUE); }
		m_pageTip.AddTool(&m_pgenRefreshBtn, LS(IDS_PGEN_REFRESH));
	}
	m_lblOffset = AddText(this, m_dynAll, font, M, LS(IDS_GEN_OFFSET), LBL_X, 0, 28, 9);

	// Group frames + row labels. Real positions are assigned in Relayout().
	m_grpDisplay = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_DISPLAY, GRP_X, 26, GRP_W, 90);
	m_grpMadvr   = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_MADVR,   GRP_X, 26, GRP_W, 70);
	m_grpCast    = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_CAST,    GRP_X, 26, GRP_W, 28);
	m_grpPgen    = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_PGEN,    GRP_X, 26, GRP_W, 56);
	m_grpSignal  = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_SIGNAL,  GRP_X, 26, GRP_W, 56);
	m_grpPattern = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_PATTERN, GRP_X, 26, GRP_W, 56);
	m_grpBlanking = AddGroup(this, m_dynAll, font, M, IDS_GEN_GRP_BLANKING, GRP_X, 26, GRP_W, 31);

	// DVDO AVLab TPG config group + controls (positioned/shown in Relayout when
	// that output mode is selected). The combos persist across layout rebuilds;
	// the group frame and labels are recreated with the rest of m_dynAll.
	m_grpDvdo = new CButton();
	{ CPoint gp = M.at(GRP_X, 26); m_grpDvdo->Create(_T("DVDO AVLab TPG"), WS_CHILD | WS_VISIBLE | BS_GROUPBOX, CRect(gp.x, gp.y, gp.x + M.w(GRP_W), gp.y + M.ht(80)), this, (UINT)IDC_STATIC); m_grpDvdo->SetFont(font); m_dynAll.Add(m_grpDvdo); }
	m_lblDvdoPatCat = AddText(this, m_dynAll, font, M, LS(IDS_GEN_PATTERN_GROUP), LBL_X, 0, 60, 9);
	m_lblDvdoPat    = AddText(this, m_dynAll, font, M, LS(IDS_GEN_PATTERN),       LBL_X, 0, 60, 9);
	if (!m_dvdoPatCatCombo.GetSafeHwnd()) { m_dvdoPatCatCombo.Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(0,0,M.w(120),M.ht(140)), this, IDC_DVDO_PATCAT_COMBO); m_dvdoPatCatCombo.SetFont(font);
		for (int i = 0; i < CGDIGenerator_DvdoCatCount(); ++i) m_dvdoPatCatCombo.AddString(CString(CGDIGenerator_DvdoCatName(i))); }
	if (!m_dvdoPatCombo.GetSafeHwnd())    { m_dvdoPatCombo.Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(0,0,M.w(120),M.ht(200)), this, IDC_DVDO_PAT_COMBO); m_dvdoPatCombo.SetFont(font); }
	if (!m_dvdoShowBtn.GetSafeHwnd())    { m_dvdoShowBtn.Create(LS(IDS_GEN_SHOW_PATTERN), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(64),M.ht(14)), this, IDC_DVDO_SHOW_BTN); m_dvdoShowBtn.SetFont(font); }
	if (!m_dvdoOffBtn.GetSafeHwnd())     { m_dvdoOffBtn.Create(LS(IDS_GEN_PATTERNS_OFF), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(60),M.ht(14)), this, IDC_DVDO_OFF_BTN); m_dvdoOffBtn.SetFont(font); }
	if (!m_dvdoStatus.GetSafeHwnd())     { m_dvdoStatus.Create(_T(""), WS_CHILD | SS_LEFT | SS_NOPREFIX, CRect(0,0,M.w(150),M.ht(18)), this, IDC_DVDO_STATUS); m_dvdoStatus.SetFont(font); }
	if (!m_dvdoReadout.GetSafeHwnd())    { m_dvdoReadout.Create(WS_CHILD | ES_MULTILINE | ES_READONLY | WS_TABSTOP | WS_VSCROLL | ES_AUTOVSCROLL, CRect(0,0,M.w(166),M.ht(72)), this, IDC_DVDO_READOUT); m_dvdoReadout.SetFont(font); }
	if (!m_dvdoRefreshBtn.GetSafeHwnd()) { m_dvdoRefreshBtn.Create(LS(IDS_GEN_REFRESH), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(44),M.ht(14)), this, IDC_DVDO_REFRESH_BTN); m_dvdoRefreshBtn.SetFont(font); }
	if (!m_dvdoSettingsBtn.GetSafeHwnd()) { m_dvdoSettingsBtn.Create(LS(IDS_GEN_DVDO_SETTINGS_BTN), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(96),M.ht(14)), this, IDC_DVDO_SETTINGS_BTN); m_dvdoSettingsBtn.SetFont(font); }
	{
		// Restore the pattern pickers from the saved pattern code (default: first group).
		int ci = 0, pi = 0;
		CGDIGenerator_DvdoFindPattern(GetConfig()->GetProfileInt("GDIGenerator","DvdoPatternCode",0), ci, pi);
		m_dvdoPatCatCombo.SetCurSel(ci);
		PopulateDvdoPatternCombo(ci);
		m_dvdoPatCombo.SetCurSel(pi);
	}

	// --- Murideo Seven-G config panel (programmatic, mirrors the DVDO panel) ---
	m_grpMuri = new CButton();
	{ CPoint gp = M.at(GRP_X, 26); m_grpMuri->Create(_T("Murideo SEVEN-G"), WS_CHILD | WS_VISIBLE | BS_GROUPBOX, CRect(gp.x, gp.y, gp.x + M.w(GRP_W), gp.y + M.ht(80)), this, (UINT)IDC_STATIC); m_grpMuri->SetFont(font); m_dynAll.Add(m_grpMuri); }
	m_lblMuriPatGrp    = AddText(this, m_dynAll, font, M, LS(IDS_GEN_PATTERN_GROUP),  LBL_X, 0, 60, 9);
	m_lblMuriPat       = AddText(this, m_dynAll, font, M, LS(IDS_GEN_PATTERN),        LBL_X, 0, 60, 9);
	if (!m_muriReadout.GetSafeHwnd())      { m_muriReadout.Create(WS_CHILD | ES_MULTILINE | ES_READONLY | WS_TABSTOP | WS_VSCROLL | ES_AUTOVSCROLL, CRect(0,0,M.w(166),M.ht(88)), this, IDC_MURI_READOUT); m_muriReadout.SetFont(font); }
	if (!m_muriRefreshBtn.GetSafeHwnd())   { m_muriRefreshBtn.Create(LS(IDS_GEN_REFRESH), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(44),M.ht(14)), this, IDC_MURI_REFRESH_BTN); m_muriRefreshBtn.SetFont(font); }
	if (!m_muriSettingsBtn.GetSafeHwnd())  { m_muriSettingsBtn.Create(LS(IDS_GEN_MURI_SETTINGS_BTN), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(100),M.ht(14)), this, IDC_MURI_SETTINGS_BTN); m_muriSettingsBtn.SetFont(font); }
	if (!m_muriEdidBtn.GetSafeHwnd())       { m_muriEdidBtn.Create(LS(IDS_GEN_MURI_EDID_BTN), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(70),M.ht(14)), this, IDC_MURI_EDID_BTN); m_muriEdidBtn.SetFont(font); }
	if (!m_sixgSurveyBtn.GetSafeHwnd()) { m_sixgSurveyBtn.Create(LS(IDS_GEN_SIXG_SURVEY_BTN), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(90),M.ht(14)), this, IDC_SIXG_SURVEY_BTN); m_sixgSurveyBtn.SetFont(font); }
	if (!m_muriPatGrpCombo.GetSafeHwnd())  { m_muriPatGrpCombo.Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(0,0,M.w(90),M.ht(120)), this, IDC_MURI_PGRP_COMBO); m_muriPatGrpCombo.SetFont(font);
		for (int i = 0; i < CGDIGenerator_MuriPatGroups(); ++i) m_muriPatGrpCombo.AddString(CString(CGDIGenerator_MuriPatGroupName(i))); }
	if (!m_muriPatCombo.GetSafeHwnd())     { m_muriPatCombo.Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(0,0,M.w(120),M.ht(200)), this, IDC_MURI_PAT_COMBO); m_muriPatCombo.SetFont(font); }
	if (!m_muriShowBtn.GetSafeHwnd())      { m_muriShowBtn.Create(LS(IDS_GEN_SHOW_PATTERN), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(64),M.ht(14)), this, IDC_MURI_SHOW_BTN); m_muriShowBtn.SetFont(font); }
	if (!m_muriOffBtn.GetSafeHwnd())       { m_muriOffBtn.Create(LS(IDS_GEN_PATTERNS_OFF), WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON, CRect(0,0,M.w(60),M.ht(14)), this, IDC_MURI_OFF_BTN); m_muriOffBtn.SetFont(font); }
	if (!m_muriStatus.GetSafeHwnd())       { m_muriStatus.Create(_T(""), WS_CHILD | SS_LEFT | SS_NOPREFIX, CRect(0,0,M.w(150),M.ht(18)), this, IDC_MURI_STATUS); m_muriStatus.SetFont(font); }
	{
		int gi = 0, ii = 0;
		if (CGDIGenerator_MuriFindPat(GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriPatternId"),-1), GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriPatternBer"),0), gi, ii)) { m_muriPatGrpCombo.SetCurSel(gi); PopulateMuriPatCombo(gi); m_muriPatCombo.SetCurSel(ii); }
		else { m_muriPatGrpCombo.SetCurSel(0); PopulateMuriPatCombo(0); }
	}
	m_muriPickerModel = CGDIGenerator_MuriModel();

	m_lblScreen    = AddText(this, m_dynAll, font, M, LS(IDS_GEN_TARGET_SCREEN), LBL_X, 0, 62, 9);
	m_lblSize      = AddText(this, m_dynAll, font, M, LS(IDS_GEN_PATTERN_SIZE),  LBL_X, 0, 84, 9);
	m_lblApl       = AddText(this, m_dynAll, font, M, LS(IDS_GEN_APL),           LBL_X, 0, 84, 9);
	m_lblIntensity = AddText(this, m_dynAll, font, M, LS(IDS_GEN_INTENSITY),     LBL_X, 0, 84, 9);
	m_lblXoff      = AddText(this, m_dynAll, font, M, _T("X (px)"),       LBL_X, 0, 84, 9);
	m_lblYoff      = AddText(this, m_dynAll, font, M, _T("Y (px)"),       LBL_X, 0, 84, 9);
	m_lblCastDev   = AddText(this, m_dynAll, font, M, LS(IDS_GEN_CAST_DEVICE),   LBL_X, 0, 28, 9);
	m_lblRange     = AddText(this, m_dynAll, font, M, LS(IDS_GEN_RGB_RANGE),     LBL_X, 0, 42, 9);
}

void CGDIGenePropPage::Relayout()
{
	if (!m_grpDisplay) return;   // not built yet

	int sel = m_outputCombo.GetSafeHwnd() ? m_outputCombo.GetCurSel() : ModeToCombo(m_nDisplayMode);
	if (sel < 0) sel = 0;
	int mode = ComboToMode(sel);

	BOOL isGDI     = (mode == DISPLAY_GDI);
	BOOL isDesktop = (mode == DISPLAY_GDI || mode == DISPLAY_GDI_nBG || mode == DISPLAY_GDI_Hide);
	BOOL isMadvr   = (mode == DISPLAY_madVR);
	BOOL isCast    = (mode == DISPLAY_ccast);
	BOOL isPgen    = (mode == DISPLAY_rPI);
	BOOL isDvdo    = (mode == DISPLAY_DVDO);
	BOOL isMuri    = (mode == DISPLAY_MURIDEO || mode == DISPLAY_SIXG);	// one panel serves both models
	// The 0-255 / 16-235 radios are HCFR's ENCODING choice - which triplet values it computes -
	// and every generator uses it (PiPercentToCode / ConvertPercentToBYTE / GetColorRef). It is
	// independent of the range the DEVICE is set to, which each generator's own settings dialog
	// owns, exactly as PGenerator has always worked. The DVDO and Murideo used to hide these and
	// let their dialogs drive the global flag instead, which made "HCFR full, device limited"
	// unreachable - the combination you need when a display flips to computer mode on full range.
	BOOL hasSignal = (isDesktop || isPgen || isDvdo || isMuri);

	DlgMap M; M.h = GetSafeHwnd();

	CRect cr; GetClientRect(&cr);
	int grpRightPx = cr.right - M.w(GRP_X);
	if (m_outputCombo.GetSafeHwnd()) { CPoint ocp = M.at(72, 7); m_outputCombo.MoveWindow(ocp.x, ocp.y, grpRightPx - M.w(4) - ocp.x, M.ht(120)); }

	// Hide every managed control; the relevant ones are re-shown below.
	static const UINT fieldIds[] = {
		IDC_MONITOR_COMBO, IDC_PATTERNSIZE_EDIT, IDC_BGSTIM_EDIT, IDC_INTENSITY_EDIT,
		IDC_USEPIC, IDC_RGBLEVEL_RADIO1, IDC_RGBLEVEL_RADIO2, IDC_ENBL_HDR,
		IDC_DISP_TRIP2, IDC_DISP_TRIP, IDC_MADVR_3D, IDC_MADVR_3D2, IDC_MADVR_HDR,
		IDC_MADVR_OSD, IDC_CCAST_COMBO, IDC_XOFFSET_EDIT, IDC_YOFFSET_EDIT, IDC_DISP_TRIP3 };
	ShowIds(this, fieldIds, sizeof(fieldIds) / sizeof(fieldIds[0]), FALSE);
	CWnd* groups[] = { m_grpDisplay, m_grpMadvr, m_grpCast, m_grpPgen, m_grpSignal, m_grpPattern, m_grpBlanking, m_grpDvdo, m_grpMuri };
	for (int i = 0; i < (int)(sizeof(groups)/sizeof(groups[0])); i++) if (groups[i]) groups[i]->ShowWindow(SW_HIDE);
	if (m_pgenReadout.GetSafeHwnd()) m_pgenReadout.ShowWindow(SW_HIDE);
	if (m_pgenDvNote.GetSafeHwnd()) m_pgenDvNote.ShowWindow(SW_HIDE);
	if (m_pgenSettingsBtn.GetSafeHwnd()) m_pgenSettingsBtn.ShowWindow(SW_HIDE);
	if (m_tenBitCheck.GetSafeHwnd()) m_tenBitCheck.ShowWindow(SW_HIDE);
	if (m_tenBitMadvrCheck.GetSafeHwnd()) m_tenBitMadvrCheck.ShowWindow(SW_HIDE);
	if (m_tenBitMuriCheck.GetSafeHwnd()) m_tenBitMuriCheck.ShowWindow(SW_HIDE);
	if (m_pgenRefreshBtn.GetSafeHwnd()) m_pgenRefreshBtn.ShowWindow(SW_HIDE);
	{ CWnd* dv[] = { &m_dvdoStatus, &m_dvdoPatCatCombo, &m_dvdoPatCombo, &m_dvdoShowBtn, &m_dvdoOffBtn, &m_dvdoReadout, &m_dvdoRefreshBtn, &m_dvdoSettingsBtn };
	  for (int i = 0; i < (int)(sizeof(dv)/sizeof(dv[0])); i++) if (dv[i]->GetSafeHwnd()) dv[i]->ShowWindow(SW_HIDE); }
	{ CWnd* mu[] = { &m_muriPatGrpCombo, &m_muriPatCombo, &m_muriShowBtn, &m_muriOffBtn, &m_muriStatus,
	                 &m_muriReadout, &m_muriRefreshBtn, &m_muriSettingsBtn, &m_muriEdidBtn, &m_sixgSurveyBtn };
	  for (int i = 0; i < (int)(sizeof(mu)/sizeof(mu[0])); i++) if (mu[i]->GetSafeHwnd()) mu[i]->ShowWindow(SW_HIDE); }
	CWnd* labels[] = { m_lblScreen, m_lblSize, m_lblApl, m_lblIntensity, m_lblXoff, m_lblYoff, m_lblCastDev, m_lblRange, m_lblOffset,
	                   m_lblDvdoPatCat, m_lblDvdoPat,
	                   m_lblMuriPatGrp, m_lblMuriPat };
	for (int i = 0; i < (int)(sizeof(labels)/sizeof(labels[0])); i++) if (labels[i]) labels[i]->ShowWindow(SW_HIDE);

	int y = 26;

	// Display (desktop output only): which screen, plus the GDI-fullscreen image
	// background. madVR/Cast/PGenerator pick their own surface, so no monitor here.
	if (isDesktop)
	{
		int top = y, cy = top + TOP_INSET;
		MoveWnd(m_lblScreen, M, LBL_X, cy + 2, 60, 9); m_lblScreen->ShowWindow(SW_SHOW);
		{ CPoint mcp = M.at(72, cy); GetDlgItem(IDC_MONITOR_COMBO)->MoveWindow(mcp.x, mcp.y, grpRightPx - M.w(4) - mcp.x, M.ht(90)); GetDlgItem(IDC_MONITOR_COMBO)->ShowWindow(SW_SHOW); }
		cy += ROW_F;
		if (isGDI) { PlaceChk(GetDlgItem(IDC_USEPIC), M, cy); cy += ROW_C; }
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpDisplay, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}
	if (isCast)
	{
		int top = y, cy = top + TOP_INSET;
		MoveWnd(m_lblCastDev, M, LBL_X, cy + 2, 60, 9); m_lblCastDev->ShowWindow(SW_SHOW);
		{ CPoint ccp = M.at(72, cy); GetDlgItem(IDC_CCAST_COMBO)->MoveWindow(ccp.x, ccp.y, grpRightPx - M.w(4) - ccp.x, M.ht(90)); GetDlgItem(IDC_CCAST_COMBO)->ShowWindow(SW_SHOW); }
		cy += ROW_F;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpCast, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
		PopulateCast();
	}
	if (isPgen)
	{
		int top = y, cy = top + TOP_INSET;
		int innerLeftPx = M.at(LBL_X, cy).x;
		int innerW = grpRightPx - M.w(7) - innerLeftPx;
		{ CPoint rp = M.at(LBL_X, cy); m_pgenReadout.MoveWindow(rp.x, rp.y, innerW, M.ht(87)); m_pgenReadout.ShowWindow(SW_SHOW); }	// ten rows: nine, and the DoVi mode row under Dolby Vision
		cy += 91;
		// Dolby Vision only (with the readout's DoVi mode row): the guidance on HCFR's pattern
		// range, as many lines as it wraps to at this width (three in every language at the
		// page's 166 dlu; the template's height reserves three). The rows below move down.
		if (m_pgenReadoutDovi && m_pgenDvNote.GetSafeHwnd())
		{
			CString t; m_pgenDvNote.GetWindowText(t);
			CClientDC dc(&m_pgenDvNote);
			CFont* of = dc.SelectObject(m_pgenDvNote.GetFont());
			TEXTMETRIC tm; dc.GetTextMetrics(&tm);
			CRect tr(0, 0, innerW, 0);
			dc.DrawText(t, tr, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
			dc.SelectObject(of);
			int lines = (tm.tmHeight > 0) ? (tr.Height() + tm.tmHeight - 1) / tm.tmHeight : 3;
			if (lines < 1) lines = 1;
			CPoint np = M.at(LBL_X, cy);
			m_pgenDvNote.MoveWindow(np.x, np.y, innerW, M.ht(8 * lines));	// one line = 8 dlu (the font's height)
			m_pgenDvNote.ShowWindow(SW_SHOW);
			cy += 8 * lines + 4;
		}
		{ CPoint bp = M.at(LBL_X, cy); m_pgenSettingsBtn.MoveWindow(bp.x, bp.y, M.w(106), M.ht(14)); m_pgenSettingsBtn.ShowWindow(SW_SHOW); }
			{ CPoint rfp = M.at(LBL_X + 110, cy); m_pgenRefreshBtn.MoveWindow(rfp.x, rfp.y, M.w(18), M.ht(14)); m_pgenRefreshBtn.ShowWindow(SW_SHOW); }
		cy += 18;
		if (m_lblOffset) { CPoint p = M.at(LBL_X, cy + 2); m_lblOffset->MoveWindow(p.x, p.y, M.w(28), M.ht(9)); m_lblOffset->ShowWindow(SW_SHOW); }
		if (m_lblXoff) { CPoint p = M.at(40, cy + 2); m_lblXoff->MoveWindow(p.x, p.y, M.w(24), M.ht(9)); m_lblXoff->ShowWindow(SW_SHOW); }
		{ CWnd* xo = GetDlgItem(IDC_XOFFSET_EDIT); if (xo) { CPoint p = M.at(64, cy); xo->MoveWindow(p.x, p.y, M.w(28), M.ht(12)); xo->ShowWindow(SW_SHOW); } }
		if (m_lblYoff) { CPoint p = M.at(100, cy + 2); m_lblYoff->MoveWindow(p.x, p.y, M.w(24), M.ht(9)); m_lblYoff->ShowWindow(SW_SHOW); }
		{ CWnd* yo = GetDlgItem(IDC_YOFFSET_EDIT); if (yo) { CPoint p = M.at(124, cy); yo->MoveWindow(p.x, p.y, M.w(28), M.ht(12)); yo->ShowWindow(SW_SHOW); } }
		cy += ROW_F;
		PlaceChk(GetDlgItem(IDC_DISP_TRIP3), M, cy); cy += ROW_C;
		PlaceChk(&m_tenBitCheck, M, cy); m_tenBitCheck.ShowWindow(SW_SHOW); cy += ROW_C;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpPgen, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}
	if (isDvdo)
	{
		int top = y, cy = top + TOP_INSET;
		// Live status readout (Murideo-style) with "DVDO settings..." + Refresh beneath. All
		// output controls (COM / resolution / format / range) live in the settings popup.
		{ CPoint rp = M.at(LBL_X, cy); int rw = grpRightPx - M.w(4) - rp.x; m_dvdoReadout.MoveWindow(rp.x, rp.y, rw, M.ht(80)); m_dvdoReadout.ShowWindow(SW_SHOW); }
		cy += 84;
		{ CPoint p = M.at(LBL_X, cy); m_dvdoSettingsBtn.MoveWindow(p.x, p.y, M.w(96), M.ht(14)); m_dvdoSettingsBtn.ShowWindow(SW_SHOW); }
		{ CPoint p = M.at(LBL_X, cy); m_dvdoRefreshBtn.MoveWindow(grpRightPx - M.w(4) - M.w(44), p.y, M.w(44), M.ht(14)); m_dvdoRefreshBtn.ShowWindow(SW_SHOW); }
		cy += ROW_F + 4;
		// Built-in test-pattern picker: group -> pattern, plus Show / Off.
		MoveWnd(m_lblDvdoPatCat, M, LBL_X, cy + 2, 60, 9); m_lblDvdoPatCat->ShowWindow(SW_SHOW);
		{ CPoint p = M.at(72, cy); m_dvdoPatCatCombo.MoveWindow(p.x, p.y, M.w(120), M.ht(140)); m_dvdoPatCatCombo.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		MoveWnd(m_lblDvdoPat, M, LBL_X, cy + 2, 60, 9); m_lblDvdoPat->ShowWindow(SW_SHOW);
		{ CPoint p = M.at(72, cy); m_dvdoPatCombo.MoveWindow(p.x, p.y, M.w(120), M.ht(200)); m_dvdoPatCombo.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		{ CPoint p = M.at(72, cy); m_dvdoShowBtn.MoveWindow(p.x, p.y, M.w(64), M.ht(14)); m_dvdoShowBtn.ShowWindow(SW_SHOW); }
		{ CPoint p = M.at(72 + 68, cy); m_dvdoOffBtn.MoveWindow(p.x, p.y, M.w(60), M.ht(14)); m_dvdoOffBtn.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		// Two lines: failure texts run past one line at this width. The group frame grows with cy.
		{ CPoint p = M.at(LBL_X, cy + 1); m_dvdoStatus.MoveWindow(p.x, p.y, grpRightPx - M.w(4) - p.x, M.ht(18)); m_dvdoStatus.ShowWindow(SW_SHOW); }
		cy += ROW_F + 9;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpDvdo, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}
	if (isMuri)
	{
		// Selecting the model switches the tables, the config keys and the transport; the
		// pattern picker is rebuilt from that model's own catalog when it changes.
		int model = (mode == DISPLAY_SIXG) ? 1 : 0;
		CGDIGenerator_MuriSetModel(model);
		if (m_grpMuri) m_grpMuri->SetWindowText(CString(CGDIGenerator_MuriModelName()));
		if (model != m_muriPickerModel && m_muriPatGrpCombo.GetSafeHwnd())
		{
			m_muriPickerModel = model;
			m_muriPatGrpCombo.ResetContent();
			for (int i = 0; i < CGDIGenerator_MuriPatGroups(); ++i) m_muriPatGrpCombo.AddString(CString(CGDIGenerator_MuriPatGroupName(i)));
			int gi = 0, ii = 0;
			if (CGDIGenerator_MuriFindPat(GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriPatternId"),-1), GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriPatternBer"),0), gi, ii))
			{ m_muriPatGrpCombo.SetCurSel(gi); PopulateMuriPatCombo(gi); m_muriPatCombo.SetCurSel(ii); }
			else { m_muriPatGrpCombo.SetCurSel(0); PopulateMuriPatCombo(0); }
			if (m_muriReadout.GetSafeHwnd()) m_muriReadout.SetWindowText(_T(""));
			if (m_muriStatus.GetSafeHwnd()) m_muriStatus.SetWindowText(_T(""));
		}
		int top = y, cy = top + TOP_INSET;
		// Live status readout (PGenerator-style), with Refresh + Settings... beneath.
		// 70 dlu holds the readout's eight 8-dlu lines (it scrolls past that). It was 86: the 16
		// returned here, and the 4 below, pay for the status row at the bottom of this group,
		// which otherwise pushed the Blanking frame past the 340-dlu page (338 now; DVDO 337).
		// The SEVEN-G's readout is 56 dlu (seven lines, it scrolls past that): the 14 pay for
		// its "Use 10-bit levels" row under the EDID button (Blanking frame at 339).
		const int muriReadoutH = (model == 0) ? 56 : 70;
		{ CPoint rp = M.at(LBL_X, cy); int rw = grpRightPx - M.w(4) - rp.x; m_muriReadout.MoveWindow(rp.x, rp.y, rw, M.ht(muriReadoutH)); m_muriReadout.ShowWindow(SW_SHOW); }
		cy += muriReadoutH + 4;
		{ CPoint p = M.at(LBL_X, cy); m_muriSettingsBtn.MoveWindow(p.x, p.y, M.w(100), M.ht(14)); m_muriSettingsBtn.ShowWindow(SW_SHOW); }
		{ CPoint p = M.at(LBL_X, cy); m_muriRefreshBtn.MoveWindow(grpRightPx - M.w(4) - M.w(44), p.y, M.w(44), M.ht(14)); m_muriRefreshBtn.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		{ CPoint p = M.at(LBL_X, cy); m_muriEdidBtn.MoveWindow(p.x, p.y, M.w(80), M.ht(14)); m_muriEdidBtn.ShowWindow(SW_SHOW); }
		if (model == 1) { CPoint p = M.at(LBL_X + 86, cy); m_sixgSurveyBtn.MoveWindow(p.x, p.y, M.w(90), M.ht(14)); m_sixgSurveyBtn.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		// SEVEN-G pattern levels (the SIX-G is always 8-bit, so it has no box).
		// It was created before the panel's other controls; tab to it right after the EDID button.
		if (model == 0)
		{
			PlaceChk(&m_tenBitMuriCheck, M, cy);
			if (m_muriEdidBtn.GetSafeHwnd()) m_tenBitMuriCheck.SetWindowPos(&m_muriEdidBtn, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
			SyncMuri10bitCheck();
			cy += ROW_C;
		}
		// Pattern picker: group -> pattern -> Show.
		MoveWnd(m_lblMuriPatGrp, M, LBL_X, cy + 2, 60, 9); m_lblMuriPatGrp->ShowWindow(SW_SHOW);
		{ CPoint p = M.at(72, cy); m_muriPatGrpCombo.MoveWindow(p.x, p.y, M.w(90), M.ht(120)); m_muriPatGrpCombo.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		MoveWnd(m_lblMuriPat, M, LBL_X, cy + 2, 60, 9); m_lblMuriPat->ShowWindow(SW_SHOW);
		{ CPoint p = M.at(72, cy); m_muriPatCombo.MoveWindow(p.x, p.y, grpRightPx - M.w(4) - M.at(72,0).x, M.ht(200)); m_muriPatCombo.ShowWindow(SW_SHOW); }
		cy += ROW_F;
		{ CPoint p = M.at(72, cy); m_muriShowBtn.MoveWindow(p.x, p.y, M.w(64), M.ht(14)); m_muriShowBtn.ShowWindow(SW_SHOW); }
		{ CPoint p = M.at(72 + 68, cy); m_muriOffBtn.MoveWindow(p.x, p.y, M.w(60), M.ht(14)); m_muriOffBtn.ShowWindow(SW_SHOW); }	// as on the DVDO panel
		cy += ROW_F;
		// Own full-width, two-line row, as on the DVDO panel: beside Show it had ~39 dlu, and
		// "Showing: <name>" lost the name. The group frame grows with cy.
		{ CPoint p = M.at(LBL_X, cy + 1); m_muriStatus.MoveWindow(p.x, p.y, grpRightPx - M.w(4) - p.x, M.ht(18)); m_muriStatus.ShowWindow(SW_SHOW); }
		cy += ROW_F + 9;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpMuri, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}
	if (isMadvr)
	{
		int top = y, cy = top + TOP_INSET;
		PlaceChk(GetDlgItem(IDC_MADVR_3D),  M, cy); cy += ROW_C;
		PlaceChk(GetDlgItem(IDC_MADVR_3D2), M, cy); cy += ROW_C;
		PlaceChk(GetDlgItem(IDC_MADVR_OSD), M, cy); cy += ROW_C;
		PlaceChk(GetDlgItem(IDC_MADVR_HDR), M, cy); cy += ROW_C;
		PlaceChk(&m_tenBitMadvrCheck, M, cy); m_tenBitMadvrCheck.ShowWindow(SW_SHOW); cy += ROW_C;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpMadvr, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}
	// Pattern geometry/level feeds EVERY backend: GDI paints size/APL directly;
	// madVR via madVR_SetPatternConfig; Cast/PGenerator via the APL window math;
	// intensity is applied centrally (DisplayRGBColor) before dispatch.
	{
		int top = y, cy = top + TOP_INSET;
		PlaceLF(m_lblSize,      GetDlgItem(IDC_PATTERNSIZE_EDIT), M, cy); cy += ROW_F;
		PlaceLF(m_lblApl,       GetDlgItem(IDC_BGSTIM_EDIT),      M, cy); cy += ROW_F;
		PlaceLF(m_lblIntensity, GetDlgItem(IDC_INTENSITY_EDIT),   M, cy); cy += ROW_F;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpPattern, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}
	if (hasSignal)
	{
		int top = y, cy = top + TOP_INSET;
		MoveWnd(m_lblRange, M, LBL_X, cy + 1, 50, 9); m_lblRange->ShowWindow(SW_SHOW);
		MoveWnd(GetDlgItem(IDC_RGBLEVEL_RADIO1), M, 64, cy, 40, 10); GetDlgItem(IDC_RGBLEVEL_RADIO1)->ShowWindow(SW_SHOW);
		MoveWnd(GetDlgItem(IDC_RGBLEVEL_RADIO2), M, 108, cy, 48, 10); GetDlgItem(IDC_RGBLEVEL_RADIO2)->ShowWindow(SW_SHOW);
		cy += ROW_C;
		// HDR10 and the GPU video-LUT bypass act on the local desktop output only.
		if (isDesktop)
		{
			PlaceChk(GetDlgItem(IDC_ENBL_HDR), M, cy); cy += ROW_C;
			PlaceChk(GetDlgItem(IDC_DISP_TRIP2), M, cy); cy += ROW_C;
		}
		// "Display Triplets" draws the RGB values on the pattern itself - a desktop/PGenerator
		// feature. It lived here because only those two modes reached this block; widening it to
		// the DVDO and Murideo for the range radios dragged this in with it.
		if (isDesktop || isPgen) { PlaceChk(GetDlgItem(IDC_DISP_TRIP), M, cy); cy += ROW_C; }
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpSignal, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}

	{
		int top = y, cy = top + TOP_INSET;
		MoveWnd(&m_blankCheck, M, LBL_X, cy, CHK_W, 10); m_blankCheck.ShowWindow(SW_SHOW);
		cy += ROW_C;
		int fb = cy + BOT_PAD;
		PlaceGroup(m_grpBlanking, M, top, fb - top, grpRightPx);
		y = fb + GRP_GAP;
	}

	// --- enable/state rules (preserve the original behavior) ---
	CheckRadioButton(IDC_RGBLEVEL_RADIO1, IDC_RGBLEVEL_RADIO2, IDC_RGBLEVEL_RADIO1 + (m_b16_235 ? 1 : 0));

	// Window Intensity is not applied under PQ, HLG or Dolby Vision (8, 9):
	// CGDIGenerator::DisplayRGBColor sends the requested stimulus there.
	const int eotfForIntensity = GetConfig()->m_GammaOffsetType;
	BOOL intensityOn = !(eotfForIntensity == 5 || eotfForIntensity == 7 || eotfForIntensity == 8 || eotfForIntensity == 9);
	CWnd* pInt = GetDlgItem(IDC_INTENSITY_EDIT);
	if (pInt) pInt->EnableWindow(intensityOn);

	CWnd* pTrip = GetDlgItem(IDC_DISP_TRIP);
	if (pTrip)
	{
		BOOL userPat = (isPgen && IsDlgButtonChecked(IDC_DISP_TRIP3));
		BOOL tenBit = (isPgen && m_tenBitCheck.GetSafeHwnd() && m_tenBitCheck.GetCheck() == BST_CHECKED);
		pTrip->EnableWindow(!userPat && !tenBit);
	}
}

void CGDIGenePropPage::PopulateCast()
{
	m_cCastComboCtrl.ResetContent();
	m_GCast.RefreshList();
	unsigned int ccastIp = GetConfig()->GetProfileInt("GDIGenerator", "CCastIp", 0);
	int sel = -1, comboIdx = 0;
	for (int i = 0; i < m_GCast.getCount(); i++)
	{
		if (m_GCast[i]->typ == cctyp_Audio)
			continue;   // audio Cast devices (speakers) can't show patterns
		// Show the address too: two devices can share a friendly name (two "Basement
		// Shield"s), and the address is the key the selection is saved under.
		unsigned int ip = m_GCast.getCcastIpAddress(m_GCast[i]);
		CString label;
		label.Format("%s (%s)", m_GCast[i]->name, m_GCast[i]->ip);
		int idx = m_cCastComboCtrl.AddString(label);
		m_cCastComboCtrl.SetItemData(idx, ip);
		if (ccastIp && sel < 0 && ip == ccastIp)
			sel = idx;
		comboIdx++;
	}
	m_castHasDevice = (comboIdx > 0);
	if (m_castHasDevice)
		m_cCastComboCtrl.SetCurSel(sel >= 0 ? sel : 0);
	else
	{
		m_cCastComboCtrl.AddString(LS(IDS_GEN_NO_CAST));
		m_cCastComboCtrl.SetCurSel(0);
	}
	m_cCastComboCtrl.EnableWindow(m_castHasDevice);
}

void CGDIGenePropPage::OnSelchangeOutput()
{
	int s = m_outputCombo.GetCurSel();
	if (s < 0) return;
	m_nDisplayMode = ComboToMode(s);
	if (m_nDisplayMode == DISPLAY_ccast)
		m_b16_235 = FALSE;
	m_muriReadoutOk = FALSE;	// another output (or model): the last readout was not of it
	Relayout();
	if (m_nDisplayMode == DISPLAY_rPI)
		QueryPGenerator();
}

void CGDIGenePropPage::OnUserPatternClick()
{
	Relayout();
}

// The SEVEN-G's "Use 10-bit levels" box. Until the SEVEN-G is independent of its output
// depth (PatternLevels::SevenGLevelsIndependentOfOutput) it is disabled and shows that
// depth (MuriBitDepth == 1), the value RefreshUse10bitLevels keeps stored; afterwards
// it is enabled and holds the user's own value.
void CGDIGenePropPage::SyncMuri10bitCheck()
{
	if (!m_tenBitMuriCheck.GetSafeHwnd()) return;
	const bool independent = PatternLevels::SevenGLevelsIndependentOfOutput();
	if (!independent)
		m_tenBitMuriCheck.SetCheck(PatternLevels::SevenGOutputIs10(GetConfig()->GetProfileInt("GDIGenerator","MuriBitDepth",0)) ? BST_CHECKED : BST_UNCHECKED);
	m_tenBitMuriCheck.EnableWindow(independent ? TRUE : FALSE);
}

void CGDIGenePropPage::On10bitClick()
{
	// 10-bit patterns force the direct RECTANGLE10bit command, which has no
	// triplet overlay (the daemon template renderer is 8-bit), so grey out
	// Show-RGB-triplets while 10-bit is on.
	Relayout();
}

struct PgenQueryResult { CStringArray vals; CString err; BOOL ok; };

static UINT AFX_CDECL PgenQueryThread(LPVOID p)
{
	CGDIGenePropPage* pg = (CGDIGenePropPage*)p;
	CGDIGenerator* gen = pg->m_pGenerator;
	HWND hwnd = pg->GetSafeHwnd();
	bool settle = (pg->m_pgenQuerySettle != FALSE); pg->m_pgenQuerySettle = FALSE;
	PgenQueryResult* r = new PgenQueryResult;
	if (settle) Sleep(1200);		// the daemon is restarting after a successful Apply
	r->ok = gen ? gen->QueryPGeneratorInfo(r->vals, r->err) : FALSE;
	if (settle && !r->ok)			// one retry through the restart window before giving up
	{ Sleep(1500); r->ok = gen ? gen->QueryPGeneratorInfo(r->vals, r->err) : FALSE; }
	if (!(hwnd && IsWindow(hwnd) && ::PostMessage(hwnd, WM_PGEN_QUERY_DONE, 0, (LPARAM)r)))
		delete r;
	return 0;
}

void CGDIGenePropPage::QueryPGenerator(bool settle)
{
	if (!m_pgenReadout.GetSafeHwnd()) return;
	if (m_pgenQuerying) return;
	m_pgenQuerying = TRUE;
	m_pgenQuerySettle = settle;		// armed only once we actually start the worker, so an
									// early-return above can't leak it into the next query
	if (m_pgenSettingsBtn.GetSafeHwnd()) m_pgenSettingsBtn.EnableWindow(FALSE);
	if (GetDlgItem(IDC_XOFFSET_EDIT)) GetDlgItem(IDC_XOFFSET_EDIT)->EnableWindow(FALSE);
	if (GetDlgItem(IDC_YOFFSET_EDIT)) GetDlgItem(IDC_YOFFSET_EDIT)->EnableWindow(FALSE);
	if (GetDlgItem(IDC_DISP_TRIP3)) GetDlgItem(IDC_DISP_TRIP3)->EnableWindow(FALSE);
	CString q; q.LoadString(IDS_PGEN_ST_QUERYING); m_pgenReadout.SetWindowText(q);
	AfxBeginThread(PgenQueryThread, this);
}

LRESULT CGDIGenePropPage::OnPgenQueryDone(WPARAM, LPARAM lp)
{
	PgenQueryResult* r = (PgenQueryResult*)lp;
	m_pgenQuerying = FALSE;
	m_pgenLastOk = r->ok;
	// The settings dialog opens without a device too: the PGenerator address is set there, so
	// an address that does not answer can be corrected (it then opens without reading one).
	if (m_pgenSettingsBtn.GetSafeHwnd()) m_pgenSettingsBtn.EnableWindow(TRUE);
	if (GetDlgItem(IDC_XOFFSET_EDIT)) GetDlgItem(IDC_XOFFSET_EDIT)->EnableWindow(r->ok);
	if (GetDlgItem(IDC_YOFFSET_EDIT)) GetDlgItem(IDC_YOFFSET_EDIT)->EnableWindow(r->ok);
	if (GetDlgItem(IDC_DISP_TRIP3)) GetDlgItem(IDC_DISP_TRIP3)->EnableWindow(r->ok);
	if (!r->ok)
	{
		ShowPgenDisconnected();
		// With an address set, the readout says which address did not answer.
		if (!CGenerator::PGenFixedAddress().IsEmpty() && !r->err.IsEmpty() && m_pgenReadout.GetSafeHwnd())
		{
			CString e = r->err;
			e.Replace(_T("\n"), _T("\r\n"));
			m_pgenReadout.SetWindowText(e);
		}
		delete r;
		return 0;
	}
	static const UINT lblIds[9] = {
		IDS_PGEN_RO_NAME, IDS_PGEN_RO_IP, IDS_PGEN_RO_VERSION, IDS_PGEN_RO_DYNRANGE,
		IDS_PGEN_RO_RESOLUTION, IDS_PGEN_RO_BITDEPTH, IDS_PGEN_RO_COLORSPACE, IDS_PGEN_RO_COLORFORMAT, IDS_PGEN_RO_SIGRANGE };
	CString out;
	for (int i = 0; i < 9 && i < r->vals.GetSize(); i++)
	{
		CString lbl; lbl.LoadString(lblIds[i]); out += lbl;
		out += _T("\t");
		// The Signal range row (lblIds[8]) of a device that reports its own range as Limited
		// (vals[10] not empty; Generator.cpp) says what to do about it.
		if (i == 8 && r->vals.GetSize() > 10 && !r->vals[10].IsEmpty())
		{
			CString lim; lim.LoadString(IDS_PGEN_LIMITED_ROW);
			out += lim;
		}
		else
			out += r->vals[i];
		if (i < 8) out += _T("\r\n");
		// The DoVi mode row, directly under Dynamic range (lblIds[3]), only while
		// the generator is in Dolby Vision (vals[9] not empty; Generator.cpp).
		if (i == 3 && r->vals.GetSize() > 9 && !r->vals[9].IsEmpty())
		{
			CString dl; dl.LoadString(IDS_PGEN_DOVI_MODE);
			out += dl; out += _T("\t"); out += r->vals[9]; out += _T("\r\n");
		}
	}
	if (m_pgenReadout.GetSafeHwnd()) m_pgenReadout.SetWindowText(out);
	SetPgenReadoutDovi((r->vals.GetSize() > 9 && !r->vals[9].IsEmpty()) ? TRUE : FALSE);
	delete r;
	return 0;
}

BEGIN_MESSAGE_MAP(CPGenSettingsDlg, CDialog)
	ON_BN_CLICKED(IDC_PGEN_ADDR_REFRESH_BTN, OnAddrRefresh)
	ON_EN_CHANGE(IDC_PGEN_ADDR_EDIT, OnAddrChange)
	ON_CBN_SELCHANGE(IDC_PGEN_FORMAT_COMBO, OnFormatChanged)
	ON_CBN_SELCHANGE(IDC_PGEN_DYNRANGE_COMBO, OnDynRangeChanged)
	ON_BN_CLICKED(IDC_PGEN_REBOOT_BTN, OnReboot)
	ON_BN_CLICKED(IDC_PGEN_RESTART_BTN, OnRestartSw)
	ON_BN_CLICKED(IDC_PGEN_SHUTDOWN_BTN, OnShutdown)
	ON_WM_DESTROY()
END_MESSAGE_MAP()

CPGenSettingsDlg::CPGenSettingsDlg(CWnd* pParent) : CDialog(CPGenSettingsDlg::IDD, pParent)
{
	m_pGenerator = NULL;
	m_action = 0;
	m_applied = FALSE;
	m_busy = FALSE;
	m_startConnected = FALSE;
	m_addrCommitted = FALSE;
	m_devOk = FALSE;
}

static const TCHAR* const kPgCF[] = { _T("RGB"), _T("YCbCr 4:4:4"), _T("YCbCr 4:2:2") };
static const int kPgCFv[] = { 0, 1, 2 };
static const TCHAR* const kPgQR[] = { _T("Full"), _T("Limited") };
static const int kPgQRv[] = { 2, 1 };
static const TCHAR* const kPgBD[] = { _T("8-bit"), _T("10-bit") };
static const int kPgBDv[] = { 8, 10 };
static const TCHAR* const kPgCM[] = { _T("Default"), _T("BT.709 (YCC)"), _T("BT.2020 (RGB)") };
static const int kPgCMv[] = { 0, 2, 9 };
static const TCHAR* const kPgDR[] = { _T("SDR"), _T("HDR"), _T("Dolby Vision") };
static const TCHAR* const kPgEO[] = { _T("SDR (gamma)"), _T("HDR (gamma)"), _T("ST.2084 / PQ"), _T("HLG") };
static const int kPgEOv[] = { 0, 1, 2, 3 };
static const TCHAR* const kPgPR[] = { _T("Rec.709"), _T("Rec.2020"), _T("P3 / D65"), _T("DCI-P3"), _T("P3 / D60") };
static const int kPgPRv[] = { 0, 1, 2, 3, 4 };
static const TCHAR* const* const kAviItems[5] = { 0, kPgCF, kPgQR, kPgBD, kPgCM };
static const int* const kAviVals[5] = { 0, kPgCFv, kPgQRv, kPgBDv, kPgCMv };
static const int kAviCnt[5] = { 0, 3, 2, 2, 3 };
static const UINT kAviLblId[5] = { IDS_PGEN_RO_RESOLUTION, IDS_PGEN_RO_COLORFORMAT, IDS_PGEN_RO_SIGRANGE, IDS_PGEN_RO_BITDEPTH, IDS_PGEN_RO_COLORSPACE };
// The address block heads the dialog (dlu): the label across the dialog, the field with its
// Refresh, and a two-line status line. The generator's settings start below it.
static const int kPgAddrTop = 47;
// What the dialog shows for a generator it has not read.
static void PgDefaultSettings(PGenSettings& st)
{
	st.valid = FALSE;
	st.colorFormat = st.quantRange = st.bitDepth = st.colorimetry = 0;
	st.isHdr = st.isLLDovi = st.isStdDovi = st.eotf = st.primaries = 0;
	st.signalDovi = -1;
	st.doviMode = 1;
	st.maxLuma = 1000; st.minLuma = 5; st.maxCll = 1000; st.maxFall = 400;
}

BOOL CPGenSettingsDlg::OnInitDialog()
{
	CDialog::OnInitDialog();
	SetWindowText(LS(IDS_PGEN_DLG_TITLE));
	DlgMap M; M.h = GetSafeHwnd();
	CFont* font = GetParent() ? GetParent()->GetFont() : GetFont();

	const int LX = 8, LW = 82, CX = 94, CW = 98;
	const int FULLW = 200, PITCH = 14, Y0 = 20 + kPgAddrTop;

	if (!m_glyphFont.GetSafeHandle()) PgMakeGlyphFont(m_glyphFont);

	// The PGenerator address (blank = automatic, by discovery), created in code as the Murideo
	// dialog creates its IP field: the label across the dialog (one line in all five languages
	// at this width), the field in the settings' control column with Refresh beside it, and
	// the status line Refresh and Apply write to (two lines, as the Murideo dialog's).
	{ CPoint p = M.at(LX, 5); m_addrLbl.Create(LS(IDS_PGEN_ADDR_LABEL), WS_CHILD | WS_VISIBLE | SS_NOPREFIX, CRect(p.x, p.y, p.x + M.w(FULLW - 8 - LX), p.y + M.ht(9)), this); m_addrLbl.SetFont(font); }
	{ CPoint p = M.at(CX, 16); m_addrEdit.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, CRect(p.x, p.y, p.x + M.w(CW - 22), p.y + M.ht(12)), this, IDC_PGEN_ADDR_EDIT); m_addrEdit.SetFont(font); m_addrEdit.SetLimitText(64); }
	PgMakeGlyphBtn(m_addrRefreshBtn, this, m_glyphFont, IDC_PGEN_ADDR_REFRESH_BTN, L"\xE72C", M.at(CX + CW - 18, 15), M.w(18), M.ht(14));
	{ CPoint p = M.at(LX, 31); m_addrStatus.Create(_T(""), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, CRect(p.x, p.y, p.x + M.w(FULLW - 8 - LX), p.y + M.ht(18)), this); m_addrStatus.SetFont(font); }

	{ CPoint p = M.at(LX, 5 + kPgAddrTop); m_hdrAvi.Create(LS(IDS_PGEN_HDR_AVI), WS_CHILD | WS_VISIBLE, CRect(p.x, p.y, p.x + M.w(FULLW - LX), p.y + M.ht(9)), this); m_hdrAvi.SetFont(font); }
	PgHeaderRule(this, m_hdrAviLine, m_hdrAvi, font, M.at(FULLW - 8, 0).x, TRUE);

	{
		int y = Y0;
		CPoint lp = M.at(LX, y + 2); m_aviL[5].Create(LS(IDS_PGEN_DYNRANGE), WS_CHILD | WS_VISIBLE, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_aviL[5].SetFont(font);
		CPoint cp = M.at(CX, y); m_avi[5].Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(80)), this, IDC_PGEN_AVI_BASE + 5); m_avi[5].SetFont(font);
		for (int j = 0; j < 3; j++) m_avi[5].AddString(kPgDR[j]);
	}
	{
		int y = Y0 + PITCH;
		CPoint lp = M.at(LX, y + 2); m_aviL[0].Create(LS(IDS_PGEN_RO_RESOLUTION), WS_CHILD | WS_VISIBLE, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_aviL[0].SetFont(font);
		CPoint cp = M.at(CX, y); m_avi[0].Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(160)), this, IDC_PGEN_AVI_BASE + 0); m_avi[0].SetFont(font);
	}
	for (int i = 1; i <= 4; i++)
	{
		int y = Y0 + (i + 1) * PITCH;
		CPoint lp = M.at(LX, y + 2); m_aviL[i].Create(LS(kAviLblId[i]), WS_CHILD | WS_VISIBLE, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_aviL[i].SetFont(font);
		CPoint cp = M.at(CX, y); m_avi[i].Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(120)), this, IDC_PGEN_AVI_BASE + i); m_avi[i].SetFont(font);
		for (int j = 0; j < kAviCnt[i]; j++) m_avi[i].AddString(kAviItems[i][j]);
	}
	{
		int y = Y0 + 6 * PITCH;
		CPoint lp = M.at(LX, y + 2); m_doviLbl.Create(LS(IDS_PGEN_DOVI_MODE), WS_CHILD, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_doviLbl.SetFont(font);
		CPoint cp = M.at(CX, y); m_doviCombo.Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(80)), this, IDC_PGEN_DOVI_COMBO); m_doviCombo.SetFont(font);
		m_doviCombo.AddString(_T("Verify / Absolute"));
		m_doviCombo.AddString(_T("Calibrate / Relative"));
		m_doviCombo.AddString(_T("Perceptual"));
	}
	{ CPoint p = M.at(LX, Y0 + 6 * PITCH + 3); m_hdrDrm.Create(LS(IDS_PGEN_HDR_DRM), WS_CHILD, CRect(p.x, p.y, p.x + M.w(FULLW - LX), p.y + M.ht(9)), this); m_hdrDrm.SetFont(font); }
	PgHeaderRule(this, m_hdrDrmLine, m_hdrDrm, font, M.at(FULLW - 8, 0).x, FALSE);
	{
		int y = Y0 + 7 * PITCH + 2; CPoint lp = M.at(LX, y + 2); m_drmL[0].Create(_T("EOTF"), WS_CHILD, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_drmL[0].SetFont(font);
		CPoint cp = M.at(CX, y); m_drm[0].Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(90)), this, IDC_PGEN_DRM_BASE + 0); m_drm[0].SetFont(font);
		for (int j = 0; j < 4; j++) m_drm[0].AddString(kPgEO[j]);
	}
	{
		int y = Y0 + 8 * PITCH + 2; CPoint lp = M.at(LX, y + 2); m_drmL[1].Create(LS(IDS_PGEN_PRIMARIES), WS_CHILD, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_drmL[1].SetFont(font);
		CPoint cp = M.at(CX, y); m_drm[1].Create(WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(90)), this, IDC_PGEN_DRM_BASE + 1); m_drm[1].SetFont(font);
		for (int j = 0; j < 5; j++) m_drm[1].AddString(kPgPR[j]);
	}
	{
		static const TCHAR* const edLbl[4] = { _T("Max MDL (nits)"), _T("Min MDL (nits)"), _T("MaxCLL (nits)"), _T("MaxFALL (nits)") };
		for (int i = 0; i < 4; i++)
		{
			int y = Y0 + (i + 9) * PITCH + 2;
			CPoint lp = M.at(LX, y + 2); m_edL[i].Create(edLbl[i], WS_CHILD, CRect(lp.x, lp.y, lp.x + M.w(LW), lp.y + M.ht(9)), this); m_edL[i].SetFont(font);
			CPoint cp = M.at(CX, y); m_ed[i].Create(WS_CHILD | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, CRect(cp.x, cp.y, cp.x + M.w(CW), cp.y + M.ht(12)), this, IDC_PGEN_EDIT_BASE + i); m_ed[i].SetFont(font);
		}
	}
	if (!m_glyphFontBig.GetSafeHandle()) PgMakeGlyphFont(m_glyphFontBig, 9);
	PgMakeGlyphBtn(m_rebootBtn, this, m_glyphFontBig, IDC_PGEN_REBOOT_BTN, L"\xE777", M.at(LX, Y0), M.w(18), M.ht(14));
	PgMakeGlyphBtn(m_restartBtn, this, m_glyphFont, IDC_PGEN_RESTART_BTN, L"\xE895", M.at(LX, Y0), M.w(18), M.ht(14));
	PgMakeGlyphBtn(m_shutdownBtn, this, m_glyphFont, IDC_PGEN_SHUTDOWN_BTN, L"\xE7E8", M.at(LX, Y0), M.w(18), M.ht(14));
	if (GetDlgItem(IDOK)) { GetDlgItem(IDOK)->SetFont(font); GetDlgItem(IDOK)->SetWindowText(LS(IDS_PGEN_APPLY)); }
	if (GetDlgItem(IDCANCEL)) { GetDlgItem(IDCANCEL)->SetFont(font); GetDlgItem(IDCANCEL)->SetWindowText(LS(IDS_PGEN_CLOSE)); }
	m_tip.Create(this);
	m_tip.AddTool(&m_rebootBtn, LS(IDS_PGEN_REBOOT));
	m_tip.AddTool(&m_restartBtn, LS(IDS_PGEN_RESTART_SW));
	m_tip.AddTool(&m_shutdownBtn, LS(IDS_PGEN_SHUTDOWN));
	m_tip.AddTool(&m_addrRefreshBtn, LS(IDS_PGEN_REFRESH));
	m_tip.Activate(TRUE);

	// The stored address, and what a generator not yet read shows. The settings are read from
	// the device at the stored address when the generator page last reached one; otherwise the
	// dialog opens at once, with the settings off until Refresh or Apply reaches a device.
	{
		PGenSettings st; PgDefaultSettings(st);
		CStringArray none;
		LoadDeviceState(none, -1, st);
	}
	m_readAddr = CGenerator::PGenFixedAddress();
	m_addrEdit.SetWindowText(m_readAddr);
	if (!(m_startConnected && ReadFrom(m_readAddr, false)) && m_addrStatus.GetWindowTextLength() == 0)
		m_addrStatus.SetWindowText(LS(IDS_PGEN_ST_NOTCONN));

	UpdateDynRangeState();
	return TRUE;
}

// The values a read generator shows, and the baselines Apply compares them with (the *Init
// members: Apply sends what was changed from these).
void CPGenSettingsDlg::LoadDeviceState(const CStringArray& modeLabels, int curMode, const PGenSettings& st)
{
	{
		// DV needs both flags; a generator left with IS_STD_DOVI alone (what the previous
		// HCFR build sent) is on SDR/HDR, and showing it so lets the user select DV and have
		// the batch go out.
		// A generator that states its signal mode (Rampecho) is taken at its word: its flags
		// name the transport and are never both set (PGenProtocol::DoviStateFromStatus).
		const bool dvNow = (st.signalDovi >= 0) ? (st.signalDovi == 1) : (st.isLLDovi && st.isStdDovi);
		int sel = dvNow ? 2 : (st.isHdr ? 1 : 0);
		m_avi[5].SetCurSel(sel);
		// Half-set flags with no stated signal mode: no choice equals the generator's state, so
		// any Apply sends the full dynamic-range batch and clears or sets all four DV keys together.
		m_aviInit[5] = (st.signalDovi < 0 && st.isLLDovi != st.isStdDovi) ? -1 : sel;
	}
	{
		m_avi[0].ResetContent();
		for (int j = 0; j < modeLabels.GetSize(); j++) m_avi[0].AddString(modeLabels[j]);
		int sel = 0; for (int j = 0; j < m_resIds.GetSize(); j++) if (m_resIds[j] == curMode) { sel = j; break; }
		m_avi[0].SetCurSel(sel); m_aviInit[0] = sel;
	}
	int aviVal[5] = { 0, st.colorFormat, st.quantRange, st.bitDepth, st.colorimetry };
	for (int i = 1; i <= 4; i++)
	{
		int sel = 0; for (int j = 0; j < kAviCnt[i]; j++) if (kAviVals[i][j] == aviVal[i]) { sel = j; break; }
		m_avi[i].SetCurSel(sel); m_aviInit[i] = sel;
	}
	{
		// doviMode -1 = the generator gave no value: shown as Verify, as before Perceptual
		int sel = PGenProtocol::DoviModeToComboIndex(st.doviMode);
		m_doviCombo.SetCurSel(sel); m_doviInit = sel;
	}
	{
		int sel = 0; for (int j = 0; j < 4; j++) if (kPgEOv[j] == st.eotf) { sel = j; break; }
		m_drm[0].SetCurSel(sel); m_drmInit[0] = sel;
	}
	{
		int sel = 0; for (int j = 0; j < 5; j++) if (kPgPRv[j] == st.primaries) { sel = j; break; }
		m_drm[1].SetCurSel(sel); m_drmInit[1] = sel;
	}
	{
		CString edTxt[4];
		edTxt[0].Format(_T("%d"), st.maxLuma);
		edTxt[1].Format(_T("%.4f"), st.minLuma / 10000.0);
		edTxt[2].Format(_T("%d"), st.maxCll);
		edTxt[3].Format(_T("%d"), st.maxFall);
		for (int i = 0; i < 4; i++) { m_ed[i].SetWindowText(edTxt[i]); m_edInit[i] = edTxt[i]; }
	}
}

// Read the generator at addr ("" = discovery): which device answers (name, address, version,
// on the status line) and its settings. The address is tried while it is read
// (CGenerator::PGenTryAddress), so the readout, Apply and the reboot/restart/shutdown buttons go
// to the device shown; it is stored only by Apply. A set address that does not answer on port
// 85 within 3 s fails at once (Generator.cpp, PgGetConn). Not reached, the address is not kept,
// as CMuriSettingsDlg's Detect/Test forgets an unreached one (CGDIGenerator_MuriTestConnection):
// the target goes back to the device the settings shown were read from, else to the stored
// address, and the settings shown stay as they are.
BOOL CPGenSettingsDlg::ReadFrom(const CString& addr, bool fresh)
{
	if (!m_pGenerator) return FALSE;
	CGenerator::PGenTryAddress(addr);
	if (fresh) CGenerator::InvalidatePGenCache();
	m_addrStatus.SetWindowText(LS(IDS_GEN_CONNECTING));
	m_addrStatus.UpdateWindow();
	CStringArray vals, labels;
	CArray<int,int> ids;
	CString err;
	PGenSettings st; PgDefaultSettings(st);
	int cur = -1;
	BOOL ok;
	{
		CWaitCursor wait;
		ok = m_pGenerator->QueryPGeneratorInfo(vals, err);
		if (ok) { cur = m_pGenerator->QueryPGeneratorModes(labels, ids, st); ok = st.valid; }
	}
	if (!ok)
	{
		if (m_devOk && addr != m_readAddr) CGenerator::PGenTryAddress(m_readAddr);
		else { m_devOk = FALSE; CGenerator::PGenEndTry(); }
		if (!addr.IsEmpty()) m_addrStatus.SetWindowText(LSf(IDS_GEN_NO_RESPONSE_FROM, addr));
		else m_addrStatus.SetWindowText(err.IsEmpty() ? LS(IDS_PGEN_ST_NOTFOUND) : err);
		UpdateDeviceEnable();
		return FALSE;
	}
	m_resIds.Copy(ids);
	LoadDeviceState(labels, cur, st);
	m_readAddr = addr;
	m_devOk = TRUE;
	CString s;
	s.Format(_T("%s: %s\r\n%s: %s    %s: %s"), (LPCTSTR)LS(IDS_PGEN_RO_NAME), (LPCTSTR)vals[0],
		(LPCTSTR)LS(IDS_PGEN_RO_IP), (LPCTSTR)vals[1], (LPCTSTR)LS(IDS_PGEN_RO_VERSION), (LPCTSTR)vals[2]);
	m_addrStatus.SetWindowText(s);
	UpdateDeviceEnable();
	return TRUE;
}

// The address typed, without leading zeros ("" = automatic): a PGenProtocol::AddressKind.
int CPGenSettingsDlg::TypedAddress(CString& addr)
{
	CString t; m_addrEdit.GetWindowText(t);
	char a[16];
	int k = PGenProtocol::AddressFromText((LPCSTR)t, a, sizeof(a));
	addr = a;
	return k;
}

// The settings shown belong to the address typed: they were read from a device at it.
BOOL CPGenSettingsDlg::DevLive()
{
	if (!m_devOk || !m_addrEdit.GetSafeHwnd()) return FALSE;
	CString a;
	return (TypedAddress(a) != PGenProtocol::ADDR_INVALID && a == m_readAddr) ? TRUE : FALSE;
}

// Not an address: said on the status line, as the Murideo dialog says it, and nothing is tried.
void CPGenSettingsDlg::ShowBadAddress()
{
	CString t; m_addrEdit.GetWindowText(t); t.Trim();
	m_addrStatus.SetWindowText(LSf(IDS_GEN_MURI_BAD_IP, t));
	m_addrEdit.SetFocus();
	m_addrEdit.SetSel(0, -1);
}

// The generator's settings and the reboot/restart/shutdown buttons act on the device they were
// read from; while the address typed is another one (or none was read) they are off, and
// Refresh or Apply reads the device at the address typed.
void CPGenSettingsDlg::UpdateDeviceEnable()
{
	const BOOL live = DevLive();
	const BOOL isDovi = (m_avi[5].GetSafeHwnd() && m_avi[5].GetCurSel() == 2) ? TRUE : FALSE;
	if (m_avi[5].GetSafeHwnd()) m_avi[5].EnableWindow(live);
	if (m_avi[0].GetSafeHwnd()) m_avi[0].EnableWindow(live);
	for (int i = 1; i <= 4; i++) if (m_avi[i].GetSafeHwnd()) m_avi[i].EnableWindow(live && !isDovi);
	if (live && !isDovi) UpdateRangeState();
	if (m_doviCombo.GetSafeHwnd()) m_doviCombo.EnableWindow(live);
	for (int i = 0; i < 2; i++) if (m_drm[i].GetSafeHwnd()) m_drm[i].EnableWindow(live);
	for (int i = 0; i < 4; i++) if (m_ed[i].GetSafeHwnd()) m_ed[i].EnableWindow(live);
	if (m_rebootBtn.GetSafeHwnd()) m_rebootBtn.EnableWindow(live);
	if (m_restartBtn.GetSafeHwnd()) m_restartBtn.EnableWindow(live);
	if (m_shutdownBtn.GetSafeHwnd()) m_shutdownBtn.EnableWindow(live);
}

void CPGenSettingsDlg::OnAddrChange()
{
	UpdateDeviceEnable();
}

// Refresh: read the device at the address typed, without storing it (ReadFrom).
void CPGenSettingsDlg::OnAddrRefresh()
{
	if (m_busy) return;
	CString addr;
	if (TypedAddress(addr) == PGenProtocol::ADDR_INVALID) { ShowBadAddress(); return; }
	ReadFrom(addr, true);
	UpdateDynRangeState();
}

// Apply stores the address it acts on, once the device at it has answered in this dialog.
void CPGenSettingsDlg::CommitAddress(const CString& addr)
{
	if (!m_pGenerator || addr == CGenerator::PGenFixedAddress()) return;
	{ CWaitCursor wait; m_pGenerator->CommitPGenAddress(addr); }
	m_addrCommitted = TRUE;
}

void CPGenSettingsDlg::OnOK()
{
	if (m_busy) return;
	// Apply acts on the address typed. Not an address: said on the status line, and nothing is
	// sent. An address the settings shown were not read from: Apply reads the device at it, as
	// Refresh does, and once it answers stores it (teardown of the old connection included,
	// CGDIGenerator::CommitPGenAddress); nothing else is sent, because the settings shown were
	// chosen for another device, and the dialog stays open on the new device's settings for the
	// next Apply. Not reached: nothing is stored, and the status line says so.
	{
		CString addr;
		if (TypedAddress(addr) == PGenProtocol::ADDR_INVALID) { ShowBadAddress(); return; }
		if (!DevLive())
		{
			if (ReadFrom(addr, true)) CommitAddress(addr);
			UpdateDynRangeState();
			return;
		}
		// Read from this address, here or by Refresh: stored now if it is a new one.
		CommitAddress(addr);
	}
	CStringArray cmds;
	int drSel = (m_avi[5].GetSafeHwnd()) ? m_avi[5].GetCurSel() : -1;
	{ int sel = m_avi[0].GetCurSel(); if (sel >= 0 && sel != m_aviInit[0] && sel < m_resIds.GetSize()) { CString c; c.Format(_T("CMD:SET_MODE:%d"), m_resIds[sel]); cmds.Add(c); } }
	{
		static const TCHAR* const nm[5] = { 0, _T("SET_PGENERATOR_CONF_COLOR_FORMAT"), _T("SET_PGENERATOR_CONF_RGB_QUANT_RANGE"), _T("SET_PGENERATOR_CONF_MAX_BPC"), _T("SET_PGENERATOR_CONF_COLORIMETRY") };
		for (int i = 1; i <= 4; i++) { int sel = m_avi[i].GetCurSel(); if (sel < 0 || sel == m_aviInit[i]) continue; CString c; c.Format(_T("CMD:%s:%d"), nm[i], kAviVals[i][sel]); cmds.Add(c); }
	}
	{
		int sel = m_avi[5].GetCurSel();
		if (sel >= 0 && sel != m_aviInit[5])
		{
			int isSdr = (sel == 0) ? 1 : 0, isHdr = (sel >= 1) ? 1 : 0, dovi = (sel == 2) ? 1 : 0;
			CString c;
			c.Format(_T("CMD:SET_PGENERATOR_CONF_IS_SDR:%d"), isSdr); cmds.Add(c);
			c.Format(_T("CMD:SET_PGENERATOR_CONF_IS_HDR:%d"), isHdr); cmds.Add(c);
			// Dolby Vision needs IS_LL_DOVI and DV_INTERFACE set together with IS_STD_DOVI:
			// with them at 0 the PGenerator 1.6 kernel never emits the Dolby vendor InfoFrame
			// and the display stays in SDR (measured 2026-11-05, Sony A80J; ColourSpace sets
			// the same three). Off (SDR/HDR) clears all of them.
			c.Format(_T("CMD:SET_PGENERATOR_CONF_IS_LL_DOVI:%d"), dovi); cmds.Add(c);
			c.Format(_T("CMD:SET_PGENERATOR_CONF_IS_STD_DOVI:%d"), dovi); cmds.Add(c);
			c.Format(_T("CMD:SET_PGENERATOR_CONF_DV_STATUS:%d"), dovi); cmds.Add(c);
			c.Format(_T("CMD:SET_PGENERATOR_CONF_DV_INTERFACE:%d"), dovi); cmds.Add(c);
		}
	}
	{ int sel = m_doviCombo.GetCurSel(); if (sel >= 0 && sel != m_doviInit && drSel == 2) { CString c; c.Format(_T("CMD:SET_PGENERATOR_CONF_DV_MAP_MODE:%d"), PGenProtocol::ComboIndexToDoviMode(sel)); cmds.Add(c); } }
	{ int sel = m_drm[0].GetCurSel(); if (sel >= 0 && sel != m_drmInit[0] && drSel == 1) { CString c; c.Format(_T("CMD:SET_PGENERATOR_CONF_EOTF:%d"), kPgEOv[sel]); cmds.Add(c); } }
	{ int sel = m_drm[1].GetCurSel(); if (sel >= 0 && sel != m_drmInit[1] && drSel == 1) { CString c; c.Format(_T("CMD:SET_PGENERATOR_CONF_PRIMARIES:%d"), kPgPRv[sel]); cmds.Add(c); } }
	{
		static const TCHAR* const nm[4] = { _T("SET_PGENERATOR_CONF_MAX_LUMA"), _T("SET_PGENERATOR_CONF_MIN_LUMA"), _T("SET_PGENERATOR_CONF_MAX_CLL"), _T("SET_PGENERATOR_CONF_MAX_FALL") };
		if (drSel == 1) for (int i = 0; i < 4; i++)
		{
			CString t; m_ed[i].GetWindowText(t); t.TrimLeft(); t.TrimRight();
			if (t == m_edInit[i]) continue;
			int v = (i == 1) ? (int)(atof((LPCTSTR)t) * 10000.0 + 0.5) : atoi((LPCTSTR)t);
			CString c; c.Format(_T("CMD:%s:%d"), nm[i], v); cmds.Add(c);
		}
	}
	BOOL applyOk = (cmds.GetSize() == 0);	// nothing to send: the generator stays as it is
	if (cmds.GetSize() > 0 && m_pGenerator)
	{
		struct Busy { BOOL& b; Busy(BOOL& x) : b(x) { b = TRUE; } ~Busy() { b = FALSE; } } busy(m_busy);
		int res;
		{ CWaitCursor wait; res = m_pGenerator->ApplyPGeneratorConf(cmds); }
		m_applied = TRUE;
		applyOk = (res == CGenerator::PGAPPLY_OK);
		// Input queued during the wait must not land on the boxes below (an Enter pressed
		// 20 s ago must not answer the reboot question).
		{ MSG m; while (PeekMessage(&m, NULL, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {} while (PeekMessage(&m, NULL, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {} }
		if (res == CGenerator::PGAPPLY_NOT_REACHED)
			AfxMessageBox(CGenerator::PGenNoAnswerText(), MB_OK | MB_ICONWARNING);
		else if (res == CGenerator::PGAPPLY_REFUSED)
			AfxMessageBox(LS(IDS_PGEN_RESTART_REFUSED), MB_OK | MB_ICONWARNING);
		else if (res == CGenerator::PGAPPLY_NOT_READY)
			AfxMessageBox(LS(IDS_PGEN_RENDERER_NOT_READY), MB_OK | MB_ICONWARNING);
		else if (res == CGenerator::PGAPPLY_RENDERER_DOWN)
		{
			// The settings just applied may be what keeps the renderer down, so the reboot
			// is offered, never done unasked (it also ends any other client's session), and
			// No is the default answer.
			if (AfxMessageBox(LS(IDS_PGEN_RENDERER_DOWN), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
			{
				int rb;
				{ CWaitCursor wait; rb = m_pGenerator->RebootPGeneratorAndWait(); }
				if (rb == CGenerator::PGAPPLY_NOT_REACHED)
				{
					AfxMessageBox(CGenerator::PGenNoAnswerText(), MB_OK | MB_ICONWARNING);
					// the host was just proven down: show it disconnected rather than have the
					// caller's refresh block in the vendor DLL's connect against it
					m_action = 1;
				}
				else if (rb == CGenerator::PGAPPLY_RENDERER_DOWN)
					AfxMessageBox(LS(IDS_PGEN_REBOOT_NOHELP), MB_OK | MB_ICONWARNING);
			}
		}
	}
	// This Apply turned Dolby Vision on, or kept it on, with HCFR's pattern range at 0 - 255
	// (the configuration's, which the next measurement uses): the one note per session on the
	// range (CGenerator::PGenDoviFullRangeNote), information only.
	if (applyOk && drSel == 2)
	{
		CString note;
		if (CGenerator::PGenDoviFullRangeNote(TRUE, GetConfig()->GetProfileInt("GDIGenerator", "RGB_16_235", 1) ? TRUE : FALSE, note))
			MessageBox(note, _T("PGenerator"), MB_OK | MB_ICONINFORMATION);
	}
	// Apply applies and closes. ApplyPGeneratorConf already ends every batch with
	// RESTARTPGENERATOR:, so the settings take effect without a manual restart; closing here
	// also avoids the stale-baseline hazards of a kept-open dialog (the *Init change-detection
	// baselines are captured once in OnInitDialog). The caller auto-refreshes the main panel
	// when m_applied, so the change is still reflected without reopening.
	CDialog::OnOK();
}

void CPGenSettingsDlg::OnFormatChanged()
{
	UpdateRangeState();
}

void CPGenSettingsDlg::UpdateRangeState()
{
	if (!m_avi[1].GetSafeHwnd() || !m_avi[2].GetSafeHwnd()) return;
	BOOL isRgb = (m_avi[1].GetCurSel() == 0);
	if (!isRgb)
	{
		int lim = m_avi[2].FindStringExact(-1, _T("Limited"));
		if (lim >= 0) m_avi[2].SetCurSel(lim);
	}
	m_avi[2].EnableWindow(isRgb);
}

void CPGenSettingsDlg::OnDynRangeChanged()
{
	UpdateDynRangeState();
}

void CPGenSettingsDlg::UpdateDynRangeState()
{
	if (!m_avi[5].GetSafeHwnd()) return;
	int dr = m_avi[5].GetCurSel();
	BOOL isDovi = (dr == 2);
	BOOL isHdr = (dr == 1);
	if (m_avi[0].GetSafeHwnd()) m_avi[0].EnableWindow(TRUE);
	for (int i = 1; i <= 4; i++) if (m_avi[i].GetSafeHwnd()) m_avi[i].EnableWindow(!isDovi);
	int sw = isDovi ? SW_SHOW : SW_HIDE;
	if (m_doviLbl.GetSafeHwnd()) m_doviLbl.ShowWindow(sw);
	if (m_doviCombo.GetSafeHwnd()) m_doviCombo.ShowWindow(sw);
	int dsw = isHdr ? SW_SHOW : SW_HIDE;
	if (m_hdrDrm.GetSafeHwnd()) m_hdrDrm.ShowWindow(dsw);
	if (m_hdrDrmLine.GetSafeHwnd()) m_hdrDrmLine.ShowWindow(dsw);
	for (int i = 0; i < 2; i++) { if (m_drm[i].GetSafeHwnd()) m_drm[i].ShowWindow(dsw); if (m_drmL[i].GetSafeHwnd()) m_drmL[i].ShowWindow(dsw); }
	for (int i = 0; i < 4; i++) { if (m_ed[i].GetSafeHwnd()) m_ed[i].ShowWindow(dsw); if (m_edL[i].GetSafeHwnd()) m_edL[i].ShowWindow(dsw); }
	if (!isDovi) UpdateRangeState();
	UpdateDeviceEnable();

	DlgMap M; M.h = GetSafeHwnd();
	const int Y0r = 20 + kPgAddrTop, PITCHr = 14;
	int cbot;
	if (isHdr) cbot = Y0r + 13 * PITCHr + 2;
	else if (isDovi) cbot = Y0r + 7 * PITCHr;
	else cbot = Y0r + 6 * PITCHr;
	int by = cbot + 4;
	if (m_rebootBtn.GetSafeHwnd()) { CPoint p = M.at(8, by); m_rebootBtn.MoveWindow(p.x, p.y, M.w(18), M.ht(14)); }
	if (m_restartBtn.GetSafeHwnd()) { CPoint p = M.at(28, by); m_restartBtn.MoveWindow(p.x, p.y, M.w(18), M.ht(14)); }
	if (m_shutdownBtn.GetSafeHwnd()) { CPoint p = M.at(48, by); m_shutdownBtn.MoveWindow(p.x, p.y, M.w(18), M.ht(14)); }
	if (GetDlgItem(IDOK)) { CPoint p = M.at(96, by); GetDlgItem(IDOK)->MoveWindow(p.x, p.y, M.w(48), M.ht(14)); }
	if (GetDlgItem(IDCANCEL)) { CPoint p = M.at(148, by); GetDlgItem(IDCANCEL)->MoveWindow(p.x, p.y, M.w(48), M.ht(14)); }
	CRect wr, cr; GetWindowRect(wr); GetClientRect(cr);
	int newW = M.w(200) + (wr.Width() - cr.Width());
	int newH = M.at(0, by + 20).y + (wr.Height() - cr.Height());
	SetWindowPos(NULL, 0, 0, newW, newH, SWP_NOMOVE | SWP_NOZORDER);
	CenterWindow();
}

void CPGenSettingsDlg::OnCancel()
{
	if (m_busy) return;
	CDialog::OnCancel();
}

void CPGenSettingsDlg::OnReboot()
{
	if (m_busy) return;
	if (AfxMessageBox(LS(IDS_PGEN_REBOOT_CONFIRM), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
	if (m_pGenerator) { CWaitCursor wait; m_pGenerator->SendPGeneratorCommand("CMD:REBOOT"); }
	m_action = 1;
	CDialog::OnCancel();
}

void CPGenSettingsDlg::OnRestartSw()
{
	if (m_busy) return;
	if (AfxMessageBox(LS(IDS_PGEN_RESTART_CONFIRM), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
	if (m_pGenerator) { CWaitCursor wait; m_pGenerator->SendPGeneratorCommand("RESTARTPGENERATOR:"); }
	m_action = 1;
	CDialog::OnCancel();
}

void CPGenSettingsDlg::OnShutdown()
{
	if (m_busy) return;
	if (AfxMessageBox(LS(IDS_PGEN_SHUTDOWN_CONFIRM), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
	if (m_pGenerator) { CWaitCursor wait; m_pGenerator->SendPGeneratorCommand("CMD:HALT"); }
	m_action = 2;
	CDialog::OnCancel();
}

BOOL CPGenSettingsDlg::PreTranslateMessage(MSG* pMsg)
{
	if (m_tip.GetSafeHwnd()) m_tip.RelayEvent(pMsg);
	// Enter in the address field tries the typed address (Refresh). Apply is the
	// dialog's default button, and Enter there would store an address not yet tried.
	if (pMsg->message == WM_KEYDOWN && pMsg->wParam == VK_RETURN
		&& m_addrEdit.GetSafeHwnd() && pMsg->hwnd == m_addrEdit.GetSafeHwnd())
	{
		OnAddrRefresh();
		return TRUE;
	}
	return CDialog::PreTranslateMessage(pMsg);
}

// ---- Murideo Seven-G settings dialog ----------------------------------------
CMuriSettingsDlg::CMuriSettingsDlg(CWnd* pParent) : CDialog(CMuriSettingsDlg::IDD, pParent),
	m_applied(FALSE), m_initDv(0) {}

BEGIN_MESSAGE_MAP(CMuriSettingsDlg, CDialog)
	ON_BN_CLICKED(IDC_MURI_TEST_BTN, OnTest)
	ON_BN_CLICKED(IDC_MURI_APPLY_BTN, OnApply)
	ON_BN_CLICKED(IDC_MURI_CLOSE_BTN, OnClose2)
	ON_BN_CLICKED(IDC_MURI_NET_CHECK, OnNetToggle)
	ON_CBN_SELCHANGE(IDC_MURI_TGRP_COMBO, OnTgrpChange)
	ON_CBN_SELCHANGE(IDC_MURI_FMT_COMBO, OnFmtChange)
	ON_CBN_SELCHANGE(IDC_MURI_DV_COMBO, OnDvChange)
	ON_MESSAGE(WM_MURI_DLG_READSTATE, OnReadDeviceState)
END_MESSAGE_MAP()

void CMuriSettingsDlg::MuriXport(bool& useNet, CString& ip, CString& com)
{
	useNet = (m_netCheck.GetCheck() == BST_CHECKED);
	m_ipEdit.GetWindowText(ip); ip.Trim();
	m_comCombo.GetWindowText(com); com.Trim();
}

// Shared COM-port enumerator for the DVDO/Murideo settings dialogs: fills the
// combo from the SERIALCOMM registry map, keeps the configured port listed even
// when it is not currently enumerated, and selects it (else the first entry).
static void PopulateComPortCombo(CComboBox& combo, const char* configKey)
{
	CString current = GetConfig()->GetProfileString("GDIGenerator", configKey, "");
	combo.ResetContent();
	HKEY hKey;
	if (ERROR_SUCCESS == RegOpenKeyEx(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &hKey))
	{
		char name[256], val[256]; DWORD idx = 0, cbN = sizeof(name), cbV = sizeof(val), type;
		while (ERROR_SUCCESS == RegEnumValue(hKey, idx, name, &cbN, NULL, &type, (LPBYTE)val, &cbV))
		{
			if (type == REG_SZ && _strnicmp(val, "COM", 3) == 0 && combo.FindStringExact(-1, val) == CB_ERR)
				combo.AddString(val);
			idx++; cbN = sizeof(name); cbV = sizeof(val);
		}
		RegCloseKey(hKey);
	}
	if (!current.IsEmpty() && combo.FindStringExact(-1, current) == CB_ERR) combo.AddString(current);
	int sel = current.IsEmpty() ? CB_ERR : combo.FindStringExact(-1, current);
	// Select ONLY what is actually configured. Falling back to the first enumerated port
	// showed a port the user never chose and that nothing had connected to - and one
	// unread Apply would then commit it. Nothing configured must look like nothing chosen.
	if (sel != CB_ERR) combo.SetCurSel(sel);
}

void CMuriSettingsDlg::PopulateComPorts()
{
	PopulateComPortCombo(m_comCombo, MURIKEY("MuriComPort"));
}

// "(unchanged)": the first entry of an output-setting combo whose key the configuration
// does not hold. A fresh configuration knows nothing about the device, so no real value may
// be preselected - Enter is Apply, and a preselected 720p60 / RGB Full / SDR would be sent
// to a device nobody asked to change. The entry is tagged through its item data, so the
// combo itself says whether it carries one and the index offset cannot drift from it.
static const DWORD_PTR kUnchangedTag = 0x554E4348;	// any nonzero value; real entries keep 0
static void AddUnchangedEntry(CComboBox& c)
{
	int i = c.InsertString(0, LS(IDS_GEN_UNCHANGED));
	if (i >= 0) c.SetItemData(i, kUnchangedTag);
}
static bool HasUnchangedEntry(const CComboBox& c)
{
	return c.GetCount() > 0 && c.GetItemData(0) == kUnchangedTag;
}
// The value a combo stands for: the index among its REAL entries, or -1 for "(unchanged)".
// No selection reads as the first entry, as this dialog always treated it.
static int Sel(const CComboBox& c)
{
	int s = c.GetCurSel(); if (s < 0) s = 0;
	return HasUnchangedEntry(c) ? s - 1 : s;
}
// Select value v (>= 0), past any "(unchanged)" entry; v < 0 adds that entry and selects it.
static void SelValue(CComboBox& c, int v)
{
	if (v < 0) { if (!HasUnchangedEntry(c)) AddUnchangedEntry(c); c.SetCurSel(0); return; }
	c.SetCurSel(HasUnchangedEntry(c) ? v + 1 : v);
}

void CMuriSettingsDlg::PopulateTimingCombo(int grp)
{
	m_timingCombo.ResetContent();
	// Group "(unchanged)": so is the timing, and there is nothing else to offer under it.
	if (grp < 0) { SelValue(m_timingCombo, -1); return; }
	int n = CGDIGenerator_MuriTimingCount(grp);
	for (int i = 0; i < n; ++i) m_timingCombo.AddString(CString(CGDIGenerator_MuriTimingName(grp, i)));
	if (n > 0) m_timingCombo.SetCurSel(0);
}

void CMuriSettingsDlg::OnTgrpChange()
{
	PopulateTimingCombo(Sel(m_tgrpCombo));	// -1 = "(unchanged)"
}

// Colour format (0=RGB,1=YC444,2=YC422,3=YC420) + range (0=Full,1=Limited) -> cat-99 id.
// -1 (not sent) while a half the id needs is still "(unchanged)": the format, or the range
// of an RGB format. YCbCr needs no range - it is always 16-235.
int CMuriSettingsDlg::ComboCsId()
{
	int fmt = Sel(m_fmtCombo);
	int rng = Sel(m_rangeCombo);
	if (fmt < 0) return -1;
	if (fmt == 0) return (rng < 0) ? -1 : (rng == 0) ? 0 : 1;	// RGB: Full=0, Limited=1
	return fmt + 1;								// YC444=2, YC422=3, YC420=4 (always 16-235)
}

// Only RGB supports Full range; YCbCr is always Limited, so lock the range combo there.
void CMuriSettingsDlg::OnFmtChange()
{
	bool isRgb = (Sel(m_fmtCombo) <= 0);	// "(unchanged)" leaves the range free as well
	// See CDvdoSettingsDlg::OnFmtChange - forcing on load is deliberate.
	if (!isRgb) SelValue(m_rangeCombo, 1);		// Limited
	m_rangeCombo.EnableWindow(isRgb);
}

// While the Dolby Vision choice engages, the Color space (cat 0x70) and Dynamic range (cat
// 0x6F) combos are grayed out - the pattern OnFmtChange uses for the range - and Apply sends
// neither (OnApply). Dolby Vision needs cat 0x70 at 0 (BT.709): with it at 1 every color
// measured wrong (rig 2026-11-19, bench traces/srcrange/hdrpreset-h1.txt), and the engage
// itself now sets it to 0 and puts the found value back at Off (GDIGenerator.cpp,
// MuriDvEnsureOutputOff). An HDR10 / HLG / Custom choice under a Dolby Vision signal adds an HDR
// infoframe to it (rig 2026-11-19, hdrpreset-m1.txt: the receiver reported HDR10 / HLG instead
// of Dolby Vision), so the engage sets cat 0x6F to 0 the same way and Off puts it back. The
// stored MuriBt2020 and MuriHdrMode stay as they are, for when Dolby Vision is Off again.
void CMuriSettingsDlg::OnDvChange()
{
	int dv = m_dvCombo.GetCurSel(); if (dv < 0) dv = 0;
	const BOOL allow = DolbyVisionTunnel::SettingEngages(dv) ? FALSE : TRUE;
	m_gamutCombo.EnableWindow(allow); m_lblGamut.EnableWindow(allow);
	m_hdrCombo.EnableWindow(allow);   m_lblHdr.EnableWindow(allow);
}

void CMuriSettingsDlg::UpdateTransportEnable()
{
	bool net = (m_netCheck.GetCheck() == BST_CHECKED);
	m_ipEdit.EnableWindow(net);   m_lblIp.EnableWindow(net);
	m_comCombo.EnableWindow(!net); m_lblCom.EnableWindow(!net);
}
void CMuriSettingsDlg::OnNetToggle() { UpdateTransportEnable(); }

BOOL CMuriSettingsDlg::OnInitDialog()
{
	CDialog::OnInitDialog();
	SetWindowText(LS(CGDIGenerator_MuriModel() == 1 ? IDS_GEN_SIXG_SETTINGS_TITLE : IDS_GEN_MURI_SETTINGS_TITLE));
	DlgMap M; M.h = GetSafeHwnd();
	CFont* font = GetParent() ? GetParent()->GetFont() : GetFont();

	const int LX = 8, LW = 74, CX = 86, CW = 128;
	int y = 8;
	#define MK_LBL(ctl,txt) { CPoint p = M.at(LX, y + 2); ctl.Create(txt, WS_CHILD | WS_VISIBLE, CRect(p.x, p.y, p.x + M.w(LW), p.y + M.ht(9)), this); ctl.SetFont(font); }
	#define MK_CB(ctl,id,h) { CPoint p = M.at(CX, y); ctl.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(p.x, p.y, p.x + M.w(CW), p.y + M.ht(h)), this, id); ctl.SetFont(font); }

	{ CPoint p = M.at(CX, y); m_netCheck.Create(LS(IDS_GEN_USE_NETWORK), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, CRect(p.x, p.y, p.x + M.w(CW), p.y + M.ht(12)), this, IDC_MURI_NET_CHECK); m_netCheck.SetFont(font); }
	y += 16;
	MK_LBL(m_lblIp, LS(IDS_GEN_IP_ADDRESS));
	{ CPoint p = M.at(CX, y); m_ipEdit.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, CRect(p.x, p.y, p.x + M.w(CW), p.y + M.ht(12)), this, IDC_MURI_IP_EDIT); m_ipEdit.SetFont(font); }
	y += 15;
	MK_LBL(m_lblCom, LS(IDS_GEN_COM_PORT));
	{ CPoint p = M.at(CX, y); m_comCombo.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL, CRect(p.x, p.y, p.x + M.w(CW), p.y + M.ht(120)), this, IDC_MURI_COM_COMBO); m_comCombo.SetFont(font); }
	y += 16;
	{ CPoint p = M.at(CX, y); m_testBtn.Create(LS(IDS_GEN_DETECT_TEST), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(72), p.y + M.ht(14)), this, IDC_MURI_TEST_BTN); m_testBtn.SetFont(font); }
	y += 17;
	// Two lines, as in the DVDO dialog: failure texts run 69-114 characters. The dialog size
	// follows y (bottomY), so it grows by the same 9 dlu.
	{ CPoint p = M.at(LX, y + 1); m_status.Create(_T(""), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX, CRect(p.x, p.y, p.x + M.w(LW + CW), p.y + M.ht(18)), this); m_status.SetFont(font); }
	y += 24;

	MK_LBL(m_lblTgrp, LS(IDS_GEN_RESOLUTION_GRP)); MK_CB(m_tgrpCombo, IDC_MURI_TGRP_COMBO, 120);
	for (int i = 0; i < CGDIGenerator_MuriTimingGroups(); ++i) m_tgrpCombo.AddString(CString(CGDIGenerator_MuriTimingGroupName(i)));
	y += 15;
	MK_LBL(m_lblTiming, LS(IDS_GEN_RESOLUTION)); MK_CB(m_timingCombo, IDC_MURI_TIMING_COMBO, 200);
	y += 15;
	MK_LBL(m_lblFmt, LS(IDS_GEN_COLOR_FORMAT)); MK_CB(m_fmtCombo, IDC_MURI_FMT_COMBO, 100);
	m_fmtCombo.AddString(_T("RGB")); m_fmtCombo.AddString(_T("YCbCr 4:4:4")); m_fmtCombo.AddString(_T("YCbCr 4:2:2")); m_fmtCombo.AddString(_T("YCbCr 4:2:0"));
	y += 15;
	MK_LBL(m_lblRange, LS(IDS_GEN_SIGNAL_RANGE)); MK_CB(m_rangeCombo, IDC_MURI_RANGE_COMBO, 80);
	m_rangeCombo.AddString(_T("Full (0-255)")); m_rangeCombo.AddString(_T("Limited (16-235)"));
	y += 15;
	MK_LBL(m_lblGamut, LS(IDS_GEN_COLOR_SPACE)); MK_CB(m_gamutCombo, IDC_MURI_GAMUT_COMBO, 80);
	m_gamutCombo.AddString(_T("BT.709")); m_gamutCombo.AddString(_T("BT.2020"));
	y += 15;
	MK_LBL(m_lblHdr, LS(IDS_GEN_DYNAMIC_RANGE)); MK_CB(m_hdrCombo, IDC_MURI_HDR_COMBO, 80);
	// The combo index IS the cat-0x6F value sent, so the order is the device's and the
	// first three keep their existing values (an INI written by an older build still
	// selects the same mode). The device accepts 0-10; the eight Custom slots were
	// unreachable from HCFR entirely.
	const bool sixG = (CGDIGenerator_MuriModel() == 1);
	if (sixG)
	{
		// SIX-G 0x6F: 0 = off, 1-8 = HDR with the stored DRM InfoFrame 1-8 (Table-32); it has
		// no HLG value. The index is again the value sent.
		m_hdrCombo.AddString(LS(IDS_GEN_SIXG_HDR_OFF));
		for (int hc = 1; hc <= 8; ++hc) { CString s; s.Format(LS(IDS_GEN_SIXG_HDR_SLOT), hc); m_hdrCombo.AddString(s); }
	}
	else
	{
		m_hdrCombo.AddString(_T("SDR")); m_hdrCombo.AddString(_T("HDR10")); m_hdrCombo.AddString(_T("HLG"));
		for (int hc = 1; hc <= 8; ++hc) { CString s; s.Format(_T("Custom %d"), hc); m_hdrCombo.AddString(s); }
	}
	y += 15;
	MK_LBL(m_lblDepth, LS(IDS_GEN_BIT_DEPTH)); MK_CB(m_depthCombo, IDC_MURI_DEPTH_COMBO, 60);
	m_depthCombo.AddString(_T("8 bit")); m_depthCombo.AddString(_T("10 bit"));
	if (sixG) { m_depthCombo.AddString(LS(IDS_GEN_SIXG_DEPTH_12)); m_depthCombo.AddString(LS(IDS_GEN_SIXG_DEPTH_16)); }	// SIX-G output deep color (Table-8)
	y += 15;
	// Dolby Vision: Off, or the map mode, worded as the PGenerator dialog words it. The index
	// is the stored setting (libHCFR/DolbyVisionTunnel.h, RunModeForSetting).
	MK_LBL(m_lblDv, LS(IDS_GEN_MURI_DV_LABEL)); MK_CB(m_dvCombo, IDC_MURI_DV_COMBO, 80);
	m_dvCombo.AddString(LS(IDS_GEN_MURI_DV_OFF));
	m_dvCombo.AddString(LS(IDS_GEN_MURI_DV_VERIFY));
	m_dvCombo.AddString(LS(IDS_GEN_MURI_DV_CALIBRATE));
	m_dvCombo.AddString(LS(IDS_GEN_MURI_DV_PERCEPTUAL));
	y += 16;
	// The container the Dolby Vision packet declares, read-only: the References standard's
	// (Kyle, 2026-11-20; CGDIGenerator_MuriDvContainerLine) - "Dolby Vision container: DCI-P3"
	// or "Rec.2020", with the reference it comes from, or none. It does not depend on the
	// choice above. Three lines: "none" in French, Spanish and Italian wraps to three on this
	// 202-dlu width at 144 dpi (measured with DrawText, MS Shell Dlg 8; every other text two).
	{ CPoint p = M.at(LX, y); m_dvContainer.Create(CGDIGenerator_MuriDvContainerLine(), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		CRect(p.x, p.y, p.x + M.w(LW + CW), p.y + M.ht(27)), this); m_dvContainer.SetFont(font); }
	y += 30;
	// What the two ranges should be for Dolby Vision (Kyle, rig 2026-11-17: the device at RGB
	// Full all day, as ColourSpace's "RGB444 0-255" in DoVi mode - "Full means it won't
	// unpredictably rescale our patches"). HCFR's own patch range is the one the display must
	// read Dolby Vision in (round 3: both ranges are sent, each with a packet that declares it).
	// Six lines: the longest translation runs 259 characters on this 202-dlu width.
	{ CPoint p = M.at(LX, y); m_dvRangeNote.Create(LS(IDS_GEN_MURI_DV_RANGE_NOTE), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
		CRect(p.x, p.y, p.x + M.w(LW + CW), p.y + M.ht(54)), this); m_dvRangeNote.SetFont(font); }
	y += 58;
	{ CPoint p = M.at(CX, y); m_applyBtn.Create(LS(IDS_GEN_APPLY), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, CRect(p.x, p.y, p.x + M.w(58), p.y + M.ht(14)), this, IDC_MURI_APPLY_BTN); m_applyBtn.SetFont(font); }
	{ CPoint p = M.at(CX + 66, y); m_closeBtn.Create(LS(IDS_GEN_CLOSE), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(58), p.y + M.ht(14)), this, IDC_MURI_CLOSE_BTN); m_closeBtn.SetFont(font); }
	int bottomY = y + 20;
	#undef MK_LBL
	#undef MK_CB

	// Hide the reused IDD_PGEN_SETTINGS shell buttons (we use our own Apply/Close).
	if (GetDlgItem(IDOK))     GetDlgItem(IDOK)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDCANCEL)) GetDlgItem(IDCANCEL)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDHELP))   GetDlgItem(IDHELP)->ShowWindow(SW_HIDE);

	// Resize the dialog to fit our controls and re-centre.
	{
		CRect wr, cr; GetWindowRect(&wr); GetClientRect(&cr);
		int bW = wr.Width() - cr.Width(), bH = wr.Height() - cr.Height();
		SetWindowPos(NULL, 0, 0, M.w(CX + CW + 10) + bW, M.ht(bottomY) + bH, SWP_NOMOVE | SWP_NOZORDER);
		CenterWindow();
	}

	// Load current values from config.
	m_netCheck.SetCheck(GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriUseNetwork"),1) ? BST_CHECKED : BST_UNCHECKED);
	m_ipEdit.SetWindowText(GetConfig()->GetProfileString("GDIGenerator",MURIKEY("MuriIp"),""));
	PopulateComPorts();
	// Read with a -1 default so an ABSENT key is distinguishable from a stored 0. What the
	// configuration holds is the last thing this dialog told the device; where it holds
	// nothing, the device's state is unknown, and that combo starts on "(unchanged)" (see
	// AddUnchangedEntry), which Apply neither sends nor records. Seeding it with the first
	// real entry instead made the first Apply - Enter, even - on a fresh configuration push
	// 720p60 / RGB Full / BT.709 / SDR / 8-bit that nobody chose. A value the user does pick
	// is sent when the device, read at the Apply, does not already hold it.
	int iFmt   = GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriColorFormat"),-1);
	int iRange = GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriRange"),-1);
	int iGamut = GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriBt2020"),-1);
	int iHdr   = GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriHdrMode"),-1);
	int iDepth = GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriBitDepth"),-1);
	// Format and range are one setting on the wire (cat 99, recorded together by
	// PersistSetting), so a missing half leaves both unknown.
	bool haveCs = (iFmt >= 0 && iRange >= 0);
	SelValue(m_fmtCombo,   haveCs ? iFmt   : -1);
	SelValue(m_rangeCombo, haveCs ? iRange : -1);
	SelValue(m_gamutCombo, iGamut);
	SelValue(m_hdrCombo,   iHdr);
	SelValue(m_depthCombo, iDepth);
	// Off when absent: Off is the default, and with it nothing about the device changes.
	int iDv = GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriDolbyVision"),0);
	if (iDv < 0 || iDv >= m_dvCombo.GetCount()) iDv = 0;
	m_dvCombo.SetCurSel(iDv);
	{
		int gi = 0, ii = 0;
		if (CGDIGenerator_MuriFindTiming(GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriTimingId"),-1), gi, ii))
		{ m_tgrpCombo.SetCurSel(gi); PopulateTimingCombo(gi); m_timingCombo.SetCurSel(ii); }
		else { SelValue(m_tgrpCombo, -1); PopulateTimingCombo(-1); }
	}
	OnFmtChange();
	OnDvChange();
	UpdateTransportEnable();
	if (sixG)
	{
		// The SIX-G is a USB virtual COM port only.
		m_netCheck.SetCheck(BST_UNCHECKED);
		m_netCheck.ShowWindow(SW_HIDE); m_lblIp.ShowWindow(SW_HIDE); m_ipEdit.ShowWindow(SW_HIDE);
		UpdateTransportEnable();
		// The SIX-G's HDR modes are stored InfoFrame slots; label each with the EOTF it holds,
		// so the HDR10 and HLG slots can be told apart. Read-only: nothing is written to a slot.
		CString com; m_comCombo.GetWindowText(com); com.Trim();
		int eotf[8];
		if (!com.IsEmpty())
		{
			CWaitCursor wait;
			if (CGDIGenerator_SixGHdrSlots(com, eotf))
			{
				int sel = m_hdrCombo.GetCurSel();
				const int first = HasUnchangedEntry(m_hdrCombo) ? 2 : 1;	// "(unchanged)", "SDR (HDR off)", slot 1...
				for (int s = 0; s < 8; ++s)
				{
					if (eotf[s] < 0) continue;
					CString label;
					label.Format(LS(IDS_GEN_SIXG_HDR_SLOT_EOTF), s + 1, (LPCTSTR)LS(
						eotf[s] == 2 ? IDS_GEN_SIXG_EOTF_PQ : eotf[s] == 3 ? IDS_GEN_SIXG_EOTF_HLG :
						eotf[s] == 0 ? IDS_GEN_SIXG_EOTF_SDR : eotf[s] == 1 ? IDS_GEN_SIXG_EOTF_HDRGAMMA : IDS_GEN_SIXG_EOTF_OTHER));
					m_hdrCombo.DeleteString(first + s);
					m_hdrCombo.InsertString(first + s, label);
				}
				m_hdrCombo.SetCurSel(sel);
			}
		}
	}
	// The Dolby Vision choice the dialog opened with: a failed Apply that did not reach its
	// Dolby Vision step says so in a box when the choice was changed (OnApply). It decides
	// nothing that is sent - Apply compares every item with the device, read at the Apply.
	m_initDv    = iDv;
	// The configuration is only what HCFR last told the device; the device may since have been
	// set from its front panel or web page. Ask it, once the dialog is on screen.
	PostMessage(WM_MURI_DLG_READSTATE);
	return TRUE;
}

// Start from the device's ACTUAL state. Filled from the configuration alone, the dialog showed
// e.g. 720p60 for a device at 2160p23.98 (rig, 2026-11-17). Every field the readout reports sets
// its control; a field the readout does not report, or a device that does not answer, keeps the
// configuration values loaded above. A value the dialog cannot show (an id outside its tables,
// 12-bit depth) shows as "(unchanged)": the device is known NOT to be in any listed state, so
// preselecting the configured one would be the same wrong display this fixes. What Apply sends
// does not depend on this read: Apply reads the device again and sends what differs from it
// (CGDIGenerator_MuriApplySettings) - the device can be changed while the dialog is open.
// While the Dolby Vision choice engages, Color space and Dynamic range keep the stored values:
// an engaged device holds cat 0x70 and 0x6F at 0 by HCFR's own doing, and the grayed combos show
// what applies when Dolby Vision is Off again (round 3) - an Off then compares them with what
// its restore put back on the device.
//
// Synchronous, on the same readout and timeouts as the panel's status query (WinINet's 3 s caps
// on the network; on serial MuriReadDevState stops after two silent reads). Apply and Detect are
// disabled meanwhile.
LRESULT CMuriSettingsDlg::OnReadDeviceState(WPARAM, LPARAM)
{
	bool net; CString ip, com; MuriXport(net, ip, com);
	if ((net && ip.IsEmpty()) || (!net && com.IsEmpty())) return 0;	// nowhere to ask
	m_applyBtn.EnableWindow(FALSE); m_testBtn.EnableWindow(FALSE);
	m_status.SetWindowText(LS(IDS_GEN_QUERYING));
	m_status.UpdateWindow();
	int timing, cs, gamut, hdr, depth;
	bool ok;
	{ CWaitCursor wait; ok = CGDIGenerator_MuriQueryState(net, ip, com, timing, cs, gamut, hdr, depth); }
	m_applyBtn.EnableWindow(TRUE); m_testBtn.EnableWindow(TRUE);
	if (!ok)
	{
		m_status.SetWindowText(net ? LSf(IDS_GEN_NO_RESPONSE_FROM, ip) : LSf(IDS_GEN_NO_RESPONSE_ON, com));
		return 0;
	}
	m_status.SetWindowText(_T(""));
	if (timing >= 0)
	{
		int gi = 0, ii = 0;
		if (CGDIGenerator_MuriFindTiming(timing, gi, ii))
		{ SelValue(m_tgrpCombo, gi); PopulateTimingCombo(gi); m_timingCombo.SetCurSel(ii); }
		else
		{ SelValue(m_tgrpCombo, -1); PopulateTimingCombo(-1); }
	}
	if (cs >= 0)	// cat-99 id 0..4 -> format + range, the inverse of ComboCsId
	{
		SelValue(m_fmtCombo,   (cs <= 1) ? 0 : cs - 1);
		SelValue(m_rangeCombo, (cs == 0) ? 0 : 1);
		OnFmtChange();
	}
	int dvSel = m_dvCombo.GetCurSel(); if (dvSel < 0) dvSel = 0;
	const bool dvOn = DolbyVisionTunnel::SettingEngages(dvSel);
	if (gamut >= 0 && !dvOn) SelValue(m_gamutCombo, gamut);
	if (hdr >= 0 && !dvOn)   SelValue(m_hdrCombo,   hdr);
	if (depth >= 0)
	{
		// The combo offers 8 and 10 bit on the SEVEN-G, 8/10/12/16 on the SIX-G.
		int d = (depth <= ((CGDIGenerator_MuriModel() == 1) ? 3 : 1)) ? depth : -1;
		SelValue(m_depthCombo, d);
	}
	return 0;
}

void CMuriSettingsDlg::OnTest()
{
	bool net; CString ip, com; MuriXport(net, ip, com);
	if (net && ip.IsEmpty()) { m_status.SetWindowText(LS(IDS_GEN_ENTER_MURI_IP_FIRST)); return; }
	if (!net && com.IsEmpty()) { m_status.SetWindowText(LS(IDS_GEN_SELECT_COM_FIRST)); return; }
	m_status.SetWindowText(LS(IDS_GEN_CONNECTING));
	m_status.UpdateWindow();
	CString msg;
	bool ok;
	{ CWaitCursor wait; ok = CGDIGenerator_MuriTestConnection(net, ip, com, msg); }
	m_status.SetWindowText(msg);
	// A transport becomes the configured one by connecting on it, not by being typed in.
	if (ok) { PersistTransport(); m_applied = TRUE; }
}


void CMuriSettingsDlg::OnApply()
{
	bool net; CString ip, com; MuriXport(net, ip, com);
	if (net && ip.IsEmpty()) { m_status.SetWindowText(LS(IDS_GEN_ENTER_MURI_IP_FIRST)); return; }
	if (!net && com.IsEmpty()) { m_status.SetWindowText(LS(IDS_GEN_SELECT_COM_FIRST)); return; }
	// Dolby Vision with a 0 - 255 patch range is not refused any more (round 3): the engage sends
	// full-range codes and the full-range packet; the note on the range follows a successful
	// Apply (below).
	// A choice that engages with a References standard that has no Dolby Vision container (not
	// DCI-P3/D65 or Rec2020) is refused here, before anything is sent, whether or not the choice
	// changed - as at the start of a measurement (Kyle, 2026-11-20;
	// CGDIGenerator_MuriDvRefusesReference). The reference is the active one, as the container
	// line shows it: a References change not yet committed with OK is not seen.
	{
		int dvSel = m_dvCombo.GetCurSel(); if (dvSel < 0) dvSel = 0;
		CString refuse;
		if (CGDIGenerator_MuriDvRefusesReference(dvSel, refuse))
		{
			m_status.SetWindowText(refuse);
			MessageBox(refuse, CString(CGDIGenerator_MuriModelName()), MB_ICONERROR);
			return;
		}
	}
	// What the dialog shows. The driver reads the device and sends each item that differs from
	// what it holds now, and makes its Dolby Vision state match the choice (Kyle, 2026-11-20;
	// CGDIGenerator_MuriApplySettings). Sel() is -1 for "(unchanged)": neither sent nor stored.
	int tg = Sel(m_tgrpCombo), ti = Sel(m_timingCombo);
	int timingId = (tg < 0 || ti < 0) ? -1 : CGDIGenerator_MuriTimingId(tg, ti);
	int csId  = ComboCsId();
	int gamut = Sel(m_gamutCombo);	// 0=BT.709,1=BT.2020 -> cat112
	int hdr   = Sel(m_hdrCombo);
	int depth = Sel(m_depthCombo);	// 0=8bit,1=10bit -> cat100
	int dv = m_dvCombo.GetCurSel(); if (dv < 0) dv = 0;
	// Grayed out under an engaging Dolby Vision choice (OnDvChange): neither is sent nor recorded.
	if (DolbyVisionTunnel::SettingEngages(dv)) { gamut = -1; hdr = -1; }
	m_status.SetWindowText(LS(IDS_GEN_CONNECTING));
	m_status.UpdateWindow();
	CString msg, dvNote; DWORD landed = 0, store = 0; int dvResult = 0; bool ok;
	{ CWaitCursor wait; ok = CGDIGenerator_MuriApplySettings(net, ip, com, timingId, csId, gamut, hdr, depth, dv, msg, &landed, &store, &dvResult, &dvNote); }
	// The device answered on this transport: it is the configured one.
	if (ok || landed || store || dvResult > 0) PersistTransport();
	// Record what the device holds: after a successful Apply every item the dialog shows - sent,
	// or read equal to what is shown; after a failed one exactly those, and an item whose send
	// failed or was not reached keeps its stored value. A partial apply is still a real device
	// state. Same order as kMuriApplyCat - see PersistSetting.
	for (int i = 0; i < 5; ++i)	// 5 = the item count
		if (store & (1u << i)) PersistSetting(i);
	// The Dolby Vision choice, once it holds on the device: engaged and read back, confirmed, put
	// back to Off, or nothing of HCFR's on the device at Off.
	if (dvResult > 0)
	{
		GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriDolbyVision"), dv);
		m_initDv = dv;
	}
	if (ok || landed || dvResult > 0) m_applied = TRUE;
	if (!ok)
	{
		// Stay open: the status line is the only place a settings failure is reported. A Dolby
		// Vision step that failed, or a changed choice the Apply did not reach, is said in a box
		// too: the device stays as it was in that respect (an Off did not happen), and the stored
		// choice with it.
		m_status.SetWindowText(msg);
		if (dvResult < 0 || dv != m_initDv) MessageBox(msg, CString(CGDIGenerator_MuriModelName()), MB_ICONERROR);
		return;
	}
	if (!dvNote.IsEmpty())		// done, with a note (the closing black did not show)
		MessageBox(dvNote, CString(CGDIGenerator_MuriModelName()), MB_ICONWARNING);
	// This Apply engaged Dolby Vision, or kept it engaged, with HCFR's patch range at 0 - 255
	// (the configuration's - the range the engage used): the one note on the range
	// (CGDIGenerator_MuriDvFullRangeNote), information only.
	{
		CString note;
		if (CGDIGenerator_MuriDvFullRangeNote(dv, GetConfig()->GetProfileInt("GDIGenerator", "RGB_16_235", 1) ? TRUE : FALSE, note, false))
			MessageBox(note, CString(CGDIGenerator_MuriModelName()), MB_ICONINFORMATION);
	}
	EndDialog(IDOK);
}

// The transport is written only once something has actually connected on it - Detect/Test
// proving it, or Apply reaching the device. Typing an address and pressing Close leaves
// the configuration alone, because nothing was established.
void CMuriSettingsDlg::PersistTransport()
{
	// Only the transport that was actually proven. Writing both would commit the OTHER
	// one's untested value on the strength of this one's success - the same "typing it
	// makes it configured" mistake this function exists to avoid.
	bool useNet = (m_netCheck.GetCheck() == BST_CHECKED);
	if (useNet)
	{
		CString ip; m_ipEdit.GetWindowText(ip); ip.Trim();
		GetConfig()->WriteProfileString("GDIGenerator",MURIKEY("MuriIp"),ip);
	}
	else
	{
		CString com; m_comCombo.GetWindowText(com); com.Trim();
		GetConfig()->WriteProfileString("GDIGenerator",MURIKEY("MuriComPort"),com);
	}
	GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriUseNetwork"), useNet ? 1 : 0);
	// Committed: a device of this model in Dolby Vision at another address is put back.
	{
		CString ip, com;
		m_ipEdit.GetWindowText(ip); ip.Trim();
		m_comCombo.GetWindowText(com); com.Trim();
		CString dvMsg;
		if (!CGDIGenerator_MuriDvTransportCommitted(useNet, ip, com, dvMsg))
			MessageBox(dvMsg, CString(CGDIGenerator_MuriModelName()), MB_ICONERROR);
	}
}

// One setting, by its index in the Apply batch. Called for the ones the device holds - it took
// the command, or it was read holding the value shown (CGDIGenerator_MuriApplySettings'
// storeOut) - so the configuration records what the hardware is actually set to.
//
// The index is a bit position in the masks CGDIGenerator_MuriApplySettings fills in, so this
// switch MUST stay in step with its kMuriApplyCat array: 0 timing (cat 97), 1 color space
// (cat 99), 2 gamut (cat 112), 3 HDR mode (cat 111), 4 bit depth (cat 100). Reordering one
// without the other would persist the wrong key for every setting, silently.
void CMuriSettingsDlg::PersistSetting(int idx)
{
	// Sel() < 0 is "(unchanged)": never sent, so never recorded. Its bit is never set
	// (DolbyVisionTunnel::ApplyItemStores), so these guards only keep it that way.
	switch (idx)
	{
	case 0:
		if (Sel(m_tgrpCombo) >= 0 && Sel(m_timingCombo) >= 0)
			GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriTimingId"),
				CGDIGenerator_MuriTimingId(Sel(m_tgrpCombo), Sel(m_timingCombo)));
		break;
	case 1:	// cat 99 carries colour format AND the device's range together
		if (ComboCsId() < 0) break;
		GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriColorSpaceId"), ComboCsId());
		GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriColorFormat"), Sel(m_fmtCombo));
		// Range "(unchanged)" with a valid id means YCbCr, which is always Limited. Picking
		// YCbCr already forces Limited (OnFmtChange), so this fallback is not expected to run.
		GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriRange"),       Sel(m_rangeCombo) < 0 ? 1 : Sel(m_rangeCombo));
		break;
	case 2: if (Sel(m_gamutCombo) >= 0) GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriBt2020"),  Sel(m_gamutCombo)); break;
	case 3: if (Sel(m_hdrCombo)   >= 0) GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriHdrMode"), Sel(m_hdrCombo));   break;
	case 4: if (Sel(m_depthCombo) >= 0) GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriBitDepth"),Sel(m_depthCombo)); break;
	}
}

// Close leaves. It writes nothing and sends nothing: a control you changed and did not
// Apply was never told to the device, so recording it would make the configuration
// describe a machine that was never set that way. Same contract as CPGenSettingsDlg,
// where Close is the template's own IDCANCEL.
void CMuriSettingsDlg::OnClose2() { EndDialog(IDCANCEL); }

// Enter fires the hidden template IDOK (still the dialog DEFID). The button it reads as
// is Apply, so send it there rather than to CDialog::OnOK, which would close silently.
void CMuriSettingsDlg::OnOK() { OnApply(); }

// ---- Murideo connected-sink EDID report dialog ------------------------------
CMuriEdidDlg::CMuriEdidDlg(CWnd* pParent) : CDialog(CMuriEdidDlg::IDD, pParent) {}

BEGIN_MESSAGE_MAP(CMuriEdidDlg, CDialog)
	ON_BN_CLICKED(IDC_MURI_EDID_REFRESH_BTN, OnRefresh)
	ON_BN_CLICKED(IDC_MURI_EDID_COPY_BTN, OnCopy)
	ON_BN_CLICKED(IDC_MURI_EDID_CLOSE_BTN, OnClose2)
END_MESSAGE_MAP()

BOOL CMuriEdidDlg::OnInitDialog()
{
	CDialog::OnInitDialog();
	SetWindowText(LS(CGDIGenerator_MuriModel() == 1 ? IDS_GEN_SIXG_EDID_TITLE : IDS_GEN_MURI_EDID_TITLE));
	DlgMap M; M.h = GetSafeHwnd();
	CFont* font = GetParent() ? GetParent()->GetFont() : GetFont();
	m_mono.CreatePointFont(90, _T("Consolas"));		// fixed pitch so the columns line up

	const int LX = 8, W = 250, H = 250;
	{ CPoint p = M.at(LX, 6); m_readout.Create(WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, CRect(p.x, p.y, p.x + M.w(W), p.y + M.ht(H)), this, IDC_MURI_EDID_READOUT); m_readout.SetFont(&m_mono); }
	int by = 6 + H + 6;
	{ CPoint p = M.at(LX, by); m_refreshBtn.Create(LS(IDS_GEN_REFRESH), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(70), p.y + M.ht(14)), this, IDC_MURI_EDID_REFRESH_BTN); m_refreshBtn.SetFont(font); }
	{ CPoint p = M.at(LX + 78, by); m_copyBtn.Create(LS(IDS_GEN_COPY_CLIPBOARD), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(96), p.y + M.ht(14)), this, IDC_MURI_EDID_COPY_BTN); m_copyBtn.SetFont(font); }
	{ CPoint p = M.at(W - 62, by); m_closeBtn.Create(LS(IDS_GEN_CLOSE), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, CRect(p.x, p.y, p.x + M.w(60), p.y + M.ht(14)), this, IDC_MURI_EDID_CLOSE_BTN); m_closeBtn.SetFont(font); }

	if (GetDlgItem(IDOK))     GetDlgItem(IDOK)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDCANCEL)) GetDlgItem(IDCANCEL)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDHELP))   GetDlgItem(IDHELP)->ShowWindow(SW_HIDE);
	{
		CRect wr, cr; GetWindowRect(&wr); GetClientRect(&cr);
		int bW = wr.Width() - cr.Width(), bH = wr.Height() - cr.Height();
		SetWindowPos(NULL, 0, 0, M.w(W + 16) + bW, M.ht(by + 20) + bH, SWP_NOMOVE | SWP_NOZORDER);
		CenterWindow();
	}
	LoadEdid();
	return TRUE;
}

void CMuriEdidDlg::LoadEdid()
{
	bool net = CGDIGenerator_MuriModel() == 0 && GetConfig()->GetProfileInt("GDIGenerator", MURIKEY("MuriUseNetwork"), 1) != 0;	// the SIX-G is serial only
	CString ip = GetConfig()->GetProfileString("GDIGenerator", MURIKEY("MuriIp"), "");
	CString com = GetConfig()->GetProfileString("GDIGenerator", MURIKEY("MuriComPort"), "");
	int port = GetConfig()->GetProfileInt("GDIGenerator", MURIKEY("MuriTcpPort"), 23);
	if (net && ip.IsEmpty()) { m_readout.SetWindowText(LS(IDS_GEN_SET_MURI_IP_SETTINGS)); return; }
	if (!net && com.IsEmpty()) { m_readout.SetWindowText(LS(IDS_GEN_SET_MURI_COM_SETTINGS)); return; }
	m_readout.SetWindowText(LS(IDS_GEN_READING_EDID));
	m_readout.UpdateWindow();
	CString report;
	CGDIGenerator_MuriReadSinkInfo(net, ip, com, port, report);
	m_readout.SetWindowText(report);
}

void CMuriEdidDlg::OnRefresh() { LoadEdid(); }

void CMuriEdidDlg::OnCopy()
{
	CString t; m_readout.GetWindowText(t);
	if (t.IsEmpty() || !OpenClipboard()) return;
	EmptyClipboard();
	int cb = (t.GetLength() + 1) * sizeof(TCHAR);
	HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, cb);
	if (h) { void* p = GlobalLock(h); if (p) { memcpy(p, (LPCTSTR)t, cb); GlobalUnlock(h); SetClipboardData(sizeof(TCHAR) == 2 ? CF_UNICODETEXT : CF_TEXT, h); } }
	CloseClipboard();
}

void CMuriEdidDlg::OnClose2() { EndDialog(IDOK); }

// ---- DVDO AVLab TPG settings dialog (mirrors CMuriSettingsDlg) ---------------
CDvdoSettingsDlg::CDvdoSettingsDlg(CWnd* pParent) : CDialog(CDvdoSettingsDlg::IDD, pParent), m_applied(FALSE) {}

BEGIN_MESSAGE_MAP(CDvdoSettingsDlg, CDialog)
	ON_BN_CLICKED(IDC_DVDO_DLG_TEST, OnTest)
	ON_BN_CLICKED(IDC_DVDO_DLG_APPLY, OnApply)
	ON_BN_CLICKED(IDC_DVDO_DLG_CLOSE, OnClose2)
	ON_CBN_SELCHANGE(IDC_DVDO_DLG_FMT, OnFmtChange)
END_MESSAGE_MAP()

void CDvdoSettingsDlg::PopulateComPorts()
{
	PopulateComPortCombo(m_comCombo, "DvdoComPort");
}

BOOL CDvdoSettingsDlg::OnInitDialog()
{
	CDialog::OnInitDialog();
	SetWindowText(LS(IDS_GEN_DVDO_SETTINGS_TITLE));
	DlgMap M; M.h = GetSafeHwnd();
	CFont* font = GetParent() ? GetParent()->GetFont() : GetFont();
	const int LX = 8, LW = 74, CX = 86, CW = 128;
	int y = 8;
	#define DK_LBL(ctl,txt) { CPoint p = M.at(LX, y + 2); ctl.Create(txt, WS_CHILD | WS_VISIBLE, CRect(p.x, p.y, p.x + M.w(LW), p.y + M.ht(9)), this); ctl.SetFont(font); }
	#define DK_CB(ctl,id,h)  { CPoint p = M.at(CX, y); ctl.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, CRect(p.x, p.y, p.x + M.w(CW), p.y + M.ht(h)), this, id); ctl.SetFont(font); }

	DK_LBL(m_lblCom, LS(IDS_GEN_COM_PORT));
	{ CPoint p = M.at(CX, y); m_comCombo.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL, CRect(p.x, p.y, p.x + M.w(CW), p.y + M.ht(120)), this, IDC_DVDO_DLG_COM); m_comCombo.SetFont(font); }
	y += 16;
	DK_LBL(m_lblRes, LS(IDS_GEN_RESOLUTION)); DK_CB(m_resCombo, IDC_DVDO_DLG_RES, 220);
	for (int i = 0; i < CGDIGenerator_DvdoFmtCount(); ++i) m_resCombo.AddString(CString(CGDIGenerator_DvdoFmtName(i)));
	y += 15;
	DK_LBL(m_lblFmt, LS(IDS_GEN_COLOR_FORMAT)); DK_CB(m_fmtCombo, IDC_DVDO_DLG_FMT, 100);
	m_fmtCombo.AddString(_T("RGB")); m_fmtCombo.AddString(_T("YCbCr 4:4:4")); m_fmtCombo.AddString(_T("YCbCr 4:2:2"));
	y += 15;
	// Device output range, in PGenerator's order and wording (kPgQR) so the two dialogs read
	// the same way: Full first, Limited second. NOTE this is the DEVICE's range, not HCFR's
	// encoding - that lives on the generator page's 0-255 / 16-235 radios.
	DK_LBL(m_lblRange, LS(IDS_PGEN_RO_SIGRANGE)); DK_CB(m_rangeCombo, IDC_DVDO_DLG_RANGE, 80);
	m_rangeCombo.AddString(_T("Full")); m_rangeCombo.AddString(_T("Limited"));
	y += 17;
	{ CPoint p = M.at(CX, y); m_testBtn.Create(LS(IDS_GEN_DETECT_TEST), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(72), p.y + M.ht(14)), this, IDC_DVDO_DLG_TEST); m_testBtn.SetFont(font); }
	y += 17;
	{ CPoint p = M.at(LX, y + 1); m_status.Create(_T(""), WS_CHILD | WS_VISIBLE | SS_LEFT, CRect(p.x, p.y, p.x + M.w(LW + CW), p.y + M.ht(18)), this); m_status.SetFont(font); }
	y += 24;
	{ CPoint p = M.at(CX, y); m_applyBtn.Create(LS(IDS_GEN_APPLY), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, CRect(p.x, p.y, p.x + M.w(58), p.y + M.ht(14)), this, IDC_DVDO_DLG_APPLY); m_applyBtn.SetFont(font); }
	{ CPoint p = M.at(CX + 66, y); m_closeBtn.Create(LS(IDS_GEN_CLOSE), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(58), p.y + M.ht(14)), this, IDC_DVDO_DLG_CLOSE); m_closeBtn.SetFont(font); }
	int bottomY = y + 20;
	#undef DK_LBL
	#undef DK_CB

	if (GetDlgItem(IDOK))     GetDlgItem(IDOK)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDCANCEL)) GetDlgItem(IDCANCEL)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDHELP))   GetDlgItem(IDHELP)->ShowWindow(SW_HIDE);
	{
		CRect wr, cr; GetWindowRect(&wr); GetClientRect(&cr);
		int bW = wr.Width() - cr.Width(), bH = wr.Height() - cr.Height();
		SetWindowPos(NULL, 0, 0, M.w(CX + CW + 10) + bW, M.ht(bottomY) + bH, SWP_NOMOVE | SWP_NOZORDER);
		CenterWindow();
	}
	PopulateComPorts();
	m_resCombo.SetCurSel(CGDIGenerator_DvdoFmtIndexForCode(GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputFormat",0)));
	m_fmtCombo.SetCurSel(GetConfig()->GetProfileInt("GDIGenerator","DvdoColorSpace",0));
	// Seed from the old tied key the first time, so an existing setup keeps its behaviour.
	m_rangeCombo.SetCurSel(GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputRange",
		GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? 1 : 0));
	OnFmtChange();		// YCbCr forces Limited - see OnFmtChange for why that is right on load
	return TRUE;
}

// The AVLab only outputs YCbCr as 16-235, so Full is not a legal choice there - confirmed on
// hardware 2026-08-27, and it matches what the device reports back through 6C (values 3 and 4
// are both "(16-235)"). Mirrors CMuriSettingsDlg::OnFmtChange.
// Both device dialogs order the range combo Full(0) / Limited(1), matching PGenerator and
// the DvdoOutputRange / MuriRange keys. This dialog used to be the other way round; the flip
// inverted Apply until every reader was updated with it, so keep the two dialogs in step.
void CDvdoSettingsDlg::OnFmtChange()
{
	bool isRgb = (m_fmtCombo.GetCurSel() <= 0);
	// YCbCr is 16-235 by definition, so the device cannot output it as full range. Forcing on
	// load is deliberate - it reflects a device capability, not a user preference. Combo order
	// now matches PGenerator: Full(0) / Limited(1).
	if (!isRgb) m_rangeCombo.SetCurSel(1);		// Limited
	m_rangeCombo.EnableWindow(isRgb);
}

void CDvdoSettingsDlg::OnTest()
{
	CString com; m_comCombo.GetWindowText(com); com.Trim();
	if (com.IsEmpty()) { m_status.SetWindowText(LS(IDS_GEN_SELECT_COM_FIRST)); return; }
	m_status.SetWindowText(LS(IDS_GEN_CONNECTING));
	m_status.UpdateWindow();
	CString msg;
	bool ok;
	{ CWaitCursor wait; ok = CGDIGenerator_DvdoTestConnection(com, msg); }
	m_status.SetWindowText(msg);
	if (ok) { PersistTransport(); m_applied = TRUE; }	// see CMuriSettingsDlg::OnTest
}

void CDvdoSettingsDlg::OnApply()
{
	CString com; m_comCombo.GetWindowText(com); com.Trim();
	if (com.IsEmpty()) { m_status.SetWindowText(LS(IDS_GEN_SELECT_COM_FIRST)); return; }
	int cs  = (m_fmtCombo.GetCurSel() >= 0) ? m_fmtCombo.GetCurSel() : 0;
	int res = (m_resCombo.GetCurSel() >= 0) ? CGDIGenerator_DvdoFmtCode(m_resCombo.GetCurSel()) : 0;
	// The combo is Full(0) / Limited(1), matching PGenerator and the DvdoOutputRange key, so
	// the selection index IS the limited flag. It used to be the other way round and this line
	// was not updated with it, which inverted Apply: choosing Full set the device to Limited.
	int limited = (m_rangeCombo.GetCurSel() == 1) ? 1 : 0;
	m_status.SetWindowText(LS(IDS_GEN_CONNECTING));
	m_status.UpdateWindow();
	CString msg;
	bool ok;
	{ CWaitCursor wait; ok = CGDIGenerator_DvdoApplyOutput(com, cs, res, limited, msg); }
	if (!ok)
	{
		// Nothing is recorded (see below for what may already have reached the device). Stay
		// open - the status line is the only place this failure is reported.
		m_status.SetWindowText(msg);
		return;
	}
	// Not all-or-nothing. 61 (resolution) goes out first, in the setup open, and settles;
	// format, color space and range then follow in one AA write. If that write fails, the
	// resolution has already changed and nothing is persisted - the configuration keeps the
	// old resolution while the device shows the new one. Only reaching here records it all.
	SaveToConfig();
	m_applied = TRUE;
	EndDialog(IDOK);
}

void CDvdoSettingsDlg::SaveToConfig()
{
	CString com; m_comCombo.GetWindowText(com); com.Trim();
	GetConfig()->WriteProfileString("GDIGenerator","DvdoComPort",com);
	if (m_fmtCombo.GetCurSel() >= 0)   GetConfig()->WriteProfileInt("GDIGenerator","DvdoColorSpace",m_fmtCombo.GetCurSel());
	if (m_resCombo.GetCurSel() >= 0)   GetConfig()->WriteProfileInt("GDIGenerator","DvdoOutputFormat",CGDIGenerator_DvdoFmtCode(m_resCombo.GetCurSel()));
	// The DEVICE's range, in its own key. RGB_16_235 is HCFR's encoding and is not touched
	// here - see the note on hasSignal in BuildRuntimeLayout.
	if (m_rangeCombo.GetCurSel() >= 0)
		GetConfig()->WriteProfileInt("GDIGenerator","DvdoOutputRange", m_rangeCombo.GetCurSel());
}

// See CMuriSettingsDlg::PersistTransport.
void CDvdoSettingsDlg::PersistTransport()
{
	CString com; m_comCombo.GetWindowText(com); com.Trim();
	GetConfig()->WriteProfileString("GDIGenerator","DvdoComPort",com);
}

// See CMuriSettingsDlg::OnClose2 - leaves without writing or sending anything.
void CDvdoSettingsDlg::OnClose2() { EndDialog(IDCANCEL); }

// Same Enter-is-Apply contract as CMuriSettingsDlg::OnOK.
void CDvdoSettingsDlg::OnOK() { OnApply(); }

BOOL CGDIGenePropPage::PreTranslateMessage(MSG* pMsg)
{
	if (m_pageTip.GetSafeHwnd()) m_pageTip.RelayEvent(pMsg);
	return CPropertyPageWithHelp::PreTranslateMessage(pMsg);
}

HBRUSH CGDIGenePropPage::OnCtlColor(CDC* pDC, CWnd* pWnd, UINT nCtlColor)
{
	HBRUSH hbr = CPropertyPageWithHelp::OnCtlColor(pDC, pWnd, nCtlColor);
	if (pWnd && (pWnd->GetDlgCtrlID() == IDC_PGEN_READOUT || pWnd->GetDlgCtrlID() == IDC_MURI_READOUT || pWnd->GetDlgCtrlID() == IDC_DVDO_READOUT))
	{
		if (!m_roBrush.GetSafeHandle()) m_roBrush.CreateSolidBrush(RGB(238, 244, 251));
		pDC->SetBkColor(RGB(238, 244, 251));
		return (HBRUSH)m_roBrush.GetSafeHandle();
	}
	return hbr;
}

void CPGenSettingsDlg::OnDestroy()
{
	// Close, Escape, reboot/restart/shutdown or Apply: an address typed and read but not
	// applied is not kept; the target is the stored address again (PGenEndTry).
	CGenerator::PGenEndTry();
	if (m_addrRefreshBtn.GetSafeHwnd()) m_addrRefreshBtn.Detach();
	if (m_rebootBtn.GetSafeHwnd()) m_rebootBtn.Detach();
	if (m_restartBtn.GetSafeHwnd()) m_restartBtn.Detach();
	if (m_shutdownBtn.GetSafeHwnd()) m_shutdownBtn.Detach();
	CDialog::OnDestroy();
}

void CGDIGenePropPage::OnDestroy()
{
	// A status query may still be in flight when the sheet closes. Its worker
	// will find the window gone (IsWindow fails), delete its context, and never
	// reach On*QueryDone - which is the ONLY place these flags are cleared. The
	// page object outlives the window (it is a CGDIGenerator member), so a
	// stale flag would wedge every later Refresh at the m_*Querying early-out
	// until app restart. The orphaned worker itself is safe: every serial
	// transaction now runs under s_genSerialLock (GDIGenerator.cpp), so it
	// simply completes before the port's next user proceeds.
	m_pgenQuerying = FALSE;
	m_dvdoQuerying = FALSE;
	m_muriQuerying = FALSE;
	if (m_pgenRefreshBtn.GetSafeHwnd()) m_pgenRefreshBtn.Detach();
	CPropertyPageWithHelp::OnDestroy();
}

void CGDIGenePropPage::OnPgenRefresh()
{
	CGenerator::InvalidatePGenCache();
	QueryPGenerator();
}

void CGDIGenePropPage::ShowPgenDisconnected()
{
	m_pgenLastOk = FALSE;
	// enabled: the settings dialog holds the address (OnPgenQueryDone)
	if (m_pgenSettingsBtn.GetSafeHwnd()) m_pgenSettingsBtn.EnableWindow(TRUE);
	if (GetDlgItem(IDC_XOFFSET_EDIT)) GetDlgItem(IDC_XOFFSET_EDIT)->EnableWindow(FALSE);
	if (GetDlgItem(IDC_YOFFSET_EDIT)) GetDlgItem(IDC_YOFFSET_EDIT)->EnableWindow(FALSE);
	if (GetDlgItem(IDC_DISP_TRIP3)) GetDlgItem(IDC_DISP_TRIP3)->EnableWindow(FALSE);
	if (m_pgenReadout.GetSafeHwnd()) m_pgenReadout.SetWindowText(LS(IDS_PGEN_ST_NOTCONN));
	SetPgenReadoutDovi(FALSE);
}

// The pattern-range guidance shows exactly while the readout reports Dolby Vision. A change
// re-flows the PGenerator group; Relayout sets the range radios from m_b16_235, so a range
// clicked but not yet confirmed with OK is carried into it first. Outside the PGenerator
// output only the state is kept: the next Relayout there uses it.
void CGDIGenePropPage::SetPgenReadoutDovi(BOOL dv)
{
	if (dv == m_pgenReadoutDovi) return;
	m_pgenReadoutDovi = dv;
	if (m_nDisplayMode != DISPLAY_rPI || !GetSafeHwnd()) return;
	m_b16_235 = IsDlgButtonChecked(IDC_RGBLEVEL_RADIO2) ? TRUE : FALSE;
	Relayout();
}

void CGDIGenePropPage::OnPgenSettings()
{
	CPGenSettingsDlg dlg(this);
	dlg.m_pGenerator = m_pGenerator;
	dlg.m_startConnected = m_pgenLastOk;
	dlg.DoModal();
	// Auto-refresh the status readout after the settings dialog closes (Dominic's request):
	// - a reboot/restart/shutdown (m_action) takes the device down -> show it disconnected;
	// - otherwise refresh only when Apply actually sent a batch (m_applied) - Close/Escape with
	//   no change shouldn't blank the readout for nothing. Apply ends with a daemon restart, so
	//   pass settle=true: the query settles+retries through the restart window instead of
	//   landing on "Not connected".
	// - Apply made another address the PGenerator address, or no PGenerator was connected when
	//   the dialog opened (it may have found one): ask the address now in force.
	if (dlg.m_action != 0)
		ShowPgenDisconnected();
	else if (dlg.m_applied)
		QueryPGenerator(true);
	else if (dlg.m_addrCommitted || !m_pgenLastOk)
		QueryPGenerator();
}

void CGDIGenePropPage::OnOK()
{
	m_activeMonitorNum = m_monitorComboCtrl.GetCurSel();
	m_selectedGcastNum = m_cCastComboCtrl.GetCurSel();

	m_doScreenBlanking = (m_blankCheck.GetSafeHwnd() && m_blankCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;
	m_b10bitPGen = (m_tenBitCheck.GetSafeHwnd() && m_tenBitCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;
	m_b10bitMadvr = (m_tenBitMadvrCheck.GetSafeHwnd() && m_tenBitMadvrCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;
	m_b10bitMuri = (m_tenBitMuriCheck.GetSafeHwnd() && m_tenBitMuriCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;

	int sel = m_outputCombo.GetSafeHwnd() ? m_outputCombo.GetCurSel() : ModeToCombo(m_nDisplayMode);
	if (sel < 0) sel = 0;
	m_nDisplayMode = ComboToMode(sel);

	if (m_nDisplayMode == DISPLAY_madVR || m_nDisplayMode == DISPLAY_ccast)
		m_b16_235 = FALSE;
	else
		m_b16_235 = IsDlgButtonChecked(IDC_RGBLEVEL_RADIO2) ? TRUE : FALSE;

	if (m_nDisplayMode == DISPLAY_GDI || m_nDisplayMode == DISPLAY_GDI_Hide || m_nDisplayMode == DISPLAY_GDI_nBG)
		m_bHdr10 = IsDlgButtonChecked(IDC_ENBL_HDR) ? TRUE : FALSE;
	else
		m_bHdr10 = FALSE;

	if (m_nDisplayMode != DISPLAY_GDI)
		m_busePic = FALSE;

	// Capture the previous output range so a change can re-fire the USER Extended-range guard.
	// Default 1 = the canonical RGB_16_235 default: on a fresh install (no INI key) the dialog
	// shows 16-235 from the generator's default, so oldRange must default the same way or a real
	// 16-235 -> Full uncheck would look unchanged and skip the guard.
	// No mirroring from the device dialogs any more: RGB_16_235 is owned solely by the radios
	// above, for every generator alike.
	BOOL oldRange = GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? TRUE : FALSE;
	GetConfig()->WriteProfileInt("GDIGenerator","DisplayMode",m_nDisplayMode);
	GetConfig()->WriteProfileInt("GDIGenerator","RGB_16_235",m_b16_235);
	GetConfig()->WriteProfileInt("GDIGenerator","EnableHDR10",m_bHdr10);
	// The guard otherwise only fires on a CC-mode switch; re-run it here so flipping the
	// output range to Full after loading an Extended USER set warns instead of silently
	// clamping super-white (it no-ops unless CC mode is USER and the set is Extended).
	if ((m_b16_235 ? TRUE : FALSE) != oldRange)
		GuardCCModeOutputRange(GetConfig()->m_CCMode);
	// PGenerator output known to be in Dolby Vision (the last readout, or the state the last
	// Init or Apply left) and this OK switches to 0 - 255: the one note per session on the range
	// (CGenerator::PGenDoviFullRangeNote), information only.
	if (m_nDisplayMode == DISPLAY_rPI && oldRange && !m_b16_235)
	{
		CString note;
		if (CGenerator::PGenDoviFullRangeNote((m_pgenReadoutDovi || CGenerator::PGenDolbyVision()) ? TRUE : FALSE, FALSE, note))
			MessageBox(note, _T("PGenerator"), MB_OK | MB_ICONINFORMATION);
	}
	// Murideo output with Dolby Vision engaged or set to engage (the stored setting of the model
	// this page addresses - an engage stores it, a failed Off keeps it): the switch to 0 - 255
	// brings the combination into being, so the one note on the range is said now
	// (CGDIGenerator_MuriDvFullRangeNote), information only. The next engage - the next
	// measurement's Init - sends the full-range packet before any patch.
	if ((m_nDisplayMode == DISPLAY_MURIDEO || m_nDisplayMode == DISPLAY_SIXG) && oldRange && !m_b16_235)
	{
		CString note;
		if (CGDIGenerator_MuriDvFullRangeNote(GetConfig()->GetProfileInt("GDIGenerator", MURIKEY("MuriDolbyVision"), 0), FALSE, note, false))
			MessageBox(note, CString(CGDIGenerator_MuriModelName()), MB_ICONINFORMATION);
	}
	if (m_nDisplayMode == DISPLAY_ccast && m_castHasDevice)
	{
		// Save the selected entry's own address (item data), never a lookup by the
		// displayed name: duplicate friendly names used to save the first device.
		int cur = m_cCastComboCtrl.GetCurSel();
		if (cur != CB_ERR)
			GetConfig()->WriteProfileInt("GDIGenerator","CCastIp",(int)m_cCastComboCtrl.GetItemData(cur));
	}

	// DVDO AVLab TPG: output config (COM / resolution / colour format / device range) is owned
	// by the "DVDO settings..." dialog. Nothing is mirrored from it - HCFR's own encoding flag
	// belongs to this page's radios. Here we only persist the main-panel pattern picker.
	if (m_dvdoPatCatCombo.GetSafeHwnd() && m_dvdoPatCombo.GetSafeHwnd() && m_dvdoPatCatCombo.GetCurSel() >= 0 && m_dvdoPatCombo.GetCurSel() >= 0)
		GetConfig()->WriteProfileInt("GDIGenerator","DvdoPatternCode",CGDIGenerator_DvdoPatCode(m_dvdoPatCatCombo.GetCurSel(), m_dvdoPatCombo.GetCurSel()));

	// Murideo Seven-G: output config (IP/transport/resolution/colour space/device range) is
	// saved by the Settings dialog and not mirrored here; we only persist the selected pattern.
	if (m_muriPatGrpCombo.GetSafeHwnd() && m_muriPatCombo.GetSafeHwnd() && m_muriPatGrpCombo.GetCurSel() >= 0 && m_muriPatCombo.GetCurSel() >= 0)
	{
		int pg = m_muriPatGrpCombo.GetCurSel(), pi = m_muriPatCombo.GetCurSel();
		GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriPatternId"), CGDIGenerator_MuriPatId(pg, pi));
		GetConfig()->WriteProfileInt("GDIGenerator",MURIKEY("MuriPatternBer"), CGDIGenerator_MuriPatBer(pg, pi));	// bank, so restore/Show pick the right one (ids collide across banks)
	}

	// Murideo SEVEN-G / SIX-G: the black on screen between measurements is one HCFR sent ("Patterns
	// off", a settings Apply), in the stored pattern range. A range changed here leaves it in the old
	// range (a raised floor on a full-range display) until something redraws it, so it is sent again
	// in the new one - after RGB_16_235 is written above, which MuriSendBlackKnown reads. The rule is
	// libHCFR/MurideoIdleBlack.h (T95):
	//  - only when the page's status readout ANSWERED during this page's life for this model and
	//    transport (m_muriReadoutOk): OK never opens a connection that has not worked. Accepted
	//    trade-off: a unit that answered while the page was open and was switched off before OK
	//    costs this send's timeouts once. Without a readout in this page session nothing is sent.
	//  - never while HCFR holds Dolby Vision engaged: that black's range belongs to the packet sent
	//    at the engage, and the note above says the range takes effect at the next engage.
	//  - not over a built-in pattern this page's "Show pattern" put up (m_muriPatternShown). A
	//    pattern shown in an earlier page session, or from the device itself, is not known here and
	//    is replaced by black.
	// A failed send is silent: a device-transcript note, and OK still closes the page.
	{
		const bool rangeChanged = (m_b16_235 ? TRUE : FALSE) != oldRange;
		const bool isMuri = (m_nDisplayMode == DISPLAY_MURIDEO || m_nDisplayMode == DISPLAY_SIXG);
		const bool answered = isMuri && MuriReadoutAnsweredFor(m_nDisplayMode == DISPLAY_SIXG ? 1 : 0);
		// The lock-taking Dolby Vision check only when it can change the answer.
		const bool dv = rangeChanged && answered && CGDIGenerator_MuriDvEngagedAny();
		if (MurideoIdleBlack::ShouldResend(rangeChanged, m_nDisplayMode, answered, dv, m_muriPatternShown != FALSE))
		{
			bool net; CString ip, com; MuriXport(net, ip, com);
			CString msg;
			bool ok;
			{ CWaitCursor wait; ok = CGDIGenerator_MuriPatternsOff(net, ip, com, msg); }
			CGDIGenerator_MuriTraceNote(ok ? CString(_T("generator page OK: pattern range changed; idle black re-sent in the new range"))
			                               : _T("generator page OK: pattern range changed; the idle black could not be re-sent (") + msg + _T(")"));
		}
	}

	if (GetConfig()->m_GammaOffsetType == 5 || GetConfig()->m_GammaOffsetType == 8 || GetConfig()->m_GammaOffsetType == 9)
		m_Intensity = 100;

	GetConfig()->m_isModified = true;
	GetConfig()->ApplySettings(FALSE);
	GetConfig()->m_isModified = false;
	CPropertyPageWithHelp::OnOK();
}

BOOL CGDIGenePropPage::OnSetActive()
{
	// Refresh the monitor list so hot-plugged displays appear.
	if (m_pGenerator)
		m_pGenerator->GetMonitorList();

	m_monitorComboCtrl.ResetContent();
	for(int i=0;i<m_monitorNameArray.GetSize();i++)
		m_monitorComboCtrl.AddString(m_monitorNameArray[i]);

	if( m_activeMonitorNum < m_monitorComboCtrl.GetCount() )
		m_monitorComboCtrl.SetCurSel(m_activeMonitorNum);
	else
		m_monitorComboCtrl.SetCurSel(0);

	if (m_outputCombo.GetSafeHwnd())
		m_outputCombo.SetCurSel(ModeToCombo(m_nDisplayMode));

	Relayout();
	if (m_outputCombo.GetSafeHwnd() && ComboToMode(m_outputCombo.GetCurSel()) == DISPLAY_rPI)
		QueryPGenerator();
	return CPropertyPageWithHelp::OnSetActive();
}

// Refill the specific-pattern dropdown for the given category, preserving nothing.
void CGDIGenePropPage::PopulateDvdoPatternCombo(int cat)
{
	if (!m_dvdoPatCombo.GetSafeHwnd()) return;
	m_dvdoPatCombo.ResetContent();
	int n = CGDIGenerator_DvdoPatCountInCat(cat);
	for (int i = 0; i < n; ++i) m_dvdoPatCombo.AddString(CString(CGDIGenerator_DvdoPatName(cat, i)));
	if (n > 0) m_dvdoPatCombo.SetCurSel(0);
}

void CGDIGenePropPage::OnDvdoCatChange()
{
	int cat = m_dvdoPatCatCombo.GetSafeHwnd() ? m_dvdoPatCatCombo.GetCurSel() : 0;
	if (cat < 0) cat = 0;
	PopulateDvdoPatternCombo(cat);
}

// Send the selected built-in pattern (command 80) to the TPG right now.
void CGDIGenePropPage::OnDvdoShow()
{
	CString com = GetConfig()->GetProfileString("GDIGenerator","DvdoComPort","");	// owned by the settings dialog
	if (com.IsEmpty()) { m_dvdoStatus.SetWindowText(LS(IDS_GEN_SET_DVDO_COM_SETTINGS)); return; }
	int fmt = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputFormat",0);
	int cat = m_dvdoPatCatCombo.GetSafeHwnd() ? m_dvdoPatCatCombo.GetCurSel() : 0; if (cat < 0) cat = 0;
	int pi  = m_dvdoPatCombo.GetSafeHwnd() ? m_dvdoPatCombo.GetCurSel() : 0; if (pi < 0) pi = 0;
	int code = CGDIGenerator_DvdoPatCode(cat, pi);

	m_dvdoStatus.SetWindowText(LS(IDS_GEN_SENDING_PATTERN));
	CString msg;
	CGDIGenerator_DvdoShowPattern(com, fmt, code, msg);
	m_dvdoStatus.SetWindowText(msg);
}

// Turn built-in patterns off: maps to 80=35 (full-black field, keeps the TPG armed) - never
// 80=0, which disarms it; the next AA/AF patch then displays normally.
void CGDIGenePropPage::OnDvdoOff()
{
	CString com = GetConfig()->GetProfileString("GDIGenerator","DvdoComPort","");
	if (com.IsEmpty()) { m_dvdoStatus.SetWindowText(LS(IDS_GEN_SET_DVDO_COM_SETTINGS)); return; }
	int fmt = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputFormat",0);

	CString msg;
	CGDIGenerator_DvdoShowPattern(com, fmt, 0 /*Off*/, msg);
	m_dvdoStatus.SetWindowText(msg);
}

// Live status readout: query the TPG (name/firmware/resolution) and show it PGenerator-style.
// Threaded DVDO status query (mirrors QueryPGenerator / PgenQueryThread) so the serial
// round-trip never freezes the UI. Inputs are captured on the UI thread; the worker calls
// the (blocking) readout query and posts the formatted text back to OnDvdoQueryDone.
struct DvdoQueryCtx { HWND hwnd; CString com; int cs; BOOL lim; CString text; };

static UINT AFX_CDECL DvdoQueryThread(LPVOID p)
{
	DvdoQueryCtx* c = (DvdoQueryCtx*)p;
	CString ro;
	BOOL ok = CGDIGenerator_DvdoQueryReadout(c->com, c->cs, c->lim != 0, ro) && !ro.IsEmpty();
	c->text = ok ? ro : (ro.IsEmpty() ? LSf(IDS_GEN_NO_RESPONSE_FROM, c->com) : ro);
	if (!(c->hwnd && IsWindow(c->hwnd) && ::PostMessage(c->hwnd, WM_DVDO_QUERY_DONE, 0, (LPARAM)c)))
		delete c;
	return 0;
}

void CGDIGenePropPage::RefreshDvdoStatus()
{
	if (!m_dvdoReadout.GetSafeHwnd()) return;
	if (m_dvdoQuerying) return;		// a query is already in flight (see OnDvdoQueryDone)
	int tabs = 96; m_dvdoReadout.SendMessage(EM_SETTABSTOPS, 1, (LPARAM)&tabs);	// align the value column
	CString com = GetConfig()->GetProfileString("GDIGenerator","DvdoComPort","");	// owned by the settings dialog
	if (com.IsEmpty()) { m_dvdoReadout.SetWindowText(LS(IDS_GEN_DVDO_READOUT_HINT)); return; }
	DvdoQueryCtx* c = new DvdoQueryCtx;
	c->hwnd = GetSafeHwnd();
	c->com  = com;
	c->cs   = GetConfig()->GetProfileInt("GDIGenerator","DvdoColorSpace",0);
	// The DEVICE's range, not HCFR's encoding: this row is labelled "(configured)" and is the
	// fallback shown when 6C does not answer, so feeding it m_b16_235 made it report the page
	// radios as though they were the device's setting.
	c->lim  = (GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputRange",
		GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? 1 : 0) != 0);
	m_dvdoQuerying = TRUE;
	m_dvdoReadout.SetWindowText(LS(IDS_GEN_QUERYING));
	// If the worker never starts, clear the guard and free the ctx here - otherwise
	// m_dvdoQuerying stays TRUE (only OnDvdoQueryDone clears it) and every later
	// Refresh returns early, wedging the panel on "Querying...".
	if (!AfxBeginThread(DvdoQueryThread, c))
	{
		m_dvdoQuerying = FALSE; delete c;
		m_dvdoReadout.SetWindowText(LS(IDS_GEN_QUERY_START_FAIL));
	}
	else
	{
		// The worker owns s_dvdoPort until it posts WM_DVDO_QUERY_DONE - lock out the controls
		// that also drive the port so a click can't interleave a write, or close the handle,
		// mid-query. Re-enabled in OnDvdoQueryDone.
		if (m_dvdoShowBtn.GetSafeHwnd())     m_dvdoShowBtn.EnableWindow(FALSE);
		if (m_dvdoOffBtn.GetSafeHwnd())      m_dvdoOffBtn.EnableWindow(FALSE);
		if (m_dvdoSettingsBtn.GetSafeHwnd()) m_dvdoSettingsBtn.EnableWindow(FALSE);
	}
}

LRESULT CGDIGenePropPage::OnDvdoQueryDone(WPARAM, LPARAM lp)
{
	DvdoQueryCtx* c = (DvdoQueryCtx*)lp;
	m_dvdoQuerying = FALSE;
	if (m_dvdoShowBtn.GetSafeHwnd())     m_dvdoShowBtn.EnableWindow(TRUE);		// re-enable the port-sharing controls
	if (m_dvdoOffBtn.GetSafeHwnd())      m_dvdoOffBtn.EnableWindow(TRUE);
	if (m_dvdoSettingsBtn.GetSafeHwnd()) m_dvdoSettingsBtn.EnableWindow(TRUE);
	if (m_dvdoReadout.GetSafeHwnd()) m_dvdoReadout.SetWindowText(c->text);
	delete c;
	return 0;
}

void CGDIGenePropPage::OnDvdoRefresh() { RefreshDvdoStatus(); }

void CGDIGenePropPage::OnDvdoSettings()
{
	CDvdoSettingsDlg dlg(this);
	dlg.DoModal();
	// m_applied, not the return code: Detect and a partial Apply both change the device
	// and the configuration while leaving the dialog open, so the user can then Close it.
	if (dlg.m_applied)
	{
		// No RGB_16_235 sync: the dialog owns the DEVICE range only, and re-reading the key
		// here would overwrite an unsaved radio change the user just made on this page.
		RefreshDvdoStatus();
	}
}

// ---- Murideo Seven-G handlers ------------------------------------------------
void CGDIGenePropPage::PopulateMuriPatCombo(int grp)
{
	if (!m_muriPatCombo.GetSafeHwnd()) return;
	m_muriPatCombo.ResetContent();
	int n = CGDIGenerator_MuriPatCount(grp);
	for (int i = 0; i < n; ++i) m_muriPatCombo.AddString(CString(CGDIGenerator_MuriPatName(grp, i)));
	if (n > 0) m_muriPatCombo.SetCurSel(0);
}

void CGDIGenePropPage::OnMuriPatGrpChange()
{
	int g = m_muriPatGrpCombo.GetSafeHwnd() ? m_muriPatGrpCombo.GetCurSel() : 0; if (g < 0) g = 0;
	PopulateMuriPatCombo(g);
}

// Transport now lives in the Settings dialog; read it from config so Show/Refresh use it.
void CGDIGenePropPage::MuriXport(bool& useNet, CString& ip, CString& com)
{
	useNet = CGDIGenerator_MuriModel() == 0 && GetConfig()->GetProfileInt("GDIGenerator",MURIKEY("MuriUseNetwork"),1) != 0;	// the SIX-G is serial only
	ip = GetConfig()->GetProfileString("GDIGenerator",MURIKEY("MuriIp"),"");
	com = GetConfig()->GetProfileString("GDIGenerator",MURIKEY("MuriComPort"),"");
}

// Open the Murideo output-settings dialog; on OK reflect the new range + status.
void CGDIGenePropPage::OnMuriSettings()
{
	CMuriSettingsDlg dlg(this);
	// IDOK only from an Apply that succeeded; it may have ended on a black. The page cannot tell
	// whether anything landed, so a built-in pattern shown from here is no longer taken as up.
	if (dlg.DoModal() == IDOK)
		m_muriPatternShown = FALSE;
	// Detect or Apply may have adopted another transport or address: the last readout was not of it.
	if (!MuriReadoutAnsweredFor(CGDIGenerator_MuriModel()))
		m_muriReadoutOk = FALSE;
	if (dlg.m_applied)		// see CGDIGenePropPage::OnDvdoSettings
	{
		// No RGB_16_235 sync - see CGDIGenePropPage::OnDvdoSettings.
		// Bit-depth may have changed: recompute the page's 10-bit-levels flag so the
		// reference grid matches what we'll send (see RefreshUse10bitLevels).
		GetConfig()->RefreshUse10bitLevels();
		SyncMuri10bitCheck();
		RefreshMuriStatus();
	}
}

void CGDIGenePropPage::OnMuriEdid()
{
	CMuriEdidDlg dlg(this);
	dlg.DoModal();
}

void CGDIGenePropPage::OnSixGSurvey()
{
	CSixGSurveyDlg dlg(this);
	dlg.DoModal();
}

// ---- SIX-G pattern survey dialog ---------------------------------------------
namespace
{
	const int kSurveyLastId = 127;		// the catalog's Unlisted range ends here

	CString SurveyCsvField(CString s)
	{
		s.Replace(_T("\""), _T("\"\""));
		return _T("\"") + s + _T("\"");
	}
}

CSixGSurveyDlg::CSixGSurveyDlg(CWnd* pParent) : CDialog(CSixGSurveyDlg::IDD, pParent), m_id(0), m_ack(-1), m_readBack(-1), m_busy(false), m_stop(false), m_blackSent(false) {}

BEGIN_MESSAGE_MAP(CSixGSurveyDlg, CDialog)
	ON_BN_CLICKED(IDC_SIXG_SURVEY_BACK, OnBack)
	ON_BN_CLICKED(IDC_SIXG_SURVEY_RECORD, OnRecord)
	ON_BN_CLICKED(IDC_SIXG_SURVEY_CLOSE, OnClose2)
END_MESSAGE_MAP()

BOOL CSixGSurveyDlg::OnInitDialog()
{
	CDialog::OnInitDialog();
	SetWindowText(LS(IDS_GEN_SIXG_SURVEY_TITLE));
	DlgMap M; M.h = GetSafeHwnd();
	CFont* font = GetParent() ? GetParent()->GetFont() : GetFont();

	// The rows land beside ColorHCFR.log, one file per survey.
	CString log(GetConfig()->m_logFileName);
	int slash = log.ReverseFind('\\');
	m_csvPath = (slash >= 0 ? log.Left(slash + 1) : CString()) + CTime::GetCurrentTime().Format(_T("SixG-pattern-survey-%Y%m%d-%H%M%S.csv"));
	m_com = GetConfig()->GetProfileString("GDIGenerator", MURIKEY("MuriComPort"), "");

	const int X = 8, W = 236;
	int y = 8;
	CString help; help.Format(LS(IDS_GEN_SIXG_SURVEY_HELP), (LPCTSTR)m_csvPath);
	{ CPoint p = M.at(X, y); m_help.Create(help, WS_CHILD | WS_VISIBLE | SS_LEFT, CRect(p.x, p.y, p.x + M.w(W), p.y + M.ht(40)), this); m_help.SetFont(font); }
	y += 44;
	{ CPoint p = M.at(X, y); m_status.Create(_T(""), WS_CHILD | WS_VISIBLE | SS_LEFT, CRect(p.x, p.y, p.x + M.w(W), p.y + M.ht(18)), this, IDC_SIXG_SURVEY_STATUS); m_status.SetFont(font); }
	y += 22;
	{ CPoint p = M.at(X, y + 2); m_lblName.Create(LS(IDS_GEN_SIXG_SURVEY_ONSCREEN), WS_CHILD | WS_VISIBLE, CRect(p.x, p.y, p.x + M.w(56), p.y + M.ht(9)), this); m_lblName.SetFont(font); }
	{ CPoint p = M.at(X + 60, y); m_name.Create(WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, CRect(p.x, p.y, p.x + M.w(W - 60), p.y + M.ht(12)), this, IDC_SIXG_SURVEY_NAME); m_name.SetFont(font); }
	y += 18;
	{ CPoint p = M.at(X, y); m_skipCheck.Create(LS(IDS_GEN_SIXG_SURVEY_SKIP), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, CRect(p.x, p.y, p.x + M.w(W), p.y + M.ht(10)), this, IDC_SIXG_SURVEY_SKIP); m_skipCheck.SetFont(font); m_skipCheck.SetCheck(BST_CHECKED); }
	y += 18;
	{ CPoint p = M.at(X, y); m_backBtn.Create(LS(IDS_GEN_SIXG_SURVEY_BACK), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(54), p.y + M.ht(14)), this, IDC_SIXG_SURVEY_BACK); m_backBtn.SetFont(font); }
	{ CPoint p = M.at(X + 60, y); m_recordBtn.Create(LS(IDS_GEN_SIXG_SURVEY_RECORD), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, CRect(p.x, p.y, p.x + M.w(90), p.y + M.ht(14)), this, IDC_SIXG_SURVEY_RECORD); m_recordBtn.SetFont(font); }
	{ CPoint p = M.at(X + W - 54, y); m_closeBtn.Create(LS(IDS_GEN_CLOSE), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, CRect(p.x, p.y, p.x + M.w(54), p.y + M.ht(14)), this, IDC_SIXG_SURVEY_CLOSE); m_closeBtn.SetFont(font); }
	int bottomY = y + 22;

	// Hide the reused IDD_PGEN_SETTINGS shell buttons (this dialog has its own).
	if (GetDlgItem(IDOK))     GetDlgItem(IDOK)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDCANCEL)) GetDlgItem(IDCANCEL)->ShowWindow(SW_HIDE);
	if (GetDlgItem(IDHELP))   GetDlgItem(IDHELP)->ShowWindow(SW_HIDE);
	{
		CRect wr, cr; GetWindowRect(&wr); GetClientRect(&cr);
		int bW = wr.Width() - cr.Width(), bH = wr.Height() - cr.Height();
		SetWindowPos(NULL, 0, 0, M.w(X + W + 8) + bW, M.ht(bottomY) + bH, SWP_NOMOVE | SWP_NOZORDER);
		CenterWindow();
	}

	if (m_com.IsEmpty())
	{
		m_status.SetWindowText(LS(IDS_GEN_SELECT_COM_FIRST));
		m_backBtn.EnableWindow(FALSE); m_recordBtn.EnableWindow(FALSE);
		return TRUE;
	}
	ShowId(0, false);
	m_name.SetFocus();
	return FALSE;		// focus set explicitly
}

// The catalog's name for an id, empty for the by-number Unlisted rows.
CString CSixGSurveyDlg::CatalogName(int id)
{
	int gi = 0, ii = 0;
	if (!CGDIGenerator_MuriFindPat(id, 0, gi, ii)) return CString();
	if (CString(CGDIGenerator_MuriPatGroupName(gi)) == _T("Unlisted")) return CString();
	return CString(CGDIGenerator_MuriPatName(gi, ii));
}

void CSixGSurveyDlg::AppendRow(const CString& observed)
{
	bool fresh = (GetFileAttributes(m_csvPath) == INVALID_FILE_ATTRIBUTES);
	FILE* f = NULL;
	if (fopen_s(&f, (LPCSTR)m_csvPath, "ab") != 0 || !f) return;
	if (fresh) fputs("id,hex,ack,readback,catalog_name,observed\r\n", f);
	CString line;
	line.Format(_T("%d,0x%02X,%d,%d,%s,%s\r\n"), m_id, m_id, m_ack, m_readBack,
		(LPCTSTR)SurveyCsvField(CatalogName(m_id)), (LPCTSTR)SurveyCsvField(observed));
	fputs((LPCSTR)line, f);
	fclose(f);
}

// Shows id; walking forward with the skip box ticked, ids the device refuses are recorded
// as rejected and passed over, so the tester is only asked about patterns that exist.
void CSixGSurveyDlg::ShowId(int id, bool skipRejectedForward)
{
	CWaitCursor wait;
	// Each step takes about a second, and a device that rejects every id is walked to the
	// last one: the window stays alive meanwhile (messages are pumped), the status line
	// names the id being passed over, Record and Back are off, and Close or Esc stops the
	// walk at the id it has reached.
	m_busy = true; m_stop = false;
	m_recordBtn.EnableWindow(FALSE); m_backBtn.EnableWindow(FALSE);
	for (;;)
	{
		m_id = id;
		CString dvMsg;
		if (!CGDIGenerator_SixGSurveyStep(m_com, id, m_ack, m_readBack, &dvMsg))
		{
			if (!dvMsg.IsEmpty())		// the generator would not leave Dolby Vision: say so, once
			{
				m_status.SetWindowText(dvMsg);
				m_busy = false; m_recordBtn.EnableWindow(TRUE); m_backBtn.EnableWindow(m_id > 0);
				MessageBox(dvMsg, CString(CGDIGenerator_MuriModelName()), MB_ICONERROR);
				return;
			}
			CString s; s.Format(LS(IDS_GEN_MURI_NO_RESPOND), (LPCTSTR)m_com);
			m_status.SetWindowText(s);
			m_busy = false; m_recordBtn.EnableWindow(TRUE); m_backBtn.EnableWindow(m_id > 0);
			return;
		}
		if (skipRejectedForward && m_ack > 0 && m_skipCheck.GetCheck() == BST_CHECKED && id < kSurveyLastId)
		{
			AppendRow(_T("(rejected)"));
			{
				CString ackText, rb, s;
				ackText.Format(LS(IDS_GEN_SIXG_SURVEY_REJECTED), m_ack);
				if (m_readBack >= 0) rb.Format(_T("%d"), m_readBack); else rb = _T("?");
				s.Format(LS(IDS_GEN_SIXG_SURVEY_STATUS), m_id, m_id, (LPCTSTR)ackText, (LPCTSTR)rb);
				m_status.SetWindowText(s);
			}
			MSG msg;
			while (::PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
				if (!IsDialogMessage(&msg)) { ::TranslateMessage(&msg); ::DispatchMessage(&msg); }
			if (m_stop)
			{
				m_busy = false;
				EndOnBlack(IDOK);
				return;
			}
			id++;
			continue;
		}
		break;
	}
	m_busy = false;
	m_recordBtn.EnableWindow(TRUE);
	CString ackText;
	if (m_ack == 0) ackText = LS(IDS_GEN_SIXG_SURVEY_ACCEPTED);
	else if (m_ack > 0) ackText.Format(LS(IDS_GEN_SIXG_SURVEY_REJECTED), m_ack);
	else ackText = LS(IDS_GEN_SIXG_SURVEY_NOACK);
	CString rb; if (m_readBack >= 0) rb.Format(_T("%d"), m_readBack); else rb = _T("?");
	CString s; s.Format(LS(IDS_GEN_SIXG_SURVEY_STATUS), m_id, m_id, (LPCTSTR)ackText, (LPCTSTR)rb);
	m_status.SetWindowText(s);
	m_name.SetWindowText(CatalogName(m_id));		// confirm or correct the documented name
	m_name.SetSel(0, -1);
	m_backBtn.EnableWindow(m_id > 0);
}

void CSixGSurveyDlg::OnRecord()
{
	CString observed; m_name.GetWindowText(observed); observed.Trim();
	AppendRow(observed);
	if (m_id >= kSurveyLastId)
	{
		CString s; s.Format(LS(IDS_GEN_SIXG_SURVEY_DONE), (LPCTSTR)m_csvPath);
		m_status.SetWindowText(s);
		m_recordBtn.EnableWindow(FALSE);
		return;
	}
	ShowId(m_id + 1, true);
	m_name.SetFocus();
}

void CSixGSurveyDlg::OnBack()
{
	if (m_id > 0) ShowId(m_id - 1, false);
	m_name.SetFocus();
}

void CSixGSurveyDlg::OnOK() { if (!m_busy) OnRecord(); }
// While ids are being passed over, Close and Esc only ask the walk to stop: it ends the
// dialog itself, after the step in hand, so nothing is torn down under the loop.
void CSixGSurveyDlg::OnClose2() { if (m_busy) m_stop = true; else EndOnBlack(IDOK); }
void CSixGSurveyDlg::OnCancel() { if (m_busy) m_stop = true; else EndOnBlack(IDCANCEL); }

// Every way out of the survey ends on black (unattended-OLED rule): the black the panel's
// "Patterns off" sends (CGDIGenerator_MuriPatternsOff, which takes the generator lock and sends
// the Dolby Vision black instead while the device is engaged), once. A black that cannot be sent
// does not keep the dialog open; the device transcript says so.
void CSixGSurveyDlg::EndOnBlack(int result)
{
	if (!m_blackSent && !m_com.IsEmpty())
	{
		m_blackSent = true;
		CString msg;
		bool ok;
		{ CWaitCursor wait; ok = CGDIGenerator_MuriPatternsOff(false, CString(), m_com, msg); }
		if (!ok)
			CGDIGenerator_MuriTraceNote(_T("survey: the closing black could not be sent (") + msg + _T(")"));
	}
	EndDialog(result);
}



// Threaded Murideo status query (mirrors QueryPGenerator) so the HTTP round-trip (up to a
// multi-second timeout) never freezes the UI. Serial mode has no HTTP readback, so it stays
// synchronous/instant. AWAITING HW VALIDATION next session (network path unchanged in effect).
struct MuriQueryCtx { HWND hwnd; bool net; CString ip; CString com; CString text; bool ok; int model; };

static UINT AFX_CDECL MuriQueryThread(LPVOID p)
{
	MuriQueryCtx* c = (MuriQueryCtx*)p;
	CString ro;
	if (c->net)
	{
		BOOL ok = CGDIGenerator_MuriQueryReadout(c->ip, ro) && !ro.IsEmpty();
		c->ok = ok != FALSE;
		// Report the address actually in use: a settings dialog that was only Closed records an
		// intention, and the session is still on the previous address.
		CString live = CGDIGenerator_MuriActiveIp(); if (live.IsEmpty()) live = c->ip;
		c->text = ok ? (LS(IDS_GEN_IP_ADDRESS) + _T("\t") + live + _T("\r\n") + ro)
		             : LSf(IDS_GEN_NO_RESPONSE_FROM, live);
	}
	else
	{
		BOOL ok = CGDIGenerator_MuriQueryReadoutSerial(c->com, ro) && !ro.IsEmpty();
		c->ok = ok != FALSE;
		// See the network branch above - show the port actually in use.
		CString live = CGDIGenerator_MuriActivePort(); if (live.IsEmpty()) live = c->com;
		c->text = ok ? (LS(IDS_GEN_COM_PORT) + _T("\t") + live + _T("\r\n") + ro)
		             : LSf(IDS_GEN_NO_RESPONSE_ON, live);
	}
	if (!(c->hwnd && IsWindow(c->hwnd) && ::PostMessage(c->hwnd, WM_MURI_QUERY_DONE, 0, (LPARAM)c)))
		delete c;
	return 0;
}

void CGDIGenePropPage::RefreshMuriStatus()
{
	if (!m_muriReadout.GetSafeHwnd()) return;
	if (m_muriQuerying) return;		// a query is already in flight (see OnMuriQueryDone)
	// Tab stop so the value column aligns (matches the PGenerator readout).
	int tabs = 80; m_muriReadout.SendMessage(EM_SETTABSTOPS, 1, (LPARAM)&tabs);
	bool net; CString ip, com; MuriXport(net, ip, com);
	if (net && ip.IsEmpty())  { m_muriReadoutOk = FALSE; m_muriReadout.SetWindowText(LS(IDS_GEN_MURI_IP_HINT)); return; }
	if (!net && com.IsEmpty()) { m_muriReadoutOk = FALSE; m_muriReadout.SetWindowText(LS(IDS_GEN_MURI_COM_HINT)); return; }
	MuriQueryCtx* c = new MuriQueryCtx;
	c->hwnd = GetSafeHwnd();
	c->net  = net;
	c->ip   = ip;
	c->com  = com;
	c->ok   = false;
	c->model = CGDIGenerator_MuriModel();
	m_muriQuerying = TRUE;
	m_muriReadout.SetWindowText(LS(IDS_GEN_QUERYING));
	// If the worker never starts, clear the guard and free the ctx here - otherwise
	// m_muriQuerying stays TRUE (only OnMuriQueryDone clears it) and every later
	// Refresh returns early, wedging the panel on "Querying...".
	if (!AfxBeginThread(MuriQueryThread, c))
	{
		m_muriQuerying = FALSE; delete c;
		m_muriReadout.SetWindowText(LS(IDS_GEN_QUERY_START_FAIL));
	}
	else
	{
		// Lock out the controls that also drive s_muriPort (serial) / the device while the
		// worker queries, so a click can't interleave with it. Re-enabled in OnMuriQueryDone.
		if (m_muriShowBtn.GetSafeHwnd())     m_muriShowBtn.EnableWindow(FALSE);
		if (m_muriOffBtn.GetSafeHwnd())      m_muriOffBtn.EnableWindow(FALSE);
		if (m_muriSettingsBtn.GetSafeHwnd()) m_muriSettingsBtn.EnableWindow(FALSE);
		if (m_muriEdidBtn.GetSafeHwnd())     m_muriEdidBtn.EnableWindow(FALSE);
	}
}

LRESULT CGDIGenePropPage::OnMuriQueryDone(WPARAM, LPARAM lp)
{
	MuriQueryCtx* c = (MuriQueryCtx*)lp;
	m_muriQuerying = FALSE;
	// What the idle black at OK goes on (see OnOK): answered or not, for this model and transport.
	m_muriReadoutOk = c->ok ? TRUE : FALSE;
	m_muriReadoutModel = c->model;
	m_muriReadoutNet = c->net;
	m_muriReadoutIp = c->ip;
	m_muriReadoutCom = c->com;
	if (m_muriShowBtn.GetSafeHwnd())     m_muriShowBtn.EnableWindow(TRUE);		// re-enable the port-sharing controls
	if (m_muriOffBtn.GetSafeHwnd())      m_muriOffBtn.EnableWindow(TRUE);
	if (m_muriSettingsBtn.GetSafeHwnd()) m_muriSettingsBtn.EnableWindow(TRUE);
	if (m_muriEdidBtn.GetSafeHwnd())     m_muriEdidBtn.EnableWindow(TRUE);
	if (m_muriReadout.GetSafeHwnd()) m_muriReadout.SetWindowText(c->text);
	delete c;
	return 0;
}

void CGDIGenePropPage::OnMuriRefresh() { RefreshMuriStatus(); }

// The last readout answered, and it was of this model and of the transport and address the
// settings now name (MuriXport) - the ones "Patterns off" uses.
bool CGDIGenePropPage::MuriReadoutAnsweredFor(int model)
{
	if (!m_muriReadoutOk || m_muriReadoutModel != model) return false;
	bool net; CString ip, com; MuriXport(net, ip, com);
	if (net != m_muriReadoutNet) return false;
	return net ? (ip.CompareNoCase(m_muriReadoutIp) == 0) : (com.CompareNoCase(m_muriReadoutCom) == 0);
}

void CGDIGenePropPage::OnMuriShow()
{
	bool net; CString ip, com; MuriXport(net, ip, com);
	if (net && ip.IsEmpty()) { m_muriStatus.SetWindowText(LS(IDS_GEN_ENTER_MURI_IP_FIRST)); return; }
	if (!net && com.IsEmpty()) { m_muriStatus.SetWindowText(LS(IDS_GEN_SET_MURI_COM_SETTINGS)); return; }
	int pg = m_muriPatGrpCombo.GetSafeHwnd() ? m_muriPatGrpCombo.GetCurSel() : 0; if (pg < 0) pg = 0;
	int pi = m_muriPatCombo.GetSafeHwnd() ? m_muriPatCombo.GetCurSel() : 0; if (pi < 0) pi = 0;
	int patternId = CGDIGenerator_MuriPatId(pg, pi);
	int patternBer = CGDIGenerator_MuriPatBer(pg, pi);
	CString msg;
	bool ok = CGDIGenerator_MuriShowPattern(net, ip, com, patternId, patternBer, msg);
	if (ok) { CString pn; m_muriPatCombo.GetLBText(pi, pn); m_muriStatus.SetWindowText(LS(IDS_GEN_SHOWING) + pn); }
	else m_muriStatus.SetWindowText(msg);		// show the HTTP diagnostic only on failure
	if (ok) m_muriPatternShown = TRUE;		// OnOK does not replace it with black
}

// Take the screen back from a built-in pattern: a full black patch, since the device has no
// pattern-off command (see CGDIGenerator_MuriPatternsOff). Mirrors OnDvdoOff.
void CGDIGenePropPage::OnMuriOff()
{
	bool net; CString ip, com; MuriXport(net, ip, com);
	if (net && ip.IsEmpty()) { m_muriStatus.SetWindowText(LS(IDS_GEN_ENTER_MURI_IP_FIRST)); return; }
	if (!net && com.IsEmpty()) { m_muriStatus.SetWindowText(LS(IDS_GEN_SET_MURI_COM_SETTINGS)); return; }
	CString msg;
	bool ok;
	{ CWaitCursor wait; ok = CGDIGenerator_MuriPatternsOff(net, ip, com, msg); }
	if (ok) m_muriStatus.SetWindowText(LS(IDS_GEN_PATTERNS_OFF) + LS(IDS_GEN_TEST_OFF_BLACK));	// "Patterns off (off = full black)"
	else m_muriStatus.SetWindowText(msg);
	if (ok) m_muriPatternShown = FALSE;
}

BOOL CGDIGenePropPage::OnKillActive()
{
	m_activeMonitorNum = m_monitorComboCtrl.GetCurSel();

	if (m_outputCombo.GetSafeHwnd())
	{
		int s = m_outputCombo.GetCurSel();
		if (s >= 0) m_nDisplayMode = ComboToMode(s);
	}

	m_b16_235  = IsDlgButtonChecked(IDC_RGBLEVEL_RADIO2) ? TRUE : FALSE;
	m_bHdr10   = IsDlgButtonChecked(IDC_ENBL_HDR) ? TRUE : FALSE;
	m_madVR_HDR = IsDlgButtonChecked(IDC_MADVR_HDR) ? TRUE : FALSE;
	m_doScreenBlanking = (m_blankCheck.GetSafeHwnd() && m_blankCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;
	m_b10bitPGen = (m_tenBitCheck.GetSafeHwnd() && m_tenBitCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;
	m_b10bitMadvr = (m_tenBitMadvrCheck.GetSafeHwnd() && m_tenBitMadvrCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;
	m_b10bitMuri = (m_tenBitMuriCheck.GetSafeHwnd() && m_tenBitMuriCheck.GetCheck() == BST_CHECKED) ? TRUE : FALSE;

	return CPropertyPageWithHelp::OnKillActive();
}

void CGDIGenePropPage::OnTestOverlay()
{
	CFullScreenWindow	OverlayWnd ( TRUE );

	m_activeMonitorNum=m_monitorComboCtrl.GetCurSel();

	OverlayWnd.MoveToMonitor(m_monitorHandle[m_activeMonitorNum]);

	if ( OverlayWnd.m_nDisplayMode == DISPLAY_OVERLAY )
		OverlayWnd.DisplayRGBColor ( ColorRGBDisplay(0.5), TRUE );

	if ( OverlayWnd.m_nDisplayMode == DISPLAY_OVERLAY )
		MessageBox ( "Overlay window created (small gray rectangle on top-right). You can use advanced display properties to change settings.\r\nClick OK to close overlay window.", "Overlay", MB_OK | MB_ICONINFORMATION );
	else
		MessageBox ( "An error occured during Overlay creation.", "Overlay", MB_OK | MB_ICONHAND );
}

void CGDIGenePropPage::OnDropdownMonitorCombo()
{
	// Re-enumerate monitors each time the list opens so a just-plugged
	// display shows up without reopening the dialog or restarting HCFR.
	CString cur;
	int sel = m_monitorComboCtrl.GetCurSel();
	if (sel >= 0)
		m_monitorComboCtrl.GetLBText(sel, cur);

	if (m_pGenerator)
		m_pGenerator->GetMonitorList();

	m_monitorComboCtrl.ResetContent();
	for (int i = 0; i < m_monitorNameArray.GetSize(); i++)
		m_monitorComboCtrl.AddString(m_monitorNameArray[i]);

	// Keep the previous selection if it still exists.
	int idx = cur.IsEmpty() ? -1 : m_monitorComboCtrl.FindStringExact(-1, cur);
	if (idx >= 0)
		m_monitorComboCtrl.SetCurSel(idx);
	else if (m_monitorComboCtrl.GetCount() > 0)
		m_monitorComboCtrl.SetCurSel(0);
}

UINT CGDIGenePropPage::GetHelpId ( LPSTR lpszTopic )
{
	return HID_GENERATOR_GDI;
}
