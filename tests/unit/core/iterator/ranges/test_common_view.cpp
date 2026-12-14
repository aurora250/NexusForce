#include <NeForce/core/iterator/ranges/common_view.hpp>
#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(CommonViewTest, ConvertsEmptyAndBoundedNonCommonRanges) {
    static_assert(!ranges::common_range<ranges::iota_view<int>>);
    for (const int end: {-2, 1}) {
        const ranges::common_view view{ranges::iota_view{-2, end}};
        static_assert(ranges::common_range<decltype(view)>);
        vector<int> actual(view.begin(), view.end());
        const auto expected = end == -2 ? vector<int>{} : vector<int>{-2, -1, 0};
        EXPECT_EQ(actual, expected);
    }
}

#endif
