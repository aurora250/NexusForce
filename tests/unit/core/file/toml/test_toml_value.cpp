#include <NeForce/core/file/toml/toml_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class TomlValueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TomlValueTest, DefaultValueIsUnset) {
    toml_value value;
    EXPECT_EQ(value.kind(), toml_kind::null_);
    EXPECT_FALSE(value.is_boolean());
    EXPECT_FALSE(value.is_integer());
    EXPECT_FALSE(value.is_float());
    EXPECT_FALSE(value.is_string());
    EXPECT_FALSE(value.is_datetime());
    EXPECT_FALSE(value.is_array());
    EXPECT_FALSE(value.is_table());
    EXPECT_EQ(value.element_count(), 0u);
}

TEST_F(TomlValueTest, BooleanValue) {
    const toml_value value = toml_value::make_boolean(true);
    EXPECT_EQ(value.kind(), toml_kind::boolean);
    EXPECT_TRUE(value.is_boolean());
    EXPECT_FALSE(value.is_integer());
    EXPECT_TRUE(value.as_boolean().get_value());
    EXPECT_FALSE(toml_value::make_boolean(false).as_boolean().get_value());
    EXPECT_EQ(value.to_string(), "true");
    EXPECT_EQ(toml_value::make_boolean(false).to_string(), "false");
}

TEST_F(TomlValueTest, IntegerValue) {
    const toml_value value = toml_value::make_integer(42);
    EXPECT_EQ(value.kind(), toml_kind::integer);
    EXPECT_TRUE(value.is_integer());
    EXPECT_EQ(value.as_integer().get_value(), 42);
    EXPECT_EQ(value.to_string(), "42");
    EXPECT_EQ(toml_value::make_integer(-42).as_integer().get_value(), -42);
    EXPECT_EQ(toml_value::make_integer(-9223372036854775807LL - 1).to_string(), "-9223372036854775808");
    EXPECT_EQ(toml_value::make_integer(9223372036854775807LL).to_string(), "9223372036854775807");
}

TEST_F(TomlValueTest, FloatValue) {
    const toml_value value = toml_value::make_float(3.14);
    EXPECT_EQ(value.kind(), toml_kind::floating);
    EXPECT_TRUE(value.is_float());
    EXPECT_DOUBLE_EQ(value.as_float().get_value(), 3.14);
    EXPECT_EQ(value.to_string(), "3.14");
    EXPECT_EQ(toml_value::make_float(2.0).to_string(), "2.0");
    EXPECT_EQ(toml_value::make_float(-0.5).to_string(), "-0.5");
}

TEST_F(TomlValueTest, StringBasicValue) {
    const toml_value value = toml_value::make_string("hello");
    EXPECT_EQ(value.kind(), toml_kind::string);
    EXPECT_TRUE(value.is_string());
    EXPECT_EQ(value.as_string().get_value(), "hello");
    EXPECT_EQ(value.as_string().get_string_type(), toml_string::Basic);
    EXPECT_EQ(value.element_count(), 5u);
    EXPECT_EQ(value.to_string(), "\"hello\"");
}

TEST_F(TomlValueTest, StringInlineAndLong) {
    toml_document doc;
    const toml_value inlined = doc.make_string_value("short");
    EXPECT_EQ(inlined.as_string().get_value(), "short");

    const char* const text = "a string longer than fourteen bytes";
    const toml_value borrowed = toml_value::make_string(text);
    EXPECT_EQ(borrowed.as_string().data(), text);
    EXPECT_EQ(borrowed.as_string().size(), 35u);

    const toml_value copied = doc.make_string_value(text);
    EXPECT_NE(copied.as_string().data(), text);
    EXPECT_EQ(copied.as_string().get_value(), text);
}

