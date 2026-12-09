#include <NeForce/core/algorithm/permutation.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(IsPermutationTest, BothEmpty) {
    vector<int> v1, v2;
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
}

TEST(IsPermutationTest, OneEmpty) {
    vector<int> v1 = {1};
    vector<int> v2;
    EXPECT_FALSE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
    EXPECT_FALSE(is_permutation(v2.begin(), v2.end(), v1.begin(), v1.end()));
}

TEST(IsPermutationTest, DifferentSize) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {1, 2};
    EXPECT_FALSE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
}

TEST(IsPermutationTest, SameSequence) {
    vector<int> v1 = {1, 2, 3, 4};
    vector<int> v2 = {1, 2, 3, 4};
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
}

TEST(IsPermutationTest, SimplePermutation) {
    vector<int> v1 = {1, 2, 3, 4};
    vector<int> v2 = {4, 2, 1, 3};
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
}

TEST(IsPermutationTest, DifferentElements) {
    vector<int> v1 = {1, 2, 3};
    vector<int> v2 = {1, 2, 4};
    EXPECT_FALSE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
}

TEST(IsPermutationTest, WithDuplicates) {
    vector<int> v1 = {1, 2, 2, 3};
    vector<int> v2 = {2, 1, 3, 2};
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));

    vector<int> v3 = {1, 2, 3, 3};
    EXPECT_FALSE(is_permutation(v1.begin(), v1.end(), v3.begin(), v3.end()));
}

TEST(IsPermutationTest, PredicateVersion) {
    vector<string> v1 = {"a", "B", "c"};
    vector<string> v2 = {"A", "b", "C"};
    auto iequal = [](const string& a, const string& b) {
        return equal(a.begin(), a.end(), b.begin(),
                     [](char ca, char cb) { return to_lowercase(ca) == to_lowercase(cb); });
    };
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end(), iequal));
}

TEST(IsPermutationTest, TransparentComparator) {
    vector<int> v1 = {1, 2, 3};
    vector<long> v2 = {3L, 1L, 2L};
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));
}

TEST(IsPermutationTest, PrefixMismatchEarly) {
    vector<int> v1 = {1, 2, 3, 4};
    vector<int> v2 = {1, 3, 2, 4};
    EXPECT_TRUE(is_permutation(v1.begin(), v1.end(), v2.begin(), v2.end()));

    vector<int> v3 = {1, 2, 3, 4, 5};
    vector<int> v4 = {1, 2, 3, 4, 6};
    EXPECT_FALSE(is_permutation(v3.begin(), v3.end(), v4.begin(), v4.end()));
}

TEST(NextPermutationTest, EmptyRange) {
    vector<int> v;
    EXPECT_FALSE(next_permutation(v.begin(), v.end()));
    EXPECT_TRUE(v.empty());
}

TEST(NextPermutationTest, SingleElement) {
    vector<int> v = {5};
    EXPECT_FALSE(next_permutation(v.begin(), v.end()));
    EXPECT_EQ(v.front(), 5);
}

TEST(NextPermutationTest, BasicSequence) {
    vector<int> v = {1, 2, 3};
    vector<vector<int>> expected = {{1, 3, 2}, {2, 1, 3}, {2, 3, 1}, {3, 1, 2}, {3, 2, 1}};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_TRUE(next_permutation(v.begin(), v.end()));
        EXPECT_EQ(v, expected[i]);
    }
    EXPECT_FALSE(next_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(NextPermutationTest, DescendingOrder) {
    vector<int> v = {3, 2, 1};
    EXPECT_FALSE(next_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(NextPermutationTest, WithDuplicates) {
    vector<int> v = {1, 1, 2};
    EXPECT_TRUE(next_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 2, 1}));
    EXPECT_TRUE(next_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{2, 1, 1}));
    EXPECT_FALSE(next_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 1, 2}));
}

