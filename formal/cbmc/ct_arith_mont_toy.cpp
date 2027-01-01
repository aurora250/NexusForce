/*
 * Bounded CBMC checks for the Montgomery and modular-exponentiation helpers in
 * src/core/crypto/ct_arith.hpp using a tiny fixed prime context.
 *
 * The modulus 97 (count=1, bits=7) is a toy fixture. These checks exercise the
 * actual production loops on a small field; they are not a proof for any
 * production curve modulus and not an L2/L3 claim.
 */

#include "core/crypto/ct_arith.hpp"

#ifndef NEFORCE_CBMC_TYPES_STUB_ACTIVE
#    error "CBMC harness must compile against formal/cbmc/stub/NeForce/core/typeinfo/types.hpp"
#endif

extern "C" uint32_t nondet_u32(void);

namespace cbmc_harness {

    static_assert(sizeof(uint32_t) == 4, "reference model requires 32-bit uint32_t");
    static_assert(sizeof(uint64_t) == 8, "reference model requires 64-bit uint64_t");

    static constexpr uint32_t MODULUS = 97u;
    static constexpr uint32_t R_COUNT1 = 35u;       /* 2^32 mod 97 */
    static constexpr uint32_t R_INV_COUNT1 = 61u;   /* 2^-32 mod 97 */
    static constexpr uint32_t R_INV_COUNT2 = 35u;   /* 2^-64 mod 97 */
    static constexpr uint32_t N0 = 0xa0fd5c5fu;     /* -97^-1 mod 2^32 */
    static constexpr uint32_t MINUS_TWO = 95u;

    static neforce::inner::ct_mont_context make_count1_context(void) {
        neforce::inner::ct_mont_context context;
        for (unsigned i = 0; i < 17; ++i) {
            context.modulus[i] = 0;
            context.minus_two[i] = 0;
            context.r2[i] = 0;
            context.one_mont[i] = 0;
        }
        context.count = 1u;
        context.bits = 7u;
        context.n0 = N0;
        context.modulus[0] = MODULUS;
        context.minus_two[0] = MINUS_TWO;
        context.r2[0] = 61u;       /* 2^64 mod 97 */
        context.one_mont[0] = R_COUNT1;
        return context;
    }

    static neforce::inner::ct_mont_context make_count2_context(void) {
        neforce::inner::ct_mont_context context = make_count1_context();
        context.count = 2u;
        context.bits = 64u;
        context.r2[0] = 35u;       /* 2^128 mod 97 (not used by ct_mont_mul) */
        context.one_mont[0] = 61u; /* 2^64 mod 97 (not used by ct_mont_mul) */
        return context;
    }

    static uint32_t pow_mod(const uint32_t base, unsigned exponent) {
        uint64_t result = 1u;
        uint64_t value = base % MODULUS;
        while (exponent != 0u) {
            if ((exponent & 1u) != 0u) {
                result = (result * value) % MODULUS;
            }
            value = (value * value) % MODULUS;
            exponent >>= 1u;
        }
        return static_cast<uint32_t>(result);
    }

} // namespace cbmc_harness

extern "C" void check_ct_mont_mul_toy_count1(void) {
    uint32_t lhs[1] = {0};
    uint32_t rhs[1] = {0};
    uint32_t result[1] = {0};
    lhs[0] = nondet_u32();
    rhs[0] = nondet_u32();
    __CPROVER_assume(lhs[0] < cbmc_harness::MODULUS);
    __CPROVER_assume(rhs[0] < cbmc_harness::MODULUS);
    const neforce::inner::ct_mont_context context = cbmc_harness::make_count1_context();
    neforce::inner::ct_mont_mul(result, lhs, rhs, context);
    const uint64_t product = static_cast<uint64_t>(lhs[0]) * static_cast<uint64_t>(rhs[0]);
    const uint64_t expected =
            (product * cbmc_harness::R_INV_COUNT1) % cbmc_harness::MODULUS;
    __CPROVER_assert(result[0] == static_cast<uint32_t>(expected),
                     "ct_mont_mul toy97: count=1 result=a*b*2^-32 mod 97");
}

