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

// NearWhiteHistoView.cpp : implementation file
//

#include "stdafx.h"
#include "ColorHCFR.h"
#include "DataSetDoc.h"
#include "DocTempl.h"
#include "NearWhiteHistoView.h"
#include "math.h"

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif

// Implemented in luminancehistoview.cpp
double Y_to_L( double val);
double Y_to_abY ( double val, double Y );

/////////////////////////////////////////////////////////////////////////////
// CNearWhiteGrapher

CNearWhiteGrapher::CNearWhiteGrapher()
{
	CString	Msg;

	Msg.LoadString ( IDS_LUMINANCE );
	m_luminanceGraphID = m_graphCtrl.AddGraph(RGB(255,255,0),(LPSTR)(LPCSTR)Msg);
	Msg += " (lux)";
	m_luxmeterGraphID = m_graphCtrl.AddGraph(RGB(255,128,0),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_RED );
	m_redLumGraphID = m_graphCtrl.AddGraph(RGB(255,0,0),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_GREEN );
	m_greenLumGraphID = m_graphCtrl.AddGraph(RGB(0,255,0),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_BLUE );
	m_blueLumGraphID = m_graphCtrl.AddGraph(RGB(70,70,255),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_REFERENCE );
	m_refGraphID = m_graphCtrl.AddGraph(RGB(230,230,230),(LPSTR)(LPCSTR)Msg,1,PS_DOT);
	
	Msg.LoadString ( IDS_LUMINANCEDATAREF );
	m_luminanceDataRefGraphID = m_graphCtrl.AddGraph(RGB(255,255,0), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	Msg += " (lux)";
	m_luxmeterDataRefGraphID = m_graphCtrl.AddGraph(RGB(255,128,0), (LPSTR)(LPCSTR)Msg,1,PS_DOT);
	Msg.LoadString ( IDS_REDDATAREF );
	m_redLumDataRefGraphID = m_graphCtrl.AddGraph(RGB(255,0,0), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	Msg.LoadString ( IDS_GREENDATAREF );
	m_greenLumDataRefGraphID = m_graphCtrl.AddGraph(RGB(0,255,0), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	Msg.LoadString ( IDS_BLUEDATAREF );
	m_blueLumDataRefGraphID = m_graphCtrl.AddGraph(RGB(70,70,255), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	
	m_showL=GetConfig()->GetProfileInt("Near White Histo","Show L",FALSE);
	m_abY=GetConfig()->GetProfileInt("Near White Histo","Absolute Y",FALSE);
	m_graphCtrl.SetXAxisProps((LPSTR)(LPCSTR)GetConfig()->m_PercentGray, 1, 10, 100);
	m_graphCtrl.SetYAxisProps(m_abY?" cd m-2":m_showL?"":"%", 1, 10, 4000);
    m_graphCtrl.SetScale(90,100,80,100);

	Msg.LoadString ( IDS_GAMMA );
	m_luminanceLogGraphID = m_logGraphCtrl.AddGraph(RGB(255,255,0),(LPSTR)(LPCSTR)Msg);
	Msg += " (lux)";
	m_luxmeterLogGraphID = m_logGraphCtrl.AddGraph(RGB(255,128,0),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_GAMMARED );
	m_redLumLogGraphID = m_logGraphCtrl.AddGraph(RGB(255,0,0),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_GAMMAGREEN );
	m_greenLumLogGraphID = m_logGraphCtrl.AddGraph(RGB(0,255,0),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_GAMMABLUE );
	m_blueLumLogGraphID = m_logGraphCtrl.AddGraph(RGB(70,70,255),(LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_GAMMAREFERENCE );
	m_refLogGraphID = m_logGraphCtrl.AddGraph(RGB(230,230,230),(LPSTR)(LPCSTR)Msg,1,PS_DOT);
	
	Msg.LoadString ( IDS_GAMMADATAREF );
	m_luminanceDataRefLogGraphID = m_logGraphCtrl.AddGraph(RGB(255,255,0),(LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	Msg += " (lux)";
	m_luxmeterDataRefLogGraphID = m_logGraphCtrl.AddGraph(RGB(255,128,0),(LPSTR)(LPCSTR)Msg,1,PS_DOT);
	Msg.LoadString ( IDS_GAMMAREDDATAREF );
	m_redLumDataRefLogGraphID = m_logGraphCtrl.AddGraph(RGB(255,0,0), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	Msg.LoadString ( IDS_GAMMAGREENDATAREF );
	m_greenLumDataRefLogGraphID = m_logGraphCtrl.AddGraph(RGB(0,255,0), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki
	Msg.LoadString ( IDS_GAMMABLUEDATAREF );
	m_blueLumDataRefLogGraphID = m_logGraphCtrl.AddGraph(RGB(70,70,255), (LPSTR)(LPCSTR)Msg,1,PS_DOT); //Ki

	m_logGraphCtrl.SetXAxisProps((LPSTR)(LPCSTR)GetConfig()->m_PercentGray, 1, 10, 100);
	m_logGraphCtrl.SetYAxisProps("", 0.1, 1, 4);
	m_logGraphCtrl.SetScale(90,100,1,3);
	m_logGraphCtrl.ReadSettings("Near White Histo Log");

	m_doLogMode=GetConfig()->GetProfileInt("Near White Histo","Log Mode",FALSE);
	m_showReference=GetConfig()->GetProfileInt("Near White Histo","Show Reference",TRUE);
	m_showYLum=GetConfig()->GetProfileInt("Near White Histo","Show Y lum",TRUE);
	m_abY=GetConfig()->GetProfileInt("Near White Histo","Absolute Y",FALSE);
	m_showRedLum=GetConfig()->GetProfileInt("Near White Histo","Show Red",FALSE);
	m_showGreenLum=GetConfig()->GetProfileInt("Near White Histo","Show Green",FALSE);
	m_showBlueLum=GetConfig()->GetProfileInt("Near White Histo","Show Blue",FALSE);
	m_showDataRef=GetConfig()->GetProfileInt("Near White Histo","Show Reference Data",TRUE);	//Ki
	m_graphCtrl.ReadSettings("Near White Histo");
	CString strTitle;
	strTitle.LoadString ( IDS_GRAPH_NWLUMRESPONSE );
	m_graphCtrl.m_graphArray[0].p_Title=strTitle;
	m_logGraphCtrl.m_graphArray[0].p_Title=strTitle;

}

void CNearWhiteGrapher::UpdateGraph ( CDataSetDoc * pDoc )
{
	BOOL	bDataPresent = FALSE;
	CDataSetDoc *pDataRef = GetDataRef();
	int size=pDoc->GetMeasure()->GetNearWhiteScaleSize();
	
	if ( pDataRef )
	{
		// Check if data reference is comparable
		if ( pDataRef->GetMeasure()->GetNearWhiteScaleSize() != size )
		{
			// Cannot use data reference
			pDataRef = NULL;
		}
	}
	
	if (pDoc->GetMeasure()->GetNearWhite(0).isValid())
		bDataPresent = TRUE;

	if (pDataRef && !pDataRef->GetMeasure()->GetNearWhite(0).isValid())
		pDataRef = NULL;

	if(IsWindow(m_graphCtrl.m_hWnd))
		m_graphCtrl.ShowWindow(m_doLogMode ? SW_HIDE : SW_SHOW);
	if(IsWindow(m_logGraphCtrl.m_hWnd))
		m_logGraphCtrl.ShowWindow(m_doLogMode ? SW_SHOW : SW_HIDE);

	// The camera-gamma offset of the log points (libHCFR PointGammaEffectiveOffset):
	// the reference document's ComputeGammaAndOffset, the offset its reference
	// curve below evaluates with; 0 at mode >= 4 and under the sRGB standard. A
	// comparison document's trace takes the SAME offset: in types 2 and 3 it is
	// a configuration constant (0.099, or the manual offset), and a comparison
	// document without a gray scale would otherwise fit 0 and be drawn beside a
	// reference at 0.099.
	// (ComputeGammaAndOffset reads the gray scale's top: not called without one;
	// it fits a non-zero offset only for more than two points anyway.)
	// The gray graphs' ramp (CMeasure::GetGrayGraphRamp): the white and the fit
	// come from it, the points from this chart's own sweep.
	const GrayRamp grayRamp = pDoc->GetMeasure()->GetGrayGraphRamp();
	// A patch list with no usable white: the reference, relative to it, is not drawn.
	const bool bNoWhite = ( grayRamp.source == GRAY_RAMP_LIST && ! GrayRampWhiteUsable ( pDoc->GetMeasure()->GetGrayGraphWhite ( grayRamp ) ) );
	double PointOffset = 0.0;
	if ( (int) grayRamp.points.size() > 2 )
	{
		double gammaOpt, fitted;
		pDoc->ComputeGammaAndOffset ( grayRamp, &gammaOpt, &fitted, 1, 1, false );
		PointOffset = PointGammaEffectiveOffset ( GetConfig()->m_GammaOffsetType, GetConfig()->m_colorStandard == sRGB, fitted );
	}

	m_graphCtrl.ClearGraph(m_refGraphID);
	m_logGraphCtrl.ClearGraph(m_refLogGraphID);

	if (m_showReference && m_refGraphID != -1 && size > 0 && !bNoWhite)
	{
		for (int i=0; i<size; i++)
		{
			double GammaOffset,GammaOpt;
			pDoc->ComputeGammaAndOffset(grayRamp, &GammaOpt, &GammaOffset, 1,1,false);
    		CColor White = pDoc -> GetMeasure () -> GetGrayGraphWhite ( grayRamp );
//	    	CColor Black = pDoc -> GetMeasure () -> GetGray ( 0 );
	    	CColor Black = pDoc -> GetMeasure () -> GetGrayGraphBlack ( grayRamp );
			// Reading i at its stamped drive, else slot i on the current grid
			// (CMeasure::GetGrayReadingLevel); the reference is evaluated there.
			double x = pDoc->GetMeasure()->GetGrayReadingLevel ( GRAY_SERIES_NEAR_WHITE, i );

			double valx,val;

			int mode = GetConfig()->m_GammaOffsetType;
			if (GetConfig()->m_colorStandard == sRGB) mode = 99;
			if ( mode >= 4 )
			{
			    valx = pDoc->GetMeasure()->GetGrayReadingProp ( GRAY_SERIES_NEAR_WHITE, i );
				if  (mode == 5)
				{
	                val = getL_EOTF( valx, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1) * 100 / White.GetY();
//					val = min(val, GetConfig()->m_TargetMaxL);
				}
				else
					val = getL_EOTF( valx, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1);				
			}
			else
			{
                valx=(pDoc->GetMeasure()->GetGrayReadingProp ( GRAY_SERIES_NEAR_WHITE, i )+GammaOffset)/(1.0+GammaOffset);
                val=pow(valx, GetConfig()->m_useMeasuredGamma?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef));
				if (mode == 1) //black compensation target
					val = (Black.GetY() + ( val * ( White.GetY() - Black.GetY() ) )) / White.GetY();
			}

			//Reference plots
			if (!m_showL && !m_abY)
				m_graphCtrl.AddPoint(m_refGraphID, x, 100.0*val, NULL, White.GetY());
            else
				if (m_showL)
	                m_graphCtrl.AddPoint(m_refGraphID, x, Y_to_L(val));
				else
	                m_graphCtrl.AddPoint(m_refGraphID, x, Y_to_abY(val,White.GetY()));

			// Plotted at the reading's level x when a camera-gamma offset shifts
			// valx off it (as the gamma chart plots its reference), else at valx,
			// as before.
			// No point where the value is not finite: valx = 1 below the top
			// (clip column 102) gives log ( 1 ) = 0.
			if(val > 0 && i != (size-1) && _finite ( log(val)/log(valx) ))	// log scale is not valid for last value
				 m_logGraphCtrl.AddPoint(m_refLogGraphID, ( mode < 4 && GammaOffset != 0.0 ) ? x : valx * 100, log(val)/log(valx));

		}
	}
	
	m_graphCtrl.ClearGraph(m_redLumGraphID);
	m_graphCtrl.ClearGraph(m_redLumDataRefGraphID);	//Ki
	m_logGraphCtrl.ClearGraph(m_redLumLogGraphID);
	m_logGraphCtrl.ClearGraph(m_redLumDataRefLogGraphID); //Ki
	if (m_showRedLum && m_redLumGraphID != -1 && size > 0)
	{
		for (int i=0; i<size; i++)
		{
			if ( bDataPresent )
				AddPointtoLumGraph(0,0,size,i,pDoc,m_redLumGraphID,m_redLumLogGraphID,PointOffset);
			if ((m_showDataRef)&&(pDataRef !=NULL)&&(pDataRef !=pDoc))
				AddPointtoLumGraph(0,0,size,i,pDataRef,m_redLumDataRefGraphID,m_redLumDataRefLogGraphID,PointOffset);
		}
	}

	m_graphCtrl.ClearGraph(m_greenLumGraphID);
	m_graphCtrl.ClearGraph(m_greenLumDataRefGraphID); //Ki
	m_logGraphCtrl.ClearGraph(m_greenLumLogGraphID);
	m_logGraphCtrl.ClearGraph(m_greenLumDataRefLogGraphID); //Ki
	if (m_showGreenLum && m_greenLumGraphID != -1 && size > 0)
	{
		for (int i=0; i<size; i++)
		{
			if ( bDataPresent )
				AddPointtoLumGraph(0,1,size,i,pDoc,m_greenLumGraphID,m_greenLumLogGraphID,PointOffset);
			if ((m_showDataRef)&&(pDataRef !=NULL)&&(pDataRef !=pDoc))
				AddPointtoLumGraph(0,1,size,i,pDataRef,m_greenLumDataRefGraphID,m_greenLumDataRefLogGraphID,PointOffset);
		}
	}

	m_graphCtrl.ClearGraph(m_blueLumGraphID);
	m_graphCtrl.ClearGraph(m_blueLumDataRefGraphID); //Ki
	m_logGraphCtrl.ClearGraph(m_blueLumLogGraphID);
	m_logGraphCtrl.ClearGraph(m_blueLumDataRefLogGraphID); //Ki
	if (m_showBlueLum && m_blueLumGraphID != -1 && size > 0)
	{
		for (int i=0; i<size; i++)
		{
			if ( bDataPresent )
				AddPointtoLumGraph(0,2,size,i,pDoc,m_blueLumGraphID,m_blueLumLogGraphID,PointOffset);
			if ((m_showDataRef)&&(pDataRef !=NULL)&&(pDataRef !=pDoc))
				AddPointtoLumGraph(0,2,size,i,pDataRef,m_blueLumDataRefGraphID,m_blueLumDataRefLogGraphID,PointOffset);
		}
	}

	m_graphCtrl.ClearGraph(m_luminanceGraphID);
	m_graphCtrl.ClearGraph(m_luminanceDataRefGraphID); //Ki
	m_logGraphCtrl.ClearGraph(m_luminanceLogGraphID);
	m_logGraphCtrl.ClearGraph(m_luminanceDataRefLogGraphID); //Ki
	if (m_showYLum && m_luminanceGraphID != -1 && size > 0)
	{
		for (int i=0; i<size; i++)
		{
			if ( bDataPresent )
				AddPointtoLumGraph(1,1,size,i,pDoc,m_luminanceGraphID,m_luminanceLogGraphID,PointOffset);
			if ((m_showDataRef)&&(pDataRef !=NULL)&&(pDataRef !=pDoc))
				AddPointtoLumGraph(1,1,size,i,pDataRef,m_luminanceDataRefGraphID,m_luminanceDataRefLogGraphID,PointOffset);
		}
	}

	m_graphCtrl.ClearGraph(m_luxmeterGraphID);
	m_graphCtrl.ClearGraph(m_luxmeterDataRefGraphID);
	m_logGraphCtrl.ClearGraph(m_luxmeterLogGraphID);
	m_logGraphCtrl.ClearGraph(m_luxmeterDataRefLogGraphID);
	if ( GetConfig () -> m_nLuminanceCurveMode == 2 )
	{
		if (m_showYLum && m_luxmeterGraphID != -1 && size > 0)
		{
			for (int i=0; i<size; i++)
			{
				if ( bDataPresent && pDoc->GetMeasure()->GetNearWhite(0).HasLuxValue() )
					AddPointtoLumGraph(2,1,size,i,pDoc,m_luxmeterGraphID,m_luxmeterLogGraphID,PointOffset);
				if ((m_showDataRef)&&(pDataRef !=NULL)&&(pDataRef !=pDoc) && pDataRef->GetMeasure()->GetNearWhite(0).HasLuxValue() )
					AddPointtoLumGraph(2,1,size,i,pDataRef,m_luxmeterDataRefGraphID,m_luxmeterDataRefLogGraphID,PointOffset);
			}
		}
	}
	// X always spans the measured window, on both charts. Y is refit unless
	// the user set it in this view this session; no saved scale is applied.
	m_graphCtrl.FitXScale(1,1);
	if ( !m_graphCtrl.m_bUserYScale )
		m_graphCtrl.FitYScale(1,1);
	m_logGraphCtrl.FitXScale(1,1);
}

/*
ColorSpace : 0 : RGB, 1 : Luma or Lux, 2 : Lux
ColorIndex : 0 : R, 1 : G, 2 : B
Size : Total number of points
PointIndex : Point index on graph
*pDataSet : pointer on data set to display
GraphID : graph ID for drawing
LogGraphID : graph ID for log drawing, -1 if no Log drawing
*/

// Measured points are handed to the chart only when finite (_finite): a zero
// white or a reading <= 0 gave main infinity or NaN there, and a stamped 100%
// drive below the top (clip column 102) gives log ( 1 ) = 0 in the log
// denominator. Every finite value is drawn as before. The reference log
// curve is not guarded (main's, unchanged).

// The white of the near-white luma and lux traces, in the point's quantity
// (libHCFR NearChartWhite, as the near-black chart): the gray scale's top, else
// near white's top, else 0. *pFromGrayTop: whether the gray top was taken.
static double NearWhiteChartWhite ( CMeasure * pMeasure, int ColorSpace, int PointIndex, bool * pFromGrayTop = NULL )
{
	// The gray top: the gray graphs' white (CMeasure::GetGrayGraphTop; for the
	// sweep its last slot unless that is the placeholder).
	const int nearwhitescalesize = pMeasure->GetNearWhiteScaleSize();
	return NearChartWhite ( ColorSpace, GetConfig () -> m_nLuminanceCurveMode, pMeasure->GetNearWhite(PointIndex).HasLuxValue (),
							pMeasure->GetGrayGraphTop ( pMeasure->GetGrayGraphRamp () ),
							nearwhitescalesize > 0 ? pMeasure->GetNearWhite(nearwhitescalesize-1) : noDataColor, pFromGrayTop );
}

static bool NearChartIsPQ ()
{
	return GetConfig()->m_GammaOffsetType == 5 && GetConfig()->m_colorStandard != sRGB;
}

void CNearWhiteGrapher::AddPointtoLumGraph(int ColorSpace,int ColorIndex,int Size,int PointIndex,CDataSetDoc *pDataSet,long GraphID,long LogGraphID, double PointOffset)
{
	double max;
	double colorlevel, whitelvl = 0.0;
	bool	bWhiteIsGrayTop = false;	// luma / lux traces: NearChartWhite took the gray top (the PQ log level below)
	char	szBuf [ 64 ];
	LPCSTR	lpMsg = NULL;
	
	if (ColorSpace == 0) 
	{
		max=pDataSet->GetMeasure()->GetNearWhite(Size-1).GetRGBValue(GetColorReference())[ColorIndex];
		colorlevel=pDataSet->GetMeasure()->GetNearWhite(PointIndex).GetRGBValue(GetColorReference())[ColorIndex];

		// The same white as the luma and lux traces (NearChartWhite: the gray top,
		// else near white's top), its luma: one chart, one white at 100%.
		whitelvl = NearWhiteChartWhite ( pDataSet->GetMeasure(), ColorSpace, PointIndex, &bWhiteIsGrayTop );
		if ( ! ( whitelvl > 0.0 ) )
			whitelvl=100.;

	}
	else if (ColorSpace == 1)
	{
		max=pDataSet->GetMeasure()->GetNearWhite(Size-1).GetLuxOrLumaValue(GetConfig () -> m_nLuminanceCurveMode);
		colorlevel=pDataSet->GetMeasure()->GetNearWhite(PointIndex).GetLuxOrLumaValue(GetConfig () -> m_nLuminanceCurveMode);
		// In the point's quantity: main divided a point read without the
		// luxmeter by the gray top's lux in luminance curve mode 1.
		whitelvl = NearWhiteChartWhite ( pDataSet->GetMeasure(), ColorSpace, PointIndex, &bWhiteIsGrayTop );
	}
	else 
	{
		max=pDataSet->GetMeasure()->GetNearWhite(Size-1).GetLuxValue();
		colorlevel=pDataSet->GetMeasure()->GetNearWhite(PointIndex).GetLuxValue();
		// whitelvl was never set here (main read it uninitialized).
		whitelvl = NearWhiteChartWhite ( pDataSet->GetMeasure(), ColorSpace, PointIndex, &bWhiteIsGrayTop );
	}

	if ( pDataSet->GetMeasure()->GetNearWhite(PointIndex).HasLuxValue () )
	{
		if ( GetConfig () ->m_bUseImperialUnits )
			sprintf ( szBuf, "%.5g Ft-cd", pDataSet->GetMeasure()->GetNearWhite(PointIndex).GetLuxValue() * 0.0929 );
		else
			sprintf ( szBuf, "%.5g Lux", pDataSet->GetMeasure()->GetNearWhite(PointIndex).GetLuxValue() );
		
		lpMsg = szBuf;
	}
	
    // Reading PointIndex at its stamped drive, else its slot on the current grid
    // (CMeasure::GetGrayReadingLevel). Outside PQ the log chart divides by that
    // drive when there is one, consistent with X; a reading without one keeps
    // main's denominator, counted back from 101 rather than from the clip column
    // X uses, so SDR draws bit for bit as before (the clip column is 101 there,
    // where the two agree). PQ, below, divides by the level the point is drawn
    // at instead, which fixes that count for documents measured with a clip.
    double drive;
    const double xPlot = pDataSet->GetMeasure()->GetGrayReadingLevel ( GRAY_SERIES_NEAR_WHITE, PointIndex );
    const double xLog = pDataSet->GetMeasure()->GetGrayReadingDrive ( GRAY_SERIES_NEAR_WHITE, PointIndex, & drive )
        ? drive
        : GrayLevelToGrayProp( (double)(PointIndex+101-Size), GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
    // In the camera-gamma modes the reference beside it divides by the level
    // ( V + o ) / ( 1 + o ), o the document's own offset: so does the point
    // (PointGammaLevel; o = 0, and the level is xLog bit for bit, elsewhere).
    const double level = PointGammaLevel ( xLog, PointOffset );
    if ( NearChartIsPQ () )
    {
        // PQ: the reference beside it plots the EOTF relative to the gray scale's
        // 100% reading (White.GetY ()) at the absolute level V. So the point
        // divides Y by that reading with V_white = 1, and V is the level it is
        // drawn at (main counted it back from 101 while X uses the clip column).
        // The white is in the trace's quantity: for the luma and lux traces the
        // white the linear chart takes (NearChartWhite: the gray top, else
        // near white's top at its own level); for an R, G or B trace the gray
        // top's channel, as the log trace's own max, else the series' top (max)
        // at its own level. A 100% point below the top (clip column 102) has no
        // point gamma.
        // The series' top's level, at most 1: an unstamped top at clip column
        // 102 sits on the 102% slot (258/255).
        double yWhite = max;
        double vWhite = min ( pDataSet->GetMeasure()->GetGrayReadingProp ( GRAY_SERIES_NEAR_WHITE, Size-1 ), 1.0 );
        if ( ColorSpace == 0 )
        {
            // the reading the linear chart took (bWhiteIsGrayTop): the gray top's
            // channel, else the series' top (max) at its own level
            if ( bWhiteIsGrayTop )
            {
                const double y = pDataSet->GetMeasure()->GetGrayGraphTop ( pDataSet->GetMeasure()->GetGrayGraphRamp () ).GetRGBValue(GetColorReference())[ColorIndex];
                if ( y > 0.0 && _finite ( y ) )
                {
                    yWhite = y;
                    vWhite = 1.0;
                }
            }
        }
        else
        {
            // the white the linear chart above already took (whitelvl)
            yWhite = whitelvl;
            if ( bWhiteIsGrayTop )
                vWhite = 1.0;
        }
        double pointGamma;
        if ( whitelvl>0 && PointIndex != (Size-1)
             && NearChartPointGamma ( colorlevel, pDataSet->GetMeasure()->GetGrayReadingProp ( GRAY_SERIES_NEAR_WHITE, PointIndex ), yWhite, vWhite, 0.0, &pointGamma ) )
            m_logGraphCtrl.AddPoint(LogGraphID, xPlot, pointGamma, lpMsg);
    }
    else if(whitelvl>0 && PointIndex != (Size-1))	// log scale is not valid for last value
	{
		const double pointGamma = log(colorlevel/max)/log(level);
		if ( _finite ( pointGamma ) )
			m_logGraphCtrl.AddPoint(LogGraphID, xPlot, pointGamma, lpMsg);
	}

	if (whitelvl < 0.1)
		whitelvl = 0;

	if (!m_showL && !m_abY)
	{
		max = whitelvl;
		if (ColorSpace == 1 && ColorIndex == 1)
	        m_graphCtrl.AddPoint(GraphID, xPlot, (max>0?(colorlevel/max)*100.0:0.0), lpMsg, whitelvl);
		else
	        m_graphCtrl.AddPoint(GraphID, xPlot, (max>0?(colorlevel/max)*100.0:0.0), lpMsg, NULL);
	}
	else 
	{
		if (m_showL)
		{
			const double l = Y_to_L(whitelvl?colorlevel/whitelvl:colorlevel/max);
			if ( _finite ( l ) )
		        m_graphCtrl.AddPoint(GraphID, xPlot, l, lpMsg, NULL);
		}
		else
	        m_graphCtrl.AddPoint(GraphID, xPlot, Y_to_abY(colorlevel, 1.0), lpMsg, NULL);

	}
}

/////////////////////////////////////////////////////////////////////////////
// CNearWhiteHistoView

IMPLEMENT_DYNCREATE(CNearWhiteHistoView, CSavingView)

CNearWhiteHistoView::CNearWhiteHistoView()
	: CSavingView()
{
	//{{AFX_DATA_INIT(CNearWhiteHistoView)
		// NOTE: the ClassWizard will add member initialization here
	//}}AFX_DATA_INIT
}
 
CNearWhiteHistoView::~CNearWhiteHistoView()
{
}
 
BEGIN_MESSAGE_MAP(CNearWhiteHistoView, CSavingView)
	//{{AFX_MSG_MAP(CNearWhiteHistoView)
	ON_WM_SIZE()
	ON_WM_ERASEBKGND()
	ON_WM_CONTEXTMENU()
	ON_COMMAND(IDM_LUM_GRAPH_LOGMODE, OnLumGraphLogMode)
	ON_COMMAND(IDM_LUM_GRAPH_BLUELUM, OnLumGraphBlueLum)
	ON_COMMAND(IDM_LUM_GRAPH_GREENLUM, OnLumGraphGreenLum)
	ON_COMMAND(IDM_LUM_GRAPH_REDLUM, OnLumGraphRedLum)
	ON_COMMAND(IDM_LUM_GRAPH_SHOWREF, OnLumGraphShowRef)
	ON_COMMAND(IDM_LUM_GRAPH_DATAREF, OnLumGraphShowDataRef)	//Ki
	ON_COMMAND(IDM_LUM_GRAPH_YLUM, OnLumGraphYLum)
	ON_COMMAND(IDM_LUM_GRAPH_L, OnLumGraphL)
	ON_COMMAND(IDM_LUM_GRAPH_Yab, OnLumGraphYab)
	ON_COMMAND(IDM_GRAPH_SETTINGS, OnGraphSettings)
	ON_COMMAND(IDM_GRAPH_Y_SHIFT_BOTTOM, OnGraphYShiftBottom)
	ON_COMMAND(IDM_GRAPH_Y_SHIFT_TOP, OnGraphYShiftTop)
	ON_COMMAND(IDM_GRAPH_Y_ZOOM_IN, OnGraphYZoomIn)
	ON_COMMAND(IDM_GRAPH_Y_ZOOM_OUT, OnGraphYZoomOut)
	ON_COMMAND(IDM_LUMINANCE_GRAPH_Y_SCALE1, OnLuminanceGraphYScale1)
	ON_COMMAND(IDM_GRAPH_SCALE_FIT, OnGraphScaleFit)
	ON_COMMAND(IDM_GRAPH_Y_SCALE_FIT, OnGraphYScaleFit)
	ON_COMMAND(IDM_GAMMA_GRAPH_Y_SCALE1, OnGammaGraphYScale1)
	ON_COMMAND(IDM_GRAPH_SCALE_CUSTOM, OnGraphScaleCustom)
	ON_COMMAND(IDM_GRAPH_SAVE, OnGraphSave)
	ON_COMMAND(IDM_HELP, OnHelp)
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()

/////////////////////////////////////////////////////////////////////////////
// CNearWhiteHistoView diagnostics

#ifdef _DEBUG
void CNearWhiteHistoView::AssertValid() const
{
	CSavingView::AssertValid();
}

void CNearWhiteHistoView::Dump(CDumpContext& dc) const
{
	CSavingView::Dump(dc);
}
#endif //_DEBUG

/////////////////////////////////////////////////////////////////////////////
// CNearWhiteHistoView message handlers

void CNearWhiteHistoView::OnInitialUpdate() 
{
	CSavingView::OnInitialUpdate();

	CRect rect;
	GetClientRect(&rect);	// fill entire window

	m_Grapher.m_graphCtrl.Create(_T("Graph Window"), rect, this, IDC_LUMINANCEHISTO_GRAPH);
	m_Grapher.m_logGraphCtrl.Create(_T("Graph Window"), rect, this, IDC_LUMINANCEHISTOLOG_GRAPH);

//	m_Grapher.m_graphCtrl.SetXScale ( GetDocument()->GetMeasure()->m_NearWhiteClipCol - GetDocument()->GetMeasure()->GetNearWhiteScaleSize(), 100);//GetDocument()->GetMeasure()->m_NearWhiteClipCol );
//	m_Grapher.m_logGraphCtrl.SetXScale ( GetDocument()->GetMeasure()->m_NearWhiteClipCol - GetDocument()->GetMeasure()->GetNearWhiteScaleSize(), 100);// GetDocument()->GetMeasure()->m_NearWhiteClipCol );

	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnUpdate(CView* pSender, LPARAM lHint, CObject* pHint) 
{
	// Update this view only when we are concerned
	// ListRunRedrawDue: also once after a run of the user list this view
	// followed, so it never keeps live readings the document did not store.
	if ( ListRunRedrawDue ( lHint == UPD_EVERYTHING || lHint == UPD_GRAYSCALEANDCOLORS || lHint == UPD_GRAYSCALE || lHint == UPD_NEARBLACK || lHint == UPD_NEARWHITE || lHint == UPD_DATAREFDOC || lHint == UPD_REFERENCEDATA || lHint == UPD_ARRAYSIZES || lHint == UPD_FREEMEASUREAPPENDED || (lHint >= UPD_REALTIME && lHint != UPD_DISPLAYPROFILE && lHint != UPD_REALTIME + 13) ) )
	{
		m_Grapher.UpdateGraph ( GetDocument () );
		RedrawWindow( NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW );
	}
}

DWORD CNearWhiteHistoView::GetUserInfo ()
{
	return	( ( m_Grapher.m_showReference	& 0x0001 )	<< 0 )
		  + ( ( m_Grapher.m_doLogMode		& 0x0001 )	<< 1 )
		  + ( ( m_Grapher.m_showYLum		& 0x0001 )	<< 2 )
		  + ( ( m_Grapher.m_showRedLum		& 0x0001 )	<< 3 )
		  + ( ( m_Grapher.m_showGreenLum	& 0x0001 )	<< 4 )
		  + ( ( m_Grapher.m_showBlueLum		& 0x0001 )	<< 5 )
		  + ( ( m_Grapher.m_showDataRef		& 0x0001 )	<< 6 )
		  + ( ( m_Grapher.m_showL			& 0x0001 )	<< 7 )
		  + ( ( m_Grapher.m_abY				& 0x0001 )	<< 8 );
}

void CNearWhiteHistoView::SetUserInfo ( DWORD dwUserInfo )
{
	m_Grapher.m_showReference	= ( dwUserInfo >> 0 ) & 0x0001;
	m_Grapher.m_doLogMode		= ( dwUserInfo >> 1 ) & 0x0001;
	m_Grapher.m_showYLum		= ( dwUserInfo >> 2 ) & 0x0001;
	m_Grapher.m_showRedLum		= ( dwUserInfo >> 3 ) & 0x0001;
	m_Grapher.m_showGreenLum	= ( dwUserInfo >> 4 ) & 0x0001;
	m_Grapher.m_showBlueLum		= ( dwUserInfo >> 5 ) & 0x0001;
	m_Grapher.m_showDataRef		= ( dwUserInfo >> 6 ) & 0x0001;
	m_Grapher.m_showL			= ( dwUserInfo >> 7 ) & 0x0001;
	m_Grapher.m_abY				= ( dwUserInfo >> 8 ) & 0x0001;
}

void CNearWhiteHistoView::OnSize(UINT nType, int cx, int cy) 
{
	CSavingView::OnSize(nType, cx, cy);
	
	if(IsWindow(m_Grapher.m_graphCtrl.m_hWnd))
		m_Grapher.m_graphCtrl.MoveWindow(0,0,cx,cy);
	if(IsWindow(m_Grapher.m_logGraphCtrl.m_hWnd))
		m_Grapher.m_logGraphCtrl.MoveWindow(0,0,cx,cy);
}

void CNearWhiteHistoView::OnDraw(CDC* pDC) 
{
	// TODO: Add your specialized code here and/or call the base class
}

BOOL CNearWhiteHistoView::OnEraseBkgnd(CDC* pDC) 
{
	return TRUE;
}


void CNearWhiteHistoView::OnContextMenu(CWnd* pWnd, CPoint point) 
{
	// load and display popup menu
	CNewMenu menu;
	menu.LoadMenu(IDR_NEARWHITE_GRAPH_MENU);
	CMenu* pPopup = menu.GetSubMenu(0);
	ASSERT(pPopup);
	
	pPopup->CheckMenuItem(IDM_LUM_GRAPH_SHOWREF, m_Grapher.m_showReference ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
 	pPopup->CheckMenuItem(IDM_LUM_GRAPH_DATAREF, m_Grapher.m_showDataRef ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND); //Ki
	pPopup->CheckMenuItem(IDM_LUM_GRAPH_LOGMODE, m_Grapher.m_doLogMode ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_LUM_GRAPH_YLUM, m_Grapher.m_showYLum ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
 	pPopup->CheckMenuItem(IDM_LUM_GRAPH_L, m_Grapher.m_showL ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
 	pPopup->CheckMenuItem(IDM_LUM_GRAPH_Yab, m_Grapher.m_abY ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_LUM_GRAPH_REDLUM, m_Grapher.m_showRedLum ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_LUM_GRAPH_GREENLUM, m_Grapher.m_showGreenLum ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_LUM_GRAPH_BLUELUM, m_Grapher.m_showBlueLum ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);

	CMenu *pScaleMenu=pPopup->GetSubMenu(10);
	if(m_Grapher.m_doLogMode)
	{
		if(pScaleMenu)
			pScaleMenu->RemoveMenu(1,MF_BYPOSITION);	// Remove luminance menu
	}
	else
	{
		if(pScaleMenu)
			pScaleMenu->RemoveMenu(2,MF_BYPOSITION);	// Remove gamma menu
	}

	pPopup->TrackPopupMenu( TPM_LEFTALIGN | TPM_LEFTBUTTON | TPM_VERTICAL, point.x, point.y, this);
}

void CNearWhiteHistoView::OnLumGraphShowRef() 
{
	m_Grapher.m_showReference = !m_Grapher.m_showReference;
	GetConfig()->WriteProfileInt("Near White Histo","Show Reference",m_Grapher.m_showReference);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLumGraphShowDataRef() //Ki
{
	m_Grapher.m_showDataRef = !m_Grapher.m_showDataRef;
	GetConfig()->WriteProfileInt("Near White Histo","Show Reference Data",m_Grapher.m_showDataRef);	// Ki
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLumGraphLogMode() 
{
	m_Grapher.m_doLogMode = !m_Grapher.m_doLogMode;
	GetConfig()->WriteProfileInt("Near White Histo","Log Mode",m_Grapher.m_doLogMode);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLumGraphYLum() 
{
	m_Grapher.m_showYLum = !m_Grapher.m_showYLum;
	GetConfig()->WriteProfileInt("Near White Histo","Show Y lum",m_Grapher.m_showYLum);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLumGraphL() 
{
	m_Grapher.m_showL = !m_Grapher.m_showL;
	if (m_Grapher.m_abY)
		m_Grapher.m_abY = !m_Grapher.m_showL;
	m_Grapher.m_graphCtrl.SetYAxisProps(m_Grapher.m_showL?"":"%", m_Grapher.m_showL?10:10, 0, 20);
	GetConfig()->WriteProfileInt("Near White Histo","Show L",m_Grapher.m_showL);
	GetConfig()->WriteProfileInt("Near White Histo","Absolute Y",m_Grapher.m_abY);
	OnUpdate(NULL,NULL,NULL);
    OnGraphScaleFit();
	m_Grapher.m_graphCtrl.m_bUserYScale = FALSE;	// a unit change, not a user Y choice
}

void CNearWhiteHistoView::OnLumGraphYab() 
{
	m_Grapher.m_abY = !m_Grapher.m_abY;
	if (m_Grapher.m_showL)
		m_Grapher.m_showL = !m_Grapher.m_abY;
	GetConfig()->WriteProfileInt("Near White Histo","Absolute Y",m_Grapher.m_abY);
	GetConfig()->WriteProfileInt("Near White Histo","Show L",m_Grapher.m_showL);
	m_Grapher.m_graphCtrl.SetYAxisProps(m_Grapher.m_abY?" cd m-2 ":m_Grapher.m_abY?"":"%", 10, 0, 10);
	OnUpdate(NULL,NULL,NULL);
	OnGraphScaleFit();
	m_Grapher.m_graphCtrl.m_bUserYScale = FALSE;	// a unit change, not a user Y choice
}

void CNearWhiteHistoView::OnLumGraphRedLum() 
{
	m_Grapher.m_showRedLum = !m_Grapher.m_showRedLum;
	GetConfig()->WriteProfileInt("Near White Histo","Show Red",m_Grapher.m_showRedLum);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLumGraphGreenLum() 
{
	m_Grapher.m_showGreenLum = !m_Grapher.m_showGreenLum;
	GetConfig()->WriteProfileInt("Near White Histo","Show Green",m_Grapher.m_showGreenLum);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLumGraphBlueLum() 
{
	m_Grapher.m_showBlueLum = !m_Grapher.m_showBlueLum;
	GetConfig()->WriteProfileInt("Near White Histo","Show Blue",m_Grapher.m_showBlueLum);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGraphSave() 
{
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.SaveGraphs();
	else
		m_Grapher.m_graphCtrl.SaveGraphs();
}

void CNearWhiteHistoView::OnGraphSettings() 
{
	// Add log graphs to first graph control to allow setting change 
	int tmpGraphID1=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_luminanceLogGraphID]);
	int tmpGraphID2=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_redLumLogGraphID]);
	int tmpGraphID3=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_greenLumLogGraphID]);
	int tmpGraphID4=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_blueLumLogGraphID]);
	int tmpGraphID5=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_refLogGraphID]);
	int tmpGraphID7=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_luminanceDataRefLogGraphID]);
	int tmpGraphID8=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_redLumDataRefLogGraphID]);
	int tmpGraphID9=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_greenLumDataRefLogGraphID]);
	int tmpGraphID10=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_blueLumDataRefLogGraphID]);
	int tmpGraphID11=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_luxmeterLogGraphID]);
	int tmpGraphID12=m_Grapher.m_graphCtrl.AddGraph(m_Grapher.m_logGraphCtrl.m_graphArray[m_Grapher.m_luxmeterDataRefLogGraphID]);

	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID1 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID2 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID3 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID4 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID5 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID7 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID8 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID9 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID10 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID11 );
	m_Grapher.m_graphCtrl.ClearGraph ( tmpGraphID12 );

	m_Grapher.m_graphCtrl.ChangeSettings();

	// Update m_Grapher.m_logGraphCtrl setting according to graph and values of tmpGraphIDs
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID1,m_Grapher.m_luminanceLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID2,m_Grapher.m_redLumLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID3,m_Grapher.m_greenLumLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID4,m_Grapher.m_blueLumLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID5,m_Grapher.m_refLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID7,m_Grapher.m_luminanceDataRefLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID8,m_Grapher.m_redLumDataRefLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID9,m_Grapher.m_greenLumDataRefLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID10,m_Grapher.m_blueLumDataRefLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID11,m_Grapher.m_luxmeterLogGraphID);
	m_Grapher.m_logGraphCtrl.CopySettings(m_Grapher.m_graphCtrl,tmpGraphID12,m_Grapher.m_luxmeterDataRefLogGraphID);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID12);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID11);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID10);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID9);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID8);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID7);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID5);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID4);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID3);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID2);
	m_Grapher.m_graphCtrl.RemoveGraph(tmpGraphID1);

	// Parameters... saves itself: series colors, gradient, PDF User Scales
	m_Grapher.m_graphCtrl.WriteSettings("Near White Histo");
	m_Grapher.m_logGraphCtrl.WriteSettings("Near White Histo Log");

	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGraphScaleCustom() 
{
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.ChangeScale();
	else
		m_Grapher.m_graphCtrl.ChangeScale();
}

