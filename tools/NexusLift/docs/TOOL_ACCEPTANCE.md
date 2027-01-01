# NexusLift v1.0/P1 工具验收规范

> 日期：2027-01-01  
> 状态：**阶段 0 设计已由 lead 复核通过并冻结（在用户批准的 version gate/v1.0 P1 范围内；非用户逐项批准），待实现阶段验证；阶段 5 工具验收尚未开始、尚未执行**。当前工具仅有 bootstrap CLI；本文列出的 fixture、脚本和验收命令尚不存在。工具验收不是 L2 证据，`ct_add` 工具验收 fixture 也不得称为官方 L2。  
> 关联：[`P1_PROFILE.md`](P1_PROFILE.md)、[`CANONICAL_AST.md`](CANONICAL_AST.md)、[`CLI_AND_MANIFEST.md`](CLI_AND_MANIFEST.md)、[`LEAN_INTERFACE.md`](LEAN_INTERFACE.md)、[`STAGE0_CHECKLIST.md`](STAGE0_CHECKLIST.md)。

## 1. 验收边界

- **本规范验收的是 NexusLift v1.0/P1 工具的工程正确性**：P1 资格检查、canonical AST、翻译有效性义务、证明接口、manifest、CLI、构建/依赖隔离与验收流程。
- **本规范不验收任何 C++ 算法的 L1/L2 正确性**；函数级 L2 必须在工具 v1.0/P1 验收通过后，针对 P1 覆盖函数单独进行，并依赖现有 L1 模型/规格、人工评审和独立 gate。
- **不验收** L3、机器码级 CT、物理侧信道、故障注入、RNG、hash/KDF/random 的 C++ 实现或 M1R/M2 的完整范围。
- 工具验收通过也不自动证明工具使用的 C++ 语义符合标准、Clang 前端无错、规范化层正确或 Lean/Mathlib 无缺陷；这些残余 TCB 按 [P1_PROFILE.md](P1_PROFILE.md) 和 [LEAN_INTERFACE.md](LEAN_INTERFACE.md) 记录并评审。
- 本规范禁止把工具退出码、manifest、diagnostics、差分测试或生成的 obligations 当作 L2 证明。

**v1.0 最小完整交付物（验收目标）**：从源码构建的 `NexusLift` 可执行文件（CMake target/alias + 安装规则，不链接 Clang/LLVM/Lean 库）、`profiles/` 中的 P1 profile/schema、本目录的规范文档、P1 fixture 与验收脚本/CI、以及验收所需的 Lean P1 语义/翻译有效性证明层和扩展公理审计。CLI 本身不要求额外的 C++ 共享库；Lean 证明库是证据层验收所需，但不链接进 CLI。

**六个命令全部是验收必需项**：`inspect`、`extract`、`lift`、`validate`、`manifest`、`check` 必须全部实现，并分别通过对应的正/负/失败关闭/确定性测试；缺少任一命令、只用静态 `check` 冒充证明检查、或只让部分 fixture 通过，都不算 v1.0 工具验收通过。

## 2. 验收环境

验收必须在**干净候选提交**上进行，至少固定并记录：

- Linux x86-64（P1 v1.0 唯一验收平台）；
- Clang 21.1.8（精确版本），目标三元组 `x86_64-unknown-linux-gnu`，`-std=c++20`；
- Lean 4.37.1（项目 `formal/lean-toolchain`）与 Mathlib v4.37.1（`formal/lake-manifest.json` 固定 revision）；
- CMake、项目 C++ 编译器/构建配置；NexusLift 从源码构建；
- 工具自身源码 commit、构建配置、依赖来源与验收脚本版本；
- 不依赖预编译 NexusLift 二进制；不要求验收环境联网下载未固定版本的工具。

工具自身不得链接 Clang/LLVM/Lean 库；Clang 解析与 Lean/Lake 检查通过固定版本外部进程进行。

## 3. 验收测试层（全部需要）

