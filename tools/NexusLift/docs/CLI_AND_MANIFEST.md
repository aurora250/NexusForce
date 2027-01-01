# NexusLift CLI 与 Manifest 契约（v1.0 目标）

> 日期：2027-01-01  
> 状态：**阶段 0 契约已由 lead 复核通过并冻结（在用户批准的 version gate/v1.0 P1 范围内；非用户逐项批准），待实现阶段验证；工具尚未实现，阶段 5 尚未开始**。当前 `tools/NexusLift` 只有一个 bootstrap CLI：实现 `--help`、`--version`，其余命令返回“尚未实现”。本文冻结的是 v1.0 目标契约，不是当前行为。  
> 关联：[`P1_PROFILE.md`](P1_PROFILE.md)、[`CANONICAL_AST.md`](CANONICAL_AST.md)、[`LEAN_INTERFACE.md`](LEAN_INTERFACE.md)、[`TOOL_ACCEPTANCE.md`](TOOL_ACCEPTANCE.md)、[`STAGE0_CHECKLIST.md`](STAGE0_CHECKLIST.md)。  
> 机器 schema：canonical AST [`../profiles/canonical-ast.schema.json`](../profiles/canonical-ast.schema.json)，contract [`../profiles/contract.schema.json`](../profiles/contract.schema.json)，manifest [`../profiles/manifest.schema.json`](../profiles/manifest.schema.json)，diagnostics [`../profiles/diagnostics.schema.json`](../profiles/diagnostics.schema.json)。

## 1. 证据地位

**NexusLift 的所有命令、退出码、stdout JSON、生成的 Lean model/obligations、canonical AST、manifest、validation/check 诊断都只是候选产物，不是 L2 证据。** 只有以下条件同时满足，一个函数才可进入官方 L2 登记：

- Lean kernel 接受翻译有效性定理；
- Lean kernel 接受相对于现有 L1 模型的 L2 精化定理；
- 规格/契约/假设已人工评审；
- 独立 gate（不是 NexusLift 自己）完成哈希、源码、profile、工具链、公理与覆盖检查；
- 满足 M1R/L2 相应阶段门禁。

`translator/lifter 不受信任`：`lift` 的产品必须由 Lean 证明检查，不能因为工具退出 0、manifest 写着 candidate、或者二进制签名而成为证据。`canonical.ast.lean`/P1 语义/Lean AST 的信任边界见 [LEAN_INTERFACE.md](LEAN_INTERFACE.md)。

## 2. 命令集合

v1.0 目标命令（全部属于工具验收范围；详见 [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md)）：

| 命令 | 目的 | 是否产生候选文件 |
|---|---|---|
| `inspect` | 判断函数是否符合 P1；检查契约是否完整；只做诊断 | 否 |
| `extract` | 受信任前端生成 canonical AST JSON + Lean AST 编码 | 是（canonical.ast.json / canonical.ast.lean） |
| `lift` | 不受信任 lifter 生成 Lean 模型 + 翻译有效性义务 | 是（lift.model.lean / lift.obligations.lean） |
| `validate` | 对已有 bundle 做静态一致性/哈希/契约/来源绑定检查 | 否（仅诊断） |
| `manifest` | 为候选 bundle 生成 manifest | 是（manifest.json） |
| `check` | bundle 一致性检查；可选调用固定版本外部 Lean/Lake 做本地证明诊断 | 否（仅诊断；可写检查报告） |

全局：

- `NexusLift --help` / `-h` → stdout 帮助，退出 0。
- `NexusLift --version` / `-V` → stdout 版本；`--version --json` 输出机器可读版本字段（见 §6），退出 0。
- 未知命令/错误选项 → exit 2（目标契约；bootstrap 目前为 1）。
- 所有命令不得修改产品源码、正式 Lean 模型、`formal/registry` 或主证据文件；只读取输入、写入用户指定的 bundle 目录。

## 3. 通用输入/路径约定

