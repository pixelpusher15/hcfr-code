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
#include "AdmesySensor.h"
#include "../Tools/DeviceTranscript.h"
#include "../Tools/UsbDeviceInfo.h"

#include <string>
#include <vector>
// mbctype.h (MFC's multibyte build) defines _MP, which usbspec.h uses as a struct name.
#pragma push_macro("_MP")
#undef _MP
#include <winusb.h>
#pragma pop_macro("_MP")
#pragma comment(lib, "winusb.lib")

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

extern BOOL g_bTerminateThread;		// set when the user stops a continuous measure (datasetdoc.cpp)

namespace
{
	CString LS(UINT id) { CString s; s.LoadString(id); return s; }

	const char* const kDevice = "Admesy";
	const char* const kTitle  = "Admesy";
	const char* const kUsbTag = "VID_23CF";

	void Note(const CString& s) { DeviceTranscriptNote(kDevice, (LPCSTR)s); }

	// The VISA C API (IVI Foundation VPP-4.3), resolved from visa32.dll at run time. In the
	// 32-bit library every session, object and attribute value is 32 bits wide.
	typedef long          ViStatus;
	typedef unsigned long ViUInt32;
	typedef ViUInt32      ViSession;
	const ViUInt32 VI_ATTR_TMO_VALUE   = 0x3FFF001AUL;
	const ViUInt32 VI_ATTR_TERMCHAR    = 0x3FFF0018UL;
	const ViUInt32 VI_ATTR_TERMCHAR_EN = 0x3FFF0038UL;

	typedef ViStatus (__stdcall *PFN_viOpenDefaultRM)(ViSession*);
	typedef ViStatus (__stdcall *PFN_viFindRsrc)(ViSession, const char*, ViUInt32*, ViUInt32*, char*);
	typedef ViStatus (__stdcall *PFN_viFindNext)(ViUInt32, char*);
	typedef ViStatus (__stdcall *PFN_viOpen)(ViSession, const char*, ViUInt32, ViUInt32, ViSession*);
	typedef ViStatus (__stdcall *PFN_viClose)(ViUInt32);
	typedef ViStatus (__stdcall *PFN_viWrite)(ViSession, const unsigned char*, ViUInt32, ViUInt32*);
	typedef ViStatus (__stdcall *PFN_viRead)(ViSession, unsigned char*, ViUInt32, ViUInt32*);
	typedef ViStatus (__stdcall *PFN_viSetAttribute)(ViUInt32, ViUInt32, ViUInt32);

	struct Visa
	{
		HMODULE dll = NULL;
		PFN_viOpenDefaultRM OpenDefaultRM = NULL;
		PFN_viFindRsrc      FindRsrc = NULL;
		PFN_viFindNext      FindNext = NULL;
		PFN_viOpen          Open = NULL;
		PFN_viClose         Close = NULL;
		PFN_viWrite         Write = NULL;
		PFN_viRead          Read = NULL;
		PFN_viSetAttribute  SetAttribute = NULL;

		bool Load()
		{
			if (dll) return true;
			UINT oldMode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
			// From the system directory only (SysWOW64 for this 32-bit process, where a VISA
			// installation puts its 32-bit visa32.dll): never a same-named DLL from the
			// current directory or the application folder.
			dll = LoadLibraryExA("visa32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			SetErrorMode(oldMode);
			if (!dll) return false;
			OpenDefaultRM = (PFN_viOpenDefaultRM)GetProcAddress(dll, "viOpenDefaultRM");
			FindRsrc      = (PFN_viFindRsrc)GetProcAddress(dll, "viFindRsrc");
			FindNext      = (PFN_viFindNext)GetProcAddress(dll, "viFindNext");
			Open          = (PFN_viOpen)GetProcAddress(dll, "viOpen");
			Close         = (PFN_viClose)GetProcAddress(dll, "viClose");
			Write         = (PFN_viWrite)GetProcAddress(dll, "viWrite");
			Read          = (PFN_viRead)GetProcAddress(dll, "viRead");
			SetAttribute  = (PFN_viSetAttribute)GetProcAddress(dll, "viSetAttribute");
			if (OpenDefaultRM && FindRsrc && FindNext && Open && Close && Write && Read && SetAttribute) return true;
			FreeLibrary(dll); dll = NULL;
			return false;
		}
	};
	Visa s_visa;

