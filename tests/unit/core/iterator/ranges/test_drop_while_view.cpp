#include <NeForce/core/iterator/ranges/drop_while_view.hpp>
#include <NeForce/core/iterator/ranges/ref_view.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(DropWhileViewTest, StopsTestingAfterTheFirstRejectedElement) {
    vector<int> source{2, 4, 1, 8, 3};
    vector<int> tested;
    auto view = ranges::drop_while_view{ranges::all(source), [&tested](int value) {
                                            tested.push_back(value);
                                            return value % 2 == 0;
                                        }};
    vector<int> actual;
    for (const auto value: view) {
        actual.push_back(value);
    }
    EXPECT_EQ(tested, (vector<int>{2, 4, 1}));
    EXPECT_EQ(actual, (vector<int>{1, 8, 3}));
}

TEST(DropWhileViewTest, EmptySourceDoesNotInvokePredicate) {
    vector<int> source;
    int calls = 0;
    auto view = ranges::drop_while_view{ranges::all(source), [&calls](int) {
                                            ++calls;
                                            return true;
                                        }};
    EXPECT_EQ(view.begin(), view.end());
    EXPECT_EQ(calls, 0);
}

#endif

TEST(DropWhileViewTest, IteratorAccessAndIncrement) {
    vector<int> source{2, 4, 1, 8};
    auto view = ranges::drop_while_view{ranges::all(source), [](int value) { return value % 2 == 0; }};
    auto begin = view.begin();
    ASSERT_NE(begin, view.end());
    EXPECT_EQ(begin.operator->(), &source[2]);
    auto previous = begin++;
    EXPECT_EQ(*previous, 1);
    EXPECT_EQ(*begin, 8);
    EXPECT_EQ(begin, begin);
    EXPECT_FALSE(begin != begin);
    auto end = view.end();
    EXPECT_EQ(end, view.end());
    --end;
    EXPECT_NE(end, view.end());
}
