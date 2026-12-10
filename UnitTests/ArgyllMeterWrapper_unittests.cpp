#include "ArgyllMeterWrapper.h"
#include "SpectralSample.h"
#ifndef SALONEINSTLIB
#define SALONEINSTLIB
#endif
#ifndef ENABLE_USB
#define ENABLE_USB
#endif
#ifndef ENABLE_FAST_SERIAL
#define ENABLE_FAST_SERIAL
#endif
#if defined(_WIN32) && !defined(NT)
#define NT
#endif
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable:4200)
#include <winsock.h>
#endif
#include "numsup.h"
#include "cgats.h"
#include "xspect.h"
#include "insttypes.h"
#include "conv.h"
#include "icoms.h"
#include "inst.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <cstring>
#include <stdexcept>
#include <cppunit/config/SourcePrefix.h>
#include <cppunit/extensions/HelperMacros.h>
#include <map>
#include <fstream>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <string>

// this is not really a unit test
// but really a description of how to use the interface
// of the class and a test harness if no meter is attached it passes

#define THIS_TEST_CASE ArgyllMeterWrapperTestCase

class THIS_TEST_CASE : public CPPUNIT_NS::TestFixture
{
    CPPUNIT_TEST_SUITE(THIS_TEST_CASE);
    CPPUNIT_TEST( autoDetectMeter );
    CPPUNIT_TEST( correlationCsvRoundTrip );
    CPPUNIT_TEST( correlationCsvShortRowThrows );
    CPPUNIT_TEST( correlationCsvNormIsOne );
    CPPUNIT_TEST( icomsAbiMatchesSpectroLib );
    CPPUNIT_TEST_SUITE_END();

public:
    void setUp()
    {
    }

protected:
    // Correlation CSV -> SpectralSample -> .ccss -> back. Exercises
    // BOM tolerance, trailing-comma tolerance, and empty-row dropping, and that
    // the result survives an Argyll write/read round-trip.
    void correlationCsvRoundTrip()
    {
        const char* csvPath = "cs_roundtrip_tmp.csv";
        const char* ccssPath = "cs_roundtrip_tmp.ccss";
        {
            std::ofstream f(csvPath, std::ios::binary);
            f << "\xEF\xBB\xBF";                       // UTF-8 BOM on the first line
            for (int r = 0; r < 4; ++r)
            {
                double peak = 400.0 + r * 80.0;       // 4 distinct "colors"
                for (int i = 0; i < 401; ++i)
                {
                    double wl = 380.0 + i;
                    double v = std::exp(-((wl-peak)*(wl-peak)) / (2*20.0*20.0));
                    f << v << (i < 400 ? "," : "");
                }
                f << ", \n";                          // trailing comma + space
            }
            for (int i = 0; i < 401; ++i)             // an all-zero row (must be dropped)
                f << "0" << (i < 400 ? "," : "");
            f << "\n";
        }

        SpectralSample ss;
        CPPUNIT_ASSERT( ss.createFromCorrelationCSV(csvPath) );
        CPPUNIT_ASSERT_EQUAL( 4, ss.getNumSamples() );          // empty row dropped

        CPPUNIT_ASSERT( ss.Write(ccssPath) );
        SpectralSample ss2;
        CPPUNIT_ASSERT( ss2.Read(ccssPath) );
        CPPUNIT_ASSERT_EQUAL( 4, ss2.getNumSamples() );         // survives write/read

        remove(csvPath);
        remove(ccssPath);
    }

    // nRows full 401-value spectra, shaped as correlationCsvRoundTrip writes them.
    static void writeGaussianRows(std::ofstream& f, int nRows)
    {
        for (int r = 0; r < nRows; ++r)
        {
            double peak = 400.0 + r * 80.0;
            for (int i = 0; i < 401; ++i)
            {
                double wl = 380.0 + i;
                f << std::exp(-((wl-peak)*(wl-peak)) / (2*20.0*20.0)) << (i < 400 ? "," : "");
            }
            f << "\n";
        }
    }

