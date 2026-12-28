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

// NewDocWizard.cpp : implementation file
//

#include "stdafx.h"
#include "ColorHCFR.h"
#include "NewDocWizard.h"
#include "ArgyllSensor.h"

extern CSensor * CreateSensorObject(int aID);	// datasetdoc.cpp

#ifdef _DEBUG
#undef THIS_FILE
static char BASED_CODE THIS_FILE[] = __FILE__;
#endif

/////////////////////////////////////////////////////////////////////////////
// CNewDocWizard

IMPLEMENT_DYNAMIC(CNewDocWizard, CPropertySheetWithHelp)

CNewDocWizard::CNewDocWizard(CWnd* pWndParent)
	 : CPropertySheetWithHelp(IDS_PROPSHT_CAPTION, pWndParent)
{
	// Add all of the property pages here.  Note that
	// the order that they appear in here will be
	// the order they appear in on screen.  By default,
	// the first page of the set is the active one.
	// One way to make a different property page the 
	// active one is to call SetActivePage().

	m_pCandidate = NULL;
	m_candidateId = 0;
	m_Page2.m_bInWizard = TRUE;
	m_Page3.m_bWizard = TRUE;

	AddPage(&m_Page1);
	AddPage(&m_Page2);
	AddPage(&m_Page3);

	SetWizardMode();
}

CNewDocWizard::~CNewDocWizard()
{
	DiscardCandidate();
}

// The sensor of the meter page's selection, made when it is selected so the meter
// page knows whether a Correction step follows, and kept for that step: it starts
// the meter (BeginConfigure) and puts the choice in force on this object, which the
// document then takes (TakeCandidate). A sensor with no correction step is only
// asked; the document makes its own, as before. No constructor touches a device.
CSensor * CNewDocWizard::CandidateFor(int sensorId)
{
	if ( m_pCandidate != NULL && m_candidateId == sensorId )
		return m_pCandidate;
	DiscardCandidate();
	m_pCandidate = CreateSensorObject(sensorId);
	m_candidateId = sensorId;
	return m_pCandidate;
}

bool CNewDocWizard::CandidateHasCorrectionStep(int sensorId)
{
	CSensor * pSensor = CandidateFor(sensorId);
	CArgyllSensor * pArgyll = NULL;
	if ( pSensor != NULL && pSensor->HasCorrectionStep() )
		pArgyll = DYNAMIC_DOWNCAST(CArgyllSensor, pSensor);
	if ( m_Page3.m_pSensor != pArgyll )
	{
		m_Page3.CancelWizardSession();
		m_Page3.m_pSensor = pArgyll;
	}
	return pArgyll != NULL;
}

// Back or Cancel on the Correction step has put the sensor back already
// (CancelWizardSession); a session still open is cancelled here before the delete.
void CNewDocWizard::DiscardCandidate()
{
	if ( m_pCandidate != NULL && m_Page3.m_pSensor == m_pCandidate )
	{
		m_Page3.CancelWizardSession();
		m_Page3.m_pSensor = NULL;
	}
	delete m_pCandidate;
	m_pCandidate = NULL;
}

CSensor * CNewDocWizard::TakeCandidate()
{
	CSensor * pSensor = m_pCandidate;
	m_pCandidate = NULL;
	m_Page3.m_pSensor = NULL;
	return pSensor;
}


BEGIN_MESSAGE_MAP(CNewDocWizard, CPropertySheetWithHelp)
	//{{AFX_MSG_MAP(CNewDocWizard)
		// NOTE - the ClassWizard will add and remove mapping macros here.
	//}}AFX_MSG_MAP
END_MESSAGE_MAP()


/////////////////////////////////////////////////////////////////////////////
// CNewDocWizard message handlers

BOOL CNewDocWizard::OnInitDialog()
{
	BOOL bResult = CPropertySheetWithHelp::OnInitDialog();
	CenterWindow();
	return bResult;
}


