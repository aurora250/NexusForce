#include <NeForce/core/iterator/ranges/transform_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(TransformViewTest, SizeAndIncrementAreLazyAndResultMayBeAReference) {
    vector<int> source{1, 2, 3};
    int calls = 0;
    auto view = ranges::transform_view{ranges::all(source), [&calls](int& value) -> int& {
                                           ++calls;
                                           return value;
                                       }};
    EXPECT_EQ(view.size(), 3u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    ++it;
    EXPECT_EQ(calls, 0);
    *it = 20;
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(source, (vector<int>{1, 20, 3}));
}

TEST(TransformViewTest, EmptyConstSourceNeverInvokesTransform) {
    const vector<int> source;
    int calls = 0;
    const auto view = ranges::transform_view{ranges::all(source), [&calls](int value) {
                                                 ++calls;
                                                 return -value;
                                             }};
    EXPECT_EQ(view.size(), 0u);
    EXPECT_EQ(view.begin(), view.end());
    EXPECT_EQ(calls, 0);
}

#endif
