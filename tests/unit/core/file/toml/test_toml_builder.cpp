#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/file/toml/toml_builder.hpp>
#include <NeForce/core/file/toml/toml_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TomlBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TomlBuilderTest, BuildBoolean) {
    toml_builder builder;
    builder.key("flag").value(true);
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("flag");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_boolean());
    EXPECT_TRUE(val->as_boolean().get_value());
}

TEST_F(TomlBuilderTest, BuildInteger) {
    toml_builder builder;
    builder.key("count").value(static_cast<int64_t>(42));
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("count")->as_integer().get_value(), 42);
}

TEST_F(TomlBuilderTest, BuildIntAsInteger) {
    toml_builder builder;
    builder.key("count").value(42);
    toml_document result = builder.build();
    EXPECT_TRUE(result->as_table().get_member("count")->is_integer());
}

TEST_F(TomlBuilderTest, BuildFloat) {
    toml_builder builder;
    builder.key("pi").value(3.14);
    toml_document result = builder.build();
    EXPECT_DOUBLE_EQ(result->as_table().get_member("pi")->as_float().get_value(), 3.14);
}

TEST_F(TomlBuilderTest, BuildString) {
    toml_builder builder;
    builder.key("name").value(string("John"));
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("name")->as_string().get_value(), "John");
}

TEST_F(TomlBuilderTest, BuildCString) {
    toml_builder builder;
    builder.key("name").value("John");
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("name")->as_string().get_value(), "John");
}

TEST_F(TomlBuilderTest, BuildStringView) {
    toml_builder builder;
    const string text("a long string value beyond inline capacity");
    builder.key("name").value(string_view(text.data(), text.size()));
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("name")->as_string().get_value(), text);
}

TEST_F(TomlBuilderTest, BuildStringLiteral) {
    toml_builder builder;
    builder.key("path").value_string("C:\\Users", toml_string::Literal);
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("path");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_string().get_value(), "C:\\Users");
    EXPECT_EQ(val->as_string().get_string_type(), toml_string::Literal);
}

TEST_F(TomlBuilderTest, BuildStringMultiBasic) {
    toml_builder builder;
    builder.key("text").value_string("line1\nline2", toml_string::MultiBasic);
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("text");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_string().get_string_type(), toml_string::MultiBasic);
    EXPECT_EQ(val->as_string().get_value(), "line1\nline2");
}

TEST_F(TomlBuilderTest, BuildDatetime) {
    toml_builder builder;
    builder.key("created").value_datetime("1979-05-27T07:32:00Z", toml_datetime::OffsetDateTime);
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("created");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_datetime());
    EXPECT_EQ(val->as_datetime().get_datetime_type(), toml_datetime::OffsetDateTime);
    EXPECT_EQ(val->as_datetime().get_string_value(), "1979-05-27T07:32:00Z");
}

TEST_F(TomlBuilderTest, BuildDatetimeLocalDate) {
    toml_builder builder;
    builder.key("birthday").value_datetime("1979-05-27", toml_datetime::LocalDate);
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("birthday")->as_datetime().get_datetime_type(), toml_datetime::LocalDate);
    EXPECT_EQ(result->as_table().get_member("birthday")->as_datetime().get_string_value(), "1979-05-27");
}

TEST_F(TomlBuilderTest, BuildNullAsBoolean) {
    toml_builder builder;
    builder.key("nothing").value(nullptr);
    toml_document result = builder.build();
    EXPECT_TRUE(result->as_table().get_member("nothing")->is_boolean());
}

TEST_F(TomlBuilderTest, BuildArray) {
    toml_builder builder;
    builder.key("numbers").begin_array();
    builder.value(static_cast<int64_t>(1));
    builder.value(static_cast<int64_t>(2));
    builder.value(static_cast<int64_t>(3));
    builder.end_array();
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("numbers");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_array().size(), 3u);
    EXPECT_EQ(val->as_array().get_element(2)->as_integer().get_value(), 3);
}

TEST_F(TomlBuilderTest, BuildEmptyArray) {
    toml_builder builder;
    builder.key("empty").begin_array();
    builder.end_array();
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("empty")->as_array().size(), 0u);
}

TEST_F(TomlBuilderTest, BuildNestedArray) {
    toml_builder builder;
    builder.key("matrix").begin_array();
    builder.begin_array();
    builder.value(static_cast<int64_t>(1));
    builder.value(static_cast<int64_t>(2));
    builder.end_array();
    builder.begin_array();
    builder.value(static_cast<int64_t>(3));
    builder.value(static_cast<int64_t>(4));
    builder.end_array();
    builder.end_array();
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("matrix");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_array().size(), 2u);
    EXPECT_TRUE(val->as_array().get_element(0)->is_array());
    EXPECT_EQ(val->as_array().get_element(1)->as_array().get_element(1)->as_integer().get_value(), 4);
}

