#include <NeForce/core/time/clocks.hpp>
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
