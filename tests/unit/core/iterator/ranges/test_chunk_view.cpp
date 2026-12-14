#include <NeForce/core/iterator/ranges/chunk_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(ChunkViewTest, NormalizesNonpositiveWidthsToSingletons) {
    vector<int> source{3, 5, 9};
    for (const auto width: {-1, 0, 1}) {
        const auto groups = ranges::chunk_view{ranges::all(source), width};
        EXPECT_EQ(groups.size(), source.size());
        auto it = groups.begin();
        for (const auto expected: source) {
            ASSERT_NE(it, groups.end());
            const auto group = *it++;
            ASSERT_EQ(group.size(), 1u);
            EXPECT_EQ(*group.begin(), expected);
        }
        EXPECT_EQ(it, groups.end());
    }
}

TEST(ChunkViewTest, EmptyExactAndOversizedChunksHaveAccurateEndpoints) {
    vector<int> source;
    auto empty = ranges::chunk_view{ranges::all(source), 2};
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_EQ(empty.begin(), empty.end());
    source = {1, 2, 3, 4};
    for (const auto width: {2, 4, 7}) {
        auto groups = ranges::chunk_view{ranges::all(source), width};
        EXPECT_EQ(groups.size(), width == 2 ? 2u : 1u);
        int expected = 1;
        for (const auto group: groups) {
            for (const auto value: group) {
                EXPECT_EQ(value, expected++);
            }
        }
        EXPECT_EQ(expected, 5);
    }
}

#endif
