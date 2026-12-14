#include <NeForce/core/typeinfo/types.hpp>
#include <NeForce/core/typeinfo/type_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

TEST(CoreTypesTest, FixedWidthAndPointerSizedAliasesMeetTheirContracts) {
    static_assert(sizeof(int8_t) == 1 && sizeof(uint8_t) == 1, "8-bit integer widths");
    static_assert(sizeof(int16_t) == 2 && sizeof(uint16_t) == 2, "16-bit integer widths");
    static_assert(sizeof(int32_t) == 4 && sizeof(uint32_t) == 4, "32-bit integer widths");
    static_assert(sizeof(int64_t) == 8 && sizeof(uint64_t) == 8, "64-bit integer widths");
    static_assert(is_signed_v<int64_t> && is_unsigned_v<uint64_t>, "64-bit signedness");
    static_assert(sizeof(size_t) == sizeof(void*), "sizes have pointer width");
    static_assert(sizeof(ptrdiff_t) == sizeof(void*), "pointer differences have pointer width");
    static_assert(sizeof(uintptr_t) == sizeof(void*), "integer addresses have pointer width");
    static_assert(is_unsigned_v<byte_t>, "bytes are unsigned");
    static_assert(is_same_v<nullptr_t, decltype(nullptr)>, "null pointer type matches nullptr");
    int sample = 0;
    EXPECT_EQ(reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(&sample)), &sample);
}

TEST(CoreTypesTest, TagsPreserveCategoryHierarchyAndIgnoreIdentity) {
    static_assert(is_base_of_v<input_iterator_tag, contiguous_iterator_tag>, "contiguous implies input");
    static_assert(is_base_of_v<forward_iterator_tag, bidirectional_iterator_tag>, "bidirectional implies forward");
    static_assert(is_base_of_v<bidirectional_iterator_tag, random_access_iterator_tag>,
                  "random access implies bidirectional");
    static_assert(!is_base_of_v<input_iterator_tag, output_iterator_tag>, "output tags are independent");
    static_assert(!is_same_v<allocator_arg_tag, inplace_construct_tag>, "construction tags are distinct");
    static_assert(!is_same_v<pass_size_construct_tag<0>, pass_size_construct_tag<1>>, "size is part of the tag type");
    static_assert(!is_same_v<pass_template_construct_tag<>, pass_template_construct_tag<void>>,
                  "the parameter pack is part of the tag type");
    EXPECT_EQ(&(neforce::ignore = 0), &neforce::ignore);
    EXPECT_EQ(&(neforce::ignore = nullptr), &neforce::ignore);
}
