#include <NeForce/core/file/toml/toml_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TomlParserTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TomlParserTest, ParseBareValueThrows) {
    toml_parser parser("true");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseKeyValueBoolean) {
    toml_parser parser("key = true");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_boolean());
    EXPECT_TRUE(val->as_boolean().get_value());
}

TEST_F(TomlParserTest, ParseKeyValueBooleanFalse) {
    toml_parser parser("key = false");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_boolean());
    EXPECT_FALSE(val->as_boolean().get_value());
}

TEST_F(TomlParserTest, ParseKeyValueInteger) {
    toml_parser parser("key = 42");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_integer());
    EXPECT_EQ(val->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseKeyValueIntegerNegative) {
    toml_parser parser("key = -42");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), -42);
}

TEST_F(TomlParserTest, ParseKeyValueIntegerPositive) {
    toml_parser parser("key = +42");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseKeyValueFloat) {
    toml_parser parser("key = 3.14");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_float());
    EXPECT_DOUBLE_EQ(val->as_float().get_value(), 3.14);
}

TEST_F(TomlParserTest, ParseKeyValueExponentFloat) {
    toml_parser parser("key = 1e10");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_float());
    EXPECT_DOUBLE_EQ(val->as_float().get_value(), 1e10);
}

TEST_F(TomlParserTest, ParseKeyValueStringBasic) {
    toml_parser parser("key = \"hello\"");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_string());
    EXPECT_EQ(val->as_string().get_value(), "hello");
    EXPECT_EQ(val->as_string().get_string_type(), toml_string::Basic);
}

TEST_F(TomlParserTest, ParseKeyValueStringLiteral) {
    toml_parser parser("key = 'hello'");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "hello");
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_string_type(), toml_string::Literal);
}

TEST_F(TomlParserTest, ParseKeyValueStringMultiBasic) {
    toml_parser parser("key = \"\"\"hello\"\"\"");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "hello");
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_string_type(), toml_string::MultiBasic);
}

TEST_F(TomlParserTest, ParseKeyValueStringMultiLiteral) {
    toml_parser parser("key = '''hello'''");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "hello");
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_string_type(), toml_string::MultiLiteral);
}

TEST_F(TomlParserTest, ParseStringDoesNotEscape) {
    toml_parser parser("key = \"line1\\nline2\"");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "line1\nline2");
}

TEST_F(TomlParserTest, ParseStringEscapeTab) {
    toml_parser parser("key = \"col1\\tcol2\"");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "col1\tcol2");
}

TEST_F(TomlParserTest, ParseStringUnicodeEscape) {
    toml_parser parser("key = \"\\u0048\\u0065\\u006C\\u006C\\u006F\"");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "Hello");
}

TEST_F(TomlParserTest, ParseStringUnicodeFullEscape) {
    toml_parser parser("key = \"\\U0001F600\"");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "\xF0\x9F\x98\x80");
}

TEST_F(TomlParserTest, ParseMultiLiteralString) {
    toml_parser parser("key = '''line1\nline2'''");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_string());
    EXPECT_EQ(val->as_string().get_string_type(), toml_string::MultiLiteral);
    EXPECT_EQ(val->as_string().get_value(), "line1\nline2");
}

TEST_F(TomlParserTest, ParseMultiBasicLineContinuation) {
    toml_parser parser("key = \"\"\"line1 \\\n   line2\"\"\"");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "line1 line2");
}

TEST_F(TomlParserTest, ParseKeyValueArray) {
    toml_parser parser("key = [1, 2, 3]");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_array());
    EXPECT_EQ(val->as_array().size(), 3u);
    EXPECT_EQ(val->as_array().get_element(0)->as_integer().get_value(), 1);
    EXPECT_EQ(val->as_array().get_element(1)->as_integer().get_value(), 2);
    EXPECT_EQ(val->as_array().get_element(2)->as_integer().get_value(), 3);
    EXPECT_EQ(val->as_array().get_element(3), nullptr);
}

TEST_F(TomlParserTest, ParseArrayWithComments) {
    toml_parser parser("key = [1, # first\n 2, # second\n 3]");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_array().size(), 3u);
}

TEST_F(TomlParserTest, ParseKeyValueInlineTable) {
    toml_parser parser("key = { a = 1, b = 2 }");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_table());
    EXPECT_TRUE(val->as_table().is_inline());
    EXPECT_EQ(val->as_table().get_member("a")->as_integer().get_value(), 1);
    EXPECT_EQ(val->as_table().get_member("b")->as_integer().get_value(), 2);
}

