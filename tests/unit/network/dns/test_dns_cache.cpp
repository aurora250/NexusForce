#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/dns/dns_cache.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::dns;

namespace {
    dns_query_result make_result(const string& ip) {
        dns_query_result result;
        result.answers.push_back(dns_record{"example.com", dns_record::A, dns_class::internet, 60, ip});
        return result;
    }

    string answer_of(const dns_query_result& result) {
        return result.answers.empty() ? string{} : result.answers.front().data;
    }
} // namespace


TEST(DNSCache, PutGetAndStats) {
    dns_cache_config config;
    config.capacity = 4_B;
    config.max_ttl = seconds{300};
    config.prefetch_threshold = seconds{0};

    dns_cache cache(config);
    EXPECT_EQ(cache.capacity(), 4_B);
    EXPECT_TRUE(cache.enabled());
    EXPECT_EQ(cache.size(), 0u);

    cache.put("example.com|A|IN", make_result("192.0.2.1"), seconds{30});
    EXPECT_EQ(cache.size(), 1u);

    bool stale = true;
    const auto hit = cache.get("example.com|A|IN", false, &stale);
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(answer_of(*hit), "192.0.2.1");
    EXPECT_FALSE(stale);

    EXPECT_FALSE(cache.get("missing", false, &stale).has_value());
    EXPECT_FALSE(stale);

    const auto stats = cache.stats();
    EXPECT_EQ(stats.hits, 1u);
    EXPECT_EQ(stats.misses, 1u);
    EXPECT_EQ(stats.stale_hits, 0u);
    EXPECT_EQ(stats.inserts, 1u);
}

TEST(DNSCache, TtlExpiryAndStaleWindow) {
    dns_cache_config config;
    config.serve_stale = seconds{1};
    config.prefetch_threshold = seconds{0};
    dns_cache cache(config);

    cache.put("live", make_result("192.0.2.2"), seconds{60});
    bool stale = true;
    auto hit = cache.get("live", true, &stale);
    ASSERT_TRUE(hit.has_value());
    EXPECT_FALSE(stale);

    cache.put("expired", make_result("192.0.2.3"), seconds{0});
    hit = cache.get("expired", true, &stale);
    ASSERT_TRUE(hit.has_value());
    EXPECT_TRUE(stale);
    EXPECT_EQ(cache.stats().stale_hits, 1u);

    hit = cache.get("expired", false, &stale);
    EXPECT_FALSE(hit.has_value());
    EXPECT_FALSE(stale);
    EXPECT_EQ(cache.size(), 2u);
}

