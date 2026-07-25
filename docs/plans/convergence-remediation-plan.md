# Duct Engine 收敛整改计划（Convergence Remediation Plan）

> Status: active macro plan
> 立项日期：2026-07-25
> Batch 前缀：`CV`（Convergence）
> 语言：中文
> 关系：**先于** `batch-rf-12` ~ `batch-rf-19` 执行。RF 系列是能力扩张，CV 系列是让已建设施承重并补齐产品面最小闭环。

---

## 0. 立项背景与一句话目标

一次基于源码（非文档自述）的全仓审计发现：**基础设施质量是工业级的，但存在系统性的"设施已建、无人消费"和"产品面缺最小闭环"问题。**

**本计划的唯一目标：停止扩张，让已经存在的设施进入真实产品路径，并补齐阻断可用性的最小缺口。**

判定一个 CV batch 是否完成的统一标准只有一条：**该设施在产品默认路径上被真实执行，且有自动化证据。**"模块存在""测试存在""文档写了"一律不算。这与 `AGENTS.md` 非协商规则第 5 条（架构闭合）一致。

### 非目标（明确不在本计划范围）

- **不做**渲染能力扩张（阴影、多光源、GI、post chain）→ 归 `batch-rf-13/14`。
- **不做** GPU-driven / instancing / indirect draw → 归 `batch-rf-15`。
- **不做** meshlet / mesh shader → 归 `batch-rf-16`。
- **不做**专用异步传输队列（dedicated async transfer queue）→ 归 RF 后续批次；CV-3 只做同步提交的批处理合并，见该节。
- **不做** DGUI / imgui_backend 的重构或替换（沉没成本，见 CV-0 冻结策略）。
- **不做** startup_presentation 的重写或删除（同上）。
- **不做**后端替换、UI 库替换、ECS 替换。

---

## 1. 审计结论：已验证的仓库事实

以下每条均经源码直接验证，**不采信文档自述**。这是所有 CV batch 的事实基线。

### 1.1 已确认的真实问题

| 编号 | 问题 | 一手证据 |
|------|------|----------|
| **P1** | **Forward 产品路径零 transient 资源**，frame graph 的 lifetime/aliasing/physicalization 在生产路径上没有消费者 | `engine/rendering/pipelines/forward/forward_frame_target_manager.cpp:374`（SceneColor）、`:389`（SceneDepth）、`:428`（ViewportColor）全部 `ImportTexture` + `FrameResourceLifetime::ImportedPersistent`；`engine/rendering/pipelines/forward/**` 内 `FrameGraphBuilder::CreateTexture` / `CreateBuffer` 调用数为 **0**；`forward_render_pipeline.cpp:403-405` 在 `plan.aliasGroups.empty() && plan.allocations.empty()` 时直接短路返回空 physicalization |
| **P2** | **GPU 上传全同步**，每次上传独立 command buffer + submit + 等 fence，阻塞渲染线程 | `engine/rendering/gpu_runtime/gpu_runtime_upload.cpp:258-268` 调 `device->CopyBuffer(...)` 后立刻 `MarkUploadResident(ticket, {.synchronousCopyComplete = true})`；`engine/rendering/vulkan/vk_copy_service.cpp:729-760` `SubmitAndWait` |
| **P3** | **编辑器无法创建/删除实体**，产品面缺最小闭环 | `editor-app/**` 与 `engine/ui/editor_panels/**` 中无 `CreateEntity` 调用；`hierarchy_panel.h:8-10` 显式声明只读；而 `engine/scene/scene_world.h:33/37/40` 已提供 `CreateEntity()` / `CreateEntityWithId(SceneEntityId)` / `DestroyEntity()` |
| **P4** | **God file 集中在少数文件**，维护风险 | `engine/rendering/d3d12/d3d12_device.cpp` **5031 行**；`engine/rendering/vulkan/vk_device.cpp` **2722 行**；`engine/rendering/pipelines/forward/traditional_geometry_backend.cpp` **2163 行**；`engine/ui/imgui_backend/imgui_viewport_backend.cpp` **1761 行**；`engine/ui/dgui/dgui_controls.cpp` **1596 行** |
| **P5** | **文档体量失控**：253 个 md / **108,507 行**，对 250,100 行 C++。`docs/plans/` 有 19 份活跃计划，其中多份已完成但未归档 | `docs/plans/` 目录枚举；`docs/README.md` 生命周期规则要求完成后移入 `archive/` |
| **P6** | **启动闪屏投入与产出错配**：`startup_presentation` 4,052 行（Win32 独占 + 独立线程 + D2D/DirectWrite + 多 DPI tier；Linux 仅 33 行 typed-unavailable stub）用于"启动时显示 logo 与进度" | `engine/platform/startup_presentation/**`；`linux/startup_window_linux.cpp:30-36` |
| **P7** | **DGUI 对 ImGui 的依赖未被点名收口，且样式系统有两个真相源**——不是抽象层次错误（见 1.3 更正），而是依赖边界模糊 + 重复 | `PushStyleColor`×13 / `PushStyleVar`×12 / `GetStyle`×3 与 DGUI 自有 theme 并存；`DockBuilderSplitNode`×3 + `internal/dgui_native_window.h:3-9` include `imgui_internal.h`；`InputTextWithHint`×3 |
| **P8** | **同一仓库并存两种 UI 构建模式**：`editor_surfaces` 用 canvas + hit-target，`editor_panels` 用 widget 级 desc API | `editor_surfaces` 高频用 `DguiVec`(665)/`DguiCanvas`(13)/`DguiHitTargetDesc`(19)；`editor_panels` 用 `DguiFloatEditDesc`/`DguiBoolEditDesc`/`DguiTreeNodeDesc` |
| **P9** | **数学测试的断言不可诊断**：断言内容是真实数学性质（非同义反复），但**全部用 `EXPECT_TRUE(<布尔表达式>)`**，失败时只打印 `Actual: false`，不打印实际值；且每文件仅 1 个 TEST，失败粒度丢失 | `tests/unit/math/` 39 文件 / 3,248 行，**每文件恰好 1 个 `TEST`**；`EXPECT_TRUE`×1011 + `ASSERT_TRUE`×14，`EXPECT_EQ` / `EXPECT_FLOAT_EQ` / `EXPECT_NEAR` / `EXPECT_DOUBLE_EQ` 出现次数 **0**；24/39 文件各自手写 `AlmostEqual`（硬编码绝对误差 `1.0e-5F`，如 `test_vec3.cpp:5-7`），在大数值下语义错误，而仓库存在 `test_large_world.cpp` 与 `fast_math.h`/`simd_math.h` 近似路径。已确认**无** `-ffast-math` / `/fp:fast`，故当前非活跃故障，属潜在风险 |

### 1.2 审计中被**证伪**的怀疑（重要：不要按错误前提整改）

| 怀疑 | 实际情况 | 证据 |
|------|----------|------|
| "CI 抓不到渲染回归" | **错误。GPU gate 是强制阻断的。** `gpu-gate-required` 以 `if: always()` 运行，当 `requires_gpu == true` 且 `gpu-rendering` 非 success 时 `exit 1`。路径分类器覆盖 `engine/rendering/**`、`engine/application/**`、`engine/platform/**`、`shaders/**` | `.github/workflows/ci.yml:301-319`；`tools/ci/classify_changed_paths.py:14-34` |
| "测试是凑数的" | **部分错误。** 90,236 行 / 361 文件属实，GTest + `gtest_discover_tests` 真实注册；存在真实像素回读 gate（`tests/integration/rendering/test_vulkan_rendering_golden.cpp:315-316`、`test_forward_transparency.cpp:902-914`）。真实短板是**低价值覆盖测试占比偏高**（math 3248 行多为单个 `CoversBehavior` 巨测） | `cmake/DuctTests.cmake:26-87` |
| "Python 工具是装饰" | **错误。真实执法。** `check_include_boundaries.py`、`audit_build_graph.py`、`check_error_policy.py`、archmap 均在 CI Linux job 中运行并阻断 | `.github/workflows/ci.yml:91-98` |

**残留的真实 CI 缺口**（不在本计划范围，归 `batch-rf-19`）：Linux CI 无任何 GPU 覆盖；GPU gate 依赖单台自托管 Windows runner（单点故障，但 fail-closed 设计正确）。

### 1.3 对 DGUI 的判断更正（重要，勿按旧结论行动）

