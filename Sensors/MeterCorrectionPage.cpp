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

// MeterCorrectionPage.cpp: see MeterCorrectionPage.h.

#include "stdafx.h"
#include "ColorHCFR.h"
#include "ArgyllSensor.h"
#include "MeterCorrectionPage.h"
#include "MeterCorrectionStep.h"
#include "SpectralCorrection.h"
#include <shlobj.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

// datasetdoc.cpp: a correction file read without loading it.
extern bool PeekCorrectionFile(LPCSTR fileName, int& method, int& basis, SpectralCorrectionRecord& rec);

using namespace MeterCorrectionStep;

namespace
{
    // The INI keys, under the meter's name (with its device settings).
    const char kIniChoice[]   = "CorrectionChoice";
    const char kIniEntry[]    = "SpectralEntry";        // an installed entry, by its text
    const char kIniFile[]     = "SpectralFile";         // a browsed spectral file
    const char kIniFolder[]   = "SpectralFolder";       // the folder Browse last took a file from
    const char kIniThc[]      = "CorrectionFile";
    const char kIniPre[]      = "CorrectionFileSpectralEntry";
    const char kIniMode[]     = "MeasurementMode";
    const char kIniBuiltin[]  = "BuiltinEntry";         // KIND_SINGLE, by its text

    CString FileNameOf(const CString& path)
    {
        int slash = path.ReverseFind('\\');
        const int slash2 = path.ReverseFind('/');
        if ( slash2 > slash )
            slash = slash2;
        return path.Mid(slash + 1);
    }

    CString LoadStr(UINT id)
    {
        CString s;
        s.LoadString(id);
        return s;
    }

    // A path made absolute and long (8.3 names expanded), for SameFilePath; as
    // given when Windows cannot (GetLongPathName needs the file to exist).
    std::string FullPathForCompare(const CString& path)
    {
        if ( path.IsEmpty() )
            return std::string();
        CString p = path;
        char buf[MAX_PATH * 2];
        DWORD n = ::GetFullPathName(p, sizeof(buf), buf, NULL);
        if ( n > 0 && n < sizeof(buf) )
            p = buf;
        n = ::GetLongPathName(p, buf, sizeof(buf));
        if ( n > 0 && n < sizeof(buf) )
            p = buf;
        return std::string((LPCSTR)p);
    }

    bool IsFolder(const CString& path)
    {
        const DWORD a = path.IsEmpty() ? INVALID_FILE_ATTRIBUTES : ::GetFileAttributes(path);
        return a != INVALID_FILE_ATTRIBUTES && ( a & FILE_ATTRIBUTE_DIRECTORY ) != 0;
    }
}

IMPLEMENT_DYNAMIC(CMeterCorrectionPage, CPropertyPageWithHelp)

CMeterCorrectionPage::CMeterCorrectionPage() : CPropertyPageWithHelp(CMeterCorrectionPage::IDD)
{
    m_pSensor = NULL;
    m_bWizard = FALSE;
    m_begun = false;
    m_finished = false;
    m_kind = KIND_NONE;
    m_nonRefreshIndex = -1;
    m_refreshIndex = -1;
    m_choice = CHOICE_NONE;
    m_userMode = MODE_NONREFRESH;
    m_holdsSamples = false;
    m_spectralChoosable = false;
    m_exposed = false;
    m_meterAvailable = false;
    m_thcPeekFor = -1;
    m_thcRead = false;
    m_preState = PRE_HIDDEN;
    m_thcMethod = 0;
    m_thcBasis = 0;
    m_openChoice = CHOICE_NONE;
    m_openSpectral = -1;
    m_openThc = -1;
    m_openPre = -1;
    m_applied = false;
}

CMeterCorrectionPage::~CMeterCorrectionPage()
{
}

BEGIN_MESSAGE_MAP(CMeterCorrectionPage, CPropertyPageWithHelp)
    ON_BN_CLICKED(IDC_MCP_RADIO_NONE, OnChoiceClicked)
    ON_BN_CLICKED(IDC_MCP_RADIO_SPECTRAL, OnChoiceClicked)
    ON_BN_CLICKED(IDC_MCP_RADIO_THC, OnChoiceClicked)
    ON_BN_CLICKED(IDC_MCP_RADIO_NONREFRESH, OnModeClicked)
    ON_BN_CLICKED(IDC_MCP_RADIO_REFRESH, OnModeClicked)
    ON_CBN_SELCHANGE(IDC_MCP_SPECTRAL_COMBO, OnSelchange)
    ON_CBN_SELCHANGE(IDC_MCP_PRE_COMBO, OnSelchange)
    ON_CBN_SELCHANGE(IDC_MCP_DISPTYPE_COMBO, OnSelchange)
    ON_CBN_SELCHANGE(IDC_MCP_THC_COMBO, OnSelchangeThc)
    ON_BN_CLICKED(IDC_MCP_SPECTRAL_BROWSE, OnBrowseSpectral)
    ON_BN_CLICKED(IDC_MCP_THC_BROWSE, OnBrowseThc)
    ON_BN_CLICKED(IDC_MCP_METER_SETTINGS, OnMeterSettings)
END_MESSAGE_MAP()

UINT CMeterCorrectionPage::GetHelpId ( LPSTR lpszTopic )
{
    return HID_SENSOR_EYEONE;
}

/////////////////////////////////////////////////////////////////////////////
// Lists and state

int CMeterCorrectionPage::SelectedData(UINT comboId) const
{
    CComboBox* pCombo = (CComboBox*)GetDlgItem(comboId);
    if ( pCombo == NULL )
        return -1;
    const int sel = pCombo->GetCurSel();
    return ( sel == CB_ERR ) ? -1 : (int)pCombo->GetItemData(sel);
}

void CMeterCorrectionPage::SelectByData(UINT comboId, int data)
{
    CComboBox* pCombo = (CComboBox*)GetDlgItem(comboId);
    if ( pCombo == NULL )
        return;
    pCombo->SetCurSel(-1);
    for ( int i = 0; i < pCombo->GetCount(); ++i )
    {
        if ( (int)pCombo->GetItemData(i) == data )
        {
            pCombo->SetCurSel(i);
            return;
        }
    }
}

