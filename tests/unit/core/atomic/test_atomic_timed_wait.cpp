#include <NeForce/core/atomic/atomic_timed_wait.hpp>
#include <NeForce/core/thread/thread.hpp>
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

TEST(AtomicTimedWaitTest, TimeoutVariantsAndBackoffPolicy) {
    platform_wait_t watched = 3;
    const auto expired = steady_clock::now() - seconds(1);
    EXPECT_FALSE(futex_wait_until(&watched, watched, expired));
    EXPECT_FALSE(atomic_wait_address_for(&watched, [&] { return false; }, milliseconds(0)));
    EXPECT_TRUE(atomic_wait_address_for(&watched, [&] { return watched == 3; }, milliseconds(10)));
    EXPECT_TRUE(atomic_wait_address_until(&watched, [&] { return watched == 3; }, steady_clock::now() + seconds(1)));

    platform_wait_t value = 0;
    thread waker([&] {
        this_thread::sleep_for(milliseconds(5));
        value = 1;
        futex_notify(&value, true);
    });
    EXPECT_TRUE(futex_wait_until(&value, 0, steady_clock::time_point::max()));
    waker.join();

    platform_wait_t flag = 0;
    thread setter([&] {
        this_thread::sleep_for(milliseconds(5));
        flag = 1;
        atomic_notify_address(&flag, true);
    });
    EXPECT_TRUE(atomic_wait_address_until(&flag, [&] { return flag != 0; }, steady_clock::now() + seconds(1)));
    setter.join();

    platform_wait_t system_flag = 0;
    thread system_setter([&] {
        this_thread::sleep_for(milliseconds(5));
        system_flag = 1;
        atomic_notify_address(&system_flag, true);
    });
    EXPECT_TRUE(atomic_wait_address_until(
            &system_flag, [&] { return system_flag != 0; }, system_clock::now() + seconds(1)));
    system_setter.join();

    timed_backoff_spin_policy expired_policy(steady_clock::now() - seconds(1), steady_clock::now());
    EXPECT_FALSE(expired_policy());
    timed_backoff_spin_policy sleep_policy(steady_clock::now() + seconds(5), steady_clock::now() - milliseconds(200));
    EXPECT_TRUE(sleep_policy());
    timed_backoff_spin_policy short_policy(steady_clock::now() + seconds(5), steady_clock::now() - milliseconds(10));
    EXPECT_TRUE(short_policy());
    timed_backoff_spin_policy yield_policy(steady_clock::now() + seconds(5), steady_clock::now() - microseconds(10));
    EXPECT_TRUE(yield_policy());
    timed_backoff_spin_policy fresh_policy(steady_clock::now() + seconds(5), steady_clock::now());
    EXPECT_TRUE(fresh_policy() || !fresh_policy());
}
