#include <NeForce/core/iterator/ranges/filter_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(FilterViewTest, PreservesLvalueIdentityWhileSkippingAdjacentRejects) {
    vector<int> source{2, -1, -2, 3, -3};
    auto view = ranges::filter_view{ranges::all(source), [](int value) { return value > 0; }};
    auto it = view.begin();
    ASSERT_NE(it, view.end());
    EXPECT_EQ(it.operator->(), &source[0]);
    auto previous = it++;
    EXPECT_EQ(*previous, 2);
    ASSERT_NE(it, view.end());
    EXPECT_EQ(*it, 3);
    *it = 13;
    EXPECT_EQ(++it, view.end());
    EXPECT_EQ(source, (vector<int>{2, -1, -2, 13, -3}));
}

TEST(FilterViewTest, EmptySourceDoesNotInvokePredicate) {
    vector<int> source;
    int calls = 0;
    auto view = ranges::filter_view{ranges::all(source), [&calls](int) {
                                        ++calls;
                                        return true;
                                    }};
    EXPECT_EQ(view.begin(), view.end());
    EXPECT_EQ(calls, 0);
}

#endif

TEST(FilterViewTest, DistanceBranchesAndSelfAssignment) {
    vector<int> source{1, 2, 3, 4, 5};
    auto view = ranges::filter_view{ranges::all(source), [](int value) { return value % 2 == 1; }};
    auto first = view.begin();
    auto last = view.end();
    EXPECT_EQ(first - first, 0);
    EXPECT_EQ(last - first, 3);
    EXPECT_EQ(first - last, -3);
    auto& alias = view;
    view = alias;
    vector<int> values;
    for (const int item: view) {
        values.push_back(item);
    }
    EXPECT_EQ(values, (vector<int>{1, 3, 5}));
}
