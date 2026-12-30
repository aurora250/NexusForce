#include <NeForce/core/simd/scalar/compare.hpp>
#include <helper/emulation.hpp>
#include <gtest/gtest.h>
#include "../simd_cases.hpp"
using namespace neforce;

TEST(SimdScalarCompareTest, OrderedFloatAndSignedIntegerComparisons) {
#ifdef NEFORCE_ARCH_LOONGARCH
    if (emulation::running_under_emulation()) {
        GTEST_SKIP() << "QEMU LoongArch user mode traps scalar floating-point comparisons";
    }
#endif
    simd_test::compare_boundaries(simd::scalar::cmpeq_f32, simd::scalar::cmpge_f32, simd::scalar::cmpgt_i16);
}
