/////////////////////////////////////////////////////////////////////////////
// Copyright (c) 2012 HCFR Project.  All rights reserved.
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
//    John Adcock
//    Ian C
/////////////////////////////////////////////////////////////////////////////

// ArgyllMeterWrapper.h: Wrapper for the argyll spectro library.
//
//////////////////////////////////////////////////////////////////////


#include "ArgyllMeterWrapper.h"
#include "CriticalSection.h"
#include "LockWhileInScope.h"
#include <stdexcept>
#include "libHCFR/SpectralCorrection.h"

#ifndef SALONEINSTLIB
#define SALONEINSTLIB
#endif
#ifndef ENABLE_USB
#define ENABLE_USB
#endif
#ifndef ENABLE_FAST_SERIAL
#define ENABLE_FAST_SERIAL
#endif
#if defined(_MSC_VER)
#pragma warning(disable:4200)
#include <winsock.h>
#endif
#include "numsup.h"
#include "xspect.h"
#include "inst.h"
#include "i1d3.h"
#include "hidio.h"
#include "conv.h"
#include "ccss.h"
#include <fcntl.h>
//#include "spyd2setup.h"
#include "spyd2.h"
//#undef SALONEINSTLIB
#include "libHCFR/MeterCalibrationRule.h"
#include "libHCFR/MeterCorrectionStep.h"
// HCFR's resource ids (the language DLL's strings), included after the driver
// headers so its macros cannot reach them.
#include "resource.h"

// MeterCalibrationRule restates two driver constants without the driver types.
static_assert(MeterCalibrationRule::NonDeferrableMask == (unsigned int)inst_calt_n_dfrble_mask,
              "MeterCalibrationRule::NonDeferrableMask must equal inst_calt_n_dfrble_mask");
static_assert(MeterCalibrationRule::EmissiveDark == (unsigned int)inst_calt_em_dark,
              "MeterCalibrationRule::EmissiveDark must equal inst_calt_em_dark");
// MeterCorrectionStep restates three Display Type flags without the driver types.
static_assert(MeterCorrectionStep::kFlagMtx == (unsigned int)inst_dtflags_mtx,
              "MeterCorrectionStep::kFlagMtx must equal inst_dtflags_mtx");
static_assert(MeterCorrectionStep::kFlagCcss == (unsigned int)inst_dtflags_ccss,
              "MeterCorrectionStep::kFlagCcss must equal inst_dtflags_ccss");
static_assert(MeterCorrectionStep::kFlagCcmx == (unsigned int)inst_dtflags_ccmx,
              "MeterCorrectionStep::kFlagCcmx must equal inst_dtflags_ccmx");


namespace
{
    // A string from the HCFR resources in use (the language DLL), in that
    // language. The English text is the fallback for a process without HCFR's
    // resources (the UnitTests executable links this library); localized says
    // which one was returned.
    std::string ResourceText(UINT id, const char* english, bool* localized)
    {
        CString s;
        if ( AfxGetModuleState()->m_hCurrentResourceHandle != NULL && s.LoadString(id) && !s.IsEmpty() )
        {
            if ( localized )
                *localized = true;
            return std::string((LPCSTR)s);
        }
        if ( localized )
            *localized = false;
        return english;
    }

    void warning_imp(void *cntx, struct _a1log *p, char *fmt, va_list args) 
    {
        ArgyllLogMessage("Debug", fmt, args);
    }

    void verbose_imp(void *cntx, struct _a1log *p, char *fmt, va_list args) 
    {
        ArgyllLogMessage("Trace", fmt, args);
    }

    // get called for errors in argyll
    // can be called in normal situations
    // like no meters found or wrong drivers
    // convert to c++ exception
    void error_imp(void *cntx, struct _a1log *p, char *fmt, va_list args)
    {
        ArgyllLogMessage("Debug", fmt, args);
    }

    // printf-style front end to ArgyllLogMessage, which takes a va_list
    void wrapperLog(const char *fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        ArgyllLogMessage("Debug", const_cast<char *>(fmt), args);
        va_end(args);
    }

    // check an actual inst code is a particular reason
    bool isInstCodeReason(inst_code fullInstCode, inst_code partialInstCode)
    {
        return ((fullInstCode & inst_mask) == partialInstCode);
    }
   
    class ArgyllMeters
    {
    private:
        CriticalSection m_MeterCritSection;
        std::vector<ArgyllMeterWrapper*> m_meters;
        icompaths* m_ComPaths;
        std::vector<std::string> m_excludedComNums;	// normalized "COMn" of ports to skip (pattern generators)
        // Extract a normalized "COMn" token from a serial path/name ("\\.\COM3", "COM3", "com3"
        // -> "COM3"); empty if none. Comparing the whole number avoids "COM3" matching "COM30".
        static std::string normComName(const char* s)
        {
            if (!s) return std::string();
            std::string in(s);
            for (size_t i = 0; i + 3 <= in.size(); ++i)
            {
                if ((in[i] == 'c' || in[i] == 'C') && (in[i+1] == 'o' || in[i+1] == 'O') && (in[i+2] == 'm' || in[i+2] == 'M'))
                {
                    size_t j = i + 3; std::string num;
                    while (j < in.size() && in[j] >= '0' && in[j] <= '9') num += in[j++];
                    if (!num.empty()) return std::string("COM") + num;
                }
            }
            return std::string();
        }
        ArgyllMeters() :
            m_ComPaths(0)
        {
        }
        ~ArgyllMeters()
        {
            for(size_t i(0); i < m_meters.size(); ++i)
            {
                delete m_meters[i];
            }
            m_meters.clear();
            if(m_ComPaths)
            {
                m_ComPaths->del(m_ComPaths);
            }
        }
    public:
        static ArgyllMeters& getInstance()
        {
            static ArgyllMeters theInstance;
            return theInstance;
        }

        void setExcludedPorts(const std::vector<std::string>& comPorts)
        {
            CLockWhileInScope usingThis(m_MeterCritSection);
            m_excludedComNums.clear();
            for (size_t i = 0; i < comPorts.size(); ++i)
            {
                std::string n = normComName(comPorts[i].c_str());
                if (!n.empty()) m_excludedComNums.push_back(n);
            }
        }

