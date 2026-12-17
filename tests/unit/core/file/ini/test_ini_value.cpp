#include <NeForce/core/file/ini/ini_value.hpp>
#include <NeForce/core/utility/packages.hpp>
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

TEST_F(IniValueTest, InvalidSectionAndPropertyViews) {
    ini_document doc;
    const ini_section missing = doc.get_section("missing");
    EXPECT_FALSE(missing.valid());
    EXPECT_TRUE(missing.get_name().empty());
    EXPECT_EQ(missing.size(), 0u);
    EXPECT_TRUE(missing.empty());
    EXPECT_EQ(missing.begin(), nullptr);
    EXPECT_EQ(missing.end(), nullptr);
    EXPECT_EQ(missing.get_property("key"), nullptr);
    EXPECT_FALSE(missing.has_property("key"));
    EXPECT_EQ(missing.to_string(), "");
    EXPECT_EQ(missing.to_document(), "");

    ini_section_mut mut = doc.new_section("s");
    mut.set_property("k", "123");
    mut.set_property("d", "1.25");
    mut.set_property("b", "true");
    const ini_value property = *doc.get_section("s").get_property("k");
    EXPECT_FALSE(property.is_section());
    EXPECT_FALSE(property.as_section().valid());
    EXPECT_EQ(property.as_section().size(), 0u);
    EXPECT_EQ(property.as_property().to_string(), "123");
    EXPECT_EQ(property.as_property().to_document(), "123");
    EXPECT_EQ(doc.get_section("s").get_int64("k"), 123);
    EXPECT_EQ(doc.get_section("s").get_int64("missing", 99), 99);
    EXPECT_EQ(doc.get_int64("s", "d", 7), 1);
    EXPECT_EQ(doc.get_int64("s", "missing", 7), 7);
    EXPECT_EQ(doc.get_int64("missing", "k", 8), 8);
    EXPECT_EQ(doc.get_string("s", "k"), "123");
}

TEST_F(IniValueTest, InlineAndLongKeysAndValues) {
    ini_document doc;
    ini_section_mut mut = doc.global_section_mut();
    mut.set_property("", "empty-key");
    mut.set_property("12345678", "inline-key");
    mut.set_property("123456789", "grouped-key");
    mut.set_property("abcd", "four");
    mut.set_property("abcde", "five");
    mut.set_property("long_key_name_here", "0123456789abcdefghijklmnop");
    doc.new_section(string_view("static-section-name"), false)
            .set_property("value", "0123456789abcdefghijklmnopqrstuvwxyz");

    const ini_section global = doc.get_global_section();
    EXPECT_EQ(global.size(), 6u);
    EXPECT_EQ(global.get_string(""), "empty-key");
    EXPECT_EQ(global.get_string("12345678"), "inline-key");
    EXPECT_EQ(global.get_string("123456789"), "grouped-key");
    EXPECT_EQ(global.get_string("abcd"), "four");
    EXPECT_EQ(global.get_string("abcde"), "five");
    EXPECT_EQ(global.get_string("long_key_name_here"), "0123456789abcdefghijklmnop");
    EXPECT_EQ(global.get_string("abd"), "");
    EXPECT_EQ(global.get_string("abcdx"), "");
    EXPECT_TRUE(global.has_property("long_key_name_here"));
    EXPECT_FALSE(global.has_property("long_key_name_her"));

    const ini_section named = doc.get_section("static-section-name");
    ASSERT_TRUE(named.valid());
    EXPECT_EQ(named.get_string("value"), "0123456789abcdefghijklmnopqrstuvwxyz");
    EXPECT_TRUE(doc.to_string().contains("[static-section-name]\n"));
    EXPECT_TRUE(doc.to_string().contains(" = empty-key\n"));
}

