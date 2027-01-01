# NexusLift P1 Profile（v1.0）规范

> 日期：2027-01-01  
> 状态：**阶段 0 已由 lead 复核通过并冻结（lead-approved-frozen；lead 在用户批准的 version gate/v1.0 P1 范围内接受，非用户逐项批准），待实现阶段验证；NexusLift 尚未实现，阶段 5 尚未开始**。  
> 对应机器文件：[`profiles/p1.json`](../profiles/p1.json)；profile 版本 `1.0.0`，profile SHA-256：`257ca71f33ede32637da2149fbebca73bfe91a6ce1c72505e32c3be860ae94f7`。  
> 本文是人和评审可读的规范；字段级规则以 `p1.json` 为准。本文不构成任何 L2 证据，也不构成工具验收通过。
>
> 设计背景：[C++→Lean L2 工程方案](../../../docs/design/CRYPTO_CPP_LEAN_ENGINEERING.md)；工具骨架：[README](../README.md)；阶段 0 检查清单：[STAGE0_CHECKLIST.md](STAGE0_CHECKLIST.md)。

## 1. 范围与授权

### 1.1 这个 profile 是什么

P1 是 NexusLift v1.0 的受支持 C++ 源级子集。NexusLift 对**一次选择的函数及其 P1 调用闭包**执行：

- `inspect`：检查源函数是否落在 P1 内，以及契约是否齐全；
- `extract`：把源函数和调用闭包提取为规范 C++ 子集 AST（JSON），并生成由受信任前端产出的 Lean AST 编码；
- `lift`：由（不受信任的）lifter 生成候选 Lean 实现模型和翻译有效性义务；
- `validate` / `manifest` / `check`：验证候选包的一致性、生成候选 manifest，或进行本地诊断检查（见 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md)）。

**P1 的边界就是本文件的边界。** 不在 P1 内的源结构必须被拒绝，不能静默跳过、近似、忽略或“当作没有影响”。

### 1.2 用户已批准并记录的决定（2027-01-01）

| 决定 | 状态 |
|---|---|
| 采用版本闸门；v1.0/P1 验收只解锁 P1 覆盖函数的官方 L2 | 用户已批准，记录于 profile `authorization` |
| v1.0/P1 包含简单定长 struct | 用户已批准 |
| P1 形式语义由本项目自研 | 用户已批准 |
| translator/lifter 不受信任；由 Lean kernel 与独立 gate 检查 | 用户已批准 |
| 接受 Clang 前端、规范化层、P1 语义、人工规格的残余 TCB | 用户已批准 |
| Clang 21.1.8；Linux x86-64；C++20 | 用户已批准 |
| 交付形态为 `tools/NexusLift` 源码工程和可构建 CLI；不提交预编译二进制作为仓库主体 | 用户已批准 |
| 不链接 Clang/LLVM/Lean；重型依赖与主库构建隔离 | 用户已批准 |

**本文的细粒度 P1 规则已由 lead 于 2027-01-01 在用户批准的 version gate/v1.0 P1 范围内复核接受，作为 v1.0/P1 实现边界冻结**（包括 struct 精确范围、区域/别名契约、循环 measure、调用闭包限制、初始化规则、CLI/错误码等）。**这是 lead 的技术冻结，不是用户对细项的逐条批准；未来扩大范围必须走后续版本。** 阶段 0 冻结不等于 NexusLift 已实现或阶段 5/工具验收通过。

### 1.3 ct_add 在 P1 内

`neforce::inner::ct_add`（`src/core/crypto/ct_arith.hpp` 第 41–49 行）**在 v1.0/P1 内**，前提是：

- 使用当前快照的源码，且有覆盖 `result`/`lhs`/`rhs` 三个指针参数的契约 sidecar；
- 契约给出三个长度均为参数 `count` 的区域，`result` 为写区域，`lhs`/`rhs` 为只读区域，写出全部别名对，且循环 `loop-1` 带 measure `count - i`；
- 该函数仅作为**工具验收 fixture** 使用时不构成官方 M1R L2；只有 NexusLift v1.0/P1 验收通过、经过 L2 proof gate 并完成正式登记后，才能作为函数级 L2 evidence。

### 1.4 P1 之外的常见项目结构

以下项目结构明确不在 P1 v1.0；它们不会因为 P1 支持操作符/struct 就被隐式接受：

- `ct_select`、`ct_mod_sub` 等通过 `ct_opaque_mask` 使用 `volatile` 的函数及其下游点函数；
- `bigint` 的 class、`vector`/`secure_allocator`、异常、`thread_local` Montgomery cache、多翻译单元；
- M2 的 NIST/Curve25519/Ed448 公共 API 中的 class、方法、switch、全局常量、异常、外部 hash 依赖；
- 引用参数/引用成员、指针到 struct、按值 class、动态分配、模板、容器、lambda、函数指针等。

