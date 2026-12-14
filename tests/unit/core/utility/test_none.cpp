#include <NeForce/core/utility/none.hpp>
#include <NeForce/core/utility/optional.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreNoneTest, DistinctInstancesCompareAndHashIdentically) {
    none_t left;
    none_t right;
    EXPECT_TRUE(left == right);
    EXPECT_FALSE(left < right);
    EXPECT_FALSE(right < left);
    EXPECT_EQ(left.to_hash(), none.to_hash());
    left.swap(right);
    EXPECT_TRUE(left == none);
    EXPECT_TRUE(right == none);
}

TEST(CoreNoneTest, OptionalDistinguishesEmptyFromZero) {
    optional<int> value(none);
    EXPECT_FALSE(value.has_value());
    EXPECT_TRUE(value == none);
    value = 0;
    EXPECT_TRUE(value.has_value());
    EXPECT_FALSE(value == none);
    value = none;
    EXPECT_TRUE(none == value);
}