TEST(NextPermutationTest, CustomComparator) {
    vector<int> v = {3, 2, 1};
    EXPECT_TRUE(next_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{3, 1, 2}));
    EXPECT_TRUE(next_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{2, 3, 1}));
    EXPECT_TRUE(next_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{2, 1, 3}));
    EXPECT_TRUE(next_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{1, 3, 2}));
    EXPECT_TRUE(next_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
    EXPECT_FALSE(next_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{3, 2, 1}));
}

TEST(NextPermutationTest, NonContainerBidirectionalIterator) {
    list<int> l = {1, 2, 3};
    EXPECT_TRUE(next_permutation(l.begin(), l.end()));
    EXPECT_EQ(l, (list<int>{1, 3, 2}));
}

TEST(PrevPermutationTest, EmptyRange) {
    vector<int> v;
    EXPECT_FALSE(prev_permutation(v.begin(), v.end()));
    EXPECT_TRUE(v.empty());
}

TEST(PrevPermutationTest, SingleElement) {
    vector<int> v = {5};
    EXPECT_FALSE(prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v.front(), 5);
}

TEST(PrevPermutationTest, BasicSequence) {
    vector<int> v = {3, 2, 1};
    vector<vector<int>> expected = {{3, 1, 2}, {2, 3, 1}, {2, 1, 3}, {1, 3, 2}, {1, 2, 3}};
    for (size_t i = 0; i < expected.size(); ++i) {
        EXPECT_TRUE(prev_permutation(v.begin(), v.end()));
        EXPECT_EQ(v, expected[i]);
    }
    EXPECT_FALSE(prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{3, 2, 1}));
}

TEST(PrevPermutationTest, AscendingOrder) {
    vector<int> v = {1, 2, 3};
    EXPECT_FALSE(prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{3, 2, 1}));
}

TEST(PrevPermutationTest, WithDuplicates) {
    vector<int> v = {2, 1, 1};
    EXPECT_TRUE(prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 2, 1}));
    EXPECT_TRUE(prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{1, 1, 2}));
    EXPECT_FALSE(prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, (vector<int>{2, 1, 1}));
}

TEST(PrevPermutationTest, CustomComparator) {
    vector<int> v = {1, 2, 3};

    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{1, 3, 2}));

    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{2, 1, 3}));

    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{2, 3, 1}));

    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{3, 1, 2}));

    EXPECT_TRUE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{3, 2, 1}));

    EXPECT_FALSE(prev_permutation(v.begin(), v.end(), greater<int>()));
    EXPECT_EQ(v, (vector<int>{1, 2, 3}));
}

TEST(PrevPermutationTest, BidirectionalIterator) {
    list<int> l = {3, 2, 1};
    EXPECT_TRUE(prev_permutation(l.begin(), l.end()));
    EXPECT_EQ(l, (list<int>{3, 1, 2}));
}

TEST(PermutationConsistency, NextPrevRoundTrip) {
    vector<int> original = {1, 3, 2};
    auto v = original;
    next_permutation(v.begin(), v.end());
    EXPECT_NE(v, original);
    prev_permutation(v.begin(), v.end());
    EXPECT_EQ(v, original);
}

TEST(PermutationConsistency, AllPermutationsGenerated) {
    vector<int> v = {1, 2, 2, 3};
    vector<vector<int>> all;
    auto start = v;

    do {
        all.push_back(v);
    } while (next_permutation(v.begin(), v.end()));
    EXPECT_EQ(all.size(), 12);

    auto sorted = all;
    sort(sorted.begin(), sorted.end());
    auto last = unique(sorted.begin(), sorted.end());
    EXPECT_EQ(distance(sorted.begin(), last), 12);
    EXPECT_EQ(v, start);
    EXPECT_EQ(all.back(), (vector<int>{3, 2, 2, 1}));

    vector<vector<int>> rev;
    v = all.back();
    do {
        rev.push_back(v);
    } while (prev_permutation(v.begin(), v.end()));
    EXPECT_EQ(v, all.back());
    EXPECT_EQ(rev.size(), 12);

    reverse(all.begin(), all.end());
    EXPECT_EQ(rev, all);
}
