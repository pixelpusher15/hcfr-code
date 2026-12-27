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
#include "../DataSetDoc.h"	// WM_BKGND_MEASURE_STOPPED
#include "../Tools/SerialCom.h"
#include "../Tools/DeviceTranscript.h"
#include <wininet.h>
#pragma comment(lib, "wininet.lib")
#include <winsock2.h>				// raw-TCP transport for the binary UART protocol
#include <ws2tcpip.h>				// InetPtonA - inet_addr is deprecated and cannot report failure
#pragma comment(lib, "ws2_32.lib")	// (stdafx defines VC_EXTRALEAN, so windows.h skips winsock.h - no conflict)
#include "../MeasurePerf.h"
#include "../libHCFR/PatternLevels.h"
#include "../libHCFR/DolbyVisionTunnel.h"	// Murideo Dolby Vision: packet, VSIF, tunnel pixels, frames (T55)

#include <string>
#include <vector>
#include <algorithm>
#include <float.h>
#include <afxmt.h>					// CCriticalSection/CSingleLock for the generator serial lock

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

// Load a UI string from the active language resource (mirrors gdigeneproppage.cpp).
static CString LS(UINT id) { CString s; if (id) s.LoadString(id); return s; }
bool CGDIGenerator_MuriDvSelectionCommitted(CString& msgOut);	// Murideo Dolby Vision: output committed (below)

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
	m_b10bitMuri = GetConfig()->GetProfileInt("GDIGenerator","Muri10bitLevels",0);
	m_dvdoComPort = GetConfig()->GetProfileString("GDIGenerator","DvdoComPort","");
	m_dvdoColorSpace = GetConfig()->GetProfileInt("GDIGenerator","DvdoColorSpace",0);
	m_dvdoOutputFormat = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputFormat",0);
	m_dvdoOutputRange  = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputRange",
		GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? 1 : 0);
	m_muriComPort = GetConfig()->GetProfileString("GDIGenerator","MuriComPort","");
	m_muriIp = GetConfig()->GetProfileString("GDIGenerator","MuriIp","");
	m_muriUseNetwork = GetConfig()->GetProfileInt("GDIGenerator","MuriUseNetwork",1);
	m_muriTcpPort = GetConfig()->GetProfileInt("GDIGenerator","MuriTcpPort",23);
	m_muriColorSpaceId = GetConfig()->GetProfileInt("GDIGenerator","MuriColorSpaceId",-1);	// -1 = unknown, see Init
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
	m_b10bitMuri = GetConfig()->GetProfileInt("GDIGenerator","Muri10bitLevels",0);
	m_dvdoComPort = GetConfig()->GetProfileString("GDIGenerator","DvdoComPort","");
	m_dvdoColorSpace = GetConfig()->GetProfileInt("GDIGenerator","DvdoColorSpace",0);
	m_dvdoOutputFormat = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputFormat",0);
	m_dvdoOutputRange  = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputRange",
		GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? 1 : 0);
	m_muriComPort = GetConfig()->GetProfileString("GDIGenerator","MuriComPort","");
	m_muriIp = GetConfig()->GetProfileString("GDIGenerator","MuriIp","");
	m_muriUseNetwork = GetConfig()->GetProfileInt("GDIGenerator","MuriUseNetwork",1);
	m_muriTcpPort = GetConfig()->GetProfileInt("GDIGenerator","MuriTcpPort",23);
	m_muriColorSpaceId = GetConfig()->GetProfileInt("GDIGenerator","MuriColorSpaceId",-1);	// -1 = unknown, see Init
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
	m_GDIGenePropertiesPage.m_b10bitMuri=m_b10bitMuri;
	m_GDIGenePropertiesPage.m_madVR_3d=m_madVR_3d;
	m_GDIGenePropertiesPage.m_madVR_vLUT=m_madVR_vLUT;
	m_GDIGenePropertiesPage.m_madVR_HDR=m_madVR_HDR;
	m_GDIGenePropertiesPage.m_madVR_OSD=m_madVR_OSD;
}

