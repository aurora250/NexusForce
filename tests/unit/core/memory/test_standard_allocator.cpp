#include <NeForce/core/memory/construct.hpp>
#include <NeForce/core/memory/standard_allocator.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
#if !defined(NEFORCE_COMPILER_MSVC) || defined(NEFORCE_COMPILER_CLANG_CL)
    struct oversized_element {
        char data_[static_cast<uint64_t>(1) << 32];
    };
#endif
} // namespace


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

TEST(CoreStandardAllocatorTest, ZeroElementAllocationReturnsNullWhenMaxSizeIsZero) {
#if defined(NEFORCE_COMPILER_MSVC) && !defined(NEFORCE_COMPILER_CLANG_CL)
    GTEST_SKIP() << "MSVC rejects object types larger than 2 GiB";
#else
    using allocator = standard_allocator<oversized_element>;
    EXPECT_EQ(allocator::allocate(0), nullptr);
    allocator::deallocate(nullptr, 0);
#endif
}

#ifdef NEFORCE_STATE_DEBUG
TEST(CoreStandardAllocatorTest, DebugVerifyRejectsInvalidDeallocationContracts) {
    EXPECT_DEATH(standard_allocator<int>::deallocate(nullptr, 1),
                 "null pointer cannot point to a block of non-zero size");
    int* value = standard_allocator<int>::allocate();
    ASSERT_NE(value, nullptr);
    EXPECT_DEATH(standard_allocator<int>::deallocate(value, standard_allocator<int>::max_size() + 1),
                 "invalid deallocation size");
    standard_allocator<int>::deallocate(value);
}
#endif
