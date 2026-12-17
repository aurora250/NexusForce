#include <NeForce/core/file/env/env_value.hpp>
#include <NeForce/core/utility/packages.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class EnvValueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(EnvValueTest, EnvVariableType) {
    env_document doc;
    doc.set_variable("KEY", "value");
    const env_variable var = doc.get_variable("KEY")->as_variable();
    EXPECT_EQ(var.type(), env_value::kind::variable);
    EXPECT_TRUE(var.is_variable());
}

TEST_F(EnvValueTest, EnvVariableGetValue) {
    env_document doc;
    doc.set_variable("KEY", "test_value");
    EXPECT_EQ(doc.get_variable("KEY")->as_variable().get_value(), "test_value");
    EXPECT_EQ(doc.get_variable("KEY")->element_count(), 10);
}

TEST_F(EnvValueTest, EnvVariableQuoteType) {
    env_document doc;
    doc.set_variable("NONE", "value", env_variable::None);
    doc.set_variable("SINGLE", "value", env_variable::Single);
    doc.set_variable("DOUBLE", "value", env_variable::Double);

    EXPECT_EQ(doc.get_variable("NONE")->as_variable().get_quote_type(), env_variable::None);
    EXPECT_EQ(doc.get_variable("SINGLE")->as_variable().get_quote_type(), env_variable::Single);
    EXPECT_EQ(doc.get_variable("DOUBLE")->as_variable().get_quote_type(), env_variable::Double);
}

TEST_F(EnvValueTest, EnvVariableExported) {
    env_document doc;
    doc.set_variable("EXPORTED", "value", env_variable::None, true);
    doc.set_variable("PLAIN", "value");

    EXPECT_TRUE(doc.get_variable("EXPORTED")->as_variable().is_exported());
    EXPECT_FALSE(doc.get_variable("PLAIN")->as_variable().is_exported());
}

TEST_F(EnvValueTest, EnvVariableGetInt) {
    env_document doc;
    doc.set_variable("A", "42");
    doc.set_variable("B", "not_a_number");
    doc.set_variable("C", "-10");
    EXPECT_EQ(doc.get_variable("A")->as_variable().get_int(), 42);
    EXPECT_EQ(doc.get_variable("B")->as_variable().get_int(), 0);
    EXPECT_EQ(doc.get_variable("B")->as_variable().get_int(7), 7);
    EXPECT_EQ(doc.get_variable("C")->as_variable().get_int(), -10);
}

TEST_F(EnvValueTest, EnvVariableGetInt64) {
    env_document doc;
    doc.set_variable("A", "1234567890123");
    EXPECT_EQ(doc.get_variable("A")->as_variable().get_int64(), 1234567890123);
    EXPECT_EQ(doc.get_variable("MISSING"), nullptr);
}

TEST_F(EnvValueTest, EnvVariableGetDouble) {
    env_document doc;
    doc.set_variable("A", "3.5");
    doc.set_variable("B", "not_a_number");
    EXPECT_DOUBLE_EQ(doc.get_variable("A")->as_variable().get_double(), 3.5);
    EXPECT_DOUBLE_EQ(doc.get_variable("B")->as_variable().get_double(1.5), 1.5);
}

TEST_F(EnvValueTest, EnvVariableGetBool) {
    env_document doc;
    doc.set_variable("T", "true");
    doc.set_variable("F", "false");
    doc.set_variable("BAD", "x");
    EXPECT_TRUE(doc.get_variable("T")->as_variable().get_bool());
    EXPECT_FALSE(doc.get_variable("F")->as_variable().get_bool());
    EXPECT_TRUE(doc.get_variable("BAD")->as_variable().get_bool(true));
}

TEST_F(EnvValueTest, EnvVariableToString) {
    env_document doc;
    doc.set_variable("A", "value");
    doc.set_variable("B", "a b", env_variable::Single);
    doc.set_variable("C", "x\ny", env_variable::Double);
    doc.set_variable("D", "v", env_variable::None, true);

    EXPECT_EQ(doc.get_variable("A")->as_variable().to_string(), "value");
    EXPECT_EQ(doc.get_variable("B")->as_variable().to_string(), "a b");
    EXPECT_EQ(doc.get_variable("C")->as_variable().to_string(), "x\ny");
    EXPECT_EQ(doc.get_variable("D")->as_variable().to_string(), "v");
    EXPECT_EQ(doc.get_variable("A")->to_string(), "value");
    EXPECT_EQ(doc.get_variable("B")->to_string(), "'a b'");
    EXPECT_EQ(doc.get_variable("C")->to_string(), "\"x\\ny\"");
    EXPECT_EQ(doc.get_variable("D")->to_string(), "export v");
}