// The PGenerator address ("" = discovery), from the PGenerator settings dialog's Apply, once
// the device at it has answered there. Stored at once, as that dialog's other settings take
// effect at once. This generator's own measurement connection, opened under another address, goes
// through the generator-change teardown, black on the old device first (PGenDisconnect); the
// dialog is modal, so no measurement is running. The dialog's try of the address ends: it is
// now the stored one, which the shared connection is already open to (PGenEndTry drops that
// connection only when the target changes). Another document's generator notices the change at
// its next Init and runs the same teardown there.
void CGDIGenerator::CommitPGenAddress(const CString& addr)
{
	if (addr == CGenerator::PGenFixedAddress()) { CGenerator::PGenEndTry(); return; }
	if (sock && m_pgenSockAddr != addr)
	{
		PGenDisconnect();
		m_displayWindow.m_rPiSock = sock;
	}
	// The try first: ended after the write, the target would read as unchanged even when the
	// dialog was not trying addr, and the connection to the old address would be kept.
	CGenerator::PGenTryAddress(addr);
	GetConfig()->WriteProfileString("GDIGenerator","rPiAddress",addr);
	CGenerator::PGenEndTry();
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
	// Committed: a Murideo device in Dolby Vision that is no longer the selected output's
	// device gets back what was found on it; a device that did not take it is said once.
	{
		CString dvMsg;
		if ( ! CGDIGenerator_MuriDvSelectionCommitted(dvMsg) )
			AfxMessageBox(dvMsg, MB_ICONERROR);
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

	// SEVEN-G pattern levels: the box is the user's only once the SEVEN-G is independent of
	// its output depth; until then RefreshUse10bitLevels keeps Muri10bitLevels equal to
	// MuriBitDepth and the box only shows it (libHCFR/PatternLevels.h).
	if ( PatternLevels::SevenGLevelsIndependentOfOutput() && m_b10bitMuri!=m_GDIGenePropertiesPage.m_b10bitMuri )
	{
		m_b10bitMuri=m_GDIGenePropertiesPage.m_b10bitMuri;
		GetConfig()->WriteProfileInt("GDIGenerator","Muri10bitLevels",m_b10bitMuri);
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

// Forward declarations for the DVDO serial helpers defined further down (both in
// an anonymous namespace => internal linkage within this translation unit).
namespace
{
	// One lock serializes every DVDO/Murideo transaction: the panel's status
	// workers, the settings dialogs, and the measurement path all share the
	// s_dvdoPort/s_muriPort statics (and the s_muri* transport settings). A
	// worker orphaned by a closing property sheet then simply finishes its
	// transaction before the next user of the port proceeds - no interleaved
	// writes, no CloseHandle out from under a reader. The underlying
	// CRITICAL_SECTION is recursive, so nested internal calls are fine.
	CCriticalSection s_genSerialLock;
}
namespace { bool DvdoOpen(const CString& comPort, int outputFormat, CString* fwOut, bool sendSetup); void DvdoClose(); }
namespace { bool MuriConnect(bool useNet, const CString& ip, const CString& com, bool establish = false); void MuriDisconnect(); void MuriSetTcpPort(int port); void MuriClose(); }
namespace { bool MuriDvEngage(int runMode, CString& msgOut); bool MuriDvLeaveForNormal(CString& msgOut, CString* noteOut = NULL); bool MuriDvIsEngaged(); }
bool CGDIGenerator_MuriDvOnRelease(bool* blackNotSent);
bool CGDIGenerator_MuriDvFullRangeNote(int dvSetting, BOOL b16_235, CString& msgOut, bool onlyIfNotShown);
CString CGDIGenerator_MuriDvNoContainerText();	// the reference has no Dolby Vision container (below)
static void MuriReadDvOutputSettings(int* hdr, int* gamut);	// cat 0x6F and 0x70; defined after MuriReadDevState
static int MuriSerialReadValue(int readKeyword);
namespace { void SixGStartSweep(); }
void CGDIGenerator_MuriSetModel(int model);		// 0 = Seven-G, 1 = SIX-G - defined with the Murideo tables below
CString CGDIGenerator_MuriKey(LPCSTR muriKey);
const char* CGDIGenerator_MuriModelName();
const char* CGDIGenerator_MuriModelNameOf(int model);
static int MuriSessionColorSpace();
static bool MuriProveAtRunStart(bool useNet, const CString& ip, const CString& comPort, int& timingOut);	// SEVEN-G run-start proof (below)
static bool MuriRunStartTiming(CString& msgOut, const int* timingRead = NULL);	// the stored resolution, when the device is in another (below)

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

	BOOL bExternalSurface = ( m_nDisplayMode == DISPLAY_rPI || m_nDisplayMode == DISPLAY_ccast || m_nDisplayMode == DISPLAY_DVDO || m_nDisplayMode == DISPLAY_MURIDEO || m_nDisplayMode == DISPLAY_SIXG );

	if ( ! bOnOtherMonitor && ! bExternalSurface )
	{
		// Deactivate blanking when generator window is on the same monitor
		m_bBlankingCanceled = m_doScreenBlanking;
		m_doScreenBlanking = FALSE;
	}

	bOk = CGenerator::Init (nbMeasure );
	m_displayWindow.m_rPiSock = sock;

	// Re-load the DVDO/Murideo transport settings from config: the "... settings..." dialogs
	// write these keys directly, but the generator's copies are set only in the constructor
	// (built once per document, in CreateGenerator), so without this Init would open the
	// constructor-time port/IP and ignore anything the dialog changed this session.
	// The generator serial lock is taken HERE rather than across the whole of Init, so a status
	// query in flight (~1.5 s on the DVDO) no longer delays the start of an unrelated GDI or
	// madVR measurement - those share nothing with the serial transports. The re-read and the
	// open still happen atomically with respect to a status worker that a closing property
	// sheet may have orphaned mid-transaction, which is the ordering the lock exists for.
	if ( m_nDisplayMode == DISPLAY_DVDO || m_nDisplayMode == DISPLAY_MURIDEO || m_nDisplayMode == DISPLAY_SIXG )
	{
		CSingleLock lock ( &s_genSerialLock, TRUE );

		// The SIX-G runs on the Seven-G's transport code and keeps its own settings under
		// SixG* keys; selecting the model first makes the key reads below resolve to them.
		if ( m_nDisplayMode != DISPLAY_DVDO )
			CGDIGenerator_MuriSetModel( m_nDisplayMode == DISPLAY_SIXG ? 1 : 0 );

		m_dvdoComPort      = GetConfig()->GetProfileString("GDIGenerator","DvdoComPort","");
		m_dvdoColorSpace   = GetConfig()->GetProfileInt("GDIGenerator","DvdoColorSpace",0);
		m_dvdoOutputFormat = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputFormat",0);
		m_dvdoOutputRange  = GetConfig()->GetProfileInt("GDIGenerator","DvdoOutputRange",
			GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? 1 : 0);
		m_muriComPort      = GetConfig()->GetProfileString("GDIGenerator",CGDIGenerator_MuriKey("MuriComPort"),"");
		m_muriIp           = GetConfig()->GetProfileString("GDIGenerator",CGDIGenerator_MuriKey("MuriIp"),"");
		// The SIX-G has no network interface.
		m_muriUseNetwork   = ( m_nDisplayMode == DISPLAY_SIXG ) ? 0 : GetConfig()->GetProfileInt("GDIGenerator","MuriUseNetwork",1);
		m_muriColorSpaceId = GetConfig()->GetProfileInt("GDIGenerator",CGDIGenerator_MuriKey("MuriColorSpaceId"),-1);	// -1 = unknown
		m_muriTcpPort      = GetConfig()->GetProfileInt("GDIGenerator","MuriTcpPort",23);

		if ( m_nDisplayMode == DISPLAY_DVDO )
		{
			CString fw;
			// Just open the port for AA patches; do NOT re-send resolution/colour-space here (the
			// "DVDO settings..." dialog's Apply owns those - the device retains them). Re-sending
			// 6C/61 every measurement would needlessly re-lock the display. Mirrors the Murideo.
			BOOL opened = DvdoOpen(m_dvdoComPort, m_dvdoOutputFormat, &fw, false /*no setup*/);
			if ( ! opened )
			{
				if ( ! m_initShowedError )
					GetColorApp()->InMeasureMessageBox(LS(IDS_GEN_DVDO_INIT_FAIL), "DVDO AVLab TPG", MB_ICONERROR);
				m_initShowedError = TRUE;
			}
			bOk = bOk && opened;	// combine with the base CGenerator::Init result, don't mask its failure
		}

		if ( m_nDisplayMode == DISPLAY_MURIDEO || m_nDisplayMode == DISPLAY_SIXG )
		{
			// Same default as the config read above (23 = the device's telnet / raw-TCP port);
			// the guard now only catches a hand-edited 0 in the INI.
			MuriSetTcpPort((m_muriTcpPort > 0) ? m_muriTcpPort : 23);	// raw-TCP port for colour patches
			BOOL connected = MuriConnect(m_muriUseNetwork != 0, m_muriIp, m_muriComPort);
			SixGStartSweep();		// the SIX-G's first patch must be answered - see SixGCmdRgbTriplet
			// SEVEN-G: a normal patch is write-only, so an open port (or an adopted address) is not
			// a device - with the wrong COM port selected and something on it that takes bytes, every
			// patch would be "sent" and the run would measure whatever is on screen. Before the run
			// sends anything, the device must answer the timing read (MuriProveAtRunStart); if it does
			// not, Init fails with the connect box below. The value read serves MuriRunStartTiming, so
			// the timing is still read once per run. The SIX-G keeps its own proof, the first patch of
			// the sweep (SixGCmdRgbTriplet). [Debug] MuriProveAtInit=0 is the escape for a device that
			// turns out not to answer the read in some state: the run then starts unproven, as before.
			int proofTiming = -1;
			bool proofRead = false;
			if ( connected && m_nDisplayMode == DISPLAY_MURIDEO && GetConfig()->GetProfileInt("Debug", "MuriProveAtInit", 1) != 0 )
			{
				proofRead = true;
				if ( ! MuriProveAtRunStart(m_muriUseNetwork != 0, m_muriIp, m_muriComPort, proofTiming) )
				{
					MuriDisconnect();		// release what MuriConnect opened (the serial port)
					connected = FALSE;		// the IDS_GEN_MURI_INIT_FAIL box below, once (m_initShowedError)
				}
			}
			// MuriColorSpaceId absent: nothing in this configuration ever told the device a color
			// space, so ask the device for the one it is in and re-assert THAT with every patch.
			// Session only, never persisted - it is the device's state, not a choice made here.
			// Defaulting to 0 instead overwrote a front-panel YCbCr or limited-range setting with
			// RGB Full on the first patch. Unreadable: 0, the value this always used.
			if ( connected && m_muriColorSpaceId < 0 )
				m_muriColorSpaceId = MuriSessionColorSpace();
			if ( ! connected )
			{
				if ( ! m_initShowedError )
					GetColorApp()->InMeasureMessageBox(LS(m_nDisplayMode == DISPLAY_SIXG ? IDS_GEN_SIXG_INIT_FAIL : IDS_GEN_MURI_INIT_FAIL),
						CGDIGenerator_MuriModelName(), MB_ICONERROR);
				m_initShowedError = TRUE;
			}
			else if ( bOk )		// the base CGenerator::Init succeeded: nothing after this can fail Init
			{
				// Dolby Vision (Murideo settings), for the device addressed now. Off: nothing
				// is sent, unless this device still has Dolby Vision state of HCFR's, which
				// then goes back first (another device's state is never touched here). On: the
				// engage sends the packet for HCFR's patch range, 16 - 235 or 0 - 255 (round 3:
				// no refusal any more), and a range changed since the device was engaged arms it
				// again with the new packet before any patch (MuriDvEngage). With 0 - 255 the
				// note on the range is said once a session - here only when neither the settings
				// dialog nor the generator page said it (CGDIGenerator_MuriDvFullRangeNote). It
				// is information, not an error: m_initShowedError is not set and the run goes on.
				// The packet also declares the container of the active color reference
				// (MuriDvContainerNow); a reference changed since the engage arms the device again
				// the same way. A reference that has neither container (not DCI-P3/D65 or Rec2020)
				// is refused: MuriDvEngage takes any Dolby Vision state of HCFR's off the device and
				// says why in msg, which ends Init below with the one box (m_initShowedError).
				const int dvSetting = GetConfig()->GetProfileInt("GDIGenerator", CGDIGenerator_MuriKey("MuriDolbyVision"), 0);
				CString msg;
				// First the resolution: the stored one goes back when the device is in another
				// (MuriRunStartTiming); it leaves Dolby Vision for that, and the step below engages again.
				if ( ! MuriRunStartTiming(msg, proofRead ? &proofTiming : NULL) )
				{
					if ( msg.IsEmpty() )
						msg = LS(m_nDisplayMode == DISPLAY_SIXG ? IDS_GEN_SIXG_INIT_FAIL : IDS_GEN_MURI_INIT_FAIL);
				}
				else if ( DolbyVisionTunnel::SettingEngages(dvSetting) )
				{
					CString note;
					if ( MuriDvEngage(DolbyVisionTunnel::RunModeForSetting(dvSetting), msg)
						&& CGDIGenerator_MuriDvFullRangeNote(dvSetting, GetConfig()->GetProfileInt("GDIGenerator","RGB_16_235",1) ? TRUE : FALSE, note, true) )
						GetColorApp()->InMeasureMessageBox(note, CGDIGenerator_MuriModelName(), MB_ICONINFORMATION);
				}
				else
					MuriDvLeaveForNormal(msg);	// no-op (nothing sent) unless this device has HCFR's state
				if ( ! msg.IsEmpty() )
				{
					m_initShowedError = TRUE;
					GetColorApp()->InMeasureMessageBox(msg, CGDIGenerator_MuriModelName(), MB_ICONERROR);
					MuriDisconnect();		// release what MuriConnect opened (the serial port)
					connected = FALSE;
				}
			}
			bOk = bOk && connected;	// combine with the base CGenerator::Init result, don't mask its failure
		}
	}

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

// ---------------------------------------------------------------------------
// DVDO AVLab TPG (DISPLAY_DVDO) serial control. Protocol per the AVLab TPG
// User's Guide, Appendix A: "STX '30' DataCount ID NUL <params> NUL ETX" at
// 115200 8N1 over the USB virtual serial port. DataCount is the decimal-ASCII
// byte count of everything from ID through the final NUL.
// ---------------------------------------------------------------------------
namespace {
	CSerialCom	s_dvdoPort;
	bool		s_dvdoOpen  = false;
	CString		s_dvdoOpenPort;				// the port s_dvdoPort is actually open on (see DvdoOpen)
	bool		s_dvdoArmed = false;		// TPG armed for AA patches? (see the first-patch arm in DisplayRGBColorDVDO)
	int			s_dvdoLastPattern = -1;		// last 80 pattern HCFR showed, -1 = none (see DvdoSendPattern)
	bool		s_dvdoLastWriteOk = false;	// did the last DvdoWrite reach the port? lets the patch retry tell a
	bool		s_dvdoPatchUp = false;		// a patch HCFR sent is on the DVDO's screen and no black has replaced it yet
	bool		s_muriPatchUp = false;		// the same for the Murideo SEVEN-G / SIX-G (normal patches; Dolby Vision ends on its own black)
	// A run-end black that could not be sent is OWED: the AA frame's parameters and the port
	// it was meant for. The next successful open of that same port sends it (DvdoOpen), so a
	// stranded pattern is cleared as soon as HCFR reaches the device again - opening the
	// generator page's status, Detect/Test, Apply or the next run. Another port is another
	// device and is left alone.
	std::string	s_dvdoOwedBlack;
	CString		s_dvdoOwedPort;
	// The Murideo's run-end black is owed the same way on the serial transport: the port, and
	// the model, depth and color-space byte the black was to carry, and the pattern range of the
	// run it closes (its code, DolbyVisionTunnel::MurideoBlackCode). The next successful open
	// of that port sends it (MuriSerialOpen).
	bool		s_muriOwedBlack = false;
	CString		s_muriOwedPort;
	int			s_muriOwedModel = 0, s_muriOwedDepth = 0, s_muriOwedCs = 0;
	bool		s_muriOwedLim = true;		// the run's range: true = 16 - 235, false = 0 - 255
	bool MuriDvOwedBlackAtOpen();	// defined below: the Dolby Vision run-end black, owed the same way
	bool MuriCmdRgbTriplet(int r, int g, int b, int bgR, int bgG, int bgB, int size, int depth, int csId);	// defined below
	bool SixGCmdRgbTriplet(int r, int g, int b, int bgR, int bgG, int bgB, int size);						// defined below
	bool DvdoSendPattern(int code);		// defined below
											// dead handle (needs a reopen) from a merely missing ack (resend only)
	CString		s_dvdoDiag;					// human-readable status from the last DvdoOpen
	const int	kDvdoArmPattern = 35;		// 80=35 = "Black" (0 IRE full field, User's Guide page 14): arms the internal TPG with no visible flash

	// params are NUL-separated with a trailing NUL. A single-element vector gives
	// the "ID NUL value NUL" form (used for AA's space-joined value); several
	// elements give AF's "ID (NUL p)* NUL" form.
	std::string DvdoFrame(const char* id, const std::vector<std::string>& params)
	{
		std::string body = id;
		for (size_t i = 0; i < params.size(); ++i) { body += '\0'; body += params[i]; }
		body += '\0';
		// DataCount is UPPER-CASE HEX, ZERO-PADDED to at least 2 digits. This padding is
		// the crux: the firmware's parser reads a fixed 2-char count field, so a single-digit
		// count (e.g. "6") desyncs it and the whole command is silently ignored. That is why
		// only AA/AF ever worked (their counts are >=16 -> already 2 hex digits "16"/"1A"),
		// while 61/80/EA/6C (small counts) appeared "unsupported" - they were mis-framed.
		// Verified on hardware 2026-08-08: "06"/"05" made 61 (resolution) and 80 (patterns) work.
		char cnt[16]; sprintf(cnt, "%02X", (unsigned)body.size());
		std::string pkt;
		pkt += (char)0x02; pkt += "30"; pkt += cnt; pkt += body; pkt += (char)0x03;
		return pkt;
	}

	bool DvdoWrite(const std::string& pkt)
	{
		s_dvdoLastWriteOk = false;
		if (!s_dvdoOpen) return false;
		for (size_t i = 0; i < pkt.size(); ++i)
			if (!s_dvdoPort.WriteByte((BYTE)pkt[i]))
			{
				// Report it as what it is - a write that never left the host - rather than leave
				// s_dvdoDiag holding the last open's success text. Formatted first: DvdoClose
				// empties s_dvdoOpenPort.
				s_dvdoDiag.Format(LS(IDS_GEN_DVDO_WRITE_FAIL), (LPCTSTR)s_dvdoOpenPort);
				DvdoClose();	// see MuriSerialWriteRaw - a failed write leaves a dead, still-locked handle
				return false;
			}
		s_dvdoLastWriteOk = true;
		return true;
	}

	// Every 0x30 command elicits a Response packet (STX "01" .. ETX). The User's Guide 1.01
	// section "Command (30) and Response (01)" states the AVLab ALWAYS responds. If we never
	// read it, the acks back up in the device and, after a resolution change (61), it stops
	// displaying subsequent AA custom patches. Draining the ack after each command keeps the
	// device in sync. Hardware-confirmed 2026-08-08: with the drain, 61 -> AA displays reliably;
	// without it the AA patch blanks. The ack is immediate (~11 ms) - it is NOT a re-lock-done
	// signal - so a separate settle is still used after 61.
	// Returns true only if the ETX-terminated ack actually arrived. The device always
	// responds (above), so a missing ack means the command did not land - which is the only
	// way to notice a patch that was written into a handle whose device has gone away.
	bool DvdoDrainResponse()
	{
		if (!s_dvdoOpen) return false;
		BYTE b; int guard = 0;
		while (guard++ < 64 && s_dvdoPort.ReadByte(b)) { if (b == 0x03) return true; }
		return false;
	}

	bool DvdoCommand(const char* id, const std::vector<std::string>& params)
	{
		if (!DvdoWrite(DvdoFrame(id, params))) return false;
		FlushFileBuffers(s_dvdoPort.hComm);
		return DvdoDrainResponse();		// no ack = the command did not reach the device
	}

	// Type-20 query: STX "20" <2-hex count> <id> NUL ETX. Reply is
	// STX "21" <count> <id> NUL <value> NUL <cksum> ETX; return the <value> between the NULs.
	// (These queries only ever "locked up" the device before because of the single-digit
	// count bug - with the 2-digit fix they answer cleanly.)
	bool DvdoQuery(const char* id, CString& valueOut)
	{
		valueOut.Empty();
		if (!s_dvdoOpen) return false;
		std::string body = id; body += '\0';
		char cnt[8]; sprintf(cnt, "%02X", (unsigned)body.size());
		std::string q; q += (char)0x02; q += "20"; q += cnt; q += body; q += (char)0x03;
		PurgeComm(s_dvdoPort.hComm, PURGE_RXCLEAR);
		// SetCommTimeouts fails when the virtual COM vanishes mid-session (cable
		// pulled); CSerialCom then CloseHandle()s the port, so mark it closed
		// instead of writing to - and later double-closing - a stale handle.
		if (!s_dvdoPort.SetCommunicationTimeouts(40, 0, 500, 0, 300))	// wait for the reply
		{ s_dvdoOpen = false; return false; }
		for (size_t i = 0; i < q.size(); ++i)
			if (!s_dvdoPort.WriteByte((BYTE)q[i]))
				{ DvdoClose(); return false; }	// see DvdoWrite - a dead handle must not stay adopted
		FlushFileBuffers(s_dvdoPort.hComm);
		std::string r; BYTE b; int guard = 0;
		while (guard++ < 128 && s_dvdoPort.ReadByte(b)) { r += (char)b; if (b == 0x03) break; }
		if (!s_dvdoPort.SetCommunicationTimeouts(20, 0, 80, 0, 300))	// restore
		{ s_dvdoOpen = false; return false; }
		// value is between the 1st and 2nd NUL
		size_t n1 = r.find('\0'); if (n1 == std::string::npos) return false;
		size_t n2 = r.find('\0', n1 + 1); if (n2 == std::string::npos) return false;
		valueOut = CString(r.substr(n1 + 1, n2 - n1 - 1).c_str());
		return true;
	}

	// Device status-value -> resolution name (the query numbering is the AVLab's own internal
	// timing table, NOT the command-61 codes; mapped empirically on hardware 2026-08-08).
	const char* DvdoResNameFromStatus(int v)
	{
		switch (v)
		{
		case 0: return "Auto";           case 5: return "576i";           case 6: return "576p";
		case 7: return "720p50";         case 8: return "1080i50";        case 9: return "1080p50";
		case 10: return "4K50 (4:2:0)";  case 13: return "480i";          case 14: return "480p";
		case 15: return "720p60";        case 16: return "1080i60";       case 17: return "1080p60";
		case 18: return "4K60 (4:2:0)";  case 21: return "1080p24";       case 22: return "4K24 (3840)";
		case 23: return "4K24 (4096)";   case 24: return "1080p25";       case 25: return "4K25";
		case 26: return "1080p30";       case 27: return "4K30";          case 28: return "VGA60";
		case 29: return "SVGA60";        case 30: return "XGA60";         case 31: return "SXGA60";
		default: return "?";
		}
	}

	CString DvdoErrText(DWORD e)
	{
		CString s;
		switch (e)
		{
		case ERROR_FILE_NOT_FOUND: s = LS(IDS_GEN_DVDO_ERR_NOTFOUND); break;
		case ERROR_ACCESS_DENIED:  s = LS(IDS_GEN_DVDO_ERR_ACCESS); break;
		default: s.Format(LS(IDS_GEN_ERR_WINDOWS), (unsigned long)e); break;
		}
		return s;
	}

	bool DvdoOpen(const CString& comPort, int outputFormat, CString* fwOut, bool sendSetup)
	{
		CSingleLock lock ( &s_genSerialLock, TRUE );
		if (comPort.IsEmpty()) { s_dvdoDiag = LS(IDS_GEN_NO_COM_SELECTED); return false; }
		// A differing comPort does NOT switch the transport here. Choosing a port in the
		// settings dialog records an INTENTION; only Detect/Test or Apply acts on it. Switching
		// here would tear down a working connection on a mere Close, and Close must do nothing
		// to the device - see CGDIGenerator_DvdoTestConnection for where the switch happens.
		if (!s_dvdoOpen)	// REUSE an already-open port; a close-then-immediate-reopen can fail
		{					// on the virtual COM driver (and would drop settings set via Apply).
			// Failures surface through s_dvdoDiag; a modal box from the status-query worker
			// would block the UI thread behind s_genSerialLock until someone dismissed it.
			s_dvdoPort.m_bQuiet = TRUE;
			if (!s_dvdoPort.OpenPort(comPort))					// OpenPort prepends //./ so COM10+ works
			{
				DWORD e = GetLastError();
				s_dvdoDiag.Format(LS(IDS_GEN_DVDO_OPEN_FAIL), (LPCTSTR)comPort, (LPCTSTR)DvdoErrText(e));
				return false;
			}
			if (!s_dvdoPort.ConfigurePort(115200, 8, FALSE, NOPARITY, ONESTOPBIT) ||
			    !s_dvdoPort.SetCommunicationTimeouts(20, 0, 80, 0, 300))
			{
				// CSerialCom already CloseHandle()s on these failures - do NOT ClosePort again
				// (double-close) and do NOT set s_dvdoOpen, so no write hits a dead handle and
				// DvdoClose stays a no-op.
				s_dvdoDiag.Format(LS(IDS_GEN_DVDO_CONFIG_FAIL), (LPCTSTR)comPort);
				return false;
			}
			// NB: do NOT toggle DTR/RTS - the AVLab TPG locks up (needs a power cycle)
			// when the host asserts them. It receives host bytes without it.
			PurgeComm(s_dvdoPort.hComm, PURGE_RXCLEAR | PURGE_TXCLEAR);
			s_dvdoOpen = true;
			s_dvdoOpenPort = comPort;
			Sleep(150);		// let the USB virtual-COM link settle after open
		}

		// No firmware/version query here - not because queries are unsafe (they are documented
		// and work; see DvdoQuery), but because opening the port for patches should not pay for
		// a round trip. An earlier comment here claimed the type-20 query locked the device up
		// permanently; that was the single-digit DataCount bug, fixed, and the status readout now
		// queries A8/A9/61 on every Refresh without incident. Patches always use AA full-triplet
		// (0-255), which carries the exact RGB and works on F/W 1.01+.
		if (fwOut) fwOut->Empty();
		s_dvdoArmed = false;				// re-arm on the first AA patch of this session (see DisplayRGBColorDVDO)

		s_dvdoDiag.Format(LS(IDS_GEN_DVDO_OPENED), (LPCTSTR)comPort);

		// Colour space is NOT sent through 6C any more - see CGDIGenerator_DvdoApplyOutput. 6C's
		// SET table (1=RGB, 2=YC444, 3=YC422) and its GET encoding (1=RGB Full, 2=RGB Limited,
		// 3=YC422, 4=YC444) are different code spaces, and 6C has no value for RGB Limited at all.
		// AA carries colour space and range together, both measured to work and to stick, so we
		// write through AA only and use 6C purely for reading back.
		// NOTE 1: never send EA=0 here. Hardware shows EA=0 puts the TPG into pass-through/auto,
		// which kicks it OUT of Test-Patterns mode - so 80 predefined patterns then display
		// nothing (AA still works because it overrides pass-through). Open sends no EA at all and
		// leaves the device in whatever Pass-Through Mode the user set on its OSD/remote. The one
		// place EA is sent is DvdoShowPattern, as EA=1 (Test Patterns), because an 80 pattern
		// needs that mode to display - see the note there.
		if (sendSetup)
		{
			// Output format (command 61): decimal code from kDvdoFormats, verified against the
			// User's Guide 1.01 Appendix A table (1080p60 = 13). Only sent for a specific format
			// (code 0 = "Auto" leaves the device/OSD resolution untouched, so a working display is
			// never blanked). Now safe alongside AA patches because DvdoCommand drains the response
			// ack after every command (see DvdoDrainResponse) - previously the un-read ack backed
			// up and 61 would leave AA blanking. Changing resolution re-locks the HDMI link, so
			// settle before the first patch is sent.
			if (outputFormat > 0)
			{
				char fc[8]; sprintf(fc, "%d", outputFormat); DvdoCommand("61", std::vector<std::string>(1, fc));
				// The ack is not the test here; the write is. A write that never left the host fails
				// the open: DvdoWrite has already closed the port (s_dvdoOpen false, port name and
				// last pattern cleared) and put the reason in s_dvdoDiag, and there is no resolution
				// change to settle.
				if (!s_dvdoLastWriteOk) return false;
				Sleep(GetConfig()->GetProfileInt("Debug", "DvdoFormatSettleMs", 2000));
			}
		}
		// A run-end black owed to this port (see s_dvdoOwedBlack): send it now. The arm pattern
		// is itself a full black field, and the AA black keeps the format the run used.
		if (!s_dvdoOwedBlack.empty() && s_dvdoOwedPort.CompareNoCase(comPort) == 0)
		{
			const std::string owed = s_dvdoOwedBlack;
			s_dvdoOwedBlack.clear(); s_dvdoOwedPort.Empty();	// one attempt per failure, never a loop
			if (!s_dvdoArmed) { DvdoSendPattern(kDvdoArmPattern); s_dvdoArmed = true; }
			if (s_dvdoOpen) DvdoCommand("AA", std::vector<std::string>(1, owed));
			if (!s_dvdoOpen) return false;		// the write failed and closed the port
			s_dvdoPatchUp = false;
		}
		return true;
	}

	// The port a transport is REALLY on, empty when nothing is open. The status panel reports
	// this instead of the configured port: a settings dialog records an intention, and until
	// Detect/Test or Apply acts on it the device is still on the old port. Showing the config
	// value made the panel claim a port it was not using.
	CString DvdoActivePort() { return s_dvdoOpen ? s_dvdoOpenPort : CString(); }

	// Flush any pending TX before closing: closing a COM handle can discard bytes still in the
	// driver's transmit buffer, which drops a fire-and-close command (e.g. a Show-pattern 80).
	// FlushFileBuffers blocks until the bytes are actually sent.
	// Closing forgets the remembered pattern: it belongs to the device on THAT port, and the
	// next open may be a different one. Without this, changing ports and pressing Apply would
	// restore a pattern the new device was never showing. It also clears s_dvdoLastWriteOk, or
	// the patch retry loop would read a stale "last write succeeded" and skip its reopen.
	void DvdoClose() { CSingleLock lock ( &s_genSerialLock, TRUE ); if (s_dvdoOpen) { FlushFileBuffers(s_dvdoPort.hComm); Sleep(60); s_dvdoPort.ClosePort(); s_dvdoOpen = false; s_dvdoOpenPort.Empty(); s_dvdoLastPattern = -1; s_dvdoLastWriteOk = false; } }

	// Pre-Defined Test Patterns (command 80): value is the pattern code. Requires the port
	// open. Sends no EA itself (DvdoShowPattern sends EA=1 before calling this - see the EA
	// note in DvdoOpen), and callers map "off" to 80=35 (full black), never 80=0 - which
	// would disarm the TPG.
	bool DvdoSendPattern(int code)
	{
		if (!s_dvdoOpen) return false;
		char v[8]; sprintf(v, "%d", code);
		bool ok = DvdoCommand("80", std::vector<std::string>(1, v));
		// Remember what is on screen so Apply can put it back. The device cannot tell us: 80 is
		// NOT queryable (measured 2026-08-27 - it never replies), despite the User's Guide saying
		// "All commands can be queried unless otherwise specified". The arm field is excluded
		// because it is an internal black flash, not something the user asked to see.
		// Only remember a send that succeeded - restoring a pattern the device never displayed
		// would be worse than restoring nothing. 0 ("patterns off") is never restored either.
		if (ok && code != kDvdoArmPattern) s_dvdoLastPattern = code;
		return ok;
	}
} // namespace

// Returns TRUE if the port opened. msgOut carries a full human-readable status
// (the AA transport note on success, or the failure reason).
bool CGDIGenerator_DvdoTestConnection(const CString& comPort, CString& msgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	// Capture this BEFORE the adopting close below, or a port switch looks like "nothing was
	// open" and the probe closes the port it just adopted, leaving the generator with nothing.
	bool wasOpen = s_dvdoOpen;
	// Detect/Test acts on what is SELECTED: if that differs from the live port, adopt it, so
	// choosing the wrong port fails here instead of appearing to work on the old one.
	if (s_dvdoOpen && !comPort.IsEmpty() && s_dvdoOpenPort.CompareNoCase(comPort) != 0)
		DvdoClose();
	CString fw;	// Show deliberately leaves the port open (pattern persists);
								// close-then-immediate-reopen can fail on the virtual COM driver,
								// so the probe must only close what it opened itself.
	bool opened = DvdoOpen(comPort, 0 /*format n/a for probe*/, &fw, false /*probe only*/);
	if (!opened)
	{
		msgOut = s_dvdoDiag;
		DvdoClose();		// idempotent; nothing of ours may stay open after a failed probe
		return false;
	}
	// Opening a COM port only proves the PORT exists - a port belonging to any other adapter
	// opens just as happily, so "opened" is not detection. Round-trip the documented Product
	// Name query (transaction type 20, ID A8 - User's Guide 1.01 "Queries": "Queries allow an
	// attached computer to query the status of AVLab", and A8/A9/61/6C/EA/E5 are listed as
	// queryable) and require an answer. Same confirmation the Murideo probe gets from its 0xAB
	// reply. Without this, pointing the DVDO at the Murideo's port reported success.
	CString name;
	bool answered = DvdoQuery("A8", name) && !name.IsEmpty();
	if (answered) msgOut.Format(LS(IDS_GEN_DVDO_CONNECTED), (LPCTSTR)comPort, (LPCTSTR)name);
	else          msgOut.Format(LS(IDS_GEN_DVDO_NO_RESPOND), (LPCTSTR)comPort);
	// A port that failed to identify is closed UNCONDITIONALLY, as Apply does. wasOpen
	// was sampled before the adopting close above, so it describes whatever port was
	// live BEFORE the switch - with a different port open on entry, the only-close-what-
	// we-opened rule kept the just-adopted wrong port open, Close wrote nothing, and the
	// next sweep reused that handle (DvdoOpen returns early on an open port).
	if (!answered)
		DvdoClose();
	else if (!wasOpen)
		DvdoClose();
	return answered;
}

// ---------------------------------------------------------------------------
// DVDO built-in test patterns (command 80) and output formats (command 61),
// exposed for the prop-page pickers. Patterns are grouped by category; the codes
// come from Appendix A's pattern/format tables.
// ---------------------------------------------------------------------------
struct DvdoPatEntry { const char* cat; const char* name; int code; };
static const DvdoPatEntry kDvdoPats[] =
{
	{ "Geometry",           "Frame geometry (FRMGEOM)", 1 },
	{ "Geometry",           "Crosshatch coarse",        20 },
	{ "Geometry",           "Crosshatch fine",          21 },
	{ "Geometry",           "Focus",                    22 },
	{ "Sharpness / Motion", "Sharpness",                40 },
	{ "Sharpness / Motion", "EVOT pixel",               3 },
	{ "Sharpness / Motion", "EVOT H/V line",            4 },
	{ "Sharpness / Motion", "EVOT H line",              5 },
	{ "Sharpness / Motion", "Judder",                   6 },
	{ "Sharpness / Motion", "Brightness / Contrast",    2 },
	{ "Color bars",         "8-bar 75%",                7 },
	{ "Color bars",         "8-bar 100%",               8 },
	{ "Color bars",         "Half 7-bar 75%",           24 },
	{ "Color bars",         "Half 7-bar 100%",          25 },
	{ "Color bars",         "Half 8-bar 75%",           26 },
	{ "Color bars",         "Half 8-bar 100%",          27 },
	{ "Windows (IRE)",      "Window 10%",               9 },
	{ "Windows (IRE)",      "Window 20%",               10 },
	{ "Windows (IRE)",      "Window 30%",               11 },
	{ "Windows (IRE)",      "Window 40%",               12 },
	{ "Windows (IRE)",      "Window 50%",               13 },
	{ "Windows (IRE)",      "Window 60%",               14 },
	{ "Windows (IRE)",      "Window 70%",               15 },
	{ "Windows (IRE)",      "Window 80%",               16 },
	{ "Windows (IRE)",      "Window 90%",               17 },
	{ "Windows (IRE)",      "Window 100%",              18 },
	{ "Grayscale / Fields", "Gray ramp",                19 },
	{ "Grayscale / Fields", "Full white (100%)",        28 },
	{ "Grayscale / Fields", "Full black (0 IRE)",       35 },
	{ "Grayscale / Fields", "Half black/white",         23 },
	{ "Solid colors",       "Red 100%",                 29 },
	{ "Solid colors",       "Green 100%",               30 },
	{ "Solid colors",       "Blue 100%",                31 },
	{ "Solid colors",       "Cyan 100%",                32 },
	{ "Solid colors",       "Magenta 100%",             33 },
	{ "Solid colors",       "Yellow 100%",              34 },
	{ "PLUGE",              "White PLUGE 1",            36 },
	{ "PLUGE",              "Black PLUGE 1",            37 },
	{ "PLUGE",              "White PLUGE 2",            38 },
	{ "PLUGE",              "Black PLUGE 2",            39 },
};
static const int kDvdoPatN = sizeof(kDvdoPats) / sizeof(kDvdoPats[0]);

// Distinct category names, in first-seen order.
static int DvdoCatList(const char* out[], int maxN)
{
	int n = 0;
	for (int i = 0; i < kDvdoPatN && n < maxN; ++i)
	{
		bool seen = false;
		for (int j = 0; j < n; ++j) if (strcmp(out[j], kDvdoPats[i].cat) == 0) { seen = true; break; }
		if (!seen) out[n++] = kDvdoPats[i].cat;
	}
	return n;
}

int CGDIGenerator_DvdoCatCount()
{
	const char* cats[16];
	return DvdoCatList(cats, 16);
}

const char* CGDIGenerator_DvdoCatName(int ci)
{
	const char* cats[16];
	int n = DvdoCatList(cats, 16);
	return (ci >= 0 && ci < n) ? cats[ci] : "";
}

// Enumerate the patterns within category ci (in table order).
static int DvdoPatsInCat(int ci, int idxOut[], int maxN)
{
	const char* cats[16];
	int nc = DvdoCatList(cats, 16);
	if (ci < 0 || ci >= nc) return 0;
	const char* cat = cats[ci];
	int n = 0;
	for (int i = 0; i < kDvdoPatN && n < maxN; ++i)
		if (strcmp(kDvdoPats[i].cat, cat) == 0) idxOut[n++] = i;
	return n;
}

int CGDIGenerator_DvdoPatCountInCat(int ci)
{
	int idx[64];
	return DvdoPatsInCat(ci, idx, 64);
}

const char* CGDIGenerator_DvdoPatName(int ci, int pi)
{
	int idx[64];
	int n = DvdoPatsInCat(ci, idx, 64);
	return (pi >= 0 && pi < n) ? kDvdoPats[idx[pi]].name : "";
}

int CGDIGenerator_DvdoPatCode(int ci, int pi)
{
	int idx[64];
	int n = DvdoPatsInCat(ci, idx, 64);
	return (pi >= 0 && pi < n) ? kDvdoPats[idx[pi]].code : 0;
}

// Find the (category, pattern) indices for a stored pattern code; returns false if
// not found. Lets the prop page restore its two dropdowns from the saved code.
bool CGDIGenerator_DvdoFindPattern(int code, int& ciOut, int& piOut)
{
	const char* cats[16];
	int nc = DvdoCatList(cats, 16);
	for (int ci = 0; ci < nc; ++ci)
	{
		int idx[64];
		int n = DvdoPatsInCat(ci, idx, 64);
		for (int pi = 0; pi < n; ++pi)
			if (kDvdoPats[idx[pi]].code == code) { ciOut = ci; piOut = pi; return true; }
	}
	return false;
}

// Open the port, send EA=1 (Test Patterns) and then the pattern code (<0 or 0 = Off). The
// port is deliberately left OPEN so the pattern persists - see the FlushFileBuffers note
// below. Open itself sends only 61; it sends no EA and no 6C (see NOTE 1 in DvdoOpen).
bool CGDIGenerator_DvdoShowPattern(const CString& comPort, int outputFormat, int patternCode, CString& msgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	// Reuse an already-open port (e.g. left open by a prior Show or a live session) - a
	// close-then-immediate-reopen can fail on the virtual COM driver. Only open fresh if
	// nothing is open yet.
	bool wasOpen = s_dvdoOpen;
	if (!s_dvdoOpen)
	{
		CString fw;
		if (!DvdoOpen(comPort, outputFormat, &fw, true /*send setup*/))
		{
			msgOut = s_dvdoDiag;
			return false;
		}
	}
	// "Patterns off" (code <= 0) maps to 80=35, a full-black field (0% IRE) - NEVER 80=0.
	// On this firmware 80=0 DISARMS the internal TPG: the screen blanks to blue and AA custom
	// patches then no longer render until an 80 pattern re-arms it or a power cycle (hardware-
	// confirmed 2026-08-08). 80=35 shows full black AND keeps the TPG armed, so a following
	// measurement's AA patches still display.
	int code = patternCode > 0 ? patternCode : kDvdoArmPattern;
	// An 80 predefined pattern only displays when the serial Pass-Through Mode is set to
	// "Test Patterns" (AA ignores this and always shows; 80 respects it), so set that via EA
	// before selecting the pattern. EA=1 is Test Patterns; EA=0 is pass-through/auto and
	// kicks the TPG out of pattern mode entirely - see NOTE 1 in DvdoOpen.
	DvdoCommand("EA", std::vector<std::string>(1, "1"));
	Sleep(120);
	bool ok = DvdoSendPattern(code);
	FlushFileBuffers(s_dvdoPort.hComm);		// push the bytes out; keep the port OPEN so the pattern persists
	s_dvdoArmed = true;						// an 80 pattern leaves the TPG armed for subsequent AA patches
	msgOut.Format(LS(IDS_GEN_DVDO_TEST_OK),
		wasOpen ? LS(IDS_GEN_DVDO_REUSED_PORT) : LS(IDS_GEN_DVDO_OPENED_PORT),
		code, (patternCode > 0 ? _T("") : LS(IDS_GEN_TEST_OFF_BLACK)), (LPCTSTR)comPort, ok ? LS(IDS_GEN_WRITE_OK) : LS(IDS_GEN_WRITE_FAILED));
	return ok;
}

CString CGDIGenerator_DvdoActivePort() { CSingleLock lock ( &s_genSerialLock, TRUE ); return DvdoActivePort(); }

// limitedRange: 1 = 16-235, 0 = 0-255. Applies resolution (61) and then colour space AND
// output range together through a single black AA patch, because that is the only mechanism
// that can express every combination (all measured on hardware 2026-08-27):
//   - AA OUTC  0/1/2 -> RGB / YC444 / YC422, read back through 6C as 1 / 4 / 3
//   - AA's 6TH field (the Guide calls it InputRange) 0/1 -> Limited / Full output, and 6C
//     reports it. The 8th field ("OutRange") is inert - see DisplayRGBColorDVDO.
//   - both stick with no further patches
// 6C's own SET table cannot express RGB Limited at all, which is why Apply used to leave the
// device in Full however the dialog was set. The patch is BLACK so this is visually silent in
// either range, and the TPG must be armed first or AA does not render.
bool CGDIGenerator_DvdoApplyOutput(const CString& comPort, int colorSpace, int formatCode, int limitedRange, CString& msgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	// Apply adopts the selected port first - see CGDIGenerator_DvdoTestConnection.
	if (s_dvdoOpen && !comPort.IsEmpty() && s_dvdoOpenPort.CompareNoCase(comPort) != 0)
		DvdoClose();
	CString fw;	// DvdoOpen reuses an already-open port (it does not close it); sendSetup re-sends 61
	// Identify the device BEFORE sending it anything, exactly as Detect does. Opening the
	// port proves only that the port exists; any other adapter opens just as happily and
	// swallows every byte. Measured on the Murideo 2026-08-29: Apply on the wrong port
	// reported success and persisted a setting the hardware never received.
	//
	// This is a probe-only open (sendSetup false) because the setup open sends command 61,
	// and a resolution change must not go out to an unidentified device. The second open
	// below reuses this handle and only does the setup.
	if (!DvdoOpen(comPort, 0 /*format n/a for probe*/, &fw, false /*probe only*/))
	{
		msgOut = s_dvdoDiag;
		return false;		// the open failed, so there is nothing of ours to close
	}
	CString name;
	if (!(DvdoQuery("A8", name) && !name.IsEmpty()))
	{
		msgOut.Format(LS(IDS_GEN_DVDO_NO_RESPOND), (LPCTSTR)comPort);
		// Unconditionally, without the only-close-what-we-opened guard DvdoTestConnection
		// uses: that guard samples whatever port was live BEFORE the adopting close above,
		// which may be a different port entirely. What is open now is the port that just
		// failed to identify, and it must not stay adopted.
		DvdoClose();		// nothing was sent, and this port is not the AVLab
		return false;
	}
	if (!DvdoOpen(comPort, formatCode, &fw, true /*send setup -> 61*/))
	{
		msgOut = s_dvdoDiag;
		return false;
	}
	if (!s_dvdoArmed) { DvdoSendPattern(kDvdoArmPattern); s_dvdoArmed = true; Sleep(300); }
	int rng = limitedRange ? 0 : 1;		// AA range param: 0 = Limited (16-235), 1 = Full (0-255)
	char v[96];
	sprintf(v, "%d %d %d %d %d %d %d %d", 0, 0, 0, 100, 0, rng, colorSpace, rng);
	// The result is deliberately ignored: changing colour space or range re-locks the output and
	// the device does not acknowledge a command that makes it re-sync (measured). Checking this
	// return would make every SUCCESSFUL Apply report failure.
	DvdoCommand("AA", std::vector<std::string>(1, v));
	// The ACK is ignored (above), but a write that never left the host is not an Apply.
	// DvdoWrite now closes the port when WriteFile fails, so reporting success here would
	// persist a setting with no device and no open port behind it. This does NOT prove the
	// device received it - CSerialCom::WriteByte never checks iBytesWritten (see the note
	// in DisplayRGBColorDVDO) - it only catches the hard failure.
	if (!s_dvdoLastWriteOk)
	{
		msgOut = s_dvdoDiag;	// IDS_GEN_DVDO_WRITE_FAIL, set by DvdoWrite before it closed the port
		return false;
	}
	Sleep(GetConfig()->GetProfileInt("Debug", "DvdoApplySettleMs", 600));
	// Put back whatever pattern the user had showing - the black patch above replaced it.
	// STRICTLY > 0: pattern 0 is "patterns off", which DISARMS the TPG. A disarmed device
	// renders no AA patches and answers no queries, so restoring it would leave the generator
	// unreachable until the user showed a pattern by hand - and a power cycle would not help,
	// because the state lives in the device. Leaving the black AA patch up keeps it armed.
	if (s_dvdoLastPattern > 0)
		DvdoSendPattern(s_dvdoLastPattern);
	FlushFileBuffers(s_dvdoPort.hComm);
	msgOut.Format(LS(IDS_GEN_DVDO_FMT_SET), formatCode, (LPCTSTR)comPort);
	return true;
}

// Live status readout for the DVDO panel (PGenerator/Murideo-style, tab-separated label\tvalue).
// Name/Firmware/Resolution/ColourSpace are queried live; anything that cannot be read back is
// marked "(configured)" so the panel never implies it knows more than it does.
//
// Arming is NOT required to query. Measured 2026-08-28 with the AVLab power-cycled, its test
// patterns switched off and the monitor showing the no-signal blue screen - genuinely unarmed -
// A8, A9, 61 and 6C all answered and the panel filled in completely.
//
// This corrects a note that stood here claiming the opposite, marked hardware-confirmed
// 2026-08-27: "an unarmed device returns nothing to A8/A9/61/6C". That was wrong. The likeliest
// source is the serial wedge seen during the same session's probing, which stopped ALL replies
// until a power cycle and was mistaken for an arming rule. Rendering is the thing that needs
// arming - AA patches do not display until an 80 pattern arms the TPG - and the two got
// conflated. Do not reinstate the arming claim without repeating the power-cycle test above.
//
// We still do not arm here: arming sends a full black field, which would wipe whatever the user
// is looking at, and there is now no reason to.
// csConfig: 0=RGB, 1=YCbCr444, 2=YCbCr422; lim = limited (16-235) range.
bool CGDIGenerator_DvdoQueryReadout(const CString& comPort, int csConfig, bool lim, CString& out)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	out.Empty();
	if (comPort.IsEmpty()) return false;
	bool wasOpen = s_dvdoOpen;
	if (!s_dvdoOpen) { CString fw; if (!DvdoOpen(comPort, 0 /*don't change format*/, &fw, false /*query only*/)) { out = s_dvdoDiag; return false; } }
	CString name, fwv, resv;
	DvdoQuery("A8", name);
	DvdoQuery("A9", fwv);
	bool haveRes = DvdoQuery("61", resv);
	// Colour space IS readable (command 6C). The value table in the User's Guide 1.01 is WRONG:
	// it lists RGB=1 / YCBCR444=2 / YCBCR422=3, but the device - checked against its own remote
	// and OSD, 2026-08-27 - actually reports 1=RGB Full, 2=RGB Limited, 3=YC422 (16-235),
	// 4=YC444 (16-235). So 6C encodes colour space AND range together, and both rows below can
	// be real device state rather than a repeat of our own settings.
	CString csv;
	int csDev = DvdoQuery("6C", csv) ? _ttoi(csv) : -1;
	int resStatus = haveRes ? _ttoi(resv) : -1;
	CString res = haveRes ? CString(DvdoResNameFromStatus(resStatus)) : CString(_T("?"));
	if (!wasOpen) DvdoClose();
	// Nothing answered at all: the port opened, but no AVLab is on the other end of it. Say so
	// rather than returning a readout full of "?" - a populated-looking panel for a device that
	// never replied is the same "the port opened, so it must be fine" mistake that
	// CGDIGenerator_DvdoTestConnection used to make. An unarmed device is NOT one of the causes;
	// see the note on this function.
	if (name.IsEmpty() && !haveRes && csDev < 0)
	{
		out.Format(LS(IDS_GEN_DVDO_NO_STATUS), (LPCTSTR)comPort);
		return false;
	}
	// At 4K/50 and 4K/60 the AVLab forces 4:2:0 chroma subsampling regardless of the RGB/YCbCr
	// setting (User's Guide 1.01: "output the color in RGB, YC 444, YC 422 except in 4K/60 where
	// it is 4:2:0"). Status values 10 = 4K50, 18 = 4K60. Report the actual output so the user
	// knows patches at those resolutions are subsampled (not ideal for colour measurement).
	bool forced420 = (resStatus == 10 || resStatus == 18);
	// Prefer what the device reports; fall back to our setting (tagged) only when 6C is silent.
	bool haveCs = (csDev >= 1 && csDev <= 4);
	CString fmt, rng;
	if (forced420)        { fmt = _T("YCbCr 4:2:0 (forced)"); }
	else if (haveCs)      { fmt = (csDev <= 2) ? _T("RGB") : (csDev == 3) ? _T("YCbCr 4:2:2") : _T("YCbCr 4:4:4"); }
	else                  { fmt = (csConfig == 0) ? _T("RGB") : _T("YCbCr"); }
	if (haveCs)           { rng = (csDev == 1) ? _T("Full (0-255)") : _T("Limited (16-235)"); }
	else                  { rng = lim ? _T("Limited (16-235)") : _T("Full (0-255)"); }
	// The AVLab TPG is SDR / BT.709 only (no HDR, no BT.2020), so those are fixed.
	out  = (LS(IDS_GEN_LBL_NAME) + _T("\t"))         + (name.IsEmpty() ? _T("?") : (LPCTSTR)name) + _T("\r\n");
	// The port actually in use, not the configured one (see DvdoActivePort).
	{ CString live = DvdoActivePort();
	  out += (LS(IDS_GEN_COM_PORT) + _T("\t")) + (live.IsEmpty() ? comPort : live) + _T("\r\n"); }
	out += (LS(IDS_GEN_LBL_FIRMWARE) + _T("\t"))     + (fwv.IsEmpty() ? _T("?") : (LPCTSTR)fwv) + _T("\r\n");
	out += (LS(IDS_GEN_DYNAMIC_RANGE) + _T("\t"))+ CString(_T("SDR")) + _T("\r\n");
	out += (LS(IDS_GEN_RESOLUTION) + _T("\t"))   + res + _T("\r\n");
	out += (LS(IDS_GEN_COLOR_SPACE) + _T("\t"))  + CString(_T("BT.709")) + _T("\r\n");
	// Colour format and signal range are HCFR's SETTINGS, not device readback - the AVLab does
	// not report colour space reliably (it negotiates it with the sink). Mark them so the panel
	// never implies it knows more than it does. The forced-4:2:0 case is derived from the
	// queried resolution, so it is real and stays unmarked.
	// Tag only what we could NOT read back. forced420 is derived from the queried resolution, so
	// it is real; a 6C answer makes both rows real too.
	CString cfgTag = _T(" ") + LS(IDS_GEN_CONFIGURED);
	out += (LS(IDS_GEN_COLOR_FORMAT) + _T("\t")) + fmt + ((forced420 || haveCs) ? CString() : cfgTag) + _T("\r\n");
	out += (LS(IDS_GEN_SIGNAL_RANGE) + _T("\t")) + rng + (haveCs ? CString() : cfgTag);

	return !name.IsEmpty() || haveRes;
}

// Output formats (command 61). Codes are DECIMAL, verified against the DVDO AVLab TPG
// User's Guide 1.01 Appendix A table (page 48-50) and the worked example
// "STX 3 0 6 6 1 NUL 1 3 NUL ETX -> 1080p60" (13). Value 11 is reserved/skipped.
struct DvdoFmtEntry { const char* name; int code; };
static const DvdoFmtEntry kDvdoFormats[] =
{
	{ "Auto",            0 },
	{ "480i",            19 },
	{ "480p",            3 },
	{ "576i",            20 },
	{ "576p",            4 },
	{ "720p50",          5 },
	{ "720p60",          6 },
	{ "1080i50",         7 },
	{ "1080i60",         8 },
	{ "1080p24",         9 },
	{ "1080p25",         10 },
	{ "1080p30",         18 },
	{ "1080p50",         12 },
	{ "1080p60",         13 },
	{ "VGA 60",          14 },
	{ "SVGA 60",         15 },
	{ "XGA 60",          16 },
	{ "SXGA 60",         17 },
	{ "4K24 (3840)",     21 },
	{ "4K24 (4096)",     22 },
	{ "4K25 (3840)",     23 },
	{ "4K30 (3840)",     24 },
	{ "4K50 (4:2:0)",    26 },
	{ "4K60 (4:2:0)",    25 },
};
static const int kDvdoFmtN = sizeof(kDvdoFormats) / sizeof(kDvdoFormats[0]);

int         CGDIGenerator_DvdoFmtCount()          { return kDvdoFmtN; }
const char* CGDIGenerator_DvdoFmtName(int i)      { return (i >= 0 && i < kDvdoFmtN) ? kDvdoFormats[i].name : ""; }
int         CGDIGenerator_DvdoFmtCode(int i)      { return (i >= 0 && i < kDvdoFmtN) ? kDvdoFormats[i].code : 0; }
int         CGDIGenerator_DvdoFmtIndexForCode(int code)
{
	for (int i = 0; i < kDvdoFmtN; ++i) if (kDvdoFormats[i].code == code) return i;
	return 0;	// default to Auto
}

// ===========================================================================
// Murideo Seven-G (DISPLAY_MURIDEO) control.
// PRIMARY transport = HTTP over the network, reverse-engineered from the unit's
// own web UI and VERIFIED against a real SEVEN-G:
//   single (timing/colour-space/...): GET /BtnSendCmd.CGI?button=HEX<catHex>NUM<id>
//   double (pattern):                 GET /AudSendCmd.CGI?button=HEX<catHex>NUM<a>BER<b>
//   IRE window (grayscale patch):     GET /BtnSendCmd.CGI?button=HEXFBNUM<size>IRE<level0-255>
// A trailing "+<cachebuster>" (URL-encoded space + number) mirrors the web UI.
// SECONDARY transport = raw TCP to the unit's API port (default 23) and the USB/RS-232
// serial port. Both carry the binary UART protocol from the official SEVEN-G UART command
// document supplied by Murideo - see MuriBuildFrame, whose framing and checksum are verified
// byte-exact against the three worked examples in that document. Every measurement patch goes
// this way, over TCP or serial, using the 0x008C RGB triplet; the CGI forms above drive the
// presets and the status readout. Nothing here comes from any third party's software.
// ===========================================================================
namespace {
	CSerialCom	s_muriPort;
	bool		s_muriOpen   = false;
	CString		s_muriOpenPort;					// the port s_muriPort is actually open on (see MuriSerialOpen)
	bool		s_muriUseNet = true;			// current transport (set by MuriConnect)
	CString		s_muriIp;
	int			s_muriTcpPort = 23;				// raw-TCP API port (config MuriTcpPort; device default = 23 / telnet)
	CString		s_muriDiag;
	int			s_muriModel   = 0;				// 0 = Seven-G, 1 = SIX-G (serial only, 8-bit 0x006C patches, acknowledged commands)
	int			s_sixgLastAck = -1;				// status of the last SIX-G acknowledgment; -1 = none received
	bool		s_sixgPatchProven = false;		// has a patch since Init been acknowledged or read back?
	int			s_sixgFirstPatchFail = 0;		// why the last unproven first patch failed: 0 none,
												// 1 a Murideo answered 0x8061 but not the patch, 2 nothing answered
	const DWORD	MURI_BAUD = 115200;				// 115200 8N1, no flow control - per the official UART document
	void MuriTraceNote(const CString& text);	// the device transcript - see MuriTrace below

	// ---- HTTP transport ----
	// One reusable session. DIRECT (not PRECONFIG) so we never trigger WPAD proxy
	// auto-detection - that's what made each request stall for tens of seconds. Short
	// timeouts keep a bad request from blocking the measurement loop.
	HINTERNET s_muriHInet = NULL;
	HINTERNET MuriInet()
	{
		if (!s_muriHInet)
		{
			s_muriHInet = InternetOpen(_T("HCFR"), INTERNET_OPEN_TYPE_DIRECT, NULL, NULL, 0);
			if (s_muriHInet)
			{
				DWORD to = 3000;
				InternetSetOption(s_muriHInet, INTERNET_OPTION_CONNECT_TIMEOUT, &to, sizeof(to));
				InternetSetOption(s_muriHInet, INTERNET_OPTION_SEND_TIMEOUT,    &to, sizeof(to));
				InternetSetOption(s_muriHInet, INTERNET_OPTION_RECEIVE_TIMEOUT, &to, sizeof(to));
			}
		}
		return s_muriHInet;
	}

	// One round trip that proves the device is actually answering. HTTP is connectionless,
	// so MuriConnect adopting an address proves nothing at all - without this, applying
	// five settings to an absent device meant five WinINet timeouts in a row.
	bool MuriHttpReachable(DWORD& errOut)
	{
		errOut = 0;
		if (s_muriIp.IsEmpty()) return false;
		HINTERNET hI = MuriInet();
		if (!hI) { errOut = GetLastError(); return false; }
		CString url; url.Format(_T("http://%s/"), (LPCTSTR)s_muriIp);
		HINTERNET hU = InternetOpenUrl(hI, url, NULL, 0,
			INTERNET_FLAG_NO_UI | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0);
		if (!hU) { errOut = GetLastError(); return false; }
		InternetCloseHandle(hU);
		return true;
	}

	bool MuriHttpGet(const char* cgi, const std::string& button)
	{
		if (s_muriIp.IsEmpty()) { s_muriDiag = LS(IDS_GEN_NO_IP_SET); return false; }
		HINTERNET hI = MuriInet();
		if (!hI) { s_muriDiag = LS(IDS_GEN_INTERNETOPEN_FAIL); return false; }
		CString url;
		url.Format(_T("http://%s/%s?button=%s+%u"), (LPCTSTR)s_muriIp, CString(cgi), CString(button.c_str()), (unsigned)GetTickCount());
		HINTERNET hU = InternetOpenUrl(hI, url, NULL, 0,
			INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_UI | INTERNET_FLAG_KEEP_CONNECTION, 0);
		DWORD status = 0, len = sizeof(status), idx = 0;
		bool ok = (hU != NULL);
		if (hU)
		{
			HttpQueryInfo(hU, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &len, &idx);
			// Drain the small response so the connection can be reused.
			char buf[256]; DWORD rd = 0; while (InternetReadFile(hU, buf, sizeof(buf), &rd) && rd) {}
			InternetCloseHandle(hU);
		}
		// A 404/500 is not a delivered command. status stays 0 if HttpQueryInfo failed, in
		// which case fall back to "the request went out" rather than inventing a failure.
		if (ok && status != 0 && (status < 200 || status > 299)) ok = false;
		if (ok) s_muriDiag.Format(_T("HTTP %lu  %s"), (unsigned long)status, (LPCTSTR)url);
		else if (hU) s_muriDiag.Format(_T("HTTP %lu  %s"), (unsigned long)status, (LPCTSTR)url);
		else { DWORD e = GetLastError(); s_muriDiag.Format(LS(IDS_GEN_HTTP_GET_FAIL), (unsigned long)e, (LPCTSTR)url); }
		MuriTraceNote(CString(_T("HTTP GET ")) + (ok ? _T("ok: ") : _T("FAILED: ")) + s_muriDiag);
		return ok;
	}

	// GET that returns the response body (for status queries like WebReq.CGI?button=VIDEOGEN).
	bool MuriHttpGetBody(const char* cgi, const std::string& button, CString& bodyOut)
	{
		bodyOut.Empty();
		if (s_muriIp.IsEmpty()) return false;
		HINTERNET hI = MuriInet(); if (!hI) return false;
		CString url;
		url.Format(_T("http://%s/%s?button=%s+%u"), (LPCTSTR)s_muriIp, CString(cgi), CString(button.c_str()), (unsigned)GetTickCount());
		HINTERNET hU = InternetOpenUrl(hI, url, NULL, 0,
			INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_PRAGMA_NOCACHE | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_UI | INTERNET_FLAG_KEEP_CONNECTION, 0);
		if (!hU) { CString n; n.Format(_T("HTTP GET FAILED (error %lu): %s"), (unsigned long)GetLastError(), (LPCTSTR)url); MuriTraceNote(n); return false; }
		std::string body; char buf[513]; DWORD rd = 0;
		while (InternetReadFile(hU, buf, sizeof(buf) - 1, &rd) && rd) { buf[rd] = 0; body += buf; }
		InternetCloseHandle(hU);
		bodyOut = CString(body.c_str());
		MuriTraceNote(_T("HTTP GET ") + url + _T(" -> ") + bodyOut);
		return true;
	}

	// Parse the VIDEOGEN status. The body has a first line
	//   VIDEOGEN=HEX61NUM34&HEX62NUM35&...&3840x2160@60Hz
	// (current state as HEX<cat>NUM<id> echoes + the resolution) followed by
	// human-readable lines (&HDMI &OFF &RGB(0-255) &8Bit &Disable &audio...).
	// We pick fields by CONTENT so field order doesn't matter: resolution (has 'x'
	// and '@'), colour space (contains "RGB"/"YC"), colour depth (ends in "Bit").
	bool MuriStatusSummary(CString& summaryOut)
	{
		CString body;
		if (!MuriHttpGetBody("WebReq.CGI", "VIDEOGEN", body) || body.IsEmpty()) { summaryOut.Empty(); return false; }
		CString res, cs, depth;
		int pos = 0, len = body.GetLength();
		while (pos < len)
		{
			int d = pos;
			while (d < len) { TCHAR c = body[d]; if (c == _T('&') || c == _T('\r') || c == _T('\n')) break; d++; }
			CString t = body.Mid(pos, d - pos); t.TrimLeft(); t.TrimRight();
			int eq = t.Find(_T('='));		// strip a "VIDEOGEN=" prefix on the first token
			if (eq >= 0 && t.Left(eq).CompareNoCase(_T("VIDEOGEN")) == 0) t = t.Mid(eq + 1);
			if (!t.IsEmpty())
			{
				if (res.IsEmpty()   && t.Find(_T('x')) > 0 && t.Find(_T('@')) > 0) res = t;			// e.g. 3840x2160@60Hz
				else if (cs.IsEmpty()    && (t.Find(_T("RGB")) >= 0 || t.Find(_T("YC")) >= 0)) cs = t;	// RGB(0-255) / YC 4:4:4...
				else if (depth.IsEmpty() && t.GetLength() >= 4 && t.Right(3).CompareNoCase(_T("Bit")) == 0) depth = t;	// 8Bit
			}
			pos = d + 1;
		}
		if (res.IsEmpty() && cs.IsEmpty() && depth.IsEmpty()) { summaryOut.Empty(); return false; }
		summaryOut.Empty();
		if (!res.IsEmpty())   summaryOut = res;
		if (!cs.IsEmpty())    { if (!summaryOut.IsEmpty()) summaryOut += _T(", "); summaryOut += cs; }
		if (!depth.IsEmpty()) { if (!summaryOut.IsEmpty()) summaryOut += _T(", "); summaryOut += depth; }
		return true;
	}

	// The readout's color-format line carries the signal range too, "RGB Full" / "YCbCr 4:2:2
	// Limited" (Kyle, 2026-11-19): with the Dolby Vision line the Murideo readout had ten lines in
	// a pane sized for eight. "?" alone when neither is known. Network and serial readouts alike.
	CString MuriFormatRangeValue(const CString& fmt, const CString& rng)
	{
		if (fmt == _T("?") && rng == _T("?")) return CString(_T("?"));
		return fmt + _T(" ") + rng;
	}
	// A bit depth as the readout writes it: the number, a space, "bit" ("8 bit", "10 bit", "12
	// bit"; Kyle, 2026-11-20), the way the settings dialog's depth combo names it. "?" for a depth
	// that is not known (bits <= 0).
	CString MuriDepthText(int bits)
	{
		CString s;
		if (bits > 0) s.Format(_T("%d bit"), bits); else s = _T("?");
		return s;
	}
	// And the bit depth after a comma (the separate bit-depth line used to show it): "RGB Full, 8
	// bit" (Kyle, 2026-11-20 - the readout still had nine lines in the pane sized for eight,
	// measured on the rig about half a line short; it has eight now). The depth comes as the
	// network status names it ("8Bit") or as MuriDepthText wrote it; a number followed by "Bit" is
	// written as MuriDepthText writes it, anything else as it comes. An unknown depth is "?" ("RGB
	// Full, ?"), an unknown format and range "?" ("?, 10 bit"); "?" alone when nothing is known.
	CString MuriFormatLineValue(const CString& fmt, const CString& rng, const CString& depth)
	{
		CString d = depth.IsEmpty() ? CString(_T("?")) : depth;
		if (d.GetLength() >= 4 && d.Right(3).CompareNoCase(_T("Bit")) == 0 && _ttoi(d) > 0)
			d = MuriDepthText(_ttoi(d));
		const CString fr = MuriFormatRangeValue(fmt, rng);
		if (fr == _T("?") && d == _T("?")) return CString(_T("?"));
		return fr + _T(", ") + d;
	}

	// Multi-line labeled readout (tab-separated label\tvalue) like the PGenerator panel.
	bool MuriStatusReadout(CString& out)
	{
		CString body;
		if (!MuriHttpGetBody("WebReq.CGI", "VIDEOGEN", body) || body.IsEmpty()) { out.Empty(); return false; }
		CString res, cs, depth, output, hdcp, bt2020;
		int dynMode = -1;		// HDR mode from the HEX6f echo (cat 0x6F), 0-10
		int bt2020Echo = -1;	// BT.2020 flag from the HEX70 echo (cat 0x70), 0 or 1
		int pos = 0, len = body.GetLength();
		while (pos < len)
		{
			int d = pos; while (d < len) { TCHAR c = body[d]; if (c == _T('&') || c == _T('\r') || c == _T('\n')) break; d++; }
			CString t = body.Mid(pos, d - pos); t.TrimLeft(); t.TrimRight();
			int eq = t.Find(_T('=')); if (eq >= 0 && t.Left(eq).CompareNoCase(_T("VIDEOGEN")) == 0) t = t.Mid(eq + 1);
			if (!t.IsEmpty())
			{
				if (dynMode < 0 && t.GetLength() >= 6 && t.Left(5).CompareNoCase(_T("HEX6F")) == 0)	// HDR mode command echo (cat 0x6F)
				{
					int np = t.Find(_T("NUM")); if (np < 0) np = t.Find(_T("num"));
					if (np >= 0) dynMode = _ttoi(t.Mid(np + 3));
				}
				else if (bt2020Echo < 0 && t.GetLength() >= 6 && t.Left(5).CompareNoCase(_T("HEX70")) == 0)	// BT.2020 flag command echo (cat 0x70)
				{
					int np = t.Find(_T("NUM")); if (np < 0) np = t.Find(_T("num"));
					if (np >= 0) bt2020Echo = _ttoi(t.Mid(np + 3));
				}
				else if (res.IsEmpty() && t.Find(_T('@')) >= 0) res = t;		// resolution is the only field with '@'
				else if (cs.IsEmpty() && (t.Find(_T("RGB")) >= 0 || t.Find(_T("YC")) >= 0)) cs = t;
				else if (depth.IsEmpty() && t.GetLength() >= 4 && t.Right(3).CompareNoCase(_T("Bit")) == 0) depth = t;
				else if (output.IsEmpty() && (t.CompareNoCase(_T("HDMI")) == 0 || t.CompareNoCase(_T("DVI")) == 0)) output = t;
				else if (hdcp.IsEmpty() && (t.CompareNoCase(_T("ON")) == 0 || t.CompareNoCase(_T("OFF")) == 0)) hdcp = t;
				else if (bt2020.IsEmpty() && (t.CompareNoCase(_T("Enable")) == 0 || t.CompareNoCase(_T("Disable")) == 0)) bt2020 = t;
			}
			pos = d + 1;
		}
		if (res.IsEmpty() && cs.IsEmpty()) { out.Empty(); return false; }
		// Report the chroma subsampling, not just "YCbCr". 4:2:2 halves and 4:2:0 quarters
		// the chroma resolution, which changes what a meter reads off a colour patch - the
		// DVDO panel warns about exactly this. The device names it in the field itself
		// (e.g. "YC444(16-235)"), so it costs nothing to keep.
		CString fmt = (cs.Find(_T("RGB")) >= 0) ? _T("RGB")
		            : (cs.Find(_T("444")) >= 0) ? _T("YCbCr 4:4:4")
		            : (cs.Find(_T("422")) >= 0) ? _T("YCbCr 4:2:2")
		            : (cs.Find(_T("420")) >= 0) ? _T("YCbCr 4:2:0")
		            : (cs.Find(_T("YC"))  >= 0) ? _T("YCbCr") : _T("?");
		CString rng = (cs.Find(_T("0-255")) >= 0) ? _T("Full") : (cs.Find(_T("16-235")) >= 0 ? _T("Limited") : _T("?"));
		// Dynamic range comes from the HDR-mode field (HEX6f), cat 0x6F. The device takes
		// 0-10: SDR, HDR10, HLG and eight user-defined slots (VIDEOGEN_HDR_TABLE lists them
		// as HDR Custom 1-8). Reporting "?" for a device sitting in one of those is worse
		// than useless in a status panel.
		CString dyn;
		if      (dynMode == 0) dyn = _T("SDR");
		else if (dynMode == 1) dyn = _T("HDR10");
		else if (dynMode == 2) dyn = _T("HLG");
		else if (dynMode >= 3 && dynMode <= 10) dyn.Format(_T("Custom %d"), dynMode - 2);
		else dyn = _T("?");
		// Colour space = the gamut, from the BT.2020 field (Disable = BT.709, Enable = BT.2020).
		// The HEX70 echo is the value the device holds; the Enable/Disable text of the same page
		// still read Disable right after a 0x70 = 1 command (rig 2026-11-21: echo HEX70NUM1 and
		// "Disable" in one reply, so the pane said BT.709 after an Apply that set BT.2020). The
		// echo decides; the text is the fallback for a page without it.
		CString colorSpace = (bt2020Echo == 1) ? _T("BT.2020") : (bt2020Echo == 0) ? _T("BT.709")
		                   : (bt2020.CompareNoCase(_T("Enable")) == 0) ? _T("BT.2020") : (bt2020.CompareNoCase(_T("Disable")) == 0) ? _T("BT.709") : _T("?");
		#define MURI_LINE(lbl,val) out += (lbl) + _T("\t") + (val.IsEmpty()?CString(_T("?")):val) + _T("\r\n")
		out.Empty();
		out += (LS(IDS_GEN_DYNAMIC_RANGE) + _T("\t")) + dyn + _T("\r\n");
		MURI_LINE(LS(IDS_GEN_RESOLUTION),   res);
		out += (LS(IDS_GEN_COLOR_SPACE) + _T("\t"))  + colorSpace + _T("\r\n");
		out += (LS(IDS_GEN_COLOR_FORMAT) + _T("\t")) + MuriFormatLineValue(fmt, rng, depth) + _T("\r\n");
		MURI_LINE(LS(IDS_GEN_LBL_OUTPUT),       output);
		out += CString(_T("HDCP\t")) + (hdcp.IsEmpty()?CString(_T("?")):hdcp);
		#undef MURI_LINE
		return true;
	}

	// ---- serial transport (binary UART protocol, per official API) ----
	bool MuriSerialOpen(const CString& comPort)
	{
		CSingleLock lock ( &s_genSerialLock, TRUE );
		// Same rule as DvdoOpen: a differing comPort does not switch the transport here.
		if (s_muriOpen) return true;
		if (comPort.IsEmpty()) { s_muriDiag = LS(IDS_GEN_NO_COM_SELECTED); return false; }
		// Same reason as the DVDO path: s_muriDiag carries the error, and a modal box on
		// the query worker would wedge the UI behind s_genSerialLock.
		s_muriPort.m_bQuiet = TRUE;
		if (!s_muriPort.OpenPort(comPort))
		{
			DWORD e = GetLastError();
			s_muriDiag.Format(LS(IDS_GEN_MURI_OPEN_FAIL), (LPCTSTR)comPort, (unsigned long)e);
			return false;
		}
		if (!s_muriPort.ConfigurePort(MURI_BAUD, 8, FALSE, NOPARITY, ONESTOPBIT) ||
		    !s_muriPort.SetCommunicationTimeouts(20, 0, 80, 0, 300))
		{
			// CSerialCom closed the handle on failure - leave s_muriOpen false, don't double-close.
			s_muriDiag.Format(LS(IDS_GEN_MURI_CONFIG_FAIL), (LPCTSTR)comPort, (unsigned long)MURI_BAUD);
			return false;
		}
		PurgeComm(s_muriPort.hComm, PURGE_RXCLEAR | PURGE_TXCLEAR);
		s_muriOpen = true;
		s_muriOpenPort = comPort;
		s_muriDiag.Format(LS(IDS_GEN_MURI_OPENED), (LPCTSTR)comPort, (unsigned long)MURI_BAUD);
		// A run-end black owed to this port (see s_muriOwedBlack): send it now, as DvdoOpen does.
		// It is the frame the run's own closing black would have been - same model, depth and
		// color-space byte, and the black of that run's pattern range - so it changes nothing
		// about the device's format. A frame goes out on the serial transport only when
		// s_muriUseNet is off, which is how every caller arrives here (MuriConnect).
		if (s_muriOwedBlack && !s_muriUseNet && s_muriOwedModel == s_muriModel && s_muriOwedPort.CompareNoCase(comPort) == 0)
		{
			s_muriOwedBlack = false; s_muriOwedPort.Empty();	// one attempt per failure, never a loop
			const int k8 = DolbyVisionTunnel::MurideoBlackCode(s_muriOwedLim, 0);
			const int k  = DolbyVisionTunnel::MurideoBlackCode(s_muriOwedLim, s_muriOwedDepth);
			const bool shown = (s_muriModel == 1) ? SixGCmdRgbTriplet(k8, k8, k8, k8, k8, k8, 100)
												  : MuriCmdRgbTriplet(k, k, k, k, k, k, 100, s_muriOwedDepth, s_muriOwedCs);
			if (!s_muriOpen) return false;		// the write failed and released the port
			if (shown) s_muriPatchUp = false;
			s_muriDiag.Format(LS(IDS_GEN_MURI_OPENED), (LPCTSTR)comPort, (unsigned long)MURI_BAUD);
		}
		// The same for a Dolby Vision run-end black that did not go out (MuriDvOwedBlackAtOpen).
		if (!s_muriUseNet)
		{
			if (!MuriDvOwedBlackAtOpen()) return false;		// a write failed and released the port
			s_muriDiag.Format(LS(IDS_GEN_MURI_OPENED), (LPCTSTR)comPort, (unsigned long)MURI_BAUD);
		}
		return true;
	}
	// See DvdoActivePort. For the network transport the live address is s_muriIp, which only
	// an explicit establish replaces - so Closing the dialog cannot redirect a live session.
	CString MuriActivePort() { return s_muriOpen ? s_muriOpenPort : CString(); }
	CString MuriActiveIp()   { return s_muriIp; }

	void MuriClose() { CSingleLock lock ( &s_genSerialLock, TRUE ); if (s_muriOpen) { FlushFileBuffers(s_muriPort.hComm); Sleep(40); s_muriPort.ClosePort(); s_muriOpen = false; s_muriOpenPort.Empty(); } }

	// Traffic recorded in the device transcript (Tools/DeviceTranscript.h, whose [Debug]
	// DeviceTranscript switch governs all of it). The SIX-G, unverified on hardware, is always
	// recorded. The SEVEN-G only on request - [Debug] DeviceTranscriptSevenG=1, off by default,
	// read once - since it is a verified device that sends a frame per patch (R7: the rig
	// session of 2026-11-17 could not be diagnosed without it). Both transports are recorded:
	// serial frames, raw-TCP sends and transfers with the time the connection stayed open,
	// the HTTP GETs of the network transport, and each Dolby Vision SET's result.
	bool MuriTraceOn()
	{
		if (s_muriModel == 1) return true;
		static const bool sevenG = GetConfig()->GetProfileInt("Debug", "DeviceTranscriptSevenG", 0) != 0;
		return sevenG;
	}
	const char* MuriTraceName() { return (s_muriModel == 1) ? "SIX-G" : "SEVEN-G"; }
	void MuriTrace(const char* dir, const std::string& bytes)
	{
		if (MuriTraceOn()) DeviceTranscriptBytes(MuriTraceName(), dir, bytes);
	}
	void MuriTraceNote(const CString& text)
	{
		if (MuriTraceOn()) DeviceTranscriptNote(MuriTraceName(), (LPCSTR)text);
	}

	// ---- binary UART protocol (official SEVEN-G UART API) --------------------
	// Frame:  AA 00 00 <LEN> 00 00 00 <KWlo> <KWhi> <data...> <CKSUM>
	//   LEN   = 5 + data length (3 reserved bytes + 2 keyword bytes + data)
	//   keyword is the command code, low byte first (0x008C=RGB triplet,
	//   0x0061=timing, 0x0062=pattern, 0x0063=colour space, 0x78FB=IRE window)
	//   CKSUM = (0x100 - sum(every byte AA..last data)) & 0xFF  (CheckSum8 2s-comp)
	// Verified against three worked examples in the manual (timing/colourspace,
	// IRE window, and the 15-byte RGB triplet). Header AA = PC->device.
	// The bytes come from DolbyVisionTunnel::MurideoFrame (libHCFR), which T55 checks against
	// the document's worked examples. Data longer than the one-byte LEN allows (250 bytes)
	// gives an empty frame; no command HCFR sends comes near it.
	std::string MuriBuildFrame(int keyword, const std::vector<BYTE>& data)
	{
		unsigned char f[10 + 250];
		const int n = DolbyVisionTunnel::MurideoFrame(keyword, data.empty() ? NULL : &data[0],
			(int)data.size(), f, (int)sizeof(f));
		return (n > 0) ? std::string((const char*)f, (size_t)n) : std::string();
	}

	bool MuriSerialWriteRaw(const std::string& bytes)
	{
		if (!s_muriOpen || bytes.empty()) return false;		// empty = a frame MuriBuildFrame refused
		MuriTrace("TX", bytes);
		for (size_t i = 0; i < bytes.size(); ++i)
			if (!s_muriPort.WriteByte((BYTE)bytes[i]))
			{
				// The write failed, so the port is no longer usable - the cable is out, or the
				// driver went away. Unlike the SetCommTimeouts paths in MuriSerialXfer, a failed
				// WriteByte does NOT close the handle (CSerialCom::WriteByte just returns false),
				// so leaving s_muriOpen set would keep every later operation writing into a dead
				// handle AND keep the COM port locked against other applications. MuriSerialOpen
				// reuses an open port without revalidating it, and MuriConnect only forces a close
				// when a DIFFERENT port is chosen - so without this, the state cleared only by
				// selecting another port and coming back.
				MuriClose();
				return false;
			}
		FlushFileBuffers(s_muriPort.hComm);
		// Same pacing as the TCP path: give the device time to process/render before the
		// next command or the sensor read. Tunable via Debug/MuriSendLingerMs.
		static DWORD lingerMs = (DWORD)GetConfig()->GetProfileInt("Debug", "MuriSendLingerMs", 300);
		Sleep(lingerMs);
		return true;
	}

	// Serial write + read reply (for read commands: EDID, status, connection test). Reads
	// until the stream stops (per the temporarily-widened read timeout) or wantBytes arrive,
	// or - with ackKeyword >= 0 - the acknowledgment of that set command has arrived.
	bool MuriSerialXfer(const std::string& sendBytes, std::string& replyOut, size_t wantBytes, int ackKeyword = -1)
	{
		replyOut.clear();
		if (!s_muriOpen || sendBytes.empty()) return false;
		PurgeComm(s_muriPort.hComm, PURGE_RXCLEAR);
		MuriTrace("TX", sendBytes);
		for (size_t i = 0; i < sendBytes.size(); ++i)
			if (!s_muriPort.WriteByte((BYTE)sendBytes[i]))
				{ MuriClose(); return false; }	// see MuriSerialWriteRaw
		FlushFileBuffers(s_muriPort.hComm);
		// Same mid-session guard as DvdoQuery: a failed SetCommTimeouts means
		// CSerialCom closed the handle (device unplugged) - mark closed and bail.
		if (!s_muriPort.SetCommunicationTimeouts(40, 0, 700, 0, 300))	// wait for a possibly-lagging reply
		{ s_muriOpen = false; return false; }
		BYTE b;
		while (replyOut.size() < wantBytes && s_muriPort.ReadByte(b))
		{
			replyOut.push_back((char)b);
			if (ackKeyword >= 0 && replyOut.size() >= 13 && DolbyVisionTunnel::MurideoFindAck(
					(const unsigned char*)replyOut.data(), (int)replyOut.size(), ackKeyword) >= 0)
				break;
		}
		if (!s_muriPort.SetCommunicationTimeouts(20, 0, 80, 0, 300))	// restore send-oriented timeouts
		{ s_muriOpen = false; return false; }
		MuriTrace("RX", replyOut);
		return !replyOut.empty();
	}

	// Raw-TCP send to the device's API port. Non-blocking connect with a 3s cap so a
	// wrong IP/port can't stall the measurement loop (same rationale as HTTP DIRECT).
	bool MuriTcpSendRaw(const std::string& bytes)
	{
		if (bytes.empty()) return false;
		if (s_muriIp.IsEmpty()) { s_muriDiag = LS(IDS_GEN_NO_IP_SET); return false; }
		MuriTrace("TX", bytes);
		const DWORD traceT0 = GetTickCount();
		static bool wsaInit = false;
		if (!wsaInit) { WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w) != 0) { s_muriDiag = LS(IDS_GEN_WSASTARTUP_FAIL); return false; } wsaInit = true; }
		SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (s == INVALID_SOCKET) { s_muriDiag = LS(IDS_GEN_SOCKET_FAIL); return false; }
		sockaddr_in a; memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET; a.sin_port = htons((u_short)s_muriTcpPort);
		if (InetPtonA(AF_INET, (LPCSTR)CStringA(s_muriIp), &a.sin_addr) != 1)
		{	// a malformed address used to become INADDR_NONE and surface as an unreachable
			// device three seconds later; say what it actually is.
			closesocket(s);
			s_muriDiag.Format(LS(IDS_GEN_MURI_BAD_IP), (LPCTSTR)s_muriIp);
			return false;
		}
		u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);				// non-blocking for timed connect
		connect(s, (sockaddr*)&a, sizeof(a));
		fd_set wf; FD_ZERO(&wf); FD_SET(s, &wf);
		timeval tv; tv.tv_sec = 3; tv.tv_usec = 0;
		bool ok = false;
		if (select(0, NULL, &wf, NULL, &tv) > 0)
		{
			int err = 0, el = sizeof(err);
			getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &el);
			if (err == 0)
			{
				nb = 0; ioctlsocket(s, FIONBIO, &nb);
				DWORD to = 3000;
				setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&to, sizeof(to));
				int sent = send(s, bytes.data(), (int)bytes.size(), 0);
				ok = (sent == (int)bytes.size());
				if (ok)
				{
					// Keep the socket open a FIXED spell after sending, then close. The device
					// only applies the command if the connection lingers until it has read and
					// rendered the frame (verified on hardware): an immediate close truncates it.
					// A recv-based wait is unreliable - bytes arrive on port 23 at random times,
					// so recv returns early and the command is randomly dropped/late (seen as the
					// display lagging HCFR by 2-3 patches, differently each run). A fixed settle
					// both guarantees delivery and paces the loop so the read lands on a stable
					// display. Tunable via Debug/MuriSendLingerMs; read once.
					static DWORD lingerMs = (DWORD)GetConfig()->GetProfileInt("Debug", "MuriSendLingerMs", 300);
					Sleep(lingerMs);
				}
			}
		}
		if (ok) s_muriDiag.Format(LS(IDS_GEN_TCP_SENT), (int)bytes.size(), (LPCTSTR)s_muriIp, s_muriTcpPort);
		else    s_muriDiag.Format(LS(IDS_GEN_TCP_SEND_FAIL), (LPCTSTR)s_muriIp, s_muriTcpPort);
		closesocket(s);
		{ CString n; n.Format(_T("tcp send %s, connection %lu ms"), ok ? _T("ok") : _T("FAILED"), (unsigned long)(GetTickCount() - traceT0)); MuriTraceNote(n); }
		return ok;
	}

	// Like MuriTcpSendRaw but keeps the reply (for read commands such as EDID, which
	// answer with an 0xAB frame carrying the data). Non-blocking connect (3s), then drain
	// the reply until a short read-timeout or 'wantBytes' arrive - or, with replyKeyword
	// >= 0, until the complete reply frame for that read keyword has arrived, or with
	// ackKeyword >= 0 the acknowledgment of that set command (the device may send other
	// bytes first; the wanted frame is looked for before the byte cap applies).
	// totalMs > 0 bounds the whole read in time as well as in bytes; minOpenMs > 0 keeps the
	// connection open at least that long after the send (the linger MuriTcpSendRaw gives every
	// command); *sentOut says the bytes went out.
	bool MuriTcpXfer(const std::string& sendBytes, std::string& replyOut, int readTimeoutMs, size_t wantBytes, int replyKeyword = -1, int ackKeyword = -1,
		int totalMs = 0, int minOpenMs = 0, bool* sentOut = NULL)
	{
		replyOut.clear();
		if (sentOut) *sentOut = false;
		if (sendBytes.empty()) return false;
		if (s_muriIp.IsEmpty()) { s_muriDiag = LS(IDS_GEN_NO_IP_SET); return false; }
		MuriTrace("TX", sendBytes);
		const DWORD traceT0 = GetTickCount();
		static bool wsaInit = false;
		if (!wsaInit) { WSADATA w; if (WSAStartup(MAKEWORD(2, 2), &w) != 0) { s_muriDiag = LS(IDS_GEN_WSASTARTUP_FAIL); return false; } wsaInit = true; }
		SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (s == INVALID_SOCKET) { s_muriDiag = LS(IDS_GEN_SOCKET_FAIL); return false; }
		sockaddr_in a; memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET; a.sin_port = htons((u_short)s_muriTcpPort);
		if (InetPtonA(AF_INET, (LPCSTR)CStringA(s_muriIp), &a.sin_addr) != 1)
		{	// a malformed address used to become INADDR_NONE and surface as an unreachable
			// device three seconds later; say what it actually is.
			closesocket(s);
			s_muriDiag.Format(LS(IDS_GEN_MURI_BAD_IP), (LPCTSTR)s_muriIp);
			return false;
		}
		u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
		connect(s, (sockaddr*)&a, sizeof(a));
		fd_set wf; FD_ZERO(&wf); FD_SET(s, &wf);
		timeval tv; tv.tv_sec = 3; tv.tv_usec = 0;
		bool ok = false;
		if (select(0, NULL, &wf, NULL, &tv) > 0)
		{
			int err = 0, el = sizeof(err);
			getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &el);
			if (err == 0)
			{
				nb = 0; ioctlsocket(s, FIONBIO, &nb);
				DWORD to = 3000; setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char*)&to, sizeof(to));
				if (send(s, sendBytes.data(), (int)sendBytes.size(), 0) == (int)sendBytes.size())
				{
					if (sentOut) *sentOut = true;
					const DWORD t0 = GetTickCount();
					DWORD rto = (DWORD)readTimeoutMs; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char*)&rto, sizeof(rto));
					char rb[600];
					for (;;)
					{
						if (totalMs > 0)
						{
							// select() on the time left (Winsock may pad a short SO_RCVTIMEO),
							// so a command with no reply holds the connection totalMs, not longer.
							const DWORD el = GetTickCount() - t0;
							if (el >= (DWORD)totalMs) break;
							DWORD left = (DWORD)totalMs - el;
							if (readTimeoutMs > 0 && left > (DWORD)readTimeoutMs) left = (DWORD)readTimeoutMs;
							fd_set rf; FD_ZERO(&rf); FD_SET(s, &rf);
							timeval tl; tl.tv_sec = (long)(left / 1000); tl.tv_usec = (long)((left % 1000) * 1000);
							if (select(0, &rf, NULL, NULL, &tl) <= 0) break;
						}
						int n = recv(s, rb, sizeof(rb), 0);
						if (n <= 0) break;
						replyOut.append(rb, n);
						int at = 0, len = 0;
						if (replyKeyword >= 0 && DolbyVisionTunnel::MurideoFindReply(
								(const unsigned char*)replyOut.data(), (int)replyOut.size(), replyKeyword, &at, &len))
							break;
						if (ackKeyword >= 0 && DolbyVisionTunnel::MurideoFindAck(
								(const unsigned char*)replyOut.data(), (int)replyOut.size(), ackKeyword) >= 0)
							break;
						if (replyOut.size() >= wantBytes) break;
					}
					ok = !replyOut.empty();
					const DWORD open = GetTickCount() - t0;
					if (minOpenMs > 0 && open < (DWORD)minOpenMs) Sleep((DWORD)minOpenMs - open);
				}
			}
		}
		closesocket(s);
		MuriTrace("RX", replyOut);
		{ CString n; n.Format(_T("tcp transfer: %s, %d reply bytes, connection %lu ms"), ok ? _T("reply") : _T("no reply"),
			(int)replyOut.size(), (unsigned long)(GetTickCount() - traceT0)); MuriTraceNote(n); }
		return ok;
	}

	// Read the connected sink's EDID (keyword 0xB838). The reply embeds the raw EDID,
	// which always starts with the fixed header 00 FF FF FF FF FF FF 00 - locate that and
	// take up to 256 bytes (base block + first extension). Network transport only.
	bool MuriReadEdidBytes(std::vector<BYTE>& out)
	{
		out.clear();
		std::string frame = MuriBuildFrame(0xB838, std::vector<BYTE>(1, 0x01)), reply;
		bool got = s_muriUseNet ? MuriTcpXfer(frame, reply, 2000, 300) : MuriSerialXfer(frame, reply, 400);
		if (!got) { s_muriDiag = LS(IDS_GEN_NO_REPLY); return false; }
		static const BYTE hdr[8] = { 0x00,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0x00 };
		size_t idx = std::string::npos;
		for (size_t i = 0; i + 8 <= reply.size(); ++i)
		{
			bool m = true; for (int j = 0; j < 8; ++j) if ((BYTE)reply[i + j] != hdr[j]) { m = false; break; }
			if (m) { idx = i; break; }
		}
		if (idx == std::string::npos) { s_muriDiag = LS(IDS_GEN_NO_EDID); return false; }
		size_t n = min((size_t)256, reply.size() - idx);
		out.assign((const BYTE*)reply.data() + idx, (const BYTE*)reply.data() + idx + n);
		return out.size() >= 128;
	}

	// VIC (CTA-861) -> readable "WxH{p|i} @ R Hz  AR". Unknown VICs print as "VIC n".
	CString MuriVicStr(int vic)
	{
		static const struct { int vic, w, h; char prog; int hz; const char* ar; } t[] = {
			{1,640,480,'p',60,"4:3"},{2,720,480,'p',60,"4:3"},{3,720,480,'p',60,"16:9"},{4,1280,720,'p',60,"16:9"},
			{5,1920,1080,'i',60,"16:9"},{16,1920,1080,'p',60,"16:9"},{17,720,576,'p',50,"4:3"},{18,720,576,'p',50,"16:9"},
			{19,1280,720,'p',50,"16:9"},{20,1920,1080,'i',50,"16:9"},{31,1920,1080,'p',50,"16:9"},{32,1920,1080,'p',24,"16:9"},
			{33,1920,1080,'p',25,"16:9"},{34,1920,1080,'p',30,"16:9"},{93,3840,2160,'p',24,"16:9"},{94,3840,2160,'p',25,"16:9"},
			{95,3840,2160,'p',30,"16:9"},{96,3840,2160,'p',50,"16:9"},{97,3840,2160,'p',60,"16:9"},
		};
		for (int i = 0; i < (int)(sizeof(t) / sizeof(t[0])); ++i)
			if (t[i].vic == vic)
			{
				CString ar(t[i].ar), s;
				s.Format(_T("%dx%d%s @ %d Hz  %s"), t[i].w, t[i].h, t[i].prog == 'i' ? _T("i") : _T("p"), t[i].hz, (LPCTSTR)ar);
				return s;
			}
		CString s; s.Format(_T("VIC %d"), vic); return s;
	}

	// 18-byte Detailed Timing Descriptor -> "WxH @ R Hz"; false if it's a monitor descriptor (pclk 0).
	bool MuriDtdStr(const BYTE* d, CString& out)
	{
		int pclk = (d[0] | (d[1] << 8)) * 10;	// kHz
		if (pclk == 0) return false;
		int ha = d[2] | ((d[4] >> 4) << 8), hb = d[3] | ((d[4] & 0xF) << 8);
		int va = d[5] | ((d[7] >> 4) << 8), vb = d[6] | ((d[7] & 0xF) << 8);
		int ht = ha + hb, vt = va + vb; bool il = (d[17] & 0x80) != 0;
		double hz = (ht && vt) ? (double)pclk * 1000.0 / ((double)ht * vt) : 0;
		if (il) hz *= 2;
		out.Format(_T("%dx%d @ %d Hz"), ha, va, (int)(hz + 0.5));
		return true;
	}

	// Decode the sink EDID into a full General / Video / Audio report (Murideo web-UI parity).
	CString MuriParseEdid(const std::vector<BYTE>& e)
	{
		CString s;
		int v = (e[8] << 8) | e[9];
		TCHAR mfr[4] = { (TCHAR)(((v >> 10) & 31) + 64), (TCHAR)(((v >> 5) & 31) + 64), (TCHAR)((v & 31) + 64), 0 };
		int ver = e[18], rev = e[19];
		CString name;
		for (int off = 54; off <= 108; off += 18)
			if (e[off] == 0 && e[off + 1] == 0 && e[off + 2] == 0 && e[off + 3] == 0xFC && name.IsEmpty())
			{
				char nm[16]; int k = 0;
				for (int j = 5; j < 18; ++j) { char c = (char)e[off + j]; if (c == '\n' || c == 0) break; nm[k++] = c; }
				nm[k] = 0; name = CString(nm); name.TrimRight();
			}
		s += _T("=== GENERAL ===\r\n");
		s.AppendFormat(_T("Manufacturer          %s\r\n"), mfr);
		s.AppendFormat(_T("Product Code          %d\r\n"), e[10] | (e[11] << 8));
		s.AppendFormat(_T("Display Product Name  %s\r\n"), name.IsEmpty() ? _T("-") : (LPCTSTR)name);
		s.AppendFormat(_T("Video Interface       %s\r\n"), (e[20] & 0x80) ? _T("Digital") : _T("Analog"));
		if ((ver > 1 || rev >= 4) && (e[20] & 0x80))
		{
			static const TCHAR* dd[] = { _T("Reserved"),_T("6"),_T("8"),_T("10"),_T("12"),_T("14"),_T("16"),_T("?") };
			s.AppendFormat(_T("Color Bit Depth       %s bpc\r\n"), dd[(e[20] >> 4) & 7]);
		}
		else
			s.AppendFormat(_T("Color Bit Depth       Reserved (EDID %d.%d)\r\n"), ver, rev);
		for (int off = 54; off <= 108; off += 18)
			if (e[off] == 0 && e[off + 1] == 0 && e[off + 2] == 0 && e[off + 3] == 0xFD)
			{
				s.AppendFormat(_T("Vertical Rate         %d-%d Hz\r\n"), e[off + 5], e[off + 6]);
				s.AppendFormat(_T("Horizontal Rate       %d-%d kHz\r\n"), e[off + 7], e[off + 8]);
				s.AppendFormat(_T("Maximum Pixel Clock   %d MHz\r\n"), e[off + 9] * 10);
			}

		std::vector<int> svdVic, svdNat;
		std::vector<CString> hdmi4k, y420, extDtds, sads;
		CString extSupp, deepColor, hdr, colorim, three_d = _T("not supported");
		int nativeCount = 0, dtdOff = 0;
		if (e.size() >= 256 && e[128] == 0x02)		// CEA-861 extension
		{
			const BYTE* x = &e[128];
			dtdOff = x[2];
			if (dtdOff > 127) dtdOff = 127;		// offset within the 128-byte extension; a bogus
												// device value must not push either walk out of bounds
			nativeCount = x[3] & 0x0F;
			if (x[3] & 0x40) extSupp += _T("Base Audio, ");
			if (x[3] & 0x20) extSupp += _T("YCbCr 4:4:4, ");
			if (x[3] & 0x10) extSupp += _T("YCbCr 4:2:2, ");
			int i = 4;
			while (i < dtdOff && i < 128)
			{
				int tag = (x[i] >> 5) & 7, ln = x[i] & 0x1F; const BYTE* body = &x[i + 1];
				if (i + 1 + ln > 128) break;	// block body would run past the 128-byte extension
												// (device-supplied len); stop rather than read e[256+]
				if (tag == 2)			// Short Video Descriptors
				{
					for (int k = 0; k < ln; ++k) { int b = body[k]; if (b >= 129 && b <= 192) { svdVic.push_back(b - 128); svdNat.push_back(1); } else { svdVic.push_back(b & 0x7F); svdNat.push_back(0); } }
				}
				else if (tag == 1)		// Short Audio Descriptors
				{
					for (int k = 0; k + 3 <= ln; k += 3)
					{
						int fmt = (body[k] >> 3) & 0xF, ch = (body[k] & 7) + 1;
						static const TCHAR* fn[] = { _T("?"),_T("LPCM"),_T("AC-3"),_T("MPEG-1"),_T("MP3"),_T("MPEG-2"),_T("AAC"),_T("DTS"),_T("ATRAC"),_T("DSD"),_T("E-AC-3"),_T("DTS-HD"),_T("MLP/TrueHD"),_T("DST"),_T("WMA Pro") };
						CString rates; const int rm[] = { 0x40,0x20,0x10,0x08,0x04,0x02,0x01 }; const TCHAR* rn[] = { _T("192"),_T("176.4"),_T("96"),_T("88.2"),_T("48"),_T("44.1"),_T("32") };
						for (int r = 0; r < 7; ++r) if (body[k + 1] & rm[r]) { if (!rates.IsEmpty()) rates += _T(", "); rates += rn[r]; }
						CString sad;
						sad.AppendFormat(_T("Format                %s\r\n"), (fmt >= 0 && fmt <= 14) ? fn[fmt] : _T("?"));
						sad.AppendFormat(_T("Channels              %d\r\n"), ch);
						sad.AppendFormat(_T("Sample Rates          %s kHz\r\n"), (LPCTSTR)rates);
						if (fmt == 1)
						{
							CString bits; const int bmk[] = { 0x04,0x02,0x01 }; const TCHAR* bn[] = { _T("24"),_T("20"),_T("16") };
							for (int b2 = 0; b2 < 3; ++b2) if (body[k + 2] & bmk[b2]) { if (!bits.IsEmpty()) bits += _T(", "); bits += bn[b2]; }
							sad.AppendFormat(_T("Sample Bits           %s bit\r\n"), (LPCTSTR)bits);
						}
						sads.push_back(sad);
					}
				}
				else if (tag == 3 && ln >= 6 && body[0] == 0x03 && body[1] == 0x0C && body[2] == 0x00)	// HDMI VSDB
				{
					if (body[5] & 0x20) deepColor += _T("36-bit, ");
					if (body[5] & 0x10) deepColor += _T("30-bit, ");
					if (body[5] & 0x08) deepColor += _T("YCbCr444, ");
					if (ln >= 8)
					{
						int lat = body[7], idx = 8;
						if (lat & 0x80) idx += 2;
						if (lat & 0x40) idx += 2;
						if ((lat & 0x20) && ln > idx + 1)		// HDMI_Video_present
						{
							if (body[idx] & 0x80) three_d = _T("supported");
							int hvl = (body[idx + 1] >> 5) & 7; idx += 2;
							static const TCHAR* HV[] = { _T("-"),_T("3840x2160 @ 30 Hz"),_T("3840x2160 @ 25 Hz"),_T("3840x2160 @ 24 Hz"),_T("4096x2160 @ 24 Hz") };
							for (int k = 0; k < hvl && idx + k < ln; ++k)
							{
								int hv = body[idx + k];
								if (hv >= 1 && hv <= 4) hdmi4k.push_back(CString(HV[hv]));
								else { CString t; t.Format(_T("HDMI_VIC %d"), hv); hdmi4k.push_back(t); }
							}
						}
					}
				}
				else if (tag == 7 && ln >= 2)		// extended tag blocks
				{
					int et = body[0];
					if (et == 5)
					{
						if (body[1] & 0x80) colorim += _T("BT.2020 RGB, ");
						if (body[1] & 0x40) colorim += _T("BT.2020 YCC, ");
						if (body[1] & 0x20) colorim += _T("BT.2020 cYCC, ");
					}
					else if (et == 6)
					{
						if (body[1] & 0x01) hdr += _T("SDR, ");
						if (body[1] & 0x02) hdr += _T("HDR, ");
						if (body[1] & 0x04) hdr += _T("HDR10/PQ, ");
						if (body[1] & 0x08) hdr += _T("HLG, ");
					}
					else if (et == 14)		// Y420VDB: direct 4:2:0-only VICs
						for (int k = 1; k < ln; ++k) y420.push_back(MuriVicStr(body[k] & 0x7F));
					else if (et == 15)		// Y420CMDB: bitmap over the SVD list
					{
						if (ln <= 1) { for (size_t k = 0; k < svdVic.size(); ++k) y420.push_back(MuriVicStr(svdVic[k])); }
						else for (int bi = 1; bi < ln; ++bi) for (int bit = 0; bit < 8; ++bit) if (body[bi] & (1 << bit)) { size_t si = (size_t)(bi - 1) * 8 + bit; if (si < svdVic.size()) y420.push_back(MuriVicStr(svdVic[si])); }
					}
				}
				i += 1 + ln;
			}
			// dtdOff == 0 means "no DTDs" in CEA-861; only walk when it is a real offset (>= 4),
			// otherwise the loop would parse the extension header (x[0]=0x02,x[1]=0x03) as a DTD.
			if (dtdOff >= 4)
				for (int j = dtdOff; j + 18 <= 128 && (x[j] || x[j + 1]); j += 18)	// extension DTDs
				{
					CString d; if (MuriDtdStr(&x[j], d)) extDtds.push_back(d);
				}
		}
		#define MURI_TRIM2(cs) if ((cs).GetLength() >= 2 && (cs).Right(2) == _T(", ")) (cs) = (cs).Left((cs).GetLength() - 2)
		MURI_TRIM2(extSupp); MURI_TRIM2(deepColor); MURI_TRIM2(hdr); MURI_TRIM2(colorim);
		#undef MURI_TRIM2
		s.AppendFormat(_T("Native Timings        %d\r\n"), nativeCount);
		s.AppendFormat(_T("Extension Support     %s\r\n"), extSupp.IsEmpty() ? _T("-") : (LPCTSTR)extSupp);
		s.AppendFormat(_T("Deep Color            %s\r\n"), deepColor.IsEmpty() ? _T("-") : (LPCTSTR)deepColor);
		s.AppendFormat(_T("3D Video              %s\r\n"), (LPCTSTR)three_d);
		s.AppendFormat(_T("HDR                   %s\r\n"), hdr.IsEmpty() ? _T("not supported") : (LPCTSTR)(CString(_T("Supported (")) + hdr + _T(")")));
		s.AppendFormat(_T("Colorimetry           %s\r\n"), colorim.IsEmpty() ? _T("-") : (LPCTSTR)colorim);
		if (!hdmi4k.empty()) { s += _T("Extended Resolution (4Kx2K)\r\n"); for (size_t k = 0; k < hdmi4k.size(); ++k) s += _T("  ") + hdmi4k[k] + _T("\r\n"); }
		if (!y420.empty())   { s += _T("YCbCr 4:2:0 (Y420CMDB)\r\n"); for (size_t k = 0; k < y420.size(); ++k) s += _T("  ") + y420[k] + _T("\r\n"); }

		s += _T("\r\n=== VIDEO ===\r\n");
		const TCHAR* dl[] = { _T("Preferred Timing      "), _T("Detailed Timing       ") };
		int di = 0;
		for (int off = 54; off <= 72; off += 18)
		{
			CString d; if (MuriDtdStr(&e[off], d) && di < 2) { s.AppendFormat(_T("%s%s\r\n"), dl[di], (LPCTSTR)d); di++; }
		}
		for (size_t k = 0; k < extDtds.size(); ++k) s.AppendFormat(_T("Ext Detailed Timing %d  %s\r\n"), (int)k + 1, (LPCTSTR)extDtds[k]);
		if (!svdVic.empty())
		{
			s += _T("Short Video Descriptors\r\n");
			for (size_t k = 0; k < svdVic.size(); ++k) s += _T("  ") + MuriVicStr(svdVic[k]) + (svdNat[k] ? CString(_T("  Native")) : CString(_T(""))) + _T("\r\n");
		}

		s += _T("\r\n=== AUDIO ===\r\n");
		if (sads.empty()) s += _T("(none)\r\n");
		else for (size_t k = 0; k < sads.size(); ++k) { if (k) s += _T("\r\n"); s += sads[k]; }
		return s;
	}

	// Send a binary frame over the active transport (serial now; raw-TCP on network).
	bool MuriSendFrame(int keyword, const std::vector<BYTE>& data)
	{
		std::string f = MuriBuildFrame(keyword, data);
		return s_muriUseNet ? MuriTcpSendRaw(f) : MuriSerialWriteRaw(f);
	}

	// 0x008C "10/12bit RGB triplet": foreground + background RGB (16-bit little-endian
	// each), window size %, colour depth (0=8/1=10/2=12 bit), colour space. This is the
	// arbitrary-colour patch command for calibration.
	//
	// The last byte is the SAME colour-space register cat 99 writes, on the same enum:
	// 0=RGB full, 1=RGB limited, 2=YC444, 3=YC422, 4=YC420. It is NOT a two-value range flag,
	// whatever the UART document's table says. Measured 2026-08-28: with the device applied to
	// YC444 (cat 99 = 2), a patch sent this byte as 1 and the device read back as RGB limited -
	// which IS cat-99 id 1. A byte that can move the register to 1 is writing the register, so
	// it takes the register's whole enum. Passing the configured id therefore makes each patch
	// RE-ASSERT the applied colour space instead of dropping the device to RGB for the sweep.
	bool MuriCmdRgbTriplet(int r, int g, int b, int bgR, int bgG, int bgB, int size, int depth, int csId)
	{
		std::vector<BYTE> d;
		const int v[6] = { r, g, b, bgR, bgG, bgB };
		for (int i = 0; i < 6; ++i) { d.push_back((BYTE)(v[i] & 0xFF)); d.push_back((BYTE)((v[i] >> 8) & 0xFF)); }
		// Clamp: csId reaches here from an INI value that nothing else validates, and the cast
		// below would turn 300 into 44 or -1 into 255 - a garbage colour space on every patch.
		if (csId < 0 || csId > 4) csId = 0;
		d.push_back((BYTE)size); d.push_back((BYTE)depth); d.push_back((BYTE)csId);
		return MuriSendFrame(0x008C, d);
	}

	// SIX-G (Murideo SG01H-40G-S04 UART CMD V0.33). Every settings command (keyword < 0x8000)
	// is acknowledged with  AB 00 00 08 00 00 00 FF FF <kwlo> <kwhi> <status> <cksum>,  status
	// 0 = executed, 1 = checksum error, 2 = invalid command, 3 = failed to execute, 4 = invalid
	// in the current working mode (Table-3). A refusal fails the send. A missing acknowledgment
	// is recorded but not treated as a failure: nothing yet shows that every firmware answers,
	// and refusing every patch on that guess would make the generator unusable where the rest
	// of the protocol is right.
	bool SixGSendAcked(int keyword, const std::vector<BYTE>& data)
	{
		std::string reply;
		MuriSerialXfer(MuriBuildFrame(keyword, data), reply, 13);
		if (!s_muriOpen) return false;		// the write failed and MuriSerialXfer released the port
		const BYTE lo = (BYTE)(keyword & 0xFF), hi = (BYTE)((keyword >> 8) & 0xFF);
		int status = -1;
		for (size_t k = 0; k + 12 <= reply.size(); ++k)
			if ((BYTE)reply[k] == 0xAB && (BYTE)reply[k + 7] == 0xFF && (BYTE)reply[k + 8] == 0xFF &&
				(BYTE)reply[k + 9] == lo && (BYTE)reply[k + 10] == hi)
			{ status = (BYTE)reply[k + 11]; break; }
		s_sixgLastAck = status;
		CString note;
		if (status < 0) note.Format(_T("0x%04X: no acknowledgment (%d bytes back)"), keyword, (int)reply.size());
		else note.Format(_T("0x%04X: acknowledged, status %d"), keyword, status);
		MuriTraceNote(note);
		if (status > 0)
		{
			s_muriDiag.Format(LS(IDS_GEN_SIXG_REJECTED), keyword, status);
			return false;
		}
		// The same render pacing the Seven-G's write path gives every command.
		static DWORD lingerMs = (DWORD)GetConfig()->GetProfileInt("Debug", "MuriSendLingerMs", 300);
		Sleep(lingerMs);
		return true;
	}

	// A sweep starts unproven: until one patch is acknowledged or read back, nothing shows
	// that the device on this port is a SIX-G that takes 0x006C. See SixGCmdRgbTriplet.
	void SixGStartSweep() { s_sixgPatchProven = false; s_sixgFirstPatchFail = 0; }

	// 0x006C RGB triplet (Table-29): R G B, background R G B, window size 0-100 %, move
	// (0 = static). 8-bit input only; the device expands it to its configured output depth.
	bool SixGCmdRgbTriplet(int r, int g, int b, int bgR, int bgG, int bgB, int size)
	{
		std::vector<BYTE> d;
		const int v[7] = { r, g, b, bgR, bgG, bgB, size };
		for (int i = 0; i < 7; ++i) d.push_back((BYTE)max(0, min(255, v[i])));
		d.push_back(0);
		if (!SixGSendAcked(0x006C, d)) return false;
		bool answered = (s_sixgLastAck == 0);
		const bool verify = GetConfig()->GetProfileInt("Debug", "SixGVerifyPatch", 1) != 0;
		// Field-test evidence: read the triplet back (0x806C) and record whether the device
		// holds what was sent. A mismatch never fails the send; the raw reply is in the
		// transcript too.
		if (verify)
		{
			std::string reply;
			MuriSerialXfer(MuriBuildFrame(0x806C, std::vector<BYTE>()), reply, 32);
			CString note = _T("0x806C read-back: no frame echoing 0x806C");
			for (size_t k = 0; k + 9 + d.size() <= reply.size(); ++k)
				if ((BYTE)reply[k] == 0xAB && (BYTE)reply[k + 7] == 0x6C && (BYTE)reply[k + 8] == 0x80)
				{
					bool same = std::equal(d.begin(), d.end(), (const BYTE*)reply.data() + k + 9);
					note = same ? _T("0x806C read-back matches what was sent")
								: _T("0x806C read-back DIFFERS from what was sent");
					answered = true;
					break;
				}
			MuriTraceNote(note);
		}
		// A missing acknowledgment is tolerated once the link has shown it works (see
		// SixGSendAcked), but not on the first patch of a sweep: with neither an ack nor a
		// read-back, nothing says the patch reached a SIX-G, and measuring would record
		// whatever was on screen. Failing the send hands it to the patch retry loop and then
		// to its Retry/Cancel box (see DisplayRGBColorMurideo).
		if (!answered && !s_sixgPatchProven)
		{
			// Ask the timing (0x8061, the identify probe MuriSerialIdentify uses): an 0xAB-framed
			// answer proves a Murideo is on this port, so the box can say "it answered but did
			// not take the patch" rather than "nothing is there".
			const bool identified = MuriSerialReadValue(0x8061) >= 0;
			if (identified && !verify)
			{
				// [Debug] SixGVerifyPatch=0 is the opt-out for a firmware that answers neither
				// acks nor read-backs: there the identify is the only proof available, and
				// refusing it would stop every sweep at its first patch with no way around it.
				MuriTraceNote(_T("first patch: no acknowledgment, read-back off; 0x8061 answered - accepted"));
				s_sixgPatchProven = true;
				return true;
			}
			s_sixgFirstPatchFail = identified ? 1 : 2;
			MuriTraceNote(identified
				? _T("first patch of the sweep: no acknowledgment and no read-back, but 0x8061 answered - not measured")
				: _T("first patch of the sweep: no acknowledgment, no read-back, no answer to 0x8061 - not measured"));
			s_muriDiag = LS(IDS_GEN_NO_REPLY);
			return false;
		}
		if (answered) { s_sixgPatchProven = true; s_sixgFirstPatchFail = 0; }
		return true;
	}

	// The SIX-G's eight stored HDR slots. Each holds a CTA-861 Dynamic Range and Mastering
	// InfoFrame (Table-33: slot index, then the packet - type 0x87, version, length, checksum,
	// Data Byte 1 = EOTF). The EOTF is what makes a slot HDR10 or HLG: CTA-861-G codes it
	// 0 = SDR gamma, 1 = HDR gamma, 2 = SMPTE ST 2084 (PQ), 3 = HLG. 0x00A2/0x80A2 number the
	// slots from 0; 0x006F selects the same slots as 1-8.
	CString SixGEotfName(int eotf)
	{
		switch (eotf)
		{
		case 0: return _T("SDR gamma");
		case 1: return _T("HDR gamma");
		case 2: return _T("HDR10 (PQ)");
		case 3: return _T("HLG");
		case -1: return _T("no InfoFrame");
		}
		CString s; s.Format(_T("EOTF %d"), eotf); return s;
	}

	// EOTF of one slot; -1 when the slot answered without an InfoFrame, -2 when nothing answered.
	int SixGReadSlotEotf(int slot)
	{
		std::string reply;
		MuriSerialXfer(MuriBuildFrame(0x80A2, std::vector<BYTE>(1, (BYTE)slot)), reply, 48);
		for (size_t k = 0; k + 15 <= reply.size(); ++k)
			if ((BYTE)reply[k] == 0xAB && (BYTE)reply[k + 7] == 0xA2 && (BYTE)reply[k + 8] == 0x80)
			{
				// The EOTF is bits 2-0 of Data Byte 1 (CTA-861-G section 6.9, Dynamic Range and
				// Mastering InfoFrame); bits 7-3 are reserved and must not change the label.
				int eotf = ((BYTE)reply[k + 10] == 0x87) ? ((BYTE)reply[k + 14] & 0x07) : -1;
				CString note; note.Format(_T("HDR slot %d: %s"), slot + 1, (LPCTSTR)SixGEotfName(eotf));
				MuriTraceNote(note);
				return eotf;
			}
		return reply.empty() ? -2 : -1;
	}

	// ---- transport-routed commands ----
	// Network path uses the proven HTTP CGI; serial uses the binary UART frame.
	// The 'cat' value is the command keyword (97=0x61 timing, 99=0x63 colourspace, ...).
	bool MuriCmdSingle(int cat, int id)
	{
		if (s_muriModel == 1) return SixGSendAcked(cat, std::vector<BYTE>(1, (BYTE)id));
		if (s_muriUseNet) { char b[64]; sprintf(b, "HEX%02XNUM%d", cat, id); return MuriHttpGet("BtnSendCmd.CGI", b); }
		return MuriSerialWriteRaw(MuriBuildFrame(cat, std::vector<BYTE>(1, (BYTE)id)));
	}
	// Pattern (cat 98=0x62): the 2-byte pattern id is (a | b<<8) - a is the HTTP NUM
	// (low byte), b the HTTP BER (high byte). Both encodings resolve to the same id.
	bool MuriCmdDouble(int cat, int a, int b2)
	{
		// The SIX-G's 0x0062 takes the pattern index as ONE byte and has no banks (Table-5).
		if (s_muriModel == 1) return SixGSendAcked(cat, std::vector<BYTE>(1, (BYTE)a));
		if (s_muriUseNet) { char b[64]; sprintf(b, "HEX%02XNUM%dBER%d", cat, a, b2); return MuriHttpGet("AudSendCmd.CGI", b); }
		// Serial carries the pattern as one little-endian 2-byte id = num + bank*256,
		// matching the NUM/BER split the HTTP form sends. Banks 0, 1 and 2 are all in
		// use; bank 2 is reached only by the DVS HLG run, whose clipping section crosses
		// from BER 1 NUM 255 to BER 2 NUM 0.
		int fullId = a + (b2 << 8);
		std::vector<BYTE> d; d.push_back((BYTE)(fullId & 0xFF)); d.push_back((BYTE)((fullId >> 8) & 0xFF));
		return MuriSerialWriteRaw(MuriBuildFrame(cat, d));
	}
	// IRE window (keyword 0x78FB): grayscale box at level 0-255, size %. HTTP maps it as
	// HEXFBNUM<size>IRE<level>; the binary frame data is [level, size].
	// Select the transport for subsequent commands. For serial, opens the port.
	// establish = an explicit user action on the transport (Detect/Test, Apply). Only those
	// adopt a newly chosen address or port; every ordinary operation keeps using whatever is
	// already live, so Closing the settings dialog changes nothing about the running session.
	// Without this the network path would adopt a new IP immediately - the very asymmetry with
	// the serial path that made the port look "special".
	bool MuriConnect(bool useNet, const CString& ip, const CString& com, bool establish)
	{
		CSingleLock lock ( &s_genSerialLock, TRUE );	// guards the s_muri* transport statics too
		if (s_muriModel == 1) useNet = false;		// the SIX-G is serial only (a USB virtual COM port)
		s_muriUseNet = useNet;
		if (useNet)
		{
			// Changing transport releases the other one. A serial handle left open would keep the
			// COM port locked against other applications for the rest of the session.
			if (s_muriOpen) MuriClose();
			if (establish || s_muriIp.IsEmpty()) s_muriIp = ip;
			if (s_muriIp.IsEmpty()) { s_muriDiag = LS(IDS_GEN_NO_IP_SET); return false; }
			s_muriDiag.Format(LS(IDS_GEN_NETWORK_MODE), (LPCTSTR)s_muriIp);
			return true;		// HTTP is connectionless; nothing to open
		}
		// An explicit user action gets a FRESH port, even when it is the port already open.
		// MuriSerialOpen returns early on an already-open port, skipping ConfigurePort,
		// SetCommunicationTimeouts and PurgeComm - so a handle that is open but not usable
		// could never be recovered by pressing Detect again. Measured 2026-08-29: Detect on
		// COM4 failed and kept failing on retry, and ONLY selecting another port and coming
		// back fixed it - because that path was the only one that forced a close. Reopening
		// is what the user asked for by pressing the button; ordinary operations still reuse.
		if (establish && s_muriOpen && !com.IsEmpty())
		{
			MuriClose();		// adopt the newly chosen port, or re-establish the current one
			// Settle before reopening. DvdoOpen notes twice that a close-then-immediate-reopen
			// can fail on a virtual COM driver, and re-establishing the SAME port is exactly
			// that sequence. MuriClose already flushes and waits 40ms before closing; this is
			// the driver's turn. Tunable via Debug/MuriReopenSettleMs for the bench.
			Sleep((DWORD)GetConfig()->GetProfileInt("Debug", "MuriReopenSettleMs", 150));
		}
		return MuriSerialOpen(com);
	}
	// Also forget the live address. The serial side re-adopts config on the next open because
	// the port is closed; without this the network side kept the first IP for the life of the
	// process, so a changed IP never took effect even across Release/Init.
	void MuriDisconnect() { MuriClose(); s_muriIp.Empty(); }

	// Is the Murideo really on the far end of the OPEN serial port? Round-trip a read
	// command (0x8061 read-timing-status) and look for the device's 0xAB reply.
	//
	// Opening a COM port proves nothing about what is attached to it: a USB-serial adapter
	// with the generator on some OTHER port opens perfectly and swallows every byte written
	// to it. Measured 2026-08-29 - Apply on the wrong port reported success and persisted a
	// resolution the hardware never received. Both Detect and Apply go through here.
	bool MuriSerialIdentify(const CString& comPort, CString& msgOut)
	{
		std::string reply;
		bool got = MuriSerialXfer(MuriBuildFrame(0x8061, std::vector<BYTE>()), reply, 32);
		bool isMuri = false;
		for (size_t k = 0; k < reply.size(); ++k) if ((BYTE)reply[k] == 0xAB) { isMuri = true; break; }
		if (isMuri && s_muriModel == 1)
		{
			// The firmware revision is the first thing a field report needs. 0xF858 with module
			// 0x01 (main MCU) answers  AB .. 58 F8 01 <three version bytes>  per the document's
			// firmware-read example.
			std::string fw;
			MuriSerialXfer(MuriBuildFrame(0xF858, std::vector<BYTE>(1, (BYTE)0x01)), fw, 32);
			CString note = _T("firmware (main MCU): no reply");
			for (size_t k = 0; k + 13 <= fw.size(); ++k)
				if ((BYTE)fw[k] == 0xAB && (BYTE)fw[k + 7] == 0x58 && (BYTE)fw[k + 8] == 0xF8)
				{ note.Format(_T("firmware (main MCU): %d.%d.%d"), (BYTE)fw[k + 10], (BYTE)fw[k + 11], (BYTE)fw[k + 12]); break; }
			MuriTraceNote(note);
		}
		if (isMuri)      msgOut.Format(LS(IDS_GEN_MURI_CONNECTED_SERIAL), (LPCTSTR)comPort, (int)reply.size());
		else if (got)    msgOut.Format(LS(IDS_GEN_MURI_WRONG_DEVICE), (LPCTSTR)comPort, (int)reply.size());
		else             msgOut.Format(LS(IDS_GEN_MURI_NO_RESPOND), (LPCTSTR)comPort);
		return isMuri;
	}
	void MuriSetTcpPort(int port) { if (port > 0 && port < 65536) s_muriTcpPort = port; }

	// ---- Dolby Vision (Murideo SEVEN-G; the SIX-G documents the same commands) -------------
	// UART document v2.04: 0x007F VSIF mode (0 Auto, 1 User, 2 Stop), 0x0080 VSIF packet (31
	// bytes), 0x007D metadata (the 128-byte packet), 0x007C triplet type 2 with MODE = DV HDR,
	// and the reads 0x807F / 0x8080 / 0x807D. The bytes come from libHCFR/DolbyVisionTunnel.h.
	// Measured on the SEVEN-G (2026-11-10/11): the user VSIF puts the TV in Dolby Vision, the
	// packet's run mode selects the TV's mapping, and only DV HDR triplets carry it - normal
	// 0x008C patches ignore the run mode, so a DV measurement never falls back to them, and no
	// normal-mode picture command is sent while a device is engaged (MuriDvLeaveForNormal).
	// The SIX-G (UART v0.30 / v0.33 document the same commands) is unverified; its traffic is
	// in the device transcript like every other SIX-G frame. (The Seven-G has no transcript:
	// the failures noted below with MuriTraceNote are recorded for the SIX-G only.)
	//
	// State is per DEVICE: the model and its address (IP for the network transport, COM port
	// for serial). A restore only ever goes to the device its state was read from. The state
	// found before the first engage is also kept in the INI (MuriDvFound_<device>) from the
	// moment it is read until a restore completes; while it exists it is THE restore target -
	// whatever the device holds then (armed, or half-armed by an interrupted engage or
	// restore) is never recorded over it.
	struct MuriDvDevice
	{
		CString key;			// "SevenG@<ip or COM port>" / "SixG@<COM port>"
		int		model;			// s_muriModel of the device
		bool	useNet;			// its transport
		CString	ip, com;
		bool	engaged;		// HCFR's VSIF and packet are on it and were read back
		int		runMode;		// DolbyVisionTunnel::RunMode of that packet
		bool	fullRange;		// that packet is the full-range one (HCFR's patch range 0 - 255 at the engage)
		int		container;		// that packet's DolbyVisionTunnel::Container (the reference's at the engage)
		bool	haveFound;		// found*: what to put back
		bool	proven;			// a Murideo answered at this address in THIS session (else: prove it first)
		bool	restoreAll;		// false: the default metadata and VSIF mode Auto, no VSIF (no record of the rest - see MuriDvEngage)
		BYTE	foundMode;
		BYTE	foundVsif[DolbyVisionTunnel::VSIF_BYTES];
		BYTE	foundMeta[DolbyVisionTunnel::PACKET_BYTES];
		int		foundGamut;		// cat 0x70 before the first engage, or FOUND_GAMUT_NOT_RECORDED (MuriDvEnsureOutputOff)
		int		foundHdr;		// cat 0x6F (HDR mode) before the first engage, or FOUND_HDR_NOT_RECORDED (MuriDvEnsureOutputOff)
		MuriDvDevice() : model(0), useNet(false), engaged(false), runMode(DolbyVisionTunnel::RUN_MODE_DEFAULT), fullRange(false),
			container(DolbyVisionTunnel::CONTAINER_P3_D65), haveFound(false), proven(false), restoreAll(true), foundMode(0), foundGamut(DolbyVisionTunnel::FOUND_GAMUT_NOT_RECORDED),
			foundHdr(DolbyVisionTunnel::FOUND_HDR_NOT_RECORDED)
		{
			memset(foundVsif, 0, sizeof(foundVsif));
			memset(foundMeta, 0, sizeof(foundMeta));
		}
	};
	std::vector<MuriDvDevice> s_muriDvDevs;

	CString MuriDvKey(int model, bool useNet, const CString& ip, const CString& com)
	{
		CString k = (model == 1) ? _T("SixG@") : _T("SevenG@");
		CString a = (model != 1 && useNet) ? ip : com;
		a.Trim(); a.MakeUpper();
		return k + a;
	}
	// The device the transport addresses now (after MuriConnect).
	CString MuriDvKeyNow()
	{
		return MuriDvKey(s_muriModel, s_muriUseNet, s_muriIp, s_muriOpenPort);
	}
	int MuriDvFind(const CString& key)
	{
		for (size_t i = 0; i < s_muriDvDevs.size(); ++i)
			if (s_muriDvDevs[i].key == key) return (int)i;
		return -1;
	}
	int MuriDvAdd(const CString& key, int model, bool useNet, const CString& ip, const CString& com)
	{
		MuriDvDevice d;
		d.key = key; d.model = model; d.useNet = useNet; d.ip = ip; d.com = com;
		s_muriDvDevs.push_back(d);
		return (int)s_muriDvDevs.size() - 1;
	}
	bool MuriDvHasState(int i) { return i >= 0 && (s_muriDvDevs[i].engaged || s_muriDvDevs[i].haveFound); }
	// The device addressed now is armed (patches go out as DV HDR tunnel pixels).
	bool MuriDvIsEngagedKey(const CString& key)
	{
		const int i = MuriDvFind(key);
		return i >= 0 && s_muriDvDevs[i].engaged;
	}
	bool MuriDvIsEngaged() { return MuriDvIsEngagedKey(MuriDvKeyNow()); }

	// ---- the found state in the INI: VSIF mode, VSIF, metadata, cat-0x70 value, cat-0x6F
	// value as 324 hex digits (DolbyVisionTunnel::FoundRecordToHex; round 3's 322-digit record
	// reads with the HDR mode not recorded, the 320-digit one before it with neither) ----
	CString MuriDvIniKey(const MuriDvDevice& d) { return _T("MuriDvFound_") + d.key; }
	void MuriDvPersist(const MuriDvDevice& d)
	{
		using namespace DolbyVisionTunnel;
		char hex[2 * FOUND_RECORD_BYTES + 1];
		FoundRecordToHex(d.foundMode, d.foundVsif, d.foundMeta, d.foundGamut, d.foundHdr, hex);
		// A failed write is noted and the session carries on: the record in memory still
		// restores this session; only a later session would lack it.
		if (!GetConfig()->WriteProfileString("GDIGenerator", MuriDvIniKey(d), hex))
			MuriTraceNote(_T("Dolby Vision: writing the found state to the INI failed (") + MuriDvIniKey(d) + _T(")"));
	}
	// R8 (DolbyVisionTunnel::FoundStateIsDolbyVisionOn): a found state that is itself Dolby
	// Vision on is put back as DV off - VSIF mode Auto and the default metadata - so that Off
	// ends out of Dolby Vision. Noted in the device transcript.
	void MuriDvOffIfFoundOn(MuriDvDevice& d)
	{
		if (!DolbyVisionTunnel::FoundStateIsDolbyVisionOn(d.foundMode, d.foundVsif)) return;
		DolbyVisionTunnel::DolbyVisionOffFoundState(&d.foundMode, d.foundMeta);
		MuriTraceNote(_T("Dolby Vision: the state found before the engage was DV on; Off restores VSIF mode Auto and the default metadata"));
	}
	void MuriDvForget(const MuriDvDevice& d)
	{
		GetConfig()->WriteProfileString("GDIGenerator", MuriDvIniKey(d), NULL);	// removes the key
	}
	bool MuriDvLoad(MuriDvDevice& d)
	{
		using namespace DolbyVisionTunnel;
		CString hex = GetConfig()->GetProfileString("GDIGenerator", MuriDvIniKey(d), "");
		if (!FoundRecordFromHex((LPCSTR)hex, &d.foundMode, d.foundVsif, d.foundMeta, &d.foundGamut, &d.foundHdr)) return false;
		d.restoreAll = true;
		d.haveFound = true;
		MuriDvOffIfFoundOn(d);		// a record kept by an earlier build may hold DV on (R8)
		return true;
	}
	// The record of the device addressed now, created on first use; when it holds no state,
	// the INI's record (if any) is taken in. No wire traffic.
	int MuriDvNow()
	{
		const CString key = MuriDvKeyNow();
		int i = MuriDvFind(key);
		if (i < 0) i = MuriDvAdd(key, s_muriModel, s_muriUseNet, s_muriIp, s_muriOpenPort);
		if (!MuriDvHasState(i)) MuriDvLoad(s_muriDvDevs[i]);
		return i;
	}
	// Every record kept in the INI gets an in-memory device (a session that ended while
	// engaged left it). The INI's [GDIGenerator] key list is enumerated
	// (GetPrivateProfileString with no key name) for MuriDvFound_<model>@<address>; an
	// address starting with COM is serial, any other is the Seven-G's network address.
	void MuriDvAdoptIniRecords()
	{
		std::vector<char> buf(65536);
		const DWORD n = GetPrivateProfileStringA("GDIGenerator", NULL, "", &buf[0], (DWORD)buf.size(), GetConfig()->m_iniFileName);
		for (DWORD p = 0; p < n && buf[p]; )
		{
			CString k(&buf[p]);
			p += (DWORD)strlen(&buf[p]) + 1;
			if (k.Left(12) != _T("MuriDvFound_")) continue;
			CString dev = k.Mid(12);
			const int at = dev.Find(_T('@'));
			if (at < 0) continue;
			const int model = (dev.Left(at) == _T("SixG")) ? 1 : 0;
			const CString addr = dev.Mid(at + 1);
			const bool serial = (model == 1) || (addr.Left(3) == _T("COM"));	// the SIX-G is serial only
			const CString key = MuriDvKey(model, !serial, addr, addr);
			int i = MuriDvFind(key);
			if (i < 0) i = MuriDvAdd(key, model, !serial, serial ? CString() : addr, serial ? addr : CString());
			if (!MuriDvHasState(i)) MuriDvLoad(s_muriDvDevs[i]);
		}
	}

	// ---- wire ----
	enum { DVSEND_NOT_SENT = -2, DVSEND_NO_ACK = -1, DVSET_UNREACHABLE = -1, DVSET_DIFFERS = -3 };
	enum { DVSET_MAX_SENDS = 3 };

	// How long a Dolby Vision command holds its connection for the acknowledgment: Debug
	// MuriDvAckWaitMs, default 2500, bounded to [the linger, 5000] - never an unbounded wait.
	// Measured on the rig (2026-11-17 transcripts): the 128-byte 0x007D is acknowledged 530-750
	// ms after the send, 0x007F / 0x0080 / 0x007C at 310-345 ms; on 2026-11-19 the 0x007D took
	// 727-1078 ms, which left 1500 ms about 400 ms of margin - hence 2500. The 300 ms linger this used to
	// close at sent the acknowledgment to the NEXT connection, where the read-back that stood in
	// for it could still see the old value.
	int MuriDvAckWaitMs(DWORD lingerMs)
	{
		static int ms = GetConfig()->GetProfileInt("Debug", "MuriDvAckWaitMs", 2500);
		int floorMs = (lingerMs < 100) ? 100 : (int)lingerMs;
		return (ms < floorMs) ? floorMs : (ms > 5000) ? 5000 : ms;
	}

	// A Dolby Vision command and its acknowledgment: the device's status (0 = executed), or
	// DVSEND_NO_ACK when it was sent but no acknowledgment came back, or DVSEND_NOT_SENT. On
	// TCP the connection stays open until the acknowledgment arrives or MuriDvAckWaitMs ends,
	// and at least the linger the normal write path gives every command (the device applies a
	// command only when the connection lingers - see MuriTcpSendRaw); the device may put CR LF
	// before it (MurideoFindAck skips stray bytes). On serial the read stops at the
	// acknowledgment. A failed serial write releases the port (the transport functions do).
	int MuriDvSend(int keyword, const BYTE* data, int n)
	{
		std::vector<BYTE> v(data, data + n);
		static DWORD lingerMs = (DWORD)GetConfig()->GetProfileInt("Debug", "MuriSendLingerMs", 300);
		if (s_muriModel == 1)
		{
			s_sixgLastAck = -1;
			SixGSendAcked(keyword, v);		// lingers itself; a refusal sets s_sixgLastAck > 0
			if (!s_muriOpen) return DVSEND_NOT_SENT;
			return (s_sixgLastAck >= 0) ? s_sixgLastAck : DVSEND_NO_ACK;
		}
		const std::string f = MuriBuildFrame(keyword, v);
		if (f.empty()) return DVSEND_NOT_SENT;
		std::string reply;
		bool sent = false;
		if (s_muriUseNet)
		{
			const int ackWaitMs = MuriDvAckWaitMs(lingerMs);
			MuriTcpXfer(f, reply, ackWaitMs, 512, -1, keyword, ackWaitMs, (int)lingerMs, &sent);
		}
		else
		{
			MuriSerialXfer(f, reply, 64, keyword);
			sent = s_muriOpen;
			if (sent) Sleep(lingerMs);		// the render pacing the normal write path gives a command
		}
		if (!sent) return DVSEND_NOT_SENT;
		const int st = DolbyVisionTunnel::MurideoFindAck((const unsigned char*)reply.data(), (int)reply.size(), keyword);
		return (st >= 0) ? st : DVSEND_NO_ACK;
	}

	// A read command and the data of the device's reply, which must be dataLen bytes. The
	// cap leaves room for several unsolicited acknowledgments before the reply; the reply
	// itself ends the read as soon as it is complete, and the read is bounded in time too.
	bool MuriDvRead(int keyword, std::vector<BYTE>& dataOut, int dataLen)
	{
		dataOut.clear();
		const std::string f = MuriBuildFrame(keyword, std::vector<BYTE>());
		if (f.empty()) return false;
		std::string reply;
		const size_t cap = (size_t)dataLen + 10 + 16 * 13 + 2;
		bool got = s_muriUseNet ? MuriTcpXfer(f, reply, 3000, cap, keyword, -1, 3000)
								: MuriSerialXfer(f, reply, cap);
		if (!got) return false;
		int at = 0, len = 0;
		if (!DolbyVisionTunnel::MurideoFindReply((const unsigned char*)reply.data(), (int)reply.size(), keyword, &at, &len)
			|| len != dataLen)
			return false;
		dataOut.assign((const BYTE*)reply.data() + at, (const BYTE*)reply.data() + at + len);
		return true;
	}

	// An engage / restore SET command (0x007F, 0x0080, 0x007D): 0 when it took - acknowledged
	// with status 0, or, with no acknowledgment at all, the value read back (0x807F / 0x8080 /
	// 0x807D) equals what was sent. A read-back that differs means the SET was lost (rig
	// 2026-11-17: the first SET after the device sat idle is dropped, no CR LF, no
	// acknowledgment), so it is sent again, DVSET_MAX_SENDS sends in all. Otherwise the refusal
	// status (> 0), DVSET_DIFFERS (every send answered with something else), DVSET_UNREACHABLE
	// (no acknowledgment, no read reply) or DVSEND_NOT_SENT. A dead device still fails at once
	// (its read gets no reply).
	int MuriDvSet(int keyword, const BYTE* data, int n)
	{
		for (int sendNo = 1; ; ++sendNo)
		{
			const int st = MuriDvSend(keyword, data, n);
			{
				CString note;
				note.Format(_T("Dolby Vision: SET 0x%04X send %d: %s (%d)"), keyword, sendNo,
					st == 0 ? _T("acknowledged") : st > 0 ? _T("REFUSED") : st == DVSEND_NO_ACK ? _T("no acknowledgment") : _T("NOT SENT"), st);
				MuriTraceNote(note);
			}
			if (st != DVSEND_NO_ACK)
			{
				if (sendNo > 1)
				{
					CString note; note.Format(_T("Dolby Vision: 0x%04X send %d of %d: status %d"), keyword, sendNo, (int)DVSET_MAX_SENDS, st);
					MuriTraceNote(note);
				}
				return st;
			}
			std::vector<BYTE> back;
			if (!MuriDvRead(keyword | 0x8000, back, n)) return DVSET_UNREACHABLE;
			if (memcmp(&back[0], data, n) == 0)
			{
				MuriTraceNote(_T("Dolby Vision: no acknowledgment; the read-back matches"));
				return 0;
			}
			CString note;
			note.Format(_T("Dolby Vision: 0x%04X send %d of %d: no acknowledgment, the read-back differs"), keyword, sendNo, (int)DVSET_MAX_SENDS);
			MuriTraceNote(note);
			if (sendNo >= DVSET_MAX_SENDS) return DVSET_DIFFERS;
		}
	}

	// The keyword the last MuriDvPatch failed on, for the message that names it: 0x007C, or the
	// 0x0062 pattern select that follows it on the SEVEN-G.
	int s_muriDvPatchKw = 0x007C;

	// One DV HDR patch: 0x007C, foreground even + odd pixel, background even + odd pixel,
	// window size %, move 0, MODE 1 = DV HDR (the triplets pass through as tunnel pixels).
	// The 0x007C itself does not depend on an acknowledgment: a non-zero status is a refusal;
	// none at all is taken as shown, as on the normal patch path.
	//
	// SEVEN-G: every 0x007C that went out and was not refused is followed by the pattern select
	// 0x0062 1A 00, the generator's patch window (DolbyVisionTunnel.h, kPatchWindowPattern): an
	// acknowledged 0x007C leaves a built-in pattern on screen - one shown from HCFR's Show
	// pattern, the generator's web page or its front panel while Dolby Vision is engaged - and
	// this select takes the screen back (rig 2026-11-20, traces/srcrange/pattern-s4.txt). Same
	// transport and the same bounded acknowledgment wait as the 0x007C (MuriDvSend). This
	// returns only after the select's acknowledgment or its wait, so the patch-to-read delay
	// the caller waits starts from the select. A select that is refused returns its status
	// (> 0): the callers handle it as a refused 0x007C, with keyword 0x0062 (s_muriDvPatchKw).
	// One that is not acknowledged is taken as shown, exactly as an unacknowledged 0x007C is:
	// a device that applies commands without acknowledging them must still run, and one late
	// acknowledgment must not end a long run (simulator scenario noack, 2026-11-20). A select
	// that did not go out returns DVSEND_NOT_SENT, as a 0x007C that did not would.
	// Not on the SIX-G: its pattern ids are not known to match the SEVEN-G's, and nothing was
	// measured on one.
	// Returns MuriDvSend's result for the 0x007C when there is no select or the select was
	// not refused.
	int MuriDvPatch(const BYTE fgEven[3], const BYTE fgOdd[3], const BYTE bgEven[3], const BYTE bgOdd[3], int size)
	{
		BYTE d[15];
		memcpy(d, fgEven, 3); memcpy(d + 3, fgOdd, 3); memcpy(d + 6, bgEven, 3); memcpy(d + 9, bgOdd, 3);
		d[12] = (BYTE)size; d[13] = 0; d[14] = 1;
		s_muriDvPatchKw = 0x007C;
		const int st = MuriDvSend(0x007C, d, 15);
		if (st == DVSEND_NO_ACK) MuriTraceNote(_T("Dolby Vision: 0x007C not acknowledged; taken as shown"));
		if (s_muriModel == 1 || (st != 0 && st != DVSEND_NO_ACK))
			return st;
		s_muriDvPatchKw = DolbyVisionTunnel::PATTERN_SELECT_KEYWORD;
		const int sel = MuriDvSend(DolbyVisionTunnel::PATTERN_SELECT_KEYWORD, DolbyVisionTunnel::kPatchWindowPattern,
			DolbyVisionTunnel::PATTERN_SELECT_BYTES);
		if (sel == 0 || sel == DVSEND_NO_ACK)
		{
			if (sel == DVSEND_NO_ACK) MuriTraceNote(_T("Dolby Vision: the 0x0062 patch-window select not acknowledged; taken as shown"));
			s_muriDvPatchKw = 0x007C;
			return st;
		}
		CString note;
		if (sel > 0) note.Format(_T("Dolby Vision: the 0x0062 patch-window select REFUSED (%d)"), sel);
		else note = _T("Dolby Vision: the 0x0062 patch-window select NOT SENT");
		MuriTraceNote(note);
		return sel;
	}

	// Black while Dolby Vision is engaged, as a full field, for the range and container of the
	// packet on the device: the tunnel pixel for signal 0, (128, 16, 0), under the video-range
	// packet; code 0 - Y 0, Cb Cr 2048 - (128, 0, 0) under the full-range one (black has no
	// chroma, so it is the same pixel in either container). A normal-mode black would leave the
	// tunnel.
	int MuriDvBlack(bool fullRange, int container)
	{
		BYTE e[3], o[3];
		if (fullRange)
		{
			const int zero[3] = { 0, 0, 0 };
			DolbyVisionTunnel::EncodeFullRangePatch(zero, 8, e, o, container);
		}
		else
		{
			const double zero[3] = { 0.0, 0.0, 0.0 };
			DolbyVisionTunnel::EncodePatch(zero, e, o, container);
		}
		return MuriDvPatch(e, o, e, o, 100);
	}
	// The range of the packet on an engaged device (false when it is not engaged).
	bool MuriDvEngagedFullRange(const CString& key)
	{
		const int i = MuriDvFind(key);
		return i >= 0 && s_muriDvDevs[i].engaged && s_muriDvDevs[i].fullRange;
	}
	// The container of the packet on an engaged device (P3-D65 when it is not engaged).
	int MuriDvEngagedContainer(const CString& key)
	{
		const int i = MuriDvFind(key);
		return (i >= 0 && s_muriDvDevs[i].engaged) ? s_muriDvDevs[i].container : (int)DolbyVisionTunnel::CONTAINER_P3_D65;
	}
	// A Dolby Vision run-end black that did not go out is OWED to its device, as the normal-mode
	// one is (s_muriOwedBlack): the record's key, set by CGDIGenerator_MuriDvOnRelease, on the
	// serial transport only (the network one has no open to hang it on). The next successful
	// open of that port sends it (MuriSerialOpen), so the last patch is cleared as soon as HCFR
	// reaches the device again - the generator page's status, Detect, Apply or the next run
	// (issue #317; rig 2026-12-17: with the cable put back, Refresh and Detect both left the
	// patch up). A normal-mode black would leave the tunnel, so it is the Dolby Vision black
	// for the record's range and container, and it goes only to a device that still reports
	// VSIF mode User (0x807F = 1): one that was power-cycled is back in Auto (UART document
	// Table-38), holds no patch of ours and would not take the triplet as a tunnel pixel. A
	// read that gets no answer is tried once more (the first command after the device sat
	// idle can be lost, rig 2026-11-17). One attempt per failure, never a loop. False only
	// when a write failed and released the port.
	CString s_muriDvOwedKey;
	bool MuriDvOwedBlackAtOpen()
	{
		if (s_muriDvOwedKey.IsEmpty() || s_muriDvOwedKey != MuriDvKeyNow()) return true;	// none, or another device
		s_muriDvOwedKey.Empty();
		const int i = MuriDvFind(MuriDvKeyNow());
		if (i < 0 || !s_muriDvDevs[i].engaged) return true;		// restored meanwhile: nothing of ours is up
		std::vector<BYTE> mode;
		bool answered = false;
		for (int attempt = 0; attempt < 2 && s_muriOpen && !answered; ++attempt)
			answered = MuriDvRead(0x807F, mode, 1);
		if (!s_muriOpen) return false;
		if (!answered || mode[0] != 1)
		{
			MuriTraceNote(answered ? _T("Dolby Vision: the owed run-end black not sent: the device is not in VSIF mode User")
								   : _T("Dolby Vision: the owed run-end black not sent: no answer to the 0x807F read"));
			return true;
		}
		const int st = MuriDvBlack(s_muriDvDevs[i].fullRange, s_muriDvDevs[i].container);
		MuriTraceNote(st == DVSEND_NOT_SENT ? _T("Dolby Vision: the owed run-end black did not go out")
			: st > 0 ? _T("Dolby Vision: the owed run-end black REFUSED")
					 : _T("Dolby Vision: the owed run-end black sent at this open"));
		return s_muriOpen;
	}
	// The container the Dolby Vision packet declares (Kyle, 2026-11-20): the TRANSPORT standard of
	// the active color reference - the one HCFR computes every non-CSV patch for - by standard
	// only (ContainerTransportReference: "P3 in Rec2020" and "Rec709 in Rec2020" travel as
	// Rec2020). "UHDTV DCI-P3/D65" -> P3-D65, "UHDTV Rec2020" -> BT.2020, any other standard ->
	// CONTAINER_NONE: Dolby Vision does not engage. Measured 2026-11-20 (bench
	// traces/srcrange/container-c1.txt, Verify, A80J): the TV decodes the codes in the declared
	// container - BT.2020 codes under the P3 packet read red +34%, magenta +22%, green +10%. The
	// reference's white is not looked at: it is a measurement target, not a signal property
	// (libHCFR/DolbyVisionTunnel.h, Container).
	int MuriDvContainerNow()
	{
		return DolbyVisionTunnel::ContainerForTransportStandard(ContainerTransportReference(GetColorReference()).m_standard);
	}

	// The color space a settings Apply knows the device holds (CGDIGenerator_MuriApplySettings:
	// read from it, then the one it sent), -1 outside an Apply. The dialog stores the settings
	// only after the whole Apply, so a normal black inside it (a Dolby Vision engage's, an Off's)
	// would otherwise carry the stored color space, whose 0x008C byte rewrites cat 99.
	int s_muriApplyCsId = -1;

	// The normal-mode black the measurement path would draw (no DV): the same command and
	// encoding as DisplayRGBColorMurideo uses for a 0% patch - in a settings Apply, with the
	// color space it knows (s_muriApplyCsId).
	bool MuriNormalBlack()
	{
		const bool lim = GetConfig()->GetProfileInt("GDIGenerator", "RGB_16_235", 1) != 0;
		const int bits = (s_muriModel == 1) ? 8 : (GetConfig()->GetUse10bitLevels() ? 10 : 8);
		const int k = PiPercentToCode(0.0, lim, bits);
		if (s_muriModel == 1) return SixGCmdRgbTriplet(k, k, k, k, k, k, 100);
		const int csId = (s_muriApplyCsId >= 0) ? s_muriApplyCsId
					   : GetConfig()->GetProfileInt("GDIGenerator", CGDIGenerator_MuriKey("MuriColorSpaceId"), 0);
		return MuriCmdRgbTriplet(k, k, k, k, k, k, 100, (bits == 10) ? 1 : 0, csId);
	}

	// Dolby Vision needs the generator's cat-0x70 setting at 0 (BT.709 - the settings dialog's
	// "Color space"; "HDR preset 1" in the bench notes is its value 1). Measured 2026-11-19 (bench
	// traces/srcrange/hdrpreset-h1.txt, Verify, A80J): with Dolby Vision engaged, HEX70NUM1 makes
	// the receiver report BT.2020 colorimetry and moves every color - green -21%, blue +19%, red
	// +8%, yellow xy by 0.017 - while white stays put; a Dolby Vision re-engage does not cure it,
	// setting it back to 0 does, at once. So every engage (and the re-engage after an output
	// change, R11) reads it and sets it to 0 before the first DV patch. The value read goes into
	// the found state the first time a record has none (foundGamut: memory, and the INI record
	// unless the record is the R8 one, which is never kept there), so Off, exit and a later
	// session put it back (MuriDvRestore). Read where the transport can: network - the VIDEOGEN
	// status's HEX70 field; serial - 0x8070, the read the status readout uses. A value that
	// cannot be read is set to 0 all the same and stays "not recorded": Off then leaves it alone.
	//
	// The generator's HDR mode (cat 0x6F, the dialog's "Dynamic range") gets exactly the same
	// treatment, in the same read: measured 2026-11-19 14:57-15:00 (bench
	// traces/srcrange/hdrpreset-m1.txt, Verify, A80J), with Dolby Vision engaged HEX6fNUM1 / 2 /
	// 3 made the receiver report HDR10 / HLG / HDR10 instead of Dolby Vision - an HDR infoframe
	// added to the Dolby one. The A80J stayed in Dolby Vision (readings within 1%, one green
	// outlier in mode 3), but a TV-led Dolby Vision signal must not carry an HDR10 infoframe,
	// and another display may follow it. Network: the same VIDEOGEN read's HEX6f field; serial:
	// 0x806F, the read the status readout uses. Cat 0x70 is set first, then cat 0x6F (Off puts
	// them back in the reverse order, DolbyVisionTunnel::RestoreSteps).
	// 0 when both are at 0; otherwise the message ID of the setting the device did not take
	// (the engage then fails rather than measure wrong colors or send a wrong infoframe).
	UINT MuriDvEnsureOutputOff(int i)
	{
		MuriDvDevice& d = s_muriDvDevs[i];
		int hdr = -1, gamut = -1;
		MuriReadDvOutputSettings(&hdr, &gamut);
		bool record = false;
		if (d.haveFound && d.foundGamut < 0 && gamut >= 0) { d.foundGamut = gamut; record = true; }
		if (d.haveFound && d.foundHdr < 0 && hdr >= 0)     { d.foundHdr = hdr;     record = true; }
		if (record && d.restoreAll) MuriDvPersist(d);
		if (gamut != 0)
		{
			const bool ok = MuriCmdSingle(0x70, 0);
			CString note;
			note.Format(_T("Dolby Vision: cat 0x70 read %d; set to 0: %s"), gamut, ok ? _T("sent") : _T("FAILED"));
			MuriTraceNote(note);
			if (!ok) return IDS_GEN_MURI_DV_GAMUT_FAIL;
		}
		if (hdr != 0)
		{
			const bool ok = MuriCmdSingle(0x6F, 0);
			CString note;
			note.Format(_T("Dolby Vision: cat 0x6F read %d; set to 0: %s"), hdr, ok ? _T("sent") : _T("FAILED"));
			MuriTraceNote(note);
			if (!ok) return IDS_GEN_MURI_DV_HDR_FAIL;
		}
		return 0;
	}

	// Disengage the device record i, which the transport must address: the metadata, VSIF
	// and VSIF mode found before the first engage go back in that order (each must take,
	// MuriDvSet), then a normal black, then the cat-0x70 value found before the first engage
	// (DolbyVisionTunnel::RestoreSteps - that value last, after the black, which would switch it
	// off again). The FIRST command the device does not take ends it (no further
	// timeouts): the state is kept, in memory and in the INI, for a later attempt, and
	// *failKw names the command. A device that answered (it refused, or read back something
	// else) to a command before the black still gets the normal black as the black of last
	// resort. Only a complete restore clears the state. *autoOnly says the restore was the default metadata and VSIF mode Auto
	// only (no record of the rest); *blackFailed that the state went back but the closing black
	// did not go out.
	// A record no Murideo has answered for in THIS session (taken from the INI) names an
	// address nobody has proven - an open port is not a device: before the first SET the
	// device must identify itself (serial: MuriSerialIdentify, as Detect and Apply do) and
	// answer the 0x807F read. Without that nothing at all is sent, the record is kept, and
	// *unreachable is set - it means exactly "the device did not answer in this call" (a
	// device that answered and then could not be sent a frame is not unreachable here).
	// A SET that could not be sent, or got neither an acknowledgment nor a read reply,
	// clears `proven`: the next restore to that address proves the device again (another
	// serial device can enumerate on the same COM port after a replug).
	bool MuriDvRestore(int i, int* failKw, bool* autoOnly = NULL, bool* blackFailed = NULL, bool* unreachable = NULL)
	{
		MuriDvDevice& d = s_muriDvDevs[i];
		if (autoOnly) *autoOnly = d.haveFound && !d.restoreAll;
		if (blackFailed) *blackFailed = false;
		if (unreachable) *unreachable = false;
		if (d.haveFound && !d.proven)
		{
			CString idMsg;
			std::vector<BYTE> mode;
			if ((!s_muriUseNet && !MuriSerialIdentify(s_muriOpenPort, idMsg)) || !MuriDvRead(0x807F, mode, 1))
			{
				*failKw = 0x807F;
				if (unreachable) *unreachable = true;
				return false;
			}
			d.proven = true;
		}
		int st = 0;
		bool blackSent = false, blackOk = false;
		if (d.haveFound)
		{
			// Metadata, [VSIF,] VSIF mode, the normal black, then the HDR mode (cat 0x6F) and the
			// cat-0x70 value found before the first engage (MuriDvEnsureOutputOff), each when it
			// was recorded and was not 0 - with Dolby Vision off they are the device's own
			// settings again - cat 0x70 LAST: DolbyVisionTunnel::RestoreSteps. The first SET the
			// device does not take ends it; a black that did not go out does not (it is
			// reported, as before). A cat-0x6F / 0x70 SET not taken keeps the record, like a DV
			// SET that was not taken: the user sees IDS_GEN_MURI_DV_RESTORE_FAILED naming 0x006F
			// or 0x0070, and the next Off, output change or exit sends the whole restore again.
			int steps[DolbyVisionTunnel::RESTORE_MAX_STEPS];
			const int n = DolbyVisionTunnel::RestoreSteps(d.restoreAll, d.foundGamut, d.foundHdr, steps);
			for (int s = 0; s < n && st == 0; ++s)
			{
				const int kw = steps[s];
				if (kw == DolbyVisionTunnel::RESTORE_STEP_NORMAL_BLACK)
				{
					blackSent = true;
					blackOk = MuriNormalBlack();
				}
				else if (kw == 0x006F || kw == 0x0070)
				{
					if (!MuriCmdSingle(kw, (kw == 0x006F) ? d.foundHdr : d.foundGamut)) { st = DVSET_UNREACHABLE; *failKw = kw; }
				}
				else
				{
					const BYTE* data = (kw == 0x007D) ? d.foundMeta : (kw == 0x0080) ? d.foundVsif : &d.foundMode;
					const int len = (kw == 0x007D) ? DolbyVisionTunnel::PACKET_BYTES : (kw == 0x0080) ? DolbyVisionTunnel::VSIF_BYTES : 1;
					if ((st = MuriDvSet(kw, data, len)) != 0) *failKw = kw;
				}
			}
		}
		if (st != 0)
		{
			// The black of last resort, when the restore stopped before its own black and the
			// command reached the device (it refused, answered something else, answered wrongly
			// or not at all after taking the frame); only a frame that could not be sent at all
			// skips it. Costs at least one linger; on TCP after an unreachable result the black's
			// own connect can take the connect timeout. Decided from st, before and independently
			// of clearing `proven`. A stop after the black (the cat-0x6F / 0x70 SETs) sends no
			// second black: the first is up, and another would switch off a 0x70 that did land.
			if (st != DVSEND_NOT_SENT && !blackSent)
				MuriNormalBlack();
			if (st == DVSEND_NOT_SENT || st == DVSET_UNREACHABLE)
				d.proven = false;
			return false;
		}
		if (!blackSent) blackOk = MuriNormalBlack();	// engaged with no record: the black alone
		d.engaged = false;
		d.haveFound = false;
		d.foundGamut = DolbyVisionTunnel::FOUND_GAMUT_NOT_RECORDED;
		d.foundHdr = DolbyVisionTunnel::FOUND_HDR_NOT_RECORDED;
		MuriDvForget(d);
		if (!blackOk && blackFailed) *blackFailed = true;	// restored; only the black is missing
		return true;
	}

	CString MuriDvRestoreFailText(int kw)
	{
		CString msg;
		msg.Format(LS(IDS_GEN_MURI_DV_RESTORE_FAILED), CGDIGenerator_MuriModelName(), kw);
		return msg;
	}
	CString MuriDvRestoredNote(bool autoOnly, bool blackFailed = false)
	{
		CString s = LS(autoOnly ? IDS_GEN_MURI_DV_AUTO_NOTE : IDS_GEN_MURI_DV_RESTORED_NOTE);
		if (blackFailed)
		{
			CString b;
			b.Format(LS(IDS_GEN_MURI_DV_BLACK_FAILED), CGDIGenerator_MuriModelName());
			s += _T(" ") + b;
		}
		return s;
	}

	// The engage failed because the device did not take cat 0x70 = 0 or cat 0x6F = 0
	// (MuriDvEnsureOutputOff; failId is its message, IDS_GEN_MURI_DV_GAMUT_FAIL or
	// IDS_GEN_MURI_DV_HDR_FAIL): the message names the setting, and what was found goes back
	// (MuriDvRestore), as after any other failed engage. Returns false for the caller to return.
	bool MuriDvOutputFailed(int i, UINT failId, CString& msgOut)
	{
		msgOut.Format(LS(failId), CGDIGenerator_MuriModelName());
		int rk = 0;
		bool autoOnly = false, blackFailed = false;
		msgOut += _T(" ");
		msgOut += MuriDvRestore(i, &rk, &autoOnly, &blackFailed) ? MuriDvRestoredNote(autoOnly, blackFailed) : MuriDvRestoreFailText(rk);
		return false;
	}

	// A device's Dolby Vision state read before anything is armed (0x807F, 0x8080, 0x807D),
	// taken in as the found state of record i, which has none: what the device holds, kept in the
	// INI before anything is sent - unless it is HCFR's armed state, left engaged by an earlier
	// session with no record of what it had: then the R8 rule (DolbyVisionOffFoundState) - the
	// default metadata block goes back, then the VSIF mode, to Auto - the device's own state
	// after a reboot (UART document Table-38: "It always sets to auto mode after reboot") - and
	// the VSIF is left as it is (RestoreKeywords); nothing is kept in the INI. A found state
	// that is itself Dolby Vision on goes back as DV off (R8, MuriDvOffIfFoundOn). The cat-0x70
	// and cat-0x6F values are read later (MuriDvEnsureOutputOff). The device answered all three
	// reads: it is proven. For MuriDvEngage and the settings Apply (MuriDvApplyChoice).
	void MuriDvTakeFound(int i, BYTE mode, const BYTE* fv, const BYTE* fm)
	{
		using namespace DolbyVisionTunnel;
		MuriDvDevice& d = s_muriDvDevs[i];
		d.proven = true;
		d.foundGamut = FOUND_GAMUT_NOT_RECORDED;
		d.foundHdr = FOUND_HDR_NOT_RECORDED;
		if (IsHcfrArmedState(mode, fv, fm))
		{
			DolbyVisionOffFoundState(&d.foundMode, d.foundMeta);
			d.restoreAll = false;
			d.haveFound = true;
			return;
		}
		d.foundMode = mode;
		memcpy(d.foundVsif, fv, VSIF_BYTES);
		memcpy(d.foundMeta, fm, PACKET_BYTES);
		d.restoreAll = true;
		d.haveFound = true;
		MuriDvOffIfFoundOn(d);
		MuriDvPersist(d);
	}

	// Engage the device addressed now: remember what it has (first time only), arm VSIF mode
	// User and the Dolby VSIF, send the packet for the run mode, READ BOTH BACK, and put the
	// DV black up. A packet that does not echo is a failure, not a silent success: an open
	// port is not a device. On a failure after anything was sent, what was found goes back;
	// msgOut then says whether that worked. Returns false with msgOut set on a failure.
	bool MuriDvEngage(int runMode, CString& msgOut)
	{
		using namespace DolbyVisionTunnel;
		msgOut.Empty();
		const int i = MuriDvNow();		// takes in the INI's record when memory has none
		std::vector<BYTE> got;
		BYTE pkt[PACKET_BYTES], vsif[VSIF_BYTES];
		// The container: the active reference's (MuriDvContainerNow), read at this engage. None
		// (not a DCI-P3/D65 or Rec2020 reference): refused - nothing is armed, and a device that
		// has Dolby Vision state of HCFR's leaves it (MuriDvLeaveForNormal: what was found goes
		// back, then a normal black), as the 0 - 255 refusal of round 2 did.
		const int container = MuriDvContainerNow();
		if (container == CONTAINER_NONE)
		{
			msgOut = CGDIGenerator_MuriDvNoContainerText();
			CString more;
			if (!MuriDvLeaveForNormal(more)) { msgOut += _T(" "); msgOut += more; }
			return false;
		}
		// The packet declares the range of HCFR's patches - RGB_16_235, the generator page's
		// range, as it stands at this engage: 16 - 235, the device's own matrix; 0 - 255, the
		// full-range matrix with a zero luma offset - and the container (BuildMetadataPacket). The
		// record keeps both (fullRange, container), and every DV patch and DV black is encoded
		// for them.
		const bool full = GetConfig()->GetProfileInt("GDIGenerator", "RGB_16_235", 1) == 0;
		BuildMetadataPacket(runMode, pkt, full, container);
		BuildDolbyVsif(vsif);
		// Already engaged in this mode, range and container: confirm instead of re-arming (a
		// re-sent VSIF can make the sink re-sync). The device forgets the user VSIF on a power
		// cycle. A range changed since the engage (the generator page's OK), or a reference whose
		// container differs (References, or a document that brings its own), arms again below,
		// so the next engage - every measurement's Init, a settings Apply that engages or
		// re-engages - sends the packet for the new range and container before any patch.
		if (s_muriDvDevs[i].engaged && s_muriDvDevs[i].runMode == runMode && s_muriDvDevs[i].fullRange == full
			&& s_muriDvDevs[i].container == container)
		{
			std::vector<BYTE> mode;
			if (MuriDvRead(0x807F, mode, 1) && mode[0] == 1
				&& MuriDvRead(0x807D, got, PACKET_BYTES) && memcmp(&got[0], pkt, PACKET_BYTES) == 0)
			{
				const UINT failId = MuriDvEnsureOutputOff(i);	// cat 0x70 and 0x6F still 0
				return failId == 0 || MuriDvOutputFailed(i, failId, msgOut);
			}
			s_muriDvDevs[i].engaged = false;		// not as we left it: arm again below
		}
		// No record (in memory or in the INI): read what the device holds and take it in
		// (MuriDvTakeFound: only a state that is not HCFR's armed one is recorded, and kept in
		// the INI before anything is sent).
		if (!s_muriDvDevs[i].haveFound)
		{
			std::vector<BYTE> mode, fv, fm;
			int kw = 0;
			if (!MuriDvRead(0x807F, mode, 1)) kw = 0x807F;
			else if (!MuriDvRead(0x8080, fv, VSIF_BYTES)) kw = 0x8080;
			else if (!MuriDvRead(0x807D, fm, PACKET_BYTES)) kw = 0x807D;
			if (kw)
			{
				msgOut.Format(LS(IDS_GEN_MURI_DV_NO_REPLY), CGDIGenerator_MuriModelName(), kw);
				return false;			// nothing was sent
			}
			MuriDvTakeFound(i, mode[0], &fv[0], &fm[0]);
		}
		const BYTE user = 1;
		int kw = 0, st = 0;
		UINT fail = 0;
		{
			// The device must answer before anything is armed (it did above when there was no
			// record; with one from the INI this is the first word with it this session).
			std::vector<BYTE> probe;
			if (!s_muriDvDevs[i].proven && !MuriDvRead(0x807F, probe, 1))
			{
				msgOut.Format(LS(IDS_GEN_MURI_DV_NO_REPLY), CGDIGenerator_MuriModelName(), 0x807F);
				return false;			// nothing was sent
			}
			s_muriDvDevs[i].proven = true;
		}
		// The generator's cat-0x70 setting and HDR mode at 0 before anything is armed (MuriDvEnsureOutputOff);
		// not taken, the engage fails here, before any Dolby Vision SET, and what was found goes
		// back.
		{
			const UINT failId = MuriDvEnsureOutputOff(i);
			if (failId) return MuriDvOutputFailed(i, failId, msgOut);
		}
		// One normal-mode black first, every engage (R18). An acknowledged 0x007C does not take
		// the screen back from a built-in pattern - the generator went on showing pattern 28
		// under DV patches that were all acknowledged - while a 0x008C patch does (rig
		// 2026-11-17 14:47-15:05). Sent before the VSIF is armed, so it is an ordinary SDR
		// black; the DV black below then replaces it. Not a condition of the engage: a black
		// that did not go out is noted and the SETs below still decide. A pattern put up while
		// engaged is taken back by the 0x0062 select every DV patch now carries (MuriDvPatch);
		// this black stays, as it also resets format, range, cat 0x70 and cat 0x6F in one
		// command (rig 2026-11-20).
		if (!MuriNormalBlack())
			MuriTraceNote(_T("Dolby Vision: the normal black before the engage did not go out"));
		if ((st = MuriDvSet(0x007F, &user, 1)) != 0) kw = 0x007F;
		else if ((st = MuriDvSet(0x0080, vsif, VSIF_BYTES)) != 0) kw = 0x0080;
		else if ((st = MuriDvSet(0x007D, pkt, PACKET_BYTES)) != 0) kw = 0x007D;
		if (kw) fail = IDS_GEN_MURI_DV_SEND_FAIL;
		else if (!MuriDvRead(0x807D, got, PACKET_BYTES)) { kw = 0x807D; fail = IDS_GEN_MURI_DV_NO_REPLY; }
		else if (memcmp(&got[0], pkt, PACKET_BYTES) != 0) { kw = 0x807D; fail = IDS_GEN_MURI_DV_NO_ECHO; }
		else if (!MuriDvRead(0x8080, got, VSIF_BYTES)) { kw = 0x8080; fail = IDS_GEN_MURI_DV_NO_REPLY; }
		else if (memcmp(&got[0], vsif, VSIF_BYTES) != 0) { kw = 0x8080; fail = IDS_GEN_MURI_DV_NO_ECHO; }
		else if ((st = MuriDvBlack(full, container)) > 0 || st == DVSEND_NOT_SENT)
		{	// kw: 0x007C, or the 0x0062 pattern select after it (MuriDvPatch)
			kw = s_muriDvPatchKw;
			fail = (st > 0) ? IDS_GEN_MURI_DV_PATCH_REFUSED : IDS_GEN_MURI_DV_SEND_FAIL;
		}
		if (fail == IDS_GEN_MURI_DV_SEND_FAIL && (st == DVSEND_NOT_SENT || st == DVSET_UNREACHABLE))
			s_muriDvDevs[i].proven = false;		// the restore below proves it again first
		if (fail)
		{
			if (fail == IDS_GEN_MURI_DV_PATCH_REFUSED) msgOut.Format(LS(fail), CGDIGenerator_MuriModelName(), kw, st);
			else msgOut.Format(LS(fail), CGDIGenerator_MuriModelName(), kw);
			int rk = 0;
			bool autoOnly = false, blackFailed = false;
			msgOut += _T(" ");
			msgOut += MuriDvRestore(i, &rk, &autoOnly, &blackFailed) ? MuriDvRestoredNote(autoOnly, blackFailed) : MuriDvRestoreFailText(rk);
			return false;
		}
		s_muriDvDevs[i].engaged = true;
		s_muriDvDevs[i].runMode = runMode;
		s_muriDvDevs[i].fullRange = full;
		s_muriDvDevs[i].container = container;
		return true;
	}

	// Before any normal-mode picture command (a built-in pattern, a category setting, the
	// SIX-G survey): the device addressed now leaves Dolby Vision first - including a record
	// left in the INI by an earlier session. The DV setting is not touched, so the next
	// measurement engages again. False (msgOut set) when the device did not take the restore;
	// the caller then sends nothing. noteOut, when given, receives what a restore did.
	bool MuriDvLeaveForNormal(CString& msgOut, CString* noteOut)
	{
		const int i = MuriDvNow();
		if (!MuriDvHasState(i)) return true;
		int kw = 0;
		bool autoOnly = false, blackFailed = false;
		if (MuriDvRestore(i, &kw, &autoOnly, &blackFailed))
		{
			if (noteOut) *noteOut = MuriDvRestoredNote(autoOnly, blackFailed);
			return true;		// restored: the caller proceeds even if the black did not show
		}
		msgOut = MuriDvRestoreFailText(kw);
		return false;
	}

	// Restore device record i wherever it is: address it, restore, and leave the transport
	// closed and the model as it was (the next operation reconnects from the settings).
	bool MuriDvRestoreElsewhere(int i, int* failKw, bool* unreachable = NULL)
	{
		const int model = s_muriModel;
		const MuriDvDevice d = s_muriDvDevs[i];
		MuriDisconnect();
		s_muriModel = d.model;
		// The configured API port, not whatever an earlier Init left (23 before any).
		MuriSetTcpPort(GetConfig()->GetProfileInt("GDIGenerator", "MuriTcpPort", 23));
		bool reached = MuriConnect(d.useNet, d.ip, d.com, true) && MuriDvKeyNow() == d.key;
		bool unr = !reached;
		bool ok = reached && MuriDvRestore(i, failKw, NULL, NULL, &unr);
		if (!ok && *failKw == 0) *failKw = 0x807F;		// not reached
		if (unreachable) *unreachable = !ok && unr;
		MuriDisconnect();
		s_muriModel = model;
		return ok;
	}

	// The device the configured output addresses: "" when the output is not a Murideo.
	CString MuriDvSelectedKey()
	{
		const int mode = GetConfig()->GetProfileInt("GDIGenerator", "DisplayMode", DISPLAY_DEFAULT_MODE);
		if (mode == DISPLAY_SIXG)
			return MuriDvKey(1, false, CString(), GetConfig()->GetProfileString("GDIGenerator", "SixGComPort", ""));
		if (mode == DISPLAY_MURIDEO)
			return MuriDvKey(0, GetConfig()->GetProfileInt("GDIGenerator", "MuriUseNetwork", 1) != 0,
				GetConfig()->GetProfileString("GDIGenerator", "MuriIp", ""),
				GetConfig()->GetProfileString("GDIGenerator", "MuriComPort", ""));
		return CString();
	}
}

