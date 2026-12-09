#include <NeForce/core/file/env/env_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class EnvParserTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(EnvParserTest, ParseEmpty) {
    env_parser parser("");
    env_document doc = parser.parse();
    EXPECT_TRUE(doc.get_variables().empty());
}

TEST_F(EnvParserTest, ParseSimpleKeyValue) {
    env_parser parser("KEY=value");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseMultipleKeyValues) {
    env_parser parser("A=1\nB=2\nC=3");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_variables().size(), 3);
    EXPECT_EQ(doc.get_int("A"), 1);
    EXPECT_EQ(doc.get_int("C"), 3);
}

TEST_F(EnvParserTest, ParseDoubleQuotedValue) {
    env_parser parser("KEY=\"hello world\"");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "hello world");
    EXPECT_EQ(doc.get_variable("KEY")->as_variable().get_quote_type(), env_variable::Double);
}

TEST_F(EnvParserTest, ParseSingleQuotedValue) {
    env_parser parser("KEY='hello world'");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "hello world");
    EXPECT_EQ(doc.get_variable("KEY")->as_variable().get_quote_type(), env_variable::Single);
}

TEST_F(EnvParserTest, ParseUnquotedStopsAtSpace) {
    env_parser parser("KEY=value with spaces");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseExportedVariable) {
    env_parser parser("export KEY=value");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "value");
    EXPECT_TRUE(doc.get_variable("KEY")->as_variable().is_exported());
}

TEST_F(EnvParserTest, ParseExportWithoutSpaceIsKey) {
    env_parser parser("exportKEY=value");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("exportKEY"), "value");
}

TEST_F(EnvParserTest, ParseComment) {
    env_parser parser("# this is a comment\nKEY=value");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_comments().size(), 1);
    EXPECT_EQ(doc.get_comments()[0], "this is a comment");
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseBlankLines) {
    env_parser parser("\n\nKEY=value\n\n");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_variables().size(), 1);
    EXPECT_TRUE(doc.get_comments().empty());
}

TEST_F(EnvParserTest, ParseEmptyValue) {
    env_parser parser("KEY=");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "");
}

TEST_F(EnvParserTest, ParseDoubleQuotedEscapes) {
    env_parser parser("KEY=\"a\\nb\\tc\\\\d\\\"e\"");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "a\nb\tc\\d\"e");
}

TEST_F(EnvParserTest, ParseDoubleQuotedUnknownEscapePreserved) {
    env_parser parser("KEY=\"a\\qb\"");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "a\\qb");
}

TEST_F(EnvParserTest, ParseSingleQuotedEscapedQuote) {
    env_parser parser("KEY='it'\\''s'");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "it's");
}

TEST_F(EnvParserTest, ParseSingleQuotedKeepsBackslash) {
    env_parser parser("KEY='C:\\path\\file'");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "C:\\path\\file");
}

TEST_F(EnvParserTest, ParseNumericAndBoolean) {
    env_parser parser("INT=42\nBIG=1234567890123\nFP=2.5\nBOOL=true");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_int("INT"), 42);
    EXPECT_EQ(doc.get_int64("BIG"), 1234567890123);
    EXPECT_DOUBLE_EQ(doc.get_double("FP"), 2.5);
    EXPECT_TRUE(doc.get_bool("BOOL"));
}

TEST_F(EnvParserTest, ParseNoEqualsSign) {
    env_parser parser("NO_EQUALS\nKEY=value");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_variables().size(), 1);
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseEmptyVariableName) {
    env_parser parser("=value\nKEY=value");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_variables().size(), 1);
}

TEST_F(EnvParserTest, ParseTrailingCommentAfterQuoted) {
    env_parser parser("KEY=\"value\" # ignored");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseInlineHashEndsUnquoted) {
    env_parser parser("KEY=value#suffix");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseCRLF) {
    env_parser parser("A=1\r\nB=2\r\n");
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_int("A"), 1);
    EXPECT_EQ(doc.get_int("B"), 2);
}

TEST_F(EnvParserTest, TryParseValid) {
    env_parser parser("KEY=value");
    auto result = parser.try_parse();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result->get_string("KEY"), "value");
}

TEST_F(EnvParserTest, ParseBorrowedText) {
    const string text = "A=1\nB=\"x y\"";
    env_parser parser(text.view());
    env_document doc = parser.parse();
    EXPECT_EQ(doc.get_int("A"), 1);
    EXPECT_EQ(doc.get_string("B"), "x y");
}

TEST_F(EnvParserTest, ParseOwnedText) {
    env_document doc = env_parser(string("A=1\nB=value")).parse();
    EXPECT_EQ(doc.get_int("A"), 1);
    EXPECT_EQ(doc.get_string("B"), "value");
}

TEST_F(EnvParserTest, ParseComplexDocument) {
    const string text = "# app configuration\n"
                        "APP_NAME=\"My App\"\n"
                        "PORT=8080\n"
                        "export DEBUG=true\n"
                        "RATIO=0.75\n"
                        "QUOTED='single value'\n";
    env_document doc = env_parser(text.view()).parse();
    EXPECT_EQ(doc.get_string("APP_NAME"), "My App");
    EXPECT_EQ(doc.get_int("PORT"), 8080);
    EXPECT_TRUE(doc.get_bool("DEBUG"));
    EXPECT_TRUE(doc.get_variable("DEBUG")->as_variable().is_exported());
    EXPECT_DOUBLE_EQ(doc.get_double("RATIO"), 0.75);
    EXPECT_EQ(doc.get_string("QUOTED"), "single value");
    EXPECT_EQ(doc.get_comments().size(), 1);
}
