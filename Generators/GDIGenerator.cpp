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

// GDIGenerator.cpp: implementation of the CGDIGenerator class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ColorHCFR.h"
#include "GDIGenerator.h"
#include "ArchiveExtension.h"
#include "madTPG.h"
#include "../PatternDisplay.h"
#include "../libnum/numsup.h"
#include "../libconv/conv.h"
#include "../libccast/ccmdns.h"
#include "../libccast/ccwin.h"
#include "../libccast/ccast.h"
#include "../MainFrm.h"
#include "../MeasurePerf.h"

#include <string>
#include <vector>
#include <float.h>

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

// we use multimon stubs to
// allow backwards compatibilty and
// this doesn't get defined
#if (WINVER < 0x0500)
#define EDD_GET_DEVICE_INTERFACE_NAME 0x00000001
#endif

BOOL CALLBACK MonitorEnumProc( HMONITOR hMonitor, HDC hdcMonitor, LPRECT lprcMonitor, LPARAM dwData )
{
	CGDIGenerator *pClass=(CGDIGenerator *)dwData;

	pClass->m_hMonitor[pClass->m_monitorNb]=hMonitor;
	pClass->m_monitorNb++;
	return ( pClass->m_monitorNb < MAX_MONITOR_NB );
}


//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

IMPLEMENT_SERIAL(CGDIGenerator,CGenerator,1) ;

CGDIGenerator::CGDIGenerator()
{
	m_bBlankingCanceled = FALSE;
	m_displayWindow.m_rectSizePercent=GetConfig()->GetProfileInt("GDIGenerator","SizePercent",10);
	m_displayWindow.m_offsetx = GetConfig()->GetProfileInt("GDIGenerator","XOffset",0);
	m_displayWindow.m_offsety = GetConfig()->GetProfileInt("GDIGenerator","YOffset",0);
	m_displayWindow.m_bgStimPercent=GetConfig()->GetProfileInt("GDIGenerator","bgStimPercent",0);
	m_displayWindow.m_Intensity=GetConfig()->GetProfileInt("GDIGenerator","Intensity",100);
	m_displayWindow.m_busePic=GetConfig()->GetProfileInt("GDIGenerator","USEPIC",0);
	m_displayWindow.m_bdispTrip=GetConfig()->GetProfileInt("GDIGenerator","DISPLAYTRIPLETS",1);
	m_displayWindow.m_brPi_user=GetConfig()->GetProfileInt("GDIGenerator","DISPLAYRPIUSER",0);
	m_displayWindow.m_bLinear=GetConfig()->GetProfileInt("GDIGenerator","LOADLINEAR",1);
	m_rectSizePercent = m_displayWindow.m_rectSizePercent;
	m_bgStimPercent = m_displayWindow.m_bgStimPercent;
	m_offsetx = m_displayWindow.m_offsetx;
	m_offsety = m_displayWindow.m_offsety;
	m_Intensity = m_displayWindow.m_Intensity;
	m_patternDGenerator=NULL;
	m_HdrInterface=NULL;

	m_GDIGenePropertiesPage.m_pGenerator = this;
	GetMonitorList();
	m_activeMonitorNum = m_monitorNb-1;

	m_nDisplayMode = GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE);
	m_b16_235 = GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1);
	m_busePic = GetConfig()->GetProfileInt("GDIGenerator","USEPIC",0);
	m_bLinear = GetConfig()->GetProfileInt("GDIGenerator","LOADLINEAR",1);
	m_bHdr10 = GetConfig()->GetProfileInt("GDIGenerator","EnableHDR10",0);
	m_bdispTrip = GetConfig()->GetProfileInt("GDIGenerator","DISPLAYTRIPLETS",1);
	m_brPi_user = GetConfig()->GetProfileInt("GDIGenerator","DISPLAYRPIUSER",0);
	m_b10bitPGen = GetConfig()->GetProfileInt("GDIGenerator","TenBitPGen",0);
	m_b10bitMadvr = GetConfig()->GetProfileInt("GDIGenerator","TenBitMadvr",0);
    m_madVR_3d = GetConfig()->GetProfileInt("GDIGenerator","MADVR3D",1);
    m_madVR_vLUT = GetConfig()->GetProfileInt("GDIGenerator","MADVRvLUT",1);
    m_madVR_HDR = GetConfig()->GetProfileInt("GDIGenerator","MADVRHDR",0);
    m_madVR_OSD = GetConfig()->GetProfileInt("GDIGenerator","MADVROSD",0);
	m_displayWindow.SetDisplayMode(m_nDisplayMode);	
//	m_displayWindow.SetDisplayMode();	
	m_bisInited = FALSE;

	CString str;
	str.LoadString(IDS_GDIGENERATOR_PROPERTIES_TITLE);
	m_propertySheet.SetTitle(str); 
	m_propertySheet.m_psh.dwFlags |= PSH_NOAPPLYNOW;

	AddPropertyPage(&m_GDIGenePropertiesPage);
	m_propertySheet.RemovePage(&m_GeneratorPropertiePage);

	str.LoadString(IDS_GDIGENERATOR_NAME);
	SetName(str);
	m_bConnect = FALSE;
}

CGDIGenerator::CGDIGenerator(int nDisplayMode, BOOL b16_235)
{
	// This constructor is used by pattern generator: no screen blanking
	m_bBlankingCanceled = FALSE;
	m_doScreenBlanking = FALSE;
	m_displayWindow.m_rectSizePercent=100;
	m_displayWindow.m_bgStimPercent=0;
	m_displayWindow.m_offsetx = 0;
	m_displayWindow.m_offsety = 0;
	m_displayWindow.m_Intensity=100;
	m_displayWindow.m_busePic=FALSE;
	m_displayWindow.m_brPi_user = FALSE;
	m_displayWindow.m_bdispTrip=FALSE;
	m_displayWindow.m_bLinear=FALSE;
	m_displayWindow.m_bHdr10=FALSE;
	m_HdrInterface=NULL;
	m_nPat = 0;

	m_GDIGenePropertiesPage.m_pGenerator = this;
	GetMonitorList();
	m_activeMonitorNum = m_monitorNb-1;

	m_nDisplayMode = nDisplayMode;
	m_b16_235 = b16_235;
	m_b10bitPGen = GetConfig()->GetProfileInt("GDIGenerator","TenBitPGen",0);
	m_b10bitMadvr = GetConfig()->GetProfileInt("GDIGenerator","TenBitMadvr",0);
	m_displayWindow.SetDisplayMode(nDisplayMode);

	CString str;
	str.LoadString(IDS_GDIGENERATOR_PROPERTIES_TITLE);
	m_propertySheet.SetTitle(str); 
	m_propertySheet.m_psh.dwFlags |= PSH_NOAPPLYNOW;

	AddPropertyPage(&m_GDIGenePropertiesPage);
	m_propertySheet.RemovePage(&m_GeneratorPropertiePage);

	str.LoadString(IDS_GDIGENERATOR_NAME);
	SetName(str);
	m_bConnect = FALSE;
	Init();
}

CGDIGenerator::~CGDIGenerator()
{
	if (m_HdrInterface)
	{
		OutputDebugString("Destroy existing HdrInterface");
		delete m_HdrInterface;
	}
} 

void CGDIGenerator::Copy(CGenerator * p)
{
	CGenerator::Copy(p);

	m_activeMonitorNum = ((CGDIGenerator*)p)->m_activeMonitorNum;
	m_nDisplayMode = ((CGDIGenerator*)p)->m_nDisplayMode;

}

void CGDIGenerator::GetMonitorList()
{
	m_monitorNb=0;
	// Get monitors handles and nb 
	EnumDisplayMonitors(NULL,NULL,MonitorEnumProc,(LPARAM)this);
	
	MONITORINFOEX	mi;
	mi.cbSize = sizeof ( mi );

	// Fill monitor string array used for combo box in properties sheet
	m_GDIGenePropertiesPage.m_monitorNameArray.RemoveAll();
	for(UINT i=0; i<m_monitorNb; i++)
	{
		GetMonitorInfo ( m_hMonitor[i], & mi );
		std::string sMonitor = GetMonitorName(&mi);
		m_GDIGenePropertiesPage.m_monitorNameArray.Add(sMonitor.c_str());		
		m_GDIGenePropertiesPage.m_monitorHandle [ i ] = m_hMonitor [ i ];
	}
}

