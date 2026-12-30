#include <NeForce/core/atomic/atomic_timed_wait.hpp>
#include <NeForce/core/atomic/atomic_base.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct manual_clock {
        using duration = steady_clock::duration;
        using rep = duration::rep;
        using period = duration::period;
        using time_point = neforce::time_point<manual_clock>;

        static time_point& current() noexcept {
            static time_point value{};
            return value;
        }
        static time_point now() noexcept { return current(); }
    };

    template <typename T>
    void notify_address(const T* addr, const bool all) {
        atomic_notify_address(addr, all);
    }

    template <typename T>
    bool value_until_case(T* addr, T old, T start, T target, milliseconds timeout, bool wake) {
        atomic_store(addr, start, memory_order_release);
        thread waker;
        if (wake) {
            waker = thread([addr, target] {
                this_thread::sleep_for(milliseconds(20));
                atomic_store(addr, target, memory_order_release);
                notify_address(addr, true);
            });
        }
        const auto deadline = steady_clock::now() + timeout;
        const bool result = atomic_wait_address_until_v(
                addr, static_cast<T>(old), [addr] { return atomic_load(addr, memory_order_acquire); }, deadline);
        if (waker.joinable()) {
            waker.join();
        }
        notify_address(addr, false);
        return result;
    }

    template <typename T>
    bool value_for_case(T* addr, T old, T start, T target, milliseconds timeout, bool wake) {
        atomic_store(addr, start, memory_order_release);
        thread waker;
        if (wake) {
            waker = thread([addr, target] {
                this_thread::sleep_for(milliseconds(20));
                atomic_store(addr, target, memory_order_release);
                notify_address(addr, true);
            });
        }
        const bool result = atomic_wait_address_for_v(
                addr, static_cast<T>(old), [addr] { return atomic_load(addr, memory_order_acquire); }, timeout);
        if (waker.joinable()) {
            waker.join();
        }
        notify_address(addr, false);
        return result;
    }

    template <typename Clock, typename T>
    bool predicate_until_case(T* addr, T start, T target, milliseconds timeout, int mode) {
        atomic_store(addr, start, memory_order_release);
        thread waker;
        if (mode != 0) {
            waker = thread([addr, target, mode] {
                this_thread::sleep_for(milliseconds(20));
                if (mode == 2) {
                    notify_address(addr, false);
                    this_thread::sleep_for(milliseconds(20));
                }
                atomic_store(addr, target, memory_order_release);
                notify_address(addr, true);
            });
        }
        const auto deadline = Clock::now() + timeout;
        const bool result = atomic_wait_address_until(
                addr, [addr, target] { return atomic_load(addr, memory_order_acquire) == target; }, deadline);
        if (waker.joinable()) {
            waker.join();
        }
        notify_address(addr, false);
        return result;
    }

    template <typename T>
    bool predicate_for_case(T* addr, T start, T target, milliseconds timeout, int mode) {
        atomic_store(addr, start, memory_order_release);
        thread waker;
        if (mode != 0) {
            waker = thread([addr, target, mode] {
                this_thread::sleep_for(milliseconds(20));
                if (mode == 2) {
                    notify_address(addr, false);
                    this_thread::sleep_for(milliseconds(20));
                }
                atomic_store(addr, target, memory_order_release);
                notify_address(addr, true);
            });
        }
        const bool result = atomic_wait_address_for(
                addr, [addr, target] { return atomic_load(addr, memory_order_acquire) == target; }, timeout);
        if (waker.joinable()) {
            waker.join();
        }
        notify_address(addr, false);
        return result;
    }
} // namespace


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

TEST(AtomicTimedWaitTest, ValueWaitUntilCoversImmediateTimeoutAndWake) {
    for (int scenario = 0; scenario < 3; ++scenario) {
        const bool immediate = scenario == 0;
        const bool wake = scenario == 2;
        const milliseconds timeout = immediate ? milliseconds(0) : (wake ? milliseconds(1000) : milliseconds(5));
        platform_wait_t narrow = 0;
        unsigned long long wide = 0;
        EXPECT_EQ(value_until_case(&narrow, static_cast<platform_wait_t>(0),
                                   static_cast<platform_wait_t>(immediate ? 7 : 0), static_cast<platform_wait_t>(7),
                                   timeout, wake),
                  immediate || wake);
        EXPECT_EQ(value_until_case(&wide, 0ull, immediate ? 9ull : 0ull, 9ull, timeout, wake), immediate || wake);
    }
}

TEST(AtomicTimedWaitTest, ValueWaitForCoversImmediateZeroTimeoutAndWake) {
    for (int scenario = 0; scenario < 4; ++scenario) {
        const bool immediate = scenario == 0;
        const bool zero = scenario == 1;
        const bool wake = scenario == 3;
        const milliseconds timeout =
                immediate || zero ? milliseconds(0) : (wake ? milliseconds(1000) : milliseconds(5));
        platform_wait_t narrow = 0;
        unsigned long long wide = 0;
        EXPECT_EQ(value_for_case(&narrow, static_cast<platform_wait_t>(0),
                                 static_cast<platform_wait_t>(immediate ? 7 : 0), static_cast<platform_wait_t>(7),
                                 timeout, wake),
                  immediate || wake);
        EXPECT_EQ(value_for_case(&wide, 0ull, immediate ? 9ull : 0ull, 9ull, timeout, wake), immediate || wake);
    }
}

