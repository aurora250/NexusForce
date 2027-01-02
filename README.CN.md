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

> 🌐 **语言** / **Language**  
> 通过其他语言阅读: [English](README.md)

---

## 📑 目录

- [项目简介](#-项目简介)
- [支持环境](#-支持环境)
- [工程质量](#-工程质量)
- [标准合规](#-标准合规)
- [特性](#-特性)
- [编译指南](#-编译指南)
- [快速开始](#-快速开始)
- [常见问题](#-常见问题)
- [文档](#-文档)
- [协议](#-协议)
- [更新日志](#-更新日志)
- [贡献者](#-贡献者)
- [TODO](#-todo)

---

## 📖 项目简介

本项目旨在建立**功能健全、风格统一、可读性强、社区共建、跨平台兼容**的工业级现代 C++ 开发库。通过清晰的架构设计、规范的代码实现、丰富的设计模式应用，
为项目开发提供实用的工具集，同时也为学习者提供理解底层原理的实践载体，建立从学习到生产的连接点。

v1.0.0 开始承诺：**次版本号更新保持 API 兼容，主版本号更新包含不兼容变更**

---

## 🖥️ 支持环境

所有支持组合均为 **64 位**，支持 **C++14 / 17 / 20**。

> 建议使用 C++17 及以上获得最佳的性能体验；使用 C++ 20 体验 NexusForce 高度集成的高性能协程架构。

| 操作系统    | MSVC           | Clang                               | GCC                                 |
|-------------|----------------|-------------------------------------|-------------------------------------|
| **Windows** | x86_64 · ARM64 | x86_64 · ARM64                      | —                                   |
| **Linux**   | —              | x86_64 · ARM64 · RISC-V · LoongArch | x86_64 · ARM64 · RISC-V · LoongArch |
| **macOS**   | —              | x86_64 · ARM64                      | —                                   |
| **FreeBSD** | —              | x86_64 · ARM64                      | x86_64 · ARM64                      |

### 组合清单

| #  | 操作系统 | 编译器 | 架构      | Target Triple                   | 支持等级 |
|----|----------|--------|-----------|---------------------------------|----------|
| 1  | Windows  | MSVC   | x86_64    | `x86_64-pc-windows-msvc`        | Tier 1   |
| 2  | Windows  | MSVC   | ARM64     | `aarch64-pc-windows-msvc`       | Tier 1   |
| 3  | Windows  | Clang  | x86_64    | `x86_64-pc-windows-msvc`        | Tier 1   |
| 4  | Windows  | Clang  | ARM64     | `aarch64-pc-windows-msvc`       | Tier 1   |
| 5  | Linux    | Clang  | x86_64    | `x86_64-unknown-linux-gnu`      | Tier 1   |
| 6  | Linux    | Clang  | ARM64     | `aarch64-unknown-linux-gnu`     | Tier 1   |
| 7  | Linux    | Clang  | RISC-V    | `riscv64-unknown-linux-gnu`     | Tier 1   |
| 8  | Linux    | Clang  | LoongArch | `loongarch64-unknown-linux-gnu` | Tier 1   |
| 9  | Linux    | GCC    | x86_64    | `x86_64-unknown-linux-gnu`      | Tier 1   |
| 10 | Linux    | GCC    | ARM64     | `aarch64-unknown-linux-gnu`     | Tier 1   |
| 11 | Linux    | GCC    | RISC-V    | `riscv64-unknown-linux-gnu`     | Tier 1   |
| 12 | Linux    | GCC    | LoongArch | `loongarch64-unknown-linux-gnu` | Tier 1   |
| 13 | macOS    | Clang  | ARM64     | `arm64-apple-darwin25.5`        | Tier 1   |
| 14 | macOS    | Clang  | x86_64    | `x86_64-apple-darwin25.5`       | Tier 1   |
| 15 | FreeBSD  | Clang  | x86_64    | `x86_64-unknown-freebsd`        | Tier 2   |
| 16 | FreeBSD  | Clang  | ARM64     | `aarch64-unknown-freebsd`       | Tier 2   |
| 17 | FreeBSD  | GCC    | x86_64    | `x86_64-unknown-freebsd`        | Tier 2   |
| 18 | FreeBSD  | GCC    | ARM64     | `aarch64-unknown-freebsd`       | Tier 2   |

> ¹ Windows 上 Clang 指 **ClangCL**。
> 
> ² RISC-V / LoongArch 需 GCC ≥ 13 或 Clang ≥ 17；FreeBSD GCC 建议 ≥ 13。
> 
> ³ FreeBSD 的 Clang 链接 libc++，GCC 链接 libstdc++，ABI 不通用，不要在同一进程中混用二者的二进制。

### 支持等级

| 等级   | 含义       |
|--------|------------|
| Tier 1 | CI 保证    |
| Tier 2 | 发布前验证 |
| Tier 3 | 自行编译   |

> 本库欢迎开发者进行更多环境的兼容性开发，欢迎您进行贡献。

---

## ✨ 工程质量

NexusForce 遵循现代 C++ 工程最佳实践，通过多层次自动化检查确保代码健壮性与可读性。

| 指标                         | 状态         | 说明                                     |
|------------------------------|--------------|------------------------------------------|
| 📊 **代码规模**              | 61万+ 行     | 源码与头文件 28万+ 行，测试代码 30万+ 行，形式化验证 3万+ 行 |
| 🔒 **CodeQL 安全分析**       | **0 漏洞**   | 全规则集                                 |
| 🔍 **Clang-Tidy 静态检查**   | **零警告**   | 全规则集                                 |
| 🎨 **Clang-Format 代码风格** | **强制统一** | 配置严格，格式统一                       |
| 💧 **valgrind 内存检查**     | **0 泄漏**   | 全量测试                                 |
| 🧪 **Sanitizer 检查**        | **已接入**   | ASan / UBSan / TSan 独立 CI 矩阵         |
| 🧬 **变异测试与分支覆盖**        | **基线衡量**   | 模块特化的基线评价，覆盖绝大多数代码路径与逻辑缺陷         |

> [`.clang-tidy`](.clang-tidy) 包含约 60 项显式豁免，[`.clang-format`](.clang-format) 包含多项风格定制，[`baseline.yaml`](baseline.yaml) 包含具体变异测试与分支覆盖基线。
> 每一项均针对底层系统编程的固有需求，遵循"默认严格，按需放开"原则。

---

## 📡 标准合规

NexusForce 的核心组件按相关国际标准与行业规范实现，以提供可预测的行为与互操作性。以下为关键组件与规范的映射。

> NexusForce 采用 **FIPS-aligned self-validation**
> 
> NexusForce 不宣称 FIPS 140-3 验证、CAVP/ACVP 验证、CMVP 验证、FIPS mode、FIPS Inside 状态、FIPS TLS/SP 800-52r2 合规或任何 FIPS 认证

### 🌐 网络协议与互联网标准

| 组件                  | 遵循标准                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 | 说明                                                                                                                                                                            |
|-----------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **HTTP 与 WebSocket** | [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html) / [RFC 9112](https://www.rfc-editor.org/rfc/rfc9112.html) (HTTP/1.1), [RFC 7540](https://www.rfc-editor.org/rfc/rfc7540.html) / [RFC 7541](https://www.rfc-editor.org/rfc/rfc7541.html) (HTTP/2, HPACK), [RFC 6265](https://www.rfc-editor.org/rfc/rfc6265.html) (Cookie), [RFC 6455](https://www.rfc-editor.org/rfc/rfc6455.html) / [RFC 7692](https://www.rfc-editor.org/rfc/rfc7692.html) (WebSocket, permessage-deflate), [RFC 6066](https://www.rfc-editor.org/rfc/rfc6066.html) (SNI), [W3C Fetch CORS](https://fetch.spec.whatwg.org/#http-cors-protocol) | HTTP/1.1 语义与路由、HTTP/2 帧层与 HPACK 头部压缩、Range 请求、响应压缩、CONNECT 隧道、Cookie 与 CSRF、CORS 跨域策略、WebSocket 升级/帧协议/permessage-deflate 压缩、SNI 多证书 |
| **DNS 客户端**        | [RFC 1034](https://www.rfc-editor.org/rfc/rfc1034.html), [RFC 1035](https://www.rfc-editor.org/rfc/rfc1035.html), [RFC 2181](https://www.rfc-editor.org/rfc/rfc2181.html), [RFC 6891](https://www.rfc-editor.org/rfc/rfc6891.html), [RFC 3596](https://www.rfc-editor.org/rfc/rfc3596.html), [RFC 2782](https://www.rfc-editor.org/rfc/rfc2782.html)                                                                                                                                                                                                                                                                     | DNS 协议客户端，A/AAAA/MX/SRV/PTR 记录查询、UDP/TCP 传输自动切换与 TTL 缓存管理                                                                                                 |
| **ICMP 协议**         | [RFC 792](https://www.rfc-editor.org/rfc/rfc792.html) (STD 5), [RFC 1122](https://www.rfc-editor.org/rfc/rfc1122.html), [RFC 4884](https://www.rfc-editor.org/rfc/rfc4884.html), [IANA ICMP 参数注册表](https://www.iana.org/assignments/icmp-parameters/icmp-parameters.xhtml)                                                                                                                                                                                                                                                                                                                                          | Ping (Echo Request/Reply) 与 Traceroute (Time Exceeded) 网络诊断，含 RFC 1071 校验和算法                                                                                        |
| **SMTP 协议**         | [RFC 5321](https://www.rfc-editor.org/rfc/rfc5321.html) (STD 10), [RFC 5322](https://www.rfc-editor.org/rfc/rfc5322.html), [RFC 3207](https://www.rfc-editor.org/rfc/rfc3207.html) (STARTTLS), [RFC 8314](https://www.rfc-editor.org/rfc/rfc8314.html) (隐式 TLS), [RFC 4954](https://www.rfc-editor.org/rfc/rfc4954.html) (AUTH), [RFC 2045–2047](https://www.rfc-editor.org/rfc/rfc2045.html) (MIME)                                                                                                                                                                                                                   | 邮件传输与消息格式，支持 PLAIN/LOGIN 认证、STARTTLS/隐式 TLS 加密及 MIME 多部分消息                                                                                             |
| **MAC 地址**          | [IEEE 802-2014](https://standards.ieee.org/ieee/802/3714/), [IEEE 802.3-2022](https://standards.ieee.org/ieee/802.3/10422/), [RFC 7042](https://www.rfc-editor.org/rfc/rfc7042.html)                                                                                                                                                                                                                                                                                                                                                                                                                                     | 48 位 EUI-48 地址解析与格式化，支持单播/多播/本地管理地址识别与标准十六进制表示                                                                                                 |
| **URL 解析与编码**    | [RFC 3986](https://www.rfc-editor.org/rfc/rfc3986), [RFC 3987](https://www.rfc-editor.org/rfc/rfc3987), [WHATWG URL](https://url.spec.whatwg.org/)                                                                                                                                                                                                                                                                                                                                                                                                                                                                       | URI 通用语法、百分号编码及国际化资源标识符                                                                                                                                      |
| **网络端口定义**      | [IANA 端口号注册表](https://www.iana.org/assignments/service-names-port-numbers/), [RFC 6335](https://www.rfc-editor.org/rfc/rfc6335)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                    | 知名端口分配                                                                                                                                                                    |
| **UUID 生成**         | [RFC 4122](https://www.rfc-editor.org/rfc/rfc4122), [RFC 9562](https://www.rfc-editor.org/rfc/rfc9562)                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                   | UUID v4（随机）与 v7（时间有序）生成规范                                                                                                                                        |

### 📁 配置文件格式

| 组件              | 遵循标准                                                                                                                                                                                                                 | 说明                                                                                  |
|-------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------|
| **JSON RFC 8259** | [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259), [ECMA-404:2017](https://ecma-international.org/publications-and-standards/standards/ecma-404/)                                                                       | JSON 六种值类型、UTF-8 编码、IEEE 754-2019 双精度数字与字符串转义序列                 |
| **TOML 1.0.0**    | [TOML v1.0.0](https://toml.io/en/v1.0.0)                                                                                                                                                                                 | 包含日期时间格式遵循 [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339) / ISO 8601    |
| **YAML 1.2**      | [YAML 1.2.2](https://yaml.org/spec/1.2.2/), [RFC 8259](https://www.rfc-editor.org/rfc/rfc8259.html), [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339.html), [IEEE 754-2019](https://standards.ieee.org/ieee/754/6210/) | YAML 1.2 是 JSON 严格超集，支持八种核心值类型、五种字符串标量样式、锚点别名与标签系统 |
| **SQL**           | [ISO/IEC 9075](https://www.iso.org/standard/16663.html) (SQL-92 及后续版本)                                                                                                                                              | 生成符合 ANSI SQL 与支持数据库方言的语句                                              |

### 🔐 密码学与安全算法

| 组件                       | 遵循标准                                                                                                                                   | 说明                                                                                                                                                                |
|----------------------------|--------------------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **AES-256 加密**           | [NIST FIPS 197](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf), [ISO/IEC 18033-3](https://www.iso.org/standard/54531.html) | 高级加密标准，支持 ECB/CBC/GCM 模式（[NIST SP 800-38A](https://csrc.nist.gov/pubs/sp/800/38/a/final) / [SP 800-38D](https://csrc.nist.gov/pubs/sp/800/38/d/final)） |
| **AES-128/192/256-GCM**    | [NIST FIPS 197](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf), [NIST SP 800-38D](https://csrc.nist.gov/pubs/sp/800/38/d/final) | 面向 TLS 记录的 AEAD；x86_64 使用 AES-NI + PCLMUL，aarch64 使用 ARMv8 Crypto Extensions，其余架构使用常数时间标量实现 |
| **ChaCha20-Poly1305 AEAD** | [IETF RFC 8439](https://www.rfc-editor.org/rfc/rfc8439.html)                                                                               | ChaCha20 流密码 + Poly1305 认证器，AEAD 认证加密，支持关联数据（AAD）                                                                                               |
| **SHA-256 哈希**           | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf), [RFC 6234](https://www.rfc-editor.org/rfc/rfc6234)          | 安全哈希算法（SHA-2 家族），256 位输出                                                                                                                              |
| **SHA-384 哈希**           | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf), [RFC 6234](https://www.rfc-editor.org/rfc/rfc6234)          | 安全哈希算法（SHA-2 家族），384 位输出，供 TLS 1.2/1.3 套件使用                                                                                                     |
| **SHA-512 哈希**           | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf), [RFC 6234](https://www.rfc-editor.org/rfc/rfc6234)          | 安全哈希算法（SHA-2 家族），512 位输出，面向 64 位平台                                                                                                              |
| **BLAKE2b / BLAKE2s**      | [IETF RFC 7693](https://www.rfc-editor.org/rfc/rfc7693.html)                                                                               | 可变长度输出（1-64 / 1-32 字节），支持密钥化，12 / 10 轮                                                                                                            |
| **BLAKE3**                 | [BLAKE3 规范](https://github.com/BLAKE3-team/BLAKE3-specs/blob/master/blake3.pdf)                                                          | Merkle 树哈希、可扩展输出、密钥化与密钥派生模式，AVX2 八路并行压缩                                                                                                 |
| **HKDF**                   | [IETF RFC 5869](https://www.rfc-editor.org/rfc/rfc5869.html)                                                                               | 基于 HMAC-SHA256 / SHA-384 / SHA-512 的提取-扩展密钥派生                                                                                                            |
| **RSA**                    | [IETF RFC 8017](https://www.rfc-editor.org/rfc/rfc8017.html)                                                                               | RSASSA-PKCS1-v1_5 / RSASSA-PSS 签名验签、CRT 加速与 RSA blinding、PKCS#1 / PKCS#8 解析、Miller-Rabin 密钥生成                                                       |
| **ECDSA / ECDH**           | [SEC 2](https://www.secg.org/sec2-v2.pdf), [IETF RFC 6979](https://www.rfc-editor.org/rfc/rfc6979.html)                                    | P-256 / P-384 / P-521、RFC 6979 确定性 ECDSA、ECDH 共享密钥与压缩点解析                                                                                              |
| **Ed25519 / X25519**       | [IETF RFC 8032](https://www.rfc-editor.org/rfc/rfc8032.html), [IETF RFC 7748](https://www.rfc-editor.org/rfc/rfc7748.html)                 | 爱德华兹曲线签名与蒙哥马利曲线密钥交换                                                                                                                              |
| **X.509**                  | [IETF RFC 5280](https://www.rfc-editor.org/rfc/rfc5280.html), [IETF RFC 6125](https://www.rfc-editor.org/rfc/rfc6125.html)                 | 证书解析、SAN/CN 主机名校验、证书链验证与系统根证书                                                                                                                 |
| **ASN.1 DER / PEM**        | [ITU-T X.690](https://www.itu.int/rec/T-REC-X.690), [IETF RFC 7468](https://www.rfc-editor.org/rfc/rfc7468.html)                           | 严格 DER 读写（context 标签、深度/长度上限）与 PEM 编解码                                                                                                           |
| **bcrypt**                 | [Provos & Mazières (1999)](https://www.usenix.org/legacy/events/usenix99/provos/provos_html/)                                              | 自适应口令哈希，`$2b$` 格式，cost 4-31，常数时间校验                                                                                                                |
| **SHA-1 哈希**             | [NIST FIPS 180-4](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.180-4.pdf) (历史兼容)                                                   | ⚠️ 已标注安全警告（[SHAttered](https://shattered.io/) 碰撞攻击）                                                                                                    |
| **MD5 哈希**               | [RFC 1321](https://www.rfc-editor.org/rfc/rfc1321) (历史兼容)                                                                              | ⚠️ 已标注安全警告，仅用于非安全校验场景                                                                                                                             |
| **百分号编码**             | [RFC 3986 §2.1](https://www.rfc-editor.org/rfc/rfc3986.html#section-2.1), [WHATWG URL](https://url.spec.whatwg.org/)                       | URI 分量百分号编码与 `application/x-www-form-urlencoded`（空格转 `+`）变体                                                                                          |
| **Base32 编码**            | [RFC 4648 §6](https://www.rfc-editor.org/rfc/rfc4648.html#section-6), [RFC 4648 §7](https://www.rfc-editor.org/rfc/rfc4648.html#section-7) | 标准与 base32hex 编解码，大小写不敏感且兼容省略填充                                                                                                                 |
| **Base64 编码**            | [RFC 4648 §4](https://www.rfc-editor.org/rfc/rfc4648.html#section-4), [RFC 4648 §5](https://www.rfc-editor.org/rfc/rfc4648.html#section-5) | 标准与 URL 安全 Base64 编解码，严格填充规则与非法字符检测                                                                                                           |

### 🔤 字符编码与国际化

| 组件                        | 遵循标准                                                                                                                                                                                                                         | 说明                                               |
|-----------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|----------------------------------------------------|
| **UTF-8 / UTF-16 / UTF-32** | [Unicode 15.1.0](https://unicode.org/versions/Unicode15.1.0/), [ISO/IEC 10646](https://www.iso.org/standard/76835.html), [RFC 3629](https://www.rfc-editor.org/rfc/rfc3629) / [RFC 2781](https://www.rfc-editor.org/rfc/rfc2781) | Unicode 码点操作、规范化与编码转换，含无效序列检测 |
| **Unicode 码点处理**        | [Unicode 15.1.0](https://unicode.org/versions/Unicode15.1.0/) §2.4, §2.13                                                                                                                                                        | 代理对处理、BOM 检测与替换字符 (U+FFFD) 规则       |
| **字节大小单位**            | [IEC 80000-13:2008](https://www.iso.org/standard/31898.html), [IEEE 1541-2021](https://standards.ieee.org/ieee/1541/10790/), [BIPM SI Brochure (9th Ed.)](https://www.bipm.org/en/publications/si-brochure)                      | 二进制前缀 (KiB/MiB/GiB) 与十进制前缀 (kB/MB/GB)   |

### 📐 数据结构与算法

| 组件           | 遵循标准 / 学术文献                                                                                                                                                                                      | 说明                                                                                          |
|----------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------|
| **堆算法**     | [ISO/IEC 14882:2020](https://www.iso.org/standard/79358.html) §25.8.6                                                                                                                                    | 复杂度保证与 Floyd 堆调整优化 ([Algorithm 245](https://dl.acm.org/doi/10.1145/512274.512284)) |
| **红黑树**     | [Guibas & Sedgewick (1978)](https://doi.org/10.1109/SFCS.1978.3)                                                                                                                                         | 自平衡二叉搜索树经典实现，O(log n) 复杂度保证                                                 |
| **莱昂纳多堆** | [Dijkstra (1981) EWD796a](https://www.cs.utexas.edu/~EWD/transcriptions/EWD07xx/EWD796a.html)                                                                                                            | 自适应排序算法，最优时间复杂度 O(n)                                                           |
| **内省排序**   | [Musser (1997)](https://doi.org/10.1002/(SICI)1097-024X(199708)27:8<983::AID-SPE117>3.0.CO;2-%23)                                                                                                        | 混合快速/堆/插入排序，C++ 标准库 sort 默认算法                                                |
| **非加密哈希** | [FNV-1a 草案](https://datatracker.ietf.org/doc/html/draft-eastlake-fnv-17), [MurmurHash3](https://github.com/aappleby/smhasher/wiki/MurmurHash3)                                                         | 高性能哈希表与布隆过滤器专用                                                                  |
| **布隆过滤器** | [Bloom (1970)](https://doi.org/10.1145/362686.362692), [Broder & Mitzenmacher (2004)](https://doi.org/10.1080/15427951.2004.10129096), [Kirsch & Mitzenmacher (2006)](https://doi.org/10.1002/rsa.20208) | 双哈希优化的概率性集合成员查询结构，O(k) 插入/查询，支持最优参数 (m, k) 推导与误报率估算      |

### ⚙️ 系统、并发与命令行

| 组件           | 遵循标准                                                                                                                                                                          | 说明                                                       |
|----------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|------------------------------------------------------------|
| **原子内存序** | [ISO/IEC 14882:2020](https://www.iso.org/standard/79358.html) §31.4                                                                                                               | C++ 内存模型，含硬件屏障等价与 Intel TSX HLE 支持          |
| **命令行解析** | [POSIX.1-2017 (IEEE 1003.1)](https://pubs.opengroup.org/onlinepubs/9699919799/) 第12章, [GNU getopt_long](https://man7.org/linux/man-pages/man3/getopt.3.html)                    | 支持短选项组合、长选项、`--` 分隔符与可选值                |
| **日期与时间** | [ISO 8601-1:2019](https://www.iso.org/standard/70907.html), [RFC 3339](https://www.rfc-editor.org/rfc/rfc3339), [POSIX 时间戳](https://pubs.opengroup.org/onlinepubs/9699919799/) | 公历计算、儒略日转换与 Unix 纪元处理                       |

### 🎨 图形、色彩与数学

| 组件               | 遵循标准                                                                                                                          | 说明                                              |
|--------------------|-----------------------------------------------------------------------------------------------------------------------------------|---------------------------------------------------|
| **RGB 颜色模型**   | [W3C CSS Color Level 4](https://www.w3.org/TR/css-color-4/), [Compositing Level 1](https://www.w3.org/TR/compositing-1/)          | 直通 Alpha 合成、十六进制格式与 ANSI 256 色调色板 |
| **灰度转换**       | [ITU-R BT.709](https://www.itu.int/rec/R-REC-BT.709/) / [IEC 61966-2-1 (sRGB)](https://webstore.iec.ch/publication/6169)          | 人眼感知加权（0.299R + 0.587G + 0.114B）          |
| **数学函数与常量** | [IEEE 754-2019](https://standards.ieee.org/ieee/754/6210/), [ISO/IEC 10967 (LIA)](https://www.iso.org/standard/24417.html)        | 三角函数归约、牛顿迭代法与机器精度容差            |
| **随机数生成**     | [ISO/IEC 18031:2011](https://www.iso.org/standard/54945.html), [NIST SP 800-90A](https://csrc.nist.gov/pubs/sp/800/90/a/r1/final)| 梅森旋转 (MT19937) 与操作系统熵源 |

> 所有涉及上述标准的组 (group)，均在其注释中标注了具体的标准章节号与官方链接，开发者可随时溯源验证。

---

## 🚀 特性

### 🔄 并发与异步 (Async)
- **`thread_pool`** - 基于 NUMA 感知任务窃取与多策略定制的高性能线程池，性能测试详见 [线程池性能测试记录](benchmark/async/thread_pool/PERFORMANCE.md)
- **`reactor`** - 异步 I/O 执行上下文，支持 readiness/completion 双后端，统一事件循环、定时器与取消模型
- **`cancellation_slot`** - 可中断的协程 I/O
- **`heap_timer`** - 最小堆定时器
- **`stream`** - 完成契约接口，每次 `async_read_some` / `async_write_some` 恰好一次完成，`read_into` 支持注册缓冲零拷贝读
- **`async_read()` / `async_write()`** - 协程组合器，持续读写直到填满或写完，并提供 scatter-gather 与 `dynamic_buffer` 重载
- **`thread_pool_executor`** - 将 `thread_pool::submit_task()` 适配为标准 executor 接口
- **`generator`/`task`** - 协程原语和任务生成器
- **`fiber`** - 有栈协程原语 `context` / `virtual_stack_allocator` / `task`
- **`connection`/`signal`/`signal_base`** - 观察者模式的信号槽，`signal_base` 提供类型擦除基类支持反射驱动的动态连接
- **`call_once`** - 基于FUTEX的多线程单次调用实现
- **异步取消** - `cancellation_source`/`cancellation_signal`/`cancellation_slot`/`cancellation_state`，取消沿任务链自动继承
- **同步原语** - 互斥锁 `mutex`、读写锁 `shared_mutex`、信号量 `semaphore`/`atomic_semaphore`、线程屏障 `barrier`与闩锁 `latch`
- **原子操作** - 原子类型 `atomic`、原子FUTEX `atomic_futex`、全局原子操作函数体系
- **多策略线程** - 通用线程 `thread`、携带取消槽的作用域线程 `scope_thread`、手动开启的惰性线程 `lazy_thread`
- **基本异步模型** - `async` 及其配套的 `future`/`promise`/`packaged_task` 结构
- **危险指针** - 无锁数据结构的内存管理 `hazard_ptr`/`hazard_pointer_domain`

### 📦 容器 (Container)
- **标准容器** - `array`/`vector`/`list`/`deque`/`map`/`set`/`unordered_map`/`unordered_set`/`sparse_map`/`sparse_set`/`flat_unordered_map`/`flat_unordered_set` 等
- **`rb_tree`** - 自平衡二叉搜索树，性能测试详见 [红黑树性能测试记录](benchmark/container/rb_tree/PERFORMANCE.md)
- **`hashtable`** - 链地址法哈希表
- **`flat_hashtable`** - 高性能 SwissTable 开放寻址平坦哈希表，H2 预过滤 + SIMD 批量探测，性能测试详见 [平坦哈希表性能测试记录](benchmark/container/hashtable/PERFORMANCE.md)
- **`bloom_filter`** - 概率性数据结构
- **`lru_cache`/`ttl_cache`** - 基于最近最少使用/过期时间的缓存策略
- **`buffer_chain`** - 零拷贝链式缓冲区，支持 writev 聚合输出
- **`sparse_vector`** - 基于排序扁平数组的关联容器，O(log n) 二分查找，O(1) 缓存友好迭代
- **`bitmap`/`bitset`** - 高效位操作容器

### 🔐 加密与安全 (Encrypt)
- **`AES256`** - 高级加密标准实现
- **`AES_GCM`** - AES-128/192/256-GCM，x86_64 AES-NI/PCLMUL、aarch64 ARMv8 Crypto Extensions 与常数时间标量路径
- **`ChaCha20Poly1305`** - ChaCha20-Poly1305 AEAD 认证加密，支持 AAD
- **`RSA`** - PKCS#1 v1.5 / PSS 签名，CRT + blinding，密钥生成
- **`EC`** - P-256/384/521 ECDSA（RFC 6979）与 ECDH
- **`Ed25519`/`X25519`** - 爱德华兹签名与蒙哥马利密钥交换
- **`X509`** - 证书解析、主机名匹配与证书链验证
- **`Bigint`** - 常数时间 Montgomery 模运算

### 🧮 哈希 (Hash)
- **`hash`/`hash_combine`** - 面向容器的哈希函数对象、组合工具与可哈希性 traits
- **`FNV-1a`/`DJB2`/`MurmurHash3`/`XXH32`/`XXH64`/`XXH3`/`wyhash`/`CityHash64`** - 非加密哈希算法
- **`SHA1`/`SHA256`/`SHA384`/`SHA512`** - 密码学摘要
- **`BLAKE2b`/`BLAKE2s`** - RFC 7693 BLAKE2，可变长度输出与密钥化哈希
- **`BLAKE3`** - Merkle 树哈希，支持 XOF、密钥化与密钥派生；AVX2 八路分块压缩
- **`MD5`** - 消息摘要算法（历史兼容，仅限非安全场景）

### 🔑 密钥派生 (KDF)
- **`HKDF`/`HKDF_SHA384`/`HKDF_SHA512`** - RFC 5869 提取-扩展密钥派生
- **`bcrypt`** - 自适应口令哈希，`$2b$` 输出与常数时间校验

### 🔤 编码 (Encoding)
- **`percent`** - RFC 3986 百分号编码与 form-urlencoded 变体
- **`base32`** - RFC 4648 标准与 base32hex 编解码
- **`base64`** - 二进制与文本互转，支持标准与 URL 安全变体

### 📁 文件系统 (File)
- **路径/文件操作** - 路径/文件系统操作 `path`/`path_tree`/`file`/`file_async`/`file_diff`/`file_locker`/`file_mapper`
- **`file_async`** - 基于 `reactor` 与 I/O 队列的协程异步文件 I/O
- **`file_watcher`** - 实时文件系统变更监控
- **配置文件解析** - JSON/TOML/YAML/INI/ENV 值系统、格式解析与流式构建
- **`temp_file`** - 安全的临时文件管理

### 🌐 高性能网络库 (Network)

HTTP/1.1 530.1k QPS、HTTP/2 1.018M QPS / 3.89 GiB/s、64 KiB 大响应 7.39 GiB/s、
WebSocket 流水线 910k messages/s、gRPC 流式 918k messages/s、TLS 1.3 keep-alive 338.0k QPS、
反向代理 158k–175k QPS、同进程 direct-backend 达直连 99.3%。
覆盖 HTTP/1.1、HTTP/2、WebSocket、gRPC、TLS 与反向代理六类真实协议路径的端到端实测。

HTTP/HTTPS/WS/WSS/gRPC 性能测试详见 [HTTP/HTTPS 性能测试记录](benchmark/network/http/PERFORMANCE.md)

- **HTTP/1.1 服务器** - 完整协议实现：`http_server` / `http_router` / `http_filter` 中间件链
- **HTTP/2 支持** - 帧层与 HPACK 头部压缩（RFC 7540/7541），10 种帧类型，流状态机，流量控制，TLS+ALPN 协商
- **Radix Tree 路由** - 基于压缩前缀树的 O(k) 路由匹配，支持静态路径、:param 参数、* 通配符、正则回退
- **HTTP 高级特性** - Range 请求、gzip/deflate/br 响应压缩、`.br`/`.gz` 预压缩静态资源、Chunked 分块传输、CONNECT 隧道
- **`multipart_parser` / `chunked_reader`** - 多部分表单解析与分块传输读取
- **会话管理** - 可插拔 session_store（内存/Redis），CSRF Double-Submit Cookie 防护，Session Fixation 防护
- **安全中间件** - `csrf_filter` CSRF 防护、`http_security` 安全响应头、`http_cache` HTTP 缓存策略
- **WebSocket** - RFC 6455/7692 全双工通信 `websocket_session` / `websocket_server`，事件驱动零线程模式
- **WebSocket 压缩** - permessage-deflate（RFC 7692），窗口比特位协商与上下文接管控制
- **HTTP 客户端** - `http_client` scheme 感知模式（https 自动 SSL），请求/响应处理，连接复用 + 重试退避
- **TCP/UDP 套接字** - 高性能网络通信 `tcp_socket` / `udp_socket`，提供无上下文参数的协程操作
- **SSL/TLS** - 加密网络传输 `ssl_context` / `ssl_stream`，SNI 多证书管理 `sni_manager`，ALPN 协议协商
- **`dns_resolver`** - 域名解析，per-operation 异步状态对象架构，completion-token 异步 API
- **`reactor`** - 统一事件循环（Linux epoll readiness + io_uring completion + min-heap 定时器），协程 I/O 与取消模型
- **`async_filter`** - 异步 pre/post 过滤链框架
- **`load_balancer`** - 连接池 + 轮询负载均衡
- **FTP** - FTP 服务器与客户端
- **ICMP/SMTP** - ICMP 和 SMTP 协议操作
- **`arp`/`mac_address`/`ip_address`/`ports`/`url`** - 网络编程工具

### 🗄️ 数据库 (DB)
- **`database_pool`** - 数据库连接复用与管理，支持 `warm_up()` 预热 / `active_count()` 活跃查询 / `get_tb_connect_for()` 自定义超时
- **`sql_builder`** - 标准 SQL 语句流式构建，支持**方言感知占位符**（Generic `?` / PgSQL `$N` / Oracle `:N`）和**方言感知 DDL**（AUTO_INCREMENT / SERIAL / IDENTITY 自动适配）
- **`sql_mapper<T>`** - 反射驱动 ORM SQL 生成器，自动生成 DDL/DML 语句，支持方言感知
- **`repository<T, Connect>`** - 泛型 CRUD 仓库模板（find_all / find_by_pk / find_where / find_page / insert / update / remove / count）
- **多数据库支持**:
  - MySQL 客户端
  - PostgreSQL 客户端
  - SQLite 客户端
  - Redis 客户端
- **预处理语句** - 防止 SQL 注入
- **结果集封装** - 统一结果访问接口
- **DB 属性注解** - `PROP_PRIMARY_KEY` / `PROP_AUTO_INC` / `PROP_UNIQUE` / `PROP_INDEX` / `PROP_FOREIGN_KEY`，反射系统与 ORM 共享元数据

### 📝 日志系统 (Logging)
- **`log_sink`** - 可扩展的日志输出目标
- **`file_sink`** - 日志文件管理与轮转
- **`log_formatter`** - 自定义日志格式
- **`logger`** - 线程池驱动的异步日志，支持 `block`/`discard`/`overrun_oldest` 三种溢出策略，有界环形队列、自动 drain 调度

### 🔤 字符串处理 (String)
- **正则表达式** - 正则匹配 `regex`/`match_result`/`regex_iterator`/`regex_token_iterator`
- **Unicode 支持** - UTF 转换系统、码点操作类 `codepoint`、UTF-8 码点迭代器 `utf8_iterator` / `utf8_view`
- **`formatter`/`format`** - 高性能的类型安全格式化输出，支持位置参数 `{0}` `{1}` 和命名参数 `format_named()`，性能测试详见 [格式化性能测试记录](benchmark/string/format/PERFORMANCE.md)
- **`string_view`** - 大量使用字符串视图优化操作

### ⚙️ 系统接口 (System)
- **`process`** - 进程创建与控制
- **`pipe`** - 管道创建与管理
- **`dynamic_library`** - 运行时库加载
- **`console`** - 高集成度的终端交互
- **`cmdline`** - 进程参数分析与操作
- **`stacktrace`** - 异常调试
- **`share_memory`** - 跨进程共享内存
- **`locale`** - 本地化设置与解析
- **`sysinfo`** - 硬件与 OS 信息
- **`environment`** - 环境变量操作
- **`system_signal_manager`** - 系统信号控制
- **`system_event`** - 系统事件管理
- **`io_queue`** - Linux 异步 I/O 队列

### ⏰ 时间处理 (Time)
- **`steady_clock` / `system_clock`** - 多种时钟源高精度时钟
- **`hardware_counter` / `tsc_counter`** - 校准后的硬件计数器
- **`duration`** - 时间跨度计算
- **`date` / `time` / `datetime` / `timestamp`** - 日历操作
- **`scoped_timer`** - 基于单调时钟、无异常的作用域执行时间测量

### 🛠️ 工具库 (Utility)
- **字面类型包装类** - 字面类型的高级封装
- **`optional`** - 可选值处理
- **`variant`** - 类型安全联合体
- **`expected`** - 错误状态处理
- **`any`** - 类型擦除容器
- **`pair`/`tuple`** - 编译期键值对/元组
- **`color`** - RGB 颜色操作
- **`scope_exit` / `scope_fail` / `scope_success`** - 作用域守卫
- **数值/字符信息** - 数值/字符类型信息获取
- **`ratio`** - 编译期比率计算
- **`uuid`** - UUID v4/v7 生成器
- **`compressed_pair`** - EBCO内存优化

### 🔍 反射系统 (Reflection)
- **`NexusRsvp`** - 预编译代码生成器，扫描 `NEFORCE_REFLECT_*` 标记自动生成类型注册代码，支持增量扫描
- **`registry`** - 全局类型反射注册表，支持名称/type_id 双重查找、线程安全注册、动态信号槽连接 `connect_signal_to_slot()`
- **`meta_type`** - 运行时类型元数据：基类列表、属性/函数映射、构造/克隆工厂、枚举/容器信息、信号名称列表、动态属性注册 `add_property()`
- **`meta_property`** - 属性反射描述符，支持注解标志、变更通知信号
- **`meta_function`** - 成员函数/静态函数反射描述符，支持重载、参数提示与运行时 `invoke()` 调用
- **`meta_enum`** - 枚举反射：名称↔值双向查找、条目遍历
- **`type_builder`** - 链式API 类型构建器：基类注册、属性/函数/信号注册、构造/克隆/容器配置
- **JSON 序列化器** - 反射驱动的对象↔JSON 序列化与反序列化，递归处理嵌套类型与容器
- **二进制序列化器** - 大端格式（Magic "NEBF" + 类型表 + 数据段），属性注解控制序列化行为
- **类型识别** - 基于 type_name 特化 + 编译器函数签名的 hash-based type_id，非侵入式类型注册
- **反射宏** - `NEFORCE_REFLECT_OBJ` / `NEFORCE_REFLECT_PROP` / `NEFORCE_REFLECT_PROP_ATTR` / `NEFORCE_REFLECT_FUNC` / `NEFORCE_REFLECT_SIGNAL` / `NEFORCE_REFLECT_ENUM` / `NEFORCE_REFLECT_ENUM_VAL` 类体内标记，供 NexusRsvp 扫描器识别

### 🖥️ 高性能终端UI框架 (TUI)

40 行全帧渲染 ASCII 3.6 µs / CJK 12.6 µs / 富文本 19.3 µs（240×40），
帧差量空闲 5.3 µs、单行变化仅多 0.1–0.14 µs，布局命中 60 ns、单点脏 65 ns，
virtual_list 每可见行 0.42 µs 且与数据量无关，
最重组合约 0.047 ms/帧，相对 60 fps 有约 350 倍余量。

TUI 渲染性能测试详见 [TUI 性能测试记录](benchmark/tui/PERFORMANCE.md)

- **`application`** - 应用入口，Builder 模式配置（主题/FPS/标题），驱动事件循环与动画计时器
- **`reconciler`** - 声明式渲染引擎，Cell 级终端帧差分与增量 ANSI 输出，焦点链遍历，鼠标命中测试与滚动条交互
- **`screen`** - 终端帧缓冲，逐 Cell 差分生成最小 ANSI 转义序列
- **`input_driver`** - 跨平台终端输入驱动，监听 stdin 并分发按键/鼠标/粘贴事件
- **`input_parser`** - 无 I/O 的输入解析状态机，识别 ASCII/UTF-8、控制键、CSI/SS3、带修饰键序列、Alt+字符、SGR 鼠标与括号粘贴
- **`headless`** - 无终端驱动：固定尺寸、帧输出回收到内存、字节级输入注入，作为快照测试与离屏渲染底座
- **`log_view`** - 对话记录：变高消息、流式合并、贴底跟随与「N 条新消息」提示
- **`composer`** - 输入编排：多行编辑器 + 补全弹层 + 提示行，提交/换行/中断语义
- **`tool_runner`** - 工具执行组件：PTY/管道子进程 + 逐帧合并输出 + 环形裁剪 + 状态回写
- **`pty` / `process_watcher`** - 伪终端封装与异步子进程监视器
- **剪贴板 / 鼠标选择** - OSC 52 写入与读取，`text_area` 拖拽选区、`log_view` 点击选中复制、`composer` 单行上下键浏览提交历史
- **`element`** - 不可变虚拟元素树，14+ 节点类型，装饰器链式组合，完整 Flexbox + Gridbox 网格布局
- **主题角色** - 81 个语义颜色角色 + 六套调色板（雾蓝/樱）+ 用户主题 JSON + 按终端背景自动明暗
- **动效原语** - 共享帧时钟、扫光（shimmer）、平滑揭示（reveal）、旋转动画帧集
- **富文本** - Markdown 表格/引用悬挂缩进/链接 OSC-8/图片占位、流式增量渲染、`$…$` 与 `$$…$$` 数学公式
- **语法高亮** - 20 种语言的表驱动高亮，代码块按语言自动着色
- **LaTeX** - TeX 子集排版为多行 Unicode（分数/根式/上下标/矩阵/cases/大运算符上下限）
- **Mermaid** - flowchart / sequence / state / class / ER / gitGraph / pie / mindmap / timeline / gantt / journey / quadrant / requirement 子集渲染为框线字符图，Markdown 围栏自动接入
- **终端协议** - 终端画像探测、OSC 11 背景查询、通知（OSC 9/777/99/BEL）、光标形状、焦点事件、Kitty 键盘开关
- **图像协议** - PNG 解码（8 位 RGB/RGBA）与 Kitty / iTerm2 / Sixel 编码
- **键盘与焦点** - Kitty `CSI-u` 与 modifyOtherKeys 解析（含按下/重复/释放）、窗口焦点事件、根组件按键预览
- **选区跟随** - 拖选即复制、滚动后选区平移、`selection_text()` 取文本
- **`state<T>`** - 响应式状态管理，写操作自动脏标记 + strand 合并调度重渲染

### 🧬 类型与特性 (TypeInfo)
- **类型萃取** - 完备的编译期类型判断
- **概念约束** - 概念集支持
- **`check_type`** - 运行时可读的类型名
- **CRTP 静态多态** - 全局统一的零开销接口

### 💾 内存管理 (Memory)
- **`shared_ptr`、`unique_ptr`、`weak_ptr`** - 智能指针结构
- **`atomic<shared_ptr/weak_ptr>`** - 原子智能指针无锁操作
- **`memory_view`** - 安全内存访问
- **位/端序/字节流操作** - 内存状态修改
- **构造/析构工具** - 对象生命周期管理
- **`trace_allocator` ** - 调试用内存监控
- **`standard_allocator`** - 基于编译器特性的策略特化分配器
- **`memory_pool` / `pool_allocator`** - 高性能内存池：零块头 span + 尺寸类 + 线程本地缓存，大对象直接映射操作系统内存，性能测试详见 [内存池性能测试记录](benchmark/memory/PERFORMANCE.md)
- **`byte_reader` / `byte_writer`** - 对称的字节读写，带边界检查、端序转换、字节视图与位级缓冲

#### 分配器模型

- 库容器（`basic_string`、`vector` 等）默认经 C 运行时分配：`standard_allocator` 不会自行路由到内存池
- 需要内存池时按容器显式使用 `pool_allocator`，它是内存池唯一的分配器入口
- 显式打开 `NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE` 并让每个会跨模块传递所有权的 C++ 模块链接 `NexusForceMemoryPoolOverrideStatic` 以使全进程使用全局内存池；此时默认分配器经被覆盖的全局 `operator new` / `delete` 进入内存池

### 📦 压缩 (Compress)
- **lz4 压缩** - `lz4_compressor` 高速数据压缩/解压
- **zlib 压缩** - `zlib_compressor` 多策略通用数据压缩/解压
- **Brotli 压缩** - HTTP `compress_filter` 通过 vcpkg Brotli 支持 `br`，并提供 gzip/deflate 回退

### 🔌 插件系统 (Plugin)
- **动态插件管理** - `plugin_manager` 运行时加载卸载插件
- **插件接口** - 标准化插件开发

### ❗ 异常处理 (Exception)
- **异常指针** - `exception_ptr` 跨线程异常传递
- **终止处理** - 多状态程序终止方式与对应回调
- **异常/错误码系统** - 自定义的异常与错误码体系
- **断点处理** - 调试断点触发与处理
- **崩溃转储** - `crash_dump` 崩溃捕获：Windows 写 minidump（`.dmp`），Linux / FreeBSD x86-64 与 AArch64 写 ELF core（`.core`）

### 📐 算法库 (Algorithm)
- **标准算法** - 基于迭代器系统的范围迭代算法
- **并行算法** - 并行执行策略
- **数值算法** - 数值计算与累加
- **堆算法** - 堆操作与优先级队列
- **范围操作** - ranges 支持
- **链式查询 (C++20)** - 由 `ranges::from(container)` 构造 LINQ / Stream 风格惰性链，例如 `ranges::from(container).filter(...).transform(...).take(...).to_vector()`，示例见 [链式查询示例](examples/iterator/query_example.cpp)
- **哈希算法** - 多种哈希函数实现

### 📊 数学库 (Math)
- **数学常量** - 常用数学常数
- **数学函数** - 超越函数与数值计算
- **随机数生成** - LC、梅森旋转、PCG、异或移位旋转、位宽适配与硬件噪声算法
- **随机数分布** - 均匀、伯努利、正态、指数、对数均匀与泊松分布，引擎符合标准库 UniformRandomBitGenerator 概念
- **128位数学计算** - 128位有符号/无符号数值操作 `int128_t` / `uint128_t`

> AI Agent 请阅读 [AI Agent 文档](docs/ai/README.md) 获取快速索引并分析 NexusForce 组件的方案

---

## 🔧 编译指南

### 📋 前置依赖

| 类型               | 依赖                                                                | 最低版本要求 |
|--------------------|---------------------------------------------------------------------|--------------|
| 🔨 构建工具        | [CMake](https://cmake.org/)                                         | 3.21         |
| 📦 包管理器        | [vcpkg](https://github.com/microsoft/vcpkg)                         | Latest       |
| 🎨 代码格式化      | [clang-format](https://clang.llvm.org/docs/ClangFormat.html)        | 19.0         |
| 🔍 静态分析        | [clang-tidy](https://clang.llvm.org/extra/clang-tidy/)              | 19.0         |
| 📦 可选依赖(vcpkg) | [libpq](https://www.postgresql.org/)                                | 16.0         |
|                    | [libmysql](https://www.mysql.com/)                                  | 8.0          |
|                    | [sqlite3](https://sqlite.org/index.html)                            | 3.0          |
|                    | [sqlcipher](https://www.zetetic.net/sqlcipher/)                     | 4.0          |
|                    | [hiredis](https://redis.ac.cn/docs/latest/develop/clients/hiredis/) | 1.3.0        |
|                    | [lz4](https://lz4.org/)                                             | 1.10.0       |
|                    | [zlib](https://www.zlib.net/)                                       | 1.3.0        |
|                    | [Brotli](https://github.com/google/brotli)                          | 1.2.0        |
|                    | [icu](https://icu.unicode.org/)                                     | 78.0         |
|                    | [GTest](https://google.github.io/googletest/)                       | 1.17.0       |
|                    | [benchmark](https://github.com/google/benchmark/)                   | 1.9.0        |

### 🏗️ 编译步骤

编译前确保您已经正确安装并配置了前置依赖。

> 💡 您可以在项目根目录的 `config.json` (编译项配置) 与 `vcpkg.json` (包管理配置) 中更改配置项以进行个性化编译
>
> 实测 linux 系统中，vcpkg 构建 libmysql 需要 libtirpc-dev 库，libpq 需要 bison、flex、autoconf 库，且这些库不会由系统包管理器默认安装。
> 如果您需要对应依赖，您可以通过系统包管理器提前安装以免 cmake 构建失败
>
> 如果关闭 `config.json` 中的所有可选依赖以及测试/基准，CMake 不会选择 vcpkg 工具链，无需本地安装 vcpkg。

### ⚙️ config.json

项目根目录的 `config.json` 是构建选项的权威来源，所有键在 configure 阶段读取并转为 CMake 缓存变量。

| 分组 | 键 | 取值 | 行为 | 缓存变量 |
|---|---|---|---|---|
| 通用 | `standard` | `14` / `17` / `20` | 所有目标使用的 C++ 标准；不支持的值会被忽略并按 C++20 构建 | `CMAKE_CXX_STANDARD` |
| 通用 | `vcpkg.windows` / `vcpkg.linux` | 路径 | vcpkg 根目录，用于定位 `vcpkg.cmake` | `CMAKE_TOOLCHAIN_FILE` |
| 通用 | `graphviz.windows` / `graphviz.linux` | 路径 | Doxygen 使用的 Graphviz 根目录 | `NEXUSFORCE_GRAPHVIZ_ROOT` |
| 依赖 | `dependency.postgresql.switch` | `true` / `false` | 是否构建 PostgreSQL 驱动 | `NEXUSFORCE_ENABLE_POSTGRESQL` |
| 依赖 | `dependency.mysql.switch` | `true` / `false` | 是否构建 MySQL 驱动 | `NEXUSFORCE_ENABLE_MYSQL` |
| 依赖 | `dependency.sqlite3.switch` | `true` / `false` | 是否构建 SQLite3 驱动 | `NEXUSFORCE_ENABLE_SQLITE3` |
| 依赖 | `dependency.sqlite3.cipher` | `true` / `false` | 是否编译 SQLCipher 加密 | `NEXUSFORCE_USING_SQLCIPHER` |
| 依赖 | `dependency.hiredis.switch` | `true` / `false` | 是否构建 Redis 客户端 | `NEXUSFORCE_ENABLE_REDIS` |
| 依赖 | `dependency.zlib.switch` | `true` / `false` | 是否构建 zlib 编解码 | `NEXUSFORCE_ENABLE_ZLIB` |
| 依赖 | `dependency.brotli.switch` | `true` / `false` | 是否构建 HTTP Brotli 压缩支持 | `NEXUSFORCE_ENABLE_BROTLI` |
| 依赖 | `dependency.lz4.switch` | `true` / `false` | 是否构建 LZ4 编解码 | `NEXUSFORCE_ENABLE_LZ4` |
| 依赖 | `dependency.zstd.switch` | `true` / `false` | 是否构建 Zstandard 编解码 | `NEXUSFORCE_ENABLE_ZSTD` |
| 依赖 | `dependency.icu.switch` | `true` / `false` | 是否构建 ICU4C 本地化后端 | `NEXUSFORCE_ENABLE_ICU` |
| 特性 | `feature.locale` | `true` / `false` | 是否构建本地化组件；为 `false` 时 ICU 同时被强制关闭 | `NEXUSFORCE_ENABLE_LOCALE` |
| 特性 | `feature.memory-pool-global-override` | `true` / `false` | 是否用内存池替换进程级 `new` / `delete` | `NEXUSFORCE_MEMORY_POOL_GLOBAL_OVERRIDE` |
| 构建 | `build.tests` | `true` / `false` | 是否构建单元测试 | `NEXUSFORCE_BUILD_TESTS` |
| 构建 | `build.examples` | `true` / `false` | 是否构建示例程序 | `NEXUSFORCE_BUILD_EXAMPLES` |
| 构建 | `build.benchmarks` | `true` / `false` | 是否构建 Google Benchmark 基准 | `NEXUSFORCE_BUILD_BENCHMARKS` |
| 构建 | `build.docs` | `true` / `false` | 是否构建 Doxygen 文档 | `NEXUSFORCE_BUILD_DOCS` |
| ISA | `isa.<arch>.level` | 见 [ISA](#ISA) | 目标架构的 SIMD 等级；工具链不支持时自动回退 | `NEXUSFORCE_SIMD_LEVEL` |
| ISA | `isa.<arch>.extensions.aes-ni` / `pclmul` / `vaes` / `intel-tsx` | `true` / `false` | x86_64 加密扩展；`vaes` 会隐含生成 AVX2 指令 | `NEXUSFORCE_USING_AES_NI` / `_PCLMUL` / `_VAES` / `_INTEL_TSX` |
| ISA | `isa.<arch>.extensions.aes` | `true` / `false` | aarch64 加密扩展 | `NEXUSFORCE_USING_AES_ARM` |
| ISA | `isa.<arch>.vector-bytes` | `0` 表示自动，或具体字节数 | 固定 SVE / RVV 向量位宽 | `NEXUSFORCE_VECTOR_BYTES` |

#### ISA

| arch          | `level`  | options                                                 | 检测到的宏                          | 后端                           |
|---------------|----------|----------------------------------------------------------|-------------------------------------|--------------------------------|
| x86_64        | `AUTO`   | `-march=native`                                          | 构建机实际支持的全部                 | `arch/x86`                     |
| x86_64        | `BASELINE` | —                                                      | `SSE2`                              | `arch/x86`（仅 SSE2）          |
| x86_64        | `SSE2`   | `-msse2`                                                 | `SSE2`                              | `arch/x86`（仅 SSE2）          |
| x86_64        | `AVX`    | `-mavx`                                                  | `SSE2` · `SSSE3` · `SSE4.1` · `AVX` | `arch/x86`（+ AVX）            |
| x86_64        | `AVX2`   | `-mavx2`                                                 | 上述 + `AVX2`                        | `arch/x86`（+ AVX2）           |
| x86_64        | `AVX512` | `-mavx512f -mavx512cd -mavx512bw -mavx512dq`              | 上述 + `AVX512F`                     | `arch/x86`（+ AVX-512）        |
| aarch64       | `AUTO`   | —                                                        | `NEON`                              | `arch/arm`                     |
| aarch64       | `BASELINE` | —                                                      | `NEON`                              | `arch/arm`                     |
| aarch64       | `SVE`    | `-march=armv8.2-a+sve`                                   | `NEON` + `SVE`                       | `arch/arm` + SVE 内存内核      |
| aarch64       | `SVE2`   | `-march=armv8.2-a+sve2`                                  | `NEON` + `SVE` + `SVE2`              | 同 `SVE`                        |
| riscv64       | `AUTO`   | —                                                        | —                                   | `scalar`                       |
| riscv64       | `BASELINE` | —                                                      | —                                   | `scalar`                       |
| riscv64       | `RVV`    | `-march=rv64gcv_zihintpause`                             | `RVV`（RVV 1.0 内建函数）             | `arch/riscv`                   |
| loongarch64   | `AUTO`   | —                                                        | —                                   | `scalar`                       |
| loongarch64   | `BASELINE` | —                                                      | —                                   | `scalar`                       |
| loongarch64   | `LSX`    | `-mlsx`                                                  | `LSX`                               | `arch/loongarch`               |
| loongarch64   | `LASX`   | `-mlasx`                                                 | `LSX` + `LASX`                       | `arch/loongarch`（+ 256 位）   |

AES-GCM 遵循同一 ISA 矩阵：x86_64 使用 AES-NI + PCLMUL（启用 VAES 时使用 VAES），aarch64 使用 ARMv8 Crypto Extensions，其余目标使用常数时间标量实现。

> 工具链不支持所请求的等级时构建会自动回退

#### 🪟 Windows

```bash
# 克隆最新发布版
git clone --depth 1 https://github.com/aurora250/NexusForce.git
cd NexusForce

# 创建构建目录
mkdir build && cd build

# 编译选项配置
cmake .. -G "Visual Studio 17 2022" -A x64

# 编译
cmake --build . --config Release

# 安装到系统目录
cmake --install . --config Release

# 或使用脚本快速安装，更多参数参见install_nexusforce.py注释
python ./scripts/install_nexusforce.py --release
```

#### 🐧 Ubuntu (Linux)

```bash
# 克隆最新发布版
git clone --depth 1 https://github.com/aurora250/NexusForce.git
cd NexusForce

# 创建构建目录
mkdir build && cd build

# 编译选项配置
cmake ..

# 编译
make -j$(nproc)

# 安装到系统目录
sudo make install

# 或使用脚本快速安装，更多参数参见install_nexusforce.py注释
python ./scripts/install_nexusforce.py --release
```

### 🔗 在你的项目中使用 NexusForce

安装完成后，在你的 CMake 项目中通过 `find_package` 引入 NexusForce，并使用提供的配置函数完成编译选项、反射扫描和运行时部署。

#### 基础链接

```cmake
cmake_minimum_required(VERSION 3.21)
project(my_app)

find_package(NexusForce REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE NexusForce::NexusForce)
nexusforce_compiler_options(my_app)
```

#### 反射代码生成（NexusRsvp）

如果你的代码中使用了 `NEFORCE_REFLECT_OBJ` 等反射标记宏，通过 `nexusforce_reflect_scan()` 一键集成 NexusRsvp 预编译扫描：

```cmake
# 扫描 src/ 目录下的头文件，自动生成反射注册代码并注入到目标
nexusforce_reflect_scan(
    TARGET  my_app
    HEADERS ${CMAKE_CURRENT_SOURCE_DIR}/src
)
```

参数说明：

| 参数       | 必填 | 说明                                                                         |
|------------|------|------------------------------------------------------------------------------|
| `TARGET`   | 是   | 要注入生成代码的目标                                                         |
| `HEADERS`  | 是   | 要扫描的头文件目录                                                           |
| `OUTPUT`   | 否   | 生成文件路径，默认 `${CMAKE_CURRENT_BINARY_DIR}/_nexusrsvp_gen_<target>.cpp` |
| `EXCLUDES` | 否   | 排除的路径片段（传递给 NexusRsvp 的 `-e` 选项）                              |
| `DEPENDS`  | 否   | 额外的 CMake 级依赖文件                                                      |

#### 运行时 DLL 部署

Windows 没有 RPATH，加载器只会从**加载方模块自身所在目录**、系统目录与 `PATH` 中查找 DLL。因此：

- 安装时会把 NexusForce.dll 的全部第三方依赖（ICU、zlib、Brotli、lz4、hiredis、sqlcipher、libmysql、LIBPQ 等）一并打包进 `<prefix>/bin`，安装后的 `NexusRsvp.exe` 在任意工作目录下都能直接运行，`nexusforce_reflect_scan()` 无需额外处理。
- 你自己的可执行文件同样需要这些 DLL 才能启动，用 `nexusforce_deploy_runtime()` 把它们复制到目标构建目录：

```cmake
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE NexusForce::NexusForce)
nexusforce_deploy_runtime(my_app)
```

该函数按目标配置复制 `NexusForce.dll`（Debug 为 `NexusForced.dll`），再从 `<prefix>/bin` 复制其余第三方依赖；Linux 上为空操作。若未调用，也可以把 `<prefix>/bin` 加入 `PATH`。

---

## 🚀 快速开始

在开始之前，请确保已完成编译指南中的安装步骤。

具体参见 [使用 NexusForce 快速构建常见功能！](QUICK_START.md)

---

## ❓ 常见问题

关于 NexusForce 的定位、设计理念、功能选型等，参见 [Q&A](Q&A.md)。

---

## 📚 文档

完整 API 文档参见 [NexusForce API 文档](https://nexusforce.org.cn)。

---

## ⚖️ 协议

本项目基于 [MIT + NO CLAUDE 许可协议（MITNC-1.0）](LICENSE) 发布。

本项目包含的第三方代码与链接依赖的版权声明与许可证全文，参见 [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES.md)。
分发二进制形式时请随附该文件：MITNC-1.0 协议本身不覆盖移植代码与链接库的署名要求。

---

## 📝 更新日志

详细更新记录参见 [CHANGELOG](CHANGELOG.md)。

---

## 👥 贡献者

感谢所有为本项目做出贡献的开发者！参见 [CONTRIBUTORS](CONTRIBUTORS.md)。

---

## 📌 TODO

TODO 条例参见代码内的 TODO 注释
