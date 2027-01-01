# NexusLift Canonical AST（P1）规范

> 日期：2027-01-01  
> 状态：阶段 0 规范已由 lead 复核通过并冻结（在用户批准的 version gate/v1.0 P1 范围内；非用户逐项批准），待实现阶段验证；工具尚未实现，阶段 5 尚未开始。  
> 机器 schema：[`profiles/canonical-ast.schema.json`](../profiles/canonical-ast.schema.json)（`schema_version` = `1.0.0`）；规范文档：[`P1_PROFILE.md`](P1_PROFILE.md)；契约 schema：[`profiles/contract.schema.json`](../profiles/contract.schema.json)；诊断 schema：[`profiles/diagnostics.schema.json`](../profiles/diagnostics.schema.json)；manifest schema：[`profiles/manifest.schema.json`](../profiles/manifest.schema.json)。  
> 本文不是 L2 证明，也不构成工具验收通过。

## 1. 目的和边界

Canonical AST 是 NexusLift 的**规范化 C++ 子集源码表示**。它由受信任的 Clang AST 规范化层生成，用于：

- 绑定源文件、profile、契约和编译环境；
- 让 `inspect`/`extract` 给出明确、可审计的 P1 接受/拒绝结果；
- 作为 `lift` 的输入，并让独立 gate 验证输出与输入；
- 与 Lean 侧 P1 语义共同构成翻译有效性的源侧基础（见 [LEAN_INTERFACE.md](LEAN_INTERFACE.md)）。

**重要**：JSON canonical AST 本身不是形式语义，也不是 L2 证据；它只是源侧表示。形式语义和证明在 Lean 中。JSON 到 Lean AST 的受信任编码、Lean 语义和证明边界见 [LEAN_INTERFACE.md](LEAN_INTERFACE.md)。

## 2. 文档外层结构

一个 canonical AST 文档是 UTF-8 JSON 对象；顶层字段（全部必填，schema 禁止额外字段）：

| 字段 | 含义 |
|---|---|
| `schema_version` | 本 schema 版本，当前 `1.0.0` |
| `status` | `accepted` 或 `rejected` |
| `profile` | `{id, version, sha256}`；必须与 [p1.json](../profiles/p1.json) 匹配 |
| `tool` | `{name:"NexusLift", version, source_commit}` |
| `source` | 翻译单元、源文件列表和有效编译参数（见 §3） |
| `contract` | contract sidecar 的 `{schema_version, sha256}` |
| `ast` | `status=accepted` 时为 AST 对象；`status=rejected` 时为 `null` |
| `diagnostics` | 诊断数组；见 §6 与诊断 schema |
| `integrity` | `{algorithm:"sha256", canonicalization:"RFC8785-JCS", sha256}` |

约束：

- `status=accepted`：`ast` 必须是 AST 对象；diagnostics 中不能有 `severity=error` 项（warning/note 允许）。
- `status=rejected`：`ast` 必须为 `null`；diagnostics 至少有一个 `severity=error` 项。
- 失败关闭：部分函数 AST、部分翻译结果、跳过不支持节点的 AST 都不允许。
- 工具产生 rejected 文档时，仍必须记录已知的 profile/source/contract 绑定；无法读取源/契约/工具链等“命令没能运行”的情况使用诊断文档或 stderr/exit code，不伪造 canonical AST。
- `contract` 必填，且其 `sha256` 必须等于实际契约文件的 SHA-256；契约不存在/不匹配时不得进入 accepted。`inspect` 可以在契约缺失时输出诊断，但不能产生 accepted canonical AST。
- `integrity` 的覆盖范围和计算见 §7。canonical AST 不含时间戳、绝对路径、运行随机数或非确定性字段。

## 3. 源绑定（`source`）

`schema_version=1.0.0` 的 `source` 必填：

```json
{
  "translation_unit": {"path": "tools/NexusLift/tests/fixtures/p1/ct_add.tu.cpp", "sha256": "..."},
  "files": [{"path": "src/core/crypto/ct_arith.hpp", "sha256": "..."}],
  "compile": {
    "clang_version": "21.1.8",
    "target_triple": "x86_64-unknown-linux-gnu",
    "cxx_standard": "c++20",
    "flags": ["-std=c++20", "-target", "x86_64-unknown-linux-gnu", "..."],
    "defines": ["..."]
  }
}
```

