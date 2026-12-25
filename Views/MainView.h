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
//	Benoit SEGUIN
/////////////////////////////////////////////////////////////////////////////

// MainView.h : interface of the CMainView class
//
/////////////////////////////////////////////////////////////////////////////

#if !defined(AFX_MAINVIEW_H__F4DFD748_954B_43EB_9050_4CC1C81FA527__INCLUDED_)
#define AFX_MAINVIEW_H__F4DFD748_954B_43EB_9050_4CC1C81FA527__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#define HCFR_XYZ_VIEW		0
#define HCFR_SENSORRGB_VIEW	1
#define HCFR_RGB_VIEW		2
#define HCFR_xyz2_VIEW		3
#define HCFR_xyY_VIEW		4

class CGridCtrl;
#include "BtnST.h"
#include "ShadeButtonST.h"
#include "XPGroupBox.h"
#include "RGBLevelWnd.h"
#include "StatsBarWnd.h"
#include "TargetWnd.h"
#include "PPTooltip.h"
#include "DEFilterSegments.h"
#include "ProfilePane.h"

// One half of the measured / reference colour-comparator split swatch.
// Owner-drawn with GDI+ (flat pill with the label and RGB triplet below);
// CMainView pushes state via SetContent, the half labels are fixed per side.
class CCompSwatch : public CStatic
{
public:
	CCompSwatch() : m_side(0), m_fill(RGB(255,255,255)), m_hasColor(FALSE) {}

	void SetContent(COLORREF fill, BOOL hasColor, LPCSTR value, LPCSTR label = NULL)
	{
		m_fill = fill;
		m_hasColor = hasColor;
		m_value = value;
		m_label = label ? CString(label) : CString();   // per-update label override; empty = use control window text
		if ( GetSafeHwnd() )
			Invalidate(FALSE);
	}

	int			m_side;		// 0 = measured (left half), 1 = reference (right half)

protected:
	COLORREF	m_fill;
	BOOL		m_hasColor;
	CString		m_value;
	CString		m_label;

	afx_msg void OnPaint();
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	DECLARE_MESSAGE_MAP()
};

class CMainView : public CFormView
{
protected: // create from serialization only
	CMainView();
	DECLARE_DYNCREATE(CMainView)

public:
	//{{AFX_DATA(CMainView)
	enum { IDD = IDD_MAINVIEW_FORM };
	CComboBox	m_comboMode;
	CMeasuresGroupBox	m_grayScaleGroup;
	CStatsBarWnd	m_statsBar;
	CXPGroupBox	m_sensorGroup;
	CXPGroupBox	m_generatorGroup;
	CXPGroupBox	m_datarefGroup;
	CXPGroupBox	m_displayGroup;
	CXPGroupBox	m_paramGroup;
	CXPGroupBox	m_selectGroup;
	CXPGroupBox	m_viewGroup;
	CButton		m_editCheckButton;
	BOOL		m_datarefCheckButton;
	CButton		m_AdjustXYZCheckButton;
	CButtonST	m_grayScaleButton;
	CString	m_measureGoCaption;	// original button caption (Go/Start/Vai), restored when not measuring
	CButtonST	m_grayScaleDeleteButton;
	CButtonST	m_configSensorButton;
	CButton		m_avgLowLightCheck;
	CButtonST	m_configGeneratorButton;
	CStatic	m_valuesStatic;
	CStatic	m_colordataStatic;
	CString	m_generatorName;
	CString	m_sensorName;
	CStatic	m_refInfo;
	CStatic	m_TargetStatic;
	CCompSwatch	m_Ccomp,m_Ccomp3;
	CStatic	m_RGBLevelsStatic;
	CStatic		m_RGBLevelsLabel;
	CComboBox	m_comboDisplay;
	CDEFilterSegments	m_3dDEFilter;	// dE filter segments (info pane, 3D viewer only)
	CProfilePane	m_profilePane;	// display-profile pane (replaces the grid, mode 13)
	CButtonST	m_testAnsiPatternButton;
	CButtonST	m_refs;
	CButtonST	m_satAllLevelsButton;	// runtime-created; sat modes only: measure this hue at every stim level
	CComboBox	m_comboDisplayType;	// Display-type dropdown (runtime-created, replaces the 5 radios)
	CComboBox	m_comboSteps;	// per-mode pattern-steps dropdown (runtime-created, under the mode combo)
	CComboBox	m_comboStimLevel;	// saturation stimulus-level dropdown (runtime-created, sat modes only)
	CStatic		m_lblMode, m_lblSteps, m_lblStim;	// ClearType captions under the three dropdowns
	CFont		m_captionFont;	// caption font (1px smaller than the section labels)
	CFont		m_fluentFont;	// Segoe Fluent Icons font for the +/- glyphs
	//}}AFX_DATA

private:
    void AddColorToGrid(const ColorTriplet& color, GV_ITEM& Item, const char* format);
    void BlankSelectedColorRows(GV_ITEM& Item, int count, int skip);