        std::vector<ArgyllMeterWrapper*> getDetectedMeters(std::string& errorMessage)
        {
            CLockWhileInScope usingThis(m_MeterCritSection);
            g_log->loge = error_imp;
            g_log->logd = warning_imp;
            g_log->logv = verbose_imp;
            errorMessage = "";

            // only detect meters once if some are found
            // means that we don't support an extra meter being adding during the
            // run at the moment, but I can live with this
            if(m_meters.empty())
            {
                CWaitCursor wait;
                if (m_ComPaths != 0)
                {
                    m_ComPaths->del(m_ComPaths);
                }

                m_ComPaths = new_icompaths(g_log);
                if (m_ComPaths == 0)
                {
                    throw std::logic_error("Can't create new icompaths");
                }
                
                for (int i(0); i != m_ComPaths->npaths; ++i)
                {
                    // Skip ports registered as pattern generators (DVDO/Murideo). Probing them
                    // would open the port and stall on Argyll's per-port init_coms timeout while
                    // waiting for a meter reply that never comes. Match on the serial path's COMn.
                    if (!m_excludedComNums.empty())
                    {
                        std::string com = normComName(m_ComPaths->paths[i]->spath);
                        if (com.empty()) com = normComName(m_ComPaths->paths[i]->name);
                        bool excluded = false;
                        for (size_t x = 0; x < m_excludedComNums.size() && !excluded; ++x)
                            excluded = (com == m_excludedComNums[x]);
                        if (excluded) continue;
                    }

                    _inst* meter = 0;
                    try
                    {
                        meter = new_inst(m_ComPaths->paths[i], 0, g_log, 0, 0);
                    }
                    catch(std::logic_error&)
                    {
                        throw std::logic_error("No meter found at detected port- Create new Argyll instrument failed with severe error");
                    }
                    if(meter != NULL)
                    {
                        try
                        {
                            inst_code instCode = meter->init_coms(meter, baud_38400, fc_nc, 15.0);
                            if(instCode == inst_ok)
                            {
                                m_meters.push_back(new ArgyllMeterWrapper(meter));
                            }
                            else
                            {
                                meter->del(meter);
                                errorMessage += "Starting communications with the meter failed. ";
                            }
                        }
                        catch(std::logic_error& e)
                        {
                            meter->del(meter);
                            errorMessage += "Incorrect driver - Starting communications with the meter failed with severe error. ";
                            errorMessage += e.what();
                        }
                    }
                }
            }

            std::vector<ArgyllMeterWrapper*> result(m_meters);
            return result;
        }
    };
}

ArgyllMeterWrapper::ArgyllMeterWrapper(_inst* meter) :
    m_readingType(DISPLAY),
    m_meter(meter),
    m_nextCalibration(0),
    m_meterType(meter->get_itype(meter)),
	m_Adapt(0),
    m_errorBoxShown(false),
    m_startCount(0),
    m_displayType(-1)	// no display type selected yet (resetSpectralSample reads it)
    
{
}

ArgyllMeterWrapper::~ArgyllMeterWrapper()
{
    if(m_meter)
    {
        m_meter->del(m_meter);
        m_meter = 0;
    }
}

bool ArgyllMeterWrapper::connectAndStartMeter(std::string& errorDescription, eReadingType readingType, CString SpectralType, bool debugmode, double int_time, bool refresh, bool intTimeNotice)
{
   inst_code instCode;
   // A start sets the driver's mode, successful or not (getStartCount).
   ++m_startCount;
   if (debugmode)
    {
        // icom / icom->log can be NULL before init_inst() for some meters (e.g.
        // the i1d3 over HID), so guard the derefs — the unguarded version was a
        // pre-existing access violation when Debug was enabled. Route m_meter->log
        // too so the driver's a1logd() output still reaches HCFR.log even when the
        // comms log isn't available yet.
        if (m_meter->icom != NULL && m_meter->icom->log != NULL)
        {
            m_meter->icom->log->verb = 3;
            m_meter->icom->log->debug = 6;
            m_meter->icom->log->logd = m_meter->icom->log->loge;
            m_meter->icom->log->logv = m_meter->icom->log->loge;
        }
        if (m_meter->log != NULL)
        {
            m_meter->log->verb = 3;
            m_meter->log->debug = 6;
            m_meter->log->logd = m_meter->log->loge;
            m_meter->log->logv = m_meter->log->loge;
        }
    }

    instCode = m_meter->get_set_opt(m_meter, inst_opt_set_filter, inst_opt_filter_none);
// allow this function to be called repeatedly on a meter
    if(!m_meter->inited)
    {
		instType Spyder = m_meter->get_itype(m_meter);
        if ( Spyder == instSpyder1 || Spyder == instSpyder2)
		if (setup_spyd2(Spyder == instSpyder1?0:1) == 2)
			MessageBox(NULL,"WARNING: This file contains a proprietary firmware image, and may not be freely distributed !","Loaded PLD",MB_OK);

        instCode = m_meter->init_inst(m_meter);
        if(instCode != inst_ok)
        {
			MessageBox(NULL, m_meter->interp_error(m_meter,instCode), "init_inst",MB_OK);
            m_errorBoxShown = true;
            m_meter->del(m_meter);
            m_meter = 0;
            errorDescription = "Failed to initialize the instrument";
            return false;
        }
    }

    // get the meter capabilties, note these may change after set_mode
    inst_mode capabilities(inst_mode_none);
    inst2_capability capabilities2(inst2_none);
    inst3_capability capabilities3(inst3_none);
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);

    // create a suitable mode based on the requested display type
    inst_mode mode = inst_mode_none;
    if (capabilities & inst_mode_emission)
    {
        if(readingType == TELEPHOTO)
        {
            // prefer tele but fall back to spot for PROJECTOR
            //TODO add other projector modes
            if(capabilities & inst_mode_tele)
            {
                mode = inst_mode_emis_tele;
            }
            else if(capabilities & inst_mode_spot)
            {
                mode = inst_mode_emis_spot;
                readingType = DISPLAY;
            }
        }
        else if (readingType == DISPLAY)
        {
            // prefer spot but fall back to tele if user wants DISPLAY
            if(capabilities & inst_mode_spot)
            {
                mode = inst_mode_emis_spot;
            }
            else if(capabilities & inst_mode_tele)
            {
                mode = inst_mode_emis_tele;
                readingType = TELEPHOTO;
            }
        }
        else //(AMBIENT)
        {
            // prefer ambient but fall back to spot if user wants AMBIENT
            if(capabilities & inst_mode_ambient)
            {
                mode = inst_mode_emis_ambient;
            }
            else if(capabilities & inst_mode_spot)
            {
                mode = inst_mode_emis_spot;
                readingType = DISPLAY;
            }
        }
        m_readingType = readingType;
    }

    // make sure we've got a valid mode
    if(mode == inst_mode_none)
    {
        m_meter->del(m_meter);
        m_meter = 0;
        errorDescription = "Unsuitable meter type";
        return false;
    }

    // set the desired mode
    // 
    // Omardris: Workarround Jeti => fix mode "inst_mode_emis_tele"
    if (m_meterType == instSpectraval || m_meterType == instSpecbos || m_meterType == instSpecbos2501)
        mode = inst_mode_emis_tele;

    instCode = m_meter->set_mode(m_meter, mode);
    if(instCode != inst_ok)
    {
        m_meter->del(m_meter);
        m_meter = 0;
        errorDescription = "Couldn't set display mode";
        return false;
    }

    //reget the capabilties as it may be mode dependant
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);

    if ((capabilities & inst_mode_spectral) != 0)
    {
        mode = (inst_mode)(mode | inst_mode_spectral);
        instCode = m_meter->set_mode(m_meter, mode);
        if(instCode != inst_ok)
        {
            m_meter->del(m_meter);
            m_meter = 0;
            errorDescription = "Couldn't set meter mode";
            return false;
        }
    }

    instCode = m_meter->get_set_opt(m_meter, inst_opt_trig_prog);
    if(instCode != inst_ok)
    {
        m_meter->del(m_meter);
        m_meter = 0;
        errorDescription = "Couldn't set trigger mode";
        return false;
    }
    
    if (doesMeterSupportSpectralSamples() && setObType(SpectralType))
    {
        instCode = m_meter->get_set_opt(m_meter, inst_opt_set_ccss_obs, static_cast<icxObserverType>(m_obType) , 0);
        if (instCode != inst_ok)
        {
            MessageBox(NULL,m_meter->inst_interp_error(m_meter,instCode),"Error setting observer",MB_OK);
            m_errorBoxShown = true;
            m_meter->del(m_meter);
            m_meter = 0;
            errorDescription = "Couldn't set observer mode";
            return false;
        }
    }

    //custom inttime for d3 meters
    if ( (m_meterType == instI1Disp3 || m_meterType == instColorMunki) && isColorimeter() )
    {
        double ref_rate, i_time;
        int n;
        double minint;
        if (int_time == 0.0)
            minint = 0.4;
        else
            minint = int_time;

        if (refresh)
        {//refresh mode, mimic argyllcms
            if (isRefresh())
            {
                inst_code ev;
                ev = m_meter->get_refr_rate(m_meter, &ref_rate);
    		    n = (int)ceil(minint*ref_rate);
                i_time = n / ref_rate;
            }
            else
            {
                i_time = minint;
            }
        }
        else
        {
            if (int_time == 0.0)
                i_time = 0.0; //will reset to argyll defaults in meter code
            else
                i_time = int_time;
        }
            double c_it;
            instCode = m_meter->get_set_opt(m_meter, inst_opt_get_min_int_time, &c_it);
            instCode = m_meter->get_set_opt(m_meter, inst_opt_set_min_int_time, i_time);
            if (instCode != inst_ok)
            {
                MessageBox(NULL,m_meter->inst_interp_error(m_meter,instCode),"Integration time set error", MB_OK);
                m_errorBoxShown = true;
                m_meter->del(m_meter);
                m_meter = 0;
                errorDescription = "Couldn't set trigger mode";
                return false;
            }
            if (i_time != c_it && debugmode && intTimeNotice)
            {
                char t [50];
                if (i_time != 0.0)
                    sprintf(t,"New integration time is %f seconds.",i_time);
                else
                    sprintf(t,"New integration time is %f seconds.",c_it);
                MessageBox(NULL,t,"Integration time set",MB_OK);
            }
    }
	// clear ccss if needed
