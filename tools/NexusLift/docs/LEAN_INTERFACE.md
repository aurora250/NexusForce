# NexusLift ↔ Lean 证据接口（阶段 0 冻结）

> 日期：2027-01-01  
> 状态：**阶段 0 的库名、模块根、目录布局、受信任前端 AST/契约编码方向与公理审计扩展范围已由 lead 复核通过并冻结（lead 在用户批准的 version gate/v1.0 P1 范围内接受，非用户逐项批准），待阶段 1 实现与验证**。尚未创建 `formal/proofs/NexusLift/`、尚未实现接口、尚未扩展公理审计；当前没有 NexusLift 产生的 L2 证据。  
> 关联：[`P1_PROFILE.md`](P1_PROFILE.md)、[`CANONICAL_AST.md`](CANONICAL_AST.md)、[`CLI_AND_MANIFEST.md`](CLI_AND_MANIFEST.md)、[`TOOL_ACCEPTANCE.md`](TOOL_ACCEPTANCE.md)、[`STAGE0_CHECKLIST.md`](STAGE0_CHECKLIST.md)。

## 1. 目标与原则

1. P1 的**源语义、UB/终止判定、翻译有效性关系**由项目自研并在 Lean 中定义；它们不是由不受信任的 NexusLift 代码定义。
2. 不受信任的 translator/lifter 只产生候选 Lean 模型/证明/义务；最终由 Lean kernel 与独立 gate 检查。
3. 源侧形式语义必须作用于**受信任的前端 AST 编码**，不能只作用于一个由不受信任 lifter 自己声称的 AST；否则“翻译有效性”证明只是在证明一个可能被替换的程序。
4. Lean kernel 只检查证明项；P1 语义/契约/翻译有效性定义、人工规格和 L1 模型仍然需要人工评审。公理审计只限制证明依赖的公理，不验证定义是否符合意图。
5. 本阶段（阶段 0 冻结）不修改 `formal/` 代码、不新增 Lean 定理、不创建 L2 登记；下面是冻结边界内的实现接口与验收边界。

## 2. 库、根模块与目录（阶段 0 冻结）

### 2.1 名称与布局（阶段 0 冻结）

- **Lean/Lake 库名（阶段 0 冻结）**：`NexusForceProofs`（由 `formal/lakefile.lean`/等价配置新增的独立 `lean_lib` 或独立构建目标；具体 Lake 配置由形式化负责人确认）。
- **模块根（阶段 0 冻结）**：`NexusLift`；源文件根为 `formal/proofs/NexusLift.lean`，子模块在 `formal/proofs/NexusLift/`。
- 现有 `NexusForce` 模型库保持独立：**P1 语义/证明库可以 import `NexusForce.Crypto.*`，但 `NexusForce` 模型库不得 import `NexusForceProofs`/`NexusLift` 证据层**，以免循环依赖和把未检查证据引入模型构建。
- 目标构建命令：`lake build NexusForceProofs`（需在 CI 显式执行；当前不存在该库，命令是阶段 1 起的目标）。

模块/文件布局（阶段 0 冻结的目录/信任方向；精确文件划分在阶段 1 落地评审）：

```text
formal/proofs/
  NexusLift.lean                         # 受信任 P1 语义的根（不 import 未接受证据）
  NexusLift/
    P1/
      Types.lean                         # canonical 类型/struct/函数签名
      Word.lean                          # 8/16/32/64 unsigned word 语义、转换
      Memory.lean                        # 局部内存、外部 region、指针参数、索引
      Contract.lean                      # region/alias/loop measure 的 Lean 表示与合法性谓词
      Safety.lean                        # UB/no-UB/访问/终止谓词
      Semantics.lean                     # 表达式、语句、函数、调用闭包语义
      Translation.lean                   # 翻译有效性定义（AST vs 生成模型）
      L2.lean                            # 与现有 L1 模型的精化关系接口（如需独立模块）
    Ast/
      CtAdd.lean                         # 受信任前端生成的 Lean AST 编码（与 JSON AST 同源绑定）
      ...
    Generated/
      Model/
        CtAdd.lean                       # 不受信任 lifter 生成的候选模型
    Validation/
      CtAdd.lean                         # translation-validity 定理/证明
    Specs/
      ...                                # 人工评审的规格（测试本地或 L1/L2 规格）
    L2/
      CtAdd.lean                         # L2 refinement 定理/证明；正式登记须经 gate
    Fixtures/
      ...                                # 工具验收 fixture 的 Lean 证明/规格（非项目 L2）
    Evidence.lean                        # gate 根模块（只 import 已接受/待验收的证据模块）
```

