# DNS 外部一致性与互操作测试

本文件说明 DNS 客户端与独立 DNS 服务端、`dig` 工具的外部一致性测试入口、工具版本要求、环境变量及已知限制。
外部测试默认在工具或服务启动失败时跳过，不阻断普通构建；工具可用时作为 DNS 解析一致性的门禁运行。

## 测试入口

| 目标 | 覆盖内容 |
| --- | --- |
| `NexusForceDnsInteropTest` | dnsmasq 权威区与 `dig` 外部 oracle 对照，覆盖 A/AAAA/CNAME/TXT/MX/SRV/PTR/NS/SOA、NXDOMAIN/NODATA、UDP/TCP、同步/异步、EDNS、缓存及混合压力 |
| `NexusForceIntegrationTest --gtest_filter='Dns*'` | 本地 DNS 编解码、解析器、区域传输、DoT/DoH 等进程内集成测试 |
| `NexusForceUnitTests --gtest_filter='Dns*'` | DNS 报文、缓存、解析器与 DNSSEC 单元测试 |

## 工具与环境

| 工具 | 已验证版本 | 用途 |
| --- | --- | --- |
| `dnsmasq` | 2.92 | 在回环地址上提供权威 DNS 区 |
| `dig` | 9.20.24 | 外部查询 oracle，校验解析器返回值的实际内容 |

测试运行在 `127.0.0.1` 的临时空闲端口上，不访问外部网络，也不依赖 root 权限。
`dnsmasq` 通过当前用户运行，进程 stdout/stderr 被捕获，临时 pid 文件位于系统临时目录；
每个用例会按需启动多个独立的 `dnsmasq` 实例（每个实例使用独立端口、进程和临时目录）。
由于 dnsmasq 2.92 在 `--no-daemon` 下只要存在保持打开的 TCP 客户端连接，就会阻塞该实例的
UDP/其他 TCP 查询，因此外部 oracle（`dig`）与每个持久 TCP 解析器客户端分别使用独立实例；
UDP 客户端同样使用独立实例，避免测试之间互相干扰。
TearDown 会停止全部实例、等待退出并删除临时目录。

## 环境变量

| 变量 | 说明 |
| --- | --- |
| `NEFORCE_DNSMASQ` | `dnsmasq` 可执行文件路径；未设置时在 `PATH` 中查找 |
| `NEFORCE_DIG` | `dig` 可执行文件路径；未设置时在 `PATH` 中查找 |
| `NEFORCE_DNS_EXTERNAL_STRESS_SCALE` | 压力规模倍率，默认 `1`，有效范围 `1`–`32`；建议使用 `4` 或 `8` 放大 |

任一工具缺失、不可执行或 `dnsmasq` 启动/就绪失败时，用例通过 `GTEST_SKIP` 跳过并输出原因。

## 运行

```bash
export NEFORCE_DNSMASQ=/usr/sbin/dnsmasq
export NEFORCE_DIG=/usr/bin/dig

./build/tests/integration/NexusForceDnsInteropTest
# 或
ctest --test-dir build/tests/integration -R '^NexusForceDnsInteropTest$' --output-on-failure

# 放大压力（默认 1）
NEFORCE_DNS_EXTERNAL_STRESS_SCALE=8 ./build/tests/integration/NexusForceDnsInteropTest
```

## 权威区配置

测试启动的每个 `dnsmasq` 实例使用 `--auth-zone=test,192.0.2.0/24,2001:db8::/64` 与 `--auth-server=ns.test,127.0.0.1`，
并配置以下稳定记录：

| 名称 | 类型 | 期望值 |
| --- | --- | --- |
| `host.test` | A | `192.0.2.11` |
| `host6.test` | AAAA | `2001:db8::11` |
| `a.test` | A | `192.0.2.10` |
| `alias.test` | CNAME | `host.test` |
| `txt.test` | TXT | `hello` |
| `mx.test` | MX | `10 mail.test` |
| `_svc._tcp.test` | SRV | `0 0 8443 svc.test` |
| `11.2.0.192.in-addr.arpa` | PTR | `host.test` |
| `2001:db8::11` 反向名 | PTR | `host6.test` |
| `test` | NS | `ns.test` |
| `test` | SOA | `ns.test hostmaster.test 1 1200 180 1209600 60` |
| `missing.test` | A/AAAA | NXDOMAIN |
| `host.test` | MX | NODATA（NOERROR + SOA） |

