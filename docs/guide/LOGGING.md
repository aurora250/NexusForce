# Logging 生产使用指南

## 退出流程

- 进程退出前调用 `logger_registry::instance().shutdown()`，或在关闭线程池前对关键 Logger 调用 `flush()` / `disable_async()`。
- `logger_registry` 为进程生命周期单例，不会在静态析构阶段自动销毁；未显式刷新时异步队列与 `file_sink` 写缓冲可能尚未落盘。
- `shutdown()` 会排空异步队列、停止 Logger 自有线程池并刷新所有已注册 Logger 的 sink；调用后 Logger 仍可在同步模式下继续使用，也可再次 `enable_async()`。

## fork 约束

- 日志模块通过 `pthread_atfork` 在 fork 前刷新全部 `file_sink` 并重置子进程中的 Logger 状态：fork 前避免在 sink 的 `log()/flush()` 回调内部调用 fork。
- fork 后子进程中的 Logger 自动退回同步模式并丢弃从父进程继承的线程池；需要异步日志时在子进程重新调用 `enable_async()`。
- fork 只对 POSIX 平台生效；Windows 无 fork 语义，相关门控为无操作。

## 可观测性

- `logger::statistics()` 返回 `logger_statistics` 快照：`accepted_events`、`dropped_events`、`sink_errors`、`filter_errors`。
- `discard` / `overrun_oldest` 溢出策略丢弃事件时 `dropped_events` 递增；上线时应监控该指标。
- sink 输出或刷新抛异常时 `sink_errors` 递增；过滤器抛异常时 `filter_errors` 递增，事件被丢弃。

## 异步与队列

- 高吞吐场景优先共享一个 `thread_pool` 给多个 Logger，避免每个 Logger 自建线程池。
- `block` 策略保证不丢日志但可能阻塞业务线程；`discard` / `overrun_oldest` 适合可丢日志的高吞吐路径，需配合 `dropped_events` 监控。
- `enable_async()` / `disable_async()` 可并发调用（内部串行化），但切换期间会产生同步写入回退；生产环境建议在启动阶段完成配置。

## 文件轮转

- `max_files` 统计包含当前文件在内的同目录匹配日志文件，支持跨日期与重启清理。
- 构造阶段的旧文件清理同步执行并传播删除失败异常；运行期轮转的过期文件删除在后台线程执行，失败通过异常上报通道记录。
- 相对路径在构造时按当前工作目录解析为绝对路径，`chdir` 不会导致后续轮转落到新目录。
- 日期轮转使用本机当前日期；跨天场景建议在集成测试中使用注入时钟或独立进程验证。
- `file_sink` 默认每次写入检查文件是否被外部删除并重建（`enable_external_removal_check=true`）；性能敏感且日志文件由自身管理时可关闭该检查，避免每次写入的路径 stat 开销。
- 运行期轮转清理使用后台线程；极高频轮转场景建议使用较大的文件上限减少清理频率。
- `file_sink` 复用 `core/file` 的 `rotating_file` 完成文件命名、大小/日期轮转和过期文件清理；日志层只保留事件格式化、互斥、自动刷新与 fork 刷新逻辑。自定义 `rotating_file` 使用方也可通过 `date_provider`、`rotation_policy`、`cleanup_error_handler` 与 `async_cleanup` 配置日期命名、轮转策略和清理失败上报。

## 性能建议

- 热路径推荐使用 `log_formatted()` / `NEFORCE_LOGF_*` 宏，而非在调用侧手工 `format()` 后传入 `logger::log()`；前者复用线程局部格式化缓冲区。
- 自定义 sink 若自身线程安全，应重写 `is_thread_safe()` 返回 true 以跳过 Logger 级串行化；只有无状态且不依赖 fork 清理的 sink 才应同时重写 `is_fork_safe()` 返回 true。
- 避免在每条日志上修改上下文或过滤器：一旦启用它们，日志热路径会回退到加锁/拷贝路径。
- 超过单个格式化缓冲区容量或需要异步投递的长消息仍会产生堆分配，这是事件拥有消息所有权的代价。

## 安全建议

- 日志消息不做转义，记录不可信输入前应在业务侧过滤换行/控制字符，避免日志注入。
- 日志文件权限遵循进程 umask；敏感环境建议在启动前设置受控目录权限或由外部日志采集代理管理。