// --- Preset tables, derived from the SEVEN-G itself ---------------------------
// Both tables below are extracted from the generator's own web interface, where each
// button's HTML id IS the command it sends - id='HEX61NUM12' is cat 0x61 timing 12,
// id='HEX62NUM196BER1' is cat 0x62 NUM 196 BER 1 - with the name in the adjacent cell.
// Spot-confirmed against hardware through WebReq.CGI?button=VIDEOGEN, which echoes the
// device's settled state (timing 31 came back as 3840x2160@24Hz).
struct MuriItem { const char* group; const char* name; int id; };

static const MuriItem kMuriTimings[] =
{
	{ "HD",     "720p 60Hz",               12 }, { "HD",     "720p 59.94Hz",            13 }, { "HD",     "1080i 60Hz",              14 },
	{ "HD",     "1080i 59.94Hz",           15 }, { "HD",     "1080p 30Hz",              16 }, { "HD",     "1080p 29.97Hz",           17 },
	{ "HD",     "1080p 24Hz",              18 }, { "HD",     "1080p 23.976Hz",          19 }, { "HD",     "1080p 60Hz",              20 },
	{ "HD",     "1080p 59.94Hz",           21 }, { "HD",     "720p 50Hz",               24 }, { "HD",     "1080i 50Hz",              25 },
	{ "HD",     "1080p 25Hz",              26 }, { "HD",     "1080p 50Hz",              27 },
	{ "UHD",    "2160p 30Hz",              28 }, { "UHD",    "2160p 29.97Hz",           29 }, { "UHD",    "2160p 25Hz",              30 },
	{ "UHD",    "2160p 24Hz",              31 }, { "UHD",    "2160p 23.98Hz",           32 }, { "UHD",    "2160p 60Hz",              34 },
	{ "UHD",    "2160p 59.94Hz",           35 }, { "UHD",    "2160p 50Hz",              36 },
	{ "4K-DCI", "4096x2160 30Hz",          53 }, { "4K-DCI", "4096x2160 29.97Hz",       54 }, { "4K-DCI", "4096x2160 25Hz",          55 },
	{ "4K-DCI", "4096x2160 24Hz",          33 }, { "4K-DCI", "4096x2160 23.976Hz",      56 }, { "4K-DCI", "4096x2160 60Hz",          57 },
	{ "4K-DCI", "4096x2160 59.94Hz",       58 }, { "4K-DCI", "4096x2160 50Hz",          59 },
	{ "2K-DCI", "2048x1080 30Hz",          73 }, { "2K-DCI", "2048x1080 29.97Hz",       74 }, { "2K-DCI", "2048x1080 25Hz",          75 },
	{ "2K-DCI", "2048x1080 24Hz",          76 }, { "2K-DCI", "2048x1080 23.976Hz",      77 }, { "2K-DCI", "2048x1080 60Hz",          78 },
	{ "2K-DCI", "2048x1080 59.94Hz",       79 }, { "2K-DCI", "2048x1080 50Hz",          80 },
	{ "VESA",   "VGA 640x480",              0 }, { "VESA",   "SVGA 800x600",             1 }, { "VESA",   "XGA 1024x768",             2 },
	{ "VESA",   "XGA+ 1152x864",           72 }, { "VESA",   "WXGA 1280x768",            3 }, { "VESA",   "HD 1360x768",              4 },
	{ "VESA",   "SXGA+ 1280x960",           5 }, { "VESA",   "SXGA+ 1400x1050",          7 }, { "VESA",   "WXGA+ 1440x900",          69 },
	{ "VESA",   "HD 1600x900",             70 }, { "VESA",   "UXGA 1600x1200",           8 }, { "VESA",   "WUXGA 1920x1200",          9 },
	{ "SD",     "480i 59.94Hz",            10 }, { "SD",     "480p 59.94Hz",            11 }, { "SD",     "576i 50Hz",               22 },
	{ "SD",     "576p 50Hz",               23 },
	{ "3D",     "720p 60Hz (3D-FP)",       37 }, { "3D",     "720p 59.94Hz (3D-FP)",    38 }, { "3D",     "1080p 24Hz (3D-FP)",      39 },
	{ "3D",     "1080p 23.976Hz (3D-FP)",  40 }, { "3D",     "720p 50Hz (3D-FP)",       41 },
	{ "Auto",   "TV Preferred Timing",     42 },
	{ "Custom", "USER-1",                  43 }, { "Custom", "USER-2",                  44 }, { "Custom", "USER-3",                  45 },
	{ "Custom", "USER-4",                  46 }, { "Custom", "USER-5",                  47 }, { "Custom", "USER-6",                  48 },
	{ "Custom", "USER-7",                  49 }, { "Custom", "USER-8",                  50 }, { "Custom", "USER-9",                  51 },
	{ "Custom", "USER-10",                 52 },
};
static const int kMuriTimingN = sizeof(kMuriTimings) / sizeof(kMuriTimings[0]);

