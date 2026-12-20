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

// Export.cpp: implementation of the CExport class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ColorHCFR.h"
#include "Export.h"

#include "CSpreadSheet.h"
#include "ExportReplaceDialog.h"
#include "ExportOptionsDialog.h"

#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <setjmp.h>
#include <atlimage.h>
#include "libharu\include\hpdf.h"

#include "DocTempl.h"
#include "RGBHistoView.h"
#include "GraphControl.h"
#include "CxImage\ximage.h"
#include "GammaHistoView.h"
#include "Views\luminancehistoview.h"
#include "colortemphistoview.h"
#include "ciechartview.h"
#include "SatLumHistoView.h"
#include "SatLumShiftView.h"
#include "MultiFrm.h"
#include "Views\MainView.h"
#include "libHCFR\Color.h"
#include "libHCFR\Ti3Export.h"
#include "libHCFR\PdfErrorRule.h"
#include "libHCFR\DeltaEFormulaLabel.h"
#include "libHCFR\PatchSetPairing.h"
jmp_buf env;

// What error_handler needs to know about the export in progress
// (PdfErrorRule.h). reportPath is set only while HPDF_SaveToFile runs, so a
// file error can name the report; loadingImage is set while an optional image
// loads, and an error then is silent; missingGraphs counts the graph images
// SavePDF could not write, left out of the report.
static struct
{
	const char *	reportPath;
	bool			loadingImage;
	int				missingGraphs;
} g_pdfExport = { NULL, false, 0 };

void error_handler  (HPDF_STATUS   error_no,
                HPDF_STATUS   detail_no,
                void         *user_data)
{
	// An image the report embeds is optional (draw_image, draw_image2): an
	// error while one loads leaves it out, and the caller clears the error.
	if ( g_pdfExport.loadingImage )
		return;

	int answer;
	{
		// The strings live in this block so they are destroyed before the
		// longjmp below, which does not run their destructors.
		CString path ( g_pdfExport.reportPath ? g_pdfExport.reportPath : "" );
		CString text, codes, prompt, title;
		switch ( PdfErrorRule::Classify ( error_no, detail_no, g_pdfExport.reportPath != NULL ) )
		{
			case PdfErrorRule::OutputInUse:			text.Format ( IDS_PDFERR_INUSE, (LPCSTR) path ); break;
			case PdfErrorRule::OutputFolderMissing:	text.Format ( IDS_PDFERR_NOFOLDER, (LPCSTR) path ); break;
			case PdfErrorRule::OutputCannotOpen:	text.Format ( IDS_PDFERR_CANNOTOPEN, (LPCSTR) path ); break;
			case PdfErrorRule::OutputWriteFailed:	text.Format ( IDS_PDFERR_WRITE, (LPCSTR) path ); break;
			case PdfErrorRule::OutOfMemory:			text.LoadString ( IDS_PDFERR_MEMORY ); break;
			default:								text.LoadString ( IDS_PDFERR_GENERIC ); break;
		}
		codes.Format ( IDS_PDFERR_CODES, (HPDF_UINT) error_no, (HPDF_UINT) detail_no );
		prompt.LoadString ( IDS_PDFERR_CONTINUE );
		title.LoadString ( IDS_PDFERR_TITLE );
		answer = GetColorApp()->InMeasureMessageBox ( text + "\n\n" + codes + "\n\n" + prompt, title, MB_YESNO );
	}
	if ( answer != IDYES )
		longjmp(env, 1);
}

// %APPDATA%\color: the logo is read from it and the graph images are written
// to it.
static CString PdfImageFolder ()
{
	const char * path = getenv ( "APPDATA" );
	return CString ( path ? path : "" ) + "\\color";
}

// Loads an image the report can do without. NULL, with no message, when the
// file is not there (checked first, so libharu is never asked to open it) or
// libharu cannot read it; the caller clears the error a failed load leaves.
static HPDF_Image LoadOptionalPng ( HPDF_Doc pdf, const char * path )
{
	DWORD attributes = GetFileAttributes ( path );
	if ( attributes == INVALID_FILE_ATTRIBUTES || ( attributes & FILE_ATTRIBUTE_DIRECTORY ) )
		return NULL;
	g_pdfExport.loadingImage = true;
	HPDF_Image image = HPDF_LoadPngImageFromFile ( pdf, path );
	g_pdfExport.loadingImage = false;
	return image;
}

void
draw_image (HPDF_Doc     pdf,
            const char  *filename,
            float        x,
            float        y,
            const char  *text)
{
#ifdef __WIN32__
    const char* FILE_SEPARATOR = "\\";
#else
    const char* FILE_SEPARATOR = "/";
#endif
    char filename1[255];

    HPDF_Page page = HPDF_GetCurrentPage (pdf);
    HPDF_Image image;
	char * path;
	path = getenv("APPDATA");
	if (!path) path = "";
    _snprintf(filename1, sizeof(filename1), "%s%s%s", path, FILE_SEPARATOR, filename);
    filename1[sizeof(filename1)-1] = 0;

    /* The logo is optional: a missing or unreadable logo.png leaves it out of
       the report, with no message (LoadOptionalPng). */
    image = LoadOptionalPng (pdf, filename1);

    /* Draw the logo at a fixed display height (in points), preserving aspect
       ratio, so its on-page size does not depend on the source PNG's pixel
       resolution. Passing the raw pixel dimensions to HPDF_Page_DrawImage made
       the size == pixels (1px -> 1pt): a 100x100 logo rendered 100pt tall and
       ran off the top of the page. Guard against a failed load (NULL image)
       instead of dereferencing it. */
    if ( image )
    {
        const HPDF_REAL logoHeight = 72.0f;                 /* 1 inch */
        HPDF_REAL imgW = (HPDF_REAL) HPDF_Image_GetWidth (image);
        HPDF_REAL imgH = (HPDF_REAL) HPDF_Image_GetHeight (image);
        HPDF_REAL logoWidth = ( imgH > 0 ) ? ( logoHeight * imgW / imgH ) : logoHeight;
        HPDF_Page_DrawImage (page, image, x, y, logoWidth, logoHeight);
    }
    else
        /* Clear the error the failed PNG load left on the doc; otherwise a
           later HPDF_SaveToFile that actually succeeds still returns
           HPDF_CheckError() and re-fires error_handler on a good save. */
        HPDF_ResetError (pdf);

    /* Print the text. */
    HPDF_Page_BeginText (page);
    HPDF_Page_SetTextLeading (page, 16);
    HPDF_Page_MoveTextPos (page, x, y);
    HPDF_Page_ShowTextNextLine (page, text);
    HPDF_Page_EndText (page);
}
void
draw_image2 (HPDF_Doc     pdf,
            const char  *filename,
            float        x,
            float        y,
            const char  *text)
{
#ifdef __WIN32__
    const char* FILE_SEPARATOR = "\\";
#else
    const char* FILE_SEPARATOR = "/";
#endif
    char filename1[255];

	int wX = 300 , wY = 200;
	HPDF_Page page = HPDF_GetCurrentPage (pdf);
    HPDF_Image image;
	char * path;
	path = getenv("APPDATA");
	if (!path) path = "";
	_snprintf(filename1, sizeof(filename1), "%s%s%s", path, FILE_SEPARATOR, filename);
    filename1[sizeof(filename1)-1] = 0;

    /* A graph image SavePDF could not write is left out of the report and
       counted, so SavePDF says once, at the end, which folder it could not
       write to (a missing or read-only %APPDATA%\color). */
    image = LoadOptionalPng (pdf, filename1);
    if ( ! image )
        g_pdfExport.missingGraphs ++;

    /* Draw image to the canvas. Guard against a failed load (NULL image):
       drawing a NULL handle here is what crashes the app when a source PNG is
       missing and the user clicks "Yes to continue" past the error. */
    if ( image )
        HPDF_Page_DrawImage (page, image, x, y, wX, wY);
    else
        /* Clear the failed-load error so a successful save doesn't re-fire
           error_handler (see draw_image). */
        HPDF_ResetError (pdf);

    /* libharu has copied the image; remove the file so that, when the next
       graph cannot be written, its place stays empty instead of showing
       this graph again. */
    DeleteFile ( filename1 );

    /* Print the text. */
    HPDF_Page_BeginText (page);
    HPDF_Page_SetTextLeading (page, 12);
    HPDF_Page_MoveTextPos (page, x, y);
    HPDF_Page_ShowTextNextLine (page, text);
    HPDF_Page_EndText (page);
}
void
draw_line  (HPDF_Page    page,
            float        x,
            float        y,
            const char  *label)
{
    HPDF_Page_BeginText (page);
    HPDF_Page_MoveTextPos (page, x, y - 10);
    HPDF_Page_ShowText (page, label);
    HPDF_Page_EndText (page);

    HPDF_Page_MoveTo (page, x, y - 15);
    HPDF_Page_LineTo (page, x + 600, y - 15);
    HPDF_Page_Stroke (page);
}
// check the Excel-ODBC driver is installed
bool IsExcelDriverInsalled()
{
    // TODO: there is an annoying issue with ODBC calls when using 
    // the staic libraries, this is only used to turn off a menu so
    // probably ok to diable for now
    return true;
#ifdef NEVER
	char szBuf[2001];
	WORD cbBufMax = 2000;
	WORD cbBufOut;
	char *pszBuf = szBuf;

	// Get the names of the installed drivers ("odbcinst.h" has to be included )
	if(!SQLGetInstalledDrivers(szBuf,cbBufMax,& cbBufOut))
	{
		return false;
	}
	
	// Search for the driver...
	do
	{
		if( strstr( pszBuf, "Excel" ) != 0 )
		{
			// Found !
			return true;
		}
		pszBuf = strchr( pszBuf, '\0' ) + 1;
	}
	while( pszBuf[1] != '\0' );
	return false;
#endif
}
void
draw_rect (HPDF_Page     page,
           double        x,
           double        y,
		   double		 w,
		   double		 h,
		   double		off,
           const char   *label)
{
    HPDF_Page_BeginText (page);
    HPDF_Page_MoveTextPos (page, x, y - off);
    HPDF_Page_ShowText (page, label);
    HPDF_Page_EndText (page);

	HPDF_Page_Rectangle(page, x, y, w, h);
}
//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

char *legendXYZ[3]={"X","Y","Z"};
char *legendRGB[3]={"R","G","B"};
char *legendRawXYZ[3]={"Raw X","Raw Y","Raw Z"};
char *legendStimRGB[3]={"Stim R","Stim G","Stim B"};
char *legendRow1cc[3]={"X","Z","G"};
char *legendRow2cc[3]={"Y","R","B"};
char *legendSensor[3]={"Rc","Gc","Bc"};
char *primariesName[6]={"Red","Green","Blue","Yellow","Cyan","Magenta"};

CExport::CExport(CDataSetDoc *pDoc, ExportType type)
{
	m_pDoc=pDoc;
	m_type=type;
	m_doReplace=false;
	m_doBackup=false;
	m_numToReplace=1;
	m_numExistingMeasures=0;
	m_fileName="colorHCFR.xls";
	m_separator=";";
	// Default the extra columns OFF so the default block layout matches
	// pre-raw-retention exports (Append/Replace need consistent heights);
	// remember the user's last choice across sessions.
	m_bExportRaw = GetConfig()->GetProfileInt("Export","IncludeRawColumns",0) != 0;
	m_bExportStimulus = GetConfig()->GetProfileInt("Export","IncludeStimulusColumns",0) != 0;
}

CExport::~CExport()
{

}

bool CExport::Save()
{
	// The .ti3 export has its own flow: no column options, no append/replace,
	// one file per source (SaveTi3).
	if ( m_type == TI3 )
		return SaveTi3();

	char *ext[4]={"xls","csv","icc","pdf"};
	char *filter[4]={"Excel files (*.xls)|*.xls||","CSV files (*.cvs)|*.csv||","ICC files (*.icc)|*.icc||","PDF files (*.pdf)|*.pdf||"};
	CString	Msg, Title;
	int flag;

	flag = OFN_HIDEREADONLY;
	if (m_type == PDF)
		flag += flag | OFN_OVERWRITEPROMPT;

	// For the tabular data exports (XLS/CSV), let the user choose whether to
	// include the raw sensor XYZ and/or the RGB stimulus values. PDF/ICC exports
	// are unaffected.
	if ( m_type == XLS || m_type == CSV )
	{
		CExportOptionsDialog optionsDialog;
		optionsDialog.m_bExportRaw = m_bExportRaw ? TRUE : FALSE;
		optionsDialog.m_bExportStimulus = m_bExportStimulus ? TRUE : FALSE;
		if ( optionsDialog.DoModal() != IDOK )
			return false;
		m_bExportRaw = ( optionsDialog.m_bExportRaw != FALSE );
		m_bExportStimulus = ( optionsDialog.m_bExportStimulus != FALSE );
		GetConfig()->WriteProfileInt("Export","IncludeRawColumns", m_bExportRaw ? 1 : 0);
		GetConfig()->WriteProfileInt("Export","IncludeStimulusColumns", m_bExportStimulus ? 1 : 0);
	}

	CFileDialog fileSaveDialog( FALSE, ext[(int)m_type], NULL, flag, filter[(int)m_type]);


	if(fileSaveDialog.DoModal()!=IDOK)
		return false;

	CString SheetOrSeparator="GeneralSheet";

	m_fileName=fileSaveDialog.GetPathName();
	
	if(m_type == CSV)	// Format filename to append sheet name easily
	{
		m_fileName.Replace(".csv","");
		int n=m_fileName.Find(SheetOrSeparator,0);
		if(n != -1)
			m_fileName=m_fileName.Left(n-1);
	}

	if(m_type != PDF)
	{
		CFile testFile;
		BOOL testFileRes=testFile.Open(fileSaveDialog.GetPathName(),CFile::shareDenyNone|CFile::modeRead);
		if (testFileRes)
		{
			testFile.Close();
	
			CString aFileName;
			if(m_type == CSV)
			{
				aFileName=m_fileName+"."+SheetOrSeparator+".csv";
				SheetOrSeparator=m_separator;
			}
			else
				aFileName=m_fileName;

			CSpreadSheet generalSS(aFileName,SheetOrSeparator,false);

			CExportReplaceDialog replaceDialog;
			bool measureFound=false;
			int measureCount=0;
			for(int i=2;i<=generalSS.GetTotalRows();i++)
			{
				CRowArray rows;
				if(generalSS.ReadRow(rows,i))
				{
					replaceDialog.AddMeasure(rows.GetAt(0)+": "+rows.GetAt(1)+" du "+rows.GetAt(2));
					measureFound=true;
					measureCount++;
				}
			}
			m_numExistingMeasures=measureCount;

			if(measureFound)
			{
				int res=replaceDialog.DoModal();

				if(res==IDCANCEL)
					return false;

				m_numToReplace=replaceDialog.GetSelectedMeasure()+1;
				m_doReplace=replaceDialog.IsReplaceRadioChecked();
			}
			else
			{
				Msg.LoadString ( IDS_NOMEASURES );
				Title.LoadString ( IDS_EXPORT );
				if(GetColorApp()->InMeasureMessageBox(Msg,Title,MB_YESNO)!=IDYES)
					return false;
			}
		}
	}
	
	if (m_type == PDF)
		return SavePDF();
	else
		return SaveSheets();
}

// The report's dE figures are the members the view's page pass in SavePDF
// leaves behind. The caption code stores a page's figure only when that page
// has a dE to show (dEcnt > 0), so without this a series that has none now -
// a deleted gray scale, an empty saturation or color checker series - printed
// whatever an earlier state of the document left there. Cleared before each
// pass, such a series prints "No data". Only the report reads these members.
static void ResetReportDE ( CMainView * pMainView )
{
	pMainView->dEavg_gs = 0.0; pMainView->dEmax_gs = 0.0;
	pMainView->dEavg_cc = 0.0; pMainView->dEmax_cc = 0.0;
	pMainView->dEavg_sr = 0.0; pMainView->dEmax_sr = 0.0;
	pMainView->dEavg_sg = 0.0; pMainView->dEmax_sg = 0.0;
	pMainView->dEavg_sb = 0.0; pMainView->dEmax_sb = 0.0;
	pMainView->dEavg_sy = 0.0; pMainView->dEmax_sy = 0.0;
	pMainView->dEavg_sc = 0.0; pMainView->dEmax_sc = 0.0;
	pMainView->dEavg_sm = 0.0; pMainView->dEmax_sm = 0.0;
}