这些需要后续工具版本（版本闸门）或经评审的源码重构，不能在 P1 的验收声明中“顺带覆盖”。

## 2. 目标与工具链

| 项 | 冻结值/规则 |
|---|---|
| 平台/架构 | Linux x86-64 |
| ABI | LP64 |
| 目标三元组 | `x86_64-unknown-linux-gnu` |
| C++ 标准 | C++20，扩展关闭（`-std=c++20`） |
| Clang | 精确 21.1.8（`clang++` 必须版本匹配；不接受其他版本） |
| 指针/size_t 宽度 | 64 bit |
| `bool` 对象大小 | 1 byte（逻辑值 true/false） |
| 自然对齐（bits） | bool/uint8: 8；uint16: 16；uint32: 32；uint64: 64；无 over-alignment |
| 标量宽度 | `uint8`:8、`uint16`:16、`uint32`:32、`uint64`:64 |
| 编译参数 | 必须有 `-std=c++20` 与目标三元组；实际生效的 flags/defines 必须被记录到 canonical AST 和 manifest |
| 位置 | 验证翻译单元内的定义；P1 v1.0 不做一般多翻译单元链接 |
| 目标源 | 一次选择一个入口函数；其调用闭包中的所有被调用函数也必须是 P1 |

**禁止的编译参数示例**（详见 `p1.json`）：`-m32`、`-mx32`、`-fshort-enums`、`-fpack-struct`、`-ffast-math`、`-Ofast`、`-std=gnu++20`、`-fms-extensions`、`-fgnu-keywords`、所有 `-fsanitize=` 前缀及会改变已定义行为的 sanitizer 恢复选项。任何改变 ABI、类型布局、语言方言、符号性规则或所选函数语义的 flag 都不允许；不能靠未记录的环境默认值。

`clang` 的解析结果受 include 环境与预定义宏影响。工具必须记录翻译单元、相关源文件哈希、有效编译参数和 profiles；对于 P1，源文件应显式使用固定宽度 typedef（见 §3）。

## 3. 类型系统

### 3.1 规范标量类型

canonical AST 只使用以下 canonical 标量类型：

`bool`, `uint8`, `uint16`, `uint32`, `uint64`。

`size_t`（标准或项目的别名）在目标上必须解析为 **uint64**。`neforce::uint32_t`、`neforce::uint64_t`、`neforce::size_t` 等项目 typedef 可以出现在函数类型中；规范化后分别成为 `uint32`、`uint64`、`uint64`。源类型拼写（如 `neforce::uint32_t`、`std::size_t`）可以记录在 canonical type 节点的 `spelling` 中，但不改变 canonical 类型。

### 3.2 源类型拼写与 typedef

- 选定函数及其闭包中，**对象类型、参数类型、返回类型、字段类型、cast 目标类型**必须写成：
  - `bool`；或
  - 解析为允许标量宽度的 typedef 名（标准 typedef、项目 typedef 均可）；或
  - 简单 struct 类型名 / 解析为简单 struct 的别名。
- **选定声明中不允许裸 builtin 整数拼写**（如 `unsigned int`、`unsigned long`）。裸 builtin 只允许出现在函数之外的 namespace-scope typedef/using 定义中（例如项目 `types.hpp` 的 `using uint32_t = unsigned int;`）。
- namespace-scope 的类型别名若解析到允许的标量或简单 struct 类型，则允许；解析到指针、数组或其它类型则拒绝；typedef 若解析为 `unsigned char`，按 `uint8` 处理。**函数内的局部类型别名拒绝**。
- 允许的 typedef 目标包括 `unsigned char`（通过 `byte_t` 等 typedef 到达）；裸 `unsigned char` 声明本身不满足“固定宽度 typedef 拼写”规则。
- 允许的字符类型仅限通过 typedef 解析到 `uint8` 的 `unsigned char`；`char`、`signed char`、`wchar_t`、`char8_t`、`char16_t`、`char32_t` 拒绝。
- 有符号整数类型、浮点类型不允许作为对象、参数、返回或字段类型；`void` 只允许作为函数返回类型。整数 literal 的 C++ 类型可以是 `int`，但它必须经过允许的转换规则进入允许的无符号运算；具体规则见 §7。

> 这样做的目的：既让生产代码的项目 typedef（例如 `uint32_t`、`size_t`）可用，又在源级别强制“显式固定宽度类型”；同时避免标准 `unsigned char`/`char` 等隐式宽度/符号性语义进入 P1。

### 3.3 const 限定

允许：

