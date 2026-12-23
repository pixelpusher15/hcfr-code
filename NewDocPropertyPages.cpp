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
/////////////////////////////////////////////////////////////////////////////

// NewDocPropertyPages.cpp : implementation file
//

#include "stdafx.h"
#include "resource.h"
#include "ColorHCFR.h"
#include "NewDocPropertyPages.h"
#include "NewDocWizard.h"
#include "RadioExchange.h"
#include "ArgyllMeterWrapper.h"

extern void ArgyllExcludeActiveGeneratorComPorts();	// ArgyllSensor.cpp

#ifdef _DEBUG
#undef THIS_FILE
static char BASED_CODE THIS_FILE[] = __FILE__;
#endif

IMPLEMENT_DYNCREATE(CSensorSelectionPropPage, CPropertyPageWithHelp)
IMPLEMENT_DYNCREATE(CGeneratorSelectionPropPage, CPropertyPageWithHelp)

/////////////////////////////////////////////////////////////////////////////
// CGeneratorSelectionPropPage property page

CGeneratorSelectionPropPage::CGeneratorSelectionPropPage() : CPropertyPageWithHelp(CGeneratorSelectionPropPage::IDD)
{
	//{{AFX_DATA_INIT(CGeneratorSelectionPropPage)
	m_generatorChoice = 0;
	//}}AFX_DATA_INIT

	// Init selection with previoulsy stored value
	m_generatorChoice = GetConfig()->GetGeneratorType();
}

CGeneratorSelectionPropPage::~CGeneratorSelectionPropPage()
{
	// save current selection in the registry to be the next default value
	 GetConfig()->SetGeneratorType((CColorHCFRConfig::GeneratorType)m_generatorChoice);
}

void CGeneratorSelectionPropPage::DoDataExchange(CDataExchange* pDX)
{
	CPropertyPageWithHelp::DoDataExchange(pDX);
	//{{AFX_DATA_MAP(CGeneratorSelectionPropPage)
	DDX_Control(pDX, IDC_GENERATORCHOICE_COMBO, m_generatorChoiceCtrl);
	DDX_CBIndex(pDX, IDC_GENERATORCHOICE_COMBO, m_generatorChoice);
	//}}AFX_DATA_MAP

	if(pDX->m_bSaveAndValidate != 0)	// 0=init 1=save
		m_currentID=m_generatorChoiceCtrl.GetCurSel();
		if (m_currentID == 1) m_currentID++; //KiGen removed, 2nd choice id needs to be incremented
	else
	{
		// In case of language changing, the default name can be incorrect
		if ( m_generatorChoiceCtrl.GetCurSel() < 0 )
			m_generatorChoiceCtrl.SetCurSel(0);
	}
	GetConfig()->SetGeneratorType((CColorHCFRConfig::GeneratorType)m_generatorChoice);
}


BEGIN_MESSAGE_MAP(CGeneratorSelectionPropPage, CPropertyPageWithHelp)
	//{{AFX_MSG_MAP(CGeneratorSelectionPropPage)
		// NOTE: the ClassWizard will add message map macros here
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()



BOOL CGeneratorSelectionPropPage::OnSetActive() 
{
	CPropertySheetWithHelp * psheet = (CPropertySheetWithHelp*) GetParent();   
	psheet->SetWizardButtons(PSWIZB_NEXT);

	return CPropertyPageWithHelp::OnSetActive();
}

BOOL CGeneratorSelectionPropPage::OnWizardFinish() 
{
	UpdateData(TRUE);	// To update string
	return CPropertyPageWithHelp::OnWizardFinish();
}

UINT CGeneratorSelectionPropPage::GetHelpId ( LPSTR lpszTopic )
{
	return HID_SELECT_GENERATOR;
}

/////////////////////////////////////////////////////////////////////////////
// CSensorSelectionPropPage property page

CSensorSelectionPropPage::CSensorSelectionPropPage() : CPropertyPageWithHelp(CSensorSelectionPropPage::IDD)
{
	//{{AFX_DATA_INIT(CSensorSelectionPropPage)
	m_sensorChoice = _T("");
	m_trainingFileName = _T("");
	m_sensorTrainingMode = -1;
	//}}AFX_DATA_INIT

	// Init selection with previoulsy stored value
	m_sensorChoice = GetConfig()->GetProfileString("Defaults","Sensor","");
	m_trainingFileName = GetConfig()->GetProfileString("Defaults","Training FileName","");
	m_sensorTrainingMode = GetConfig()->GetProfileInt("Defaults","Training Mode",1);
	m_bInWizard = FALSE;
}