bool CExport::SavePDF()
{
    HPDF_Doc  pdf;
    HPDF_Font font,font2,fontg;
    HPDF_Page page,page2;
    HPDF_Destination dst;
	CString afileName = m_fileName;
	int dX = 1200, dY = 900;
	CDataSetDoc *pDataRef = GetDataRef();
	CView *pView;
	POSITION		pos;
	double CR = 0.0;

	// The graphs are drawn with m_bWhiteBkgndOnFile off. The user's setting
	// comes back on every way out of SavePDF: on success, when HPDF_New fails,
	// and when the user answers No in error_handler. That longjmp lands in
	// this function's own setjmp, after this guard was made, and the function
	// then returns normally, so the guard's destructor runs.
	struct WhiteBkgndRestore
	{
		BOOL saved;
		~WhiteBkgndRestore () { GetConfig()->m_bWhiteBkgndOnFile = saved; }
	} whiteBkgndRestore = { GetConfig()->m_bWhiteBkgndOnFile };
	GetConfig()->m_bWhiteBkgndOnFile=FALSE;
	pos = m_pDoc -> GetFirstViewPosition ();
	pView = m_pDoc -> GetNextView ( pos );
	int current_mode = ((CMainView*)pView)->m_displayMode;
	// The dE figures are collected by putting the view through its pages
	// (below), which leaves it on the gray-scale page, and the CIE chart drawn
	// for the report reads the view's page (CCIEChartGrapher::DrawChart), so
	// the view stays there for the whole export, as it always has. It goes
	// back to the page the user was on, its grid rebuilt (UpdateAllGrids runs
	// InitGrid, which owns the row count, then UpdateGrid), on every way out,
	// for the same reason as the guard above. The mode combo is never changed
	// by the export, so it matches the grid again.
	struct DisplayModeRestore
	{
		CMainView * pMainView;
		int saved;
		~DisplayModeRestore () { pMainView->m_displayMode = saved; pMainView->UpdateAllGrids (); }
	} displayModeRestore = { (CMainView*)pView, current_mode };
	ResetReportDE ( (CMainView*)pView );
	((CMainView*)pView)->m_displayMode = 11;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 10;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 9;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 8;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 7;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 6;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 5;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 1;
	((CMainView*)pView)->UpdateAllGrids();
	((CMainView*)pView)->m_displayMode = 0;
	((CMainView*)pView)->UpdateAllGrids();

	double dEavg_cc = ((CMainView*)pView)->dEavg_cc;
	double dEavg_gs = ((CMainView*)pView)->dEavg_gs;
	double dEmax_cc = ((CMainView*)pView)->dEmax_cc;
	double dEmax_gs = ((CMainView*)pView)->dEmax_gs;
	double dEavg_sr = ((CMainView*)pView)->dEavg_sr;
	double dEmax_sr = ((CMainView*)pView)->dEmax_sr;
	double dEavg_sg = ((CMainView*)pView)->dEavg_sg;
	double dEmax_sg = ((CMainView*)pView)->dEmax_sg;
	double dEavg_sb = ((CMainView*)pView)->dEavg_sb;
	double dEmax_sb = ((CMainView*)pView)->dEmax_sb;
	double dEavg_sy = ((CMainView*)pView)->dEavg_sy;
	double dEmax_sy = ((CMainView*)pView)->dEmax_sy;
	double dEavg_sc = ((CMainView*)pView)->dEavg_sc;
	double dEmax_sc = ((CMainView*)pView)->dEmax_sc;
	double dEavg_sm = ((CMainView*)pView)->dEavg_sm;
	double dEmax_sm = ((CMainView*)pView)->dEmax_sm;

	double White = m_pDoc->GetMeasure()->GetOnOffWhite().GetY();
	double Black = m_pDoc->GetMeasure()->GetOnOffBlack().GetY();
	if (Black > 0)
		CR = White /Black;

	g_pdfExport.reportPath = NULL;
	g_pdfExport.loadingImage = false;
	g_pdfExport.missingGraphs = 0;
	/* A graph image left from an earlier export must never stand in for one
	   this export could not write (draw_image2). */
	DeleteFile ( PdfImageFolder () + "\\temp.png" );

    pdf = HPDF_New (error_handler, NULL);

    if (!pdf) {
		CString	Msg, Title;
		Msg.LoadString ( IDS_ERREXPORT );
		Title.LoadString ( IDS_EXPORT );
		GetColorApp()->InMeasureMessageBox(Msg+afileName+"error: cannot create PdfDoc object\n"+m_errorStr,Title,MB_OK);
        return false;
    }

    /* error-handler */
    if (setjmp(env)) {
        g_pdfExport.reportPath = NULL;
        g_pdfExport.loadingImage = false;
        HPDF_Free (pdf);
        return false;
    }
    
	/* create default-font */
    font = HPDF_GetFont (pdf, "Helvetica-Oblique", NULL);
    font2 = HPDF_GetFont (pdf, "Helvetica", NULL);
    fontg = HPDF_GetFont (pdf, "Symbol", NULL);
	HPDF_SetCompressionMode(pdf, HPDF_COMP_ALL);

    /* add a new page object. */
    page = HPDF_AddPage (pdf);
	HPDF_Page_SetSize (page, HPDF_PAGE_SIZE_LETTER, HPDF_PAGE_PORTRAIT);
    dst = HPDF_Page_CreateDestination (page);
    HPDF_Destination_SetXYZ (dst, 0, HPDF_Page_GetHeight (page), 1);
    HPDF_SetOpenAction(pdf, dst);

    HPDF_Page_BeginText (page);
    HPDF_Page_SetFontAndSize (page, font, 14);
    HPDF_Page_MoveTextPos (page, HPDF_Page_GetWidth (page) - 300, HPDF_Page_GetHeight (page) - 20);
    HPDF_Page_ShowText (page, "System data for file: "+m_pDoc->GetTitle());
    HPDF_Page_SetFontAndSize (page, font, 12);
    HPDF_Page_SetTextLeading (page, 14);
    HPDF_Page_ShowTextNextLine (page, "Sensor: "+m_pDoc->GetSensor()->GetName());
	if (m_pDoc->GetGenerator()->GetName() == "View images")
	{
		CString dName;
		int d = GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE);
		switch (d)
		{
		case 0:
			dName = " [GDI]";
			break;
		case 3:
			dName = " [GDI - no background]";
			break;
		case 2:
			dName = " [madTPG]";
			break;
		case 4:
			dName = " [Chromecast]";
			break;
		case 5:
			dName = " [GDI - detached window]";
			break;
		case 6:
			dName = " [Raspberry Pi]";
			break;
		}
	    HPDF_Page_ShowTextNextLine (page, "Generator: "+m_pDoc->GetGenerator()->GetName()+dName);
	}
	else
	    HPDF_Page_ShowTextNextLine (page, "Generator: "+m_pDoc->GetGenerator()->GetName());

	CString info=m_pDoc->GetMeasure()->GetInfoString();
	int b1 = info.Find('\n', 0);
	CString line1 = info.Left(b1);
    HPDF_Page_ShowTextNextLine (page, line1);
	info = info.Mid(b1+1);
	b1 = info.Find('\n', 0);
	line1 = info.Left(b1);
	HPDF_Page_ShowTextNextLine (page, line1);
	info = info.Mid(b1+1);
	b1 = info.Find('\n', 0);
	line1 = info.Left(b1);
	HPDF_Page_ShowTextNextLine (page, line1);
    HPDF_Page_SetFontAndSize (page, font2, 10);
    HPDF_Page_SetTextLeading (page, 10);
	HPDF_Page_EndText (page);

	HPDF_Page_SetLineWidth (page, 2);
	HPDF_Page_SetRGBStroke (page, (HPDF_REAL)0.5, (HPDF_REAL)0.5, (HPDF_REAL)0.7);
	HPDF_Page_SetLineCap (page, HPDF_ROUND_END);
	draw_line (page, 6, HPDF_Page_GetHeight (page) - 95, "");

    HPDF_Page_SetLineWidth (page, 5);
	HPDF_Page_SetRGBStroke (page, (HPDF_REAL)0.8314, (HPDF_REAL)0.6863, (HPDF_REAL)0.2157);
	draw_rect (page, 3, 3, HPDF_Page_GetWidth (page) - 6, HPDF_Page_GetHeight (page) - 5, 10, "");
    HPDF_Page_Stroke (page);

    HPDF_Page_SetLineWidth (page, 2);
	HPDF_Page_SetRGBStroke (page, (HPDF_REAL)0.4, (HPDF_REAL)0.0, (HPDF_REAL)0.0);
	draw_rect (page, 6 + 300, 20, 298, 200, 10, "Summary");
    HPDF_Page_Stroke (page);

	CString dEform;
	char str[100];
	if (White > 0 && Black < 0.000001)
		sprintf(str,"White: %.2f cd/m^2 Black: %.4f cd/m^2 CR: Infinite", White, Black);
	else if (CR > 0)
		sprintf(str,"White: %.2f cd/m^2 Black: %.4f cd/m^2 CR: %.0f:1", White, Black, CR);
	else
		sprintf(str,"White: %.2f cd/m^2 Black: %.4f cd/m^2 CR: N/A", White, Black);

	HPDF_Page_BeginText (page);
	HPDF_Page_SetFontAndSize (page, font2, 9);
	HPDF_Page_TextRect(page,311,215,601,160,str,HPDF_TALIGN_CENTER,NULL);
	HPDF_Page_SetTextLeading (page, 14);
	// one name per formula (DeltaEFormulaLabel): the gray line names what grades
	// a gray, the formula line what grades a color
	dEform = CString ( " [" ) + DeltaEFormulaLabel ( GetConfig()->m_dE_form, DE_LABEL_GRAY ) + "]";

	CString dEform2 = CString ( " [" ) + DeltaEFormulaLabel ( GetConfig()->m_dE_form, DE_LABEL_COLOR ) + "]";
	dEform += GetConfig()->m_dE_gray==0?" [Relative Y]":(GetConfig ()->m_dE_gray == 1?" [Absolute Y w/gamma]":" [Absolute Y w/o gamma]");

	double nCount = m_pDoc -> GetMeasure () -> GetGrayScaleSize ();
	double Gamma = GetConfig()->m_GammaAvg;
	double Offset;
	bool isHDR = (GetConfig()->m_GammaOffsetType == 5 || GetConfig()->m_GammaOffsetType== 7);
	if (nCount > 0 && !isHDR )
	{
		if ( m_pDoc->ComputeGammaAndOffset(&Gamma, &Offset, 1, 1, nCount, false) )
			sprintf(str,"Average measured gamma: %.2f, Color dE formula: %s",Gamma,(LPCTSTR)dEform2);
		else	// no fit (an invalid black): no gamma to print, never the 1.0 placeholder
			sprintf(str,"Average measured gamma: No data, Color dE formula: %s",(LPCTSTR)dEform2);
	}
	else
	{
		if (isHDR && nCount)
			sprintf(str,"Average measured gamma: HDR mode");
		else
			sprintf(str,"Average measured gamma: No data");
	}
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_gs > 0)
		sprintf(str,"Grayscale dE: %.2f/%.2f", dEavg_gs, dEmax_gs);
	else
		sprintf(str,"Grayscale dE: No data");

	HPDF_Page_ShowTextNextLine (page, str + dEform);
	double YWhite = m_pDoc->GetMeasure()->GetPrimeWhite().GetY();
	double RefWhite = 1.0;
	CColor rColor = m_pDoc->GetMeasure()->GetRedPrimary();
	CColor gColor = m_pDoc->GetMeasure()->GetGreenPrimary();
	CColor bColor = m_pDoc->GetMeasure()->GetBluePrimary();
	CColor yColor = m_pDoc->GetMeasure()->GetYellowSecondary();
	CColor cColor = m_pDoc->GetMeasure()->GetCyanSecondary();
	CColor mColor = m_pDoc->GetMeasure()->GetMagentaSecondary();
	double dEr=0,dEg=0,dEb=0,dEy=0,dEc=0,dEm=0;
	CColor NoDataColor;
	CColorReference  bRef = ((GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)?ContainerTransportReference(GetColorReference()):(GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)?CColorReference(HDTV):GetColorReference());
	double tmWhite = TmDiffuseWhiteNits(NoDataColor, NoDataColor);

	// the measures grid's primaries normalisation (CMeasure::GetPrimaryDENorm)
	PrimaryDENorm pn = m_pDoc->GetMeasure()->GetPrimaryDENorm(YWhite, 1);
	YWhite = pn.yWhite;
	RefWhite = pn.refWhite;
	// dE ITP in PQ HDR10: no measured white enters (CMeasure::IsDEWhiteFree)
	const bool bPrimItpFree = m_pDoc->GetMeasure()->IsDEWhiteFree ( DEITP_REF_PRIMARY, 1, true );
	const double sPrimItp = m_pDoc->GetMeasure()->GetHDRRefScale();

	if (rColor.isValid())
	 dEr = rColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefPrimary(0, rColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (gColor.isValid())
	 dEg = gColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefPrimary(1, gColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (bColor.isValid())
	 dEb = bColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefPrimary(2, bColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (yColor.isValid())
	 dEy = yColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefSecondary(0, yColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (cColor.isValid())
	 dEc = cColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefSecondary(1, cColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (mColor.isValid())
	 dEm = mColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefSecondary(2, mColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	// dE ITP (formula 7): no figure against a reference not established in
	// cd/m2 (CMeasure::IsDEFigureShown; GetPrimaryDENorm(..., 1) above).
	const bool bPrimShowDE = m_pDoc->GetMeasure()->IsDEFigureShown ( DEITP_REF_PRIMARY, 1, true );
	if ( bPrimShowDE )
		sprintf(str,"Primary dE:     Red %.2f, Green %.2f, Blue %.2f",dEr,dEg,dEb);
	else
		sprintf(str,"Primary dE:     -");
	HPDF_Page_ShowTextNextLine (page, str);
	if ( bPrimShowDE )
		sprintf(str,"Secondary dE: Yellow %.2f, Cyan %.2f, Magenta %.2f",dEy,dEc,dEm);
	else
		sprintf(str,"Secondary dE: -");
	HPDF_Page_ShowTextNextLine (page, str);
	

	dEform = "Color checker sequence";
	switch (GetConfig()->m_CCMode)
	{
	case 0:
		dEform += " [GCD Classic]";
		break;
	case 1:
		dEform += " [MCD Classic]";
		break;
	case 2:
		dEform += " [Pantone Skin]";
		break;
	case 3:
		dEform += " [CalMAN Classic]";
		break;
	case 4:
		dEform += " [CalMAN Skin]";
		break;
	case 5:
		dEform += " [Chromapure Skin]";
		break;
	case 6:
		dEform += " [CalMAN SG]";
		break;
	case 7:
		dEform += " [CalMAN 10 pt Lum.]";
		break;
	case 8:
		dEform += " [CalMAN 4 pt Lum.]";
		break;
	case 9:
		dEform += " [CalMAN 5 pt Lum.]";
		break;
	case 10:
		dEform += " [CalMAN 10 pt Lum.]";
		break;
	case 11:
		dEform += " [CalMAN 4 pt Sat.(100AMP)]";
		break;
	case 12:
		dEform += " [CalMAN 4 pt Sat.(75AMP)]";
		break;
	case 13:
		dEform += " [CalMAN 5 pt Sat.(100AMP)]";
		break;
	case 14:
		dEform += " [CalMAN 5 pt Sat.(75AMP)]";
		break;
	case 15:
		dEform += " [CalMAN 10 pt Sat.(100AMP)]";
		break;
	case 16:
		dEform += " [CalMAN 10 pt Sat.(75AMP)]";
		break;
	case 17:
		dEform += " [CalMAN near black]";
		break;
	case 18:
		dEform += " [CalMan dynamic range]";
		break;
	case 19:
		dEform += " [Random 250]";
		break;
	case 20:
		dEform += " [Random 500]";
		break;
	case 21:
		dEform += " [User]";
		break;
	}

	HPDF_Page_SetRGBFill(page, (HPDF_REAL).1, 0, (HPDF_REAL).8);
	HPDF_Page_ShowTextNextLine (page, dEform);
	HPDF_Page_SetGrayFill(page, 0);

	if (dEavg_cc > 0)
		sprintf(str,"Colorchecker dE:          %.2f/%.2f", dEavg_cc, dEmax_cc);
	else
		sprintf(str,"Colorchecker dE:          No data");
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_sr > 0)
		sprintf(str,"Red Saturation dE:        %.2f/%.2f", dEavg_sr, dEmax_sr);
	else
		sprintf(str,"Red Saturation dE:        No data");
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_sg > 0)
		sprintf(str,"Green Saturation dE:     %.2f/%.2f", dEavg_sg, dEmax_sg);
	else
		sprintf(str,"Green Saturation dE:     No data");
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_sb > 0)
		sprintf(str,"Blue Saturation dE:       %.2f/%.2f", dEavg_sb, dEmax_sb);
	else
		sprintf(str,"Blue Saturation dE:       No data");
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_sy > 0)
		sprintf(str,"Yellow Saturation dE:    %.2f/%.2f", dEavg_sy, dEmax_sy);
	else
		sprintf(str,"Yellow Saturation dE:    No data");
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_sc > 0)
		sprintf(str,"Cyan Saturation dE:      %.2f/%.2f", dEavg_sc, dEmax_sc);
	else
		sprintf(str,"Cyan Saturation dE:      No data");
	HPDF_Page_ShowTextNextLine (page, str);

	if (dEavg_sm > 0)
		sprintf(str,"Magenta Saturation dE: %.2f/%.2f", dEavg_sm, dEmax_sm);
	else
		sprintf(str,"Magenta Saturation dE: No data");
	HPDF_Page_ShowTextNextLine (page, str);
	
	sprintf(str,"dE values are avg/max");
    HPDF_Page_SetFontAndSize (page, font, 6);
	HPDF_Page_ShowTextNextLine (page, str);
	HPDF_Page_SetFontAndSize (page, font2, 9);

	HPDF_Page_EndText (page);

	CString datetime = CTime::GetCurrentTime().Format("%#c");
	draw_image (pdf, "color\\logo.png", 6, HPDF_Page_GetHeight (page) - 89,
                "Calibration report for "+ datetime + (pDataRef&&pDataRef!=m_pDoc?" [page 1]":""));

	
	//RGB graph
	CRGBGrapher pRGB;
	CRect Rect(0,0,dX,dY);
	pRGB.UpdateGraph(m_pDoc);	
	CDC ScreenDC;
	ScreenDC.CreateDC ( "DISPLAY", NULL, NULL, NULL );
	CDC MemDC, MemDC2;
	MemDC.CreateCompatibleDC(&ScreenDC);
	MemDC2.CreateCompatibleDC(&ScreenDC);
	CBitmap Bmp;
	Bmp.CreateCompatibleBitmap(&ScreenDC, Rect.Width(),Rect.Height());
	ScreenDC.DeleteDC();
	MemDC.SelectObject(&Bmp);
	MemDC2.SelectObject(&Bmp);
	pRGB.m_graphCtrl.DrawGraphs(&MemDC, Rect);
	pRGB.m_graphCtrl.SaveGraphs(&pRGB.m_graphCtrl2, NULL, NULL, FALSE, 1);	
	draw_image2(pdf, "color\\temp.png", 6, HPDF_Page_GetHeight (page) - 320, "Grayscale/Grayscale dE");

	//Gamma-CT graph

	CLuminanceGrapher pLUM;
	CGammaGrapher pGAMMA;

	CColorTempGrapher pCT;

	if (isHDR)
	{
		pLUM.UpdateGraph(m_pDoc);	
		pLUM.m_graphCtrl.DrawGraphs(&MemDC, Rect);
	}
	else
	{
		pGAMMA.UpdateGraph(m_pDoc);	
		pGAMMA.m_graphCtrl.DrawGraphs(&MemDC, Rect);
	}

	pCT.UpdateGraph(m_pDoc);
	pCT.m_graphCtrl.DrawGraphs(&MemDC2, Rect);

	if (isHDR)
	{
		pCT.m_graphCtrl.SaveGraphs(&pLUM.m_graphCtrl, NULL, NULL, FALSE, 4);	
		draw_image2(pdf, "color\\temp.png", 6 + 300, HPDF_Page_GetHeight (page) - 320, "Correlated Color Temperature/EOTF");
	}
	else
	{
		pCT.m_graphCtrl.SaveGraphs(&pGAMMA.m_graphCtrl, NULL, NULL, FALSE, 2);	
		draw_image2(pdf, "color\\temp.png", 6 + 300, HPDF_Page_GetHeight (page) - 320, "Correlated Color Temperature/Gamma");
	}

	char * path;
	char filename1[255];
	path = getenv("APPDATA");
	if (!path) path = "";
    _snprintf(filename1, sizeof(filename1), "%s\\color\\temp.png", path);
    filename1[sizeof(filename1)-1] = 0;

//CIE Chart
	CCIEChartGrapher pCIE;
	pCIE.SaveGraphFile(m_pDoc,CSize(dX,dY),filename1,2,95,TRUE);
	CColorReference cRef = GetColorReference();
	CString sName = GetColorStandardName(cRef.m_standard);
	draw_image2(pdf, "color\\temp.png", 6, HPDF_Page_GetHeight (page) - 320 - 230, "CIE Diagram "+sName);
	
//SATS/LUM Chart

	CSatLumGrapher pSat;
	CSatLumShiftGrapher pShift;
	pSat.UpdateGraph(m_pDoc);	
	pShift.UpdateGraph(m_pDoc);	
	pSat.m_graphCtrl.DrawGraphs(&MemDC, Rect);
	pShift.m_graphCtrl.DrawGraphs(&MemDC2, Rect);
	pSat.m_graphCtrl.SaveGraphs(&pShift.m_graphCtrl, &pShift.m_graphCtrl2, NULL, FALSE, 3);	

	draw_image2(pdf, "color\\temp.png", 6 + 300, HPDF_Page_GetHeight (page) - 320 - 230, "Saturation Sweep Luminance/Shifts");

//Color comparator
	CColor aColor, aReference;
	ColorRGB aMeasure, aRef;
	int i=0,j=0,k=0,mx=24,my=50;
	int nColors=GetConfig()->GetCColorsSize();
	int mi = nColors;
	double dE=0.0;
	char str2[10];
	if (GetConfig()->m_colorStandard != HDTVa && GetConfig()->m_colorStandard != HDTVb )
		YWhite = m_pDoc->GetMeasure()->GetPrimeWhite().GetY();
	else
		YWhite = m_pDoc->GetMeasure()->GetOnOffWhite().GetY();

	// A user patch list's points: the list point white the grid's patch-list
	// page judges them against (CMeasure::GetListPointWhiteSource,
	// ListPointDEWhiteY) in place of YWhite, before the HDR10 normalization
	// below, as the page applies it. With none (bCCNoWhite) the swatches keep
	// YWhite, as the comparator keeps the measured swatch, and no dE is
	// printed. Every built-in set, and a measured prime white, keep YWhite.
	bool bCCNoWhite = false;
	// dE ITP (formula 7): no color checker figure against a reference not
	// established in cd/m2 (CMeasure::IsDEFigureShown).
	const bool bCCShowDE = m_pDoc->GetMeasure()->IsDEFigureShown ( DEITP_REF_CC, 0, true );
	// dE ITP in PQ HDR10: the figure needs no list white (IsDEWhiteFree)
	const bool bCCItpFree = m_pDoc->GetMeasure()->IsDEWhiteFree ( DEITP_REF_CC, 0, true );
	const double sItp = m_pDoc->GetMeasure()->GetHDRRefScale();
	{
		CColor listWhite;
		const ShownWhiteSource listWhiteSource = m_pDoc->GetMeasure()->GetListPointWhiteSource ( & listWhite );
		bCCNoWhite = ! ListPointDEWhiteY ( listWhiteSource, listWhite, YWhite, & YWhite );
	}

	RefWhite = 1.0;
	if (GetConfig()->m_GammaOffsetType == 5)
	{
		if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
			YWhite = m_pDoc->GetMeasure()->GetGrayScaleWhite().GetY() ;
		else
		{
			// Unified HDR convention (matches the measures grid): references are
			// GetHDRRefScale-scaled below, measured white unrescaled. The manual
			// generator keeps the legacy pair, because the grid does too
			// (UpdateGrid/InitGrid gate the scale on enumManual) - the export must
			// reproduce the on-screen numbers.
			RefWhite = YWhite / (tmWhite) ;
			if (GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual)
				YWhite = YWhite * 94.37844 / (tmWhite) ;
		}
	}

	int ri = 6;

	if (nColors > 24)
	{
		mx = 24;
		my = 33;
		ri = 6; //6x6
	}

	if (nColors > 36)
	{
		mx = 18;
		my = 33;
		ri = 8; //8x6
	}

	if (nColors > 48)
	{
		mx = 18;
		my = 25;
		ri = 8; //8x8
	}

	if (nColors > 64)
	{
		mx = 12;
		my = 25;
		ri = 12;
	}

	if (nColors > 96)
		mi = 96;
	CColor tmp;
	for ( i=0; i<mi; i++)
	{
		aColor = m_pDoc->GetMeasure()->GetCC24Sat(i);
		m_pDoc->GetMeasure()->GetRefCC24Sat(i, aReference);
		aRef = aReference.GetRGBValue(bRef);

		if (aColor.isValid())
		{
			aMeasure = m_pDoc->GetMeasure()->GetCC24Sat(i).GetRGBValue(bRef);
			tmp = aColor;
			tmp.SetX(tmp.GetX() / YWhite);
			tmp.SetY(tmp.GetY() / YWhite);
			tmp.SetZ(tmp.GetZ() / YWhite);
			if (GetConfig()->m_GammaOffsetType == 5)
			{
				if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
				{
					aReference.SetX(aReference.GetX() * 100.);
					aReference.SetY(aReference.GetY() * 100.);
					aReference.SetZ(aReference.GetZ() * 100.);
					aRef[0] = aRef[0] * 100.;
					aRef[1] = aRef[1] * 100.;
					aRef[2] = aRef[2] * 100.;
				}
				else
				{
					double s = ( GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual ) ? 105.95640 : m_pDoc->GetMeasure()->GetHDRRefScale();
					aReference.SetX(aReference.GetX() * s);
					aReference.SetY(aReference.GetY() * s);
					aReference.SetZ(aReference.GetZ() * s);
					aRef[0] = aRef[0] * s;
					aRef[1] = aRef[1] * s;
					aRef[2] = aRef[2] * s;
				}
			}
			aMeasure[0]=pow((tmp.GetRGBValue(bRef)[0]), 1.0/2.22);
			aMeasure[1]=pow((tmp.GetRGBValue(bRef)[1]), 1.0/2.22);
			aMeasure[2]=pow((tmp.GetRGBValue(bRef)[2]), 1.0/2.22);
			dE = aColor.GetDeltaE(DEItpSpendYWhite ( bCCItpFree, sItp, YWhite ), aReference, DEItpSpendYWhiteRef ( bCCItpFree, sItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, GetConfig()->gw_Weight );
		}
		else
		{
			aMeasure[0] = 0.5;
			aMeasure[1] = 0.5;
			aMeasure[2] = 0.5;
		}
		if ( ( bCCNoWhite && ! bCCItpFree ) || ! bCCShowDE || ! aColor.isValid() )
			str2[0] = '\0';	// no white, or no reading of this patch: no dE, as on the patch-list page
		else
			sprintf(str2,"%.2f",dE);

		aRef[0]=pow(aRef[0],1.0/2.22);
		aRef[1]=pow(aRef[1],1.0/2.22);
		aRef[2]=pow(aRef[2],1.0/2.22);
		aMeasure[0] = min(max(aMeasure[0],0),1);
		aMeasure[1] = min(max(aMeasure[1],0),1);
		aMeasure[2] = min(max(aMeasure[2],0),1);
		aRef[0] = min(max(aRef[0],0),1);
		aRef[1] = min(max(aRef[1],0),1);
		aRef[2] = min(max(aRef[2],0),1);

		if (i !=0)
		{
			if ((i % ri) == 0)
			{
				k = 0;
				j++;
			}
			else
			{
				k++;
			}
		}

		HPDF_Page_SetRGBFill (page, (HPDF_REAL)aMeasure[0], (HPDF_REAL)aMeasure[1], (HPDF_REAL)aMeasure[2]);
		draw_rect (page, 10 + (mx * 2) * k, 20 + my * j, mx, my, 0, "");
		HPDF_Page_Fill(page);

		if (aColor.GetY() / YWhite > .5)
			HPDF_Page_SetRGBFill (page, 0, 0, 0);
		else
			HPDF_Page_SetRGBFill (page, (HPDF_REAL).9, (HPDF_REAL).9, (HPDF_REAL).9);
		HPDF_Page_BeginText (page);
	    HPDF_Page_MoveTextPos (page, 11 + (mx * 2) * k, 22 + my * j);
		HPDF_Page_SetFontAndSize (page, font2, 5);
		HPDF_Page_ShowText (page, str2);
		HPDF_Page_EndText (page);

		HPDF_Page_SetRGBFill (page, (HPDF_REAL)aRef[0], (HPDF_REAL)aRef[1], (HPDF_REAL)aRef[2]);
		draw_rect (page, 10 + (mx * 2) * k + mx, 20 + my * j, mx, my, 0, "");
		HPDF_Page_Fill(page);
	}
	
	HPDF_Page_SetRGBFill (page, 0, 0, 0);
	HPDF_Page_BeginText (page);
	HPDF_Page_MoveTextPos (page, 10, 10);
	HPDF_Page_SetFontAndSize (page, font2, 9);
	HPDF_Page_ShowText (page, "Color Checker Comparator");
	HPDF_Page_EndText (page);

	//page 2 if ref document open
	if (pDataRef && (pDataRef != m_pDoc))
	{
		pos = pDataRef -> GetFirstViewPosition ();
		pView = pDataRef -> GetNextView ( pos );
		// The same page pass as page 1, ending on the primaries and gray-scale
		// pages as it does: without them the gray-scale figure was whatever this
		// view last computed on a gray page (a near-black or near-white page's
		// average when the view was on one, or one from earlier settings or data).
		// The figures are read before the view goes back to its page - the guard
		// page 1 uses, here ending with this block - since that page's pass
		// rewrites the gray-scale members when it is near black or near white.
		{
			DisplayModeRestore refModeRestore = { (CMainView*)pView, ((CMainView*)pView)->m_displayMode };
			ResetReportDE ( (CMainView*)pView );
			((CMainView*)pView)->m_displayMode = 11;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 10;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 9;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 8;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 7;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 6;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 5;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 1;
			((CMainView*)pView)->UpdateAllGrids();
			((CMainView*)pView)->m_displayMode = 0;
			((CMainView*)pView)->UpdateAllGrids();

			dEavg_cc = ((CMainView*)pView)->dEavg_cc;
			dEavg_gs = ((CMainView*)pView)->dEavg_gs;
			dEmax_cc = ((CMainView*)pView)->dEmax_cc;
			dEmax_gs = ((CMainView*)pView)->dEmax_gs;
			dEavg_sr = ((CMainView*)pView)->dEavg_sr;
			dEmax_sr = ((CMainView*)pView)->dEmax_sr;
			dEavg_sg = ((CMainView*)pView)->dEavg_sg;
			dEmax_sg = ((CMainView*)pView)->dEmax_sg;
			dEavg_sb = ((CMainView*)pView)->dEavg_sb;
			dEmax_sb = ((CMainView*)pView)->dEmax_sb;
			dEavg_sy = ((CMainView*)pView)->dEavg_sy;
			dEmax_sy = ((CMainView*)pView)->dEmax_sy;
			dEavg_sc = ((CMainView*)pView)->dEavg_sc;
			dEmax_sc = ((CMainView*)pView)->dEmax_sc;
			dEavg_sm = ((CMainView*)pView)->dEavg_sm;
			dEmax_sm = ((CMainView*)pView)->dEmax_sm;
		}
		White = pDataRef->GetMeasure()->GetOnOffWhite().GetY();
		Black = pDataRef->GetMeasure()->GetOnOffBlack().GetY();
		if (Black > 0)
			CR = White /Black;
		
		/* add a new page object. */
		page2 = HPDF_AddPage (pdf);
		HPDF_Page_SetSize (page2, HPDF_PAGE_SIZE_LETTER, HPDF_PAGE_PORTRAIT);
		HPDF_Page_SetTextLeading (page2, 14);

		HPDF_Page_BeginText (page2);
		HPDF_Page_SetFontAndSize (page2, font, 14);
		HPDF_Page_MoveTextPos (page2, HPDF_Page_GetWidth (page2) - 300, HPDF_Page_GetHeight (page2) - 20);
		HPDF_Page_ShowText (page2, "System data for file: "+pDataRef->GetTitle()+"[REF]");
		HPDF_Page_SetFontAndSize (page2, font, 12);
		HPDF_Page_ShowTextNextLine (page2, "Sensor: "+pDataRef->GetSensor()->GetName());
		if (pDataRef->GetGenerator()->GetName() == "View images")
		{
			CString dName;
			int d = GetConfig()->GetProfileInt("GDIGenerator","DisplayMode",DISPLAY_DEFAULT_MODE);
			switch (d)
			{
			case 0:
				dName = " [GDI]";
				break;
			case 3:
				dName = " [GDI - no background]";
				break;
			case 2:
				dName = " [madTPG]";
				break;
			case 4:
				dName = " [Chromecast]";
				break;
			case 5:
				dName = " [GDI - detached window]";
				break;
			}
			HPDF_Page_ShowTextNextLine (page2, "Generator: "+pDataRef->GetGenerator()->GetName()+dName);
		}
		else
			HPDF_Page_ShowTextNextLine (page2, "Generator: "+pDataRef->GetGenerator()->GetName());

		CString info=pDataRef->GetMeasure()->GetInfoString();
		int b1 = info.Find('\n', 0);
		CString line1 = info.Left(b1);
		HPDF_Page_ShowTextNextLine (page2, line1);
		info = info.Mid(b1+1);
		b1 = info.Find('\n', 0);
		line1 = info.Left(b1);
		HPDF_Page_ShowTextNextLine (page2, line1);
		info = info.Mid(b1+1);
		b1 = info.Find('\n', 0);
		line1 = info.Left(b1);
		HPDF_Page_ShowTextNextLine (page2, line1);
	    HPDF_Page_SetFontAndSize (page2, font2, 10);
		HPDF_Page_SetTextLeading (page2, 10);
		HPDF_Page_EndText (page2);

		HPDF_Page_SetLineWidth (page2, 2);
		HPDF_Page_SetRGBStroke (page2, (HPDF_REAL)0.5, (HPDF_REAL)0.5, (HPDF_REAL)0.7);
		HPDF_Page_SetLineCap (page2, HPDF_ROUND_END);
		draw_line (page2, 6, HPDF_Page_GetHeight (page2) - 95, "");

		HPDF_Page_SetLineWidth (page2, 5);
		HPDF_Page_SetRGBStroke (page2, (HPDF_REAL)0.8314, (HPDF_REAL)0.6863, (HPDF_REAL)0.2157);
		draw_rect (page2, 3, 3, HPDF_Page_GetWidth (page2) - 6, HPDF_Page_GetHeight (page2) - 5, 10, "");
		HPDF_Page_Stroke (page2);

		HPDF_Page_SetLineWidth (page2, 2);
		HPDF_Page_SetRGBStroke (page2, (HPDF_REAL)0.4, (HPDF_REAL)0.0, (HPDF_REAL)0.0);
		draw_rect (page2, 6 + 300, 20, 298, 200, 10, "Summary");
		HPDF_Page_Stroke (page2);
		
		if (White > 0 && Black < 0.000001)
			sprintf(str,"White: %.2f cd/m^2    Black: %.4f cd/m^2    CR: Infinite", White, Black);
		else
			sprintf(str,"White: %.2f cd/m^2    Black: %.4f cd/m^2    CR: %.0f:1", White, Black, CR);

		HPDF_Page_BeginText (page2);
		HPDF_Page_SetFontAndSize (page2, font2, 9);
		HPDF_Page_TextRect(page2,311,215,601,160,str,HPDF_TALIGN_CENTER,NULL);
		HPDF_Page_SetTextLeading (page2, 14);
		// one name per formula (DeltaEFormulaLabel): the gray line names what grades
		// a gray, the formula line what grades a color
		dEform = CString ( " [" ) + DeltaEFormulaLabel ( GetConfig()->m_dE_form, DE_LABEL_GRAY ) + "]";

		CString dEform2 = CString ( " [" ) + DeltaEFormulaLabel ( GetConfig()->m_dE_form, DE_LABEL_COLOR ) + "]";
		dEform += GetConfig()->m_dE_gray==0?" [Relative Y]":(GetConfig ()->m_dE_gray == 1?" [Absolute Y w/gamma]":" [Absolute Y w/o gamma]");

		double nCount = pDataRef -> GetMeasure () -> GetGrayScaleSize ();
		double Gamma = GetConfig()->m_GammaAvg;
		double Offset;
		// Page 2 is the reference document's: fit ITS grays (nCount is its size),
		// and skip the power-law fit in HDR as page 1 does (issue #99).
		if (nCount > 0 && !isHDR )
		{
			if ( pDataRef->ComputeGammaAndOffset(&Gamma, &Offset, 1, 1, nCount, false) )
				sprintf(str,"Average measured gamma: %.2f, Color dE formula: %s",Gamma,(LPCTSTR)dEform2);
			else	// no fit (an invalid black): no gamma to print, never the 1.0 placeholder
				sprintf(str,"Average measured gamma: No data, Color dE formula: %s",(LPCTSTR)dEform2);
		}
		else
		{
			if (isHDR && nCount)
				sprintf(str,"Average measured gamma: HDR mode");
			else
				sprintf(str,"Average measured gamma: No data");
		}
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_gs > 0)
			sprintf(str,"Grayscale dE: %.2f/%.2f", dEavg_gs, dEmax_gs);
		else
			sprintf(str,"Grayscale dE: No data");

		HPDF_Page_ShowTextNextLine (page2, str + dEform);

		YWhite = pDataRef->GetMeasure()->GetPrimeWhite().GetY();
		CColor rColor = pDataRef->GetMeasure()->GetRedPrimary();
		CColor gColor = pDataRef->GetMeasure()->GetGreenPrimary();
		CColor bColor = pDataRef->GetMeasure()->GetBluePrimary();
		CColor yColor = pDataRef->GetMeasure()->GetYellowSecondary();
		CColor cColor = pDataRef->GetMeasure()->GetCyanSecondary();
		CColor mColor = pDataRef->GetMeasure()->GetMagentaSecondary();
		double dEr=0,dEg=0,dEb=0,dEy=0,dEc=0,dEm=0;
		CColor NoDataColor;
		CColorReference cRef = GetColorReference();
		CColorReference  bRef = ((GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)?ContainerTransportReference(GetColorReference()):(GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)?CColorReference(HDTV):GetColorReference());
		tmWhite = TmDiffuseWhiteNits(NoDataColor, NoDataColor);
		RefWhite = 1.0;

		// the measures grid's primaries normalisation (CMeasure::GetPrimaryDENorm)
		PrimaryDENorm pn = pDataRef->GetMeasure()->GetPrimaryDENorm(YWhite, 1);
		YWhite = pn.yWhite;
		RefWhite = pn.refWhite;
		// dE ITP in PQ HDR10: no measured white enters (CMeasure::IsDEWhiteFree)
		const bool bPrimItpFree = pDataRef->GetMeasure()->IsDEWhiteFree ( DEITP_REF_PRIMARY, 1, true );
		const double sPrimItp = pDataRef->GetMeasure()->GetHDRRefScale();

		if (rColor.isValid())
		 dEr = rColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), pDataRef->GetMeasure()->GetRefPrimary(0, rColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
		if (gColor.isValid())
		 dEg = gColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), pDataRef->GetMeasure()->GetRefPrimary(1, gColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
		if (bColor.isValid())
		 dEb = bColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), pDataRef->GetMeasure()->GetRefPrimary(2, bColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
		if (yColor.isValid())
		 dEy = yColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), pDataRef->GetMeasure()->GetRefSecondary(0, yColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
		if (cColor.isValid())
		 dEc = cColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), pDataRef->GetMeasure()->GetRefSecondary(1, cColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
		if (mColor.isValid())
		 dEm = mColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), pDataRef->GetMeasure()->GetRefSecondary(2, mColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	
		// dE ITP (formula 7): no figure against a reference not established in
		// cd/m2 (CMeasure::IsDEFigureShown; GetPrimaryDENorm(..., 1) above).
		const bool bPrimShowDE = pDataRef->GetMeasure()->IsDEFigureShown ( DEITP_REF_PRIMARY, 1, true );
		if ( bPrimShowDE )
			sprintf(str,"Primary dE:     Red %.2f, Green %.2f, Blue %.2f",dEr,dEg,dEb);
		else
			sprintf(str,"Primary dE:     -");
		HPDF_Page_ShowTextNextLine (page2, str);
		if ( bPrimShowDE )
			sprintf(str,"Secondary dE: Yellow %.2f, Cyan %.2f, Magenta %.2f",dEy,dEc,dEm);
		else
			sprintf(str,"Secondary dE: -");
		HPDF_Page_ShowTextNextLine (page2, str);
	

		dEform = "Color checker sequence";
		switch (GetConfig()->m_CCMode)
		{
		case 0:
			dEform += " [GCD Classic]";
			break;
		case 1:
			dEform += " [MCD Classic]";
			break;
		case 2:
			dEform += " [Pantone Skin]";
			break;
		case 3:
			dEform += " [CalMAN Classic]";
			break;
		case 4:
			dEform += " [CalMAN Skin]";
			break;
		case 5:
			dEform += " [Chromapure Skin]";
			break;
		case 6:
			dEform += " [CalMAN SG]";
			break;
		case 7:
			dEform += " [CalMAN 10 pt Lum.]";
			break;
		case 8:
			dEform += " [CalMAN 4 pt Lum.]";
			break;
		case 9:
			dEform += " [CalMAN 5 pt Lum.]";
			break;
		case 10:
			dEform += " [CalMAN 10 pt Lum.]";
			break;
		case 11:
			dEform += " [CalMAN 4 pt Sat.(100AMP)]";
			break;
		case 12:
			dEform += " [CalMAN 4 pt Sat.(75AMP)]";
			break;
		case 13:
			dEform += " [CalMAN 5 pt Sat.(100AMP)]";
			break;
		case 14:
			dEform += " [CalMAN 5 pt Sat.(75AMP)]";
			break;
		case 15:
			dEform += " [CalMAN 10 pt Sat.(100AMP)]";
			break;
		case 16:
			dEform += " [CalMAN 10 pt Sat.(75AMP)]";
			break;
		case 17:
			dEform += " [CalMAN near black]";
			break;
		case 18:
			dEform += " [CalMan dynamic range]";
			break;
		case 19:
			dEform += " [Random 250]";
			break;
		case 20:
			dEform += " [Random 500]";
			break;
		case 21:
			dEform += " [User]";
			break;
		}

		HPDF_Page_SetRGBFill(page2, (HPDF_REAL).1, 0, (HPDF_REAL).8);
		HPDF_Page_ShowTextNextLine (page2, dEform);
		HPDF_Page_SetGrayFill(page2, 0);

		if (dEavg_cc > 0)
			sprintf(str,"Colorchecker dE:          %.2f/%.2f", dEavg_cc, dEmax_cc);
		else
			sprintf(str,"Colorchecker dE:          No data");
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_sr > 0)
			sprintf(str,"Red Saturation dE:        %.2f/%.2f", dEavg_sr, dEmax_sr);
		else
			sprintf(str,"Red Saturation dE:        No data");
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_sg > 0)
			sprintf(str,"Green Saturation dE:     %.2f/%.2f", dEavg_sg, dEmax_sg);
		else
			sprintf(str,"Green Saturation dE:     No data");
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_sb > 0)
			sprintf(str,"Blue Saturation dE:       %.2f/%.2f", dEavg_sb, dEmax_sb);
		else
			sprintf(str,"Blue Saturation dE:       No data");
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_sy > 0)
			sprintf(str,"Yellow Saturation dE:    %.2f/%.2f", dEavg_sy, dEmax_sy);
		else
			sprintf(str,"Yellow Saturation dE:    No data");
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_sc > 0)
			sprintf(str,"Cyan Saturation dE:      %.2f/%.2f", dEavg_sc, dEmax_sc);
		else
			sprintf(str,"Cyan Saturation dE:      No data");
		HPDF_Page_ShowTextNextLine (page2, str);

		if (dEavg_sm > 0)
			sprintf(str,"Magenta Saturation dE: %.2f/%.2f", dEavg_sm, dEmax_sm);
		else
			sprintf(str,"Magenta Saturation dE: No data");
		HPDF_Page_ShowTextNextLine (page2, str);
	
		sprintf(str,"dE values are avg/max");
		HPDF_Page_SetFontAndSize (page2, font, 6);
		HPDF_Page_ShowTextNextLine (page2, str);
		HPDF_Page_SetFontAndSize (page2, font2, 9);

		HPDF_Page_EndText (page2);

		draw_image (pdf, "color\\logo.png", 6, HPDF_Page_GetHeight (page2) - 89,
					"Calibration report for "+datetime+" [page 2]");
	//RGB graph
		CRGBGrapher pRGB;
		CRect Rect(0,0,dX,dY);
		pRGB.UpdateGraph(pDataRef);	
		CDC ScreenDC;
		ScreenDC.CreateDC ( "DISPLAY", NULL, NULL, NULL );
		CDC MemDC, MemDC2;
		MemDC.CreateCompatibleDC(&ScreenDC);
		MemDC2.CreateCompatibleDC(&ScreenDC);
		CBitmap Bmp;
		Bmp.CreateCompatibleBitmap(&ScreenDC, Rect.Width(),Rect.Height());
		ScreenDC.DeleteDC();
		MemDC.SelectObject(&Bmp);
		MemDC2.SelectObject(&Bmp);
		pRGB.m_graphCtrl.DrawGraphs(&MemDC, Rect);
		pRGB.m_graphCtrl.SaveGraphs(&pRGB.m_graphCtrl2, NULL, NULL, FALSE, 1);	
		draw_image2(pdf, "color\\temp.png", 6, HPDF_Page_GetHeight (page2) - 320, "Grayscale/Grayscale dE");

		//Gamma-CT graph
	
		CLuminanceGrapher pLUM;
		CGammaGrapher pGAMMA;

		CColorTempGrapher pCT;
		if (isHDR)
		{
			pLUM.UpdateGraph(pDataRef);	
			pLUM.m_graphCtrl.DrawGraphs(&MemDC, Rect);
		}
		else
		{
			pGAMMA.UpdateGraph(pDataRef);	
			pGAMMA.m_graphCtrl.DrawGraphs(&MemDC, Rect);
		}

		pCT.UpdateGraph(pDataRef);
		pCT.m_graphCtrl.DrawGraphs(&MemDC2, Rect);

		if (isHDR)
		{
			pCT.m_graphCtrl.SaveGraphs(&pLUM.m_graphCtrl, NULL, NULL, FALSE, 4);	
			draw_image2(pdf, "color\\temp.png", 6 + 300, HPDF_Page_GetHeight (page) - 320, "Correlated Color Temperature/EOTF");
		}
		else
		{
			pCT.m_graphCtrl.SaveGraphs(&pGAMMA.m_graphCtrl, NULL, NULL, FALSE, 2);	
			draw_image2(pdf, "color\\temp.png", 6 + 300, HPDF_Page_GetHeight (page) - 320, "Correlated Color Temperature/Gamma");
		}

	//CIE Chart
		char * path;
		char filename1[255];
		path = getenv("APPDATA");
		if (!path) path = "";
		_snprintf(filename1, sizeof(filename1), "%s\\color\\temp.png", path);
		filename1[sizeof(filename1)-1] = 0;
		CCIEChartGrapher pCIE;
		pCIE.SaveGraphFile(pDataRef,CSize(dX,dY),filename1,2,95,TRUE);

		draw_image2(pdf, "color\\temp.png", 6, HPDF_Page_GetHeight (page2) - 320 - 230, "CIE Diagram "+sName);
	
	//SATS/LUM Chart

		CSatLumGrapher pSat;
		CSatLumShiftGrapher pShift;
		pSat.UpdateGraph(pDataRef);	
		pShift.UpdateGraph(pDataRef);	
		pSat.m_graphCtrl.DrawGraphs(&MemDC, Rect);
		pShift.m_graphCtrl.DrawGraphs(&MemDC2, Rect);
		pSat.m_graphCtrl.SaveGraphs(&pShift.m_graphCtrl, &pShift.m_graphCtrl2, NULL, FALSE, 3);	

		draw_image2(pdf, "color\\temp.png", 6 + 300, HPDF_Page_GetHeight (page2) - 320 - 230, "Saturation Sweep Luminance/Shifts");
	//Color comparator
		CColor aColor, aReference;
		ColorRGB aMeasure, aRef, WhiteRGB;
		i=0,j=0,k=0,mx=24,my=50;
		nColors=GetConfig()->GetCColorsSize();
		mi = nColors;
		dE=0.0;
		if (GetConfig()->m_colorStandard != HDTVa && GetConfig()->m_colorStandard != HDTVb )
		{
			WhiteRGB = pDataRef->GetMeasure()->GetPrimeWhite().GetRGBValue(GetColorReference());
			YWhite = pDataRef->GetMeasure()->GetPrimeWhite().GetY();
		}
		else
		{
			WhiteRGB = pDataRef->GetMeasure()->GetOnOffWhite().GetRGBValue(GetColorReference());
			YWhite = pDataRef->GetMeasure()->GetOnOffWhite().GetY();
		}

	if (GetConfig()->m_colorStandard != HDTVa && GetConfig()->m_colorStandard != HDTVb )
		YWhite = m_pDoc->GetMeasure()->GetPrimeWhite().GetY();
	else
		YWhite = m_pDoc->GetMeasure()->GetOnOffWhite().GetY();

		// The points on this page are the reference document's: its own list
		// point white, by the rule of the page above.
		{
			CColor listWhite;
			const ShownWhiteSource listWhiteSource = pDataRef->GetMeasure()->GetListPointWhiteSource ( & listWhite );
			bCCNoWhite = ! ListPointDEWhiteY ( listWhiteSource, listWhite, YWhite, & YWhite );
		}

		RefWhite = 1.0;
		if (GetConfig()->m_GammaOffsetType == 5)
		{
			if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
				YWhite = m_pDoc->GetMeasure()->GetGrayScaleWhite().GetY() ;
			else
			{
				// Unified HDR convention: references are GetHDRRefScale-scaled
				// below, measured white unrescaled. The manual generator keeps
				// the legacy pair so the export reproduces the on-screen grid,
				// which gates its own scale on enumManual.
				RefWhite = YWhite / (tmWhite) ;
				if (GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual)
					YWhite = YWhite * 94.37844 / (tmWhite) ;
			}
		}
		ri = 6;

		if (nColors > 24)
		{
			mx = 24;
			my = 33;
			ri = 6; //6x6
		}

		if (nColors > 36)
		{
			mx = 18;
			my = 33;
			ri = 8; //8x6
		}

		if (nColors > 48)
		{
			mx = 18;
			my = 25;
			ri = 8; //8x8
		}

		if (nColors > 64)
		{
			mx = 12;
			my = 25;
			ri = 12;
		}

		if (nColors > 96)
			mi = 96;
	
		// The patches on this page are this document's targets; the reading
		// shown for each is the reference document's reading of the same
		// patch, which is another index when its active set is another list
		// (PatchSetPairing.h), and none when it has no such patch.
		const bool bUserCC = ( GetConfig()->m_CCMode == USER );
		const std::vector<int> ccRefPair = PatchSetPairing::Pair (
			PatchSetPairing::OfDocument ( bUserCC, GetConfig()->m_CCMode, mi, m_pDoc->GetMeasure()->GetActiveUserPatchSet() ),
			PatchSetPairing::OfDocument ( bUserCC, GetConfig()->m_CCMode, mi, pDataRef->GetMeasure()->GetActiveUserPatchSet() ) );

		for ( i=0; i<mi; i++)
		{
			const int refIdx = PatchSetPairing::RefIndex ( ccRefPair, i );
			aColor = ( refIdx >= 0 ) ? pDataRef->GetMeasure()->GetCC24Sat(refIdx) : noDataColor;
			pDataRef->GetMeasure()->GetRefCC24Sat(i, aReference);
			aRef = aReference.GetRGBValue((cRef.m_standard==UHDTV3||cRef.m_standard==UHDTV4)?ContainerTransportReference(GetColorReference()):GetColorReference());
			if (GetConfig()->m_GammaOffsetType == 5)
			{
				if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
				{
					aReference.SetX(aReference.GetX() * 100.);
					aReference.SetY(aReference.GetY() * 100.);
					aReference.SetZ(aReference.GetZ() * 100.);
					aRef[0] = aRef[0] * 100.;
					aRef[1] = aRef[1] * 100.;
					aRef[2] = aRef[2] * 100.;
				}
				else
				{
					double s = ( GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual ) ? 105.95640 : pDataRef->GetMeasure()->GetHDRRefScale();
					aReference.SetX(aReference.GetX() * s);
					aReference.SetY(aReference.GetY() * s);
					aReference.SetZ(aReference.GetZ() * s);
					aRef[0] = aRef[0] * s;
					aRef[1] = aRef[1] * s;
					aRef[2] = aRef[2] * s;
				}
			}
			if (aColor.isValid())
			{
				aMeasure = aColor.GetRGBValue(GetColorReference());
				tmp = aColor;
				tmp.SetX(tmp.GetX() / YWhite);
				tmp.SetY(tmp.GetY() / YWhite);
				tmp.SetZ(tmp.GetZ() / YWhite);
				aMeasure[0]=pow((tmp.GetRGBValue(GetColorReference())[0]), 1.0/2.22);
				aMeasure[1]=pow((tmp.GetRGBValue(GetColorReference())[1]), 1.0/2.22);
				aMeasure[2]=pow((tmp.GetRGBValue(GetColorReference())[2]), 1.0/2.22);
				dE = aColor.GetDeltaE(DEItpSpendYWhite ( bCCItpFree, sItp, YWhite ), aReference, DEItpSpendYWhiteRef ( bCCItpFree, sItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, GetConfig()->gw_Weight );
			}
			else
			{
				aMeasure[0] = 0.5;
				aMeasure[1] = 0.5;
				aMeasure[2] = 0.5;
			}
			if ( ( bCCNoWhite && ! bCCItpFree ) || ! bCCShowDE || ! aColor.isValid() )
				str2[0] = '\0';	// no white, or no reading of this patch: no dE, as on the patch-list page
			else
				sprintf(str2,"%.2f",dE);

			aRef[0]=pow(aRef[0],1.0/2.22);
			aRef[1]=pow(aRef[1],1.0/2.22);
			aRef[2]=pow(aRef[2],1.0/2.22);
			aMeasure[0] = min(max(aMeasure[0],0),1);
			aMeasure[1] = min(max(aMeasure[1],0),1);
			aMeasure[2] = min(max(aMeasure[2],0),1);
			aRef[0] = min(max(aRef[0],0),1);
			aRef[1] = min(max(aRef[1],0),1);
			aRef[2] = min(max(aRef[2],0),1);

			if (i !=0)
			{
				if ((i % ri) == 0)
				{
					k = 0;
					j++;
				}
				else
				{
					k++;
				}
			}

			HPDF_Page_SetRGBFill (page2, (HPDF_REAL)aMeasure[0], (HPDF_REAL)aMeasure[1], (HPDF_REAL)aMeasure[2]);
			draw_rect (page2, 10 + (mx * 2) * k, 20 + my * j, mx, my, 0, "");
			HPDF_Page_Fill(page2);

			if (aColor.GetY() / YWhite > .5)
				HPDF_Page_SetRGBFill (page2, 0, 0, 0);
			else
				HPDF_Page_SetRGBFill (page2, (HPDF_REAL).9, (HPDF_REAL).9, (HPDF_REAL).9);
			HPDF_Page_BeginText (page2);
			HPDF_Page_MoveTextPos (page2, 11 + (mx * 2) * k, 22 + my * j);
			HPDF_Page_SetFontAndSize (page2, font2, 5);
			HPDF_Page_ShowText (page2, str2);
			HPDF_Page_EndText (page2);

			HPDF_Page_SetRGBFill (page2, (HPDF_REAL)aRef[0], (HPDF_REAL)aRef[1], (HPDF_REAL)aRef[2]);
			draw_rect (page2, 10 + (mx * 2) * k + mx, 20 + my * j, mx, my, 0, "");
			HPDF_Page_Fill(page2);
		}
	
		HPDF_Page_SetRGBFill (page2, 0, 0, 0);
		HPDF_Page_BeginText (page2);
		HPDF_Page_MoveTextPos (page2, 10, 10);
		HPDF_Page_SetFontAndSize (page2, font2, 9);
		HPDF_Page_ShowText (page2, "Color Checker Comparator");
		HPDF_Page_EndText (page2);

		}
	MemDC.DeleteDC();
	MemDC2.DeleteDC();

	/* save the document to a file. reportPath lets error_handler name the
	   file and tell a PDF viewer holding it open from a missing folder. */
	g_pdfExport.reportPath = afileName;
    HPDF_STATUS saved = HPDF_SaveToFile (pdf, afileName);
	g_pdfExport.reportPath = NULL;

    /* clean up */
    HPDF_Free (pdf);

	/* One message for every graph image that could not be written (see
	   draw_image2), naming the folder, instead of one box per graph. */
	if ( saved == HPDF_OK && g_pdfExport.missingGraphs > 0 )
	{
		CString Msg, Title;
		Msg.Format ( IDS_PDFERR_GRAPHS, g_pdfExport.missingGraphs, (LPCSTR) PdfImageFolder () );
		Title.LoadString ( IDS_EXPORT );
		GetColorApp()->InMeasureMessageBox ( Msg, Title, MB_OK | MB_ICONWARNING );
	}
	return true;
}

