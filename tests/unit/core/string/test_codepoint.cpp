#include <NeForce/core/string/codepoint.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class CodePointConstructionTest : public ::testing::Test {};
class CodePointValidationTest : public ::testing::Test {};
class CodePointSurrogateTest : public ::testing::Test {};
class CodePointAppendTest : public ::testing::Test {};
class CodePointPropertiesTest : public ::testing::Test {};

TEST_F(CodePointConstructionTest, DefaultConstructor) {
    codepoint cp;
    EXPECT_EQ(cp.value(), 0u);
    EXPECT_EQ(cp.to_char32(), U'\0');
}

TEST_F(CodePointConstructionTest, FromValidUint32) {
    codepoint cp(0x41u);
    EXPECT_EQ(cp.value(), 0x41u);
    EXPECT_EQ(cp.to_char32(), U'A');
}

TEST_F(CodePointConstructionTest, FromValidMaxUint32) {
    codepoint cp(0x10FFFFu);
    EXPECT_EQ(cp.value(), 0x10FFFFu);
    EXPECT_FALSE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, FromInvalidUint32TooLarge) {
    codepoint cp(0x110000u);
    EXPECT_EQ(cp.value(), codepoint::REPLACEMENT_VALUE);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, FromInvalidUint32HighSurrogate) {
    codepoint cp(0xD800u);
    EXPECT_EQ(cp.value(), codepoint::REPLACEMENT_VALUE);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, FromInvalidUint32LowSurrogate) {
    codepoint cp(0xDC00u);
    EXPECT_EQ(cp.value(), codepoint::REPLACEMENT_VALUE);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, FromInvalidUint32MidSurrogate) {
    codepoint cp(0xDDDDu);
    EXPECT_EQ(cp.value(), codepoint::REPLACEMENT_VALUE);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, FromChar32) {
    codepoint cp(U'A');
    EXPECT_EQ(cp.value(), 0x41u);
    EXPECT_EQ(cp.to_char32(), U'A');
}

TEST_F(CodePointConstructionTest, FromChar32Invalid) {
    codepoint cp(static_cast<char32_t>(0x110000u));
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, CopyConstructor) {
    codepoint cp1(0x41u);
    codepoint cp2(cp1);
    EXPECT_EQ(cp2.value(), 0x41u);
}

TEST_F(CodePointConstructionTest, CopyAssignment) {
    codepoint cp1(0x41u);
    codepoint cp2;
    cp2 = cp1;
    EXPECT_EQ(cp2.value(), 0x41u);
}

TEST_F(CodePointConstructionTest, MoveConstructor) {
    codepoint cp1(0x41u);
    codepoint cp2(move(cp1));
    EXPECT_EQ(cp2.value(), 0x41u);
}

TEST_F(CodePointConstructionTest, MoveAssignment) {
    codepoint cp1(0x41u);
    codepoint cp2;
    cp2 = move(cp1);
    EXPECT_EQ(cp2.value(), 0x41u);
}

TEST_F(CodePointConstructionTest, ReplacementStatic) {
    codepoint cp = codepoint::replacement();
    EXPECT_EQ(cp.value(), 0xFFFDu);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointConstructionTest, NullStatic) {
    codepoint cp = codepoint::null();
    EXPECT_EQ(cp.value(), 0u);
}

TEST_F(CodePointValidationTest, IsValidCodepointAscii) {
    EXPECT_TRUE(codepoint::is_valid_codepoint(0x41u));
    EXPECT_TRUE(codepoint::is_valid_codepoint(0x00u));
    EXPECT_TRUE(codepoint::is_valid_codepoint(0x7Fu));
}

TEST_F(CodePointValidationTest, IsValidCodepointBMP) {
    EXPECT_TRUE(codepoint::is_valid_codepoint(0x0100u));
    EXPECT_TRUE(codepoint::is_valid_codepoint(0xFFFFu));
}

TEST_F(CodePointValidationTest, IsValidCodepointSupplementary) {
    EXPECT_TRUE(codepoint::is_valid_codepoint(0x10000u));
    EXPECT_TRUE(codepoint::is_valid_codepoint(0x10FFFFu));
}

TEST_F(CodePointValidationTest, IsValidCodepointHighSurrogate) {
    EXPECT_FALSE(codepoint::is_valid_codepoint(0xD800u));
    EXPECT_FALSE(codepoint::is_valid_codepoint(0xDBFFu));
}

