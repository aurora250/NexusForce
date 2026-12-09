#include <NeForce/core/file/json/json_parser.hpp>
#include <NeForce/core/string/format.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    string int_text(const int value) { return format("{0}", value); }
} // namespace


class JsonValueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(JsonValueTest, ValueLayoutIsCompact) {
    EXPECT_EQ(sizeof(json_value), 16u);
    EXPECT_EQ(sizeof(json_member), 32u);
}

TEST_F(JsonValueTest, JsonNullType) {
    const json_value value = json_value::make_null();
    EXPECT_EQ(value.kind(), json_kind::null_);
    EXPECT_TRUE(value.is_null());
    EXPECT_FALSE(value.is_bool());
    EXPECT_FALSE(value.is_number());
    EXPECT_FALSE(value.is_string());
    EXPECT_FALSE(value.is_object());
    EXPECT_FALSE(value.is_array());
}

TEST_F(JsonValueTest, JsonNullToString) { EXPECT_EQ(json_value::make_null().to_string(), "null"); }

TEST_F(JsonValueTest, JsonBoolType) {
    const json_value true_value = json_value::make_bool(true);
    const json_value false_value = json_value::make_bool(false);

    EXPECT_EQ(true_value.kind(), json_kind::boolean);
    EXPECT_TRUE(true_value.is_bool());
    EXPECT_FALSE(true_value.is_null());
    EXPECT_FALSE(true_value.is_number());
    EXPECT_TRUE(true_value.as_bool().get_value());
    EXPECT_FALSE(false_value.as_bool().get_value());
    EXPECT_EQ(true_value.to_string(), "true");
    EXPECT_EQ(false_value.to_string(), "false");
}

TEST_F(JsonValueTest, JsonNumberType) {
    const json_value integer = json_value::make_integer(42);
    const json_value real = json_value::make_real(3.14);

    EXPECT_EQ(integer.kind(), json_kind::integer);
    EXPECT_TRUE(integer.is_number());
    EXPECT_FALSE(integer.is_null());
    EXPECT_FALSE(integer.is_bool());
    EXPECT_FALSE(integer.is_string());
    EXPECT_EQ(integer.as_number().as_integer(), 42);
    EXPECT_TRUE(integer.as_number().is_integral());

    EXPECT_EQ(real.kind(), json_kind::real);
    EXPECT_DOUBLE_EQ(real.as_number().get_value(), 3.14);
    EXPECT_FALSE(real.as_number().is_integral());
}

TEST_F(JsonValueTest, JsonUintegerExact) {
    const uint64_t big = 18446744073709551615ULL;
    const json_value value = json_value::make_uinteger(big);
    EXPECT_EQ(value.kind(), json_kind::uinteger);
    EXPECT_EQ(value.as_number().as_uinteger(), big);
    EXPECT_EQ(value.to_string(), "18446744073709551615");
}

TEST_F(JsonValueTest, JsonStringType) {
    const char* literal = "hello";
    const json_value value = json_value::make_string(literal);

    EXPECT_EQ(value.kind(), json_kind::string);
    EXPECT_TRUE(value.is_string());
    EXPECT_EQ(value.as_string().get_value(), "hello");
    EXPECT_EQ(value.as_string().data(), literal);
    EXPECT_EQ(value.to_string(), "\"hello\"");
}

TEST_F(JsonValueTest, JsonIntegerToString) {
    EXPECT_EQ(json_value::make_integer(42).to_string(), "42");
    EXPECT_EQ(json_value::make_integer(-9223372036854775807LL).to_string(), "-9223372036854775807");
    EXPECT_EQ(json_value::make_integer(-9223372036854775807LL - 1).to_string(), "-9223372036854775808");
}

TEST_F(JsonValueTest, JsonStringElementCount) {
    const json_value borrowed = json_value::make_string("borrowed text");
    EXPECT_EQ(borrowed.element_count(), 13u);
    EXPECT_EQ(borrowed.as_string().size(), 13u);

    json_document doc;
    const json_value inlined = doc.make_string_value(string_view("inlined"));
    EXPECT_EQ(inlined.element_count(), 7u);
    EXPECT_EQ(inlined.as_string().size(), 7u);
    EXPECT_EQ(inlined.to_string(), "\"inlined\"");
}

