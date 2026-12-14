#include <NeForce/core/algorithm/leonardo_heap.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
#include <helper/algorithm.hpp>
using namespace test;
using namespace neforce;

TEST(SmoothSortTest, Empty) {
    vector<int> v;
    smooth_sort(v.begin(), v.end());
    EXPECT_TRUE(v.empty());
}

TEST(SmoothSortTest, Single) {
    vector<int> v{42};
    smooth_sort(v.begin(), v.end());
    EXPECT_EQ(v[0], 42);
}

TEST(SmoothSortTest, Basic) {
    auto v = random_vector(60, 555);
    auto expected = v;
    sort(expected.begin(), expected.end());
    smooth_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(SmoothSortTest, Sorted) {
    vector<int> v{1, 2, 3, 4, 5};
    smooth_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SmoothSortTest, Reverse) {
    vector<int> v{5, 4, 3, 2, 1};
    smooth_sort(v.begin(), v.end());
    EXPECT_TRUE(is_sorted(v.begin(), v.end()));
}

TEST(SmoothSortTest, Duplicates) {
    vector<int> v{3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5};
    auto expected = v;
    sort(expected.begin(), expected.end());
    smooth_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(SmoothSortTest, LargeRandom) {
    auto v = random_vector(1000, 12345);
    auto expected = v;
    sort(expected.begin(), expected.end());
    smooth_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(SmoothSortTest, CustomType) {
    vector<string> v{"apple", "banana", "cherry", "date", "fig"};
    auto expected = v;
    sort(expected.begin(), expected.end());
    smooth_sort(v.begin(), v.end());
    EXPECT_EQ(v, expected);
}

TEST(LeonardoHeapTest, MakeAndPopKeepMaximumAtTheEndOfEveryActivePrefix) {
    int values[] = {91, -3, 4, 4, 1, -8, 3, -19, 6, 0, 92};
    auto* first = values + 1;
    auto* last = values + 10;
    make_leonardo_heap(first, last);
    const int expected[] = {6, 4, 4, 3, 1, 0, -3, -8, -19};
    for (int maximum: expected) {
        ASSERT_EQ(*(last - 1), maximum);
        pop_leonardo_heap(first, last--);
    }
    pop_leonardo_heap(first, last);
    EXPECT_EQ(values[0], 91);
    EXPECT_EQ(values[10], 92);
}

TEST(LeonardoHeapTest, PushKeepsMaximumAtTheEndOfEveryGrowingPrefix) {
    int values[] = {100, -4, -5, -3, -3, 0, -6, 1, -1, 9, -100};
    const int expected[] = {-4, -4, -3, -3, 0, 0, 1, 1, 9};
    auto* first = values + 1;
    push_leonardo_heap(first, first);
    size_t i = 0;
    for (int maximum: expected) {
        push_leonardo_heap(first, first + i + 1);
        EXPECT_EQ(first[i], maximum) << i;
        ++i;
    }
    EXPECT_EQ(values[0], 100);
    EXPECT_EQ(values[10], -100);
}

TEST(SmoothSortTest, MatchesStandardSortAroundLeonardoNumberBoundaries) {
    const size_t counts[] = {2, 3, 4, 5, 6, 8, 9, 10, 14, 15, 16, 24, 25, 26, 40, 41, 42, 66, 67, 68};
    for (size_t count: counts) {
        SCOPED_TRACE(count);
        auto actual = random_vector(count + 2, 2747);
        actual.front() = 91;
        actual.back() = -92;
        auto expected = actual;
        sort(expected.data() + 1, expected.data() + count + 1);
        smooth_sort(actual.begin() + 1, actual.end() - 1);
        EXPECT_EQ(actual, expected);
    }
}
