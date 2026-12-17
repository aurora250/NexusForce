#include <NeForce/core/iterator/ranges/concat_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(ConcatViewTest, ConstIterationCrossesBoundaryAndAliasesBothInputs) {
    vector<int> left{1};
    vector<int> right{2, 3};
    const ranges::concat_view view{ranges::all(left), ranges::all(right)};
    ASSERT_EQ(view.size(), 3u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 1);
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 2);
    right[1] = 4;
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(it, view.end());
}

#endif

TEST(ConcatViewTest, IteratorEqualityWithinEachSegment) {
    vector<int> left{1, 2};
    vector<int> right{3};
    const ranges::concat_view view{ranges::all(left), ranges::all(right)};
    auto begin = view.begin();
    auto same = begin;
    EXPECT_TRUE(begin == same);
    EXPECT_FALSE(begin != same);
    EXPECT_FALSE(begin == view.end());
    ++begin;
    ++begin;
    auto second = begin;
    EXPECT_TRUE(begin == second);
    ++begin;
    EXPECT_FALSE(begin == second);
    EXPECT_TRUE(begin == view.end());
}
