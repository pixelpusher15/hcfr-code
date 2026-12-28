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

// DataSetDoc.cpp : implementation of the CDataSetDoc class
//

#include "stdafx.h"
#include "ColorHCFR.h"

#include "DataSetDoc.h"
#include "FailedReadingRule.h"

#include "Measure.h"
#include "MainView.h"
#include "DocTempl.h"
#include "CIEChartView.h"
#include "LuminanceHistoView.h"
#include "NearBlackHistoView.h"
#include "NearWhiteHistoView.h"
#include "RGBHistoView.h"
#include "ColorTempHistoView.h"
#include "SatLumHistoView.h"
#include "SatLumShiftView.h"
#include "MeasuresHistoView.h"
#include "MeasuresHistoView.h"
#include "DuplicateDocDlg.h"

#include "GDIGenerator.h"
#include "ManualDVDGenerator.h"
#include "KiGenerator.h"

#include "SimulatedSensor.h"
#include "KiSensor.h"
#include "SpyderIISensor.h"
#include "DTPSensor.h"
#include "EyeOneSensor.h"
#include "MTCSSensor.h"
#include "Spyder3Sensor.h"
#include "ArgyllSensor.h"
#include "CRISensor.h"
#include "AdmesySensor.h"
#include "SpectralSampleDlg.h"

#include "Matrix.h"
#include "ArchiveExtension.h"
#include "NewDocWizard.h"

#include "Export.h"

#include "MainFrm.h"

#include "RefColorDlg.h"
#include "ScaleSizes.h"

#include "DocEnumerator.h"
#include "SweepConfirmRule.h"
#include <math.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

// Defined below (near the calibration entry points); used by the new-document
// wizard's Argyll branch as well. The last two are also the meter correction
// page's (CArgyllSensor::ApplyCorrectionChoice), as is PeekCorrectionFile.
static bool ConfirmMatrixCalOverSpectral(CSensor* pSensor, LPCSTR fileToLoad = NULL);
bool RefuseMatrixCalOverDriverSpectral(CSensor* pSensor);
BOOL LoadCalibrationFileKeepingSpectral(CSensor* pSensor, CString & fileName);
CSensor * CreateSensorObject(int aID);	// below CreateSensor

/////////////////////////////////////////////////////////////////////////////
// Current file format version. 
// When loading, only versions <= CURRENT_FILE_FORMAT_VERSION are accepted
// Version 1 is for ColorHCFR version <= 1.12 beta 61
// Version 2 is for ColorHCFR version >= 1.12 beta 62
// Version 3 is for ColorHCFR version >= 2.0 beta 144

// Version 4 was the unreleased Bodner layout (CColor tens-digit flags, CSensor v2 or v3)
// Version 5 (issue #193): every block ends with an extension trailer; new fields go there
#define CURRENT_FILE_FORMAT_VERSION	5
#define _S(id) (CString(LPCTSTR(id))) 

extern CPtrList gOpenedFramesList;	// Implemented in MultiFrm.cpp

BOOL	g_bNewDocUseDDEInfo = FALSE;
BOOL	g_bNewDocIsDuplication = FALSE;

CString g_NewDocName;
CString g_ThcFileName;
int		g_NewDocGeneratorID = 0;
int		g_NewDocSensorID = 0;
UINT	m_nPat;
Matrix	g_NewDocSensorMatrix;

CDataSetDoc * g_DocToDuplicate;


/////////////////////////////////////////////////////////////////////////////
// Background thread control (continuous measures)

// Internal data to handle background execution

       CWinThread*			g_hThread = NULL;
       BOOL				g_bTerminateThread = FALSE;
       CDataSetDoc *	g_pDataDocRunningThread = NULL;	// View running background thread
static BOOL				g_bGDIGeneratorRunning = FALSE;
static BOOL				g_bGeneratorUsesScreenBlanking = FALSE;
static ColorRGBDisplay	g_CurrentColor;
static CRITICAL_SECTION g_CritSec;
static CPtrList			g_MeasuredColorList;
volatile BOOL			g_bInsideBkgndRefresh = FALSE;

// The generator a patch that never arrived was meant for, named in the stop reason
// below: a wired output by its device, as its Retry/Cancel caption names it; any other
// generator by its own name.
static CString BkgndGeneratorName ( CGenerator * pGenerator )
{
	if ( pGenerator -> IsKindOf ( RUNTIME_CLASS ( CGDIGenerator ) ) )
	{
		int nMode = ( (CGDIGenerator *) pGenerator ) -> m_nDisplayMode;
		if ( nMode == DISPLAY_DVDO )
			return _T("DVDO AVLab TPG");
		if ( nMode == DISPLAY_MURIDEO || nMode == DISPLAY_SIXG )
			return CString ( CGDIGenerator_MuriModelNameOf ( nMode == DISPLAY_SIXG ? 1 : 0 ) );
	}
	return pGenerator -> GetName ();
}

// The background thread function
static UINT __cdecl BkgndThreadFunc ( LPVOID lpParameter )
{
    CrashDump useInThisThread;
    try
    {
	    CSensor *		pSensor = g_pDataDocRunningThread-> m_pSensor;	// Assume sensor is initialized
	    CGenerator *	pGenerator = g_pDataDocRunningThread -> m_pGenerator;
    	
	    CColor			measuredColor;
	    CString			Msg;

	    CView *			pView;
	    POSITION		pos;
		int				m_d = 0;
			    
		pos = g_pDataDocRunningThread -> GetFirstViewPosition ();
		if (!pos)
			g_bTerminateThread = TRUE;
		else
		{
			pView = g_pDataDocRunningThread -> GetNextView ( pos );
			if (!pView)
				g_bTerminateThread = TRUE;
			else
				m_d = ((CMainView*)pView)->m_displayMode;
		}

	    do
	    {
		    // Main loop
		    if ( g_bTerminateThread )
		    {
			    // Exit
			    break;
		    }

			// FALSE from DisplayRGBColor is a patch that never reached the generator: the wired
			// generators (DVDO/Murideo) return it when their link is lost, and on this worker
			// they take it as Cancel rather than raise Retry/Cancel (see DisplayRGBColorDVDO).
			// Measuring then would record the previous patch as this color, so the run ends
			// through the error path below. That path, not g_bTerminateThread, is how this loop
			// ends itself: it also clears g_hThread, and this thread's CWinThread deletes itself
			// on exit, so a later Stop would otherwise wait on a freed object.
			BOOL bPatternOk = TRUE;
			if ( g_bGDIGeneratorRunning )
		    {
				CGenerator::MeasureType MT = CGenerator::MT_UNKNOWN;
				ColorRGBDisplay clr = ( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) ->m_wndTestColorWnd.GetTestColor ();
		    
				m_nPat++;
				if ( ( (m_nPat % GetConfig()->m_ablFreq) == 0) && GetConfig()->m_bABL )
				{
					// Result not checked: this ABL refresh frame is always followed by the real patch
					// below (its condition includes the same ABL test), and that one is checked.
					pGenerator->DisplayRGBColor(ColorRGBDisplay((double)GetConfig()->m_ablLevel), MT);
					Sleep(GetConfig()->m_ablDuration);
				}

				if ( g_CurrentColor != clr || (( (m_nPat % GetConfig()->m_ablFreq) == 0) && GetConfig()->m_bABL) )
			    {
				    g_CurrentColor = clr;
												
					if ( m_d == 1 || (m_d < 11 && m_d > 4) )
						MT = CGenerator::MT_ACTUAL;

						if ( ! pGenerator->DisplayRGBColor(clr, MT) )
							bPatternOk = FALSE;

						if ( bPatternOk )
						{
							// The read below follows straight away, so wait the Patch delay after a
							// color change (as the sweeps do in WaitForDynamicIris); otherwise the
							// first read mixes the old and new color. Short steps keep Stop responsive.
							DWORD dwDelay = (DWORD)abs(GetConfig()->m_latencyTime);
							DWORD dwStart = GetTickCount();
							while ( ! g_bTerminateThread && (GetTickCount() - dwStart) < dwDelay )
								Sleep ( 10 );
						}
			    }
		    }

		    // Perform one measure - not of a patch that never reached the generator
			// With no generator running nothing displayed g_CurrentColor: it is the
			// 0.5% placeholder or the last test color. Drop any display record so
			// the read can never be stamped as a real patch (WireSetup.h).
			if ( ! g_bGDIGeneratorRunning )
				WireDisplayRecord::Invalidate();
		    if ( bPatternOk )
			    measuredColor=pSensor->MeasureColor(g_CurrentColor);  // don't know the color to measure so default value to mid gray...
		    if ( g_bTerminateThread )
		    {
			    // Exit
			    break;
		    }

		    if( bPatternOk && pSensor->IsMeasureValid())
		    {
			    if ( ! g_bTerminateThread )
			    {
				    CColor * pMeasurement = new CColor;
				    *pMeasurement = measuredColor;

				    while ( g_bInsideBkgndRefresh )
					
					Sleep ( 500 ); //allow for user interaction

				    EnterCriticalSection (& g_CritSec );
				    g_MeasuredColorList.AddTail ( pMeasurement );
				    LeaveCriticalSection (& g_CritSec );

				    // Post message to first document view (this message is treated by the document object)
				    AfxGetMainWnd () -> PostMessage ( WM_BKGND_MEASURE_READY, (WPARAM) g_pDataDocRunningThread );
			    }
		    }
		    else
		    {
			    // Error (no valid measure, or the patch was not displayed): close thread.
			    // A sensor that says why (its error string) has the reason shown once, with
			    // the sweeps' "An error occurred:" text, on the UI thread
			    // (CMainFrame::OnBkgndMeasureStopped); one with no reason shows nothing new.
			    // A patch that never reached the generator was not read: no sensor reason.
			    if ( bPatternOk && ! pSensor -> GetErrorString ().IsEmpty () )
			    {
				    CString * pReason = new CString;
				    pReason -> LoadString ( IDS_ANERROROCCURED );
				    *pReason += pSensor -> GetErrorString ();
				    CWnd * pMain = AfxGetMainWnd ();
				    if ( pMain == NULL || ! pMain -> PostMessage ( WM_BKGND_MEASURE_STOPPED, 0, (LPARAM) pReason ) )
					    delete pReason;
			    }
			    else if ( ! bPatternOk )
			    {
				    // The patch never reached the generator: its link was lost, and on this
				    // worker the generator took that as Cancel without a box. A run never stops
				    // without the user learning why, so this reason is shown once, the same way.
				    CString * pReason = new CString;
				    pReason -> Format ( IDS_GEN_PATCH_LOST_RUN_STOPPED, (LPCTSTR) BkgndGeneratorName ( pGenerator ) );
				    CWnd * pMain = AfxGetMainWnd ();
				    if ( pMain == NULL || ! pMain -> PostMessage ( WM_BKGND_MEASURE_STOPPED, 0, (LPARAM) pReason ) )
					    delete pReason;
			    }
			    g_hThread = NULL;
			    g_bTerminateThread = FALSE;

			    if ( GetConfig()->m_bContinuousMeasures )
			    {
				    pos = g_pDataDocRunningThread -> GetFirstViewPosition ();
				    while ( pos )
				    {
					    pView = g_pDataDocRunningThread -> GetNextView ( pos );
					    if ( IsWindow ( pView -> m_hWnd ) && pView -> IsKindOf ( RUNTIME_CLASS ( CMainView ) ) )
					    {
						    // Reset button image to the green arrow only when in free measures mode
						    if ( ( (CMainView*) pView ) -> m_displayMode == 2 )
						    {
		 					    ( (CMainView*) pView ) -> m_grayScaleButton.SetBitmaps(IDB_MEAS_CONT,RGB(0,0,0));
							    Msg.LoadString ( IDS_RUNCONTINUOUS );
							    ( (CMainView*) pView ) -> m_grayScaleButton.SetTooltipText(Msg);
						    }
					    }
				    }
			    }
    			
			    if ( g_bGDIGeneratorRunning )
			    {
				    g_pDataDocRunningThread->GetGenerator()->Release(-99);

				    if ( g_bGeneratorUsesScreenBlanking )
				    {
					    g_pDataDocRunningThread->GetGenerator()->m_doScreenBlanking = TRUE;
					    g_bGeneratorUsesScreenBlanking = FALSE;
				    }

				    g_bGDIGeneratorRunning = FALSE;
			    }
    			
			    g_pDataDocRunningThread = NULL;
			    break;
		    }

	    } while ( TRUE );

		
	    pSensor -> Release ();
	    DeleteCriticalSection (& g_CritSec );
	
    }
    catch(std::exception& e)
    {
        std::cerr << "Exception in measurement thread : " << e.what() << std::endl;
    }
    catch(...)
    {
        std::cerr << "Unexpected Exception in measurement thread" << std::endl;
    }
	return 0;
}

BOOL StartBackgroundMeasures ( CDataSetDoc * pDoc )
{
	BOOL		bOk = FALSE;
	DWORD		dw;
	CString		Msg, Title;
	CView *		pView;
	POSITION	pos;

	if ( pDoc && g_pDataDocRunningThread == NULL && g_hThread == NULL )
	{
		if(pDoc->m_pSensor->Init(FALSE) != TRUE)
		{
			Msg.LoadString ( IDS_ERRINITSENSOR );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return FALSE;
		}
		
		g_CurrentColor = ColorRGBDisplay(0.5, 0.5, 0.5);

		CString str, str2;
		str.LoadString(IDS_GDIGENERATOR_NAME);
		str2 = pDoc->GetGenerator()->GetName();
		pos = pDoc -> GetFirstViewPosition ();
		pView = pDoc -> GetNextView ( pos );
		int m_d = ((CMainView*)pView)->m_displayMode;
		
		if ( str == str2 )
		{
//			if ( ( ((CGDIGenerator*) pDoc->GetGenerator() ) -> IsOnOtherMonitor () || ( (CMainView*) pView ) -> m_displayMode == DISPLAY_madVR) && GetConfig()->m_bContinuousMeasures )
			if ( GetConfig()->m_bDisplayTestColors )
			{
				// Remove screen blanking flag
				g_bGeneratorUsesScreenBlanking = pDoc->GetGenerator()->m_doScreenBlanking;
				pDoc->GetGenerator()->m_doScreenBlanking = FALSE;

				if ( ! pDoc->GetGenerator()->Init() )
				{
					pDoc->m_pSensor->Release ();

					if ( g_bGeneratorUsesScreenBlanking )
					{
						pDoc->GetGenerator()->m_doScreenBlanking = TRUE;
						g_bGeneratorUsesScreenBlanking = FALSE;
					}

					Msg.LoadString ( IDS_ERRINITGENERATOR );
					Title.LoadString ( IDS_ERROR );
					if ( ! pDoc->GetGenerator()->m_initShowedError )	// Init already said why
						GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
					return FALSE;
				}

				ColorRGBDisplay clr = ( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) ->m_wndTestColorWnd.GetTestColor ();
				if (!clr.isValid())
					clr = ColorRGBDisplay(0.25);
				g_CurrentColor = clr;
				CGenerator::MeasureType MT = CGenerator::MT_UNKNOWN;							
				if ( m_d <= 1 || (m_d < 11 && m_d > 4) )
					MT = CGenerator::MT_ACTUAL;
				if ( ! pDoc->GetGenerator()->DisplayRGBColor(clr,MT, m_nPat) )
				{
					// The first patch never reached the generator and the user chose Cancel in its
					// Retry/Cancel box (this is the UI thread): do not start measuring a screen that
					// is not showing it. Unwind what the Init above set up.
					pDoc->GetGenerator()->Release(-99);
					pDoc->m_pSensor->Release ();
					if ( g_bGeneratorUsesScreenBlanking )
					{
						pDoc->GetGenerator()->m_doScreenBlanking = TRUE;
						g_bGeneratorUsesScreenBlanking = FALSE;
					}
					return FALSE;
				}
				Sleep(500); //delay 1st pattern, after that delay is not needed [no color change]
				g_bGDIGeneratorRunning = TRUE;
			}
		}

		// Create the background thread
		g_bTerminateThread = FALSE;
		g_pDataDocRunningThread = pDoc;
		InitializeCriticalSection (& g_CritSec );
		g_hThread = AfxBeginThread (BkgndThreadFunc, & dw );

		if ( g_hThread != NULL )
		{
			// Background thread is running
			pDoc->GetMeasure()->m_binMeasure = TRUE;
			if ( GetConfig()->m_bContinuousMeasures )
			{
				pos = g_pDataDocRunningThread -> GetFirstViewPosition ();
				while ( pos )
				{
					pView = g_pDataDocRunningThread -> GetNextView ( pos );
					if ( IsWindow ( pView -> m_hWnd ) && pView -> IsKindOf ( RUNTIME_CLASS ( CMainView ) ) )
					{
						if ( ( (CMainView*) pView ) -> m_displayMode == 2 )
						{
							//( (CMainView*) pView ) -> m_grayScaleButton.SetIcon(IDI_STOP_ICON,24,24);
							( (CMainView*) pView ) -> m_grayScaleButton.SetBitmaps(IDB_MEAS_STOP,RGB(0,0,0));
							Msg.LoadString ( IDS_STOPCONTINUOUS );
							( (CMainView*) pView ) -> m_grayScaleButton.SetTooltipText(Msg);
						}
					}
				}
			}
			bOk = TRUE;
		}
		else
		{
			// Background thread didn't start
			pDoc->m_pSensor->Release ();
			if ( g_bGDIGeneratorRunning )
			{
				pDoc->GetGenerator()->Release(-99);

				if ( g_bGeneratorUsesScreenBlanking )
				{
					pDoc->GetGenerator()->m_doScreenBlanking = TRUE;
					g_bGeneratorUsesScreenBlanking = FALSE;
				}

				g_bGDIGeneratorRunning = FALSE;
			}
			DeleteCriticalSection (& g_CritSec );

			g_pDataDocRunningThread = NULL;
		}
	}

	return bOk;
}

void StopBackgroundMeasures ()
{
	if ( g_hThread != NULL )
	{
		CString		Msg;
		CWaitCursor	wait;

		// Send thread termination request
		g_bTerminateThread = TRUE;

		// Wait for thread ending
		WaitForSingleObject ((HANDLE)(*g_hThread), INFINITE );
		
		// Clean remaining measures
		POSITION pos = g_MeasuredColorList.GetHeadPosition ();
		while ( pos )
		{
			CColor * pMeasurement = ( CColor * ) g_MeasuredColorList.GetNext ( pos );
			delete pMeasurement;
		}
		g_MeasuredColorList.RemoveAll ();

		// Delete thread object
		g_hThread = NULL;
		g_bTerminateThread = FALSE;
	}

	if ( g_pDataDocRunningThread )
	{
		// Check if view still exists.
				
		g_pDataDocRunningThread->GetMeasure()->m_binMeasure = FALSE;

		if ( GetConfig()->m_bContinuousMeasures )
		{
			CString		Msg;
			CView *		pView;
			POSITION	pos;
			
			Msg.LoadString ( IDS_RUNCONTINUOUS );

			pos = g_pDataDocRunningThread -> GetFirstViewPosition ();
			while ( pos )
			{
				pView = g_pDataDocRunningThread -> GetNextView ( pos );
				if ( IsWindow ( pView -> m_hWnd ) && pView -> IsKindOf ( RUNTIME_CLASS ( CMainView ) ) )
				{
					// Reset button image to the green arrow only when in free measures mode
					if ( ( (CMainView*) pView ) -> m_displayMode == 2 )
					{
						( (CMainView*) pView ) -> m_grayScaleButton.SetBitmaps(IDB_MEAS_CONT,RGB(0,0,0));
						( (CMainView*) pView ) -> m_grayScaleButton.SetTooltipText(Msg);
					}
				}
			}
		}
		
		if ( g_bGDIGeneratorRunning )
		{
			g_pDataDocRunningThread->GetGenerator()->Release(-99);

			if ( g_bGeneratorUsesScreenBlanking )
			{
				g_pDataDocRunningThread->GetGenerator()->m_doScreenBlanking = TRUE;
				g_bGeneratorUsesScreenBlanking = FALSE;
			}

			g_bGDIGeneratorRunning = FALSE;
		}

		g_pDataDocRunningThread = NULL;
	}
}

/////////////////////////////////////////////////////////////////////////////
// CDataSetDoc

IMPLEMENT_DYNCREATE(CDataSetDoc, CDocument)