TEST_F(CodePointValidationTest, IsValidCodepointLowSurrogate) {
    EXPECT_FALSE(codepoint::is_valid_codepoint(0xDC00u));
    EXPECT_FALSE(codepoint::is_valid_codepoint(0xDFFFu));
}

TEST_F(CodePointValidationTest, IsValidCodepointTooLarge) {
    EXPECT_FALSE(codepoint::is_valid_codepoint(0x110000u));
    EXPECT_FALSE(codepoint::is_valid_codepoint(0xFFFFFFFFu));
}

TEST_F(CodePointSurrogateTest, IsHighSurrogateTrue) {
    EXPECT_TRUE(codepoint::is_high_surrogate(0xD800));
    EXPECT_TRUE(codepoint::is_high_surrogate(0xDBFF));
    EXPECT_TRUE(codepoint::is_high_surrogate(0xD900));
}

TEST_F(CodePointSurrogateTest, IsHighSurrogateFalse) {
    EXPECT_FALSE(codepoint::is_high_surrogate(0xD7FF));
    EXPECT_FALSE(codepoint::is_high_surrogate(0xDC00));
    EXPECT_FALSE(codepoint::is_high_surrogate(0x0000));
    EXPECT_FALSE(codepoint::is_high_surrogate(0xFFFF));
}

TEST_F(CodePointSurrogateTest, IsLowSurrogateTrue) {
    EXPECT_TRUE(codepoint::is_low_surrogate(0xDC00));
    EXPECT_TRUE(codepoint::is_low_surrogate(0xDFFF));
    EXPECT_TRUE(codepoint::is_low_surrogate(0xDD00));
}

TEST_F(CodePointSurrogateTest, IsLowSurrogateFalse) {
    EXPECT_FALSE(codepoint::is_low_surrogate(0xDBFF));
    EXPECT_FALSE(codepoint::is_low_surrogate(0xE000));
    EXPECT_FALSE(codepoint::is_low_surrogate(0x0000));
    EXPECT_FALSE(codepoint::is_low_surrogate(0xFFFF));
}

TEST_F(CodePointSurrogateTest, CombineSurrogates) {
    codepoint cp = codepoint::combine_surrogates(0xD800, 0xDC00);
    EXPECT_EQ(cp.value(), 0x10000u);
}

TEST_F(CodePointSurrogateTest, CombineSurrogatesMax) {
    codepoint cp = codepoint::combine_surrogates(0xDBFF, 0xDFFF);
    EXPECT_EQ(cp.value(), 0x10FFFFu);
}

TEST_F(CodePointSurrogateTest, CombineSurrogatesMid) {
    codepoint cp = codepoint::combine_surrogates(0xD834, 0xDD1E);
    EXPECT_EQ(cp.value(), 0x1D11Eu);
}


TEST_F(CodePointAppendTest, AppendToStringAscii) {
    codepoint cp(U'A');
    string s;
    cp.append_to(s);
    EXPECT_EQ(s, "A");
}

TEST_F(CodePointAppendTest, AppendToStringTwoByte) {
    codepoint cp(0xA9u);
    string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 2u);
}

TEST_F(CodePointAppendTest, AppendToStringThreeByte) {
    codepoint cp(0x20ACu);
    string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 3u);
}

TEST_F(CodePointAppendTest, AppendToStringFourByte) {
    codepoint cp(0x1F600u);
    string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 4u);
}

TEST_F(CodePointAppendTest, AppendToStringReplacement) {
    codepoint cp(0x110000u);
    string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 3u);
}

TEST_F(CodePointAppendTest, AppendToU16StringBMP) {
    codepoint cp(U'A');
    u16string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0], u'A');
}

TEST_F(CodePointAppendTest, AppendToU16StringSupplementary) {
    codepoint cp(0x10000u);
    u16string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 2u);
    EXPECT_TRUE(codepoint::is_high_surrogate(s[0]));
    EXPECT_TRUE(codepoint::is_low_surrogate(s[1]));
}

TEST_F(CodePointAppendTest, AppendToU16StringReplacement) {
    codepoint cp(0x110000u);
    u16string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0], 0xFFFD);
}

TEST_F(CodePointAppendTest, AppendToU32String) {
    codepoint cp(0x1F600u);
    u32string s;
    cp.append_to(s);
    EXPECT_EQ(s.size(), 1u);
    EXPECT_EQ(s[0], U'\U0001F600');
}