std::string CGDIGenerator::GetMonitorName(const MONITORINFOEX *m) const
{
	std::string sMonitor;
	if (!m)
		return sMonitor;

	// Prefer the OS friendly monitor name (e.g. "DELL U2720Q") from the DisplayConfig
	// API. The legacy EnumDisplayDevices path below only yields the generic driver
	// name ("Generic PnP Monitor") and is kept as a fallback.
	UINT32 numPaths = 0, numModes = 0;
	if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &numPaths, &numModes) == ERROR_SUCCESS)
	{
		std::vector<DISPLAYCONFIG_PATH_INFO> paths(numPaths);
		std::vector<DISPLAYCONFIG_MODE_INFO> modes(numModes);
		if (numPaths && QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &numPaths, paths.data(), &numModes, modes.data(), NULL) == ERROR_SUCCESS)
		{
			for (UINT32 i = 0; i < numPaths; i++)
			{
				// Match this path's GDI source name against the monitor's device name.
				DISPLAYCONFIG_SOURCE_DEVICE_NAME src;
				SecureZeroMemory(&src, sizeof(src));
				src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
				src.header.size = sizeof(src);
				src.header.adapterId = paths[i].sourceInfo.adapterId;
				src.header.id = paths[i].sourceInfo.id;
				if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS)
					continue;

				char gdiName[CCHDEVICENAME] = { 0 };
				WideCharToMultiByte(CP_ACP, 0, src.viewGdiDeviceName, -1, gdiName, sizeof(gdiName), NULL, NULL);
				if (strcmp(gdiName, m->szDevice) != 0)
					continue;

				// Found it; ask for the EDID friendly name on the target.
				DISPLAYCONFIG_TARGET_DEVICE_NAME tgt;
				SecureZeroMemory(&tgt, sizeof(tgt));
				tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
				tgt.header.size = sizeof(tgt);
				tgt.header.adapterId = paths[i].targetInfo.adapterId;
				tgt.header.id = paths[i].targetInfo.id;
				if (DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS)
				{
					if (tgt.monitorFriendlyDeviceName[0])
					{
						char friendly[64] = { 0 };
						WideCharToMultiByte(CP_ACP, 0, tgt.monitorFriendlyDeviceName, -1, friendly, sizeof(friendly), NULL, NULL);
						sMonitor = friendly;
					}
					else if (tgt.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL
						|| tgt.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED
						|| tgt.outputTechnology == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED)
					{
						// Built-in laptop panels usually carry no EDID name; match Windows.
						sMonitor = "Internal Display";
					}
				}
				break;
			}
		}
	}

	if (!sMonitor.empty())
		return sMonitor;

	// Fallback: legacy driver name via EnumDisplayDevices.
	DISPLAY_DEVICE  dd, dm;

	SecureZeroMemory(&dd, sizeof(dd));
	dd.cb = sizeof(dd);

	SecureZeroMemory(&dm, sizeof(dm));
	dm.cb = sizeof(dm);

	for (DWORD numAdapter = 0; EnumDisplayDevices(NULL, numAdapter, &dd, EDD_GET_DEVICE_INTERFACE_NAME); numAdapter++)
	{
		if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP))
		{
			; // silently ignore as it's disabled or virtual
		}
		else if (strcmp(dd.DeviceName, m->szDevice))
		{
			; // silently ignore as it's not the right monitor
		}
		else if (EnumDisplayDevices(dd.DeviceName, 0, &dm, 0))
		{
			sMonitor = dm.DeviceString;
		}
	}
	return sMonitor;
}

BOOL CGDIGenerator::IsOnOtherMonitor ()
{
	BOOL		bResult = FALSE;
	MONITORINFO	mi;
	RECT		Rect, Rect2;

	if ( m_monitorNb > 1 && m_hMonitor[m_activeMonitorNum] != NULL )
	{
		mi.cbSize = sizeof ( mi );
		GetMonitorInfo ( m_hMonitor[m_activeMonitorNum], & mi );

		AfxGetMainWnd () -> GetWindowRect ( & Rect );
		if ( ! IntersectRect ( & Rect2, & Rect, & mi.rcMonitor ) )
			bResult = TRUE;
	}

	return bResult;
}

void CGDIGenerator::Serialize(CArchive& archive)
{
	CGenerator::Serialize(archive);

	if (archive.IsStoring())
	{
		int version=4;
		archive << version;
		archive << m_displayWindow.m_offsetx;
		archive << m_displayWindow.m_offsety;
		archive << m_displayWindow.m_rectSizePercent;
		archive << m_displayWindow.m_bgStimPercent;
		archive << m_displayWindow.m_Intensity;
		archive << m_activeMonitorNum;
		archive << m_nDisplayMode;

		// Forward-compatible extension trailer (ArchiveExtension.h); empty here.
		CExtensionWriter ext;
		ext.Write(archive);
	}
	else
	{
		int version;
		archive >> version;
		if ( version > 4 )
			throw new CNewerSchemaException ( "CGDIGenerator", version );
		if ( version > 2)
		{
			archive >> m_displayWindow.m_offsetx;
			archive >> m_displayWindow.m_offsety;
		}
		archive >> m_displayWindow.m_rectSizePercent;
		archive >> m_displayWindow.m_bgStimPercent;
		archive >> m_displayWindow.m_Intensity;
		archive >> m_activeMonitorNum;
		if ( version > 1 )
		{
			int m_cDisplayMode = m_nDisplayMode;
			archive >> m_nDisplayMode;
			if (m_nDisplayMode != m_cDisplayMode)
			{
				GetColorApp()->InMeasureMessageBox("Restoring generator setting from save file...", "Generator Change", MB_OK);
				GetConfig()->WriteProfileInt("GDIGenerator","DisplayMode", m_nDisplayMode);
				GetConfig()->RefreshUse10bitLevels();
				SetPropertiesSheetValues();
			}
		}
		else
			m_nDisplayMode = DISPLAY_DEFAULT_MODE;

		if ( version >= 4 )
		{
			// Skip any field a newer build added to this block.
			CExtensionReader ext(archive);
			BYTE  tag;
			DWORD cb;

			while ( ext.Next(tag, cb) )
				ext.Skip();
			ext.Close();
		}
	}
}

void CGDIGenerator::SetPropertiesSheetValues()
{
	CGenerator::SetPropertiesSheetValues();

	m_GDIGenePropertiesPage.m_doScreenBlanking = m_doScreenBlanking;

	m_GDIGenePropertiesPage.m_rectSizePercent=m_displayWindow.m_rectSizePercent;
	m_GDIGenePropertiesPage.m_bgStimPercent=m_displayWindow.m_bgStimPercent;
	m_GDIGenePropertiesPage.m_Intensity=m_displayWindow.m_Intensity;
	m_GDIGenePropertiesPage.m_offsetx=m_displayWindow.m_offsetx;
	m_GDIGenePropertiesPage.m_offsety=m_displayWindow.m_offsety;
	m_GDIGenePropertiesPage.m_activeMonitorNum=m_activeMonitorNum;
	m_GDIGenePropertiesPage.m_nDisplayMode=m_nDisplayMode;
	m_GDIGenePropertiesPage.m_b16_235=m_b16_235;
	m_GDIGenePropertiesPage.m_busePic=m_busePic;
	m_GDIGenePropertiesPage.m_bLinear=m_bLinear;
	m_GDIGenePropertiesPage.m_bdispTrip=m_bdispTrip;
	m_GDIGenePropertiesPage.m_brPi_user=m_brPi_user;
	m_GDIGenePropertiesPage.m_b10bitPGen=m_b10bitPGen;
	m_GDIGenePropertiesPage.m_b10bitMadvr=m_b10bitMadvr;
	m_GDIGenePropertiesPage.m_madVR_3d=m_madVR_3d;
	m_GDIGenePropertiesPage.m_madVR_vLUT=m_madVR_vLUT;
	m_GDIGenePropertiesPage.m_madVR_HDR=m_madVR_HDR;
	m_GDIGenePropertiesPage.m_madVR_OSD=m_madVR_OSD;
}

