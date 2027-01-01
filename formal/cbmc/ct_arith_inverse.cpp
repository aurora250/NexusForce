/*
 * Bounded CBMC harness for ct_inverse_mod_2_32 in
 * src/core/crypto/ct_arith.hpp.
 *
 * The inverse exists exactly for odd values. The property checks the defining
 * congruence value * inverse == 1 (mod 2^32), not a particular canonical
 * representation beyond that congruence.
 */

#include "core/crypto/ct_arith.hpp"

#ifndef NEFORCE_CBMC_TYPES_STUB_ACTIVE
#    error "CBMC harness must compile against formal/cbmc/stub/NeForce/core/typeinfo/types.hpp"
#endif

extern "C" uint32_t nondet_u32(void);

extern "C" void check_ct_inverse_mod_2_32(void) {
    const uint32_t value = nondet_u32();
    __CPROVER_assume((value & 1u) == 1u);
    const uint32_t inverse = neforce::inner::ct_inverse_mod_2_32(value);
    __CPROVER_assert(static_cast<uint32_t>(value * inverse) == 1u,
                     "ct_inverse_mod_2_32: odd value times inverse == 1 (mod 2^32)");
}