int CMeterCorrectionPage::AddSpectralItem(const SpectralItem& item)
{
    m_spectral.push_back(item);
    const int ix = (int)m_spectral.size() - 1;
    CComboBox* pCombo = (CComboBox*)GetDlgItem(IDC_MCP_SPECTRAL_COMBO);
    const int pos = pCombo->AddString(item.label);
    pCombo->SetItemData(pos, (DWORD_PTR)ix);
    FitDroppedWidth(IDC_MCP_SPECTRAL_COMBO);
    return ix;
}

int CMeterCorrectionPage::AddThcItem(const ThcItem& item)
{
    m_thc.push_back(item);
    const int ix = (int)m_thc.size() - 1;
    CComboBox* pCombo = (CComboBox*)GetDlgItem(IDC_MCP_THC_COMBO);
    const int pos = pCombo->AddString(item.label);
    pCombo->SetItemData(pos, (DWORD_PTR)ix);
    FitDroppedWidth(IDC_MCP_THC_COMBO);
    return ix;
}

// The drop-down list as wide as its longest entry (in the combo's font, with the
// scroll bar and the borders), never narrower than the control.
void CMeterCorrectionPage::FitDroppedWidth(UINT comboId)
{
    CComboBox* pCombo = (CComboBox*)GetDlgItem(comboId);
    if ( pCombo == NULL )
        return;
    CClientDC dc(pCombo);
    CFont* pFont = pCombo->GetFont();
    CFont* pOldFont = ( pFont != NULL ) ? dc.SelectObject(pFont) : NULL;
    int widest = 0;
    CString text;
    for ( int i = 0; i < pCombo->GetCount(); ++i )
    {
        pCombo->GetLBText(i, text);
        const CSize ext = dc.GetTextExtent(text);
        if ( ext.cx > widest )
            widest = ext.cx;
    }
    if ( pOldFont != NULL )
        dc.SelectObject(pOldFont);
    CRect rc;
    pCombo->GetWindowRect(&rc);
    const int fit = widest + 2 * ::GetSystemMetrics(SM_CXEDGE) + ::GetSystemMetrics(SM_CXVSCROLL) + 8;
    pCombo->SetDroppedWidth(fit > rc.Width() ? fit : rc.Width());
}

// The spectral item that is the file at `path` (an installed entry's file or a
// file browsed before; MeterCorrectionStep::SameFilePath), else -1.
int CMeterCorrectionPage::FindSpectralByPath(const CString& path) const
{
    std::vector<std::string> listed;
    for ( size_t i = 0; i < m_spectral.size(); ++i )
        listed.push_back(FullPathForCompare(m_spectral[i].path));
    return FindSameFilePath(listed, FullPathForCompare(path).c_str());
}

// Where the spectral Browse opens: the folder it last took a file from (per
// meter, with the other keys), else the user's Documents folder.
CString CMeterCorrectionPage::SpectralBrowseFolder() const
{
    CString folder;
    if ( m_pSensor != NULL && m_pSensor->HasMeter() )
    {
        const std::string meter = m_pSensor->MeterNameText();
        folder = GetConfig()->GetProfileString(meter.c_str(), kIniFolder, "");
    }
    if ( !IsFolder(folder) )
    {
        char docs[MAX_PATH];
        folder = SUCCEEDED(::SHGetFolderPath(NULL, CSIDL_PERSONAL, NULL, SHGFP_TYPE_CURRENT, docs)) ? docs : "";
        if ( !IsFolder(folder) )
            folder.Empty();
    }
    if ( !folder.IsEmpty() && folder.Right(1) != "\\" && folder.Right(1) != "/" )
        folder += "\\";
    return folder;
}

void CMeterCorrectionPage::ShowHeader()
{
    CString text;
    if ( m_pSensor != NULL && m_pSensor->HasMeter() )
    {
        CString fmt = LoadStr(IDS_MCP_METER_FMT);
        text.Format(fmt, m_pSensor->MeterNameText().c_str(), MeterCorrectionStep::ObserverDisplayName(m_pSensor->m_SpectralType));
    }
    SetDlgItemText(IDC_MCP_METER_TEXT, text);
}

