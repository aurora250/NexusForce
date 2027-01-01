/*
 * Bounded CBMC harness for the base primitives in
 * src/core/crypto/ct_arith.hpp.
 *
 * Each extern "C" entry point is checked independently. Array lengths are at
 * least the largest limb count that the harness's assumed count range can
 * address; reference values are computed with unsigned __int128, not with the
 * production helpers. Property labels state the count range or precondition
 * being checked. None of these properties is an L2 refinement or an L3
 * machine-code claim.
 */

#include "core/crypto/ct_arith.hpp"

#ifndef NEFORCE_CBMC_TYPES_STUB_ACTIVE
#    error "CBMC harness must compile against formal/cbmc/stub/NeForce/core/typeinfo/types.hpp"
#endif

extern "C" uint32_t nondet_u32(void);

/* Matches neforce::inner::ct_max_limbs in src/core/crypto/ct_arith.hpp. */
#define CBMC_MAX_LIMBS 17

namespace cbmc_harness {

    static_assert(sizeof(uint32_t) == 4, "reference model requires 32-bit uint32_t");
    static_assert(sizeof(uint64_t) == 8, "reference model requires 64-bit uint64_t");
    static_assert(sizeof(unsigned __int128) == 16, "reference model requires a 128-bit unsigned __int128");

    static void fill_nondet(uint32_t* buffer, const size_t count) {
        for (size_t i = 0; i < count; ++i) {
            buffer[i] = nondet_u32();
        }
    }

    static uint32_t nondet_count(const uint32_t maximum) {
        const uint32_t count = nondet_u32();
        __CPROVER_assume(count >= 1u && count <= maximum);
        return count;
    }

    /* Little-endian value of limbs[0..count-1]. The array must have at least 4 limbs. */
    static unsigned __int128 load_le(const uint32_t* limbs, const uint32_t count) {
        unsigned __int128 value = static_cast<unsigned __int128>(limbs[0]);
        if (count > 1u) {
            value |= static_cast<unsigned __int128>(limbs[1]) << 32;
        }
        if (count > 2u) {
            value |= static_cast<unsigned __int128>(limbs[2]) << 64;
        }
        if (count > 3u) {
            value |= static_cast<unsigned __int128>(limbs[3]) << 96;
        }
        return value;
    }

} // namespace cbmc_harness

/*
 * ct_add: count in [1, 3]. For every count in that range the result limbs and
 * the returned carry must equal the base-2^32 limbs of lhs + rhs.
 */
extern "C" void check_ct_add(void) {
    uint32_t lhs[4];
    uint32_t rhs[4];
    uint32_t result[4] = {0, 0, 0, 0};
    cbmc_harness::fill_nondet(lhs, 4);
    cbmc_harness::fill_nondet(rhs, 4);
    const uint32_t count = cbmc_harness::nondet_count(3u);
    const uint32_t carry = neforce::inner::ct_add(result, lhs, rhs, count);
    const unsigned __int128 expected = cbmc_harness::load_le(lhs, count) + cbmc_harness::load_le(rhs, count);

    if (count == 1u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(expected), "ct_add: result[0] (count=1)");
        __CPROVER_assert(carry == static_cast<uint32_t>(expected >> 32), "ct_add: carry (count=1)");
    } else if (count == 2u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(expected), "ct_add: result[0] (count=2)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(expected >> 32), "ct_add: result[1] (count=2)");
        __CPROVER_assert(carry == static_cast<uint32_t>(expected >> 64), "ct_add: carry (count=2)");
    } else {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(expected), "ct_add: result[0] (count=3)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(expected >> 32), "ct_add: result[1] (count=3)");
        __CPROVER_assert(result[2] == static_cast<uint32_t>(expected >> 64), "ct_add: result[2] (count=3)");
        __CPROVER_assert(carry == static_cast<uint32_t>(expected >> 96), "ct_add: carry (count=3)");
    }
}

/*
 * ct_sub: count in [1, 4]. The result is lhs - rhs modulo 2^(32*count) and the
 * returned borrow is 1 exactly when the count-limb lhs is smaller than rhs.
 */
extern "C" void check_ct_sub(void) {
    uint32_t lhs[4];
    uint32_t rhs[4];
    uint32_t result[4] = {0, 0, 0, 0};
    cbmc_harness::fill_nondet(lhs, 4);
    cbmc_harness::fill_nondet(rhs, 4);
    const uint32_t count = cbmc_harness::nondet_count(4u);
    const uint32_t borrow = neforce::inner::ct_sub(result, lhs, rhs, count);
    const unsigned __int128 lhs_value = cbmc_harness::load_le(lhs, count);
    const unsigned __int128 rhs_value = cbmc_harness::load_le(rhs, count);
    const unsigned __int128 difference = lhs_value - rhs_value;
    const uint32_t expected_borrow = lhs_value < rhs_value ? 1u : 0u;

    if (count == 1u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(difference), "ct_sub: result[0] (count=1)");
        __CPROVER_assert(borrow == expected_borrow, "ct_sub: borrow (count=1)");
    } else if (count == 2u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(difference), "ct_sub: result[0] (count=2)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(difference >> 32), "ct_sub: result[1] (count=2)");
        __CPROVER_assert(borrow == expected_borrow, "ct_sub: borrow (count=2)");
    } else if (count == 3u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(difference), "ct_sub: result[0] (count=3)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(difference >> 32), "ct_sub: result[1] (count=3)");
        __CPROVER_assert(result[2] == static_cast<uint32_t>(difference >> 64), "ct_sub: result[2] (count=3)");
        __CPROVER_assert(borrow == expected_borrow, "ct_sub: borrow (count=3)");
    } else {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(difference), "ct_sub: result[0] (count=4)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(difference >> 32), "ct_sub: result[1] (count=4)");
        __CPROVER_assert(result[2] == static_cast<uint32_t>(difference >> 64), "ct_sub: result[2] (count=4)");
        __CPROVER_assert(result[3] == static_cast<uint32_t>(difference >> 96), "ct_sub: result[3] (count=4)");
        __CPROVER_assert(borrow == expected_borrow, "ct_sub: borrow (count=4)");
    }
}

