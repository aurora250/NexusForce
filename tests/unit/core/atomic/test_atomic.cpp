#include <NeForce/core/atomic/atomic.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
    ready.wait(true, memory_order_acquire);
    EXPECT_FALSE(ready.exchange(true, memory_order_acq_rel));
    ready.notify_all();
    ready.wait(false, memory_order_acquire);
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