- 所有 `path` 必须是**仓库根相对的 POSIX 路径**（正斜杠、不以 `/` 开头、不含绝对机器路径）。工具以仓库根（可通过 CLI 指定）规范化路径；解析到仓库外、或包含绝对路径的结果拒绝。
- `translation_unit` 是实际解析的验证翻译单元，必须在 `files` 中（或至少包含相同的 path/sha）。
- `files` 至少包含所有参与所选函数/调用闭包的项目文件与相关项目头；工具应覆盖参与编译的 include 闭包中的项目文件。系统头的环境由固定工具链和 compile recipe 决定并记录。
- `compile.flags` 是**有效 Clang 参数**的规范化列表；`defines` 是命令行的宏定义（排序后记录）；不得包含 profile 禁止的 flags。Flags 的具体顺序是合法输入的一部分，应可重现。
- 源文件哈希是 SHA-256；源文件路径/哈希和 canonical AST 的 AST 内容一起被 `integrity` 覆盖。源文件改变后旧证据必须失效。
- canonical AST 不记录原始 Clang AST JSON 的哈希或预处理器输出的哈希（这些受环境/系统头影响）；前端绑定记录在 manifest 与 CI 的可复现工具链中。若后续需要更强绑定，需另立 schema 版本和评审。

## 4. AST 内容

### 4.1 根节点

`ast` 必填：

```json
{
  "entry_function": "neforce::inner::ct_add",
  "functions": [ ... ],
  "structs": [ ... ],
  "constants": [ ... ]
}
```

- `entry_function` 是入口函数 qualified name；`functions` 至少有一个函数（入口及其 P1 调用闭包），每个函数必须是完整定义；函数按源/依赖顺序排列，名称唯一。
- `structs` 是闭包使用的简单定长 struct 定义（去重；按 qualified name 排序）。
- `constants` 是闭包引用的 namespace-scope `constexpr` 标量常量（去重；按 qualified name 排序）。
- 不允许在根级出现未知字段（JSON Schema `additionalProperties:false`）。

### 4.2 函数与参数

每个 `function` 必填：

```json
{
  "qualified_name": "neforce::inner::ct_add",
  "name": "ct_add",
  "namespace": ["neforce", "inner"],
  "return_type": {"kind": "scalar", "name": "uint32", "spelling": "neforce::uint32_t"},
  "parameters": [
    {"id": "p0", "name": "result", "type": {"kind": "pointer", "pointee": {"kind": "scalar", "name": "uint32"}, "is_const": false}, "is_const": false, "span": {}},
    {"id": "p3", "name": "count", "type": {"kind": "scalar", "name": "uint64", "spelling": "neforce::size_t"}, "is_const": true, "span": {}}
  ],
  "is_noexcept": true,
  "specifiers": ["inline"],
  "attributes": [],
  "body": {"kind": "block", "statements": [], "span": {}},
  "span": {}
}
```

示例省略了 span 的真实位置字段；真实节点必须给出 §4.6 的完整 source span。

- 参数必须具名且 `id` 在函数内唯一；参数 `type` 是 `param_type`：允许的标量、简单 struct（by value）或指向允许无符号标量的指针；不允许引用/数组/函数指针/指针到 struct/bool。
- 参数顶层 `const` 用 `is_const` 表示；P1 只允许标量 by-value 参数、拒绝指针顶层 const 和 struct const（工具也必须执行 profile 规则）。
- 参数和局部声明都可带可选的 `attributes` 数组；目前只允许直接 `[[maybe_unused]]`（`["maybe_unused"]`）。函数节点本身的 `attributes` 可为 `nodiscard`/`maybe_unused`。
- 返回类型用 `return_type`：允许的标量、简单 struct by value 或 `void`；不允许指针/数组/引用返回。
- `is_noexcept` 必须为 `true`；`specifiers` 只能含 `inline`、`static`；`attributes` 只能含直接允许的 `nodiscard`、`maybe_unused`（按 profile 位置）。
- 每个函数都对应一个有完整 region/alias/loop 契约的函数（见契约 schema）。
- `qualified_name`/`namespace` 与源码名字空间一致；匿名 namespace 不出现（P1 拒绝）。

### 4.3 类型

canonical 类型节点：

| 节点 | 字段 |
|---|---|
| scalar | `{"kind":"scalar","name":"bool"|"uint8"|"uint16"|"uint32"|"uint64","spelling":optional}` |
| struct | `{"kind":"struct","name":"<struct name>","spelling":optional}` |
| pointer | `{"kind":"pointer","pointee":<uint scalar>,"is_const":bool,"spelling":optional}` |
| array | `{"kind":"array","element":<uint scalar>,"length":<positive int>,"spelling":optional}` |
| void | `{"kind":"void"}` |

