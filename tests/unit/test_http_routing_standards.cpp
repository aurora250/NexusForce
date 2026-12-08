#include <gtest/gtest.h>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/network/http/async_filter.hpp>
#include <NeForce/network/http/filter/csrf_filter.hpp>
#include <NeForce/network/http/filter/health_check.hpp>
#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/http_constants.hpp>
#include <NeForce/network/http/filter/http_filter.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <NeForce/network/http/filter/http_security.hpp>
#include <NeForce/network/http/proxy/load_balancer.hpp>
#include <NeForce/network/http/filter/rate_limiter.hpp>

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

    class recording_filter final : public http_filter {
    public:
        recording_filter(const int id, bool allow, vector<int>* pre_order, vector<int>* post_order) :
        id_(id),
        allow_(allow),
        pre_order_(pre_order),
        post_order_(post_order) {}

        bool pre_filter(http_request&, http_response&) override {
            if (pre_order_ != nullptr) {
                pre_order_->push_back(id_);
            }
            return allow_;
        }
        void post_filter(http_request&, http_response&) override {
            if (post_order_ != nullptr) {
                post_order_->push_back(id_);
            }
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "recording_filter"; }

    private:
        int id_;
        bool allow_;
        vector<int>* pre_order_;
        vector<int>* post_order_;
    };

    class throwing_pre_filter final : public http_filter {
    public:
        bool pre_filter(http_request&, http_response&) override {
            NEFORCE_THROW_EXCEPTION(value_exception("pre-filter boom"));
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "throwing_pre_filter"; }
    };

    class recording_async_filter final : public async_filter {
    public:
        recording_async_filter(const int id, vector<int>* post_order) :
        id_(id),
        post_order_(post_order) {}

        void post_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            post_order_->push_back(id_);
            next(true);
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "recording_async_filter"; }

    private:
        int id_;
        vector<int>* post_order_;
    };

    class duplicate_next_filter final : public async_filter {
    public:
        void pre_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            next(true);
            next(true);
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "duplicate_next_filter"; }
    };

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

TEST(HttpRoutingStandards, StaticBeatsParamBeatsWildcard) {
    http_router router;
    int hit = 0;
    router.get("/users/*", [&](http_request&, http_response&) { hit = 1; });
    router.get("/users/:id", [&](http_request&, http_response&) { hit = 2; });
    router.get("/users/me", [&](http_request&, http_response&) { hit = 3; });

    auto request = make_request(http_method::GET(), "/users/me");
    router.handle_request(request);
    EXPECT_EQ(hit, 3);

    request = make_request(http_method::GET(), "/users/42");
    router.handle_request(request);
    EXPECT_EQ(hit, 2);

    request = make_request(http_method::GET(), "/users/a/b");
    router.handle_request(request);
    EXPECT_EQ(hit, 1);
}

TEST(HttpRoutingStandards, BacktracksFromStaticToParamBranch) {
    http_router router;
    int hit = 0;
    string extracted;
    router.get("/a/b/c", [&](http_request&, http_response&) { hit = 1; });
    router.get("/a/:x/d", [&](http_request& request, http_response&) {
        hit = 2;
        extracted = request.parameter("x");
    });

    auto request = make_request(http_method::GET(), "/a/b/d");
    const auto response = router.handle_request(request);
    EXPECT_EQ(hit, 2);
    EXPECT_EQ(extracted, "b");
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
}

TEST(HttpRoutingStandards, ExtractsMultipleParametersAndWildcard) {
    http_router router;
    string user;
    string post;
    string rest;
    router.get("/users/:user/posts/:post", [&](http_request& request, http_response&) {
        user = request.parameter("user");
        post = request.parameter("post");
    });
    router.get("/files/*", [&](http_request& request, http_response&) { rest = request.parameter("*"); });

    auto request = make_request(http_method::GET(), "/users/42/posts/7");
    router.handle_request(request);
    EXPECT_EQ(user, "42");
    EXPECT_EQ(post, "7");

    request = make_request(http_method::GET(), "/files/a/b/c");
    router.handle_request(request);
    EXPECT_EQ(rest, "a/b/c");
}