//	if (getDisplayType() <= 1 && doesMeterSupportSpectralSamples() )
//	{		
//        MessageBox(NULL, m_meter->inst_interp_error(m_meter, m_meter->col_cal_spec_set(m_meter, NULL, NULL)),"Reset ccss",MB_OK);
//		setDisplayType(getDisplayType());
//	}
	// reset the calibration
    m_nextCalibration = 0;
    return true;
}

bool ArgyllMeterWrapper::doesMeterSupportCalibration()
{
    checkMeterIsInitialized();
    return calibrationCapabilityListed();
}

// See MeterCalibrationRule.h for why the non-deferrable available calibrations of
// the current mode are exactly what a calibrate() does. Asks nothing of a driver
// that is gone or not started (checkMeterIsInitialized would start it).
int ArgyllMeterWrapper::getCalibrationAvailability()
{
    if ( !isMeterStillValid() || !m_meter->inited )
        return MeterCalibrationRule::CAL_UNKNOWN;
    inst_cal_type needed(inst_calt_none);
    inst_cal_type available(inst_calt_none);
    const bool queryOk = ( m_meter->get_n_a_cals(m_meter, &needed, &available) == inst_ok );
    return MeterCalibrationRule::FromDriver(queryOk, calibrationCapabilityListed(), (unsigned int)available);
}

bool ArgyllMeterWrapper::calibrationCapabilityListed()
{
    inst_mode capabilities(inst_mode_none);
    inst2_capability capabilities2(inst2_none);
    inst3_capability capabilities3(inst3_none);
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);
    return (IMODETST(capabilities, inst_mode_calibration) || 
            IMODETST(capabilities2, inst2_meas_disp_update) ||
            IMODETST(capabilities2, inst2_get_refresh_rate) ||
            IMODETST(capabilities2, inst2_emis_refr_meas) ||
            IMODETST(capabilities2, inst2_disptype) );
}

CColor ArgyllMeterWrapper::getLastReading() const
{
    return m_lastReading;
}

int ArgyllMeterWrapper::getNumberOfDisplayTypes()
{
    checkMeterIsInitialized();
    inst_mode capabilities(inst_mode_none);
    inst2_capability capabilities2(inst2_none);
    inst3_capability capabilities3(inst3_none);
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);
    if(IMODETST(capabilities, inst_mode_emission))
    {
        inst_disptypesel* displayTypes;
        int numItems;
        if (m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 0) != inst_ok) 
        {
            return 0;
        }
        return numItems;
    }
    else
    {
        return 0;
    }
}

const char* ArgyllMeterWrapper::getDisplayTypeText(int displayModeIndex)
{
    checkMeterIsInitialized();
    inst_mode capabilities(inst_mode_none);
    inst2_capability capabilities2(inst2_none);
    inst3_capability capabilities3(inst3_none);
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);
    if(IMODETST(capabilities, inst_mode_emission))
    {
        inst_disptypesel* displayTypes;
        int numItems;
        if (m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 0) != inst_ok) 
        {
            return "Invalid Display Type";
        }
        if(displayModeIndex >= numItems)
        {
            return "Invalid Display Type";
        }
        return displayTypes[displayModeIndex].desc;
    }
    else
    {
        return "Invalid Display Type";
    }
}


int ArgyllMeterWrapper::getDisplayType() const
{
    return m_displayType;
}

// Index of the entry the driver flags inst_dtflags_default in its display type
// list, or 0 when it lists none (an i1d3 with its diffuser over the sensor lists
// no types at all: i1d3_get_disptypesel returns 0 entries while p->dpos is set).
int ArgyllMeterWrapper::getDefaultDisplayType()
{
    checkMeterIsInitialized();
    inst_disptypesel* displayTypes = NULL;
    int numItems = 0;
    if (m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 0) != inst_ok || displayTypes == NULL)
        return 0;
    for (int i = 0; i < numItems; i++)
    {
        if (displayTypes[i].flags & inst_dtflags_default)
            return i;
    }
    return 0;
}

int ArgyllMeterWrapper::getReadingType() const
{
    return m_readingType;
}

