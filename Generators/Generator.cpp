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

// Generator.cpp: implementation of the CGenerator class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "ColorHCFR.h"
#include "GDIGenerator.h"
#include "Color.h"
#include "madTPG.h"
#include "Generator.h"
#include "ArchiveExtension.h"
#include "PGenProtocol.h"

#ifdef _DEBUG
#undef THIS_FILE
static char THIS_FILE[]=__FILE__;
#define new DEBUG_NEW
#endif

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

IMPLEMENT_SERIAL(CGenerator, CObject, 1) ;
dispwin *dw;
typedef int (__stdcall *RB8PG_send)(SOCKET sock,const char *message);
typedef int (__stdcall *RB8PG_close)(SOCKET sock);
typedef SOCKET (__stdcall *RB8PG_connect)(const char *server_addr);
typedef char * (__stdcall *RB8PG_discovery)();

CGenerator::CGenerator()
{
	m_isModified=FALSE;
	m_doScreenBlanking=GetConfig()->GetProfileInt("Generator","Blanking",0);
	m_rectSizePercent=GetConfig()->GetProfileInt("GDIGenerator","SizePercent",10);
	m_ccastIp = 0;
	sock = NULL;
	m_initShowedError = FALSE;
	rPi_xWidth = 1980;
	rPi_yHeight = 1080;
	rPi_memSize  = 0;
	AddPropertyPage(&m_GeneratorPropertiePage);

	CString str;
	str.LoadString(IDS_GENERATOR_PROPERTIES_TITLE);
	m_propertySheet.SetTitle(str);

	SetName("Not defined");  // Needs to be set for real generators
	m_blankingWindow.m_bDisableCursorHiding = TRUE;
	m_blankingWindow.m_bBlankScreen = TRUE;
	ccwin = dw;
}

CGenerator::~CGenerator()
{

}
void CGenerator::Copy(CGenerator * p)
{
	m_doScreenBlanking = p->m_doScreenBlanking;
	m_name = p->m_name;
	m_b16_235 = p->m_b16_235;
	m_busePic = p->m_busePic;
	m_bdispTrip = p->m_bdispTrip;
	m_bLinear = p->m_bLinear;
	m_brPi_user = p->m_brPi_user;
}

void CGenerator::Serialize(CArchive& archive)
{
	CObject::Serialize(archive) ;
	if (archive.IsStoring())
	{
		int version=7;
		archive << version;
		archive << m_doScreenBlanking;
		archive << m_b16_235;
		archive << m_busePic;
		archive << m_bdispTrip;
		archive << m_bLinear;
		archive << m_brPi_user;

		// Forward-compatible extension trailer (ArchiveExtension.h); empty here.
		CExtensionWriter ext;
		ext.Write(archive);
	}
	else
	{
		int version;
		archive >> version;
		if ( version > 7 )
			throw new CNewerSchemaException ( "CGenerator", version );
		archive >> m_doScreenBlanking;
		if ( version > 1 )
			archive >> m_b16_235;
		if ( version > 2 )
			archive >> m_busePic;
		if ( version > 3 )
			archive >> m_bdispTrip;
		if ( version > 4 )
			archive >> m_bLinear;
		if ( version > 5 )
			archive >>	m_brPi_user;

		if ( version >= 7 )
		{
			// Skip any field a newer build added to this block.
			CExtensionReader ext(archive);
			BYTE  tag;
			DWORD cb;

			while ( ext.Next(tag, cb) )
				ext.Skip();
			ext.Close();
		}
	}
}

void CGenerator::SetPropertiesSheetValues()
{
	m_GeneratorPropertiePage.m_doScreenBlanking=m_doScreenBlanking;
}

void CGenerator::GetPropertiesSheetValues()
{
	if( m_doScreenBlanking != m_GeneratorPropertiePage.m_doScreenBlanking )
	{
		m_doScreenBlanking=m_GeneratorPropertiePage.m_doScreenBlanking;
		GetConfig()->WriteProfileInt("Generator","Blanking",m_doScreenBlanking);
		SetModifiedFlag(TRUE);
	}
}

void CGenerator::AddPropertyPage(CPropertyPageWithHelp *apPage)
{
	m_propertySheet.AddPage(apPage);
}


BOOL CGenerator::Configure()
{
	SetPropertiesSheetValues();
	m_propertySheet.SetActivePage(1);
	int result=m_propertySheet.DoModal();
	if(result == IDOK)
		GetPropertiesSheetValues();

	return result==IDOK;
}

static CString PgenParseVal(const char* resp, const char* name)
{
	if (!resp) return CString();
	int len = 0;
	while (resp[len] != 0 && (unsigned char)resp[len] >= 0x20) len++;
	CString r(resp, len);
	r.TrimLeft(); r.TrimRight();
	CString key(name); key += ":";
	int idx = r.Find(key);
	if (idx >= 0) { CString v = r.Mid(idx + key.GetLength()); v.TrimLeft(); v.TrimRight(); return v; }
	if (r.Left(3) == "OK:") { CString v = r.Mid(3); v.TrimLeft(); v.TrimRight(); return v; }
	int c = r.ReverseFind(':');
	if (c >= 0) { CString v = r.Mid(c + 1); v.TrimLeft(); v.TrimRight(); return v; }
	return r;
}

static char* PgSafeDisc(RB8PG_discovery f) { __try { return f(); } __except(EXCEPTION_EXECUTE_HANDLER) { return NULL; } }
static SOCKET PgSafeConn(RB8PG_connect f, char* ip) { __try { return f(ip); } __except(EXCEPTION_EXECUTE_HANDLER) { return (SOCKET)0; } }
static char* PgSafeGet(RB8PG_get f, SOCKET s, LPCSTR c) { __try { return f(s, c); } __except(EXCEPTION_EXECUTE_HANDLER) { return NULL; } }
static void PgSafeClose(RB8PG_close f, SOCKET s) { __try { f(s); } __except(EXCEPTION_EXECUTE_HANDLER) {} }
static CStringA PgSend(SOCKET s, LPCSTR cmd)
{
	CStringA out;
	if (!s) return out;
	CStringA frame(cmd);
	char term[2]; term[0] = 2; term[1] = 13;
	frame += CStringA(term, 2);
	if (send(s, (LPCSTR)frame, frame.GetLength(), 0) == SOCKET_ERROR) return out;
	DWORD tmo = 1000;
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tmo, sizeof(tmo));
	char buf[4096];
	for (int it = 0; it < 512 && out.Find((char)2) < 0; it++)
	{
		int n = recv(s, buf, sizeof(buf), 0);
		if (n <= 0) break;
		out += CStringA(buf, n);
	}
	int t = out.Find((char)2); if (t >= 0) out = out.Left(t);
	return out;
}

static HINSTANCE g_pgenLib = NULL;
static HINSTANCE PgenLib() { if (!g_pgenLib) g_pgenLib = LoadLibrary("RB8PGenerator.dll"); return g_pgenLib; }

static char g_pgenIp[64] = {0};
static char g_pgenFixedIp[16] = {0};
// The address the PGenerator is reached at: the one set or being tried in the PGenerator settings
// dialog (PGenTargetAddress), as it is and without discovery; else the discovered one, kept for
// the session.
static char* PgDiscoverIP(RB8PG_discovery disc)
{
	CString fixed = CGenerator::PGenTargetAddress();
	if (!fixed.IsEmpty()) { strncpy_s(g_pgenFixedIp, sizeof(g_pgenFixedIp), (LPCSTR)fixed, _TRUNCATE); return g_pgenFixedIp; }
	if (g_pgenIp[0]) return g_pgenIp;
	char* ip = NULL;
	for (int i = 0; i < 3; i++) { ip = PgSafeDisc(disc); if (ip && strlen(ip) > 5) break; Sleep(150); }
	if (ip && strlen(ip) > 5) { strncpy(g_pgenIp, ip, 63); g_pgenIp[63] = 0; return g_pgenIp; }
	return NULL;
}

