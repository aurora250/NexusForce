#include <NeForce/core/container/flat_unordered_map.hpp>
#include <NeForce/core/file/yaml/yaml_builder.hpp>
#include <NeForce/core/file/yaml/yaml_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class YamlBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(YamlBuilderTest, BuildNull) {
    yaml_builder b;
    b.key("empty").value(nullptr);
    auto result = b.build();

    auto map = result->as_mapping();
    ASSERT_NE(map, nullptr);
    auto* val = map->get_member("empty");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_null());
}

TEST_F(YamlBuilderTest, BuildNullWithKey) {
    yaml_builder b;
    b.key("nothing").value(nullptr);
    auto result = b.build();
    auto* val = result->as_mapping()->get_member("nothing");
    EXPECT_TRUE(val->is_null());
}

TEST_F(YamlBuilderTest, BuildBooleanTrue) {
    yaml_builder b;
    b.key("enabled").value(true);
    auto result = b.build();

    auto map = result->as_mapping();
    auto* val = map->get_member("enabled");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_boolean());
    EXPECT_TRUE(val->as_boolean()->get_value());
}

TEST_F(YamlBuilderTest, BuildBooleanFalse) {
    yaml_builder b;
    b.key("disabled").value(false);
    auto result = b.build();

    auto map = result->as_mapping();
    auto* val = map->get_member("disabled");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_boolean());
    EXPECT_FALSE(val->as_boolean()->get_value());
}

TEST_F(YamlBuilderTest, BuildInteger) {
    yaml_builder b;
    b.key("count").value(static_cast<int64_t>(42));
    auto result = b.build();

    auto map = result->as_mapping();
    auto* val = map->get_member("count");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_integer());
    EXPECT_EQ(val->as_integer()->get_value(), 42);
}

TEST_F(YamlBuilderTest, BuildIntegerNegative) {
    yaml_builder b;
    b.key("neg").value(static_cast<int64_t>(-99));
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("neg");
    EXPECT_EQ(val->as_integer()->get_value(), -99);
}

TEST_F(YamlBuilderTest, BuildIntegerFromInt) {
    yaml_builder b;
    b.key("x").value(100);
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("x");
    EXPECT_TRUE(val->is_integer());
    EXPECT_EQ(val->as_integer()->get_value(), 100);
}

TEST_F(YamlBuilderTest, BuildFloat) {
    yaml_builder b;
    b.key("pi").value(3.14159);
    auto result = b.build();

    auto map = result->as_mapping();
    auto* val = map->get_member("pi");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_float());
    EXPECT_DOUBLE_EQ(val->as_float()->get_value(), 3.14159);
}

TEST_F(YamlBuilderTest, BuildFloatSpecialInf) {
    yaml_builder b;
    b.key("inf").value(numeric_traits<double>::infinity());
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("inf");
    EXPECT_TRUE(val->is_float());
    EXPECT_TRUE(is_infinity(val->as_float()->get_value()));
}

TEST_F(YamlBuilderTest, BuildFloatSpecialNegInf) {
    yaml_builder b;
    b.key("neginf").value(-numeric_traits<double>::infinity());
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("neginf");
    EXPECT_TRUE(val->is_float());
    EXPECT_TRUE(is_infinity(val->as_float()->get_value()));
    EXPECT_LT(val->as_float()->get_value(), 0);
}

TEST_F(YamlBuilderTest, BuildFloatSpecialNaN) {
    yaml_builder b;
    b.key("nan").value(numeric_traits<double>::quiet_nan());
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("nan");
    EXPECT_TRUE(val->is_float());
    EXPECT_TRUE(is_nan(val->as_float()->get_value()));
}

TEST_F(YamlBuilderTest, BuildStringPlain) {
    yaml_builder b;
    b.key("name").value(string("hello"));
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("name");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_string());
    EXPECT_EQ(val->as_string()->get_value(), "hello");
    EXPECT_EQ(val->as_string()->get_style(), yaml_string::Plain);
}

TEST_F(YamlBuilderTest, BuildStringCStr) {
    yaml_builder b;
    b.key("name").value("C-string");
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("name");
    EXPECT_EQ(val->as_string()->get_value(), "C-string");
}

TEST_F(YamlBuilderTest, BuildStringView) {
    yaml_builder b;
    b.key("name").value(string_view("view"));
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("name");
    EXPECT_EQ(val->as_string()->get_value(), "view");
}

TEST_F(YamlBuilderTest, BuildStringSingleQuoted) {
    yaml_builder b;
    b.key("path").value_string("it's quoted", yaml_string::SingleQuoted);
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("path");
    EXPECT_EQ(val->as_string()->get_value(), "it's quoted");
    EXPECT_EQ(val->as_string()->get_style(), yaml_string::SingleQuoted);
}

TEST_F(YamlBuilderTest, BuildStringDoubleQuoted) {
    yaml_builder b;
    b.key("desc").value_string("has \"quotes\"", yaml_string::DoubleQuoted);
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("desc");
    EXPECT_EQ(val->as_string()->get_value(), "has \"quotes\"");
    EXPECT_EQ(val->as_string()->get_style(), yaml_string::DoubleQuoted);
}

