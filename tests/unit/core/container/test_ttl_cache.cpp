#include <NeForce/core/container/ttl_cache.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(TtlCacheTest, UsesDefaultAndExplicitLifetimes) {
    ttl_cache<int, int> cache(3, seconds(-60));
    cache.put(1, 10);
    cache.put(2, 20, seconds(60));
    EXPECT_FALSE(cache.get(1));
    ASSERT_TRUE(cache.get(2));
    EXPECT_EQ(*cache.get(2), 20);
    EXPECT_EQ(cache.size(), 1u);
    EXPECT_EQ(cache.capacity(), 3u);
}

TEST(TtlCacheTest, CleanupAndContainsRemoveExpiredEntries) {
    ttl_cache<int, int> cache(4);
    cache.put(1, 10, seconds(-60));
    cache.put(2, 20);
    cache.put(3, 30, seconds(-60));
    EXPECT_FALSE(cache.contains(1));
    EXPECT_EQ(cache.size(), 2u);
    cache.cleanup();
    cache.cleanup();
    EXPECT_EQ(cache.size(), 1u);
    EXPECT_FALSE(cache.get(3));
    EXPECT_TRUE(cache.contains(2));
    EXPECT_TRUE(cache.erase(2));
    EXPECT_FALSE(cache.erase(2));
}

TEST(TtlCacheTest, ReplacingExpiredEntryRestoresItAndObeysCapacity) {
    ttl_cache<int, int> cache(1);
    cache.put(1, -10, seconds(-60));
    cache.put(1, 10, seconds(60));
    ASSERT_TRUE(cache.get(1));
    EXPECT_EQ(*cache.get(1), 10);
    cache.put(2, 20);
    EXPECT_FALSE(cache.contains(1));
    EXPECT_TRUE(cache.contains(2));
    cache.clear();
    EXPECT_FALSE(cache.contains(2));
    EXPECT_EQ(cache.size(), 0u);
}

TEST(TtlCacheTest, RejectsZeroCapacityAndAllowsNoOpCleanup) {
    using cache_type = ttl_cache<int, int>;
    EXPECT_THROW(cache_type(0), value_exception);
    cache_type cache(2);
    cache.disable_cleanup();
    cache.cleanup();
    cache.clear();
    EXPECT_EQ(cache.size(), 0u);
    EXPECT_FALSE(cache.erase(0));
    EXPECT_FALSE(cache.contains(0));
    EXPECT_FALSE(cache.get(0));
}

TEST(TtlCacheTest, AccessRefreshesLifetimeAccordingToPolicy) {
    using cache_type = ttl_cache<int, int>;
    using policy = cache_type::refresh_policy;
    for (const auto selected: {policy::never, policy::on_access, policy::sliding_window}) {
        SCOPED_TRACE(static_cast<int>(selected));
        cache_type cache(2, seconds(-60));
        cache.set_refresh_policy(selected);
        cache.put(0, 12, seconds(60));
        EXPECT_TRUE(cache.contains(0));
        EXPECT_TRUE(cache.contains(0));
        const auto first_get = cache.get(0);
        ASSERT_TRUE(first_get);
        EXPECT_EQ(*first_get, 12);
        EXPECT_EQ(cache.contains(0), selected == policy::never);
        EXPECT_EQ(cache.size(), selected == policy::never ? 1u : 0u);
    }
}

TEST(TtlCacheTest, GetUpdatesEvictionOrderAndContainsDoesNot) {
    ttl_cache<int, int> cache(3);
    cache.put(1, 10);
    cache.put(2, 20);
    cache.put(3, 30);
    EXPECT_TRUE(cache.contains(1));
    ASSERT_TRUE(cache.get(2));
    cache.put(4, 40);
    EXPECT_FALSE(cache.contains(1));
    EXPECT_TRUE(cache.contains(2));
    EXPECT_TRUE(cache.contains(3));
    EXPECT_TRUE(cache.contains(4));
    EXPECT_EQ(cache.size(), 3u);
}

TEST(TtlCacheTest, BackgroundCleanupThreadRemovesExpiredEntries) {
    ttl_cache<int, int> cache(4);
    cache.enable_cleanup(milliseconds(5));
    cache.enable_cleanup(milliseconds(5));
    cache.put(1, 10, seconds(-60));
    cache.put(2, 20, seconds(60));
    for (int i = 0; i < 200 && cache.size() > 1; ++i) {
        this_thread::sleep_for(milliseconds(2));
    }
    EXPECT_EQ(cache.size(), 1u);
    EXPECT_FALSE(cache.contains(1));
    EXPECT_TRUE(cache.contains(2));
    cache.disable_cleanup();
    cache.disable_cleanup();
    EXPECT_EQ(cache.size(), 1u);
}