TEST_F(JsonValueTest, JsonRealToString) {
    json_document doc;
    doc.root() = json_value::make_real(3.14);
    EXPECT_EQ(doc->to_string(), "3.14");

    doc.root() = json_value::make_real(0.5);
    EXPECT_EQ(doc->to_string(), "0.5");

    doc.root() = json_value::make_real(-1.5);
    EXPECT_EQ(doc->to_string(), "-1.5");

    doc.root() = json_value::make_real(2.0);
    EXPECT_EQ(doc->to_string(), "2.0");

    doc.root() = json_value::make_real(0.0);
    EXPECT_EQ(doc->to_string(), "0.0");
}

TEST_F(JsonValueTest, JsonRealRoundTrip) {
    const double values[] = {3.14, 0.5, -1.5, 2.0, 1234.5, 0.1, 1e-7, -7.25e-9, 9007199254740992.0, 1e22};
    for (const double value: values) {
        json_document doc;
        doc.root() = json_value::make_real(value);
        const string text = doc->to_string();
        const json_document parsed = json_parser{string_view(text.data(), text.size())}.parse();
        EXPECT_EQ(parsed->kind(), json_kind::real) << text.data();
        EXPECT_TRUE(parsed->as_number().get_value() == value) << text.data();
    }
}

TEST_F(JsonValueTest, JsonRealExtremeExponentRoundTrip) {
    const double values[] = {1e30, 1e-30, 1.7976931348623157e308, 2.2250738585072014e-308, 4.9406564584124654e-324};
    for (const double value: values) {
        json_document doc;
        doc.root() = json_value::make_real(value);
        const string text = doc->to_string();
        const json_document parsed = json_parser{string_view(text.data(), text.size())}.parse();
        const double back = parsed->as_number().get_value();
        uint64_t expected = 0;
        uint64_t actual = 0;
        memory_copy(&expected, &value, sizeof(expected));
        memory_copy(&actual, &back, sizeof(actual));
        EXPECT_EQ(actual, expected) << text.data();
    }
}

TEST_F(JsonValueTest, JsonStringEscapedToString) {
    const json_value value = json_value::make_string("a\"b\\c\nd\te");
    EXPECT_EQ(value.to_string(), "\"a\\\"b\\\\c\\nd\\te\"");
}

TEST_F(JsonValueTest, JsonStringControlCharacterToString) {
    const char raw[] = {'a', char(0x01), '\0'};
    const json_value value = json_value::make_string(string_view(raw, 2));
    EXPECT_EQ(value.to_string(), "\"a\\u0001\"");
}

TEST_F(JsonValueTest, JsonObjectAndArrayKind) {
    json_document doc;
    const json_value* node = doc.new_container(true);
    EXPECT_TRUE(node->is_object());
    EXPECT_EQ(node->element_count(), 0u);
    EXPECT_EQ(node->to_string(), "{}");

    const json_value* elements = doc.new_container(false);
    EXPECT_TRUE(elements->is_array());
    EXPECT_EQ(elements->to_string(), "[]");
}

TEST_F(JsonValueTest, JsonNumberViewMissingValue) {
    const json_number value = json_value::make_integer(7).as_number();
    EXPECT_EQ(value.as_integer(), 7);
    EXPECT_DOUBLE_EQ(value.get_value(), 7.0);
}

class JsonObjectTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(JsonObjectTest, AddAndGetMember) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("name", json_value::make_string("nexus"));
    object.add_member("id", json_value::make_integer(42));

    ASSERT_EQ(doc->as_object().size(), 2u);
    ASSERT_NE(doc->as_object().get_member("name"), nullptr);
    EXPECT_EQ(doc->as_object().get_member("name")->as_string().get_value(), "nexus");
    EXPECT_EQ(doc->as_object().get_member("id")->as_number().as_integer(), 42);
    EXPECT_EQ(doc->as_object().get_member("missing"), nullptr);
}