TEST_F(TomlBuilderTest, BuildInlineTable) {
    toml_builder builder;
    builder.key("point").begin_inline_table();
    builder.key("x").value(1.0);
    builder.key("y").value(2.0);
    builder.end_inline_table();
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("point");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->as_table().is_inline());
    EXPECT_DOUBLE_EQ(val->as_table().get_member("x")->as_float().get_value(), 1.0);
    EXPECT_DOUBLE_EQ(val->as_table().get_member("y")->as_float().get_value(), 2.0);
}

TEST_F(TomlBuilderTest, BuildTable) {
    toml_builder builder;
    builder.begin_table("database");
    builder.key("host").value(string("localhost"));
    builder.key("port").value(static_cast<int64_t>(5432));
    builder.end_table();
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("database");
    ASSERT_NE(val, nullptr);
    EXPECT_FALSE(val->as_table().is_inline());
    EXPECT_EQ(val->as_table().get_member("host")->as_string().get_value(), "localhost");
    EXPECT_EQ(val->as_table().get_member("port")->as_integer().get_value(), 5432);
}

TEST_F(TomlBuilderTest, BuildTableWithVectorPath) {
    toml_builder builder;
    vector<string> path = {"parent", "child"};
    builder.begin_table(path);
    builder.key("value").value(static_cast<int64_t>(42));
    builder.end_table();
    toml_document result = builder.build();
    const toml_value* child = result->as_table().get_member("parent")->as_table().get_member("child");
    ASSERT_NE(child, nullptr);
    EXPECT_EQ(child->as_table().get_member("value")->as_integer().get_value(), 42);
}

TEST_F(TomlBuilderTest, BuildArrayTable) {
    toml_builder builder;
    builder.begin_array_table("products");
    builder.key("name").value(string("Hammer"));
    builder.end_array_table();
    builder.begin_array_table("products");
    builder.key("name").value(string("Nail"));
    builder.end_array_table();
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("products");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_array().size(), 2u);
    EXPECT_EQ(val->as_array().get_element(0)->as_table().get_member("name")->as_string().get_value(), "Hammer");
    EXPECT_EQ(val->as_array().get_element(1)->as_table().get_member("name")->as_string().get_value(), "Nail");
}

TEST_F(TomlBuilderTest, BuildArrayTableWithVectorPath) {
    toml_builder builder;
    vector<string> path = {"section", "items"};
    builder.begin_array_table(path);
    builder.key("id").value(static_cast<int64_t>(1));
    builder.end_array_table();
    builder.begin_array_table(path);
    builder.key("id").value(static_cast<int64_t>(2));
    builder.end_array_table();
    toml_document result = builder.build();
    const toml_value* items = result->as_table().get_member("section")->as_table().get_member("items");
    ASSERT_NE(items, nullptr);
    EXPECT_EQ(items->as_array().size(), 2u);
}

TEST_F(TomlBuilderTest, BuildValueTableFunction) {
    toml_builder builder;
    builder.key("settings").value_table([](toml_builder& inner) {
        inner.key("enabled").value(true);
        inner.key("timeout").value(static_cast<int64_t>(30));
    });
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("settings");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->as_table().get_member("enabled")->as_boolean().get_value());
    EXPECT_EQ(val->as_table().get_member("timeout")->as_integer().get_value(), 30);
}

TEST_F(TomlBuilderTest, BuildValueInlineTableFunction) {
    toml_builder builder;
    builder.key("point").value_inline_table([](toml_builder& inner) {
        inner.key("x").value(1.0);
        inner.key("y").value(2.0);
    });
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("point");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->as_table().is_inline());
    EXPECT_DOUBLE_EQ(val->as_table().get_member("y")->as_float().get_value(), 2.0);
}

TEST_F(TomlBuilderTest, BuildValueArrayFunction) {
    toml_builder builder;
    builder.key("scores").value_array([](toml_builder& inner) {
        inner.value(static_cast<int64_t>(95));
        inner.value(static_cast<int64_t>(87));
        inner.value(static_cast<int64_t>(92));
    });
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("scores");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_array().size(), 3u);
    EXPECT_EQ(val->as_array().get_element(1)->as_integer().get_value(), 87);
}

TEST_F(TomlBuilderTest, BuildValueTomlValue) {
    toml_builder builder;
    builder.key("data").value(toml_value::make_integer(42));
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("data")->as_integer().get_value(), 42);
}

TEST_F(TomlBuilderTest, BuildValueSmallStringNoAllocation) {
    toml_builder builder;
    builder.key("data").value("inline");
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("data")->as_string().get_value(), "inline");
}

TEST_F(TomlBuilderTest, BuildValueIterableArray) {
    toml_builder builder;
    vector<int64_t> vec = {1, 2, 3};
    builder.key("numbers").value_iterable(vec);
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("numbers");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->as_array().size(), 3u);
}

TEST_F(TomlBuilderTest, BuildValueIterableMap) {
    toml_builder builder;
    flat_unordered_map<string, int64_t> map;
    map["a"] = 1;
    map["b"] = 2;
    builder.key("dict").value_iterable(map);
    toml_document result = builder.build();
    const toml_value* val = result->as_table().get_member("dict");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_table());
    EXPECT_TRUE(val->as_table().is_inline());
    EXPECT_EQ(val->as_table().size(), 2u);
}