static SOCKET g_pgenSock = (SOCKET)0;
static char g_pgenSockIp[64] = {0};   // the address g_pgenSock was opened to
static BOOL PgPortOpen(const char* ip, DWORD timeoutMs);
// How long an address that was set or typed (not discovered) is probed on port 85 before the
// vendor DLL's connect, which blocks about 20 s on an address nothing answers at. 3 s, as the
// Murideo's timed connect (GDIGenerator.cpp, MuriTcpSendRaw).
static const DWORD kPgAddrProbeMs = 3000;
static void PgDropConn(RB8PG_close clsf) { if (g_pgenSock) { PgSafeClose(clsf, g_pgenSock); g_pgenSock = (SOCKET)0; } g_pgenSockIp[0] = 0; }
// A kept connection to another address than the one asked for (the address setting changed)
// is closed first, so the next command goes to the address now in force.
static SOCKET PgGetConn(RB8PG_connect conn, RB8PG_close clsf, char* ip)
{
	if (g_pgenSock && strcmp(g_pgenSockIp, ip) != 0) PgDropConn(clsf);
	if (!g_pgenSock)
	{
		// A set or typed address: no answer on port 85 within kPgAddrProbeMs is no answer, and
		// the vendor connect is not tried. A discovered address connects as it always has.
		if (!CGenerator::PGenTargetAddress().IsEmpty() && !PgPortOpen(ip, kPgAddrProbeMs)) return (SOCKET)0;
		g_pgenSock = PgSafeConn(conn, ip);
		if (g_pgenSock) strncpy_s(g_pgenSockIp, sizeof(g_pgenSockIp), ip, _TRUNCATE);
	}
	return g_pgenSock;
}
// Dolby Vision state of the generator. Under DV the renderer treats code 0 as below black
// and shows a full red field for it (PGenerator 1.6, measured 2026-11-05), so every "black"
// HCFR itself sends to the PGenerator is formatted with PGenBlackCode(bits): legal black in
// DV (16 at 8 bit, 64 at 10 bit) whatever HCFR's pattern range, 0 otherwise.
static BOOL g_pgenDovi = FALSE;
BOOL CGenerator::PGenDolbyVision() { return g_pgenDovi; }
// DV is engaged only with BOTH flags set: IS_STD_DOVI alone, which the previous HCFR build
// sent, leaves the generator in SDR (measured 2026-11-05). Exact command match.
static void PgNoteDoviFromCmds(const CStringArray& cmds)
{
	int stdDv = -1, llDv = -1;
	for (int i = 0; i < cmds.GetSize(); i++)
	{
		if (cmds[i] == _T("CMD:SET_PGENERATOR_CONF_IS_STD_DOVI:1")) stdDv = 1;
		else if (cmds[i] == _T("CMD:SET_PGENERATOR_CONF_IS_STD_DOVI:0")) stdDv = 0;
		else if (cmds[i] == _T("CMD:SET_PGENERATOR_CONF_IS_LL_DOVI:1")) llDv = 1;
		else if (cmds[i] == _T("CMD:SET_PGENERATOR_CONF_IS_LL_DOVI:0")) llDv = 0;
	}
	if (stdDv != -1 && llDv != -1) g_pgenDovi = (stdDv == 1 && llDv == 1);
	else if (stdDv == 0 || llDv == 0) g_pgenDovi = FALSE;
}
// Parsed with PgenParseVal like every other conf read, so any reply framing it accepts is
// read the same way here. PgSend leaves a 1 s receive timeout on the socket; a caller that
// goes on to the vendor DLL's blocking reads restores its own timeout afterwards.
static void PgReadDoviState(SOCKET s)
{
	CString a = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_STD_DOVI"), "GET_PGENERATOR_CONF_IS_STD_DOVI");
	CString b = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_LL_DOVI"), "GET_PGENERATOR_CONF_IS_LL_DOVI");
	// The stated signal mode decides where the generator reports one (Rampecho: its flags name
	// the transport and are never both set); the flags decide elsewhere (PGenerator 1.6).
	CString m = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_SIGNAL_MODE"), "GET_PGENERATOR_CONF_SIGNAL_MODE");
	// A lost reply must not turn a known DV state off (black would go out as 0 = red field).
	g_pgenDovi = PGenProtocol::DoviStateFromStatus((LPCTSTR)m, (LPCTSTR)a, (LPCTSTR)b, !!g_pgenDovi) ? TRUE : FALSE;
}
// The device reports its own RGB range as Limited, decided as the status readout decides it
// (PGenProtocol::ReportedRgbRange); GET_OUTPUT_RANGE is asked only when the quant range gives
// no answer. No reply, or an error reply, is no range: FALSE. So is Limited on a YCbCr output
// (PGenProtocol::ReportsLimitedRgb), where it is the format's own range; the color format is
// asked only of a device that reports Limited.
static BOOL PgReadsLimitedRange(SOCKET s)
{
	CString q = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_RGB_QUANT_RANGE"), "GET_PGENERATOR_CONF_RGB_QUANT_RANGE");
	PGenProtocol::RgbRange r = PGenProtocol::ReportedRgbRange((LPCTSTR)q, "");
	if (r == PGenProtocol::RGB_RANGE_UNKNOWN)
	{
		CString o = PgenParseVal(PgSend(s, "CMD:GET_OUTPUT_RANGE"), "GET_OUTPUT_RANGE");
		r = PGenProtocol::ReportedRgbRange((LPCTSTR)q, (LPCTSTR)o);
	}
	if (r != PGenProtocol::RGB_RANGE_LIMITED) return FALSE;
	CString f = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_COLOR_FORMAT"), "GET_PGENERATOR_CONF_COLOR_FORMAT");
	return PGenProtocol::ReportsLimitedRgb(r, (LPCTSTR)f) ? TRUE : FALSE;
}
int CGenerator::PGenBlackCode(int bits) { return PGenProtocol::LegalBlackCode(!!g_pgenDovi, bits); }
// The black left on screen at the end of a run and on disconnect: a full-field patch at the
// resolution Init read from the generator (PGenProtocol::FullFieldBlackCommand has the why).
static CString PgClosingBlackCmd()
{
	char cmd[96];
	PGenProtocol::FullFieldBlackCommand(cmd, sizeof(cmd), !!g_pgenDovi,
		GetConfig()->GetProfileInt("GDIGenerator", "rPiWidth", 1920),
		GetConfig()->GetProfileInt("GDIGenerator", "rPiHeight", 1080));
	return CString(cmd);
}

// Sleep while letting paint and sent messages through. Input is NOT dispatched: a click on
// Apply or Reboot during the wait would re-enter the dialog and send a second restart to a
// generator that is still restarting, the hang this wait exists to prevent.
static void PgPumpSleep(DWORD ms)
{
	DWORD t0 = GetTickCount();
	do
	{
		MSG m;
		for (int n = 0; n < 50 && PeekMessage(&m, NULL, 0, 0, PM_REMOVE | PM_QS_PAINT | PM_QS_SENDMESSAGE); n++) { TranslateMessage(&m); DispatchMessage(&m); }
		Sleep(100);
	} while (GetTickCount() - t0 < ms);
}

// This firmware answers GET_PGENERATOR_IS_EXECUTED. Set only by a reply that shows it
// (a PID or "Not executed"), never cleared: an empty reply is a timeout, not an answer.
static BOOL g_pgenReportsPid = FALSE;
static BOOL PgReplyHasPid(const CStringA& r) { return r.Find("Pid") >= 0; }
static BOOL PgReplyNotExec(const CStringA& r) { return r.Find("Not executed") >= 0; }
static PGenProtocol::ExecReply PgProbeExec(SOCKET s, CStringA& reply)
{
	reply = PgSend(s, "CMD:GET_PGENERATOR_IS_EXECUTED");
	PGenProtocol::ExecReply c = PGenProtocol::ClassifyExec(reply);
	if (PGenProtocol::ConfirmsPidReporting(c)) g_pgenReportsPid = TRUE;
	return c;
}
static const int kPgPreProbes = 4;              // empty probes before Apply decides without an answer
static const DWORD kPgUnverifiedWaitMs = 10000; // firmware never seen answering: how long to poll

// Waits for GET_PGENERATOR_IS_EXECUTED to report a renderer PID other than oldPid (the one
// read before the restart, so a reply from the not-yet-killed renderer does not pass). An
// empty or unexpected reply means the daemon is busy or a frame arrived late: "not yet",
// never success (PGenProtocol::PostRestartStep). Firmware not known to answer the query is
// polled for kPgUnverifiedWaitMs and then assumed up, the behavior before this wait existed.
// After RESTARTPGENERATOR the renderer is normally back within 5 s. *pidOut, when given,
// receives the PID reply that ended the wait.
static BOOL PgWaitRenderer(SOCKET s, DWORD waitMs, const CStringA& oldPid, CStringA* pidOut)
{
	DWORD t0 = GetTickCount();
	for (;;)
	{
		CStringA r;
		PGenProtocol::ExecReply c = PgProbeExec(s, r);
		DWORD lim = g_pgenReportsPid ? waitMs : min(waitMs, kPgUnverifiedWaitMs);
		PGenProtocol::PostRestart st = PGenProtocol::PostRestartStep(c, r != oldPid, GetTickCount() - t0 > lim, !!g_pgenReportsPid);
		if (st == PGenProtocol::POST_UP) { if (pidOut) *pidOut = r; return TRUE; }
		if (st == PGenProtocol::POST_UP_UNVERIFIED) return TRUE;
		if (st == PGenProtocol::POST_DOWN) return FALSE;
		PgPumpSleep(1000);
	}
}

