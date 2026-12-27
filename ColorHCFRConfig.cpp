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

// ColorHCFRConfig.cpp: implementation of the CColorHCFRConfig class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ColorHCFR.h"
#include "ColorHCFRConfig.h"
#include "DataSetDoc.h"
#include "DocEnumerator.h"
#include "LangSelection.h"
#include "HtmlHelp.h"
#include "MainFrm.h"
#include "libHCFR/PatternLevels.h"
#include <io.h>
#include <sstream>

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif


//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

// This define must be the same than in MainFrm.cpp
#define LANG_PREFIX "CHCFR21_"
#define HELP_PREFIX "ColorHCFR_"

BOOL CColorHCFRConfig::s_bHeadless = FALSE;

CString GetColorStandardName(int nStandard)
{
	static const UINT ids[] = { IDS_STD_PALSECAM, IDS_STD_SDTV, IDS_STD_REC709, IDS_STD_REC709_75, IDS_STD_REC709_PLASMA, IDS_STD_SRGB, IDS_STD_DCIP3, IDS_STD_REC2020, IDS_STD_P3IN2020, IDS_STD_709IN2020, IDS_STD_CUSTOM };
	CString s;
	if (nStandard >= 0 && nStandard < (int)(sizeof(ids)/sizeof(ids[0]))) s.LoadString(ids[nStandard]);
	return s;
}

// The color spaces allowed to select PQ/HLG - everything else is an SDR
// standard whose stored transfer function must never be 5 (PQ) or 7 (HLG).
// HDTVa/HDTVb especially: they are fixed Rec.709/D65 SDR pattern conventions
// (75% and plasma), locked to a D65 white, and HDTVa's 75% white anchor has no
// meaning under PQ.
//
// CUSTOM stays OUT, though it is the one entry whose exclusion looks arguable
// (nothing about user-supplied primaries is inherently SDR). Three reasons to
// leave it: it is absent from /accuracytest's kSpaces entirely, so a CUSTOM HDR
// path would carry no automated coverage; ColorMathTest's T10 excludes it on
// purpose because merely CONSTRUCTING a CUSTOM reference corrupts the global
// primariesRec601 array; and that corruption is a known open defect (MATH-007).
// Offering PQ there would light up an untested HDR path on the one standard
// both harnesses deliberately avoid.
bool StandardAllowsHDR(int nStandard)
{
	return ( nStandard == UHDTV || nStandard == UHDTV2 || nStandard == UHDTV3 || nStandard == UHDTV4 || nStandard == HDTV );
}

static struct
{ LPCSTR	lpszLangCode;
  LPCSTR	lpszHelpName;
} g_HelpFileNames [] = { 
						{ "en", "English help" },
						{ "fr", "Aide en Français" },
						{ "de", "Hilfe in Deutsch" },
						{ "es", "Ayuda en español" }
					   };


