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

// MeterCorrectionStep.h: the rules of the meter correction page (the new-document
// wizard's Correction step, and the same page in the sensor configuration sheet).
// Header only, no MFC and no driver types; tests/ColorMathTest T93 pins every rule.
//
// Two questions, kept apart on the page:
//   - which correction is applied: none, a spectral correction (an installed
//     ccss/ccmx entry of the meter's Display Type list, or a browsed file), or a
//     correction file (.thc);
//   - the measurement mode, which on the i1 Display family is the choice between
//     the driver's two built-in entries, "Non-refresh display" and "Refresh
//     display". A spectral correction that states a mode sets it.
//
// Classify reads the meter's Display Type list (the public inst_disptypesel fields:
// flags, refr, cbid, cc_cbid; Tools/spectro/inst.h). Argyll has no flag for "a
// built-in entry that is a factory calibration" (the Spyder4/5 entries carry no
// flag at all), so the kind is structural: the list's plain entries (neither ccss,
// nor ccmx, nor a matrix read from the instrument) are exactly one non-refresh and
// one refresh entry -> KIND_SPLIT (mode radios); any other non-empty list ->
// KIND_SINGLE (one Display Type list of its built-in entries); no list -> KIND_NONE.

#ifndef METERCORRECTIONSTEP_H_INCLUDED
#define METERCORRECTIONSTEP_H_INCLUDED

#include <string.h>
#include <string>
#include <vector>

namespace MeterCorrectionStep
{
    // inst_dtflags bits, restated (Tools/spectro/inst.h; ArgyllMeterWrapper.cpp
    // checks them at compile time).
    const unsigned int kFlagMtx  = 0x0001u;    // inst_dtflags_mtx
    const unsigned int kFlagCcss = 0x0002u;    // inst_dtflags_ccss
    const unsigned int kFlagCcmx = 0x0004u;    // inst_dtflags_ccmx

    enum Kind { KIND_NONE = 0, KIND_SPLIT = 1, KIND_SINGLE = 2 };
    enum Role { ROLE_PLAIN = 0, ROLE_FACTORY = 1, ROLE_CCSS = 2, ROLE_CCMX = 3 };
    // A stated measurement mode: MODE_UNSTATED, or 0 (non-refresh) / 1 (refresh).
    enum { MODE_UNSTATED = -1, MODE_NONREFRESH = 0, MODE_REFRESH = 1 };

    struct Entry
    {
        unsigned int flags;
        int refr;       // the driver's refresh flag; -1 when a ccss/ccmx does not say
        int cbid;       // calibration base id of a built-in entry (0: none)
        int ccCbid;     // the base id a ccmx requires
    };

    struct Classified
    {
        int kind;
        int nonRefreshIndex;            // KIND_SPLIT only, else -1
        int refreshIndex;               // KIND_SPLIT only, else -1
        std::vector<int> role;          // per entry
        std::vector<int> statedMode;    // per entry: the mode measuring on it uses
    };

    // The mode a ccss's own refresh flag states (DISPLAY_TYPE_REFRESH, read_ccss:
    // -1 when the keyword is absent, as in every correlation CSV HCFR imports).
    inline int StatedModeOfRefr(int refr)
    {
        return refr < 0 ? MODE_UNSTATED : ( refr != 0 ? MODE_REFRESH : MODE_NONREFRESH );
    }

