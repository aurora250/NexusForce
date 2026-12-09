#include <NeForce/core/string/format.hpp>
#include <NeForce/core/string/to_string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(FloatRoundingTest, HalfwayValuesRoundToEven) {
    EXPECT_EQ(to_string_fixed(0.5, 0), to_string_with_precision(0.5, 0));
    EXPECT_EQ(to_string_fixed(1.5, 0), to_string_with_precision(1.5, 0));
    EXPECT_EQ(to_string_fixed(2.5, 0), to_string_with_precision(2.5, 0));
    EXPECT_EQ(to_string_fixed(3.5, 0), to_string_with_precision(3.5, 0));
    EXPECT_EQ(to_string_fixed(0.125, 2), to_string_with_precision(0.125, 2));
    EXPECT_EQ(to_string_fixed(0.375, 2), to_string_with_precision(0.375, 2));
}

TEST(FloatRoundingTest, CarryPropagates) {
    EXPECT_EQ(to_string_fixed(9.9999999, 6), "10.000000");
    EXPECT_EQ(to_string_fixed(0.99999999, 6), "1.000000");
    EXPECT_EQ(to_string_scientific(9.9999999, 6), to_string_scientific(9.9999999, 6));
    EXPECT_EQ(to_string_scientific(0.99999999e6, 6), to_string_scientific(0.99999999e6, 6));
}

TEST(FloatEdgeCaseTest, SpecialValues) {
    const double nan_value = numeric_traits<double>::quiet_nan();
    const double inf_value = numeric_traits<double>::infinity();
    EXPECT_EQ(to_string_fixed(nan_value, 2), "nan");
    EXPECT_EQ(to_string_fixed(inf_value, 2), "inf");
    EXPECT_EQ(to_string_fixed(-inf_value, 2), "-inf");
    EXPECT_EQ(to_string_scientific(nan_value, 2), "nan");
    EXPECT_EQ(to_string_scientific(inf_value, 2), "inf");
}

TEST(FloatEdgeCaseTest, ZeroAndNegativeZero) {
    EXPECT_EQ(to_string_fixed(0.0, 3), "0.000");
    EXPECT_EQ(to_string_fixed(-0.0, 3), "-0.000");
    EXPECT_EQ(to_string_scientific(0.0, 3), "0.000e+00");
    EXPECT_EQ(to_string_scientific(-0.0, 2), "-0.00e+00");
    EXPECT_EQ(format("{}", 0.0), "0");
    EXPECT_EQ(format("{}", -0.0), "-0");
}

TEST(FloatEdgeCaseTest, IntegralValuesPadZeroFraction) {
    EXPECT_EQ(to_string_fixed(1.0, 0), "1");
    EXPECT_EQ(to_string_fixed(1234.0, 3), "1234.000");
    EXPECT_EQ(to_string_fixed(1e15, 2), "1000000000000000.00");
    EXPECT_EQ(to_string_fixed(1.7976931348623157e308, 0), to_string_with_precision(1.7976931348623157e308, 0));
}

TEST(FloatEdgeCaseTest, ExtremePrecisionIsHandled) {
    const string actual = to_string_fixed(0.1, 25);
    EXPECT_EQ(actual, to_string_with_precision(0.1, 25));
    const string very_long = to_string_fixed(0.1, 400);
    EXPECT_GT(very_long.size(), 300U);
    EXPECT_EQ(very_long[0], '0');
    EXPECT_EQ(very_long[1], '.');
}

TEST(FloatEdgeCaseTest, DenormalAndExtremeMagnitudes) {
    const double values[] = {5e-324, 1e-320, 2.2250738585072014e-308, 1e308, 1.7976931348623157e308};
    for (const double value: values) {
        EXPECT_EQ(to_string_fixed(value, 6), to_string_with_precision(value, 6)) << "value=" << value;
        EXPECT_EQ(to_string_scientific(value, 6), to_string_scientific(value, 6)) << "value=" << value;
    }
}

TEST(FloatEdgeCaseTest, FormatDefaultUsesShortestRepresentation) {
    EXPECT_EQ(format("{}", 3.5), "3.5");
    EXPECT_EQ(format("{}", 1234567.0), "1234567");
    EXPECT_EQ(format("{}", 0.00001), "1e-05");
    EXPECT_EQ(format("{}", 1.0 / 3.0), "0.3333333333333333");
    EXPECT_EQ(format("{:g}", 1.0 / 3.0), to_string_general(1.0 / 3.0, 6));
}