BEGIN_MESSAGE_MAP(CDataSetDoc, CDocument)
	//{{AFX_MSG_MAP(CDataSetDoc)
	ON_COMMAND(IDM_CONFIGURE_SENSOR, OnConfigureSensor)
	ON_COMMAND(IDM_CONFIGURE_GENERATOR, OnConfigureGenerator)
	ON_COMMAND(IDM_CHANGE_GENERATOR, OnChangeGenerator)
	ON_COMMAND(IDM_CHANGE_SENSOR, OnChangeSensor)
	ON_COMMAND(IDM_EXPORT_XLS, OnExportXls)
	ON_COMMAND(IDM_EXPORT_CSV, OnExportCsv)
	ON_COMMAND(IDM_EXPORT_PDF, OnExportPdf)
	ON_COMMAND(IDM_EXPORT_TI3, OnExportTi3)
	ON_UPDATE_COMMAND_UI(IDM_EXPORT_XLS, OnUpdateExportXls)
	ON_COMMAND(IDM_CALIBRATION_SIM, OnCalibrationSim)
	ON_COMMAND(IDM_CALIBRATION_MANUAL, OnCalibrationManual)
	ON_COMMAND(IDM_CALIBRATION_EXISTING, OnCalibrationExisting)
	ON_COMMAND(IDM_CALIBRATION_SPECTRAL, OnCalibrationSpectralSample)
	ON_COMMAND(IDM_SIM_GRAYSCALE, OnSimGrayscale)
	ON_COMMAND(IDM_SIM_PRIMARIES, OnSimPrimaries)
	ON_COMMAND(IDM_SIM_SECONDARIES, OnSimSecondaries)
	ON_COMMAND(IDM_SIM_GRAYSCALE_AND_COLORS, OnSimGrayscaleAndColors)
	ON_COMMAND(IDM_PATTERN_ANIM_BLACK, OnPatternAnimBlack)
	ON_COMMAND(IDM_PATTERN_ANIM_WHITE, OnPatternAnimWhite)
	ON_COMMAND(IDM_PATTERN_GRADIENT, OnPatternGradient)
	ON_COMMAND(IDM_PATTERN_GRADIENT2, OnPatternGradient2)
	ON_COMMAND(IDM_PATTERN_RG, OnPatternRG)
	ON_COMMAND(IDM_PATTERN_RB, OnPatternRB)
	ON_COMMAND(IDM_PATTERN_GB, OnPatternGB)
	ON_COMMAND(IDM_PATTERN_RGd, OnPatternRGd)
	ON_COMMAND(IDM_PATTERN_RBd, OnPatternRBd)
	ON_COMMAND(IDM_PATTERN_GBd, OnPatternGBd)
	ON_COMMAND(IDM_PATTERN_BN, OnPatternBN)
	ON_COMMAND(IDM_PATTERN_LRAMP, OnPatternLramp)
	ON_COMMAND(IDM_PATTERN_GRANGER, OnPatternGranger)
	ON_COMMAND(IDM_PATTERN_80, OnPattern80)
	ON_COMMAND(IDM_PATTERN_TV, OnPatternTV)
	ON_COMMAND(IDM_PATTERN_TV2, OnPatternTV2)
	ON_COMMAND(IDM_PATTERN_SPECTRUM, OnPatternSpectrum)
	ON_COMMAND(IDM_PATTERN_SRAMP, OnPatternSramp)
	ON_COMMAND(IDM_PATTERN_VSMPTE, OnPatternVSMPTE)
	ON_COMMAND(IDM_PATTERN_ERAMP, OnPatternEramp)
	ON_COMMAND(IDM_PATTERN_TC0, OnPatternTC0)
	ON_COMMAND(IDM_PATTERN_TC1, OnPatternTC1)
	ON_COMMAND(IDM_PATTERN_TC2, OnPatternTC2)
	ON_COMMAND(IDM_PATTERN_TC3, OnPatternTC3)
	ON_COMMAND(IDM_PATTERN_TC4, OnPatternTC4)
	ON_COMMAND(IDM_PATTERN_DR0, OnPatternDR0)
	ON_COMMAND(IDM_PATTERN_DR1, OnPatternDR1)
	ON_COMMAND(IDM_PATTERN_DR2, OnPatternDR2)
	ON_COMMAND(IDM_PATTERN_TC5, OnPatternTC5)
	ON_COMMAND(IDM_PATTERN_ALIGN, OnPatternAlign)
	ON_COMMAND(IDM_PATTERN_NB, OnPatternNB)
	ON_COMMAND(IDM_PATTERN_ALIGN2, OnPatternAlign2)
	ON_COMMAND(ID_USERDEFINED_USER1, OnPatternUser1)
	ON_COMMAND(ID_USERDEFINED_USER2, OnPatternUser2)
	ON_COMMAND(ID_USERDEFINED_USER3, OnPatternUser3)
	ON_COMMAND(ID_USERDEFINED_USER4, OnPatternUser4)
	ON_COMMAND(ID_USERDEFINED_USER5, OnPatternUser5)
	ON_COMMAND(ID_USERDEFINED_USER6, OnPatternUser6)
	ON_COMMAND(IDM_PATTERN_SHARP, OnPatternSharp)
	ON_COMMAND(IDM_PATTERN_CLIPH, OnPatternClipH)
	ON_COMMAND(IDM_PATTERN_CLIPL, OnPatternClipL)
	ON_COMMAND(IDM_PATTERN_TESTIMG, OnPatternTestimg)
	ON_COMMAND(ID_FOCUSRESOLUTION_ISO12233, OnPatternISO12233)
	ON_COMMAND(ID_FOCUSRESOLUTION_BBCHDTESTCARD, OnPatternBBCHD)
	ON_COMMAND(ID_FOCUSRESOLUTION_PHILLIPSPM5644, OnPatternPM5644)
	ON_COMMAND(ID_FOCUSRESOLUTION_ZONEPLATE, OnPatternZONE)
	ON_COMMAND(ID_CROSSGRADIENTS_FULLSET, OnPatternCROSSl)
	ON_COMMAND(ID_CROSSGRADIENTS_FULLSET33090, OnPatternCROSSd)
	ON_COMMAND(IDM_SINGLE_MEASUREMENT, OnSingleMeasurement)
	ON_COMMAND(IDM_CONTINUOUS_MEASUREMENT, OnContinuousMeasurement)
	ON_COMMAND(IDM_MEASURE_GRAYSCALE, OnMeasureGrayscale)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_GRAYSCALE, OnUpdateMeasureGrayscale)
	ON_COMMAND(IDM_MEASURE_PRIMARIES, OnMeasurePrimaries)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_PRIMARIES, OnUpdateMeasurePrimaries)
	ON_COMMAND(IDM_MEASURE_SECONDARIES, OnMeasureSecondaries)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SECONDARIES, OnUpdateMeasureSecondaries)
	ON_UPDATE_COMMAND_UI(IDM_CONTINUOUS_MEASUREMENT, OnUpdateContinuousMeasurement)
	ON_COMMAND(IDM_MEASURE_DEFINESCALE, OnMeasureDefinescale)
	ON_COMMAND(IDM_MEASURE_OPEN_PATCHLIST, OnMeasureOpenPatchList)
	ON_COMMAND(IDM_MEASURE_NEARBLACK, OnMeasureNearblack)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_NEARBLACK, OnUpdateMeasureNearblack)
	ON_COMMAND(IDM_MEASURE_NEARWHITE, OnMeasureNearwhite)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_NEARWHITE, OnUpdateMeasureNearwhite)
	ON_COMMAND(IDM_MEASURE_SAT_RED, OnMeasureSatRed)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_RED, OnUpdateMeasureSatRed)
	ON_COMMAND(IDM_MEASURE_SAT_GREEN, OnMeasureSatGreen)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_GREEN, OnUpdateMeasureSatGreen)
	ON_COMMAND(IDM_MEASURE_SAT_BLUE, OnMeasureSatBlue)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_BLUE, OnUpdateMeasureSatBlue)
	ON_COMMAND(IDM_MEASURE_SAT_YELLOW, OnMeasureSatYellow)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_YELLOW, OnUpdateMeasureSatYellow)
	ON_COMMAND(IDM_MEASURE_SAT_CYAN, OnMeasureSatCyan)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_CYAN, OnUpdateMeasureSatCyan)
	ON_COMMAND(IDM_MEASURE_SAT_MAGENTA, OnMeasureSatMagenta)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_MAGENTA, OnUpdateMeasureSatMagenta)
	ON_COMMAND(IDM_MEASURE_SAT_CC24, OnMeasureSatCC24)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_CC24, OnUpdateMeasureSatCC24)
	ON_COMMAND(IDM_MEASURE_CONTRAST, OnMeasureContrast)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_CONTRAST, OnUpdateMeasureContrast)
	ON_COMMAND(IDM_MEASURE_SAT_ALL, OnMeasureSatAll)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_ALL, OnUpdateMeasureSatAll)
	ON_COMMAND(IDM_MEASURE_SAT_ALL_LEVELS, OnMeasureSatAllLevels)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_ALL_LEVELS, OnUpdateMeasureSatAllLevels)
	ON_COMMAND(IDM_MEASURE_GRAYSCALE_COLORS, OnMeasureGrayscaleColors)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_GRAYSCALE_COLORS, OnUpdateMeasureGrayscaleColors)
	ON_COMMAND(ID_MEASURES_FULLTILTBOOGIE, OnMeasureFullTiltBoogie)
	ON_UPDATE_COMMAND_UI(ID_MEASURES_FULLTILTBOOGIE, OnUpdateMeasureFullTiltBoogie)
	ON_COMMAND(IDM_SIM_NEARBLACK, OnSimNearblack)
	ON_COMMAND(IDM_SIM_NEARWHITE, OnSimNearwhite)
	ON_COMMAND(IDM_SIM_SAT_RED, OnSimSatRed)
	ON_COMMAND(IDM_SIM_SAT_GREEN, OnSimSatGreen)
	ON_COMMAND(IDM_SIM_SAT_BLUE, OnSimSatBlue)
	ON_COMMAND(IDM_SIM_SAT_YELLOW, OnSimSatYellow)
	ON_COMMAND(IDM_SIM_SAT_CYAN, OnSimSatCyan)
	ON_COMMAND(IDM_SIM_SAT_MAGENTA, OnSimSatMagenta)
	ON_COMMAND(IDM_SIM_SINGLEMEASURE, OnSimSingleMeasurement)
	ON_COMMAND(IDM_MEASURE_SAT_PRIMARIES, OnMeasureSatPrimaries)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_PRIMARIES, OnUpdateMeasureSatPrimaries)
	ON_COMMAND(IDM_MEASURE_SAT_PRIMARIES_SECONDARIES, OnMeasureSatPrimariesSecondaries)
	ON_UPDATE_COMMAND_UI(IDM_MEASURE_SAT_PRIMARIES_SECONDARIES, OnUpdateMeasureSatPrimariesSecondaries)
	ON_COMMAND(IDM_SAVE_CALIBRATION_FILE, OnSaveCalibrationFile)
	ON_COMMAND(IDM_MANUALLY_EDIT_SENSOR, OnConfigureSensor ) 
	ON_COMMAND(IDM_LOAD_CALIBRATION_FILE, OnLoadCalibrationFile ) 
	ON_UPDATE_COMMAND_UI(IDM_SAVE_CALIBRATION_FILE, OnUpdateSaveCalibrationFile)
	ON_UPDATE_COMMAND_UI(IDM_LOAD_CALIBRATION_FILE, OnUpdateLoadCalibrationFile)
	ON_UPDATE_COMMAND_UI(IDM_MANUALLY_EDIT_SENSOR, OnUpdateLoadCalibrationFile)
	ON_UPDATE_COMMAND_UI(IDM_CALIBRATION_MANUAL, OnUpdateLoadCalibrationFile)
	ON_UPDATE_COMMAND_UI(IDM_CALIBRATION_EXISTING, OnUpdateCalibrationExisting)
	ON_UPDATE_COMMAND_UI(IDM_CALIBRATION_SIM, OnUpdateLoadCalibrationFile)
	ON_UPDATE_COMMAND_UI(IDM_CALIBRATION_SPECTRAL, OnUpdateLoadCalibrationFile)
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()

/////////////////////////////////////////////////////////////////////////////
// CDataSetDoc construction/destruction

CDataSetDoc::CDataSetDoc()
{
	m_pSensor = NULL;
	m_pGenerator = NULL;
	m_SelectedColor = noDataColor;
	m_LastColor = noDataColor;
	m_pWndPos = NULL;
	m_pFramePosInfo = NULL;
	m_nPat = 0;
}

CDataSetDoc::~CDataSetDoc()
{
	if ( m_pWndPos )
		delete m_pWndPos;
	m_pWndPos = NULL;
}

void CDataSetDoc::UpdateFrameCounts()
{
	// This function is globally identical to CDocument one, except it does not take into account CSubFrame
	
	// walk all frames of views (mark and sweep approach)
	POSITION pos = GetFirstViewPosition();
	while (pos != NULL)
	{
		CView* pView = GetNextView(pos);
		ASSERT_VALID(pView);
		ASSERT(::IsWindow(pView->m_hWnd));
		if (pView->IsWindowVisible())   // Do not count invisible windows.
		{
			CFrameWnd* pFrame = pView->GetParentFrame();
			if (pFrame != NULL)
				pFrame->m_nWindow = -1;     // unknown
		}
	}

	// now do it again counting the unique ones
	int nFrames = 0;
	pos = GetFirstViewPosition();
	while (pos != NULL)
	{
		CView* pView = GetNextView(pos);
		ASSERT_VALID(pView);
		ASSERT(::IsWindow(pView->m_hWnd));
		if (pView->IsWindowVisible())   // Do not count invisible windows.
		{
			CFrameWnd* pFrame = pView->GetParentFrame();
			
			// Ignore CSubFrames
			if ( pFrame -> IsKindOf ( RUNTIME_CLASS(CSubFrame) ) )
				pFrame = NULL;

			if (pFrame != NULL && pFrame->m_nWindow == -1)
			{
				ASSERT_VALID(pFrame);
				// not yet counted (give it a 1 based number)
				pFrame->m_nWindow = ++nFrames;
			}
		}
	}

	// lastly walk the frames and update titles (assume same order)
	// go through frames updating the appropriate one
	int iFrame = 1;
	pos = GetFirstViewPosition();
	while (pos != NULL)
	{
		CView* pView = GetNextView(pos);
		ASSERT_VALID(pView);
		ASSERT(::IsWindow(pView->m_hWnd));
		if (pView->IsWindowVisible())   // Do not count invisible windows.
		{
			CFrameWnd* pFrame = pView->GetParentFrame();

			// Ignore CSubFrames
			if ( pFrame -> IsKindOf ( RUNTIME_CLASS(CSubFrame) ) )
				pFrame = NULL;

			if (pFrame != NULL && pFrame->m_nWindow == iFrame)
			{
				ASSERT_VALID(pFrame);
				if (nFrames == 1)
					pFrame->m_nWindow = 0;      // the only one of its kind
				pFrame->OnUpdateFrameTitle(TRUE);
				iFrame++;
			}
		}
	}
	ASSERT(iFrame == nFrames + 1);
}

void CDataSetDoc::CreateSensor(int aID)
{
	if(m_pSensor != NULL)
		delete m_pSensor;

	m_pSensor = CreateSensorObject(aID);
}

// The one map from a sensor ID (the new-document wizard's list) to a sensor object.
// Also the wizard's: it creates the chosen sensor before Finish (NewDocWizard.cpp).
// No constructor here touches a device.
CSensor * CreateSensorObject(int aID)
{
	CString	Msg, Title;
	CSensor * pSensor = NULL;

	switch(aID)
	{
		case 0:
				pSensor=new CKiSensor();
				break;
		case 1:
				pSensor=new CSimulatedSensor();
				break;
#ifdef USE_NON_FREE_CODE
		case 2:
				pSensor=new CSpyderIISensor();
				break;
#endif
		case 3:
				pSensor=new CDTPSensor();
				break;
#ifdef USE_NON_FREE_CODE
		case 4:
				pSensor=new CEyeOneSensor();
				break;
		case 5:
				pSensor=new CMTCSSensor();
				break;
		case 6:
				pSensor=new CSpyder3Sensor();
				break;
#endif
		case 7:		// 7 and 8 must be matched here: default reads aID >= 7 as an Argyll meter pointer
				pSensor=new CCRISensor();
				break;
		case 8:
				pSensor=new CAdmesySensor();
				break;
		default:
            if(aID >= 7 || aID < 0)
            {
				pSensor=new CArgyllSensor((ArgyllMeterWrapper*)aID);
            }
            else
            {
				Msg.LoadString ( IDS_UNKNOWNSENSOR1 );
				Title.LoadString ( IDS_ERROR );
				GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
				pSensor=new CSimulatedSensor();
            }
	}
	return pSensor;
}

void CDataSetDoc::CreateGenerator(int aID)
{
	CString	Msg, Title;

	if(m_pGenerator != NULL)
		delete m_pGenerator;

	switch(aID)
	{
		case 0:
			m_pGenerator=new CGDIGenerator();
			break;
		case 1:
			m_pGenerator=new CKiGenerator();
			break;
		case 2:
			m_pGenerator=new CManualDVDGenerator();
			break;
		default:
			Msg.LoadString ( IDS_UNKNOWNGENERATOR1 );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			m_pGenerator=new CGDIGenerator();
	}
}

void CDataSetDoc::DuplicateSensor(CDataSetDoc* pDoc)
{
	CString     Msg, Title;
	CString     type = typeid(*(pDoc->m_pSensor)).name();

	if(m_pSensor != NULL)
		delete m_pSensor;

	if (type == typeid(CKiSensor).name())
		m_pSensor=new CKiSensor();
	else
		if (type == typeid(CSimulatedSensor).name())
			m_pSensor=new CSimulatedSensor();
		else
#ifdef USE_NON_FREE_CODE
			if (type == typeid(CSpyderIISensor).name())
				m_pSensor=new CSpyderIISensor();
			else
#endif
				if (type == typeid(CDTPSensor).name())
					m_pSensor=new CDTPSensor();
				else
#ifdef USE_NON_FREE_CODE
					if (type == typeid(CEyeOneSensor).name())
						m_pSensor=new CEyeOneSensor();
					else
						if (type == typeid(CMTCSSensor).name())
							m_pSensor=new CMTCSSensor();
						else
							if (type == typeid(CSpyder3Sensor).name())
								m_pSensor=new CSpyder3Sensor();
							else
#endif
							    if (type == typeid(CArgyllSensor).name())
								    m_pSensor=new CArgyllSensor();
							    else if (type == typeid(CCRISensor).name())
								    m_pSensor=new CCRISensor();
							    else if (type == typeid(CAdmesySensor).name())
								    m_pSensor=new CAdmesySensor();
							    else
							    {
								    Msg.LoadString ( IDS_UNKNOWNSENSOR1 );
								    Title.LoadString ( IDS_ERROR );
								    GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
								    m_pSensor=new CSimulatedSensor();
							    }

	m_pSensor->Copy(pDoc->m_pSensor);
}

void CDataSetDoc::DuplicateGenerator(CDataSetDoc* pDoc)
{
	CString	Msg, Title;
	CString	type = typeid((*pDoc->m_pGenerator)).name();

	if(m_pGenerator != NULL)
		delete m_pGenerator;

 	if (type == typeid(CGDIGenerator).name())
		m_pGenerator=new CGDIGenerator();
	else
		if (type == typeid(CKiGenerator).name())
			m_pGenerator=new CKiGenerator();
		else
			if (type == typeid(CManualDVDGenerator).name())
				m_pGenerator=new CManualDVDGenerator();
			else
			{
				Msg.LoadString ( IDS_UNKNOWNGENERATOR1 );
				Title.LoadString ( IDS_ERROR );
				GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
				m_pGenerator=new CGDIGenerator();
			}
	m_pGenerator->Copy(pDoc->m_pGenerator);
}

BOOL CDataSetDoc::OnNewDocument()
{
	if (!CDocument::OnNewDocument())
		return FALSE;

	if ( g_bNewDocUseDDEInfo )
	{
		if ( ! g_NewDocName.IsEmpty () )
			SetTitle ( (LPCSTR) g_NewDocName );

		CreateGenerator(g_NewDocGeneratorID);
		CreateSensor(g_NewDocSensorID);

		if(m_pSensor==NULL || m_pGenerator==NULL)
			return FALSE;	// Something went wrong during creation

		if ( g_ThcFileName.IsEmpty () )
			m_pSensor->SetSensorMatrix(g_NewDocSensorMatrix);
		else
			m_pSensor->LoadCalibrationFile(g_ThcFileName);
	}
	else
	{
		if (!g_bNewDocIsDuplication)		
		{
			CNewDocWizard propSheet;
	
			if (propSheet.DoModal() == ID_WIZFINISH)
			{
				CreateGenerator(propSheet.m_Page1.GetCurrentID());

				if ( propSheet.m_Page1.GetCurrentID() == 1)
				{
					//HCFR Generator. If no IR profile is selected, display property page
					if (((CKiGenerator*)m_pGenerator)->GetIRProfileName() == "")
						m_pGenerator->Configure();
				}

				if ( propSheet.CorrectionStepFinished() )
				{
					// The meter's corrections were chosen on the wizard's Correction
					// step: the wizard started the meter and applied the choice its In
					// force line stated, so the document takes that sensor as it is. No
					// sheet and no question follow.
					if ( m_pSensor != NULL )
						delete m_pSensor;
					m_pSensor = propSheet.TakeCandidate();
				}
				else
					CreateSensor(propSheet.m_Page2.GetCurrentID());
				if(m_pSensor==NULL || m_pGenerator==NULL)
					return FALSE;	// Something went wrong during creation

				if ( propSheet.CorrectionStepFinished() )
				{
					// Done on the Correction step (see above).
				}
				else if ( propSheet.m_Page2.GetCurrentID() < 2)
				{
					// HCFR sensor or simulated sensor,
					if(propSheet.m_Page2.m_sensorTrainingMode == 1)
					{
						m_pSensor->Configure();
					}
					else
						m_pSensor->LoadCalibrationFile(propSheet.m_Page2.m_trainingFileName);
				}
                else if(propSheet.m_Page2.GetCurrentID() > 6)
                {
                    // Same pairing as OnConfigureSensor: a Browse in the sheet
                    // commits a spectral apply immediately, so Cancel restores it.
                    m_pSensor->BeginConfigure();
                    if ( !m_pSensor->Configure() )
                        m_pSensor->CancelConfigure();
                    if(propSheet.m_Page2.m_sensorTrainingMode != 1)
                    {
                        // A matrix training file over a spectral correction - same
                        // question as the other calibration entry points. Declining
                        // keeps the spectral correction and skips the training file.
                        if ( ConfirmMatrixCalOverSpectral(m_pSensor, (LPCSTR)propSheet.m_Page2.m_trainingFileName)
                          && LoadCalibrationFileKeepingSpectral(m_pSensor, propSheet.m_Page2.m_trainingFileName) )
                            m_pSensor->SpectralSupersededByMatrixFit();	// the file is in; a refused one leaves both as they were
                    }
                }
				else
				{
					// Sensor not needing calibration
					if(propSheet.m_Page2.m_sensorTrainingMode != 1)
					{
#ifdef USE_NON_FREE_CODE
						if ( propSheet.m_Page2.GetCurrentID() == 4 ) 
						{
							// Eye one. When a calibration file is selected, cannot use Eye One Pro
							if ( ( (CEyeOneSensor*) m_pSensor ) -> m_CalibrationMode == 3 )
							{
								// If Eye One Pro is set, reset to Eye One Display in LCD mode before loading calibration file
								( (CEyeOneSensor*) m_pSensor ) -> m_CalibrationMode = 1;
							}
						}
#endif
						m_pSensor->LoadCalibrationFile(propSheet.m_Page2.m_trainingFileName);
					}
				}
			}
			else	// Default
			{
				return FALSE;
			}
		}
		else	//Document duplication
		{
			CDuplicateDocDlg Dlg;
			if( Dlg.DoModal() == IDOK )
			{
				DuplicateGenerator(g_DocToDuplicate);
				DuplicateSensor(g_DocToDuplicate);

				if (Dlg.m_DuplGrayLevelCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLGRAYLEVEL);
				if (Dlg.m_DuplNearBlackCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLNEARBLACK);
				if (Dlg.m_DuplNearWhiteCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLNEARWHITE);
				if (Dlg.m_DuplPrimariesSatCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLPRIMARIESSAT);
				if (Dlg.m_DuplSecondariesSatCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLSECONDARIESSAT);
				if (Dlg.m_DuplPrimariesColCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLPRIMARIESCOL);
				if (Dlg.m_DuplSecondariesColCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLSECONDARIESCOL);
				if (Dlg.m_DuplContrastCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLCONTRAST);
				if (Dlg.m_DuplInfoCheck)
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLINFO);
				// A captured display profile always carries over (it has no
				// dialog checkbox; a document duplicate should keep it).
				if (g_DocToDuplicate->m_measure.HasProfileMeasures())
					m_measure.Copy(&g_DocToDuplicate->m_measure,DUPLPROFILE);
			}
			else	// Default
			{
				return FALSE;
			}
		}
	}

	return TRUE;
}



/////////////////////////////////////////////////////////////////////////////
// CDataSetDoc serialization

void CDataSetDoc::Serialize(CArchive& ar)
{
	CString	Msg, Title;
	CDataSetWindowPositions * pWndPos;

	StopBackgroundMeasures ();

	if (ar.IsStoring())
	{
		// write the object header first so we can correctly recognise the object type "CMatrixC"
		long header1=0x4F4C4F43;	// header is "COLORHCF" in hexa
		long header2=0x46434852;
		int	 version = CURRENT_FILE_FORMAT_VERSION ;			// serialization version format number

		ar << header1;
		ar << header2;
		ar << version;

		// save Measure. A main view showing the black override holds the
		// document's own black (CMainView::InitGrid swaps it out): the file gets
		// that black, as unticking the override would leave it, and the open
		// document goes back to showing the override. Newest view first: a view
		// opened while another swapped captured the override value itself.
		CArray<CMainView*, CMainView*> swapViews;
		POSITION posView = GetFirstViewPosition();
		while (posView)
		{
			CView * v = GetNextView(posView);
			if (v && v->IsKindOf(RUNTIME_CLASS(CMainView)) && ((CMainView*)v)->HoldsSwappedBlack())
				swapViews.Add((CMainView*)v);
		}
		CColor shownGray0 = noDataColor, shownNearBlack0 = noDataColor, shownOnOffBlack = noDataColor;
		if (swapViews.GetSize() > 0)
		{
			shownGray0 = m_measure.GetGray(0);
			shownNearBlack0 = m_measure.GetNearBlack(0);
			shownOnOffBlack = m_measure.GetOnOffBlack();
			for (INT_PTR i = swapViews.GetSize() - 1; i >= 0; i--)
				swapViews[i]->PutBackSwappedBlack();
		}
		auto showOverrideAgain = [&]()
		{
			if (swapViews.GetSize() > 0)
			{
				m_measure.SetGray(0, shownGray0);
				m_measure.SetNearBlack(0, shownNearBlack0);
				m_measure.SetOnOffBlack(shownOnOffBlack);
			}
		};
		try
		{
			m_measure.Serialize(ar);
		}
		catch (...)
		{
			showOverrideAgain();
			throw;
		}
		showOverrideAgain();

		// save Sensor & Generator
		ar << m_pSensor;
		ar << m_pGenerator;

		// Save views positions
		pWndPos = new CDataSetWindowPositions ( this );
		pWndPos -> Serialize ( ar );
		delete pWndPos;

		// Version 5: extension trailer, the last thing in the file
		CExtensionWriter ext;
		ext.Write ( ar );
	}
	else
	{
		// read the object header first so we can correctly recognise the object type "CMatrixC"
		long header1;
		long header2;
		int	 version = 0;						// serialization version format number

		ar >> header1;
		ar >> header2;
		ar >> version;

		if( header1 != 0x4F4C4F43 || header2 != 0x46434852 )
		{
			// A meter correction file is a valid file opened in the wrong place: say what it
			// is and where it is loaded, instead of calling it invalid.
			CString	strOpened = ar.GetFile () ? ar.GetFile () -> GetFileName () : CString ();
			if ( strOpened.GetLength () > 4 && strOpened.Right ( 4 ).CompareNoCase ( ".thc" ) == 0 )
				Msg.LoadString ( IDS_THC_NOT_A_MEASUREMENT );
			else
				Msg.LoadString ( IDS_INVALIDFILEFORMAT );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return;
		}

		// A newer file is not an invalid one: say so
		if ( version > CURRENT_FILE_FORMAT_VERSION )
		{
			Msg.Format ( IDS_SCHEMA_NEWER, "document", version );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return;
		}

		// Version 4 was the unreleased Bodner document layout. Its nested
		// blocks would be refused one at a time, naming CColor or CSensor;
		// refuse the file here instead and say what it is. A measurement
		// document cannot be "regenerated" the way a correction file can, so
		// it gets its own wording: open it with the build that wrote it.
		if ( version == 4 )
		{
			Msg.Format ( IDS_SCHEMA_UNRELEASED_DOC, version );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return;
		}

		// Load Measure
		m_measure.Serialize(ar);

		// load Sensor & Generator

		CObject *pObj=ar.ReadObject(NULL);
		if(pObj->GetRuntimeClass()->IsDerivedFrom(RUNTIME_CLASS(CSensor)) )
        {
            m_pSensor=(CSensor *)pObj;
            if(!m_pSensor->isValid())
            {
                delete m_pSensor;
                m_pSensor = new CSimulatedSensor();
            }
        }
		else
		{
			Msg.LoadString ( IDS_UNKNOWNSENSOR2 );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return;
		}
			
		pObj=ar.ReadObject(NULL);
		if(pObj->GetRuntimeClass()->IsDerivedFrom(RUNTIME_CLASS(CGenerator)) )
			m_pGenerator=(CGenerator *)pObj;
		else
		{
			Msg.LoadString ( IDS_UNKNOWNGENERATOR2 );
			Title.LoadString ( IDS_ERROR );
			GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			return;
		}

		if ( version >= 3 )
		{
			m_pWndPos = new CDataSetWindowPositions;
			m_pWndPos -> Serialize ( ar );
		}

		// Version 5: extension trailer, the last thing in the file
		if ( version >= 5 )
		{
			CExtensionReader ext(ar);
			BYTE  tag;
			DWORD cb;
			while ( ext.Next(tag, cb) )
				ext.Skip();
			ext.Close();
		}
	}
}