TEST_F(JsonObjectTest, GetMemberKeyOverloads) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("key", json_value::make_bool(true));

    const json_object view = doc->as_object();
    const string key("key");
    EXPECT_NE(view.get_member(key), nullptr);
    EXPECT_NE(view.get_member("key"), nullptr);
    EXPECT_NE(view.get_member(string_view("key")), nullptr);
    EXPECT_EQ(view.get_member(string("other")), nullptr);
}

TEST_F(JsonObjectTest, GetMembersIteration) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("a", json_value::make_integer(1));
    object.add_member("b", json_value::make_integer(2));
    object.add_member("c", json_value::make_integer(3));

    int64_t sum = 0;
    size_t count = 0;
    for (const json_member& member: doc->as_object().get_members()) {
        sum += member.value.as_number().as_integer();
        ++count;
        EXPECT_FALSE(member.key().empty());
    }
    EXPECT_EQ(count, 3u);
    EXPECT_EQ(sum, 6);
}

TEST_F(JsonObjectTest, InsertionOrderPreserved) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("first", json_value::make_integer(1));
    object.add_member("second", json_value::make_integer(2));

    auto it = doc->as_object().begin();
    EXPECT_EQ(it->key(), "first");
    ++it;
    EXPECT_EQ(it->key(), "second");
}

TEST_F(JsonObjectTest, InlineKeyAndArenaKey) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("short", json_value::make_integer(1));
    object.add_member("a_key_longer_than_eight_bytes", json_value::make_integer(2));

    const json_object view = doc->as_object();
    auto it = view.begin();
    EXPECT_TRUE(it->key_inlined());
    EXPECT_EQ(it->key(), "short");
    ++it;
    EXPECT_FALSE(it->key_inlined());
    EXPECT_EQ(it->key(), "a_key_longer_than_eight_bytes");
    EXPECT_NE(view.get_member("a_key_longer_than_eight_bytes"), nullptr);
}

TEST_F(JsonObjectTest, LargeMemberLookup) {
    json_document doc;
    json_object_mut object = doc.make_object();
    for (int i = 0; i < 600; ++i) {
        object.add_member(string("key") + int_text(i), json_value::make_integer(i));
    }
    ASSERT_EQ(doc->as_object().size(), 600u);

    for (int i = 0; i < 600; ++i) {
        const json_value* value = doc->as_object().get_member(string("key") + int_text(i));
        ASSERT_NE(value, nullptr);
        EXPECT_EQ(value->as_number().as_integer(), i);
    }
    EXPECT_EQ(doc->as_object().get_member("key600"), nullptr);
}

TEST_F(JsonObjectTest, KeyPrefixFiltersLookups) {
    const json_member member = [] {
        json_member result;
        result.assign_key("hash");
        return result;
    }();
    EXPECT_EQ(member.key_prefix, json_member::prefix_of("hash"));
    EXPECT_NE(member.key_prefix, json_member::prefix_of("hasj"));
    EXPECT_FALSE(member.key_equal(json_member::prefix_of("hasj"), "hasj"));
    EXPECT_TRUE(member.key_equal(json_member::prefix_of("hash"), "hash"));

    json_member short_key;
    short_key.assign_key("ab");
    EXPECT_EQ(short_key.key_prefix, json_member::prefix_of("ab"));
    EXPECT_TRUE(short_key.key_equal(json_member::prefix_of("ab"), "ab"));
    EXPECT_FALSE(short_key.key_equal(json_member::prefix_of("ab_"), "ab_"));

    json_member long_key;
    long_key.assign_key("a-longer-key");
    EXPECT_FALSE(long_key.key_inlined());
    EXPECT_TRUE(long_key.key_equal(json_member::prefix_of("a-longer-key"), "a-longer-key"));
    EXPECT_FALSE(long_key.key_equal(json_member::prefix_of("a-longer-kez"), "a-longer-kez"));
}

