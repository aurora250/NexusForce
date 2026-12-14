#include <NeForce/core/simd/compare.hpp>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchCompareTest, OrderedFloatAndSignedIntegerComparisons) {
    simd_test::compare_boundaries(simd::cmpeq_f32, simd::cmpge_f32, simd::cmpgt_i16);
}