// A nested block written by a newer HCFR - or by an unreleased development
// build - surfaces as a CNewerSchemaException. MFC's own handler would call
// it "incorrect schema", which reads as damage; say what it is, naming the
// document, and let every other failure go through MFC as before.
//
// A sensor or generator class this build does not have (one a newer HCFR
// added) surfaces from CArchive::ReadObject as badClass, not from one of our
// versioned blocks. That is a newer file too, but its versions are all ones
// this build reads, so the message names what is missing, not a version.
void CDataSetDoc::ReportSaveLoadException(LPCTSTR lpszPathName, CException* e, BOOL bSaving, UINT nIDPDefault)
{
	CString	strWhat;

	if ( e != NULL && e -> IsKindOf ( RUNTIME_CLASS ( CNewerSchemaException ) ) )
	{
		CNewerSchemaException *	pEx = (CNewerSchemaException *) e;
		if ( ! pEx -> m_feature.IsEmpty () )
			strWhat.Format ( IDS_SCHEMA_UNKNOWN_FEATURE, (LPCSTR) pEx -> m_feature );
		else
			strWhat.Format ( pEx -> m_unreleased ? IDS_SCHEMA_UNRELEASED : IDS_SCHEMA_NEWER, (LPCSTR) pEx -> m_block, pEx -> m_version );
	}
	else if ( e != NULL && ! bSaving && e -> IsKindOf ( RUNTIME_CLASS ( CArchiveException ) )
	       && ( (CArchiveException *) e ) -> m_cause == CArchiveException::badClass )
	{
		strWhat.Format ( IDS_SCHEMA_UNKNOWN_FEATURE, "sensor or generator type" );
	}

	if ( ! strWhat.IsEmpty () )
	{
		CString	strMsg;
		if ( lpszPathName != NULL )
			strMsg.Format ( "%s\n\n%s", lpszPathName, (LPCSTR) strWhat );
		else
			strMsg = strWhat;
		AfxMessageBox ( strMsg, MB_OK | MB_ICONEXCLAMATION );
		return;
	}

	CDocument::ReportSaveLoadException ( lpszPathName, e, bSaving, nIDPDefault );
}

/////////////////////////////////////////////////////////////////////////////
// CDataSetDoc diagnostics

#ifdef _DEBUG
void CDataSetDoc::AssertValid() const
{
	CDocument::AssertValid();
}

void CDataSetDoc::Dump(CDumpContext& dc) const
{
	CDocument::Dump(dc);
}
#endif //_DEBUG

/////////////////////////////////////////////////////////////////////////////
// CDataSetDoc commands

void CDataSetDoc::SetModifiedFlag( BOOL bModified )
{
	CDocument::SetModifiedFlag(bModified);

	if(bModified == FALSE)
	{
		if(m_pSensor)
			m_pSensor->SetModifiedFlag(FALSE);
		if(m_pGenerator)
			m_pGenerator->SetModifiedFlag(FALSE);
	}

	// Update title of document views to show that doc was modified (an * is displayed at the end)
	POSITION pos = GetFirstViewPosition();	
	while (pos != NULL)
	{
	  CView* pView = GetNextView(pos);
	  if( pView->GetParent() )
		((CFrameWnd *)(pView->GetParent()))->OnUpdateFrameTitle(TRUE);
	}   
}

BOOL CDataSetDoc::IsModified( )
{
	BOOL docIsModified=CDocument::IsModified();
	if(m_pGenerator)
		docIsModified = docIsModified || m_pGenerator->IsModified();
	if(m_pSensor)
		docIsModified = docIsModified || m_pSensor->IsModified();

	return docIsModified || GetConfig()->m_bSave || GetConfig()->m_bSave2;
}

void CDataSetDoc::OnCloseDocument() 
{
	StopBackgroundMeasures ();

// If reference measure document is closed, clear reference measure
	if (GetDataRef() == this) {	//Ki
		UpdateDataRef(FALSE, this);
		
		AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	}
	
	delete m_pSensor;
	delete m_pGenerator;

	m_pSensor=NULL;
	m_pGenerator=NULL;

	CDocument::OnCloseDocument();
}

BOOL CDataSetDoc::CanCloseFrame(CFrameWnd* pFrame) 
{
	if ( IsMeasureSweepActive() )
	{
		m_measure.AbortMeasure();
		return FALSE;
	}

	if ( this == g_pDataDocRunningThread )
		StopBackgroundMeasures ();

	return CDocument::CanCloseFrame(pFrame);
}


static volatile BOOL g_bAllLevelsSweepActive = FALSE;
BOOL IsAllLevelsSweepActive() { return g_bAllLevelsSweepActive; }

namespace {
struct MeasureButtonStopScope
{
	CDataSetDoc * m_pDoc;
	bool m_bAllLevels;
	// bAllLevels: the "All stim" button drives this sweep (CDataSetDoc::MeasureSatColorAllLevels),
	// so it -- not the per-hue Go button -- should show the red "click to stop" state.
	explicit MeasureButtonStopScope(CDataSetDoc * pDoc, bool bAllLevels = false) : m_pDoc(pDoc), m_bAllLevels(bAllLevels)
	{
		if (m_bAllLevels) g_bAllLevelsSweepActive = TRUE;
		Set(TRUE);
	}
	~MeasureButtonStopScope() { Set(FALSE); if (m_bAllLevels) g_bAllLevelsSweepActive = FALSE; }
	void Set(BOOL bStop)
	{
		if (!m_pDoc) return;
		POSITION pos = m_pDoc->GetFirstViewPosition();
		while (pos)
		{
			CView * v = m_pDoc->GetNextView(pos);
			if (v && v->IsKindOf(RUNTIME_CLASS(CMainView)))
			{
				if (m_bAllLevels)
					((CMainView*)v)->SetAllLevelsButtonStop(bStop);
				else
					((CMainView*)v)->SetMeasureButtonStop(bStop);
			}
		}
	}
};
}

void CDataSetDoc::MeasureGrayScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	// Views resync even when the sweep is cancelled or fails: a cancelled
	// sweep keeps the patches measured so far, and the CIE chart relies on
	// this update to leave its incremental realtime rendering mode.
	if(m_measure.MeasureGrayScale(m_pSensor,m_pGenerator, this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_GRAYSCALE);
}

void CDataSetDoc::MeasureGrayScaleAndColors() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureGrayScaleAndColors(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_GRAYSCALEANDCOLORS);
}

void CDataSetDoc::MeasureNearBlackScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureNearBlackScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_NEARBLACK);
}

void CDataSetDoc::MeasureNearWhiteScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureNearWhiteScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_NEARWHITE);
}

void CDataSetDoc::MeasureRedSatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureRedSatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_REDSAT);
}

void CDataSetDoc::MeasureGreenSatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureGreenSatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_GREENSAT);
}

void CDataSetDoc::MeasureBlueSatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureBlueSatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_BLUESAT);
}

void CDataSetDoc::MeasureYellowSatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureYellowSatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_YELLOWSAT);
}

void CDataSetDoc::MeasureCyanSatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureCyanSatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_CYANSAT);
}

void CDataSetDoc::MeasureMagentaSatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureMagentaSatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_MAGENTASAT);
}

void CDataSetDoc::MeasureCC24SatScale() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);
	SyncCCTargets ();

	if(m_measure.MeasureCC24SatScale(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_CC24SAT);
}

void CDataSetDoc::MeasureDisplayProfile(int cubeN, BOOL bGrayExtras, BOOL bDriftComp)
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureDisplayProfile(m_pSensor,m_pGenerator,this,cubeN,bGrayExtras,bDriftComp))
		SetModifiedFlag(m_measure.IsModified());
	// The capture also publishes the grayscale, on/off white/black, primaries,
	// secondaries and prime white (its reference prologue), which every other
	// view draws from -- and they all skip UPD_DISPLAYPROFILE. EVERYTHING first,
	// because it leaves the mode alone; UPD_DISPLAYPROFILE then refreshes the pane.
	UpdateAllViews(NULL, UPD_EVERYTHING);
	UpdateAllViews(NULL, UPD_DISPLAYPROFILE);
}

void CDataSetDoc::MeasureAllSaturationScales()
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);
	SyncCCTargets ();

	if(m_measure.MeasureAllSaturationScales(m_pSensor,m_pGenerator,FALSE,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_ALLSATURATIONS);
}

void CDataSetDoc::MeasurePrimarySaturationScales() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasurePrimarySecondarySaturationScales(m_pSensor,m_pGenerator,TRUE,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_ALLSATURATIONS);
}

void CDataSetDoc::MeasurePrimarySecondarySaturationScales() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasurePrimarySecondarySaturationScales(m_pSensor,m_pGenerator,FALSE,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_ALLSATURATIONS);
}

void CDataSetDoc::MeasurePrimaries() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasurePrimaries(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_PRIMARIES);
}

void CDataSetDoc::MeasureSecondaries() 
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureSecondaries(m_pSensor,m_pGenerator,this))
		SetModifiedFlag(m_measure.IsModified());
	UpdateAllViews(NULL, UPD_SECONDARIES);
}

void CDataSetDoc::MeasureContrast()
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	if(m_measure.MeasureContrast(m_pSensor,m_pGenerator))
	{
		SetModifiedFlag(m_measure.IsModified());
		UpdateAllViews(NULL, UPD_CONTRAST);
	}
}

void CDataSetDoc::AddMeasurement() 
{
	StopBackgroundMeasures ();
	SyncCCTargets ();	// a re-measured slot is stamped from the cache
    POSITION pos;
    CView* pView;
    pos = this -> GetFirstViewPosition ();
    pView = this -> GetNextView ( pos );
	int m_d, last_minCol;
	Settling=GetConfig()->m_isSettling;
	GetConfig()->m_isSettling = FALSE;
	m_d=((CMainView *)pView)->m_displayMode;
	last_minCol=((CMainView *)pView)->minCol;
	CGenerator::MeasureType MT = CGenerator::MT_UNKNOWN;							
	if ( m_d <= 1 || (m_d < 11 &&  m_d > 4) )
		MT = CGenerator::MT_ACTUAL;

	if(m_measure.AddMeasurement(m_pSensor,m_pGenerator, MT, m_d, last_minCol, m_d))
	{
		SetModifiedFlag(m_measure.IsModified());
		UpdateAllViews(NULL, UPD_FREEMEASUREAPPENDED);
	}
	GetConfig()->m_isSettling = Settling;
}


// One skipped-measurements notice shared by every recalibration path: Bodner skips
// every raw-less reading; a matrix path skips them when the sensor was on Bodner.
static void ShowBodnerSkipCount(int nSkipped)
{
	if ( nSkipped <= 0 )
		return;
	CString strSkipMsg;
	CString strSkipFmt, strSkipTitle;
	strSkipFmt.LoadString ( IDS_BODNER_SKIPPED_FMT );
	strSkipTitle.LoadString ( IDS_INFORMATION );
	strSkipMsg.Format ( strSkipFmt, nSkipped );
	GetColorApp()->InMeasureMessageBox( strSkipMsg, strSkipTitle, MB_OK | MB_ICONINFORMATION );
}

// Every single-matrix recalibration of the stored readings. A reading without a
// raw value takes the delta only while it embodies the sensor's current matrix -
// the sensor's RawlessReadingsState (Color.h) answers that for every entrance
// (Bodner, a matrix written without a walk: DDE SetSensorMatrix, Change Sensor), where the
// previous calibration method could only answer for the first. The walk's own
// result then updates that state, and its skips are reported.
static void RecalibrateSingleMatrix(CMeasure & measure, CSensor * pSensor, const Matrix & deltaMatrix, const Matrix & fullMatrix)
{
	int nSkipped = measure.ApplySensorAdjustmentMatrix( deltaMatrix, fullMatrix,
		pSensor->RawlessReadings().ComposeOntoRawless() );
	pSensor->RawlessReadings().SingleMatrixWalked( nSkipped );
	ShowBodnerSkipCount( nSkipped );
}

void CDataSetDoc::OnConfigureSensor() 
{
	if ( IsMeasureSweepActive() ) return;
	StopBackgroundMeasures ();
	// BeginConfigure first: an Argyll sensor runs the measurement-start Init there,
	// before its snapshot (#256), so the walk's baseline below is the effective matrix
	// that Init left - and the walk composes only what the user changes in the sheet.
	m_pSensor->BeginConfigure();
    m_pSensor->SetSensorMatrixMod( m_pSensor->GetEffectiveMatrix() );
	BOOL bConfigOk = m_pSensor->Configure();
	if ( !bConfigOk )
	{
		// Cancel really cancels. The Argyll spectral Browse commits immediately
		// (meter sample + matrices + modified flag), so restore the pre-sheet
		// state instead of letting the IsModified() block below recompute every
		// measurement from a correction the user just declined.
		m_pSensor->CancelConfigure();
	}
	// After a Cancel the correction state was restored bit-identically, so the
	// recompute below would be a no-op plus a spurious skip dialog - skip it.
	if( bConfigOk && m_pSensor->IsModified() )
	{
		// Recompute only when the CORRECTION actually changed in this sheet:
		// the modified flag also survives device-setting commits (and a prior
		// Cancel), and re-running the recompute then would re-show the Bodner
		// skip dialog on a sheet where nothing changed.
		if ( m_pSensor->CorrectionChangedSinceBeginConfigure() )
		{
        if ( m_pSensor->GetCalibrationMethod() == CALIB_BODNER_THREEMATRIX )
        {
            // A Bodner-corrected sensor holds its correction in the sub-gamut matrices, not
            // m_sensorToXYZMatrix (which is identity). Re-apply those. Otherwise the branch
            // below reads fullMatrix == identity and ApplySensorAdjustmentMatrix strips every
            // raw-carrying measurement back to raw - silently wiping the Bodner correction on
            // any Sensor -> Configure change.
            int nSkipped = m_measure.ApplySensorBodnerRecalibration( m_pSensor->GetBodnerRawMatrices(), m_pSensor->GetBodnerCalMatrices() );
            m_pSensor->SetSensorMatrixMod( Matrix::IdentityMatrix(3) );
            m_pSensor->RawlessReadings().BodnerInstalled();
            ShowBodnerSkipCount ( nSkipped );
        }
        else
        {
            // Raw-carrying measurements recompute directly from the new full matrix
            // (a spectral apply makes it the spectral correction);
            // legacy measurements (no stored raw value) still need the delta relative
            // to the previously configured matrix (saved into SensorMatrixMod above).
            Matrix fullMatrix = m_pSensor->GetEffectiveMatrix();
            Matrix deltaMatrix = fullMatrix * m_pSensor->GetSensorMatrixMod().GetInverse();
            // Clearing a spectral method lands here too (fullMatrix identity): from a matrix
            // sensor the raw-less readings take inverse(old matrix) and embody the
            // identity the sensor now has; from Bodner they were already stranded and
            // are skipped again.
            RecalibrateSingleMatrix( m_measure, m_pSensor, deltaMatrix, fullMatrix );
            m_pSensor->SetSensorMatrixMod( Matrix::IdentityMatrix(3) );
        }
		}
		SetModifiedFlag(TRUE);
		UpdateAllViews ( NULL, UPD_EVERYTHING );
		AfxGetMainWnd () -> SendMessageToDescendants ( WM_COMMAND, IDM_REFRESH_REFERENCE );

	}
}

void CDataSetDoc::OnConfigureGenerator() 
{
	if ( IsMeasureSweepActive() ) return;
	StopBackgroundMeasures ();

	m_pGenerator->Configure();
	if( m_pGenerator->IsModified() )
	{
		SetModifiedFlag(TRUE);
		// Generator settings (e.g. 10-bit levels) affect grid targets in EVERY
		// open document, not just this one - update them all.
		CDocEnumerator docEnumerator;
		CDocument* pDoc;
		// UPD_EVERYTHING (not UPD_GENERATORCONFIG): the chart views explicitly
		// ignore UPD_GENERATORCONFIG, but their reference curves depend on the
		// 10-bit-levels flag; ApplySettings uses the same hint for this reason.
		while ((pDoc=docEnumerator.Next())!=NULL)
			pDoc->UpdateAllViews(NULL, UPD_EVERYTHING);
	}
}


BOOL CDataSetDoc::OnOpenDocument(LPCTSTR lpszPathName) 
{
	if (!CDocument::OnOpenDocument(lpszPathName))
		return FALSE;
	
	if(m_pSensor != NULL  && m_pGenerator != NULL )	
	{
		CString string = (CString)lpszPathName;
		CString string2,name;
		int	lastpos,pos = 0;
		int filenamepos = 0;
		int extensionpos = 0;

		if (! string.IsEmpty())
		{
			while (pos != -1)
			{
				lastpos = pos ;
				pos = string.Find('\\', lastpos + 1);
			}
			string2 = string.Right(string.GetLength()-lastpos-1);

			pos = 0 ;
			while (pos != -1)
			{
				lastpos = pos;
				pos = string2.Find('.', lastpos + 1);
			}
			name = string2.Left(lastpos);
			SetTitle(name);
		}
		return TRUE;
	}
	else
		return FALSE;
}

void CDataSetDoc::OnChangeGenerator() 
{
	if ( IsMeasureSweepActive() ) return;
	StopBackgroundMeasures ();

	CPropertySheetWithHelp propSheet;
	CGeneratorSelectionPropPage page;
	propSheet.AddPage(&page);
	propSheet.m_psh.dwFlags |= PSH_NOAPPLYNOW;
	
	CString	Title;
	Title.LoadString ( IDM_CHANGE_GENERATOR );
	propSheet.SetTitle ( Title );

	page.m_generatorChoice=(int)GetConfig()->GetGeneratorType(m_pGenerator->GetName()); // default selection is current generator
	if( propSheet.DoModal() == IDOK )
	{
		CreateGenerator(page.GetCurrentID());
		UpdateAllViews(NULL, UPD_GENERATORCONFIG);	// To update generator name displayed
	}
}

void CDataSetDoc::OnChangeSensor() 
{
	if ( IsMeasureSweepActive() ) return;
	CString		Msg, Title;

	StopBackgroundMeasures ();

	Msg.LoadString ( IDS_CONFIRMSENSORCHANGE );
	Title.LoadString ( IDS_SENSOR );
	if(GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONQUESTION | MB_YESNO) != IDYES)
		return;

	CPropertySheetWithHelp propSheet;
	CSensorSelectionPropPage page;
	propSheet.AddPage(&page);
	propSheet.m_psh.dwFlags |= PSH_NOAPPLYNOW;

	Title.LoadString ( IDM_CHANGE_SENSOR );
	propSheet.SetTitle ( Title );

	page.m_sensorChoice=m_pSensor->GetName(); 	// default selection is current sensor
	if( propSheet.DoModal() == IDOK )
	{
		CreateSensor(page.GetCurrentID());
		if(m_pSensor==NULL)
			return;	// Something went wrong during creation
		// The stored readings were corrected by the OLD sensor and nothing walks
		// them onto the new one's matrix, so the fresh sensor's "they embody my
		// matrix" default is false: its raw-less readings are stranded
		// (RawlessReadingsState, Color.h). A later walk that finds none to skip
		// re-arms it.
		m_pSensor->RawlessReadings().MatrixSetWithoutWalk();

		if(page.m_sensorTrainingMode != 1)
			m_pSensor->LoadCalibrationFile(page.m_trainingFileName);

		UpdateAllViews(NULL, UPD_SENSORCONFIG);	// To update sensor name displayed
		SetModifiedFlag(TRUE);
	}
}

void CDataSetDoc::OnUpdateExportXls(CCmdUI* pCmdUI) 
{
	static bool isEnabled=IsExcelDriverInsalled();
	pCmdUI->Enable(isEnabled);
}

// When the calibration method selected in Options no longer matches the one that
// was actually applied to this document's measurements (i.e. the method was
// switched in the dropdown but not recomputed via Create using Existing Reference
// Measures), catch it here rather than silently exporting stale values. Returns
// FALSE only when the user cancels; silent when nothing is stale.
bool CDataSetDoc::ConfirmCalibrationMethodInSync()
{
	if ( m_pSensor == NULL )
		return true;

	// The Options page chooses a FIT method. A spectral method is chosen by
	// loading a sample and is never stale relative to that choice.
	if ( m_pSensor->UsesSpectralMethod() )
		return true;

	int selected = GetConfig()->m_calibrationMethod;
	int applied  = m_pSensor->GetCalibrationMethod();
	if ( selected == applied )
		return true;

	// Only a genuinely-applied correction can be stale.
	if ( !m_pSensor->IsCorrectionActive() )
		return true;

	// Warn-only: export must stay read-only. Recomputing (and the spectral-
	// clear guard it can trigger) belongs to the calibration commands - a
	// Yes here used to rewrite an archived document's measurements as a
	// side effect of printing it.
	CString msg, title;
	msg.LoadString ( IDS_CALIB_METHOD_OUT_OF_SYNC );
	title.LoadString ( IDS_CALIB_METHOD_TITLE );
	int r = GetColorApp()->InMeasureMessageBox( msg, title,
		MB_OKCANCEL | MB_ICONINFORMATION );
	return ( r == IDOK );
}

void CDataSetDoc::OnExportXls()
{
	StopBackgroundMeasures ();
	if ( !ConfirmCalibrationMethodInSync() ) return;

	CExport exportVar(this,CExport::XLS);
	exportVar.Save();
}

void CDataSetDoc::OnExportPdf()
{
	StopBackgroundMeasures ();
	if ( !ConfirmCalibrationMethodInSync() ) return;

	CExport exportVar(this,CExport::PDF);
	exportVar.Save();
}

void CDataSetDoc::OnExportCsv()
{
	StopBackgroundMeasures ();
	if ( !ConfirmCalibrationMethodInSync() ) return;

	CExport exportVar(this,CExport::CSV);
	exportVar.Save();
}

// CGATS .ti3 of the display profile and the patch lists (CExport::SaveTi3).
void CDataSetDoc::OnExportTi3()
{
	StopBackgroundMeasures ();
	if ( !ConfirmCalibrationMethodInSync() ) return;

	CExport exportVar(this,CExport::TI3);
	exportVar.Save();
}

BOOL CDataSetDoc::OnSaveDocument(LPCTSTR lpszPathName) 
{
	// TODO: Add your specialized code here and/or call the base class
	BOOL	return_value = CDocument::OnSaveDocument(lpszPathName);


	if (return_value)
	{
		CString string = (CString)lpszPathName;
		CString string2,name;
		int	lastpos,pos = 0;
		int filenamepos = 0;
		int extensionpos = 0;

		if (! string.IsEmpty())
		{
			while (pos != -1)
			{
				lastpos = pos ;
				pos = string.Find('\\', lastpos + 1);
			}
			string2 = string.Right(string.GetLength()-lastpos-1);

			pos = 0 ;
			while (pos != -1)
			{
				lastpos = pos;
				pos = string2.Find('.', lastpos + 1);
			}
			name = string2.Left(lastpos);
			SetTitle(name);
		}
	}
	return return_value;
}

