/////////////////////////////////////////////////////////////////////////////
//
//  This file is subject to the terms of the GNU General Public License as
//  published by the Free Software Foundation.  A copy of this license is
//  included with this software distribution in the file COPYING.htm. If you
//  do not have a copy, you may obtain a copy by writing to the Free
//  Software Foundation, 675 Mass Ave, Cambridge, MA 02139, USA.
//
//  This software is distributed in the hope that it is useful,
//  but WITHOUT ANY WARRANTY; without even the implied warranty of
//  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
//  GNU General Public License for more details
/////////////////////////////////////////////////////////////////////////////

// CCRISensor: Colorimetry Research CR-100 (colorimeter) and CR-250 / CR-300
// (spectroradiometers), read as tristimulus XYZ.
//
// Clean-room implementation from the CRI "Remote Communications Manual" 1.36;
// no vendor source is used. The meter is a USB virtual COM port (USB VID 0x2799,
// bound to Windows' usbser.sys by CRI's installer) speaking ASCII line commands:
//   RC Model, RC ID, RC InstrumentType   identify, from the configuration (4.3.2.1-3)
//   M         capture; returns when done:  OK:0:M:No errors  or  ER:<code>:M:<text> (4.3.4.1)
//   RM XYZ    the last capture's CIE 1931 2-degree XYZ:  OK:0:RM XYZ:X,Y,Z (4.3.1.27)
// A command ends in CR, LF or CR LF (manual section 2.2). Every exchange is
// written to the device transcript (Tools/DeviceTranscript.h).
//
// Port: [CRISensor] ComPort in the INI if set, otherwise the present COM port
// whose USB hardware id carries VID_2799.

#pragma once

#include "OneDeviceSensor.h"
#include "SerialCom.h"

class CCRISensor : public COneDeviceSensor
{
public:
	DECLARE_SERIAL(CCRISensor);

	CCRISensor();
	virtual ~CCRISensor() override;

	virtual void Copy(CSensor* p) override;
	virtual void Serialize(CArchive& archive) override;

	virtual BOOL Init(BOOL bForSimultaneousMeasures) override;
	virtual BOOL Release() override;
	// The base's exact signature: CSensor::MeasureColor calls MeasureColorInternal(aRGBValue),
	// which binds to the two-parameter virtual through its default argument. A one-parameter
	// declaration only hid it, so the base's noDataColor came back for every reading.
	// 'override' makes that mistake a compile error.
	virtual CColor MeasureColorInternal(const ColorRGBDisplay& aRGBValue, int displaymode = 0) override;

	virtual LPCSTR GetStandardSubDir() override { return "Etalon_CRI"; }
	virtual bool isColorimeter() const override { return m_instrumentType != 2; }	// 2 = spectroradiometer

private:
	// Sends one command and waits up to timeoutMs for its OK:/ER: line. On OK, payload
	// is the text after the echoed command; on ER (or no answer), error describes it.
	bool Command(const char* cmd, DWORD timeoutMs, CString& payload, CString& error);
	bool PortAlive();
	void DrainInput();
	void ClosePort();

	CSerialCom	m_port;
	bool		m_open;
	CString		m_portName;
	int			m_instrumentType;	// RC InstrumentType: 0 photometer, 1 colorimeter, 2 spectroradiometer; -1 unknown
	int			m_lastCode;			// response code of the last answered command (manual 4.5); 0 when none
};
