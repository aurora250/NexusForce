#include <NeForce/core/iterator/ranges/slice_view.hpp>
#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(SliceViewTest, InvertedBoundsProduceEmptyRangeAtStartingPosition) {
    vector<int> source{1, 2, 3, 4};
    const auto view = ranges::slice_view{ranges::all(source), 3, 1};
    EXPECT_EQ(view.size(), 0u);
    EXPECT_EQ(view.begin(), view.end());
    EXPECT_EQ(view.begin(), source.begin() + 3);
}

TEST(SliceViewTest, NonCommonBaseProducesUsableIteratorEndpoints) {
    const auto view = ranges::slice_view{ranges::iota_view{-2, 4}, 1, 4};
    vector<int> actual(view.begin(), view.end());
    EXPECT_EQ(actual, (vector<int>{-1, 0, 1}));
}

#endif