TEST_F(YamlBuilderTest, BuildStringLiteral) {
    yaml_builder b;
    b.key("code").value_string("line1\nline2\nline3", yaml_string::Literal);
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("code");
    EXPECT_EQ(val->as_string()->get_value(), "line1\nline2\nline3");
    EXPECT_EQ(val->as_string()->get_style(), yaml_string::Literal);
}

TEST_F(YamlBuilderTest, BuildStringFolded) {
    yaml_builder b;
    b.key("desc").value_string("folded text here", yaml_string::Folded);
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("desc");
    EXPECT_EQ(val->as_string()->get_value(), "folded text here");
    EXPECT_EQ(val->as_string()->get_style(), yaml_string::Folded);
}

TEST_F(YamlBuilderTest, BuildTimestamp) {
    datetime dt;
    dt.try_parse_RFC3339("2024-01-15T10:30:00Z");

    yaml_builder b;
    b.key("created").value_datetime(dt);
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("created");
    ASSERT_NE(val, nullptr);
    EXPECT_TRUE(val->is_timestamp());
}

TEST_F(YamlBuilderTest, BuildMultipleScalars) {
    yaml_builder b;
    b.key("name").value("John").key("age").value(30).key("score").value(98.6).key("active").value(true);

    auto result = b.build();
    auto map = result->as_mapping();

    EXPECT_EQ(map->get_member("name")->as_string()->get_value(), "John");
    EXPECT_EQ(map->get_member("age")->as_integer()->get_value(), 30);
    EXPECT_DOUBLE_EQ(map->get_member("score")->as_float()->get_value(), 98.6);
    EXPECT_TRUE(map->get_member("active")->as_boolean()->get_value());
}

TEST_F(YamlBuilderTest, BuildBlockSequence) {
    yaml_builder b;
    b.key("items").begin_sequence().value(1).value(2).value(3).end_sequence();
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("items")->as_sequence();
    ASSERT_NE(seq, nullptr);
    EXPECT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_element(0)->as_integer()->get_value(), 1);
    EXPECT_EQ(seq->get_element(1)->as_integer()->get_value(), 2);
    EXPECT_EQ(seq->get_element(2)->as_integer()->get_value(), 3);
    EXPECT_EQ(seq->get_style(), yaml_sequence::Block);
}

TEST_F(YamlBuilderTest, BuildBlockSequenceMixedTypes) {
    yaml_builder b;
    b.key("mixed").begin_sequence().value("string").value(42).value(3.14).value(true).value(nullptr).end_sequence();
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("mixed")->as_sequence();
    ASSERT_EQ(seq->size(), 5);
    EXPECT_TRUE(seq->get_element(0)->is_string());
    EXPECT_TRUE(seq->get_element(1)->is_integer());
    EXPECT_TRUE(seq->get_element(2)->is_float());
    EXPECT_TRUE(seq->get_element(3)->is_boolean());
    EXPECT_TRUE(seq->get_element(4)->is_null());
}

TEST_F(YamlBuilderTest, BuildNestedSequences) {
    yaml_builder b;
    b.key("matrix")
            .begin_sequence()
            .begin_sequence()
            .value(1)
            .value(2)
            .end_sequence()
            .begin_sequence()
            .value(3)
            .value(4)
            .end_sequence()
            .end_sequence();
    auto result = b.build();

    auto outer = result->as_mapping()->get_member("matrix")->as_sequence();
    ASSERT_EQ(outer->size(), 2);
    auto inner1 = outer->get_element(0)->as_sequence();
    EXPECT_EQ(inner1->get_element(0)->as_integer()->get_value(), 1);
    EXPECT_EQ(inner1->get_element(1)->as_integer()->get_value(), 2);
    auto inner2 = outer->get_element(1)->as_sequence();
    EXPECT_EQ(inner2->get_element(0)->as_integer()->get_value(), 3);
    EXPECT_EQ(inner2->get_element(1)->as_integer()->get_value(), 4);
}

TEST_F(YamlBuilderTest, BuildFlowSequence) {
    yaml_builder b;
    b.key("inline").begin_flow_sequence().value("a").value("b").value("c").end_sequence();
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("inline")->as_sequence();
    ASSERT_NE(seq, nullptr);
    EXPECT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlBuilderTest, BuildEmptySequence) {
    yaml_builder b;
    b.key("empty_list").begin_sequence().end_sequence();
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("empty_list")->as_sequence();
    ASSERT_NE(seq, nullptr);
    EXPECT_EQ(seq->size(), 0);
}

