#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/filter/redis_cache.hpp>
#include <helper/http_cache_helpers.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;
using neforce::test::store_cached;

namespace {
    class fake_cache_transport final : public redis_transport {
    public:
        explicit fake_cache_transport(redis_endpoint endpoint) :
        endpoint_(move(endpoint)) {}

        NEFORCE_NODISCARD const redis_endpoint& endpoint() const noexcept override { return endpoint_; }
        bool connect(string& /*error*/) override {
            connected_ = true;
            return true;
        }
        void disconnect() noexcept override { connected_ = false; }
        NEFORCE_NODISCARD bool connected() const noexcept override { return connected_; }
        redis_reply execute(const vector<string>& args) override {
            commands.push_back(args);
            if (failures_remaining > 0) {
                --failures_remaining;
                return redis_reply::make_transport_failure("simulated transport failure");
            }
            return handler ? handler(args) : redis_reply{};
        }

        function<redis_reply(const vector<string>&)> handler;
        vector<vector<string>> commands;
        int failures_remaining = 0;

    private:
        redis_endpoint endpoint_;
        bool connected_ = false;
    };

    response_cache::cached_response sample_cached_response() {
        response_cache::cached_response cached;
        cached.status = http_status::ok;
        cached.status_message = "OK";
        cached.headers["Content-Type"] = "text/plain";
        cached.headers["X-Empty"] = "";
        cached.body = string("a\0b\n&|\"c", 8);
        cached.etag = response_cache::generate_etag(cached.body.view());
        cached.cached_at = datetime::now();
        cached.max_age = seconds{120};
        cached.vary = "accept-language";
        cached.must_revalidate = true;
        return cached;
    }
} // namespace


class ResponseCacheTest : public ::testing::Test {
protected:
    void SetUp() override { cache_ = make_unique<response_cache>(); }
    void TearDown() override { cache_.reset(); }
    unique_ptr<response_cache> cache_;
};

TEST_F(ResponseCacheTest, PutAndGet) {
    http_response resp;
    resp.status = http_status::ok;
    resp.body = "cached content";
    cache_->put("key1", resp, 60_s);

    auto cached = cache_->get("key1");
    ASSERT_TRUE(cached.has_value());
    EXPECT_EQ(cached->body, "cached content");
}

TEST_F(ResponseCacheTest, GetNonexistentReturnsNone) {
    auto cached = cache_->get("nonexistent");
    EXPECT_FALSE(cached.has_value());
}

TEST_F(ResponseCacheTest, RemoveDeletesEntry) {
    http_response resp;
    resp.body = "data";
    cache_->put("key1", resp, 60_s);
    EXPECT_TRUE(cache_->get("key1").has_value());

    cache_->remove("key1");
    EXPECT_FALSE(cache_->get("key1").has_value());
}

TEST_F(ResponseCacheTest, GenerateEtag) {
    string etag = response_cache::generate_etag("test content");
    EXPECT_FALSE(etag.empty());
    EXPECT_TRUE(etag.starts_with("\""));
}

TEST_F(ResponseCacheTest, BuildCacheKey) {
    string key = response_cache::build_key(http_method::GET(), "/api/users");
    EXPECT_TRUE(key.contains("GET"));
    EXPECT_TRUE(key.contains("/api/users"));
}

TEST_F(ResponseCacheTest, CleanupRemovesExpired) {
    http_response resp;
    resp.body = "data";
    cache_->default_max_age = -1_s;
    cache_->put("key1", resp, 0_s);

    cache_->cleanup();
    auto cached = cache_->get("key1");
    EXPECT_FALSE(cached.has_value());
}

TEST_F(ResponseCacheTest, ClearRemovesAll) {
    http_response resp;
    resp.body = "data";
    cache_->put("k1", resp);
    cache_->put("k2", resp);
    EXPECT_EQ(cache_->size(), 2u);

    cache_->clear();
    EXPECT_EQ(cache_->size(), 0u);
}

