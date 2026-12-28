#include <NeForce/core/utility/byte_size.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ByteSizeTest, DefaultConstructor_ZeroBytes) {
    byte_size bs;
    EXPECT_EQ(bs.bytes(), 0ULL);
    EXPECT_TRUE(bs.is_zero());
}

TEST(ByteSizeTest, ExplicitFromUint64_ExactValue) {
    byte_size bs(1024ULL);
    EXPECT_EQ(bs.bytes(), 1024ULL);
}

TEST(ByteSizeTest, FromValueUnit_BinaryTrue) {
    byte_size bs(decimal_t(1.5), byte_size::unit::KB, true);
    EXPECT_EQ(bs.bytes(), 1536ULL);
}

TEST(ByteSizeTest, FromValueUnit_BinaryFalse) {
    byte_size bs(decimal_t(2.5), byte_size::unit::MB, false);
    EXPECT_EQ(bs.bytes(), 2500000ULL);
}

TEST(ByteSizeTest, FromValueUnit_NegativeValueThrows) {
    EXPECT_THROW(byte_size(decimal_t(-1.0), byte_size::unit::KB, true), value_exception);
}

TEST(ByteSizeTest, FromValueUnit_AutoUnitThrows) {
    EXPECT_THROW(byte_size(decimal_t(10.0), byte_size::unit::AUTO, true), value_exception);
}

TEST(ByteSizeTest, FromValueUnit_OverflowThrows) {
    EXPECT_THROW(byte_size(decimal_t(18.0), byte_size::unit::EB, true), value_exception);
}

TEST(ByteSizeTest, Parse_NoUnitDefaultByte) {
    auto bs = byte_size::parse("1024");
    EXPECT_EQ(bs.bytes(), 1024ULL);
}

TEST(ByteSizeTest, Parse_WithBinaryUnit) {
    auto bs = byte_size::parse("2 KB");
    EXPECT_EQ(bs.bytes(), 2048ULL);
}

TEST(ByteSizeTest, Parse_DecimalMode) {
    auto bs = byte_size::parse("2 KB", false);
    EXPECT_EQ(bs.bytes(), 2000ULL);
}

TEST(ByteSizeTest, Parse_CaseInsensitive) {
    auto bs = byte_size::parse("1.5 gb");
    EXPECT_EQ(bs.bytes(), static_cast<uint64_t>(1.5 * 1024 * 1024 * 1024));
}

TEST(ByteSizeTest, Parse_SingleLetterAlias) {
    auto bs = byte_size::parse("3M");
    EXPECT_EQ(bs.bytes(), 3ULL * 1024 * 1024);
}

TEST(ByteSizeTest, Parse_WithSpaces) {
    auto bs = byte_size::parse("  500  kB  ");
    EXPECT_EQ(bs.bytes(), 500ULL * 1024);
}

TEST(ByteSizeTest, Parse_EmptyStringThrows) { EXPECT_THROW(ignore = byte_size::parse(""), value_exception); }

TEST(ByteSizeTest, Parse_InvalidNumberThrows) { EXPECT_THROW(ignore = byte_size::parse("abc"), value_exception); }

TEST(ByteSizeTest, Parse_NegativeNumberThrows) { EXPECT_THROW(ignore = byte_size::parse("-10 B"), value_exception); }

TEST(ByteSizeTest, Parse_UnknownUnitThrows) { EXPECT_THROW(ignore = byte_size::parse("10 XY"), value_exception); }

TEST(ByteSizeTest, Parse_OnlyUnitThrows) { EXPECT_THROW(ignore = byte_size::parse("KB"), value_exception); }

TEST(ByteSizeTest, As_ToSameUnit) {
    byte_size bs(1024ULL);
    auto val = bs.as(byte_size::unit::B);
    EXPECT_DOUBLE_EQ(static_cast<double>(val), 1024.0);
}

TEST(ByteSizeTest, As_ToHigherUnitBinary) {
    byte_size bs(2048ULL);
    auto val = bs.as(byte_size::unit::KB, true);
    EXPECT_DOUBLE_EQ(static_cast<double>(val), 2.0);
}

TEST(ByteSizeTest, As_DecimalMode) {
    byte_size bs(2000ULL);
    auto val = bs.as(byte_size::unit::KB, false);
    EXPECT_DOUBLE_EQ(static_cast<double>(val), 2.0);
}

TEST(ByteSizeTest, As_AutoUnitThrows) {
    byte_size bs(100ULL);
    EXPECT_THROW(ignore = bs.as(byte_size::unit::AUTO, true), value_exception);
}