审计初稿曾判定"DGUI 是昂贵的 widget 级半封装，12k 行换不来可替换后端"。**该结论基于不完整证据，已更正。** 更精确的事实是：

| 事实 | 证据 |
|------|------|
| **widget 层已经是 Duct 自有的**，不是 ImGui widget 的转发 | `engine/ui/editor_surfaces/**` 共 6,500 行真实产品 UI（完整 Project Manager），对 imgui 的引用文件数为 **0**；`engine/ui/editor_widgets/**` 同样为 **0** |
| **DGUI 里真正的 ImGui 控件调用只有 6 处** | `InvisibleButton`×3、`InputTextWithHint`×3。其余 ImGui 调用是 draw list、style stack、item 交互状态、window/popup 作用域、docking |
| **抽象层次是对的**：建在 primitive 层（rect/text/icon/clip/hit-test），而非 widget 层 | `editor_surfaces` 高频消费 `DguiVec`(665)、`DguiCanvas`(13)、`DguiRect`(19)、`DguiHitTargetDesc`(19)、`DguiStyleScope`(17) |

**正确的定性**：ImGui 在本仓库扮演的是 **host**（窗口管理、输入路由、docking、draw 提交），不是 widget 库。这是可替换边界的**正确形状**——widget 建在 primitive 上，替换 host 时 widget 不需要重写。

因此 **CV-5 的目标不是替换或重写 DGUI，而是把 4 个 ImGui 依赖点名、收口、并停止增长**（见 §8）。任何"重写 DGUI""替换 ImGui"的动作都不在本计划范围内，且在 CV-5 完成前不具备决策依据。

---

## 2. Batch 总览与执行顺序

严格顺序执行，每个 batch 独立可合并、独立可回滚。

| Batch | 名称 | 解决 | 规模 | 依赖 |
|-------|------|------|------|------|
| **CV-0** | 扩张冻结与坏模式止损 | P6, P7, P9 | 极小（纯文档，零代码） | 无 |
| **CV-1** | Forward SceneColor/SceneDepth 迁移为 transient | P1 | 中 | CV-0 |
| **CV-2** | 编辑器实体命令层闭环（**UI 重写的前置**） | P3 | 小（已重切，见 §5） | CV-0 |
| **CV-3** | GPU 上传批处理合并 | P2 | 中大 | CV-1 |
| **CV-4** | 文档与 god file 债务收敛 | P4, P5 | 小（分散） | 其余全部 |
| **CV-5** | DGUI → ImGui 依赖收口 | P7, P8 | 中小 | CV-0；**须早于编辑器 UI 重写** |

> **背景变更（2026-07-25）**：用户已决定**重写编辑器 UI**。这改变了两个批次的定位——CV-2 从"顺带补功能"变成**重写的前置条件**（模型层必须先完整，否则新 UI 会建在不完整模型上），CV-5 从"可选清理"变成**重写前必须定调的方向**（决定新 UI 建在哪一层）。UI 重写方案本身不在本计划范围，待用户另行提出。

**执行方式已决策：严格顺序执行 CV-0 → CV-1 → CV-2 → CV-3 → CV-4。** CV-1 与 CV-2 文件集虽不重叠、技术上可并行，但仍要求串行，理由是回归定位成本优先于吞吐——收敛期出现问题时必须能立刻归因到单一批次。

---

## 3. CV-0 — 扩张冻结与边界固化

### 3.1 目标

用**成文规则**做两件防扩散的事，都不改任何代码：

1. **冻结**三个已被证明投入产出比失衡的面（P6、P7），防止收敛期继续加码。
2. **止住**一个已被证明会自我复制的坏模式（P9 的不可诊断断言），防止它从数学测试扩散到 rendering / editor 的新测试。

**不删除、不重构、不改写任何现有代码。**

### 3.2 非目标

- 不删除 `engine/platform/startup_presentation/**`。
- 不重构 `engine/ui/dgui/**` 或 `engine/ui/imgui_backend/**`。
- 不阻止对冻结区的 **bug 修复**和**安全修复**。
- **不批量重写现有的 1,025 个数学断言。** 见 §3.9 的显式论证。
- **不收敛 24 份重复的 `AlmostEqual`。** 那是真实代码工作，会破坏本批次"零代码变更"的性质；见 §3.9。

### 3.3 架构决策与"这不是捷径"的论证

冻结是**治理动作**而非架构动作，因此不引入任何新的运行时概念、身份、持久格式或模块边界，不存在捷径风险。选择"冻结"而非"删除"的理由：

1. `startup_presentation` 已被产品路径消费（`EditorStartupSession`），删除会破坏已闭合的 S1-E 启动契约。
2. DGUI 是 `editor_widgets` / `editor_surfaces` / `editor_framework` 的唯一 native drawing seam，删除等于重写整个编辑器 UI 层。
3. 沉没成本不构成继续投入的理由，但也不构成销毁已工作代码的理由。**正确动作是停止加码，等待其自然承重或在未来批次中带足论证地替换。**

### 3.4 实施步骤

1. **在 `docs/engineering/project-coding-overrides.md` 追加四条覆盖项**，遵循该文件既有的 `OVR-NNN` 结构（Base Rule / Override / Scope / Reason / Risk / Verification）：

   - **OVR-003: 启动呈现层功能冻结**
     - Scope: `engine/platform/startup_presentation/**`
     - Override: 收敛期内仅允许 bug fix、Linux typed-unavailable 契约维持、以及既有 gate 要求的修复。**禁止**新增视觉特性、新增 DPI tier、新增动画类型、新增平台后端。任何扩张需先提交带产品理由的独立 plan。
   - **OVR-004: DGUI widget 级表面积冻结（canvas primitive 不冻结）**
     - Scope: `engine/ui/dgui/**`、`engine/ui/imgui_backend/**`
     - Override: **冻结** widget 级 public API 的增长——不得新增 `Dgui*EditDesc` / `Dgui*NodeDesc` 这类"一个控件一个入口"的 API。**明确不冻结** canvas primitive 层（rect / line / text / icon / image / clip / hit-test / style scope）：编辑器 UI 重写将建立在 primitive 之上，重写确有需要时允许新增 primitive，但每次新增须在 PR 中说明为何无法由现有 primitive 组合实现。允许 bug fix。
     - Reason: 依据 §1.3，DGUI 的 primitive 层是**正确的**可替换边界形状，应当继续投资；widget 级 API 才是需要停止增长的面（见 P8 的双模式问题）。冻结整个 DGUI 会直接卡住计划中的编辑器 UI 重写。
   - **OVR-005: 收敛期新模块准入**
     - Scope: 全仓 `engine/**` 的 `add_library`
     - Override: 收敛期内新增 engine 静态库 target 必须在 PR 描述中给出**当期产品消费者**（哪个默认路径、哪一帧/哪个用户操作会执行它）。无当期消费者的新库不予合入。
   - **OVR-006: 测试断言必须可诊断**
     - Base Rule: Base 第 8 章 构建与测试门槛；第 11 章 DoD 第 3 项（可验证证据）
     - Scope: 全仓 `tests/**` 的**新增与修改**断言
     - Override: 三条，无例外条款：
       1. **禁止** `EXPECT_TRUE(a == b)` / `EXPECT_TRUE(a < b)` 这类把比较塞进布尔表达式的写法。必须使用能打印实际值的比较宏：整数与精确值用 `EXPECT_EQ`，浮点用 `EXPECT_FLOAT_EQ` / `EXPECT_DOUBLE_EQ`（ULP 语义）或 `EXPECT_NEAR`（显式容差）。`EXPECT_TRUE` 只用于**本身就返回 bool 的谓词**（如 `EXPECT_TRUE(result.IsOk())`、`EXPECT_TRUE(Refract(...))`）。
       2. **禁止新写**私有的浮点近似比较 helper（`AlmostEqual` / `NearlyEqual` / `ApproxEq` 等）。用 `EXPECT_NEAR` 表达容差，或使用 `tests/shared/` 中的共享 helper。硬编码绝对误差在大数值下语义错误——见 P9。
       3. **一个 `TEST` 只覆盖一个可命名行为。** 禁止新写 `TEST(X, CoversBehavior)` 式的整 API 面巨测；失败必须能从测试名定位到行为，并且能被 `--gtest_filter` 单独运行。
     - **机会性转换（非强制返工）**：当因真实原因（修 bug、改函数行为、加用例）动到某个已存在的违规测试文件时，**顺手把该文件转换到本规则**。**不得**为转换本身发起独立的批量重写 PR。
     - Reason: P9 已证明该模式在 `tests/unit/math/` 中完整复制了 39 次、产生 1,025 个失败时只打印 `Actual: false` 的断言。这类断言有覆盖价值、无诊断价值：能抓住粗暴回归，抓住后不帮助定位。该模式明显是批量产生的，若不成文止住，会继续复制到 rendering / editor 的新测试。**本条的目的是防扩散，不是还债。**
     - Risk: 比较宏对自定义类型（`float3`、`Quat`）需要可打印或逐字段断言，个别场景比 `EXPECT_TRUE` 略啰嗦。这是有意接受的代价——啰嗦一次，换失败时的定位能力。
     - Verification: Review 时检查新增/修改断言；出现 `EXPECT_TRUE(` 且括号内含 `==` / `!=` / `<` / `>` 时必须质询。**当前不加脚本强制**（与 §3.4 步骤 3 同一态度）；若日后发现漂移，可在 `tools/` 加一个轻量断言形态检查。

