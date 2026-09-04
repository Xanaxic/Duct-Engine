# Editor Viewport 选中描边计划

> **目标仓库**：Duct Engine  
> **状态**：可执行设计；authoring 主链已闭合后的独立 Viewport 反馈批次。  
> **架构图（先看图）**：[当前代码库 + 分版目标](../reference/editor-selection-outline/duct-editor-selection-outline-architecture.svg)  
> **不改**：[`editor-scene-authoring-closure-plan.md`](editor-scene-authoring-closure-plan.md)（历史批次稿；§2.2 曾排除 outline，由本文接续，不回写那份计划）。  
> **不改 archmap front-matter**，除非实现时真的新增 CMake target（本计划默认不新增）。

**English.** This is the executable plan for Viewport selection silhouette. The SVG is the source picture of current HEAD versus versioned target. Do not add `SelectionManager` or `ViewportRenderer`. Do not use packed `D24S8` as the first GPU resource.

---

## 0. 架构图 / Architecture diagram

打开：

[`docs/reference/editor-selection-outline/duct-editor-selection-outline-architecture.svg`](../reference/editor-selection-outline/duct-editor-selection-outline-architecture.svg)

图分三层，必须按这个顺序读：

1. **当前代码库**：Selection 已有写入口；GPU 没有选中反馈；Gizmo 是 DGUI。  
2. **禁止带**：`SelectionManager`、`ViewportRenderer`、packed DepthStencil、用 SelectionDepth 做 picking。  
3. **目标链 + 三版**：同一条 overlay 链上生长，不换 owner。

下文所有合同都以该图为准。散文与图冲突时改散文。

The SVG is authoritative. If prose disagrees with the diagram, fix the prose.

---

## 1. 结论 / Verdict

选中后 Hierarchy / Inspector 有变化、Viewport 没有轮廓，**不是漏做**，是 authoring 计划有意切掉的产品缺口。补缺口的方式不是 Unreal 模块名搬家，而是：

This gap is planned, not a missed bug. The fix is not an Unreal org-chart port.

**锁死原则**

- Selection 不知道描边怎么渲染。  
- Renderer 不拥有谁被选中。  
- Editor 只把 `SceneEntityId` 变成 renderer 能画的 **selected draws**。  
- Picking 与 Selection overlay **语义分离**。  
- Gizmo 继续在 ViewportColor 之后用 DGUI 覆盖描边。

**资源原则**

- 逻辑上要 Depth + classification（可见 / 被挡、以后物体间边）。  
- 物理上第一版是 **`SelectionDepth` = `D32_SFloat`** + **`SelectionClass` = color target**。  
- 不是 R8 二值 mask 以后推翻；也不是先把 RHI 加成 packed `D24S8`。

**分版**

| 版 | 产品结果 | 技术增量 |
|---|---|---|
| **第一版** | 单选 **Opaque** StaticMesh 2px 橙边；被挡处暗细边 | overlay 新 phase、depth ShaderRead、无材质 mesh pass、fullscreen neighbor |
| **第二版** | class 能区分 primary / 其余 selected；邻域比 class | participate 位；不在本版做 marquee |
| **第三版** | 轻量 inner highlight；hover class；更多几何 kind | 不把 hover 写入 `EditorSelection` |

第一版完成后，当前「Viewport 认不出选中」的缺口关闭。第二、三版是增强，不是第一版的补丁。

Version 1 closes the identification gap. Versions 2–3 extend the same contract.

---

## 2. 目标与非目标 / Goals and non-goals

### 2.1 第一版必须

- 选中带 `MeshRenderer`、且本帧 Extract 为 **`RenderItemKind::StaticMesh` + `RenderQueue::Opaque`** 的实体后，Viewport 出现 **2px** 轮廓。  
- 颜色走 `UiColorRole::SelectionOutline`（视觉上 Duct 橙 `#F7931A` / Accent，禁止 shader 硬编码另一套橙）。  
- **可见**边：不透明、约 2px。  
- **被挡**边：同色、更细、alpha 约 0.35–0.5；**不要**整物体 X-ray 染色。  
- 轮廓几何来自 **Stencil/Class + Depth 邻域检测**，禁止 Mask → Gaussian blur → threshold。  
- 无选中：不画橙边；selection 目标清空或本帧不提交 mesh。  
- 取消选择、Undo/Redo 导致 selection 变化时，轮廓与 `EditContext.selection` 同一帧一致（picking 之后采样 ids，见 §6）。  
- Gizmo 轴线不被描边污染。  
- Viewport 点选仍走 `EditorViewportPicker`（CPU ray）。  
- 失败走 `Result<T>`，禁止静默 fallback 成「没轮廓也算成功」。

