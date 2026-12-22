#include <NeForce/core/memory/bump_arena.hpp>
#include <gtest/gtest.h>
using namespace neforce;

class BumpArenaTest : public ::testing::Test {
protected:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(BumpArenaTest, AllocateHonoursAlignment) {
    bump_arena arena;
    const size_t alignments[] = {1, 2, 4, 8, 16, 32, 64, 128};
    for (const size_t alignment: alignments) {
        for (int i = 0; i < 8; ++i) {
            void* pointer = arena.allocate(3, 7, alignment);
            ASSERT_NE(pointer, nullptr);
            EXPECT_EQ(reinterpret_cast<uintptr_t>(pointer) % alignment, 0u);
            memory_set(pointer, 0xAB, 21);
        }
    }
}

TEST_F(BumpArenaTest, AllocateZeroBytesReturnsNull) {
    bump_arena arena;
    EXPECT_EQ(arena.allocate(0, 8), nullptr);
    EXPECT_EQ(arena.allocate(8, 0), nullptr);
    EXPECT_EQ(arena.allocate(0, 0), nullptr);
}

TEST_F(BumpArenaTest, InvalidAlignmentThrows) {
    bump_arena arena;
    EXPECT_THROW(ignore = arena.allocate(1, 1, 0), allocate_exception);
    EXPECT_THROW(ignore = arena.allocate(1, 1, 3), allocate_exception);
    EXPECT_THROW(arena.reserve(64, 6), allocate_exception);
}

TEST_F(BumpArenaTest, AllocationSizeOverflowThrows) {
    bump_arena arena;
    EXPECT_THROW(ignore = arena.allocate(static_cast<size_t>(-1), 2, 8), allocate_exception);
}

TEST_F(BumpArenaTest, ReserveAboveAllocatorLimitThrows) {
    bump_arena arena;
    EXPECT_THROW(arena.reserve(standard_allocator<byte_t>::max_size()), allocate_exception);
    EXPECT_THROW(arena.reserve(standard_allocator<byte_t>::max_size() - 8), allocate_exception);
}

TEST_F(BumpArenaTest, AllocationsDoNotOverlap) {
    bump_arena arena;
    auto* first = static_cast<unsigned char*>(arena.allocate(16, 1, 1));
    auto* second = static_cast<unsigned char*>(arena.allocate(16, 1, 64));
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    memory_set(first, 0x11, 16);
    memory_set(second, 0x22, 16);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(first[i], 0x11);
        EXPECT_EQ(second[i], 0x22);
    }
}

TEST_F(BumpArenaTest, TryExtendLastAllocation) {
    bump_arena arena;
    auto* pointer = static_cast<unsigned char*>(arena.allocate(8, 1, 8));
    ASSERT_NE(pointer, nullptr);
    EXPECT_TRUE(arena.try_extend(pointer, 8, 64));
    memory_set(pointer, 0x5A, 64);
    EXPECT_EQ(pointer[63], 0x5A);
    EXPECT_NE(arena.allocate(1, 1, 1), nullptr);
    EXPECT_FALSE(arena.try_extend(pointer, 64, 128));
}

TEST_F(BumpArenaTest, TryExtendRejectsForeignPointer) {
    bump_arena first;
    bump_arena second;
    auto* pointer = static_cast<unsigned char*>(first.allocate(8, 1, 8));
    EXPECT_FALSE(second.try_extend(pointer, 8, 16));
    EXPECT_FALSE(first.try_extend(nullptr, 8, 16));
}

TEST_F(BumpArenaTest, ReserveHonoursDefaultAlignment) {
    bump_arena arena;
    arena.reserve(1024);
    void* pointer = arena.allocate(1, 1, bump_arena::natural_alignment);
    ASSERT_NE(pointer, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(pointer) % bump_arena::natural_alignment, 0u);
}

TEST_F(BumpArenaTest, MoveTransfersChunks) {
    bump_arena arena;
    auto* pointer = static_cast<unsigned char*>(arena.allocate(16, 1, 8));
    ASSERT_NE(pointer, nullptr);
    memory_set(pointer, 0x33, 16);

    bump_arena moved(_NEFORCE move(arena));
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(pointer[i], 0x33);
    }
    EXPECT_NE(moved.allocate(8, 1, 16), nullptr);

    bump_arena assigned;
    assigned = _NEFORCE move(moved);
    for (int i = 0; i < 16; ++i) {
        EXPECT_EQ(pointer[i], 0x33);
    }
}

TEST_F(BumpArenaTest, AllocationOverflowAtMaxQuotientReportsChunkOverflow) {
    bump_arena arena;
    try {
        ignore = arena.allocate(static_cast<size_t>(-1), 1, 8);
        FAIL();
    } catch (const allocate_exception& e) {
        EXPECT_STREQ(e.what(), "bump_arena: chunk size overflow");
    }
}

TEST_F(BumpArenaTest, AllocateExactlyFillsReservedCapacityWithoutGrowing) {
    bump_arena arena;
    arena.reserve(32, 1);
    auto* first = static_cast<unsigned char*>(arena.allocate(10, 1, 1));
    ASSERT_NE(first, nullptr);
    auto* second = static_cast<unsigned char*>(arena.allocate(22, 1, 1));
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second, first + 10);
    EXPECT_FALSE(arena.try_extend(second, 22, 23));
    memory_set(first, 0x7E, 32);
    EXPECT_EQ(first[31], static_cast<unsigned char>(0x7E));
}

