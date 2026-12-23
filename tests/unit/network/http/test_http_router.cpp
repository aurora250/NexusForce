#include <NeForce/core/time/clocks.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <helper/http_helpers.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;
using neforce::test::make_request;

namespace {
    struct trace_filter final : http_filter {
        string* trace;
        char pre_mark;
        char post_mark;

        trace_filter(string* value, const char pre, const char post) :
        trace(value),
        pre_mark(pre),
        post_mark(post) {}

        bool pre_filter(http_request&, http_response&) override {
            *trace += pre_mark;
            return true;
        }

        void do_filter(http_request&, http_response&) override {}

        void post_filter(http_request&, http_response&) override { *trace += post_mark; }
    };

    struct gate_filter final : http_filter {
        bool* closed;

        explicit gate_filter(bool* value) :
        closed(value) {}

        bool pre_filter(http_request&, http_response& response) override {
            if (*closed) {
                response.status = http_status::forbidden;
                return false;
            }
            return true;
        }

        void do_filter(http_request&, http_response&) override {}

        void post_filter(http_request&, http_response&) override {}
    };

    http_request negotiation_request(const http_method& method, const string& path, const string& accept,
                                     const string& content_type) {
        auto request = make_request(method, path);
        if (!accept.empty()) {
            request.set_header("Accept", accept);
        }
        if (!content_type.empty()) {
            request.set_header("Content-Type", content_type);
        }
        return request;
    }
} // namespace


class HttpRouterTest : public ::testing::Test {
protected:
    http_router router;

    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(HttpRouterTest, StaticRouteMatchesExactPath) {
    bool called = false;
    router.get("/hello", [&](http_request&, http_response& res) {
        called = true;
        res.body = "world";
    });

    http_request req;
    req.method = http_method::GET();
    req.path = "/hello";
    auto resp = router.handle_request(req);
    EXPECT_TRUE(called);
    EXPECT_EQ(resp.body, "world");
}

TEST_F(HttpRouterTest, HandlerWithoutExplicitStatusDefaultsTo200) {
    router.get("/hello", [](http_request&, http_response& res) { res.body = "world"; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/hello";
    auto resp = router.handle_request(req);
    EXPECT_EQ(resp.status, http_status::ok);
    EXPECT_TRUE(resp.to_string().starts_with("HTTP/1.1 200 OK\r\n"));
}

TEST_F(HttpRouterTest, RouteNotFoundReturns404) {
    http_request req;
    req.method = http_method::GET();
    req.path = "/nonexistent";
    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 404u);
}

TEST_F(HttpRouterTest, PathExistsButMethodDiffersReturns405) {
    router.get("/resource", [](http_request&, http_response&) {});

    http_request req;
    req.method = http_method::POST();
    req.path = "/resource";
    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 405u);
}

TEST_F(HttpRouterTest, MethodNotAllowedIncludesAllowHeader) {
    router.get("/resource", [](http_request&, http_response&) {});
    router.put("/resource", [](http_request&, http_response&) {});

    http_request req;
    req.method = http_method::POST();
    req.path = "/resource";
    auto resp = router.handle_request(req);
    ASSERT_EQ(static_cast<uint16_t>(resp.status), 405u);

    const auto allow = resp.header("Allow");
    EXPECT_TRUE(allow.contains("GET"));
    EXPECT_TRUE(allow.contains("PUT"));
    EXPECT_FALSE(allow.contains("POST"));
}

TEST_F(HttpRouterTest, MethodNotAllowedAllowMatchesParameterizedRoute) {
    router.get("/users/:id", [](http_request&, http_response&) {});

    http_request req;
    req.method = http_method::DELETE();
    req.path = "/users/42";
    auto resp = router.handle_request(req);
    ASSERT_EQ(static_cast<uint16_t>(resp.status), 405u);
    EXPECT_EQ(resp.header("Allow"), "GET, HEAD");
}

TEST_F(HttpRouterTest, PathParameterExtraction) {
    string extracted_id;
    router.get("/users/:id", [&](http_request& req, http_response&) { extracted_id = req.parameter("id"); });

    http_request req;
    req.method = http_method::GET();
    req.path = "/users/42";
    router.handle_request(req);
    EXPECT_EQ(extracted_id, "42");
}

TEST_F(HttpRouterTest, AlphaNumericPathParamWithCamelCase) {
    string extracted;
    router.get("/items/:itemId", [&](http_request& req, http_response&) { extracted = req.parameter("itemId"); });

    http_request req;
    req.method = http_method::GET();
    req.path = "/items/abc123";
    router.handle_request(req);
    EXPECT_EQ(extracted, "abc123");
}

TEST_F(HttpRouterTest, CustomNotFoundHandler) {
    router.set_not_found_handler([](http_request&, http_response& res) {
        res.status = http_status::not_found;
        res.body = "Custom 404";
    });

    http_request req;
    req.method = http_method::GET();
    req.path = "/nonexistent";
    auto resp = router.handle_request(req);
    EXPECT_EQ(resp.body, "Custom 404");
}

TEST_F(HttpRouterTest, CustomExceptionHandler) {
    router.get("/error", [](http_request&, http_response&) { throw value_exception("test error"); });

    http_request req;
    req.method = http_method::GET();
    req.path = "/error";
    auto resp = router.handle_request(req);
    EXPECT_EQ(static_cast<uint16_t>(resp.status), 500u);
}

TEST_F(HttpRouterTest, HasRouteChecksExistence) {
    router.get("/api", [](http_request&, http_response&) {});
    EXPECT_TRUE(router.has_route(http_method::GET(), "/api"));
    EXPECT_FALSE(router.has_route(http_method::POST(), "/api"));
    EXPECT_FALSE(router.has_route(http_method::GET(), "/nonexistent"));
}

TEST_F(HttpRouterTest, HasRouteFindsDynamicPath) {
    router.get("/users/:id", [](http_request&, http_response&) {});
    router.get("/files/*", [](http_request&, http_response&) {});
    EXPECT_TRUE(router.has_route(http_method::GET(), "/users/42"));
    EXPECT_TRUE(router.has_route(http_method::GET(), "/files/a/b/c"));
    EXPECT_FALSE(router.has_route(http_method::GET(), "/other/42"));
}

TEST_F(HttpRouterTest, RouteCountReturnsCorrectNumber) {
    EXPECT_EQ(router.route_count(), 0u);
    router.get("/a", [](http_request&, http_response&) {});
    router.get("/b", [](http_request&, http_response&) {});
    EXPECT_EQ(router.route_count(), 2u);
}

TEST_F(HttpRouterTest, AllRoutesRegisterForMultipleMethods) {
    router.all("/universal", [](http_request&, http_response& res) { res.body = "ok"; });

    vector<string> methods = {"GET", "POST", "PUT", "DELETE", "HEAD", "OPTIONS"};
    for (const auto& method: methods) {
        http_request req;
        req.method = http_method(method);
        req.path = "/universal";
        auto resp = router.handle_request(req);
        EXPECT_EQ(resp.body, "ok");
    }
}

TEST_F(HttpRouterTest, ClearRoutesRemovesAll) {
    router.get("/a", [](http_request&, http_response&) {});
    router.post("/b", [](http_request&, http_response&) {});
    router.clear_routes();
    EXPECT_EQ(router.route_count(), 0u);
}

TEST_F(HttpRouterTest, MiddlewareChainIntegration) {
    bool pre_called = false;
    bool post_called = false;

    class TestMiddleware : public http_filter {
    public:
        bool* pre;
        bool* post;
        TestMiddleware(bool* p, bool* po) :
        pre(p),
        post(po) {}
        bool pre_filter(http_request&, http_response&) override {
            *pre = true;
            return true;
        }
        void do_filter(http_request&, http_response&) override {}
        void post_filter(http_request&, http_response&) override { *post = true; }
    };

    router.use(make_unique<TestMiddleware>(&pre_called, &post_called));

    http_request req;
    req.method = http_method::GET();
    req.path = "/";
    router.handle_request(req);
    EXPECT_TRUE(pre_called);
    EXPECT_TRUE(post_called);
}

TEST_F(HttpRouterTest, ExceptionInRouteTriggersHandler) {
    bool exception_handled = false;
    router.set_exception_handler([&](http_request&, http_response&, const exception&) { exception_handled = true; });

    router.get("/crash", [](http_request&, http_response&) { throw value_exception("bang"); });

    http_request req;
    req.method = http_method::GET();
    req.path = "/crash";
    router.handle_request(req);
    EXPECT_TRUE(exception_handled);
}

TEST_F(HttpRouterTest, ExceptionHandlerDoesNotRunPostFilters) {
    bool exception_handled = false;
    bool post_filter_called = false;
    router.set_exception_handler([&](http_request&, http_response&, const exception&) { exception_handled = true; });

    router.get("/crash", [](http_request&, http_response&) { throw value_exception("bang"); });

    struct tracking_filter final : http_filter {
        bool* called;
        explicit tracking_filter(bool* c) :
        called(c) {}
        bool pre_filter(http_request&, http_response&) override { return true; }
        void post_filter(http_request&, http_response&) override { *called = true; }
        void do_filter(http_request&, http_response&) override {}
        string name() const override { return "tracking_filter"; }
    };
    router.use(make_unique<tracking_filter>(&post_filter_called));

    http_request req;
    req.method = http_method::GET();
    req.path = "/crash";
    router.handle_request(req);
    EXPECT_TRUE(exception_handled);
    EXPECT_FALSE(post_filter_called);
}

TEST_F(HttpRouterTest, StrictRoutingOffStripsTrailingSlash) {
    router.strict_routing = false;
    bool called = false;
    router.get("/path", [&](http_request&, http_response&) { called = true; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/path/";
    router.handle_request(req);
    EXPECT_TRUE(called);
}

TEST_F(HttpRouterTest, CaseSensitiveOffUsesInsensitiveMatchForNonRegexRoutes) {
    router.case_sensitive = false;
    bool called = false;
    router.get("/Path:_*", [&](http_request&, http_response&) { called = true; });

    http_request req;
    req.method = http_method::GET();
    req.path = "/path:_*";
    router.handle_request(req);
    EXPECT_TRUE(called);
}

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

TEST(HttpRouteGroup, PrefixIsJoinedForRegisteredRoutes) {
    http_router router;
    string hit;
    auto api = router.group("/api/v1");
    EXPECT_TRUE(api.valid());
    EXPECT_EQ(api.prefix(), "/api/v1");

    api.get("/users", [&hit](http_request&, http_response& response) {
        hit = "list";
        response.body = "users";
    });
    api.post("/users/:id", [&hit](http_request& request, http_response&) { hit = request.parameter("id"); });

    auto list_request = make_request(http_method::GET(), "/api/v1/users");
    const auto list_response = router.handle_request(list_request);
    EXPECT_EQ(static_cast<uint16_t>(list_response.status), 200u);
    EXPECT_EQ(hit, "list");

    auto create_request = make_request(http_method::POST(), "/api/v1/users/42");
    router.handle_request(create_request);
    EXPECT_EQ(hit, "42");

    auto missing_prefix = make_request(http_method::GET(), "/users");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(missing_prefix).status), 404u);
}

TEST(HttpRouteGroup, PrefixIsNormalizedAndRootPathJoinsPrefix) {
    http_router router;
    auto api = router.group("api/");
    EXPECT_EQ(api.prefix(), "/api");

    api.get("/", [](http_request&, http_response& response) { response.body = "root"; });
    api.get("users", [](http_request&, http_response& response) { response.body = "users"; });

    auto root_request = make_request(http_method::GET(), "/api");
    EXPECT_EQ(router.handle_request(root_request).body, "root");

    auto users_request = make_request(http_method::GET(), "/api/users");
    EXPECT_EQ(router.handle_request(users_request).body, "users");
}

TEST(HttpRouteGroup, NestedGroupsJoinPrefixes) {
    http_router router;
    auto api = router.group("/api");
    auto v1 = api.group("/v1");
    bool called = false;

    v1.get("/health", [&called](http_request&, http_response&) { called = true; });

    auto request = make_request(http_method::GET(), "/api/v1/health");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpRouteGroup, NestedMiddlewareRunsOuterThenInner) {
    http_router router;
    string trace;
    auto api = router.group("/api", make_unique<trace_filter>(&trace, 'O', 'o'));
    auto v1 = api.group("/v1", make_unique<trace_filter>(&trace, 'I', 'i'));

    v1.get("/x", [&trace](http_request&, http_response&) { trace += 'H'; });

    auto request = make_request(http_method::GET(), "/api/v1/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(trace, "OIHio");
}

TEST(HttpRouteGroup, VariadicMiddlewareStopsAtShortCircuit) {
    http_router router;
    string trace;
    bool closed = true;
    auto api = router.group("/api", make_unique<trace_filter>(&trace, 'A', 'a'), make_unique<gate_filter>(&closed));

    bool handler_called = false;
    api.get("/x", [&handler_called](http_request&, http_response&) { handler_called = true; });

    auto blocked_request = make_request(http_method::GET(), "/api/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(blocked_request).status), 403u);
    EXPECT_FALSE(handler_called);
    EXPECT_EQ(trace, "Aa");

    closed = false;
    auto allowed_request = make_request(http_method::GET(), "/api/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(allowed_request).status), 200u);
    EXPECT_TRUE(handler_called);
    EXPECT_EQ(trace, "AaAa");
}

TEST(HttpRouteGroup, MiddlewareIsScopedToGroupRoutes) {
    http_router router;
    string trace;
    auto api = router.group("/api", make_unique<trace_filter>(&trace, 'A', 'a'));
    api.get("/in", [](http_request&, http_response&) {});
    router.get("/out", [](http_request&, http_response&) {});

    auto outside_request = make_request(http_method::GET(), "/out");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(outside_request).status), 200u);
    EXPECT_TRUE(trace.empty());

    auto inside_request = make_request(http_method::GET(), "/api/in");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(inside_request).status), 200u);
    EXPECT_EQ(trace, "Aa");
}

