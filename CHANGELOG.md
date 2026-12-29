# CHANGELOG

## 历史版本

| 版本 | 日期 | 记录 |
| --- | --- | --- |
| 2.0.0-rc1 | 2026-12-28 | [docs/changelog/2.0.0-rc1.md](docs/changelog/v2.0.0-rc1.md) |
| 1.0.0 | 2026-08-03 | [docs/changelog/v1.0.0.md](docs/changelog/v1.0.0.md) |
| 1.0.0-beta | 2026-05-18 | [docs/changelog/v1.0.0-beta.md](docs/changelog/v1.0.0-beta.md) |
| 0.4.0 | 2025-12-26 | [docs/changelog/v0.4.0.md](docs/changelog/v0.4.0.md) |
| 0.3.0 | 2025-08-28 | [docs/changelog/v0.3.0.md](docs/changelog/v0.3.0.md) |
| 0.2.0 | 2025-03-08 | [docs/changelog/v0.2.0.md](docs/changelog/v0.2.0.md) |
| 0.1.0 | 2024-12-17 | [docs/changelog/v0.1.0.md](docs/changelog/v0.1.0.md) |

## [unreleased]

### 🚀 New Features

### 🔧 Improvements

- 新增通用的 `inner::callback_operation` 桥接助手与 `current_cancellation_slot`，将回调式异步操作统一桥接为任务。
- `task` 取消状态沿 await 链共享并按需创建，去掉每层 await 的取消节点与取消源分配，`cancellation_state` 的取消状态与原因同时考虑自身取消源。
- `stream` 新增 `try_read_some` / `try_write_some` 同步快速路径，`tcp_socket` 实现非阻塞一次读写，async_read` / `async_write` 优先尝试快速路径，遇到 `would_block` 或未实现的流回退到异步路径。
- `tcp_socket`、`udp_socket`、`smtp_socket` 与 `reactor::async_submit` 的等待直接复用 reactor 等待器，省去额外的协程帧。
- `socket_base` 新增 `ensure_nonblocking()`，异步收发复用缓存的非阻塞状态，避免每次 I/O 重复查询。
- `error_code` 默认构造不再立即解析 `system_category()`，在访问与比较时再解析，默认构造与显式系统类别错误码仍视为相等。
- `async_scope::spawn` 将取消槽绑定到托管包装任务，使作用域取消可传播到子任务内部的等待操作。

### 🐛 Bug Fixes

- 修复 `ssl_socket` 继承 `tcp_socket` 的 `try_read_some` / `try_write_some` 快速路径绕过 TLS 加解密、导致 `async_read` / `async_write` 读取密文并使异步 DoT 查询失败的问题；SSL 激活时返回 `operation_not_supported` 以回退到 SSL 异步路径。
- 修复 `ssl_stream::async_read_some` / `async_write_some` 失败时未回写底层 `last_error_`、调用方只能得到泛化 `TLS protocol error` 的问题。
- 修复 macOS 僵尸子进程状态查询：`proc_pidinfo` 的两个 flavor 都可能对僵尸进程失败，增加 `sysctl(KERN_PROC_PID)` 回退，避免 `watch_process` 无法检测退出而挂起。
- 修复 TLS 1.2 客户端在无可用客户端证书签名算法时先发送 Certificate/ClientKeyExchange、导致服务端提前关闭连接并返回 `send failed` 的竞态，改为先选择签名算法再发送证书链。
- 修复 `atomic_float_base` 的 volatile `load`/`exchange` 因原子内建函数目标缓冲区带 volatile 限定而编译失败。
- 修复 `atomic_ref_base` 的通用、浮点、指针特化在比较交换中未传递 `expected`/`desired` 地址，以及整数特化复合赋值运算符缺少内存顺序参数而编译失败。
- 修复 `atomic_ref_base` 通用、浮点、指针特化构造函数对齐断言将指针 `static_cast` 为整数而编译失败，改用 `reinterpret_cast`。
- 修复 `atomic_base<T*>` volatile `fetch_add`/`fetch_sub` 丢弃 volatile 限定，以及 `atomic_fetch_*_any` 系列函数返回带 volatile 限定类型在 Clang C++20 下编译失败。
- 修复 `atomic_timed_wait` 的基于值定时等待调用不存在的 `waiter_do_spin` 重载，实例化 `atomic_wait_address_until_v` 时编译失败。
- 修复 `atomic_timed_wait` 向底层 futex 传入相对超时导致定时等待立即超时的问题，改为传入单调时钟绝对时间点。
- 修复 `async_scope` 取消未传递到已托管子任务内部等待操作的问题。
- 修复任务取消状态在根任务自身取消源触发后，`is_cancelled()` 返回 false 且 `reason()` 为空的问题。
- 修复 Linux 与 FreeBSD 上 `is_debugger_present()` 以读写方式打开 `/proc/self/status` 失败而始终返回 false 的问题。
- 修复 `crash_dump::write()` 直接引用 `options.directory.str()` 临时字符串视图导致目录路径指针悬空的问题，并修正安装处理器时最大目录长度判断的边界。

### 📚 Documentation
