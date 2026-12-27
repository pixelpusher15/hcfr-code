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

// GDIGenerator.h: interface for the CGDIGenerator class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_GDIGENERATOR_H__B88C4ECA_B358_4964_B549_69B51A691C42__INCLUDED_)
#define AFX_GDIGENERATOR_H__B88C4ECA_B358_4964_B549_69B51A691C42__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#include "Generator.h"
#include "../libHDR/IHdrInterface.h"
#include "GDIGenePropPage.h"

#define MAX_MONITOR_NB 4

class CGDIGenerator : public CGenerator   
{
public:
	DECLARE_SERIAL(CGDIGenerator) ;

// Parameters
protected:
	BOOL	m_bBlankingCanceled;
	int		m_activeMonitorNum;
	BOOL	m_bConnect;

// Attributes
	CFullScreenWindow m_displayWindow;
	CGDIGenePropPage m_GDIGenePropertiesPage;
	IHdrInterface *m_HdrInterface;
public:										// public because of callback
	UINT m_monitorNb;						// number of detected monitors
	HMONITOR m_hMonitor[MAX_MONITOR_NB];	// array of detected monitors handles
	int		m_nDisplayMode;
    UINT     m_rectSizePercent;
	UINT     m_bgStimPercent;
	int		m_offsetx,m_offsety;
	BOOL	m_b10bitPGen;
	BOOL	m_b10bitMadvr;
	BOOL	m_b10bitMuri;		// SEVEN-G pattern levels (Muri10bitLevels)
	UINT    m_Intensity;
	// DVDO AVLab TPG (DISPLAY_DVDO) settings, config-backed like the members above.
	CString	m_dvdoComPort;		// e.g. "COM5"
	int		m_dvdoColorSpace;	// 0 = RGB, 1 = YCbCr 4:4:4, 2 = YCbCr 4:2:2
	int		m_dvdoOutputFormat;	// device format code (command 61); 0 = Auto
	int		m_dvdoOutputRange;	// DEVICE output range: 0 = Full, 1 = Limited (config DvdoOutputRange)
	// Murideo Seven-G (DISPLAY_MURIDEO) settings, config-backed like the members above.
	CString	m_muriComPort;		// e.g. "COM6" (serial transport)
	CString	m_muriIp;			// e.g. "192.168.2.100" (network/HTTP transport)
	int		m_muriUseNetwork;	// 1 = network (HTTP for presets/status, raw TCP for patches), 0 = serial
	int		m_muriTcpPort;		// raw-TCP API port for the binary protocol (colour patches)
	int		m_muriColorSpaceId;	// Colour space id (cat 99): 0=RGB(0-255),1=RGB(16-235),2=YC444,3=YC422,4=YC420.
							// Carries the DEVICE's range for RGB and its encoding for YCbCr; sent with every
							// 0x008C patch, so a sweep re-asserts what Apply set instead of overwriting it.
							// -1 = never applied: Init reads the device's own for the session (not persisted).
	BOOL	IsOnOtherMonitor ();
	BOOL	m_bisInited;
	int		m_nPat;

// Implementation
public:
	CGDIGenerator();
	CGDIGenerator(int nDisplayMode, BOOL b16_235);
	virtual ~CGDIGenerator();

	virtual	void Copy(CGenerator * p);
	virtual void Serialize(CArchive& archive); 
	CGenerator * m_patternDGenerator;