// Patterns carry a bank (BER) and the wire id is NUM | BER<<8 - see MuriCmdDouble. NUM
// is therefore a byte and never exceeds 255; a bank is not a category. Bank 0 holds the
// built-in video groups, bank 1 the stills groups and the Dolby Vision run, and banks 1
// and 2 the DVS DV and HLG image sets (composed ids 472-578). Those two have no button
// anywhere in the device's web interface: their ids come from the SEVEN-G UART command
// spec v2.04 table 6, confirmed on hardware at 472, 511 and 578, and their names were
// read off the device's OSD. Each DV/HLG row in MuriPatterns.inc carries the spec's
// asset name in a trailing comment so any id can be traced back.
struct MuriPat { const char* group; const char* name; int id; int ber; };
static const MuriPat kMuriPatterns[] =
{
#include "MuriPatterns.inc"
};
static const int kMuriPatternN = sizeof(kMuriPatterns) / sizeof(kMuriPatterns[0]);

struct MuriCs { const char* name; int id; };
// The cat-99 colour-space enum, canonical. NOTE: nothing calls the accessors below - the
// settings dialog has separate Format and Range combos rather than one colour-space combo, and
// derives the same id arithmetically in CMuriSettingsDlg::ComboCsId. This table is therefore
// documentation, not the live path: keep the two in step, and do not assume editing this changes
// behaviour. The id also travels in every 0x008C patch - see MuriCmdRgbTriplet.
static const MuriCs kMuriColorSpaces[] =
{
	{ "RGB (0-255)", 0 }, { "RGB (16-235)", 1 }, { "YC 4:4:4 (16-235)", 2 },
	{ "YC 4:2:2 (16-235)", 3 }, { "YC 4:2:0 (16-235)", 4 },
};
static const int kMuriCsN = sizeof(kMuriColorSpaces) / sizeof(kMuriColorSpaces[0]);