void ArgyllMeterWrapper::setDisplayType(int displayMode)
{
    int numTypes(getNumberOfDisplayTypes());

    if(numTypes > 0 && displayMode < numTypes)
    {
        m_displayType = displayMode;
        inst_code instCode = m_meter->set_disptype(m_meter, displayMode);
        // Setting the display type drops any loaded spectral sample: for the i1d3,
        // set_disp_type -> i1d3_set_matcal frees p->samples unconditionally, and
        // set_cal then falls back to the built-in calibration. Forget our "already
        // loaded" marker with it, or the next loadSpectralSample returns early on a
        // matching description and the correction is silently gone - which is what
        // happened on every Init (one setDisplayType, then one loadSpectralSample).
        m_SampleDescription.clear();
        if(instCode != inst_ok)
        {
            MessageBox(NULL, m_meter->inst_interp_error(m_meter, instCode),"Set display type error",MB_OK);
            if (instCode != inst_wrong_setup) //special case for ccmx without base type
            {
                // The box is this failure's message (errorBoxShown); after the
                // inst_wrong_setup box no failure follows, so it sets nothing.
                m_errorBoxShown = true;
                throw std::logic_error("Set Display Type failed");
            }
        }
    } 
}

int ArgyllMeterWrapper::getNumberOfObTypes()
{
    return icxOT_MAX;
}

const char* ArgyllMeterWrapper::getObTypeText(int obTypeInt)
{
    return standardObserverDescription((icxObserverType) obTypeInt);
}

void ArgyllMeterWrapper::setObType(int obTypeInt)
{
    m_obType = obTypeInt;
}

int ArgyllMeterWrapper::getObType()
{
    return m_obType;
}

bool ArgyllMeterWrapper::setObType(CString SpectralType)
{
    icxObserverType obType=icxOT_default;

 /*
    if (SpectralType == "CIE 1931 2 deg")
        obType=icxOT_CIE_1931_2;
    if (SpectralType == "CIE 1964 10 deg")
        obType=icxOT_CIE_1964_10;
    if (SpectralType == "CIE 2012 2 deg")
        obType=icxOT_CIE_2012_2;
    if (SpectralType == "CIE 2012 10 deg")
        obType=icxOT_CIE_2012_10;
#ifndef SALONEINSTLIB
    if (SpectralType == "Stiles&Burch 2 deg")
        obType=icxOT_Stiles_Burch_2;
    if (SpectralType == "Judd&Vos 2 deg")
        obType=icxOT_Judd_Vos_2;
    if (SpectralType == "CIE 1964 10/2 deg comp")
        obType=icxOT_CIE_1964_10c;
    if (SpectralType == "Shaw&Fairchild 2 deg")
        obType=icxOT_Shaw_Fairchild_2;
    if (SpectralType == "Stockman and Sharpe 2006 10 deg")
        obType=icxOT_Stockman_Sharpe_2006_10;
#endif *//* !SALONEINSTLIB*/
    for (; obType < icxOT_MAX; obType = (icxObserverType) (obType + 1)) {
        if (SpectralType == standardObserverDescription(obType))
            break;
    }
    if (obType == icxOT_MAX) {
        //obType = icxOT_default;
        return false;
    }
	if (obType != m_obType || !isColorimeter())
    {
        m_obType = obType;
        return true;
    }
    
    return true;
}

ArgyllMeterWrapper::eMeterState ArgyllMeterWrapper::takeReading(CString SpectralType)
{
    checkMeterIsInitialized();
    ipatch argyllReading;
	xsp2cie *sp2cie = NULL;			/* default conversion */
	xspect cust_illum;				/* Custom illumination spectrum */
    inst_code instCode;

	if (!isColorimeter()) //needs to be set each time
    {
        if (setObType(SpectralType))		
//            MessageBox(NULL,"Set observer to "+SpectralType,"Setting observer",MB_OK);
//        if ((sp2cie = new_xsp2cie(icxIT_none, &cust_illum, static_cast<icxObserverType>(m_obType), NULL, icSigXYZData,
//			                           icxNoClamp)) == NULL)
        if ((sp2cie = new_xsp2cie(icxIT_none, (int)6500, &cust_illum, static_cast<icxObserverType>(m_obType), NULL, icSigXYZData,
			                           icxNoClamp)) == NULL)
            MessageBox(NULL,"Creation of sp2cie object failed","Error setting observer",MB_OK);
    }

	instCode = m_meter->read_sample(m_meter, "SPOT", &argyllReading, instNoClamp);
    if(isInstCodeReason(instCode, inst_needs_cal))
    {
        // try autocalibration - we might get lucky
        m_nextCalibration = 0;
        inst_cal_type calType(inst_calt_needed);
        inst_calc_id_type calcidtype(inst_calc_id_none);
        instCode = m_meter->calibrate(m_meter, &calType, (inst_cal_cond*)&m_nextCalibration, &calcidtype, m_calibrationMessage);
        // if that didn't work tell the user
        if(isInstCodeReason(instCode, inst_cal_setup))
        {
            return NEEDS_MANUAL_CALIBRATION;
        }
        if(instCode != inst_ok)
        {
            throw std::logic_error("Automatic calibration failed");
        }
        // otherwise try reading again
        instCode = m_meter->read_sample(m_meter, "SPOT", &argyllReading, instClamp);
        if(isInstCodeReason(instCode, inst_needs_cal))
        {
            // this would be an odd situation and will need
            // further investigation to work out what to do about it
            throw std::logic_error("Automatic calibration succeed but reading then failed wanting calibration again");
        }
    }

    if(isInstCodeReason(instCode, inst_wrong_config))
    {
        return INCORRECT_POSITION;
    }
    if(instCode != inst_ok || !argyllReading.XYZ_v)
    {
        throw std::logic_error("Taking Reading failed");
    }
    if (!isColorimeter() && sp2cie != NULL)
        sp2cie->convert(sp2cie, argyllReading.XYZ, &argyllReading.sp);
    m_lastReading.ResetSpectrum();

    double X=argyllReading.XYZ[0];
    double Y=argyllReading.XYZ[1];
    double Z=argyllReading.XYZ[2];

    //Simple low-light averager    
    int cnt = 0;
	if (m_Adapt)
    {
        if (Y < 1.0)
            cnt = 4; // 5 samples
        else if (Y < 2.0)
            cnt = 3; // 4 samples
        else if (Y < 5.0)
            cnt = 2; // 3 samples
        else if (Y < 10.0)
            cnt = 1; // 2 samples

        if (cnt > 0)
        {
            int nGood = 0;
            for(int i(0); i < cnt; ++i)
            {
                instCode = m_meter->read_sample(m_meter, "SPOT", &argyllReading, instNoClamp);
                if (instCode != inst_ok)
                    continue;
                if (!isColorimeter() && sp2cie != NULL)
                    sp2cie->convert(sp2cie, argyllReading.XYZ, &argyllReading.sp);
                X+=argyllReading.XYZ[0];
                Y+=argyllReading.XYZ[1];
                Z+=argyllReading.XYZ[2];
                ++nGood;
            }
            cnt = nGood; // average only over samples that actually succeeded
        }
    }
    X = X / (cnt+1);
    Y = Y / (cnt+1);
    Z = Z / (cnt+1);
    
    m_lastReading = CColor(X, Y, Z);
    if(argyllReading.sp.spec_n > 0)
    {
        int shortWavelength((int)(argyllReading.sp.spec_wl_short + 0.5));
        int longWavelength((int)(argyllReading.sp.spec_wl_long + 0.5));
        double bandWidth( (double)(longWavelength - shortWavelength) / (double) (argyllReading.sp.spec_n - 1) );
        CSpectrum spectrum(argyllReading.sp.spec_n, shortWavelength, longWavelength, bandWidth, argyllReading.sp.spec);
        m_lastReading.SetSpectrum(spectrum);
    }
	if (sp2cie != NULL)
		sp2cie->del(sp2cie);
    return READY;
}

