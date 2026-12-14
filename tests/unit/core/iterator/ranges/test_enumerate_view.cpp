#include <NeForce/core/iterator/ranges/enumerate_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(EnumerateViewTest, EmptyInputHasNoIndexZero) {
    vector<int> source;
    const ranges::enumerate_view view{ranges::all(source)};
    EXPECT_EQ(view.size(), 0u);
    EXPECT_EQ(view.begin(), view.end());
}

TEST(EnumerateViewTest, IndexIsValueAndElementIsAReference) {
    vector<int> source{8, 9};
    ranges::enumerate_view view{ranges::all(source)};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    auto first = *it++;
    auto second = *it++;
    EXPECT_EQ(it, view.end());
    EXPECT_EQ(first.first, 0u);
    EXPECT_EQ(second.first, 1u);
    first.first = 12;
    first.second = 88;
    source[1] = 99;
    EXPECT_EQ((*view.begin()).first, 0u);
    EXPECT_EQ(source.front(), 88);
    EXPECT_EQ(second.second, 99);
}

#endif
