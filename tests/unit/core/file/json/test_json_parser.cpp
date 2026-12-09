#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/string/format.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class JsonParserTest : public ::testing::Test {
protected:
    static json_document parse_text(const string_view text) {
        json_parser parser(text);
        return parser.parse();
    }

    static json_document parse_owned(string text) {
        json_parser parser(move(text));
        return parser.parse();
    }

    static json_document parse_text(const string& text) { return parse_text(text.view()); }

    static json_document parse_text(const char* text) { return parse_text(string_view(text)); }
};

TEST_F(JsonParserTest, ParseNull) {
    const json_document doc = parse_text("null");
    EXPECT_TRUE(doc->is_null());
}

TEST_F(JsonParserTest, ParseTrue) { EXPECT_TRUE(parse_text("true").root().as_bool().get_value()); }

TEST_F(JsonParserTest, ParseFalse) { EXPECT_FALSE(parse_text("false").root().as_bool().get_value()); }

TEST_F(JsonParserTest, ParseInteger) {
    const json_document doc = parse_text("42");
    EXPECT_TRUE(doc->is_number());
    EXPECT_EQ(doc->as_number().as_integer(), 42);
}

TEST_F(JsonParserTest, ParseNegativeInteger) { EXPECT_EQ(parse_text("-42")->as_number().as_integer(), -42); }

TEST_F(JsonParserTest, ParseInt64Boundary) {
    const json_document min_doc = parse_text("-9223372036854775808");
    EXPECT_EQ(min_doc->as_number().as_integer(), -9223372036854775807LL - 1);

    const json_document max_doc = parse_text("9223372036854775807");
    EXPECT_EQ(max_doc->as_number().as_integer(), 9223372036854775807LL);
}

TEST_F(JsonParserTest, ParseUint64Boundary) {
    const json_document doc = parse_text("18446744073709551615");
    EXPECT_EQ(doc->kind(), json_kind::uinteger);
    EXPECT_EQ(doc->as_number().as_uinteger(), 18446744073709551615ULL);
}

TEST_F(JsonParserTest, ParseLargeIntegerKeepsPrecision) {
    const json_document doc = parse_text("9007199254740993");
    EXPECT_EQ(doc->kind(), json_kind::integer);
    EXPECT_EQ(doc->as_number().as_integer(), 9007199254740993LL);
    EXPECT_EQ(doc->to_string(), "9007199254740993");
}

TEST_F(JsonParserTest, ParseFloat) {
    const json_document doc = parse_text("3.14");
    EXPECT_TRUE(doc->is_number());
    EXPECT_EQ(doc->kind(), json_kind::real);
    EXPECT_DOUBLE_EQ(doc->as_number().get_value(), 3.14);
}

TEST_F(JsonParserTest, ParseNegativeFloat) { EXPECT_DOUBLE_EQ(parse_text("-1.5")->as_number().get_value(), -1.5); }

TEST_F(JsonParserTest, ParseExponentNumber) {
    EXPECT_DOUBLE_EQ(parse_text("1e3")->as_number().get_value(), 1000.0);
    EXPECT_DOUBLE_EQ(parse_text("1E3")->as_number().get_value(), 1000.0);
    EXPECT_DOUBLE_EQ(parse_text("1e-2")->as_number().get_value(), 0.01);
    EXPECT_DOUBLE_EQ(parse_text("1e+2")->as_number().get_value(), 100.0);
    EXPECT_DOUBLE_EQ(parse_text("2.5e2")->as_number().get_value(), 250.0);
}

TEST_F(JsonParserTest, ParseShortestDecimalIsExact) {
    const json_document doc = parse_text("52.285");
    EXPECT_TRUE(doc->as_number().get_value() == 52.285);
    EXPECT_EQ(doc->to_string(), "52.285");

    const json_document negative = parse_text("-956.084");
    EXPECT_TRUE(negative->as_number().get_value() == -956.084);

    const json_document exponent = parse_text("1.5e-43");
    EXPECT_DOUBLE_EQ(exponent->as_number().get_value(), 1.5e-43);
}

TEST_F(JsonParserTest, ParseZeroNumber) {
    EXPECT_EQ(parse_text("0")->as_number().as_integer(), 0);
    EXPECT_EQ(parse_text("-0")->as_number().as_integer(), 0);
    EXPECT_DOUBLE_EQ(parse_text("0.0")->as_number().get_value(), 0.0);
}

