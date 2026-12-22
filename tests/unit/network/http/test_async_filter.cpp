#include <NeForce/network/http/async_filter.hpp>
#include <NeForce/network/http/http_router.hpp>
#include <gtest/gtest.h>
using namespace neforce;
using namespace neforce::http;

namespace {
    class test_async_filter : public async_filter {
    public:
        bool async_called = false;
        bool* next_result = nullptr;

        test_async_filter() noexcept = default;

        void do_filter(http_request&, http_response&) override {}

        void pre_filter_async(http_request&, http_response&, http_context&, next_callback next) override {
            async_called = true;
            if (next_result) {
                next(*next_result);
            } else {
                next(true);
            }
        }
    };
} // namespace


class AsyncFilterTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(AsyncFilterTest, AsyncFilterCalledInChain) {
    http_filter_chain chain;
    auto filter = make_unique<test_async_filter>();
    auto* raw = filter.get();
    chain.add_filter(move(filter));

    http_request req;
    req.method = http_method::GET();
    http_response res;
    http_context ctx;
    bool completed = false;
    bool result = false;

    chain.execute_pre_filters_async(req, res, ctx, [&](bool ok) {
        completed = true;
        result = ok;
    });

    EXPECT_TRUE(raw->async_called);
    EXPECT_TRUE(completed);
    EXPECT_TRUE(result);
}

TEST_F(AsyncFilterTest, AsyncFilterCanInterruptChain) {
    http_filter_chain chain;
    auto filter = make_unique<test_async_filter>();
    auto* raw = filter.get();
    bool should_continue = false;
    raw->next_result = &should_continue;
    chain.add_filter(move(filter));

    http_request req;
    req.method = http_method::GET();
    http_response res;
    http_context ctx;
    bool completed = false;
    bool result = true;

    chain.execute_pre_filters_async(req, res, ctx, [&](bool ok) {
        completed = true;
        result = ok;
    });

    EXPECT_TRUE(raw->async_called);
    EXPECT_TRUE(completed);
    EXPECT_FALSE(result);
}

TEST_F(AsyncFilterTest, AsyncPostFilterChain) {
    http_filter_chain chain;
    auto filter = make_unique<test_async_filter>();
    auto* raw = filter.get();
    chain.add_filter(move(filter));

    http_request req;
    req.method = http_method::GET();
    http_response res;
    http_context ctx;
    bool completed = false;

    chain.execute_post_filters_async(req, res, ctx, [&]() { completed = true; });

    EXPECT_TRUE(completed);
}

TEST(AsyncFilterBaseTest, BasePreAndPostAsyncDelegateToSynchronousHooks) {
    struct sync_hooks_filter final : async_filter {
        bool allow{true};
        bool pre_called{false};
        bool post_called{false};

        bool pre_filter(http_request&, http_response&) override {
            pre_called = true;
            return allow;
        }
        void post_filter(http_request&, http_response&) override { post_called = true; }
        void do_filter(http_request&, http_response&) override {}
    };

    sync_hooks_filter filter;
    http_request request;
    http_response response;
    http_context context;
    bool called = false;
    bool result = false;
    filter.pre_filter_async(request, response, context, [&](bool ok) {
        called = true;
        result = ok;
    });
    EXPECT_TRUE(filter.pre_called);
    EXPECT_TRUE(called);
    EXPECT_TRUE(result);

    filter.allow = false;
    called = false;
    result = true;
    filter.pre_filter_async(request, response, context, [&](bool ok) {
        called = true;
        result = ok;
    });
    EXPECT_TRUE(called);
    EXPECT_FALSE(result);

    called = false;
    filter.post_filter_async(request, response, context, [&](bool) { called = true; });
    EXPECT_TRUE(filter.post_called);
    EXPECT_TRUE(called);
}

TEST(AsyncFilterExtra, RouterAsyncPropagatesVersionAndRouteException) {
    http_router router;
    router.get("/ok", [](http_request&, http_response& response) { response.body = "ok"; });
    router.get("/boom", [](http_request&, http_response&) { NEFORCE_THROW_EXCEPTION(value_exception("async boom")); });

    {
        http_request request;
        request.method = http_method::GET();
        request.path = "/ok";
        request.version = "HTTP/2";
        bool called = false;
        string version;
        string body;
        router.handle_request_async(request, [&](http_response response) {
            called = true;
            version = response.version;
            body = response.body;
        });
        EXPECT_TRUE(called);
        EXPECT_EQ(version, "HTTP/2");
        EXPECT_EQ(body, "ok");
    }
    {
        http_request request;
        request.method = http_method::GET();
        request.path = "/boom";
        bool called = false;
        uint16_t status = 0;
        string body;
        router.handle_request_async(request, [&](http_response response) {
            called = true;
            status = static_cast<uint16_t>(response.status);
            body = response.body;
        });
        EXPECT_TRUE(called);
        EXPECT_EQ(status, 500u);
        EXPECT_TRUE(body.contains("Internal Server Error"));
    }
    {
        http_request request;
        request.method = http_method::GET();
        request.path = "/missing";
        bool called = false;
        uint16_t status = 0;
        string seen_path;
        router.handle_request_async_with_request(request, [&](http_request& req, http_response response) {
            called = true;
            status = static_cast<uint16_t>(response.status);
            seen_path = req.path;
        });
        EXPECT_TRUE(called);
        EXPECT_EQ(seen_path, "/missing");
        EXPECT_EQ(status, 404u);
    }
}

TEST(AsyncFilterExtra, RouterAsyncShortCircuitRunsPostFilters) {
    struct async_deny_filter final : async_filter {
        void pre_filter_async(http_request&, http_response& response, http_context&, next_callback next) override {
            response.status = http_status::ok;
            response.body = "blocked";
            next(false);
        }
        void do_filter(http_request&, http_response&) override {}
    };
    struct post_marker_filter final : http_filter {
        bool* seen;

        explicit post_marker_filter(bool* value) :
        seen(value) {}

        bool pre_filter(http_request&, http_response&) override { return true; }
        void post_filter(http_request&, http_response& response) override {
            *seen = true;
            response.set_header("X-Post", "yes");
        }
        void do_filter(http_request&, http_response&) override {}
    };

    bool handler_called = false;
    bool post_seen = false;
    http_router router;
    router.get("/", [&handler_called](http_request&, http_response& response) {
        handler_called = true;
        response.body = "handler";
    });
    router.use(make_unique<async_deny_filter>());
    router.use(make_unique<post_marker_filter>(&post_seen));

    http_request request;
    request.method = http_method::GET();
    request.path = "/";
    bool called = false;
    uint16_t status = 0;
    string body;
    string post_header;
    router.handle_request_async(request, [&](http_response response) {
        called = true;
        status = static_cast<uint16_t>(response.status);
        body = response.body;
        post_header = response.header("X-Post");
    });
    EXPECT_TRUE(called);
    EXPECT_FALSE(handler_called);
    EXPECT_TRUE(post_seen);
    EXPECT_EQ(status, 200u);
    EXPECT_EQ(body, "blocked");
    EXPECT_EQ(post_header, "yes");
}