// Generic group/item helpers over a MuriItem table (mirrors the DVDO pattern accessors).
template<class T> static int MuriGroups(const T* t, int n, const char* out[], int maxN)
{
	int c = 0;
	for (int i = 0; i < n && c < maxN; ++i)
	{
		bool seen = false;
		for (int j = 0; j < c; ++j) if (strcmp(out[j], t[i].group) == 0) { seen = true; break; }
		if (!seen) out[c++] = t[i].group;
	}
	return c;
}
template<class T> static int MuriItemsInGroup(const T* t, int n, int gi, int idxOut[], int maxN)
{
	const char* g[24]; int ng = MuriGroups(t, n, g, 24);
	if (gi < 0 || gi >= ng) return 0;
	int c = 0;
	for (int i = 0; i < n && c < maxN; ++i) if (strcmp(t[i].group, g[gi]) == 0) idxOut[c++] = i;
	return c;
}

// SIX-G tables (Murideo SG01H-40G-S04 UART CMD V0.33). Same row types as the Seven-G's,
// so every accessor below serves whichever model is selected.
static const MuriItem kSixGTimings[] =
{
#include "SixGTimings.inc"
};
static const int kSixGTimingN = sizeof(kSixGTimings) / sizeof(kSixGTimings[0]);
static const MuriPat kSixGPatterns[] =
{
#include "SixGPatterns.inc"
};
static const int kSixGPatternN = sizeof(kSixGPatterns) / sizeof(kSixGPatterns[0]);
#define MURI_TIMINGS  (s_muriModel == 1 ? kSixGTimings  : kMuriTimings)
#define MURI_TIMING_N (s_muriModel == 1 ? kSixGTimingN  : kMuriTimingN)
#define MURI_PATS     (s_muriModel == 1 ? kSixGPatterns : kMuriPatterns)
#define MURI_PAT_N    (s_muriModel == 1 ? kSixGPatternN : kMuriPatternN)

