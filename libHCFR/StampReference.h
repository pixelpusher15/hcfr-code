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

// StampReference.h: a reading takes its reference from its own wire stamp.
//
// A reading whose wire stamp (WireSetup.h) says realDrive - the generator put
// exactly the stored stimulus on the screen, and nothing else reached it during
// the read - carries the facts its reference is made from: which RGB was sent,
// and on which encoding. This module is the reader's rule for such a reading,
// written for every page that judges a single reading on its own (the free
// measures page first). It knows nothing about any page:
//
//   1. The decision (DecideStamp / ResolveReadingStamp). A reading is stamped
//      only when its stamp says realDrive. A stimulus alone proves nothing: the
//      measuring code stores one for every read, including the placeholders it
//      records when nothing was displayed (a 50.196% gray for a single measure,
//      0.5% for a continuous one), and those carry realDrive false.
//        STAMP_NONE   no stamp, no stimulus, realDrive false, or a colored
//                     stamp whose codes cannot be decoded. The caller keeps
//                     whatever it did for a reading with no stamp.
//        STAMP_GRAY   realDrive and R = G = B (on the stimulus). The level is
//                     ReadingGrayProp's (Color.h); drive[] holds it too when
//                     it can be decoded.
//        STAMP_COLOR  realDrive, unequal channels, and every channel's drive
//                     decoded.
//      ResolveReadingStamp also applies the transfer-function gate below.
//
//   2. The drive (StampDriveProportions). Each channel's level as a 0..1
//      proportion of the signal range, decoded on the stamp's OWN encoding,
//      never on the current settings: a code goes through WireCodeToProp
//      (Color.h) with the stamp's wireBits and encodingRange, exactly as
//      ReadingWireGrayProp places a gray. A stamp with no codes at all (madVR
//      and Chromecast take a 0..1 fraction and quantize themselves) gives
//      stimulus / 100. Codes present but not decodable (bits or range unknown,
//      or a channel's code missing) give no drive.
//
//   3. The reference (StampedDriveReference), SDR and PQ. Each channel's drive
//      goes through the configured SDR transfer function, then the RGB is
//      placed in the color space with SetRGBValue - the last two steps of
//      CMeasure::GetRefProfileSat (Measure.cpp), the display-profile path,
//      which builds a reference from a drive percent the same way:
//        drive <= 0 -> 0, drive >= 1 -> 1 (the profile path's clamp; a
//        super-white code is judged as white);
//        modes 0-3 (power law)      drive ^ gamma;
//        modes 4, 6, 99 (BT.1886, L*, sRGB)
//                                   getL_EOTF ( drive, white, black, gammaRel,
//                                   split, mode ), the existing curves;
//        then CColor::SetRGBValue ( rgb, colorSpace ).
//      The result is relative XYZ with the color space's white at Y = 1, the
//      same convention as CColorReference::GetRed() and the primaries
//      references: 100% red is the standard's red primary at its luminance
//      share of white.
//      The profile path's earlier steps (2.22 linearize, inner/transport round
//      trip, re-encode and snap to the CURRENT grid) are not applied: they
//      model a patch generated from a percent, and a stamped reading already
//      says which codes went out. Its power-law branch applies neither the
//      gray scale's offset nor black compensation (mode 1), and neither does
//      this one.
//      PQ (mode 5): the forward half of the HDR pages' own decode
//      (CMeasure::GetRefSat and GetRefCC24Sat's raw-wire branch, Measure.cpp):
//      each channel's drive, clamped to [0, 1], goes through
//        getL_EOTF ( drive, white, black, gammaRel, split, 5, diffuseL,
//                    masterMinL, masterMaxL, targetMinL, targetMaxL,
//                    useToneMap, FALSE, targetSysGamma, BS, WS, WS1 ) / 100
//      - the SMPTE ST 2084 EOTF scaled by the diffuse-white setting, or with
//      useToneMap the ITU-R BT.2390 EETF on it, clipped at the target peak -
//      then SetRGBValue. The EOTF is called at drive 0 too, never skipped:
//      with tone mapping its black is the target black (targetMinL), which a
//      zero channel of every primary and secondary carries on the pages. A
//      drive above 1 is clamped to 1: getL_EOTF answers 10000 cd/m2, past the
//      target clip, for any PQ signal above 1. The result is the HDR pages'
//      internal convention, 1.0 = 10000 cd/m2 (GetRefSat's); the caller
//      rescales it to its page's convention (CMeasure::GetHDRRefScale).
//
// The transfer-function gate (StampReferenceModeIsSdr, StampColorModeIsKnown):
// the stamped COLOR reference is defined for the SDR modes 0, 1, 2, 3, 4, 6
// and 99 (sRGB) and for PQ (5). Under PQ only a stamp whose codes say what
// went out is used: a stamp with no codes at all (madVR, Chromecast: a 0..1
// fraction the renderer quantizes and may map itself) gives no stamped color
// there. HLG (7) and the Dolby Vision curves (8, 9) have no stamped color.
// Outside SDR ResolveReadingStamp keeps a stamped GRAY whose stamp places its
// level (ReadingWireGrayProp, Color.h: equal codes on a decodable encoding, or
// no codes at all), in any chromaticity - the caller's gray branch decodes
// that level with the mode's own curve - keeps a stamped color with codes
// under PQ, and answers STAMP_NONE for everything else: a stamped color under
// HLG or Dolby Vision, a no-codes color under PQ, and a gray whose codes are
// unequal or cannot be decoded. For those the caller keeps its unstamped
// behavior.
//
// MFC-free; pure functions of their arguments.

