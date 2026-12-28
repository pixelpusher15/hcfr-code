/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2008 Association Homecinema Francophone.  All rights reserved.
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
//    Georges GALLERAND
//    John Adcock
//    Ian C
/////////////////////////////////////////////////////////////////////////////

// ArgyllSensorPropPage.cpp : implementation file
//

#include "stdafx.h"
#include "ColorHCFR.h"
#include "ArgyllSensor.h"
#include "ArgyllSensorPropPage.h"
#include "MeterCorrectionStep.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

// Local control IDs for the programmatically-created spectral-correction row.
// Kept out of resource.h (and the .rc templates) on purpose; values are well
// clear of the dialog's template control ids (1266..1292).
#define IDC_ARGYLL_SPECTRAL_BROWSE   1600
#define IDC_ARGYLL_SPECTRAL_CLEAR    1601
#define IDC_ARGYLL_SPECTRAL_STATUS   1602

/////////////////////////////////////////////////////////////////////////////
// CArgyllSensorPropPage property page

IMPLEMENT_DYNCREATE(CArgyllSensorPropPage, CPropertyPageWithHelp)

CArgyllSensorPropPage::CArgyllSensorPropPage() : CPropertyPageWithHelp(CArgyllSensorPropPage::IDD)
{
    //{{AFX_DATA_INIT(CArgyllSensorPropPage)
    m_DisplayType = 0;
    m_SpectralType = "Default";
    m_intTime = 1;
    m_ReadingType = 0;
    m_MeterName = "";
    m_DebugMode = FALSE;
    m_HiRes = FALSE;
    m_Adapt = FALSE;
    //}}AFX_DATA_INIT
    m_bNotifyAmbientSwitch = FALSE;
    m_DisableAIO = FALSE;
    m_AIOEnabled = FALSE;
}

CArgyllSensorPropPage::~CArgyllSensorPropPage()
{
}

void CArgyllSensorPropPage::DoDataExchange(CDataExchange* pDX)
{
    CPropertyPageWithHelp::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_ARGYLLSENSOR_DISPLAYTYPE_COMBO, m_DisplayTypeCombo);
    DDX_Control(pDX, IDC_ARGYLLSENSOR_SPECTRALTYPE_COMBO, m_SpectralTypeCombo);
    DDX_Control(pDX, IDC_ARGYLLSENSOR_INTTIME_COMBO, m_IntTypeCombo);
    DDX_Control(pDX, IDC_ARGYLL_SENSOR_HIRES, m_HiResCheckBox);
