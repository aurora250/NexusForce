#include <NeForce/core/atomic/memory_order.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(AtomicMemoryOrderTest, FailureOrderingDropsReleaseSemantics) {
    static_assert(cmpexch_failure_order(memory_order_release) == memory_order_relaxed);
    static_assert(cmpexch_failure_order(memory_order_acq_rel) == memory_order_acquire);
    for (const auto order: {memory_order_relaxed, memory_order_consume, memory_order_acquire, memory_order_seq_cst}) {
        EXPECT_EQ(cmpexch_failure_order(order), order);
        EXPECT_TRUE(is_valid_cmpexch_failure_order(order));
    }
    EXPECT_FALSE(is_valid_cmpexch_failure_order(memory_order_release));
    EXPECT_FALSE(is_valid_cmpexch_failure_order(memory_order_acq_rel));
    EXPECT_EQ(cmpexch_failure_order(memory_order_acq_rel), memory_order_acquire);
    EXPECT_EQ(cmpexch_failure_order(memory_order_release), memory_order_relaxed);
}
