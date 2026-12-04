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
#include "UsbDeviceInfo.h"

#include <setupapi.h>
#pragma comment(lib, "setupapi.lib")

namespace
{
	// The Ports (COM & LPT) setup class, {4D36E978-E325-11CE-BFC1-08002BE10318}.
	const GUID kPortsClass = { 0x4d36e978, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };

	CString RegistryString(HDEVINFO h, SP_DEVINFO_DATA& d, DWORD prop)
	{
		char buf[1024] = { 0 };
		if (!SetupDiGetDeviceRegistryPropertyA(h, &d, prop, NULL, (BYTE*)buf, sizeof(buf) - 2, NULL))
			return CString();
		return CString(buf);		// a multi-string property yields its first entry
	}

	bool Matches(const CString& hardwareId, const char* usbTag)
	{
		CString id(hardwareId), tag(usbTag);
		id.MakeUpper(); tag.MakeUpper();
		return !tag.IsEmpty() && id.Find(tag) >= 0;
	}
}

CString UsbFindComPort(const char* usbTag, CString* hardwareIdOut)
{
	CString port;
	HDEVINFO h = SetupDiGetClassDevsA(&kPortsClass, NULL, NULL, DIGCF_PRESENT);
	if (h == INVALID_HANDLE_VALUE) return port;
	SP_DEVINFO_DATA d; d.cbSize = sizeof(d);
	for (DWORD i = 0; port.IsEmpty() && SetupDiEnumDeviceInfo(h, i, &d); ++i)
	{
		CString hw = RegistryString(h, d, SPDRP_HARDWAREID);
		if (!Matches(hw, usbTag)) continue;
		HKEY k = SetupDiOpenDevRegKey(h, &d, DICS_FLAG_GLOBAL, 0, DIREG_DEV, KEY_READ);
		if (k == INVALID_HANDLE_VALUE) continue;
		char name[64] = { 0 }; DWORD cb = sizeof(name) - 1, type = 0;
		if (RegQueryValueExA(k, "PortName", NULL, &type, (BYTE*)name, &cb) == ERROR_SUCCESS && type == REG_SZ)
		{
			port = name;
			if (hardwareIdOut) *hardwareIdOut = hw;
		}
		RegCloseKey(k);
	}
	SetupDiDestroyDeviceInfoList(h);
	return port;
}

CString UsbDescribeDrivers(const char* usbTag)
{
	CString out;
	HDEVINFO h = SetupDiGetClassDevsA(NULL, "USB", NULL, DIGCF_ALLCLASSES | DIGCF_PRESENT);
	if (h == INVALID_HANDLE_VALUE) return out;
	SP_DEVINFO_DATA d; d.cbSize = sizeof(d);
	for (DWORD i = 0; SetupDiEnumDeviceInfo(h, i, &d); ++i)
	{
		CString hw = RegistryString(h, d, SPDRP_HARDWAREID);
		if (!Matches(hw, usbTag)) continue;
		CString cls = RegistryString(h, d, SPDRP_CLASS);
		CString svc = RegistryString(h, d, SPDRP_SERVICE);
		if (!out.IsEmpty()) out += _T("\r\n");
		out.AppendFormat(_T("%s  class=%s  service=%s"), (LPCTSTR)hw,
			cls.IsEmpty() ? _T("(none)") : (LPCTSTR)cls, svc.IsEmpty() ? _T("(no driver)") : (LPCTSTR)svc);
	}
	SetupDiDestroyDeviceInfoList(h);
	return out;
}

CString UsbFindInterfacePath(const GUID& interfaceGuid)
{
	CString path;
	HDEVINFO h = SetupDiGetClassDevsA(&interfaceGuid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
	if (h == INVALID_HANDLE_VALUE) return path;
	SP_DEVICE_INTERFACE_DATA ifd; ifd.cbSize = sizeof(ifd);
	if (SetupDiEnumDeviceInterfaces(h, NULL, &interfaceGuid, 0, &ifd))
	{
		DWORD need = 0;
		SetupDiGetDeviceInterfaceDetailA(h, &ifd, NULL, 0, &need, NULL);
		if (need >= sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A))
		{
			BYTE* buf = new BYTE[need];
			SP_DEVICE_INTERFACE_DETAIL_DATA_A* det = (SP_DEVICE_INTERFACE_DETAIL_DATA_A*)buf;
			det->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);
			if (SetupDiGetDeviceInterfaceDetailA(h, &ifd, det, need, NULL, NULL))
				path = det->DevicePath;
			delete[] buf;
		}
	}
	SetupDiDestroyDeviceInfoList(h);
	return path;
}
