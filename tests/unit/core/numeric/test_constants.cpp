#include <NeForce/core/numeric/constants.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::constants;

TEST(NumericConstantsTest, FundamentalConstantsMatchRoundedReferences) {
    EXPECT_DOUBLE_EQ(e, 2.718281828459045);
    EXPECT_DOUBLE_EQ(pi, 3.141592653589793);
    EXPECT_DOUBLE_EQ(phi, 1.618033988749895);
    EXPECT_DOUBLE_EQ(egamma, 0.5772156649015329);
    EXPECT_DOUBLE_EQ(ln2, 0.6931471805599453);
    EXPECT_DOUBLE_EQ(ln10, 2.302585092994046);
    EXPECT_DOUBLE_EQ(sqrt2, 1.4142135623730951);
    EXPECT_DOUBLE_EQ(sqrt3, 1.7320508075688772);
    EXPECT_DOUBLE_EQ(inv_pi * pi, 1.0);
    EXPECT_DOUBLE_EQ(inv_sqrtpi * inv_sqrtpi * pi, 1.0);
    EXPECT_DOUBLE_EQ(inv_sqrt3 * sqrt3, 1.0);
    EXPECT_DOUBLE_EQ(log2e * ln2, 1.0);
    EXPECT_DOUBLE_EQ(log10e * ln10, 1.0);
    EXPECT_EQ(semi_circle, 180.0);
    EXPECT_EQ(circle, 2 * semi_circle);
}

TEST(NumericConstantsTest, PrecisionAndToleranceDependOnDestinationType) {
    static_assert(pi_v<float> == 3.1415927F, "pi must be available in constant expressions");
    static_assert(pi_v<decimal_t> == 3.141592653589793238462643383279502884L, "preserve extended precision");
    EXPECT_EQ(machine_epsilon_v<float>, numeric_traits<float>::epsilon());
    EXPECT_EQ(machine_epsilon_v<double>, numeric_traits<double>::epsilon());
    EXPECT_EQ(machine_epsilon, numeric_traits<decimal_t>::epsilon());
    EXPECT_FLOAT_EQ(default_tolerance_v<float>, 1e-6F);
    EXPECT_FLOAT_EQ(loose_tolerance_v<float>, 1e-5F);
    EXPECT_DOUBLE_EQ(default_tolerance_v<double>, 1e-12);
    EXPECT_DOUBLE_EQ(loose_tolerance_v<double>, 1e-9);
    EXPECT_GT(loose_tolerance, default_tolerance);
    EXPECT_GT(default_tolerance, machine_epsilon);
}

TEST(NumericConstantsTest, EverySeriesCoefficientMatchesItsIndex) {
    using exp_table = exponential_coefficients_table<double>;
    using log_table = logarithm_coefficients_table<double>;
    using log1p_table = logarithm_1p_coefficients_table<double>;
    uint64_t factorial = 1;
    for (size_t i = 0; i < 20; ++i) {
        SCOPED_TRACE(i);
        if (i != 0) {
            factorial *= i;
        }
        EXPECT_DOUBLE_EQ(exp_table::value[i], 1.0 / static_cast<double>(factorial));
    }
    for (size_t i = 0; i < 14; ++i) {
        SCOPED_TRACE(i);
        EXPECT_DOUBLE_EQ(log_table::value[i], 1.0 / static_cast<double>(2 * i + 3));
    }
    for (size_t i = 0; i < 22; ++i) {
        SCOPED_TRACE(i);
        EXPECT_DOUBLE_EQ(log1p_table::value[i], 1.0 / static_cast<double>(i + 1));
    }
}

TEST(NumericConstantsTest, SequenceTablesIncludeTheirBoundaryEntries) {
    using log_factorial = logarithm_factorial_table<double>;
    EXPECT_EQ(log_factorial::value[0], 0.0);
    EXPECT_EQ(log_factorial::value[1], 0.0);
    EXPECT_DOUBLE_EQ(log_factorial::value[2], ln2);
    EXPECT_DOUBLE_EQ(log_factorial::value[32], 81.557959456115037);
    for (size_t i = 2; i < 33; ++i) {
        EXPECT_GT(log_factorial::value[i], log_factorial::value[i - 1]) << i;
    }

    constexpr size_t count = sizeof(fibonacci_table) / sizeof(fibonacci_table[0]);
    ASSERT_EQ(count, 50U);
    EXPECT_EQ(fibonacci_table[0], 0U);
    EXPECT_EQ(fibonacci_table[1], 1U);
    for (size_t i = 2; i < count; ++i) {
        EXPECT_EQ(fibonacci_table[i], fibonacci_table[i - 1] + fibonacci_table[i - 2]) << i;
    }
    EXPECT_EQ(fibonacci_table[count - 1], 7778742049ULL);
}
