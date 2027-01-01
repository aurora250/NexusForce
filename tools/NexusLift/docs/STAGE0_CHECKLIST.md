# NexusLift 阶段 0 检查清单

> 日期：2027-01-01  
> 状态：**阶段 0 已由 lead 复核通过并冻结（lead 在用户批准的 version gate/v1.0 P1 范围内接受 §3 冻结项；非用户逐项批准），待实现阶段验证；阶段 5 尚未开始；NexusLift 尚未实现，尚无工具验收，尚无 L2 证据。**  
> 本清单是阶段 0 的 lead 复核/冻结记录，不是产品实现清单，也不替代阶段 5 验收。  
> 关联：[`P1_PROFILE.md`](P1_PROFILE.md)、[`CANONICAL_AST.md`](CANONICAL_AST.md)、[`CLI_AND_MANIFEST.md`](CLI_AND_MANIFEST.md)、[`TOOL_ACCEPTANCE.md`](TOOL_ACCEPTANCE.md)、[`LEAN_INTERFACE.md`](LEAN_INTERFACE.md)。

## 1. 本阶段交付物

| 文件 | 内容 | 状态 |
|---|---|---|
| [`profiles/p1.json`](../profiles/p1.json) | 机器可读 P1 profile；`profile_version` 1.0.0 | `lead-approved-frozen`；hash 见下 |
| [`profiles/canonical-ast.schema.json`](../profiles/canonical-ast.schema.json) | canonical AST JSON schema（含 P1、struct、diagnostics） | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`profiles/contract.schema.json`](../profiles/contract.schema.json) | region/alias/loop measure 契约 sidecar schema | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`profiles/manifest.schema.json`](../profiles/manifest.schema.json) | candidate manifest schema | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`profiles/diagnostics.schema.json`](../profiles/diagnostics.schema.json) | diagnostics/error code schema | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`docs/P1_PROFILE.md`](P1_PROFILE.md) | P1 人类可读规范（struct、循环终止、区域/别名、ct_add） | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`docs/CANONICAL_AST.md`](CANONICAL_AST.md) | canonical AST、绑定、诊断/错误码说明 | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`docs/CLI_AND_MANIFEST.md`](CLI_AND_MANIFEST.md) | CLI 命令、退出码、版本字段、确定性、失败关闭、候选/证据分类 | 阶段 0 lead 已复核通过；待实现阶段验证 |
| [`docs/TOOL_ACCEPTANCE.md`](TOOL_ACCEPTANCE.md) | 正/负 fixture、阶段 0/5 退出标准、ct_add 工具 fixture | 阶段 0 lead 已复核通过；阶段 5 尚未开始 |
| [`docs/LEAN_INTERFACE.md`](LEAN_INTERFACE.md) | P1 语义/翻译有效性/L2 接口、信任边界、公理审计扩展建议 | 阶段 0 lead 已复核通过；阶段 1 待实现 |
| `docs/STAGE0_CHECKLIST.md` | 本清单 | 阶段 0 复核/冻结记录 |

**Profile 完整性**：

- `profile_id`: `p1`
- `profile_version`: `1.0.0`
- `profile_schema_version`: `1.0.0`
- `integrity.algorithm`: `sha256`
- `integrity.canonicalization`: `RFC8785-JCS`
- `integrity.sha256`: `257ca71f33ede32637da2149fbebca73bfe91a6ce1c72505e32c3be860ae94f7`
- schema 版本：canonical AST/contract/manifest/diagnostics 均为 `1.0.0`。

Profile 的 hash 是对移除顶层 `integrity` 后的对象做 RFC 8785 JCS 序列化再 SHA-256；`p1.json` 文件本身 pretty-print。阶段 0 最终化只更新了 `status`/`authorization` 元数据并重算 hash，未修改已批准规则内容；更早的 lead 复核 hash 记录在 `authorization.stage0_review_details.reviewed_profile_sha256`。此后任何字段（除 `integrity.sha256` 外）修改都会改变 hash，必须重新计算并走冻结后的变更控制/版本评审。

