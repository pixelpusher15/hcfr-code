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

// MeterCorrectionPage.h: the meter correction page. One page class, two hosts:
// the new-document wizard's Correction step (m_bWizard), and a tab of an Argyll
// sensor's configuration sheet. Correction first (None, a spectral correction, or
// a correction file), the measurement mode below it, and an In force line that
// says what will be used before it is. The rules are libHCFR/MeterCorrectionStep.h.

#if !defined(METERCORRECTIONPAGE_H_INCLUDED)
#define METERCORRECTIONPAGE_H_INCLUDED

#if _MSC_VER > 1000
#pragma once
#endif

#include <vector>

class CArgyllSensor;
struct ArgyllCorrectionChoice;

class CMeterCorrectionPage : public CPropertyPageWithHelp
{
    DECLARE_DYNAMIC(CMeterCorrectionPage)

public:
    CMeterCorrectionPage();
    virtual ~CMeterCorrectionPage();

    enum { IDD = IDD_METER_CORRECTION_PAGE };

    CArgyllSensor* m_pSensor;
    // The wizard's page (its own instance; the sensor's is the sheet's tab).
    BOOL m_bWizard;
    // Wizard: BeginConfigure ran on m_pSensor and has not been cancelled or
    // finished. The wizard cancels it when the page is left by Back or Cancel.
    bool m_begun;
    // Wizard: the choice is in force on m_pSensor (Finish).
    bool m_finished;

    // Wizard: puts m_pSensor back as BeginConfigure found it, unless finished.
    void CancelWizardSession();

    virtual UINT GetHelpId ( LPSTR lpszTopic );

protected:
    struct SpectralItem
    {
        int     entry;      // installed Display Type entry, or -1
        CString file;       // applied as a file (a browsed one, or an installed ccss that states no mode)
        CString path;       // the file on disk it is ("" for none): an installed entry's, or the browsed one
        CString label;      // as listed
        CString name;       // as the In force line names it
        int     statedMode; // MeterCorrectionStep::MODE_*
        bool    inUse;      // the sheet: the correction the sensor has, kept as it is
    };
    struct ThcItem
    {
        CString path;
        CString label;
        CString name;
        bool    inUse;      // the sheet: the correction file the sensor has
    };

    int  m_kind;                        // MeterCorrectionStep::KIND_*
    int  m_nonRefreshIndex;
    int  m_refreshIndex;
    std::vector<SpectralItem> m_spectral;
    std::vector<int>          m_builtin;    // KIND_SINGLE: the built-in entries listed
    std::vector<CString>      m_builtinText;
    std::vector<ThcItem>      m_thc;
    std::vector<int>          m_pre;        // the pre-4.3 list: indexes into m_spectral (entries only)
    int  m_choice;
    int  m_preState;                    // the pre-4.3 list as UpdateControls last left it
    int  m_userMode;
    bool m_holdsSamples;                // the meter takes a spectral sample (inst2_ccss)
    bool m_spectralChoosable;           // ... or lists an installed ccmx
    bool m_exposed;
    bool m_meterAvailable;
    // The thc selected, as read (PeekCorrectionFile).
    int  m_thcPeekFor;                  // the m_thc index read, -1 none
    bool m_thcRead;
    int  m_thcMethod;
    int  m_thcBasis;
    // The sheet: what the page opened with (an unchanged choice is kept as it is).
    int  m_openChoice, m_openSpectral, m_openThc, m_openPre;
    CString m_openFileName;             // the sensor's correction file name at OnInitDialog
    bool m_applied;                     // the sheet: OnApply changed the sensor

    void LoadLists();
    void LoadStateFromSensor();
    void LoadStateFromIni();
    void SaveStateToIni();
    void UpdateControls();
    void ReadSelectedThc();
    void ShowHeader();
    int  SelectedData(UINT comboId) const;
    void SelectByData(UINT comboId, int data);
    int  AddSpectralItem(const SpectralItem& item);
    int  AddThcItem(const ThcItem& item);
    int  FindSpectralByPath(const CString& path) const;
    CString SpectralBrowseFolder() const;
    void FitDroppedWidth(UINT comboId);
    bool BuildChoice(ArgyllCorrectionChoice& c, bool forSheet);
    bool ApplyChoice(bool forSheet);
    CString InForceText(int message, int effectiveMode);

    virtual BOOL OnInitDialog();
    virtual BOOL OnSetActive();
    virtual LRESULT OnWizardBack();
    virtual BOOL OnWizardFinish();
    virtual BOOL OnApply();
    virtual void OnCancel();

    afx_msg void OnChoiceClicked();
    afx_msg void OnModeClicked();
    afx_msg void OnSelchange();
    afx_msg void OnSelchangeThc();
    afx_msg void OnBrowseSpectral();
    afx_msg void OnBrowseThc();
    afx_msg void OnMeterSettings();
    DECLARE_MESSAGE_MAP()
};

#endif // !defined(METERCORRECTIONPAGE_H_INCLUDED)