TEST_F(TomlParserTest, ParseTableHeader) {
    toml_parser parser("[table]\nkey = 42");
    toml_document result = parser.parse();
    const toml_value* table = result->as_table().get_member("table");
    ASSERT_NE(table, nullptr);
    EXPECT_TRUE(table->is_table());
    EXPECT_EQ(table->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseNestedTableHeader) {
    toml_parser parser("[parent.child]\nkey = 42");
    toml_document result = parser.parse();
    const toml_value* parent = result->as_table().get_member("parent");
    ASSERT_NE(parent, nullptr);
    EXPECT_TRUE(parent->is_table());
    const toml_value* child = parent->as_table().get_member("child");
    ASSERT_NE(child, nullptr);
    EXPECT_TRUE(child->is_table());
    EXPECT_EQ(child->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseTableHeaderReopen) {
    toml_parser parser("[a]\nx = 1\n[b]\ny = 2\n[a]\nz = 3");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("a")->as_table().get_member("x")->as_integer().get_value(), 1);
    EXPECT_EQ(result->as_table().get_member("b")->as_table().get_member("y")->as_integer().get_value(), 2);
    EXPECT_EQ(result->as_table().get_member("a")->as_table().get_member("z")->as_integer().get_value(), 3);
}

TEST_F(TomlParserTest, ParseArrayTableHeader) {
    toml_parser parser("[[products]]\nname = \"Hammer\"");
    toml_document result = parser.parse();
    const toml_value* products = result->as_table().get_member("products");
    ASSERT_NE(products, nullptr);
    EXPECT_TRUE(products->is_array());
    EXPECT_EQ(products->as_array().size(), 1u);
    const toml_value* item = products->as_array().get_element(0);
    ASSERT_NE(item, nullptr);
    EXPECT_TRUE(item->is_table());
    EXPECT_EQ(item->as_table().get_member("name")->as_string().get_value(), "Hammer");
}

TEST_F(TomlParserTest, ParseMultipleArrayTableHeaders) {
    toml_parser parser("[[products]]\nname = \"Hammer\"\n[[products]]\nname = \"Nail\"");
    toml_document result = parser.parse();
    const toml_value* products = result->as_table().get_member("products");
    ASSERT_NE(products, nullptr);
    EXPECT_EQ(products->as_array().size(), 2u);
    EXPECT_EQ(products->as_array().get_element(0)->as_table().get_member("name")->as_string().get_value(), "Hammer");
    EXPECT_EQ(products->as_array().get_element(1)->as_table().get_member("name")->as_string().get_value(), "Nail");
}

TEST_F(TomlParserTest, ParseNestedArrayTableHeader) {
    toml_parser parser("[[a.b]]\nkey = 1\n[[a.b]]\nkey = 2");
    toml_document result = parser.parse();
    const toml_value* a = result->as_table().get_member("a");
    ASSERT_NE(a, nullptr);
    const toml_value* b = a->as_table().get_member("b");
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(b->as_array().size(), 2u);
    EXPECT_EQ(b->as_array().get_element(1)->as_table().get_member("key")->as_integer().get_value(), 2);
}

TEST_F(TomlParserTest, ParseDottedKey) {
    toml_parser parser("a.b.c = 42");
    toml_document result = parser.parse();
    const toml_value* a = result->as_table().get_member("a");
    ASSERT_NE(a, nullptr);
    EXPECT_TRUE(a->is_table());
    const toml_value* b = a->as_table().get_member("b");
    ASSERT_NE(b, nullptr);
    EXPECT_TRUE(b->is_table());
    EXPECT_EQ(b->as_table().get_member("c")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseDottedKeyRelativeToTable) {
    toml_parser parser("[root]\na.b = 1");
    toml_document result = parser.parse();
    const toml_value* root = result->as_table().get_member("root");
    ASSERT_NE(root, nullptr);
    EXPECT_EQ(root->as_table().get_member("a")->as_table().get_member("b")->as_integer().get_value(), 1);
}

TEST_F(TomlParserTest, ParseQuotedKey) {
    toml_parser parser("\"key.with.dots\" = 1\n'literal key' = 2\n\"escaped\\u0041\" = 3");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key.with.dots")->as_integer().get_value(), 1);
    EXPECT_EQ(result->as_table().get_member("literal key")->as_integer().get_value(), 2);
    EXPECT_EQ(result->as_table().get_member("escapedA")->as_integer().get_value(), 3);
}

TEST_F(TomlParserTest, ParseIntegerWithUnderscores) {
    toml_parser parser("key = 1_000_000");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 1000000);
}

TEST_F(TomlParserTest, ParseFloatWithUnderscores) {
    toml_parser parser("key = 1_000.5_5");
    toml_document result = parser.parse();
    EXPECT_DOUBLE_EQ(result->as_table().get_member("key")->as_float().get_value(), 1000.55);
}

TEST_F(TomlParserTest, ParseIntegerHex) {
    toml_parser parser("key = 0xFF");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 255);
}

