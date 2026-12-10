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
//	Georges GALLERAND
/////////////////////////////////////////////////////////////////////////////

// MeasuresHistoView.cpp : implementation file
//

#include "stdafx.h"
#include "ColorHCFR.h"
#include "DataSetDoc.h"
#include "DocTempl.h"
#include "MeasuresHistoView.h"
#include "Views\MainView.h"
#include <math.h>
#include <strsafe.h>

#ifdef _DEBUG
#define new DEBUG_NEW
#undef THIS_FILE
static char THIS_FILE[] = __FILE__;
#endif
 
/////////////////////////////////////////////////////////////////////////////
// CMeasuresHistoView

IMPLEMENT_DYNCREATE(CMeasuresHistoView, CSavingView)

CMeasuresHistoView::CMeasuresHistoView()
	: CSavingView()
{
	//{{AFX_DATA_INIT(CMeasuresHistoView)
	//}}AFX_DATA_INIT
	// OnUpdate reads these (first from OnInitialUpdate) before OnDraw has
	// copied CMainView's last_Display / last_Col / last_Size into them;
	// start from the values CMainView itself starts with (MainView.cpp ctor).
	l_Display = 0;
	l_nCol = 5;
	l_nSize = 11;
	int		nMaxX=10;
	CString	Msg;
	m_XScale=GetConfig()->GetProfileInt("Combo Histo","XScale",1);

	if ( m_XScale == 1 )
		nMaxX = 20;
	else if ( m_XScale == 2 )
		nMaxX = 50;

	Msg.LoadString ( IDS_LUMINANCE );
	m_luminanceGraphID = m_graphCtrl.AddGraph(RGB(255,255,0), (LPSTR)(LPCSTR)Msg);
	m_LumaMaxY = 1.0;
	m_graphCtrl.SetScale(0,nMaxX,0,m_LumaMaxY);
	m_graphCtrl.SetXAxisProps("", 1, 0, 50);
	m_graphCtrl.SetYAxisProps("", 0.1, 0, 2.0);
	m_graphCtrl.ReadSettings("Combo Luminance Histo");
	m_graphCtrl.SetYScale(0,m_LumaMaxY);
	m_graphCtrl.m_doShowDataLabel = FALSE;
	m_graphCtrl.m_doShowXLabel = FALSE;
	m_graphCtrl.m_doGradientBg = FALSE;
	m_graphCtrl.m_doUserScales = FALSE;

	Msg.LoadString ( IDS_RGBREFERENCE );
	m_refGraphID = m_graphCtrl1.AddGraph(RGB(230,230,230), (LPSTR)(LPCSTR)Msg,1,PS_DOT);
	Msg.LoadString ( IDS_RGBLEVELRED );
	m_redGraphID = m_graphCtrl1.AddGraph(RGB(255,0,0), (LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_RGBLEVELGREEN );
	m_greenGraphID = m_graphCtrl1.AddGraph(RGB(0,255,0), (LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_RGBLEVELBLUE );
	m_blueGraphID = m_graphCtrl1.AddGraph(RGB(70,70,255), (LPSTR)(LPCSTR)Msg);
	m_graphCtrl1.SetScale(0,nMaxX,0,200);
	m_graphCtrl1.SetXAxisProps("", 1, 0, 50);
	m_graphCtrl1.SetYAxisProps("%", 20, 0, 400);
	m_graphCtrl1.ReadSettings("Combo RGB Histo");
	m_graphCtrl1.m_doShowDataLabel = FALSE;
	m_graphCtrl1.m_doShowXLabel = FALSE;
	m_graphCtrl1.m_doGradientBg = FALSE;
	m_graphCtrl1.m_doUserScales = FALSE;

	Msg.LoadString ( IDS_DELTAE );
	m_deltaEGraphID = m_graphCtrl2.AddGraph(RGB(255,0,255), (LPSTR)(LPCSTR)Msg);
	m_graphCtrl2.SetScale(0,nMaxX,0,20);
	m_graphCtrl2.SetXAxisProps("", 1, 0, 50);
	m_graphCtrl2.SetYAxisProps("", 2, 0, 40);
	m_graphCtrl2.ReadSettings("Combo RGB Histo2");
	m_graphCtrl2.m_doShowDataLabel = FALSE;
	m_graphCtrl2.m_doShowXLabel = FALSE;
	m_graphCtrl2.m_doGradientBg = FALSE;
	m_graphCtrl2.m_doUserScales = FALSE;

	Msg.LoadString ( IDS_COLORTEMP );
	m_ColorTempGraphID = m_graphCtrl3.AddGraph(RGB(0,255,255), (LPSTR)(LPCSTR)Msg);
	Msg.LoadString ( IDS_COLORTEMPREF );
	m_refGraphID3 = m_graphCtrl3.AddGraph(RGB(230,230,230), (LPSTR)(LPCSTR)Msg,1,PS_DOT);
	m_graphCtrl3.SetScale(0,nMaxX,3000,9500);
	m_graphCtrl3.SetXAxisProps("", 1, 0, 50);
	m_graphCtrl3.SetYAxisProps("K", 500, 1500, 15000);
	m_graphCtrl3.ReadSettings("Combo ColorTemp Histo");
	m_graphCtrl3.m_doShowDataLabel = FALSE;
	m_graphCtrl3.m_doShowXLabel = FALSE;
	m_graphCtrl3.m_doGradientBg = FALSE;
	m_graphCtrl3.m_doUserScales = FALSE;

	m_showReference=GetConfig()->GetProfileInt("Combo Histo","Show Reference",TRUE);
	m_showLuminance=GetConfig()->GetProfileInt("Combo Histo","Show Luminance",TRUE);
	m_showDeltaE=GetConfig()->GetProfileInt("Combo Histo","Show Delta E",TRUE);
	m_showColorTemp=GetConfig()->GetProfileInt("Combo Histo","Show Color Temperature",TRUE);
	m_graphCtrl.m_graphArray[0].p_Title=""; //y-axis is labelled separately
}

CMeasuresHistoView::~CMeasuresHistoView()
{
}

BEGIN_MESSAGE_MAP(CMeasuresHistoView, CSavingView)
	//{{AFX_MSG_MAP(CMeasuresHistoView)
	ON_WM_SIZE()
	ON_WM_ERASEBKGND()
	ON_WM_CONTEXTMENU()
	ON_COMMAND(IDM_COLORTEMP_GRAPH_REFERENCE, OnColorTempGraphShowRef)
	ON_COMMAND(IDM_GRAPH_LUMINANCE, OnGraphShowLuminance)
	ON_COMMAND(IDM_RGB_GRAPH_DELTAE, OnGraphShowDeltaE)
	ON_COMMAND(IDM_RGB_GRAPH_GAMMA, OnGraphGamma)
	ON_COMMAND(IDM_GRAPH_COLORTEMP, OnGraphShowColorTemp)
	ON_COMMAND(IDM_RGB_GRAPH_Y_SCALE1, OnRGBGraphYScale1)
	ON_COMMAND(IDM_RGB_GRAPH_Y_SCALE2, OnRGBGraphYScale2)
	ON_COMMAND(IDM_RGB_GRAPH_Y_SCALE3, OnRGBGraphYScale3)
	ON_COMMAND(IDM_DELTAE_GRAPH_Y_SCALE1, OnDeltaEGraphYScale1)
	ON_COMMAND(IDM_DELTAE_GRAPH_Y_SCALE2, OnDeltaEGraphYScale2)
	ON_COMMAND(IDM_COLORTEMP_GRAPH_Y_SCALE1, OnColortempGraphYScale1)
	ON_COMMAND(IDM_COLORTEMP_GRAPH_Y_SCALE2, OnColortempGraphYScale2)
	ON_COMMAND(IDM_GRAPH_SCALE_X_10,OnGraphXScale10)
	ON_COMMAND(IDM_GRAPH_SCALE_X_20,OnGraphXScale20)
	ON_COMMAND(IDM_GRAPH_SCALE_X_50,OnGraphXScale50)
	ON_COMMAND(IDM_GRAPH_SETTINGS, OnGraphSettings)
	ON_COMMAND(IDM_GRAPH_SAVE, OnGraphSave)
	ON_COMMAND(IDM_HELP, OnHelp)
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()

/////////////////////////////////////////////////////////////////////////////
// CMeasuresHistoView diagnostics

#ifdef _DEBUG
void CMeasuresHistoView::AssertValid() const
{
	CSavingView::AssertValid();
}

void CMeasuresHistoView::Dump(CDumpContext& dc) const
{
	CSavingView::Dump(dc);
}
#endif //_DEBUG

/////////////////////////////////////////////////////////////////////////////
// CMeasuresHistoView message handlers

void CMeasuresHistoView::OnInitialUpdate() 
{
	int				i, NbGraphCtrl;
	int				IdGraphCtrl [ 4 ];
	LPCTSTR			pGraphName [ 4 ];			
	CGraphControl *	pGraphCtrl [ 4 ];
	CRect			rect, rect2;

	CSavingView::OnInitialUpdate();
	
	GetClientRect(&rect);	// fill entire window with three graphs

	NbGraphCtrl = 0;

	IdGraphCtrl [ NbGraphCtrl ] = IDC_LUMINANCEHISTO_GRAPH;
	pGraphName  [ NbGraphCtrl ] = _T("Luminance");
	pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl;

	IdGraphCtrl [ NbGraphCtrl ] = IDC_RGBHISTO_GRAPH;
	pGraphName  [ NbGraphCtrl ] = _T("RGB histo");
	pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl1;

	IdGraphCtrl [ NbGraphCtrl ] = IDC_RGBHISTO_GRAPH2;
	pGraphName  [ NbGraphCtrl ] = _T("Delta E");
	pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl2;

	IdGraphCtrl [ NbGraphCtrl ] = IDC_COLORTEMPHISTO_GRAPH;
	pGraphName  [ NbGraphCtrl ] = _T("Color Temp");
	pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl3;

	if (GetConfig()->isHighDPI)
		rect2.left = rect.left + 21;
	else
		rect2.left = rect.left + 14;

	rect2.right = rect.right;

	for ( i = 0; i < NbGraphCtrl ; i ++ )
	{
		rect2.top = rect.top + ( i * (rect.bottom - rect.top) / NbGraphCtrl );
		rect2.bottom = rect.top + ( ( i + 1 ) * (rect.bottom - rect.top) / NbGraphCtrl );
		if ( i == 0 )
		{
			if (GetConfig()->isHighDPI)
				rect2.bottom = rect2.bottom - 22;
			else
				rect2.bottom = rect2.bottom - 15;
		}
		pGraphCtrl [ i ] -> Create ( pGraphName [ i ], rect2, this, IdGraphCtrl [ i ] );
	}
	
	OnSize(0,rect.right,rect.bottom);

	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnUpdate(CView* pSender, LPARAM lHint, CObject* pHint) 
{
	int	i, j;
	int	nStart, nEnd;
	int	nMaxX=10;

	if ( m_XScale == 1 )
		nMaxX = 20;
	else if ( m_XScale == 2 )
		nMaxX = 50;
	
	if(IsWindow(m_graphCtrl.m_hWnd))
		m_graphCtrl.ShowWindow(m_showLuminance ? SW_SHOW : SW_HIDE);

	if(IsWindow(m_graphCtrl2.m_hWnd))
		m_graphCtrl2.ShowWindow(m_showDeltaE ? SW_SHOW : SW_HIDE);

	if(IsWindow(m_graphCtrl3.m_hWnd))
		m_graphCtrl3.ShowWindow(m_showColorTemp ? SW_SHOW : SW_HIDE);

	m_graphCtrl.ClearGraph(m_luminanceGraphID);
	m_graphCtrl1.ClearGraph(m_refGraphID);
	m_graphCtrl1.ClearGraph(m_redGraphID);
	m_graphCtrl1.ClearGraph(m_greenGraphID);
	m_graphCtrl1.ClearGraph(m_blueGraphID);
	m_graphCtrl2.ClearGraph(m_deltaEGraphID);
	m_graphCtrl3.ClearGraph(m_refGraphID3);
	m_graphCtrl3.ClearGraph(m_ColorTempGraphID);

	if (m_showReference )
	{	
		m_graphCtrl1.AddPoint(m_refGraphID, 0, 100);
		m_graphCtrl1.AddPoint(m_refGraphID, nMaxX, 100);

		m_graphCtrl3.AddPoint(m_refGraphID3, 0, GetColorReference().GetWhite().GetColorTemp(GetColorReference()));
		m_graphCtrl3.AddPoint(m_refGraphID3, nMaxX, GetColorReference().GetWhite().GetColorTemp(GetColorReference()));
	}

	int size=GetDocument()->GetMeasure()->GetMeasurementsSize();

	nEnd = size;
	nStart = max(0,nEnd-(nMaxX+1));

//Add full dE calc and Y weighted RGB errors
	double	YMax = 0;
	double	YWhite,x,valy;
	double	Gamma, Offset; 
	int		GlvlTarget = 5;
	int		nsize=GetDocument()->GetMeasure()->GetGrayScaleSize();

	YWhite = GetDocument()->GetMeasure()->GetGrayScaleWhite()[1];
	
	GetDocument()->ComputeGammaAndOffset(&Gamma, &Offset, 3, 1, nsize,false);
	CColor			refColor = GetColorReference().GetWhite();

	// A free measure judged as a color takes the measures grid's whites
	// (UpdateGrid case 2 and GetItemText): the gray scale's white, else the
	// target peak, against a reference with white at Y = 1, on GetItemText's
	// basis (the transport for UHDTV3/4, Rec.709 for HDTVa/b).
	const CColor	gsWhite = GetDocument()->GetMeasure()->GetGrayScaleWhite();
	const double	YWhiteColor = gsWhite.isValid() ? gsWhite[1] : GetConfig()->m_TargetMaxL;
	const CColorReference cRefColor = GetColorReference();
	const CColorReference bRefColor = ( cRefColor.m_standard == UHDTV3 || cRefColor.m_standard == UHDTV4 ) ? ContainerTransportReference ( cRefColor )
									: ( cRefColor.m_standard == HDTVa || cRefColor.m_standard == HDTVb ) ? CColorReference ( HDTV ) : cRefColor;
	
	for (i=nStart, j=0; i<nEnd; i++, j++)
	{
		const CColor reading = GetDocument()->GetMeasure()->GetMeasurement(i);	// fetched once per point
		int colorTemp=reading.GetXYZValue().GetColorTemp(GetColorReference());
		double Y=reading.GetXYZValue()[1];
		
		if ( Y > YMax )
		YMax = Y;
		ColorxyY aColor=reading.GetxyYValue();
		ColorXYZ aMeasure;
		
		// the per-patch white (m_dE_gray 0) is a local: written into YWhite it was
		// loop-carried into the next patch's reference (as rgbhistoview fixed)
		double YWhitePatch = YWhite;
		// The one free-measures rule (CMeasure::GetFreeMeasureReference); see
		// the dE point below. A white-balance reading takes no level at all.
		const FreeMeasureReference freeRef = GetDocument()->GetMeasure()->GetFreeMeasureReference ( reading );
		//check for GS measurement
		if (GetDocument()->GetMeasure()->GetGray(0).isValid()) 
		{
			ColorxyY tmpColor(GetColorReference().GetWhite());
			x = ( l_nSize == GetDocument()->GetMeasure()->GetGrayScaleSize() )
				? GetDocument()->GetMeasure()->GetGrayPercent ( l_nCol, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() )
				: ArrayIndexToGrayLevel ( l_nCol  , l_nSize, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235() );
			// Determine Reference Y luminance for Delta E calculus
			if ( GetConfig ()->m_dE_gray > 0 || GetConfig ()->m_dE_form == 5 )
			{
            	CColor White = GetDocument()-> GetMeasure () -> GetGrayScaleWhite();
	           	CColor Black = GetDocument()-> GetMeasure () -> GetGrayScaleBlack();
				int mode = GetConfig()->m_GammaOffsetType;
				if (GetConfig()->m_colorStandard == sRGB) mode = 99;
				if ( mode >= 4 )
		        {
			        double valx = ReadingGrayProp(reading, x, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
                    valy = getL_EOTF(valx, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode,GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1);
//					valy = min(valy, GetConfig()->m_TargetMaxL);
		        }
		        else
		        {
			        double valx=(ReadingGrayProp(reading, x, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())+Offset)/(1.0+Offset);
			        valy=pow(valx, GetConfig()->m_useMeasuredGamma?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef))+Offset;
					if (mode == 1) //black compensation target
						valy = (Black.GetY() + ( valy * ( YWhite - Black.GetY() ) )) / YWhite;
		        }

				if (mode == 5)
					tmpColor[2] = valy * 100. / YWhite;
				else
					tmpColor[2] = valy;
                if (GetConfig ()->m_dE_gray == 2 || GetConfig ()->m_dE_form == 5 )
                    tmpColor[2] = aColor [ 2 ] / YWhite;

				refColor.SetxyYValue(tmpColor);
			}
			//RGB plots now include luminance offset when grayscale dE handling includes it
			double fact;
			if ( freeRef.kind == FREE_REF_WHITE_BALANCE )
				fact = 1.0;		// at its own luminance: tint only, no column level
			else if ( GetConfig ()->m_dE_gray == 0 )
			{
				// Use actual gray luminance as correct reference (absolute)
	    		YWhitePatch = aColor [ 2 ];
				fact = 1.0;
			}
			else
				fact = aColor[2] / (tmpColor[2] * YWhite);

			aMeasure = ColorXYZ(aColor[0]/aColor[1] * fact, fact, (1.0-(aColor[0]+aColor[1]))/aColor[1] * fact);
		}
		else
			aMeasure = ColorXYZ(aColor[0]/aColor[1], 1.0, (1.0-(aColor[0]+aColor[1]))/aColor[1]);
		
		ColorRGB normColor(aMeasure, GetColorReference());

		m_graphCtrl.AddPoint(m_luminanceGraphID, j, Y);

		if (normColor.isValid())
		{
			m_graphCtrl1.AddPoint(m_redGraphID, j, normColor[0]*100.0);
			m_graphCtrl1.AddPoint(m_greenGraphID, j, normColor[1]*100.0);
			m_graphCtrl1.AddPoint(m_blueGraphID, j, normColor[2]*100.0);
		}

        //don't know reference Y so use old dE formula here
		//m_graphCtrl2.AddPoint(m_deltaEGraphID, j, GetDocument()->GetMeasure()->GetMeasurement(i).GetDeltaE(GetColorReference().GetWhite())); //stick with chromiticity only dE
		//new
		// The one free-measures rule (CMeasure::GetFreeMeasureReference), the
		// measures grid's: a gray is judged against the gray target above, at
		// its stamped level (ReadingGrayProp; the tracked column's level only
		// for a reading with no stamped level); a color against its own
		// reference, as the grid's dE cell for it; a reading with no
		// reference (stamped as not displayed off the white, or matching
		// nothing) gets no dE point, as the grid prints no dE for it. A
		// white-balance reading (not displayed, near the white) gets the
		// grid's chromaticity-only figure: the white at its own luminance, no
		// level from the tracked column or anywhere else.
		if ( freeRef.kind == FREE_REF_GRAY )
		{
			if (GetDocument()->GetMeasure()->GetGray(0).isValid())
				m_graphCtrl2.AddPoint(m_deltaEGraphID, j, reading.GetDeltaE(YWhitePatch, refColor, 1.0, GetColorReference(), GetConfig()->m_dE_form, true, GetConfig()->gw_Weight));
			else
				m_graphCtrl2.AddPoint(m_deltaEGraphID, j, reading.GetDeltaE(GetColorReference().GetWhite())); //GS has not been run
		}
		else if ( freeRef.kind == FREE_REF_WHITE_BALANCE )
			m_graphCtrl2.AddPoint(m_deltaEGraphID, j, reading.GetDeltaE(YWhiteColor, WhiteBalanceReference ( GetColorReference().GetWhite(), Y, YWhiteColor ), 1.0, GetColorReference(), GetConfig()->m_dE_form, true, GetConfig()->m_GammaOffsetType == 5 ? 3 : GetConfig()->gw_Weight));
		else if ( freeRef.kind == FREE_REF_COLOR
				  && GetDocument()->GetMeasure()->IsDEFigureShown ( DEItpKindForDisplayMode ( 2, false ), i + 1, true ) )
			// under PQ on the rule's white basis (FreeMeasureReference::hdrColorBasis)
			m_graphCtrl2.AddPoint(m_deltaEGraphID, j, reading.GetDeltaE(freeRef.hdrColorBasis ? freeRef.yWhite : YWhiteColor, freeRef.reference,
																		 freeRef.hdrColorBasis ? freeRef.refWhite : 1.0, bRefColor, GetConfig()->m_dE_form, false, GetConfig()->m_GammaOffsetType == 5 ? 3 : GetConfig()->gw_Weight));
				
		if(colorTemp > 1500 && colorTemp < 12000)
			m_graphCtrl3.AddPoint(m_ColorTempGraphID, j, colorTemp);
	}

	if ( YMax > m_LumaMaxY || YMax < m_LumaMaxY / 4.0 )
	{
		int		nTensScale = (int) floor(log10(YMax));
		int		nFactor = (int) ( YMax / pow ( 10.0, nTensScale ) ) + 1;	// Between 1 and 10

		m_LumaMaxY = pow ( 10.0, (double) nTensScale ) * (double) nFactor;
		m_graphCtrl.SetYScale(0,m_LumaMaxY);
		
		m_graphCtrl.SetYAxisProps("", pow ( 10.0, (double) ( nFactor < 3 ? nTensScale - 1 : nTensScale ) ), 0, m_LumaMaxY * 2.0);
	}
	RedrawWindow( NULL, NULL, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW );
}

DWORD CMeasuresHistoView::GetUserInfo ()
{
	return	( ( m_showReference	& 0x0001 )	<< 0 )
		  + ( ( m_showLuminance	& 0x0001 )	<< 1 )
		  + ( ( m_showDeltaE	& 0x0001 )	<< 2 )
		  + ( ( m_showColorTemp	& 0x0001 )	<< 3 )
		  + ( ( m_XScale		& 0x0003 )	<< 4 );	// 2 bits
}

void CMeasuresHistoView::SetUserInfo ( DWORD dwUserInfo )
{
	m_showReference	= ( dwUserInfo >> 0 ) & 0x0001;
	m_showLuminance	= ( dwUserInfo >> 1 ) & 0x0001;
	m_showDeltaE	= ( dwUserInfo >> 2 ) & 0x0001;
	m_showColorTemp	= ( dwUserInfo >> 3 ) & 0x0001;
	m_XScale		= ( dwUserInfo >> 4 ) & 0x0003;	// 2 bits

	int	nMaxX=10;

	if ( m_XScale == 1 )
		nMaxX = 20;
	else if ( m_XScale == 2 )
		nMaxX = 50;

	m_graphCtrl.SetXScale(0,nMaxX);
	m_graphCtrl1.SetXScale(0,nMaxX);
	m_graphCtrl2.SetXScale(0,nMaxX);
	m_graphCtrl3.SetXScale(0,nMaxX);
}

// Label strip metrics, shared between OnSize (layout margins) and OnDraw
// (section names on the left, tracking level on top).
static int SideStripWidth()  { return GetConfig()->Scale(17); }
static int TopStripHeight()  { return GetConfig()->Scale(16); }

void CMeasuresHistoView::OnSize(UINT nType, int cx, int cy)
{
	int				i, NbGraphCtrl;
	CGraphControl *	pGraphCtrl [ 4 ];

	CSavingView::OnSize(nType, cx, cy);

	NbGraphCtrl = 0;

	if ( m_showLuminance )
		pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl;

	pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl1;

	if ( m_showDeltaE )
		pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl2;

	if ( m_showColorTemp )
		pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl3;

	int stripW = SideStripWidth();
	int stripH = TopStripHeight();
	for ( i = 0; i < NbGraphCtrl ; i ++ )
	{
		if (IsWindow(pGraphCtrl[i]->m_hWnd))
			if ( i )
				pGraphCtrl [ i ] -> MoveWindow ( stripW, i * cy / NbGraphCtrl, cx - stripW, cy/NbGraphCtrl + 1 );
			else
				pGraphCtrl [ i ] -> MoveWindow ( stripW, stripH, cx - stripW, cy/NbGraphCtrl + 1 - stripH );
	}
}

BOOL CMeasuresHistoView::OnEraseBkgnd(CDC* pDC) 
{
	return TRUE;
}

void CMeasuresHistoView::OnDraw(CDC* pDC) 
{
	// Draw texts
	int			i, NbGraphCtrl;
	BOOL		bWhiteBkgnd = GetConfig () -> m_bWhiteBkgndOnScreen;
	LPCSTR		lpszTexts [ 4 ];
	CString		strTrkSuffix, strLegLum, strLegRGB, strLegDE, strLegCT;
	COLORREF	clr [ 4 ];
	RECT		rect, rect2;
	CSize		size;
	CFont		font, font2;
	CFont *		pOldFont2;
	CFont *		pOldFont;
	CString		strTrk;
	strTrk.LoadString ( IDS_GRAPH_TRACKINGLEVEL );
	LPCSTR		trkTxt = (LPCSTR)strTrk;
	char		szBuf[10];
	TCHAR		trkPerc[100] = _T("");

	StringCchCat(trkPerc, _countof(trkPerc), trkTxt); 

	GetClientRect(&rect);	// fill entire window with three graphs
	
	NbGraphCtrl = 0;
	POSITION pos = GetDocument()->GetFirstViewPosition ();
	CView *pView = GetDocument()->GetNextView(pos);

	l_Display=((CMainView*)pView)->last_Display;
	l_nCol=((CMainView*)pView)->last_Col;
	l_nSize=((CMainView*)pView)->last_Size;
	double stepSize = 1;

	if (l_Display == 0)
		stepSize = 100. / (l_nSize - 1); 
	_ltoa(l_nCol * stepSize, szBuf, 10);

	if (l_Display == 0 || l_Display == 3 || l_Display == 4)
		StringCchCat(trkPerc, _countof(trkPerc), szBuf);

	switch (l_Display)
	{
	case (0):
		strTrkSuffix.LoadString ( IDS_GRAPH_TRK_GRAYSCALE );
		StringCchCat(trkPerc, _countof(trkPerc), strTrkSuffix);
		break;
	case (3):
		strTrkSuffix.LoadString ( IDS_GRAPH_TRK_NEARBLACK );
		StringCchCat(trkPerc, _countof(trkPerc), strTrkSuffix);
		break;
	case (4):
		strTrkSuffix.LoadString ( IDS_GRAPH_TRK_NEARWHITE );
		StringCchCat(trkPerc, _countof(trkPerc), strTrkSuffix);
		break;
	default:
	strTrkSuffix.LoadString ( IDS_GRAPH_TRACKINGOFF );
	StringCchCat(trkPerc, _countof(trkPerc), strTrkSuffix);
	}
						
	if ( m_showLuminance )
	{
		clr [ NbGraphCtrl ] = bWhiteBkgnd ? RGB (127,127,0) : RGB(255,255,0);
		strLegLum.LoadString ( IDS_LUMINANCE );
		lpszTexts [ NbGraphCtrl ++ ] = (LPCSTR)strLegLum;
	}

	clr [ NbGraphCtrl ] = bWhiteBkgnd ? RGB(0,0,0) : RGB(255,255,255);
	strLegRGB.LoadString ( IDS_RGBLEVELS );
	lpszTexts [ NbGraphCtrl ++ ] = (LPCSTR)strLegRGB;
	
	if ( m_showDeltaE )
	{
		clr [ NbGraphCtrl ] = RGB(255,0,255);
		strLegDE.LoadString ( IDS_DELTAE );
		lpszTexts [ NbGraphCtrl ++ ] = (LPCSTR)strLegDE;
	}

	if ( m_showColorTemp )
	{
		clr [ NbGraphCtrl ] = bWhiteBkgnd ? RGB(0,192,192) : RGB(0,255,255);
		strLegCT.LoadString ( IDS_GRAPH_COLORTEMPSHORT );
		lpszTexts [ NbGraphCtrl ++ ] = (LPCSTR)strLegCT;
	}

	// Declare a "vertical" font
	font.CreateFont( GetConfig()->Scale(13), 0, 900, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_CHARACTER_PRECIS, DEFAULT_QUALITY, VARIABLE_PITCH | FF_DONTCARE, "Segoe UI" );
		pOldFont = pDC -> SelectObject ( & font );	pDC -> SetBkColor ( bWhiteBkgnd?RGB(255,255,255):RGB(0,0,0) );
	rect2.left = 0;
	rect2.right = SideStripWidth();

	for ( i = 0; i < NbGraphCtrl ; i ++ )
	{
		pDC -> SetTextColor ( clr [ i ] );
		rect2.top = i * rect.bottom / NbGraphCtrl;
		rect2.bottom = (i + 1) * rect.bottom / NbGraphCtrl;
		pDC -> FillSolidRect ( & rect2, bWhiteBkgnd?RGB(255,255,255):RGB(0,0,0) );
		size = pDC -> GetTextExtent ( lpszTexts [ i ], strlen ( lpszTexts [ i ] ) );
		pDC -> TextOut ( rect2.left + 1, rect2.top + ( rect2.bottom - rect2.top + size.cx ) / 2, lpszTexts [ i ], strlen ( lpszTexts [ i ] ) );
	}

	//Tracking percentage
	font2.CreateFont( GetConfig()->Scale(13), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_CHARACTER_PRECIS, DEFAULT_QUALITY, VARIABLE_PITCH | FF_DONTCARE, "Segoe UI" );
	pOldFont2 = pDC -> SelectObject ( & font2 );//	pDC -> SetBkColor ( bWhiteBkgnd?RGB(255,255,255):RGB(0,0,0) );	pDC -> SetTextColor ( RGB(200,200,0) );

	rect2.right = rect.right;
	rect2.top = 0;
	rect2.left = SideStripWidth();
	rect2.bottom = TopStripHeight();
	
	pDC -> FillSolidRect ( & rect2, bWhiteBkgnd?RGB(255,255,255):RGB(50,40,30) );
	pDC -> TextOut ( rect2.left + 20, rect2.top+1, trkPerc, strlen ( trkPerc ) );

	pDC -> SetTextColor ( RGB(0,0,0) );
	pDC -> SetBkColor ( RGB(255,255,255) );
	pDC -> SelectObject ( pOldFont );
}

void CMeasuresHistoView::OnContextMenu(CWnd* pWnd, CPoint point) 
{
	// load and display popup menu
	CNewMenu menu;
	menu.LoadMenu(IDR_MEASURES_GRAPH_MENU);
	CMenu* pPopup = menu.GetSubMenu(0);
	ASSERT(pPopup);

    pPopup->CheckMenuItem(IDM_GRAPH_LUMINANCE, m_showLuminance ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_RGB_GRAPH_DELTAE, m_showDeltaE ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
	pPopup->CheckMenuItem(IDM_RGB_GRAPH_GAMMA, GetConfig()->m_dE_gray == 1 ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_GRAPH_COLORTEMP, m_showColorTemp ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);
    pPopup->CheckMenuItem(IDM_COLORTEMP_GRAPH_REFERENCE, m_showReference ? MF_CHECKED : MF_UNCHECKED | MF_BYCOMMAND);

	pPopup->TrackPopupMenu( TPM_LEFTALIGN | TPM_LEFTBUTTON | TPM_VERTICAL,
		point.x, point.y, this);
}

void CMeasuresHistoView::OnGraphShowLuminance() 
{
	m_showLuminance = !m_showLuminance;
	GetConfig()->WriteProfileInt("Combo Histo","Show Luminance",m_showLuminance);

	m_graphCtrl.ShowWindow(m_showLuminance ? SW_SHOW : SW_HIDE);

	CRect rect;
	GetClientRect(&rect);
	OnSize(SIZE_RESTORED,rect.Width(),rect.Height());	// to size graph according to visible graphs

	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnGraphShowDeltaE() 
{
	m_showDeltaE = !m_showDeltaE;
	GetConfig()->WriteProfileInt("Combo Histo","Show Delta E",m_showDeltaE);

	m_graphCtrl2.ShowWindow(m_showDeltaE ? SW_SHOW : SW_HIDE);

	CRect rect;
	GetClientRect(&rect);
	OnSize(SIZE_RESTORED,rect.Width(),rect.Height());	// to size graph according to visible graphs

	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnGraphGamma() 
{
	if (GetConfig()->m_dE_form == 5)
	{
		GetConfig()->m_dE_form = 0;
		GetConfig()->WriteProfileInt("Advanced","dE_form",0);
	}

	if (GetConfig()->m_dE_gray == 1)
	{
		GetConfig()->WriteProfileInt("Advanced","dE_gray",2);
		GetConfig()->m_dE_gray = 2;
	}
	else
	{
		GetConfig()->WriteProfileInt("Advanced","dE_gray",1);
		GetConfig()->m_dE_gray = 1;
	}

	GetDocument()->UpdateAllViews(NULL, UPD_GRAYSCALE, NULL);
	GetDocument()->UpdateAllViews(NULL, UPD_SELECTEDCOLOR, NULL);
}

void CMeasuresHistoView::OnGraphShowColorTemp() 
{
	m_showColorTemp = !m_showColorTemp;
	GetConfig()->WriteProfileInt("Combo Histo","Show Color Temperature",m_showColorTemp);

	m_graphCtrl3.ShowWindow(m_showColorTemp ? SW_SHOW : SW_HIDE);

	CRect rect;
	GetClientRect(&rect);
	OnSize(SIZE_RESTORED,rect.Width(),rect.Height());	// to size graph according to visible graphs

	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnColorTempGraphShowRef() 
{
	m_showReference = !m_showReference;
	GetConfig()->WriteProfileInt("Combo Histo","Show Reference",m_showReference);
	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnGraphSave() 
{
	int				NbGraphCtrl;
	CGraphControl *	pGraphCtrl [ 4 ] = { NULL, NULL, NULL, NULL };

	NbGraphCtrl = 0;

	if ( m_showLuminance )
		pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl;

	pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl1;

	if ( m_showDeltaE )
		pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl2;

	if ( m_showColorTemp )
		pGraphCtrl [ NbGraphCtrl ++ ] = & m_graphCtrl3;

	pGraphCtrl [ 0 ] -> SaveGraphs(pGraphCtrl[1],pGraphCtrl[2],pGraphCtrl[3]);
}

void CMeasuresHistoView::OnGraphSettings() 
{
	int tmpGraphID1=m_graphCtrl.AddGraph(m_graphCtrl1.m_graphArray[m_refGraphID]);
	int tmpGraphID2=m_graphCtrl.AddGraph(m_graphCtrl1.m_graphArray[m_redGraphID]);
	int tmpGraphID3=m_graphCtrl.AddGraph(m_graphCtrl1.m_graphArray[m_greenGraphID]);
	int tmpGraphID4=m_graphCtrl.AddGraph(m_graphCtrl1.m_graphArray[m_blueGraphID]);
	int tmpGraphID5=m_graphCtrl.AddGraph(m_graphCtrl2.m_graphArray[m_deltaEGraphID]);
	int tmpGraphID6=m_graphCtrl.AddGraph(m_graphCtrl3.m_graphArray[m_ColorTempGraphID]);
	int tmpGraphID7=m_graphCtrl.AddGraph(m_graphCtrl3.m_graphArray[m_refGraphID3]);

	m_graphCtrl.ClearGraph ( tmpGraphID1 );
	m_graphCtrl.ClearGraph ( tmpGraphID2 );
	m_graphCtrl.ClearGraph ( tmpGraphID3 );
	m_graphCtrl.ClearGraph ( tmpGraphID4 );
	m_graphCtrl.ClearGraph ( tmpGraphID5 );
	m_graphCtrl.ClearGraph ( tmpGraphID6 );
	m_graphCtrl.ClearGraph ( tmpGraphID7 );

	m_graphCtrl.ChangeSettings();

	// Update other graph setting according to graph and values of tmpGraphIDs
	m_graphCtrl1.CopySettings(m_graphCtrl,tmpGraphID1,m_refGraphID);
	m_graphCtrl1.CopySettings(m_graphCtrl,tmpGraphID2,m_redGraphID);
	m_graphCtrl1.CopySettings(m_graphCtrl,tmpGraphID3,m_greenGraphID);
	m_graphCtrl1.CopySettings(m_graphCtrl,tmpGraphID4,m_blueGraphID);
	m_graphCtrl2.CopySettings(m_graphCtrl,tmpGraphID5,m_deltaEGraphID);
	m_graphCtrl3.CopySettings(m_graphCtrl,tmpGraphID6,m_ColorTempGraphID);
	m_graphCtrl3.CopySettings(m_graphCtrl,tmpGraphID7,m_refGraphID3);

	m_graphCtrl.RemoveGraph(tmpGraphID7);
	m_graphCtrl.RemoveGraph(tmpGraphID6);
	m_graphCtrl.RemoveGraph(tmpGraphID5);
	m_graphCtrl.RemoveGraph(tmpGraphID4);
	m_graphCtrl.RemoveGraph(tmpGraphID3);
	m_graphCtrl.RemoveGraph(tmpGraphID2);
	m_graphCtrl.RemoveGraph(tmpGraphID1);

	// Parameters... saves itself: series colors, gradient, PDF User Scales
	m_graphCtrl.WriteSettings("Combo Luminance Histo");
	m_graphCtrl1.WriteSettings("Combo RGB Histo");
	m_graphCtrl2.WriteSettings("Combo RGB Histo2");
	m_graphCtrl3.WriteSettings("Combo ColorTemp Histo");

	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnHelp() 
{
	GetConfig () -> DisplayHelp ( HID_FREE_MEASURES, NULL );
}

void CMeasuresHistoView::OnRGBGraphYScale1() 
{
	m_graphCtrl1.SetYScale(0,200);
	m_graphCtrl1.SetYAxisProps("%", 40, 0, 400);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnRGBGraphYScale2() 
{
	m_graphCtrl1.SetYScale(50,150);
	m_graphCtrl1.SetYAxisProps("%", 20, 0, 400);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnRGBGraphYScale3() 
{
	m_graphCtrl1.SetYScale(80,120);
	m_graphCtrl1.SetYAxisProps("%", 10, 0, 400);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnDeltaEGraphYScale1() 
{
	m_graphCtrl2.SetYScale(0,20);
	m_graphCtrl2.SetYAxisProps("", 2, 0, 40);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnDeltaEGraphYScale2() 
{
	m_graphCtrl2.SetYScale(0,5);
	m_graphCtrl2.SetYAxisProps("", 1, 0, 40);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnColortempGraphYScale1() 
{
	m_graphCtrl3.SetYScale(3000,9500);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnColortempGraphYScale2() 
{
	m_graphCtrl3.SetYScale(4000,8000);
	Invalidate(FALSE);
}

void CMeasuresHistoView::OnGraphXScale10()
{
	m_XScale=0;
	GetConfig()->WriteProfileInt("Combo Histo","XScale",m_XScale);
	m_graphCtrl.SetXScale(0,10);
	m_graphCtrl1.SetXScale(0,10);
	m_graphCtrl2.SetXScale(0,10);
	m_graphCtrl3.SetXScale(0,10);
	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnGraphXScale20()
{
	m_XScale=1;
	GetConfig()->WriteProfileInt("Combo Histo","XScale",m_XScale);
	m_graphCtrl.SetXScale(0,20);
	m_graphCtrl1.SetXScale(0,20);
	m_graphCtrl2.SetXScale(0,20);
	m_graphCtrl3.SetXScale(0,20);
	OnUpdate(NULL,NULL,NULL);
}

void CMeasuresHistoView::OnGraphXScale50()
{
	m_XScale=2;
	GetConfig()->WriteProfileInt("Combo Histo","XScale",m_XScale);
	m_graphCtrl.SetXScale(0,50);
	m_graphCtrl1.SetXScale(0,50);
	m_graphCtrl2.SetXScale(0,50);
	m_graphCtrl3.SetXScale(0,50);
	OnUpdate(NULL,NULL,NULL);
}

