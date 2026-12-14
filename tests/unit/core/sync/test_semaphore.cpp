#include <NeForce/core/sync/semaphore.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreSemaphoreTest, BatchReleaseProducesExactlyThatManyPermits) {
    semaphore permits(0, 3);
    EXPECT_FALSE(permits.try_acquire());
    permits.release(3);
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(permits.try_acquire()) << i;
    }
    EXPECT_FALSE(permits.try_acquire_for(milliseconds(0)));
    permits.release();
    EXPECT_TRUE(permits.try_acquire());
    EXPECT_FALSE(permits.try_acquire());
}

TEST(CoreSemaphoreTest, AtomicSemaphorePollAndTimeoutDoNotConsumeAnAbsentPermit) {
    atomic_semaphore<3> permits(1);
    EXPECT_TRUE(permits.try_acquire());
    EXPECT_FALSE(permits.try_acquire_for(milliseconds(1)));
    permits.release(2);
    EXPECT_TRUE(permits.try_acquire_for(seconds(1)));
    EXPECT_TRUE(permits.try_acquire());
    EXPECT_FALSE(permits.try_acquire());
}