// Non-blocking probe of port 85 with a short timeout: the vendor DLL's connect blocks for
// about 20 s per attempt against a host that is still booting.
// The vendor DLL starts Winsock in RB8PG_connect and stops it in RB8PG_close, so with no
// other connection open the process has no Winsock reference: take one here.
static BOOL PgPortOpen(const char* ip, DWORD timeoutMs)
{
	int o[4];
	if (sscanf_s(ip, "%d.%d.%d.%d", &o[0], &o[1], &o[2], &o[3]) != 4) return FALSE;
	for (int i = 0; i < 4; i++) if (o[i] < 0 || o[i] > 255) return FALSE;
	WSADATA wsd;
	if (WSAStartup(MAKEWORD(2, 2), &wsd) != 0) return FALSE;
	BOOL ok = FALSE;
	SOCKET t = socket(AF_INET, SOCK_STREAM, 0);
	if (t != INVALID_SOCKET)
	{
		sockaddr_in a; memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET; a.sin_port = htons(85);
		a.sin_addr.S_un.S_un_b.s_b1 = (unsigned char)o[0]; a.sin_addr.S_un.S_un_b.s_b2 = (unsigned char)o[1];
		a.sin_addr.S_un.S_un_b.s_b3 = (unsigned char)o[2]; a.sin_addr.S_un.S_un_b.s_b4 = (unsigned char)o[3];
		u_long nb = 1;
		if (ioctlsocket(t, FIONBIO, &nb) == 0)
		{
			connect(t, (sockaddr*)&a, sizeof(a));
			fd_set w; FD_ZERO(&w); FD_SET(t, &w);
			fd_set e; FD_ZERO(&e); FD_SET(t, &e);
			timeval tv; tv.tv_sec = timeoutMs / 1000; tv.tv_usec = (timeoutMs % 1000) * 1000;
			// a refused connection shows up in the except set on Windows: that is "not open"
			ok = (select(0, NULL, &w, &e, &tv) == 1 && FD_ISSET(t, &w));
		}
		closesocket(t);
	}
	WSACleanup();
	return ok;
}

static SOCKET PgLiveConn(RB8PG_connect conn, RB8PG_close clsf, RB8PG_get getf, char* ip)
{
	for (int attempt = 0; attempt < 2; attempt++)
	{
		SOCKET s = PgGetConn(conn, clsf, ip);
		if (!s) return (SOCKET)0;
		CStringA v = PgSend(s, "CMD:GET_PGENERATOR_VERSION");
		if (v.Find("OK") >= 0) return s;
		PgDropConn(clsf);
	}
	return (SOCKET)0;
}