void CGDIGenerator::GetPropertiesSheetValues()
{
	m_GeneratorPropertiePage.m_doScreenBlanking = m_GDIGenePropertiesPage.m_doScreenBlanking;
	CGenerator::GetPropertiesSheetValues();

	if( m_displayWindow.m_rectSizePercent != m_GDIGenePropertiesPage.m_rectSizePercent )
	{
		m_displayWindow.m_rectSizePercent=m_GDIGenePropertiesPage.m_rectSizePercent;
		GetConfig()->WriteProfileInt("GDIGenerator","SizePercent",m_displayWindow.m_rectSizePercent);
		SetModifiedFlag(TRUE);
	}

	if( m_displayWindow.m_bgStimPercent != m_GDIGenePropertiesPage.m_bgStimPercent )
	{
		m_displayWindow.m_bgStimPercent=m_GDIGenePropertiesPage.m_bgStimPercent;
		GetConfig()->WriteProfileInt("GDIGenerator","bgStimPercent",m_displayWindow.m_bgStimPercent);
		SetModifiedFlag(TRUE);
	}

	if( m_displayWindow.m_Intensity != m_GDIGenePropertiesPage.m_Intensity )
	{
		m_displayWindow.m_Intensity=m_GDIGenePropertiesPage.m_Intensity;
		GetConfig()->WriteProfileInt("GDIGenerator","Intensity",m_displayWindow.m_Intensity);
		SetModifiedFlag(TRUE);
	}

	if( m_displayWindow.m_offsetx != m_GDIGenePropertiesPage.m_offsetx )
	{
		m_displayWindow.m_offsetx=m_GDIGenePropertiesPage.m_offsetx;
		GetConfig()->WriteProfileInt("GDIGenerator","XOffset",m_displayWindow.m_offsetx);
		SetModifiedFlag(TRUE);
	}

	if( m_displayWindow.m_offsety != m_GDIGenePropertiesPage.m_offsety )
	{
		m_displayWindow.m_offsety=m_GDIGenePropertiesPage.m_offsety;
		GetConfig()->WriteProfileInt("GDIGenerator","YOffset",m_displayWindow.m_offsety);
		SetModifiedFlag(TRUE);
	}

	if( m_activeMonitorNum!=m_GDIGenePropertiesPage.m_activeMonitorNum )
	{
		m_activeMonitorNum=m_GDIGenePropertiesPage.m_activeMonitorNum;
		SetModifiedFlag(TRUE);
	}

	if( m_nDisplayMode!=m_GDIGenePropertiesPage.m_nDisplayMode )
	{
		m_nDisplayMode=m_GDIGenePropertiesPage.m_nDisplayMode;
		GetConfig()->WriteProfileInt("GDIGenerator","DisplayMode",m_nDisplayMode);
		SetModifiedFlag(TRUE);
	}

	if ( m_b16_235!=m_GDIGenePropertiesPage.m_b16_235 )
	{
		m_b16_235=m_GDIGenePropertiesPage.m_b16_235;
		GetConfig()->WriteProfileInt("GDIGenerator","RGB_16_235",m_b16_235);
		SetModifiedFlag(TRUE);
	}

	if ( m_busePic!=m_GDIGenePropertiesPage.m_busePic )
	{
		m_busePic=m_GDIGenePropertiesPage.m_busePic;
		GetConfig()->WriteProfileInt("GDIGenerator","USEPIC",m_busePic);
		SetModifiedFlag(TRUE);
	}

	if ( m_bLinear!=m_GDIGenePropertiesPage.m_bLinear )
	{
		m_bLinear=m_GDIGenePropertiesPage.m_bLinear;
		GetConfig()->WriteProfileInt("GDIGenerator","LOADLINEAR",m_bLinear);
		SetModifiedFlag(TRUE);
	}

	if ( m_bHdr10!=m_GDIGenePropertiesPage.m_bHdr10 )
	{
		m_bHdr10=m_GDIGenePropertiesPage.m_bHdr10;
		GetConfig()->WriteProfileInt("GDIGenerator","EnableHDR10",m_bHdr10);
		SetModifiedFlag(TRUE);
	}

	if ( m_bdispTrip!=m_GDIGenePropertiesPage.m_bdispTrip )
	{
		m_bdispTrip=m_GDIGenePropertiesPage.m_bdispTrip;
		GetConfig()->WriteProfileInt("GDIGenerator","DISPLAYTRIPLETS",m_bdispTrip);
		SetModifiedFlag(TRUE);
	}

	if ( m_brPi_user!=m_GDIGenePropertiesPage.m_brPi_user )
	{
		m_brPi_user=m_GDIGenePropertiesPage.m_brPi_user;
		GetConfig()->WriteProfileInt("GDIGenerator","DISPLAYRPIUSER",m_brPi_user);
		SetModifiedFlag(TRUE);
	}

	if ( m_b10bitPGen!=m_GDIGenePropertiesPage.m_b10bitPGen )
	{
		m_b10bitPGen=m_GDIGenePropertiesPage.m_b10bitPGen;
		GetConfig()->WriteProfileInt("GDIGenerator","TenBitPGen",m_b10bitPGen);
		SetModifiedFlag(TRUE);
	}

	if ( m_b10bitMadvr!=m_GDIGenePropertiesPage.m_b10bitMadvr )
	{
		m_b10bitMadvr=m_GDIGenePropertiesPage.m_b10bitMadvr;
		GetConfig()->WriteProfileInt("GDIGenerator","TenBitMadvr",m_b10bitMadvr);
		SetModifiedFlag(TRUE);
	}

    if ( m_madVR_3d!=m_GDIGenePropertiesPage.m_madVR_3d )
	{
		m_madVR_3d=m_GDIGenePropertiesPage.m_madVR_3d;
		GetConfig()->WriteProfileInt("GDIGenerator","MADVR3D",m_madVR_3d);
		SetModifiedFlag(TRUE);
	}

    if ( m_madVR_vLUT!=m_GDIGenePropertiesPage.m_madVR_vLUT )
	{
		m_madVR_vLUT=m_GDIGenePropertiesPage.m_madVR_vLUT;
		GetConfig()->WriteProfileInt("GDIGenerator","MADVRvLUT",m_madVR_vLUT);
		SetModifiedFlag(TRUE);
	}

    if ( m_madVR_HDR!=m_GDIGenePropertiesPage.m_madVR_HDR )
	{
		m_madVR_HDR=m_GDIGenePropertiesPage.m_madVR_HDR;
		GetConfig()->WriteProfileInt("GDIGenerator","MADVRHDR",m_madVR_HDR);
		SetModifiedFlag(TRUE);
	}

	if ( m_madVR_OSD!=m_GDIGenePropertiesPage.m_madVR_OSD )
	{
		m_madVR_OSD=m_GDIGenePropertiesPage.m_madVR_OSD;
		GetConfig()->WriteProfileInt("GDIGenerator","MADVROSD",m_madVR_OSD);
		SetModifiedFlag(TRUE);
	}

	// DisplayMode / TenBitPGen may have changed above; refresh the cached
	// 10-bit-levels flag so charts/measure pick it up without per-call INI reads.
	GetConfig()->RefreshUse10bitLevels();
}

