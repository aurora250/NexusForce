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