BOOL CGenerator::QueryPGeneratorInfo(CStringArray& vals, CString& err)
{
	err = _T("");
	vals.RemoveAll();
	for (int i = 0; i < 9; i++) vals.Add(_T("-"));
	vals.Add(_T(""));	// [9] the DoVi mode row's value; empty = no such row (not in Dolby Vision)
	vals.Add(_T(""));	// [10] "1" while the device reports its own range as Limited, else empty

	HINSTANCE hLib = PgenLib();
	if (!hLib) { err.LoadString(IDS_PGEN_ST_NODLL); return FALSE; }
	RB8PG_discovery disc = (RB8PG_discovery)GetProcAddress(hLib, "RB8PG_discovery@0");
	RB8PG_connect   conn = (RB8PG_connect)GetProcAddress(hLib, "RB8PG_connect@4");
	RB8PG_get       getf = (RB8PG_get)GetProcAddress(hLib, "RB8PG_get@8");
	RB8PG_close     clsf = (RB8PG_close)GetProcAddress(hLib, "RB8PG_close@4");
	if (!disc || !conn || !getf || !clsf) { err.LoadString(IDS_PGEN_ST_NOENTRY); return FALSE; }

	char* ip = PgDiscoverIP(disc);
	if (!ip || strlen(ip) <= 5) { err.LoadString(IDS_PGEN_ST_NOTFOUND); return FALSE; }
	CString ipStr(ip);

	SOCKET s = PgLiveConn(conn, clsf, getf, ip);
	if (!s) { g_pgenIp[0] = 0; err = PGenNoAnswerText(); return FALSE; }

	CString ver   = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_VERSION"), "GET_PGENERATOR_VERSION");
	CString mode  = PgenParseVal(PgSend(s, "CMD:GET_MODE"), "GET_MODE");
	CString res   = PgenParseVal(PgSend(s, "CMD:GET_RESOLUTION"), "GET_RESOLUTION");
	CString fmt   = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_COLOR_FORMAT"), "GET_PGENERATOR_CONF_COLOR_FORMAT");
	CString bpc   = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_MAX_BPC"), "GET_PGENERATOR_CONF_MAX_BPC");
	CString outr  = PgenParseVal(PgSend(s, "CMD:GET_OUTPUT_RANGE"), "GET_OUTPUT_RANGE");
	CString quant = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_RGB_QUANT_RANGE"), "GET_PGENERATOR_CONF_RGB_QUANT_RANGE");
	CString colm  = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_COLORIMETRY"), "GET_PGENERATOR_CONF_COLORIMETRY");
	CString isHdr = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_HDR"), "GET_PGENERATOR_CONF_IS_HDR");
	CString isLLDov = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_LL_DOVI"), "GET_PGENERATOR_CONF_IS_LL_DOVI");
	CString isStdDov = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_STD_DOVI"), "GET_PGENERATOR_CONF_IS_STD_DOVI");
	CString host  = PgenParseVal(PgSend(s, "CMD:GET_HOSTNAME"), "GET_HOSTNAME");
	// A query the device does not implement comes back as an error, which is no value
	// (PGenProtocol::IsErrorValue): the row then reads as missing, not as "ERR".
	{
		CString* answers[] = { &ver, &mode, &res, &fmt, &bpc, &outr, &quant, &colm, &isHdr, &isLLDov, &isStdDov, &host };
		for (int i = 0; i < sizeof(answers) / sizeof(answers[0]); i++)
			if (PGenProtocol::IsErrorValue((LPCTSTR)*answers[i])) answers[i]->Empty();
	}

	

	CString status = _T("SDR");
	CString doviRow;	// the readout's DoVi mode row; stays empty outside Dolby Vision
	CString sigMode = PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_SIGNAL_MODE"), "GET_PGENERATOR_CONF_SIGNAL_MODE");
	// The stated signal mode where there is one, else both flags (STD alone is SDR on the
	// wire of a PGenerator 1.6) - PGenProtocol::DoviStateFromStatus.
	if (PGenProtocol::DoviStateFromStatus((LPCTSTR)sigMode, (LPCTSTR)isStdDov, (LPCTSTR)isLLDov, false))
	{
		// The row names the transport where the device reports one (PGenProtocol::DoviStatusText).
		status = PGenProtocol::DoviStatusText((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_DV_TRANSPORT"), "GET_PGENERATOR_CONF_DV_TRANSPORT"));
		// Verify / Absolute and Calibrate / Relative behave completely differently,
		// so the readout names the mode the generator reports (PGenProtocol.h).
		int mapMode = PGenProtocol::ConfIntOr((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_DV_MAP_MODE"), "GET_PGENERATOR_CONF_DV_MAP_MODE"), -1);
		const char* row = PGenProtocol::DoviReadoutRow(true, mapMode);
		if (row) doviRow = row;
	}
	else if (isHdr == "1") status = _T("HDR");

	CString resval = res;
	int hz = mode.Find("Hz");
	if (hz > 0)
	{
		int st = hz; while (st > 0 && mode[st - 1] != ' ') st--;
		CString rate = mode.Mid(st, hz - st + 2);
		resval = res.IsEmpty() ? rate : (res + _T(" @ ") + rate);
	}

	CString bd = bpc;
	if (!bd.IsEmpty()) bd += _T("-bit");

	CString cf = fmt;
	if (fmt == "0") cf = _T("RGB");
	else if (fmt == "1") cf = _T("YCbCr 4:4:4");
	else if (fmt == "2") cf = _T("YCbCr 4:2:2");

	CString cs = colm;
	if (colm == "0") cs = _T("Default");
	else if (colm == "2") cs = _T("BT.709 (YCC)");
	else if (colm == "9") cs = _T("BT.2020 (RGB)");

	// The device's own range (PGenProtocol::ReportedRgbRange): the quant range, else the output
	// range text; with neither, whatever the device answered is shown as it is.
	const PGenProtocol::RgbRange devRange = PGenProtocol::ReportedRgbRange((LPCTSTR)quant, (LPCTSTR)outr);
	CString range;
	if (devRange == PGenProtocol::RGB_RANGE_LIMITED) range = _T("Limited");
	else if (devRange == PGenProtocol::RGB_RANGE_FULL) range = _T("Full");
	else range = quant.IsEmpty() ? outr : quant;

	if (host.IsEmpty()) host = _T("-");
	if (bd.IsEmpty()) bd = _T("-");
	if (cs.IsEmpty()) cs = _T("-");
	if (cf.IsEmpty()) cf = _T("-");
	if (range.IsEmpty()) range = _T("-");

	vals[0] = host;
	vals[1] = ipStr;
	vals[2] = ver;
	vals[3] = status;
	vals[4] = resval;
	vals[5] = bd;
	vals[6] = cs;
	vals[7] = cf;
	vals[8] = range;
	vals[9] = doviRow;
	// The row is marked only where Limited is an RGB range choice, not on a YCbCr output.
	vals[10] = PGenProtocol::ReportsLimitedRgb(devRange, (LPCTSTR)fmt) ? _T("1") : _T("");
	return TRUE;
}


int CGenerator::ApplyPGeneratorConf(const CStringArray& cmds)
{
	if (cmds.GetSize() == 0) return PGAPPLY_OK;
	InvalidatePGenCache();
	HINSTANCE hLib = PgenLib();
	if (!hLib) return PGAPPLY_NOT_REACHED;
	RB8PG_discovery disc = (RB8PG_discovery)GetProcAddress(hLib, "RB8PG_discovery@0");
	RB8PG_connect   conn = (RB8PG_connect)GetProcAddress(hLib, "RB8PG_connect@4");
	RB8PG_get       getf = (RB8PG_get)GetProcAddress(hLib, "RB8PG_get@8");
	RB8PG_close     clsf = (RB8PG_close)GetProcAddress(hLib, "RB8PG_close@4");
	if (!disc || !conn || !getf || !clsf) { return PGAPPLY_NOT_REACHED; }

	char* ip = PgDiscoverIP(disc);
	if (!ip || strlen(ip) <= 5) { return PGAPPLY_NOT_REACHED; }

	SOCKET s = PgLiveConn(conn, clsf, getf, ip);
	if (!s) { g_pgenIp[0] = 0; return PGAPPLY_NOT_REACHED; }

	// Probe the renderer before anything is sent (PGenProtocol::PreRestartStep). An empty
	// reply is a timeout and is asked again. Firmware without GET_PGENERATOR_IS_EXECUTED
	// answers something else: for it Apply keeps its old behavior, a fixed grace period
	// after the restart.
	CStringA oldPid;
	PGenProtocol::PreRestart pre = PGenProtocol::PRE_SEND_UNVERIFIED;
	for (int probe = 1; ; probe++)
	{
		PGenProtocol::ExecReply c = PgProbeExec(s, oldPid);
		pre = PGenProtocol::PreRestartStep(c, probe, kPgPreProbes, !!g_pgenReportsPid);
		if (pre != PGenProtocol::PRE_PROBE_AGAIN) break;
		PgPumpSleep(500);
	}
	if (pre == PGenProtocol::PRE_WAIT_FOR_RENDERER)
	{
		// The renderer is down or restarting: a batch and restart sent into that state hung
		// the 1.6 daemon until a power cycle. Wait for it to run first; nothing is sent if it
		// does not, and its PID becomes the one the restart must replace.
		if (!PgWaitRenderer(s, 30000, CStringA(), &oldPid)) { PgDropConn(clsf); return PGAPPLY_NOT_READY; }
	}
	else if (pre != PGenProtocol::PRE_SEND)
		oldPid.Empty();   // no PID read: any PID after the restart counts
	for (int i = 0; i < cmds.GetSize(); i++)
		PgSend(s, (LPCTSTR)cmds[i]);
	BOOL wasDovi = g_pgenDovi;
	PgNoteDoviFromCmds(cmds);
	Sleep(150);
	CStringA restartReply = PgSend(s, "RESTARTPGENERATOR:");
	if (PGenProtocol::RestartRefused(restartReply))
	{
		// The conf keys are set but the running renderer still shows the old state, so the
		// DV state on the wire is either one: keep legal black if either may be DV.
		if (wasDovi) g_pgenDovi = TRUE;
		PgDropConn(clsf);
		return PGAPPLY_REFUSED;
	}
	// Wait for the renderer instead of returning blind: a second Apply sent while the
	// generator was still restarting hung the 1.6 daemon until a power cycle. A renderer that
	// does not come back is reported to the caller, which may offer a reboot; the settings
	// just applied can be the reason, so no reboot happens here.
	BOOL up;
	if (pre == PGenProtocol::PRE_SEND_LEGACY) { PgPumpSleep(3000); up = TRUE; }
	else { PgPumpSleep(2000); up = PgWaitRenderer(s, 30000, oldPid, NULL); }
	PgDropConn(clsf);
	return up ? PGAPPLY_OK : PGAPPLY_RENDERER_DOWN;
}

// Dolby Vision with the 0 - 255 range is not refused (PGenProtocol::DoviFullRangeNoteDue):
// some displays read Dolby Vision in full range whatever the signal declares, and the
// measurement patches then go out with their own codes. The user is told once a session, at
// whichever comes first: the PGenerator settings dialog's Apply that turns Dolby Vision on or
// keeps it on, the generator page's OK that switches to 0 - 255, or the first measurement Init
// that finds the combination (PGenDoviRangeNoteAtInit). Information only: Init goes on.
static bool g_pgenDvFullNoteShown = false;
BOOL CGenerator::PGenDoviFullRangeNote(BOOL dolbyVision, BOOL limitedRange, CString& msg)
{
	if (!PGenProtocol::DoviFullRangeNoteDue(!!dolbyVision, !!limitedRange, g_pgenDvFullNoteShown)) return FALSE;
	g_pgenDvFullNoteShown = true;
	msg.LoadString(IDS_PGEN_DV_FULL_RANGE);
	return TRUE;
}
void CGenerator::PGenDoviRangeNoteAtInit()
{
	CString msg;
	if (PGenDoviFullRangeNote(g_pgenDovi, m_b16_235, msg))
		GetColorApp()->InMeasureMessageBox(msg, "PGenerator", MB_ICONINFORMATION);
}

// The PGenerator reports its own RGB range as Limited (PGenProtocol::LimitedRangeNoteDue): the
// user is told once a session, at the first measurement Init that finds it, whatever HCFR's
// pattern range. Information only: Init goes on, and HCFR never changes the device's range.
static bool g_pgenLimitedNoteShown = false;
void CGenerator::PGenLimitedRangeNoteAtInit(BOOL deviceLimited)
{
	if (!PGenProtocol::LimitedRangeNoteDue(!!deviceLimited, g_pgenLimitedNoteShown)) return;
	g_pgenLimitedNoteShown = true;
	CString msg;
	msg.LoadString(IDS_PGEN_LIMITED_RANGE);
	GetColorApp()->InMeasureMessageBox(msg, "PGenerator", MB_ICONINFORMATION);
}

// Reboot the generator and wait until port 85 answers and a renderer PID is reported
// (about 45 s on a Pi 4 with firmware 1.6; up to ~3 min allowed). Called only after the user
// agreed to the reboot.
int CGenerator::RebootPGeneratorAndWait()
{
	HINSTANCE hLib = PgenLib();
	if (!hLib) return PGAPPLY_NOT_REACHED;
	RB8PG_discovery disc = (RB8PG_discovery)GetProcAddress(hLib, "RB8PG_discovery@0");
	RB8PG_connect   conn = (RB8PG_connect)GetProcAddress(hLib, "RB8PG_connect@4");
	RB8PG_get       getf = (RB8PG_get)GetProcAddress(hLib, "RB8PG_get@8");
	RB8PG_close     clsf = (RB8PG_close)GetProcAddress(hLib, "RB8PG_close@4");
	if (!disc || !conn || !getf || !clsf) return PGAPPLY_NOT_REACHED;
	char* ip = PgDiscoverIP(disc);
	if (!ip || strlen(ip) <= 5) return PGAPPLY_NOT_REACHED;
	SOCKET s = PgLiveConn(conn, clsf, getf, ip);
	if (!s) { g_pgenIp[0] = 0; return PGAPPLY_NOT_REACHED; }
	PgSend(s, "CMD:REBOOT");
	PgDropConn(clsf);
	PgPumpSleep(20000);
	// Port 85 is probed without blocking; the vendor DLL connects only once it is open. A
	// renderer PID is success; "Not executed" keeps polling; firmware without the command
	// counts as up as soon as the port answers, which is all it can tell us.
	int res = PGAPPLY_RENDERER_DOWN;
	BOOL reached = FALSE;
	DWORD t0 = GetTickCount();
	while (GetTickCount() - t0 < 150000)
	{
		PgPumpSleep(3000);
		if (!PgPortOpen(ip, 2000)) continue;   // every iteration starts disconnected
		s = PgLiveConn(conn, clsf, getf, ip);
		if (!s) continue;
		reached = TRUE;
		CStringA r = PgSend(s, "CMD:GET_PGENERATOR_IS_EXECUTED");
		if (PgReplyHasPid(r)) { res = PGAPPLY_OK; break; }
		// firmware that never reported a PID: the port answering is all it can tell us; a
		// firmware known to report one must do so (a late frame could otherwise pass here)
		if (!g_pgenReportsPid && !r.IsEmpty() && !PgReplyNotExec(r)) { res = PGAPPLY_OK; break; }
		// Start the next iteration from a fresh connection: a reply that arrives after
		// PgSend's window would otherwise be read as the answer to the next command.
		PgDropConn(clsf);
	}
	PgDropConn(clsf);
	if (!reached) { g_pgenIp[0] = 0; return PGAPPLY_NOT_REACHED; }
	return res;
}

// Decodes the base64 body of a PGenerator GET_MODES_AVAILABLE reply.
// Wire framing: OK: prefix + base64 payload, terminated by the STX (0x02) frame byte.
static CStringA PgenB64Decode(const CStringA& in)
{
	signed char rev[256];
	for (int i = 0; i < 256; i++) rev[i] = -1;
	const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	for (int i = 0; i < 64; i++) rev[(unsigned char)tbl[i]] = (signed char)i;
	CStringA out;
	int val = 0, bits = 0;
	for (int i = 0; i < in.GetLength(); i++)
	{
		int d = rev[(unsigned char)in[i]];
		if (d < 0) continue;
		val = (val << 6) | d;
		bits += 6;
		if (bits >= 8) { bits -= 8; out += (char)((val >> bits) & 0xFF); }
	}
	return out;
}

static BOOL g_pgenModeCacheValid = FALSE;
static CStringArray g_cacheLabels;
static CArray<int,int> g_cacheIds;
static int g_cacheCurMode = -1;
static PGenSettings g_cacheSt;
void CGenerator::InvalidatePGenCache() { g_pgenModeCacheValid = FALSE; }

// The PGenerator address set in the PGenerator settings dialog, without leading zeros, or ""
// for automatic (discovery). A stored text that is not an address reads as automatic: the
// dialog never stores one (PGenProtocol::AddressFromText).
CString CGenerator::PGenFixedAddress()
{
	char a[16];
	CString t = GetConfig()->GetProfileString("GDIGenerator", "rPiAddress", "");
	if (PGenProtocol::AddressFromText((LPCSTR)t, a, sizeof(a)) != PGenProtocol::ADDR_FIXED) return CString();
	return CString(a);
}

// The address the PGenerator settings dialog is trying: typed there and read with its Refresh
// (or its Apply), not stored. Only while that dialog is open (it ends the try on every way out),
// so a measurement never runs on it; Init connects to PGenFixedAddress alone.
static BOOL g_pgenTrying = FALSE;
static CString g_pgenTryAddr;
CString CGenerator::PGenTargetAddress() { return g_pgenTrying ? g_pgenTryAddr : PGenFixedAddress(); }
void CGenerator::PGenTryAddress(const CString& addr)
{
	CString before = PGenTargetAddress();
	g_pgenTrying = TRUE;
	g_pgenTryAddr = addr;
	if (PGenTargetAddress() != before) PGenTargetChanged();
}
void CGenerator::PGenEndTry()
{
	CString before = PGenTargetAddress();
	g_pgenTrying = FALSE;
	g_pgenTryAddr.Empty();
	if (PGenTargetAddress() != before) PGenTargetChanged();
}

// With an address set or tried, the failure names it; with discovery it is the text the
// status readout and the settings dialog have always shown.
CString CGenerator::PGenNoAnswerText()
{
	CString fixed = PGenTargetAddress(), s;
	if (fixed.IsEmpty()) s.LoadString(IDS_PGEN_ST_NOCONNECT);
	else s.Format(IDS_PGEN_ADDR_NOANSWER, (LPCTSTR)fixed);
	return s;
}

// The address in force changed (set, or tried in the settings dialog). The discovered address
// is forgotten, the shared connection the status readout and the settings dialog use is
// closed (it carries settings and status
// commands, never a patch, so there is no black to show on it), and what was learned from the
// old generator goes with it: its modes and whether its firmware reports a renderer PID. A
// generator's own measurement connection is closed by PGenDisconnect, black first.
void CGenerator::PGenTargetChanged()
{
	g_pgenIp[0] = 0;
	RB8PG_close clsf = g_pgenLib ? (RB8PG_close)GetProcAddress(g_pgenLib, "RB8PG_close@4") : NULL;
	if (clsf) PgDropConn(clsf);
	else { g_pgenSock = (SOCKET)0; g_pgenSockIp[0] = 0; }
	g_pgenModeCacheValid = FALSE;
	g_pgenReportsPid = FALSE;
}

int CGenerator::QueryPGeneratorModes(CStringArray& labels, CArray<int,int>& ids, PGenSettings& st)
{
	labels.RemoveAll();
	ids.RemoveAll();
	if (g_pgenModeCacheValid) { labels.Copy(g_cacheLabels); ids.Copy(g_cacheIds); st = g_cacheSt; return g_cacheCurMode; }
	st.valid = FALSE;
	int curId = -1;
	HINSTANCE hLib = PgenLib();
	if (!hLib) return -1;
	RB8PG_discovery disc = (RB8PG_discovery)GetProcAddress(hLib, "RB8PG_discovery@0");
	RB8PG_connect   conn = (RB8PG_connect)GetProcAddress(hLib, "RB8PG_connect@4");
	RB8PG_get       getf = (RB8PG_get)GetProcAddress(hLib, "RB8PG_get@8");
	RB8PG_close     clsf = (RB8PG_close)GetProcAddress(hLib, "RB8PG_close@4");
	if (!disc || !conn || !getf || !clsf) { return -1; }

	char* ip = PgDiscoverIP(disc);
	if (!ip || strlen(ip) <= 5) { return -1; }

	SOCKET s = PgLiveConn(conn, clsf, getf, ip);
	if (!s) { g_pgenIp[0] = 0; return -1; }

	PgSend(s, "CMD:GET_PGENERATOR_VERSION");

	CString cur(PgSend(s, "CMD:GET_MODE"));

	st.colorFormat = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_COLOR_FORMAT"), "GET_PGENERATOR_CONF_COLOR_FORMAT"));
	st.quantRange  = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_RGB_QUANT_RANGE"), "GET_PGENERATOR_CONF_RGB_QUANT_RANGE"));
	st.bitDepth    = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_MAX_BPC"), "GET_PGENERATOR_CONF_MAX_BPC"));
	st.colorimetry = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_COLORIMETRY"), "GET_PGENERATOR_CONF_COLORIMETRY"));
	st.isHdr       = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_HDR"), "GET_PGENERATOR_CONF_IS_HDR"));
	st.isLLDovi    = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_LL_DOVI"), "GET_PGENERATOR_CONF_IS_LL_DOVI"));
	st.isStdDovi   = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_IS_STD_DOVI"), "GET_PGENERATOR_CONF_IS_STD_DOVI"));
	st.signalDovi  = PGenProtocol::DoviFromSignalMode((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_SIGNAL_MODE"), "GET_PGENERATOR_CONF_SIGNAL_MODE"));
	st.eotf        = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_EOTF"), "GET_PGENERATOR_CONF_EOTF"));
	st.primaries   = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_PRIMARIES"), "GET_PGENERATOR_CONF_PRIMARIES"));
	// -1 = no value (empty or bare "OK:" reply), which atoi would read as 0 = Perceptual
	st.doviMode    = PGenProtocol::ConfIntOr((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_DV_MAP_MODE"), "GET_PGENERATOR_CONF_DV_MAP_MODE"), -1);
	st.maxLuma     = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_MAX_LUMA"), "GET_PGENERATOR_CONF_MAX_LUMA"));
	// in 0.0001 cd/m2; PGen+ answers in cd/m2 with a decimal point (PGenProtocol::MinLumaUnitsFromConf)
	st.minLuma     = PGenProtocol::MinLumaUnitsFromConf((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_MIN_LUMA"), "GET_PGENERATOR_CONF_MIN_LUMA"));
	st.maxCll      = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_MAX_CLL"), "GET_PGENERATOR_CONF_MAX_CLL"));
	st.maxFall     = atoi((LPCTSTR)PgenParseVal(PgSend(s, "CMD:GET_PGENERATOR_CONF_MAX_FALL"), "GET_PGENERATOR_CONF_MAX_FALL"));
	st.valid = TRUE;

	// modes list last: the recv-drain can leave the socket mid-frame, so do it
	// after the single-frame conf reads above.
	CStringA rawA = PgSend(s, "CMD:GET_MODES_AVAILABLE");
	{ int ok = rawA.Find("OK:"); if (ok >= 0) rawA = rawA.Mid(ok + 3); }

	{ int t = cur.Find('\x02'); if (t >= 0) cur = cur.Left(t); }
	{ int c = cur.Find(':'); int b = cur.Find('['); if (c >= 0 && (b < 0 || c < b)) cur = cur.Mid(c + 1); }
	curId = atoi(cur);

	CString raw(PgenB64Decode(rawA));

	int pos = 0;
	while ((pos = raw.Find('[', pos)) >= 0)
	{
		int idStart = pos;
		while (idStart > 0 && raw[idStart - 1] >= '0' && raw[idStart - 1] <= '9') idStart--;
		int close = raw.Find(']', pos);
		if (close < 0) break;
		if (idStart < pos)
		{
			int id = atoi(raw.Mid(idStart, pos - idStart));
			CString desc = raw.Mid(pos + 1, close - pos - 1);
			CString lbl = desc;
			int sp = desc.Find(' ');
			if (sp > 0)
			{
				CString wh = desc.Left(sp);
				int hz = desc.Find("Hz");
				CString rate;
				if (hz > 0) { int stt = hz; while (stt > 0 && desc[stt - 1] != ' ') stt--; rate = desc.Mid(stt, hz - stt + 2); }
				lbl = rate.IsEmpty() ? wh : (wh + _T(" @ ") + rate);
			}
			labels.Add(lbl);
			ids.Add(id);
		}
		pos = close + 1;
	}
	if (st.valid) { g_cacheLabels.Copy(labels); g_cacheIds.Copy(ids); g_cacheSt = st; g_cacheCurMode = curId; g_pgenModeCacheValid = TRUE; }
	return curId;
}

BOOL CGenerator::SendPGeneratorCommand(LPCSTR cmd)
{
	InvalidatePGenCache();
	HINSTANCE hLib = PgenLib();
	if (!hLib) return FALSE;
	RB8PG_discovery disc = (RB8PG_discovery)GetProcAddress(hLib, "RB8PG_discovery@0");
	RB8PG_connect   conn = (RB8PG_connect)GetProcAddress(hLib, "RB8PG_connect@4");
	RB8PG_get       getf = (RB8PG_get)GetProcAddress(hLib, "RB8PG_get@8");
	RB8PG_close     clsf = (RB8PG_close)GetProcAddress(hLib, "RB8PG_close@4");
	if (!disc || !conn || !getf || !clsf) { return FALSE; }

	char* ip = PgDiscoverIP(disc);
	if (!ip || strlen(ip) <= 5) { return FALSE; }

	SOCKET s = PgLiveConn(conn, clsf, getf, ip);
	if (!s) { g_pgenIp[0] = 0; return FALSE; }

	PgSend(s, cmd);
	Sleep(150);
	PgDropConn(clsf);

	
	return TRUE;
}

BOOL CGenerator::Init(UINT nbMeasure, bool isSpecial)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	nMeasureNumber = nbMeasure; 
	m_initShowedError = FALSE;
	CGDIGenerator Cgen;
	CString str;
	str.LoadString(IDS_MANUALDVDGENERATOR_NAME);
	BOOL madVR_Found;
	const char *	m_piIP = "";
	CString pgenFixed;   // the PGenerator address set in the PGenerator settings dialog; "" = discovery
	if (m_name != str)
	{
		if (Cgen.m_nDisplayMode == DISPLAY_rPI)
		{
			int x2 = Cgen.m_offsetx;
			int y2 = Cgen.m_offsety;
			pgenFixed = PGenFixedAddress();
			// The address setting changed since this connection was made: black on the old
			// generator and disconnect (the generator-change teardown), then connect below.
			if (sock && m_pgenSockAddr != pgenFixed)
				PGenDisconnect();
			if (sock)
			{
				CStringA _vp = PgSend(sock, "CMD:GET_PGENERATOR_VERSION");
				DWORD _rt = 0; setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&_rt, sizeof(_rt));
				if (_vp.Find("OK") < 0)
				{
					PgSafeClose(_RB8PG_close, sock);
					sock = (SOCKET)0;
				}
				else
				{
					PgReadDoviState(sock);   // DV may have been changed by another client
					BOOL pgenLimited = PgReadsLimitedRange(sock);   // and so may the device's own range
					setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&_rt, sizeof(_rt));
					PGenDoviRangeNoteAtInit();
					PGenLimitedRangeNoteAtInit(pgenLimited);
				}
			}
			if (!sock) //initialization
			{
				hInstLibrary = LoadLibrary("RB8PGenerator.dll");
				if (hInstLibrary)
				{
					_RB8PG_discovery = (RB8PG_discovery)GetProcAddress(hInstLibrary, "RB8PG_discovery@0");
					_RB8PG_connect = (RB8PG_connect)GetProcAddress(hInstLibrary, "RB8PG_connect@4");
					_RB8PG_get = (RB8PG_get)GetProcAddress(hInstLibrary, "RB8PG_get@8");
					_RB8PG_send = (RB8PG_send)GetProcAddress(hInstLibrary, "RB8PG_send@8");
					_RB8PG_close = (RB8PG_close)GetProcAddress(hInstLibrary, "RB8PG_close@4");

					if (!pgenFixed.IsEmpty())
						m_piIP = (LPCSTR)pgenFixed;   // the address set in the settings dialog: no discovery
					else if (_RB8PG_discovery)
					{
						for (int i = 0; i < 2; i++)
						{
							m_piIP = _RB8PG_discovery();
							if (m_piIP && strlen(m_piIP) > 5)
								break;
						}
					}
								
					if(m_piIP && strlen(m_piIP) > 5)
					{
						CString cs = m_piIP;
						if (_RB8PG_connect)
						{
							// A set address is probed on port 85 first (PgPortOpen): one that does
							// not answer within kPgAddrProbeMs fails here at once, not after the
							// vendor connect's ~20 s. Discovery connects as it always has.
							if (!pgenFixed.IsEmpty() && !PgPortOpen(m_piIP, kPgAddrProbeMs))
								sock = (SOCKET)0;
							else
								sock = _RB8PG_connect(m_piIP);
						}
						else
						{
							m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Error connecting with PGenerator: "+cs, "Error", MB_ICONINFORMATION);
							return false;
						}

						if (!sock)
						{
							if (!pgenFixed.IsEmpty())
								m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( PGenNoAnswerText(), "Error", MB_ICONERROR);
							else
								m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "    ** PGenerator not found on the network **", "Error", MB_ICONERROR);
							return false;
						}
						m_pgenSockAddr = pgenFixed;
						{
							if (_RB8PG_send)
							{
								pi_Res = _RB8PG_get(sock,"CMD:GET_RESOLUTION");
							
								CString cs1(pi_Res);
								CString cs2,cs3,xW,yH;
								AfxExtractSubString(cs2, cs1, 0, ':');
								if (cs2 != "OK")
								{
									m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Failed to get PGenerator resolution", "GET_RESOLUTION", MB_ICONINFORMATION);
									return false;
								}
								AfxExtractSubString(cs3, cs1, 1, ':');
								AfxExtractSubString(xW, cs3, 0, 'x');
							
								int xsize = xW.GetLength();
								yH = cs3.Mid(xsize+1);

								rPi_xWidth = atoi(xW);
								rPi_yHeight = atoi(yH);

								pi_Res = _RB8PG_get(sock,"CMD:GET_GPU_MEMORY");
								CString cs4(pi_Res),cs5,cs6;
								AfxExtractSubString(cs5, cs4, 0, ':');
								if (cs5 != "OK")
								{
									m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Failed to get PGenerator GPU memory size", "GET_GPU_MEMORY", MB_ICONINFORMATION);
									return false;
								}
								cs6=cs4.Mid(3);
								cs6.Remove('M');
								rPi_memSize = atoi(cs6);
								BOOL pgenLimited = FALSE;   // the device's own range is Limited; unread: no note
								{
									// PgSend sets its own receive timeout; put back the one the vendor
									// DLL left on its socket. Unreadable: leave the socket alone and keep
									// the last known DV state.
									DWORD _rt0 = 0; int _rl = sizeof(_rt0);
									if (getsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (char*)&_rt0, &_rl) == 0 && _rl == sizeof(_rt0))
									{
										PgReadDoviState(sock);
										pgenLimited = PgReadsLimitedRange(sock);
										setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&_rt0, sizeof(_rt0));
									}
								}
								PGenDoviRangeNoteAtInit();
								PGenLimitedRangeNoteAtInit(pgenLimited);
								GetConfig()->WriteProfileInt("GDIGenerator", "rPiGPU", rPi_memSize);
								GetConfig()->WriteProfileInt("GDIGenerator", "rPiWidth", rPi_xWidth);
								GetConfig()->WriteProfileInt("GDIGenerator", "rPiHeight", rPi_yHeight);
								CString msg;
								const int k0 = PGenBlackCode(8);   // TEXT is an 8-bit command
								msg.Format("RGB=TEXT;12,0;100;16,128,128;%d,%d,%d;100,300;Initializing PGenerator at: "+cs+" Res [%dx%d], GPU Mem [%dM]",k0,k0,k0,rPi_xWidth, rPi_yHeight,rPi_memSize);
								_RB8PG_send(sock,msg);
								Sleep(3000);
								if (rPi_memSize >= 192 && !g_pgenDovi)
								{
									_RB8PG_send(sock,"RGB=IMAGE;1920,1080;100;255,255,255;0,0,0;-1,-1;/var/lib/PGenerator/images-HCFR/gbramp.png");
									Sleep(1000);
								}
								if (m_bdispTrip)
								{
									CGDIGenerator Cgen;
									double bgstim = Cgen.m_bgStimPercent / 100.;
									int rb,gb,bb;

									if (m_b16_235)
									{
										rb = floor(bgstim * 219.0 + 16.5);
										gb = floor(bgstim * 219.0 + 16.5);
										bb = floor(bgstim * 219.0 + 16.5);
										rb=min(max(rb,0),235);
										gb=min(max(gb,0),235);
										bb=min(max(bb,0),235);
									}
									else
									{
										rb = floor(bgstim * 255.0 + 0.5);
										gb = floor(bgstim * 255.0 + 0.5);
										bb = floor(bgstim * 255.0 + 0.5);
										rb=min(max(rb,0),255);
										gb=min(max(gb,0),255);
										bb=min(max(bb,0),255);
									}

									if (x2 > 0)
										x2 = min(x2, rPi_xWidth / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_xWidth / 2. );
									else
										x2 = max(x2, -1*(rPi_xWidth / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_xWidth / 2.) );
									if (y2 > 0)
										y2 = min(y2, rPi_yHeight / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_yHeight / 2.);
									else
										y2 = max(y2, -1*(rPi_yHeight / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_yHeight / 2.) );

									CString templ;
									int x1 = (int)(pow((double)(Cgen.m_rectSizePercent)/100.0,0.5) * rPi_xWidth);
									int y1 = (int)(pow((double)(Cgen.m_rectSizePercent)/100.0,0.5) * rPi_yHeight);
									double t_fact = rPi_xWidth / 1920.; 
									templ.Format("SETCONF:HCFR:TEMPLATERAMDISK:DRAW=TEXT\nDIM=18,0\nRESOLUTION=100\nRGB=20,128,128\nBG=DYNAMIC\n" \
										"POSITION=%d,20\nTEXT=RGB Triplet $RGB\nEND=1\n" \
										"DRAW=RECTANGLE\nDIM=%d,%d\nRESOLUTION=100\n" \
										"RGB=DYNAMIC\nBG=-1,-1,-1\nPOSITION=-1,-1,%d,%d\nEND=1",rPi_xWidth / 2 - int(175 * t_fact),x1,y1,x2,y2);
//									templ.Format("SETCONF:HCFR:TEMPLATERAMDISK:DRAW=TEXT\nDIM=18,0\nRESOLUTION=100\nRGB=20,128,128\nBG=20,40,60\n" \
//										"POSITION=%d,20\nTEXT=RGB Triplet $RGB\nEND=1\n" \
//										"DRAW=RECTANGLE\nDIM=%d,%d\nRESOLUTION=100\n" \
//										"RGB=DYNAMIC\nBG=DYNAMIC\nPOSITION=-1,-1,%d,%d\nEND=1",rPi_xWidth / 2 - int(175 * t_fact),x1,y1,x2,y2);
							
									CGenerator::_RB8PG_send(sock,templ);
								}
							}
							else
							{
								m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Error communicating with PGenerator", "Error", MB_ICONINFORMATION);
								return false;
							}
						}
					}
					else
					{
						m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "    ** PGenerator not found on the network **", "Error", MB_ICONERROR);
						OutputDebugString("    ** RB8PG_discovery failed **");
						return false;
					}			
				}
				else
				{
					m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "    ** RB8PGenerator.dll not found **", "Error", MB_ICONERROR);
					OutputDebugString("    ** Load_dll failed **");
					return false;
				}
			}
			else //in case template needs updating
			{
				if (m_bdispTrip || x2 !=0 || y2 != 0)
				{
					CGDIGenerator Cgen;
					double bgstim = Cgen.m_bgStimPercent / 100.;
					int rb,gb,bb;
					if (m_b16_235)
					{
						rb = floor(bgstim * 219.0 + 16.5);
						gb = floor(bgstim * 219.0 + 16.5);
						bb = floor(bgstim * 219.0 + 16.5);
						rb=min(max(rb,0),235);
						gb=min(max(gb,0),235);
						bb=min(max(bb,0),235);
					}
					else
					{
						rb = floor(bgstim * 255.0 + 0.5);
						gb = floor(bgstim * 255.0 + 0.5);
						bb = floor(bgstim * 255.0 + 0.5);
						rb=min(max(rb,0),255);
						gb=min(max(gb,0),255);
						bb=min(max(bb,0),255);
					}
					CString templ;
					int x1 = (int)(pow((double)(Cgen.m_rectSizePercent) / 100.0, 0.5) * rPi_xWidth);
					int y1 = (int)(pow((double)(Cgen.m_rectSizePercent) / 100.0, 0.5) * rPi_yHeight);

					if (x2 > 0)
						x2 = (int) min(x2, rPi_xWidth / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_xWidth / 2.);
					else
						x2 = (int) max(x2, -1*(rPi_xWidth / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_xWidth / 2. )); // Omardris
					if (y2 > 0)
						y2 = (int) min(y2, rPi_yHeight / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_yHeight / 2.);
					else
						y2 = (int) max(y2, -1*(rPi_yHeight / 2. - pow(Cgen.m_rectSizePercent/100.0,0.5) * rPi_yHeight / 2.));

					double t_fact = rPi_xWidth / 1920.; 
					templ.Format("SETCONF:HCFR:TEMPLATERAMDISK:DRAW=TEXT\nDIM=18,0\nRESOLUTION=100\nRGB=20,128,128\nBG=DYNAMIC\n" \
						"POSITION=%d,20\nTEXT=RGB Triplet $RGB\nEND=1\n" \
						"DRAW=RECTANGLE\nDIM=%d,%d\nRESOLUTION=100\n" \
						"RGB=DYNAMIC\nBG=-1,-1,-1\nPOSITION=-1,-1,%d,%d\nEND=1",rPi_xWidth / 2 - int(175 * t_fact),x1,y1,x2,y2);
//					templ.Format("SETCONF:HCFR:TEMPLATERAMDISK:DRAW=TEXT\nDIM=18,0\nRESOLUTION=100\nRGB=20,128,128\nBG=20,40,60\n" \
//						"POSITION=%d,20\nTEXT=RGB Triplet $RGB\nEND=1\n" \
//						"DRAW=RECTANGLE\nDIM=%d,%d\nRESOLUTION=100\n" \
//						"RGB=DYNAMIC\nBG=DYNAMIC\nPOSITION=-1,-1,%d,%d\nEND=1",rPi_xWidth / 2 - int(175 * t_fact),x1,y1,x2,y2);
				
					CGenerator::_RB8PG_send(sock,templ);
				}
			}
		}
		else if (Cgen.m_nDisplayMode == DISPLAY_ccast)
		{
			OutputDebugString("CGenerator::Init");
			m_ccastIp = GetConfig()->GetProfileInt("GDIGenerator", "CCastIp", 0);
			CGoogleCastWrapper GCast;
			GCast.RefreshList();
			if (GCast.getCount() == 0)
			{
				m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "    ** No ChromeCasts found **", "Error", MB_ICONERROR);
				OutputDebugString("    ** No ChromeCasts found **");
				return false;
			} else 
			{
				const ccast_id *id = m_ccastIp ? GCast.getCcastByIp(m_ccastIp) : GCast[0];
				if (id == NULL && (id = GCast[0]) == NULL)
				{
					m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "    ** Error discovering ChromeCasts **", "Error", MB_ICONERROR);
					OutputDebugString("    ** Error discovering ChromeCasts **");
					return false;
				}
				else 
				{
					OutputDebugString("Casting to: ");OutputDebugString(id->name);
					double rx = sqrt( double( (double)Cgen.m_rectSizePercent / 100.));
					dw = new_ccwin((ccast_id *)id, 1000.0 * rx  , 565.0 * rx, 0.0, 0.0, 0, 0.1234);
					if (dw == NULL) 
					{
						m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( id->name, "new_ccwin failed!", MB_ICONERROR);
						OutputDebugString("new_ccwin failed! ");OutputDebugString(id->name);
						return -1;
					} 
					ccwin = dw;				
				}
			}
		} else if (Cgen.m_nDisplayMode == DISPLAY_madVR)
		{
			if (madVR_IsAvailable())
			{
				int nSettling=GetConfig()->m_isSettling?26:0;
				madVR_Found = madVR_Connect(CM_ConnectToLocalInstance, CM_ConnectToLanInstance, CM_StartLocalInstance  );
				if (m_madVR_vLUT)
					madVR_SetDeviceGammaRamp(NULL);
				if (m_madVR_3d)
					madVR_Disable3dlut();
				if (m_madVR_OSD)
					madVR_ShowProgressBar(nMeasureNumber + nSettling);
				madVR_SetHdrButton(m_madVR_HDR);
				if (m_madVR_HDR)
					madVR_SetHdrMetadata(GetConfig()->m_manualRedx, GetConfig()->m_manualRedy, GetConfig()->m_manualGreenx, GetConfig()->m_manualGreeny, GetConfig()->m_manualBluex, GetConfig()->m_manualBluey, GetConfig()->m_manualWhitex, GetConfig()->m_manualWhitey, GetConfig()->m_MasterMinL, GetConfig()->m_MasterMaxL, GetConfig()->m_ContentMaxL, GetConfig()->m_FrameAvgMaxL);
			}
			else
			{
				m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "madVR dll not found, is madVR installed?", "Error", MB_ICONERROR);
				return false;
			}
		} else
		{
			CGenerator *	m_pGenerator;
			CGenerator *	 t1;			
			m_pGenerator=new CGDIGenerator();
			t1 = m_pGenerator;
		}
	}

	if(m_doScreenBlanking)
	{
		m_blankingWindow.DisplayRGBColor(ColorRGBDisplay(0.0), TRUE);	// show black screen
		Sleep(50);
		m_blankingWindow.DisplayRGBColor(ColorRGBDisplay(0.0), TRUE);	// show black screen again to be sure task bar is hidden
	}
	
	GetColorApp() -> BeginMeasureCursor ();

	return TRUE;
}