    BOOL		m_bPositionsInit;
    BOOL		m_bInSizeMove;
	POINT		m_InitialWindowSize;
	RECT		m_OriginalRect;
	CPtrList	m_CtrlInitPos;
	CFont		line_Font;
	CFont		m_sectionFont;	// Segoe UI ClearType for the RGB Levels / Current Measure / Target labels
	DWORD		m_dwInitialUserInfo;

	// Information windows
	CWnd *		m_pInfoWnd;
	CWnd *		m_pInfoWnd2;
	CWnd *		m_pInfoWnd3;
	CWnd *		m_pInfoWnd4;
	CWnd *		m_pInfoWnd5;
	CWnd *		m_pInfoWnd6;
	CWnd *		m_pInfoWnd7;
	CWnd *		m_pInfoWnd8;
	CWnd *		m_pInfoWnd9;
	CWnd *		m_pInfoWnd10;
	CWnd *		m_pInfoWnd11;
	CWnd *		m_pInfoWnd12;
	CWnd *		m_pInfoWnd13;

	void InsetInfoWindows();
	void UpdateInfoDisplayLabels();
	bool InfoPaneNeedsHDRRebuild() const;
	CString m_infoDisplaySDRLabels[3];	// DLGINIT text of the gamma entries 3, 4 and 11
	bool m_bInfoBuiltHDR;	// reference TF was PQ/HLG when the info pane was built


// Attributes
public:
	int m_displayMode, target_Size;
	int m_infoDisplay;
	bool m_bUpdate, refresh;
	int m_displayType;
	int	m_nSizeOffset;
	int last_minCol;
	int minCol;
	double dEavg_gs;
	double dEmax_gs;
	double dEavg_cc;
	double dEmax_cc;
	double dEavg_sr;
	double dEmax_sr;
	double dEavg_sg;
	double dEmax_sg;
	double dEavg_sb;
	double dEmax_sb;
	double dEavg_sy;
	double dEmax_sy;
	double dEavg_sc;
	double dEmax_sc;
	double dEavg_sm;
	double dEmax_sm;
	double dEavg, dLavg, dCavg, dHavg;
	double dEmax;
	int	dEcnt;
	double dE10;
	double dE10min;
	// UpdateGrid passes made so far. A view that shows the grid's figures for
	// the same readings (the CIE chart's hover dE and its worst-dE markers)
	// re-renders when it changed, whatever made the grid recompute: a
	// preferences change, a reading edited, another patch list, a reference
	// document set or cleared.
	unsigned int m_nGridPasses;
	BOOL m_userBlack;
	BOOL m_bShowPatchLabels;	// patch-list label row on/off (INI MainView, Show Patch Labels)
	BOOL ShowPatchLabelRow();	// the label row is in the grid now
	CString m_strSummaryShownGen;	// the generated lines the Summary pane was last written with (SummaryUserText)
	void RefreshSummaryPane();	// rewrite the Summary pane when the document's text differs from it
	CColor m_oldBlackGS, refColor_for_color_comp;
	double YWhite_for_color_comp;
	// The white UpdateGrid judges the user patch list's own points against
	// (CMeasure::GetListPointWhiteSource) when that rule names one, for
	// GetItemText's luminance rows on the patch-list page; noDataColor when
	// the page keeps its own white chain. Set by every UpdateGrid.
	CColor m_listPointWhite;
	// The list point white source (ShownWhiteSource) and white of the last
	// UpdateGrid pass of the patch-list page: a change during a run forces a
	// full pass (ListPointWhiteChanged), so no column keeps a dE or luminance
	// computed against the white before it.
	int m_listPointWhiteSourceSeen;
	CColor m_listPointWhiteSeen;
	CColor m_oldBlackNB;
	CColor m_oldBlackOnOff;	// the on/off black the override swap took out (InitGrid)
	// per captured slot: the capture predates its series' data (BlackOverrideRule)
	bool m_bOldBlackGSPredatesData, m_bOldBlackNBPredatesData, m_bOldBlackOnOffPredatesData;
	bool isSelectedWhiteY;
	int last_Col;
	int last_Size;
	int last_Display;
	double m_RefWhite;
	double m_YWhite, m_dE;
	// The selected column has no reference (UpdateGrid: its dE row is empty,
	// the patch-list page with no white or a primaries-page column without
	// references or white). m_RefColor is then noDataColor on purpose and the
	// comparator shows no reference instead of the last one.
	BOOL m_bSelNoReference;
	// With m_bSelNoReference: the column has no white either. m_YWhite is then
	// the white the view's own chain gives that column, which only colors the
	// measured swatch; its code triplet is not printed.
	BOOL m_bSelNoWhite;
	bool isGS;
	double r1, r2;
	double g1, g2;
	double b1, b2;
	CString trip1,trip2;
	CString m_infoLine;
	double m_meas_r, m_meas_g, m_meas_b;
	double m_ref_r, m_ref_g, m_ref_b;
	double m_meas_r1, m_meas_g1, m_meas_b1;
	double m_ref_r1, m_ref_g1, m_ref_b1;

