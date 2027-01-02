<p align="center">
  <img src="resources/icon.png" width="256" alt="NexusForce">
</p>

<h1 align="center">NexusForce V2.0.0</h1>

<p align="center">
  <a href="https://vcpkg.io"><img src="https://img.shields.io/badge/vcpkg-Enabled-0A7FAA?style=flat-square&logo=vcpkg&logoColor=white" alt="vcpkg"></a>
  <a href="https://cmake.org"><img src="https://img.shields.io/badge/CMake-3.21+-064C8B?style=flat-square&logo=cmake&logoColor=white" alt="CMake"></a>
  <a href="https://isocpp.org"><img src="https://img.shields.io/badge/C++-14/17/20-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++"></a>
  <a href="https://github.com/aurora250/NexusForce/actions/workflows/codeql.yml"><img src="https://github.com/aurora250/NexusForce/workflows/CodeQL%20Analysis/badge.svg" alt="CodeQL"></a>
  <a href="https://clang.llvm.org/docs/ClangFormat.html"><img src="https://img.shields.io/badge/Clang--Format-19.0-blue?style=flat-square&logo=llvm&logoColor=white" alt="Clang Format"></a>
  <a href="https://clang.llvm.org/extra/clang-tidy/"><img src="https://img.shields.io/badge/Clang--Tidy-Passed-brightgreen?style=flat-square&logo=llvm&logoColor=white" alt="Clang Tidy"></a>
  <a href="https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines"><img src="https://img.shields.io/badge/C%2B%2B%20Core%20Guidelines-Checked-00599C?style=flat-square&logo=cplusplus&logoColor=white" alt="C++ Core Guidelines"></a>
  <a href="https://valgrind.org"><img src="https://img.shields.io/badge/Valgrind-Passed-2E8B57?style=flat-square&logo=valgrind&logoColor=white" alt="Valgrind"></a>
  <a href="https://github.com/the-shop/mitnc/blob/main/LICENSE"><img src="https://img.shields.io/badge/License-MITNC--1.0-red?style=flat-square" alt="License"></a>
  <a href="https://nexusforce.org.cn"><img src="https://img.shields.io/badge/Docs-Website-1565C0?style=flat-square&logo=readthedocs&logoColor=white" alt="Docs"></a>
  <a href="https://github.com/aurora250/NexusForce/pulls"><img src="https://img.shields.io/badge/PRs-Welcome-4CAF50?style=flat-square&logo=git&logoColor=white" alt="PRs Welcome"></a>
</p>

> 🌐 **Language**  
> Read this in other languages: [中文 (Chinese)](README.CN.md)

---

## 📑 Table of Contents