TEST_F(TomlBuilderTest, BuildComplexDocument) {
    toml_builder builder;
    builder.key("title").value(string("TOML Example"));
    builder.key("enabled").value(true);
    builder.key("count").value(static_cast<int64_t>(42));
    builder.key("ratio").value(0.75);

    builder.key("ports").begin_array();
    builder.value(static_cast<int64_t>(8000));
    builder.value(static_cast<int64_t>(8001));
    builder.end_array();

    builder.begin_table("database");
    builder.key("host").value(string("localhost"));
    builder.key("port").value(static_cast<int64_t>(5432));
    builder.end_table();

    builder.begin_array_table("users");
    builder.key("name").value(string("Alice"));
    builder.end_array_table();
    builder.begin_array_table("users");
    builder.key("name").value(string("Bob"));
    builder.end_array_table();

    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("title")->as_string().get_value(), "TOML Example");
    EXPECT_TRUE(result->as_table().get_member("enabled")->as_boolean().get_value());
    EXPECT_EQ(result->as_table().get_member("count")->as_integer().get_value(), 42);
    EXPECT_DOUBLE_EQ(result->as_table().get_member("ratio")->as_float().get_value(), 0.75);
    EXPECT_EQ(result->as_table().get_member("ports")->as_array().size(), 2u);
    EXPECT_EQ(result->as_table().get_member("database")->as_table().get_member("port")->as_integer().get_value(), 5432);
    EXPECT_EQ(result->as_table().get_member("users")->as_array().size(), 2u);
}

TEST_F(TomlBuilderTest, BeginTableDiscardsPendingKey) {
    toml_builder builder;
    builder.key("ignored");
    builder.begin_table("table");
    builder.key("value").value(static_cast<int64_t>(1));
    builder.end_table();
    builder.key("real").value(static_cast<int64_t>(2));
    toml_document result = builder.build();
    EXPECT_EQ(result->as_table().get_member("ignored"), nullptr);
    EXPECT_EQ(result->as_table().get_member("real")->as_integer().get_value(), 2);
    EXPECT_EQ(result->as_table().get_member("table")->as_table().get_member("value")->as_integer().get_value(), 1);
}

TEST_F(TomlBuilderTest, BuildWithoutEndThrows) {
    toml_builder builder;
    builder.key("data").begin_array();
    EXPECT_THROW(builder.build(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildKeyOutsideTableThrows) {
    toml_builder builder;
    builder.key("arr").begin_array();
    EXPECT_THROW(builder.key("test"), toml_exception);
}

TEST_F(TomlBuilderTest, BuildValueWithoutKeyThrows) {
    toml_builder builder;
    EXPECT_THROW(builder.value(static_cast<int64_t>(1)), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEndTableWithoutBeginThrows) {
    toml_builder builder;
    EXPECT_THROW(builder.end_table(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEndArrayWithoutBeginThrows) {
    toml_builder builder;
    EXPECT_THROW(builder.end_array(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEndInlineTableWithoutBeginThrows) {
    toml_builder builder;
    EXPECT_THROW(builder.end_inline_table(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEndArrayMismatchTableThrows) {
    toml_builder builder;
    builder.begin_table("test");
    EXPECT_THROW(builder.end_array(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEndTableMismatchArrayThrows) {
    toml_builder builder;
    builder.key("arr").begin_array();
    EXPECT_THROW(builder.end_table(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildDuplicateKeyThrows) {
    toml_builder builder;
    builder.key("key").value(static_cast<int64_t>(1));
    builder.key("key");
    EXPECT_THROW(builder.value(static_cast<int64_t>(2)), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEmptyArrayTablePathThrows) {
    toml_builder builder;
    vector<string> empty_path;
    EXPECT_THROW(builder.begin_array_table(empty_path), toml_exception);
}

TEST_F(TomlBuilderTest, BuildEmptyTablePathThrows) {
    toml_builder builder;
    vector<string> empty_path;
    EXPECT_THROW(builder.begin_table(empty_path), toml_exception);
}

TEST_F(TomlBuilderTest, BuildRootTableCannotEndThrows) {
    toml_builder builder;
    EXPECT_THROW(builder.end_table(), toml_exception);
}

TEST_F(TomlBuilderTest, BuildRoundTripThroughDocument) {
    toml_builder builder;
    builder.key("title").value(string("Round Trip"));
    builder.begin_table("database");
    builder.key("enabled").value(true);
    builder.key("ports").begin_array();
    builder.value(static_cast<int64_t>(8000));
    builder.value(static_cast<int64_t>(8001));
    builder.end_array();
    builder.end_table();
    toml_document document = builder.build();

    string text = document->to_document();
    toml_document reparsed = toml_parser(string_view(text.data(), text.size())).parse();
    EXPECT_EQ(reparsed->as_table().get_member("title")->as_string().get_value(), "Round Trip");
    EXPECT_TRUE(
            reparsed->as_table().get_member("database")->as_table().get_member("enabled")->as_boolean().get_value());
    EXPECT_EQ(reparsed->as_table().get_member("database")->as_table().get_member("ports")->as_array().size(), 2u);
}
