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
	BOOL m_b10bitMuri;			// SEVEN-G pattern levels (GDIGenerator/Muri10bitLevels)
	CButton m_tenBitMuriCheck;
	void SyncMuri10bitCheck();

	HMONITOR	m_monitorHandle [ 16 ];
	CGoogleCastWrapper m_GCast;
	CGDIGenerator*	m_pGenerator;

	// Runtime-built "Pattern output" layout (branch uiFixes). The dialog-template
	// positions are ignored; every control is repositioned in Relayout() so all 5
	// localized templates produce one identical, overlap-free layout. The old
	// display-mode radios are hidden and replaced by m_outputCombo.
	CComboBox	m_outputCombo;
	CObArray	m_dynAll;     // runtime-created decoration (for cleanup)
	CButton		*m_grpDisplay, *m_grpMadvr, *m_grpCast, *m_grpPgen, *m_grpSignal, *m_grpPattern, *m_grpBlanking, *m_grpDvdo, *m_grpMuri;
	CStatic		*m_lblOutput, *m_lblScreen, *m_lblSize, *m_lblApl, *m_lblIntensity;
	CStatic		*m_lblXoff, *m_lblYoff, *m_lblCastDev, *m_lblRange;
	CStatic		*m_lblOffset;
	CStatic		*m_lblDvdoPatCat, *m_lblDvdoPat;
	CEdit		m_pgenReadout;
	CStatic		m_pgenDvNote;		// pattern-range guidance, shown only while the readout reports Dolby Vision
	BOOL		m_pgenReadoutDovi;	// the last readout reported Dolby Vision (the DoVi mode row)
	CButton		m_pgenSettingsBtn;
	CButton m_pgenRefreshBtn;
	// DVDO AVLab TPG (DISPLAY_DVDO) config controls, created programmatically.
	CComboBox	m_dvdoPatCatCombo, m_dvdoPatCombo;
	CButton		m_dvdoShowBtn, m_dvdoOffBtn, m_dvdoRefreshBtn, m_dvdoSettingsBtn;
	CStatic		m_dvdoStatus;
	CEdit		m_dvdoReadout;
	// Murideo Seven-G (DISPLAY_MURIDEO) config controls, created programmatically.
	CStatic		*m_lblMuriPatGrp, *m_lblMuriPat;
	CComboBox	m_muriPatGrpCombo, m_muriPatCombo;
	CEdit		m_muriReadout;
	CButton		m_muriShowBtn, m_muriOffBtn, m_muriRefreshBtn, m_muriSettingsBtn, m_muriEdidBtn;
	CStatic		m_muriStatus;
	int			m_muriPickerModel;	// which Murideo model's catalog the pattern picker holds (-1 = not built)
	CButton		m_sixgSurveyBtn;		// SIX-G only: opens the pattern survey
	BOOL m_pgenQuerying;
	BOOL m_dvdoQuerying;
	BOOL m_muriQuerying;
	BOOL m_pgenQuerySettle;		// post-Apply query: settle + retry through the daemon restart
	BOOL m_pgenLastOk;			// the last status query reached a PGenerator
	// Murideo idle black at OK (libHCFR/MurideoIdleBlack.h). m_muriReadoutOk: the panel readout
	// last ANSWERED since this page's window opened (reset in OnInitDialog), for the model and
	// transport recorded beside it.
	BOOL m_muriReadoutOk;
	int m_muriReadoutModel;
	bool m_muriReadoutNet;
	CString m_muriReadoutIp, m_muriReadoutCom;
	BOOL m_muriPatternShown;	// this page's Show pattern put a built-in pattern up (see OnOK)
	bool MuriReadoutAnsweredFor(int model);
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
	afx_msg void OnDvdoShow();
	afx_msg void OnDvdoOff();
	afx_msg void OnDvdoRefresh();
	afx_msg void OnDvdoSettings();
	void RefreshDvdoStatus();
	afx_msg void OnDvdoCatChange();
	void PopulateDvdoPatternCombo(int cat);
	afx_msg void OnMuriShow();
	afx_msg void OnMuriOff();
	afx_msg void OnMuriRefresh();
	afx_msg void OnMuriSettings();
	afx_msg void OnMuriEdid();
	afx_msg void OnSixGSurvey();
	void RefreshMuriStatus();
	afx_msg void OnMuriPatGrpChange();
	void PopulateMuriPatCombo(int grp);
	void MuriXport(bool& useNet, CString& ip, CString& com);
	afx_msg void OnDestroy();
	afx_msg LRESULT OnPgenQueryDone(WPARAM, LPARAM);
	afx_msg LRESULT OnDvdoQueryDone(WPARAM, LPARAM);
	afx_msg LRESULT OnMuriQueryDone(WPARAM, LPARAM);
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

