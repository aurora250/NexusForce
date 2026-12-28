#include <NeForce/core/async/coroutine/async_scope.hpp>
#include <NeForce/core/async/coroutine/channel.hpp>
#include <NeForce/core/async/coroutine/timer.hpp>
#include <NeForce/core/async/execution/reactor.hpp>
#include <NeForce/core/async/execution/thread_pool.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(AsyncScope, JoinWaitsAllChildren) {
    thread_pool pool;
    pool.start(2);
    async_scope scope(pool.get_executor());
    atomic<int> done{0};
    for (int i = 0; i < 4; ++i) {
        scope.spawn(make_task([&done]() -> task<void> {
            co_await sleep_for(milliseconds(10));
            done.fetch_add(1);
        }));
    }
    auto joined = sync_wait(scope.join());
    EXPECT_TRUE(joined.has_value());
    EXPECT_EQ(done.load(), 4);
    pool.stop();
}

TEST(AsyncScope, JoinReturnsFirstError) {
    thread_pool pool;
    pool.start(1);
    async_scope scope(pool.get_executor());
    scope.spawn(make_task([]() -> task<result<int>> { co_return neforce::unexpected(errc::invalid_argument); }));
    auto joined = sync_wait(scope.join());
    ASSERT_FALSE(joined.has_value());
    EXPECT_EQ(joined.error(), errc::invalid_argument);
    pool.stop();
}

TEST(AsyncScope, CancelRecordsReason) {
    thread_pool pool;
    pool.start(2);
    async_scope scope(pool.get_executor());
    scope.spawn(make_task([]() -> task<void> { co_await sleep_for(milliseconds(200)); }));
    scope.cancel();
    auto joined = sync_wait(scope.join());
    ASSERT_FALSE(joined.has_value());
    EXPECT_EQ(joined.error(), errc::operation_canceled);
    pool.stop();
}

TEST(AsyncScope, CancelReachesChildOperations) {
    reactor ctx;
    async_scope scope(ctx.get_executor());
    channel<int> gate(1);
    atomic<bool> cancelled{false};
    scope.spawn(make_task([&]() -> task<void> {
        const auto value = co_await gate.async_read();
        cancelled.store(!value, memory_order_release);
    }));
    scope.cancel();
    auto joined = sync_wait(scope.join());
    ASSERT_FALSE(joined.has_value());
    EXPECT_TRUE(cancelled.load(memory_order_acquire));
}

TEST(AsyncScope, EmptyScopeCanBeJoinedWithoutPendingWork) {
    reactor ctx;
    async_scope scope(ctx.get_executor());
    EXPECT_TRUE(sync_wait(scope.join()));
}