TEST_F(JsonParserTest, ParseEmptyString) {
    const json_document doc = parse_text("\"\"");
    EXPECT_TRUE(doc->is_string());
    EXPECT_TRUE(doc->as_string().get_value().empty());
}

TEST_F(JsonParserTest, ParseSimpleString) { EXPECT_EQ(parse_text("\"hello\"")->as_string().get_value(), "hello"); }

TEST_F(JsonParserTest, ParseStringWithSpaces) {
    EXPECT_EQ(parse_text("\"hello world\"")->as_string().get_value(), "hello world");
}

TEST_F(JsonParserTest, ParseLongStringIsArenaBacked) {
    const string_view text("\"a string much longer than fourteen bytes\"");
    const json_document doc = parse_owned(string(text.data(), text.size()));
    EXPECT_EQ(doc->as_string().get_value(), "a string much longer than fourteen bytes");
}

TEST_F(JsonParserTest, ParseStringEscapeSequences) {
    EXPECT_EQ(parse_text("\"a\\nb\"")->as_string().get_value(), "a\nb");
    EXPECT_EQ(parse_text("\"a\\tb\"")->as_string().get_value(), "a\tb");
    EXPECT_EQ(parse_text("\"a\\\\b\"")->as_string().get_value(), "a\\b");
    EXPECT_EQ(parse_text("\"a\\\"b\"")->as_string().get_value(), "a\"b");
    EXPECT_EQ(parse_text("\"a\\/b\"")->as_string().get_value(), "a/b");
    EXPECT_EQ(parse_text("\"a\\bb\"")->as_string().get_value(), "a\bb");
    EXPECT_EQ(parse_text("\"a\\fb\"")->as_string().get_value(), "a\fb");
    EXPECT_EQ(parse_text("\"a\\rb\"")->as_string().get_value(), "a\rb");
}

TEST_F(JsonParserTest, ParseStringUnicodeEscape) {
    EXPECT_EQ(parse_text("\"\\u00e9\"")->as_string().get_value(), "\xC3\xA9");
}

TEST_F(JsonParserTest, ParseStringUnicodeSurrogatePair) {
    EXPECT_EQ(parse_text("\"\\uD83D\\uDE00\"")->as_string().get_value(), "\xF0\x9F\x98\x80");
}

TEST_F(JsonParserTest, ParseEmptyArray) {
    const json_document doc = parse_text("[]");
    EXPECT_TRUE(doc->is_array());
    EXPECT_EQ(doc->as_array().size(), 0u);
}

TEST_F(JsonParserTest, ParseArrayWithSingleElement) {
    const json_document doc = parse_text("[1]");
    ASSERT_EQ(doc->as_array().size(), 1u);
    EXPECT_EQ(doc->as_array().get_element(0)->as_number().as_integer(), 1);
}

TEST_F(JsonParserTest, ParseArrayWithMultipleElements) {
    const json_document doc = parse_text("[1, 2, 3]");
    ASSERT_EQ(doc->as_array().size(), 3u);
    for (size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(doc->as_array().get_element(i)->as_number().as_integer(), static_cast<int64_t>(i + 1));
    }
}

TEST_F(JsonParserTest, ParseArrayWithMixedTypes) {
    const json_document doc = parse_text("[1, \"two\", true, null, 3.5]");
    ASSERT_EQ(doc->as_array().size(), 5u);
    EXPECT_TRUE(doc->as_array().get_element(0)->is_number());
    EXPECT_TRUE(doc->as_array().get_element(1)->is_string());
    EXPECT_TRUE(doc->as_array().get_element(2)->is_bool());
    EXPECT_TRUE(doc->as_array().get_element(3)->is_null());
    EXPECT_DOUBLE_EQ(doc->as_array().get_element(4)->as_number().get_value(), 3.5);
}

TEST_F(JsonParserTest, ParseEmptyObject) {
    const json_document doc = parse_text("{}");
    EXPECT_TRUE(doc->is_object());
    EXPECT_EQ(doc->as_object().size(), 0u);
}

