#include <NeForce/core/container/bitset.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(BitsetTest, DefaultConstructor) {
    bitset<8> bs;
    EXPECT_EQ(bs.size(), 8);
    EXPECT_FALSE(bs.empty());
    EXPECT_TRUE(bs.none());
    EXPECT_FALSE(bs.any());
}

TEST(BitsetTest, DefaultConstructorZeroSize) {
    bitset<0> bs;
    EXPECT_EQ(bs.size(), 0);
    EXPECT_TRUE(bs.empty());
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, IntegerConstructor) {
    bitset<8> bs(0b10100101u);
    EXPECT_TRUE(bs.test(0));
    EXPECT_FALSE(bs.test(1));
    EXPECT_TRUE(bs.test(2));
    EXPECT_FALSE(bs.test(3));
    EXPECT_FALSE(bs.test(4));
    EXPECT_TRUE(bs.test(5));
    EXPECT_FALSE(bs.test(6));
    EXPECT_TRUE(bs.test(7));
}

TEST(BitsetTest, IntegerConstructorLarge) {
    bitset<64> bs(0xDEADBEEFCAFEBABEuLL);
    EXPECT_EQ(bs.to_ullong(), 0xDEADBEEFCAFEBABEuLL);
}

TEST(BitsetTest, IntegerConstructorTruncation) {
    bitset<4> bs(0xFFu);
    EXPECT_TRUE(bs.test(0));
    EXPECT_TRUE(bs.test(1));
    EXPECT_TRUE(bs.test(2));
    EXPECT_TRUE(bs.test(3));
}

TEST(BitsetTest, StringConstructor) {
    bitset<8> bs("10100101"_s);
    EXPECT_TRUE(bs.test(7));
    EXPECT_FALSE(bs.test(6));
    EXPECT_TRUE(bs.test(5));
    EXPECT_FALSE(bs.test(4));
    EXPECT_FALSE(bs.test(3));
    EXPECT_TRUE(bs.test(2));
    EXPECT_FALSE(bs.test(1));
    EXPECT_TRUE(bs.test(0));
}

TEST(BitsetTest, StringConstructorShort) {
    bitset<8> bs("101"_s);
    EXPECT_TRUE(bs.test(2));
    EXPECT_FALSE(bs.test(1));
    EXPECT_TRUE(bs.test(0));
    EXPECT_FALSE(bs.test(3));
    EXPECT_FALSE(bs.test(7));
}

TEST(BitsetTest, StringConstructorLong) {
    bitset<4> bs("10101010"_s);
    EXPECT_TRUE(bs.test(3));
    EXPECT_FALSE(bs.test(2));
    EXPECT_TRUE(bs.test(1));
    EXPECT_FALSE(bs.test(0));
}

TEST(BitsetTest, StringConstructorCustomChars) {
    bitset<8> bs("baabbaab"_sv, 'a', 'b');
    EXPECT_TRUE(bs.test(7));
    EXPECT_FALSE(bs.test(6));
    EXPECT_FALSE(bs.test(5));
    EXPECT_TRUE(bs.test(4));
    EXPECT_TRUE(bs.test(3));
    EXPECT_FALSE(bs.test(2));
    EXPECT_FALSE(bs.test(1));
    EXPECT_TRUE(bs.test(0));
}

TEST(BitsetTest, StringConstructorExact) {
    bitset<8> bs(string_view{"11110000"});
    EXPECT_TRUE(bs.test(7));
    EXPECT_TRUE(bs.test(6));
    EXPECT_TRUE(bs.test(5));
    EXPECT_TRUE(bs.test(4));
    EXPECT_FALSE(bs.test(3));
    EXPECT_FALSE(bs.test(2));
    EXPECT_FALSE(bs.test(1));
    EXPECT_FALSE(bs.test(0));
}

TEST(BitsetTest, CStringConstructor) {
    bitset<8> bs("10101010");
    EXPECT_TRUE(bs.test(7));
    EXPECT_FALSE(bs.test(6));
    EXPECT_TRUE(bs.test(5));
    EXPECT_FALSE(bs.test(4));
    EXPECT_TRUE(bs.test(3));
    EXPECT_FALSE(bs.test(2));
    EXPECT_TRUE(bs.test(1));
    EXPECT_FALSE(bs.test(0));
}

TEST(BitsetTest, SetAll) {
    bitset<8> bs;
    bs.set();
    EXPECT_TRUE(bs.all());
    for (size_t i = 0; i < 8; ++i) {
        EXPECT_TRUE(bs.test(i));
    }
}

