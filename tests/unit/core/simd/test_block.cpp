#include <NeForce/core/simd/block.hpp>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchBlockTest, UnalignedVectorBoundariesAndTrailingSentinels) {
    simd_test::block_boundaries(simd::add_i8_block, simd::cmpeq_i8_block);
}