TEST(HttpRoutingStandards, RadixMatchesAmongManyRegisteredRoutes) {
    http_router router;
    string matched;
    for (int i = 0; i < 2000; ++i) {
        const string path = "/api/v1/resource" + to_string(i);
        router.get(path, [&matched, path](http_request&, http_response&) { matched = path; });
    }

    const auto start = steady_clock::now();
    auto request = make_request(http_method::GET(), "/api/v1/resource1999");
    router.handle_request(request);
    const auto elapsed = steady_clock::now() - start;

    EXPECT_EQ(matched, "/api/v1/resource1999");
    EXPECT_EQ(router.route_count(), 2000u);
    EXPECT_LT(elapsed, milliseconds(100));
}

TEST(HttpRoutingStandards, HeadFallsBackToGetAndAllowAdvertisesHead) {
    http_router router;
    bool get_called = false;
    router.get("/hello", [&](http_request&, http_response& response) {
        get_called = true;
        response.body = "world";
    });

    auto head_request = make_request(http_method::HEAD(), "/hello");
    const auto head_response = router.handle_request(head_request);
    EXPECT_TRUE(get_called);
    EXPECT_EQ(static_cast<uint16_t>(head_response.status), 200u);

    auto post_request = make_request(http_method::POST(), "/hello");
    const auto post_response = router.handle_request(post_request);
    EXPECT_EQ(static_cast<uint16_t>(post_response.status), 405u);
    EXPECT_EQ(post_response.header("Allow"), "GET, HEAD");
}

TEST(HttpRoutingStandards, TrailingSlashIsNormalizedFor405) {
    http_router router;
    router.get("/resource", [](http_request&, http_response&) {});

    auto request = make_request(http_method::DELETE(), "/resource/");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 405u);
    EXPECT_EQ(response.header("Allow"), "GET, HEAD");

    auto get_request = make_request(http_method::GET(), "/resource/");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(get_request).status), 200u);
}

TEST(HttpRoutingStandards, CaseInsensitiveTrieMatch) {
    http_router router;
    router.case_sensitive = false;
    string extracted;
    router.get("/Users/:id", [&](http_request& request, http_response&) { extracted = request.parameter("id"); });

    auto request = make_request(http_method::GET(), "/users/42");
    router.handle_request(request);
    EXPECT_EQ(extracted, "42");
}

TEST(HttpRoutingStandards, ExplicitRegexIsFallbackOnly) {
    http_router router;
    string extracted;
    router.get("/user/([0-9]+)", [&](http_request& request, http_response&) { extracted = request.parameter("1"); });

    auto request = make_request(http_method::GET(), "/user/123");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(extracted, "123");

    auto miss = make_request(http_method::GET(), "/user/abc");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(miss).status), 404u);
}

TEST(HttpRoutingStandards, DoesNotDecodeEncodedSlashAtRoutingLayer) {
    http_router router;
    router.get("/admin/secret", [](http_request&, http_response&) {});

    auto request = make_request(http_method::GET(), "/admin%2Fsecret");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 404u);
}

TEST(HttpFilterStandards, PreFilterExceptionBecomes500AndStillRunsPost) {
    http_router router;
    vector<int> post_order;
    bool pre_called = false;
    router.use(make_unique<recording_filter>(1, true, nullptr, &post_order));
    router.use(make_unique<throwing_pre_filter>());
    router.use(make_unique<recording_filter>(2, true, nullptr, &post_order));

    auto request = make_request(http_method::GET(), "/anything");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
    ASSERT_EQ(post_order.size(), 2u);
    EXPECT_EQ(post_order[0], 2);
    EXPECT_EQ(post_order[1], 1);
    static_cast<void>(pre_called);
}

TEST(HttpFilterStandards, ShortCircuitRunsPostFiltersInReverseOrder) {
    http_router router;
    vector<int> post_order;
    router.use(make_unique<recording_filter>(1, true, nullptr, &post_order));
    router.use(make_unique<recording_filter>(2, false, nullptr, &post_order));

    auto request = make_request(http_method::GET(), "/blocked");
    const auto response = router.handle_request(request);
    ASSERT_EQ(post_order.size(), 2u);
    EXPECT_EQ(post_order[0], 2);
    EXPECT_EQ(post_order[1], 1);
    static_cast<void>(response);
}

