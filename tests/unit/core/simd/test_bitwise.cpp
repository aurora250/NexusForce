#include <NeForce/core/simd/bitwise.hpp>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchBitwiseTest, BitwiseMasksAndFifteenByteShifts) {
    simd_test::bitwise_boundaries(simd::bit_andnot, simd::popcount, simd::shift_left_bytes<15>,
                                  simd::shift_right_bytes<15>);
}