2. **在 `AGENTS.md` 的"Non-Negotiable Rules"后追加一节** `## Convergence Period (CV batches)`，用 5 行以内说明：当前处于收敛期、指向本计划、以及"新设施必须有当期消费者"这一条硬规则。**不复制细则**（遵守 `AGENTS.md` 自身"不重复规则"的约定）。

3. **不写脚本强制。** 与 `docs/README.md` 第 60-64 行"未来挂点"的既定态度一致：先以文字约束 + review 执行，出现漂移再加 `tools/docscheck`。

### 3.5 文件目标与公共契约变更

- `docs/engineering/project-coding-overrides.md`（追加 OVR-003/004/005/006）
- `AGENTS.md`（追加一节，≤5 行）
- `docs/plans/convergence-remediation-plan.md`（本文件，作为被指向目标）

**公共 C++ 契约变更：无。代码变更：零。**

### 3.6 错误处理 / 边界情况 / 停止条件

- 无运行时代码变更，无错误处理影响。
- **停止条件**：若发现某条冻结会阻断一个**已在途且已获批**的 batch（例如 `batch-s1-*` 的未完成项），**停止并向用户报告冲突**，不要自行放宽冻结范围。

### 3.7 验证

纯文档变更，无需构建。仅需：

```powershell
git diff --check
```

**验收标准**：四条 OVR 条目结构与该文件既有条目一致（六字段齐全）；`AGENTS.md` 新增节不重复细则、仅指向本计划；**仓库内零代码文件被修改**（`git diff --stat` 只应出现 `.md` 文件）。

### 3.8 提交切分

两个 commit（冻结与测试规则是两个独立意图，按 Base 第 10 章"一个提交聚焦一个变更意图"）：

1. `docs(governance): freeze startup presentation and dgui surface area for convergence`
2. `docs(governance): require diagnosable test assertions`

### 3.9 为什么不顺手把 1,025 个数学断言改掉

这是本批次最容易被执行者"顺手做掉"的事，因此显式论证禁止的理由：

1. **它是纯 churn。** 1,025 处断言改写，零行为变化、零 bug 修复。CV 计划的主旨就是停止做可选工作；在收敛计划里塞一次 39 文件的批量重写，是计划自身违反自己的规矩。
2. **它不是当前故障。** 已确认无 `-ffast-math` / `/fp:fast`，精确浮点比较目前不会因优化漂移。P9 是**潜在**风险 + 诊断能力缺失，不是正在爆的问题。
3. **覆盖是真的，不需要重建。** 断言内容是手算的真实数学性质（`Cross` 正交性、`Reflect`、全内反射负向路径、`AngleBetween == kHalfPi`），不是同义反复。重写会有引入新错误的风险，而收益只是失败信息更好看。
4. **OVR-006 的机会性转换条款已经提供了偿还路径。** 债务会随真实改动自然消化，不需要一次性偿还。

**因此：24 份重复 `AlmostEqual` 的收敛、以及既有断言的批量转换，均不在任何 CV 批次内，属于"已记录、未排期"。** 若日后确实要做，应作为独立的 test-hygiene 批次并单独论证收益，不得夹带进功能批次。

---

## 4. CV-1 — Forward 迁移 SceneColor/SceneDepth 为 transient 资源

### 4.1 目标

让 `SceneColor` 与 `SceneDepth` 由 **FrameGraph 声明并物理化**，而不是由 `ForwardFrameTargetManager` 持有的跨帧持久纹理。完成后 frame graph 的 lifetime 分析、alias 规划、physicalization、aliasing barrier 在**产品默认路径上真实执行**。

这是整个收敛计划中**架构价值最高**的一项：它把约 4,876 行已建设施（`frame_graph` 3,556 + `render_transient_runtime` 1,320）从"薛定谔的能力"变成承重结构。

### 4.2 非目标

- **`ViewportColor` 不迁移，必须保持 imported/persistent。** 见 4.4 硬约束。
- 不迁移 presentation target（`ImportPresentationTarget` 语义正确，保持不变）。
- 不引入新的 pass、不改变渲染输出的任何像素结果。
- 不改 `TransientResourcePool` 的实现（它已存在且已接线，本批次只是给它第一个真实消费者）。

### 4.3 当前仓库事实

- `ForwardFrameTargetManager` 自己创建并持有 `sceneColor_` / `sceneDepth_` / `viewportColor_` 纹理句柄，并跨帧维护 `sceneColorState_` / `pendingSceneColorState_` 等资源状态（`forward_frame_target_manager.cpp:364-406`、`:492-494`）。
- `FrameGraphBuilder::CreateTexture(const FrameGraphTextureDesc&) -> Result<ResourceHandle>` 已存在（`engine/rendering/frame_graph/frame_graph.h:98`），`FrameGraphTextureDesc::lifetime` **默认即为** `FrameResourceLifetime::Transient`（`frame_graph_compile_plan.h:137`）。
- `ForwardRenderPipelineInstance` 已拥有 `TransientResourcePool` 并已接线 `BuildPhysicalizationPlan` → `Physicalize` → `Execute` → `Submit/Abort`；当前因无 transient 资源而短路（`forward_render_pipeline.cpp:403-405`）。
- Tonemap 输入 bind group 由 `RecreateTonemapResources()` / `BindTonemapInput()` 绑定到**持久的** `sceneColor_` 句柄。

### 4.4 硬约束（违反即架构错误）

1. **`ViewportColor` 必须保持 imported persistent。** 它作为不透明纹理句柄交给编辑器 `ViewportPanel` 消费（`engine/ui/editor_framework` 的 opaque texture seam），生命周期跨帧、跨 UI 帧。把它变成 transient 会让 UI 采样到被 alias 复用的内存。**这不是可讨论项。**
2. **Tonemap bind group 必须改为逐帧更新。** transient 资源经 aliasing 后物理句柄可能逐帧不同，绑定到固定句柄的持久 bind group 会读到错误内存。必须通过 `GpuRuntime` 的 bind group update（带 write token 串行化）在每帧 physicalize 之后、execute 之前更新。
3. **跨帧资源状态字段必须删除，不能保留成僵尸。** transient 资源的状态由 FrameGraph 在帧内全权拥有；若保留 `sceneColorState_` / `pendingSceneColorState_` 并继续写入，就形成两个状态真相源。这正是 `AGENTS.md` 规则 5 要禁止的"无效状态存活"。
4. **不得用 silent fallback。** 若 physicalization 失败，必须返回 `Result` 错误并 abort 该帧，禁止回退到持久纹理路径。

### 4.5 架构决策与"这不是捷径"的论证

选择"只迁移 SceneColor/SceneDepth"而非"全部迁移"的理由：这两者是**帧内完整生产-消费**的资源（scene pass 写 → transparent pass 读写 → overlay 读写 → tonemap 读 → 帧结束即死），语义上就是 transient，把它们声明为 persistent 才是错误。`ViewportColor` 语义上确实是跨帧持久资源，保持 imported 是**正确建模**而非妥协。

因此本批次不是"为了让 frame graph 跑起来而硬塞一个 transient 资源"，而是**修正一处错误的资源生命周期建模**。这一点必须在 PR 描述中写明，避免后续被误读为 demo 式接线。

### 4.6 实施步骤

