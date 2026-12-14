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