//    DDX_Control(pDX, IDC_ARGYLL_SENSOR_ADAPT, m_AdaptCheckBox);

    if(m_DisplayTypeCombo.GetCount() == 0)
    {
        m_pSensor->FillDisplayTypeCombo(m_DisplayTypeCombo);
    }
    m_DisplayTypeCombo.EnableWindow((m_DisplayTypeCombo.GetCount() != 0)?TRUE:FALSE);
    if (m_SpectralTypeCombo.GetCurSel() == CB_ERR)
    {
        m_pSensor->FillSpectralTypeCombo(m_SpectralTypeCombo);
        m_SpectralTypeCombo.SetCurSel(0);
    }
    m_SpectralTypeCombo.EnableWindow(m_obTypeEnabled);
    m_IntTypeCombo.EnableWindow(m_intTimeEnabled);

    m_HiResCheckBox.EnableWindow(m_HiResCheckBoxEnabled);
    // m_AdaptCheckBox is created programmatically in OnInitDialog; guard against
    // a NULL HWND here (this exchange also runs during base OnInitDialog, before
    // the control exists).
    if (::IsWindow(m_AdaptCheckBox.GetSafeHwnd()))
        m_AdaptCheckBox.EnableWindow(m_AIOEnabled);
	m_HiRes = (m_HiResCheckBoxEnabled?m_HiRes:0);

    if ( m_DisplayTypeCombo.GetCount() == 0 && m_ReadingType == 0 && m_MeterName == "X-Rite i1 DisplayPro, ColorMunki Display" )
    {
        m_ReadingType = 2;
        // Defer the modal notification: showing a message box inside DoDataExchange
        // re-enters the modal loop mid data-transfer (MFC winocc.cpp assert) and can
        // pop during a measurement. Flag it and notify from OnSetActive instead.
        m_bNotifyAmbientSwitch = TRUE;
    }

    DDX_CBIndex(pDX, IDC_ARGYLLSENSOR_DISPLAYTYPE_COMBO, m_DisplayType);
    // The list shows display names; m_SpectralType keeps the stored (driver) name.
    CString shownObserver(MeterCorrectionStep::ObserverDisplayName(m_SpectralType));
    DDX_CBString(pDX, IDC_ARGYLLSENSOR_SPECTRALTYPE_COMBO, shownObserver);
    if (pDX->m_bSaveAndValidate)
        m_SpectralType = MeterCorrectionStep::ObserverStoredName(shownObserver);
    DDX_CBIndex(pDX, IDC_ARGYLLSENSOR_INTTIME_COMBO, m_intTime);
	DDX_CBIndex(pDX, IDC_ARGYLLSENSOR_READINGTYPE_COMBO, m_ReadingType);
    DDX_Text(pDX, IDC_ARGYLLSENSOR_METER_NAME, m_MeterName);
    DDX_Check(pDX, IDC_ARGYLL_SENSOR_DEBUG_CB, m_DebugMode);
    DDX_Check(pDX, IDC_ARGYLL_SENSOR_HIRES, m_HiRes);

    // The "Disable AIO" checkbox is created programmatically (see OnInitDialog),
    // so transfer its state by hand rather than via a resource-bound DDX_Check.
    if (pDX->m_bSaveAndValidate && ::IsWindow(m_AdaptCheckBox.GetSafeHwnd()))
        m_DisableAIO = (m_AdaptCheckBox.GetCheck() == BST_CHECKED);
    else if (!pDX->m_bSaveAndValidate && ::IsWindow(m_AdaptCheckBox.GetSafeHwnd()))
        m_AdaptCheckBox.SetCheck(m_DisableAIO ? BST_CHECKED : BST_UNCHECKED);
}


BEGIN_MESSAGE_MAP(CArgyllSensorPropPage, CPropertyPageWithHelp)
    //{{AFX_MSG_MAP(CArgyllSensorPropPage)
    ON_BN_CLICKED(IDC_ARGYLL_CALIBRATE, OnCalibrate)
    //}}AFX_MSG_MAP
    ON_BN_CLICKED(IDC_ARGYLL_SPECTRAL_BROWSE, OnSpectralBrowse)
    ON_BN_CLICKED(IDC_ARGYLL_SPECTRAL_CLEAR, OnSpectralClear)
    // The selections a Calibrate commits and that can change what it does. Not the
    // Display Type: it cannot (MeterCalibrationRule.h), and a re-evaluation is a
    // device command on some meters (the i1Pro3's board temperature read).
    ON_CBN_SELCHANGE(IDC_ARGYLLSENSOR_READINGTYPE_COMBO, OnCalibrateSelectionChange)
    ON_BN_CLICKED(IDC_ARGYLL_SENSOR_HIRES, OnCalibrateSelectionChange)
END_MESSAGE_MAP()

/////////////////////////////////////////////////////////////////////////////
// CArgyllSensorPropPage message handlers
/////////////////////////////////////////////////////////////////////////////