BOOL CGenerator::DisplayRGBColorrPI(const ColorRGBDisplay& aRGBColor, MeasureType nPatternType, UINT nPatternInfo )
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayRGBColormadVR(const ColorRGBDisplay& aRGBColor, MeasureType nPatternType, UINT nPatternInfo )
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayRGBCCast(const ColorRGBDisplay& aRGBColor, MeasureType nPatternType, UINT nPatternInfo )
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayRGBColor(const ColorRGBDisplay& aRGBColor, MeasureType nPatternType, UINT nPatternInfo,  BOOL bChangePattern,BOOL bSilentMode)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}


BOOL CGenerator::DisplayAnsiBWRects(BOOL bInvert)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayAnimatedBlack()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayAnimatedWhite()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayGradient()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayRG()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayRB()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}
BOOL CGenerator::DisplayGB()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}
BOOL CGenerator::DisplayRGd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}
BOOL CGenerator::DisplayRBd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}
BOOL CGenerator::DisplayGBd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayGradient2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayLramp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayGranger()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::Display80()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTV()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTV2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplaySpectrum()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplaySramp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayVSMPTE()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayEramp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTC0()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTC1()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTC2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTC3()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTC4()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTC5()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayBN()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayDR0()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayDR1()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayDR2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayAlign()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayAlign2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayUser1()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayUser2()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayUser3()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayUser4()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayUser5()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayUser6()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplaySharp()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayClipH()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayClipHO()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayNBO()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayClipL()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayClipLO()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayTestimg()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayISO12233()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayNB()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayBBCHD()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayCROSSl()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayCROSSd()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayPM5644()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::DisplayZONE()
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return TRUE;	  // need to be overriden
}

