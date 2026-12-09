#include <NeForce/core/algorithm/set.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/iterator/insert_iterator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    vector<int> sorted(vector<int> v) {
        sort(v.begin(), v.end());
        return v;
    }
} // namespace


TEST(SetUnionTest, BothEmpty) {
    vector<int> a, b, out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetUnionTest, FirstEmpty) {
    vector<int> a, b = sorted({2, 4, 5});
    vector<int> out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, b);
}

TEST(SetUnionTest, SecondEmpty) {
    vector<int> a = sorted({1, 3, 6});
    vector<int> b, out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, a);
}

TEST(SetUnionTest, NoOverlap) {
    vector<int> a = sorted({1, 3, 5});
    vector<int> b = sorted({2, 4, 6});
    vector<int> out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({1, 2, 3, 4, 5, 6}));
}

TEST(SetUnionTest, CompleteOverlap) {
    vector<int> a = sorted({2, 3, 4});
    vector<int> b = sorted({2, 3, 4});
    vector<int> out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, a);
}

TEST(SetUnionTest, PartialOverlapWithDuplicates) {
    vector<int> a = sorted({1, 1, 2, 2, 3});
    vector<int> b = sorted({2, 2, 2, 4});
    vector<int> out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({1, 1, 2, 2, 2, 3, 4}));
}

TEST(SetUnionTest, SimpleValues) {
    vector<int> a = sorted({5, 10, 15, 20});
    vector<int> b = sorted({10, 20, 30});
    vector<int> out;
    set_union(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({5, 10, 15, 20, 30}));
}

TEST(SetIntersectionTest, BothEmpty) {
    vector<int> a, b, out;
    set_intersection(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetIntersectionTest, OneEmpty) {
    vector<int> a = sorted({1, 2, 3});
    vector<int> b, out;
    set_intersection(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetIntersectionTest, NoCommonElements) {
    vector<int> a = sorted({1, 3, 5});
    vector<int> b = sorted({2, 4, 6});
    vector<int> out;
    set_intersection(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetIntersectionTest, AllCommon) {
    vector<int> a = sorted({1, 2, 3});
    vector<int> b = sorted({1, 2, 3});
    vector<int> out;
    set_intersection(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, a);
}

TEST(SetIntersectionTest, PartialOverlapWithDuplicates) {
    vector<int> a = sorted({1, 2, 2, 3, 3, 4});
    vector<int> b = sorted({2, 2, 3, 5});
    vector<int> out;
    set_intersection(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({2, 2, 3}));
}

TEST(SetIntersectionTest, SimpleValues) {
    vector<int> a = sorted({0, 10, 20, 30, 40});
    vector<int> b = sorted({10, 20, 50});
    vector<int> out;
    set_intersection(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    vector<int> expect = sorted({10, 20});
    EXPECT_EQ(out, expect);
}

TEST(SetDifferenceTest, BothEmpty) {
    vector<int> a, b, out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetDifferenceTest, FirstEmpty) {
    vector<int> a, b = sorted({1, 2, 3});
    vector<int> out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetDifferenceTest, SecondEmpty) {
    vector<int> a = sorted({1, 2, 3});
    vector<int> b, out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, a);
}

TEST(SetDifferenceTest, NoOverlap) {
    vector<int> a = sorted({1, 3, 5});
    vector<int> b = sorted({2, 4, 6});
    vector<int> out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, a);
}

TEST(SetDifferenceTest, AllRemoved) {
    vector<int> a = sorted({1, 2, 3});
    vector<int> b = sorted({1, 2, 3});
    vector<int> out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetDifferenceTest, PartialOverlapWithDuplicates) {
    vector<int> a = sorted({1, 1, 2, 2, 3, 3, 4});
    vector<int> b = sorted({2, 3, 3, 5});
    vector<int> out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({1, 1, 2, 4}));
}

TEST(SetDifferenceTest, SimpleValues) {
    vector<int> a = sorted({5, 10, 15, 20, 25});
    vector<int> b = sorted({10, 20, 30});
    vector<int> out;
    set_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({5, 15, 25}));
}

TEST(SetSymmetricDifferenceTest, BothEmpty) {
    vector<int> a, b, out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetSymmetricDifferenceTest, FirstEmpty) {
    vector<int> a, b = sorted({2, 4, 5});
    vector<int> out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, b);
}

TEST(SetSymmetricDifferenceTest, SecondEmpty) {
    vector<int> a = sorted({1, 3, 6});
    vector<int> b, out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, a);
}

TEST(SetSymmetricDifferenceTest, NoCommon) {
    vector<int> a = sorted({1, 3, 5});
    vector<int> b = sorted({2, 4, 6});
    vector<int> out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({1, 2, 3, 4, 5, 6}));
}

TEST(SetSymmetricDifferenceTest, AllCommon) {
    vector<int> a = sorted({1, 2, 3});
    vector<int> b = sorted({1, 2, 3});
    vector<int> out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>{});
}

TEST(SetSymmetricDifferenceTest, PartialOverlapWithDuplicates) {
    vector<int> a = sorted({1, 1, 2, 2, 3, 4});
    vector<int> b = sorted({2, 2, 2, 3, 5});
    vector<int> out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({1, 1, 2, 4, 5}));
}

TEST(SetSymmetricDifferenceTest, SimpleValues) {
    vector<int> a = sorted({5, 10, 15, 20});
    vector<int> b = sorted({10, 20, 30});
    vector<int> out;
    set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), make_back_inserter(out));
    EXPECT_EQ(out, vector<int>({5, 15, 30}));
}
