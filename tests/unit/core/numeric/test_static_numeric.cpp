#include <NeForce/core/numeric/static_numeric.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(StaticNumericTest, SignsAndGcdIncludeZeroAndNegativeInputs) {
    static_assert(static_sign<0>::value == 1, "zero uses the nonnegative sign");
    EXPECT_EQ(static_sign<-1>::value, -1);
    EXPECT_EQ(static_sign<1>::value, 1);
    EXPECT_EQ(static_abs<0>::value, 0);
    EXPECT_EQ(static_abs<-123>::value, 123);
    EXPECT_EQ(static_abs<123>::value, 123);
    EXPECT_EQ((static_gcd<0, 0>::value), 0);
    EXPECT_EQ((static_gcd<0, -21>::value), 21);
    EXPECT_EQ((static_gcd<-21, 0>::value), 21);
    EXPECT_EQ((static_gcd<-84, -30>::value), 6);
    EXPECT_EQ((static_gcd<35, -64>::value), 1);
}

TEST(StaticNumericTest, CheckedProductsReachSignedLimits) {
    constexpr auto max = numeric_traits<neforce::intmax_t>::max();
    EXPECT_EQ((safe_multiply<0, -max>::value), 0);
    EXPECT_EQ((safe_multiply<max, 1>::value), max);
    EXPECT_EQ((safe_multiply<-max, 1>::value), -max);
    EXPECT_EQ((safe_multiply<-7, -13>::value), 91);
    EXPECT_EQ((safe_multiply<7, -13>::value), -91);
}

TEST(StaticNumericTest, TwoWordOperationsPropagateCarryAndBorrow) {
    constexpr auto max = numeric_traits<neforce::uintmax_t>::max();
    using carry = big_add<1, max, 2, 1>;
    using borrow = big_sub<4, 0, 2, 1>;
    using equal = big_sub<9, max, 9, max>;
    using product = big_mul<max, max>;
    using zero_product = big_mul<0, max>;
    EXPECT_TRUE((big_less<1, max, 2, 0>::value));
    EXPECT_TRUE((big_less<1, max - 1, 1, max>::value));
    EXPECT_FALSE((big_less<1, max, 1, max>::value));
    EXPECT_FALSE((big_less<3, 0, 2, max>::value));
    EXPECT_EQ(carry::result_high, 4U);
    EXPECT_EQ(carry::result_low, 0U);
    EXPECT_EQ(borrow::result_high, 1U);
    EXPECT_EQ(borrow::result_low, max);
    EXPECT_EQ(equal::result_high | equal::result_low, 0U);
    EXPECT_EQ(product::result_high, max - 1);
    EXPECT_EQ(product::result_low, 1U);
    EXPECT_EQ(zero_product::result_high | zero_product::result_low, 0U);
}

TEST(StaticNumericTest, TwoWordDivisionHandlesWideQuotientAndRemainder) {
    constexpr auto max = numeric_traits<neforce::uintmax_t>::max();
    using by_one = big_div<max, max, 1>;
    using by_max = big_div<max, max, max>;
    using third = big_div<1, 0, 3>;
    using too_small = big_div<0, max - 1, max>;
    EXPECT_EQ(by_one::quotient_high, max);
    EXPECT_EQ(by_one::quotient_low, max);
    EXPECT_EQ(by_one::remainder, 0U);
    EXPECT_EQ(by_max::quotient_high, 1U);
    EXPECT_EQ(by_max::quotient_low, 1U);
    EXPECT_EQ(by_max::remainder, 0U);
    EXPECT_EQ(third::quotient_high, 0U);
    EXPECT_EQ(third::quotient_low, max / 3);
    EXPECT_EQ(third::remainder, 1U);
    EXPECT_EQ(too_small::quotient_high | too_small::quotient_low, 0U);
    EXPECT_EQ(too_small::remainder, max - 1);
}

TEST(StaticNumericTest, ParsesBasesAndDigitSeparatorsAtCompileTime) {
    EXPECT_EQ((static_char_digit<2, '1'>::value), 1U);
    EXPECT_EQ((static_char_digit<16, 'F'>::value), 15U);
    EXPECT_EQ((static_char_digit<16, 'f'>::value), 15U);
    EXPECT_EQ(static_number<10>::value, 0U);
    EXPECT_EQ(static_power<10>::value, 0U);
    EXPECT_EQ((static_power<10, '1', '\'', '2', '3'>::value), 100U);
    EXPECT_EQ((static_parse_int<'0'>::value), 0U);
    EXPECT_EQ((static_parse_int<'1', '\'', '2', '3'>::value), 123U);
    EXPECT_EQ((static_parse_int<'0', '7', '7'>::value), 63U);
    EXPECT_EQ((static_parse_int<'0', 'b', '1', '0', '1'>::value), 5U);
    EXPECT_EQ((static_parse_int<'0', 'B', '1', '\'', '0'>::value), 2U);
    EXPECT_EQ((static_parse_int<'0', 'x', 'F', 'f'>::value), 255U);
    EXPECT_EQ((static_parse_int<'0', 'X', '1', '0'>::value), 16U);
    static_assert(static_parse_int<'0', 'x', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f', 'f',
                                   'f'>::value == numeric_traits<uint64_t>::max(),
                  "the largest unsigned 64-bit literal must be accepted");
    EXPECT_EQ((static_select_int_t<'0'>::value), 0U);
    EXPECT_TRUE((is_same_v<typename static_select_int_t<'0'>::value_type, unsigned char>) );
    EXPECT_EQ((static_select_int_t<'2', '5', '5'>::value), 255U);
    EXPECT_TRUE((is_same_v<typename static_select_int_t<'2', '5', '5'>::value_type, unsigned char>) );
    EXPECT_EQ((static_select_int_t<'2', '5', '6'>::value), 256U);
    EXPECT_TRUE((is_same_v<typename static_select_int_t<'2', '5', '6'>::value_type, unsigned short>) );
}