ArgyllMeterWrapper::eMeterState ArgyllMeterWrapper::calibrate()
{
   checkMeterIsInitialized();
    m_calibrationMessage[0] = '\0';
    inst_cal_type calType(inst_calt_available);
    inst_calc_id_type calcidtype(inst_calc_id_none);
    if (dark_only)
            calType = inst_calt_em_dark;
    inst_code instCode = m_meter->calibrate(m_meter, &calType, (inst_cal_cond*)&m_nextCalibration, &calcidtype, m_calibrationMessage);
    if(isInstCodeReason(instCode, inst_cal_setup))
    {
        // special case for colormunki when calibrating the
        // error is a setup one if the meter is in wrong position
        if(m_meterType == instColorMunki && instCode == (inst_code)0xf42)
        {
            return INCORRECT_POSITION;
        }
        else
        {
            return NEEDS_MANUAL_CALIBRATION;
        }
    }
    if(instCode == inst_wrong_config)
    {
        return INCORRECT_POSITION;
    }
    if(instCode != inst_ok)
    {
		MessageBox(NULL, m_meter->interp_error(m_meter, instCode), "Calibration Failed!", MB_OK);
        m_errorBoxShown = true;
        throw std::logic_error("Calibration failed");
    }
    //check if we need to try and get refresh rate
    if (m_nextCalibration == inst_calc_emis_80pc)
    {
        char s_int [ 256 ];
	    double refr;
	    inst_code ev;
		//auto-generate 80% pattern
        if (m_meterType != instI1Disp3)
            takeReading("Default"); //need a pre-read for d1, d2, dtp refresh mode but not needed for display pro
		ev = m_meter->get_refr_rate(m_meter, &refr);
        if (ev == inst_ok)
        {
            sprintf(s_int,"Refresh rate found: %f Hz",refr);
            MessageBox(NULL, s_int , "Refresh measurement performed", MB_OK);
        }
        else
        {
            MessageBox(NULL, "No discernible refresh rate found", "Refresh measurement performed", MB_OK);
        }
    }
    return READY;
}

std::string ArgyllMeterWrapper::getCalibrationInstructions(bool isHiRes, bool* textIsLocalized)
{
    checkMeterIsInitialized();
    if ( textIsLocalized )
        *textIsLocalized = false;
    const bool i1ProFamily = ( m_meterType == instI1Pro || m_meterType == instI1Pro2 || m_meterType == instI1Pro3 );
    inst_code instCode(inst_ok);
    if(m_nextCalibration == 0)
    {
        inst_cal_type calType(inst_calt_available);
        inst_calc_id_type calcidtype(inst_calc_id_none);
        dark_only = FALSE;
		if (m_meterType == instEX1) dark_only = TRUE;

        instCode = m_meter->calibrate(m_meter, &calType, (inst_cal_cond*)&m_nextCalibration, &calcidtype, m_calibrationMessage);

        // The i1Pro family's white tile question, asked only when it is a real
        // choice (MeterCalibrationRule::AskSkipWhiteTile): Hi-Res off, and the
        // driver's first condition for the available calibrations is the white
        // tile. The call above performed nothing: every step of the i1Pro and
        // i1Pro3 calibrate() waits for its condition (none was given), and the
        // driver asks for the tile first whenever a calibration it would do is
        // made on it - the high resolution reflective fine calibration
        // (inst_calt_ref_white) or, on an i1Pro 2 or i1Pro 3, the wavelength
        // calibration (i1pro_imp.c and i1pro3_imp.c, "Make sure there's the right
        // condition for any remaining calibrations"). Skipping it asks for the
        // emissive dark calibration alone. With Hi-Res on the driver's request is
        // taken as it is: no question.
        if ( i1ProFamily && !isHiRes && isInstCodeReason(instCode, inst_cal_setup) )
        {
            const bool asksWhiteTile = ( ( m_nextCalibration & inst_calc_cond_mask ) == inst_calc_man_ref_white );
            inst_cal_type needed(inst_calt_none);
            inst_cal_type available(inst_calt_none);
            if ( asksWhiteTile
              && m_meter->get_n_a_cals(m_meter, &needed, &available) == inst_ok
              && MeterCalibrationRule::AskSkipWhiteTile(i1ProFamily, isHiRes, asksWhiteTile, (unsigned int)available) )
            {
                const std::string question = ResourceText(IDS_ARGYLL_WHITE_TILE_SKIP,
                    "Skip the white tile calibration?\n\nIf you skip it, only the dark calibration is made, and the calibrations that need the tile (the wavelength calibration of an i1Pro 2 or i1Pro 3, and the high resolution fine calibration) keep their previous values.", NULL);
                const std::string title = ResourceText(IDS_ARGYLL_WHITE_TILE_TITLE, "White tile calibration", NULL);
                CWnd* owner = CWnd::GetSafeOwner(NULL);
                if ( IDYES == ::MessageBox(owner ? owner->GetSafeHwnd() : NULL, question.c_str(), title.c_str(), MB_YESNO | MB_ICONQUESTION) )
                {
                    calType = inst_calt_em_dark;
                    dark_only = TRUE;
                    m_nextCalibration = 0;
                    calcidtype = inst_calc_id_none;
                    m_calibrationMessage[0] = '\0';
                    instCode = m_meter->calibrate(m_meter, &calType, (inst_cal_cond*)&m_nextCalibration, &calcidtype, m_calibrationMessage);
                }
            }
        }
		if(instCode == inst_ok || isInstCodeReason(instCode, inst_unsupported))
        {
            // we don't need to do anything
            // and we are now calibrated
  		    if (isInstCodeReason(instCode, inst_unsupported))
				MessageBox(NULL, m_meter->inst_interp_error(m_meter, instCode), "Calibration message", MB_OK);
			else
				MessageBox(NULL, "No calibrations needed.", "Calibration message", MB_OK);
            return "";
        }
        if(!isInstCodeReason(instCode, inst_cal_setup))
        {
            throw std::logic_error("Automatic calibration failed");
        }
        // otherwise drop through here
    }
    switch(m_nextCalibration)
    {
        case inst_calc_none:
            return "No particular calibration setup or unknown";
        case inst_calc_uop_ref_white:
            return "user operated reflective white calibration";
        case inst_calc_uop_trans_white:
            return ResourceText(IDS_ARGYLL_CAL_UOP_TRANS_WHITE, "user operated transmissive white calibration", textIsLocalized);
        case inst_calc_uop_trans_dark:
            return ResourceText(IDS_ARGYLL_CAL_UOP_TRANS_DARK, "user operated transmissive dark calibration", textIsLocalized);
        case inst_calc_uop_mask:
            return "user operated calibration mask";
        case inst_calc_man_ref_white:
            return "place instrument on reflective white reference";
        case inst_calc_man_ref_whitek:
            return "click instrument on reflective white reference";
        case inst_calc_man_ref_dark:
            return "place instrument in dark not close to anything";
        case inst_calc_man_em_dark:
            // The i1Pro family has no cap; the drivers of the other meters that ask
            // for this (DTP92, EX1, K10, SpyderX, SpyderX2) do not say whether theirs has one.
            if ( i1ProFamily )
                return ResourceText(IDS_ARGYLL_CAL_DARK_NO_CAP,
                    "Place the instrument face down on a dark, opaque surface so that no light reaches its sensor, then click OK.", textIsLocalized);
            return ResourceText(IDS_ARGYLL_CAL_DARK_COVER,
                "Cover the instrument's sensor so that no light reaches it (with its cap if it has one, or face down on a dark, opaque surface), then click OK.", textIsLocalized);
        case inst_calc_man_cal_smode:
            return "Put instrument sensor in calibration position";
        case inst_calc_man_trans_white:
            return "place instrument on transmissive white reference";
        case inst_calc_man_trans_dark:
            return "place instrument on transmissive dark reference";
        case inst_calc_man_man_mask:
            return "user configured calibration mask";
        case inst_calc_emis_white:
            return "Provide a white display test patch";
		case 	inst_calc_emis_80pc: 
			return "Provide an 80% or greater white test patch";
        case inst_calc_emis_grey:
            return "Provide a grey display test patch";
        case inst_calc_emis_grey_darker:
            return "Provide a darker grey display test patch";
        case inst_calc_emis_grey_ligher:
            return ResourceText(IDS_ARGYLL_CAL_GREY_LIGHTER, "Provide a lighter gray display test patch", textIsLocalized);
        case inst_calc_emis_mask:
            return "Display provided reference patch";
        case inst_calc_man_am_dark:
            return "Place cap over ambient sensor (wl calib capable)";
        case inst_calc_change_filter:
            return std::string("Filter needs changing on device - ") + m_calibrationMessage;
        case inst_calc_message:
            return m_calibrationMessage;
    }
    return "Unknown state";
}

