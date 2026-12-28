#include <NeForce/core/utility/hexadecimal.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(HexadecimalTest, XdigitValueDigits) {
    EXPECT_EQ(hexadecimal::xdigit_value('0'), 0);
    EXPECT_EQ(hexadecimal::xdigit_value('9'), 9);
    EXPECT_EQ(hexadecimal::xdigit_value('a'), 10);
    EXPECT_EQ(hexadecimal::xdigit_value('f'), 15);
    EXPECT_EQ(hexadecimal::xdigit_value('A'), 10);
    EXPECT_EQ(hexadecimal::xdigit_value('F'), 15);
}

TEST(HexadecimalTest, XdigitValueInvalid) {
    EXPECT_EQ(hexadecimal::xdigit_value('g'), hexadecimal::invalid_xdigit);
    EXPECT_EQ(hexadecimal::xdigit_value(' '), hexadecimal::invalid_xdigit);
    EXPECT_EQ(hexadecimal::xdigit_value('\0'), hexadecimal::invalid_xdigit);
}

TEST(HexadecimalTest, XdigitValuePairValid) {
    auto [ok, val] = hexadecimal::xdigit_value('a', '1');
    EXPECT_TRUE(ok);
    EXPECT_EQ(val, 0xA1);
}

TEST(HexadecimalTest, XdigitValuePairInvalidHigh) {
    auto [ok, val] = hexadecimal::xdigit_value('x', '2');
    EXPECT_FALSE(ok);
    EXPECT_EQ(val, hexadecimal::invalid_xdigit);
}

TEST(HexadecimalTest, XdigitValuePairInvalidLow) {
    auto [ok, val] = hexadecimal::xdigit_value('F', 'G');
    EXPECT_FALSE(ok);
    EXPECT_EQ(val, hexadecimal::invalid_xdigit);
}

TEST(HexadecimalTest, DefaultConstruct) {
    hexadecimal h;
    EXPECT_FALSE(h);
    EXPECT_EQ(h.value(), 0);
}

TEST(HexadecimalTest, ConstructFromIntTypes) {
    hexadecimal h16(int16_t(0x7FFF));
    EXPECT_EQ(h16.value(), 0x7FFF);
    hexadecimal h32(int32_t(0x12345678));
    EXPECT_EQ(h32.value(), 0x12345678);
    hexadecimal hu16(uint16_t(0xABCDu));
    EXPECT_EQ(hu16.value(), 0xABCD);
    hexadecimal hu32(uint32_t(0xDEADBEEFu));
    EXPECT_EQ(hu32.value(), 0xDEADBEEF);
    hexadecimal hu64(uint64_t(0x123456789ABCDEF0ULL));
    EXPECT_EQ(hu64.value(), 0x123456789ABCDEF0ULL);
}

TEST(HexadecimalTest, ConstructFromInt64) {
    hexadecimal h(uint64_t(-1));
    EXPECT_EQ(h.value(), -1);
    hexadecimal h2(int64_t(0xABCDEF123456LL));
    EXPECT_EQ(h2.value(), 0xABCDEF123456);
}

TEST(HexadecimalTest, ConstructFromStringView) {
    hexadecimal h(string_view("1a"));
    EXPECT_EQ(h.value(), 0x1a);
    hexadecimal h2(string_view("0XFF"));
    EXPECT_EQ(h2.value(), 0xFF);
    hexadecimal h3(string_view("-10"));
    EXPECT_EQ(h3.value(), -0x10);
}

TEST(HexadecimalTest, ConstructFromCString) {
    hexadecimal h("dead");
    EXPECT_EQ(h.value(), 0xdead);
    hexadecimal h2("0xBEEF");
    EXPECT_EQ(h2.value(), 0xBEEF);
}

TEST(HexadecimalTest, ConstructFromStdString) {
    string s("ABCDEF");
    hexadecimal h(s);
    EXPECT_EQ(h.value(), 0xABCDEF);
}

TEST(HexadecimalTest, ParseEmpty) {
    hexadecimal h(string_view(""));
    EXPECT_EQ(h.value(), 0);
}

TEST(HexadecimalTest, ParseOnlySpaces) {
    hexadecimal h(string_view("   "));
    EXPECT_EQ(h.value(), 0);
}

TEST(HexadecimalTest, ParseWithSpaces) {
    hexadecimal h(string_view("  AB  "));
    EXPECT_EQ(h.value(), 0xAB);
}

TEST(HexadecimalTest, ParseOverflowPositive) {
    EXPECT_THROW(hexadecimal(string_view("FFFFFFFFFFFFFFFF")), value_exception);
    string big = "10000000000000000";
    EXPECT_THROW(hexadecimal(big.view()), value_exception);
}

