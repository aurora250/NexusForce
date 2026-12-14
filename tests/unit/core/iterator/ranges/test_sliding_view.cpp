#include <NeForce/core/iterator/ranges/sliding_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(SlidingViewTest, WidthOutsideInputReturnsZeroOrOneCompleteWindow) {
    vector<int> source{6, 8, 1};
    const auto none = ranges::sliding_view{ranges::all(source), 4};
    EXPECT_EQ(none.size(), 0u);
    EXPECT_EQ(none.begin(), none.end());
    const auto one = ranges::sliding_view{ranges::all(source), 3};
    ASSERT_EQ(one.size(), 1u);
    auto it = one.begin();
    ASSERT_NE(it, one.end());
    const auto window = *it++;
    EXPECT_EQ(vector<int>(window.begin(), window.end()), source);
    EXPECT_EQ(it, one.end());
}

TEST(SlidingViewTest, OverlapAliasesTheSameSourceElement) {
    vector<int> source{1, 2, 3};
    auto view = ranges::sliding_view{ranges::all(source), 2};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    auto first = *it++;
    ASSERT_NE(it, view.end());
    auto second = *it++;
    ASSERT_EQ(first.size(), 2u);
    ASSERT_EQ(second.size(), 2u);
    *second.begin() = 42;
    EXPECT_EQ(*(first.begin() + 1), 42);
    EXPECT_EQ(source[1], 42);
    EXPECT_EQ(it, view.end());
}

TEST(SlidingViewTest, NonpositiveWidthBehavesAsOneAndEmptyInputStaysEmpty) {
    vector<int> source{1, 2};
    for (const auto width: {-2, 0}) {
        const auto view = ranges::sliding_view{ranges::all(source), width};
        ASSERT_EQ(view.size(), 2u);
        const auto window = *view.begin();
        EXPECT_EQ(window.size(), 1u);
        EXPECT_EQ(*window.begin(), 1);
    }
    source.clear();
    const auto empty = ranges::sliding_view{ranges::all(source), 0};
    EXPECT_EQ(empty.size(), 0u);
    EXPECT_EQ(empty.begin(), empty.end());
}

#endif