void ArgyllMeterWrapper::checkMeterIsInitialized()
{
    if(!m_meter)
    {
        throw std::logic_error("Meter not initialized");
    }
    if(!m_meter->inited)
    {
        std::string errorDescription;
        if(!connectAndStartMeter(errorDescription, m_readingType, "Default", false, 0.0, false))
        {
            throw std::logic_error(errorDescription);
        }
    }
}

std::string ArgyllMeterWrapper::getIncorrectPositionInstructions()
{
    return "Meter is in incorrect position";
}

void ArgyllMeterWrapper::setHiResMode(bool enableHiRes)
{
    checkMeterIsInitialized();
    // only suported on i1Pro and colormunki (photo not display)
    // but just do nothing otherwise
    if(doesSupportHiRes())
    {
        m_meter->get_set_opt(m_meter, enableHiRes?inst_opt_highres:inst_opt_stdres);
    }
}

void ArgyllMeterWrapper::setDisableAIO(bool disable)
{
    // AIO ("all in one") is a Rev. B i1d3 firmware measurement path. Only the
    // i1d3-family driver (instI1Disp3) is backed by the i1d3 struct, so the cast
    // must be restricted to that type. Mirror the driver's own firmware gating
    // (firmv >= 0x21a) when (re-)enabling; disabling is always safe.
    if (m_meter != NULL && m_meterType == instI1Disp3)
    {
        i1d3 *p = (i1d3 *)m_meter;
        p->use_aio = (!disable && p->firmv >= 0x21a) ? 1 : 0;
    }
}

bool ArgyllMeterWrapper::canExposeCalibrationMatrices() const
{
    // Same type guard as setDisableAIO: only instI1Disp3 is backed by the i1d3 struct.
    return m_meter != NULL && m_meterType == instI1Disp3;
}

std::string ArgyllMeterWrapper::getSerialNumber() const
{
    if (m_meter == NULL || m_meter->get_serial_no == NULL)
    {
        return "";
    }
    const char *serial = m_meter->get_serial_no(m_meter);
    return serial != NULL ? std::string(serial) : std::string();
}

bool ArgyllMeterWrapper::readCalibration(Matrix& cal, bool& sampleLoaded, bool& ccmatUnity)
{
    if (!canExposeCalibrationMatrices())
    {
        return false;
    }
    // The bundled driver's private layout (i1d3.h): an Argyll refresh must re-check
    // these fields, as it must for use_aio above.
    i1d3 *p = (i1d3 *)m_meter;

    // Orientation. i1d3_read_sample's emissive branch (i1d3.c) is
    //     icmMulBy3x3(XYZ, p->emis_cal, XYZ);   then   icmMulBy3x3(XYZ, p->ccmat, XYZ);
    // and icmMulBy3x3(out, M, in) (sa_MulBy3x3 here, SALONEINSTLIB) computes
    // out[i] = M[i][0]*in[0] + M[i][1]*in[1] + M[i][2]*in[2], i.e. out = M * in with
    // the C array row-major. So the Matrix is M(i,j) = arr[i][j], and the driver's
    // reading is XYZ = ccmat * emis_cal * rgb: cal = ccmat * emis_cal.
    Matrix emis(0.0, 3, 3);
    Matrix ccm(0.0, 3, 3);
    ccmatUnity = true;
    for (int i = 0; i < 3; ++i)
    {
        for (int j = 0; j < 3; ++j)
        {
            emis(i, j) = p->emis_cal[i][j];
            ccm(i, j) = p->ccmat[i][j];
            // icmSetUnity3x3 writes exact 1.0/0.0, so an exact compare is right
            if (p->ccmat[i][j] != (i == j ? 1.0 : 0.0))
            {
                ccmatUnity = false;
            }
        }
    }
    cal = ccm * emis;
    // The same test i1d3_set_cal uses to choose the sample fit over the default one.
    sampleLoaded = (p->samples != NULL && p->nsamp > 0);
    return true;
}

