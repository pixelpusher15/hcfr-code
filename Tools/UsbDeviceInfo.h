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

// UsbDeviceInfo: what Windows knows about a present USB device, read through
// SetupAPI - which COM port it was given, and which driver owns it. Used by the
// meter drivers to find their port and to record the driver binding a field
// tester's machine actually has.

#pragma once

// usbTag is matched case-insensitively inside the device's hardware id,
// e.g. "VID_2799" or "VID_23CF&PID_10D8".

// The COM port name ("COM5") of the first present Ports-class device whose
// hardware id contains usbTag; empty if none. hardwareIdOut, if given, receives
// that device's first hardware id.
CString UsbFindComPort(const char* usbTag, CString* hardwareIdOut = NULL);

// One line per present device (any class) whose hardware id contains usbTag:
// "<hardware id>  class=<setup class>  service=<driver service>". Empty if none.
CString UsbDescribeDrivers(const char* usbTag);

// The device path (for CreateFile) of the first present device that registered
// the given device interface class GUID; empty if none. A WinUSB device's INF
// registers its interface GUID this way.
CString UsbFindInterfacePath(const GUID& interfaceGuid);
