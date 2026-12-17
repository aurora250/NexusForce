#include <NeForce/core/container/hashtable.hpp>
#include <NeForce/core/container/list.hpp>
#include <NeForce/core/container/vector.hpp>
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

TEST(CoreHashtableTest, EmptyBucketStorageOperationsAreSafe) {
    table_type empty{allocator<hashtable_node<int>>()};
    ASSERT_EQ(empty.buckets_size(), 0u);
    EXPECT_EQ(empty.bucket_index(5), 0u);
    EXPECT_EQ(empty.erase(5), 0u);
    EXPECT_EQ(empty.find(5), empty.end());
    const auto& read_only = empty;
    EXPECT_EQ(read_only.find(5), read_only.cend());
    EXPECT_EQ(read_only.count(5), 0u);
    const auto const_range = read_only.equal_range(5);
    EXPECT_EQ(const_range.first, read_only.cend());
    EXPECT_EQ(const_range.second, read_only.cend());
    const auto mutable_range = empty.equal_range(5);
    EXPECT_EQ(mutable_range.first, empty.end());
    EXPECT_EQ(mutable_range.second, empty.end());
    EXPECT_FLOAT_EQ(empty.load_factor(), 0.0f);
    EXPECT_FLOAT_EQ(empty.max_load_factor(), 1.0f);
}

TEST(CoreHashtableTest, ConstAndMutableLookupsOnCollisionChains) {
    table_type table(0);
    for (int key: {3, 1, 2}) {
        table.insert_unique(key);
    }
    const auto& read_only = table;
    EXPECT_NE(read_only.find(2), read_only.end());
    EXPECT_EQ(read_only.find(99), read_only.end());
    const auto found_range = read_only.equal_range(1);
    EXPECT_NE(found_range.first, found_range.second);
    EXPECT_EQ(*found_range.first, 1);
    const auto missing_const = read_only.equal_range(42);
    EXPECT_EQ(missing_const.first, read_only.end());
    EXPECT_EQ(missing_const.second, read_only.end());
    auto mutable_range = table.equal_range(1);
    EXPECT_NE(mutable_range.first, mutable_range.second);
    const auto missing_mutable = table.equal_range(42);
    EXPECT_EQ(missing_mutable.first, table.end());
    EXPECT_EQ(missing_mutable.second, table.end());
    EXPECT_EQ(table.count(99), 0u);
    EXPECT_TRUE(table.contains(3));
    EXPECT_FALSE(table.contains(99));
}

TEST(CoreHashtableTest, FilteredEqualityDistinguishesDuplicates) {
    table_type empty{allocator<hashtable_node<int>>()};
    EXPECT_TRUE(empty.equal_to(empty));
    table_type left(0);
    table_type right(0);
    left.insert_unique({1, 2, 3});
    right.insert_unique({1, 2});
    EXPECT_FALSE(left.equal_to(right));
    right.insert_unique(3);
    EXPECT_TRUE(left.equal_to(right));
    EXPECT_TRUE(left.equal_to(left));
    table_type different(0);
    different.insert_unique({1, 2, 4});
    EXPECT_FALSE(left.equal_to(different));

    table_type big_left(0);
    table_type big_right(0);
    for (int i = 0; i < 120; ++i) {
        big_left.insert_unique(i);
        big_right.insert_unique(i);
    }
    EXPECT_TRUE(big_left.equal_to(big_right));
    big_right.erase(50);
    big_right.insert_unique(500);
    EXPECT_FALSE(big_left.equal_to(big_right));

    table_type dup_left(0);
    table_type dup_right(0);
    for (int i = 0; i < 118; ++i) {
        dup_left.insert_unique(i);
        dup_right.insert_unique(i);
    }
    dup_left.insert_equal(5);
    dup_left.insert_equal(5);
    dup_right.insert_equal(5);
    dup_right.insert_equal(6);
    EXPECT_FALSE(dup_left.equal_to(dup_right));
}

TEST(CoreHashtableTest, SelfAssignmentSwapAndEraseValidation) {
    table_type table(0);
    table.insert_unique({1, 2, 3});
    table = table;
    EXPECT_EQ(table.size(), 3u);
    auto* self = &table;
    table = move(*self);
    EXPECT_EQ(table.size(), 3u);
    table.swap(table);
    EXPECT_EQ(table.size(), 3u);
    EXPECT_EQ(table.erase(table.end()), table.end());
    EXPECT_EQ(table.erase(table.end(), table.end()), table.end());
    table_type other(0);
    other.insert_unique(9);
    EXPECT_EQ(table.erase(other.begin()), table.end());
    EXPECT_EQ(table.erase(other.begin(), other.end()), table.end());
    const auto cit = table.cbegin();
    auto next = table.erase(cit);
    ASSERT_EQ(table.size(), 2u);
    EXPECT_NE(next, table.cend());
}

TEST(CoreHashtableTest, ReserveAndRangeInsertPaths) {
    table_type table(0);
    table.insert_unique(1);
    table.reserve(1);
    EXPECT_EQ(table.size(), 1u);
    EXPECT_THROW(table.reserve(static_cast<size_t>(7000000000000000000ULL)), value_exception);

    vector<int> forward_values{2, 3, 4};
    table.insert_unique(forward_values.begin(), forward_values.end());
    EXPECT_EQ(table.count(4), 1u);
    list<int> non_forward{5, 6};
    table.insert_equal(non_forward.begin(), non_forward.end());
    EXPECT_EQ(table.count(5), 1u);
    table.insert_equal(forward_values.begin(), forward_values.end());
    EXPECT_EQ(table.count(2), 2u);
    EXPECT_EQ(table.count(3), 2u);
}
