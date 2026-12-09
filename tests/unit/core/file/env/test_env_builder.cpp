#include <NeForce/core/file/env/env_builder.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class EnvBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(EnvBuilderTest, BuildSimple) {
    env_builder builder;
    builder.add("KEY", "value");
    env_document doc = builder.build();
    EXPECT_EQ(doc.get_string("KEY"), "value");
}

TEST_F(EnvBuilderTest, BuildKeyValueApi) {
    env_builder builder;
    builder.key("A").value("x").key("B").value(2);
    env_document doc = builder.build();
    EXPECT_EQ(doc.get_string("A"), "x");
    EXPECT_EQ(doc.get_int("B"), 2);
}

TEST_F(EnvBuilderTest, BuildNumericValues) {
    env_builder builder;
    builder.add("INT", 42);
    builder.add("BIG", int64_t{1234567890123});
    builder.add("FP", 2.5);
    builder.add("BOOL", true);
    env_document doc = builder.build();
    EXPECT_EQ(doc.get_int("INT"), 42);
    EXPECT_EQ(doc.get_int64("BIG"), 1234567890123);
    EXPECT_DOUBLE_EQ(doc.get_double("FP"), 2.5);
    EXPECT_TRUE(doc.get_bool("BOOL"));
}

TEST_F(EnvBuilderTest, BuildDoubleWithPrecision) {
    env_builder builder;
    builder.key("PI").value(3.14159, 2);
    EXPECT_EQ(builder.build().get_string("PI"), "3.14");
}

TEST_F(EnvBuilderTest, BuildQuotedValues) {
    env_builder builder;
    builder.key("S").single_quoted().value("a b");
    builder.key("D").double_quoted().value("x\ny");
    env_document doc = builder.build();
    EXPECT_EQ(doc.get_string("S"), "a b");
    EXPECT_EQ(doc.get_string("D"), "x\ny");
    EXPECT_EQ(doc.get_variable("S")->as_variable().get_quote_type(), env_variable::Single);
    EXPECT_EQ(doc.get_variable("D")->as_variable().get_quote_type(), env_variable::Double);
}

TEST_F(EnvBuilderTest, BuildExported) {
    env_builder builder;
    builder.add_export("PATH", "/bin");
    builder.key("PLAIN").exported().value("v");
    env_document doc = builder.build();
    EXPECT_TRUE(doc.get_variable("PATH")->as_variable().is_exported());
    EXPECT_TRUE(doc.get_variable("PLAIN")->as_variable().is_exported());
}

TEST_F(EnvBuilderTest, BuildCommentsAndBlankLine) {
    env_builder builder;
    builder.comment("first").blank_line().comment("second");
    env_document doc = builder.build();
    EXPECT_EQ(doc.get_comments().size(), 3);
    EXPECT_EQ(doc.get_comments()[0], "first");
    EXPECT_EQ(doc.get_comments()[1], "");
    EXPECT_EQ(doc.get_comments()[2], "second");
}

TEST_F(EnvBuilderTest, BuildToString) {
    env_builder builder;
    builder.comment("c").add("A", 1).add_export("B", "x");
    const string text = builder.build().to_string();
    EXPECT_NE(text.find("# c"), string::npos);
    EXPECT_NE(text.find("A=1"), string::npos);
    EXPECT_NE(text.find("export B=x"), string::npos);
}

TEST_F(EnvBuilderTest, BuildThrowsWithoutKey) {
    env_builder builder;
    EXPECT_THROW(builder.value("x"), env_exception);
}

TEST_F(EnvBuilderTest, BuildMove) {
    env_builder builder;
    builder.add("KEY", "value");
    env_document doc = builder.build();
    EXPECT_EQ(doc.get_string("KEY"), "value");
}
