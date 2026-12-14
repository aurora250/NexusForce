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

TEST(FiberStack, RoundsNonPageSizedRequestsAndExposesWritableEndpoints) {
    fiber::virtual_stack_allocator allocator;
    constexpr size_t requested = 64u * 1024u + 1u;
    const auto block = allocator.allocate(requested);
    ASSERT_NE(block.base, nullptr);
    EXPECT_NE(block.base, block.allocation);
    EXPECT_GE(block.size, requested);
    EXPECT_GT(block.allocation_size, block.size);
    auto* writable = static_cast<byte_t*>(block.base);
    writable[0] = 0x80;
    writable[block.size - 1] = 0xFE;
    EXPECT_EQ(writable[0], 0x80);
    EXPECT_EQ(writable[block.size - 1], 0xFE);
    allocator.release(block);
    EXPECT_NO_THROW(allocator.release({}));
}
