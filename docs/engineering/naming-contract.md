# 命名合同（Naming Contract）

更新时间：2026-09-08
适用范围：`engine/`、`editor-app/`、`runtime-app/` 内所有项目自有标识符；所有模型、所有任务。
机器强制：`tools/check_naming_budget.py`（CI preflight），债务基线 `tools/naming_budget_baseline.txt`。

## 1. 问题与目标

仓库里大量名字把本应由 **namespace、注释、参数类型** 承担的上下文塞进了标识符：
`presentation::BackendPresentationResourceRetirementTracker`、
`IssueAlreadyCompletedGpuRetirementTokenForIdleOrSynchronousWork`。每个函数局部都能读懂，
但同一模块内几十个类型只在第 4 个词才开始不同，人无法靠名字导航。

目标只有一句：**名字说"它是什么"，不说"它什么时候、为什么、怎么样"。** 剩下的上下文由
namespace 提供，条件由注释或 enum 参数提供，契约细节由架构文档提供。

## 2. 规则（机器强制）

以下每条都由 `check_naming_budget.py` 检查。规则刻意保守：宁可漏报，不产生让人想绕过的误报。

| # | 规则 | 说明 |
|---|------|------|
| N1 | **词数预算**：类型 ≤ 4 词，函数 ≤ 5 词 | 目标 2–3 词。缩写算一词（`Gpu`、`RHI`、`D3D12`），数字附着于前词（`Vec3`）。 |
| N2 | **namespace 承担限定**：类型名不得以所在 namespace 段开头 | `editor::EditorLaunchDesc` → `editor::LaunchDesc`；`project_manager::ProjectManagerActionLayout` → `ActionLayout`。函数不检查（动词开头）。 |
| N2a | 例外：后端实现 namespace `vulkan` / `d3d12` / `win32` / `sdl3` | 前缀标识"同一契约的哪个实现"（`vulkan::VulkanDevice` 与 `d3d12::D3D12Device` 并排阅读），不是回声。 |
| N3 | **名字不是句子** | 禁止 `When / Unless / Until / While / Already / Whether / Because`。`If` 只允许作单词守卫后缀（`ReleaseIfOwned`）。连接词 `For / Or / And / With / Without / After / Before / At` 最多一个，其后 ≤ 3 词。惯用语 `WaitFor…`、`ForEach…`、结尾 `…OrDefault` 不计。 |
| N4 | **后缀词典**：类型后缀只能取自 §3 | 新增后缀 = 同一 PR 修改 §3 与脚本 `BANNED_TYPE_SUFFIXES`。 |
| N5 | 外部标识符不检查 | `Vk*`、`D3D12*`、`SDL*`、`ImGui*` 等。 |
| N6 | **例外机制** | `tools/naming_budget_allowlist.txt` 一行一个：`标识符<TAB>原因`。原因必须是外部契约（持久格式、协议、标准算法名）；"改起来麻烦"不是原因。 |

N1 与 N2 叠加是刻意的：508 个超预算类型中 337 个只要去掉 namespace 回声就回到预算内。

### 名字之外的事放在哪

| 想塞进名字的东西 | 正确位置 |
|------------------|----------|
| 适用条件（Already、ForIdleWork、AtSafePoint） | 函数上方一行注释，或 `enum class` 参数 |
| 所属模块（Presentation、ProjectManager、Editor） | namespace |
| 契约细节（who owns、when valid） | 架构文档 / 类型注释 |
| 与被替代方案的区别（WithoutX、NonLegacy） | Git 历史 / ADR（见 AGENTS.md Durable Product Vocabulary） |

## 3. 后缀词典（封闭集合）

