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
#include "DeviceTranscript.h"

#include <stdio.h>

namespace
{
	// Callers include the generator's status worker thread as well as the UI and
	// measurement threads, so every append is serialized.
	CRITICAL_SECTION s_cs;
	INIT_ONCE s_csOnce = INIT_ONCE_STATIC_INIT;

	BOOL CALLBACK InitLock(PINIT_ONCE, PVOID, PVOID*)
	{
		InitializeCriticalSection(&s_cs);
		return TRUE;
	}

	// The first caller initializes the lock; any caller racing it waits inside
	// InitOnceExecuteOnce instead of spinning on a flag.
	void Lock()
	{
		InitOnceExecuteOnce(&s_csOnce, InitLock, NULL, NULL);
		EnterCriticalSection(&s_cs);
	}

	bool Enabled()
	{
		return GetConfig() != NULL && GetConfig()->GetProfileInt("Debug", "DeviceTranscript", 1) != 0;
	}

	// DeviceTranscript.log in the folder that holds ColorHCFR.log.
	CString TranscriptPath()
	{
		CString path(GetConfig()->m_logFileName);
		int slash = path.ReverseFind('\\');
		return (slash >= 0 ? path.Left(slash + 1) : CString()) + _T("DeviceTranscript.log");
	}

	void AppendLine(const char* device, const char* direction, const CString& body)
	{
		if (!Enabled()) return;
		SYSTEMTIME st; GetLocalTime(&st);
		CString line;
		line.Format(_T("%04d-%02d-%02d %02d:%02d:%02d.%03d  %-16s %-4s %s\r\n"),
			st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
			device, direction, (LPCTSTR)body);
		Lock();
		FILE* f = NULL;
		if (fopen_s(&f, (LPCSTR)TranscriptPath(), "ab") == 0 && f)
		{
			fwrite((LPCSTR)line, 1, line.GetLength(), f);
			fclose(f);
		}
		LeaveCriticalSection(&s_cs);
	}
}

void DeviceTranscriptBytes(const char* device, const char* direction, const std::string& bytes)
{
	CString hex;
	for (size_t i = 0; i < bytes.size(); ++i)
		hex.AppendFormat(i ? _T(" %02X") : _T("%02X"), (unsigned)(unsigned char)bytes[i]);
	if (bytes.empty()) hex = _T("(nothing)");
	AppendLine(device, direction, hex);
}

void DeviceTranscriptNote(const char* device, const char* text)
{
	AppendLine(device, "NOTE", CString(text));
}