### 2.2 第一版不做

- 不新建 `SelectionManager`、`ViewportRenderer`、`RenderObject`、`RenderProxy`。  
- 不新增 engine 静态库（扩 `duct_render_overlays`）。  
- 不加 packed depth-stencil format。  
- 不做 inner highlight、hover、多选写入、marquee、lasso。  
- 不把 Q/W/E/R、导航、PlaceBox、command/Undo 合同扯进来。  
- 不改 Grid 着色器。  
- 不把 ImGuizmo 改成 GPU pass。  
- 不把 SelectionDepth 当 picking buffer。  
- 不推迟 `PreviewGizmo` 来对齐轮廓。  
- 不画 SkinnedMesh / Terrain / Particle（`RenderItemKind` 已有名字，第一版拒绝非 StaticMesh）。  
- **不画** `RenderQueue::AlphaTest` / `Transparent`（`MaterialAlphaMode::Mask` / `Blend`）。第一版 mesh pass **不绑定材质、不采样 BaseColor、不做 clip**；给 Mask/Blend 画完整三角等于把树叶贴片描成方卡，视为合同失败。  
- 不为「以后的树叶」提前把 albedo / cutoff 绑进第一版 selection shader。Mask 覆盖是后续独立合同，不并进第二版 class、也不并进第三版 Skinned。

### 2.3 第二版 / 第三版（本文件锁定方向，不在第一版施工）

见 §5。执行时另开 batch，但 **不得** 改第一版 owner 与资源语义。

---

## 3. 当前仓库事实 / Current repo facts

对应 SVG 上半「当前代码库」。实现时以源码为准。

### 3.1 Selection owner（已有，禁止替换）

| 角色 | 类型 | 位置 |
|---|---|---|
| 状态 | `editor_framework::EditorSelection`（`primary` + `selected`） | `engine/ui/editor_framework/edit_context.h` |
| 写入 | `EditorSelectionController::Apply` / `Reconcile` | `editor-app/app/product/interaction/editor_selection_controller.h` |
| 产品入口 | `EditorSceneEditCoordinator::RequestSelection` | `editor-app/app/product/interaction/` |
| 注释合同 | 「transient editor framework state, not scene/ECS state」 | `edit_context.h` |

产品写入仍是 `SelectSingle`。结构已能表达多选，但 Viewport/Hierarchy 主路径不写多选。第二版 class=2 预留此形状，**不**在第一版发明第二套 Selection。

Authoring 计划原文：「不引入第二套 Selection」。本计划遵守。

### 3.2 Picking（已有，保持独立）

`EditorViewportPicker`：逆 VP 射线 → `MeshRenderer` + `LocalToWorld` → AABB → 本地三角。见 `editor-app/app/workbench/viewport/editor_viewport_picker.cpp`。  
LMB 仲裁：Gizmo > Chrome > Nav > Create > Picker。  
无 GPU ObjectID / HitProxy / ID buffer。

### 3.3 产品帧顺序（已有）

`EditorRenderPath::Tick`（`editor-app/app/render/editor_render_path.cpp`）：

```text
UI BeginFrame
BeginEditorFrame（ResolveEditorInput 后 TickViewportNavigation）
Draw：AddImage(ViewportColor) → ImGuizmo → pane chrome
ApplyViewportPointerSelection（CPU picking 可能改 selection）
EndEditorFrame
PrepareScenePreview → scene BeginFrame
SubmitScenePreviewCamera
Extract
BuildFrameGraph：scene_color → analytic_grid → tonemap → ViewportColor → UI composite
```

**关键窗口**：picking 在 Draw 里发生，GPU overlay 在 Extract 之后。第一版必须在 **Draw/End 之后、Extract/BuildFrameGraph 之前** 采样 `EditContext.selection` 交给 overlay。太早会少一帧点选；太晚 overlay `Build` 拿不到本帧 ids。

### 3.4 Forward / overlay / depth