TEST(ByteSizeTest, ToStringDefault_Zero) {
    byte_size bs;
    EXPECT_EQ(bs.to_string(), "0.00 B");
}

TEST(ByteSizeTest, ToStringDefault_AutoUnit) {
    byte_size bs(1024ULL);
    EXPECT_EQ(bs.to_string(), "1.00 KiB");
}

TEST(ByteSizeTest, ToStringDefault_LargeValue) {
    byte_size bs(3ULL * 1024 * 1024 * 1024);
    EXPECT_EQ(bs.to_string(), "3.00 GiB");
}

TEST(ByteSizeTest, ToString_SpecificUnit) {
    byte_size bs(1536ULL);
    EXPECT_EQ(bs.to_string(byte_size::unit::B, 0, true), "1536 B");
    EXPECT_EQ(bs.to_string(byte_size::unit::KB, 2, true), "1.50 KiB");
}

TEST(ByteSizeTest, ToString_DecimalMode) {
    byte_size bs(1500ULL);
    EXPECT_EQ(bs.to_string(byte_size::unit::KB, 1, false), "1.5 kB");
}

TEST(ByteSizeTest, ToString_Precision) {
    byte_size bs(1025ULL);
    EXPECT_EQ(bs.to_string(byte_size::unit::KB, 4, true), "1.0010 KiB");
}

TEST(ByteSizeTest, ToString_MaxValueAuto) {
    byte_size bs(numeric_traits<uint64_t>::max());
    auto str = bs.to_string();
    EXPECT_FALSE(str.empty());
}

TEST(ByteSizeTest, Addition) {
    byte_size a(1000ULL);
    byte_size b(24ULL);
    byte_size c = a + b;
    EXPECT_EQ(c.bytes(), 1024ULL);
}

TEST(ByteSizeTest, Subtraction) {
    byte_size a(2048ULL);
    byte_size b(1024ULL);
    byte_size c = a - b;
    EXPECT_EQ(c.bytes(), 1024ULL);
}

TEST(ByteSizeTest, SubtractionUnderflowThrows) {
    byte_size a(500ULL);
    byte_size b(1000ULL);
    EXPECT_THROW(ignore = a - b, value_exception);
}

TEST(ByteSizeTest, Multiplication) {
    byte_size a(512ULL);
    byte_size c = a * 2;
    EXPECT_EQ(c.bytes(), 1024ULL);
}

TEST(ByteSizeTest, MultiplicationOverflowThrows) {
    byte_size a(numeric_traits<uint64_t>::max());
    EXPECT_THROW(ignore = a * 2, value_exception);
}

TEST(ByteSizeTest, Division) {
    byte_size a(2048ULL);
    byte_size c = a / 2;
    EXPECT_EQ(c.bytes(), 1024ULL);
}

TEST(ByteSizeTest, DivisionByZeroThrows) {
    byte_size a(100ULL);
    EXPECT_THROW(ignore = a / 0, value_exception);
}

TEST(ByteSizeTest, FriendMultiplication) {
    byte_size a(512ULL);
    byte_size c = 3 * a;
    EXPECT_EQ(c.bytes(), 1536ULL);
}

TEST(ByteSizeTest, CompoundAddition) {
    byte_size a(1000ULL);
    a += byte_size(24ULL);
    EXPECT_EQ(a.bytes(), 1024ULL);
}

TEST(ByteSizeTest, CompoundSubtraction) {
    byte_size a(2048ULL);
    a -= byte_size(1024ULL);
    EXPECT_EQ(a.bytes(), 1024ULL);
}

TEST(ByteSizeTest, CompoundSubtractionUnderflowThrows) {
    byte_size a(500ULL);
    EXPECT_THROW(a -= byte_size(1000ULL), value_exception);
}

TEST(ByteSizeTest, CompoundMultiplication) {
    byte_size a(512ULL);
    a *= 3;
    EXPECT_EQ(a.bytes(), 1536ULL);
}

TEST(ByteSizeTest, CompoundDivision) {
    byte_size a(2048ULL);
    a /= 4;
    EXPECT_EQ(a.bytes(), 512ULL);
}

TEST(ByteSizeTest, CompoundDivisionByZeroThrows) {
    byte_size a(100ULL);
    EXPECT_THROW(a /= 0, value_exception);
}

TEST(ByteSizeTest, Equality) {
    byte_size a(1024ULL);
    byte_size b(1024ULL);
    byte_size c(2048ULL);
    EXPECT_TRUE(a == b);
    EXPECT_FALSE(a == c);
}

