#include <NeForce/network/http/http_cache.hpp>
#ifdef NEFORCE_SUPPORT_ZLIB
#    include <NeForce/network/http/http_compress.hpp>
#endif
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
            ++connect_attempts;
            if (connect_fails) {
                return false;
            }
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
        int connect_attempts = 0;
        bool connect_fails = false;

    private:
        redis_endpoint endpoint_;
        bool connected_ = false;
    };

    void append_cache_u32(string& output, const uint32_t value) {
        output.push_back(static_cast<char>((value >> 24) & 0xFFU));
        output.push_back(static_cast<char>((value >> 16) & 0xFFU));
        output.push_back(static_cast<char>((value >> 8) & 0xFFU));
        output.push_back(static_cast<char>(value & 0xFFU));
    }

    void append_cache_u64(string& output, const uint64_t value) {
        append_cache_u32(output, static_cast<uint32_t>(value >> 32));
        append_cache_u32(output, static_cast<uint32_t>(value & 0xFFFFFFFFU));
    }

    void append_cache_string(string& output, const string_view value) {
        append_cache_u32(output, static_cast<uint32_t>(value.size()));
        output += string(value.data(), value.size());
    }

    string build_cache_payload(const string& cached_at) {
        string payload("NFC1");
        append_cache_u32(payload, 200);
        append_cache_string(payload, "OK");
        append_cache_u32(payload, 0);
        append_cache_string(payload, "");
        append_cache_string(payload, "");
        append_cache_string(payload, cached_at.view());
        return payload;
    }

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
    origin.set_header("Expires", http_format_date(datetime::now() + int64_t{86400}));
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
    origin.set_header("Last-Modified", http_format_date(datetime::now() - int64_t{86400}));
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

TEST(CacheStandards, SMaxAgeIsIgnoredByLocalOnlyCache) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/shared-zero");
    http_response response;
    response.status = http_status::ok;
    response.body = "shared";
    response.set_header("Cache-Control", "max-age=60, s-maxage=0");
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 1u);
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

TEST(CacheStandards, SMaxAgeDoesNotMakeLocalOnlyCacheStoreZeroMaxAge) {
    response_cache cache;
    cache_filter filter(&cache);

    auto request = make_request(http_method::GET(), "/shared");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "shared";
    origin.set_header("Cache-Control", "max-age=0, s-maxage=120");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);
    EXPECT_EQ(cache.size(), 0u);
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

TEST(CacheStandards, CacheControlQuotedBareAndMalformedDirectives) {
    response_cache cache;
    cache_filter filter(&cache);
    {
        auto request = make_request(http_method::GET(), "/bare");
        http_response response;
        response.status = http_status::ok;
        response.body = "bare";
        response.set_header("Cache-Control", "max-age");
        EXPECT_TRUE(filter.pre_filter(request, response));
        filter.post_filter(request, response);
        EXPECT_EQ(cache.size(), 0u);
    }
    {
        auto request = make_request(http_method::GET(), "/quoted");
        http_response response;
        response.status = http_status::ok;
        response.body = "quoted";
        response.set_header("Cache-Control", "max-age=\"120\"");
        EXPECT_TRUE(filter.pre_filter(request, response));
        filter.post_filter(request, response);
        const auto cached = cache.get("GET:/quoted");
        ASSERT_TRUE(cached.has_value());
        EXPECT_EQ(cached->max_age, seconds{120});
    }
    {
        cache.default_max_age = seconds{45};
        auto request = make_request(http_method::GET(), "/malformed-age");
        http_response response;
        response.status = http_status::ok;
        response.body = "malformed";
        response.set_header("Cache-Control", "max-age=abc, public");
        EXPECT_TRUE(filter.pre_filter(request, response));
        filter.post_filter(request, response);
        const auto cached = cache.get("GET:/malformed-age");
        ASSERT_TRUE(cached.has_value());
        EXPECT_EQ(cached->max_age, seconds{45});
    }
}

TEST(CacheStandards, RequestCacheControlMaxAgeRevalidation) {
    response_cache cache;
    cache_filter filter(&cache);
    auto store_request = make_request(http_method::GET(), "/reval");
    store_cached(filter, store_request, "body");

    auto fresh = make_request(http_method::GET(), "/reval");
    http_response fresh_response;
    EXPECT_FALSE(filter.pre_filter(fresh, fresh_response));
    EXPECT_EQ(fresh_response.header("X-Cache"), "HIT");

    auto max_age = make_request(http_method::GET(), "/reval");
    max_age.set_header("Cache-Control", "max-age=30");
    http_response max_age_response;
    EXPECT_FALSE(filter.pre_filter(max_age, max_age_response));
    EXPECT_EQ(max_age_response.header("X-Cache"), "HIT");

    auto zero = make_request(http_method::GET(), "/reval");
    zero.set_header("Cache-Control", "max-age=0");
    http_response zero_response;
    EXPECT_TRUE(filter.pre_filter(zero, zero_response));
    EXPECT_EQ(zero_response.header("X-Cache"), "MISS");

    auto malformed = make_request(http_method::GET(), "/reval");
    malformed.set_header("Cache-Control", "max-age=abc");
    http_response malformed_response;
    EXPECT_FALSE(filter.pre_filter(malformed, malformed_response));
    EXPECT_EQ(malformed_response.header("X-Cache"), "HIT");
}