void CArgyllSensorPropPage::OnCalibrate()
{
    UpdateData(TRUE);
    // The page's settings (an Init when one changed), then Calibrate's own Init.
    // Either can change the correction, so the status line, Clear, Browse and
    // Calibrate are refreshed after them. One message per failure per click: a
    // commit that failed and said so (its Init's failure, or that the settings were
    // not kept) runs no Calibrate. The button follows the meter only as of the
    // page's last refresh - a DDE command can run a failed start for this document
    // or another one on the meter while the sheet is open - so a click that finds
    // no meter, at the commit or at Calibrate's Init (INIT_FAILED_SILENT, nothing
    // shown), says so. Every later meter call in the sheet checks for a lost meter.
    const CArgyllSensor::InitResult commit = m_pSensor->CommitPageSettings();
    CArgyllSensor::InitResult init = commit;
    if ( commit == CArgyllSensor::INIT_OK )
        m_pSensor->Calibrate(&init);
    else
        UpdateData(FALSE);      // a failed commit put the sensor's settings back on the page
    if ( init == CArgyllSensor::INIT_FAILED_SILENT )
        CArgyllSensor::ShowSheetNotice( IDS_ARGYLL_METER_UNAVAILABLE );
    RefreshSpectralStatus();
}


UINT CArgyllSensorPropPage::GetHelpId ( LPSTR lpszTopic )
{
    return HID_SENSOR_EYEONE;
}

BOOL CArgyllSensorPropPage::OnSetActive() 
{
    // TODO: Add your specialized code here and/or call the base class
    if (m_SpectralType == "")
        m_SpectralType = "Default";
    BOOL bRet = CPropertyPageWithHelp::OnSetActive();
    if (bRet && m_bNotifyAmbientSwitch)
    {
        m_bNotifyAmbientSwitch = FALSE;
        GetColorApp()->InMeasureMessageBox("Diffuser is deployed, switching to Ambient mode","Wrong mode!",MB_OK);
    }
    return bRet;
}

CWnd* CArgyllSensorPropPage::FindRowLabel(CWnd* pCtrl)
{
    if (pCtrl == NULL)
        return NULL;
    CRect rcCtrl;
    pCtrl->GetWindowRect(&rcCtrl);   // screen coords
    CWnd* pBest = NULL;
    int bestRight = -1000000;
    for (CWnd* pChild = GetWindow(GW_CHILD); pChild != NULL; pChild = pChild->GetNextWindow())
    {
        TCHAR cls[32] = {0};
        ::GetClassName(pChild->GetSafeHwnd(), cls, 32);
        if (_tcsicmp(cls, _T("Static")) != 0)
            continue;
        CRect rc;
        pChild->GetWindowRect(&rc);
        // require vertical overlap with the control's row and sit to its left
        if (rc.bottom <= rcCtrl.top || rc.top >= rcCtrl.bottom)
            continue;
        if (rc.right > rcCtrl.left + 4)
            continue;
        if (rc.right > bestRight)
        {
            bestRight = rc.right;
            pBest = pChild;
        }
    }
    return pBest;
}

