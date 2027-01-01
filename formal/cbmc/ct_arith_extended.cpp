/*
 * Bounded CBMC harness for the extended base primitives in
 * src/core/crypto/ct_arith.hpp:
 *
 *   ct_cond_sub_high, ct_from_bytes, ct_to_bytes,
 *   ct_reduce_once, ct_mod_add, ct_mod_sub.
 *
 * The harness includes the real production header and compares the results
 * with independent reference values (unsigned __int128 / fixed-width
 * arithmetic or the mathematical modular specification), not with copies of
 * the production loops. None of these properties is an L2 refinement or an L3
 * machine-code claim.
 */

#include "core/crypto/ct_arith.hpp"

#ifndef NEFORCE_CBMC_TYPES_STUB_ACTIVE
#    error "CBMC harness must compile against formal/cbmc/stub/NeForce/core/typeinfo/types.hpp"
#endif

extern "C" uint32_t nondet_u32(void);

namespace cbmc_harness {

    static_assert(sizeof(uint32_t) == 4, "reference model requires 32-bit uint32_t");
    static_assert(sizeof(uint64_t) == 8, "reference model requires 64-bit uint64_t");
    static_assert(sizeof(unsigned __int128) == 16, "reference model requires a 128-bit unsigned __int128");

    /* Fixed legal contexts used by the modular helpers. */
    static constexpr uint32_t MODULUS_ONE = 1000003u;
    static constexpr uint64_t MODULUS_TWO = 4294967311ull; /* 2^32 + 15, prime */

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

    /*
     * Byte at a constant position of the 12-byte (96-bit) little-endian
     * image of a value. The switch keeps every 128-bit shift constant.
     */
    static byte_t byte_of_128(const unsigned __int128 value, const uint32_t position) {
        switch (position) {
            case 0u:
                return static_cast<byte_t>(value);
            case 1u:
                return static_cast<byte_t>(value >> 8);
            case 2u:
                return static_cast<byte_t>(value >> 16);
            case 3u:
                return static_cast<byte_t>(value >> 24);
            case 4u:
                return static_cast<byte_t>(value >> 32);
            case 5u:
                return static_cast<byte_t>(value >> 40);
            case 6u:
                return static_cast<byte_t>(value >> 48);
            case 7u:
                return static_cast<byte_t>(value >> 56);
            case 8u:
                return static_cast<byte_t>(value >> 64);
            case 9u:
                return static_cast<byte_t>(value >> 72);
            case 10u:
                return static_cast<byte_t>(value >> 80);
            case 11u:
                return static_cast<byte_t>(value >> 88);
            default:
                return 0u;
        }
    }

    /*
     * The two fixture contexts are the field values that ct_mont_init would
     * produce for the chosen modulus/count/bits (M1 does not verify
     * ct_mont_init itself). The modular helpers under test read only count
     * and modulus; the remaining fields are set to their legal values so the
     * same fixtures are usable by the Montgomery target.
     */
    static void fill_context(neforce::inner::ct_mont_context& context, const uint32_t count) {
        if (count == 1u) {
            context.count = 1u;
            context.bits = 32u;
            context.n0 = 0x877E6595u; /* -1000003^-1 mod 2^32 */
            context.modulus[0] = 1000003u;
            context.minus_two[0] = 1000001u;
            context.r2[0] = 350687u;       /* 2^64 mod 1000003 */
            context.one_mont[0] = 954414u; /* 2^32 mod 1000003 */
        } else {
            context.count = 2u;
            context.bits = 64u;
            context.n0 = 0x11111111u; /* -15^-1 mod 2^32 */
            context.modulus[0] = 15u;
            context.modulus[1] = 1u;
            context.minus_two[0] = 13u;
            context.minus_two[1] = 1u;
            context.r2[0] = 50625u;     /* 2^128 mod (2^32 + 15) */
            context.one_mont[0] = 225u; /* 2^64 mod (2^32 + 15) */
        }
    }

} // namespace cbmc_harness

/*
 * ct_cond_sub_high: count in [1, 3]; value has count + 1 limbs and modulus
 * has count limbs. The result has count + 1 limbs and equals value - modulus
 * when value >= modulus (zero-extended to count + 1 limbs), otherwise value.
 */
