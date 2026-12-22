---
name: unit-test-quality-metrics
description: "为 NexusForce 单元测试编写/补强提供模块分支覆盖率、边界变异杀伤率与 baseline.yaml 目标对比的流程参考。"
---

# 模块边界变异杀伤率、分支覆盖率与基线对比

用于在编写或补强 NexusForce 单元测试时，量化定位模块/叶子模块的质量缺口：测量分支覆盖率和边界变异杀伤率，并与 `baseline.yaml` 中的目标比较，优先补充真正能提升断言强度的测试。

## 前置条件

1. 在项目根目录操作；临时构建、报告和日志只写入 `.tmp/`。
2. 先读取当前 `baseline.yaml`。该文件表示**追求目标**，不是当前实测值；不要为了让指标通过而下调基线，除非用户明确要求。
3. 不执行 `git commit` / `git merge`，除非用户明确授权。
4. 先看 `scripts/coverage.py`、`scripts/boundary_mutation.py` 的当前选项；两个脚本共用 `scripts/metrics_common.py` 的模块树和基线解析。
5. 遵循 `CLAUDE.md` 的测试与编码规范；构建必须用 `cmake --build <build-dir> --target ...`，不能使用 `cmake build`。

## 模块与基线口径

- 模块树来自 `tests/unit` 的层次和 `include/NeForce` 下的 `hpp` 组件；支持嵌套模块（如 `core/file/json`、`network/http/http2`）。
- **叶子模块（leaf-module）是 `hpp` 及其对应的 `src`（如果有）成对聚合**，不是任意一侧单独统计。默认 `--scope both` 就是该合并口径；脚本在单 scope 对比时会提示。
- `baseline.yaml` 只列需要偏离父级目标的 submodule/leaf-module；未列出的节点继承父级目标。`target_source` 字段显示目标实际来自哪里。
- 目标值结尾的 `+` 表示达到该数字后继续追求 100；对比时按去掉 `+` 的数字作为达标阈值。
- 分支覆盖率按**非 throw 分支**统计：`scripts/coverage.py` 会过滤 gcov JSON 中 `throw=true` 的异常边，只把显式分支判断计入 `branches_total` / `branches_taken`。gcov 在早期返回、可抛调用或异常展开处生成的 throw 边不是有效的测试目标，不应靠触发异常或制造内存失败去覆盖；`summary.json` 的 `definition.branch_filter` 记录该口径。
- 使用 `--list` 查看检测到的节点、类型和解析后的目标：

```bash
python3 scripts/coverage.py --list
python3 scripts/boundary_mutation.py --list
```

## 指标与产物

两个脚本的输出形式已统一：

- `summary.json`：统一顶层字段（`metric`、`baseline`、`baseline_comparison`、`modules_src/include` 等）。
- `modules.csv`：每个模块/叶子节点一行，含 `current`、`target`、`target_value`、`delta`、`status`（`met` / `below` / `no_data` / `no_target`）和 `target_source`。
- `files.csv`：文件级明细，包含 `scope` 与所属 `node`。
- `uncovered.json`：覆盖率脚本产出的未覆盖行/部分分支明细。
- `mutants.csv`：边界变异脚本产出的逐变异明细，包含 `node`、`line`、`column`、`mutator`、`status`；默认已排除等价变异。
- `equivalent-exclusions.csv`：边界变异中被等价变异过滤规则排除的逐变异明细，包含 `reason`。

默认报告目录：

- 覆盖率：`.tmp/coverage/report`
- 边界变异：`.tmp/mutation/report`

## 等价变异过滤

- 根目录的 `mutation-equivalents.yaml` 记录经人工确认的等价/不可达边界变异，`scripts/boundary_mutation.py` 默认读取并从报表、模块统计和基线比较中排除这些变异。
- 每条规则使用可精确匹配 Mull 报告的字段：`file`（相对仓库根路径）、`line`、`column`、`mutator`、`replacement`、`reason`；`reason` 必填，且必须说明为何对公共行为等价或代码路径不可达。
- 只有能够证明语义等价的变异才能加入过滤文件；不要因为“难以杀死”“未被覆盖”“只影响性能”就排除。只影响性能的变异仍应保留并评估其是否真实等价；修改实现后必须复核规则行号，脚本会对未匹配任何变异的规则给出警告。
- 可用 `--equivalents PATH` 指定其他过滤文件，`--no-equivalents` 关闭过滤以查看原始杀伤率。
- 过滤结果记录在 `summary.json` 的 `equivalents` 字段（version、规则数、匹配数、排除变异数、未匹配规则）及 `equivalent-exclusions.csv`；过滤后 `mutants.csv`、文件/模块统计和 baseline 比较只包含未排除变异。原始报告仍保留在 Mull JSON 中。
- 过滤后 `definition.kill_pct` 和 `definition.kill_pct_covered` 的分母不含等价变异。

