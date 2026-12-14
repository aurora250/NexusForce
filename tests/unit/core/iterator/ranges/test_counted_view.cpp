#include <NeForce/core/iterator/ranges/counted_view.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(CountedViewTest, NonRandomAccessIteratorStopsAtAnInteriorBoundary) {
    list<int> source{7, 8, 9, 10};
    auto start = source.begin();
    ++start;
    const ranges::counted_view view{start, 2};
    EXPECT_EQ(view.size(), 2u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    *it = -8;
    EXPECT_EQ(*it++, -8);
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, 9);
    EXPECT_EQ(it, view.end());
    EXPECT_EQ(source.back(), 10);
}

#endif