extern "C" void check_ct_mont_mul_toy_count2(void) {
    uint32_t lhs[2] = {0, 0};
    uint32_t rhs[2] = {0, 0};
    uint32_t result[2] = {0, 0};
    lhs[0] = nondet_u32();
    rhs[0] = nondet_u32();
    __CPROVER_assume(lhs[0] < cbmc_harness::MODULUS);
    __CPROVER_assume(rhs[0] < cbmc_harness::MODULUS);
    const neforce::inner::ct_mont_context context = cbmc_harness::make_count2_context();
    neforce::inner::ct_mont_mul(result, lhs, rhs, context);
    const uint64_t product = static_cast<uint64_t>(lhs[0]) * static_cast<uint64_t>(rhs[0]);
    const uint64_t expected =
            (product * cbmc_harness::R_INV_COUNT2) % cbmc_harness::MODULUS;
    __CPROVER_assert(result[0] == static_cast<uint32_t>(expected),
                     "ct_mont_mul toy97: count=2 result=a*b*2^-64 mod 97");
    __CPROVER_assert(result[1] == 0u, "ct_mont_mul toy97: count=2 high limb");
}

extern "C" void check_ct_mont_pow_toy(void) {
    uint32_t base[1] = {0};
    uint32_t exponent[1] = {0};
    uint32_t result[1] = {0};
    base[0] = nondet_u32();
    exponent[0] = nondet_u32();
    __CPROVER_assume(base[0] < cbmc_harness::MODULUS);
    __CPROVER_assume(exponent[0] < 128u);
    const neforce::inner::ct_mont_context context = cbmc_harness::make_count1_context();
    neforce::inner::ct_mont_pow(result, base, exponent, context);
    const uint32_t normal_base =
            static_cast<uint32_t>((static_cast<uint64_t>(base[0]) * cbmc_harness::R_INV_COUNT1) %
                                  cbmc_harness::MODULUS);
    const uint32_t expected = static_cast<uint32_t>(
            (static_cast<uint64_t>(cbmc_harness::pow_mod(normal_base, exponent[0])) *
             cbmc_harness::R_COUNT1) %
            cbmc_harness::MODULUS);
    __CPROVER_assert(result[0] == expected,
                     "ct_mont_pow toy97: bits=7 result=(base*R^-1)^e*R mod 97");
}

extern "C" void check_ct_mod_exp_normal_toy(void) {
    uint32_t base[1] = {0};
    uint32_t exponent[1] = {0};
    uint32_t result[1] = {0};
    base[0] = nondet_u32();
    exponent[0] = nondet_u32();
    __CPROVER_assume(base[0] < cbmc_harness::MODULUS);
    __CPROVER_assume(exponent[0] < 128u);
    const neforce::inner::ct_mont_context context = cbmc_harness::make_count1_context();
    neforce::inner::ct_mod_exp_normal(result, base, exponent, context);
    __CPROVER_assert(result[0] == cbmc_harness::pow_mod(base[0], exponent[0]),
                     "ct_mod_exp_normal toy97: result=base^e mod 97");
}

extern "C" void check_ct_mod_inverse_prime_toy(void) {
    uint32_t value[1] = {0};
    uint32_t result[1] = {0};
    value[0] = nondet_u32();
    __CPROVER_assume(value[0] < cbmc_harness::MODULUS);
    __CPROVER_assume(value[0] != 0u);
    const neforce::inner::ct_mont_context context = cbmc_harness::make_count1_context();
    neforce::inner::ct_mod_inverse_prime(result, value, context);
    __CPROVER_assert(result[0] == cbmc_harness::pow_mod(value[0], 95u),
                     "ct_mod_inverse_prime toy97: result=value^(m-2) mod 97");
}

extern "C" void check_ct_mont_init_toy(void) {
    neforce::inner::ct_mont_context context;
    uint32_t modulus[1] = {cbmc_harness::MODULUS};
    for (unsigned i = 0; i < 17; ++i) {
        context.modulus[i] = 0;
        context.minus_two[i] = 0;
        context.r2[i] = 0;
        context.one_mont[i] = 0;
    }
    context.count = 0;
    context.bits = 0;
    neforce::inner::ct_mont_init(context, modulus, 1u, 7u);
    __CPROVER_assert(context.count == 1u, "ct_mont_init toy97: count");
    __CPROVER_assert(context.bits == 7u, "ct_mont_init toy97: bits");
    __CPROVER_assert(context.modulus[0] == cbmc_harness::MODULUS,
                     "ct_mont_init toy97: modulus");
    __CPROVER_assert(context.n0 == cbmc_harness::N0, "ct_mont_init toy97: n0");
    __CPROVER_assert(context.minus_two[0] == cbmc_harness::MINUS_TWO,
                     "ct_mont_init toy97: minus_two");
    __CPROVER_assert(context.r2[0] == 61u, "ct_mont_init toy97: r2=2^64 mod 97");
    __CPROVER_assert(context.one_mont[0] == cbmc_harness::R_COUNT1,
                     "ct_mont_init toy97: one_mont=2^32 mod 97");
}