#ifndef STAMPREFERENCE_H_INCLUDED
#define STAMPREFERENCE_H_INCLUDED

#include "Color.h"
#include "WireSetup.h"

enum StampKind
{
	STAMP_NONE  = 0,
	STAMP_GRAY  = 1,
	STAMP_COLOR = 2
};

struct StampDecision
{
	int    kind;		// StampKind
	bool   driveKnown;	// drive[] holds the decoded proportions
	double drive[3];	// R, G, B as 0..1 proportions of the signal range
						// (a super-white code decodes above 1); 0 when unknown

	StampDecision () : kind ( STAMP_NONE ), driveKnown ( false )
	{
		drive[0] = drive[1] = drive[2] = 0.0;
	}
};

// Every channel's drive from the stamp's own encoding (see 2 above). FALSE,
// drive untouched, when it cannot be decoded. Ignores realDrive.
bool StampDriveProportions ( const CColorWireSetup & setup, const double stimulus[3], double drive[3] );

// The decision from the stamp's facts. pSetup NULL: the reading has no stamp.
// pStimulus NULL: no stimulus. stimulus is RGB percent (0..100).
StampDecision DecideStamp ( const CColorWireSetup * pSetup, const double * pStimulus );

// True for the SDR transfer-function modes: 0, 1, 2, 3, 4, 6 and 99.
// eotfMode is m_GammaOffsetType, 99 under the sRGB standard.
bool StampReferenceModeIsSdr ( int eotfMode );

// True for the modes a stamped COLOR reference is defined for: the SDR modes
// and PQ (5). False for HLG (7), Dolby Vision (8, 9) and anything unknown.
bool StampColorModeIsKnown ( int eotfMode );

// The reader's rule for one reading: DecideStamp on its stamp and stimulus.
// Outside SDR (the gate above): a gray whose stamp places its level stays
// stamped in every mode, a color whose stamp carries codes stays stamped under
// PQ; anything else is STAMP_NONE.
StampDecision ResolveReadingStamp ( const CColor & aReading, int eotfMode );