1. **只读盘点**：列出 `sceneColor_` / `sceneDepth_` / `sceneColorResource_` / `sceneDepthResource_` / `sceneColorState_` / `pendingSceneColorState_` / `sceneColorWidth_` 等成员的全部读写点（`rg` 全仓，含 tests）。产出一份改动清单再动手。**不要边查边改。**
2. **改 `ImportSceneTargets` 为 `DeclareSceneTargets`**：用 `builder.CreateTexture(FrameGraphTextureDesc{...})` 声明 SceneColor / SceneDepth，保留 width/height/format/debugName，**移除** `initialState`、`importedOwnership`、`lifetime`（用默认 Transient）、`outputPolicy` 中与 imported 语义绑定的字段。函数返回 `Result<void>`，声明失败直接透传错误。
3. **删除 SceneColor/SceneDepth 的持久纹理创建与销毁路径**，以及跨帧状态成员（约束 3）。保留 `viewportColor_` 的全部现有逻辑不动。
4. **改造 tonemap 输入绑定**：把 `BindTonemapInput()` 从"创建时一次性绑定"改为"每帧在 physicalize 之后用物理化得到的 SceneColor 句柄更新 bind group"。绑定失败返回错误并 abort 帧。
5. **验证 physicalization 真实发生**：确认 `forward_render_pipeline.cpp:403-405` 的短路分支在产品路径上**不再命中**（`plan.allocations` 非空）。
6. **更新 resize 路径**：SceneColor/SceneDepth 不再需要 resize 时重建纹理（FrameGraph 每帧按当前 extent 声明）；`ViewportColor` 的 resize 逻辑保持不变。

### 4.7 文件目标

| 文件 | 变更性质 |
|------|----------|
| `engine/rendering/pipelines/forward/forward_frame_target_manager.h/.cpp` | 主改动：声明方式、成员删除、tonemap 绑定改造 |
| `engine/rendering/pipelines/forward/forward_render_pipeline.cpp` | 确认 physicalize 路径真实执行；必要时调整调用顺序使 bind group 更新落在 physicalize 之后 |
| `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp` | 仅修正因资源句柄来源变化而必须改的引用点。**禁止借机重构此文件**（它是 RF 后续批次的删除 gate） |
| `tests/unit/rendering/**`、`tests/integration/rendering/**` | 见 4.9 |

**公共契约变更**：`ForwardFrameTargetManager` 是 pipeline 内部类型，不在 `duct_render_core` 公共头中暴露 → **对外公共 API 无变更**。若盘点发现其出现在任何 public header，**停止并报告**。

### 4.8 边界情况、回滚与停止条件

- **Extent 为 0**（窗口最小化）：FrameGraph 声明必须拒绝零尺寸并返回错误，由上层跳过该帧，不得声明 0×0 纹理。
- **Physicalize 失败**（显存不足）：走已有的 `AbortPhysicalizedFrame` 路径，不得 fallback。
- **Device lost**：沿用现有 device-lost 处理；transient pool 需在 device lost 后失效，确认 `TransientResourcePool` 已有该行为，若无则**停止并报告**（属于 pool 的缺口，不应在本批次顺手补）。
- **回滚**：本批次为单一功能改动，`git revert` 即可完全回滚，无持久格式/schema 变更。
- **停止条件**：若发现 SceneColor 被 pipeline 外部（editor、test helper、labs）跨帧持有 → **停止并报告**，说明该消费者，重新评估迁移范围。

### 4.9 测试与验证

**新增/修改测试：**

1. `tests/unit/rendering/` 新增：断言 Forward 编译出的 frame graph plan 中 SceneColor/SceneDepth 的 `lifetime == Transient`，且 `plan.allocations` **非空**。这是本批次的核心回归锁——它直接防止未来有人把资源改回 imported 而无人察觉。
2. `tests/unit/rendering/` 新增：断言连续两帧 physicalize 后 tonemap bind group 被更新（可用 mock RHI 记录 update 调用）。`tests/shared/mock_rhi_device.h` 已提供 mock 基础设施。
3. **既有 GPU gate 必须全绿且像素结果不变**：`duct_test_forward_transparency`（读 ViewportColor，不受迁移影响）、`duct_test_gpu_real_model_e2e`、`duct_test_d3d12_forward_pipeline`、`duct_test_d3d12_frame_graph_barriers`、`duct_test_d3d12_real_model_e2e`。**任何像素差异都是本批次的 bug，不是可接受的变化。**

**验证命令**（Windows 本地，preset 优先级遵循 `AGENTS.md`）：

```powershell
# 1) 构建（默认首选 MSVC + Ninja）
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

# 2) 非 GPU 全量
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

# 3) GPU gate（本批次必须本地跑通，不能只靠 CI）
.\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-gpu-assets
.\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
```

**验收标准（全部满足才算完成）：**

- [ ] Forward 产品路径 `plan.allocations` 非空，短路分支不再命中（由单测锁定）
- [ ] 严格 GPU gate 全绿，**零 skip**
- [ ] 像素输出与迁移前逐字节一致（回读测试证明）
- [ ] `sceneColorState_` 等跨帧状态成员已删除，全仓无残留引用
- [ ] Vulkan 与 D3D12 **两个后端**都通过

### 4.10 文档更新

- `docs/architecture/CODEBASE_REALITY.md`：修正 frame-graph 与 pipelines 两行——从"Forward 产品路径当前零 transient 资源"改为已迁移的事实描述。**这是本批次的必须项**，因为该文件是 agent 的事实基线。
- 若 `docs/architecture/01-core/03*.md` 中 frame graph 契约描述受影响，按 archmap 流程处理（`archmap check` → `generate` → `check --generated` → `pytest tools/archmap/tests`）。

### 4.11 提交切分

1. `refactor(rendering): inventory and isolate forward scene target ownership`（步骤 1-2，不改行为）
2. `feat(rendering): declare forward scene color and depth as frame graph transients`（步骤 2-3）
3. `fix(rendering): update tonemap bind group per physicalized frame`（步骤 4）
4. `test(rendering): lock forward transient physicalization and bind group refresh`（测试）
5. `docs(architecture): record forward transient migration in codebase reality`

---

## 5. CV-2 — 编辑器实体命令层闭环（UI 重写的前置条件）

> **本批次已于 2026-07-25 重新切分。** 原方案包含 Hierarchy 面板接线；因用户决定重写编辑器 UI，UI 接线部分已删除。**本批次现在是纯模型层工作，产出物 100% 不受 UI 重写影响。**

### 5.1 目标

在 `editor_documents` 层补齐**实体生命周期命令**：创建、删除、改父级。全部经 `EditorCommandStack`（可撤销/重做）、以 `SceneEntityId` 持久身份寻址、正确置 document dirty。**验证完全通过 headless 单测，不依赖任何 UI。**

**为什么在 UI 重写之前做，而不是之后或一起做：**

1. 新 UI 必须建在一个**完整的模型层**上。如果模型层还不能创建/删除实体，新 UI 会被设计在一个不完整的模型上，等画到一半才发现"这里需要一个可撤销的删除命令但它不存在"，返工代价远高于现在。
2. §5.5 步骤 1 的前置校验（现有反射/序列化能否完整快照一棵实体子树）是**纯地基问题**，与 UI 无关。若答案为否，它会**同样阻塞新编辑器**。现在用很小的代价问出这个答案，优于重写中途撞上它。
3. 命令层只依赖 `scene::SceneWorld` + `core::SceneEntityId` + `IEditorCommandContext`，这三者都不在 UI 重写范围内 → **零返工风险**。

### 5.2 非目标

- **不做任何 UI 接线。** 不改 `hierarchy_panel`、不加右键菜单、不做拖拽改父级。这些属于 UI 重写范围。
- **不注册 action / binding / menu 项。** 命令注册进 `EditorCommandRegistry` 的时机由新 UI 决定；本批次只提供命令类型本身。
- 不做资产浏览器、Play Mode、多场景 tab、viewport 拾取（归既有 E9）、实体复制/粘贴、prefab。

### 5.3 当前仓库事实

- `scene::SceneWorld` 已提供全部所需原语：`CreateEntity()`（`scene_world.h:33`）、`CreateEntityWithId(core::SceneEntityId)`（`:37`）、`DestroyEntity(EntityHandle)`（`:40`）、`FindBySceneId(SceneEntityId)`（`:45`）、`SetParent(child, parent)`（`:52`），**全部返回 `Result`**。
- 命令基类 `editor_framework::IEditorCommand`（`engine/ui/editor_framework/editor_command.h`），上下文基类 `IEditorCommandContext`（`editor_command_context.h:13-18`），Scene 实现为 `editor_documents::SceneCommandContext`。
- 现成范本：`editor_documents::SetTransformCommand`（`set_transform_command.h:12-29`）——**以 `core::SceneEntityId` 寻址，注释明确"Runtime EntityHandle values are intentionally not stored in the command"**。新命令必须遵循同一模式。
- `EditorSelection` 已支持多选与 primary（`edit_context.h`）。
- Hierarchy 面板当前显式只读（`hierarchy_panel.h:8-10`、`hierarchy_panel.cpp:54-55`）。
- Inspector 已能处理 stale selection（删除实体后不报错）。