- [Project Overview](#-project-overview)
- [Supported Environments](#-supported-environments)
- [Engineering Quality](#-engineering-quality)
- [Standards Compliance](#-standards-compliance)
- [Features](#-features)
- [Build Guide](#-build-guide)
- [Quick Start](#-quick-start)
- [FAQ](#-faq)
- [Documentation](#-documentation)
- [License](#-license)
- [Changelog](#-changelog)
- [Contributors](#-contributors)
- [TODO](#-todo)

---

## 📖 Project Overview

This project aims to establish a **feature-complete, stylistically unified, highly readable, community-driven, and cross-platform compatible** modern C++ development library. 
Through clear architectural design, standardized code implementation, and rich applications of design patterns, 
it provides a practical toolkit for project development while also serving as a practical learning resource 
for learners to understand underlying principles, bridging the gap from learning to production.

Starting from v1.0.0, we commit to: **minor version updates maintain API compatibility, while major version updates may contain incompatible changes.**

---

## 🖥️ Supported Environments

Every supported combination is **64-bit** and supports **C++14 / 17 / 20**.

> C++17 or later is recommended for the best performance; use C++20 to experience the tightly integrated high-performance coroutine architecture of NexusForce.

| OS          | MSVC           | Clang                               | GCC                                 |
|-------------|----------------|-------------------------------------|-------------------------------------|
| **Windows** | x86_64 · ARM64 | x86_64 · ARM64                      | —                                   |
| **Linux**   | —              | x86_64 · ARM64 · RISC-V · LoongArch | x86_64 · ARM64 · RISC-V · LoongArch |
| **macOS**   | —              | x86_64 · ARM64                      | —                                   |
| **FreeBSD** | —              | x86_64 · ARM64                      | x86_64 · ARM64                      |

### Combination List

| #  | OS      | Compiler | Architecture | Target Triple                   | Support Tier |
|----|---------|----------|--------------|---------------------------------|--------------|
| 1  | Windows | MSVC     | x86_64       | `x86_64-pc-windows-msvc`        | Tier 1       |
| 2  | Windows | MSVC     | ARM64        | `aarch64-pc-windows-msvc`       | Tier 1       |
| 3  | Windows | Clang    | x86_64       | `x86_64-pc-windows-msvc`        | Tier 1       |
| 4  | Windows | Clang    | ARM64        | `aarch64-pc-windows-msvc`       | Tier 1       |
| 5  | Linux   | Clang    | x86_64       | `x86_64-unknown-linux-gnu`      | Tier 1       |
| 6  | Linux   | Clang    | ARM64        | `aarch64-unknown-linux-gnu`     | Tier 1       |
| 7  | Linux   | Clang    | RISC-V       | `riscv64-unknown-linux-gnu`     | Tier 1       |
| 8  | Linux   | Clang    | LoongArch    | `loongarch64-unknown-linux-gnu` | Tier 1       |
| 9  | Linux   | GCC      | x86_64       | `x86_64-unknown-linux-gnu`      | Tier 1       |
| 10 | Linux   | GCC      | ARM64        | `aarch64-unknown-linux-gnu`     | Tier 1       |
| 11 | Linux   | GCC      | RISC-V       | `riscv64-unknown-linux-gnu`     | Tier 1       |
| 12 | Linux   | GCC      | LoongArch    | `loongarch64-unknown-linux-gnu` | Tier 1       |
| 13 | macOS   | Clang    | ARM64        | `arm64-apple-darwin25.5`        | Tier 1       |
| 14 | macOS   | Clang    | x86_64       | `x86_64-apple-darwin25.5`       | Tier 1       |
| 15 | FreeBSD | Clang    | x86_64       | `x86_64-unknown-freebsd`        | Tier 2       |
| 16 | FreeBSD | Clang    | ARM64        | `aarch64-unknown-freebsd`       | Tier 2       |
| 17 | FreeBSD | GCC      | x86_64       | `x86_64-unknown-freebsd`        | Tier 2       |
| 18 | FreeBSD | GCC      | ARM64        | `aarch64-unknown-freebsd`       | Tier 2       |

> ¹ Clang on Windows means **ClangCL**.
> 
> ² RISC-V / LoongArch require GCC ≥ 13 or Clang ≥ 17; GCC on FreeBSD is recommended to be ≥ 13.
> 
> ³ On FreeBSD, Clang links against libc++, while GCC links against libstdc++; 
> the two ABIs are not interchangeable, so do not mix binaries produced by them in one process.

### Support Tiers

| Tier   | Meaning                   |
|--------|---------------------------|
| Tier 1 | Guaranteed by CI          |
| Tier 2 | Verified before releases  |
| Tier 3 | Build it yourself         |

> This library welcomes developers to contribute compatibility with more environments. Your contributions are greatly appreciated.

---

## ✨ Engineering Quality

NexusForce follows modern C++ engineering best practices, ensuring code robustness and readability through multi-layered automated checks.

| Metric                            | Status                | Description                                                         |
|-----------------------------------|-----------------------|---------------------------------------------------------------------|
| 📊 **Codebase Size**              | 380k+ Lines           | Source and headers 250k+ lines, test code 130k+ lines               |
| 🔒 **CodeQL Security Analysis**   | **0 Vulnerabilities** | Full ruleset                                                        |
| 🔍 **Clang-Tidy Static Analysis** | **Zero Warnings**     | Full ruleset                                                        |
| 🎨 **Clang-Format Code Style**    | **Strictly Enforced** | Strict configuration, uniform formatting                            |
| 💧 **valgrind Memory Check**      | **0 Leaks**           | Full test suite                                                     |
| 🧪 **Sanitizer Check**            | **Enabled**           | Dedicated ASan / UBSan / TSan CI matrix                             |

> [`.clang-tidy`](.clang-tidy) contains approximately 60 explicit exemptions, and [`.clang-format`](.clang-format) includes several style customizations. Each exemption addresses inherent requirements of low-level system programming, adhering to the principle of "strict by default, relaxed as needed."

---

## 📡 Standards Compliance

The core components of NexusForce follow relevant international standards and industry specifications to provide predictable behavior and interoperability. The following table maps key components to their respective specifications; it is a standards mapping, not a certification statement.

> NexusForce follows a **FIPS-aligned self-validation** approach.
> 
> NexusForce does not claim FIPS 140-3 validation, CAVP/ACVP validation, CMVP validation, FIPS mode, FIPS Inside status, FIPS TLS/SP 800-52r2 compliance, or any other FIPS certification.

### 🌐 Network Protocols & Internet Standards

| Component                    | Standards Followed                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                       | Description                                                                                                                                                                                                                                                                 |
|------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **HTTP & WebSocket**         | [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html) / [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html) (HTTP/1.1), [RFC 7540](https://www.rfc-editor.org/rfc/rfc7540.html) / [RFC 7541](https://www.rfc-editor.org/rfc/rfc7541.html) (HTTP/2, HPACK), [RFC 6265](https://www.rfc-editor.org/rfc/rfc6265.html) (Cookie), [RFC 6455](https://www.rfc-editor.org/rfc/rfc6455.html) / [RFC 7692](https://www.rfc-editor.org/rfc/rfc7692.html) (WebSocket, permessage-deflate), [RFC 6066](https://www.rfc-editor.org/rfc/rfc6066.html) (SNI), [W3C Fetch CORS](https://fetch.spec.whatwg.org/#http-cors-protocol) | HTTP/1.1 semantics and routing, HTTP/2 frame layer and HPACK header compression, Range requests, response compression, CONNECT tunneling, Cookie and CSRF, CORS cross-origin policy, WebSocket upgrade/frame protocol/permessage-deflate compression, SNI multi-certificate |
| **DNS Client**               | [RFC 1034](https://www.rfc-editor.org/rfc/rfc1034.html), [RFC 1035](https://www.rfc-editor.org/rfc/rfc1035.html), [RFC 2181](https://www.rfc-editor.org/rfc/rfc2181.html), [RFC 6891](https://www.rfc-editor.org/rfc/rfc6891.html), [RFC 3596](https://www.rfc-editor.org/rfc/rfc3596.html), [RFC 2782](https://www.rfc-editor.org/rfc/rfc2782.html)                                                                                                                                                                                                                                                                     | DNS protocol client, A/AAAA/MX/SRV/PTR record queries, UDP/TCP transport auto-switching and TTL cache management                                                                                                                                                            |
| **ICMP Protocol**            | [RFC 792](https://www.rfc-editor.org/rfc/rfc792.html) (STD 5), [RFC 1122](https://www.rfc-editor.org/rfc/rfc1122.html), [RFC 4884](https://www.rfc-editor.org/rfc/rfc4884.html), [IANA ICMP Parameters Registry](https://www.iana.org/assignments/icmp-parameters/icmp-parameters.xhtml)                                                                                                                                                                                                                                                                                                                                 | Ping (Echo Request/Reply) and Traceroute (Time Exceeded) network diagnostics, including RFC 1071 checksum algorithm                                                                                                                                                         |
| **SMTP Protocol**            | [RFC 5321](https://www.rfc-editor.org/rfc/rfc5321.html) (STD 10), [RFC 5322](https://www.rfc-editor.org/rfc/rfc5322.html), [RFC 3207](https://www.rfc-editor.org/rfc/rfc3207.html) (STARTTLS), [RFC 8314](https://www.rfc-editor.org/rfc/rfc8314.html) (Implicit TLS), [RFC 4954](https://www.rfc-editor.org/rfc/rfc4954.html) (AUTH), [RFC 2045–2047](https://www.rfc-editor.org/rfc/rfc2045.html) (MIME)                                                                                                                                                                                                               | Email transport and message format, supporting PLAIN/LOGIN authentication, STARTTLS/Implicit TLS encryption, and MIME multipart messages                                                                                                                                    |
| **MAC Address**              | [IEEE 802-2014](https://standards.ieee.org/ieee/802/3714/), [IEEE 802.3-2022](https://standards.ieee.org/ieee/802.3/10422/), [RFC 7042](https://www.rfc-editor.org/rfc/rfc7042.html)                                                                                                                                                                                                                                                                                                                                                                                                                                     | 48-bit EUI-48 address parsing and formatting, supporting unicast/multicast/locally administered address identification and standard hexadecimal representation                                                                                                              |
| **URL Parsing & Encoding**   | [RFC 3986](https://www.rfc-editor.org/rfc/rfc3986), [RFC 3987](https://www.rfc-editor.org/rfc/rfc3987), [WHATWG URL](https://url.spec.whatwg.org/)                                                                                                                                                                                                                                                                                                                                                                                                                                                                       | Generic URI syntax, percent-encoding, and Internationalized Resource Identifiers                                                                                                                                                                                            |
| **Network Port Definitions** | [IANA Service Name and Transport Protocol Port Number Registry](https://www.iana.org/assignments/service-names-port-numbers/), [RFC 6335](https://www.rfc-editor.org/rfc/rfc6335)                                                                                                                                                                                                                                                                                                                                                                                                                                        | Well-known port assignments                                                                                                                                                                                                                                                 |
| **UUID Generation**          | [RFC 4122](https://www.rfc-editor.org/rfc/rfc4122), [RFC 9562](https://www.rfc-editor.org/rfc/rfc9562)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   | UUID v4 (random) and v7 (time-ordered) generation specifications                                                                                                                                                                                                            |

### 📁 Configuration File Formats

| Component         | Standards Followed                                                                                                                                                                                                       | Description                                                                                                                                |
|-------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------|
| **JSON RFC 8259** | [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259), [ECMA-404:2017](https://ecma-international.org/publications-and-standards/standards/ecma-404/)                                                                       | JSON six value types, UTF-8 encoding, IEEE 754-2019 double-precision numbers, and string escape sequences                                  |
| **TOML 1.0.0**    | [TOML v1.0.0](https://toml.io/en/v1.0.0)                                                                                                                                                                                 | Includes date-time format following [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339) / ISO 8601                                          |
| **YAML 1.2**      | [YAML 1.2.2](https://yaml.org/spec/1.2.2/), [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259.html), [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339.html), [IEEE 754-2019](https://standards.ieee.org/ieee/754/6210/) | YAML 1.2 is a strict superset of JSON, supporting eight core value types, five string scalar styles, anchors and aliases, and a tag system |
| **SQL**           | [ISO/IEC 9075](https://www.iso.org/standard/16663.html) (SQL-92 and later)                                                                                                                                               | Generates statements compliant with ANSI SQL and supported database dialects                                                               |

### 🔐 Cryptography & Security Algorithms

| Component                  | Standards Followed                                                                                                                           | Description                                                                                                                                                                             |
|----------------------------|----------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **AES-256 Encryption**     | [NIST FIPS 197](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf), [ISO/IEC 18033-3](https://www.iso.org/standard/54531.html)   | Advanced Encryption Standard, supports ECB/CBC/GCM modes ([NIST SP 800-38A](https://csrc.nist.gov/pubs/sp/800/38/a/final) / [SP 800-38D](https://csrc.nist.gov/pubs/sp/800/38/d/final)) |
| **AES-128/192/256-GCM**    | [NIST FIPS 197](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf), [NIST SP 800-38D](https://csrc.nist.gov/pubs/sp/800/38/d/final) | AEAD for TLS records; AES-NI + PCLMUL on x86_64, ARMv8 Crypto Extensions on aarch64, constant-time scalar fallback elsewhere                                                             |
| **ChaCha20-Poly1305 AEAD** | [IETF RFC 8439](https://www.rfc-editor.org/rfc/rfc8439.html)                                                                                 | ChaCha20 stream cipher + Poly1305 authenticator, AEAD with associated data (AAD) support                                                                                                |
| **SHA-256 Hashing**        | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf), [RFC 6234](https://www.rfc-editor.org/rfc/rfc6234)            | Secure Hash Algorithm (SHA-2 family), 256-bit output                                                                                                                                    |
| **SHA-384 Hashing**        | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf), [RFC 6234](https://www.rfc-editor.org/rfc/rfc6234)            | Secure Hash Algorithm (SHA-2 family), 384-bit output used by TLS 1.2/1.3 suites                                                                                                          |
| **SHA-512 Hashing**        | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf), [RFC 6234](https://www.rfc-editor.org/rfc/rfc6234)            | Secure Hash Algorithm (SHA-2 family), 512-bit output for 64-bit platforms                                                                                                               |
| **BLAKE2b / BLAKE2s**      | [IETF RFC 7693](https://www.rfc-editor.org/rfc/rfc7693.html)                                                                                 | Variable-length output (1-64 / 1-32 bytes), keyed hashing, 12 / 10 rounds                                                                                                               |
| **BLAKE3**                 | [BLAKE3 Specification](https://github.com/BLAKE3-team/BLAKE3-specs/blob/master/blake3.pdf)                                                   | Merkle-tree hashing, XOF, keyed hashing and derive-key mode; AVX2 8-way chunk compression                                                                                               |
| **HKDF**                   | [IETF RFC 5869](https://www.rfc-editor.org/rfc/rfc5869.html)                                                                                 | HMAC-based extract-and-expand key derivation over SHA-256 / SHA-384 / SHA-512                                                                                                            |
| **RSA**                    | [IETF RFC 8017](https://www.rfc-editor.org/rfc/rfc8017.html)                                                                                 | RSASSA-PKCS1-v1_5 / RSASSA-PSS signing, CRT acceleration and RSA blinding, PKCS#1 / PKCS#8 parsing, Miller-Rabin key generation                                                          |
| **ECDSA / ECDH**           | [SEC 2](https://www.secg.org/sec2-v2.pdf), [IETF RFC 6979](https://www.rfc-editor.org/rfc/rfc6979.html)                                      | P-256 / P-384 / P-521, deterministic ECDSA nonces, ECDH shared secrets and compressed point parsing                                                                                     |
| **Ed25519 / X25519**       | [IETF RFC 8032](https://www.rfc-editor.org/rfc/rfc8032.html), [IETF RFC 7748](https://www.rfc-editor.org/rfc/rfc7748.html)                   | Edwards-curve signatures and Montgomery-curve key exchange                                                                                                                              |
| **X.509**                  | [IETF RFC 5280](https://www.rfc-editor.org/rfc/rfc5280.html), [IETF RFC 6125](https://www.rfc-editor.org/rfc/rfc6125.html)                   | Certificate parsing, SAN/CN hostname matching, chain validation and system root stores                                                                                                  |
| **ASN.1 DER / PEM**        | [ITU-T X.690](https://www.itu.int/rec/T-REC-X.690), [IETF RFC 7468](https://www.rfc-editor.org/rfc/rfc7468.html)                             | Strict DER reader/writer with context tags and depth/length limits, PEM encoding and decoding                                                                                            |
| **bcrypt**                 | [Provos & Mazières (1999)](https://www.usenix.org/legacy/events/usenix99/provos/provos_html/)                                                | Adaptive password hashing with `$2b$` format, cost 4-31 and constant-time verification                                                                                                  |
| **SHA-1 Hashing**          | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf) (historical compatibility)                                     | ⚠️ Marked with security warning ([SHAttered](https://shattered.io/) collision attack)                                                                                                   |
| **MD5 Hashing**            | [RFC 1321](https://www.rfc-editor.org/rfc/rfc1321) (historical compatibility)                                                                | ⚠️ Marked with security warning, for non-cryptographic checksum scenarios only                                                                                                          |
| **Percent-Encoding**       | [RFC 3986 §2.1](https://www.rfc-editor.org/rfc/rfc3986.html#section-2.1), [WHATWG URL](https://url.spec.whatwg.org/)                       | URI component percent-encoding and `application/x-www-form-urlencoded` (`+` for space) variants                                                                                          |
| **Base32 Encoding**        | [RFC 4648 §6](https://www.rfc-editor.org/rfc/rfc4648.html#section-6), [RFC 4648 §7](https://www.rfc-editor.org/rfc/rfc4648.html#section-7)   | Standard and base32hex encoding/decoding, case-insensitive and padding-tolerant                                                                                                         |
| **Base64 Encoding**        | [RFC 4648 §4](https://www.rfc-editor.org/rfc/rfc4648.html#section-4), [RFC 4648 §5](https://www.rfc-editor.org/rfc/rfc4648.html#section-5)   | Standard and URL-safe Base64 encoding/decoding, strict padding rules and illegal character detection                                                                                    |

### 🔤 Character Encoding & Internationalization

| Component                        | Standards Followed                                                                                                                                                                                                               | Description                                                                                          |
|----------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|------------------------------------------------------------------------------------------------------|
| **UTF-8 / UTF-16 / UTF-32**      | [Unicode 15.1.0](https://unicode.org/versions/Unicode15.1.0/), [ISO/IEC 10646](https://www.iso.org/standard/76835.html), [RFC 3629](https://www.rfc-editor.org/rfc/rfc3629) / [RFC 2781](https://www.rfc-editor.org/rfc/rfc2781) | Unicode codepoint operations, normalization, and encoding conversion with invalid sequence detection |
| **Unicode Codepoint Processing** | [Unicode 15.1.0](https://unicode.org/versions/Unicode15.1.0/) §2.4, §2.13                                                                                                                                                        | Surrogate pair handling, BOM detection, and replacement character (U+FFFD) rules                     |
| **Byte Size Units**              | [IEC 80000-13:2008](https://www.iso.org/standard/31898.html), [IEEE 1541-2021](https://standards.ieee.org/ieee/1541/10790/), [BIPM SI Brochure (9th Ed.)](https://www.bipm.org/en/publications/si-brochure)                      | Binary prefixes (KiB/MiB/GiB) and decimal prefixes (kB/MB/GB)                                        |

### 📐 Data Structures & Algorithms

| Component                      | Standards Followed / Academic Literature                                                                                                                                                                 | Description                                                                                                                                                                            |
|--------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **Heap Algorithms**            | [ISO/IEC 14882:2020](https://www.iso.org/standard/79358.html) §25.8.6                                                                                                                                    | Complexity guarantees and Floyd's heap adjustment optimization ([Algorithm 245](https://dl.acm.org/doi/10.1145/512274.512284))                                                         |
| **Red-Black Tree**             | [Guibas & Sedgewick (1978)](https://doi.org/10.1109/SFCS.1978.3)                                                                                                                                         | Classic implementation of self-balancing binary search tree, O(log n) complexity guarantee                                                                                             |
| **Leonardo Heap / Smoothsort** | [Dijkstra (1981) EWD796a](https://www.cs.utexas.edu/~EWD/transcriptions/EWD07xx/EWD796a.html)                                                                                                            | Adaptive sorting algorithm, optimal time complexity O(n)                                                                                                                               |
| **Introsort**                  | [Musser (1997)](https://doi.org/10.1002/(SICI)1097-024X(199708)27:8<983::AID-SPE117>3.0.CO;2-%23)                                                                                                        | Hybrid quick/heap/insertion sort, default algorithm for C++ standard library `sort`                                                                                                    |
| **Non-cryptographic Hashing**  | [FNV-1a Draft](https://datatracker.ietf.org/doc/html/draft-eastlake-fnv-17), [MurmurHash3](https://github.com/aappleby/smhasher/wiki/MurmurHash3)                                                        | High-performance hash tables and Bloom filters                                                                                                                                         |
| **Bloom Filter**               | [Bloom (1970)](https://doi.org/10.1145/362686.362692), [Broder & Mitzenmacher (2004)](https://doi.org/10.1080/15427951.2004.10129096), [Kirsch & Mitzenmacher (2006)](https://doi.org/10.1002/rsa.20208) | Probabilistic set membership query structure with double hashing optimization, O(k) insertion/query, supporting optimal parameter (m, k) derivation and false positive rate estimation |

### ⚙️ System, Concurrency & Command-Line

| Component                 | Standards Followed                                                                                                                                                                   | Description                                                                       |
|---------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------|
| **Atomic Memory Order**   | [ISO/IEC 14882:2020](https://www.iso.org/standard/79358.html) §31.4                                                                                                                  | C++ memory model, includes hardware barrier equivalents and Intel TSX HLE support |
| **Command-Line Parsing**  | [POSIX.1-2017 (IEEE 1003.1)](https://pubs.opengroup.org/onlinepubs/9699919799/) Chapter 12, [GNU getopt_long](https://man7.org/linux/man-pages/man3/getopt.3.html)                   | Supports short option grouping, long options, `--` delimiter, and optional values |
| **Date & Time**           | [ISO 8601-1:2019](https://www.iso.org/standard/70907.html), [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339), [POSIX Timestamp](https://pubs.opengroup.org/onlinepubs/9699919799/) | Gregorian calendar calculations, Julian day conversion, and Unix epoch handling   |

### 🎨 Graphics, Color & Mathematics

| Component                              | Standards Followed                                                                                                                | Description                                                                         |
|----------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------|
| **RGB Color Model**                    | [W3C CSS Color Level 4](https://www.w3.org/TR/css-color-4/), [Compositing Level 1](https://www.w3.org/TR/compositing-1/)          | Straight alpha compositing, hexadecimal formats, and ANSI 256-color palette         |
| **Grayscale Conversion**               | [ITU-R BT.709](https://www.itu.int/rec/R-REC-BT.709/) / [IEC 61966-2-1 (sRGB)](https://webstore.iec.ch/publication/6169)          | Human perception weighting (0.299R + 0.587G + 0.114B)                               |
| **Mathematical Functions & Constants** | [IEEE 754-2019](https://standards.ieee.org/ieee/754/6210/), [ISO/IEC 10967 (LIA)](https://www.iso.org/standard/24417.html)        | Trigonometric reduction, Newton's method iterations, and machine epsilon tolerances |
| **Random Number Generation**           | [ISO/IEC 18031:2011](https://www.iso.org/standard/54945.html), [NIST SP 800-90A](https://csrc.nist.gov/pubs/sp/800/90/a/r1/final) | Mersenne Twister (MT19937) and OS entropy source |

> All classes and functions referencing the above standards include specific standard section numbers and official links in their comments, 
> enabling developers to trace and verify at any time.

---

## 🚀 Features

### 🔄 Concurrency & Async
- **`thread_pool`** - NUMA-aware work stealing thread pool with multi-strategy customization; for detailed performance testing, see [thread_pool performance test records](benchmark/async/thread_pool/PERFORMANCE.md)
- **`reactor`** - Async I/O execution context with readiness and completion backends, unified event loop, timer and cancellation model
- **`cancellation_slot`** - Interruptible coroutine I/O: every `task<result<T>>` operation observes the awaiting task's cancellation slot
- **`heap_timer`** - min-heap timer
- **`stream`** - Completion-contract interface: one completion per `async_read_some` / `async_write_some`, with `read_into` for registered buffers
- **io_uring completion backend** - `READ` / `WRITE` / `ACCEPT` / `CONNECT`, registered buffers and two-phase cancellation
- **`async_read()` / `async_write()`** - Coroutine combinators that retry partial reads/writes until the buffer is filled or fully sent, including scatter-gather and `byte_queue` overloads
- **`thread_pool_executor`** - Adapts `thread_pool::submit_task()` to standard executor interface
- **`generator` / `task`** - Coroutine primitives and task generator
- **`fiber`** - Stackful coroutine primitives `context` / `virtual_stack_allocator` / `task`
- **`connection` / `signal` / `signal_base`** - Observer pattern signal-slot, `signal_base` provides type-erased base for reflection-driven dynamic connections
- **`call_once`** - Multi-threaded single-call implementation based on FUTEX
- **Cancellation** - `cancellation_source` / `cancellation_signal` / `cancellation_slot` / `cancellation_state`, with cancellation inherited along the task chain
- **Synchronization Primitives** - Mutex `mutex`, shared mutex `shared_mutex`, semaphore `semaphore` / `atomic_semaphore`, thread barrier `barrier` and latch `latch`
- **Atomic Operations** - Atomic types `atomic`, atomic FUTEX `atomic_futex`, global atomic operation function system
- **Multi-strategy Threads** - General thread `thread`, scoped thread with cancellation slot `scope_thread`, manually started lazy thread `lazy_thread`
- **Basic Async Model** - `async` and its supporting `future` / `promise` / `packaged_task` structures
- **Hazard Pointer** - Memory management for lock-free data structures `hazard_ptr` / `hazard_pointer_domain`

### 📦 Containers
- **Standard Containers** - `array` / `vector` / `list` / `deque` / `map` / `set` / `unordered_map` / `unordered_set` / `sparse_map` / `sparse_set` / `flat_unordered_map` / `flat_unordered_set`, etc.
- **`rb_tree`** - Self-balancing binary search tree implementation, backing `set` / `map`; see [RB tree performance test records](benchmark/container/rb_tree/PERFORMANCE.md)
- **`hashtable`** - Separate chaining hash table
- **`flat_hashtable`** - High-performance SwissTable open addressing flat hash table, H2 pre-filtering + SIMD group probing; see [flat hash table performance test records](benchmark/container/hashtable/PERFORMANCE.md)
- **`bloom_filter`** - Probabilistic data structure
- **`lru_cache` / `ttl_cache`** - Cache policies based on Least Recently Used / Time-To-Live
- **`byte_queue`** - Growable byte queue with offset consume, commit validation and `max_size`
- **`sparse_vector`** - Sorted flat-array based associative container, O(log n) binary search, O(1) cache-friendly iteration
- **`bitmap` / `bitset`** - Efficient bit manipulation containers

### 🔐 Encryption & Security
- **`AES256`** - Advanced Encryption Standard implementation
- **`AES_GCM`** - AES-128/192/256-GCM with AES-NI / PCLMUL / ARMv8 Crypto Extensions and a constant-time scalar path
- **`ChaCha20Poly1305`** - ChaCha20-Poly1305 AEAD authenticated encryption with AAD support
- **`RSA`** - PKCS#1 v1.5 / PSS signing, CRT + blinding, key generation
- **`EC`** - P-256/384/521 ECDSA (RFC 6979) and ECDH
- **`Ed25519` / `X25519`** - Edwards signatures and Montgomery key exchange
- **`X509`** - Certificate parsing, hostname matching and chain validation
- **`Bigint`** - Constant-time Montgomery modular arithmetic

### 🧮 Hashing
- **`hash` / `hash_combine`** - Container-facing hash function objects, combination helpers and hashability traits
- **`FNV-1a` / `DJB2` / `MurmurHash3` / `XXH32` / `XXH64` / `XXH3` / `wyhash` / `CityHash64`** - Non-cryptographic hash algorithms
- **`SHA1` / `SHA256` / `SHA384` / `SHA512`** - Cryptographic digests
- **`BLAKE2b` / `BLAKE2s`** - RFC 7693 BLAKE2 with variable-length output and keyed hashing
- **`BLAKE3`** - Merkle-tree hash with XOF, keyed hashing and derive-key mode; AVX2 8-way chunk compression
- **`MD5`** - Message digest algorithm (legacy, non-security use only)

### 🔑 Key Derivation
- **`HKDF` / `HKDF_SHA384` / `HKDF_SHA512`** - RFC 5869 extract-and-expand key derivation
- **`bcrypt`** - Adaptive password hashing with `$2b$` output and constant-time verification

### 🔤 Encoding
- **`percent`** - RFC 3986 percent-encoding and form-urlencoded variants
- **`base32`** - RFC 4648 standard and base32hex encoding
- **`base64`** - Binary-to-text encoding, standard and URL-safe variants

### 📁 File System
- **Path/File Operations** - Path and file system operations `path` / `path_tree` / `file` / `file_async` / `file_diff` / `file_locker` / `file_mapper`
- **`file_async`** - `reactor`-driven coroutine async file I/O backed by the self-contained Linux I/O queue
- **`file_watcher`** - Real-time file system change monitoring
- **Config File Parsing** - JSON/TOML/YAML/INI/ENV value system, format parsing and streaming builder
- **`temp_file`** - Secure temporary file management

### 🌐 High-Performance Networking

HTTP/1.1 530.1k QPS, HTTP/2 1.018M QPS / 3.89 GiB/s, 64 KiB large responses 7.39 GiB/s,
WebSocket pipelining 910k messages/s, gRPC streaming 918k messages/s, TLS 1.3 keep-alive 338.0k QPS,
reverse proxy 158k–175k QPS, in-process direct-backend reaching 99.3% of direct connections.
End-to-end measurements across six real protocol paths: HTTP/1.1, HTTP/2, WebSocket, gRPC, TLS and reverse proxy.

See [HTTP/HTTPS performance test records](benchmark/network/http/PERFORMANCE.md) for HTTP/HTTPS/WS/WSS/gRPC benchmarks.

- **HTTP/1.1 Server** - Complete protocol: `http_server` / `http_router` / `http_filter` middleware chain
- **HTTP/2 Support** - Frame layer & HPACK header compression (RFC 7540/7541), 10 frame types, stream state machine, flow control, TLS+ALPN negotiation
- **Radix Tree Routing** - O(k) route matching via compressed prefix tree, static paths, :param params, * wildcards, regex fallback
- **HTTP Advanced Features** - Range requests, gzip/deflate/br response compression, precompressed `.br`/`.gz` static assets, Chunked transfer, CONNECT tunneling
- **`multipart_parser` / `chunked_reader`** - Multipart form parsing and chunked transfer reading
- **Session Management** - Pluggable session_store (memory/Redis), CSRF Double-Submit Cookie protection, Session Fixation protection
- **Security Middleware** - `csrf_filter` CSRF protection, `http_security` security headers, `http_cache` HTTP caching policies
- **WebSocket** - RFC 6455/7692 full-duplex `websocket_session` / `websocket_server`, event-driven zero-thread mode
- **WebSocket Compression** - permessage-deflate (RFC 7692), window bit negotiation and context takeover control
- **HTTP Client** - `http_client` scheme-aware mode (auto SSL for https), request/response handling, connection reuse + retry backoff
- **TCP/UDP Socket** - High-performance `tcp_socket` / `udp_socket` with context-free coroutine operations (`async_connect` / `async_read_some` / `async_write_some` / `async_receive_from` / `async_send_to`)
- **SSL/TLS** - Encrypted transport `ssl_context` / `ssl_stream`, SNI multi-certificate management `sni_manager`, ALPN protocol negotiation
- **`dns_resolver`** - Domain name resolution, per-operation async state object architecture, completion-token async
- **`reactor`** - Unified event loop (Linux epoll readiness + io_uring completion + min-heap timer), coroutine I/O and cancellation model
- **`async_filter`** - Async pre/post filter chain framework
- **`byte_reader`** - Zero-copy byte-level protocol parsing cursor, with bounds checking and bit-level buffering
- **`load_balancer`** - Connection pool + round-robin load balancing
- **FTP** - FTP server and client
- **ICMP/SMTP** - ICMP and SMTP protocol operations
- **`arp` / `mac_address` / `ip_address` / `ports` / `url`** - Network programming utilities

### 🗄️ Database
- **`database_pool`** - Database connection reuse and management, with `warm_up()` / `active_count()` / `get_tb_connect_for()` timeout-aware acquisition
- **`sql_builder`** - Fluent builder for standard SQL statements, with **dialect-aware placeholders** (Generic `?` / PgSQL `$N` / Oracle `:N`) and **dialect-aware DDL** (AUTO_INCREMENT / SERIAL / IDENTITY auto-adaptation)
- **`sql_mapper<T>`** - Reflection-driven ORM SQL generator, auto-generates DDL/DML statements with dialect awareness
- **`repository<T, Connect>`** - Generic CRUD repository template (find_all / find_by_pk / find_where / find_page / insert / update / remove / count)
- **Multi-Database Support**:
  - MySQL Client
  - PostgreSQL Client
  - SQLite Client
  - Redis Client
- **Prepared Statements** - Prevention of SQL injection
- **Result Set Wrapper** - Unified result access interface
- **DB Property Annotations** - `PROP_PRIMARY_KEY` / `PROP_AUTO_INC` / `PROP_UNIQUE` / `PROP_INDEX` / `PROP_FOREIGN_KEY`, shared metadata between reflection system and ORM

### 📝 Logging
- **`log_sink`** - Extensible log output targets
- **`file_sink`** - Log file management and rotation
- **`log_formatter`** - Customizable log format
- **`logger`** - Thread-pool-driven async logger, supports `block`/`discard`/`overrun_oldest` overflow strategies, bounded ring buffer, auto drain scheduling

### 🔤 String Processing
- **Regular Expressions** - regex matching through `regex`/`match_result`/`regex_iterator`/`regex_token_iterator`
- **Unicode Support** - UTF conversion system, codepoint operation class `codepoint`, UTF-8 codepoint iterator `utf8_iterator` / `utf8_view`
- **`formatter`/`format`** - Type-safe formatted output, supports positional params `{0}` `{1}` and named params `format_named()`, see [format performance test records](benchmark/string/format/PERFORMANCE.md)
- **`string_view`** - Extensive use of string views for optimized operations

### ⚙️ System Interface
- **`process`** - Process creation and control
- **`pipe`** - Pipe creation and management
- **`dynamic_library`** - Runtime library loading
- **`console`** - Highly integrated terminal interaction
- **`cmdline`** - Process argument analysis and manipulation
- **`stacktrace`** - Exception debugging
- **`share_memory`** - Cross-process shared memory
- **`locale`** - Locale configuration and parsing
- **`sysinfo`** - Hardware and OS information
- **`environment`** - Environment variable manipulation
- **`system_signal_manager`** - System signal control
- **`system_event`** - System event management
- **`io_queue`** - Linux native async I/O submission/completion queue

### ⏰ Time Utilities
- **`steady_clock` / `system_clock`** - High-resolution clocks with multiple clock sources
- **`hardware_counter` / `tsc_counter`** - Calibrated raw hardware counters with per-architecture backends
- **`duration`** - Time span calculation
- **`date` / `time` / `datetime` / `timestamp`** - Calendar operations
- **`scoped_timer`** - Monotonic, noexcept execution time measurement for code blocks

### 🛠️ Utility Library
- **Literal Type Wrapper Classes** - Advanced encapsulation of literal types
- **`optional`** - Optional value handling
- **`variant`** - Type-safe union
- **`expected`** - Error state handling
- **`any`** - Type-erased container
- **`pair` / `tuple`** - Compile-time key-value pair / tuple
- **`color`** - RGB color operations
- **`scope_exit` / `scope_fail` / `scope_success`** - Scope guards
- **Numeric/Character Info** - Numeric and character type information retrieval
- **`ratio`** - Compile-time ratio calculation
- **`uuid`** - UUID v4/v7 generator
- **`compressed_pair`** - EBCO memory optimization

### 🔍 Reflection System
- **`NexusRsvp`** - Pre-compile code generator, scans `NEFORCE_REFLECT_*` markers to auto-generate type registration code, with incremental scanning
- **`registry`** - Global type reflection registry with name/type_id dual lookup, thread-safe registration, and dynamic signal-slot connection `connect_signal_to_slot()`
- **`meta_type`** - Runtime type metadata: base class list, property/function maps, constructor/clone factory, enum/container info, signal name list, dynamic property registration `add_property()`
- **`meta_property`** - Property reflection descriptor with annotation flags and change notification signal
- **`meta_function`** - Member/static function reflection descriptor with overload support, parameter hints, and runtime `invoke()` call
- **`meta_enum`** - Enum reflection: name↔value bidirectional lookup, entry iteration
- **`type_builder`** - Fluent API type builder: base class registration, property/function/signal registration, constructor/clone/container configuration
- **JSON Serializer** - Reflection-driven object↔JSON serialization/deserialization, recursive nested types and containers
- **Binary Serializer** - Big-endian format (Magic "NEBF" + type table + data segment), attribute-controlled serialization behavior
- **Type Identification** - Hash-based type_id via type_name specialization + compiler function signature, non-intrusive type registration
- **Reflection Macros** - `NEFORCE_REFLECT_OBJ` / `NEFORCE_REFLECT_PROP` / `NEFORCE_REFLECT_PROP_ATTR` / `NEFORCE_REFLECT_FUNC` / `NEFORCE_REFLECT_SIGNAL` / `NEFORCE_REFLECT_ENUM` / `NEFORCE_REFLECT_ENUM_VAL` in-class markers for NexusRsvp scanner recognition

### 🖥️ High-Performance Terminal UI Framework (TUI)

40-line full-frame render: ASCII 3.6 µs / CJK 12.6 µs / rich text 19.3 µs (240×40),
idle frame diff 5.3 µs with only 0.1–0.14 µs extra per changed line, layout hit 60 ns, single dirty cell 65 ns,
virtual_list 0.42 µs per visible row independent of data size,
worst-case combination about 0.047 ms/frame — roughly 350× headroom over 60 fps.

See [TUI performance test records](benchmark/tui/PERFORMANCE.md) for TUI rendering benchmarks.

- **`application`** - Application entry point, Builder pattern config (theme/FPS/title), drives event loop and animation timer
- **`reconciler`** - Declarative rendering engine, cell-level terminal frame diffing with incremental ANSI output, focus chain traversal, mouse hit-testing and scrollbar interaction
- **`screen`** - Terminal frame buffer, per-cell diffing to produce minimal ANSI escape sequences
- **`input_driver`** - Cross-platform terminal input driver, watches stdin and dispatches key/mouse/paste events
- **`input_parser`** - I/O-free input parsing state machine: ASCII/UTF-8, control keys, CSI/SS3, modifier sequences, Alt+char, SGR mouse and bracketed paste
- **`headless`** - Terminal-free driver: fixed size, frame output captured in memory, byte-level input injection; the base for snapshot tests and offscreen rendering
- **`log_view`** - Chat transcript: variable-height messages, streaming coalescing, bottom-follow and an "N new messages" hint
- **`composer`** - Input orchestration: multi-line editor + completion popup + hint line, with submit/newline/interrupt semantics
- **`tool_runner`** - Tool execution component: PTY/pipe child process + per-frame coalesced output + ring trimming + status write-back
- **`pty` / `process_watcher`** - Pseudo-terminal wrapper and an async child-process watcher that falls back to pipes when no devpts is available
- **Clipboard / mouse selection** - OSC 52 writes and reads, `text_area` drag selection, `log_view` click-to-select-and-copy, `composer` up/down browsing of submitted history
- **`element`** - Immutable virtual element tree, 14+ node types, decorator chaining composition, full Flexbox + Gridbox layout
- **Theme roles** - 81 semantic color roles, six palettes (mist/sakura), user theme JSON, automatic light/dark from the terminal background
- **Motion primitives** - shared frame clock, shimmer sweep, smooth reveal, spinner frame sets
- **Rich text** - markdown tables, hanging quote indents, OSC-8 links, image placeholders, incremental streaming, `$…$` / `$$…$$` math
- **Syntax highlighting** - table-driven highlighter for 20 languages, code blocks colored by language
- **LaTeX** - TeX subset typeset as multi-line Unicode (fractions, roots, scripts, matrices, cases, operator limits)
- **Mermaid** - flowchart / sequence / state / class / ER / gitGraph / pie / mindmap / timeline / gantt / journey / quadrant / requirement subsets rendered as box-drawing art, automatically wired into markdown fences
- **Terminal protocols** - profile detection, OSC 11 background query, notifications (OSC 9/777/99/BEL), cursor shape, focus events, Kitty keyboard toggles
- **Image protocols** - PNG decoding (8-bit RGB/RGBA) plus Kitty / iTerm2 / Sixel encoders
- **Keyboard and focus** - Kitty `CSI-u` and modifyOtherKeys (press/repeat/release), window focus events, root key preview
- **Selection follow** - copy on drag release, selection translation after scrolling, `selection_text()`
- **`state<T>`** - Reactive state management, auto dirty-marking on write + strand-coalesced re-render scheduling

### 🧬 Type Traits & Concepts
- **Type Traits** - Comprehensive compile-time type judgments
- **Concept Constraints** - Concept set support
- **`check_type`** - Human-readable type names at runtime
- **CRTP Static Polymorphism** - Globally unified zero-overhead interface

### 💾 Memory Management
- **`shared_ptr`, `unique_ptr`, `weak_ptr`** - Smart pointer structures
- **`atomic<shared_ptr/weak_ptr>`** - Lock-free operations for atomic smart pointers
- **`memory_view`** - Safe memory access
- **Bit/Endian/Byte Stream Operations** - Memory state modification
- **Construction/Destruction Tools** - Object lifecycle management
- **`trace_allocator`** - Memory monitoring for debugging
- **`standard_allocator`** - Strategy-specialized allocators based on compiler features
- **`memory_pool` / `pool_allocator`** - High-performance memory pool: zero block-header spans + size classes + thread-local caches, with large objects mapped directly from the OS; see [memory pool performance test records](benchmark/memory/PERFORMANCE.md)

#### Allocator Model

- Library containers (`basic_string`, `vector`, etc.) allocate through the C runtime by default: `standard_allocator` never routes to the pool on its own
- Opt into the pool per container with `pool_allocator` (e.g. `vector<int, pool_allocator<int>>`), which is the pool's only allocator entry
- Enable `NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE` explicitly and link every C++ module that passes ownership across modules against `NexusForceMemoryPoolOverrideStatic` to make the whole process use the global memory pool; the default allocator then reaches the pool through the replaced global `operator new` / `delete`

### 📦 Compression
- **lz4 Compression** - `lz4_compressor` high-speed data compression/decompression
- **zlib Compression** - `zlib_compressor` multi-strategy general-purpose data compression/decompression
- **Brotli Compression** - HTTP `compress_filter` `br` content-encoding via vcpkg Brotli, with gzip/deflate fallback

### 🔌 Plugin System
- **Dynamic Plugin Management** - `plugin_manager` runtime plugin loading and unloading
- **Plugin Interface** - Standardized plugin development

### ❗ Exception Handling
- **Exception Pointer** - `exception_ptr` cross-thread exception propagation
- **Termination Handling** - Multi-state program termination methods and corresponding callbacks
- **Exception/Error Code System** - Custom exception and error code system
- **Breakpoint Handling** - Debug breakpoint triggering and handling
- **Crash Dump** - `crash_dump` crash capture: minidump (`.dmp`) on Windows, ELF core (`.core`) on Linux / FreeBSD x86-64 and AArch64

### 📐 Algorithm Library
- **Standard Algorithms** - Range iteration algorithms based on iterator system
- **Parallel Algorithms** - Parallel execution policies
- **Numeric Algorithms** - Numerical computation and accumulation
- **Heap Algorithms** - Heap operations and priority queues
- **Range Operations** - Ranges library support
- **Chain Query (C++20)** - `ranges::from(container)` builds a LINQ / Stream style lazy chain, e.g. `ranges::from(container).filter(...).transform(...).take(...).to_vector()`, see [chain query example](examples/iterator/query_example.cpp)
- **Hash Algorithms** - Multiple hash function implementations

### 📊 Math Library
- **Mathematical Constants** - Common mathematical constants
- **Mathematical Functions** - Transcendental functions and numerical computation
- **Random Number Generation** - LC, Mersenne Twister, PCG, xoroshiro, bit-width adapter and hardware noise algorithms
- **Random Distributions** - uniform, Bernoulli, normal, exponential, log-uniform and Poisson distributions, engines satisfy the standard UniformRandomBitGenerator concept
- **128-bit Math** - 128-bit signed/unsigned numeric operations `int128_t` / `uint128_t`

> AI Agent: Please read [AI Agent documentation](docs/ai/README.md) for a quick index and analysis of NexusForce component solutions

---

## 🔧 Build Guide

### 📋 Prerequisites

| Type                              | Dependency                                                          | Version Requirement |
|-----------------------------------|---------------------------------------------------------------------|---------------------|
| 🔨 Build Tool                     | [CMake](https://cmake.org/)                                         | 3.21                |
| 📦 Package Manager                | [vcpkg](https://github.com/microsoft/vcpkg)                         | Latest              |
| 🎨 Code Formatter                 | [clang-format](https://clang.llvm.org/docs/ClangFormat.html)        | 19.0                |
| 🔍 Static Analyzer                | [clang-tidy](https://clang.llvm.org/extra/clang-tidy/)              | 19.0                |
| 📦 Optional Dependencies (vcpkg)  | [libpq](https://www.postgresql.org/)                                | 16.0                |
|                                   | [libmysql](https://www.mysql.com/)                                  | 8.0                 |
|                                   | [sqlite3](https://sqlite.org/index.html)                            | 3.0                 |
|                                   | [sqlcipher](https://www.zetetic.net/sqlcipher/)                     | 4.0                 |
|                                   | [hiredis](https://redis.ac.cn/docs/latest/develop/clients/hiredis/) | 1.3.0               |
|                                   | [lz4](https://lz4.org/)                                             | 1.10.0              |
|                                   | [zlib](https://www.zlib.net/)                                       | 1.3.0               |
|                                   | [Brotli](https://github.com/google/brotli)                          | 1.2.0               |
|                                   | [icu](https://icu.unicode.org/)                                     | 78.0                |
|                                   | [GTest](https://google.github.io/googletest/)                       | 1.17.0              |
|                                   | [benchmark](https://github.com/google/benchmark/)                   | 1.9.0               |

### 🏗️ Build Steps

Ensure that you have correctly installed and configured the prerequisites before building.

> 💡 You can modify the configuration items in `config.json` (build options) and `vcpkg.json` (package management configuration) in the project root directory for personalized builds.
>
> In actual testing, on Linux, vcpkg requires libtirpc-dev libraries to build libmysql, libpq requires bison, flex, and autoconf libraries, and these libraries are not installed by default by the package manager.
> If you need corresponding dependencies, you can install them in advance using the package manager to prevent cmake build failures.
>
> If every optional dependency switch in `config.json` and the tests/benchmarks are disabled, CMake does not select a vcpkg toolchain and no local vcpkg installation is required.

### ⚙️ config.json Options

`config.json` in the project root is the authoritative source of build options,
Every key is read during configure and turned into a CMake cache variable.

| Group | Key | Value | Behavior | Cache variable |
|---|---|---|---|---|
| General | `standard` | `14` / `17` / `20` | C++ standard used for every target; unsupported values are ignored and C++20 is used | `CMAKE_CXX_STANDARD` |
| General | `vcpkg.windows` / `vcpkg.linux` | path | vcpkg root, used to locate `vcpkg.cmake` | `CMAKE_TOOLCHAIN_FILE` |
| General | `graphviz.windows` / `graphviz.linux` | path | Graphviz root used by Doxygen | `NEXUSFORCE_GRAPHVIZ_ROOT` |
| Dependency | `dependency.postgresql.switch` | `true` / `false` | build the PostgreSQL driver | `NEXUSFORCE_ENABLE_POSTGRESQL` |
| Dependency | `dependency.mysql.switch` | `true` / `false` | build the MySQL driver | `NEXUSFORCE_ENABLE_MYSQL` |
| Dependency | `dependency.sqlite3.switch` | `true` / `false` | build the SQLite3 driver | `NEXUSFORCE_ENABLE_SQLITE3` |
| Dependency | `dependency.sqlite3.cipher` | `true` / `false` | compile SQLCipher encryption | `NEXUSFORCE_USING_SQLCIPHER` |
| Dependency | `dependency.hiredis.switch` | `true` / `false` | build the Redis client | `NEXUSFORCE_ENABLE_REDIS` |
| Dependency | `dependency.zlib.switch` | `true` / `false` | build the zlib codec | `NEXUSFORCE_ENABLE_ZLIB` |
| Dependency | `dependency.brotli.switch` | `true` / `false` | build HTTP Brotli compression support | `NEXUSFORCE_ENABLE_BROTLI` |
| Dependency | `dependency.lz4.switch` | `true` / `false` | build the LZ4 codec | `NEXUSFORCE_ENABLE_LZ4` |
| Dependency | `dependency.zstd.switch` | `true` / `false` | build the Zstandard codec | `NEXUSFORCE_ENABLE_ZSTD` |
| Dependency | `dependency.icu.switch` | `true` / `false` | build the ICU4C locale backend | `NEXUSFORCE_ENABLE_ICU` |
| Feature | `feature.locale` | `true` / `false` | build the locale component; `false` also forces ICU off | `NEXUSFORCE_ENABLE_LOCALE` |
| Feature | `feature.memory-pool-global-override` | `true` / `false` | replace the process wide `operator new` / `delete` with the memory pool | `NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE` |
| Build | `build.tests` | `true` / `false` | build unit tests (GTest) | `NEXUSFORCE_BUILD_TESTS` |
| Build | `build.examples` | `true` / `false` | build example programs | `NEXUSFORCE_BUILD_EXAMPLES` |
| Build | `build.benchmarks` | `true` / `false` | build Google Benchmark suites | `NEXUSFORCE_BUILD_BENCHMARKS` |
| Build | `build.docs` | `true` / `false` | build Doxygen documentation | `NEXUSFORCE_BUILD_DOCS` |
| ISA | `isa.<arch>.level` | see [ISA](#ISA) | SIMD level of the target architecture; unsupported levels fall back automatically | `NEXUSFORCE_SIMD_LEVEL` |
| ISA | `isa.<arch>.extensions.aes-ni` / `pclmul` / `vaes` / `intel-tsx` | `true` / `false` | x86_64 crypto extensions; `vaes` implies AVX2 code generation | `NEXUSFORCE_USING_AES_NI` / `_PCLMUL` / `_VAES` / `_INTEL_TSX` |
| ISA | `isa.<arch>.extensions.aes` | `true` / `false` | aarch64 crypto extensions | `NEXUSFORCE_USING_AES_ARM` |
| ISA | `isa.<arch>.vector-bytes` | `0` = auto, or a byte count | pin the SVE / RVV vector width | `NEXUSFORCE_VECTOR_BYTES` |

### ISA

| Architecture  | `level`  | Compiler flags                                          | Detected macros                    | Backend                       |
|---------------|----------|---------------------------------------------------------|------------------------------------|-------------------------------|
| x86_64        | `AUTO`   | `-march=native`                                         | whatever the build host provides    | `arch/x86`                    |
| x86_64        | `BASELINE` | —                                                     | `SSE2`                             | `arch/x86` (SSE2 only)        |
| x86_64        | `SSE2`   | `-msse2`                                                | `SSE2`                             | `arch/x86` (SSE2 only)        |
| x86_64        | `AVX`    | `-mavx`                                                 | `SSE2` · `SSSE3` · `SSE4.1` · `AVX` | `arch/x86` (+ AVX)           |
| x86_64        | `AVX2`   | `-mavx2`                                                | above + `AVX2`                     | `arch/x86` (+ AVX2)           |
| x86_64        | `AVX512` | `-mavx512f -mavx512cd -mavx512bw -mavx512dq`             | above + `AVX512F`                  | `arch/x86` (+ AVX-512)        |
| aarch64       | `AUTO`   | —                                                       | `NEON`                             | `arch/arm`                    |
| aarch64       | `BASELINE` | —                                                     | `NEON`                             | `arch/arm`                    |
| aarch64       | `SVE`    | `-march=armv8.2-a+sve`                                  | `NEON` + `SVE`                     | `arch/arm` + SVE memory kernels |
| aarch64       | `SVE2`   | `-march=armv8.2-a+sve2`                                 | `NEON` + `SVE` + `SVE2`            | same as `SVE`                 |
| riscv64       | `AUTO`   | —                                                       | —                                  | `scalar`                      |
| riscv64       | `BASELINE` | —                                                     | —                                  | `scalar`                      |
| riscv64       | `RVV`    | `-march=rv64gcv_zihintpause`                            | `RVV` (RVV 1.0 intrinsics)         | `arch/riscv`                  |
| loongarch64   | `AUTO`   | —                                                       | —                                  | `scalar`                      |
| loongarch64   | `BASELINE` | —                                                     | —                                  | `scalar`                      |
| loongarch64   | `LSX`    | `-mlsx`                                                 | `LSX`                              | `arch/loongarch`              |
| loongarch64   | `LASX`   | `-mlasx`                                                | `LSX` + `LASX`                     | `arch/loongarch` (+ 256-bit)  |

AES-GCM follows the same ISA matrix: AES-NI + PCLMUL on x86_64 (VAES when enabled), ARMv8 Crypto Extensions on aarch64, and a constant-time scalar implementation on every other target.

#### 🪟 Windows

```bash
# Clone the latest release
git clone --depth 1 https://github.com/aurora250/NexusForce.git
cd NexusForce

# Create build directory
mkdir build && cd build

# Configure build options
cmake .. -G "Visual Studio 17 2022" -A x64

# Build
cmake --build . --config Release

# Install to system directory
cmake --install . --config Release

# Or use the script for quick installation, see install_nexusforce.py comments for more parameters
python ./scripts/install_nexusforce.py --release
```

#### 🐧 Ubuntu (Linux)

```bash
# Clone the latest release
git clone --depth 1 https://github.com/aurora250/NexusForce.git
cd NexusForce

# Create build directory
mkdir build && cd build

# Configure build options
cmake ..

# Build
make -j$(nproc)

# Install to system directory
sudo make install

# Or use the script for quick installation, see install_nexusforce.py comments for more parameters
python ./scripts/install_nexusforce.py --release
```

### 🔗 Using NexusForce in Your Project

After installation, use `find_package` in your CMake project to bring in NexusForce,
and use the provided configuration functions to complete compiler options, reflection scanning, and runtime deployment.

#### Basic Linking

```cmake
cmake_minimum_required(VERSION 3.21)
project(my_app)

find_package(NexusForce REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE NexusForce::NexusForce)
nexusforce_compiler_options(my_app)
```

#### Reflection Code Generation (NexusRsvp)

If your code uses reflection macros such as `NEFORCE_REFLECT_OBJ`, integrate NexusRsvp pre-compile scanning with a single `nexusforce_reflect_scan()` call:

```cmake
# Scan headers in src/ directory, auto-generate reflection registration code and inject into target
nexusforce_reflect_scan(
    TARGET  my_app
    HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/src
)
```

Parameter description:

| Parameter  | Required | Description                                                                            |
|------------|----------|----------------------------------------------------------------------------------------|
| `TARGET`   | Yes      | The target to inject generated code into                                               |
| `HEADERS`  | Yes      | Directory of headers to scan                                                           |
| `OUTPUT`   | No       | Generated file path, default `${CMAKE_CURRENT_BINARY_DIR}/_nexusrsvp_gen_<target>.cpp` |
| `EXCLUDES` | No       | Path fragments to exclude (passed to NexusRsvp `-e` option)                            |
| `DEPENDS`  | No       | Additional CMake-level dependency files                                                |

#### Runtime DLL Deployment

Windows has no RPATH: the loader looks for a DLL only in the directory of the module that loads it, in the system directories and on `PATH`. Therefore:

- The install packages every third-party dependency of NexusForce.dll (ICU, zlib, Brotli, lz4, hiredis, sqlcipher, libmysql, LIBPQ, ...) into `<prefix>/bin`, so the installed `NexusRsvp.exe` runs from any working directory and `nexusforce_reflect_scan()` needs no further setup.
- Your own executables need those DLLs as well; use `nexusforce_deploy_runtime()` to copy them next to the target:

```cmake
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE NexusForce::NexusForce)
nexusforce_deploy_runtime(my_app)
```

It copies `NexusForce.dll` for the target's configuration (`NexusForced.dll` for Debug) and the remaining third-party dependencies from `<prefix>/bin`; it is a no-op on Linux. Adding `<prefix>/bin` to `PATH` is an alternative when the call is not used.

---

## 🚀 Quick Start

Before you begin, ensure you have completed the installation steps in the Build Guide.

For details, see [Quickly Build Common Features with NexusForce!](QUICK_START.md)

---

## ❓ FAQ

For project positioning, design philosophy, feature selection guidance, etc., please see [Q&A](Q&A.md).

---

## 📚 Documentation

For complete API documentation, please visit the [NexusForce Documentation Website](https://nexusforce.org.cn)

---

## ⚖️ License

This project is licensed under the [MIT + NO CLAUDE License (MITNC-1.0)](LICENSE)

Copyright notices and full license texts for the third-party code included in,
and the libraries linked into, this project are in
[THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES.md). Ship that file with any binary
distribution: the MITNC-1.0 License alone does not cover the attribution requirements
of the ported code and linked libraries.

---

## 📝 Changelog

For detailed update records, please see [CHANGELOG](CHANGELOG.md)

---

## 👥 Contributors

Thanks to all the developers who have contributed to this project! See [CONTRIBUTORS](CONTRIBUTORS.md) for the full list.

---

## 📌 TODO

For TODO items, see TODO comments within the code.