	// Admesy's driver package binds WinUSB.sys and registers this device interface class
	// (AdmesyDevices.inf, DeviceGUID).
	const GUID kAdmesyWinUsbInterface = { 0x3160b53f, 0x31ad, 0x456b, { 0xb7, 0xe0, 0x4a, 0xa4, 0xf0, 0xfe, 0x52, 0x98 } };

	// USBTMC 1.0 Bulk-OUT header (USB-IF USBTMC 1.0, Table 1): MsgID, bTag, ~bTag, 0,
	// TransferSize (32-bit little-endian), bmTransferAttributes, three reserved bytes.
	const BYTE  kDevDepMsgOut = 1, kRequestDevDepMsgIn = 2, kDevDepMsgIn = 2;
	const ULONG kMaxIn = 4096;
	std::vector<BYTE> TmcHeader(BYTE msgId, BYTE tag, ULONG size, BYTE attributes)
	{
		BYTE h[12] = { msgId, tag, (BYTE)~tag, 0,
		               (BYTE)(size & 0xFF), (BYTE)((size >> 8) & 0xFF), (BYTE)((size >> 16) & 0xFF), (BYTE)((size >> 24) & 0xFF),
		               attributes, 0, 0, 0 };
		return std::vector<BYTE>(h, h + 12);
	}

