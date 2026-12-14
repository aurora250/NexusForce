#include <NeForce/core/atomic/atomic_timed_wait.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(AtomicTimedWaitTest, ExpiredDeadlineEvaluatesPredicateWithoutBlocking) {
    platform_wait_t watched = 7;
    const auto expired = steady_clock::now() - seconds(1);
    EXPECT_TRUE(atomic_wait_address_until(&watched, [&] { return watched == 7; }, expired));
    EXPECT_FALSE(atomic_wait_address_until(&watched, [&] { return watched == 8; }, expired));
}

TEST(AtomicTimedWaitTest, SameClockRoundsFractionalNanosecondsUp) {
    using half_nanoseconds = duration<int64_t, ratio<1, 2000000000>>;
    using precise_point = time_point<steady_clock, half_nanoseconds>;
    EXPECT_EQ(inner::to_wait_clock(precise_point(half_nanoseconds(3))).since_epoch().count(), 2);
    EXPECT_EQ(inner::to_wait_clock(precise_point(half_nanoseconds(-3))).since_epoch().count(), -1);
    EXPECT_EQ(inner::to_wait_clock(precise_point(half_nanoseconds(4))).since_epoch().count(), 2);
}