    // A row of 81 values is a 5 nm file, not a 1 nm spectrum that stops early.
    // Zero-padded it loaded as 380-460 nm and corrected every reading silently;
    // createFromCorrelationCSV must refuse the file instead.
    void correlationCsvShortRowThrows()
    {
        const char* csvPath = "cs_shortrow_tmp.csv";
        {
            std::ofstream f(csvPath, std::ios::binary);
            CPPUNIT_ASSERT( f.is_open() );
            writeGaussianRows(f, 4);
            for (int i = 0; i < 81; ++i)
                f << 0.5 << (i < 80 ? "," : "");
            f << "\n";
        }
        // The file must be there: a "Cannot open" throw would satisfy a bare
        // any-logic_error check for the wrong reason.
        {
            std::ifstream probe(csvPath, std::ios::binary);
            CPPUNIT_ASSERT( probe.is_open() );
        }
        bool threw = false;
        std::string what;
        try
        {
            SpectralSample ss;
            ss.createFromCorrelationCSV(csvPath);
        }
        catch (std::logic_error& e)
        {
            threw = true;
            what = e.what();
        }
        remove(csvPath);
        CPPUNIT_ASSERT( threw );
        CPPUNIT_ASSERT( what.find("fewer than 401 values") != std::string::npos );
    }

    // Argyll divides a spectrum by its norm wherever it integrates it through
    // getval_xspec (xspect.c), but the Spyder calibration sums the sensor side with
    // the unnormalized value_xspect (spyd2.c), so a set whose norm is not 1.0 is
    // inconsistent there; Argyll's own .ccss carry SPECTRAL_NORM 1.0. The writer
    // stores samples[0].norm verbatim (ccss.c), so read it back from the file.
    void correlationCsvNormIsOne()
    {
        const char* csvPath = "cs_norm_tmp.csv";
        const char* ccssPath = "cs_norm_tmp.ccss";
        {
            std::ofstream f(csvPath, std::ios::binary);
            writeGaussianRows(f, 4);
        }
        SpectralSample ss;
        CPPUNIT_ASSERT( ss.createFromCorrelationCSV(csvPath) );
        CPPUNIT_ASSERT( ss.Write(ccssPath) );

        double norm = -1.0;
        {
            std::ifstream in(ccssPath);
            std::string line;
            while (std::getline(in, line))
            {
                if (line.compare(0, 14, "SPECTRAL_NORM ") == 0)
                {
                    size_t q = line.find('"');
                    if (q != std::string::npos)
                        norm = atof(line.c_str() + q + 1);
                }
            }
        }
        remove(csvPath);
        remove(ccssPath);
        CPPUNIT_ASSERT_DOUBLES_EQUAL( 1.0, norm, 0.0 );
    }

protected:
    static instType mockGetItype(struct _inst *)
    {
        return instSpyder2024;
    }

    static inst_code mockGetSetOpt(struct _inst *, inst_opt_type, ...)
    {
        return inst_ok;
    }

    static void mockCapabilities(struct _inst *, inst_mode *cap1, inst2_capability *cap2, inst3_capability *cap3)
    {
        if (cap1) *cap1 = inst_mode_none;
        if (cap2) *cap2 = inst2_none;
        if (cap3) *cap3 = inst3_none;
    }

    static void mockDel(struct _inst *)
    {
    }