### 5.4 架构决策与"这不是捷径"的论证

**核心决策：Create 命令必须在首次 Apply 时分配一个稳定 `SceneEntityId` 并将其存入命令对象；后续 Revert 销毁该实体，Redo 必须用 `CreateEntityWithId` 以完全相同的 id 重建。**

这是本批次唯一的真架构点。若不这样做，会掉进 `AGENTS.md` 规则 4 与 `OVR-000` 明令禁止的陷阱：

- ❌ 用运行时 `EntityHandle` 存进命令 → undo/redo 后 handle 失效或别名到其它实体。
- ❌ redo 时重新分配新 id → 其它命令（SetTransform、SetProperty）持有的旧 id 全部悬空，undo 栈整体损坏。
- ✅ 稳定 `SceneEntityId` 在命令对象生命周期内不变 → 整个 undo 栈自洽。

`CreateEntityWithId` **已经存在**，说明这条正规路径是仓库既定设计，本批次只是消费它，不需要新建身份基础设施。

**Delete 命令的对称要求**：删除语义已决策为**递归删除整棵子树**，因此 Revert 必须恢复**整棵子树的完整状态**——每个实体的 `SceneEntityId`、全部组件数据、父子关系、在兄弟中的顺序。Delete 命令必须在 Apply 时对整棵子树做一次完整快照。**若发现现有反射/序列化能力不足以完整快照一棵子树 → 停止并报告**，不得只恢复部分组件或部分层级（那是 silent data loss，违反规则 3）。

### 5.5 实施步骤

1. **能力前置校验（先做，做完再决定继续与否）**：确认能否用现有反射/序列化对**一棵实体子树**做完整快照与还原（含每个实体的 id、组件数据、层级与兄弟顺序）。若不能 → **停止，报告缺口，本批次改为只做 Create + Reparent**，Delete 拆为独立前置批次。
2. 在 `engine/ui/editor_documents/` 新增：
   - `create_entity_command.h/.cpp` — `CreateEntityCommand`，字段：`core::SceneEntityId entityId_`（首次 Apply 分配后固定）、可选 `std::optional<core::SceneEntityId> parentId_`、初始名称。
   - `delete_entity_command.h/.cpp` — `DeleteEntityCommand`，字段：`core::SceneEntityId entityId_` + 完整实体快照 + 父 id + 兄弟序位。
   - `reparent_entity_command.h/.cpp` — `ReparentEntityCommand`，字段：child id、before parent id、after parent id。
3. 在 `SceneCommandContext` 中补齐这些命令所需的 world 访问（若现有接口已足够则不改）。
4. **Dirty 与持久化验证**：确认这些命令执行后 `SceneDocument::IsDirty()` 为真，且 Save → Load round-trip 后实体集合与层级一致（SceneSerializer v5 已支持实体增删）。**通过单测验证，不经 UI。**
5. **不做**命令注册与 UI 接线（见 §5.2）。命令类型本身是本批次的交付物；把它们接进 action/binding/menu/panel 是 UI 重写批次的工作。

> **给 UI 重写批次的交接说明**（执行 CV-2 时写入 PR 描述，勿写入代码注释）：本批次交付三个可直接消费的命令类型，新 UI 只需在自己的交互层构造并交给 `EditorCommandStack::Execute`。命令不假设任何 UI 形态，不持有 selection、不触发重绘。

### 5.6 数据模型 / 身份 / 所有权 / 版本

- **身份**：`core::SceneEntityId`，持久、跨 save/load 稳定。命令中**禁止**存储 `ecs::EntityHandle`。
- **所有权**：实体由 `scene::SceneWorld` 拥有；命令只持有 id 与快照数据，不持有实体。
- **持久格式**：**无变更**。SceneSerializer v5 已能序列化任意实体集合，增删实体不改变格式版本。**若实现中发现需要改 schema → 停止并报告**（那意味着范围判断错误）。
- **父子关系**：复用 `SceneWorld::SetParent` 的既有循环/自引用校验，不在命令层重复实现。

### 5.7 错误处理

- 所有命令的 `Apply` / `Revert` 返回 `Result<void>`，失败向上传播至 `EditorCommandStack`。
- 删除一个带子实体的实体：**语义已决策 —— 递归删除整棵子树，Apply 时快照整棵子树，Revert 时整棵恢复**（与主流编辑器一致）。命令 `Label()` 必须体现这是递归删除（供 undo 历史显示）。**禁止**把子实体悄悄提升到父级或根（silent 行为变更）。此决策直接影响 5.4 节的快照要求：快照必须覆盖整棵子树，而非单个实体。
- 目标实体已不存在（stale id）：返回 `ErrorCode::NotFound` 类错误，不静默成功。
- 命令合并：实体增删**不参与合并**，不设置 `EditorCommandMergeKey`（每次操作独立一步 undo）。

### 5.8 边界情况与停止条件

- Reparent 造成循环或自引用 → 由 `SceneWorld::SetParent` 拒绝，命令透传错误，**不改变任何状态**（部分应用后失败是不可接受的）。
- 目标 / 父实体不存在 → `NotFound` 类错误，不静默成功。
- **selection 与命令启用态不在本批次范围**：命令不持有 selection，删除后如何清理选中、undo 后是否恢复选中、无 document 时命令是否 disabled，全部由 UI 重写批次决定并实现。本批次只保证命令本身在实体不存在时返回明确错误，不 crash。
- **停止条件**：步骤 1 的子树快照能力校验不通过；或发现 `SceneCommandContext` 无法提供所需 world 写访问而需要突破层边界（后者说明层设计有问题，必须报告而非绕过）。

### 5.9 测试与验证

**全部为 headless 单测，无手工 UI 验收**（这是重切后的直接收益：验收不依赖将被重写的 UI）。位置 `tests/unit/editor_documents/`（新增）：

1. Create → Revert → Redo，断言 **`SceneEntityId` 三次完全一致**。**这是本批次最关键的断言**，它锁定的正是 §5.4 的核心架构决策。
2. Create 后再 `SetTransformCommand`，undo 两次、redo 两次，断言变换值与 id 均正确 —— 证明 undo 栈跨命令类型自洽。
3. Delete 带两层子树 → Revert，断言全部实体的 id、组件数据、父子关系、兄弟顺序完整恢复。
4. Reparent 循环被拒绝，且世界状态与调用前逐字段一致（无部分应用）。
5. 对不存在的实体执行三种命令，均返回错误而非静默成功。
6. 增删实体后 document dirty；Save → Load round-trip 后实体集合与层级一致。

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

**无需 GPU gate**（本批次不触碰 `engine/rendering/**`、`engine/application/**`、`engine/platform/**`，路径分类器不会要求 GPU；见 §1.2）。

### 5.10 文档更新

- `docs/architecture/CODEBASE_REALITY.md`：更新 editor-documents 行；第四部分"Editor 写回与保存"缺口条目需注明**命令层已闭合、UI 接线待 UI 重写批次**——不得写成"实体增删已可用"，因为用户仍然点不到。
- `docs/architecture/04-editor/11-editor.md`：若其中描述了 document/command 契约，同步并走 archmap 流程。

### 5.11 提交切分

1. `feat(editor): add create entity command with stable scene entity id`
2. `feat(editor): add delete entity command with full subtree snapshot`
3. `feat(editor): add reparent entity command`
4. `test(editor): cover entity lifecycle undo redo identity stability`
5. `docs(architecture): record editor entity command layer closure`

---

## 6. CV-3 — GPU 上传批处理合并

### 6.1 目标

消除"每次上传一次 submit + 一次 fence 等待"的渲染线程阻塞。**目标是把 N 次上传的 N 次同步等待，合并为每帧边界一次提交 + 一次等待。**

### 6.2 非目标（范围控制，非常重要）