TEST_F(TomlParserTest, ParseIntegerOctal) {
    toml_parser parser("key = 0o77");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 63);
}

TEST_F(TomlParserTest, ParseIntegerBinary) {
    toml_parser parser("key = 0b1010");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 10);
}

TEST_F(TomlParserTest, ParseIntegerMax) {
    toml_parser parser("key = 9223372036854775807");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 9223372036854775807LL);
}

TEST_F(TomlParserTest, ParseIntegerOverflowThrows) {
    toml_parser parser("key = 9223372036854775808");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseDatetimeOffsetDateTime) {
    toml_parser parser("key = 1979-05-27T07:32:00Z");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_datetime());
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::OffsetDateTime);
}

TEST_F(TomlParserTest, ParseDatetimeOffsetWithOffset) {
    toml_parser parser("key = 1979-05-27T00:32:00-07:00");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::OffsetDateTime);
    EXPECT_EQ(val->as_datetime().get_string_value(), "1979-05-27T00:32:00-07:00");
}

TEST_F(TomlParserTest, ParseDatetimeLocalDateTime) {
    toml_parser parser("key = 1979-05-27T07:32:00");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::LocalDateTime);
}

TEST_F(TomlParserTest, ParseDatetimeSpaceSeparator) {
    toml_parser parser("key = 1979-05-27 07:32:00");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::LocalDateTime);
}

TEST_F(TomlParserTest, ParseDatetimeFractional) {
    toml_parser parser("key = 1979-05-27T07:32:00.999Z");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::OffsetDateTime);
    const datetime parsed = val->as_datetime().get_value();
    EXPECT_EQ(parsed.year().count(), 1979);
    EXPECT_EQ(parsed.month().count(), 5);
    EXPECT_EQ(parsed.day().count(), 27);
    EXPECT_EQ(parsed.hour().count(), 7);
    EXPECT_EQ(parsed.minute().count(), 32);
    EXPECT_EQ(parsed.second().count(), 0);
}

TEST_F(TomlParserTest, ParseDatetimeLocalDate) {
    toml_parser parser("key = 1979-05-27");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_datetime());
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::LocalDate);
    EXPECT_EQ(val->as_datetime().get_string_value(), "1979-05-27");
}

TEST_F(TomlParserTest, ParseDatetimeLocalTime) {
    toml_parser parser("key = 07:32:00");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_datetime());
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::LocalTime);
    EXPECT_EQ(val->as_datetime().get_string_value(), "07:32:00");
}

TEST_F(TomlParserTest, ParseComment) {
    toml_parser parser("# This is a comment\nkey = 42");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseCommentAfterValue) {
    toml_parser parser("key = 42 # comment");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseFloatSpecialInf) {
    toml_parser parser("key = inf");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_float());
    EXPECT_TRUE(is_infinity(val->as_float().get_value()));
}

TEST_F(TomlParserTest, ParseFloatSpecialNan) {
    toml_parser parser("key = nan");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_float());
    EXPECT_TRUE(is_nan(val->as_float().get_value()));
}

TEST_F(TomlParserTest, ParseFloatSpecialNegInf) {
    toml_parser parser("key = -inf");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_float());
    EXPECT_TRUE(is_infinity(val->as_float().get_value()));
    EXPECT_LT(val->as_float().get_value(), 0);
}