TEST(ByteSizeTest, LessThan) {
    byte_size a(100ULL);
    byte_size b(200ULL);
    EXPECT_TRUE(a < b);
    EXPECT_FALSE(b < a);
}

TEST(ByteSizeTest, IsZero) {
    EXPECT_TRUE(byte_size().is_zero());
    EXPECT_TRUE(byte_size(0ULL).is_zero());
    EXPECT_FALSE(byte_size(1ULL).is_zero());
}

TEST(ByteSizeTest, ToHash) {
    byte_size a(12345ULL);
    byte_size b(12345ULL);
    EXPECT_EQ(a.to_hash(), b.to_hash());
    EXPECT_NE(a.to_hash(), byte_size(54321ULL).to_hash());
}

TEST(ByteSizeTest, UnpackageTrait) {
    bool is_same = is_same_v<unpackage<byte_size>::type, uint64_t>;
    EXPECT_TRUE(is_same);
}

TEST(ByteSizeLiterals, ByteLiteral) {
    auto bs = 1024_B;
    EXPECT_EQ(bs.bytes(), 1024ULL);
}

TEST(ByteSizeLiterals, ByteDecimalLiteral) {
    auto val = 1024.0_B;
    EXPECT_EQ(val.bytes(), 1024ULL);
}

TEST(ByteSizeLiterals, KBLiterals) {
    EXPECT_EQ((1_KB).bytes(), 1024ULL);
    EXPECT_EQ((1.5_KB).bytes(), 1536ULL);
}

TEST(ByteSizeLiterals, MBLiterals) {
    EXPECT_EQ((1_MB).bytes(), 1024ULL * 1024);
    EXPECT_EQ((2.0_MB).bytes(), 2 * 1024 * 1024);
}

TEST(ByteSizeLiterals, GBLiterals) {
    EXPECT_EQ((1_GB).bytes(), 1024ULL * 1024 * 1024);
    EXPECT_EQ((0.5_GB).bytes(), 536870912ULL);
}

TEST(ByteSizeLiterals, TBLiterals) { EXPECT_EQ((1_TB).bytes(), 1024ULL * 1024 * 1024 * 1024); }

TEST(ByteSizeLiterals, PBLiterals) { EXPECT_EQ((1_PB).bytes(), 1024ULL * 1024 * 1024 * 1024 * 1024); }

TEST(ByteSizeLiterals, EBLiterals) { EXPECT_EQ((1_EB).bytes(), 1024ULL * 1024 * 1024 * 1024 * 1024 * 1024); }

TEST(ByteSizeTest, MaxUint64RoundTrip) {
    byte_size bs(numeric_traits<uint64_t>::max());
    EXPECT_EQ(bs.bytes(), numeric_traits<uint64_t>::max());
}

TEST(ByteSizeTest, AsLargeValuePrecision) {
    byte_size bs(numeric_traits<uint64_t>::max());
    auto val = bs.as(byte_size::unit::EB, true);
    EXPECT_GT(val, 15.9L);
    EXPECT_LE(val, 16.0L);
}

TEST(ByteSizeTest, FromValueUnit_NearMaxUint64) {
    constexpr uint64_t max_val = numeric_traits<uint64_t>::max();
    constexpr uint64_t base = 1024;
    constexpr uint64_t quotient = max_val / base;
    constexpr uint64_t expected = quotient * base;
    byte_size bs(static_cast<uint64_t>(expected));
    EXPECT_EQ(bs.bytes(), expected);
}

TEST(ByteSizeTest, IntegerComparisonsRespectBoundaries) {
    const byte_size four(4ULL);
    EXPECT_TRUE(four > 3);
    EXPECT_FALSE(four > 4);
    EXPECT_TRUE(3 < four);
    EXPECT_FALSE(4 < four);
    EXPECT_TRUE(four >= 4);
    EXPECT_FALSE(four >= 5);
    EXPECT_TRUE(4 >= four);
    EXPECT_FALSE(3 >= four);
    EXPECT_TRUE(four <= 4);
    EXPECT_FALSE(four <= 3);
    EXPECT_TRUE(4 <= four);
    EXPECT_FALSE(5 <= four);
    EXPECT_TRUE(four == 4);
    EXPECT_TRUE(4 == four);
    EXPECT_TRUE(four != 5);
    EXPECT_TRUE(5 != four);
}