- canonical scalar 只含 target 宽度；`size_t`/项目 typedef 等只作为 `spelling` 记录并由工具解析。
- 只有 pointer 参数可以指向 uint 标量；array 只作为局部变量/struct 字段；简单 struct 只按值使用。
- schema 用 `param_type`、`field_type`、`local_type`、`value_type`、`return_type` 等分别约束上下文；具体元素/上下文规则还由工具按 P1 profile 检查（JSON Schema 不表达所有类型依赖）。

### 4.4 简单 struct 定义

`struct_def` 至少包含：

```json
{
  "name": "ct_point",
  "qualified_name": "neforce::inner::ct_point",
  "namespace": ["neforce", "inner"],
  "fields": [
    {"name": "x", "type": {"kind": "array", "element": {"kind": "scalar", "name": "uint32"}, "length": 17},
     "default_initializer": {"kind": "zero"}, "span": {}},
    {"name": "n0", "type": {"kind": "scalar", "name": "uint32"},
     "default_initializer": {"kind": "constant", "value": "0"}, "span": {}}
  ],
  "span": {}
}
```

- 字段名唯一；至少一个字段；字段类型是 `field_type`：标量（含 `bool`）或一维定长 unsigned scalar 数组；不接受 nested/pointer/reference/数组 of struct/bool/pointer。
- **每个字段必须有 `default_initializer`**：标量用 `constant`（编译期常量；值字符串为十进制或 `true`/`false`）；数组用 `zero`（对应 `{}`）。
- 不允许成员函数/构造/析构/运算符/静态成员/基类/虚函数/访问说明符/attributes 等；这些在 rejected 诊断中由 `NL-P1-STRUCT` 报告。
- struct 的按值参数/返回/赋值按字段值复制；无 layout/`sizeof` 观察。

### 4.5 常量与局部声明

**namespace-scope `constexpr` 标量**（`constant_def`）至少包含：

```json
{
  "name": "ct_max_limbs",
  "qualified_name": "neforce::inner::ct_max_limbs",
  "namespace": ["neforce", "inner"],
  "type": {"kind": "scalar", "name": "uint64", "spelling": "neforce::size_t"},
  "value": "17",
  "is_constexpr": true,
  "span": {}
}
```

- 只允许允许的标量类型、`value` 为十进制/true/false；数组/struct/可变对象不允许。
- 局部声明 `local_decl` 必填 `id`/`name`/`type`/`is_const`/`is_constexpr`/`initializer`/`span`，可选 `attributes`（`maybe_unused`）：
  - 标量必须有 expression initializer；`constexpr` 局部还必须由编译期常量初始化；
  - 局部数组要有 `{"kind":"zero"}`；
  - 局部 struct 用 `{"kind":"default"}` 或 expression（同类型复制）；不允许带值聚合初始化；
  - 局部声明必须有 `id`，与参数/其它局部在函数内唯一（P1 不接受 shadowing/redeclaration）。
- 初始化规则与 profile 的强制要求一致；schema 的 `initializer` 只是形状约束，类型依赖由工具验证。

### 4.6 语句节点与源位置

每个 statement 和 expression 节点都必须包含 `span`：

```json
{"file":"src/core/crypto/ct_arith.hpp","begin_line":43,"begin_column":5,"end_line":47,"end_column":5}
```

行/列是原始源文件的 1-based 位置；`file` 为仓库相对路径。`span` 绑定源码、循环契约和审计位置。

语句节点及关键字段：

| `kind` | 字段 |
|---|---|
| `block` | `statements`（可空数组）、`span` |
| `var_decl` | `declarations`（≥1；每项按 `local_decl`）、`span` |
| `assign` | `target`（lvalue）、`op`（`=`/复合赋值）、`value`、`span` |
| `inc_dec` | `target`、`op`（`increment`/`decrement`）、`span` |
| `if` | `condition`、`then`（block）、`else`（block/null）、`span` |
| `for` | `init`（var_decl/assign/inc_dec/null）、`condition`（expr/null）、`step`（assign/inc_dec/null）、`body`（block）、`loop_id`、`span` |
| `while` | `condition`、`body`、`loop_id`、`span` |
| `do_while` | `body`、`condition`、`loop_id`、`span` |
| `break`/`continue` | `span` |
| `return` | `value`（expr/null）、`span` |
| `expr_stmt` | `expr`（P1 只允许函数调用）、`span` |