TEST(CacheStandards, ExpiresHeaderFallbackAndInvalidExpires) {
    response_cache cache;
    cache_filter filter(&cache);
    {
        auto request = make_request(http_method::GET(), "/expires-future");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "future";
        origin.set_header("Expires", http_format_date(datetime::now() + int64_t{86400}));
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);
        const auto cached = cache.get("GET:/expires-future");
        ASSERT_TRUE(cached.has_value());
        EXPECT_GT(cached->max_age.count(), 3000);
    }
    {
        auto request = make_request(http_method::GET(), "/expires-past");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "past";
        origin.set_header("Expires", http_format_date(datetime::now() - int64_t{86400}));
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);
        EXPECT_FALSE(cache.get("GET:/expires-past").has_value());
    }
    {
        cache.default_max_age = seconds{33};
        auto request = make_request(http_method::GET(), "/expires-invalid");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "invalid";
        origin.set_header("Expires", "not-a-date");
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);
        const auto cached = cache.get("GET:/expires-invalid");
        ASSERT_TRUE(cached.has_value());
        EXPECT_EQ(cached->max_age, seconds{33});
    }
}

TEST(CacheStandards, MultiHeaderVaryAndConditionalVariants) {
    response_cache cache;
    cache_filter filter(&cache);
    auto origin_request = make_request(http_method::GET(), "/multi-vary");
    origin_request.set_header("Accept-Language", "en");
    origin_request.set_header("Accept-Encoding", "gzip");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "multi";
    origin.set_header("Cache-Control", "max-age=60");
    origin.set_header("Vary", "Accept-Language, Accept-Encoding");
    origin.set_header("Expires", http_format_date(datetime::now() + int64_t{86400}));
    EXPECT_TRUE(filter.pre_filter(origin_request, origin));
    filter.post_filter(origin_request, origin);
    EXPECT_EQ(cache.size(), 1u);

    auto same = make_request(http_method::GET(), "/multi-vary");
    same.set_header("Accept-Language", "en");
    same.set_header("Accept-Encoding", "gzip");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(same, hit));
    EXPECT_EQ(hit.body, "multi");
    EXPECT_EQ(hit.header("X-Cache"), "HIT");

    auto different = make_request(http_method::GET(), "/multi-vary");
    different.set_header("Accept-Language", "en");
    different.set_header("Accept-Encoding", "br");
    http_response miss;
    EXPECT_TRUE(filter.pre_filter(different, miss));
    EXPECT_EQ(miss.header("X-Cache"), "MISS");

    auto weak_conditional = make_request(http_method::GET(), "/multi-vary");
    weak_conditional.set_header("Accept-Language", "en");
    weak_conditional.set_header("Accept-Encoding", "gzip");
    weak_conditional.set_header("If-None-Match", "W/\"other\", W/" + response_cache::generate_etag("multi"));
    http_response not_modified;
    EXPECT_FALSE(filter.pre_filter(weak_conditional, not_modified));
    EXPECT_EQ(static_cast<uint16_t>(not_modified.status), 304u);
    EXPECT_EQ(not_modified.header("Vary"), "Accept-Language, Accept-Encoding");
    EXPECT_FALSE(not_modified.header("Expires").empty());
    EXPECT_EQ(not_modified.header("X-Cache"), "HIT");

    auto star_conditional = make_request(http_method::GET(), "/multi-vary");
    star_conditional.set_header("Accept-Language", "en");
    star_conditional.set_header("Accept-Encoding", "gzip");
    star_conditional.set_header("If-None-Match", "*");
    http_response star_not_modified;
    EXPECT_FALSE(filter.pre_filter(star_conditional, star_not_modified));
    EXPECT_EQ(static_cast<uint16_t>(star_not_modified.status), 304u);
}

TEST_F(ResponseCacheTest, EvictsWhenEntryLimitIsZero) {
    response_cache cache;
    cache.max_entries = 0;
    http_response response;
    response.body = "x";
    cache.put("k1", response, 60_s);
    EXPECT_EQ(cache.size(), 1u);
    cache.put("k2", response, 60_s);
    EXPECT_EQ(cache.size(), 1u);
    const auto stats = cache.stats();
    EXPECT_EQ(stats.evictions, 1u);
    EXPECT_EQ(stats.entries, 1u);
    EXPECT_FALSE(cache.get("k1").has_value());
    EXPECT_TRUE(cache.get("k2").has_value());
}