- **仓库根**：工具以仓库根解析相对路径。仓库根默认从当前目录向上寻找 `.git`；可用 `--root <path>` 显式给出。所有记录到 artifact 的路径必须是仓库相对 POSIX 路径（无绝对路径、无 `..`、使用 `/`）。在仓库外或无法确定 root 的输入拒绝。
- **源**：`--tu <path>` 验证翻译单元、`--function <qualified-name>` 入口函数。P1 v1.0 一次处理一个入口函数及其调用闭包；其它未选中代码可存在于 TU，但不得有编译错误且不参与 P1 资格判定。
- **profile**：`--profile <path>` 必须指向版本匹配的 [p1.json](../profiles/p1.json)；工具必须验证 `profile_id`、`profile_version`、`schema_version`、`integrity.sha256`。文件无法读取/JSON 不合法/schema 版本无法解析归 exit 2；可解析但 id/version/hash 与工具期望不匹配归 exit 1（`NL-PROFILE`）。
- **契约**：`--contract <path>` 指向人工编写的 [contract schema](../profiles/contract.schema.json) JSON；`inspect` 可选（缺失时报告缺少契约，exit 1），其它产生/检查 AST 的命令必须提供。契约文件缺失/JSON 不合法/结构 schema 错误归 exit 2；可解析但语义完整性/绑定不符归 exit 1。
- **编译参数**：`--compile-args <path>` 可选，指向 JSON 数组文件，包含追加的 Clang 参数（include、define 等）。Profile 要求的 `-std=c++20`/target 会生效，禁止的 flags 会被拒绝；所有有效 flags/defines 记录到 canonical AST/manifest。`--clang <path>` 可选；缺省寻找 `clang++`，版本必须严格为 21.1.8，否则 exit 3 + `NL-TOOLCHAIN`。
- **bundle 目录**：`--bundle-dir <path>` 是选定函数的候选产物目录（bundle），必须位于仓库根内（例如 `tools/NexusLift/build/` 或 `.tmp/`）；根外的 bundle 目录被拒绝，也不写入正式 `formal/`。文件均按固定名字写到该目录：
  - `canonical.ast.json`、`canonical.ast.lean`（extract）
  - `lift.model.lean`、`lift.obligations.lean`（lift）
  - `manifest.json`（manifest）
- **JSON 输出**：`--json` 使命令把 diagnostics 文档（`diagnostics.schema.json`）写到 stdout；默认输出人类可读摘要。标准错误用于工具/系统级错误信息。输出必须确定性（无 timestamp、无绝对路径、无语义无关的 map 顺序）。
- **失败关闭**：任何不支持的结构、缺失/不一致的契约、profile/hash/源绑定错误、不完整函数闭包都不能被静默忽略，不得生成 accepted AST/model。工具不得“修复”契约或自行添加缺失事实。

（具体参数解析的错误归 exit 2；领域拒绝归 exit 1；外部工具链不可用/版本错误归 exit 3；内部错误/IO 归 exit 4。见 §5。）

## 4. 各命令输入/输出

### 4.1 `inspect`

**目标**：在不写任何 artifact 的情况下，报告函数是否落在 P1、需要哪些契约事实、缺少哪些事实。它不验证证明，也不产生 L2 证据。

- 输入：`--tu`、`--function`、`--profile`，可选 `--contract`、`--compile-args`、`--clang`、`--json`、`--root`。
- 输出：诊断（human 或 `--json` diagnostics 文档）。**不写 bundle 文件**。
- 契约可选的原因：loop id 由规范化器按源顺序生成，作者可先通过 inspect 看到 loop/指针/缺失契约诊断，再编写契约。缺少契约/不完整契约时退出 1；不能据此生成 accepted AST。
- 退出码：0 表示在已有输入下 P1 资格/契约完整；1 表示被拒绝/契约不完整；2/3/4 见 §5。
- `inspect` 也不允许产生“已验证”或“可接受 L2”字样。

### 4.2 `extract`

**目标**：调用固定 Clang + 受信任规范化层，生成 canonical AST。

- 输入：`--tu`、`--function`、`--profile`、`--contract`、`--bundle-dir`，可选 `--compile-args`、`--clang`、`--json`、`--root`。
- 输出：
  - 若为 accepted：`canonical.ast.json`（status accepted）和 `canonical.ast.lean`（受信任前端产生的 Lean AST 编码；见 LEAN_INTERFACE），不写出 lift 产物；
  - 若在读取源/契约/profile 后判定 P1 拒绝：可写出 `canonical.ast.json`（status rejected、`ast=null`、diagnostics 含 error），以及 `--json` diagnostics；不写 Lean AST。该 rejected 文档不是“部分 AST”，不能用于 lift。
  - 输入/IO/工具链失败：不写 canonical artifact，只输出诊断/错误。
