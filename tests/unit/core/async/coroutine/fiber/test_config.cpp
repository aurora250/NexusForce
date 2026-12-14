#include <NeForce/core/async/coroutine/fiber/config.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreFiberConfigTest, DefaultStackSatisfiesMinimum) {
    static_assert(fiber::minimum_stack_size >= 16u * 1024u);
    EXPECT_GE(fiber::default_stack_size, fiber::minimum_stack_size);
    EXPECT_EQ(fiber::default_stack_size, static_cast<size_t>(NEFORCE_ASYNC_STACK_SIZE));
}
