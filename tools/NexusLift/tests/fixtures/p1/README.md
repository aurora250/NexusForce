# NexusLift P1 阶段 2/4 fixtures

这些目录是阶段 2 Clang 前端、contract sidecar 校验、inspect/extract、阶段 3 `lift` 候选项生成（当前默认仅无循环/无调用标量/void 子集；循环 AST/incdec/measure 基础设施已实现但 `ct_add` looped candidate 受 formal raw/cert 协议阻塞）与阶段 4 validate/manifest 命令的验收 fixture，**不是**官方 M1R L2、不是 NexusLift 工具验收通过，也不表示阶段 2/3/4/5 已完成。`ct_add` 在这里只作为工具验收 fixture，不构成官方 L2 申报。

所有 fixture 默认使用 `tools/NexusLift/profiles/p1.json`（profile SHA-256 `257ca71f33ede32637da2149fbebca73bfe91a6ce1c72505e32c3be860ae94f7`）、Clang 21.1.8、target `x86_64-unknown-linux-gnu`、C++20。contract 的 `function.source_file` 绑定到入口函数**定义所在文件**，因此 `pos_ct_add` 绑定 `src/core/crypto/ct_arith.hpp`，其余 fixture 绑定各自的 `tu.cpp`。

## 运行约定

标准构建的 `NexusLift` target 位于 `<build-dir>/bin/Release/NexusLift`（最小支持配置的本地构建已通过，见主 README；`tests/integration` 注册的 CTest 使用 `$<TARGET_FILE:NexusLift>`）。手工 clang++ 回退二进制 `.tmp/nlift/NexusLift` 仅用于快速迭代，不用于 CTest/CI。`extract` 在 P1+contract 通过时会生成 `canonical.ast.json` 与 `canonical.ast.lean`，并用固定 Lean 4.37.1 的 `lake env lean` 类型检查 Lean 文件；两者都写出且检查通过后才退出 `0`。Lean/Lake 不可用或类型检查失败时失败关闭（退出 `3`/`4`，不留下 accepted 产物）。P1/contract 领域拒绝时只写 `status=rejected`、`ast=null` 的 `canonical.ast.json`，退出 `1`，不写 Lean。

```sh
build/bin/Release/NexusLift inspect \
  --tu tools/NexusLift/tests/fixtures/p1/pos_ct_add/tu.cpp \
  --function 'neforce::inner::ct_add' \
  --profile tools/NexusLift/profiles/p1.json \
  --contract tools/NexusLift/tests/fixtures/p1/pos_ct_add/contract.json

build/bin/Release/NexusLift extract \
  --tu tools/NexusLift/tests/fixtures/p1/pos_ct_add/tu.cpp \
  --function 'neforce::inner::ct_add' \
  --profile tools/NexusLift/profiles/p1.json \
  --contract tools/NexusLift/tests/fixtures/p1/pos_ct_add/contract.json \
  --bundle-dir .tmp/nexuslift-ct_add_bundle --json

build/bin/Release/NexusLift validate \
  --bundle-dir .tmp/nexuslift-ct_add_bundle \
  --profile tools/NexusLift/profiles/p1.json \
  --contract tools/NexusLift/tests/fixtures/p1/pos_ct_add/contract.json --json

build/bin/Release/NexusLift manifest \
  --bundle-dir .tmp/nexuslift-ct_add_bundle \
  --profile tools/NexusLift/profiles/p1.json \
  --contract tools/NexusLift/tests/fixtures/p1/pos_ct_add/contract.json --json

# lift：当前只支持无循环/无调用、标量/void 子集
build/bin/Release/NexusLift extract \
  --tu tools/NexusLift/tests/fixtures/p1/pos_scalars/tu.cpp \
  --function 'nl_fixture::pos_scalars' \
  --profile tools/NexusLift/profiles/p1.json \
  --contract tools/NexusLift/tests/fixtures/p1/pos_scalars/contract.json \
  --bundle-dir .tmp/nexuslift_scalars_bundle --json
build/bin/Release/NexusLift lift \
  --bundle-dir .tmp/nexuslift_scalars_bundle \
  --profile tools/NexusLift/profiles/p1.json \
  --contract tools/NexusLift/tests/fixtures/p1/pos_scalars/contract.json --json
```

