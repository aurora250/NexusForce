# HTTP / DNS / SMTP / TLS / DTLS libFuzzer

本目录提供 HTTP、DNS、SMTP、TLS、DTLS 与 X.509 的 libFuzzer 目标源码，
包括 TLS/DTLS 握手状态机与 X.509 链/CRL/OCSP 验证目标。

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
./build-fuzz/bin/Release/fuzz_tls_handshake_server tests/fuzz/corpus/tls_handshake_server -runs=0
./build-fuzz/bin/Release/fuzz_tls_handshake_client tests/fuzz/corpus/tls_handshake_client -runs=0
./build-fuzz/bin/Release/fuzz_dtls_handshake tests/fuzz/corpus/dtls_handshake -runs=0
./build-fuzz/bin/Release/fuzz_x509_store tests/fuzz/corpus/x509_store -runs=0

# 固定输入
./build-fuzz/tests/fuzz/fuzz_http_hpack -runs=1 tests/fuzz/corpus/hpack

# 崩溃时保存到指定目录
./build-fuzz/tests/fuzz/fuzz_http_websocket -artifact_prefix=artifacts/ -max_total_time=300
```

为每个目标维护 `tests/fuzz/corpus/<target>/` 作为回归语料，目录不存在时先创建：

```bash
mkdir -p tests/fuzz/corpus/{header,chunked,hpack,websocket,grpc,dns_message,dns_response,smtp_mime,smtp_policy,smtp_security,tls_extensions,tls_record,dtls_record,x509_parse,tls_handshake_server,tls_handshake_client,dtls_handshake,x509_store}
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
- `tests/fuzz/corpus/tls_handshake_server/`：`fuzz_tls_handshake_server` 的 TLS 1.2/1.3 服务端状态机种子
  （完整 TLS record 流，至少覆盖 ClientHello 与尾部畸形记录）。
- `tests/fuzz/corpus/tls_handshake_client/`：`fuzz_tls_handshake_client` 的 TLS 1.2/1.3 客户端状态机种子
  （ServerHello、HelloRetryRequest、ServerHello+Certificate 与畸形记录）。
- `tests/fuzz/corpus/dtls_handshake/`：`fuzz_dtls_handshake` 的种子。输入是若干 `[u16 大端长度][datagram]`
  帧；目标对 DTLS 1.2/1.3 的客户端和服务端各运行一次，并在末尾追加一个畸形终止 datagram，
  以避免握手等待超时。种子来自 DTLS 1.2/1.3 ClientHello/ServerHello 构造与 `dtls_record/` 既有种子。
  重复 datagram 种子覆盖 duplicate/resend 处理；当前目标不等待定时器，因此 timer-driven
  重传分支仍需通过长时间/专用超时注入测试补充。
- `tests/fuzz/corpus/x509_store/`：`fuzz_x509_store` 的种子，覆盖固定根/中间/叶子链、
  证书替换（叶子/中间）、CRL 与 OCSP 响应。目标固定 trust store 与主机名，
  运行 `x509_store::verify`、CRL/OCSP 解析与验证，并在首个输入前校验固定合法/伪造/吊销 verdict；
  fixture 缺失或 verdict 不变量失败会直接 abort，不允许静默跳过。
- 握手与链验证生成脚本：`python tests/fuzz/gen_corpus_handshake.py`，可确定性重建 47 个种子
  （外加手工保留的 `regression-*.bin`）；`--check` 可检测语料漂移。
- `tests/fuzz/corpus/x509_store/regression-ocsp-generalized-time-overflow.bin` 是
  GeneralizedTime 到时钟时间转换的回归向量（`parse_time` 范围修复后加入）。
- 新增目标将相关 TLS/DTLS 实现翻译单元编入 fuzzer 目标，使覆盖率与 ASan/UBSan 落在被测解析/状态机代码上；
  它们使用 POSIX `socketpair`，不依赖真实网络或握手超时，并依赖 `tests/resource/test-server.crt/key`
  （fixture 缺失会 abort）。Windows 构建跳过这些 socketpair 目标。
  库级插桩（FUZ-04）仍需独立 fuzz build 解决，不能由这些目标替代。

## CI 接入

```bash
cmake -B build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DNEXUSFORCE_BUILD_FUZZERS=ON -DNEXUSFORCE_BUILD_TESTS=OFF \
  -DNEXUSFORCE_BUILD_EXAMPLES=OFF -DNEXUSFORCE_BUILD_BENCHMARKS=OFF -DNEXUSFORCE_BUILD_DOCS=OFF
cmake --build build-fuzz --parallel --target \
  fuzz_http_header fuzz_http_chunked fuzz_http_hpack fuzz_http_websocket fuzz_http_grpc \
  fuzz_dns_message fuzz_dns_response fuzz_smtp_mime fuzz_smtp_policy fuzz_smtp_security \
  fuzz_tls_extensions fuzz_tls_record fuzz_dtls_record fuzz_x509_parse \
  fuzz_tls_handshake_server fuzz_tls_handshake_client fuzz_dtls_handshake fuzz_x509_store

# PR：确定性语料重放
for entry in http_header:header http_chunked:chunked http_hpack:hpack http_websocket:websocket \
             http_grpc:grpc dns_message:dns_message dns_response:dns_response \
             smtp_mime:smtp_mime smtp_policy:smtp_policy smtp_security:smtp_security \
             tls_extensions:tls_extensions tls_record:tls_record dtls_record:dtls_record \
             x509_parse:x509_parse tls_handshake_server:tls_handshake_server \
             tls_handshake_client:tls_handshake_client dtls_handshake:dtls_handshake \
             x509_store:x509_store; do
  target=${entry%%:*}
  corpus_name=${entry##*:}
  corpus=".tmp/fuzz-pr/$corpus_name"
  rm -rf "$corpus" && cp -r "tests/fuzz/corpus/$corpus_name" "$corpus"
  ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    "./build-fuzz/bin/Release/fuzz_$target" "$corpus" -runs=0 \
    -artifact_prefix=".tmp/fuzz-artifacts/$corpus_name/"
done
```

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