TEST(BitsetTest, SetSingleBit) {
    bitset<8> bs;
    bs.set(3);
    EXPECT_TRUE(bs.test(3));
    EXPECT_FALSE(bs.test(2));
    EXPECT_EQ(bs.count(), 1);
}

TEST(BitsetTest, SetSingleBitToFalse) {
    bitset<8> bs(0xFFu);
    bs.set(3, false);
    EXPECT_FALSE(bs.test(3));
    EXPECT_TRUE(bs.test(2));
    EXPECT_EQ(bs.count(), 7);
}

TEST(BitsetTest, ResetAll) {
    bitset<8> bs(0xFFu);
    bs.reset();
    EXPECT_TRUE(bs.none());
    for (size_t i = 0; i < 8; ++i) {
        EXPECT_FALSE(bs.test(i));
    }
}

TEST(BitsetTest, ResetSingleBit) {
    bitset<8> bs(0xFFu);
    bs.reset(5);
    EXPECT_FALSE(bs.test(5));
    EXPECT_TRUE(bs.test(4));
    EXPECT_EQ(bs.count(), 7);
}

TEST(BitsetTest, FlipAll) {
    bitset<8> bs(0x0Fu);
    bs.flip();
    EXPECT_EQ(bs.to_ulong(), 0xF0u);
}

TEST(BitsetTest, FlipSingleBit) {
    bitset<8> bs;
    bs.flip(2);
    EXPECT_TRUE(bs.test(2));
    bs.flip(2);
    EXPECT_FALSE(bs.test(2));
}

TEST(BitsetTest, ConstSubscript) {
    const bitset<8> bs(0x0Fu);
    EXPECT_TRUE(bs[0]);
    EXPECT_TRUE(bs[1]);
    EXPECT_TRUE(bs[2]);
    EXPECT_TRUE(bs[3]);
    EXPECT_FALSE(bs[4]);
}

TEST(BitsetTest, NonConstSubscript) {
    bitset<8> bs;
    bs[3] = true;
    EXPECT_TRUE(bs.test(3));
    bs[3] = false;
    EXPECT_FALSE(bs.test(3));
}

TEST(BitsetTest, ReferenceAssignFromReference) {
    bitset<8> bs1(0x01u);
    bitset<8> bs2(0x80u);
    bs1[0] = bs2[7];
    EXPECT_TRUE(bs1.test(0));
}

TEST(BitsetTest, ReferenceFlip) {
    bitset<8> bs;
    bs[5].flip();
    EXPECT_TRUE(bs.test(5));
    bs[5].flip();
    EXPECT_FALSE(bs.test(5));
}

TEST(BitsetTest, ReferenceBoolConversion) {
    bitset<8> bs(0x04u);
    bool val = static_cast<bool>(bs[2]);
    EXPECT_TRUE(val);
}

TEST(BitsetTest, Test) {
    bitset<8> bs(0xAAu);
    EXPECT_TRUE(bs.test(1));
    EXPECT_TRUE(bs.test(3));
    EXPECT_TRUE(bs.test(5));
    EXPECT_TRUE(bs.test(7));
    EXPECT_FALSE(bs.test(0));
    EXPECT_FALSE(bs.test(2));
}

TEST(BitsetTest, AndAssignment) {
    bitset<8> bs1(0x0Fu);
    bitset<8> bs2(0xF0u);
    bs1 &= bs2;
    EXPECT_EQ(bs1.to_ulong(), 0u);
}

TEST(BitsetTest, OrAssignment) {
    bitset<8> bs1(0x0Fu);
    bitset<8> bs2(0xF0u);
    bs1 |= bs2;
    EXPECT_EQ(bs1.to_ulong(), 0xFFu);
}

TEST(BitsetTest, XorAssignment) {
    bitset<8> bs1(0xFFu);
    bitset<8> bs2(0x0Fu);
    bs1 ^= bs2;
    EXPECT_EQ(bs1.to_ulong(), 0xF0u);
}

TEST(BitsetTest, BitwiseNot) {
    bitset<8> bs(0x0Fu);
    auto res = ~bs;
    EXPECT_EQ(res.to_ulong(), 0xF0u);
}

TEST(BitsetTest, LeftShiftAssignment) {
    bitset<8> bs(0x0Fu);
    bs <<= 2;
    EXPECT_EQ(bs.to_ulong(), 0x3Cu);
}

