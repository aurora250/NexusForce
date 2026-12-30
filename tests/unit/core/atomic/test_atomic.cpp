#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/duration.hpp>
#include <helper/valgrind.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename Atomic>
    void notify_one_of(Atomic& value) {
        value.notify_one();
    }

    template <typename Atomic>
    void notify_all_of(Atomic& value) {
        value.notify_all();
    }

    template <typename Atomic>
    void exercise_wait_notify(Atomic& value, const typename Atomic::value_type old,
                              const typename Atomic::value_type target) {
        for (int scenario = 0; scenario < 3; ++scenario) {
            const bool immediate = scenario == 0;
            const bool spurious = scenario == 2;
            value.store(old, memory_order_release);
            if (immediate) {
                value.store(target, memory_order_release);
            }
            thread waker;
            if (!immediate) {
                waker = thread([&value, target, spurious] {
                    this_thread::sleep_for(milliseconds(20));
                    if (spurious) {
                        notify_one_of(value);
                        this_thread::sleep_for(milliseconds(20));
                    }
                    value.store(target, memory_order_release);
                    notify_all_of(value);
                });
            }
            value.wait(old, memory_order_acquire);
            if (waker.joinable()) {
                waker.join();
            }
            EXPECT_EQ(value.load(memory_order_acquire), target);
            notify_one_of(value);
            notify_all_of(value);
        }
    }

    template <typename AtomicFloat>
    void contend_float_fetch_add(AtomicFloat& value, const typename AtomicFloat::value_type start, const int loops) {
        value.store(start, memory_order_release);
        auto increment = [&value, loops] {
            for (int i = 0; i < loops; ++i) {
                value.fetch_add(typename AtomicFloat::value_type(1), memory_order_relaxed);
            }
        };
        thread first(increment);
        thread second(increment);
        thread third(increment);
        increment();
        first.join();
        second.join();
        third.join();
    }

    template <typename AtomicFloat>
    void contend_float_fetch_sub(AtomicFloat& value, const typename AtomicFloat::value_type start, const int loops) {
        value.store(start, memory_order_release);
        auto decrement = [&value, loops] {
            for (int i = 0; i < loops; ++i) {
                value.fetch_sub(typename AtomicFloat::value_type(1), memory_order_relaxed);
            }
        };
        thread first(decrement);
        thread second(decrement);
        thread third(decrement);
        decrement();
        first.join();
        second.join();
        third.join();
    }

    template <typename AtomicFloat>
    void contend_float_add_assign(AtomicFloat& value, const typename AtomicFloat::value_type start, const int loops) {
        value.store(start, memory_order_release);
        auto increment = [&value, loops] {
            for (int i = 0; i < loops; ++i) {
                value += typename AtomicFloat::value_type(1);
            }
        };
        thread first(increment);
        thread second(increment);
        thread third(increment);
        increment();
        first.join();
        second.join();
        third.join();
    }

    template <typename AtomicFloat>
    void contend_float_sub_assign(AtomicFloat& value, const typename AtomicFloat::value_type start, const int loops) {
        value.store(start, memory_order_release);
        auto decrement = [&value, loops] {
            for (int i = 0; i < loops; ++i) {
                value -= typename AtomicFloat::value_type(1);
            }
        };
        thread first(decrement);
        thread second(decrement);
        thread third(decrement);
        decrement();
        first.join();
        second.join();
        third.join();
    }

    template <typename AtomicPointer>
    void contend_pointer_fetch_add(AtomicPointer& pointer, const int loops) {
        auto increment = [&pointer, loops] {
            for (int i = 0; i < loops; ++i) {
                pointer.fetch_add(1, memory_order_relaxed);
            }
        };
        thread first(increment);
        thread second(increment);
        thread third(increment);
        increment();
        first.join();
        second.join();
        third.join();
    }

    template <typename AtomicPointer>
    void contend_pointer_fetch_sub(AtomicPointer& pointer, const int loops) {
        auto decrement = [&pointer, loops] {
            for (int i = 0; i < loops; ++i) {
                pointer.fetch_sub(1, memory_order_relaxed);
            }
        };
        thread first(decrement);
        thread second(decrement);
        thread third(decrement);
        decrement();
        first.join();
        second.join();
        third.join();
    }

    struct atomic_payload {
        int first;
        int second;

        bool operator==(const atomic_payload& other) const noexcept {
            return first == other.first && second == other.second;
        }
    };

    template <typename T>
    void exercise_integral_specialization() {
        atomic<T> value(static_cast<T>(1));
        EXPECT_EQ(static_cast<T>(value), static_cast<T>(1));
        value.store(static_cast<T>(2), memory_order_release);
        EXPECT_EQ(value.load(memory_order_acquire), static_cast<T>(2));
        value = static_cast<T>(3);
        EXPECT_EQ(static_cast<T>(value), static_cast<T>(3));
        EXPECT_EQ(value.exchange(static_cast<T>(4), memory_order_acq_rel), static_cast<T>(3));
        T expected = static_cast<T>(4);
        EXPECT_TRUE(
                value.compare_exchange_strong(expected, static_cast<T>(5), memory_order_acq_rel, memory_order_acquire));
        expected = static_cast<T>(1);
        EXPECT_FALSE(
                value.compare_exchange_weak(expected, static_cast<T>(6), memory_order_acq_rel, memory_order_acquire));
        EXPECT_EQ(expected, static_cast<T>(5));
        EXPECT_EQ(value.fetch_add(static_cast<T>(1), memory_order_relaxed), static_cast<T>(5));
        EXPECT_EQ(value.fetch_sub(static_cast<T>(1), memory_order_relaxed), static_cast<T>(6));
        value.store(static_cast<T>(2), memory_order_relaxed);
        EXPECT_EQ(value++, static_cast<T>(2));
        EXPECT_EQ(++value, static_cast<T>(4));
        EXPECT_EQ(value--, static_cast<T>(4));
        EXPECT_EQ(--value, static_cast<T>(2));
        EXPECT_EQ(value += static_cast<T>(3), static_cast<T>(5));
        EXPECT_EQ(value -= static_cast<T>(2), static_cast<T>(3));
        EXPECT_EQ(value &= static_cast<T>(1), static_cast<T>(1));
        EXPECT_EQ(value |= static_cast<T>(2), static_cast<T>(3));
        EXPECT_EQ(value ^= static_cast<T>(1), static_cast<T>(2));
        EXPECT_TRUE(atomic<T>::is_always_lock_free);
    }

    template <typename T>
    void exercise_float_specialization() {
        atomic<T> value(T(1.5));
        EXPECT_EQ(static_cast<T>(value), T(1.5));
        value.store(T(2.5), memory_order_release);
        EXPECT_EQ(value.load(memory_order_acquire), T(2.5));
        value = T(3.5);
        EXPECT_EQ(static_cast<T>(value), T(3.5));
        EXPECT_EQ(value.exchange(T(4.5), memory_order_acq_rel), T(3.5));
        constexpr bool check_cas_success = !(is_same_v<T, long double> && sizeof(long double) == 16);
        T expected = value.load(memory_order_acquire);
        if constexpr (check_cas_success) {
            EXPECT_TRUE(value.compare_exchange_strong(expected, T(5.5), memory_order_acq_rel, memory_order_acquire));
        } else {
            value.store(T(5.5), memory_order_release);
        }
        expected = T(1.0);
        EXPECT_FALSE(value.compare_exchange_weak(expected, T(6.5), memory_order_acq_rel, memory_order_acquire));
        if constexpr (check_cas_success) {
            EXPECT_EQ(expected, T(5.5));
        }
        value.store(T(1.0), memory_order_relaxed);
        EXPECT_EQ(value.fetch_add(T(1.0), memory_order_relaxed), T(1.0));
        EXPECT_EQ(value.load(), T(2.0));
        EXPECT_EQ(value.fetch_sub(T(1.0), memory_order_relaxed), T(2.0));
        EXPECT_EQ(value.load(), T(1.0));
        value.store(T(1.0), memory_order_relaxed);
        EXPECT_EQ(value += T(1.0), T(2.0));
        EXPECT_EQ(value -= T(0.5), T(1.5));

        volatile atomic<T>& volatile_value = value;
        volatile_value = T(2.5);
        EXPECT_EQ(static_cast<T>(volatile_value), T(2.5));
        EXPECT_EQ(volatile_value.load(), T(2.5));
        volatile_value.store(T(3.5));
        EXPECT_EQ(volatile_value.exchange(T(4.5)), T(3.5));
        expected = volatile_value.load(memory_order_acquire);
        if constexpr (check_cas_success) {
            EXPECT_TRUE(volatile_value.compare_exchange_strong(expected, T(5.5), memory_order_acq_rel,
                                                               memory_order_acquire));
        } else {
            volatile_value.store(T(5.5), memory_order_release);
        }
        expected = T(1.0);
        EXPECT_FALSE(
                volatile_value.compare_exchange_weak(expected, T(6.5), memory_order_acq_rel, memory_order_acquire));
        if constexpr (check_cas_success) {
            EXPECT_EQ(expected, T(5.5));
        }
        expected = volatile_value.load(memory_order_acquire);
        if constexpr (check_cas_success) {
            EXPECT_TRUE(
                    volatile_value.compare_exchange_weak(expected, T(6.5), memory_order_acq_rel, memory_order_acquire));
        } else {
            volatile_value.store(T(6.5), memory_order_release);
        }
        EXPECT_EQ(volatile_value.fetch_add(T(1.0), memory_order_relaxed), T(6.5));
        EXPECT_EQ(volatile_value.fetch_sub(T(0.5), memory_order_relaxed), T(7.5));
        EXPECT_EQ(volatile_value += T(1.0), T(8.0));
        EXPECT_EQ(volatile_value -= T(2.0), T(6.0));
        EXPECT_EQ(atomic<T>::is_lock_free(), (is_always_lock_free<sizeof(T), alignof(T)>()));
        if constexpr (check_cas_success) {
            exercise_wait_notify(value, T(6.0), T(9.0));

            atomic<T> contended(T(0));
            contend_float_fetch_add(contended, T(0), 1000);
            EXPECT_EQ(contended.load(), T(4000));
            contend_float_fetch_sub(contended, T(4000), 1000);
            EXPECT_EQ(contended.load(), T(0));
            contend_float_add_assign(contended, T(0), 1000);
            EXPECT_EQ(contended.load(), T(4000));
            contend_float_sub_assign(contended, T(4000), 1000);
            EXPECT_EQ(contended.load(), T(0));
        }
    }
} // namespace


