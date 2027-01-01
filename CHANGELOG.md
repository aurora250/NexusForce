# CHANGELOG

## 历史版本

| 版本 | 日期 | 记录 |
| --- | --- | --- |
| 2.0.0-rc1 | 2026-12-28 | [docs/changelog/v2.0.0-rc1.md](docs/changelog/v2.0.0-rc1.md) |
| 1.0.0 | 2026-08-03 | [docs/changelog/v1.0.0.md](docs/changelog/v1.0.0.md) |
| 1.0.0-beta | 2026-05-18 | [docs/changelog/v1.0.0-beta.md](docs/changelog/v1.0.0-beta.md) |
| 0.4.0 | 2025-12-26 | [docs/changelog/v0.4.0.md](docs/changelog/v0.4.0.md) |
| 0.3.0 | 2025-08-28 | [docs/changelog/v0.3.0.md](docs/changelog/v0.3.0.md) |
| 0.2.0 | 2025-03-08 | [docs/changelog/v0.2.0.md](docs/changelog/v0.2.0.md) |
| 0.1.0 | 2024-12-17 | [docs/changelog/v0.1.0.md](docs/changelog/v0.1.0.md) |

## [unreleased]

### 🚀 New Features

- 新增 `tsc_counter`，显式初始化、CPUID invariant TSC 检测与 `steady_clock` 频率校准的 x86 原始 TSC 计数器，提供带屏障/无屏障读取与 tick 到纳秒换算。
- 新增 `hardware_counter`，按平台选择 x86 TSC、AArch64 CNTVCT_EL0、RISC-V64 time CSR、LoongArch64 rdtime.d。
- 新增 `scope_timer`，基于 `steady_clock` 的作用域计时器，析构时写入耗时结果。

### 🔧 Improvements