	std::vector<double> dEvector, dLvector, dCvector, dHvector;

	// Per-column dE/L/C/H cache for the color checker grid (mode 11); -1 =
	// no valid dE. Lets the realtime sweep path refresh only the just-measured
	// column and re-aggregate the summary from here instead of recomputing all
	// N columns per patch -- same incremental idea as the 3D viewer's
	// UPD_REALTIME+13 path. m_nGridIncrCol is the single-shot column request
	// consumed by UpdateGrid; m_nGridLastRTCol bounds its catch-up window
	// (a sensor retry steps the sweep index back).
	std::vector<double> m_ccDECache, m_ccDLCache, m_ccDCCache, m_ccDHCache;
	int m_nGridIncrCol;
	int m_nGridLastRTCol;
	// The signal flag (StampReference.h, StampSignalCompare), per column of the
	// page: 0 when the column is not flagged, else 1 + 2 * (10-bit) + (limited)
	// for the signal its reading was measured with. Kept across incremental
	// passes like the caches above. m_signalNote is the note the last pass
	// appended to the stats bar, so the next pass can replace it.
	std::vector<int> m_colSignal;
	CString m_signalNote;
	void MarkSignalColumn ( int j, const CColor & aColor );
	CString SignalFlagNote () const;

	CBrush *m_pBgBrush;
	CRect  m_rcButtonPanel;	// solid panel behind the Display dropdown + action buttons

	CDataSetDoc* GetDocument();

	CTargetWnd		m_Target;
	CRGBLevelWnd	m_RGBLevels;

	CColor		m_SelectedColor, m_LastColor, m_RefColor, m_lastRefColor;

	void SetSelectedColor ( CColor & clr, bool inMeasure = FALSE )	{ m_SelectedColor = clr; GetDocument () -> SetSelectedColor ( clr ); if (!inMeasure) RefreshSelection (); }
	void SetLastColor ( CColor & clr, bool inMeasure = FALSE )	{ m_LastColor = clr; GetDocument () -> SetLastColor ( clr ); if (!inMeasure) RefreshSelection (); }

