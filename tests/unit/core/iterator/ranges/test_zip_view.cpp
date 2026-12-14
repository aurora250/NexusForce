#include <NeForce/core/iterator/ranges/zip_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(ZipViewTest, EmptyInputOnEitherSideStopsImmediately) {
    vector<int> values{1};
    vector<int> empty;
    const ranges::zip_view left{ranges::all(empty), ranges::all(values)};
    const ranges::zip_view right{ranges::all(values), ranges::all(empty)};
    EXPECT_EQ(left.size(), 0u);
    EXPECT_EQ(right.size(), 0u);
    EXPECT_EQ(left.begin(), left.end());
    EXPECT_EQ(right.begin(), right.end());
}

TEST(ZipViewTest, ShorterLeftSourceControlsEndAndBothElementsAliasInputs) {
    vector<int> left{1};
    vector<char> right{'a', 'b'};
    ranges::zip_view view{ranges::all(left), ranges::all(right)};
    ASSERT_EQ(view.size(), 1u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    auto pair = *it++;
    EXPECT_EQ(it, view.end());
    pair.first = 9;
    pair.second = 'z';
    EXPECT_EQ(left.front(), 9);
    EXPECT_EQ(right.front(), 'z');
    EXPECT_EQ(right.back(), 'b');
}

#endif
