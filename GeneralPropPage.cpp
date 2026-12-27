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

// GeneralPropPage.cpp : implementation file
//

#include "stdafx.h"
#include "ColorHCFR.h"
#include "GeneralPropPage.h"
#include "RadioExchange.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

/////////////////////////////////////////////////////////////////////////////
// CGeneralPropPage property page

IMPLEMENT_DYNCREATE(CGeneralPropPage, CPropertyPageWithHelp)

CGeneralPropPage::CGeneralPropPage() : CPropertyPageWithHelp(CGeneralPropPage::IDD)
{
	//{{AFX_DATA_INIT(CGeneralPropPage)
	m_doMultipleInstance = FALSE;
	m_doUpdateCheck = FALSE;
	m_updateRing = 0;
	m_bDisplayTestColors = TRUE;
	m_latencyTime = 0;
	m_ablFreq = 10;
	m_ablDuration = 500;
	m_ablLevel = 50;
	m_doSavePosition = FALSE;
	m_bContinuousMeasures = TRUE;
	m_bLatencyBeep = FALSE;
	bDisplayRT = TRUE;
	m_bABL = FALSE;
	m_BWColorsToAdd = -1;
	m_bDetectPrimaries = TRUE;
	m_useHSV = FALSE;
	m_isSettling = FALSE;
	m_bUseRoundDown = FALSE;
	m_bUse10bit = FALSE;
	m_bDisableHighDPI = FALSE;
	//}}AFX_DATA_INIT

	m_isModified = FALSE;
}

CGeneralPropPage::~CGeneralPropPage()
{
}

void CGeneralPropPage::DoDataExchange(CDataExchange* pDX)
{
	CPropertyPageWithHelp::DoDataExchange(pDX);
	//{{AFX_DATA_MAP(CGeneralPropPage)
	DDX_Check(pDX, IDC_CHECK_MULTIPLEINSTANCE, m_doMultipleInstance);
	DDX_Check(pDX, IDC_CHECK_UPDATE, m_doUpdateCheck);
	// The update-channel combo only exists in language DLLs that have been
	// updated with it; exchange only when present so older localizations
	// (which keep just the checkbox) still work.
	if (GetDlgItem(IDC_COMBO_UPDATE_RING) != NULL)
		DDX_CBIndex(pDX, IDC_COMBO_UPDATE_RING, m_updateRing);
	DDX_Check(pDX, IDC_CHECK_COLORS, m_bDisplayTestColors);
	DDX_Text(pDX, IDC_EDIT_IRIS_TIME, m_latencyTime);
	DDX_Text(pDX, IDC_EDIT_IRIS_TIME2, m_ablFreq);
	DDX_Text(pDX, IDC_EDIT_IRIS_TIME3, m_ablDuration);
	DDX_Text(pDX, IDC_EDIT_IRIS_TIME4, m_ablLevel);
	DDV_MinMaxInt(pDX, m_latencyTime, -30000, 30000);
	DDV_MinMaxInt(pDX, m_ablFreq, 1, 100);
	DDV_MinMaxInt(pDX, m_ablDuration, 100, 10000);
	DDV_MinMaxInt(pDX, m_ablLevel, 0, 100);
	DDX_Check(pDX, IDC_CHECK_SAVEPOSITION, m_doSavePosition);
	DDX_Check(pDX, IDC_CHECK_CONTINUOUS, m_bContinuousMeasures);
	DDX_Check(pDX, IDC_CHECK_BEEP, m_bLatencyBeep);
	DDX_Check(pDX, IDC_CHECK_DISPLAYRT, bDisplayRT);
	DDX_Check(pDX, IDC_CHECK_DISABLEDPI, m_bDisableHighDPI);
	DDX_Check(pDX, IDC_CHECK_ABL, m_bABL);
	static const UINT kBWColorsRadios[] =
		{ IDC_RADIO1, IDC_RADIO2, IDC_RADIO3 };
	DDX_RadioByID(pDX, m_BWColorsToAdd, kBWColorsRadios);
	DDX_Check(pDX, IDC_CHECK_DETECT_PRIMARIES, m_bDetectPrimaries);
	DDX_Check(pDX, IDC_IS_SETTLING, m_isSettling);
	DDX_Check(pDX, IDC_CHECK_USE_HSV, m_useHSV);
	DDX_Control(pDX, IDC_CHECK_USE_ROUNDDOWN, m_bUseRoundDownCtrl);
	DDX_Control(pDX, IDC_CHECK_USE_10bit, m_bUse10bitCtrl);
	DDX_Check(pDX, IDC_CHECK_USE_ROUNDDOWN, m_bUseRoundDown);
	bool DVD = (GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual);
	if (DVD)
	{
		// Manual (disc) generator: the box is the manual pattern-levels value.
		DDX_Check(pDX, IDC_CHECK_USE_10bit, m_bUse10bit);
		if (GetConfig()->m_GammaOffsetType == 5)
		{
			m_bUse10bitCtrl.EnableWindow(TRUE);
			m_bUseRoundDownCtrl.EnableWindow(FALSE);
			m_bUseRoundDown = FALSE;
		}
		else
		{
			m_bUseRoundDownCtrl.EnableWindow(TRUE);
			m_bUse10bitCtrl.EnableWindow(FALSE);
			m_bUse10bit = FALSE;
		}
	}
	else
	{
		// Automatic generator: the box only SHOWS the selected output's pattern levels
		// (libHCFR/PatternLevels.h); the generator page is the one place to set them.
		// The shown state is never read back, so it cannot reach m_bUse10bit or
		// References/Use10bit; the manual value is cleared here exactly as before.
		if (!pDX->m_bSaveAndValidate)
			CheckDlgButton(IDC_CHECK_USE_10bit, GetConfig()->GetUse10bitLevels() ? BST_CHECKED : BST_UNCHECKED);
		m_bUse10bitCtrl.EnableWindow(FALSE);
		m_bUseRoundDownCtrl.EnableWindow(FALSE);
		m_bUse10bit = FALSE;
		m_bUseRoundDown = FALSE;
	}
	//}}AFX_DATA_MAP
}