	void RefreshSelection (bool b_minCol = TRUE, bool inMeasure = FALSE);
	void HighlightMeasuringColumn(int gridCol);

// Operations
public:
	void UpdateAllGrids();
	DWORD	GetUserInfo ();
	void	SetUserInfo ( DWORD dwUserInfo );
	virtual BOOL PreTranslateMessage( MSG* pMsg);
	void InitGrid(bool sizeGrid=false);
	void UpdateGrid();
	// The black-override swap (InitGrid): whether this view holds the document's
	// own black, and writing it back into the document (BlackOverrideRule.h).
	// PutBackSwappedBlack leaves the swap on; InitGrid ends it on untick.
	BOOL HoldsSwappedBlack() const { return m_userBlack; }
	void PutBackSwappedBlack();

protected:
	void InitSelectedColorGrid();
	void InitButtons();
	void InitGroups();
	void LayoutTopRow();
	void UpdateParamCombos();	// populate + show/hide the steps/stimulus dropdowns for m_displayMode
	void ReloadSelectedSatColor();	// re-read the selected saturation patch from the level just bound
	BOOL CurrentModeSweepHasData();	// any measured value in the current mode's sweep arrays
	void UpdateContrastValuesInGrid ();
	CPPToolTip	m_tooltip;
	CString GetItemText(CColor & aMeasure, double YWhite, CColor & aReference, CColor & aRefDocColor, double YWhiteRefDoc, int aComponentNum, int nCol, double Offset, bool isGS);
	LPSTR GetGridRowLabel(int aComponentNum);
	bool binfoRedraw;
// Overrides
	// ClassWizard generated virtual function overrides
	//{{AFX_VIRTUAL(CMainView)
	protected:
	virtual void DoDataExchange(CDataExchange* pDX);    // DDX/DDV support
	virtual void OnInitialUpdate(); // called first time after construct
	BOOL IsMdiActiveDocument();	// MDI walk resolves to this view's document (activation-ordering guard)
	int ModeComboIndexFor(int mode);	// display mode -> mode-combo item ("Custom Sequences" alias for 11+USER)
	void SyncModeComboToCCMode();	// mode 11: select the item the current CC mode maps to
	virtual BOOL OnPreparePrinting(CPrintInfo* pInfo);
	virtual void OnBeginPrinting(CDC* pDC, CPrintInfo* pInfo);
	virtual void OnEndPrinting(CDC* pDC, CPrintInfo* pInfo);
	virtual void OnPrint(CDC* pDC, CPrintInfo* pInfo);
	virtual void OnUpdate(CView* pSender, LPARAM lHint, CObject* pHint);
	//}}AFX_VIRTUAL

// Implementation
public:
	virtual ~CMainView();
#ifdef _DEBUG
	virtual void AssertValid() const;
	virtual void Dump(CDumpContext& dc) const;
#endif

protected:
	CGridCtrl* m_pGrayScaleGrid;
	CGridCtrl* m_pSelectedColorGrid;
	int m_nSelColorGridReadingType;	// gates selected-color grid rebuilds: reading type it was built for (-1 = unbuilt)
	void OnGrayScaleGridBeginEdit(NMHDR *pNotifyStruct,LRESULT* pResult);
	void OnGrayScaleGridEndEdit(NMHDR *pNotifyStruct,LRESULT* pResult);
	void OnGrayScaleGridEndSelChange(NMHDR *pNotifyStruct,LRESULT* pResult);

public:
	void UpdateMeasurementsAfterBkgndMeasure ();
	afx_msg void OnSelchangeInfoDisplay();
	afx_msg void OnSelchangeComboMode();
	afx_msg void On3DDEFilterClicked();
	afx_msg void OnProfilePaneAction();
	void StartProfileCapture();
	void SelectProfilePatch(int idx);	// load a profile patch into the selected-color panel + reference comparator
	void LayoutProfilePane();	// mode 13: pane fills the whole group interior
	afx_msg void OnDropdownComboMode();
	afx_msg void OnSelchangeDisplayType();
	afx_msg void OnSelchangeComboSteps();
	afx_msg void OnSelchangeComboStimLevel();
	afx_msg void OnMeasureSatColorAllLevels();
	afx_msg void OnSizePlus();
	afx_msg void OnSizeMinus();
	afx_msg void OnCcSetNamePicker();	// stats-bar name chip: user patch set picker (mode 11)
	void ResyncCCControls();	// mode 11: combos and grid follow the CC state after activation
	void SelectDisplayMode(int mode);	// show this display mode, as a mode-combo pick would

// Generated message map functions
protected:
	//{{AFX_MSG(CMainView)
	afx_msg void OnXyzRadio();
	afx_msg void OnSensorrgbRadio();
	afx_msg void OnRgbRadio();
	afx_msg void OnXyz2Radio();
	afx_msg void OnxyYRadio();
	afx_msg void OnEditgridCheck();
	afx_msg void OnDatarefCheck();
	afx_msg void OnAdjustXYZCheck();
	afx_msg void OnAvgLowLightCheck();
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	afx_msg void OnSysColorChange();
	afx_msg HBRUSH OnCtlColor(CDC* pDC, CWnd* pWnd, UINT nCtlColor);
	afx_msg LRESULT OnCtlColorStatic(WPARAM wParam, LPARAM lParam);
	afx_msg void OnMeasureGrayScale();
	void SetMeasureButtonForMode();
public:
	void SetMeasureButtonStop(BOOL bStop);
	void SetAllLevelsButtonStop(BOOL bStop);
protected:
	afx_msg void OnDeleteGrayscale();
	afx_msg void OnSize(UINT nType, int cx, int cy);
	afx_msg void OnEnterSizeMove();
	afx_msg void OnExitSizeMove();
	afx_msg void OnTimer(UINT_PTR nIDEvent);
	afx_msg void OnChangeInfosEdit();
	afx_msg void OnHelp();
	afx_msg void OnEditCopy();
	afx_msg void OnUpdateEditCopy(CCmdUI* pCmdUI);
	afx_msg void OnEditCut();
	afx_msg void OnUpdateEditCut(CCmdUI* pCmdUI);
	afx_msg void OnEditPaste();
	afx_msg void OnUpdateEditPaste(CCmdUI* pCmdUI);
	afx_msg void OnEditUndo();
	afx_msg void OnUpdateEditUndo(CCmdUI* pCmdUI);
	afx_msg void OnDeltaposSpinView(NMHDR* pNMHDR, LRESULT* pResult);
	afx_msg void OnAnsiContrastPatternTestButton();
	afx_msg void OnRefs();
	//}}AFX_MSG
	afx_msg LRESULT OnSetUserInfoPostInitialUpdate(WPARAM wParam, LPARAM lParam);
	afx_msg LRESULT OnRebuildInfoDisplay(WPARAM wParam, LPARAM lParam);
 public:
	DECLARE_MESSAGE_MAP()
};

#ifndef _DEBUG  // debug version in ColorHCFRView.cpp
inline CDataSetDoc* CMainView::GetDocument()
   { return (CDataSetDoc*)m_pDocument; }
#endif


/////////////////////////////////////////////////////////////////////////////
// CSubFrame: transparent frame window which contains sub views inside CMainView

class CSubFrame : public CFrameWnd
{
public:
	CSubFrame();

	DECLARE_DYNAMIC(CSubFrame)

public:
	virtual BOOL PreCreateWindow(CREATESTRUCT& cs);

// Generated message map functions
public:
	//{{AFX_MSG(CSubFrame)
	afx_msg void OnPaint();
	afx_msg void OnSize(UINT nType, int cx, int cy);
	afx_msg BOOL OnEraseBkgnd(CDC* pDC);
	afx_msg void OnDestroy();
	//}}AFX_MSG
	DECLARE_MESSAGE_MAP()
};

/////////////////////////////////////////////////////////////////////////////

//{{AFX_INSERT_LOCATION}}
// Microsoft Visual C++ will insert additional declarations immediately before the previous line.

#endif // !defined(AFX_MAINVIEW_H__F4DFD748_954B_43EB_9050_4CC1C81FA527__INCLUDED_)
