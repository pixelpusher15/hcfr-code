/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2005-2008 Association Homecinema Francophone.  All rights reserved.
// Copyright (c) 2012-2015 Hcfr project.  All rights reserved.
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
//      Georges GALLERAND
//      John Adcock
//      Ian C
/////////////////////////////////////////////////////////////////////////////

// ArgyllSensor.h: interface for the ArgyllSensor class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_ARGYLLSENSOR_H__1493C213_6A02_44C5_8EB7_55B469092E14__INCLUDED_)
#define AFX_ARGYLLSENSOR_H__1493C213_6A02_44C5_8EB7_55B469092E14__INCLUDED_

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#include "OneDeviceSensor.h"
#include "Argyllsensorproppage.h"
#include "MeterCorrectionPage.h"
#include "ArgyllMeterWrapper.h"

#include "../Tools/ArgyllMeterWrapper/SpectralSample.h"
#include "libHCFR/MeterCorrectionStep.h"

#include <vector>
#include <string>

// What the meter correction page (MeterCorrectionPage.h) asks the sensor to put in
// force: one of the three choices, and the Display Type the meter measures on.
struct ArgyllCorrectionChoice
{
    int     choice;         // MeterCorrectionStep::CHOICE_*
    // The correction the sensor has stays as it is (the sensor sheet, when the
    // choice on the page is the one it opened with); only plainEntry can change.
    bool    keep;
    // A spectral correction is applied: CHOICE_SPECTRAL; with CHOICE_THC, the one a
    // file from before 4.3 was made over.
    bool    spectral;
    int     spectralEntry;  // its installed Display Type entry, or -1: spectralFile
    CString spectralFile;   // a .ccss or correlation .csv applied as a file
    // The Display Type measured on when no installed entry is selected: the entry of
    // the measurement mode, or the built-in entry chosen; -1 leaves it as it is.
    int     plainEntry;
    CString thcFile;        // CHOICE_THC: the file to load
};

// One Display Type list entry as the page shows it.
struct ArgyllDisplayTypeEntry
{
    MeterCorrectionStep::Entry fields;
    std::string text;
    std::string path;       // an installed ccss or ccmx: its file ("" otherwise)
};

// The seven per-sensor device settings an Init starts the meter with, as one value:
// the page, the commit, its revert, the sheet's snapshot and the INI all go through
// it, so no list of them can miss one. The Debug checkbox also reaches the start (the
// driver's log verbosity) but is not one of them: it is static, shared by every Argyll
// sensor, written to the INI as soon as the commit sees it changed (before the Init),
// and put back on its own: by Cancel (m_cfgSnapDebugMode) and by a commit the meter
// rejects.
struct ArgyllDeviceSettings
{
    UINT    readingType;
    CString spectralType;
    UINT    displayType;
    UINT    intTime;
    BOOL    hiRes;
    BOOL    adapt;
    BOOL    disableAIO;
    bool operator==(const ArgyllDeviceSettings& o) const
    {
        return readingType == o.readingType && spectralType == o.spectralType && displayType == o.displayType
            && intTime == o.intTime && hiRes == o.hiRes && adapt == o.adapt && disableAIO == o.disableAIO;
    }
    bool operator!=(const ArgyllDeviceSettings& o) const { return !( *this == o ); }
    // The INI keys under the meter's name: all of them, or only those that differ
    // from *onlyChangedFrom.
    void WriteIni(const std::string& meterName, const ArgyllDeviceSettings* onlyChangedFrom = NULL) const;
};

