#include <NeForce/core/file/ini/ini_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class IniParserTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IniParserTest, ParseEmpty) {
    ini_parser parser("");
    ini_document doc = parser.parse();
    EXPECT_TRUE(doc.get_global_section().valid());
    EXPECT_TRUE(doc.get_sections().empty());
}

TEST_F(IniParserTest, ParseGlobalKeyValue) {
    ini_parser parser("key = value");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key"), "value");
}

TEST_F(IniParserTest, ParseMultipleGlobalKeyValues) {
    ini_parser parser("key1 = value1\nkey2 = value2");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key1"), "value1");
    EXPECT_EQ(doc.get_global_section().get_string("key2"), "value2");
}

TEST_F(IniParserTest, ParseSection) {
    ini_parser parser("[database]\nhost = localhost");
    ini_document doc = parser.parse();
    ASSERT_TRUE(doc.has_section("database"));
    EXPECT_EQ(doc.get_section("database").get_string("host"), "localhost");
}

TEST_F(IniParserTest, ParseMultipleSections) {
    ini_parser parser("[s1]\na = 1\n[s2]\nb = 2");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_sections().size(), 2);
    EXPECT_EQ(doc.get_section("s1").get_string("a"), "1");
    EXPECT_EQ(doc.get_section("s2").get_string("b"), "2");
}

TEST_F(IniParserTest, ParseGlobalAndSection) {
    ini_parser parser("global_key = global_value\n[database]\nhost = localhost");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("global_key"), "global_value");
    EXPECT_EQ(doc.get_section("database").get_string("host"), "localhost");
}

TEST_F(IniParserTest, ParseTrimsSpaces) {
    ini_parser parser("  key  =   value with spaces   ");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key"), "value with spaces");
}

TEST_F(IniParserTest, ParseQuotedValues) {
    ini_parser parser("a = \"quoted value\"\nb = 'single quoted'");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("", "a"), "quoted value");
    EXPECT_EQ(doc.get_string("", "b"), "single quoted");
}

TEST_F(IniParserTest, ParseComments) {
    ini_parser parser("; semicolon\n# hash\nkey = value");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key"), "value");
}

TEST_F(IniParserTest, ParseInlineCommentIsValue) {
    ini_parser parser("key = value ; inline comment");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key"), "value ; inline comment");
}

TEST_F(IniParserTest, ParseEmptyLines) {
    ini_parser parser("\n\nkey = value\n\n");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key"), "value");
}

TEST_F(IniParserTest, ParseNoEqualsSignIgnored) {
    ini_parser parser("no equal sign\nkey = value");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().size(), 1);
}

TEST_F(IniParserTest, ParseEmptyKeyIgnored) {
    ini_parser parser(" = value\nkey = value");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().size(), 1);
}

TEST_F(IniParserTest, ParseDuplicateKeyOverwrites) {
    ini_parser parser("key = first\nkey = second");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().size(), 1);
    EXPECT_EQ(doc.get_global_section().get_string("key"), "second");
}

TEST_F(IniParserTest, ParseDuplicateSectionResets) {
    ini_parser parser("[s]\na = 1\n[s]\nb = 2");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_sections().size(), 1);
    EXPECT_FALSE(doc.get_section("s").has_property("a"));
    EXPECT_EQ(doc.get_section("s").get_string("b"), "2");
}

TEST_F(IniParserTest, ParseValueWithEquals) {
    ini_parser parser("key = a=b=c");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_global_section().get_string("key"), "a=b=c");
}

TEST_F(IniParserTest, ParseCRLF) {
    ini_parser parser("a = 1\r\n[s]\r\nb = 2\r\n");
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("", "a"), "1");
    EXPECT_EQ(doc.get_string("s", "b"), "2");
}

TEST_F(IniParserTest, TryParseValid) {
    ini_parser parser("[s]\nk = v");
    auto result = parser.try_parse();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->get_string("s", "k"), "v");
}

TEST_F(IniParserTest, ParseBorrowedText) {
    const string text = "[db]\nhost = localhost\nport = 5432";
    ini_parser parser(text.view());
    ini_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("db", "host"), "localhost");
    EXPECT_EQ(doc.get_int("db", "port"), 5432);
}

TEST_F(IniParserTest, ParseOwnedText) {
    ini_document doc = ini_parser(string("[db]\nhost = localhost")).parse();
    EXPECT_EQ(doc.get_string("db", "host"), "localhost");
}

TEST_F(IniParserTest, ParseComplexDocument) {
    const string text = "global = 1\n"
                        "; comment\n"
                        "[database]\n"
                        "host = localhost\n"
                        "port = 5432\n"
                        "enabled = true\n"
                        "[logging]\n"
                        "level = \"debug\"\n"
                        "path = 'a b'\n";
    ini_document doc = ini_parser(text.view()).parse();
    EXPECT_EQ(doc.get_int("", "global"), 1);
    EXPECT_EQ(doc.get_string("database", "host"), "localhost");
    EXPECT_EQ(doc.get_int("database", "port"), 5432);
    EXPECT_TRUE(doc.get_bool("database", "enabled"));
    EXPECT_EQ(doc.get_string("logging", "level"), "debug");
    EXPECT_EQ(doc.get_string("logging", "path"), "a b");
    EXPECT_EQ(doc.get_sections().size(), 2);
}

TEST_F(IniParserTest, ParseToString) {
    ini_parser parser("g = 1\n[s]\nk = v");
    const ini_document doc = parser.parse();
    EXPECT_EQ(doc.to_string(), "g = 1\n\n[s]\nk = v\n\n");
}