- **不做专用异步传输队列**（dedicated async transfer queue）。那是独立的架构批次，涉及队列所有权、跨队列 barrier、queue family ownership transfer，规模远超本计划。
- **不做**持久映射的物理 staging ring（persistent mapped staging ring）。
- **不做** bindless / virtual texture streaming。
- 不改 `GpuRuntime` 的 public ticket / retirement 契约语义。

**本批次只做一件事：把多次 submit+wait 合并成一次。** 这是 80% 的收益、20% 的架构风险。剩余部分留给 RF 后续批次。

### 6.3 当前仓库事实

- `GpuRuntime::UploadBuffer` / `UploadTexture2D` → `RHIDevice::CopyBuffer` / `CopyBufferToTexture` → 后端独立 command buffer → submit → 等 fence（`gpu_runtime_upload.cpp:258-268`；`vk_copy_service.cpp:729-760` `SubmitAndWait`）。
- `GpuRuntime` 已有 upload ticket 与 residency proof 模型：`MarkUploadResident(ticket, GpuUploadVisibilityProof{...})`，且已区分 `synchronousCopyComplete`、staging-copy GPU-retirement proof、direct-write visibility proof、non-coherent flush range proof。**这套 proof 模型正是批处理所需的抽象**，不需要新建。
- `RHIDevice::CopyBuffer` / `CopyBufferToTexture` 在文档中已标注为 setup-only blocking helper（`rhi_device.h:191-204`），并且在 active frame 内会显式拒绝（D3D12 侧已实现该检查）。

### 6.4 架构决策与"这不是捷径"的论证

**决策：引入一个 `GpuRuntime` 拥有的"上传批次（upload batch）"概念——在一个批次窗口内累积多个 copy 请求，在批次提交点执行一次后端提交并等待一次，然后统一把该批次内所有 ticket 标记为 resident。**

为什么不是捷径：

1. 它**不引入新的身份或持久格式**，完全复用既有 ticket + `GpuUploadVisibilityProof` 模型。
2. 它**不削弱正确性契约**：resident 标记仍然要求真实的完成证明，只是证明的粒度从"每次 copy"变成"每批次"。
3. 它**为未来的异步队列留出正确的接缝**：批次提交点将来可以从"提交并等待"改为"提交并返回 fence，由 ticket retirement 异步确认"，而调用方 API 不变。这正是应该现在就建立的边界。
4. ❌ 明确禁止的捷径：不得用"先标记 resident 再实际上传"的乐观策略；不得用固定延迟或帧计数代替真实完成证明；不得在批次失败时把部分 ticket 标记为成功。

**批次边界由谁决定**：由 `GpuRuntime` 的显式 `BeginUploadBatch()` / `SubmitUploadBatch()` 控制，调用方是资源加载路径与 `RenderResidencyManager`。**禁止**用隐式的"下一次 Draw 时自动 flush"，那会让提交点不可预测。

### 6.5 实施步骤

1. **先测量，后优化。** 增加一个诊断计数：每帧 upload submit 次数与累计等待时长，通过既有 `GpuRuntime` diagnostics 暴露。用真实场景（`DamagedHelmet.glb` e2e 路径）记录基线数字并写入 PR。**没有基线数字就不要改代码**——否则无法证明收益。
2. 在 RHI 层增加批处理接缝：允许在一次后端提交中执行多个 copy region。优先复用既有 `CopyBuffer` / `CopyBufferToTexture` 的参数结构，新增"批次"入口而非改造既有签名（保持既有调用方不受影响）。
3. 在 `GpuRuntime` 增加 `BeginUploadBatch` / `SubmitUploadBatch`，批次内累积请求与 staging 分配；提交点一次执行、一次等待、批量 `MarkUploadResident`。
4. **失败语义**：批次内任一 copy 失败 → 整批标记失败，所有 ticket 返回错误，已分配的 staging 全部释放。**禁止部分成功。**
5. 把 `RenderResidencyManager` 的 mesh/texture/material/environment 上传路径改为使用批次（这是最大的收益点：加载一个模型时的 N 次上传合并为 1 次）。
6. Vulkan 与 D3D12 两侧对称实现，行为一致。
7. 重新测量，对比基线，把前后数字写入 PR 描述。

### 6.6 文件目标

- `engine/rendering/gpu_runtime/gpu_runtime_upload.{h,cpp}`（主改动）
- `engine/rendering/rhi/rhi_device.h`（新增批处理接缝，**不改既有签名**）
- `engine/rendering/vulkan/vk_copy_service.{h,cpp}`
- `engine/rendering/d3d12/`（对应 copy helper）
- `engine/rendering/render_residency/render_residency_manager.cpp`（改为批次消费者）

**公共契约变更**：`RHIDevice` 新增批处理方法 → 属于公共 RHI 契约扩展。**必须同步** `docs/architecture/01-core/03a-rendering-rhi.md` 与 `03b-gpu-runtime.md`，并走 archmap 流程。注意 `rhi_device.h` 中的 `kRhiApiVersion`：新增方法若不破坏既有调用方则不需要 bump，**但必须在 PR 中显式说明该判断**。

### 6.7 边界情况与停止条件

- 批次为空时 `SubmitUploadBatch` → 直接返回 Ok，不发起提交。
- 批次内单次上传超过 staging 容量 → 显式错误，不静默分块（分块属于后续批次）。
- 在 active frame 内调用批次提交 → 沿用既有的 active-frame 拒绝检查，返回错误。
- Device lost 发生在批次中途 → 整批失败，ticket 全部标记错误，走既有 device-lost 路径。
- **停止条件（自我否决权，必须认真执行）**：若步骤 1 的测量显示当前上传开销在真实场景中并不显著（例如全部发生在启动一次性加载且总计 < 50ms），**停止并报告**。
  **触发后的处置已决策：推迟本批次**，把批处理接缝的设计并入 RF 后续的异步传输队列批次一并落地，不在收敛期单独建接缝。执行者需把测量数据与否决结论写入 `docs/plans/` 对应 RF 批次的前置事实，避免将来重新论证。

### 6.8 测试与验证

1. 单测（mock RHI）：N 个上传请求在一个批次内只产生 **1 次**后端提交。
2. 单测：批次中任一失败 → 全部 ticket 为错误状态，无一被标记 resident。
3. 单测：空批次提交为 Ok 且无提交发生。
4. GPU gate 全绿且**像素结果不变**：`duct_test_gpu_real_model_e2e`、`duct_test_d3d12_real_model_e2e` 是主要保护。
5. 诊断断言：真实模型加载路径的 submit 次数相比基线显著下降（在测试中断言上界，防止未来回退）。

验证命令同 CV-1 的三组命令（含严格 GPU gate，两个后端）。

### 6.9 提交切分

1. `feat(rendering): add upload submission diagnostics to gpu runtime`（仅测量）
2. `feat(rendering): add batched copy seam to rhi device`
3. `feat(rendering): add upload batch to gpu runtime with all-or-nothing semantics`
4. `refactor(rendering): consume upload batch from render residency manager`
5. `test(rendering): lock single submission per upload batch`
6. `docs(architecture): document rhi batched upload contract`

---

## 7. CV-4 — 文档与 god file 债务收敛

### 7.1 目标

把 108,507 行文档降到可维护规模，并把最危险的 god file 拆分**限定在有明确收益的一个目标上**。

### 7.2 非目标

- **不做**全仓 god file 拆分运动。只处理下述唯一目标。
- **不重写** `CODEBASE_REALITY.md` 的事实内容，只压缩其表达。
- 不删除 `archive/` 中任何内容。

### 7.3 实施步骤

**A. 计划归档（按 `docs/README.md` 生命周期规则）**

`docs/plans/` 现有 19 份活跃文档。逐份判定状态，把**已完成或已废弃**的移入 `docs/archive/` 对应子目录（现有子目录：`culling`、`editor-e6`、`foundation-batches`、`jobs`、`legacy`、`phase-2`、`plans`、`rendering-infrastructure`）。

判定依据：该计划的验收标准是否已由 `CODEBASE_REALITY.md` 或代码证实。**候选**（需逐份确认，不要盲移）：`batch-m1-*`、`batch-pm1-*`、`batch-s1-*`、`batch-ui0-*`、`fake-project-manager-visual-reference-implementation-plan.md`、`import-restore-icon-refinement-plan.md`、`ui-refactor-industrial-remediation-implementation.md`。

**RF-12~RF-19 全部保持活跃**（未执行的前瞻计划）。

移动后**必须全仓 grep 重接引用**（`docs/README.md` 第 57 行要求），并确认 `archive/` 内文档不被活跃文档引用。