// The meter's Display Type list, read once per page fill: the installed ccss and
// ccmx entries are the spectral corrections listed, the built-in ones the mode.
void CMeterCorrectionPage::LoadLists()
{
    m_spectral.clear();
    m_builtin.clear();
    m_builtinText.clear();
    m_thc.clear();
    m_pre.clear();
    m_thcPeekFor = -1;
    m_thcRead = false;
    ((CComboBox*)GetDlgItem(IDC_MCP_SPECTRAL_COMBO))->ResetContent();
    ((CComboBox*)GetDlgItem(IDC_MCP_THC_COMBO))->ResetContent();
    ((CComboBox*)GetDlgItem(IDC_MCP_PRE_COMBO))->ResetContent();
    ((CComboBox*)GetDlgItem(IDC_MCP_DISPTYPE_COMBO))->ResetContent();

    m_meterAvailable = ( m_pSensor != NULL && m_pSensor->HasMeter() );
    m_exposed = m_meterAvailable && m_pSensor->MatricesExposed();
    m_holdsSamples = m_meterAvailable && m_pSensor->MeterSupportsSpectralSamples();

    std::vector<ArgyllDisplayTypeEntry> entries;
    if ( m_meterAvailable )
        m_pSensor->GetDisplayTypeEntries(entries);
    std::vector<Entry> fields;
    for ( size_t i = 0; i < entries.size(); ++i )
        fields.push_back(entries[i].fields);
    const Classified cls = Classify(fields);
    m_kind = cls.kind;
    m_nonRefreshIndex = cls.nonRefreshIndex;
    m_refreshIndex = cls.refreshIndex;

    CComboBox* pPre = (CComboBox*)GetDlgItem(IDC_MCP_PRE_COMBO);
    const int nonePos = pPre->AddString(LoadStr(IDS_SPECTRAL_NONE));
    pPre->SetItemData(nonePos, (DWORD_PTR)-1);
    CComboBox* pBuiltin = (CComboBox*)GetDlgItem(IDC_MCP_DISPTYPE_COMBO);
    for ( size_t i = 0; i < entries.size(); ++i )
    {
        const int role = cls.role[i];
        const CString text = entries[i].text.c_str();
        if ( role == ROLE_CCSS || role == ROLE_CCMX )
        {
            if ( !m_holdsSamples && role == ROLE_CCSS )
                continue;
            SpectralItem item;
            item.entry = (int)i;
            item.path = entries[i].path.c_str();
            item.name = text;
            item.statedMode = cls.statedMode[i];
            item.inUse = false;
            if ( role == ROLE_CCMX )
                item.label.Format(LoadStr(IDS_MCP_CCMX_FMT), (LPCSTR)text);
            else
                item.label = text;
            // Selected as an entry, a ccss that states no mode would measure in the
            // driver's refresh mode (its refresh flag -1 is taken as set, i1d3.c
            // update_refmode). Where HCFR applies the correction, it is applied as a
            // file instead, over the entry of the mode the user selects.
            if ( m_exposed && role == ROLE_CCSS && item.statedMode == MODE_UNSTATED && !entries[i].path.empty() )
            {
                item.entry = -1;
                item.file = entries[i].path.c_str();
            }
            const int ix = AddSpectralItem(item);
            if ( m_exposed )
            {
                m_pre.push_back(ix);
                const int pos = pPre->AddString(item.label);
                pPre->SetItemData(pos, (DWORD_PTR)ix);
            }
        }
        else if ( m_kind == KIND_SINGLE )
        {
            m_builtin.push_back((int)i);
            m_builtinText.push_back(text);
            const int pos = pBuiltin->AddString(text);
            pBuiltin->SetItemData(pos, (DWORD_PTR)i);
        }
    }

    m_spectralChoosable = m_holdsSamples || !m_spectral.empty();

    // The correction files in HCFR's folder for them, as the meter page lists them.
    CString folder;
    GetConfig()->GetEtalonPath(folder);
    WIN32_FIND_DATA wfd;
    HANDLE hFind = FindFirstFile((LPCSTR)(folder + "*.thc"), &wfd);
    if ( hFind != INVALID_HANDLE_VALUE )
    {
        do
        {
            ThcItem item;
            item.path = folder + wfd.cFileName;
            item.name = wfd.cFileName;
            item.label = item.name;
            const int dot = item.label.ReverseFind('.');
            if ( dot > 0 )
                item.label = item.label.Left(dot);
            item.inUse = false;
            AddThcItem(item);
        } while ( FindNextFile(hFind, &wfd) );
        FindClose(hFind);
    }

    // The mode group: radios, the built-in list, or nothing to choose.
    const bool split = ( m_kind == KIND_SPLIT );
    const bool single = ( m_kind == KIND_SINGLE );
    GetDlgItem(IDC_MCP_RADIO_NONREFRESH)->ShowWindow(split ? SW_SHOW : SW_HIDE);
    GetDlgItem(IDC_MCP_RADIO_REFRESH)->ShowWindow(split ? SW_SHOW : SW_HIDE);
    GetDlgItem(IDC_MCP_DISPTYPE_COMBO)->ShowWindow(single ? SW_SHOW : SW_HIDE);
    GetDlgItem(IDC_MCP_MODE_GROUP)->ShowWindow(( split || single ) ? SW_SHOW : SW_HIDE);
    GetDlgItem(IDC_MCP_MODE_NOTE)->ShowWindow(( split || single ) ? SW_SHOW : SW_HIDE);
    if ( single )
        SetDlgItemText(IDC_MCP_MODE_GROUP, LoadStr(IDS_MCP_DISPTYPE_GROUP));

    FitDroppedWidth(IDC_MCP_SPECTRAL_COMBO);
    FitDroppedWidth(IDC_MCP_THC_COMBO);
    FitDroppedWidth(IDC_MCP_PRE_COMBO);
}

// The sheet: the page opens on the correction the sensor has.
void CMeterCorrectionPage::LoadStateFromSensor()
{
    m_choice = CHOICE_NONE;
    if ( m_pSensor == NULL || !m_meterAvailable )
        return;
    const UINT dt = m_pSensor->m_DisplayType;
    const CString path = m_pSensor->GetSpectralCorrectionPath();
    const SpectralCorrectionRecord& rec = m_pSensor->GetSpectralRecord();

    // The mode the Display Type measures in, and the built-in entry.
    if ( m_kind == KIND_SPLIT )
        m_userMode = ( (int)dt == m_refreshIndex ) ? MODE_REFRESH : MODE_NONREFRESH;
    if ( m_kind == KIND_SINGLE )
    {
        int builtin = m_builtin.empty() ? -1 : m_builtin[0];
        for ( size_t i = 0; i < m_builtin.size(); ++i )
            if ( m_builtin[i] == (int)dt )
                builtin = (int)dt;
        SelectByData(IDC_MCP_DISPTYPE_COMBO, builtin);
    }

    int spectral = -1;
    if ( !path.IsEmpty() )
    {
        for ( size_t i = 0; i < m_spectral.size() && spectral < 0; ++i )
            if ( m_spectral[i].file.CompareNoCase(path) == 0 )
                spectral = (int)i;
        if ( spectral < 0 )
        {
            SpectralItem item;
            item.entry = -1;
            item.file = path;
            item.path = path;
            item.name = FileNameOf(path);
            item.label.Format(LoadStr(IDS_MCP_BROWSED_FMT), (LPCSTR)item.name);
            CString display, why;
            int stated = MODE_UNSTATED;
            CArgyllSensor::PeekSpectralFile(path, display, stated, why);
            item.statedMode = stated;
            item.inUse = false;
            spectral = AddSpectralItem(item);
        }
    }
    else if ( dt != 0xFFFFFFFF )
    {
        for ( size_t i = 0; i < m_spectral.size() && spectral < 0; ++i )
            if ( m_spectral[i].entry == (int)dt )
                spectral = (int)i;
        // Where HCFR applies it, an entry is in force only as the record's.
        if ( spectral >= 0 && m_exposed
          && !( rec.source == SPECTRAL_SOURCE_DISPLAY_TYPE && m_pSensor->UsesSpectralMethod() ) )
            spectral = -1;
    }
    if ( spectral < 0 && m_pSensor->UsesSpectralMethod() && rec.IsPresent() )
    {
        // A spectral correction the sensor has with nothing here to choose it by
        // (it came with a document): listed as in use, and kept unless changed.
        SpectralItem item;
        item.entry = -1;
        item.name = rec.description.c_str();
        item.label.Format(LoadStr(IDS_MCP_IN_USE_FMT), (LPCSTR)item.name);
        // Kept as it is, the mode it is measured in included.
        item.statedMode = ( m_kind == KIND_SPLIT ) ? m_userMode : MODE_UNSTATED;
        item.inUse = true;
        spectral = AddSpectralItem(item);
    }
    if ( spectral >= 0 && ( m_pSensor->UsesSpectralMethod() || !m_exposed ) )
    {
        m_choice = CHOICE_SPECTRAL;
        SelectByData(IDC_MCP_SPECTRAL_COMBO, spectral);
    }
    else if ( m_pSensor->IsCorrectionActive() && !m_pSensor->UsesSpectralMethod() )
    {
        ThcItem item;
        item.path.Empty();
        item.name = m_pSensor->m_CalibrationFileName;
        if ( item.name.IsEmpty() )
            item.label = LoadStr(IDS_MCP_IN_USE_THC);
        else
            item.label.Format(LoadStr(IDS_MCP_IN_USE_FMT), (LPCSTR)item.name);
        if ( item.name.IsEmpty() )
            item.name = item.label;
        item.inUse = true;
        m_choice = CHOICE_THC;
        SelectByData(IDC_MCP_THC_COMBO, AddThcItem(item));
    }
    SelectByData(IDC_MCP_PRE_COMBO, -1);
}

