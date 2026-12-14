#include <NeForce/core/container/hashtable.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct constant_hash {
        size_t operator()(int) const noexcept { return 0; }
    };

    using table_type = hashtable<int, int, constant_hash, identity<int>, equal_to<int>, allocator<hashtable_node<int>>>;
} // namespace

TEST(CoreHashtableTest, ChainedCollisionsSurviveReserveAndMiddleErase) {
    table_type table(0);
    EXPECT_EQ(table.begin(), table.end());
    EXPECT_EQ(table.erase(99), 0u);
    for (int key = -20; key <= 20; ++key) {
        ASSERT_TRUE(table.insert_unique(key).second) << key;
    }
    EXPECT_EQ(table.bucket_size(0), 41u);
    auto duplicate = table.insert_unique(0);
    EXPECT_FALSE(duplicate.second);
    ASSERT_NE(duplicate.first, table.end());
    EXPECT_EQ(*duplicate.first, 0);
    table.reserve(256);
    EXPECT_EQ(table.bucket_size(0), 41u);
    EXPECT_EQ(table.erase(0), 1u);
    for (int key = -20; key <= 20; ++key) {
        EXPECT_EQ(table.count(key), key == 0 ? 0u : 1u) << key;
    }
    EXPECT_EQ(table.size(), 40u);
}

TEST(CoreHashtableTest, EqualRangeYieldsOnlyDuplicatesInCollidingChain) {
    table_type table(0);
    table.insert_equal({8, 0, 8, -1, 8, 0});
    const auto& read_only = table;
    auto matches = read_only.equal_range(8);
    EXPECT_EQ(distance(matches.first, matches.second), 3);
    for (auto it = matches.first; it != matches.second; ++it) {
        EXPECT_EQ(*it, 8);
    }
    auto missing = read_only.equal_range(6);
    EXPECT_EQ(missing.first, missing.second);
    EXPECT_EQ(table.erase(8), 3u);
    EXPECT_EQ(table.count(8), 0u);
    EXPECT_EQ(table.count(0), 2u);
    EXPECT_EQ(table.count(-1), 1u);
    EXPECT_EQ(table.erase(table.begin(), table.end()), table.end());
    EXPECT_TRUE(table.empty());
}

TEST(CoreHashtableTest, CopyMoveAndSwapRetainIndependentCollisionRuns) {
    table_type source(0);
    source.insert_equal({-3, -3, 2, 5});
    table_type copy(source);
    EXPECT_EQ(copy.erase(-3), 2u);
    EXPECT_EQ(source.count(-3), 2u);
    table_type assigned(0);
    assigned.insert_unique(99);
    assigned = source;
    EXPECT_EQ(assigned.count(-3), 2u);
    EXPECT_EQ(assigned.count(99), 0u);
    table_type moved(move(assigned));
    EXPECT_EQ(moved.count(-3), 2u);
    copy.swap(moved);
    EXPECT_EQ(copy.size(), 4u);
    EXPECT_EQ(moved.size(), 2u);
    EXPECT_EQ(moved.count(-3), 0u);
    moved = move(copy);
    EXPECT_EQ(moved.count(-3), 2u);
    EXPECT_EQ(moved.count(2), 1u);
    EXPECT_EQ(moved.count(5), 1u);
    ASSERT_NE(moved.find(-3), moved.end());
    EXPECT_EQ(moved.bucket_size(moved.find(-3).bucket()), 4u);
}

TEST(CoreHashtableTest, ReserveAtLowLoadFactorAvoidsGrowthUpToRequestedSize) {
    table_type table(0);
    table.max_load_factor(0.25f);
    table.reserve(40);
    const auto reserved = table.buckets_size();
    ASSERT_GE(reserved, 160u);
    EXPECT_FLOAT_EQ(table.max_load_factor(), 0.25f);
    EXPECT_FLOAT_EQ(table.load_factor(), 0.0f);
    for (int value = 0; value < 40; ++value) {
        ASSERT_TRUE(table.insert_unique(value).second);
    }
    EXPECT_EQ(table.buckets_size(), reserved);
    EXPECT_FLOAT_EQ(table.load_factor(), 40.0f / static_cast<float>(reserved));
    auto last = table.begin();
    ++last;
    const int removed = *table.begin();
    EXPECT_EQ(table.erase(table.begin()), last);
    EXPECT_EQ(table.count(removed), 0u);
    table.clear();
    EXPECT_FLOAT_EQ(table.load_factor(), 0.0f);
    EXPECT_TRUE(table.insert_unique(removed).second);
}
