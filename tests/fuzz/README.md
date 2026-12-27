# HTTP / DNS / SMTP / TLS / DTLS libFuzzer

本目录提供 HTTP、DNS、SMTP、TLS、DTLS 与 X.509 解析器的 libFuzzer 目标源码。

> libFuzzer 是 Clang 专属功能

`tests/fuzz/CMakeLists.txt` 提供的选项：

| 选项 | 默认值 | 说明 |
| --- | --- | --- |
| `NEXUSFORCE_BUILD_FUZZERS` | `OFF` | 是否构建 fuzzer 目标 |
| `NEXUSFORCE_FUZZ_SANITIZERS` | Windows: `fuzzer`；其他: `fuzzer,address,undefined` | 传给 `-fsanitize` 的列表 |

## 运行

```bash
# 单目标运行
./build-fuzz/tests/fuzz/fuzz_http_header tests/fuzz/corpus/header -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_dns_message tests/fuzz/corpus/dns_message -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_dns_response tests/fuzz/corpus/dns_response -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_smtp_mime tests/fuzz/corpus/smtp_mime -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_smtp_policy tests/fuzz/corpus/smtp_policy -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_smtp_security tests/fuzz/corpus/smtp_security -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_tls_extensions tests/fuzz/corpus/tls_extensions -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_tls_record tests/fuzz/corpus/tls_record -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_dtls_record tests/fuzz/corpus/dtls_record -max_total_time=60
./build-fuzz/tests/fuzz/fuzz_x509_parse tests/fuzz/corpus/x509_parse -max_total_time=60

# 固定输入
./build-fuzz/tests/fuzz/fuzz_http_hpack -runs=1 tests/fuzz/corpus/hpack

# 崩溃时保存到指定目录
./build-fuzz/tests/fuzz/fuzz_http_websocket -artifact_prefix=artifacts/ -max_total_time=300
```

为每个目标维护 `tests/fuzz/corpus/<target>/` 作为回归语料，目录不存在时先创建：

```bash
mkdir -p tests/fuzz/corpus/{header,chunked,hpack,websocket,grpc,dns_message,dns_response,smtp_mime,smtp_policy,smtp_security,tls_extensions,tls_record,dtls_record,x509_parse}
```

## DNS 语料分类与生成

- `tests/fuzz/corpus/dns_message/`：`fuzz_dns_message` 的持久化种子，覆盖 DNS 查询（含 EDNS Padding）、
  A、CNAME、CAA、SVCB/HTTPS（含根目标与压缩目标）、RRSIG（含签名名恰在 RDATA 末尾结束）、
  NSEC/NSEC3、EDNS 选项响应，以及名称越过 RDATA 边界的畸形回归种子，用于
  `dns_message::parse` → `serialize` → 再解析路径。**应提交**。
- `tests/fuzz/corpus/dns_response/`：`fuzz_dns_response` 的持久化种子，保存同名响应种子（含上述
  合法与畸形回归种子），用于解析器专用 `dns_resolver::parse_response`。**应提交**。
- 生成脚本：`python tests/resource/gen_corpus_dns.py`，可确定性重建 31 个种子（`dns_message/`
  16 个，`dns_response/` 15 个）；脚本仅使用 Python 标准库构造全部字节，不依赖外部数据。
  `dns_message` 的纯查询只放在第一个目标；响应种子在两个目标下各保留一份，便于独立运行。
- 畸形回归种子 `svcb_unterminated_target.bin`、`https_unterminated_target.bin`、
  `rrsig_truncated_signer.bin`、`sig_truncated_signer.bin` 在 RDATA 末尾后附 `0x00`，覆盖
  SVCB/HTTPS 目标名与 SIG/RRSIG 签名名越过 RDATA 边界的拒绝路径。
- **不提交的临时产物**：libFuzzer 运行生成的 `crash-*`、`leak-*`、`timeout-*`、`oom-*`、
  `slow-unit-*`、`artifact_prefix` 目录、`*.profraw`/`*.profdata`，以及按哈希命名的新语料条目。
  新条目应先用于复现和转化为回归测试；确认为稳定基线后再手工加入上述种子目录。
- HTTP/SMTP 目标同理：生成脚本产出的是持久化种子；fuzzer 运行期自动追加的哈希文件默认视为临时数据。

## TLS / DTLS / X.509 语料分类与生成

- `tests/fuzz/corpus/tls_extensions/`：`fuzz_tls_extensions` 的持久化种子，覆盖 SNI、ALPN、支持组、签名算法、OCSP、证书机构与 OID 过滤扩展。
- `tests/fuzz/corpus/tls_record/`：`fuzz_tls_record` 的持久化种子，用于 TLS 1.2/1.3 记录层 seal/open 与异常记录路径。
- `tests/fuzz/corpus/dtls_record/`：`fuzz_dtls_record` 的持久化种子，覆盖 DTLS 1.2/1.3 记录头、记录层、重放窗口、握手重组、ACK 与 KeyUpdate。
- `tests/fuzz/corpus/x509_parse/`：`fuzz_x509_parse` 的持久化种子，覆盖 X.509 DER/PEM、公钥与私钥解析。
- 生成脚本：`python tests/resource/gen_corpus_tls.py`，可确定性重建上述 14 个种子（X.509 种子引用既有证书/密钥测试资源）。

## SMTP 语料分类与生成

- `tests/fuzz/corpus/smtp_mime/seed.eml`：`fuzz_smtp_mime` 的持久化种子，覆盖 multipart、附件、
  RFC 2047 主题与 Base64 正文，用于 `parse` → `format` → 再解析路径。**应提交**。
- `tests/fuzz/corpus/smtp_policy/seed.txt`：`fuzz_smtp_policy` 的持久化 MTA-STS 策略种子。**应提交**。
- `tests/fuzz/corpus/smtp_security/seed.txt`：`fuzz_smtp_security` 的持久化 SPF 种子。**应提交**。
- 生成脚本：`python tests/resource/gen_corpus_smtp.py`，可确定性重建上述 3 个种子。
- **不提交的临时产物**：libFuzzer 在语料目录中自动追加的 40 位十六进制 SHA1 文件、
  `crash-*`/`leak-*`/`timeout-*`/`oom-*`/`slow-unit-*`、`artifact_prefix` 目录、
  `*.profraw`/`*.profdata`。发现回归用例后，应将其最小化并人工提升为有语义命名的 `seed.*` 文件。

运行压力测试时不要把持久化种子目录直接作为输出语料：先将 `seed.*` 复制到
`.tmp/fuzz-corpus/<target>/`，再以该临时目录运行 fuzzer，并用
`-artifact_prefix=.tmp/fuzz-artifacts/` 收集崩溃样本，避免污染 `tests/fuzz/corpus/`。