struct PGenSettings;

class CPGenSettingsDlg : public CDialog
{
public:
	CPGenSettingsDlg(CWnd* pParent = NULL);
	enum { IDD = IDD_PGEN_SETTINGS };
	CGDIGenerator* m_pGenerator;
	int m_action;
	BOOL m_applied;		// TRUE once Apply actually sent a command batch (gates the caller's auto-refresh)
	BOOL m_busy;		// TRUE while Apply waits for the generator: no second command batch, reboot or restart
	BOOL m_startConnected;	// the generator page's last query reached a PGenerator: read it on opening
	BOOL m_addrCommitted;	// Apply made another address the PGenerator address (the caller refreshes)
protected:
	// The PGenerator address, created in code as CMuriSettingsDlg creates its IP field.
	CStatic m_addrLbl, m_addrStatus;
	CEdit m_addrEdit;
	CButton m_addrRefreshBtn;
	CString m_readAddr;	// the address the settings shown were read from ("" = discovery)
	BOOL m_devOk;		// the settings shown were read from a device (at m_readAddr)
	BOOL ReadFrom(const CString& addr, bool fresh);
	void LoadDeviceState(const CStringArray& modeLabels, int curMode, const PGenSettings& st);
	int TypedAddress(CString& addr);
	BOOL DevLive();
	void ShowBadAddress();
	void UpdateDeviceEnable();
	void CommitAddress(const CString& addr);
	afx_msg void OnAddrRefresh();
	afx_msg void OnAddrChange();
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

// Murideo Seven-G output settings, opened from the generator panel's "Settings..."
// button. Programmatic controls over the shared IDD_PGEN_SETTINGS shell.
class CMuriSettingsDlg : public CDialog
{
public:
	CMuriSettingsDlg(CWnd* pParent = NULL);
	enum { IDD = IDD_PGEN_SETTINGS };
protected:
	CStatic  m_lblIp, m_lblCom, m_lblTgrp, m_lblTiming, m_lblFmt, m_lblRange, m_lblGamut, m_lblHdr, m_lblDepth, m_lblDv;
	CButton  m_netCheck;
	CEdit    m_ipEdit;
	CComboBox m_comCombo, m_tgrpCombo, m_timingCombo, m_fmtCombo, m_rangeCombo, m_gamutCombo, m_hdrCombo, m_depthCombo, m_dvCombo;
	CButton  m_testBtn, m_applyBtn, m_closeBtn;
	CStatic  m_status;
	CStatic  m_dvRangeNote;		// Dolby Vision: generator range Full, HCFR's patch range 16-235
	CStatic  m_dvContainer;		// Dolby Vision: the container the packet declares (from References)
public:
	BOOL m_applied;		// TRUE once Apply pushed something the device took (gates the caller's refresh)
protected:
	// The Dolby Vision choice (DolbyVisionTunnel.h index) when the dialog opened, or as the
	// last Apply stored it. What Apply sends is decided against the device, read at the Apply
	// (CGDIGenerator_MuriApplySettings); this only says whether a failed Apply left a changed
	// choice unapplied (OnApply's box).
	int  m_initDv;
	void PersistTransport();
	void PersistSetting(int idx);
	int  ComboCsId();				// derive cat-99 colour-space id from format+range
	void MuriXport(bool& useNet, CString& ip, CString& com);
	void PopulateComPorts();
	void PopulateTimingCombo(int grp);
	virtual BOOL OnInitDialog();
	afx_msg void OnTest();
	afx_msg void OnApply();
	virtual void OnOK();		// Enter reads as Apply - see the implementation
	afx_msg void OnClose2();
	afx_msg void OnTgrpChange();
	afx_msg void OnFmtChange();
	afx_msg void OnDvChange();
	afx_msg void OnNetToggle();
	afx_msg LRESULT OnReadDeviceState(WPARAM, LPARAM);
	void UpdateTransportEnable();
	DECLARE_MESSAGE_MAP()
};

// Murideo connected-sink EDID report, opened from the generator panel's "Sink EDID"
// button. Scrollable read-only decode (General / Video / Audio) with Refresh/Copy/Close.
class CMuriEdidDlg : public CDialog
{
public:
	CMuriEdidDlg(CWnd* pParent = NULL);
	enum { IDD = IDD_PGEN_SETTINGS };
protected:
	CEdit    m_readout;
	CButton  m_refreshBtn, m_copyBtn, m_closeBtn;
	CFont    m_mono;
	void LoadEdid();
	virtual BOOL OnInitDialog();
	afx_msg void OnRefresh();
	afx_msg void OnCopy();
	afx_msg void OnClose2();
	DECLARE_MESSAGE_MAP()
};

// DVDO AVLab TPG output settings, opened from the generator panel's "DVDO settings..."
// button. Programmatic controls over the shared IDD_PGEN_SETTINGS shell (mirrors CMuriSettingsDlg).
class CDvdoSettingsDlg : public CDialog
{
public:
	CDvdoSettingsDlg(CWnd* pParent = NULL);
	enum { IDD = IDD_PGEN_SETTINGS };
protected:
	CStatic   m_lblCom, m_lblRes, m_lblFmt, m_lblRange;
	CComboBox m_comCombo, m_resCombo, m_fmtCombo, m_rangeCombo;
	CButton   m_testBtn, m_applyBtn, m_closeBtn;
	CStatic   m_status;
public:
	BOOL m_applied;		// TRUE once Apply pushed something the device took (gates the caller's refresh)
protected:
	void PopulateComPorts();
	void PersistTransport();
	void SaveToConfig();
	virtual BOOL OnInitDialog();
	afx_msg void OnTest();
	afx_msg void OnApply();
	virtual void OnOK();		// Enter reads as Apply - see the implementation
	afx_msg void OnClose2();
	afx_msg void OnFmtChange();	// YCbCr is limited-range only - see the implementation
	DECLARE_MESSAGE_MAP()
};

// SIX-G pattern survey, opened from the generator panel. Steps the built-in patterns by id;
// for each one the device's acknowledgment and read-back are shown and the tester describes
// what the display shows. Every row goes to a CSV beside ColorHCFR.log and to the device
// transcript. Programmatic controls over the shared IDD_PGEN_SETTINGS shell.
class CSixGSurveyDlg : public CDialog
{
public:
	CSixGSurveyDlg(CWnd* pParent = NULL);
	enum { IDD = IDD_PGEN_SETTINGS };
protected:
	CStatic   m_help, m_status, m_lblName;
	CEdit     m_name;
	CButton   m_backBtn, m_recordBtn, m_skipCheck, m_closeBtn;
	CString   m_com, m_csvPath;
	int       m_id, m_ack, m_readBack;
	bool      m_busy, m_stop;	// stepping over rejected ids; Close or Esc asked it to stop
	bool      m_blackSent;		// the closing black was sent (EndOnBlack), once
	void ShowId(int id, bool skipRejectedForward);
	void EndOnBlack(int result);
	CString CatalogName(int id);
	void AppendRow(const CString& observed);
	virtual BOOL OnInitDialog();
	virtual void OnOK();		// Enter records, like the Record button
	virtual void OnCancel();	// Esc or the title bar's X: stops a running skip first
	afx_msg void OnBack();
	afx_msg void OnRecord();
	afx_msg void OnClose2();
	DECLARE_MESSAGE_MAP()
};

//{{AFX_INSERT_LOCATION}}
// Microsoft Visual C++ will insert additional declarations immediately before the previous line.

#endif // !defined(AFX_GDIGENEPROPPAGE_H__761EFDB2_CC92_492A_8393_6C6049498029__INCLUDED_)