TEST(RedisCacheFilterTest, SharedOnlyFilterMissesAndWrites) {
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
    cache_filter filter;
    filter.set_shared_cache(&shared);

    auto request = make_request(http_method::GET(), "/shared-only");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "shared-only-body";
    origin.set_header("Cache-Control", "max-age=60");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    EXPECT_EQ(origin.header("X-Cache"), "MISS");
    filter.post_filter(request, origin);
    EXPECT_EQ(shared.stats().writes, 1u);

    auto repeated = make_request(http_method::GET(), "/shared-only");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(repeated, hit));
    EXPECT_EQ(hit.header("X-Cache"), "HIT-SHARED");
    EXPECT_EQ(hit.body, "shared-only-body");
    EXPECT_EQ(filter.shared_stats().hits, 1u);
}

TEST(CacheFilterExtra, FilterMetadataAndDoFilter) {
    cache_filter filter;
    http_request request;
    http_response response;
    filter.do_filter(request, response);
    EXPECT_EQ(filter.name(), "cache_filter");
}

TEST(RedisCacheTest, DeserializeRejectsTruncatedMalformedAndInvalidTimePayloads) {
    EXPECT_FALSE(redis_cache_store::deserialize_response("NFC1").has_value());

    string status_only("NFC1");
    append_cache_u32(status_only, 200);
    EXPECT_FALSE(redis_cache_store::deserialize_response(status_only.view()).has_value());

    string oversized_message("NFC1");
    append_cache_u32(oversized_message, 200);
    append_cache_u32(oversized_message, 0xFFFFFFFFU);
    EXPECT_FALSE(redis_cache_store::deserialize_response(oversized_message.view()).has_value());

    string too_many_headers("NFC1");
    append_cache_u32(too_many_headers, 200);
    append_cache_string(too_many_headers, "OK");
    append_cache_u32(too_many_headers, 10001);
    EXPECT_FALSE(redis_cache_store::deserialize_response(too_many_headers.view()).has_value());

    string truncated_header("NFC1");
    append_cache_u32(truncated_header, 200);
    append_cache_string(truncated_header, "OK");
    append_cache_u32(truncated_header, 1);
    append_cache_string(truncated_header, "X-Test");
    EXPECT_FALSE(redis_cache_store::deserialize_response(truncated_header.view()).has_value());

    const string timestamp = datetime::now().to_RFC3339();
    const string base = build_cache_payload(timestamp);
    EXPECT_FALSE(redis_cache_store::deserialize_response(base.view()).has_value());

    string partial_age = base;
    append_cache_u32(partial_age, 60);
    EXPECT_FALSE(redis_cache_store::deserialize_response(partial_age.view()).has_value());

    string without_flag = base;
    append_cache_u64(without_flag, 60);
    append_cache_string(without_flag, "");
    EXPECT_FALSE(redis_cache_store::deserialize_response(without_flag.view()).has_value());

    string invalid_time = build_cache_payload("not-a-date");
    append_cache_u64(invalid_time, 60);
    append_cache_string(invalid_time, "");
    invalid_time.push_back('1');
    EXPECT_FALSE(redis_cache_store::deserialize_response(invalid_time.view()).has_value());

    string valid = base;
    append_cache_u64(valid, 60);
    append_cache_string(valid, "");
    valid.push_back('0');
    const auto restored = redis_cache_store::deserialize_response(valid.view());
    ASSERT_TRUE(restored.has_value());
    EXPECT_EQ(restored->max_age, seconds{60});
    EXPECT_FALSE(restored->must_revalidate);

    EXPECT_FALSE(redis_cache_store::deserialize_response("NFC1\x00\x00").has_value());
}

