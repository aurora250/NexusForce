#include <NeForce/network/http/filter/http_filter.hpp>
#include <NeForce/network/http/async_filter.hpp>
#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/http_router.hpp>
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


class HttpFilterChainTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

class TestTrackingFilter : public http_filter {
public:
    bool pre_called = false;
    bool post_called = false;
    bool do_called = false;

    bool pre_filter(http_request&, http_response&) override {
        pre_called = true;
        return true;
    }
    void do_filter(http_request&, http_response&) override { do_called = true; }
    void post_filter(http_request&, http_response&) override { post_called = true; }
    string name() const override { return "TestTrackingFilter"; }
};

TEST_F(HttpFilterChainTest, AddFilterAndExecutePre) {
    http_filter_chain chain;
    auto filter = make_unique<TestTrackingFilter>();
    auto* fptr = filter.get();
    chain.add_filter(move(filter));

    http_request req;
    http_response resp;
    chain.execute_pre_filters(req, resp);
    EXPECT_TRUE(fptr->pre_called);
}

TEST_F(HttpFilterChainTest, EmptyChainReturnsTrue) {
    http_filter_chain chain;
    http_request req;
    http_response resp;
    EXPECT_TRUE(chain.execute_pre_filters(req, resp));
}

class CorsFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(CorsFilterTest, EmptyAllowedOriginsReturnsTrue) {
    cors_filter filter;
    http_request req;
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(CorsFilterTest, NoRequestOriginReturnsTrue) {
    cors_filter filter("*");
    http_request req;
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(CorsFilterTest, MatchingOriginSetsCorsHeaders) {
    cors_filter filter("https://example.com");
    http_request req;
    req.set_header("Origin", "https://example.com");
    http_response resp;

    filter.pre_filter(req, resp);
    EXPECT_EQ(resp.header("Access-Control-Allow-Origin"), "https://example.com");
    EXPECT_EQ(resp.header("Access-Control-Allow-Credentials"), "true");
}

TEST_F(CorsFilterTest, WildcardOriginSetsWildcardHeader) {
    cors_filter filter("*");
    filter.allow_credentials = false;
    http_request req;
    req.set_header("Origin", "https://any-site.com");
    http_response resp;
    filter.pre_filter(req, resp);
    EXPECT_EQ(resp.header("Access-Control-Allow-Origin"), "*");
}

TEST_F(CorsFilterTest, WildcardOriginWithCredentialsEchoesOrigin) {
    cors_filter filter("*");
    http_request req;
    req.set_header("Origin", "https://any-site.com");
    http_response resp;
    filter.pre_filter(req, resp);
    // ACAO:* is illegal together with Access-Control-Allow-Credentials:true.
    EXPECT_EQ(resp.header("Access-Control-Allow-Origin"), "https://any-site.com");
    EXPECT_EQ(resp.header("Access-Control-Allow-Credentials"), "true");
}

TEST_F(CorsFilterTest, NonMatchingOriginPassesWithoutCorsHeaders) {
    cors_filter filter("https://allowed.com");
    http_request req;
    req.set_header("Origin", "https://evil.com");
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
    EXPECT_EQ(resp.header("Access-Control-Allow-Origin"), "");
}

TEST_F(CorsFilterTest, OptionsRequestReturnsFalseForPreflight) {
    cors_filter filter("*");
    http_request req;
    req.method = http_method::OPTIONS();
    req.set_header("Origin", "https://example.com");
    req.set_header("Access-Control-Request-Method", "GET");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 204u);
}

TEST_F(CorsFilterTest, AddsVaryOriginForNonWildcard) {
    cors_filter filter("https://example.com");
    http_request req;
    req.set_header("Origin", "https://example.com");
    http_response resp;
    filter.pre_filter(req, resp);
    EXPECT_EQ(resp.header("Vary"), "Origin");
}

TEST_F(CorsFilterTest, NoVaryForWildcardOriginWithoutCredentials) {
    cors_filter filter("*");
    filter.allow_credentials = false;
    http_request req;
    req.set_header("Origin", "https://example.com");
    http_response resp;
    filter.pre_filter(req, resp);
    EXPECT_EQ(resp.header("Vary"), "");
}

TEST(StaticFileFilterTest, IsSafePathRejectsPathTraversal) {
    EXPECT_FALSE(static_file_filter::is_safe_path("../../../etc/passwd"));
    EXPECT_FALSE(static_file_filter::is_safe_path("/a/../b"));
    EXPECT_FALSE(static_file_filter::is_safe_path(".."));
}

TEST(StaticFileFilterTest, IsSafePathRejectsDoubleSlash) { EXPECT_FALSE(static_file_filter::is_safe_path("/a//b")); }

TEST(StaticFileFilterTest, IsSafePathRejectsEncodedTraversal) {
    EXPECT_FALSE(static_file_filter::is_safe_path("/a/%2e%2e/b"));
    EXPECT_FALSE(static_file_filter::is_safe_path("/a/%2e%2e/%2e%2e/b"));
}

TEST(StaticFileFilterTest, IsSafePathAcceptsNormalPath) {
    EXPECT_TRUE(static_file_filter::is_safe_path("/index.html"));
    EXPECT_TRUE(static_file_filter::is_safe_path("/css/style.css"));
    EXPECT_TRUE(static_file_filter::is_safe_path("/api/users/123"));
}

TEST(StaticFileFilterTest, IsSafePathRejectsEmptyPath) { EXPECT_FALSE(static_file_filter::is_safe_path("")); }

TEST(StaticFileFilterTest, KnownMimeTypes) {
    static_file_filter filter("/var/www");
    EXPECT_TRUE(filter.get_mime_type("/app.js").has_value());
    EXPECT_TRUE(filter.get_mime_type("/img.svg").has_value());
    EXPECT_TRUE(filter.get_mime_type("/favicon.ico").has_value());
    EXPECT_TRUE(filter.get_mime_type("/font.woff2").has_value());
    EXPECT_TRUE(filter.get_mime_type("/font.ttf").has_value());
    EXPECT_TRUE(filter.get_mime_type("/doc.pdf").has_value());
    EXPECT_TRUE(filter.get_mime_type("/video.mp4").has_value());
    EXPECT_TRUE(filter.get_mime_type("/img.gif").has_value());
    EXPECT_FALSE(filter.get_mime_type("/unknown.xyz").has_value());
}

class LoggingFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(LoggingFilterTest, PreFilterAlwaysReturnsTrue) {
    logging_filter lf;
    http_request req;
    http_response res;
    EXPECT_TRUE(lf.pre_filter(req, res));
    EXPECT_EQ(lf.name(), "logging_filter");
}

TEST_F(LoggingFilterTest, LogHeadersEnabled) {
    logging_filter lf;
    lf.log_headers = true;
    http_request req;
    req.method = http_method::GET();
    req.path = "/test";
    req.set_header("X-Custom", "value");
    http_response res;
    EXPECT_TRUE(lf.pre_filter(req, res));
}

TEST_F(LoggingFilterTest, LogBodyEnabled) {
    logging_filter lf;
    lf.log_body = true;
    http_request req;
    req.body = "test body";
    http_response res;
    EXPECT_TRUE(lf.pre_filter(req, res));
}

TEST_F(LoggingFilterTest, PostFilterLogsResponse) {
    logging_filter lf;
    lf.log_headers = true;
    http_request req;
    http_response res;
    res.status = http_status::ok;
    res.body = "response body";
    lf.post_filter(req, res);
    SUCCEED();
}

class StaticFileFilterFuncTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(StaticFileFilterFuncTest, NonGetMethodBypasses) {
    static_file_filter sff("/tmp");
    http_request req;
    req.method = http_method::POST();
    req.path = "/index.html";
    http_response res;
    EXPECT_TRUE(sff.pre_filter(req, res));
}

TEST_F(StaticFileFilterFuncTest, NonexistentFileBypasses) {
    static_file_filter sff("/nonexistent_path_xyz");
    http_request req;
    req.method = http_method::GET();
    req.path = "/no_such_file.html";
    http_response res;
    EXPECT_TRUE(sff.pre_filter(req, res));
}

TEST_F(StaticFileFilterFuncTest, AddCustomMimeType) {
    static_file_filter sff("/tmp");
    sff.add_mime_type(".custom", http_content::JSON_APP());
    auto mime = sff.get_mime_type("file.custom");
    ASSERT_TRUE(mime.has_value());
    EXPECT_TRUE(mime->is_json_app());
}

TEST_F(StaticFileFilterFuncTest, GetMimeTypeReturnsNone) {
    static_file_filter sff("/tmp");
    auto mime = sff.get_mime_type("file.unknownxyz");
    EXPECT_FALSE(mime.has_value());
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

class AuthFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(AuthFilterTest, NoValidatorPasses) {
    authentication_filter filter;
    http_request req;
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(AuthFilterTest, ExcludedPathPasses) {
    authentication_filter filter([](const http_request&) { return false; });
    filter.add_excluded_path("/public");
    http_request req;
    req.path = "/public/index.html";
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST_F(AuthFilterTest, FailedAuthReturns401) {
    authentication_filter filter([](const http_request&) { return false; });
    http_request req;
    req.path = "/admin";
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 401u);
    EXPECT_TRUE(resp.header("WWW-Authenticate").starts_with("Bearer realm="));
}

TEST_F(AuthFilterTest, SuccessfulAuthPasses) {
    authentication_filter filter([](const http_request&) { return true; });
    http_request req;
    req.path = "/admin";
    http_response resp;
    EXPECT_TRUE(filter.pre_filter(req, resp));
}
