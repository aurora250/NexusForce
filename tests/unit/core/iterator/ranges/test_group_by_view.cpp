#include <NeForce/core/iterator/ranges/group_by_view.hpp>
#include <NeForce/core/iterator/ranges/views.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(GroupByViewTest, EmptyAndSingleKeyExposeExactGroupCount) {
    vector<int> source;
    const auto empty = source | ranges::views::group_by();
    EXPECT_EQ(empty.group_count(), 0u);
    EXPECT_EQ(empty.begin(), empty.end());
    source = {19, 11, 17};
    const auto groups = source | ranges::views::group_by([](int value) { return value / 10; });
    ASSERT_EQ(groups.group_count(), 1u);
    auto it = groups.begin();
    ASSERT_NE(it, groups.end());
    const auto group = *it++;
    EXPECT_EQ(group.key(), 1);
    EXPECT_EQ(vector<int>(group.begin(), group.end()), source);
    EXPECT_EQ(it, groups.end());
}

#endif
