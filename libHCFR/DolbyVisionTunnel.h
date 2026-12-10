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

// DolbyVisionTunnel.h: the bytes HCFR sends a Murideo SEVEN-G (and, unverified,
// the SIX-G) to measure in Dolby Vision. Pure functions, no sockets, no MFC, so
// tests/ColorMathTest can check every byte (T55). Generators/GDIGenerator.cpp
// does the talking.
//
// Sources: the Murideo SEVEN-G-8K UART command document v2.04 (frame format;
// 0x007C RGB triplet type 2 with MODE = DV HDR, Table-34; 0x007D Set Dolby
// Vision Metadata, Table-37, whose worked example is the device's default
// packet; 0x007F VSIF mode and 0x0080 VSIF packet, Tables 39-40); ETSI GS CCM
// 001 (Compound Content Management: the display-management metadata layout and
// its CRC); CTA-861 (InfoFrame checksum); and three packets exported from the
// device and measurements at the rig (2026-11-10/11, Sony A80J, i1Display 3).
// Nothing here is taken from any other project's code or template bytes.
//
// How a patch reaches the display: the generator is armed with a Dolby
// vendor-specific InfoFrame (VSIF mode User + kDolbyVsif), the metadata packet
// below selects how the TV maps the signal (the run mode), and each patch is
// sent in the device's "DV HDR" triplet mode, which passes the triplets through
// raw as the 12-bit YCbCr 4:2:2 tunnel: an even pixel carries Cb with luma, an
// odd pixel Cr with luma. HCFR encodes the R'G'B' signal (PQ-coded, 0..1) into
// those pixels with the inverse of the YCbCr-to-RGB matrix the packet itself
// declares, so the TV's decode returns the signal HCFR asked for.
//
// Two ranges, chosen by HCFR's patch range (the generator page's 16 - 235 / 0 -
// 255): video-range codes under the device's own packet (video-range luma), or
// full-range codes under a packet whose matrix is the full-range BT.709 one with a
// zero luma offset (BuildMetadataPacket's fullRange; FullRangeCodeToYcc12). Rig,
// 2026-11-19 (bench traces/srcrange/srcrange-full2.csv, Verify, A80J): full-range
// codes under the standard packet read gray 0.09 - 1.28 of the legal run; under the
// full-range packet gray 0.95 - 1.02 and colors 0.977 - 1.027 of it.
//
// Two containers, chosen by the color reference HCFR computes the patches for (Kyle,
// 2026-11-20): the packet declares the RGB primaries the patch codes are in, and the TV
// decodes them as such. Measured 2026-11-20 (bench traces/srcrange/container-c1.txt, Verify,
// A80J): a packet declaring BT.2020 with the same seven colors re-coded for BT.2020 read like
// the P3 control - luminance within 1.0%, xy within 0.0008; the same packet with the P3 codes
// left unchanged read red +34%, magenta +22%, green +10%. So the container is the reference's
// TRANSPORT standard (ContainerForTransportStandard): DCI-P3/D65, the device's own packet; or
// BT.2020, a packet built the same way from ITU-R BT.2020's primaries and luma weights.

#ifndef DOLBYVISIONTUNNEL_H_INCLUDED
#define DOLBYVISIONTUNNEL_H_INCLUDED

#include <stddef.h>
#include <math.h>

namespace DolbyVisionTunnel
{
	enum { PACKET_BYTES = 128, PACKET_CRC_OFFSET = 124, VSIF_BYTES = 31 };

	// The run mode the packet's level-255 block carries (byte 0 of its data).
	// Measured on the A80J against PGenerator's map modes (2026-11-11): 1 =
	// Absolute (PGenerator's "Verify"), 2 = Relative ("Calibrate"); 0 is shipped as
	// "Perceptual" (the SEVEN-G's mode 0 differs from PGenerator's Perceptual by up
	// to ~20%, cause not settled). RUN_MODE_DEFAULT writes no level-255 block: the
	// device's own default packet, which the TV maps like mode 0.
	enum RunMode
	{
		RUN_MODE_DEFAULT    = -1,
		RUN_MODE_PERCEPTUAL = 0,
		RUN_MODE_ABSOLUTE   = 1,
		RUN_MODE_RELATIVE   = 2
	};

	// The Murideo settings' Dolby Vision choice (stored in the INI as this index),
	// in the order and wording of the PGenerator dialog's map-mode combo: 0 Off,
	// 1 "Verify / Absolute", 2 "Calibrate / Relative", 3 "Perceptual".
	enum { DV_SETTING_OFF = 0, DV_SETTING_COUNT = 4 };
	inline bool SettingEngages(int setting) { return setting >= 1 && setting < DV_SETTING_COUNT; }
	inline int RunModeForSetting(int setting)
	{
		switch (setting)
		{
		case 1: return RUN_MODE_ABSOLUTE;
		case 2: return RUN_MODE_RELATIVE;
		case 3: return RUN_MODE_PERCEPTUAL;
		}
		return RUN_MODE_DEFAULT;			// Off, or a value no build wrote
	}

	// The packet's YCbCr-to-RGB matrix, row-major, signed 16-bit / 8192, and its
	// three offsets (Y, Cb, Cr), unsigned 32-bit / 2^28. These are the numbers of
	// the UART document's Table-37 example: video-range luma (gain 9574 / 8192 =
	// 1.1687, offset 1/16) with BT.709 chroma weights.
	static const short kYccToRgb[9] = {
		0x2566,  0x0000,  0x3993,
		0x2566, -0x06D9, -0x111E,
		0x2566,  0x43D9,  0x0000 };
	static const unsigned int kYccOffset[3] = { 0x01000000u, 0x08000000u, 0x08000000u };

	// BT.709's luma weights (ITU-R BT.709-6, Part 2, item 3.2: E'Y = 0.2126 E'R + 0.7152 E'G
	// + 0.0722 E'B); Kg = 1 - Kr - Kb. The full-range matrix and encoder derive everything from
	// these two.
	static const double kKr709 = 0.2126, kKb709 = 0.0722;

	// The full-range packet's YCbCr-to-RGB matrix (signed 16-bit / 8192, row-major, columns Y,
	// Cb, Cr) and offsets (2^-28 units): the container's Y'CbCr equations inverted with no luma
	// or chroma scaling (DerivedYccToRgb with gains 1). P3-D65 (BT.709's Kr, Kb): 8192, 0, 12901
	// / 8192, -1535, -3835 / 8192, 15201, 0. BT.2020: 8192, 0, 12080 / 8192, -1348, -4681 / 8192,
	// 15412, 0. Offsets: luma 0, chroma 1/2 (0x08000000). Defined after the container below.
	inline void FullRangeYccToRgb(short m[9], unsigned int offset[3], int container);