void CNearWhiteHistoView::OnGraphScaleFit() 
{
	// A user Y choice: it sticks in this view until a unit change
	( m_Grapher.m_doLogMode ? m_Grapher.m_logGraphCtrl : m_Grapher.m_graphCtrl ).m_bUserYScale = TRUE;
	if(m_Grapher.m_doLogMode)
	{
		m_Grapher.m_logGraphCtrl.FitXScale(TRUE,1);
		m_Grapher.m_logGraphCtrl.FitYScale(TRUE,.1);
	}
	else
	{
		m_Grapher.m_graphCtrl.FitXScale(TRUE,1);
		m_Grapher.m_graphCtrl.FitYScale(TRUE,1);
	}
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnLuminanceGraphYScale1() 
{
	m_Grapher.m_graphCtrl.m_bUserYScale = TRUE;	// a user Y choice
	m_Grapher.m_graphCtrl.SetYScale(80,100);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGammaGraphYScale1() 
{
	m_Grapher.m_logGraphCtrl.m_bUserYScale = TRUE;	// a user Y choice
	m_Grapher.m_logGraphCtrl.SetYScale(1,3);
	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGraphYScaleFit() 
{
	// A user Y choice: it sticks in this view until a unit change
	( m_Grapher.m_doLogMode ? m_Grapher.m_logGraphCtrl : m_Grapher.m_graphCtrl ).m_bUserYScale = TRUE;
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.FitYScale(TRUE,0.1);
	else
		m_Grapher.m_graphCtrl.FitYScale(TRUE,1);
	Invalidate(FALSE);
}

void CNearWhiteHistoView::OnGraphYShiftBottom() 
{
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.ShiftYScale(0.1);
	else
		m_Grapher.m_graphCtrl.ShiftYScale(2);

	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGraphYShiftTop() 
{
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.ShiftYScale(-0.1);
	else
		m_Grapher.m_graphCtrl.ShiftYScale(-2);

	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGraphYZoomIn() 
{
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.GrowYScale(0.1,-0.1);
	else
		m_Grapher.m_graphCtrl.GrowYScale(0,-2);

	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnGraphYZoomOut() 
{
	if(m_Grapher.m_doLogMode)
		m_Grapher.m_logGraphCtrl.GrowYScale(-0.1,0.1);
	else
		m_Grapher.m_graphCtrl.GrowYScale(0,2);

	OnUpdate(NULL,NULL,NULL);
}

void CNearWhiteHistoView::OnHelp() 
{
	GetConfig () -> DisplayHelp ( HID_NEARWHITE, NULL );
}