TEST(HexadecimalTest, ParseOverflowNegative) {
    hexadecimal h(string_view("-8000000000000000"));
    EXPECT_EQ(h.value(), (numeric_traits<int64_t>::min)());
    EXPECT_THROW(hexadecimal(string_view("-8000000000000001")), value_exception);
}

TEST(HexadecimalTest, ParseInvalidCharacter) { EXPECT_THROW(hexadecimal(string_view("ZZ")), value_exception); }

TEST(HexadecimalTest, ParseWithSign) {
    hexadecimal h("+1A");
    EXPECT_EQ(h.value(), 0x1A);
    hexadecimal h2("-1A");
    EXPECT_EQ(h2.value(), -0x1A);
}

TEST(HexadecimalTest, CopyConstruct) {
    hexadecimal h(0x123);
    hexadecimal h2(h);
    EXPECT_EQ(h2.value(), 0x123);
}

TEST(HexadecimalTest, CopyAssign) {
    hexadecimal h(0x123);
    hexadecimal h2;
    h2 = h;
    EXPECT_EQ(h2.value(), 0x123);
}

TEST(HexadecimalTest, MoveConstruct) {
    hexadecimal h(0xabc);
    hexadecimal h2(move(h));
    EXPECT_EQ(h2.value(), 0xabc);
}

TEST(HexadecimalTest, MoveAssign) {
    hexadecimal h(0xabc);
    hexadecimal h2;
    h2 = move(h);
    EXPECT_EQ(h2.value(), 0xabc);
}

TEST(HexadecimalTest, AssignFromInt64) {
    hexadecimal h;
    h = int64_t(0x1234);
    EXPECT_EQ(h.value(), 0x1234);
}

TEST(HexadecimalTest, BoolConversion) {
    EXPECT_FALSE(hexadecimal());
    EXPECT_TRUE(hexadecimal(1));
    EXPECT_TRUE(hexadecimal(-1));
}

TEST(HexadecimalTest, GetBit) {
    hexadecimal h(0x5);
    EXPECT_TRUE(h.get_bit(0));
    EXPECT_FALSE(h.get_bit(1));
    EXPECT_TRUE(h.get_bit(2));
    EXPECT_FALSE(h.get_bit(63));
}

TEST(HexadecimalTest, GetBitOutOfRange) {
    hexadecimal h;
    EXPECT_THROW((void) h.get_bit(64), value_exception);
    EXPECT_THROW((void) h.get_bit(65), value_exception);
}

TEST(HexadecimalTest, SetBit) {
    hexadecimal h(0);
    h.set_bit(3);
    EXPECT_EQ(h.value(), 8);
    h.set_bit(3, false);
    EXPECT_EQ(h.value(), 0);
}

TEST(HexadecimalTest, SetBitOutOfRange) {
    hexadecimal h;
    EXPECT_THROW(h.set_bit(64), value_exception);
}

TEST(HexadecimalTest, FlipBit) {
    hexadecimal h(0xF);
    h.flip_bit(1);
    EXPECT_EQ(h.value(), 0x0D);
    h.flip_bit(1);
    EXPECT_EQ(h.value(), 0x0F);
    h.flip_bit(63);
    EXPECT_EQ(h.value(), 0x800000000000000FULL);
}

TEST(HexadecimalTest, FlipBitOutOfRange) {
    hexadecimal h;
    EXPECT_THROW(h.flip_bit(128), value_exception);
}

TEST(HexadecimalTest, ToStringPositive) {
    hexadecimal h(0xABCDEF);
    EXPECT_EQ(h.to_string(), "0xabcdef");
}

TEST(HexadecimalTest, ToStringZero) {
    hexadecimal h(0);
    EXPECT_EQ(h.to_string(), "0x0");
}

TEST(HexadecimalTest, ToStringNegative) {
    hexadecimal h(-0x10);
    EXPECT_EQ(h.to_string(), "-0x10");
}

TEST(HexadecimalTest, StaticParse) {
    auto h = hexadecimal::parse("1A2B");
    EXPECT_EQ(h.value(), 0x1A2B);
}

TEST(HexadecimalTest, LiteralsString) {
    auto h = "1a2b3c"_hex;
    EXPECT_EQ(h.value(), 0x1a2b3c);
}

TEST(HexadecimalTest, LiteralsInteger) {
    auto h = 0xABCD_hex;
    EXPECT_EQ(h.value(), 0xABCD);
}

TEST(HexadecimalTest, PackageValueAccess) {
    hexadecimal h(42);
    EXPECT_EQ(h.value(), 42);
}

TEST(HexadecimalBytesTest, HexCharLowerAndUpper) {
    EXPECT_EQ(hex_char(0), '0');
    EXPECT_EQ(hex_char(9), '9');
    EXPECT_EQ(hex_char(10), 'a');
    EXPECT_EQ(hex_char(15), 'f');
    EXPECT_EQ(hex_char(10, hex_case::upper), 'A');
    EXPECT_EQ(hex_char(15, hex_case::upper), 'F');
    EXPECT_EQ(hex_char(0x1A), 'a');
}