TEST_F(YamlBuilderTest, BuildEmptyFlowSequence) {
    yaml_builder b;
    b.key("empty_flow").begin_flow_sequence().end_sequence();
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("empty_flow")->as_sequence();
    ASSERT_NE(seq, nullptr);
    EXPECT_EQ(seq->size(), 0);
    EXPECT_EQ(seq->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlBuilderTest, BuildBlockMapping) {
    yaml_builder b;
    b.key("person").begin_mapping().key("name").value("Alice").key("age").value(25).end_mapping();
    auto result = b.build();

    auto person = result->as_mapping()->get_member("person")->as_mapping();
    ASSERT_NE(person, nullptr);
    EXPECT_EQ(person->get_style(), yaml_mapping::Block);
    EXPECT_EQ(person->get_member("name")->as_string()->get_value(), "Alice");
    EXPECT_EQ(person->get_member("age")->as_integer()->get_value(), 25);
}

TEST_F(YamlBuilderTest, BuildNestedBlockMappings) {
    yaml_builder b;
    b.key("config")
            .begin_mapping()
            .key("database")
            .begin_mapping()
            .key("host")
            .value("localhost")
            .key("port")
            .value(5432)
            .end_mapping()
            .key("cache")
            .begin_mapping()
            .key("enabled")
            .value(true)
            .key("ttl")
            .value(3600)
            .end_mapping()
            .end_mapping();
    auto result = b.build();

    auto config = result->as_mapping()->get_member("config")->as_mapping();
    auto db = config->get_member("database")->as_mapping();
    EXPECT_EQ(db->get_member("host")->as_string()->get_value(), "localhost");
    EXPECT_EQ(db->get_member("port")->as_integer()->get_value(), 5432);

    auto cache = config->get_member("cache")->as_mapping();
    EXPECT_TRUE(cache->get_member("enabled")->as_boolean()->get_value());
    EXPECT_EQ(cache->get_member("ttl")->as_integer()->get_value(), 3600);
}

TEST_F(YamlBuilderTest, BuildEmptyMapping) {
    yaml_builder b;
    b.key("empty_map").begin_mapping().end_mapping();
    auto result = b.build();

    auto map = result->as_mapping()->get_member("empty_map")->as_mapping();
    ASSERT_NE(map, nullptr);
    EXPECT_TRUE(map->get_members().empty());
}

TEST_F(YamlBuilderTest, BuildFlowMapping) {
    yaml_builder b;
    b.key("point").begin_flow_mapping().key("x").value(10).key("y").value(20).end_mapping();
    auto result = b.build();

    auto point = result->as_mapping()->get_member("point")->as_mapping();
    ASSERT_NE(point, nullptr);
    EXPECT_EQ(point->get_style(), yaml_mapping::Flow);
    EXPECT_EQ(point->get_member("x")->as_integer()->get_value(), 10);
    EXPECT_EQ(point->get_member("y")->as_integer()->get_value(), 20);
}

TEST_F(YamlBuilderTest, BuildEmptyFlowMapping) {
    yaml_builder b;
    b.key("empty_flow_map").begin_flow_mapping().end_mapping();
    auto result = b.build();

    auto map = result->as_mapping()->get_member("empty_flow_map")->as_mapping();
    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->get_style(), yaml_mapping::Flow);
    EXPECT_TRUE(map->get_members().empty());
}

TEST_F(YamlBuilderTest, BuildSequenceInMapping) {
    yaml_builder b;
    b.key("server")
            .begin_mapping()
            .key("ports")
            .begin_sequence()
            .value(80)
            .value(443)
            .value(8080)
            .end_sequence()
            .end_mapping();
    auto result = b.build();

    auto ports = result->as_mapping()->get_member("server")->as_mapping()->get_member("ports")->as_sequence();
    ASSERT_EQ(ports->size(), 3);
}

TEST_F(YamlBuilderTest, BuildMappingInSequence) {
    yaml_builder b;
    b.key("users")
            .begin_sequence()
            .begin_mapping()
            .key("name")
            .value("Alice")
            .key("role")
            .value("admin")
            .end_mapping()
            .begin_mapping()
            .key("name")
            .value("Bob")
            .key("role")
            .value("user")
            .end_mapping()
            .end_sequence();
    auto result = b.build();

    auto users = result->as_mapping()->get_member("users")->as_sequence();
    ASSERT_EQ(users->size(), 2);
    EXPECT_EQ(users->get_element(0)->as_mapping()->get_member("name")->as_string()->get_value(), "Alice");
    EXPECT_EQ(users->get_element(1)->as_mapping()->get_member("name")->as_string()->get_value(), "Bob");
}