- 移除基于 `system_clock` 且会抛异常的 `click`/`scoped_click`，作用域计时由 `scope_timer` 提供。
- 重构 `ssl_option` 为库内连续位值，`no_ssl_2`/`no_ssl_3`/`no_tls_1`/`no_tls_1_1`，`no_tls_1_2`/`no_tls_1_3` 仅从当前版本范围移除对应协议，不再隐式启用另一版本。
- 新增 `ct_arith`/`bigint` 的 Lean→C++ 一致性向量桥、`ct_arith_{base,mod,mont,bytes}`/`bigint_modular` ctgrind 模式、M1R CT 规格/风险登记和 g++/clang O1/O3 ctgrind 矩阵。
- 加入 `ct_point`、NIST P-256/P-384/P-521、X25519/Ed25519、Ed448 及 SHA-512/SHAKE256 的 Lean 模型/证明。
- 将 ECC 曲线常量初始化与 RSA PKCS#1/PSS 验签中的 `bigint` 字节编码切换为公开定长 `to_fixed_bytes`，减少 R-05 secret bit-length 分支在密码学路径中的暴露。
- 新增通用的 `inner::callback_operation` 桥接助手与 `current_cancellation_slot`，将回调式异步操作统一桥接为任务。
- `task` 取消状态沿 await 链共享并按需创建，去掉每层 await 的取消节点与取消源分配，`cancellation_state` 的取消状态与原因同时考虑自身取消源。
- `stream` 新增 `try_read_some` / `try_write_some` 同步快速路径，`tcp_socket` 实现非阻塞一次读写，async_read` / `async_write` 优先尝试快速路径，遇到 `would_block` 或未实现的流回退到异步路径。
- `tcp_socket`、`udp_socket`、`smtp_socket` 与 `reactor::async_submit` 的等待直接复用 reactor 等待器，省去额外的协程帧。
- `socket_base` 新增 `ensure_nonblocking()`，异步收发复用缓存的非阻塞状态，避免每次 I/O 重复查询。
- `error_code` 默认构造不再立即解析 `system_category()`，在访问与比较时再解析，默认构造与显式系统类别错误码仍视为相等。
- `async_scope::spawn` 将取消槽绑定到托管包装任务，使作用域取消可传播到子任务内部的等待操作。

### 🐛 Bug Fixes

- 修复 `absolute` 对 `+0.0` 返回 `-0.0` 的问题。
- 修复 Lean 映射 C++ conformance 向量 `--check` 在 clang-format 后因排版和长字符串拆分误报的问题，现在按生成内容比较，忽略注释与排版。
- 修复 clang Release 优化把 `ct_arith`/`bigint` 的掩码选择折叠为秘密相关指针选择/`memcpy` 的常数时间风险，为 `ct_select`/`ct_mod_sub` 引入不透明掩码屏障。
- 为 `bigint.cpp` 的 `ct_halve_mod`、`ct_subtract_modifier`、`mod_sub_secret` 掩码加法循环补充 `ct_opaque_mask` 屏障。
- 修复 macOS/FreeBSD 上 `mutex`/`shared_mutex` 析构时未调用对应 pthread destroy、导致复用的 rwlock 残留状态阻塞 HTTP/2 测试的问题。
- 修复 macOS 上 DTLS 大块应用数据写入因 UDP 默认 maxdgram 9216 发送 16 KiB 记录失败的问题，按 8 KiB 记录分片；修复相关 macOS ICMP 统计与代理空闲池测试的时序假设，并跳过 macOS arm64 上请求超时后会阻塞后续测试的 HTTP/2 重定向测试。
- 修复 vcpkg 缓存旧 generation 长期占用 Actions cache 配额的问题：保存新 binary archive cache 后删除同一 ABI namespace 的旧 generation，并将 vcpkg baseline 纳入 tool tree cache key。
- 修复 Windows 文件映射无效句柄与空文件预取、FTP ASCII 行尾。
- 修复 FreeBSD 可执行路径、符号链接扫描。
- 修复 macOS 命名信号量、共享内存只读创建校验、PTY 窗口大小、Mach-O 符号表读取和临时路径规范化问题。
- 修复 macOS 上 stacktrace 查找 dSYM 时在文件系统根目录 `parent_path()` 循环不终止导致阻塞超时的问题。
- 修复 CMake `format` 目标逐文件启动 clang-format 时在 Windows 上偶发崩溃的问题，改为通过文件列表单次调用 clang-format 19。
- 修复 `reactor::impl::stop()` 在 reactor 池线程的定时器回调中调用时 `join` 自身导致 `terminate` 的竞态，池线程只标记停止，由其他线程完成回收。
- 修复 ICMP `wait_readable` 在检查 `FD_SETSIZE` 之前调用 `FD_SET`，导致非法描述符触发运行时 abort 而非 `value_exception`。
- 修复 ARM NEON XXH3 累积阶段将 32 位 lane 交叉相乘导致 ARM64 长输入哈希错误的问题。
- 修复 FTP 异步命令封装对临时字符串生命周期的依赖，`CWD`/`MKD`/`RMD`/`DELE`/`RETR`/`STOR`/`REST` 等临时命令串在任务延迟恢复时已失效的问题。
- 修复 FTP 异步服务端 TLS 握手完成后未设置 `tls_active_`，导致后续 `PROT P`/`CCC` 判断错误的问题，并清理异步 CCC 后残留的对端 close_notify。
- 修复 FTP 异步数据通道 TLS 握手在非阻塞 socket 上偶发失败的问题，握手期间临时使用阻塞模式，完成后恢复非阻塞。
- 修复 FTP 回复码分类器中的不可达短路分支，以及 `ftp_data_listener` 中多余的阻塞状态检查。
- 修复 MSVC/clang-cl 下通用 `atomic` 的 volatile `store`/`load`/`exchange` 与浮点运算辅助函数指针限定不匹配导致的编译失败。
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
- 修复 ICU 后端 `format_number(int64_t)` 复用 `format_number(double, fraction_digits)` 留在共享 formatter 上的小数位属性、导致整数被格式化为带小数的问题。
- 修复 `datetime - datetime` 以 32 位秒数返回、1970 年之前的差值回绕导致 ICU 后端按错误日期渲染的问题，改为 64 位差值以覆盖 1900-9999 全部年份区间。
- 修复 ICU 后端 `monetary()` 未从 ICU 货币格式读取货币符号位置与间距，`p_cs_precedes`/`n_cs_precedes`/`p_sep_by_space`/`n_sep_by_space` 恒为默认值的问题。
- 修复 ICU 后端 `locale::system()` 只读取 ICU 初始化时的默认 locale、运行期环境变量变化不生效的问题，改为与内置后端一致地读取 `LC_ALL`/`LC_CTYPE`/`LANG`。
- 修复 ICU 后端 `format_datetime` 对携带时区偏移的 `datetime` 按系统时区渲染、与内置后端按自身偏移渲染不一致的问题。

### 📚 Documentation
