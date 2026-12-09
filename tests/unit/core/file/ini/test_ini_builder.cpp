#include <NeForce/core/file/ini/ini_builder.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class IniBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IniBuilderTest, BuildGlobalString) {
    ini_builder builder;
    builder.key("key").value("value");
    EXPECT_EQ(builder.build().get_global_section().get_string("key"), "value");
}

TEST_F(IniBuilderTest, BuildGlobalCString) {
    ini_builder builder;
    builder.key("key").value("value");
    EXPECT_EQ(builder.build().get_string("", "key"), "value");
}

TEST_F(IniBuilderTest, BuildGlobalStringView) {
    ini_builder builder;
    builder.key("key").value(string_view("value"));
    EXPECT_EQ(builder.build().get_string("", "key"), "value");
}

TEST_F(IniBuilderTest, BuildNumericValues) {
    ini_builder builder;
    builder.key("int").value(42);
    builder.key("big").value(int64_t{1234567890123});
    builder.key("fp").value(2.5);
    builder.key("yes").value(true);
    builder.key("no").value(false);
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_int("", "int"), 42);
    EXPECT_EQ(doc.get_int64("", "big"), 1234567890123);
    EXPECT_DOUBLE_EQ(doc.get_double("", "fp"), 2.5);
    EXPECT_TRUE(doc.get_bool("", "yes"));
    EXPECT_FALSE(doc.get_bool("", "no"));
}

TEST_F(IniBuilderTest, BuildDoubleWithPrecision) {
    ini_builder builder;
    builder.key("pi").value(3.14159, 2);
    EXPECT_EQ(builder.build().get_string("", "pi"), "3.14");
}

TEST_F(IniBuilderTest, BuildMultipleGlobalKeys) {
    ini_builder builder;
    builder.key("a").value(1).key("b").value(2);
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_global_section().size(), 2);
    EXPECT_EQ(doc.get_int("", "a"), 1);
    EXPECT_EQ(doc.get_int("", "b"), 2);
}

TEST_F(IniBuilderTest, BuildSection) {
    ini_builder builder;
    builder.begin_section("db").key("host").value("localhost").end_section();
    ini_document doc = builder.build();
    ASSERT_TRUE(doc.has_section("db"));
    EXPECT_EQ(doc.get_string("db", "host"), "localhost");
}

TEST_F(IniBuilderTest, BuildMultipleSections) {
    ini_builder builder;
    builder.begin_section("a").key("x").value(1).end_section();
    builder.begin_section("b").key("y").value(2).end_section();
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_sections().size(), 2);
    EXPECT_EQ(doc.get_int("a", "x"), 1);
    EXPECT_EQ(doc.get_int("b", "y"), 2);
}

TEST_F(IniBuilderTest, BuildSectionAndGlobal) {
    ini_builder builder;
    builder.key("g").value(1).begin_section("s").key("k").value(2).end_section();
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_int("", "g"), 1);
    EXPECT_EQ(doc.get_int("s", "k"), 2);
}

TEST_F(IniBuilderTest, BuildValueSection) {
    ini_builder builder;
    builder.value_section("s", [](ini_builder& b) { b.key("k").value("v"); });
    EXPECT_EQ(builder.build().get_string("s", "k"), "v");
}

TEST_F(IniBuilderTest, BuildNestedValueSections) {
    ini_builder builder;
    builder.value_section("outer", [](ini_builder& b) {
        b.key("a").value(1);
        b.value_section("inner", [](ini_builder& inner) { inner.key("b").value(2); });
    });
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_int("outer", "a"), 1);
    EXPECT_EQ(doc.get_int("inner", "b"), 2);
}

TEST_F(IniBuilderTest, BuildSectionOverwrite) {
    ini_builder builder;
    builder.begin_section("s").key("a").value(1).end_section();
    builder.begin_section("s").key("b").value(2).end_section();
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_sections().size(), 1);
    EXPECT_FALSE(doc.get_section("s").has_property("a"));
    EXPECT_EQ(doc.get_int("s", "b"), 2);
}

TEST_F(IniBuilderTest, BuildThrowsWithoutKey) {
    ini_builder builder;
    EXPECT_THROW(builder.value("x"), ini_exception);
}

TEST_F(IniBuilderTest, BuildMove) {
    ini_builder builder;
    builder.key("k").value("v");
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_string("", "k"), "v");
}

TEST_F(IniBuilderTest, BuildEndSectionResetsToGlobal) {
    ini_builder builder;
    builder.begin_section("s").key("a").value(1).end_section();
    builder.key("g").value(2);
    ini_document doc = builder.build();
    EXPECT_EQ(doc.get_int("s", "a"), 1);
    EXPECT_EQ(doc.get_int("", "g"), 2);
}
