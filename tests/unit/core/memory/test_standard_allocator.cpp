#include <NeForce/core/memory/construct.hpp>
#include <NeForce/core/memory/standard_allocator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreStandardAllocatorTest, AllocatesAlignedStorageForEveryArrayElement) {
    struct alignas(64) element {
        int value_;
        explicit element(int value) :
        value_(value) {}
    };

    using allocator = standard_allocator<element>;
    auto* memory = allocator::allocate(3);
    ASSERT_NE(memory, nullptr);
    for (int index = 0; index < 3; ++index) {
        auto* position = construct(memory + index, index - 1);
        EXPECT_EQ(reinterpret_cast<uintptr_t>(position) % alignof(element), 0u);
        EXPECT_EQ(position->value_, index - 1);
    }
    destroy(memory, memory + 3);
    allocator::deallocate(memory, 3);
}

TEST(CoreStandardAllocatorTest, EmptyAllocationAndOverflowRespectAllocationContract) {
    using allocator = standard_allocator<uint64_t>;
    EXPECT_EQ(allocator::max_size(), static_cast<allocator::size_type>(-1) / sizeof(uint64_t));
    auto* empty = allocator::allocate(0);
    allocator::deallocate(empty, 0);
    allocator::deallocate(nullptr, 0);
    EXPECT_THROW(
            {
                auto* unexpected = allocator::allocate(allocator::max_size() + 1);
                allocator::deallocate(unexpected, allocator::max_size() + 1);
            },
            allocate_exception);
}

TEST(CoreStandardAllocatorTest, ReboundAllocatorsCompareEqual) {
    using source = standard_allocator<int>;
    using rebound = source::rebind<char>::other;
    static_assert(is_same_v<rebound, standard_allocator<char>>);
    source allocator;
    rebound other(allocator);
    EXPECT_TRUE(allocator == other);
    EXPECT_FALSE(allocator != other);
    EXPECT_TRUE(allocator.select_on_container_copy_construction() == allocator);
}

TEST(CoreStandardAllocatorTest, SingleElementAllocationAndDeallocation) {
    using allocator = standard_allocator<int>;
    int* value = allocator::allocate();
    ASSERT_NE(value, nullptr);
    *value = 17;
    EXPECT_EQ(*value, 17);
    allocator::deallocate(value);

    using big_allocator = standard_allocator<char>;
    char* block = big_allocator::allocate(8192);
    ASSERT_NE(block, nullptr);
    block[0] = 'x';
    block[8191] = 'y';
    big_allocator::deallocate(block, 8192);
}