- 上述函数名 `CtAdd` 只是命名示例；不使用未经验证的函数名做正式登记。
- `NexusLift/Generated/Model/` 下都是**候选**；`NexusLift/Validation/`、`NexusLift/Specs/`、`NexusLift/L2/` 中的文件在 kernel 通过后也仍需人工评审/独立 gate 登记。不存在“生成即接受”的模块。
- `NexusLift.lean`（P1 语义根）不应为了构建证明而隐式 import 未接受的 generated/proofs，否则信任边界会混淆；gate 通过 `NexusLift.Evidence` 或显式目标检查待验收证据。
- Lake 的 `srcDir`/roots 具体写法需形式化负责人确认；若一个仓库库不能干净地容纳 `formal/proofs`，宁可增加独立库/CI 目标，也不要让模型库反向依赖证明库。

### 2.2 前端 AST 的受信任编码（关键信任要求）

P1 语义必须在 Lean 中接收一个结构化的 AST（例如 `NexusLift.P1.Ast`），不是直接对 JSON 文本做未经验证的求值。阶段 0 冻结的信任链：

1. `extract` 的受信任部分（Clang 21.1.8 + 规范化的 C++ 前端）从内部规范化 AST 同时生成：
   - `canonical.ast.json`（本文 schema）；
   - `canonical.ast.lean`（受信任的 Lean AST 编码，模块 e.g. `NexusLift.Ast.<Fn>`）。
2. `canonical.ast.lean` 是**前端 TCB 输出**，不是不受信任的 lifter 产物；其生成代码经过评审，需与 JSON AST 同源、确定性、哈希绑定。
3. 不受信任的 `lift` 读取已确认的 canonical AST/Lean AST，生成候选模型和翻译义务；它不能替换/重新声明源 AST。
4. 独立 gate 校验 `canonical.ast.json`、`canonical.ast.lean`、工具/版本、source/contract/profile 哈希、以及证明定理实际使用的 AST/模型；对不上就拒绝。
5. 这仍有残余 TCB：前端（含 JSON 与 Lean AST 两种输出的对应性）没有被形式化验证。我们接受此残余 TCB，但不允许把不受信任的 lifter 加入“源 AST 来源”以扩大 TCB。未来如果要把它从 TCB 移除，需要 Lean 侧 JSON parser/encoder 或经核验的前端/编码器，属于独立研究/版本工作。

同理，**人工 sidecar contract 的 Lean 表示**也必须来自受信任/已评审的编码（或人工逐项转录并 diff 评审），不能让不受信任 lifter 自由选择/弱化 contract 假设后证明一个更弱的命题。gate 应检查 Lean contract 与 `contract.json` 的对应关系。

## 3. P1 语义接口（需求级）

以下是必须被 P1 形式语义覆盖的接口面；具体 Lean 定义/类型由形式化实现确定，本条目不声称已有实现。

### 3.1 类型与值