BOOL CGDIGenerator::Init(UINT nbMeasure, bool isSpecial)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
//	GetColorApp()->InMeasureMessageBox( "    ** GDI Generator Init **", "Error", MB_ICONINFORMATION);
	BOOL	bOk, bOnOtherMonitor;
	GetMonitorList();
	m_nDisplayMode =  		GetConfig()->GetProfileInt("GDIGenerator","DisplayMode", DISPLAY_DEFAULT_MODE);
	if (!m_bConnect && m_bLinear) //linear gamma tables
	{
		char arg[255];
		CString str = GetConfig () -> m_ApplicationPath;
		CString str1 = GetConfig () -> m_ApplicationPath;
		str += "\\tools\\dispwin.exe";
		str1 += "\\tools\\current.cal";
		_snprintf(arg, sizeof(arg), " -d%d -s %s", m_activeMonitorNum+1, (LPCTSTR)str1);
		arg[sizeof(arg)-1] = 0;
		ShellExecute(NULL, "open", str, arg, NULL, SW_HIDE);
		Sleep(100);
		sprintf(arg," -d%d -c", m_activeMonitorNum+1);
		ShellExecute(NULL, "open", str, arg, NULL, SW_HIDE);
		m_bConnect = TRUE;
	}

	m_displayWindow.SetDisplayMode(m_nDisplayMode);
	m_displayWindow.SetRGBScale(m_b16_235);
	m_displayWindow.MoveToMonitor(m_hMonitor[m_activeMonitorNum]);

	if (m_nDisplayMode == DISPLAY_GDI || m_nDisplayMode == DISPLAY_OVERLAY || m_nDisplayMode == DISPLAY_GDI_nBG ||
		m_nDisplayMode == DISPLAY_GDI_Hide || m_nDisplayMode == DISPLAY_VMR9 || isSpecial)
	{
		if (!m_HdrInterface)
		{
			OutputDebugString("Create HdrInterface\n");
			m_HdrInterface = GetNewHdrInterface(m_displayWindow.hWnd, m_hMonitor[m_activeMonitorNum]);
		}
		else
		{
			OutputDebugString("Set HdrInterface's hMonitor and hWnd\n");
			m_HdrInterface->SetWindowMonitor(m_displayWindow.hWnd, m_hMonitor[m_activeMonitorNum]);
		}
		if (m_HdrInterface)
		{
			OutputDebugString("HdrInterface exists\n");
			OutputDebugString(m_bHdr10 ? "HDR10 enabled\n":"HDR10 disabled\n");
			LIBHDR_HDR_METADATA_HDR10 metaData = {0};
			if (m_bHdr10)
			{
				// Dump values to debug.
				char buf[1024];
				OutputDebugString("HDR10 Metadata to be used:\n");
				sprintf_s(buf, "Red:   X = %.4f, Y = %.4f\n", GetConfig()->m_manualRedx, GetConfig()->m_manualRedy);
				OutputDebugString(buf);
				sprintf_s(buf, "Green: X = %.4f, Y = %.4f\n", GetConfig()->m_manualGreenx, GetConfig()->m_manualGreeny);
				OutputDebugString(buf);
				sprintf_s(buf, "Blue:  X = %.4f, Y = %.4f\n", GetConfig()->m_manualBluex, GetConfig()->m_manualBluey);
				OutputDebugString(buf);
				sprintf_s(buf, "White: X = %.4f, Y = %.4f\n", GetConfig()->m_manualWhitex, GetConfig()->m_manualWhitey);
				OutputDebugString(buf);
				sprintf_s(buf, "Master Max = %.2f, Master Min = %.4f\n", GetConfig()->m_MasterMaxL, GetConfig()->m_MasterMinL);
				OutputDebugString(buf);
				sprintf_s(buf, "Content Max = %.2f, Frame Avg. Max = %.2f\n", GetConfig()->m_ContentMaxL, GetConfig()->m_FrameAvgMaxL);
				OutputDebugString(buf);

				// Default to DCI/P3 primaries
				metaData.RedPrimary[0] = UINT16(GetConfig()->m_manualRedx * 50000.0);
				metaData.RedPrimary[1] = UINT16(GetConfig()->m_manualRedy * 50000.0);
				metaData.GreenPrimary[0] = UINT16(GetConfig()->m_manualGreenx * 50000.0);
				metaData.GreenPrimary[1] = UINT16(GetConfig()->m_manualGreeny * 50000.0);
				metaData.BluePrimary[0] = UINT16(GetConfig()->m_manualBluex * 50000.0);
				metaData.BluePrimary[1] = UINT16(GetConfig()->m_manualBluey * 50000.0);
				metaData.WhitePoint[0] = UINT16(GetConfig()->m_manualWhitex * 50000.0);
				metaData.WhitePoint[1] = UINT16(GetConfig()->m_manualWhitey * 50000.0);
				// Default luminosity levels.
				metaData.MaxMasteringLuminance = UINT(GetConfig()->m_MasterMaxL * 10000.0);
				metaData.MinMasteringLuminance = UINT(GetConfig()->m_MasterMinL * 10000.0);
				metaData.MaxContentLightLevel = USHORT(GetConfig()->m_ContentMaxL);
				metaData.MaxFrameAverageLightLevel = USHORT(GetConfig()->m_FrameAvgMaxL);
			}
			HDR_STATUS hdrStat = m_HdrInterface->SetHDR10Mode(m_bHdr10, metaData);
			if (SUCCEEDED(hdrStat))
				OutputDebugString("HDR mode switch successful\n");
			else
			{
				char buffer[1024];
				sprintf_s(buffer, "HDR mode switch failed, error number %d\n", (int)hdrStat);
				OutputDebugString(buffer);
			}
		}
		else
			OutputDebugString("HdrInterface doesn't exist\n");
	}

	if (m_nDisplayMode == DISPLAY_GDI || m_nDisplayMode == DISPLAY_GDI_nBG || isSpecial )
		m_displayWindow.ShowWindow(SW_SHOWMAXIMIZED);
	if (m_nDisplayMode == DISPLAY_GDI_Hide && !isSpecial) //to use test colour window instead
		m_displayWindow.ShowWindow(SW_HIDE);
	
	bOnOtherMonitor = IsOnOtherMonitor ();

	BOOL bExternalSurface = ( m_nDisplayMode == DISPLAY_rPI || m_nDisplayMode == DISPLAY_ccast );

	if ( ! bOnOtherMonitor && ! bExternalSurface )
	{
		// Deactivate blanking when generator window is on the same monitor
		m_bBlankingCanceled = m_doScreenBlanking;
		m_doScreenBlanking = FALSE;
	}
	
	bOk = CGenerator::Init (nbMeasure );
	m_displayWindow.m_rPiSock = sock;

	if ( ! bOnOtherMonitor )
	{
		GetColorApp() -> SetPatternWindow ( & m_displayWindow );
		GetColorApp() -> EndMeasureCursor ();
	}
	else
	{
		GetColorApp() -> RestoreMeasureCursor ();
	}
	m_bisInited = TRUE;

	return bOk;
}

// Sleep WaitAfterDisplayPattern ms (default 80) while dispatching messages so the
// pattern is really on screen before the sensor reads. Used only by the network /
// out-of-process outputs (madVR, Chromecast, rPI), whose send + remote render the
// Patch delay setting does not cover; HCFR's own window relies on the setting alone. Escape is held back and
// re-posted afterwards so the measurement loop can still see it and cancel.
static void PumpedPatternSettle()
{
	MSG		Msg;
	HWND	hEscapeWnd = NULL;
	DWORD	dwWait = GetConfig () -> GetProfileInt ( "Debug", "WaitAfterDisplayPattern", 80 );
	DWORD	dwStart = GetTickCount();
	DWORD	dwNow = dwStart;

	// Wait until dwWait time is expired, but ensures all posted messages are treated even if wait time is zero
	while((dwNow - dwStart) < dwWait)
	{
		while(PeekMessage(&Msg, NULL, NULL, NULL, PM_REMOVE))
		{
			if ( ( Msg.message == WM_KEYDOWN || Msg.message == WM_KEYUP ) && Msg.wParam == VK_ESCAPE )
			{
				// Do not treat this message, store it for later use
				hEscapeWnd = Msg.hwnd;
			}
			else
			{
				TranslateMessage ( & Msg );
				DispatchMessage ( & Msg );
			}
			Sleep(0);
		}
		dwNow = GetTickCount();
	}
	if ( hEscapeWnd )
	{
		// Escape key detected and stored during above loop: put it again in message loop to allow detection
		::PostMessage ( hEscapeWnd, WM_KEYDOWN, VK_ESCAPE, NULL );
		::PostMessage ( hEscapeWnd, WM_KEYUP, VK_ESCAPE, NULL );
	}
}

