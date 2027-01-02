# Constant-time / side-channel evaluation tools

These tools are standalone and are not linked into the NexusForce library:

`ctgrind_crypto.cpp` + `run_ctgrind.sh`: Valgrind Memcheck taint harness for X25519, P-256 ECDH/ECDSA,
`bigint::mod_exp` with a secret exponent, the public `bigint` modular arithmetic API with secret operands (`bigint_modular`), 
RSA-2048 PKCS#1/PSS signing, RSA keygen secret-modulus paths (`rsa_keygen`), and direct `ct_arith` primitive coverage
(`ct_arith_base`, `ct_arith_mod`, `ct_arith_mont`, `ct_arith_bytes`).

The harnesses rely on Valgrind client requests and Linux; they are evaluation tools, not production dependencies.

Run the main harness with:

```bash
# full suite (high-level modes plus M1) in report mode
bash tests/integration/security/run_ctgrind.sh --full
# strict mode without a baseline: return 99 on any Memcheck finding
bash tests/integration/security/run_ctgrind.sh --full --strict
# high-level modes only
bash tests/integration/security/run_ctgrind.sh --high
# ct_arith primitives only
bash tests/integration/security/run_ctgrind.sh --ct-arith
# M1 bigint/ct_arith modes (must remain at 0 findings)
bash tests/integration/security/run_ctgrind.sh --m1 --strict
# full suite plus the RSA keygen secret-modulus mode, using the versioned baseline
bash tests/integration/security/run_ctgrind.sh --full --keygen --strict \
  --baseline tests/integration/security/ct_baseline.json
# run the g++/clang O1/O3 M1 matrix using existing Release libraries
bash tests/integration/security/run_ctgrind_matrix.sh
```

The harness is compiled with C++20, `-O2` and `-mavx2` by default, matching the production compiler/architecture
closely. Override `CTGRIND_STD`, `CTGRIND_OPT`, or `CTGRIND_ARCH_FLAGS` for explicit matrix runs. Thin LTO and the
intra-library code generation are not reproduced by the harness flags and remain a documented CT-03/CT-10 limit.

Every invocation first runs two intentional positive controls (`positive_control_branch` and
`positive_control_address`). The script requires Valgrind to report them; if taint detection stops working, it exits
125 instead of returning a false green. The harness also refuses to run outside Valgrind.

Set `NEXUSFORCE_LIB_DIR` to select the NexusForce build output directory.
`CXX` selects the harness compiler; `CTGRIND_OPT` defaults to `-O2`.
`ct_baseline.json` is the versioned finding baseline. It contains function-level signatures and explicit
classifications for every known finding, expiry dates, and an owner/approval record. `--baseline` compares the
actual Valgrind contexts with the baseline and fails on any new signature, count mismatch, missing log, expired
baseline, or unparsed finding. New findings must not be hidden by excluding a mode or by editing a mode list; add
and review an explicit entry instead. The baseline records F-04 (ECDSA validity guard) and R-07 (RSA keygen
even-modulus inverse) as open residuals, not as accepted protocol rejections. The baseline environment is pinned
in the JSON; a CI check using a different compiler/build type must pin the same toolchain or regenerate and review
the baseline.

The `ct_arith_*` modes use P-256 and taint secret limbs, Montgomery values, exponents, field elements and bytes
while checking fixed known outputs.
The public Montgomery context is built with `ct_mont_init` as test scaffolding;
`ct_mont_init` and `ct_point_*` are outside the M1 model scope.
These runs are dynamic evidence for the reviewed build and compiler,
not a C++-to-Lean refinement proof or a machine-code L3 proof.

The `bigint_modular` mode keeps the RSA-2048 public modulus defined and taints the secret `prime1_`, `prime2_`, `private_exponent_` operands
and their secret-derived near-modulus operand. Reference values are computed before the taint is applied,
and every result is made defined before its fixed-value check.
It covers `mod_add`, `mod_sub`, `mod_mul` (both operand orders and the conditional reduction path), `compare`, `to_fixed_bytes`
with a public fixed length, and `conditional_assign`/`conditional_assign_mask`.
The M1 mode set is `bigint_mod_exp bigint_modular ct_arith_base ct_arith_mod ct_arith_mont ct_arith_bytes`;
`--m1 --strict` is the gate used by the dedicated `ctgrind.yml` workflow.

`bigint_modular` deliberately does not cover `mod_inverse` (its inverse and precondition paths are variable-time and may throw)
or `to_bytes` using a secret-derived length.
Fixed-length `to_bytes` still evaluates its length check from the secret bit length (residual risk R-05);
probing `to_bytes(256, true)` on a tainted value reproduces one Memcheck conditional jump,
so that path is not part of the passing M1 mode.
Secret-exponent `mod_exp` remains covered by the separate `bigint_mod_exp` mode.

The script reports both Valgrind "Conditional jump or move depends on uninitialised value" (`memcheck-findings`) and
"Use of uninitialised value" (`uninitialised`) diagnostics.
The Valgrind exit status is authoritative; any Memcheck error makes `--strict` fail even when one diagnostic class is zero.
Code generation for the inline `ct_arith` routines depends on the `CXX` and flags used to build the harness,
so rerun with the production compiler and optimization flags.