// Every per-sheet layout guard below rejects AFTER SaveGeneralSheet has already
// appended its index row and committed it, so a rejected append used to leave the
// workbook claiming N+1 measures with N data blocks - and the next export then read
// m_numExistingMeasures as N+1 against N blocks of data, so the guard rejected
// forever, even with the options put back. Replace-by-index was off by one from then
// on too. Validate every sheet the options can reshape BEFORE the first write.
//
// The three block heights are the ones the guards themselves use: gray 9 rows,
// primaries 7 rows, and the colorchecker's header WIDTH of 8 columns, each plus 3
// per enabled option. They are duplicated rather than shared because each guard sits
// after its own sheet's header has been built; keeping both means a future sheet that
// forgets the pre-check is still caught before it corrupts anything.
// The saturation, near-black and near-white sheets follow the same rule with their
// own heights (SaturationBlockRows / LevelsBlockRows, documented at those sheets),
// except that a sheet ABSENT from the file is backfilled instead of refused.
bool CExport::CheckExistingLayout()
{
	const int extraPerOption = ( m_bExportRaw ? 3 : 0 ) + ( m_bExportStimulus ? 3 : 0 );

	struct { const char * sheet; int blockRows; } rowSheets[] =
	{
		{ "GrayScaleSheet", 9 + extraPerOption },
		{ "PrimariesSheet", 7 + extraPerOption },
	};

	for ( int s = 0; s < 2; s++ )
	{
		CString SheetOrSeparator = rowSheets[s].sheet;
		CString aFileName;
		if ( m_type == CSV )
		{
			aFileName = m_fileName + "." + SheetOrSeparator + ".csv";
			SheetOrSeparator = m_separator;
		}
		else
			aFileName = m_fileName;

		CSpreadSheet ss( aFileName, SheetOrSeparator, false );
		int existing = ss.GetTotalRows() - 1;
		int blockRows = rowSheets[s].blockRows;
		if ( ( m_numExistingMeasures > 0 &&
		       existing != m_numExistingMeasures * blockRows )
		  || ( !m_doReplace && m_numExistingMeasures == 0 && existing > 0 &&
		       ( existing % blockRows ) != 0 ) )
		{
			m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
			return false;
		}
	}

	// The colorchecker's options add COLUMNS, not rows: "Color" + 3 legend pairs +
	// 3 per enabled option + "deltaE".
	{
		CString SheetOrSeparator = "ColorCheckerSheet";
		CString aFileName;
		if ( m_type == CSV )
		{
			aFileName = m_fileName + "." + SheetOrSeparator + ".csv";
			SheetOrSeparator = m_separator;
		}
		else
			aFileName = m_fileName;

		CSpreadSheet ccSS( aFileName, SheetOrSeparator, false );
		bool ccHasExisting = m_doReplace ? ( m_numExistingMeasures > 0 )
		                                 : ( ccSS.GetTotalRows() > 0 );
		if ( ccHasExisting &&
		     (int)ccSS.GetTotalColumns() != 8 + extraPerOption )
		{
			m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
			return false;
		}
	}

	struct { const char * sheet; int blockRows; } newSheets[] =
	{
		{ "SaturationSheet", SaturationBlockRows() },
		{ "NearBlackSheet", LevelsBlockRows() },
		{ "NearWhiteSheet", LevelsBlockRows() },
	};

	for ( int n = 0; n < 3; n++ )
	{
		CString aFileName, SheetOrSeparator;
		GetSheetFile( newSheets[n].sheet, aFileName, SheetOrSeparator );
		CSpreadSheet ss( aFileName, SheetOrSeparator, false );
		if ( !NewSheetLayoutMatches( ss.GetTotalRows() - 1, newSheets[n].blockRows ) )
		{
			m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
			return false;
		}
	}

	return true;
}

