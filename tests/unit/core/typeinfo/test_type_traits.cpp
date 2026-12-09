#include <NeForce/core/numeric/int128.hpp>
#include <NeForce/core/typeinfo/type_traits.hpp>
#include <gtest/gtest.h>
using namespace neforce;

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
