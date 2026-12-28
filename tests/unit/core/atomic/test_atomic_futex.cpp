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

    template <uint32_t WaiterBit>
    void publish(atomic_futex<WaiterBit>& word, const uint32_t value) {
        word.store_notify_all(value, memory_order_release);
    }

    template <uint32_t WaiterBit>
    void load_when_not_equal_cases() {
        atomic_futex<WaiterBit> word(0);
        for (int scenario = 0; scenario < 2; ++scenario) {
            publish(word, 0);
            thread waker;
            uint32_t target = 9;
            uint32_t expected = 0;
            if (scenario == 1) {
                target = 0;
                expected = 5;
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 0);
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 5);
                });
            }
            EXPECT_EQ(word.load_when_not_equal(target, memory_order_acquire), expected);
            if (waker.joinable()) {
                waker.join();
            }
            EXPECT_EQ(word.load(memory_order_acquire), expected);
        }
    }

    template <uint32_t WaiterBit>
    void load_when_equal_cases() {
        atomic_futex<WaiterBit> word(0);
        for (int scenario = 0; scenario < 2; ++scenario) {
            publish(word, 0);
            thread waker;
            const uint32_t target = scenario == 0 ? 0 : 5;
            if (scenario == 1) {
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 0);
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 5);
                });
            }
            word.load_when_equal(target, memory_order_acquire);
            if (waker.joinable()) {
                waker.join();
            }
            EXPECT_EQ(word.load(memory_order_acquire), target);
        }
    }

    template <uint32_t WaiterBit>
    void load_when_equal_for_cases() {
        atomic_futex<WaiterBit> word(0);
        for (int scenario = 0; scenario < 4; ++scenario) {
            thread waker;
            uint32_t target = 5;
            bool expected = true;
            milliseconds duration(0);
            if (scenario == 0) {
                publish(word, 5);
            } else if (scenario == 1) {
                publish(word, 0);
                duration = milliseconds(5);
                expected = false;
            } else if (scenario == 2) {
                publish(word, 0);
                duration = milliseconds(1000);
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 0);
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 5);
                });
            } else {
                publish(word, 0);
                duration = milliseconds(1000);
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 5);
                });
            }
            EXPECT_EQ(word.load_when_equal_for(target, memory_order_acquire, duration), expected);
            if (waker.joinable()) {
                waker.join();
            }
        }
    }

    template <uint32_t WaiterBit>
    void system_until_cases() {
        atomic_futex<WaiterBit> word(0);
        for (int scenario = 0; scenario < 4; ++scenario) {
            thread waker;
            uint32_t target = 5;
            bool expected = true;
            system_clock::time_point deadline = system_clock::now() + seconds(2);
            if (scenario == 0) {
                publish(word, 5);
            } else if (scenario == 1) {
                publish(word, 0);
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 0);
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 5);
                });
            } else if (scenario == 2) {
                publish(word, 0);
                deadline = system_clock::now() - seconds(1);
                expected = false;
            } else {
                publish(word, 0);
                deadline = system_clock::now() + milliseconds(5);
                expected = false;
            }
            EXPECT_EQ(word.load_when_equal_until(target, memory_order_acquire, deadline), expected);
            if (waker.joinable()) {
                waker.join();
            }
        }
    }

    template <uint32_t WaiterBit>
    void steady_until_cases() {
        atomic_futex<WaiterBit> word(0);
        for (int scenario = 0; scenario < 4; ++scenario) {
            thread waker;
            uint32_t target = 5;
            bool expected = true;
            steady_clock::time_point deadline = steady_clock::now() + seconds(2);
            if (scenario == 0) {
                publish(word, 5);
            } else if (scenario == 1) {
                publish(word, 0);
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 0);
                    this_thread::sleep_for(milliseconds(20));
                    publish(word, 5);
                });
            } else if (scenario == 2) {
                publish(word, 0);
                deadline = steady_clock::now() - seconds(1);
                expected = false;
            } else {
                publish(word, 0);
                deadline = steady_clock::now() + milliseconds(5);
                expected = false;
            }
            EXPECT_EQ(word.load_when_equal_until(target, memory_order_acquire, deadline), expected);
            if (waker.joinable()) {
                waker.join();
            }
        }
    }

    template <uint32_t WaiterBit>
    void manual_until_cases() {
        atomic_futex<WaiterBit> word(0);
        futex_manual_clock::current() = futex_manual_clock::time_point{};
        for (int scenario = 0; scenario < 3; ++scenario) {
            thread waker;
            uint32_t target = 5;
            bool expected = true;
            futex_manual_clock::time_point deadline = futex_manual_clock::now() + seconds(2);
            if (scenario == 0) {
                publish(word, 5);
            } else if (scenario == 1) {
                publish(word, 0);
                deadline = futex_manual_clock::now() - seconds(1);
                expected = false;
            } else {
                publish(word, 0);
                deadline = futex_manual_clock::now() + milliseconds(20);
                waker = thread([&word] {
                    this_thread::sleep_for(milliseconds(40));
                    publish(word, 5);
                });
            }
            EXPECT_EQ(word.load_when_equal_until(target, memory_order_acquire, deadline), expected);
            if (waker.joinable()) {
                waker.join();
            }
        }
    }
} // namespace