仓库内可复现验证脚本（使用仓库 schema/profile/fixtures，不使用本地修补 schema）：

```sh
python3 tools/NexusLift/tests/run_p1_fixtures.py \
  --tool build/bin/Release/NexusLift --out .tmp/nexuslift-fixtures

# 仓库 CTest 注册（标准 target，不是 .tmp/nlift 手工二进制）
ctest --test-dir build/tests/integration -R '^NexusLiftFixtureTest$' --output-on-failure
```

脚本要求 `lake` 在 `PATH` 中、`formal/lean-toolchain` 为 `leanprover/lean4:v4.37.1`、现有 `NexusForceProofs` 可被 `lake env lean` 导入，并安装 Python `jsonschema`。它验证 8 个正向入口（accepted 双产物 + 独立 Lean 类型检查）、20 个负向入口、28 份 contract、命令级负向、模拟 Lean 类型检查失败的 fail-closed 检查与 `pos_ct_add`/`pos_control_flow`/`pos_call` 双产物确定性；还验证 validate/manifest 的 accepted 成功（manifest schema/integrity/绑定/确定性、validate 不修改 artifact）、rejected bundle 的 validate 通过、rejected manifest 失败，以及派生 bundle 中 canonical/Lean/manifest 缺失或篡改、错误角色、错误 profile/contract/contract-AST 绑定、accepted 伪造、现有 lift artifact 列出与未列出等失败关闭场景。此外对 `pos_scalars`/`pos_void` 验证 `lift` 候选模型/义务生成、确定性、候选标记、无 accepted/verified 自报、无 Exec*/fuel、源码/契约/工具绑定和 obligations 的 `sorry` 占位（模型含 `liftIncDecValue?` helper、无 `sorry`），并把候选文件放入临时 Lean 模块树独立类型检查；对 6 个不支持的 accepted fixture、rejected bundle、canonical 篡改和 contract 不匹配验证 lift 失败关闭且不留下 lift 产物，其中 `pos_ct_add` 额外断言诊断明确报告 formal raw/cert loop-model 协议缺口（**不把 ct_add 计为成功候选**）。当前结果为 `contracts=28 positives=8 negatives=20 lift_cases=11`。

该脚本由 `tests/integration/CMakeLists.txt` 注册为 `NexusLiftFixtureTest`（`NEXUSFORCE_BUILD_TESTS=ON`、找到 GTest 和 Python 3 时），使用 `$<TARGET_FILE:NexusLift>` 和仓库内 `.tmp/nexuslift-ctest` 输出目录，label 为 `nexuslift;tool`。测试要求 Python 3 + `jsonschema`、`clang++` 21.1.8、`lake`/Lean 4.37.1 和已构建的 `NexusForceProofs`；缺失会失败而不是跳过。`.github/workflows/nexuslift.yml` 构建标准 target 并运行该 CTest（依赖安装与远程执行未在本机验证）。仓库目前只在 `tests/unit`/`tests/integration` 内调用 `enable_testing()`，从 build 根运行 `ctest -N` 发现 0 个测试是既有问题；CTest/CI 从 integration 目录运行。

## 正向（P1 + contract 通过）