TEST_F(TomlValueTest, StringTypes) {
    const toml_value basic = toml_value::make_string("basic", toml_basic_string);
    const toml_value literal = toml_value::make_string("literal", toml_literal_string);
    const toml_value multi_basic = toml_value::make_string("multi_basic", toml_multi_basic_string);
    const toml_value multi_literal = toml_value::make_string("multi_literal", toml_multi_literal_string);

    EXPECT_EQ(basic.as_string().get_string_type(), toml_string::Basic);
    EXPECT_EQ(literal.as_string().get_string_type(), toml_string::Literal);
    EXPECT_EQ(multi_basic.as_string().get_string_type(), toml_string::MultiBasic);
    EXPECT_EQ(multi_literal.as_string().get_string_type(), toml_string::MultiLiteral);

    EXPECT_EQ(basic.to_string(), "\"basic\"");
    EXPECT_EQ(literal.to_string(), "'literal'");
    EXPECT_EQ(multi_basic.to_string(), "\"\"\"multi_basic\"\"\"");
    EXPECT_EQ(multi_literal.to_string(), "'''multi_literal'''");
}

TEST_F(TomlValueTest, DatetimeOffsetDateTime) {
    const toml_value value = toml_value::make_datetime(datetime(1979, 5, 27, 7, 32, 0, 0), toml_offset_datetime);
    EXPECT_EQ(value.kind(), toml_kind::datetime);
    EXPECT_TRUE(value.is_datetime());
    EXPECT_EQ(value.as_datetime().get_datetime_type(), toml_datetime::OffsetDateTime);
    EXPECT_EQ(value.as_datetime().get_string_value(), "1979-05-27T07:32:00Z");
    EXPECT_EQ(value.to_string(), "1979-05-27T07:32:00Z");
}

TEST_F(TomlValueTest, DatetimeLocalDateTime) {
    toml_document doc;
    const toml_value value = doc.make_datetime_value("1979-05-27T07:32:00", toml_local_datetime);
    EXPECT_EQ(value.as_datetime().get_datetime_type(), toml_datetime::LocalDateTime);
    EXPECT_EQ(value.as_datetime().get_string_value(), "1979-05-27T07:32:00");
    EXPECT_EQ(value.as_datetime().get_value().year().count(), 1979);
    EXPECT_EQ(value.as_datetime().get_value().minute().count(), 32);
}

TEST_F(TomlValueTest, DatetimeLocalDate) {
    toml_document doc;
    const toml_value value = doc.make_datetime_value("1979-05-27", toml_local_date);
    EXPECT_EQ(value.as_datetime().get_datetime_type(), toml_datetime::LocalDate);
    EXPECT_EQ(value.as_datetime().get_string_value(), "1979-05-27");
    EXPECT_TRUE(value.as_datetime().get_value().is_valid());
}

TEST_F(TomlValueTest, DatetimeLocalTime) {
    toml_document doc;
    const toml_value value = doc.make_datetime_value("07:32:00", toml_local_time);
    EXPECT_EQ(value.as_datetime().get_datetime_type(), toml_datetime::LocalTime);
    EXPECT_EQ(value.as_datetime().get_string_value(), "07:32:00");
}

TEST_F(TomlValueTest, DatetimeOffsetRoundTrip) {
    toml_document doc;
    const toml_value value = doc.make_datetime_value("1979-05-27T00:32:00-07:00", toml_offset_datetime);
    EXPECT_EQ(value.as_datetime().get_value().offset_second().count(), -7 * 3600);
    EXPECT_EQ(value.as_datetime().get_string_value(), "1979-05-27T00:32:00-07:00");
}

TEST_F(TomlValueTest, ArrayAddAndGetElement) {
    toml_document doc;
    toml_array_mut array = doc.make_array();
    array.add_element(toml_value::make_integer(1));
    array.add_element(toml_value::make_integer(2));
    array.add_element(toml_value::make_string("three"));

    ASSERT_EQ(doc->as_array().size(), 3u);
    EXPECT_EQ(doc->as_array().get_element(0)->as_integer().get_value(), 1);
    EXPECT_EQ(doc->as_array().get_element(1)->as_integer().get_value(), 2);
    EXPECT_EQ(doc->as_array().get_element(2)->as_string().get_value(), "three");
    EXPECT_EQ(doc->as_array().get_element(3), nullptr);
    EXPECT_FALSE(doc->as_array().empty());
}

