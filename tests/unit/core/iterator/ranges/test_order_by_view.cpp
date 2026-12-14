#include <NeForce/core/iterator/ranges/order_by_view.hpp>
#include <NeForce/core/iterator/ranges/views.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(OrderByViewTest, EmptyAndSingletonExposeAccurateSize) {
    vector<int> source;
    const auto empty = source | ranges::views::order_by([](int value) { return value; });
    EXPECT_EQ(empty.size_hint(), 0u);
    EXPECT_EQ(empty.begin(), empty.end());
    source = {7};
    const auto singleton = source | ranges::views::order_by_descending([](int value) { return value; });
    ASSERT_EQ(singleton.size(), 1u);
    ASSERT_NE(singleton.begin(), singleton.end());
    EXPECT_EQ(*singleton.begin(), 7);
}

TEST(OrderByViewTest, MaterializationIsStableOnTiesAndLeavesSourceUnchanged) {
    vector<int> source{23, 19, 27, 11, 25, 10};
    const auto ordered = source | ranges::views::order_by([](int value) { return value / 10; });
    EXPECT_EQ(vector<int>(ordered.begin(), ordered.end()), (vector<int>{19, 11, 10, 23, 27, 25}));
    EXPECT_EQ(source, (vector<int>{23, 19, 27, 11, 25, 10}));
}

#endif