TEST(AtomicTimedWaitTest, PredicateWaitUntilCoversImmediateTimeoutSpuriousAndWake) {
    for (int scenario = 0; scenario < 4; ++scenario) {
        const bool immediate = scenario == 0;
        const int mode = scenario == 0 ? 0 : (scenario == 1 ? 0 : (scenario == 2 ? 2 : 1));
        const milliseconds timeout =
                immediate ? milliseconds(0) : (scenario == 1 ? milliseconds(5) : milliseconds(1000));
        platform_wait_t narrow = 0;
        unsigned long long wide = 0;
        EXPECT_EQ(predicate_until_case<steady_clock>(&narrow, static_cast<platform_wait_t>(immediate ? 5 : 0),
                                                     static_cast<platform_wait_t>(5), timeout, mode),
                  immediate || mode != 0);
        EXPECT_EQ(predicate_until_case<steady_clock>(&wide, static_cast<unsigned long long>(immediate ? 6 : 0),
                                                     static_cast<unsigned long long>(6), timeout, mode),
                  immediate || mode != 0);
        EXPECT_EQ(predicate_until_case<system_clock>(&narrow, static_cast<platform_wait_t>(immediate ? 5 : 0),
                                                     static_cast<platform_wait_t>(5), timeout, mode),
                  immediate || mode != 0);
        EXPECT_EQ(predicate_until_case<system_clock>(&wide, static_cast<unsigned long long>(immediate ? 6 : 0),
                                                     static_cast<unsigned long long>(6), timeout, mode),
                  immediate || mode != 0);
    }
}

TEST(AtomicTimedWaitTest, PredicateWaitForCoversImmediateZeroTimeoutSpuriousAndWake) {
    for (int scenario = 0; scenario < 5; ++scenario) {
        const bool immediate = scenario == 0;
        const bool zero = scenario == 1;
        const int mode = scenario <= 1 ? 0 : (scenario == 2 ? 0 : (scenario == 3 ? 2 : 1));
        const milliseconds timeout =
                immediate || zero ? milliseconds(0) : (scenario == 2 ? milliseconds(5) : milliseconds(1000));
        platform_wait_t narrow = 0;
        unsigned long long wide = 0;
        EXPECT_EQ(predicate_for_case(&narrow, static_cast<platform_wait_t>(immediate ? 5 : 0),
                                     static_cast<platform_wait_t>(5), timeout, mode),
                  immediate || mode != 0);
        EXPECT_EQ(predicate_for_case(&wide, static_cast<unsigned long long>(immediate ? 6 : 0),
                                     static_cast<unsigned long long>(6), timeout, mode),
                  immediate || mode != 0);
    }
}

TEST(AtomicTimedWaitTest, ManualClockFutexWaitCoversTimeoutAndWake) {
    platform_wait_t watched = 5;
    manual_clock::current() = manual_clock::time_point{};
    for (int scenario = 0; scenario < 3; ++scenario) {
        watched = 5;
        thread waker;
        manual_clock::time_point deadline = manual_clock::now();
        bool expected = false;
        if (scenario == 1) {
            deadline = manual_clock::now() + milliseconds(1);
            expected = true;
        } else if (scenario == 2) {
            deadline = manual_clock::now() + seconds(2);
            waker = thread([&watched] {
                this_thread::sleep_for(milliseconds(20));
                watched = 6;
                futex_notify(&watched, true);
            });
            expected = false;
        }
        EXPECT_EQ(futex_wait_until(&watched, 5, deadline), expected);
        if (waker.joinable()) {
            waker.join();
        }
    }
}

TEST(AtomicTimedWaitTest, MaxTimeoutWaitsUntilNotified) {
    platform_wait_t watched = 5;
    thread waker([&watched] {
        this_thread::sleep_for(milliseconds(20));
        watched = 6;
        futex_notify(&watched, true);
    });
    EXPECT_TRUE(futex_wait_until(&watched, 5, steady_clock::time_point::max()));
    waker.join();
}

TEST(AtomicTimedWaitTest, BackoffPolicyCoversElapsedThresholds) {
    timed_backoff_spin_policy expired_policy(steady_clock::now() - seconds(1), steady_clock::now());
    EXPECT_FALSE(expired_policy());
    timed_backoff_spin_policy sleep_policy(steady_clock::now() + seconds(5), steady_clock::now() - milliseconds(200));
    EXPECT_TRUE(sleep_policy());
    timed_backoff_spin_policy short_policy(steady_clock::now() + seconds(5), steady_clock::now() - milliseconds(10));
    EXPECT_TRUE(short_policy());
    timed_backoff_spin_policy yield_policy(steady_clock::now() + seconds(5), steady_clock::now() - microseconds(10));
    EXPECT_TRUE(yield_policy());
    timed_backoff_spin_policy fresh_policy(steady_clock::now() + seconds(5), steady_clock::now() + seconds(1));
    EXPECT_FALSE(fresh_policy());
}
