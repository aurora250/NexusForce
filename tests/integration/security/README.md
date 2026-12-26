# Constant-time / side-channel evaluation tools

These tools are standalone and are not linked into the NexusForce library:

- `ctgrind_crypto.cpp` + `run_ctgrind.sh`: Valgrind Memcheck taint harness for
  X25519, P-256 ECDH/ECDSA, `bigint::mod_exp` with a secret exponent, and
  RSA-2048 PKCS#1/PSS signing.
- `ED_CURVE_CONSTANT_TIME_ctgrind.cpp` (in `docs/audit/`): X25519, Ed25519 and
  Ed448 harness used for the curve/EdDSA review.

The harnesses rely on Valgrind client requests and Linux; they are evaluation
tools, not production dependencies. Reports are in `docs/audit/`:

- `CRYPTO_CONSTANT_TIME.md`
- `ED_CURVE_CONSTANT_TIME.md`

Run the main harness with:

```bash
tests/integration/security/run_ctgrind.sh
# use --strict to return 99 when Memcheck reports an uninitialized-value finding
```

Set `NEXUSFORCE_LIB_DIR` to select the NexusForce build output directory.