TEST_F(JsonObjectTest, ReservePreallocatesMembers) {
    json_document doc;
    json_object_mut object = doc.make_object();
    doc.object_reserve(doc.root(), 8);
    for (int i = 0; i < 8; ++i) {
        object.add_member(string("key") + int_text(i), json_value::make_integer(i));
    }
    EXPECT_EQ(object.size(), 8u);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(object.as_object().get_member(string("key") + int_text(i))->as_number().as_integer(), i);
    }

    object.add_member("extra", json_value::make_integer(99));
    EXPECT_EQ(object.size(), 9u);
    EXPECT_EQ(object.as_object().get_member("extra")->as_number().as_integer(), 99);
    EXPECT_EQ(object.as_object().get_member("key7")->as_number().as_integer(), 7);
    EXPECT_EQ(doc.root().element_count(), 9u);
}

TEST_F(JsonObjectTest, ReserveIgnoresUnsupportedCounts) {
    json_document doc;
    json_object_mut object = doc.make_object();
    doc.object_reserve(doc.root(), 0);
    doc.object_reserve(doc.root(), 70000);
    object.add_member("a", json_value::make_integer(1));
    doc.object_reserve(doc.root(), 4);
    object.add_member("b", json_value::make_integer(2));
    EXPECT_EQ(object.size(), 2u);
    EXPECT_EQ(doc.root().to_string(), R"({"a":1,"b":2})");
}

TEST_F(JsonObjectTest, ObjectToString) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("id", json_value::make_integer(1));
    object.add_member("name", json_value::make_string("nexus"));

    EXPECT_EQ(doc->to_string(), "{\"id\":1,\"name\":\"nexus\"}");
}

TEST_F(JsonObjectTest, NestedObject) {
    json_document doc;
    json_object_mut root = doc.make_object();
    json_object_mut inner = doc.new_object();
    inner.add_member("leaf", json_value::make_bool(true));
    root.add_member("inner", inner.to_value());

    EXPECT_EQ(doc->to_string(), "{\"inner\":{\"leaf\":true}}");
    EXPECT_TRUE(doc->as_object().get_member("inner")->as_object().get_member("leaf")->as_bool().get_value());
}

TEST_F(JsonObjectTest, DocumentMoveConstructor) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("key", json_value::make_integer(7));

    json_document moved(move(doc));
    ASSERT_NE(moved->as_object().get_member("key"), nullptr);
    EXPECT_EQ(moved->as_object().get_member("key")->as_number().as_integer(), 7);
}

TEST_F(JsonObjectTest, DocumentMoveAssignment) {
    json_document doc;
    doc.make_object().add_member("key", json_value::make_integer(7));

    json_document other;
    other = move(doc);
    ASSERT_NE(other->as_object().get_member("key"), nullptr);
    EXPECT_EQ(other->as_object().get_member("key")->as_number().as_integer(), 7);
}

class JsonArrayTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(JsonArrayTest, AddAndGetElement) {
    json_document doc;
    json_array_mut array = doc.make_array();
    array.add_element(json_value::make_integer(1));
    array.add_element(json_value::make_string("two"));
    array.add_element(json_value::make_bool(false));

    ASSERT_EQ(doc->as_array().size(), 3u);
    EXPECT_EQ(doc->as_array().get_element(0)->as_number().as_integer(), 1);
    EXPECT_EQ(doc->as_array().get_element(1)->as_string().get_value(), "two");
    EXPECT_FALSE(doc->as_array().get_element(2)->as_bool().get_value());
    EXPECT_EQ(doc->as_array().get_element(3), nullptr);
}

TEST_F(JsonArrayTest, GetElementsIteration) {
    json_document doc;
    json_array_mut array = doc.make_array();
    for (int i = 0; i < 5; ++i) {
        array.add_element(json_value::make_integer(i));
    }

    int64_t sum = 0;
    for (const json_value& element: doc->as_array().get_elements()) {
        sum += element.as_number().as_integer();
    }
    EXPECT_EQ(sum, 10);
}