bool CExport::SaveSheets()
{
	bool result;

	if ( !CheckExistingLayout() )
	{
		CString	Msg, Title;
		Msg.LoadString ( IDS_ERREXPORT );
		Title.LoadString ( IDS_EXPORT );
		GetColorApp()->InMeasureMessageBox(Msg+"\n"+m_errorStr,Title,MB_OK);
		return false;
	}

	result=SaveGeneralSheet();
	result&=SaveGrayScaleSheet();
	result&=SavePrimariesSheet();
	result&=SaveCCSheet();
	result&=SaveSpectralSheet();
	result&=SaveProfileSheet();
	result&=SaveSaturationSheet();
	result&=SaveLevelsSheet(false);	// near black
	result&=SaveLevelsSheet(true);	// near white

	if(!result)
	{
		CString	Msg, Title;
		Msg.LoadString ( IDS_ERREXPORT );
		Title.LoadString ( IDS_EXPORT );
		GetColorApp()->InMeasureMessageBox(Msg+"\n"+m_errorStr,Title,MB_OK);
	}
	return result;
}

bool CExport::SaveGeneralSheet()
{
	CRowArray Rows;
	CString tempString;
	bool result=true;
	int rowNb=1;
	
	CString SheetOrSeparator="GeneralSheet";
	CString aFileName;
	if(m_type == CSV)
	{
		aFileName=m_fileName+"."+SheetOrSeparator+".csv";
		SheetOrSeparator=m_separator;
	}
	else
		aFileName=m_fileName;


	// Fill general sheet
	CSpreadSheet generalSS(aFileName,SheetOrSeparator,m_doBackup);
	generalSS.BeginTransaction();
	Rows.RemoveAll();
	Rows.Add("Num");
	Rows.Add("Name");
	Rows.Add("Export Date");
	Rows.Add("Sensor");
	Rows.Add("Generator");
	Rows.Add("Infos");
	result&=generalSS.AddHeaders(Rows,true);
	rowNb++;

	CString numStr;
	if(m_doReplace)
		rowNb=m_numToReplace+1;
	else
		rowNb=generalSS.GetTotalRows()+1;

	numStr.Format("%d",rowNb-1);

	Rows.RemoveAll();
	Rows.Add(numStr);
	Rows.Add(m_pDoc->GetTitle());
	Rows.Add(CTime::GetCurrentTime().Format("%#c"));
	Rows.Add(m_pDoc->GetSensor()->GetName());
	Rows.Add(m_pDoc->GetGenerator()->GetName());
	CString info=m_pDoc->GetMeasure()->GetInfoString();
	if(m_type == CSV)
	{
		info.Replace('\r',' ');
		info.Replace('\n',' ');
	}
	Rows.Add(info);
	result&=generalSS.AddRow(Rows,rowNb,m_doReplace);
	
	result&=generalSS.Commit();
	if(!result)
		m_errorStr=generalSS.GetLastError();
	return result;
}