1. **CLI 与 schema 测试**
   - `--help`/`--version`/`--version --json` 字段和退出码；
   - `inspect`/`extract`/`lift`/`validate`/`manifest`/`check` 的参数、输入输出、退出码 0/1/2/3/4；
   - profile/schema 读取与版本/哈希校验；
   - 路径规范化（仓库相对 POSIX）、禁止绝对路径/`..`、非法 root 拒绝；
   - 确定性：同一输入/工具链重复运行得到相同 JCS hash 与语义内容；无 timestamp/绝对路径/非确定顺序；
   - 诊断排序、severity 与退出码映射、JSON schema 校验；stdout/stderr 契约；
   - 失败关闭：不支持结构、缺少契约、部分翻译、错误 flag、未解析 callee 均不能静默通过。

2. **P1 正向 fixture**
   - 每个已宣称 P1 construct 至少一个 fixture（见 §4 覆盖矩阵）；
   - 每个正向 fixture 的 `inspect`/`extract`/`lift`/`validate`/`manifest` 行为符合契约；生成 Lean AST/model/obligations/证明；
   - 翻译有效性义务必须由 Lean kernel 检查；验收使用测试本地规格，不把 fixture 当作项目 L2；
   - `check --proof-root ...` 的证明诊断通过（若实现）；独立外部 Lean build/gate 必须通过。

3. **P1 负向 fixture**
   - 每个强制拒绝类别至少一个 fixture；每个 fixture 指定期望诊断码（见 §5）和“不生成 accepted AST/model”的要求；
   - 不能只检查“失败”，必须检查主要错误码/类别和失败关闭行为；不得产生部分 AST 或部分 Lean model；
   - 覆盖类型、struct、数组、指针、调用、函数形式、异常、TLS、volatile、初始化、宏/属性、契约/别名/循环 measure、toolchain、profile/contract 绑定。

4. **UB/终止证明负向 fixture**
   - 对“语法可进入 P1 但安全/终止义务不能证明”的函数，`inspect`/`extract` 可以完成 P1 资格识别，但证明检查必须失败；不得产生 accepted L2 或“已证明”输出；
   - 至少覆盖：除以/模零、移位计数越界、指针/数组索引越界、缺失 return、measure 不递减/无法终止、契约长度允许长度 0 但路径会解引用。

5. **front-end/契约测试**
   - Clang AST 规范化 golden；项目 typedef（`uint32_t`/`uint64_t`/`size_t`/`byte_t`）解析；
   - 源 span、loop ID 生成、struct 定义/字段默认初始化、参数 ID/名称绑定；
   - region/长度/访问/别名/loop measure 完整性；哈希/来源绑定；契约变更导致失效；
   - 同一函数/不同源码/不同 flags 的确定性差异。

6. **Lean/公理/证明层测试**
   - P1 语义/翻译有效性定义（`formal/proofs/NexusLift/`）构建通过；
   - 正向 fixture 的 translation-validity 证明均 kernel 检查；无 `sorry`/自定义公理；
   - 公理审计覆盖证明层（扩展后）只允许 `propext`、`Classical.choice`、`Quot.sound`；
   - Lean AST 编码与 canonical JSON AST 的哈希/来源绑定；不受信任的 lift 输出不能替换受信任 AST；
   - 独立 gate 重新运行并登记；NexusLift 自身 `check` 不能当最终 gate。

7. **构建/安装/依赖隔离测试**
   - `cmake --build <build> --target NexusLift`（以及 alias `NexusForce::NexusLift`）成功；
   - CTest 测试覆盖；Release 安装后二进制可运行；
   - NexusLift 源码构建不依赖 Clang/LLVM/Lean 开发库；主库构建/安装不必安装这些工具链；
   - 禁用工具/不构建工具时主库配置、构建、测试不受影响；
   - 当前 bootstrap 的“未实现”行为不能作为 v1.0 验收结果。

8. **供应链/可复现测试**
   - 两个干净环境/干净构建产生相同 JCS hash 与相同语义输出（环境、commit、工具链记录一致）；
   - Clang/Lean 版本不匹配、profile hash 不匹配、禁止 flags 会失败；
   - 没有未记录的绝对路径/时间戳/随机 ID；
   - 工具源码/构建信息、工具链版本、schema/profile 版本写入 manifest/验收记录；
   - 不提交预编译二进制；验收使用源码构建。

