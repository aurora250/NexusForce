#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/file/json/json_builder.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class JsonBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(JsonBuilderTest, BuildNull) {
    json_builder builder;
    const json_document result = builder.value(nullptr).build();
    EXPECT_TRUE(result->is_null());
    EXPECT_EQ(result->to_string(), "null");
}

TEST_F(JsonBuilderTest, BuildBool) {
    json_builder true_builder;
    EXPECT_TRUE(true_builder.value(true).build()->as_bool().get_value());

    json_builder false_builder;
    EXPECT_FALSE(false_builder.value(false).build()->as_bool().get_value());
}

TEST_F(JsonBuilderTest, BuildInt) {
    json_builder builder;
    const json_document result = builder.value(42).build();
    EXPECT_EQ(result->kind(), json_kind::integer);
    EXPECT_EQ(result->as_number().as_integer(), 42);
}

TEST_F(JsonBuilderTest, BuildDouble) {
    json_builder builder;
    const json_document result = builder.value(3.14).build();
    EXPECT_EQ(result->kind(), json_kind::real);
    EXPECT_DOUBLE_EQ(result->as_number().get_value(), 3.14);
}

TEST_F(JsonBuilderTest, BuildString) {
    json_builder builder;
    const json_document result = builder.value(string("hello")).build();
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string().get_value(), "hello");
}

TEST_F(JsonBuilderTest, BuildCString) {
    json_builder builder;
    const json_document result = builder.value("hello").build();
    EXPECT_EQ(result->as_string().get_value(), "hello");
}

TEST_F(JsonBuilderTest, BuildStringView) {
    json_builder builder;
    const json_document result = builder.value(string_view("view")).build();
    EXPECT_EQ(result->as_string().get_value(), "view");
}

TEST_F(JsonBuilderTest, BuildStringSurvivesTemporarySource) {
    json_document result;
    {
        const string temporary("a temporary string value");
        json_builder builder;
        result = builder.value(temporary).build();
    }
    EXPECT_EQ(result->as_string().get_value(), "a temporary string value");
}

TEST_F(JsonBuilderTest, BuildEmptyObject) {
    json_builder builder;
    const json_document result = builder.begin_object().end_object().build();
    EXPECT_TRUE(result->is_object());
    EXPECT_EQ(result->to_string(), "{}");
}

TEST_F(JsonBuilderTest, BuildObjectWithMembers) {
    json_builder builder;
    const json_document result =
            builder.begin_object().key("id").value(1).key("name").value("nexus").end_object().build();
    ASSERT_EQ(result->as_object().size(), 2u);
    EXPECT_EQ(result->as_object().get_member("id")->as_number().as_integer(), 1);
    EXPECT_EQ(result->as_object().get_member("name")->as_string().get_value(), "nexus");
}

TEST_F(JsonBuilderTest, BuildEmptyArray) {
    json_builder builder;
    const json_document result = builder.begin_array().end_array().build();
    EXPECT_TRUE(result->is_array());
    EXPECT_EQ(result->to_string(), "[]");
}

TEST_F(JsonBuilderTest, BuildArrayWithElements) {
    json_builder builder;
    const json_document result = builder.begin_array().value(1).value(2).value(3).end_array().build();
    ASSERT_EQ(result->as_array().size(), 3u);
    EXPECT_EQ(result->as_array().get_element(2)->as_number().as_integer(), 3);
}

TEST_F(JsonBuilderTest, BuildNestedObject) {
    json_builder builder;
    const json_document result = builder.begin_object()
                                         .key("outer")
                                         .value_object([](json_builder& inner) { inner.key("inner").value(true); })
                                         .end_object()
                                         .build();
    EXPECT_TRUE(result->as_object().get_member("outer")->as_object().get_member("inner")->as_bool().get_value());
}

TEST_F(JsonBuilderTest, BuildNestedArray) {
    json_builder builder;
    const json_document result = builder.begin_array()
                                         .value_array([](json_builder& inner) { inner.value(1).value(2); })
                                         .value(3)
                                         .end_array()
                                         .build();
    ASSERT_EQ(result->as_array().size(), 2u);
    EXPECT_EQ(result->as_array().get_element(0)->as_array().size(), 2u);
}

TEST_F(JsonBuilderTest, BuildMixedNested) {
    json_builder builder;
    const json_document result = builder.begin_object()
                                         .key("list")
                                         .begin_array()
                                         .begin_object()
                                         .key("k")
                                         .value(1)
                                         .end_object()
                                         .end_array()
                                         .end_object()
                                         .build();
    EXPECT_EQ(result->to_string(), "{\"list\":[{\"k\":1}]}");
}

TEST_F(JsonBuilderTest, BuildUnclosedContainerThrows) {
    json_builder builder;
    builder.begin_object();
    EXPECT_THROW((void) builder.build(), json_exception);
}

TEST_F(JsonBuilderTest, KeyOutsideObjectThrows) {
    json_builder builder;
    builder.begin_array();
    EXPECT_THROW((void) builder.key("k"), json_exception);
}

TEST_F(JsonBuilderTest, EndMismatchThrows) {
    json_builder builder;
    builder.begin_object();
    EXPECT_THROW((void) builder.end_array(), json_exception);
}

TEST_F(JsonBuilderTest, BuildFromContainers) {
    flat_unordered_map<string, string> table;
    table.emplace("host", "localhost");
    table.emplace("port", "8080");
    vector<int32_t> numbers;
    numbers.push_back(1);
    numbers.push_back(2);
    numbers.push_back(3);

    json_builder builder;
    builder.begin_object();
    builder.key("headers").value(table);
    builder.key("list").value(numbers);
    builder.end_object();

    json_document doc = builder.build();
    const json_object root = doc->as_object();
    ASSERT_NE(root.get_member("headers"), nullptr);
    const json_object headers = root.get_member("headers")->as_object();
    EXPECT_EQ(headers.size(), 2u);
    ASSERT_NE(headers.get_member("host"), nullptr);
    EXPECT_EQ(headers.get_member("host")->as_string().get_value(), "localhost");
    ASSERT_NE(headers.get_member("port"), nullptr);
    EXPECT_EQ(headers.get_member("port")->as_string().get_value(), "8080");

    ASSERT_NE(root.get_member("list"), nullptr);
    const json_array list = root.get_member("list")->as_array();
    ASSERT_EQ(list.size(), 3u);
    for (size_t i = 0; i < list.size(); ++i) {
        EXPECT_EQ(list.get_element(i)->as_number().as_integer(), static_cast<int64_t>(i + 1));
    }
}

TEST_F(JsonBuilderTest, BuildLargeArray) {
    json_builder builder;
    builder.begin_array();
    for (int i = 0; i < 500; ++i) {
        builder.value(i);
    }
    const json_document result = builder.end_array().build();
    ASSERT_EQ(result->as_array().size(), 500u);
    EXPECT_EQ(result->as_array().get_element(499)->as_number().as_integer(), 499);
}