TEST_F(ResponseCacheTest, LargeBodyNotCached) {
    http_response resp;
    resp.body = string(2 * 1024 * 1024, 'x');
    cache_->max_body_size = 1_MB;
    cache_->put("key", resp);
    EXPECT_FALSE(cache_->get("key").has_value());
}

class CacheFilterTest : public ::testing::Test {
protected:
    void SetUp() override {
        cache_ = make_unique<response_cache>();
        filter_ = make_unique<cache_filter>();
        filter_->set_cache(cache_.get());
    }
    void TearDown() override {
        filter_.reset();
        cache_.reset();
    }
    unique_ptr<response_cache> cache_;
    unique_ptr<cache_filter> filter_;
};

TEST_F(CacheFilterTest, CacheHitReturnsCachedResponse) {
    http_response resp;
    resp.status = http_status::ok;
    resp.body = "cached";

    string key = response_cache::build_key(http_method::GET(), "/data");
    cache_->put(key, resp, 60_s);

    http_request req;
    req.method = http_method::GET();
    req.path = "/data";
    http_response res;

    bool cont = filter_->pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.body, "cached");
    EXPECT_EQ(res.header("X-Cache"), "HIT");
}

TEST_F(CacheFilterTest, CacheMissContinuesProcessing) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/data";
    http_response res;

    bool cont = filter_->pre_filter(req, res);
    EXPECT_TRUE(cont);
    EXPECT_EQ(res.header("X-Cache"), "MISS");
}

TEST_F(CacheFilterTest, PostRequestNotCached) {
    http_request req;
    req.method = http_method::POST();
    req.path = "/data";
    http_response res;

    bool cont = filter_->pre_filter(req, res);
    EXPECT_TRUE(cont);
}

TEST_F(CacheFilterTest, IfNoneMatchReturns304) {
    http_response resp;
    resp.body = "cached";
    string key = response_cache::build_key(http_method::GET(), "/data");
    cache_->put(key, resp, 60_s);

    http_request req;
    req.method = http_method::GET();
    req.path = "/data";
    req.set_header("If-None-Match", response_cache::generate_etag("cached"));
    http_response res;

    bool cont = filter_->pre_filter(req, res);
    EXPECT_FALSE(cont);
    EXPECT_EQ(res.status, http_status::not_modified);
}

TEST_F(CacheFilterTest, PostFilterStoresCachedResponse) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/stored";
    http_response resp;
    resp.status = http_status::ok;
    resp.body = "store me";

    filter_->post_filter(req, resp);

    auto cached = cache_->get(response_cache::build_key(http_method::GET(), "/stored"));
    ASSERT_TRUE(cached.has_value());
    EXPECT_EQ(cached->body, "store me");
}

TEST(CacheStandards, QueryStringParticipatesInKey) {
    response_cache cache;
    cache_filter filter(&cache);

    auto first = make_request(http_method::GET(), "/data", "a=1");
    store_cached(filter, first, "one");

    auto second = make_request(http_method::GET(), "/data", "a=2");
    http_response second_response;
    EXPECT_TRUE(filter.pre_filter(second, second_response));
    EXPECT_EQ(second_response.header("X-Cache"), "MISS");

    auto repeated = make_request(http_method::GET(), "/data", "a=1");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(repeated, hit));
    EXPECT_EQ(hit.body, "one");
}

TEST(CacheStandards, VarySeparatesVariants) {
    response_cache cache;
    cache_filter filter(&cache);

    auto english = make_request(http_method::GET(), "/localized");
    english.set_header("Accept-Language", "en");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "hello";
    origin.set_header("Cache-Control", "max-age=60");
    origin.set_header("Vary", "Accept-Language");
    EXPECT_TRUE(filter.pre_filter(english, origin));
    filter.post_filter(english, origin);

    auto french = make_request(http_method::GET(), "/localized");
    french.set_header("Accept-Language", "fr");
    http_response french_response;
    EXPECT_TRUE(filter.pre_filter(french, french_response));
    EXPECT_EQ(french_response.header("X-Cache"), "MISS");

    auto repeated = make_request(http_method::GET(), "/localized");
    repeated.set_header("Accept-Language", "en");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(repeated, hit));
    EXPECT_EQ(hit.body, "hello");
}

