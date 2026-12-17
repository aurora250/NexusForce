#include <NeForce/core/sync/semaphore.hpp>
#include <NeForce/core/exception/system_exception.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/time/duration.hpp>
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

TEST(CoreSemaphoreTest, AtomicSemaphoreReleaseWithExistingPermitsAndBlockingAcquire) {
    atomic_semaphore<3> permits(2);
    permits.release();
    EXPECT_TRUE(permits.try_acquire());
    EXPECT_TRUE(permits.try_acquire());
    EXPECT_TRUE(permits.try_acquire());
    EXPECT_FALSE(permits.try_acquire());
    EXPECT_EQ(atomic_semaphore<3>::max(), 3);

    atomic_semaphore<3> blocking(0);
    bool acquired = false;
    thread waiter([&] {
        blocking.acquire();
        acquired = true;
    });
    permits.release(2);
    blocking.release();
    waiter.join();
    EXPECT_TRUE(acquired);
    EXPECT_FALSE(blocking.try_acquire_until(steady_clock::now() - seconds(1)));
    blocking.release();
    EXPECT_TRUE(blocking.try_acquire_until(steady_clock::now() - seconds(1)));
    EXPECT_FALSE(blocking.try_acquire_until(system_clock::now() + seconds(1)));
    blocking.release();
    EXPECT_TRUE(blocking.try_acquire_until(system_clock::now() + seconds(1)));
}

TEST(CoreSemaphoreTest, SystemSemaphoreValuesBlockingAndInvalidRelease) {
    semaphore permits(1);
    EXPECT_EQ(permits.value(), 1);
    permits.acquire();
    EXPECT_EQ(permits.value(), 0);
    EXPECT_FALSE(permits.try_acquire());
    EXPECT_FALSE(permits.try_acquire_for(milliseconds(1)));
    EXPECT_FALSE(permits.try_acquire_until(steady_clock::now() - seconds(1)));
    EXPECT_THROW(permits.release(0), system_exception);
    EXPECT_THROW(permits.release(-2), system_exception);
    permits.release(2);
    EXPECT_EQ(permits.value(), 2);
    EXPECT_TRUE(permits.try_acquire_until(steady_clock::now() - seconds(1)));
    EXPECT_TRUE(permits.try_acquire_until(system_clock::now() + seconds(1)));
    EXPECT_FALSE(permits.try_acquire());

    semaphore blocking(0);
    bool acquired = false;
    thread waiter([&] {
        blocking.acquire();
        acquired = true;
    });
    blocking.release();
    waiter.join();
    EXPECT_TRUE(acquired);
}
