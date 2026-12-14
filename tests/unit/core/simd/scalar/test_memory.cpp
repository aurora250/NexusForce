#include <NeForce/core/simd/scalar/memory.hpp>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarMemoryTest, PartialLoadStoreAndBothOverlapDirections) {
    simd_test::memory_boundaries(simd::scalar::memory_move, simd::scalar::loadl_epi64, simd::scalar::storel_epi64);
}
