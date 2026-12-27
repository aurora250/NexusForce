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

TEST(INumericTest, ModuloUnaryAndCompoundBitwiseOperations) {
    const integer64 left(-21);
    const integer64 right(4);
    const iarithmetic<integer64>& arithmetic = left;
    EXPECT_EQ((arithmetic % right).value(), -1);
    EXPECT_EQ((arithmetic % integer64(5)).value(), -1);
    integer64 mutable_value(10);
    iarithmetic<integer64>& modifiable = mutable_value;
    EXPECT_EQ(&modifiable.operator-=(integer64(3)), &mutable_value);
    EXPECT_EQ(mutable_value.value(), 7);
    EXPECT_EQ(&modifiable.operator*=(integer64(3)), &mutable_value);
    EXPECT_EQ(mutable_value.value(), 21);
    EXPECT_EQ(&modifiable.operator/=(integer64(3)), &mutable_value);
    EXPECT_EQ(mutable_value.value(), 7);
    EXPECT_EQ(&modifiable.operator%=(integer64(4)), &mutable_value);
    EXPECT_EQ(mutable_value.value(), 3);
    EXPECT_EQ(&modifiable.operator++(), &mutable_value);
    EXPECT_EQ(mutable_value.value(), 4);
    EXPECT_EQ(&modifiable.operator--(), &mutable_value);
    EXPECT_EQ(mutable_value.value(), 3);

    uinteger64 bits_value(0x0Fu);
    ibinary<uinteger64>& bits = bits_value;
    EXPECT_EQ((~bits).value(), ~static_cast<uint64_t>(0x0Fu));
    EXPECT_EQ(&bits.operator&=(uinteger64(0x03F)), &bits_value);
    EXPECT_EQ(bits_value.value(), 0x0Fu);
    EXPECT_EQ(&bits.operator|=(uinteger64(0xF0)), &bits_value);
    EXPECT_EQ(bits_value.value(), 0xFFu);
    EXPECT_EQ(&bits.operator^=(uinteger64(0x0F)), &bits_value);
    EXPECT_EQ(bits_value.value(), 0xF0u);
    EXPECT_EQ(&bits.operator<<=(4), &bits_value);
    EXPECT_EQ(bits_value.value(), 0xF00u);
    EXPECT_EQ(&bits.operator>>=(4), &bits_value);
    EXPECT_EQ(bits_value.value(), 0xF0u);
}

TEST(INumericTest, CrpOperatorsPreserveDerivedNoexceptContracts) {
    const integer64 left(6);
    const integer64 right(3);
    const iarithmetic<integer64>& arithmetic = left;
    static_assert(noexcept(arithmetic + right), "addition follows the derived operator+=");
    static_assert(noexcept(arithmetic - right), "subtraction follows the derived operator-=");
    static_assert(noexcept(arithmetic * right), "multiplication follows the derived operator*=");
    static_assert(!noexcept(arithmetic / right), "division must remain potentially throwing");
    static_assert(!noexcept(arithmetic % right), "modulo follows the throwing derived operator%=");
    integer64 mutable_value(6);
    iarithmetic<integer64>& modifiable = mutable_value;
    static_assert(noexcept(modifiable += right), "compound addition preserves the derived noexcept contract");
    static_assert(noexcept(modifiable -= right), "compound subtraction preserves the derived noexcept contract");
    static_assert(noexcept(modifiable *= right), "compound multiplication preserves the derived noexcept contract");
    static_assert(noexcept(modifiable++), "postfix increment follows the derived operator++");
    static_assert(noexcept(modifiable--), "postfix decrement follows the derived operator--");
    EXPECT_EQ((arithmetic + right).value(), 9);
    EXPECT_EQ((arithmetic % right).value(), 0);
    modifiable += right;
    EXPECT_EQ(mutable_value.value(), 9);
    const uinteger64 mask(0xF0);
    const uinteger64 other(0x3C);
    const ibinary<uinteger64>& bits = mask;
    static_assert(noexcept(bits & other), "bitwise and follows the derived operator&=");
    static_assert(noexcept(bits | other), "bitwise or follows the derived operator|=");
    static_assert(noexcept(bits ^ other), "bitwise xor follows the derived operator^=");
    static_assert(noexcept(~bits), "bitwise not follows the derived operator~");
    uinteger64 mutable_bits(0xF0);
    ibinary<uinteger64>& writable_bits = mutable_bits;
    static_assert(noexcept(writable_bits &= other), "compound and preserves the derived noexcept contract");
    static_assert(noexcept(writable_bits |= other), "compound or preserves the derived noexcept contract");
    static_assert(noexcept(writable_bits ^= other), "compound xor preserves the derived noexcept contract");
    EXPECT_EQ((bits & other).value(), 0x30u);
    EXPECT_EQ((bits | other).value(), 0xFCu);
    EXPECT_EQ((bits ^ other).value(), 0xCCu);
    writable_bits &= other;
    EXPECT_EQ(mutable_bits.value(), 0x30u);
}
