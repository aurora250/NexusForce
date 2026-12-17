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

TEST(SliceViewTest, ClampsOutOfRangeBoundsAndAdvancesFromStart) {
    vector<int> source{10, 20, 30};
    const auto beyond = ranges::slice_view{ranges::all(source), 10, 20};
    EXPECT_EQ(beyond.size(), 0u);
    EXPECT_EQ(beyond.begin(), beyond.end());
    const auto negative = ranges::slice_view{ranges::all(source), -5, 2};
    EXPECT_EQ(negative.size(), 2u);
    vector<int> values(negative.begin(), negative.end());
    EXPECT_EQ(values, (vector<int>{10, 20}));
    const auto tail = ranges::slice_view{ranges::all(source), 1, 100};
    EXPECT_EQ(tail.size(), 2u);
    vector<int> tail_values(tail.begin(), tail.end());
    EXPECT_EQ(tail_values, (vector<int>{20, 30}));
}