extern "C" void check_ct_cond_sub_high(void) {
    uint32_t value[4];
    uint32_t modulus[3];
    uint32_t result[4] = {0, 0, 0, 0};
    cbmc_harness::fill_nondet(value, 4);
    cbmc_harness::fill_nondet(modulus, 3);
    const uint32_t count = cbmc_harness::nondet_count(3u);
    neforce::inner::ct_cond_sub_high(result, value, modulus, count);

    const unsigned __int128 value_value = cbmc_harness::load_le(value, count + 1u);
    const unsigned __int128 modulus_value = cbmc_harness::load_le(modulus, count);
    const unsigned __int128 expected = value_value >= modulus_value ? value_value - modulus_value : value_value;

    if (count == 1u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(expected),
                         "ct_cond_sub_high: result[0] (count=1, conditional subtract)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(expected >> 32),
                         "ct_cond_sub_high: result[1] (count=1, conditional subtract)");
    } else if (count == 2u) {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(expected),
                         "ct_cond_sub_high: result[0] (count=2, conditional subtract)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(expected >> 32),
                         "ct_cond_sub_high: result[1] (count=2, conditional subtract)");
        __CPROVER_assert(result[2] == static_cast<uint32_t>(expected >> 64),
                         "ct_cond_sub_high: result[2] (count=2, conditional subtract)");
    } else {
        __CPROVER_assert(result[0] == static_cast<uint32_t>(expected),
                         "ct_cond_sub_high: result[0] (count=3, conditional subtract)");
        __CPROVER_assert(result[1] == static_cast<uint32_t>(expected >> 32),
                         "ct_cond_sub_high: result[1] (count=3, conditional subtract)");
        __CPROVER_assert(result[2] == static_cast<uint32_t>(expected >> 64),
                         "ct_cond_sub_high: result[2] (count=3, conditional subtract)");
        __CPROVER_assert(result[3] == static_cast<uint32_t>(expected >> 96),
                         "ct_cond_sub_high: result[3] (count=3, conditional subtract)");
    }
}

/*
 * ct_from_bytes: count in [1, 3] and bytes in [0, 4*count]. Input bytes are
 * big-endian, grouped into little-endian 32-bit limbs; limbs beyond the byte
 * length are zero. The value array starts with nondeterministic contents, and
 * limbs at or above count must remain untouched (zero padding is not an OOB
 * write).
 */
extern "C" void check_ct_from_bytes(void) {
    uint32_t value[4];
    uint32_t original[4];
    byte_t data[12];
    for (uint32_t i = 0; i < 4u; ++i) {
        original[i] = nondet_u32();
        value[i] = original[i];
    }
    for (uint32_t i = 0; i < 12u; ++i) {
        data[i] = static_cast<byte_t>(nondet_u32());
    }
    const size_t count = cbmc_harness::nondet_count(3u);
    const size_t bytes = static_cast<size_t>(nondet_u32());
    __CPROVER_assume(bytes <= 4u * count);

    neforce::inner::ct_from_bytes(value, count, data, bytes);

    /* Big-endian value of the byte string. */
    unsigned __int128 accumulated = 0;
    for (size_t i = 0; i < bytes; ++i) {
        accumulated = (accumulated << 8) | static_cast<unsigned __int128>(data[i]);
    }

    if (count == 1u) {
        __CPROVER_assert(value[0] == static_cast<uint32_t>(accumulated),
                         "ct_from_bytes: value[0] (count=1, big-endian bytes, zero padding)");
        __CPROVER_assert(value[1] == original[1], "ct_from_bytes: limb 1 untouched (count=1)");
        __CPROVER_assert(value[2] == original[2], "ct_from_bytes: limb 2 untouched (count=1)");
        __CPROVER_assert(value[3] == original[3], "ct_from_bytes: limb 3 untouched (count=1)");
    } else if (count == 2u) {
        __CPROVER_assert(value[0] == static_cast<uint32_t>(accumulated),
                         "ct_from_bytes: value[0] (count=2, big-endian bytes, zero padding)");
        __CPROVER_assert(value[1] == static_cast<uint32_t>(accumulated >> 32),
                         "ct_from_bytes: value[1] (count=2, big-endian bytes, zero padding)");
        __CPROVER_assert(value[2] == original[2], "ct_from_bytes: limb 2 untouched (count=2)");
        __CPROVER_assert(value[3] == original[3], "ct_from_bytes: limb 3 untouched (count=2)");
    } else {
        __CPROVER_assert(value[0] == static_cast<uint32_t>(accumulated),
                         "ct_from_bytes: value[0] (count=3, big-endian bytes, zero padding)");
        __CPROVER_assert(value[1] == static_cast<uint32_t>(accumulated >> 32),
                         "ct_from_bytes: value[1] (count=3, big-endian bytes, zero padding)");
        __CPROVER_assert(value[2] == static_cast<uint32_t>(accumulated >> 64),
                         "ct_from_bytes: value[2] (count=3, big-endian bytes, zero padding)");
        __CPROVER_assert(value[3] == original[3], "ct_from_bytes: limb 3 untouched (count=3)");
    }
}

