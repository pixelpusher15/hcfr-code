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

#include "stdafx.h"
#include "ColorHCFR.h"
#include "CRISensor.h"
#include "../Tools/DeviceTranscript.h"
#include "../Tools/UsbDeviceInfo.h"

#include <string>

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

extern BOOL g_bTerminateThread;		// set when the user stops a continuous measure (datasetdoc.cpp)

namespace
{
	CString LS(UINT id) { CString s; s.LoadString(id); return s; }

	const char* const kDevice = "CRI";
	const char* const kTitle  = "Colorimetry Research";

	void Note(const CString& s) { DeviceTranscriptNote(kDevice, (LPCSTR)s); }
}

IMPLEMENT_SERIAL(CCRISensor, COneDeviceSensor, 1);

CCRISensor::CCRISensor() : m_open(false), m_instrumentType(-1), m_lastCode(0)
{
	SetName(_T("Colorimetry Research CR-100/250/300"));
	m_port.m_bQuiet = TRUE;		// failures are reported here, not by CSerialCom message boxes
}

CCRISensor::~CCRISensor()
{
	ClosePort();
}

void CCRISensor::Copy(CSensor* p)
{
	COneDeviceSensor::Copy(p);
	m_instrumentType = ((CCRISensor*)p)->m_instrumentType;
}

void CCRISensor::Serialize(CArchive& archive)
{
	COneDeviceSensor::Serialize(archive);
	if (archive.IsStoring())
	{
		int version = 1;
		archive << version;
	}
	else
	{
		int version;
		archive >> version;
		if (version > 1)
			AfxThrowArchiveException(CArchiveException::badSchema);
	}
}

void CCRISensor::ClosePort()
{
	if (m_open) { m_port.ClosePort(); m_open = false; }
}

// A read that fails at once (rather than after the 100 ms timeout) usually means the
// virtual COM port went away; ClearCommError then fails too.
bool CCRISensor::PortAlive()
{
	DWORD errs = 0; COMSTAT st;
	return m_open && ClearCommError(m_port.hComm, &errs, &st) != FALSE;
}

// Read and log whatever the meter still had to say before a new command goes out: a reply
// that arrived after its command timed out would otherwise be taken as the answer to the
// next one. Stops at the first silent read (~100 ms) or after 2 s.
void CCRISensor::DrainInput()
{
	std::string stale;
	DWORD start = GetTickCount();
	BYTE b;
	while (GetTickCount() - start < 2000 && m_port.ReadByte(b)) stale.push_back((char)b);
	PurgeComm(m_port.hComm, PURGE_RXCLEAR);
	if (!stale.empty())
	{
		DeviceTranscriptBytes(kDevice, "RX", stale);
		Note(_T("discarded the bytes above: they arrived before the next command was sent"));
	}
}