TEST_F(EnvValueTest, EnvDocumentGetVariables) {
    env_document doc;
    doc.set_variable("KEY1", "value1");
    doc.set_variable("KEY2", "value2");
    EXPECT_EQ(doc.get_variables().size(), 2);
    size_t count = 0;
    for (const env_member& member: doc.get_variables()) {
        EXPECT_FALSE(member.key().empty());
        ++count;
    }
    EXPECT_EQ(count, 2);
}

TEST_F(EnvValueTest, EnvDocumentGetVariable) {
    env_document doc;
    doc.set_variable("DATABASE_URL", "localhost");
    ASSERT_NE(doc.get_variable("DATABASE_URL"), nullptr);
    EXPECT_EQ(doc.get_variable("DATABASE_URL")->as_variable().get_value(), "localhost");
    EXPECT_EQ(doc.get_variable("NONEXISTENT"), nullptr);
}

TEST_F(EnvValueTest, EnvDocumentHasVariable) {
    env_document doc;
    doc.set_variable("EXISTS", "value");
    EXPECT_TRUE(doc.has_variable("EXISTS"));
    EXPECT_FALSE(doc.has_variable("DOES_NOT_EXIST"));
}

TEST_F(EnvValueTest, EnvDocumentRemoveVariable) {
    env_document doc;
    doc.set_variable("A", "1");
    doc.set_variable("B", "2");
    doc.set_variable("C", "3");
    doc.remove_variable("B");
    EXPECT_FALSE(doc.has_variable("B"));
    EXPECT_EQ(doc.get_variables().size(), 2);
    EXPECT_EQ(doc.get_string("A"), "1");
    EXPECT_EQ(doc.get_string("C"), "3");
}

TEST_F(EnvValueTest, EnvDocumentSetVariableOverwrites) {
    env_document doc;
    doc.set_variable("KEY", "initial");
    doc.set_variable("KEY", "updated", env_variable::Double);
    EXPECT_EQ(doc.get_string("KEY"), "updated");
    EXPECT_EQ(doc.get_variables().size(), 1);
    EXPECT_EQ(doc.get_variable("KEY")->as_variable().get_quote_type(), env_variable::Double);
}

TEST_F(EnvValueTest, EnvDocumentAddComment) {
    env_document doc;
    doc.add_comment("This is a comment");
    doc.add_comment("Another comment");
    EXPECT_EQ(doc.get_comments().size(), 2);
    EXPECT_EQ(doc.get_comments()[0], "This is a comment");
    EXPECT_EQ(doc.get_comments()[1], "Another comment");
}

TEST_F(EnvValueTest, EnvDocumentGetString) {
    env_document doc;
    doc.set_variable("NAME", "John");
    EXPECT_EQ(doc.get_string("NAME"), "John");
    EXPECT_EQ(doc.get_string("NONEXISTENT"), "");
    EXPECT_EQ(doc.get_string("NONEXISTENT", "default"), "default");
}

TEST_F(EnvValueTest, EnvDocumentGetInt) {
    env_document doc;
    doc.set_variable("TIMEOUT", "30");
    EXPECT_EQ(doc.get_int("TIMEOUT"), 30);
    EXPECT_EQ(doc.get_int("NONEXISTENT"), 0);
    EXPECT_EQ(doc.get_int("NONEXISTENT", 60), 60);
}

TEST_F(EnvValueTest, EnvDocumentGetInt64) {
    env_document doc;
    doc.set_variable("BIG", "1234567890123");
    EXPECT_EQ(doc.get_int64("BIG"), 1234567890123);
    EXPECT_EQ(doc.get_int64("NONEXISTENT", 999), 999);
}

TEST_F(EnvValueTest, EnvDocumentGetDouble) {
    env_document doc;
    doc.set_variable("RATIO", "0.75");
    EXPECT_DOUBLE_EQ(doc.get_double("RATIO"), 0.75);
    EXPECT_DOUBLE_EQ(doc.get_double("NONEXISTENT"), 0.0);
    EXPECT_DOUBLE_EQ(doc.get_double("NONEXISTENT", 1.0), 1.0);
}