- 退出码：0 = accepted 并写全产物；1 = P1 拒绝/契约不完整（若写出 rejected canonical AST）；2/3/4 按 §5。
- 不得把受信任的 Lean AST 生成交给不受信任的 lifter。`canonical.ast.lean` 必须来自同一受信任规范化的 AST；其哈希与 JSON AST 一起进入 bundle/manifest。

### 4.3 `lift`

**目标**：由不受信任的 lifter 生成候选 Lean 模型和翻译有效性义务。

- 输入：`--bundle-dir`、`--profile`、`--contract`，可选 `--json`、`--root`（读取 bundle 中已 accepted 的 `canonical.ast.json`/`canonical.ast.lean`；不得从未验证的外部 AST 进行）。
- 输出：`lift.model.lean`、`lift.obligations.lean`。后者至少包含待证明的类型/定理声明或证明义务；其内容是否完整由证明层检查。**不生成“已证明” proof/证书；不写正式 `formal/`。**
- 若 canonical AST 不是 accepted、hash 不匹配、契约不匹配：exit 1，无 lift 产物。
- 退出码：0 = 产物生成（仍是候选）；1 = 输入不允许/拒绝；2/3/4 按 §5。
- 工具不得自行把生成的 Lean model/obligation 注入 `formal/` 或 registry。

### 4.4 `validate`

**目标**：对已有 bundle 做静态一致性检查（不运行 Lean）。它与 `inspect` 的区别是：`inspect` 面向源函数资格；`validate` 面向已生成 artifact 的完整性、哈希、来源/契约绑定、结构 schema、artifact 角色和 manifest 前置条件。

- 输入：`--bundle-dir`、`--profile`、`--contract`，可选 `--json`、`--root`。
- 输出：诊断；不修改 artifact（不自动“修复”manifest/AST）。
- 检查至少包括：JSON schema 版本；canonical AST/manifest integrity sha；profile/hash；contract/hash；源码文件哈希仍匹配；canonical AST/contract 绑定；文件存在与角色；accepted/rejected 状态规则；必需 Lean AST 文件存在且哈希与记录一致（对 lift 输入）；无未支持的节点/属性；禁止的 manifest/candidate 字段（例如工具不得伪造 accepted）。
- 退出码：0 = 静态检查通过；1 = 失败；2/3/4 按 §5。
- 这不证明任何 Lean 定理，也不运行生成代码；它不能代替独立 gate。

### 4.5 `manifest`

**目标**：为候选 bundle 生成机器可读的候选 manifest。

- 输入：`--bundle-dir`、`--profile`、`--contract`，可选 `--json`、`--root`。
- 输出：`manifest.json`（schema：[manifest.schema.json](../profiles/manifest.schema.json)）。它记录：
  - `schema_version`；
  - `artifact_class = "candidate"`（固定，工具不能写 accepted/verified）；
  - `tool`、`profile`、`function`、`source`；
  - `contract`（schema_version/path/sha256）；
  - `functions`（闭包函数 qualified names）；
  - `inputs`/`outputs`（角色、路径、sha256、可选 schema_version）；
  - `integrity`。
- `functions`/`source`/`profile`/`contract` 必须与 bundle 内 canonical AST 绑定；输出 artifact 的 hash 必须重新计算，不能只抄写自报值。
- 若 bundle 里存在 accepted AST、Lean AST 编码、lift model/obligations 等，manifest 应列出其角色与 hash；不存在的候选不得伪造。
- 退出码：0 = manifest 写出；1 = bundle 不完整/候选不一致；2/3/4 按 §5。
- manifest 不是证明；只是 provenance/完整性索引。最终 L2 证据还需要独立 gate 的 accepted 记录。

### 4.6 `check`

**目标**：本地诊断/验收辅助。它**不是**官方 gate，不能替代独立证据 gate。