TEST(HttpRouteGroup, UseAfterRegistrationAppliesToExistingRoutes) {
    http_router router;
    string trace;
    auto api = router.group("/api");
    api.get("/x", [&trace](http_request&, http_response&) { trace += 'H'; });
    api.use(make_unique<trace_filter>(&trace, 'P', 'p'));

    auto request = make_request(http_method::GET(), "/api/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(trace, "PHp");
}

TEST(HttpRouteGroup, MovedGroupKeepsRegistrationAbility) {
    http_router router;
    auto api = router.group("/api");
    auto moved = move(api);
    EXPECT_FALSE(api.valid());
    EXPECT_TRUE(moved.valid());

    bool called = false;
    moved.get("/x", [&called](http_request&, http_response&) { called = true; });

    auto request = make_request(http_method::GET(), "/api/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpRouteGroup, RoutesSurviveGroupDestruction) {
    http_router router;
    {
        auto api = router.group("/tmp");
        api.get("/x", [](http_request&, http_response& response) { response.body = "ok"; });
    }

    auto request = make_request(http_method::GET(), "/tmp/x");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(response.body, "ok");
}

TEST(HttpContentNegotiation, ProducesSelectsMatchingRoute) {
    http_router router;
    string hit;
    router.get("/data", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    router.get("/data", [&hit](http_request&, http_response&) { hit = "xml"; }).produces("application/xml");

    auto json_request = negotiation_request(http_method::GET(), "/data", "application/json", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(json_request).status), 200u);
    EXPECT_EQ(hit, "json");

    auto xml_request = negotiation_request(http_method::GET(), "/data", "application/xml", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(xml_request).status), 200u);
    EXPECT_EQ(hit, "xml");
}

TEST(HttpContentNegotiation, ProducesTypeWildcardMatchesSubtype) {
    http_router router;
    bool called = false;
    router.get("/page", [&called](http_request&, http_response&) { called = true; }).produces("text/*");

    auto request = negotiation_request(http_method::GET(), "/page", "text/html", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpContentNegotiation, UnsatisfiableAcceptReturns406) {
    http_router router;
    router.get("/json", [](http_request&, http_response&) {}).produces("application/json");

    auto request = negotiation_request(http_method::GET(), "/json", "application/xml", "");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 406u);
    EXPECT_FALSE(response.body.empty());
}

TEST(HttpContentNegotiation, UnsupportedContentTypeReturns415) {
    http_router router;
    router.post("/submit", [](http_request&, http_response&) {}).consumes("application/json");

    auto request = negotiation_request(http_method::POST(), "/submit", "", "text/plain");
    request.body = "payload";
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 415u);
    EXPECT_FALSE(response.body.empty());
}

