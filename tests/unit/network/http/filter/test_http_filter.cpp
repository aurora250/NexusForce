#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/http/filter/http_filter.hpp>
#include <NeForce/network/http/filter/request_validator.hpp>
#include <NeForce/network/http/async_filter.hpp>
#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <helper/http_cache_helpers.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;
using neforce::test::store_cached;

namespace {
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

    request_field_schema query_field(const string& name, const request_field_type type) {
        return request_field_schema{name, request_field_source::query, type};
    }

    request_field_schema header_field(const string& name, const request_field_type type) {
        return request_field_schema{name, request_field_source::header, type};
    }

    request_field_schema body_field(const string& name, const request_field_type type) {
        return request_field_schema{name, request_field_source::body, type};
    }

    class throwing_post_filter final : public http_filter {
    public:
        void do_filter(http_request&, http_response&) override {}
        void post_filter(http_request&, http_response&) override {
            NEFORCE_THROW_EXCEPTION(value_exception("post boom"));
        }
        NEFORCE_NODISCARD string name() const override { return "throwing_post_filter"; }
    };

    class throwing_do_filter final : public http_filter {
    public:
        void do_filter(http_request&, http_response&) override { NEFORCE_THROW_EXCEPTION(value_exception("do boom")); }
        NEFORCE_NODISCARD string name() const override { return "throwing_do_filter"; }
    };