| fixture | 入口函数 | 覆盖点 | 预期 |
|---|---|---|---|
| `pos_ct_add` | `neforce::inner::ct_add` | 生产 `ct_add`；三个指针 region；length=`count`；alias 完整；loop-1 measure=`count - i` | `inspect` exit 0；`extract` exit 0 并写双产物 |
| `pos_scalars` | `nl_fixture::pos_scalars` | bool/u8/u16/u32/u64、算术/位运算/移位/比较/逻辑、`?:`、显式 `static_cast`、if/else、局部 const 标量、复合赋值 | 同上 |
| `pos_control_flow` | `nl_fixture::pos_control_flow` | for/while/do、break/continue、inc/dec、loop-1..3 与 measure（parameter/local/literal/add/sub） | 同上 |
| `pos_arrays_struct` | `nl_fixture::pos_arrays_struct` | 局部数组 `{}` 零初始化、数组元素读写、简单 struct 默认/复制初始化、字段读写、整体赋值 | 同上 |
| `pos_call` | `nl_fixture::pos_call` | 无指针、无循环 helper 调用；调用作为局部初始化 RHS 与独立表达式语句；unused `u64*` 指针与 constant-length `read_write` region | 同上（见下方闭包 contract 缺口） |
| `pos_struct_value` | `nl_fixture::make_pair`、`nl_fixture::sum_pair` | struct by-value 返回与参数、字段读写；两个入口各有一份 contract | 同上 |
| `pos_void` | `nl_fixture::pos_void` | `void` 返回、无值 `return`、if/else、局部读写 | 同上 |

accepted `extract` 产物中的 Lean 文件由受信前端编码，import `NexusLift.P1.Ast` 与 `NexusLift.P1.Contract`，定义 `NexusLift.Ast.«<entry-qualified-name>».program : NexusLift.P1.Program`、`entryContract : NexusLift.P1.Contract` 以及平行的 `CanonicalAstProvenance` wrapper；JSON 与 Lean 均从同一 accepted 内部模型生成，并绑定 canonical JSON integrity 摘要与 contract 文件 SHA-256。`entryContract` 映射 contract JSON 的 regions/aliasing/loops 全部字段；contract 的 schemaVersion/functionName/sourceFile/sourceSha256/notes 元数据在 provenance wrapper 的 `CanonicalContractProvenance` 中。

## lift 候选测试（当前子集）

`NexusLift lift` 当前默认对无循环/无调用子集生成候选 `lift.model.lean`（shallow `Model.Program`/函数）和 `lift.obligations.lean`（候选 `Translation.Valid` 定理 + 明确标注的 `sorry` 占位）；不证明、不写 accepted/verified 字段。循环 AST/inc/dec/contract-measure 生成基础设施已实现，但 looped candidate 输出受 formal raw/cert 协议阻塞；`ct_add` 当前是明确接口缺口而非成功候选。当前 CTest 的 lift 覆盖：

- 成功：`pos_scalars`、`pos_void`；检查两产物存在、确定性、候选标记、源码/契约/工具绑定、无 `ExecStmt`/`ExecSeq`/`ExecLoop`/`ExecCall`/`ExecEntry`、无 fuel、模型无 `sorry`（含 `liftIncDecValue?` helper）、义务含 `Translation.Valid` 与 `sorry`；并把 `canonical.ast.lean` 作为 `NexusLift/Ast.lean`、候选模型/义务放到约定模块路径，独立 Lean 类型检查候选模型和 obligations，确认 obligations 类型检查报告 `sorry` 占位。
- 循环基础设施：扫描/生成 `for`/`while`、`for` init/step、`inc_dec`、contract `loopMeasure?` measure 和 provisional raw loop helpers；provisional helper 用 `termination_by` + `decreasing_by all_goals sorry`，本机临时类型检查通过（明确报告 `sorry` 占位），但默认 `lift` **不输出** looped candidate，因为 formal raw/cert protocol（`LoopCertificates`/open builder/证书后 accepted `Model.Program`）未冻结。`pos_ct_add` 因此以 `NL-P1-UNSUPPORTED` 失败关闭并报告该缺口，不计为成功候选。
- 失败关闭（exit 1，不留下 `lift.model.lean`/`lift.obligations.lean`，已有旧 lift 文件也会被移除）：`pos_ct_add`（formal raw/cert loop-model 协议缺口）、`pos_control_flow`（do-while/break/continue/nested）、`pos_call`（调用闭包）、`pos_arrays_struct`（数组/struct/零初始化）、`pos_struct_value` 两个入口（struct 参数/返回、默认初始化）、rejected bundle、canonical 篡改和 contract 不匹配。
- 生成模型 import 受信 `NexusLift.Ast`，直接使用其 `program`/`entryContract`/`provenance`；候选模块约定为 `NexusLift/Ast.lean`、`NexusLift/Generated/Model/<component>.lean`、`NexusLift/Validation/<component>.lean`（`<component>` 为确定性清洗的入口名 + SHA-256 前缀）。
- 除当前子集覆盖的构造外，入口指针/region 路径当前没有 accepted 的无循环/无调用 pointer fixture 覆盖；数组/struct 整体赋值、by-value struct 参数/返回不在子集。

