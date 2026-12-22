#include <NeForce/core/memory/standard_allocator.hpp>
#include <NeForce/core/memory/trace_memory.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    template <typename T>
    struct stateful_allocator {
        using value_type = T;
        using pointer = T*;
        using const_pointer = const T*;
        using size_type = size_t;
        using difference_type = ptrdiff_t;

        int id_{0};

        stateful_allocator() noexcept = default;

        template <typename U>
        stateful_allocator(const stateful_allocator<U>& other) noexcept :
        id_(other.id_) {}

        template <typename U>
        struct rebind {
            using other = stateful_allocator<U>;
        };

        pointer allocate(size_type n) { return standard_allocator<T>::allocate(n); }

        void deallocate(pointer p, size_type n) noexcept { standard_allocator<T>::deallocate(p, n); }

        template <typename U>
        bool operator==(const stateful_allocator<U>& other) const noexcept {
            return id_ == other.id_;
        }

        template <typename U>
        bool operator!=(const stateful_allocator<U>& other) const noexcept {
            return id_ != other.id_;
        }
    };
} // namespace


TEST(CoreTraceAllocatorTest, DeallocateRemovesOnlyTheMatchingAddress) {
    trace_allocator<int> allocator;
    EXPECT_TRUE(allocator.traces().empty());
    const size_t counts[] = {0, 1, 2};
    int* first = nullptr;
    int* second = nullptr;
    for (size_t i = 0; i < 3; ++i) {
        auto* allocated = allocator.allocate(counts[i]);
        if (counts[i] == 0) {
            EXPECT_EQ(allocated, nullptr);
        } else {
            EXPECT_NE(allocated, nullptr);
            if (counts[i] == 1) {
                first = allocated;
            } else {
                second = allocated;
            }
        }
    }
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
    char* storage = nullptr;
    for (size_t i = 0; i < 2; ++i) {
        const size_t count = i == 0 ? 0 : 7;
        auto* allocated = rebound.allocate(count);
        if (count == 0) {
            EXPECT_EQ(allocated, nullptr);
        } else {
            storage = allocated;
        }
    }
    EXPECT_TRUE(original.traces().contains(storage));
    EXPECT_TRUE(copy.traces().contains(storage));
    EXPECT_TRUE(distinct.traces().empty());
    rebound.deallocate(storage, 7);
    EXPECT_TRUE(original.traces().empty());
}

TEST(CoreTraceAllocatorTest, NullDeallocateAndConstAccessorsAreSafe) {
    trace_allocator<int> allocator;
    allocator.deallocate(nullptr);
    allocator.deallocate(nullptr, 3);
    const trace_allocator<int>& const_allocator = allocator;
    EXPECT_TRUE(const_allocator.traces().empty());
    EXPECT_EQ(const_allocator.traces_shared(), allocator.traces_shared());
    EXPECT_EQ(const_allocator.get_base(), allocator.get_base());
    allocator = allocator;
    EXPECT_TRUE(allocator.traces().empty());
}

TEST(CoreTraceAllocatorTest, DestructorPrintsTrackedEntriesWithoutOwningPointers) {
    {
        trace_allocator<int> allocator;
        allocator.traces()[nullptr] = stacktrace::current(0);
        allocator.traces()[reinterpret_cast<void*>(static_cast<uintptr_t>(0x1000))] = stacktrace::current(0);
        const trace_allocator<int>& const_allocator = allocator;
        EXPECT_TRUE(const_allocator.traces().contains(nullptr));
    }
    SUCCEED();
}

TEST(CoreTraceAllocatorTest, CopyAssignmentAdoptsTrackingAndReleasesOldTable) {
    trace_allocator<int> source;
    trace_allocator<int> target;
    void* source_entry = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1000));
    void* target_entry = reinterpret_cast<void*>(static_cast<uintptr_t>(0x2000));
    source.traces()[source_entry] = stacktrace::current(0);
    target.traces()[target_entry] = stacktrace::current(0);
    target = source;
    EXPECT_EQ(target.traces_shared(), source.traces_shared());
    EXPECT_TRUE(target == source);
    EXPECT_TRUE(target.traces().contains(source_entry));
    EXPECT_FALSE(target.traces().contains(target_entry));
    source.traces().clear();
    EXPECT_TRUE(target.traces().empty());
}

TEST(CoreTraceAllocatorTest, DeallocateUntrackedPointerStillReturnsStorage) {
    trace_allocator<int> allocator;
    auto* storage = allocator.get_base().allocate(3);
    allocator.deallocate(storage, 3);
    EXPECT_TRUE(allocator.traces().empty());
}

TEST(CoreTraceAllocatorTest, SharedTracesDoNotMakeUnequalBaseAllocatorsEqual) {
    using allocator = trace_allocator<int, stateful_allocator<int>>;
    allocator left;
    auto right = left;
    right.get_base().id_ = 1;
    EXPECT_TRUE(left.traces_shared() == right.traces_shared());
    EXPECT_FALSE(left == right);
    EXPECT_TRUE(left != right);
    left.get_base().id_ = 1;
    EXPECT_TRUE(left == right);
    EXPECT_FALSE(left != right);
}
