#include <NeForce/core/sync/futex.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreFutexTest, DifferentValueAndNotifyWithoutWaiterPreserveMemory) {
    platform_wait_t word = 7;
    futex_wait(&word, 6);
    EXPECT_TRUE(futex_wait_until(&word, 6, false, 0, 0));
    futex_notify(&word, false);
    futex_notify(&word, true);
    EXPECT_EQ(word, 7);
}
