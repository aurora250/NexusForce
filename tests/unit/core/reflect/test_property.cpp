#include <NeForce/core/reflect/property.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

TEST(PropertyAttr, PrimaryKeyFlag) {
    constexpr auto attrs = PROP_PRIMARY_KEY;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_PRIMARY_KEY));
    EXPECT_FALSE(prop_has_attr(attrs, PROP_AUTO_INC));
    EXPECT_FALSE(prop_has_attr(attrs, PROP_UNIQUE));
}

TEST(PropertyAttr, AutoIncrementFlag) {
    constexpr auto attrs = PROP_AUTO_INC;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_AUTO_INC));
    EXPECT_FALSE(prop_has_attr(attrs, PROP_PRIMARY_KEY));
}

TEST(PropertyAttr, UniqueFlag) {
    constexpr auto attrs = PROP_UNIQUE;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_UNIQUE));
}

TEST(PropertyAttr, IndexFlag) {
    constexpr auto attrs = PROP_INDEX;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_INDEX));
}

TEST(PropertyAttr, ForeignKeyFlag) {
    constexpr auto attrs = PROP_FOREIGN_KEY;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_FOREIGN_KEY));
}

TEST(PropertyAttr, CombinedDbFlags) {
    constexpr auto attrs = PROP_PRIMARY_KEY | PROP_AUTO_INC;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_PRIMARY_KEY));
    EXPECT_TRUE(prop_has_attr(attrs, PROP_AUTO_INC));
    EXPECT_FALSE(prop_has_attr(attrs, PROP_UNIQUE));
}

TEST(PropertyAttr, DbFlagsDontConflictWithSerializeFlags) {
    constexpr auto attrs = PROP_PRIMARY_KEY | PROP_REQUIRED | PROP_TRANSIENT;
    EXPECT_TRUE(prop_has_attr(attrs, PROP_PRIMARY_KEY));
    EXPECT_TRUE(prop_has_attr(attrs, PROP_REQUIRED));
    EXPECT_TRUE(prop_has_attr(attrs, PROP_TRANSIENT));
}

TEST(PropertyAttr, MetaPropertyIsPrimaryKey) {
    meta_property prop("id", type_id_for<int>(), nullptr, nullptr, PROP_PRIMARY_KEY);
    EXPECT_TRUE(prop.is_primary_key());
    EXPECT_FALSE(prop.is_auto_increment());
    EXPECT_FALSE(prop.is_unique());
}

TEST(PropertyAttr, MetaPropertyIsAutoIncrement) {
    meta_property prop("id", type_id_for<int>(), nullptr, nullptr, PROP_PRIMARY_KEY | PROP_AUTO_INC);
    EXPECT_TRUE(prop.is_primary_key());
    EXPECT_TRUE(prop.is_auto_increment());
}

TEST(PropertyAttr, MetaPropertyIsUnique) {
    meta_property prop("email", type_id_for<string>(), nullptr, nullptr, PROP_UNIQUE);
    EXPECT_TRUE(prop.is_unique());
    EXPECT_FALSE(prop.is_primary_key());
}

TEST(PropertyAttr, MetaPropertyIsIndex) {
    meta_property prop("name", type_id_for<string>(), nullptr, nullptr, PROP_INDEX);
    EXPECT_TRUE(prop.is_index());
}

TEST(PropertyAttr, MetaPropertyIsForeignKey) {
    meta_property prop("user_id", type_id_for<int>(), nullptr, nullptr, PROP_FOREIGN_KEY);
    EXPECT_TRUE(prop.is_foreign_key());
}