BOOL CGDIGenerator::DisplayRGBColormadVR( const ColorRGBDisplay& clr, bool first, UINT nPattern )
{
	//init done in generator.cpp 
      int blackLevel, whiteLevel;
      double r, g, b;
      int rT,gT,bT;
      madVR_GetBlackAndWhiteLevel ( &blackLevel, &whiteLevel);
      // if madvr is sending video levels then no dithering and targets are fine, if madvr is sending full (or custom) range then you should dither
      // and again targets will be fine.
      r = (clr[0] / 100. );
      g = (clr[1] / 100. );
      b = (clr[2] / 100. );
	  //What rounded int level will be sent by madVR if dithering is turned off 
      rT = (int) (r * (whiteLevel - blackLevel) + blackLevel + 0.5);
      gT = (int) (g * (whiteLevel - blackLevel) + blackLevel + 0.5);
      bT = (int) (b * (whiteLevel - blackLevel) + blackLevel + 0.5);
      char aBuf[128];
	  madVR_SetDisableOsdButton(!m_madVR_OSD);
	  madVR_SetHdrButton(m_madVR_HDR);
	  if (m_madVR_HDR)
		  madVR_SetHdrMetadata(GetConfig()->m_manualRedx, GetConfig()->m_manualRedy, GetConfig()->m_manualGreenx, GetConfig()->m_manualGreeny, GetConfig()->m_manualBluex, GetConfig()->m_manualBluey, GetConfig()->m_manualWhitex, GetConfig()->m_manualWhitey, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_ContentMaxL, GetConfig()->m_FrameAvgMaxL);
	  CGDIGenerator Cgen;
	  double bgstim = Cgen.m_bgStimPercent / 100.;
	  madVR_SetPatternConfig(Cgen.m_rectSizePercent, int (bgstim * 100), -1, 20);
	  if (first)
	  {
    	  sprintf(aBuf,"%s","Display settling, please wait...");
	      const CString s(aBuf);
	      madVR_SetOsdText(CT2CW(s));
	      if (!madVR_ShowRGB(.75, .75, .75))
		  {
			MessageBox(0, "Test pattern failure.", "Error", MB_ICONERROR);
			return false;
		  }
		  for (int i=0;i<=24;i++)
		  {
			  madVR_ShowRGB(double(i) * 10.0 / 255.0,double(i) * 10.0 / 255.0,double(i) * 10.0 / 255.0);
			  Sleep(33);
		  }
	  }
      if (m_madVR_3d)
    	  sprintf(aBuf,"HCFR is measuring display, pleaset wait...%d:%d:%d[3dlut disabled]",rT,gT,bT);
      else
    	  sprintf(aBuf,"HCFR is measuring display, please wait...%d:%d:%d",rT,gT,bT);
      const CString s2(aBuf);
	  madVR_SetOsdText(CT2CW(s2));

	m_nPat++;
	if ( (m_nPat % GetConfig()->m_ablFreq == 0) && GetConfig()->m_bABL )
	{
		double lvl = GetConfig()->m_ablLevel / 100.0;	// madVR takes 0..1, as the patches below
		//sleep prevention every 40 patterns for longer sequences
		madVR_SetPatternConfig(100, 0, -1, 0);
		if (!madVR_ShowRGB(lvl, lvl, lvl))
		{
			MessageBox(0, "Test pattern failure.", "Error", MB_ICONERROR);
			return false;
		}	 
//		madVR_ShowRGB(.4, .4 , .4);
		Sleep(GetConfig()->m_ablDuration);
		madVR_SetPatternConfig(Cgen.m_rectSizePercent, int (bgstim * 100), -1, 20);
	}

	if (!madVR_ShowRGB(r, g, b))
      {
        MessageBox(0, "Test pattern failure.", "Error", MB_ICONERROR);
		return false;
      } 

	{
		// Wire-setup record (WireSetup.h): madVR reported the pattern shown. HCFR
		// hands it a 0..1 fraction and madVR maps and dithers it, so the bits,
		// HCFR's encoding and the codes are unknown. madVR's own levels are not
		// recorded: madVR_GetBlackAndWhiteLevel's fallback test compares the two
		// pointers, not the levels, so a value it returns is not a report.
		CColorWireSetup wire;
		wire.generatorId = WIRE_GENERATOR_GDI;
		wire.outputMode = DISPLAY_madVR;
		const double stim[3] = { clr[0], clr[1], clr[2] };
		WireDisplayRecord::Record ( stim, wire );
	}

	PumpedPatternSettle();

return TRUE;
}

BOOL CGDIGenerator::DisplayRGBCCast( const ColorRGBDisplay& clr, bool first, UINT nPattern )
{
	//init done in generator.cpp 
    double r, g, b;
	CGDIGenerator Cgen;
	dispwin *ccwin=Cgen.ccwin;
	double bgstim = Cgen.m_bgStimPercent / 100.;
	//Chromecast needs full range RGB
    r = ((clr[0]) / 100. );
	g = ((clr[1]) / 100. );
    b = ((clr[2]) / 100. );

	double R1=0.,G1=0.,B1=0.;
	//subtract window area for APL
	if (Cgen.m_rectSizePercent < 100)
	{
		R1 = max(0,(bgstim - r*Cgen.m_rectSizePercent/100.))/(1-Cgen.m_rectSizePercent/100. );
		G1 = max(0,(bgstim - g*Cgen.m_rectSizePercent/100.))/(1-Cgen.m_rectSizePercent/100. );
		B1 = max(0,(bgstim - b*Cgen.m_rectSizePercent/100.))/(1-Cgen.m_rectSizePercent/100. );
		R1 = min(R1, 1);
		G1 = min(G1, 1);
		B1 = min(B1, 1);
	}

	if (ccwin->height == 0) 
	{
		MessageBox(0, "Test pattern failure.", "Error", MB_ICONERROR);
		return false;
	} 

	if (ccwin->set_bg(ccwin,(R1+G1+B1)/3.) != 0)
	{
		MessageBox(0, "CCast Test pattern failure.", "set_bg", MB_ICONERROR);
		return false;
	} 

	if (first)
	{
		  if (ccwin->set_color(ccwin,0.75,0.75,0.75) != 0)
		  {
	        MessageBox(0, "CCast Test pattern failure.", "set_bg", MB_ICONERROR);
			return false;
		  }
		  for (int i=0;i<=24;i++)
		  {
			  ccwin->set_color(ccwin,double(i) * 10.0 /  255.0,double(i) * 10.0 / 255.0,double(i) * 10.0 / 255.0);
			  Sleep(50);
		  }
	}
	
	m_nPat++;
	if ( (m_nPat % GetConfig()->m_ablFreq == 0) && GetConfig()->m_bABL)
	{
		double lvl = GetConfig()->m_ablLevel / 100.0;	// Chromecast takes 0..1, as the patches below
		//sleep prevention
		ccwin->set_bg(ccwin,0);
		if (ccwin->set_color(ccwin, lvl, lvl, lvl) != 0 )
		{
	        MessageBox(0, "CCast Test pattern failure.", "set_color", MB_ICONERROR);
			return false;
		}
		Sleep(GetConfig()->m_ablDuration);

		ccwin->set_bg(ccwin,bgstim);
	}

		if (ccwin->set_color(ccwin,r,g,b) != 0 )
		{
	        MessageBox(0, "CCast Test pattern failure.", "set_color", MB_ICONERROR);
			return false;
		} 

	{
		// Wire-setup record (WireSetup.h): set_color succeeded. HCFR hands the
		// Chromecast a 0..1 fraction and the cast library quantizes it, so the
		// bits, HCFR's encoding and the codes are unknown.
		CColorWireSetup wire;
		wire.generatorId = WIRE_GENERATOR_GDI;
		wire.outputMode = DISPLAY_ccast;
		const double stim[3] = { clr[0], clr[1], clr[2] };
		WireDisplayRecord::Record ( stim, wire );
	}
	  
	PumpedPatternSettle();

return TRUE;
}