TEST(DNSCache, StaleEntryIsDroppedAfterWindow) {
    dns_cache_config config;
    config.serve_stale = seconds{1};
    config.prefetch_threshold = seconds{0};
    dns_cache cache(config);

    cache.put("expired", make_result("192.0.2.4"), seconds{0});
    this_thread::sleep_for(milliseconds{1100});

    bool stale = true;
    const auto hit = cache.get("expired", true, &stale);
    EXPECT_FALSE(hit.has_value());
    EXPECT_FALSE(stale);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(DNSCache, TtlCappedByMaxTtl) {
    dns_cache_config capped;
    capped.max_ttl = seconds{2};
    capped.prefetch_threshold = seconds{0};
    dns_cache short_lived(capped);
    short_lived.put("capped", make_result("192.0.2.5"), seconds{300});
    this_thread::sleep_for(milliseconds{2100});
    EXPECT_FALSE(short_lived.get("capped", false).has_value());

    dns_cache_config unlimited;
    unlimited.max_ttl = seconds{0};
    unlimited.prefetch_threshold = seconds{0};
    dns_cache unlimited_cache(unlimited);
    unlimited_cache.put("uncapped", make_result("192.0.2.6"), seconds{300});
    EXPECT_TRUE(unlimited_cache.get("uncapped", false).has_value());
}

TEST(DNSCache, NegativeTtlRejected) {
    dns_cache cache;
    EXPECT_THROW(cache.put("bad", make_result("192.0.2.7"), seconds{-1}), value_exception);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(DNSCache, CapacityEvictsLeastRecentlyUsed) {
    dns_cache_config config;
    config.capacity = 2_B;
    config.prefetch_threshold = seconds{0};
    dns_cache cache(config);

    cache.put("a", make_result("192.0.2.10"), seconds{60});
    cache.put("b", make_result("192.0.2.11"), seconds{60});
    ASSERT_TRUE(cache.get("a", false).has_value());

    cache.put("c", make_result("192.0.2.12"), seconds{60});
    EXPECT_EQ(cache.size(), 2u);
    EXPECT_TRUE(cache.get("a", false).has_value());
    EXPECT_FALSE(cache.get("b", false).has_value());
    EXPECT_TRUE(cache.get("c", false).has_value());
    EXPECT_EQ(cache.stats().evictions, 1u);
}

TEST(DNSCache, PrefetchMarking) {
    dns_cache_config config;
    config.prefetch_threshold = seconds{2};
    dns_cache cache(config);

    cache.put("fresh", make_result("192.0.2.20"), seconds{5});
    cache.put("soon", make_result("192.0.2.21"), seconds{1});

    EXPECT_TRUE(cache.get("fresh", false).has_value());
    EXPECT_TRUE(cache.get("soon", false).has_value());

    const auto stats = cache.stats();
    EXPECT_EQ(stats.hits, 2u);
    EXPECT_EQ(stats.prefetch_requests, 1u);

    const auto pending = cache.keys_needing_prefetch();
    ASSERT_EQ(pending.size(), 1u);
    EXPECT_EQ(pending.front(), "soon");

    EXPECT_TRUE(cache.needs_prefetch("soon"));
    EXPECT_FALSE(cache.needs_prefetch("fresh"));
    EXPECT_FALSE(cache.needs_prefetch("missing"));
}

TEST(DNSCache, NeedsPrefetchDisabledByZeroThreshold) {
    dns_cache cache;
    cache.put("soon", make_result("192.0.2.23"), seconds{1});
    EXPECT_FALSE(cache.needs_prefetch("soon"));
    EXPECT_TRUE(cache.keys_needing_prefetch().empty());
}

TEST(DNSCache, StaleHitRequestsPrefetch) {
    dns_cache_config config;
    config.serve_stale = seconds{2};
    config.prefetch_threshold = seconds{0};
    dns_cache cache(config);

    cache.put("expired", make_result("192.0.2.22"), seconds{0});
    bool stale = false;
    ASSERT_TRUE(cache.get("expired", true, &stale).has_value());
    EXPECT_TRUE(stale);
    EXPECT_EQ(cache.stats().prefetch_requests, 1u);

    EXPECT_TRUE(cache.needs_prefetch("expired"));

    const auto pending = cache.keys_needing_prefetch();
    ASSERT_EQ(pending.size(), 1u);
    EXPECT_EQ(pending.front(), "expired");
}

TEST(DNSCache, InvalidateAndClear) {
    dns_cache cache;
    cache.put("a", make_result("192.0.2.30"), seconds{60});
    cache.put("b", make_result("192.0.2.31"), seconds{60});

    EXPECT_TRUE(cache.invalidate("a"));
    EXPECT_FALSE(cache.invalidate("a"));
    EXPECT_EQ(cache.stats().invalidations, 1u);
    EXPECT_EQ(cache.size(), 1u);

    cache.clear();
    EXPECT_EQ(cache.size(), 0u);
    EXPECT_EQ(cache.stats().inserts, 2u);

    cache.put("c", make_result("192.0.2.32"), seconds{60});
    EXPECT_EQ(cache.size(), 1u);
}

TEST(DNSCache, EcsScopeIsolation) {
    const string base = "example.com|A|IN";
    const string scoped_a = dns_cache::make_key(base.view(), "192.0.2.0/24");
    const string scoped_b = dns_cache::make_key(base.view(), "198.51.100.0/24");
    EXPECT_NE(scoped_a, base);
    EXPECT_NE(scoped_a, scoped_b);
    EXPECT_EQ(dns_cache::make_key(base.view(), ""), base);

    dns_cache_config config;
    config.prefetch_threshold = seconds{0};
    dns_cache cache(config);
    cache.put(scoped_a, make_result("192.0.2.40"), seconds{60}, "192.0.2.0/24");

    ASSERT_TRUE(cache.get(scoped_a, false).has_value());
    EXPECT_FALSE(cache.get(base, false).has_value());
    EXPECT_FALSE(cache.get(scoped_b, false).has_value());

    const auto scope = cache.ecs_scope(scoped_a);
    ASSERT_TRUE(scope.has_value());
    EXPECT_EQ(*scope, "192.0.2.0/24");
    EXPECT_FALSE(cache.ecs_scope(base).has_value());
}

TEST(DNSCache, DisabledCacheBypassesStorage) {
    dns_cache_config config;
    config.enabled = false;
    dns_cache cache(config);

    cache.put("a", make_result("192.0.2.50"), seconds{60});
    EXPECT_EQ(cache.size(), 0u);
    EXPECT_FALSE(cache.get("a", false).has_value());
    EXPECT_EQ(cache.stats().inserts, 0u);
    EXPECT_EQ(cache.stats().misses, 1u);

    cache.set_enabled(true);
    cache.put("a", make_result("192.0.2.50"), seconds{60});
    EXPECT_TRUE(cache.get("a", false).has_value());
}

TEST(DNSCache, ConcurrentAccessIsConsistent) {
    dns_cache_config config;
    config.capacity = 64_B;
    config.prefetch_threshold = seconds{0};
    dns_cache cache(config);

    constexpr int thread_count = 4;
    constexpr int iterations = 500;
    atomic<int> failures{0};
    vector<thread> workers;
    workers.reserve(thread_count);
    for (int t = 0; t < thread_count; ++t) {
        workers.emplace_back([&cache, &failures, t, iterations]() {
            const string prefix = to_string(static_cast<int64_t>(t)) + "_";
            for (int i = 0; i < iterations; ++i) {
                const string key = prefix + to_string(static_cast<int64_t>(i % 8));
                cache.put(key, make_result("192.0.2.60"), seconds{60});
                bool stale = false;
                const auto hit = cache.get(key, true, &stale);
                if (!hit.has_value() || stale) {
                    failures.store(failures.load() + 1);
                }
                if (i % 97 == 0) {
                    cache.invalidate(key);
                }
            }
        });
    }
    for (auto& worker: workers) {
        worker.join();
    }

    EXPECT_EQ(failures.load(), 0);
    EXPECT_LE(cache.size(), config.capacity.bytes());
    const auto stats = cache.stats();
    EXPECT_EQ(stats.hits + stats.misses + stats.stale_hits, static_cast<uint64_t>(thread_count * iterations));
}

TEST(DNSCache, InvalidConfigurationIsRejected) {
    dns_cache_config capacity;
    capacity.capacity = 0_B;
    EXPECT_THROW(dns_cache cache(capacity), value_exception);
    dns_cache_config max_ttl;
    max_ttl.max_ttl = seconds{-1};
    EXPECT_THROW(dns_cache cache(max_ttl), value_exception);
    dns_cache_config stale;
    stale.serve_stale = seconds{-1};
    EXPECT_THROW(dns_cache cache(stale), value_exception);
    dns_cache_config prefetch;
    prefetch.prefetch_threshold = seconds{-1};
    EXPECT_THROW(dns_cache cache(prefetch), value_exception);
}

TEST(DNSCache, DisabledCacheSkipsPrefetchQueries) {
    dns_cache_config config;
    config.enabled = false;
    config.serve_stale = seconds{5};
    config.prefetch_threshold = seconds{5};
    dns_cache cache(config);
    cache.put("a", make_result("192.0.2.70"), seconds{1});
    EXPECT_TRUE(cache.keys_needing_prefetch().empty());
    EXPECT_FALSE(cache.needs_prefetch("a"));
    EXPECT_EQ(cache.ecs_scope("a"), none);
}