TEST(CacheStandards, AuthorizedResponsesAreNotStored) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/private");
    request.set_header("Authorization", "Bearer secret");
    http_response response;
    response.status = http_status::ok;
    response.body = "secret";
    response.set_header("Cache-Control", "max-age=60");
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 0u);

    auto anonymous = make_request(http_method::GET(), "/private");
    http_response anonymous_response;
    EXPECT_TRUE(filter.pre_filter(anonymous, anonymous_response));
}

TEST(CacheStandards, IfNoneMatchReturns304WithCachingHeaders) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/etag");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "resource";
    origin.set_header("Cache-Control", "max-age=60");
    origin.set_header("Expires", http_format_date(datetime::now() + int64_t{3600}));
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);

    auto conditional = make_request(http_method::GET(), "/etag");
    conditional.set_header("If-None-Match", response_cache::generate_etag("resource"));
    http_response not_modified;
    EXPECT_FALSE(filter.pre_filter(conditional, not_modified));
    EXPECT_EQ(static_cast<uint16_t>(not_modified.status), 304u);
    EXPECT_TRUE(not_modified.body.empty());
    EXPECT_FALSE(not_modified.header("Cache-Control").empty());
    EXPECT_FALSE(not_modified.header("Expires").empty());
}

TEST(CacheStandards, IfModifiedSinceReturns304) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/modified");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "content";
    origin.set_header("Cache-Control", "max-age=60");
    origin.set_header("Last-Modified", http_format_date(datetime::now() - int64_t{3600}));
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);

    auto conditional = make_request(http_method::GET(), "/modified");
    conditional.set_header("If-Modified-Since", http_format_date(datetime::now()));
    http_response not_modified;
    EXPECT_FALSE(filter.pre_filter(conditional, not_modified));
    EXPECT_EQ(static_cast<uint16_t>(not_modified.status), 304u);
}

TEST(CacheStandards, ZeroMaxAgeIsNotStored) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/no-store-age");
    http_response response;
    response.status = http_status::ok;
    response.body = "transient";
    response.set_header("Cache-Control", "max-age=0");
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(CacheStandards, SMaxAgeOverridesMaxAgeEvenWhenZero) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/shared-zero");
    http_response response;
    response.status = http_status::ok;
    response.body = "shared";
    response.set_header("Cache-Control", "max-age=60, s-maxage=0");
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(CacheStandards, MustRevalidateIsRecordedAndNeverServesStale) {
    response_cache cache;
    http_response response;
    response.status = http_status::ok;
    response.body = "revalidate";
    response.set_header("Cache-Control", "max-age=60, must-revalidate");
    cache.put("GET:/revalidate", response, seconds{60});

    auto cached = cache.get("GET:/revalidate");
    ASSERT_TRUE(cached.has_value());
    EXPECT_TRUE(cached->must_revalidate);

    cache.clear();
    cache.default_max_age = seconds{0};
    cache.put("GET:/revalidate", response, seconds{0});
    EXPECT_FALSE(cache.get("GET:/revalidate").has_value());
}

TEST(CacheStandards, SMaxAgeIsHonouredForSharedCache) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/shared");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "shared";
    origin.set_header("Cache-Control", "max-age=0, s-maxage=120");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);

    auto repeated = make_request(http_method::GET(), "/shared");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(repeated, hit));
    EXPECT_EQ(hit.body, "shared");
}

TEST(CacheStats, CountsHitsMissesAndTracksEntriesBytes) {
    response_cache cache;
    http_response response;
    response.body = "payload";

    cache.put("GET:/one", response, 60_s);
    EXPECT_EQ(cache.stats().entries, 1u);
    EXPECT_EQ(cache.stats().bytes, response.body.size());

    EXPECT_TRUE(cache.get("GET:/one").has_value());
    EXPECT_FALSE(cache.get("GET:/missing").has_value());

    const auto snapshot = cache.stats();
    EXPECT_EQ(snapshot.hits, 1u);
    EXPECT_EQ(snapshot.misses, 1u);
    EXPECT_EQ(snapshot.variant_hits, 0u);
    EXPECT_EQ(snapshot.entries, 1u);
    EXPECT_EQ(snapshot.bytes, response.body.size());
}

