#include <NeForce/core/numeric/numeric_types.hpp>
#include <gtest/gtest.h>
#if defined(NEFORCE_PLATFORM_LINUX) && defined(__has_include)
#    if __has_include(<valgrind/valgrind.h>)
#        include <valgrind/valgrind.h>
#        define NEFORCE_TEST_VALGRIND_HEADER 1
#    endif
#endif
using namespace neforce;

template <typename T>
class NumericTypeChecksTest : public testing::Test {};

using floating_types = testing::Types<float, double>;
TYPED_TEST_SUITE(NumericTypeChecksTest, floating_types);

TYPED_TEST(NumericTypeChecksTest, SignedZerosAreFiniteButNeitherNormalNorSubnormal) {
    for (const bool negative: {false, true}) {
        const TypeParam zero = negative ? -TypeParam(0) : TypeParam(0);
        EXPECT_EQ(neforce::signbit(zero), negative);
        EXPECT_EQ(is_negative(zero), negative);
        EXPECT_EQ(is_positive(zero), !negative);
        EXPECT_TRUE(is_finite(zero));
        EXPECT_FALSE(is_nan(zero));
        EXPECT_FALSE(is_infinity(zero));
        EXPECT_FALSE(is_normal(zero));
        EXPECT_FALSE(is_subnormal(zero));
    }
}

TYPED_TEST(NumericTypeChecksTest, ChecksBothSidesOfNormalBoundaryAndLargestFiniteValues) {
    using traits = numeric_traits<TypeParam>;
    const TypeParam normal[] = {traits::min(), -traits::min(), traits::max(), traits::lowest()};
    for (const auto value: normal) {
        EXPECT_TRUE(is_finite(value));
        EXPECT_TRUE(is_normal(value));
        EXPECT_FALSE(is_subnormal(value));
        EXPECT_EQ(neforce::signbit(value), value < 0);
        EXPECT_EQ(is_negative(value), value < 0);
        EXPECT_EQ(is_positive(value), value > 0);
    }

    const TypeParam subnormal[] = {traits::denorm_min(), -traits::denorm_min(), traits::min() - traits::denorm_min(),
                                   traits::denorm_min() - traits::min()};
    for (const auto value: subnormal) {
        ASSERT_NE(value, TypeParam(0));
        EXPECT_TRUE(is_finite(value));
        EXPECT_FALSE(is_normal(value));
        EXPECT_TRUE(is_subnormal(value));
        EXPECT_EQ(neforce::signbit(value), value < 0);
        EXPECT_EQ(is_negative(value), value < 0);
        EXPECT_EQ(is_positive(value), value > 0);
    }
}

TYPED_TEST(NumericTypeChecksTest, InfinitiesHaveSignsAndNaNsAreUnordered) {
    using traits = numeric_traits<TypeParam>;
    const auto infinity = traits::infinity();
    EXPECT_TRUE(is_pos_infinity(infinity));
    EXPECT_FALSE(is_neg_infinity(infinity));
    EXPECT_FALSE(is_pos_infinity(-infinity));
    EXPECT_TRUE(is_neg_infinity(-infinity));
    EXPECT_TRUE(is_positive(infinity));
    EXPECT_TRUE(is_negative(-infinity));
    EXPECT_FALSE(neforce::signbit(infinity));
    EXPECT_TRUE(neforce::signbit(-infinity));

    for (const auto value: {infinity, -infinity}) {
        EXPECT_TRUE(is_infinity(value));
        EXPECT_FALSE(is_nan(value));
        EXPECT_FALSE(is_finite(value));
        EXPECT_FALSE(is_normal(value));
        EXPECT_FALSE(is_subnormal(value));
    }
    for (const auto value: {traits::quiet_nan(), -traits::quiet_nan()}) {
        EXPECT_TRUE(is_nan(value));
        EXPECT_FALSE(is_finite(value));
        EXPECT_FALSE(is_infinity(value));
        EXPECT_FALSE(is_normal(value));
        EXPECT_FALSE(is_subnormal(value));
        EXPECT_FALSE(is_positive(value));
        EXPECT_FALSE(is_negative(value));
    }
}

TEST(NumericTypeChecksTest, ExtendedPrecisionClassification) {
#ifdef NEFORCE_TEST_VALGRIND_HEADER
    if (RUNNING_ON_VALGRIND != 0 && sizeof(long double) > sizeof(double)) {
        GTEST_SKIP() << "Valgrind cannot represent x87 extended precision limits";
    }
#endif
    using T = long double;
    using traits = numeric_traits<T>;
    const T positive_zero = 0;
    const T negative_zero = -T(0);
    const T smallest_normal = traits::min();
    const T smallest_subnormal = traits::denorm_min();
    const T infinity = traits::infinity();
    const T nan = traits::quiet_nan();
    EXPECT_TRUE(neforce::signbit(negative_zero));
    EXPECT_FALSE(neforce::signbit(positive_zero));
    EXPECT_TRUE(is_finite(positive_zero));
    EXPECT_TRUE(is_normal(smallest_normal));
    EXPECT_TRUE(is_subnormal(smallest_subnormal));
    EXPECT_TRUE(is_pos_infinity(infinity));
    EXPECT_TRUE(is_nan(nan));
}
