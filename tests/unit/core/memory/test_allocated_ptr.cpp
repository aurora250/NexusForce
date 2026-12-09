#include <NeForce/core/memory/standard_allocator.hpp>
#include <NeForce/core/memory/allocated_ptr.hpp>
#include <NeForce/core/memory/endian.hpp>
#include <NeForce/core/memory/weak_ptr.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename T>
    struct tracking_allocator {
        using value_type = T;
        T* last_allocated = nullptr;
        T* last_deallocated = nullptr;
        size_t allocate_count = 0;
        size_t deallocate_count = 0;

        tracking_allocator() = default;

        T* allocate(size_t n) {
            ++allocate_count;
            last_allocated = static_cast<T*>(operator new(n * sizeof(T)));
            return last_allocated;
        }

        void deallocate(T* p, size_t n) {
            ++deallocate_count;
            last_deallocated = p;
            operator delete(p);
        }
    };
} // namespace


TEST(AllocatedPtrTest, ConstructFromAllocAndPointer) {
    tracking_allocator<int> alloc;
    int* raw = alloc.allocate(1);
    {
        allocated_ptr<tracking_allocator<int>> guard(alloc, raw);
        EXPECT_EQ(guard.get(), raw);
        EXPECT_EQ(alloc.deallocate_count, 0);
    }
    EXPECT_EQ(alloc.deallocate_count, 1);
    EXPECT_EQ(alloc.last_deallocated, raw);
}

TEST(AllocatedPtrTest, ConstructFromRawPtr) {
    tracking_allocator<int> alloc;
    int* raw = alloc.allocate(1);
    {
        allocated_ptr<tracking_allocator<int>> guard(alloc, raw);
        EXPECT_EQ(guard.get(), raw);
    }
    EXPECT_EQ(alloc.deallocate_count, 1);
}

TEST(AllocatedPtrTest, MoveConstructor) {
    tracking_allocator<int> alloc;
    int* raw = alloc.allocate(1);
    {
        allocated_ptr<tracking_allocator<int>> guard1(alloc, raw);
        allocated_ptr<tracking_allocator<int>> guard2(move(guard1));
        EXPECT_EQ(guard2.get(), raw);
        EXPECT_EQ(guard1.get(), nullptr);
    }
    EXPECT_EQ(alloc.deallocate_count, 1);
    EXPECT_EQ(alloc.last_deallocated, raw);
}

TEST(AllocatedPtrTest, DestructorDoesNothingWhenNull) {
    tracking_allocator<int> alloc;
    int* raw = alloc.allocate(1);
    {
        allocated_ptr<tracking_allocator<int>> guard(alloc, raw);
        guard = nullptr;
        EXPECT_EQ(guard.get(), nullptr);
    }
    EXPECT_EQ(alloc.deallocate_count, 0);
    operator delete(raw);
}

TEST(AllocatedPtrTest, AssignNullptr) {
    tracking_allocator<int> alloc;
    int* raw = alloc.allocate(1);
    allocated_ptr<tracking_allocator<int>> guard(alloc, raw);
    guard = nullptr;
    EXPECT_EQ(guard.get(), nullptr);
    EXPECT_EQ(alloc.deallocate_count, 0);
    operator delete(raw);
}

TEST(AllocatedPtrTest, AllocateGuarded) {
    tracking_allocator<int> alloc;
    {
        auto guard = allocate_guarded(alloc);
        EXPECT_EQ(alloc.allocate_count, 1);
        EXPECT_NE(guard.get(), nullptr);
        EXPECT_EQ(alloc.deallocate_count, 0);
    }
    EXPECT_EQ(alloc.deallocate_count, 1);
    EXPECT_EQ(alloc.last_deallocated, alloc.last_allocated);
}

TEST(AllocatedPtrTest, WithStdAllocator) {
    allocator<int> alloc;
    int* raw = alloc.allocate(1);
    {
        allocated_ptr<allocator<int>> guard(alloc, raw);
        EXPECT_EQ(guard.get(), raw);
    }
}