TEST(BitsetTest, LeftShiftAssignmentLarge) {
    bitset<8> bs(0xFFu);
    bs <<= 10;
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, LeftShiftAssignmentExactSize) {
    bitset<8> bs(0xFFu);
    bs <<= 8;
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, RightShiftAssignment) {
    bitset<8> bs(0xF0u);
    bs >>= 2;
    EXPECT_EQ(bs.to_ulong(), 0x3Cu);
}

TEST(BitsetTest, RightShiftAssignmentLarge) {
    bitset<8> bs(0xFFu);
    bs >>= 10;
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, RightShiftAssignmentExactSize) {
    bitset<8> bs(0xFFu);
    bs >>= 8;
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, LeftShiftAssignmentCrossBlock) {
    bitset<128> bs;
    bs.set(0);
    bs.set(63);
    bs <<= 64;
    EXPECT_TRUE(bs.test(64));
    EXPECT_TRUE(bs.test(127));
    EXPECT_FALSE(bs.test(0));
    EXPECT_FALSE(bs.test(63));
}

TEST(BitsetTest, RightShiftAssignmentCrossBlock) {
    bitset<128> bs;
    bs.set(64);
    bs.set(127);
    bs >>= 64;
    EXPECT_TRUE(bs.test(0));
    EXPECT_TRUE(bs.test(63));
    EXPECT_FALSE(bs.test(64));
    EXPECT_FALSE(bs.test(127));
}

TEST(BitsetTest, Count) {
    bitset<8> bs(0xAAu);
    EXPECT_EQ(bs.count(), 4);
}

TEST(BitsetTest, CountAllOnes) {
    bitset<8> bs(0xFFu);
    EXPECT_EQ(bs.count(), 8);
}

TEST(BitsetTest, CountAllZeros) {
    bitset<8> bs;
    EXPECT_EQ(bs.count(), 0);
}

TEST(BitsetTest, All) {
    bitset<8> bs(0xFFu);
    EXPECT_TRUE(bs.all());
    bs.reset(0);
    EXPECT_FALSE(bs.all());
}

TEST(BitsetTest, Any) {
    bitset<8> bs;
    EXPECT_FALSE(bs.any());
    bs.set(4);
    EXPECT_TRUE(bs.any());
}

TEST(BitsetTest, None) {
    bitset<8> bs;
    EXPECT_TRUE(bs.none());
    bs.set(0);
    EXPECT_FALSE(bs.none());
}

TEST(BitsetTest, ToUlong) {
    bitset<8> bs(0xABu);
    EXPECT_EQ(bs.to_ulong(), 0xABuL);
}

TEST(BitsetTest, ToUlongLarge) {
    bitset<32> bs(0xDEADBEEFuL);
    EXPECT_EQ(bs.to_ulong(), 0xDEADBEEFuL);
}

TEST(BitsetTest, ToUllong) {
    bitset<64> bs(0xDEADBEEFCAFEBABEuLL);
    EXPECT_EQ(bs.to_ullong(), 0xDEADBEEFCAFEBABEuLL);
}

TEST(BitsetTest, EqualTo) {
    bitset<8> bs1(0xAAu);
    bitset<8> bs2(0xAAu);
    EXPECT_TRUE(bs1.equal_to(bs2));
}

TEST(BitsetTest, NotEqualTo) {
    bitset<8> bs1(0xAAu);
    bitset<8> bs2(0x55u);
    EXPECT_FALSE(bs1.equal_to(bs2));
}

TEST(BitsetTest, LessThan) {
    bitset<8> bs1(0x0Fu);
    bitset<8> bs2(0xF0u);
    EXPECT_TRUE(bs1.less_than(bs2));
    EXPECT_FALSE(bs2.less_than(bs1));
}

TEST(BitsetTest, EqualityOperator) {
    bitset<8> bs1(0xAAu);
    bitset<8> bs2(0xAAu);
    bitset<8> bs3(0x55u);
    EXPECT_TRUE(bs1 == bs2);
    EXPECT_FALSE(bs1 == bs3);
}

TEST(BitsetTest, InequalityOperator) {
    bitset<8> bs1(0xAAu);
    bitset<8> bs2(0x55u);
    EXPECT_TRUE(bs1 != bs2);
}