- by-value **标量**参数的顶层 `const`（例如 `const size_t count`）；
- 局部**标量**变量的 `const`（初始化后只读）；
- 指针 **pointee** 的 `const`（`const uint32_t*`，只读区域）。

拒绝：

- 指针参数的顶层 `const`（如 `uint32_t* const p`）；
- 简单 struct 对象、struct 字段、struct 参数的 `const`；
- 局部数组、返回类型的 `const`；
- `volatile`、`mutable`、其它 cv 限定。

### 3.4 简单定长 struct（v1.0 精确范围）

用户已批准 v1.0/P1 包含“简单定长 struct”；阶段 0 由 lead 冻结以下**最小但完整**的 struct 语义（作为 v1.0/P1 实现边界）：

**定义位置与语法**

- 只在**具名 namespace 作用域**定义；匿名 namespace 中包含选定函数或所用 struct 时拒绝。全局 namespace 按具名 root 处理。
- 只允许 `struct` 关键字；`class`、`union` 拒绝。必须有名字，且至少有 1 个字段。
- 不允许嵌套 struct 定义或嵌套 struct 字段。
- 不允许成员函数、构造函数、析构函数、转换/重载运算符、静态数据成员、基类、虚函数、嵌套类型、模板、访问限定符（`public:`/`private:`/`protected:`）、attributes、`alignas`/packing 等。
- 不允许 bitfield、flexible array member、匿名 struct/union。

**字段类型（精确回答“字段类型/嵌套/指针/数组”）**

- 字段可以是：
  - `bool`；
  - 允许的无符号标量 typedef（`uint8`/`uint16`/`uint32`/`uint64`，可由项目/标准 typedef 拼写）；
  - **一维定长数组**，元素类型为允许的无符号标量 typedef；长度必须是正的编译期整数常量。
- **嵌套 struct 字段：不允许。**
- **指针或引用字段：不允许。**
- **数组 of struct / 数组 of bool / 数组 of 指针 / 多维数组：不允许。**
- 字段不能带 `const`、`volatile`、`alignas` 或 packing。
- 允许字段使用 namespace-scope 的 type alias（解析到上述类型），但最终类型必须是上述类型之一。

**默认成员初始化器（强制）**

- **每一个字段都必须有默认成员初始化器**：
  - 标量字段：必须是字段类型的编译期常量（字面量或允许的 namespace-scope `constexpr` 标量；不允许函数调用、构造调用、非 const 表达式）；
  - 数组字段：必须是空初始化器 `{}`（全部元素零初始化），不接受值列表。
- 缺少默认成员初始化器的 struct 拒绝。因此 P1 的 struct 局部变量默认初始化时全部字段均有确定初值。

**对象属性与使用**

- struct 必须 trivially copyable；无用户提供的 special member functions。
- 允许：局部变量（默认初始化或从同一 struct 类型复制初始化）、按值参数、按值返回、同类型整体赋值、字段/数组元素赋值、字段/数组读取。
- 拒绝：按值列表/聚合初始化（`S s{1,2}`）、`S s = { ... }`、`const` struct、空 struct、指向 struct 的指针或引用、struct 数组、嵌套 struct、`sizeof`/布局观察。
- 按值参数/返回/赋值的语义是字段值复制（数组字段逐元素复制）；不依赖 ABI 布局（P1 没有指向 struct 的指针/引用，也没有 `sizeof`）。
- 注意：项目 `ct_point`、`ct_mont_context` 等结构体的字段形状可以被这种 struct 规则描述（含数组成员和 `{}` 默认初始化），但使用 `ct_point&`/`ct_mont_context&` 的函数需要引用语义，**不在 P1 v1.0**；要进入后续版本需先批准引用/struct指针支持。

### 3.5 数组（非 struct 字段）

- 允许作为**局部变量**或 **struct 字段**，一维，元素为允许的无符号标量（不含 bool、struct、指针）。
- 长度必须是正的编译期整数常量；拒绝 VLA。
- 局部数组声明必须用 `{}` 零初始化；struct 字段数组的默认成员初始化器必须是 `{}`。
- 不允许数组参数/数组返回、数组 decay、数组整体赋值、多维数组。P1 v1.0 函数调用不允许任何指针参数，因此数组也不会通过调用参数 decay。
- 数组元素赋值/读取通过 `a[i]`；越界是必须被证明的 UB 义务。

### 3.6 namespace-scope 常量

- 允许 namespace-scope `constexpr` **标量**常量（类型为允许标量，初始化为编译期常量）；不得取地址（P1 没有 address-of）。
- 不允许 namespace-scope 可变对象、非 constexpr 对象、数组、struct、`extern` 声明。
- 局部 `const` 标量、局部 `constexpr` 标量允许（必须有初始化器）；局部 const 数组/struct 不允许。
- `static` 存储期、`thread_local`、全局可变状态不允许。