bool ArgyllMeterWrapper::deriveSpectralCalibration(const SpectralSample& sample, Matrix& nativeCal, Matrix& currentCal, std::string& why)
{
    if (!canExposeCalibrationMatrices())
    {
        why = "This meter's calibration matrices cannot be read.";
        return false;
    }

    bool ok = true;
    bool sampleLoaded = false;
    bool ccmatUnity = false;
    Matrix current(Matrix::IdentityMatrix(3));
    Matrix native(Matrix::IdentityMatrix(3));
    try
    {
        // Force a real load: the "already loaded" marker must not skip it.
        m_SampleDescription.clear();
        loadSpectralSample(sample);
        // The driver fitted emis_cal to the sample (i1d3_set_speccal + i1d3_set_cal).
        if (!readCalibration(current, sampleLoaded, ccmatUnity) || !sampleLoaded)
        {
            why = "The meter did not keep the spectral sample.";
            ok = false;
        }
    }
    catch (std::logic_error& e)
    {
        why = e.what();
        ok = false;
    }

    // Back to native on every path: re-selecting the current display type drops the
    // sample and refits the default matrix. The driver holds no spectral state while
    // HCFR measures; HCFR applies the correction itself.
    try
    {
        resetSpectralSample();
    }
    catch (std::logic_error& e)
    {
        if (ok)
        {
            why = e.what();
            ok = false;
        }
    }

    if (ok && (!readCalibration(native, sampleLoaded, ccmatUnity) || sampleLoaded || !ccmatUnity))
    {
        why = "The meter did not return to its native calibration after the spectral sample was read out.";
        ok = false;
    }
    if (ok && SpectralMatricesEqual(native, current))
    {
        why = "The spectral sample loaded but did not change the meter's calibration matrix";
        ok = false;
    }
    if (!ok)
    {
        wrapperLog("ArgyllMeterWrapper: spectral sample not derived: %s", why.c_str());
        return false;
    }
    nativeCal = native;
    currentCal = current;
    return true;
}

bool ArgyllMeterWrapper::isDisplayTypeCorrected(int index)
{
    if (m_meter == NULL || index < 0)
    {
        return false;
    }
    inst_disptypesel* displayTypes;
    int numItems;
    if (m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 0) != inst_ok || index >= numItems)
    {
        return false;
    }
    return (displayTypes[index].flags & (inst_dtflags_ccss | inst_dtflags_ccmx)) != 0;
}

bool ArgyllMeterWrapper::getDisplayTypeInfo(int index, unsigned int& flags, int& refr, int& cbid, int& ccCbid, std::string& path)
{
    path.clear();
    if (m_meter == NULL || index < 0)
    {
        return false;
    }
    inst_disptypesel* displayTypes;
    int numItems;
    if (m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 0) != inst_ok || index >= numItems)
    {
        return false;
    }
    flags = (unsigned int)displayTypes[index].flags;
    refr = displayTypes[index].refr;
    cbid = displayTypes[index].cbid;
    ccCbid = displayTypes[index].cc_cbid;
    if ((displayTypes[index].flags & (inst_dtflags_ccss | inst_dtflags_ccmx)) != 0 && displayTypes[index].path != NULL)
    {
        path = displayTypes[index].path;
    }
    return true;
}

void ArgyllMeterWrapper::refreshDisplayTypeList()
{
    checkMeterIsInitialized();
    inst_disptypesel* displayTypes;
    int numItems;
    // The driver frees its list and lists the installed files again; the built-in
    // entries come first either way (inst_creat_disptype_list), so their indices
    // do not move.
    m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 1);
}

bool ArgyllMeterWrapper::deriveDisplayTypeCalibration(int displayTypeIndex, int& baseIndex, Matrix& nativeCal, Matrix& currentCal, std::string& why)
{
    if (!canExposeCalibrationMatrices())
    {
        why = "This meter's calibration matrices cannot be read.";
        return false;
    }
    inst_disptypesel* displayTypes;
    int numItems;
    if (m_meter->get_disptypesel(m_meter, &numItems, &displayTypes, 0, 0) != inst_ok
        || displayTypeIndex < 0 || displayTypeIndex >= numItems)
    {
        why = "The display type is not in the meter's list.";
        return false;
    }
    const int flags = displayTypes[displayTypeIndex].flags;
    const bool isCcss = (flags & inst_dtflags_ccss) != 0;
    const bool isCcmx = (flags & inst_dtflags_ccmx) != 0;
    if (!isCcss && !isCcmx)
    {
        why = "The display type carries no ccss or ccmx.";
        return false;
    }

    // The entry's base, as the driver itself finds it (inst.c inst_creat_disptype_list,
    // i1d3.c set_disp_type / set_base_disp_type). A ccmx entry is applied on top of the
    // first plain entry whose cbid is the ccmx's cc_cbid. A ccss entry (cbid 0) replaces
    // the default fit and sets the refresh mode from its own refr; the plain entry with
    // the same refr is the same measurement mode under the default fit.
    const int ccCbid = displayTypes[displayTypeIndex].cc_cbid;
    const int refr = displayTypes[displayTypeIndex].refr;
    int base = -1;
    for (int i = 0; i < numItems; ++i)
    {
        if (displayTypes[i].flags & (inst_dtflags_ccss | inst_dtflags_ccmx))
        {
            continue;
        }
        // The refresh flag is compared as the driver uses it, zero or not: a ccss
        // without DISPLAY_TYPE_REFRESH carries refr -1 (Tools/spectro/ccss.c, read_ccss:
        // `p->refrmode = -1`), and the i1d3 driver runs any non-zero refr in refresh
        // mode (i1d3.c update_refmode: `if (p->refrmode)` doubles the integration
        // time). An exact compare against the built-ins' 0/1 found no base for it.
        if (isCcmx ? (ccCbid != 0 && displayTypes[i].cbid == ccCbid) : ((displayTypes[i].refr != 0) == (refr != 0)))
        {
            base = i;
            break;
        }
    }
    if (base < 0)
    {
        why = "The display type's base entry was not found in the meter's list.";
        return false;
    }

    bool ok = true;
    bool sampleLoaded = false;
    bool ccmatUnity = false;
    Matrix current(Matrix::IdentityMatrix(3));
    Matrix native(Matrix::IdentityMatrix(3));
    inst_code instCode = m_meter->set_disptype(m_meter, displayTypeIndex);
    m_SampleDescription.clear();
    if (instCode != inst_ok)
    {
        why = m_meter->inst_interp_error(m_meter, instCode);
        ok = false;
    }
    // A ccss entry must leave its sample in the driver; a ccmx entry its matrix.
    else if (!readCalibration(current, sampleLoaded, ccmatUnity)
        || (isCcss ? !sampleLoaded : (sampleLoaded || ccmatUnity)))
    {
        why = "The meter did not apply the display type's correction.";
        ok = false;
    }

    // Leave the base selected on every path: the driver measures native.
    instCode = m_meter->set_disptype(m_meter, base);
    m_displayType = base;
    m_SampleDescription.clear();
    if (instCode != inst_ok && ok)
    {
        why = m_meter->inst_interp_error(m_meter, instCode);
        ok = false;
    }
    if (ok && (!readCalibration(native, sampleLoaded, ccmatUnity) || sampleLoaded || !ccmatUnity))
    {
        why = "The meter did not return to its native calibration on the display type's base entry.";
        ok = false;
    }
    if (ok && SpectralMatricesEqual(native, current))
    {
        why = "The display type's correction does not change the meter's calibration matrix.";
        ok = false;
    }
    baseIndex = base;
    if (!ok)
    {
        wrapperLog("ArgyllMeterWrapper: display type %d not derived: %s", displayTypeIndex, why.c_str());
        return false;
    }
    nativeCal = native;
    currentCal = current;
    return true;
}

