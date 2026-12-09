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
    static_assert(is_same_v<get_size_type<widening_allocator>::type, unsigned long long>, "nested size_type wins");
    static_assert(is_same_v<get_size_type<standard_allocator<int>>::type, standard_allocator<int>::size_type>,
                  "standard_allocator size type");
}

TEST(AllocatorTraitsExtractorTest, SizeTypeFallsBackToUnsignedDifference) {
    static_assert(is_same_v<get_size_type<minimal_allocator>::type, make_unsigned_t<ptrdiff_t>>,
                  "size type is the unsigned difference type");
}
