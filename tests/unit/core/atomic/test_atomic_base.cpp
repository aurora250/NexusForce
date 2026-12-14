#include <NeForce/core/atomic/atomic_base.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(AtomicBaseTest, CompareExchangeReturnsObservedValueAfterFailure) {
    atomic_base<unsigned> value(3);
    unsigned expected = 4;
    EXPECT_FALSE(value.compare_exchange_strong(expected, 9, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(expected, 3u);
    EXPECT_TRUE(value.compare_exchange_strong(expected, 9, memory_order_acq_rel, memory_order_acquire));
    EXPECT_EQ(value.exchange(0), 9u);
    EXPECT_EQ(value.load(), 0u);
}

TEST(AtomicBaseTest, ReferenceOperationsUpdateTheOriginalStorage) {
    alignas(alignof(int)) int data = -1;
    atomic_ref_base<int> reference(data);
    EXPECT_EQ(reference.fetch_add(2), -1);
    EXPECT_EQ(reference.load(), 1);
    EXPECT_EQ(reference.exchange(-12), 1);
    EXPECT_EQ(data, -12);
}
