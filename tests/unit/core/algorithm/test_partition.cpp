#include <NeForce/core/algorithm/partition.hpp>
#include <NeForce/core/container/list.hpp>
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