	// The packet's RGB-to-LMS matrix, signed 16-bit / 16384: P3-D65 primaries
	// through the D65-normalized Hunt-Pointer-Estevez cone matrix (Fairchild,
	// Color Appearance Models), no crosstalk. T55 derives it from those two.
	static const short kRgbToLms[9] = {
		0x16D5, 0x25E6, 0x0345,
		0x0A08, 0x2FE0, 0x0619,
		0x0000, 0x02A7, 0x3D59 };

	// The container the packet declares: the RGB primaries of the patch codes and the luma
	// weights their Y'CbCr uses. CONTAINER_NONE: the reference is neither, and Dolby Vision
	// does not engage (GDIGenerator.cpp). Every function below that takes a container builds
	// the P3-D65 one for any value other than CONTAINER_BT2020.
	// The packet always describes the container's own primaries with a D65 white, whatever
	// white the reference targets (D65, another illuminant, a manual white): the reference's
	// white is a measurement target - the white HCFR's grayscale is read against - not a
	// property of the signal, and the codes HCFR sends for white are R' = G' = B' in either
	// case. Declaring another white would make the TV adapt every color to it.
	enum Container { CONTAINER_NONE = -1, CONTAINER_P3_D65 = 0, CONTAINER_BT2020 = 1, CONTAINER_COUNT = 2 };

	// The container of a reference whose TRANSPORT standard (libHCFR/Color.cpp,
	// ContainerTransportReference: "P3 in Rec2020" and "Rec709 in Rec2020" travel as Rec2020)
	// is the given ColorStandard value (libHCFR/Color.h): UHDTV (6, "UHDTV DCI-P3/D65") ->
	// P3-D65, UHDTV2 (7, "UHDTV Rec2020") -> BT.2020, any other -> CONTAINER_NONE. By
	// standard only: the reference's white plays no part (see Container). T55 checks both
	// numbers against the enum and the composition with ContainerTransportReference.
	enum { STANDARD_UHDTV_P3 = 6, STANDARD_UHDTV_BT2020 = 7 };
	inline int ContainerForTransportStandard(int transportStandard)
	{
		if (transportStandard == STANDARD_UHDTV_P3) return CONTAINER_P3_D65;
		if (transportStandard == STANDARD_UHDTV_BT2020) return CONTAINER_BT2020;
		return CONTAINER_NONE;
	}

	// BT.2020's luma weights (ITU-R BT.2020-2, Table 4, non-constant luminance: E'Y = 0.2627 E'R
	// + 0.6780 E'G + 0.0593 E'B). The P3-D65 packet keeps BT.709's (the device's own matrix).
	static const double kKr2020 = 0.2627, kKb2020 = 0.0593;
	inline void ContainerKrKb(int container, double* kr, double* kb)
	{
		if (container == CONTAINER_BT2020) { *kr = kKr2020; *kb = kKb2020; }
		else { *kr = kKr709; *kb = kKb709; }
	}

	// The YCbCr-to-RGB matrix of a packet (signed 16-bit / 8192, row-major, columns Y, Cb, Cr)
	// from the container's Kr, Kb: R' = Y' + 2(1 - Kr) Cr', G' = Y' - 2Kb(1 - Kb)/Kg Cb' -
	// 2Kr(1 - Kr)/Kg Cr', B' = Y' + 2(1 - Kb) Cb', times a luma gain on the Y column and a
	// chroma gain on the Cb and Cr columns, each rounded to the nearest 1/8192.
	inline void DerivedYccToRgb(double kr, double kb, double lumaGain, double chromaGain, short m[9])
	{
		const double kg = 1.0 - kr - kb;
		const double v[9] = {
			lumaGain, 0.0, 2.0 * (1.0 - kr) * chromaGain,
			lumaGain, -2.0 * kb * (1.0 - kb) / kg * chromaGain, -2.0 * kr * (1.0 - kr) / kg * chromaGain,
			lumaGain, 2.0 * (1.0 - kb) * chromaGain, 0.0 };
		for (int i = 0; i < 9; i++) m[i] = (short)floor(v[i] * 8192.0 + 0.5);
	}

	// The limited (video-range) packet's matrix and offsets. P3-D65: the device's own numbers
	// (kYccToRgb, kYccOffset) - not recomputed: the formula reproduces them only to +-1 LSB in
	// four coefficients. BT.2020: derived from Kr 0.2627, Kb 0.0593 with the device packet's own
	// gains, luma 4095/3504 (= 9574/8192, 1.1687) and chroma 4095/3584: 9574, 0, 13802 / 9574,
	// -1540, -5348 / 9574, 17610, 0. Offsets for both: 1/16, 1/2, 1/2 (2^-28 units).
	inline void LimitedYccToRgb(int container, short m[9], unsigned int offset[3])
	{
		if (container == CONTAINER_BT2020)
			DerivedYccToRgb(kKr2020, kKb2020, 4095.0 / 3504.0, 4095.0 / 3584.0, m);
		else
			for (int i = 0; i < 9; i++) m[i] = kYccToRgb[i];
		for (int i = 0; i < 3; i++) offset[i] = kYccOffset[i];
	}

	// The BT.2020 packet's RGB-to-LMS matrix, signed 16-bit / 16384: the same construction as
	// kRgbToLms - the D65-normalized Hunt-Pointer-Estevez matrix times the RGB-to-XYZ matrix of
	// ITU-R BT.2020's primaries (R 0.708 0.292, G 0.170 0.797, B 0.131 0.046) and D65 (0.3127
	// 0.3290), rounded to the nearest 1/16384: 7222.02, 8771.32, 390.28 / 2653.90, 12429.35,
	// 1300.46 / 0, 422.32, 15961.24. T55 derives it from those two and requires these integers.
	static const short kRgbToLms2020[9] = {
		7222, 8771,   390,
		2654, 12429, 1300,
		   0,   422, 15961 };
	inline void PacketRgbToLms(int container, short m[9])
	{
		for (int i = 0; i < 9; i++) m[i] = (container == CONTAINER_BT2020) ? kRgbToLms2020[i] : kRgbToLms[i];
	}

	inline void FullRangeYccToRgb(short m[9], unsigned int offset[3], int container)
	{
		double kr, kb;
		ContainerKrKb(container, &kr, &kb);
		DerivedYccToRgb(kr, kb, 1.0, 1.0, m);
		offset[0] = 0u;
		offset[1] = 0x08000000u;
		offset[2] = 0x08000000u;
	}

