# NIST CAVP legacy vectors

- Source: NIST Cryptographic Algorithm Validation Program (CAVP).
- Retrieved: 2027-01-02.
- License: NIST public-service notice / U.S. Government work; see `LICENSE`.
- Source archives and SHA-256 values: `MANIFEST.json`.
- Upstream archive format: CAVS 11.x response files (`.rsp`), selected unchanged.

Selected files:

- `sha/`: SHA-1, SHA-256, SHA-384 and SHA-512 `ShortMsg`, `LongMsg` and
  `Monte` response files (12 response files, 1,172 test records), plus the
  upstream `Readme.txt`.
- `aes/KAT/`: 12 response files for AES-128/256 ECB and AES-256 CBC
  GFSbox/KeySbox/VarKey/VarTxt Known Answer Tests.
- `aes/MMT/`: `ECBMMT128.rsp`, `ECBMMT256.rsp`, `CBCMMT256.rsp`
  (multi-block message tests).
- `aes/MCT/`: `ECBMCT128.rsp`, `ECBMCT256.rsp`, `CBCMCT256.rsp`
  (Monte Carlo tests, all provided `COUNT` entries).

The SHA response files are byte-oriented CAVP files. `ShortMsg`/`LongMsg`
lengths are checked in bits and the supplied message bytes are truncated to
`Len / 8` bytes (the `Len = 0` entry hashes the empty message). `Monte` uses
the published SHAVS inner loop: 100 counts, each with 1,000 hashes over the
three previous digests; the first count starts from `Seed` and subsequent
counts chain from the previous final digest. The `.rsp` `MD` values are the
expected final values for each count.

The AES KAT/MMT response files are used as supplied. Each `COUNT` record is
checked directly against the raw ECB/CBC API; CBC records also use the
supplied `IV`. Decrypt sections use `CIPHERTEXT` as input and compare the
returned plaintext.

AES MCT is **not** a set of independent raw KATs. The runner follows NIST
AESAVS §6.4.1/§6.4.2: each encrypt/decrypt section starts from its first
`COUNT` state and runs 100 counts, each with 1,000 chained block operations.
It validates the official `KEY`, `IV`, `PLAINTEXT`/`CIPHERTEXT` state
transitions and the final ciphertext/plaintext at every intermediate `COUNT`;
for decryption the PT/CT roles are swapped. The supplied response values are
used as expected values, not as independently re-encrypted one-shot inputs.

The runners are `tests/unit/core/crypto/test_cavp_sha.cpp` and
`tests/unit/core/crypto/test_cavp_aes.cpp`.

Not imported (written scoping decision, not a silent omission):

- SHA-224, SHA-512/224 and SHA-512/256: the public NexusForce hash API has no
  such digest.
- SHA Monte `.txt` intermediate files: only the final `.rsp` results are used;
  the runner implements the documented SHAVS loop.
- AES-192: no raw ECB/CBC API.
- AES-128 CBC: no public CBC API (the API exposes AES-256 CBC).
- CFB1/CFB8/CFB128/OFB: no public API.
- CAVP AES-GCM legacy archive: ACVP AES-GCM covers the current offline
  AES-GCM API; the CAVP GCM failure categories are tracked under VEC-05 P1.
- CAVP HMAC/DSA/RSA/ECC legacy archives: ACVP covers the corresponding
  algorithms where the public API exists; no empty or placeholder directory is
  used.

The CAVP files are KAT evidence for the native implementation, not a CAVP/ACVP
validation or FIPS 140-3 certification. FIPS production evidence follows the
external-provider route; see [VEC03_COVERAGE.md](../VEC03_COVERAGE.md).