class CArgyllSensor : public COneDeviceSensor  
{
public:
    DECLARE_SERIAL(CArgyllSensor) ;

protected:
    CArgyllSensorPropPage m_ArgyllSensorPropertiesPage;
    CMeterCorrectionPage m_correctionPage;
    static bool m_debugMode;

public:
    UINT		m_DisplayType;
    UINT		m_ReadingType;
    CString		m_SpectralType;
    UINT        m_intTime;
    BOOL		m_HiRes;
    BOOL        m_Adapt;
    BOOL        m_DisableAIO;   // Disable Rev. B AIO measurement mode (i1d3 / ColorMunki Display)
    CString     m_spectralCorrectionPath;   // canonical .ccss loaded onto the meter (empty = none)
    CString     m_spectralCorrectionDesc;   // description shown in the UI
    bool        m_displayTypeFromIni;       // m_DisplayType was read from the INI (meter ctor), not a .chc or Copy
    CString     m_cfgSnapSpectralPath;      // BeginConfigure/CancelConfigure snapshot
    CString     m_cfgSnapSpectralDesc;
    // The device settings GetPropertiesSheetValues commits (members and registry) -
    // the page's Calibrate button commits them mid-sheet - so a cancelled sheet puts
    // them back too. Valid only after a BeginConfigure.
    bool        m_cfgSnapDeviceValid;
    ArgyllDeviceSettings m_cfgSnapDevice;
    bool        m_cfgSnapDebugMode;
    std::string m_cfgSnapMeterName;         // the meter's name at BeginConfigure (the INI keys)
    // Parsed-spectral-sample cache so Init does not re-read the file per
    // sweep/measurement; invalidated whenever the correction state changes.
    SpectralSample m_spectralSampleCache;
    bool        m_spectralCacheValid;
    CString     m_spectralCachePath;
    unsigned long long m_spectralCacheHash;     // Fnv1a64 of the bytes the cache was parsed from
private:
    ArgyllMeterWrapper* m_meter;
    SpectralSampleFiles *m_spectralSamples;
    // The wrapper's start count right after this sensor's last start set the
    // driver's mode (InitBody); m_meterStartKnown is false before the first. A
    // different count now means another start - another document on the shared
    // meter - has set the mode since.
    unsigned int m_meterStartAtInit;
    bool        m_meterStartKnown;
    // The base entry the last successful Display Type derive left selected, and the
    // entry it belongs to (-1 / 0xFFFFFFFF: none yet). Lets Init measure on the base
    // without deriving again while the record still matches (see Init).
    int         m_dtBaseIndex;
    UINT        m_dtBaseFor;
    // True only while GetPropertiesSheetValues re-inits for a Display Type the user
    // changed in the sheet: tells a Display Type CHANGE from a document load.
    bool        m_displayTypeChangedInSheet;
    // Set by Init: the Display Type record's entry (matched by its text) is no
    // longer in the meter's list. The record stays applied, the driver measures on
    // a plain entry, and Sync leaves the Display Type alone. Re-evaluated every
    // Init, so a Display Type chosen in the sheet clears it.
    bool        m_displayTypeRecordEntryMissing;
    // The (path, file hash) pair the path rule last accepted (CheckPathAgainstRecord):
    // the file is hashed again only when the path or the record changes, and
    // wherever its bytes are read to be used.
    bool        m_pathCheckedValid;
    CString     m_pathCheckedPath;
    unsigned long long m_pathCheckedHash;
    // DropPathNotRecordFile dropped this path in the current correction step; the
    // user is told once, at EnforceRecordApplied, with what became of the record.
    bool        m_pathDropPending;
    CString     m_pathDroppedPath;
public:
    // What an Init did (InitReporting).
    enum InitResult { INIT_OK, INIT_FAILED_ANNOUNCED, INIT_FAILED_SILENT };
private:
    // The Init at the last BeginConfigure (Configure says why it refuses the sheet
    // unless that Init already did).
    InitResult  m_beginInit;
    // A QuietStartScope is in force (not copied, not stored).
    bool        m_quietStart;

public:
    CArgyllSensor();
    CArgyllSensor(ArgyllMeterWrapper* meter);
    virtual ~CArgyllSensor();

    // Overriden functions from CSensor
    virtual void Copy(CSensor * p);    
    virtual void Serialize(CArchive& archive); 

    virtual BOOL Init( BOOL bForSimultaneousMeasures );
    virtual BOOL Release();

    virtual void SetPropertiesSheetValues();
    virtual void GetPropertiesSheetValues();

    virtual LPCSTR GetStandardSubDir ()    { return "Etalon_Argyll"; }

    // False when it did not calibrate: no meter, a failed Init, or a device failure.
    // *init (when given) is the Init's result: INIT_FAILED_SILENT means there was no
    // meter and nothing was shown (the caller says so), INIT_FAILED_ANNOUNCED a start
    // that failed and said why, INIT_OK a calibration that failed after the start.
    // *calibrated (when given): whether a calibration actually ran (CalibrateDevice).
    bool Calibrate(InitResult* init = NULL, bool* calibrated = NULL);
    // The sensor sheet's warning box (the sheet's title, MB_ICONWARNING).
    static void ShowSheetNotice(UINT id);

