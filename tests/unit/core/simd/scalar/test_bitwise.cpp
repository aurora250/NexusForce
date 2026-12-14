#include <NeForce/core/simd/scalar/bitwise.hpp>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarBitwiseTest, BitwiseMasksAndFifteenByteShifts) {
    simd_test::bitwise_boundaries(simd::scalar::bit_andnot, simd::scalar::popcount, simd::scalar::shift_left_bytes<15>,
                                  simd::scalar::shift_right_bytes<15>);
}
