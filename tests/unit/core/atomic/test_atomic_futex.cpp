#include <NeForce/core/atomic/atomic_futex.hpp>
#include <NeForce/core/thread/thread.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
