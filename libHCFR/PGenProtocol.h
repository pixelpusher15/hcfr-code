/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2012 Association Homecinema Francophone.  All rights reserved.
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
//  PhoenixF15E
/////////////////////////////////////////////////////////////////////////////

// PGenProtocol.h: the decisions HCFR takes on the PGenerator's port-85 replies,
// kept free of sockets and MFC so tests/ColorMathTest can check them (T53).
// Generators/Generator.cpp and gdigeneproppage.cpp do the talking; every reply
// string below has already had its frame byte stripped by PgSend.
//
// Renderer state: GET_PGENERATOR_IS_EXECUTED answers with the renderer's PID
// ("...Pid...") while it runs and "Not executed" while it is down or
// restarting. Firmware without the command answers something else. An empty
// reply is a timeout: the daemon was busy or the frame arrived late, which says
// nothing about the renderer or the firmware.
//
// Apply sends its conf batch and RESTARTPGENERATOR only into a running
// renderer: a batch and restart sent while the generator was still restarting
// hung the 1.6 daemon until a power cycle (2026-11-05).

#ifndef PGENPROTOCOL_H_INCLUDED
#define PGENPROTOCOL_H_INCLUDED

#include <string.h>
#include <stdio.h>
#include <string>

namespace PGenProtocol
{
	// Legal black on the wire. The 1.6 renderer's Dolby Vision signal declares video
	// levels: on a display that follows the signal code 0 is below black and showed as
	// a full red field on the rig (measured 2026-11-05), while code 16 is black there and
	// at worst a very dark gray on a display that reads Dolby Vision in full range. So
	// every black HCFR itself sends under DV (end of run, disconnect, startup text
	// background, the ABL and APL surround) is legal black in BOTH pattern ranges, the
	// safe closing level for an unattended OLED either way: 16 for an 8-bit command, 64
	// for a 10-bit one. Outside DV black is 0, as it always was.
	inline int LegalBlackCode(bool dolbyVision, int bits)
	{
		if (!dolbyVision) return 0;
		return (bits == 10) ? 64 : 16;
	}

	// Dolby Vision with HCFR's pattern range at 0 - 255 is a real setup, not an error:
	// some displays read Dolby Vision in their own range whatever the signal declares
	// (LG models up to 2025 read video levels 16 - 235 in Calibrate / Relative, LG webOS
	// models from 2026 read full range). A measurement is not refused for it: its
	// patches go out with their own codes, and the user gets one informational note per
	// session (IDS_PGEN_DV_FULL_RANGE). The note is due only for Dolby Vision with the
	// full range (limitedRange false) when it has not been shown yet this session.
	inline bool DoviFullRangeNoteDue(bool dolbyVision, bool limitedRange, bool alreadyShown)
	{
		return dolbyVision && !limitedRange && !alreadyShown;
	}

	// A PGenerator whose own RGB range is Limited (ReportedRgbRange) converts what HCFR sends
	// from full to limited range itself. With HCFR's pattern range at 16 - 235 the levels are
	// then compressed twice (measured 2026-09-22: black 16 went out as 30, white 235 landed
	// near 82% of peak); with 0 - 255 the signal is in range, but the codes HCFR records on
	// each reading's wire stamp are not the codes on the wire. Either way the device belongs
	// on Full with HCFR choosing the range, so the rule does not take HCFR's range. It informs
	// only: nothing is refused, and HCFR never changes the device's range. The note at a
	// measurement's start (IDS_PGEN_LIMITED_RANGE) is due once a session, for a device that
	// reports Limited on an RGB output (ReportsLimitedRgb); one that reports Full or no range
	// gets none, and neither does one that sends YCbCr, where limited range is the format's
	// own and not a setting to change. The generator page's readout marks its Signal range
	// row (IDS_PGEN_LIMITED_ROW) in the same case.
	inline bool LimitedRangeNoteDue(bool deviceReportsLimited, bool alreadyShown)
	{
		return deviceReportsLimited && !alreadyShown;
	}