void CDataSetDoc::OnCalibrationSim() 
{
	CString	Msg, strMsg, Title;
	CDataSetDoc *pDataRef = GetDataRef();

	if ( pDataRef == NULL )
	{
		// No data ref.
		Msg.LoadString ( IDS_SIM_CAL_ERROR1 );
		Title.LoadString ( IDS_ERROR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
		return;
	}

	if ( pDataRef == this )
	{
		// Ref document cannot be current document
		Msg.LoadString ( IDS_SIM_CAL_ERROR3 );
		Title.LoadString ( IDS_ERROR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
		return;
	}

	// Before anything is measured: see RefuseMatrixCalOverDriverSpectral.
	if ( RefuseMatrixCalOverDriverSpectral(m_pSensor) )
		return;

	Msg.LoadString ( IDS_RUN_SIM_CALIBRATION );
	if ( IDYES == GetColorApp()->InMeasureMessageBox( Msg, "On measure", MB_YESNO | MB_ICONQUESTION ) )
	{
		// Use special simultaneous mode
		PerformSimultaneousMeasures ( -5 );
        ComputeAdjustmentMatrix();
		// Save file
		strMsg.LoadString ( IDS_SAVECALDATA );
		Title.LoadString ( IDS_CALIBRATION );
		if(GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONQUESTION | MB_YESNO) == IDYES)
			m_pSensor->SaveCalibrationFile();
	}
}

void CDataSetDoc::OnCalibrationExisting() 
{
	CString	Msg, Title;
	CDataSetDoc *pDataRef = GetDataRef();

	if ( pDataRef == NULL )
	{
		// No data ref.
		Msg.LoadString ( IDS_SIM_CAL_ERROR1 );
		Title.LoadString ( IDS_ERROR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
		return;
	}

	if ( pDataRef == this )
	{
		// Ref document cannot be current document
		Msg.LoadString ( IDS_SIM_CAL_ERROR3 );
		Title.LoadString ( IDS_ERROR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
		return;
	}

	bool Red = (this->GetMeasure()->GetRedPrimary().isValid() && pDataRef->GetMeasure()->GetRedPrimary().isValid()) ;

	if (!Red)
    {
        //No measurements
		Msg.LoadString ( IDS_SIM_CAL_ERROR4 );
		Title.LoadString ( IDS_ERROR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
		return;
    }

	// Before the fit, and before the save question below (ComputeAdjustmentMatrix
	// refuses too, but its caller would still offer to save the calibration).
	if ( RefuseMatrixCalOverDriverSpectral(m_pSensor) )
		return;

    ComputeAdjustmentMatrix();
	// Save file
	Msg.LoadString ( IDS_SAVECALDATA );
	Title.LoadString ( IDS_CALIBRATION );
	if(GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONQUESTION | MB_YESNO) == IDYES)
		m_pSensor->SaveCalibrationFile();

}

// A matrix calibration over a spectral correction the driver applies itself (a
// meter whose calibration matrices are not exposed: record basis DRIVER_CORRECTED,
// MatrixCalibrationAllowed false) is refused, with the reason, before anything is
// measured or fitted. That meter's readings already carry the correction, so the
// matrix would be fitted on corrected readings and then - the record and the
// driver's sample cleared by SpectralSupersededByMatrixFit - applied to native
// ones. Clearing the correction first (the sensor page) or keeping it as the
// method are the two honest options; the message names both. True when refused.
// Called by every matrix calibration entry point: the manual fit (through
// ConfirmMatrixCalOverSpectral, and again after its sensor Init), the simultaneous
// and existing-reference fits (before measuring, and in ComputeAdjustmentMatrix),
// and the correction file loads (through ConfirmMatrixCalOverSpectral).
bool RefuseMatrixCalOverDriverSpectral(CSensor* pSensor)
{
	if ( pSensor == NULL || MatrixCalibrationAllowed(pSensor->GetSpectralRecord()) )
		return false;
	GetColorApp()->InMeasureMessageBox( _S(IDS_CALIB_SPECTRAL_IN_DRIVER), _S(IDS_ERROR), MB_OK | MB_ICONERROR );
	return true;
}

// Before a matrix calibration replaces a spectral correction. Returns false to
// abort the calibration; clears nothing. The fit sites call
// SpectralSupersededByMatrixFit once the new correction is installed, so a
// declined confirmation, a failed Init, an unreadable file or a singular fit
// changes nothing.
//   - A record the driver applies itself (basis DRIVER_CORRECTED) is refused
//     (RefuseMatrixCalOverDriverSpectral), whether or not it is the method in force.
//   - Otherwise only when the spectral correction is the method in force: raw is
//     native, the matrix is fitted on and applied to raw, and the spectral record
//     stays in the sensor, dormant. The user is told so (OK/Cancel).
//   - Except before loading a correction file with no fit-basis record
//     (fileToLoad, basis UNKNOWN): its matrix is composed on the spectral
//     correction (GetEffectiveMatrix, as HCFR 4.1 did), so the correction keeps
//     affecting the values shown, and the warning says that instead.
static bool PeekCalibrationFile(LPCSTR fileName, int& method, int& basis);
bool PeekCorrectionFile(LPCSTR fileName, int& method, int& basis, SpectralCorrectionRecord& rec);
static bool ConfirmMatrixCalOverSpectral(CSensor* pSensor, LPCSTR fileToLoad)
{
	if ( RefuseMatrixCalOverDriverSpectral(pSensor) )
		return false;
	if ( pSensor == NULL || !pSensor->HasSpectralCorrection() )
		return true;
	const SpectralCorrectionRecord & rec = pSensor->GetSpectralRecord();
	CString msg, title;
	title.LoadString ( IDS_SPECTRAL_ACTIVE_TITLE );
	if ( !pSensor->UsesSpectralMethod() )
		return true;
	int fileMethod = CALIB_HCFR_DEFAULT, fileBasis = FIT_BASIS_NATIVE;
	if ( fileToLoad != NULL && PeekCalibrationFile(fileToLoad, fileMethod, fileBasis)
	  && fileBasis == FIT_BASIS_UNKNOWN
	  && fileMethod != CALIB_BODNER_THREEMATRIX && fileMethod != CALIB_SPECTRAL_SAMPLE )
	{
		msg.LoadString ( IDS_SPECTRAL_COMPOSE_WARN );
	}
	else
	{
		CString fmt;
		fmt.LoadString ( IDS_SPECTRAL_SUPERSEDE_WARN );
		msg.Format ( fmt, rec.description.c_str() );
	}
	return GetColorApp()->InMeasureMessageBox( msg, title,
		MB_OKCANCEL | MB_ICONWARNING ) == IDOK;
}

// The method and fit basis a correction file will install, read into a temporary
// so the sensor is not touched (the sensor block leads the file, as in
// COneDeviceSensor::LoadCalibrationFile). False when it cannot be read: the load
// itself then refuses the file and changes nothing.
static bool PeekCalibrationFile(LPCSTR fileName, int& method, int& basis)
{
	SpectralCorrectionRecord	rec;
	return PeekCorrectionFile(fileName, method, basis, rec);
}

// The same, with the spectral correction record the file carries (none: not
// present). The meter correction page reads a file this way before it is chosen.
bool PeekCorrectionFile(LPCSTR fileName, int& method, int& basis, SpectralCorrectionRecord& rec)
{
	CSensor	peek;
	bool	bRead = false;
	TRY
	{
		CFile peekFile(fileName, CFile::modeRead);
		CArchive ar(&peekFile, CArchive::load);
		peek.CSensor::Serialize(ar);
		method = peek.GetCalibrationMethod();
		basis = peek.GetFitBasis();
		rec = peek.GetSpectralRecord();
		bRead = true;
	}
	CATCH_ALL ( e )
	{
		e->Delete();
	}
	END_CATCH_ALL
	return bRead;
}

// The basis of the readings a fit is made on. Raw is native, except on a meter
// whose matrices are not exposed: its driver applies the sample itself (the
// record's basis is DRIVER_CORRECTED), so the readings the fit used were
// driver-corrected. Stamped before SpectralSupersededByMatrixFit clears that record.
static int FitBasisOfReadings(CSensor* pSensor)
{
	const SpectralCorrectionRecord & rec = pSensor->GetSpectralRecord();
	return ( rec.IsPresent() && rec.basis == FIT_BASIS_DRIVER_CORRECTED )
		? FIT_BASIS_DRIVER_CORRECTED : FIT_BASIS_NATIVE;
}

// LoadCalibrationFile replaces the whole correction with the file's, the
// spectral record included. A file from before the record carries none: keep
// the sensor's own then, so SpectralSupersededByMatrixFit decides about it as
// after any fit (a native record stays dormant; a driver-applied one is cleared
// with its sample) instead of it vanishing while the meter still holds the
// sample. A file that carries a record brings its own - and then a previous
// driver-applied record (captured BEFORE the load, which replaces it) would leave
// its sample in the driver, re-applied by every Init under the file's matrix: when
// the file installs a matrix method, that sample is dropped here through the
// sensor's ClearSpectralCorrection (sample and path with it), and the file's
// record is kept unless it, too, relies on the driver applying a sample.
BOOL LoadCalibrationFileKeepingSpectral(CSensor* pSensor, CString & fileName)
{
	SpectralCorrectionRecord prev = pSensor->GetSpectralRecord();
	if ( !pSensor->LoadCalibrationFile(fileName) )
		return FALSE;
	if ( prev.IsPresent() && !pSensor->GetSpectralRecord().IsPresent() )
		pSensor->SetSpectralRecord(prev);
	else if ( prev.IsPresent() && prev.basis == FIT_BASIS_DRIVER_CORRECTED && !pSensor->UsesSpectralMethod() )
	{
		SpectralCorrectionRecord loaded = pSensor->GetSpectralRecord();
		pSensor->ClearSpectralCorrection();
		if ( loaded.IsPresent() && loaded.basis != FIT_BASIS_DRIVER_CORRECTED )
			pSensor->SetSpectralRecord(loaded);
	}
	return TRUE;
}

// Build Manually: the wait after each measured patch. The old wait read only the
// key messages of this thread and slept, so after a few seconds Windows marked
// HCFR "Not responding" on the red field, nothing on screen said what to do, and
// a click into the reference meter's own program took the keyboard focus away
// for good. This prompt names the patch, keeps every window painting, takes a
// click wherever the focus is, and still takes ENTER (Next) and ESCAPE (Cancel)
// typed into any HCFR window. It never covers the patch being read: see
// PlaceManualCalPrompt.
namespace {

const WORD MANUALCAL_TEXT_ID = 1000;	// the text control in the in-memory template

class CManualCalPromptDlg : public CDialog
{
public:
	CManualCalPromptDlg () : m_nResult ( 0 ) {}

	int		m_nResult;		// 0 while waiting, then IDOK (Next) or IDCANCEL (Cancel)
	CString	m_strTitle, m_strText, m_strNext, m_strCancel;

protected:
	virtual BOOL OnInitDialog ();
	// Modeless: answer, never EndDialog. The caller's loop sees m_nResult.
	virtual void OnOK () { m_nResult = IDOK; }
	virtual void OnCancel () { m_nResult = IDCANCEL; }
};

BOOL CManualCalPromptDlg::OnInitDialog ()
{
	CDialog::OnInitDialog ();

	SetWindowText ( m_strTitle );
	SetDlgItemText ( IDOK, m_strNext );
	SetDlgItemText ( IDCANCEL, m_strCancel );

	CWnd * pText = GetDlgItem ( MANUALCAL_TEXT_ID );
	pText -> SetWindowText ( m_strText );

	// Grow the text to fit (the translations differ in length), and the buttons
	// and the window with it.
	CRect rText;
	pText -> GetWindowRect ( & rText );
	ScreenToClient ( & rText );
	CRect rNeed ( 0, 0, rText.Width (), 0 );
	{
		CClientDC dc ( pText );
		CFont * pOldFont = dc.SelectObject ( GetFont () );
		dc.DrawText ( m_strText, & rNeed, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_LEFT );
		dc.SelectObject ( pOldFont );
	}
	int dy = rNeed.Height () - rText.Height ();
	if ( dy > 0 )
	{
		pText -> SetWindowPos ( NULL, 0, 0, rText.Width (), rNeed.Height (), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE );
		const int nButtons[2] = { IDOK, IDCANCEL };
		for ( int b = 0; b < 2; b ++ )
		{
			CRect r;
			GetDlgItem ( nButtons[b] ) -> GetWindowRect ( & r );
			ScreenToClient ( & r );
			GetDlgItem ( nButtons[b] ) -> SetWindowPos ( NULL, r.left, r.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE );
		}
		CRect rWnd;
		GetWindowRect ( & rWnd );
		SetWindowPos ( NULL, 0, 0, rWnd.Width (), rWnd.Height () + dy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE );
	}

	GotoDlgCtrl ( GetDlgItem ( IDOK ) );
	return FALSE;	// the focus is set
}

// One DLGITEMTEMPLATE with a system class, an empty title (set in OnInitDialog)
// and no creation data. Each item starts on a DWORD boundary.
void ManualCalTemplateItem ( std::vector<WORD> & t, DWORD style, short x, short y, short cx, short cy, WORD id, WORD atom )
{
	if ( t.size () % 2 )
		t.push_back ( 0 );
	t.push_back ( LOWORD ( style ) );
	t.push_back ( HIWORD ( style ) );
	t.push_back ( 0 );	// dwExtendedStyle
	t.push_back ( 0 );
	t.push_back ( (WORD) x );
	t.push_back ( (WORD) y );
	t.push_back ( (WORD) cx );
	t.push_back ( (WORD) cy );
	t.push_back ( id );
	t.push_back ( 0xFFFF );
	t.push_back ( atom );	// 0x0080 button, 0x0082 static
	t.push_back ( 0 );		// title
	t.push_back ( 0 );		// creation data
}

// The prompt as an in-memory template: one text and two buttons, in dialog units.
// No .rc dialog, so the five satellites carry only the strings.
void BuildManualCalTemplate ( std::vector<WORD> & t )
{
	const short cx = 190, margin = 7, textH = 40, btnW = 50, btnH = 14;
	const short btnY = margin + textH + margin;
	const short cy = btnY + btnH + margin;
	const DWORD style = DS_SETFONT | DS_MODALFRAME | DS_3DLOOK | WS_POPUP | WS_CAPTION | WS_SYSMENU;
	const wchar_t * face = L"MS Shell Dlg";

	t.push_back ( LOWORD ( style ) );
	t.push_back ( HIWORD ( style ) );
	t.push_back ( 0 );	// dwExtendedStyle
	t.push_back ( 0 );
	t.push_back ( 3 );	// cdit
	t.push_back ( 0 );	// x, y: placed by PlaceManualCalPrompt
	t.push_back ( 0 );
	t.push_back ( (WORD) cx );
	t.push_back ( (WORD) cy );
	t.push_back ( 0 );	// no menu
	t.push_back ( 0 );	// default class
	t.push_back ( 0 );	// title: set in OnInitDialog
	t.push_back ( 8 );	// point size (DS_SETFONT), as the .rc dialogs
	for ( const wchar_t * p = face; * p; p ++ )
		t.push_back ( (WORD) * p );
	t.push_back ( 0 );

	ManualCalTemplateItem ( t, WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
							margin, margin, cx - 2 * margin, textH, MANUALCAL_TEXT_ID, 0x0082 );
	ManualCalTemplateItem ( t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
							cx - margin - btnW - 4 - btnW, btnY, btnW, btnH, IDOK, 0x0080 );
	ManualCalTemplateItem ( t, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
							cx - margin - btnW, btnY, btnW, btnH, IDCANCEL, 0x0080 );
}

// The rectangle the pattern occupies on one of this computer's screens, and
// HCFR's own window showing it (NULL for madVR, whose window is madTPG's).
// FALSE when the pattern is not on a screen of ours (a remote generator), so
// the prompt can sit on HCFR's window as any other prompt does.
BOOL GetLocalPatternRect ( CGenerator * pGenerator, const MONITORINFO & mi, CRect & rPattern, CWnd * & pPatternOwner )
{
	pPatternOwner = NULL;

	if ( ! pGenerator -> IsKindOf ( RUNTIME_CLASS ( CGDIGenerator ) ) )
		return FALSE;	// a hardware or DVD generator: the patch is on the display under test

	CGDIGenerator * pGDI = (CGDIGenerator *) pGenerator;
	if ( pGDI -> m_nDisplayMode == DISPLAY_rPI || pGDI -> m_nDisplayMode == DISPLAY_ccast
		|| pGDI -> m_nDisplayMode == DISPLAY_DVDO || pGDI -> m_nDisplayMode == DISPLAY_MURIDEO
		|| pGDI -> m_nDisplayMode == DISPLAY_SIXG )
		return FALSE;	// PGenerator, Chromecast, DVDO, Murideo: another device's screen

	// GDI's "test color window" mode: the patch is that floating window.
	if ( pGDI -> m_nDisplayMode == DISPLAY_GDI_Hide )
	{
		CWnd & wndTest = ( (CMainFrame *) AfxGetMainWnd () ) -> m_wndTestColorWnd;
		if ( wndTest.GetSafeHwnd () && wndTest.IsWindowVisible () )
		{
			wndTest.GetWindowRect ( & rPattern );
			pPatternOwner = & wndTest;
			return TRUE;
		}
	}

	// GDI full screen on the main window's monitor registers its window
	// (CGDIGenerator::Init).
	CWnd * pPatternWnd = GetColorApp () -> m_pPatternWnd;
	if ( pPatternWnd && ::IsWindow ( pPatternWnd -> GetSafeHwnd () ) && pPatternWnd -> IsWindowVisible () )
	{
		pPatternWnd -> GetWindowRect ( & rPattern );
		pPatternOwner = pPatternWnd;
		return TRUE;
	}

	// GDI full screen on another monitor than the main window's: the prompt on the
	// main window cannot cover it.
	if ( pGDI -> m_nDisplayMode != DISPLAY_madVR && pGDI -> IsOnOtherMonitor () )
		return FALSE;

	// madVR (madTPG's window belongs to another process, on a monitor HCFR does
	// not know), or no visible pattern window: assume the pattern fills the main
	// window's monitor, so the prompt goes to one of its corners.
	rPattern = mi.rcMonitor;
	return TRUE;
}

// Where the prompt goes. Never over the patch the reference meter reads: with a
// pattern on our screens, centered on the main window only when that misses the
// pattern entirely (the pattern is on another monitor, or a small test color
// window elsewhere), else the first corner of the main window's monitor that
// misses the pattern, else the first corner that misses the pattern's center
// half (a full-screen pattern: patches are centered, and so is the meter).
// mi is the main window's monitor; bLocal and rPattern come from
// GetLocalPatternRect.
CPoint PlaceManualCalPrompt ( const MONITORINFO & mi, BOOL bLocal, const CRect & rPattern, const CSize & size )
{
	CRect rMain;
	AfxGetMainWnd () -> GetWindowRect ( & rMain );
	CRect rWork ( mi.rcWork );

	HDC hScreen = ::GetDC ( NULL );
	int margin = ::MulDiv ( 8, ::GetDeviceCaps ( hScreen, LOGPIXELSX ), 96 );
	::ReleaseDC ( NULL, hScreen );

	CRect rCandidates[5];
	CPoint ptCenter = rMain.CenterPoint ();
	rCandidates[0] = CRect ( CPoint ( ptCenter.x - size.cx / 2, ptCenter.y - size.cy / 2 ), size );
	// Kept on the work area, so a main window half off screen keeps the prompt on it.
	if ( rCandidates[0].right > rWork.right )	rCandidates[0].OffsetRect ( rWork.right - rCandidates[0].right, 0 );
	if ( rCandidates[0].bottom > rWork.bottom )	rCandidates[0].OffsetRect ( 0, rWork.bottom - rCandidates[0].bottom );
	if ( rCandidates[0].left < rWork.left )		rCandidates[0].OffsetRect ( rWork.left - rCandidates[0].left, 0 );
	if ( rCandidates[0].top < rWork.top )		rCandidates[0].OffsetRect ( 0, rWork.top - rCandidates[0].top );
	rCandidates[1] = CRect ( CPoint ( rWork.right - margin - size.cx, rWork.bottom - margin - size.cy ), size );	// bottom right
	rCandidates[2] = CRect ( CPoint ( rWork.right - margin - size.cx, rWork.top + margin ), size );				// top right
	rCandidates[3] = CRect ( CPoint ( rWork.left + margin, rWork.bottom - margin - size.cy ), size );				// bottom left
	rCandidates[4] = CRect ( CPoint ( rWork.left + margin, rWork.top + margin ), size );							// top left

	if ( ! bLocal )
		return rCandidates[0].TopLeft ();

	CRect rCenterHalf ( rPattern );
	rCenterHalf.DeflateRect ( rPattern.Width () / 4, rPattern.Height () / 4 );

	CRect rTmp;
	for ( int i = 0; i < 5; i ++ )
	{
		if ( ! rTmp.IntersectRect ( & rCandidates[i], & rPattern ) )
			return rCandidates[i].TopLeft ();
	}
	for ( int i = 1; i < 5; i ++ )
	{
		if ( ! rTmp.IntersectRect ( & rCandidates[i], & rCenterHalf ) )
			return rCandidates[i].TopLeft ();
	}
	return rCandidates[1].TopLeft ();	// a prompt wider and taller than a quarter screen
}

BOOL CALLBACK CollectEnabledThreadWindows ( HWND hWnd, LPARAM lParam )
{
	if ( ::IsWindowVisible ( hWnd ) && ::IsWindowEnabled ( hWnd ) )
		( (std::vector<HWND> *) lParam ) -> push_back ( hWnd );
	return TRUE;
}

void ReenableThreadWindows ( const std::vector<HWND> & disabled )
{
	for ( size_t i = disabled.size (); i -- > 0; )
	{
		if ( ::IsWindow ( disabled[i] ) )
			::EnableWindow ( disabled[i], TRUE );
	}
}

} // namespace

// After one patch of Build Manually is measured, waits for the user to note the
// reference meter's reading. nColorName names the patch, nPatch is 1 to 4.
// Returns TRUE for Next, FALSE for Cancel (the caller releases the sensor and the
// generator, as on ESCAPE before).
static BOOL WaitForManualCalNext ( CGenerator * pGenerator, UINT nColorName, int nPatch )
{
	MSG		msg;
	BOOL	bCancel = FALSE;

	// Keys typed while the patch was measured: ESCAPE still cancels, as it always
	// did; an ENTER typed before the prompt named this patch is dropped.
	while ( ::PeekMessage ( & msg, NULL, WM_KEYDOWN, WM_KEYUP, PM_REMOVE ) )
	{
		if ( msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE )
			bCancel = TRUE;
	}
	if ( bCancel )
		return FALSE;

	CString strColor, strPatch, strText;
	strColor.LoadString ( nColorName );
	strPatch.Format ( "%d", nPatch );
	AfxFormatString2 ( strText, IDS_MANUALCAL_PROMPT, strPatch, strColor );

	CWnd * pMain = AfxGetMainWnd ();
	CManualCalPromptDlg dlg;
	dlg.m_strTitle.LoadString ( IDS_MANUALCAL_TITLE );
	dlg.m_strText = strText;
	dlg.m_strNext.LoadString ( IDS_MANUALCAL_NEXT );
	dlg.m_strCancel.LoadString ( IDS_MANUALCAL_CANCEL );

	MONITORINFO mi;
	mi.cbSize = sizeof ( mi );
	::GetMonitorInfo ( ::MonitorFromWindow ( pMain -> GetSafeHwnd (), MONITOR_DEFAULTTONEAREST ), & mi );

	// The owner decides the prompt's place in the z-order. A topmost prompt owned
	// by the main frame pulls the main frame above a full-screen pattern with it,
	// over the patch the meters read (seen on the bench). So: owned by HCFR's
	// pattern window when there is one (it stays just above it), by nobody when
	// the pattern is madTPG's (topmost on its own), by the main frame when the
	// pattern is on another device.
	CRect rPattern;
	CWnd * pPatternOwner = NULL;
	BOOL bLocal = GetLocalPatternRect ( pGenerator, mi, rPattern, pPatternOwner );
	BOOL bUnowned = bLocal && ! pPatternOwner;
	CWnd * pOwner = ! bLocal ? pMain : ( pPatternOwner ? pPatternOwner : CWnd::GetDesktopWindow () );

	// Modal toward HCFR, the way CDialog::DoModal does it: every other window of
	// this thread is disabled BEFORE the prompt exists. Disabling the main frame
	// runs MFC's BeginModalState, which disables every window owned by the main
	// frame; a prompt created first (owned by the main frame or the test color
	// window) would be disabled with them and could never be answered.
	std::vector<HWND> disabled;
	::EnumThreadWindows ( ::GetCurrentThreadId (), CollectEnabledThreadWindows, (LPARAM) & disabled );
	for ( size_t i = 0; i < disabled.size (); i ++ )
		::EnableWindow ( disabled[i], FALSE );

	std::vector<WORD> tpl;
	BuildManualCalTemplate ( tpl );
	if ( ! dlg.CreateIndirect ( (LPCDLGTEMPLATE) & tpl[0], pOwner ) )
	{
		// Not expected; a plain box still shows the step and pumps messages.
		ReenableThreadWindows ( disabled );
		return GetColorApp () -> InMeasureMessageBox ( strText, dlg.m_strTitle, MB_OKCANCEL | MB_ICONINFORMATION ) == IDOK;
	}

	if ( bUnowned )
		dlg.ModifyStyleEx ( 0, WS_EX_TOOLWINDOW );	// no taskbar button for an unowned prompt

	CRect rPrompt;
	dlg.GetWindowRect ( & rPrompt );
	CPoint ptTopLeft = PlaceManualCalPrompt ( mi, bLocal, rPattern, rPrompt.Size () );
	dlg.SetWindowPos ( bUnowned ? & CWnd::wndTopMost : & CWnd::wndTop, ptTopLeft.x, ptTopLeft.y, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW );
	dlg.SetForegroundWindow ();
	::SetCursor ( ::LoadCursor ( NULL, IDC_ARROW ) );

	while ( dlg.m_nResult == 0 && ::IsWindow ( dlg.GetSafeHwnd () ) )
	{
		BOOL bGot = ::GetMessage ( & msg, NULL, 0, 0 );
		if ( bGot == 0 || bGot == -1 )
		{
			if ( bGot == 0 )
				::PostQuitMessage ( (int) msg.wParam );	// leave WM_QUIT for the app's own loop
			dlg.m_nResult = IDCANCEL;
			break;
		}
		// ENTER and ESCAPE sent to any other HCFR window answer the prompt, as
		// the keys did before (the full-screen pattern window can still hold the
		// focus). Inside the prompt the dialog handles them: ENTER presses the
		// focused button.
		if ( msg.message == WM_KEYDOWN && ( msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE )
			 && msg.hwnd != dlg.GetSafeHwnd () && ! ::IsChild ( dlg.GetSafeHwnd (), msg.hwnd ) )
		{
			dlg.m_nResult = ( msg.wParam == VK_RETURN ) ? IDOK : IDCANCEL;
			break;
		}
		if ( ! dlg.IsDialogMessage ( & msg ) )
		{
			::TranslateMessage ( & msg );
			::DispatchMessage ( & msg );
		}
	}
	int nResult = dlg.m_nResult;	// 0 when the prompt vanished without an answer: Cancel

	// Re-enabled before the prompt goes, so the activation returns to HCFR.
	ReenableThreadWindows ( disabled );
	if ( ::IsWindow ( dlg.GetSafeHwnd () ) )
		dlg.DestroyWindow ();
	if ( bUnowned )
		pMain -> SetForegroundWindow ();	// so the next box does not open behind madTPG

	GetColorApp () -> BringPatternWindowToTop ();
	GetColorApp () -> RestoreMeasureCursor ();

	return nResult == IDOK;
}

void CDataSetDoc::OnCalibrationManual()
{
	int		i;
	BOOL	bEscape;
	CColor	measuredColor[4];
	CString	strMsg, Title;

	if ( !ConfirmMatrixCalOverSpectral(m_pSensor) )
		return;

	if ( IDYES == GetColorApp()->InMeasureMessageBox( _S(IDS_RUN_MANUAL_CALIBRATION), _S(IDS_MANUALCAL_TITLE), MB_YESNO | MB_ICONQUESTION ) )
	{
		if(m_pGenerator->Init(5) != TRUE)
		{
			Title.LoadString ( IDS_ERROR );
			if ( m_pGenerator->m_initShowedError ) return;	// Init already said why
			strMsg.LoadString ( IDS_ERRINITGENERATOR );
			GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
			return;
		}

		if(m_pSensor->Init(FALSE) != TRUE)
		{
			Title.LoadString ( IDS_ERROR );
			strMsg.LoadString ( IDS_ERRINITSENSOR );
			GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
			m_pGenerator->Release(-99);
			return;
		}

		// Init can turn a native record into a driver-corrected one (a document's
		// record met by a meter whose matrices are not exposed): asked again here,
		// before the first patch is measured.
		if ( RefuseMatrixCalOverDriverSpectral(m_pSensor) )
		{
			m_pSensor->Release();
			m_pGenerator->Release(-99);
			return;
		}

		double primaryIRELevel=100.0;	
		CColor measure;
		
		// Measure red primary 
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(primaryIRELevel,0,0),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(primaryIRELevel,0,0));

				// The patch stays up while the user notes the reference meter's reading.
				if ( ! bEscape )
					bEscape = ! WaitForManualCalNext ( m_pGenerator, IDS_MANUALCAL_RED, 1 );

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[0]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		// Measure green primary 
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(0,primaryIRELevel,0),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(0,primaryIRELevel,0));

				// The patch stays up while the user notes the reference meter's reading.
				if ( ! bEscape )
					bEscape = ! WaitForManualCalNext ( m_pGenerator, IDS_MANUALCAL_GREEN, 2 );

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[1]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		// Measure blue primary 
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(0,0,primaryIRELevel),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(0,0,primaryIRELevel));

				// The patch stays up while the user notes the reference meter's reading.
				if ( ! bEscape )
					bEscape = ! WaitForManualCalNext ( m_pGenerator, IDS_MANUALCAL_BLUE, 3 );

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[2]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		// Measure white reference
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(primaryIRELevel,primaryIRELevel,primaryIRELevel),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(primaryIRELevel,primaryIRELevel,primaryIRELevel));

				// The patch stays up while the user notes the reference meter's reading.
				if ( ! bEscape )
					bEscape = ! WaitForManualCalNext ( m_pGenerator, IDS_MANUALCAL_WHITE, 4 );

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[3]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		m_pSensor->Release();
		m_pGenerator->Release(-99);

        CRefColorDlg dlg;
		if ( dlg.DoModal () == IDOK )
		{
			// Create calibration data
            ColorXYZ measures[3] = {
                                        dlg.m_RedColor.GetXYZValue(),
                                        dlg.m_GreenColor.GetXYZValue(),
                                        dlg.m_BlueColor.GetXYZValue()
                                    };
            ColorXYZ references[3] = {
                                        measuredColor[0].GetXYZValue(),
                                        measuredColor[1].GetXYZValue(),
                                        measuredColor[2].GetXYZValue()
                                    };

            ColorXYZ whiteRef = dlg.m_WhiteColor.GetXYZValue();

            ColorXYZ white(measuredColor[3].GetXYZValue());
            Matrix oldMatrix = m_pSensor->GetEffectiveMatrix();
            int calibrationMethod = GetConfig () -> m_calibrationMethod;

            if ( calibrationMethod == CALIB_BODNER_THREEMATRIX )
            {
                // Sub-gamut selection at measurement time (CSensor::MeasureColor)
                // runs on the sensor's genuinely raw reading, so the "measures"
                // side here must be raw too (not measuredColor[]'s already-
                // corrected XYZ, which is what "references[]"/"white" above hold).
                // The dialog-entered values have no raw/corrected distinction.
                ColorXYZ measuresRGBW[4]   = {
                                                measuredColor[0].GetRawXYZValue(),
                                                measuredColor[1].GetRawXYZValue(),
                                                measuredColor[2].GetRawXYZValue(),
                                                measuredColor[3].GetRawXYZValue()
                                              };
                ColorXYZ referencesRGBW[4] = { measures[0], measures[1], measures[2], whiteRef };

                try
                {
                    Matrix rawMatrix[3], calMatrix[3];
                    ComputeBodnerThreeMatrices(measuresRGBW, referencesRGBW, rawMatrix, calMatrix);

                    m_pSensor->SetBodnerMatrices(rawMatrix, calMatrix);
                    m_pSensor->SetCalibrationMethod(CALIB_BODNER_THREEMATRIX);
                    m_pSensor->SetFitBasis(FitBasisOfReadings(m_pSensor));	// fitted on raw: see FitBasisOfReadings
                    // The fit is in: now the matrix method replaces the spectral one (the prompt was
                    // answered; a meter with none is left alone). Here rather than at the prompt, so
                    // a declined step, a failed Init or a singular matrix leaves the meter as it was.
                    m_pSensor->SpectralSupersededByMatrixFit();
                    // Bodner keeps its correction in the sub-gamut matrices; the single sensor
                    // matrix is unused. Reset it (and its mod) to identity so a stale matrix
                    // left by a previous method isn't mistaken for an active single-matrix
                    // correction - reapplied on a Configure change, or written into a training
                    // file as if it were the correction. Save/Load/Configure all route Bodner
                    // through GetCalibrationMethod().
                    m_pSensor->SetSensorMatrix(Matrix::IdentityMatrix(3));
                    m_pSensor->SetSensorMatrixMod(Matrix::IdentityMatrix(3));
                    int nSkipped = m_measure.ApplySensorBodnerRecalibration(rawMatrix, calMatrix);
                    m_pSensor->RawlessReadings().BodnerInstalled();
                    SetModifiedFlag(TRUE);

                    ShowBodnerSkipCount ( nSkipped );
                }
                catch ( std::logic_error & )
                {
                    GetColorApp()->InMeasureMessageBox( _S(IDS_INVALIDMEASUREMATRIX), "Invalide Matrix", MB_OK | MB_ICONERROR );
                }
            }
            else
            {
                // NIST = RGB method (primaries only); HCFR = FCMM + luminance
                // scaling; FCMM_NO_LUM = FCMM chromaticity-only.
                //
                // NOTE the argument order. In this manual-reference-dialog path the local
                // names are historically inverted (John Adcock, 2012): "measures[]" holds the
                // REFERENCE (spectro) values typed in the dialog and "references[]" holds the
                // COLORIMETER readings. ComputeConversionMatrix(A,B) builds A->B and pairs A with
                // WhiteTest and B with WhiteRef, and the correction is applied as
                // corrected = M * raw_colorimeter, so M must map colorimeter -> reference. Pass
                // the colorimeter (references[], white) as A and the reference (measures[],
                // whiteRef) as B. This also makes A/WhiteTest and B/WhiteRef internally
                // consistent, and matches the Bodner branch above and the reference-document
                // calibration path. (Previously passed (measures, references, ...) = spectro ->
                // colorimeter, the inverse - it degraded the colorimeter instead of correcting it.)
                Matrix ConvMatrix = ComputeConversionMatrix (references, measures, white, whiteRef, calibrationMethod == CALIB_CLASSIC_NIST, calibrationMethod != CALIB_FCMM_NO_LUM );

                // check that matrix is inversible
                if ( ConvMatrix.Determinant() != 0.0 )
                {
                    // Ok: set adjustment matrix
                    Matrix newMatrix = ConvMatrix * oldMatrix;
                    RecalibrateSingleMatrix( m_measure, m_pSensor, ConvMatrix, newMatrix );
                    m_pSensor->SetSensorMatrix(newMatrix);
                    m_pSensor->SetSensorMatrixMod(Matrix::IdentityMatrix(3));
                    m_pSensor->SetCalibrationMethod(calibrationMethod);
                    // newMatrix maps raw - native, or driver-corrected on a meter whose driver
                    // applies the sample (FitBasisOfReadings) - to the reference
                    m_pSensor->SetFitBasis(FitBasisOfReadings(m_pSensor));
                    m_pSensor->ClearBodnerMatrices();
                    m_pSensor->SpectralSupersededByMatrixFit();	// see the Bodner branch above
                    SetModifiedFlag(TRUE);
                }
                else
                {
                    GetColorApp()->InMeasureMessageBox( _S(IDS_INVALIDMEASUREMATRIX), "Invalide Matrix", MB_OK | MB_ICONERROR );
                }
            }

	        AfxGetMainWnd () -> SendMessageToDescendants ( WM_COMMAND, IDM_REFRESH_REFERENCE );

            SetModifiedFlag ();

			UpdateAllViews ( NULL, UPD_EVERYTHING );

			// Save file
			strMsg.LoadString ( IDS_SAVECALDATA );
			Title.LoadString ( IDS_CALIBRATION );
			if(GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONQUESTION | MB_YESNO) == IDYES)
				m_pSensor->SaveCalibrationFile();
		} 
	}
    
}