TEST(RedisCacheTest, GetMissingTransportConnectFailureAndNonRedirectError) {
    redis_cache_store unbound(shared_ptr<redis_transport>{});
    EXPECT_FALSE(unbound.get("GET:/unbound").has_value());
    EXPECT_EQ(unbound.stats().errors, 1u);

    unbound.set_transport_factory([](const redis_endpoint&) { return shared_ptr<redis_transport>{}; });
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    const string payload = redis_cache_store::serialize_response(sample_cached_response());
    transport->handler = [payload](const vector<string>& args) -> redis_reply {
        return !args.empty() && args[0] == "GET" ? redis_reply::make_string(payload) : redis_reply::make_status("OK");
    };
    unbound.set_transport(transport);
    const auto hit = unbound.get("GET:/bound");
    ASSERT_TRUE(hit.has_value());
    EXPECT_EQ(unbound.stats().hits, 1u);

    auto refusing = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    refusing->connect_fails = true;
    redis_cache_store offline_store(refusing);
    EXPECT_FALSE(offline_store.get("GET:/offline").has_value());
    EXPECT_EQ(offline_store.stats().errors, 1u);
    EXPECT_EQ(refusing->connect_attempts, 1);

    auto erroring = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    erroring->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_error("ERR broken"); };
    redis_cache_store error_store(erroring);
    EXPECT_FALSE(error_store.get("GET:/broken").has_value());
    EXPECT_EQ(error_store.stats().errors, 1u);
    EXPECT_EQ(error_store.stats().redirects, 0u);

    redis_cache_options no_retry;
    no_retry.redirect_retries = 0;
    auto redirecting = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    redirecting->handler = [](const vector<string>&) -> redis_reply {
        return redis_reply::make_error("MOVED 1234 127.0.0.1:7001");
    };
    redis_cache_store no_retry_store(redirecting, no_retry);
    EXPECT_FALSE(no_retry_store.get("GET:/no-retry").has_value());
    EXPECT_EQ(no_retry_store.stats().errors, 1u);
    EXPECT_EQ(no_retry_store.stats().redirects, 0u);

    auto malformed = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    malformed->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_string("garbage"); };
    redis_cache_store malformed_store(malformed);
    EXPECT_FALSE(malformed_store.get("GET:/malformed").has_value());
    EXPECT_EQ(malformed_store.stats().errors, 1u);
}

TEST(RedisCacheTest, GetExpiredEntryReturnsMissAndDeletesKey) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    auto expired = sample_cached_response();
    expired.cached_at = datetime::now() - 3600;
    expired.max_age = seconds{10};
    const string payload = redis_cache_store::serialize_response(expired);
    transport->handler = [payload](const vector<string>& args) -> redis_reply {
        if (!args.empty() && args[0] == "GET") {
            return redis_reply::make_string(payload);
        }
        if (!args.empty() && args[0] == "DEL") {
            return redis_reply::make_integer(1);
        }
        return {};
    };
    redis_cache_store store(transport);
    EXPECT_FALSE(store.get("GET:/stale").has_value());
    EXPECT_EQ(store.stats().misses, 1u);
    EXPECT_EQ(store.stats().errors, 0u);
    ASSERT_EQ(transport->commands.size(), 2u);
    EXPECT_EQ(transport->commands[0][0], "GET");
    EXPECT_EQ(transport->commands[1][0], "DEL");
    EXPECT_EQ(transport->commands[1][1], "httpcache:GET:/stale");
}

TEST(RedisCacheTest, RedirectTargetsMissingOrUnreachableAreReportedAsErrors) {
    const redis_endpoint target_endpoint("127.0.0.1", ports{7001});
    {
        auto seed = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports{7000}));
        seed->handler = [](const vector<string>&) -> redis_reply {
            return redis_reply::make_error("MOVED 1234 127.0.0.1:7001");
        };
        redis_transport_factory missing = [](const redis_endpoint&) -> shared_ptr<redis_transport> { return {}; };
        redis_cache_store store(seed, {}, missing);
        EXPECT_FALSE(store.get("GET:/missing-target").has_value());
        EXPECT_EQ(store.stats().redirects, 1u);
        EXPECT_EQ(store.stats().errors, 1u);
    }
    {
        auto seed = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports{7000}));
        seed->handler = [](const vector<string>&) -> redis_reply {
            return redis_reply::make_error("ASK 1234 127.0.0.1:7001");
        };
        auto target = make_shared<fake_cache_transport>(target_endpoint);
        target->connect_fails = true;
        redis_transport_factory factory = [target](const redis_endpoint&) -> shared_ptr<redis_transport> {
            return target;
        };
        redis_cache_store store(seed, {}, factory);
        EXPECT_FALSE(store.get("GET:/unreachable-target").has_value());
        EXPECT_EQ(store.stats().redirects, 1u);
        EXPECT_EQ(store.stats().errors, 1u);
        EXPECT_EQ(target->connect_attempts, 1);
    }
}

