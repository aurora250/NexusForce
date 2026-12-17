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

TEST(PropertyAttr, MetaPropertyAccessorsAndReadWrite) {
    struct holder {
        int value;
    };
    int stored = 0;
    meta_property prop(
            "value", type_id_for<int>(), [&stored](const void*) { return meta_any(stored); },
            [&stored](void*, const meta_any& v) { stored = v.convert<int>(); }, PROP_REQUIRED | PROP_VERSIONED);
    EXPECT_EQ(prop.name(), "value");
    EXPECT_EQ(prop.type_id(), type_id_for<int>());
    EXPECT_TRUE(prop.is_required());
    EXPECT_TRUE(prop.is_versioned());
    EXPECT_FALSE(prop.is_transient());
    EXPECT_FALSE(prop.is_readonly());
    EXPECT_FALSE(prop.is_optional());
    prop.set_attributes(PROP_TRANSIENT | PROP_READ_ONLY | PROP_OPTIONAL);
    EXPECT_TRUE(prop.is_transient());
    EXPECT_TRUE(prop.is_readonly());
    EXPECT_TRUE(prop.is_optional());
    EXPECT_FALSE(prop.is_required());
    prop.set_notify_signal("value_changed");
    EXPECT_EQ(prop.notify_signal(), "value_changed");
    EXPECT_TRUE(prop.has_notify_signal());
    prop.set_version(7);
    EXPECT_EQ(prop.version(), 7u);

    stored = 11;
    holder object{0};
    const auto got = prop.get(&object);
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(got.get<int>(), 11);
    EXPECT_FALSE(prop.get(nullptr).has_value());
    EXPECT_TRUE(prop.set(&object, meta_any(23)));
    EXPECT_EQ(stored, 23);
    EXPECT_TRUE(prop.set(&object, 31));
    EXPECT_EQ(stored, 31);
    EXPECT_FALSE(prop.set(nullptr, meta_any(1)));

    meta_property no_access("empty", type_id_for<int>(), nullptr, nullptr);
    EXPECT_FALSE(no_access.get(&object).has_value());
    EXPECT_FALSE(no_access.set(&object, meta_any(1)));

    meta_property failing("failing", type_id_for<int>(), nullptr,
                          [](void*, const meta_any&) { throw value_exception("setter failed"); });
    EXPECT_FALSE(failing.set(&object, meta_any(1)));
    meta_property wrong_type(
            "wrong", type_id_for<int>(), [](const void*) { return meta_any(5); },
            [](void*, const meta_any& v) { ignore = v.convert<int>(); });
    EXPECT_FALSE(wrong_type.set(&object, meta_any(string("text"))));
}
