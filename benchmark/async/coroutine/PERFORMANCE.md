# 协程性能基准

## 环境

| 项 | 值 |
|---|---|
| CPU | x86_64（16 逻辑核） |
| 构建 | Release，GCC，`-O2` 级别 |
| 绑定 | `taskset -c 2` |
| 命令 | `NexusForceCoroutineBenchmark --benchmark_min_time=0.5s --benchmark_repetitions=5` |

## 结果

| 指标 | 实测中位数 | 设计目标 | 结论 |
|---|---|---|---|
| NoopTask（每 `co_await` 子任务） | 261 ns | ≤ 50 ns | **未达标** |
| YieldRoundTrip（每 `yield` 往返） | 370 ns | ≤ 4.5 µs | 达标 |
| BareCoroutine | 未测 | ≤ 12 ns | 待补 |
| YieldChain/512 边际 | 未测 | ≤ 40 ns | 待补 |
