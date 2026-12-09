#include <NeForce/core/file/env/env_value.hpp>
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
