#include <NeForce/core/simd/compare.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
#include "simd_cases.hpp"
using namespace neforce;

TEST(SimdDispatchCompareTest, OrderedFloatAndSignedIntegerComparisons) {
#ifdef NEFORCE_ARCH_LOONGARCH
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "QEMU LoongArch user mode traps scalar floating-point comparisons";
    }
#endif
    simd_test::compare_boundaries(simd::cmpeq_f32, simd::cmpge_f32, simd::cmpgt_i16);
}
