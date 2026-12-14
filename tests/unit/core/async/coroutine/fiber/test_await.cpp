#include <NeForce/core/async/coroutine/fiber/await.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct await_probe {
        bool ready_;
        unsigned suspend_calls_ = 0;

        bool await_ready() const noexcept { return ready_; }
        bool await_suspend(fiber::handle) noexcept {
            ++suspend_calls_;
            return true;
        }
        int await_resume() const noexcept { return -6; }
    };
} // namespace


TEST(CoreFiberAwaitTest, NullParentNeverSuspendsAwaiter) {
    await_probe pending{false};
    EXPECT_FALSE(fiber::await_ready(pending));
    EXPECT_FALSE(fiber::start_await(nullptr, pending));
    EXPECT_EQ(pending.suspend_calls_, 0u);
}

TEST(CoreFiberAwaitTest, ReadinessAndResultForwardToAwaiter) {
    await_probe ready{true};
    EXPECT_TRUE(fiber::await_ready(ready));
    EXPECT_EQ(fiber::await_resume(ready), -6);
    EXPECT_EQ(ready.suspend_calls_, 0u);
}