	// The Dolby vendor-specific InfoFrame the SEVEN-G was found armed with
	// (2026-11-11), as the 31-byte 0x0080 payload: HB0 HB1 HB2, PB0 (checksum),
	// PB1..PB27. HB0 0x81 = vendor-specific InfoFrame, HB1 version 1, HB2 length
	// 27; PB1..PB3 = IEEE OUI 00:D0:46 (Dolby, least significant byte first);
	// PB4 = 0x02: Dolby Vision signal, low-latency bit clear. Whether this frame,
	// the HDMI-OUI frame of round 1 (which also engaged DV) or the device's Auto
	// mode is best is not settled; this is the one constant to change.
	inline void BuildDolbyVsif(unsigned char out[VSIF_BYTES])
	{
		for (int i = 0; i < VSIF_BYTES; i++) out[i] = 0;
		out[0] = 0x81; out[1] = 0x01; out[2] = 0x1B;
		out[4] = 0x46; out[5] = 0xD0; out[6] = 0x00;
		out[7] = 0x02;
		// CTA-861: header and payload bytes, checksum included, sum to 0 mod 256.
		unsigned int sum = 0;
		for (int i = 0; i < VSIF_BYTES; i++) if (i != 3) sum += out[i];
		out[3] = (unsigned char)((0x100 - (sum & 0xFF)) & 0xFF);
	}

	// CRC-32/MPEG-2: polynomial 0x04C11DB7, initial value 0xFFFFFFFF, no
	// reflection, no final XOR (the CRC ETSI GS CCM 001 specifies for the packet).
	inline unsigned int Crc32Mpeg2(const unsigned char* p, size_t n)
	{
		unsigned int c = 0xFFFFFFFFu;
		for (size_t i = 0; i < n; i++)
		{
			c ^= (unsigned int)p[i] << 24;
			for (int b = 0; b < 8; b++)
				c = (c & 0x80000000u) ? ((c << 1) ^ 0x04C11DB7u) : (c << 1);
		}
		return c;
	}

	namespace Detail
	{
		inline void Put16(unsigned char* p, int& at, unsigned int v)
		{
			p[at++] = (unsigned char)((v >> 8) & 0xFF);
			p[at++] = (unsigned char)(v & 0xFF);
		}
		inline void Put32(unsigned char* p, int& at, unsigned int v)
		{
			Put16(p, at, (v >> 16) & 0xFFFF);
			Put16(p, at, v & 0xFFFF);
		}
		// Extension block: 32-bit data length, level byte, data.
		inline void PutBlock(unsigned char* p, int& at, int level, const unsigned char* data, int n)
		{
			Put32(p, at, (unsigned int)n);
			p[at++] = (unsigned char)level;
			for (int i = 0; i < n; i++) p[at++] = data[i];
		}
		inline bool Invert3(const double m[3][3], double inv[3][3])
		{
			const double det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
							 - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
							 + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
			if (det == 0.0) return false;
			inv[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) / det;
			inv[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) / det;
			inv[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) / det;
			inv[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) / det;
			inv[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) / det;
			inv[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) / det;
			inv[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) / det;
			inv[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) / det;
			inv[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) / det;
			return true;
		}
	}

	// The packet's matrices as numbers: the limited packet's YCbCr-to-RGB matrix and offsets,
	// and the RGB-to-LMS matrix, of the container's packet (default P3-D65, the device's own).
	inline void YccToRgbMatrix(double m[3][3], double offset[3], int container = CONTAINER_P3_D65)
	{
		short s[9];
		unsigned int o[3];
		LimitedYccToRgb(container, s, o);
		for (int r = 0; r < 3; r++)
			for (int k = 0; k < 3; k++)
				m[r][k] = s[r * 3 + k] / 8192.0;
		for (int k = 0; k < 3; k++)
			offset[k] = o[k] / 268435456.0;	// 2^28
	}
	inline void RgbToLmsMatrix(double m[3][3], int container = CONTAINER_P3_D65)
	{
		short s[9];
		PacketRgbToLms(container, s);
		for (int r = 0; r < 3; r++)
			for (int k = 0; k < 3; k++)
				m[r][k] = s[r * 3 + k] / 16384.0;
	}

	// The 128-byte display-management packet for 0x007D (ETSI GS CCM 001 layout,
	// big-endian): 00 00 00, 16-bit body length, body, zero padding to byte 124,
	// CRC-32/MPEG-2 of bytes 0..123 in bytes 124..127. Body: two id bytes 0; the
	// YCbCr-to-RGB matrix and offsets; the RGB-to-LMS matrix; EOTF word 0xFFFF and
	// three zero parameters (10 bytes); bit depth 12, color space 0, chroma 1, full
	// range 1; source min PQ 0, max PQ 4095, diagonal 42; the block count and the
	// blocks: level 1 = min, max, average PQ (0, 4095, 1365); level 4 = 4095, 4095;
	// level 255 = run mode + 5 zero bytes, only when a run mode is given. With
	// RUN_MODE_DEFAULT the result is the device's default packet (the UART
	// document's Table-37 example). Any other run mode value is written as given.
	// fullRange: the full-range packet - the same bytes but for the YCbCr-to-RGB
	// matrix and offsets (FullRangeYccToRgb) and the CRC. The byte called "full
	// range" above stays 1: it is 1 in the device's own packet too.
	// container: the BT.2020 packet differs from the P3-D65 one in the YCbCr-to-RGB matrix
	// (LimitedYccToRgb / FullRangeYccToRgb with BT.2020's Kr, Kb), the RGB-to-LMS matrix
	// (kRgbToLms2020) and the CRC; offsets, EOTF, the source fields and the blocks are the
	// same. With the defaults (P3-D65) the bytes are the device's own, as before.
	inline void BuildMetadataPacket(int runMode, unsigned char out[PACKET_BYTES], bool fullRange = false,
		int container = CONTAINER_P3_D65)
	{
		short ycc[9], lms[9];
		unsigned int yccOff[3];
		if (fullRange)
			FullRangeYccToRgb(ycc, yccOff, container);
		else
			LimitedYccToRgb(container, ycc, yccOff);
		PacketRgbToLms(container, lms);
		for (int i = 0; i < PACKET_BYTES; i++) out[i] = 0;
		int at = 5;							// body starts after 00 00 00 + length
		Detail::Put16(out, at, 0);			// two id bytes
		for (int i = 0; i < 9; i++) Detail::Put16(out, at, (unsigned short)ycc[i]);
		for (int i = 0; i < 3; i++) Detail::Put32(out, at, yccOff[i]);
		for (int i = 0; i < 9; i++) Detail::Put16(out, at, (unsigned short)lms[i]);
		Detail::Put16(out, at, 0xFFFF);		// EOTF
		Detail::Put16(out, at, 0);
		Detail::Put16(out, at, 0);
		Detail::Put32(out, at, 0);
		out[at++] = 12;						// bit depth
		out[at++] = 0;						// color space
		out[at++] = 1;						// chroma
		out[at++] = 1;						// full range
		Detail::Put16(out, at, 0);			// source min PQ
		Detail::Put16(out, at, 4095);		// source max PQ
		Detail::Put16(out, at, 42);			// source diagonal
		const bool withRunMode = (runMode != RUN_MODE_DEFAULT);
		out[at++] = (unsigned char)(withRunMode ? 3 : 2);
		const unsigned char level1[6] = { 0x00, 0x00, 0x0F, 0xFF, 0x05, 0x55 };	// 0, 4095, 1365
		const unsigned char level4[4] = { 0x0F, 0xFF, 0x0F, 0xFF };				// 4095, 4095
		Detail::PutBlock(out, at, 1, level1, 6);
		Detail::PutBlock(out, at, 4, level4, 4);
		if (withRunMode)
		{
			const unsigned char level255[6] = { (unsigned char)runMode, 0, 0, 0, 0, 0 };
			Detail::PutBlock(out, at, 255, level255, 6);
		}
		int lenAt = 3;
		Detail::Put16(out, lenAt, (unsigned int)(at - 5));
		const unsigned int crc = Crc32Mpeg2(out, PACKET_CRC_OFFSET);
		int crcAt = PACKET_CRC_OFFSET;
		Detail::Put32(out, crcAt, crc);
	}

