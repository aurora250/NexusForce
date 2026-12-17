#include <NeForce/core/container/flat_hashtable.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct constant_hash {
        size_t operator()(int) const noexcept { return 0; }
    };

    struct int_hash {
        size_t operator()(int value) const noexcept { return static_cast<size_t>(value); }
    };

    using table_type = flat_hashtable<int, int, constant_hash, identity<int>, equal_to<int>, allocator<int>>;
    using default_table_type = flat_hashtable<int, int, int_hash, identity<int>, equal_to<int>, allocator<int>>;
} // namespace


TEST(CoreFlatHashtableTest, LongCollisionChainSurvivesErasureAndRehash) {
    table_type table;
    EXPECT_EQ(table.find(0), table.end());
    EXPECT_EQ(table.erase(0), 0u);
    for (int key = 0; key < 45; ++key) {
        ASSERT_TRUE(table.insert_unique(key).second) << key;
    }
    for (int key = 1; key < 45; key += 2) {
        EXPECT_EQ(table.erase(key), 1u) << key;
    }
    for (int key = 0; key < 45; ++key) {
        EXPECT_EQ(table.count(key), key % 2 == 0 ? 1u : 0u) << key;
    }
    table.reserve(256);
    for (int key = 0; key < 45; ++key) {
        const auto insertion = table.insert_unique(key);
        EXPECT_EQ(insertion.second, key % 2 != 0) << key;
        ASSERT_NE(insertion.first, table.end());
        EXPECT_EQ(*insertion.first, key);
    }
    EXPECT_EQ(table.size(), 45u);
}

TEST(CoreFlatHashtableTest, ClearDiscardsEntriesAndTableCanBeReused) {
    table_type table;
    table.insert_unique({-9, 0, 7, -9});
    EXPECT_EQ(table.size(), 3u);
    ASSERT_NE(table.find(0), table.end());
    table.clear();
    table.clear();
    EXPECT_EQ(table.begin(), table.end());
    EXPECT_EQ(table.count(-9), 0u);
    EXPECT_TRUE(table.insert_unique(-9).second);
    EXPECT_EQ(table.size(), 1u);
    EXPECT_EQ(table.erase(-9), 1u);
    EXPECT_TRUE(table.empty());
}

TEST(CoreFlatHashtableTest, CopyAndMovePreserveDuplicatesAndDoNotAliasStorage) {
    table_type source;
    source.insert_equal({-3, 2, 2, 5, 2});
    table_type copy(source);
    EXPECT_EQ(copy.erase(2), 3u);
    EXPECT_EQ(source.count(2), 3u);
    table_type moved(move(source));
    EXPECT_EQ(moved.count(2), 3u);
    copy.swap(moved);
    EXPECT_EQ(copy.count(2), 3u);
    EXPECT_EQ(moved.count(2), 0u);
    moved = move(copy);
    EXPECT_EQ(moved.size(), 5u);
    EXPECT_EQ(moved.count(-3), 1u);
    EXPECT_EQ(moved.count(2), 3u);
    EXPECT_EQ(moved.count(5), 1u);
}

TEST(CoreFlatHashtableTest, ReservePreservesCapacityUntilRequestedSize) {
    table_type table;
    table.max_load_factor(0.5f);
    table.reserve(50);
    const auto reserved = table.capacity();
    ASSERT_GE(reserved, 100u);
    EXPECT_FLOAT_EQ(table.load_factor(), 0.0f);
    for (int value = 0; value < 50; ++value) {
        ASSERT_TRUE(table.emplace_unique(value).second);
    }
    EXPECT_EQ(table.capacity(), reserved);
    EXPECT_FLOAT_EQ(table.load_factor(), 50.0f / static_cast<float>(reserved));
    const auto& read_only = table;
    for (int value = 0; value < 50; ++value) {
        const auto range = read_only.equal_range(value);
        ASSERT_NE(range.first, range.second) << value;
        EXPECT_EQ(*range.first, value);
        auto following = range.first;
        EXPECT_EQ(++following, range.second);
    }
    const auto missing = read_only.equal_range(51);
    EXPECT_EQ(missing.first, read_only.end());
    EXPECT_EQ(missing.second, read_only.end());
}

TEST(CoreFlatHashtableTest, EmptyTableLookupsAndErases) {
    default_table_type table;
    EXPECT_EQ(table.find(1), table.end());
    EXPECT_EQ(table.count(1), 0u);
    EXPECT_FALSE(table.contains(1));
    const auto& read_only = table;
    EXPECT_EQ(read_only.find(1), read_only.cend());
    EXPECT_EQ(read_only.count(1), 0u);
    EXPECT_FALSE(read_only.contains(1));
    const auto const_range = read_only.equal_range(1);
    EXPECT_EQ(const_range.first, read_only.cend());
    EXPECT_EQ(const_range.second, read_only.cend());
    const auto mutable_range = table.equal_range(1);
    EXPECT_EQ(mutable_range.first, table.end());
    EXPECT_EQ(mutable_range.second, table.end());
    EXPECT_EQ(table.erase(1), 0u);
    EXPECT_EQ(table.erase(table.end()), table.end());
    EXPECT_EQ(table.erase(table.end(), table.end()), table.end());
    for (auto it = table.begin(); it != table.end(); ++it) {
        FAIL();
    }
    EXPECT_TRUE(table.empty());
}

