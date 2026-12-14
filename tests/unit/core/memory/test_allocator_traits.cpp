#include <NeForce/core/memory/standard_allocator.hpp>
#include <NeForce/core/memory/allocator_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct minimal_allocator {
        using value_type = int;
    };

    struct widening_allocator {
        using value_type = char;
    };

    struct allocation_probe {
        int value_;
        int* destructed_;

        allocation_probe(int value, int& destructed) noexcept :
        value_(value),
        destructed_(&destructed) {}
        ~allocation_probe() { ++*destructed_; }
    };

    template <typename T>
    struct fallback_allocator {
        using value_type = T;
        int tag_;

        T* allocate(size_t count) { return standard_allocator<T>{}.allocate(count); }
        void deallocate(T* pointer, size_t count) { standard_allocator<T>{}.deallocate(pointer, count); }
    };

    struct member_allocator : fallback_allocator<allocation_probe> {
        int construct_calls_ = 0;
        int destroy_calls_ = 0;

        explicit member_allocator(int tag) :
        fallback_allocator<allocation_probe>{tag} {}

        void construct(allocation_probe* target, int value, int& destructed) noexcept {
            ++construct_calls_;
            neforce::construct(target, value + 1, destructed);
        }

        void destroy(allocation_probe* target) noexcept {
            ++destroy_calls_;
            neforce::destroy(target);
        }

        size_t max_size() const noexcept { return 17; }
        member_allocator select_on_container_copy_construction() const { return member_allocator(tag_ + 1); }
    };
} // namespace


TEST(AllocatorTraitsExtractorTest, PointerTypeFallsBackToValueTypePointer) {
    static_assert(is_same_v<get_pointer_type<minimal_allocator>::type, int*>, "value_type* fallback");
}

TEST(AllocatorTraitsExtractorTest, PointerTypePrefersNestedAlias) {
    static_assert(is_same_v<get_pointer_type<standard_allocator<double>>::type, double*>, "nested pointer wins");
    static_assert(is_same_v<get_pointer_type<widening_allocator>::type, char*>, "nested pointer for char");
}

TEST(AllocatorTraitsExtractorTest, DifferenceTypeFromPointerTraits) {
    static_assert(is_same_v<get_difference_type<minimal_allocator>::type, ptrdiff_t>, "fallback via pointer_traits");
}

TEST(AllocatorTraitsExtractorTest, DifferenceTypePrefersNestedAlias) {
    struct with_difference {
        using value_type = int;
        using difference_type = short;
    };
    static_assert(is_same_v<get_difference_type<with_difference>::type, short>, "nested difference_type wins");
}

TEST(AllocatorTraitsExtractorTest, SizeTypePrefersNestedAlias) {
    static_assert(is_same_v<get_size_type<widening_allocator>::type, size_t>, "nested size_type wins");
    static_assert(is_same_v<get_size_type<standard_allocator<int>>::type, standard_allocator<int>::size_type>,
                  "standard_allocator size type");
}

TEST(AllocatorTraitsExtractorTest, SizeTypeFallsBackToUnsignedDifference) {
    static_assert(is_same_v<get_size_type<minimal_allocator>::type, make_unsigned_t<ptrdiff_t>>,
                  "size type is the unsigned difference type");
}

TEST(AllocatorTraitsTest, FallbackConstructAndDestroyRunTheObjectLifetime) {
    using traits = allocator_traits<fallback_allocator<allocation_probe>>;
    fallback_allocator<allocation_probe> alloc{5};
    static_assert(is_same_v<traits::rebind_alloc<int>, fallback_allocator<int>>, "first template argument is rebound");
    static_assert(is_same_v<traits::rebind_traits<int>, allocator_traits<fallback_allocator<int>>>, "rebound traits");
    static_assert(is_same_v<traits::const_pointer, const allocation_probe*>, "const pointer fallback");
    EXPECT_EQ(traits::select_on_container_copy_construction(alloc).tag_, 5);
    EXPECT_EQ(traits::max_size(alloc), numeric_traits<size_t>::max() / sizeof(allocation_probe));

    auto* slots = traits::allocate(alloc, 2);
    ASSERT_NE(slots, nullptr);
    int destructed = 0;
    traits::construct(alloc, slots, 0, destructed);
    traits::construct(alloc, slots + 1, -7, destructed);
    EXPECT_EQ(slots->value_, 0);
    EXPECT_EQ(slots[1].value_, -7);
    traits::destroy(alloc, slots + 1);
    traits::destroy(alloc, slots);
    traits::deallocate(alloc, slots, 2);
    EXPECT_EQ(destructed, 2);
}

TEST(AllocatorTraitsTest, PreferAllocatorMembersWhenProvided) {
    using traits = allocator_traits<member_allocator>;
    member_allocator alloc(-1);
    auto selected = traits::select_on_container_copy_construction(alloc);
    EXPECT_EQ(alloc.tag_, -1);
    EXPECT_EQ(selected.tag_, 0);
    EXPECT_EQ(traits::max_size(alloc), 17u);

    auto* slot = traits::allocate(alloc, 1);
    ASSERT_NE(slot, nullptr);
    int destructed = 0;
    traits::construct(alloc, slot, -4, destructed);
    EXPECT_EQ(slot->value_, -3);
    EXPECT_EQ(alloc.construct_calls_, 1);
    EXPECT_EQ(alloc.destroy_calls_, 0);
    traits::destroy(alloc, slot);
    traits::deallocate(alloc, slot, 1);
    EXPECT_EQ(alloc.destroy_calls_, 1);
    EXPECT_EQ(destructed, 1);
}