	virtual BOOL Init(UINT nbMeasure = 0, bool isSpecial = FALSE);
	virtual BOOL DisplayRGBColor(const ColorRGBDisplay& aRGBColor, MeasureType nPatternType = MT_UNKNOWN, UINT nPatternInfo = 0, BOOL bChangePattern = TRUE, BOOL bSilentMode = FALSE);
	virtual BOOL DisplayRGBColormadVR(const ColorRGBDisplay& aRGBColor, bool first, UINT nPattern);
	virtual BOOL DisplayRGBColorrPI(const ColorRGBDisplay& aRGBColor, bool first, UINT nPattern);
	virtual BOOL DisplayRGBCCast(const ColorRGBDisplay& aRGBColor, bool first, UINT nPattern);
	virtual BOOL DisplayRGBColorDVDO(const ColorRGBDisplay& aRGBColor, bool first, UINT nPattern);
	virtual BOOL DisplayRGBColorMurideo(const ColorRGBDisplay& aRGBColor, bool first, UINT nPattern);
	virtual BOOL CanDisplayAnsiBWRects(); 
	virtual BOOL CanDisplayAnimatedPatterns(BOOL isSpecialty = TRUE); 
	virtual BOOL PaintsTestColorWnd();
	virtual BOOL DisplayAnsiBWRects(BOOL bInvert);
	virtual BOOL DisplayAnimatedBlack();
	virtual BOOL DisplayAnimatedWhite();
	virtual BOOL DisplayGradient();
	virtual BOOL DisplayGradient2();
	virtual BOOL DisplayRG();
	virtual BOOL DisplayRB();
	virtual BOOL DisplayGB();
	virtual BOOL DisplayRGd();
	virtual BOOL DisplayRBd();
	virtual BOOL DisplayGBd();
	virtual BOOL DisplayLramp();
	virtual BOOL DisplayGranger();
	virtual BOOL Display80();
	virtual BOOL DisplayTV();
	virtual BOOL DisplayTV2();
	virtual BOOL DisplaySpectrum();
	virtual BOOL DisplaySramp();
	virtual BOOL DisplayTestimg();
	virtual BOOL DisplayISO12233();
	virtual BOOL DisplayNB();
	virtual BOOL DisplayNBO();
	virtual BOOL DisplayBBCHD();
	virtual BOOL DisplayCROSSd();
	virtual BOOL DisplayCROSSl();
	virtual BOOL DisplayPM5644();
	virtual BOOL DisplayZONE();
	virtual BOOL DisplayVSMPTE();
	virtual BOOL DisplayEramp();
	virtual BOOL DisplayAlign();
	virtual BOOL DisplayAlign2();
	virtual BOOL DisplayUser1();
	virtual BOOL DisplayUser2();
	virtual BOOL DisplayUser3();
	virtual BOOL DisplayUser4();
	virtual BOOL DisplayUser5();
	virtual BOOL DisplayUser6();
	virtual BOOL DisplayTC0();
	virtual BOOL DisplayTC1();
	virtual BOOL DisplayTC2();
	virtual BOOL DisplayTC3();
	virtual BOOL DisplayTC4();
	virtual BOOL DisplayTC5();
	virtual BOOL DisplayBN();
	virtual BOOL DisplayDR0();
	virtual BOOL DisplayDR1();
	virtual BOOL DisplayDR2();
	virtual BOOL DisplaySharp();
	virtual BOOL DisplayClipL();
	virtual BOOL DisplayClipLO();
	virtual BOOL DisplayClipH();
	virtual BOOL DisplayClipHO();
	virtual BOOL DisplayDotPattern( const ColorRGBDisplay&  clr , BOOL dot2, UINT nPads);
	virtual	BOOL DisplayHVLinesPattern( const ColorRGBDisplay&  clr , BOOL dot2, BOOL vLines);
	virtual BOOL DisplayColorLevelPattern( INT clrLevel , BOOL dot2, UINT nPads);
	virtual BOOL DisplayGeomPattern(BOOL dot2, UINT nPads);
	virtual BOOL DisplayConvPattern(BOOL dot2, UINT nPads);
	virtual BOOL DisplayColorPattern( BOOL dot2);
	virtual BOOL DisplayPatternPicture(HMODULE hInst, UINT nIDResource, BOOL bResizePict);

	virtual BOOL Release(INT nbNext = -1);

	virtual void SetPropertiesSheetValues();
	virtual void GetPropertiesSheetValues();

	virtual CString GetActiveDisplayName();

public:
	void GetMonitorList();
	// The PGenerator settings dialog's Apply makes addr ("" = discovery) the PGenerator address.
	void CommitPGenAddress(const CString& addr);
protected:
	std::string GetMonitorName(const MONITORINFOEX *m) const;
};

// The Murideo product name the user sees: model 0 = SEVEN-G, 1 = SIX-G (GDIGenerator.cpp).
const char* CGDIGenerator_MuriModelNameOf(int model);

#endif // !defined(AFX_GDIGENERATOR_H__B88C4ECA_B358_4964_B549_69B51A691C42__INCLUDED_)