TEST_F(CodePointAppendTest, AppendToWString) {
    codepoint cp(U'A');
    wstring s;
    cp.append_to(s);
    EXPECT_GE(s.size(), 1u);
}

TEST_F(CodePointPropertiesTest, IsReplacementTrue) {
    codepoint cp(codepoint::REPLACEMENT_VALUE);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointPropertiesTest, IsReplacementFalse) {
    codepoint cp(U'A');
    EXPECT_FALSE(cp.is_replacement());
}

TEST_F(CodePointPropertiesTest, IsAsciiTrue) {
    codepoint cp(U'A');
    EXPECT_TRUE(cp.is_ascii());
    codepoint cp2(0x7Fu);
    EXPECT_TRUE(cp2.is_ascii());
    codepoint cp3(0x00u);
    EXPECT_TRUE(cp3.is_ascii());
}

TEST_F(CodePointPropertiesTest, IsAsciiFalse) {
    codepoint cp(0x80u);
    EXPECT_FALSE(cp.is_ascii());
    codepoint cp2(0x20ACu);
    EXPECT_FALSE(cp2.is_ascii());
}

TEST_F(CodePointPropertiesTest, IsBMPTrue) {
    codepoint cp(U'A');
    EXPECT_TRUE(cp.is_bmp());
    codepoint cp2(0xFFFFu);
    EXPECT_TRUE(cp2.is_bmp());
}

TEST_F(CodePointPropertiesTest, IsBMPFalse) {
    codepoint cp(0x10000u);
    EXPECT_FALSE(cp.is_bmp());
}

TEST_F(CodePointPropertiesTest, IsSupplementaryTrue) {
    codepoint cp(0x10000u);
    EXPECT_TRUE(cp.is_supplementary());
    codepoint cp2(0x10FFFFu);
    EXPECT_TRUE(cp2.is_supplementary());
}

TEST_F(CodePointPropertiesTest, IsSupplementaryFalse) {
    codepoint cp(U'A');
    EXPECT_FALSE(cp.is_supplementary());
    codepoint cp2(0xFFFFu);
    EXPECT_FALSE(cp2.is_supplementary());
}

TEST_F(CodePointPropertiesTest, NeedsSurrogatePairTrue) {
    codepoint cp(0x10000u);
    EXPECT_TRUE(cp.needs_surrogate_pair());
}

TEST_F(CodePointPropertiesTest, NeedsSurrogatePairFalse) {
    codepoint cp(U'A');
    EXPECT_FALSE(cp.needs_surrogate_pair());
}

TEST(DisplayWidthTest, KnownCodePoints) {
    EXPECT_EQ(codepoint(static_cast<uint32_t>('A')).display_width(), 1);
    EXPECT_EQ(codepoint(0x0060U).display_width(), 1);
    EXPECT_EQ(codepoint(0x007FU).display_width(), 0);
    EXPECT_EQ(codepoint(0x001FU).display_width(), 0);
    EXPECT_EQ(codepoint(0x0020U).display_width(), 1);
    EXPECT_EQ(codepoint(0x00A0U).display_width(), 1);
    EXPECT_EQ(codepoint(0x0301U).display_width(), 0);
    EXPECT_EQ(codepoint(0x200CU).display_width(), 0);
    EXPECT_EQ(codepoint(0x200DU).display_width(), 0);
    EXPECT_EQ(codepoint(0x200EU).display_width(), 0);
    EXPECT_EQ(codepoint(0x200FU).display_width(), 0);
    EXPECT_EQ(codepoint(0x2010U).display_width(), 1);
    EXPECT_EQ(codepoint(0x4E2DU).display_width(), 2);
    EXPECT_EQ(codepoint(0x1F600U).display_width(), 2);
    EXPECT_EQ(codepoint(0x1F004U).display_width(), 2);
    EXPECT_EQ(codepoint(0xE000U).display_width(), 1);
    EXPECT_EQ(codepoint(0x10FFFFU).display_width(), 1);
    EXPECT_EQ(codepoint(0xFE0FU).display_width(), 0);
}