TEST(BitsetTest, LessThanOperator) {
    bitset<8> bs1(0x0Fu);
    bitset<8> bs2(0xF0u);
    EXPECT_TRUE(bs1 < bs2);
}

TEST(BitsetTest, GreaterThanOperator) {
    bitset<8> bs1(0xF0u);
    bitset<8> bs2(0x0Fu);
    EXPECT_TRUE(bs1 > bs2);
}

TEST(BitsetTest, LessThanOrEqualOperator) {
    bitset<8> bs1(0x0Fu);
    bitset<8> bs2(0x0Fu);
    bitset<8> bs3(0xF0u);
    EXPECT_TRUE(bs1 <= bs2);
    EXPECT_TRUE(bs1 <= bs3);
}

TEST(BitsetTest, GreaterThanOrEqualOperator) {
    bitset<8> bs1(0xF0u);
    bitset<8> bs2(0xF0u);
    bitset<8> bs3(0x0Fu);
    EXPECT_TRUE(bs1 >= bs2);
    EXPECT_TRUE(bs1 >= bs3);
}

TEST(BitsetTest, ToStringDefault) {
    bitset<8> bs(0xAAu);
    string str = bs.to_string();
    EXPECT_EQ(str, "10101010"_s);
}

TEST(BitsetTest, ToStringCustomChars) {
    bitset<8> bs(0xAAu);
    string str = bs.to_string('F', 'T');
    EXPECT_EQ(str, "TFTFTFTF"_s);
}

TEST(BitsetTest, ToStringZero) {
    bitset<8> bs;
    string str = bs.to_string();
    EXPECT_EQ(str, "00000000"_s);
}

TEST(BitsetTest, ToStringAllOnes) {
    bitset<8> bs(0xFFu);
    string str = bs.to_string();
    EXPECT_EQ(str, "11111111"_s);
}

TEST(BitsetTest, Swap) {
    bitset<8> bs1(0xAAu);
    bitset<8> bs2(0x55u);
    bs1.swap(bs2);
    EXPECT_EQ(bs1.to_ulong(), 0x55u);
    EXPECT_EQ(bs2.to_ulong(), 0xAAu);
}

TEST(BitsetTest, LargeBitset) {
    bitset<1000> bs;
    EXPECT_EQ(bs.size(), 1000);
    EXPECT_TRUE(bs.none());
    bs.set(999);
    EXPECT_TRUE(bs.test(999));
    bs.set(0);
    EXPECT_TRUE(bs.test(0));
    EXPECT_EQ(bs.count(), 2);
}

TEST(BitsetTest, CrossWordBoundarySet) {
    bitset<128> bs;
    bs.set(0);
    bs.set(63);
    bs.set(64);
    bs.set(127);
    EXPECT_TRUE(bs.test(0));
    EXPECT_TRUE(bs.test(63));
    EXPECT_TRUE(bs.test(64));
    EXPECT_TRUE(bs.test(127));
}

TEST(BitsetTest, CrossWordBoundaryReset) {
    bitset<128> bs;
    bs.set();
    bs.reset(0);
    bs.reset(63);
    bs.reset(64);
    bs.reset(127);
    EXPECT_FALSE(bs.test(0));
    EXPECT_FALSE(bs.test(63));
    EXPECT_FALSE(bs.test(64));
    EXPECT_FALSE(bs.test(127));
    EXPECT_EQ(bs.count(), 124);
}

TEST(BitsetTest, CrossWordBoundaryFlip) {
    bitset<128> bs;
    bs.flip(0);
    bs.flip(63);
    bs.flip(64);
    bs.flip(127);
    EXPECT_TRUE(bs.test(0));
    EXPECT_TRUE(bs.test(63));
    EXPECT_TRUE(bs.test(64));
    EXPECT_TRUE(bs.test(127));
}

TEST(BitsetTest, ReferenceLargeBitset) {
    bitset<256> bs;
    bs[200] = true;
    EXPECT_TRUE(bs.test(200));
    bool val = static_cast<bool>(bs[200]);
    EXPECT_TRUE(val);
}

TEST(BitsetTest, AndAssignmentLarge) {
    bitset<128> bs1;
    bs1.set();
    bitset<128> bs2;
    bs2.set(0);
    bs2.set(64);
    bs1 &= bs2;
    EXPECT_TRUE(bs1.test(0));
    EXPECT_TRUE(bs1.test(64));
    EXPECT_FALSE(bs1.test(1));
    EXPECT_FALSE(bs1.test(63));
}

