#include <NeForce/core/simd/scalar/arithmetic.hpp>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarArithmeticTest, WrappingSaturationAndRoundedAverage) {
    simd_test::arithmetic_boundaries(simd::scalar::add_i8, simd::scalar::sub_i8, simd::scalar::saturated_add_i8,
                                     simd::scalar::saturated_sub_i8, simd::scalar::avg_u16);
}