CSensorSelectionPropPage::~CSensorSelectionPropPage()
{
	// save current selection in the registry to be the next default value
	GetConfig()->WriteProfileString("Defaults","Sensor",m_sensorChoice);
	GetConfig()->WriteProfileString("Defaults","Training FileName",m_trainingFileName);
	GetConfig()->WriteProfileInt("Defaults","Training Mode",m_sensorTrainingMode);
}

void CSensorSelectionPropPage::DoDataExchange(CDataExchange* pDX)
{
	CPropertyPageWithHelp::DoDataExchange(pDX);
	DDX_Control(pDX, IDC_SENSORTRAININGFILE_COMBO, m_trainingFileCombo);
	DDX_Control(pDX, IDC_SENSORCHOICE_COMBO, m_sensorChoiceCtrl);
    if(m_sensorChoiceCtrl.GetCount() == 0)
    {
        // Shared with CArgyllSensor::Serialize - see ArgyllSensor.cpp.
        ArgyllExcludeActiveGeneratorComPorts();

        std::string errorMessage;
        ArgyllMeterWrapper::ArgyllMeterWrappers argyllMeters = ArgyllMeterWrapper::getDetectedMeters(errorMessage);
        if(!errorMessage.empty())
        {
           GetColorApp()->InMeasureMessageBox(errorMessage.c_str(), "Argyll Error", MB_OK | MB_ICONEXCLAMATION);
        }
        for(size_t i(0); i < argyllMeters.size(); ++i)
        {
            AddSensor(argyllMeters[i]->getMeterName().c_str(), (int)argyllMeters[i]);
        }
        AddSensor(_T("Simulated sensor"), 1);
        // Never run on hardware: the list says so. The sensor's own name (GetName) has no
        // suffix, and the saved default still selects it - CB_SELECTSTRING matches a prefix.
        CString unverified; unverified.LoadString(IDS_DEVICE_UNVERIFIED);
        AddSensor(CString(_T("Colorimetry Research CR-100/250/300")) + unverified, 7);
        AddSensor(CString(_T("Admesy PCM2X / Prometheus")) + unverified, 8);
#ifdef USE_NON_FREE_CODE //all should run under ArgyllCMS license
        AddSensor(_T("Spyder II"), 2);
        AddSensor(_T("Eye One"), 4);
        AddSensor(_T("Mazet MTCS-C2"), 5);
        AddSensor(_T("Spyder 3"), 6);
        AddSensor(_T("DTP-94"), 3);
        AddSensor(_T("HCFR Sensor"), 0);
#endif
    }

	DDX_CBString(pDX, IDC_SENSORCHOICE_COMBO, m_sensorChoice);
	static const UINT kSensorTrainingRadios[] =
		{ IDC_SENSORTRAININGMODE_RADIO1, IDC_SENSORTRAININGMODE_RADIO2 };
	DDX_RadioByID(pDX, m_sensorTrainingMode, kSensorTrainingRadios);

	if(pDX->m_bSaveAndValidate != 0)	// 0=init 1=save
		m_currentID=m_sensorChoiceCtrl.GetItemData(m_sensorChoiceCtrl.GetCurSel());
	else
	{
		// In case of language changing, the default name can be incorrect
		if ( m_sensorChoiceCtrl.GetCurSel() < 0 )
			m_sensorChoiceCtrl.SetCurSel(0);
	}
}


BEGIN_MESSAGE_MAP(CSensorSelectionPropPage, CPropertyPageWithHelp)
	//{{AFX_MSG_MAP(CSensorSelectionPropPage)
	ON_CBN_SELCHANGE(IDC_SENSORCHOICE_COMBO, OnSelchangeSensorchoiceCombo)
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()

BOOL CSensorSelectionPropPage::OnSetActive() 
{
	CPropertySheetWithHelp* psheet = (CPropertySheetWithHelp*) GetParent();   
	psheet->SetWizardButtons(PSWIZB_BACK |PSWIZB_FINISH);

	BOOL bRet = CPropertyPageWithHelp::OnSetActive();
	
	OnSelchangeSensorchoiceCombo();
	
	return bRet;
}