**阶段 0 最终化操作记录**：最终化更新了 `profiles/p1.json` 的 `status`/`authorization` 元数据、`docs/` 中的状态/冻结措辞与 hash，以及 `tools/NexusLift/README.md` 的过时状态和 docs/profiles 链接；所有规格/文档改动均限于 `tools/NexusLift/profiles/`、`tools/NexusLift/docs/`、`tools/NexusLift/README.md`。未修改 `tools/NexusLift/CMakeLists.txt`、`tools/NexusLift/src/`、`formal/`、主设计文档 `docs/design/CRYPTO_CPP_LEAN_ENGINEERING.md`；未 commit/push。产品实现线（其他并发工作）可能继续修改 CMake/src 文件，本清单不代表这些改动。

## 2. 用户已批准并记录的决定

- [x] 采用**版本闸门**：v1.0/P1 验收后只对 P1 覆盖函数启动官方 L2；bigint/M2 等后续版本。
- [x] v1.0/P1 **包含简单定长 struct**。
- [x] P1 形式语义由本项目自研。
- [x] translator/lifter 不受信任；由 Lean kernel 与独立 gate 检查。
- [x] 接受 Clang 前端、规范化层、P1 语义、人工规格的残余 TCB。
- [x] 目标 P1：Clang 21.1.8、Linux x86-64、C++20。
- [x] 交付为 `tools/NexusLift` 源码工程和可构建 CLI；形态参考 NexusRsvp；不链接 Clang/LLVM/Lean；不提交预编译二进制作为主体。
- [x] 工具验收前不启动 P1 覆盖函数的官方 L2；`ct_add` 工具验收 fixture 不得称为官方 L2。

这些决定记录于 `p1.json` 的 `authorization` 和 [P1_PROFILE.md](P1_PROFILE.md) §1.2。§3 的细粒度规则不是用户逐项批准，而是 lead 在用户批准的 version gate/v1.0 P1 范围内接受的技术冻结；未来扩大范围必须走后续版本。

## 3. 阶段 0 冻结项（lead 已确认）

Lead 已于 2027-01-01 确认以下全部项目，作为 v1.0/P1 实现边界冻结；这是 lead 在用户批准的 version gate/v1.0 P1 范围内作出的技术冻结，**不是用户逐项批准**。未来如要扩大范围（例如引用参数、pointer/reference to struct、指针实参调用等），必须走后续版本，不得在实现中静默偏离。

### 3.1 简单 struct 边界

- [x] simple struct **只按值**用于局部变量、by-value 参数、by-value 返回、复制/整体赋值；字段可为标量或一维定长 unsigned 标量数组；不允许 nested/pointer/reference 字段，不允许数组 of struct/bool/指针/多维数组。
- [x] **每一个字段都必须有默认成员初始化器**：标量为编译期常量；数组必须 `{}`；不允许缺少默认初始化器。
- [x] struct 不能有成员函数/构造/析构/运算符/静态成员/基类/虚函数/访问说明符/attributes/模板；不能 aggregate/list init with values；不能 const/empty。
- [x] **不支持指向或引用 struct 的指针/引用**；因此 `ct_point&`/`ct_mont_context&` 所在函数（以及需要 struct 指针调用的函数）不在 v1.0 P1。如确需覆盖这些函数，必须明确批准扩展/后续版本，并重新评估区域/别名/证明范围。
- [x] `ct_point`/`ct_mont_context` 的定义字段形状符合简单 struct 规则，但该事实只意味着“定义可被 P1 的 struct 规则描述”，不表示依赖引用/volatile/指针调用的函数在 P1。

### 3.2 类型拼写/初始化/调用闭包