TEST_F(EnvValueTest, EnvDocumentGetBool) {
    env_document doc;
    doc.set_variable("ENABLED", "true");
    EXPECT_TRUE(doc.get_bool("ENABLED"));
    EXPECT_FALSE(doc.get_bool("NONEXISTENT"));
    EXPECT_TRUE(doc.get_bool("NONEXISTENT", true));
}

TEST_F(EnvValueTest, EnvDocumentMoveConstructor) {
    env_document doc;
    doc.set_variable("KEY", "value");
    doc.add_comment("comment");
    env_document moved(move(doc));
    EXPECT_TRUE(moved.has_variable("KEY"));
    EXPECT_EQ(moved.get_string("KEY"), "value");
    EXPECT_EQ(moved.get_comments().size(), 1);
}

TEST_F(EnvValueTest, EnvDocumentMoveAssignment) {
    env_document doc1;
    doc1.set_variable("KEY1", "value1");
    env_document doc2;
    doc2.set_variable("KEY2", "value2");
    doc2 = move(doc1);
    EXPECT_TRUE(doc2.has_variable("KEY1"));
    EXPECT_FALSE(doc2.has_variable("KEY2"));
}

TEST_F(EnvValueTest, EnvDocumentToString) {
    env_document doc;
    doc.add_comment("Configuration file");
    doc.set_variable("APP_NAME", "MyApp");
    doc.set_variable("PORT", "8080");
    const string result = doc.to_string();
    EXPECT_NE(result.find("# Configuration file"), string::npos);
    EXPECT_NE(result.find("APP_NAME=MyApp"), string::npos);
    EXPECT_NE(result.find("PORT=8080"), string::npos);
}

TEST_F(EnvValueTest, EnvDocumentToStringEmpty) {
    env_document doc;
    EXPECT_EQ(doc.to_string(), "");
}

TEST_F(EnvValueTest, InlineAndLongNamesValuesAndQuotes) {
    env_document doc;
    doc.set_variable("", "empty-name");
    doc.set_variable("a", "one");
    doc.set_variable("ab", "two");
    doc.set_variable("abc", "three");
    doc.set_variable("abcd", "four");
    doc.set_variable("eightchr", "0123456789abcd");
    doc.set_variable("long_variable_name_over_8", "0123456789abcde");
    doc.set_variable("SINGLE_QUOTE", "it's", env_variable::Single);
    doc.set_variable("EXPORTED_DOUBLE", "value", env_variable::Double, true);
    doc.set_variable("UNKNOWN_QUOTE", "plain", static_cast<env_variable::quote_type>(99));

    EXPECT_EQ(doc.get_string(""), "empty-name");
    EXPECT_EQ(doc.get_string("a"), "one");
    EXPECT_EQ(doc.get_string("ab"), "two");
    EXPECT_EQ(doc.get_string("abc"), "three");
    EXPECT_EQ(doc.get_string("abcd"), "four");
    EXPECT_EQ(doc.get_string("eightchr"), "0123456789abcd");
    EXPECT_EQ(doc.get_string("long_variable_name_over_8"), "0123456789abcde");
    EXPECT_EQ(doc.get_variable("SINGLE_QUOTE")->to_string(), "'it'\\''s'");
    EXPECT_EQ(doc.get_variable("EXPORTED_DOUBLE")->to_string(), "export \"value\"");
    EXPECT_EQ(doc.get_variable("UNKNOWN_QUOTE")->as_variable().get_quote_type(), env_variable::None);
    EXPECT_EQ(doc.get_variable("UNKNOWN_QUOTE")->to_document(), "plain");
    EXPECT_EQ(doc.get_variable("EXPORTED_DOUBLE")->as_variable().get_int(9), 9);
    EXPECT_EQ(doc.get_variable("EXPORTED_DOUBLE")->as_variable().get_int64(8), 8);
    EXPECT_DOUBLE_EQ(doc.get_variable("EXPORTED_DOUBLE")->as_variable().get_double(7.5), 7.5);
    EXPECT_TRUE(doc.get_variable("EXPORTED_DOUBLE")->as_variable().get_bool(true));

    const env_value direct = env_value::make_variable("0123456789abcdefghij", env_quote::single, true);
    EXPECT_TRUE(direct.is_variable());
    EXPECT_EQ(direct.element_count(), 20u);
    EXPECT_EQ(direct.to_string(), "export '0123456789abcdefghij'");
    EXPECT_EQ(direct.to_document(), "export '0123456789abcdefghij'");
}