TEST(CoreAtomicTest, GenericAtomicOperationsAndVolatileAccess) {
    atomic<atomic_payload> value(atomic_payload{1, 2});
    EXPECT_EQ(static_cast<atomic_payload>(value), (atomic_payload{1, 2}));
    value.store(atomic_payload{3, 4}, memory_order_release);
    EXPECT_EQ(value.load(memory_order_acquire), (atomic_payload{3, 4}));
    value = atomic_payload{5, 6};
    EXPECT_EQ(value.load(), (atomic_payload{5, 6}));
    EXPECT_EQ(value.exchange(atomic_payload{7, 8}, memory_order_acq_rel), (atomic_payload{5, 6}));
    atomic_payload expected{7, 8};
    EXPECT_TRUE(
            value.compare_exchange_strong(expected, atomic_payload{9, 10}, memory_order_acq_rel, memory_order_acquire));
    expected = atomic_payload{1, 2};
    EXPECT_FALSE(
            value.compare_exchange_weak(expected, atomic_payload{11, 12}, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, (atomic_payload{9, 10}));
    while (!value.compare_exchange_weak(expected, atomic_payload{13, 14})) {
        expected = value.load();
    }

    volatile atomic<atomic_payload>& volatile_value = value;
    volatile_value = atomic_payload{15, 16};
    EXPECT_EQ(static_cast<atomic_payload>(volatile_value), (atomic_payload{15, 16}));
    volatile_value.store(atomic_payload{17, 18}, memory_order_release);
    EXPECT_EQ(volatile_value.load(memory_order_acquire), (atomic_payload{17, 18}));
    EXPECT_EQ(volatile_value.exchange(atomic_payload{19, 20}, memory_order_acq_rel), (atomic_payload{17, 18}));
    atomic_payload volatile_expected{19, 20};
    EXPECT_TRUE(volatile_value.compare_exchange_strong(volatile_expected, atomic_payload{21, 22}, memory_order_acq_rel,
                                                       memory_order_acquire));
    volatile_expected = atomic_payload{1, 2};
    EXPECT_FALSE(volatile_value.compare_exchange_weak(volatile_expected, atomic_payload{23, 24}, memory_order_acq_rel,
                                                      memory_order_acquire));
    EXPECT_EQ(volatile_expected, (atomic_payload{21, 22}));
    EXPECT_TRUE(atomic<atomic_payload>::is_lock_free());
}

TEST(CoreAtomicTest, IntegralAtomicSpecializations) {
    exercise_integral_specialization<char>();
    exercise_integral_specialization<signed char>();
    exercise_integral_specialization<unsigned char>();
    exercise_integral_specialization<short>();
    exercise_integral_specialization<unsigned short>();
    exercise_integral_specialization<int>();
    exercise_integral_specialization<unsigned int>();
    exercise_integral_specialization<long>();
    exercise_integral_specialization<unsigned long>();
    exercise_integral_specialization<long long>();
    exercise_integral_specialization<unsigned long long>();
    exercise_integral_specialization<wchar_t>();
    exercise_integral_specialization<char16_t>();
    exercise_integral_specialization<char32_t>();
#if defined(NEFORCE_STANDARD_20) && !defined(NEFORCE_PLATFORM_BSD_LIKE)
    exercise_integral_specialization<char8_t>();
#endif
}

TEST(CoreAtomicTest, IntegralAtomicWaitAndNotify) {
    atomic<int> value(0);
    exercise_wait_notify(value, 0, 7);
}

TEST(CoreAtomicTest, BoolAtomicOperationsAndWait) {
    atomic<bool> value(false);
    EXPECT_FALSE(static_cast<bool>(value));
    value.store(true, memory_order_release);
    EXPECT_TRUE(value.load(memory_order_acquire));
    value = false;
    EXPECT_FALSE(value.load());
    EXPECT_FALSE(value.exchange(true, memory_order_acq_rel));
    bool expected = true;
    EXPECT_TRUE(value.compare_exchange_strong(expected, false, memory_order_acq_rel, memory_order_acquire));
    expected = true;
    EXPECT_FALSE(value.compare_exchange_weak(expected, true, memory_order_acq_rel, memory_order_acquire));
    EXPECT_FALSE(expected);
    expected = false;
    EXPECT_TRUE(value.compare_exchange_strong(expected, true));
    expected = true;
    EXPECT_TRUE(value.compare_exchange_weak(expected, false));
    EXPECT_FALSE(value.load());
    EXPECT_TRUE(atomic<bool>::is_lock_free());

    volatile atomic<bool>& volatile_value = value;
    volatile_value = true;
    EXPECT_TRUE(static_cast<bool>(volatile_value));
    volatile_value.store(false, memory_order_relaxed);
    EXPECT_FALSE(volatile_value.load(memory_order_relaxed));
    EXPECT_FALSE(volatile_value.exchange(true, memory_order_acq_rel));
    bool volatile_expected = true;
    EXPECT_TRUE(volatile_value.compare_exchange_strong(volatile_expected, false, memory_order_acq_rel,
                                                       memory_order_acquire));
    volatile_expected = true;
    EXPECT_FALSE(
            volatile_value.compare_exchange_weak(volatile_expected, true, memory_order_acq_rel, memory_order_acquire));
    EXPECT_FALSE(volatile_expected);
    volatile_expected = false;
    EXPECT_TRUE(volatile_value.compare_exchange_strong(volatile_expected, true));
    exercise_wait_notify(value, true, false);
}

TEST(CoreAtomicTest, PointerAtomicOperationsAndContention) {
    int cells[4096]{};
    atomic<int*> pointer(&cells[0]);
    EXPECT_EQ(static_cast<int*>(pointer), &cells[0]);
    pointer = &cells[1];
    EXPECT_EQ(pointer.load(), &cells[1]);
    pointer.store(&cells[2], memory_order_release);
    EXPECT_EQ(pointer.load(memory_order_acquire), &cells[2]);
    EXPECT_EQ(pointer.exchange(&cells[3], memory_order_acq_rel), &cells[2]);
    int* expected = &cells[4];
    EXPECT_FALSE(pointer.compare_exchange_strong(expected, &cells[5], memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, &cells[3]);
    EXPECT_TRUE(pointer.compare_exchange_strong(expected, &cells[5]));
    expected = &cells[0];
    EXPECT_FALSE(pointer.compare_exchange_weak(expected, &cells[6]));
    EXPECT_EQ(expected, &cells[5]);
    EXPECT_TRUE(pointer.compare_exchange_weak(expected, &cells[6], memory_order_acq_rel, memory_order_acquire));
    pointer.store(&cells[0], memory_order_release);
    EXPECT_EQ(pointer.fetch_add(2), &cells[0]);
    EXPECT_EQ(pointer.fetch_sub(1), &cells[2]);
    EXPECT_EQ(pointer++, &cells[1]);
    EXPECT_EQ(pointer.load(), &cells[2]);
    EXPECT_EQ(++pointer, &cells[3]);
    EXPECT_EQ(pointer--, &cells[3]);
    EXPECT_EQ(--pointer, &cells[1]);
    EXPECT_EQ(pointer += 2, &cells[3]);
    EXPECT_EQ(pointer -= 1, &cells[2]);

    volatile atomic<int*>& volatile_pointer = pointer;
    volatile_pointer.store(&cells[4]);
    EXPECT_EQ(static_cast<int*>(volatile_pointer), &cells[4]);
    EXPECT_EQ(volatile_pointer.exchange(&cells[5]), &cells[4]);
    expected = &cells[5];
    EXPECT_TRUE(volatile_pointer.compare_exchange_strong(expected, &cells[6]));
    expected = &cells[1];
    EXPECT_FALSE(volatile_pointer.compare_exchange_weak(expected, &cells[7]));
    EXPECT_EQ(expected, &cells[6]);

    pointer.store(&cells[0], memory_order_release);
    contend_pointer_fetch_add(pointer, 500);
    EXPECT_EQ(pointer.load(), &cells[2000]);
    contend_pointer_fetch_sub(pointer, 500);
    EXPECT_EQ(pointer.load(), &cells[0]);
    EXPECT_TRUE(atomic<int*>::is_lock_free());
    exercise_wait_notify(pointer, &cells[0], &cells[10]);
}

TEST(CoreAtomicTest, ReferenceAtomicOperationsAndWait) {
    int raw = 10;
    atomic<int&> reference(raw);
    EXPECT_EQ(static_cast<int>(reference), 10);
    reference = 20;
    EXPECT_EQ(raw, 20);
    reference.store(21, memory_order_release);
    EXPECT_EQ(reference.load(memory_order_acquire), 21);
    EXPECT_EQ(reference.exchange(22, memory_order_acq_rel), 21);
    int expected = 23;
    EXPECT_FALSE(reference.compare_exchange_strong(expected, 24, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, 22);
    EXPECT_TRUE(reference.compare_exchange_strong(expected, 24));
    expected = 4;
    EXPECT_FALSE(reference.compare_exchange_weak(expected, 5));
    EXPECT_EQ(expected, 24);
    EXPECT_TRUE(reference.compare_exchange_weak(expected, 25, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(reference.fetch_add(2), 25);
    EXPECT_EQ(reference.fetch_sub(3), 27);
    reference.store(1);
    EXPECT_EQ(reference++, 1);
    EXPECT_EQ(++reference, 3);
    EXPECT_EQ(reference--, 3);
    EXPECT_EQ(--reference, 1);
    EXPECT_EQ(reference += 3, 4);
    EXPECT_EQ(reference -= 2, 2);
    EXPECT_EQ(reference &= 1, 0);
    EXPECT_EQ(reference |= 2, 2);
    EXPECT_EQ(reference ^= 1, 3);
    exercise_wait_notify(reference, 3, 11);
    EXPECT_EQ(raw, 11);
}

TEST(CoreAtomicTest, FloatingAtomicSpecializationsAndContention) {
    exercise_float_specialization<float>();
    exercise_float_specialization<double>();
    if (!test::running_on_valgrind()) {
        exercise_float_specialization<long double>();
    }
}

TEST(CoreAtomicTest, SwapRelaxedExchangesValues) {
    atomic<int> left(3);
    atomic<int> right(7);
    swap_relaxed(left, right);
    EXPECT_EQ(left.load(memory_order_relaxed), 7);
    EXPECT_EQ(right.load(memory_order_relaxed), 3);
}

TEST(CoreAtomicTest, FailedCompareExchangeUpdatesExpectedWithoutWriting) {
    atomic<int> value(7);
    int observed = 4;
    EXPECT_FALSE(value.compare_exchange_strong(observed, 12));
    EXPECT_EQ(observed, 7);
    EXPECT_EQ(value.load(), 7);
    EXPECT_TRUE(value.compare_exchange_strong(observed, 12));
    EXPECT_EQ(observed, 7);
    EXPECT_EQ(value.exchange(-1), 12);
    EXPECT_EQ(value.load(), -1);
}

TEST(CoreAtomicTest, FetchOperationsReturnTheValueBeforeModification) {
    atomic<unsigned> bits(0xF0u);
    EXPECT_EQ(bits.fetch_and(0x30u), 0xF0u);
    EXPECT_EQ(bits.fetch_or(0x03u), 0x30u);
    EXPECT_EQ(bits.fetch_xor(0x23u), 0x33u);
    EXPECT_EQ(bits.fetch_sub(0x11u), 0x10u);
    EXPECT_EQ(bits.load(), numeric_traits<unsigned>::max());
    EXPECT_EQ(bits.fetch_add(1u), numeric_traits<unsigned>::max());
    EXPECT_EQ(bits.load(), 0u);
}

TEST(CoreAtomicTest, RelaxedIncrementsDoNotLoseUpdatesUnderContention) {
    atomic<int> total(0);
    auto increment = [&total] {
        for (int i = 0; i < 2000; ++i) {
            total.fetch_add(1, memory_order_relaxed);
        }
    };
    thread first(increment);
    thread second(increment);
    increment();
    first.join();
    second.join();
    EXPECT_EQ(total.load(memory_order_relaxed), 6000);
}

TEST(CoreAtomicTest, WaitReturnsWhenValueDoesNotMatch) {
    atomic<bool> ready(false);
    exercise_wait_notify(ready, false, true);
    EXPECT_TRUE(ready.load());
}

TEST(CoreAtomicTest, AssignmentAndVolatileConversion) {
    atomic<int> value(1);
    value = 9;
    EXPECT_EQ(static_cast<int>(value), 9);
    int read = value;
    EXPECT_EQ(read, 9);

    volatile atomic<int> volatile_value(3);
    volatile_value = 4;
    EXPECT_EQ(static_cast<int>(volatile_value), 4);
    const volatile atomic<int>& const_volatile = volatile_value;
    EXPECT_EQ(static_cast<int>(const_volatile), 4);
}