    class unknown_pre_filter final : public http_filter {
    public:
        bool pre_filter(http_request&, http_response&) override { throw 7; }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "unknown_pre_filter"; }
    };

    class unknown_post_filter final : public http_filter {
    public:
        void do_filter(http_request&, http_response&) override {}
        void post_filter(http_request&, http_response&) override { throw 7; }
        NEFORCE_NODISCARD string name() const override { return "unknown_post_filter"; }
    };

    class unknown_do_filter final : public http_filter {
    public:
        void do_filter(http_request&, http_response&) override { throw 7; }
        NEFORCE_NODISCARD string name() const override { return "unknown_do_filter"; }
    };

    class header_do_filter final : public http_filter {
    public:
        void do_filter(http_request&, http_response& response) override { response.set_header("X-Do-After", "ran"); }
        NEFORCE_NODISCARD string name() const override { return "header_do_filter"; }
    };

    class async_pre_modify_filter final : public async_filter {
    public:
        bool allow = true;
        void pre_filter_async(http_request&, http_response& response, http_context&, next_callback next) override {
            response.set_header("X-Async-Pre", "yes");
            next(allow);
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_pre_modify_filter"; }
    };

    class async_pre_throwing_filter final : public async_filter {
    public:
        void pre_filter_async(http_request&, http_response&, http_context&, next_callback) override {
            NEFORCE_THROW_EXCEPTION(value_exception("async pre boom"));
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_pre_throwing_filter"; }
    };

    class async_pre_unknown_filter final : public async_filter {
    public:
        void pre_filter_async(http_request&, http_response&, http_context&, next_callback) override { throw 9; }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_pre_unknown_filter"; }
    };

    class async_post_modify_filter final : public async_filter {
    public:
        void post_filter_async(http_request&, http_response& response, http_context&, next_callback next) override {
            response.set_header("X-Async-Post", "yes");
            next(true);
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_post_modify_filter"; }
    };

    class async_post_throwing_filter final : public async_filter {
    public:
        void post_filter_async(http_request&, http_response&, http_context&, next_callback) override {
            NEFORCE_THROW_EXCEPTION(value_exception("async post boom"));
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_post_throwing_filter"; }
    };

    class async_post_unknown_filter final : public async_filter {
    public:
        void post_filter_async(http_request&, http_response&, http_context&, next_callback) override { throw 11; }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_post_unknown_filter"; }
    };

    class async_post_duplicate_filter final : public async_filter {
    public:
        void post_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            next(true);
            next(true);
        }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "async_post_duplicate_filter"; }
    };

    class deny_pre_filter final : public http_filter {
    public:
        bool pre_filter(http_request&, http_response&) override { return false; }
        void do_filter(http_request&, http_response&) override {}
        NEFORCE_NODISCARD string name() const override { return "deny_pre_filter"; }
    };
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

class RequestValidatorTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(RequestValidatorTest, ValidQueryRequestPasses) {
    request_validator validator;
    auto page = query_field("page", request_field_type::integer);
    page.required = true;
    page.minimum = 1.0;
    page.maximum = 100.0;
    validator.add_field(move(page));

    http_request request;
    request.query = "page=2";
    http_response response;
    EXPECT_TRUE(validator.pre_filter(request, response));
    EXPECT_TRUE(response.body.empty());
}

TEST_F(RequestValidatorTest, MissingRequiredFieldReturnsProblemDetails) {
    request_validator validator;
    auto term = query_field("q", request_field_type::string);
    term.required = true;
    validator.add_field(move(term));

    http_request request;
    request.path = "/search";
    http_response response;
    EXPECT_FALSE(validator.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
    EXPECT_EQ(response.header("Content-Type"), "application/problem+json");
    EXPECT_TRUE(response.body.contains("\"status\":400"));
    EXPECT_TRUE(response.body.contains("\"instance\":\"/search\""));
    EXPECT_TRUE(response.body.contains("\"field\":\"query.q\""));
    EXPECT_TRUE(response.body.contains("\"code\":\"required\""));
}

TEST_F(RequestValidatorTest, NonIntegerQueryValueIsRejected) {
    request_validator validator;
    validator.add_field(query_field("page", request_field_type::integer));

    http_request request;
    request.query = "page=abc";
    const auto result = validator.validate(request);
    EXPECT_FALSE(result.valid);
    ASSERT_EQ(result.errors.size(), 1u);
    EXPECT_EQ(result.errors[0].field, "query.page");
    EXPECT_EQ(result.errors[0].code, "type");
}

TEST_F(RequestValidatorTest, NumericRangeIsEnforced) {
    request_validator validator;
    auto age = query_field("age", request_field_type::integer);
    age.minimum = 18.0;
    age.maximum = 65.0;
    validator.add_field(move(age));

    http_request below;
    below.query = "age=17";
    const auto below_result = validator.validate(below);
    ASSERT_FALSE(below_result.valid);
    EXPECT_EQ(below_result.errors[0].code, "minimum");

    http_request above;
    above.query = "age=66";
    const auto above_result = validator.validate(above);
    ASSERT_FALSE(above_result.valid);
    EXPECT_EQ(above_result.errors[0].code, "maximum");

    http_request inside;
    inside.query = "age=30";
    EXPECT_TRUE(validator.validate(inside).valid);
}

TEST_F(RequestValidatorTest, StringLengthBoundsAreEnforced) {
    request_validator validator;
    auto name = query_field("name", request_field_type::string);
    name.min_length = size_t{3};
    name.max_length = size_t{6};
    validator.add_field(move(name));

    http_request short_request;
    short_request.query = "name=ab";
    EXPECT_EQ(validator.validate(short_request).errors[0].code, "min_length");

    http_request long_request;
    long_request.query = "name=abcdefg";
    EXPECT_EQ(validator.validate(long_request).errors[0].code, "max_length");

    http_request ok_request;
    ok_request.query = "name=abcd";
    EXPECT_TRUE(validator.validate(ok_request).valid);
}

TEST_F(RequestValidatorTest, PatternIsMatchedAgainstTheWholeValue) {
    request_validator validator;
    auto code = query_field("code", request_field_type::string);
    code.pattern = "[0-9]{3}";
    validator.add_field(move(code));

    http_request bad;
    bad.query = "code=12a";
    EXPECT_EQ(validator.validate(bad).errors[0].code, "pattern");

    http_request partial;
    partial.query = "code=1234";
    EXPECT_FALSE(validator.validate(partial).valid);

    http_request good;
    good.query = "code=123";
    EXPECT_TRUE(validator.validate(good).valid);
}

TEST_F(RequestValidatorTest, EnumRejectsValuesOutsideTheAllowedSet) {
    request_validator validator;
    auto sort = query_field("sort", request_field_type::string);
    sort.enum_values.push_back(string("asc"));
    sort.enum_values.push_back(string("desc"));
    validator.add_field(move(sort));

    http_request ok;
    ok.query = "sort=asc";
    EXPECT_TRUE(validator.validate(ok).valid);

    http_request bad;
    bad.query = "sort=sideways";
    const auto result = validator.validate(bad);
    ASSERT_FALSE(result.valid);
    EXPECT_EQ(result.errors[0].code, "enum");
}

TEST_F(RequestValidatorTest, DefaultValueIsWrittenBackToQueryParameters) {
    request_validator validator;
    auto limit = query_field("limit", request_field_type::integer);
    limit.default_value = "20";
    validator.add_field(move(limit));

    http_request request;
    http_response response;
    EXPECT_TRUE(validator.pre_filter(request, response));
    EXPECT_EQ(request.parameters["limit"], "20");

    auto result = validator.validate(request);
    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.values["limit"], "20");
}

TEST_F(RequestValidatorTest, DefaultDoesNotOverrideProvidedValue) {
    request_validator validator;
    auto limit = query_field("limit", request_field_type::integer);
    limit.default_value = "20";
    validator.add_field(move(limit));

    http_request request;
    request.query = "limit=5";
    http_response response;
    EXPECT_TRUE(validator.pre_filter(request, response));
    EXPECT_EQ(request.parameters["limit"], "5");
}

TEST_F(RequestValidatorTest, HeaderFieldNamesAreCaseInsensitive) {
    request_validator validator;
    auto trace = header_field("X-Trace-Id", request_field_type::string);
    trace.required = true;
    trace.min_length = size_t{4};
    validator.add_field(move(trace));

    http_request ok;
    ok.set_header("x-trace-id", "abcd");
    EXPECT_TRUE(validator.validate(ok).valid);

    http_request missing;
    const auto result = validator.validate(missing);
    ASSERT_FALSE(result.valid);
    EXPECT_EQ(result.errors[0].field, "header.X-Trace-Id");
    EXPECT_EQ(result.errors[0].code, "required");
}

TEST_F(RequestValidatorTest, BodyJsonFieldsAreTypeChecked) {
    request_validator validator;
    auto name = body_field("name", request_field_type::string);
    name.required = true;
    name.min_length = size_t{3};
    validator.add_field(move(name));
    auto age = body_field("age", request_field_type::integer);
    age.required = true;
    age.minimum = 18.0;
    validator.add_field(move(age));

    http_request ok;
    ok.body = "{\"name\":\"alice\",\"age\":30}";
    auto ok_result = validator.validate(ok);
    ASSERT_TRUE(ok_result.valid);
    EXPECT_EQ(ok_result.values["name"], "alice");
    EXPECT_EQ(ok_result.values["age"], "30");

    http_request wrong_type;
    wrong_type.body = "{\"name\":\"alice\",\"age\":\"30\"}";
    const auto type_result = validator.validate(wrong_type);
    ASSERT_FALSE(type_result.valid);
    ASSERT_EQ(type_result.errors.size(), 1u);
    EXPECT_EQ(type_result.errors[0].field, "body.age");
    EXPECT_EQ(type_result.errors[0].code, "type");

    http_request fractional;
    fractional.body = "{\"name\":\"alice\",\"age\":30.5}";
    EXPECT_EQ(validator.validate(fractional).errors[0].code, "type");
}

TEST_F(RequestValidatorTest, InvalidJsonBodyReturnsInvalidJsonError) {
    request_validator validator;
    auto name = body_field("name", request_field_type::string);
    name.required = true;
    validator.add_field(move(name));

    http_request request;
    request.body = "{not json}";
    request.path = "/users";
    http_response response;
    EXPECT_FALSE(validator.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
    EXPECT_TRUE(response.body.contains("\"code\":\"invalid_json\""));
    EXPECT_TRUE(response.body.contains("\"field\":\"body\""));
}

TEST_F(RequestValidatorTest, NonObjectJsonBodyIsRejected) {
    request_validator validator;
    auto name = body_field("name", request_field_type::string);
    validator.add_field(move(name));

    http_request request;
    request.body = "[1,2]";
    const auto result = validator.validate(request);
    ASSERT_FALSE(result.valid);
    ASSERT_EQ(result.errors.size(), 1u);
    EXPECT_EQ(result.errors[0].field, "body");
    EXPECT_EQ(result.errors[0].code, "type");
}

TEST_F(RequestValidatorTest, MissingRequiredBodyFieldFails) {
    request_validator validator;
    auto name = body_field("name", request_field_type::string);
    name.required = true;
    validator.add_field(move(name));

    http_request request;
    request.body = "{}";
    const auto result = validator.validate(request);
    ASSERT_FALSE(result.valid);
    ASSERT_EQ(result.errors.size(), 1u);
    EXPECT_EQ(result.errors[0].field, "body.name");
    EXPECT_EQ(result.errors[0].code, "required");
}

TEST_F(RequestValidatorTest, BooleanAndNumberCoercion) {
    request_validator validator;
    auto flag = query_field("flag", request_field_type::boolean);
    auto price = body_field("price", request_field_type::number);
    price.minimum = 0.0;
    validator.add_field(move(flag));
    validator.add_field(move(price));

    http_request ok;
    ok.query = "flag=true";
    ok.body = "{\"price\":12.5}";
    auto ok_result = validator.validate(ok);
    ASSERT_TRUE(ok_result.valid);
    EXPECT_EQ(ok_result.values["flag"], "true");
    EXPECT_EQ(ok_result.values["price"], "12.5");

    http_request bad_flag;
    bad_flag.query = "flag=1";
    EXPECT_EQ(validator.validate(bad_flag).errors[0].code, "type");

    http_request negative;
    negative.body = "{\"price\":-1}";
    EXPECT_EQ(validator.validate(negative).errors[0].code, "minimum");
}

TEST_F(RequestValidatorTest, MultipleFailuresAreReportedInSchemaOrder) {
    request_validator validator;
    validator.add_field(query_field("page", request_field_type::integer));
    auto key = header_field("X-Key", request_field_type::string);
    key.required = true;
    validator.add_field(move(key));

    http_request request;
    request.query = "page=abc";
    const auto result = validator.validate(request);
    ASSERT_FALSE(result.valid);
    ASSERT_EQ(result.errors.size(), 2u);
    EXPECT_EQ(result.errors[0].field, "query.page");
    EXPECT_EQ(result.errors[0].code, "type");
    EXPECT_EQ(result.errors[1].field, "header.X-Key");
    EXPECT_EQ(result.errors[1].code, "required");
}

TEST_F(RequestValidatorTest, RejectsInvalidFieldDefinitions) {
    request_validator validator;
    EXPECT_THROW(validator.add_field(request_field_schema{"", request_field_source::query}), http_exception);

    auto bad_pattern = query_field("q", request_field_type::string);
    bad_pattern.pattern = "[invalid";
    EXPECT_THROW(validator.add_field(move(bad_pattern)), http_exception);
}

TEST_F(RequestValidatorTest, FailedSchemaReplacementKeepsPreviousRules) {
    request_validator validator;
    validator.add_field(query_field("keep", request_field_type::string));

    vector<request_field_schema> schema;
    schema.push_back(query_field("", request_field_type::string));
    EXPECT_THROW(validator.set_schema(move(schema)), http_exception);

    ASSERT_EQ(validator.schema().size(), 1u);
    EXPECT_EQ(validator.schema()[0].name, "keep");
}

TEST_F(RequestValidatorTest, ValidRequestDoesNotModifyResponse) {
    request_validator validator;
    validator.add_field(query_field("page", request_field_type::integer));

    http_request request;
    request.query = "page=1";
    http_response response;
    response.status = http_status::ok;
    response.body = "handled";

    EXPECT_TRUE(validator.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(response.body, "handled");
}

TEST_F(RequestValidatorTest, CustomProblemMembersAreUsed) {
    request_validator validator;
    auto term = query_field("q", request_field_type::string);
    term.required = true;
    validator.add_field(move(term));
    validator.problem_type = "https://example.com/probs/validation";
    validator.problem_detail = "invalid query";
    validator.extensions["request_id"] = "abc";

    http_request request;
    request.path = "/api";
    http_response response;
    EXPECT_FALSE(validator.pre_filter(request, response));
    EXPECT_TRUE(response.body.contains("\"type\":\"https://example.com/probs/validation\""));
    EXPECT_TRUE(response.body.contains("\"detail\":\"invalid query\""));
    EXPECT_TRUE(response.body.contains("\"request_id\":\"abc\""));
}

TEST_F(RequestValidatorTest, ChainShortCircuitsOnValidationFailure) {
    http_router router;
    auto validator = make_unique<request_validator>();
    validator->add_field(query_field("page", request_field_type::integer));
    router.use(move(validator));
    router.get("/api", [](http_request&, http_response& res) { res.body = "ok"; });

    auto request = make_request(http_method::GET(), "/api", "page=abc");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
    EXPECT_EQ(response.header("Content-Type"), "application/problem+json");
}

class StaticFileFilterPrecompressedTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = path::temp_directory_path() / path("nexusforce_static_precompressed_test");
        if (root_.exists()) {
            filesystem::remove_all(root_);
        }
        filesystem::create_directories(root_);
        filesystem::create_and_write(root_ / path("app.js"), string("original-body"));
        filesystem::create_and_write(root_ / path("app.js.br"), string("brotli-body"));
        filesystem::create_and_write(root_ / path("app.js.gz"), string("gzip-body"));
        filesystem::create_and_write(root_ / path("plain.css"), string("css-body"));
        filesystem::create_and_write(root_ / path("br-only.js"), string("original-br-only"));
        filesystem::create_and_write(root_ / path("br-only.js.br"), string("brotli-only"));
    }

    void TearDown() override {
        if (root_.exists()) {
            filesystem::remove_all(root_);
        }
    }

    static http_request make_file_request(const string& file_path) {
        http_request request;
        request.method = http_method::GET();
        request.path = file_path;
        return request;
    }

    path root_;
};

TEST_F(StaticFileFilterPrecompressedTest, BrotliSidecarPreferredOverGzip) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "gzip, br");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Content-Encoding"), "br");
    EXPECT_EQ(response.body, "brotli-body");
    EXPECT_EQ(response.header("Content-Length"), to_string(response.body.size()));
    EXPECT_EQ(response.header("Content-Type"), "application/javascript");
    EXPECT_EQ(response.header("Vary"), "Accept-Encoding");
}