TEST_F(EnvValueTest, IndexBuildGrowOverwriteAndRemove) {
    env_document doc;
    for (int i = 0; i < 40; ++i) {
        const string index_text = uinteger32::to_string(static_cast<uint32_t>(i));
        doc.set_variable("VAR_" + index_text, "value_" + index_text);
    }
    for (int i = 0; i < 40; i += 4) {
        const string index_text = uinteger32::to_string(static_cast<uint32_t>(i));
        doc.set_variable("VAR_" + index_text, "updated_" + index_text, env_variable::Single);
    }
    EXPECT_EQ(doc.get_variables().size(), 40u);
    for (int i = 0; i < 40; ++i) {
        const string index_text = uinteger32::to_string(static_cast<uint32_t>(i));
        const string key = "VAR_" + index_text;
        const string expected = i % 4 == 0 ? "updated_" + index_text : "value_" + index_text;
        EXPECT_EQ(doc.get_string(key.view()), expected) << i;
    }
    EXPECT_FALSE(doc.has_variable("var_0"));
    EXPECT_FALSE(doc.has_variable("VAR_40"));

    doc.remove_variable("DOES_NOT_EXIST");
    EXPECT_EQ(doc.get_variables().size(), 40u);
    doc.remove_variable("VAR_0");
    EXPECT_FALSE(doc.has_variable("VAR_0"));
    EXPECT_EQ(doc.get_variables().size(), 39u);
    EXPECT_TRUE(doc.has_variable("VAR_39"));
    doc.remove_variable("VAR_39");
    EXPECT_FALSE(doc.has_variable("VAR_39"));
    EXPECT_EQ(doc.get_string("VAR_20"), "updated_20");
    EXPECT_EQ(doc.get_variables().size(), 38u);
    const env_variables variables = doc.get_variables();
    EXPECT_EQ(variables.get(100), nullptr);
    EXPECT_EQ(variables.begin()->key(), "VAR_1");

    env_document rebuilt;
    for (int i = 0; i < 20; ++i) {
        const string index_text = uinteger32::to_string(static_cast<uint32_t>(i));
        rebuilt.set_variable("ITEM_" + index_text, index_text);
    }
    rebuilt.remove_variable("ITEM_5");
    rebuilt.set_variable("REBUILT", "yes");
    EXPECT_EQ(rebuilt.get_variables().size(), 20u);
    EXPECT_EQ(rebuilt.get_string("REBUILT"), "yes");
    EXPECT_FALSE(rebuilt.has_variable("ITEM_5"));
    EXPECT_EQ(rebuilt.get_string("ITEM_19"), "19");
}

TEST_F(EnvValueTest, CommentsGrowthAndOutputFormatting) {
    env_document doc;
    EXPECT_TRUE(doc.get_comments().empty());
    EXPECT_EQ(doc.get_comments().begin(), nullptr);
    EXPECT_EQ(doc.get_comments().end(), nullptr);
    EXPECT_TRUE(doc.get_variables().empty());
    EXPECT_EQ(doc.get_variables().get(0), nullptr);
    EXPECT_EQ(doc.to_string(), "");

    doc.reserve(1024);
    for (int i = 0; i < 20; ++i) {
        doc.add_comment("comment_" + uinteger32::to_string(static_cast<uint32_t>(i)));
    }
    doc.add_comment("");
    doc.set_variable("KEY", "value");
    doc.set_variable("QUOTED", "a b", env_variable::Single);
    doc.set_variable("EXPORT", "v", env_variable::None, true);
    const env_comments comments = doc.get_comments();
    EXPECT_EQ(comments.size(), 21u);
    EXPECT_EQ(comments[0], "comment_0");
    EXPECT_EQ(comments[20], "");

    const string text = doc.to_string();
    EXPECT_TRUE(text.starts_with("# comment_0\n# comment_1\n"));
    EXPECT_TRUE(text.contains("# \n\nKEY=value\n"));
    EXPECT_TRUE(text.contains("QUOTED='a b'\n"));
    EXPECT_TRUE(text.contains("export EXPORT=v\n"));
    EXPECT_EQ(doc.get_variable("KEY")->as_variable().to_string(), "value");
}