TEST(CacheStats, CountsVariantHits) {
    response_cache cache;
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "localized";
    origin.set_header("Vary", "Accept-Language");

    http_request request;
    request.method = http_method::GET();
    request.path = "/localized";
    request.set_header("Accept-Language", "en");
    cache.put_variant("GET:/localized", request, origin, 60_s);

    ASSERT_TRUE(cache.get_variant("GET:/localized", request).has_value());
    const auto snapshot = cache.stats();
    EXPECT_EQ(snapshot.hits, 1u);
    EXPECT_EQ(snapshot.variant_hits, 1u);
    EXPECT_EQ(snapshot.misses, 0u);
}

TEST(CacheStats, CountsEvictions) {
    response_cache cache;
    cache.max_entries = 1;
    http_response response;
    response.body = "x";

    cache.put("k1", response, 60_s);
    cache.put("k2", response, 60_s);

    const auto snapshot = cache.stats();
    EXPECT_EQ(snapshot.evictions, 1u);
    EXPECT_EQ(snapshot.entries, 1u);
    EXPECT_EQ(cache.size(), 1u);
}

TEST(CacheStats, CountsStaleEntriesOnLookupAndCleanup) {
    response_cache cache;
    cache.default_max_age = -1_s;
    http_response response;
    response.body = "expired";

    cache.put("GET:/stale", response, 0_s);
    EXPECT_FALSE(cache.get("GET:/stale").has_value());
    auto snapshot = cache.stats();
    EXPECT_EQ(snapshot.stale, 1u);
    EXPECT_EQ(snapshot.misses, 1u);
    EXPECT_EQ(snapshot.entries, 0u);

    cache.put("GET:/stale2", response, 60_s);
    cache.cleanup();
    snapshot = cache.stats();
    EXPECT_EQ(snapshot.entries, 1u);

    cache.default_max_age = -1_s;
    cache.put("GET:/stale3", response, 0_s);
    cache.cleanup();
    EXPECT_EQ(cache.stats().stale, 2u);
    EXPECT_EQ(cache.stats().entries, 1u);
}

TEST(CacheStats, ResetOnlyClearsCounters) {
    response_cache cache;
    http_response response;
    response.body = "data";
    cache.put("GET:/reset", response, 60_s);
    ASSERT_TRUE(cache.get("GET:/reset").has_value());
    ASSERT_FALSE(cache.get("GET:/nope").has_value());

    cache.reset_stats();
    const auto snapshot = cache.stats();
    EXPECT_EQ(snapshot.hits, 0u);
    EXPECT_EQ(snapshot.misses, 0u);
    EXPECT_EQ(snapshot.variant_hits, 0u);
    EXPECT_EQ(snapshot.evictions, 0u);
    EXPECT_EQ(snapshot.stale, 0u);
    EXPECT_EQ(snapshot.entries, 1u);
    EXPECT_EQ(snapshot.bytes, response.body.size());
}

TEST(CacheStats, FilterExposesCacheStatistics) {
    response_cache cache;
    cache_filter filter(&cache);
    cache_filter unbound;

    http_response response;
    response.status = http_status::ok;
    response.body = "filtered";
    response.set_header("Cache-Control", "max-age=60");

    auto request = make_request(http_method::GET(), "/filtered");
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);

    http_response hit;
    auto repeated = make_request(http_method::GET(), "/filtered");
    EXPECT_FALSE(filter.pre_filter(repeated, hit));
    EXPECT_EQ(filter.stats().hits, 1u);
    EXPECT_EQ(filter.stats().entries, 1u);

    const auto empty = unbound.stats();
    EXPECT_EQ(empty.hits, 0u);
    EXPECT_EQ(empty.entries, 0u);
}