	// The R'G'B' signal (each 0..1, the PQ-coded signal the display should
	// receive) as 12-bit Y, Cb, Cr: the inverse of the packet's YCbCr-to-RGB
	// matrix, plus its offsets, scaled by 4096 and rounded to nearest, clamped to
	// 0..4095. A channel that is not a number is taken as 0. The packet is the limited
	// one of the container (the signal is in that container's primaries; default P3-D65).
	inline void SignalToYcc12(const double rgb[3], int ycc12[3], int container = CONTAINER_P3_D65)
	{
		double m[3][3], off[3], inv[3][3];
		YccToRgbMatrix(m, off, container);
		Detail::Invert3(m, inv);			// both packets' matrices are invertible (T55)
		double in[3];
		for (int k = 0; k < 3; k++) in[k] = (rgb[k] == rgb[k]) ? rgb[k] : 0.0;
		for (int r = 0; r < 3; r++)
		{
			const double v = (inv[r][0] * in[0] + inv[r][1] * in[1] + inv[r][2] * in[2] + off[r]) * 4096.0;
			double q = floor(v + 0.5);
			if (!(q >= 0.0)) q = 0.0;
			if (q > 4095.0) q = 4095.0;
			ycc12[r] = (int)q;
		}
	}

	// The two tunnel pixels of the device's DV HDR triplet mode, measured at the
	// rig: byte 1 = chroma high 8 bits (128 neutral), byte 2 = luma high 8 bits
	// (2026-11-11: the even pixel carries Cb - a raised byte 1 drew blue - the odd
	// pixel Cr, which drew red); byte 3 = chroma low 4 bits in the HIGH nibble,
	// luma low 4 bits in the low nibble.
	// Measured bit by bit on 2026-11-19 (bench traces/srcrange/byte3-p2.txt,
	// neutral gray, byte 3 varied): the high nibble tints the picture and leaves
	// the luminance alone (on the even pixel toward blue = Cb, on the odd pixel
	// toward red = Cr); the low nibble raises the luminance 4% with no tint.
	// With this layout (nibble-n1.txt, and the HCFR run SEVEN-DV-diag5-orig.chc)
	// all 13 colors read within 0.4% of ColourSpace (white at 50%: 1.0%), xy
	// within 0.0005; the other order was 1.8 - 2.6% off on yellow and blue.
	// History: from 2026-11-17 (commit 29ecd35a, "R12") to 2026-11-19 the luma
	// bits went in the high nibble. That conclusion was wrong. It rested on the
	// 11-17 12:01 run, which read 8 - 22% off with this layout because the
	// generator's cat-0x70 setting was ON ("HDR preset 1" in the bench notes,
	// "BT.2020" in HCFR's settings dialog, which had sent HEX70NUM1 at 11:53).
	// With it on, the same bytes read green 39.1, red 13.2, blue 4.36 and
	// yellow xy .434/.537 - the 11-17 figures to 1% - and with it off 49.7 /
	// 12.1 / 3.65 / .417/.550 (hdrpreset-h1.txt).
	// Values are clamped to 0..4095 first.
	inline void TunnelPixels(const int ycc12[3], unsigned char even[3], unsigned char odd[3])
	{
		int v[3];
		for (int k = 0; k < 3; k++) v[k] = ycc12[k] < 0 ? 0 : (ycc12[k] > 4095 ? 4095 : ycc12[k]);
		const int y = v[0], cb = v[1], cr = v[2];
		even[0] = (unsigned char)(cb >> 4);
		even[1] = (unsigned char)(y >> 4);
		even[2] = (unsigned char)(((cb & 15) << 4) | (y & 15));
		odd[0]  = (unsigned char)(cr >> 4);
		odd[1]  = (unsigned char)(y >> 4);
		odd[2]  = (unsigned char)(((cr & 15) << 4) | (y & 15));
	}

	// The inverse of TunnelPixels: false when the two pixels disagree on luma.
	inline bool Ycc12FromTunnelPixels(const unsigned char even[3], const unsigned char odd[3], int ycc12[3])
	{
		const int yEven = (even[1] << 4) | (even[2] & 15);
		const int yOdd  = (odd[1] << 4) | (odd[2] & 15);
		ycc12[0] = yEven;
		ycc12[1] = (even[0] << 4) | (even[2] >> 4);
		ycc12[2] = (odd[0] << 4) | (odd[2] >> 4);
		return yEven == yOdd;
	}

	// One patch: signal -> the even and odd tunnel pixels, for the container's limited packet.
	inline void EncodePatch(const double rgb[3], unsigned char even[3], unsigned char odd[3],
		int container = CONTAINER_P3_D65)
	{
		int ycc[3];
		SignalToYcc12(rgb, ycc, container);
		TunnelPixels(ycc, even, odd);
	}