// The wizard: the choice made last time for this meter.
void CMeterCorrectionPage::LoadStateFromIni()
{
    if ( m_pSensor == NULL || !m_meterAvailable )
    {
        m_choice = CHOICE_NONE;
        return;
    }
    const std::string meter = m_pSensor->MeterNameText();
    const char* key = meter.c_str();
    m_choice = GetConfig()->GetProfileInt(key, kIniChoice, CHOICE_NONE);
    if ( m_choice < CHOICE_NONE || m_choice > CHOICE_THC )
        m_choice = CHOICE_NONE;

    // The mode: the one saved, else the one the stored Display Type measures in.
    const UINT dt = m_pSensor->m_DisplayType;
    int mode = GetConfig()->GetProfileInt(key, kIniMode, -1);
    if ( mode != MODE_NONREFRESH && mode != MODE_REFRESH )
        mode = ( m_kind == KIND_SPLIT && (int)dt == m_refreshIndex ) ? MODE_REFRESH : MODE_NONREFRESH;
    m_userMode = mode;

    if ( m_kind == KIND_SINGLE )
    {
        const CString text = GetConfig()->GetProfileString(key, kIniBuiltin, "");
        int builtin = m_builtin.empty() ? -1 : m_builtin[0];
        for ( size_t i = 0; i < m_builtin.size(); ++i )
            if ( m_builtinText[i] == text || ( text.IsEmpty() && m_builtin[i] == (int)dt ) )
                builtin = m_builtin[i];
        SelectByData(IDC_MCP_DISPTYPE_COMBO, builtin);
    }

    // A spectral correction: an installed one by its entry's text (indexes move when
    // files are added or removed), else the browsed file, read again.
    const CString entryText = GetConfig()->GetProfileString(key, kIniEntry, "");
    const CString file = GetConfig()->GetProfileString(key, kIniFile, "");
    int spectral = -1;
    for ( size_t i = 0; i < m_spectral.size() && spectral < 0 && !entryText.IsEmpty(); ++i )
        if ( m_spectral[i].name == entryText )
            spectral = (int)i;
    if ( spectral < 0 && !file.IsEmpty() )
        spectral = FindSpectralByPath(file);
    if ( spectral < 0 && !file.IsEmpty() )
    {
        CString display, why;
        int stated = MODE_UNSTATED;
        if ( CArgyllSensor::PeekSpectralFile(file, display, stated, why) )
        {
            SpectralItem item;
            item.entry = -1;
            item.file = file;
            item.path = file;
            item.name = FileNameOf(file);
            item.label.Format(LoadStr(IDS_MCP_BROWSED_FMT), (LPCSTR)item.name);
            item.statedMode = stated;
            item.inUse = false;
            spectral = AddSpectralItem(item);
        }
    }
    SelectByData(IDC_MCP_SPECTRAL_COMBO, spectral);

    const CString thc = GetConfig()->GetProfileString(key, kIniThc, "");
    int thcIx = -1;
    for ( size_t i = 0; i < m_thc.size() && thcIx < 0 && !thc.IsEmpty(); ++i )
        if ( m_thc[i].path.CompareNoCase(thc) == 0 )
            thcIx = (int)i;
    if ( thcIx < 0 && !thc.IsEmpty() && ::GetFileAttributes(thc) != INVALID_FILE_ATTRIBUTES )
    {
        ThcItem item;
        item.path = thc;
        item.name = FileNameOf(thc);
        item.label = item.name;
        item.inUse = false;
        thcIx = AddThcItem(item);
    }
    SelectByData(IDC_MCP_THC_COMBO, thcIx);

    const CString preText = GetConfig()->GetProfileString(key, kIniPre, "");
    int pre = -1;
    for ( size_t i = 0; i < m_pre.size() && !preText.IsEmpty(); ++i )
        if ( m_spectral[m_pre[i]].name == preText )
            pre = m_pre[i];
    SelectByData(IDC_MCP_PRE_COMBO, pre);
}