// What the reference is built with. Every field is the caller's: nothing here
// reads a setting.
struct StampReferenceParams
{
	CColorReference colorSpace;	// the RGB basis: the color standard, or its
								// transport (ContainerTransportReference) for
								// UHDTV3 / UHDTV4. HDTVa / HDTVb / CC6 are
								// placed in Rec.709 by SetRGBValue itself.
	int    eotfMode;			// m_GammaOffsetType; 99 under the sRGB standard
	double gamma;				// the power law of modes 0-3
	CColor white;				// the gray scale's white and black, for
	CColor black;				// getL_EOTF (BT.1886 uses them)
	double gammaRel;			// BT.1886 relative gamma (m_GammaRel)
	double split;				// BT.1886 split (m_Split)
	// PQ (mode 5) only: the parameter set the HDR pages pass getL_EOTF, read
	// from the configuration by the caller (m_DiffuseL, m_MasterMinL,
	// m_MasterMaxL, m_TargetMinL, m_TargetMaxL, m_useToneMap,
	// m_TargetSysGamma, m_BT2390_BS, m_BT2390_WS, m_BT2390_WS1). The defaults
	// are getL_EOTF's own.
	double diffuseL;
	double masterMinL;
	double masterMaxL;
	double targetMinL;
	double targetMaxL;
	bool   useToneMap;			// BT.2390 tone mapping
	double targetSysGamma;
	double bt2390BS;
	double bt2390WS;
	double bt2390WS1;

	explicit StampReferenceParams ( const CColorReference & aColorSpace )
		: colorSpace ( aColorSpace ), eotfMode ( 0 ), gamma ( 2.22 ),
		  white ( noDataColor ), black ( noDataColor ), gammaRel ( 0.0 ), split ( 0.0 ),
		  diffuseL ( 94.37844 ), masterMinL ( 0.0 ), masterMaxL ( 4000.0 ),
		  targetMinL ( 0.0 ), targetMaxL ( 700.0 ), useToneMap ( false ),
		  targetSysGamma ( 1.2 ), bt2390BS ( 1.0 ), bt2390WS ( 0.0 ), bt2390WS1 ( 1.1 ) {}
};

// The reference for a drive (see 3 above). FALSE, *pRef untouched, when
// p.eotfMode is not one StampColorModeIsKnown accepts or drive holds a
// non-finite value. SDR: white at Y = 1. PQ: 1.0 = 10000 cd/m2.
bool StampedDriveReference ( const double drive[3], const StampReferenceParams & p, CColor * pRef );

// The free-measures rule (CMeasure::GetFreeMeasureReference, Measure.cpp):
// which reference one free measure is judged against. The measures grid, the
// RGB levels and target panes and the 3D viewer all take this one answer, so
// they cannot disagree about a reading.
//
//   0. A reading whose stamp says it was not displayed (FREE_STAMP_NOT_DISPLAYED,
//      below) is never judged by its stamp, its column or a primary
//      (MatchFreeMeasureReading): within kFreeMeasureChromaMatch xy of the white
//      it is a white-balance reading (FREE_REF_WHITE_BALANCE), else it has no
//      reference. Steps 1-3 are MatchFreeMeasure, for a reading that was
//      displayed or carries no stamp at all.
//   1. A stamped gray (STAMP_GRAY) is a gray. The caller's gray branch places
//      its level (ReadingGrayProp reads the stamped drive).
//   2. A stamped color whose reference the caller built (STAMP_COLOR) is a
//      color, judged against the reference of its own stimulus. Its family is
//      the one its drive names (StampDriveFamily), for the tint a primary or
//      secondary gets.
//   3. Anything else (STAMP_NONE: no stamp at all, a displayed color under
//      HLG/Dolby Vision or with no codes under PQ, a gray with no stamped
//      level under PQ/HLG/Dolby Vision, or one whose stamped reference could
//      not be built) is
//      matched by chromaticity: within kFreeMeasureChromaMatch xy of the white
//      it is a gray; else the FIRST of the 100% red, green, blue, yellow, cyan
//      and magenta references within it is its reference (first in that
//      order, not the nearest); else it has no reference (no dE).
// Every comparison is strict (<), as the measures grid has always made them.