TEST_F(TomlValueTest, ArrayIteration) {
    toml_document doc;
    toml_array_mut array = doc.make_array();
    for (int i = 0; i < 5; ++i) {
        array.add_element(toml_value::make_integer(i));
    }
    int64_t sum = 0;
    size_t count = 0;
    for (const toml_value& element: doc->as_array().get_elements()) {
        sum += element.as_integer().get_value();
        ++count;
    }
    EXPECT_EQ(count, 5u);
    EXPECT_EQ(sum, 10);
}

TEST_F(TomlValueTest, EmptyArrayAndTable) {
    toml_document doc;
    doc.make_array();
    EXPECT_TRUE(doc->as_array().empty());
    EXPECT_EQ(doc->to_string(), "[]");
    EXPECT_EQ(doc->to_document(), "[]");

    doc.make_table();
    EXPECT_TRUE(doc->as_table().empty());
    EXPECT_EQ(doc->to_string(), "{}");
    EXPECT_EQ(doc->to_document(), "");
}

TEST_F(TomlValueTest, TableAddAndGetMember) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("key1", doc.make_string_value("value1"));
    table.add_member("key2", toml_value::make_integer(42));

    const toml_value* member1 = doc->as_table().get_member("key1");
    ASSERT_NE(member1, nullptr);
    EXPECT_TRUE(member1->is_string());
    EXPECT_EQ(member1->as_string().get_value(), "value1");

    const toml_value* member2 = doc->as_table().get_member("key2");
    ASSERT_NE(member2, nullptr);
    EXPECT_TRUE(member2->is_integer());
    EXPECT_EQ(member2->as_integer().get_value(), 42);
    EXPECT_EQ(doc->as_table().get_member("nonexistent"), nullptr);
    EXPECT_TRUE(doc->as_table().has_member("key1"));
    EXPECT_FALSE(doc->as_table().has_member("missing"));
}

TEST_F(TomlValueTest, TableKeyOverloads) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("key", toml_value::make_boolean(true));

    const string key("key");
    EXPECT_NE(doc->as_table().get_member(key), nullptr);
    EXPECT_NE(doc->as_table().get_member("key"), nullptr);
    EXPECT_NE(doc->as_table().get_member(string_view("key")), nullptr);
    EXPECT_EQ(doc->as_table().get_member(string("other")), nullptr);
    EXPECT_TRUE(doc->as_table().has_member(key));
    EXPECT_FALSE(doc->as_table().has_member(string("other")));
}

TEST_F(TomlValueTest, TableInsertionOrder) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("first", toml_value::make_integer(1));
    table.add_member("second", toml_value::make_integer(2));
    table.add_member("third", toml_value::make_integer(3));

    const toml_table view = doc->as_table();
    ASSERT_EQ(view.size(), 3u);
    auto it = view.begin();
    EXPECT_EQ(it->key(), "first");
    ++it;
    EXPECT_EQ(it->key(), "second");
    ++it;
    EXPECT_EQ(it->key(), "third");
}

TEST_F(TomlValueTest, TableInlineFlag) {
    toml_document doc;
    toml_table_mut standard = doc.make_table();
    EXPECT_FALSE(doc->as_table().is_inline());

    toml_table_mut inlined = doc.new_table(true);
    EXPECT_TRUE(inlined.as_table().is_inline());
    EXPECT_FALSE(standard.as_table().is_inline());
}