void CDataSetDoc::OnCalibrationSpectralSample() 
{
	int		i;
	MSG		Msg;
	BOOL	bEscape, bReturn;
	CColor	measuredColor[4];
	CString	strMsg, Title;

	if (m_pSensor->isColorimeter())
	{
		Title.LoadString ( IDS_ERROR );
		strMsg.LoadString(IDS_SPECTRAL_SAMPLE_USE_SPECTRO);
		GetColorApp()->InMeasureMessageBox( strMsg, Title ,MB_ICONERROR | MB_OK);  
		return;
	}

	CString displayName = m_pGenerator->GetActiveDisplayName();

	if ( IDYES == GetColorApp()->InMeasureMessageBox( _S(IDS_SPECTRAL_SAMPLE_CREATE), "Create Spectral Sample", MB_YESNO | MB_ICONQUESTION ) )
	{
		if(m_pGenerator->Init(5) != TRUE)
		{
			Title.LoadString ( IDS_ERROR );
			if ( m_pGenerator->m_initShowedError ) return;	// Init already said why
			strMsg.LoadString ( IDS_ERRINITGENERATOR );
			GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
			return;
		}

		if(m_pSensor->Init(FALSE) != TRUE)
		{
			Title.LoadString ( IDS_ERROR );
			strMsg.LoadString ( IDS_ERRINITSENSOR );
			GetColorApp()->InMeasureMessageBox(strMsg,Title,MB_ICONERROR | MB_OK);
			m_pGenerator->Release(-99);
			return;
		}

		double primaryIRELevel=100.0;	
		CColor measure;
		
		// Measure red primary 
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(primaryIRELevel,0,0),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();
				bReturn = FALSE;

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(primaryIRELevel,0,0));
				
				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[0]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		// Measure green primary 
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(0,primaryIRELevel,0),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();
				bReturn = FALSE;

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(0,primaryIRELevel,0));
				
				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[1]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		// Measure blue primary 
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(0,0,primaryIRELevel),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();
				bReturn = FALSE;

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(0,0,primaryIRELevel));
				
				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[2]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		// Measure white reference
		for ( i = 0; i < 1 ; i ++ )
		{
			if( m_pGenerator->DisplayRGBColor(ColorRGBDisplay(primaryIRELevel,primaryIRELevel,primaryIRELevel),CGenerator::MT_PRIMARY) )
			{
				bEscape = m_measure.WaitForDynamicIris ();
				bReturn = FALSE;

				if ( ! bEscape )
					measure=m_pSensor->MeasureColor(ColorRGBDisplay(primaryIRELevel,primaryIRELevel,primaryIRELevel));
				
				while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
				{
					if ( Msg.message == WM_KEYDOWN && Msg.wParam == VK_ESCAPE )
						bEscape = TRUE;
				}

				if ( bEscape )
				{
					m_pSensor->Release();
					m_pGenerator->Release(-99);
					strMsg.LoadString ( IDS_MEASURESCANCELED );
					GetColorApp()->InMeasureMessageBox ( strMsg, NULL, MB_OK | MB_ICONINFORMATION );
					return;
				}

				if(!m_pSensor->IsMeasureValid())
				{
					Title.LoadString ( IDS_ERROR );
					strMsg.LoadString ( IDS_ANERROROCCURED );
					int result=GetColorApp()->InMeasureMessageBox(strMsg+m_pSensor->GetErrorString(),Title,MB_ABORTRETRYIGNORE | MB_ICONERROR);
					if(result == IDABORT)
					{
						m_pSensor->Release();
						m_pGenerator->Release(-99);
						return;
					}
					if(result == IDRETRY)
						i--;
				}
				else
					measuredColor[3]=measure;
			}
			else
			{
				m_pSensor->Release();
				m_pGenerator->Release(-99);
				return;
			}
		}

		const char* FILE_PREPEND = "\\color\\";			
		const char* appdataEnv = getenv("APPDATA");
		std::string savePath = appdataEnv ? appdataEnv : "";
		savePath += FILE_PREPEND;
		CFileDialog fileSaveDialog( FALSE, "ccss", NULL, OFN_HIDEREADONLY, "Colorimeter Calibration Spectral Sample (*.ccss)|*.ccss||" );
		fileSaveDialog.m_ofn.lpstrInitialDir = savePath.c_str();
		CSpectralSampleDlg spectralSampleDialog(displayName);

		if(spectralSampleDialog.DoModal() == IDOK && fileSaveDialog.DoModal() == IDOK)
		{
			// GetPathName, not GetFolderPath + GetFileName: once the dialog has closed, GetFolderPath
			// returns the folder it opened in, not the one the user chose
			std::string saveFilename = (LPCSTR)fileSaveDialog.GetPathName();
			try
			{	
				SpectralSample ss;
				ss.setDisplay(spectralSampleDialog.m_displayName);
				ss.setTech(spectralSampleDialog.m_displayTech);
				ss.setReferenceInstrument(m_pSensor->GetName());
				
				// Ignore return values as any error will throw an exception	

#if defined(LIBHCFR_HAS_MFC) && defined(_DEBUG)

				std::string saveReadings = saveFilename.substr(0, saveFilename.find_last_of('\\') + 1) + (LPCSTR)fileSaveDialog.GetFileTitle() + ".xyz";
				CFile fileReadings;
				if( fileReadings.Open(saveReadings.c_str(), CFile::modeCreate|CFile::modeWrite))
				{
					CArchive ar(&fileReadings, CArchive::store);
					for (int i = 0; i < 4; i++)
					{
						measuredColor[i].Serialize(ar);
					}
					ar.Close();
					fileReadings.Close();
				}
#endif
				(void)ss.createFromMeasurements(measuredColor, 4); 
				(void)ss.Write(saveFilename);
			}
			catch (std::length_error&)
			{
				Title.LoadString(IDS_ERROR);
				strMsg.LoadString(IDS_SPECTRAL_SAMPLE_TOO_MANY_BANDS);
				GetColorApp()->InMeasureMessageBox( strMsg, Title, MB_ICONERROR | MB_OK);
			}
			catch (std::logic_error& e)
			{
				Title.LoadString(IDS_ERROR);
				GetColorApp()->InMeasureMessageBox( e.what(), Title, MB_ICONERROR | MB_OK);
			}
			catch (...)
			{
				Title.LoadString(IDS_ERROR);
				strMsg.LoadString(IDS_SPECTRAL_SAMPLE_UNEXPECTED_EXCEPTION);
				GetColorApp()->InMeasureMessageBox( strMsg, Title, MB_ICONERROR | MB_OK); 
			}
		}
		
		m_pSensor->Release();
		m_pGenerator->Release(-99);
	}
}

BOOL CDataSetDoc::ComputeAdjustmentMatrix()
{
	BOOL			bOk = FALSE;

	if ( !ConfirmMatrixCalOverSpectral(m_pSensor) )
		return FALSE;

	CDataSetDoc *	pDataRef = GetDataRef();
	
	ASSERT ( pDataRef && pDataRef != this && pDataRef -> m_measure.GetBluePrimary ().isValid() && m_measure.GetBluePrimary ().isValid());
	// Release-safe form of the ASSERT above: Sim and the method-switch path
	// can reach here with unmeasured primaries on either document, and
	// noDataColor rows would otherwise solve into a plausible-looking
	// garbage matrix that is silently applied everywhere.
	if ( pDataRef == NULL || pDataRef == this
	  || !m_measure.GetRedPrimary().GetXYZValue().isValid()
	  || !m_measure.GetGreenPrimary().GetXYZValue().isValid()
	  || !m_measure.GetBluePrimary().GetXYZValue().isValid()
	  || !pDataRef->m_measure.GetRedPrimary().GetXYZValue().isValid()
	  || !pDataRef->m_measure.GetGreenPrimary().GetXYZValue().isValid()
	  || !pDataRef->m_measure.GetBluePrimary().GetXYZValue().isValid() )
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_INVALIDMEASUREMATRIX), "Invalide Matrix", MB_OK | MB_ICONERROR );
		return FALSE;
	}

        ColorXYZ measures[3] = {
                                    m_measure.GetRedPrimary().GetXYZValue(),
                                    m_measure.GetGreenPrimary().GetXYZValue(),
                                    m_measure.GetBluePrimary().GetXYZValue()
                                };
        ColorXYZ references[3] = {
                                    pDataRef->m_measure.GetRedPrimary().GetXYZValue(),
                                    pDataRef->m_measure.GetGreenPrimary().GetXYZValue(),
                                    pDataRef->m_measure.GetBluePrimary().GetXYZValue()
                                };

	// The white pair the legacy (no-raw) fit below takes. The reference white must
	// be one the reference document MEASURED, asked by the same flags the raw
	// pairing uses (see there): isValid() also passes the constructor's
	// placeholder, nominal D65 at the target luminance, and FCMM was fitted to it
	// with no notice. Prime first, then On/Off. The test white comes from the same
	// source when it is valid there, else from the other one, as before. With no
	// measured reference white, bRefWhiteMeasured is false and the no-raw FCMM
	// fit refuses below (the three-color fit ignores the white).
	bool bRefWhiteMeasured = true;
	bool bRefWhiteFromOnOff = false;
	ColorXYZ whiteRef = pDataRef -> m_measure.GetPrimeWhite().GetXYZValue();
	if ( !pDataRef -> m_measure.IsPrimeWhiteMeasured() || !whiteRef.isValid() )
	{
		if ( pDataRef -> m_measure.IsOnOffWhiteMeasured()
		  && pDataRef -> m_measure.GetOnOffWhite().GetXYZValue().isValid() )
		{
			whiteRef = pDataRef -> m_measure.GetOnOffWhite().GetXYZValue();
			bRefWhiteFromOnOff = true;
		}
		else
		{
			bRefWhiteMeasured = false;
			if (!whiteRef.isValid())	// keeps a valid default; never fitted on
				whiteRef = pDataRef -> m_measure.GetOnOffWhite().GetXYZValue();
		}
	}
	ColorXYZ white = bRefWhiteFromOnOff ? m_measure.GetOnOffWhite().GetXYZValue()
	                                    : m_measure.GetPrimeWhite().GetXYZValue();
	if (!white.isValid())
		white = bRefWhiteFromOnOff ? m_measure.GetPrimeWhite().GetXYZValue()
		                           : m_measure.GetOnOffWhite().GetXYZValue();

    // check that measure matrix is inversible
    Matrix oldMatrix = m_pSensor->GetEffectiveMatrix();
    int calibrationMethod = GetConfig () -> m_calibrationMethod;

    // Select a white that is genuinely MEASURED on the test side (carries a raw
    // reading) for the raw-based recompute. A primaries-only run can leave Prime
    // white as an unmeasured reference (valid XYZ but no raw); the grayscale run's
    // On/Off white is the measured one. Prefer whichever white has raw and take
    // the reference white from the SAME source so test and reference whites
    // correspond (whiteRefRaw); the no-raw fallback keeps the original
    // Prime-preferred whiteRef pairing untouched (legacy data, old behavior).
    //
    // The reference side must be a white the reference document actually MEASURED.
    // isValid() cannot tell: the constructor's placeholder (nominal D65 at the target
    // luminance) passes it, and Measure.h says to ask IsPrimeWhiteMeasured /
    // IsOnOffWhiteMeasured instead. A reference document whose primaries came from
    // free measures, or from a run with no white added, holds only that placeholder,
    // and pairing with it fitted Bodner / FCMM to a nominal white with no notice.
    // So a source pairs only when the test side has its raw reading AND the
    // reference side measured the same source; Prime is tried first, then On/Off,
    // and with neither there is no raw white pairing (Bodner refuses below, FCMM
    // takes the legacy pairing).
    ColorXYZ whiteRaw = white;   // valid default; only used when whiteHasRaw
    ColorXYZ whiteRefRaw = whiteRef;   // reference white paired with whiteRaw
    bool whiteHasRaw = true;
    if ( m_measure.GetPrimeWhite().HasRawXYZValue()
      && pDataRef->m_measure.IsPrimeWhiteMeasured()
      && pDataRef->m_measure.GetPrimeWhite().GetXYZValue().isValid() )
    {
        whiteRaw = m_measure.GetPrimeWhite().GetRawXYZValue();
        whiteRefRaw = pDataRef->m_measure.GetPrimeWhite().GetXYZValue();
    }
    else if ( m_measure.GetOnOffWhite().HasRawXYZValue()
           && pDataRef->m_measure.IsOnOffWhiteMeasured()
           && pDataRef->m_measure.GetOnOffWhite().GetXYZValue().isValid() )
    {
        whiteRaw = m_measure.GetOnOffWhite().GetRawXYZValue();
        whiteRefRaw = pDataRef->m_measure.GetOnOffWhite().GetXYZValue();
    }
    else
    {
        whiteHasRaw = false;
    }

    bool primHaveRaw = m_measure.GetRedPrimary().HasRawXYZValue()
                    && m_measure.GetGreenPrimary().HasRawXYZValue()
                    && m_measure.GetBluePrimary().HasRawXYZValue();

    if ( calibrationMethod == CALIB_BODNER_THREEMATRIX )
    {
        // Sub-gamut selection at measurement time (CSensor::MeasureColor) runs on
        // the sensor's genuinely raw reading, so "measures" here must be raw too
        // (not the already-corrected XYZ that measures[]/white above hold).
        // referencesRGBW (the reference document's own readings) is unaffected.
        // Bodner needs a measured raw white; bail out cleanly if none exists
        // rather than feeding a raw-less placeholder white into the solve.
        if ( !primHaveRaw || !whiteHasRaw )
        {
            GetColorApp()->InMeasureMessageBox( _S(IDS_INVALIDMEASUREMATRIX), "Invalide Matrix", MB_OK | MB_ICONERROR );
        }
        else
        {
        ColorXYZ measuresRGBW[4] = {
                                        m_measure.GetRedPrimary().GetRawXYZValue(),
                                        m_measure.GetGreenPrimary().GetRawXYZValue(),
                                        m_measure.GetBluePrimary().GetRawXYZValue(),
                                        whiteRaw
                                    };
        ColorXYZ referencesRGBW[4] = { references[0], references[1], references[2], whiteRefRaw };

        try
        {
            Matrix rawMatrix[3], calMatrix[3];
            ComputeBodnerThreeMatrices(measuresRGBW, referencesRGBW, rawMatrix, calMatrix);

            m_pSensor->SetBodnerMatrices(rawMatrix, calMatrix);
            m_pSensor->SetCalibrationMethod(CALIB_BODNER_THREEMATRIX);
            m_pSensor->SetFitBasis(FitBasisOfReadings(m_pSensor));	// fitted on raw: see FitBasisOfReadings
            // The fit is in: now the matrix method replaces the spectral one (the prompt was
            // answered; a meter with none is left alone). Here rather than at the prompt, so
            // a declined step, a failed Init or a singular matrix leaves the meter as it was.
            m_pSensor->SpectralSupersededByMatrixFit();
            // Reset the (now unused) single sensor matrix so a stale matrix from a prior
            // method isn't mistaken for an active single-matrix correction - see the matching
            // manual-calibration path. Save/Load/Configure route Bodner via GetCalibrationMethod().
            m_pSensor->SetSensorMatrix(Matrix::IdentityMatrix(3));
            m_pSensor->SetSensorMatrixMod(Matrix::IdentityMatrix(3));
            int nSkipped = m_measure.ApplySensorBodnerRecalibration(rawMatrix, calMatrix);
            m_pSensor->RawlessReadings().BodnerInstalled();
            SetModifiedFlag(TRUE);
            bOk = TRUE;

            ShowBodnerSkipCount ( nSkipped );
        }
        catch ( std::logic_error & )
        {
            GetColorApp()->InMeasureMessageBox( _S(IDS_INVALIDMEASUREMATRIX), "Invalide Matrix", MB_OK | MB_ICONERROR );
        }
        }
    }
    else
    {
        // Compute the correction from the genuinely raw sensor readings so that
        // re-running (e.g. switching Classic NIST <-> HCFR default, or rebuilding
        // an already-calibrated sensor) REPLACES the correction rather than
        // compounding a residual onto whatever matrix is currently applied. This
        // matches the Bodner branch above and is what makes retained-raw method
        // switching actually work. Legacy measures that predate raw retention have
        // no raw value; fall back to the original corrected-measures + incremental
        // compose so their behavior is unchanged. Classic NIST uses only the three
        // primaries (white is ignored), so it needs raw primaries but not raw white.
        bool haveRaw = primHaveRaw
                    && ( whiteHasRaw || calibrationMethod == CALIB_CLASSIC_NIST );

        ColorXYZ measuresRaw[3] = {
                                    m_measure.GetRedPrimary().GetRawXYZValue(),
                                    m_measure.GetGreenPrimary().GetRawXYZValue(),
                                    m_measure.GetBluePrimary().GetRawXYZValue()
                                  };

        // CALIB_CLASSIC_NIST = ASTM RGB method (3 primaries only, ignores white);
        // CALIB_HCFR_DEFAULT = FCMM with the paper's luminance scaling;
        // CALIB_FCMM_NO_LUM  = FCMM chromaticity-only (skip luminance scaling).
        bool bUseOnlyPrimaries = ( calibrationMethod == CALIB_CLASSIC_NIST );
        bool bScaleLum         = ( calibrationMethod != CALIB_FCMM_NO_LUM );
        if ( !haveRaw && !bUseOnlyPrimaries && !bRefWhiteMeasured )
        {
            // FCMM fits the white, and the reference document holds only its
            // placeholder (see whiteRef above). Tested before the stranded-readings
            // refusal below, whose text names another cause.
            GetColorApp()->InMeasureMessageBox( _S(IDS_CALIB_NEED_REF_WHITE), _S(IDS_ERROR), MB_OK | MB_ICONERROR );
            return FALSE;
        }
        Matrix ConvMatrix = haveRaw
            ? ComputeConversionMatrix ( measuresRaw, references, whiteRaw, whiteRefRaw, bUseOnlyPrimaries, bScaleLum )
            : ComputeConversionMatrix ( measures,    references, white,    whiteRef, bUseOnlyPrimaries, bScaleLum );

        // check that matrix is inversible
        if ( ConvMatrix.Determinant() != 0.0 )
        {
            // With raw available the correction is absolute (maps raw -> reference),
            // so it replaces the sensor matrix; ReapplyAdjustmentMatrix applies
            // fullMatrix * raw. Without raw, keep the incremental compose.
            if ( !m_pSensor->RawlessReadings().ComposeOntoRawless() && !haveRaw )
            {
                // Raw-less primaries that embody a correction the sensor no longer has
                // (Bodner's, or a matrix replaced without a walk: DDE, Change Sensor)
                // cannot be fitted on: the matrix would be wrong for the raw readings it
                // is then applied to, and vice versa. Keyed on the sensor's state, not on
                // the previous method, so every way into that state is refused.
                GetColorApp()->InMeasureMessageBox( _S(IDS_CALIB_NEED_RAW_PRIMARIES), _S(IDS_ERROR), MB_OK | MB_ICONERROR );
                return FALSE;
            }
            Matrix newMatrix = haveRaw ? ConvMatrix : ( ConvMatrix * oldMatrix );
            // Contract (Measure.h): delta = full * inverse(previousFull), previousFull = oldMatrix.
            // Passing ConvMatrix as the delta was correct only when !haveRaw (there newMatrix =
            // ConvMatrix * oldMatrix, so ConvMatrix == newMatrix * oldMatrix.inverse). With haveRaw,
            // newMatrix == ConvMatrix and the delta must be ConvMatrix * oldMatrix.inverse - else
            // legacy (no-raw) measurements get ConvMatrix composed onto a value already corrected by
            // oldMatrix (double correction). Deriving it from newMatrix is correct in both branches.
            Matrix deltaMatrix = newMatrix * oldMatrix.GetInverse();
            RecalibrateSingleMatrix( m_measure, m_pSensor, deltaMatrix, newMatrix );
            m_pSensor->SetSensorMatrix(newMatrix);
            m_pSensor->SetSensorMatrixMod(Matrix::IdentityMatrix(3));
            m_pSensor->SetCalibrationMethod(calibrationMethod);
            // newMatrix maps raw - native, or driver-corrected on a meter whose driver
            // applies the sample (FitBasisOfReadings) - to the reference
            m_pSensor->SetFitBasis(FitBasisOfReadings(m_pSensor));
            m_pSensor->ClearBodnerMatrices();
            m_pSensor->SpectralSupersededByMatrixFit();	// see the Bodner branch above
            SetModifiedFlag(TRUE);
            bOk = TRUE;
        }
        else
        {
            GetColorApp()->InMeasureMessageBox( _S(IDS_INVALIDMEASUREMATRIX), "Invalide Matrix", MB_OK | MB_ICONERROR );
        }
    }
	this->UpdateAllViews ( NULL, UPD_EVERYTHING );
	AfxGetMainWnd () -> SendMessageToDescendants ( WM_COMMAND, IDM_REFRESH_REFERENCE );

	return bOk;
}

