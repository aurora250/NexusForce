# HTTP 外部一致性与互操作测试

本文件说明 HTTP/1.1、HTTP/2、HTTP/3 与 WebSocket 的外部测试入口、工具版本要求及环境变量。
外部测试默认在工具不存在时跳过，不阻断普通构建；设置环境变量后作为一致性门禁运行。

## 测试入口

| 目标 | 覆盖内容 |
| --- | --- |
| `NexusForceHttpInteropTest` | h2spec、h3spec、nghttp2、curl、aioquic、quic-go、Python h2/gRPC/WebSocket、Autobahn |
| `tests/integration/http3/run_interop.py` | 启动 `NexusForceHttp3ServerExample` 后运行 h3spec |
| `NexusForceUnitTests --gtest_filter='Http3*.*:qpack_standard.*:Quic*.*:HttpServerHttp3Test.*'` | HTTP/3、QPACK、QUIC 与 HTTP/3 公共 API 单元测试 |
| `NexusForceIntegrationTest --gtest_filter='Http*:WebSocket*:GrpcIntegrationTest.*:Http2*'` | HTTP 服务、客户端、WebSocket、gRPC 集成测试 |
| `NexusForceHttpStressTest` | h2c 并发升级/重连、h2 TLS 并发握手、WebSocket 多连接、慢客户端/大 body/keep-alive、请求取消及连接/FD/内存稳定性压力测试 |

## 环境变量

| 变量 | 工具 | 说明 |
| --- | --- | --- |
| `H2SPEC` | h2spec 2.6.x | HTTP/2 TLS ALPN 一致性测试 |
| `H3SPEC` | h3spec 0.1.15+ | HTTP/3 与 QUIC 传输/TLS 错误路径一致性测试 |
| `NGHTTP2` | nghttp | HTTP/2 真实客户端互操作；Windows 可通过 WSL 使用 `nghttp` |
| `QUICGO_H3` | `quic-go` 夹具 | 校验证书、HTTP/3 连接复用 |
| `WSTEST` | Autobahn `wstest` | WebSocket 模糊与协议一致性测试 |
| `PATH` | Python 3 + `aioquic`、`h2`、`grpcio`、`websockets` | 进程级 Python 互操作用例 |

`NexusForceIntegrationTest` 默认读取 `tests/resource/test-server.crt` 与
`tests/resource/test-server.key`；也可通过构建时测试资源目录提供证书。

## 运行

```bash
export H2SPEC=/path/to/h2spec
export H3SPEC=/path/to/h3spec
export NGHTTP2=/path/to/nghttp
export QUICGO_H3=/path/to/quic-go-h3
export PATH=/path/to/python-venv/bin:$PATH
export LD_LIBRARY_PATH=/path/to/nghttp2-libs:$LD_LIBRARY_PATH

./cmake-build-release-clang-x64/bin/Release/NexusForceHttpInteropTest
```

HTTP/3 示例服务器上的 h3spec：

```bash
python tests/integration/http3/run_interop.py \
  --binary cmake-build-release-clang-x64/bin/Release/NexusForceHttp3ServerExample \
  --h3spec /path/to/h3spec
```

## 工具构建

- h2spec：从 `summerwind/h2spec` 发布页获取 Linux/macOS/Windows 二进制。
- h3spec：从 `kazu-yamamoto/h3spec` 发布页获取 `h3spec-linux-x86_64` 等二进制。
- quic-go 夹具：

```bash
go -C tests/integration/http3/quic-go build -o ../../../../.tmp/quic-go-h3 .
```

- Python 依赖：

```bash
python3 -m venv .tmp/http3-venv
.tmp/http3-venv/bin/pip install aioquic h2 grpcio websockets
```

## 当前覆盖基线与已知限制

- h2spec 2.6.0：146/146（TLS ALPN HTTP/2 帧、流、HPACK、SETTINGS、错误处理、扩展帧）。
- h3spec 0.1.15：85 通过、0 失败、1 待定；待定项为 0-RTT，服务端当前不协商 0-RTT。
  已覆盖传输参数、帧编码/包空间限制、流状态与流控、保留位、ACK 校验、TLS 加密级错误、
  HTTP/3 伪首部、SETTINGS、控制流/QPACK 编码器流关闭及错误码。
- `NexusForceHttpInteropTest`：h2spec、h3spec、nghttp2、curl HTTP/1.1+HTTP/2、aioquic
  双向 TLS/Retry/KeyUpdate、quic-go 连接复用、Python h2/gRPC/WebSocket 均通过。
- Autobahn `wstest` 需要可运行的 Python 2 兼容环境或官方容器；当前 Python 3.12 环境无法直接运行，
  未安装时用例按设计跳过。
- 外部套件通过当前环境中的工具运行；CI 未预装工具时由 `GTEST_SKIP` 明确记录原因。

## HTTP 压力测试

`NexusForceHttpStressTest` 不依赖外部工具，默认规模为几十次并发升级、TLS 握手、WebSocket 消息和慢客户端请求，通常数秒内完成：

```bash
ctest --test-dir build/tests/integration -R '^NexusForceHttpStressTest$' --output-on-failure
# 或放大规模（1-8，默认 1）
NEFORCE_HTTP_STRESS_SCALE=2 ./build/tests/integration/NexusForceHttpStressTest
```

该测试同时覆盖：
- h2c 升级并发与重连
- h2 TLS 并发握手
- WebSocket 多连接消息回显
- 慢客户端上传、大响应和 keep-alive 复用
- 流式请求取消
- 连接数、FD 和 RSS 的基本稳定性