- loop id 模式 `^loop-[1-9][0-9]*$`；在每个函数内按循环语句源顺序从 `loop-1` 开始。契约必须逐项匹配 loop id 与 source span。
- `for` 的 init/condition/step 可省略或 null；省略 condition 视为 true，但必须有终止 measure 证明；循环终止要求见 profile §9。
- 带值聚合初始化、无初始化的局部标量、无 `{}` 的局部数组等在 P1 中拒绝；schema 外规则由工具按 profile 检查。

### 4.7 表达式与 lvalue

表达式类型（`type` 字段）是 canonical scalar/struct/array/void（不出现 pointer 值类型；指针只能通过 `index_pointer` 使用）：

| `kind` | 关键字段 |
|---|---|
| `literal` | `type`（scalar）、`value`（十进制或 true/false） |
| `name` | `binding`（local/parameter 的 id 或 constant 的 qualified name）、`type`（scalar/struct/array） |
| `member` | `base`（expr，struct 类型）、`field`、`type`（scalar/array） |
| `index_array` | `base`（expr，array 类型）、`index`、`type`（uint scalar） |
| `index_pointer` | `pointer_parameter`（参数名）、`index`、`type`（uint scalar） |
| `unary` | `op`（`!`/`~`/`-`/`+`）、`operand`、`type`（scalar） |
| `binary` | `op`（允许的运算符集合）、`left`、`right`、`type`（scalar） |
| `cast` | `target_type`（scalar）、`operand`、`type`（scalar） |
| `call` | `callee`（qualified name）、`arguments`、`type`（scalar/struct/void） |
| `conditional` | `condition`、`then`、`else`、`type`（scalar） |

- `name` 的绑定形式：local/parameter 以 `id` 指向函数参数或 local 声明；constant 以 `qualified_name` 指向根级常量。不得引用未声明/越界/外部的名字。
- pointer 参数不能作为一般值表达式出现，只能作为 `index_pointer.pointer_parameter`；这直接编码了“指针只允许 p[i]”的规则。
- 表达式节点的 schema 不表达全部上下文/纯度规则；工具必须强制：
  - 条件为纯 bool；无整数到 bool 隐式转换；
  - call 只在 profile 允许的位置，无指针实参、无嵌套调用、无 C++ 未定序副作用；
  - 条件/索引/循环 condition 中无调用/赋值；
  - 数组只作 index 的 base；结构 member 只对 struct 对象；指针 index 只能引用已声明指针参数；
  - signed 提升/窄整数算术、unsupported cast/operator 等由 profile 拒绝；
  - 数组越界、除零、非法移位、缺 return 等是必须由 Lean 证明排除的 UB 义务（不是 schema 的语法接受条件）。

## 5. 工具检查 vs schema

JSON Schema 提供结构、字段、枚举、类型和少量状态一致性约束；下列语义必须由工具和（后续）Lean 检查：

- 名字解析、参数/local `id` 唯一性、名称绑定；
- loop id 生成与契约完整匹配；
- struct 字段/默认初始化的类型配对和各字段唯一性；
- 所有 P1 类型/调用/初始化/纯表达式/无符号提升规则；
- 源码、profile、契约哈希匹配；
- `accepted` 状态下无 error、`rejected` 状态下有 error 的状态规则（schema 已部分表达）；
- 所有 UB、终止和 L2 精化证明义务（这些属于 Lean 证明/独立 gate，不是 canonical AST 生成）。

## 6. 诊断与错误码

- 诊断 schema：[`diagnostics.schema.json`](../profiles/diagnostics.schema.json)。它是独立文档（命令 `--json` 输出）和 canonical AST `diagnostics` 数组所用定义的来源。
- 每条诊断包含 `code`、`severity`（error/warning/note）、`message`，可带 `source_span`、`function`、`rule`、`loop_id`。错误码是稳定枚举；`rule` 可指向 profile 的具体规则路径（如 `struct_policy.fields.pointer_field`）。
- `severity=error` 阻止 accepted 并触发相应非零退出码；warning/note 不改变 P1 接受，但仍是候选诊断，不是证明。

错误码类别（完整枚举在 schema 中）：

