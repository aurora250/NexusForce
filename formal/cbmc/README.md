# CBMC bounded functional checks for `ct_arith` primitives

This directory contains a bounded CBMC verification chain for a finite set of
primitives implemented in `src/core/crypto/ct_arith.hpp`. The harnesses include
the real production header (not a copy) and replace only its `types.hpp` type
aliases and namespace macros with a small CBMC stub.

**Scope:** implementation-level bounded model checking for the selected
functions and preconditions below. It is **not** a completed L2 refinement, not
an L3 or machine-code constant-time proof, and not a production release claim.
It is finite-scope implementation evidence for the M1R gate, not a substitute
for the C++-to-Lean refinement that L2 requires.
The default verified target set is wired into `.github/workflows/cbmc.yml`;
the unresolved opt-in targets remain excluded from that blocking job. The
harness files do not modify production C++, Lean, the theorem registry, or the
existing proof/CT workflows.

## Status snapshot (2027-01-01, local run)

Tooling: CBMC 6.6.0 (`cbmc-6.6.0`, 64-bit x86_64 Linux), goto-cc 6.6.0 and
Z3 4.13.3 for the Z3-assisted targets. The default verified set was also rerun
with CBMC 5.95.1 (the `cbmc` package available from Ubuntu 24.04, which is what
the workflow's `apt-get install cbmc` uses) and produced the same 15 passed /
2 skipped result for the then-current target set (the toy-modulus targets were
run with CBMC 6.6.0). Tool locations and library setup for this workspace are
described under [Tool installation and invocation](#tool-installation-and-invocation)
below.

Run from the repository root:

```bash
./formal/cbmc/run.sh
```

### Verified targets

For the base targets and for `ct_cond_sub_high`, `ct_from_bytes` and
`ct_to_bytes`, `count` (and `bytes` where applicable) is symbolic within the
stated range, so every value in that range is checked; these are not fixed
vector samples. The modular helpers use two fixed fixture contexts with
`count=1` and `count=2`, while their input limbs remain nondeterministic within
the stated preconditions. The CBMC results are from the final default run
(`--unwinding-assertions` enabled; the six extended, six toy-modulus and one
fixture-modulus targets additionally use `--no-array-field-sensitivity`, see
the caveat below).

| `ct_arith` function | CBMC entry point | Precondition / reference | Unwind | Local result |
|---|---|---|---|---|
| `ct_add` | `check_ct_add` | count in [1, 3]; `unsigned __int128` sum; every result limb and the carry | 5 | `VERIFICATION SUCCESSFUL`, 0 of 58 properties failed |
| `ct_sub` | `check_ct_sub` | count in [1, 4]; `unsigned __int128` difference and borrow; result is the low `count` limbs | 6 | `VERIFICATION SUCCESSFUL`, 0 of 63 properties failed |
| `ct_compare` | `check_ct_compare` | count in [1, 4]; `unsigned __int128` unsigned ordering; result is -1, 0 or 1 | 6 | `VERIFICATION SUCCESSFUL`, 0 of 45 properties failed |
| `ct_select` | `check_ct_select` | count in [1, 17]; arbitrary 32-bit mask (not restricted to all-zero/all-one); each limb equals `(lhs & ~mask) \| (rhs & mask)` | 19 | `VERIFICATION SUCCESSFUL`, 0 of 30 properties failed |
| `ct_nonzero` | `check_ct_nonzero` | count in [1, 17]; result is 1 iff some addressed limb is nonzero | 19 | `VERIFICATION SUCCESSFUL`, 0 of 16 properties failed |
| `ct_bit_mask` | `check_ct_bit_mask` | count in [1, 17], bit < 32*count (the model's stated precondition); result is `0` or `0xFFFFFFFF` | 19 | `VERIFICATION SUCCESSFUL`, 0 of 17 properties failed |
| `ct_mul` | `check_ct_mul_count1` | count == 1; exact product of the one 32-bit limb per operand, compared with the two result limbs | 5 | `VERIFICATION SUCCESSFUL`, 0 of 38 properties failed |
| `ct_mul` (wide reference) | `check_ct_mul_count1_wide` | count == 1; direct `unsigned __int128` product reference; Z3 backend | 5 | `VERIFICATION SUCCESSFUL`, 0 of 50 properties failed |
| `ct_inverse_mod_2_32` | `check_ct_inverse_mod_2_32` | odd `uint32_t`; `value * inverse == 1 (mod 2^32)`; Z3 backend | 7 | `VERIFICATION SUCCESSFUL`, 0 of 2 properties failed |
| `ct_cond_sub_high` | `check_ct_cond_sub_high` | count in [1, 3]; `value` has count+1 limbs, `modulus` has count limbs; `unsigned __int128` conditional-subtract selection reference | 6 | `VERIFICATION SUCCESSFUL`, 0 of 98 properties failed |
| `ct_from_bytes` | `check_ct_from_bytes` | count in [1, 3], bytes in [0, 4*count]; big-endian bytes into little-endian limbs, zero padding, limbs at or above `count` untouched | 14 | `VERIFICATION SUCCESSFUL`, 0 of 38 properties failed |
| `ct_to_bytes` | `check_ct_to_bytes` | count in [1, 3], bytes in [0, 4*count]; big-endian output with zero padding, output bytes at or above `bytes` untouched | 14 | `VERIFICATION SUCCESSFUL`, 0 of 53 properties failed |
| `ct_reduce_once` | `check_ct_reduce_once` | fixed count=1 (modulus 1000003) and count=2 (modulus 2^32+15) contexts; value < 2*modulus; result is value mod modulus | 5 | `VERIFICATION SUCCESSFUL`, 0 of 158 properties failed |
| `ct_mod_add` | `check_ct_mod_add` | same two fixed contexts; lhs, rhs < modulus; result is (lhs + rhs) mod modulus | 5 | `VERIFICATION SUCCESSFUL`, 0 of 195 properties failed |
| `ct_mod_sub` | `check_ct_mod_sub` | same two fixed contexts; lhs, rhs < modulus; result is (lhs - rhs) mod modulus | 5 | `VERIFICATION SUCCESSFUL`, 0 of 178 properties failed |

The "properties" counts include CBMC's pointer, bounds and unwinding checks for
the reachable functions in addition to the harness assertions.

**Important deviation for `ct_mul`:** the `ct_mul_count1` entry uses an exact
64-bit reference product; the direct `unsigned __int128` count=1 reference is
verified separately as `ct_mul_count1_wide` using the Z3 backend. The count=2
case remains unresolved, so the requested `ct_mul` count in [1, 2] is **not
fully verified** (count=1 is verified under both references).

#### Toy-modulus Montgomery targets

These six targets use a deliberately tiny prime fixture (`m=97`) to exercise
the production Montgomery and exponentiation loops on a small concrete field.
They are not evidence for any production curve modulus and do not change the
L2/L3 boundary. All use `count=1` except the count=2 Montgomery-multiply check;
the count=2 case is a toy fixture, not the unresolved general count=2
`ct_mul`.

| `ct_arith` function | CBMC entry point | Scope | Unwind | Local result |
|---|---|---|---|---|
| `ct_mont_mul` | `check_ct_mont_mul_toy_count1` | count=1, m=97, lhs/rhs<97 | 50 | `VERIFICATION SUCCESSFUL`, 0 of 106 properties failed |
| `ct_mont_mul` | `check_ct_mont_mul_toy_count2` | count=2, m=97, low-limb inputs<97 | 50 | `VERIFICATION SUCCESSFUL`, 0 of 107 properties failed |
| `ct_mont_pow` | `check_ct_mont_pow_toy` | count=1, bits=7, m=97 | 50 | `VERIFICATION SUCCESSFUL`, 0 of 144 properties failed |
| `ct_mod_exp_normal` | `check_ct_mod_exp_normal_toy` | count=1, bits=7, m=97 | 50 | `VERIFICATION SUCCESSFUL`, 0 of 151 properties failed |
| `ct_mod_inverse_prime` | `check_ct_mod_inverse_prime_toy` | count=1, bits=7, m=97, value!=0 | 50 | `VERIFICATION SUCCESSFUL`, 0 of 150 properties failed |
| `ct_mont_init` | `check_ct_mont_init_toy` | count=1, bits=7, m=97; context fields n0/minus_two/r2/one_mont | 70 | `VERIFICATION SUCCESSFUL`, 0 of 142 properties failed |
| `ct_mont_init` (fixture) | `check_ct_mont_init_count1` | count=1, bits=20, m=1000003; context fields n0/minus_two/r2/one_mont | 70 | `VERIFICATION SUCCESSFUL`, 0 of 142 properties failed |

The six extended targets (`ct_cond_sub_high`, `ct_from_bytes`, `ct_to_bytes`,
`ct_reduce_once`, `ct_mod_add`, `ct_mod_sub`) are run with
`--no-array-field-sensitivity`. This is a CBMC modeling workaround, not a
weakening of the assertions; the motivation is documented under
[CBMC array-field-sensitivity caveat](#cbmc-array-field-sensitivity-caveat).

#### Fixture contexts for the modular helpers

The helpers read only `context.count` and `context.modulus` (the Montgomery
target also reads `context.n0`). The remaining fields are nevertheless filled
with the values that `ct_mont_init` produces for the chosen
modulus/count/bits, so the fixtures are legal `ct_mont_context` values. The
fixture values were checked against a concrete `ct_mont_init` build; they are
not themselves a CBMC target, and `ct_mont_init` is outside M1 scope. Limb
arrays are little-endian; limbs not shown are zero.

| Fixture | count | bits | modulus | n0 | minus_two | r2 | one_mont |
|---|---|---|---|---|---|---|---|
| small prime | 1 | 32 | `[1000003]` | `0x877E6595` | `[1000001]` | `[350687]` | `[954414]` |
| two-limb prime `2^32 + 15` | 2 | 64 | `[15, 1]` | `0x11111111` | `[13, 1]` | `[50625]` | `[225]` |

`ct_reduce_once` uses the stronger, meaningful precondition `value < 2*modulus`
(the domain where one conditional subtraction is the full reduction, matching
the Lean `ct_reduce_once_value` domain); `value < modulus` alone would never
exercise the subtraction branch. `ct_mod_add` and `ct_mod_sub` use
`lhs < modulus` and `rhs < modulus`.

#### CBMC array-field-sensitivity caveat

In this tool chain (observed with CBMC 6.6.0 and 5.95.1) a local array whose
dimension is an expression over a `constexpr` variable, for example
`uint32_t a[ct_max_limbs + 1]`, is emitted with a symbolic array dimension.
With CBMC's default array field sensitivity, writes through a pointer to such
an array are not observed by subsequent direct element reads of the same
array. A minimal probe (`uint32_t a[S + 1]`, pointer write followed by direct
read) failed with the default option and passed with
`--no-array-field-sensitivity`. This is a CBMC modeling limitation, not a
production-code defect.

The production `ct_mont_mul` writes `temporary` through `ct_zero`/`ct_mul` and
then reads `temporary[i]` directly in its reduction loop. With the default
option, CBMC reports a spurious `VERIFICATION FAILED` even for the fixed input
`(lhs, rhs) = (1, 2)` (expected Montgomery result 58545); a concrete build and
Valgrind return 58545, and the same fixed-input check passes with
`--no-array-field-sensitivity`. The opt-in `ct_mont_mul` target therefore uses
the option. The six extended, six toy-modulus and one fixture-modulus default
targets also use it so that their results do not depend on this modeling
detail. The base targets in the table above do not involve such arrays and
keep the default options.

### Unresolved opt-in targets (not verified)

No assertion for these targets was removed or weakened. They are retained as
opt-in targets and are listed as skipped by the default `run.sh` run.

| Target | What was attempted | Observed result |
|---|---|---|
| `ct_mul`, count=2, direct `unsigned __int128` reference (`check_ct_mul_count2`) | `--unwind 6`; MiniSAT 61 s timeout and Z3 900 s timeout | rc=124 in both attempts; no property result |
| Earlier pre-split harness: `ct_mul` count in [1, 2] with direct `unsigned __int128` reference | `--unwind 6`, 900 s timeout | rc=124, stopped in "Running propositional reduction"; max RSS 1,708,808 KB; no property result |
| `ct_mont_mul`, count=1, modulus=1000003, full nondet `lhs`/`rhs < modulus` (`check_ct_mont_mul_count1`) | `--no-array-field-sensitivity`, unwind 5; MiniSAT 60 s default and a 120 s run; Z3 180 s run, reference `lhs*rhs*2^-32 mod modulus` | rc=124 in all three runs; no property result. With the default array field sensitivity CBMC reports a modeling-artifact `VERIFICATION FAILED` (see the caveat above), which is not a production failure claim. This target is **not verified**. |

The `ct_mul` count=2 target has not completed under either MiniSAT or Z3. The
`ct_mont_mul` count=1 target has not completed under the sound array-field
model. Timeout results are reported as failures to complete, not as successes.
No Bitwuzla/Boolector attempt is recorded.

## What is and is not covered

In scope (verified entries above):

- the stated count ranges and preconditions for `ct_add`, `ct_sub`,
  `ct_compare`, `ct_select`, `ct_nonzero`, `ct_bit_mask`, and the count=1 case
  of `ct_mul` (both 64-bit and direct 128-bit references), plus
  `ct_inverse_mod_2_32` for odd 32-bit inputs;
- `ct_cond_sub_high` for count in [1, 3], with arbitrary count+1-limb `value`
  and count-limb `modulus`;
- `ct_from_bytes` and `ct_to_bytes` for count in [1, 3] and bytes in
  [0, 4*count], including zero padding and the untouched tail of the output
  array;
- `ct_reduce_once`, `ct_mod_add` and `ct_mod_sub` for the two fixed fixture
  contexts above and the stated value/operand preconditions, with arbitrary
  nondeterministic limbs inside those domains;
- arbitrary nondeterministic limb values in those domains, and an arbitrary
  32-bit mask for `ct_select`;
- C++ abstract-machine value semantics of the production header, plus CBMC's
  generated pointer/bounds/unwinding properties for the reachable code.

Out of scope:

- count=0, and all counts above the stated ranges (in particular `ct_mul`
  count=2, `ct_add` counts above 3, and byte conversion with count > 3);
- byte conversion with `bytes > 4*count` (the production high-byte truncation
  and extra padding), and any call whose `data`/`value` arrays are shorter than
  the requested access;
- modular helpers with any modulus/count other than the two fixture contexts,
  `ct_reduce_once` values at or above `2*modulus`, and `ct_mod_add`/`ct_mod_sub`
  operands at or above `modulus`;
- `ct_cond_sub_high` calls whose `value` is not exactly count+1 limbs or whose
  `modulus` is not exactly count limbs;
- `ct_mont_mul` beyond the unresolved count=1 attempt described above, and the
  remaining `ct_arith` functions (`ct_zero`/`ct_copy` as standalone targets,
  the other Montgomery helpers, `ct_mont_init`, `ct_mont_pow`,
  `ct_mod_exp_normal`, `ct_mod_inverse_prime`, point helpers, etc.);
- aliasing between input and output arrays, null or otherwise invalid pointers,
  and caller-side lifetime rules: the harness uses distinct, valid arrays of
  sufficient length;
- `ct_bit_mask` calls with `bit >= 32*count`, which violate the model
  precondition and are C++ out-of-bounds accesses in the production code;
- any connection to the Lean models or a refinement theorem (L2), and any
  machine-code constant-time claim (L3). Cache/microarchitectural and physical
  side channels, fault injection, compiler optimization effects, and timing
  are not modeled. `ct_opaque_mask` is only checked for its value semantics
  here.
- other compilers, optimization levels, ABIs or platforms.

## Stub assumptions

`formal/cbmc/stub/NeForce/core/typeinfo/types.hpp` is a CBMC-only shadow of
`include/NeForce/core/typeinfo/types.hpp`. The compile command uses
`-I formal/cbmc/stub -I src`; the stub directory is first, and `include/` is
not on the CBMC include path. The harness also fails to compile if the stub
marker macro is absent, so a run cannot silently fall back to the production
types header.

The stub supplies only:

- fixed-width/byte type facilities for `ct_arith.hpp`: `<stdint.h>` and
  `<stddef.h>` provide `size_t` and the fixed-width integer names, and
  `typedef unsigned char byte_t;`;
- `NEFORCE_BEGIN_NAMESPACE__`/`NEFORCE_BEGIN_INNER__` and the closing macros,
  mapping to `neforce` and `inner`;
- a marker macro used by the harnesses to verify that the stub was selected.

It contains no function bodies from the library. `src/core/crypto/ct_arith.hpp`
itself is included unmodified from `src`. The production `types.hpp` and
`c++config.hpp` are not parsed by the CBMC run; their type aliases and
namespace-macro behavior are assumed to match this stub on the CBMC x86_64
target. The base and extended harnesses static-assert that `uint32_t` is 32
bits, `uint64_t` is 64 bits, and `unsigned __int128` is 128 bits. The namespace
macros are pinned to `neforce`/`inner`; that is the current production
configuration but is an assumption of this stub.

A missing `nondet_u32` function body is used deliberately as an unconstrained
CBMC value. A control check with an undefined `nondet_u32` and the assertion
`value == 0` returned `VERIFICATION FAILED` (exit 10), confirming that these
harnesses are not passing merely because the nondeterministic inputs are fixed
to zero.

## Tool installation and invocation

The results above were produced with CBMC 6.6.0. `goto-cc` 6.6.0 and the
MiniSAT shared library must be on the loader path for the local unpack; the
Z3-assisted targets also need a `z3` executable on `PATH`:

```bash
# Workspace-local tools used for the recorded results (ignored by git)
.tmp/cbmc-root/usr/bin/cbmc --version
.tmp/cbmc-root/usr/bin/goto-cc --version
.tmp/z3-root/usr/bin/z3 --version
export LD_LIBRARY_PATH="$PWD/.tmp/minisat-root/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
```

For a regular installation, provide a CBMC 5.95.1/6.6.0 (or compatible) `cbmc`
and `goto-cc` from a distribution package or the upstream release, ensuring
that their shared-library dependencies (including MiniSAT here) are resolvable.
The script selects tools in this order:

1. `CBMC` / `GOTO_CC` environment variables;
2. `cbmc` / `goto-cc` on `PATH`;
3. the repository-local `.tmp/cbmc-root/usr/bin/` paths documented above.

It prepends `MINISAT_LIB_DIR` if set, otherwise the repository-local
`.tmp/minisat-root/usr/lib` if present, to `LD_LIBRARY_PATH`. Z3 is selected
from the `Z3` environment variable, `PATH`, or the repository-local
`.tmp/z3-root/usr/bin/z3`; if unavailable, the Z3-assisted targets are skipped
and the script still reports the remaining verified set.

```bash
# Default: run the verified target set; exit 0 only for that set.
./formal/cbmc/run.sh

# Also attempt the unresolved opt-in targets. With their timeouts this exits
# non-zero; the timeout is reported as TIMEOUT, never as PASS.
./formal/cbmc/run.sh --all

# Longer budget, or an explicit tool selection:
CBMC_TIMEOUT=120 ./formal/cbmc/run.sh --all
CBMC=/path/to/cbmc GOTO_CC=/path/to/goto-cc ./formal/cbmc/run.sh
```

`CBMC_TIMEOUT` is the per-target timeout in seconds (default 60).
`CBMC_OUT_DIR` changes the output directory (default `.tmp/cbmc-out`). Builds,
full CBMC logs and the compile logs are written under that directory. The
default run prints the skipped unresolved targets and exits 0; with Z3 present,
the skipped targets are `ct_mul_count2` and `ct_mont_mul_count1`. That exit
status must not be read as verification of skipped targets.

Direct commands (for example, the `ct_cond_sub_high` entry):

```bash
export LD_LIBRARY_PATH="$PWD/.tmp/minisat-root/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

.tmp/cbmc-root/usr/bin/goto-cc -std=c++14 \
  -I formal/cbmc/stub -I src \
  formal/cbmc/ct_arith_extended.cpp -o .tmp/cbmc-out/ct_arith_extended.gb

.tmp/cbmc-root/usr/bin/cbmc .tmp/cbmc-out/ct_arith_extended.gb \
  --function check_ct_cond_sub_high --unwind 6 \
  --unwinding-assertions --drop-unused-functions \
  --no-array-field-sensitivity
```

For the strict 128-bit `ct_mul` targets, use `ct_arith_mul_wide.cpp` and
`--function check_ct_mul_count1_wide` (unwind 5, `--z3`) or
`check_ct_mul_count2` (unwind 6, still unresolved). The inverse target uses
`ct_arith_inverse.cpp` and `check_ct_inverse_mod_2_32` (unwind 7, `--z3`). The
Montgomery target uses `ct_arith_mont.cpp` and `check_ct_mont_mul_count1`
(unwind 5) with `--no-array-field-sensitivity`; it currently remains opt-in
(see the unresolved table).

The complete local results for the verified set can be reproduced with the
default `run.sh` invocation; the resulting summary was:

```text
Summary: 22 passed, 0 failed, 0 timed out, 0 errors, 2 skipped.
```

Without Z3 selected, the default run has four skipped targets
(`ct_mul_count1_wide`, `ct_mul_count2`, `ct_inverse_mod_2_32`,
`ct_mont_mul_count1`); with Z3, the remaining opt-in targets are
`ct_mul_count2` and `ct_mont_mul_count1`. Exercising the opt-in path with a
deliberately short budget prints `TIMEOUT` for unresolved targets and exits
with status 1; such timeouts are not passes.

## CI status

The default verified set (including the two Z3-assisted targets) runs in
`.github/workflows/cbmc.yml` on `ct_arith.hpp`/`formal/cbmc/**` changes; the
workflow installs both `cbmc` and `z3`. The default set was locally reproduced
with CBMC 6.6.0 and with CBMC 5.95.1 from Ubuntu 24.04. The unresolved targets
`ct_mul_count2` and `ct_mont_mul_count1` are deliberately excluded from that
blocking job. The workflow has not yet run remotely at this snapshot.