TEST_F(JsonArrayTest, LargeArrayGrowth) {
    json_document doc;
    json_array_mut array = doc.make_array();
    for (int i = 0; i < 1000; ++i) {
        array.add_element(json_value::make_integer(i));
    }
    ASSERT_EQ(doc->as_array().size(), 1000u);
    EXPECT_EQ(doc->as_array().get_element(0)->as_number().as_integer(), 0);
    EXPECT_EQ(doc->as_array().get_element(511)->as_number().as_integer(), 511);
    EXPECT_EQ(doc->as_array().get_element(999)->as_number().as_integer(), 999);
}

TEST_F(JsonArrayTest, ReservePreallocatesElements) {
    json_document doc;
    json_array_mut array = doc.make_array();
    doc.array_reserve(doc.root(), 5);
    for (int i = 0; i < 9; ++i) {
        array.add_element(json_value::make_integer(i));
    }
    EXPECT_EQ(array.size(), 9u);
    EXPECT_EQ(doc.root().to_string(), "[0,1,2,3,4,5,6,7,8]");
    EXPECT_EQ(doc.root().element_count(), 9u);
}

TEST_F(JsonArrayTest, ArrayToString) {
    json_document doc;
    json_array_mut array = doc.make_array();
    array.add_element(json_value::make_integer(1));
    array.add_element(json_value::make_integer(2));

    EXPECT_EQ(doc->to_string(), "[1,2]");
}

TEST_F(JsonArrayTest, NestedArray) {
    json_document doc;
    json_array_mut root = doc.make_array();
    json_array_mut inner = doc.new_array();
    inner.add_element(json_value::make_integer(1));
    root.add_element(inner.to_value());
    root.add_element(json_value::make_integer(2));

    EXPECT_EQ(doc->to_string(), "[[1],2]");
    EXPECT_EQ(doc->as_array().get_element(0)->as_array().size(), 1u);
}

TEST_F(JsonArrayTest, ArrayOfObjects) {
    json_document doc;
    json_array_mut root = doc.make_array();
    for (int i = 0; i < 3; ++i) {
        json_object_mut object = doc.new_object();
        object.add_member("id", json_value::make_integer(i));
        root.add_element(object.to_value());
    }

    EXPECT_EQ(doc->as_array().size(), 3u);
    for (size_t i = 0; i < 3; ++i) {
        const json_value* element = doc->as_array().get_element(i);
        ASSERT_NE(element, nullptr);
        EXPECT_EQ(element->as_object().get_member("id")->as_number().as_integer(), static_cast<int64_t>(i));
    }
}

class JsonSerializeTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(JsonSerializeTest, ToIndentedString) {
    json_document doc;
    json_object_mut object = doc.make_object();
    object.add_member("id", json_value::make_integer(1));
    object.add_member("name", json_value::make_string("nexus"));

    EXPECT_EQ(doc->to_indented_string(), "{\n  \"id\": 1,\n  \"name\": \"nexus\"\n}");
    EXPECT_EQ(doc->to_indented_string(4), "{\n    \"id\": 1,\n    \"name\": \"nexus\"\n}");
}

TEST_F(JsonSerializeTest, ToIndentedStringArray) {
    json_document doc;
    json_array_mut array = doc.make_array();
    array.add_element(json_value::make_integer(1));
    array.add_element(json_value::make_integer(2));

    EXPECT_EQ(doc->to_indented_string(2), "[\n  1,\n  2\n]");
}

TEST_F(JsonSerializeTest, ToIndentedStringEmptyContainers) {
    json_document object_doc;
    object_doc.make_object();
    EXPECT_EQ(object_doc->to_indented_string(), "{}");

    json_document array_doc;
    array_doc.make_array();
    EXPECT_EQ(array_doc->to_indented_string(), "[]");
}

TEST_F(JsonSerializeTest, ToIndentedStringNested) {
    json_document doc;
    json_object_mut object = doc.make_object();
    json_array_mut array = doc.new_array();
    array.add_element(json_value::make_integer(1));
    object.add_member("list", array.to_value());

    EXPECT_EQ(doc->to_indented_string(2), "{\n  \"list\": [\n    1\n  ]\n}");
}