| 类别 | 代码 | 用途 |
|---|---|---|
| 调用/配置 | `NL-USAGE`, `NL-INPUT`, `NL-INTERNAL`, `NL-TOOLCHAIN`, `NL-PROFILE`, `NL-CONTRACT` | CLI、输入、工具链、profile/contract 绑定错误 |
| 内存契约 | `NL-REGION`, `NL-ALIAS`, `NL-LOOP-CONTRACT` | region/length/alias/loop measure |
| P1 类型/结构 | `NL-P1-TYPE`, `NL-P1-ARRAY`, `NL-P1-STRUCT`, `NL-P1-INIT` | 类型、数组、struct、初始化 |
| P1 函数/语句/表达式 | `NL-P1-FUNCTION`, `NL-P1-STATEMENT`, `NL-P1-EXPR`, `NL-P1-CAST`, `NL-P1-CALL`, `NL-P1-ATTRIBUTE`, `NL-P1-MACRO` | 函数/语句/表达式/调用/属性/宏 |
| P1 其它 | `NL-P1-POINTER`, `NL-P1-STORAGE`, `NL-P1-VOLATILE`, `NL-P1-THREAD-LOCAL`, `NL-P1-EXCEPTION`, `NL-P1-UNSUPPORTED` | 指针/存储/异常等 |
| 工具产出/检查 | `NL-AST`, `NL-MANIFEST`, `NL-VALIDATION`, `NL-CHECK`, `NL-NOT-IMPLEMENTED` | AST/清单/验证/检查/未实现 |

- `NL-NOT-IMPLEMENTED` 目前用于 bootstrap CLI 的未实现命令；它不出现在 v1.0 验收通过记录中。
- 退出码不在诊断 JSON 里定义，见 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md)；诊断 JSON 是结构化数据，退出码是进程契约。

## 7. 哈希/完整性

- `integrity.algorithm` 固定 `sha256`，`canonicalization` 固定 `RFC8785-JCS`。
- 计算：移除顶层 `integrity` 成员，对其余对象按 RFC 8785 JCS 序列化，取 UTF-8 字节的 SHA-256。JCS 规则不受文件 pretty-print 影响。
- 工具写入的 canonical AST/manifest JSON 具有扩展名 `.json`；文件可以是 JCS compact 或可读 pretty 形式，但必须：
  - 语义内容确定；
  - 无 timestamp/绝对路径/无序 map 迭代；
  - 同一输入 + 固定工具版本/环境产生相同语义 hash；工具验收应比较语义 hash，并可另外要求字节一致。
  - **建议实现为 JCS compact 输出**，以便文件字节和 hash 都可复现。
- 任何源文件、profile、契约、工具版本/提交、编译参数或工具链变化都必须使 `integrity` 不匹配或导致重提取/重验收；不能复用旧哈希。
- profile 的 hash 与 schema 的 hash 计算规则在 [P1_PROFILE.md](P1_PROFILE.md) 说明；本文档与 schema 的版本变化必须提升相应的 `schema_version`。

## 8. 与 Lean AST 的关系（重要信任点）

JSON canonical AST 是给工具、契约和审计用的源表示；Lean 侧需要可执行的 P1 AST 语义。**阶段 0 冻结：将 canonical AST 的 Lean 编码作为受信任前端（`extract`）的输出**，与 JSON 同源、哈希绑定，而不是让不受信任的 lifter 在生成模型时另行声称 AST。具体模块/接口见 [LEAN_INTERFACE.md](LEAN_INTERFACE.md)。

- `lift` 不受信任：它可以生成候选 Lean 模型和翻译义务；它**不能**提供受信任的源 AST 来绕过前端。
- 独立 gate 必须绑定 JSON canonical AST、Lean AST 编码、源/契约/profile 哈希和工具版本；不能只相信 manifest 中的自报字段。
- 当前 schema 不定义 Lean AST 的具体语法；Lean 侧接口文档负责该部分。

## 9. 版本历史和兼容性

- 当前 `schema_version`=`1.0.0`；与 P1 profile `1.0.0` 对应。字段/节点/错误码的任何不兼容变化必须提升 schema major 版本并走版本评审/工具验收。
- 添加可选节点/字段也只应在兼容版本中逐步引入，不得让旧 schema/工具静默忽略新特性。
- 本文档未实现的规则/命令必须在 [STAGE0_CHECKLIST.md](STAGE0_CHECKLIST.md) 中保持“待实现”状态，不能因为 schema 存在就声称工具支持它们。
- **冻结后勘误（2027-01-01，lead）**：修正 `canonical-ast.schema.json` 中 `lvalue_expr` 的四个 `$ref`（`#/$defs/name`/`member`/`index_array`/`index_pointer` → 对应的 `name_expr`/`member_expr`/`index_array_expr`/`index_pointer_expr`）。原引用指向不存在的 `$defs` 名称，导致含赋值目标的 accepted canonical 无法按原 schema 校验。此为无效引用修复，不改变字段、节点或接受范围；`schema_version`/`$id` 仍为 `1.0.0`，profile hash 不变。修复后已用 jsonschema 2020-12 验证仓库原 schema 下的前端内部 accepted 样例通过。