// ---- One-time settings migration from a previous HCFR install ----
// 4.0 keeps its config under %APPDATA% (the exe folder is read-only when
// installed under Program Files). On first run, import the most recent
// ColorHCFR.ini from a prior version: a writable old folder, a Program Files
// install, or its UAC VirtualStore mirror.
static bool HcfrFileWriteTime(LPCSTR p, FILETIME &ft)
{
	WIN32_FILE_ATTRIBUTE_DATA fad;
	if (!GetFileAttributesEx(p, GetFileExInfoStandard, &fad)) return false;
	if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
	ft = fad.ftLastWriteTime;
	return true;
}
static void HcfrScanForIni(LPCSTR baseDir, char *best, FILETIME &bestFt, bool &haveBest)
{
	if (!baseDir || !*baseDir) return;
	char pattern[MAX_PATH];
	sprintf(pattern, "%s\\ColorHCFR*", baseDir);
	WIN32_FIND_DATA fd;
	HANDLE h = FindFirstFile(pattern, &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do
	{
		if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
		if (fd.cFileName[0] == '.') continue;
		char cand[MAX_PATH];
		sprintf(cand, "%s\\%s\\ColorHCFR.ini", baseDir, fd.cFileName);
		FILETIME ft;
		if (HcfrFileWriteTime(cand, ft) && (!haveBest || CompareFileTime(&ft, &bestFt) > 0))
		{
			strcpy(best, cand);
			bestFt = ft;
			haveBest = true;
		}
	} while (FindNextFile(h, &fd));
	FindClose(h);
}
static void HcfrMigratePreviousIni(LPCSTR dest, LPCSTR exeDirIni)
{
	char best[MAX_PATH] = "";
	FILETIME bestFt;
	bool haveBest = false;
	FILETIME ft;
	if (exeDirIni && *exeDirIni && HcfrFileWriteTime(exeDirIni, ft))
	{
		strcpy(best, exeDirIni);
		bestFt = ft;
		haveBest = true;
	}
	HcfrScanForIni(getenv("ProgramFiles(x86)"), best, bestFt, haveBest);
	const char *lad = getenv("LOCALAPPDATA");
	if (lad && *lad)
	{
		char vs[MAX_PATH];
		sprintf(vs, "%s\\VirtualStore\\Program Files (x86)", lad);
		HcfrScanForIni(vs, best, bestFt, haveBest);
	}
	if (haveBest)
		CopyFile(best, dest, TRUE);
}

CColorHCFRConfig::CColorHCFRConfig()
{
	char			szBuf [ 256 ];
	CString			str, strDLL, strPath, strSearch, strHelp;
	LPSTR			lpStr;
	HANDLE			hFind;
	WIN32_FIND_DATA	wfd;
	CLangSelection	dlg;

	// Retrieve module path and name
	GetModuleFileName ( NULL, m_ApplicationPath, sizeof ( m_ApplicationPath ) );
	strcpy ( m_iniFileName, m_ApplicationPath );
	strcpy ( m_chmFileName, m_ApplicationPath );
	strcpy ( m_logFileName, m_ApplicationPath );

	lpStr = strrchr ( m_ApplicationPath, (int) '\\' );
	lpStr [ 1 ] = '\0';

	// Build ini file name (replace .exe extention with .ini)
	lpStr = strrchr ( m_iniFileName, (int) '.' );
	strcpy ( lpStr + 1, "ini" );
	
	// Build chm file name (replace .exe extention with .chm)
	lpStr = strrchr ( m_chmFileName, (int) '.' );
	strcpy ( lpStr + 1, "chm" );
	
	// Build log file name
	lpStr = strrchr ( m_logFileName, (int) '\\' );
	strcpy ( lpStr + 1, "ColorHCFR.log" );

	// Headless (/accuracytest): keep the INI on a throwaway scratch path and
	// skip the APPDATA redirect, previous-install migration and data-file
	// seeding entirely - none of the user's real config may be read or
	// written during a self-test run.
	if ( s_bHeadless )
	{
		char szTmp[MAX_PATH];
		GetTempPathA(MAX_PATH, szTmp);
		_snprintf(m_iniFileName, sizeof(m_iniFileName) - 1, "%saccuracytest_scratch.ini", szTmp);
		m_iniFileName[sizeof(m_iniFileName) - 1] = '\0';
		DeleteFileA(m_iniFileName);
	}
	// Config must live in a per-user writable location: the exe folder is
	// read-only when installed under Program Files, and UAC virtualization is
	// off for this build. Keep the INI and log under %APPDATA%\color; read-only
	// files (help, language DLLs, res\images) still load from the exe folder.
	else
	{
		const char *pAppData = getenv("APPDATA");
		if (pAppData && *pAppData)
		{
			char szExeIni[MAX_PATH];
			strcpy(szExeIni, m_iniFileName);
			char szDir[MAX_PATH];
			sprintf(szDir, "%s\\color", pAppData);
			CreateDirectory(szDir, NULL);
			sprintf(m_iniFileName, "%s\\ColorHCFR.ini", szDir);
			sprintf(m_logFileName, "%s\\ColorHCFR.log", szDir);
			if (GetFileAttributes(m_iniFileName) == INVALID_FILE_ATTRIBUTES)
				HcfrMigratePreviousIni(m_iniFileName, szExeIni);

			// Pattern CSVs and the PDF report logo are read from %APPDATA%\color
			// so users can customize them. Seed missing ones from the read-only
			// copies installed in <exe folder>\data (no overwrite: user edits win).
			char szSearch[MAX_PATH];
			WIN32_FIND_DATA wfdData;
			_snprintf(szSearch, sizeof(szSearch), "%sdata\\*.*", m_ApplicationPath);
			szSearch[sizeof(szSearch) - 1] = '\0';
			HANDLE hFindData = FindFirstFile(szSearch, &wfdData);
			if (hFindData != INVALID_HANDLE_VALUE)
			{
				do
				{
					if (!(wfdData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
					{
						char szSrc[MAX_PATH], szDst[MAX_PATH];
						int nSrc = _snprintf(szSrc, sizeof(szSrc), "%sdata\\%s", m_ApplicationPath, wfdData.cFileName);
						int nDst = _snprintf(szDst, sizeof(szDst), "%s\\%s", szDir, wfdData.cFileName);
						if (nSrc > 0 && nSrc < (int)sizeof(szSrc) && nDst > 0 && nDst < (int)sizeof(szDst))
							CopyFile(szSrc, szDst, TRUE);
					}
				} while (FindNextFile(hFindData, &wfdData));
				FindClose(hFindData);
			}
		}
	}

	// Initialize language DLL, which is definitively loaded
	strLang = GetProfileString ( "Options", "Language", "" );
	
	strPath = m_ApplicationPath;
	
	strSearch = strPath + LANG_PREFIX + "*.DLL";
		
	hFind = FindFirstFile ( (LPCSTR) strSearch, & wfd );
	if ( hFind != INVALID_HANDLE_VALUE )
	{
		do
		{
			strcpy ( szBuf, wfd.cFileName + strlen ( LANG_PREFIX ) );
			lpStr = strrchr ( szBuf, '.' );
			if ( lpStr )
				lpStr [ 0 ] = '\0';
			
			if ( _stricmp ( szBuf, "PATTERNS" ) != 0 )
				dlg.m_Languages.AddTail ( szBuf );
		} while ( FindNextFile ( hFind, & wfd ) );

		FindClose ( hFind );
	}
	
	switch ( dlg.m_Languages.GetCount () )
	{
		case 0:
			 // Use default
			 strLang = "ENGLISH";
			 break;

		case 1:
			 strLang = dlg.m_Languages.GetHead ();
			 break;

		default:
			 if ( strLang.IsEmpty () || ! dlg.m_Languages.Find ( strLang ) )
			 {
				if ( s_bHeadless )
					// No UI, no config write: take the first available language
					// so the resource DLL still loads.
					strLang = dlg.m_Languages.GetHead ();
				else
				{
					dlg.DoModal ();
					strLang = dlg.m_Selection;
					WriteProfileString ( "Options", "Language", strLang );
				}
			 }
			 break;
	}
	
	strDLL = LANG_PREFIX+strLang+".DLL";
	HMODULE hResDll = LoadLibrary ( strDLL );
	AfxSetResourceHandle ( hResDll );

	strHelp.LoadString ( IDS_HELPFILE_NAME );
	strcpy ( m_chmFileName, m_ApplicationPath );
	strcat ( m_chmFileName, (LPCSTR) strHelp );

	if ( _access( m_chmFileName, 0 ) == -1 )
	{
		// Help file not found
		str = GetProfileString ( "HelpFile", (LPCSTR) strHelp, "" );

		if ( ! str.IsEmpty () )
		{
			strcpy ( m_chmFileName, m_ApplicationPath );
			strcat ( m_chmFileName, (LPCSTR) str );
		}
		else
		{
			// Manual Help language selection
			int				i;
			CLangSelection	dlgHelp;
			
			strPath = m_ApplicationPath;
			
			strSearch = strPath + HELP_PREFIX + "*.chm";
				
			hFind = FindFirstFile ( (LPCSTR) strSearch, & wfd );
			if ( hFind != INVALID_HANDLE_VALUE )
			{
				do
				{
					strcpy ( szBuf, wfd.cFileName + strlen ( HELP_PREFIX ) );
					lpStr = strrchr ( szBuf, '.' );
					if ( lpStr )
						lpStr [ 0 ] = '\0';
					
					// Translate language suffixes into readable names
					for ( i = 0 ; i < sizeof ( g_HelpFileNames ) / sizeof ( g_HelpFileNames [ 0 ] ) ; i ++ )
					{
						if ( _stricmp ( szBuf, g_HelpFileNames[i].lpszLangCode ) == 0 )
						{
							dlgHelp.m_Languages.AddTail ( g_HelpFileNames[i].lpszHelpName );
							break;
						}
					}

				} while ( FindNextFile ( hFind, & wfd ) );

				FindClose ( hFind );
			}
			
			if ( !s_bHeadless && dlgHelp.m_Languages.GetCount () > 0 )
			{
				if ( IDOK == dlgHelp.DoModal () )
				{
					str = dlgHelp.m_Selection;

					for ( i = 0 ; i < sizeof ( g_HelpFileNames ) / sizeof ( g_HelpFileNames [ 0 ] ) ; i ++ )
					{
						if ( _stricmp ( (LPCSTR) str, g_HelpFileNames[i].lpszHelpName ) == 0 )
						{
							str = HELP_PREFIX;
							str += g_HelpFileNames[i].lpszLangCode;
							str += ".chm";
							
							WriteProfileString ( "HelpFile", (LPCSTR) strHelp, (LPCSTR) str );

							strcpy ( m_chmFileName, m_ApplicationPath );
							strcat ( m_chmFileName, (LPCSTR) str );
							break;
						}
					}
				}
			}
		}
	}

	// Set global object instance handles (they already call AfxGetResourceHandle before EXE hInstance was replaced)
	m_generalPropertiesPage.m_psp.hInstance = hResDll;
	m_appearancePropertiesPage.m_psp.hInstance = hResDll;
	m_referencesPropertiesPage.m_psp.hInstance = hResDll;
	m_advancedPropertiesPage.m_psp.hInstance = hResDll;
	m_toolbarPropertiesPage.m_psp.hInstance = hResDll;

	str.LoadString(IDS_SETTINGS_PROPERTIES_TITLE);
	m_propertySheet.SetTitle(str);
	m_propertySheet.AddPage(&m_generalPropertiesPage);
	m_propertySheet.AddPage(&m_referencesPropertiesPage);
	m_propertySheet.AddPage(&m_appearancePropertiesPage);
	m_propertySheet.AddPage(&m_toolbarPropertiesPage);
	m_propertySheet.AddPage(&m_advancedPropertiesPage);

	InitDefaults();
	LoadSettings();
	ApplySettings(TRUE);
	m_isModified = false;
	InitializeCriticalSection ( & LogFileCritSec );
}

CColorHCFRConfig::~CColorHCFRConfig()
{
	DeleteCriticalSection ( & LogFileCritSec );
	SaveSettings();
}

void CColorHCFRConfig::InitDefaults()
{
	m_colorStandard=HDTV;
	m_CCMode=GCD;
	m_whiteTarget=D65;
	m_bDisplayTestColors=TRUE;
	m_bContinuousMeasures=TRUE;
	m_bDetectPrimaries=FALSE;
	m_isSettling=FALSE;
	m_useHSV=FALSE;
	m_latencyTime=0;
	m_ablFreq = 10;
	m_ablDuration = 500;
	m_ablLevel = 50;
	m_bLatencyBeep=FALSE;
	m_measureSound=1;
	bDisplayRT=TRUE;
	m_bABL=FALSE;
	m_bDisableHighDPI=FALSE;
	m_bUseRoundDown=FALSE;
	m_bUse10bit = FALSE;
	m_bUse10bitLevels = FALSE;
	m_bRGB16_235 = TRUE;
	m_BWColorsToAdd=1;
	m_GammaRef=2.2;
	m_GammaAvg=2.2;
	m_MasterMinL = 0.0;
	m_MasterMaxL = 4000.0;
	m_ContentMaxL = 4000.0;
	m_FrameAvgMaxL = 400.0;
	m_TargetMinL = 0.05;
	m_TargetSysGamma = 1.20;
	m_BT2390_BS = 1.0;
	m_BT2390_WS = 0.0;
	m_BT2390_WS1 = 25;
	m_TargetMaxL = 120.;
	m_DiffuseL = 94.37844;
    m_GammaRel=0.0;
	m_Split=100.0; //all input offset
	m_userBlack = FALSE;
	m_useToneMap = FALSE;
	m_ManualBlack = 0.0;
	m_useMeasuredGamma=FALSE;
	m_bSave=FALSE;
	m_bSave2=FALSE;
	m_GammaOffsetType=4;
	m_bHDR100 = FALSE;
	m_manualGOffset=0.099;
    m_manualWhitex = 0.312712;
    m_manualWhitey = 0.329008;
    m_manualRedx = 0.6400;
    m_manualRedy = 0.3300;
    m_manualGreenx = 0.3000;
    m_manualGreeny = 0.6000;
    m_manualBluex = 0.1500;
    m_manualBluey = 0.0600;

		// Set drawing style of all menus to XP-Mode
	CNewMenu::SetAcceleratorsDraw(TRUE);

	m_bWhiteBkgndOnScreen = FALSE;
	m_bWhiteBkgndOnFile = TRUE;
	m_bmoveMessage = FALSE;

	m_darkTheme=FALSE;

	m_doMultipleInstance=FALSE;
	m_doUpdateCheck=TRUE;
	m_updateRing=0;
	m_updateSkipVersion=_T("");
	m_updateLastCheck=0;
	m_doSavePosition=TRUE;

	m_PercentGray.LoadString ( IDS_PERCENTGRAY );
	
	m_TBViewsRightClickMode = 0;
	m_TBViewsMiddleClickMode = 1;
	m_bConfirmMeasures = TRUE;
	m_calibrationMethod = CALIB_HCFR_DEFAULT;
	m_bUseImperialUnits = FALSE;
	m_nLuminanceCurveMode = 0;
	m_bPreferLuxmeter = FALSE;
	m_dE_form = 5;
	m_dE_preset = 1;	// Professional (good 2 / warn 3)
    m_dE_gray = 2;
    gw_Weight = 0;
    doHighlight = TRUE;
	isHighDPI = FALSE;
}

int CColorHCFRConfig::GetDpiForHWND(HWND hWnd)
{
	// GetDpiForWindow is Windows 10 1607+ and is not declared by our Win7 SDK
	// target, so resolve it dynamically (same approach as the uxtheme calls in
	// Tools/fxcolor.cpp).
	typedef UINT (WINAPI * GetDpiForWindowFn)(HWND);
	static GetDpiForWindowFn pGetDpiForWindow =
		(GetDpiForWindowFn) GetProcAddress(GetModuleHandle(_T("user32.dll")), "GetDpiForWindow");

	if (pGetDpiForWindow != NULL && hWnd != NULL && ::IsWindow(hWnd))
	{
		UINT dpi = pGetDpiForWindow(hWnd);
		if (dpi >= 48)
			return (int) dpi;
	}

	// Fallback: process / system DPI from a screen DC. A DPI-unaware process
	// always reports 96 (virtualized); once awareness is declared this returns
	// the real DPI.
	int dpi = 96;
	HDC hdc = ::GetDC(NULL);
	if (hdc != NULL)
	{
		dpi = ::GetDeviceCaps(hdc, LOGPIXELSX);
		::ReleaseDC(NULL, hdc);
	}
	if (dpi < 48)
		dpi = 96;
	return dpi;
}

int CColorHCFRConfig::Scale(int px, HWND hWnd)
{
	return MulDiv(px, GetDpiForHWND(hWnd), 96);
}

int CColorHCFRConfig::ScaleFloor(int px, int floorPx, HWND hWnd)
{
	int v = Scale(px, hWnd);
	return (v < floorPx) ? floorPx : v;
}

BOOL CColorHCFRConfig::LoadSettings()
{
	m_doMultipleInstance=GetProfileInt("General","DoMultipleInstance",FALSE);
	m_doSavePosition=GetProfileInt("General","DoSavePosition",TRUE);
	m_doUpdateCheck=GetProfileInt("General","DoUpdateCheck",TRUE);
	m_updateRing=GetProfileInt("General","UpdateRing",0);
	if ( m_updateRing < 0 || m_updateRing > 1 )
		m_updateRing = 0;   // guard a hand-edited/corrupted INI (0=stable,1=prerelease)
	m_updateSkipVersion=GetProfileString("General","UpdateSkipVersion","");
	m_updateLastCheck=(DWORD)GetProfileInt("General","UpdateLastCheck",0);
	m_BWColorsToAdd=GetProfileInt("General","BWColorsToAdd",1);
	if ( m_BWColorsToAdd < 0 ) 
		m_BWColorsToAdd = 0;
	else if ( m_BWColorsToAdd > 2 ) 
		m_BWColorsToAdd = 2;

	m_colorStandard=(ColorStandard)GetProfileInt("References","ColorStandard",HDTV);
	m_CCMode=(CCPatterns)GetProfileInt("References","CCMode",GCD);
	m_whiteTarget=(WhiteTarget)GetProfileInt("References","WhiteTarget",D65);
	m_bDisplayTestColors=GetProfileInt("References","DisplayTestColors",1);
	m_bContinuousMeasures=GetProfileInt("References","ContinuousMeasures",1);
	m_isSettling=GetProfileInt("References","isSettling",0);
	m_bDetectPrimaries=GetProfileInt("References","DetectPrimaries",1);
	m_useHSV=GetProfileInt("References","UseHSV",0);
	m_latencyTime=GetProfileInt("References","IrisLatencyTime",400);	// "Patch delay" setting (ms): the old 300 + the hidden 100 the wait no longer adds, so every generator matches its 4.1 total for normal sweep patches (madVR/Chromecast/rPI add their own ~80ms WaitAfterDisplayPattern on top, as in 4.1); the irregular 80ms that 4.1 added in GDI on index-0 / default-index calls is gone. 0 = no wait at all after the paint (4.1's hidden 100 also sat inside the > 0 test)
	// One-time migration for users upgrading from <=4.1. 4.1's patch-delay wait
	// (WaitForDynamicIris) was the stored value PLUS a hidden 100ms for any non-zero
	// value (a negative one is its magnitude, forced even for the simulated sensor),
	// and that padding is gone, so fold it into the stored value: 300 (the old
	// default) becomes 400, 50 becomes 150, -200 becomes -300, and 0 stays 0 - no
	// real meter got the padding at 0. Sweep patches on every real meter keep their
	// 4.1 patch-delay wait. Two waits do not: the simulated sensor, which a zero or
	// positive value shortcuts to 10ms, now waits 10 rather than 4.1's 110 (simulated
	// sweeps only get quicker), and single and free measurements, whose post-read
	// Sleep 4.1 never padded, now wait 100ms more. Running an older build afterwards
	// waits 100ms longer per patch than before, which costs time but never accuracy.
	// The marker makes this run once, so a value chosen after the upgrade is left
	// alone.
	if ( !GetProfileInt("References","SettleDelayMigrated",0) )
	{
		// Only a value an older build actually stored: a fresh INI reads the new
		// 400ms default above, which already includes the padding.
		if ( IsProfileEntryDefined("References","IrisLatencyTime") && m_latencyTime != 0 )
		{
			// Clamp first, to the Patch delay field's DDV range less the step, so a
			// hand-edited value near the int limit cannot overflow on the add.
			m_latencyTime = max ( -29900, min ( 29900, m_latencyTime ) );
			m_latencyTime += ( m_latencyTime > 0 ) ? 100 : -100;
			WriteProfileInt("References","IrisLatencyTime",m_latencyTime);
		}
		WriteProfileInt("References","SettleDelayMigrated",1);
	}
	m_ablFreq=GetProfileInt("References","AblFrameFreq",10);
	m_ablDuration=GetProfileInt("References","AblFrameDuration",500);
	m_ablLevel=GetProfileInt("References","AblFrameLevel",50);
	m_bLatencyBeep=GetProfileInt("References","IrisLatencyBeep",0);
	m_measureSound=GetProfileInt("References","MeasureSound",1);
	bDisplayRT=GetProfileInt("References","Display RT",1);
	m_bABL=GetProfileInt("References","ABL Inhibitor",0);
	m_bDisableHighDPI=GetProfileInt("References","High DPI",0);
	m_bUseRoundDown=GetProfileInt("References","SatUseMeasuredRef",0);
	m_bUse10bit=GetProfileInt("References","Use10bit",0);
	// One-time move to one pattern-levels value per output (libHCFR/PatternLevels.h,
	// Migrate). The marker keeps it from running twice. References/Use10bit is left
	// as it was: it stays the manual value, and 4.3.0.0 still reads its own keys
	// after a downgrade. TenBitPGen is never touched here.
	if ( GetProfileInt("References","PatternLevelsPerOutput",0) == 0 )
	{
		PatternLevels::OldSettings o;
		o.use10bit     = ( m_bUse10bit != 0 );
		o.tenBitPGen   = ( GetProfileInt("GDIGenerator","TenBitPGen",0) != 0 );
		o.tenBitMadvr  = ( GetProfileInt("GDIGenerator","TenBitMadvr",0) != 0 );
		o.muriBitDepth = GetProfileInt("GDIGenerator","MuriBitDepth",0);
		const PatternLevels::Stored s = PatternLevels::Migrate(o);
		if ( s.madvr10 != o.tenBitMadvr )
			WriteProfileInt("GDIGenerator","TenBitMadvr",s.madvr10 ? 1 : 0);
		WriteProfileInt("GDIGenerator","Muri10bitLevels",s.sevenG10 ? 1 : 0);
		WriteProfileInt("References","PatternLevelsPerOutput",1);
	}
	m_GammaRef=GetProfileDouble("References","GammaRefValue",2.2);
	m_GammaAvg=GetProfileDouble("References","GammaAvgValue",2.2);
	m_MasterMinL=GetProfileDouble("References","MasterMinLValue",0.0);
	m_MasterMaxL=GetProfileDouble("References","MasterMaxLValue",4000.0);
	m_ContentMaxL=GetProfileDouble("References","ContentMaxLValue",4000.0);
	m_FrameAvgMaxL=GetProfileDouble("References","FrameAvgMaxLValue",400.0);
	m_TargetMinL=GetProfileDouble("References","TargetMinLValue",0.05);
	m_TargetMaxL=GetProfileDouble("References","TargetMaxLValue",120.0);
	m_TargetSysGamma=GetProfileDouble("References","TargetSysGammaValue",1.20);
	m_BT2390_BS=GetProfileDouble("References","BT2390BlackSlopeFactor",1.0);
	m_BT2390_WS=GetProfileDouble("References","BT2390WhiteSlopeFactor",0.0);
	m_BT2390_WS1=GetProfileDouble("References","BT2390WhiteSlopeFactor1",25);
	m_DiffuseL=GetProfileDouble("References","DiffuseLValue", 94.37844);
	m_GammaRel=GetProfileDouble("References","GammaRelValue",0.0);
	m_Split=GetProfileDouble("References","GammaSplitValue",100.0);
	m_ManualBlack=GetProfileDouble("References","Manual Black Level",0.0);
	m_userBlack=GetProfileInt("References","Use Black Level",0);
	m_bOverRideTargs=GetProfileInt("References","Override Targets",0);
	m_useToneMap=GetProfileInt("References","Use Tone Map",0);
	m_useMeasuredGamma=GetProfileInt("References","UseMeasuredGamma",0);
	m_GammaOffsetType=GetProfileInt("References","GammaOffsetType",4);
	m_manualGOffset=GetProfileDouble("References","ManualGamOffset",0.099);
    m_manualWhitex = GetProfileDouble("References","ManualWhitex", 0.312712);
    m_manualWhitey = GetProfileDouble("References","ManualWhitey",0.329008);
    m_manualRedx = GetProfileDouble("References","ManualRedx", 0.6400);
    m_manualRedy = GetProfileDouble("References","ManualRedy",0.3300);
    m_manualGreenx = GetProfileDouble("References","ManualGreenx", 0.3000);
    m_manualGreeny = GetProfileDouble("References","ManualGreeny",0.6000);
    m_manualBluex = GetProfileDouble("References","ManualBluex", 0.1500);
    m_manualBluey = GetProfileDouble("References","ManualBluey",0.0600);

	if (m_manualGOffset == 0) {
		m_manualGOffset = 0.099;
		if(m_colorStandard == sRGB)
			m_manualGOffset = 0.055;
	}

	// An SDR-only standard must not carry a PQ/HLG transfer function. The
	// References page enforces this in its dropdown, but a registry written by
	// an older build (or hand-edited) can hold the invalid pairing, and most
	// consumers read m_GammaOffsetType raw - so normalize it at the source,
	// with the same BT.1886 fallback the page uses.
	if ( !StandardAllowsHDR(m_colorStandard) && (m_GammaOffsetType == 5 || m_GammaOffsetType == 7) )
		m_GammaOffsetType = 4;

	m_bWhiteBkgndOnScreen=GetProfileInt("Appearance","WhiteBkgndOnScreen",FALSE);
	m_bWhiteBkgndOnFile=GetProfileInt("Appearance","WhiteBkgndOnFile",FALSE);
	m_bmoveMessage=GetProfileInt("Appearance","MoveMessage",FALSE);
	m_darkTheme=GetProfileInt("Appearance","DarkTheme",FALSE);

	m_TBViewsRightClickMode = GetProfileInt("Advanced","TBViewsRightClickMode",0);
	m_TBViewsMiddleClickMode = GetProfileInt("Advanced","TBViewsMiddleClickMode",1);
	m_bConfirmMeasures = GetProfileInt("Advanced","ConfirmMeasures",1);
	{
		// Migrate the old two-way "UseOnlyPrimaries" checkbox into the new
		// 3-way calibration method setting the first time an upgraded profile
		// is loaded; once "CalibrationMethod" has been written, it takes over.
		int storedMethod = GetProfileInt("Advanced","CalibrationMethod",-1);
		if ( storedMethod == -1 )
		{
			int legacyOnly = GetProfileInt("Advanced","UseOnlyPrimaries",0);
			m_calibrationMethod = legacyOnly ? CALIB_CLASSIC_NIST : CALIB_HCFR_DEFAULT;
			// Freeze the pre-migration checkbox value under its own key:
			// SaveSettings rewrites UseOnlyPrimaries from the dropdown on every
			// save (downgrade safety), so this frozen copy is what v1 sensor
			// files must derive their method from (Sensors/Sensor.cpp).
			WriteProfileInt("Advanced","LegacyUseOnlyPrimaries", legacyOnly);
		}
		else
			m_calibrationMethod = storedMethod;
	}
	doHighlight = GetProfileInt("Advanced","Highlight",1);
	m_bUseImperialUnits = GetProfileInt("Advanced","UseImperialUnits",0);
	m_nLuminanceCurveMode = GetProfileInt("Advanced","LuminanceCurveMode",0);
	m_bPreferLuxmeter = GetProfileInt("Advanced","PreferLuxmeter",0);
	m_dE_form = GetProfileInt("Advanced","dE_form",5);
	m_dE_preset = GetProfileInt("Advanced","dE_preset",1);
	m_dE_gray = GetProfileInt("Advanced","dE_gray",2);
	gw_Weight = GetProfileInt("Advanced","gw_Weight",0);
	if (!m_bDisableHighDPI)
		// Fire the coarse legacy font/tab-size bump on a real DPI scale of >=150%
		// (meaningful once DPI awareness is declared) OR on the legacy >1080p
		// resolution heuristic, so existing 4K users keep the bump and 1080p@150%
		// users gain it.
		isHighDPI = ( GetDpiForHWND(NULL) >= 144 )
			|| ( (GetSystemMetrics(SM_CXSCREEN) > 1920) && (GetSystemMetrics(SM_CYSCREEN) > 1080) );

	CString	Msg;
	m_generatorTypes.clear();
	Msg.LoadString(IDS_MANUALDVDGENERATOR_NAME);
	m_generatorTypes[enumManual] = Msg;
	Msg.LoadString(IDS_GDIGENERATOR_NAME);
	m_generatorTypes[enumAutomatic] = Msg;
	CString generatorChoice = GetProfileString("Defaults", "Generator", (LPCSTR)Msg);
	m_generatorType = GetGeneratorType(generatorChoice);

	GetCColors();
	return TRUE;
}

void CColorHCFRConfig::SaveSettings()
{
	WriteProfileInt("General","DoMultipleInstance",m_doMultipleInstance);
	WriteProfileInt("General","DoUpdateCheck",m_doUpdateCheck);
	WriteProfileInt("General","UpdateRing",m_updateRing);
	WriteProfileString("General","UpdateSkipVersion",m_updateSkipVersion);
	WriteProfileInt("General","UpdateLastCheck",(int)m_updateLastCheck);
	WriteProfileInt("General","DoSavePosition",m_doSavePosition);
	WriteProfileInt("General","BWColorsToAdd",m_BWColorsToAdd);

	WriteProfileInt("References","GammaOffsetType",m_GammaOffsetType);
	WriteProfileDouble("References","ManualGamOffset",m_manualGOffset);
	WriteProfileDouble("References","ManualWhitex",m_manualWhitex);
	WriteProfileDouble("References","ManualWhitey",m_manualWhitey);
	WriteProfileDouble("References","ManualRedx",m_manualRedx);
	WriteProfileDouble("References","ManualRedy",m_manualRedy);
	WriteProfileDouble("References","ManualGreenx",m_manualGreenx);
	WriteProfileDouble("References","ManualGreeny",m_manualGreeny);
	WriteProfileDouble("References","ManualBluex",m_manualBluex);
	WriteProfileDouble("References","ManualBluey",m_manualBluey);
	WriteProfileInt("References","ColorStandard",m_colorStandard);
	WriteProfileInt("References","CCMode",m_CCMode);
	WriteProfileInt("References","WhiteTarget",m_whiteTarget);
	WriteProfileInt("References","DisplayTestColors",m_bDisplayTestColors);
	WriteProfileInt("References","UseHSV",m_useHSV);
	WriteProfileInt("References","ContinuousMeasures",m_bContinuousMeasures);
	WriteProfileInt("References","DetectPrimaries",m_bDetectPrimaries);
	WriteProfileInt("References","isSettling",m_isSettling);
	WriteProfileInt("References","IrisLatencyTime",m_latencyTime);
	WriteProfileInt("References","AblFrameFreq",m_ablFreq);
	WriteProfileInt("References","AblFrameDuration",m_ablDuration);
	WriteProfileInt("References","AblFrameLevel",m_ablLevel);
	WriteProfileInt("References","IrisLatencyBeep",m_bLatencyBeep);
	WriteProfileInt("References","MeasureSound",m_measureSound);
	WriteProfileInt("References","Display RT",bDisplayRT);
	WriteProfileInt("References","ABL Inhibitor",m_bABL);
	WriteProfileInt("References","High DPI",m_bDisableHighDPI);
	WriteProfileInt("References","SatUseMeasuredRef",m_bUseRoundDown);
	WriteProfileInt("References","Use10bit",m_bUse10bit);
	WriteProfileDouble("References","GammaRefValue",m_GammaRef);
	WriteProfileDouble("References","GammaAvgValue",m_GammaAvg);
	WriteProfileDouble("References","GammaRelValue",m_GammaRel);
	WriteProfileDouble("References","GammaSplitValue",m_Split);
	WriteProfileDouble("References","MasterMinLValue",m_MasterMinL);
	WriteProfileDouble("References","MasterMaxLValue",m_MasterMaxL);
	WriteProfileDouble("References","ContentMaxLValue",m_ContentMaxL);
	WriteProfileDouble("References","FrameAvgMaxLValue",m_FrameAvgMaxL);
	WriteProfileDouble("References","TargetMinLValue",m_TargetMinL);
	WriteProfileDouble("References","TargetMaxLValue",m_TargetMaxL);
	WriteProfileDouble("References","DiffuseLValue",m_DiffuseL);
	WriteProfileDouble("References","Manual Black Level",m_ManualBlack);
	WriteProfileInt("References","Use Black Level",m_userBlack);
	WriteProfileInt("References","Override Targets",m_bOverRideTargs);
	WriteProfileInt("References","Use Tone Map",m_useToneMap);
	WriteProfileInt("References","UseMeasuredGamma",m_useMeasuredGamma);
	WriteProfileInt("Appearance","WhiteBkgndOnScreen",m_bWhiteBkgndOnScreen);
	WriteProfileInt("Appearance","WhiteBkgndOnFile",m_bWhiteBkgndOnFile);
	WriteProfileInt("Appearance","MoveMessage",m_bmoveMessage);

	WriteProfileInt("Appearance","DarkTheme",m_darkTheme);

	WriteProfileInt("Advanced","TBViewsRightClickMode",m_TBViewsRightClickMode);
	WriteProfileInt("Advanced","TBViewsMiddleClickMode",m_TBViewsMiddleClickMode);
	WriteProfileInt("Advanced","ConfirmMeasures",m_bConfirmMeasures);
	WriteProfileInt("Advanced","CalibrationMethod",m_calibrationMethod);
	WriteProfileInt("Advanced","UseOnlyPrimaries",m_calibrationMethod==CALIB_CLASSIC_NIST ? 1 : 0);	// legacy key, kept for downgrade safety
	WriteProfileInt("Advanced","Highlight",doHighlight);
	WriteProfileInt("Advanced","UseImperialUnits",m_bUseImperialUnits);
	WriteProfileInt("Advanced","LuminanceCurveMode",m_nLuminanceCurveMode);
	WriteProfileInt("Advanced","PreferLuxmeter",m_bPreferLuxmeter);
	WriteProfileInt("Advanced","dE_form",m_dE_form);
	WriteProfileInt("Advanced","dE_preset",m_dE_preset);
	WriteProfileInt("Advanced","dE_gray",m_dE_gray);
	WriteProfileInt("Advanced","gw_Weight",gw_Weight);
}

void CColorHCFRConfig::GetDEThresholdsFor(int preset, double& good, double& warn) const
{
	// green ceiling / yellow ceiling per preset, on the CIE2000-family scale
	static const double G[DE_PRESET_COUNT] = { 1.0, 2.0, 3.0, 4.0 };
	static const double W[DE_PRESET_COUNT] = { 2.0, 3.0, 5.0, 6.0 };
	int p = ( preset >= 0 && preset < DE_PRESET_COUNT ) ? preset : 1;
	double mult = ( m_dE_form == 0 ) ? 1.5 : 1.0;	// CIE76uv runs ~1.5x larger
	good = G[p] * mult;
	warn = W[p] * mult;
}

void CColorHCFRConfig::GetDEThresholds(double& good, double& warn) const
{
	GetDEThresholdsFor(m_dE_preset, good, warn);
}

COLORREF CColorHCFRConfig::GetDEColor(double dE, BOOL bDark) const
{
	double good, warn;
	GetDEThresholds(good, warn);
	if ( dE < good )
		return bDark ? RGB(98,187,78)   : RGB(175,255,175);
	if ( dE < warn )
		return bDark ? RGB(206,188,71)  : RGB(255,255,175);
	return     bDark ? RGB(232,84,84)   : RGB(255,175,175);
}

void CColorHCFRConfig::ChangeSettings(int aPage)
{
	SetPropertiesSheetValues();
	// The pages hand these back on OK whether or not their tab was opened, so they
	// must start from the config, not from whatever the page last held. Done here,
	// not in SetPropertiesSheetValues: views call that on routine refreshes, which
	// would wipe a pending TRUE (set by an edit handler) while the sheet is open.
	m_referencesPropertiesPage.m_bSave=m_bSave;
	m_advancedPropertiesPage.m_bSave=m_bSave2;
	m_propertySheet.SetActivePage(aPage);
	m_propertySheet.DoModal();
}

void CColorHCFRConfig::SetPropertiesSheetValues()
{
	m_generalPropertiesPage.m_doMultipleInstance=m_doMultipleInstance;
	m_generalPropertiesPage.m_doUpdateCheck=m_doUpdateCheck;
	m_generalPropertiesPage.m_updateRing=m_updateRing;
	m_generalPropertiesPage.m_doSavePosition=m_doSavePosition;
	m_generalPropertiesPage.m_BWColorsToAdd=m_BWColorsToAdd;
	
	m_generalPropertiesPage.m_bDisplayTestColors=m_bDisplayTestColors;
	m_generalPropertiesPage.m_isSettling=m_isSettling;
	m_generalPropertiesPage.m_useHSV=m_useHSV;
	m_generalPropertiesPage.m_bContinuousMeasures=m_bContinuousMeasures;
	m_generalPropertiesPage.m_bDetectPrimaries=m_bDetectPrimaries;
	m_generalPropertiesPage.bDisplayRT=bDisplayRT;
	m_generalPropertiesPage.m_bABL=m_bABL;
	m_generalPropertiesPage.m_bDisableHighDPI=m_bDisableHighDPI;
	m_generalPropertiesPage.m_latencyTime=m_latencyTime;
	m_generalPropertiesPage.m_ablFreq=m_ablFreq;
	m_generalPropertiesPage.m_ablDuration=m_ablDuration;
	m_generalPropertiesPage.m_ablLevel=m_ablLevel;
	m_generalPropertiesPage.m_bLatencyBeep=m_bLatencyBeep;
	m_generalPropertiesPage.m_bUseRoundDown=m_bUseRoundDown;
	m_generalPropertiesPage.m_bUse10bit=m_bUse10bit;
	m_generalPropertiesPage.m_isModified=FALSE;

	m_referencesPropertiesPage.m_colorStandard=m_colorStandard;
	m_referencesPropertiesPage.m_CCMode=m_CCMode;
	m_referencesPropertiesPage.m_whiteTarget=m_whiteTarget;
  	m_referencesPropertiesPage.m_GammaRef=m_GammaRef;
  	m_referencesPropertiesPage.m_GammaAvg=m_GammaAvg;
  	m_referencesPropertiesPage.m_GammaRel=m_GammaRel;
  	m_referencesPropertiesPage.m_MasterMinL=m_MasterMinL;
  	m_referencesPropertiesPage.m_MasterMaxL=m_MasterMaxL;
  	m_referencesPropertiesPage.m_ContentMaxL=m_ContentMaxL;
  	m_referencesPropertiesPage.m_FrameAvgMaxL=m_FrameAvgMaxL;
  	m_referencesPropertiesPage.m_TargetMinL=m_TargetMinL;
  	m_referencesPropertiesPage.m_TargetMaxL=m_TargetMaxL;
  	m_referencesPropertiesPage.m_TargetSysGamma=m_TargetSysGamma;
  	m_referencesPropertiesPage.m_BT2390_BS=m_BT2390_BS;
  	m_referencesPropertiesPage.m_BT2390_WS=m_BT2390_WS;
  	m_referencesPropertiesPage.m_BT2390_WS1=m_BT2390_WS1;
  	m_referencesPropertiesPage.m_DiffuseL=m_DiffuseL;
  	m_referencesPropertiesPage.m_Split=m_Split;
	m_referencesPropertiesPage.m_userBlack=m_userBlack;
	m_referencesPropertiesPage.m_bOverRideTargs=m_bOverRideTargs;
	m_referencesPropertiesPage.m_useToneMap=m_useToneMap;
	m_referencesPropertiesPage.m_ManualBlack=m_ManualBlack;
  	m_referencesPropertiesPage.m_useMeasuredGamma=m_useMeasuredGamma;
	m_referencesPropertiesPage.m_manualGOffset=m_manualGOffset;
	m_referencesPropertiesPage.m_manualWhitex=m_manualWhitex;
	m_referencesPropertiesPage.m_manualWhitey=m_manualWhitey;
	m_referencesPropertiesPage.m_manualRedx=m_manualRedx;
	m_referencesPropertiesPage.m_manualRedy=m_manualRedy;
	m_referencesPropertiesPage.m_manualGreenx=m_manualGreenx;
	m_referencesPropertiesPage.m_manualGreeny=m_manualGreeny;
	m_referencesPropertiesPage.m_manualBluex=m_manualBluex;
	m_referencesPropertiesPage.m_manualBluey=m_manualBluey;
	m_referencesPropertiesPage.m_GammaOffsetType=m_GammaOffsetType;
	m_appearancePropertiesPage.m_isModified=FALSE;
	m_appearancePropertiesPage.m_themeComboIndex = m_darkTheme ? 1 : 0;
	m_appearancePropertiesPage.m_bWhiteBkgndOnScreen=m_bWhiteBkgndOnScreen;
	m_appearancePropertiesPage.m_bWhiteBkgndOnFile=m_bWhiteBkgndOnFile;
	m_appearancePropertiesPage.m_bmoveMessage=m_bmoveMessage;


	m_toolbarPropertiesPage.m_TBViewsRightClickMode = m_TBViewsRightClickMode;
	m_toolbarPropertiesPage.m_TBViewsMiddleClickMode = m_TBViewsMiddleClickMode;

	m_advancedPropertiesPage.m_bConfirmMeasures = m_bConfirmMeasures;
	m_advancedPropertiesPage.m_comPort = GetColorApp() -> m_LuxPort;
	m_advancedPropertiesPage.m_calibrationMethod = m_calibrationMethod;
	m_advancedPropertiesPage.doHighlight = doHighlight;
	m_advancedPropertiesPage.m_bUseImperialUnits = m_bUseImperialUnits;
	m_advancedPropertiesPage.m_nLuminanceCurveMode = m_nLuminanceCurveMode;
	m_advancedPropertiesPage.m_bPreferLuxmeter = m_bPreferLuxmeter;
	m_advancedPropertiesPage.m_dE_form = m_dE_form;
	m_advancedPropertiesPage.m_dE_preset = m_dE_preset;
	m_advancedPropertiesPage.m_dE_gray = m_dE_gray;
	m_advancedPropertiesPage.gw_Weight = gw_Weight;

	m_advancedPropertiesPage.m_isModified=FALSE;
}

BOOL CColorHCFRConfig::GetPropertiesSheetValues()
{
	BOOL	needRestart=FALSE;
	CString	strPort;

	if ( _strnicmp ( (LPCSTR) m_advancedPropertiesPage.m_comPort, "COM", 3 ) == 0 )
		strPort = m_advancedPropertiesPage.m_comPort;

	if ( strPort != GetColorApp() -> m_LuxPort )
	{
		GetConfig () -> WriteProfileString ( "Defaults", "Luxmeter", strPort );
		GetColorApp() -> m_LuxPort = strPort;
		GetColorApp() -> StartLuxMeasures ();
	}


	if(	m_doMultipleInstance!=m_generalPropertiesPage.m_doMultipleInstance)
	{
		m_doMultipleInstance=m_generalPropertiesPage.m_doMultipleInstance;
		needRestart=TRUE;
	}
	m_doUpdateCheck=m_generalPropertiesPage.m_doUpdateCheck;
	m_updateRing=m_generalPropertiesPage.m_updateRing;
	m_doSavePosition=m_generalPropertiesPage.m_doSavePosition;
	m_BWColorsToAdd=m_generalPropertiesPage.m_BWColorsToAdd;
	m_bDisplayTestColors=m_generalPropertiesPage.m_bDisplayTestColors;
	m_useHSV=m_generalPropertiesPage.m_useHSV;
	m_isSettling=m_generalPropertiesPage.m_isSettling;
	m_bContinuousMeasures=m_generalPropertiesPage.m_bContinuousMeasures;
	m_bDetectPrimaries=m_generalPropertiesPage.m_bDetectPrimaries;
	m_latencyTime=m_generalPropertiesPage.m_latencyTime;
	m_ablFreq=m_generalPropertiesPage.m_ablFreq;
	m_ablDuration=m_generalPropertiesPage.m_ablDuration;
	m_ablLevel=m_generalPropertiesPage.m_ablLevel;
	m_bLatencyBeep=m_generalPropertiesPage.m_bLatencyBeep;
	bDisplayRT=m_generalPropertiesPage.bDisplayRT;
	m_bABL=m_generalPropertiesPage.m_bABL;
	m_bDisableHighDPI=m_generalPropertiesPage.m_bDisableHighDPI;
	m_bUseRoundDown=m_generalPropertiesPage.m_bUseRoundDown;
	m_bUse10bit=m_generalPropertiesPage.m_bUse10bit;

	m_colorStandard=(ColorStandard)(m_referencesPropertiesPage.m_colorStandard);
	m_CCMode=(CCPatterns)(m_referencesPropertiesPage.m_CCMode);
	m_whiteTarget=(WhiteTarget)m_referencesPropertiesPage.m_whiteTarget;
	m_GammaRef=m_referencesPropertiesPage.m_GammaRef;
	m_GammaAvg=m_referencesPropertiesPage.m_GammaAvg;
	m_GammaRel=m_referencesPropertiesPage.m_GammaRel;
	m_MasterMinL=m_referencesPropertiesPage.m_MasterMinL;
	m_MasterMaxL=m_referencesPropertiesPage.m_MasterMaxL;
	m_ContentMaxL=m_referencesPropertiesPage.m_ContentMaxL;
	m_FrameAvgMaxL=m_referencesPropertiesPage.m_FrameAvgMaxL;
	m_TargetMinL=m_referencesPropertiesPage.m_TargetMinL;
	m_TargetMaxL=m_referencesPropertiesPage.m_TargetMaxL;
	m_TargetSysGamma=m_referencesPropertiesPage.m_TargetSysGamma;
	m_BT2390_BS=m_referencesPropertiesPage.m_BT2390_BS;
	m_BT2390_WS=m_referencesPropertiesPage.m_BT2390_WS;
	m_BT2390_WS1=m_referencesPropertiesPage.m_BT2390_WS1;
	m_DiffuseL=m_referencesPropertiesPage.m_DiffuseL;
	m_Split=m_referencesPropertiesPage.m_Split;
	m_userBlack=m_referencesPropertiesPage.m_userBlack;
	m_bOverRideTargs=m_referencesPropertiesPage.m_bOverRideTargs;
	m_useToneMap=m_referencesPropertiesPage.m_useToneMap;
	m_ManualBlack=m_referencesPropertiesPage.m_ManualBlack;
	m_useMeasuredGamma=m_referencesPropertiesPage.m_useMeasuredGamma;
	// m_bSave has no control behind it, so outside the Preferences sheet the pages
	// hold whatever they had when it last closed. Only take it from a live sheet;
	// other ApplySettings(FALSE) callers (the generator page OK) leave it alone.
	if ( ::IsWindow( m_propertySheet.GetSafeHwnd() ) )
	{
		m_bSave=m_referencesPropertiesPage.m_bSave;
		m_bSave2=m_advancedPropertiesPage.m_bSave;
	}
	m_manualGOffset=m_referencesPropertiesPage.m_manualGOffset;
	m_manualWhitex=m_referencesPropertiesPage.m_manualWhitex;
	m_manualWhitey=m_referencesPropertiesPage.m_manualWhitey;
	m_manualRedx=m_referencesPropertiesPage.m_manualRedx;
	m_manualRedy=m_referencesPropertiesPage.m_manualRedy;
	m_manualGreenx=m_referencesPropertiesPage.m_manualGreenx;
	m_manualGreeny=m_referencesPropertiesPage.m_manualGreeny;
	m_manualBluex=m_referencesPropertiesPage.m_manualBluex;
	m_manualBluey=m_referencesPropertiesPage.m_manualBluey;
	m_GammaOffsetType=m_referencesPropertiesPage.m_GammaOffsetType;
	m_darkTheme=(m_appearancePropertiesPage.m_themeComboIndex==1);
	m_bWhiteBkgndOnScreen=m_appearancePropertiesPage.m_bWhiteBkgndOnScreen;
	m_bWhiteBkgndOnFile=m_appearancePropertiesPage.m_bWhiteBkgndOnFile;
	m_bmoveMessage=m_appearancePropertiesPage.m_bmoveMessage;

	m_TBViewsRightClickMode = m_toolbarPropertiesPage.m_TBViewsRightClickMode;
	m_TBViewsMiddleClickMode = m_toolbarPropertiesPage.m_TBViewsMiddleClickMode;
	m_bConfirmMeasures = m_advancedPropertiesPage.m_bConfirmMeasures;
	m_calibrationMethod = m_advancedPropertiesPage.m_calibrationMethod;
	doHighlight = m_advancedPropertiesPage.doHighlight;
	m_bUseImperialUnits = m_advancedPropertiesPage.m_bUseImperialUnits;
	m_nLuminanceCurveMode = m_advancedPropertiesPage.m_nLuminanceCurveMode;
	m_bPreferLuxmeter = m_advancedPropertiesPage.m_bPreferLuxmeter;
	m_dE_form = m_advancedPropertiesPage.m_dE_form;
	m_dE_preset = m_advancedPropertiesPage.m_dE_preset;
	m_dE_gray = m_advancedPropertiesPage.m_dE_gray;
	gw_Weight = m_advancedPropertiesPage.gw_Weight;
	return needRestart;
}

BOOL CColorHCFRConfig::GetUse10bitLevels()
{
	return m_bUse10bitLevels;
}

// Cached output range flag (TRUE = limited/video 16-235, FALSE = full/PC).
// Mirrors the active generator's m_b16_235 (set from the same INI key) so the
// patch-code grid quantization can match the range the wire encoder uses.
BOOL CColorHCFRConfig::GetRGB16_235()
{
	return m_bRGB16_235;
}

// Recompute the cached 10-bit-levels flag. The INI reads happen HERE (rarely -
// only when settings change), never in GetUse10bitLevels(), which is called in
// chart paint loops and the measure loop and must stay a cheap member read.
void CColorHCFRConfig::RefreshUse10bitLevels()
{
	if ( m_generatorType == enumManual )
	{
		// Disc-based (manual) patterns: honor the 10-bit checkbox (HDR discs
		// are 10-bit) but the wire range is always limited/video - consumer
		// disc video is 16-235 by definition, and the GDIGenerator RGB_16_235
		// key can hold a stale full-range setting from a previous session
		// that would silently put the references on the 255/1023 grid.
		m_bUse10bitLevels = m_bUse10bit ? TRUE : FALSE;
		m_bRGB16_235 = TRUE;
		return;
	}
	// GDI-family generator: the selected output's own pattern-levels value and
	// nothing else (libHCFR/PatternLevels.h). madVR (2), PGenerator (6) and the
	// SEVEN-G (9) each have one stored value; the plain/no-background/hidden
	// window modes render through 8-bit GDI, Chromecast streams 8-bit video and
	// the SIX-G takes 8-bit triplets, so those are always 8-bit. The global
	// References/Use10bit is the manual value only and reaches none of them.
	const bool independent = PatternLevels::SevenGLevelsIndependentOfOutput();
	PatternLevels::Stored s;
	s.manual10     = ( m_bUse10bit != 0 );
	s.pgen10       = ( GetProfileInt("GDIGenerator","TenBitPGen",0) != 0 );
	s.madvr10      = ( GetProfileInt("GDIGenerator","TenBitMadvr",0) != 0 );
	s.sevenG10     = ( GetProfileInt("GDIGenerator","Muri10bitLevels",0) != 0 );
	s.muriBitDepth = GetProfileInt("GDIGenerator","MuriBitDepth",0);
	// While the SEVEN-G is not independent of its output depth, keep its stored
	// value equal to that depth, so what its box shows is what the file holds.
	// Written only on a change: this runs on every settings apply.
	const bool sevenGWant = PatternLevels::SevenGStoredValue(independent, s.sevenG10, s.muriBitDepth);
	if ( sevenGWant != s.sevenG10 )
	{
		WriteProfileInt("GDIGenerator","Muri10bitLevels",sevenGWant ? 1 : 0);
		s.sevenG10 = sevenGWant;
	}
	int genMode = GetProfileInt("GDIGenerator","DisplayMode",0);
	m_bUse10bitLevels = PatternLevels::Resolve(false, genMode, s, independent) ? TRUE : FALSE;
	m_bRGB16_235 = GetProfileInt("GDIGenerator","RGB_16_235",1) ? TRUE : FALSE;
}

void CColorHCFRConfig::ApplySettings(BOOL isStartupApply)
{
	ColorStandard OriginalColorStandard = m_colorStandard;
	WhiteTarget OriginalWhiteTarget = m_whiteTarget;

	if(!isStartupApply)
	{
		if( GetPropertiesSheetValues() ) // True if restart needed
		{
			CString	Msg, Title;
			Msg.LoadString ( IDS_MUSTRESTART );
			Title.LoadString ( IDS_SETTINGS_PROPERTIES_TITLE );
			MessageBox(NULL,Msg,Title,MB_ICONINFORMATION | MB_OK);
		}
	}

	// Whether a page changed anything that the views show, decided now, before
	// anything below can clear the pages' flags. The WM_SYSCOLORCHANGE broadcast
	// below reaches every CMainView, whose OnSysColorChange runs UpdateGrid, and
	// UpdateGrid calls SetPropertiesSheetValues, which resets the General,
	// Appearance and Advanced pages' m_isModified. Read after the broadcast, the
	// test at the end found nothing modified for a change on those pages, so no
	// view was sent UPD_EVERYTHING: the grid was current from its own refresh,
	// but the CIE chart, the graphs and the 3D viewer kept the old figures.
	const BOOL bViewsNeedUpdate = ( m_generalPropertiesPage.m_isModified || m_referencesPropertiesPage.m_isModified || m_advancedPropertiesPage.m_isModified || m_appearancePropertiesPage.m_isWhiteModified || m_isModified || m_appearancePropertiesPage.m_isModified );

	// Refresh the cached 10-bit-levels flag AFTER GetPropertiesSheetValues has
	// applied m_bUse10bit from the Preferences page (else the change is one
	// settings-apply stale).
	RefreshUse10bitLevels();

	// Apply appearance settings
	CWnd* pFxLockWnd = AfxGetMainWnd();
	if(pFxLockWnd) pFxLockWnd->LockWindowUpdate();
	CNewMenu::SetMenuDrawMode(CNewMenu::STYLE_XP);
	fxDrawMenuBorder=TRUE;
	fxUseCustomColor=m_darkTheme;
	CNewMenu::SetSelectDisableMode(FALSE);
	CNewMenu::SetXpBlending(FALSE);
	CNewMenu::SetGloomFactor(0);
	if(m_darkTheme)
		SetFxColors(RGB(30,30,30),RGB(45,45,48),RGB(0,120,215),RGB(235,235,235));
	else
		SetFxColors(CLR_DEFAULT,CLR_DEFAULT,CLR_DEFAULT,CLR_DEFAULT);
	if(AfxGetMainWnd()) ApplyDarkTitleBar(AfxGetMainWnd()->GetSafeHwnd(), m_darkTheme);
	FxEnableDarkMode(m_darkTheme);
	if(AfxGetMainWnd()) AfxGetMainWnd()->SendMessageToDescendants(WM_SYSCOLORCHANGE, 0, 0, TRUE);
	if(AfxGetMainWnd()) FxApplyDarkModeTree(AfxGetMainWnd()->GetSafeHwnd(), m_darkTheme);
	{ CMainFrame * pMainFrame = DYNAMIC_DOWNCAST(CMainFrame, AfxGetMainWnd()); if(pMainFrame) pMainFrame->RefreshToolbarIcons(); }
	if(pFxLockWnd) { pFxLockWnd->UnlockWindowUpdate(); pFxLockWnd->RedrawWindow(NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE | RDW_FRAME); }

	// Apply reference settings
    ColorXYZ savedRefWhite;
    if(GetColorApp()->m_pColorReference)
    {
        savedRefWhite = GetColorApp()->m_pColorReference->GetWhite();
        delete GetColorApp()->m_pColorReference;
        GetColorApp()->m_pColorReference = NULL;
    }

	//Custom White only
	if (m_whiteTarget == DCUST && m_colorStandard != CUSTOM)
	{
		ColorxyY whitecolor=ColorxyY(m_manualWhitex,m_manualWhitey);
	    GetColorApp()->m_pColorReference = new CColorReference(m_colorStandard, m_whiteTarget,-1, " modified", ColorXYZ(whitecolor));
	}
	else if (m_colorStandard == CUSTOM && m_whiteTarget != DCUST) 	//Custom Color only
	{
	    ColorxyY redcolor=ColorxyY(m_manualRedx,m_manualRedy);
		ColorxyY greencolor=ColorxyY(m_manualGreenx,m_manualGreeny);
		ColorxyY bluecolor=ColorxyY(m_manualBluex,m_manualBluey);
	    GetColorApp()->m_pColorReference = new CColorReference(m_colorStandard, m_whiteTarget,-1, " modified", 	savedRefWhite, redcolor, greencolor, bluecolor);
	} 
	else if (m_colorStandard == CUSTOM && m_whiteTarget == DCUST)	//Both
	{
		ColorxyY whitecolor=ColorxyY(m_manualWhitex,m_manualWhitey);
	    ColorxyY redcolor=ColorxyY(m_manualRedx,m_manualRedy);
		ColorxyY greencolor=ColorxyY(m_manualGreenx,m_manualGreeny);
		ColorxyY bluecolor=ColorxyY(m_manualBluex,m_manualBluey);
	    GetColorApp()->m_pColorReference = new CColorReference(m_colorStandard, m_whiteTarget,-1, " modified", ColorXYZ(whitecolor), redcolor, greencolor, bluecolor);
	} else //normal
	    GetColorApp()->m_pColorReference = new CColorReference(m_colorStandard, m_whiteTarget,-1);
	
	if ( ! isStartupApply )
	{
		if ( OriginalColorStandard != m_colorStandard || OriginalWhiteTarget != m_whiteTarget )
		{
			CWaitCursor	wait;
			GetColorApp() -> CreateCIEBitmaps ( FALSE );
		}
	}

	if(!isStartupApply)
	{
		if(m_appearancePropertiesPage.m_isModified)// || m_generalPropertiesPage.m_isModified)	
			AfxGetMainWnd()->SendMessage(WM_SYSCOLORCHANGE); // to update color changes 

		if( bViewsNeedUpdate )
		{
			CDocEnumerator docEnumerator;	// Update all views of all docs
			CDocument* pDoc;
			while ((pDoc=docEnumerator.Next())!=NULL) 
			{
//			   pDoc->UpdateAllViews(NULL, UPD_GENERALREFERENCES);
//			   pDoc->UpdateAllViews(NULL, UPD_SELECTEDCOLOR);
//			   pDoc->UpdateAllViews(NULL, UPD_GENERATORCONFIG);
			   pDoc->UpdateAllViews(NULL, UPD_EVERYTHING);
			}
			GetCColors(); //check for new colors 
//			AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	    }
	}
}

bool CColorHCFRConfig::SetGeneratorType(GeneratorType type)
{
	auto it = m_generatorTypes.find(type);
	if (it != m_generatorTypes.end())
	{
		m_generatorType = type;
		WriteProfileString("Defaults", "Generator", it->second);
		RefreshUse10bitLevels();	// grid flags are generator-dependent
		return true;
	}
	return false;
}

CColorHCFRConfig::GeneratorType CColorHCFRConfig::GetGeneratorType(const CString& generatorString) const
{
	GeneratorType generatorType = enumAutomatic;
	for (auto it = m_generatorTypes.begin(); it != m_generatorTypes.end(); it++)
	{
		if (it->second == generatorString)
		{
			generatorType = it->first;
			break;
		}
	}
	return generatorType;
}

CColorHCFRConfig::GeneratorType CColorHCFRConfig::GetGeneratorType() const
{
	return m_generatorType;
}

BOOL CColorHCFRConfig::IsProfileEntryDefined(LPCTSTR lpszSection,LPCTSTR lpszEntry)
{
	return GetProfileString(lpszSection,lpszEntry,"") != "";

}

CString CColorHCFRConfig::GetProfileString(LPCTSTR lpszSection,LPCTSTR lpszEntry,LPCTSTR lpszDefault)
{
   CHAR   inBuf[2048]; 
   GetPrivateProfileString (lpszSection, 
                            lpszEntry, 
                            lpszDefault, 
                            inBuf, 
                            2048, 
                            m_iniFileName); 
   return CString(inBuf);
}

BOOL CColorHCFRConfig::WriteProfileString(LPCTSTR lpszSection,LPCTSTR lpszEntry,LPCTSTR lpszValue)
{
	return WritePrivateProfileString(lpszSection, 
									 lpszEntry, 
									 lpszValue, 
									 m_iniFileName); 
}


UINT CColorHCFRConfig::GetProfileInt(LPCTSTR lpszSection,LPCTSTR lpszEntry,int nDefault)
{
   CString defaultValueStr;
   CString readStr;

   defaultValueStr.Format("%d",nDefault);
   readStr=GetProfileString(lpszSection, lpszEntry, defaultValueStr);
   return atoi(readStr);
}

BOOL CColorHCFRConfig::WriteProfileInt(LPCTSTR lpszSection,LPCTSTR lpszEntry,int nValue)
{
	CString valueStr;

	valueStr.Format("%d",nValue);
	return WriteProfileString(lpszSection,lpszEntry,valueStr); 
}

double CColorHCFRConfig::GetProfileDouble(LPCTSTR lpszSection,LPCTSTR lpszEntry,double nDefault)
{
   CString defaultValueStr;
   CString readStr;

   defaultValueStr.Format("%g",nDefault);
   readStr=GetProfileString(lpszSection, lpszEntry, defaultValueStr);
   return atof(readStr);
}

BOOL CColorHCFRConfig::WriteProfileDouble(LPCTSTR lpszSection,LPCTSTR lpszEntry,double nValue)
{
	CString valueStr;

	valueStr.Format("%g",nValue);
	return WriteProfileString(lpszSection,lpszEntry,valueStr); 
}

COLORREF CColorHCFRConfig::GetProfileColor(LPCTSTR lpszSection,LPCTSTR lpszEntry)
{
   CString colorStr=GetProfileString(lpszSection,lpszEntry,"Auto");
   if(colorStr=="Auto")
	   return CLR_DEFAULT;
   int r,g,b;
   sscanf_s(colorStr,"RGB(%d,%d,%d)",&r,&g,&b);
   return RGB(r,g,b);
}

BOOL CColorHCFRConfig::WriteProfileColor(LPCTSTR lpszSection,LPCTSTR lpszEntry,COLORREF nValue)
{
   CString colorStr;
   colorStr.Format("RGB(%d,%d,%d)",GetRValue(nValue),GetGValue(nValue),GetBValue(nValue));
   if(nValue==CLR_DEFAULT)
	   colorStr = "Auto";
   WriteProfileString(lpszSection,lpszEntry,colorStr);
   return WriteProfileString(lpszSection,lpszEntry,colorStr); 
}

void CColorHCFRConfig::PurgeHelpLanguageSection ()
{
	WritePrivateProfileSection ( "HelpFile", "\0\0", m_iniFileName );
}

void CColorHCFRConfig::DisplayHelp ( UINT nId, LPCSTR lpszTopic )
{
	BOOL	bDisplayed = FALSE;
	
	if ( lpszTopic )
		bDisplayed = ( HtmlHelp ( GetDesktopWindow (), m_chmFileName, HH_DISPLAY_TOPIC, (DWORD)(LPSTR) lpszTopic ) != NULL );
	else if ( nId )
		bDisplayed = ( HtmlHelp ( GetDesktopWindow (), m_chmFileName, HH_HELP_CONTEXT, (DWORD) nId ) != NULL );
	
	if ( ! bDisplayed )
		HtmlHelp ( GetDesktopWindow (), m_chmFileName, HH_DISPLAY_TOC, 0 );
}

void CColorHCFRConfig::EnsurePathExists ( CString strPath )
{
	CreateDirectory ( strPath, NULL );
}
// ---- Sensor correction files (.thc) ----
// The part of a source folder's name that tells its files apart from another
// folder's: "Etalon_Argyll" gives "Argyll".
static void HcfrThcFolderTag ( LPCSTR lpszSrcDir, LPSTR lpszTag, int nTagSize )
{
	char			szDir [ MAX_PATH ];
	const char *	pLeaf;
	int				nLen;

	lstrcpyn ( szDir, lpszSrcDir, MAX_PATH );
	nLen = strlen ( szDir );
	while ( nLen > 1 && szDir [ nLen - 1 ] == '\\' && szDir [ nLen - 2 ] != ':' )
		szDir [ -- nLen ] = '\0';

	pLeaf = strrchr ( szDir, '\\' );
	pLeaf = pLeaf ? pLeaf + 1 : szDir;

	// Every folder reaching here matched Etalon_*, but do not depend on it.
	if ( _strnicmp ( pLeaf, "Etalon_", 7 ) == 0 )
		pLeaf += 7;
	if ( * pLeaf == '\0' )
		pLeaf = "old";

	lstrcpyn ( lpszTag, pLeaf, nTagSize );
}

// A file already at the destination with the same size and last-write time is
// this same file, brought across by an earlier sweep: CopyFile preserves both.
// The migration is meant to run once, but the flag recording it lives in the
// INI, which a user can lose or start afresh, so a second sweep must not turn
// everything it already copied into a numbered duplicate.
static BOOL HcfrThcAlreadyCopied ( const WIN32_FIND_DATA * pSrc, LPCSTR lpszDst )
{
	WIN32_FILE_ATTRIBUTE_DATA	fad;

	if ( ! GetFileAttributesEx ( lpszDst, GetFileExInfoStandard, & fad ) )
		return FALSE;

	return ( fad.nFileSizeHigh == pSrc -> nFileSizeHigh
	      && fad.nFileSizeLow == pSrc -> nFileSizeLow
	      && CompareFileTime ( & fad.ftLastWriteTime, & pSrc -> ftLastWriteTime ) == 0 );
}

// Copy one .thc into the per-user folder. Every sensor used to have a folder of
// its own, so the same file name can appear in several of them; gathered into
// one folder they collide. CopyFile with bFailIfExists TRUE would simply not
// copy the second, leaving enumeration order to decide which of the two the
// user keeps and saying nothing about the one that went. Name the collider
// after the folder it came from - the very thing that told the two apart
// before - rather than losing it.
static void HcfrCopyOneThc ( LPCSTR lpszSrc, const WIN32_FIND_DATA * pwfd, LPCSTR lpszDestDir, LPCSTR lpszTag )
{
	char	szDst [ MAX_PATH ];
	char	szBase [ MAX_PATH ];
	char	szExt [ MAX_PATH ];
	char *	pExt;
	int		nLen;
	int		nTry;

	nLen = _snprintf ( szDst, sizeof ( szDst ), "%s%s", lpszDestDir, pwfd -> cFileName );
	if ( nLen < 0 || nLen >= (int) sizeof ( szDst ) )
		return;

	if ( CopyFile ( lpszSrc, szDst, TRUE ) )
		return;
	if ( GetLastError () != ERROR_FILE_EXISTS || HcfrThcAlreadyCopied ( pwfd, szDst ) )
		return;

	// Keep the tag out of the extension, so the copy is still a .thc.
	lstrcpyn ( szBase, pwfd -> cFileName, MAX_PATH );
	szExt [ 0 ] = '\0';
	pExt = strrchr ( szBase, '.' );
	if ( pExt )
	{
		lstrcpyn ( szExt, pExt, MAX_PATH );
		* pExt = '\0';
	}

	for ( nTry = 1 ; nTry <= 99 ; nTry ++ )
	{
		if ( nTry == 1 )
			nLen = _snprintf ( szDst, sizeof ( szDst ), "%s%s (%s)%s", lpszDestDir, szBase, lpszTag, szExt );
		else
			nLen = _snprintf ( szDst, sizeof ( szDst ), "%s%s (%s %d)%s", lpszDestDir, szBase, lpszTag, nTry, szExt );

		if ( nLen < 0 || nLen >= (int) sizeof ( szDst ) )
			return;
		if ( CopyFile ( lpszSrc, szDst, TRUE ) )
			return;
		if ( GetLastError () != ERROR_FILE_EXISTS || HcfrThcAlreadyCopied ( pwfd, szDst ) )
			return;
	}
}

// Copy every .thc from one folder into the per-user folder.
static void HcfrCopyThcFiles ( LPCSTR lpszSrcDir, LPCSTR lpszDestDir )
{
	char			szPattern [ MAX_PATH ];
	char			szTag [ MAX_PATH ];
	WIN32_FIND_DATA	wfd;
	HANDLE			hFind;
	int				nLen;

	nLen = _snprintf ( szPattern, sizeof ( szPattern ), "%s\\*.thc", lpszSrcDir );
	if ( nLen < 0 || nLen >= (int) sizeof ( szPattern ) )
		return;

	HcfrThcFolderTag ( lpszSrcDir, szTag, sizeof ( szTag ) );

	hFind = FindFirstFile ( szPattern, & wfd );
	if ( hFind == INVALID_HANDLE_VALUE )
		return;

	do
	{
		char	szSrc [ MAX_PATH ];
		int		nSrc;

		if ( wfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY )
			continue;

		nSrc = _snprintf ( szSrc, sizeof ( szSrc ), "%s\\%s", lpszSrcDir, wfd.cFileName );
		if ( nSrc > 0 && nSrc < (int) sizeof ( szSrc ) )
			HcfrCopyOneThc ( szSrc, & wfd, lpszDestDir, szTag );
	} while ( FindNextFile ( hFind, & wfd ) );

	FindClose ( hFind );
}

// Scan one install tree for the per-sensor Etalon_* folders earlier versions
// used. Etalon_HCFR is the only one the installer populates, and its files are
// corrections for the HCFR sensor, which this version cannot select - so it is
// skipped, to keep some sixty shipped files out of every user's list. The UAC
// VirtualStore mirror is the exception: nothing is redirected there unless the
// user wrote it, so that tree is taken whole.
static void HcfrScanForThc ( LPCSTR lpszBaseDir, LPCSTR lpszDestDir, BOOL bUserWritesOnly )
{
	char			szBase [ MAX_PATH ];
	char			szPattern [ MAX_PATH ];
	WIN32_FIND_DATA	wfd;
	HANDLE			hFind;
	int				nLen;

	if ( lpszBaseDir == NULL || *lpszBaseDir == '\0' )
		return;

	// The caller's path may or may not carry a trailing backslash.
	lstrcpyn ( szBase, lpszBaseDir, MAX_PATH );
	nLen = strlen ( szBase );
	while ( nLen > 1 && szBase [ nLen - 1 ] == '\\' && szBase [ nLen - 2 ] != ':' )
		szBase [ -- nLen ] = '\0';

	nLen = _snprintf ( szPattern, sizeof ( szPattern ), "%s\\Etalon_*", szBase );
	if ( nLen < 0 || nLen >= (int) sizeof ( szPattern ) )
		return;

	hFind = FindFirstFile ( szPattern, & wfd );
	if ( hFind == INVALID_HANDLE_VALUE )
		return;

	do
	{
		char	szSub [ MAX_PATH ];
		int		nSub;

		if ( ! ( wfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ) )
			continue;
		if ( ! bUserWritesOnly && _stricmp ( wfd.cFileName, "Etalon_HCFR" ) == 0 )
			continue;

		nSub = _snprintf ( szSub, sizeof ( szSub ), "%s\\%s", szBase, wfd.cFileName );
		if ( nSub > 0 && nSub < (int) sizeof ( szSub ) )
			HcfrCopyThcFiles ( szSub, lpszDestDir );
	} while ( FindNextFile ( hFind, & wfd ) );

	FindClose ( hFind );
}

// Bring across what earlier versions left in the install tree, and in the
// VirtualStore mirror UAC redirected a standard user's writes to.
static void HcfrMigrateThc ( LPCSTR lpszAppPath, LPCSTR lpszDestDir )
{
	HcfrScanForThc ( lpszAppPath, lpszDestDir, FALSE );

	if ( lpszAppPath != NULL && lpszAppPath [ 0 ] != '\0' && lpszAppPath [ 1 ] == ':' )
	{
		const char *	pLocalAppData = getenv ( "LOCALAPPDATA" );

		if ( pLocalAppData && *pLocalAppData )
		{
			char	szVirtual [ MAX_PATH ];
			int		nLen;

			// VirtualStore mirrors the install path minus its drive letter.
			nLen = _snprintf ( szVirtual, sizeof ( szVirtual ), "%s\\VirtualStore\\%s", pLocalAppData, lpszAppPath + 3 );
			if ( nLen > 0 && nLen < (int) sizeof ( szVirtual ) )
				HcfrScanForThc ( szVirtual, lpszDestDir, TRUE );
		}
	}
}

// Once per user profile, recorded in the INI the same way the settings
// migration is. Keying on the folder being empty instead would copy the old
// files back the moment a user deleted the last of them, and would re-sweep
// the install tree on every call for everyone who has nothing to migrate.
static void HcfrMigrateThcOnce ( CColorHCFRConfig * pConfig, LPCSTR lpszAppPath, LPCSTR lpszDestDir )
{
	if ( pConfig -> GetProfileInt ( "Defaults", "EtalonMigrated", 0 ) != 0 )
		return;

	HcfrMigrateThc ( lpszAppPath, lpszDestDir );
	pConfig -> WriteProfileInt ( "Defaults", "EtalonMigrated", 1 );
}

BOOL CColorHCFRConfig::GetEtalonPath ( CString & strPath )
{
	const char *	pAppData = getenv ( "APPDATA" );
	char			szParent [ MAX_PATH ];
	char			szEtalon [ MAX_PATH ];
	DWORD			dwAttributes;
	int				nLen;

	if ( pAppData == NULL || *pAppData == '\0' )
	{
		// No roaming profile to write into. Name the historical location so the
		// caller still has something to show, and report whether it is usable.
		strPath = m_ApplicationPath;
		strPath += "Etalon\\";
		CreateDirectory ( strPath, NULL );
		dwAttributes = GetFileAttributes ( strPath );
		return ( dwAttributes != INVALID_FILE_ATTRIBUTES
			  && ( dwAttributes & FILE_ATTRIBUTE_DIRECTORY ) != 0 );
	}

	// strPath is filled in on every path, including these: a caller that only
	// has it to name in a message must never be handed an empty string.
	nLen = _snprintf ( szParent, sizeof ( szParent ), "%s\\HCFR", pAppData );
	if ( nLen < 0 || nLen >= (int) sizeof ( szParent ) )
	{
		strPath = pAppData;
		strPath += "\\HCFR\\Etalon\\";
		SetLastError ( ERROR_FILENAME_EXCED_RANGE );
		return FALSE;
	}
	nLen = _snprintf ( szEtalon, sizeof ( szEtalon ), "%s\\Etalon", szParent );
	if ( nLen < 0 || nLen >= (int) sizeof ( szEtalon ) )
	{
		strPath = szParent;
		strPath += "\\Etalon\\";
		SetLastError ( ERROR_FILENAME_EXCED_RANGE );
		return FALSE;
	}

	strPath = szEtalon;
	strPath += '\\';

	// Only a directory will do: something else of that name would hand every
	// later call a path it cannot use.
	dwAttributes = GetFileAttributes ( szEtalon );
	if ( dwAttributes != INVALID_FILE_ATTRIBUTES )
	{
		if ( ! ( dwAttributes & FILE_ATTRIBUTE_DIRECTORY ) )
		{
			SetLastError ( ERROR_DIRECTORY );
			return FALSE;
		}

		// The folder existing does not say the migration has run: an earlier run
		// may have created it and then failed every copy, and the user can have
		// made it by hand. Whether to sweep is decided by the once-flag in the
		// INI and by nothing about the folder itself - see HcfrMigrateThcOnce.
		HcfrMigrateThcOnce ( this, m_ApplicationPath, strPath );
		return TRUE;
	}

	// %APPDATA% always exists; the two levels below it may not.
	CreateDirectory ( szParent, NULL );
	if ( ! CreateDirectory ( szEtalon, NULL ) )
	{
		// ERROR_ALREADY_EXISTS covers a file of that name as well as a folder.
		if ( GetLastError () != ERROR_ALREADY_EXISTS )
			return FALSE;

		dwAttributes = GetFileAttributes ( szEtalon );
		if ( dwAttributes == INVALID_FILE_ATTRIBUTES
		  || ! ( dwAttributes & FILE_ATTRIBUTE_DIRECTORY ) )
		{
			SetLastError ( ERROR_DIRECTORY );
			return FALSE;
		}
		HcfrMigrateThcOnce ( this, m_ApplicationPath, strPath );
		return TRUE;
	}

	HcfrMigrateThcOnce ( this, m_ApplicationPath, strPath );
	return TRUE;
}

std::vector<int> cTargetR;
std::vector<int> cTargetG;
std::vector<int> cTargetB;
std::vector<std::string> cTargetN;
std::vector<int> cTargetP;   // per-patch PatchNumber from the CSV (patch identity for provenance)
std::vector<PatchLabel> cTargetL;   // per-patch label from the codes (PatchLabel.h)
std::string nFile;
int numCC = 0;
int cTargetBits = 8;    // bit depth of the loaded patch list (for range-aware target decode)
int cTargetRange = -1;  // CSV range of the loaded patch list (-1 legacy/legal, 0 full, 1 legal, 2 extended)

void CColorHCFRConfig::GetCColors()
{
	GetCColorsFrom ( m_CCMode == USER ? GetActiveDocUserPatchSet () : NULL );
}

void CColorHCFRConfig::GetCColorsFrom(CUserPatchSet * pSet)
{
	// One shared resolver (drive/reference GenerateCC24Colors uses the same one) maps the CC mode
	// to its patch-list file. Inline-array modes (GCD/MCD/CMC/...) carry no CSV - their targets come
	// straight from GenerateCC24Colors, so clear and bail without touching disk or warning.
	CString fName;
	cTargetR.clear();
	cTargetG.clear();
	cTargetB.clear();
	cTargetN.clear();
	cTargetP.clear();
	cTargetL.clear();
	// Multi-set picker: with an active user patch set, the
	// definition comes from the set itself (self-contained - the source CSV may have
	// changed or be gone), and the same rows are installed as the libHCFR USER drive
	// override so target and drive stay consistent by construction. Every other path
	// through here clears the override, so it can never outlive this cache.
	if (m_CCMode == USER)
	{
		if (pSet)
		{
			nFile = pSet->name;
			cTargetBits = pSet->bits;
			cTargetRange = pSet->range;
			for (size_t i = 0; i < pSet->rows.size(); i++)
			{
				cTargetR.push_back(pSet->rows[i].r);
				cTargetG.push_back(pSet->rows[i].g);
				cTargetB.push_back(pSet->rows[i].b);
				cTargetN.push_back(pSet->rows[i].name);
				cTargetP.push_back(pSet->rows[i].patch);
				cTargetL.push_back(ClassifyPatch(pSet->rows[i].r, pSet->rows[i].g, pSet->rows[i].b, pSet->bits, pSet->range));
			}
			numCC = (int)pSet->rows.size();
			SetUserPatchOverride(pSet->rows, pSet->bits, pSet->range);
			return;
		}
		// One door: with no loaded sequence USER is an EMPTY state. The legacy
		// silent usercolors.csv read retired with the Custom Sequences mode -
		// any file, usercolors.csv included, is loaded via Open patch list.
		// (Legacy-document migration reads usercolors.csv by explicit path and
		// is unaffected.)
		ClearUserPatchOverride();
		numCC = 0;
		{
			CString strNone;
			strNone.LoadString(IDS_NO_SEQUENCE_LOADED);
			nFile = (LPCTSTR)strNone;
		}
		cTargetBits = 8;
		cTargetRange = -1;
		return;
	}
	ClearUserPatchOverride();
	if (!ResolveCCSetPath(m_CCMode, fName, NULL))
	{
		numCC = 0;
		nFile.clear();
		cTargetBits = 8;
		cTargetRange = -1;
		return;
	}
	// set-name for the display = file base name (migrated files no longer carry it inline)
	{ int sl = fName.ReverseFind('\\'); nFile = (LPCTSTR)(sl >= 0 ? fName.Mid(sl + 1) : fName); size_t dp = nFile.rfind(".csv"); if (dp != std::string::npos) nFile.erase(dp); }
	// Single shared parser (the one ReadColorsFromCsv uses): raw codes + names, plus the declared
	// bit depth + range so GetCColorsT can decode targets for ANY range (legal / full / extended).
	std::vector<CsvPatchRow> rows;
	int bits = 8, range = -1;
	int nRows = ReadCsvPatchRows(fName, rows, MAX_USER_CC_PATCH_SIZE, &bits, &range);
	cTargetBits = bits;
	cTargetRange = range;
	for (int i = 0; i < nRows; i++)
	{
		cTargetR.push_back(rows[i].r);
		cTargetG.push_back(rows[i].g);
		cTargetB.push_back(rows[i].b);
		cTargetN.push_back(rows[i].name);
		cTargetP.push_back(rows[i].patch);
		cTargetL.push_back(ClassifyPatch(rows[i].r, rows[i].g, rows[i].b, bits, range));
	}
	numCC = (nRows > 0) ? nRows : 0;   // 0 when the file is missing/unreadable, so size matches the vectors

	// Tell the user WHY the set is blank on a genuine open failure (-1), rather than showing a
	// silent empty grid. For built-in sequences this usually means a broken install or a different
	// user profile (the %APPDATA%\color file is absent). Gate on the path so repeat reloads of the
	// same missing file don't stack message boxes; a successful read re-arms the warning.
	static std::string s_lastMissingWarned;
	if (nRows < 0)
	{
		if (s_lastMissingWarned != (LPCTSTR)fName)
		{
			s_lastMissingWarned = (LPCTSTR)fName;
			CString fmt, msg;
			fmt.LoadString(IDS_CSV_FILE_NOT_FOUND);
			msg.Format(fmt, (LPCTSTR)fName);
			AfxMessageBox(msg, MB_OK | MB_ICONWARNING);
		}
	}
	else
	{
		s_lastMissingWarned.clear();
	}
}
ColorRGB CColorHCFRConfig::GetCColorsT(int index) 
{
	if (index >= 0 && index < (int)cTargetR.size())
			return ColorRGB( CsvCodeToPercent(cTargetR[index], cTargetBits, cTargetRange) / 100.,
			                 CsvCodeToPercent(cTargetG[index], cTargetBits, cTargetRange) / 100.,
			                 CsvCodeToPercent(cTargetB[index], cTargetBits, cTargetRange) / 100. );
	else
			return ColorRGB( 0.5, 0.5, 0.5 );
}

std::string CColorHCFRConfig::GetCColorsN(int index) 
{
			if (index == -1)
			 return nFile;
			else if (index >= 0 && index < (int)cTargetN.size())
		     return cTargetN[index];
			else
			 return "";
}

// Assemble the label provenance for patch `index` captured at import (patch#, name, bit
// depth, range). sequenceIndex stays -1 here - it is set at measure time. Bounds-guarded:
// an out-of-range index yields default (unknown) provenance.
CColorProvenance CColorHCFRConfig::GetCColorsProvenance(int index)
{
	CColorProvenance p;
	if (index >= 0 && index < (int)cTargetN.size())
	{
		p.patchNumber   = (index < (int)cTargetP.size()) ? cTargetP[index] : index;
		p.sequenceIndex = -1;
		p.srcBits       = cTargetBits;
		p.srcRange      = cTargetRange;
		p.name          = cTargetN[index];
		p.label         = GetCColorsLabel(index);
	}
	return p;
}

// The label of patch `index` of the loaded list; UNLABELED out of range or
// for an inline-array mode, which has no codes.
PatchLabel CColorHCFRConfig::GetCColorsLabel(int index)
{
	if (index >= 0 && index < (int)cTargetL.size())
		return cTargetL[index];
	return PatchLabel();
}

int CColorHCFRConfig::GetCColorsSize() 
{
    int cnt = 24;
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);
    if (isExtPat)
		cnt = numCC;
		else if (GetConfig()->m_CCMode == CCSG) 
			cnt = 96;
			else if (GetConfig()->m_CCMode == CMS || GetConfig()->m_CCMode == CPS ) 
				cnt = 19;
    return cnt;
}