## 用例覆盖

`NexusForceDnsInteropTest` 包含以下用例：

- `AllRecordTypesMatchDigOverUdpAndTcp`：对全部记录类型分别执行 `dig` UDP/TCP 与解析器 UDP/TCP 查询，
  同时断言解析器实际返回值、`dig` oracle 值和权威标志；比较前对名称尾点、大小写和 TXT 引号做归一化。
- `NxdomainAndNodataMatchDig`：NXDOMAIN 与 NODATA 的 RCODE、空答案、权威段 SOA 及 `resolve_*` 行为与 `dig` 一致。
- `ResolverHelpersMatchDig`：`resolve_a`/`resolve_aaaa`/`resolve_cname`/`resolve_txt`/`resolve_mx`/`resolve_srv`/
  `resolve_soa`/`resolve_host`/`resolve_endpoints`/`reverse_query` 的实际值校验，包括 CNAME 跟随。
- `EdnsAndPlainUdpMatchDig`：启用 EDNS（4096 载荷）与禁用 EDNS 的查询结果对照，校验服务端 EDNS 载荷与纯 UDP 默认载荷。
- `SynchronousAndAsynchronousQueriesAgree`：同步 UDP、异步 UDP、异步 TCP 的结果与同一外部 oracle 一致。
- `CacheHitAndClearWork`：重复查询命中缓存、`clear_cache()` 后重新回源，校验缓存统计与实际结果。
- `MixedStressQueriesMatchOracle`：按默认 `200 × scale` 次迭代（scale=1 时约 229 次查询，scale=8 时约 1829 次）
  在 UDP/TCP/异步 UDP/异步 TCP 之间轮转（4 个解析器客户端各自使用独立 dnsmasq 实例，oracle 使用第 5 个实例），
  混合 11 条记录/类型，周期性清空缓存并抽查缓存命中；
  断言全部查询成功、权威标志正确且结果与 oracle 基线一致。

解析器配置为 `127.0.0.1:<对应实例的临时端口>`、`use_hosts=false`、`use_system_config=false`、
单轮超时 700ms、UDP 最大重试 1 次，避免外部测试因系统 hosts 或长超时产生不确定性。

## 当前覆盖基线与已知限制

- 已验证 dnsmasq 2.92 + dig 9.20.24 下上述记录、NXDOMAIN、NODATA、UDP/TCP 与 EDNS 行为稳定。
- dnsmasq 2.92 在 `--no-daemon` 下存在“打开 TCP 客户端连接后阻塞该实例其他查询”的行为；
  测试已通过每客户端独立实例隔离该行为，不应在同一个实例上混用持久 TCP 解析器与 UDP/`dig` 查询。
- dnsmasq 的权威区模式只导出本地记录；实测 `--address=/a.test/192.0.2.10` 在 `--auth-zone` 模式下不会作为权威记录返回，
  因此测试使用 `--host-record=a.test,192.0.2.10` 提供该 A 记录。
- 需要反向查询时必须在 `--auth-zone` 中声明 IPv4/IPv6 子网；否则 dnsmasq 不服务对应 in-addr.arpa/ip6.arpa 区域。
- 本外部套件只覆盖普通 DNS（UDP/TCP）与 EDNS；DoT/DoH、DNSSEC 链验证、TSIG、区域传输等由进程内集成/单元测试覆盖。
- 工具版本差异可能导致 `dnsmasq` 的命令行或默认 SOA 字段变化；测试已显式指定 `--auth-soa` 与 `--auth-ttl`，
  并在工具缺失或服务不可就绪时跳过而不是误报。
- 默认压力规模预计在工具可用时数秒内完成；`NEFORCE_DNS_EXTERNAL_STRESS_SCALE=4/8` 时按比例增长。
