#include <NeForce/core/container/lru_cache.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(LruCacheTest, RejectsZeroCapacityAndEvictsAtCapacityOne) {
    using cache_type = lru_cache<int, int>;
    EXPECT_THROW(cache_type(0), value_exception);
    cache_type cache(1);
    EXPECT_FALSE(cache.get(0));
    EXPECT_FALSE(cache.erase(0));
    cache.put(0, -1);
    cache.put(0, -2);
    ASSERT_TRUE(cache.peek(0));
    EXPECT_EQ(*cache.peek(0), -2);
    cache.put(1, 0);
    EXPECT_EQ(cache.size(), 1u);
    EXPECT_EQ(cache.capacity(), 1u);
    EXPECT_FALSE(cache.contains(0));
    ASSERT_TRUE(cache.get(1));
    EXPECT_EQ(*cache.get(1), 0);
}

TEST(LruCacheTest, GetAndUpdateChangeEvictionOrderWhilePeekPreservesIt) {
    lru_cache<int, int> cache(3);
    cache.put(1, 10);
    cache.put(2, 20);
    cache.put(3, 30);
    ASSERT_TRUE(cache.peek(1));
    ASSERT_TRUE(cache.get(2));
    cache.put(4, 40);
    EXPECT_FALSE(cache.contains(1));
    cache.put(3, -30);
    cache.put(5, 50);
    EXPECT_FALSE(cache.contains(2));
    EXPECT_TRUE(cache.contains(4));
    ASSERT_TRUE(cache.peek(3));
    EXPECT_EQ(*cache.peek(3), -30);
}

TEST(LruCacheTest, RemoveIfAndEraseLeaveSurvivorsInOrder) {
    lru_cache<int, int> cache(4);
    for (int key = 0; key < 4; ++key) {
        cache.put(key, key * key);
    }
    cache.remove_if([](const auto& entry) { return entry.second % 2 == 0; });
    EXPECT_EQ(cache.size(), 2u);
    EXPECT_FALSE(cache.contains(0));
    EXPECT_FALSE(cache.contains(2));
    EXPECT_TRUE(cache.erase(1));
    EXPECT_FALSE(cache.erase(1));
    ASSERT_TRUE(cache.peek(3));
    EXPECT_EQ(*cache.peek(3), 9);
    cache.clear();
    EXPECT_EQ(cache.size(), 0u);
    cache.put(3, 0);
    ASSERT_TRUE(cache.peek(3));
    EXPECT_EQ(*cache.peek(3), 0);
}

TEST(LruCacheTest, ContainsAndMissesPreserveEvictionOrder) {
    lru_cache<int, int> cache(2);
    cache.put(1, 10);
    cache.put(2, 20);
    EXPECT_TRUE(cache.contains(1));
    EXPECT_FALSE(cache.get(9));
    EXPECT_FALSE(cache.peek(9));
    cache.put(3, 30);
    EXPECT_FALSE(cache.contains(1));
    EXPECT_TRUE(cache.contains(2));
    EXPECT_TRUE(cache.contains(3));
}

TEST(LruCacheTest, ExpirationAndRemovalHandleEveryEntry) {
    lru_cache<int, int> cache(3);
    cache.remove_expired(seconds(-1));
    cache.put(1, 10);
    cache.put(2, 20);
    cache.put(3, 30);
    cache.remove_expired(seconds(60));
    EXPECT_EQ(cache.size(), 3u);
    cache.remove_if([](const auto&) { return false; });
    EXPECT_EQ(cache.size(), 3u);
    cache.remove_expired(seconds(-1));
    EXPECT_EQ(cache.size(), 0u);
    EXPECT_FALSE(cache.peek(1));
    EXPECT_FALSE(cache.peek(2));
    EXPECT_FALSE(cache.peek(3));
    cache.put(2, 200);
    ASSERT_TRUE(cache.peek(2));
    EXPECT_EQ(*cache.peek(2), 200);
}

TEST(LruCacheTest, MovingPopulatedCachePreservesEvictionOrder) {
    lru_cache<int, int> source(2);
    source.put(1, 10);
    source.put(2, 20);
    ASSERT_TRUE(source.get(1));
    lru_cache<int, int> transferred(move(source));
    lru_cache<int, int> target(1);
    target.put(-1, -10);
    target = move(transferred);
    EXPECT_EQ(target.capacity(), 2u);
    EXPECT_FALSE(target.contains(-1));
    target.put(3, 30);
    ASSERT_TRUE(target.peek(1));
    EXPECT_EQ(*target.peek(1), 10);
    EXPECT_FALSE(target.contains(2));
    EXPECT_TRUE(target.contains(3));
}
