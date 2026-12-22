# HTTP/3 外部互操作

本目录提供 `http_server::enable_http3()` 的外部一致性入口。

## 前置条件

- 构建 `NexusForceHttp3ServerExample`
- 安装 [h3spec](https://github.com/kazu-yamamoto/h3spec)（可选：nghttp3 的 `h3client`）
- 外部一致性与互操作测试所需的其他工具：
  - `h2spec`（设置 `H2SPEC` 或加入 PATH）
  - `nghttp`（设置 `NGHTTP2` 或加入 PATH；Windows 可通过 WSL 提供）
  - `curl`（需支持 HTTP/2）
  - Python `aioquic`、`h2`、`grpcio`、`websockets`
  - Go 1.25+，用于构建 `quic-go` 客户端夹具

## 运行

```bash
python tests/integration/http3/run_interop.py \
  --binary cmake-build-debug-msvc-x64/bin/Debug/NexusForceHttp3ServerExample.exe
```

未安装 h3spec 时脚本跳过。脚本使用自签名测试证书，因此以 `-n` 跳过证书校验；
C++ 测试会从 `H3SPEC` 环境变量或 PATH 查找 h3spec，并针对 `NexusForceHttpInteropTest`
启动的 HTTP/3 监听器运行完整 h3spec 套件。

## 覆盖范围

- h3spec：QUIC 传输参数、帧编码、流状态、TLS 加密级错误，以及 HTTP/3 控制流、
  SETTINGS、请求流字段段、QPACK 与错误处理
- 手工 nghttp3：`h3client https://127.0.0.1:<port>/`，用于 QPACK 与真实客户端互操作
- `NexusForceHttpInteropTest` 中的 `H2SpecConformance`、`Nghttp2TlsClientConformance`、
  `CurlHttp2TlsClientAgainstNeForceServer` 与 h3spec 用例可通过同一组环境变量运行

示例服务器通过共享 UDP socket 并发处理多个 QUIC 连接。`NexusForceHttpInteropTest` 通过 `process` 运行 aioquic：两个客户端并发请求同一监听器，分别覆盖 TLS 和双向 TLS；反向用例由 aioquic 校验 NeForce 客户端的证书身份，并等待客户端消费第一段正文后才发送剩余正文和尾部字段。

## 客户端认证与流式响应

- 反向 aioquic 用例开启 QUIC Retry，并在后半段响应前触发 1-RTT 密钥轮换。
- 优雅关闭先发 GOAWAY，再等已接纳的响应任务退出，最后在相同截止时间内等待 QUIC 确认已入队的流数据。

- 启动示例服务器时在证书、私钥及 UDP 端口后传入客户端 CA 文件，即可启用双向 TLS。启用 `verify_client` 时默认不启动 TCP 监听；仅在 TCP 受到独立认证或隔离时显式设置 `allow_tcp_with_client_auth`。
- 调用 `enable_http3` 可替换证书、私钥和客户端信任库。使用固定 UDP 端口可保持地址不变，但现有 QUIC 连接会关闭，客户端必须重新连接。
- 客户端设置 `http_client::config::preferred` 为 `protocol_preference::http3`，配置 `http3_certificate_pem` 与 `http3_private_key_pem`。私有服务端 CA 可通过 `http3_trust_store` 提供；不要关闭服务端证书校验。
- `request_stream` 和 `request_stream_async` 通过回调增量交付响应正文。仅在 `stream_completion == http_stream_completion::complete` 时视为完整响应并读取尾部字段；已收到的 2xx 不代表正文完整。取消只终止当前 HTTP/3 请求流。
- 可使用 `http_client_request::stream_body` 增量生成上传正文，与 `body` 互斥，且不会自动降级、重试或跟随重定向。服务端可设置 `http_response::stream_body` 生成响应正文。两者的写入器仅在生成器调用期间有效，返回 `false` 后必须停止生成。
- 配置客户端身份后，连接失败不降级到 HTTP/1.1，且不会自动跟随跨源重定向。

## 响应调度与停机

- `response_workers`、`max_pending_requests`、`max_pending_bytes` 均为每个 QUIC 会话的限制，部署时须与监听器的 `max_connections` 一起估算资源预算。
- 停止监听时发送 GOAWAY。在 `drain_timeout` 内先等待已接纳响应，再等待 QUIC 确认尾部写入。路由和正文生成器仍需按其自身的超时或取消机制及时返回。
- 首发范围为固定网络路径与静态 QPACK，不承诺连接迁移、动态 QPACK 或服务端推送。

## 独立 QUIC 实现

使用 `tests/integration/http3/quic-go` 中的 Go 模块构建独立客户端：

```powershell
go -C tests/integration/http3/quic-go build -o ../../../../.tmp/quic-go-h3.exe .
$env:QUICGO_H3 = (Resolve-Path .tmp/quic-go-h3.exe).Path
```

```bash
go -C tests/integration/http3/quic-go build -o ../../../../.tmp/quic-go-h3 .
QUICGO_H3="$PWD/.tmp/quic-go-h3" ./cmake-build-release-clang-x64/bin/Release/NexusForceHttpInteropTest
```

随后运行 `NexusForceHttpInteropTest` 的 `QuicGoClientVerifiesCertificateAndReusesHttp3Connection` 用例。此用例校验测试 CA 和 IP 身份，检查同一客户端上的两次 HTTP/3 请求；未设置工具路径时将明确跳过。