TEST_F(YamlBuilderTest, BuildDeepNesting) {
    yaml_builder b;
    b.key("a")
            .begin_mapping()
            .key("b")
            .begin_mapping()
            .key("c")
            .begin_sequence()
            .begin_mapping()
            .key("d")
            .begin_flow_sequence()
            .value("deep")
            .end_sequence()
            .end_mapping()
            .end_sequence()
            .end_mapping()
            .end_mapping();
    auto result = b.build();

    auto deep = result->as_mapping()
                        ->get_member("a")
                        ->as_mapping()
                        ->get_member("b")
                        ->as_mapping()
                        ->get_member("c")
                        ->as_sequence()
                        ->get_element(0)
                        ->as_mapping()
                        ->get_member("d")
                        ->as_sequence();
    ASSERT_EQ(deep->size(), 1);
    EXPECT_EQ(deep->get_element(0)->as_string()->get_value(), "deep");
    EXPECT_EQ(deep->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlBuilderTest, BuildAnchorOnScalar) {
    yaml_builder b;
    b.key("first").anchor("ref").value("shared value");
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("first");
    EXPECT_EQ(val->get_anchor(), "ref");
    EXPECT_EQ(val->as_string()->get_value(), "shared value");
}

TEST_F(YamlBuilderTest, BuildAnchorOnSequence) {
    yaml_builder b;
    b.key("items").anchor("seq_anchor").begin_sequence().value(1).value(2).end_sequence();
    auto result = b.build();

    auto* seq = result->as_mapping()->get_member("items");
    EXPECT_EQ(seq->get_anchor(), "seq_anchor");
    EXPECT_EQ(seq->as_sequence()->size(), 2);
}

TEST_F(YamlBuilderTest, BuildAnchorOnMapping) {
    yaml_builder b;
    b.key("config").anchor("cfg").begin_mapping().key("k").value("v").end_mapping();
    auto result = b.build();

    auto* map = result->as_mapping()->get_member("config");
    EXPECT_EQ(map->get_anchor(), "cfg");
    EXPECT_EQ(map->as_mapping()->get_member("k")->as_string()->get_value(), "v");
}

TEST_F(YamlBuilderTest, BuildAlias) {
    yaml_builder b;
    b.key("original").anchor("shared").value("reusable");
    b.key("copy").alias("shared");
    auto result = b.build();

    auto* orig = result->as_mapping()->get_member("original");
    auto* copy = result->as_mapping()->get_member("copy");
    EXPECT_EQ(orig->as_string()->get_value(), "reusable");
    EXPECT_EQ(copy->as_string()->get_value(), "reusable");
    EXPECT_EQ(orig->as_string().get_value(), copy->as_string().get_value());
}

TEST_F(YamlBuilderTest, BuildAliasUnknownAnchor) {
    yaml_builder b;
    EXPECT_THROW(b.alias("nonexistent"), yaml_exception);
}

TEST_F(YamlBuilderTest, BuildTagOnString) {
    yaml_builder b;
    b.key("data").tag("!!str").value("123");
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("data");
    EXPECT_EQ(val->get_tag(), "!!str");
    EXPECT_EQ(val->as_string()->get_value(), "123");
}

TEST_F(YamlBuilderTest, BuildTagOnSequence) {
    yaml_builder b;
    b.key("items").tag("!mylist").begin_sequence().value(1).value(2).end_sequence();
    auto result = b.build();

    auto* seq = result->as_mapping()->get_member("items");
    EXPECT_EQ(seq->get_tag(), "!mylist");
}

TEST_F(YamlBuilderTest, BuildTagOnMapping) {
    yaml_builder b;
    b.key("obj").tag("!myobj").begin_mapping().key("type").value("custom").end_mapping();
    auto result = b.build();

    auto* map = result->as_mapping()->get_member("obj");
    EXPECT_EQ(map->get_tag(), "!myobj");
}

TEST_F(YamlBuilderTest, BuildAnchorAndTag) {
    yaml_builder b;
    b.key("node").anchor("n1").tag("!tagged").value("both");
    auto result = b.build();

    auto* val = result->as_mapping()->get_member("node");
    EXPECT_EQ(val->get_anchor(), "n1");
    EXPECT_EQ(val->get_tag(), "!tagged");
    EXPECT_EQ(val->as_string()->get_value(), "both");
}

TEST_F(YamlBuilderTest, BuildValueMapping) {
    yaml_builder b;
    b.key("settings").value_mapping([](yaml_builder& inner) {
        inner.key("theme").value("dark");
        inner.key("font_size").value(14);
    });
    auto result = b.build();

    auto settings = result->as_mapping()->get_member("settings")->as_mapping();
    EXPECT_EQ(settings->get_member("theme")->as_string()->get_value(), "dark");
    EXPECT_EQ(settings->get_member("font_size")->as_integer()->get_value(), 14);
    EXPECT_EQ(settings->get_style(), yaml_mapping::Block);
}

TEST_F(YamlBuilderTest, BuildValueBlockMapping) {
    yaml_builder b;
    b.key("block").value_block_mapping([](yaml_builder& inner) { inner.key("a").value(1); });
    auto result = b.build();

    auto map = result->as_mapping()->get_member("block")->as_mapping();
    EXPECT_EQ(map->get_style(), yaml_mapping::Block);
}

TEST_F(YamlBuilderTest, BuildValueFlowMapping) {
    yaml_builder b;
    b.key("flow").value_flow_mapping([](yaml_builder& inner) {
        inner.key("x").value(1);
        inner.key("y").value(2);
    });
    auto result = b.build();

    auto map = result->as_mapping()->get_member("flow")->as_mapping();
    EXPECT_EQ(map->get_style(), yaml_mapping::Flow);
}

TEST_F(YamlBuilderTest, BuildValueSequence) {
    yaml_builder b;
    b.key("values").value_sequence([](yaml_builder& inner) {
        inner.value("a");
        inner.value("b");
        inner.value("c");
    });
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("values")->as_sequence();
    ASSERT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_style(), yaml_sequence::Block);
}

TEST_F(YamlBuilderTest, BuildValueBlockSequence) {
    yaml_builder b;
    b.key("bs").value_block_sequence([](yaml_builder& inner) { inner.value(1); });
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("bs")->as_sequence();
    EXPECT_EQ(seq->get_style(), yaml_sequence::Block);
}

