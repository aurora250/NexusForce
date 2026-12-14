#include <NeForce/core/file/yaml/yaml_value.hpp>
#include <NeForce/core/file/yaml/yaml_parser.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreYamlValueTest, DefaultNullAndWrongKindViews) {
    yaml_value empty;
    EXPECT_TRUE(empty.is_null());
    EXPECT_EQ(empty.kind(), yaml_kind::null_);
    EXPECT_FALSE(empty.has_meta());
    EXPECT_EQ(empty.as_mapping(), nullptr);
    EXPECT_EQ(empty.as_sequence(), nullptr);
}

TEST(CoreYamlValueTest, SequenceAndMappingCheckBoundsAndMissingKeys) {
    auto doc = yaml_parser("list: [null, -1, true]\nempty: {}\n").parse();
    const auto map = doc->as_mapping();
    ASSERT_NE(map, nullptr);
    EXPECT_EQ(map->get_member("missing"), nullptr);
    const auto* list = map->get_member("list");
    ASSERT_NE(list, nullptr);
    auto values = list->as_sequence();
    ASSERT_NE(values, nullptr);
    ASSERT_EQ(values->size(), 3u);
    ASSERT_NE(values->get_element(0), nullptr);
    ASSERT_NE(values->get_element(1), nullptr);
    ASSERT_NE(values->get_element(2), nullptr);
    EXPECT_TRUE(values->get_element(0)->is_null());
    EXPECT_EQ(values->get_element(1)->as_integer()->get_value(), -1);
    EXPECT_TRUE(values->get_element(2)->as_boolean()->get_value());
    EXPECT_EQ(values->get_element(3), nullptr);
    EXPECT_EQ(values->get_element(static_cast<size_t>(-1)), nullptr);
    const auto* empty = map->get_member("empty");
    ASSERT_NE(empty, nullptr);
    ASSERT_TRUE(empty->is_mapping());
    EXPECT_TRUE(empty->as_mapping()->empty());
}
