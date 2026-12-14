#include <NeForce/core/iterator/ranges/distinct_view.hpp>
#include <NeForce/core/iterator/ranges/views.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(DistinctViewTest, EmptyAndAllEqualSources) {
    vector<int> source;
    auto view = ranges::views::distinct(source);
    EXPECT_EQ(view.begin(), view.end());
    source = {5, 5, 5, 5};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it, 5);
    EXPECT_EQ(++it, view.end());
}

TEST(DistinctViewTest, KeepsFirstProjectedRepresentativeAcrossTraversals) {
    vector<int> source{21, 12, 22, 31, 33, 24};
    const auto view = source | ranges::views::distinct_by([](int value) { return value / 10; });
    for (int pass = 0; pass < 2; ++pass) {
        vector<int> actual;
        for (const auto value: view) {
            actual.push_back(value);
        }
        EXPECT_EQ(actual, (vector<int>{21, 12, 31}));
    }
}

#endif