TEST(CoreFlatHashtableTest, IterationCountsEveryLiveEntry) {
    table_type table;
    for (int i = 0; i < 64; ++i) {
        ASSERT_TRUE(table.insert_unique(i).second);
    }
    for (int i = 0; i < 64; i += 3) {
        ASSERT_EQ(table.erase(i), 1u);
    }
    size_t count = 0;
    for (auto it = table.begin(); it != table.end(); ++it) {
        EXPECT_FALSE(table.find(*it) == table.end());
        ++count;
    }
    EXPECT_EQ(count, table.size());
    const auto& read_only = table;
    size_t const_count = 0;
    for (auto it = read_only.cbegin(); it != read_only.cend(); ++it) {
        ++const_count;
    }
    EXPECT_EQ(const_count, table.size());
}

TEST(CoreFlatHashtableTest, EqualRangeAndLookupOnDuplicates) {
    table_type table;
    table.insert_equal({5, 5, 5});
    table.insert_unique({7, 9});
    const auto& read_only = table;
    EXPECT_TRUE(read_only.contains(5));
    EXPECT_EQ(read_only.count(5), 3u);
    EXPECT_EQ(read_only.count(8), 0u);
    const auto const_range = read_only.equal_range(5);
    EXPECT_EQ(distance(const_range.first, const_range.second), 3);
    const auto missing_range = read_only.equal_range(8);
    EXPECT_EQ(missing_range.first, read_only.end());
    EXPECT_EQ(missing_range.second, read_only.end());
    auto mutable_range = table.equal_range(5);
    EXPECT_EQ(distance(mutable_range.first, mutable_range.second), 3);
    auto mutable_missing = table.equal_range(8);
    EXPECT_EQ(mutable_missing.first, table.end());
    EXPECT_EQ(mutable_missing.second, table.end());
    const auto cit = table.cbegin();
    EXPECT_NE(table.erase(cit), table.cend());
    table.erase(table.begin(), table.end());
    EXPECT_TRUE(table.empty());
}

TEST(CoreFlatHashtableTest, InvalidEraseInputsAreIgnored) {
    table_type table;
    table.insert_unique({1, 2, 3});
    table_type other;
    other.insert_unique(9);
    EXPECT_EQ(table.erase(other.begin()), table.end());
    EXPECT_EQ(table.erase(other.begin(), other.end()), table.end());
    EXPECT_EQ(table.erase(table.end()), table.end());
    const auto empty_range = table.erase(table.begin(), table.begin());
    EXPECT_NE(empty_range, table.end());
    table.clear();
    table.clear();
    EXPECT_TRUE(table.empty());
    EXPECT_EQ(table.size(), 0u);
}

TEST(CoreFlatHashtableTest, EqualitySmallLargeAndSelf) {
    table_type empty_a;
    table_type empty_b;
    EXPECT_TRUE(empty_a.equal_to(empty_b));
    table_type left;
    table_type right;
    left.insert_unique({1, 2, 3});
    right.insert_unique({1, 2});
    EXPECT_FALSE(left.equal_to(right));
    right.insert_unique(3);
    EXPECT_TRUE(left.equal_to(right));
    EXPECT_TRUE(left.equal_to(left));
    right.erase(2);
    right.insert_unique(4);
    EXPECT_FALSE(left.equal_to(right));

    default_table_type big_a;
    default_table_type big_b;
    for (int i = 0; i < 120; ++i) {
        big_a.insert_unique(i);
        big_b.insert_unique(i);
    }
    EXPECT_TRUE(big_a.equal_to(big_b));
    big_b.erase(100);
    big_b.insert_unique(5000);
    EXPECT_FALSE(big_a.equal_to(big_b));

    table_type dup_left;
    table_type dup_right;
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

TEST(CoreFlatHashtableTest, SelfAssignmentMoveAndSwap) {
    table_type table;
    table.insert_unique({1, 2, 3});
    table = table;
    EXPECT_EQ(table.size(), 3u);
    auto* self = &table;
    table = move(*self);
    EXPECT_EQ(table.size(), 3u);
    table.swap(table);
    EXPECT_EQ(table.size(), 3u);
    EXPECT_TRUE(table.contains(2));
}

TEST(CoreFlatHashtableTest, TombstonesAreReusedAndPurged) {
    default_table_type table;
    table.max_load_factor(0.5f);
    for (int i = 0; i < 40; ++i) {
        ASSERT_TRUE(table.insert_unique(i).second);
    }
    for (int i = 0; i < 40; i += 2) {
        ASSERT_EQ(table.erase(i), 1u);
    }
    for (int i = 100; i < 140; ++i) {
        ASSERT_TRUE(table.insert_unique(i).second);
    }
    EXPECT_EQ(table.size(), 60u);
    for (int i = 0; i < 40; i += 2) {
        EXPECT_EQ(table.count(i), 0u);
    }
    table.reserve(10);
    EXPECT_EQ(table.size(), 60u);
    table.reserve(200);
    EXPECT_GE(table.capacity(), 400u);
    EXPECT_GE(table.load_factor(), 0.0f);
}
