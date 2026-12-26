# NexusForce TLS/DTLS external interoperability

This directory contains a standalone interop probe and a matrix runner that talks to the
external OpenSSL and BoringSSL command-line peers. Neither the probe nor NexusForce links
OpenSSL/BoringSSL tools into the probe: the probe uses only the public NexusForce API and
the installed `NexusForce::NexusForce` CMake target. The root `vcpkg.json` is deliberately
not touched.

## Files

| File | Purpose |
| --- | --- |
| `interop_probe.cpp` | Client/server probe using public `ssl_context`, `ssl_socket`, `ssl_stream`, `tcp_acceptor`, and `udp_socket` APIs. |
| `CMakeLists.txt` | Isolated consumer that does `find_package(NexusForce)` and builds only `interop_probe`. |
| `build_probe.py` | Builds the probe against an installed NexusForce prefix and the vcpkg dependency tree. |
| `find_peers.py` | Discovers system OpenSSL and the BoringSSL `bssl` tool and reports their TLS/DTLS capabilities. |
| `peers/openssl/vcpkg.json` | Isolated OpenSSL peer-tool manifest (never files in the NexusForce root manifest). |
| `peers/boringssl/vcpkg.json` | Isolated BoringSSL peer-tool manifest, installed in a separate prefix because BoringSSL and OpenSSL cannot share a vcpkg install tree. |
| `run_interop.py` | Runs the external-peer matrix and prints machine-readable probe lines plus `PASS`/`FAIL`/`SKIP`/`DEFECT` results. |
| `gen_dtls_certs.py` | Existing certificate fixture generator. |

Certificate fixtures come from `tests/resource/crypto/ecc-dtls`: RSA/ECDSA server
certificates signed by `ca.crt`, and a client certificate. The runner creates runtime chain
files (`leaf + CA`) and a wrong CA under `.tmp/ssl-interop/`; those files are not checked in.

## Build the probe

The probe is a normal installed-package consumer:

```bash
cmake --install cmake-build-release-clang-x64 --prefix .tmp/nf-interop-prefix
python3 tests/integration/ssl/build_probe.py
```

`build_probe.py` configures `tests/integration/ssl/CMakeLists.txt` with:

- `.tmp/nf-interop-prefix` for `find_package(NexusForce)`
- `cmake-build-release-clang-x64/vcpkg_installed/x64-linux` for the dependencies that the
  installed NexusForce package reports (ICU, zlib, etc.)

Use `--prefix`, `--vcpkg-root`, or `--build-dir` to override the defaults. The resulting
binary is `.tmp/ssl-interop-cmake/bin/interop_probe`.

## Discover external peers

```bash
python3 tests/integration/ssl/find_peers.py
python3 tests/integration/ssl/find_peers.py --json
```

Discovery checks, in order, explicit arguments, `NEXUSFORCE_OPENSSL`/`NEXUSFORCE_BSSL`,
`PATH`, and known `.tmp` vcpkg build/package locations. For this workspace the BoringSSL
tool is found at:

```text
.tmp/vcpkg-packages/boringssl_x64-linux/tools/boringssl/bssl
```

The two isolated manifests install into separate prefixes; they do not affect the
NexusForce build or root manifest. For example:

```bash
vcpkg install --x-install-root=.tmp/ssl-peers/openssl \
  --x-buildtrees-root=.tmp/ssl-peers/build-openssl \
  --downloads-root=.tmp/vcpkg-downloads
# run the above from tests/integration/ssl/peers/openssl

vcpkg install --x-install-root=.tmp/ssl-peers/boringssl \
  --x-buildtrees-root=.tmp/ssl-peers/build-boringssl \
  --downloads-root=.tmp/vcpkg-downloads
# run the above from tests/integration/ssl/peers/boringssl
```

`find_peers.py` discovers the installed peer binaries from these prefixes (and the
known `.tmp` build/package locations used by the local run).

## Run the matrix

