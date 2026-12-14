#include <NeForce/core/algorithm/type_erase.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreTypeEraseAlgorithmTest, ArrayAccessKeepsExtentAndElementIdentity) {
    int values[] = {2, 4, 8};
    const auto& view = values;
    EXPECT_EQ(size(values), 3u);
    EXPECT_EQ(ssize(view), 3);
    EXPECT_EQ((data<int, 3>(values)), values + 0);
    EXPECT_EQ(cbegin(view), values + 0);
    EXPECT_EQ(cend(view), values + 3);
    EXPECT_EQ(end(values) - begin(values), 3);
    EXPECT_EQ(*crbegin(view), 8);
    EXPECT_EQ(*(crend(view) - 1), 2);
}

TEST(CoreTypeEraseAlgorithmTest, EmptyAndPopulatedContainersKeepTheirBounds) {
    vector<int> values;
    EXPECT_TRUE(empty(values));
    EXPECT_EQ(begin(values), end(values));
    EXPECT_EQ(rbegin(values), rend(values));
    EXPECT_EQ(size(values), 0u);
    EXPECT_EQ(ssize(values), 0);
    values.push_back(-9);
    EXPECT_FALSE(empty(values));
    EXPECT_EQ(data(values), &*begin(values));
    EXPECT_EQ(*rbegin(values), -9);
    const auto& read_only = values;
    static_assert(is_same_v<decltype(data(read_only)), const int*>);
    EXPECT_EQ(crbegin(read_only) + 1, crend(read_only));
}

TEST(CoreTypeEraseAlgorithmTest, DataPreservesNullAndNonNullPointers) {
    int value = 7;
    int* pointer = &value;
    EXPECT_EQ(data(pointer), &value);
    pointer = nullptr;
    EXPECT_EQ(data(pointer), nullptr);
}