	enum ExecReply { EXEC_EMPTY = 0, EXEC_PID, EXEC_NOT_EXECUTED, EXEC_OTHER };

	inline ExecReply ClassifyExec(const char* r)
	{
		if (!r) return EXEC_EMPTY;
		const char* p = r;
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		if (!*p) return EXEC_EMPTY;
		if (strstr(r, "Pid")) return EXEC_PID;
		if (strstr(r, "Not executed")) return EXEC_NOT_EXECUTED;
		return EXEC_OTHER;
	}

	// A reply that shows the firmware knows GET_PGENERATOR_IS_EXECUTED. Only such a
	// reply may mark the firmware as PID-reporting; nothing ever unmarks it.
	inline bool ConfirmsPidReporting(ExecReply c)
	{
		return c == EXEC_PID || c == EXEC_NOT_EXECUTED;
	}

	// RESTARTPGENERATOR refused (PGenerator-Plus answers ERR:Refused or
	// OK:ERR:Refused). Anything else, including no reply, is not a refusal.
	inline bool RestartRefused(const char* r)
	{
		if (!r) return false;
		const char* p = r;
		while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
		return strstr(p, "Refused") != NULL || strncmp(p, "ERR", 3) == 0 || strstr(p, "OK:ERR") != NULL;
	}

	// Before the batch: what one probe of the renderer means. probesDone counts
	// the probe just answered (1 for the first).
	enum PreRestart
	{
		PRE_PROBE_AGAIN = 0,	// empty (or garbled, on known firmware): ask again
		PRE_SEND,				// renderer up, PID known: send, restart, wait for a new PID
		PRE_WAIT_FOR_RENDERER,	// renderer down or restarting: wait for a PID before sending
		PRE_SEND_LEGACY,		// firmware without the command: send, fixed grace period
		PRE_SEND_UNVERIFIED		// never answered, firmware unknown: send, then poll
	};
	inline PreRestart PreRestartStep(ExecReply c, int probesDone, int maxProbes, bool firmwareReportsPid)
	{
		if (c == EXEC_PID) return PRE_SEND;
		if (c == EXEC_NOT_EXECUTED) return PRE_WAIT_FOR_RENDERER;
		if (c == EXEC_OTHER && !firmwareReportsPid) return PRE_SEND_LEGACY;
		if (probesDone < maxProbes) return PRE_PROBE_AGAIN;
		return firmwareReportsPid ? PRE_WAIT_FOR_RENDERER : PRE_SEND_UNVERIFIED;
	}

	// While waiting for the renderer: what one probe means. pidIsNew is true when
	// the reply differs from the PID read before the restart (a reply from the
	// not-yet-killed renderer must not pass). timedOut is the caller's deadline.
	enum PostRestart
	{
		POST_KEEP_POLLING = 0,
		POST_UP,				// a new renderer PID
		POST_DOWN,				// PID-reporting firmware, no new PID by the deadline
		POST_UP_UNVERIFIED		// firmware that cannot tell: assume up, as before
	};
	inline PostRestart PostRestartStep(ExecReply c, bool pidIsNew, bool timedOut, bool firmwareReportsPid)
	{
		if (c == EXEC_PID && pidIsNew) return POST_UP;
		if (c == EXEC_OTHER && !firmwareReportsPid) return POST_UP_UNVERIFIED;
		if (!timedOut) return POST_KEEP_POLLING;
		return firmwareReportsPid ? POST_DOWN : POST_UP_UNVERIFIED;
	}

	// A conf value as an integer, or `unknown` when the reply carried none (an
	// empty or bare "OK:" reply, which atoi would read as 0). Digits only, with
	// an optional leading minus; surrounding blanks are already trimmed.
	inline int ConfIntOr(const char* v, int unknown)
	{
		if (!v) return unknown;
		const char* p = v;
		if (*p == '-') p++;
		if (!*p) return unknown;
		int n = 0;
		for (; *p; p++)
		{
			if (*p < '0' || *p > '9') return unknown;
			if (n > 100000000) return unknown;
			n = n * 10 + (*p - '0');
		}
		return (*v == '-') ? -n : n;
	}