bool CCRISensor::Command(const char* cmd, DWORD timeoutMs, CString& payload, CString& error)
{
	payload.Empty(); error.Empty();
	m_lastCode = 0;
	if (!m_open) { error = _T("port not open"); return false; }

	DrainInput();
	std::string tx = std::string(cmd) + "\r\n";
	DeviceTranscriptBytes(kDevice, "TX", tx);
	for (size_t i = 0; i < tx.size(); ++i)
		if (!m_port.WriteByte((BYTE)tx[i]))
		{
			ClosePort();
			error.Format(_T("could not write to %s"), (LPCTSTR)m_portName);
			Note(error);
			return false;
		}

	// Read lines until one is the answer to THIS command. An interactive prompt ('>') and the
	// echo of the command are skipped: the echo setting is a toggle whose power-on state is
	// unknown (manual 4.1). Manual 2.2.1 gives the forms as OK:code:response and
	// ER:code:description:message; in its examples the third field of an OK is the full
	// command ("OK:0:RM XYZ:...") or only its key ("OK:0:Accessory:No errors"), and that of an
	// ER may be the key or a description ("ER:-500:Invalid command:Accessory1"). So an OK
	// counts when its third field is the command or the command's last word, and any ER
	// counts: DrainInput already removed whatever was left from an earlier command, and an
	// error answer must end the wait at once rather than run out the timeout.
	std::string rx, line;
	CString answer;
	const std::string full(cmd);
	const size_t sp = full.find_last_of(' ');
	const std::string key = (sp == std::string::npos) ? full : full.substr(sp + 1);
	DWORD start = GetTickCount();
	while (answer.IsEmpty() && GetTickCount() - start < timeoutMs)
	{
		if (g_bTerminateThread) { error = _T("stopped"); break; }
		BYTE b;
		if (!m_port.ReadByte(b))		// one read times out after ~100 ms
		{
			if (!PortAlive())
			{
				error.Format(_T("%s stopped responding (port lost)"), (LPCTSTR)m_portName);
				ClosePort();
				break;
			}
			Sleep(1);				// never spin, even on a read that fails at once
			continue;
		}
		rx.push_back((char)b);
		if (b != '\r' && b != '\n') { line.push_back((char)b); continue; }
		size_t s = line.find_first_not_of("> \t");
		if (s != std::string::npos && (line.compare(s, 3, "OK:") == 0 || line.compare(s, 3, "ER:") == 0))
		{
			size_t c = line.find(':', s + 3);		// end of the code field
			std::string third;
			if (c != std::string::npos)
			{
				size_t e = line.find(':', c + 1);
				third = line.substr(c + 1, (e == std::string::npos) ? std::string::npos : e - c - 1);
			}
			if (line.compare(s, 3, "ER:") == 0 || third == full || third == key)
				answer = line.substr(s).c_str();
			else
				Note(CString(_T("skipped an answer to another command: ")) + line.substr(s).c_str());
		}
		line.clear();
	}
	DeviceTranscriptBytes(kDevice, "RX", rx);
	if (answer.IsEmpty())
	{
		if (error.IsEmpty())
			error.Format(_T("no answer to \"%s\" within %lu ms"), (LPCTSTR)CString(cmd), (unsigned long)timeoutMs);
		Note(error);
		return false;
	}

	// OK:<code>:<echoed command>:<data>   or   ER:<code>:<description>:<message>
	CString field[4];
	int pos = 0;
	for (int f = 0; f < 3; ++f)
	{
		int c = answer.Find(_T(':'), pos);
		if (c < 0) { field[f] = answer.Mid(pos); pos = answer.GetLength(); break; }
		field[f] = answer.Mid(pos, c - pos); pos = c + 1;
	}
	field[3] = answer.Mid(pos);
	int code = _ttoi(field[1]);
	m_lastCode = code;
	if (field[0] == _T("OK") && code >= 0)
	{
		payload = field[3].IsEmpty() ? field[2] : field[3];
		payload.Trim();
		if (code > 0)		// positive codes are warnings (manual section 4.5)
			Note(CString(_T("warning ")) + field[1] + _T(" on \"") + CString(cmd) + _T("\": ") + payload);
		return true;
	}
	error.Format(_T("%s (code %d)"), (LPCTSTR)(field[2] + (field[3].IsEmpty() ? CString() : _T(": ") + field[3])), code);
	Note(CString(_T("error on \"")) + CString(cmd) + _T("\": ") + error);
	return false;
}

