#include <NeForce/core/file/yaml/yaml_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class YamlParserTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(YamlParserTest, ParseNullTilde) {
    yaml_parser parser("~");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseNullLowercase) {
    yaml_parser parser("null");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseNullCapitalized) {
    yaml_parser parser("Null");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseNullUppercase) {
    yaml_parser parser("NULL");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseBooleanTrueSynonyms) {
    const vector<string> synonyms = {"true", "True", "TRUE", "y", "Y", "yes", "Yes", "YES", "on", "On", "ON"};
    for (const auto& syn: synonyms) {
        yaml_parser parser(syn);
        auto result = parser.parse();
        ASSERT_NE(result, nullptr) << "Failed for: " << syn.data();
        EXPECT_TRUE(result->is_boolean()) << "Expected boolean for: " << syn.data();
        EXPECT_TRUE(result->as_boolean()->get_value()) << "Expected true for: " << syn.data();
    }
}

TEST_F(YamlParserTest, ParseBooleanFalseSynonyms) {
    const vector<string> synonyms = {"false", "False", "FALSE", "n", "N", "no", "No", "NO", "off", "Off", "OFF"};
    for (const auto& syn: synonyms) {
        yaml_parser parser(syn);
        auto result = parser.parse();
        ASSERT_NE(result, nullptr) << "Failed for: " << syn.data();
        EXPECT_TRUE(result->is_boolean()) << "Expected boolean for: " << syn.data();
        EXPECT_FALSE(result->as_boolean()->get_value()) << "Expected false for: " << syn.data();
    }
}

TEST_F(YamlParserTest, ParseBooleanInMapping) {
    yaml_parser parser("key: true\nflag: no\nenabled: on");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto map = result->as_mapping();
    EXPECT_TRUE(map->get_member("key")->as_boolean()->get_value());
    EXPECT_FALSE(map->get_member("flag")->as_boolean()->get_value());
    EXPECT_TRUE(map->get_member("enabled")->as_boolean()->get_value());
}

TEST_F(YamlParserTest, ParseIntegerDecimal) {
    yaml_parser parser("42");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 42);
}

TEST_F(YamlParserTest, ParseIntegerNegative) {
    yaml_parser parser("-17");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), -17);
}

TEST_F(YamlParserTest, ParseIntegerPositive) {
    yaml_parser parser("+99");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 99);
}

TEST_F(YamlParserTest, ParseIntegerHex) {
    yaml_parser parser("0xFF");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 255);
}

TEST_F(YamlParserTest, ParseIntegerOctal) {
    yaml_parser parser("0o77");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 63);
}

TEST_F(YamlParserTest, ParseIntegerBinary) {
    yaml_parser parser("0b1010");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 10);
}

TEST_F(YamlParserTest, ParseIntegerUnderscore) {
    yaml_parser parser("1_000_000");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 1000000);
}

TEST_F(YamlParserTest, ParseIntegerZero) {
    yaml_parser parser("0");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 0);
}

TEST_F(YamlParserTest, ParseFloatSimple) {
    yaml_parser parser("3.14");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_DOUBLE_EQ(result->as_float()->get_value(), 3.14);
}

TEST_F(YamlParserTest, ParseFloatNegative) {
    yaml_parser parser("-0.5");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_DOUBLE_EQ(result->as_float()->get_value(), -0.5);
}

TEST_F(YamlParserTest, ParseFloatScientificUpper) {
    yaml_parser parser("1.5E3");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_DOUBLE_EQ(result->as_float()->get_value(), 1500.0);
}

TEST_F(YamlParserTest, ParseFloatScientificLower) {
    yaml_parser parser("2.5e-2");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_DOUBLE_EQ(result->as_float()->get_value(), 0.025);
}

TEST_F(YamlParserTest, ParseFloatInfinity) {
    yaml_parser parser(".inf");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_TRUE(is_infinity(result->as_float()->get_value()));
    EXPECT_GT(result->as_float()->get_value(), 0);
}

TEST_F(YamlParserTest, ParseFloatNegativeInfinity) {
    yaml_parser parser("-.inf");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_TRUE(is_infinity(result->as_float()->get_value()));
    EXPECT_LT(result->as_float()->get_value(), 0);
}

TEST_F(YamlParserTest, ParseFloatNaN) {
    yaml_parser parser(".nan");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_TRUE(is_nan(result->as_float()->get_value()));
}

TEST_F(YamlParserTest, ParseFloatInfinityLong) {
    yaml_parser parser(".infinity");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_TRUE(is_infinity(result->as_float()->get_value()));
}

TEST_F(YamlParserTest, ParseStringPlain) {
    yaml_parser parser("hello world");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "hello world");
}

TEST_F(YamlParserTest, ParseStringSingleQuoted) {
    yaml_parser parser("'hello world'");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "hello world");
    EXPECT_EQ(result->as_string()->get_style(), yaml_string::SingleQuoted);
}

TEST_F(YamlParserTest, ParseStringSingleQuotedWithEscapedQuote) {
    yaml_parser parser("'it''s fine'");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "it's fine");
}

