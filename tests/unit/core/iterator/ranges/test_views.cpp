#include <NeForce/core/iterator/ranges/views.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
#ifdef NEFORCE_STANDARD_20
using namespace neforce;

TEST(RangeViewsTest, OneClosureCanBeReusedWithEmptyAndOwningInputs) {
    namespace rv = ranges::views;
    const auto adapter = rv::drop(1) | (rv::take(2) | rv::transform([](int value) { return -value; }));
    for (int length = 0; length <= 4; ++length) {
        vector<int> source;
        for (int value = 0; value < length; ++value) {
            source.push_back(value);
        }
        auto view = neforce::move(source) | adapter;
        vector<int> actual;
        for (const int value: view) {
            actual.push_back(value);
        }
        if (length <= 1) {
            EXPECT_TRUE(actual.empty());
        } else if (length == 2) {
            EXPECT_EQ(actual, (vector<int>{-1}));
        } else {
            EXPECT_EQ(actual, (vector<int>{-1, -2}));
        }
    }
}

#endif