- Overlay 安装 id：`duct.editor.overlay.analytic_grid`，phase 仅 `RenderOverlayPhase::SceneColorBeforeTonemap`（`engine/rendering/render_core/render_overlay.h`）。  
- Context 只有 camera 矩阵 + SceneColor/SceneDepth handle，**没有** mesh / `RenderItem`。  
- Grid 对 SceneDepth：`SetDepthReadAttachment` + `depthTestEnable`，**不是** shader 采样（`analytic_grid_overlay.cpp`）。  
- SceneDepth 格式：`D32_SFloat` 或 `D16_UNorm`（`rhi_depth_format.h`）。`rhi::Format` **没有** stencil 格式。  
- `DepthStencilState` 只有 depth 字段（`rhi_pipeline.h`）。  
- FrameGraph physicalization 注释：当前 format 无 stencil aspect。  
- `IMPLEMENTATION_STATUS`：depth sampling（`ShaderRead`）、stencil、reverse-Z **已推迟**。  
- Depth 比较：clear `1.0`，`CompareOp::Less`（conventional Z）。遮挡判断方向：`SelectionDepth > SceneDepth + bias`（第一版按 ordinary Z 写 shader；若将来 reverse-Z，必须改比较并改测试）。  
- Editor 已 `preserveSceneDepth = true`（`editor_viewport_controller.cpp`）。  
- `duct_editor_app` 已 PUBLIC 链 `duct_render_overlays`。  
- `duct_render_overlays` **不得**依赖 editor-app / `EditContext`。

### 3.5 Extract 已有身份，不必 RenderProxy

`scene_renderer::RenderItem`（`engine/rendering/scene_renderer/render_item.h`）：

- `sourceSceneEntity`、`sourceRuntimeEntity`  
- `worldFromLocal`、mesh handle、`submeshIndex`、`kind`、`queue`  
- `queue` 已由 `SceneRenderer` 用 `RenderQueueFromAlphaMode` 从 `MaterialAlphaMode` 写出：`Opaque` → `Opaque`，`Mask` → `AlphaTest`，`Blend` → `Transparent`（`engine/rendering/scene_renderer/scene_renderer.cpp`）。  

第一版 adapter = `selected SceneEntityId` ∩ 本帧 `kind == StaticMesh && queue == Opaque` 的 items。这就是 EntityId → draw 的转换。  
过滤用 Extract 已有的 `queue`，**不要**在 overlay 里再读 `MaterialResource`。Mask/Blend 仍会出现在 `RenderItem` 列表里，adapter 必须丢掉它们。

### 3.6 主题

`UiColorRole::SelectionOutline` 与 `Accent` 已在 `ui_theme_tokens.h`。Viewport GPU 轮廓必须消费 token，不另开 overlay 私有调色板。

### 3.7 测试锚点

- Overlay 合同：`tests/unit/rendering/test_analytic_grid_overlay.cpp`、`duct_test_analytic_grid_overlay`  
- Gizmo 交互（preview 时序保持）：`tests/unit/editor_app/test_editor_gizmo_interaction.cpp`  
- Picking：`tests/unit/editor_app/test_editor_viewport_picker.cpp`  
- Shader package：`shaders/shader_packages.ductshader` 中 `render_overlay.analytic_grid`

---

## 4. 架构决策 / Architecture

### 4.1 Owner 图（目标）

```text
EditorSelectionController     ← 唯一 Selection 写
        │
        ▼
EditContext.selection
        │  只读采样（Tick，picking 之后）
        ▼
SelectedDrawList（本帧）      ← EditorRenderPath / ViewportController 适配
        │
        ▼
duct_render_overlays::EditorSelectionOutlinePass
        │  不认识 EditContext
        ├─ mesh pass  → SelectionDepth + SelectionClass
        └─ outline PS → ViewportColor（tonemap 之后）
                │
                ▼
DGUI AddImage(ViewportColor) → ImGuizmo → chrome
```

Picking 平行、永不汇入 SelectionDepth。

### 4.2 为什么不是 UE 模块名

| 提议名 | 仓库现实 | 决定 |
|---|---|---|
| `SelectionManager` | `EditorSelectionController` + `EditContext.selection` | **禁止新建** |
| `ViewportRenderer` | `EditorRenderPath` + Forward `BuildFrameGraph` | **禁止新建** |
| `RenderObject` / `MeshBatch` | `RenderItem` | 求交 / 以后 participate 位 |
| packed `SelectionDepthStencil` | RHI 无 stencil format | D32 + Class color |
| GPU Gizmo pass | ImGuizmo 在 UI | 保持 DGUI |
| GPU picking from selection buffer | CPU picker | 保持分离 |