TEST(HttpFilterStandards, AsyncPostFiltersRunInReverseOrder) {
    http_router router;
    router.get("/", [](http_request&, http_response&) {});
    vector<int> post_order;
    router.use(make_unique<recording_async_filter>(1, &post_order));
    router.use(make_unique<recording_async_filter>(2, &post_order));

    int callbacks = 0;
    router.handle_request_async(make_request(http_method::GET(), "/"), [&](http_response) { ++callbacks; });

    EXPECT_EQ(callbacks, 1);
    ASSERT_EQ(post_order.size(), 2u);
    EXPECT_EQ(post_order[0], 2);
    EXPECT_EQ(post_order[1], 1);
}

TEST(HttpFilterStandards, AsyncFilterDuplicateNextOnlyAdvancesOnce) {
    http_router router;
    router.use(make_unique<duplicate_next_filter>());

    int callbacks = 0;
    router.handle_request_async(make_request(http_method::GET(), "/"), [&](http_response) { ++callbacks; });
    EXPECT_EQ(callbacks, 1);
}

TEST(CorsStandards, WildcardWithCredentialsEchoesOriginNotStar) {
    cors_filter filter("*");
    filter.allow_credentials = true;
    auto request = make_request(http_method::GET(), "/");
    request.set_header("Origin", "https://example.com");
    http_response response;

    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "https://example.com");
    EXPECT_EQ(response.header("Access-Control-Allow-Credentials"), "true");
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Origin"));
}

TEST(CorsStandards, PreflightRejectsUnknownMethodWithoutCorsHeaders) {
    cors_filter filter("https://example.com");
    auto request = make_request(http_method::OPTIONS(), "/api");
    request.set_header("Origin", "https://example.com");
    request.set_header("Access-Control-Request-Method", "BREW");
    http_response response;

    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    EXPECT_TRUE(response.header("Access-Control-Allow-Origin").empty());
    EXPECT_TRUE(response.header("Access-Control-Allow-Credentials").empty());
}

TEST(CorsStandards, PreflightRejectsUnknownHeaderWithoutCorsHeaders) {
    cors_filter filter("https://example.com");
    auto request = make_request(http_method::OPTIONS(), "/api");
    request.set_header("Origin", "https://example.com");
    request.set_header("Access-Control-Request-Method", "GET");
    request.set_header("Access-Control-Request-Headers", "X-Evil");
    http_response response;

    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    EXPECT_TRUE(response.header("Access-Control-Allow-Origin").empty());
}

TEST(CorsStandards, PreflightAllowsPatchAndHeadByDefault) {
    cors_filter filter("https://example.com");
    for (const auto& method: {http_method::PATCH(), http_method::HEAD()}) {
        auto request = make_request(http_method::OPTIONS(), "/api");
        request.set_header("Origin", "https://example.com");
        request.set_header("Access-Control-Request-Method", method.to_string());
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 204u);
        EXPECT_TRUE(
                http_header_list_contains(response.header("Access-Control-Allow-Methods"), method.to_string().view()));
    }
}

TEST(CorsStandards, VaryAppendsToExistingValue) {
    cors_filter filter("https://example.com");
    auto request = make_request(http_method::GET(), "/api");
    request.set_header("Origin", "https://example.com");
    http_response response;
    response.set_header("Vary", "Accept-Encoding");

    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Accept-Encoding"));
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Origin"));
}

TEST(CorsStandards, ExposeHeadersConfiguredOnActualResponse) {
    cors_filter filter("https://example.com");
    filter.expose_headers = "X-Total-Count";
    auto request = make_request(http_method::GET(), "/api");
    request.set_header("Origin", "https://example.com");
    http_response response;

    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Access-Control-Expose-Headers"), "X-Total-Count");
}

TEST(HstsStandards, NotEmittedOverPlainHttp) {
    security_headers_filter filter;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = false;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").empty());
}

TEST(HstsStandards, EmittedOverHttpsWithValidMaxAge) {
    security_headers_filter filter;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").contains("max-age=31536000"));
}

TEST(HstsStandards, PreloadRequiresLongMaxAgeAndSubdomains) {
    security_headers_filter filter;
    filter.hsts_preload = true;
    filter.hsts_max_age = seconds{31536000};
    filter.hsts_include_subdomains = true;
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").contains("preload"));

    security_headers_filter short_lived;
    short_lived.hsts_preload = true;
    short_lived.hsts_max_age = seconds{600};
    http_response short_response;
    short_lived.post_filter(request, short_response);
    EXPECT_FALSE(short_response.header("Strict-Transport-Security").contains("preload"));

    security_headers_filter no_subdomains;
    no_subdomains.hsts_preload = true;
    no_subdomains.hsts_include_subdomains = false;
    no_subdomains.hsts_max_age = seconds{31536000};
    http_response no_subdomain_response;
    no_subdomains.post_filter(request, no_subdomain_response);
    EXPECT_FALSE(no_subdomain_response.header("Strict-Transport-Security").contains("preload"));
}

