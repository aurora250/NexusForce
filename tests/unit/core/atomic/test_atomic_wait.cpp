#include <NeForce/core/atomic/atomic_wait.hpp>
#include <NeForce/core/atomic/atomic_base.hpp>
#include <NeForce/core/time/duration.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename T>
    void notify_address(const T* addr, const bool all) {
        atomic_notify_address(addr, all);
    }

    template <typename T>
    void value_wait_case(T* addr, T old, T target, bool immediate, bool spurious) {
        atomic_store(addr, old, memory_order_release);
        if (immediate) {
            atomic_store(addr, target, memory_order_release);
        }
        thread waker;
        if (!immediate) {
            waker = thread([addr, target, spurious] {
                this_thread::sleep_for(milliseconds(20));
                if (spurious) {
                    notify_address(addr, false);
                    this_thread::sleep_for(milliseconds(20));
                }
                atomic_store(addr, target, memory_order_release);
                notify_address(addr, true);
            });
        }
        atomic_wait_address_v(addr, old, [addr] { return atomic_load(addr, memory_order_acquire); });
        if (waker.joinable()) {
            waker.join();
        }
        EXPECT_EQ(atomic_load(addr, memory_order_acquire), target);
        notify_address(addr, false);
    }

    template <typename T>
    void predicate_wait_case(T* addr, T initial, T target, bool immediate, bool spurious) {
        atomic_store(addr, immediate ? target : initial, memory_order_release);
        thread waker;
        if (!immediate) {
            waker = thread([addr, target, spurious] {
                this_thread::sleep_for(milliseconds(20));
                if (spurious) {
                    notify_address(addr, false);
                    this_thread::sleep_for(milliseconds(20));
                }
                atomic_store(addr, target, memory_order_release);
                notify_address(addr, true);
            });
        }
        atomic_wait_address(addr, [addr, target] { return atomic_load(addr, memory_order_acquire) == target; });
        if (waker.joinable()) {
            waker.join();
        }
        EXPECT_EQ(atomic_load(addr, memory_order_acquire), target);
        notify_address(addr, false);
    }
} // namespace


TEST(CoreAtomicWaitTest, SpinPolicyStopsAfterSixteenChecks) {
    int checks = 0;
    auto pred = [&checks] {
        ++checks;
        return false;
    };
    EXPECT_FALSE(atomic_spin(pred, [] { return false; }));
    EXPECT_EQ(checks, 16);

    int spins = 0;
    auto spin_once = [&spins] { return ++spins == 1; };
    EXPECT_FALSE(atomic_spin(pred, spin_once));
    EXPECT_EQ(checks, 33);
}

TEST(CoreAtomicWaitTest, SpinPolicyRetriesPredicateUntilSatisfied) {
    int checks = 0;
    int spins = 0;
    auto pred = [&checks] { return ++checks > 17; };
    auto spin = [&spins] { return ++spins < 3; };
    EXPECT_TRUE(atomic_spin(pred, spin));
    EXPECT_EQ(checks, 18);
    EXPECT_EQ(spins, 2);
}

TEST(CoreAtomicWaitTest, SpinChecksYieldLoopUntilPredicateSatisfied) {
    int checks = 0;
    auto pred = [&checks] { return ++checks > 13; };
    EXPECT_TRUE(atomic_spin(pred));
    EXPECT_EQ(checks, 14);
}

TEST(CoreAtomicWaitTest, WaiterPoolNotifyHonorsBareAndWaitingState) {
    inner::waiter_pool_base pool;
    platform_wait_t outside = 0;
    for (int waiting = 0; waiting < 2; ++waiting) {
        if (waiting != 0) {
            pool.waiter_enter_wait();
            EXPECT_TRUE(pool.waiter_waiting());
        }
        for (int bare = 0; bare < 2; ++bare) {
            const platform_wait_t before = pool.value;
            pool.waiter_notify(&pool.value, false, bare != 0);
            EXPECT_EQ(pool.value, before + 1);
            pool.waiter_notify(&outside, bare != 0, bare != 0);
        }
        if (waiting != 0) {
            pool.waiter_leave_wait();
        }
        EXPECT_FALSE(pool.waiter_waiting());
    }
}

TEST(CoreAtomicWaitTest, ValueWaitHandlesImmediateDelayedAndSpuriousWakes) {
    platform_wait_t narrow = 0;
    unsigned long long wide = 0;
    for (int scenario = 0; scenario < 3; ++scenario) {
        const bool immediate = scenario == 0;
        const bool spurious = scenario == 2;
        value_wait_case(&narrow, static_cast<platform_wait_t>(0), static_cast<platform_wait_t>(7), immediate, spurious);
        value_wait_case(&wide, 0ull, 9ull, immediate, spurious);
    }
}

TEST(CoreAtomicWaitTest, PredicateWaitHandlesImmediateDelayedAndSpuriousWakes) {
    platform_wait_t narrow = 0;
    unsigned long long wide = 0;
    for (int scenario = 0; scenario < 3; ++scenario) {
        const bool immediate = scenario == 0;
        const bool spurious = scenario == 2;
        predicate_wait_case(&narrow, static_cast<platform_wait_t>(0), static_cast<platform_wait_t>(5), immediate,
                            spurious);
        predicate_wait_case(&wide, 0ull, 6ull, immediate, spurious);
    }
}

TEST(CoreAtomicWaitTest, ChangedValueAndSatisfiedPredicateReturnImmediately) {
    platform_wait_t word = 5;
    int observations = 0;
    atomic_wait_address_v(&word, platform_wait_t{4}, [&] {
        ++observations;
        return atomic_load(&word, memory_order_acquire);
    });
    EXPECT_GE(observations, 1);
    atomic_wait_address(&word, [&] {
        ++observations;
        return atomic_load(&word, memory_order_acquire) == 5;
    });
    EXPECT_GE(observations, 2);
    EXPECT_NO_THROW(notify_address(&word, false));
    EXPECT_NO_THROW(notify_address(&word, true));
    EXPECT_EQ(word, 5);
}