这不是降级。这是把 UE 的 **思想**接到 Duct 已有深度模块上。

This is Unreal’s idea on Duct owners, not Unreal’s type names.

### 4.3 两段 GPU，一个 overlay 对象

第一版安装 **一条** overlay id，例如 `duct.editor.overlay.selection_outline`，实现类一次 `Build()` 声明 **两个** FrameGraph pass：

1. `editor_selection_mesh`：在 scene（及 grid）之后、**tonemap 之前**写 SelectionDepth/Class。不写 SceneColor。  
2. `editor_selection_outline`：在 **tonemap 之后**读两份 depth + class，写 ViewportColor。

因此必须扩展 `RenderOverlayPhase`（至少增加 `ViewportColorAfterTonemap`），并扩展 `RenderOverlayFrameContext`（ViewportColor handle/format、以及本帧 selected draws 或由 pass 持有的 config）。

Grid 继续只活在 `SceneColorBeforeTonemap`。Forward 按 phase 分组调度，而不是把 selection 写进 PBR queue。

### 4.4 着色器思想（第一版）

**Mesh pass**

- VS：object position × worldFromLocal × viewProjection（与 scene 同一份相机，来自 overlay context / Extract 后 view）。第一版 **不需要 UV**。  
- FS：`SV_Target` 写 class（第一版常数 1）；depth 由光栅写入 SelectionDepth。  
- 无 albedo / normal / lighting / shadow / IBL，**无 `clip` / discard**。  
- 不 depth-test SceneDepth（否则被挡像素进不了 SelectionDepth，遮挡分色无法做）。SceneDepth 只给 outline PS 比较。  

Scene 的 Mask 路径是 `scene.frag` 里 `clip(alpha - cutoff)`，alpha 来自 BaseColor 纹理 × `baseColorFactor`（`shaders/scene_renderer/scene.frag.hlsl`）。那套 bind 属于 Forward PBR，不是 selection overlay。第一版若复用它，selected-draw 合同会变成「还要带 UV、纹理句柄、cutoff、double-sided」，测试范围跟着炸开。

**覆盖锁（第一版）**

| `RenderItem` | 第一版 mesh pass | 原因 |
|---|---|---|
| `StaticMesh` + `Opaque` | 画 | 三角形覆盖 = 可见固体剪影 |
| `StaticMesh` + `AlphaTest` | **跳过** | 无 clip 会沿完整三角描边（树叶方卡） |
| `StaticMesh` + `Transparent` | **跳过** | Blend 覆盖不是二值剪影；阈值化等于另做产品 |
| 其它 `kind` | **跳过** | 见 §2.2 |

同实体混合 submesh：只画 Opaque 的 item；Mask/Blend submesh 跳过并计数。实体上 **只有** Mask/Blend：无橙边。这是合同内行为，不是失败，也 **禁止** 改画 AABB 假装轮廓。

**Outline pass**

```text
Load class/depth at C, L, R, U, D  (±2 px)
edge = (C.class==0 && any neighbor.class!=0)
     || (C.class!=0 && any neighbor.class==0)   // 内/外都可以；第一版以外轮廓为主
visible = SelectionDepth compared to SceneDepth with bias (ordinary Z: closer = smaller depth)
if edge:
    color = visible ? opaque Accent : thin low-alpha Accent
composite over ViewportColor
```

`Different(center.class, neighbor.class)` 的完整物体间边留第二版（第一版只有 0/1，相邻两选中物体会并成一个剪影——可接受，文档写明）。

### 4.5 层依赖

```text
editor-app  →  duct_render_overlays / render_runtime / ui_theme
duct_render_overlays  →  core, rhi, frame_graph, render_core, shader_system
FORBIDDEN: overlays → editor-app, EditContext, EditorSelection
```

`tools/check_include_boundaries.py` 必须保持绿。

### 4.6 错误

| 情况 | 行为 |
|---|---|
| 无选中 | overlay Build 成功、跳过 mesh draw、outline 不合成橙边 |
| 选中但无 Opaque StaticMesh / 资源缺失 | 无 Opaque item：本帧不合成橙边并留下可诊断计数（Mask/Blend-only 走这条，不算失败）；资源缺失：`Result` 失败或跳过该 item 并计数。禁止改画成 AABB 假装轮廓 |
| depth 不可采样 / format 不支持 | 初始化或 ConfigureOverlayPasses **失败**，Editor 打不开静默无轮廓 |
| shader package 缺 artifact | 与 grid 相同：Create 失败 |
| 非有限相机矩阵 | 拒绝本帧 overlay Build |