TEST(RedisCacheTest, SerializationRoundTripsAllFields) {
    const auto cached = sample_cached_response();
    const string payload = redis_cache_store::serialize_response(cached);
    const auto restored = redis_cache_store::deserialize_response(payload.view());
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(static_cast<uint16_t>(restored->status), 200u);
    EXPECT_EQ(restored->status_message, "OK");
    EXPECT_EQ(restored->body, cached.body);
    EXPECT_EQ(restored->etag, cached.etag);
    EXPECT_EQ(restored->max_age.count(), 120);
    EXPECT_EQ(restored->vary, "accept-language");
    EXPECT_TRUE(restored->must_revalidate);
    ASSERT_EQ(restored->headers.size(), 2u);
    const auto content_type = restored->headers.find("Content-Type");
    ASSERT_TRUE(content_type != restored->headers.end());
    EXPECT_EQ(content_type->second, "text/plain");

    EXPECT_FALSE(redis_cache_store::deserialize_response("garbage").has_value());
    EXPECT_FALSE(redis_cache_store::deserialize_response(payload.view().head(payload.size() - 3)).has_value());
}

TEST(RedisCacheTest, GetHitMissAndErrorStats) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    redis_cache_store store(transport);
    const auto cached = sample_cached_response();
    const string payload = redis_cache_store::serialize_response(cached);
    transport->handler = [payload](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "GET" && args[1] == "httpcache:GET:/hit") {
            return redis_reply::make_string(payload);
        }
        return {};
    };

    const auto hit = store.get("GET:/hit");
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit->body, cached.body);
    EXPECT_EQ(store.stats().hits, 1u);

    EXPECT_FALSE(store.get("GET:/missing").has_value());
    EXPECT_EQ(store.stats().misses, 1u);

    transport->failures_remaining = 1;
    EXPECT_FALSE(store.get("GET:/error").has_value());
    EXPECT_EQ(store.stats().errors, 1u);
}

TEST(RedisCacheTest, TransportExceptionIsCountedAndSwallowed) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->handler = [](const vector<string>&) -> redis_reply {
        NEFORCE_THROW_EXCEPTION(value_exception("transport boom"));
    };
    redis_cache_store store(transport);
    EXPECT_FALSE(store.get("GET:/throw").has_value());
    EXPECT_EQ(store.stats().errors, 1u);
    EXPECT_FALSE(store.put("GET:/throw", sample_cached_response(), seconds{10}));
    EXPECT_EQ(store.stats().errors, 2u);
}

TEST(RedisCacheTest, PutUsesPrefixAndTtl) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_status("OK"); };
    redis_cache_options options;
    options.key_prefix = "cache:";
    redis_cache_store store(transport, options);

    const auto cached = sample_cached_response();
    ASSERT_TRUE(store.put("GET:/put", cached, seconds{45}));
    ASSERT_EQ(transport->commands.size(), 1u);
    const auto& args = transport->commands.back();
    ASSERT_EQ(args.size(), 4u);
    EXPECT_EQ(args[0], "SETEX");
    EXPECT_EQ(args[1], "cache:GET:/put");
    EXPECT_EQ(args[2], "45");
    EXPECT_EQ(store.stats().writes, 1u);
}

TEST(RedisCacheTest, FollowsMovedRedirect) {
    auto registry = make_shared<flat_unordered_map<string, shared_ptr<fake_cache_transport>>>();
    const redis_endpoint seed_endpoint("127.0.0.1", ports{7000});
    const redis_endpoint target_endpoint("127.0.0.1", ports{7001});
    auto seed = make_shared<fake_cache_transport>(seed_endpoint);
    auto target = make_shared<fake_cache_transport>(target_endpoint);
    (*registry)["127.0.0.1:7000"] = seed;
    (*registry)["127.0.0.1:7001"] = target;

    const auto cached = sample_cached_response();
    const string payload = redis_cache_store::serialize_response(cached);
    seed->handler = [](const vector<string>&) -> redis_reply {
        return redis_reply::make_error("MOVED 1234 127.0.0.1:7001");
    };
    target->handler = [payload](const vector<string>& args) -> redis_reply {
        if (!args.empty() && args[0] == "GET") {
            return redis_reply::make_string(payload);
        }
        return redis_reply::make_status("OK");
    };

    redis_transport_factory factory = [registry](const redis_endpoint& endpoint) -> shared_ptr<redis_transport> {
        const string key = endpoint.host + ":" + to_string(endpoint.port.value());
        const auto it = registry->find(key);
        return it == registry->end() ? shared_ptr<redis_transport>{} : it->second;
    };
    redis_cache_options options;
    redis_cache_store store(seed, options, factory);
    ASSERT_TRUE(store.get("GET:/moved").has_value());
    EXPECT_EQ(store.stats().redirects, 1u);
    EXPECT_FALSE(target->commands.empty());
}