| 后缀 | 含义 | 与相近词的区别 |
|------|------|----------------|
| `Desc` | 创建输入，不可变 | 与 `Config` 的区别：不持久化 |
| `Config` | 用户可调、持久化的设置 | 来自 toml/json/注册表 |
| `State` | owner 当前可变状态（enum 或 struct） | |
| `Kind` | 封闭分类：它是哪一种 | `Mode` 是"怎么工作"，`Kind` 是"是什么" |
| `Mode` | 调用方选定的行为方式 | |
| `Policy` | 策略/规则集，可被注入替换 | 比 `Mode` 更结构化 |
| `Id` | 稳定身份值 | 不含代际 |
| `Handle` | 运行时代际句柄 | 可失效，可校验 |
| `Token` | 已完成事实的凭证 / 能力凭证 | 不是身份 |
| `Ticket` | 未完成操作的收据 | 完成后换 `Token` 或结果 |
| `Request` | 交给异步/延迟路径的输入 | |
| `Outcome` | 操作的非错误结果变体 | 错误走 `Result<T>`；不要 `XxxResult` |
| `Record` | registry 内部持有的一行 | |
| `Entry` | 列表/表中按值传递的元素 | 不由 registry 持有 |
| `Snapshot` | 某一时刻状态的不可变拷贝 | |
| `Context` | 沿调用链传递的**借用**引用集合 | 不拥有任何东西 |
| `Registry` | 按 id/handle 索引的拥有型集合 | |
| `Owner` | RAII 持有某资源的类型 | |
| `Report` | 诊断输出 | |
| `Command` | 可执行/可撤销的编辑器操作 | |
| `Pass` | 渲染 pass | |
| `Session` | 有开始与结束的一段有状态交互 | |
| `Transaction` | 全成或全败的一组操作 | |
| `Plan` | 执行前算出的步骤序列 | |
| `Event` | 已发生事实的通知 | |

**禁用后缀与替代**

| 禁用 | 原因 | 用什么 |
|------|------|--------|
| `Info`、`Data` | 什么都能装，等于没说 | `Desc` / `Snapshot` / `Record`，或直接说它是什么 |
| `Result`、`Completion` | `Result` 专属 `duct::Result<T>`；`Completion` 与之混淆 | `Outcome`，或直接命名产出物 |
| `Manager`、`Service`、`Coordinator`、`Broker`、`Provider` | 隐藏真实职责 | `Registry` / `Owner` / `Scheduler` / `Allocator` / `Loader` 等按职责命名 |
| `Tracker` | 通常就是 registry | `Registry` |
| `Helper`、`Util(s)`、`Common`、`Misc` | 垃圾抽屉 | 并入所属类型，或按动作命名自由函数 |
| `Item` | 与 `Entry` 重复 | `Entry` |
| `Wrapper` | 见 AGENTS.md Non-Negotiable 11 | 不允许 |

## 4. 与既有规则的关系

- **Durable Product Vocabulary**（AGENTS.md）规定"用哪类词"：领域词，不用过程词。本文规定"用几个词、放哪里"。
  "名字直接陈述当前契约" **不等于** 把契约写进名字。
- **错误传播**：`DUCT_TRY` / `DUCT_TRY_ASSIGN` 是唯一的传播写法。手写 `IsErr()` + `TakeError()` 只允许在
  需要 `WithContext(...)` 或转换错误码时出现。检测：
  ```powershell
  rg -c -U 'if \(\w+\.IsErr\(\)\) \{\s*\n\s*return .*TakeError\(\)\);\s*\n\s*\}' engine editor-app
  ```
  目前 2241 处，其中 59 处带 `WithContext` 合法；其余是同一类机械迁移任务（见 §6）。
- **`.clang-format`** 处理换行；本文不讨论格式。

## 5. 新代码流程（所有 Agent，每次引入新名字）

1. `rg 'struct|class|enum class' engine/<module>` 看同 namespace 已有后缀，先复用。
2. 落笔自检三问：去掉 namespace 已说的词了吗？名字里有条件吗？在预算内吗？
3. 交付前运行 `python tools/check_naming_budget.py --root .`。
   - 有新违规 → 改名。**不得**为新代码加 baseline 或 allowlist。
   - `--write-baseline` 只在条目**减少**时运行（清理存量）。PR 里 baseline 的 diff 只能是删行。

## 6. 存量清理：批量迁移协议

全仓 1809 条基线债务**不需要一次清完**。ratchet 保证不回潮；清理按模块分批，随时可停。
协议的核心：**便宜模型不做判断，只执行；判断集中在一张 rename 表里，验收全部机械化。**

### 6.1 角色

