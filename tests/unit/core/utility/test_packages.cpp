#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CorePackagesTest, BooleanParsesTrimmedWordsAndSignedNumericValues) {
    EXPECT_TRUE(boolean::parse(" YES ").value());
    EXPECT_TRUE(boolean::parse("  -2 ").value());
    EXPECT_FALSE(boolean::parse(" n ").value());
    EXPECT_FALSE(boolean::parse("0").value());
    EXPECT_EQ(boolean(true).to_string(), "true");
    EXPECT_EQ(boolean(false).to_string(), "false");
    EXPECT_THROW((void) boolean::parse(""), typecast_exception);
    EXPECT_THROW((void) boolean::parse("unknown"), typecast_exception);
}

TEST(CorePackagesTest, SignedAndUnsignedLimitsRoundTrip) {
    const auto lowest = integer32::parse("-2147483648");
    const auto highest = integer32::parse("2147483647");
    EXPECT_EQ(lowest.value(), numeric_traits<int32_t>::lowest());
    EXPECT_EQ(highest.value(), numeric_traits<int32_t>::max());
    EXPECT_EQ(lowest.to_string(), "-2147483648");
    EXPECT_EQ(highest.to_string(), "2147483647");
    const auto unsigned_max = uinteger64::parse("18446744073709551615");
    EXPECT_EQ(unsigned_max.value(), numeric_traits<uint64_t>::max());
    EXPECT_EQ(unsigned_max.to_string(), "18446744073709551615");
}

TEST(CorePackagesTest, FractionAndNegativeExponentArePreserved) {
    EXPECT_DOUBLE_EQ(float64::parse("-1.25e-2").value(), -0.0125);
    EXPECT_FLOAT_EQ(float32::parse("0.125").value(), 0.125f);
    const auto formatted = float64(-8.0).to_string();
    EXPECT_DOUBLE_EQ(float64::parse(formatted.view()).value(), -8.0);
}