TEST_F(StaticFileFilterPrecompressedTest, GzipSidecarUsedWhenBrotliNotAccepted) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "gzip");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Content-Encoding"), "gzip");
    EXPECT_EQ(response.body, "gzip-body");
    EXPECT_EQ(response.header("Content-Length"), to_string(response.body.size()));
}

TEST_F(StaticFileFilterPrecompressedTest, HigherGzipQualityWins) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "br;q=0.2, gzip;q=0.9");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Content-Encoding"), "gzip");
    EXPECT_EQ(response.body, "gzip-body");
}

TEST_F(StaticFileFilterPrecompressedTest, StarAcceptsBrotliSidecar) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "*");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Content-Encoding"), "br");
    EXPECT_EQ(response.body, "brotli-body");
}

TEST_F(StaticFileFilterPrecompressedTest, IdentityFallbackStillVaries) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "identity");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_TRUE(response.header("Content-Encoding").empty());
    EXPECT_EQ(response.body, "original-body");
    EXPECT_EQ(response.header("Vary"), "Accept-Encoding");
}

TEST_F(StaticFileFilterPrecompressedTest, MissingRequestedSidecarFallsBackToIdentity) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/br-only.js");
    request.set_header("Accept-Encoding", "gzip");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_TRUE(response.header("Content-Encoding").empty());
    EXPECT_EQ(response.body, "original-br-only");
    EXPECT_EQ(response.header("Vary"), "Accept-Encoding");
}

TEST_F(StaticFileFilterPrecompressedTest, NoSidecarDoesNotSetVary) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/plain.css");
    request.set_header("Accept-Encoding", "br, gzip");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_TRUE(response.header("Content-Encoding").empty());
    EXPECT_EQ(response.body, "css-body");
    EXPECT_EQ(response.header("Vary"), "");
}

TEST_F(StaticFileFilterPrecompressedTest, RangeRequestUsesIdentityRepresentation) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "br");
    request.set_header("Range", "bytes=0-3");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_TRUE(response.header("Content-Encoding").empty());
    EXPECT_EQ(static_cast<uint16_t>(response.status), 206u);
    EXPECT_EQ(response.body, "orig");
    EXPECT_EQ(response.header("Content-Range"), "bytes 0-3/13");
}

TEST_F(StaticFileFilterPrecompressedTest, HeadRequestSelectsSidecarHeaders) {
    static_file_filter filter(root_.to_string());
    auto request = make_file_request("/app.js");
    request.method = http_method::HEAD();
    request.set_header("Accept-Encoding", "br");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Content-Encoding"), "br");
    EXPECT_EQ(response.header("Content-Length"), to_string(response.body.size()));
    EXPECT_EQ(response.body, "brotli-body");
}

TEST_F(StaticFileFilterPrecompressedTest, CanDisablePrecompressedSidecars) {
    static_file_filter filter(root_.to_string());
    EXPECT_TRUE(filter.is_precompressed_enabled());
    filter.set_enable_precompressed(false);
    EXPECT_FALSE(filter.is_precompressed_enabled());

    auto request = make_file_request("/app.js");
    request.set_header("Accept-Encoding", "br, gzip");

    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_TRUE(response.header("Content-Encoding").empty());
    EXPECT_EQ(response.body, "original-body");
    EXPECT_EQ(response.header("Vary"), "");
}

TEST(HttpFilterChainExtra, NullFiltersAndReferenceOwnership) {
    http_filter_chain chain;
    chain.add_filter(unique_ptr<http_filter>{});
    chain.add_filter_ref(nullptr);
    EXPECT_TRUE(chain.empty());

    TestTrackingFilter local;
    chain.add_filter_ref(&local);
    EXPECT_EQ(chain.size(), 1u);
    http_request req;
    http_response resp;
    EXPECT_TRUE(chain.execute_pre_filters(req, resp));
    EXPECT_TRUE(local.pre_called);
    chain.clear();
    EXPECT_TRUE(chain.empty());
    chain.clear();
    EXPECT_TRUE(local.pre_filter(req, resp));
}

TEST(HttpFilterChainExtra, UnknownExceptionHandlerReceivesValueException) {
    http_filter_chain chain;
    int handler_calls = 0;
    chain.set_exception_handler([&](http_request&, http_response& resp, const exception& e) {
        ++handler_calls;
        resp.status = http_status::bad_request;
        resp.status_message = "Bad Request";
        resp.body = e.what();
    });
    chain.add_filter(make_unique<unknown_pre_filter>());

    http_request req;
    http_response resp;
    EXPECT_FALSE(chain.execute_pre_filters(req, resp));
    EXPECT_EQ(handler_calls, 1);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 400u);
    EXPECT_FALSE(resp.body.empty());
}

TEST(HttpFilterChainExtra, KnownPreFilterExceptionUsesHandler) {
    http_filter_chain chain;
    int handler_calls = 0;
    chain.set_exception_handler([&](http_request&, http_response& resp, const exception& e) {
        ++handler_calls;
        resp.status = http_status::bad_request;
        resp.body = e.what();
    });
    chain.add_filter(make_unique<throwing_pre_filter>());
    http_request req;
    http_response resp;
    EXPECT_FALSE(chain.execute_pre_filters(req, resp));
    EXPECT_EQ(handler_calls, 1);
    EXPECT_EQ(resp.body, "pre-filter boom");
}

TEST(HttpFilterChainExtra, PostFilterKnownExceptionHandlerAndContinue) {
    http_filter_chain chain;
    vector<int> post_order;
    int handler_calls = 0;
    chain.set_exception_handler([&](http_request&, http_response& resp, const exception& e) {
        ++handler_calls;
        resp.set_header("X-Error", e.what());
    });
    chain.add_filter(make_unique<recording_filter>(1, true, nullptr, &post_order));
    chain.add_filter(make_unique<throwing_post_filter>());
    chain.add_filter(make_unique<recording_filter>(2, true, nullptr, &post_order));

    http_request req;
    http_response resp;
    chain.execute_post_filters(req, resp);
    EXPECT_EQ(handler_calls, 1);
    EXPECT_EQ(resp.header("X-Error"), "post boom");
    ASSERT_EQ(post_order.size(), 2u);
    EXPECT_EQ(post_order[0], 2);
    EXPECT_EQ(post_order[1], 1);
}

TEST(HttpFilterChainExtra, DoFilterKnownExceptionHandlerAndContinue) {
    http_filter_chain chain;
    int handler_calls = 0;
    chain.set_exception_handler([&](http_request&, http_response& resp, const exception&) {
        ++handler_calls;
        resp.status = http_status::bad_gateway;
    });
    chain.add_filter(make_unique<throwing_do_filter>());
    chain.add_filter(make_unique<header_do_filter>());

    http_request req;
    http_response resp;
    chain.execute_filters(req, resp);
    EXPECT_EQ(handler_calls, 1);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 502u);
    EXPECT_EQ(resp.header("X-Do-After"), "ran");
}

TEST(HttpFilterChainExtra, KnownExceptionsWithoutHandlerBecome500) {
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<throwing_pre_filter>());
        http_request req;
        http_response resp;
        EXPECT_FALSE(chain.execute_pre_filters(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
        EXPECT_EQ(resp.status_message, "Internal Server Error");
        EXPECT_EQ(resp.body, "Internal Server Error");
        EXPECT_EQ(resp.header("Content-Type"), "text/plain");
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<throwing_post_filter>());
        http_request req;
        http_response resp;
        chain.execute_post_filters(req, resp);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<throwing_do_filter>());
        http_request req;
        http_response resp;
        chain.execute_filters(req, resp);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
}

TEST(HttpFilterChainExtra, UnknownExceptionsBecome500AndRunHandler) {
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<unknown_pre_filter>());
        http_request req;
        http_response resp;
        EXPECT_FALSE(chain.execute_pre_filters(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
        EXPECT_EQ(resp.body, "Internal Server Error");
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<unknown_post_filter>());
        http_request req;
        http_response resp;
        chain.execute_post_filters(req, resp);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<unknown_do_filter>());
        http_request req;
        http_response resp;
        chain.execute_filters(req, resp);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
    {
        http_filter_chain chain;
        int handler_calls = 0;
        chain.set_exception_handler([&](http_request&, http_response& resp, const exception&) {
            ++handler_calls;
            resp.body = "handled unknown";
        });
        chain.add_filter(make_unique<unknown_pre_filter>());
        http_request req;
        http_response resp;
        EXPECT_FALSE(chain.execute_pre_filters(req, resp));
        EXPECT_EQ(handler_calls, 1);
        EXPECT_EQ(resp.body, "handled unknown");
    }
    {
        http_filter_chain chain;
        chain.set_exception_handler([](http_request&, http_response&, const exception&) {
            NEFORCE_THROW_EXCEPTION(value_exception("handler failed"));
        });
        chain.add_filter(make_unique<unknown_post_filter>());
        http_request req;
        http_response resp;
        chain.execute_post_filters(req, resp);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
        EXPECT_EQ(resp.body, "Internal Server Error");
    }
}