void CMeterCorrectionPage::SaveStateToIni()
{
    if ( m_pSensor == NULL || !m_pSensor->HasMeter() )
        return;
    const std::string meter = m_pSensor->MeterNameText();
    const char* key = meter.c_str();
    GetConfig()->WriteProfileInt(key, kIniChoice, m_choice);
    GetConfig()->WriteProfileInt(key, kIniMode, m_userMode);
    const int s = SelectedData(IDC_MCP_SPECTRAL_COMBO);
    const bool browsed = ( s >= 0 && m_spectral[s].entry < 0 && !m_spectral[s].file.IsEmpty()
                        && m_spectral[s].label != m_spectral[s].name );
    GetConfig()->WriteProfileString(key, kIniEntry, ( s >= 0 && !browsed ) ? (LPCSTR)m_spectral[s].name : "");
    GetConfig()->WriteProfileString(key, kIniFile, browsed ? (LPCSTR)m_spectral[s].file : "");
    const int t = SelectedData(IDC_MCP_THC_COMBO);
    GetConfig()->WriteProfileString(key, kIniThc, ( t >= 0 ) ? (LPCSTR)m_thc[t].path : "");
    const int p = SelectedData(IDC_MCP_PRE_COMBO);
    GetConfig()->WriteProfileString(key, kIniPre, ( p >= 0 ) ? (LPCSTR)m_spectral[p].name : "");
    const int b = SelectedData(IDC_MCP_DISPTYPE_COMBO);
    for ( size_t i = 0; i < m_builtin.size(); ++i )
        if ( m_builtin[i] == b )
            GetConfig()->WriteProfileString(key, kIniBuiltin, m_builtinText[i]);
}

// The selected correction file, read (not loaded) once per selection.
void CMeterCorrectionPage::ReadSelectedThc()
{
    const int t = SelectedData(IDC_MCP_THC_COMBO);
    if ( t == m_thcPeekFor )
        return;
    m_thcPeekFor = t;
    m_thcRead = false;
    if ( t < 0 || m_thc[t].inUse )
        return;
    SpectralCorrectionRecord rec;
    m_thcRead = PeekCorrectionFile((LPCSTR)m_thc[t].path, m_thcMethod, m_thcBasis, rec);
}

/////////////////////////////////////////////////////////////////////////////
// The page as the rules leave it

CString CMeterCorrectionPage::InForceText(int message, int effectiveMode)
{
    CString text, fmt;
    const int s = SelectedData(IDC_MCP_SPECTRAL_COMBO);
    const int t = SelectedData(IDC_MCP_THC_COMBO);
    const int p = SelectedData(IDC_MCP_PRE_COMBO);
    const CString spectralName = ( s >= 0 ) ? m_spectral[s].name : CString();
    const CString thcName = ( t >= 0 ) ? m_thc[t].name : CString();
    switch ( message )
    {
    case MSG_UNAVAILABLE:
        return LoadStr(IDS_ARGYLL_METER_UNAVAILABLE);
    case MSG_NONE:
        text = LoadStr(IDS_MCP_INFORCE_NONE);
        break;
    case MSG_DISPTYPE:
    {
        const int b = SelectedData(IDC_MCP_DISPTYPE_COMBO);
        CString builtin;
        for ( size_t i = 0; i < m_builtin.size(); ++i )
            if ( m_builtin[i] == b )
                builtin = m_builtinText[i];
        text.Format(LoadStr(IDS_MCP_INFORCE_DISPTYPE_FMT), (LPCSTR)builtin);
        break;
    }
    case MSG_SPECTRAL:
        text.Format(LoadStr(IDS_MCP_INFORCE_SPECTRAL_FMT), (LPCSTR)spectralName);
        break;
    case MSG_SPECTRAL_DRIVER:
        text.Format(LoadStr(IDS_MCP_INFORCE_SPECTRAL_DRIVER_FMT), (LPCSTR)spectralName);
        break;
    case MSG_SELECT_SPECTRAL:
        return LoadStr(IDS_MCP_INFORCE_SELECT_SPECTRAL);
    case MSG_SELECT_THC:
        return LoadStr(IDS_MCP_INFORCE_SELECT_THC);
    case MSG_THC_UNREADABLE:
        text.Format(LoadStr(IDS_MCP_INFORCE_THC_UNREADABLE_FMT), (LPCSTR)thcName);
        return text;
    case MSG_THC:
        text.Format(LoadStr(IDS_MCP_INFORCE_THC_FMT), (LPCSTR)thcName);
        break;
    case MSG_THC_ALONE:
        text.Format(LoadStr(IDS_MCP_INFORCE_THC_ALONE_FMT), (LPCSTR)thcName);
        break;
    case MSG_THC_COMPOSED:
    {
        // The sheet's file in use names the record it is composed on.
        CString over = ( p >= 0 ) ? m_spectral[p].name : CString();
        if ( t >= 0 && m_thc[t].inUse && m_pSensor != NULL )
            over = m_pSensor->GetSpectralRecord().description.c_str();
        text.Format(LoadStr(IDS_MCP_INFORCE_THC_COMPOSED_FMT), (LPCSTR)thcName, (LPCSTR)over);
        break;
    }
    case MSG_THC_SPECTRAL:
        text.Format(LoadStr(IDS_MCP_INFORCE_THC_SPECTRAL_FMT), (LPCSTR)thcName);
        break;
    }
    if ( m_kind == KIND_SPLIT && ( effectiveMode == MODE_NONREFRESH || effectiveMode == MODE_REFRESH ) )
        text += " " + LoadStr(effectiveMode == MODE_REFRESH ? IDS_MCP_MODE_REFRESH : IDS_MCP_MODE_NONREFRESH);
    return text;
}

