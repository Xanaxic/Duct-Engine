# 新项目 Agent 规范接入清单（3 分钟）

更新时间：2026-04-26
目标：把统一 Agent 代码治理快速接入任意新仓库。

## 必备文件

1. `.github/copilot-instructions.md`（工作区 AI 短规则；各助手共用，路径保留给 GitHub Copilot）
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`

## 接入步骤

1. 复制三份文件到新仓库对应路径。
2. 在新仓库 `README.md` 增加“Agent 代码准则”导航。
3. 在新仓库 `AGENTS.md` 顶部声明三份文件为权威入口。
4. 根据项目实际情况，仅在 `project-coding-overrides.md` 填写差异项。
5. 提交后，用一个小改动任务验证 Agent 是否遵循规则。

## 验证清单

1. Agent 会先引用架构文档，再引用 Base/Override。
2. Agent 不会静默 fallback 掩盖错误。
3. Agent 输出命名、结构、测试门槛与仓库约定一致。
4. PR 评审可通过“Base + Override”逐项核对。

## 推荐提交

`docs(governance): bootstrap agent coding standards`