TEST_F(TomlValueTest, TableLargeMemberLookup) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    for (int i = 0; i < 600; ++i) {
        table.add_member(string("key") + to_string(i), toml_value::make_integer(i));
    }
    ASSERT_EQ(doc->as_table().size(), 600u);
    for (int i = 0; i < 600; ++i) {
        const toml_value* value = doc->as_table().get_member(string("key") + to_string(i));
        ASSERT_NE(value, nullptr);
        EXPECT_EQ(value->as_integer().get_value(), i);
    }
    EXPECT_EQ(doc->as_table().get_member("key600"), nullptr);
    EXPECT_EQ(doc->as_table().get_member("key1x"), nullptr);
}

TEST_F(TomlValueTest, InlineKeyAndArenaKey) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("short", toml_value::make_integer(1));
    table.add_member("a_key_longer_than_eight_bytes", toml_value::make_integer(2));

    const toml_table view = doc->as_table();
    auto it = view.begin();
    EXPECT_TRUE(it->key_inlined());
    EXPECT_EQ(it->key(), "short");
    ++it;
    EXPECT_FALSE(it->key_inlined());
    EXPECT_EQ(it->key(), "a_key_longer_than_eight_bytes");
    EXPECT_NE(view.get_member("a_key_longer_than_eight_bytes"), nullptr);
}

TEST_F(TomlValueTest, KeyPrefixFiltersLookups) {
    toml_member member;
    member.assign_key("hash");
    EXPECT_EQ(member.key_prefix, toml_member::prefix_of("hash"));
    EXPECT_NE(member.key_prefix, toml_member::prefix_of("hasj"));
    EXPECT_FALSE(member.key_equal(toml_member::prefix_of("hasj"), "hasj"));
    EXPECT_TRUE(member.key_equal(toml_member::prefix_of("hash"), "hash"));

    toml_member short_key;
    short_key.assign_key("ab");
    EXPECT_EQ(short_key.key_prefix, toml_member::prefix_of("ab"));
    EXPECT_TRUE(short_key.key_equal(toml_member::prefix_of("ab"), "ab"));
    EXPECT_FALSE(short_key.key_equal(toml_member::prefix_of("ab_"), "ab_"));

    toml_member long_key;
    long_key.assign_key("a-longer-key");
    EXPECT_FALSE(long_key.key_inlined());
    EXPECT_TRUE(long_key.key_equal(toml_member::prefix_of("a-longer-key"), "a-longer-key"));
    EXPECT_FALSE(long_key.key_equal(toml_member::prefix_of("a-longer-kez"), "a-longer-kez"));
}

TEST_F(TomlValueTest, ContainerReserve) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    doc.table_reserve(doc.root(), 8);
    for (int i = 0; i < 8; ++i) {
        table.add_member(string("key") + to_string(i), toml_value::make_integer(i));
    }
    EXPECT_EQ(table.size(), 8u);
    table.add_member("extra", toml_value::make_integer(99));
    EXPECT_EQ(doc->as_table().get_member("extra")->as_integer().get_value(), 99);
    EXPECT_EQ(doc->as_table().get_member("key7")->as_integer().get_value(), 7);

    doc.make_array();
    doc.array_reserve(doc.root(), 4);
    for (int i = 0; i < 6; ++i) {
        doc.array_append(doc.root(), toml_value::make_integer(i));
    }
    EXPECT_EQ(doc->as_array().size(), 6u);
    EXPECT_EQ(doc->as_array().get_element(5)->as_integer().get_value(), 5);

    doc.table_reserve(doc.root(), 0);
    doc.array_reserve(doc.root(), 70000);
}

