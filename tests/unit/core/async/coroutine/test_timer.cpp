#include <NeForce/core/async/coroutine/timer.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreCoroutineTimerTest, PastAndZeroDeadlinesAreReady) {
    const auto past = steady_clock::now() - seconds(5);
    auto expired = sleep_until(past);
    EXPECT_EQ(expired.when(), past);
    EXPECT_TRUE(expired.await_ready());
    EXPECT_NO_THROW(expired.await_resume());
    EXPECT_TRUE(sleep_for(milliseconds(0)).await_ready());
}

TEST(CoreCoroutineTimerTest, InlineYieldResumesAndNegativeSleepNeedsNoScheduler) {
    auto body = []() -> task<int> {
        co_await sleep_for(seconds(-1));
        co_await yield();
        co_return 91;
    };
    EXPECT_EQ(sync_wait(body()), 91);
}