BOOL CArgyllSensorPropPage::OnInitDialog()
{
    BOOL bRet = CPropertyPageWithHelp::OnInitDialog();

    // The five language dialog templates are authored differently, which caused
    // overlapping/clipped controls. To make every language render identically, the
    // whole page is laid out here at runtime to one fixed design: every control is
    // positioned absolutely (template positions are ignored), with the note and the
    // Hi-Res caption auto-sized so multi-line text in any language has room.
    struct Mapper {
        HWND h;
        CPoint at(int x, int y) { CRect r(x, y, x + 1, y + 1); ::MapDialogRect(h, &r); return CPoint(r.left, r.top); }
        int w(int n) { CRect r(0, 0, n, 1); ::MapDialogRect(h, &r); return r.right; }
        int ht(int n) { CRect r(0, 0, 1, n); ::MapDialogRect(h, &r); return r.bottom; }
    } M = { GetSafeHwnd() };

    // Wrapped text height (px) for a control's caption at a given pixel width.
    struct Measure {
        CWnd* pg;
        int operator()(CWnd* c, int wpx) {
            CString s; c->GetWindowText(s);
            CFont* pf = c->GetFont(); if (pf == NULL) pf = pg->GetFont();
            CClientDC dc(c); CFont* pOld = dc.SelectObject(pf);
            CRect tr(0, 0, wpx, 0); dc.DrawText(s, &tr, DT_CALCRECT | DT_WORDBREAK);
            if (pOld) dc.SelectObject(pOld);
            return tr.Height();
        }
    } measure = { this };

    const int COL = 81, LBLX = 13, GRPW = 299;
    int glyphPx = ::GetSystemMetrics(SM_CXMENUCHECK) + 6;
    int lineHpx = M.ht(9);
    int gapPx   = M.ht(3);

    // Locate the two group boxes (top = Configuration, bottom = Calibration) and
    // the note (largest static), so they can be retitled / repositioned without ids.
    CWnd *pCfg = NULL, *pCal = NULL, *pNote = NULL;
    int cfgTop = INT_MAX, calTop = INT_MIN; long noteArea = 0;
    for (CWnd* ch = GetWindow(GW_CHILD); ch != NULL; ch = ch->GetNextWindow())
    {
        TCHAR cls[32] = {0}; ::GetClassName(ch->GetSafeHwnd(), cls, 32);
        CRect rc; ch->GetWindowRect(&rc); ScreenToClient(&rc);
        if (_tcsicmp(cls, _T("Button")) == 0 && (ch->GetStyle() & BS_TYPEMASK) == BS_GROUPBOX)
        {
            if (rc.top < cfgTop) { cfgTop = rc.top; pCfg = ch; }
            if (rc.top > calTop) { calTop = rc.top; pCal = ch; }
        }
        else if (_tcsicmp(cls, _T("Static")) == 0)
        {
            long a = (long)rc.Width() * rc.Height();
            if (a > noteArea) { noteArea = a; pNote = ch; }
        }
    }

    // Field rows: capture each label (at its template position) before moving.
    UINT fieldIds[] = { IDC_ARGYLLSENSOR_METER_NAME, IDC_ARGYLLSENSOR_DISPLAYTYPE_COMBO,
        IDC_ARGYLLSENSOR_READINGTYPE_COMBO, IDC_ARGYLLSENSOR_SPECTRALTYPE_COMBO, IDC_ARGYLLSENSOR_INTTIME_COMBO };
    CWnd* fieldLabels[5];
    for (int i = 0; i < 5; ++i) fieldLabels[i] = FindRowLabel(GetDlgItem(fieldIds[i]));

    // A meter with a correction page (MeterCorrectionPage.h) chooses its Display Type
    // there, with the corrections it decides between: the row is hidden here and the
    // rows below it move up.
    const bool correctionPage = ( m_pSensor != NULL && m_pSensor->HasCorrectionStep() );
    int rowY[]   = { 16, 32, 48, 64, 80 };
    int fieldW[] = { 210, 210, 210, 210, 110 };
    if (correctionPage)
    {
        for (int i = 2; i < 5; ++i) rowY[i] -= 16;
        if (fieldLabels[1] != NULL) fieldLabels[1]->ShowWindow(SW_HIDE);
        fieldLabels[1] = NULL;
        CWnd* pDt = GetDlgItem(IDC_ARGYLLSENSOR_DISPLAYTYPE_COMBO);
        if (pDt != NULL) pDt->ShowWindow(SW_HIDE);
    }
    for (int i = 0; i < 5; ++i)
    {
        CWnd* c = GetDlgItem(fieldIds[i]);
        if (correctionPage && fieldIds[i] == IDC_ARGYLLSENSOR_DISPLAYTYPE_COMBO)
            c = NULL;
        if (c != NULL)
        {
            CPoint p = M.at(COL, rowY[i]);
            int h = (fieldIds[i] == IDC_ARGYLLSENSOR_METER_NAME) ? M.ht(12) : M.ht(90);  // combos keep dropdown height
            c->MoveWindow(p.x, p.y, M.w(fieldW[i]), h);
        }
        if (fieldLabels[i] != NULL)
        {
            CPoint lp = M.at(LBLX, rowY[i] + 3);
            fieldLabels[i]->MoveWindow(lp.x, lp.y, M.w(64), M.ht(9));
        }
    }

    // Checkboxes: Disable-AIO (top) then Use-Hi-Res (below), each auto-sized.
    int chkWpx = M.w(212);
    int chkTextPx = chkWpx - glyphPx;
    CPoint aioPt = M.at(COL, correctionPage ? 80 : 96);
    if (!::IsWindow(m_AdaptCheckBox.GetSafeHwnd()))   // recreate (page reused across opens)
    {
        if (m_AdaptCheckBox.GetSafeHwnd() != NULL) m_AdaptCheckBox.Detach();
        CString sAIO; sAIO.LoadString(IDS_DISABLE_AIO);   // localized caption
        m_AdaptCheckBox.Create(sAIO, WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | BS_MULTILINE | WS_TABSTOP,
            CRect(aioPt.x, aioPt.y, aioPt.x + chkWpx, aioPt.y + lineHpx), this, IDC_ARGYLL_SENSOR_ADAPT);
        m_AdaptCheckBox.SetFont(GetFont());
    }
    int hAio = lineHpx;
    if (::IsWindow(m_AdaptCheckBox.GetSafeHwnd()))
    {
        int th = measure(&m_AdaptCheckBox, chkTextPx); hAio = (th + 2 > lineHpx) ? th + 2 : lineHpx;
        m_AdaptCheckBox.MoveWindow(aioPt.x, aioPt.y, chkWpx, hAio);
        m_AdaptCheckBox.SetCheck(m_DisableAIO ? BST_CHECKED : BST_UNCHECKED);
        m_AdaptCheckBox.EnableWindow(m_AIOEnabled);
    }
    int yHiRes = aioPt.y + hAio + gapPx;
    int hHiRes = lineHpx;
    CWnd* pHiRes = GetDlgItem(IDC_ARGYLL_SENSOR_HIRES);
    if (pHiRes != NULL)
    {
        int th = measure(pHiRes, chkTextPx); hHiRes = (th + 2 > lineHpx) ? th + 2 : lineHpx;
        pHiRes->MoveWindow(aioPt.x, yHiRes, chkWpx, hHiRes);
    }
    int chkBottom = yHiRes + hHiRes;

    // Configuration group encloses the fields + checkboxes.
    if (pCfg != NULL)
    {
        CPoint g = M.at(5, 4);
        pCfg->MoveWindow(g.x, g.y, M.w(GRPW), (chkBottom + gapPx) - g.y);
    }

    // Meter Calibration group: full width, retitled, with the note inside (top) and
    // the Calibrate button centred below it.
    int calTopPx = chkBottom + gapPx + M.ht(4);
    if (pCal != NULL) { CString s; s.LoadString(IDS_METER_CALIBRATION); pCal->SetWindowText(s); }

    int noteTop = calTopPx + M.ht(11);
    int noteWpx = M.w(280);
    int noteH = lineHpx;
    if (pNote != NULL)
    {
        CString s; s.LoadString(IDS_CAL_NOTE); pNote->SetWindowText(s);
        pNote->ModifyStyle(WS_BORDER, 0);
        pNote->ModifyStyleEx(WS_EX_CLIENTEDGE | WS_EX_DLGMODALFRAME, WS_EX_STATICEDGE);
        int th = measure(pNote, noteWpx - M.w(8)); int want = th + M.ht(6);
        noteH = (want > lineHpx) ? want : lineHpx;
        CPoint np = M.at(LBLX, 0);
        pNote->SetWindowPos(NULL, np.x, noteTop, noteWpx, noteH, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    int btnW = M.w(70), btnH = M.ht(14);
    int btnX = M.at(5, 0).x + (M.w(GRPW) - btnW) / 2;
    int btnY = noteTop + noteH + M.ht(6);
    CWnd* pBtn = GetDlgItem(IDC_ARGYLL_CALIBRATE);
    if (pBtn != NULL) pBtn->MoveWindow(btnX, btnY, btnW, btnH);

    int calBottom = btnY + btnH + M.ht(6);
    if (pCal != NULL) { CPoint cp = M.at(5, 0); pCal->MoveWindow(cp.x, calTopPx, M.w(GRPW), calBottom - calTopPx); }

    // Spectral (ccss/CSV) correction row - for meters that support spectral samples
    // (i1D3 etc.), and ALSO whenever a correction is already loaded. That second case
    // matters because MeterSupportsSpectralSamples() is false the moment m_meter is
    // NULL, which is exactly the state Init() warns about on a failed connect: it
    // tells the user the readings are uncorrected "until it is re-applied or cleared
    // in the sensor properties". With the meter unplugged - or the .ccss moved - the
    // row was not built at all, so there was no Clear button to obey that instruction
    // with, nothing else clears m_spectralCorrectionPath, and the stale correction
    // kept HasSpectralCorrection() TRUE, which additionally blocks every matrix
    // calibration behind ConfirmMatrixCalOverSpectral. Browse is disabled instead
    // of hidden in that state, since loading a new sample needs a live meter.
    // Programmatic so no .rc template is needed.
    // Placed directly under the calibration group; the Debug checkbox follows it.
    // Not on a meter with a correction page, which has its own choice for the
    // spectral correction (and its None removes one).
    int rowBottom = calBottom;   // bottom of the last laid-out row
    if ( m_pSensor != NULL && !correctionPage
      && ( m_pSensor->MeterSupportsSpectralSamples() || m_pSensor->HasSpectralCorrection() ) )
    {
        // NOTE: the mapper M.at() takes design-unit coordinates. calBottom is
        // already a raw screen Y (built from M.ht() offsets), so only the X is
        // taken from the mapper; the Y values are used as raw screen pixels.
        // Feeding calBottom back into M.at() would re-scale it and push the row
        // far off the page.
        int specX = M.at(LBLX, 0).x;
        int specTop = calBottom + M.ht(1);   // just under the calibration group
        // Two lines: the status carries the ccss description, which for an Argyll
        // or DisplayCAL file is the display plus the reference instrument (64
        // characters is ordinary) and ran under the buttons on one line. SS_LEFT
        // wraps at words; the height is fixed rather than measured because the
        // text changes on Browse/Clear after this layout has run.
        int specH = 2 * lineHpx;
        if ( !::IsWindow(m_spectralStatus.GetSafeHwnd()) )
            m_spectralStatus.Create("", WS_CHILD | WS_VISIBLE | SS_LEFT,
                CRect(specX, specTop, specX + M.w(280), specTop + specH), this, IDC_ARGYLL_SPECTRAL_STATUS);
        m_spectralStatus.SetFont(GetFont());
        m_spectralStatus.MoveWindow(specX, specTop, M.w(280), specH);

        int btnY = specTop + specH + M.ht(2);
        int bw = M.w(64), bh = M.ht(12), gap = M.w(6);
        if ( !::IsWindow(m_spectralBrowseBtn.GetSafeHwnd()) )
        {
            CString sBrowse; sBrowse.LoadString(IDS_SPECTRAL_BROWSE);
            m_spectralBrowseBtn.Create(sBrowse, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                CRect(specX, btnY, specX + bw, btnY + bh), this, IDC_ARGYLL_SPECTRAL_BROWSE);
        }
        m_spectralBrowseBtn.SetFont(GetFont());
        m_spectralBrowseBtn.MoveWindow(specX, btnY, bw, bh);
        // Needs a live meter to read a sample into; Clear stays available so a stale
        // correction can always be removed.
        m_spectralBrowseBtn.EnableWindow( m_pSensor->MeterSupportsSpectralSamples() );

        if ( !::IsWindow(m_spectralClearBtn.GetSafeHwnd()) )
        {
            CString sClear; sClear.LoadString(IDS_SPECTRAL_CLEAR);
            m_spectralClearBtn.Create(sClear, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                CRect(specX + bw + gap, btnY, specX + 2*bw + gap, btnY + bh), this, IDC_ARGYLL_SPECTRAL_CLEAR);
        }
        m_spectralClearBtn.SetFont(GetFont());
        m_spectralClearBtn.MoveWindow(specX + bw + gap, btnY, bw, bh);

        RefreshSpectralStatus();
        rowBottom = btnY + bh;
    }

    // Debug checkbox at the bottom - below the spectral row when present, else
    // directly under the calibration group.
    CWnd* pDbg = GetDlgItem(IDC_ARGYLL_SENSOR_DEBUG_CB);
    if (pDbg != NULL) { CPoint dp = M.at(LBLX + 1, 0); pDbg->MoveWindow(dp.x, rowBottom + M.ht(2), M.w(220), M.ht(10)); }

    // A page without the spectral row has had no refresh: the button's first state.
    if ( !::IsWindow(m_spectralStatus.GetSafeHwnd()) )
        RefreshCalibrateButton();

    return bRet;
}

void CArgyllSensorPropPage::OnCalibrateSelectionChange()
{
    RefreshCalibrateButton();
}

// The selections as OnCalibrate would commit them (UpdateData's DDX): the Reading
// Type's index (CB_ERR when the list is empty, which the commit takes as a
// change), and Hi-Res only when its checkbox is enabled. The Display Type's
// selection does not enter: it cannot change what a Calibrate does
// (MeterCalibrationRule.h), so its change does not re-evaluate the button.
void CArgyllSensorPropPage::RefreshCalibrateButton()
{
    CWnd* pBtn = GetDlgItem(IDC_ARGYLL_CALIBRATE);
    if ( m_pSensor == NULL || pBtn == NULL )
        return;
    CComboBox* pReadingType = (CComboBox*)GetDlgItem(IDC_ARGYLLSENSOR_READINGTYPE_COMBO);
    const int readingType = ( pReadingType != NULL ) ? pReadingType->GetCurSel() : m_ReadingType;
    const BOOL hiRes = m_HiResCheckBoxEnabled && ::IsWindow(m_HiResCheckBox.GetSafeHwnd())
                    && m_HiResCheckBox.GetCheck() == BST_CHECKED;
    pBtn->EnableWindow( m_pSensor->CalibrateButtonEnabled((UINT)readingType, hiRes) );
}

void CArgyllSensorPropPage::RefreshSpectralStatus()
{
    // Calibrate needs a meter, and something to calibrate: with neither, a click
    // could only do nothing. Every page has the button, whether or not it has the
    // spectral row below.
    RefreshCalibrateButton();
    if ( m_pSensor == NULL || !::IsWindow(m_spectralStatus.GetSafeHwnd()) )
        return;
    CString s, fmt;
    const SpectralCorrectionRecord & rec = m_pSensor->GetSpectralRecord();
    if ( rec.IsPresent() )
    {
        CString desc = rec.description.c_str();
        if ( desc.IsEmpty() )
            desc = m_pSensor->GetSpectralCorrectionDesc();
        if ( desc.IsEmpty() )
            desc.LoadString(IDS_SPECTRAL_LOADED);
        // Not the method: dormant only when the method's matrices expect native
        // readings. A matrix fitted on driver-corrected readings (basis not NATIVE: a
        // 4.1 file, a file from before the basis field) is composed on the record's
        // correction - the label says what EffectiveSensorMatrix does.
        const bool composed = !m_pSensor->UsesSpectralMethod()
                           && m_pSensor->GetCalibrationMethod() != CALIB_BODNER_THREEMATRIX
                           && m_pSensor->GetFitBasis() != FIT_BASIS_NATIVE;
        if ( composed )
            fmt.LoadString(IDS_SPECTRAL_STATUS_COMPOSED_FMT);
        else if ( !m_pSensor->UsesSpectralMethod() )
            fmt.LoadString(IDS_SPECTRAL_STATUS_INACTIVE_FMT);  // present, dormant under a matrix method
        else if ( rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE )
            fmt.LoadString(IDS_SPECTRAL_STATUS_DISPTYPE_FMT);
        else
            fmt.LoadString(IDS_SPECTRAL_STATUS_FMT);
        s.Format(fmt, (LPCSTR)desc);
    }
    else
    {
        CString none; none.LoadString(IDS_SPECTRAL_NONE);
        fmt.LoadString(IDS_SPECTRAL_STATUS_FMT);
        s.Format(fmt, (LPCSTR)none);
    }
    m_spectralStatus.SetWindowText(s);
    // Clear a browsed file. A Display Type correction is changed through the
    // Display Type list, which is what removes it - where it can: on an i1d3 with
    // the record's own entry selected. Anywhere else (a meter that never resyncs
    // the list, an empty list, a record whose entry is gone or that came with a
    // document onto a plain type) Clear removes it (SpectralClearAllowed). A stored
    // path with no record behind it (a moved file that could not be derived again)
    // can always be cleared, so the warning's "clear it in the sensor properties"
    // holds.
    if ( ::IsWindow(m_spectralClearBtn.GetSafeHwnd()) )
        m_spectralClearBtn.EnableWindow( m_pSensor->SpectralClearAllowedOnPage() );
    // Browse needs a live meter that takes samples; after an Init in the sheet lets
    // go of the meter it is disabled, or it would install a record nothing applies.
    if ( ::IsWindow(m_spectralBrowseBtn.GetSafeHwnd()) )
        m_spectralBrowseBtn.EnableWindow( m_pSensor->MeterSupportsSpectralSamples() );
}

void CArgyllSensorPropPage::OnSpectralBrowse()
{
    if ( m_pSensor == NULL )
        return;
    // Refused before the file dialog while the Display Type selected in this page
    // carries a ccss/ccmx itself: the sheet's OK would select that entry and its
    // correction would replace the browsed file at the next Init. The page's
    // selection, not the sensor's committed one: that is what OK will commit.
    int sel = m_DisplayTypeCombo.GetCurSel();
    UINT pendingType = ( sel == CB_ERR ) ? m_pSensor->m_DisplayType : (UINT)sel;
    if ( m_pSensor->RefuseSpectralBrowse(pendingType) )
        return;
    CString sFilter; sFilter.LoadString(IDS_SPECTRAL_FILEFILTER);
    CFileDialog dlg(TRUE, "ccss", NULL, OFN_HIDEREADONLY | OFN_FILEMUSTEXIST, sFilter);
    if ( dlg.DoModal() == IDOK )
    {
        if ( m_pSensor->ApplySpectralCorrection(dlg.GetPathName()) )
            RefreshSpectralStatus();
    }
}

void CArgyllSensorPropPage::OnSpectralClear()
{
    if ( m_pSensor == NULL )
        return;
    // Clear after a Browse must not leave the identity matrix the apply
    // installed: revert this sheet session's correction state first, then
    // drop the spectral fields. (CancelConfigure restores from the sheet's
    // opening snapshot and is idempotent, so a later Cancel still works.)
    // The snapshot's sample is not put back into the driver first: the clear below
    // discards it (CancelConfigureBeforeClear).
    m_pSensor->CancelConfigureBeforeClear();
    m_pSensor->ClearSpectralCorrection();
    RefreshSpectralStatus();
}
