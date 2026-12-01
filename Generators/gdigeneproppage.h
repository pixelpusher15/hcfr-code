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

#if !defined(AFX_GDIGENEPROPPAGE_H__761EFDB2_CC92_492A_8393_6C6049498029__INCLUDED_)
#define AFX_GDIGENEPROPPAGE_H__761EFDB2_CC92_492A_8393_6C6049498029__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000
// GDIGenePropPage.h : header file
//

/////////////////////////////////////////////////////////////////////////////
// CGDIGenePropPage dialog

class CGDIGenerator;

class CGDIGenePropPage : public CPropertyPageWithHelp
{
	DECLARE_DYNCREATE(CGDIGenePropPage)

// Construction
public:
	CGDIGenePropPage();
	~CGDIGenePropPage();

// Dialog Data
	//{{AFX_DATA(CGDIGenePropPage)
	enum { IDD = IDD_GENERATOR_GDI_PROP_PAGE };
	CComboBox	m_monitorComboCtrl;
	CComboBox	m_cCastComboCtrl;
	UINT	m_rectSizePercent;
	UINT	m_bgStimPercent;
	UINT	m_Intensity;
	int		m_offsetx,m_offsety;
	//}}AFX_DATA

	CArray <CString,CString> m_monitorNameArray;
    CEdit m_madVREdit;
    CEdit m_madVREdit2;
    CEdit m_madVREdit3;
    CEdit m_madVREdit4;
    CEdit m_usePicEdit;
	CEdit m_bIntensity;
	int m_activeMonitorNum;
	int	m_nDisplayMode;
	int m_selectedGcastNum;
	BOOL m_b16_235;
	BOOL m_busePic;
	BOOL m_bdispTrip,m_brPi_user;
    BOOL m_madVR_3d;
    BOOL m_madVR_vLUT, m_madVR_HDR;
	BOOL m_madVR_OSD;
	BOOL m_bLinear;
	BOOL m_bHdr10;
	bool m_castHasDevice;
	BOOL m_doScreenBlanking;
	CButton m_blankCheck;
	BOOL m_b10bitPGen;
	CButton m_tenBitCheck;
	BOOL m_b10bitMadvr;
	CButton m_tenBitMadvrCheck;

	HMONITOR	m_monitorHandle [ 16 ];
	CGoogleCastWrapper m_GCast;
	CGDIGenerator*	m_pGenerator;

	// Runtime-built "Pattern output" layout (branch uiFixes). The dialog-template
	// positions are ignored; every control is repositioned in Relayout() so all 5
	// localized templates produce one identical, overlap-free layout. The old
	// display-mode radios are hidden and replaced by m_outputCombo.
	CComboBox	m_outputCombo;
	CObArray	m_dynAll;     // runtime-created decoration (for cleanup)
	CButton		*m_grpDisplay, *m_grpMadvr, *m_grpCast, *m_grpPgen, *m_grpSignal, *m_grpPattern, *m_grpBlanking;
	CStatic		*m_lblOutput, *m_lblScreen, *m_lblSize, *m_lblApl, *m_lblIntensity;
	CStatic		*m_lblXoff, *m_lblYoff, *m_lblCastDev, *m_lblRange;
	CStatic		*m_lblOffset;
	CEdit		m_pgenReadout;
	CStatic		m_pgenDvNote;		// pattern-range guidance, shown only while the readout reports Dolby Vision
	BOOL		m_pgenReadoutDovi;	// the last readout reported Dolby Vision (the DoVi mode row)
	CButton		m_pgenSettingsBtn;
	CButton m_pgenRefreshBtn;
	BOOL m_pgenQuerying;
	BOOL m_pgenQuerySettle;		// post-Apply query: settle + retry through the daemon restart
	CBrush m_roBrush;
	afx_msg HBRUSH OnCtlColor(CDC* pDC, CWnd* pWnd, UINT nCtlColor);

	virtual UINT GetHelpId ( LPSTR lpszTopic );

// Overrides
	// ClassWizard generate virtual function overrides
	//{{AFX_VIRTUAL(CGDIGenePropPage)
	public:
	virtual void OnOK();
	virtual BOOL OnSetActive();
	virtual BOOL OnKillActive();
	protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV support
	//}}AFX_VIRTUAL

// Implementation
protected:
	// Generated message map functions
	//{{AFX_MSG(CGDIGenePropPage)
	virtual BOOL OnInitDialog();
	afx_msg void OnTestOverlay();
	afx_msg void OnDropdownMonitorCombo();
	//}}AFX_MSG
	afx_msg void OnSelchangeOutput();
	afx_msg void OnUserPatternClick();
	afx_msg void On10bitClick();
	afx_msg void OnPgenSettings();
	afx_msg void OnPgenRefresh();
	afx_msg void OnDestroy();
	afx_msg LRESULT OnPgenQueryDone(WPARAM, LPARAM);
	CFont m_glyphFont;
	CToolTipCtrl m_pageTip;
	virtual BOOL PreTranslateMessage(MSG* pMsg);
	DECLARE_MESSAGE_MAP()

	void BuildRuntimeLayout();
	void Relayout();
	void QueryPGenerator(bool settle = false);
	void ShowPgenDisconnected();
	void SetPgenReadoutDovi(BOOL dv);
	void PopulateCast();
	int  ComboToMode(int sel);
	int  ModeToCombo(int mode);
};

class CPGenSettingsDlg : public CDialog
{
public:
	CPGenSettingsDlg(CWnd* pParent = NULL);
	enum { IDD = IDD_PGEN_SETTINGS };
	CGDIGenerator* m_pGenerator;
	int m_action;
	BOOL m_applied;		// TRUE once Apply actually sent a command batch (gates the caller's auto-refresh)
	BOOL m_busy;		// TRUE while Apply waits for the generator: no second command batch, reboot or restart
protected:
	CComboBox m_avi[6];
	CStatic m_aviL[6];
	int m_aviInit[6];
	CArray<int,int> m_resIds;
	CComboBox m_drm[2];
	CStatic m_drmL[2];
	int m_drmInit[2];
	CEdit m_ed[4];
	CStatic m_edL[4];
	CString m_edInit[4];
	CComboBox m_doviCombo;
	CStatic m_doviLbl;
	int m_doviInit;
	CButton m_rebootBtn;
	CButton m_restartBtn;
	CButton m_shutdownBtn;
	CStatic m_hdrAvi, m_hdrDrm, m_divider;
	CStatic m_hdrAviLine, m_hdrDrmLine;
	virtual BOOL OnInitDialog();
	virtual void OnOK();
	virtual void OnCancel();
	afx_msg void OnFormatChanged();
	void UpdateRangeState();
	afx_msg void OnReboot();
	afx_msg void OnRestartSw();
	afx_msg void OnShutdown();
	afx_msg void OnDynRangeChanged();
	void UpdateDynRangeState();
	afx_msg void OnDestroy();
	CFont m_glyphFont;
	CToolTipCtrl m_tip;
	CFont m_glyphFontBig;
	virtual BOOL PreTranslateMessage(MSG* pMsg);
	DECLARE_MESSAGE_MAP()
};

//{{AFX_INSERT_LOCATION}}
// Microsoft Visual C++ will insert additional declarations immediately before the previous line.

#endif // !defined(AFX_GDIGENEPROPPAGE_H__761EFDB2_CC92_492A_8393_6C6049498029__INCLUDED_)
