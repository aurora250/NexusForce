#include <NeForce/core/reflect/enum.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::reflect;

TEST(MetaEnumTest, EmptyAndMissingLookupsDoNotChangeOutput) {
    meta_enum info("Offset", type_id_for<int>());
    EXPECT_EQ(info.name(), "Offset");
    EXPECT_EQ(info.underlying_type_id(), type_id_for<int>());
    EXPECT_TRUE(info.entries().empty());
    int64_t out = 42;
    EXPECT_FALSE(info.value_of("missing", out));
    EXPECT_EQ(out, 42);
    EXPECT_TRUE(info.name_of(0).empty());
}

TEST(MetaEnumTest, SignedValuesAliasesAndCaseSensitiveLookups) {
    meta_enum info("Offset", type_id_for<int64_t>());
    info.add_entry("first", -7);
    info.add_entry("second", -7);
    info.add_entry("max", numeric_traits<int64_t>::max());
    int64_t out = 0;
    ASSERT_TRUE(info.value_of("second", out));
    EXPECT_EQ(out, -7);
    EXPECT_EQ(info.name_of(-7), "first");
    ASSERT_TRUE(info.value_of("max", out));
    EXPECT_EQ(out, numeric_traits<int64_t>::max());
    EXPECT_FALSE(info.value_of("MAX", out));
    EXPECT_EQ(info.entries().size(), 3u);
}
