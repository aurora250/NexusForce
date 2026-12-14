#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(RefViewTest, ConstWrapperKeepsSourceMutabilityAndReflectsGrowth) {
    vector<int> source;
    const ranges::ref_view view(source);
    EXPECT_TRUE(view.empty());
    source.push_back(5);
    ASSERT_EQ(view.size(), 1u);
    EXPECT_EQ(view.data(), source.data());
    *view.begin() = 15;
    EXPECT_EQ(source.front(), 15);
}

TEST(RefViewTest, OwningViewMovesSourceOutThroughRvalueBase) {
    auto view = ranges::all(vector<int>{1, 2, 3});
    static_assert(is_same_v<decltype(view), ranges::owning_view<vector<int>>>);
    auto extracted = neforce::move(view).base();
    EXPECT_EQ(extracted, (vector<int>{1, 2, 3}));
}

#endif