bool CExport::SaveGrayScaleSheet()
{
	CRowArray Rows;
	CString tempString;
	bool result=true;
	int rowNb=1;
	int i,j;

	BOOL		bIRE = m_pDoc->GetMeasure()->m_bIREScaleMode;

	CString SheetOrSeparator="GrayScaleSheet";
	CString aFileName;
	if(m_type == CSV)
	{
		aFileName=m_fileName+"."+SheetOrSeparator+".csv";
		SheetOrSeparator=m_separator;
	}
	else
		aFileName=m_fileName;

	// Fill grayScale sheet
	CSpreadSheet graySS(aFileName, SheetOrSeparator,m_doBackup);
	graySS.BeginTransaction();

	Rows.RemoveAll();
	Rows.Add("Measure");
	int size=m_pDoc->GetMeasure()->GetGrayScaleSize();
	for(j=0;j<size;j++)
	{
		tempString.Format("%d",j);
		Rows.Add(tempString,CRowArray::floatType);
	}
	result&=graySS.AddHeaders(Rows,true);

	int grayBlockRows = 9 + (m_bExportRaw?3:0) + (m_bExportStimulus?3:0);
	// The positional replace below assumes every measure block in the file is the
	// same height. That height now depends on the Raw/Stimulus options, so if the
	// existing file was written with different options, adding to it would
	// corrupt the positional arithmetic. When the general sheet gave us the
	// existing measure count, appends are checked exactly; the modulo form is
	// a weaker fallback for CSV, where that count is unavailable (an old
	// count x old height that happens to be a multiple of the new height
	// still passes there).
	int grayBlockRowsExisting = graySS.GetTotalRows() - 1;
	// (The append and replace cases test the same thing, so they are one clause.)
	if ( ( m_numExistingMeasures > 0 &&
	       grayBlockRowsExisting != m_numExistingMeasures * grayBlockRows )
	  || ( !m_doReplace && m_numExistingMeasures == 0 && grayBlockRowsExisting > 0 &&
	       ( grayBlockRowsExisting % grayBlockRows ) != 0 ) )
	{
		m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
		return false;
	}
	if(m_doReplace)
		rowNb=(m_numToReplace-1)*grayBlockRows+2;
	else
		rowNb=graySS.GetTotalRows()+1;

	Rows.RemoveAll();
	Rows.Add(bIRE ? "IRE" : GetConfig()->m_PercentGray);
	// Each reading's level as the grid's column label gives it: its stamped
	// drive, else slot j on the current grid (CMeasure::GetGrayReadingLevel).
	for(j=0;j<size;j++)
	{
		Rows.Add((float)(m_pDoc->GetMeasure()->GetGrayReadingLevel ( GRAY_SERIES_GRAYSCALE, j )));
	}
	result&=graySS.AddRow(Rows,rowNb,m_doReplace);
	rowNb++;

	for (i=0; i<3; i++)
	{
		Rows.RemoveAll();
		Rows.Add(legendXYZ[i]);
		for(j=0;j<size;j++)
			Rows.Add((float)m_pDoc->GetMeasure()->GetGray(j)[i]);
		result&=graySS.AddRow(Rows,rowNb,m_doReplace);
		rowNb++;
	}

	if ( m_bExportRaw )
	{
		for (i=0; i<3; i++)
		{
			Rows.RemoveAll();
			Rows.Add(legendRawXYZ[i]);
			for(j=0;j<size;j++)
			{
				CColor gc = m_pDoc->GetMeasure()->GetGray(j);
				Rows.Add((float)(gc.HasRawXYZValue() ? gc.GetRawXYZValue()[i] : -1.0));
			}
			result&=graySS.AddRow(Rows,rowNb,m_doReplace);
			rowNb++;
		}
	}

	if ( m_bExportStimulus )
	{
		// Prefer the drive stimulus captured with each reading, as the primaries and
		// color-checker sheets do: the level rebuilt from the CURRENT round-down,
		// 10-bit and 16-235 settings is a drive that was never sent once any of them
		// changed after measuring. That rebuilt level (neutral: R = G = B = the gray
		// level %) stays the fallback for readings taken before stimulus capture.
		for (i=0; i<3; i++)
		{
			Rows.RemoveAll();
			Rows.Add(legendStimRGB[i]);
			for(j=0;j<size;j++)
			{
				CColor gc = m_pDoc->GetMeasure()->GetGray(j);
				if ( gc.isValid() && gc.HasStimulusValue() )
					Rows.Add((float)gc.GetStimulusValue()[i]);
				else
					Rows.Add((float)(m_pDoc->GetMeasure()->GetGrayPercent ( j, GetConfig () -> m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235())));
			}
			result&=graySS.AddRow(Rows,rowNb,m_doReplace);
			rowNb++;
		}
	}

	CColorReference  bRef = ((GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)?ContainerTransportReference(GetColorReference()):(GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)?CColorReference(HDTV):GetColorReference());

	for (i=0; i<3; i++)
	{
		Rows.RemoveAll();
		Rows.Add(legendRGB[i]);
		for(j=0;j<size;j++)
			Rows.Add((float)m_pDoc->GetMeasure()->GetGray(j).GetRGBValue(bRef)[i]);
		result&=graySS.AddRow(Rows,rowNb,m_doReplace);
		rowNb++;
	}

	Rows.RemoveAll();
	Rows.Add("ColorTemp");
	for(j=0;j<size;j++)
		Rows.Add((float)m_pDoc->GetMeasure()->GetGray(j).GetXYZValue().GetColorTemp(GetColorReference()));
	result&=graySS.AddRow(Rows,rowNb,m_doReplace);
	rowNb++;

	// Retrieve white reference, gamma and offset
	double		Gamma,Offset;
	CColor		refColor = GetColorReference().GetWhite();
//    ColorXYZ aColor(m_pDoc->GetMeasure()->GetGray(i).GetXYZValue());

	// No black gate: the fit guards an invalid black itself (FailedReadingRule.h)
	// instead of leaving Gamma and Offset unset below. This sheet writes no gamma;
	// the DeltaE row uses only Offset, which the configuration sets (never fitted).
	if ( size )
		m_pDoc->ComputeGammaAndOffset(&Gamma, &Offset, 3, 1, size, false);

	Rows.RemoveAll();
	Rows.Add("DeltaE");
	// The white the absolute targets scale by, the gray scale's 100% white
	// (GetGrayScaleWhite): without a reading there (a failed or ignored top patch
	// on a document with no measured white at all) there is no target, and
	// the cells stay empty (FailedReadingRule.h). The relative mode (dE_gray 0)
	// takes each patch's own luminance and does not read it.
	const CColor targetWhite = m_pDoc->GetMeasure()->GetGrayScaleWhite();
	const bool bTargetWhite = CMeasure::HoldsReading ( targetWhite ) && targetWhite[1] > 0.0;
	double YWhite = targetWhite[1];
	for(j=0;j<size;j++)
	{
		CColor aColor = m_pDoc->GetMeasure()->GetGray(j);
		// Determine Reference Y luminance for Delta E calculus
		if ( ( GetConfig ()->m_dE_gray > 0 || GetConfig ()->m_dE_form == 5 ) && ! bTargetWhite )
		{
			Rows.Add("");
			continue;
		}
		if ( GetConfig ()->m_dE_gray > 0 || GetConfig ()->m_dE_form == 5 )
		{
			// The reading's level as the grid's reference takes it: its stamped
			// drive, else slot j on the current grid (CMeasure::GetGrayReadingProp).
            double valy;
			CColor White = m_pDoc -> GetMeasure () -> GetGrayScaleWhite();
			CColor Black = m_pDoc -> GetMeasure () -> GetGrayScaleBlack();
			int mode = GetConfig()->m_GammaOffsetType;
			if (GetConfig()->m_colorStandard == sRGB) mode = 99;
			if (  (mode >= 4) )
			{
				double valx = m_pDoc->GetMeasure()->GetGrayReadingProp ( GRAY_SERIES_GRAYSCALE, j );
				valy = getL_EOTF(valx, White, Black, GetConfig()->m_GammaRel, GetConfig()->m_Split, mode, GetConfig()->m_DiffuseL, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_TargetMinL, GetConfig()->m_TargetMaxL,GetConfig()->m_useToneMap, FALSE, GetConfig()->m_TargetSysGamma, GetConfig()->m_BT2390_BS, GetConfig()->m_BT2390_WS, GetConfig()->m_BT2390_WS1);
//				valy = min(valy, GetConfig()->m_TargetMaxL);
			 }
			 else
			 {
				double valx=(m_pDoc->GetMeasure()->GetGrayReadingProp ( GRAY_SERIES_GRAYSCALE, j )+Offset)/(1.0+Offset);
				valy=pow(valx, GetConfig()->m_useMeasuredGamma?(GetConfig()->m_GammaAvg):(GetConfig()->m_GammaRef));
				if (mode == 1) //black compensation target
					valy = (Black.GetY() + ( valy * ( YWhite - Black.GetY() ) )) / YWhite;
			 }

            ColorxyY tmpColor(GetColorReference().GetWhite());

			if (GetConfig()->m_GammaOffsetType == 5)
				tmpColor[2] = valy * 100. / YWhite;
			else
				tmpColor[2] = valy;

            if (GetConfig ()->m_dE_gray == 2 || GetConfig ()->m_dE_form == 5 )
                tmpColor[2] = aColor [ 1 ] / YWhite;

			refColor.SetxyYValue(tmpColor);
		}
		else
		{
			// Use actual gray luminance as correct reference (Delta E will check color only, not brightness)
			    YWhite = aColor [ 1 ];
		}
		
		// Black's dE on the grid cell's terms (BlackTargetReference): against
		// the w/gamma target where that has light, its tint alone where not,
		// and an empty cell for a black with no measured light rather than a
		// number against a target of nothing.
		CColor dERef = ( j > 0 ) ? refColor
					 : HasMeasuredLight ( aColor.GetY() ) ? BlackTargetReference ( aColor, YWhite, refColor, GetColorReference().GetWhite() )
					 : noDataColor;
		if ( dERef.isValid() )
			Rows.Add((float)m_pDoc->GetMeasure()->GetGray(j).GetDeltaE(YWhite, dERef, 1.0, GetColorReference(), 	GetConfig()->m_dE_form, true, GetConfig()->gw_Weight ));
		else
			Rows.Add("");
	}
	result&=graySS.AddRow(Rows,rowNb,m_doReplace);
	rowNb++;

	result&=graySS.Commit();
	if(!result)
		m_errorStr=graySS.GetLastError();
	return result;
}