TEST_F(YamlBuilderTest, BuildValueFlowSequence) {
    yaml_builder b;
    b.key("fs").value_flow_sequence([](yaml_builder& inner) { inner.value(1).value(2).value(3); });
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("fs")->as_sequence();
    EXPECT_EQ(seq->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlBuilderTest, BuildNestedFunctional) {
    yaml_builder b;
    b.key("root").value_mapping([&](yaml_builder& inner) {
        inner.key("list").value_sequence([&](yaml_builder& seq) {
            seq.value_mapping([&](yaml_builder& item) { item.key("id").value(1); });
            seq.value_flow_mapping([&](yaml_builder& item) { item.key("id").value(2); });
        });
    });
    auto result = b.build();

    auto root = result->as_mapping()->get_member("root")->as_mapping();
    auto list = root->get_member("list")->as_sequence();
    ASSERT_EQ(list->size(), 2);
    EXPECT_EQ(list->get_element(0)->as_mapping()->get_style(), yaml_mapping::Block);
    EXPECT_EQ(list->get_element(1)->as_mapping()->get_style(), yaml_mapping::Flow);
}

TEST_F(YamlBuilderTest, ToDocumentSimpleMapping) {
    yaml_builder b;
    b.key("key").value("value");
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("key"));
    EXPECT_TRUE(doc.contains("value"));
}

TEST_F(YamlBuilderTest, ToDocumentBlockSequence) {
    yaml_builder b;
    b.key("items").begin_sequence().value("a").value("b").end_sequence();
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("items"));
    EXPECT_TRUE(doc.contains("- a"));
    EXPECT_TRUE(doc.contains("- b"));
}

TEST_F(YamlBuilderTest, ToDocumentFlowSequence) {
    yaml_builder b;
    b.key("tags").begin_flow_sequence().value("fast").value("reliable").end_sequence();
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("[fast, reliable]"));
}

TEST_F(YamlBuilderTest, ToDocumentFlowMapping) {
    yaml_builder b;
    b.key("point").begin_flow_mapping().key("x").value(10).key("y").value(20).end_mapping();
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("{x: 10, y: 20}"));
}

TEST_F(YamlBuilderTest, ToDocumentNull) {
    yaml_builder b;
    b.key("nothing").value(nullptr);
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("null"));
}

TEST_F(YamlBuilderTest, ToDocumentBoolean) {
    yaml_builder b;
    b.key("flag").value(true);
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("true"));
}

TEST_F(YamlBuilderTest, ToDocumentTimestamp) {
    datetime dt;
    dt.try_parse_RFC3339("2024-01-15T10:30:00Z");

    yaml_builder b;
    b.key("ts").value_datetime(dt);
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("2024-01-15T10:30:00Z"));
}

TEST_F(YamlBuilderTest, ToDocumentStringStyles) {
    yaml_builder b;
    b.key("single")
            .value_string("s", yaml_string::SingleQuoted)
            .key("double")
            .value_string("d", yaml_string::DoubleQuoted)
            .key("literal")
            .value_string("line1\nline2", yaml_string::Literal)
            .key("folded")
            .value_string("folded", yaml_string::Folded);
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("'s'"));
    EXPECT_TRUE(doc.contains("\"d\""));
    EXPECT_TRUE(doc.contains("|"));
    EXPECT_TRUE(doc.contains(">"));
}

TEST_F(YamlBuilderTest, ToDocumentAnchor) {
    yaml_builder b;
    b.key("first").anchor("ref").value("shared");
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("&ref"));
    EXPECT_TRUE(doc.contains("shared"));
}

TEST_F(YamlBuilderTest, ToDocumentTag) {
    yaml_builder b;
    b.key("data").tag("!!str").value("123");
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("!!str"));
}

TEST_F(YamlBuilderTest, RoundTripSimpleMapping) {
    yaml_builder b;
    b.key("name")
            .value("test")
            .key("count")
            .value(42)
            .key("pi")
            .value(3.14)
            .key("active")
            .value(true)
            .key("empty")
            .value(nullptr);

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto map = parsed->as_mapping();
    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->get_member("name")->as_string()->get_value(), "test");
    EXPECT_EQ(map->get_member("count")->as_integer()->get_value(), 42);
    EXPECT_DOUBLE_EQ(map->get_member("pi")->as_float()->get_value(), 3.14);
    EXPECT_TRUE(map->get_member("active")->as_boolean()->get_value());
    EXPECT_TRUE(map->get_member("empty")->is_null());
}

TEST_F(YamlBuilderTest, RoundTripSequence) {
    yaml_builder b;
    b.key("items").begin_sequence().value("a").value("b").value("c").end_sequence();

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto seq = parsed->as_mapping()->get_member("items")->as_sequence();
    ASSERT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_element(0)->as_string()->get_value(), "a");
    EXPECT_EQ(seq->get_element(1)->as_string()->get_value(), "b");
    EXPECT_EQ(seq->get_element(2)->as_string()->get_value(), "c");
}

