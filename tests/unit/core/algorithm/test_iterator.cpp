#include <NeForce/core/algorithm/iterator.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreAlgorithmIteratorTest, RandomAccessReportsSignedDistance) {
    int values[] = {7, 8, 9};
    EXPECT_EQ(distance(values + 3, values), -3);
    EXPECT_EQ(distance(values + 3, values + 3), 0);
    auto* position = values + 3;
    advance(position, -2);
    EXPECT_EQ(position, values + 1);
    EXPECT_EQ(next(position, 0), position);
    EXPECT_EQ(prev(position), values);
}

TEST(CoreAlgorithmIteratorTest, BidirectionalAdvanceWalksBothDirections) {
    list<int> values = {10, 20, 30, 40};
    auto position = values.end();
    advance(position, -3);
    ASSERT_NE(position, values.end());
    EXPECT_EQ(*position, 20);
    EXPECT_EQ(distance(position, values.end()), 3);
    EXPECT_EQ(prev(position), values.begin());
    advance(position, 3u);
    EXPECT_EQ(position, values.end());
}

TEST(CoreAlgorithmIteratorTest, ToPointerRetainsIdentityAndConstness) {
    const vector<int> values = {31, 32, 33};
    const auto position = values.begin() + 1;
    static_assert(is_same_v<decltype(to_pointer(position)), const int*>);
    EXPECT_EQ(to_pointer(position), values.data() + 1);
    EXPECT_EQ(to_pointer(values.data()), values.data());
}

TEST(CoreAlgorithmIteratorTest, BidirectionalAdvanceZeroIsNoOp) {
    list<int> values = {1, 2, 3};
    auto begin_position = values.begin();
    auto middle_position = values.begin();
    ++middle_position;
    auto expected_middle = values.begin();
    ++expected_middle;
    advance(begin_position, 0);
    advance(middle_position, 0);
    EXPECT_EQ(begin_position, values.begin());
    EXPECT_EQ(middle_position, expected_middle);
    EXPECT_EQ(*middle_position, 2);
}
