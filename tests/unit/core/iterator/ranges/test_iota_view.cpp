#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <NeForce/core/numeric/numeric_traits.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(IotaViewTest, EqualBoundsAreEmptyAndSignedBoundsCrossZero) {
    auto empty = ranges::iota_view{-5, -5};
    EXPECT_EQ(empty.begin(), empty.end());
    const auto signed_range = ranges::iota_view{-2, 2};
    vector<int> actual;
    for (const auto value: signed_range) {
        actual.push_back(value);
    }
    EXPECT_EQ(actual, (vector<int>{-2, -1, 0, 1}));
}

TEST(IotaViewTest, LastValidIncrementReachesMaximumBound) {
    constexpr auto limit = numeric_traits<int>::max();
    const auto view = ranges::iota_view{limit - 1, limit};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it++, limit - 1);
    EXPECT_EQ(it, view.end());
}

#endif