TEST(HttpContentNegotiation, ConsumesTypeWildcardMatchesSubtype) {
    http_router router;
    bool called = false;
    router.post("/upload", [&called](http_request&, http_response&) { called = true; }).consumes("text/*");

    auto request = negotiation_request(http_method::POST(), "/upload", "", "text/plain");
    request.body = "payload";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpContentNegotiation, ConsumesAcceptsContentTypeWithParameters) {
    http_router router;
    bool called = false;
    router.post("/json", [&called](http_request&, http_response&) { called = true; }).consumes("application/json");

    auto request = negotiation_request(http_method::POST(), "/json", "", "application/json; charset=utf-8");
    request.body = "{}";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpContentNegotiation, BodyWithoutContentTypeIsRejected) {
    http_router router;
    router.post("/submit", [](http_request&, http_response&) {}).consumes("application/json");

    auto request = make_request(http_method::POST(), "/submit");
    request.body = "payload";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 415u);
}

TEST(HttpContentNegotiation, BodylessRequestWithoutContentTypePasses) {
    http_router router;
    router.get("/download", [](http_request&, http_response&) {}).consumes("application/json");

    auto request = make_request(http_method::GET(), "/download");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
}

TEST(HttpContentNegotiation, AcceptQualityChoosesHighestPreference) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    router.get("/n", [&hit](http_request&, http_response&) { hit = "xml"; }).produces("application/xml");

    auto request = negotiation_request(http_method::GET(), "/n", "application/json;q=0.4, application/xml;q=0.9", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "xml");
}

TEST(HttpContentNegotiation, ZeroQualityExcludesRoute) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    router.get("/n", [&hit](http_request&, http_response&) { hit = "html"; }).produces("text/html");

    auto request = negotiation_request(http_method::GET(), "/n", "application/json;q=0, text/html", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "html");
}

TEST(HttpContentNegotiation, WildcardAcceptKeepsRegistrationOrder) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "first"; }).produces("application/json");
    router.get("/n", [&hit](http_request&, http_response&) { hit = "second"; }).produces("application/xml");

    auto request = negotiation_request(http_method::GET(), "/n", "*/*", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "first");
}

TEST(HttpContentNegotiation, ExactMediaBeatsWildcardWhenQualityIsEqual) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "wildcard"; }).produces("text/*");
    router.get("/n", [&hit](http_request&, http_response&) { hit = "exact"; }).produces("text/html");

    auto request = negotiation_request(http_method::GET(), "/n", "text/html", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "exact");
}

TEST(HttpContentNegotiation, ExplicitPriorityWins) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "html"; }).produces("text/html").priority(0);
    router.get("/n", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json").priority(5);

    auto request = negotiation_request(http_method::GET(), "/n", "text/html, application/json", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "json");
}

TEST(HttpContentNegotiation, EquivalentCandidatesKeepRegistrationOrder) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "first"; }).produces("application/json");
    router.get("/n", [&hit](http_request&, http_response&) { hit = "second"; }).produces("application/json");

    auto request = negotiation_request(http_method::GET(), "/n", "application/json", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "first");
}

TEST(HttpContentNegotiation, NegotiatedRouteWinsOverLegacyForSamePath) {
    http_router router;
    string hit;
    router.get("/n", [&hit](http_request&, http_response&) { hit = "legacy"; });
    router.get("/n", [&hit](http_request&, http_response&) { hit = "negotiated"; }).produces("application/json");

    auto json_request = negotiation_request(http_method::GET(), "/n", "application/json", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(json_request).status), 200u);
    EXPECT_EQ(hit, "negotiated");

    auto xml_request = negotiation_request(http_method::GET(), "/n", "application/xml", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(xml_request).status), 200u);
    EXPECT_EQ(hit, "legacy");
}

TEST(HttpContentNegotiation, MultipleProducesTypesChooseMatch) {
    http_router router;
    bool called = false;
    router.get("/multi", [&called](http_request&, http_response&) {
              called = true;
          }).produces({"application/json", "application/xml"});

    auto request = negotiation_request(http_method::GET(), "/multi", "application/xml", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpContentNegotiation, MediaTypesAreCaseInsensitive) {
    http_router router;
    bool called = false;
    router.get("/case", [&called](http_request&, http_response&) { called = true; }).produces("Application/JSON");

    auto request = negotiation_request(http_method::GET(), "/case", "APPLICATION/JSON", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpContentNegotiation, LegacyRouteWithoutMediaDeclarationsIsUnaffected) {
    http_router router;
    router.get("/legacy", [](http_request&, http_response& response) { response.body = "ok"; });

    auto request = negotiation_request(http_method::GET(), "/legacy", "application/xml", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
}

TEST(HttpContentNegotiation, RouteCountAndHasRouteIncludeNegotiatedRoutes) {
    http_router router;
    router.get("/counted", [](http_request&, http_response&) {}).produces("application/json");

    EXPECT_EQ(router.route_count(), 1u);
    EXPECT_TRUE(router.has_route(http_method::GET(), "/counted"));
    EXPECT_FALSE(router.has_route(http_method::POST(), "/counted"));
}

TEST(HttpContentNegotiation, MethodNotAllowedIncludesNegotiatedMethods) {
    http_router router;
    router.post("/only-post", [](http_request&, http_response&) {}).produces("application/json");

    auto request = make_request(http_method::GET(), "/only-post");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 405u);
    EXPECT_TRUE(response.header("Allow").contains("POST"));
}

TEST(HttpContentNegotiation, HeadFallsBackToNegotiatedGetRoute) {
    http_router router;
    bool called = false;
    router.get("/head", [&called](http_request&, http_response&) { called = true; }).produces("application/json");

    auto request = negotiation_request(http_method::HEAD(), "/head", "application/json", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpContentNegotiation, GroupRoutesSupportProducesAndConsumes) {
    http_router router;
    auto api = router.group("/api");
    bool get_called = false;
    bool post_called = false;
    api.get("/items", [&get_called](http_request&, http_response&) { get_called = true; }).produces("application/json");
    api.post("/items", [&post_called](http_request&, http_response&) {
           post_called = true;
       }).consumes("application/json");

    auto get_request = negotiation_request(http_method::GET(), "/api/items", "application/json", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(get_request).status), 200u);
    EXPECT_TRUE(get_called);

    auto unacceptable = negotiation_request(http_method::GET(), "/api/items", "application/xml", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(unacceptable).status), 406u);

    auto post_request = negotiation_request(http_method::POST(), "/api/items", "", "application/json");
    post_request.body = "{}";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(post_request).status), 200u);
    EXPECT_TRUE(post_called);

    auto bad_type = negotiation_request(http_method::POST(), "/api/items", "", "text/plain");
    bad_type.body = "x";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(bad_type).status), 415u);
}