void CSensorSelectionPropPage::OnOK() 
{
	OnWizardFinish();
}

void CSensorSelectionPropPage::AddSensor(LPCTSTR name, int id)
{
    int index = m_sensorChoiceCtrl.AddString(name);
    m_sensorChoiceCtrl.SetItemData(index, id);
}

BOOL CSensorSelectionPropPage::OnInitDialog()
{
    BOOL result = CPropertyPageWithHelp::OnInitDialog();
	if ( m_bInWizard )
	{
		// Below the meter list, where the correction controls are for the other
		// sensors; shown instead of them (UpdateWizardStep).
		CRect rc ( 20, 45, 296, 75 );
		MapDialogRect ( & rc );
		CString	str;
		str.LoadString ( IDS_MCP_METER_PAGE_NOTE );
		m_wizardNote.Create ( str, WS_CHILD | SS_LEFT, rc, this, IDC_SENSOR_WIZARD_NOTE );
		m_wizardNote.SetFont ( GetFont () );
	}
    return result;
}

// The wizard: whether a Correction step follows the selected meter, and the page
// to match - the meter list alone and Next, or the correction file controls and
// Finish as before.
void CSensorSelectionPropPage::UpdateWizardStep()
{
	CNewDocWizard *	pWizard = (CNewDocWizard *) GetParent ();
	const bool		bStep = pWizard -> CandidateHasCorrectionStep ( m_currentID );
	pWizard -> SetWizardButtons ( PSWIZB_BACK | ( bStep ? PSWIZB_NEXT : PSWIZB_FINISH ) );

	CWnd *	pCombo = GetDlgItem ( IDC_SENSORCHOICE_COMBO );
	CRect	rcCombo;
	pCombo -> GetWindowRect ( & rcCombo );
	for ( CWnd * pChild = GetWindow ( GW_CHILD ); pChild != NULL; pChild = pChild -> GetNextWindow () )
	{
		if ( pChild == pCombo || pChild -> GetSafeHwnd () == m_wizardNote.GetSafeHwnd () )
			continue;
		CRect	rc;
		pChild -> GetWindowRect ( & rc );
		if ( rc.bottom <= rcCombo.top )
			continue;	// the list's own label
		pChild -> ShowWindow ( bStep ? SW_HIDE : SW_SHOW );
	}
	if ( ::IsWindow ( m_wizardNote.GetSafeHwnd () ) )
		m_wizardNote.ShowWindow ( bStep ? SW_SHOW : SW_HIDE );
}

LRESULT CSensorSelectionPropPage::OnWizardNext()
{
	UpdateData(TRUE);	// To update values
	CNewDocWizard *	pWizard = (CNewDocWizard *) GetParent ();
	if ( ! pWizard -> CandidateHasCorrectionStep ( m_currentID ) )
		return -1;
	return CPropertyPageWithHelp::OnWizardNext();
}


BOOL CSensorSelectionPropPage::OnWizardFinish() 
{
	int				nSel;
	CString			strPath;
	CString			strFileName;

	UpdateData(TRUE);	// To update values

	GetConfig () -> GetEtalonPath ( strPath );
	
	nSel = m_trainingFileCombo.GetCurSel ();
	if ( nSel >= 0 )
	{
		m_trainingFileCombo.GetLBText ( nSel, strFileName );
		m_trainingFileName = strPath + strFileName + ".thc";
	}
	else
		m_trainingFileName.Empty ();

	return CPropertyPageWithHelp::OnWizardFinish();
}

UINT CSensorSelectionPropPage::GetHelpId ( LPSTR lpszTopic )
{
	return HID_SELECT_SENSOR;
}

LPCSTR CSensorSelectionPropPage::GetThcFileSubDir ( int nSensorID ) 
{
	switch ( nSensorID ) 
	{ 
		case 0: 
			 return "Etalon_HCFR"; 

		case 1:
			 return "Etalon_Simulation";

		case 2:
			 return "Etalon_S2";

		case 3: 
			 return "Etalon_DTP94";

		case 4: 
			 return "Etalon_I1";

		case 5: 
			 return "Etalon_MTCS";

		case 6:
			 return "Etalon_S3";

		case 7:
			 return "Etalon_CRI";

		case 8:
			 return "Etalon_Admesy";

		default:
            return "Etalon_Argyll";
	} 
}

