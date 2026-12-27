#include <NeForce/core/interface/icollector.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ICollectorTest, InterfaceObservesEmptyNonemptyAndClearedContainer) {
    vector<int> values;
    const icollector<vector<int>>& collector = values;
    static_assert(noexcept(collector.size()), "collector size preserves the derived noexcept contract");
    static_assert(noexcept(collector.empty()), "collector empty preserves the derived noexcept contract");
    EXPECT_TRUE(collector.empty());
    EXPECT_EQ(collector.size(), 0u);
    values.reserve(10);
    EXPECT_TRUE(collector.empty());
    values.assign({0, -1, 0});
    EXPECT_FALSE(collector.empty());
    EXPECT_EQ(collector.size(), 3u);
    values.clear();
    EXPECT_TRUE(collector.empty());
    EXPECT_EQ(collector.size(), 0u);
}
