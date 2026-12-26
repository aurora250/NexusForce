#include <NeForce/core/algorithm/partition.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/multiset.hpp>
#include <NeForce/core/container/vector.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(PartitionTest, EmptyRange) {
    vector<int> v;
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    EXPECT_EQ(mid, v.end());
    EXPECT_TRUE(v.empty());
}

TEST(PartitionTest, SingleElementTrue) {
    vector<int> v{2};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    EXPECT_EQ(mid, v.end());
    EXPECT_EQ(v, vector<int>({2}));
}

TEST(PartitionTest, SingleElementFalse) {
    vector<int> v{3};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    EXPECT_EQ(mid, v.begin());
    EXPECT_EQ(v, vector<int>({3}));
}

TEST(PartitionTest, AllTrue) {
    vector<int> v{2, 4, 6, 8};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    EXPECT_EQ(mid, v.end());
    EXPECT_EQ(v.size(), 4);
}

TEST(PartitionTest, AllFalse) {
    vector<int> v{1, 3, 5, 7};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    EXPECT_EQ(mid, v.begin());
    EXPECT_EQ(v, vector<int>({1, 3, 5, 7}));
}

TEST(PartitionTest, MixedValues) {
    vector<int> v{1, 2, 3, 4, 5, 6};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    bool ok = all_of(v.begin(), mid, [](int x) { return x % 2 == 0; }) &&
              all_of(mid, v.end(), [](int x) { return x % 2 != 0; });
    EXPECT_TRUE(ok);
    EXPECT_NE(mid, v.end());
    EXPECT_NE(mid, v.begin());
}

TEST(PartitionTest, ReturnIteratorPointsToFirstFalse) {
    vector<int> v{1, 2, 3, 4, 5};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x < 3; });
    for (auto it = v.begin(); it != mid; ++it) {
        EXPECT_LT(*it, 3);
    }
    for (auto it = mid; it != v.end(); ++it) {
        EXPECT_GE(*it, 3);
    }
}

TEST(PartitionTest, BidirectionalIterator) {
    list<int> v{1, 4, 2, 5, 3};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    EXPECT_TRUE(all_of(v.begin(), mid, [](int x) { return x % 2 == 0; }));
    EXPECT_TRUE(all_of(mid, v.end(), [](int x) { return x % 2 != 0; }));
}

TEST(PartitionTest, PredicateWithState) {
    vector<int> v{1, 2, 3, 4, 5, 6};
    int threshold = 3;
    auto pred = [&](int x) { return x < threshold; };
    auto mid = partition(v.begin(), v.end(), pred);
    for (auto it = v.begin(); it != mid; ++it) {
        EXPECT_LT(*it, threshold);
    }
    for (auto it = mid; it != v.end(); ++it) {
        EXPECT_GE(*it, threshold);
    }
}

TEST(PartitionTest, DuplicateValues) {
    vector<int> v{2, 2, 2, 1, 1, 1};
    auto mid = partition(v.begin(), v.end(), [](int x) { return x == 2; });
    bool ok =
            all_of(v.begin(), mid, [](int x) { return x == 2; }) && all_of(mid, v.end(), [](int x) { return x != 2; });
    EXPECT_TRUE(ok);
}

TEST(PartitionTest, SubrangePreservesSentinelsAndPermutesEveryInputExactlyOnce) {
    int values[] = {111, 3, -2, 3, 0, -2, 1, -111};
    const auto is_nonpositive = [](int value) { return value <= 0; };
    const auto midpoint = partition(values + 1, values + 7, is_nonpositive);
    EXPECT_EQ(midpoint, values + 4);
    EXPECT_TRUE(all_of(values + 1, midpoint, is_nonpositive));
    EXPECT_TRUE(none_of(midpoint, values + 7, is_nonpositive));
    EXPECT_EQ(count(values + 1, values + 7, -2), 2);
    EXPECT_EQ(count(values + 1, values + 7, 3), 2);
    EXPECT_EQ(count(values + 1, values + 7, 0), 1);
    EXPECT_EQ(count(values + 1, values + 7, 1), 1);
    EXPECT_EQ(values[0], 111);
    EXPECT_EQ(values[7], -111);
}

TEST(PartitionTest, SwapsInvertedPairsAtBothEndsOfTheRange) {
    vector<int> values{1, 3, 5, 2, 4, 6};
    auto midpoint = partition(values.begin(), values.end(), [](int value) { return value % 2 == 0; });
    EXPECT_EQ(midpoint, values.begin() + 3);
    for (int value = 1; value <= 6; ++value) {
        EXPECT_EQ(count(values.begin(), values.end(), value), 1);
    }
    EXPECT_TRUE(all_of(values.begin(), midpoint, [](int value) { return value % 2 == 0; }));
    EXPECT_TRUE(all_of(midpoint, values.end(), [](int value) { return value % 2 == 1; }));
}

TEST(PartitionTest, LomutoPartitionHandlesEveryPivotOrder) {
    vector<vector<int>> inputs = {
            {},
            {7},
            {1, 2},
            {2, 1},
            {2, 2},
            {1, 2, 3},
            {3, 2, 1},
            {2, 1, 3},
            {3, 1, 2},
            {2, 3, 1},
            {5, 5, 5, 5},
            {5, 1, 4, 2, 8, 0, 3},
            {9, 1, 8, 2, 7, 3, 6, 4, 5},
    };
    for (const auto& input: inputs) {
        vector<int> v = input;
        auto pivot_it = lomuto_partition(v.begin(), v.end());
        if (input.empty()) {
            EXPECT_EQ(pivot_it, v.end());
            continue;
        }
        bool pivot_from_input = false;
        for (int value: input) {
            if (value == *pivot_it) {
                pivot_from_input = true;
                break;
            }
        }
        EXPECT_TRUE(pivot_from_input);
        multiset<int> actual;
        multiset<int> expected;
        for (int value: v) {
            actual.insert(value);
        }
        for (int value: input) {
            expected.insert(value);
        }
        EXPECT_EQ(actual, expected);
        EXPECT_TRUE(all_of(v.begin(), pivot_it, [&pivot_it](int value) { return value < *pivot_it; }));
        EXPECT_TRUE(all_of(pivot_it + 1, v.end(), [&pivot_it](int value) { return value >= *pivot_it; }));
    }
}

TEST(PartitionTest, LomutoPartitionWithGreaterComparator) {
    vector<int> v{1, 5, 3, 5, 2, 9, 4};
    auto pivot_it = lomuto_partition(v.begin(), v.end(), greater<>{});
    EXPECT_TRUE(all_of(v.begin(), pivot_it, [&pivot_it](int value) { return value > *pivot_it; }));
    EXPECT_TRUE(all_of(pivot_it + 1, v.end(), [&pivot_it](int value) { return value <= *pivot_it; }));
}