TEST(RedisCacheTest, PutTtlFallbackAndFailurePaths) {
    {
        redis_cache_options options;
        options.default_ttl = seconds{0};
        auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
        transport->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_status("OK"); };
        redis_cache_store store(transport, options);
        EXPECT_FALSE(store.put("GET:/no-ttl", sample_cached_response(), -1_s));
        EXPECT_TRUE(transport->commands.empty());
        EXPECT_EQ(store.stats().writes, 0u);
    }
    {
        redis_cache_options options;
        options.default_ttl = seconds{30};
        auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
        transport->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_status("OK"); };
        redis_cache_store store(transport, options);
        ASSERT_TRUE(store.put("GET:/default-ttl", sample_cached_response(), seconds{0}));
        ASSERT_EQ(transport->commands.size(), 1u);
        EXPECT_EQ(transport->commands[0][2], "30");
        EXPECT_EQ(store.stats().writes, 1u);
    }
    {
        auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
        transport->handler = [](const vector<string>&) -> redis_reply {
            return redis_reply::make_error("ERR no write");
        };
        redis_cache_store store(transport);
        EXPECT_FALSE(store.put("GET:/error", sample_cached_response(), seconds{10}));
        EXPECT_EQ(store.stats().errors, 1u);

        transport->failures_remaining = 1;
        EXPECT_FALSE(store.put("GET:/error", sample_cached_response(), seconds{10}));
        EXPECT_EQ(store.stats().errors, 2u);
        EXPECT_EQ(store.stats().writes, 0u);
    }
}

TEST(RedisCacheTest, RemoveReportsSuccessErrorAndTransportFailure) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_integer(1); };
    redis_cache_store store(transport);
    EXPECT_TRUE(store.remove("GET:/removed"));
    EXPECT_EQ(store.stats().errors, 0u);

    transport->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_error("ERR delete"); };
    EXPECT_FALSE(store.remove("GET:/delete-error"));
    EXPECT_EQ(store.stats().errors, 0u);

    transport->handler = {};
    transport->failures_remaining = 1;
    EXPECT_FALSE(store.remove("GET:/delete-failure"));
    EXPECT_EQ(store.stats().errors, 1u);
    ASSERT_EQ(transport->commands.size(), 3u);
    EXPECT_EQ(transport->commands[0][0], "DEL");
}

TEST(RedisCacheTest, EndpointConstructorAndDefaultTtl) {
    redis_cache_options options;
    options.default_ttl = seconds{15};
    redis_cache_store store(redis_endpoint("127.0.0.1", ports::redis), options);
    EXPECT_EQ(store.default_ttl(), seconds{15});

    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    transport->handler = [](const vector<string>&) -> redis_reply { return redis_reply::make_status("OK"); };
    store.set_transport(transport);
    EXPECT_TRUE(store.put("GET:/endpoint", sample_cached_response(), seconds{5}));
    EXPECT_EQ(store.stats().writes, 1u);
}

