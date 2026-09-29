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
7. **是一次运行的日志、堆快照或临时分析脚本吗?** → 忽略的 `build/verification/<task>/`，不放入正式文档目录。需要长期保留的精简证据按下节分类。
8. **拿不准?** → 先找该内容的现有维护者与来源，沿实际职责归属；缺少会改变范围的决定时再问维护者，不因关键词接近就塞入最近文件。

## 长期规则、任务与运行材料分开存放

同一任务可以修改多种材料，但每种材料只保留一份维护来源。引用原文，不复制出第二份合同。

| 内容类型 | 位置与更新方式 |
|---|---|
| 日后开发必须遵守的规则 | 修改 `engineering/` 中对应规则；`AGENTS.md` 只接入口，不复制专题全文 |
| 当前模块的职责、接口、所有权与失效条件 | 更新 `architecture/` 的对应模块文档；未实施的方案不写成当前能力 |
| 实际可执行的操作指南 | `engineering/` 中该主题的 runbook；只记录已核实入口、判读方法和排查步骤，不夹入批次进度 |
| 总体任务进度 | 总计划记录目标、依赖、各专题状态与入口；跨专题施工细节放对应的活跃 spec，不持续追加逐次工具输出 |
| 一项尚未完成的改动及其验收 | `plans/` 中对应专题计划或 spec；简短任务可以直接用任务消息，不要求每批再造一套文档 |
| 可重复比较的基线与必要验收证据 | `reference/<topic>/`；保留场景、源码/产物版本、配置、指标口径与精简结果。数值数据、视觉基准和人工签核分别标注，不把单次测量自动升级为验收阈值 |
| 完整日志、原始堆栈、截图序列、临时查询和改写脚本 | 忽略的 `build/verification/<task>/`；可重建大文件不提交。需要复用的脚本整理到 `tools/` 并给出调用入口，不能长期依赖被忽略的临时脚本 |

基线的版本证明以受测源码、配置与实际产物的对应为准。干净提交优先；有明确基点、相关差异及产物证据的未提交源码也可记录，不能仅凭 HEAD 或工作树是否干净决定有效性。现状测量、修复对照与已通过约束的验收基线分别标注。

内存专题的长期操作指南使用 `engineering/memory-checks.md`，精简基线与必要证据使用
`reference/memory/`；布局的视觉基准沿用 `reference/editor-ui/`，布局和资源的行为回归放
对应 `tests/` 模块。以上是落位约定，只在产生实际内容时创建文件，不提前铺空目录、空表或状态骨架。
代码、测试与工具的职责划分见 [维护规则 §5](engineering/code-maintenance.md#5-内容归属与增量整理)。

已有 `plans/evidence/` 等历史证据本轮保持路径；新材料按上表落位。搬迁旧材料必须同时处理消费者与引用，
不能在其他 agent 使用中的计划、清单或证据目录上直接归档。任务结束时，将仍需日常引用的规则、操作说明和
必要证据留在上述长期位置，再按生命周期规则归档执行计划。活跃文档不依赖已归档计划来解释当前合同。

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

- 架构 front-matter、依赖/状态/标准声明或架构可见 CMake target 的变更触发 archmap，
  具体命令以根 AGENTS.md 的 Architecture Doc Changes 为准。仅正文措辞或符号改名不自动触发生成。
  生成文件不手改。
- 其余五个目录(`adr/` `engineering/` `plans/` `archive/` `reference/`)不触发 archmap,但移动文件会打断硬编码路径引用,
  迁移时须全仓 grep 重接。

## 文档检查

本规范仍靠 review 管住目录和命名。正文职责用 [seiso](https://github.com/scarletkc/seiso) 检查，配置在仓库根 [`seiso.toml`](../seiso.toml)。

```powershell
uv tool install seiso
seiso check
seiso check --preview
```

`seiso check` 只跑稳定规则。`--preview` 是实验规则，会误报，不能当提交门禁。种类按目录映射：架构、标准和工程合同是 reference，ADR 是 adr，活跃计划是 plan，`docs/archive/` 单独成域。`MAP.md` 与 `module-registry.md` 由 archmap 生成，不检查正文。

`CODEBASE_REALITY.md` 和 `IMPLEMENTATION_STATUS.md` 是现状账本，其他页面链接到它们，不另抄一份计数或完成度。