TEST(HttpFilterChainExtra, AsyncPreFiltersMigrateState) {
    http_filter_chain chain;
    vector<int> pre_order;
    auto async = make_unique<async_pre_modify_filter>();
    auto* async_ptr = async.get();
    chain.add_filter(move(async));
    chain.add_filter(make_unique<recording_filter>(5, true, &pre_order, nullptr));

    http_request req;
    http_response resp;
    http_context ctx;
    bool called = false;
    bool result = false;
    chain.execute_pre_filters_async(req, resp, ctx, [&](bool ok) {
        called = true;
        result = ok;
    });
    EXPECT_TRUE(called);
    EXPECT_TRUE(result);
    EXPECT_EQ(resp.header("X-Async-Pre"), "yes");
    ASSERT_EQ(pre_order.size(), 1u);
    EXPECT_EQ(pre_order[0], 5);

    async_ptr->allow = false;
    pre_order.clear();
    called = false;
    result = true;
    http_response denied_resp;
    chain.execute_pre_filters_async(req, denied_resp, ctx, [&](bool ok) {
        called = true;
        result = ok;
    });
    EXPECT_TRUE(called);
    EXPECT_FALSE(result);
    EXPECT_EQ(denied_resp.header("X-Async-Pre"), "yes");
    EXPECT_TRUE(pre_order.empty());
}

TEST(HttpFilterChainExtra, AsyncPreFiltersHandleSyncDenyAndExceptions) {
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<deny_pre_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        bool called = false;
        bool result = true;
        chain.execute_pre_filters_async(req, resp, ctx, [&](bool ok) {
            called = true;
            result = ok;
        });
        EXPECT_TRUE(called);
        EXPECT_FALSE(result);
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<throwing_pre_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        bool called = false;
        bool result = true;
        chain.execute_pre_filters_async(req, resp, ctx, [&](bool ok) {
            called = true;
            result = ok;
        });
        EXPECT_TRUE(called);
        EXPECT_FALSE(result);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
    {
        http_filter_chain chain;
        chain.set_exception_handler([](http_request&, http_response& resp, const exception& e) {
            resp.status = http_status::bad_request;
            resp.body = e.what();
        });
        chain.add_filter(make_unique<throwing_pre_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        bool called = false;
        chain.execute_pre_filters_async(req, resp, ctx, [&](bool) { called = true; });
        EXPECT_TRUE(called);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 400u);
        EXPECT_EQ(resp.body, "pre-filter boom");
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<async_pre_throwing_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        bool called = false;
        bool result = true;
        chain.execute_pre_filters_async(req, resp, ctx, [&](bool ok) {
            called = true;
            result = ok;
        });
        EXPECT_TRUE(called);
        EXPECT_FALSE(result);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
    {
        http_filter_chain chain;
        int handler_calls = 0;
        chain.set_exception_handler([&](http_request&, http_response& resp, const exception&) {
            ++handler_calls;
            resp.status = http_status::bad_gateway;
        });
        chain.add_filter(make_unique<async_pre_unknown_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        bool called = false;
        bool result = true;
        chain.execute_pre_filters_async(req, resp, ctx, [&](bool ok) {
            called = true;
            result = ok;
        });
        EXPECT_TRUE(called);
        EXPECT_FALSE(result);
        EXPECT_EQ(handler_calls, 1);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 502u);
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<async_pre_unknown_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        bool called = false;
        chain.execute_pre_filters_async(req, resp, ctx, [&](bool) { called = true; });
        EXPECT_TRUE(called);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
}

TEST(HttpFilterChainExtra, AsyncPostFiltersRunInReverseAndMigrateState) {
    http_filter_chain chain;
    chain.add_filter(make_unique<async_post_modify_filter>());
    vector<int> order;
    chain.add_filter(make_unique<recording_async_filter>(1, &order));
    chain.add_filter(make_unique<recording_async_filter>(2, &order));

    http_request req;
    http_response resp;
    http_context ctx;
    int calls = 0;
    chain.execute_post_filters_async(req, resp, ctx, [&] { ++calls; });
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(resp.header("X-Async-Post"), "yes");
    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], 2);
    EXPECT_EQ(order[1], 1);

    int empty_calls = 0;
    http_filter_chain empty_chain;
    empty_chain.execute_post_filters_async(req, resp, ctx, [&] { ++empty_calls; });
    EXPECT_EQ(empty_calls, 1);
}

TEST(HttpFilterChainExtra, AsyncPostFiltersHandleExceptionsAndDuplicates) {
    {
        http_filter_chain chain;
        int handler_calls = 0;
        chain.set_exception_handler([&](http_request&, http_response& resp, const exception& e) {
            ++handler_calls;
            resp.set_header("X-Error", e.what());
        });
        vector<int> order;
        chain.add_filter(make_unique<recording_async_filter>(1, &order));
        chain.add_filter(make_unique<throwing_post_filter>());
        chain.add_filter(make_unique<async_post_throwing_filter>());
        chain.add_filter(make_unique<recording_async_filter>(2, &order));

        http_request req;
        http_response resp;
        http_context ctx;
        int calls = 0;
        chain.execute_post_filters_async(req, resp, ctx, [&] { ++calls; });
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(handler_calls, 2);
        ASSERT_EQ(order.size(), 2u);
        EXPECT_EQ(order[0], 2);
        EXPECT_EQ(order[1], 1);
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<unknown_post_filter>());
        chain.add_filter(make_unique<async_post_unknown_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        int calls = 0;
        chain.execute_post_filters_async(req, resp, ctx, [&] { ++calls; });
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
    }
    {
        http_filter_chain chain;
        int handler_calls = 0;
        chain.set_exception_handler([&](http_request&, http_response& resp, const exception&) {
            ++handler_calls;
            resp.status = http_status::bad_gateway;
        });
        chain.add_filter(make_unique<unknown_post_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        int calls = 0;
        chain.execute_post_filters_async(req, resp, ctx, [&] { ++calls; });
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(handler_calls, 1);
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 502u);
    }
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<async_post_duplicate_filter>());
        http_request req;
        http_response resp;
        http_context ctx;
        int calls = 0;
        chain.execute_post_filters_async(req, resp, ctx, [&] { ++calls; });
        EXPECT_EQ(calls, 1);
    }
}

TEST(CorsExtra, PreflightWildcardHeadersAndEmptyRequestedHeaders) {
    {
        cors_filter filter("https://example.com");
        filter.allowed_headers = "*";
        auto request = make_request(http_method::OPTIONS(), "/api");
        request.set_header("Origin", "https://example.com");
        request.set_header("Access-Control-Request-Method", "GET");
        request.set_header("Access-Control-Request-Headers", "X-Anything, X-Other");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 204u);
        EXPECT_EQ(response.header("Access-Control-Allow-Headers"), "*");
        EXPECT_FALSE(response.header("Access-Control-Max-Age").empty());
        EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "https://example.com");
    }
    {
        cors_filter filter("https://example.com");
        auto request = make_request(http_method::OPTIONS(), "/api");
        request.set_header("Origin", "https://example.com");
        request.set_header("Access-Control-Request-Method", "GET");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 204u);
        EXPECT_EQ(response.header("Access-Control-Allow-Headers"), filter.allowed_headers);
    }
}

TEST(CorsExtra, PreflightAllowsTrailingCommaHeaderList) {
    cors_filter filter("https://example.com");
    auto request = make_request(http_method::OPTIONS(), "/api");
    request.set_header("Origin", "https://example.com");
    request.set_header("Access-Control-Request-Method", "GET");
    request.set_header("Access-Control-Request-Headers", "Content-Type,");
    http_response response;
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 204u);
}

TEST(CorsExtra, RejectedPreflightClearsCorsHeadersCaseInsensitively) {
    cors_filter filter("https://example.com");
    auto request = make_request(http_method::OPTIONS(), "/api");
    request.set_header("Origin", "https://example.com");
    request.set_header("Access-Control-Request-Method", "BREW");
    http_response response;
    response.set_header("Access-Control-Allow-Origin", "https://old.example");
    response.set_header("access-control-max-age", "10");
    response.set_header("Access-Control-Allow-Credentials", "true");
    response.set_header("X-Other", "keep");

    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 403u);
    EXPECT_TRUE(response.header("Access-Control-Allow-Origin").empty());
    EXPECT_TRUE(response.header("access-control-max-age").empty());
    EXPECT_TRUE(response.header("Access-Control-Allow-Credentials").empty());
    EXPECT_EQ(response.header("X-Other"), "keep");
}

TEST(CorsExtra, NonPreflightOptionsAndNonOptionsWithRequestMethod) {
    {
        cors_filter filter("https://example.com");
        auto request = make_request(http_method::OPTIONS(), "/api");
        request.set_header("Origin", "https://example.com");
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "https://example.com");
        EXPECT_TRUE(response.header("Access-Control-Allow-Methods").empty());
    }
    {
        cors_filter filter("https://example.com");
        auto request = make_request(http_method::GET(), "/api");
        request.set_header("Origin", "https://example.com");
        request.set_header("Access-Control-Request-Method", "DELETE");
        http_response response;
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "https://example.com");
        EXPECT_TRUE(response.header("Access-Control-Allow-Methods").empty());
    }
}

