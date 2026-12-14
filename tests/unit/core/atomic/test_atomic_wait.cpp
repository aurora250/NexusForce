#include <NeForce/core/atomic/atomic_wait.hpp>
#include <NeForce/core/atomic/atomic_base.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
    EXPECT_NO_THROW(atomic_notify_address(&word, false));
    EXPECT_NO_THROW(atomic_notify_address(&word, true));
    EXPECT_EQ(word, 5);
}