void CSensorSelectionPropPage::OnSelchangeSensorchoiceCombo() 
{
	int				i, nSel = -1;
	BOOL			bFileFound;
	char			szBuf [ 256 ];
	LPSTR			lpStr;
	CString			str;
	CString			strPath;
	CString			strSubDir;
	CString			strSearch;
	CString			strFileName;
	HANDLE			hFind;
	WIN32_FIND_DATA	wfd;

	UpdateData(TRUE);	// To update values
	
	m_trainingFileCombo.ResetContent ();

	strSubDir = GetFileSubDir ();
	
	if ( ! strSubDir.IsEmpty () )
	{
		if ( m_currentID < 2)
		{
			// Sensor needing calibration file
			str.LoadString ( IDS_CREATE_CALIBRATION_FILE );
		}
		else
		{
			// Sensor accepting calibration file
			CheckRadioButton ( IDC_SENSORTRAININGMODE_RADIO2, IDC_SENSORTRAININGMODE_RADIO1, IDC_SENSORTRAININGMODE_RADIO2 );
			str.LoadString ( IDS_DONOTUSE_CALIBRATION );
		}

		GetDlgItem (IDC_SENSORTRAININGMODE_RADIO2) -> SetWindowText ( str );
		
		GetDlgItem (IDC_SENSORTRAININGMODE_RADIO1) -> EnableWindow ( TRUE );
		GetDlgItem (IDC_SENSORTRAININGMODE_RADIO2) -> EnableWindow ( TRUE );
		m_trainingFileCombo.EnableWindow ( TRUE );

		GetConfig () -> GetEtalonPath ( strPath );

		bFileFound = FALSE;
		strSearch = strPath + "*.thc";
			
		hFind = FindFirstFile ( (LPCSTR) strSearch, & wfd );
		if ( hFind != INVALID_HANDLE_VALUE )
		{
			do
			{
				strcpy ( szBuf, wfd.cFileName );
				lpStr = strrchr ( szBuf, '.' );
				if ( lpStr )
					lpStr [ 0 ] = '\0';
				i = m_trainingFileCombo.AddString ( szBuf );
				strFileName = strPath + wfd.cFileName;
				if ( strFileName == m_trainingFileName )
					nSel = i;

				bFileFound = TRUE;
			} while ( FindNextFile ( hFind, & wfd ) );

			FindClose ( hFind );
		}
		m_trainingFileCombo.SetCurSel ( nSel >= 0 ? nSel : 0 );

		if ( ! bFileFound && m_currentID >= 2 && m_currentID < 7)
		{
			// No calibration file
			GetDlgItem (IDC_SENSORTRAININGMODE_RADIO1) -> EnableWindow ( FALSE );
			GetDlgItem (IDC_SENSORTRAININGMODE_RADIO2) -> EnableWindow ( FALSE );
			m_trainingFileCombo.EnableWindow ( FALSE );
		}
		else if ( ! bFileFound )
		{
			// No file to load, so "use existing" would hand the document an empty
			// path to open. Put the sensor on the other choice - create a new
			// correction file (HCFR, simulated) or none (the rest) - which stays
			// available.
			CheckRadioButton ( IDC_SENSORTRAININGMODE_RADIO2, IDC_SENSORTRAININGMODE_RADIO1, IDC_SENSORTRAININGMODE_RADIO2 );
			GetDlgItem (IDC_SENSORTRAININGMODE_RADIO1) -> EnableWindow ( FALSE );
			m_trainingFileCombo.EnableWindow ( FALSE );
		}
	}
	else
	{
		str.LoadString ( IDS_DONOTUSE_CALIBRATION );
		GetDlgItem (IDC_SENSORTRAININGMODE_RADIO2) -> SetWindowText ( str );
		CheckRadioButton ( IDC_SENSORTRAININGMODE_RADIO2, IDC_SENSORTRAININGMODE_RADIO1, IDC_SENSORTRAININGMODE_RADIO2 );
		GetDlgItem (IDC_SENSORTRAININGMODE_RADIO1) -> EnableWindow ( FALSE );
		GetDlgItem (IDC_SENSORTRAININGMODE_RADIO2) -> EnableWindow ( FALSE );
		m_trainingFileCombo.SetCurSel ( -1 );
		m_trainingFileCombo.EnableWindow ( FALSE );
	}

	if ( m_bInWizard )
		UpdateWizardStep ();
}

