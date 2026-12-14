#include <NeForce/core/interface/inumeric.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(INumericTest, BinaryArithmeticKeepsOperandsAndPreservesOperandOrder) {
    const integer64 left(-21);
    const integer64 right(4);
    const iarithmetic<integer64>& arithmetic = left;
    EXPECT_EQ((arithmetic + right).value(), -17);
    EXPECT_EQ((arithmetic - right).value(), -25);
    EXPECT_EQ((arithmetic * right).value(), -84);
    EXPECT_EQ((arithmetic / right).value(), -5);
    EXPECT_EQ(left.value(), -21);
    EXPECT_EQ(right.value(), 4);
}

TEST(INumericTest, PostfixOperationsReturnPreviousValueAndShareDerivedState) {
    integer64 value(0);
    iarithmetic<integer64>& arithmetic = value;
    EXPECT_EQ((arithmetic--).value(), 0);
    EXPECT_EQ(value.value(), -1);
    EXPECT_EQ((arithmetic++).value(), -1);
    EXPECT_EQ(value.value(), 0);
    EXPECT_EQ(&arithmetic.operator+=(integer64(7)), &value);
    EXPECT_EQ(value.value(), 7);
}

TEST(INumericTest, BitwiseOperationsDoNotMutateInputAndPropagateInvalidShift) {
    const uinteger64 value(0xA5);
    const ibinary<uinteger64>& bits = value;
    EXPECT_EQ((bits & uinteger64(0x0F)).value(), 0x05u);
    EXPECT_EQ((bits | uinteger64(0xF0)).value(), 0xF5u);
    EXPECT_EQ((bits ^ uinteger64(0xFF)).value(), 0x5Au);
    EXPECT_EQ((bits << 0).value(), 0xA5u);
    EXPECT_EQ((bits >> 63).value(), 0u);
    EXPECT_THROW((void) (bits << 64), value_exception);
    EXPECT_EQ(value.value(), 0xA5u);
}