	// Full-range R'G'B' codes (0..255, or 0..1023 when bits is 10) as 12-bit Y'CbCr for the
	// full-range packet: R', G', B' = code / 255 (or / 1023); Y' = Kr R' + Kg G' + Kb B',
	// Cb' = (B' - Y') / (2(1 - Kb)), Cr' = (R' - Y') / (2(1 - Kr)) with the container's Kr, Kb
	// (BT.709's for P3-D65, the default; BT.2020's); quantized as ITU-R BT.2100 quantizes
	// full-range signals at 12 bits: Y = round(4095 Y'), Cb = round(2048 + 4095 Cb'), Cr =
	// round(2048 + 4095 Cr'), each clamped to 0..4095. Full black is 0, 2048, 2048; 8-bit gray
	// 128 is Y 2056.
	inline void FullRangeCodeToYcc12(const int code[3], int bits, int ycc12[3], int container = CONTAINER_P3_D65)
	{
		const double top = (bits > 8) ? 1023.0 : 255.0;
		const double r = code[0] / top, g = code[1] / top, b = code[2] / top;
		double kr, kb;
		ContainerKrKb(container, &kr, &kb);
		const double kg = 1.0 - kr - kb;
		const double y = kr * r + kg * g + kb * b;
		const double v[3] = {
			4095.0 * y,
			2048.0 + 4095.0 * (b - y) / (2.0 * (1.0 - kb)),
			2048.0 + 4095.0 * (r - y) / (2.0 * (1.0 - kr)) };
		for (int k = 0; k < 3; k++)
		{
			double q = floor(v[k] + 0.5);
			if (!(q >= 0.0)) q = 0.0;
			if (q > 4095.0) q = 4095.0;
			ycc12[k] = (int)q;
		}
	}

	// One full-range patch: codes -> the even and odd tunnel pixels, for the container's
	// full-range packet.
	inline void EncodeFullRangePatch(const int code[3], int bits, unsigned char even[3], unsigned char odd[3],
		int container = CONTAINER_P3_D65)
	{
		int ycc[3];
		FullRangeCodeToYcc12(code, bits, ycc, container);
		TunnelPixels(ycc, even, odd);
	}

	// The signal a video-range code stands for, the way the PGenerator DV path
	// maps HCFR's stimulus: (code - 16) / 219 at 8 bits, (code - 64) / 876 at 10.
	// Not clamped: the encoder clamps.
	inline double SignalFromVideoCode(int code, int bits)
	{
		const int shift = (bits > 8) ? bits - 8 : 0;
		return (double)(code - (16 << shift)) / (double)(219 << shift);
	}

	// The SEVEN-G UART frame (UART document, "Command format"): AA 00 00 LEN 00 00
	// 00 KWlo KWhi data CKSUM, LEN = 5 + data length, CKSUM = two's complement of
	// the byte sum. Returns the frame length, or -1 when the data does not fit the
	// one-byte LEN or the output buffer.
	inline int MurideoFrame(int keyword, const unsigned char* data, int n, unsigned char* out, int outSize)
	{
		if (n < 0 || 5 + n > 255 || 10 + n > outSize) return -1;
		int at = 0;
		out[at++] = 0xAA; out[at++] = 0x00; out[at++] = 0x00;
		out[at++] = (unsigned char)(5 + n);
		out[at++] = 0x00; out[at++] = 0x00; out[at++] = 0x00;
		out[at++] = (unsigned char)(keyword & 0xFF);
		out[at++] = (unsigned char)((keyword >> 8) & 0xFF);
		for (int i = 0; i < n; i++) out[at++] = data[i];
		unsigned int sum = 0;
		for (int i = 0; i < at; i++) sum += out[i];
		out[at] = (unsigned char)((0x100 - (sum & 0xFF)) & 0xFF);
		return at + 1;
	}

	// The device's reply to a read command in a received byte stream: AB 00 00 LEN
	// 00 00 00 KWlo KWhi data CKSUM with a valid checksum, keyword = the read
	// keyword (0x80xx). Other frames (acknowledgments, AB .. FF FF ..) and stray
	// bytes (the CR LF the device sends first on a new connection) are skipped.
	// Returns true with the data's offset and length.
	inline bool MurideoFindReply(const unsigned char* b, int n, int keyword, int* dataAt, int* dataLen)
	{
		for (int i = 0; i + 10 <= n; i++)
		{
			if (b[i] != 0xAB || b[i + 1] != 0 || b[i + 2] != 0) continue;
			const int len = b[i + 3];
			const int total = len + 5;
			if (len < 5 || i + total > n) continue;
			unsigned int sum = 0;
			for (int k = 0; k < total; k++) sum += b[i + k];
			if ((sum & 0xFF) != 0) continue;
			if (b[i + 7] == (keyword & 0xFF) && b[i + 8] == ((keyword >> 8) & 0xFF))
			{
				*dataAt = i + 9;
				*dataLen = len - 5;
				return true;
			}
			i += total - 1;				// a whole other frame: skip past it
		}
		return false;
	}

	// The acknowledgment of a set command in a received byte stream: AB 00 00 08 00 00 00
	// FF FF KWlo KWhi status CKSUM (as the SEVEN-G sends them, sevengdv2 log 2026-11-11;
	// the SIX-G document's Table-3: 0 executed, 1 checksum error, 2 invalid command, 3
	// failed to execute, 4 invalid in the current mode). Returns the status, or -1 when no
	// valid acknowledgment for this keyword is there.
	inline int MurideoFindAck(const unsigned char* b, int n, int keyword)
	{
		for (int i = 0; i + 13 <= n; i++)
		{
			if (b[i] != 0xAB || b[i + 1] != 0 || b[i + 2] != 0 || b[i + 3] != 8) continue;
			unsigned int sum = 0;
			for (int k = 0; k < 13; k++) sum += b[i + k];
			if ((sum & 0xFF) != 0) continue;
			if (b[i + 7] == 0xFF && b[i + 8] == 0xFF && b[i + 9] == (keyword & 0xFF) && b[i + 10] == ((keyword >> 8) & 0xFF))
				return b[i + 11];
		}
		return -1;
	}