TEST(RedisCacheTest, SendsAskingBeforeAskRetry) {
    auto registry = make_shared<flat_unordered_map<string, shared_ptr<fake_cache_transport>>>();
    const redis_endpoint seed_endpoint("127.0.0.1", ports{7000});
    const redis_endpoint target_endpoint("127.0.0.1", ports{7001});
    auto seed = make_shared<fake_cache_transport>(seed_endpoint);
    auto target = make_shared<fake_cache_transport>(target_endpoint);
    (*registry)["127.0.0.1:7000"] = seed;
    (*registry)["127.0.0.1:7001"] = target;

    const string payload = redis_cache_store::serialize_response(sample_cached_response());
    seed->handler = [](const vector<string>&) -> redis_reply {
        return redis_reply::make_error("ASK 1234 127.0.0.1:7001");
    };
    target->handler = [payload](const vector<string>& args) -> redis_reply {
        if (args.size() == 1 && args[0] == "ASKING") {
            return redis_reply::make_status("OK");
        }
        return redis_reply::make_string(payload);
    };

    redis_transport_factory factory = [registry](const redis_endpoint& endpoint) -> shared_ptr<redis_transport> {
        const string key = endpoint.host + ":" + to_string(endpoint.port.value());
        const auto it = registry->find(key);
        return it == registry->end() ? shared_ptr<redis_transport>{} : it->second;
    };
    redis_cache_store store(seed, {}, factory);
    ASSERT_TRUE(store.get("GET:/ask").has_value());
    ASSERT_GE(target->commands.size(), 2u);
    EXPECT_EQ(target->commands[0][0], "ASKING");
    EXPECT_EQ(target->commands[1][0], "GET");
}

TEST(RedisCacheFilterTest, SharedHitAndWriteStats) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    string stored;
    transport->handler = [&stored](const vector<string>& args) -> redis_reply {
        if (args.size() >= 2 && args[0] == "GET") {
            return stored.empty() ? redis_reply{} : redis_reply::make_string(stored);
        }
        if (args.size() >= 4 && args[0] == "SETEX") {
            stored = args[3];
            return redis_reply::make_status("OK");
        }
        return redis_reply::make_status("OK");
    };

    redis_cache_store shared(transport);
    response_cache local;
    cache_filter filter(&local);
    filter.set_shared_cache(&shared);

    auto request = make_request(http_method::GET(), "/shared");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "shared-body";
    origin.set_header("Cache-Control", "max-age=60");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);
    EXPECT_EQ(shared.stats().writes, 1u);

    auto repeated = make_request(http_method::GET(), "/shared");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(repeated, hit));
    EXPECT_EQ(hit.header("X-Cache"), "HIT-SHARED");
    EXPECT_EQ(hit.body, "shared-body");
    EXPECT_EQ(filter.shared_stats().hits, 1u);
    EXPECT_EQ(filter.shared_stats().writes, 1u);
}

TEST(RedisCacheFilterTest, SharedErrorFallsThroughToLocal) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->failures_remaining = 1;
    redis_cache_store shared(transport);
    response_cache local;
    http_response local_origin;
    local_origin.status = http_status::ok;
    local_origin.body = "local-body";
    local.put(response_cache::build_key(http_method::GET(), "/fallback"), local_origin, seconds{60});

    cache_filter filter(&local);
    filter.set_shared_cache(&shared);
    auto request = make_request(http_method::GET(), "/fallback");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(request, hit));
    EXPECT_EQ(hit.header("X-Cache"), "HIT");
    EXPECT_EQ(hit.body, "local-body");
    EXPECT_EQ(filter.shared_stats().errors, 1u);
    EXPECT_EQ(filter.shared_stats().misses, 0u);
}