TEST_F(IniValueTest, SectionIndexBuildGrowAndOverwrite) {
    ini_document doc;
    ini_section_mut mut = doc.new_section("bulk");
    for (int i = 0; i < 40; ++i) {
        mut.set_property("key_" + uinteger32::to_string(static_cast<uint32_t>(i)),
                         "value_" + uinteger32::to_string(static_cast<uint32_t>(i)));
    }
    for (int i = 0; i < 40; i += 3) {
        mut.set_property("key_" + uinteger32::to_string(static_cast<uint32_t>(i)),
                         "updated_" + uinteger32::to_string(static_cast<uint32_t>(i)));
    }
    const ini_section section = doc.get_section("bulk");
    EXPECT_EQ(section.size(), 40u);
    for (int i = 0; i < 40; ++i) {
        const string key = "key_" + uinteger32::to_string(static_cast<uint32_t>(i));
        const string expected = i % 3 == 0 ? "updated_" + uinteger32::to_string(static_cast<uint32_t>(i))
                                           : "value_" + uinteger32::to_string(static_cast<uint32_t>(i));
        EXPECT_EQ(section.get_string(key.view()), expected) << i;
    }
    EXPECT_FALSE(section.has_property("key_40"));
    EXPECT_FALSE(section.has_property("KEY_0"));
    for (int i = 0; i < 16; ++i) {
        mut.set_property("short" + uinteger32::to_string(static_cast<uint32_t>(i)),
                         uinteger32::to_string(static_cast<uint32_t>(i)));
    }
    EXPECT_EQ(section.size(), 56u);
    EXPECT_EQ(section.get_string("short15"), "15");
}

TEST_F(IniValueTest, SectionResetGrowthAndDocumentOutput) {
    ini_document doc;
    doc.reserve(4096);
    size_t count = 0;
    for (int i = 0; i < 10; ++i) {
        doc.new_section("sec_" + uinteger32::to_string(static_cast<uint32_t>(i)))
                .set_property("k", uinteger32::to_string(static_cast<uint32_t>(i)));
        ++count;
    }
    EXPECT_EQ(doc.get_sections().size(), count);
    EXPECT_EQ(doc.get_section("sec_0").get_string("k"), "0");
    EXPECT_EQ(doc.get_section("sec_9").get_string("k"), "9");
    EXPECT_FALSE(doc.get_sections().get(100).valid());

    ini_section_mut existing = doc.new_section("sec_3");
    EXPECT_EQ(existing.size(), 0u);
    existing.set_property("new", "value");
    EXPECT_EQ(doc.get_section("sec_3").size(), 1u);
    EXPECT_EQ(doc.get_section("sec_3").get_string("new"), "value");
    EXPECT_EQ(doc.get_section("sec_3").get_string("k"), "");

    doc.new_section("sec_3").set_name("renamed");
    EXPECT_FALSE(doc.get_section("sec_3").valid());
    EXPECT_EQ(doc.get_section("renamed").get_name(), "renamed");
    EXPECT_EQ(doc.get_section("renamed").size(), 0u);
    EXPECT_EQ(doc.get_section("renamed").get_string("new"), "");

    doc.global_section_mut().set_property("g", "1");
    doc.new_section("").set_property("fresh", "2");
    EXPECT_TRUE(doc.get_global_section().has_property("fresh"));
    EXPECT_FALSE(doc.get_global_section().has_property("g"));
    EXPECT_EQ(doc.to_string(), "fresh = 2\n\n[sec_0]\nk = 0\n\n[sec_1]\nk = 1\n\n[sec_2]\nk = 2\n\n"
                               "[renamed]\n\n[sec_4]\nk = 4\n\n[sec_5]\nk = 5\n\n[sec_6]\nk = 6\n\n"
                               "[sec_7]\nk = 7\n\n[sec_8]\nk = 8\n\n[sec_9]\nk = 9\n\n");
    EXPECT_EQ(doc.get_global_section().to_string(), "fresh = 2\n");
    EXPECT_EQ(doc.get_section("sec_0").to_document(), "[sec_0]\nk = 0\n");
}
