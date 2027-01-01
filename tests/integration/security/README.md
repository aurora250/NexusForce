# Constant-time / side-channel evaluation tools

These tools are standalone and are not linked into the NexusForce library:

`ctgrind_crypto.cpp` + `run_ctgrind.sh`: Valgrind Memcheck taint harness for X25519, P-256 ECDH/ECDSA,
`bigint::mod_exp` with a secret exponent, the public `bigint` modular arithmetic API with secret operands (`bigint_modular`), 
and RSA-2048 PKCS#1/PSS signing, plus direct `ct_arith` primitive coverage 
(`ct_arith_base`, `ct_arith_mod`, `ct_arith_mont`, `ct_arith_bytes`).

The harnesses rely on Valgrind client requests and Linux; they are evaluation tools, not production dependencies.

Run the main harness with:

```bash
tests/integration/security/run_ctgrind.sh
# use --strict to return 99 when Memcheck reports an uninitialized-value finding
tests/integration/security/run_ctgrind.sh --ct-arith
# include the M1 bigint and ct_arith modes
tests/integration/security/run_ctgrind.sh --m1
# run the full g++/clang O1/O3 M1 matrix using existing Release libraries
tests/integration/security/run_ctgrind_matrix.sh
```

Set `NEXUSFORCE_LIB_DIR` to select the NexusForce build output directory.
Set `CXX` to select the harness compiler and `CTGRIND_OPT` to select its optimization flag (default `-O1`);
production-like validation should use the same compiler and optimization level as the library being evaluated.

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