- 输入：`--bundle-dir`、`--profile`、`--contract`，可选 `--proof-root <path>`、`--proof-target <name>`、`--lake <path>`、`--lean <path>`、`--json`、`--root`。
- 默认执行 `validate` 的静态检查；若提供 `--proof-root`，则用固定版本的外部 Lean/Lake 对指定 proof target 编译/检查候选证明，并报告结果。具体 proof 目录、目标名、公理审计扩展由 [LEAN_INTERFACE.md](LEAN_INTERFACE.md) 定义；NexusLift 不链接 Lean。
- `check` 不写 accepted/已验证状态；只输出 diagnostics（可选 `--json`）。外部工具退出码/日志仅作诊断依据。
- 没有 `--proof-root` 时，输出应明确建议“仅在静态模式；证据必须由独立 gate 重跑”；该次运行不能作为工具验收的 proof-check 证据。工具验收要求启用并跑通证明检查。
- 退出码：0 = 所有请求的检查通过；1 = 静态或证明检查失败；2 = 缺少/非法检查参数；3 = Lean/Lake 不可用或版本不匹配；4 = 内部/IO 错误。
- 官方 gate 必须由独立脚本/CI 重新执行并登记；不能用 `NexusLift check` 的退出码替代。

## 5. 退出码（规范）

| 退出码 | 含义 | 例子 |
|---|---|---|
| 0 | 成功完成；若为检查命令则所有请求的检查通过 | accepted extract；validate/check 通过；manifest 写出 |
| 1 | 命令完成但发生领域拒绝/检查失败 | P1 拒绝；契约不完整；write alias；profile id/version/hash 不匹配；源/契约 hash 绑定失效；proof check 失败 |
| 2 | 命令调用/输入/配置错误 | 未知选项/命令；缺少必需参数；输入读取失败/JSON 不合法/JSON schema 不合法；非法路径/root；不支持的输入 schema 版本 |
| 3 | 必需外部工具链不可用或版本/环境不匹配 | Clang 非 21.1.8；目标/标准不匹配；禁止 flags；lake/lean 缺失或版本不符 |
| 4 | 内部错误或输出 I/O 失败 | 意外异常、无法写 bundle、内部不变量失效 |

说明：

- 退出码与诊断 `severity` 不一一对应：例如 `inspect` 对 P1 拒绝通常同时给 error 诊断和 exit 1；CLI 用法错误通常是 stderr + exit 2（可能没有完整 diagnostics JSON）。
- `current bootstrap`：目前只实现了 `--help`/`--version`，未实现子命令时返回 1；它不满足本表，不能作为 v1.0 验收对象。
- 对同一输入、同一固定工具链，退出码和诊断内容必须确定；不要在错误消息中加入绝对路径、时间戳或随机 ID。

## 6. 版本字段

### 6.1 工具版本输出

`NexusLift --version` 可输出人类可读版本；`NexusLift --version --json`（目标接口）输出至少以下字段：

```json
{
  "schema_version": "1.0.0",
  "tool": {"name": "NexusLift", "version": "0.0.0-bootstrap", "source_commit": "<git-commit>"},
  "profiles": [{"id": "p1", "version": "1.0.0", "sha256": "257ca71f33ede32637da2149fbebca73bfe91a6ce1c72505e32c3be860ae94f7"}],
  "artifact_schemas": {
    "canonical_ast": "1.0.0",
    "contract": "1.0.0",
    "manifest": "1.0.0",
    "diagnostics": "1.0.0"
  },
  "commands": ["inspect", "extract", "lift", "validate", "manifest", "check"],
  "expected_toolchain": {
    "clang_version": "21.1.8",
    "target_triple": "x86_64-unknown-linux-gnu",
    "cxx_standard": "c++20",
    "lean_toolchain": "4.37.1",
    "mathlib": "v4.37.1"
  }
}
```

- 当前 bootstrap 只输出纯文本，不支持 `--json`；这些字段是 v1.0 目标，不是当前实现事实。
- `source_commit` 必须是构建工具时的源码提交；证据中必须是干净提交、不能写 `unknown`（manifest/AST 也一样，工具应拒绝 unknown 作为 L2 输入）。
- `profiles`/`artifact_schemas`/`commands` 反映工具内建的版本；工具读取实际 profile 时还必须校验 profile 的 hash 与 schema 版本。
- 不记录构建时间戳。

### 6.2 Artifact 文档中的版本字段

- canonical AST：`schema_version` + `profile` + `tool` + `source.compile` + `contract.schema_version`/hash + `integrity`。
- contract：`schema_version`、`profile`；其 SHA-256 由 AST/manifest 引用。
- manifest：`schema_version` + `artifact_class`（candidate）+ `tool` + `profile` + `source` + `contract` + `functions` + artifacts + `integrity`。
- diagnostics：`schema_version` + `tool` + `profile`（可选）+ `subject`（可选）+ `diagnostics` + `summary`。诊断没有 self-integrity；需要持久化时由 manifest/CI 记录文件 hash。

