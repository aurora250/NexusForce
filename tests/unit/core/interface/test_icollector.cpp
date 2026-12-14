#include <NeForce/core/interface/icollector.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(ICollectorTest, InterfaceObservesEmptyNonemptyAndClearedContainer) {
    vector<int> values;
    const icollector<vector<int>>& collector = values;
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