BEGIN_MESSAGE_MAP(CGeneralPropPage, CPropertyPageWithHelp)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_MULTIPLEINSTANCE, IDC_CHECK_MULTIPLEINSTANCE, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_MULTIPLEINSTANCE, IDC_CHECK_UPDATE, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_SAVEPOSITION, IDC_CHECK_SAVEPOSITION, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_COLORS, IDC_CHECK_COLORS, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_CONTINUOUS, IDC_CHECK_CONTINUOUS, OnControlClicked)
    ON_CONTROL_RANGE(EN_CHANGE, IDC_EDIT_IRIS_TIME, IDC_EDIT_IRIS_TIME, OnControlClicked)
    ON_CONTROL_RANGE(EN_CHANGE, IDC_EDIT_IRIS_TIME2, IDC_EDIT_IRIS_TIME2, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_RADIO1, IDC_RADIO3, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_BEEP, IDC_CHECK_BEEP, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_DISPLAYRT, IDC_CHECK_DISPLAYRT, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_DISABLEDPI, IDC_CHECK_DISABLEDPI, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_ABL, IDC_CHECK_ABL, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_DETECT_PRIMARIES, IDC_CHECK_DETECT_PRIMARIES, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_USE_HSV, IDC_CHECK_USE_HSV, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_IS_SETTLING, IDC_IS_SETTLING, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_USE_ROUNDDOWN, IDC_CHECK_USE_ROUNDDOWN, OnControlClicked)
    ON_CONTROL_RANGE(BN_CLICKED, IDC_CHECK_USE_10bit, IDC_CHECK_USE_10bit, OnControlClicked)
    ON_CBN_SELCHANGE(IDC_COMBO_UPDATE_RING, OnUpdateRingChanged)
	//{{AFX_MSG_MAP(CGeneralPropPage)
		// NOTE: the ClassWizard will add message map macros here
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()

/////////////////////////////////////////////////////////////////////////////
// CGeneralPropPage message handlers

void CGeneralPropPage::OnControlClicked(UINT nID) 
{
	// m_isModified becomes true only when Continuous Reading flag changes. This flag
	// allow parent dialog to send a WM_SYSCOLORCHANGE message to all DataSetView to change
	// measurement button look (camera or start icon).
	bool DVD = (GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual);
	if (DVD)
	{
		if (GetConfig()->m_GammaOffsetType == 5)
		{
			m_bUse10bitCtrl.EnableWindow(TRUE);
			m_bUseRoundDownCtrl.EnableWindow(FALSE);
			m_bUseRoundDown = FALSE;
		}
		else
		{
			m_bUseRoundDownCtrl.EnableWindow(TRUE);
			m_bUse10bitCtrl.EnableWindow(FALSE);
			m_bUse10bit = FALSE;
		}
	}
	else
	{
		m_bUse10bitCtrl.EnableWindow(FALSE);
		m_bUseRoundDownCtrl.EnableWindow(FALSE);
		m_bUse10bit = FALSE;
		m_bUseRoundDown = FALSE;
	}

	if ( nID == IDC_CHECK_CONTINUOUS || IDC_CHECK_USE_ROUNDDOWN || IDC_CHECK_USE_10bit )
    {
		m_isModified=TRUE;
    	SetModified(TRUE);
    }
	
}

BOOL CGeneralPropPage::OnApply() 
{
	if (m_bDisableHighDPI)
		GetConfig()->isHighDPI = FALSE;
	else
		// Match LoadSettings(): real DPI scale >=150% OR the legacy >1080p heuristic.
		GetConfig()->isHighDPI = ( GetConfig()->GetDpiForHWND(NULL) >= 144 )
			|| ((GetSystemMetrics(SM_CXSCREEN) > 1920)&&(GetSystemMetrics(SM_CYSCREEN) > 1080));

    GetConfig()->ApplySettings(FALSE);
	m_isModified=FALSE;
    return CPropertyPageWithHelp::OnApply();
}

UINT CGeneralPropPage::GetHelpId ( LPSTR lpszTopic )
{
	return HID_PREF_GENERAL;
}

BOOL CGeneralPropPage::OnInitDialog()
{
	CPropertyPageWithHelp::OnInitDialog();

	// Fill the update-channel combo when the loaded language DLL provides it.
	CComboBox* pRing = (CComboBox*) GetDlgItem(IDC_COMBO_UPDATE_RING);
	if (pRing != NULL)
	{
		pRing->ResetContent();
		CString sStable, sPre;
		sStable.LoadString(IDS_UPDATE_RING_STABLE);
		sPre.LoadString(IDS_UPDATE_RING_PRERELEASE);
		pRing->AddString(sStable);
		pRing->AddString(sPre);
		if (m_updateRing < 0 || m_updateRing > 1)
			m_updateRing = 0;
		pRing->SetCurSel(m_updateRing);
	}

	return TRUE;
}

void CGeneralPropPage::OnUpdateRingChanged()
{
	m_isModified = TRUE;
	SetModified(TRUE);
}