BOOL CGenerator::CanDisplayAnsiBWRects()
{
	return FALSE;	  // need to be overriden if display AnsiBWRects is implemented
}

BOOL CGenerator::DisplayGray(double aLevel, MeasureType nPatternType , BOOL bChangePattern)
{
	WireDisplayRecord::Invalidate();	// another pattern, or none: no display record holds (WireSetup.h)
	return DisplayRGBColor(ColorRGBDisplay(aLevel), nPatternType ,bChangePattern); 
}


BOOL CGenerator::Release(INT nbNext)
{
	WireDisplayRecord::Invalidate();	// released: no display record holds (WireSetup.h)
	CGDIGenerator Cgen;

	if (Cgen.m_nDisplayMode == DISPLAY_madVR)
	{
	  if (madVR_IsAvailable())
	    madVR_Disconnect();
	} else if (Cgen.m_nDisplayMode == DISPLAY_ccast && dw)
		dw->del(dw);

	if (sock && Cgen.m_nDisplayMode == DISPLAY_rPI)
	{
			if (_RB8PG_send)
			{
				CString msg;
				if (nbNext == -1)
				{
					const int k0 = PGenBlackCode(8);
					msg.Format("RGB=TEXT;14,0;100;16,128,128;%d,%d,%d;100,300;End of sequence",k0,k0,k0);
					_RB8PG_send(sock,msg);
					Sleep(2000);
				}
				{
					msg = PgClosingBlackCmd();
					_RB8PG_send(sock,msg);
				}
			}
			else
				m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Error communicating with PGenerator", "Error", MB_ICONINFORMATION);
	}

	if (sock && Cgen.m_nDisplayMode != DISPLAY_rPI && hInstLibrary) //disconnect only after generator change
		PGenDisconnect();

	if(m_doScreenBlanking)
		m_blankingWindow.Hide();

	return TRUE;
}

