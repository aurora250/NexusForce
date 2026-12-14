#include <NeForce/core/container/flat_hashtable.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct constant_hash {
        size_t operator()(int) const noexcept { return 0; }
    };

    using table_type = flat_hashtable<int, int, constant_hash, identity<int>, equal_to<int>, allocator<int>>;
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