## 负向（P1 拒绝）

| fixture | 入口函数 | 预期诊断 |
|---|---|---|
| `neg_bool_equal` | `nl_fixture::bool_equal` | `NL-P1-EXPR`：bool `==` 经整数提升，拒绝 |
| `neg_bool_not_equal` | `nl_fixture::bool_not_equal` | `NL-P1-EXPR`：bool `!=` 经整数提升，拒绝 |
| `neg_narrow_shift` | `nl_fixture::narrow_shift` | `NL-P1-EXPR`：非字面量 u8 移位计数被提升 |
| `neg_conditional_signed` | `nl_fixture::conditional_signed` | `NL-P1-EXPR`：`?:` 结果为有符号 int |
| `neg_conditional_mixed` | `nl_fixture::conditional_mixed` | `NL-P1-EXPR`：bool/无符号混合分支 |
| `neg_condition_nonbool` | `nl_fixture::condition_nonbool` | `NL-P1-EXPR`：条件不是 bool |
| `neg_signed_type` | `nl_fixture::signed_type` | `NL-P1-TYPE`：typedef 解析到 signed |
| `neg_raw_builtin` | `nl_fixture::raw_builtin` | `NL-P1-TYPE`：声明中使用裸 builtin |
| `neg_macro` | `nl_fixture::macro_use` | `NL-P1-MACRO`：函数内宏展开 |
| `neg_init` | `nl_fixture::missing_init` | `NL-P1-INIT`：局部标量缺少初始化器 |
| `neg_array_init` | `nl_fixture::array_init` | `NL-P1-INIT`：局部数组缺少 `{}` 零初始化 |
| `neg_pointer_local` | `nl_fixture::pointer_local` | `NL-P1-POINTER`：局部指针变量 |
| `neg_struct_default` | `nl_fixture::struct_default` | `NL-P1-STRUCT`：字段缺少默认成员初始化器 |
| `neg_call_external` | `nl_fixture::call_external` | `NL-P1-FUNCTION`/`NL-P1-CALL`：调用无定义函数 |
| `neg_recursion` | `nl_fixture::recursion` | `NL-P1-CALL`：递归调用 |
| `neg_call_callee_pointer` | `nl_fixture::call_pointer` | `NL-P1-CALL`：callee 有指针参数 |

## 负向（contract 语义拒绝，P1 本身通过）

| fixture | 入口函数 | 预期诊断 |
|---|---|---|
| `neg_contract_region` | `nl_fixture::store` | `NL-REGION`：代码写 region，但 contract 声明 `read` |
| `neg_contract_alias` | `nl_fixture::copy` | `NL-ALIAS`：write region 与另一 region 声明 `may_alias` |
| `neg_contract_loop` | `nl_fixture::loop_contract` | `NL-LOOP-CONTRACT`：loop span 与 canonical loop 不一致 |
| `neg_contract_binding` | `nl_fixture::simple` | `NL-CONTRACT`：source SHA-256 不匹配 |

上述负向入口的 `extract` 预期：exit 1，只写 `canonical.ast.json`（`status=rejected`、`ast=null`），不写 Lean。其 rejected bundle 的 `validate` 预期 exit 0（确认完整拒绝且没有候选 artifact）；`manifest` 预期 exit 1 且不写 `manifest.json`。

## 命令级负向

| fixture | 命令要点 | 预期 |
|---|---|---|
| `neg_profile` | `--profile neg_profile/profile.json`（从 p1.json 复制并改动字段，未重算 integrity） | exit 1，`NL-PROFILE` |
| `neg_toolchain` | `--compile-args neg_toolchain/args.json`（`["-m32"]`） | exit 3，`NL-TOOLCHAIN` |

