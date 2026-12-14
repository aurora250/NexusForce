#include <NeForce/core/algorithm/algorithm.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreAlgorithmTest, AggregateHeaderSupportsComposedAlgorithms) {
    int values[] = {5, -1, 5, 0, -1, 2};
    auto* first = begin(values);
    auto* last = end(values);
    sort(first, last);
    auto* distinct_end = unique(first, last);
    ASSERT_EQ(distance(first, distinct_end), 4);
    EXPECT_EQ(accumulate(first, distinct_end, 0), 6);
    EXPECT_EQ(*first, -1);
    EXPECT_EQ(*(distinct_end - 1), 5);
}