TEST_F(YamlBuilderTest, RoundTripFlowSequence) {
    yaml_builder b;
    b.key("tags").begin_flow_sequence().value("x").value("y").end_sequence();

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto seq = parsed->as_mapping()->get_member("tags")->as_sequence();
    ASSERT_EQ(seq->size(), 2);
    EXPECT_EQ(seq->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlBuilderTest, RoundTripFlowMapping) {
    yaml_builder b;
    b.key("point").begin_flow_mapping().key("x").value(1).key("y").value(2).end_mapping();

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto point = parsed->as_mapping()->get_member("point")->as_mapping();
    EXPECT_EQ(point->get_member("x")->as_integer()->get_value(), 1);
    EXPECT_EQ(point->get_member("y")->as_integer()->get_value(), 2);
    EXPECT_EQ(point->get_style(), yaml_mapping::Flow);
}

TEST_F(YamlBuilderTest, RoundTripNestedStructures) {
    yaml_builder b;
    b.key("servers")
            .begin_sequence()
            .begin_mapping()
            .key("host")
            .value("srv1")
            .key("ports")
            .begin_flow_sequence()
            .value(80)
            .value(443)
            .end_sequence()
            .end_mapping()
            .begin_mapping()
            .key("host")
            .value("srv2")
            .key("ports")
            .begin_flow_sequence()
            .value(8080)
            .end_sequence()
            .end_mapping()
            .end_sequence();

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto servers = parsed->as_mapping()->get_member("servers")->as_sequence();
    ASSERT_EQ(servers->size(), 2);
    auto srv1 = servers->get_element(0)->as_mapping();
    EXPECT_EQ(srv1->get_member("host")->as_string()->get_value(), "srv1");
    auto ports1 = srv1->get_member("ports")->as_sequence();
    EXPECT_EQ(ports1->size(), 2);

    auto srv2 = servers->get_element(1)->as_mapping();
    EXPECT_EQ(srv2->get_member("host")->as_string()->get_value(), "srv2");
}

TEST_F(YamlBuilderTest, RoundTripTimestamp) {
    datetime dt;
    dt.try_parse_RFC3339("2024-01-15T10:30:00Z");

    yaml_builder b;
    b.key("created").value_datetime(dt);

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto* ts = parsed->as_mapping()->get_member("created");
    ASSERT_NE(ts, nullptr);
    EXPECT_TRUE(ts->is_timestamp());
}

TEST_F(YamlBuilderTest, RoundTripStringStyles) {
    yaml_builder b;
    b.key("quoted")
            .value_string("it's ok", yaml_string::SingleQuoted)
            .key("escaped")
            .value_string("has \"quotes\"", yaml_string::DoubleQuoted);

    auto built = b.build();
    string doc = built->to_document();

    yaml_parser parser(doc);
    auto parsed = parser.parse();

    auto map = parsed->as_mapping();
    EXPECT_EQ(map->get_member("quoted")->as_string()->get_value(), "it's ok");
    EXPECT_EQ(map->get_member("escaped")->as_string()->get_value(), "has \"quotes\"");
}

TEST_F(YamlBuilderTest, BuildIterableVector) {
    yaml_builder b;
    b.key("numbers").value_iterable(vector<int>{1, 2, 3, 4, 5});
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("numbers")->as_sequence();
    ASSERT_EQ(seq->size(), 5);
    EXPECT_EQ(seq->get_element(0)->as_integer()->get_value(), 1);
    EXPECT_EQ(seq->get_element(4)->as_integer()->get_value(), 5);
}

TEST_F(YamlBuilderTest, BuildIterableMap) {
    yaml_builder b;
    flat_unordered_map<string, int> m;
    m["a"] = 1;
    m["b"] = 2;
    b.key("dict").value_iterable(m);
    auto result = b.build();

    auto map = result->as_mapping()->get_member("dict")->as_mapping();
    EXPECT_EQ(map->get_style(), yaml_mapping::Flow);
    EXPECT_EQ(map->get_member("a")->as_integer()->get_value(), 1);
    EXPECT_EQ(map->get_member("b")->as_integer()->get_value(), 2);
}

TEST_F(YamlBuilderTest, BuildIterableEmpty) {
    yaml_builder b;
    b.key("empty").value_iterable(vector<int>{});
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("empty")->as_sequence();
    ASSERT_NE(seq, nullptr);
    EXPECT_EQ(seq->size(), 0);
}

TEST_F(YamlBuilderTest, BuildIterableArray) {
    yaml_builder b;
    b.key("chars").value_iterable(array<int, 3>{10, 20, 30});
    auto result = b.build();

    auto seq = result->as_mapping()->get_member("chars")->as_sequence();
    ASSERT_EQ(seq->size(), 3);
}

TEST_F(YamlBuilderTest, BeginDocumentSavesPrevious) {
    yaml_builder b;
    b.key("doc").value("first");

    b.begin_document();

    b.key("doc").value("second");

    auto docs = b.build_documents();
    ASSERT_EQ(docs.size(), 2);

    auto doc1 = docs[0]->as_mapping();
    EXPECT_EQ(doc1->get_member("doc")->as_string()->get_value(), "first");

    auto doc2 = docs[1]->as_mapping();
    EXPECT_EQ(doc2->get_member("doc")->as_string()->get_value(), "second");
}

TEST_F(YamlBuilderTest, BuildSingleDocument) {
    yaml_builder b;
    b.key("x").value(1);
    auto result = b.build();

    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("x")->as_integer()->get_value(), 1);
}

TEST_F(YamlBuilderTest, BuildDocumentsWithoutExplicitBegin) {
    yaml_builder b;
    b.key("only").value("doc");
    auto docs = b.build_documents();

    ASSERT_EQ(docs.size(), 1);
    EXPECT_EQ(docs[0]->as_mapping()->get_member("only")->as_string()->get_value(), "doc");
}

TEST_F(YamlBuilderTest, ErrorDuplicateKey) {
    yaml_builder b;
    b.key("dup").value(1);
    EXPECT_THROW(b.key("dup").value(2), yaml_exception);
}

