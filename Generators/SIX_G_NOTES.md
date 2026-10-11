# Murideo SIX-G generator - integration notes (field-test build)

Branch `six-g-generator`, stacked on `generators` (PR #175, the DVDO AVLab TPG and
Murideo Seven-G generators). The SIX-G is its own entry in the GDI generator's output
list (`DISPLAY_SIXG` = 10). It runs on the Seven-G's serial code through a model switch
(`CGDIGenerator_MuriSetModel`), shares its panel and settings dialog, and keeps its own
settings under `SixG*` INI keys so the two devices never share a port or a value.

Source document: Murideo "SG01H-40G-S04 UART CMD V0.33" (the SIX-G-8KM command
document). Nothing here has run against hardware yet; the field-test build exists to
find out, and records what it learns (below).

## What the document settles

- **Wire protocol is the Seven-G's.** `AA 00 00 <LEN> 00 00 00 <KWlo> <KWhi> <data...>
  <CKSUM>`, LEN = 5 + data, keyword low byte first, 2's-complement CheckSum8.
  `MuriBuildFrame` reproduces all seven of the document's worked examples byte for byte
  (pattern, colour space, deep colour, HDR, BT.2020, firmware read, the 15-byte 0x007C
  triplet). Some examples in the document show a stray extra zero byte; the ones that
  agree with the frame-format table, and with every checksum, do not.
- **Serial only** (a USB virtual COM port, 115200 8N1). `MuriConnect` forces serial for
  the SIX-G; the network option is hidden in its settings dialog.
- **Settings commands are acknowledged**: `AB 00 00 08 00 00 00 FF FF <kwlo> <kwhi>
  <status> <cksum>`, status 0 executed / 1 checksum error / 2 invalid command / 3 failed
  / 4 invalid in the current mode (Table-3). A refusal fails the send; a missing
  acknowledgment is recorded, not treated as failure, until hardware shows every
  firmware answers.
- **8-bit patches only**: 0x006C = R G B, background R G B, window size %, move
  (Table-29). The device expands to its configured output depth (0x0064: 24/30/36/48-bit).
- **HDR (0x006F)** is 0 = off or 1-8 = HDR with stored DRM InfoFrame slot 1-8 (Table-32).
  HDR10 and HLG are both slots: each holds a CTA-861 InfoFrame (Table-33) whose EOTF byte
  is 2 for PQ or 3 for HLG. The settings dialog reads the eight slots (0x80A2) and labels
  each with its EOTF; the status readout reports HDR10 or HLG for the active slot.
  Read-only - HCFR never writes a slot.
- **Patterns** (`SixGPatterns.inc`): all 54 ids from Table-5, one byte each, no banks,
  in the Seven-G's buckets (FPGA 0-35 identical to the Seven-G; the twelve ISF patterns
  at SIX-G ids; Dolby Vision; DVS HDR). The device has more than 80 patterns in those
  buckets; the rest have no documented id, so an "Unlisted" group offers ids 54-127 by
  number for field discovery (the acknowledgment says which ids exist).
- **Timings** (`SixGTimings.inc`): the document's 84 timing ids. Ids 0-59 mean the same
  as on the Seven-G; the SIX-G adds geometry, high-rate and 8K timings.

## What the field-test build records

Every byte to and from the SIX-G goes to `DeviceTranscript.log`, next to
`ColorHCFR.log` (`%APPDATA%\color` for an installed build), with HCFR's reading of it:

- the main-MCU firmware revision (0xF858), at Detect/Apply;
- the acknowledgment status of every command;
- after every patch, a 0x806C read-back compared with what was sent
  ([Debug] SixGVerifyPatch=0 turns this off).

Questions the transcripts answer: does every command acknowledge; does 0x0062 take the
pattern id as one byte (Table-5) or two (one document example hints at two); do the
Table-5 ids show the named patterns; does the 0x806C read-back match.