```bash
python3 tests/integration/ssl/run_interop.py \
  --probe .tmp/ssl-interop-cmake/bin/interop_probe
```

Useful options:

- `--filter TEXT` runs only cases whose name contains `TEXT`.
- `--verbose` prints the exact probe and peer commands plus their output.
- `--openssl PATH` / `--bssl PATH` select peer binaries.
- `--timeout SECONDS` sets the overall per-command timeout.
- `--fail-on-defect` makes known reproduced interop defects return a failing status. By
  default only `FAIL` makes the runner nonzero; `DEFECT` is reported explicitly.

Probe output is line-oriented: `HANDSHAKE`, `SEND`, `DATA`, `ECHO`, `SESSION`, and `RESULT`
lines are asserted by the runner. The probe also supports client and server roles,
`--transport tcp|udp`, `--version tls1.2|tls1.3|dtls1.2|dtls1.3`, SNI/identity, ALPN,
certificate/key/CA files, session input/output, multiple connections, and messages.

## Verified matrix (local run)

Environment used for the recorded run:

- OpenSSL 3.5.5
- BoringSSL `bssl` tool 2026-08-13 from `.tmp/vcpkg-packages/boringssl_x64-linux/tools/boringssl/bssl`
- Installed NexusForce prefix from `cmake-build-release-clang-x64`

Latest local run: **47 PASS, 0 FAIL, 10 SKIP, 0 DEFECT, 57 total**.

Covered passing cases include:

- TLS 1.2 and TLS 1.3 in both directions: Nexus client to OpenSSL/BoringSSL server and
  OpenSSL/BoringSSL client to Nexus server.
- DTLS 1.2 in both directions with OpenSSL, including SNI and ALPN.
- Certificate chains (`leaf + CA`), mTLS with TLS 1.2 and TLS 1.3 in both directions for
  both external tools, and server/client certificate verification failures.
- TLS 1.2 and TLS 1.3 session resumption in both directions with both OpenSSL and
  BoringSSL (the BoringSSL server TLS 1.3 ticket case is skipped).
- TLS/DTLS self-interop for TLS 1.2, TLS 1.3, DTLS 1.2, and DTLS 1.3 (the DTLS 1.3 fallback).
- Wrong CA, wrong hostname, missing client certificate, version mismatch, and ALPN
  mismatch in both client and server directions.

## Deliberate skips

- OpenSSL 3.5.5 has no `-dtls1_3` option for `s_server`/`s_client`.
- The BoringSSL `bssl` tool has no DTLS mode for either TLS/DTLS 1.2 or 1.3.
- BoringSSL `bssl server` has no ALPN option; BoringSSL client ALPN is tested against the
  Nexus server, and Nexus client ALPN against the OpenSSL server.
- BoringSSL `bssl server` does not issue TLS 1.3 session tickets in this environment
  (TLS 1.3 client resumption against it is skipped; TLS 1.2 resumption works).
- DTLS 1.3 external peers are unavailable, so `nexus-self-dtls13` is run as the fallback.

## Resolved interop defects

The matrix originally exposed the following defects; they were fixed in the library and
are now covered as normal passing cases (no case uses `known_defect`):

1. TLS 1.2 server now emits `renegotiation_info` when the client offers RFC 5746 secure
   renegotiation; the OpenSSL client default handshake no longer needs
   `-legacy_server_connect`.
2. TLS 1.3 `resumption_master_secret` is derived from the full handshake transcript
   (through client `Finished`) on both sides; session resumption works with OpenSSL and
   BoringSSL in both directions.
3. TLS 1.3 `CertificateRequest` accepts and validates `compress_certificate` (OpenSSL
   client-certificate handshake) and sends an empty handshake request context (BoringSSL
   requires it).
4. Servers reject a well-formed ALPN offer with no overlap using fatal
   `no_application_protocol`; malformed ALPN offers keep the previous tolerance.
5. TLS 1.3 server reports `session_reused` correctly after accepting a PSK.