`neg_profile/tu.cpp` 与 `neg_toolchain/tu.cpp` 只提供 `--tu`/`--function` 所需的最小输入；这两个 fixture 在进入前端分析前就被 profile/flag 校验拒绝。

## 精确缺口

- **lift 子集、循环 raw/cert 协议与证明缺口**：当前默认只实现无循环/无调用、单入口、标量/void 返回、标量表达式初始化局部、赋值、if/else、值/void return 的候选生成；`Translation.Valid` 义务仍是 `sorry` 占位，候选模型/义务不是证明。数组 `{}` 零初始化与 struct 默认初始化受 `Model.Primitive` 边界限制而 fail-closed；inc/dec 已用 `readLValue?`/`evalBinaryStrict`/`writeLValue?` 展开为 `liftIncDecValue?` helper（provisional 循环基础设施使用）。循环基础设施已实现但 `ct_add` looped candidate 因 formal raw/cert loop-model 协议未冻结保持 fail-closed；缺口包括：无 model 侧 `LoopCertificates`/raw builder 类型或 accepted `Model.Program` 构造接口、无可信 model loop measure/condition helper 的 `Model.Primitive` 入口、无通用 invariant/reachability/measure-decrease 证书字段和 ct_add reference 的冻结 module/symbol 名称。`do_while`/`break`/`continue`/nested/calls/arrays/structs 继续 fail-closed；入口指针/region 路径没有 accepted 无循环/无调用 fixture 覆盖；`check` 未实现。
- **callee contract 覆盖**：单 function sidecar 无法独立校验调用闭包中其它函数的 contract；带指针参数或含循环的 callee 当前 fail-closed 拒绝，`pos_call` 的无指针无循环 `helper` 仍没有独立 contract 校验。这是待决缺口，本任务未修改冻结 schema/profile。
- **entry contract 已编码；callee contract 未编码**：`canonical.ast.lean` 现在包含语义 `entryContract : NexusLift.P1.Contract`，映射 contract JSON 的 regions/aliasing/loops；contract 的 schemaVersion/function/source/hash/notes 元数据在 provenance wrapper。调用闭包内 callee 的 contract 仍未编码/独立校验；contract 的 proof/gate 绑定仍是后续工作。
- **struct 元数据**：当前 `NexusLift.P1.StructDef`/`FieldDef` 不携带 `qualified_name`/`namespace`/`span`/field span；实现用平行 `CanonicalAstProvenance` 记录，未修改 `formal/**`。语义 `Program` 本身仍只有 struct name/fields 与解析后的 defaults。
- **诊断消息粒度**：bool 提升、窄无符号提升目前可能统一报告为 `signed, character, or floating operands are not supported by P1`，而不是分别指出具体提升。拒绝行为本身已覆盖。
- **语义义务**：loop measure 只检查循环处可见性与允许的无符号标量类型，不证明递减；越界、除零、null/length、region 访问越界、缺失 return 等仍是后续 Lean obligation。
- **validate/manifest 静态边界**：validate 不运行 Clang/Lean，不证明 Lean 定理；对 rejected bundle 不重跑 contract 语义绑定（拒绝原因可能正是该绑定）；manifest 只是候选 provenance 索引，不是证明或 L2 证据，且不写 accepted/verified 字段。
- **测试接入**：仓库内验证脚本已覆盖 validate/manifest 成功与失败关闭、`lift` 候选子集成功/确定性/Lean 模块类型检查与失败关闭，并已注册 `NexusLiftFixtureTest` CTest；新增 `.github/workflows/nexuslift.yml` 构建标准 target 并运行 CTest。远程 CI 未在本机验证；仓库根 `ctest` 因 `enable_testing()` 仅在测试子目录而发现 0 个测试（既有问题），NexusLift CTest 从 `tests/integration` 运行。
- **CMake 环境**：标准 `NexusLift` target 已在最小支持配置（Clang 21.1.8、系统 GTest、无 vcpkg、可选依赖 OFF）中构建并通过 CTest；默认 GCC15 的 AES intrinsics 与 Clang+vcpkg 只读锁阻塞仍存在。详细命令/结果见主 README。