    // Per entry: a ccss states its own refresh flag; a ccmx is measured on its base
    // entry (the first plain entry whose cbid is the ccmx's cc_cbid, as the driver
    // finds it), so it states that entry's mode, or none when there is no base; a
    // built-in entry states its own flag.
    inline Classified Classify(const std::vector<Entry>& list)
    {
        Classified c;
        c.kind = KIND_NONE;
        c.nonRefreshIndex = -1;
        c.refreshIndex = -1;
        const int n = (int)list.size();
        c.role.resize(n);
        c.statedMode.resize(n);
        int plainCount = 0, factoryCount = 0;
        for ( int i = 0; i < n; ++i )
        {
            const unsigned int f = list[i].flags;
            if ( f & kFlagCcss )
                c.role[i] = ROLE_CCSS;
            else if ( f & kFlagCcmx )
                c.role[i] = ROLE_CCMX;
            else if ( f & kFlagMtx )
                c.role[i] = ROLE_FACTORY;
            else
                c.role[i] = ROLE_PLAIN;
            if ( c.role[i] == ROLE_PLAIN )
            {
                ++plainCount;
                if ( list[i].refr == 0 && c.nonRefreshIndex < 0 )
                    c.nonRefreshIndex = i;
                else if ( list[i].refr != 0 && c.refreshIndex < 0 )
                    c.refreshIndex = i;
            }
            else if ( c.role[i] == ROLE_FACTORY )
                ++factoryCount;
        }
        for ( int i = 0; i < n; ++i )
        {
            if ( c.role[i] == ROLE_CCSS )
                c.statedMode[i] = StatedModeOfRefr(list[i].refr);
            else if ( c.role[i] == ROLE_CCMX )
            {
                c.statedMode[i] = MODE_UNSTATED;
                for ( int j = 0; j < n; ++j )
                {
                    if ( ( c.role[j] == ROLE_PLAIN || c.role[j] == ROLE_FACTORY )
                      && list[i].ccCbid != 0 && list[j].cbid == list[i].ccCbid )
                    {
                        c.statedMode[i] = list[j].refr != 0 ? MODE_REFRESH : MODE_NONREFRESH;
                        break;
                    }
                }
            }
            else
                c.statedMode[i] = list[i].refr != 0 ? MODE_REFRESH : MODE_NONREFRESH;
        }
        if ( plainCount == 2 && factoryCount == 0 && c.nonRefreshIndex >= 0 && c.refreshIndex >= 0 )
            c.kind = KIND_SPLIT;
        else
        {
            c.nonRefreshIndex = -1;
            c.refreshIndex = -1;
            if ( plainCount + factoryCount > 0 )
                c.kind = KIND_SINGLE;
        }
        return c;
    }

    enum Choice { CHOICE_NONE = 0, CHOICE_SPECTRAL = 1, CHOICE_THC = 2 };
    enum ThcState { THC_NOT_SELECTED = 0, THC_UNREADABLE = 1, THC_READ = 2 };
    // The pre-4.3 list: hidden; offered; or refused (the meter applies spectral
    // corrections itself, so the file can only be used alone - the page says so).
    enum PreState { PRE_HIDDEN = 0, PRE_OFFERED = 1, PRE_REFUSED = 2 };
    enum ModeNote { NOTE_NONE = 0, NOTE_SET_BY_FILE = 1, NOTE_FILE_NO_MODE = 2 };
    enum Message
    {
        MSG_UNAVAILABLE = 0,    // the meter did not start
        MSG_NONE,               // no correction: the meter's own calibration
        MSG_DISPTYPE,           // KIND_SINGLE, no correction: the Display Type entry
        MSG_SPECTRAL,           // spectral correction, applied by HCFR
        MSG_SPECTRAL_DRIVER,    // spectral correction, applied by the meter
        MSG_SELECT_SPECTRAL,    // the spectral choice with nothing selected
        MSG_SELECT_THC,         // the file choice with no file
        MSG_THC_UNREADABLE,     // the file cannot be read
        MSG_THC,                // a file with a recorded fit basis: used with no spectral correction
        MSG_THC_ALONE,          // a pre-4.3 file used alone
        MSG_THC_COMPOSED,       // a pre-4.3 file used over the spectral correction it was made on
        MSG_THC_SPECTRAL        // a file whose correction is itself a spectral correction
    };

    struct Inputs
    {
        int  kind;
        bool meterAvailable;
        bool holdsSamples;          // the meter takes spectral corrections (inst2_ccss)
        bool matricesExposed;       // HCFR applies them (the i1d3 family)
        int  choice;
        bool spectralSelected;      // CHOICE_SPECTRAL: an entry or a file is selected
        bool spectralIsEntry;       // ... and it is an installed entry (not a browsed file)
        int  spectralStatedMode;    // its stated mode (MODE_UNSTATED or 0/1)
        int  userMode;              // the mode the user selected last (0/1)
        int  thcState;
        bool thcBasisUnknown;       // no fit-basis record: a file from before 4.3
        bool thcIsBodner;           // Bodner sub-gamut matrices (never composed)
        bool thcIsSpectral;         // the file's method is a spectral correction
        bool preSelected;           // the pre-4.3 list has a spectral correction selected
        bool preIsEntry;
        int  preStatedMode;
    };