TEST_F(JsonParserTest, ParseObjectWithSingleMember) {
    const json_document doc = parse_text("{\"key\": 1}");
    ASSERT_EQ(doc->as_object().size(), 1u);
    EXPECT_EQ(doc->as_object().get_member("key")->as_number().as_integer(), 1);
}

TEST_F(JsonParserTest, ParseObjectWithMultipleMembers) {
    const json_document doc = parse_text("{\"a\": 1, \"b\": 2, \"c\": 3}");
    ASSERT_EQ(doc->as_object().size(), 3u);
    EXPECT_EQ(doc->as_object().get_member("a")->as_number().as_integer(), 1);
    EXPECT_EQ(doc->as_object().get_member("b")->as_number().as_integer(), 2);
    EXPECT_EQ(doc->as_object().get_member("c")->as_number().as_integer(), 3);
}

TEST_F(JsonParserTest, ParseNestedObject) {
    const json_document doc = parse_text("{\"outer\": {\"inner\": true}}");
    EXPECT_TRUE(doc->as_object().get_member("outer")->as_object().get_member("inner")->as_bool().get_value());
}

TEST_F(JsonParserTest, ParseNestedArray) {
    const json_document doc = parse_text("[[1, 2], [3, [4]]]");
    ASSERT_EQ(doc->as_array().size(), 2u);
    EXPECT_EQ(doc->as_array().get_element(0)->as_array().size(), 2u);
    EXPECT_EQ(doc->as_array().get_element(1)->as_array().get_element(1)->as_array().size(), 1u);
}

TEST_F(JsonParserTest, ParseLargeDocument) {
    string text = "[";
    for (int i = 0; i < 2000; ++i) {
        if (i != 0) {
            text += ',';
        }
        text += format("{0}", i);
    }
    text += ']';

    const json_document doc = parse_text(text);
    ASSERT_EQ(doc->as_array().size(), 2000u);
    EXPECT_EQ(doc->as_array().get_element(1999)->as_number().as_integer(), 1999);
    EXPECT_EQ(doc->to_string(), text);
}

TEST_F(JsonParserTest, ParseComplexNestedJson) {
    const char* text = "{\"id\": 42, \"tags\": [\"a\", \"b\"], \"meta\": {\"ok\": true, \"ratio\": 0.5},"
                       " \"nil\": null, \"neg\": -7}";
    const json_document doc = parse_text(text);
    EXPECT_EQ(doc->as_object().get_member("id")->as_number().as_integer(), 42);
    EXPECT_EQ(doc->as_object().get_member("tags")->as_array().size(), 2u);
    EXPECT_TRUE(doc->as_object().get_member("meta")->as_object().get_member("ok")->as_bool().get_value());
    EXPECT_DOUBLE_EQ(doc->as_object().get_member("meta")->as_object().get_member("ratio")->as_number().get_value(),
                     0.5);
    EXPECT_TRUE(doc->as_object().get_member("nil")->is_null());
    EXPECT_EQ(doc->as_object().get_member("neg")->as_number().as_integer(), -7);
}

TEST_F(JsonParserTest, ParseRoundTripIsStable) {
    const string_view text("{\"a\":[1,2,{\"b\":\"c\"}],\"d\":true}");
    const json_document first = parse_text(text);
    const string serialized = first->to_string();
    const json_document second = parse_text(string_view(serialized.data(), serialized.size()));
    EXPECT_EQ(second->to_string(), serialized);
    EXPECT_EQ(serialized, text);
}

TEST_F(JsonParserTest, ParseZeroCopyBorrowsInput) {
    const char* text = "[\"borrowed\"]";
    const json_document doc = parse_text(string_view(text));
    EXPECT_EQ(doc->as_array().get_element(0)->as_string().data(), text + 2);
}

TEST_F(JsonParserTest, ParseOwnedIsSelfContained) {
    json_document doc;
    {
        string source("{\"short\":\"tiny\",\"long\":\"a value well beyond fourteen bytes\"}");
        doc = parse_owned(move(source));
    }
    EXPECT_EQ(doc->as_object().get_member("short")->as_string().get_value(), "tiny");
    EXPECT_EQ(doc->as_object().get_member("long")->as_string().get_value(), "a value well beyond fourteen bytes");
    EXPECT_EQ(doc->to_string(), "{\"short\":\"tiny\",\"long\":\"a value well beyond fourteen bytes\"}");
}