- canonical 标量 `bool`、`uint8/16/32/64` 的位宽语义；`bool` 逻辑值语义；无 signed 对象类型。
- 简单 struct：字段标量/一维数组；全字段默认初始化；按值参数/返回/复制/赋值；字段与数组元素访问；不依赖 ABI 布局。
- 一维固定数组：元素为允许的无符号标量，长度为正；只支持局部对象和 struct 字段。
- 类型转换/整数提升：P1 只允许无符号语义；前端已按 P1 无 signed promotion 规则筛选。形式语义必须对允许的转换（含 `static_cast`、隐式无符号转换/扩宽/赋值截断、整数 literal 规范类型）给出与目标/C++20 一致的结果。
- 指针参数/外部 region 的长度、元素类型、访问模式、别名和 nullability 来自人工契约；指针只有索引读/写，无算术/比较/转换。

### 3.2 状态、内存与结果

语义至少需要：

- 局部对象状态（标量、struct、数组）；
- 外部 region 状态（指针参数身份、长度、元素值、访问权限/别名关系）；
- 函数参数/返回值/调用栈（P1 闭包无指针调用、无递归）；
- 确定性求值；无异常/无分配/无并发；
- UB 结果/失败（越界、解引用 null/length=0、除零、非法移位、访问超契约、缺失 return 等）；
- 终止/发散结果。终止不是未定义的；每个循环的 measure 由契约提供，证明必须展示 measure 严格递减。

建议将核心值域/结果设计为类似（伪代码，接口示意，不是实际 Lean 代码）：

```text
Outcome α := ok (α) | ub | diverge
```

- `ub` 必须与“正常返回”可区分；不允许把 UB 当任意值或任意终止。
- 正常终止要求满足终止契约；`diverge` 是有意的语义结果/需要证明排除，不能被当作证明成功。
- 语法/P1 资格检查不是语义执行；例如除零/越界函数可被 P1 接受，但证明必须展示无 UB 或给出明确前置条件。

### 3.3 函数与调用闭包

- `Semantics.execFunction`/等价接口解释入口函数和其 P1 调用闭包；被调用函数都在闭包中，调用图无环、无指针参数。
- 参数按 P1 允许的值传递语义；结构体按字段复制；无隐式外部副作用。
- 每个函数的契约（regions/aliases/loops）作为前置条件/终止契约；证明必须使用**完整契约**。
- 缺少 return 的路径、调用 callee 的 UB/不终止、以及调用前置条件未满足都必须被语义覆盖。

### 3.4 契约和终止的 Lean 表示

- `Contract` 必须表示 sidecar 中的 `regions`、`aliasing`、`loops`、loop measure 和被调用函数的契约闭包。
- 需要一个 `ContractValid`/`ContractMatches` 谓词将人工 sidecar 与 AST 的指针参数、loop id/span 对齐；这个谓词是受信任前端的输入/评审对象，不由 lifter 定义。
- 终止证明义务以“对于契约中每个 loop，在循环条件为真时 measure 严格递减，且循环最终退出”等可检查形式表达；不能使用固定 fuel/有限展开作为证明。
- 外部 region 的 initialized/valid/alignment/alias 假设必须列明；write-only 访问规则由 access 声明和语义强制。

## 4. 翻译有效性接口（核心）

### 4.1 定义形态建议

受信任 P1 语义应给出一个明确的翻译有效性关系，例如（名称/类型为建议）：

```text
NexusLift.P1.Translation.Valid (ast : Ast.Program) (model : Model.Program) : Prop
```

并要求 `model` 在语义上实现 `ast`：

- 对闭包中的每个函数，在所有满足契约前置条件、无 UB、终止的输入上，源 AST 与生成模型给出相同返回值、相同的合法内存效果（或在 UB/不终止情况下语义关系一致）；
- 调用闭包/函数契约/循环终止义务都在范围内；
- 不允许模型额外假设（不得弱化 contract）；
- 模型对任意输入的行为由受信任语义定义/关系判定，不能只测若干样例。

接口细节（如是否采用精化关系、迹语义或全定义域函数相等）由形式化负责人在实现阶段确定；但必须覆盖上述范围，不能把“翻译有效性”退化为“生成的 Lean 文件语法能编译”。