void CMeterCorrectionPage::UpdateControls()
{
    ReadSelectedThc();
    const int s = SelectedData(IDC_MCP_SPECTRAL_COMBO);
    const int t = SelectedData(IDC_MCP_THC_COMBO);
    const int p = SelectedData(IDC_MCP_PRE_COMBO);
    const bool thcInUse = ( t >= 0 && m_thc[t].inUse );

    Inputs in;
    in.kind = m_kind;
    in.meterAvailable = m_meterAvailable;
    // A meter that takes no spectral sample can still list installed ccmx files.
    in.holdsSamples = m_spectralChoosable;
    in.matricesExposed = m_exposed;
    in.choice = m_choice;
    in.spectralSelected = ( s >= 0 );
    in.spectralIsEntry = ( s >= 0 && m_spectral[s].entry >= 0 );
    in.spectralStatedMode = ( s >= 0 ) ? m_spectral[s].statedMode : MODE_UNSTATED;
    in.userMode = m_userMode;
    in.thcState = ( t < 0 ) ? THC_NOT_SELECTED : ( thcInUse || m_thcRead ) ? THC_READ : THC_UNREADABLE;
    // The sheet's file in use is not offered the pre-4.3 list: what it is used with
    // is already in force, and the In force line says it.
    in.thcBasisUnknown = !thcInUse && m_thcRead && m_thcBasis == FIT_BASIS_UNKNOWN;
    in.thcIsBodner = thcInUse ? ( m_pSensor->GetCalibrationMethod() == CALIB_BODNER_THREEMATRIX )
                              : ( m_thcRead && m_thcMethod == CALIB_BODNER_THREEMATRIX );
    in.thcIsSpectral = !thcInUse && m_thcRead && m_thcMethod == CALIB_SPECTRAL_SAMPLE;
    in.preSelected = ( p >= 0 );
    in.preIsEntry = ( p >= 0 && m_spectral[p].entry >= 0 );
    in.preStatedMode = ( p >= 0 ) ? m_spectral[p].statedMode : MODE_UNSTATED;
    Outputs o = Evaluate(in);

    // The sheet's file in use: alone, or composed on the record it was used with
    // (EffectiveSensorMatrix's rule), as the sensor has it.
    if ( thcInUse && o.message == MSG_THC && m_pSensor != NULL )
    {
        const SpectralCorrectionRecord& rec = m_pSensor->GetSpectralRecord();
        const int method = m_pSensor->GetCalibrationMethod();
        if ( rec.IsPresent() && method != CALIB_BODNER_THREEMATRIX && m_pSensor->GetFitBasis() != FIT_BASIS_NATIVE )
            o.message = MSG_THC_COMPOSED;
        else if ( m_pSensor->GetFitBasis() == FIT_BASIS_UNKNOWN )
            o.message = MSG_THC_ALONE;
    }

    CheckDlgButton(IDC_MCP_RADIO_NONE, o.choice == CHOICE_NONE ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_MCP_RADIO_SPECTRAL, o.choice == CHOICE_SPECTRAL ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_MCP_RADIO_THC, o.choice == CHOICE_THC ? BST_CHECKED : BST_UNCHECKED);
    GetDlgItem(IDC_MCP_RADIO_NONE)->EnableWindow(o.noneEnabled);
    GetDlgItem(IDC_MCP_RADIO_SPECTRAL)->EnableWindow(o.spectralRadioEnabled);
    GetDlgItem(IDC_MCP_RADIO_THC)->EnableWindow(o.thcRadioEnabled);
    GetDlgItem(IDC_MCP_SPECTRAL_COMBO)->EnableWindow(o.spectralListEnabled);
    // A browsed file is a spectral sample: only a meter that takes one.
    GetDlgItem(IDC_MCP_SPECTRAL_BROWSE)->EnableWindow(o.spectralListEnabled && m_holdsSamples);
    GetDlgItem(IDC_MCP_THC_COMBO)->EnableWindow(o.thcListEnabled);
    GetDlgItem(IDC_MCP_THC_BROWSE)->EnableWindow(o.thcListEnabled);

    m_preState = o.preState;
    const bool preShown = ( o.preState != PRE_HIDDEN );
    SetDlgItemText(IDC_MCP_PRE_NOTE, LoadStr(o.preState == PRE_REFUSED ? IDS_MCP_PRE_REFUSED : IDS_MCP_PRE_NOTE));
    GetDlgItem(IDC_MCP_PRE_NOTE)->ShowWindow(preShown ? SW_SHOW : SW_HIDE);
    GetDlgItem(IDC_MCP_PRE_LABEL)->ShowWindow(o.preState == PRE_OFFERED ? SW_SHOW : SW_HIDE);
    GetDlgItem(IDC_MCP_PRE_COMBO)->ShowWindow(o.preState == PRE_OFFERED ? SW_SHOW : SW_HIDE);

    if ( m_kind == KIND_SPLIT )
    {
        CheckDlgButton(IDC_MCP_RADIO_NONREFRESH, o.effectiveMode == MODE_NONREFRESH ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_MCP_RADIO_REFRESH, o.effectiveMode == MODE_REFRESH ? BST_CHECKED : BST_UNCHECKED);
        GetDlgItem(IDC_MCP_RADIO_NONREFRESH)->EnableWindow(o.modeEnabled);
        GetDlgItem(IDC_MCP_RADIO_REFRESH)->EnableWindow(o.modeEnabled);
    }
    else if ( m_kind == KIND_SINGLE )
        GetDlgItem(IDC_MCP_DISPTYPE_COMBO)->EnableWindow(o.modeEnabled);
    CString note;
    if ( o.modeNote == NOTE_SET_BY_FILE )
        note = LoadStr(IDS_MCP_SET_BY_FILE);
    else if ( o.modeNote == NOTE_FILE_NO_MODE )
        note = LoadStr(IDS_MCP_FILE_NO_MODE);
    SetDlgItemText(IDC_MCP_MODE_NOTE, note);

    SetDlgItemText(IDC_MCP_INFORCE, InForceText(o.message, o.effectiveMode));

    if ( m_bWizard )
    {
        CPropertySheet* pSheet = (CPropertySheet*)GetParent();
        // No meter: Finish creates the document with the sensor as it is (the meter
        // page's own behavior when a meter is not available).
        const bool finish = o.finishAllowed;
        pSheet->SetWizardButtons(PSWIZB_BACK | ( finish ? PSWIZB_FINISH : PSWIZB_DISABLEDFINISH ));
    }
}

/////////////////////////////////////////////////////////////////////////////
// Applying it

