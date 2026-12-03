#include <cppunit/config/SourcePrefix.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cstddef>
#include <cstring>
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
#include <numsup.h>
#include <cgats.h>
#include <xspect.h>
#include <insttypes.h>
#include <conv.h>
#include <icoms.h>
#include <inst.h>
#include <spydX2.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#define THIS_TEST_CASE SpectroTestCase

class THIS_TEST_CASE : public CPPUNIT_NS::TestFixture
{
    CPPUNIT_TEST_SUITE(THIS_TEST_CASE);
    CPPUNIT_TEST( floatConversion );
    CPPUNIT_TEST( spyd2024CalInfoBounds );
    CPPUNIT_TEST( spyder2024InstEnumRoundTrip );
    CPPUNIT_TEST( winusbDiscoverySmokeTest );
    CPPUNIT_TEST_SUITE_END();

public:
    void setUp()
    {
    }

protected:
    void floatConversion()
    {
        // test that the conversion from int to double
        // works correctly, was having issues with this function inside
        // the spectro lib
        double result = IEEE754todouble(1034279276);
        CPPUNIT_ASSERT_DOUBLES_EQUAL( 0.080981105566024780, result, 0.00000000000001 );
    }

    void spyd2024CalInfoBounds()
    {
        const size_t calSlots = sizeof(((spydX2 *)0)->cinfo) / sizeof(SpX2calinfo);
        CPPUNIT_ASSERT( calSlots >= (size_t)SPYD2024_NOCALIBS );
        CPPUNIT_ASSERT( offsetof(spydX2, ix) >= offsetof(spydX2, cinfo) + sizeof(SpX2calinfo) * (size_t)SPYD2024_NOCALIBS );
    }

    void spyder2024InstEnumRoundTrip()
    {
        CPPUNIT_ASSERT_EQUAL( 0, strcmp("Datacolor Spyder 2024", inst_name(instSpyder2024)) );
        CPPUNIT_ASSERT_EQUAL( instSpyder2024, inst_enum((char *)"Datacolor Spyder 2024") );
        CPPUNIT_ASSERT_EQUAL( instSpyder2024, inst_enum((char *)"GretagMacbeth Spyder 2024") );
        CPPUNIT_ASSERT_EQUAL( instSpyder2024, inst_enum(inst_name(instSpyder2024)) );
    }

    void winusbDiscoverySmokeTest()
    {
        a1log *log = new_a1log(NULL, 0, 0, NULL, NULL, NULL, NULL);
        CPPUNIT_ASSERT( log != NULL );
        icompaths *paths = new_icompaths_sel(log, icomt_usb);
        CPPUNIT_ASSERT( paths != NULL );
        CPPUNIT_ASSERT( paths->ndpaths[dtix_combined] >= 0 );
        paths->del(paths);
        del_a1log(log);
    }
};

CPPUNIT_TEST_SUITE_REGISTRATION(THIS_TEST_CASE);