---

## 5. 分版合同 / Version contracts

### 5.1 第一版 — 识别闭环

**产品**：选中物体 → Viewport 能认出；被挡仍有暗边；Gizmo 在最前。

**资源**

- `SelectionDepth`: `D32_SFloat`（或设备协商的 depth-only，与 SceneDepth 策略一致）  
- `SelectionClass`: 现有 **color** format（优先能 clear 为 0 的 UNORM，例如 `R8G8B8A8_UNorm` 的 R 通道存 0/1；不要为第一版先加 `R8_UInt`，除非执行时发现 UNORM 邻域比较不可靠）  
- 编码：0 = none，1 = selected  

**相位**

- Mesh：scene 完成后  
- Outline：tonemap 完成后写 ViewportColor  

**几何**：`RenderItemKind::StaticMesh` **且** `RenderQueue::Opaque` only。Mask/Blend 不进 selected draws。

**深度采样**：第一版 **包含** SceneDepth 与 SelectionDepth 的 `ShaderRead`。这是遮挡分色的正规前置，不是第二版才做的特效。若执行中发现 RHI 采样 depth 必须拆成独立 RF 批次，**停止第一版描边合入**，先合 depth sample 合同，再合 outline——禁止用「只画可见边、以后再采样」冒充第一版完成（那会把 SVG 上的 occluded 验收删掉而不改文档）。

If depth sampling cannot land in the same PR train, stop and land sampling first. Do not ship Version 1 as visible-only while the SVG still promises occluded edges.

**Participate**：第一版用「在 selected id 集合内 **且** `queue == Opaque`」即参加。不必先加 `RenderItem` 字段。

### 5.2 第二版 — 分类与物体间边

- Class 1 = `selection.primary`，class 2 = `selected` 中其余。  
- Outline：`neighbor.class != center.class` 为边（含两物体相邻）。  
- `RenderItem`（或 draw 记录）增加 **participate** 位：Duct 名必须是领域名（例如 `participatesInEditorSelection`），禁止 `bUseSelectionOutline`、`Legacy`、`V2`。  
- **不**在本版实现 marquee / Ctrl 加选；那些是 Selection 写入产品批次。本版只保证 GPU class 合同。  
- **不**上硬件 stencil object id。  
- **不**把 Mask/Blend 带进 mesh pass。覆盖过滤仍是 `queue == Opaque`，直到独立 AlphaTest 批次。

### 5.3 第三版 — 表面与更多几何

- 可选 inner highlight（低强度，theme token，默认弱）。  
- Hover class=3：来自 viewport hover 观测，**禁止**写入 `EditorSelection`（selection 是点击/Hierarchy 状态，hover 是指针状态）。  
- `SkinnedMesh` / instance 等 kind 在有真实 extract/draw 后再 participate。  
- 仍禁止 SelectionDepth → picking。  
- 仍不自动获得 Mask/Blend 覆盖；那是 §5.4 的独立合同。

### 5.4 更后（不编号施工）

- GPU ID buffer picking（独立合同，可共享 mesh/transform **基础设施**，不共享资源语义）。  
- **AlphaTest 覆盖**：selection mesh 绑定 BaseColor + `alphaCutoff`，FS `clip`；selected-draw 记录必须带 UV 与 residency 纹理句柄。这是独立批次，**不**并进第二版 class、**不**并进第三版 Skinned。  
- **Transparent 覆盖**：另开产品合同（是否阈值、是否跳过玻璃）。禁止把 Blend 偷偷当成 Mask。  
- MSAA/TAA 感知描边。  
- 若未来 RHI 出现 `D32_SFloat_S8_UInt`，允许把 Depth+Class **合并存储**；那是资源布局迁移，必须有 migration/ADR，且产品名仍是 SelectionDepth / SelectionClass 语义，不得宣传「终于有 Unreal stencil 了」。

---

## 6. 执行文档 / Execution

只执行 **第一版**，除非用户明确下令开始第二版。下列文件名是当前仓库里应对的落点；新建文件保持 `snake_case`，生产标识禁止 `V1`/`New`/`Legacy`。

### 6.1 批次划分

#### Batch A — Overlay 相位与 depth sampling 地基

