#include <NeForce/core/iterator/ranges/element_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(ElementViewTest, ProjectedLvalueAndArrowWriteThrough) {
    vector<pair<int, int>> source{{1, 3}, {2, 4}};
    using base = decltype(ranges::all(source));
    const ranges::element_view<1, base> view(ranges::all(source));
    ASSERT_EQ(view.size(), 2u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(it.operator->(), &source[0].second);
    *it++ = 33;
    EXPECT_EQ(*it++, 4);
    EXPECT_EQ(it, view.end());
    EXPECT_EQ(source[0].first, 1);
    EXPECT_EQ(source[0].second, 33);
}

TEST(ElementViewTest, EmptyProjectionHasNoElements) {
    vector<pair<int, int>> source;
    using base = decltype(ranges::all(source));
    const ranges::element_view<0, base> view(ranges::all(source));
    EXPECT_EQ(view.size(), 0u);
    EXPECT_EQ(view.begin(), view.end());
}

#endif