TEST(HttpContentNegotiation, FullWildcardMatchesAnyAcceptAndContentType) {
    http_router router;
    bool get_called = false;
    bool post_called = false;
    router.get("/any", [&get_called](http_request&, http_response&) { get_called = true; }).produces("*/*");
    router.post("/any", [&post_called](http_request&, http_response&) { post_called = true; }).consumes("*/*");

    auto get_request = negotiation_request(http_method::GET(), "/any", "image/png", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(get_request).status), 200u);
    EXPECT_TRUE(get_called);

    auto post_request = negotiation_request(http_method::POST(), "/any", "", "application/octet-stream");
    post_request.body = "bytes";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(post_request).status), 200u);
    EXPECT_TRUE(post_called);
}

TEST(HttpRouteGroup, TemporaryGroupRegistersInline) {
    http_router router;
    bool called = false;
    router.group("/inline").get("/x", [&called](http_request&, http_response&) { called = true; });

    auto request = make_request(http_method::GET(), "/inline/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpRouteGroup, MovedFromGroupRegistersNothing) {
    http_router router;
    auto api = router.group("/api");
    auto moved = move(api);
    static_cast<void>(moved);

    auto builder = api.get("/dead", [](http_request&, http_response&) {});
    EXPECT_FALSE(builder.valid());

    auto request = make_request(http_method::GET(), "/api/dead");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 404u);
}

TEST(HttpRouteGroup, RouteAcceptsMethodNameString) {
    http_router router;
    bool router_called = false;
    bool group_called = false;
    router.route("DELETE", "/string", [&router_called](http_request&, http_response&) { router_called = true; });
    auto api = router.group("/api");
    api.route("PATCH", "/string", [&group_called](http_request&, http_response&) { group_called = true; });

    auto router_request = make_request(http_method::DELETE(), "/string");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(router_request).status), 200u);
    EXPECT_TRUE(router_called);

    auto group_request = make_request(http_method::PATCH(), "/api/string");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(group_request).status), 200u);
    EXPECT_TRUE(group_called);
}

TEST(HttpContentNegotiation, HasRouteFindsNegotiatedDynamicPattern) {
    http_router router;
    router.get("/users/:id", [](http_request&, http_response&) {}).produces("application/json");

    EXPECT_TRUE(router.has_route(http_method::GET(), "/users/:id"));
    EXPECT_TRUE(router.has_route(http_method::GET(), "/users/42"));
    EXPECT_FALSE(router.has_route(http_method::GET(), "/groups/42"));
}

TEST(HttpContentNegotiation, VariadicMediaDeclarations) {
    http_router router;
    bool called = false;
    router.post("/variadic", [&called](http_request&, http_response&) { called = true; })
            .produces("application/json", "application/xml", "text/plain")
            .consumes("application/json", "application/xml");

    auto request = negotiation_request(http_method::POST(), "/variadic", "application/xml", "application/xml");
    request.body = "{}";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_TRUE(called);
}

TEST(HttpRouterExtra, RegistersConvenienceMethodHelpersAndCustom405) {
    http_router router;
    router.put("/put", [](http_request&, http_response& response) { response.body = "put"; });
    router.del("/delete", [](http_request&, http_response& response) { response.body = "delete"; });
    router.head("/head", [](http_request&, http_response& response) { response.body = "head"; });
    router.options("/options", [](http_request&, http_response& response) { response.body = "options"; });
    router.trace("/trace", [](http_request&, http_response& response) { response.body = "trace"; });
    router.connect("/connect", [](http_request&, http_response& response) { response.body = "connect"; });
    router.patch("/patch", [](http_request&, http_response& response) { response.body = "patch"; });
    router.get_post("/both", [](http_request&, http_response& response) { response.body = "both"; });
    router.post_delete("/pair", [](http_request&, http_response& response) { response.body = "pair"; });
    router.route("GET, POST", "/comma", [](http_request&, http_response& response) { response.body = "comma"; });
    router.route("GET, ,POST", "/comma-empty",
                 [](http_request&, http_response& response) { response.body = "comma-empty"; });

    const auto expect_body = [&router](const http_method& method, const string& path, const string& body) {
        auto request = make_request(method, path);
        const auto response = router.handle_request(request);
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
        EXPECT_EQ(response.body, body);
    };
    expect_body(http_method::PUT(), "/put", "put");
    expect_body(http_method::DELETE(), "/delete", "delete");
    expect_body(http_method::HEAD(), "/head", "head");
    expect_body(http_method::OPTIONS(), "/options", "options");
    expect_body(http_method::TRACE(), "/trace", "trace");
    expect_body(http_method::CONNECT(), "/connect", "connect");
    expect_body(http_method::PATCH(), "/patch", "patch");
    expect_body(http_method::GET(), "/both", "both");
    expect_body(http_method::POST(), "/both", "both");
    expect_body(http_method::POST(), "/pair", "pair");
    expect_body(http_method::DELETE(), "/pair", "pair");
    expect_body(http_method::GET(), "/comma", "comma");
    expect_body(http_method::POST(), "/comma", "comma");
    expect_body(http_method::GET(), "/comma-empty", "comma-empty");
    expect_body(http_method::POST(), "/comma-empty", "comma-empty");
    EXPECT_EQ(router.route_count(), 15u);

    router.set_method_not_allowed_handler([](http_request&, http_response& response) {
        response.status = http_status::method_not_allowed;
        response.body = "custom 405";
    });
    auto wrong_method = make_request(http_method::POST(), "/put");
    const auto custom_response = router.handle_request(wrong_method);
    EXPECT_EQ(static_cast<uint16_t>(custom_response.status), 405u);
    EXPECT_EQ(custom_response.body, "custom 405");
}

TEST(HttpRouterExtra, BuilderMovesCommitsMediaListsAndRejectsEmptyInput) {
    http_router router;
    EXPECT_TRUE(router.middleware_chain().empty());

    auto builder = router.post("/moved", [](http_request&, http_response& response) { response.body = "moved"; });
    EXPECT_TRUE(builder.valid());
    http_route_builder moved = move(builder);
    EXPECT_FALSE(builder.valid());
    EXPECT_TRUE(moved.valid());

    const vector<string> produces = {"application/json", "application/xml"};
    moved.produces(produces).consumes(vector<string>{"application/json"}).priority(2);
    moved.commit();
    EXPECT_FALSE(moved.valid());
    moved.commit();

    auto accepted = make_request(http_method::POST(), "/moved");
    accepted.set_header("Accept", "application/xml");
    accepted.set_header("Content-Type", "application/json");
    accepted.body = "{}";
    const auto accepted_response = router.handle_request(accepted);
    EXPECT_EQ(static_cast<uint16_t>(accepted_response.status), 200u);
    EXPECT_EQ(accepted_response.body, "moved");

    auto unacceptable = make_request(http_method::POST(), "/moved");
    unacceptable.set_header("Accept", "text/plain");
    unacceptable.set_header("Content-Type", "application/json");
    unacceptable.body = "{}";
    const auto unacceptable_response = router.handle_request(unacceptable);
    EXPECT_EQ(static_cast<uint16_t>(unacceptable_response.status), 406u);

    http_route_builder first =
            router.get("/first", [](http_request&, http_response& response) { response.body = "first"; });
    http_route_builder second =
            router.get("/second", [](http_request&, http_response& response) { response.body = "second"; });
    first = move(second);
    EXPECT_FALSE(second.valid());
    EXPECT_TRUE(first.valid());
    first.consumes({"application/json", "text/plain"});
    first.commit();

    http_route_builder empty_media =
            router.get("/empty-media", [](http_request&, http_response& response) { response.body = "empty-media"; });
    empty_media.consumes("").produces(vector<string>{""});
    first = move(empty_media);
    first.commit();

    http_route_builder default_builder;
    EXPECT_FALSE(default_builder.valid());
    default_builder.commit();

    auto first_request = make_request(http_method::GET(), "/first");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(first_request).status), 200u);
    auto second_request = make_request(http_method::GET(), "/second");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(second_request).status), 200u);
    auto empty_media_request = make_request(http_method::GET(), "/empty-media");
    const auto empty_media_response = router.handle_request(empty_media_request);
    EXPECT_EQ(static_cast<uint16_t>(empty_media_response.status), 200u);
    EXPECT_EQ(empty_media_response.body, "empty-media");
}