	// DV state from the two conf reads (values as PgenParseVal returns them). DV is
	// on only with BOTH flags; a value that is not exactly "0" or "1" means the
	// read failed, and a failed read keeps the last known state (black would go
	// out as 0, a red field, if a lost reply turned a known DV state off).
	inline bool DoviStateFromConf(const char* stdDovi, const char* llDovi, bool previous)
	{
		int a = ConfIntOr(stdDovi, -1), b = ConfIntOr(llDovi, -1);
		if ((a != 0 && a != 1) || (b != 0 && b != 1)) return previous;
		return a == 1 && b == 1;
	}

	// Minimum mastering luminance from GET_PGENERATOR_CONF_MIN_LUMA, in the unit HCFR keeps
	// and sends it in: 0.0001 cd/m2. PGenerator 1.6 and Rampecho answer in that unit as a
	// whole number ("50" = 0.0050 cd/m2). PGen+ 2.16.2 answers in cd/m2 with a decimal point
	// ("0.005" for the same value; read on the card 2026-12-01), which a whole-number read
	// turned into 0. A reply with a decimal point is therefore taken as cd/m2 and rounded to
	// the unit; one without is the unit itself, read as far as its digits go, as before.
	inline int MinLumaUnitsFromConf(const char* v)
	{
		if (!v) return 0;
		long whole = 0, frac = 0; int fracDigits = 0; bool dot = false, roundUp = false;
		for (const char* p = v; *p; p++)
		{
			if (*p == '.' && !dot) { dot = true; continue; }
			if (*p < '0' || *p > '9') break;
			const int d = *p - '0';
			if (!dot) { if (whole <= 200000) whole = whole * 10 + d; }
			else if (fracDigits < 4) { frac = frac * 10 + d; fracDigits++; }
			else if (fracDigits == 4) { roundUp = (d >= 5); fracDigits++; }
		}
		if (!dot) return (int)whole;
		if (whole > 200000) whole = 200000;		// keeps the product inside an int
		for (int k = (fracDigits > 4 ? 4 : fracDigits); k < 4; k++) frac *= 10;
		return (int)(whole * 10000 + frac + (roundUp ? 1 : 0));
	}

	// The signal mode a generator states in one word (GET_PGENERATOR_CONF_SIGNAL_MODE):
	// 1 for "dv", 0 for "sdr", "hdr10" or "hlg", -1 for anything else - the generator does
	// not report it. Rampecho 3.0.15 answers with these four words (measured 2026-12-01 in
	// nine states); PGenerator 1.6 answers "None" to a key it does not have.
	inline int DoviFromSignalMode(const char* mode)
	{
		if (!mode) return -1;
		char w[8]; int n = 0;
		for (; mode[n] && n < 7; n++) w[n] = (mode[n] >= 'A' && mode[n] <= 'Z') ? (char)(mode[n] + 32) : mode[n];
		if (mode[n]) return -1;		// longer than any of the four words
		w[n] = 0;
		const char* const other[3] = { "sdr", "hdr10", "hlg" };
		const char* dv = "dv";
		int k = 0; while (w[k] && w[k] == dv[k]) k++;
		if (!w[k] && !dv[k]) return 1;
		for (int i = 0; i < 3; i++)
		{
			k = 0; while (w[k] && w[k] == other[i][k]) k++;
			if (!w[k] && !other[i][k]) return 0;
		}
		return -1;
	}

	// DV state of the generator from its status replies. A generator that states its signal
	// mode is taken at its word: on Rampecho the two flags name the TRANSPORT (IS_STD_DOVI
	// alone in the standard transport, IS_LL_DOVI alone in Low Latency) and are never both
	// set, so the both-flags rule read every Dolby Vision state there as not Dolby Vision.
	// A generator that does not state it (PGenerator 1.6) keeps the both-flags rule, where
	// IS_STD_DOVI alone is SDR on the wire.
	inline bool DoviStateFromStatus(const char* signalMode, const char* stdDovi, const char* llDovi, bool previous)
	{
		const int m = DoviFromSignalMode(signalMode);
		if (m >= 0) return m == 1;
		return DoviStateFromConf(stdDovi, llDovi, previous);
	}

