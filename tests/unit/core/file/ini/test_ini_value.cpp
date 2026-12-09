#include <NeForce/core/file/ini/ini_value.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class IniValueTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(IniValueTest, PropertyValueAndType) {
    const ini_value value = ini_value::make_property("test_value");
    EXPECT_TRUE(value.is_property());
    EXPECT_EQ(value.kind(), ini_kind::property);
    EXPECT_EQ(value.as_property().get_value(), "test_value");
    EXPECT_EQ(value.to_string(), "test_value");
}

TEST_F(IniValueTest, PropertyInlineAndLong) {
    const ini_value short_value = ini_value::make_property("short");
    EXPECT_EQ(short_value.as_property().get_value(), "short");
    const ini_value long_value = ini_value::make_property("0123456789abcdefghij");
    EXPECT_EQ(long_value.as_property().get_value(), "0123456789abcdefghij");
}

TEST_F(IniValueTest, PropertyGetInt) {
    EXPECT_EQ(ini_value::make_property("42").as_property().get_int(), 42);
    EXPECT_EQ(ini_value::make_property("-10").as_property().get_int(), -10);
    EXPECT_EQ(ini_value::make_property("bad").as_property().get_int(3), 3);
}

TEST_F(IniValueTest, PropertyGetDouble) {
    EXPECT_DOUBLE_EQ(ini_value::make_property("3.14").as_property().get_double(), 3.14);
    EXPECT_DOUBLE_EQ(ini_value::make_property("bad").as_property().get_double(1.5), 1.5);
}

TEST_F(IniValueTest, PropertyGetBool) {
    EXPECT_TRUE(ini_value::make_property("true").as_property().get_bool());
    EXPECT_FALSE(ini_value::make_property("false").as_property().get_bool());
    EXPECT_TRUE(ini_value::make_property("bad").as_property().get_bool(true));
}

TEST_F(IniValueTest, SectionApi) {
    ini_document doc;
    ini_section_mut mut = doc.new_section("database");
    mut.set_property("host", "localhost");
    mut.set_property("port", "5432");
    const ini_section section = doc.get_section("database");
    ASSERT_TRUE(section.valid());
    EXPECT_EQ(section.get_name(), "database");
    EXPECT_EQ(section.size(), 2);
    EXPECT_TRUE(section.has_property("host"));
    EXPECT_FALSE(section.has_property("missing"));
    EXPECT_EQ(section.get_property("host")->as_property().get_value(), "localhost");
    EXPECT_EQ(section.get_string("host"), "localhost");
    EXPECT_EQ(section.get_int("port"), 5432);
}

TEST_F(IniValueTest, SectionIteration) {
    ini_document doc;
    ini_section_mut mut = doc.new_section("s");
    mut.set_property("a", "1");
    mut.set_property("b", "2");
    size_t count = 0;
    for (const ini_member& member: doc.get_section("s")) {
        EXPECT_FALSE(member.key().empty());
        EXPECT_TRUE(member.value.is_property());
        ++count;
    }
    EXPECT_EQ(count, 2);
    EXPECT_EQ(doc.get_section("s").get_properties().size(), 2);
}

TEST_F(IniValueTest, SectionTypedGettersWithDefaults) {
    ini_document doc;
    ini_section_mut mut = doc.new_section("s");
    mut.set_property("int", "42");
    mut.set_property("double", "2.5");
    mut.set_property("bool", "true");
    const ini_section section = doc.get_section("s");
    EXPECT_EQ(section.get_int("int"), 42);
    EXPECT_EQ(section.get_int("missing", 7), 7);
    EXPECT_DOUBLE_EQ(section.get_double("double"), 2.5);
    EXPECT_EQ(section.get_string("missing", "def"), "def");
    EXPECT_TRUE(section.get_bool("bool"));
    EXPECT_TRUE(section.get_bool("missing", true));
}

TEST_F(IniValueTest, SectionToString) {
    ini_document doc;
    ini_section_mut mut = doc.new_section("db");
    mut.set_property("host", "localhost");
    EXPECT_EQ(doc.get_section("db").to_string(), "[db]\nhost = localhost\n");
}

TEST_F(IniValueTest, DocumentGetSection) {
    ini_document doc;
    doc.new_section("a").set_property("k", "v");
    EXPECT_TRUE(doc.has_section("a"));
    EXPECT_FALSE(doc.has_section("b"));
    EXPECT_EQ(doc.get_section("a").get_string("k"), "v");
    EXPECT_FALSE(doc.get_section("b").valid());
    EXPECT_EQ(doc.get_sections().size(), 1);
    EXPECT_EQ(doc.get_sections().get(0).get_name(), "a");
}

TEST_F(IniValueTest, DocumentGlobalSection) {
    ini_document doc;
    doc.global_section_mut().set_property("global", "1");
    EXPECT_EQ(doc.get_global_section().get_string("global"), "1");
    EXPECT_EQ(doc.get_string("", "global"), "1");
}

TEST_F(IniValueTest, DocumentTypedGetters) {
    ini_document doc;
    ini_section_mut mut = doc.new_section("s");
    mut.set_property("int", "5");
    mut.set_property("double", "0.5");
    mut.set_property("bool", "false");
    EXPECT_EQ(doc.get_int("s", "int"), 5);
    EXPECT_EQ(doc.get_int("s", "missing", 9), 9);
    EXPECT_DOUBLE_EQ(doc.get_double("s", "double"), 0.5);
    EXPECT_EQ(doc.get_string("s", "missing", "def"), "def");
    EXPECT_FALSE(doc.get_bool("s", "bool"));
}

TEST_F(IniValueTest, DocumentMoveConstructor) {
    ini_document doc;
    doc.new_section("s").set_property("k", "v");
    ini_document moved(move(doc));
    EXPECT_EQ(moved.get_section("s").get_string("k"), "v");
}

TEST_F(IniValueTest, DocumentMoveAssignment) {
    ini_document doc1;
    doc1.new_section("a").set_property("k", "v");
    ini_document doc2;
    doc2 = move(doc1);
    EXPECT_TRUE(doc2.has_section("a"));
}

TEST_F(IniValueTest, DocumentToString) {
    ini_document doc;
    doc.global_section_mut().set_property("g", "1");
    doc.new_section("s").set_property("k", "v");
    EXPECT_EQ(doc.to_string(), "g = 1\n\n[s]\nk = v\n\n");
}

TEST_F(IniValueTest, DocumentToStringEmpty) {
    ini_document doc;
    EXPECT_EQ(doc.to_string(), "");
}
