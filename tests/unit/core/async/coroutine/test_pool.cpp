#include <NeForce/core/async/coroutine/pool.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(OnPool, ExecutesFunctionOnWorker) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(2));
    auto operation = on_pool(pool, [] { return 21; });
    const auto outcome = sync_wait(_NEFORCE move(operation));
    ASSERT_TRUE(outcome);
    EXPECT_EQ(*outcome, 21);
    static_cast<void>(pool.stop());
}

TEST(OnPool, MapsExceptionToError) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(1));
    auto operation = on_pool(pool, []() -> int { throw value_exception("pool failure"); });
    const auto outcome = sync_wait(_NEFORCE move(operation));
    ASSERT_FALSE(outcome);
    EXPECT_EQ(outcome.error().value(), static_cast<int>(errc::io_error));
    static_cast<void>(pool.stop());
}
