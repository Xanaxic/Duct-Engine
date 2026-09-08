# Duct Engine 文档治理规范

> 本文件是 `docs/` 的权威分类规范。**任何 agent 或贡献者在新建/输出任何文档前必须先读本文件**,
> 按下面的决策树把文档放进正确的目录、用正确的命名。`AGENTS.md` 的必读清单已指向此处。
>
> 立此规范的原因:`docs/` 曾因"没有规矩管 agent 把文档输出到哪"而失控 —— `implementation/`、`plans/`、
> `maintenance/` 各自堆积同类文档,命名三套并存。根治办法不是反复清理,而是管住入口:**一类文档只有一个家。**

## 顶层目录(白名单 —— 只允许以下七个,不得新建顶层目录)

| 目录 | 放什么 | 治理 |
|------|--------|------|
| `architecture/` | 模块设计文档:职责 / 依赖 / 接口 / 设计决策。带 archmap front-matter。 | archmap 机器强制 |
| `standards/` | 机器强制的 blocking 不变量账本(每个 slug 对应模块 front-matter 的 `implements`)。 | archmap 机器强制 |
| `adr/` | 一次性架构决策记录(为什么这么定)。一经 accepted 不再改。 | `NNNN-<topic>.md` |
| `engineering/` | 开发者指南、编码约定、环境搭建、人读 runbook。**非机器强制**。 | 人读 |
| `plans/` | **所有活跃的**前瞻文档:宏观计划、可执行 batch-spec、remediation 计划。 | 完成后移入 `archive/` |
| `archive/` | **所有已完成 / 已废弃**的计划与 spec。只读,不被活跃文档引用。 | 按来源分子目录 |
| `reference/` | 基准数据、参考表(如 benchmark baseline)。 | 按内容 |

## 决策树:我要写一份文档,放哪?

1. **是模块的设计 / 契约文档吗?**(职责 / 依赖 / 接口) → `architecture/`,走 archmap 流程。
2. **是一条要被机器校验的 blocking 标准吗?** → `standards/`(连带 archmap)。
3. **是一次性的、要永久留痕的架构决策吗?** → `adr/`。
4. **是给人读的约定 / 指南 / 环境 / runbook 吗?** → `engineering/`。
5. **是一份要落地的计划或可执行 spec 吗?** → `plans/`(用命名区分类型,见下)。
6. **是基准数据 / 参考表吗?** → `reference/`。
7. **拿不准?** → 不要新建目录或文件。先重读本表;仍不确定就在现有最贴近的目录里放,或问维护者。

## 命名规范

- 宏观计划:`<topic>-plan.md`(如 `core-foundation-and-benchmark-macro-plan.md`)
- 可执行 spec:`batch-<id>-<topic>-spec.md`(如 `batch-A0-benchmark-isolation-contract-spec.md`)
- ADR:`NNNN-<topic>.md`(四位序号)
- 标准:`<slug>.md`(slug 必须与模块 front-matter 的 standards key 一致)
- 通用:小写、连字符分隔、**不得含空格或大写或特殊字符**(`&`、日期前缀等历史命名不再使用)

## 生命周期规则(治"乱"的核心)

- 计划 / spec **完成或废弃后,移入 `archive/`**,不得留在 `plans/`。这是防止 `plans/` 再次变成垃圾抽屉的关键。
- `archive/` 内文档**不被活跃文档引用**;若活跃文档需引用它,说明它其实还活跃,不该归档。
- `archive/` 按来源分子目录(如 `archive/phase-2/`、`archive/jobs/`、`archive/benchmark/`、`archive/legacy/`)。
- **一类文档只有一个家**:不得为同类文档新开第二个顶层目录(这正是过去 `implementation/` + `plans/` + `maintenance/`
  三处放计划导致失控的病根)。

## 不可改名的文件(高引用 + AGENTS.md 硬编码,移动 / 改名需同步重接所有引用)

- `engineering/agent-coding-guidelines.md`、`engineering/project-coding-overrides.md`、`engineering/naming-contract.md`
- `architecture/CODEBASE_REALITY.md`、`architecture/IMPLEMENTATION_STATUS.md`

## 与 archmap 的边界

- `architecture/**` 和 `standards/**` 由 `tools/archmap/` 机器强制:改动须走
  `archmap check` → `archmap generate` → `archmap check --generated` → `pytest tools/archmap/tests`,
  并重生成 `architecture/MAP.md`、`architecture/architecture.json`、`architecture/05-infrastructure/module-registry.md`。
- 其余五个目录(`adr/` `engineering/` `plans/` `archive/` `reference/`)不触发 archmap,但移动文件会打断硬编码路径引用,
  迁移时须全仓 grep 重接。

## 未来挂点(暂不实现)

本规范当前为文字约束,靠 agent 阅读 + review 遵守。若未来再次出现漂移,可仿 `tools/archmap/` 加一个轻量
`tools/docscheck`:校验 (a) 顶层只含白名单目录、(b) 文件命名合规、(c) `archive/` 不被活跃文档引用。
**现在不写脚本**,仅在此预留设计意图。