TEST_F(TomlValueTest, ValueTypePredicates) {
    toml_document doc;
    const toml_value boolean = toml_value::make_boolean(true);
    const toml_value integer = toml_value::make_integer(0);
    const toml_value floating = toml_value::make_float(0.0);
    const toml_value string_value = doc.make_string_value("");
    const toml_value datetime_value = doc.make_datetime_value("1979-05-27", toml_local_date);
    const toml_value array_value = doc.new_array().to_value();
    const toml_value table_value = doc.new_table().to_value();

    EXPECT_TRUE(boolean.is_boolean());
    EXPECT_TRUE(integer.is_integer());
    EXPECT_TRUE(floating.is_float());
    EXPECT_TRUE(string_value.is_string());
    EXPECT_TRUE(datetime_value.is_datetime());
    EXPECT_TRUE(array_value.is_array());
    EXPECT_TRUE(table_value.is_table());

    EXPECT_FALSE(boolean.is_integer());
    EXPECT_FALSE(integer.is_boolean());
    EXPECT_FALSE(floating.is_integer());
    EXPECT_FALSE(string_value.is_table());
    EXPECT_FALSE(datetime_value.is_string());
    EXPECT_FALSE(array_value.is_table());
    EXPECT_FALSE(table_value.is_array());
}

TEST_F(TomlValueTest, StringEscapedToString) {
    toml_document doc;
    EXPECT_EQ(doc.make_string_value("a\"b\\c\nd\te").to_string(), "\"a\\\"b\\\\c\\nd\\te\"");
    const char raw[] = {'a', char(0x01), '\0'};
    EXPECT_EQ(doc.make_string_value(string_view(raw, 2)).to_string(), "\"a\\u0001\"");
}

TEST_F(TomlValueTest, StringQuotingFallbacks) {
    toml_document doc;
    EXPECT_EQ(doc.make_string_value("it's", toml_literal_string).to_string(), "\"it's\"");
    EXPECT_EQ(doc.make_string_value("a'''b", toml_multi_literal_string).to_string(), "\"a'''b\"");
    EXPECT_EQ(doc.make_string_value("say \"hi\"", toml_multi_basic_string).to_string(), "\"\"\"say \\\"hi\\\"\"\"\"");
}

TEST_F(TomlValueTest, KeyQuoting) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("plain-key_1", toml_value::make_integer(1));
    table.add_member("needs space", toml_value::make_integer(2));

    EXPECT_EQ(doc->to_string(), "{ plain-key_1 = 1, \"needs space\" = 2 }");
}

TEST_F(TomlValueTest, ToStringArray) {
    toml_document doc;
    toml_array_mut array = doc.make_array();
    array.add_element(toml_value::make_integer(1));
    array.add_element(toml_value::make_string("two"));
    array.add_element(toml_value::make_boolean(true));
    EXPECT_EQ(doc->to_string(), "[1, \"two\", true]");
}

TEST_F(TomlValueTest, ToStringInlineAndStandardTable) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("key", toml_value::make_integer(42));
    EXPECT_EQ(doc->to_string(), "{ key = 42 }");

    toml_table_mut inlined = doc.new_table(true);
    inlined.add_member("key", toml_value::make_integer(42));
    EXPECT_EQ(inlined.to_value().to_string(), "{ key = 42 }");
}

TEST_F(TomlValueTest, ToDocument) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("title", doc.make_string_value("Example"));
    table.add_member("enabled", toml_value::make_boolean(true));
    table.add_member("ports", doc.new_array().to_value());

    EXPECT_EQ(doc->to_document(), "title = \"Example\"\nenabled = true\nports = []\n");
}

TEST_F(TomlValueTest, ToDocumentNestedTables) {
    toml_document doc;
    toml_table_mut root = doc.make_table();
    root.add_member("title", doc.make_string_value("Example"));

    toml_value* database = doc.new_container(true);
    doc.table_append(*database, "host", doc.make_string_value("localhost"));
    doc.table_append(*database, "port", toml_value::make_integer(5432));
    root.add_member("database", *database);

    toml_value* servers = doc.new_container(false);
    toml_value* alpha = doc.new_container(true);
    doc.table_append(*alpha, "ip", doc.make_string_value("10.0.0.1"));
    doc.array_append(*servers, *alpha);
    root.add_member("servers", *servers);

    const string text = doc->to_document();
    EXPECT_NE(text.find("title = \"Example\""), string::npos);
    EXPECT_NE(text.find("[database]"), string::npos);
    EXPECT_NE(text.find("host = \"localhost\""), string::npos);
    EXPECT_NE(text.find("[[servers]]"), string::npos);
    EXPECT_NE(text.find("ip = \"10.0.0.1\""), string::npos);
}