**目的**：让 FrameGraph/RHI/Forward 能 (1) 在 tonemap 后写 ViewportColor；(2) 采样 depth 纹理。没有描边也可以独立验证。

**改**

- `engine/rendering/render_core/render_overlay.h`  
  - 扩展 `RenderOverlayPhase`：保留 `SceneColorBeforeTonemap`，新增 `ViewportColorAfterTonemap`。  
  - `RenderOverlayFrameContext` 增加 ViewportColor resource/format/extent。  
  - `RenderOverlayPassDesc`：继续声明 `readsSceneDepth` / `writesSceneColor`；新增 `writesViewportColor`、`readsViewportColor`（名称以代码评审时的准确布尔为准，但语义必须能表达 selection outline）。  
- `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp`  
  - `ValidateOverlayPhase` 接受新 phase。  
  - overlay 循环按 phase 插入：grid 仍在 tonemap 前；after-tonemap overlay 在 tonemap pass 之后。  
  - SceneDepth 在需要 sample 的 pass 上声明 `ShaderRead`（或项目已有的 sampled-depth 状态名），与 attachment 路径并存时由 FrameGraph 做 barrier。  
- RHI / Vulkan / D3D12：depth 纹理作为 sampled image 的 format view（D32 → 可采样的 depth 或 typeless 策略按现有 backend 习惯，**禁止** silent 改成 color copy）。  
- 测试：现有 overlay 校验测试更新；新增「after-tonemap overlay 被拒绝/被接受」与「depth ShaderRead 声明」用例。  
- 文档：`docs/architecture/01-core/03j-render-runtime.md` overlay phase；`IMPLEMENTATION_STATUS` 中 depth sampling 从「已推迟」改为「Editor selection 路径已用」仅在真正合入后。

**Stop**

- 若 depth sample 必须先加新 `rhi::Format` 才能工作：可以加 **depth-sampled view**，仍然 **不加** packed stencil。  
- 若 after-tonemap overlay 会破坏 multi-viewport / swapchain 状态机：停，先把 ViewportColor 的 cross-frame 状态写进测试再继续。

#### Batch B — Selected draws + mesh pass

**目的**：选中的 Opaque StaticMesh 写入 SelectionDepth/Class。

**改**

- `engine/rendering/overlays/editor_selection_outline.h/.cpp`（名称以领域为准；禁止 `unreal`/`mask_v1`）。  
- Create 方式对齐 `AnalyticGridOverlayPass::Create`（device + shader library）。  
- 每帧 config：selected `SceneEntityId` 列表 + 本帧可画 mesh 记录（world 矩阵、mesh GPU 句柄、index range）。  
  - GPU 句柄从 **已有 residency / Extract 产物** 来，不在 overlay 里重新 load 资源。  
  - 适配器放 `editor-app`（`EditorRenderPath` 或 `EditorViewportController`）：读 `EditContext.selection`，映射 `GetSceneId`，与 `RenderItem` 求交；**只收** `kind == StaticMesh && queue == Opaque`。  
  - 第一版 draw 记录 **没有** UV、材质句柄、cutoff。Scene 的 `clip(alpha - cutoff)` 留在 Forward。  
  - **采样时机**：`Tick` 里 `EndEditorFrame` 之后、`Extract` 之前记下 ids；Extract 之后把求交结果 `SetConfig` 进 overlay。若 Extract 失败，不得留下上一帧 selection draw。  
- Shader：`shaders/overlays/editor_selection_mesh.vert/.frag`（及 hlsl），登记 `shaders/shader_packages.ductshader`，id 建议 `render_overlay.editor_selection_mesh`。  
- FrameGraph：每帧 transient SelectionDepth、SelectionClass，extent 与 Scene 一致。  
- CMake：只往 `duct_render_overlays` 加源文件。  
- `editor-app/.../editor_render_path.cpp`：`ConfigureOverlayPasses` 在 grid 之外追加 selection overlay（phase 声明必须与 Batch A 合同一致；一个 pass 对象若声明两个 FG pass，安装 id 仍只一条）。

**Stop**

- overlay 为了拿 mesh 而 `#include` `edit_context.h`：停，把适配留在 editor-app。  
- 用 CPU 软件光栅或 debug line 冒充 mesh pass：停。  
- 第一版给 `AlphaTest`/`Transparent` 画完整三角，或为树叶提前绑定 albedo：停。

#### Batch C — Outline composite + 主题 + 产品验收

**目的**：Fullscreen neighbor + occlusion composite 到 ViewportColor。