## 4. 函数与函数调用

### 4.1 允许的函数

- 具名 namespace（或全局 namespace）中的自由函数；有完整定义；非模板、非重载、非 variadic、无默认参数、非 `extern "C"`、不在匿名 namespace。
- 必须 `noexcept` 或 `noexcept(true)`；`noexcept(false)`、条件 noexcept、省略 `noexcept` 均拒绝。
- 允许的说明符：`inline`、`static`；拒绝 `constexpr`、`consteval`、`virtual`、`explicit`、`friend`、`extern`、`register`、`thread_local`、`volatile`、`alignas`。
- 允许的函数直接属性：`[[nodiscard]]`、`[[maybe_unused]]`；其它属性和 attribute macro 拒绝。
- 返回类型：`void`、允许的标量、简单 struct by value；不允许指针/数组/引用返回。
- 参数：必须具名；允许 by-value 标量、by-value 简单 struct、指向允许无符号标量的指针；不允许引用/数组/函数指针/指向 struct/bool 的指针/默认参数/顶层 const 指针。
- 所有 P1 函数都必须有一份契约 sidecar（可以是 regions/aliasing/loops 均为空的最小契约）。

### 4.2 调用闭包规则（v1.0 冻结）

P1 v1.0 对函数调用采取**保守、可审计的裁剪**；这不是“完整 C++ 调用语义”：

- 被调用函数必须属于同一验证闭包，且本身是 P1 函数；不允许外部函数、标准库、builtin/intrinsic、未解析函数、函数指针、虚调用。
- **被调用函数不得有指针参数/region**（P1 v1.0 不接受指针实参）。
- 调用图的边必须无环；直接和互相递归都拒绝。
- 实参必须是纯表达式，类型为允许标量或简单 struct by value；不能是指针/数组。
- 调用只能出现在：
  - 局部初始化器或赋值语句的**完整 RHS**；
  - 单独的表达式语句（返回值可丢弃）。
- 禁止调用出现在条件、数组索引、其它操作符操作数内部或嵌套调用实参中。由于实参纯且无指针副作用，调用顺序是确定的；调用自身的返回值/返回后执行按 C++20 语句顺序。
- P1 callee 无指针参数、无可变全局状态、无分配，因此其对外可观察结果只有返回值（加上可能的终止/UB 义务）。
- 这条规则使 P1 v1.0 中只有**叶函数**可以使用指针写入；带指针参数的函数不能被其它 P1 函数调用。需要按引用/指针调用辅助函数的 ct_arith/M2 代码必须等到后续版本或重构。

## 5. 内存契约：区域、长度、别名（sidecar 决策）

### 5.1 决定：使用机器可读的 specification sidecar

**不使用 C++ 注释/宏/源码内注解**。区域长度、别名和循环 termination 事实由一个人工编写、独立保存的 JSON contract sidecar 提供：

- C++ 源文件保持原样；不会因为验证而插入宏、注释处理器或编译期开关。
- 这些事实不能被 C++ 类型完全表达（指针长度/别名/循环 termination），用 sidecar 可以机器验证并哈希。
- 契约是人工规格，不是 NexusLift 生成的；工具只验证其完整性/一致性，不证明它符合用户的真实意图。契约的正确性由评审负责。
- v1.0 **要求所有 P1 函数都提供契约**，即使无指针、无循环也需空数组契约。

契约 schema：[`profiles/contract.schema.json`](../profiles/contract.schema.json)。契约必须绑定：

- `schema_version`（当前 `1.0.0`）；
- profile `id`/`version`/`sha256`（必须匹配当前 P1 profile）；
- 函数 `qualified_name`、`source_file`、`source_sha256`（应为仓库相对路径）。

阶段 0 冻结的正式 evidence 路径：`formal/proofs/contracts/<function-id>.contract.json`，其中 `<function-id>` 须匹配 `[A-Za-z0-9._-]+`；qualified name 到 function-id 的映射待 L2 目录落地。工具验收 fixture 使用自己的 fixture 路径。

### 5.2 区域（`regions`）

每个指针参数恰好一个 region entry；没有指针参数时必须为空。每个 region 必须声明：