**B. 压缩 `CODEBASE_REALITY.md`**

当前该文件的模块表格中，单个单元格长达数百字（例如 platform 行、rhi-d3d12 行）。这类内容已经超出"事实快照"的职责，实质是设计文档。

- 保留：模块名、状态标记、LOC、测试入口、**一句话**职责、**要点式**已知简化。
- 迁出：单元格内的详细设计叙述 → 移入对应 `docs/architecture/**` 模块文档（那里才是它的家）。
- 目标：该文件从当前规模压缩到 **400 行以内**，恢复"一眼看清现状"的原始用途。

**C. god file：只拆一个**

唯一目标：**`engine/rendering/d3d12/d3d12_device.cpp`（5,031 行）**。

选它的理由：它是全仓最大文件，且 D3D12 后端仍在活跃演进（RF-11 slice 刚落地），维护成本是现在进行时。按已有的 Vulkan 后端拆分模式（`vk_frame_executor`、`vk_resource_manager`、`vk_descriptor_binder`、`vk_pipeline_manager`、`vk_copy_service`）做**对称拆分**——这不是发明新结构，是让两个后端结构一致。

**明确不拆**：
- `traditional_geometry_backend.cpp`（2,163 行）—— 它是 RF 后续批次的**删除** gate，拆分等于给将死代码投资。
- `vk_device.cpp`（2,722 行）—— 已经过一轮拆分，收益递减。
- `dgui_controls.cpp`（1,596 行）、`imgui_viewport_backend.cpp`（1,761 行）—— 在 CV-0 冻结区内。

### 7.4 边界情况与停止条件

- 归档某份计划前，若它被任何活跃文档引用 → 按 `docs/README.md` 规则，**说明它其实还活跃，不该归档**。
- `d3d12_device.cpp` 拆分**必须是纯机械移动**：不改任何逻辑、不改任何签名。若拆分过程中发现必须改逻辑才能拆开 → **停止并报告**，说明耦合点。
- **停止条件**：若 `CODEBASE_REALITY.md` 压缩过程中发现某段叙述在 `docs/architecture/**` 中无对应归宿文档 → 停止并询问，不要新建文档（`docs/README.md` 白名单只有七个顶层目录）。

### 7.5 验证

```powershell
# 文档结构与 archmap
python -m archmap.cli check
python -m archmap.cli generate
python -m archmap.cli check --generated
pytest tools/archmap/tests
git diff --check

# god file 拆分后必须全量构建 + 测试（含 D3D12 GPU gate）
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips
```

**验收标准**：`docs/plans/` 只剩真正活跃的计划；`archive/` 不被活跃文档引用；`CODEBASE_REALITY.md` ≤ 400 行且事实无损失；`d3d12_device.cpp` 拆分后行为逐字节等价（GPU gate 证明）。

### 7.6 提交切分

1. `docs(plans): archive completed batch specs`
2. `docs(architecture): compress codebase reality to a factual snapshot`
3. `refactor(rendering): split d3d12 device into frame executor and resource manager`（可按拆出的每个单元再切分）

---

## 8. CV-5 — DGUI → ImGui 依赖收口

> **必须早于编辑器 UI 重写执行。** 本批次决定新 UI 建在哪一层，是重写的方向前提。

### 8.1 目标

把 DGUI 对 ImGui 的依赖从"模糊的整体依赖"变成**四条点名、可估算、不再增长的账**，并消除样式系统的双真相源。

**明确不是**"替换 ImGui"，**也不是**"重写 DGUI"。依据 §1.3，DGUI 的 primitive 层抽象形状是**正确的**；问题在依赖未收口与一处重复。

### 8.2 非目标

- **不替换 ImGui。** 本批次完成后才具备评估替换成本的依据；替换本身若要做，需另立计划。
- **不重写 DGUI。**
- 不自己实现 docking。
- 不自己实现文本输入 / IME。
- 不改 `editor_surfaces` / `editor_widgets` 的现有绘制代码（它们已经是目标形态）。

### 8.3 当前仓库事实

DGUI 对 ImGui 的调用按性质分为六类（`rg -o "ImGui::[A-Za-z]+" engine/ui/dgui` 统计）：

| 类别 | 调用 | 次数 | 性质 |
|------|------|-----:|------|
| Draw primitive | `GetWindowDrawList` | 17 | **必要**，是 canvas 的底座 |
| **样式栈** | `PushStyleColor` / `PushStyleVar` / `PopStyleColor` / `PopStyleVar` / `GetStyle` | 41 | **重复**——DGUI 已有自己的 theme token 系统 |
| 交互状态 | `IsItemHovered` / `IsItemActive` / `IsItemActivated` / `IsItemEdited` / `IsItemFocused` / `IsMouseDoubleClicked` / `IsKeyPressed` / `GetIO` | 60 | 可迁移到 Duct 自有 hit target |
| 布局/度量 | `GetCursorScreenPos` / `GetContentRegionAvail` / `SetNextItemWidth` / `CalcTextSize` / `GetItemRectMin` / `GetItemRectMax` | 25 | 部分可迁移，文本度量需字体系统支持 |
| **Docking** | `DockBuilderSplitNode` | 3 | **最硬的锁定**，是 `internal/dgui_native_window.h:3-9` include `imgui_internal.h` 的唯一原因 |
| **文本输入** | `InputTextWithHint` | 3 | **最难自实现**（选区/光标/剪贴板/IME） |

关键事实：**真正的 ImGui 控件调用只有 6 次**（`InvisibleButton`×3 + `InputTextWithHint`×3）。widget 层已是 Duct 自有（`editor_surfaces` / `editor_widgets` 对 imgui 引用为 0）。

### 8.4 架构决策与"这不是捷径"的论证

**决策：ImGui 的角色被正式定义为 host —— 窗口管理、输入路由、docking、draw 提交。widget 与视觉表现全部归 Duct primitive 层。这个定义写入架构文档，成为可校验的边界声明。**

为什么这不是捷径：它不是"接受现状"，而是**把一个隐式的、谁也说不清的依赖变成显式契约**。收口之后：

- 新 UI 有明确的建造规则（只用 primitive，不碰 ImGui widget）。
- "替换 ImGui 要做什么"变成四条可估算的工作项，而不是一个哲学问题。
- 依赖不会继续增长（由 OVR-004 + 边界检查约束）。

❌ 明确禁止：不得为了减少 ImGui 调用数而自己实现 docking 或文本输入 —— 那是用巨大成本换一个统计数字，是典型的捷径反面（过度投资）。这两项**保持依赖并明确记录为已知锁定**。

### 8.5 实施步骤

1. **点名清单落文档（先做，最有价值的一步）**：在 `docs/architecture/04-editor/` 对应模块文档中写入 §8.3 的六类依赖表，并对每类标注处置：`必要保留` / `本批次消除` / `本批次迁移` / `已知锁定`。这份表是后续所有 UI 决策的依据。
2. **消除样式双真相源**：删除 DGUI 内的 ImGui `PushStyleColor` / `PushStyleVar` / `GetStyle` 使用，让 DGUI theme token 成为唯一样式来源。视觉必须保持不变——这是纯内部重构。
3. **交互状态迁移到 Duct hit target**：把 `IsItemHovered` / `IsItemActive` 等替换为基于 `DguiHitTargetDesc` 的自有状态（该路径已被 `editor_surfaces` 使用 19 次，是成熟路径）。逐控件迁移，每步保持行为不变。
4. **去掉不可失败调用上的 `Result<void>`**：画矩形、画文本这类不会失败的调用应返回普通值或 void。这是 `dgui_controls.cpp`（1,596 行）体积的主要来源之一。**只改真正不可失败的**——凡涉及字体/纹理句柄解析、越界 role、未初始化 context 的调用**必须保留 `Result`**（那些是真实失败）。
5. **标注两处已知锁定**：docking 与文本输入在代码中以简短注释标明"ImGui host 依赖，见架构文档依赖表"，不做消除尝试。
6. **收紧边界检查**：在 `tools/check_include_boundaries.py` 中确认（或补充）规则：除 `engine/ui/dgui/internal/**` 与 `engine/ui/imgui_backend/**` 外，全仓禁止 include `imgui.h` / `imgui_internal.h`。当前事实上已成立（`editor_surfaces` / `editor_widgets` 为 0），本步骤是把事实变成机器约束，防止 UI 重写期间回退。

### 8.6 文件目标