	// The settings dialog's DoVi mode combo: 0 Verify (map mode 1), 1 Calibrate
	// (2), 2 Perceptual (0). An unknown map mode (-1) shows as Verify, the
	// behavior before Perceptual existed.
	inline int DoviModeToComboIndex(int mapMode)
	{
		if (mapMode == 2) return 1;
		if (mapMode == 0) return 2;
		return 0;
	}
	inline int ComboIndexToDoviMode(int sel)
	{
		if (sel == 1) return 2;
		if (sel == 2) return 0;
		return 1;
	}

	// A map mode's name, spelled as the settings dialog's DoVi mode combo spells
	// it. "" for a map mode the generator did not report (-1) or HCFR does not
	// know: a status display then names no mode rather than guessing one (the
	// combo's fallback to Verify is a default for a CHOICE, not a statement of
	// the generator's state).
	inline const char* DoviModeName(int mapMode)
	{
		if (mapMode == 1) return "Verify / Absolute";
		if (mapMode == 2) return "Calibrate / Relative";
		if (mapMode == 0) return "Perceptual";
		return "";
	}

	// The generator page's readout has a "DoVi mode" row of its own, directly
	// under "Dynamic range", while the generator is in Dolby Vision: Verify /
	// Absolute and Calibrate / Relative behave completely differently, and the
	// mode was otherwise visible only inside the settings dialog. This is the
	// row's value: NULL = no row (not in Dolby Vision); the mode's name; or "-"
	// when the generator is in Dolby Vision and reports no mode HCFR knows (the
	// row still shows, so the absence of a mode is visible, never a guessed one).
	inline const char* DoviReadoutRow(bool dolbyVision, int mapMode)
	{
		if (!dolbyVision) return 0;
		const char* name = DoviModeName(mapMode);
		return name[0] ? name : "-";
	}

	// The black HCFR leaves on screen at the end of a run and on disconnect: a
	// full-field RGB=RECTANGLE patch on a black background, the command every
	// measurement patch uses, so any generator that draws patches draws it.
	// HCFR sent "TESTTEMPLATE:PatternDynamic:k,k,k" here until 2026-11: Rampecho
	// 3.0.6 answers that "ERR" and keeps the last patch up (rig 2026-11-21: the
	// 100% white of a gray scale stayed on screen after the run and after HCFR
	// closed). RECTANGLE is the 8-bit command, so black is LegalBlackCode(dv, 8).
	// A width or height that is not positive falls back to 1920 x 1080; with the
	// background black as well, a size smaller than the output still leaves the
	// whole screen black. Returns false, with out empty, when out is too small.
	inline bool FullFieldBlackCommand(char* out, size_t cbOut, bool dolbyVision, int width, int height)
	{
		if (!out || cbOut == 0) return false;
		if (width <= 0 || height <= 0) { width = 1920; height = 1080; }
		const int k = LegalBlackCode(dolbyVision, 8);
		char buf[96];
		int n = sprintf_s(buf, sizeof(buf), "RGB=RECTANGLE;%d,%d;100;%d,%d,%d;%d,%d,%d;-1,-1", width, height, k, k, k, k, k, k);
		if (n <= 0 || (size_t)n >= cbOut) { out[0] = 0; return false; }
		memcpy(out, buf, (size_t)n + 1);
		return true;
	}

	// The PGenerator address typed in the PGenerator settings dialog (setting "rPiAddress"). Blank,
	// after trimming spaces and tabs, is ADDR_AUTO: HCFR finds the generator by discovery,
	// as it always has. Anything else must be a dotted IPv4 address: four decimal fields of
	// one to three digits, each 0 - 255 (ADDR_FIXED); every other text, a hostname included,
	// is ADDR_INVALID. out receives the address rewritten without leading zeros for
	// ADDR_FIXED ("010" is octal 8 to inet_addr) and "" otherwise; an out buffer too small
	// for the address (16 bytes always suffice) reads as ADDR_INVALID.
	enum AddressKind { ADDR_AUTO = 0, ADDR_FIXED, ADDR_INVALID };