TEST(CorsExtra, CredentialsDisabledOmitsHeader) {
    cors_filter filter("https://example.com");
    filter.allow_credentials = false;
    auto request = make_request(http_method::GET(), "/api");
    request.set_header("Origin", "https://example.com");
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));
    EXPECT_EQ(response.header("Access-Control-Allow-Origin"), "https://example.com");
    EXPECT_TRUE(response.header("Access-Control-Allow-Credentials").empty());
}

TEST(LoggingFilterExtra, PreFilterLogsQueryHeadersAndTruncatedBody) {
    logging_filter filter;
    filter.log_headers = true;
    filter.log_body = true;
    filter.max_body_log_size = byte_size{4};
    http_request req;
    req.query = "page=2";
    req.set_header("X-Custom", "value");
    req.body = "0123456789";
    http_response res;
    EXPECT_TRUE(filter.pre_filter(req, res));
    EXPECT_EQ(filter.name(), "logging_filter");

    http_request short_req;
    short_req.body = "abc";
    EXPECT_TRUE(filter.pre_filter(short_req, res));
}

TEST(LoggingFilterExtra, PostFilterCoversHeadersTruncationAndEmptyMessage) {
    logging_filter filter;
    filter.log_headers = true;
    filter.log_body = true;
    filter.max_body_log_size = byte_size{4};
    http_request req;
    http_response res;
    res.status_message.clear();
    res.set_header("X-Resp", "1");
    res.body = "0123456789";
    filter.post_filter(req, res);

    res.status_message = "OK";
    res.body.clear();
    filter.post_filter(req, res);
}

TEST(AuthFilterExtra, IncludedPathsExclusionsAndName) {
    authentication_filter filter([](const http_request& req) { return req.path == "/admin/ok"; });
    EXPECT_EQ(filter.name(), "authentication_filter");
    filter.add_included_path("/admin");
    filter.add_excluded_path("/admin/public");

    http_request req;
    http_response resp;
    req.path = "/public/home";
    EXPECT_TRUE(filter.pre_filter(req, resp));
    req.path = "/admin/public/doc";
    EXPECT_FALSE(filter.pre_filter(req, resp));
    req.path = "/admin/secret";
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 401u);
    req.path = "/admin/ok";
    EXPECT_TRUE(filter.pre_filter(req, resp));

    filter.clear_included_paths();
    req.path = "/admin/public/doc";
    EXPECT_TRUE(filter.pre_filter(req, resp));
    filter.clear_excluded_paths();
    req.path = "/any";
    EXPECT_FALSE(filter.pre_filter(req, resp));

    authentication_filter default_filter;
    EXPECT_EQ(default_filter.name(), "authentication_filter");
    filter.set_auth_validator([](const http_request&) { return true; });
    EXPECT_TRUE(filter.pre_filter(req, resp));
}

TEST(AuthFilterExtra, ValidatorExceptionPropagatesToChain) {
    http_router router;
    auto filter = make_unique<authentication_filter>(
            [](const http_request&) -> bool { NEFORCE_THROW_EXCEPTION(value_exception("validator failed")); });
    router.use(move(filter));
    auto request = make_request(http_method::GET(), "/private");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
}

class StaticFileFilterCoverageTest : public ::testing::Test {
protected:
    void SetUp() override {
        root_ = path::temp_directory_path() / path("nexusforce_static_coverage_test");
        if (root_.exists()) {
            filesystem::remove_all(root_);
        }
        filesystem::create_directories(root_);
        filesystem::create_and_write(root_ / path("index.html"), string("<html>home</html>"));
        filesystem::create_and_write(root_ / path("data.txt"), string("0123456789"));
        filesystem::create_and_write(root_ / path("image.png"), string("PNGDATA"));
        string binary;
        binary += 'B';
        binary += '\0';
        binary += 'X';
        filesystem::create_and_write(root_ / path("blob.png"), binary);
        filesystem::create_and_write(root_ / path("app.js"), string("original-code"));
        filesystem::create_and_write(root_ / path("app.js.br"), string("brotli-content-body-0123456789abcdef"));
        filesystem::create_and_write(root_ / path("app.js.gz"), string("gzip-body"));
    }

    void TearDown() override {
        if (root_.exists()) {
            filesystem::remove_all(root_);
        }
    }

    static http_request make_request_for(const string& file_path, const http_method& method = http_method::GET()) {
        http_request request;
        request.method = method;
        request.path = file_path;
        return request;
    }

    path root_;
};

TEST_F(StaticFileFilterCoverageTest, ServesTextFileHeadersAndHead) {
    static_file_filter filter(root_.to_string());
    http_request req = make_request_for("/data.txt");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
    EXPECT_EQ(resp.status_message, "OK");
    EXPECT_EQ(resp.body, "0123456789");
    EXPECT_EQ(resp.header("Content-Type"), "text/plain");
    EXPECT_EQ(resp.header("Accept-Ranges"), "bytes");
    EXPECT_EQ(resp.header("Cache-Control"), "public, max-age=3600");

    http_request head = make_request_for("/data.txt", http_method::HEAD());
    http_response head_resp;
    EXPECT_FALSE(filter.pre_filter(head, head_resp));
    EXPECT_EQ(head_resp.body, "0123456789");
    EXPECT_EQ(head_resp.header("Content-Type"), "text/plain");
}

TEST_F(StaticFileFilterCoverageTest, ServesBinaryAndCustomMimeTypes) {
    static_file_filter filter(root_.to_string());
    http_request req = make_request_for("/blob.png");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(resp.header("Content-Type"), "image/png");
    EXPECT_EQ(resp.body.size(), 3u);
    EXPECT_EQ(resp.body[1], '\0');

    filter.add_mime_type("", http_content::JSON_APP());
    filter.add_mime_type(".custom", http_content::JSON_APP());
    auto mime = filter.get_mime_type("/file.custom");
    ASSERT_TRUE(mime.has_value());
    EXPECT_EQ(mime->to_string(), "application/json");
    EXPECT_EQ(filter.get_mime_type("/file.mjs")->to_string(), "application/javascript");
    EXPECT_EQ(filter.get_mime_type("/file.jpeg")->to_string(), "image/jpeg");
    EXPECT_EQ(filter.get_mime_type("/file.webp")->to_string(), "image/webp");
    EXPECT_EQ(filter.get_mime_type("/file.bmp")->to_string(), "image/bmp");
    EXPECT_EQ(filter.get_mime_type("/file.xml")->to_string(), "text/xml");
    EXPECT_EQ(filter.get_mime_type("/file.htm")->to_string(), "text/html");
}

TEST_F(StaticFileFilterCoverageTest, RangeSingleMultipartAndErrors) {
    static_file_filter filter(root_.to_string());
    {
        http_request req = make_request_for("/data.txt");
        req.set_header("Range", "bytes=2-4");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 206u);
        EXPECT_EQ(resp.status_message, "Partial Content");
        EXPECT_EQ(resp.body, "234");
        EXPECT_EQ(resp.header("Content-Range"), "bytes 2-4/10");
    }
    {
        http_request req = make_request_for("/data.txt");
        req.set_header("Range", "bytes=0-1,5-6");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 206u);
        EXPECT_EQ(resp.status_message, "Partial Content");
        EXPECT_TRUE(resp.header("Content-Type").starts_with("multipart/byteranges; boundary="));
        EXPECT_TRUE(resp.body.contains("Content-Range: bytes 0-1/10"));
        EXPECT_TRUE(resp.body.contains("Content-Range: bytes 5-6/10"));
        EXPECT_TRUE(resp.body.starts_with("--NEXUSFORCE_"));
        EXPECT_TRUE(resp.body.ends_with("--\r\n"));
    }
    {
        http_request req = make_request_for("/data.txt");
        req.set_header("Range", "bytes=abc");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
        EXPECT_EQ(resp.status_message, "OK");
        EXPECT_EQ(resp.body, "0123456789");
    }
    {
        http_request req = make_request_for("/data.txt");
        req.set_header("Range", "bytes=100-200");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 416u);
        EXPECT_EQ(resp.status_message, "Range Not Satisfiable");
        EXPECT_EQ(resp.header("Content-Range"), "bytes */10");
        EXPECT_TRUE(resp.body.empty());
    }
    {
        http_request req = make_request_for("/data.txt");
        req.set_header("Range", "bytes=2-4");
        req.set_header("If-Range", "\"etag\"");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
        EXPECT_EQ(resp.body, "0123456789");
    }
}

TEST_F(StaticFileFilterCoverageTest, RangeAndCacheCanBeDisabled) {
    static_file_filter filter(root_.to_string());
    filter.set_enable_range(false);
    filter.set_enable_cache(false);
    http_request req = make_request_for("/data.txt");
    req.set_header("Range", "bytes=2-4");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
    EXPECT_TRUE(resp.header("Accept-Ranges").empty());
    EXPECT_TRUE(resp.header("Cache-Control").empty());
    EXPECT_EQ(resp.body, "0123456789");
}

