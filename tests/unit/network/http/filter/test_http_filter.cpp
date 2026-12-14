#include <NeForce/core/file/file.hpp>
#include <NeForce/core/file/filesystem.hpp>
#include <NeForce/network/http/filter/http_filter.hpp>
#include <NeForce/network/http/filter/request_validator.hpp>
#include <NeForce/network/http/async_filter.hpp>
#include <NeForce/network/http/http_cache.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <gtest/gtest.h>
#include "../../../../helper/http_cache_helpers.hpp"
#include "../../../../helper/http_helpers.hpp"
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