### 4.2 定理/文件命名建议

- 受信任 Lean AST：`NexusLift.Ast.<Function>`（由 `extract` 前端输出；候选引用但来源是受信任前端）。
- 不受信任模型：`NexusLift.Generated.Model.<Function>`。
- 翻译有效性定理：`NexusLift.Validation.<Function>.translation_valid`（或 gate 约定的命名）。
- 包装/证明：定理结论必须连接到该函数实际使用的 AST 与 model 定义，不能仅导入一个未绑定的同名对象。
- 生成/证明文件应由 kernel 检查；工具不得自报“proof passed”。独立 gate 需要验证 theorem 名、哈希、依赖与公理情况。

### 4.3 正向 fixture 的证明责任

- 工具验收正向 fixture 使用**测试本地规格/证明**，证明其 P1 语义/翻译有效性接口正确；这些证明不能当作项目 L1/L2 证据。
- `ct_add` 的工具验收 fixture 可以有测试规格证明其翻译有效性和（测试）功能规格，但官方 M1R L2 必须另行用现有 L1 模型、正式规格和独立 gate；工具验收不得预先登记。
- 翻译有效性证明失败/无法完成不能通过任意放宽规格、增加假设、修改契约或采用 fixed fuel 来“解决”。

## 5. L2 精化接口

在翻译有效性之外，函数级官方 L2 还需要相对于现有 L1 模型的精化定理。建议接口：

```text
NexusLift.L2.<Function>.l2 :
  P1.Model.RefinesL1 (Generated.Model.<Function>) <L1 model/spec> ...
```

实际关系必须由形式化负责人根据现有 `formal/NexusForce` 模型给出（数据表示、输入/输出、副作用、前置条件、函数/模块语义），这里不冻结具体签名。要求：

- 复用现有 L1 模型/规格而不是另造一套私有 L1 规格；如 L1 模型需要扩展，按项目 formal 流程变更并评审。
- L2 定理与 translation-validity 结合，使最终结论针对真实 C++ 源函数（含契约）。
- L2 规格/契约必须人工评审；生成的 L2 证明仍由 kernel/独立 gate 检查。
- 官方 L2 的登记/注册表扩展是单独工作项；当前仅存在 L1 `formal/registry/theorems.json`（1162 条），没有 L2 registry。审计/登记脚本要到阶段 3–5 实现时评审。

## 6. 信任边界与人工评审责任

| 对象 | 定位 | 谁负责/如何检查 |
|---|---|---|
| Clang 21.1.8 前端 | 残余 TCB | 固定版本/来源/可复现环境；不由 Lean 证明 |
| canonical AST 规范化层及 Lean AST 编码器 | 残余 TCB | 项目评审、确定性/哈希/golden 测试；接受残余 TCB |
| P1 语义/UB/终止/翻译有效性定义、contract 语义定义 | 受信任规范 | 形式化负责人+人工评审；kernel 只查语法/引用，不证明定义符合意图 |
| 人工 contract sidecar | 规格 | 人工撰写/评审；工具仅查完整性和一致性，不证明意图 |
| L1 模型与功能性规格 | 既有受信任基线 | 人工评审/既有 formal 流程；新增/修改需评审 |
| Lean kernel / Mathlib | 基础 | 固定版本、公理审计、构建可复现 |
| NexusLift `extract` 的 JSON 与 Lean AST | 受信任前端产物，非证明 | 哈希/来源绑定；评审；不能由 lifter 替换 |
| `lift` 的 lean model/obligations | **不受信任候选** | 仍须翻译有效性/证明 kernel 检查 |
| 工具生成的候选证明/RAG/LLM 输出 | **不受信任候选** | kernel 检查，不得因工具退出 0 而接受 |
| 证明公理使用 | 证明检查 | 扩展后的公理审计；只允许项目政策允许的公理 |
| L2 接受记录 | 人工/独立 gate | 人工评审 + 独立 gate + 登记 |

