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

TEST(OnPool, VoidAndMoveOnlyResultsSurviveWorkerHandoff) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(1));
    int completed = 0;
    EXPECT_TRUE(sync_wait(on_pool(pool, [&] { completed = 1; })));
    EXPECT_EQ(completed, 1);
    const auto owned = sync_wait(on_pool(pool, [] { return make_unique<int>(-42); }));
    ASSERT_TRUE(owned);
    ASSERT_TRUE(*owned);
    EXPECT_EQ(**owned, -42);
}

TEST(OnPool, PreservesSpecificSystemErrorCode) {
    thread_pool pool;
    ASSERT_TRUE(pool.start(1));
    const auto error =
            sync_wait(on_pool(pool, []() -> int { throw system_exception(make_error_code(errc::invalid_argument)); }));
    ASSERT_FALSE(error);
    EXPECT_EQ(error.error(), make_error_code(errc::invalid_argument));
}