## 7. Manifest 说明

Manifest schema 见 [`../profiles/manifest.schema.json`](../profiles/manifest.schema.json)。关键约束：

- `artifact_class` 固定 `candidate`；**没有 accepted/verified 字段**。任何工具自报的“verified”都无效。
- `profile`/`source`/`contract`/`function`/`functions` 必须与 bundle 中 canonical AST 一致，并覆盖完整调用闭包。
- `inputs` 角色允许 `contract`、`canonical_ast`、`proof`、`other`；`outputs` 角色允许 `canonical_ast`、`canonical_ast_lean`、`lean_model`、`translation_obligations`、`validation_report`、`check_report`、`diagnostics`、`other`。
- `outputs` 至少一个；每个 artifact 记录相对路径（repo-relative）、SHA-256；有 schema 的 JSON 记录 schema_version。
- `manifest` 自身用 `integrity`（SHA-256/JCS，覆盖除自身 integrity 外全部字段）防止意外修改；但这只是完整性/来源元数据，不是证明。
- 独立 L2 gate 应重新计算 artifact/源/契约 hash，检查 Lean 定理，再产生自己的 accepted 记录（当前没有该登记实现）。

## 8. 确定性与来源绑定

- 同一输入、同一固定工具链、同一工具源码重复运行，必须产生相同的语义内容与相同 JCS hash；工具验收比较 canonical/JSON 的 JCS hash，并检查无时间戳/绝对路径/随机字段。
- 所有 artifact 中的路径为仓库相对 POSIX 路径；根之外的输入拒绝。
- `source` 必须包含翻译单元、全部参与的项目文件和有效编译参数；profile/契约/source 任一改变使旧 canonical AST/manifest/changed evidence 失效。
- 工具构建的 Clang/Lean/Mathlib/CMake/编译器版本和工具源码提交必须记录在 manifest/CI 日志中；工具链升级后必须重新生成/验收。
- 预编译二进制不作为仓库主体交付物；即使将来发布，也不能替代源码重建与 proof gate。
- 生成文件/工具已执行的检查不得只存在于个人本地目录；最终证据必须绑定干净候选提交并在 CI/独立 gate 重跑。

## 9. Bundle 文件与证物分类

| 文件/对象 | 生成方 | 信任地位 | 是否 L2 证据 |
|---|---|---|---|
| Clang 前端/AST 规范化层 | NexusLift `extract` | 受信任前端（残余 TCB） | 否 |
| `canonical.ast.json` | `extract` | 规范化源表示；受信任前端输出 | 否（是语义输入/绑定） |
| `canonical.ast.lean` | 受信任前端 `extract` | Lean AST 编码；受信任前端输出 | 否（是形式语义输入） |
| `lift.model.lean` | 不受信任 lifter | 候选模型；需翻译有效性定理检查 | 否（候选） |
| `lift.obligations.lean` | 不受信任 lifter | 候选义务/证明脚手架 | 否（需 kernel 检查） |
| `manifest.json` | `manifest` | provenance/candidate | 否 |
| diagnostics | 各命令 | 诊断 | 否 |
| Lean translation-validity theorem | 人工/工具候选 → kernel | 受信任前端的 AST + Lean 语义 + kernel 检查 | 是（在规格/TCB评审成立时） |
| L2 refinement theorem | 人工/工具候选 → kernel | 对 L1 模型的精化 | 是（在规格/TCB评审成立时） |

## 10. 当前实现与验收

- 当前 `tools/NexusLift` 只有 bootstrap CLI：`--help`/`--version` 和“命令未实现”诊断；没有 profile 加载、Clang AST、契约检查、canonical AST、lift、manifest、check 或 Lean 集成。本文档定义的目标不能算已实现。
- 工具验收的 fixture、命令、退出码检查与阶段 0/5 退出标准见 [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md)。**在工具 v1.0/P1 验收前，任何 P1 函数（包括 ct_add）都不能进行官方 L2 申报。**
- CLI/版本/退出码的任何改变必须更新本文和 `p1.json`/相关 schema 的版本；阶段 0 检查清单中保持未实现项标记。