| 字段 | 规则 |
|---|---|
| `pointer_parameter` | 函数参数名；必须存在且为该函数指针参数 |
| `element_type` | `uint8`/`uint16`/`uint32`/`uint64`；必须等于 pointee 的 canonical 类型 |
| `access` | `read`、`write` 或 `read_write`；`const` 指针只能是 `read` |
| `length` | `{kind:"parameter", name:...}`（参数必须存在、canonical 类型为 `uint64`）或 `{kind:"constant", value:N}`（N ≥ 0）；不接受算术表达式 |
| `null_when_length_zero` | 为 true 时，length==0 允许 null；否则始终要求非 null；length>0 永远不得为 null |
| `alignment` | `natural`（元素类型的自然对齐）；不允许 over-aligned |

值语义前置：调用方传入的 region 在调用期间有效且其元素已初始化；长度是公开的 region 长度。函数不得在 length==0 时解引用；对 write-only region 的读取超出访问声明即拒绝。

### 5.3 别名（`aliasing`）

- 必须为**每一对**不同指针参数给出恰好一个 `disjoint` 或 `may_alias` 关系；未声明的 pair 视为拒绝（fail closed）。重复/未知 pair 拒绝。
- 只有两个都声明为 `read` 的区域之间才允许 `may_alias`。
- 任何带 `write` 或 `read_write` 的区域与任何其他区域之间必须是 `disjoint`。
- **P1 v1.0 不支持 in-place 写入到另一个参数区域**；需要 in-place 的 `ct_select`/点运算等以后版本处理。同一区域可声明 `read_write`（函数读并写自己的区域），但不能与其它区域别名。
- 局部数组、局部 struct 对象与外部 region 是不同对象；P1 没有指向局部对象的指针/引用。
- 契约是**前件**，不是证明：L2 证明在契约声明的别名关系下进行；如果实际调用者违反契约，不在 L2 结论内。

### 5.4 `ct_add` 契约示例（示意；哈希与行号以最终 fixture 为准）

```json
{
  "schema_version": "1.0.0",
  "profile": {"id": "p1", "version": "1.0.0", "sha256": "<P1_PROFILE_HASH>"},
  "function": {
    "qualified_name": "neforce::inner::ct_add",
    "source_file": "src/core/crypto/ct_arith.hpp",
    "source_sha256": "<SOURCE_SHA256>"
  },
  "regions": [
    {"pointer_parameter": "result", "element_type": "uint32", "access": "write",
     "length": {"kind": "parameter", "name": "count"}, "null_when_length_zero": true,
     "alignment": "natural"},
    {"pointer_parameter": "lhs", "element_type": "uint32", "access": "read",
     "length": {"kind": "parameter", "name": "count"}, "null_when_length_zero": true,
     "alignment": "natural"},
    {"pointer_parameter": "rhs", "element_type": "uint32", "access": "read",
     "length": {"kind": "parameter", "name": "count"}, "null_when_length_zero": true,
     "alignment": "natural"}
  ],
  "aliasing": [
    {"left": "result", "right": "lhs", "relation": "disjoint"},
    {"left": "result", "right": "rhs", "relation": "disjoint"},
    {"left": "lhs", "right": "rhs", "relation": "may_alias"}
  ],
  "loops": [
    {"loop_id": "loop-1",
     "source_span": {"file": "src/core/crypto/ct_arith.hpp",
                     "begin_line": 43, "begin_column": 5,
                     "end_line": 47, "end_column": 5},
     "measure": {"kind": "sub",
                 "left": {"kind": "parameter", "name": "count"},
                 "right": {"kind": "local", "name": "i"}}}
  ]
}
```

`ct_add` 当前源码中的 loop 是 `for (size_t i = 0; i < count; ++i)`（行号取自当前快照；源码改变时契约必须重新生成/评审）。上例只是契约形状示例，不是已评审的契约文件。

### 5.5 区域契约如何被工具检查

- 指针参数数量、region 数量、名称、元素类型、const 访问匹配；
- length 引用的参数存在且类型为 uint64；常量合法；
- 别名 pair 完备、无重复、关系满足 write/只读规则；
- 代码对 region 的实际读/写不超出声明；
- contract 与 profile/hash/source 绑定一致；
- 循环条目与 AST 循环一一匹配，measure 变量在作用域内且类型合法。

### 5.6 契约编写的鸡生蛋问题

`extract` 需要完整契约；但 loop id 由规范化的 AST 按源顺序生成。处理方式：

- loop id 规则完全确定（`loop-1`、`loop-2`…按函数内循环语句的源顺序）；
- `inspect` 可以在**没有**契约或契约不完整时运行，报告缺少的 region/alias/loop 事实与 loop 位置，便于作者补齐契约；这种运行不能返回成功，也不产生 canonical AST；
- 正式 `extract`/`lift`/`validate`/`manifest`/`check` 必须引用完整契约。
- 工具**不生成**正式契约；如果需要，可另加仅标记为候选的辅助输出，但不得自动接受。

## 6. 初始化、存储期与值