BOOL CCRISensor::Init(BOOL bForSimultaneousMeasures)
{
	if (m_open) return TRUE;

	CString hw;
	m_portName = GetConfig()->GetProfileString("CRISensor", "ComPort", "");
	if (m_portName.IsEmpty())
		m_portName = UsbFindComPort("VID_2799", &hw);
	Note(m_portName.IsEmpty() ? CString(_T("no COM port with USB VID_2799 found"))
	                          : _T("using ") + m_portName + (hw.IsEmpty() ? CString(_T(" (INI [CRISensor] ComPort)")) : _T(" (") + hw + _T(")")));
	if (m_portName.IsEmpty())
	{
		GetColorApp()->InMeasureMessageBox(LS(IDS_CRI_NOT_FOUND), kTitle, MB_ICONERROR | MB_OK);
		return FALSE;
	}

	// A USB virtual COM port ignores the line settings; 8N1 is set for completeness.
	if (!m_port.OpenPort(m_portName) || !m_port.ConfigurePort(115200, 8, FALSE, NOPARITY, ONESTOPBIT) ||
		!m_port.SetCommunicationTimeouts(0, 0, 100, 0, 1000))
	{
		DWORD e = GetLastError();
		CString note; note.Format(_T("could not open %s (Windows error %lu)"), (LPCTSTR)m_portName, (unsigned long)e);
		Note(note);
		CString msg; msg.Format(LS(IDS_CRI_OPEN_FAIL), (LPCTSTR)m_portName, (unsigned long)e);
		GetColorApp()->InMeasureMessageBox(msg, kTitle, MB_ICONERROR | MB_OK);
		return FALSE;
	}
	m_open = true;

	// Identify from the CONFIGURATION (RC, manual 4.3.2). RM Model / RM ID (4.3.1.1-2) report
	// what was "stored during the last capture" and are valid only after an M or MT (4.3.1),
	// so a meter that has not measured since power-on answers them with ER and was refused.
	// Each answer goes to the transcript; only a meter that answers at all is used.
	CString model, err, value;
	if (!Command("RC Model", 3000, model, err))		// 4.3.2.2, firmware 1.04 and later
	{
		ClosePort();
		CString msg; msg.Format(LS(IDS_CRI_NO_IDENTIFY), (LPCTSTR)m_portName, (LPCTSTR)err);
		GetColorApp()->InMeasureMessageBox(msg, kTitle, MB_ICONERROR | MB_OK);
		return FALSE;
	}
	Note(_T("model ") + model);
	if (Command("RC ID", 3000, value, err)) Note(_T("serial ") + value);		// 4.3.2.1, firmware 1.04+
	if (Command("RC InstrumentType", 3000, value, err))		// 4.3.2.3, firmware 1.17 and later
	{
		m_instrumentType = _ttoi(value);
		Note(_T("instrument type ") + value);
	}
	return TRUE;
}

BOOL CCRISensor::Release()
{
	ClosePort();
	return COneDeviceSensor::Release();
}

CColor CCRISensor::MeasureColorInternal(const ColorRGBDisplay& aRGBValue, int /*displaymode*/)
{
	// A failed read reports itself through the measure validity and the error string, which
	// the sweep turns into its Abort/Retry/Ignore box ("An error occurred:" + this text).
	// A box from here as well would stack a second modal box on every failed patch.
	SetMeasureValidity(TRUE);
	SetErrorString(CString());
	if (!m_open && !Init(FALSE))
	{
		SetMeasureValidity(FALSE);
		return noDataColor;
	}

	// M returns only when the capture is finished, so its timeout must cover the longest
	// exposure the meter may choose in the dark (manual 4.3.4.1).
	DWORD measureMs = (DWORD)GetConfig()->GetProfileInt("CRISensor", "MeasureTimeoutMs", 60000);
	CString payload, err;
	bool captured = Command("M", measureMs, payload, err);
	if (!captured && m_lastCode == -305)
	{
		// ER:-305 "Light intensity too low or unmeasurable" (manual 4.3.4.1, 4.5) is what a
		// black patch below the meter's floor returns. That is a reading of no light, not a
		// failure: record it as zero, so a near-black sweep does not stop on every dark patch.
		Note(_T("ER:-305 on M: light below the meter's floor, recorded as XYZ 0 0 0"));
		return CColor(0., 0., 0.);
	}
	// ER:-304 is "Light intensity too low FOR RANGE" (4.5): with a fixed range it can fire on a
	// mid-grey the meter could read in another range, so it is a real failure, not a zero.
	if (!captured && m_lastCode == -304)
		Note(_T("ER:-304 on M: too low for the meter's current range - the read fails, not a zero"));
	if (!captured || !Command("RM XYZ", 5000, payload, err))		// 4.3.1.27, 2-degree XYZ
	{
		CString msg; msg.Format(LS(IDS_CRI_NO_MEASUREMENT), (LPCTSTR)err);
		SetMeasureValidity(FALSE);
		SetErrorString(msg);
		return noDataColor;
	}
	double X = 0., Y = 0., Z = 0.;
	if (sscanf_s((LPCSTR)payload, "%lf,%lf,%lf", &X, &Y, &Z) != 3)
	{
		Note(_T("could not read XYZ from \"") + payload + _T("\""));
		CString msg; msg.Format(LS(IDS_CRI_NOT_XYZ), (LPCTSTR)payload);
		SetMeasureValidity(FALSE);
		SetErrorString(msg);
		return noDataColor;
	}
	CString s; s.Format(_T("XYZ %.6g %.6g %.6g"), X, Y, Z);
	Note(s);
	return CColor(X, Y, Z);
}