    struct Outputs
    {
        bool noneEnabled;
        bool spectralRadioEnabled;
        bool thcRadioEnabled;
        bool spectralListEnabled;   // the list and its Browse button
        bool thcListEnabled;
        int  preState;
        bool modeEnabled;           // KIND_SPLIT: the radios; KIND_SINGLE: the built-in list
        int  effectiveMode;         // KIND_SPLIT: the mode measured in; else MODE_UNSTATED
        int  modeNote;
        int  message;
        bool finishAllowed;
        int  choice;                // the choice in force (a spectral choice on a meter that takes none is none)
    };

    // The mode a selected spectral correction leaves: the one it states, else the user's.
    inline void ModeFromSelection(bool selected, int stated, int userMode, Outputs& o)
    {
        if ( selected && stated != MODE_UNSTATED )
        {
            o.modeEnabled = false;
            o.effectiveMode = stated;
            o.modeNote = NOTE_SET_BY_FILE;
        }
        else
        {
            o.modeEnabled = true;
            o.effectiveMode = userMode;
            o.modeNote = selected ? NOTE_FILE_NO_MODE : NOTE_NONE;
        }
    }

    inline Outputs Evaluate(const Inputs& in)
    {
        Outputs o;
        o.noneEnabled = true;
        o.spectralRadioEnabled = in.meterAvailable && in.holdsSamples;
        o.thcRadioEnabled = in.meterAvailable;
        o.preState = PRE_HIDDEN;
        o.modeEnabled = false;
        o.effectiveMode = MODE_UNSTATED;
        o.modeNote = NOTE_NONE;
        o.finishAllowed = true;
        o.choice = in.choice;
        if ( !in.meterAvailable )
        {
            o.choice = CHOICE_NONE;
            o.spectralListEnabled = false;
            o.thcListEnabled = false;
            o.message = MSG_UNAVAILABLE;
            return o;
        }
        if ( o.choice == CHOICE_SPECTRAL && !in.holdsSamples )
            o.choice = CHOICE_NONE;
        o.spectralListEnabled = ( o.choice == CHOICE_SPECTRAL );
        o.thcListEnabled = ( o.choice == CHOICE_THC );

        // The pre-4.3 list: a file with no fit-basis record whose matrix is a single
        // matrix (EffectiveSensorMatrix composes nothing on Bodner or on a spectral
        // method). Offered only where HCFR applies the spectral correction itself:
        // a meter that applies it in its driver refuses a matrix over it
        // (MatrixCalibrationAllowed), so there the file is used alone.
        if ( o.choice == CHOICE_THC && in.thcState == THC_READ && in.thcBasisUnknown
          && !in.thcIsBodner && !in.thcIsSpectral )
            o.preState = ( in.matricesExposed && in.holdsSamples ) ? PRE_OFFERED : PRE_REFUSED;
        const bool composed = ( o.preState == PRE_OFFERED && in.preSelected );

        if ( in.kind == KIND_SPLIT )
        {
            if ( o.choice == CHOICE_SPECTRAL )
                ModeFromSelection(in.spectralSelected, in.spectralStatedMode, in.userMode, o);
            else if ( composed )
                ModeFromSelection(true, in.preStatedMode, in.userMode, o);
            else
            {
                o.modeEnabled = true;
                o.effectiveMode = in.userMode;
            }
        }
        else if ( in.kind == KIND_SINGLE )
        {
            // An installed entry is itself the Display Type the meter measures on.
            const bool entry = ( o.choice == CHOICE_SPECTRAL && in.spectralSelected && in.spectralIsEntry )
                            || ( composed && in.preIsEntry );
            o.modeEnabled = !entry;
            o.modeNote = entry ? NOTE_SET_BY_FILE : NOTE_NONE;
        }

        if ( o.choice == CHOICE_NONE )
            o.message = ( in.kind == KIND_SINGLE ) ? MSG_DISPTYPE : MSG_NONE;
        else if ( o.choice == CHOICE_SPECTRAL )
        {
            if ( !in.spectralSelected )
            {
                o.message = MSG_SELECT_SPECTRAL;
                o.finishAllowed = false;
            }
            else
                o.message = in.matricesExposed ? MSG_SPECTRAL : MSG_SPECTRAL_DRIVER;
        }
        else if ( in.thcState == THC_NOT_SELECTED )
        {
            o.message = MSG_SELECT_THC;
            o.finishAllowed = false;
        }
        else if ( in.thcState == THC_UNREADABLE )
        {
            o.message = MSG_THC_UNREADABLE;
            o.finishAllowed = false;
        }
        else if ( in.thcIsSpectral )
            o.message = MSG_THC_SPECTRAL;
        else if ( composed )
            o.message = MSG_THC_COMPOSED;
        else if ( in.thcBasisUnknown )
            o.message = MSG_THC_ALONE;
        else
            o.message = MSG_THC;
        return o;
    }
    // The observer's name as the user reads it. The stored value (the meter's INI
    // key and the document) stays the driver's own text (Tools/spectro/xspect.c,
    // standardObserverDescription), so an older build and an older file still match
    // by name; only the two CIE 2015 entries are shown differently, with the
    // standard that defines them (CIE 170-2:2015). \xB0 is the degree sign in the
    // ANSI code page of all five languages. A name with no entry is shown as stored.
    struct ObserverNamePair { const char* stored; const char* shown; };
    inline const ObserverNamePair* ObserverNamePairs(int& count)
    {
        static const ObserverNamePair pairs[] =
        {
            { "CIE 2015 2 degree observer",  "CIE 2015 2\xB0 (CIE 170-2:2015)" },
            { "CIE 2015 10 degree observer", "CIE 2015 10\xB0 (CIE 170-2:2015)" },
        };
        count = (int)(sizeof(pairs) / sizeof(pairs[0]));
        return pairs;
    }
    inline const char* ObserverDisplayName(const char* stored)
    {
        int n = 0;
        const ObserverNamePair* pairs = ObserverNamePairs(n);
        for ( int i = 0; stored != NULL && i < n; ++i )
        {
            if ( strcmp(stored, pairs[i].stored) == 0 )
                return pairs[i].shown;
        }
        return stored;
    }
    inline const char* ObserverStoredName(const char* shown)
    {
        int n = 0;
        const ObserverNamePair* pairs = ObserverNamePairs(n);
        for ( int i = 0; shown != NULL && i < n; ++i )
        {
            if ( strcmp(shown, pairs[i].shown) == 0 )
                return pairs[i].stored;
        }
        return shown;
    }