TEST(DisplayWidthTest, WideRangeEdges) {
    EXPECT_EQ(codepoint(0x10FFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x1100U).display_width(), 2);
    EXPECT_EQ(codepoint(0x115FU).display_width(), 2);
    EXPECT_EQ(codepoint(0x1160U).display_width(), 1);

    EXPECT_EQ(codepoint(0x2E7FU).display_width(), 1);
    EXPECT_EQ(codepoint(0x2E80U).display_width(), 2);
    EXPECT_EQ(codepoint(0x33BFU).display_width(), 2);
    EXPECT_EQ(codepoint(0x33C0U).display_width(), 2);

    EXPECT_EQ(codepoint(0x4DFFU).display_width(), 2);
    EXPECT_EQ(codepoint(0x4E00U).display_width(), 2);
    EXPECT_EQ(codepoint(0xA4CFU).display_width(), 1);
    EXPECT_EQ(codepoint(0xA4D0U).display_width(), 1);

    EXPECT_EQ(codepoint(0xABFFU).display_width(), 1);
    EXPECT_EQ(codepoint(0xAC00U).display_width(), 2);
    EXPECT_EQ(codepoint(0xD7AFU).display_width(), 1);
    EXPECT_EQ(codepoint(0xD7B0U).display_width(), 1);

    EXPECT_EQ(codepoint(0xFF00U).display_width(), 1);
    EXPECT_EQ(codepoint(0xFF01U).display_width(), 2);
    EXPECT_EQ(codepoint(0xFF60U).display_width(), 2);
    EXPECT_EQ(codepoint(0xFF61U).display_width(), 1);

    EXPECT_EQ(codepoint(0x1F003U).display_width(), 1);
    EXPECT_EQ(codepoint(0x1F9FFU).display_width(), 2);
    EXPECT_EQ(codepoint(0x1FA00U).display_width(), 1);

    EXPECT_EQ(codepoint(0x1FFFEU).display_width(), 1);
    EXPECT_EQ(codepoint(0x1FFFFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x20000U).display_width(), 2);
    EXPECT_EQ(codepoint(0x2FFFDU).display_width(), 2);
    EXPECT_EQ(codepoint(0x2FFFEU).display_width(), 1);
    EXPECT_EQ(codepoint(0x2FFFFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x30000U).display_width(), 2);
    EXPECT_EQ(codepoint(0x3FFFDU).display_width(), 2);
    EXPECT_EQ(codepoint(0x3FFFEU).display_width(), 1);
}

TEST(DisplayWidthTest, ZeroRangeEdges) {
    EXPECT_EQ(codepoint(0x0080U).display_width(), 0);
    EXPECT_EQ(codepoint(0x009FU).display_width(), 0);
    EXPECT_EQ(codepoint(0x00A1U).display_width(), 1);
    EXPECT_EQ(codepoint(0x02FFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x0370U).display_width(), 1);
    EXPECT_EQ(codepoint(0x1AAFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x1AB0U).display_width(), 0);
    EXPECT_EQ(codepoint(0x1AFFU).display_width(), 0);
    EXPECT_EQ(codepoint(0x1B00U).display_width(), 1);
    EXPECT_EQ(codepoint(0x1DBFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x1DC0U).display_width(), 0);
    EXPECT_EQ(codepoint(0x1DFFU).display_width(), 0);
    EXPECT_EQ(codepoint(0x1E00U).display_width(), 1);
    EXPECT_EQ(codepoint(0x20CFU).display_width(), 1);
    EXPECT_EQ(codepoint(0x20D0U).display_width(), 0);
    EXPECT_EQ(codepoint(0x20FFU).display_width(), 0);
    EXPECT_EQ(codepoint(0x2100U).display_width(), 1);
    EXPECT_EQ(codepoint(0xFDFFU).display_width(), 1);
    EXPECT_EQ(codepoint(0xFE10U).display_width(), 2);
    EXPECT_EQ(codepoint(0xFE30U).display_width(), 2);
    EXPECT_EQ(codepoint(0xFE70U).display_width(), 1);
}

TEST(CodepointBulkApiTest, SingleCodePointApiUnchanged) {
    const string input = "a\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80";
    size_t i = 0;
    const size_t len = input.size();
    u32string collected;
    while (i < len) {
        collected.push_back(codepoint::decode_utf8(reinterpret_cast<const byte_t*>(input.data()), i, len).to_char32());
    }
    ASSERT_EQ(collected.size(), 4U);
    EXPECT_EQ(collected[0], U'a');
    EXPECT_EQ(collected[1], 0x00E9U);
    EXPECT_EQ(collected[2], 0x4E2DU);
    EXPECT_EQ(collected[3], 0x1F600U);
}

