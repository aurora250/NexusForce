#include <NeForce/core/async/coroutine/fiber/stack.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(FiberStack, AllocatesAndReleases) {
    fiber::virtual_stack_allocator allocator;
    const fiber::stack_block block = allocator.allocate(64UL * 1024UL);

    ASSERT_NE(block.base, nullptr);
    EXPECT_GE(block.size, 64UL * 1024UL);
    EXPECT_GE(block.allocation_size, block.size);

    allocator.release(block);
}