TEST(RedisCacheFilterTest, VaryResponsesStayLocalOnly) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->handler = [](const vector<string>& args) -> redis_reply {
        if (!args.empty() && args[0] == "GET") {
            return {};
        }
        return redis_reply::make_status("OK");
    };
    redis_cache_store shared(transport);
    response_cache local;
    cache_filter filter(&local);
    filter.set_shared_cache(&shared);

    auto request = make_request(http_method::GET(), "/vary-shared");
    request.set_header("Accept-Language", "en");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "english";
    origin.set_header("Cache-Control", "max-age=60");
    origin.set_header("Vary", "Accept-Language");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);
    EXPECT_EQ(shared.stats().writes, 0u);
    EXPECT_EQ(local.size(), 1u);
}

TEST_F(ResponseCacheTest, DefaultMaxAgeFallbackAndEvictionStats) {
    http_response resp;
    resp.body = "a";
    cache_->default_max_age = seconds{30};
    cache_->max_entries = 2;
    cache_->put("k1", resp, seconds{0});
    auto first = cache_->get("k1");
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->max_age, seconds{30});
    cache_->put("k2", resp, seconds{0});
    cache_->put("k3", resp, seconds{0});
    EXPECT_EQ(cache_->size(), 2U);
    auto stats = cache_->stats();
    EXPECT_EQ(stats.evictions, 1U);
    EXPECT_EQ(stats.entries, 2U);
    EXPECT_EQ(stats.bytes, 2U);
    EXPECT_EQ(stats.hits, 1U);
}

TEST_F(ResponseCacheTest, VaryVariantsWildcardAndSpecChanges) {
    http_response wildcard;
    wildcard.body = "x";
    wildcard.set_header("Vary", "*");
    http_request req;
    cache_->put_variant("base", req, wildcard, 60_s);
    EXPECT_EQ(cache_->size(), 0U);

    http_response english;
    english.body = "en";
    english.set_header("Vary", " Accept-Language , Accept-Language ");
    http_request en_request;
    en_request.set_header("Accept-Language", "en");
    cache_->put_variant("base", en_request, english, seconds{0});
    EXPECT_EQ(cache_->size(), 1U);
    auto hit = cache_->get_variant("base", en_request);
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(hit->body, "en");
    EXPECT_EQ(cache_->stats().variant_hits, 1U);

    http_request fr_request;
    fr_request.set_header("Accept-Language", "fr");
    EXPECT_FALSE(cache_->get_variant("base", fr_request).has_value());

    http_response compressed;
    compressed.body = "gz";
    compressed.set_header("Vary", "Accept-Encoding");
    http_request gz_request;
    gz_request.set_header("Accept-Encoding", "gzip");
    cache_->put_variant("base", gz_request, compressed, 60_s);
    EXPECT_EQ(cache_->size(), 1U);
    EXPECT_FALSE(cache_->get_variant("base", en_request).has_value());

    http_response too_large;
    too_large.body = string(cache_->max_body_size.bytes() + 1, 'x');
    too_large.set_header("Vary", "Accept-Language");
    cache_->put_variant("big", en_request, too_large, 60_s);
    EXPECT_FALSE(cache_->get("big").has_value());

    cache_->remove("base");
    EXPECT_EQ(cache_->size(), 0U);
}