- **局部标量**：声明时必须有初始化器（包括 `for` init 中的声明）；`const` 标量必须初始化。P1 不允许“未初始化局部标量”。
- **局部数组**：声明时必须用 `{}` 零初始化；元素之后可以赋值。
- **局部 struct**：可以默认初始化（所有字段由强制默认成员初始化器初始化），或从同一 struct 类型复制初始化；不允许带值的聚合/列表初始化。
- **参数**：by-value 参数在进入时已由调用方初始化；指针 region 由调用方保证有效且初始化。
- **未初始化读取**：P1 通过上述规则排除局部对象未初始化读取；write-only region 的读取在契约/访问一致性和证明中排除。
- **存储期**：只有局部自动对象和 namespace-scope constexpr 标量；无静态局部、全局可变对象、thread_local、extern、动态分配、placement new、union、bitfield、析构/RAII。
- **生存期**：局部对象活到 block 结束；没有指向局部对象的指针/引用；没有对象重用来绕过初始化。
- **并发**：P1 假设单线程、无信号处理、无并发修改；不建模原子/锁。

## 7. 表达式与语句

### 7.1 条件必须纯且为 bool

所有 `if`、`for` 条件、`while`、`do-while`、三元条件都必须是**纯 bool 表达式**：

- 不包含函数调用、赋值、递增/递减、volatile 等副作用；
- 不允许隐式整数到 bool 的转换（例如 `if (count)` 拒绝）；必须由比较/逻辑表达式产生 bool，或显式 `static_cast<bool>`。

### 7.2 允许的表达式

- 非负 bool/整数 literal；C++ literal 类型可以由 clang 解析，但其转换必须满足下面的无符号规则；
- 标量 local/参数（含 const）和 namespace-scope constexpr 标量的值；
- 指针索引 `p[i]`（p 是指针参数；i 是允许的无符号 index 或非负 literal）；
- 本地数组/struct 数组索引；
- struct member access；
- unary `!`（bool）、`~`/unary `-`/`+`（允许的无符号标量）；
- binary `+ - * / % << >> < <= > >= == != & | ^ && ||`，操作数和结果类型必须在允许的无符号/bool 范围内；
- `?:`（bool 条件、允许的标量分支）；
- 显式 `static_cast` 只在允许的标量类型之间；
- P1 函数调用，位置由 §4.2 限制。

### 7.3 无符号/有符号与整数提升

- P1 的**对象**不含 signed integer；但 C++ 的整数字面量/整数提升会产生 `int`。工具依赖 Clang 的完整类型检查，并按 P1 规则拒绝任何在**有符号提升类型**上进行的算术/位运算/比较/条件运算。
- 例如 `uint8_t a; a + a` 在 C++ 中先提升到 `int`，P1 拒绝；必须写成 `static_cast<uint32_t>(a) + static_cast<uint32_t>(a)`。`uint32_t + 1` 的通常算术转换结果是 unsigned 类型，允许；`uint64_t >> 32` 的字面量作为移位计数在范围内时允许。 
- `uint8`/`uint16` 可以读取、存储、复制、显式转换；参与算术/比较前必须显式 cast 到 `uint32`/`uint64`（或更宽允许类型）。
- 整数 literal 必须非负，按 C++ 类型解析；工具必须确认最终操作类型和结果类型为允许类型。不能利用 signed UB 或依赖实现定义的溢出；P1 不建模 signed 算术。
- `<<`/`>>` 的移位计数必须满足 C++ 语义和宽度约束；越界移位是 **UB obligation**，不是自动接受。
- `/`/`%` 仅允许 unsigned 操作数；除以/模零也是 **UB obligation**。
- `static_cast` 可在允许标量（含 bool）之间进行；拒绝隐式/显式 signed 目标、指针/数组/struct cast、C-style/reinterpret/const/dynamic cast。
- 运算结果和操作数的类型规则由前端口径确定；`inspect` 应给出具体拒绝原因（rule/code）。

### 7.4 允许的语句

`block`、带必需初始化器的局部声明、赋值/复合赋值、递增/递减（语句）、`if`/`else`、`for`、`while`、`do-while`、`break`、`continue`、`return`、只含函数调用的表达式语句。

拒绝：`switch`、`goto`、标签、`try/catch/throw`、`asm`、static 局部、空语句、没有所需初始化器的声明、条件中的调用/赋值/副作用、赋值表达式当作值、同一函数内的名称 shadowing/redeclaration。

赋值目标：非 const scalar local/参数、数组元素、struct 字段、同类型 struct 整体（copy）；不得写指针/数组整体；复合赋值仅允许 unsigned scalar；`++`/`--` 只能是单独语句或 for-step（结果不被使用）。每个非 void 路径必须 return；缺失 return 是必须被证明排除的 UB 义务。