	// The pattern select that puts the SEVEN-G's patch window back on screen: keyword 0x0062
	// (the generator's pattern category 0x62) with data 1A 00 - pattern 26, second byte 0, the
	// generator's RGB-triplet patch window, the value the device reports (VIDEOGEN ...
	// HEX62NUM26) whenever patches are showing. An acknowledged 0x007C Dolby Vision patch does
	// not take the screen back from a built-in pattern; this does. Measured on the SEVEN-G
	// 2026-11-20 (bench traces/srcrange/pattern-s4.txt, seveng_patternsel.py): with built-in
	// pattern 29 up and Dolby Vision engaged, two acknowledged 0x007C white patches read 0.000
	// cd/m2; after the frame AA 00 00 07 00 00 00 62 00 1A 00 D3 (acknowledged AB 00 00 08 00 00
	// 00 FF FF 62 00 00 ED, followed on the same connection by the status frame 62 80 1A 00) the
	// patch read 89.7, then 92.4 cd/m2. Another calibration program's traffic to the same
	// generator (bench traces/cs-seveng.decoded.txt) sends it after every 0x007C patch, its
	// acknowledgment 47 - 111 ms after the send. SEVEN-G only: the SIX-G's pattern ids are not
	// known to match, and nothing was measured on one.
	enum { PATTERN_SELECT_KEYWORD = 0x0062, PATTERN_SELECT_BYTES = 2, PATTERN_SELECT_FRAME_BYTES = 12 };
	static const unsigned char kPatchWindowPattern[PATTERN_SELECT_BYTES] = { 0x1A, 0x00 };
	inline int MurideoPatchWindowSelectFrame(unsigned char out[PATTERN_SELECT_FRAME_BYTES])
	{
		return MurideoFrame(PATTERN_SELECT_KEYWORD, kPatchWindowPattern, PATTERN_SELECT_BYTES, out, PATTERN_SELECT_FRAME_BYTES);
	}

	// The black of HCFR's patch range in a Murideo 0x008C frame whose depth byte is d (0 = 8,
	// 1 = 10, 2 = 12 bit): code 0 for a 0 - 255 page; for 16 - 235, video black 16 at the
	// frame's depth (64 at 10 bits, 256 at 12) - at 8 and 10 bits the code PiPercentToCode
	// gives a 0% patch, so the black is the one a sweep's own 0% patch would be. Used for the
	// black a settings Apply and "Patterns off" leave up (rig 2026-11-19 11:20:07: the Apply
	// black went out as code 0 with HCFR's patch range at 16 - 235).
	inline int MurideoBlackCode(bool limitedRange, int depthByte)
	{
		if (!limitedRange) return 0;
		return (depthByte == 2) ? 256 : (depthByte == 1) ? 64 : 16;
	}

	// True when a device holds exactly what HCFR arms: VSIF mode User, the Dolby VSIF and
	// one of HCFR's twelve run-mode packets - three run modes, video-range or full-range,
	// P3-D65 or BT.2020 container. Such a device was left engaged by an earlier session, so
	// what it holds now is not what to put back. HcfrArmedMode also says which packet it is:
	// its run mode, whether it is the full-range one and its container (each left as it was
	// when the state is not HCFR's) - what the settings Apply compares the Dolby Vision choice
	// with (DvApplyActionFor).
	inline bool HcfrArmedMode(int vsifMode, const unsigned char vsif[VSIF_BYTES], const unsigned char meta[PACKET_BYTES],
		int* runMode, bool* fullRange, int* container = NULL)
	{
		if (vsifMode != 1) return false;
		unsigned char v[VSIF_BYTES];
		BuildDolbyVsif(v);
		for (int i = 0; i < VSIF_BYTES; i++) if (v[i] != vsif[i]) return false;
		const int modes[3] = { RUN_MODE_PERCEPTUAL, RUN_MODE_ABSOLUTE, RUN_MODE_RELATIVE };
		for (int c = 0; c < CONTAINER_COUNT; c++)
			for (int full = 0; full < 2; full++)
				for (int m = 0; m < 3; m++)
				{
					unsigned char p[PACKET_BYTES];
					BuildMetadataPacket(modes[m], p, full != 0, c);
					int i = 0;
					while (i < PACKET_BYTES && p[i] == meta[i]) i++;
					if (i == PACKET_BYTES)
					{
						if (runMode) *runMode = modes[m];
						if (fullRange) *fullRange = (full != 0);
						if (container) *container = c;
						return true;
					}
				}
		return false;
	}
	inline bool IsHcfrArmedState(int vsifMode, const unsigned char vsif[VSIF_BYTES], const unsigned char meta[PACKET_BYTES])
	{
		return HcfrArmedMode(vsifMode, vsif, meta, NULL, NULL, NULL);
	}

	// R8: a state found before the first engage that is itself Dolby Vision ON - VSIF mode
	// User (1) sending the Dolby VSIF - whatever metadata it holds. Putting it back would turn
	// Dolby Vision back on at "Off" (rig 2026-11-17 14:56: the found record held 7F 01 and the
	// Dolby VSIF, so Off sent "7F 00 01"). Mode Auto or Stop, or another VSIF, is not DV on.
	inline bool FoundStateIsDolbyVisionOn(int vsifMode, const unsigned char vsif[VSIF_BYTES])
	{
		if (vsifMode != 1) return false;
		unsigned char v[VSIF_BYTES];
		BuildDolbyVsif(v);
		for (int i = 0; i < VSIF_BYTES; i++) if (v[i] != vsif[i]) return false;
		return true;
	}

	// What such a found state is put back as, so that Off ends with Dolby Vision really off:
	// VSIF mode Auto (0, the device's own state after a reboot, UART Table-38) and the
	// device's default metadata block (no run-mode block). The VSIF itself is left as found:
	// in Auto the device does not send the user VSIF.
	inline void DolbyVisionOffFoundState(unsigned char* vsifMode, unsigned char meta[PACKET_BYTES])
	{
		*vsifMode = 0;
		BuildMetadataPacket(RUN_MODE_DEFAULT, meta);
	}

