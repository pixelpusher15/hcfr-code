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

// DeviceTranscript: a timestamped record of every byte exchanged with a device
// whose protocol has not yet been confirmed on hardware (the SIX-G generator,
// the CRI and Admesy meters). The file is what a field tester sends back: it
// shows what was sent, what the device answered, and what HCFR made of it.
//
// File: DeviceTranscript.log beside ColorHCFR.log (%APPDATA%\color for an
// installed build). Appended, never truncated by HCFR. On by default; the INI
// key [Debug] DeviceTranscript=0 turns it off.

#pragma once

#include <string>

// Direction tags: "TX" sent to the device, "RX" received from it, "NOTE" a
// line of HCFR's own interpretation (an acknowledgment status, a read-back
// comparison, a firmware version).
void DeviceTranscriptBytes(const char* device, const char* direction, const std::string& bytes);
void DeviceTranscriptNote(const char* device, const char* text);