## 4. 正向 fixture 清单（最小要求）

建议 fixture 路径：`tools/NexusLift/tests/fixtures/p1/<fixture-id>/`（fixture 是达到阶段 5 才实现/评审的测试输入，不在阶段 0 创建）。每个 fixture 至少包含一个验证 TU、契约 sidecar（如适用）、期望/测试说明；正向 fixture 还需测试本地 Lean 规格/证明或对应的测试证明模块。

| Fixture ID | 覆盖 | 关键断言 |
|---|---|---|
| `pos_ct_add` | 生产 `neforce::inner::ct_add`（`src/core/crypto/ct_arith.hpp`） | P1 accepted；region/length/alias/loop 契约检查；`loop-1`；translation-validity 证明 kernel 检查；测试规格不是官方 L1 L2；不登记 L2 |
| `pos_scalars` | 所有 allowed 标量类型/bool、literal、unary/binary、cast、比较、逻辑、三元、复合赋值、inc/dec | 每个允许 op 及有符号提升拒绝都经过；test-local spec 通过 |
| `pos_control_flow` | `if/else`、`for`、`while`、`do-while`、`break`、`continue`、`return`、纯 bool 条件 | 每个循环有 loop id/measure；控制流语义证明通过 |
| `pos_arrays` | 局部定长数组、`{}` 零初始化、索引读写、数组字段 | 越界义务生成；零初始化语义；数组参数/decay 不出现 |
| `pos_struct` | 简单 struct：标量/数组成员、全字段默认初始化、局部默认/复制初始化、按值参数、按值返回、整体赋值、字段/数组访问 | 字段复制/默认初始化语义；无 nested/pointer/ref/aggregate value list；kernel 检查 |
| `pos_struct_calls` | 无指针参数的 P1 struct/scalar helper、调用图、按值 struct 调用/返回、调用位置 | acyclic closure；callee 无 region；调用 placement 限制；证明通过 |
| `pos_constants_aliases` | namespace-scope `constexpr` 标量、类型别名解析（`uint32_t`/`uint64_t`/`size_t`/`byte_t`）、局部 const/constexpr 标量 | canonical 宽度正确；source spelling 记录；project typedef 接受；raw builtin typedef 拒绝另有负例 |
| `pos_regions` | 指针参数、参数/常量长度、read/write/read_write、const pointee、`null_when_length_zero`、全部别名对（只读 may_alias、写区域 disjoint） | 契约完整；无 in-place；所有区域访问/边界义务正确；证明通过 |
| `pos_nested_loops` | 嵌套 `for`/`while`/`do`、loop-1/loop-2、measure、break/continue | loop ID 按源顺序；每个循环 measure；证明通过 |
| `pos_attributes` | `inline`/`static`、`noexcept`、直接 `[[nodiscard]]`/`[[maybe_unused]]` | 允许属性通过；函数属性/宏不越界；证明通过 |
| `pos_void` | `void` 返回、无返回值 `return`、函数调用表达式语句 | 返回类型/语句语义；无缺 return 证明通过 |
| `pos_zero_length` | length 可 0 的指针 region、`null_when_length_zero`、在不访问元素的情况下处理 length==0 | null/length 条件语义；不得在 0 长度路径解引用；证明通过 |

**P1 construct → fixture 覆盖矩阵（必须保持完整；实现阶段可用多个 fixture 满足同一行）**

