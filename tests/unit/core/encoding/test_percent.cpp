#include <NeForce/core/encoding/percent.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(PercentTest, EncodeUnreservedUnchanged) {
    const char text[] = "AZaz09-_.~";
    EXPECT_EQ(percent::encode(const_byte_view{reinterpret_cast<const byte_t*>(text), sizeof(text) - 1}),
              string("AZaz09-_.~"));
}

TEST(PercentTest, EncodeReserved) {
    const char text[] = "a b";
    EXPECT_EQ(percent::encode(const_byte_view{reinterpret_cast<const byte_t*>(text), 3}), string("a%20b"));

    const char path[] = "/a/b";
    EXPECT_EQ(percent::encode(const_byte_view{reinterpret_cast<const byte_t*>(path), 4}), string("%2Fa%2Fb"));
    EXPECT_EQ(percent::encode(const_byte_view{reinterpret_cast<const byte_t*>(path), 4}, false), string("/a/b"));
}

TEST(PercentTest, EncodeUsesUppercaseHex) {
    const byte_t data[] = {0x00, 0x1F, 0x7F, 0x80, 0xFF};
    EXPECT_EQ(percent::encode(const_byte_view{data, sizeof(data)}), string("%00%1F%7F%80%FF"));
}

TEST(PercentTest, Decode) {
    const byte_vector expected{'a', ' ', 'b'};
    EXPECT_EQ(percent::decode(string_view{"a%20b"}), expected);

    const byte_vector slashes{'/', '/'};
    EXPECT_EQ(percent::decode(string_view{"%2f%2F"}), slashes);
}

TEST(PercentTest, DecodeInvalid) {
    EXPECT_THROW(percent::decode(string_view{"%"}), value_exception);
    EXPECT_THROW(percent::decode(string_view{"%2"}), value_exception);
    EXPECT_THROW(percent::decode(string_view{"%GG"}), value_exception);
    EXPECT_THROW(percent::decode(string_view{"%2G"}), value_exception);
    EXPECT_FALSE(static_cast<bool>(percent::try_decode(string_view{"%GG"})));
    EXPECT_TRUE(static_cast<bool>(percent::try_decode(string_view{"%41"})));
}

TEST(PercentTest, DecodeTolerant) {
    EXPECT_EQ(percent::decode_tolerant(string_view{"a+b%20c%ZZ%d"}), string("a b c%ZZ%d"));
    EXPECT_EQ(percent::decode_tolerant(string_view{"%2F"}), string("/"));
}

TEST(PercentTest, EncodeForm) {
    const char text[] = "a b+c";
    EXPECT_EQ(percent::encode_form(const_byte_view{reinterpret_cast<const byte_t*>(text), 5}), string("a+b%2Bc"));
}

TEST(PercentTest, RoundTripAllBytes) {
    byte_vector input;
    for (size_t i = 0; i < 256; ++i) {
        input.push_back(static_cast<byte_t>(i));
    }
    const string encoded = percent::encode(input.view());
    EXPECT_EQ(percent::decode(encoded.view()), input);
}

TEST(PercentTest, StrictPreservesLiteralPlusAndEscapesDecodeOnlyOnce) {
    const byte_vector expected{'+', '+', '%', '4', '1', 0};
    const auto decoded = percent::try_decode("+%2B%2541%00");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, expected);
    const char form_expected[] = {' ', '+', '%', '4', '1', '\0'};
    EXPECT_EQ(percent::decode_tolerant("+%2B%2541%00"), string(form_expected, sizeof(form_expected)));
}

TEST(PercentTest, MalformedEscapeDoesNotDiscardAdjacentValidEscape) {
    EXPECT_FALSE(percent::try_decode("pre%2G%41%"));
    EXPECT_EQ(percent::decode_tolerant("pre%2G%41%"), "pre%2GA%");
    EXPECT_EQ(percent::decode_tolerant("%%2B+"), "%+ ");
}

TEST(PercentTest, ConvenienceWrappersAndEmptyInputs) {
    EXPECT_EQ(percent_encode(const_byte_view()), "");
    EXPECT_EQ(percent_encode_form(const_byte_view()), "");
    EXPECT_TRUE(percent_decode("").empty());
    EXPECT_EQ(percent_encode(const_byte_view{reinterpret_cast<const byte_t*>("a/b"), 3}), "a%2Fb");
    EXPECT_EQ(percent_encode(const_byte_view{reinterpret_cast<const byte_t*>("a/b"), 3}, false), "a/b");
    EXPECT_EQ(percent_encode_form(const_byte_view{reinterpret_cast<const byte_t*>("a b"), 3}), "a+b");
    EXPECT_EQ(percent_decode("a%20b"), (byte_vector{'a', ' ', 'b'}));
    EXPECT_TRUE(percent::decode_tolerant("").empty());
    EXPECT_EQ(percent::decode_tolerant("%"), "%");
    EXPECT_EQ(percent::decode_tolerant("%2"), "%2");
    EXPECT_EQ(percent::decode_tolerant("abc+def"), "abc def");
    EXPECT_FALSE(percent::try_decode("%4").has_value());
}

TEST(PercentTest, EscapeBoundaryDoesNotReadPastView) {
    const char raw[] = "%41";
    const string_view truncated{raw, 2};
    EXPECT_THROW(percent::decode(truncated), value_exception);
    EXPECT_FALSE(static_cast<bool>(percent::try_decode(truncated)));
    EXPECT_EQ(percent::decode_tolerant(truncated), "%4");
}