TEST(HttpRouterExtra, RouteGroupConvenienceMethodsMoveAssignmentAndInvalidGroups) {
    http_router router;
    auto api = router.group("/api");
    api.put("/put", [](http_request&, http_response& response) { response.body = "put"; });
    api.del("/delete", [](http_request&, http_response& response) { response.body = "delete"; });
    api.patch("/patch", [](http_request&, http_response& response) { response.body = "patch"; });
    api.head("/head", [](http_request&, http_response& response) { response.body = "head"; });
    api.options("/options", [](http_request&, http_response& response) { response.body = "options"; });
    api.get_post("/both", [](http_request&, http_response& response) { response.body = "both"; });
    api.post_delete("/pair", [](http_request&, http_response& response) { response.body = "pair"; });
    api.all("/all", [](http_request& request, http_response& response) { response.body = request.method.to_string(); });

    const auto expect_body = [&router](const http_method& method, const string& path, const string& body) {
        auto request = make_request(method, path);
        const auto response = router.handle_request(request);
        EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
        EXPECT_EQ(response.body, body);
    };
    expect_body(http_method::PUT(), "/api/put", "put");
    expect_body(http_method::DELETE(), "/api/delete", "delete");
    expect_body(http_method::PATCH(), "/api/patch", "patch");
    expect_body(http_method::HEAD(), "/api/head", "head");
    expect_body(http_method::OPTIONS(), "/api/options", "options");
    expect_body(http_method::GET(), "/api/both", "both");
    expect_body(http_method::POST(), "/api/both", "both");
    expect_body(http_method::POST(), "/api/pair", "pair");
    expect_body(http_method::DELETE(), "/api/pair", "pair");

    const http_method all_methods[] = {http_method::GET(),    http_method::POST(),    http_method::PUT(),
                                       http_method::DELETE(), http_method::HEAD(),    http_method::OPTIONS(),
                                       http_method::TRACE(),  http_method::CONNECT(), http_method::PATCH()};
    for (const auto& method: all_methods) {
        expect_body(method, "/api/all", method.to_string());
    }

    string trace;
    auto left = router.group("/left");
    auto right = router.group("/right");
    left = move(right);
    EXPECT_FALSE(right.valid());
    EXPECT_TRUE(left.valid());
    EXPECT_EQ(left.prefix(), "/right");
    EXPECT_TRUE(right.prefix().empty());
    left.use(make_unique<trace_filter>(&trace, 'T', 't'));
    left.get("/x", [&trace](http_request&, http_response&) { trace += 'H'; });
    expect_body(http_method::GET(), "/right/x", "");

    auto invalid = router.group("/invalid");
    auto moved = move(invalid);
    EXPECT_FALSE(invalid.valid());
    EXPECT_TRUE(invalid.prefix().empty());
    EXPECT_FALSE(invalid.group("/child").valid());
    invalid.use(unique_ptr<http_filter>{});
    auto invalid_builder = invalid.get("/x", [](http_request&, http_response&) {});
    EXPECT_FALSE(invalid_builder.valid());

    auto empty_path = left.get("", [](http_request&, http_response&) {});
    EXPECT_FALSE(empty_path.valid());
    auto empty_handler = left.get("/empty", http_router::http_handler_t{});
    EXPECT_FALSE(empty_handler.valid());
    static_cast<void>(moved);
}

TEST(HttpRouterExtra, RejectsInvalidRegexRoutesAndSplitsMethodLists) {
    http_router router;
    router.get("/bad[]", [](http_request&, http_response&) {});
    router.get("/bad-negotiated[]", [](http_request&, http_response&) {}).produces("application/json");
    EXPECT_EQ(router.route_count(), 0u);

    auto legacy_request = make_request(http_method::GET(), "/bad[]");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(legacy_request).status), 404u);
    auto negotiated_request = make_request(http_method::GET(), "/bad-negotiated[]");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(negotiated_request).status), 404u);

    router.route("GET, POST", "/comma", [](http_request&, http_response& response) { response.body = "comma"; });
    router.route("GET, ,POST", "/comma-empty",
                 [](http_request&, http_response& response) { response.body = "comma-empty"; });
    EXPECT_EQ(router.route_count(), 4u);
    auto comma_get = make_request(http_method::GET(), "/comma");
    EXPECT_EQ(router.handle_request(comma_get).body, "comma");
    auto comma_post = make_request(http_method::POST(), "/comma");
    EXPECT_EQ(router.handle_request(comma_post).body, "comma");
    auto empty_get = make_request(http_method::GET(), "/comma-empty");
    EXPECT_EQ(router.handle_request(empty_get).body, "comma-empty");
    auto empty_post = make_request(http_method::POST(), "/comma-empty");
    EXPECT_EQ(router.handle_request(empty_post).body, "comma-empty");
}

TEST(HttpRouterExtra, TrieRootWildcardZeroSegmentsAndStrictRouting) {
    http_router router;
    bool root_called = false;
    router.get("/", [&root_called](http_request&, http_response&) { root_called = true; });
    auto root_request = make_request(http_method::GET(), "/");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(root_request).status), 200u);
    EXPECT_TRUE(root_called);

    string wildcard;
    router.get("/files/*",
               [&wildcard](http_request& request, http_response&) { wildcard = string(request.parameter("*")); });
    auto files_request = make_request(http_method::GET(), "/files");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(files_request).status), 200u);
    EXPECT_TRUE(wildcard.empty());
    auto files_nested = make_request(http_method::GET(), "/files/a/b");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(files_nested).status), 200u);
    EXPECT_EQ(wildcard, "a/b");

    string param;
    router.get("/a/:x/b", [&param](http_request& request, http_response&) { param = string(request.parameter("x")); });
    auto empty_segment = make_request(http_method::GET(), "/a//b");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(empty_segment).status), 404u);
    EXPECT_TRUE(param.empty());
    auto parameterized = make_request(http_method::GET(), "/a/segment/b");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(parameterized).status), 200u);
    EXPECT_EQ(param, "segment");

    router.case_sensitive = false;
    bool case_insensitive_called = false;
    router.get("/Case", [&case_insensitive_called](http_request&, http_response&) { case_insensitive_called = true; });
    auto sensitive_miss = make_request(http_method::GET(), "/case");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(sensitive_miss).status), 200u);
    EXPECT_TRUE(case_insensitive_called);

    router.strict_routing = true;
    bool strict_called = false;
    router.get("/strict", [&strict_called](http_request&, http_response&) { strict_called = true; });
    auto strict_miss = make_request(http_method::GET(), "/strict/");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(strict_miss).status), 404u);
    auto strict_hit = make_request(http_method::GET(), "/strict");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(strict_hit).status), 200u);
    EXPECT_TRUE(strict_called);
}