enum FreeMeasureRefKind
{
	FREE_REF_NONE  = 0,     // no reference: no dE
	FREE_REF_GRAY  = 1,     // a gray, judged against the white
	FREE_REF_COLOR = 2,     // a color, judged against a color reference
	FREE_REF_WHITE_BALANCE = 3  // a gray whose level is unknown (not displayed,
								// near the white): judged against the white at
								// its OWN luminance (WhiteBalanceReference), so
								// chromaticity only. No stimulus level, no
								// column level and no transfer-function target
								// applies to it, in any mode.
};

// The primaries and secondaries, in the chromaticity ladder's order.
enum FreeMeasureFamily
{
	FREE_FAMILY_NONE    = -1,
	FREE_FAMILY_RED     = 0,
	FREE_FAMILY_GREEN   = 1,
	FREE_FAMILY_BLUE    = 2,
	FREE_FAMILY_YELLOW  = 3,
	FREE_FAMILY_CYAN    = 4,
	FREE_FAMILY_MAGENTA = 5
};

// The xy distance (CColor::GetDeltaxy) within which an unstamped reading is
// taken as the white or as a 100% primary or secondary.
const double kFreeMeasureChromaMatch = 0.05;

struct FreeMeasureMatch
{
	int kind;       // FreeMeasureRefKind
	int family;     // FreeMeasureFamily

	FreeMeasureMatch () : kind ( FREE_REF_NONE ), family ( FREE_FAMILY_NONE ) {}
};

// The primary or secondary a drive names: exactly one channel above 0 with
// the others <= 0 is red, green or blue; two EQUAL channels above 0 with the
// third <= 0 is yellow (R = G), cyan (G = B) or magenta (R = B); anything else
// FREE_FAMILY_NONE. A 75% red is red; an orange is none.
int StampDriveFamily ( const double drive[3] );

// The rule above, on facts the caller gathered.
//   stampKind   the reading's StampKind, with STAMP_COLOR only when the caller
//               built its stamped reference (STAMP_NONE otherwise).
//   drive       the stamp's drive; read for STAMP_COLOR only.
//   dxyWhite    the reading's xy distance to the white, and
//   dxyTargets  to the 100% red, green, blue, yellow, cyan and magenta
//               references; read for STAMP_NONE only. A distance the caller
//               did not evaluate must be passed >= kFreeMeasureChromaMatch.
FreeMeasureMatch MatchFreeMeasure ( int stampKind, const double drive[3], double dxyWhite, const double dxyTargets[6] );

// The three states of a reading's stamp (WireSetup.h), which decide whether a
// free measure may be judged by its chromaticity at all:
//   FREE_STAMP_DISPLAYED      a stamp with realDrive: a generator recorded
//                             putting exactly its stimulus on the screen. Steps
//                             1-3: its stamp where the stamp gives a reference,
//                             else (a color under HLG or Dolby Vision, a no-codes
//                             color under PQ, codes that cannot be decoded) the
//                             chromaticity match.
//   FREE_STAMP_NOT_DISPLAYED  a stamp without realDrive: this build took the
//                             reading and nothing it recorded says what was on
//                             the screen (a manual or external generator,
//                             "Display test colors" off, a placeholder stimulus,
//                             a display that landed during the read). Within
//                             kFreeMeasureChromaMatch xy of the white it is a
//                             white-balance reading (FREE_REF_WHITE_BALANCE: an
//                             external gray window read continuously while the
//                             RGB bars are watched); otherwise no reference. It
//                             is never matched to a primary or secondary, and
//                             never given a level from its column or stimulus.
//   FREE_STAMP_ABSENT         no stamp at all: a reading written before the
//                             stamp existed (4.2 and earlier). Steps 1-3, which
//                             for it are the chromaticity match, as such files
//                             have always been judged.
// A save keeps them apart: the stamp is stored whenever a reading has one,
// realDrive false included, and a reading loaded without the tag has none
// (CColor::Serialize, Color.cpp), so a re-saved 4.2 reading stays ABSENT.
enum FreeMeasureStampState
{
	FREE_STAMP_ABSENT        = 0,
	FREE_STAMP_NOT_DISPLAYED = 1,
	FREE_STAMP_DISPLAYED     = 2
};