TEST(CacheStandards, NonMatchingIfNoneMatchServesFreshEntry) {
    response_cache cache;
    cache_filter filter(&cache);
    auto request = make_request(http_method::GET(), "/fresh");
    store_cached(filter, request, "fresh-body");

    auto mismatch = make_request(http_method::GET(), "/fresh");
    mismatch.set_header("If-None-Match", "\"other-etag\", \"another-etag\"");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(mismatch, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(response.body, "fresh-body");
    EXPECT_EQ(response.header("X-Cache"), "HIT");
}

TEST(CacheStandards, NotModifiedFallsBackToStoredMaxAgeWithoutCacheControl) {
    response_cache cache;
    cache_filter filter(&cache);
    auto request = make_request(http_method::GET(), "/no-cache-control");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "fallback-age";
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);

    auto conditional = make_request(http_method::GET(), "/no-cache-control");
    conditional.set_header("If-None-Match", response_cache::generate_etag("fallback-age"));
    http_response response;
    EXPECT_FALSE(filter.pre_filter(conditional, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 304u);
    EXPECT_EQ(response.header("Cache-Control"), "max-age=60");
    EXPECT_TRUE(response.body.empty());
}

TEST(CacheStandards, IfModifiedSinceInvalidMissingAndEarlierValidators) {
    response_cache cache;
    cache_filter filter(&cache);
    {
        auto request = make_request(http_method::GET(), "/ims-invalid");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "invalid-date";
        origin.set_header("Cache-Control", "max-age=60");
        origin.set_header("Last-Modified", http_format_date(datetime::now() - int64_t{86400}));
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);

        auto conditional = make_request(http_method::GET(), "/ims-invalid");
        conditional.set_header("If-Modified-Since", "not-a-date");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(conditional, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
        EXPECT_EQ(response.body, "invalid-date");
    }
    {
        auto request = make_request(http_method::GET(), "/ims-missing");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "missing-date";
        origin.set_header("Cache-Control", "max-age=60");
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);

        auto conditional = make_request(http_method::GET(), "/ims-missing");
        conditional.set_header("If-Modified-Since", http_format_date(datetime::now() + int64_t{60}));
        http_response response;
        EXPECT_FALSE(filter.pre_filter(conditional, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 304u);
    }
    {
        auto request = make_request(http_method::GET(), "/ims-broken");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "broken-date";
        origin.set_header("Cache-Control", "max-age=60");
        origin.set_header("Last-Modified", "not-a-date");
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);

        auto conditional = make_request(http_method::GET(), "/ims-broken");
        conditional.set_header("If-Modified-Since", http_format_date(datetime::now() + int64_t{60}));
        http_response response;
        EXPECT_FALSE(filter.pre_filter(conditional, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 304u);
    }
    {
        auto request = make_request(http_method::GET(), "/ims-older");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "newer-content";
        origin.set_header("Cache-Control", "max-age=60");
        origin.set_header("Last-Modified", http_format_date(datetime::now() - int64_t{86400}));
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);

        auto conditional = make_request(http_method::GET(), "/ims-older");
        conditional.set_header("If-Modified-Since", http_format_date(datetime::now() - int64_t{172800}));
        http_response response;
        EXPECT_FALSE(filter.pre_filter(conditional, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
        EXPECT_EQ(response.body, "newer-content");
    }
}

TEST_F(ResponseCacheTest, OverwritesExistingEntryAndKeepsVariantSpec) {
    http_response first;
    first.body = "first";
    cache_->put("same-key", first, 60_s);
    http_response second;
    second.body = "second";
    cache_->put("same-key", second, 60_s);
    EXPECT_EQ(cache_->size(), 1u);
    const auto entry = cache_->get("same-key");
    ASSERT_TRUE(entry.has_value());
    EXPECT_EQ(entry->body, "second");

    response_cache cache;
    http_request request;
    request.set_header("Accept-Language", "en");
    http_response english;
    english.body = "en";
    english.set_header("Vary", "Accept-Language");
    cache.put_variant("base", request, english, 60_s);
    http_response updated;
    updated.body = "en-updated";
    updated.set_header("Vary", "Accept-Language");
    cache.put_variant("base", request, updated, 60_s);
    EXPECT_EQ(cache.size(), 1u);
    const auto variant = cache.get_variant("base", request);
    ASSERT_TRUE(variant.has_value());
    EXPECT_EQ(variant->body, "en-updated");
}

TEST(CacheStandards, HeadRequestsUseGetCacheKey) {
    response_cache cache;
    cache_filter filter(&cache);
    auto get_request = make_request(http_method::GET(), "/head-hit");
    store_cached(filter, get_request, "head-hit-body");

    auto head_request = make_request(http_method::HEAD(), "/head-hit");
    http_response head_response;
    EXPECT_FALSE(filter.pre_filter(head_request, head_response));
    EXPECT_EQ(head_response.body, "head-hit-body");
    EXPECT_EQ(head_response.header("X-Cache"), "HIT");

    filter.cache_only_get = false;
    auto head_store = make_request(http_method::HEAD(), "/head-store");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "head-store-body";
    origin.set_header("Cache-Control", "max-age=60");
    EXPECT_TRUE(filter.pre_filter(head_store, origin));
    filter.post_filter(head_store, origin);

    auto get_response_request = make_request(http_method::GET(), "/head-store");
    http_response cached_response;
    EXPECT_TRUE(filter.pre_filter(get_response_request, cached_response));
    EXPECT_TRUE(cached_response.body.empty());
}

TEST(CacheStandards, PrivateResponseIsNotStored) {
    response_cache cache;
    cache_filter filter(&cache);
    auto request = make_request(http_method::GET(), "/private-response");
    http_response response;
    response.status = http_status::ok;
    response.body = "private";
    response.set_header("Cache-Control", "private, max-age=60");
    EXPECT_TRUE(filter.pre_filter(request, response));
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(CacheStandards, MalformedDirectiveSuffixesFallBackToDefaultMaxAge) {
    response_cache cache;
    cache.default_max_age = seconds{33};
    cache_filter filter(&cache);
    {
        auto request = make_request(http_method::GET(), "/directive-suffix");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "suffix";
        origin.set_header("Cache-Control", "max-agex=120");
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);
        const auto cached = cache.get("GET:/directive-suffix");
        ASSERT_TRUE(cached.has_value());
        EXPECT_EQ(cached->max_age, seconds{33});
    }
    {
        auto request = make_request(http_method::GET(), "/directive-empty");
        http_response origin;
        origin.status = http_status::ok;
        origin.body = "empty";
        origin.set_header("Cache-Control", "max-age=");
        EXPECT_TRUE(filter.pre_filter(request, origin));
        filter.post_filter(request, origin);
        const auto cached = cache.get("GET:/directive-empty");
        ASSERT_TRUE(cached.has_value());
        EXPECT_EQ(cached->max_age, seconds{33});
    }
}

TEST(RedisCacheFilterTest, SharedWeakValidatorMatchesStrongConditional) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    response_cache::cached_response cached;
    cached.status = http_status::ok;
    cached.status_message = "OK";
    cached.body = "weak-body";
    cached.etag = "W/\"weak-etag\"";
    cached.cached_at = datetime::now();
    cached.max_age = seconds{60};
    cached.must_revalidate = true;
    const string payload = redis_cache_store::serialize_response(cached);
    transport->handler = [payload](const vector<string>& args) -> redis_reply {
        if (!args.empty() && args[0] == "GET") {
            return redis_reply::make_string(payload);
        }
        return redis_reply::make_status("OK");
    };
    redis_cache_store shared(transport);
    cache_filter filter;
    filter.set_shared_cache(&shared);

    auto request = make_request(http_method::GET(), "/weak-shared");
    request.set_header("If-None-Match", "\"weak-etag\"");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 304u);
    EXPECT_EQ(response.header("X-Cache"), "HIT-SHARED");
}