/*
 * ct_to_bytes: count in [1, 3] and bytes in [0, 4*count]. Output is the
 * big-endian low `bytes` bytes of the value, left-padded with zero bytes when
 * `bytes` exceeds the limb width. Bytes at or above `bytes` must remain
 * untouched.
 */
extern "C" void check_ct_to_bytes(void) {
    byte_t data[12];
    byte_t original[12];
    for (uint32_t i = 0; i < 12u; ++i) {
        original[i] = static_cast<byte_t>(nondet_u32());
        data[i] = original[i];
    }
    uint32_t value[4];
    cbmc_harness::fill_nondet(value, 4);
    const size_t count = cbmc_harness::nondet_count(3u);
    const size_t bytes = static_cast<size_t>(nondet_u32());
    __CPROVER_assume(bytes <= 4u * count);

    neforce::inner::ct_to_bytes(data, bytes, value, count);

    const unsigned __int128 value_value = cbmc_harness::load_le(value, count);
    for (size_t i = 0; i < bytes; ++i) {
        const size_t position = bytes - 1 - i;
        const byte_t expected = cbmc_harness::byte_of_128(value_value, static_cast<uint32_t>(position));
        __CPROVER_assert(data[i] == expected,
                         "ct_to_bytes: big-endian output byte (count in [1,3], bytes in [0,4*count])");
    }
    for (size_t i = bytes; i < 12u; ++i) {
        __CPROVER_assert(data[i] == original[i], "ct_to_bytes: bytes after the requested length untouched");
    }
}

/*
 * ct_reduce_once: fixed count=1 (modulus 1000003) and count=2 (modulus
 * 2^32 + 15) contexts. Inputs satisfy value < 2*modulus, the domain where a
 * single conditional subtraction is the full reduction.
 */
extern "C" void check_ct_reduce_once(void) {
    neforce::inner::ct_mont_context context_one;
    cbmc_harness::fill_context(context_one, 1u);
    uint32_t value_one[1];
    value_one[0] = nondet_u32();
    __CPROVER_assume(value_one[0] < 2u * cbmc_harness::MODULUS_ONE);
    uint32_t result_one[1] = {0};
    neforce::inner::ct_reduce_once(result_one, value_one, context_one);
    const uint32_t expected_one =
            value_one[0] >= cbmc_harness::MODULUS_ONE ? value_one[0] - cbmc_harness::MODULUS_ONE : value_one[0];
    __CPROVER_assert(result_one[0] == expected_one,
                     "ct_reduce_once: count=1, modulus=1000003, value<2m, result=value mod m");

    neforce::inner::ct_mont_context context_two;
    cbmc_harness::fill_context(context_two, 2u);
    uint32_t value_two[2];
    cbmc_harness::fill_nondet(value_two, 2);
    const uint64_t value_two_value = static_cast<uint64_t>(value_two[0]) | (static_cast<uint64_t>(value_two[1]) << 32);
    __CPROVER_assume(value_two_value < 2ull * cbmc_harness::MODULUS_TWO);
    uint32_t result_two[2] = {0, 0};
    neforce::inner::ct_reduce_once(result_two, value_two, context_two);
    const uint64_t expected_two = value_two_value >= cbmc_harness::MODULUS_TWO
                                          ? value_two_value - cbmc_harness::MODULUS_TWO
                                          : value_two_value;
    __CPROVER_assert(result_two[0] == static_cast<uint32_t>(expected_two),
                     "ct_reduce_once: count=2, modulus=2^32+15, value<2m, result=value mod m (low)");
    __CPROVER_assert(result_two[1] == static_cast<uint32_t>(expected_two >> 32),
                     "ct_reduce_once: count=2, modulus=2^32+15, value<2m, result=value mod m (high)");
}

/*
 * ct_mod_add: fixed count=1 and count=2 contexts with lhs, rhs < modulus.
 * The result must be (lhs + rhs) mod modulus.
 */
