#include <NeForce/core/algorithm/leonardo_heap.hpp>
#include <NeForce/core/algorithm/sort.hpp>
#include <NeForce/core/numeric/random/mt.hpp>
#include <NeForce/core/string/string.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    vector<int> random_vector(size_t n, uint32_t seed = 42) {
        random_mt mt(seed);
        vector<int> v(n);
        for (auto& x: v) {
            x = mt.next_int(-1000, 1000);
        }
        return v;
    }
} // namespace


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
