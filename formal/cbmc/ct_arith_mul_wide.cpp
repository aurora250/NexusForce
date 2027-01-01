/*
 * Bounded CBMC harness for direct unsigned __int128 references of ct_mul
 * in src/core/crypto/ct_arith.hpp.
 *
 * Both entries are opt-in, unresolved targets. They compare the results with
 * an unsigned __int128 multiplication and are not weakened. The count=1 entry
 * did not finish within 60 s (an earlier equivalent entry did not finish
 * within 180 s); the count=2 entry did not finish within 61 s; a previously
 * combined count in [1,2] entry did not finish within 900 s. All stopped in
 * propositional reduction. Neither current entry is part of the default
 * verified run until it actually returns VERIFICATION SUCCESSFUL. The
 * mathematically equivalent count=1 reference using an exact 64-bit product is
 * in ct_arith_base.cpp.
 */

#include "core/crypto/ct_arith.hpp"

#ifndef NEFORCE_CBMC_TYPES_STUB_ACTIVE
#    error "CBMC harness must compile against formal/cbmc/stub/NeForce/core/typeinfo/types.hpp"
#endif

extern "C" uint32_t nondet_u32(void);

namespace cbmc_harness {

    static void fill_nondet(uint32_t* buffer, const size_t count) {
        for (size_t i = 0; i < count; ++i) {
            buffer[i] = nondet_u32();
        }
    }

    static unsigned __int128 load_le(const uint32_t* limbs, const uint32_t count) {
        unsigned __int128 value = static_cast<unsigned __int128>(limbs[0]);
        if (count > 1u) {
            value |= static_cast<unsigned __int128>(limbs[1]) << 32;
        }
        return value;
    }

} // namespace cbmc_harness

extern "C" void check_ct_mul_count1_wide(void) {
    uint32_t lhs[4];
    uint32_t rhs[4];
    uint32_t result[4] = {0, 0, 0, 0};
    cbmc_harness::fill_nondet(lhs, 4);
    cbmc_harness::fill_nondet(rhs, 4);
    neforce::inner::ct_mul(result, lhs, rhs, 1u);
    const unsigned __int128 lhs_value = cbmc_harness::load_le(lhs, 1u);
    const unsigned __int128 rhs_value = cbmc_harness::load_le(rhs, 1u);
    const unsigned __int128 product = lhs_value * rhs_value;
    __CPROVER_assert(result[0] == static_cast<uint32_t>(product),
                     "ct_mul: result[0] (count=1, unsigned __int128 reference)");
    __CPROVER_assert(result[1] == static_cast<uint32_t>(product >> 32),
                     "ct_mul: result[1] (count=1, unsigned __int128 reference)");
}

extern "C" void check_ct_mul_count2(void) {
    uint32_t lhs[4];
    uint32_t rhs[4];
    uint32_t result[4] = {0, 0, 0, 0};
    cbmc_harness::fill_nondet(lhs, 4);
    cbmc_harness::fill_nondet(rhs, 4);
    neforce::inner::ct_mul(result, lhs, rhs, 2u);
    const unsigned __int128 lhs_value =
            static_cast<unsigned __int128>(lhs[0]) | (static_cast<unsigned __int128>(lhs[1]) << 32);
    const unsigned __int128 rhs_value =
            static_cast<unsigned __int128>(rhs[0]) | (static_cast<unsigned __int128>(rhs[1]) << 32);
    const unsigned __int128 product = lhs_value * rhs_value;
    __CPROVER_assert(result[0] == static_cast<uint32_t>(product),
                     "ct_mul: result[0] (count=2, unsigned __int128 reference)");
    __CPROVER_assert(result[1] == static_cast<uint32_t>(product >> 32),
                     "ct_mul: result[1] (count=2, unsigned __int128 reference)");
    __CPROVER_assert(result[2] == static_cast<uint32_t>(product >> 64),
                     "ct_mul: result[2] (count=2, unsigned __int128 reference)");
    __CPROVER_assert(result[3] == static_cast<uint32_t>(product >> 96),
                     "ct_mul: result[3] (count=2, unsigned __int128 reference)");
}