| 构造 | 覆盖 fixture（至少） |
|---|---|
| bool / uint8 / uint16 / uint32 / uint64 / project `size_t` | `pos_scalars`, `pos_constants_aliases`, `pos_ct_add` |
| 简单 struct 定义（标量/数组字段、默认成员初始化器） | `pos_struct` |
| struct by-value 参数/返回/复制/整体赋值 | `pos_struct`, `pos_struct_calls` |
| 局部数组/`{}` 初始化/索引 | `pos_arrays` |
| 数组/struct 字段访问 | `pos_struct`, `pos_arrays` |
| namespace `constexpr` 标量、类型 typedef 解析 | `pos_constants_aliases`, `pos_ct_add` |
| 局部 const/constexpr 标量、初始化规则 | `pos_constants_aliases`, `pos_scalars` |
| 指针参数、region 长度、访问、const pointee | `pos_regions`, `pos_ct_add` |
| region read/write/read_write、null-zero 规则 | `pos_regions`, `pos_zero_length` |
| alias 完整性、read-only may_alias、输出 disjoint | `pos_regions`, `pos_ct_add` |
| 所有允许 unary/binary/cast/condition 表达式 | `pos_scalars` |
| block/赋值/复合赋值/inc/dec/if/return | `pos_scalars`, `pos_control_flow` |
| for/while/do/break/continue、loop measure | `pos_control_flow`, `pos_nested_loops` |
| call closure、无指针参数调用、struct/scalar 返回值 | `pos_struct_calls` |
| `inline`/`static`/`noexcept`/`nodiscard`/`maybe_unused`、合法宏使用（仅函数外） | `pos_attributes`, `pos_ct_add` |
| P1 调用闭包与 cycle 检查（负向） | `neg_recursion`, `neg_call_external` |
| ABI/Clang/C++20 目标绑定 | `pos_ct_add`, `pos_constants_aliases`, `neg_toolchain` |

## 5. 负向 fixture 清单（最小要求）

下表列“主要期望诊断码”；实现可返回表中列出的一个；测试必须确认没有 accepted canonical AST/model 或“verified”输出。除非该行另有说明，领域拒绝/检查失败预期 exit 1 且诊断 severity=error；`neg_toolchain` 预期 exit 3；`neg_usage` 预期 exit 2；输入读取失败/JSON 不合法/schema 不合法的独立用例按 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md) §5 使用 exit 2。