| 角色 | 谁 | 产出 |
|------|----|------|
| Decider | 贵模型或人，每模块一次 | rename 表 `docs/plans/naming/<module>.tsv` |
| Executor | 便宜模型 | 按表执行的 diff |
| 验收 | 工具 + 人看报告 | §6.4 六项证据 |

### 6.2 切片与顺序

- 一批 = 一个 namespace / 模块，一个 PR，一个 commit。
- 先用小模块（`engine/application` 或 `engine/core/log`）跑 pilot，校准协议再放大。
- 顺序按 `引用数 × 严重度`：`clause` > `type-words` 且 `namespace-echo` > `suffix` > 其余。
  `python tools/check_naming_budget.py --report engine/<module>` 得到单模块清单。
- 不动：`duct::Result`、`ErrorCode` 等核心基础类型；持久化 schema key、网络协议字段、shader 入口名。

### 6.3 Decider 产出 rename 表

格式（TSV，`#` 注释）：
```
# engine/rendering/presentation
BackendPresentationTargetHandle	TargetHandle
PresentationRetirementServiceResult	RetirementOutcome
file	engine/rendering/presentation/backend_presentation_target_handle.h	engine/rendering/presentation/target_handle.h
```
Decider 必须在表完成前核对：
1. 新名字满足 §2（可先建临时头文件跑 `check_naming_budget.py <path>`）。
2. 新名字在目标 namespace 无冲突：`rg -w NewName engine editor-app runtime-app tests`。
3. 旧名字出现在字符串字面量（日志、序列化 key、toml key、shader 名）的每一处，逐条裁定：
   可改（日志文本）→ 保留在表中；不可改（持久化 key）→ 从表中移除，或改为不影响字面量的方案。
4. 类型改名导致文件名变化时，补 `file` 行；同时列出受影响 CMake 源列表。

### 6.4 Executor 执行合同（原样交给便宜模型）

> 你的任务是**执行** `<tsv>` 中的重命名，不是改进代码。
>
> 允许：按表改名（whole-word）；`git mv` 表中 `file` 行；更新 include 路径与 CMake 源列表；
> 对改动过的文件运行 clang-format；最后运行 `python tools/check_naming_budget.py --root . --write-baseline`。
>
> 禁止：改任何不在表中的名字；改逻辑、注释措辞、声明顺序、格式；修"顺手看到"的问题；
> 手改 baseline；新建文件；改表本身；扩大范围。
>
> 遇到以下情况**立即停止并报告**，不要猜：编译错误无法用表中的改名解释；新名字与现有符号冲突；
> 旧名字出现在你不确定是否持久化的字符串里；测试失败；表中某行找不到任何匹配。
>
> 完成后运行 §6.5 全部命令并把输出原文贴回。

### 6.5 验收（全部机械，缺一不合并）

```powershell
# 1. diff 只能由表解释（whitespace 不敏感；字面量命中逐条对照 6.3 第 3 项裁定）
python tools/check_rename_only_diff.py --map docs/plans/naming/<module>.tsv
# 2. 旧名字归零（含 docs、shaders、tests）
Get-Content docs/plans/naming/<module>.tsv | Where-Object { $_ -notmatch '^(#|file\t)' } | ForEach-Object { ($_ -split "`t")[0] } | ForEach-Object { rg -w -c $_ engine editor-app runtime-app tests docs shaders }
# 3. 构建与测试
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
# 4. 基线只减不增，减少数 == 表中预期修复数
python tools/check_naming_budget.py --root .
git diff --stat tools/naming_budget_baseline.txt
# 5. 其余既有门
python tools/check_include_boundaries.py --root .
python tools/check_error_policy.py --root .
git diff --check
# 6. 若改了 docs/architecture/** → archmap check / generate / check --generated
```

合并后删除 `docs/plans/naming/<module>.tsv`；Git 历史保留映射。

### 6.6 同类机械任务

`DUCT_TRY` 迁移（§4）走同一协议，只是"表"换成模式规则，`check_rename_only_diff` 换成
"diff 中每个 hunk 都匹配 `IsErr → DUCT_TRY` 模板"的检查；引入前先补该检查脚本。

## 7. 进度度量

唯一指标是 `tools/naming_budget_baseline.txt` 的行数。`--report` 按模块看剩余债务。
不设时间表；每批合并即是进度，任何时候停止都不会回潮。