**改**

- Shader：`render_overlay.editor_selection_outline`。  
- Push constants：extent、±2 texel、bias、可见/被挡颜色（从 theme 写入，每帧或 dirty 时）。  
- `EditorViewportController` / workbench：把 `UiColorRole::SelectionOutline`（及如需 Accent）解析为 overlay config。  
- 邻域：至少 ±2 的十字；第一版不要 3×3 blur。  
- 测试：  
  - 测试侧 reference fixture：分别建模可见/遮挡采样半径、逐方向 class/depth 配对与可见优先级；不得进入 production public API，也不得作为 GPU Shader 执行证据。  
  - Overlay Build：无 ids 时不写 ViewportColor 橙边（或 full-screen pass 仍跑但 shader discard）。  
  - Adapter：`kind==StaticMesh && queue==AlphaTest/Transparent` 的 item 不得进入 mesh config。  
  - 现有 `duct_test_editor_gizmo_interaction` 不得因 preview 时序被改坏。  
- 文档：`docs/architecture/04-editor/11-editor.md`、`editor-tools.md` 写明「Viewport 选中反馈 = GPU overlay silhouette」；`CODEBASE_REALITY` 的 editor overlay 行补上 selection（实现后）。  
- **不改** authoring closure plan 正文。

**手动门**

```powershell
.\build\debug-msvc-ninja\editor-app\duct_editor.exe --project "D:\project\Duct Engine\build\manual-gates\CV6ManualAcceptance\CV6ManualAcceptance.ductproj"
```

- 选中 Box：橙边贴合剪影，不是 pane 边框，不是 grid。  
- RMB 飞 / WASD：轮廓跟物体，不跟旧相机。  
- 拖 Gizmo：轮廓跟 preview 矩阵（与同一帧物体一致；若 Extract 用 preview 世界矩阵，adapter 必须用同一矩阵）。  
- 把物体挪到 occluder 后：仍见暗边。  
- 点空白取消选择：边消失。  
- Undo 创建/删除：边与 Hierarchy 一致。

### 6.2 建议文件清单（第一版）

| 区域 | 文件 |
|---|---|
| Overlay 合同 | `engine/rendering/render_core/render_overlay.h` |
| Forward 调度 | `engine/rendering/pipelines/forward/traditional_geometry_backend.cpp`（及 overlay validate） |
| RHI depth sample | `engine/rendering/rhi/**`、`vulkan/**`、`d3d12/**`、`frame_graph/**` 中实际缺的 sampled-depth 路径（只改需要的） |
| Overlay 实现 | `engine/rendering/overlays/editor_selection_outline.h/.cpp`、`CMakeLists.txt` |
| Shader | `shaders/overlays/editor_selection_mesh.*`、`editor_selection_outline.*`、`shader_packages.ductshader` |
| 产品安装 | `editor-app/app/render/editor_render_path.cpp` |
| 选择采样 | `editor_render_path.cpp` / `editor_viewport_controller.cpp` / `editor_domain_session` 中 **一处** owner，禁止两处各采一份 |
| 主题 | overlay config ← `UiColorRole::SelectionOutline` |
| 测试 | `tests/unit/rendering/test_editor_selection_outline.cpp`（新）；扩展 overlay phase 测试；不改 picking 合同测试除非编译破 |
| 文档 | `03j-render-runtime.md`、`11-editor.md`、`editor-tools.md`、`CODEBASE_REALITY.md`（合入后） |

### 6.3 构建与测试命令

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_test_analytic_grid_overlay duct_test_editor_selection_outline duct_test_editor_gizmo_interaction duct_test_editor_viewport_picker duct_editor