TEST_F(ResponseCacheTest, CleanupAndExpiredLookupAccumulateStaleStats) {
    cache_->default_max_age = seconds{0};
    http_response resp;
    resp.body = "z";
    cache_->put("k", resp, seconds{0});
    cache_->cleanup();
    auto stats = cache_->stats();
    EXPECT_EQ(stats.stale, 1U);
    EXPECT_EQ(stats.entries, 0U);

    cache_->put("k2", resp, seconds{0});
    EXPECT_FALSE(cache_->get("k2").has_value());
    stats = cache_->stats();
    EXPECT_EQ(stats.stale, 2U);
    EXPECT_EQ(stats.misses, 1U);
    cache_->reset_stats();
    stats = cache_->stats();
    EXPECT_EQ(stats.stale, 0U);
    EXPECT_EQ(stats.misses, 0U);
    EXPECT_EQ(stats.entries, 0U);
}

TEST(CacheFilterExtra, DisabledUnboundAndFilterGuards) {
    http_request request;
    request.method = http_method::GET();
    request.path = "/x";
    http_response response;
    cache_filter unbound;
    EXPECT_TRUE(unbound.pre_filter(request, response));
    unbound.post_filter(request, response);
    auto unbound_stats = unbound.stats();
    EXPECT_EQ(unbound_stats.entries, 0U);
    auto shared_stats = unbound.shared_stats();
    EXPECT_EQ(shared_stats.hits, 0U);
    EXPECT_EQ(shared_stats.misses, 0U);
    EXPECT_EQ(shared_stats.errors, 0U);
    EXPECT_EQ(shared_stats.writes, 0U);
    EXPECT_EQ(shared_stats.redirects, 0U);

    response_cache cache;
    cache_filter filter(&cache);
    filter.enabled = false;
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 0U);
    filter.enabled = true;

    http_request post;
    post.method = http_method::POST();
    post.path = "/p";
    post.body = "x";
    http_response ok_response;
    ok_response.status = http_status::ok;
    ok_response.body = "ok";
    ok_response.set_header("Cache-Control", "max-age=60");
    filter.post_filter(post, ok_response);
    EXPECT_EQ(cache.size(), 0U);
    filter.cache_only_get = false;
    filter.post_filter(post, ok_response);
    EXPECT_EQ(cache.size(), 1U);
    http_request post_hit = post;
    http_response post_hit_response;
    EXPECT_FALSE(filter.pre_filter(post_hit, post_hit_response));
    EXPECT_EQ(post_hit_response.body, "ok");

    http_request auth = post;
    auth.path = "/auth";
    auth.set_header("Authorization", "Bearer token");
    filter.post_filter(auth, ok_response);
    EXPECT_EQ(cache.size(), 1U);
    http_response auth_response;
    EXPECT_TRUE(filter.pre_filter(auth, auth_response));

    http_request other = post;
    other.path = "/created";
    http_response created;
    created.status = http_status::created;
    created.body = "x";
    filter.post_filter(other, created);
    EXPECT_EQ(cache.size(), 1U);

    other.path = "/cookie";
    http_response cookie_response;
    cookie_response.status = http_status::ok;
    cookie_response.body = "x";
    cookie_response.set_header("Set-Cookie", "a=b");
    filter.post_filter(other, cookie_response);
    EXPECT_EQ(cache.size(), 1U);

    other.path = "/no-store";
    http_response no_store;
    no_store.status = http_status::ok;
    no_store.body = "x";
    no_store.set_header("Cache-Control", "no-store");
    filter.post_filter(other, no_store);
    EXPECT_EQ(cache.size(), 1U);

    filter.cache_only_get = true;
    http_request head;
    head.method = http_method::HEAD();
    head.path = "/head";
    filter.post_filter(head, ok_response);
    EXPECT_EQ(cache.size(), 1U);

    http_request revalidate;
    revalidate.method = http_method::GET();
    revalidate.path = "/p";
    revalidate.set_header("Cache-Control", "no-cache");
    http_response revalidate_response;
    EXPECT_TRUE(filter.pre_filter(revalidate, revalidate_response));
    EXPECT_EQ(revalidate_response.header("X-Cache"), "MISS");

    http_request auth_get;
    auth_get.method = http_method::GET();
    auth_get.path = "/p";
    auth_get.set_header("Authorization", "Bearer token");
    http_response auth_get_response;
    EXPECT_TRUE(filter.pre_filter(auth_get, auth_get_response));
}