TEST_F(StaticFileFilterCoverageTest, FileTooLargeAndUnsafePathAreRejected) {
    {
        static_file_filter filter(root_.to_string());
        filter.set_max_file_size(byte_size{4});
        http_request req = make_request_for("/data.txt");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 413u);
        EXPECT_EQ(resp.status_message, "Payload Too Large");
        EXPECT_EQ(resp.body, "File too large");
    }
    {
        static_file_filter filter(root_.to_string());
        http_request req = make_request_for("/../secret");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 403u);
        EXPECT_EQ(resp.status_message, "Forbidden");
        EXPECT_EQ(resp.body, "Access denied");
    }
    {
        static_file_filter filter(root_.to_string());
        http_request req = make_request_for("/%2e%2e/secret");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(static_cast<uint16_t>(resp.status), 403u);
    }
}

TEST_F(StaticFileFilterCoverageTest, SpaFallbackAndExclusions) {
    static_file_filter filter(root_.to_string());
    EXPECT_FALSE(filter.is_spa_fallback_enabled());
    filter.set_spa_fallback("index.html");
    EXPECT_TRUE(filter.is_spa_fallback_enabled());
    EXPECT_EQ(filter.spa_fallback(), "index.html");

    http_request req = make_request_for("/dashboard");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
    EXPECT_EQ(resp.body, "<html>home</html>");
    EXPECT_EQ(resp.header("Content-Type"), "text/html");

    http_request missing_asset = make_request_for("/missing.js");
    http_response asset_resp;
    EXPECT_FALSE(filter.pre_filter(missing_asset, asset_resp));
    EXPECT_EQ(asset_resp.body, "<html>home</html>");

    filter.add_spa_exclude_path("");
    filter.add_spa_exclude_path("/api");
    http_request excluded = make_request_for("/api/users");
    http_response excluded_resp;
    EXPECT_TRUE(filter.pre_filter(excluded, excluded_resp));
    EXPECT_TRUE(excluded_resp.body.empty());

    filter.set_spa_fallback("");
    EXPECT_FALSE(filter.is_spa_fallback_enabled());
    EXPECT_TRUE(filter.spa_fallback().empty());
    http_response disabled_resp;
    EXPECT_TRUE(filter.pre_filter(req, disabled_resp));
    EXPECT_TRUE(disabled_resp.body.empty());

    filter.set_spa_fallback("index.unknown");
    http_response unknown_resp;
    EXPECT_TRUE(filter.pre_filter(req, unknown_resp));
}

TEST_F(StaticFileFilterCoverageTest, PrecompressedQualityParsingEdges) {
    static_file_filter filter(root_.to_string());
    const char* identity_cases[] = {"gzip;q=abc", "gzip;q=1.5", "br;q=0, gzip;q=0", ""};
    for (const char* accept: identity_cases) {
        http_request req = make_request_for("/app.js");
        if (accept[0] != '\0') {
            req.set_header("Accept-Encoding", string(accept));
        }
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_TRUE(resp.header("Content-Encoding").empty()) << accept;
        EXPECT_EQ(resp.body, "original-code") << accept;
        EXPECT_EQ(resp.header("Vary"), "Accept-Encoding");
        EXPECT_EQ(resp.header("Cache-Control"), "public, max-age=3600");
    }
    {
        http_request req = make_request_for("/app.js");
        req.set_header("Accept-Encoding", "gzip;x=y");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
        EXPECT_EQ(resp.body, "gzip-body");
    }
    {
        http_request req = make_request_for("/app.js");
        req.set_header("Accept-Encoding", "br;q=0.5, gzip;q=0.5");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(resp.header("Content-Encoding"), "br");
        EXPECT_EQ(resp.body, "brotli-content-body-0123456789abcdef");
    }
    {
        http_request req = make_request_for("/app.js");
        req.set_header("Accept-Encoding", "br;q=abc, gzip");
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
    }
}

TEST_F(StaticFileFilterCoverageTest, PrecompressedCandidateSizeLimitFallsBackToIdentity) {
    static_file_filter filter(root_.to_string());
    filter.set_max_file_size(byte_size{20});
    http_request req = make_request_for("/app.js");
    req.set_header("Accept-Encoding", "br");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_TRUE(resp.header("Content-Encoding").empty());
    EXPECT_EQ(resp.body, "original-code");
    EXPECT_EQ(resp.header("Vary"), "Accept-Encoding");
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 200u);
}

TEST_F(StaticFileFilterCoverageTest, PrecompressedDisablesCacheHeader) {
    static_file_filter filter(root_.to_string());
    filter.set_enable_cache(false);
    http_request req = make_request_for("/app.js");
    req.set_header("Accept-Encoding", "gzip");
    http_response resp;
    EXPECT_FALSE(filter.pre_filter(req, resp));
    EXPECT_EQ(resp.header("Content-Encoding"), "gzip");
    EXPECT_TRUE(resp.header("Cache-Control").empty());
}

TEST(RequestValidatorExtra, NegativeIntegerAndMalformedNumbers) {
    request_validator validator;
    validator.add_field(query_field("n", request_field_type::integer));
    auto request = make_request(http_method::GET(), "/api", "n=-42");
    const auto result = validator.validate(request);
    EXPECT_TRUE(result.valid);
    EXPECT_EQ(result.values.at("n"), "-42");

    for (const char* bad: {"n=12abc", "n=", "n=-", "n=--1"}) {
        auto bad_request = make_request(http_method::GET(), "/api", bad);
        const auto bad_result = validator.validate(bad_request);
        EXPECT_FALSE(bad_result.valid) << bad;
    }
}

TEST(RequestValidatorExtra, NumberAndBooleanQueryParsing) {
    request_validator validator;
    validator.add_field(query_field("ratio", request_field_type::number));
    validator.add_field(query_field("flag", request_field_type::boolean));

    auto request = make_request(http_method::GET(), "/api", "ratio=1.5&flag=TRUE");
    const auto result = validator.validate(request);
    EXPECT_TRUE(result.valid);
    EXPECT_EQ(result.values.at("ratio"), "1.5");
    EXPECT_EQ(result.values.at("flag"), "true");

    auto false_request = make_request(http_method::GET(), "/api", "ratio=-0.25&flag=False");
    const auto false_result = validator.validate(false_request);
    EXPECT_TRUE(false_result.valid);
    EXPECT_EQ(false_result.values.at("flag"), "false");

    for (const char* bad: {"ratio=abc&flag=true", "ratio=1.5x&flag=true", "ratio=1.5&flag=yes"}) {
        auto bad_request = make_request(http_method::GET(), "/api", bad);
        const auto bad_result = validator.validate(bad_request);
        EXPECT_FALSE(bad_result.valid) << bad;
    }
}

TEST(RequestValidatorExtra, JsonBodyTypesNullsAndDefaults) {
    request_validator validator;
    request_field_schema name_field = body_field("name", request_field_type::string);
    name_field.required = true;
    request_field_schema count_field = body_field("count", request_field_type::integer);
    request_field_schema ratio_field = body_field("ratio", request_field_type::number);
    request_field_schema flag_field = body_field("flag", request_field_type::boolean);
    request_field_schema default_field = body_field("mode", request_field_type::string);
    default_field.default_value = "standard";
    validator.set_schema({name_field, count_field, ratio_field, flag_field, default_field});

    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":"demo","count":3.0,"ratio":1.5,"flag":true})";
        const auto result = validator.validate(request);
        EXPECT_TRUE(result.valid);
        EXPECT_EQ(result.values.at("name"), "demo");
        EXPECT_EQ(result.values.at("count"), "3");
        EXPECT_EQ(result.values.at("ratio"), "1.5");
        EXPECT_EQ(result.values.at("flag"), "true");
        EXPECT_EQ(result.values.at("mode"), "standard");
        EXPECT_FALSE(request.has_header("mode"));
        EXPECT_TRUE(request.parameters.empty());
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":null})";
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
        bool found_name_required = false;
        for (const auto& error: result.errors) {
            if (error.field == "body.name" && error.code == "required") {
                found_name_required = true;
            }
        }
        EXPECT_TRUE(found_name_required);
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":1})";
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
        EXPECT_EQ(result.errors[0].field, "body.name");
        EXPECT_EQ(result.errors[0].code, "type");
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":"ok","count":1.5})";
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":"ok","count":1e20})";
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":"ok","ratio":"nan"})";
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":"ok","flag":1})";
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
        EXPECT_EQ(result.errors[0].field, "body.flag");
    }
    {
        auto request = make_request(http_method::POST(), "/api");
        request.body = R"({"name":"ok","count":-2,"ratio":2})";
        const auto result = validator.validate(request);
        EXPECT_TRUE(result.valid);
        EXPECT_EQ(result.values.at("count"), "-2");
        EXPECT_EQ(result.values.at("ratio"), "2");
    }
}