/* ct_compare: count in [1, 4], returning -1, 0 or 1 by unsigned whole-value order. */
extern "C" void check_ct_compare(void) {
    uint32_t lhs[4];
    uint32_t rhs[4];
    cbmc_harness::fill_nondet(lhs, 4);
    cbmc_harness::fill_nondet(rhs, 4);
    const uint32_t count = cbmc_harness::nondet_count(4u);
    const int actual = neforce::inner::ct_compare(lhs, rhs, count);
    const unsigned __int128 lhs_value = cbmc_harness::load_le(lhs, count);
    const unsigned __int128 rhs_value = cbmc_harness::load_le(rhs, count);
    const int expected = lhs_value < rhs_value ? -1 : (lhs_value > rhs_value ? 1 : 0);
    __CPROVER_assert(actual == expected, "ct_compare: unsigned order -1/0/1 (count in [1,4])");
}

/*
 * ct_select: count in [1, 17], any 32-bit mask. Every bit of every addressed
 * limb is selected independently; the mask is deliberately not restricted to
 * 0 or 0xFFFFFFFF.
 */
extern "C" void check_ct_select(void) {
    uint32_t lhs[CBMC_MAX_LIMBS];
    uint32_t rhs[CBMC_MAX_LIMBS];
    uint32_t result[CBMC_MAX_LIMBS] = {0};
    cbmc_harness::fill_nondet(lhs, CBMC_MAX_LIMBS);
    cbmc_harness::fill_nondet(rhs, CBMC_MAX_LIMBS);
    const uint32_t count = cbmc_harness::nondet_count(static_cast<uint32_t>(CBMC_MAX_LIMBS));
    const uint32_t mask = nondet_u32();
    neforce::inner::ct_select(result, lhs, rhs, mask, count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t expected = (lhs[i] & ~mask) | (rhs[i] & mask);
        __CPROVER_assert(result[i] == expected, "ct_select: per-limb bit selection (count in [1,17], any mask)");
    }
}

/* ct_nonzero: count in [1, 17], returning 1 iff some addressed limb is nonzero. */
extern "C" void check_ct_nonzero(void) {
    uint32_t value[CBMC_MAX_LIMBS];
    cbmc_harness::fill_nondet(value, CBMC_MAX_LIMBS);
    const uint32_t count = cbmc_harness::nondet_count(static_cast<uint32_t>(CBMC_MAX_LIMBS));
    const uint32_t actual = neforce::inner::ct_nonzero(value, count);
    uint32_t combined = 0;
    for (uint32_t i = 0; i < count; ++i) {
        combined |= value[i];
    }
    const uint32_t expected = combined != 0u ? 1u : 0u;
    __CPROVER_assert(actual == expected, "ct_nonzero: 1 iff any limb nonzero (count in [1,17])");
}

/*
 * ct_bit_mask: count in [1, 17] and bit < 32*count. This is the public
 * precondition of the model; bit masks outside that range are out of scope.
 */
extern "C" void check_ct_bit_mask(void) {
    uint32_t value[CBMC_MAX_LIMBS];
    cbmc_harness::fill_nondet(value, CBMC_MAX_LIMBS);
    const uint32_t count = cbmc_harness::nondet_count(static_cast<uint32_t>(CBMC_MAX_LIMBS));
    const uint32_t bit = nondet_u32();
    __CPROVER_assume(bit < 32u * count);
    const uint32_t actual = neforce::inner::ct_bit_mask(value, bit);
    const uint32_t expected = ((value[bit / 32u] >> (bit % 32u)) & 1u) != 0u ? 0xFFFFFFFFu : 0u;
    __CPROVER_assert(actual == expected, "ct_bit_mask: 0 or 0xFFFFFFFF for bit < 32*count (count in [1,17])");
}

/*
 * ct_mul: count == 1. With one 32-bit limb per operand the exact product fits
 * in uint64_t, so this reference computes it with 64-bit multiplication. The
 * direct unsigned __int128 references for count=1 and count=2 are retained in
 * ct_arith_mul_wide.cpp; they did not finish within the local SAT budget and
 * are not claimed as verified here.
 */
extern "C" void check_ct_mul_count1(void) {
    uint32_t lhs[4];
    uint32_t rhs[4];
    uint32_t result[4] = {0, 0, 0, 0};
    cbmc_harness::fill_nondet(lhs, 4);
    cbmc_harness::fill_nondet(rhs, 4);
    neforce::inner::ct_mul(result, lhs, rhs, 1u);
    const uint64_t product = static_cast<uint64_t>(lhs[0]) * static_cast<uint64_t>(rhs[0]);

    __CPROVER_assert(result[0] == static_cast<uint32_t>(product), "ct_mul: result[0] (count=1, exact 64-bit product)");
    __CPROVER_assert(result[1] == static_cast<uint32_t>(product >> 32),
                     "ct_mul: result[1] (count=1, exact 64-bit product)");
}