// --- Externs for the prop page ------------------------------------------------
int         CGDIGenerator_MuriTimingGroups()          { const char* g[16]; return MuriGroups(MURI_TIMINGS, MURI_TIMING_N, g, 16); }
const char* CGDIGenerator_MuriTimingGroupName(int gi) { const char* g[16]; int n = MuriGroups(MURI_TIMINGS, MURI_TIMING_N, g, 16); return (gi>=0&&gi<n)?g[gi]:""; }
int         CGDIGenerator_MuriTimingCount(int gi)     { int idx[80]; return MuriItemsInGroup(MURI_TIMINGS, MURI_TIMING_N, gi, idx, 80); }
const char* CGDIGenerator_MuriTimingName(int gi,int i){ int idx[80]; int n=MuriItemsInGroup(MURI_TIMINGS,MURI_TIMING_N,gi,idx,80); return (i>=0&&i<n)?MURI_TIMINGS[idx[i]].name:""; }
int         CGDIGenerator_MuriTimingId(int gi,int i)  { int idx[80]; int n=MuriItemsInGroup(MURI_TIMINGS,MURI_TIMING_N,gi,idx,80); return (i>=0&&i<n)?MURI_TIMINGS[idx[i]].id:-1; }
bool        CGDIGenerator_MuriFindTiming(int id,int& gi,int& ii)
{
	const char* g[16]; int ng=MuriGroups(MURI_TIMINGS,MURI_TIMING_N,g,16);
	for (int a=0;a<ng;++a){int idx[80];int n=MuriItemsInGroup(MURI_TIMINGS,MURI_TIMING_N,a,idx,80);for(int b=0;b<n;++b)if(MURI_TIMINGS[idx[b]].id==id){gi=a;ii=b;return true;}}
	return false;
}

int         CGDIGenerator_MuriPatGroups()          { const char* g[24]; return MuriGroups(MURI_PATS, MURI_PAT_N, g, 24); }
const char* CGDIGenerator_MuriPatGroupName(int gi) { const char* g[24]; int n = MuriGroups(MURI_PATS, MURI_PAT_N, g, 24); return (gi>=0&&gi<n)?g[gi]:""; }
int         CGDIGenerator_MuriPatCount(int gi)     { int idx[256]; return MuriItemsInGroup(MURI_PATS, MURI_PAT_N, gi, idx, 256); }
const char* CGDIGenerator_MuriPatName(int gi,int i){ int idx[256]; int n=MuriItemsInGroup(MURI_PATS,MURI_PAT_N,gi,idx,256); return (i>=0&&i<n)?MURI_PATS[idx[i]].name:""; }
int         CGDIGenerator_MuriPatId(int gi,int i)  { int idx[256]; int n=MuriItemsInGroup(MURI_PATS,MURI_PAT_N,gi,idx,256); return (i>=0&&i<n)?MURI_PATS[idx[i]].id:-1; }
int         CGDIGenerator_MuriPatBer(int gi,int i) { int idx[256]; int n=MuriItemsInGroup(MURI_PATS,MURI_PAT_N,gi,idx,256); return (i>=0&&i<n)?MURI_PATS[idx[i]].ber:0; }
bool        CGDIGenerator_MuriFindPat(int id,int ber,int& gi,int& ii)
{
	// Match id AND bank: the table has 555 rows and 232 NUM values recur in more than one bank,
	// so id alone would
	// resolve to whichever bank sorts first and restore the wrong group/pattern.
	const char* g[24]; int ng=MuriGroups(MURI_PATS,MURI_PAT_N,g,24);
	for (int a=0;a<ng;++a){int idx[256];int n=MuriItemsInGroup(MURI_PATS,MURI_PAT_N,a,idx,256);for(int b=0;b<n;++b)if(MURI_PATS[idx[b]].id==id&&MURI_PATS[idx[b]].ber==ber){gi=a;ii=b;return true;}}
	return false;
}

int         CGDIGenerator_MuriCsCount()       { return kMuriCsN; }
const char* CGDIGenerator_MuriCsName(int i)   { return (i>=0&&i<kMuriCsN)?kMuriColorSpaces[i].name:""; }
int         CGDIGenerator_MuriCsId(int i)     { return (i>=0&&i<kMuriCsN)?kMuriColorSpaces[i].id:0; }
int         CGDIGenerator_MuriCsIndexForId(int id) { for(int i=0;i<kMuriCsN;++i) if(kMuriColorSpaces[i].id==id) return i; return 0; }

// Detect/Test: for network, GET the device root and report the HTTP status; for
// serial, open the port and report.
bool CGDIGenerator_MuriTestConnection(bool useNet, const CString& ip, const CString& comPort, CString& msgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	if (useNet && s_muriModel == 0)
	{
		if (s_muriOpen) MuriClose();		// switching transports releases the COM handle
		s_muriUseNet = true; s_muriIp = ip;	// Detect/Test adopts the address it is testing
		if (ip.IsEmpty()) { msgOut = LS(IDS_GEN_ENTER_MURI_IP_FIRST); return false; }
		HINTERNET hI = MuriInet();
		CString url; url.Format(_T("http://%s/"), (LPCTSTR)ip);
		HINTERNET hU = hI ? InternetOpenUrl(hI, url, NULL, 0, INTERNET_FLAG_NO_UI | INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE, 0) : NULL;
		DWORD st = 0, len = sizeof(st), idx = 0; bool ok = (hU != NULL);
		if (hU) { HttpQueryInfo(hU, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &st, &len, &idx); InternetCloseHandle(hU); }
		// Unreached: forget the address again. Left in s_muriIp, a mistyped address would
		// outlive this failure - the non-establishing MuriConnect keeps any non-empty live
		// address, and the sweep's Retry re-tries the same one - until a Release. Empty,
		// the next operation re-adopts the configured (last proven) address.
		if (!ok) s_muriIp.Empty();
		if (ok)
		{
			CString sum;
			if (MuriStatusSummary(sum) && !sum.IsEmpty())
				msgOut.Format(LS(IDS_GEN_MURI_CONNECTED_NET), (LPCTSTR)ip, (LPCTSTR)sum);
			else
				msgOut.Format(LS(IDS_GEN_MURI_REACHED_NOSTATUS), (LPCTSTR)ip, (unsigned long)st);
		}
		else { DWORD e = GetLastError(); msgOut.Format(LS(IDS_GEN_MURI_UNREACHABLE), (LPCTSTR)ip, (unsigned long)e); }
		return ok;
	}
	// Serial: open the port, then identify the device on it.
	bool wasOpen = s_muriOpen;	// same only-close-what-we-opened rule as the DVDO probe
	if (!MuriConnect(false, ip, comPort, true /*Detect/Test adopts the selected port*/)) { msgOut = s_muriDiag; return false; }
	bool isMuri = MuriSerialIdentify(comPort, msgOut);
	// Failed to identify: close UNCONDITIONALLY, as MuriApplyOutput does. MuriConnect
	// (establish) closed whatever was open and opened the SELECTED port, so wasOpen says
	// nothing about this one - and the measurement path reuses an open handle without
	// re-checking it, with no reply read on a serial patch send. Left adopted, every
	// patch of the next sweep would be written into the wrong adapter and "succeed".
	if (!isMuri || !wasOpen)
		MuriClose();
	return isMuri;
}

// Apply output settings. Each is skipped when < 0: timing (cat 97), colour space
// (cat 99), BT.2020 gamut (cat 112: 0=BT.709,1=BT.2020), HDR mode (cat 0x6F:
// 0=SDR,1=HDR,2=HLG), colour depth (cat 100: 0=8bit,1=10bit).
CString CGDIGenerator_MuriActivePort() { CSingleLock lock ( &s_genSerialLock, TRUE ); return MuriActivePort(); }
CString CGDIGenerator_MuriActiveIp()   { CSingleLock lock ( &s_genSerialLock, TRUE ); return MuriActiveIp(); }

// Model selection for the shared Murideo code: 0 = SEVEN-G, 1 = SIX-G. Changing model
// releases the serial port, which belongs to the other device.
int  CGDIGenerator_MuriModel() { return s_muriModel; }
void CGDIGenerator_MuriSetModel(int model)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	model = (model == 1) ? 1 : 0;
	if (model != s_muriModel) { MuriDisconnect(); s_muriModel = model; }
}
// The product name the user sees, for a model (0 = SEVEN-G, 1 = SIX-G) or the selected one.
const char* CGDIGenerator_MuriModelNameOf(int model) { return (model == 1) ? "Murideo SIX-G" : "Murideo SEVEN-G"; }
const char* CGDIGenerator_MuriModelName() { return CGDIGenerator_MuriModelNameOf(s_muriModel); }
// The config key for the selected model: the SEVEN-G's Muri* keys, or the same names with
// a SixG prefix, so the two devices never share a port or a setting.
CString CGDIGenerator_MuriKey(LPCSTR muriKey)
{
	if (s_muriModel == 1 && strncmp(muriKey, "Muri", 4) == 0) return CString("SixG") + (muriKey + 4);
	return CString(muriKey);
}

static bool MuriSendBlackKnown(int csId, int depth);	// defined after MuriSessionColorSpace

// Dolby Vision with HCFR's patch range at 0 - 255 is a real setup (Kyle, 2026-11-19, from Light
// Illusion's public Dolby Vision page: in Calibrate / Relative, LG TVs use their own range -
// limited up to 2025 models, full on 2026 webOS models - on the SIX-G and SEVEN-G too), so it is
// no longer refused: the engage sends full-range codes and the full-range packet (MuriDvEngage).
// What the user is told instead is this one informative note, IDS_GEN_MURI_DV_FULL_RANGE, when
// the combination comes into being: the settings dialog's Apply that engages or keeps Dolby
// Vision engaged with 0 - 255, the generator page's OK that switches to 0 - 255 while Dolby
// Vision is set, and the first measurement Init of a session that finds it (onlyIfNotShown) if
// neither of those said it this session. True with msgOut set when the setting engages and the
// range is 0 - 255 (and, with onlyIfNotShown, the note was not said yet); marks it said.
static bool s_muriDvFullNoteShown = false;
bool CGDIGenerator_MuriDvFullRangeNote(int dvSetting, BOOL b16_235, CString& msgOut, bool onlyIfNotShown)
{
	if (!DolbyVisionTunnel::SettingEngages(dvSetting) || b16_235) return false;
	if (onlyIfNotShown && s_muriDvFullNoteShown) return false;
	msgOut = LS(IDS_GEN_MURI_DV_FULL_RANGE);
	s_muriDvFullNoteShown = true;
	return true;
}

// Dolby Vision is a PQ wide-gamut format: its packet declares DCI-P3/D65 or BT.2020 primaries,
// the container of the active reference (MuriDvContainerNow). Another reference is refused (Kyle,
// 2026-11-20) where the 0 - 255 range was refused in round 2: the measurement Init (MuriDvEngage,
// one box with m_initShowedError) and the settings dialog's Apply (CGDIGenerator_MuriDvRefusesReference,
// before anything is sent). The References entries are named as that page's Standard combo shows
// them (GetColorStandardName).
CString CGDIGenerator_MuriDvNoContainerText()
{
	CString cur = GetColorStandardName(GetColorReference().m_standard);
	if (cur.IsEmpty()) cur = _T("?");
	CString s;
	s.Format(LS(IDS_GEN_MURI_DV_NEEDS_WIDE_GAMUT), (LPCTSTR)GetColorStandardName(UHDTV), (LPCTSTR)GetColorStandardName(UHDTV2),
		(LPCTSTR)GetColorStandardName(UHDTV3), (LPCTSTR)GetColorStandardName(UHDTV4), (LPCTSTR)cur);
	return s;
}
// True with msgOut set when the Dolby Vision choice engages and the active reference has no
// container: the settings dialog's Apply refuses then, before anything is sent.
bool CGDIGenerator_MuriDvRefusesReference(int dvSetting, CString& msgOut)
{
	if (!DolbyVisionTunnel::SettingEngages(dvSetting) || MuriDvContainerNow() != DolbyVisionTunnel::CONTAINER_NONE) return false;
	msgOut = CGDIGenerator_MuriDvNoContainerText();
	return true;
}
// The settings dialog's read-only container line: the container the next engage declares, from
// the active reference ("Dolby Vision container: Rec.2020 (References: P3 in Rec.2020)"), or none.
CString CGDIGenerator_MuriDvContainerLine()
{
	const int c = MuriDvContainerNow();
	CString ref = GetColorStandardName(GetColorReference().m_standard);
	if (ref.IsEmpty()) ref = _T("?");
	CString s;
	if (c == DolbyVisionTunnel::CONTAINER_NONE)
		s.Format(LS(IDS_GEN_MURI_DV_CONTAINER_NONE), (LPCTSTR)ref);
	else
		s.Format(LS(IDS_GEN_MURI_DV_CONTAINER), (LPCTSTR)GetColorStandardName(c == DolbyVisionTunnel::CONTAINER_BT2020 ? UHDTV2 : UHDTV),
			(LPCTSTR)ref);
	return s;
}

// The settings dialog's Dolby Vision choice (DolbyVisionTunnel's setting index) for the device
// the transport addresses now (connected, lock held), made to match what the device holds
// (Kyle, 2026-11-20): the choice is compared with the device's ACTUAL Dolby Vision state, read
// at this Apply - not with the choice the dialog opened with, nor the stored one
// (DolbyVisionTunnel::DvApplyActionFor). The reads are the three the engage makes (0x807F,
// 0x8080, 0x807D), made when the choice engages and when it is Off with no HCFR record (an Off
// with a record takes the Off path without them, DvApplyNeedsRead). The found state they give
// is taken in when the record has none (MuriDvTakeFound), so an engage does not read again.
//   CONFIRM - armed in this run mode, range and container: nothing is armed; the record says engaged, and
//     MuriDvEnsureOutputOff checks cat 0x70 / 0x6F (one status read; a SET only for one not 0).
//   ENGAGE - MuriDvEngage arms (the record's `engaged` is cleared first: the device is not as
//     HCFR left it, so the engage does not make its own confirm reads).
//   OFF - what was found before the first engage goes back (this session's record, else the
//     INI's, else - a device left armed with no record - the default metadata and VSIF mode
//     Auto), then a normal black (MuriDvRestore).
//   NOTHING - Off with nothing of HCFR's on the device: nothing is sent. Also Off with no record
//     when the reads got no reply (a transcript note says so): nothing of HCFR's to undo.
// False with msgOut set on a failure, including an engaging choice whose reads got no reply (the
// device's state is then not known and nothing is sent). True with msgOut set: done, with a note
// (the closing black of an Off did not go out).
static bool MuriDvApplyChoice(int setting, CString& msgOut)
{
	using namespace DolbyVisionTunnel;
	msgOut.Empty();
	const int i = MuriDvNow();		// takes in the INI's record when memory has none
	const bool full = GetConfig()->GetProfileInt("GDIGenerator", "RGB_16_235", 1) == 0;
	// The container of the active reference; none refuses an engaging choice before any read
	// (the dialog has refused already, CGDIGenerator_MuriDvRefusesReference; this keeps the rule
	// whatever the caller).
	const int container = MuriDvContainerNow();
	if (SettingEngages(setting) && container == CONTAINER_NONE)
	{
		msgOut = CGDIGenerator_MuriDvNoContainerText();
		return false;
	}
	const bool record = MuriDvHasState(i);
	int device = DV_DEVICE_UNREADABLE, devMode = RUN_MODE_DEFAULT, kw = 0, devContainer = CONTAINER_P3_D65;
	bool devFull = false;
	std::vector<BYTE> mode, fv, fm;
	if (DvApplyNeedsRead(setting, record))
	{
		if (!MuriDvRead(0x807F, mode, 1)) kw = 0x807F;
		else if (!MuriDvRead(0x8080, fv, VSIF_BYTES)) kw = 0x8080;
		else if (!MuriDvRead(0x807D, fm, PACKET_BYTES)) kw = 0x807D;
		if (!kw)
			device = HcfrArmedMode(mode[0], &fv[0], &fm[0], &devMode, &devFull, &devContainer) ? DV_DEVICE_ARMED : DV_DEVICE_NOT_ARMED;
	}
	const int action = DvApplyActionFor(setting, full, container, device, devMode, devFull, devContainer, record);
	{
		static const TCHAR* const kAction[] = { _T("nothing"), _T("confirm"), _T("engage"), _T("off"), _T("no reply") };
		CString note;
		note.Format(_T("Dolby Vision Apply: choice %d, container %s, device %s (run mode %d, %s range, %s), record %s: %s"), setting,
			container == CONTAINER_BT2020 ? _T("BT.2020") : container == CONTAINER_P3_D65 ? _T("P3-D65") : _T("none"),
			device == DV_DEVICE_ARMED ? _T("armed") : device == DV_DEVICE_NOT_ARMED ? _T("not armed") : _T("not read"),
			devMode, devFull ? _T("full") : _T("video"), devContainer == CONTAINER_BT2020 ? _T("BT.2020") : _T("P3-D65"),
			record ? _T("yes") : _T("no"), kAction[action]);
		MuriTraceNote(note);
	}
	switch (action)
	{
	case DV_APPLY_NOTHING:
		if (device == DV_DEVICE_UNREADABLE)
		{
			CString note;
			note.Format(_T("Dolby Vision Apply: the device's Dolby Vision state could not be read (no reply to 0x%04X); Off taken as nothing to undo"), kw);
			MuriTraceNote(note);
		}
		return true;
	case DV_APPLY_NO_REPLY:
		msgOut.Format(LS(SettingEngages(setting) ? IDS_GEN_MURI_DV_NO_REPLY : IDS_GEN_MURI_DV_OFF_NO_REPLY), CGDIGenerator_MuriModelName(), kw);
		return false;
	case DV_APPLY_CONFIRM:
	case DV_APPLY_ENGAGE:
	{
		if (!s_muriDvDevs[i].haveFound) MuriDvTakeFound(i, mode[0], &fv[0], &fm[0]);
		s_muriDvDevs[i].proven = true;		// it answered the three reads
		if (action == DV_APPLY_ENGAGE)
		{
			s_muriDvDevs[i].engaged = false;
			return MuriDvEngage(RunModeForSetting(setting), msgOut);
		}
		s_muriDvDevs[i].engaged = true;
		s_muriDvDevs[i].runMode = RunModeForSetting(setting);
		s_muriDvDevs[i].fullRange = full;
		s_muriDvDevs[i].container = container;
		const UINT failId = MuriDvEnsureOutputOff(i);	// cat 0x70 and 0x6F at 0
		return failId == 0 || MuriDvOutputFailed(i, failId, msgOut);
	}
	}
	// DV_APPLY_OFF. No record: the device holds HCFR's armed state - the R8 found state.
	if (!record) MuriDvTakeFound(i, mode[0], &fv[0], &fm[0]);
	int rk = 0;
	bool blackFailed = false;
	if (MuriDvRestore(i, &rk, NULL, &blackFailed))
	{
		if (blackFailed) msgOut.Format(LS(IDS_GEN_MURI_DV_BLACK_FAILED), CGDIGenerator_MuriModelName());	// informational
		return true;
	}
	msgOut = MuriDvRestoreFailText(rk);
	return false;
}

// From CGDIGenerator::Release (end of run, abort, every exit through it): while a device is
// engaged, its DV black goes up - never a normal-mode black while DV is engaged. The device
// is the one the LIVE transport addresses (Release comes before the transport closes), else
// the configured output's; either way the black and any restore go only to the device the
// record was read from. A device that refuses the black is disengaged (restore, normal
// black); a refusal or a missing acknowledgment is noted in the device transcript only. A
// black that did not go out (the device not reachable, or the write failed) gets one reopen
// of the link and one more black, as the normal run-end black does (MuriRunEndBlack,
// DolbyVisionTunnel::DvEndBlackStep); when that one does not go out either, *blackNotSent is
// set and Release reports it (PostEndBlackNotSent) - the last patch may still be up - and on
// the serial transport the black is owed to the device (MuriDvOwedBlackAtOpen). True when
// a device was engaged: the black (DV, or the normal one after a refused DV black and its
// restore) is then this path's, and Release sends no normal-mode run-end black on top of it,
// which would drop the sink out of Dolby Vision.
bool CGDIGenerator_MuriDvOnRelease(bool* blackNotSent)
{
	*blackNotSent = false;
	CSingleLock lock ( &s_genSerialLock, TRUE );
	int i = MuriDvFind(MuriDvKeyNow());
	if (i < 0 || !s_muriDvDevs[i].engaged)
		i = MuriDvFind(MuriDvSelectedKey());
	if (i < 0 || !s_muriDvDevs[i].engaged || s_muriDvDevs[i].model != s_muriModel)
		return false;
	const MuriDvDevice d = s_muriDvDevs[i];
	int st = DVSEND_NOT_SENT;
	for (int attempt = 0; ; ++attempt)
	{
		if (attempt == 1)
		{
			MuriDisconnect();
			Sleep(300);		// an immediate reopen can fail on a virtual COM driver (see MuriConnect)
		}
		if (MuriDvKeyNow() != d.key)
			MuriConnect(d.useNet, d.ip, d.com, true);
		const bool reached = (MuriDvKeyNow() == d.key);	// else a normal black could not get there either
		st = reached ? MuriDvBlack(d.fullRange, d.container) : DVSEND_NOT_SENT;
		const int step = DolbyVisionTunnel::DvEndBlackStep(attempt, st != DVSEND_NOT_SENT, !d.useNet);
		if (step == DolbyVisionTunnel::DV_END_BLACK_RETRY)
		{
			MuriTraceNote(reached ? _T("Dolby Vision: the run-end black was not sent; reopening the link once")
								  : _T("Dolby Vision: the engaged device was not reachable at the run's end; reopening the link once"));
			continue;
		}
		if (step == DolbyVisionTunnel::DV_END_BLACK_NOT_SENT)
		{
			MuriTraceNote(_T("Dolby Vision: the run-end black did not go out; the last patch may still be up"));
			*blackNotSent = true;
			if (!d.useNet) s_muriDvOwedKey = d.key;		// goes out at the port's next open
			return true;
		}
		if (s_muriDvOwedKey == d.key) s_muriDvOwedKey.Empty();	// this black went out: nothing is owed
		break;
	}
	if (st > 0)		// refused: the 0x007C, or the 0x0062 select after it
	{
		int kw = 0;
		if (!MuriDvRestore(i, &kw))
			MuriTraceNote(MuriDvRestoreFailText(kw));
	}
	return true;
}

// The two commit paths (below): restore every device record with state that the filter
// selects. A restore that failed is said once (msgOut, the first failure). A record that
// was taken from the INI (no Murideo answered for it this session) and could not be reached
// gets a question instead: forget the saved settings for that device? Yes removes the INI
// record and the in-memory state; No (the default) keeps them for a later attempt. The
// question is asked with the generator lock released.
static bool MuriDvCommitRestore(bool (*keep)(const MuriDvDevice&, const CString&), const CString& sel, CString& msgOut)
{
	msgOut.Empty();
	std::vector<CString> askKeys;
	std::vector<int> askModels;
	{
		CSingleLock lock ( &s_genSerialLock, TRUE );
		MuriDvAdoptIniRecords();
		for (size_t i = 0; i < s_muriDvDevs.size(); ++i)
			if (!keep(s_muriDvDevs[i], sel) && MuriDvHasState((int)i))
			{
				int kw = 0;
				bool unreachable = false;
				if (MuriDvRestoreElsewhere((int)i, &kw, &unreachable)) continue;
				// Offered only for a device that did NOT answer in this call (unreachable: the
				// connect or the identity probe failed) and is still unproven. A device that
				// answered and then could not be sent a frame gets the ordinary failure text.
				if (unreachable && !s_muriDvDevs[i].proven && !s_muriDvDevs[i].engaged)
				{ askKeys.push_back(s_muriDvDevs[i].key); askModels.push_back(s_muriDvDevs[i].model); }
				else if (msgOut.IsEmpty()) msgOut = MuriDvRestoreFailText(kw);
			}
	}
	for (size_t k = 0; k < askKeys.size(); ++k)
	{
		CString q, addr = askKeys[k].Mid(askKeys[k].Find(_T('@')) + 1);
		q.Format(LS(IDS_GEN_MURI_DV_FORGET), CGDIGenerator_MuriModelNameOf(askModels[k]), (LPCTSTR)addr);
		if (AfxMessageBox(q, MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) continue;
		CSingleLock lock ( &s_genSerialLock, TRUE );
		const int i = MuriDvFind(askKeys[k]);
		if (i < 0 || s_muriDvDevs[i].proven || s_muriDvDevs[i].engaged) continue;	// answered meanwhile
		MuriDvForget(s_muriDvDevs[i]);
		s_muriDvDevs[i].haveFound = false;
		s_muriDvDevs[i].engaged = false;
		s_muriDvDevs[i].foundGamut = DolbyVisionTunnel::FOUND_GAMUT_NOT_RECORDED;
		s_muriDvDevs[i].foundHdr = DolbyVisionTunnel::FOUND_HDR_NOT_RECORDED;
	}
	return msgOut.IsEmpty();
}
static bool MuriDvKeepSelected(const MuriDvDevice& d, const CString& sel) { return d.key == sel; }
static bool MuriDvKeepOtherModelOrSel(const MuriDvDevice& d, const CString& sel) { return d.model != s_muriModel || d.key == sel; }

// The generator settings were committed (the property sheet's OK/Apply): every device with
// Dolby Vision state - in memory or kept in the INI - that is no longer the configured
// output's device is put back (see MuriDvCommitRestore).
bool CGDIGenerator_MuriDvSelectionCommitted(CString& msgOut)
{
	CString sel;
	{ CSingleLock lock ( &s_genSerialLock, TRUE ); sel = MuriDvSelectedKey(); }
	return MuriDvCommitRestore(MuriDvKeepSelected, sel, msgOut);
}

// The generator page's OK (its idle-black re-send, libHCFR/MurideoIdleBlack.h): true when HCFR
// holds Dolby Vision engaged on the device the live transport addresses, or on the configured
// output's device (the one "Patterns off" would reach when nothing is live). HCFR's own record:
// no traffic.
bool CGDIGenerator_MuriDvEngagedAny()
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	return MuriDvIsEngaged() || MuriDvIsEngagedKey(MuriDvSelectedKey());
}

// The Murideo dialog adopted a transport (Detect or Apply on a new address or port): a
// device of this model with Dolby Vision state at ANOTHER address gets back what was found
// on it (see MuriDvCommitRestore).
bool CGDIGenerator_MuriDvTransportCommitted(bool useNet, const CString& ip, const CString& comPort, CString& msgOut)
{
	CString sel;
	{ CSingleLock lock ( &s_genSerialLock, TRUE ); sel = MuriDvKey(s_muriModel, useNet, ip, comPort); }
	return MuriDvCommitRestore(MuriDvKeepOtherModelOrSel, sel, msgOut);
}

// Application exit (CColorHCFRApp::ExitInstance): every device with Dolby Vision state -
// in memory, or only in the INI (a session that ended while engaged) - is put back, each
// bounded by the same stop-at-the-first-failure rule. Silent by ruling (no box during
// shutdown); a failure is noted in the device transcript.
void CGDIGenerator_MuriDvRestoreAll()
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	MuriDvAdoptIniRecords();
	for (size_t i = 0; i < s_muriDvDevs.size(); ++i)
		if (MuriDvHasState((int)i))
		{
			int kw = 0;
			if (!MuriDvRestoreElsewhere((int)i, &kw))
				MuriTraceNote(MuriDvRestoreFailText(kw));
		}
}

// Read the connected sink's EDID and return a parsed summary. Network transport only.
bool CGDIGenerator_MuriReadSinkInfo(bool useNet, const CString& ip, const CString& comPort, int tcpPort, CString& summaryOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	if (!MuriConnect(useNet, ip, comPort)) { summaryOut = s_muriDiag; return false; }
	if (useNet && tcpPort > 0) MuriSetTcpPort(tcpPort);
	std::vector<BYTE> edid;
	if (!MuriReadEdidBytes(edid)) { summaryOut = LS(IDS_GEN_EDID_READ_FAIL) + s_muriDiag; return false; }
	summaryOut = MuriParseEdid(edid);
	return true;
}

// Show a preset pattern (cat 98, double command): NUM = low byte, BER = bank (0, 1 or 2).
bool CGDIGenerator_MuriShowPattern(bool useNet, const CString& ip, const CString& comPort, int patternId, int patternBer, CString& msgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	if (!MuriConnect(useNet, ip, comPort)) { msgOut = s_muriDiag; return false; }
	if (!MuriDvLeaveForNormal(msgOut)) return false;	// a built-in pattern is a normal-mode picture
	bool ok = MuriCmdDouble(98, patternId, patternBer);
	msgOut.Format(LS(IDS_GEN_MURI_SENT_PATTERN),
		patternId, patternBer, s_muriUseNet ? _T("HTTP") : _T("serial"), (LPCTSTR)s_muriDiag);
	return ok;
}

// "Patterns off" for the panel button. The UART document and the web interface give the SEVEN-G
// no command that clears a built-in pattern, but any 0x008C patch takes the screen back from one
// (rig, 2026-11-17), so this sends the full black one - which also leaves the device exactly where
// the next sweep's first patch would. See MuriSendBlackKnown for the colour-space byte.
bool CGDIGenerator_MuriPatternsOff(bool useNet, const CString& ip, const CString& comPort, CString& msgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	if (!MuriConnect(useNet, ip, comPort)) { msgOut = s_muriDiag; return false; }
	// While Dolby Vision is engaged no built-in pattern can be up (showing one leaves DV first),
	// and a 0x008C black would drop the sink out of DV under a held record: the DV black instead.
	bool ok;
	if (MuriDvIsEngaged())
	{
		const int st = MuriDvBlack(MuriDvEngagedFullRange(MuriDvKeyNow()), MuriDvEngagedContainer(MuriDvKeyNow()));
		ok = (st == 0 || st == DVSEND_NO_ACK);
	}
	else
		ok = MuriSendBlackKnown(-1, -1);
	msgOut = s_muriDiag;
	return ok;
}

// A note in the Murideo device transcript, for the generator panel's dialogs (the SIX-G survey).
void CGDIGenerator_MuriTraceNote(const CString& text)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	MuriTraceNote(text);
}

// The readout's Dolby Vision line (R1): whether HCFR has the device the transport addresses
// engaged, and in which map mode (the settings dialog's names). HCFR's own record, so the
// line costs no extra traffic; a device another tool put in DV shows "not engaged".
static CString MuriDvReadoutLine()
{
	CString v;
	const int i = MuriDvFind(MuriDvKeyNow());
	if (i >= 0 && s_muriDvDevs[i].engaged)
	{
		const int rm = s_muriDvDevs[i].runMode;
		UINT name = 0;
		for (int setting = 1; setting <= 3 && !name; ++setting)
			if (DolbyVisionTunnel::RunModeForSetting(setting) == rm)
				name = (setting == 1) ? IDS_GEN_MURI_DV_VERIFY : (setting == 2) ? IDS_GEN_MURI_DV_CALIBRATE : IDS_GEN_MURI_DV_PERCEPTUAL;
		v.Format(LS(IDS_GEN_MURI_DV_STATE_ON), name ? (LPCTSTR)LS(name) : _T("?"));
	}
	else
		v = LS(IDS_GEN_MURI_DV_STATE_OFF);
	return LS(IDS_GEN_MURI_DV_LABEL) + _T("\t") + v;
}

// Replaces the value of the readout line that starts with label (label, tab, value).
static void MuriSetReadoutValue(CString& readout, const CString& label, const CString& value)
{
	const CString key = label + _T("\t");
	int at = -1;
	if (readout.Left(key.GetLength()) == key) at = 0;
	else
	{
		const int k = readout.Find(_T("\r\n") + key);
		if (k >= 0) at = k + 2;
	}
	if (at < 0) return;
	const int v = at + key.GetLength();
	int eol = readout.Find(_T("\r\n"), v);
	if (eol < 0) eol = readout.GetLength();
	readout = readout.Left(v) + value + readout.Mid(eol);
}

// The Dolby Vision line goes directly under the resolution line, so it is on screen without
// scrolling (rig 2026-11-19: as the last line it was the one that scrolled). The panel shows
// these seven lines under its own address line, eight in all, in a pane sized for eight
// (gdigeneproppage.cpp, Relayout): nothing is below the fold. (Color format, signal range and
// bit depth share one line, MuriFormatLineValue; before that it was nine lines, and ten.)
// A readout without a resolution line gets the line at the end, as before.
static void MuriAddDvReadoutLine(CString& readout)
{
	// While HCFR has the device engaged, its HDR mode (cat 0x6F) and BT.2020 flag (cat 0x70)
	// are held at 0 for the tunnel, so the device reports SDR and BT.709 under a Dolby Vision
	// picture in a P3 or BT.2020 container (rig 2026-11-21: read as a wrong setup). The two
	// lines then say what is on screen: Dolby Vision, and the container of the packet by the
	// name of its color standard, as the settings dialog's container line names it.
	const int dvi = MuriDvFind(MuriDvKeyNow());
	if (dvi >= 0 && s_muriDvDevs[dvi].engaged)
	{
		MuriSetReadoutValue(readout, LS(IDS_GEN_DYNAMIC_RANGE), _T("Dolby Vision"));
		MuriSetReadoutValue(readout, LS(IDS_GEN_COLOR_SPACE),
			GetColorStandardName(s_muriDvDevs[dvi].container == DolbyVisionTunnel::CONTAINER_BT2020 ? UHDTV2 : UHDTV));
	}
	const CString line = MuriDvReadoutLine();
	const CString res = LS(IDS_GEN_RESOLUTION) + _T("\t");
	int at = -1;
	if (readout.Left(res.GetLength()) == res) at = 0;
	else
	{
		const int k = readout.Find(_T("\r\n") + res);
		if (k >= 0) at = k + 2;
	}
	const int eol = (at >= 0) ? readout.Find(_T("\r\n"), at) : -1;
	if (eol >= 0) readout.Insert(eol + 2, line + _T("\r\n"));
	else readout += _T("\r\n") + line;
}

// Multi-line labeled readout (label\tvalue lines) for the panel status box.
bool CGDIGenerator_MuriQueryReadout(const CString& ip, CString& readoutOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	// Ordinary read: use whatever address is live, never adopt the configured one.
	if (!MuriConnect(true, ip, CString(), false)) { readoutOut.Empty(); return false; }
	if (!MuriStatusReadout(readoutOut)) return false;
	MuriAddDvReadoutLine(readoutOut);
	return true;
}

// timing id -> resolution name (kMuriTimings command-id table); "id N" if unknown.
static CString MuriTimingNameForId(int id)
{
	for (int i = 0; i < MURI_TIMING_N; ++i)
		if (MURI_TIMINGS[i].id == id) return CString(MURI_TIMINGS[i].name);
	CString s; s.Format(_T("id %d"), id); return s;
}

