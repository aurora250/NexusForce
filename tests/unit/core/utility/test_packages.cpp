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

TEST(CorePackagesTest, BooleanAliasesNegationAndStaticFormattingCoverEveryBranch) {
    EXPECT_TRUE(boolean::parse("true").value());
    EXPECT_TRUE(boolean::parse("Y").value());
    EXPECT_FALSE(boolean::parse("false").value());
    EXPECT_FALSE(boolean::parse("no").value());
    EXPECT_FALSE(boolean::parse("N").value());
    EXPECT_FALSE(!boolean(true));
    EXPECT_TRUE(!boolean(false));
    EXPECT_EQ(boolean::to_string(true), "true");
    EXPECT_EQ(boolean::to_string(false), "false");
}

TEST(CorePackagesTest, IntegerWrapperTypesAndWideValuesCoverAllInstantiations) {
    EXPECT_EQ(integer8::parse("-128").value(), -128);
    EXPECT_EQ(integer16::parse("-32768").value(), -32768);
    EXPECT_EQ(integer64::parse("-9223372036854775807").value(), -9223372036854775807LL);
    EXPECT_EQ(uinteger8::parse("255").value(), 255u);
    EXPECT_EQ(uinteger16::parse("65535").value(), 65535u);
    EXPECT_EQ(uinteger32::parse("4294967295").value(), 4294967295u);

    const auto wide = integer128::parse("-123456789012345678901234567890");
    EXPECT_EQ(wide.to_string(), "-123456789012345678901234567890");
    const auto unsigned_wide = uinteger128::parse("340282366920938463463374607431768211455");
    EXPECT_EQ(unsigned_wide.to_string(), "340282366920938463463374607431768211455");
    EXPECT_EQ(integer128(string("-1")).to_string(), "-1");
    EXPECT_EQ(uinteger128(string("1")).to_string(), "1");
    EXPECT_FALSE(float64::to_string(1.5).empty());
}