TEST(RequestValidatorExtra, HeaderDefaultsAndPrepopulatedParameters) {
    {
        request_validator validator;
        request_field_schema header = header_field("X-Mode", request_field_type::string);
        header.default_value = "fast";
        validator.add_field(header);
        auto request = make_request(http_method::GET(), "/api");
        const auto result = validator.validate(request);
        EXPECT_TRUE(result.valid);
        EXPECT_EQ(result.values.at("X-Mode"), "fast");
        EXPECT_EQ(request.header("X-Mode"), "fast");
    }
    {
        request_validator validator;
        request_field_schema field = query_field("page", request_field_type::integer);
        field.required = true;
        validator.add_field(field);
        auto request = make_request(http_method::GET(), "/api", "ignored=1");
        request.set_parameter("page", "7");
        const auto result = validator.validate(request);
        EXPECT_TRUE(result.valid);
        EXPECT_EQ(result.values.at("page"), "7");
        EXPECT_EQ(request.parameter("ignored"), "");
    }
    {
        request_validator validator;
        request_field_schema field = query_field("page", request_field_type::integer);
        field.required = true;
        validator.add_field(field);
        auto request = make_request(http_method::GET(), "/api");
        const auto result = validator.validate(request);
        EXPECT_FALSE(result.valid);
        EXPECT_EQ(result.errors[0].code, "required");
        EXPECT_EQ(validator.name(), "request_validator");
    }
}

TEST(HttpFilterExtra, BuiltinFilterNamesAndDefaultHooks) {
    struct default_named_filter final : http_filter {
        void do_filter(http_request&, http_response&) override {}
    };

    http_request request;
    http_response response;
    default_named_filter default_filter;
    EXPECT_EQ(default_filter.name(), "http_filter");
    default_filter.do_filter(request, response);

    cors_filter cors;
    EXPECT_EQ(cors.name(), "cors_filter");
    cors.do_filter(request, response);

    logging_filter logging;
    EXPECT_EQ(logging.name(), "logging_filter");
    logging.do_filter(request, response);

    static_file_filter static_filter("/tmp");
    EXPECT_EQ(static_filter.name(), "static_file_filter");
    static_filter.do_filter(request, response);

    authentication_filter authentication;
    EXPECT_EQ(authentication.name(), "authentication_filter");
    authentication.do_filter(request, response);
}

TEST(CorsExtra, ExistingVaryDoesNotDuplicateOrigin) {
    {
        cors_filter filter("https://example.com");
        auto request = make_request(http_method::GET(), "/api");
        request.set_header("Origin", "https://example.com");
        http_response response;
        response.set_header("Vary", "Origin");
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("Vary"), "Origin");
    }
    {
        cors_filter filter("https://example.com");
        auto request = make_request(http_method::GET(), "/api");
        request.set_header("Origin", "https://example.com");
        http_response response;
        response.set_header("Vary", "Accept-Encoding, Origin");
        EXPECT_TRUE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("Vary"), "Accept-Encoding, Origin");
    }
}

TEST(StaticFileFilterTest, IsSafePathAcceptsEncodedSafeCharacters) {
    EXPECT_TRUE(static_file_filter::is_safe_path("/a%20b"));
    EXPECT_TRUE(static_file_filter::is_safe_path("/file%2Etxt"));
    EXPECT_TRUE(static_file_filter::is_safe_path("/bad%ZZ"));
    EXPECT_TRUE(static_file_filter::is_safe_path("/"));
}

TEST_F(StaticFileFilterCoverageTest, AcceptEncodingParametersUnknownCodingsAndStarZero) {
    const struct {
        const char* accept;
        const char* encoding;
        const char* body;
    } cases[] = {
            {"gzip;foo=bar;q=0.5;x=y", "gzip", "gzip-body"},
            {"deflate, identity", "", "original-code"},
            {"br;q=0, *", "gzip", "gzip-body"},
            {"br;q=0.5;foo=bar", "br", "brotli-content-body-0123456789abcdef"},
            {"*;q=0", "", "original-code"},
    };
    static_file_filter filter(root_.to_string());
    for (const auto& item: cases) {
        http_request req = make_request_for("/app.js");
        req.set_header("Accept-Encoding", item.accept);
        http_response resp;
        EXPECT_FALSE(filter.pre_filter(req, resp));
        EXPECT_EQ(resp.header("Content-Encoding"), item.encoding);
        EXPECT_EQ(resp.body, item.body);
        EXPECT_EQ(resp.header("Vary"), "Accept-Encoding");
    }
}

TEST(HttpFilterChainExtra, AsyncPreSyncUnknownExceptionBecomes500) {
    struct unknown_sync_pre_filter final : http_filter {
        bool pre_filter(http_request&, http_response&) override { throw 7; }
        void do_filter(http_request&, http_response&) override {}
    };

    http_filter_chain chain;
    chain.add_filter(make_unique<unknown_sync_pre_filter>());
    http_request request;
    http_response response;
    http_context context;
    bool called = false;
    bool result = true;
    chain.execute_pre_filters_async(request, response, context, [&](bool ok) {
        called = true;
        result = ok;
    });
    EXPECT_TRUE(called);
    EXPECT_FALSE(result);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
    EXPECT_EQ(response.status_message, "Internal Server Error");
    EXPECT_EQ(response.body, "Internal Server Error");
}

TEST(LoggingFilterExtra, EmptyBodyPreLogAndDefaultPostHeaders) {
    logging_filter filter;
    filter.log_body = true;
    http_request request;
    request.method = http_method::GET();
    request.path = "/empty";
    http_response response;
    EXPECT_TRUE(filter.pre_filter(request, response));

    logging_filter post_filter;
    post_filter.log_body = true;
    post_filter.max_body_log_size = byte_size{4};
    http_request post_request;
    http_response post_response;
    post_response.status = http_status::ok;
    post_response.status_message.clear();
    post_response.body = "ab";
    post_filter.post_filter(post_request, post_response);
}

TEST(StaticFileFilterTest, RootPathNormalizationAndEncodedDoubleSlash) {
    static_file_filter empty_root("");
    static_file_filter trailing_slash("/tmp/");
    EXPECT_TRUE(empty_root.get_mime_type("/a.txt").has_value());
    EXPECT_TRUE(trailing_slash.get_mime_type("/a.txt").has_value());
    EXPECT_FALSE(static_file_filter::is_safe_path("/a%2f%2fb"));
    EXPECT_FALSE(static_file_filter::is_safe_path("/a%2F%2Fb"));
}

TEST_F(StaticFileFilterCoverageTest, GzipOnlySidecarAndEmptyFile) {
    filesystem::create_and_write(root_ / path("gz-only.js"), string("gz-original"));
    filesystem::create_and_write(root_ / path("gz-only.js.gz"), string("gzip-only-body"));
    filesystem::create_and_write(root_ / path("empty.txt"), string{});
    static_file_filter filter(root_.to_string());
    {
        http_request request = make_request_for("/gz-only.js");
        request.set_header("Accept-Encoding", "gzip");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(response.header("Content-Encoding"), "gzip");
        EXPECT_EQ(response.body, "gzip-only-body");
        EXPECT_EQ(response.header("Vary"), "Accept-Encoding");
        EXPECT_EQ(response.header("Cache-Control"), "public, max-age=3600");
    }
    {
        http_request request = make_request_for("/empty.txt");
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response));
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
        EXPECT_FALSE(response.status_message.empty());
        EXPECT_TRUE(response.body.empty());
        EXPECT_EQ(response.header("Accept-Ranges"), "bytes");
    }
}

TEST_F(StaticFileFilterCoverageTest, ServesJpegBmpAndWebpBinaryFiles) {
    filesystem::create_and_write(root_ / path("photo.jpg"), string("JPEG"));
    filesystem::create_and_write(root_ / path("pixel.bmp"), string("BMP"));
    filesystem::create_and_write(root_ / path("picture.webp"), string("WEBP"));
    static_file_filter filter(root_.to_string());
    const struct {
        const char* path;
        const char* content_type;
        const char* body;
    } cases[] = {{"/photo.jpg", "image/jpeg", "JPEG"},
                 {"/pixel.bmp", "image/bmp", "BMP"},
                 {"/picture.webp", "image/webp", "WEBP"}};
    for (const auto& item: cases) {
        http_request request = make_request_for(item.path);
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response)) << item.path;
        EXPECT_EQ(response.header("Content-Type"), item.content_type) << item.path;
        EXPECT_EQ(response.body, item.body) << item.path;
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200u) << item.path;
    }
}

TEST_F(StaticFileFilterCoverageTest, AcceptEncodingParameterEdges) {
    const struct {
        const char* accept;
        const char* encoding;
        const char* body;
    } cases[] = {
            {"gzip;foo=;", "gzip", "gzip-body"},
            {"gzip;q=", "gzip", "gzip-body"},
            {"gzip;q=-0.5", "", "original-code"},
            {"gzip,,br", "br", "brotli-content-body-0123456789abcdef"},
            {"gzip;q=0.2, *;q=0.5", "br", "brotli-content-body-0123456789abcdef"},
            {"br;q=0.1, gzip;q=0.9, *;q=0.2", "gzip", "gzip-body"},
    };
    static_file_filter filter(root_.to_string());
    for (const auto& item: cases) {
        http_request request = make_request_for("/app.js");
        request.set_header("Accept-Encoding", item.accept);
        http_response response;
        EXPECT_FALSE(filter.pre_filter(request, response)) << item.accept;
        EXPECT_EQ(response.header("Content-Encoding"), item.encoding) << item.accept;
        EXPECT_EQ(response.body, item.body) << item.accept;
    }
}