TEST_F(TomlValueTest, DocumentMoveConstructor) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("key", toml_value::make_integer(7));

    toml_document moved(move(doc));
    ASSERT_NE(moved->as_table().get_member("key"), nullptr);
    EXPECT_EQ(moved->as_table().get_member("key")->as_integer().get_value(), 7);
}

TEST_F(TomlValueTest, DocumentMoveAssignment) {
    toml_document doc;
    doc.make_table().add_member("key", toml_value::make_integer(7));

    toml_document other;
    other = move(doc);
    ASSERT_NE(other->as_table().get_member("key"), nullptr);
    EXPECT_EQ(other->as_table().get_member("key")->as_integer().get_value(), 7);
}

TEST_F(TomlValueTest, DocumentBoolAndEmpty) {
    toml_document doc;
    EXPECT_FALSE(static_cast<bool>(doc));
    doc.make_table();
    EXPECT_TRUE(static_cast<bool>(doc));
    EXPECT_TRUE(doc.empty());
    doc.make_table().add_member("key", toml_value::make_integer(1));
    EXPECT_FALSE(doc.empty());
}


TEST_F(TomlValueTest, WrongKindViewsAreEmpty) {
    toml_document doc;
    const toml_value integer = toml_value::make_integer(7);
    EXPECT_EQ(integer.as_array().size(), 0u);
    EXPECT_TRUE(integer.as_table().empty());
    EXPECT_EQ(integer.as_table().get_member("x"), nullptr);

    const toml_value table = doc.new_table().to_value();
    EXPECT_EQ(table.as_array().size(), 0u);
    EXPECT_EQ(table.as_table().size(), 0u);
}

TEST_F(TomlValueTest, SpecialFloatRoundTrip) {
    toml_document doc;
    const double values[] = {to_float64("inf"), to_float64("-inf"), to_float64("nan")};
    const char* const names[] = {"positive", "negative", "nan"};
    toml_table_mut table = doc.make_table();
    for (size_t i = 0; i < 3; ++i) {
        table.add_member(names[i], toml_value::make_float(values[i]));
    }
    EXPECT_EQ(doc->to_document(), "positive = inf\nnegative = -inf\nnan = nan\n");

    const string text = doc->to_document();
    const toml_document parsed = toml_parser{string_view(text.data(), text.size())}.parse();
    const toml_table parsed_table = parsed->as_table();
    EXPECT_TRUE(is_infinity(parsed_table.get_member("positive")->as_float().get_value()));
    EXPECT_TRUE(is_infinity(parsed_table.get_member("negative")->as_float().get_value()));
    EXPECT_LT(parsed_table.get_member("negative")->as_float().get_value(), 0.0);
    EXPECT_TRUE(is_nan(parsed_table.get_member("nan")->as_float().get_value()));
}

TEST_F(TomlValueTest, InlineRootTable) {
    toml_document doc;
    doc.make_table(true);
    doc.table_append(doc.root(), "key", toml_value::make_integer(1));
    EXPECT_TRUE(doc->as_table().is_inline());
    EXPECT_EQ(doc->to_string(), "{ key = 1 }");
    EXPECT_EQ(doc->to_document(), "{ key = 1 }");
}

TEST_F(TomlValueTest, DateOnlyTableSerialization) {
    toml_document doc;
    toml_table_mut table = doc.make_table();
    table.add_member("dob", doc.make_datetime_value("1979-05-27", toml_local_date));
    table.add_member("time", doc.make_datetime_value("07:32:00", toml_local_time));
    EXPECT_EQ(doc->to_document(), "dob = 1979-05-27\ntime = 07:32:00\n");
}
