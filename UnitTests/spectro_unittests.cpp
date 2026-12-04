#include <cppunit/config/SourcePrefix.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cstring>
#ifndef SALONEINSTLIB
#define SALONEINSTLIB
#endif
#include <numsup.h>
#include <cgats.h>
#include <xspect.h>
#include <insttypes.h>

#define THIS_TEST_CASE SpectroTestCase

class THIS_TEST_CASE : public CPPUNIT_NS::TestFixture
{
    CPPUNIT_TEST_SUITE(THIS_TEST_CASE);
    CPPUNIT_TEST( floatConversion );
    CPPUNIT_TEST( spyder2024InstEnumRoundTrip );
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

    void spyder2024InstEnumRoundTrip()
    {
        CPPUNIT_ASSERT_EQUAL( 0, strcmp("Datacolor Spyder 2024", inst_name(instSpyder2024)) );
        CPPUNIT_ASSERT_EQUAL( instSpyder2024, inst_enum((char *)"Datacolor Spyder 2024") );
        CPPUNIT_ASSERT_EQUAL( instSpyder2024, inst_enum((char *)"GretagMacbeth Spyder 2024") );
        CPPUNIT_ASSERT_EQUAL( instSpyder2024, inst_enum(inst_name(instSpyder2024)) );
    }
};

CPPUNIT_TEST_SUITE_REGISTRATION(THIS_TEST_CASE);