// The teardown of this generator's PGenerator connection, as a change of generator has always
// done it: a note on the screen, then the closing black (PgClosingBlackCmd), so no patch stays
// on a display HCFR no longer drives; then the connection and the vendor DLL are released.
// Release runs it after a change of generator; Init and CGDIGenerator::CommitPGenAddress (the
// settings dialog's Apply) run it when the PGenerator address changed.
void CGenerator::PGenDisconnect()
{
	if (!sock || !hInstLibrary) return;

			if (_RB8PG_send)
			{
				CString msg;
				const int k0 = PGenBlackCode(8);
				msg.Format("RGB=TEXT;14,0;100;16,128,128;%d,%d,%d;100,300;Disconnecting from PGenerator",k0,k0,k0);
				_RB8PG_send(sock,msg);
				Sleep(3000);
				msg = PgClosingBlackCmd();
				_RB8PG_send(sock,msg);
			}
			else
				m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Error communicating with PGenerator", "Error", MB_ICONINFORMATION);

			if (_RB8PG_close)
				_RB8PG_close(sock);
			else
				m_initShowedError = TRUE, GetColorApp()->InMeasureMessageBox( "Error communicating with PGenerator", "Error", MB_ICONINFORMATION);

			sock = NULL;
			m_pgenSockAddr.Empty();
			GetConfig()->WriteProfileInt("GDIGenerator", "rPiGPU", 0);
			FreeLibrary(hInstLibrary);
}

BOOL CGenerator::ChangePatternSeries()
{
	return TRUE;
}