TEST_F(StaticFileFilterCoverageTest, SpaFallbackMissingFileAndExactExclusion) {
    static_file_filter filter(root_.to_string());
    filter.set_spa_fallback("missing-index.html");
    http_request missing = make_request_for("/dashboard");
    http_response missing_response;
    EXPECT_TRUE(filter.pre_filter(missing, missing_response));
    EXPECT_TRUE(missing_response.body.empty());

    filter.set_spa_fallback("index.html");
    filter.add_spa_exclude_path("/api");
    http_request exact = make_request_for("/api");
    http_response exact_response;
    EXPECT_TRUE(filter.pre_filter(exact, exact_response));
    EXPECT_TRUE(exact_response.body.empty());

    http_request prefixed = make_request_for("/api/users");
    http_response prefixed_response;
    EXPECT_TRUE(filter.pre_filter(prefixed, prefixed_response));
    EXPECT_TRUE(prefixed_response.body.empty());
}

TEST(AuthFilterExtra, PathMatchExactAndPrefixBoundaries) {
    authentication_filter filter([](const http_request&) { return false; });
    filter.add_included_path("/admin");
    http_request request;
    http_response response;
    request.path = "/admin";
    EXPECT_FALSE(filter.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 401u);
    request.path = "/admin/child";
    EXPECT_FALSE(filter.pre_filter(request, response));
    request.path = "/public";
    EXPECT_TRUE(filter.pre_filter(request, response));

    filter.clear_included_paths();
    filter.add_excluded_path("/health");
    request.path = "/health";
    EXPECT_TRUE(filter.pre_filter(request, response));
    request.path = "/healthz";
    EXPECT_TRUE(filter.pre_filter(request, response));
    request.path = "/metrics";
    EXPECT_FALSE(filter.pre_filter(request, response));
}

TEST(HttpFilterChainExtra, AsyncPreCompletedChainIgnoresLateCallbacks) {
    struct next_then_throw_filter final : async_filter {
        void pre_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            next(false);
            NEFORCE_THROW_EXCEPTION(value_exception("after next"));
        }
        void do_filter(http_request&, http_response&) override {}
    };
    struct capture_next_filter final : async_filter {
        function<void(bool)>* captured = nullptr;
        void pre_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            *captured = next;
            NEFORCE_THROW_EXCEPTION(value_exception("capture boom"));
        }
        void do_filter(http_request&, http_response&) override {}
    };
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<next_then_throw_filter>());
        http_request request;
        http_response response;
        http_context context;
        bool called = false;
        bool result = true;
        chain.execute_pre_filters_async(request, response, context, [&](bool ok) {
            called = true;
            result = ok;
        });
        EXPECT_TRUE(called);
        EXPECT_FALSE(result);
    }
    {
        http_filter_chain chain;
        auto filter = make_unique<capture_next_filter>();
        auto* raw = filter.get();
        function<void(bool)> captured_callback;
        raw->captured = &captured_callback;
        chain.add_filter(move(filter));
        http_request request;
        http_response response;
        http_context context;
        bool called = false;
        bool result = true;
        chain.execute_pre_filters_async(request, response, context, [&](bool ok) {
            called = true;
            result = ok;
        });
        EXPECT_TRUE(called);
        EXPECT_FALSE(result);
        ASSERT_TRUE(raw->captured != nullptr);
        captured_callback(true);
        EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
    }
}

TEST(HttpFilterChainExtra, AsyncPostCompletedChainIgnoresLateCallbacks) {
    struct post_next_then_throw_filter final : async_filter {
        void post_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            next(true);
            NEFORCE_THROW_EXCEPTION(value_exception("post after next"));
        }
        void do_filter(http_request&, http_response&) override {}
    };
    struct post_capture_next_filter final : async_filter {
        function<void(bool)>* captured = nullptr;
        void post_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            *captured = next;
            NEFORCE_THROW_EXCEPTION(value_exception("post capture boom"));
        }
        void do_filter(http_request&, http_response&) override {}
    };
    {
        http_filter_chain chain;
        chain.add_filter(make_unique<post_next_then_throw_filter>());
        http_request request;
        http_response response;
        http_context context;
        int calls = 0;
        chain.execute_post_filters_async(request, response, context, [&] { ++calls; });
        EXPECT_EQ(calls, 1);
    }
    {
        http_filter_chain chain;
        auto filter = make_unique<post_capture_next_filter>();
        auto* raw = filter.get();
        function<void(bool)> captured_callback;
        raw->captured = &captured_callback;
        chain.add_filter(move(filter));
        http_request request;
        http_response response;
        http_context context;
        int calls = 0;
        chain.execute_post_filters_async(request, response, context, [&] { ++calls; });
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
        ASSERT_TRUE(raw->captured != nullptr);
        captured_callback(true);
        EXPECT_EQ(calls, 1);
    }
}

TEST(HttpFilterChainExtra, ReferenceFiltersAccumulateAcrossVectorGrowth) {
    http_filter_chain chain;
    TestTrackingFilter first;
    TestTrackingFilter second;
    TestTrackingFilter third;
    chain.add_filter_ref(&first);
    chain.add_filter_ref(&second);
    chain.add_filter_ref(&third);
    EXPECT_EQ(chain.size(), 3u);
    http_request request;
    http_response response;
    EXPECT_TRUE(chain.execute_pre_filters(request, response));
    EXPECT_TRUE(first.pre_called);
    EXPECT_TRUE(second.pre_called);
    EXPECT_TRUE(third.pre_called);
    chain.execute_post_filters(request, response);
    EXPECT_TRUE(first.post_called);
    EXPECT_TRUE(second.post_called);
    EXPECT_TRUE(third.post_called);
    chain.clear();
    EXPECT_TRUE(chain.empty());
}

TEST(RequestValidatorSecurity, PathParametersDoNotSatisfyQueryValidation) {
    request_validator validator;
    auto id = query_field("id", request_field_type::integer);
    id.required = true;
    validator.add_field(move(id));

    http_request request;
    request.parameters["id"] = "42"; // route path parameter with the same name
    EXPECT_FALSE(validator.validate(request).valid);

    request.query = "id=7";
    const auto result = validator.validate(request);
    ASSERT_TRUE(result.valid);
    EXPECT_EQ(result.values.find("id")->second, "7");
}

TEST(RequestValidatorSecurity, DefaultDoesNotOverwritePathParameter) {
    request_validator validator;
    auto limit = query_field("limit", request_field_type::integer);
    limit.default_value = "20";
    validator.add_field(move(limit));

    http_request request;
    request.parameters["limit"] = "route-value";
    const auto result = validator.validate(request);
    EXPECT_TRUE(result.valid);
    EXPECT_EQ(request.parameter("limit"), "route-value");
}

TEST(RequestValidatorSecurity, PatternInputIsLengthBounded) {
    request_validator validator;
    validator.max_pattern_input = 4_B;
    auto code = query_field("code", request_field_type::string);
    code.pattern = "[a-z]+";
    validator.add_field(move(code));

    http_request too_long;
    too_long.query = "code=abcde";
    const auto rejected = validator.validate(too_long);
    ASSERT_FALSE(rejected.valid);
    EXPECT_EQ(rejected.errors[0].code, "max_length");

    http_request ok;
    ok.query = "code=abcd";
    EXPECT_TRUE(validator.validate(ok).valid);
}

TEST(RequestValidatorSecurity, UnsafeQuantifiedPatternsAreRejectedAtRegistration) {
    const string_view patterns[] = {"(a+)+", "(a*)*", "([a-z]+)+", "(a|aa)+", "((a)+)+"};
    for (const auto pattern: patterns) {
        request_validator validator;
        auto field = query_field("q", request_field_type::string);
        field.pattern = string(pattern);
        EXPECT_THROW(validator.add_field(move(field)), http_exception);
    }
    request_validator safe;
    auto field = query_field("q", request_field_type::string);
    field.pattern = "(?:[a-z]{2,4})";
    EXPECT_NO_THROW(safe.add_field(move(field)));
}

TEST(RequestValidatorSecurity, ProblemDetailsReservedExtensionsCannotBeOverridden) {
    request_validator validator;
    auto term = query_field("q", request_field_type::string);
    term.required = true;
    validator.add_field(move(term));
    validator.problem_type = "https://example.com/problems/validation";
    validator.problem_detail = "Invalid request";
    validator.extensions["status"] = "999";
    validator.extensions["traceId"] = "trace-123";

    http_request request = make_request(http_method::GET(), "/search");
    http_response response;
    EXPECT_FALSE(validator.pre_filter(request, response));
    EXPECT_EQ(static_cast<uint16_t>(response.status), 400u);
    EXPECT_EQ(response.header("Content-Type"), "application/problem+json");
    EXPECT_TRUE(response.body.contains("\"type\":\"https://example.com/problems/validation\""));
    EXPECT_TRUE(response.body.contains("\"title\":\"Bad Request\""));
    EXPECT_TRUE(response.body.contains("\"status\":400"));
    EXPECT_TRUE(response.body.contains("\"detail\":\"Invalid request\""));
    EXPECT_TRUE(response.body.contains("\"instance\":\"/search\""));
    EXPECT_TRUE(response.body.contains("\"traceId\":\"trace-123\""));
    EXPECT_FALSE(response.body.contains("\"status\":999"));
    EXPECT_TRUE(response.body.contains("\"errors\""));
}