TEST_F(YamlBuilderTest, ErrorNoKeyInMapping) {
    yaml_builder b;
    EXPECT_THROW(b.value("no key set"), yaml_exception);
}

TEST_F(YamlBuilderTest, ErrorSetKeyInSequence) {
    yaml_builder b;
    b.key("list").begin_sequence();
    EXPECT_THROW(b.key("bad"), yaml_exception);
    b.end_sequence();
}

TEST_F(YamlBuilderTest, ErrorEndWrongContext) {
    yaml_builder b;
    b.key("map").begin_mapping();
    EXPECT_THROW(b.end_sequence(), yaml_exception);
    b.end_mapping();
}

TEST_F(YamlBuilderTest, ErrorEndRootMapping) {
    yaml_builder b;
    EXPECT_THROW(b.end_mapping(), yaml_exception);
}

TEST_F(YamlBuilderTest, ErrorEndRootSequence) {
    yaml_builder b;
    EXPECT_THROW(b.end_sequence(), yaml_exception);
}

TEST_F(YamlBuilderTest, ErrorUnclosedContextInBuild) {
    yaml_builder b;
    b.key("outer").begin_mapping();
    EXPECT_THROW(ignore = b.build(), yaml_exception);
}

TEST_F(YamlBuilderTest, ErrorBeginDocumentWithUnclosed) {
    yaml_builder b;
    b.key("outer").begin_mapping();
    EXPECT_THROW(b.begin_document(), yaml_exception);
}

TEST_F(YamlBuilderTest, BuildSequenceOfSequences) {
    yaml_builder b;
    b.key("grid")
            .begin_sequence()
            .begin_block_sequence()
            .value(1)
            .value(2)
            .end_sequence()
            .begin_flow_sequence()
            .value(3)
            .value(4)
            .end_sequence()
            .end_sequence();
    auto result = b.build();

    auto grid = result->as_mapping()->get_member("grid")->as_sequence();
    ASSERT_EQ(grid->size(), 2);
    EXPECT_EQ(grid->get_element(0)->as_sequence()->get_style(), yaml_sequence::Block);
    EXPECT_EQ(grid->get_element(1)->as_sequence()->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlBuilderTest, BuildMappingOfMixedMappings) {
    yaml_builder b;
    b.key("container")
            .begin_mapping()
            .key("block_map")
            .begin_block_mapping()
            .key("a")
            .value(1)
            .end_mapping()
            .key("flow_map")
            .begin_flow_mapping()
            .key("b")
            .value(2)
            .end_mapping()
            .end_mapping();
    auto result = b.build();

    auto container = result->as_mapping()->get_member("container")->as_mapping();
    EXPECT_EQ(container->get_member("block_map")->as_mapping()->get_style(), yaml_mapping::Block);
    EXPECT_EQ(container->get_member("flow_map")->as_mapping()->get_style(), yaml_mapping::Flow);
}

TEST_F(YamlBuilderTest, BuildFlowSequenceInFlowMapping) {
    yaml_builder b;
    b.key("obj")
            .begin_flow_mapping()
            .key("name")
            .value("test")
            .key("tags")
            .begin_flow_sequence()
            .value("a")
            .value("b")
            .end_sequence()
            .end_mapping();
    auto result = b.build();

    auto obj = result->as_mapping()->get_member("obj")->as_mapping();
    EXPECT_EQ(obj->get_style(), yaml_mapping::Flow);
    auto tags = obj->get_member("tags")->as_sequence();
    EXPECT_EQ(tags->get_style(), yaml_sequence::Flow);
    EXPECT_EQ(tags->size(), 2);
}

TEST_F(YamlBuilderTest, BuildStringWithSpecialCharacters) {
    yaml_builder b;
    b.key("special").value("contains: colon and # hash");
    auto result = b.build();

    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("special"));
}

TEST_F(YamlBuilderTest, BuildManyKeysSortedOutput) {
    yaml_builder b;
    b.key("zebra").value(1).key("apple").value(2).key("mango").value(3);

    auto result = b.build();
    string doc = result->to_document();

    auto pos_apple = doc.find("apple");
    auto pos_mango = doc.find("mango");
    auto pos_zebra = doc.find("zebra");
    EXPECT_LT(pos_apple, pos_mango);
    EXPECT_LT(pos_mango, pos_zebra);
}

TEST_F(YamlBuilderTest, BuildNumericEdgeCases) {
    yaml_builder b;
    b.key("max_int64")
            .value(static_cast<int64_t>(INT64_MAX))
            .key("min_int64")
            .value(static_cast<int64_t>(INT64_MIN))
            .key("zero")
            .value(static_cast<int64_t>(0))
            .key("zero_float")
            .value(0.0)
            .key("negative_float")
            .value(-1.5);
    auto result = b.build();

    auto map = result->as_mapping();
    EXPECT_EQ(map->get_member("max_int64")->as_integer()->get_value(), INT64_MAX);
    EXPECT_EQ(map->get_member("min_int64")->as_integer()->get_value(), INT64_MIN);
    EXPECT_EQ(map->get_member("zero")->as_integer()->get_value(), 0);
    EXPECT_DOUBLE_EQ(map->get_member("zero_float")->as_float()->get_value(), 0.0);
    EXPECT_DOUBLE_EQ(map->get_member("negative_float")->as_float()->get_value(), -1.5);
}