TEST_F(YamlParserTest, ParseStringDoubleQuoted) {
    yaml_parser parser("\"hello world\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "hello world");
    EXPECT_EQ(result->as_string()->get_style(), yaml_string::DoubleQuoted);
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedWithEscapes) {
    yaml_parser parser("\"hello\\nworld\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "hello\nworld");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedTabEscape) {
    yaml_parser parser("\"col1\\tcol2\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "col1\tcol2");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedUnicodeEscape) {
    yaml_parser parser("\"\\u0041\\u0042\\u0043\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "ABC");
}

TEST_F(YamlParserTest, ParseStringLiteral) {
    yaml_parser parser("|\n  line1\n  line2\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "line1\nline2");
    EXPECT_EQ(result->as_string()->get_style(), yaml_string::Literal);
}

TEST_F(YamlParserTest, ParseStringLiteralStrip) {
    yaml_parser parser("|-\n  line1\n  line2\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "line1\nline2");
}

TEST_F(YamlParserTest, ParseStringLiteralKeep) {
    yaml_parser parser("|+\n  line1\n  line2\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "line1\nline2\n");
}

TEST_F(YamlParserTest, ParseStringFolded) {
    yaml_parser parser(">\n  line1\n  line2\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_style(), yaml_string::Folded);
}

TEST_F(YamlParserTest, ParseStringLiteralWithExplicitIndent) {
    yaml_parser parser("|2\n   line1\n   line2\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), " line1\n line2");
}

TEST_F(YamlParserTest, ParseStringPlainNotBoolean) {
    yaml_parser parser("yes_sir");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "yes_sir");
}

TEST_F(YamlParserTest, ParseStringPlainNotBooleanN) {
    yaml_parser parser("nobody");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "nobody");
}

TEST_F(YamlParserTest, ParseSequenceBlock) {
    yaml_parser parser("- one\n- two\n- three\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_element(0)->as_string()->get_value(), "one");
    EXPECT_EQ(seq->get_element(1)->as_string()->get_value(), "two");
    EXPECT_EQ(seq->get_element(2)->as_string()->get_value(), "three");
    EXPECT_EQ(seq->get_style(), yaml_sequence::Block);
}

TEST_F(YamlParserTest, ParseSequenceFlow) {
    yaml_parser parser("[one, two, three]");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_element(0)->as_string()->get_value(), "one");
    EXPECT_EQ(seq->get_element(1)->as_string()->get_value(), "two");
    EXPECT_EQ(seq->get_element(2)->as_string()->get_value(), "three");
    EXPECT_EQ(seq->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlParserTest, ParseSequenceEmptyBlock) {
    yaml_parser parser("[]");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    EXPECT_EQ(result->as_sequence()->size(), 0);
}

TEST_F(YamlParserTest, ParseSequenceMixedTypes) {
    yaml_parser parser("- 42\n- true\n- hello\n- 3.14\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 4);
    EXPECT_TRUE(seq->get_element(0)->is_integer());
    EXPECT_TRUE(seq->get_element(1)->is_boolean());
    EXPECT_TRUE(seq->get_element(2)->is_string());
    EXPECT_TRUE(seq->get_element(3)->is_float());
}

TEST_F(YamlParserTest, ParseSequenceFlowMixedTypes) {
    yaml_parser parser("[42, true, hello, 3.14]");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 4);
    EXPECT_TRUE(seq->get_element(0)->is_integer());
    EXPECT_TRUE(seq->get_element(1)->is_boolean());
    EXPECT_TRUE(seq->get_element(2)->is_string());
    EXPECT_TRUE(seq->get_element(3)->is_float());
}

TEST_F(YamlParserTest, ParseMappingBlock) {
    yaml_parser parser("name: John\nage: 30\nactive: true\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto map = result->as_mapping();
    EXPECT_EQ(map->get_member("name")->as_string()->get_value(), "John");
    EXPECT_EQ(map->get_member("age")->as_integer()->get_value(), 30);
    EXPECT_TRUE(map->get_member("active")->as_boolean()->get_value());
    EXPECT_EQ(map->get_style(), yaml_mapping::Block);
}

TEST_F(YamlParserTest, ParseMappingFlow) {
    yaml_parser parser("{name: John, age: 30, active: true}");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto map = result->as_mapping();
    EXPECT_EQ(map->get_member("name")->as_string()->get_value(), "John");
    EXPECT_EQ(map->get_member("age")->as_integer()->get_value(), 30);
    EXPECT_TRUE(map->get_member("active")->as_boolean()->get_value());
    EXPECT_EQ(map->get_style(), yaml_mapping::Flow);
}

TEST_F(YamlParserTest, ParseMappingEmptyBlock) {
    yaml_parser parser("{}");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_TRUE(result->as_mapping()->get_members().empty());
}

TEST_F(YamlParserTest, ParseMappingQuotedKeys) {
    yaml_parser parser("\"first name\": John\n'last name': Doe\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto map = result->as_mapping();
    EXPECT_EQ(map->get_member("first name")->as_string()->get_value(), "John");
    EXPECT_EQ(map->get_member("last name")->as_string()->get_value(), "Doe");
}

TEST_F(YamlParserTest, ParseMappingMergeKey) {
    yaml_parser parser("_base: &base\n  x: 1\n  y: 2\nderived:\n  <<: *base\n  z: 3\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* derived = result->as_mapping()->get_member("derived");
    ASSERT_NE(derived, nullptr);
    ASSERT_TRUE(derived->is_mapping());
    auto dm = derived->as_mapping();
    EXPECT_EQ(dm->get_member("x")->as_integer()->get_value(), 1);
    EXPECT_EQ(dm->get_member("y")->as_integer()->get_value(), 2);
    EXPECT_EQ(dm->get_member("z")->as_integer()->get_value(), 3);
}

TEST_F(YamlParserTest, ParseMappingMergeKeySequence) {
    yaml_parser parser("_a: &a\n  x: 1\n_b: &b\n  y: 2\nmerged:\n  <<: [*a, *b]\n  z: 3\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* merged = result->as_mapping()->get_member("merged");
    ASSERT_NE(merged, nullptr);
    ASSERT_TRUE(merged->is_mapping());
    auto mm = merged->as_mapping();
    EXPECT_EQ(mm->get_member("x")->as_integer()->get_value(), 1);
    EXPECT_EQ(mm->get_member("y")->as_integer()->get_value(), 2);
    EXPECT_EQ(mm->get_member("z")->as_integer()->get_value(), 3);
}

TEST_F(YamlParserTest, ParseNestedSequenceInMapping) {
    yaml_parser parser("items:\n  - one\n  - two\n  - three\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* items = result->as_mapping()->get_member("items");
    ASSERT_NE(items, nullptr);
    ASSERT_TRUE(items->is_sequence());
    EXPECT_EQ(items->as_sequence()->size(), 3);
}

TEST_F(YamlParserTest, ParseNestedMappingInSequence) {
    yaml_parser parser("- name: Alice\n  age: 30\n- name: Bob\n  age: 25\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 2);
    EXPECT_EQ(seq->get_element(0)->as_mapping()->get_member("name")->as_string()->get_value(), "Alice");
    EXPECT_EQ(seq->get_element(1)->as_mapping()->get_member("name")->as_string()->get_value(), "Bob");
}

TEST_F(YamlParserTest, ParseNestedFlowInBlock) {
    yaml_parser parser("matrix:\n  - [1, 2, 3]\n  - [4, 5, 6]\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* matrix = result->as_mapping()->get_member("matrix");
    ASSERT_NE(matrix, nullptr);
    ASSERT_TRUE(matrix->is_sequence());
    EXPECT_EQ(matrix->as_sequence()->size(), 2);
    EXPECT_TRUE(matrix->as_sequence()->get_element(0)->is_sequence());
    EXPECT_EQ(matrix->as_sequence()->get_element(0)->as_sequence()->get_style(), yaml_sequence::Flow);
}

TEST_F(YamlParserTest, ParseAnchorAndAlias) {
    yaml_parser parser("original: &anchor value\ncopy: *anchor\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto map = result->as_mapping();
    EXPECT_EQ(map->get_member("original")->as_string()->get_value(), "value");
    EXPECT_EQ(map->get_member("copy")->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseAnchorOnSequence) {
    yaml_parser parser("list: &mylist\n  - a\n  - b\nother: *mylist\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* other = result->as_mapping()->get_member("other");
    ASSERT_NE(other, nullptr);
    ASSERT_TRUE(other->is_sequence());
    EXPECT_EQ(other->as_sequence()->size(), 2);
}

TEST_F(YamlParserTest, ParseAnchorOnMapping) {
    yaml_parser parser("defaults: &def\n  color: red\n  size: large\nwidget:\n  <<: *def\n  shape: round\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* widget = result->as_mapping()->get_member("widget");
    ASSERT_NE(widget, nullptr);
    ASSERT_TRUE(widget->is_mapping());
    EXPECT_EQ(widget->as_mapping()->get_member("color")->as_string()->get_value(), "red");
    EXPECT_EQ(widget->as_mapping()->get_member("size")->as_string()->get_value(), "large");
    EXPECT_EQ(widget->as_mapping()->get_member("shape")->as_string()->get_value(), "round");
}

TEST_F(YamlParserTest, ParseTagLocal) {
    yaml_parser parser("!myscalar value");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->get_tag(), "myscalar");
    EXPECT_TRUE(result->is_string());
}

TEST_F(YamlParserTest, ParseTagGlobal) {
    yaml_parser parser("!!str value");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_FALSE(result->get_tag().empty());
    EXPECT_TRUE(result->is_string());
}

TEST_F(YamlParserTest, ParseTagVerbatim) {
    yaml_parser parser("!<tag:example.com,2024:mytype> value");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_EQ(result->get_tag(), "tag:example.com,2024:mytype");
}

TEST_F(YamlParserTest, ParseCommentInline) {
    yaml_parser parser("key: value # this is a comment\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("key")->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseCommentLine) {
    yaml_parser parser("# this is a comment\nkey: value\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("key")->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseCommentInSequence) {
    yaml_parser parser("# header\nitems:\n  - one  # first\n  - two  # second\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* items = result->as_mapping()->get_member("items");
    ASSERT_NE(items, nullptr);
    ASSERT_TRUE(items->is_sequence());
    EXPECT_EQ(items->as_sequence()->size(), 2);
}

TEST_F(YamlParserTest, ParseDocumentWithSeparators) {
    yaml_parser parser("---\nkey: value\n...\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("key")->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseMultipleDocuments) {
    yaml_parser parser("---\nfirst: doc\n---\nsecond: doc\n");
    auto docs = parser.parse_documents();
    ASSERT_EQ(docs.size(), 2);
    ASSERT_TRUE(docs[0]->is_mapping());
    EXPECT_TRUE(docs[0]->as_mapping()->has_member("first"));
    ASSERT_TRUE(docs[1]->is_mapping());
    EXPECT_TRUE(docs[1]->as_mapping()->has_member("second"));
}

TEST_F(YamlParserTest, ParseMultipleDocumentsWithEndMarker) {
    yaml_parser parser("---\nfirst: doc\n...\n---\nsecond: doc\n...\n");
    auto docs = parser.parse_documents();
    ASSERT_EQ(docs.size(), 2);
    EXPECT_TRUE(docs[0]->as_mapping()->has_member("first"));
    EXPECT_TRUE(docs[1]->as_mapping()->has_member("second"));
}

TEST_F(YamlParserTest, ParseMultipleDocumentsWithDirectives) {
    yaml_parser parser("%YAML 1.2\n---\nfirst: doc\n%TAG !e! tag:example.com:\n---\nsecond: doc\n");
    auto docs = parser.parse_documents();
    ASSERT_EQ(docs.size(), 2);
    EXPECT_TRUE(docs[0]->as_mapping()->has_member("first"));
    EXPECT_TRUE(docs[1]->as_mapping()->has_member("second"));
}

TEST_F(YamlParserTest, ParseComplexDocument) {
    string yaml = R"(---
name: MyProject
version: 2
enabled: true
config:
  host: localhost
  port: 8080
  features:
    - logging
    - caching
    - auth
tags:
  - name: stable
    value: yes
  - name: testing
    value: no
)";
    yaml_parser parser(yaml);
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto root = result->as_mapping();

    EXPECT_EQ(root->get_member("name")->as_string()->get_value(), "MyProject");
    EXPECT_EQ(root->get_member("version")->as_integer()->get_value(), 2);
    EXPECT_TRUE(root->get_member("enabled")->as_boolean()->get_value());

    auto* config = root->get_member("config");
    ASSERT_NE(config, nullptr);
    ASSERT_TRUE(config->is_mapping());
    EXPECT_EQ(config->as_mapping()->get_member("host")->as_string()->get_value(), "localhost");
    EXPECT_EQ(config->as_mapping()->get_member("port")->as_integer()->get_value(), 8080);

    auto* features = config->as_mapping()->get_member("features");
    ASSERT_NE(features, nullptr);
    ASSERT_TRUE(features->is_sequence());
    EXPECT_EQ(features->as_sequence()->size(), 3);

    auto* tags = root->get_member("tags");
    ASSERT_NE(tags, nullptr);
    ASSERT_TRUE(tags->is_sequence());
    EXPECT_EQ(tags->as_sequence()->size(), 2);
    EXPECT_EQ(tags->as_sequence()->get_element(0)->as_mapping()->get_member("name")->as_string()->get_value(),
              "stable");
    EXPECT_TRUE(tags->as_sequence()->get_element(0)->as_mapping()->get_member("value")->as_boolean()->get_value());
    EXPECT_FALSE(tags->as_sequence()->get_element(1)->as_mapping()->get_member("value")->as_boolean()->get_value());
}

TEST_F(YamlParserTest, ParseBOM) {
    string yaml = "\xEF\xBB\xBF"
                  "key: value\n";
    yaml_parser parser(yaml);
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("key")->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseDeeplyNested) {
    string yaml = R"(a:
  b:
    c:
      d:
        e: deep value
)";
    yaml_parser parser(yaml);
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    auto* level = result->as_mapping()
                          ->get_member("a")
                          ->as_mapping()
                          ->get_member("b")
                          ->as_mapping()
                          ->get_member("c")
                          ->as_mapping()
                          ->get_member("d")
                          ->as_mapping()
                          ->get_member("e");
    ASSERT_NE(level, nullptr);
    EXPECT_EQ(level->as_string()->get_value(), "deep value");
}

TEST_F(YamlParserTest, ParseEmptyDocument) {
    yaml_parser parser("");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseOnlyComments) {
    yaml_parser parser("# just a comment\n# another comment\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseExitWithDocumentEndMarker) {
    yaml_parser parser("...\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_null());
}

TEST_F(YamlParserTest, ParseTabInContent) {
    yaml_parser parser("\"hello\tworld\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
}

TEST_F(YamlParserTest, ParseTabIndentationThrows) {
    yaml_parser parser("\tkey: value\n");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseDuplicateAnchorThrows) {
    yaml_parser parser("a: &dup 1\nb: &dup 2\n");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseUndefinedAliasThrows) {
    yaml_parser parser("a: *undefined\n");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseTryParseValid) {
    yaml_parser parser("key: value\n");
    auto result = parser.try_parse();
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result.value()->is_mapping());
}

TEST_F(YamlParserTest, ParseTryParseInvalid) {
    yaml_parser parser("{key: value");
    auto result = parser.try_parse();
    EXPECT_FALSE(result.has_value());
}

TEST_F(YamlParserTest, ParseTryParseDocumentsValid) {
    yaml_parser parser("---\nfirst: doc\n---\nsecond: doc\n");
    auto docs = parser.try_parse_documents();
    ASSERT_TRUE(docs.has_value());
    EXPECT_EQ(docs.value().size(), 2);
}

TEST_F(YamlParserTest, ParseTryParseDocumentsInvalid) {
    yaml_parser parser("{key: value");
    auto docs = parser.try_parse_documents();
    EXPECT_FALSE(docs.has_value());
}

TEST_F(YamlParserTest, ParseIntegerLargeValue) {
    yaml_parser parser("9223372036854775807");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 9223372036854775807LL);
}

TEST_F(YamlParserTest, ParseIntegerNegativeLargeValue) {
    yaml_parser parser("-9223372036854775808");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
}

TEST_F(YamlParserTest, ParseSequenceWithNullEntry) {
    yaml_parser parser("- item1\n-\n- item3\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 3);
    EXPECT_TRUE(seq->get_element(0)->is_string());
    EXPECT_TRUE(seq->get_element(1)->is_null());
    EXPECT_TRUE(seq->get_element(2)->is_string());
}

TEST_F(YamlParserTest, ParseMappingWithNullValue) {
    yaml_parser parser("key:\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_TRUE(result->as_mapping()->get_member("key")->is_null());
}

TEST_F(YamlParserTest, ParseMappingWithNullKeyword) {
    yaml_parser parser("key: null\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_TRUE(result->as_mapping()->get_member("key")->is_null());
}

TEST_F(YamlParserTest, ParseSequenceWithCommentAtEnd) {
    yaml_parser parser("- one\n- two\n# trailing comment\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    EXPECT_EQ(result->as_sequence()->size(), 2);
}

TEST_F(YamlParserTest, ParseNullTildeInMapping) {
    yaml_parser parser("key: ~\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_TRUE(result->as_mapping()->get_member("key")->is_null());
}

TEST_F(YamlParserTest, ParseFloatIntegerLike) {
    yaml_parser parser("1.0");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_DOUBLE_EQ(result->as_float()->get_value(), 1.0);
}

TEST_F(YamlParserTest, ParseBooleanInFlowSequence) {
    yaml_parser parser("[true, false, yes, no, on, off]");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 6);
    EXPECT_TRUE(seq->get_element(0)->as_boolean()->get_value());
    EXPECT_FALSE(seq->get_element(1)->as_boolean()->get_value());
    EXPECT_TRUE(seq->get_element(2)->as_boolean()->get_value());
    EXPECT_FALSE(seq->get_element(3)->as_boolean()->get_value());
    EXPECT_TRUE(seq->get_element(4)->as_boolean()->get_value());
    EXPECT_FALSE(seq->get_element(5)->as_boolean()->get_value());
}

TEST_F(YamlParserTest, ParseTagsInSequence) {
    yaml_parser parser("- !str 123\n- !!int 456\n- value\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 3);
    EXPECT_EQ(seq->get_element(0)->get_tag(), "str");
    EXPECT_FALSE(seq->get_element(1)->get_tag().empty());
    EXPECT_TRUE(seq->get_element(2)->get_tag().empty());
}

TEST_F(YamlParserTest, ParseAnchorWithTag) {
    yaml_parser parser("key: &anchor !mytag value\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* val = result->as_mapping()->get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->get_anchor(), "anchor");
    EXPECT_EQ(val->get_tag(), "mytag");
    EXPECT_EQ(val->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseBlockScalarIndentHeader) {
    yaml_parser parser("|2+\n   line1\n   line2\n\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), " line1\n line2\n\n");
}

TEST_F(YamlParserTest, ParseBlockScalarChompingFirst) {
    yaml_parser parser("|-2\n   line1\n   line2\n\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), " line1\n line2");
}

TEST_F(YamlParserTest, ParseNullInFlowSequence) {
    yaml_parser parser("[null, ~, Null, NULL]");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    auto seq = result->as_sequence();
    EXPECT_EQ(seq->size(), 4);
    EXPECT_TRUE(seq->get_element(0)->is_null());
    EXPECT_TRUE(seq->get_element(1)->is_null());
    EXPECT_TRUE(seq->get_element(2)->is_null());
    EXPECT_TRUE(seq->get_element(3)->is_null());
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedBackslashEscape) {
    yaml_parser parser("\"path\\\\to\\\\file\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "path\\to\\file");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedBellEscape) {
    yaml_parser parser("\"bell\\ahere\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "bell\ahere");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedHexEscape) {
    yaml_parser parser("\"\\x41\\x42\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "AB");
}

TEST_F(YamlParserTest, ParseFlowSequenceWithNewlines) {
    yaml_parser parser("[\n  one,\n  two,\n  three\n]\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    EXPECT_EQ(result->as_sequence()->size(), 3);
}

TEST_F(YamlParserTest, ParseFlowMappingWithNewlines) {
    yaml_parser parser("{\n  key1: value1,\n  key2: value2\n}\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("key1")->as_string()->get_value(), "value1");
    EXPECT_EQ(result->as_mapping()->get_member("key2")->as_string()->get_value(), "value2");
}

TEST_F(YamlParserTest, ParseMappingSameLineValue) {
    yaml_parser parser("key: value\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("key")->as_string()->get_value(), "value");
}

TEST_F(YamlParserTest, ParseBooleanYAndNInMapping) {
    yaml_parser parser("a: y\nb: n\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_TRUE(result->as_mapping()->get_member("a")->as_boolean()->get_value());
    EXPECT_FALSE(result->as_mapping()->get_member("b")->as_boolean()->get_value());
}

TEST_F(YamlParserTest, ParseSequenceBlockNestedFlow) {
    yaml_parser parser("- [a, b]\n- [c, d]\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    EXPECT_EQ(result->as_sequence()->size(), 2);
    EXPECT_TRUE(result->as_sequence()->get_element(0)->is_sequence());
    EXPECT_TRUE(result->as_sequence()->get_element(1)->is_sequence());
}

TEST_F(YamlParserTest, ToStringRoundTripNull) {
    yaml_parser parser("null");
    auto result = parser.parse();
    EXPECT_EQ(result->to_string(), "null");
}

TEST_F(YamlParserTest, ToStringRoundTripBoolean) {
    yaml_parser parser("true");
    auto result = parser.parse();
    EXPECT_EQ(result->to_string(), "true");
}

TEST_F(YamlParserTest, ToStringRoundTripInteger) {
    yaml_parser parser("42");
    auto result = parser.parse();
    EXPECT_EQ(result->to_string(), "42");
}

TEST_F(YamlParserTest, ToStringRoundTripFloat) {
    yaml_parser parser("3.14");
    auto result = parser.parse();
    EXPECT_EQ(result->to_string(), "3.14");
}

TEST_F(YamlParserTest, ToStringRoundTripSequence) {
    yaml_parser parser("[1, 2, 3]");
    auto result = parser.parse();
    EXPECT_EQ(result->to_string(), "[1, 2, 3]");
}

TEST_F(YamlParserTest, ToStringRoundTripMapping) {
    yaml_parser parser("{a: 1, b: 2}");
    auto result = parser.parse();
    EXPECT_EQ(result->to_string(), "{a: 1, b: 2}");
}

TEST_F(YamlParserTest, ToDocumentBlockMapping) {
    yaml_parser parser("key: value\n");
    auto result = parser.parse();
    string doc = result->to_document();
    EXPECT_TRUE(doc.contains("key"));
    EXPECT_TRUE(doc.contains("value"));
}

TEST_F(YamlParserTest, ParseIntegerHexUppercase) {
    yaml_parser parser("0X1A");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 26);
}

TEST_F(YamlParserTest, ParseIntegerOctalUppercase) {
    yaml_parser parser("0O77");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 63);
}

TEST_F(YamlParserTest, ParseIntegerBinaryUppercase) {
    yaml_parser parser("0B1010");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_integer());
    EXPECT_EQ(result->as_integer()->get_value(), 10);
}

TEST_F(YamlParserTest, ParseFloatNegativeInfinityLong) {
    yaml_parser parser("-.infinity");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_float());
    EXPECT_TRUE(is_infinity(result->as_float()->get_value()));
    EXPECT_LT(result->as_float()->get_value(), 0);
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedSlashEscape) {
    yaml_parser parser("\"a\\/b\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "a/b");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedFormFeedEscape) {
    yaml_parser parser("\"col1\\fcol2\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "col1\fcol2");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedCarriageReturnEscape) {
    yaml_parser parser("\"line1\\rline2\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "line1\rline2");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedVerticalTabEscape) {
    yaml_parser parser("\"col1\\vcol2\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "col1\vcol2");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedEscapeEscape) {
    yaml_parser parser("\"esc\\eesc\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "esc\x1B"
                                                "esc");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedUnicodeSupplementaryPlane) {
    yaml_parser parser("\"\\U0001F600\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "\xF0\x9F\x98\x80");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedUnicodeMaxCodepoint) {
    yaml_parser parser("\"\\U0010FFFF\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "\xF4\x8F\xBF\xBF");
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedUnicodeOutOfRangeThrows) {
    yaml_parser parser("\"\\U00110000\"");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseTagInMappingValue) {
    yaml_parser parser("key: !mytag value\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    auto* val = result->as_mapping()->get_member("key");
    ASSERT_NE(val, nullptr);
    EXPECT_EQ(val->get_tag(), "mytag");
}

TEST_F(YamlParserTest, ParseTagInSequenceItem) {
    yaml_parser parser("- !important item1\n- item2\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_sequence());
    EXPECT_EQ(result->as_sequence()->get_element(0)->get_tag(), "important");
}

TEST_F(YamlParserTest, ParseDocumentStartWithContent) {
    yaml_parser parser("---\nvalue: 42\n");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    ASSERT_TRUE(result->is_mapping());
    EXPECT_EQ(result->as_mapping()->get_member("value")->as_integer()->get_value(), 42);
}

TEST_F(YamlParserTest, ParseFullYaml12Spec) {
    // Comprehensive YAML 1.2 document covering all major features:
    // null, boolean (with synonyms), integer (dec/hex/oct/bin), float (incl. specials),
    // string (all 5 styles), timestamps, sequences, mappings, anchors/aliases,
    // tags, comments, complex keys, merge keys, multiple documents, directives,
    // block scalar chomping, verbatim tags, empty collections
    const char* yaml = R"yaml(%YAML 1.2
---

string_plain: Hello, world!
string_quoted_single: 'It''s a string with ''single quotes'''
string_quoted_double: "It's a \"double quoted\" string\nwith newline"
string_folded: >
  This is a folded string.
  It will be one line with spaces,
  but newlines are replaced by spaces.
string_literal: |
  This is a literal block.
  Newlines are preserved.
  Even     extra   whitespace.

int_decimal: 42
int_hex: 0x2A
int_octal: 0o52
int_binary: 0b101010
float_scientific: 1.23e+4
float_decimal: 3.14159
inf: .inf
neginf: -.inf
nan: .nan

bool_true: true
bool_false: false
bool_yes: yes
bool_no: no
bool_on: on
bool_off: off

null_explicit: null
null_tilde: ~
null_empty:
null_capital: Null
null_upper: NULL

timestamp_utc: 2024-01-15T10:30:00Z
timestamp_date: 2024-01-15

list_inline: [1, 2, 3, "four"]
list_block:
  - apple
  - banana
  - carrot
  - &anchor_fruit orange
  - *anchor_fruit

map_inline: {key1: value1, key2: value2}
map_block:
  name: John Doe
  age: 30
  address:
    # street: 123 Main St
    city: Anytown
    country: Wonderland

nested:
  - name: Alice
    scores: [95, 87, 92]
  - name: Bob
    scores:
      math: 88
      english: 91

multiline_preserve: |2
    Indented literal block.
    Second line.
    Third line.

multiline_fold_strip: >-
  Folded block with stripping.
  Trailing newlines removed.

multiline_literal_keep: |+
  Literal block with keep.
  Trailing newlines preserved.


multiline_fold_keep: >+
  Folded block with keep chomping.
  Trailing newlines kept.


escaped_chars: "\b\t\n\f\r\"\\"

explicit_int: !!int "123"
explicit_bool: !!bool "true"
explicit_float: !!float "3.14"
custom_tag: !mytag "custom data"
verbatim_tag: !<tag:example.com,2019:app/type> "verbatim tag value"

base: &base
  name: Base
  version: 1.0
derived:
  <<: *base
  name: Derived

...
---
second_document: true
...
---
   third_document:
     - item1
     - item2
...
   mixed_flow_and_block:
      flow_seq_in_block: [a, b, {nested: true}]
      block_map_in_flow: {key: [1, 2, 3]}

   empty_seq: []
   empty_map: {}

   ? [complex, key]
     : complex value
   ? {a: 1, b: 2}
     : another complex value
   binary_data: !!binary "SGVsbG8sIFdvcmxkIQ=="
   weird_strings:
     colon_in_value: "key: value"
     braces: "{ not a map }"
     brackets: "[ not a seq ]"

---
!my!type
content: tagged node
...
)yaml";

    auto docs = yaml_parser(yaml).parse_documents();
    ASSERT_EQ(docs.size(), 5);

    auto doc0 = docs[0]->as_mapping();
    ASSERT_NE(doc0, nullptr);

    // Strings
    EXPECT_EQ(doc0->get_member("string_plain")->as_string()->get_value(), "Hello, world!");
    EXPECT_TRUE(doc0->get_member("string_quoted_double")->as_string()->get_value().find("double quoted") !=
                neforce::string::npos);

    // Integers
    EXPECT_EQ(doc0->get_member("int_decimal")->as_integer()->get_value(), 42);
    EXPECT_EQ(doc0->get_member("int_hex")->as_integer()->get_value(), 42);
    EXPECT_EQ(doc0->get_member("int_octal")->as_integer()->get_value(), 42);
    EXPECT_EQ(doc0->get_member("int_binary")->as_integer()->get_value(), 42);

    // Floats
    EXPECT_DOUBLE_EQ(doc0->get_member("float_scientific")->as_float()->get_value(), 12300.0);
    EXPECT_DOUBLE_EQ(doc0->get_member("float_decimal")->as_float()->get_value(), 3.14159);
    EXPECT_TRUE(is_infinity(doc0->get_member("inf")->as_float()->get_value()));
    EXPECT_TRUE(is_infinity(doc0->get_member("neginf")->as_float()->get_value()));
    EXPECT_TRUE(is_nan(doc0->get_member("nan")->as_float()->get_value()));

    // Booleans
    EXPECT_EQ(doc0->get_member("bool_true")->as_boolean()->get_value(), true);
    EXPECT_EQ(doc0->get_member("bool_false")->as_boolean()->get_value(), false);
    EXPECT_EQ(doc0->get_member("bool_yes")->as_boolean()->get_value(), true);
    EXPECT_EQ(doc0->get_member("bool_no")->as_boolean()->get_value(), false);
    EXPECT_EQ(doc0->get_member("bool_on")->as_boolean()->get_value(), true);
    EXPECT_EQ(doc0->get_member("bool_off")->as_boolean()->get_value(), false);

    // Nulls
    EXPECT_TRUE(doc0->get_member("null_explicit")->is_null());
    EXPECT_TRUE(doc0->get_member("null_tilde")->is_null());
    EXPECT_TRUE(doc0->get_member("null_empty")->is_null());
    EXPECT_TRUE(doc0->get_member("null_capital")->is_null());
    EXPECT_TRUE(doc0->get_member("null_upper")->is_null());

    // Timestamps
    EXPECT_TRUE(doc0->get_member("timestamp_utc")->is_timestamp());
    EXPECT_TRUE(doc0->get_member("timestamp_date")->is_string());
    EXPECT_EQ(doc0->get_member("timestamp_date")->as_string()->get_value(), "2024-01-15");

    // Sequence
    auto list_block = doc0->get_member("list_block")->as_sequence();
    ASSERT_NE(list_block, nullptr);
    EXPECT_EQ(list_block->size(), 5);
    EXPECT_EQ(list_block->get_element(0)->as_string()->get_value(), "apple");
    EXPECT_EQ(list_block->get_element(4)->as_string()->get_value(), "orange");

    // Flow sequence
    auto list_inline = doc0->get_member("list_inline")->as_sequence();
    ASSERT_NE(list_inline, nullptr);
    EXPECT_EQ(list_inline->size(), 4);

    // Mapping
    auto map_block = doc0->get_member("map_block")->as_mapping();
    ASSERT_NE(map_block, nullptr);
    EXPECT_EQ(map_block->get_member("name")->as_string()->get_value(), "John Doe");
    EXPECT_EQ(map_block->get_member("age")->as_integer()->get_value(), 30);
    auto address = map_block->get_member("address")->as_mapping();
    ASSERT_NE(address, nullptr);
    EXPECT_EQ(address->get_member("city")->as_string()->get_value(), "Anytown");

    // Nested structure
    auto nested = doc0->get_member("nested")->as_sequence();
    ASSERT_NE(nested, nullptr);
    EXPECT_EQ(nested->size(), 2);
    auto alice = nested->get_element(0)->as_mapping();
    EXPECT_EQ(alice->get_member("name")->as_string()->get_value(), "Alice");
    auto alice_scores = alice->get_member("scores")->as_sequence();
    EXPECT_EQ(alice_scores->size(), 3);

    // Merge key
    auto derived = doc0->get_member("derived")->as_mapping();
    ASSERT_NE(derived, nullptr);
    EXPECT_EQ(derived->get_member("name")->as_string()->get_value(), "Derived");
    EXPECT_FLOAT_EQ(derived->get_member("version")->as_float()->get_value(), 1.0f);

    // Block scalars
    auto lit_keep = doc0->get_member("multiline_literal_keep")->as_string();
    ASSERT_NE(lit_keep, nullptr);
    EXPECT_TRUE(lit_keep->get_value().find("Literal block with keep.") != neforce::string::npos);

    auto fold_keep = doc0->get_member("multiline_fold_keep")->as_string();
    ASSERT_NE(fold_keep, nullptr);
    EXPECT_TRUE(fold_keep->get_value().find("Folded block with keep") != neforce::string::npos);

    // Escaped characters
    auto escaped = doc0->get_member("escaped_chars")->as_string();
    ASSERT_NE(escaped, nullptr);
    EXPECT_TRUE(escaped->get_value().find('\b') != neforce::string::npos);
    EXPECT_TRUE(escaped->get_value().find('\t') != neforce::string::npos);
    EXPECT_TRUE(escaped->get_value().find('\n') != neforce::string::npos);

    // Explicit tags
    EXPECT_EQ(doc0->get_member("explicit_int")->as_string()->get_value(), "123");
    EXPECT_EQ(doc0->get_member("explicit_bool")->as_string()->get_value(), "true");
    EXPECT_EQ(doc0->get_member("explicit_float")->as_string()->get_value(), "3.14");
    EXPECT_EQ(doc0->get_member("custom_tag")->as_string()->get_value(), "custom data");
    EXPECT_EQ(doc0->get_member("verbatim_tag")->as_string()->get_value(), "verbatim tag value");

    auto doc1 = docs[1]->as_mapping();
    ASSERT_NE(doc1, nullptr);
    EXPECT_EQ(doc1->get_member("second_document")->as_boolean()->get_value(), true);

    auto doc2 = docs[2]->as_mapping();
    ASSERT_NE(doc2, nullptr);
    auto third_doc = doc2->get_member("third_document")->as_sequence();
    ASSERT_NE(third_doc, nullptr);
    EXPECT_EQ(third_doc->size(), 2);

    auto doc3 = docs[3]->as_mapping();
    ASSERT_NE(doc3, nullptr);

    // Empty collections
    auto empty_seq = doc3->get_member("empty_seq")->as_sequence();
    ASSERT_NE(empty_seq, nullptr);
    EXPECT_EQ(empty_seq->size(), 0);

    auto empty_map = doc3->get_member("empty_map")->as_mapping();
    ASSERT_NE(empty_map, nullptr);
    EXPECT_EQ(empty_map->get_members().size(), 0);

    // Complex keys
    EXPECT_TRUE(doc3->has_member("[complex, key]"));
    EXPECT_EQ(doc3->get_member("[complex, key]")->as_string()->get_value(), "complex value");
    EXPECT_TRUE(doc3->has_member("{a: 1, b: 2}"));
    EXPECT_EQ(doc3->get_member("{a: 1, b: 2}")->as_string()->get_value(), "another complex value");

    // Weird strings
    auto weird = doc3->get_member("weird_strings")->as_mapping();
    ASSERT_NE(weird, nullptr);
    EXPECT_EQ(weird->get_member("colon_in_value")->as_string()->get_value(), "key: value");
    EXPECT_EQ(weird->get_member("braces")->as_string()->get_value(), "{ not a map }");
    EXPECT_EQ(weird->get_member("brackets")->as_string()->get_value(), "[ not a seq ]");

    // Mixed flow and block
    auto mixed = doc3->get_member("mixed_flow_and_block")->as_mapping();
    ASSERT_NE(mixed, nullptr);
    auto flow_seq = mixed->get_member("flow_seq_in_block")->as_sequence();
    ASSERT_NE(flow_seq, nullptr);
    EXPECT_EQ(flow_seq->size(), 3);
    auto block_in_flow = mixed->get_member("block_map_in_flow")->as_mapping();
    ASSERT_NE(block_in_flow, nullptr);
    auto key_seq = block_in_flow->get_member("key")->as_sequence();
    ASSERT_NE(key_seq, nullptr);
    EXPECT_EQ(key_seq->size(), 3);

    auto doc4 = docs[4]->as_mapping();
    ASSERT_NE(doc4, nullptr);
    EXPECT_EQ(doc4->get_tag(), "my!type");
    EXPECT_EQ(doc4->get_member("content")->as_string()->get_value(), "tagged node");
}

TEST_F(YamlParserTest, ParseIntegerLeadingZeroThrows) {
    yaml_parser parser("07\n");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseIntegerLeadingZeroNegativeThrows) {
    yaml_parser parser("-07\n");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseIntegerLeadingZeroWithUnderscoreThrows) {
    yaml_parser parser("0_7\n");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedInvalidEscapeThrows) {
    yaml_parser parser("\"\\z\"");
    EXPECT_THROW(ignore = parser.parse(), yaml_exception);
}

TEST_F(YamlParserTest, ParseStringDoubleQuotedHexEscapeHighByte) {
    yaml_parser parser("\"\\xFF\"");
    auto result = parser.parse();
    ASSERT_NE(result, nullptr);
    EXPECT_TRUE(result->is_string());
    EXPECT_EQ(result->as_string()->get_value(), "\xC3\xBF");
}