TEST_F(TomlParserTest, ParseComplexDocument) {
    string toml_doc = R"(
        title = "TOML Example"

        [owner]
        name = "Tom Preston-Werner"
        dob = 1979-05-27T07:32:00-08:00

        [database]
        enabled = true
        ports = [8000, 8001, 8002]
        data = [["delta", "phi"], [3.14]]

        [servers]
        [servers.alpha]
        ip = "10.0.0.1"
        role = "frontend"

        [servers.beta]
        ip = "10.0.0.2"
        role = "backend"
    )";

    toml_parser parser(toml_doc);
    toml_document result = parser.parse();

    EXPECT_EQ(result->as_table().get_member("title")->as_string().get_value(), "TOML Example");

    const toml_value* owner = result->as_table().get_member("owner");
    ASSERT_NE(owner, nullptr);
    EXPECT_EQ(owner->as_table().get_member("name")->as_string().get_value(), "Tom Preston-Werner");
    EXPECT_EQ(owner->as_table().get_member("dob")->as_datetime().get_datetime_type(), toml_datetime::OffsetDateTime);

    const toml_value* database = result->as_table().get_member("database");
    ASSERT_NE(database, nullptr);
    EXPECT_TRUE(database->as_table().get_member("enabled")->as_boolean().get_value());
    EXPECT_EQ(database->as_table().get_member("ports")->as_array().size(), 3u);
    EXPECT_EQ(database->as_table().get_member("ports")->as_array().get_element(2)->as_integer().get_value(), 8002);

    const toml_value* servers = result->as_table().get_member("servers");
    ASSERT_NE(servers, nullptr);
    ASSERT_NE(servers->as_table().get_member("alpha"), nullptr);
    ASSERT_NE(servers->as_table().get_member("beta"), nullptr);
}

TEST_F(TomlParserTest, TryParseValid) {
    toml_parser parser("key = 42");
    optional<toml_document> result = parser.try_parse();
    EXPECT_TRUE(result.has_value());
    EXPECT_EQ(result.value()->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, TryParseInvalid) {
    toml_parser parser("{ invalid");
    optional<toml_document> result = parser.try_parse();
    EXPECT_FALSE(result.has_value());
}

TEST_F(TomlParserTest, ParseDuplicateKeyThrows) {
    toml_parser parser("key = 1\nkey = 2");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseMixedArrayTypes) {
    toml_parser parser("key = [1, \"string\", true, 3.14]");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_array());
    EXPECT_EQ(val->as_array().size(), 4u);
    EXPECT_EQ(val->as_array().get_element(0)->as_integer().get_value(), 1);
    EXPECT_EQ(val->as_array().get_element(1)->as_string().get_value(), "string");
    EXPECT_TRUE(val->as_array().get_element(2)->as_boolean().get_value());
    EXPECT_DOUBLE_EQ(val->as_array().get_element(3)->as_float().get_value(), 3.14);
}

TEST_F(TomlParserTest, ParseNestedArrays) {
    toml_parser parser("key = [[1, 2], [\"a\", \"b\"]]");
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_array().size(), 2u);
    EXPECT_EQ(val->as_array().get_element(0)->as_array().size(), 2u);
    EXPECT_EQ(val->as_array().get_element(1)->as_array().get_element(0)->as_string().get_value(), "a");
}

TEST_F(TomlParserTest, ParseUnterminatedStringThrows) {
    toml_parser parser("key = \"hello");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseUnterminatedMultilineThrows) {
    toml_parser parser("key = \"\"\"hello");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseInvalidNumberThrows) {
    toml_parser parser("key = 12.34.56");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseTrailingContentThrows) {
    toml_parser parser("key = 1 trailing");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseLeadingZerosIntegerThrows) {
    toml_parser parser("key = 00");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseLeadingZerosIntegerNegativeThrows) {
    toml_parser parser("key = -01");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseLeadingZerosIntegerPositiveThrows) {
    toml_parser parser("key = +00");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseLeadingZerosIntegerMultiDigitThrows) {
    toml_parser parser("key = 0042");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseZeroIntegerValid) {
    toml_parser parser("key = 0");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 0);
}

