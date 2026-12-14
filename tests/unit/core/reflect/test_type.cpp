#include <NeForce/core/reflect/type.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

TEST(CoreMetaTypeTest, UnconfiguredTypeReportsMissingOperations) {
    meta_type info("int", type_id_for<int>(), sizeof(int));
    EXPECT_EQ(info.name(), "int");
    EXPECT_EQ(info.size(), sizeof(int));
    EXPECT_EQ(info.type_id(), type_id_for<int>());
    EXPECT_TRUE(info.base_types().empty());
    EXPECT_FALSE(info.is_enum());
    EXPECT_FALSE(info.is_container());
    EXPECT_EQ(info.get_property("absent"), nullptr);
    EXPECT_EQ(info.get_function("absent"), nullptr);
    EXPECT_FALSE(info.create().has_value());
    int original = 7;
    EXPECT_FALSE(info.clone(&original).has_value());
}
