#include <NeForce/core/simd/arithmetic.hpp>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchArithmeticTest, WrappingSaturationAndRoundedAverage) {
    simd_test::arithmetic_boundaries(simd::add_i8, simd::sub_i8, simd::saturated_add_i8, simd::saturated_sub_i8,
                                     simd::avg_u16);
}