bool CMeterCorrectionPage::BuildChoice(ArgyllCorrectionChoice& c, bool forSheet)
{
    const int s = SelectedData(IDC_MCP_SPECTRAL_COMBO);
    const int t = SelectedData(IDC_MCP_THC_COMBO);
    const int p = SelectedData(IDC_MCP_PRE_COMBO);

    c.choice = m_choice;
    if ( m_choice == CHOICE_SPECTRAL && !m_spectralChoosable )
        c.choice = CHOICE_NONE;
    c.keep = false;
    c.spectral = false;
    c.spectralEntry = -1;
    c.spectralFile.Empty();
    c.plainEntry = -1;
    c.thcFile.Empty();

    int modeStated = MODE_UNSTATED;
    if ( c.choice == CHOICE_SPECTRAL && s >= 0 )
    {
        c.spectral = true;
        c.spectralEntry = m_spectral[s].entry;
        c.spectralFile = m_spectral[s].file;
        modeStated = m_spectral[s].statedMode;
    }
    else if ( c.choice == CHOICE_THC && t >= 0 )
    {
        c.thcFile = m_thc[t].path;
        // Over the spectral correction it was made on: only where the page offered it.
        if ( m_preState == PRE_OFFERED && p >= 0 )
        {
            c.spectral = true;
            c.spectralEntry = m_spectral[p].entry;
            c.spectralFile = m_spectral[p].file;
            modeStated = m_spectral[p].statedMode;
        }
    }

    // The Display Type when no installed entry is: the mode's entry, the one a file
    // states if it states one, or the built-in entry chosen.
    if ( m_kind == KIND_SPLIT )
    {
        const int mode = ( c.spectral && modeStated != MODE_UNSTATED ) ? modeStated : m_userMode;
        c.plainEntry = ( mode == MODE_REFRESH ) ? m_refreshIndex : m_nonRefreshIndex;
    }
    else if ( m_kind == KIND_SINGLE )
        c.plainEntry = SelectedData(IDC_MCP_DISPTYPE_COMBO);

    // The sheet keeps what it opened with when the choice on the page is that one.
    if ( forSheet && m_choice == m_openChoice && s == m_openSpectral && t == m_openThc && p == m_openPre )
    {
        c.keep = true;
        c.spectral = false;
        const bool entryInForce = ( m_choice == CHOICE_SPECTRAL && s >= 0 && m_spectral[s].entry >= 0 );
        if ( entryInForce || ( m_choice == CHOICE_SPECTRAL && s >= 0 && m_spectral[s].inUse ) )
            c.plainEntry = -1;
        if ( m_choice == CHOICE_SPECTRAL && s >= 0 && !m_spectral[s].file.IsEmpty() && modeStated != MODE_UNSTATED )
            c.plainEntry = -1;
    }
    return true;
}

bool CMeterCorrectionPage::ApplyChoice(bool forSheet)
{
    if ( m_pSensor == NULL )
        return false;
    ArgyllCorrectionChoice c;
    BuildChoice(c, forSheet);
    CWaitCursor wait;
    return m_pSensor->ApplyCorrectionChoice(c);
}

/////////////////////////////////////////////////////////////////////////////
// Hosts

BOOL CMeterCorrectionPage::OnInitDialog()
{
    CPropertyPageWithHelp::OnInitDialog();
    GetDlgItem(IDC_MCP_METER_SETTINGS)->ShowWindow(m_bWizard ? SW_SHOW : SW_HIDE);
    if ( !m_bWizard )
    {
        // The sheet: the correction the sensor has (BeginConfigure already ran its
        // Init, OnConfigureSensor).
        ShowHeader();
        LoadLists();
        LoadStateFromSensor();
        m_openChoice = m_choice;
        m_openSpectral = SelectedData(IDC_MCP_SPECTRAL_COMBO);
        m_openThc = SelectedData(IDC_MCP_THC_COMBO);
        m_openPre = SelectedData(IDC_MCP_PRE_COMBO);
        m_openFileName = ( m_pSensor != NULL ) ? m_pSensor->m_CalibrationFileName : CString();
        m_applied = false;
        UpdateControls();
    }
    return TRUE;
}

BOOL CMeterCorrectionPage::OnSetActive()
{
    BOOL bRet = CPropertyPageWithHelp::OnSetActive();
    if ( m_bWizard && !m_begun && m_pSensor != NULL )
    {
        // The meter starts here (BeginConfigure: the measurement-start Init), so the
        // list read below is the one it measures with.
        {
            CWaitCursor wait;
            CArgyllSensor::QuietStartScope quiet(m_pSensor);
            m_pSensor->BeginConfigure();
            m_begun = true;
            m_finished = false;
            m_pSensor->RefreshDisplayTypeList();
        }
        ShowHeader();
        LoadLists();
        LoadStateFromIni();
    }
    if ( m_bWizard )
        UpdateControls();
    return bRet;
}

void CMeterCorrectionPage::CancelWizardSession()
{
    if ( m_begun && !m_finished && m_pSensor != NULL )
        m_pSensor->CancelConfigure();
    m_begun = false;
}

LRESULT CMeterCorrectionPage::OnWizardBack()
{
    CancelWizardSession();
    return CPropertyPageWithHelp::OnWizardBack();
}

BOOL CMeterCorrectionPage::OnWizardFinish()
{
    if ( m_pSensor == NULL )
        return FALSE;
    // No meter: the document gets the sensor as it is, as from the meter page.
    if ( m_pSensor->HasMeter() )
    {
        // The wizard's starts show no "Integration time set" box (QuietStartScope).
        CArgyllSensor::QuietStartScope quiet(m_pSensor);
        if ( !ApplyChoice(false) )
        {
            // Nothing half done stays: back to the state the page opened on, with the
            // meter started again for another try.
            CWaitCursor wait;
            m_pSensor->CancelConfigure();
            m_pSensor->BeginConfigure();
            LoadLists();
            LoadStateFromIni();
            UpdateControls();
            return FALSE;
        }
        SaveStateToIni();
    }
    m_finished = true;
    m_begun = false;
    return CPropertyPageWithHelp::OnWizardFinish();
}