BOOL CGDIGenerator::DisplayRGBColorrPI( const ColorRGBDisplay& clr, bool first, UINT nPattern )
{
	//init done in generator.cpp 
	int r=0, g=0, b=0;
	char CPat[256];
	CGDIGenerator Cgen;
	double bgstim = Cgen.m_bgStimPercent / 100.;
	double R1=0.,G1=0.,B1=0.;
	//subtract window area for APL
	if (Cgen.m_rectSizePercent < 100)
	{
		R1 = max(0,(bgstim*255 - clr[0]*Cgen.m_rectSizePercent/100.))/(1-Cgen.m_rectSizePercent/100. );
		G1 = max(0,(bgstim*255 - clr[1]*Cgen.m_rectSizePercent/100.))/(1-Cgen.m_rectSizePercent/100. );
		B1 = max(0,(bgstim*255 - clr[2]*Cgen.m_rectSizePercent/100.))/(1-Cgen.m_rectSizePercent/100. );
		R1 = min(R1, 255);
		G1 = min(G1, 255);
		B1 = min(B1, 255);
	}

		int bits = Cgen.m_b10bitPGen ? 10 : 8;
	r = PiPercentToCode ( clr[0], !!m_b16_235, bits );
	g = PiPercentToCode ( clr[1], !!m_b16_235, bits );
	b = PiPercentToCode ( clr[2], !!m_b16_235, bits );
	int bgR = PiBackground8ToCode ( R1, !!m_b16_235, bits );
	int bgG = PiBackground8ToCode ( G1, !!m_b16_235, bits );
	int bgB = PiBackground8ToCode ( B1, !!m_b16_235, bits );

	// Under Dolby Vision the PGenerator's signal declares video levels, and on a display that
	// follows it code 0 is below black (a full red field on the rig).
	// - 16 - 235: a patch's codes are raised to legal black (PGenBlackCode). A patch reaches
	//   this only below 0%, or when DV was switched on after Init; such a patch is not the
	//   stimulus it was asked for, so no wire record is left for it below: its readings carry
	//   no realDrive (WireSetup.h).
	// - 0 - 255: chosen for a display that reads Dolby Vision in full range (a note says so
	//   once a session, CGenerator::PGenDoviFullRangeNote), so a measurement patch goes out
	//   with its own codes: 0 stays 0, 255 stays 255.
	// The surround (APL background) is HCFR's own, not the measured stimulus: under DV it stays
	// at legal black or above in both ranges (PGenProtocol::LegalBlackCode).
	bool patchRaised = false;
	{
		const int bk = CGenerator::PGenBlackCode(bits);   // 0 outside DV: no-op
		const int lo = m_b16_235 ? bk : 0;                // 0 - 255: the patch's own codes
		if (r < lo) r = lo, patchRaised = true;
		if (g < lo) g = lo, patchRaised = true;
		if (b < lo) b = lo, patchRaised = true;
		if (bgR < bk) bgR = bk;
		if (bgG < bk) bgG = bk;
		if (bgB < bk) bgB = bk;
	}

	m_nPat++;

	int x2 = Cgen.m_offsetx;
	int y2 = Cgen.m_offsety;
	if (x2 > 0)
		x2 = min(x2, rPi_xWidth / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_xWidth / 2. );
	else
		x2 = max(x2, -1*(rPi_xWidth / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_xWidth / 2.) );
	if (y2 > 0)
		y2 = min(y2, rPi_yHeight / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_yHeight / 2.);
	else
		y2 = max(y2, -1*(rPi_yHeight / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_yHeight / 2.) );

	if ( (m_nPat % GetConfig()->m_ablFreq == 0) && GetConfig()->m_bABL)
	{
				int abl;
		if (bits == 10)
			abl = PiPercentToCode ( GetConfig()->m_ablLevel, !!m_b16_235, 10 );
		else
			abl = ColorRGBDisplay::ConvertPercentToCode ( GetConfig()->m_ablLevel, !!m_b16_235, 8 );
		// HCFR's own black: legal black under DV in both ranges (PGenProtocol::LegalBlackCode)
		const int ablBg = CGenerator::PGenBlackCode(bits);
		if (abl < ablBg) abl = ablBg;
		sprintf_s(CPat,"RGB=%s;%d,%d;100;%d,%d,%d;%d,%d,%d;-1,-1", bits == 10 ? "RECTANGLE10bit" : "RECTANGLE", (int)(pow((double)(Cgen.m_rectSizePercent)/100.0,0.5) * rPi_xWidth),(int)(pow((double)(Cgen.m_rectSizePercent)/100.0,0.5) * rPi_yHeight),abl,abl,abl,ablBg,ablBg,ablBg);
		if (sock && CGenerator::_RB8PG_send && CPat[0])
			CGenerator::_RB8PG_send(sock,CPat);
		else
			GetColorApp()->InMeasureMessageBox( "Error communicating with rPI", "Error", MB_ICONINFORMATION);

		Sleep(GetConfig()->m_ablDuration);
	}

				// 10-bit mode always sends the direct RECTANGLE10bit command: the
		// user/triplet template paths stay 8-bit until daemon template
		// support for 10-bit values is confirmed on hardware.
		if (m_brPi_user && bits != 10) //user background
			sprintf_s(CPat, "TESTTEMPLATEDISK:PatternDynamic:%d,%d,%d",r,g,b);
		else if (!m_bdispTrip || bits == 10)
			sprintf_s(CPat,"RGB=%s;%d,%d;100;%d,%d,%d;%d,%d,%d;-1,-1,%d,%d", bits == 10 ? "RECTANGLE10bit" : "RECTANGLE", (int)(pow((double)(Cgen.m_rectSizePercent)/100.0,0.5) * rPi_xWidth),(int)(pow((double)(Cgen.m_rectSizePercent)/100.0,0.5) * rPi_yHeight),r,g,b,bgR,bgG,bgB,x2,y2);
		else
			sprintf_s(CPat, "TESTTEMPLATERAMDISK:HCFR:%d,%d,%d;%d,%d,%d",r,g,b,bgR,bgG,bgB);

	CString debug=_T(CPat);

		if (sock && CGenerator::_RB8PG_send && CPat[0])
		{
			CGenerator::_RB8PG_send(sock,CPat);
			// Wire-setup record (WireSetup.h): the codes HCFR computed and handed
			// to the PGenerator library in this command. HCFR does not read the
			// device's reply, so what was handed over is the fact recorded. The
			// device's own output range is not queried per patch: unknown.
			CColorWireSetup wire;
			wire.wireBits = bits;
			wire.encodingRange = m_b16_235 ? WIRE_RANGE_LIMITED : WIRE_RANGE_FULL;
			wire.generatorId = WIRE_GENERATOR_GDI;
			wire.outputMode = DISPLAY_rPI;
			wire.wireCode[0] = r;
			wire.wireCode[1] = g;
			wire.wireCode[2] = b;
			const double stim[3] = { clr[0], clr[1], clr[2] };
			if ( ! patchRaised )
				WireDisplayRecord::Record ( stim, wire );
		}
		else
			GetColorApp()->InMeasureMessageBox( "Error communicating with rPI", "Error", MB_ICONINFORMATION);

	PumpedPatternSettle();

return TRUE;

}