## 持续 fuzz 与多语义差分

- 正则引擎的验证除分支覆盖率与边界变异外，还必须覆盖随机不变量 fuzz 和三类语义参考：
  - `tests/resource/regex_cases.txt`：PCRE2 10.49 差分语料。
  - `tests/resource/regex_ecmascript_cases.txt`：Node.js v22 ECMAScript RegExp 语料。
  - `tests/resource/regex_posix_cases.txt`：glibc POSIX ERE 语料。
- `RegexConformanceTest` 默认加载上述三套语料；临时差分时可设置 `NEFORCE_REGEX_CONFORMANCE_FILE` 指向单文件，然后运行 `RegexConformanceTest.MatchesRecordedBehaviour`。
- `RegexFuzzTest` 支持 `NEFORCE_REGEX_FUZZ_SEED` / `NEFORCE_REGEX_FUZZ_ITERATIONS`；持续 fuzz 使用 `python3 tests/resource/regex_fuzz.py --binary <NexusForceUnitTests> --duration <秒>`。
- PCRE2 在线差分使用 `python3 tests/resource/regex_pcre2_differential.py --binary <NexusForceUnitTests> --pcre2-lib <PCRE2 8-bit shared library> --rounds <次数>`。参考基准为 PCRE2 10.49；旧版本在版本相关语义上可能存在差异。
- 不要把 PCRE2 当作 ECMAScript/POSIX 的唯一 oracle；三套语义分别使用自己的参考语料。已知差异记录在 `include/NeForce/core/string/regex.hpp` 的 `@section differences`，例如 ES 的 `$` 非多行语义、空重复/捕获组参与状态、POSIX 不提供 leftmost-longest 且量词后缀仍按 PCRE 风格解析。
- 差分测试发现不一致时，先判断是实现缺陷还是已记录的标准差异；实现缺陷应修复并加入回归测试，标准差异应更新文档与对应参考语料，不要直接删除失败用例掩盖问题。

## 常用命令

```bash
# 1. 查看模块、叶子与当前目标
python3 scripts/coverage.py --list
python3 scripts/boundary_mutation.py --list

# 2. 针对目标模块/叶子测量（开发期间可用 --gtest-filter 缩小测试范围）
python3 scripts/coverage.py core/string/regex --gtest-filter='Regex*'
python3 scripts/boundary_mutation.py core/string/regex --gtest-filter='Regex*'

# 3. 复用已有数据重算报告（不重新跑测试/变异）
python3 scripts/coverage.py core/string/regex --report-only
python3 scripts/boundary_mutation.py core/string/regex --report-only

# 4. 最终查看选定范围并检查是否低于基线
python3 scripts/coverage.py core/string/regex --report-only --fail-on-baseline
python3 scripts/boundary_mutation.py core/string/regex --report-only --fail-on-baseline

# 5. 全部节点（含叶子）的全量对照
python3 scripts/coverage.py --all --report-only --fail-on-baseline
python3 scripts/boundary_mutation.py --all --report-only --fail-on-baseline
```

- 覆盖率脚本的 `--report-only` 是 `--collect-only` 的别名，复用现有 `.gcda`；**写入新测试后必须重新运行测试**，不能用它代替最终验证。
- 边界变异脚本可用 `--report-file` 只解析既有 Mull 报告；它不会自动反映新写的测试，最终仍需重新运行 Mull。
- 等价变异过滤默认读取根目录 `mutation-equivalents.yaml`；`--report-only` 会重新应用当前过滤规则生成报告，可用 `--no-equivalents` 查看未过滤结果。
- `--baseline PATH` 指定目标文件，`--no-baseline` 关闭目标比较；`--fail-on-baseline` 在任何选中节点为 `below` 时返回非零。
- `--scope src` / `--scope include` 只覆盖单侧；叶子模块目标应按默认 `--scope both` 对比。

## 编写测试的工作流

