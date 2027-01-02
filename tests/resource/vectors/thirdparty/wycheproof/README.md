# C2SP Wycheproof vectors

- Upstream: <https://github.com/C2SP/wycheproof>
- Pinned commit: `cb2308fa39a7451e03405ef4796d62dc9924d82d`
- Imported: 2027-01-02
- License: Apache License 2.0 (`LICENSE`)

The selected `testvectors_v1` files were copied unchanged (about 9.3 MiB in
this directory; the complete third-party vector tree is about 59 MiB). The import covers the
categories applicable to the public NexusForce APIs: AES-GCM, AES-CBC-PKCS5
(AES-256 groups only; NexusForce does not expose AES-128/192-CBC),
ChaCha20-Poly1305, HKDF-SHA256/384/512, HMAC-SHA1/256/384/512, ECDSA
P-256/384/521 in DER and P1363 encodings, ECDH P-256/384/521 in ASN and
ECPoint encodings, Ed25519, Ed448, X25519, and RSA PKCS#1 v1.5/PSS for the
supported digest and modulus combinations (2048/3072/4096/8192-bit where
available).

Not imported: SHA-224/SHA-3/SHAKE digest variants, RSA-PSS `*_params` files
(they use the id-RSASSA-PSS SubjectPublicKeyInfo OID, which the current SPKI
parser does not accept), RSA encryption/OAEP, and unused algorithms.

## Result policy

The complete per-flag mapping and its rationale is in `POLICY.md`.

- `valid`: the implementation must accept and produce the vector's value.
- `invalid`: the implementation must reject (throw for AEAD/ECDH, `false` for
  signature verification).
- `acceptable` is mapped to an explicit project policy in `POLICY.md`, never
  to "ignore": RSA `MissingNull` is accepted, Ed25519 small/mixed-order public
  keys are rejected, X25519 all-zero/low-order shared secrets are rejected,
  X25519 twist/non-canonical cases must match the expected shared secret, and
  ECDH compressed points are accepted while malformed/explicit-parameter cases
  are rejected.
- AEAD/ChaCha/HMAC/HKDF vectors have no acceptable result in the selected
  files; ECDSA P1363 requires the exact fixed signature length.