    // Spectral correction (restores the 2012 ccss apply path, extended to .csv).
    // Loads a .ccss or ColourSpace .csv onto the meter, derives the correction
    // from the driver's two calibration matrices and makes it the sensor's
    // method (CALIB_SPECTRAL_SAMPLE): HCFR applies it to native readings like
    // any single-matrix method. Meters whose matrices are not exposed keep the
    // driver applying the sample (identity record, driver-corrected basis).
    bool ApplySpectralCorrection(const CString& filePath);
    virtual void ClearSpectralCorrection();
    CString GetSpectralCorrectionDesc() const { return m_spectralCorrectionDesc; }
    CString GetSpectralCorrectionPath() const { return m_spectralCorrectionPath; }
    // True, after telling the user why, when Display Type list entry `displayType`
    // carries a ccss or ccmx itself: a browsed file would be replaced by the entry's
    // correction at the next Init, so Browse is refused while it is selected.
    bool RefuseSpectralBrowse(UINT displayType);
    // Extend the base snapshot with the spectral state, which a Browse in the
    // property page commits (device + members) before the sheet closes. Begin first
    // runs the measurement-start Init (see the .cpp: the order-independence rule).
    virtual void BeginConfigure();
    virtual bool CorrectionChangedSinceBeginConfigure() const;
    virtual void CancelConfigure();
    // FALSE, with a message, when there is no meter.
    virtual BOOL Configure();
    // Init, with what happened (see the .cpp).
    InitResult InitReporting(BOOL bForSimultaneousMeasures);
    // GetPropertiesSheetValues with the result of the Init a changed setting ran.
    InitResult CommitPageSettings();
    bool PageDeviceSettingsDiffer(bool includeDebug) const;
    // The members as one value, and back; the page's values, and onto the page.
    ArgyllDeviceSettings DeviceSettings() const;
    void SetDeviceSettings(const ArgyllDeviceSettings& s);
    ArgyllDeviceSettings PageDeviceSettings() const;
    void ShowDeviceSettingsOnPage(const ArgyllDeviceSettings& s);
    bool HasMeter() const { return m_meter != NULL; }
    // Whether the page's "Calibrate meter" button is enabled for the page's current
    // Reading Type and Hi-Res selections: disabled only when a Calibrate with them
    // would do nothing, or with no meter (MeterCalibrationRule.h states the rule).
    bool CalibrateButtonEnabled(UINT pageReadingType, BOOL pageHiRes);
    // CancelConfigure without putting the snapshot's sample back into the driver:
    // the page's Clear, which then clears everything.
    void CancelConfigureBeforeClear();
    bool MeterSupportsSpectralSamples();
    // Whether the sensor page's Clear may remove the spectral correction
    // (SpectralClearAllowed): a Display Type record only where choosing another
    // Display Type does not remove it.
    bool SpectralClearAllowedOnPage();

    virtual void GetUniqueIdentifier( CString & strId );
    static bool isInDebugMode() {return m_debugMode;}
    // While one is in scope, a start (Init) of this sensor does not show Debug
    // mode's "Integration time set" box (connectAndStartMeter's intTimeNotice):
    // the new-document wizard's Correction page holds one around its own starts.
    class QuietStartScope
    {
    public:
        explicit QuietStartScope(CArgyllSensor* sensor) : m_sensor(sensor), m_was(false)
        {
            if ( m_sensor != NULL )
            {
                m_was = m_sensor->m_quietStart;
                m_sensor->m_quietStart = true;
            }
        }
        ~QuietStartScope()
        {
            if ( m_sensor != NULL )
                m_sensor->m_quietStart = m_was;
        }
    private:
        CArgyllSensor* m_sensor;
        bool m_was;
        QuietStartScope(const QuietStartScope&);
        QuietStartScope& operator=(const QuietStartScope&);
    };
    virtual bool isValid() const {return (m_meter != 0);}
    virtual int ReadingType() const {return m_ReadingType;}
    virtual CString SpectralType() const {return m_SpectralType;}
    void FillDisplayTypeCombo(CComboBox& comboToFill);
    void FillSpectralTypeCombo(CComboBox& comboToFill);
    virtual bool isColorimeter() const;
    virtual bool supportsAvg() const;
    virtual void setAvgEnabled(bool bOn);
    virtual bool getAvgEnabled() const;
    virtual bool isRefresh() const;