| Fixture ID | 触发内容 | 期望 error code（主/允许） |
|---|---|---|
| `neg_type_signed` | signed integer 对象/参数/返回/字段 | `NL-P1-TYPE` |
| `neg_type_raw_builtin` | 选定声明中的裸 `unsigned int`/`unsigned long` | `NL-P1-TYPE` |
| `neg_type_float_char_void` | float/double；非法 char/char8_t 等；void 非返回用法 | `NL-P1-TYPE` |
| `neg_reference` | 引用参数/局部/字段/返回 | `NL-P1-TYPE`（或 `NL-P1-UNSUPPORTED` 若诊断分类另有定义） |
| `neg_type_alias` | 局部 type alias；解析到指针/数组/不允许类型的 namespace alias | `NL-P1-TYPE` |
| `neg_pointer_context` | 局部指针、指针返回、指针字段、顶层 const 指针 | `NL-P1-POINTER` |
| `neg_pointer_to_struct_bool_fn` | 指向 struct/bool/pointer 的指针，函数指针 | `NL-P1-POINTER` |
| `neg_pointer_ops` | 指针算术/比较/cast/address-of/deref/arrow/null literal | `NL-P1-POINTER` |
| `neg_array_context` | 数组参数/返回/decay、bool/struct/pointer 元素、多维/VLA、数组赋值 | `NL-P1-ARRAY` |
| `neg_struct_fields` | 嵌套 struct、pointer/reference field、array of struct/bool/pointer、多维 array field、bitfield、const field、缺少默认初始化器 | `NL-P1-STRUCT`（初始化缺失可为 `NL-P1-INIT`） |
| `neg_struct_members` | 成员函数/构造/析构/运算符/静态成员/基类/虚函数/访问说明符/attribute/模板 | `NL-P1-STRUCT` |
| `neg_struct_usage` | 聚合/列表中值初始化、const/空 struct、指向/引用 struct、struct 数组 | `NL-P1-STRUCT` / `NL-P1-INIT` |
| `neg_initialization` | 未初始化局部标量；无 `{}` 的局部数组；struct 默认初始化器不合法 | `NL-P1-INIT` |
| `neg_storage` | 全局可变对象、非 constexpr namespace 对象、static local、动态分配、union/bitfield、extern 声明 | `NL-P1-STORAGE` |
| `neg_thread_local` | `thread_local` 对象/声明 | `NL-P1-THREAD-LOCAL` |
| `neg_volatile` | `volatile` 对象/表达式/声明 | `NL-P1-VOLATILE` |
| `neg_exception` | `throw`/`try`/`catch`、异常规格 | `NL-P1-EXCEPTION` |
| `neg_statement` | switch/goto/label/asm/static local/空语句/条件副作用/赋值表达式当值/shadowing | `NL-P1-STATEMENT` |
| `neg_expression_signed` | signed promotion/窄整数算术未经显式 cast、非法 signed 运算 | `NL-P1-EXPR` |
| `neg_expression_ops` | unsupported operator、字符/字符串/浮点 literal、comma、sizeof 等 | `NL-P1-EXPR` |
| `neg_cast` | C-style/reinterpret/const/dynamic cast、pointer/struct cast、signed 目标 cast | `NL-P1-CAST`（或 `NL-P1-EXPR`） |
| `neg_call_external` | 标准库/OS/builtin/未解析/非 P1 函数调用 | `NL-P1-CALL` |
| `neg_call_pointer` | 指针实参/调用的 callee 含指针参数或 region | `NL-P1-CALL` |
| `neg_call_nested` | call 出现在条件/索引/操作数/嵌套实参中 | `NL-P1-EXPR`（或 `NL-P1-CALL`） |
| `neg_recursion` | 直接递归、互相递归/cycle | `NL-P1-CALL` |
| `neg_function_form` | 模板/重载/variadic/default args/extern C/匿名 namespace/member/lambda/operator、缺少或条件 noexcept、非法返回类型 | `NL-P1-FUNCTION` |
| `neg_attribute` | 不在直接 allowlist 的 attribute、attribute macro、struct/field attribute | `NL-P1-ATTRIBUTE` |
| `neg_macro` | 选定函数声明/定义中的 preprocessor directive 或宏调用 | `NL-P1-MACRO` |
| `neg_condition_bool` | 整数条件、条件中的 call/赋值/副作用、整数到 bool 隐式转换 | `NL-P1-EXPR`（或 `NL-P1-STATEMENT`） |
| `neg_contract_region` | 缺少/多余 region；非法 length 表达式/长度参数类型；非法 access/nullability/alignment | `NL-REGION` |
| `neg_contract_alias` | 缺少/多余/重复 alias pair；write/read_write 区域 may_alias；in-place 写入 | `NL-ALIAS` |
| `neg_contract_loop` | 缺少/多余/错配 loop；无效 measure；非法 loop id/span | `NL-LOOP-CONTRACT` |
| `neg_contract_binding` | 可解析但 contract 与 source/profile/函数名不匹配、语义绑定失败 | `NL-CONTRACT`（exit 1；结构不合法另为 exit 2 输入错误） |
| `neg_profile` | 可解析的 profile 的 hash/id/version 与工具/内建期望不匹配 | `NL-PROFILE`（exit 1；JSON/schema 不合法另为 exit 2 输入错误） |
| `neg_toolchain` | Clang 版本、target、C++ 标准、禁止 flag 不匹配 | `NL-TOOLCHAIN`（exit 3） |
| `neg_manifest_tamper` | manifest/AST/contract 文件被篡改、声明的 SHA 不匹配 | `NL-AST` / `NL-MANIFEST` / `NL-VALIDATION` |
| `neg_source_changed` | extract 后源文件改变、source hash 不再匹配 | `NL-VALIDATION` / `NL-AST` |
| `neg_usage` | 未知命令/选项、缺少必需参数、非法路径/root | exit 2（或 CLI 错误），不要求诊断码 |
| `neg_no_self_accept` | 任何命令的 manifest/AST 中出现 accepted/verified 自报；尝试用静态输出当作 L2 | 测试检查失败；无 accepted L2；`NL-MANIFEST`/`NL-CHECK` |
| `neg_tool_implementation` | 当前 bootstrap 的未实现命令 | exit 1 + `NL-NOT-IMPLEMENTED`（bootstrap 阶段；v1.0 验收不能把它当通过） |