TEST(RedisCacheFilterTest, SharedOnlyUsesDefaultTtlWhenResponseHasNoMaxAge) {
    auto transport = make_shared<fake_cache_transport>(redis_endpoint("127.0.0.1", ports::redis));
    string stored;
    transport->handler = [&stored](const vector<string>& args) -> redis_reply {
        if (!args.empty() && args[0] == "GET") {
            return stored.empty() ? redis_reply{} : redis_reply::make_string(stored);
        }
        if (args.size() >= 4 && args[0] == "SETEX") {
            stored = args[3];
            return redis_reply::make_status("OK");
        }
        return redis_reply::make_status("OK");
    };
    redis_cache_store shared(transport);
    cache_filter filter;
    filter.set_shared_cache(&shared);

    auto request = make_request(http_method::GET(), "/shared-default-ttl");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "default-ttl-body";
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);
    EXPECT_EQ(shared.stats().writes, 1u);
    ASSERT_EQ(transport->commands.size(), 2u);
    EXPECT_EQ(transport->commands[1][0], "SETEX");
    EXPECT_FALSE(transport->commands[1][2].empty());
}

TEST(CacheSecurity, CacheKeyIncludesSchemeAndHost) {
    response_cache cache;
    cache_filter filter(&cache);
    auto request = make_request(http_method::GET(), "/page");
    request.set_header("Host", "a.example");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "origin-a";
    origin.set_header("Cache-Control", "max-age=60");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);
    EXPECT_EQ(cache.size(), 1u);

    auto same = make_request(http_method::GET(), "/page");
    same.set_header("Host", "a.example");
    http_response hit;
    EXPECT_FALSE(filter.pre_filter(same, hit));
    EXPECT_EQ(hit.body, "origin-a");

    auto other_host = make_request(http_method::GET(), "/page");
    other_host.set_header("Host", "b.example");
    http_response other_host_response;
    EXPECT_TRUE(filter.pre_filter(other_host, other_host_response));

    auto https = make_request(http_method::GET(), "/page");
    https.set_header("Host", "a.example");
    https.secure_transport = true;
    http_response https_response;
    EXPECT_TRUE(filter.pre_filter(https, https_response));
    http_response tls_origin;
    tls_origin.status = http_status::ok;
    tls_origin.body = "origin-tls";
    tls_origin.set_header("Cache-Control", "max-age=60");
    filter.post_filter(https, tls_origin);

    auto proxy_https = make_request(http_method::GET(), "/page");
    proxy_https.set_header("Host", "a.example");
    proxy_https.trust_forwarded_headers = true;
    proxy_https.set_header("X-Forwarded-Proto", "https");
    http_response proxy_response;
    EXPECT_FALSE(filter.pre_filter(proxy_https, proxy_response));
    EXPECT_EQ(proxy_response.body, "origin-tls");
}