TEST_F(YamlBuilderTest, BuildComplexYaml12Document) {
    yaml_builder b;

    // Scalars
    b.key("string_plain")
            .value("Hello, world!")
            .key("string_quoted")
            .value_string("It's \"quoted\"", yaml_string::SingleQuoted)
            .key("int_value")
            .value(42)
            .key("float_value")
            .value(3.14159)
            .key("bool_true")
            .value(true)
            .key("bool_false")
            .value(false)
            .key("null_value")
            .value(nullptr);

    // Block sequence
    b.key("block_list").begin_block_sequence().value("apple").value("banana").value("carrot").end_sequence();

    // Flow sequence
    b.key("flow_list").begin_flow_sequence().value(1).value(2).value(3).end_sequence();

    // Block mapping
    b.key("person")
            .begin_block_mapping()
            .key("name")
            .value("John Doe")
            .key("age")
            .value(30)
            .key("address")
            .begin_block_mapping()
            .key("city")
            .value("New York")
            .key("zip")
            .value("10001")
            .end_mapping()
            .end_mapping();

    // Flow mapping
    b.key("point").begin_flow_mapping().key("x").value(10).key("y").value(20).end_mapping();

    // Sequence of mappings
    b.key("users")
            .begin_sequence()
            .begin_mapping()
            .key("name")
            .value("Alice")
            .key("role")
            .value("admin")
            .end_mapping()
            .begin_mapping()
            .key("name")
            .value("Bob")
            .key("role")
            .value("user")
            .end_mapping()
            .end_sequence();

    // Anchor and tag
    b.key("shared_config").anchor("cfg").tag("!config").begin_mapping().key("timeout").value(30).end_mapping();

    auto built = b.build();
    string doc = built->to_document();

    // Parse back and verify
    yaml_parser parser(doc);
    auto parsed = parser.parse();
    auto map = parsed->as_mapping();

    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->get_member("string_plain")->as_string()->get_value(), "Hello, world!");
    EXPECT_EQ(map->get_member("int_value")->as_integer()->get_value(), 42);
    EXPECT_DOUBLE_EQ(map->get_member("float_value")->as_float()->get_value(), 3.14159);
    EXPECT_TRUE(map->get_member("bool_true")->as_boolean()->get_value());
    EXPECT_TRUE(map->get_member("null_value")->is_null());

    auto block_list = map->get_member("block_list")->as_sequence();
    ASSERT_EQ(block_list->size(), 3);

    auto flow_list = map->get_member("flow_list")->as_sequence();
    ASSERT_EQ(flow_list->size(), 3);
    EXPECT_EQ(flow_list->get_style(), yaml_sequence::Flow);

    auto person = map->get_member("person")->as_mapping();
    EXPECT_EQ(person->get_member("name")->as_string()->get_value(), "John Doe");
    auto address = person->get_member("address")->as_mapping();
    EXPECT_EQ(address->get_member("city")->as_string()->get_value(), "New York");

    auto point = map->get_member("point")->as_mapping();
    EXPECT_EQ(point->get_style(), yaml_mapping::Flow);
    EXPECT_EQ(point->get_member("x")->as_integer()->get_value(), 10);

    auto users = map->get_member("users")->as_sequence();
    ASSERT_EQ(users->size(), 2);

    auto shared = map->get_member("shared_config")->as_mapping();
    EXPECT_EQ(shared->get_member("timeout")->as_integer()->get_value(), 30);
}

TEST_F(YamlBuilderTest, BuildAllStringStyles) {
    yaml_builder b;
    b.key("plain")
            .value_string("plain text", yaml_string::Plain)
            .key("single")
            .value_string("single 'quoted'", yaml_string::SingleQuoted)
            .key("double")
            .value_string("double \"quoted\"", yaml_string::DoubleQuoted)
            .key("literal")
            .value_string("literal\nblock\nstring", yaml_string::Literal)
            .key("folded")
            .value_string("folded block string", yaml_string::Folded);
    auto result = b.build();

    auto map = result->as_mapping();
    EXPECT_EQ(map->get_member("plain")->as_string()->get_style(), yaml_string::Plain);
    EXPECT_EQ(map->get_member("single")->as_string()->get_style(), yaml_string::SingleQuoted);
    EXPECT_EQ(map->get_member("double")->as_string()->get_style(), yaml_string::DoubleQuoted);
    EXPECT_EQ(map->get_member("literal")->as_string()->get_style(), yaml_string::Literal);
    EXPECT_EQ(map->get_member("folded")->as_string()->get_style(), yaml_string::Folded);
}

TEST_F(YamlBuilderTest, RawValueSharedPointer) {
    yaml_builder b;
    b.key("manual").anchor("man").tag("!!str").value_string("manual value", yaml_string::DoubleQuoted);
    auto result = b.build();

    const yaml_value* val = result->as_mapping()->get_member("manual");
    EXPECT_EQ(val->as_string().get_value(), "manual value");
    EXPECT_EQ(val->as_string().get_style(), yaml_string::DoubleQuoted);
    EXPECT_EQ(val->get_anchor(), "man");
    EXPECT_EQ(val->get_tag(), "!!str");
}
