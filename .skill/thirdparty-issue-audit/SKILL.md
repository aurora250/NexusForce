---
name: thirdparty-issue-audit
description: "采集第三方 GitHub issue（如 proxygen、Beast、POCO、cpp-httplib），对照 NexusForce 代码逐项审查并生成 docs/thirdparty/*.json DEBUG 文件；默认只读业务代码。"
---

# 第三方 issue 采集、审查与 DEBUG JSON

用于把第三方库的 GitHub issue 采集下来，对照 NexusForce 的实现逐项审查，输出 `docs/thirdparty/<repo>.json`。默认只写 JSON，不改业务代码；需要修复时使用 `thirdparty-issue-fix`。

## 开始前

1. 读取 `docs/thirdparty/.example.json`，以其中的 JSON 结构、字段和状态定义为准；不要沿用旧格式。
2. 确认目标仓库、是否只有 Bug label，以及用户要求的是“Bug 列表”还是“全部 issue”。
3. 检查当前 git 状态；遵循项目规则：未经明确授权不 commit、不 merge。
4. 临时数据放在 `.tmp/`，禁止写到项目根目录。
5. 大批量 issue 可按组件拆分给 subagent 审查，但最终 JSON 由主 agent 合并和校验，避免并发写文件。

## 1. 采集

GitHub API 示例：

```bash
curl -sS \
  "https://api.github.com/repos/<owner>/<repo>/issues?state=all&labels=bug&per_page=100&page=$p" \
  -o ".tmp/<repo>_bug_p$p.json"
```

- 每页 100，直到返回数量小于 100；不要把“Bug label 数量”假设为总数。
- 仓库网络受限时使用环境中的代理配置，不要把代理或 token 硬编码进文档。
- 需要 `FEATURE` / `QUESTION` 时，按仓库实际 label 拉取，例如 `feature`、`enhancement`、`question`；不同仓库 label 命名不同，先查 labels。
- 分类优先级：`BUG` > `FEATURE` > `QUESTION`。同一编号不要重复出现在多个数组。
- issue 编号是全局且不连续的；不要因为编号跳号判断遗漏。
- Bug label 中可能混有 feature request 或 question（例如 cpp-httplib #2470）；仍纳入 `BUG` 审查，但状态和理由要按实际内容写。

## 2. 审查

先建立 NexusForce 对照面：

- 用 `docs/ai/api_index.jsonl` 查相关组件，禁止凭印象假设 API 存在。
- 用 `grep` / `glob` 查源码、测试和已有审计文档。
- 对每个 issue 至少判断：
  1. 对应组件/API 在 NexusForce 是否存在；
  2. 是否存在同一代码路径或同一协议行为；
  3. 当前实现是否已经正确；
  4. 是否有可引用的回归测试；
  5. 若缺失，是无需实现，还是应当补齐 API。

状态语义严格遵循 `.example.json`：

- `FIXED`：问题在 NexusForce 的对应路径上存在且已经修复；必须填写 regression。
- `NOT EXIST`：问题在本库架构中不存在，或无需实现相关 API；reason 必须说明哪条路径/API 不存在。
- `NOT SUPPORT`：本库未实现且**应当实现**相关 API，导致无法审查该 issue；不得把单纯“API 名字不同”写成 NOT SUPPORT。
- `NOT FIXED`：问题存在且尚未修复；记录根因和相关源码，必要时给出建议。

审查质量要求：

- 不要用“架构不同”“实现不同”单独作为理由；要写清具体组件、API 或状态机。
- 同类问题可以复用组件级判断，但每条 issue 的 reason 仍要落到具体组件/功能。
- 对 HTTP/WebSocket/TLS/ICMP/SMTP/FTP 等 NexusForce 已有实现的领域，优先检查真实映射，而不是直接判 NOT EXIST。
- 对 POCO/Beast/Proxygen 这类与 NexusForce API 差异大的库，重点区分“架构无需实现”（NOT EXIST）与“应当补齐功能”（NOT SUPPORT）。
- 对大规模列表（如 995 条）：先按组件统计，再分批审查和抽查；不要只按标题批量套模板。

## 3. 写 JSON

文件路径：`docs/thirdparty/<repo>.json`。

结构：

```json
{
  "BUG": {
    "123": {
      "name": "issue title",
      "state": "FIXED",
      "reason": "",
      "regression": {
        "tests/unit/...": ["Suite.Test"]
      }
    }
  },
  "FEATURE": ["456"],
  "QUESTION": ["789"]
}
```

规则：

- `BUG` 是对象，key 为 issue 编号字符串。
- `FEATURE` / `QUESTION` 是编号字符串数组。
- `FIXED` 的 `reason` 留空；`NOT EXIST` / `NOT SUPPORT` / `NOT FIXED` 的 `reason` 必填。
- regression 的路径相对仓库根目录，测试名格式为 `Suite.Test`，并必须真实存在于测试源码中。
- 修复 `NOT FIXED` 时使用 `thirdparty-issue-fix`；不要在本 skill 中改业务代码。

## 4. 校验

生成后必须校验：

```python
import json
from pathlib import Path

d = json.load(open("docs/thirdparty/<repo>.json"))
assert set(d) == {"BUG", "FEATURE", "QUESTION"}

states = {"FIXED", "NOT EXIST", "NOT FIXED", "NOT SUPPORT"}
for num, entry in d["BUG"].items():
    assert entry["state"] in states, (num, entry["state"])
    for path, tests in entry["regression"].items():
        text = Path(path).read_text()
        for test in tests:
            suite, name = test.split(".", 1)
            assert f"{suite}, {name}" in text, (num, path, test)
```

另外确认：

- 所有目标 issue 编号覆盖完整，无重复。
- `FEATURE` / `QUESTION` 与 `BUG` 不重叠。
- `state` 全为合法值。
- 所有 regression 文件和测试名存在。
- 输出各状态数量、`NOT FIXED` 清单和未决风险；如果 audit-only，明确说明未改业务代码。

## 完成标准

- JSON 语法正确，结构与 `.example.json` 一致。
- 每条 BUG 都有具体 reason 或真实 regression。
- 覆盖目标 issue 列表，无静默遗漏。
- 未修改第三方源文件，未私自 commit/merge。
