# NIST ACVP-Server vectors

- Upstream: <https://github.com/usnistgov/ACVP-Server>
- Pinned commit: `3adf0837732eab0f801b387692b2db2166687208`
- Imported: 2027-01-02
- License: NIST-developed software public-service notice; see `LICENSE`.

`generate.py` selects byte-oriented groups that match the current public
NexusForce APIs from `internalProjection.json` and writes the compact `*.tsv`
tables. It copies expected values from upstream; it does not generate
expected values. `MANIFEST.json` records the upstream commit, the skipped-group
count and the SHA-256 of each upstream `internalProjection.json`. The current
selection contains 8,766 tests in 19 algorithms.

Imported groups:

- AES-ECB-1.0 (AES-128/256 AFT), AES-CBC-1.0 (AES-256 AFT), AES-GCM-1.0;
- SHA2-256/384/512 AFT with byte-aligned message lengths;
- SHAKE-256 AFT/VOT with byte-aligned input and output lengths;
- HMAC-SHA-1/SHA2-256/384/512 AFT;
- KDA-HKDF-Sp800-56Cr2 AFT, non-multi-expansion, SHA2-256/384/512;
- ECDSA-SigVer-FIPS186-5 for P-256/P-384/P-521 with SHA2-256/512;
- ECDSA-SigGen-FIPS186-5 AFT for P-256/P-384/P-521 with SHA2-256/384/512,
  excluding SP800-106 randomized-hashing groups. The harness signs with the
  supplied private key, verifies its own signature, and verifies the official
  expected r/s; exact signature equality is not asserted because the upstream
  test exposes a random k and the library uses RFC 6979;
- RSA-SigVer-FIPS186-5 for the supported SHA2-256 PKCS#1 v1.5 groups whose
  public exponent is within the library's 33-bit public-exponent policy;
- EDDSA-SigVer-1.0 pure Ed25519/Ed448 and EDDSA-SigGen-1.0 pure Ed25519
  with an empty context;
- TLS-v1.2-KDF-RFC7627 (SHA2-256/384) and TLS-v1.3-KDF-RFC8446
  (SHA2-256/384).

Skipped items are recorded by algorithm in `MANIFEST.json`. In particular:
MCT/LDT/VAL and multi-expansion groups; non-byte-aligned bit lengths (the
public hash APIs take bytes); SHA2-224, SHA3, SHAKE-based RSA/ECDSA variants;
AES-192 ECB/CBC and AES-128 CBC (not public APIs); RSA-PSS groups whose
digests are not supported; RSA-SigVer groups with a public exponent wider
than 33 bits (37 of 45 RSA-SigVer groups); ECDSA-SigGen SP800-106
randomized-hashing groups; RSA-SigGen-FIPS186-5 (the sample prompt exposes
only n/e and the expected signature, with no private exponent for the
library signing API); and EdDSA prehash or non-empty-context groups.

The 33-bit RSA public-exponent limit is a current API support boundary, not a
claim that larger ACVP exponents are invalid. RSA-SigGen is not imported
because the sample prompt does not expose the private exponent needed by the
library signing API; that is an upstream harness-export limitation.

The local offline capability manifest is `CAPABILITY.json`; it records the
selected test types/parameter sets and explicitly excludes ACVTS server
interaction, capability negotiation, laboratory session evidence and
certification claims. See `../VEC03_COVERAGE.md` for the combined ACVP/CAVP
coverage and provider-certificate boundary.

This is KAT evidence for the implementation, not a CAVP/ACVP validation. The
import is ACVP-Server sample JSON only: there is no full ACVP capability
negotiation/client harness, no CAVP legacy archive (for example SHA-1
ShortMsg/LongMsg or AESAVS MMT/MCT), and no FIPS provider certificate or
algorithm mapping. Those remain separate VEC-03/FIP-10 items. The ACVP sample
vectors do not replace a NIST laboratory session.