TEST(HexadecimalBytesTest, EncodeBytesLower) {
    byte_vector data;
    data.push_back(0x00);
    data.push_back(0x0F);
    data.push_back(0xA5);
    data.push_back(0xFF);
    EXPECT_EQ(to_hex(data), "000fa5ff");
    EXPECT_EQ(to_hex(data, hex_case::upper), "000FA5FF");
}

TEST(HexadecimalBytesTest, EncodeEmpty) {
    byte_vector data;
    EXPECT_EQ(to_hex(data), "");
    EXPECT_EQ(to_hex(data, hex_case::upper), "");
}

TEST(HexadecimalBytesTest, EncodeRawBuffer) {
    const byte_t data[] = {0xDE, 0xAD, 0xBE, 0xEF};
    EXPECT_EQ(to_hex(data, 4), "deadbeef");
    EXPECT_EQ(to_hex(data, 4, hex_case::upper), "DEADBEEF");
}

TEST(HexadecimalBytesTest, AppendBytes) {
    byte_vector data;
    data.push_back(0x12);
    data.push_back(0x34);
    string result = "0x";
    append_hex(result, data);
    EXPECT_EQ(result, "0x1234");
    append_hex(result, data, hex_case::upper);
    EXPECT_EQ(result, "0x12341234");
}

TEST(HexadecimalBytesTest, DecodeLowerAndUpper) {
    auto lower = from_hex("00ffa5");
    ASSERT_TRUE(lower);
    EXPECT_EQ(lower->size(), 3U);
    EXPECT_EQ((*lower)[0], 0x00);
    EXPECT_EQ((*lower)[1], 0xFF);
    EXPECT_EQ((*lower)[2], 0xA5);

    auto upper = from_hex("DEADBEEF");
    ASSERT_TRUE(upper);
    EXPECT_EQ(upper->size(), 4U);
    EXPECT_EQ((*upper)[0], 0xDE);
    EXPECT_EQ((*upper)[3], 0xEF);
}

TEST(HexadecimalBytesTest, DecodeEmpty) {
    auto decoded = from_hex("");
    ASSERT_TRUE(decoded);
    EXPECT_TRUE(decoded->empty());
}

TEST(HexadecimalBytesTest, DecodeOddLengthFails) {
    EXPECT_FALSE(from_hex("abc"));
    byte_vector out;
    out.push_back(0x55);
    EXPECT_FALSE(from_hex("abc", out));
    EXPECT_EQ(out.size(), 1U);
    EXPECT_EQ(out[0], 0x55);
}

TEST(HexadecimalBytesTest, DecodeInvalidCharacterFails) {
    EXPECT_FALSE(from_hex("0g"));
    EXPECT_FALSE(from_hex(" 0"));
}

TEST(HexadecimalBytesTest, DecodeIntoVector) {
    byte_vector out;
    ASSERT_TRUE(from_hex("0102", out));
    EXPECT_EQ(out.size(), 2U);
    EXPECT_EQ(out[0], 0x01);
    EXPECT_EQ(out[1], 0x02);
}

TEST(HexadecimalTest, ParseSingleDigitSignsAndPrefixCoverBoundaryBranches) {
    EXPECT_EQ(hexadecimal("0").value(), 0);
    EXPECT_EQ(hexadecimal("+0").value(), 0);
    EXPECT_EQ(hexadecimal("-0").value(), 0);
    EXPECT_EQ(hexadecimal("0xF").value(), 0xF);
    EXPECT_EQ(hexadecimal("-0x10").value(), -0x10);
    EXPECT_EQ(hexadecimal("7FFFFFFFFFFFFFFF").value(), numeric_traits<int64_t>::max());
    hexadecimal bits(0);
    EXPECT_THROW(bits.flip_bit(64), value_exception);
    EXPECT_EQ(hexadecimal("+").value(), 0);
    EXPECT_EQ(hexadecimal("-").value(), 0);
}

TEST(HexadecimalBytesTest, ViewAndRawAppendOverloadsCoverRemainingPaths) {
    const byte_t raw[] = {0xAB, 0xCD};
    const const_byte_view view(raw, 2);
    EXPECT_EQ(to_hex(view), "abcd");
    string output;
    append_hex(output, raw, 2);
    EXPECT_EQ(output, "abcd");
}

TEST(HexadecimalTest, OverflowErrorUsesRangeMessage) {
    try {
        (void) hexadecimal("FFFFFFFFFFFFFFFF");
        FAIL();
    } catch (const value_exception& error) {
        EXPECT_NE(string(error.what()).find("out of range"), string::npos);
    }
}