// The state of aReading's stamp (above).
int FreeMeasureStampStateOf ( const CColor & aReading );

// The whole free-measures rule. FREE_STAMP_NOT_DISPLAYED: FREE_REF_WHITE_BALANCE
// when dxyWhite < kFreeMeasureChromaMatch (strict, as the chromaticity match),
// else FREE_REF_NONE; family FREE_FAMILY_NONE either way, and neither the stamp
// kind, the drive nor dxyTargets is read. Any other state is MatchFreeMeasure
// on the same facts.
FreeMeasureMatch MatchFreeMeasureReading ( int stampState, int stampKind, const double drive[3], double dxyWhite, const double dxyTargets[6] );

// The reference a FREE_REF_WHITE_BALANCE reading is judged against: the white's
// chromaticity (x, y of `white`) at the reading's own luminance, relative to
// the white the caller normalizes the reading by - Y = readingY / yWhite, or
// readingY itself when yWhite <= 0. It is the gray branch's "perfect gamma"
// target (m_dE_gray 2): fed to CColor::GetDeltaE ( yWhite, ref, 1.0, ... ) with
// the same yWhite, the lightness difference is zero, so the dE is the
// chromaticity error alone, whatever the gray dE setting says.
CColor WhiteBalanceReference ( const CColor & white, double readingY, double yWhite );

// ---- The code grid a reference for an existing reading quantizes on ----
//
// Several references model the patch's trip over the wire: the target is
// encoded, snapped to the video code grid (SnapToVideoGrid, Color.h), then
// decoded. For a reading that already exists that grid is a fact of the
// reading, not of the current settings: a reading keeps its reference until it
// is measured again, whatever bit depth or range is selected afterward. So the
// grid is the stamp's (wireBits 8 or 10, encodingRange full or limited) when
// the stamp proves the patch went out on it, and the current setting in every
// other case:
//   - no reading, an invalid reading, no stamp (4.2 and earlier), no stimulus;
//   - realDrive false (nothing says what was on the screen);
//   - wireBits not 8 or 10, encodingRange unknown, or a channel's code missing
//     (madVR and Chromecast carry no codes; the overlay is YUY2);
//   - the stimulus was quantized on ANOTHER grid: every channel lies on one of
//     the four grids other than the stamp's, and the stamp's codes do not
//     carry the stimulus exactly. The measuring code snaps a patch on the
//     configured grid before the generator encodes it on its own, so a
//     generator that encoded on a different grid than the configuration
//     (a PGenerator at 8 bits while the configuration says 10) re-rounded the
//     patch; its reference keeps today's grid.
// The stamp's grid is used when its codes, decoded on the stamp's own
// encoding (StampDriveProportions), equal the stimulus in every channel - the
// wire carried exactly the stimulus - or when the stimulus lies on none of the
// other grids (the measuring code did not quantize it, and the generator's
// encoding was its only quantization), or when the caller has established that
// its measuring code sent the stimulus unquantized (stimulusUnquantized).
//
// "Lies on a grid" and "equals" use kStampGridMatch on the 0..1 proportion. Two
// different points of the grids 219, 255, 876 and 1023 differ by at least
// 1 / ( 1023 * 1023 ), about 9.6e-7, so 1e-7 tells them apart, and it is far
// above the rounding dust of the two quantizer forms (n / 2.19 / 100 against
// n / 219, about 1e-16).
//
// When the result equals the current setting it is the current setting, bit
// for bit: the caller passes the same two flags it passed before.

const double kStampGridMatch = 1e-7;