	// ---- The Murideo settings dialog's Apply (Kyle, 2026-11-20) ----
	// Two independent halves. WHAT IS SENT: each item the dialog shows that differs from what
	// the generator holds NOW, read at the Apply - not what the dialog opened with and not the
	// stored setting: the generator can be changed outside HCFR (its own web page, its front
	// panel, another program). WHAT IS STORED: every item the dialog shows, at every successful
	// Apply, whether it had to be sent or not. Rig 2026-11-20 11:05 (DeviceTranscript.log):
	// MuriDolbyVision=1 was stored, the dialog opened on "Verify / Absolute", the generator was
	// not in Dolby Vision; an Apply with a timing change sent the timing and a black and nothing
	// about Dolby Vision, because the choice equaled the one the dialog opened with. So the
	// stored value is an input to neither decision.
	//
	// One output item (timing, color format + range, cat 0x70, cat 0x6F, bit depth). shown: the
	// dialog's value, or APPLY_ITEM_UNCHANGED for "(unchanged)" - the user chose not to touch the
	// item, so it is neither sent nor stored. device: the value read at this Apply, or
	// APPLY_ITEM_UNREADABLE when the device did not report it - agreement cannot be
	// established, so a shown value is sent.
	enum { APPLY_ITEM_UNCHANGED = -1, APPLY_ITEM_UNREADABLE = -1 };
	inline bool ApplyItemSends(int shown, int device)
	{
		return shown >= 0 && (device < 0 || shown != device);
	}
	// Stored when the dialog shows it and the device is known to hold it: sent and taken
	// (landed), or read equal at this Apply. After a successful Apply every item that sends has
	// landed, so every shown item is stored; after a failed one exactly those the device holds -
	// an item whose send failed, or that was never reached after an earlier failure, is not.
	inline bool ApplyItemStores(int shown, int device, bool landed)
	{
		return shown >= 0 && (landed || (device >= 0 && device == shown));
	}

	// The Dolby Vision choice (setting, the dialog's index). device: what the reads 0x807F /
	// 0x8080 / 0x807D found - DV_DEVICE_ARMED with HCFR's state in deviceRunMode /
	// deviceFullRange / deviceContainer (HcfrArmedMode), DV_DEVICE_NOT_ARMED, or
	// DV_DEVICE_UNREADABLE (a read got no reply, or none was made - DvApplyNeedsRead).
	// fullRange, container: the packet the choice would send (HCFR's patch range at 0 - 255;
	// the reference's container). hcfrRecord: HCFR has state for the device - engaged this
	// session, or a found state in memory or in the INI.
	//   choice engages, device armed in that run mode, range and container -> DV_APPLY_CONFIRM:
	//     nothing is armed (the cat 0x70 / 0x6F check still runs)
	//   choice engages, device not armed, or armed in another mode, range or container ->
	//     DV_APPLY_ENGAGE
	//   choice Off, HCFR has a record, or the device holds HCFR's armed state -> DV_APPLY_OFF
	//   choice Off, nothing of HCFR's on the device -> DV_APPLY_NOTHING
	//   choice Off, no record, and a read got no reply -> DV_APPLY_NOTHING: there is nothing of
	//     HCFR's to undo, and the Apply goes on to the output settings - a device that does not
	//     implement the reads (older firmware, possibly the SIX-G) could otherwise never apply
	//     anything (Kyle, 2026-12-09)
	//   choice engages, a read got no reply -> DV_APPLY_NO_REPLY: nothing is sent, the device's
	//     state is not known
	enum { DV_DEVICE_UNREADABLE = -1, DV_DEVICE_NOT_ARMED = 0, DV_DEVICE_ARMED = 1 };
	enum { DV_APPLY_NOTHING = 0, DV_APPLY_CONFIRM, DV_APPLY_ENGAGE, DV_APPLY_OFF, DV_APPLY_NO_REPLY };
	// An Off with a record takes the Off path whatever the device holds, so it reads nothing.
	inline bool DvApplyNeedsRead(int setting, bool hcfrRecord)
	{
		return SettingEngages(setting) || !hcfrRecord;
	}
	inline int DvApplyActionFor(int setting, bool fullRange, int container, int device, int deviceRunMode,
		bool deviceFullRange, int deviceContainer, bool hcfrRecord)
	{
		if (!SettingEngages(setting))
		{
			if (hcfrRecord || device == DV_DEVICE_ARMED) return DV_APPLY_OFF;
			return DV_APPLY_NOTHING;		// not armed, or not readable with no record of HCFR's
		}
		if (device == DV_DEVICE_ARMED)
			return (deviceRunMode == RunModeForSetting(setting) && deviceFullRange == fullRange
					&& deviceContainer == container) ? DV_APPLY_CONFIRM : DV_APPLY_ENGAGE;
		return (device == DV_DEVICE_NOT_ARMED) ? DV_APPLY_ENGAGE : DV_APPLY_NO_REPLY;
	}

	// The SETs that put a found state back at Off, in this order, each one acknowledged like
	// every other DV SET: the metadata block, then - only when the whole state was recorded -
	// the VSIF, then the VSIF mode. restoreAll false is a device found holding HCFR's own armed
	// state with no record of what it had before: the R8 rule, VSIF mode Auto plus the default
	// metadata block (DolbyVisionOffFoundState), the VSIF left as it is. The default packet goes
	// back BEFORE the VSIF mode (rig 2026-11-19 10:53:43, real-gen3-r8: such an Off sent only
	// 0x007F 00 and the black, leaving HCFR's packet on the device). Returns the count.
	enum { RESTORE_MAX_SETS = 3 };
	inline int RestoreKeywords(bool restoreAll, int kw[RESTORE_MAX_SETS])
	{
		int n = 0;
		kw[n++] = 0x007D;
		if (restoreAll) kw[n++] = 0x0080;
		kw[n++] = 0x007F;
		return n;
	}

	// The whole restore, in this order: the SETs above (RestoreKeywords), then the normal-mode
	// black (RESTORE_STEP_NORMAL_BLACK), then - each when it was recorded and is not 0 - the
	// generator's HDR mode (cat 0x6F) and its cat-0x70 setting found before the first engage,
	// cat 0x70 LAST. The black must not come before either: measured 2026-11-19 16:10:36 (bench
	// traces/real-gen5-bt2020/transcript.log), an Off sent 0x007D, 0x0080, 0x007F, then
	// HEX70NUM1 (the found BT.2020 setting, HTTP 200), then the black 0x008C; the device's status
	// read 360 ms later showed HEX70NUM0 - the black's frame had switched the setting off again.
	// Whether the black resets cat 0x6F the same way was not measured; it goes after the black
	// all the same. Cat 0x6F before cat 0x70: that the black undoes cat 0x70 is the one measured
	// interaction, and nothing shows that a cat-0x6F command leaves cat 0x70 alone (on the rig
	// 2026-11-19 14:57-15:00, hdrpreset-m1.txt, HEX6fNUM1 / 2 / 3 left HEX70NUM0 at 0, which
	// says nothing about a 1), so cat 0x70 is the last command of the restore - the reverse of
	// the engage, which sets cat 0x70 to 0 first. Returns the count.
	enum { RESTORE_STEP_NORMAL_BLACK = -1, RESTORE_MAX_STEPS = RESTORE_MAX_SETS + 3 };
	inline int RestoreSteps(bool restoreAll, int foundGamut, int foundHdr, int step[RESTORE_MAX_STEPS])
	{
		int n = RestoreKeywords(restoreAll, step);
		step[n++] = RESTORE_STEP_NORMAL_BLACK;
		if (foundHdr > 0) step[n++] = 0x006F;
		if (foundGamut > 0) step[n++] = 0x0070;
		return n;
	}