    // Verify ArgyllMeterWrapper.lib and spectro.lib agree on struct _icoms layout
    // (specifically offsetof(struct _icoms, log) across ENABLE_USB / ENABLE_FAST_SERIAL).
    // Without ENABLE_USB in ArgyllMeterWrapper, m_meter->icom->log reads USB fields
    // (vid/pid/ep[]) instead of a1log *log, crashing on non-zero USB metadata or
    // silently failing to update icom->log.
    void icomsAbiMatchesSpectroLib()
    {
        icompath fakePath;
        std::memset(&fakePath, 0, sizeof(fakePath));
        fakePath.name = (char *)"usb-abi-regression-test";
        fakePath.dtype = instSpyder2024;
        fakePath.dctype = (icom_type)(icomt_usb | icomt_instrument);
        fakePath.vid = 0x085c;
        fakePath.pid = 0x0a0b;
        fakePath.nep = 2;

        a1log *baseLog = new_a1log(NULL, 0, 0, NULL, NULL, NULL, NULL);
        CPPUNIT_ASSERT( baseLog != NULL );

        icoms *ic = new_icoms(&fakePath, baseLog);
        CPPUNIT_ASSERT( ic != NULL );
        CPPUNIT_ASSERT( ic->log != NULL );
        CPPUNIT_ASSERT_EQUAL( 0, ic->log->verb );
        CPPUNIT_ASSERT_EQUAL( 0, ic->log->debug );

        // Populate USB endpoint descriptors with non-zero values so any ABI offset
        // mismatch into the USB block dereferences non-NULL bytes instead of zero.
        for (int i = 0; i < 32; ++i)
        {
            ic->ep[i].valid = 1;
            ic->ep[i].addr = 0x81;
            ic->ep[i].packetsize = 64;
            ic->ep[i].type = ICOM_EP_TYPE_BULK;
            ic->ep[i].ifaceno = 0;
        }

        _inst mockInst;
        std::memset(&mockInst, 0, sizeof(mockInst));
        mockInst.dtype = instSpyder2024;
        mockInst.log = new_a1log(NULL, 0, 0, NULL, NULL, NULL, NULL);
        mockInst.icom = ic;
        mockInst.inited = 1;
        mockInst.get_itype = &THIS_TEST_CASE::mockGetItype;
        mockInst.get_set_opt = &THIS_TEST_CASE::mockGetSetOpt;
        mockInst.capabilities = &THIS_TEST_CASE::mockCapabilities;
        mockInst.del = &THIS_TEST_CASE::mockDel;

        {
            ArgyllMeterWrapper wrapper(&mockInst);
            std::string err;
            bool ok = wrapper.connectAndStartMeter(err, ArgyllMeterWrapper::DISPLAY, "Default", true, 0.0, false);
            CPPUNIT_ASSERT( !ok );
        }

        CPPUNIT_ASSERT_EQUAL( 3, ic->log->verb );
        CPPUNIT_ASSERT_EQUAL( 6, ic->log->debug );
        CPPUNIT_ASSERT_EQUAL( 3, mockInst.log->verb );
        CPPUNIT_ASSERT_EQUAL( 6, mockInst.log->debug );

        del_a1log(mockInst.log);
        ic->del(ic);
        del_a1log(baseLog);
    }

protected:

    // show how calibration works
    // we need to keep showing the user instructions
    // and then allowing the user to control when the calibration function
    // is called. On exit the meter should be calibrated
    void doCalibration(ArgyllMeterWrapper& meter)
    {
        ArgyllMeterWrapper::eMeterState state(ArgyllMeterWrapper::NEEDS_MANUAL_CALIBRATION);
        while(state != ArgyllMeterWrapper::READY)
        {
            std::string meterInstructions(meter.getCalibrationInstructions(FALSE));
            if(meterInstructions.empty())
            {
                break;
            }
            std::cout << meterInstructions << std::endl;
            // would normally pause here
            state = meter.calibrate();
            if(state == ArgyllMeterWrapper::INCORRECT_POSITION)
            {
                std::cout << meter.getIncorrectPositionInstructions() << std::endl;
                // would normally pause here
            }
        }
    }

    // demonstrate how to open a meter, calibrate it
    // and then take a reading coping with all possible
    // normal returns from the functions
    // the sections showing where to pause would be where
    // the UI is expected to show the relevant text and allow the
    // user to indicate when they are ready to move to the next step
    void autoDetectMeter()
    {
        std::string errorDescription;
        ArgyllMeterWrapper::ArgyllMeterWrappers meters = ArgyllMeterWrapper::getDetectedMeters(errorDescription);
        if(meters.size() == 0)
        {
            if(!errorDescription.empty())
            {
                std::cout << errorDescription << std::endl;
            }
            return;
        }
        ArgyllMeterWrapper& meter = *meters[0];

        if(!meter.connectAndStartMeter(errorDescription, ArgyllMeterWrapper::DISPLAY, "Default", true, 0.0, false) )
        {
            std::cout << errorDescription << std::endl;
            return;
        }

        std::cout << meter.getMeterName() << " meter found" << std::endl;

        if(meter.doesMeterSupportCalibration())
        {
            doCalibration(meter);
        }
        ArgyllMeterWrapper::eMeterState state(ArgyllMeterWrapper::NEEDS_MANUAL_CALIBRATION);
        while(state != ArgyllMeterWrapper::READY)
        {
            state = meter.takeReading("Default");
            if(state == ArgyllMeterWrapper::NEEDS_MANUAL_CALIBRATION)
            {
                doCalibration(meter);
            }
            if(state == ArgyllMeterWrapper::INCORRECT_POSITION)
            {
                std::cout << meter.getIncorrectPositionInstructions() << std::endl;
                // would normally pause here
            }
        }
        CColor reading(meter.getLastReading());
        std::cout << reading << std::endl;
    }
};

CPPUNIT_TEST_SUITE_REGISTRATION(THIS_TEST_CASE);