// The sweep-start confirmation ("...? Warning: actual data will be lost..."):
// asked only when Confirm measures is on and the sweep would overwrite a
// reading (SweepConfirmRule.h). bAllDocs: a simultaneous sweep, which writes
// every open document (PerformSimultaneousMeasures).
static BOOL SweepStartAsks ( CDataSetDoc * pThis, unsigned int sweep, BOOL bAllDocs )
{
	// The master switch: off, no sweep asks, and no slot is scanned.
	const bool bConfirm = ( GetConfig () -> m_bConfirmMeasures != FALSE );
	BOOL bData = FALSE;
	if ( bConfirm )
	{
		bData = pThis -> GetMeasure () -> SweepOverwritesData ( sweep );
		if ( bAllDocs && ! bData )
		{
			CDocEnumerator	docEnumerator;
			CDocument *	pDoc;
			while ( ! bData && ( pDoc = docEnumerator.Next () ) != NULL )
				if ( pDoc != pThis && pDoc -> IsKindOf ( RUNTIME_CLASS ( CDataSetDoc ) ) )
					bData = ( (CDataSetDoc *) pDoc ) -> GetMeasure () -> SweepOverwritesData ( sweep );
		}
	}
	return SweepConfirmRule::AskBeforeSweep ( bConfirm, bData != FALSE ) ? TRUE : FALSE;
}

// TRUE when the sweep may start: no question is due, or the user answered Yes.
static BOOL ConfirmSweepStart ( CDataSetDoc * pThis, unsigned int sweep, BOOL bAllDocs, LPCSTR lpText, LPCSTR lpCaption, UINT uType )
{
	return ! SweepStartAsks ( pThis, sweep, bAllDocs ) || IDYES == GetColorApp () -> InMeasureMessageBox ( lpText, lpCaption, uType );
}

void CDataSetDoc::OnSimGrayscale() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::SimGrayScale, TRUE, (CString) (LPCTSTR)IDS_MEASUREGRAYSCALE_SIM, "Measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 0 );
}

void CDataSetDoc::OnSimGrayscaleAndColors() 
{
	if ( m_pGenerator -> CanDisplayGrayAndColorsSeries () )
	{
		if ( ConfirmSweepStart ( this, SweepConfirmRule::SimGrayScaleAndColors, TRUE, _S(IDS_MEASUREGRAYANDCOLORS), "Measure",MB_YESNO | MB_ICONQUESTION ) )
			PerformSimultaneousMeasures ( -3 );
	}
	else
	{
		CString	Msg;
		Msg.Format ( IDS_CANNOTMEASUREGRAYANDCOLORS, (LPCSTR) m_pGenerator -> GetName () );
		GetColorApp()->InMeasureMessageBox( Msg, "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnSimPrimaries() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::Primaries ( GetConfig () -> m_BWColorsToAdd ), TRUE, _S(IDS_MEASUREPRIMARIES_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( -1 );
}

void CDataSetDoc::OnSimSecondaries() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::Secondaries ( GetConfig () -> m_BWColorsToAdd ), TRUE, _S(IDS_MEASURESECONDARIES_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( -2 );
}

void CDataSetDoc::OnSimNearblack() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_NEARBLACK, TRUE, _S(IDS_MEASURENEARBLACK_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 1 );
}

void CDataSetDoc::OnSimNearwhite() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_NEARWHITE, TRUE, _S(IDS_MEASURENEARWHITE_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 2 );
}

void CDataSetDoc::OnSimSatRed() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_RED, TRUE, _S(IDS_MEASURESATRED_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 3 );
}

void CDataSetDoc::OnSimSatGreen() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_GREEN, TRUE, _S(IDS_MEASURESATGREEN_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 4 );
}

void CDataSetDoc::OnSimSatBlue() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_BLUE, TRUE, _S(IDS_MEASURESATBLUE_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 5 );
}

void CDataSetDoc::OnSimSatYellow() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_YELLOW, TRUE, _S(IDS_MEASURESATYELLOW_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 6 );
}

void CDataSetDoc::OnSimSatCyan() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_CYAN, TRUE, _S(IDS_MEASURESATCYAN_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 7 );
}

void CDataSetDoc::OnSimSatMagenta() 
{
	if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_MAGENTA, TRUE, _S(IDS_MEASURESATMAGENTA_SIM), "On measure",  MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( 8 );
}

void CDataSetDoc::OnSimSingleMeasurement() 
{
	// Asked whenever Confirm measures is on, as before: what a free measure
	// writes depends on the grid cell selected when it lands
	// (FreeMeasurementAppended: a primary or secondary, the white reference, the
	// on/off black, a near black/white or saturation step, the CC band), which no
	// sweep mask names.
	if ( ! GetConfig()->m_bConfirmMeasures || IDYES == GetColorApp()->InMeasureMessageBox( _S(IDS_MEASURESINGLE_SIM), "On measure", MB_YESNO | MB_ICONQUESTION ) )
		PerformSimultaneousMeasures ( -4 );
}

