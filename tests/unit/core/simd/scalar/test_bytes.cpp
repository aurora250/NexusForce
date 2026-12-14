#include <NeForce/core/simd/scalar/bytes.hpp>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarBytesTest, PartialAccessAtEveryLengthAndMaskSignBit) {
    simd_test::byte_boundaries(simd::scalar::load_bytes_n, simd::scalar::store_bytes_n, simd::scalar::blend_bytes,
                               simd::scalar::to_bitmask);
}