    // Whether two file paths name the same file, for the spectral list: a browsed
    // file that is an installed entry's file (the Display Type list's path,
    // inst_disptypesel.path) or a file browsed before selects that item instead
    // of being listed twice. The caller passes paths it has made absolute
    // (GetFullPathName, GetLongPathName); the key compares them the way Windows
    // names files: ASCII letters in either case, slash and backslash alike, a run
    // of separators as one (a leading UNC double backslash kept), "." segments
    // dropped, ".." segments resolved (never above the root), a trailing
    // separator ignored. An empty path names no file and matches nothing.
    inline std::string PathCompareKey(const char* path)
    {
        std::string key;
        if ( path == NULL || *path == '\0' )
            return key;
        std::string s(path);
        for ( size_t i = 0; i < s.size(); ++i )
        {
            if ( s[i] == '/' )
                s[i] = '\\';
            else if ( s[i] >= 'A' && s[i] <= 'Z' )
                s[i] = (char)( s[i] - 'A' + 'a' );
        }
        size_t pos = 0;
        bool unc = false;
        if ( s.size() >= 2 && s[0] == '\\' && s[1] == '\\' )
        {
            key = "\\\\";
            unc = true;
            pos = 2;
        }
        else if ( s.size() >= 2 && s[1] == ':' )
        {
            key = s.substr(0, 2);
            pos = 2;
        }
        std::vector<std::string> parts;
        while ( pos <= s.size() )
        {
            size_t end = s.find('\\', pos);
            if ( end == std::string::npos )
                end = s.size();
            const std::string part = s.substr(pos, end - pos);
            if ( part == ".." )
            {
                if ( !parts.empty() )
                    parts.pop_back();
            }
            else if ( !part.empty() && part != "." )
                parts.push_back(part);
            pos = end + 1;
        }
        for ( size_t i = 0; i < parts.size(); ++i )
        {
            if ( i > 0 || !unc )
                key += '\\';
            key += parts[i];
        }
        return key;
    }
    inline bool SameFilePath(const char* a, const char* b)
    {
        const std::string ka = PathCompareKey(a);
        return !ka.empty() && ka == PathCompareKey(b);
    }
    // The first of `paths` that names the same file as `path`, else -1.
    inline int FindSameFilePath(const std::vector<std::string>& paths, const char* path)
    {
        for ( size_t i = 0; i < paths.size(); ++i )
        {
            if ( SameFilePath(paths[i].c_str(), path) )
                return (int)i;
        }
        return -1;
    }
}

#endif // METERCORRECTIONSTEP_H_INCLUDED
