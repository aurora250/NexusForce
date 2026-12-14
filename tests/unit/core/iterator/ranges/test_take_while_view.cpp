#include <NeForce/core/iterator/ranges/take_while_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(TakeWhileViewTest, StopsAtFirstFailureAndDoesNotInspectLaterElements) {
    vector<int> source{2, 4, 1, 8, 3};
    vector<int> tested;
    auto view = ranges::take_while_view{ranges::all(source), [&tested](int value) {
                                            tested.push_back(value);
                                            return value % 2 == 0;
                                        }};
    vector<int> actual;
    for (const auto value: view) {
        actual.push_back(value);
    }
    EXPECT_EQ(tested, (vector<int>{2, 4, 1}));
    EXPECT_EQ(actual, (vector<int>{2, 4}));
}

TEST(TakeWhileViewTest, EmptySourceDoesNotInvokePredicate) {
    vector<int> source;
    int calls = 0;
    const auto view = ranges::take_while_view{ranges::all(source), [&calls](int) {
                                                  ++calls;
                                                  return true;
                                              }};
    EXPECT_EQ(view.begin(), view.end());
    EXPECT_EQ(calls, 0);
}

#endif