TEST(HstsStandards, NegativeMaxAgeSuppressesHeader) {
    security_headers_filter filter;
    filter.hsts_max_age = seconds{-1};
    auto request = make_request(http_method::GET(), "/");
    request.secure_transport = true;
    http_response response;
    filter.post_filter(request, response);
    EXPECT_TRUE(response.header("Strict-Transport-Security").empty());
}

TEST(CsrfStandards, RejectsInvalidTokenAndAcceptsRotatedToken) {
    csrf_filter filter;
    http_session session;
    session.id = "session-1";
    const string first = filter.rotate_token(session);
    ASSERT_FALSE(first.empty());

    auto request = make_request(http_method::POST(), "/account");
    request.session = &session;
    request.set_header("X-CSRF-Token", "not-the-token");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);

    request.set_header("X-CSRF-Token", first);
    http_response valid_response;
    EXPECT_TRUE(filter.pre_filter(request, valid_response));
}

TEST(CsrfStandards, ValidatesAllStateChangingMethods) {
    csrf_filter filter;
    http_session session;
    session.id = "session-methods";
    const string token = filter.rotate_token(session);

    for (const auto& method: {http_method::POST(), http_method::PUT(), http_method::PATCH(), http_method::DELETE()}) {
        auto request = make_request(method, "/resource");
        request.session = &session;
        request.set_header("X-CSRF-Token", token);
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
    }

    auto get_request = make_request(http_method::GET(), "/resource");
    http_response get_response;
    EXPECT_TRUE(filter.pre_filter(get_request, get_response));
}

TEST(CsrfStandards, RotateTokenInvalidatesPreviousToken) {
    csrf_filter filter;
    http_session session;
    session.id = "session-rotate";
    const string first = filter.rotate_token(session);
    const string second = filter.rotate_token(session);
    EXPECT_NE(first, second);

    auto request = make_request(http_method::POST(), "/rotate");
    request.session = &session;
    request.set_header("X-CSRF-Token", first);
    http_response stale_response;
    EXPECT_FALSE(filter.pre_filter(request, stale_response));

    request.set_header("X-CSRF-Token", second);
    http_response fresh_response;
    EXPECT_TRUE(filter.pre_filter(request, fresh_response));
}

TEST(CsrfStandards, ReadsUrlEncodedBodyTokenOnPut) {
    csrf_filter filter;
    http_session session;
    session.id = "session-body";
    const string token = filter.rotate_token(session);

    auto request = make_request(http_method::PUT(), "/profile");
    request.session = &session;
    request.set_header("Content-Type", "application/x-www-form-urlencoded");
    request.body = "_csrf=" + token;
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
}

TEST(CsrfStandards, CookieIsSecureOnlyOverHttps) {
    csrf_filter filter;
    http_request plain = make_request(http_method::GET(), "/");
    http_response plain_response;
    filter.pre_filter(plain, plain_response);
    ASSERT_EQ(plain_response.cookies.size(), 1u);
    EXPECT_FALSE(plain_response.cookies.back().secure);

    http_request secure = make_request(http_method::GET(), "/");
    secure.secure_transport = true;
    http_response secure_response;
    filter.pre_filter(secure, secure_response);
    ASSERT_EQ(secure_response.cookies.size(), 1u);
    EXPECT_TRUE(secure_response.cookies.back().secure);
}

TEST(CsrfStandards, HostPrefixForcesSecureCookie) {
    csrf_filter filter;
    filter.use_host_prefix = true;
    http_request request = make_request(http_method::GET(), "/");
    http_response response;
    filter.pre_filter(request, response);
    ASSERT_EQ(response.cookies.size(), 1u);
    EXPECT_TRUE(response.cookies.back().name.to_string().starts_with("__Host-"));
    EXPECT_TRUE(response.cookies.back().secure);
}