TEST(CodepointBulkApiTest, SingleCodePointEncodeUnchanged) {
    string result;
    codepoint(0x4E2DU).append_to(result);
    codepoint(0x1F600U).append_to(result);
    EXPECT_EQ(result, "\xE4\xB8\xAD\xF0\x9F\x98\x80");

    u16string utf16;
    codepoint(0x1F600U).append_to(utf16);
    ASSERT_EQ(utf16.size(), 2U);
    EXPECT_EQ(utf16[0], 0xD83DU);
    EXPECT_EQ(utf16[1], 0xDE00U);
}

class CodePointUTF8Test : public ::testing::Test {};
class CodePointUTF16Test : public ::testing::Test {};
class CodePointUTF32Test : public ::testing::Test {};
class CodePointComparisonTest : public ::testing::Test {};

TEST_F(CodePointUTF8Test, DecodeAscii) {
    const byte_t data[] = {0x41, 0x42, 0x43};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 3);
    EXPECT_EQ(cp.value(), 0x41u);
    EXPECT_EQ(i, 1u);
}

TEST_F(CodePointUTF8Test, DecodeTwoByte) {
    const byte_t data[] = {0xC2, 0xA9};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 2);
    EXPECT_EQ(cp.value(), 0xA9u);
    EXPECT_EQ(i, 2u);
}

TEST_F(CodePointUTF8Test, DecodeThreeByte) {
    const byte_t data[] = {0xE2, 0x82, 0xAC};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 3);
    EXPECT_EQ(cp.value(), 0x20ACu);
    EXPECT_EQ(i, 3u);
}

TEST_F(CodePointUTF8Test, DecodeFourByte) {
    const byte_t data[] = {0xF0, 0x9F, 0x98, 0x80};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 4);
    EXPECT_EQ(cp.value(), 0x1F600u);
    EXPECT_EQ(i, 4u);
}

TEST_F(CodePointUTF8Test, DecodeTruncatedTwoByte) {
    const byte_t data[] = {0xC2};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 1);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeTruncatedThreeByte) {
    const byte_t data[] = {0xE2, 0x82};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 2);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeTruncatedFourByte) {
    const byte_t data[] = {0xF0, 0x9F, 0x98};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 3);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeInvalidContinuation) {
    const byte_t data[] = {0xC2, 0x30};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 2);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeOverlong) {
    const byte_t data[] = {0xC0, 0xAF};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 2);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeSurrogate) {
    const byte_t data[] = {0xED, 0xA0, 0x80};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 3);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeTooLarge) {
    const byte_t data[] = {0xF4, 0x90, 0x80, 0x80};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf8(data, i, 4);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF8Test, DecodeMultipleChars) {
    const byte_t data[] = {0x41, 0xC2, 0xA9, 0xE2, 0x82, 0xAC};
    size_t i = 0;
    codepoint cp1 = codepoint::decode_utf8(data, i, 6);
    EXPECT_EQ(cp1.value(), 0x41u);
    codepoint cp2 = codepoint::decode_utf8(data, i, 6);
    EXPECT_EQ(cp2.value(), 0xA9u);
    codepoint cp3 = codepoint::decode_utf8(data, i, 6);
    EXPECT_EQ(cp3.value(), 0x20ACu);
}

TEST_F(CodePointUTF8Test, UTF8LengthAscii) {
    codepoint cp(U'A');
    EXPECT_EQ(cp.utf8_length(), 1u);
}

TEST_F(CodePointUTF8Test, UTF8LengthTwoByte) {
    codepoint cp(0xA9u);
    EXPECT_EQ(cp.utf8_length(), 2u);
}

TEST_F(CodePointUTF8Test, UTF8LengthThreeByte) {
    codepoint cp(0x20ACu);
    EXPECT_EQ(cp.utf8_length(), 3u);
}

TEST_F(CodePointUTF8Test, UTF8LengthFourByte) {
    codepoint cp(0x1F600u);
    EXPECT_EQ(cp.utf8_length(), 4u);
}

TEST_F(CodePointUTF8Test, UTF8LengthReplacement) {
    codepoint cp = codepoint::replacement();
    EXPECT_EQ(cp.utf8_length(), 3u);
}