// Query one read keyword (0x80xx) over the already-open serial port; return its first
// data byte, or -1 on no/short reply. The device answers a read with an 0xAB frame
//   AB 00 00 <LEN> 00 00 00 <kwlo> <kwhi> <data> <cksum>   (data at header + 9)
// and reports the SAME command-id numbering the HTTP VIDEOGEN echo uses - verified on
// hardware: 0x8061 returns the kMuriTimings id (e.g. 20 = 1080p60, matching HEX61NUM20).
static int MuriSerialReadValue(int readKeyword)
{
	std::string reply;
	if (!MuriSerialXfer(MuriBuildFrame(readKeyword, std::vector<BYTE>()), reply, 32)) return -1;
	for (size_t k = 0; k + 10 <= reply.size(); ++k)
		if ((BYTE)reply[k] == 0xAB) return (BYTE)reply[k + 9];
	return -1;
}

// The device's current cat-99 color space id (0..4), or -1 if it does not say. Assumes
// MuriConnect has selected the transport. Serial reads cat 99 directly (0x8063, the same
// enum - see MuriSerialStatusReadout). Network parses the VIDEOGEN status field the panel
// readout already shows, e.g. "RGB(0-255)" or "YC444(16-235)" (see MuriStatusReadout).
static int MuriReadColorSpaceId()
{
	if (!s_muriUseNet)
	{
		int cs = MuriSerialReadValue(0x8063);
		return (cs >= 0 && cs <= 4) ? cs : -1;
	}
	CString body;
	if (!MuriHttpGetBody("WebReq.CGI", "VIDEOGEN", body) || body.IsEmpty()) return -1;
	CString cs;
	int pos = 0, len = body.GetLength();
	while (pos < len && cs.IsEmpty())
	{
		int d = pos; while (d < len) { TCHAR c = body[d]; if (c == _T('&') || c == _T('\r') || c == _T('\n')) break; d++; }
		CString t = body.Mid(pos, d - pos); t.TrimLeft(); t.TrimRight();
		int eq = t.Find(_T('=')); if (eq >= 0 && t.Left(eq).CompareNoCase(_T("VIDEOGEN")) == 0) t = t.Mid(eq + 1);
		if (t.Find(_T("RGB")) >= 0 || t.Find(_T("YC")) >= 0) cs = t;
		pos = d + 1;
	}
	if (cs.Find(_T("RGB")) >= 0) return (cs.Find(_T("0-255")) >= 0) ? 0 : (cs.Find(_T("16-235")) >= 0) ? 1 : -1;
	if (cs.Find(_T("444")) >= 0) return 2;
	if (cs.Find(_T("422")) >= 0) return 3;
	if (cs.Find(_T("420")) >= 0) return 4;
	return -1;
}

// The color space a session with no configured one re-asserts: the device's own, or 0
// (RGB Full, what was always sent) when it cannot be read. See CGDIGenerator::Init.
static int MuriSessionColorSpace()
{
	int cs = MuriReadColorSpaceId();
	return (cs >= 0) ? cs : 0;
}

// The device's output settings as its status readout reports them, each in the value space the
// settings dialog and the Apply commands use; -1 for a field the readout did not report.
//   timing = cat 97 (kMuriTimings id), cs = cat 99 (0..4), gamut = cat 112 (0 = BT.709, 1 = BT.2020),
//   hdr = cat 111 (0..10), depth = cat 100 (0 = 8, 1 = 10, 2 = 12 bit)
struct MuriDevState { int timing, cs, gamut, hdr, depth; };

// Read the state over the transport MuriConnect selected. Serial uses the read keywords
// MuriSerialStatusReadout uses. Network uses the same WebReq.CGI VIDEOGEN body the panel readout
// parses: its HEX<cat>NUM<id> echoes carry the command ids directly (hardware-verified to match
// the serial reads - 0x8061 = 20 alongside HEX61NUM20), and the labelled fields the panel shows
// stand in for colour space, depth and gamut when no echo carried them. Returns false when the
// device did not answer at all.
static bool MuriReadDevState(MuriDevState& st)
{
	st.timing = st.cs = st.gamut = st.hdr = st.depth = -1;
	if (!s_muriUseNet)
	{
		st.timing = MuriSerialReadValue(0x8061);
		st.cs     = MuriSerialReadValue(0x8063);
		// Two silent reads: nothing is answering. Stop rather than wait out a read timeout on
		// each remaining keyword, so an absent device costs the dialog two timeouts, not five.
		if (st.timing < 0 && st.cs < 0) return false;
		st.depth  = MuriSerialReadValue(0x8064);
		st.hdr    = MuriSerialReadValue(0x806F);
		st.gamut  = MuriSerialReadValue(0x8070);
	}
	else
	{
		CString body;
		if (!MuriHttpGetBody("WebReq.CGI", "VIDEOGEN", body) || body.IsEmpty()) return false;
		CString csText, depthText, gamutText;
		int pos = 0, len = body.GetLength();
		while (pos < len)
		{
			int d = pos; while (d < len) { TCHAR c = body[d]; if (c == _T('&') || c == _T('\r') || c == _T('\n')) break; d++; }
			CString t = body.Mid(pos, d - pos); t.TrimLeft(); t.TrimRight();
			int eq = t.Find(_T('=')); if (eq >= 0 && t.Left(eq).CompareNoCase(_T("VIDEOGEN")) == 0) t = t.Mid(eq + 1);
			CString u = t; u.MakeUpper();
			int np = u.Find(_T("NUM"));
			if (u.Left(3) == _T("HEX") && np > 3)
			{
				// A pattern echo carries a bank (BER); no output setting does.
				if (u.Find(_T("BER")) < 0)
				{
					int cat = (int)_tcstol(u.Mid(3, np - 3), NULL, 16);
					int val = _ttoi(u.Mid(np + 3));
					switch (cat)
					{
					case 0x61: if (st.timing < 0) st.timing = val; break;
					case 0x63: if (st.cs     < 0) st.cs     = val; break;
					case 0x64: if (st.depth  < 0) st.depth  = val; break;
					case 0x6F: if (st.hdr    < 0) st.hdr    = val; break;
					case 0x70: if (st.gamut  < 0) st.gamut  = val; break;
					}
				}
			}
			else if (csText.IsEmpty() && (t.Find(_T("RGB")) >= 0 || t.Find(_T("YC")) >= 0)) csText = t;
			else if (depthText.IsEmpty() && t.GetLength() >= 4 && t.Right(3).CompareNoCase(_T("Bit")) == 0) depthText = t;
			else if (gamutText.IsEmpty() && (t.CompareNoCase(_T("Enable")) == 0 || t.CompareNoCase(_T("Disable")) == 0)) gamutText = t;
			pos = d + 1;
		}
		// The labelled fields, mapped as MuriReadColorSpaceId and MuriStatusReadout map them.
		if (st.cs < 0 && !csText.IsEmpty())
		{
			if (csText.Find(_T("RGB")) >= 0) st.cs = (csText.Find(_T("0-255")) >= 0) ? 0 : (csText.Find(_T("16-235")) >= 0) ? 1 : -1;
			else if (csText.Find(_T("444")) >= 0) st.cs = 2;
			else if (csText.Find(_T("422")) >= 0) st.cs = 3;
			else if (csText.Find(_T("420")) >= 0) st.cs = 4;
		}
		if (st.depth < 0 && !depthText.IsEmpty())
		{
			int bits = _ttoi(depthText);
			st.depth = (bits == 8) ? 0 : (bits == 10) ? 1 : (bits == 12) ? 2 : -1;
		}
		if (st.gamut < 0 && !gamutText.IsEmpty())
			st.gamut = (gamutText.CompareNoCase(_T("Enable")) == 0) ? 1 : 0;
	}
	// A value outside the device's own enum is not a reading of it. The SIX-G's 0x6F is 0-8
	// (off, DRM slot 1-8) and its depth 0-3 (8/10/12/16 bit, Table-8).
	if (st.cs    > 4)  st.cs    = -1;
	if (st.depth > ((s_muriModel == 1) ? 3 : 2))  st.depth = -1;
	if (st.hdr   > ((s_muriModel == 1) ? 8 : 10)) st.hdr   = -1;
	if (st.gamut > 1)  st.gamut = -1;
	return st.timing >= 0 || st.cs >= 0 || st.gamut >= 0 || st.hdr >= 0 || st.depth >= 0;
}

// The device's HDR mode (cat 0x6F: 0 = SDR; SEVEN-G 1 - 10, SIX-G DRM slot 1 - 8) and cat-0x70
// value (0 = BT.709, 1 = BT.2020), each -1 when the device did not say, over the transport
// MuriConnect selected: serial reads 0x806F and 0x8070 (as MuriSerialStatusReadout does);
// network takes the VIDEOGEN status's HEX6f and HEX70 fields from one read (MuriReadDevState).
// For MuriDvEnsureOutputOff.
static void MuriReadDvOutputSettings(int* hdr, int* gamut)
{
	*hdr = *gamut = -1;
	if (!s_muriUseNet)
	{
		const int h = MuriSerialReadValue(0x806F);
		const int g = MuriSerialReadValue(0x8070);
		*hdr = (h >= 0 && h <= ((s_muriModel == 1) ? 8 : 10)) ? h : -1;
		*gamut = (g == 0 || g == 1) ? g : -1;
		return;
	}
	MuriDevState st;
	if (!MuriReadDevState(st)) return;
	*hdr = st.hdr;
	*gamut = st.gamut;
}

// A full black 0x008C patch on the transport MuriConnect selected: the black of HCFR's patch range
// (RGB_16_235, the range every patch is encoded in) over the same surround, full size, at the depth
// the frame declares (DolbyVisionTunnel::MurideoBlackCode). It used to be code 0 whatever the range:
// with the page at 16 - 235 a settings Apply ended on code 0 (rig 2026-11-19 11:20:07), below the
// black every patch of the run is drawn on.
// The color-space byte rewrites the device's cat-99 register (see MuriCmdRgbTriplet),
// so it must be the one the device is in: the caller's when it knows it, else the device's own,
// else the last one Apply recorded, else 0 - what an unconfigured session sends (see Init).
// The depth byte follows the same order, ending at the page's level depth.
static bool MuriSendBlackKnown(int csId, int depth)
{
	const bool lim = GetConfig()->GetProfileInt("GDIGenerator", "RGB_16_235", 1) != 0;
	if (s_muriModel == 1)		// 0x006C has no depth or color-space byte: 8-bit codes
	{
		const int k8 = DolbyVisionTunnel::MurideoBlackCode(lim, 0);
		return SixGCmdRgbTriplet(k8, k8, k8, k8, k8, k8, 100);
	}
	if (csId < 0 || depth < 0)
	{
		MuriDevState st;
		MuriReadDevState(st);
		if (csId < 0)  csId  = st.cs;
		if (depth < 0) depth = st.depth;
	}
	if (csId < 0) csId = GetConfig()->GetProfileInt("GDIGenerator",CGDIGenerator_MuriKey("MuriColorSpaceId"),-1);
	if (csId < 0 || csId > 4) csId = 0;
	if (depth < 0 || depth > 2) depth = GetConfig()->GetUse10bitLevels() ? 1 : 0;
	MuriSetTcpPort(GetConfig()->GetProfileInt("GDIGenerator","MuriTcpPort",23));	// network patches go over raw TCP
	const int k = DolbyVisionTunnel::MurideoBlackCode(lim, depth);
	return MuriCmdRgbTriplet(k, k, k, k, k, k, 100, depth, csId);
}

// Serial equivalent of MuriStatusReadout: query the individual read keywords and map
// them to the same labelled lines. Assumes the port is open. Fields/labels/order match
// the HTTP readout so the panel looks identical in either transport.
static bool MuriSerialStatusReadout(CString& out)
{
	int timing = MuriSerialReadValue(0x8061);	// cat 97  -> resolution (kMuriTimings id)
	int cs     = MuriSerialReadValue(0x8063);	// cat 99  -> colour space 0..4
	int depth  = MuriSerialReadValue(0x8064);	// cat 100 -> 0=8bit,1=10bit,2=12bit
	int hdcp   = MuriSerialReadValue(0x8065);	// cat 101 -> 0=off,1=on
	int output = MuriSerialReadValue(0x8066);	// cat 102 -> 1=HDMI,0=DVI
	int hdr    = MuriSerialReadValue(0x806F);	// cat 111 -> 0=SDR,1=HDR10,2=HLG,3-10=Custom 1-8
	int bt2020 = MuriSerialReadValue(0x8070);	// cat 112 -> 0=BT.709,1=BT.2020
	if (timing < 0 && cs < 0) { out.Empty(); return false; }	// nothing answered

	CString res   = (timing >= 0) ? MuriTimingNameForId(timing) : CString(_T("?"));
	CString dyn;
	if (s_muriModel == 1)		// SIX-G 0x6F: 0 = off, 1-8 = HDR with stored DRM InfoFrame 1-8 (Table-32)
	{
		if (hdr == 0) dyn = _T("SDR");
		else if (hdr >= 1 && hdr <= 8)
		{
			int eotf = SixGReadSlotEotf(hdr - 1);		// the slot's EOTF says HDR10 or HLG
			if (eotf == 2 || eotf == 3) dyn.Format(LS(IDS_GEN_SIXG_STATUS_HDR_NAMED), eotf == 3 ? _T("HLG") : _T("HDR10"), hdr);
			else dyn.Format(LS(IDS_GEN_SIXG_HDR_SLOT), hdr);
		}
		else dyn = _T("?");
	}
	else if (hdr == 0) dyn = _T("SDR");
	else if (hdr == 1) dyn = _T("HDR10");
	else if (hdr == 2) dyn = _T("HLG");
	else if (hdr >= 3 && hdr <= 10) dyn.Format(_T("Custom %d"), hdr - 2);
	else dyn = _T("?");
	CString dep   = MuriDepthText((depth == 0) ? 8 : (depth == 1) ? 10 : (depth == 2) ? 12
				  : (depth == 3 && s_muriModel == 1) ? 16 : -1);	// SIX-G Table-8: 24/30/36/48-bit
	CString gamut = (bt2020 == 0) ? _T("BT.709") : (bt2020 == 1) ? _T("BT.2020") : _T("?");
	CString fmt   = (cs == 0 || cs == 1) ? _T("RGB") : (cs == 2) ? _T("YCbCr 4:4:4")
	              : (cs == 3) ? _T("YCbCr 4:2:2") : (cs == 4) ? _T("YCbCr 4:2:0") : _T("?");
	CString rng   = (cs == 0) ? _T("Full") : (cs >= 1 && cs <= 4) ? _T("Limited") : _T("?");
	CString outp  = (output == 1) ? _T("HDMI") : (output == 0) ? _T("DVI") : _T("?");
	CString hdcpS = (hdcp == 1) ? _T("ON") : (hdcp == 0) ? _T("OFF") : _T("?");

	out.Empty();
	out += (LS(IDS_GEN_DYNAMIC_RANGE) + _T("\t")) + dyn   + _T("\r\n");
	out += (LS(IDS_GEN_RESOLUTION) + _T("\t"))    + res   + _T("\r\n");
	out += (LS(IDS_GEN_COLOR_SPACE) + _T("\t"))   + gamut + _T("\r\n");
	out += (LS(IDS_GEN_COLOR_FORMAT) + _T("\t"))  + MuriFormatLineValue(fmt, rng, dep) + _T("\r\n");
	out += (LS(IDS_GEN_LBL_OUTPUT) + _T("\t"))        + outp  + _T("\r\n");
	out += CString(_T("HDCP\t"))          + hdcpS;
	return true;
}

// Serial status readout: open the port, query the read keywords, close (mirrors the
// Detect lifecycle). Used when the panel is in serial (non-network) transport mode.
// SIX-G: the EOTF held by each of the eight HDR slots (see SixGReadSlotEotf), for the
// settings dialog's labels. Stops at the first silent slot rather than spend eight timeouts.
bool CGDIGenerator_SixGHdrSlots(const CString& comPort, int eotfOut[8])
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	for (int i = 0; i < 8; ++i) eotfOut[i] = -2;
	if (s_muriModel != 1) return false;
	bool wasOpen = s_muriOpen;	// only close what this read opened
	if (!MuriConnect(false, CString(), comPort)) return false;
	bool any = false;
	for (int i = 0; i < 8; ++i)
	{
		eotfOut[i] = SixGReadSlotEotf(i);
		if (eotfOut[i] == -2) break;
		any = true;
	}
	if (!wasOpen)
		MuriClose();
	return any;
}

// SIX-G pattern survey: show one built-in pattern by id and report what the device said.
// ack: 0 accepted, > 0 the device's refusal status, -1 no acknowledgment; readBack: the
// current-pattern id from 0x8062, -1 when it did not answer. False only when the port
// cannot be used. The port stays open between steps, as after Show.
bool CGDIGenerator_SixGSurveyStep(const CString& comPort, int id, int& ack, int& readBack, CString* dvMsgOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	ack = -1; readBack = -1;
	if (s_muriModel != 1 || id < 0 || id > 255) return false;
	if (!MuriConnect(false, CString(), comPort)) return false;
	CString dvMsg;
	if (!MuriDvLeaveForNormal(dvMsg))	// a built-in pattern is a normal-mode picture
	{
		MuriTraceNote(dvMsg);
		if (dvMsgOut) *dvMsgOut = dvMsg;		// the survey dialog shows it
		return false;
	}
	s_sixgLastAck = -1;
	SixGSendAcked(0x62, std::vector<BYTE>(1, (BYTE)id));
	if (!s_muriOpen) return false;		// the write failed and the port was released
	ack = s_sixgLastAck;
	readBack = MuriSerialReadValue(0x8062);
	CString note; note.Format(_T("survey id %d: ack %d, read-back %d"), id, ack, readBack);
	MuriTraceNote(note);
	return true;
}

bool CGDIGenerator_MuriQueryReadoutSerial(const CString& comPort, CString& readoutOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	bool wasOpen = s_muriOpen;	// only close what this readout opened (Show keeps the port)
	if (!MuriConnect(false, CString(), comPort)) { readoutOut.Empty(); return false; }
	bool ok = MuriSerialStatusReadout(readoutOut);
	if (ok) MuriAddDvReadoutLine(readoutOut);		// before the close: the key names the open port
	if (!wasOpen)
		MuriClose();
	return ok && !readoutOut.IsEmpty();
}

// The device's current output settings, for the settings dialog to start from (see
// CMuriSettingsDlg::OnReadDeviceState). Same readout, transport rules and timeouts as the panel's
// status query: the network side uses whatever address is live and never adopts one; the serial
// side closes only a port it opened itself. Each field is -1 where the readout did not report it;
// false when the device did not answer at all.
bool CGDIGenerator_MuriQueryState(bool useNet, const CString& ip, const CString& comPort,
	int& timingId, int& csId, int& bt2020, int& hdrMode, int& bitDepth)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	timingId = csId = bt2020 = hdrMode = bitDepth = -1;
	bool wasOpen = s_muriOpen;
	if (!MuriConnect(useNet, ip, useNet ? CString() : comPort, false)) return false;
	MuriDevState st;
	bool ok = MuriReadDevState(st);
	if (!useNet && !wasOpen)
		MuriClose();
	if (!ok) return false;
	timingId = st.timing; csId = st.cs; bt2020 = st.gamut; hdrMode = st.hdr; bitDepth = st.depth;
	return true;
}

// After a timing command the generator restarts its output and does not answer its command
// port at once: the Dolby Vision read 0x807F sent 16 ms after HEX61NUM28 got no reply and the
// re-engage failed, while a status read 340 ms after it was answered (rig 2026-11-20 18:38:20,
// traces/real-gen9-r11). So nothing follows a timing command for Debug / MuriTimingReadyMs
// (default 1500, at most 10000).
static void MuriTimingReadyWait()
{
	int ms = GetConfig()->GetProfileInt("Debug", "MuriTimingReadyMs", 1500);
	if (ms < 0) ms = 0;
	if (ms > 10000) ms = 10000;
	Sleep(ms);
}

// The settings dialog's Apply, whole (Kyle, 2026-11-20; DolbyVisionTunnel::ApplyItemSends,
// ApplyItemStores, DvApplyActionFor): every item the dialog shows is compared with what the
// device holds NOW, read here - the generator can be changed outside HCFR - and only what
// differs is sent; the dialog then stores every item the device is known to hold (storeOut).
// An output item of -1 is "(unchanged)": neither sent nor stored. While a Dolby Vision choice
// engages the dialog passes -1 for cat 0x70 and cat 0x6F (round 3: neither sent nor stored).
// dvSetting is the dialog's Dolby Vision choice. In this order:
//  1. The device must answer (an HTTP round trip on the network, the identity read on serial),
//     as before: an unreachable device costs one timeout.
//  2. A Dolby Vision choice of Off, first (MuriDvApplyChoice). Its restore puts the device's own
//     cat-0x70 / cat-0x6F values back and ends on a normal black, whose color-space byte
//     rewrites cat 99: the output settings are read after it, so they are compared with what
//     the device holds once out of Dolby Vision.
//  3. The output settings are read (MuriReadDevState - network: one VIDEOGEN status read;
//     serial: 0x8061, 0x8063, 0x8064, 0x806F, 0x8070). A device that does not report them, or
//     one of them, cannot be shown to agree, so every shown item (or that one) is sent. Each
//     item that differs is sent, stopping at the first one not taken. A category command is a
//     normal-mode picture command: a device with Dolby Vision state leaves it first
//     (MuriDvLeaveForNormal), and the settings are read again (its black rewrites cat 99).
//     A device that was ENGAGED goes straight back into Dolby Vision after the commands (R11),
//     now in the dialog's run mode, and that engage is this Apply's Dolby Vision step; otherwise
//     any item that landed ends on a full normal black (after an output change the device
//     redraws the last patch it was given, rig 2026-11-17).
//  4. A Dolby Vision choice that engages, unless 3 engaged it (MuriDvApplyChoice).
// landedOut: the items the device took; storeOut: the items to store - landed, or read equal to
// what the dialog shows. Bits in kMuriApplyCat's order, which CMuriSettingsDlg::PersistSetting
// switches on. dvResultOut: 1 the Dolby Vision choice holds on the device (to store), -1 its step
// failed, 0 not reached. dvNoteOut: a note from a Dolby Vision step that succeeded.
static const int kMuriApplyCat[5] = { 97, 99, 112, 111, 100 };	// timing, color space, cat 0x70, cat 0x6F, bit depth
static bool MuriApplyRead(const int shown[5], int dev[5], bool send[5])
{
	MuriDevState st;
	const bool read = MuriReadDevState(st);		// every field -1 when the device did not answer
	dev[0] = st.timing; dev[1] = st.cs; dev[2] = st.gamut; dev[3] = st.hdr; dev[4] = st.depth;
	bool any = false;
	for (int k = 0; k < 5; ++k)
	{
		send[k] = DolbyVisionTunnel::ApplyItemSends(shown[k], dev[k]);
		if (send[k]) any = true;
	}
	CString note;
	note.Format(_T("Apply: device %s timing %d, cs %d, cat70 %d, cat6F %d, depth %d; dialog %d, %d, %d, %d, %d; send %d%d%d%d%d"),
		read ? _T("read:") : _T("NOT READ (every shown item is sent):"), dev[0], dev[1], dev[2], dev[3], dev[4],
		shown[0], shown[1], shown[2], shown[3], shown[4], (int)send[0], (int)send[1], (int)send[2], (int)send[3], (int)send[4]);
	MuriTraceNote(note);
	return any;
}
// Run start (CGDIGenerator::Init), SEVEN-G: prove that the device is on the far end before the
// run sends it anything. A normal 0x008C patch is write-only, and MuriConnect proves nothing:
// the network arm only records the address, and an open COM port says nothing about what is
// attached (a wrong port with another device on it takes every byte). The proof is the read
// MuriRunStartTiming makes, on the transport MuriConnect selected: serial, the 0x8061 timing
// read (an 0xAB-framed answer, as MuriSerialIdentify and the settings Apply ask it); network,
// the WebReq.CGI VIDEOGEN status (MuriReadDevState), which must carry at least one field a
// Murideo reports - any web server answers HTTP, so a body alone is not the device. Read-only:
// nothing the device holds changes. One retry after a short pause; a serial write that failed
// released the port (MuriSerialXfer), so the retry reopens it first. timingOut is the timing
// read (-1 when the device answered without reporting one) for MuriRunStartTiming. Returns
// false when neither attempt was answered, with a transcript note; Init then fails.
static bool MuriProveAtRunStart(bool useNet, const CString& ip, const CString& comPort, int& timingOut)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	timingOut = -1;
	for (int attempt = 0; attempt < 2; ++attempt)
	{
		if (attempt == 1)
		{
			Sleep(300);
			if (!s_muriUseNet && !s_muriOpen && !MuriConnect(useNet, ip, comPort)) break;
		}
		if (!s_muriUseNet)
		{
			timingOut = MuriSerialReadValue(0x8061);
			if (timingOut >= 0) return true;
		}
		else
		{
			MuriDevState st;
			if (MuriReadDevState(st) && (st.timing >= 0 || st.cs >= 0 || st.depth >= 0 || st.hdr >= 0 || st.gamut >= 0))
			{
				timingOut = st.timing;
				return true;
			}
		}
	}
	timingOut = -1;
	MuriTraceNote(s_muriUseNet
		? _T("Run start: the identity read (VIDEOGEN status) went unanswered twice - the run does not start")
		: _T("Run start: the identity read (0x8061 timing) went unanswered twice - the run does not start"));
	return false;
}

// Run start (CGDIGenerator::Init): the resolution the device is in against the one stored for it.
// A built-in pattern picked on the generator - at its front panel or web page, to aim a probe -
// can carry its own timing: pattern 40 took a SEVEN-G from 2160p 23.98 to 1080p 60, and the
// 0x008C patch that followed brought the patch window back but left 1080p 60 (rig 2026-11-20,
// traces/srcrange/patternsdr-s1.txt). The run would then measure at a resolution nobody chose.
// One read per run: the stored timing (MuriTimingId) is sent when the device reports another
// one. Nothing is sent when no timing was ever stored (the device's own is then the setting)
// or when the device does not report one - a device that cannot be shown to differ is left
// alone, so a run never starts with a needless re-lock of the display.
// A timing command is a normal-mode picture command: a device with Dolby Vision state of
// HCFR's leaves it first, as in a settings Apply, and Init's Dolby Vision step engages it
// again. Then a full black of the patch range, and a pause for the display to lock to the new
// signal before the first patch (Debug / MuriTimingSettleMs, default 8000, at most 30000:
// on the rig the TV showed the new signal 5 to 6 s into the run, 2026-11-21; a projector
// can take 15 s, and its user raises the key).
// Returns false with msgOut when the device did not take the command or could not leave Dolby
// Vision; the run does not start. A change made on the generator DURING a run is not seen.
// timingRead: the timing Init's run-start proof already read (MuriProveAtRunStart; -1 when
// the device answered without reporting one), so the device is not asked twice. NULL: read it.
static bool MuriRunStartTiming(CString& msgOut, const int* timingRead)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	const int want = GetConfig()->GetProfileInt("GDIGenerator", CGDIGenerator_MuriKey("MuriTimingId"), -1);
	if (want < 0) return true;
	int have = -1;
	if (timingRead)
		have = *timingRead;
	else if (!s_muriUseNet)
		have = MuriSerialReadValue(0x8061);
	else
	{
		MuriDevState st;
		if (MuriReadDevState(st)) have = st.timing;
	}
	if (have < 0 || have == want) return true;
	CString note;
	note.Format(_T("Run start: device timing %d, stored %d; sending the stored timing"), have, want);
	MuriTraceNote(note);
	if (!MuriDvLeaveForNormal(msgOut)) return false;
	msgOut.Empty();
	if (!MuriCmdSingle(97, want)) { msgOut = s_muriDiag; return false; }
	MuriTimingReadyWait();
	MuriSendBlackKnown(-1, -1);
	int settle = GetConfig()->GetProfileInt("Debug", "MuriTimingSettleMs", 8000);
	if (settle < 0) settle = 0;
	if (settle > 30000) settle = 30000;
	Sleep(settle);
	return true;
}

bool CGDIGenerator_MuriApplySettings(bool useNet, const CString& ip, const CString& comPort,
	int timingId, int csId, int bt2020, int hdrMode, int bitDepth, int dvSetting,
	CString& msgOut, DWORD* landedOut, DWORD* storeOut, int* dvResultOut, CString* dvNoteOut)
{
	using namespace DolbyVisionTunnel;
	CSingleLock lock ( &s_genSerialLock, TRUE );
	*landedOut = 0; *storeOut = 0; *dvResultOut = 0; dvNoteOut->Empty();	// defined on every path out
	if (!MuriConnect(useNet, ip, comPort, true /*Apply adopts the selected transport*/)) { msgOut = s_muriDiag; return false; }
	// 1. Ask the device once before sending it anything, on EITHER transport. Neither one is
	// proven by MuriConnect: the network arm only records the address, and opening a COM port
	// says nothing about what is on the other end.
	if (s_muriUseNet)		// as MuriConnect resolved it - the SIX-G is always serial
	{
		DWORD e = 0;
		if (!MuriHttpReachable(e))
		{
			msgOut.Format(LS(IDS_GEN_MURI_UNREACHABLE), (LPCTSTR)s_muriIp, (unsigned long)e);
			s_muriIp.Empty();	// adopted on the way in; see the Detect arm
			return false;
		}
	}
	else if (!MuriSerialIdentify(comPort, msgOut))
	{
		// Release it: the measurement path reuses an open handle without re-checking it, so
		// leaving a port that failed to identify open would send every later patch into it.
		MuriClose();
		return false;		// msgOut already says whether it was silent or answered as something else
	}
	// The color space of the normal blacks inside this Apply (MuriNormalBlack); cleared on the
	// way out, whichever way that is.
	s_muriApplyCsId = -1;
	struct CsReset { ~CsReset() { s_muriApplyCsId = -1; } } csReset;
	// 2. Off first.
	if (!SettingEngages(dvSetting))
	{
		CString m;
		if (!MuriDvApplyChoice(dvSetting, m)) { msgOut = m; *dvResultOut = -1; return false; }
		*dvResultOut = 1;
		*dvNoteOut = m;
	}
	// 3. The output settings, against the device.
	const int shown[5] = { timingId, csId, bt2020, hdrMode, bitDepth };
	int dev[5];
	bool send[5];
	bool anySend = MuriApplyRead(shown, dev, send);
	int reengageMode = -1;
	if (anySend && MuriDvHasState(MuriDvNow()))
	{
		if (MuriDvIsEngaged() && SettingEngages(dvSetting)) reengageMode = RunModeForSetting(dvSetting);
		if (!MuriDvLeaveForNormal(msgOut))
		{
			for (int k = 0; k < 5; ++k) if (ApplyItemStores(shown[k], dev[k], false)) *storeOut |= (1u << k);
			return false;
		}
		MuriApplyRead(shown, dev, send);
	}
	if (dev[1] >= 0) s_muriApplyCsId = dev[1];
	DWORD landed = 0;
	bool failed = false;
	for (int k = 0; k < 5; ++k)
	{
		if (!send[k]) continue;
		if (!MuriCmdSingle(kMuriApplyCat[k], shown[k])) { msgOut = s_muriDiag; failed = true; break; }
		landed |= (1u << k);	// the device took this one; it is now state
		if (k == 1) s_muriApplyCsId = shown[k];
		if (k == 0) MuriTimingReadyWait();
	}
	*landedOut = landed;
	for (int k = 0; k < 5; ++k) if (ApplyItemStores(shown[k], dev[k], (landed & (1u << k)) != 0)) *storeOut |= (1u << k);
	CString diag = s_muriDiag;	// the last setting's report, before the black below replaces it
	CString dvMsg;
	bool dvFailed = false;
	if (reengageMode >= 0)
	{
		// MuriDvEngage puts back what it found and ends on a normal black when it fails.
		dvFailed = !MuriDvEngage(reengageMode, dvMsg) || !dvMsg.IsEmpty();
		*dvResultOut = dvFailed ? -1 : 1;
	}
	if (landed && reengageMode < 0)
	{
		// The black re-asserts the color space and depth the device holds now: the one sent, or
		// the one read and not sent (MuriSendBlackKnown reads the device when neither is known).
		const int cs = (landed & (1u << 1)) ? shown[1] : send[1] ? -1 : dev[1];
		const int dp = (landed & (1u << 4)) ? shown[4] : send[4] ? -1 : dev[4];
		MuriSendBlackKnown(cs, dp);
	}
	if (failed) return false;
	if (dvFailed) { msgOut = dvMsg; return false; }
	// 4. A choice that engages.
	if (SettingEngages(dvSetting) && *dvResultOut == 0)
	{
		CString m;
		if (!MuriDvApplyChoice(dvSetting, m)) { msgOut = m; *dvResultOut = -1; return false; }
		*dvResultOut = 1;
		*dvNoteOut = m;
	}
	msgOut.Format(LS(IDS_GEN_MURI_APPLIED), s_muriUseNet ? _T("HTTP") : _T("serial"), (LPCTSTR)diag);
	return true;
}