TEST(HttpRouterExtra, RegexCaptureBindingAndAllowHeaderAggregation) {
    http_router router;
    string first;
    string second;
    router.get("/user/([a-z]+)/([0-9]+)", [&](http_request& request, http_response&) {
        first = string(request.parameter("1"));
        second = string(request.parameter("2"));
    });
    auto matched = make_request(http_method::GET(), "/user/alice/42");
    const auto matched_response = router.handle_request(matched);
    EXPECT_EQ(static_cast<uint16_t>(matched_response.status), 200u);
    EXPECT_EQ(first, "alice");
    EXPECT_EQ(second, "42");
    EXPECT_TRUE(router.has_route(http_method::GET(), "/user/([a-z]+)/([0-9]+)"));
    EXPECT_TRUE(router.has_route(http_method::GET(), "/user/alice/42"));
    EXPECT_FALSE(router.has_route(http_method::GET(), "/user/alice/abc"));

    router.post("/user/([a-z]+)/([0-9]+)", [](http_request&, http_response&) {}).produces("application/json");
    auto wrong_method = make_request(http_method::DELETE(), "/user/alice/42");
    const auto wrong_response = router.handle_request(wrong_method);
    EXPECT_EQ(static_cast<uint16_t>(wrong_response.status), 405u);
    const auto allow = wrong_response.header("Allow");
    EXPECT_TRUE(allow.contains("GET"));
    EXPECT_TRUE(allow.contains("POST"));
    EXPECT_TRUE(allow.contains("HEAD"));
}

TEST(HttpRouterExtra, NegotiationMediaParametersAndAcceptQualityEdges) {
    http_router router;
    string hit;
    router.get("/q", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    router.get("/q", [&hit](http_request&, http_response&) { hit = "xml"; }).produces("application/xml");

    auto quality = make_request(http_method::GET(), "/q");
    quality.set_header("Accept", "application/json;foo=bar;q=0.2, application/xml;q=0.8");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(quality).status), 200u);
    EXPECT_EQ(hit, "xml");

    auto oversized = make_request(http_method::GET(), "/q");
    oversized.set_header("Accept", "application/json;q=2");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(oversized).status), 200u);
    EXPECT_EQ(hit, "json");

    auto malformed = make_request(http_method::GET(), "/q");
    malformed.set_header("Accept", "garbage");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(malformed).status), 200u);
    EXPECT_EQ(hit, "json");

    auto all_zero = make_request(http_method::GET(), "/q");
    all_zero.set_header("Accept", "application/json;q=0, application/xml;q=0");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(all_zero).status), 406u);
}

TEST(HttpRouterExtra, NegotiationPriorityOnlyAndMalformedContentType) {
    http_router router;
    string hit;
    router.get("/p", [&hit](http_request&, http_response&) { hit = "legacy"; });
    router.get("/p", [&hit](http_request&, http_response&) { hit = "priority"; }).priority(5);
    auto request = make_request(http_method::GET(), "/p");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "priority");

    router.post("/submit", [](http_request&, http_response& response) {
              response.body = "ok";
          }).consumes("application/json");
    auto malformed_type = make_request(http_method::POST(), "/submit");
    malformed_type.set_header("Content-Type", "invalid");
    malformed_type.body = "payload";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(malformed_type).status), 415u);
}

TEST(HttpRouterExtra, MixedLegacyRegexAndNegotiatedCandidates) {
    http_router router;
    string hit;
    string captured;
    router.get("/mix/([a-z]+)", [&](http_request& request, http_response& response) {
        hit = "letters";
        captured = string(request.parameter("1"));
        response.body = "letters";
    });
    router.get("/mix/([0-9]+)", [&](http_request& request, http_response& response) {
        hit = "digits";
        captured = string(request.parameter("1"));
        response.body = "digits";
    });
    router.get("/mix/:id", [&](http_request& request, http_response&) {
              hit = "negotiated";
              captured = string(request.parameter("id"));
          }).produces("application/json");

    auto accepted = make_request(http_method::GET(), "/mix/42");
    accepted.set_header("Accept", "application/json");
    const auto accepted_response = router.handle_request(accepted);
    EXPECT_EQ(static_cast<uint16_t>(accepted_response.status), 200u);
    EXPECT_EQ(hit, "negotiated");
    EXPECT_EQ(captured, "42");

    auto fallback = make_request(http_method::GET(), "/mix/42");
    fallback.set_header("Accept", "application/xml");
    const auto fallback_response = router.handle_request(fallback);
    EXPECT_EQ(static_cast<uint16_t>(fallback_response.status), 200u);
    EXPECT_EQ(fallback_response.body, "digits");
    EXPECT_EQ(captured, "42");
}

TEST(HttpRouterExtra, PreservesRequestVersionAndPropagatesHandlerFailures) {
    http_router router;
    router.get("/version", [](http_request&, http_response& response) { response.body = "ok"; });
    auto request = make_request(http_method::GET(), "/version");
    request.version = "HTTP/1.0";
    const auto response = router.handle_request(request);
    EXPECT_EQ(response.version, "HTTP/1.0");

    router.set_exception_handler([](http_request&, http_response&, const exception&) {
        NEFORCE_THROW_EXCEPTION(value_exception("exception handler failed"));
    });
    router.get("/boom",
               [](http_request&, http_response&) { NEFORCE_THROW_EXCEPTION(value_exception("route failed")); });
    auto boom = make_request(http_method::GET(), "/boom");
    EXPECT_THROW(router.handle_request(boom), value_exception);
}

TEST(HttpRouterExtra, NotFoundEscapesHtmlInRequestPath) {
    http_router router;
    auto request = make_request(http_method::GET(), "/missing<&>\"'");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 404u);
    EXPECT_TRUE(response.body.contains("/missing&lt;&amp;&gt;&quot;&#39;"));
}

TEST(HttpRouterExtra, GroupPrefixNormalizationHandlesEmptyAndRootPrefixes) {
    http_router router;
    auto blank = router.group("   ");
    EXPECT_TRUE(blank.valid());
    EXPECT_TRUE(blank.prefix().empty());
    EXPECT_EQ(blank.group("").prefix(), "/");

    bool blank_called = false;
    blank.get("/root", [&blank_called](http_request&, http_response&) { blank_called = true; });
    auto blank_request = make_request(http_method::GET(), "/root");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(blank_request).status), 200u);
    EXPECT_TRUE(blank_called);

    auto slashes = router.group("api///");
    EXPECT_EQ(slashes.prefix(), "/api");
    auto nested = slashes.group("   ");
    EXPECT_TRUE(nested.valid());
    EXPECT_EQ(nested.prefix(), "/api");

    auto root = router.group("/");
    EXPECT_EQ(root.prefix(), "/");
    bool root_called = false;
    root.get("/top", [&root_called](http_request&, http_response&) { root_called = true; });
    auto root_request = make_request(http_method::GET(), "/top");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(root_request).status), 200u);
    EXPECT_TRUE(root_called);
}

TEST(HttpRouterExtra, NonTrieRegexPatternsBindNamedAndWildcardParameters) {
    http_router router;
    string id;
    router.get("relative/:id", [&id](http_request& request, http_response&) { id = request.parameter("id"); });
    auto named = make_request(http_method::GET(), "relative/42");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(named).status), 200u);
    EXPECT_EQ(id, "42");

    string rest;
    router.get("wild/*", [&rest](http_request& request, http_response&) { rest = request.parameter("1"); });
    auto wildcard = make_request(http_method::GET(), "wild/a/b");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(wildcard).status), 200u);
    EXPECT_EQ(rest, "a/b");

    auto miss = make_request(http_method::GET(), "relative/");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(miss).status), 404u);
}

TEST(HttpRouterExtra, NegotiatedWildcardAndEscapedRegexPatternsMatch) {
    http_router router;
    string rest;
    router.get("/assets/*", [&rest](http_request& request, http_response&) {
              rest = request.parameter("*");
          }).produces("application/json");
    auto asset_request = make_request(http_method::GET(), "/assets/a/b");
    asset_request.set_header("Accept", "application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(asset_request).status), 200u);
    EXPECT_EQ(rest, "a/b");

    const string special = "/a.b?c+d^e$f|g\\h{i}j";
    bool special_called = false;
    router.get(special, [&special_called](http_request&, http_response&) {
              special_called = true;
          }).produces("text/plain");
    auto special_request = make_request(http_method::GET(), special);
    special_request.set_header("Accept", "text/plain");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(special_request).status), 200u);
    EXPECT_TRUE(special_called);
}

