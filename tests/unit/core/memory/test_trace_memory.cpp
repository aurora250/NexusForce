#include <NeForce/core/memory/trace_memory.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreTraceAllocatorTest, DeallocateRemovesOnlyTheMatchingAddress) {
    trace_allocator<int> allocator;
    EXPECT_TRUE(allocator.traces().empty());
    auto* first = allocator.allocate();
    auto* second = allocator.allocate(2);
    EXPECT_EQ(allocator.traces().size(), 2u);
    EXPECT_TRUE(allocator.traces().contains(first));
    EXPECT_TRUE(allocator.traces().contains(second));
    allocator.deallocate(first);
    EXPECT_EQ(allocator.traces().size(), 1u);
    EXPECT_TRUE(allocator.traces().contains(second));
    allocator.deallocate(second, 2);
    EXPECT_TRUE(allocator.traces().empty());
}

TEST(CoreTraceAllocatorTest, CopyAndRebindShareTrackingWithOriginal) {
    trace_allocator<int> original;
    trace_allocator<int> distinct;
    auto copy = original.select_on_container_copy_construction();
    using byte_allocator = decltype(original)::rebind<char>::other;
    byte_allocator rebound(original);
    EXPECT_TRUE(original == copy);
    EXPECT_TRUE(original == rebound);
    EXPECT_FALSE(original == distinct);
    auto* storage = rebound.allocate(7);
    EXPECT_TRUE(original.traces().contains(storage));
    EXPECT_TRUE(copy.traces().contains(storage));
    EXPECT_TRUE(distinct.traces().empty());
    rebound.deallocate(storage, 7);
    EXPECT_TRUE(original.traces().empty());
}
