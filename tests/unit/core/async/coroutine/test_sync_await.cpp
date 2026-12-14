#include <NeForce/core/async/coroutine/channel.hpp>
#include <NeForce/core/async/coroutine/sync_await.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(SyncAwaitTest, DrivesReadyAwaitable) {
    channel<int> ch(2);
    ASSERT_TRUE(ch.try_write(17));
    auto value = sync_await(ch.async_read());
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 17);
}

TEST(SyncAwaitTest, DrivesVoidAwaitableAndPropagatesResumeException) {
    struct awaitable {
        int* calls_;
        bool should_throw_;

        bool await_ready() const noexcept { return false; }
        bool await_suspend(coroutine_handle<>) const noexcept {
            ++*calls_;
            return false;
        }
        void await_resume() const {
            ++*calls_;
            if (should_throw_) {
                throw value_exception("resume failure");
            }
        }
    };

    int calls = 0;
    EXPECT_NO_THROW(sync_await(awaitable{&calls, false}));
    EXPECT_EQ(calls, 2);
    EXPECT_THROW(sync_await((awaitable{&calls, true})), value_exception);
    EXPECT_EQ(calls, 4);
}

TEST(SyncAwaitTest, ClosedChannelDrainsQueuedValueThenReturnsEmpty) {
    channel<int> ch(1);
    ASSERT_TRUE(ch.try_write(0));
    ch.close();
    auto last = sync_await(ch.async_read());
    ASSERT_TRUE(last);
    EXPECT_EQ(*last, 0);
    EXPECT_FALSE(sync_await(ch.async_read()));
}
