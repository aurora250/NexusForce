# Third-party cryptographic test vectors

This directory contains test-vector corpora copied from independent upstream
projects. They are used only by the unit test suite. Their expected values are
not generated or edited by NexusForce, and importing them is not a FIPS 140-3,
CAVP/ACVP, or other certification claim.

Each subdirectory records its upstream repository, pinned commit, license and
the exact local selection policy. A consolidated view:

| Corpus | Upstream pin | License | Local SHA-256 freeze |
| --- | --- | --- | --- |
| Wycheproof | C2SP `cb2308fa39a7451e03405ef4796d62dc9924d82d` | Apache-2.0 (`wycheproof/LICENSE`) | `wycheproof/SHA256SUMS` |
| x509-limbo | C2SP `2f39cd2649935536ee189d3bdac9fa3e46288543` | Apache-2.0 (`x509-limbo/LICENSE`) | `x509-limbo/SHA256SUMS` |
| PKITS | NIST `PKITS_data.zip` SHA-256 `592f66030d2eff80fced7ad022e197d96b7ee4ccce7da9df9c9b2007b1665665`; Go 1.25.0 `vectors.json` SHA-256 `a1a62b4d429c9630d298cbdcb65aee3b6e734fa2a858ca0ca32fd4134bb99c28` | U.S. Government public domain (`pkits/ReadMe.txt`, `pkits/README.md`) | `pkits/SHA256SUMS` |
| ACVP | NIST ACVP-Server `3adf0837732eab0f801b387692b2db2166687208` | NIST public-service notice (`acvp/LICENSE`) | `acvp/SHA256SUMS` |
| CAVP | NIST CAVP `shabytetestvectors.zip`, `KAT_AES.zip`, `aesmmt.zip`, `aesmct.zip`; archive SHA-256 values in `cavp/MANIFEST.json` | NIST public-service notice / U.S. Government work (`cavp/LICENSE`) | `cavp/SHA256SUMS` |

`SHA256SUMS` files freeze the imported files so that accidental edits or a
missing fixture cannot pass silently. The selected tree is about 64 MiB:
roughly 9.3 MiB Wycheproof, 40 MiB x509-limbo, 2.2 MiB PKITS, 7.3 MiB
normalized ACVP tables and 4.8 MiB CAVP legacy vectors. The runners use the
`test::fixture`/`test::read_text` helpers, which throw when a fixture is
missing; they contain no `GTEST_SKIP` path for absent vector data.

- `wycheproof/` — C2SP Wycheproof v1 vectors.
- `x509-limbo/` — C2SP x509-limbo path-validation corpus, with the identified
  exclusions recorded in `excluded_cases.tsv`.
- `pkits/` — NIST PKITS 1.0.1 certificate/CRL data and expected path results.
- `acvp/` — selected NIST ACVP-Server sample vectors normalized to compact
  tables by `generate.py`; the upstream hashes are in `MANIFEST.json`, and
  the offline capability manifest is `CAPABILITY.json`.
- `cavp/` — NIST CAVP legacy SHA-1/256/384/512 ShortMsg/LongMsg/Monte and
  AES-128/256 ECB plus AES-256 CBC KAT/MMT/MCT vectors; source archives,
  hashes, the AESAVS MCT chaining basis and exclusions are in `README.md` and
  `MANIFEST.json`.
- `VEC03_COVERAGE.md` — offline coverage versus provider-certificate status,
  ACVTS boundary and VEC-03 open items.