1. **确定节点和目标**
   - 用 `--list` 找到目标模块、子模块或叶子节点。
   - 确认 `branch-coverage`、`mutation-lethality` 目标及 `target_source`；记录当前 `modules.csv` 中的 `status`、`current` 和 `delta`。
2. **识别缺口**
   - 覆盖率：查看 `summary.json`/`files.csv` 中低 `branch_pct` 的文件，以及 `uncovered.json` 中的未覆盖行和部分分支。
   - 变异：在 `mutants.csv` 中筛选目标 `node` 的 `status=Survived`（以及 `Timeout`/`RuntimeError` 异常项），按 `file`、`line`、`mutator` 定位未被杀死或未覆盖的边界；同时检查 `equivalent-exclusions.csv`，确认没有把可观测缺陷误标为等价变异。
   - `no_data` 先区分原因：例如纯测试叶子（`*_differential`）可能没有 `hpp/src`，不应直接当成生产代码缺口。
3. **设计用例**
   - 分支覆盖：分别测试条件真/假、短路表达式、空/单元素/多元素、首尾位置、错误与超时路径、平台/编译条件分支。
   - 边界变异：对 `<`、`<=`、`>`、`>=` 检查相等、刚好越界、相邻值和极值，使用可观察断言，而不只是执行到该行。
   - 对 `core/hash`、`core/container` 等叶子，同时确认 `hpp` 和对应 `src` 的行为都被测试覆盖；不要只测头文件分派层或只测实现文件。
   - 测试放在对应 `tests/unit/<module>` 下，名称格式为 `Suite.Test`；测试中非必要不写注释。
4. **重跑并比较**
   - 先跑目标测试，再重新运行覆盖率/边界变异脚本。
   - 检查 `modules.csv` 或 `summary.json` 的 `baseline_comparison.nodes`，确认 `current` 提升、`status` 从 `below` 变为 `met` 或差距缩小；同时确认没有引入新的失败/跳过。
   - 检查 `summary.json` 的 `equivalents`：确认 `unmatched_rules` 为空或已核对代码变更，且新增排除项都有明确 `reason`；最终上报同时给出过滤口径与排除数量。
   - `--min-kill-rate` 仍可用于边界变异脚本的整体最低杀伤率门槛；它与模块基线目标互补。
5. **最终验证**
   - 运行受影响模块的完整单元测试，不只运行新加用例；必要时按规定用 `cmake --build ...` 重新构建 `NexusForceUnitTests`。
   - 对并发、时序、进程类测试重复运行，排除偶发问题；不要通过删除测试、降低断言或随意加排除项来制造指标提升。
   - 检查最终 `summary.json`、`modules.csv`、`files.csv`、`mutants.csv`/`equivalent-exclusions.csv`/`uncovered.json`，记录仍未达标的节点及原因；报告需说明等价变异过滤版本与排除数量。
   - 若修改了生产代码或公共行为，按项目规则更新对应测试与 `CHANGELOG.md`；仅补测试时不要顺带做无关重构。

## 常见注意事项

- 覆盖率高不等于断言强；边界变异仍存活时，应补充精确的边界断言。
- 疑似等价变异应记录判断依据；确认等价或不可达后写入 `mutation-equivalents.yaml` 并填写 `reason`，不要为了数字把难杀/未覆盖变异标为等价，也不要修改基线掩盖问题。等价审查记录需要随实现变化复核。
- gcov 的 throw 分支为 0 是预期现象，不属于覆盖率缺口；不要把这些边列入补测清单或通过异常注入凑数。查看 `uncovered.json` 时也应确认脚本已过滤 throw 边。
- 不要使用或修改基线中的目标来让失败节点“通过”；如需改变目标，先获得用户确认。
- 两个脚本的模块检测、叶子配对和基线继承已统一；若发现模块路径未识别或基线目标未生效，先检查 `--list` 和 `target_source`，再检查 `tests/unit` 目录/组件名。

## 完成标准

- 已明确目标节点、当前实测值、基线目标以及 `met`/`below` 状态。
- 已针对低分支覆盖率或边界变异存活点补充有实际断言效力的单元测试，且测试位于正确的模块目录。
- 目标测试和相关模块完整测试通过；最终指标已重新测量并与基线对比。
- 未私自下调基线目标、删除/排除测试或 commit/merge。
- 汇报中列出：节点、当前值/目标/差值、补充的测试点、剩余缺口或 `no_data` 原因。
