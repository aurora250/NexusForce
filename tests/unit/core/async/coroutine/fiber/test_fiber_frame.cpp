#include <NeForce/core/async/coroutine/fiber/fiber_frame.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct ready_awaiter {
        bool await_ready() const noexcept { return true; }
        bool await_suspend(fiber::handle) { return true; }
        int await_resume() const noexcept { return 7; }
    };

    struct inline_awaiter {
        bool await_ready() const noexcept { return false; }
        bool await_suspend(fiber::handle) { return false; }
        int await_resume() const noexcept { return 11; }
    };

    struct deferred_awaiter {
        fiber::handle parent{};

        bool await_ready() const noexcept { return false; }
        bool await_suspend(fiber::handle waiter) {
            parent = waiter;
            return true;
        }
        int await_resume() const noexcept { return 21; }
    };
} // namespace


TEST(FiberAwait, ReadyAwaiterReturnsImmediately) {
    fiber::task<int> task = fiber::run<int>([] { return fiber::fiber_await(ready_awaiter{}); });

    EXPECT_EQ(fiber::sync_wait(move(task)), 7);
}

TEST(FiberAwait, SynchronousAwaiterDoesNotSuspend) {
    fiber::task<int> task = fiber::run<int>([] { return fiber::fiber_await(inline_awaiter{}); });

    EXPECT_EQ(fiber::sync_wait(move(task)), 11);
}

TEST(FiberAwait, SuspendsUntilResumed) {
    deferred_awaiter awaiter;
    int value = 0;
    fiber::task<void> task = fiber::run<void>([&] { value = fiber::fiber_await(awaiter); });

    fiber::detach(move(task));
    EXPECT_EQ(value, 0);
    ASSERT_TRUE(static_cast<bool>(awaiter.parent));

    awaiter.parent.resume();
    EXPECT_EQ(value, 21);
}

TEST(FiberAwait, ThrowsOutsideCoroutine) {
    inline_awaiter awaiter;

    EXPECT_THROW(fiber::fiber_await(awaiter), system_exception);
}