bool ArgyllMeterWrapper::doesSupportHiRes() const
{
    return (m_meterType == instI1Pro || m_meterType == instColorMunki || m_meterType == instI1Pro2 || m_meterType == instI1Pro3);
}


std::string ArgyllMeterWrapper::getMeterName() const
{
    return inst_name((instType)m_meterType);
}


bool ArgyllMeterWrapper::isMeterStillValid() const
{
    return m_meter && m_meter->icom;
}

ArgyllMeterWrapper::ArgyllMeterWrappers ArgyllMeterWrapper::getDetectedMeters(std::string& errorMessage)
{
    return ArgyllMeters::getInstance().getDetectedMeters(errorMessage);
}

void ArgyllMeterWrapper::setExcludedSerialPorts(const std::vector<std::string>& comPorts)
{
    ArgyllMeters::getInstance().setExcludedPorts(comPorts);
}

bool ArgyllMeterWrapper::isColorimeter()
{
    checkMeterIsInitialized();
    inst_mode capabilities(inst_mode_none);
    inst2_capability capabilities2(inst2_none);
    inst3_capability capabilities3(inst3_none);
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);
    return !IMODETST(capabilities, inst_mode_spectral);
}

bool ArgyllMeterWrapper::isRefresh()
{
    inst_code ev;
    double ref_rate;
    ev = m_meter->get_refr_rate(m_meter, &ref_rate);
    return (ev == inst_ok);
}


bool ArgyllMeterWrapper::doesMeterSupportSpectralSamples()
{
    checkMeterIsInitialized();
    inst_mode capabilities(inst_mode_none);
    inst2_capability capabilities2(inst2_none);
    inst3_capability capabilities3(inst3_none);
    m_meter->capabilities(m_meter, &capabilities, &capabilities2, &capabilities3);
    return IMODETST(capabilities2, inst2_ccss);
}

bool ArgyllMeterWrapper::loadSpectralSample(const SpectralSample &sample)
{
    if (!doesMeterSupportSpectralSamples())
    {
        throw std::logic_error("Instrument doesn't have Colorimeter Calibration Spectral Sample capability");
    }

    if (m_SampleDescription == sample.getDescription())
    {
        // We're already loaded
        return true;
    }
	disptech x = disptech_unknown;    
	m_meter->get_disptechi(m_meter, &x, NULL, NULL );
    inst_code instCode = m_meter->col_cal_spec_set(m_meter, x, sample.getCCSS()->samples, sample.getCCSS()->no_samp);
    if (instCode != inst_ok) 
    {
        std::string errorMessage("Setting Colorimeter Calibration Spectral Samples failed with error :'");
        errorMessage += m_meter->inst_interp_error(m_meter, instCode);
        errorMessage += "' (";
        errorMessage += m_meter->interp_error(m_meter, instCode);
        errorMessage += ")";
        throw std::logic_error(errorMessage);
    }

    // Keep a copy of the loaded sample description so we don't reload it unnecessarily
    m_SampleDescription = sample.getDescription();
    return true;
}

const std::string& ArgyllMeterWrapper::currentSpectralSampleDescription()
{
    return m_SampleDescription;
}

void ArgyllMeterWrapper::resetSpectralSample()
{
    // reset the current description
    m_SampleDescription.clear();

    // Take the samples out of the driver too. Leaving them to the next Init's
    // setDisplayType was not enough: Init skips that call when HCFR holds no valid
    // display type (the -1 an empty Display Type combo stores), and then "None"
    // was shown while every reading stayed ccss-corrected for the session.
    //
    // A spectro never holds samples: it has no inst2_ccss capability,
    // loadSpectralSample refuses it, and its col_cal_spec_set is inst.c's stub
    // returning inst_unsupported - so there is nothing to clear. Nor does a driver
    // that was never initialized (samples go in only after init: col_cal_spec_set
    // returns inst_no_init before it); test that first, because the capability
    // query below would otherwise connect and start the meter just to clear it.
    if (m_meter == NULL || !m_meter->inited)
        return;
    if (!doesMeterSupportSpectralSamples())
        return;

    inst_code instCode;
    int numTypes(getNumberOfDisplayTypes());
    if (numTypes > 0 && m_displayType >= 0 && m_displayType < numTypes)
    {
        // Re-select the display type the meter is on. For the i1d3 that is
        // set_disp_type, which for a native or ccmx entry runs i1d3_set_matcal
        // (frees p->samples) and set_cal, and for an installed-ccss entry puts
        // that entry's own samples back (i1d3_set_speccal); the Spyder's
        // set_disp_type does the same (spyd2_set_matcal / spyd2_set_speccal).
        // Either way the browsed samples are gone. It keeps the user's own type
        // and, because the type's refresh mode is unchanged, update_refmode
        // leaves the refresh calibration valid - the reason the old blanket
        // col_cal_spec_set(NULL) call here was commented out ("breaks refresh
        // cal for d3"): that one goes to the DEFAULT type instead.
        instCode = m_meter->set_disptype(m_meter, m_displayType);
    }
    else
    {
        // No valid type to re-select (none set, or the list is empty): ask the
        // driver for its default. i1d3_col_cal_spec_set and spyd2_col_cal_spec_set
        // with NULL samples call set_default_disp_type, which frees the samples
        // through set_disp_type as above. The refresh calibration survives only
        // if the default type has the same refresh mode.
        disptech dtech = disptech_unknown;
        m_meter->get_disptechi(m_meter, &dtech, NULL, NULL);
        instCode = m_meter->col_cal_spec_set(m_meter, dtech, NULL, 0);
    }
	if (instCode != inst_ok) 
    {
        std::string errorMessage("Resetting Colorimeter Calibration Spectral Samples failed with error :'");
        errorMessage += m_meter->inst_interp_error(m_meter, instCode);
        errorMessage += "' (";
        errorMessage += m_meter->interp_error(m_meter, instCode);
        errorMessage += ")";
        throw std::logic_error(errorMessage);
    }
}