TEST(ByteSizeTest, SizeBySizeArithmeticAndZeroFactorCoverGuardBranches) {
    const byte_size value(12ULL);
    EXPECT_EQ((value * byte_size(0ULL)).bytes(), 0ULL);
    EXPECT_EQ((value * byte_size(2ULL)).bytes(), 24ULL);
    EXPECT_EQ((value / byte_size(3ULL)).bytes(), 4ULL);
    EXPECT_THROW((void) (value / byte_size(0ULL)), value_exception);
    EXPECT_EQ(byte_size::parse("+10").bytes(), 10ULL);
    EXPECT_EQ(byte_size::parse("0").bytes(), 0ULL);
    EXPECT_THROW(ignore = byte_size::parse("."), value_exception);

    const byte_size equal_a(100ULL);
    const byte_size equal_b(100ULL);
    EXPECT_EQ((equal_a - equal_b).bytes(), 0ULL);
    byte_size compound(100ULL);
    compound -= byte_size(100ULL);
    EXPECT_EQ(compound.bytes(), 0ULL);
    EXPECT_FALSE(equal_a < equal_b);
    EXPECT_FALSE(equal_a.less_than(equal_b));
    EXPECT_FALSE(100 > equal_a);
    EXPECT_TRUE(101 > equal_a);

    const uint64_t zero = 0;
    EXPECT_EQ((byte_size(100ULL) * zero).bytes(), 0ULL);
    const byte_size boundary(numeric_traits<uint64_t>::max() / 2);
    EXPECT_EQ((boundary * 2ULL).bytes(), numeric_traits<uint64_t>::max() - 1);
    EXPECT_EQ(byte_size(decimal_t(0.0L), byte_size::unit::B, true).bytes(), 0ULL);
    EXPECT_EQ(byte_size(decimal_t(-0.0L), byte_size::unit::B, true).bytes(), 0ULL);
}

TEST(ByteSizeTest, ToStringCoversEveryBinaryAndDecimalUnit) {
    const byte_size binary_value(1024ULL * 1024 * 1024 * 1024 * 1024 * 1024);
    EXPECT_EQ(binary_value.to_string(byte_size::unit::B, 0, true), "1152921504606846976 B");
    EXPECT_EQ(binary_value.to_string(byte_size::unit::KB, 0, true), "1125899906842624 KiB");
    EXPECT_EQ(binary_value.to_string(byte_size::unit::MB, 0, true), "1099511627776 MiB");
    EXPECT_EQ(binary_value.to_string(byte_size::unit::GB, 0, true), "1073741824 GiB");
    EXPECT_EQ(binary_value.to_string(byte_size::unit::TB, 0, true), "1048576 TiB");
    EXPECT_EQ(binary_value.to_string(byte_size::unit::PB, 0, true), "1024 PiB");
    EXPECT_EQ(binary_value.to_string(byte_size::unit::EB, 0, true), "1 EiB");

    const byte_size decimal_value(1000000000000000000ULL);
    EXPECT_EQ(decimal_value.to_string(byte_size::unit::KB, 0, false), "1000000000000000 kB");
    EXPECT_EQ(decimal_value.to_string(byte_size::unit::MB, 0, false), "1000000000000 MB");
    EXPECT_EQ(decimal_value.to_string(byte_size::unit::GB, 0, false), "1000000000 GB");
    EXPECT_EQ(decimal_value.to_string(byte_size::unit::TB, 0, false), "1000000 TB");
    EXPECT_EQ(decimal_value.to_string(byte_size::unit::PB, 0, false), "1000 PB");
    EXPECT_EQ(decimal_value.to_string(byte_size::unit::EB, 0, false), "1 EB");
}

TEST(ByteSizeTest, OverflowAndInternalGuardsCoverRemainingPaths) {
    const byte_size maximum(numeric_traits<uint64_t>::max());
    EXPECT_THROW(ignore = maximum * byte_size(2ULL), value_exception);
    EXPECT_EQ(byte_size(1000ULL).to_string(byte_size::unit::AUTO, 1, false), "1.0 kB");
    EXPECT_THROW((void) inner::byte_size_get_multiplier(byte_size::unit::AUTO, true), value_exception);
    EXPECT_EQ(inner::byte_size_unit_to_string(byte_size::unit::AUTO, true), string());
}

TEST(ByteSizeTest, SizeMultiplyBoundaryCoversExactOverflowBoundary) {
    const byte_size boundary(numeric_traits<uint64_t>::max() / 2);
    EXPECT_EQ((boundary * byte_size(2ULL)).bytes(), numeric_traits<uint64_t>::max() - 1);
}
