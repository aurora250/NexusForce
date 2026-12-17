#include <NeForce/core/atomic/atomic_futex.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct futex_manual_clock {
        using duration = steady_clock::duration;
        using rep = duration::rep;
        using period = duration::period;
        using time_point = neforce::time_point<futex_manual_clock>;

        static time_point& current() noexcept {
            static time_point value{};
            return value;
        }
        static time_point now() noexcept { return current(); }
    };
} // namespace


TEST(CoreAtomicFutexTest, InternalWaiterBitIsNotPartOfLoadedValue) {
    atomic_futex<0x100u> word(0x101u);
    EXPECT_EQ(word.load(memory_order_relaxed), 1u);
    EXPECT_EQ(word.load_when_not_equal(2, memory_order_acquire), 1u);
    EXPECT_TRUE(word.load_when_equal_for(1, memory_order_acquire, milliseconds(0)));
    EXPECT_FALSE(word.load_when_equal_for(2, memory_order_acquire, milliseconds(0)));
    word.store_notify_all(2, memory_order_release);
    EXPECT_EQ(word.load(memory_order_acquire), 2u);
}

TEST(CoreAtomicFutexTest, PublishedValueIsVisibleToTimedWaiter) {
    atomic_futex<> word(0);
    bool matched = false;
    thread worker([&] { matched = word.load_when_equal_for(1, memory_order_acquire, seconds(5)); });
    word.store_notify_all(1, memory_order_release);
    worker.join();
    EXPECT_TRUE(matched);
}

TEST(CoreAtomicFutexTest, WaitAndTimeoutPathCoverage) {
    {
        atomic_futex<> word(0);
        thread worker([&] {
            this_thread::sleep_for(milliseconds(5));
            word.store_notify_all(3, memory_order_release);
        });
        word.load_when_equal(3, memory_order_acquire);
        worker.join();
        EXPECT_EQ(word.load(memory_order_acquire), 3u);
    }
    {
        atomic_futex<> word(0);
        thread worker([&] {
            this_thread::sleep_for(milliseconds(5));
            word.store_notify_all(4, memory_order_release);
        });
        EXPECT_TRUE(word.load_when_equal_until(4, memory_order_acquire, system_clock::now() + seconds(1)));
        worker.join();
    }
    {
        atomic_futex<> word(0);
        thread worker([&] {
            this_thread::sleep_for(milliseconds(5));
            word.store_notify_all(9, memory_order_release);
        });
        EXPECT_EQ(word.load_when_not_equal(0, memory_order_acquire), 9u);
        worker.join();
    }
    {
        atomic_futex<0x100u> word(4);
        EXPECT_TRUE(word.load_when_equal_until(4, memory_order_acquire, steady_clock::now() + seconds(1)));
        EXPECT_TRUE(word.load_when_equal_until(4, memory_order_acquire, system_clock::now() + seconds(1)));
        EXPECT_FALSE(word.load_when_equal_until(99, memory_order_acquire, steady_clock::now() - seconds(1)));
        EXPECT_FALSE(word.load_when_equal_until(99, memory_order_acquire, system_clock::now() - seconds(1)));
        EXPECT_FALSE(word.load_when_equal_for(99, memory_order_acquire, milliseconds(0)));
        EXPECT_TRUE(word.load_when_equal_for(4, memory_order_acquire, milliseconds(0)));
        EXPECT_EQ(word.load_when_not_equal(99, memory_order_acquire), 4u);
        word.load_when_equal(4, memory_order_acquire);
        EXPECT_EQ(word.load(memory_order_acquire), 4u);
    }
    {
        atomic_futex<0x100u> word(4);
        futex_manual_clock::current() = futex_manual_clock::now();
        EXPECT_FALSE(word.load_when_equal_until(99, memory_order_acquire, futex_manual_clock::now() - seconds(1)));
        EXPECT_TRUE(word.load_when_equal_until(4, memory_order_acquire, futex_manual_clock::now() + seconds(1)));
    }
    {
        atomic_futex<0x100u> word(5);
        uint32_t expected = 5;
        EXPECT_TRUE(word.compare_exchange_strong(expected, 6, memory_order_acq_rel, memory_order_relaxed));
        EXPECT_EQ(expected, 5u);
        expected = 9;
        EXPECT_FALSE(word.compare_exchange_strong(expected, 7, memory_order_acq_rel, memory_order_relaxed));
        EXPECT_EQ(expected, 6u);
        EXPECT_EQ(word.load(memory_order_acquire), 6u);
    }
}