bool CExport::SavePrimariesSheet()
{
	CRowArray Rows;
	CString tempString;
	bool result=true;
	int rowNb=1;
	int i,j;

	double YWhite = m_pDoc->GetMeasure()->GetPrimeWhite().GetY();
	
	if (!YWhite)
		YWhite = m_pDoc->GetMeasure()->GetOnOffWhite().GetY();

	CColor rColor = m_pDoc->GetMeasure()->GetRedPrimary();
	CColor gColor = m_pDoc->GetMeasure()->GetGreenPrimary();
	CColor bColor = m_pDoc->GetMeasure()->GetBluePrimary();
	CColor yColor = m_pDoc->GetMeasure()->GetYellowSecondary();
	CColor cColor = m_pDoc->GetMeasure()->GetCyanSecondary();
	CColor mColor = m_pDoc->GetMeasure()->GetMagentaSecondary();
	
	double dEr=0,dEg=0,dEb=0,dEy=0,dEc=0,dEm=0;
	double RefWhite = 1.0;
	CColorReference  bRef = ((GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)?ContainerTransportReference(GetColorReference()):(GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)?CColorReference(HDTV):GetColorReference());

	// the measures grid's primaries normalisation (CMeasure::GetPrimaryDENorm)
	PrimaryDENorm pn = m_pDoc->GetMeasure()->GetPrimaryDENorm(YWhite, 1);
	YWhite = pn.yWhite;
	RefWhite = pn.refWhite;
	// dE ITP in PQ HDR10: no measured white enters (CMeasure::IsDEWhiteFree)
	const bool bPrimItpFree = m_pDoc->GetMeasure()->IsDEWhiteFree ( DEITP_REF_PRIMARY, 1, true );
	const double sPrimItp = m_pDoc->GetMeasure()->GetHDRRefScale();
	if (rColor.isValid())
	 dEr = rColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefPrimary(0, rColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (gColor.isValid())
	 dEg = gColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefPrimary(1, gColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (bColor.isValid())
	 dEb = bColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefPrimary(2, bColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (yColor.isValid())
	 dEy = yColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefSecondary(0, yColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (cColor.isValid())
	 dEc = cColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefSecondary(1, cColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );
	if (mColor.isValid())
	 dEm = mColor.GetDeltaE(DEItpSpendYWhite ( bPrimItpFree, sPrimItp, YWhite ), m_pDoc->GetMeasure()->GetRefSecondary(2, mColor), DEItpSpendYWhiteRef ( bPrimItpFree, sPrimItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, pn.gwWeight );

	CString SheetOrSeparator="PrimariesSheet";
	CString aFileName;
	if(m_type == CSV)
	{
		aFileName=m_fileName+"."+SheetOrSeparator+".csv";
		SheetOrSeparator=m_separator;
	}
	else
		aFileName=m_fileName;

	// Fill primaries sheet
	CSpreadSheet primariesSS(aFileName, SheetOrSeparator,m_doBackup);
	primariesSS.BeginTransaction();

	Rows.RemoveAll();
	Rows.Add("Measure");
	for(j=0;j<6;j++)
	{
		Rows.Add(primariesName[j],CRowArray::floatType);
	}
	result&=primariesSS.AddHeaders(Rows,true);

	int primBlockRows = 7 + (m_bExportRaw?3:0) + (m_bExportStimulus?3:0);
	// See SaveGrayScaleSheet: guard against replacing into a file whose blocks
	// were written with a different Raw/Stimulus layout (wrong-row overwrite).
	int primBlockRowsExisting = primariesSS.GetTotalRows() - 1;
	// (The append and replace cases test the same thing, so they are one clause.)
	if ( ( m_numExistingMeasures > 0 &&
	       primBlockRowsExisting != m_numExistingMeasures * primBlockRows )
	  || ( !m_doReplace && m_numExistingMeasures == 0 && primBlockRowsExisting > 0 &&
	       ( primBlockRowsExisting % primBlockRows ) != 0 ) )
	{
		m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
		return false;
	}
	if(m_doReplace)
		rowNb=(m_numToReplace-1)*primBlockRows+2;
	else
		rowNb=primariesSS.GetTotalRows()+1;

	for (i=0; i<3; i++)
	{
		Rows.RemoveAll();
		Rows.Add(legendXYZ[i]);
		for(j=0;j<3;j++)
			Rows.Add((float)m_pDoc->GetMeasure()->GetPrimary(j)[i]);
		for(j=0;j<3;j++)
			Rows.Add((float)m_pDoc->GetMeasure()->GetSecondary(j)[i]);
		result&=primariesSS.AddRow(Rows,rowNb,m_doReplace);
		rowNb++;
	}

	if ( m_bExportRaw )
	{
		for (i=0; i<3; i++)
		{
			Rows.RemoveAll();
			Rows.Add(legendRawXYZ[i]);
			for(j=0;j<3;j++)
			{
				CColor pc = m_pDoc->GetMeasure()->GetPrimary(j);
				Rows.Add((float)(pc.HasRawXYZValue() ? pc.GetRawXYZValue()[i] : -1.0));
			}
			for(j=0;j<3;j++)
			{
				CColor sc = m_pDoc->GetMeasure()->GetSecondary(j);
				Rows.Add((float)(sc.HasRawXYZValue() ? sc.GetRawXYZValue()[i] : -1.0));
			}
			result&=primariesSS.AddRow(Rows,rowNb,m_doReplace);
			rowNb++;
		}
	}

	if ( m_bExportStimulus )
	{
		// Legacy fallback for measurements with no captured stimulus. The levels
		// MeasurePrimaries actually drives depend on the transfer function and
		// color standard: HDR (m_GammaOffsetType==5) uses 50.22831%, HDTVa/HDTVb send
		// fractional wire tables, and UHDTV3/UHDTV4 derive their codes from the container
		// primaries. Reproducing those here would duplicate - and risk drifting from - the
		// measurement tables, so emit the real drive values only for the plain standards
		// (pure 0/100% codes) and the -1 "not available" sentinel (same convention as the
		// Raw rows above) for the modes we don't reproduce. A wrong value would be worse
		// than none.
		static const float primStimRGB[6][3] =
		{
			{100,   0,   0},	// Red
			{  0, 100,   0},	// Green
			{  0,   0, 100},	// Blue
			{100, 100,   0},	// Yellow
			{  0, 100, 100},	// Cyan
			{100,   0, 100}		// Magenta
		};
		int stimMode = GetConfig()->m_GammaOffsetType;
		int stimStd  = GetColorReference().m_standard;
		bool stimKnown = ( stimMode != 5 && stimStd != HDTVa && stimStd != HDTVb && stimStd != UHDTV3 && stimStd != UHDTV4 );
		// Prefer the drive stimulus captured with each measurement (exact for every mode);
		// the table/sentinel above is only the fallback for data measured before capture.
		CColor stimPatch[6] = {
			m_pDoc->GetMeasure()->GetPrimary(0), m_pDoc->GetMeasure()->GetPrimary(1), m_pDoc->GetMeasure()->GetPrimary(2),
			m_pDoc->GetMeasure()->GetSecondary(0), m_pDoc->GetMeasure()->GetSecondary(1), m_pDoc->GetMeasure()->GetSecondary(2) };
		for (i=0; i<3; i++)
		{
			Rows.RemoveAll();
			Rows.Add(legendStimRGB[i]);
			for(j=0;j<6;j++)
			{
				if ( stimPatch[j].isValid() && stimPatch[j].HasStimulusValue() )
					Rows.Add((float)stimPatch[j].GetStimulusValue()[i]);
				else
					Rows.Add((float)(stimKnown ? primStimRGB[j][i] : -1.0));
			}
			result&=primariesSS.AddRow(Rows,rowNb,m_doReplace);
			rowNb++;
		}
	}

	for (i=0; i<3; i++)
	{
		Rows.RemoveAll();
		Rows.Add(legendRGB[i]);
		for(j=0;j<3;j++)
			Rows.Add((float)m_pDoc->GetMeasure()->GetPrimary(j).GetRGBValue(bRef)[i]);
		for(j=0;j<3;j++)
			Rows.Add((float)m_pDoc->GetMeasure()->GetSecondary(j).GetRGBValue(bRef)[i]);
		result&=primariesSS.AddRow(Rows,rowNb,m_doReplace);
		rowNb++;
	}

	Rows.RemoveAll();
	Rows.Add("DeltaE");
	// dE ITP (formula 7): empty cells against a reference not established in
	// cd/m2 (CMeasure::IsDEFigureShown; GetPrimaryDENorm(..., 1) above).
	if ( m_pDoc->GetMeasure()->IsDEFigureShown ( DEITP_REF_PRIMARY, 1, true ) )
	{
	Rows.Add((float)dEr);
	Rows.Add((float)dEg);
	Rows.Add((float)dEb);
	Rows.Add((float)dEy);
	Rows.Add((float)dEc);
	Rows.Add((float)dEm);
	}
	else
		for ( int k = 0; k < 6; k++ )
			Rows.Add("");
	result&=primariesSS.AddRow(Rows,rowNb,m_doReplace);
	rowNb++;
	
	result&=primariesSS.Commit();
	if(!result)
		m_errorStr=primariesSS.GetLastError();
	return result;
}

// --- Saturation, near black and near white sheets ---------------------------------
//
// Block layout (one block per exported measure, stacked under one header row, columns
// = steps 0..n-1 after the legend column; r = raw option, s = stimulus option, 0 or 1):
//
//   SaturationSheet   "% Sat" row (100*i/(n-1), the percent the sweep passes to the
//                     generator), then for each of Red, Green, Blue, Yellow, Cyan,
//                     Magenta: X, Y, Z, [Raw X/Y/Z], [Stim R/G/B, Stim captured].
//                     Height = 1 + 6 * (3 + 3r + 4s).
//   NearBlackSheet    level row (the % level sent), X, Y, Z, [Raw X/Y/Z],
//   NearWhiteSheet    [Stim R/G/B, Stim captured], R, G, B, ColorTemp.
//                     Height = 8 + 3r + 4s.
//
// The stimulus option adds FOUR rows here, not three: "Stim captured" is 1 where the
// Stim R/G/B cells are the drive stimulus stored with that reading (GetStimulusValue,
// captured by CSensor::MeasureColor) and 0 where they are recomputed with the sweep's
// own generator math under the CURRENT settings (readings taken before stimulus
// capture, or a step never measured). Both can occur in one block, so the source is
// stated per cell. It is a number, not text: an XLS column takes its type from the
// header row, and a text literal in a float column is an SQL error that fails the sheet.
//
// No DeltaE row: the grid's near-black, near-white and saturation dE each have their
// own reference conventions, and a second copy of them here could drift from what the
// grid shows. A wrong value would be worse than none.
//
// These sheets are newer than the files a user may be appending to. A sheet absent
// from a file that already holds N measures is backfilled: every measure position up
// to N (and N+1 on an append) gets a block, this measure's with data and the others
// with their legends only, so the positional arithmetic holds for every later export.
// The legends are what keep a placeholder block's rows in the sheet: the Excel driver
// drops trailing rows with no text, which would leave the sheet short of N blocks.
// Anything else that does not match N * height is refused (IDS_EXPORT_LAYOUT_MISMATCH),
// as for the other sheets.

int CExport::SaturationBlockRows() const
{
	return 1 + 6 * ( 3 + ( m_bExportRaw ? 3 : 0 ) + ( m_bExportStimulus ? 4 : 0 ) );
}

int CExport::LevelsBlockRows() const
{
	return 8 + ( m_bExportRaw ? 3 : 0 ) + ( m_bExportStimulus ? 4 : 0 );
}

// Shared by CheckExistingLayout and the sheet writers. existing = data rows already in
// the sheet (its total rows less the header; <= 0 when the sheet is absent).
bool CExport::NewSheetLayoutMatches(int existing, int blockRows) const
{
	if ( existing <= 0 )
		return true;	// absent: backfilled by the writer
	if ( m_numExistingMeasures > 0 )
		return existing == m_numExistingMeasures * blockRows;
	return m_doReplace || ( existing % blockRows ) == 0;
}

// Which measure positions to write, and where the first one starts. One position
// (this measure's) normally; on a sheet absent from a file that already holds
// measures, every position from 1 (see the backfill note above).
void CExport::NewSheetBlockRange(CSpreadSheet & ss, int blockRows, int & first, int & last, int & target, long & rowNb) const
{
	int existing = ss.GetTotalRows() - 1;
	target = m_doReplace ? m_numToReplace : m_numExistingMeasures + 1;
	if ( existing <= 0 && m_numExistingMeasures > 0 )
	{
		first = 1;
		last = m_doReplace ? m_numExistingMeasures : m_numExistingMeasures + 1;
		rowNb = 2;
		return;
	}
	first = last = target;
	if ( m_doReplace )
		rowNb = (long)( m_numToReplace - 1 ) * blockRows + 2;
	else
		rowNb = ss.GetTotalRows() + 1;
}

void CExport::GetSheetFile(const char * sheet, CString & aFileName, CString & SheetOrSeparator) const
{
	SheetOrSeparator = sheet;
	if ( m_type == CSV )
	{
		aFileName = m_fileName + "." + SheetOrSeparator + ".csv";
		SheetOrSeparator = m_separator;
	}
	else
		aFileName = m_fileName;
}

// The rows common to both sheet kinds: X, Y, Z, then the optional raw and stimulus
// rows. stim[j] is the fallback stimulus for step j (used when the reading has none).
// size == 0 writes the legends alone (a backfilled placeholder block).
bool CExport::AddReadingRows(CSpreadSheet & ss, long & rowNb, const CString & prefix,
                             const CColor * colors, const ColorRGBDisplay * stim, int size)
{
	CRowArray Rows;
	bool result = true;
	int i, j;

	for ( i = 0; i < 3; i++ )
	{
		Rows.RemoveAll();
		Rows.Add(prefix + legendXYZ[i]);
		for ( j = 0; j < size; j++ )
			Rows.Add((float)colors[j][i]);
		result &= ss.AddRow(Rows, rowNb, m_doReplace);
		rowNb++;
	}

	if ( m_bExportRaw )
	{
		for ( i = 0; i < 3; i++ )
		{
			Rows.RemoveAll();
			Rows.Add(prefix + legendRawXYZ[i]);
			for ( j = 0; j < size; j++ )
				Rows.Add((float)(colors[j].HasRawXYZValue() ? colors[j].GetRawXYZValue()[i] : -1.0));
			result &= ss.AddRow(Rows, rowNb, m_doReplace);
			rowNb++;
		}
	}

	if ( m_bExportStimulus )
	{
		for ( i = 0; i < 3; i++ )
		{
			Rows.RemoveAll();
			Rows.Add(prefix + legendStimRGB[i]);
			for ( j = 0; j < size; j++ )
			{
				if ( colors[j].isValid() && colors[j].HasStimulusValue() )
					Rows.Add((float)colors[j].GetStimulusValue()[i]);
				else
					Rows.Add((float)stim[j][i]);
			}
			result &= ss.AddRow(Rows, rowNb, m_doReplace);
			rowNb++;
		}
		Rows.RemoveAll();
		Rows.Add(prefix + "Stim captured");
		for ( j = 0; j < size; j++ )
			Rows.Add((float)(( colors[j].isValid() && colors[j].HasStimulusValue() ) ? 1.0 : 0.0));
		result &= ss.AddRow(Rows, rowNb, m_doReplace);
		rowNb++;
	}

	return result;
}

bool CExport::SaveSaturationSheet()
{
	CRowArray Rows;
	CString tempString;
	bool result = true;
	int j;

	CMeasure * pMeasure = m_pDoc->GetMeasure();
	int size = pMeasure->GetSaturationSize();

	CString aFileName, SheetOrSeparator;
	GetSheetFile("SaturationSheet", aFileName, SheetOrSeparator);

	CSpreadSheet satSS(aFileName, SheetOrSeparator, m_doBackup);
	satSS.BeginTransaction();

	Rows.RemoveAll();
	Rows.Add("Measure");
	for ( j = 0; j < size; j++ )
	{
		tempString.Format("%d", j);
		Rows.Add(tempString, CRowArray::floatType);
	}
	result &= satSS.AddHeaders(Rows, true);

	int blockRows = SaturationBlockRows();
	if ( !NewSheetLayoutMatches(satSS.GetTotalRows() - 1, blockRows) )
	{
		m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
		return false;
	}
	int first, last, target;
	long rowNb;
	NewSheetBlockRange(satSS, blockRows, first, last, target, rowNb);

	// Fallback stimulus: the same GenerateSaturationColors call the sweeps make
	// (MeasureRedSatScale ... MeasureAllSaturationScales), at the document's active
	// saturation level, with the current transfer function, bit depth and range.
	static const bool satChannels[6][3] =
	{
		{ true,  false, false },	// Red
		{ false, true,  false },	// Green
		{ false, false, true  },	// Blue
		{ true,  true,  false },	// Yellow
		{ false, true,  true  },	// Cyan
		{ true,  false, true  }		// Magenta
	};
	std::vector<CColor> colors[6];
	std::vector<ColorRGBDisplay> stim[6];
	for ( int c = 0; c < 6; c++ )
	{
		colors[c].resize ( size > 0 ? size : 1 );
		stim[c].resize ( size > 0 ? size : 1 );
		if ( size > 0 )
			GenerateSaturationColors(GetColorReference(), &stim[c][0], size, satChannels[c][0], satChannels[c][1], satChannels[c][2],
			                         GetConfig()->m_GammaOffsetType, pMeasure->GetActiveSatLevel(),
			                         GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235());
		for ( j = 0; j < size; j++ )
		{
			switch ( c )
			{
				case 0: colors[c][j] = pMeasure->GetRedSat(j); break;
				case 1: colors[c][j] = pMeasure->GetGreenSat(j); break;
				case 2: colors[c][j] = pMeasure->GetBlueSat(j); break;
				case 3: colors[c][j] = pMeasure->GetYellowSat(j); break;
				case 4: colors[c][j] = pMeasure->GetCyanSat(j); break;
				default: colors[c][j] = pMeasure->GetMagentaSat(j); break;
			}
		}
	}

	for ( int m = first; m <= last; m++ )
	{
		int n = ( m == target ) ? size : 0;	// 0: legends only (backfilled placeholder)

		Rows.RemoveAll();
		Rows.Add("% Sat");
		for ( j = 0; j < n; j++ )
			Rows.Add((float)( size > 1 ? 100.0 * j / ( size - 1 ) : 0.0 ));
		result &= satSS.AddRow(Rows, rowNb, m_doReplace);
		rowNb++;

		for ( int c = 0; c < 6; c++ )
			result &= AddReadingRows(satSS, rowNb, CString(primariesName[c]) + " ", &colors[c][0], &stim[c][0], n);
	}

	result &= satSS.Commit();
	if ( !result )
		m_errorStr = satSS.GetLastError();
	return result;
}

// Near black (bNearWhite false) or near white. The level row is each reading's own
// level, the one the near black / near white charts plot and the grid's reference
// cells use (CMeasure::GetGrayReadingLevel): its stamped drive, else the slot the
// sweeps send (MeasureNearBlackScale / MeasureNearWhiteScale) - near black index
// i*(PQ ? 2 : 1), near white m_NearWhiteClipCol - size + i, on the 101-step grid,
// through ArrayIndexToGrayLevel with the current round-down, bit depth and range.
// That slot level is the fallback stimulus (neutral, R = G = B) for a reading
// without a captured one.
bool CExport::SaveLevelsSheet(bool bNearWhite)
{
	CRowArray Rows;
	CString tempString;
	bool result = true;
	int i, j;

	CMeasure * pMeasure = m_pDoc->GetMeasure();
	int size = bNearWhite ? pMeasure->GetNearWhiteScaleSize() : pMeasure->GetNearBlackScaleSize();

	CString aFileName, SheetOrSeparator;
	GetSheetFile(bNearWhite ? "NearWhiteSheet" : "NearBlackSheet", aFileName, SheetOrSeparator);

	CSpreadSheet levSS(aFileName, SheetOrSeparator, m_doBackup);
	levSS.BeginTransaction();

	Rows.RemoveAll();
	Rows.Add("Measure");
	for ( j = 0; j < size; j++ )
	{
		tempString.Format("%d", j);
		Rows.Add(tempString, CRowArray::floatType);
	}
	result &= levSS.AddHeaders(Rows, true);

	int blockRows = LevelsBlockRows();
	if ( !NewSheetLayoutMatches(levSS.GetTotalRows() - 1, blockRows) )
	{
		m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
		return false;
	}
	int first, last, target;
	long rowNb;
	NewSheetBlockRange(levSS, blockRows, first, last, target, rowNb);

	std::vector<CColor> colors ( size > 0 ? size : 1 );
	std::vector<ColorRGBDisplay> stim ( size > 0 ? size : 1 );
	std::vector<double> level ( size > 0 ? size : 1 );
	for ( j = 0; j < size; j++ )
	{
		int nCol = bNearWhite ? ( (int)pMeasure->m_NearWhiteClipCol - size + j )
		                      : ( j * ( GetConfig()->m_GammaOffsetType == 5 ? 2 : 1 ) );
		level[j] = pMeasure->GetGrayReadingLevel ( bNearWhite ? GRAY_SERIES_NEAR_WHITE : GRAY_SERIES_NEAR_BLACK, j );
		stim[j] = ColorRGBDisplay(ArrayIndexToGrayLevel(nCol, 101, GetConfig()->m_bUseRoundDown, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235()));
		colors[j] = bNearWhite ? pMeasure->GetNearWhite(j) : pMeasure->GetNearBlack(j);
	}

	CColorReference bRef = ((GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)?ContainerTransportReference(GetColorReference()):(GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)?CColorReference(HDTV):GetColorReference());

	for ( int m = first; m <= last; m++ )
	{
		int n = ( m == target ) ? size : 0;	// 0: legends only (backfilled placeholder)

		Rows.RemoveAll();
		Rows.Add(GetConfig()->m_PercentGray);
		for ( j = 0; j < n; j++ )
			Rows.Add((float)level[j]);
		result &= levSS.AddRow(Rows, rowNb, m_doReplace);
		rowNb++;

		result &= AddReadingRows(levSS, rowNb, CString(""), &colors[0], &stim[0], n);

		for ( i = 0; i < 3; i++ )
		{
			Rows.RemoveAll();
			Rows.Add(legendRGB[i]);
			for ( j = 0; j < n; j++ )
				Rows.Add((float)colors[j].GetRGBValue(bRef)[i]);
			result &= levSS.AddRow(Rows, rowNb, m_doReplace);
			rowNb++;
		}

		Rows.RemoveAll();
		Rows.Add("ColorTemp");
		for ( j = 0; j < n; j++ )
			Rows.Add((float)colors[j].GetXYZValue().GetColorTemp(GetColorReference()));
		result &= levSS.AddRow(Rows, rowNb, m_doReplace);
		rowNb++;
	}

	result &= levSS.Commit();
	if ( !result )
		m_errorStr = levSS.GetLastError();
	return result;
}

bool CExport::SaveSpectralSheet()
{
	CRowArray Rows;
	bool result=true;
	int rowNb=1;
	int i,j,nWavs = 0;

	double YWhite = m_pDoc->GetMeasure()->GetOnOffWhite().GetY();
	CColor rColor = m_pDoc->GetMeasure()->GetRedPrimary();
	CColor gColor = m_pDoc->GetMeasure()->GetGreenPrimary();
	CColor bColor = m_pDoc->GetMeasure()->GetBluePrimary();
	CColor yColor = m_pDoc->GetMeasure()->GetYellowSecondary();
	CColor cColor = m_pDoc->GetMeasure()->GetCyanSecondary();
	CColor mColor = m_pDoc->GetMeasure()->GetMagentaSecondary();
	CSpectrum rSpec = rColor.GetSpectrum();
	CSpectrum gSpec = gColor.GetSpectrum();
	CSpectrum bSpec = bColor.GetSpectrum();
	CSpectrum wSpec = m_pDoc->GetMeasure()->GetOnOffWhite().GetSpectrum();
	bool hasSpectrum = rColor.HasSpectrum();
	if (hasSpectrum)
		nWavs = rSpec.GetRows();

	CString SheetOrSeparator="SpectralSheet";
	CString aFileName;
	if(m_type == CSV)
	{
		aFileName=m_fileName+"."+SheetOrSeparator+".csv";
		SheetOrSeparator=m_separator;
	}
	else
		aFileName=m_fileName;

	// Fill primaries sheet
	CSpreadSheet spectralSS(aFileName, SheetOrSeparator,m_doBackup);
	spectralSS.BeginTransaction();

	Rows.RemoveAll();
	Rows.Add("Wavelength (nm)",CRowArray::floatType);
	for (j=0;j<3;j++)
		Rows.Add(primariesName[j],CRowArray::floatType);
	Rows.Add("White",CRowArray::floatType);

	result&=spectralSS.AddHeaders(Rows,true);

	if(m_doReplace)
		rowNb = (m_numToReplace-1)*(nWavs)+2;
	else
		rowNb=spectralSS.GetTotalRows()+1;

	if (hasSpectrum)
	{
		for (i=0; i<nWavs; i++)
		{
			Rows.RemoveAll();
			Rows.Add((float)rSpec.m_WaveLengthMin+rSpec.m_BandWidth*i);
			Rows.Add((float)rSpec[i]);
			if (gColor.HasSpectrum())
				Rows.Add((float)gSpec[i]);
			if (bColor.HasSpectrum())
				Rows.Add((float)bSpec[i]);
			if (m_pDoc->GetMeasure()->GetOnOffWhite().HasSpectrum())
				Rows.Add((float)wSpec[i]);
			result&=spectralSS.AddRow(Rows,rowNb,m_doReplace);
			rowNb++;
		}		
	}

	result&=spectralSS.Commit();
	if(!result)
		m_errorStr=spectralSS.GetLastError();
	return result;
}

// Dense display-profile cube: one row per measured patch (stimulus RGB% +
// measured XYZ / xyY / dE), so the profile can leave the .chc for external
// 3D-LUT / analysis tools. No-op when the document has no profile.
bool CExport::SaveProfileSheet()
{
	CMeasure * pM = m_pDoc->GetMeasure();
	if ( pM == NULL || !pM->HasProfileMeasures() )
		return true;

	CString SheetOrSeparator="ProfileSheet";
	CString aFileName;
	if(m_type == CSV)
	{
		aFileName=m_fileName+"."+SheetOrSeparator+".csv";
		SheetOrSeparator=m_separator;
	}
	else
		aFileName=m_fileName;

	CSpreadSheet profSS(aFileName, SheetOrSeparator, m_doBackup);
	profSS.BeginTransaction();

	CRowArray Rows;
	Rows.RemoveAll();
	Rows.Add("Patch");	Rows.Add("R%"); Rows.Add("G%"); Rows.Add("B%");
	Rows.Add("X"); Rows.Add("Y"); Rows.Add("Z");
	Rows.Add("x"); Rows.Add("y"); Rows.Add("dE");
	bool result = profSS.AddHeaders(Rows,true);

	int rowNb = 2;
	int n = pM->GetProfileMeasureSize();
	for ( int i = 0; i < n; i++ )
	{
		CColor c = pM->GetProfileMeasure(i);
		if ( !c.isValid() )
			continue;
		ColorRGBDisplay rgb = pM->GetProfilePatchRGB(i);
		ColorXYZ  xyz = c.GetXYZValue();
		ColorxyY  xyY = c.GetxyYValue();
		double    dE  = pM->ComputeProfileDE(c, i);

		Rows.RemoveAll();
		Rows.Add((float)i);
		Rows.Add((float)rgb[0]); Rows.Add((float)rgb[1]); Rows.Add((float)rgb[2]);
		Rows.Add((float)xyz[0]); Rows.Add((float)xyz[1]); Rows.Add((float)xyz[2]);
		Rows.Add((float)xyY[0]); Rows.Add((float)xyY[1]);
		Rows.Add((float)( dE >= 0.0 ? dE : 0.0 ));
		result &= profSS.AddRow(Rows,rowNb,m_doReplace);
		rowNb++;
	}

	result&=profSS.Commit();
	if(!result)
		m_errorStr=profSS.GetLastError();
	return result;
}


//////////////////////////////////////////////////////////////////////
// CGATS CTI3 (.ti3) export of the display profile and the patch lists.
//
// One file per source, each a single-table CTI3 that ArgyllCMS and DisplayCAL
// read (the writer is libHCFR/Ti3Export, on the in-tree CGATS library). The
// first source with readings goes to the chosen file name, every further one
// to "<name>.<source>.ti3" beside it, as the CSV export names its sheets.
// Sources in order: the display profile cube, then every patch list of the
// document in list order. Unmeasured and invalid slots are skipped; SAMPLE_ID
// is the slot index + 1, so a skipped slot leaves a gap and every row still
// names the slot it came from.
//
// Device values: the stimulus percent each reading stored at measure time
// (CColor::GetStimulusValue, 0-100 of the signal range). A reading without
// one (a file older than stimulus capture) gets the drive the measurement code
// computes for that slot: the profile cube's generated patch
// (GetProfilePatchRGB), or the patch list's definition codes decoded with the
// list's own declared bit depth and range (CsvCodeToPercent); then, as the
// sweep does, the container remap (RemapProfileToTransport, a no-op outside
// UHDTV3/4) under the current settings.
//
// White (LUMINANCE_XYZ_CDM2, and Y = 100 after normalization): the source's
// own reading at stimulus 100/100/100, taken in the same capture so no drift
// between sessions enters the scale; when the source has none, the document's
// measured grayscale white; when that is not measured either, the source's
// brightest reading.
//////////////////////////////////////////////////////////////////////

namespace
{
	struct Ti3Source
	{
		CString suffix;		// file-name part for a source after the first
		Ti3Table table;
		int skipped;		// slots not exported (unmeasured, invalid, or no drive)
	};

	// Fill one row from a reading; false when the reading has no stimulus and
	// no computed drive exists for its slot.
	bool FillTi3Reading ( Ti3Reading & rd, const CColor & c, const ColorRGBDisplay * pDrive, int slot )
	{
		ColorRGBDisplay rgb;
		if ( c.HasStimulusValue () )
			rgb = c.GetStimulusValue ();
		else if ( pDrive != NULL )
			rgb = *pDrive;
		else
			return false;
		ColorXYZ xyz = c.GetXYZValue ();
		rd.sampleId = slot + 1;
		for ( int ch = 0; ch < 3; ch++ )
		{
			rd.rgb[ch] = rgb[ch];
			rd.xyz[ch] = xyz[ch];
		}
		rd.spectrum.clear ();
		if ( c.HasSpectrum () )
		{
			CSpectrum s = c.GetSpectrum ();
			rd.spectrum.resize ( s.GetRows () );
			for ( int b = 0; b < s.GetRows (); b++ )
				rd.spectrum[b] = s[b];
		}
		return true;
	}

	// The spectral layout of the first reading, kept only when every reading
	// of the source carries a spectrum on that same layout.
	void SetTi3SpectralLayout ( Ti3Table & t, const std::vector<CColor> & used )
	{
		t.specBands = 0;
		if ( used.empty () || !used[0].HasSpectrum () )
			return;
		CSpectrum s0 = used[0].GetSpectrum ();
		for ( size_t i = 1; i < used.size (); i++ )
		{
			if ( !used[i].HasSpectrum () )
				return;
			CSpectrum s = used[i].GetSpectrum ();
			if ( s.GetRows () != s0.GetRows () || s.m_WaveLengthMin != s0.m_WaveLengthMin || s.m_WaveLengthMax != s0.m_WaveLengthMax )
				return;
		}
		t.specBands = s0.GetRows ();
		t.specStartNm = s0.m_WaveLengthMin;
		t.specEndNm = s0.m_WaveLengthMax;
	}

	void SetTi3White ( Ti3Table & t, CMeasure * pM )
	{
		int best = -1;
		for ( size_t i = 0; i < t.readings.size (); i++ )
		{
			const Ti3Reading & rd = t.readings[i];
			if ( fabs ( rd.rgb[0] - 100.0 ) < 1e-6 && fabs ( rd.rgb[1] - 100.0 ) < 1e-6 && fabs ( rd.rgb[2] - 100.0 ) < 1e-6 )
				if ( best < 0 || rd.xyz[1] > t.readings[best].xyz[1] )
					best = (int) i;
		}
		if ( best < 0 && pM->GetGrayScaleSize () > 0 )
		{
			CColor w = pM->GetGrayScaleWhite ();
			if ( w.isValid () && w.GetY () > 0.0 )
			{
				for ( int ch = 0; ch < 3; ch++ )
					t.whiteXYZ[ch] = w.GetXYZValue ()[ch];
				return;
			}
		}
		if ( best < 0 )
			for ( size_t i = 0; i < t.readings.size (); i++ )
				if ( best < 0 || t.readings[i].xyz[1] > t.readings[best].xyz[1] )
					best = (int) i;
		if ( best >= 0 )
			for ( int ch = 0; ch < 3; ch++ )
				t.whiteXYZ[ch] = t.readings[best].xyz[ch];
	}

	// Add the valid readings of one source; drive[] (may be empty) holds the
	// computed drive per slot for readings that carry no stimulus.
	void AddTi3Source ( std::vector<Ti3Source> & out, CMeasure * pM, const CString & suffix, const CString & descriptor,
	                    const std::vector<CColor> & readings, const std::vector<ColorRGBDisplay> & drive, int slots, int & skippedNoSource )
	{
		Ti3Source src;
		src.suffix = suffix;
		src.table.descriptor = (LPCSTR) descriptor;
		src.table.originator = "ColorHCFR";
		src.skipped = 0;
		std::vector<CColor> used;
		for ( int i = 0; i < slots; i++ )
		{
			Ti3Reading rd;
			if ( i < (int) readings.size () && readings[i].isValid ()
			  && FillTi3Reading ( rd, readings[i], ( i < (int) drive.size () ) ? &drive[i] : NULL, i ) )
			{
				src.table.readings.push_back ( rd );
				used.push_back ( readings[i] );
			}
			else
				src.skipped++;
		}
		if ( src.table.readings.empty () )
		{
			skippedNoSource += src.skipped;
			return;
		}
		SetTi3SpectralLayout ( src.table, used );
		SetTi3White ( src.table, pM );
		out.push_back ( src );
	}

	CString Ti3SafeName ( const CString & name )
	{
		CString s = name;
		const char * bad = "\\/:*?\"<>|";
		for ( int i = 0; i < s.GetLength (); i++ )
			if ( (unsigned char) s[i] < 32 || strchr ( bad, s[i] ) != NULL )
				s.SetAt ( i, '_' );
		s.Trim ();
		return s.IsEmpty () ? CString ( "set" ) : s;
	}
}

bool CExport::SaveTi3()
{
	CString Msg, Title;
	Title.LoadString ( IDS_EXPORT );
	CMeasure * pM = m_pDoc->GetMeasure();

	std::vector<Ti3Source> sources;
	int skippedNoSource = 0;

	if ( pM->HasProfileMeasures () )
	{
		int n = pM->GetProfileMeasureSize ();
		std::vector<CColor> readings ( n );
		std::vector<ColorRGBDisplay> drive ( n );
		for ( int i = 0; i < n; i++ )
		{
			readings[i] = pM->GetProfileMeasure ( i );
			drive[i] = pM->GetProfilePatchRGB ( i );
		}
		if ( n > 0 )
			RemapProfileToTransport ( &drive[0], n, GetColorReference(), GetConfig()->m_GammaOffsetType,
			                          GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
		CString desc;
		desc.Format ( "ColorHCFR display profile, %d^3 cube%s", pM->GetProfileCubeSize (), pM->GetProfileGrayExtras () ? " + gray ramp" : "" );
		AddTi3Source ( sources, pM, "Profile", desc, readings, drive, n, skippedNoSource );
	}

	// The active list's readings live in the measure band until harvested.
	pM->SyncActiveUserPatchSetFromBand ();
	for ( int s = 0; s < pM->GetUserPatchSetCount (); s++ )
	{
		const CUserPatchSet * set = pM->GetUserPatchSet ( s );
		int nRows = (int) set->rows.size ();
		std::vector<ColorRGBDisplay> drive ( nRows );
		for ( int i = 0; i < nRows; i++ )
			drive[i] = ColorRGBDisplay ( CsvCodeToPercent ( set->rows[i].r, set->bits, set->range ),
			                             CsvCodeToPercent ( set->rows[i].g, set->bits, set->range ),
			                             CsvCodeToPercent ( set->rows[i].b, set->bits, set->range ) );
		if ( nRows > 0 )
			RemapProfileToTransport ( &drive[0], nRows, GetColorReference(), GetConfig()->m_GammaOffsetType,
			                          GetConfig()->GetUse10bitLevels() != FALSE, GetConfig()->GetRGB16_235() != FALSE );
		int slots = max ( nRows, (int) set->measures.size () );
		CString desc;
		desc.Format ( "ColorHCFR patch list %s", set->name.c_str () );
		AddTi3Source ( sources, pM, set->name.c_str (), desc, set->measures, drive, slots, skippedNoSource );
	}

	if ( sources.empty () )
	{
		Msg.LoadString ( IDS_TI3_NOTHING );
		GetColorApp()->InMeasureMessageBox ( Msg, Title, MB_OK | MB_ICONINFORMATION );
		return false;
	}

	CString filter;
	filter.LoadString ( IDS_TI3_FILTER );
	CFileDialog fileSaveDialog ( FALSE, "ti3", NULL, OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT, filter );
	if ( fileSaveDialog.DoModal () != IDOK )
		return false;

	CString first = fileSaveDialog.GetPathName ();
	CString base = first;
	if ( base.GetLength () > 4 && base.Right ( 4 ).CompareNoCase ( ".ti3" ) == 0 )
		base = base.Left ( base.GetLength () - 4 );

	std::vector<CString> usedNames;
	CString written;
	int total = 0, skipped = skippedNoSource;
	for ( size_t i = 0; i < sources.size (); i++ )
	{
		CString path = first;
		if ( i > 0 )
		{
			CString name = Ti3SafeName ( sources[i].suffix ), tryName = name;
			for ( int k = 2; ; k++ )
			{
				bool clash = false;
				for ( size_t u = 0; u < usedNames.size (); u++ )
					if ( usedNames[u].CompareNoCase ( tryName ) == 0 )
						clash = true;
				if ( !clash )
					break;
				tryName.Format ( "%s_%d", (LPCSTR) name, k );
			}
			usedNames.push_back ( tryName );
			path = base + "." + tryName + ".ti3";
		}
		else
			usedNames.push_back ( Ti3SafeName ( sources[i].suffix ) );

		std::string err;
		if ( !WriteTi3File ( path, sources[i].table, err ) )
		{
			Msg.LoadString ( IDS_ERREXPORT );
			GetColorApp()->InMeasureMessageBox ( Msg + "\n" + path + "\n" + err.c_str (), Title, MB_OK | MB_ICONERROR );
			return false;
		}
		total += (int) sources[i].table.readings.size ();
		skipped += sources[i].skipped;
		written += path + "\n";
	}

	CString fmt;
	fmt.LoadString ( IDS_TI3_WRITTEN );
	Msg.Format ( fmt, total, skipped, (LPCSTR) written );
	GetColorApp()->InMeasureMessageBox ( Msg, Title, MB_OK | MB_ICONINFORMATION );
	return true;
}


bool CExport::SaveCCSheet()
{
	CRowArray Rows;
	CString tempString;
	CColorReference cRef = GetColorReference();
	bool result=true;
	int rowNb=1;
	int i,j;
                    char*  PatName[96]={
                    "White",
                    "6J",
                    "5F",
                    "6I",
                    "6K",
                    "5G",
                    "6H",
                    "5H",
                    "7K",
                    "6G",
                    "5I",
                    "6F",
                    "8K",
                    "5J",
                    "Black",
                    "2B",
                    "2C",
                    "2D",
                    "2E",
                    "2F",
                    "2G",
                    "2H",
                    "2I",
                    "2J",
                    "2K",
                    "2L",
                    "2M",
                    "3B",
                    "3C",
                    "3D",
                    "3E",
                    "3F",
                    "3G",
                    "3H",
                    "3I",
                    "3J",
                    "3K",
                    "3L",
                    "3M",
                    "4B",
                    "4C",
                    "4D",
                    "4E",
                    "4F",
                    "4G",
                    "4H",
                    "4I",
                    "4J",
                    "4K",
                    "4L",
                    "4M",
                    "5B",
                    "5C",
                    "5D",
                    "5K",
                    "5L",
                    "5M",
                    "6B",
                    "6C",
                    "6D",
                    "6L",
                    "6M",
                    "7B",
                    "7C",
                    "7D",
                    "7E",
                    "7F",
                    "7G",
                    "7H",
                    "7I",
                    "7J",
                    "7L",
                    "7M",
                    "8B",
                    "8C",
                    "8D",
                    "8E",
                    "8F",
                    "8G",
                    "8H",
                    "8I",
                    "8J",
                    "8L",
                    "8M",
                    "9B",
                    "9C",
                    "9D",
                    "9E",
                    "9F",
                    "9G",
                    "9H",
                    "9I",
                    "9J",
                    "9K",
                    "9L",
                    "9M" };
                    char*  PatNameCMS[19]={
						"White",
						"Black",
						"2E",
						"2F",
						"2K",
						"5D",
						"7E",
						"7F",
						"7G",
						"7H",
						"7I",
						"7J",
						"8D",
						"8E",
						"8F",
						"8G",
						"8H",
						"8I",
						"8J" };
                    char*  PatNameCPS[19]={
						"White",
						"D7",
						"D8",
						"E7",
						"E8",
						"F7",
						"F8",
						"G7",
						"G8",
						"H7",
						"H8",
						"I7",
						"I8",
						"J7",
						"J8",
						"CP-Light",
						"CP-Dark",
						"Dark Skin",
						"Light Skin" };
                    char*  PatNameAXIS[71]={
						"Black",
						"White 10",
						"White 20",
						"White 30",
						"White 40",
						"White 50",
						"White 60",
						"White 70",
						"White 80",
						"White 90",
						"White 100",
						"Red 10",
						"Red 20",
						"Red 30",
						"Red 40",
						"Red 50",
						"Red 60",
						"Red 70",
						"Red 80",
						"Red 90",
						"Red 100",
						"Green 10",
						"Green 20",
						"Green 30",
						"Green 40",
						"Green 50",
						"Green 60",
						"Green 70",
						"Green 80",
						"Green 90",
						"Green 100",
						"Blue 10",
						"Blue 20",
						"Blue 30",
						"Blue 40",
						"Blue 50",
						"Blue 60",
						"Blue 70",
						"Blue 80",
						"Blue 90",
						"Blue 100", 
						"Cyan 10",
						"Cyan 20",
						"Cyan 30",
						"Cyan 40",
						"Cyan 50",
						"Cyan 60",
						"Cyan 70",
						"Cyan 80",
						"Cyan 90",
						"Cyan 100", 
						"Magenta 10",
						"Magenta 20",
						"Magenta 30",
						"Magenta 40",
						"Magenta 50",
						"Magenta 60",
						"Magenta 70",
						"Magenta 80",
						"Magenta 90",
						"Magenta 100", 
						"Yellow 10",
						"Yellow 20",
						"Yellow 30",
						"Yellow 40",
						"Yellow 50",
						"Yellow 60",
						"Yellow 70",
						"Yellow 80",
						"Yellow 90",
						"Yellow 100"
					};

	CString SheetOrSeparator="ColorCheckerSheet";
	CString aFileName;
	if(m_type == CSV)
	{
		aFileName=m_fileName+"."+SheetOrSeparator+".csv";
		SheetOrSeparator=m_separator;
	}
	else
		aFileName=m_fileName;

	// Fill colorchecker sheet
	CSpreadSheet colorcheckerSS(aFileName, SheetOrSeparator,m_doBackup);
	colorcheckerSS.BeginTransaction();

	Rows.RemoveAll();
	Rows.Add("Color");
	for (i=0;i<3;i++)
	{
		Rows.Add(legendRow1cc[i],CRowArray::floatType);
		Rows.Add(legendRow2cc[i],CRowArray::floatType);
	}
	if ( m_bExportRaw )
	{
		Rows.Add(legendRawXYZ[0],CRowArray::floatType);
		Rows.Add(legendRawXYZ[1],CRowArray::floatType);
		Rows.Add(legendRawXYZ[2],CRowArray::floatType);
	}
	if ( m_bExportStimulus )
	{
		Rows.Add(legendStimRGB[0],CRowArray::floatType);
		Rows.Add(legendStimRGB[1],CRowArray::floatType);
		Rows.Add(legendStimRGB[2],CRowArray::floatType);
	}
	Rows.Add("deltaE",CRowArray::floatType);
	// See SaveGrayScaleSheet/SavePrimariesSheet: guard against replacing into a file whose
	// blocks were written with a different layout. Here the Raw/Stimulus options add COLUMNS
	// (not rows), so compare the existing column count - still current until AddHeaders
	// rewrites it just below - against the new header width. Replacing a mismatched layout
	// rewrites the header wider but leaves measures 2..N under the old, narrower one.
	bool ccHasExisting = m_doReplace ? ( m_numExistingMeasures > 0 )
	                                 : ( colorcheckerSS.GetTotalRows() > 0 );
	if ( ccHasExisting &&
	     (int)colorcheckerSS.GetTotalColumns() != (int)Rows.GetSize() )
	{
		m_errorStr.LoadString(IDS_EXPORT_LAYOUT_MISMATCH);
		return false;
	}
	result&=colorcheckerSS.AddHeaders(Rows,true);

	int size;
	BOOL isExtPat =( GetConfig()->m_CCMode == USER || GetConfig()->m_CCMode == CM10SAT || GetConfig()->m_CCMode == CM10SAT75 || GetConfig()->m_CCMode == CM5SAT || GetConfig()->m_CCMode == CM5SAT75 || GetConfig()->m_CCMode == CM4SAT || GetConfig()->m_CCMode == CM4SAT75 || GetConfig()->m_CCMode == CM4LUM || GetConfig()->m_CCMode == CM5LUM || GetConfig()->m_CCMode == CM10LUM || GetConfig()->m_CCMode == RANDOM250 || GetConfig()->m_CCMode == RANDOM500 || GetConfig()->m_CCMode == CM6NB || GetConfig()->m_CCMode == CMDNR || GetConfig()->m_CCMode == MASCIOR50);
	isExtPat = (isExtPat || GetConfig()->m_CCMode > 19);

	if (isExtPat)
		size = GetConfig()->GetCColorsSize();
    else
        size = GetConfig()->m_CCMode==CCSG?96:GetConfig()->m_CCMode==CMS||GetConfig()->m_CCMode==CPS?19:(GetConfig()->m_CCMode==AXIS?71:24);

	// Reconstruct the RGB stimulus (drive) values for each patch, using the same
	// generator the measurement used. GenerateCC24Colors re-reads the pattern CSV at
	// export time and writes up to MAX_USER_CC_PATCH_SIZE entries (or falls back to 24
	// on a failed read) - independent of the cached `size` used below, which can be
	// smaller or even 0. Size the buffer off the generator's own maximum, as every
	// other caller does (Measure.cpp, Controls/TargetWnd.cpp), so it can't overflow.
	// If the current CC mode isn't supported by the generator, ccStimValid stays false
	// and a -1 sentinel is written instead.
	std::vector<ColorRGBDisplay> ccStim;
	bool ccStimValid = false;
	if ( m_bExportStimulus )
	{
		ccStim.resize(MAX_USER_CC_PATCH_SIZE + 10);
		ccStimValid = ( GenerateCC24Colors(GetColorReference(), &ccStim[0], GetConfig()->m_CCMode, GetConfig()->m_GammaOffsetType, GetConfig()->GetUse10bitLevels(), GetConfig()->GetRGB16_235()) != FALSE );
	}

	// A user patch list's points: the list point white the grid's patch-list
	// page judges them against (CMeasure::GetListPointWhiteSource), read once.
	// ListPointDEWhiteY below puts it in place of YWhite; with none the dE
	// cell is empty, as the page shows none. Every built-in set, and a
	// measured prime white, keep YWhite.
	CColor ccListWhite;
	const ShownWhiteSource ccListWhiteSource = m_pDoc->GetMeasure()->GetListPointWhiteSource ( & ccListWhite );

	if(m_doReplace)
		rowNb=(m_numToReplace-1)*size+2;
	else
		rowNb=colorcheckerSS.GetTotalRows()+1;

	for(i=0;i<size;i++)
	{
		Rows.RemoveAll();
		if (GetConfig()->m_CCMode == CCSG)
        {
			Rows.Add(PatName[i]);
        } 
        else if (GetConfig()->m_CCMode == CMS)
        {
            Rows.Add(PatNameCMS[i]);
        }
        else if (GetConfig()->m_CCMode == CPS)
        {
            Rows.Add(PatNameCPS[i]);
        }
        else if (GetConfig()->m_CCMode == AXIS)
        {
            Rows.Add(PatNameAXIS[i]);
        }
        else if (isExtPat)
        {
            // Pass the name straight through - a user CSV name can exceed any fixed buffer
            // (the char[50]+sprintf here overran the stack on export).
            std::string name = GetConfig()->GetCColorsN(i);
            Rows.Add(name.c_str());
        }
        else 
		{
			CString msg;
			switch ( i )
			{
				case 0:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_1a:(GetConfig()->m_CCMode == SKIN?IDS_CC_1b:IDS_CC_1));
						break;
				case 1:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_2a:(GetConfig()->m_CCMode == SKIN?IDS_CC_2b:IDS_CC_2));
						break;
				case 2:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_3a:(GetConfig()->m_CCMode == SKIN?IDS_CC_3b:IDS_CC_3));
						break;
				case 3:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_4a:(GetConfig()->m_CCMode == SKIN?IDS_CC_4b:IDS_CC_4));
						break;
				case 4:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_5a:(GetConfig()->m_CCMode == SKIN?IDS_CC_5b:IDS_CC_5));
						break;
				case 5:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_6a:(GetConfig()->m_CCMode == SKIN?IDS_CC_6b:IDS_CC_6));
						break;
				case 6:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_7a:(GetConfig()->m_CCMode == SKIN?IDS_CC_7b:IDS_CC_7));
						break;
				case 7:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_8a:(GetConfig()->m_CCMode == SKIN?IDS_CC_8b:IDS_CC_8));
						break;
				case 8:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_9a:(GetConfig()->m_CCMode == SKIN?IDS_CC_9b:IDS_CC_9));
						break;
				case 9:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_10a:(GetConfig()->m_CCMode == SKIN?IDS_CC_10b:IDS_CC_10));
						break;
				case 10:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_11a:(GetConfig()->m_CCMode == SKIN?IDS_CC_11b:IDS_CC_11));
						break;
				case 11:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_12a:(GetConfig()->m_CCMode == SKIN?IDS_CC_12b:IDS_CC_12));
						break;
				case 12:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_13a:(GetConfig()->m_CCMode == SKIN?IDS_CC_13b:IDS_CC_13));
						break;
				case 13:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_14a:(GetConfig()->m_CCMode == SKIN?IDS_CC_14b:IDS_CC_14));
						break;
				case 14:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_15a:(GetConfig()->m_CCMode == SKIN?IDS_CC_15b:IDS_CC_15));
						break;
				case 15:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_16a:(GetConfig()->m_CCMode == SKIN?IDS_CC_16b:IDS_CC_16));
						break;
				case 16:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_17a:(GetConfig()->m_CCMode == SKIN?IDS_CC_17b:IDS_CC_17));
						break;
				case 17:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_18a:(GetConfig()->m_CCMode == SKIN?IDS_CC_18b:IDS_CC_18));
						break;
				case 18:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_19a:(GetConfig()->m_CCMode == SKIN?IDS_CC_19b:IDS_CC_19));
						break;
				case 19:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_20a:(GetConfig()->m_CCMode == SKIN?IDS_CC_20b:IDS_CC_20));
						break;
				case 20:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_21a:(GetConfig()->m_CCMode == SKIN?IDS_CC_21b:IDS_CC_21));
						break;
				case 21:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_22a:(GetConfig()->m_CCMode == SKIN?IDS_CC_22b:IDS_CC_22));
						break;
				case 22:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_23a:(GetConfig()->m_CCMode == SKIN?IDS_CC_23b:IDS_CC_23));
						break;
				case 23:
						msg.LoadStringA(GetConfig()->m_CCMode == CMC?IDS_CC_24a:(GetConfig()->m_CCMode == SKIN?IDS_CC_24b:IDS_CC_24));
						break;
            		 default:
				        msg.LoadStringA(IDS_CC_24a);
            }
			Rows.Add(msg);
		}
		
		for(j=0;j<3;j++)
		{
			if (m_pDoc->GetMeasure()->GetCC24Sat(i).isValid())
				Rows.Add((float)m_pDoc->GetMeasure()->GetCC24Sat(i).GetXYZValue()[j]);
			else
				Rows.Add(-1.0);
		}
		
		CColorReference  bRef = ((GetColorReference().m_standard == UHDTV3 || GetColorReference().m_standard == UHDTV4)?ContainerTransportReference(GetColorReference()):(GetColorReference().m_standard == HDTVa || GetColorReference().m_standard == HDTVb)?CColorReference(HDTV):GetColorReference());

		for(j=0;j<3;j++)
		{
			if (m_pDoc->GetMeasure()->GetCC24Sat(i).isValid())
				Rows.Add((float)m_pDoc->GetMeasure()->GetCC24Sat(i).GetRGBValue(bRef)[j]);
			else
				Rows.Add(-1.0);
		}

		if ( m_bExportRaw || m_bExportStimulus )
		{
			// One fetch shared by both blocks: GetCC24Sat returns CColor by value
			// (a deep copy including any spectrum), so fetch once per patch.
			CColor cc = m_pDoc->GetMeasure()->GetCC24Sat(i);
			if ( m_bExportRaw )
			{
				for(j=0;j<3;j++)
				{
					if (cc.isValid() && cc.HasRawXYZValue())
						Rows.Add((float)cc.GetRawXYZValue()[j]);
					else
						Rows.Add(-1.0);
				}
			}
			if ( m_bExportStimulus )
			{
				// Prefer the drive stimulus captured with the measurement; fall back to the
				// generator reconstruction (ccStim) for patches measured before stimulus capture.
				for(j=0;j<3;j++)
				{
					if ( cc.isValid() && cc.HasStimulusValue() )
						Rows.Add((float)cc.GetStimulusValue()[j]);
					else
						Rows.Add(ccStimValid ? (float)ccStim[i][j] : (float)-1.0);
				}
			}
		}

		CColor aColor,aReference;
		double YWhite, RefWhite = 1.0;
		if (GetConfig()->m_colorStandard != HDTVa && GetConfig()->m_colorStandard != HDTVb )
			YWhite = m_pDoc->GetMeasure()->GetPrimeWhite().GetY();
		else
			YWhite = m_pDoc->GetMeasure()->GetOnOffWhite().GetY();
		const bool bNoWhite = ! ListPointDEWhiteY ( ccListWhiteSource, ccListWhite, YWhite, & YWhite );
		// dE ITP (formula 7): an empty cell against a reference not established
		// in cd/m2 (CMeasure::IsDEFigureShown).
		const bool bShowDE = m_pDoc->GetMeasure()->IsDEFigureShown ( DEITP_REF_CC, 0, true );
		// dE ITP in PQ HDR10: the figure needs no list white (IsDEWhiteFree)
		const bool bCCItpFree = m_pDoc->GetMeasure()->IsDEWhiteFree ( DEITP_REF_CC, 0, true );
		const double sItp = m_pDoc->GetMeasure()->GetHDRRefScale();

		CColor NoDataColor;
		double tmWhite = TmDiffuseWhiteNits(NoDataColor, NoDataColor);
		if (GetConfig()->m_GammaOffsetType == 5)
		{
			if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
				YWhite = m_pDoc->GetMeasure()->GetGrayScaleWhite().GetY() ;
			else
			{
				// Unified HDR convention: references are GetHDRRefScale-scaled
				// below, measured white unrescaled. The manual generator keeps
				// the legacy pair so the export reproduces the on-screen grid,
				// which gates its own scale on enumManual.
				RefWhite = YWhite / (tmWhite) ;
				if (GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual)
					YWhite = YWhite * 94.37844 / (tmWhite) ;
			}
		}

		aColor = m_pDoc->GetMeasure()->GetCC24Sat(i);
		m_pDoc->GetMeasure()->GetRefCC24Sat(i, aReference);
		if (GetConfig()->m_GammaOffsetType == 5)
		{
			if (GetConfig()->m_CCMode >= MASCIOR50 && GetConfig()->m_CCMode <= CCMAXHDR)
			{
				aReference.SetX(aReference.GetX() * 100.);
				aReference.SetY(aReference.GetY() * 100.);
				aReference.SetZ(aReference.GetZ() * 100.);
			}
			else
			{
				double s = ( GetConfig()->GetGeneratorType() == CColorHCFRConfig::enumManual ) ? 105.95640 : m_pDoc->GetMeasure()->GetHDRRefScale();
				aReference.SetX(aReference.GetX() * s);
				aReference.SetY(aReference.GetY() * s);
				aReference.SetZ(aReference.GetZ() * s);
			}
		}

		if (aColor.isValid() && ( ( bNoWhite && ! bCCItpFree ) || ! bShowDE ))
			Rows.Add("");	// no white: no dE (an empty cell, as for a gray with no target)
		else if (aColor.isValid())
			Rows.Add(aColor.GetDeltaE(DEItpSpendYWhite ( bCCItpFree, sItp, YWhite ), aReference, DEItpSpendYWhiteRef ( bCCItpFree, sItp, RefWhite ), bRef, GetConfig()->m_dE_form, false, GetConfig()->gw_Weight ));
		else
			Rows.Add(-1);

		result&=colorcheckerSS.AddRow(Rows,rowNb,m_doReplace);
		rowNb++;
	}


	result&=colorcheckerSS.Commit();
	if(!result)
		m_errorStr=colorcheckerSS.GetLastError();
	return result;
}