TEST(CacheSecurity, CookieRequestsAndCookieResponsesAreNotCachedByDefault) {
    response_cache cache;
    cache_filter filter(&cache);
    auto request = make_request(http_method::GET(), "/private");
    request.set_header("Host", "app.example");
    request.set_header("Cookie", "session=secret");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "private";
    origin.set_header("Cache-Control", "max-age=60");
    EXPECT_TRUE(filter.pre_filter(request, origin));
    filter.post_filter(request, origin);
    EXPECT_EQ(cache.size(), 0u);

    auto cookie_response_request = make_request(http_method::GET(), "/session");
    cookie_response_request.set_header("Host", "app.example");
    http_response response;
    response.status = http_status::ok;
    response.body = "session";
    response.set_header("Cache-Control", "max-age=60");
    http_cookie cookie;
    cookie.name = "session";
    cookie.value = "new-session";
    response.cookies.emplace_back(move(cookie));
    filter.post_filter(cookie_response_request, response);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(CacheSecurity, HeadResponsesAreNeverStoredEvenWhenCacheOnlyGetIsDisabled) {
    response_cache cache;
    cache_filter filter(&cache);
    filter.cache_only_get = false;
    auto request = make_request(http_method::HEAD(), "/resource");
    request.set_header("Host", "app.example");
    http_response response;
    response.status = http_status::ok;
    response.body = "body";
    response.set_header("Cache-Control", "max-age=60");
    filter.post_filter(request, response);
    EXPECT_EQ(cache.size(), 0u);
}

TEST(CacheSecurity, RequestNoStorePreventsLookupAndStorage) {
    response_cache cache;
    cache_filter filter(&cache);
    auto seed = make_request(http_method::GET(), "/data");
    seed.set_header("Host", "app.example");
    http_response origin;
    origin.status = http_status::ok;
    origin.body = "fresh";
    origin.set_header("Cache-Control", "max-age=60");
    filter.post_filter(seed, origin);
    ASSERT_EQ(cache.size(), 1u);

    auto no_store = make_request(http_method::GET(), "/data");
    no_store.set_header("Host", "app.example");
    no_store.set_header("Cache-Control", "no-store");
    http_response lookup;
    EXPECT_TRUE(filter.pre_filter(no_store, lookup));
    http_response replacement;
    replacement.status = http_status::ok;
    replacement.body = "new";
    replacement.set_header("Cache-Control", "max-age=60");
    filter.post_filter(no_store, replacement);
    EXPECT_EQ(cache.size(), 1u);
    auto check = make_request(http_method::GET(), "/data");
    check.set_header("Host", "app.example");
    http_response cached;
    ASSERT_FALSE(filter.pre_filter(check, cached));
    EXPECT_EQ(cached.body, "fresh");
}

#ifdef NEFORCE_SUPPORT_ZLIB
TEST(CacheVaryCombination, CorsAndCompressionVariantsStayIsolated) {
    response_cache cache;
    http_filter_chain chain;
    chain.add_filter(make_unique<cors_filter>("https://a.example, https://b.example"));
    chain.add_filter(make_unique<cache_filter>(&cache));
    auto compressor = make_unique<compress_filter>();
    compressor->min_size = 0_KB;
    chain.add_filter(move(compressor));

    const auto run = [&](const string& origin, const string& encoding, const string& body) {
        auto request = make_request(http_method::GET(), "/asset");
        request.set_header("Host", "cdn.example");
        if (!origin.empty()) {
            request.set_header("Origin", origin);
        }
        if (!encoding.empty()) {
            request.set_header("Accept-Encoding", encoding);
        }
        http_response response;
        const bool cont = chain.execute_pre_filters(request, response);
        if (cont) {
            response.status = http_status::ok;
            response.body = body;
            response.set_header("Content-Type", "text/plain");
            response.set_header("Cache-Control", "max-age=60");
        }
        chain.execute_post_filters(request, response);
        return response;
    };

    const auto gzip_a = run("https://a.example", "gzip", string(512, 'A'));
    EXPECT_EQ(gzip_a.header("Content-Encoding"), "gzip");
    EXPECT_EQ(gzip_a.header("Access-Control-Allow-Origin"), "https://a.example");
    EXPECT_TRUE(http_header_list_contains(gzip_a.header("Vary"), "Origin"));
    EXPECT_TRUE(http_header_list_contains(gzip_a.header("Vary"), "Accept-Encoding"));
    EXPECT_EQ(cache.size(), 1u);

    const auto gzip_b = run("https://b.example", "gzip", string(512, 'B'));
    EXPECT_EQ(gzip_b.header("Content-Encoding"), "gzip");
    EXPECT_EQ(gzip_b.header("Access-Control-Allow-Origin"), "https://b.example");
    EXPECT_EQ(cache.size(), 2u);

    const auto gzip_a_hit = run("https://a.example", "gzip", "ignored");
    EXPECT_EQ(gzip_a_hit.header("Access-Control-Allow-Origin"), "https://a.example");
    EXPECT_EQ(gzip_a_hit.header("Content-Encoding"), "gzip");
    EXPECT_EQ(gzip_a_hit.body, gzip_a.body);
    EXPECT_EQ(cache.size(), 2u);

    const auto identity = run("https://a.example", "identity", string(512, 'I'));
    EXPECT_TRUE(identity.header("Content-Encoding").empty());
    EXPECT_TRUE(http_header_list_contains(identity.header("Vary"), "Accept-Encoding"));
    EXPECT_EQ(cache.size(), 3u);
    const auto identity_hit = run("https://a.example", "identity", "ignored");
    EXPECT_EQ(identity_hit.body, identity.body);
    EXPECT_TRUE(identity_hit.header("Content-Encoding").empty());
}
#endif
