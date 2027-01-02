# C2SP x509-limbo vectors

- Upstream: <https://github.com/C2SP/x509-limbo>
- Pinned commit: `2f39cd2649935536ee189d3bdac9fa3e46288543`
- Imported: 2027-01-02
- License: Apache License 2.0 (`LICENSE`)
- `limbo.json` is copied unchanged (SHA-256 recorded in `SHA256SUMS`).

The runner evaluates the applicable SERVER-validation cases and uses the
case's `validation_time`; cases without a time use the fixed
`2027-01-01T00:00:00Z`. Missing `max_chain_depth` maps to 256 and revocation is
run in strict mode. SERVER validation maps to `x509_purpose::server_auth` even
when the case's `extended_key_usage` list is empty, matching the reference
harness's `build_server_verifier()`; this matters for chains whose intermediate
EKU is not serverAuth. Non-empty constraints are mapped explicitly rather than
silently ignored.

`excluded_cases.tsv` is the authoritative exclusion list (ID and reason);
223 of 9,810 cases are excluded and 9,587 are evaluated. The current
exclusions are:

- client-peer-name validation (10; the public store API has no RFC 822 client
  identity check);
- unsupported keys/signature algorithms: DSA, ML-DSA, explicit-parameter EC and
  unsupported signature algorithms (10);
- ECDSA-with-SHA1 (12; legacy SHA-1 signature algorithm, outside the current
  supported profile);
- certificate-policy constraints (1; the library has no policy processing);
- browser/WebPKI-profile-only rules (10);
- caller-supplied key-usage constraints (2; the store API does not accept a
  caller key-usage constraint list);
- cases whose certificate validity lies outside the representable
  `system_clock` nanosecond range (178; the RFC 5280/pathlen corpus uses the
  notAfter sentinel year 2969, while the public `x509_cert` time fields are
  nanosecond time_points). This is a current API limitation, not a waiver:
  supporting the full range requires a clock/validity-representation change.
  The former 68 chain-order exclusions were revalidated after `x509_store`
  started searching every certificate in the caller-provided chain: 45 now
  evaluate and pass and are included; the remaining 23 have out-of-range
  certificates and are retained under this clock-range reason
  (`chain_revalidation.tsv` records the per-case disposition). For
  expected-SUCCESS path-building cases whose provided intermediate pool is not
  yet in a valid order, the harness searches for an ordered chain from the
  pool and trust anchors and passes that chain to `verify_at`; the library
  remains an ordered-chain verification API, not a path builder.

  The 178 clock-range rows were re-audited: each has at least one certificate
  validity date outside the representable nanosecond range. In particular,
  `rfc5280::serial::zero` is also an EE serial=0 case, but its peer and trusted
  certificates carry the 2969 notAfter sentinel, so it remains under the
  clock-range reason and is not counted as serial coverage. The RFC 5280 serial
  rule is covered locally by `X509StoreTest.ZeroSerialIsAllowedOnlyForTrustAnchors`
  (zero serial accepted for a trust anchor; non-trust-anchor EE and intermediate
  rejected) and the parse tests in `test_x509.cpp`.

A certificate or CRL parse failure is treated as a validation rejection. For a
case whose expected result is FAILURE this satisfies the outcome; for an
expected SUCCESS it is recorded as a failure. The exclusion list is not a
waiver: changing the API or adding the missing capability requires updating
this file with the new reason and count.