TEST_F(TomlParserTest, ParseHexIntegerWithSignThrows) {
    toml_parser parser("key = -0xFF");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseOctalIntegerWithSignThrows) {
    toml_parser parser("key = +0o77");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseBinaryIntegerWithSignThrows) {
    toml_parser parser("key = -0b1010");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseArrayTrailingCommaThrows) {
    toml_parser parser("key = [1, 2, ]");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseInlineTableTrailingCommaThrows) {
    toml_parser parser("key = { a = 1, }");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseArrayMissingSeparatorThrows) {
    toml_parser parser("key = [1 2]");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseInlineTableMissingSeparatorThrows) {
    toml_parser parser("key = { a = 1 b = 2 }");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseInlineTableNewlineThrows) {
    toml_parser parser("key = { a = 1,\n b = 2 }");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseUnicodeSurrogateThrows) {
    toml_parser parser("key = \"\\uD800\"");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseUnicodeSurrogateLowThrows) {
    toml_parser parser("key = \"\\uDFFF\"");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseUnicodeValidCodepoint) {
    toml_parser parser("key = \"\\u2764\"");
    toml_document result = parser.parse();
    EXPECT_TRUE(result->as_table().get_member("key")->is_string());
    EXPECT_EQ(result->as_table().get_member("key")->as_string().get_value(), "\xE2\x9D\xA4");
}

TEST_F(TomlParserTest, ParseSurrogatePairInMultibasicStringThrows) {
    toml_parser parser("key = \"\"\"\\uD800\"\"\"");
    EXPECT_THROW(parser.parse(), toml_exception);
}

TEST_F(TomlParserTest, ParseBOM) {
    string doc = "\xEF\xBB\xBFkey = 42";
    toml_parser parser(doc);
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 42);
}

TEST_F(TomlParserTest, ParseBOMWithTableHeaders) {
    string doc = "\xEF\xBB\xBF[tbl]\nkey = 1";
    toml_parser parser(doc);
    toml_document result = parser.parse();
    const toml_value* tbl = result->as_table().get_member("tbl");
    ASSERT_NE(tbl, nullptr);
    EXPECT_TRUE(tbl->is_table());
    EXPECT_EQ(tbl->as_table().get_member("key")->as_integer().get_value(), 1);
}

TEST_F(TomlParserTest, ParseEmptyInput) {
    toml_parser parser("");
    toml_document result = parser.parse();
    EXPECT_TRUE(result->is_table());
    EXPECT_EQ(result->as_table().size(), 0u);
}

TEST_F(TomlParserTest, ParseOnlyWhitespace) {
    toml_parser parser("   \n   \n  ");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().size(), 0u);
}

TEST_F(TomlParserTest, ParseOnlyComments) {
    toml_parser parser("# comment1\n# comment2");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().size(), 0u);
}

TEST_F(TomlParserTest, ParseCRLF) {
    toml_parser parser("key = 1\r\n[table]\r\nvalue = 2\r\n");
    toml_document result = parser.parse();
    EXPECT_EQ(result->as_table().get_member("key")->as_integer().get_value(), 1);
    EXPECT_EQ(result->as_table().get_member("table")->as_table().get_member("value")->as_integer().get_value(), 2);
}

TEST_F(TomlParserTest, ParseErrorReportsLine) {
    toml_parser parser("key = 1\nkey = 2");
    try {
        parser.parse();
        FAIL() << "expected toml_exception";
    } catch (const toml_exception& e) {
        const string message(e.what());
        EXPECT_NE(message.find("Line 2"), string::npos);
    }
}

TEST_F(TomlParserTest, ParseBorrowKeepsStringPointers) {
    const char* text = "key = \"a borrowed string longer than fourteen bytes\"";
    toml_parser parser{string_view(text)};
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_string().data(), text + 7);
}

TEST_F(TomlParserTest, ParseOwningMaterializesStrings) {
    string text = "key = \"a borrowed string longer than fourteen bytes\"";
    const char* const source = text.data();
    toml_parser parser(move(text));
    toml_document result = parser.parse();
    const toml_value* val = result->as_table().get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_string().get_value(), "a borrowed string longer than fourteen bytes");
    EXPECT_NE(val->as_string().data(), source + 7);
}

TEST_F(TomlParserTest, ParseTimeOnlyIsNotNumber) {
    toml_parser parser("time = 12:34:56");
    toml_document result = parser.parse();
    EXPECT_TRUE(result->as_table().get_member("time")->is_datetime());
}

TEST_F(TomlParserTest, ParseNumberIsNotTime) {
    toml_parser parser("value = 123456");
    toml_document result = parser.parse();
    EXPECT_TRUE(result->as_table().get_member("value")->is_integer());
}