TEST_F(BumpArenaTest, TryExtendExactlyToReservedEndSucceeds) {
    bump_arena arena;
    arena.reserve(32, 1);
    auto* pointer = static_cast<unsigned char*>(arena.allocate(8, 1, 1));
    ASSERT_NE(pointer, nullptr);
    memory_set(pointer, 0x3C, 8);
    EXPECT_TRUE(arena.try_extend(pointer, 8, 32));
    memory_set(pointer, 0x4D, 32);
    EXPECT_EQ(pointer[31], 0x4D);
    EXPECT_FALSE(arena.try_extend(pointer, 32, 33));
}

TEST_F(BumpArenaTest, TryExtendRejectsPointersOutsideUsedRange) {
    bump_arena arena;
    arena.reserve(16, 1);
    auto* pointer = static_cast<unsigned char*>(arena.allocate(8, 1, 1));
    ASSERT_NE(pointer, nullptr);
    const auto base = reinterpret_cast<uintptr_t>(pointer);
    EXPECT_FALSE(arena.try_extend(reinterpret_cast<const void*>(base - 1), 8, 16));
    EXPECT_FALSE(arena.try_extend(reinterpret_cast<const void*>(base + 32), 8, 16));
}

TEST_F(BumpArenaTest, AllocationGrowsWhenAlignmentPaddingExceedsRemaining) {
    bump_arena arena;
    arena.reserve(5, 8);
    auto* first = static_cast<unsigned char*>(arena.allocate(9, 1, 1));
    ASSERT_NE(first, nullptr);
    auto* aligned = static_cast<unsigned char*>(arena.allocate(1, 1, 8));
    ASSERT_NE(aligned, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(aligned) % 8, 0u);
    memory_set(first, 0x1F, 9);
    memory_set(aligned, 0x2F, 1);
    EXPECT_EQ(first[8], 0x1F);
    EXPECT_EQ(aligned[0], 0x2F);
}

TEST_F(BumpArenaTest, AllocationGrowsWhenBytesExceedRemainingCapacity) {
    bump_arena arena;
    arena.reserve(8, 1);
    auto* first = static_cast<unsigned char*>(arena.allocate(4, 1, 1));
    ASSERT_NE(first, nullptr);
    auto* grown = static_cast<unsigned char*>(arena.allocate(5, 1, 1));
    ASSERT_NE(grown, nullptr);
    EXPECT_NE(grown, first + 4);
    memory_set(grown, 0x6B, 5);
    EXPECT_EQ(grown[4], 0x6B);
}

TEST_F(BumpArenaTest, AllocationAboveDefaultChunkSizeUsesRequestedCapacity) {
    bump_arena arena;
    const size_t size = static_cast<size_t>(64) * 1024 + 1;
    auto* pointer = static_cast<unsigned char*>(arena.allocate(size, 1, 8));
    ASSERT_NE(pointer, nullptr);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(pointer) % 8, 0u);
    memory_set(pointer, 0x6A, size);
    EXPECT_EQ(pointer[size - 1], 0x6A);
    EXPECT_FALSE(arena.try_extend(pointer, size, standard_allocator<byte_t>::max_size()));
}

TEST_F(BumpArenaTest, ReserveZeroAndReserveAfterAllocationAreIgnored) {
    bump_arena empty;
    empty.reserve(0);
    auto* fresh = static_cast<unsigned char*>(empty.allocate(8, 1, 1));
    ASSERT_NE(fresh, nullptr);
    EXPECT_TRUE(empty.try_extend(fresh, 8, 16));

    bump_arena arena;
    auto* pointer = static_cast<unsigned char*>(arena.allocate(8, 1, 1));
    ASSERT_NE(pointer, nullptr);
    arena.reserve(1, 1);
    EXPECT_TRUE(arena.try_extend(pointer, 8, 16));
}

TEST_F(BumpArenaTest, SelfMoveAssignmentPreservesStoredAllocations) {
    bump_arena arena;
    arena.reserve(64, 1);
    auto* pointer = static_cast<unsigned char*>(arena.allocate(8, 1, 1));
    ASSERT_NE(pointer, nullptr);
    memory_set(pointer, 0x2B, 8);
    bump_arena& alias = arena;
    arena = _NEFORCE move(alias);
    for (int i = 0; i < 8; ++i) {
        EXPECT_EQ(pointer[i], 0x2B);
    }
    EXPECT_TRUE(arena.try_extend(pointer, 8, 16));
}

TEST_F(BumpArenaTest, ReserveAtChunkSizeLimitBoundaryReportsAllocatorLimit) {
    bump_arena arena;
    const size_t header = sizeof(void*) + sizeof(size_t);
    try {
        arena.reserve(static_cast<size_t>(-1) - header, 1);
        FAIL();
    } catch (const allocate_exception& e) {
        EXPECT_STRNE(e.what(), "bump_arena: chunk size overflow");
    }
}

TEST_F(BumpArenaTest, ReserveAtSizeLimitThrowsChunkOverflow) {
    bump_arena arena;
    try {
        arena.reserve(static_cast<size_t>(-1), 1);
        FAIL();
    } catch (const allocate_exception& e) {
        EXPECT_STREQ(e.what(), "bump_arena: chunk size overflow");
    }
}

TEST_F(BumpArenaTest, ReserveAtAllocatorLimitEqualityUsesInclusiveBoundary) {
    bump_arena arena;
    const size_t header = sizeof(void*) + sizeof(size_t);
    const size_t max = standard_allocator<byte_t>::max_size();
    try {
        arena.reserve(max - header, 1);
    } catch (const allocate_exception& e) {
        EXPECT_STRNE(e.what(), "bump_arena: chunk exceeds allocator limit");
    }
}