TEST_F(CodePointUTF16Test, DecodeSingleUnit) {
    const char16_t data[] = {u'A', u'B', u'C'};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf16(data, i, 3, false);
    EXPECT_EQ(cp.value(), 0x41u);
    EXPECT_EQ(i, 1u);
}

TEST_F(CodePointUTF16Test, DecodeSurrogatePair) {
    const char16_t data[] = {0xD800, 0xDC00};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf16(data, i, 2, false);
    EXPECT_EQ(cp.value(), 0x10000u);
    EXPECT_EQ(i, 2u);
}

TEST_F(CodePointUTF16Test, DecodeHighSurrogateAlone) {
    const char16_t data[] = {0xD800, u'A'};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf16(data, i, 2, false);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF16Test, DecodeLowSurrogateAlone) {
    const char16_t data[] = {0xDC00};
    size_t i = 0;
    codepoint cp = codepoint::decode_utf16(data, i, 1, false);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF16Test, DecodeHighSurrogateAtEnd) {
    const char16_t data[] = {u'A', 0xD800};
    size_t i = 1;
    codepoint cp = codepoint::decode_utf16(data, i, 2, false);
    EXPECT_TRUE(cp.is_replacement());
}

TEST_F(CodePointUTF16Test, UTF16LengthBMP) {
    codepoint cp(U'A');
    EXPECT_EQ(cp.utf16_length(), 1u);
}

TEST_F(CodePointUTF16Test, UTF16LengthSupplementary) {
    codepoint cp(0x10000u);
    EXPECT_EQ(cp.utf16_length(), 2u);
}

TEST_F(CodePointUTF16Test, UTF16LengthReplacement) {
    codepoint cp = codepoint::replacement();
    EXPECT_EQ(cp.utf16_length(), 1u);
}

TEST_F(CodePointUTF32Test, FromUTF32) {
    codepoint cp = codepoint::from_utf32(U'A');
    EXPECT_EQ(cp.value(), 0x41u);
    EXPECT_EQ(cp.to_char32(), U'A');
}

TEST_F(CodePointUTF32Test, FromUTF32Supplementary) {
    codepoint cp = codepoint::from_utf32(U'\U0001F600');
    EXPECT_EQ(cp.value(), 0x1F600u);
}

TEST_F(CodePointUTF32Test, ToChar32) {
    codepoint cp(0x20ACu);
    EXPECT_EQ(cp.to_char32(), U'\u20AC');
}


TEST_F(CodePointComparisonTest, EqualOperator) {
    codepoint cp1(U'A');
    codepoint cp2(U'A');
    codepoint cp3(U'B');
    EXPECT_TRUE(cp1 == cp2);
    EXPECT_FALSE(cp1 == cp3);
}

TEST_F(CodePointComparisonTest, NotEqualOperator) {
    codepoint cp1(U'A');
    codepoint cp2(U'B');
    EXPECT_TRUE(cp1 != cp2);
    EXPECT_FALSE(cp1 != codepoint(U'A'));
}

TEST_F(CodePointComparisonTest, LessOperator) {
    codepoint cp1(U'A');
    codepoint cp2(U'B');
    codepoint cp3(U'A');
    EXPECT_TRUE(cp1 < cp2);
    EXPECT_FALSE(cp1 < cp3);
    EXPECT_FALSE(cp2 < cp1);
}

TEST_F(CodePointComparisonTest, LessEqualOperator) {
    codepoint cp1(U'A');
    codepoint cp2(U'B');
    codepoint cp3(U'A');
    EXPECT_TRUE(cp1 <= cp2);
    EXPECT_TRUE(cp1 <= cp3);
    EXPECT_FALSE(cp2 <= cp1);
}

TEST_F(CodePointComparisonTest, GreaterOperator) {
    codepoint cp1(U'B');
    codepoint cp2(U'A');
    codepoint cp3(U'B');
    EXPECT_TRUE(cp1 > cp2);
    EXPECT_FALSE(cp1 > cp3);
    EXPECT_FALSE(cp2 > cp1);
}

TEST_F(CodePointComparisonTest, GreaterEqualOperator) {
    codepoint cp1(U'B');
    codepoint cp2(U'A');
    codepoint cp3(U'B');
    EXPECT_TRUE(cp1 >= cp2);
    EXPECT_TRUE(cp1 >= cp3);
    EXPECT_FALSE(cp2 >= cp1);
}

TEST_F(CodePointComparisonTest, EqualUint32) {
    codepoint cp(U'A');
    EXPECT_TRUE(cp == 0x41u);
    EXPECT_FALSE(cp == 0x42u);
}