.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "duct_test_analytic_grid_overlay|duct_test_editor_selection_outline|duct_test_editor_gizmo_interaction|duct_test_editor_viewport_picker"
```

（`duct_test_editor_selection_outline` 为拟议 gtest 名；CMake 接入 `tests/unit/rendering/CMakeLists.txt`，对标 `duct_test_analytic_grid_overlay`。）

Linux 若动 RHI：`.\tools\run_wsl_linux_verification.ps1 -Compiler both` 在 depth sample 合入后跑，不要等全部描边。

### 6.4 Commit 切片

1. `feat(render): sample scene depth and overlay after tonemap`  
2. `feat(render-overlays): editor selection depth and class mesh pass`  
3. `feat(editor): composite selection silhouette on viewport color`  
4. `docs(editor): selection outline contract`

禁止把 RHI stencil format 塞进第 1 个 commit。

### 6.5 与 Gizmo / 同一帧相机

第一版轮廓必须吃 **Extract 所用的最终相机** 和 **本帧物体世界矩阵**（含 Gizmo preview）。不要在 overlay 里另建相机。导航 tick 已在 `BeginEditorFrame`；不要挪回去。

### 6.6 回滚

- Overlay 安装失败应让 Editor 初始化失败（与缺 grid overlay 一样显式），不要「没轮廓继续跑」。  
- 去掉 overlay desc 整条即可卸载 GPU 功能；Selection 写入路径不动。

---

## 7. 数据 / 身份 / 生命周期

- **不持久化** 轮廓；不进 `.ductscene`。  
- 身份：`SceneEntityId` 求交，`EntityHandle` 只活在 `EditorSelection`。  
- Transient GPU 目标：每帧 extent 跟随 scene；viewport resize 跟 SceneColor/Depth 同一套签名替换。  
- 无选中：class 目标 clear 0，不保留上一帧剪影。

---

## 8. 风险与停止条件 / Risks and stops

| 风险 | 停止 |
|---|---|
| depth ShaderRead 拖成完整 shadow/SSAO RF | 只做 editor overlay 所需 sampled depth；禁止顺手做 post-chain |
| 双相 overlay 打乱 ViewportColor 跨帧 state | 停，补 Forward 测试后再画边 |
| 用 color copy 代替 depth sample 做 occlusion | 停；那是错误模型 |
| overlay 依赖 EditContext | 停 |
| 第一版用 blur | 停 |
| 第一版只交可见边却宣称 occluded 完成 | 停 |
| 第一版给 Mask/Blend 画完整三角（树叶方卡） | 停；覆盖合同被破坏 |
| 第一版 selection mesh 绑定 PBR/albedo「为以后树叶」 | 停；把后续合同偷进第一版 |
| 新增 `duct_editor_selection` 静态库且无默认产品消费者 | 违反 OVR-005；停 |
| ComputeContext/Gizmo 二次 Manipulate | 禁止；与本计划无关也不许搭车 |

---

## 9. 文档更新（合入时）

- `docs/architecture/01-core/03j-render-runtime.md`：overlay phases、selection overlay id。  
- `docs/architecture/04-editor/11-editor.md`：Viewport 选中反馈 owner。  
- `docs/architecture/04-editor/editor-tools.md`：selection overlay 不再是「仍属后续」——改为第一版已做 silhouette，marquee 仍后续。  
- `docs/architecture/CODEBASE_REALITY.md` / `IMPLEMENTATION_STATUS.md`：depth sampling、editor overlay 行。  
- **不**改 `docs/plans/editor-scene-authoring-closure-plan.md`。  
- archmap：仅当 front-matter/依赖变化时才 `python -m archmap.cli check` 等。

---

## 10. 第二版 / 第三版执行备忘（不施工）

**第二版**：class 1/2；outline `Different(class)`；`participatesInEditorSelection`；测试两盒相邻中间有边。仍无 marquee。覆盖仍是 Opaque。

**第三版**：hover 观测通道（pane 指针 vs imageRect，独立于 SelectionController）；inner highlight token；Skinned 仅当 extract 真画皮肤。Mask/Blend 仍走 §5.4，不随 Skinned 顺手绑材质。

每版开工前用 SVG 核对：owner 有没有被「顺便」换成 Manager/ViewportRenderer。有则拒绝。

---

## 11. 验收总表 / Acceptance

### 第一版

- [x] SVG 合同：无 SelectionManager、无 packed D24S8、Gizmo 仍 DGUI  
- [x] 未选中无橙边  
- [x] 选中 Opaque StaticMesh 有 2px 主题色剪影  
- [x] 仅 Mask/Blend 的 StaticMesh：无橙边，也不是方卡轮廓  
- [ ] 被挡有低 alpha 边  
- [x] Gizmo 不被描边污染  
- [x] Picking 仍 CPU  
- [x] 上列 ctest 过滤通过  
- [x] 手动 CV6 项目走通  

2026-09-04 人工证据：用户在真实 Editor / CV6 项目中确认选中对象出现边框。遮挡边未单独
观察，保留未签收；其余勾选项来自结构检查和自动化测试。

### 第二版以后

- 单独验收，不阻塞第一版合入。
