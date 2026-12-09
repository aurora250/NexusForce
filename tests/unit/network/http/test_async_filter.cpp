#include <NeForce/network/http/async_filter.hpp>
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
