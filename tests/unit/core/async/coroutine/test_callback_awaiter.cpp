#include <NeForce/core/async/coroutine/callback_awaiter.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CallbackAwaiterTest, SynchronousCompletionIsVisibleAndFirstCompletionWins) {
    inner::callback_awaiter<int> pending;
    auto complete = pending.handler();
    EXPECT_FALSE(pending.await_ready());
    complete({}, 0);
    complete(make_error_code(errc::invalid_argument), 7);
    ASSERT_TRUE(pending.await_ready());
    auto result = pending.await_resume();
    ASSERT_TRUE(result);
    EXPECT_EQ(*result, 0);
}

TEST(CallbackAwaiterTest, VoidCompletionPreservesErrorCode) {
    inner::callback_awaiter<void> pending;
    pending.handler()(make_error_code(errc::operation_canceled));
    ASSERT_TRUE(pending.await_ready());
    const auto result = pending.await_resume();
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), make_error_code(errc::operation_canceled));
}

TEST(CallbackAwaiterTest, LateCallbackCanOutliveAbandonedAwaiter) {
    inner::callback_awaiter<int>::callback_type complete;
    {
        inner::callback_awaiter<int> pending;
        complete = pending.handler();
    }
    ASSERT_TRUE(complete);
    EXPECT_NO_THROW(complete({}, 9));
    EXPECT_NO_THROW(complete(make_error_code(errc::invalid_argument), 0));
}