BOOL CGDIGenerator::DisplayRGBColorDVDO( const ColorRGBDisplay& clr, bool /*first*/, UINT /*nPattern*/ )
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	// NOTE: no "if (!s_dvdoOpen) return FALSE" here. A closed port is exactly what the retry
	// loop below exists to recover from - the cable-pull case - and returning early aborted the
	// whole sweep with no reopen attempt and no Retry/Cancel prompt.

	// Use the live window value (kept in sync with the prop page + config by
	// GetPropertiesSheetValues); the generator's own m_rectSizePercent is only set
	// once at construction and would send a stale size.
	int win = (int)m_displayWindow.m_rectSizePercent;
	if (win <= 0 || win > 100) win = 100;
	// The AA frame's Window field is the SIDE of the window, in percent of the screen's width
	// and height (rig 2026-11-21: 50 filled half the width and half the height). HCFR's size
	// setting is percent of the screen AREA on every other output, so send the side that
	// gives that area: 10 -> 32, 25 -> 50, 100 -> 100.
	win = (int)(sqrt(win / 100.0) * 100.0 + 0.5);
	if (win < 1) win = 1;

	// A patch that never reaches the device is NOT a cosmetic failure: the TPG keeps showing
	// the previous patch and the sweep would measure it against the wrong stimulus, silently
	// recording bad data. So the send is retried, and a total failure aborts the sequence by
	// returning FALSE (the measurement loop already stops on that - see Measure.cpp).
	int maxTries = GetConfig()->GetProfileInt("Debug","PatchSendRetries",3);
	if (maxTries < 1) maxTries = 1;
	if (maxTries > 10) maxTries = 10;
	const DWORD dwRetryPause = 200;
	bool sent = false;
	int sentCode[3] = { -1, -1, -1 };	// R G B of the AA frame the device acknowledged

	// Outer loop = the user's decision; inner loop = the automatic attempts. Retry runs the
	// attempts again, so a device that is still disconnected simply brings the box straight
	// back rather than letting the sweep continue against a frozen patch.
	for (;;)
	{
		for (int attempt = 1; attempt <= maxTries && !sent; ++attempt)
		{
			// Also on the first attempt when the port is not open: with Debug/PatchSendRetries
			// set to 1 the inner loop runs once, so a guard of attempt > 1 alone made the reopen
			// unreachable after the user clicked Retry (which closes the port), leaving Cancel -
			// abandoning the sweep - as the only way out.
			if (attempt > 1 || !s_dvdoOpen)
			{
				// Only a failed WRITE means the handle is dead and needs replacing; a merely missing
				// ack is retried on the same handle, because close-then-immediate-reopen can itself
				// fail on the virtual COM driver (see DvdoOpen).
				// A write that SUCCEEDED but was not acked is the re-lock signature: a patch that
				// changes colour space or range makes the device re-sync, and it answers nothing
				// until that finishes (~2 s, cf. DvdoFormatSettleMs). Waiting it out beats spending
				// every retry inside the dead window and then raising a spurious "link lost" prompt.
				Sleep(s_dvdoLastWriteOk
					? (DWORD)GetConfig()->GetProfileInt("Debug", "DvdoRelockWaitMs", 2000)
					: dwRetryPause);
				// Reopen when the handle is dead OR the port is simply not open. The second case
				// used to be unreachable: s_dvdoLastWriteOk is cleared only by DvdoWrite, DvdoWrite
				// cannot run with the port closed, and the guard below skipped the attempt - so the
				// flag stayed true from the last good write and the reopen never fired. The retry
				// loop then spun on the same dead port forever, which is the exact failure it exists
				// to recover from. DvdoClose now clears the flag too.
				if (!s_dvdoLastWriteOk || !s_dvdoOpen)
				{
					CString fw;
					DvdoClose();
					if (!DvdoOpen(m_dvdoComPort, m_dvdoOutputFormat, &fw, false /*no setup*/))
						continue;		// device still gone - try again until the attempts run out
				}
			}
			if (!s_dvdoOpen) continue;

			// Arm the internal TPG on the first AA patch of the session. On this firmware the TPG can
			// be left DISARMED - by an 80=0 "patterns off" or the device's own remote - and then AA
			// custom patches silently do NOT render (screen stays blank/blue) until an 80 pattern
			// re-arms it; 6C/61/repeated AA do not (hardware-confirmed 2026-08-08). 80=35 is a
			// full-black field (0% IRE) so this arm is visually invisible, and it is sent back-to-back
			// with the AA below (< 1 frame). Only the first patch pays this; DvdoCommand drains the ack.
			if (!s_dvdoArmed)
			{
				DvdoSendPattern(kDvdoArmPattern);
				s_dvdoArmed = true;
			}
			// AA full triplet: R G B Window BackgroundIRE InputRange OutColourSpace OutRange.
			// R/G/B are encoded in HCFR's selected range (m_b16_235), exactly matching the
			// main-page stimulus values: limited -> 16-235, full -> 0-255. Nothing in the AA frame
			// tells the device how those numbers are encoded - the 6th field sets its OUTPUT range,
			// per the measurement below - so encoding and device range are genuinely independent.
			// That is why they are separate settings, and why mismatching them is a real user error
			// the UI does not yet warn about (16-235 codes into a full-range output put white
			// at about 92%).
			// HCFR's encoding - which numbers we compute - from the generator page's radios.
			bool lim = (m_b16_235 != 0);
			// The DEVICE's range, set independently in the DVDO settings dialog. MEASURED on an
			// AVLab (fw 1.03, 2026-08-27): the 6th AA parameter is the ONLY range control - it sets
			// what the device outputs, confirmed against its own OSD menu - and the 8th, which the
			// User's Guide calls OutRange, has no effect at all (flipping it moved the measured
			// luminance by 0.3%, inside meter repeatability, and left the OSD unchanged). The Guide
			// documents two fields because it covers a family of devices; its one worked example
			// sets both to 1, so it can never show the collapse. They are sent the same value here
			// to match the documented form - do NOT "simplify" one away without re-measuring.
			int rng = (m_dvdoOutputRange != 0) ? 0 : 1;	// 0 = Limited (16-235), 1 = Full (0-255)
			int r = ColorRGBDisplay::ConvertPercentToBYTE(clr[0], lim);
			int g = ColorRGBDisplay::ConvertPercentToBYTE(clr[1], lim);
			int b = ColorRGBDisplay::ConvertPercentToBYTE(clr[2], lim);
			// APL surround: BackgroundIRE (5th AA param), same scale as R/G/B. Live prop value.
			int bg = ColorRGBDisplay::ConvertPercentToBYTE((double)m_displayWindow.m_bgStimPercent, lim);
			char val[96];
			sprintf(val, "%d %d %d %d %d %d %d %d", r, g, b, win, bg, rng, m_dvdoColorSpace, rng);
			sent = DvdoCommand("AA", std::vector<std::string>(1, val));
			if (sent)
				sentCode[0] = r, sentCode[1] = g, sentCode[2] = b;
		}
		if (sent) break;
		// Off the UI thread there is no box: that is Cancel. Continuous measurement calls
		// DisplayRGBColor on BkgndThreadFunc's AfxBeginThread worker, inside s_genSerialLock,
		// while Stop waits INFINITE for that thread on the UI thread - and InMeasureMessageBox
		// calls BringPatternWindowToTop cross-thread. FALSE ends that loop (see BkgndThreadFunc).
		if (GetCurrentThreadId() != AfxGetApp()->m_nThreadID)
			break;
		// MB_TOPMOST|MB_SETFOREGROUND because InMeasureMessageBox owns the box to NULL; without
		// them it can end up behind the main window, where it blocks the app invisibly.
		if (GetColorApp()->InMeasureMessageBox(LS(IDS_GEN_SERIAL_LINK_LOST), "DVDO AVLab TPG",
			MB_RETRYCANCEL | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND) != IDRETRY)
			break;
		// Retry is the user telling us they have reconnected the device, so force a reopen rather
		// than trusting s_dvdoLastWriteOk. CSerialCom::WriteByte returns TRUE whenever WriteFile
		// returns nonzero - it never checks iBytesWritten - so a write into a handle whose device
		// has gone can still look successful, leaving the flag set and the reopen unreachable.
		DvdoClose();
	}

	if (!sent)
		return FALSE;		// stop the sequence rather than measure a stale patch
	s_dvdoPatchUp = true;	// on screen until a run-end black replaces it (DvdoRunEndBlack)

	{
		// Wire-setup record (WireSetup.h), only now that the device acknowledged the AA
		// frame (a failed send returned above, leaving DisplayRGBColor's invalidation in
		// place). The codes are the R G B of that frame: always 8-bit, in HCFR's encoding
		// (m_b16_235). The device's output range is the 6th AA field HCFR sent, but the
		// device does not report it back - its ack carries no value - so it stays unknown.
		CColorWireSetup wire;
		wire.wireBits = 8;
		wire.encodingRange = m_b16_235 ? WIRE_RANGE_LIMITED : WIRE_RANGE_FULL;
		wire.generatorId = WIRE_GENERATOR_GDI;
		wire.outputMode = DISPLAY_DVDO;
		wire.wireCode[0] = sentCode[0];
		wire.wireCode[1] = sentCode[1];
		wire.wireCode[2] = sentCode[2];
		const double stim[3] = { clr[0], clr[1], clr[2] };
		WireDisplayRecord::Record ( stim, wire );
	}

	// Courtesy settle wait, mirroring the other external wires.
	DWORD dwWait = GetConfig()->GetProfileInt("Debug","WaitAfterDisplayPattern",80);
	DWORD dwStart = GetTickCount();
	while (GetTickCount() - dwStart < dwWait)
	{
		MSG Msg;
		while (PeekMessage(&Msg, NULL, NULL, NULL, PM_REMOVE)) { TranslateMessage(&Msg); DispatchMessage(&Msg); }
		Sleep(0);
	}
	return TRUE;
}

BOOL CGDIGenerator::DisplayRGBColorMurideo( const ColorRGBDisplay& clr, bool /*first*/, UINT /*nPattern*/ )
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	// Make sure the transport is selected (Init did this too, but be safe).
	bool connected = MuriConnect(m_muriUseNetwork != 0, m_muriIp, m_muriComPort);

	// Triplet + bit-depth generation mirror PGenerator (DisplayRGBColorrPI) exactly - that
	// is the reference model. Foreground uses PiPercentToCode; the surround is the APL
	// background (PiBackground8ToCode) so window patches hit the target average level.
	// Bit depth is the page's level depth (GetUse10bitLevels, now Murideo-aware) so the
	// codes we send are byte-for-byte the triplet HCFR displays. depth 0=8bit/1=10bit; the
	// colour-space byte is the cat-99 id 0..4 the settings dialog applied - NOT a range flag,
	// see MuriCmdRgbTriplet. Deriving it from HCFR's range flag is what broke YCbCr.
	// HCFR's encoding - which numbers we compute - from the generator page's radios.
	bool lim = (m_b16_235 != 0);
	// The DEVICE's colour space and range both live in the cat-99 id the settings dialog
	// applied, and must NOT be derived from the flag above: deriving them made the first patch
	// of a sweep silently overwrite whatever the dialog had applied. Sending the id itself
	// re-asserts it - see MuriCmdRgbTriplet for why the byte takes the full cat-99 enum.
	// Range for RGB rides in the id (0 = full, 1 = limited), so there is no separate range to
	// send; YCbCr is 16-235 by definition.
	// Clamped here rather than trusting MuriCmdRgbTriplet's own 0..4 clamp: -1 (unknown, Init
	// could not connect) must never reach the wire, and the value sent should not depend on a
	// callee's guard. Resolved for real below, once a connect succeeds.
	int devCs = (m_muriColorSpaceId >= 0 && m_muriColorSpaceId <= 4) ? m_muriColorSpaceId : 0;
	double bgstim = m_displayWindow.m_bgStimPercent / 100.;
	double rect   = (double)m_displayWindow.m_rectSizePercent;
	double R1 = 0., G1 = 0., B1 = 0.;
	if (rect < 100.)		// subtract the window area so the average APL matches bgStim
	{
		R1 = min(255., max(0., (bgstim * 255 - clr[0] * rect / 100.) / (1 - rect / 100.)));
		G1 = min(255., max(0., (bgstim * 255 - clr[1] * rect / 100.) / (1 - rect / 100.)));
		B1 = min(255., max(0., (bgstim * 255 - clr[2] * rect / 100.) / (1 - rect / 100.)));
	}
	// The SIX-G takes 8-bit triplets only (0x006C); its output depth is a device setting.
	int bits = (s_muriModel == 1) ? 8 : (GetConfig()->GetUse10bitLevels() ? 10 : 8);
	int r   = PiPercentToCode(clr[0], lim, bits);
	int g   = PiPercentToCode(clr[1], lim, bits);
	int b   = PiPercentToCode(clr[2], lim, bits);
	int bgR = PiBackground8ToCode(R1, lim, bits);
	int bgG = PiBackground8ToCode(G1, lim, bits);
	int bgB = PiBackground8ToCode(B1, lim, bits);
	int win = (int)m_displayWindow.m_rectSizePercent; if (win <= 0 || win > 100) win = 100;

	// Dolby Vision engaged: the patch goes out as DV HDR tunnel pixels, for the range of the
	// packet the engage sent (the record's fullRange - HCFR's patch range at that engage; Init
	// engages before the run, so it is the range of the codes above). 16 - 235: the stimulus
	// maps to the signal the way the PGenerator DV path maps it - the video-range code HCFR
	// would send (16-235, or 64-940 at 10 bits), as 0..1 - and DolbyVisionTunnel encodes that
	// signal with the inverse of the packet's own YCbCr-to-RGB matrix. 0 - 255: the full-range
	// code (0-255, or 0-1023 at 10 bits) goes through DolbyVisionTunnel's full-range encoder,
	// which matches the full-range packet's matrix. Both for the container of the packet the
	// engage sent (the record's container: the reference's at that engage - the codes above are
	// computed for the active reference, and Init re-arms when its container changed), with that
	// container's matrix or Kr, Kb. A patch sent on this path is recorded as displayed with its
	// codes unknown, as madVR and Chromecast record theirs (WireSetup.h): a 12-bit YCbCr tunnel
	// pixel is not the RGB code a CColorWireSetup states, so no bits, range or codes are stated.
	// The normal Murideo path records the RGB codes it sends (below).
	// Engaged or not is decided by the CONFIGURED device, not by whatever the port has open
	// now: a serial port that failed to open on the first try must not turn a patch for an
	// engaged device into a normal-mode patch after Retry.
	// ... or the device the transport has open now: no normal-mode patch to an engaged device.
	const bool dv = MuriDvIsEngagedKey(MuriDvKey(s_muriModel, m_muriUseNetwork != 0, m_muriIp, m_muriComPort))
		|| MuriDvIsEngaged();
	int dvRefused = 0;		// the device's non-zero status for a DV patch
	int dvRefusedKw = 0x007C;	// the keyword refused: 0x007C, or the 0x0062 select after it (MuriDvPatch)
	bool sixgRefused = false;	// the SIX-G acknowledged a normal patch with a refusal status
	BYTE dvFgEven[3], dvFgOdd[3], dvBgEven[3], dvBgOdd[3];
	const CString dvKeyCfg = MuriDvKey(s_muriModel, m_muriUseNetwork != 0, m_muriIp, m_muriComPort);
	const bool dvFull = MuriDvIsEngagedKey(dvKeyCfg) ? MuriDvEngagedFullRange(dvKeyCfg) : MuriDvEngagedFullRange(MuriDvKeyNow());
	const int dvContainer = MuriDvIsEngagedKey(dvKeyCfg) ? MuriDvEngagedContainer(dvKeyCfg) : MuriDvEngagedContainer(MuriDvKeyNow());
	if (dv && dvFull)
	{
		const int fc[3] = { PiPercentToCode(clr[0], false, bits), PiPercentToCode(clr[1], false, bits), PiPercentToCode(clr[2], false, bits) };
		const int bc[3] = { PiBackground8ToCode(R1, false, bits), PiBackground8ToCode(G1, false, bits), PiBackground8ToCode(B1, false, bits) };
		DolbyVisionTunnel::EncodeFullRangePatch(fc, bits, dvFgEven, dvFgOdd, dvContainer);
		DolbyVisionTunnel::EncodeFullRangePatch(bc, bits, dvBgEven, dvBgOdd, dvContainer);
	}
	else if (dv)
	{
		const double sig[3] = {
			DolbyVisionTunnel::SignalFromVideoCode(PiPercentToCode(clr[0], true, bits), bits),
			DolbyVisionTunnel::SignalFromVideoCode(PiPercentToCode(clr[1], true, bits), bits),
			DolbyVisionTunnel::SignalFromVideoCode(PiPercentToCode(clr[2], true, bits), bits) };
		const double bsig[3] = {
			DolbyVisionTunnel::SignalFromVideoCode(PiBackground8ToCode(R1, true, bits), bits),
			DolbyVisionTunnel::SignalFromVideoCode(PiBackground8ToCode(G1, true, bits), bits),
			DolbyVisionTunnel::SignalFromVideoCode(PiBackground8ToCode(B1, true, bits), bits) };
		DolbyVisionTunnel::EncodePatch(sig, dvFgEven, dvFgOdd, dvContainer);
		DolbyVisionTunnel::EncodePatch(bsig, dvBgEven, dvBgOdd, dvContainer);
	}

	// As on the DVDO path: a patch that never reaches the device leaves the previous one on
	// screen, so the sweep would measure the wrong stimulus. Retry, then abort the sequence.
	int maxTries = GetConfig()->GetProfileInt("Debug","PatchSendRetries",3);
	if (maxTries < 1) maxTries = 1;
	if (maxTries > 10) maxTries = 10;
	bool sent = false;
	for (;;)
	{
		for (int attempt = 1; attempt <= maxTries && !sent; ++attempt)
		{
			if (attempt > 1 || !connected)		// see the DVDO loop: reachable when maxTries is 1
			{
				Sleep(200);
				if (!m_muriUseNetwork)		// serial: replace a handle whose device has gone away
					MuriDisconnect();
				connected = MuriConnect(m_muriUseNetwork != 0, m_muriIp, m_muriComPort);
			}
			if (!connected) continue;
			if (dv)
			{
				const int st = MuriDvPatch(dvFgEven, dvFgOdd, dvBgEven, dvBgOdd, win);
				sent = (st == 0 || st == DVSEND_NO_ACK);		// no acknowledgment: shown, as on the normal path
				if (st > 0)	// refused, not lost: no retry, no link-lost box
				{
					dvRefused = st;
					dvRefusedKw = s_muriDvPatchKw;
					break;
				}
			}
			else if (s_muriModel == 1)
			{
				sent = SixGCmdRgbTriplet(r, g, b, bgR, bgG, bgB, win);
				// Acknowledged with a refusal status: the device answered, so this is not a
				// lost link - no retry, no link-lost box (s_muriDiag names command and status).
				if (!sent && s_muriOpen && s_sixgLastAck > 0)
				{
					sixgRefused = true;
					break;
				}
			}
			else
			{
				if (m_muriColorSpaceId < 0)		// still unknown: Init's connect failed - see Init
					devCs = m_muriColorSpaceId = MuriSessionColorSpace();
				sent = MuriCmdRgbTriplet(r, g, b, bgR, bgG, bgB, win, (bits == 10) ? 1 : 0, devCs);
			}
		}
		if (sent || dvRefused || sixgRefused) break;
		// Off the UI thread there is no box: that is Cancel - see the DVDO loop.
		if (GetCurrentThreadId() != AfxGetApp()->m_nThreadID)
			break;
		// Same message pair serves every wired generator; the caption names the device. The
		// Seven-G reaches both arms of this depending on the transport it is configured for.
		UINT nLostMsg = m_muriUseNetwork ? IDS_GEN_NETWORK_LINK_LOST : IDS_GEN_SERIAL_LINK_LOST;
		CString lostText = LS(nLostMsg);
		// A SIX-G whose first patch was never proven gets its own text: whether a Murideo
		// answered at all, and the transcript to send, instead of "reconnect it".
		if (s_muriModel == 1 && s_sixgFirstPatchFail != 0)
			lostText.Format(LS(s_sixgFirstPatchFail == 1 ? IDS_GEN_SIXG_FIRST_PATCH_ANSWERED : IDS_GEN_SIXG_FIRST_PATCH_SILENT),
				(LPCTSTR)m_muriComPort);
		if (GetColorApp()->InMeasureMessageBox(lostText, CGDIGenerator_MuriModelName(),
			MB_RETRYCANCEL | MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND) != IDRETRY)
			break;
		// Retry is the user saying they have reconnected the device. MuriCmdRgbTriplet
		// failing does not clear this flag, so without forcing it the guard above would
		// never fire and the loop would keep writing into the same dead transport.
		connected = false;
	}

	if (sixgRefused)
	{
		// The SIX-G acknowledged the patch command with a refusal status. Say that, with the
		// command and status (IDS_GEN_SIXG_REJECTED, already in s_muriDiag), and stop the
		// sequence rather than measure a screen that is not the patch.
		GetColorApp()->InMeasureMessageBox(s_muriDiag, CGDIGenerator_MuriModelName(), MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
		return FALSE;
	}
	if (dvRefused)
	{
		// The device refused the DV HDR patch command or the 0x0062 pattern select after it:
		// leave Dolby Vision (restore, normal black) so the run still ends on black, and say so -
		// this is not a lost link.
		CString msg, more, note;
		msg.Format(LS(IDS_GEN_MURI_DV_PATCH_REFUSED), CGDIGenerator_MuriModelName(), dvRefusedKw, dvRefused);
		msg += _T(" ");
		msg += MuriDvLeaveForNormal(more, &note) ? note : more;		// a failed restore still sends the normal black
		GetColorApp()->InMeasureMessageBox(msg, CGDIGenerator_MuriModelName(), MB_ICONERROR | MB_TOPMOST | MB_SETFOREGROUND);
		return FALSE;
	}
	if (!sent)
		return FALSE;		// stop the sequence rather than measure a stale patch

	// Wire-setup record (WireSetup.h), on either path only now that the patch was sent (a
	// failed send returned above, leaving DisplayRGBColor's invalidation in place).
	if (!dv)
	{
		s_muriPatchUp = true;	// on screen until a run-end black replaces it (MuriRunEndBlack)
		// Wire-setup record (WireSetup.h), only now that the 0x008C frame was sent (a
		// failed send returned above, leaving DisplayRGBColor's invalidation in place).
		// As on the PGenerator path: the codes HCFR computed and handed to the device in
		// this frame, at the depth the frame declared, in HCFR's encoding (m_b16_235).
		// The device's own range rides in the color-space byte HCFR sent, but the device
		// does not report it back for this patch, so it stays unknown.
		CColorWireSetup wire;
		wire.wireBits = bits;
		wire.encodingRange = lim ? WIRE_RANGE_LIMITED : WIRE_RANGE_FULL;
		wire.generatorId = WIRE_GENERATOR_GDI;
		wire.outputMode = (s_muriModel == 1) ? DISPLAY_SIXG : DISPLAY_MURIDEO;	// SIX-G: 8-bit 0x006C codes
		wire.wireCode[0] = r;
		wire.wireCode[1] = g;
		wire.wireCode[2] = b;
		const double stim[3] = { clr[0], clr[1], clr[2] };
		WireDisplayRecord::Record ( stim, wire );
	}
	else
	{
		// Dolby Vision: the tunnel patch for exactly this stimulus was sent (sent counts an
		// unacknowledged send as shown, as on the normal path). A tunnel
		// pixel is not the RGB code a CColorWireSetup states (see the DV note above), so, as
		// for madVR and Chromecast, the record says displayed with the bits, HCFR's encoding
		// and the codes unknown.
		CColorWireSetup wire;
		wire.generatorId = WIRE_GENERATOR_GDI;
		wire.outputMode = (s_muriModel == 1) ? DISPLAY_SIXG : DISPLAY_MURIDEO;
		const double stim[3] = { clr[0], clr[1], clr[2] };
		WireDisplayRecord::Record ( stim, wire );
	}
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
	// measured-white ratio, and PQ/HLG/Dolby Vision targets are absolute). The
	// settings page forces it to 100 only when OK'd in PQ, so a value set in SDR
	// survives a switch to HDR -- ignore it here, where every sweep goes through.
	// Dolby Vision (8, 9) too: its stimulus is the one requested, and a dimmed
	// p_clr - one ulp off clr even at Intensity 100 - would leave a codeless
	// record (madVR, Chromecast, the Murideo DV tunnel) that cannot be re-keyed
	// below, so the reading would be stamped as not displayed.
	if ( GetConfig()->m_GammaOffsetType == 5 || GetConfig()->m_GammaOffsetType == 7
		 || GetConfig()->m_GammaOffsetType == 8 || GetConfig()->m_GammaOffsetType == 9 )
		do_Intensity = false;

	p_clr[0] = clr[0] * m_displayWindow.m_Intensity / 100;
	p_clr[1] = clr[1] * m_displayWindow.m_Intensity / 100;
	p_clr[2] = clr[2] * m_displayWindow.m_Intensity / 100;

	//see if we need to reconnect generator
	if (!this->m_bisInited)
		Init();

	// Only the DVDO/Murideo arms below report failure; every other branch keeps the historical
	// unconditional TRUE. Without this the patch-send failure never reaches the measurement
	// loop, which stops on FALSE (Measure.cpp), and a sweep would run on against a dead link.
	BOOL bDisplayOk = TRUE;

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
		else if ( m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
			bDisplayOk = DisplayRGBColorDVDO (do_Intensity?p_clr:clr, GetConfig()->m_isSettling, nPatternInfo );
		else if ( m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_MURIDEO || m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_SIXG )
			bDisplayOk = DisplayRGBColorMurideo (do_Intensity?p_clr:clr, GetConfig()->m_isSettling, nPatternInfo );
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
			if ( ( wire.outputMode == DISPLAY_rPI || wire.outputMode == DISPLAY_MURIDEO || wire.outputMode == DISPLAY_SIXG )
				&& ( wire.wireBits == 8 || wire.wireBits == 10 ) )
			{
				for ( int c = 0; c < 3; c ++ )
					codes[c] = PiPercentToCode ( clr[c], !!m_b16_235, wire.wireBits );
			}
			else if ( wire.outputMode == DISPLAY_DVDO && wire.wireBits == 8 )
			{
				for ( int c = 0; c < 3; c ++ )
					codes[c] = ColorRGBDisplay::ConvertPercentToBYTE ( clr[c], m_b16_235 != 0 );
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

	return bDisplayOk;
}


BOOL CGDIGenerator::PaintsTestColorWnd()
{
	return m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_GDI_Hide;
}

BOOL CGDIGenerator::CanDisplayAnsiBWRects()
{
	return ((m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_madVR) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_DVDO) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_MURIDEO) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_SIXG));
}

BOOL CGDIGenerator::CanDisplayAnimatedPatterns(BOOL isSpecialty)
{
	if (isSpecialty && m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_madVR && m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_DVDO && m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_MURIDEO && m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_SIXG)
		return TRUE;

	return ((m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_madVR) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_ccast) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_rPI) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_DVDO) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_MURIDEO) && (m_GDIGenePropertiesPage.m_nDisplayMode != DISPLAY_SIXG) ? TRUE:FALSE);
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
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{	// take the transport lock like every other s_dvdoPort user, and report the
		// send honestly - a closed port used to look like a displayed pattern.
		CSingleLock lock ( &s_genSerialLock, TRUE );
		return DvdoSendPattern(40 /*Sharpness*/) ? TRUE : FALSE;
	}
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
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{	// take the transport lock like every other s_dvdoPort user, and report the
		// send honestly - a closed port used to look like a displayed pattern.
		CSingleLock lock ( &s_genSerialLock, TRUE );
		return DvdoSendPattern(3 /*EVOT pixel*/) ? TRUE : FALSE;
	}
	m_displayWindow.DisplayDotPattern(clr, dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayHVLinesPattern( const ColorRGBDisplay& clr , BOOL dot2, BOOL vLines)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{	// take the transport lock like every other s_dvdoPort user, and report the
		// send honestly - a closed port used to look like a displayed pattern.
		CSingleLock lock ( &s_genSerialLock, TRUE );
		return DvdoSendPattern(vLines ? 4 /*EVOT H/V line*/ : 5 /*EVOT H line*/) ? TRUE : FALSE;
	}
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
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{	// take the transport lock like every other s_dvdoPort user, and report the
		// send honestly - a closed port used to look like a displayed pattern.
		CSingleLock lock ( &s_genSerialLock, TRUE );
		return DvdoSendPattern(1 /*FRMGEOM*/) ? TRUE : FALSE;
	}
	m_displayWindow.DisplayGeomPattern(dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayConvPattern( BOOL dot2, UINT nPads)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{	// take the transport lock like every other s_dvdoPort user, and report the
		// send honestly - a closed port used to look like a displayed pattern.
		CSingleLock lock ( &s_genSerialLock, TRUE );
		return DvdoSendPattern(21 /*Crosshatch fine*/) ? TRUE : FALSE;
	}
	m_displayWindow.DisplayConvPattern(dot2, nPads);
	return TRUE;
}

BOOL CGDIGenerator::DisplayColorPattern( BOOL dot2)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{	// take the transport lock like every other s_dvdoPort user, and report the
		// send honestly - a closed port used to look like a displayed pattern.
		CSingleLock lock ( &s_genSerialLock, TRUE );
		return DvdoSendPattern(8 /*8-bar 100%*/) ? TRUE : FALSE;
	}
	m_displayWindow.DisplayColorPattern(dot2);
	return TRUE;
}

BOOL CGDIGenerator::DisplayPatternPicture(HMODULE hInst, UINT nIDResource, BOOL bResizePict)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	m_displayWindow.DisplayPatternPicture(hInst,nIDResource,bResizePict);
	return TRUE;
}


// Report the COM ports the generator currently HOLDS OPEN, whatever display mode is
// configured. Argyll's meter detection must skip these: probing a port this process has
// open stalls for seconds and then reports a spurious meter error. Gating the exclusion
// on the configured mode alone misses a port that Show or Apply left open before the
// user switched the output back to GDI - the mode says GDI, but the handle is still ours.
void CGDIGenerator_OpenGeneratorComPorts(std::vector<std::string>& out)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	if (s_dvdoOpen && !s_dvdoOpenPort.IsEmpty()) out.push_back((LPCSTR)s_dvdoOpenPort);
	if (s_muriOpen && !s_muriOpenPort.IsEmpty()) out.push_back((LPCSTR)s_muriOpenPort);
}

// Run end on a wired generator: put a full black field on screen before the transport is
// let go. Release is where every measurement run ends - normal completion, Escape/Stop, a
// sensor-error Abort, a lost patch (DisplayRGBColor returned FALSE and the caller released),
// the continuous-measurement worker stopping, and the pattern tools closing - so this is the
// one place that covers them all, as CGenerator::Release does for PGenerator with its black
// PatternDynamic template. Without it the device kept the last patch the sweep sent (on an
// SDR sweep, a bright white window) on an unattended display: an OLED burn-in risk.
//
// One attempt, no Retry/Cancel box: this also runs on the continuous-measurement worker and
// after a lost-patch abort, where the device may be gone. The cost is then bounded by the
// transport's own timeouts (a failed COM open returns at once; a TCP connect is capped at 3 s).
//
// DVDO: an AA frame, not 80=35. AA always renders, while an 80 pattern renders only in the
// "Test Patterns" pass-through mode (see NOTE 1 in DvdoOpen). The frame is the black AA patch
// CGDIGenerator_DvdoApplyOutput already sends, with the session's colour space and output range,
// so it changes nothing about the device's format. Code 0 is black in either range: it IS black
// for a full-range output and at or below black for a limited one.
// Returns false only when a patch HCFR sent may still be on the screen: one went out this
// session (s_dvdoPatchUp) and the black could not be written to an open port. The caller
// then tells the user (IDS_GEN_END_BLACK_NOT_SENT) - an unattended OLED must not be left on
// a bright patch without a word. With nothing of ours on screen an unreachable device is
// not reported: there is nothing to clear.
static bool DvdoRunEndBlack(const CString& comPort, int colorSpace, int outputRange)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	int rng = (outputRange != 0) ? 0 : 1;	// AA range field: 0 = Limited, 1 = Full (see DisplayRGBColorDVDO)
	char v[96];
	sprintf(v, "%d %d %d %d %d %d %d %d", 0, 0, 0, 100, 0, rng, colorSpace, rng);
	bool tried = false;
	if (!s_dvdoOpen)
	{
		CString fw;
		tried = true;		// this open is the one attempt
		if (!comPort.IsEmpty()) DvdoOpen(comPort, 0, &fw, false /*no setup*/);
	}
	if (s_dvdoOpen)
	{
		if (!s_dvdoArmed) { DvdoSendPattern(kDvdoArmPattern); s_dvdoArmed = true; }	// AA renders only once armed
		if (!(s_dvdoOpen && DvdoCommand("AA", std::vector<std::string>(1, v))) && !tried)
		{
			// Not acknowledged, or the write failed. The usual cause is a handle that went stale
			// when the USB cable was pulled and put back during a run that sent no further patch
			// (continuous measures on one color): the port still counts as open, the black goes
			// nowhere, and the last patch stays on screen (rig 2026-12-01). One reopen and one more
			// black, still without a box: a device that is really gone fails the open at once. The
			// frame keeps the session's color space and range, so it causes no re-lock and a
			// second copy of it is harmless.
			DvdoClose();
			Sleep(300);		// an immediate reopen can fail on the virtual COM driver (see DvdoOpen)
			CString fw;
			if (!comPort.IsEmpty() && DvdoOpen(comPort, 0, &fw, false /*no setup*/))
			{
				if (!s_dvdoArmed) { DvdoSendPattern(kDvdoArmPattern); s_dvdoArmed = true; }
				if (s_dvdoOpen) DvdoCommand("AA", std::vector<std::string>(1, v));
			}
		}
	}
	// Written to an open port (first try or after the reopen): the black is taken as shown.
	// The acknowledgment is not required for that - see DvdoApplyOutput.
	if (s_dvdoOpen && s_dvdoLastWriteOk)
	{
		FlushFileBuffers(s_dvdoPort.hComm);
		s_dvdoPatchUp = false;
		s_dvdoOwedBlack.clear(); s_dvdoOwedPort.Empty();
		return true;
	}
	if (!s_dvdoPatchUp) return true;		// nothing of ours on screen: nothing to clear or to report
	s_dvdoOwedBlack = v; s_dvdoOwedPort = comPort;	// paid at the next open of this port (DvdoOpen)
	return false;
}

// Murideo: a full-size 0x008C black over a black surround, in the pattern range of the run that
// ends (lim: the generator's m_b16_235, every patch of the run was encoded with it) - code 16 (64
// at 10 bits) for 16 - 235, code 0 for 0 - 255 (DolbyVisionTunnel::MurideoBlackCode). It is the
// same black a settings Apply and "Patterns off" leave up, so the idle screen is one black whatever
// put it there. It used to be code 0 whatever the range. The colour-space byte rewrites the
// device's cat-99 register (see MuriCmdRgbTriplet), so it carries the session's id, exactly as the
// sweep's own patches did, and the depth byte the sweep's depth.
// The SIX-G gets its own 0x006C black (8-bit, no color-space byte; see SixGCmdRgbTriplet).
// Returns false only when a patch HCFR sent may still be on the screen (s_muriPatchUp) and the
// black could not be sent - the same contract as DvdoRunEndBlack, and the caller reports it the
// same way. On serial a failed write gets one reopen and one more black: a handle that went
// stale while no patch was being sent (cable pulled and put back during continuous measures on
// one color) still counts as open, exactly as on the DVDO. A SIX-G that acknowledged the black
// with a refusal status answered, so its port is not stale: no reopen, the black is not shown.
static bool MuriRunEndBlack(bool useNet, const CString& ip, const CString& comPort, int tcpPort, int csId, int depth, bool lim)
{
	CSingleLock lock ( &s_genSerialLock, TRUE );
	MuriSetTcpPort((tcpPort > 0) ? tcpPort : 23);
	bool sent = false;
	for (int attempt = 0; attempt < 2 && !sent; ++attempt)
	{
		if (attempt == 1)
		{
			if (s_muriUseNet) break;		// connectionless: there is no handle to replace
			if (s_muriModel == 1 && s_muriOpen && s_sixgLastAck > 0) break;	// refused, not lost
			MuriDisconnect();
			Sleep(300);		// an immediate reopen can fail on a virtual COM driver (see MuriConnect)
		}
		if (!MuriConnect(useNet, ip, comPort)) continue;
		if (s_muriModel == 1)
		{
			const int k8 = DolbyVisionTunnel::MurideoBlackCode(lim, 0);		// 8-bit triplet
			sent = SixGCmdRgbTriplet(k8, k8, k8, k8, k8, k8, 100);
		}
		else
		{
			if (csId < 0 || csId > 4) csId = MuriSessionColorSpace();	// never learned this session: as Init does
			const int k = DolbyVisionTunnel::MurideoBlackCode(lim, depth);
			sent = MuriCmdRgbTriplet(k, k, k, k, k, k, 100, depth, csId);
		}
	}
	if (sent) { s_muriPatchUp = false; s_muriOwedBlack = false; s_muriOwedPort.Empty(); return true; }
	// Not sent with a patch of ours up: on serial the black is owed to this port and goes out at
	// its next successful open (MuriSerialOpen). Not for a SIX-G refusal - the device answered and
	// would refuse it again - and not for the network transport, which has no open to hang it on.
	if (s_muriPatchUp && !s_muriUseNet && !comPort.IsEmpty() && !(s_muriModel == 1 && s_muriOpen && s_sixgLastAck > 0))
	{
		s_muriOwedBlack = true; s_muriOwedPort = comPort;
		s_muriOwedModel = s_muriModel; s_muriOwedDepth = depth; s_muriOwedCs = csId; s_muriOwedLim = lim;
	}
	return !s_muriPatchUp;
}

// The run-end black did not go out and a patch of ours may still be up. Release also runs on
// the continuous-measurement worker, so the text is posted to the main window, which shows it
// once (CMainFrame::OnBkgndMeasureStopped), in the same box as a lost patch's reason when
// there is one (wParam 1 = the black's note, shown after the stop reason).
static void PostEndBlackNotSent(LPCTSTR device)
{
	CString * pReason = new CString;
	pReason -> Format ( LS(IDS_GEN_END_BLACK_NOT_SENT), device );
	CWnd * pMain = AfxGetApp () -> m_pMainWnd;
	if ( pMain == NULL || ! ::IsWindow ( pMain -> m_hWnd ) || ! pMain -> PostMessage ( WM_BKGND_MEASURE_STOPPED, 1, (LPARAM) pReason ) )
		delete pReason;
}

BOOL CGDIGenerator::Release(INT nbNext)
{
	GetColorApp() -> SetPatternWindow ( NULL );
	// Dolby Vision engaged: the end of a run, an abort and a disconnect all leave the DV
	// black up, never a normal-mode black while DV is engaged (unattended-OLED rule).
	bool dvBlackNotSent = false;
	const bool dvBlack = CGDIGenerator_MuriDvOnRelease(&dvBlackNotSent);
	if (dvBlack) s_muriPatchUp = false;	// the Dolby Vision black replaced whatever normal patch was up
	// Not s_muriPatchUp even when that black did not go out: an owed normal-mode black would reach
	// the device at its next open while it is still engaged. The black is reported instead, and
	// the Dolby Vision black is owed to the device (MuriDvOwedBlackAtOpen).
	if (dvBlackNotSent) PostEndBlackNotSent(CGDIGenerator_MuriModelName());
	// Black first, while the transport is still up - see DvdoRunEndBlack. Keyed on the output the
	// patches were routed to (DisplayRGBColor routes on the page's mode), so a GDI or madVR run
	// never touches a wired device the user may have left showing a pattern of their own.
	// There is no queued inter-run hold in HCFR to exempt: nbNext is only PGenerator's
	// "End of sequence" caption and the Ki/manual-DVD remaining-count, and both still end black.
	if (m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_DVDO)
	{
		if (!DvdoRunEndBlack(m_dvdoComPort, m_dvdoColorSpace, m_dvdoOutputRange))
			PostEndBlackNotSent(_T("DVDO AVLab TPG"));
	}
	else if ((m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_MURIDEO || m_GDIGenePropertiesPage.m_nDisplayMode == DISPLAY_SIXG)
		&& !dvBlack)
	{
		if (!MuriRunEndBlack(m_muriUseNetwork != 0, m_muriIp, m_muriComPort, m_muriTcpPort, m_muriColorSpaceId,
				GetConfig()->GetUse10bitLevels() ? 1 : 0, m_b16_235 != 0))
			PostEndBlackNotSent(CGDIGenerator_MuriModelName());
	}
	// Unconditional: Show and Apply deliberately leave the port open, so a session that
	// ends after the user has switched the output back to GDI would otherwise strand the
	// handle. Both closers are no-ops when nothing is open.
	DvdoClose();
	MuriDisconnect();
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