TEST(CsrfStandards, OptionalSameOriginEnforcement) {
    csrf_filter filter;
    filter.enforce_same_origin = true;
    http_session session;
    session.id = "session-origin";
    const string token = filter.rotate_token(session);

    auto cross_origin = make_request(http_method::POST(), "/account");
    cross_origin.secure_transport = true;
    cross_origin.session = &session;
    cross_origin.set_header("Host", "example.com");
    cross_origin.set_header("Origin", "https://evil.example");
    cross_origin.set_header("X-CSRF-Token", token);
    http_response rejected;
    EXPECT_FALSE(filter.pre_filter(cross_origin, rejected));
    EXPECT_EQ(static_cast<uint16_t>(rejected.status), 403u);

    auto same_origin = make_request(http_method::POST(), "/account");
    same_origin.secure_transport = true;
    same_origin.session = &session;
    same_origin.set_header("Host", "example.com");
    same_origin.set_header("Origin", "https://example.com");
    same_origin.set_header("X-CSRF-Token", token);
    http_response accepted;
    EXPECT_TRUE(filter.pre_filter(same_origin, accepted));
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

TEST(RateLimitStandards, DirectRemoteAddressIsUsedAndXffUntrusted) {
    token_bucket_filter filter(0.0001, 1.0);

    auto first = make_request(http_method::GET(), "/api");
    first.remote_address = "10.0.0.1";
    first.set_header("X-Forwarded-For", "203.0.113.9");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/api");
    second.remote_address = "10.0.0.1";
    second.set_header("X-Forwarded-For", "203.0.113.10");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
    EXPECT_EQ(static_cast<uint16_t>(second_response.status), 429u);
}

TEST(RateLimitStandards, EmptyRemoteAddressUsesUnknownBucket) {
    token_bucket_filter filter(0.0001, 1.0);

    auto first = make_request(http_method::GET(), "/api");
    first.remote_address.clear();
    first.set_header("X-Forwarded-For", "203.0.113.9");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/api");
    second.remote_address.clear();
    second.set_header("X-Forwarded-For", "203.0.113.10");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
}

TEST(RateLimitStandards, RetryAfterFollowsTokenRate) {
    token_bucket_filter slow_rate(0.5, 1.0);
    auto first = make_request(http_method::GET(), "/slow");
    http_response first_response;
    EXPECT_TRUE(slow_rate.pre_filter(first, first_response));

    auto second = make_request(http_method::GET(), "/slow");
    http_response second_response;
    EXPECT_FALSE(slow_rate.pre_filter(second, second_response));
    EXPECT_EQ(second_response.header("Retry-After"), "2");
}

TEST(RateLimitStandards, HighRateRetryAfterIsOneSecond) {
    token_bucket bucket(10.0, 1.0);
    bucket.last_refill_ms = 1000000;
    EXPECT_TRUE(bucket.try_consume(1000000));
    uint64_t retry_ms = 0;
    EXPECT_FALSE(bucket.try_consume(1000000, nullptr, &retry_ms));
    EXPECT_EQ((retry_ms + 999U) / 1000U, 1U);
}

TEST(RateLimitStandards, UserKeyHookAndHeaders) {
    token_bucket_filter filter(0.0001, 1.0);
    filter.emit_rate_limit_headers = true;
    filter.user_key_resolver = [](const http_request& request) { return string(request.header("X-User-Id")); };

    auto first = make_request(http_method::GET(), "/user");
    first.remote_address = "10.0.0.1";
    first.set_header("X-User-Id", "user-1");
    http_response first_response;
    EXPECT_TRUE(filter.pre_filter(first, first_response));
    EXPECT_EQ(first_response.header("X-RateLimit-Limit"), "1");

    auto second = make_request(http_method::GET(), "/user");
    second.remote_address = "10.0.0.2";
    second.set_header("X-User-Id", "user-1");
    http_response second_response;
    EXPECT_FALSE(filter.pre_filter(second, second_response));
    EXPECT_EQ(second_response.header("X-RateLimit-Remaining"), "0");
}

TEST(LoadBalancerStandards, ReturnedPointerSurvivesRemoval) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);

    lb.remove_backend("h1", ports(8080));
    lb.mark_failure(backend);
    EXPECT_EQ(backend->consecutive_failures.load(), 1u);
    EXPECT_EQ(lb.backend_count(), 0u);
    lb.release_backend(backend);
}

TEST(LoadBalancerStandards, AcquireReturnsOwningPointer) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_TRUE(static_cast<bool>(backend));
    lb.remove_backend("h1", ports(8080));
    EXPECT_TRUE(backend->healthy.load());
    EXPECT_EQ(lb.backend_count(), 0u);
    lb.release_backend(backend);
}

