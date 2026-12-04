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

// CAdmesySensor: Admesy colorimeters (PCM2X, Prometheus and the rest of the SCPI
// family), read as tristimulus XYZ.
//
// Clean-room implementation from Admesy's published SCPI command set (IEEE 488.2), as given
// in the "PCM2X Operating Manual" 1.0.1 (Admesy, 2025-10-27):
//   *IDN?          -> {manufacturer_name} {model_name}, e.g. "Admesy B.V. pcm2x" (section 8.1.1)
//   :MEASure:XYZ   -> X,Y,Z,Clip,Noise   (Clip 1 = saturated, Noise 1 = low light; 8.4.2)
// No vendor source is used.
//
// Transport, chosen at Init, so the owner never has to change drivers:
//   - RS-232 when [AdmesySensor] ComPort is set in the INI (same commands);
//   - WinUSB, when Admesy's own driver package owns the probe: that package binds
//     Windows' in-box WinUSB.sys under interface GUID {3160B53F-...}, so HCFR talks
//     USBTMC (USB-IF USBTMC 1.0) through Windows' WinUSB API, loading nothing of Admesy's;
//   - otherwise, only when [AdmesySensor] UseVisa=1, the installed VISA library
//     (visa32.dll, the IVI Foundation's VISA C API, VPP-4.3), loaded at run time: it
//     reaches a probe bound to NI-VISA's USB driver. Opt-in because NI's license
//     limits an NI-VISA copy received with another vendor's software to that software;
//     use from HCFR needs the owner's own NI-VISA license.
// The transcript records which driver owns the probe and which path was used.
// Every exchange is written to the device transcript (Tools/DeviceTranscript.h).

#pragma once

#include "OneDeviceSensor.h"
#include "SerialCom.h"

#include <string>

class CAdmesySensor : public COneDeviceSensor
{
public:
	DECLARE_SERIAL(CAdmesySensor);

	CAdmesySensor();
	virtual ~CAdmesySensor() override;

	virtual void Copy(CSensor* p) override;
	virtual void Serialize(CArchive& archive) override;

	virtual BOOL Init(BOOL bForSimultaneousMeasures) override;
	virtual BOOL Release() override;
	// The base's exact signature: CSensor::MeasureColor calls MeasureColorInternal(aRGBValue),
	// which binds to the two-parameter virtual through its default argument. A one-parameter
	// declaration only hid it, so the base's noDataColor came back for every reading.
	// 'override' makes that mistake a compile error.
	virtual CColor MeasureColorInternal(const ColorRGBDisplay& aRGBValue, int displaymode = 0) override;

	virtual LPCSTR GetStandardSubDir() override { return "Etalon_Admesy"; }

private:
	bool Query(const char* cmd, DWORD timeoutMs, CString& reply, CString& error);
	bool OpenWinUsb();
	bool UsbTmcQuery(const std::string& tx, DWORD timeoutMs, std::string& rx, CString& error);
	void UsbTmcAbortBulkIn(unsigned char tag);
	void UsbTmcDrainBulkIn();
	void UsbTmcClear();
	void Close();

	enum Transport { kNone, kSerial, kWinUsb, kVisa };
	Transport		m_transport;
	CSerialCom		m_port;
	unsigned long	m_visaRm, m_visaVi;		// VISA sessions (ViSession is 32-bit in the 32-bit library)
	HANDLE			m_usbFile;				// WinUSB: the device file and its interface handle
	void*			m_usbIf;
	unsigned char	m_epIn, m_epOut, m_tag;	// bulk pipes and the USBTMC bTag (1-255)
	unsigned short	m_inMaxPacket;			// Bulk-IN wMaxPacketSize: a shorter packet ends a transfer
	unsigned char	m_ifNum;				// USBTMC interface number (wIndex of the interface requests)
};