- [x] 选定函数声明中**拒绝裸 builtin 整数类型拼写**（如 `unsigned int`），但允许解析到允许宽度的项目/标准 typedef（`uint32_t`、`uint64_t`、`size_t`、`byte_t` 等）；`unsigned char` 仅经 typedef 解析为 `uint8`；局部 type alias 拒绝。
- [x] 局部标量声明必须初始化；局部数组必须 `{}` 零初始化；局部 struct 必须默认初始化或同类型复制初始化；禁止未初始化局部对象。
- [x] 函数调用闭包**不接受指针实参，callee 不得含指针参数/region**；带指针参数的 P1 函数只能是入口叶函数，不能被 P1 函数调用。
- [x] 调用只出现在完整初始器/赋值 RHS 或单独表达式语句；条件/索引/循环 condition 无 call；无嵌套 call/无外部/无间接调用；无递归/无环；被调用函数必须 P1。
- [x] 顶层 const 仅允许 by-value 标量参数、局部标量、指针 pointee；拒绝 struct const/指针顶层 const/数组 const/返回 const；所有 references 拒绝。
- [x] 匿名 namespace 拒绝；选定函数声明/定义内不允许宏/attribute macro；仅允许直接 `[[nodiscard]]`/`[[maybe_unused]]`、`inline`/`static`、必需 `noexcept`；无 constexpr 函数。
- [x] 无符号/整数提升规则（narrow 类型算术必须先显式 cast；signed promoted 运算拒绝）；条件必须纯 bool，整数到 bool 隐式转换拒绝。

### 3.3 指针/区域/别名契约

- [x] 采用**人工 sidecar contract JSON**，不使用 C++ 注释/宏/内嵌注解；每个 P1 函数必须有契约（空数组也算）。
- [x] 每个指针参数恰好一个 region；长度只能是一个 `uint64` 参数或非负常量，不支持表达式；访问 `read|write|read_write`；自然对齐；null 仅可在 length==0 且 `null_when_length_zero=true` 时。
- [x] 每对指针参数必须显式声明 `disjoint`/`may_alias`；只有 read/read 可 `may_alias`；write/read_write 必须与其他区域 disjoint；**in-place 在 v1.0 拒绝**。
- [x] 工具只能检查完整性/一致性，不能自行生成/补全正式契约；契约是人工规格，需评审。
- [x] 契约的正式路径约定 `formal/proofs/contracts/<function-id>.contract.json`（function-id 仅 `[A-Za-z0-9._-]+`；映射待 L2 目录落地）按阶段 0 冻结采用；CLI 始终显式传 `--contract`。

### 3.4 循环终止

- [x] 每个 loop 必须有契约条目；loop ID 由规范化器按源顺序生成（per function `loop-1`, `loop-2`, ...），并附 source span 匹配。
- [x] measure 仅允许 literal/parameter/local/add/sub，在 Nat 上解释；必须由 Lean 证明在条件成立/每个 backedge 上严格递减；无隐式 fuel/固定展开。
- [x] 缺少/多余/错配/非法 measure 一律拒绝；工具只生成义务，不自动证明终止。

### 3.5 契约中的 ct_add

- [x] `ct_add` 在 v1.0/P1 内；需要三 region（result write；lhs/rhs read；length=`count`）、全部 alias 对（result 与两者 disjoint；lhs/rhs may_alias）、loop-1 measure `count - i`。
- [x] `ct_add` 是工具验收 fixture；不是官方 L2；正式 M1R pilot 分开使用现有 L1 模型/规格和独立 gate。

### 3.6 CLI/版本/schema/工具验收