BOOL CGDIGenerator::DisplayRGBColor( const ColorRGBDisplay& clr , MeasureType nPatternType , UINT nPatternInfo , BOOL bChangePattern, BOOL bSilentMode)
{
	PerfDisplayScope _perfDisp;   // times this patch's display (all return paths); see MeasurePerf.h
	// Whatever the record said, this call changes the screen; each output below
	// records again only once it has put its patch on the wire (WireSetup.h).
	WireDisplayRecord::Invalidate();
	ColorRGBDisplay p_clr;
	BOOL do_Intensity=false;
	if ( nPatternType == MT_PRIMARY || nPatternType == MT_SECONDARY || nPatternType == MT_SAT_RED || nPatternType == MT_SAT_GREEN || nPatternType == MT_SAT_BLUE || nPatternType == MT_SAT_YELLOW || nPatternType == MT_SAT_CYAN || nPatternType == MT_SAT_MAGENTA || nPatternType == MT_ACTUAL)
		do_Intensity = true;
	// Intensity is SDR-only (Measure.cpp's note: the dimming cancels only in a
	// measured-white ratio, and PQ/HLG targets are absolute). The settings page
	// forces it to 100 only when OK'd in PQ, so a value set in SDR survives a
	// switch to HDR -- ignore it here, where every sweep goes through.
	if ( GetConfig()->m_GammaOffsetType == 5 || GetConfig()->m_GammaOffsetType == 7 )
		do_Intensity = false;

	p_clr[0] = clr[0] * m_displayWindow.m_Intensity / 100;
	p_clr[1] = clr[1] * m_displayWindow.m_Intensity / 100;
	p_clr[2] = clr[2] * m_displayWindow.m_Intensity / 100;

	//see if we need to reconnect generator
	if (!this->m_bisInited)
		Init();

	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_GDI_Hide && nPatternType != MT_SPECIAL && nPatternType != MT_CONTRAST)
	{
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.ShowWindow(SW_SHOW);
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> EnableWindow (TRUE);
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetForegroundWindow();
//static pattern
		m_nPat++;
		if ((m_nPat % GetConfig()->m_ablFreq == 0)  && GetConfig()->m_bABL)
		{
			WINDOWPLACEMENT wp;
			CRect rect;
			::GetWindowRect ( ::GetDesktopWindow (), & rect );
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.GetWindowPlacement(&wp);			
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetWindowPos(&CWnd::wndTop,0,0,rect.Width(),rect.Height(),SWP_SHOWWINDOW);

			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) ->m_wndTestColorWnd.SetTestColor ( ColorRGBDisplay ( (double) GetConfig()->m_ablLevel ), m_b16_235 );
			
			Sleep(GetConfig()->m_ablDuration);
			( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetWindowPlacement(&wp);			
		}
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetForegroundWindow();
		// Paint the new patch here, not just the picker's current color: sweeps that
		// never call UpdateTstWnd (display profile, drift anchors) would otherwise
		// measure whatever was left in the window. SetTestColor shows the patch's
		// nearest code in this generator's range (one rounding, as the reference
		// snaps) and keeps the exact color for the continuous loop to send back.
		// CTargetWnd::Refresh does not repaint the window during a sweep (see
		// PaintsTestColorWnd), so this paint is what the sensor reads.
		( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) -> m_wndTestColorWnd.SetTestColor ( clr, m_b16_235 );
		{
			// Wire-setup record (WireSetup.h): the window paints each channel's
			// nearest 8-bit code in this generator's range (CTestColorWnd::
			// SetTestColor, OnPaint), and checks every later repaint against these
			// codes. Intensity is not applied on this path.
			CColorWireSetup wire;
			wire.wireBits = 8;
			wire.encodingRange = m_b16_235 ? WIRE_RANGE_LIMITED : WIRE_RANGE_FULL;
			wire.generatorId = WIRE_GENERATOR_GDI;
			wire.outputMode = DISPLAY_GDI_Hide;
			for ( int c = 0; c < 3; c ++ )
				wire.wireCode[c] = ColorRGBDisplay::TestWindowShownCode ( ColorRGBDisplay::TestWindowPickerCode ( clr[c], !!m_b16_235 ), !!m_b16_235 );
			const double stim[3] = { clr[0], clr[1], clr[2] };
			WireDisplayRecord::Record ( stim, wire );
		}
		// No generator settle for HCFR's own window: the Patch delay setting alone
		// covers the display chain (compositing, GPU, HDMI, TV), as it did in 4.1.
	} else
	{
		if ( m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_madVR)
			DisplayRGBColormadVR (do_Intensity?p_clr:clr, GetConfig()->m_isSettling, nPatternInfo);
		else if ( m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_ccast)
			DisplayRGBCCast (do_Intensity?p_clr:clr, GetConfig()->m_isSettling, nPatternInfo );
		else if ( m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_rPI)
			DisplayRGBColorrPI (do_Intensity?p_clr:clr, GetConfig()->m_isSettling, nPatternInfo );
		else
			// No generator settle for HCFR's own window (bDisableWaiting = TRUE): the
			// Patch delay setting alone covers the display chain, as it did in 4.1. Only
			// the madVR/Chromecast/rPI outputs above add the [Debug]WaitAfterDisplayPattern
			// allowance (80ms) for their send + remote render, also as in 4.1. (Previously
			// nPatternInfo was passed as bDisableWaiting, so whether the 80ms ran here
			// depended on the sweep and patch index.)
		{
			const ColorRGBDisplay & sent = do_Intensity ? p_clr : clr;
			m_displayWindow.DisplayRGBColor(sent, TRUE);
			// Wire-setup record (WireSetup.h) of what the window painted: the
			// COLORREF DisplayRGBColorInternal kept in m_Color, in the mode it
			// painted in (a failed overlay falls back to GDI). A GDI paint is an
			// 8-bit RGB code; an overlay is YUY2, so its codes are unknown. Any
			// other mode is not recorded. The stimulus recorded is the one painted:
			// a patch Intensity dimmed is not the stimulus the caller measures.
			UINT nPainted = m_displayWindow.m_nDisplayMode;
			if ( nPainted == DISPLAY_GDI || nPainted == DISPLAY_GDI_nBG || nPainted == DISPLAY_OVERLAY )
			{
				CColorWireSetup wire;
				wire.encodingRange = m_displayWindow.m_b16_235 ? WIRE_RANGE_LIMITED : WIRE_RANGE_FULL;
				wire.generatorId = WIRE_GENERATOR_GDI;
				wire.outputMode = (int) nPainted;
				if ( nPainted != DISPLAY_OVERLAY )
				{
					wire.wireBits = 8;
					wire.wireCode[0] = GetRValue ( m_displayWindow.m_Color );
					wire.wireCode[1] = GetGValue ( m_displayWindow.m_Color );
					wire.wireCode[2] = GetBValue ( m_displayWindow.m_Color );
				}
				const double stim[3] = { sent[0], sent[1], sent[2] };
				WireDisplayRecord::Record ( stim, wire );
			}
		}
	}

	// Intensity sends p_clr, which differs from clr even at Intensity 100 (by up
	// to an ulp), so the record above is for p_clr and a read of clr finds none.
	// Where the output computed codes, compare them: when the codes on the wire
	// are clr's own codes, the patch on the wire is exactly clr's, and the record
	// is re-keyed to clr (WireSetup.h). madVR and Chromecast carry no codes and
	// stay keyed to what they were sent.
	if ( do_Intensity )
	{
		double shown[3];
		CColorWireSetup wire;
		if ( WireDisplayRecord::Peek ( shown, &wire )
			&& shown[0] == p_clr[0] && shown[1] == p_clr[1] && shown[2] == p_clr[2] )
		{
			int codes[3] = { -1, -1, -1 };
			if ( wire.outputMode == DISPLAY_rPI && ( wire.wireBits == 8 || wire.wireBits == 10 ) )
			{
				for ( int c = 0; c < 3; c ++ )
					codes[c] = PiPercentToCode ( clr[c], !!m_b16_235, wire.wireBits );
			}
			else if ( wire.outputMode == DISPLAY_GDI || wire.outputMode == DISPLAY_GDI_nBG )
			{
				COLORREF ref = clr.GetColorRef ( m_displayWindow.m_b16_235 != FALSE );
				codes[0] = GetRValue ( ref );
				codes[1] = GetGValue ( ref );
				codes[2] = GetBValue ( ref );
			}
			const double from[3] = { p_clr[0], p_clr[1], p_clr[2] };
			const double to[3] = { clr[0], clr[1], clr[2] };
			WireDisplayRecord::RekeyToRequested ( from, to, codes );
		}
	}

	return TRUE;
}