TEST_F(JsonParserTest, TryParseValid) {
    json_parser parser(string_view("{\"a\": 1}"));
    const optional<json_document> result = parser.try_parse();
    EXPECT_TRUE(result.has_value());
}

TEST_F(JsonParserTest, TryParseInvalid) {
    json_parser parser(string_view("{invalid}"));
    EXPECT_FALSE(parser.try_parse().has_value());
}

TEST_F(JsonParserTest, ParseInvalidThrows) {
    EXPECT_THROW((void) parse_text("invalid"), json_exception);
    EXPECT_THROW((void) parse_text(""), json_exception);
    EXPECT_THROW((void) parse_text("   "), json_exception);
    EXPECT_THROW((void) parse_text("-"), json_exception);
}

TEST_F(JsonParserTest, ParseIncompleteContainerThrows) {
    EXPECT_THROW((void) parse_text("{\"a\": 1"), json_exception);
    EXPECT_THROW((void) parse_text("[1, 2"), json_exception);
    EXPECT_THROW((void) parse_text("{"), json_exception);
    EXPECT_THROW((void) parse_text("["), json_exception);
}

TEST_F(JsonParserTest, ParseMissingColonThrows) { EXPECT_THROW((void) parse_text("{\"key\" 1}"), json_exception); }

TEST_F(JsonParserTest, ParseMissingCommaThrows) {
    EXPECT_THROW((void) parse_text("[1 2]"), json_exception);
    EXPECT_THROW((void) parse_text("{\"a\": 1 \"b\": 2}"), json_exception);
}

TEST_F(JsonParserTest, ParseExtraCharactersThrows) {
    EXPECT_THROW((void) parse_text("null null"), json_exception);
    EXPECT_THROW((void) parse_text("{} []"), json_exception);
}

TEST_F(JsonParserTest, ParseUnterminatedStringThrows) {
    EXPECT_THROW((void) parse_text("\"unterminated"), json_exception);
}

TEST_F(JsonParserTest, ParseInvalidEscapeThrows) { EXPECT_THROW((void) parse_text("\"\\x\""), json_exception); }

TEST_F(JsonParserTest, ParseInvalidUnicodeEscapeThrows) {
    EXPECT_THROW((void) parse_text("\"\\u00zz\""), json_exception);
    EXPECT_THROW((void) parse_text("\"\\u12\""), json_exception);
}

TEST_F(JsonParserTest, ParseControlCharacterThrows) {
    EXPECT_THROW((void) parse_text("\"a\nb\""), json_exception);
    EXPECT_THROW((void) parse_text("\"a\x01b\""), json_exception);
}

TEST_F(JsonParserTest, ParseUnpairedSurrogateThrows) {
    EXPECT_THROW((void) parse_text("\"\\uD83D\""), json_exception);
    EXPECT_THROW((void) parse_text("\"\\uD83Dx\""), json_exception);
    EXPECT_THROW((void) parse_text("\"\\uDE00\""), json_exception);
    EXPECT_THROW((void) parse_text("\"\\uD83D\\u0041\""), json_exception);
}

TEST_F(JsonParserTest, ParseInvalidNumberThrows) {
    EXPECT_THROW((void) parse_text("01"), json_exception);
    EXPECT_THROW((void) parse_text("-01"), json_exception);
    EXPECT_THROW((void) parse_text("1."), json_exception);
    EXPECT_THROW((void) parse_text("1e"), json_exception);
    EXPECT_THROW((void) parse_text("1e+"), json_exception);
    EXPECT_THROW((void) parse_text(".5"), json_exception);
    EXPECT_THROW((void) parse_text("+1"), json_exception);
}

TEST_F(JsonParserTest, ParseInvalidKeywordThrows) {
    EXPECT_THROW((void) parse_text("tru"), json_exception);
    EXPECT_THROW((void) parse_text("nul"), json_exception);
    EXPECT_THROW((void) parse_text("True"), json_exception);
}

TEST_F(JsonParserTest, ParseWhitespaceTolerant) {
    const json_document doc = parse_text("\n\t {  \"a\" :\r\n [ 1 , 2 ] } \n");
    ASSERT_EQ(doc->as_object().size(), 1u);
    EXPECT_EQ(doc->as_object().get_member("a")->as_array().size(), 2u);
}