TEST_F(CodePointComparisonTest, NotEqualUint32) {
    codepoint cp(U'A');
    EXPECT_TRUE(cp != 0x42u);
    EXPECT_FALSE(cp != 0x41u);
}

TEST(CodepointBulkExtra, BulkTranscodeAcrossTargetEncodings) {
    const byte_t data[] = {0x41, 0xC3, 0xA9, 0xE4, 0xB8, 0xAD, 0xF0, 0x9F, 0x98, 0x80};
    const string expected = "A\xC3\xA9\xE4\xB8\xAD\xF0\x9F\x98\x80";
    string utf8;
    codepoint::decode_utf8(data, sizeof(data), utf8);
    EXPECT_EQ(utf8, expected);

    u16string utf16;
    codepoint::decode_utf8(data, sizeof(data), utf16);
    ASSERT_EQ(utf16.size(), 5u);
    EXPECT_EQ(utf16[0], static_cast<char16_t>(0x41));
    EXPECT_EQ(utf16[1], static_cast<char16_t>(0x00E9));
    EXPECT_EQ(utf16[2], static_cast<char16_t>(0x4E2D));
    EXPECT_EQ(utf16[3], static_cast<char16_t>(0xD83D));
    EXPECT_EQ(utf16[4], static_cast<char16_t>(0xDE00));

    u32string utf32;
    codepoint::decode_utf8(data, sizeof(data), utf32);
    ASSERT_EQ(utf32.size(), 4u);
    EXPECT_EQ(utf32[0], static_cast<char32_t>(0x41));
    EXPECT_EQ(utf32[1], static_cast<char32_t>(0x00E9));
    EXPECT_EQ(utf32[2], static_cast<char32_t>(0x4E2D));
    EXPECT_EQ(utf32[3], static_cast<char32_t>(0x1F600));

    wstring wide;
    codepoint::decode_utf8(data, sizeof(data), wide);
    string wide_roundtrip;
    codepoint::decode_wchar(wide.data(), wide.size(), false, wide_roundtrip);
    EXPECT_EQ(wide_roundtrip, expected);

    const char32_t cps[] = {0x41, 0x00E9, 0x4E2D, 0x1F600};
    string encoded8;
    codepoint::encode_utf32(cps, 4, encoded8);
    EXPECT_EQ(encoded8, expected);
    u16string encoded16;
    codepoint::encode_utf32(cps, 4, encoded16);
    EXPECT_EQ(encoded16, utf16);
    u32string encoded32;
    codepoint::encode_utf32(cps, 4, encoded32);
    EXPECT_EQ(encoded32, utf32);

    string decoded_from16;
    codepoint::decode_utf16(utf16.data(), utf16.size(), false, decoded_from16);
    EXPECT_EQ(decoded_from16, expected);
    u32string decoded16_to32;
    codepoint::decode_utf16(utf16.data(), utf16.size(), false, decoded16_to32);
    EXPECT_EQ(decoded16_to32, utf32);
    wstring decoded16_to_w;
    codepoint::decode_utf16(utf16.data(), utf16.size(), false, decoded16_to_w);
    EXPECT_EQ(decoded16_to_w, wide);
    string empty_result = "sentinel";
    codepoint::decode_utf8(data, 0, empty_result);
    EXPECT_EQ(empty_result, "sentinel");
    u32string empty16;
    codepoint::decode_utf16(utf16.data(), 0, false, empty16);
    EXPECT_TRUE(empty16.empty());

#ifdef NEFORCE_STANDARD_20
    u8string encoded_u8;
    codepoint::decode_utf8(data, sizeof(data), encoded_u8);
    EXPECT_EQ(encoded_u8.size(), 10u);
    u8string from_utf16_u8;
    codepoint::decode_utf16(utf16.data(), utf16.size(), false, from_utf16_u8);
    EXPECT_EQ(from_utf16_u8.size(), 10u);
    u8string from_wchar_u8;
    codepoint::decode_wchar(wide.data(), wide.size(), false, from_wchar_u8);
    EXPECT_EQ(from_wchar_u8.size(), 10u);
    u8string encoded_utf32_u8;
    codepoint::encode_utf32(cps, 4, encoded_utf32_u8);
    EXPECT_EQ(encoded_utf32_u8.size(), 10u);
#endif
}