TEST(CoreAtomicFutexTest, InternalWaiterBitIsNotPartOfLoadedValue) {
    atomic_futex<0x100u> word(0x101u);
    EXPECT_EQ(word.load(memory_order_relaxed), 1u);
    for (int scenario = 0; scenario < 2; ++scenario) {
        thread waker;
        const uint32_t target = scenario == 0 ? 2u : 1u;
        const uint32_t expected = scenario == 0 ? 1u : 4u;
        if (scenario == 1) {
            waker = thread([&word] {
                this_thread::sleep_for(milliseconds(20));
                publish(word, 0x104u);
            });
        }
        EXPECT_EQ(word.load_when_not_equal(target, memory_order_acquire), expected);
        if (waker.joinable()) {
            waker.join();
        }
        publish(word, 1u);
    }
    for (int scenario = 0; scenario < 2; ++scenario) {
        thread waker;
        const uint32_t target = scenario == 0 ? 1u : 4u;
        const milliseconds wait_time = scenario == 0 ? milliseconds(0) : milliseconds(1000);
        if (scenario == 1) {
            waker = thread([&word] {
                this_thread::sleep_for(milliseconds(20));
                publish(word, 4u);
            });
        }
        EXPECT_TRUE(word.load_when_equal_for(target, memory_order_acquire, wait_time));
        if (waker.joinable()) {
            waker.join();
        }
        publish(word, 1u);
    }
    publish(word, 2);
    EXPECT_EQ(word.load(memory_order_acquire), 2u);
}

TEST(CoreAtomicFutexTest, LoadWhenNotEqualHandlesImmediateSpuriousAndWake) {
    load_when_not_equal_cases<0x80000000u>();
    load_when_not_equal_cases<0x100u>();
}

TEST(CoreAtomicFutexTest, LoadWhenEqualHandlesImmediateSpuriousAndWake) {
    load_when_equal_cases<0x80000000u>();
    load_when_equal_cases<0x100u>();
}

TEST(CoreAtomicFutexTest, TimedWaitsHandleImmediateTimeoutSpuriousAndWake) {
    load_when_equal_for_cases<0x80000000u>();
    load_when_equal_for_cases<0x100u>();
    system_until_cases<0x80000000u>();
    system_until_cases<0x100u>();
    steady_until_cases<0x80000000u>();
    steady_until_cases<0x100u>();
    manual_until_cases<0x80000000u>();
    manual_until_cases<0x100u>();
}

TEST(CoreAtomicFutexTest, CompareExchangeWrappersUpdateExpected) {
    for (int scenario = 0; scenario < 2; ++scenario) {
        atomic_futex<0x100u> word(scenario == 0 ? 5u : 9u);
        uint32_t expected = scenario == 0 ? 5u : 6u;
        if (scenario == 0) {
            EXPECT_TRUE(word.compare_exchange_strong(expected, 6, memory_order_acq_rel, memory_order_relaxed));
            EXPECT_EQ(expected, 5u);
        } else {
            EXPECT_FALSE(word.compare_exchange_strong(expected, 7, memory_order_acq_rel, memory_order_relaxed));
            EXPECT_EQ(expected, 9u);
        }
        EXPECT_EQ(word.load(memory_order_acquire), scenario == 0 ? 6u : 9u);
    }
}
