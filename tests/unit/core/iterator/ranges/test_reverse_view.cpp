#include <NeForce/core/iterator/ranges/reverse_view.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(ReverseViewTest, NonRandomAccessReverseIteratorsPreserveAliasing) {
    list<int> source{2, 4, 6};
    auto view = ranges::reverse_view{ranges::all(source)};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it, 6);
    *it++ = 60;
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(*it++, 2);
    EXPECT_EQ(it, view.end());
    EXPECT_EQ(source.back(), 60);
}

TEST(ReverseViewTest, SingleElementIsVisitedOnce) {
    vector<int> source{0};
    const auto view = ranges::reverse_view{ranges::all(source)};
    ASSERT_EQ(view.size(), 1u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 0);
    EXPECT_EQ(it, view.end());
}

#endif