TEST(HttpRouterExtra, DuplicateProducesTypeKeepsSingleCandidate) {
    http_router router;
    int calls = 0;
    router.get("/tie", [&calls](http_request&, http_response&) {
              ++calls;
          }).produces(vector<string>{"application/json", "application/json"});
    auto request = make_request(http_method::GET(), "/tie");
    request.set_header("Accept", "application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(calls, 1);
}

TEST(HttpRouterExtra, InvalidMediaDeclarationsAndAcceptEntriesAreIgnored) {
    http_router router;
    bool post_called = false;
    router.post("/malformed", [&post_called](http_request&, http_response&) { post_called = true; })
            .produces("application/")
            .consumes("/json");
    auto post_request = make_request(http_method::POST(), "/malformed");
    post_request.body = "payload";
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(post_request).status), 200u);
    EXPECT_TRUE(post_called);

    bool get_called = false;
    router.get("/data", [&get_called](http_request&, http_response&) {
              get_called = true;
          }).produces("application/json");
    auto accept_request = make_request(http_method::GET(), "/data");
    accept_request.set_header("Accept", "text/;q=0.1, , application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(accept_request).status), 200u);
    EXPECT_TRUE(get_called);
}

TEST(HttpRouterExtra, AcceptQualityParsingEdgeCases) {
    http_router router;
    router.get("/q", [](http_request&, http_response&) {}).produces("application/json");
    struct quality_row {
        const char* accept;
        uint16_t status;
    };
    const quality_row rows[] = {
            {"application/json;q=", 200},
            {"application/json;q=abc", 200},
            {"application/json;q=.5", 200},
            {"application/json;q=0.12345", 200},
            {"application/json;q=1.5", 200},
            {"application/json;q=1.", 200},
            {"application/json;q=0.5x", 200},
            {"application/json;q=0.0001", 406},
            {"application/json;q=0", 406},
            {",,application/json", 200},
            {"application/json;level=1;foo=bar;q=0.7", 200},
    };
    for (const auto& row: rows) {
        auto request = make_request(http_method::GET(), "/q");
        request.set_header("Accept", row.accept);
        EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), row.status) << row.accept;
    }
}

TEST(HttpRouterExtra, ExceptionHandlerFallbackWhenCleared) {
    http_router router;
    router.set_exception_handler(http_router::exception_handler_t{});
    router.get("/boom", [](http_request&, http_response&) { NEFORCE_THROW_EXCEPTION(value_exception("boom")); });
    auto request = make_request(http_method::GET(), "/boom");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 500u);
    EXPECT_EQ(response.status_message, "Internal Server Error");
    EXPECT_EQ(response.body, "Internal Server Error");
    EXPECT_TRUE(http_content::is_plain_text(response.header("Content-Type")));
}

TEST(HttpRouterExtra, AllowHeaderDeduplicatesMatchedNegotiatedMethods) {
    http_router router;
    router.get("/dup", [](http_request&, http_response&) {});
    router.get("/dup", [](http_request&, http_response&) {}).produces("application/json");
    auto request = make_request(http_method::POST(), "/dup");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 405u);
    EXPECT_EQ(response.header("Allow"), "GET, HEAD");
}

TEST(HttpRouterExtra, NegotiatedRouteMissFallsBackToNotFound) {
    http_router router;
    router.get("/known", [](http_request&, http_response&) {}).produces("application/json");
    auto get_request = make_request(http_method::GET(), "/missing");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(get_request).status), 404u);
    auto head_request = make_request(http_method::HEAD(), "/missing");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(head_request).status), 404u);
}

TEST(HttpRouterExtra, RouteRegistrationRejectsEmptyInput) {
    http_router router;
    int called = 0;
    router.route(http_method::GET(), "", [&called](http_request&, http_response&) { ++called; });
    router.route(string("GET"), "/no-handler", http_router::http_handler_t{});
    router.route(string(""), "/empty-method", [&called](http_request&, http_response&) { ++called; });
    router.get("", [&called](http_request&, http_response&) { ++called; });
    router.get("/empty-handler", http_router::http_handler_t{});
    EXPECT_EQ(router.route_count(), 0u);

    auto missing = make_request(http_method::GET(), "/no-handler");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(missing).status), 404u);
    EXPECT_EQ(called, 0);

    router.route("GET,", "/trailing", [](http_request&, http_response& response) { response.body = "trailing"; });
    EXPECT_EQ(router.route_count(), 1u);
    auto trailing = make_request(http_method::GET(), "/trailing");
    EXPECT_EQ(router.handle_request(trailing).body, "trailing");
}

TEST(HttpRouterExtra, RegexParameterNamesAcceptDigitsAndUnderscores) {
    http_router router;
    string captured;
    router.get("params/:user_id2", [&captured](http_request& request, http_response&) {
              captured = request.parameter("user_id2");
          }).produces("application/json");
    auto request = make_request(http_method::GET(), "params/value");
    request.set_header("Accept", "application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(captured, "value");
}

TEST(HttpRouterExtra, BuilderAndGroupSelfMoveAssignmentKeepState) {
    http_router router;
    auto builder = router.get("/self", [](http_request&, http_response& response) { response.body = "self"; });
    http_route_builder& builder_alias = builder;
    builder = static_cast<http_route_builder&&>(builder_alias);
    EXPECT_TRUE(builder.valid());
    builder.commit();
    EXPECT_FALSE(builder.valid());
    auto builder_request = make_request(http_method::GET(), "/self");
    EXPECT_EQ(router.handle_request(builder_request).body, "self");

    auto group = router.group("/g");
    http_route_group& group_alias = group;
    group = static_cast<http_route_group&&>(group_alias);
    EXPECT_TRUE(group.valid());
    EXPECT_EQ(group.prefix(), "/g");
    bool group_called = false;
    group.get("/x", [&group_called](http_request&, http_response&) { group_called = true; });
    auto group_request = make_request(http_method::GET(), "/g/x");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(group_request).status), 200u);
    EXPECT_TRUE(group_called);
}

TEST(HttpRouterExtra, NumericCaptureParametersStopAtCaptureCount) {
    http_router router;
    bool legacy_first = false;
    bool legacy_extra = true;
    router.get("/legacy/([0-9]+)", [&](http_request& request, http_response&) {
        legacy_first = request.has_parameter("1");
        legacy_extra = request.has_parameter("2");
    });
    auto legacy = make_request(http_method::GET(), "/legacy/42");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(legacy).status), 200u);
    EXPECT_TRUE(legacy_first);
    EXPECT_FALSE(legacy_extra);

    bool negotiated_first = false;
    bool negotiated_extra = true;
    router.get("/negotiated/([0-9]+)", [&](http_request& request, http_response&) {
              negotiated_first = request.has_parameter("1");
              negotiated_extra = request.has_parameter("2");
          }).produces("application/json");
    auto negotiated = make_request(http_method::GET(), "/negotiated/42");
    negotiated.set_header("Accept", "application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(negotiated).status), 200u);
    EXPECT_TRUE(negotiated_first);
    EXPECT_FALSE(negotiated_extra);
}

