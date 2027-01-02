# Wycheproof acceptable-result policy

The runner never treats `acceptable` as "either result is fine" and never
skips an `acceptable` case. Each upstream `acceptable` case is mapped to one
deterministic project behavior. `valid` and `invalid` results are always
required to match the upstream expectation.

| Upstream case/flags | Project behavior | Basis |
| --- | --- | --- |
| RSA PKCS#1 v1.5 `MissingNull` | Accept and verify the signature | The project's DigestInfo parser accepts a SHA-2 AlgorithmIdentifier with absent optional NULL parameters; this is a deliberate interoperability choice and the only RSA `acceptable` case in the selected files. |
| Ed25519 `SmallOrderPublicKey` / `MixedOrderPublicKey` | Reject | CRY-01 production policy: small-order and mixed-order public keys must not create universal forgeries. The runner requires `false` even though Wycheproof allows an implementation to accept them. |
| X25519 `ZeroSharedSecret` / low-order public keys | Reject | RFC 7748 Section 6.1 permits (and the project requires) rejection of an all-zero shared secret. |
| X25519 `Twist`, `NonCanonicalPublic`, edge-case multiplication | Accept and match the upstream shared secret | X25519 operates on Montgomery u-coordinates modulo p; the implementation is expected to process non-canonical and twist inputs as specified by RFC 7748 and produce the expected shared secret. |
| ECDH `CompressedPublic` / `CompressedPoint` | Accept and match the upstream shared secret | The project EC point parser supports SEC 1 compressed points. |
| ECDH `InvalidAsn`, unnamed/explicit parameters, `UnusedParam`, modified generator/cofactor/curve parameters | Reject | The ECDH API accepts only named NIST curves P-256/P-384/P-521 and the project does not support explicit or modified curve parameters. |

No `acceptable` cases exist in the selected AES-GCM, AES-CBC-PKCS5,
ChaCha20-Poly1305, HMAC, HKDF, ECDSA or RSA-PSS files. The ECDSA P1363 runner
requires the fixed `2 * field_size` signature length; Wycheproof's
`SignatureSize` cases are invalid and must be rejected, not decoded as short
`r`/`s` values.

Additional scope decisions:

- AES-CBC-PKCS5 is imported for the AES-256 groups only because the public API
  exposes AES-256-CBC; AES-128/192-CBC are not public APIs.
- RSA-PSS `*_params` files are not imported because their SPKI uses the
  id-RSASSA-PSS OID, which the current SPKI parser does not accept.