BOOL CGDIGenerator::PaintsTestColorWnd()
{
	return m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_GDI_Hide;
}

BOOL CGDIGenerator::CanDisplayAnsiBWRects()
{
	return ((m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_madVR));
}

BOOL CGDIGenerator::CanDisplayAnimatedPatterns(BOOL isSpecialty)
{
	if (isSpecialty && m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_madVR)
		return TRUE;

	return ((m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_madVR) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_ccast) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_rPI) ? TRUE:FALSE);
}

BOOL CGDIGenerator::DisplayAnsiBWRects(BOOL bInvert)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayAnsiBWRects(bInvert);
	return TRUE;
}

BOOL CGDIGenerator::DisplayAnimatedBlack()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayAnimatedBlack();
	return TRUE;
}

BOOL CGDIGenerator::DisplayAnimatedWhite()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayAnimatedWhite();
	return TRUE;
}

BOOL CGDIGenerator::DisplayGradient()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayGradient();
	return TRUE;
}

BOOL CGDIGenerator::DisplayRG()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayRG();
	return TRUE;
}
BOOL CGDIGenerator::DisplayRB()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayRB();
	return TRUE;
}
BOOL CGDIGenerator::DisplayGB()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayGB();
	return TRUE;
}
BOOL CGDIGenerator::DisplayRGd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayRGd();
	return TRUE;
}
BOOL CGDIGenerator::DisplayRBd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayRBd();
	return TRUE;
}
BOOL CGDIGenerator::DisplayGBd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayGBd();
	return TRUE;
}

BOOL CGDIGenerator::DisplayGradient2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayGradient2();
	return TRUE;
}

BOOL CGDIGenerator::DisplayLramp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayLramp();
	return TRUE;
}

BOOL CGDIGenerator::DisplayGranger()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayGranger();
	return TRUE;
}

BOOL CGDIGenerator::Display80()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.Display80();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTV()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTV();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTV2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTV2();
	return TRUE;
}

BOOL CGDIGenerator::DisplaySpectrum()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplaySpectrum();
	return TRUE;
}

BOOL CGDIGenerator::DisplaySramp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplaySramp();
	return TRUE;
}

BOOL CGDIGenerator::DisplayVSMPTE()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayVSMPTE();
	return TRUE;
}

BOOL CGDIGenerator::DisplayEramp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayEramp();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTC0()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTC0();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTC1()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTC1();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTC2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTC2();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTC3()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTC3();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTC4()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTC4();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTC5()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTC5();
	return TRUE;
}

BOOL CGDIGenerator::DisplayBN()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayBN();
	return TRUE;
}

BOOL CGDIGenerator::DisplayDR0()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayDR0();
	return TRUE;
}

BOOL CGDIGenerator::DisplayDR1()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayDR1();
	return TRUE;
}

BOOL CGDIGenerator::DisplayDR2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayDR2();
	return TRUE;
}


BOOL CGDIGenerator::DisplayAlign()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayAlign();
	return TRUE;
}

BOOL CGDIGenerator::DisplayAlign2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayAlign2();
	return TRUE;
}

BOOL CGDIGenerator::DisplayUser1()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayUser1();
	return TRUE;
}

BOOL CGDIGenerator::DisplayUser2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayUser2();
	return TRUE;
}

BOOL CGDIGenerator::DisplayUser3()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayUser3();
	return TRUE;
}

BOOL CGDIGenerator::DisplayUser4()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayUser4();
	return TRUE;
}

BOOL CGDIGenerator::DisplayUser5()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayUser5();
	return TRUE;
}

BOOL CGDIGenerator::DisplayUser6()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayUser6();
	return TRUE;
}

BOOL CGDIGenerator::DisplaySharp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplaySharp();
	return TRUE;
}

BOOL CGDIGenerator::DisplayClipH()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayClipH();
	return TRUE;
}

BOOL CGDIGenerator::DisplayClipHO()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayClipHO();
	return TRUE;
}

BOOL CGDIGenerator::DisplayNBO()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayNBO();
	return TRUE;
}

BOOL CGDIGenerator::DisplayClipL()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayClipL();
	return TRUE;
}

BOOL CGDIGenerator::DisplayClipLO()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayClipLO();
	return TRUE;
}

BOOL CGDIGenerator::DisplayTestimg()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayTestimg();
	return TRUE;
}

BOOL CGDIGenerator::DisplayISO12233()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayISO12233();
	return TRUE;
}

BOOL CGDIGenerator::DisplayNB()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayNB();
	return TRUE;
}

BOOL CGDIGenerator::DisplayBBCHD()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayBBCHD();
	return TRUE;
}

BOOL CGDIGenerator::DisplayCROSSl()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayCROSSl();
	return TRUE;
}

BOOL CGDIGenerator::DisplayCROSSd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayCROSSd();
	return TRUE;
}

BOOL CGDIGenerator::DisplayPM5644()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayPM5644();
	return TRUE;
}

BOOL CGDIGenerator::DisplayZONE()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayZONE();
	return TRUE;
}

BOOL CGDIGenerator::DisplayDotPattern( const ColorRGBDisplay& clr , BOOL dot2, UINT nPads)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayDotPattern(clr, dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayHVLinesPattern( const ColorRGBDisplay& clr , BOOL dot2, BOOL vLines)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayHVLinesPattern(clr, dot2, vLines);
	return TRUE;
}

BOOL CGDIGenerator::DisplayColorLevelPattern( INT clrLevel , BOOL dot2, UINT nPads)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayColorLevelPattern(clrLevel, dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayGeomPattern( BOOL dot2, UINT nPads)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayGeomPattern(dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayConvPattern( BOOL dot2, UINT nPads)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayConvPattern(dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayColorPattern( BOOL dot2)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayColorPattern(dot2);
	return TRUE;
}

BOOL CGDIGenerator::DisplayPatternPicture(HMODULE hInst, UINT nIDResource, BOOL bResizePict)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayPatternPicture(hInst,nIDResource,bResizePict);
	return TRUE;
}


BOOL CGDIGenerator::Release(INT nbNext)
{
	GetColorApp() -> SetPatternWindow ( NULL );
	m_displayWindow.Hide();
	m_displayWindow.SetDisplayMode(GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE));
	m_displayWindow.m_nPat = 0;

	if (m_madVR_HDR && m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_madVR)
		  madVR_SetHdrButton(FALSE);

	BOOL bOk = CGenerator::Release(nbNext);
	m_nPat = 0;
	if ( m_bBlankingCanceled )
	{
		m_doScreenBlanking = TRUE;
		m_bBlankingCanceled = FALSE;
	}

	//restore gamma tables
	if (m_bConnect && m_bLinear)
	{
		char arg[255];
		CString str = GetConfig () -> m_ApplicationPath;
		CString str1 = GetConfig () -> m_ApplicationPath;
		str += "\\tools\\dispwin.exe";
		str1 += "\\tools\\current.cal";
		_snprintf(arg, sizeof(arg), " -d%d %s", m_activeMonitorNum+1, (LPCTSTR)str1);
		arg[sizeof(arg)-1] = 0;
		ShellExecute(NULL, "open", str, arg, NULL, SW_HIDE);
		m_bConnect = FALSE;
	}

	return bOk;
}

CString CGDIGenerator::GetActiveDisplayName() 
{ 
	return m_GDIGenePropertiesPage.m_monitorNameArray[m_activeMonitorNum];
}