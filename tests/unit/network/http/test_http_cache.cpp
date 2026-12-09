#include <NeForce/network/http/http_cache.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    http_request make_request(const http_method& method, const string& path, const string& query = {}) {
        http_request request;
        request.method = method;
        request.path = path;
        request.query = query;
        request.remote_address = "127.0.0.1";
        return request;
    }

    void store_cached(cache_filter& filter, http_request& request, const string& body,
                      const string& cache_control = "max-age=60") {
        http_response response;
        response.status = http_status::ok;
        response.status_message = "OK";
        response.body = body;
        response.set_header(http_key::Cache_Control(), cache_control);
        EXPECT_TRUE(filter.pre_filter(request, response));
        filter.post_filter(request, response);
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