- [x] 命令集合 `inspect`、`extract`、`lift`、`validate`、`manifest`、`check` 的角色、输入输出、退出码 0/1/2/3/4、`--json`/`--version --json` 字段按 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md) 冻结。
- [x] `inspect` 可在无/不完整契约时运行以发现 loop/region 事实；正式 extract/lift/validate/manifest/check 必须有完整契约。
- [x] `extract` 产出 `canonical.ast.json` 和受信任前端的 `canonical.ast.lean`；lifter 不得作为权威 AST 来源。
- [x] `manifest`/`check` 不构成 L2 证据；`check` 的 Lean 检查只是本地诊断，最终必须独立 gate 重跑。
- [x] profile/schema 版本 `1.0.0` 与 JCS hash 冻结；路径/version 字段/确定性/失败关闭规则按文档。
- [x] 工具验收 fixture 清单、覆盖矩阵和阶段 0/5 退出标准按 [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md) 冻结；fixture 实际实现仍待后续阶段。

### 3.7 Lean 接口

- [x] Lean 库名 `NexusForceProofs`、模块根 `NexusLift`、`formal/proofs/NexusLift/` 目录布局按阶段 0 冻结采用；Lake 接入配置在阶段 1 落地。
- [x] P1 源 AST 的 Lean 编码由**受信任前端**产生并 Hash 绑定，不由 lifter 生成权威 AST；人工 contract 的 Lean 表示也须来自受信任编码/评审转录。
- [x] P1 语义、翻译有效性 `Valid`、L2 refinement 接口、既有 L1 模型复用、定理命名/registry 的实现范围按阶段 0 冻结；精确接口/命名在阶段 1 落地评审。
- [x] 扩展 `scripts/check_formal_axioms.py` 到证明层、允许公理政策（当前 propext/Classical.choice/Quot.sound）、禁止 `sorry`/`native_decide`/自定义公理、CI 与独立 gate；按阶段 0 冻结范围执行。
- [x] 证明层/生成文件纳入工具验收、registry 记录格式和 gate 重跑流程按阶段 0 冻结边界执行；具体格式在实现阶段评审。

## 4. 仍待实现（阶段 1–5；当前均未完成）

### 4.1 工具实现（当前仅 bootstrap）

- [ ] profile/schema 加载、hash/版本校验、路径规范化；
- [ ] Clang 21.1.8 外部进程调用、有效 flags/defines 记录、禁止 flags 检查；
- [ ] P1 AST 规范化器/源 span/loop ID/typedef 解析、P1 资格检查；
- [ ] 源/契约/profile 哈希绑定、contract region/alias/loop measure 完整性和访问一致性检查；
- [ ] canonical AST JSON 与受信任 `canonical.ast.lean` 输出；
- [ ] 不受信任 lifter 的 Lean model 和 translation-validity obligations 输出；
- [ ] validate/manifest/check 命令；诊断/退出码；确定性输出；可选 Lean 证明检查；
- [ ] 不产生任何 accepted/verified 自报；不写正式 L2 registry。

### 4.2 测试与验收

- [ ] `tools/NexusLift/tests/fixtures/p1/` 正向/负向 fixture 实际文件与测试本地 Lean 规格/证明；
- [ ] CTest/验收脚本 `scripts/check_nexuslift_acceptance.py`（拟新增）；
- [ ] 正/负 fixture 覆盖矩阵、错误码断言、proof-negative UB/终止 fixture；
- [ ] 确定性、schema/JCS、来源/契约哈希、tamper、源代码改变、toolchain/profile 错误测试；
- [ ] 构建/安装/依赖隔离（Clang/LLVM/Lean 不链接、主库构建不受影响）、无预编译二进制检查；
- [ ] 阶段 5 完整验收运行与独立记录。

### 4.3 Lean/证据层

- [ ] 创建 `formal/proofs/NexusLift/` 受信任 P1 语义模块（Types/Word/Memory/Contract/Safety/Semantics/Translation 等）；
- [ ] P1 AST 的受信任 Lean 编码与哈希/来源绑定；
- [ ] 翻译有效性定义与定理接口；L2 refinement 接口与现有 L1 模型集成；
- [ ] `NexusForceProofs` 库/构建目标及 CI；
- [ ] 扩展公理审计到证明层；新增 L2 registry/gate（当前无 L2 registry；现有 L1 登记约 1162 条）；
- [ ] 独立 gate 证明检查与登记流程；不能由 NexusLift 自己完成。