BOOL CMeterCorrectionPage::OnApply()
{
    if ( m_bWizard || m_pSensor == NULL || !m_pSensor->HasMeter() )
        return CPropertyPageWithHelp::OnApply();
    ArgyllCorrectionChoice c;
    BuildChoice(c, true);
    const bool modeOnly = c.keep && ( c.plainEntry < 0 || (UINT)c.plainEntry == m_pSensor->m_DisplayType );
    if ( !modeOnly )
    {
        // Not with a choice the In force line asks to complete.
        const int s = SelectedData(IDC_MCP_SPECTRAL_COMBO);
        const int t = SelectedData(IDC_MCP_THC_COMBO);
        const bool incomplete = ( m_choice == CHOICE_SPECTRAL && m_spectralChoosable && s < 0 )
                             || ( m_choice == CHOICE_THC && ( t < 0 || ( !m_thc[t].inUse && !m_thcRead ) ) );
        if ( incomplete )
        {
            CString text;
            GetDlgItemText(IDC_MCP_INFORCE, text);
            AfxMessageBox(text, MB_OK | MB_ICONINFORMATION);
            return FALSE;
        }
        CWaitCursor wait;
        if ( !m_pSensor->ApplyCorrectionChoice(c) )
            return FALSE;
        m_applied = true;
    }
    return CPropertyPageWithHelp::OnApply();
}

void CMeterCorrectionPage::OnCancel()
{
    // The sheet's Cancel restores the correction (CancelConfigure); the file name
    // the sensor shows is not part of that snapshot.
    if ( !m_bWizard && m_applied && m_pSensor != NULL )
        m_pSensor->m_CalibrationFileName = m_openFileName;
    CPropertyPageWithHelp::OnCancel();
}

/////////////////////////////////////////////////////////////////////////////
// Controls

void CMeterCorrectionPage::OnChoiceClicked()
{
    if ( IsDlgButtonChecked(IDC_MCP_RADIO_SPECTRAL) )
        m_choice = CHOICE_SPECTRAL;
    else if ( IsDlgButtonChecked(IDC_MCP_RADIO_THC) )
        m_choice = CHOICE_THC;
    else
        m_choice = CHOICE_NONE;
    UpdateControls();
}

void CMeterCorrectionPage::OnModeClicked()
{
    // Only an enabled radio is clicked: it is the user's own selection, which comes
    // back whenever nothing sets the mode.
    m_userMode = IsDlgButtonChecked(IDC_MCP_RADIO_REFRESH) ? MODE_REFRESH : MODE_NONREFRESH;
    UpdateControls();
}

void CMeterCorrectionPage::OnSelchange()
{
    UpdateControls();
}

void CMeterCorrectionPage::OnSelchangeThc()
{
    UpdateControls();
}

void CMeterCorrectionPage::OnBrowseSpectral()
{
    CString filter = LoadStr(IDS_SPECTRAL_FILEFILTER);
    // The folder is named in lpstrFile as well as in lpstrInitialDir, as
    // COneDeviceSensor::SaveCalibrationFile does: lpstrInitialDir alone can lose
    // to the shell's last visited folder.
    const CString folder = SpectralBrowseFolder();
    CFileDialog dlg(TRUE, "ccss", folder.IsEmpty() ? NULL : (LPCSTR)folder, OFN_HIDEREADONLY | OFN_FILEMUSTEXIST, filter, this);
    if ( !folder.IsEmpty() )
        dlg.m_ofn.lpstrInitialDir = (LPCSTR)folder;
    if ( dlg.DoModal() != IDOK )
        return;
    const CString path = dlg.GetPathName();
    // A file already listed (an installed entry's, or one browsed before) is
    // selected, not listed again.
    int ix = FindSpectralByPath(path);
    if ( ix < 0 )
    {
        CString display, why;
        int stated = MODE_UNSTATED;
        if ( !CArgyllSensor::PeekSpectralFile(path, display, stated, why) )
        {
            AfxMessageBox(why, MB_OK | MB_ICONHAND);
            return;
        }
        SpectralItem item;
        item.entry = -1;
        item.file = path;
        item.path = path;
        item.name = FileNameOf(path);
        item.label.Format(LoadStr(IDS_MCP_BROWSED_FMT), (LPCSTR)item.name);
        item.statedMode = stated;
        item.inUse = false;
        ix = AddSpectralItem(item);
    }
    // Browse opens here next time.
    const int slash = ( path.ReverseFind('\\') > path.ReverseFind('/') ) ? path.ReverseFind('\\') : path.ReverseFind('/');
    if ( slash > 0 && m_pSensor != NULL && m_pSensor->HasMeter() )
    {
        const std::string meter = m_pSensor->MeterNameText();
        GetConfig()->WriteProfileString(meter.c_str(), kIniFolder, path.Left(slash + 1));
    }
    SelectByData(IDC_MCP_SPECTRAL_COMBO, ix);
    m_choice = CHOICE_SPECTRAL;
    UpdateControls();
}

void CMeterCorrectionPage::OnBrowseThc()
{
    CString folder;
    GetConfig()->GetEtalonPath(folder);
    CString filter = LoadStr(IDS_MCP_THC_FILTER);
    CFileDialog dlg(TRUE, "thc", NULL, OFN_HIDEREADONLY | OFN_FILEMUSTEXIST, filter, this);
    dlg.m_ofn.lpstrInitialDir = folder;
    if ( dlg.DoModal() != IDOK )
        return;
    const CString path = dlg.GetPathName();
    int found = -1;
    for ( size_t i = 0; i < m_thc.size() && found < 0; ++i )
        if ( m_thc[i].path.CompareNoCase(path) == 0 )
            found = (int)i;
    if ( found < 0 )
    {
        ThcItem item;
        item.path = path;
        item.name = FileNameOf(path);
        item.label = item.name;
        item.inUse = false;
        found = AddThcItem(item);
    }
    SelectByData(IDC_MCP_THC_COMBO, found);
    m_choice = CHOICE_THC;
    UpdateControls();
}

void CMeterCorrectionPage::OnMeterSettings()
{
    if ( m_pSensor == NULL )
        return;
    m_pSensor->ConfigureDeviceSettings(GetParent());
    // The observer may have changed, or a failed start let go of the meter.
    ShowHeader();
    if ( !m_pSensor->HasMeter() )
    {
        LoadLists();
        m_choice = CHOICE_NONE;
    }
    UpdateControls();
}