extern "C" void check_ct_mod_add(void) {
    neforce::inner::ct_mont_context context_one;
    cbmc_harness::fill_context(context_one, 1u);
    uint32_t lhs_one[1];
    uint32_t rhs_one[1];
    lhs_one[0] = nondet_u32();
    rhs_one[0] = nondet_u32();
    __CPROVER_assume(lhs_one[0] < cbmc_harness::MODULUS_ONE);
    __CPROVER_assume(rhs_one[0] < cbmc_harness::MODULUS_ONE);
    uint32_t result_one[1] = {0};
    neforce::inner::ct_mod_add(result_one, lhs_one, rhs_one, context_one);
    const uint32_t sum_one = lhs_one[0] + rhs_one[0];
    const uint32_t expected_one = sum_one >= cbmc_harness::MODULUS_ONE ? sum_one - cbmc_harness::MODULUS_ONE : sum_one;
    __CPROVER_assert(result_one[0] == expected_one,
                     "ct_mod_add: count=1, modulus=1000003, lhs/rhs<m, result=(lhs+rhs) mod m");

    neforce::inner::ct_mont_context context_two;
    cbmc_harness::fill_context(context_two, 2u);
    uint32_t lhs_two[2];
    uint32_t rhs_two[2];
    cbmc_harness::fill_nondet(lhs_two, 2);
    cbmc_harness::fill_nondet(rhs_two, 2);
    const uint64_t lhs_two_value = static_cast<uint64_t>(lhs_two[0]) | (static_cast<uint64_t>(lhs_two[1]) << 32);
    const uint64_t rhs_two_value = static_cast<uint64_t>(rhs_two[0]) | (static_cast<uint64_t>(rhs_two[1]) << 32);
    __CPROVER_assume(lhs_two_value < cbmc_harness::MODULUS_TWO);
    __CPROVER_assume(rhs_two_value < cbmc_harness::MODULUS_TWO);
    uint32_t result_two[2] = {0, 0};
    neforce::inner::ct_mod_add(result_two, lhs_two, rhs_two, context_two);
    const uint64_t sum_two = lhs_two_value + rhs_two_value;
    const uint64_t expected_two = sum_two >= cbmc_harness::MODULUS_TWO ? sum_two - cbmc_harness::MODULUS_TWO : sum_two;
    __CPROVER_assert(result_two[0] == static_cast<uint32_t>(expected_two),
                     "ct_mod_add: count=2, modulus=2^32+15, lhs/rhs<m, result=(lhs+rhs) mod m (low)");
    __CPROVER_assert(result_two[1] == static_cast<uint32_t>(expected_two >> 32),
                     "ct_mod_add: count=2, modulus=2^32+15, lhs/rhs<m, result=(lhs+rhs) mod m (high)");
}

/*
 * ct_mod_sub: fixed count=1 and count=2 contexts with lhs, rhs < modulus.
 * The result must be lhs - rhs when lhs >= rhs, otherwise lhs + modulus - rhs.
 */
extern "C" void check_ct_mod_sub(void) {
    neforce::inner::ct_mont_context context_one;
    cbmc_harness::fill_context(context_one, 1u);
    uint32_t lhs_one[1];
    uint32_t rhs_one[1];
    lhs_one[0] = nondet_u32();
    rhs_one[0] = nondet_u32();
    __CPROVER_assume(lhs_one[0] < cbmc_harness::MODULUS_ONE);
    __CPROVER_assume(rhs_one[0] < cbmc_harness::MODULUS_ONE);
    uint32_t result_one[1] = {0};
    neforce::inner::ct_mod_sub(result_one, lhs_one, rhs_one, context_one);
    const uint32_t expected_one =
            lhs_one[0] >= rhs_one[0] ? lhs_one[0] - rhs_one[0] : lhs_one[0] + cbmc_harness::MODULUS_ONE - rhs_one[0];
    __CPROVER_assert(result_one[0] == expected_one,
                     "ct_mod_sub: count=1, modulus=1000003, lhs/rhs<m, result=(lhs-rhs) mod m");

    neforce::inner::ct_mont_context context_two;
    cbmc_harness::fill_context(context_two, 2u);
    uint32_t lhs_two[2];
    uint32_t rhs_two[2];
    cbmc_harness::fill_nondet(lhs_two, 2);
    cbmc_harness::fill_nondet(rhs_two, 2);
    const uint64_t lhs_two_value = static_cast<uint64_t>(lhs_two[0]) | (static_cast<uint64_t>(lhs_two[1]) << 32);
    const uint64_t rhs_two_value = static_cast<uint64_t>(rhs_two[0]) | (static_cast<uint64_t>(rhs_two[1]) << 32);
    __CPROVER_assume(lhs_two_value < cbmc_harness::MODULUS_TWO);
    __CPROVER_assume(rhs_two_value < cbmc_harness::MODULUS_TWO);
    uint32_t result_two[2] = {0, 0};
    neforce::inner::ct_mod_sub(result_two, lhs_two, rhs_two, context_two);
    const uint64_t expected_two = lhs_two_value >= rhs_two_value
                                          ? lhs_two_value - rhs_two_value
                                          : lhs_two_value + cbmc_harness::MODULUS_TWO - rhs_two_value;
    __CPROVER_assert(result_two[0] == static_cast<uint32_t>(expected_two),
                     "ct_mod_sub: count=2, modulus=2^32+15, lhs/rhs<m, result=(lhs-rhs) mod m (low)");
    __CPROVER_assert(result_two[1] == static_cast<uint32_t>(expected_two >> 32),
                     "ct_mod_sub: count=2, modulus=2^32+15, lhs/rhs<m, result=(lhs-rhs) mod m (high)");
}
