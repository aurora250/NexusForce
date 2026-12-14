#include <NeForce/core/simd/scalar/compare.hpp>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarCompareTest, OrderedFloatAndSignedIntegerComparisons) {
    simd_test::compare_boundaries(simd::scalar::cmpeq_f32, simd::scalar::cmpge_f32, simd::scalar::cmpgt_i16);
}
