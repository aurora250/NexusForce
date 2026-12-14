#include <NeForce/core/simd/memory.hpp>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchMemoryTest, PartialLoadStoreAndBothOverlapDirections) {
    simd_test::memory_boundaries(simd::memory_move, simd::loadl_epi64, simd::storel_epi64);
}