## 8. 指针与内存操作（与 §5 配套）

- 指针只允许作为函数参数；可以是 `T*` 或 `const T*`，T 为允许的无符号标量 typedef。顶层 const 指针拒绝。
- 不允许指针返回、局部指针、指针字段、指针 to bool/struct/pointer、函数指针、指向局部对象的指针。
- 允许的指针操作只有 `p[i]`；禁止指针算术、比较、cast、address-of、`*` 解引用、`->`、null 指针 literal。函数无法以指针 nullness 为分支条件；length==0 的安全性由契约与证明处理。
- 所有指针参数都进入契约；写区域与其它区域不得别名；in-place 不支持。
- 局部对象和外部 region 是不同对象；不存在“局部数组传给指针参数”的 P1 调用路径（调用也不接受指针实参）。
- 越界索引、null/未初始化 region、length 与访问不一致等都是拒绝/证明义务，不得静默假设安全。

## 9. 循环与终止（sidecar measure 决策）

### 9.1 终止事实的表示

**每个 loop 必须在 contract sidecar 中有一个对应条目**，包含：

- `loop_id`：`loop-1`、`loop-2`… 由规范化器在函数内按源顺序给循环语句编号；
- `source_span`：循环语句在源文件中的位置（用于匹配和抗陈旧变换）；
- `measure`：只使用 `literal`、`parameter`、`local`、`add`、`sub` 的自然数表达式（参数/局部变量按允许无符号数值取 `toNat`，`sub` 在 Nat 上截断；工具必须证明其在循环条件下的递减性）；
- 不允许乘法、除法、调用、字段访问、移位等。

### 9.2 证明义务

- 对每个 loop，证明：在循环条件为真时 measure 是正的，且每条 backedge（包括 `continue`）后 measure 严格减小；`break`/`return` 退出路径单独处理；这蕴含循环终止。
- **没有隐式 fuel、没有固定展开次数、没有“超时即通过”**。固定 fuel/有限展开只能是辅助测试，不是 P1 验收。
- 缺少、重复、错配 loop 条目、measure 名字不在作用域、类型不允许、源位置不匹配都使函数被拒绝。
- 循环条件必须是纯 bool（见 §7.1）；不支持 goto/switch/递归。

### 9.3 与翻译验证/L2 的关系

- measure 是**人工契约**，不是已验证事实；NexusLift 生成的终止义务必须由 Lean 证明（工具可生成义务/候选证明，最终 kernel 检查）。
- 递归不在 P1 v1.0；所有终止性来自 loop measure。

## 10. 属性、宏与预处理

- 直接允许的 C++ attributes：`[[nodiscard]]`、`[[maybe_unused]]`（位置按 profile）；其它全部拒绝，包括 `[[noreturn]]`、`[[deprecated]]`、`alignas`、packing、`noinline`/`always_inline`、`gnu::*`、`clang::*`、`__attribute__`。
- 函数必须写直接 `noexcept`/`noexcept(true)`；attribute macro 不允许在选定函数声明/定义中使用。
- 选定函数声明/定义 token range 内不得出现 preprocessor directive 或宏调用；namespace/文件作用域的 include、include guard、namespace 宏、类型别名/constexpr 定义在函数之外可以使用。
- 条件编译不能改变所选函数体；实际 TU 的 include/define 环境必须记录在 canonical AST/manifest；不得依赖未记录的宏。
- 类型/宏声明若解析到 P1 范围之外（如 class、模板、指针别名）必须拒绝。

## 11. 强制拒绝项摘要

完整机器可读列表在 `p1.json` 的 `hard_rejections` 以及各策略字段；诊断码在 [`profiles/diagnostics.schema.json`](../profiles/diagnostics.schema.json)。重点：

- **类型**：signed/floating/character（除 typedef 的 uint8）、裸 builtin 声明类型、局部 type alias、reference、void 非返回用法、未解析到允许类型的 alias。
- **struct**：nested、pointer/reference field、array of struct/pointer/bool、multidimensional/bitfield、method/ctor/dtor/base/virtual/static/access/template/attribute、缺省初始化器、aggregate init、const/empty、pointer/ref to struct。
- **array**：非局部/非结构字段、bool/struct/pointer 元素、多维、VLA、array param/return/decay、array assignment、非 `{}` 初始器。
- **function**：template/overload/variadic/default args/extern C/anonymous namespace/member/lambda/operator、缺少 noexcept、条件 noexcept、非法返回/参数、未完成定义。
- **pointer**：pointer non-param、pointer to struct/bool、指针算术/比较/cast/address-of/deref/arrow/null、顶层 const pointer、pointer args to calls。
- **statement/expr**：switch/goto/labels/asm/try/catch/throw/static local/empty、条件副作用、signed promotion、narrow arithmetic without cast、call placement、assignment as value、shadowing、unsequenced side effects、unsupported operators/literals/casts。
- **call**：external/non-P1/unresolved、callee with pointer params、pointer args、recursion/cycle、indirect/virtual。
- **init/storage**：未初始化 local scalar、array without `{}`、aggregate/list init、static/global mutable、extern、dynamic allocation、thread_local、volatile、union/bitfield、const array/struct.
- **contract**：missing region/alias/loop, write alias/in-place, invalid length/access/null/alignment, missing or invalid measure.
- **toolchain**：Clang/version/target/standard/flags/profile/hash mismatch.