TEST(BitsetTest, OrAssignmentLarge) {
    bitset<128> bs1;
    bs1.set(0);
    bitset<128> bs2;
    bs2.set(64);
    bs1 |= bs2;
    EXPECT_TRUE(bs1.test(0));
    EXPECT_TRUE(bs1.test(64));
}

TEST(BitsetTest, XorAssignmentLarge) {
    bitset<128> bs1;
    bs1.set();
    bitset<128> bs2;
    bs2.set(0);
    bs2.set(64);
    bs1 ^= bs2;
    EXPECT_FALSE(bs1.test(0));
    EXPECT_FALSE(bs1.test(64));
    EXPECT_TRUE(bs1.test(1));
    EXPECT_TRUE(bs1.test(63));
}

TEST(BitsetTest, BitwiseNotLarge) {
    bitset<128> bs;
    bs.set(0);
    bs.set(64);
    auto res = ~bs;
    EXPECT_FALSE(res.test(0));
    EXPECT_FALSE(res.test(64));
    EXPECT_TRUE(res.test(1));
    EXPECT_TRUE(res.test(63));
}

TEST(BitsetTest, MaskCorrectness) {
    bitset<10> bs;
    bs.set();
    EXPECT_TRUE(bs.test(9));
    EXPECT_EQ(bs.count(), 10);
    bs.flip();
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, NonMultipleOfWordSize) {
    bitset<10> bs(0x3FFu);
    EXPECT_TRUE(bs.all());
    EXPECT_EQ(bs.count(), 10);
    bs >>= 2;
    EXPECT_FALSE(bs.test(9));
    EXPECT_FALSE(bs.test(8));
    EXPECT_TRUE(bs.test(7));
}

TEST(BitsetTest, SingleWordBitset) {
    bitset<32> bs(0xFFFFFFFFu);
    EXPECT_TRUE(bs.all());
    bs.set(31, false);
    EXPECT_EQ(bs.count(), 31);
}

TEST(BitsetTest, ExactWordBitset) {
    bitset<64> bs;
    bs.set();
    EXPECT_TRUE(bs.all());
    EXPECT_EQ(bs.count(), 64);
}

TEST(BitsetTest, ZeroSizeBitset) {
    bitset<0> bs;
    EXPECT_EQ(bs.size(), 0);
    EXPECT_TRUE(bs.empty());
    EXPECT_TRUE(bs.none());
    EXPECT_FALSE(bs.any());
    EXPECT_TRUE(bs.all());
    EXPECT_EQ(bs.count(), 0);
}

TEST(BitsetTest, ZeroSizeBitsetEquality) {
    bitset<0> bs1;
    bitset<0> bs2;
    EXPECT_TRUE(bs1 == bs2);
    EXPECT_FALSE(bs1 < bs2);
}

TEST(BitsetTest, ToStringLarge) {
    bitset<5> bs(0b11001u);
    string str = bs.to_string();
    EXPECT_EQ(str, "11001"_s);
}

TEST(BitsetTest, StringConstructorEmpty) {
    bitset<4> bs(string_view{""});
    EXPECT_TRUE(bs.none());
}

TEST(BitsetTest, StringConstructorAllSameChar) {
    bitset<8> bs("oooooooo"_sv, 'x', 'o');
    EXPECT_TRUE(bs.all());
}

#ifdef NEFORCE_STATE_DEBUG

TEST(BitsetDeathTest, OutOfRangeSet) {
    bitset<8> bs;
    EXPECT_DEBUG_DEATH(bs.set(8), "");
}

TEST(BitsetDeathTest, OutOfRangeReset) {
    bitset<8> bs;
    EXPECT_DEBUG_DEATH(bs.reset(8), "");
}

TEST(BitsetDeathTest, OutOfRangeFlip) {
    bitset<8> bs;
    EXPECT_DEBUG_DEATH(bs.flip(8), "");
}

TEST(BitsetDeathTest, OutOfRangeTest) {
    bitset<8> bs;
    EXPECT_DEBUG_DEATH(ignore = bs.test(8), "");
}

TEST(BitsetDeathTest, OutOfRangeSubscript) {
    bitset<8> bs;
    EXPECT_DEBUG_DEATH(ignore = bs[8], "");
}

TEST(BitsetDeathTest, OutOfRangeConstSubscript) {
    const bitset<8> bs;
    EXPECT_DEBUG_DEATH(ignore = bs[8], "");
}

#endif