**P1 之外但必须被拒绝的显式阈值示例**：`ct_select`/`ct_mod_sub`（volatile）、`bigint` 类/vector/异常/thread_local/多 TU、M2 的 class/switch/外部 hash 调用等，至少各有一个负向/作用域 fixture 或 scope 测试确认被拒绝。

## 6. UB/终止证明负向 fixture

这些 fixture 应在 P1 语法上可进入 extract（若没有静态明显的非法构造），但必须在 Lean 证明/独立 gate 中被拒绝；**“语法接受”不等于“已验证”**。

| Fixture ID | 触发 | 期望结果 |
|---|---|---|
| `proofneg_div_zero` | 对可能为 0 的参数做 `/` 或 `%` | 除以零 UB 义务须被证明；不可能时证明失败，无 accepted L2 |
| `proofneg_shift` | 移位计数可能 ≥ 宽度 | 移位 UB 义务失败或明确要求前置条件；无静默接受 |
| `proofneg_index` | 指针/数组索引可能越界 | 边界义务失败；无静默接受 |
| `proofneg_missing_return` | 非 void 路径可能流出函数末尾 | return/UB 义务失败 |
| `proofneg_loop_measure` | measure 不递减、无法覆盖 continue/backedge 或可能无限循环 | 终止义务失败；不得用 fuel 或未证明 measure 通过 |
| `proofneg_region_read` | write-only region 被读取，或访问超出契约 | 访问/UB 检查失败；不得静默忽略 |

这些 fixture 的证明阶段失败属于正常验收结果；测试必须确认没有 accepted L2/“verified”产物。若工具会进行静态明显的 UB 拒绝（例如 literal 除零），可提前失败，但必须保持失败关闭与诊断一致。

## 7. 工具验收流程（阶段 5 目标）

**验收通过定义**：固定干净提交 + 固定工具链上的**完整验收 workflow** 全部通过，并由独立验收记录确认；不是某个命令的退出码、某个 manifest 字段或某个 fixture 通过单独决定。流程最低包括：

1. 从源码构建 NexusLift（CMake target/alias），运行 CTest；
2. 安装测试（Release 安装后运行二进制）；
3. 对 §4/§5/§6 fixture 运行全部六个命令；
4. 独立 Lean 构建与 kernel/公理检查：`formal/proofs/NexusLift` 语义/接口、正向 fixture 的翻译有效性证明、测试本地规格；
5. 校验 JSON schema、JCS hash、源码/契约/profile/工具链绑定、确定性、失败关闭与负向诊断；
6. 校验主库构建/安装不要求 Clang/LLVM/Lean；NexusLift 不链接 Clang/LLVM/Lean 库；不提交预编译二进制；
7. 校验工具 `--version --json`、manifest、canonical AST 字段；没有自报 accepted；
8. 保存日志、版本/工具链信息、哈希和验收记录；标记为必需 CI 检查（branch protection 需另行确认）。

未来实现后的命令示例（**当前均不可用**；以最终 CMake/CLI 为准）：

```sh
# 构建与单元/集成测试
cmake --build <build-dir> --target NexusLift --parallel
ctest --test-dir <build-dir> -R NexusLift --output-on-failure

# CLI 验收 fixture（示例）
build/bin/Release/NexusLift --version --json
build/bin/Release/NexusLift inspect --profile tools/NexusLift/profiles/p1.json \
  --tu tools/NexusLift/tests/fixtures/p1/pos_ct_add/ct_add.tu.cpp \
  --function 'neforce::inner::ct_add' \
  --contract tools/NexusLift/tests/fixtures/p1/pos_ct_add/ct_add.contract.json
build/bin/Release/NexusLift extract ... --bundle-dir <bundle>
build/bin/Release/NexusLift lift ... --bundle-dir <bundle>
build/bin/Release/NexusLift validate ... --bundle-dir <bundle>
build/bin/Release/NexusLift manifest ... --bundle-dir <bundle>
build/bin/Release/NexusLift check ... --bundle-dir <bundle> --proof-root formal --proof-target <proof-target>

# 独立 Lean/证据检查
cd formal && lake build && lake build NexusForceProofs   # 目标名待 LEAN_INTERFACE 评审
cd ..
python3 scripts/check_formal.py
PATH="$HOME/.elan/bin:$PATH" python3 scripts/check_formal_axioms.py   # 需要先扩展到证明层
python3 scripts/check_nexuslift_acceptance.py                         # 拟新增；当前不存在
```