struct StampReferenceGridResult
{
	bool b10bit;		// 10-bit grid (876 / 1023), else 8-bit (219 / 255)
	bool is16_235;		// limited (219 / 876), else full (255 / 1023)
	bool fromStamp;		// the stamp's grid; false: the current setting
};

// The rule above on the stamp's facts. pSetup NULL: no stamp. pStimulus NULL:
// no stimulus. stimulus is RGB percent (0..100).
StampReferenceGridResult StampReferenceGrid ( const CColorWireSetup * pSetup, const double * pStimulus,
											  bool currentB10bit, bool currentIs16_235, bool stimulusUnquantized );

// The rule above for one stored reading. pReading NULL: the call refers to no
// stored reading (an unmeasured slot, a ratio that is no slot).
StampReferenceGridResult ReadingReferenceGrid ( const CColor * pReading, bool currentB10bit, bool currentIs16_235,
												bool stimulusUnquantized );

// ---------------------------------------------------------------------------
// The signal flag: whether a stored reading was measured with a bit depth or
// range other than the current setting AND is judged as it was measured. Such
// a reading keeps the reference of the grid it was measured on (the rule
// above), so the user is shown it: remeasured now, it would be sent on the
// current grid and could land on a slightly different level.
//
//   STAMP_SIGNAL_UNKNOWN  nothing usable says what was on the wire: no stamp,
//                         a reading HCFR did not display (realDrive false),
//                         wire bits other than 8 or 10, an unknown encoding
//                         range, codes not recorded, no stimulus. Never flagged.
//   STAMP_SIGNAL_DIFFERS  the stamp is known, the rule above takes the stamp's
//                         grid for this reading (fromStamp), and that grid is
//                         not the current one.
//   STAMP_SIGNAL_SAME     everything else: the stamp's grid is the current
//                         one, or the rule found the stimulus quantized on
//                         another grid and judges the reading on the current
//                         setting. That is the case of a generator that sends
//                         its own depth whatever the setting says (PGenerator
//                         sending 8-bit codes under a 10-bit setting): the
//                         patch was quantized under the current setting and a
//                         new measurement would go out the same way, so the
//                         stamp's 8 bits are not a reason to flag it. A patch
//                         the run sends unquantized (stimulusUnquantized) is
//                         judged on the stamp's grid and is flagged when that
//                         grid is not the current one.
enum StampSignalCompare
{
	STAMP_SIGNAL_UNKNOWN = 0,
	STAMP_SIGNAL_SAME    = 1,
	STAMP_SIGNAL_DIFFERS = 2
};

// A stamp's signal as data, for the text that names it. known: realDrive,
// 8 or 10 bits, a full or limited encoding range, codes recorded (the facts
// StampReferenceGrid needs to trust the wire). bits and limited are set only
// when known.
struct StampSignal
{
	bool known;
	int  bits;			// 8 or 10
	bool limited;		// 16-235 / 64-940, else full
};
StampSignal StampSignalOf ( const CColorWireSetup * pSetup );

// The flag for a stamp and a stimulus (RGB percent), the grid taken by
// StampReferenceGrid with the same arguments. pSetup or pStimulus NULL: unknown.
StampSignalCompare CompareStampSignal ( const CColorWireSetup * pSetup, const double * pStimulus,
										bool currentB10bit, bool currentIs16_235, bool stimulusUnquantized );
// The same for one stored reading (ReadingReferenceGrid).
StampSignalCompare ReadingSignalCompare ( const CColor * pReading, bool currentB10bit, bool currentIs16_235,
										  bool stimulusUnquantized );
// The same for one stored reading whose grid the caller already resolved (a
// page whose reference resolves its own grid, e.g. the primaries page's).
StampSignalCompare ReadingSignalOnGrid ( const CColor * pReading, const StampReferenceGridResult & grid,
										 bool currentB10bit, bool currentIs16_235 );

#endif // STAMPREFERENCE_H_INCLUDED