    // The meter correction page (the new-document wizard's Correction step and a
    // tab of this sensor's sheet). Every Argyll meter has one.
    virtual bool HasCorrectionStep() const { return m_meter != NULL; }
    CMeterCorrectionPage& CorrectionPage() { return m_correctionPage; }
    std::string MeterNameText() const;
    bool MatricesExposed() const;
    // The meter's Display Type list; false (and empty) with no meter or no list.
    bool GetDisplayTypeEntries(std::vector<ArgyllDisplayTypeEntry>& entries);
    // Lists the installed ccss and ccmx files again, on a meter whose matrices are
    // exposed only: there a Display Type correction is anchored to its entry's text
    // (ApplyCorrectionStep), so an index that moves is found again. On any other
    // meter the list is left as the driver built it (see the .cpp).
    void RefreshDisplayTypeList();
    // A spectral correction file read before it is applied: its display name and
    // the measurement mode it states (MeterCorrectionStep::MODE_*). False, with the
    // reason, when it cannot be read.
    static bool PeekSpectralFile(const CString& path, CString& display, int& statedMode, CString& why);
    // Puts the page's choice in force (see the .cpp). False when it could not be
    // done; the user has been told why.
    bool ApplyCorrectionChoice(const ArgyllCorrectionChoice& c);
    // The device page alone, in its own sheet (the wizard's "Meter settings..."):
    // IDOK commits it as the sensor sheet's OK does.
    void ConfigureDeviceSettings(CWnd* pParent);

private:
    bool ApplyCorrectionChoiceBody(const ArgyllCorrectionChoice& c);
    virtual CColor MeasureColorInternal(const ColorRGBDisplay& aRGBValue, int displaymode = 0);
    // After Init, for a meter whose calibration matrices are exposed: derives a
    // ccss/ccmx Display Type entry (leaving the driver on its base entry) or
    // re-derives a browsed sample for another unit/observer (see the .cpp).
    void SyncSpectralRecordFromMeter();
    // One read of `path`, hashed and parsed from the same bytes (the path rule's input):
    // a .ccss through SpectralSample::ReadBuffer, a correlation .csv through
    // createFromCorrelationCSVText, by extension. False with the reason in `why`.
    static bool ReadPathFile(const CString& path, SpectralSample& ss, bool& hashed,
                             unsigned long long& hash, std::string& why);
    // Init's correction step (see the .cpp); Init and BeginConfigure run it.
    void ApplyCorrectionStep();
    // The re-apply of the stored path's sample to a driver that holds it.
    void ReapplyPathSample();
    // Init, inside its std::logic_error handler.
    BOOL InitBody(BOOL bForSimultaneousMeasures);
    // CancelConfigure and CancelConfigureBeforeClear.
    void RestoreSnapshot(bool reapplyDriverSample);
    // Calibrate past its Init, inside its std::logic_error handler.
    // *calibrated (when given): true once m_meter->calibrate() has run; false when
    // the driver listed nothing to do (empty instructions), which still returns true.
    bool CalibrateDevice(bool* calibrated = NULL);
    // The FILE-source fields of a record: source, description (the sample's display,
    // else its description, else m_spectralCorrectionDesc), file hash, observer and
    // meter serial. The caller sets the matrices and the basis. knownHash: the hash of
    // the bytes the caller just read from `path` (else the file is hashed here).
    void MakeFileRecord(const CString& path, const SpectralSample* ss, SpectralCorrectionRecord& rec,
                        const unsigned long long* knownHash = NULL);
    // The path rule (SpectralRecordFromPathFile) on bytes just hashed; drops the path
    // and returns false when they are not the record's file.
    bool KeepPathIfRecordFile(bool hashed, unsigned long long hash);
    // The same rule once per (path, record) pair.
    bool CheckPathAgainstRecord();
    // The one path drop of the rule, for Sync and Init's re-apply alike.
    void DropPathNotRecordFile();
    // The invariant (SpectralRecordApplied), enforced once at the end of Init's
    // correction step: a record nothing applies on this meter is removed.
    // driverAppliedRecord: the record at the start of the step was one the driver
    // applied (basis not NATIVE), so the readings went through it.
    void EnforceRecordApplied(bool driverAppliedRecord);
    // PlainDisplayTypeEntry over the meter's current list, m_DisplayType preferred.
    int FindPlainDisplayType();
    // The Display Type entry's text ("" when the meter cannot say).
    std::string DisplayTypeText(UINT index);
    // The list index whose text is `text`; -1 when absent or `text` is empty.
    int FindDisplayTypeByText(const std::string& text);
    // The record is the selected corrected entry's, for this unit and observer, and
    // the base it was derived on is known: nothing to derive again.
    bool DisplayTypeRecordIsCurrent();
};

#endif // !defined(AFX_ARGYLLSENSOR_H__1493C213_6A02_44C5_8EB7_55B469092E14__INCLUDED_)
