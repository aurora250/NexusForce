#include <NeForce/core/algorithm/numeric.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(NumericTest, Accumulate_Default) {
    vector<int> v{1, 2, 3, 4, 5};
    EXPECT_EQ(accumulate(v.begin(), v.end(), 0), 15);
    EXPECT_EQ(accumulate(v.begin(), v.end(), 10), 25);
}

TEST(NumericTest, Accumulate_DifferentInitType) {
    vector<int> v{1, 2, 3};
    double res = accumulate(v.begin(), v.end(), 0.5);
    EXPECT_DOUBLE_EQ(res, 6.5);
}

TEST(NumericTest, Accumulate_BinaryOp) {
    vector<int> v{1, 2, 3, 4};
    int res = accumulate(v.begin(), v.end(), 1, multiplies<>{});
    EXPECT_EQ(res, 24);
}

TEST(NumericTest, Accumulate_EmptyRange) {
    vector<int> v;
    EXPECT_EQ(accumulate(v.begin(), v.end(), 5), 5);
}

TEST(NumericTest, AdjacentDifference_Default) {
    vector<int> v{1, 3, 6, 10};
    vector<int> out(4);
    auto it = adjacent_difference(v.begin(), v.end(), out.begin());
    vector<int> expected{1, 2, 3, 4};
    EXPECT_EQ(out, expected);
    EXPECT_EQ(it, out.end());
}

TEST(NumericTest, AdjacentDifference_SingleElement) {
    vector<int> v{42};
    vector<int> out(1);
    auto it = adjacent_difference(v.begin(), v.end(), out.begin());
    EXPECT_EQ(out[0], 42);
    EXPECT_EQ(it, out.end());
}

TEST(NumericTest, AdjacentDifference_EmptyRange) {
    vector<int> v;
    vector<int> out;
    auto it = adjacent_difference(v.begin(), v.end(), out.begin());
    EXPECT_EQ(it, out.begin());
}

TEST(NumericTest, AdjacentDifference_CustomOp) {
    vector<int> v{1, 2, 3, 4};
    vector<int> out(4);
    adjacent_difference(v.begin(), v.end(), out.begin(), plus<>{});
    EXPECT_EQ(out, vector<int>({1, 3, 5, 7}));
}

TEST(NumericTest, AdjacentDifference_InPlace) {
    vector<int> v{1, 3, 6, 10};
    auto it = adjacent_difference(v.begin(), v.end(), v.begin());
    EXPECT_EQ(v, vector<int>({1, 2, 3, 4}));
    EXPECT_EQ(it, v.end());
}

TEST(NumericTest, InnerProduct_Default) {
    vector<int> a{1, 2, 3};
    vector<int> b{4, 5, 6};
    EXPECT_EQ(inner_product(a.begin(), a.end(), b.begin(), 0), 32);
    EXPECT_EQ(inner_product(a.begin(), a.end(), b.begin(), 10), 42);
}

TEST(NumericTest, InnerProduct_MixedType) {
    vector<int> a{1, 2, 3};
    vector<double> b{0.5, 0.5, 1.0};
    double res = inner_product(a.begin(), a.end(), b.begin(), 0.0);
    EXPECT_DOUBLE_EQ(res, 1 * 0.5 + 2 * 0.5 + 3 * 1.0);
}

TEST(NumericTest, InnerProduct_CustomOps) {
    vector<int> a{1, 2, 3};
    vector<int> b{4, 5, 6};
    int res = inner_product(a.begin(), a.end(), b.begin(), 0, plus<>{}, minus<>{});
    EXPECT_EQ(res, -9);
}

TEST(NumericTest, InnerProduct_EmptyRange) {
    vector<int> a, b;
    EXPECT_EQ(inner_product(a.begin(), a.end(), b.begin(), 100), 100);
}

TEST(NumericTest, PartialSum_Default) {
    vector<int> v{1, 2, 3, 4};
    vector<int> out(4);
    auto it = partial_sum(v.begin(), v.end(), out.begin());
    vector<int> expected{1, 3, 6, 10};
    EXPECT_EQ(out, expected);
    EXPECT_EQ(it, out.end());
}

TEST(NumericTest, PartialSum_SingleElement) {
    vector<int> v{7};
    vector<int> out(1);
    auto it = partial_sum(v.begin(), v.end(), out.begin());
    EXPECT_EQ(out[0], 7);
    EXPECT_EQ(it, out.end());
}

TEST(NumericTest, PartialSum_EmptyRange) {
    vector<int> v;
    vector<int> out;
    auto it = partial_sum(v.begin(), v.end(), out.begin());
    EXPECT_EQ(it, out.begin());
}

TEST(NumericTest, PartialSum_CustomOp) {
    vector<int> v{1, 2, 3, 4};
    vector<int> out(4);
    partial_sum(v.begin(), v.end(), out.begin(), multiplies<>{});
    EXPECT_EQ(out, vector<int>({1, 2, 6, 24}));
}

TEST(NumericTest, PartialSum_InPlace) {
    vector<int> v{1, 2, 3, 4};
    auto it = partial_sum(v.begin(), v.end(), v.begin());
    EXPECT_EQ(v, vector<int>({1, 3, 6, 10}));
    EXPECT_EQ(it, v.end());
}

TEST(NumericTest, Iota_Basic) {
    vector<int> v(5);
    sequence_fill(v.begin(), v.end(), 10);
    EXPECT_EQ(v, vector<int>({10, 11, 12, 13, 14}));
}

TEST(NumericTest, Iota_EmptyRange) {
    vector<int> v;
    sequence_fill(v.begin(), v.end(), 0);
    EXPECT_TRUE(v.empty());
}

TEST(NumericTest, Iota_DifferentValueType) {
    vector<double> v(3);
    sequence_fill(v.begin(), v.end(), 1.5);
    EXPECT_DOUBLE_EQ(v[0], 1.5);
    EXPECT_DOUBLE_EQ(v[1], 2.5);
    EXPECT_DOUBLE_EQ(v[2], 3.5);
}

TEST(NumericTest, BidirectionalIterator) {
    list<int> l{1, 2, 3};
    EXPECT_EQ(accumulate(l.begin(), l.end(), 0), 6);
    vector<int> out(l.size());
    adjacent_difference(l.begin(), l.end(), out.begin());
    EXPECT_EQ(out, vector<int>({1, 1, 1}));
    partial_sum(l.begin(), l.end(), out.begin());
    EXPECT_EQ(out, vector<int>({1, 3, 6}));
    list<int> l2{2, 2, 2};
    EXPECT_EQ(inner_product(l.begin(), l.end(), l2.begin(), 0), 2 + 4 + 6);
}