- `docs/architecture/04-editor/**`（依赖表，走 archmap 流程）
- `engine/ui/dgui/**`（样式、交互状态、`Result` 瘦身）
- `tools/check_include_boundaries.py`（边界规则）
- `tests/unit/dgui/**`（行为不变的回归锁）

**公共契约变更**：步骤 4 会改变部分 DGUI public 函数签名（`Result<void>` → void/值）。这是**公共 API 破坏性变更**，但消费者全在仓库内（`editor_surfaces` / `editor_widgets` / `editor_framework` / `editor_panels`），可一次改齐。**必须在同一 PR 内改完所有调用点**，不得留过渡期双签名。

### 8.7 边界情况与停止条件

- 步骤 2/3 造成**任何视觉变化** → 是 bug，不是可接受结果。DGUI 单测 + Project Manager 视觉基线（`tools/tests/test_project_manager_visual_baselines.py`）是保护。
- 若步骤 3 发现某个交互状态无法脱离 ImGui item 状态机（例如依赖 ImGui 内部的 active id 传播）→ **停止并把该项标为"已知锁定"**，不要为它自建一套并行状态机。
- 若步骤 4 发现某个"看起来不可失败"的调用实际会失败 → 保留 `Result`，并在依赖表中记录原因。
- **停止条件**：若步骤 1 的点名过程发现 ImGui 依赖数量或性质与 §8.3 显著不符（代码已变化）→ 停止，重新统计后更新本节再继续。

### 8.8 测试与验证

1. DGUI 现有单测全绿，**行为与视觉不变**。
2. Project Manager 视觉基线不变（`pytest tools/tests/test_project_manager_visual_baselines.py`）。
3. 边界检查能拒绝一个新增的越界 `#include <imgui.h>`（在 `tools/tests/` 中加合成违规用例，仓库已有此模式）。

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
python tools\check_include_boundaries.py
python -m pytest tools\tests -q
```

**验收标准**：依赖表已落架构文档且每类有处置标注；DGUI 内 ImGui 样式调用数为 0；越界 include 被机器拒绝；视觉零变化。

### 8.9 提交切分

1. `docs(architecture): inventory dgui imgui host dependencies`
2. `refactor(dgui): make theme tokens the single style source`
3. `refactor(dgui): route interaction state through duct hit targets`
4. `refactor(dgui): drop result wrapper from infallible canvas calls`
5. `build(tools): enforce imgui include boundary outside dgui internals`

---

## 9. 全局风险与已决策项

### 9.1 风险

| 风险 | 影响 | 缓解 |
|------|------|------|
| CV-1 迁移引入不可见的像素回归 | 高 | 严格 GPU gate 零 skip + 逐字节回读比对；两个后端都必须过 |
| CV-1 发现 SceneColor 有未知的跨帧消费者 | 中 | 步骤 1 强制"先盘点后动手"；命中即停止报告 |
| CV-2 实体快照能力不足导致 Delete 丢数据 | 高 | 步骤 1 设为前置校验闸门，不通过就砍掉 Delete |
| CV-3 范围蔓延成异步队列重构 | 高 | 非目标写死；6.7 设自我否决条件；不改 public ticket 语义 |
| CV-3 优化了不存在的问题 | 中 | 强制先测量基线，无数字不动代码 |
| CV-4 归档误伤活跃计划 | 中 | 逐份确认 + grep 引用检查 |
| 冻结策略被当成"这些代码有问题"而引发删除冲动 | 中 | CV-0 文案明确"冻结≠废弃"，且非目标写死不删除 |

### 9.2 已决策项（2026-07-25，用户确认）

以下均已由用户拍板。**执行者不得重新解释这些决策**；若实现中发现某条不可行，停止并报告，不要自行改选。

**第一轮（方案初稿）：**

| 决策 | 结论 | 落点 |
|------|------|------|
| **删除带子实体的实体的语义** | **递归删除整棵子树**，快照与恢复覆盖整棵子树（与主流编辑器一致）。禁止把子实体提升到父级 | §5.4、§5.5 步骤 1、§5.7、§5.9 测试 3 |
| **批次是否并行** | **严格顺序执行**，回归可归因性优先于吞吐 | §2 |
| **CV-3 自我否决权触发后的处置** | **推迟本批次**，接缝设计并入 RF 后续异步传输队列批次；测量数据与否决结论需写入该 RF 批次的前置事实 | §6.7 |
| **`CODEBASE_REALITY.md` 压缩目标** | **接受 400 行以内**。该文件的职责是事实快照，不是设计文档；细节归 `docs/architecture/**` | §7.3 B |

**第二轮（用户告知将重写编辑器 UI 之后）：**

| 决策 | 结论 | 落点 |
|------|------|------|
| **CV-2 在 UI 重写前提下如何切分** | **只做命令层 + headless 测试，砍掉全部 UI 接线**，重新定位为"UI 重写的前置条件" | §5 全节重写；§5.2 非目标；§5.9 移除手工验收 |
| **DGUI/ImGui 方向的落点** | **作为 CV-5 加入本计划**（而非 ADR 或独立计划），须早于 UI 重写执行 | §8 新增；§2 总览 |
| **UI 重写方案本身** | **暂不编写**，待用户确定目标形态后另行提出。本计划不含 UI 重写内容 | §2 背景变更说明 |
| **DGUI 冻结范围修正** | OVR-004 只冻结 **widget 级 API**，**canvas primitive 不冻结**——否则会卡住 UI 重写 | §3.4 OVR-004 |
| **对 DGUI 的定性更正** | 抽象层次是**对的**（primitive 层），问题是依赖未收口 + 样式重复。旧判断"昂贵的 widget 级半封装"作废 | §1.3、§8.4 |

**第三轮（数学测试断言问题）：**

| 决策 | 结论 | 落点 |
|------|------|------|
| **P9 不可诊断断言的处置** | **只加规则止扩散（OVR-006），不批量返工。** 现有 1,025 个断言与 24 份重复 `AlmostEqual` 记录为"已记录、未排期"，靠机会性转换自然消化 | §3.4 OVR-006、§3.9 |
| **P9 的定性** | 覆盖是真的（手算数学性质，非同义反复），差的是**诊断能力**。不得描述为"数学库有问题"或"数学测试无价值" | §1.1 P9 |

### 9.3 仍然开放的问题

无。本计划可直接进入执行。执行过程中若触发任何"停止并报告"条件，届时再向用户提出。

---

## 10. 完成定义（整个 CV 计划）

全部满足才算收敛完成：

- [ ] CV-0：四条 OVR 就位（OVR-004 已按 widget/primitive 区分；OVR-006 断言规则含机会性转换条款），`AGENTS.md` 指向本计划，且**零代码文件被修改**
- [ ] CV-1：Forward 产品路径真实物理化 transient 资源，两后端 GPU gate 全绿零 skip，像素无变化
- [ ] CV-2：三个实体命令就位，headless 测试证明 `SceneEntityId` 跨 undo/redo 稳定、子树快照完整恢复
- [ ] CV-3：单次上传批次单次提交（或已按 §6.7 正式否决并记录理由与测量数据）
- [ ] CV-4：`docs/plans/` 只含活跃计划，`CODEBASE_REALITY.md` ≤ 400 行，`d3d12_device.cpp` 已对称拆分
- [ ] CV-5：ImGui 依赖表已落架构文档且每类有处置标注，DGUI 内 ImGui 样式调用数为 0，越界 include 被机器拒绝，视觉零变化
- [ ] `CODEBASE_REALITY.md` 已反映以上全部事实变更
- [ ] 全量非 GPU 测试 + 严格 GPU gate 全绿

**两个下游动作的解锁条件：**

- **编辑器 UI 重写**：需 CV-2（模型层完整）+ CV-5（方向已定）完成。
- **`batch-rf-12` 及之后的渲染能力扩张**：需 CV-1 + CV-3 + CV-4 完成。

---

## 11. 给执行者的提醒

1. **每个 batch 开始前重读 `AGENTS.md` 的必读清单**，并用本文件第 1 节的事实基线核对当前代码——本计划写于 2026-07-25，代码变了就以代码为准。
2. **停止条件是硬性的，不是建议。** 本计划中每处 "停止并报告" 都对应一个已识别的架构陷阱。触发即停，不要自行判断"应该问题不大"。
3. **不要借题重构。** 每个 batch 的文件目标是封闭的。遇到顺眼的坏代码，记下来，不要改。
4. **本计划自身也受文档纪律约束**：CV 全部完成后，本文件移入 `docs/archive/`。
