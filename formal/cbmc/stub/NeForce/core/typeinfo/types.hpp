#ifndef NEFORCE_CORE_TYPEINFO_TYPES_HPP__
#define NEFORCE_CORE_TYPEINFO_TYPES_HPP__

/*
 * CBMC-only stand-in for NexusForce's <NeForce/core/typeinfo/types.hpp>.
 *
 * It supplies only the fixed-width aliases and namespace macros consumed by
 * src/core/crypto/ct_arith.hpp. No library functionality is substituted and
 * the production header is not modified. The CBMC compile command puts this
 * stub directory first in the include path, so the real types.hpp is not
 * pulled in.
 */

#include <stddef.h>
#include <stdint.h>

typedef unsigned char byte_t;

#define NEFORCE_BEGIN_NAMESPACE__ namespace neforce {
#define NEFORCE_BEGIN_INNER__ namespace inner {
#define NEFORCE_END_NAMESPACE__ }
#define NEFORCE_END_INNER__ }

/* Harness-side marker: verifies that this stub, not the production header, won. */
#define NEFORCE_CBMC_TYPES_STUB_ACTIVE 1

#endif