TEST(HttpRouterExtra, NegotiatedPriorityTieFallsThroughToPathSpecificity) {
    http_router router;
    string hit;
    router.get("/pick/static", [&hit](http_request&, http_response&) { hit = "static"; }).produces("application/json");
    router.get("/pick/:id", [&hit](http_request&, http_response&) { hit = "param"; }).produces("application/json");
    auto request = make_request(http_method::GET(), "/pick/static");
    request.set_header("Accept", "application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "static");
}

TEST(HttpRouterExtra, NegotiatedPathSpecificityTieFallsThroughToAcceptQuality) {
    http_router router;
    string hit;
    router.get("/quality", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    router.get("/quality", [&hit](http_request&, http_response&) { hit = "html"; }).produces("text/html");
    auto request = make_request(http_method::GET(), "/quality");
    request.set_header("Accept", "application/json;q=0.9, text/html;q=0.1");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "json");
}

TEST(HttpRouterExtra, NegotiatedAcceptQualityTieFallsThroughToMediaSpecificity) {
    http_router router;
    string hit;
    router.get("/media", [&hit](http_request&, http_response&) { hit = "exact"; }).produces("text/html");
    router.get("/media", [&hit](http_request&, http_response&) { hit = "wildcard"; }).produces("text/*");
    auto request = make_request(http_method::GET(), "/media");
    request.set_header("Accept", "text/html");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "exact");
}

TEST(HttpRouterExtra, NegotiatedEquivalentCandidatesKeepEarliestRegistration) {
    http_router router;
    string hit;
    router.get("/sequence", [&hit](http_request&, http_response&) { hit = "first"; }).produces("application/json");
    router.get("/sequence", [&hit](http_request&, http_response&) { hit = "second"; }).produces("application/json");
    auto request = make_request(http_method::GET(), "/sequence");
    request.set_header("Accept", "application/json");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "first");
}

TEST(HttpRouterExtra, NegotiatedMultiProducesRetainsBestSpecificity) {
    http_router router;
    string hit;
    router.get("/multi-produces", [&hit](http_request&, http_response&) { hit = "wildcard"; }).produces("text/*");
    router.get("/multi-produces", [&hit](http_request&, http_response&) {
              hit = "mixed";
          }).produces(vector<string>{"text/html", "text/*"});
    auto request = make_request(http_method::GET(), "/multi-produces");
    request.set_header("Accept", "text/html");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "mixed");
}

TEST(HttpContentNegotiationSecurity, MostSpecificMediaRangeDeterminesQuality) {
    http_router router;
    string hit;
    router.get("/quality", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    router.get("/quality", [&hit](http_request&, http_response&) { hit = "xml"; }).produces("application/xml");
    auto request = negotiation_request(http_method::GET(), "/quality", "application/json;q=0.1, */*;q=0.9", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "xml");
}

TEST(HttpContentNegotiationSecurity, ExplicitZeroQualityExcludesEvenWithPositiveWildcard) {
    http_router router;
    bool called = false;
    router.get("/excluded", [&called](http_request&, http_response&) { called = true; }).produces("application/json");
    auto request = negotiation_request(http_method::GET(), "/excluded", "application/json;q=0, */*;q=0.8", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 406u);
    EXPECT_FALSE(called);
}

TEST(HttpContentNegotiationSecurity, NegotiatedResponseAdvertisesVaryAccept) {
    http_router router;
    router.get("/vary", [](http_request&, http_response& response) {
              response.body = "ok";
          }).produces("application/json");
    auto request = negotiation_request(http_method::GET(), "/vary", "application/json", "");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Accept"));
}

TEST(HttpContentNegotiationSecurity, ConsumesDependentResponseAdvertisesVaryContentType) {
    http_router router;
    router.post("/submit", [](http_request&, http_response& response) {
              response.body = "ok";
          }).consumes("application/json");
    auto request = negotiation_request(http_method::POST(), "/submit", "", "application/json");
    request.body = "{}";
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Content-Type"));
}

TEST(HttpContentNegotiationSecurity, ErrorResponsesUseProblemDetails) {
    http_router router;
    router.get("/only-json", [](http_request&, http_response&) {}).produces("application/json");
    auto not_acceptable = negotiation_request(http_method::GET(), "/only-json", "application/xml", "");
    const auto first = router.handle_request(not_acceptable);
    EXPECT_EQ(static_cast<uint16_t>(first.status), 406u);
    EXPECT_EQ(first.header("Content-Type"), "application/problem+json");
    EXPECT_TRUE(first.body.contains("\"status\":406"));
    EXPECT_TRUE(first.body.contains("\"type\":\"about:blank\""));
    EXPECT_TRUE(first.body.contains("\"title\":\"Not Acceptable\""));
    EXPECT_TRUE(first.body.contains("\"detail\""));
    EXPECT_TRUE(first.body.contains("\"instance\":\"/only-json\""));

    router.post("/only-json-body", [](http_request&, http_response&) {}).consumes("application/json");
    auto unsupported = negotiation_request(http_method::POST(), "/only-json-body", "", "text/plain");
    unsupported.body = "x";
    const auto second = router.handle_request(unsupported);
    EXPECT_EQ(static_cast<uint16_t>(second.status), 415u);
    EXPECT_EQ(second.header("Content-Type"), "application/problem+json");
    EXPECT_TRUE(second.body.contains("\"title\":\"Unsupported Media Type\""));
    EXPECT_TRUE(second.body.contains("\"status\":415"));
}

TEST(HttpContentNegotiationSecurity, LegacyRoutesStillServeWhenOtherNegotiatedRoutesExist) {
    http_router router;
    string hit;
    router.get("/legacy-only", [&hit](http_request&, http_response&) { hit = "legacy"; });
    router.get("/negotiated", [&hit](http_request&, http_response&) {
              hit = "negotiated";
          }).produces("application/json");
    auto request = negotiation_request(http_method::GET(), "/legacy-only", "application/xml", "");
    EXPECT_EQ(static_cast<uint16_t>(router.handle_request(request).status), 200u);
    EXPECT_EQ(hit, "legacy");
    EXPECT_EQ(request.header("Accept"), "application/xml");
}

TEST(HttpContentNegotiationSecurity, ConsumesOnlyNegotiatedRouteBeatsLegacySamePath) {
    http_router router;
    string hit;
    router.post("/submit", [&hit](http_request&, http_response&) { hit = "legacy"; });
    router.post("/submit", [&hit](http_request&, http_response&) { hit = "negotiated"; }).consumes("application/json");
    auto request = negotiation_request(http_method::POST(), "/submit", "", "application/json");
    request.body = "{}";
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(hit, "negotiated");
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Content-Type"));
}

TEST(HttpContentNegotiationSecurity, LegacyFallbackAfterNegotiatedMismatchAdvertisesVaryAccept) {
    http_router router;
    string hit;
    router.get("/vary", [&hit](http_request&, http_response&) { hit = "legacy"; });
    router.get("/vary", [&hit](http_request&, http_response&) { hit = "json"; }).produces("application/json");
    auto request = negotiation_request(http_method::GET(), "/vary", "application/xml", "");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(hit, "legacy");
    EXPECT_TRUE(http_header_list_contains(response.header("Vary"), "Accept"));
}

TEST(HttpContentNegotiationSecurity, ExplicitHeadLegacyRouteWinsOverNegotiatedGetForHead) {
    http_router router;
    string hit;
    router.head("/head", [&hit](http_request&, http_response&) { hit = "head"; });
    router.get("/head", [&hit](http_request&, http_response&) { hit = "get"; }).produces("application/json");
    auto request = negotiation_request(http_method::HEAD(), "/head", "application/json", "");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(hit, "head");
}

TEST(HttpContentNegotiationSecurity, LegacyParamRouteStillServesWhenNegotiatedRepresentationRejected) {
    http_router router;
    string hit;
    router.get("/:a/:b", [&hit](http_request&, http_response&) { hit = "param"; });
    router.get("/items/:id", [&hit](http_request&, http_response&) { hit = "static"; }).produces("application/json");
    auto request = negotiation_request(http_method::GET(), "/items/42", "application/xml", "");
    const auto response = router.handle_request(request);
    EXPECT_EQ(static_cast<uint16_t>(response.status), 200u);
    EXPECT_EQ(hit, "param");
}
