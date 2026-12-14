#include <NeForce/core/iterator/ranges/drop_view.hpp>
#include <NeForce/core/iterator/ranges/iota_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(DropViewTest, CountClampsAtNoncommonSentinel) {
    const auto base = ranges::iota_view{-3, 0};
    for (const int count: {3, 4, 100}) {
        const ranges::drop_view view{base, count};
        EXPECT_EQ(view.begin(), view.end());
    }
}

TEST(DropViewTest, RetainedElementsAliasTheSource) {
    vector<int> source{3, 5, 7};
    auto view = ranges::drop_view{ranges::all(source), 2};
    ASSERT_EQ(view.size(), 1u);
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    *it = -7;
    EXPECT_EQ(++it, view.end());
    EXPECT_EQ(source, (vector<int>{3, 5, -7}));
}

#endif
