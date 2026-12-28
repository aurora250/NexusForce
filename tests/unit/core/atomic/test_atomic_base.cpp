#include <NeForce/core/atomic/atomic_base.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <NeForce/core/thread/this_thread.hpp>
#include <NeForce/core/time/duration.hpp>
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

    void exercise_flag_wait_notify(atomic_flag& flag) {
        for (int scenario = 0; scenario < 3; ++scenario) {
            const bool immediate = scenario == 0;
            const bool spurious = scenario == 2;
            flag.clear(memory_order_release);
            if (!immediate) {
                flag.test_and_set(memory_order_acq_rel);
            }
            thread waker;
            if (!immediate) {
                waker = thread([&flag, spurious] {
                    this_thread::sleep_for(milliseconds(20));
                    if (spurious) {
                        notify_one_of(flag);
                        this_thread::sleep_for(milliseconds(20));
                    }
                    flag.clear(memory_order_release);
                    notify_all_of(flag);
                });
            }
            flag.wait(true, memory_order_acquire);
            if (waker.joinable()) {
                waker.join();
            }
            EXPECT_FALSE(flag.test(memory_order_acquire));
            notify_one_of(flag);
            notify_all_of(flag);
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

    struct raw_payload {
        int first;
        int second;

        bool operator==(const raw_payload& other) const noexcept {
            return first == other.first && second == other.second;
        }
    };
} // namespace


TEST(AtomicBaseTest, FencesAcceptAllMemoryOrders) {
    for (const auto order: {memory_order_relaxed, memory_order_consume, memory_order_acquire, memory_order_release,
                            memory_order_acq_rel, memory_order_seq_cst}) {
        atomic_thread_fence(order);
        atomic_signal_fence(order);
    }
    SUCCEED();
}

TEST(AtomicBaseTest, IntegralBaseOperatorsAndVolatileAccess) {
    atomic_base<int> value(10);
    EXPECT_EQ(static_cast<int>(value), 10);
    value.store(11);
    EXPECT_EQ(value.load(), 11);
    EXPECT_EQ(value.operator=(12), 12);
    EXPECT_EQ(value.load(), 12);
    EXPECT_EQ(value++, 12);
    EXPECT_EQ(value.load(), 13);
    EXPECT_EQ(++value, 14);
    EXPECT_EQ(value--, 14);
    EXPECT_EQ(value.load(), 13);
    EXPECT_EQ(--value, 12);
    EXPECT_EQ(value += 3, 15);
    EXPECT_EQ(value -= 5, 10);
    EXPECT_EQ(value &= 6, 2);
    EXPECT_EQ(value |= 1, 3);
    EXPECT_EQ(value ^= 7, 4);
    EXPECT_EQ(value.load(), 4);

    volatile atomic_base<int>& volatile_value = value;
    volatile_value = 20;
    EXPECT_EQ(static_cast<int>(volatile_value), 20);
    EXPECT_EQ(volatile_value.load(), 20);
    volatile_value.store(21);
    EXPECT_EQ(volatile_value.load(), 21);
    EXPECT_EQ(volatile_value++, 21);
    EXPECT_EQ(++volatile_value, 23);
    EXPECT_EQ(volatile_value--, 23);
    EXPECT_EQ(--volatile_value, 21);
    EXPECT_EQ(volatile_value += 2, 23);
    EXPECT_EQ(volatile_value -= 3, 20);
    EXPECT_EQ(volatile_value &= 12, 4);
    EXPECT_EQ(volatile_value |= 3, 7);
    EXPECT_EQ(volatile_value ^= 1, 6);
    EXPECT_EQ(value.load(), 6);
    EXPECT_EQ(atomic_base<int>::is_lock_free(), (is_always_lock_free<sizeof(int), alignof(int)>()));
}

TEST(AtomicBaseTest, IntegralBaseMemoryOrdersAndCompareExchange) {
    atomic_base<unsigned> value(3);
    unsigned expected = 4;
    EXPECT_FALSE(value.compare_exchange_strong(expected, 9, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, 3u);
    expected = 4;
    EXPECT_FALSE(value.compare_exchange_weak(expected, 9, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, 3u);
    EXPECT_TRUE(value.compare_exchange_strong(expected, 9));
    EXPECT_EQ(expected, 3u);
    expected = 4;
    EXPECT_FALSE(value.compare_exchange_strong(expected, 10, memory_order_acq_rel));
    EXPECT_EQ(expected, 9u);
    while (!value.compare_exchange_weak(expected, 11, memory_order_acq_rel, memory_order_acquire)) {
        expected = value.load(memory_order_acquire);
    }
    EXPECT_EQ(value.exchange(0, memory_order_acq_rel), 11u);
    EXPECT_EQ(value.load(memory_order_relaxed), 0u);
    EXPECT_EQ(value.load(memory_order_acquire), 0u);
    EXPECT_EQ(value.load(memory_order_consume), 0u);
    EXPECT_EQ(value.load(memory_order_seq_cst), 0u);

    volatile atomic_base<unsigned>& volatile_value = value;
    expected = 0;
    EXPECT_TRUE(volatile_value.compare_exchange_strong(expected, 5, memory_order_acq_rel, memory_order_acquire));
    expected = 5;
    EXPECT_TRUE(volatile_value.compare_exchange_weak(expected, 6, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(volatile_value.exchange(7, memory_order_acq_rel), 6u);
    volatile_value.store(8, memory_order_release);
    EXPECT_EQ(volatile_value.load(memory_order_acquire), 8u);

    atomic_base<unsigned> bits(0xF0u);
    EXPECT_EQ(bits.fetch_add(0x04u, memory_order_relaxed), 0xF0u);
    EXPECT_EQ(bits.fetch_sub(0x03u, memory_order_acquire), 0xF4u);
    EXPECT_EQ(bits.fetch_and(0x30u, memory_order_release), 0xF1u);
    EXPECT_EQ(bits.fetch_or(0x03u, memory_order_acq_rel), 0x30u);
    EXPECT_EQ(bits.fetch_xor(0x23u, memory_order_seq_cst), 0x33u);
    EXPECT_EQ(bits.load(), 0x10u);
}

TEST(AtomicBaseTest, IntegralBaseWaitAndNotify) {
    atomic_base<int> value(0);
    exercise_wait_notify(value, 0, 7);
}

TEST(AtomicBaseTest, FlagOperationsAndWait) {
    atomic_flag zero(false);
    EXPECT_FALSE(zero.test(memory_order_relaxed));
    EXPECT_FALSE(zero.test_and_set(memory_order_acq_rel));
    EXPECT_TRUE(zero.test(memory_order_acquire));
    zero.clear(memory_order_release);
    EXPECT_FALSE(zero.test());

    atomic_flag one(true);
    EXPECT_TRUE(one.test());
    atomic_flag nonzero(7);
    EXPECT_TRUE(nonzero.test());

    volatile atomic_flag& volatile_flag = one;
    EXPECT_TRUE(volatile_flag.test(memory_order_relaxed));
    EXPECT_TRUE(volatile_flag.test_and_set(memory_order_release));
    volatile_flag.clear(memory_order_relaxed);
    EXPECT_FALSE(volatile_flag.test());

    atomic_flag waited(false);
    exercise_flag_wait_notify(waited);
}

TEST(AtomicBaseTest, PointerBaseOperationsAndContention) {
    int cells[4096]{};
    atomic_base<int*> pointer(&cells[0]);
    EXPECT_EQ(static_cast<int*>(pointer), &cells[0]);
    pointer = &cells[1];
    EXPECT_EQ(pointer.load(), &cells[1]);

    int* expected = &cells[2];
    int* desired = &cells[3];
    EXPECT_FALSE(pointer.compare_exchange_strong(expected, desired, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, &cells[1]);
    EXPECT_TRUE(pointer.compare_exchange_strong(expected, desired));
    EXPECT_EQ(pointer.exchange(&cells[4]), &cells[3]);
    pointer.store(&cells[5], memory_order_release);
    EXPECT_EQ(pointer.load(memory_order_acquire), &cells[5]);

    volatile atomic_base<int*>& volatile_pointer = pointer;
    volatile_pointer.store(&cells[6]);
    EXPECT_EQ(static_cast<int*>(volatile_pointer), &cells[6]);
    EXPECT_EQ(volatile_pointer.exchange(&cells[7]), &cells[6]);
    expected = &cells[7];
    EXPECT_TRUE(volatile_pointer.compare_exchange_strong(expected, &cells[8]));
    expected = &cells[1];
    EXPECT_FALSE(volatile_pointer.compare_exchange_weak(expected, &cells[9]));
    EXPECT_EQ(expected, &cells[8]);

    atomic_base<int*> arithmetic(&cells[0]);
    EXPECT_EQ(arithmetic.fetch_add(2), &cells[0]);
    EXPECT_EQ(arithmetic.fetch_sub(1), &cells[2]);
    EXPECT_EQ(arithmetic++, &cells[1]);
    EXPECT_EQ(arithmetic.load(), &cells[2]);
    EXPECT_EQ(++arithmetic, &cells[3]);
    EXPECT_EQ(arithmetic--, &cells[3]);
    EXPECT_EQ(--arithmetic, &cells[1]);
    EXPECT_EQ(arithmetic += 2, &cells[3]);
    EXPECT_EQ(arithmetic -= 1, &cells[2]);
    volatile atomic_base<int*>& volatile_arithmetic = arithmetic;
    EXPECT_EQ(volatile_arithmetic.fetch_add(1), &cells[2]);
    EXPECT_EQ(volatile_arithmetic.fetch_sub(1), &cells[3]);
    volatile_arithmetic++;

    atomic_base<int*> contended(&cells[0]);
    contend_pointer_fetch_add(contended, 500);
    EXPECT_EQ(contended.load(), &cells[2000]);
    contend_pointer_fetch_sub(contended, 500);
    EXPECT_EQ(contended.load(), &cells[0]);
    EXPECT_EQ(atomic_base<int*>::is_lock_free(), (is_always_lock_free<sizeof(int*), alignof(int*)>()));
    exercise_wait_notify(contended, &cells[0], &cells[10]);
}

TEST(AtomicBaseTest, GenericReferenceBaseOperations) {
    raw_payload data{1, 2};
    atomic_ref_base<raw_payload> reference(data);
    EXPECT_TRUE(atomic_ref_base<raw_payload>::is_lock_free());
    EXPECT_EQ(reference.load(), data);
    reference.store(raw_payload{3, 4}, memory_order_release);
    EXPECT_EQ(data, (raw_payload{3, 4}));
    EXPECT_EQ(static_cast<raw_payload>(reference), (raw_payload{3, 4}));
    EXPECT_EQ(reference.exchange(raw_payload{5, 6}, memory_order_acq_rel), (raw_payload{3, 4}));
    raw_payload expected{5, 6};
    EXPECT_TRUE(
            reference.compare_exchange_strong(expected, raw_payload{7, 8}, memory_order_acq_rel, memory_order_acquire));
    expected = raw_payload{9, 10};
    EXPECT_FALSE(
            reference.compare_exchange_weak(expected, raw_payload{11, 12}, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, (raw_payload{7, 8}));
    while (!reference.compare_exchange_weak(expected, raw_payload{13, 14})) {
        expected = reference.load();
    }
    raw_payload assigned{15, 16};
    reference = assigned;
    EXPECT_EQ(data, assigned);
}

TEST(AtomicBaseTest, IntegralReferenceBaseOperationsAndWait) {
    int raw = 10;
    atomic_ref_base<int> reference(raw);
    EXPECT_TRUE(atomic_ref_base<int>::is_lock_free());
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
    expected = 5;
    EXPECT_FALSE(reference.compare_exchange_weak(expected, 6));
    EXPECT_EQ(expected, 24);
    EXPECT_EQ(reference.compare_exchange_weak(expected, 25, memory_order_acq_rel, memory_order_acquire), true);
    EXPECT_EQ(reference.fetch_add(2), 25);
    EXPECT_EQ(reference.fetch_sub(3), 27);
    reference.store(0x18);
    EXPECT_EQ(reference.fetch_and(0x18), 0x18);
    EXPECT_EQ(reference.fetch_or(0x04), 0x18);
    EXPECT_EQ(reference.fetch_xor(0x0C), 0x1C);
    EXPECT_EQ(raw, 0x10);
    reference.store(1);
    EXPECT_EQ(reference++, 0x01);
    EXPECT_EQ(++reference, 0x03);
    EXPECT_EQ(reference--, 0x03);
    EXPECT_EQ(--reference, 0x01);
    EXPECT_EQ(reference += 4, 0x05);
    EXPECT_EQ(reference -= 2, 0x03);
    EXPECT_EQ(reference &= 1, 0x01);
    EXPECT_EQ(reference |= 2, 0x03);
    EXPECT_EQ(reference ^= 1, 0x02);
    exercise_wait_notify(reference, 2, 9);
    EXPECT_EQ(raw, 9);
}

TEST(AtomicBaseTest, FloatingReferenceBaseOperationsAndContention) {
    double raw = 1.5;
    atomic_ref_base<double> reference(raw);
    EXPECT_TRUE(atomic_ref_base<double>::is_lock_free());
    EXPECT_EQ(static_cast<double>(reference), 1.5);
    reference = 2.5;
    EXPECT_EQ(raw, 2.5);
    reference.store(3.5, memory_order_release);
    EXPECT_EQ(reference.load(memory_order_acquire), 3.5);
    EXPECT_EQ(reference.exchange(4.5, memory_order_acq_rel), 3.5);
    double expected = 5.0;
    EXPECT_FALSE(reference.compare_exchange_strong(expected, 6.5, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, 4.5);
    EXPECT_TRUE(reference.compare_exchange_strong(expected, 6.5));
    expected = 1.0;
    EXPECT_FALSE(reference.compare_exchange_weak(expected, 7.5));
    EXPECT_EQ(expected, 6.5);
    EXPECT_TRUE(reference.compare_exchange_weak(expected, 7.5, memory_order_acq_rel, memory_order_acquire));
    reference.store(1.0, memory_order_release);
    EXPECT_EQ(reference.fetch_add(0.5, memory_order_relaxed), 1.0);
    EXPECT_EQ(reference.fetch_sub(0.25, memory_order_acq_rel), 1.5);
    EXPECT_EQ(reference += 0.75, 2.0);
    EXPECT_EQ(reference -= 0.5, 1.5);
    EXPECT_EQ(raw, 1.5);

    contend_float_fetch_add(reference, 0.0, 1000);
    EXPECT_EQ(reference.load(), 4000.0);
    contend_float_fetch_sub(reference, 4000.0, 1000);
    EXPECT_EQ(reference.load(), 0.0);
    contend_float_add_assign(reference, 0.0, 1000);
    EXPECT_EQ(reference.load(), 4000.0);
    contend_float_sub_assign(reference, 4000.0, 1000);
    EXPECT_EQ(reference.load(), 0.0);
}

TEST(AtomicBaseTest, PointerReferenceBaseOperationsAndContention) {
    int cells[4096]{};
    int* raw = &cells[0];
    atomic_ref_base<int*> reference(raw);
    EXPECT_TRUE(atomic_ref_base<int*>::is_lock_free());
    EXPECT_EQ(static_cast<int*>(reference), &cells[0]);
    reference = &cells[1];
    EXPECT_EQ(raw, &cells[1]);
    reference.store(&cells[2], memory_order_release);
    EXPECT_EQ(reference.load(memory_order_acquire), &cells[2]);
    EXPECT_EQ(reference.exchange(&cells[3], memory_order_acq_rel), &cells[2]);
    int* expected = &cells[4];
    EXPECT_FALSE(reference.compare_exchange_strong(expected, &cells[5], memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, &cells[3]);
    EXPECT_TRUE(reference.compare_exchange_strong(expected, &cells[5]));
    expected = &cells[0];
    EXPECT_FALSE(reference.compare_exchange_weak(expected, &cells[6]));
    EXPECT_EQ(expected, &cells[5]);
    EXPECT_TRUE(reference.compare_exchange_weak(expected, &cells[6], memory_order_acq_rel, memory_order_acquire));
    reference.store(&cells[0], memory_order_release);
    EXPECT_EQ(reference.fetch_add(2), &cells[0]);
    EXPECT_EQ(reference.fetch_sub(1), &cells[2]);
    EXPECT_EQ(reference++, &cells[1]);
    EXPECT_EQ(reference.load(), &cells[2]);
    EXPECT_EQ(++reference, &cells[3]);
    EXPECT_EQ(reference--, &cells[3]);
    EXPECT_EQ(--reference, &cells[1]);
    EXPECT_EQ(reference += 2, &cells[3]);
    EXPECT_EQ(reference -= 1, &cells[2]);

    reference.store(&cells[0], memory_order_release);
    contend_pointer_fetch_add(reference, 500);
    EXPECT_EQ(reference.load(), &cells[2000]);
    contend_pointer_fetch_sub(reference, 500);
    EXPECT_EQ(reference.load(), &cells[0]);
    exercise_wait_notify(reference, &cells[0], &cells[10]);
}

TEST(AtomicBaseTest, FreeAtomicFunctionsOperateOnRawStorage) {
    alignas(sizeof(int)) int raw = 1;
    atomic_store(&raw, 5, memory_order_release);
    EXPECT_EQ(atomic_load(&raw, memory_order_acquire), 5);
    EXPECT_EQ(atomic_exchange(&raw, 7, memory_order_acq_rel), 5);
    int expected = 7;
    EXPECT_TRUE(atomic_cmpexch_strong(&raw, &expected, 9, memory_order_acq_rel, memory_order_acquire));
    expected = 8;
    EXPECT_FALSE(atomic_cmpexch_weak(&raw, &expected, 10, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, 9);
    EXPECT_EQ(atomic_fetch_add(&raw, 3, memory_order_relaxed), 9);
    EXPECT_EQ(atomic_fetch_sub(&raw, 2, memory_order_relaxed), 12);
    EXPECT_EQ(atomic_fetch_and(&raw, 0x0C, memory_order_relaxed), 10);
    EXPECT_EQ(atomic_fetch_or(&raw, 0x03, memory_order_relaxed), 8);
    EXPECT_EQ(atomic_fetch_xor(&raw, 0x05, memory_order_relaxed), 11);
    EXPECT_EQ(atomic_add_fetch(&raw, 1, memory_order_acq_rel), 15);
    EXPECT_EQ(atomic_sub_fetch(&raw, 2, memory_order_acq_rel), 13);
    EXPECT_EQ(atomic_and_fetch(&raw, 0x0F, memory_order_acq_rel), 13);
    EXPECT_EQ(atomic_or_fetch(&raw, 0x02, memory_order_acq_rel), 15);
    EXPECT_EQ(atomic_xor_fetch(&raw, 0x03, memory_order_acq_rel), 12);

    alignas(double) double floating = 1.5;
    atomic_store_any(&floating, 2.5, memory_order_release);
    EXPECT_EQ(atomic_load_any(&floating, memory_order_acquire), 2.5);
    EXPECT_EQ(atomic_exchange_any(&floating, 3.5, memory_order_acq_rel), 2.5);
    double floating_expected = 3.5;
    double desired = 4.5;
    EXPECT_TRUE(atomic_cmpexch_strong_any(&floating, &floating_expected, &desired, memory_order_acq_rel,
                                          memory_order_acquire));
    floating_expected = 6.0;
    desired = 7.5;
    EXPECT_FALSE(atomic_cmpexch_weak_any(&floating, &floating_expected, &desired, memory_order_acq_rel,
                                         memory_order_acquire));
    EXPECT_EQ(floating_expected, 4.5);
    EXPECT_EQ(atomic_fetch_add_any(&floating, 0.5, memory_order_relaxed), 4.5);
    EXPECT_EQ(atomic_fetch_sub_any(&floating, 0.25, memory_order_relaxed), 5.0);
    EXPECT_EQ(atomic_add_fetch_any(&floating, 0.25, memory_order_acq_rel), 5.0);
    EXPECT_EQ(atomic_sub_fetch_any(&floating, 0.5, memory_order_acq_rel), 4.5);
}