TEST(LoadBalancerStandards, ConcurrentMarkFailureIsAtomic) {
    load_balancer lb;
    lb.set_max_failures(1000000);
    lb.add_backend({"h1", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_TRUE(static_cast<bool>(backend));

    vector<thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&lb, backend]() {
            for (int j = 0; j < 250; ++j) {
                lb.mark_failure(backend);
            }
        });
    }
    for (auto& thread: threads) {
        thread.join();
    }

    EXPECT_EQ(backend->consecutive_failures.load(), 1000u);
    lb.release_backend(backend);
}

TEST(LoadBalancerStandards, HealthChecksProbeAllBackends) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    auto first = lb.acquire_backend();
    ASSERT_NE(first, nullptr);
    lb.mark_failure(first);
    lb.release_backend(first);
    auto second = lb.acquire_backend();
    ASSERT_NE(second, nullptr);
    lb.mark_failure(second);
    lb.release_backend(second);

    lb.set_health_check_interval(milliseconds{0});
    atomic<int> probes{0};
    lb.set_health_check([&probes](const load_balancer::backend& backend) {
        ++probes;
        return backend.host == "h2";
    });
    lb.run_health_checks();

    EXPECT_EQ(probes.load(), 2);
    EXPECT_EQ(lb.healthy_count(), 1u);
}

TEST(LoadBalancerStandards, HealthCheckTimeoutFailsProbe) {
    load_balancer lb;
    lb.set_max_failures(1);
    lb.add_backend({"slow", ports(8080)});
    auto backend = lb.acquire_backend();
    ASSERT_NE(backend, nullptr);
    lb.mark_failure(backend);
    lb.release_backend(backend);

    lb.set_health_check_interval(milliseconds{0});
    lb.set_health_check_timeout(milliseconds{10});
    lb.set_health_check([](const load_balancer::backend&) {
        this_thread::sleep_for(milliseconds(120));
        return true;
    });

    const auto start = steady_clock::now();
    lb.run_health_checks();
    const auto elapsed = steady_clock::now() - start;

    EXPECT_LT(elapsed, milliseconds(100));
    EXPECT_FALSE(backend->healthy.load());
    this_thread::sleep_for(milliseconds(150));
}

TEST(LoadBalancerStandards, FailoverRetriesIdempotentOnConnectionFailure) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    int attempts = 0;
    const bool ok = lb.execute_with_failover(
            http_method::GET(), 2, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = attempts == 1;
                return attempts > 1;
            });
    EXPECT_TRUE(ok);
    EXPECT_EQ(attempts, 2);
}

TEST(LoadBalancerStandards, FailoverDoesNotRetryNonIdempotent) {
    load_balancer lb;
    lb.add_backend({"h1", ports(8080)});
    lb.add_backend({"h2", ports(8080)});

    int attempts = 0;
    const bool ok = lb.execute_with_failover(
            http_method::POST(), 3, [&attempts](const shared_ptr<load_balancer::backend>&, bool& connection_failed) {
                ++attempts;
                connection_failed = true;
                return false;
            });
    EXPECT_FALSE(ok);
    EXPECT_EQ(attempts, 1);
}

TEST(HealthCheckStandards, HeadReusesGetHandler) {
    health_check_filter filter;
    auto request = make_request(http_method::HEAD(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_TRUE(response.body.contains("\"status\":\"ok\""));
}

TEST(HealthCheckStandards, NonGetMethodReturns405WithAllow) {
    health_check_filter filter;
    auto request = make_request(http_method::POST(), "/healthz");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 405u);
    EXPECT_EQ(response.header("Allow"), "GET, HEAD");
}

TEST(HealthCheckStandards, DependencyTimeoutReturns503) {
    health_check_filter filter;
    filter.add_check(
            "slow",
            []() {
                this_thread::sleep_for(milliseconds(120));
                return true;
            },
            milliseconds{10});

    auto request = make_request(http_method::GET(), "/healthz");
    const auto start = steady_clock::now();
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    const auto elapsed = steady_clock::now() - start;

    EXPECT_LT(elapsed, milliseconds(100));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 503u);
    EXPECT_TRUE(response.body.contains("\"slow\":\"fail\""));
    this_thread::sleep_for(milliseconds(150));
}