**不声称完全消除 TCB**：当前没有经过验证的 C++ 解析器/编译器，P1 前端/规范化层仍然是信任根。该残余 TCB 已被用户接受并记录在 [P1_PROFILE.md](P1_PROFILE.md)。

## 7. 公理审计扩展（必须做）

现状（平台快照，供实现线参考）：

- `scripts/check_formal.py` 递归扫描 `formal/**`；新 proof 文件应遵守其现有禁止项检查；
- `scripts/check_formal_axioms.py` 当前只扫描 `formal/NexusForce`，**不覆盖**未来的 `formal/proofs`/证明层；
- `formal/registry/theorems.json` 当前为 L1 定理登记（约 1162 条）；没有 L2 registry；
- `formal/proofs` 尚未创建；没有 `NexusForceProofs` 库。

必须扩展：

1. 将证明层（`formal/proofs` 下受信任语义定义、generated AST/model、validation 证明、spec/L2 证明、fixture 证明等）纳入公理审计；可以让所有新公开定理都被扫描，或建立明确覆盖清单并加断言防止漏网。
2. 保留现有公理政策：证明只允许 `propext`、`Classical.choice`、`Quot.sound`（或项目当前允许列表）；任何新增公理需要单独用户批准，不能默认加入。
3. 禁止 `sorry`/`admit`/自定义 `axiom`/`unsafe`/`implemented_by`/`extern` 等；`native_decide` 不允许作为证明；`bv_decide` 等只要其 axiom 审计仍落在允许列表内且无新增不透明依赖，可在评审后使用（当前小规模本地 `bv_decide` 实验结论不能当作证明层审计通过）。
4. 公理审计必须覆盖生成的 fixture/验收证明，不得只审计“正式”证明；否则工具验收可留下未检查的公理依赖。
5. `NexusForceProofs` 构建纳入 CI 必需项；`check_formal.py`/`check_formal_axioms.py` 必须显式覆盖 proof 库或增加等价脚本；不能只在本地运行。
6. 新增 L2 证据登记（建议新 registry/文件）时，记录：定理名、源函数/契约/规格、翻译有效性定理、L2 定理、工具/Clang/Lean/源码/契约哈希、公理输出、评审/独立 gate 记录；**NexusLift 自身不得写/更新这个 registry**。
7. 公理审计脚本和 formal gate 的变更也必须评审；不能通过修改“允许公理列表”绕过。

## 8. 与工具验收的关系

- [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md) 的 stage 5 验收需要证明层/公理审计扩展与独立 gate 重跑；NexusLift 的 `check` 只能是本地诊断。
- `canonical.ast.lean` 的生成是受信任前端的职责；`lift` 不得自行生成“权威 AST”。JSON/Lean AST 对应性、人工 contract 到 Lean contract 的对应性是独立 gate 必须复核的绑定点。
- 直到上述库/证明/审计实现并经过独立 gate，不能声称任何 P1 函数达到 L2，也不能把 ct_add 工具验收 fixture 称为官方 L2。

## 9. 当前状态

- 本文件记录阶段 0 冻结的库名/模块根/目录、受信任 AST/契约编码方向与公理审计扩展范围；截至阶段 0 未创建任何 Lean 文件，未修改 `formal/`、lakefile、registry、公理审计脚本，未提交。
- 现有 formal 层只含 L1 模型/定理；NexusLift 的 P1 语义、翻译有效性、L2 接口、证明库和扩展审计均待实现（阶段 1 起的实现；工具验收在阶段 5）。
- 阶段 1 实现需由形式化负责人具体落地/确认：Lake 接入配置、前端产生 P1 AST 编码的实现方式、contract Lean 编码的信任方式、`Translation.Valid`/`RefinesL1` 的精确定义与定理命名、公理审计脚本接口和 registry 格式；这些必须在阶段 0 冻结的库名/模块根/目录与信任边界内进行。