### 4.4 集成事项

- [ ] 现有 bootstrap CLI 的 `--help`/`--version` 和“未实现命令 exit 1”与目标 CLI 契约不一致；实现阶段需按 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md) 更新并测试。
- [ ] 主设计报告不被本阶段修改；新冻结规则的后续调整应记录到本清单/文档/profile，并由 lead 决定是否需要更新设计报告。

## 5. 阶段 0/5 退出状态

| 阶段门禁 | 状态 | 说明 |
|---|---|---|
| 阶段 0：设计冻结 | **lead 已复核通过，待实现/阶段 5 验证** | 2027-01-01 lead 复核通过 p1 hash 与四个 schema，接受 §3 全部冻结项为 v1.0/P1 实现边界（在用户批准的 version gate/v1.0 P1 范围内；非用户逐项批准）；阶段 0 最终化只更新元数据/状态/README 并重算 hash。 |
| 阶段 5：工具 v1.0/P1 验收 | **未开始** | 工具仍仅 bootstrap；无 fixture、Lean proof 层/审计或独立验收记录；阶段 1 Lean 语义实现待启动。 |

详细阶段 0/5 退出标准见 [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md) §8。阶段 0 已完成 lead 复核/冻结；阶段 5 尚未开始。**不得把阶段 0 冻结写成工具已实现、阶段 5 验收通过或 M1R/M2 L2 已启动。**

> **实现进度记录（2027-01-01，lead）**：阶段 1 的基础 Lean 语义里程碑已复核（`NexusForceProofs` 独立库、85 个声明、本地公理集符合政策；完整执行语义仍未完成）；阶段 2 的 Clang/P1/contract/inspect 与 JSON canonical 前端核心已落地，`extract` 的 accepted 路径因受信 `canonical.ast.lean` 未接入而保持失败关闭，fixtures 与验证脚本仍需纳入仓库测试。`canonical-ast.schema.json` 的 `lvalue_expr` 无效 `$ref` 已作冻结后勘误（不改变 schema 版本/profile hash）。callee contract 覆盖仍是未决缺口；阶段 5 工具验收未开始。

## 6. 风险与下一步

1. **P1 边界过窄的风险**：simple struct 只能 by value；P1 调用不接受指针实参；所有 references/pointer-to-struct 拒绝。这会使 `ct_point`/`ct_mont_context` 相关函数、M2 类、bigint 和点运算无法进入 P1。阶段 0 已由 lead 在用户批准的 version gate/v1.0 P1 范围内接受此边界；未来扩大范围必须走后续版本并显著增加语义/契约/证明面。
2. **契约/loop ID 编写的可用性风险**：每个 loop 都要人工 measure 和 loop id/span；作者可借助 `inspect` 发现缺失事实，但工具不能代替规格。需要工具可用性和测试。
3. **信任边界风险**：JSON AST 与 Lean AST/契约表示的对应性仍由前端 TCB 承担；若以后要降低 TCB，需要形式化编码/解析机制。见 [LEAN_INTERFACE.md](LEAN_INTERFACE.md)。
4. **profile hash 维护风险**：阶段 0 冻结后任何 profile 改动会改变 hash，所有引用/验收记录需重算；不得只改 `integrity.sha256` 而未重算/评审。
5. **并发集成风险**：本阶段已更新 README 状态并冻结 specs/profiles/docs，但 bootstrap CLI 与后续实现由其它工作线继续；实现阶段仍需统一 CLI 错误码、命令集合、profile/schema 加载与 README 能力描述。
6. **下一步**：阶段 0 冻结已完成；lead 将启动阶段 1（P1 Lean 形式语义实现），实现线按 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md) 与 [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md) 展开后续阶段；阶段 5 尚未开始。在这些工作完成并取得独立 gate 记录之前，无工具验收、无官方 L2。