	// A status query a device does not implement is answered with an error, not a
	// value: a bare "ERR" (seen 2026-12-05 from a device speaking part of the protocol:
	// version and resolution answered, host name and the output configuration not) or
	// "ERR:<reason>". Such a parsed value is no value; the readout shows it as missing
	// instead of printing "ERR" as a host name or "ERR-bit" as a bit depth. Leading
	// blanks are skipped; "ERR" must be the whole word ("ERRATIC" is a value).
	inline bool IsErrorValue(const char* v)
	{
		if (!v) return false;
		while (*v == ' ' || *v == '\t') v++;
		if (strncmp(v, "ERR", 3) != 0) return false;
		const char c = v[3];
		return c == 0 || c == ':' || c == ' ' || c == '\t' || c == '\r' || c == '\n';
	}

	// The value of one port-85 reply, as every status and conf read takes it
	// (Generator.cpp PgenParseVal). The reply is cut at its first control character (the
	// frame's CR / LF) and stripped of leading and trailing blanks; then the value is the
	// text after "<name>:" (name is the query, e.g. "GET_OUTPUT_RANGE"), else after a
	// leading "OK:", else after the last ':', else the whole text, each stripped of blanks.
	// An error reply (IsErrorValue: "ERR", "ERR:<reason>") is returned whole, before any
	// of those colon rules: cut at its colon, "ERR:limited not supported" read as a Limited
	// range and "ERR:Unknown command" as a host name. "<name>:ERR" and "OK:ERR" still
	// give "ERR", which IsErrorValue recognizes. No reply (NULL) is "".
	inline void TrimReplyBlanks(std::string& s)
	{
		const size_t b = s.find_first_not_of(' ');
		if (b == std::string::npos) { s.clear(); return; }
		s.erase(s.find_last_not_of(' ') + 1);
		s.erase(0, b);
	}
	inline std::string ParseReplyValue(const char* resp, const char* name)
	{
		if (!resp) return std::string();
		size_t len = 0;
		while (resp[len] != 0 && (unsigned char)resp[len] >= 0x20) len++;
		std::string r(resp, len);
		TrimReplyBlanks(r);
		if (IsErrorValue(r.c_str())) return r;
		std::string v;
		const std::string key = std::string(name ? name : "") + ":";
		const size_t idx = r.find(key);
		if (idx != std::string::npos) v = r.substr(idx + key.size());
		else if (r.compare(0, 3, "OK:") == 0) v = r.substr(3);
		else
		{
			const size_t c = r.rfind(':');
			if (c == std::string::npos) return r;
			v = r.substr(c + 1);
		}
		TrimReplyBlanks(v);
		return v;
	}

	// s contains lowerWord (lower case), compared without regard to ASCII case.
	inline bool ContainsNoCase(const char* s, const char* lowerWord)
	{
		if (!s || !lowerWord || !*lowerWord) return false;
		const size_t n = strlen(lowerWord);
		for (; *s; s++)
		{
			size_t i = 0;
			for (; i < n && s[i]; i++)
			{
				char c = s[i];
				if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
				if (c != lowerWord[i]) break;
			}
			if (i == n) return true;
		}
		return false;
	}