	// The Dolby Vision black at the end of a run (GDIGenerator.cpp, CGDIGenerator_MuriDvOnRelease),
	// as the normal Murideo run-end black (MuriRunEndBlack) and the DVDO's do it (Kyle,
	// 2026-12-09): a black that did not go out - the device could not be reached, or the write
	// failed - gets one reopen of the link and one more black; when that one does not go out
	// either, the run's end reports it. A black that went out is done whatever the device
	// answered: acknowledged, refused (the caller then restores) or not acknowledged.
	// attempt: 0 for the first black, 1 for the one after the reopen. wentOut: the device was
	// reached and the black's frames were sent. canReopen: there is a handle to replace (serial);
	// the network transport is connectionless, so there a black that did not go out is reported
	// at once, as on the normal path.
	enum { DV_END_BLACK_DONE = 0, DV_END_BLACK_RETRY, DV_END_BLACK_NOT_SENT };
	inline int DvEndBlackStep(int attempt, bool wentOut, bool canReopen)
	{
		if (wentOut) return DV_END_BLACK_DONE;
		return (attempt == 0 && canReopen) ? DV_END_BLACK_RETRY : DV_END_BLACK_NOT_SENT;
	}

	// Bytes <-> upper-case hex, for the found state kept in the INI. out needs 2n + 1 chars.
	inline void BytesToHex(const unsigned char* b, int n, char* out)
	{
		static const char h[] = "0123456789ABCDEF";
		for (int i = 0; i < n; i++) { out[2 * i] = h[b[i] >> 4]; out[2 * i + 1] = h[b[i] & 15]; }
		out[2 * n] = 0;
	}
	// Exactly 2n hex digits and nothing else, or false.
	inline bool HexToBytes(const char* s, unsigned char* b, int n)
	{
		for (int i = 0; i < 2 * n; i++)
		{
			const char c = s[i];
			int v;
			if (c >= '0' && c <= '9') v = c - '0';
			else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
			else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
			else return false;
			if (i & 1) b[i / 2] = (unsigned char)(b[i / 2] | v); else b[i / 2] = (unsigned char)(v << 4);
		}
		return s[2 * n] == 0;
	}

	// The found state as GDIGenerator.cpp keeps it in the INI (MuriDvFound_<device>), as
	// upper-case hex: VSIF mode, the VSIF, the metadata packet, then two bytes - the generator's
	// cat-0x70 setting (0 = BT.709, 1 = BT.2020; the settings dialog's "Color space") and its
	// cat-0x6F HDR mode (0 = SDR; the dialog's "Dynamic range") found before the first engage,
	// each 0xFF when it was not recorded. Dolby Vision needs both at 0 (rig 2026-11-19, bench
	// traces/srcrange/hdrpreset-h1.txt for cat 0x70, hdrpreset-m1.txt for cat 0x6F); the engage
	// sets them there and Off puts the recorded values back. Records written by earlier builds
	// are shorter and read with the missing fields not recorded, so Off leaves those settings
	// alone: round 3's (FOUND_RECORD_V2_BYTES, 322 hex digits) has the cat-0x70 byte and no
	// HDR mode; the one before (FOUND_RECORD_V1_BYTES, 320 digits) has neither.
	enum { FOUND_RECORD_V1_BYTES = 1 + VSIF_BYTES + PACKET_BYTES, FOUND_RECORD_V2_BYTES = FOUND_RECORD_V1_BYTES + 1,
		   FOUND_RECORD_BYTES = FOUND_RECORD_V2_BYTES + 1 };
	enum { FOUND_GAMUT_NOT_RECORDED = -1, FOUND_HDR_NOT_RECORDED = -1 };
	inline void FoundRecordToHex(unsigned char mode, const unsigned char vsif[VSIF_BYTES],
		const unsigned char meta[PACKET_BYTES], int gamut, int hdr, char out[2 * FOUND_RECORD_BYTES + 1])
	{
		unsigned char all[FOUND_RECORD_BYTES];
		all[0] = mode;
		for (int i = 0; i < VSIF_BYTES; i++) all[1 + i] = vsif[i];
		for (int i = 0; i < PACKET_BYTES; i++) all[1 + VSIF_BYTES + i] = meta[i];
		all[FOUND_RECORD_V1_BYTES] = (unsigned char)((gamut >= 0 && gamut < 0xFF) ? gamut : 0xFF);
		all[FOUND_RECORD_V2_BYTES] = (unsigned char)((hdr >= 0 && hdr < 0xFF) ? hdr : 0xFF);
		BytesToHex(all, FOUND_RECORD_BYTES, out);
	}
	// Any of the three lengths of record, exactly; anything else is false and leaves the
	// outputs alone.
	inline bool FoundRecordFromHex(const char* s, unsigned char* mode, unsigned char vsif[VSIF_BYTES],
		unsigned char meta[PACKET_BYTES], int* gamut, int* hdr)
	{
		unsigned char all[FOUND_RECORD_BYTES];
		int g = FOUND_GAMUT_NOT_RECORDED, h = FOUND_HDR_NOT_RECORDED;
		if (HexToBytes(s, all, FOUND_RECORD_BYTES))
		{
			if (all[FOUND_RECORD_V1_BYTES] != 0xFF) g = all[FOUND_RECORD_V1_BYTES];
			if (all[FOUND_RECORD_V2_BYTES] != 0xFF) h = all[FOUND_RECORD_V2_BYTES];
		}
		else if (HexToBytes(s, all, FOUND_RECORD_V2_BYTES))
		{
			if (all[FOUND_RECORD_V1_BYTES] != 0xFF) g = all[FOUND_RECORD_V1_BYTES];
		}
		else if (!HexToBytes(s, all, FOUND_RECORD_V1_BYTES))
			return false;
		*mode = all[0];
		for (int i = 0; i < VSIF_BYTES; i++) vsif[i] = all[1 + i];
		for (int i = 0; i < PACKET_BYTES; i++) meta[i] = all[1 + VSIF_BYTES + i];
		*gamut = g;
		*hdr = h;
		return true;
	}
}

#endif // DOLBYVISIONTUNNEL_H_INCLUDED
