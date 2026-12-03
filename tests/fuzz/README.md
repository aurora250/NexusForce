# HTTP libFuzzer

本目录提供 HTTP 相关组件的 libFuzzer 目标源码。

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

# 固定输入
./build-fuzz/tests/fuzz/fuzz_http_hpack -runs=1 tests/fuzz/corpus/hpack

# 崩溃时保存到指定目录
./build-fuzz/tests/fuzz/fuzz_http_websocket -artifact_prefix=artifacts/ -max_total_time=300
```

为每个目标维护 `tests/fuzz/corpus/<target>/` 作为回归语料，目录不存在时先创建：

```bash
mkdir -p tests/fuzz/corpus/{header,chunked,hpack,websocket,grpc}
```