	// The RGB quantization range a PGenerator reports for its own HDMI output, as the status
	// readout's Signal range row decides it: the GET_PGENERATOR_CONF_RGB_QUANT_RANGE value
	// where it is one (2 = Full: the device passes HCFR's codes through; 1 = Limited: the
	// device converts from full to limited range itself), else the GET_OUTPUT_RANGE text
	// ("full", then "limit", in any case). A missing value, an error reply (IsErrorValue) or
	// anything else is RGB_RANGE_UNKNOWN.
	enum RgbRange { RGB_RANGE_UNKNOWN = 0, RGB_RANGE_FULL, RGB_RANGE_LIMITED };
	inline RgbRange ReportedRgbRange(const char* quantRange, const char* outputRange)
	{
		if (quantRange && !IsErrorValue(quantRange))
		{
			if (strcmp(quantRange, "1") == 0) return RGB_RANGE_LIMITED;
			if (strcmp(quantRange, "2") == 0) return RGB_RANGE_FULL;
		}
		if (outputRange && !IsErrorValue(outputRange))
		{
			if (ContainsNoCase(outputRange, "full")) return RGB_RANGE_FULL;
			if (ContainsNoCase(outputRange, "limit")) return RGB_RANGE_LIMITED;
		}
		return RGB_RANGE_UNKNOWN;
	}
	// The device's output is YCbCr: a GET_PGENERATOR_CONF_COLOR_FORMAT value other than 0
	// (0 = RGB, 1 = YCbCr 4:4:4, 2 = YCbCr 4:2:2). A YCbCr signal is limited range by its
	// format - there is no Full to choose - so Limited there is not the user's RGB range
	// choice (a Rampecho 3.0 reports quant range 1 in every YCbCr state, low-latency Dolby
	// Vision included). A missing value, an error reply or anything that is not a number is
	// not YCbCr: a device that reports no color format is taken to send RGB.
	inline bool YCbCrColorFormat(const char* colorFormat)
	{
		if (!colorFormat || !colorFormat[0] || IsErrorValue(colorFormat)) return false;
		bool nonZero = false;
		for (const char* p = colorFormat; *p; p++)
		{
			if (*p < '0' || *p > '9') return false;
			if (*p != '0') nonZero = true;
		}
		return nonZero;
	}
	// The case the limited-range note and the readout's row mark are for: the device reports
	// Limited and sends RGB.
	inline bool ReportsLimitedRgb(RgbRange range, const char* colorFormat)
	{
		return range == RGB_RANGE_LIMITED && !YCbCrColorFormat(colorFormat);
	}
	// The readout's Dynamic range row of a generator in Dolby Vision. It names the transport
	// where the device reports one (GET_PGENERATOR_CONF_DV_TRANSPORT of a Rampecho 3.0:
	// "lldv" or "standard", any case), because the two put different signals on the wire
	// (low latency: 12-bit YCbCr 4:2:2 limited; standard: 8-bit RGB full) and HCFR does not
	// choose between them: the device keeps the transport set on its own page. A device that
	// reports none (PGenerator 1.6: an error reply), or anything else, is "Dolby Vision".
	inline const char* DoviStatusText(const char* dvTransport)
	{
		if (dvTransport && !IsErrorValue(dvTransport))
		{
			if (ContainsNoCase(dvTransport, "lldv")) return "Dolby Vision, low latency";
			if (ContainsNoCase(dvTransport, "standard")) return "Dolby Vision, standard";
		}
		return "Dolby Vision";
	}
	inline AddressKind AddressFromText(const char* text, char* out, size_t cbOut)
	{
		if (out && cbOut) out[0] = 0;
		if (!text) return ADDR_AUTO;
		const char* b = text;
		while (*b == ' ' || *b == '\t') b++;
		const char* e = b + strlen(b);
		while (e > b && (e[-1] == ' ' || e[-1] == '\t')) e--;
		if (e == b) return ADDR_AUTO;
		int f[4], nf = 0;
		const char* p = b;
		for (;;)
		{
			int digits = 0, v = 0;
			while (p < e && *p >= '0' && *p <= '9')
			{
				if (++digits > 3) return ADDR_INVALID;
				v = v * 10 + (*p - '0');
				p++;
			}
			if (digits == 0 || v > 255) return ADDR_INVALID;
			f[nf++] = v;
			if (p == e) break;
			if (*p != '.' || nf == 4) return ADDR_INVALID;
			p++;
		}
		if (nf != 4) return ADDR_INVALID;
		char buf[16];
		int n = sprintf_s(buf, sizeof(buf), "%d.%d.%d.%d", f[0], f[1], f[2], f[3]);
		if (!out || n <= 0 || (size_t)n >= cbOut) return ADDR_INVALID;
		memcpy(out, buf, (size_t)n + 1);
		return ADDR_FIXED;
	}
}

#endif
