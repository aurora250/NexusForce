#include <NeForce/core/numeric/int128.hpp>
#include <NeForce/core/typeinfo/type_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

namespace {
    struct complete {};
    struct incomplete;
    enum class wire_code : unsigned short {
    };
    using function_type = int(double);
} // namespace


TEST(TypeTraitsTest, IsIntegral) {
    EXPECT_TRUE(is_integral_v<uint128_t>);
    EXPECT_TRUE(is_integral_v<int128_t>);
}

TEST(TypeTraitsTest, IsUnsigned) {
    EXPECT_TRUE(is_unsigned_v<uint128_t>);
    EXPECT_FALSE(is_unsigned_v<int128_t>);
}

TEST(TypeTraitsTest, IsSigned) {
    EXPECT_FALSE(is_signed_v<uint128_t>);
    EXPECT_TRUE(is_signed_v<int128_t>);
}

TEST(TypeTraitsTest, DecayAndRemovalRetainOnlyExpectedTypeStructure) {
    static_assert(is_same_v<remove_cvref_t<const volatile int&>, int>, "remove reference and both qualifiers");
    static_assert(is_same_v<remove_cv_t<const int* const>, const int*>, "preserve pointee const");
    static_assert(is_same_v<remove_all_extents_t<const int[][2][3]>, const int>, "preserve array element const");
    static_assert(is_same_v<decay_t<int(&)[3]>, int*>, "arrays decay to element pointers");
    static_assert(is_same_v<decay_t<function_type&>, int (*)(double)>, "functions decay to function pointers");
    static_assert(is_same_v<decay_t<int* const&>, int*>, "decay removes top-level const and reference");
}

TEST(TypeTraitsTest, ArrayCategoriesAndExtentsHandleUnknownAndOutOfRangeDimensions) {
    using shape = int[][2][3];
    static_assert(is_array_v<shape>, "mixed dimensions still form an array");
    static_assert(is_unbounded_array_v<shape>, "the outer dimension is unknown");
    static_assert(!is_bounded_array_v<shape>, "inner bounds do not bound the outer dimension");
    static_assert(is_bounded_array_v<int[2]>, "an explicit length is a bound");
    static_assert(!is_array_v<int*>, "a pointer is not an array");
    EXPECT_EQ(rank<shape>::value, 3u);
    EXPECT_EQ((extent<shape, 0>::value), 0u);
    EXPECT_EQ((extent<shape, 1>::value), 2u);
    EXPECT_EQ((extent<shape, 2>::value), 3u);
    EXPECT_EQ((extent<shape, 3>::value), 0u);
}

TEST(TypeTraitsTest, CompletenessAndEnumerationRespectTypeBoundaries) {
    static_assert(is_complete_v<complete>, "an empty definition is complete");
    static_assert(!is_complete_v<incomplete>, "a forward declaration is incomplete");
    static_assert(is_complete_v<incomplete*>, "pointer completeness is independent of its pointee");
    static_assert(is_enum_v<wire_code>, "scoped enumerations are enums");
    static_assert(!is_enum_v<unsigned short>, "the underlying integer is not an enum");
    static_assert(is_same_v<underlying_type_t<wire_code>, unsigned short>, "explicit underlying integer type");
}

TEST(TypeTraitsTest, SwapArraysAndInitializeDefaultValues) {
    int first[] = {1, 2, 3};
    int second[] = {4, 5, 6};
    swap(first, first);
    EXPECT_EQ(first[0], 1);
    EXPECT_EQ(first[2], 3);
    swap(first, second);
    EXPECT_EQ(first[0], 4);
    EXPECT_EQ(second[2], 3);
    EXPECT_EQ(initialize<int>(), 0);
    complete initialized = initialize<complete>();
    (void) initialized;
    EXPECT_EQ(initialize<double>(), 0.0);
    int scalar_a = 1;
    int scalar_b = 2;
    swap(scalar_a, scalar_b);
    EXPECT_EQ(scalar_a, 2);
    EXPECT_EQ(scalar_b, 1);
}