	std::vector<CString> SplitCsv(const CString& s)
	{
		std::vector<CString> f;
		int pos = 0;
		for (;;)
		{
			int c = s.Find(_T(','), pos);
			CString part = (c < 0) ? s.Mid(pos) : s.Mid(pos, c - pos);
			part.Trim();
			f.push_back(part);
			if (c < 0) break;
			pos = c + 1;
		}
		return f;
	}
}

IMPLEMENT_SERIAL(CAdmesySensor, COneDeviceSensor, 1);

CAdmesySensor::CAdmesySensor() : m_transport(kNone), m_visaRm(0), m_visaVi(0),
	m_usbFile(INVALID_HANDLE_VALUE), m_usbIf(NULL), m_epIn(0), m_epOut(0), m_tag(0), m_inMaxPacket(64), m_ifNum(0)
{
	SetName(_T("Admesy PCM2X / Prometheus"));
	m_port.m_bQuiet = TRUE;
}

CAdmesySensor::~CAdmesySensor()
{
	Close();
}

void CAdmesySensor::Copy(CSensor* p)
{
	COneDeviceSensor::Copy(p);
}

void CAdmesySensor::Serialize(CArchive& archive)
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

void CAdmesySensor::Close()
{
	if (m_transport == kSerial) m_port.ClosePort();
	if (m_visaVi) { s_visa.Close(m_visaVi); m_visaVi = 0; }
	if (m_visaRm) { s_visa.Close(m_visaRm); m_visaRm = 0; }
	if (m_usbIf) { WinUsb_Free((WINUSB_INTERFACE_HANDLE)m_usbIf); m_usbIf = NULL; }
	if (m_usbFile != INVALID_HANDLE_VALUE) { CloseHandle(m_usbFile); m_usbFile = INVALID_HANDLE_VALUE; }
	m_transport = kNone;
}

bool CAdmesySensor::OpenWinUsb()
{
	CString path = UsbFindInterfacePath(kAdmesyWinUsbInterface);
	if (path.IsEmpty())
	{
		Note(_T("WinUSB: no device with Admesy's interface GUID (Admesy's driver does not own a probe)"));
		return false;
	}
	// WinUSB requires an overlapped handle; the pipe calls below pass no OVERLAPPED and so
	// complete synchronously.
	m_usbFile = CreateFileA((LPCSTR)path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
		NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, NULL);
	if (m_usbFile == INVALID_HANDLE_VALUE)
	{
		CString s; s.Format(_T("WinUSB: could not open the probe (Windows error %lu; another program using it?)"), (unsigned long)GetLastError());
		Note(s);
		return false;
	}
	WINUSB_INTERFACE_HANDLE wi = NULL;
	if (!WinUsb_Initialize(m_usbFile, &wi))
	{
		CString s; s.Format(_T("WinUSB: WinUsb_Initialize failed (Windows error %lu)"), (unsigned long)GetLastError());
		Note(s);
		Close();
		return false;
	}
	m_usbIf = wi;
	USB_INTERFACE_DESCRIPTOR id;
	memset(&id, 0, sizeof(id));
	WinUsb_QueryInterfaceSettings(wi, 0, &id);
	m_ifNum = id.bInterfaceNumber;
	m_epIn = m_epOut = 0;
	for (UCHAR i = 0; i < id.bNumEndpoints; ++i)
	{
		WINUSB_PIPE_INFORMATION pi;
		if (!WinUsb_QueryPipe(wi, 0, i, &pi) || pi.PipeType != UsbdPipeTypeBulk) continue;
		if (USB_ENDPOINT_DIRECTION_IN(pi.PipeId)) { if (!m_epIn) { m_epIn = pi.PipeId; if (pi.MaximumPacketSize) m_inMaxPacket = pi.MaximumPacketSize; } }
		else if (!m_epOut) m_epOut = pi.PipeId;
	}
	CString s;
	s.Format(_T("WinUSB: %s  interface class 0x%02X/0x%02X (USBTMC is 0xFE/0x03)  bulk in 0x%02X out 0x%02X"),
		(LPCTSTR)path, id.bInterfaceClass, id.bInterfaceSubClass, m_epIn, m_epOut);
	Note(s);
	if (!m_epIn || !m_epOut)
	{
		Note(_T("WinUSB: no bulk pipe pair"));
		Close();
		return false;
	}
	m_transport = kWinUsb;
	return true;
}

// Read and log whatever is waiting on Bulk-IN until a short or empty packet ends it, or
// nothing arrives for 200 ms. Used after an abort, so a reply that arrives late cannot be
// read as the answer to the next request and leave every later reading one message behind.
void CAdmesySensor::UsbTmcDrainBulkIn()
{
	WINUSB_INTERFACE_HANDLE wi = (WINUSB_INTERFACE_HANDLE)m_usbIf;
	ULONG ms = 200;
	WinUsb_SetPipePolicy(wi, m_epIn, PIPE_TRANSFER_TIMEOUT, sizeof(ms), &ms);
	std::vector<BYTE> buf(12 + kMaxIn + 64);
	std::string stale;
	for (int i = 0; i < 64; ++i)
	{
		ULONG got = 0;
		if (!WinUsb_ReadPipe(wi, m_epIn, &buf[0], (ULONG)buf.size(), &got, NULL)) break;
		stale.append((const char*)&buf[0], got);
		if (got == 0 || (got % m_inMaxPacket) != 0) break;		// short packet: transfer complete
	}
	if (!stale.empty())
	{
		DeviceTranscriptBytes(kDevice, "RX", stale);
		Note(_T("USBTMC: discarded the Bulk-IN bytes above after the abort"));
	}
}

// Abort a Bulk-IN transfer that timed out, per USB-IF USBTMC 1.0 section 4.2.1.4
// (INITIATE_ABORT_BULK_IN) and 4.2.1.5 (CHECK_ABORT_BULK_IN_STATUS). Both are class
// requests to the Bulk-IN endpoint (bmRequestType 0xA2). INITIATE carries the bTag of the
// transfer and answers USBTMC_status + bTag; on STATUS_SUCCESS (0x01) the host reads Bulk-IN
// until a short packet, then asks CHECK until it stops answering STATUS_PENDING (0x02),
// reading Bulk-IN again whenever bmAbortBulkIn.D0 says data is still queued.
// STATUS_TRANSFER_NOT_IN_PROGRESS (0x81) means the transfer had already ended: whatever it
// sent is still drained. This changes no instrument setting.
void CAdmesySensor::UsbTmcAbortBulkIn(unsigned char tag)
{
	WINUSB_INTERFACE_HANDLE wi = (WINUSB_INTERFACE_HANDLE)m_usbIf;
	WinUsb_AbortPipe(wi, m_epIn);		// cancel the host side first
	WINUSB_SETUP_PACKET sp;
	sp.RequestType = 0xA2; sp.Request = 3 /*INITIATE_ABORT_BULK_IN*/; sp.Value = tag; sp.Index = m_epIn; sp.Length = 2;
	BYTE r[8] = { 0 };
	ULONG n = 0;
	BOOL ok = WinUsb_ControlTransfer(wi, sp, r, 2, &n, NULL);
	CString s;
	s.Format(_T("USBTMC: INITIATE_ABORT_BULK_IN tag %u -> %s status 0x%02X"), (unsigned)tag, ok ? _T("ok") : _T("failed"), (unsigned)r[0]);
	Note(s);
	UsbTmcDrainBulkIn();
	if (ok && n >= 1 && r[0] == 0x01)
	{
		for (int i = 0; i < 20; ++i)
		{
			sp.Request = 4 /*CHECK_ABORT_BULK_IN_STATUS*/; sp.Value = 0; sp.Length = 8;
			memset(r, 0, sizeof(r)); n = 0;
			if (!WinUsb_ControlTransfer(wi, sp, r, 8, &n, NULL) || n < 2) break;
			if (r[0] != 0x02) break;			// no longer pending
			if (r[1] & 0x01) UsbTmcDrainBulkIn();	// the device still holds data for the host
			else Sleep(50);
		}
		s.Format(_T("USBTMC: CHECK_ABORT_BULK_IN_STATUS -> status 0x%02X"), (unsigned)r[0]);
		Note(s);
	}
	// The abort ends the transfer the host gave up on, but not the work behind it: a
	// :MEASure:XYZ still integrating would finish after the abort and be handed to the next
	// request as its answer. A clear drops the device's input and output buffers.
	UsbTmcClear();
}

// USBTMC 1.0 section 4.2.1.6 INITIATE_CLEAR (bRequest 5) and 4.2.1.7 CHECK_CLEAR_STATUS
// (bRequest 6), both class requests to the interface (bmRequestType 0xA1). INITIATE_CLEAR
// answers USBTMC_status (STATUS_SUCCESS 0x01 when the clear started); CHECK_CLEAR_STATUS
// answers USBTMC_status and bmClear, STATUS_PENDING (0x02) while the device is still
// clearing, with bmClear.D0 = 1 when it wants the host to read Bulk-IN meanwhile. When the
// clear has completed, the host clears the Bulk-OUT halt (the note to 4.2.1.6), which
// WinUsb_ResetPipe sends as CLEAR_FEATURE(ENDPOINT_HALT). Bounded: at most 40 polls.
// This drops pending I/O; it changes no instrument setting.
void CAdmesySensor::UsbTmcClear()
{
	WINUSB_INTERFACE_HANDLE wi = (WINUSB_INTERFACE_HANDLE)m_usbIf;
	WINUSB_SETUP_PACKET sp;
	sp.RequestType = 0xA1; sp.Request = 5 /*INITIATE_CLEAR*/; sp.Value = 0; sp.Index = m_ifNum; sp.Length = 1;
	BYTE r[2] = { 0 };
	ULONG n = 0;
	BOOL ok = WinUsb_ControlTransfer(wi, sp, r, 1, &n, NULL);
	CString s;
	s.Format(_T("USBTMC: INITIATE_CLEAR -> %s status 0x%02X"), ok ? _T("ok") : _T("failed"), (unsigned)r[0]);
	Note(s);
	if (!(ok && n >= 1 && r[0] == 0x01)) return;
	for (int i = 0; i < 40; ++i)
	{
		sp.Request = 6 /*CHECK_CLEAR_STATUS*/; sp.Length = 2;
		r[0] = r[1] = 0; n = 0;
		if (!WinUsb_ControlTransfer(wi, sp, r, 2, &n, NULL) || n < 1) break;
		if (r[0] != 0x02) break;			// no longer pending
		if (n >= 2 && (r[1] & 0x01)) UsbTmcDrainBulkIn();
		else Sleep(50);
	}
	s.Format(_T("USBTMC: CHECK_CLEAR_STATUS -> status 0x%02X"), (unsigned)r[0]);
	Note(s);
	WinUsb_ResetPipe(wi, m_epOut);		// CLEAR_FEATURE(ENDPOINT_HALT) on Bulk-OUT, per 4.2.1.6
}

bool CAdmesySensor::UsbTmcQuery(const std::string& tx, DWORD timeoutMs, std::string& rx, CString& error)
{
	WINUSB_INTERFACE_HANDLE wi = (WINUSB_INTERFACE_HANDLE)m_usbIf;
	ULONG inMs = timeoutMs, outMs = 2000;
	WinUsb_SetPipePolicy(wi, m_epIn, PIPE_TRANSFER_TIMEOUT, sizeof(inMs), &inMs);
	WinUsb_SetPipePolicy(wi, m_epOut, PIPE_TRANSFER_TIMEOUT, sizeof(outMs), &outMs);

	// The command: DEV_DEP_MSG_OUT with EOM set, data padded to a 4-byte boundary (3.2.1.1).
	m_tag = (BYTE)(m_tag % 255 + 1);
	std::vector<BYTE> out = TmcHeader(kDevDepMsgOut, m_tag, (ULONG)tx.size(), 0x01);
	out.insert(out.end(), tx.begin(), tx.end());
	while (out.size() % 4) out.push_back(0);
	ULONG n = 0;
	if (!WinUsb_WritePipe(wi, m_epOut, &out[0], (ULONG)out.size(), &n, NULL) || n != out.size())
	{
		error.Format(_T("WinUSB write failed (Windows error %lu)"), (unsigned long)GetLastError());
		WinUsb_ResetPipe(wi, m_epOut);
		return false;
	}

	// The answer: REQUEST_DEV_DEP_MSG_IN, then a DEV_DEP_MSG_IN carrying up to TransferSize
	// bytes (3.2.1.2, 3.3.1). No TermChar - not every USBTMC device supports it - so a
	// message ends at EOM, asking again while EOM is clear.
	rx.clear();
	for (int part = 0; part < 16; ++part)
	{
		m_tag = (BYTE)(m_tag % 255 + 1);
		std::vector<BYTE> req = TmcHeader(kRequestDevDepMsgIn, m_tag, kMaxIn, 0x00);
		if (!WinUsb_WritePipe(wi, m_epOut, &req[0], (ULONG)req.size(), &n, NULL))
		{
			error.Format(_T("WinUSB request failed (Windows error %lu)"), (unsigned long)GetLastError());
			WinUsb_ResetPipe(wi, m_epOut);
			return false;
		}
		std::vector<BYTE> buf(12 + kMaxIn + 64);
		ULONG got = 0;
		if (!WinUsb_ReadPipe(wi, m_epIn, &buf[0], (ULONG)buf.size(), &got, NULL))
		{
			error.Format(_T("WinUSB read failed or timed out after %lu ms (Windows error %lu)"),
				(unsigned long)timeoutMs, (unsigned long)GetLastError());
			UsbTmcAbortBulkIn(m_tag);		// so a late reply cannot answer the next request
			return false;
		}
		if (got < 12 || buf[0] != kDevDepMsgIn || buf[1] != m_tag || buf[2] != (BYTE)~m_tag)
		{
			error.Format(_T("USBTMC: unexpected response header (%lu bytes)"), (unsigned long)got);
			// Out of step with the probe (a message that belongs to another request): drop
			// what is queued on both sides before failing, so the next read starts clean.
			UsbTmcDrainBulkIn();
			UsbTmcClear();
			return false;
		}
		ULONG size = buf[4] | (buf[5] << 8) | (buf[6] << 16) | ((ULONG)buf[7] << 24);
		bool eom = (buf[8] & 0x01) != 0;
		std::string data((const char*)&buf[12], got - 12);
		while (data.size() < size)		// a long message may need further reads
		{
			ULONG more = 0;
			if (!WinUsb_ReadPipe(wi, m_epIn, &buf[0], (ULONG)buf.size(), &more, NULL) || more == 0) break;
			data.append((const char*)&buf[0], more);
		}
		if (data.size() > size) data.resize(size);		// alignment padding
		rx += data;
		if (eom) return true;
	}
	error = _T("USBTMC: message did not end (no EOM after 16 parts)");
	return false;
}

bool CAdmesySensor::Query(const char* cmd, DWORD timeoutMs, CString& reply, CString& error)
{
	reply.Empty(); error.Empty();
	std::string tx = std::string(cmd) + "\n";		// SCPI messages end in newline
	DeviceTranscriptBytes(kDevice, "TX", tx);
	std::string rx;

	if (m_transport == kWinUsb)
	{
		bool ok = UsbTmcQuery(tx, timeoutMs, rx, error);
		DeviceTranscriptBytes(kDevice, "RX", rx);
		if (!ok) { Note(error); return false; }
	}
	else if (m_transport == kVisa)
	{
		s_visa.SetAttribute(m_visaVi, VI_ATTR_TMO_VALUE, timeoutMs);
		ViUInt32 n = 0;
		ViStatus st = s_visa.Write(m_visaVi, (const unsigned char*)tx.data(), (ViUInt32)tx.size(), &n);
		if (st < 0) { error.Format(_T("VISA write failed (status 0x%08lX)"), (unsigned long)st); Note(error); return false; }
		unsigned char buf[512];
		do
		{
			n = 0;
			st = s_visa.Read(m_visaVi, buf, sizeof(buf), &n);
			rx.append((const char*)buf, n);
		} while (st == 0x3FFF0006L /* VI_SUCCESS_MAX_CNT: more to come */ && rx.size() < 8192);
		DeviceTranscriptBytes(kDevice, "RX", rx);
		if (st < 0) { error.Format(_T("VISA read failed (status 0x%08lX)"), (unsigned long)st); Note(error); return false; }
	}
	else if (m_transport == kSerial)
	{
		PurgeComm(m_port.hComm, PURGE_RXCLEAR);
		for (size_t i = 0; i < tx.size(); ++i)
			if (!m_port.WriteByte((BYTE)tx[i])) { Close(); error = _T("serial write failed"); Note(error); return false; }
		DWORD start = GetTickCount();
		while (GetTickCount() - start < timeoutMs)
		{
			if (g_bTerminateThread) break;
			BYTE b;
			if (!m_port.ReadByte(b))		// one read times out after ~100 ms
			{
				// A read that fails at once usually means the port went away; ClearCommError
				// then fails too. Otherwise never spin.
				DWORD errs = 0; COMSTAT st;
				if (!ClearCommError(m_port.hComm, &errs, &st)) break;
				Sleep(1);
				continue;
			}
			rx.push_back((char)b);
			if (b == '\n') break;
		}
		DeviceTranscriptBytes(kDevice, "RX", rx);
		if (rx.empty() || rx[rx.size() - 1] != '\n')
		{
			error.Format(_T("no complete answer to \"%s\" within %lu ms"), (LPCTSTR)CString(cmd), (unsigned long)timeoutMs);
			Note(error);
			return false;
		}
	}
	else
	{
		error = _T("not connected");
		return false;
	}
	reply = CString(rx.c_str());
	reply.Trim();
	return true;
}

BOOL CAdmesySensor::Init(BOOL bForSimultaneousMeasures)
{
	if (m_transport != kNone) return TRUE;

	// Which Windows driver owns the probe is the first fact a field report needs.
	CString drivers = UsbDescribeDrivers(kUsbTag);
	drivers.Replace(_T("\r\n"), _T(" | "));		// one transcript line, whatever the device count
	Note(drivers.IsEmpty() ? CString(_T("no present USB device with VID_23CF")) : _T("USB: ") + drivers);

	CString com = GetConfig()->GetProfileString("AdmesySensor", "ComPort", "");
	if (!com.IsEmpty())
	{
		// The baud rate is the probe's configured RS-232 rate; Admesy probes support
		// several, so it is a setting rather than a guess.
		DWORD baud = (DWORD)GetConfig()->GetProfileInt("AdmesySensor", "Baud", 115200);
		if (m_port.OpenPort(com) && m_port.ConfigurePort(baud, 8, FALSE, NOPARITY, ONESTOPBIT) &&
			m_port.SetCommunicationTimeouts(0, 0, 100, 0, 1000))
		{
			m_transport = kSerial;
			CString s; s.Format(_T("RS-232 on %s at %lu 8N1 (INI [AdmesySensor])"), (LPCTSTR)com, (unsigned long)baud);
			Note(s);
		}
		else
			Note(_T("could not open ") + com);
	}
	else if (OpenWinUsb())
		;		// Admesy's own driver (WinUSB) owns the probe
	else if (!GetConfig()->GetProfileInt("AdmesySensor", "UseVisa", 0))
	{
		// Opt-in: NI's license limits an NI-VISA copy received with Admesy's software to that
		// software, so another program needs the owner's own NI-VISA license.
		Note(_T("NI-VISA path off ([AdmesySensor] UseVisa=1 turns it on)"));
	}
	else if (s_visa.Load())
	{
		Note(_T("visa32.dll loaded"));
		ViSession rm = 0;
		if (s_visa.OpenDefaultRM(&rm) >= 0)
		{
			m_visaRm = rm;
			char desc[256] = { 0 };
			ViUInt32 list = 0, count = 0;
			CString found;
			if (s_visa.FindRsrc(rm, "USB?*INSTR", &list, &count, desc) >= 0)
			{
				for (ViUInt32 i = 0; i < count; ++i)
				{
					CString d(desc), u(desc); u.MakeUpper();
					Note(_T("VISA resource ") + d);
					if (found.IsEmpty() && u.Find(_T("0X23CF")) >= 0) found = d;
					if (i + 1 < count && s_visa.FindNext(list, desc) < 0) break;
				}
				s_visa.Close(list);
			}
			ViSession vi = 0;
			if (!found.IsEmpty() && s_visa.Open(rm, (LPCSTR)found, 0, 2000, &vi) >= 0)
			{
				m_visaVi = vi;
				s_visa.SetAttribute(vi, VI_ATTR_TERMCHAR, '\n');
				s_visa.SetAttribute(vi, VI_ATTR_TERMCHAR_EN, 1);
				m_transport = kVisa;
				Note(_T("VISA session on ") + found);
			}
		}
		if (m_transport == kNone) Close();
	}
	else
		Note(_T("visa32.dll not present"));

	if (m_transport == kNone)
	{
		GetColorApp()->InMeasureMessageBox(LS(IDS_ADMESY_NOT_REACHED), kTitle, MB_ICONERROR | MB_OK);
		return FALSE;
	}

	CString idn, err;
	if (!Query("*IDN?", 3000, idn, err))		// manual 8.1.1
	{
		Close();
		CString msg; msg.Format(LS(IDS_ADMESY_NO_IDENTIFY), (LPCTSTR)err);
		GetColorApp()->InMeasureMessageBox(msg, kTitle, MB_ICONERROR | MB_OK);
		return FALSE;
	}
	Note(_T("identity ") + idn);
	return TRUE;
}

BOOL CAdmesySensor::Release()
{
	Close();
	return COneDeviceSensor::Release();
}

CColor CAdmesySensor::MeasureColorInternal(const ColorRGBDisplay& aRGBValue, int /*displaymode*/)
{
	// A failed read reports itself through the measure validity and the error string, which
	// the sweep turns into its Abort/Retry/Ignore box ("An error occurred:" + this text).
	// A box from here as well would stack a second modal box on every failed patch.
	SetMeasureValidity(TRUE);
	SetErrorString(CString());
	if (m_transport == kNone && !Init(FALSE))
	{
		SetMeasureValidity(FALSE);
		return noDataColor;
	}

	DWORD measureMs = (DWORD)GetConfig()->GetProfileInt("AdmesySensor", "MeasureTimeoutMs", 30000);
	CString reply, err;
	if (!Query(":MEASure:XYZ", measureMs, reply, err))		// manual 8.4.2
	{
		CString msg; msg.Format(LS(IDS_ADMESY_NO_MEASUREMENT), (LPCTSTR)err);
		SetMeasureValidity(FALSE);
		SetErrorString(msg);
		return noDataColor;
	}
	std::vector<CString> f = SplitCsv(reply);
	double X = 0., Y = 0., Z = 0.;
	if (f.size() < 5 || sscanf_s((LPCSTR)f[0], "%lf", &X) != 1 || sscanf_s((LPCSTR)f[1], "%lf", &Y) != 1 ||
		sscanf_s((LPCSTR)f[2], "%lf", &Z) != 1)
	{
		Note(_T("could not read X,Y,Z,Clip,Noise from \"") + reply + _T("\""));
		CString msg; msg.Format(LS(IDS_ADMESY_NOT_MEASUREMENT), (LPCTSTR)reply);
		SetMeasureValidity(FALSE);
		SetErrorString(msg);
		return noDataColor;
	}
	// Clip = saturated: the reading is wrong and is discarded. Noise = low light: a warning
	// only, since dark patches legitimately raise it. A garbled flag counts as raised.
	double clipV = 1., noiseV = 1.;
	bool clip  = sscanf_s((LPCSTR)f[3], "%lf", &clipV) != 1 || clipV != 0.;
	bool noise = sscanf_s((LPCSTR)f[4], "%lf", &noiseV) != 1 || noiseV != 0.;
	CString s; s.Format(_T("XYZ %.6g %.6g %.6g  clip=%d noise=%d"), X, Y, Z, clip ? 1 : 0, noise ? 1 : 0);
	Note(s);
	if (clip)
	{
		SetMeasureValidity(FALSE);
		SetErrorString(LS(IDS_ADMESY_CLIP));
		return noDataColor;
	}
	return CColor(X, Y, Z);
}