注意：

- `NexusLift check` 的 exit 0 只是诊断结果；最终必须由独立 `lake build`/gate 重跑并记录。当前 `scripts/check_formal_axioms.py` 只扫描 `formal/NexusForce`，在扩展前不能用于证明层。
- 验收记录需要包含完整命令、工具版本/commit、Clang/Lean/Mathlib、schema/profile 版本、fixture 哈希、证明名/公理审计、检查结果和评审签署。
- 验收流程不得依赖未固定的网络下载、未提交的本地二进制或人工跳过失败检查。

## 8. 阶段 0/5 退出标准

### 阶段 0（设计冻结）

阶段 0 **已由 lead 复核通过并冻结（2027-01-01，在用户批准的 version gate/v1.0 P1 范围内；非用户逐项批准），待实现阶段验证**。其退出标准已满足：

- 本阶段全部工件（profile、canonical AST/contract/manifest/diagnostics schemas、P1/CLI/Lean/验收文档、检查清单）已经 lead 复核；
- profile hash、版本和 P1 规则（特别是 struct、初始化、指针/alias/loop 契约、调用闭包、CLI 命令/退出码）已按 lead 接受结果冻结；阶段 0 冻结后仅按冻结后的版本流程变更；
- [STAGE0_CHECKLIST.md](STAGE0_CHECKLIST.md) §3 的全部当前冻结项已由 lead 确认；无阻塞性设计未决事项，实现相关待办见该清单 §4；
- 不要求工具实现完成；阶段 0 冻结/通过不代表工具 v1.0 验收通过或阶段 5 已开始。

### 阶段 5（工具验收）

阶段 5 **尚未执行**。退出标准为 §7 的全部流程通过，并满足：

- v1.0/P1 feature matrix 的每个已宣称构造有正向覆盖，强制拒绝项/UB 义务有负向覆盖；
- 所有公开命令按 CLI 契约实现并通过正/负 fixture；`ct_add` fixture 通过但不登记为官方 L2；
- P1 语义/翻译有效性/证明接口和公理审计扩展通过；没有 `sorry`/未批准公理/`native_decide`；
- 工具链/源码/profile/契约/哈希绑定、确定性、失败关闭、安装和依赖隔离通过；
- 独立验收记录和评审签署；必要的 CI 检查已设为必需（若远程 CI/分支保护未建立，需明确阻塞）。

**阶段 0 通过不得被算作阶段 5；阶段 5 通过不得被算作 M1R/M2 L2。** 阶段 5 通过后，只对 P1 覆盖函数启动官方 L2；完整 M1R/M2 仍需后续工具版本和真实 L2 proof gate。

## 9. 当前状态（必须保留的事实）

- `tools/NexusLift/CMakeLists.txt` 与 CLI 当前是 bootstrap skeleton（另一个实现线在改）；只支持 `--help`/`--version`；子命令目前未实现。
- 尚无 `tools/NexusLift/tests/fixtures/p1/`、验收脚本 `check_nexuslift_acceptance.py`、`formal/proofs/NexusLift/`、扩展证明层的公理审计或 `NexusForceProofs` 库。
- 阶段 0 设计已由 lead 复核通过并冻结；本文的 fixture/命令/阶段 5 验收标准仍是**计划/待实现**，阶段 5 尚未开始。不得把阶段 0 冻结写成工具已实现、阶段 5 已通过或 M1R/M2 L2 已启动。
