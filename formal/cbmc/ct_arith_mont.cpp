/*
 * Bounded CBMC harness for ct_mont_mul in src/core/crypto/ct_arith.hpp.
 *
 * Scope is deliberately limited to count=1 with the small prime modulus
 * 1000003 and a legal fixture context. The expected value is the
 * mathematical Montgomery product a*b*R^-1 mod m (R = 2^32), computed with
 * fixed-width arithmetic. This target is opt-in: it must be run with
 * --no-array-field-sensitivity (see the CBMC array-field-sensitivity caveat in
 * formal/cbmc/README.md) and did not finish within the local solver budget.
 */

#include "core/crypto/ct_arith.hpp"

#ifndef NEFORCE_CBMC_TYPES_STUB_ACTIVE
#    error "CBMC harness must compile against formal/cbmc/stub/NeForce/core/typeinfo/types.hpp"
#endif

extern "C" uint32_t nondet_u32(void);

namespace cbmc_harness {

    static_assert(sizeof(uint32_t) == 4, "reference model requires 32-bit uint32_t");
    static_assert(sizeof(uint64_t) == 8, "reference model requires 64-bit uint64_t");

    static constexpr uint32_t MODULUS = 1000003u;
    static constexpr uint32_t R_INVERSE = 529274u; /* 2^-32 mod 1000003 */

    static neforce::inner::ct_mont_context make_context(void) {
        neforce::inner::ct_mont_context context;
        context.count = 1u;
        context.bits = 32u;
        context.n0 = 0x877E6595u; /* -1000003^-1 mod 2^32 */
        context.modulus[0] = 1000003u;
        context.minus_two[0] = 1000001u;
        context.r2[0] = 350687u;       /* 2^64 mod 1000003 */
        context.one_mont[0] = 954414u; /* 2^32 mod 1000003 */
        return context;
    }

} // namespace cbmc_harness

/*
 * ct_mont_mul: count=1, modulus=1000003, lhs/rhs < modulus. The result must be
 * and remain below the modulus. The context is the same legal fixture as in
 * ct_arith_extended.cpp.
 */
extern "C" void check_ct_mont_mul_count1(void) {
    uint32_t lhs[1];
    uint32_t rhs[1];
    uint32_t result[1] = {0};
    lhs[0] = nondet_u32();
    rhs[0] = nondet_u32();
    __CPROVER_assume(lhs[0] < cbmc_harness::MODULUS);
    __CPROVER_assume(rhs[0] < cbmc_harness::MODULUS);
    const neforce::inner::ct_mont_context context = cbmc_harness::make_context();
    neforce::inner::ct_mont_mul(result, lhs, rhs, context);

    const uint64_t product = static_cast<uint64_t>(lhs[0]) * static_cast<uint64_t>(rhs[0]);
    const uint64_t expected = (product * cbmc_harness::R_INVERSE) % cbmc_harness::MODULUS;
    __CPROVER_assert(result[0] == static_cast<uint32_t>(expected),
                     "ct_mont_mul: count=1, modulus=1000003, result=a*b*2^-32 mod m");
}

/*
 * ct_mont_init: count=1, modulus=1000003, bits=20. This verifies the context
 * initialization for the same fixture modulus used by the Montgomery-multiply
 * harness. It is a fixture proof, not a production-curve modulus claim.
 */
extern "C" void check_ct_mont_init_count1(void) {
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
    neforce::inner::ct_mont_init(context, modulus, 1u, 20u);
    __CPROVER_assert(context.count == 1u, "ct_mont_init: count");
    __CPROVER_assert(context.bits == 20u, "ct_mont_init: bits");
    __CPROVER_assert(context.modulus[0] == cbmc_harness::MODULUS, "ct_mont_init: modulus");
    __CPROVER_assert(context.n0 == 0x877E6595u, "ct_mont_init: n0");
    __CPROVER_assert(context.minus_two[0] == 1000001u, "ct_mont_init: minus_two");
    __CPROVER_assert(context.r2[0] == 350687u, "ct_mont_init: r2");
    __CPROVER_assert(context.one_mont[0] == 954414u, "ct_mont_init: one_mont");
}