void CDataSetDoc::PerformSimultaneousMeasures ( int nMode )
{
	SyncCCTargets ();
	int				i, j;
	int				NbDocs = 0;
	int				nSteps = 0;
	int				nMaxSteps;
	double			GenIRE [ 256 ];
	BOOL			bIRE [ 256 ];
	LPARAM			lHint = UPD_EVERYTHING;
	BOOL			bOk = TRUE;
	BOOL			bEscape = FALSE;
	CDataSetDoc *	pDocs [ MAX_SIMULTANEOUS_MEASURES ];
	HANDLE			hEvents [ MAX_SIMULTANEOUS_MEASURES ];
	CDocEnumerator	docEnumerator;
	CDataSetDoc *	pDoc;
	CStringList		SensorList;
	CString			strId, strTmp;
	CString			Msg, Title;
	ColorRGBDisplay	GenColors [MAX_USER_CC_PATCH_SIZE];
	CGenerator::MeasureType	mType[MAX_USER_CC_PATCH_SIZE];

	double			dLuxValue;
	BOOL			bUseLuxValues = TRUE;
	double			measuredLux [MAX_USER_CC_PATCH_SIZE];
    double          gamma=(GetConfig()->m_useMeasuredGamma)?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef);
    MSG				message;

	BOOL (CMeasure::*pValidationFunc) ( BOOL, double * ) = NULL;
	
	memset ( hEvents, 0, sizeof ( hEvents ) );
	memset ( bIRE, 0, sizeof ( bIRE ) );

	switch ( nMode )
	{
		case 1:
			 nSteps = GetMeasure () -> GetNearBlackScaleSize ();
			 nMaxSteps = nSteps;
			 for ( i = 0; i < nSteps ; i ++ )
			 {
				// the near-black sweep's levels: 1% steps (2% in PQ) on the active grid
				GenIRE [ i ] = ArrayIndexToGrayLevel ( i * (GetConfig()->m_GammaOffsetType == 5 ? 2 : 1), 101, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
				GenColors [ i ] = ColorRGBDisplay(GenIRE[i]);
				mType [ i ] = CGenerator::MT_NEARBLACK;
			 }
			 pValidationFunc = &CMeasure::ValidateBackgroundNearBlack;
			 lHint = UPD_NEARBLACK;
			 break;

		case 2:
			 nSteps = GetMeasure () -> GetNearWhiteScaleSize ();
			 nMaxSteps = nSteps;
			 for ( i = 0; i < nSteps ; i ++ )
			 {
				// the near-white sweep's levels below the clip, on the active grid
				GenIRE [ i ] = ArrayIndexToGrayLevel ( GetMeasure()->m_NearWhiteClipCol-nSteps+i, 101, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
				GenColors [ i ] = ColorRGBDisplay(GenIRE[i]);
				mType [ i ] = CGenerator::MT_NEARWHITE;
			 }
			 pValidationFunc = &CMeasure::ValidateBackgroundNearWhite;
			 lHint = UPD_NEARWHITE;
			 break;

		case 3:
			 nSteps = GetMeasure () -> GetSaturationSize ();
			 nMaxSteps = nSteps;
			 mType [ 0 ] = CGenerator::MT_SAT_RED;
			 GenerateSaturationColors (GetColorReference(), GenColors, nSteps, true, false, false, GetConfig()->m_GammaOffsetType, GetMeasure()->GetActiveSatLevel(), GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
			 pValidationFunc = &CMeasure::ValidateBackgroundRedSatScale;
			 lHint = UPD_REDSAT;
			 break;

		case 4:
			 nSteps = GetMeasure () -> GetSaturationSize ();
			 nMaxSteps = nSteps;
			 mType [ 0 ] = CGenerator::MT_SAT_GREEN;
			 GenerateSaturationColors (GetColorReference(), GenColors, nSteps, false, true, false, GetConfig()->m_GammaOffsetType, GetMeasure()->GetActiveSatLevel(), GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			 pValidationFunc = &CMeasure::ValidateBackgroundGreenSatScale;
			 lHint = UPD_GREENSAT;
			 break;

		case 5:
			 nSteps = GetMeasure () -> GetSaturationSize ();
			 nMaxSteps = nSteps;
			 mType [ 0 ] = CGenerator::MT_SAT_BLUE;
			 GenerateSaturationColors (GetColorReference(), GenColors, nSteps, false, false, true, GetConfig()->m_GammaOffsetType, GetMeasure()->GetActiveSatLevel(), GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			 pValidationFunc = &CMeasure::ValidateBackgroundBlueSatScale;
			 lHint = UPD_BLUESAT;
			 break;

		case 6:
			 nSteps = GetMeasure () -> GetSaturationSize ();
			 nMaxSteps = nSteps;
			 mType [ 0 ] = CGenerator::MT_SAT_YELLOW;
			 GenerateSaturationColors (GetColorReference(), GenColors, nSteps, true, true, false, GetConfig()->m_GammaOffsetType, GetMeasure()->GetActiveSatLevel(), GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			 pValidationFunc = &CMeasure::ValidateBackgroundYellowSatScale;
			 lHint = UPD_YELLOWSAT;
			 break;

		case 7:
			 nSteps = GetMeasure () -> GetSaturationSize ();
			 nMaxSteps = nSteps;
			 mType [ 0 ] = CGenerator::MT_SAT_CYAN;
			 GenerateSaturationColors (GetColorReference(), GenColors, nSteps, false, true, true, GetConfig()->m_GammaOffsetType, GetMeasure()->GetActiveSatLevel(), GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			 pValidationFunc = &CMeasure::ValidateBackgroundCyanSatScale;
			 lHint = UPD_CYANSAT;
			 break;

		case 8:
			 nSteps = GetMeasure () -> GetSaturationSize ();
			 nMaxSteps = nSteps;
			 mType [ 0 ] = CGenerator::MT_SAT_MAGENTA;
			 GenerateSaturationColors (GetColorReference(), GenColors, nSteps, true, false, true, GetConfig()->m_GammaOffsetType, GetMeasure()->GetActiveSatLevel(), GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			 pValidationFunc = &CMeasure::ValidateBackgroundMagentaSatScale;
			 lHint = UPD_MAGENTASAT;
			 break;

		case 9:
			CGenerator::MeasureType nPattern;
			switch (GetConfig()->m_CCMode)
			{
				case MCD:
				 nPattern=CGenerator::MT_SAT_CC24_MCD;
				 break;
				case GCD:
				nPattern=CGenerator::MT_SAT_CC24_GCD;		
				 break;
				case CMC:
				nPattern=CGenerator::MT_SAT_CC24_GCD;		
				 break;
				case CMS:
				nPattern=CGenerator::MT_SAT_CC24_CMS;		
                nSteps = 19;
				 break;
				case CPS:
				nPattern=CGenerator::MT_SAT_CC24_CPS;		
                nSteps = 19;
				 break;
				case SKIN:
				nPattern=CGenerator::MT_SAT_CC24_GCD;		
				 break;
				case AXIS:
				nPattern=CGenerator::MT_SAT_CC24_GCD;		
				 break;
				case CCSG:
				nPattern=CGenerator::MT_SAT_CC24_CCSG;		
                nSteps = 96;
				 break;
                default:
    			 nSteps = 24;
			}
			 nMaxSteps = nSteps;
			 mType [ 0 ] = nPattern;
			 GenerateCC24Colors (GetColorReference(), GenColors, GetConfig()->m_CCMode, GetConfig()->m_GammaOffsetType, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			 pValidationFunc = &CMeasure::ValidateBackgroundCC24SatScale;
			 lHint = UPD_CC24SAT;
			 break;

		case -5:
		case -1:
			 mType [ 0 ] = CGenerator::MT_PRIMARY;
			 mType [ 1 ] = CGenerator::MT_PRIMARY;
			 mType [ 2 ] = CGenerator::MT_PRIMARY;
			 mType [ 3 ] = CGenerator::MT_PRIMARY;
			 mType [ 4 ] = CGenerator::MT_PRIMARY;
			 nSteps = ( 3 + GetConfig () -> m_BWColorsToAdd );
			 nMaxSteps = 5;
			 if ( nMode == -5 )
			 {
				// Sensor calibration: the display's native primaries, whatever the standard
				if ( nSteps < 4 )
					nSteps = 4;
				GenColors [ 0 ] = ColorRGBDisplay(100,0,0);		// red
				GenColors [ 1 ] = ColorRGBDisplay(0,100,0);		// green
				GenColors [ 2 ] = ColorRGBDisplay(0,0,100);		// blue
				GenColors [ 3 ] = ColorRGBDisplay(100,100,100);	// white (to control additivity)
				GenColors [ 4 ] = ColorRGBDisplay(0,0,0);			// black
			 }
			 else
			 {
				// the primaries sweep's patches, so the references apply
				ColorRGBDisplay	PatchColors [ 8 ];
				GetMeasure () -> BuildPrimarySecondaryColors ( m_pGenerator, PatchColors );
				GenColors [ 0 ] = PatchColors [ 0 ];
				GenColors [ 1 ] = PatchColors [ 1 ];
				GenColors [ 2 ] = PatchColors [ 2 ];
				GenColors [ 3 ] = PatchColors [ 6 ];
				GenColors [ 4 ] = PatchColors [ 7 ];
			 }
			 pValidationFunc = &CMeasure::ValidateBackgroundPrimaries;
			 lHint = UPD_PRIMARIES;
			 break;

		case -2:
			 mType [ 0 ] = CGenerator::MT_SECONDARY;
			 mType [ 1 ] = CGenerator::MT_SECONDARY;
			 mType [ 2 ] = CGenerator::MT_SECONDARY;
			 mType [ 3 ] = CGenerator::MT_SECONDARY;
			 mType [ 4 ] = CGenerator::MT_SECONDARY;
			 mType [ 5 ] = CGenerator::MT_SECONDARY;
			 mType [ 6 ] = CGenerator::MT_SECONDARY;
			 mType [ 7 ] = CGenerator::MT_SECONDARY;
			 nSteps = 6 + GetConfig () -> m_BWColorsToAdd;
			 nMaxSteps = 8;
			 // the secondaries sweep's patches: R, G, B, Y, C, M, white, black
			 GetMeasure () -> BuildPrimarySecondaryColors ( m_pGenerator, GenColors );
			 pValidationFunc = &CMeasure::ValidateBackgroundSecondaries;
			 lHint = UPD_SECONDARIES;
			 break;

		case -3:
			 nSteps = GetMeasure () -> GetGrayScaleSize ();
			 for (i = 0; i < nSteps ; i ++ )
			 {
				GenIRE [ i ] = GetMeasure () -> GetGrayPercent ( i, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
				bIRE [ i ] = GetMeasure () -> m_bIREScaleMode;
				GenColors [ i ] = ColorRGBDisplay(GenIRE[i]);
			 	mType [ i ] = CGenerator::MT_IRE;
			 }

			 {
				// the six colors of the grayscale-and-colors sweep
				ColorRGBDisplay	PatchColors [ 8 ];
				GetMeasure () -> BuildPrimarySecondaryColors ( m_pGenerator, PatchColors );
				for ( i = 0; i < 6 ; i ++ )
				{
					GenColors [ nSteps + i ] = PatchColors [ i ];
					mType [ nSteps + i ] = CGenerator::MT_SECONDARY;
				}
			 }
			 nSteps += 6;
			 nMaxSteps = nSteps;
			 pValidationFunc = &CMeasure::ValidateBackgroundGrayScaleAndColors;
			 lHint = UPD_GRAYSCALEANDCOLORS;
			 break;

		case -4:
			 nSteps = 1;
			 nMaxSteps = nSteps;
			 GenColors [ 0 ] = ( (CMainFrame *) ( AfxGetApp () -> m_pMainWnd ) ) ->m_wndTestColorWnd.GetTestColor ();
			 mType [ 0 ] = CGenerator::MT_UNKNOWN;
			 pValidationFunc = &CMeasure::ValidateBackgroundSingleMeasurement;
			 lHint = UPD_FREEMEASUREAPPENDED;

			 // Do not use luxmeter when performing free measurement
			 bUseLuxValues = FALSE;
			 break;

		case 0:
		default:
			 nSteps = GetMeasure () -> GetGrayScaleSize ();
			 nMaxSteps = nSteps;
			 for (i = 0; i < nSteps ; i ++ )
			 {
				GenIRE [ i ] = GetMeasure () -> GetGrayPercent ( i, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
				bIRE [ i ] = GetMeasure () -> m_bIREScaleMode;
				GenColors [ i ] = ColorRGBDisplay(GenIRE[i]);
 			 	mType [ i ] = CGenerator::MT_IRE;
			 }

			 pValidationFunc = &CMeasure::ValidateBackgroundGrayScale;
			 lHint = UPD_GRAYSCALE;
			 break;
	}

	StopBackgroundMeasures ();

	// Register current document as first in the list
	pDocs [ NbDocs ++ ] = this;
	m_pSensor -> GetUniqueIdentifier ( strId );
	SensorList.AddTail ( strId );

	if ( nMode == -5 )
	{
		// Calibration mode (1)
		// take only reference document as secondary document
		pDoc = GetDataRef ();
		if ( pDoc )
			pDocs [ NbDocs ++ ] = pDoc;
		else
		{
			GetColorApp()->InMeasureMessageBox( "Internal error" );
			return;
		}
	}
	else
	{
		while ( ( pDoc = (CDataSetDoc *) docEnumerator.Next () ) != NULL )
		{
			if ( pDoc != this )
			{
				pDoc -> m_pSensor -> GetUniqueIdentifier ( strId );
				if ( ! SensorList.Find ( strId ) )
				{
					if ( NbDocs < MAX_SIMULTANEOUS_MEASURES )
					{
						SensorList.AddTail ( strId );
						pDocs [ NbDocs ++ ] = pDoc;
					}
					else
					{
						bOk = FALSE;
						Msg.Format ( "Too many opened documents ! Cannot perform simultaneous measures on more than %d sensors.\nClose some documents then retry.", MAX_SIMULTANEOUS_MEASURES );
						Title.LoadString ( IDS_ERROR );
						GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
					}
				}
				else
				{
					bOk = FALSE;
					Msg.Format ( IDS_MANYDOCSUSESAMESENSOR, (LPCSTR) strId );
					Title.LoadString ( IDS_ERROR );
					GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
				}
			}
		}
	}
	
	// Ensure there is more than one opened document
	if ( bOk && NbDocs == 1 )
	{
		bOk = FALSE;
		Msg.LoadString ( IDS_ONLYONEDOC );
		Title.LoadString ( IDS_ERROR );
		GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
	}
	
	if ( bOk )
	{
		// Ok, we can perform simultaneous measures. 
		// Try to initialise all documents for simultaneous measures
		for ( i	= 0; bOk && i < NbDocs ; i ++ )
		{
			hEvents [ i ] = pDocs [ i ] -> m_measure.InitBackgroundMeasures ( pDocs [ i ] -> m_pSensor, nSteps );
			if ( hEvents [ i ] == NULL )
			{
				// Initialization failed
				bOk = FALSE;
				Msg.Format ( IDS_CANNOTINITDOC, (LPCSTR) pDocs [ i ] -> GetTitle () );
				Title.LoadString ( IDS_ERROR );
				GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);

				// Cancel background process on already initialized documents
				while ( ( --i ) >= 0 )
				{
					pDocs [ i ] -> m_measure.CancelBackgroundMeasures ();
					hEvents [ i ] = NULL;
				}
				break;
			}
		}
	}


	if ( bOk )
	{
		// All documents are ready for simultaneous measures. Let's go on with current document 
		CGenerator * pGenerator = m_pGenerator;
		
		// Initialize generator for the maximum steps possible (can be different from nSteps only for primary/secondary colors)
		if ( pGenerator -> Init ( nMaxSteps ) )
		{
			for ( i = 0 ; bOk && i < nSteps ; i++ )
			{
				BOOL bresult;
				if ((mType[i] == CGenerator::MT_IRE)||(mType[i] == CGenerator::MT_NEARBLACK)||(mType[i] == CGenerator::MT_NEARWHITE))
					bresult = pGenerator -> DisplayGray ( GenIRE [ i ], mType[i] );
				else
					bresult = pGenerator -> DisplayRGBColor ( GenColors [ i ] , mType[i] );
				if (bresult )
				{
					if ( m_measure.WaitForDynamicIris () )
					{
						// Operation cancelled at user request
						bOk = FALSE;
						bEscape = TRUE;
					}
					else
					{
						if ( bUseLuxValues )
							m_measure.StartLuxMeasure ();

						// Request background measure on all sensors at the same time
						for ( j = 0; j < NbDocs ; j ++ )
						{
							bOk &= pDocs [ j ] -> m_measure.BackgroundMeasureColor ( i, GenColors [ i ] );
							ASSERT ( bOk );
						}

						// Wait for all measures ended
						WaitForMultipleObjects ( NbDocs, hEvents, TRUE, INFINITE );
						
						if ( bUseLuxValues )
						{
							switch ( m_measure.GetLuxMeasure ( & dLuxValue ) )
							{
								case LUX_NOMEASURE:
									 bUseLuxValues = FALSE;
									 break;

								case LUX_OK:
									 measuredLux[i] = dLuxValue;
									 break;

								case LUX_CANCELED:
									 bEscape = TRUE;
									 break;
							}
						}
						// Check if user hit escape key
						while ( PeekMessage ( & message, NULL, WM_KEYDOWN, WM_KEYUP, TRUE ) )
						{
							if ( message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE )
							{
								// Operation cancelled at user request
								bOk = FALSE;
								bEscape = TRUE;
							}
						}
					}
				}
				else
				{
					// Generator error
					bOk = FALSE;
					break;
				}
			}

			pGenerator -> Release (-99);
		}

		if ( bOk )
		{
			// Validate results on all documents
			for ( i	= 0 ; i < NbDocs ; i ++ )
			{
				// Transfer background results in document results
				( pDocs [ i ] -> m_measure .* pValidationFunc ) ( bUseLuxValues, measuredLux );
				
				pDocs [ i ] -> SetModifiedFlag ( pDocs [ i ] -> m_measure.IsModified () );
			}

			for ( i	= 0 ; i < NbDocs ; i ++ )
			{
				// Update graphical views
				pDocs [ i ] -> UpdateAllViews ( NULL, lHint );
			}
			
			// Clear information window
			SetSelectedColor ( noDataColor );
			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls

		}
		else
		{
			// Operation failed.
			if ( bEscape )
			{
				Msg.LoadString ( IDS_MEASURESCANCELED );
				GetColorApp()->InMeasureMessageBox ( Msg, NULL, MB_OK | MB_ICONINFORMATION );
			}
			else
			{
				Title.LoadString ( IDS_ERROR );
				Msg.LoadString ( IDS_ANERROROCCURED );
				GetColorApp()->InMeasureMessageBox(Msg,Title,MB_ICONERROR | MB_OK);
			}

			// Cancel all background measures
			for ( i	= 0; i < NbDocs ; i ++ )
			{
				pDocs [ i ] -> m_measure.CancelBackgroundMeasures ();
			}
		}
	}
}

void CDataSetDoc::WaitKey(int Anim)
{
	WaitPatternKey(m_pGenerator, Anim);
}

void CDataSetDoc::WaitPatternKey(CGenerator * pGenerator, int Anim)
{
	BOOL	bKeyTyped = FALSE;
	MSG		Msg;
	bool	OFF = TRUE;
	
	while ( !bKeyTyped )
	{
		if (Anim != 0 && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) != DISPLAY_ccast)// && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) != DISPLAY_rPI) //on/off patterns
		{
			if (OFF)
			{
				switch (Anim)
				{
					case 1:
					pGenerator->DisplayClipLO();
					OFF = FALSE;
					break;
					case 2:
					pGenerator->DisplayClipHO();
					OFF = FALSE;
					break;
					case 3:
					pGenerator->DisplayNBO();
					OFF = FALSE;
					break;
				}
			Sleep(250);
			}
			else
			{
				switch (Anim)
				{
					case 1:
					pGenerator->DisplayClipL();
					OFF = TRUE;
					break;
					case 2:
					pGenerator->DisplayClipH();
					OFF = TRUE;
					break;
					case 3:
					pGenerator->DisplayNB();
					Sleep(1000);
					OFF = TRUE;
					break;
				}
			Sleep(500);
			}
		}
		
		while ( PeekMessage ( & Msg, NULL, WM_KEYDOWN, WM_MOUSELAST, TRUE ) )
		{

			if ( Msg.message == WM_KEYDOWN || Msg.message == WM_SYSKEYDOWN)
			{
				if ( Msg.wParam == VK_ESCAPE || Msg.wParam == VK_RETURN || Msg.wParam == VK_CONTROL || Msg.wParam == VK_MENU )
					bKeyTyped = TRUE;
			}
			else if ( Msg.message == WM_TIMER )
			{
				// Dispatch timer message to allow animation run
				DispatchMessage ( &Msg );
			}
		}
		Sleep(10);
	}
}

void CDataSetDoc::OnPatternAnimBlack() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns(FALSE) )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayAnimatedBlack();
				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
				m_pGenerator->Release();
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternAnimWhite() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns(FALSE) )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayAnimatedWhite();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
				m_pGenerator->Release();
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternGradient() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayGradient();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternRB() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayRB();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}
void CDataSetDoc::OnPatternRG() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayRG();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}
void CDataSetDoc::OnPatternGB() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayGB();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}
void CDataSetDoc::OnPatternRBd() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayRBd();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}
void CDataSetDoc::OnPatternRGd() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayRGd();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternGBd() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayGBd();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternLramp() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayLramp();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternGradient2() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayGradient2();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternGranger() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayGranger();
				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPattern80() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				m_pGenerator->Display80();
				WaitKey();
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTV() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTV();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTV2() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTV2();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternSharp() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplaySharp();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternClipH() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayClipH();
				WaitKey(2);
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternClipL() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayClipL();

				WaitKey(1);
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternSpectrum() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplaySpectrum();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternSramp() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplaySramp();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternVSMPTE() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
		if (CheckVideoLevel())
		{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayVSMPTE();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
		}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternEramp() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayEramp();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTC0() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTC0();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTC1() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTC1();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTC2() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTC2();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTC3() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTC3();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTC4() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTC4();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTC5() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTC5();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternBN() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns(TRUE) )
	{
		if (CheckVideoLevel())
		{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayBN();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
		}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternDR0() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayDR0();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternDR1() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayDR1();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternDR2() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayDR2();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternAlign() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayAlign();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternAlign2() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayAlign2();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternUser1() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayUser1();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternUser2() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayUser2();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternUser3() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayUser3();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternUser4() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayUser4();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternUser5() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayUser5();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternUser6() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{

			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );
				m_pGenerator->DisplayUser6();
				WaitKey();
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
			
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternTestimg() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayTestimg();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternISO12233() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
		if (CheckVideoLevel())
		{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayISO12233();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
		}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternNB() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayNB();
				WaitKey(3);
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternBBCHD() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
		if (CheckVideoLevel())
		{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayBBCHD();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
		}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternZONE() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayZONE();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}
void CDataSetDoc::OnPatternCROSSd() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayCROSSd();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternCROSSl() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (m_pGenerator->Init())
			{
				AfxGetMainWnd () -> EnableWindow ( FALSE );

				m_pGenerator->DisplayCROSSl();

				WaitKey();
			
				AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
				AfxGetMainWnd () -> BringWindowToTop ( );
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnPatternPM5644() 
{

	if ( m_pGenerator -> CanDisplayAnimatedPatterns() )
	{
			if (CheckVideoLevel())
			{
				if (m_pGenerator->Init())
				{
					AfxGetMainWnd () -> EnableWindow ( FALSE );

					m_pGenerator->DisplayPM5644();

					WaitKey();
			
					AfxGetMainWnd () -> EnableWindow ( TRUE );
					m_pGenerator->Release(-99);
					AfxGetMainWnd () -> BringWindowToTop ( );
				}
			}
	}
	else
	{
		GetColorApp()->InMeasureMessageBox( _S(IDS_CANNOTDISPLAYANIMATION), "On measure", MB_OK | MB_ICONEXCLAMATION );
	}
}

void CDataSetDoc::OnSingleMeasurement()
{
	AddMeasurement();
}

void CDataSetDoc::OnContinuousMeasurement()
{
	if ( g_pDataDocRunningThread && g_pDataDocRunningThread != this )
	{
		// Another document uses background thread: stop it before starting our background thread.
		StopBackgroundMeasures ();
	}
	
	if ( g_pDataDocRunningThread )
	{
		StopBackgroundMeasures ();
		GetConfig()->m_isSettling = Settling;
	}
	else
	{
		m_nPat = 0;
		Settling=GetConfig()->m_isSettling;
		GetConfig()->m_isSettling = FALSE;
		StartBackgroundMeasures ( this );
	}
}

void CDataSetDoc::OnUpdateContinuousMeasurement(CCmdUI* pCmdUI) 
{
	// TODO: Add your command update UI handler code here
	int		iImage;
	UINT	nID, nStyle;
	BOOL	bRunning = ( g_pDataDocRunningThread && g_pDataDocRunningThread == this ); 
	
	pCmdUI -> SetCheck ( bRunning ); 

	CToolBar* pToolBar = (CToolBar*) pCmdUI -> m_pOther;
	if ( pToolBar && pToolBar -> m_hWnd )
	{
		pToolBar -> GetButtonInfo ( pCmdUI -> m_nIndex, nID, nStyle, iImage );
		{ CNewToolBar * pNewTB = DYNAMIC_DOWNCAST ( CNewToolBar, pToolBar ); if ( ! ( pNewTB && pNewTB -> SetContinuousMeasuringIcon ( bRunning ) ) ) pToolBar -> SetButtonInfo ( pCmdUI -> m_nIndex, nID, nStyle, bRunning ? 6: 5 ); }
	}
}

bool CDataSetDoc::ComputeGammaAndOffset(double * Gamma, double * Offset, int ColorSpace,int ColorIndex,int Size, bool m_bBT1886)
{
	// The gray sweep, slot for slot: point i is GetGray ( i ) at
	// GetGrayReadingProp ( i ), so the fit is the one this function always made.
	GrayRamp ramp;
	BuildSweepGrayRamp ( GetMeasure () -> GetGraySeriesView ( GRAY_SERIES_GRAYSCALE ), & ramp );
	if ( (int) ramp.points.size () > Size )
		ramp.points.resize ( Size > 0 ? Size : 0 );
	return ComputeRampGammaAndOffset ( ramp, GetMeasure () -> GetGrayScaleWhite (), GetMeasure () -> GetGrayScaleBlack (), GetMeasure () -> HoldsGrayScaleBlack (),
	                                   Gamma, Offset, ColorSpace, ColorIndex, m_bBT1886 );
}

bool CDataSetDoc::ComputeGammaAndOffset(const GrayRamp & ramp, double * Gamma, double * Offset, int ColorSpace, int ColorIndex, bool m_bBT1886)
{
	return ComputeRampGammaAndOffset ( ramp, GetMeasure () -> GetGrayGraphWhite ( ramp ), GetMeasure () -> GetGrayGraphBlack ( ramp ), GetMeasure () -> HoldsGrayGraphBlack ( ramp ),
	                                   Gamma, Offset, ColorSpace, ColorIndex, m_bBT1886 );
}

bool CDataSetDoc::ComputeRampGammaAndOffset(const GrayRamp & ramp, const CColor & fitWhite, const CColor & fitBlack, bool holdsBlack, double * Gamma, double * Offset, int ColorSpace, int ColorIndex, bool m_bBT1886)
{
	const int Size = (int) ramp.points.size ();
	int		nConfigOffsetType = GetConfig() -> m_GammaOffsetType;
	int		nLumCurveMode = GetConfig () -> m_nLuminanceCurveMode;
	double	blacklvl, whitelvl, graylvl, Offset_opt, Gamma_opt;
	BOOL	bIRE = GetMeasure () -> m_bIREScaleMode;

	// The offset the configuration sets (never fitted): every return carries it.
	const double configuredOffset = FailedReadingRule::ConfiguredGammaOffset ( nConfigOffsetType, GetConfig()->m_colorStandard == sRGB, GetConfig() -> m_manualGOffset );
	// fitWhite / fitBlack: the ramp's white and black, fetched once by the caller
	// A black the fit does not have (GetGrayScaleBlack holds no reading: the
	// 0% slot failed and the on/off black is the constructor's placeholder)
	// never enters a fit that reads it: only the relative offset does
	// (FailedReadingRule.h). Every other type fits as usual. The user's black
	// override is a reading at any value (CMeasure::HoldsGrayScaleBlack, the same
	// test the black-compensation targets use on the same black).
	if ( FailedReadingRule::GammaFitNoBlack ( holdsBlack, nConfigOffsetType, configuredOffset, Gamma, Offset ) )
		return false;
	bool bFit = false;

	double * lumlvl = new double [ Size ];
	double * valx = new double [ Size ];
	double * tmpx = new double [ Size ];

	if (ColorSpace == 0) 
	{
		blacklvl=fitBlack.GetRGBValue((GetColorReference()))[ColorIndex];
		whitelvl=fitWhite.GetRGBValue((GetColorReference()))[ColorIndex];
	}
	else if (ColorSpace == 1) 
	{
		blacklvl=fitBlack.GetLuxOrLumaValue(GetConfig () -> m_nLuminanceCurveMode);
		whitelvl=fitWhite.GetLuxOrLumaValue(GetConfig () -> m_nLuminanceCurveMode);
	}
	else if (ColorSpace == 2) 
	{
		blacklvl=fitBlack.GetLuxValue();
		whitelvl=fitWhite.GetLuxValue();
	}
	else
	{
		// ColorSpace == 3: special mode to display in main view
		if ( nLumCurveMode > 0 )
		{
			// When luxmeter values are authorized in curves, use preference for contrast/delta luminance
			blacklvl=fitBlack.GetPreferedLuxValue(GetConfig () -> m_bPreferLuxmeter);
			whitelvl=fitWhite.GetPreferedLuxValue(GetConfig () -> m_bPreferLuxmeter);
		}
		else
		{
			// Use only colorimeter values
			blacklvl=fitBlack.GetLuminance();
			whitelvl=fitWhite.GetLuminance();
		}
	}

	if ( nConfigOffsetType == 1 )
		whitelvl = whitelvl - blacklvl;

	for (int i=0; i<Size; i++)
	{	
		if (ColorSpace == 0)
			graylvl=ramp.points[i].reading.GetRGBValue((GetColorReference()))[ColorIndex];
		else if (ColorSpace == 1)
			graylvl=ramp.points[i].reading.GetLuxOrLumaValue(GetConfig () -> m_nLuminanceCurveMode);
		else if (ColorSpace == 2)
			graylvl=ramp.points[i].reading.GetLuxValue();
		else
		{
			if ( nLumCurveMode > 0 )
				graylvl=ramp.points[i].reading.GetPreferedLuxValue(GetConfig () -> m_bPreferLuxmeter);
			else
				graylvl=ramp.points[i].reading.GetLuminance();
		}

		if ( nConfigOffsetType == 1 )
			graylvl = graylvl - blacklvl;
		lumlvl[i] = graylvl/whitelvl;
	}

	if ( nConfigOffsetType == 1 )
		blacklvl = 0;


	Gamma_opt = 1.0;
	Offset_opt = configuredOffset;

			
	if ((Size > 2) && (whitelvl > 0))
	{
		// Offset_opt is the configured offset (ConfiguredGammaOffset, above): the
		// table that stood here gave the same value for every type.
			double v;

			for (int i=0; i<Size; i++)
			{
				// Point i at its stamped drive, else its nominal level (the sweep:
				// slot i on the current grid, GetGrayReadingProp).
				v = ramp.points[i].prop;
				valx[i]=(v+Offset_opt)/(1.0+Offset_opt);
			}

			// The mean of the per-point gamma over the points that have light
			// (FailedReadingRule::MeanPointGamma, which T50 checks); no point with
			// light is no fit.
			auto pointGamma = [&] ( int i ) -> double
			{
				int mode = GetConfig()->m_GammaOffsetType;
				if (GetConfig()->m_colorStandard == sRGB) mode = 99;
				if (m_bBT1886 || mode > 5)
					return log(getL_EOTF(valx[i], fitWhite, fitBlack, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1))/log(valx[i]);
				if (mode == 5)
					return log(getL_EOTF(valx[i], fitWhite, fitBlack, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) / 100.)/log(valx[i]);
				return log(lumlvl[i])/log(valx[i]);
			};
			// A list's black and white are not its first and last points (it can hold
			// grays below 0% and above 100%, or neither end at all): its fit takes the
			// grays strictly between them, by value (GrayRampFitsPoint).
			if ( ramp.source == GRAY_RAMP_LIST )
				bFit = FailedReadingRule::MeanPointGammaOver ( Size, lumlvl, [&] ( int i ) { return GrayRampFitsPoint ( ramp, i ); }, pointGamma, & Gamma_opt );
			else
				bFit = FailedReadingRule::MeanPointGamma ( Size, lumlvl, pointGamma, & Gamma_opt );
			if ( ! bFit )
				Gamma_opt = FailedReadingRule::NoFitGamma;
	}
	*Offset = Offset_opt;
	*Gamma = Gamma_opt;

	delete[] lumlvl;
	delete[] valx;
	delete[] tmpx;
	return bFit;
}

bool CDataSetDoc::CheckVideoLevel()
{
	return CheckPatternVideoLevel(m_pGenerator);
}

bool CDataSetDoc::CheckPatternVideoLevel(CGenerator * pGenerator)
{
	if ( !pGenerator->m_b16_235 && GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE) != DISPLAY_ccast )
	{
		if (IDYES == GetColorApp()->InMeasureMessageBox( "Caution, pattern is designed for video level output\nand you have selected full range. Continue?", "Pattern display", MB_ICONQUESTION | MB_YESNO ) )
			return TRUE;
		else
			return FALSE;
	}
	else
		return TRUE;
}

void CDataSetDoc::OnBkgndMeasureReady()
{
	POSITION	pos;
	CColor *	pMeasurement;
	
	g_bInsideBkgndRefresh = TRUE;

	if ( g_hThread && ! g_bTerminateThread && this == g_pDataDocRunningThread )
	{
		EnterCriticalSection ( & g_CritSec );
		pos = g_MeasuredColorList.GetHeadPosition ();
		// The document's first view is its CMainView (the only view class in
		// the doc template); it is the same for every queued reading, so fetch
		// it once. Advancing a view iterator per reading ran out after the
		// first and broke out, leaving the rest neither appended nor freed.
		POSITION pos2 = g_pDataDocRunningThread -> GetFirstViewPosition ();
		CView *pView = g_pDataDocRunningThread -> GetNextView ( pos2 );
		
		while ( pos )
		{
			pMeasurement = ( CColor * ) g_MeasuredColorList.GetNext ( pos );

			if ( pView )
			{
				int m_d = ((CMainView*)pView)->m_displayMode;
				int last_minCol = ((CMainView*)pView)->last_minCol;

				m_measure.AppendMeasurements(*pMeasurement, m_d, last_minCol );
				SetModifiedFlag(m_measure.IsModified());

				SetSelectedColor ( *pMeasurement );
				UpdateAllViews(NULL,UPD_FREEMEASUREAPPENDED,this);
			}

			delete pMeasurement;
		}
		g_MeasuredColorList.RemoveAll ();
		LeaveCriticalSection ( & g_CritSec );
//		(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	}

	g_bInsideBkgndRefresh = FALSE;
}

void CDataSetDoc::OnMeasureDefinescale()
{
	CScaleSizes dlg ( this );

	dlg.DoModal ();
}

void CDataSetDoc::OnMeasureOpenPatchList()
{
	if ( IsMeasureSweepActive () )
		return;
	CString strFilter;
	strFilter.LoadString ( IDS_PATCHLIST_FILTER );
	CFileDialog dlg ( TRUE, "csv", NULL, OFN_HIDEREADONLY | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR, strFilter );
	if ( dlg.DoModal () == IDOK )
		ImportUserPatchSetFile ( dlg.GetPathName () );
}

bool CDataSetDoc::ImportUserPatchSetFile(LPCTSTR path)
{
	std::vector<CsvPatchRow> rows;
	int bits = 8, range = CSV_RANGE_NONE;
	int nRows = ReadCsvPatchRows ( CString ( path ), rows, MAX_USER_CC_PATCH_SIZE, &bits, &range );
	if ( nRows <= 0 )
	{
		CString fmt, msg;
		fmt.LoadString ( nRows == 0 ? IDS_CSV_NO_ROWS : IDS_CSV_FILE_NOT_FOUND );	// -1 = could not open
		msg.Format ( fmt, path );
		AfxMessageBox ( msg, MB_OK | MB_ICONWARNING );
		return false;
	}

	// A document that measured legacy USER data before any set was loaded gets
	// that data wrapped into a set first, so opening a file can never discard it.
	m_measure.MigrateLegacyUserBand ();

	CString cPath ( path );
	std::string base = CsvSetNameFromPath ( path );

	// Re-opening a set: same name with every row still driving the same code, at
	// the same depth and range, refreshes the definition in place and keeps the
	// measures (the iterate-on-the-CSV workflow, renamed patches included). Any
	// other change would leave readings under a definition that did not produce
	// them, so it becomes a separate entry under a suffixed name. Measurements
	// are never discarded.
	int existing = -1;
	for ( int i = 0; i < m_measure.GetUserPatchSetCount (); i++ )
		if ( _stricmp ( m_measure.GetUserPatchSet ( i )->name.c_str (), base.c_str () ) == 0 )
		{
			existing = i;
			break;
		}
	bool bRefresh = false;
	if ( existing >= 0 )
	{
		const CUserPatchSet * pOld = m_measure.GetUserPatchSet ( existing );
		bRefresh = ( pOld->bits == bits && pOld->range == range && CsvPatchCodesMatch ( pOld->rows, rows ) );
	}

	// A document holds at most kMaxUserPatchSets sets; the reader refuses more.
	if ( ! bRefresh && m_measure.GetUserPatchSetCount () >= kMaxUserPatchSets )
	{
		CString fmt, msg;
		fmt.LoadString ( IDS_PATCHSETS_TOO_MANY );
		msg.Format ( fmt, kMaxUserPatchSets );
		AfxMessageBox ( msg, MB_OK | MB_ICONWARNING );
		return false;
	}

	// Refuse a list the document could not save once it is measured: the
	// CMeasure trailer is capped at kMaxExtensionBytes (ArchiveExtension.h).
	{
		CUserPatchSet candidate;
		if ( bRefresh )
			candidate = *m_measure.GetUserPatchSet ( existing );
		candidate.srcPath = (LPCTSTR)cPath;
		candidate.bits = bits;
		candidate.range = range;
		candidate.rows = rows;
		ULONGLONG need = m_measure.ProjectedUserPatchSetTrailerBytes ( candidate, bRefresh ? existing : -1 );
		if ( need > kMaxExtensionBytes )
		{
			CString fmt, msg;
			fmt.LoadString ( IDS_PATCHSETS_TOO_LARGE );
			msg.Format ( fmt, (int) ( kMaxExtensionBytes / ( 1024 * 1024 ) ) );
			AfxMessageBox ( msg, MB_OK | MB_ICONWARNING );
			return false;
		}
	}

	int idx;
	if ( bRefresh )
	{
		CUserPatchSet * pSet = m_measure.GetUserPatchSet ( existing );
		pSet->srcPath = (LPCTSTR)cPath;
		pSet->bits = bits;
		pSet->range = range;
		pSet->rows = rows;
		idx = existing;
	}
	else
	{
		std::string name = base;
		for ( int suffix = 2; ; suffix++ )
		{
			bool taken = false;
			for ( int i = 0; i < m_measure.GetUserPatchSetCount () && !taken; i++ )
				taken = ( _stricmp ( m_measure.GetUserPatchSet ( i )->name.c_str (), name.c_str () ) == 0 );
			if ( !taken )
				break;
			char buf[32];
			sprintf_s ( buf, " (%d)", suffix );
			name = base + buf;
		}
		CUserPatchSet set;
		set.name = name;
		set.srcPath = (LPCTSTR)cPath;
		set.bits = bits;
		set.range = range;
		set.rows = rows;
		set.measures.assign ( rows.size (), noDataColor );
		idx = m_measure.AddUserPatchSet ( set );
	}

	SwitchUserPatchSet ( idx );
	return true;
}

// The CC target cache and the USER drive override are process-wide, and the
// document that last filled them need not be this one: a sweep on another
// document may have refused to let an activation refresh them. So every path
// that drives or stamps USER patches fills them first, from this document's own
// set rather than through the MDI walk - a queued run such as the Full Tilt
// sequence can reach its CC sweep with another document in front. Never mid-sweep:
// the running sweep stamps its readings from the cache.
void CDataSetDoc::SyncCCTargets()
{
	if ( GetConfig () -> m_CCMode == USER && ! IsMeasureSweepActive () )
		GetConfig () -> GetCColorsFrom ( m_measure.GetActiveUserPatchSet () );
}

void CDataSetDoc::SwitchUserPatchSet(int idx)
{
	if ( IsMeasureSweepActive () )
		return;	// no set changes mid-sweep (same guard as the CC-set combo)
	m_measure.ActivateUserPatchSet ( idx );	// no-op when already active

	// The mode-11 combo's CC-set switch recipe (CMainView::OnSelchangeComboSteps),
	// run unconditionally so a refreshed definition also propagates when the
	// index did not change.
	GetConfig () -> m_CCMode = USER;
	GetConfig () -> m_referencesPropertiesPage.m_CCMode = USER;	// keep the dialog's DDX var in sync
	GuardCCModeOutputRange ( USER );	// set-aware: reads the active set's declared range
	GetConfig () -> WriteProfileInt ( "References", "CCMode", USER );
	GetConfig () -> GetCColors ();	// refill the target cache + drive override from the set
	SetModifiedFlag ();
	UpdateAllViews ( NULL, UPD_EVERYTHING );
}

void CDataSetDoc::OnMeasureGrayscale() 
{
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints = GetMeasure () -> GetGrayScaleSize ();
	
	MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

	Msg.LoadString ( IDS_RUNGRAYSCALEON );
	TmpStr.Format ( " %d ", nNbPoints );
	Msg += TmpStr + MsgQueue;
	if ( ConfirmSweepStart ( this, SweepConfirmRule::GrayScale, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
	{
		MeasureGrayScale();

//		SetSelectedColor ( noDataColor );
//		(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	}
}

void CDataSetDoc::OnUpdateMeasureGrayscale(CCmdUI* pCmdUI) 
{
	// TODO: Add your command update UI handler code here
	
}

void CDataSetDoc::OnMeasurePrimaries() 
{
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();

	if (!m_YWhite && (GetConfig()->m_colorStandard == HDTVa || GetConfig()->m_colorStandard == HDTVb || GetConfig()->m_colorStandard == UHDTV3 || GetConfig()->m_colorStandard == UHDTV4) && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else
	{
		if ( ConfirmSweepStart ( this, SweepConfirmRule::Primaries ( GetConfig () -> m_BWColorsToAdd ), FALSE, _S(IDS_RUNPRIMARIES), "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasurePrimaries();
		
//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasurePrimaries(CCmdUI* pCmdUI) 
{
	// TODO: Add your command update UI handler code here
	
}

void CDataSetDoc::OnMeasureSecondaries() 
{
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	if (!m_YWhite && (GetConfig()->m_colorStandard == HDTVa || GetConfig()->m_colorStandard == HDTVb || GetConfig()->m_colorStandard == UHDTV3 || GetConfig()->m_colorStandard == UHDTV4) && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else
	{
		if ( ConfirmSweepStart ( this, SweepConfirmRule::Secondaries ( GetConfig () -> m_BWColorsToAdd ), FALSE, _S(IDS_RUNSECONDARIES), "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureSecondaries();
		
//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSecondaries(CCmdUI* pCmdUI) 
{
	// TODO: Add your command update UI handler code here
	
}


void CDataSetDoc::OnMeasureNearblack() 
{
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints = GetMeasure () -> GetNearBlackScaleSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else
    {
    	MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

    	Msg.LoadString ( IDS_RUNNEARBLACKON );
	    TmpStr.Format ( " %d ", nNbPoints );
	    Msg += TmpStr + MsgQueue;
	    if ( ConfirmSweepStart ( this, SweepConfirmRule::S_NEARBLACK, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
	    {
		    MeasureNearBlackScale();

//    		SetSelectedColor ( noDataColor );
//	    	(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	    }
    }
}

void CDataSetDoc::OnUpdateMeasureNearblack(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_NEARBLACK, GetMeasure () -> GetNearBlackScaleSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureNearwhite() 
{
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints = GetMeasure () -> GetNearWhiteScaleSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else
    {
    	MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

    	Msg.LoadString ( IDS_RUNNEARWHITEON );
	    TmpStr.Format ( " %d ", nNbPoints );
	    Msg += TmpStr + MsgQueue;
	    if ( ConfirmSweepStart ( this, SweepConfirmRule::S_NEARWHITE, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
	    {
		    MeasureNearWhiteScale();

//    		SetSelectedColor ( noDataColor );
//	    	(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	    }
    }
}

void CDataSetDoc::OnUpdateMeasureNearwhite(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_NEARWHITE, GetMeasure () -> GetNearWhiteScaleSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureSatRed() 
{
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints = GetMeasure () -> GetSaturationSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNSATREDON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_RED, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureRedSatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatRed(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_RED, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureSatGreen() 
{
	CString	Msg, MsgQueue, TmpStr;

	int		nNbPoints = GetMeasure () -> GetSaturationSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNSATGREENON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_GREEN, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureGreenSatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatGreen(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_GREEN, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureSatBlue() 
{
	CString	Msg, MsgQueue, TmpStr;

	int		nNbPoints = GetMeasure () -> GetSaturationSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNSATBLUEON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_BLUE, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureBlueSatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatBlue(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_BLUE, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureSatYellow() 
{
	CString	Msg, MsgQueue, TmpStr;

	int		nNbPoints = GetMeasure () -> GetSaturationSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNSATYELLOWON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_YELLOW, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureYellowSatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatYellow(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_YELLOW, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureSatCyan() 
{
	CString	Msg, MsgQueue, TmpStr;

	int		nNbPoints = GetMeasure () -> GetSaturationSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNSATCYANON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_CYAN, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureCyanSatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatCyan(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_CYAN, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureSatMagenta() 
{
	CString	Msg, MsgQueue, TmpStr;

	int		nNbPoints = GetMeasure () -> GetSaturationSize ();
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNSATMAGENTAON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_SAT_MAGENTA, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureMagentaSatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnMeasureSatCC24() 
{
	CString	Msg, MsgQueue, TmpStr;

	SyncCCTargets ();	// the prompt quotes the patch count
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);
	int		nNbPoints = (GetConfig()->m_CCMode==CCSG?96:isExtPat?GetConfig()->GetCColorsSize():(GetConfig()->m_CCMode==AXIS?71:24));
	if (GetConfig()->m_CCMode==CMS || GetConfig()->m_CCMode==CPS)
		nNbPoints = 19;
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );
		
		Msg.LoadString ( IDS_RUNSATCC24ON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::S_CC24, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureCC24SatScale();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatMagenta(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_MAGENTA, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnUpdateMeasureSatCC24(CCmdUI* pCmdUI) 
{
	CGenerator::MeasureType nPattern = CGenerator::MT_UNKNOWN;
	switch (GetConfig()->m_CCMode)
	{
	case MCD:
		 nPattern=CGenerator::MT_SAT_CC24_MCD;
		 break;
	case GCD:
		 nPattern=CGenerator::MT_SAT_CC24_GCD;		
		 break;
	case CMC:
		 nPattern=CGenerator::MT_SAT_CC24_GCD;		
		 break;
	case CMS:
		 nPattern=CGenerator::MT_SAT_CC24_CMS;		
		 break;
	case CPS:
		 nPattern=CGenerator::MT_SAT_CC24_CPS;		
		 break;
	case SKIN:
		 nPattern=CGenerator::MT_SAT_CC24_GCD;		
		 break;
	case AXIS:
		 nPattern=CGenerator::MT_SAT_CC24_GCD;		
		 break;
	case CCSG:
		 nPattern=CGenerator::MT_SAT_CC24_CCSG;		
		 break;
	}

	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( nPattern, (nPattern<16?24:(nPattern==16?96:MAX_USER_CC_PATCH_SIZE)), TRUE ) );
}

void CDataSetDoc::OnMeasureContrast() 
{
	CString	Msg;
	
	Msg.LoadString ( IDS_RUNCONTRAST );
	if ( ConfirmSweepStart ( this, SweepConfirmRule::Contrast ( m_pGenerator -> CanDisplayAnsiBWRects () != FALSE ), FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
	{
		MeasureContrast();

//		SetSelectedColor ( noDataColor );
//		(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	}
}

void CDataSetDoc::OnUpdateMeasureContrast(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( TRUE );
}

void CDataSetDoc::OnMeasureSatAll() 
{
	CString	Msg, MsgQueue, TmpStr;

	SyncCCTargets ();	// the prompt quotes the patch count
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);
    
	int		nNbPoints = (GetMeasure () -> GetSaturationSize ()) * 6 + (GetConfig()->m_CCMode==CCSG?96:isExtPat?GetConfig()->GetCColorsSize():(GetConfig()->m_CCMode==AXIS?71:24));
	if (GetConfig()->m_CCMode==CMS || GetConfig()->m_CCMode==CPS)
		nNbPoints = GetMeasure () -> GetSaturationSize () * 6 + 19;
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNALLSATON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::AllSaturations, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasureAllSaturationScales();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatAll(CCmdUI* pCmdUI)
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_ALL, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

// Configured stimulus-capture levels as fractions 0..1 (empty list -> 100% only),
// derived from the shared percent parser GetSatStimLevelPercents.
static void ParseSatStimLevels(std::vector<double> & levels)
{
	std::vector<int> pcts;
	GetSatStimLevelPercents ( pcts );
	levels.clear ();
	for ( size_t k = 0; k < pcts.size (); k++ )
		levels.push_back ( (double) pcts[k] / 100.0 );
	if ( levels.empty () )
		levels.push_back ( 1.0 );
}

void CDataSetDoc::OnMeasureSatAllLevels()
{
	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this);

	std::vector<double> levels;
	ParseSatStimLevels ( levels );

	CString	Msg, fmt, Title;
	fmt.LoadString ( IDS_ALLLEVELS_CONFIRM );
	Msg.Format ( fmt, (int) levels.size (), (int) levels.size () * 6 * GetMeasure () -> GetSaturationSize () );
	Title.LoadString ( IDS_ALLLEVELS_TITLE );
	if ( GetColorApp()->InMeasureMessageBox ( Msg, Title, MB_ICONQUESTION | MB_YESNO ) != IDYES )
		return;

	for ( size_t k = 0; k < levels.size (); k++ )
	{
		m_measure.BindSatLevel ( levels[k] );
		UpdateAllViews ( NULL, UPD_ALLSATURATIONS );	// views track the level being captured

		if ( ! m_measure.MeasurePrimarySecondarySaturationScales ( m_pSensor, m_pGenerator, FALSE, this ) )
			break;	// aborted or failed: keep the levels already measured

		SetModifiedFlag ( m_measure.IsModified () );
		UpdateAllViews ( NULL, UPD_ALLSATURATIONS );
	}
}

void CDataSetDoc::OnUpdateMeasureSatAllLevels(CCmdUI* pCmdUI)
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_ALL, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

// Measure a single hue's saturation sweep at every configured stimulus level.
// hue: 0=Red 1=Green 2=Blue 3=Yellow 4=Cyan 5=Magenta (matches sat grid modes 5-10).
void CDataSetDoc::MeasureSatColorAllLevels(int hue)
{
	if ( hue < 0 || hue > 5 )
		return;

	StopBackgroundMeasures ();
	MeasureButtonStopScope _btn(this, true);

	std::vector<double> levels;
	ParseSatStimLevels ( levels );

	CString	Msg, fmt, Title;
	fmt.LoadString ( IDS_ALLLEVELS_HUE_CONFIRM );
	Msg.Format ( fmt, (int) levels.size (), (int) levels.size () * GetMeasure () -> GetSaturationSize () );
	Title.LoadString ( IDS_ALLLEVELS_TITLE );
	if ( GetColorApp()->InMeasureMessageBox ( Msg, Title, MB_ICONQUESTION | MB_YESNO ) != IDYES )
		return;

	for ( size_t k = 0; k < levels.size (); k++ )
	{
		m_measure.BindSatLevel ( levels[k] );
		UpdateAllViews ( NULL, UPD_ALLSATURATIONS );	// views track the level being captured

		BOOL ok = FALSE;
		switch ( hue )
		{
			case 0: ok = m_measure.MeasureRedSatScale     ( m_pSensor, m_pGenerator, this ); break;
			case 1: ok = m_measure.MeasureGreenSatScale   ( m_pSensor, m_pGenerator, this ); break;
			case 2: ok = m_measure.MeasureBlueSatScale    ( m_pSensor, m_pGenerator, this ); break;
			case 3: ok = m_measure.MeasureYellowSatScale  ( m_pSensor, m_pGenerator, this ); break;
			case 4: ok = m_measure.MeasureCyanSatScale    ( m_pSensor, m_pGenerator, this ); break;
			case 5: ok = m_measure.MeasureMagentaSatScale ( m_pSensor, m_pGenerator, this ); break;
		}
		if ( ! ok )
			break;	// aborted or failed: keep the levels already measured

		SetModifiedFlag ( m_measure.IsModified () );
		UpdateAllViews ( NULL, UPD_ALLSATURATIONS );
	}
}

void CDataSetDoc::OnMeasureGrayscaleColors() 
{
	// TODO: Add your command handler code here
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints = GetMeasure () -> GetGrayScaleSize () + 6 ;
	
	MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

	Msg.LoadString ( IDS_MEASUREGRAYANDCOLORSON );
	TmpStr.Format ( " %d ", nNbPoints );
	Msg += TmpStr + MsgQueue;
	if ( ConfirmSweepStart ( this, SweepConfirmRule::GrayScaleAndColors ( GetConfig () -> m_BWColorsToAdd ), FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
	{
		MeasureGrayScaleAndColors();

//		SetSelectedColor ( noDataColor );
//		(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
	}
	
}

void CDataSetDoc::OnUpdateMeasureGrayscaleColors(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayGrayAndColorsSeries () );
}

void CDataSetDoc::OnMeasureSatPrimaries() 
{
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints =( GetMeasure () -> GetSaturationSize () ) * 3;
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNPRIMSATON );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::PrimarySaturations, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasurePrimarySaturationScales();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnMeasureSatPrimariesSecondaries() 
{
	CString	Msg, MsgQueue, TmpStr;
	int		nNbPoints =( GetMeasure () -> GetSaturationSize () ) * 6;
	int		nCount = GetMeasure () -> GetGrayScaleSize ();
    bool m_YWhite =  GetMeasure () -> GetGray ( nCount - 1 ).isValid();
	bool m_bPrimeWhite = GetMeasure()->GetPrimeWhite().isValid();

	if (!m_YWhite && GetConfig()->m_GammaOffsetType == 4)
		GetColorApp()->InMeasureMessageBox("Please run the grayscale measures scan first so that color targets can be calculated.","No grayscale measures found!",MB_OK);
	else if (!m_YWhite && !m_bPrimeWhite)
		GetColorApp()->InMeasureMessageBox("Please run a primaries/secondaries scan first so that color targets can be calculated.","No white reference measure found!",MB_OK);
	else
	{
		MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

		Msg.LoadString ( IDS_RUNPRIMSATON2 );
		TmpStr.Format ( " %d ", nNbPoints );
		Msg += TmpStr + MsgQueue;
		if ( ConfirmSweepStart ( this, SweepConfirmRule::AllSixSaturations, FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
		{
			MeasurePrimarySecondarySaturationScales();

//			SetSelectedColor ( noDataColor );
//			(CMDIFrameWnd *)AfxGetMainWnd()->SendMessage(WM_COMMAND,IDM_REFRESH_CONTROLS,NULL);	// refresh mainframe controls
		}
	}
}

void CDataSetDoc::OnUpdateMeasureSatPrimaries(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_ALL, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnUpdateMeasureSatPrimariesSecondaries(CCmdUI* pCmdUI) 
{
	pCmdUI -> Enable ( m_pGenerator -> CanDisplayScale ( CGenerator::MT_SAT_ALL, GetMeasure () -> GetSaturationSize(), TRUE ) );
}

void CDataSetDoc::OnMeasureFullTiltBoogie()
{
	CString	Msg, MsgQueue, TmpStr;
	SyncCCTargets ();	// the prompt quotes the patch count
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);

	int	nNbPoints2 = (GetMeasure () -> GetSaturationSize ()) * 6 + (GetConfig()->m_CCMode==CCSG?96:isExtPat?GetConfig()->GetCColorsSize():(GetConfig()->m_CCMode==AXIS?71:24));
	
	if (GetConfig()->m_CCMode==CMS || GetConfig()->m_CCMode==CPS)
		nNbPoints2 = GetMeasure () -> GetSaturationSize () * 6 + 19;

	int		nNbPoints = GetMeasure () -> GetGrayScaleSize () + 6+GetConfig()->m_BWColorsToAdd +  GetMeasure () -> GetNearBlackScaleSize () +  GetMeasure () -> GetNearWhiteScaleSize () + nNbPoints2 + 4;//4 for contrast measurement
	
	MsgQueue.LoadString ( IDS_RUNQUEUEWARNING );

//	Msg.LoadString ( IDS_MEASUREGRAYANDCOLORSON );
	TmpStr.Format ( "Run Gray scale, Near Black/White, Primaries/Secondaries, and Color Checker patterns on  %d ", nNbPoints );
	Msg += TmpStr + MsgQueue;
	if ( ConfirmSweepStart ( this, SweepConfirmRule::FullRun ( GetConfig () -> m_BWColorsToAdd, m_pGenerator -> CanDisplayAnsiBWRects () != FALSE ), FALSE, Msg, "On measure", MB_ICONQUESTION | MB_YESNO ) )
	{
			MeasureGrayScaleAndColors();
			BOOL doSettling=GetConfig()->m_isSettling;
			GetConfig()->m_isSettling = FALSE;
			MeasureNearBlackScale();
			MeasureNearWhiteScale();
			MeasureAllSaturationScales();
			MeasureContrast();
			GetConfig()->m_isSettling = doSettling;
			POSITION pos = this->GetFirstViewPosition ();
			CView *pView = this->GetNextView(pos);
			((CMainView*)pView)->m_comboMode.SetCurSel ( 0 );
			((CMainView*)pView)->OnSelchangeComboMode();
	}
}

void CDataSetDoc::OnUpdateMeasureFullTiltBoogie(CCmdUI* pCmdUI)
{
	OnUpdateMeasureGrayscaleColors(pCmdUI);
	OnUpdateMeasureNearblack(pCmdUI);
	OnUpdateMeasureNearwhite(pCmdUI);
	OnUpdateMeasureSatAll(pCmdUI);
}

void CDataSetDoc::OnSaveCalibrationFile() 
{
	m_pSensor -> SaveCalibrationFile ();
}

void CDataSetDoc::OnLoadCalibrationFile() 
{
	CString		Msg, Title;

	StopBackgroundMeasures ();

	CPropertySheetWithHelp propSheet;
	CSensorSelectionPropPage page;
	propSheet.AddPage(&page);
	propSheet.m_psh.dwFlags |= PSH_NOAPPLYNOW;

	Title.LoadString ( IDM_LOAD_CALIBRATION_FILE );
	propSheet.SetTitle ( Title );

	page.m_sensorChoice=m_pSensor->GetName(); 	// default selection is current sensor
	if( propSheet.DoModal() == IDOK )
	{
		// A matrix calibration file over a spectral correction - same question
		// as manual and existing-reference calibration.
		BOOL	bLoaded = TRUE;
		// What every stored reading went through before the file replaces it. Not
		// always identity: Load is enabled under the spectral method on a native
		// basis, where it is the spectral correction, and a raw-less reading then
		// embodies it. Its delta must undo it (delta = new * inverse(old)), as in
		// OnConfigureSensor and the matrix fits.
		Matrix	oldEffective = m_pSensor->GetEffectiveMatrix();

		if(page.m_sensorTrainingMode != 1)
		{
			// Only when a file is actually going to be read: with no training file
			// there is no matrix arriving, so there is nothing to ask about.
			if ( !ConfirmMatrixCalOverSpectral(m_pSensor, (LPCSTR)page.m_trainingFileName) )
				return;
			bLoaded = LoadCalibrationFileKeepingSpectral(m_pSensor, page.m_trainingFileName);
			// The file is in: as after a fit. A refused one leaves both as they were.
			if ( bLoaded )
				m_pSensor->SpectralSupersededByMatrixFit();
		}

		// A correction file that could not be read has left the sensor exactly
		// as it was, so the document must not be touched either. Going on would
		// stamp a calibration time for a calibration that never happened -
		// SetSensorMatrixMod sets m_calibrationTime - and mark the document
		// modified over it.
		if ( bLoaded )
		{
			m_pSensor->SetSensorMatrixMod(Matrix::IdentityMatrix(3));
			// LoadCalibrationFile (COneDeviceSensor::Serialize) has already restored the full
			// correction from the training file: the calibration method plus either the single
			// sensor matrix or the three Bodner sub-gamut matrix pairs. Recompute the stored
			// measurements with whichever method was loaded - a Bodner training file must be
			// re-applied through its sub-gamut matrices, not stripped back to raw by the identity
			// single-matrix a Bodner sensor carries.
			if ( m_pSensor->GetCalibrationMethod() == CALIB_BODNER_THREEMATRIX )
			{
				int nSkipped = m_measure.ApplySensorBodnerRecalibration( m_pSensor->GetBodnerRawMatrices(), m_pSensor->GetBodnerCalMatrices() );
				m_pSensor->RawlessReadings().BodnerInstalled();
				ShowBodnerSkipCount ( nSkipped );
			}
			else
			{
				Matrix newEffective = m_pSensor->GetEffectiveMatrix();
				RecalibrateSingleMatrix( m_measure, m_pSensor, newEffective * oldEffective.GetInverse(), newEffective );
			}
			UpdateAllViews ( NULL, UPD_EVERYTHING );
			SetModifiedFlag(TRUE);
		}
	}
}


void CDataSetDoc::OnUpdateLoadCalibrationFile(CCmdUI* pCmdUI)
{
	// A live correction of ANY kind must disable these re-fit commands. A
	// Bodner correction deliberately keeps the single matrix at identity
	// (IsCalibrated()==0), and every command routed here is single-matrix
	// machinery: re-fitting through it would compute a matrix against
	// Bodner-corrected readings and apply it to raw ones.
	// The exception is the spectral method on a native basis: switching methods
	// is a recompute from raw. Its matrix is applied to native raw like any other,
	// the fits use raw (ComputeAdjustmentMatrix's haveRaw path), and the spectral
	// record stays in the sensor, dormant.
	pCmdUI -> Enable ( !m_pSensor -> IsCorrectionActive ()
		|| ( m_pSensor -> UsesSpectralMethod () && m_pSensor -> GetFitBasis () == FIT_BASIS_NATIVE ) );
}

void CDataSetDoc::OnUpdateCalibrationExisting(CCmdUI* pCmdUI)
{
	// "Create using Existing Reference Measures" may be re-run to switch the
	// calibration method (Classic NIST / HCFR default / Bodner) because the
	// correction is now recomputed from the retained raw readings and replaces
	// the sensor matrix. Allow it whenever a distinct reference document exists
	// and either the sensor is not yet calibrated OR the primaries carry raw
	// (so the recompute is clean, not a compounding double-correction on legacy
	// measures).
	CDataSetDoc * pDataRef = GetDataRef();
	// ComputeAdjustmentMatrix asserts the reference primaries are valid;
	// in Release the assert is compiled out and an empty reference would
	// feed noDataColor into the solve. Gate on them here.
	BOOL bHaveRef = ( pDataRef != NULL && pDataRef != this
	               && pDataRef->m_measure.GetRedPrimary().GetXYZValue().isValid()
	               && pDataRef->m_measure.GetGreenPrimary().GetXYZValue().isValid()
	               && pDataRef->m_measure.GetBluePrimary().GetXYZValue().isValid() );
	BOOL bCleanRecompute = ( m_pSensor->IsCalibrated() != 1 )
	                    || m_measure.GetRedPrimary().HasRawXYZValue();
	pCmdUI -> Enable ( bHaveRef && bCleanRecompute );
}

void CDataSetDoc::OnUpdateSaveCalibrationFile(CCmdUI* pCmdUI)
{
	// Enable when there is a correction to save: a single-matrix method (IsCalibrated()==1)
	// or a Bodner calibration - whose correction lives in the sub-gamut matrices, so the
	// sensor matrix is identity and IsCalibrated() reports 0. CSensor::Serialize writes the
	// method and, for Bodner, all three sub-gamut matrix pairs, so the training file
	// round-trips either correction. The spectral method too: on a meter whose driver
	// applies the sample its matrix is identity (IsCorrectionActive() is false), and
	// the record it would save lives nowhere else.
	pCmdUI -> Enable ( m_pSensor -> IsCorrectionActive () || m_pSensor -> UsesSpectralMethod () );
}
