#include <NeForce/core/simd/bytes.hpp>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchBytesTest, PartialAccessAtEveryLengthAndMaskSignBit) {
    simd_test::byte_boundaries(simd::load_bytes_n, simd::store_bytes_n, simd::blend_bytes, simd::to_bitmask);
}