## 12. 版本、hash 与变更控制

- profile `id`=`p1`、`profile_version`=`1.0.0`、`schema_version`=`1.0.0`；`integrity` 记录 `sha256`。
- 哈希算法：**SHA-256 over RFC 8785 JCS (JSON Canonicalization Scheme)** serialization of the profile object **after removing the top-level `integrity` member**。`p1.json` 文件本身可保持 pretty-printed；其原始字节不是 hash 输入。
- 任何字段（除 integrity.sha256 外）修改都会改变 hash，必须重新计算并走冻结后的变更控制/版本评审；工具必须拒绝 hash 不匹配的 profile。
- `integrity.canonicalization` 必须为 `RFC8785-JCS`；不允许 float、NaN 或无界数字；profile 中只含整数/布尔/字符串/数组/对象。
- canonical AST 与 manifest 使用同一 hash 规则（移除自身 `integrity` 后 JCS/SHA-256）；contract 文件本身不自带 integrity，其 SHA-256 由 manifest/AST 引用。
- schema 文件版本当前均为 `1.0.0`；schema 变更须同步提升版本并重新评审。

## 13. 工具验收与 L2 关系

- 工具验收的具体 fixture、正/负例、命令和阶段 0/5 退出条件见 [TOOL_ACCEPTANCE.md](TOOL_ACCEPTANCE.md)。
- **v1.0/P1 验收通过前，NexusLift 的任何命令输出、generated Lean model、translation obligations、manifest、diagnostics 都不构成官方 L2 证据。**
- 验收通过后，仅对 P1 feature matrix 覆盖的函数启动官方 L2；官方 L2 还需要：
  - `formal/proofs/NexusLift/` 中的 P1 语义/翻译有效性定义（见 [LEAN_INTERFACE.md](LEAN_INTERFACE.md)）；
  - Lean kernel 检查的翻译有效性定理和 L2 细化定理；
  - 人工评审的规格/契约/假设；
  - 独立证据 gate（非 NexusLift 自报）；
  - 现有公理政策审计和源码/工具链绑定。
- `ct_add` 的工具验收 fixture 使用测试规格，不计入 L2；正式 M1R pilot 必须使用现有 `NexusForce.Crypto.ct_add` L1 模型和完整契约，且仍只是函数级 L2 候选，不等于 M1R 通过。

## 14. 阶段 0 冻结结论与后续边界

阶段 0 检查清单（[STAGE0_CHECKLIST.md](STAGE0_CHECKLIST.md)）记录了 lead 已复核接受并冻结的 P1 边界和仍待实现的事项。以下边界在用户批准的 version gate/v1.0 P1 范围内由 lead 接受为 v1.0/P1 实现边界（不是用户逐项批准；未来扩大范围必须走后续版本）：

1. simple struct 按本规范范围（by-value；无 nested/pointer/reference；全字段默认初始化器）；如果需要 `ct_mont_context&`/`ct_point&` 之类引用使用，必须作为后续版本或源码重构另行批准；
2. 函数调用闭包不接受任何指针实参/带 region 的 callee；带指针参数的函数在 P1 v1.0 只能作为入口叶函数；
3. 所有局部标量必须有初始化器、局部数组/struct 字段必须有规定的初始化；
4. 区域/别名/循环终止全部由人工 sidecar 契约表达；工具不生成正式契约；
5. CLI 命令集合、选项、退出码、版本字段与错误码（见 [CLI_AND_MANIFEST.md](CLI_AND_MANIFEST.md)）；
6. 本 profile 的精确规则和 hash 作为 v1.0/P1 冻结规范；后续变更走冻结后的版本流程。

**阶段 0 已由 lead 复核通过并冻结，待实现阶段验证；阶段 5 工具验收尚未开始。** 阶段 0 冻结不表示 NexusLift 已实现、工具验收已通过或 M1R/M2 L2 已启动；这些状态只能在后续阶段实际完成后另行记录。
