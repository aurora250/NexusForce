---
name: thirdparty-issue-fix
description: "消费第三方 issue DEBUG JSON 中的 NOT FIXED 项，定位并修复 NexusForce 代码缺陷，补充回归测试、更新 changelog 与 JSON，并完成构建和验证。"
---

# 第三方 issue 修复与验证

用于在 `thirdparty-issue-audit` 产出 `docs/thirdparty/<repo>.json` 后，处理其中的 `NOT FIXED` 项，完成代码修复、回归测试、JSON 和 changelog 更新，并做完整验证。

## 前置条件

1. 已存在对应的 `docs/thirdparty/<repo>.json`，且其中列出 `NOT FIXED` 编号。
2. 用户明确要求修复，而不仅仅是审查。
3. 先读取 `.example.json` 的状态定义和用户当前约束。
4. 未经明确授权不 commit、不 merge；临时文件只写 `.tmp/`。

## 1. 读取与分层

- 读取目标 JSON，提取所有 `NOT FIXED` 项及其 issue 标题、正文和已有 reason。
- 对每个 `NOT FIXED` 先判断：
  - 是 NexusForce 真实代码缺陷；
  - 是缺失但应当补齐的 API/功能；
  - 是 audit 误判（实际应为 `NOT EXIST` 或 `NOT SUPPORT`）；
  - 是测试问题或平台差异。
- 不要直接把 `NOT FIXED` 改成 `FIXED`；必须有代码或测试证据。
- 如果确实需要补齐较大 API 且超出当前任务，不要伪造 `FIXED`，保留 `NOT FIXED` 或改为有依据的 `NOT SUPPORT`，并报告阻塞点。

## 2. 定位

- 用 `docs/ai/api_index.jsonl`、`grep`、`glob`、`read` 查相关源码和测试。
- 先写/运行一个最小复现，确认问题在 NexusForce 上真实存在。
- 对协议问题对照 RFC 和现有实现路径，不要只修表象。
- 对并发、线程、生命周期、超时、关闭顺序类问题，必须追查真正的竞态根因；不要通过放松断言或增加 sleep 掩盖。

## 3. 修复

遵循项目编码规范：

- 兼容 C++14/17/20，兼容 Windows/Linux/FreeBSD/macOS。
- 不重复实现已有组件；先用 `docs/ai/api_index.jsonl` 和源码确认。
- 使用项目自己的 string/vector/optional/exception 等组件。
- 公有 API 的中文 doxygen 注释齐全，内部 `.cpp` 注释用英文。
- 修改公共 API/语义时更新对应头文件和测试。
- 不相关重构不要混入。
- BUG 修复必须补充回归测试；测试中非必要不写注释。

## 4. 回归测试

- 在对应的 `tests/unit` 文件中增加测试，尽量覆盖：
  - 原始复现输入；
  - 边界值；
  - 非法输入/注入输入；
  - 并发或时序路径（如适用）。
- 对集成/契约问题补充 `tests/integration` 相关测试。
- 测试名称格式为 `Suite.Test`，确保写入 JSON 的名称真实存在。
- 目标测试至少包括：
  - 新加测试；
  - 原问题相关测试；
  - 受影响模块的相邻测试。
- 对其余潜在受影响测试运行模块级测试。

## 5. 构建与验证

- 使用项目规定的构建命令：
  - `cmake --build <build-dir> --target NexusForceUnitTests --parallel`
  - 必要时构建 `NexusForceIntegrationTest`。
  - 禁止使用无效的 `cmake build`。
- 运行目标测试，再运行受影响模块的完整测试。
- 对时序/并发敏感测试重复运行，例如 50~100 次；若仍失败，继续定位根因，不能删除测试或降级断言。
- 运行：
  - `clang-format --dry-run --Werror <changed files>`
  - `git diff --check`
  - 适用的 `clang-tidy`
- 检查 `git diff`，确认没有无关改动。

## 6. 更新文档与 JSON

- 在 `CHANGELOG.md` 的 `[unreleased] / Bug Fixes` 下增加本次修复记录。
- 将目标 issue 更新为：
  - `state`: `FIXED`
  - `reason`: 空字符串
  - `regression`: 真实的文件路径与 `Suite.Test` 数组
- 若后续重新审计发现原先分类不准确，先按 `thirdparty-issue-audit` 的语义修正 state 和 reason，再更新。
- 保留其他 issue 的既有数据，不要覆盖无关条目。

## 7. 完成标准

- 目标 JSON 中所有 `NOT FIXED` 都为 `FIXED`，或有明确阻塞说明。
- 每个 `FIXED` 都有真实存在的回归测试路径和 `Suite.Test`。
- 相关测试、格式和静态检查通过。
- changelog 已更新。
- 未私自 commit/merge。
- 汇报：修复编号、根因、测试结果、是否仍有 `NOT FIXED`。

## 停止条件

遇到以下情况应暂停并报告，而不是猜测修复：

- 需要大规模 API/ABI 重设计，超出当前任务范围；
- 无法在当前环境构建或测试，且无法给出可靠验证；
- 问题属于第三方库特定平台/编译器路径，NexusForce 无需实现；
- 修复会破坏其他模块且没有可行的小范围方案。
