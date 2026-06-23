# Batch E6 — Editor Platform Foundation 宏观计划

> 文档性质：**宏观计划（macro-plan）**。本文是 E6 的设计意图与全景路线图，不是可直接分发执行的 spec。
> 可执行的 per-PR spec 见下表（每个 PR 一份，落在 `docs/plans/batch-e6-pr*-*-spec.md`）。
> 状态：Draft
> 范围：Duct Editor 长期平台化基础建设
> 主要涉及模块：`duct_editor_app`、`duct_editor_framework`、`duct_editor_widgets`、`duct_imgui_backend`、新增 `duct_imgui_theme`、新增 editor tools / document / project session 层
> 核心原则：把 Editor 当成长期平台来建设，先搭稳定服务边界、扩展点、数据模型和生命周期，再逐步挂功能。
>
> ## 可执行 spec 索引（§25 PR 序列的逐 PR 展开）
>
> | PR | Spec 文件 | 覆盖 |
> |----|-----------|------|
> | PR 0  | `batch-e6-pr0-vendor-audit-spec.md`            | E6.0 UI Vendor Stack Audit（§5）|
> | PR 1  | `batch-e6-pr1-command-decouple-spec.md`        | P0 命令模型从 SceneWorld 解耦（§11.0）|
> | PR 2  | `batch-e6-pr2-widgets-relayer-spec.md`         | P2 editor_widgets/editor_ui re-layering（§3.0 P2 / §4 / §20.3）|
> | PR 3  | `batch-e6-pr3-imgui-theme-spec.md`             | E6.1 duct_imgui_theme（§6）|
> | PR 4  | `batch-e6-pr4-editorhost-spec.md`              | E6.2 EditorHost 抽离（§7）|
> | PR 5  | `batch-e6-pr5-registries-spec.md`              | E6.3 Panel/Menu/Command registry（§8）|
> | PR 5b | `batch-e6-pr5b-layout-manager-spec.md`         | §9 Editor Layout Manager + §9.7 dock 状态归属（补开：原 §25 未给 §9 安排 owning PR）|
> | PR 6a | `batch-e6-pr6a-manifest-writer-spec.md`        | P1a Core Project Manifest Writer（§3.0 P1a）|
> | PR 6b | `batch-e6-pr6b-project-template-spec.md`       | P1b Editor Project Template Service（§3.0 P1b）|
> | PR 6c | `batch-e6-pr6c-projectsession-document-spec.md`| E6.4 ProjectSession + SceneDocument v0（§10）|
> | PR 7a | `batch-e6-pr7a-platform-input-spec.md`         | §12.0 平台输入前置 PI-1/PI-2/PI-3 + §12.3b chord 文本契约 |
> | PR 7b | `batch-e6-pr7b-input-selection-spec.md`        | P3 Selection 多选化 + E6.5 EditorInputSystem（§3.0 P3 / §12）|
> | PR 8  | `batch-e6-pr8-viewport-nav-grid-spec.md`       | E6.6 ViewportNavigationTool + E6.7 grid（§13 / §14）|
> | PR 9  | `batch-e6-pr9-gizmo-tools-spec.md`             | P4 gizmo 父矩阵 + E6.8 ImGuizmo adapter（§3.0 P4 / §15）|
> | PR 10a | `batch-e6-pr10a-stubs-spec.md`               | E6.9 stub panels（§16），仅依赖 PR 5 |
> | PR 10b | `batch-e6-pr10b-docs-reality-spec.md`         | archmap + CODEBASE_REALITY + E6 完成标准核实（§24），硬依赖 PR0–PR9 全部落地 |
>
> 注：spec 是从本 plan 派生的执行细化，本 plan 仍是设计权威。两者冲突时，先核实当前代码再同步本 plan（AGENTS.md archmap 规则）。

---

# 0. 总结

Batch E6 的目标，是把 Duct Editor 从当前可运行的 v0 编辑器，升级成未来长期承重的 Editor Platform。

当前 Editor 已经证明了核心闭环：ImGui 渲染、DockSpace、Viewport 显示、Hierarchy、可写 Inspector、命令栈、Undo/Redo、项目默认场景加载、项目默认场景保存。E6 要把这些能力收敛成稳定平台，让后续 Asset Browser、Material Editor、Blueprint Editor、Animation/Sequencer、Profiler、Graph Editor、Prefab 编辑、多场景 tab、Play Mode、Debug Overlay、资源导入/烘焙 UI、热重载、多窗口等能力都可以按模块接入。

本批次的架构转向：

```text
当前状态：
EditorRenderPath 同时承载渲染路径、UI 绘制、面板状态、菜单、保存、Undo/Redo、Viewport 相机、事件路由。

目标状态：
EditorRenderPath 只做 RenderPath 边界；
EditorHost 作为编辑器服务容器；
EditorFramework 承载 selection / command / document / panel registry 等公共契约；
EditorWidgets 封装 ImGui 第三方控件和 Duct 自定义控件；
EditorTools 管理 viewport 工具和交互；
EditorDocuments 管理保存、dirty、undo、redo、文档身份；
EditorProjectSession 管理项目身份、项目路径、用户 editor session。
```

E6 的可见功能目标比较克制：主题、Docking、项目会话、Viewport 飞行相机、grid floor、transform gizmo。
E6 的架构目标很大：文档模型、工具管理器、输入 action map、panel/menu/command registry、第三方 UI 套件隔离、theme token、EditorHost 生命周期。

---

# 1. 当前代码基础

## 1.1 已经真实存在的 Editor 能力

当前 Editor v0 已经具备：

```text
Dear ImGui 已接入 Duct 自研 RHI backend
DockSpace 已可运行
ViewportPanel 用 ImGui::Image 显示 ViewportColor
ViewportPanel 已记录 content size 和 mouse-inside 状态
ScenePreviewRenderPath 已能生成离屏 viewport texture
HierarchyPanel 已能显示 live SceneWorld hierarchy
InspectorPanel 已能编辑反射属性
EditorCommandStack 已支持 Undo/Redo
Scene 保存后能 MarkSavePoint
项目模式已支持 --project <path>
项目启动时能加载或创建 defaultScene
File -> Save 能写回项目 defaultScene
无 project 时进入空场景，Save 不可用
Editor camera 是 app-owned runtime state，不进入 SceneWorld，不序列化
```

这些基础非常适合作为 E6 的承重地基。

## 1.2 已经接入的 ImGui 基础

当前依赖层已经有：

```text
Dear ImGui
  features:
    freetype
    docking-experimental
```

当前 backend 层已经有：

```text
duct_imgui_backend
  ImGuiContextOwner
  ImGuiPlatformInput
  ImGuiTextureRegistry
  ImGuiFontAtlas
  ImGuiRhiRenderer
  ImGuiBackend
```

这意味着 E6 应该继续使用仓库内已有的 ImGui backend，继续走 Duct RHI 渲染路径。

## 1.3 当前主要问题

当前 `EditorRenderPath` 已经开始聚集太多职责：

```text
ScenePreviewRenderPath
ImGuiBackend
ViewportPanel
Viewport sampler / UiTextureId
EditorReflectionContext
HierarchyPanel
InspectorPanel
EditContext
SceneSerializer
EditorSceneBinding
ViewportCamera
Main menu drawing
Save / Undo / Redo
Event routing
```

继续往里面加 Theme、Project Launcher、Panel Registry、Input System、Grid、Gizmo、Asset Browser 后，它会快速变成上帝类。E6 的第一目标，就是把这些职责拆进长期服务层。

---

# 2. E6 目标

## 2.1 产品目标

E6 完成后，Editor 应该具备：

```text
Duct 工业风深色主题
稳定默认 Docking 布局
Panel 注册系统
Menu / Command 注册系统
Project Session 面板
Project Launcher 雏形
Recent Projects 数据模型
SceneDocument v0
右键 Viewport 旋转视角
WASD/QE/Shift 视口移动
RMB+滚轮 实时调整飞行速度（持久化，速率不硬编码）
FOV 由 viewport 滚动条手动调节（不占滚轮）
Grid floor / 坐标轴
ImGuizmo 平移 / 旋转 / 缩放工具
W/E/R 工具切换
Gizmo 操作进入 Undo/Redo
未来 Content Browser / Profiler / Graph / Sequencer 的稳定占位面板
```

## 2.2 架构目标

E6 需要确立：

```text
EditorHost 服务容器
EditorDocument 文档模型
EditorPanelRegistry 面板注册
EditorMenuRegistry 菜单注册
EditorCommandRegistry 命令注册
EditorInputSystem 输入 action map
EditorInputContextStack 输入上下文栈
EditorToolManager 工具管理器
EditorTransaction 交互式编辑事务
EditorProjectSession 项目会话
duct_imgui_theme 主题模块
duct_editor_widgets 第三方 UI adapter 层
UI Vendor Matrix 第三方 UI 套件治理表
```

## 2.3 工程目标

E6 必须符合 Duct 的长期工程标准：

```text
显式 ownership
清晰生命周期
Result<T> / Result<void> 错误返回
禁止 silent fallback
稳定持久身份
禁止 runtime handle 当持久身份
禁止 path hash 当项目/资产身份
第三方 UI 头文件只进入 adapter 层
Editor-only 可视化对象不进 SceneSerializer
Scene 修改必须走 command / transaction / dirty 协议
Panel / Menu / Tool / Document 都注册化
```

---

# 3. 范围

## 3.0 前置 Foundation（P0–P4，必须先于功能 PR 落地）

> 本节是 2026-06-23 对 `engine/` 当前代码逐项核实后补入的。E6 的若干功能面默认了一些
> **代码里尚不存在或形状不对**的基础设施。按 AGENTS.md 第 4 条（不得用 shortcut 架构顶里程碑，
> 缺前置必须先补正规 foundation 或显式报告缺口），这些必须作为前置 batch 先做，不能埋进功能 PR。

```text
P0  命令模型从 SceneWorld 解耦
    现状：engine/ui/editor_framework/editor_command.h:13
          IEditorCommand::Apply(scene::SceneWorld&) / Revert(scene::SceneWorld&) 是纯虚，
          命令接口物理绑死 scene::SceneWorld。
    冲突：§10.6 / §11 要求 Material / Blueprint / Graph / Timeline 各自有 command boundary，
          这些文档的命令无法实现 Apply(SceneWorld&)。
    动作：引入 document-scoped 命令上下文（见 §11.0），把 IEditorCommand 泛化到
          IEditorCommandContext，SceneWorld 成为 SceneDocument 命令上下文的一个成员，
          而非所有命令的硬参数。SetTrivialReflectedPropertyCommand 迁移到新签名。
    门槛：duct_test_editor_framework 全绿；现有 inspector 写回/undo/redo 行为不回归。

P1a Core Project Manifest Writer（duct_core config 层）
    现状：engine/core/config/project_config.h 只有 LoadProject(:22) / ResolveProjectContentPath /
          ResolveProjectDefaultScenePath，没有 writer。ProjectId 生成入口已存在：
          engine/core/identity/project_id.h:11 GenerateProjectIdV4()（勿再写"无生成入口"）。
    动作：在 config 层新增 SaveProjectManifest(const Project&) / WriteProjectManifestAtomic，
          只负责 .ductproj v1 格式写出 + 字段/路径校验 + 原子替换。要求 Project.id 非空（校验，
          不在此生成）。严禁 path hash 当 project 身份。**writer 不生成 ProjectId、不创建 scene、
          不创建 layout、不生成模板目录树**——ProjectId 铸造与模板生成是 P1b 职责，Core 只拥有 manifest contract。
    门槛：新增 duct_test_project_config 覆盖 save→load round-trip + id 非空校验（传 Null id 返回 Err）+ 原子替换。
    blocks: P1b、E6.4。

P1b Editor Project Template Service（duct_editor_project / tool 层）
    动作：新增 CreateProjectFromTemplate(desc) -> Result<config::Project>：调 GenerateProjectIdV4()
          铸造 ProjectId、构造 config::Project、生成目录树 / 默认 scene / engine.toml /
          .duct/editor/default_layout.ini，最后调 P1a 的 SaveProjectManifest 写出 .ductproj。
          Project manager UI / templates / recent projects 归属 editor/tools 层，不下沉到 Core。
    门槛：新增 duct_test_editor_project 覆盖 create-from-template→load round-trip + 目录结构断言 + ProjectId 非空。

P2  editor_widgets / editor_ui / editor_framework re-layering 迁移
    现状：engine/ui/editor_ui/CMakeLists.txt 当前 PUBLIC 依赖 duct_editor_widgets，
          即现状方向是 editor_ui -> editor_widgets。editor_widgets 当前几乎为空（21 LOC 占位）。
          duct_editor_widgets 当前 PUBLIC 依赖 duct_imgui_backend。
    冲突：§4 / §20.3 想要 editor_widgets -> editor_framework -> editor_ui（反向）。
          若直接按新方向连边而不先解掉旧边，会与现存 editor_ui -> editor_widgets 形成环。
    隐藏耦合（必须一并处理）：ViewportPanel 当前在 editor_framework，其 public header
          engine/ui/editor_framework/viewport_panel.h 直接 #include
          engine/ui/imgui_backend/imgui_texture_registry.h，且 Draw(imgui_backend::UiTextureId)
          直接暴露 backend 类型。但 duct_editor_framework 的 CMake 并不直接依赖 duct_imgui_backend，
          是靠旧 transitive path（editor_ui -> editor_widgets -> imgui_backend）间接拿到的。
          一旦 P2 删掉旧边，这个 transitive 依赖断裂，framework 会编译失败。
    动作：这是一次显式的依赖方向翻转迁移，不是现状描述。分两步：
          (a) ViewportPanel 的 backend 类型解耦 —— 推荐方案 B：在 editor_framework 定义 opaque
              EditorTextureId（editor 抽象），Draw 改吃 EditorTextureId，由 editor_app/imgui_backend
              在边界处把 imgui_backend::UiTextureId 转成 EditorTextureId。framework 不再 include
              imgui_backend header。（备选方案 A：把 ViewportPanel 整体移到 editor_widgets。
              不取方案 C「让 framework 显式依赖 imgui_backend」——会把 backend 类型焊进 framework。）
          (b) 再处理 property widget 等归属、搬运、删旧边 editor_ui->editor_widgets、连新边。
          每步跑 archmap check 确认无反向依赖、无环。
    ImGui 本体 vs duct_imgui_backend（必须区分）：解掉 backend **类型**耦合后，ViewportPanel.cpp
          仍直接调 ImGui::Begin/Image/IsItemHovered/End（viewport_panel.cpp:21-37）。所以 framework
          仍需 imgui **本体**，这与依赖 duct_imgui_backend **target** 是两回事：
            允许：editor_framework PRIVATE 依赖 imgui（仅画 immediate UI）；
                  editor_widgets 按需依赖 imgui；
                  editor_app / imgui_backend 负责 backend texture id 转换。
            禁止：editor_framework include duct_imgui_backend header；
                  editor_framework 暴露 imgui_backend::* 类型；
                  editor_framework 依赖 duct_imgui_backend target。
          （若要让 framework 完全摆脱 imgui 本体，则走方案 A 把 ViewportPanel 移到 editor_widgets。）
    门槛：archmap check + archmap generate + archmap check --generated 全绿；
          git diff --check 无问题；editor_ui 仍不依赖 ECS/Scene；
          editor_framework 不 include imgui_backend header、不依赖 duct_imgui_backend target（可 PRIVATE 依赖 imgui 本体）。

P3  Selection 多选化 + 用 SceneEntityId 寻址
    现状：engine/ui/editor_framework/edit_context.h:17
          EditorSelection { ecs::EntityHandle selected; } —— 单实体、frame-local runtime handle。
    冲突：§11 / §15 的 transaction / gizmo 建在单选上；E6 自称"脊柱"却无法承载多选编辑。
          注意：UI 状态持有 EntityHandle 本身没错（它是 frame-local），错在不是多选形状。
    动作：把 EditorSelection 扩成多实体形状（primary + set），并补 EntityHandle->SceneEntityId
          解析点。解析机制已存在且无需新建：scene_world.h:43 GetSceneId、:45 FindBySceneId 双向齐全，
          inspector_panel.cpp:126-130 已是"命令存 SceneEntityId 不存 EntityHandle"的正确范式，直接复用。
    门槛：duct_test_editor_framework 覆盖多选 add/remove/primary 解析 + SceneEntityId 往返。

P4  Gizmo transform API 串入父世界矩阵
    现状：世界矩阵数据源已存在 —— scene::LocalToWorld 组件由 ComputeWorldTransforms 计算
          （compute_world_transforms.cpp:100 worldMatrix = parentWorld * local）。
          注意两个不同的 Transform 类型（勿混淆）：
            - scene::Transform 是 scene component 的本地 TRS，定义在 engine/scene/components/transform.h，带 DUCT_REFLECT()。
            - math::Transform 是 core math 层的高层 TRS helper，定义在 engine/core/math/transform.h，带 ToMat4()/TryFromMat4()。
          math::float4x4 已有 TRS() 合成与 TryDecompose() 分解，可复用，但 gizmo API 的输入输出用 scene::Transform。
    冲突：§15.5 的 ComposeTransformMatrix(Transform) / DecomposeTransformMatrix(matrix)
          只吃单个本地 Transform，没有父矩阵参数。gizmo 在世界空间编辑后按此签名直接 decompose
          成 local 写回，带父实体会算错。数据通路在，但 API 形状会绕开它。
    动作：把 §15.5 的 API 改成显式接收 parentWorld（见 §15.5 修订），world->local 反算后再写 scene::Transform。
          读取 parent LocalToWorld 前必须确保当前帧 world transform 已更新，不得用 stale LocalToWorld（见 §15.5 新鲜度规则）。
    门槛：duct_test_editor_tools 覆盖"带父实体 gizmo 世界编辑 -> 写回 local TRS"等值断言，
          以及"父变换同帧修改后编辑 child，world->local 写回正确"。
```

P0–P4 的实现顺序见 §25。功能面（E6.1–E6.9）不得在其依赖的前置项落地前合入。

## 3.1 E6 范围内

```text
E6.0 UI Vendor Stack Audit
E6.1 Duct ImGui Theme
E6.2 EditorHost + Editor Service Container
E6.3 Workspace / Panel / Menu / Command Registry
E6.4 ProjectSession + SceneDocument v0
E6.5 EditorInputSystem + Action Map
E6.6 ViewportNavigationTool
E6.7 ViewportOverlay Grid
E6.8 ImGuizmo Adapter + Transform Tools
E6.9 Future UI Panel Stubs
E6.10 Docs + Tests + Verification
```

## 3.2 E6 后续批次范围

```text
ImGui Multi-Viewport / Detached OS Window
Platform multi-window foundation
完整 Asset Browser
Asset Thumbnail Cache
Material Editor
Blueprint Editor
Animation Editor
Sequencer
Profiler UI
Render Graph Viewer
Prefab 编辑
多 Scene tabs
Play Mode / Edit Mode 双世界切换
Mouse Picking
Selection Outline
Drag & Drop Asset Reference
Hot Reload
Project-level import/cook UI
```

E6 只做这些系统的接口和稳定挂点。

---

# 4. 总体分层设计

目标 Editor 栈：

```text
L0 platform
  Window / input / cursor / DPI / future multi-window

L1 imgui_backend
  ImGui context / platform input / font atlas / texture registry / RHI renderer

L2 imgui_theme
  设计 token / colors / spacing / typography / icons / theme presets

L3 editor_framework
  Selection / command stack / document interfaces / panel registry / menu registry /
  command registry / layout manager / input action map / editor context

L4 editor_widgets
  ImGuizmo adapter / ImViewGizmo adapter / property widgets / toolbar widgets /
  plot adapter / graph adapter / sequencer adapter / search bar / asset field

L5 editor_tools
  Select / Translate / Rotate / Scale / Viewport Navigation / Placement / Paint tools

L6 editor_app
  Application wiring / render path composition / project bootstrap / service ownership
```

依赖方向：

> 迁移注记（2026-06-23 核实）：下面是**目标**依赖图，不是现状。当前真实方向（来自各
> `CMakeLists.txt`）是 `imgui_backend -> editor_widgets -> editor_ui -> editor_framework
> -> editor_panels -> editor_app`，即 **`editor_ui` 当前 PUBLIC 依赖 `editor_widgets`**。
> 目标图把这条边**反转**成 `editor_widgets -> editor_ui`（widgets 在 ui 之上）。
> 因为现存 `editor_widgets` 几乎为空（21 LOC 占位），这还不是已存在的环；但若直接按目标方向连边
> 而不先解掉旧边 `editor_ui -> editor_widgets`，就会形成 `editor_widgets <-> editor_ui` 环。
> 因此这是 §3.0 的 **P2 显式 re-layering 迁移**：先定 property widget 等归属、搬运、删旧边、连新边，
> 每步 `archmap check` 确认无反向依赖、无环。

```text
目标（P2 迁移完成后）：
editor_app
  -> editor_tools
  -> editor_widgets
  -> editor_framework
  -> editor_ui
  -> imgui_theme
  -> imgui_backend
  -> lower engine layers
```

第三方 UI 库只允许进入 adapter：

```text
ImGuizmo       -> duct_editor_widgets
ImViewGizmo    -> duct_editor_widgets
ImPlot         -> duct_editor_widgets 或 future duct_debugging_ui
imnodes        -> future duct_editor_graph
ImSequencer    -> future duct_editor_timeline
ImThemes       -> duct_imgui_theme 的参考 / 生成来源
Icon fonts     -> duct_imgui_theme / imgui font atlas
```

---

# 5. E6.0 — UI Vendor Stack Audit

## 5.1 目的

在写功能前，先把所有 ImGui 生态套件做一次正式盘点，形成 UI Vendor Matrix。这样后续不会出现第三方头文件乱飞、license 漏管、CMake target 混乱、第三方库决定 Duct 数据模型的问题。

## 5.2 需要盘点的套件

> 范围注记（2026-06-23）：full audit（pin version/commit、license、CMake target、include boundary、
> verification test）**只对 E6 真正集成的 vendor 做**。E6 实际触碰的只有：Dear ImGui（已集成）、
> FreeType（已集成）、ImGuizmo（E6.8）、ImViewGizmo（E6.8 draw-only seam）、icon font（E6.1）。
> imnodes / ImSequencer / ImPlot / GraphEditor 按本计划自己的路线图要到 E11–E14 才集成
> （见 §26）。现在就 pin 它们的版本/commit、做 license 审计，几个月后必然过期、要重做——
> vendor 审计应在**集成那一刻**做，不是现在占坑。因此把它们降为"未来边界登记"，只记
> owner module + 用途，不做 full audit。

E6 full audit（本批次集成，必须完整填 §5.3 全部字段）：

```text
Dear ImGui Docking      （已集成，复核 boundary）
FreeType                （已集成，复核 boundary）
ImGuizmo                （E6.8 集成）
ImViewGizmo             （E6.8 draw-only seam）
FontAwesome / Lucide Icons （E6.1 icon font）
```

未来边界登记（不在 E6 做 full audit，仅登记 owner + 用途，集成时再审）：

```text
ImPlot          -> 未来 duct_editor_widgets / duct_debugging_ui（E14）
imnodes         -> 未来 duct_editor_graph（E11）
ImSequencer     -> 未来 duct_editor_timeline（E13）
GraphEditor     -> 未来 duct_editor_graph 参考（E11）
ImThemes        -> duct_imgui_theme 的离线参考/生成来源（非运行时依赖）
File dialog 候选 -> 未来 Asset Browser / Open / SaveAs 批次（E8）
Custom Duct Widgets -> duct_editor_widgets（随用随加）
```

## 5.3 Vendor Matrix 字段

每个套件需要记录：

```text
Name
Purpose
Source
Pinned version / commit
License
Integration mode
CMake target
Public include boundary
Owning Duct module
Runtime dependency allowed
Persistent data ownership
Replacement strategy
Known limitations
Verification test
```

## 5.4 初版矩阵

```text
Dear ImGui
  Purpose: immediate-mode editor UI
  Owner: duct_imgui_backend
  Integration: vcpkg
  Used by: all editor UI

FreeType
  Purpose: font rasterization
  Owner: duct_imgui_backend
  Integration: vcpkg feature
  Used by: font atlas

ImGuizmo
  Purpose: transform gizmo
  Owner: duct_editor_widgets
  Integration: vendor/package audit
  Used by: Translate/Rotate/Scale tools

ImViewGizmo
  Purpose: viewport orientation widget
  Owner: duct_editor_widgets
  Integration: vendor audit
  Used by: viewport overlay

ImPlot
  Purpose: plotting/debug/profiler graphs
  Owner: duct_editor_widgets or future duct_debugging_ui
  Integration: vendor audit
  Used by: profiler/debug panels

imnodes
  Purpose: node graph UI
  Owner: future duct_editor_graph
  Integration: vendor audit
  Used by: material/blueprint/behavior graph

ImSequencer
  Purpose: timeline/sequencer
  Owner: future duct_editor_timeline
  Integration: vendor audit
  Used by: animation/cinematic/timeline tools

GraphEditor
  Purpose: graph editor reference or alternate graph canvas
  Owner: future duct_editor_graph
  Integration: audit/reference
  Used by: graph editor planning

ImThemes
  Purpose: theme authoring/reference
  Owner: duct_imgui_theme
  Integration: external generator/reference
  Used by: generated Duct theme code

FontAwesome / Lucide
  Purpose: icon font
  Owner: duct_imgui_theme / font atlas
  Integration: vendor/package audit
  Used by: toolbar/panels/asset browser
```

## 5.5 强制规则

```text
第三方 UI 头文件只出现在 owner adapter 模块。
第三方 UI 库只负责绘制和交互。
Duct 自己负责 identity / document / command / undo / serialization / project ownership。
第三方 UI 库不得决定持久化格式。
第三方 UI 库不得决定 AssetId / SceneEntityId / GraphNodeId / DocumentId。
每个 vendor adapter 至少有编译测试或 smoke test。
vendor 更新必须独立 review。
```

## 5.6 验收标准

```text
所有候选 UI 套件都有 owner module。
所有第三方头文件都有 include boundary。
ImGuizmo 集成方式明确。
Theme 来源策略明确。
Icon font 策略明确。
ImPlot / imnodes / Sequencer 的未来边界已预留。
```

---

# 6. E6.1 — Duct ImGui Theme

## 6.1 目的

新增 `duct_imgui_theme`，把 Editor 视觉系统正式模块化。主题不散落在各个 panel 里，而是变成 Duct 的 design token 系统。

## 6.2 主题名称

```text
Duct Industrial Graphite
```

## 6.3 美学方向

```text
Graphite black
Dark gray panels
Muted industrial contrast
Orange / amber accent
Low-glare editor surface
Precise technical borders
Source 2-like tool seriousness
Readable hierarchy
Compact professional layout
```

## 6.4 新模块

```text
engine/ui/imgui_theme/
  CMakeLists.txt
  imgui_theme.h
  imgui_theme.cpp
  imgui_theme_tokens.h
  imgui_theme_colors.h
```

命名空间：

```cpp
duct::imgui_theme
```

## 6.5 API 草案

```cpp
namespace duct::imgui_theme {

enum class EditorThemeId {
    DuctIndustrialGraphite,
};

struct EditorThemeDesc {
    EditorThemeId id = EditorThemeId::DuctIndustrialGraphite;
    float dpiScale = 1.0f;
    bool enableCompactSpacing = true;
};

[[nodiscard]] auto ApplyEditorTheme(const EditorThemeDesc& desc) -> Result<void>;

} // namespace duct::imgui_theme
```

## 6.5.1 Token 数据模型（data-driven，不是 hardcode switch）

> 工业级注记（2026-06-23）：§6.6–§6.7 只声明了 role **枚举**，缺 `role -> value` 的**数据表**。
> 工业 theming 是数据驱动的 token 集（可序列化、可换肤、未来可加用户主题），不是 `.cpp` 里一个
> 写死的 `switch(role)`。下面补出 token 表的数据结构：`ApplyEditorTheme` 的职责是
> "取源 token -> 解析成运行时 token -> 写入 `ImGuiStyle` / 注册到 theme runtime 供 grid/gizmo 读取"，
> 而内置主题只是**填一张源 token 表的工厂函数**，不是散落的硬编码。

```cpp
namespace duct::imgui_theme {

// 两层 token，必须分开（M4 修订）：
// 源 token 可序列化、可作者编辑；运行时 token 含已解析的 font/atlas 句柄，绑定 ImGui context 生命周期，
// 不可持久化。把两者混成一个结构，又声称"POD 可序列化"，与持有 font 句柄自相矛盾。

// 源 token：纯数据，可序列化，未来用户主题 = 反序列化这一层。
struct EditorThemeSourceTokens {
    std::array<math::float4, kEditorColorRoleCount>   colors{};   // EditorColorRole -> RGBA
    std::array<float,        kEditorSpacingRoleCount> spacing{};  // EditorSpacingRole -> px
    std::array<char32_t,     kEditorIconRoleCount>    icons{};    // EditorIconRole -> 码点
    // 字体按 role 记录 family/style/size 名称（字符串/标量），不含运行时句柄。
    std::array<EditorFontSpec, kEditorFontRoleCount>  fonts{};

    float rounding = 0.0F;
    float borderSize = 1.0F;
    float disabledAlpha = 0.5F;
};

// 运行时 token：apply 时由源 token + 已构建的 font atlas 解析得到，含 ImFont* / 图标字体绑定。
// 只在 ImGui context / font atlas 生命周期内有效，禁止持久化。
struct EditorThemeRuntimeTokens {
    std::array<math::float4, kEditorColorRoleCount>   colors{};
    std::array<float,        kEditorSpacingRoleCount> spacing{};
    std::array<EditorFontBinding, kEditorFontRoleCount> fonts{};  // 已解析的 ImFont* / atlas 句柄
    std::array<char32_t,     kEditorIconRoleCount>    icons{};
    float rounding = 0.0F;
    float borderSize = 1.0F;
    float disabledAlpha = 0.5F;
};

// 查表访问器：grid / gizmo / widget 统一走运行时 token，禁止 panel 自己写常量。
[[nodiscard]] auto Color(const EditorThemeRuntimeTokens& t, EditorColorRole role) -> math::float4;
[[nodiscard]] auto Spacing(const EditorThemeRuntimeTokens& t, EditorSpacingRole role) -> float;

// 内置主题 = 填一张源 token 表的工厂（纯数据，不碰 atlas）。
[[nodiscard]] auto MakeDuctIndustrialGraphiteSource() -> EditorThemeSourceTokens;

// font 解析器：把源 token 的 EditorFontSpec（family/style/size 名称）解析成运行时 EditorFontBinding
// （ImFont* / atlas 句柄）。由 imgui_backend / font atlas owner 实现并在边界传入。
class IEditorFontResolver {
public:
    virtual ~IEditorFontResolver() = default;
    [[nodiscard]] virtual auto ResolveFont(const EditorFontSpec& spec)
        -> Result<EditorFontBinding> = 0;
};

// 解析：源 token + font resolver -> 运行时 token；dpiScale 在此乘进 spacing/font。
// 必须显式传 resolver —— src + dpiScale 单独造不出 ImFont*/atlas 句柄。
[[nodiscard]] auto ResolveThemeTokens(const EditorThemeSourceTokens& src,
                                      IEditorFontResolver& fonts,
                                      float dpiScale)
    -> Result<EditorThemeRuntimeTokens>;

} // namespace duct::imgui_theme
```

每个 role 枚举都要有一个对应的 `kEditor<Role>Count` 末尾哨兵，保证表长与枚举同步。
E6 内置主题可以只实现源 token 工厂 + 解析；用户自定义主题（反序列化源 token）是后续。
font binding 是运行时数据，不进序列化层。

## 6.6 Color Role

```cpp
enum class EditorColorRole {
    WindowBg,
    PanelBg,
    PanelBgAlt,
    PopupBg,

    Header,
    HeaderHovered,
    HeaderActive,

    Tab,
    TabHovered,
    TabActive,

    Border,
    BorderStrong,

    TextPrimary,
    TextSecondary,
    TextDisabled,

    Accent,
    AccentHovered,
    AccentActive,

    Warning,
    Error,
    Success,

    ViewportBg,
    GridMinor,
    GridMajor,

    GizmoX,
    GizmoY,
    GizmoZ,

    SelectionOutline,
};
```

## 6.7 Spacing / Font / Icon Role

```cpp
enum class EditorSpacingRole {
    PanelPadding,
    ItemSpacing,
    ToolbarPadding,
    InspectorRowHeight,
    DockTabPadding,
};

enum class EditorFontRole {
    Ui,
    Mono,
    Small,
    Icon,
};

enum class EditorIconRole {
    Save,
    Open,
    Search,
    Settings,
    Play,
    Pause,
    Stop,
    Translate,
    Rotate,
    Scale,
    Asset,
    Scene,
    Warning,
    Error,
};
```

## 6.8 Theme 控制范围

```text
ImGuiStyle colors
Window padding
Frame padding
Item spacing
Scrollbar size
Grab size
Docking tab style
Rounding
Border size
Disabled alpha
Toolbar height
Status bar height
Font scale
Icon font mapping
Grid color
Gizmo color
Selection outline color
```

## 6.9 初始化位置

目标初始化顺序：

```text
Create ImGui context
Apply Duct editor theme
Configure fonts and icon ranges
Initialize platform input
Build font atlas
Initialize texture registry
Initialize renderer
```

## 6.10 规则

```text
Panel 不散写独立配色。
Widget 使用 theme role。
Viewport grid / gizmo 使用 theme role。
主题加载失败返回 Err。
恢复默认主题必须产生可见 diagnostic。
E6 只内置 DuctIndustrialGraphite。
后续可支持用户主题配置。
```

## 6.11 验收标准

```text
Editor 启动后呈现统一 Duct 主题。
Dock tab / window / header / button / slider / popup 风格统一。
Viewport grid 和 gizmo 能读取 theme role。
Theme apply 失败显式返回 Err。
```

---

# 7. E6.2 — EditorHost + Editor Service Container

## 7.1 目的

把 Editor 内部状态从 `EditorRenderPath` 中抽离出来。`EditorRenderPath` 继续作为 Application RenderPath 边界，`EditorHost` 成为 Editor 服务容器。

## 7.2 目标 ownership

```text
EditorRenderPath
  owns:
    ScenePreviewRenderPath
    ImGuiBackend
    EditorHost
    viewport texture registration resources

EditorHost
  owns:
    EditorWorkspace
    EditorProjectSession
    EditorDocumentRegistry
    EditorPanelRegistry
    EditorMenuRegistry
    EditorCommandRegistry
    EditorInputSystem
    EditorToolManager
    EditorThemeRuntime
    EditorReflectionContext
    EditContext bridge
```

## 7.3 API 草案

```cpp
class EditorHost {
public:
    EditorHost() noexcept;
    ~EditorHost();

    EditorHost(const EditorHost&) = delete;
    auto operator=(const EditorHost&) -> EditorHost& = delete;

    [[nodiscard]] auto Initialize(app::EngineContext& engine,
                                  const EditorHostDesc& desc) -> Result<void>;

    [[nodiscard]] auto BeginEditorFrame(app::EngineContext& engine,
                                        const EditorFrameDesc& frame) -> Result<void>;

    [[nodiscard]] auto Draw(app::EngineContext& engine,
                            EditorDrawContext& drawContext) -> Result<void>;

    [[nodiscard]] auto EndEditorFrame(app::EngineContext& engine) -> Result<void>;

    [[nodiscard]] auto HandleEvent(app::EngineContext& engine,
                                   const platform::Event& event)
        -> Result<app::EventRouteResult>;

    void Shutdown(app::EngineContext& engine) noexcept;
};
```

## 7.4 EditorServices

避免全局单例。每帧传入 borrowed services：

```cpp
struct EditorServices {
    EditorProjectSession* projectSession = nullptr;
    EditorDocumentRegistry* documents = nullptr;
    EditorPanelRegistry* panels = nullptr;
    EditorMenuRegistry* menus = nullptr;
    EditorCommandRegistry* commands = nullptr;
    EditorInputSystem* input = nullptr;
    EditorToolManager* tools = nullptr;
    EditorThemeRuntime* theme = nullptr;
    editor_framework::EditorReflectionContext* reflection = nullptr;
    editor_framework::EditContext* editContext = nullptr;
};
```

## 7.5 生命周期

```text
EditorRenderPath::Create
  create ScenePreviewRenderPath
  create ImGuiBackend object
  create EditorHost object
  initialize EditorHost non-GPU services

First Tick
  initialize ImGuiBackend
  apply theme
  begin ImGui frame
  EditorHost BeginFrame
  EditorHost Draw
  end ImGui frame

BuildFrameGraph
  scene passes
  editor swapchain pass
  ImGui render

Shutdown
  EditorHost shutdown
  ImGui shutdown
  viewport sampler destroy
  scene preview shutdown
```

## 7.6 规则

```text
EditorHost 不拥有 EngineContext。
EditorHost 不缓存短生命周期 borrowed pointer。
EditorHost deterministic shutdown。
初始化失败返回 Result Err。
EditorHost 不吞掉缺失服务。
EditorRenderPath 不继续扩展成 feature container。
```

## 7.7 验收标准

```text
Editor 行为保持现有等价。
EditorRenderPath 明显瘦身。
EditorHost owns editor services。
没有缓存失效 EngineContext pointer。
Shutdown 顺序明确。
```

---

# 8. E6.3 — Workspace / Panel / Menu / Command Registry

## 8.1 目的

把 panel、菜单、命令注册化。未来任何 editor 模块都通过 registry 扩展 editor，而不是修改主循环。

## 8.2 Panel Registry

> 身份模型注记（2026-06-23 核实）：`core::StableId64` 在代码中**不存在**；
> `engine/core/identity/` 全部是 `TypedGuid<Tag>`（128-bit GUID）。但 panel / menu / command / action
> 都是**进程内注册项**，编译期已知，从不跨磁盘持久化——给它们套 GUID 或 path hash 都是过度设计，
> 也违反"不要用 runtime/临时约定冒充持久身份"。正确形状是**稳定字符串名 + 进程内 interned handle**：
> 字符串名（如 `"duct.viewport"`）是稳定契约，handle 是注册时换取的轻量不透明值，仅在本进程有效。
> 持久身份（asset / scene entity）才用既有 `core::AssetId` / `core::SceneEntityId`。

```cpp
// 进程内 interned handle：注册时由 registry 铸造，仅本进程有效，不序列化。
// 底层可以是注册序号或 name 的 FNV-1a（engine/core/hash/stable_type_hash.h 已有 FNV-1a），
// 但对外只当不透明 handle 用，禁止持久化、禁止跨进程比较。
struct EditorPanelId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorPanelId&) const = default;
};

enum class EditorDockSlot {
    Center,
    Left,
    Right,
    Bottom,
    Floating,
};

struct EditorPanelDesc {
    std::string_view stableName;     // "duct.viewport" —— 稳定契约，持久层唯一允许引用的标识
    std::string_view displayTitle;   // "Viewport" —— 可随语言/版本变化
    EditorDockSlot defaultDockSlot;
    bool openByDefault = true;
};

class IEditorPanel {
public:
    virtual ~IEditorPanel() = default;
    // 返回 panel-owned、长生命周期的 desc（desc 里的 string_view 须指向 panel 自身的静态/长存字面量）。
    virtual auto Desc() const noexcept -> const EditorPanelDesc& = 0;
    virtual auto Draw(EditorPanelContext& ctx) -> Result<void> = 0;
};

class EditorPanelRegistry {
public:
    // 注册返回进程内 handle；stableName 重复注册返回 Err，不静默覆盖。
    // lifetime 契约：Register 必须把 stableName / displayTitle / defaultDockSlot / openByDefault
    // 拷贝进 registry-owned record；registry 不得保存 panel desc 的 string_view（只作注册输入）。
    // 之后所有查询走 registry-owned record。
    [[nodiscard]] auto Register(std::unique_ptr<IEditorPanel> panel) -> Result<EditorPanelId>;
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorPanelId>;
};
```

## 8.3 稳定 ImGui Label

```text
Viewport###duct.viewport
Hierarchy###duct.hierarchy
Inspector###duct.inspector
Project###duct.project
Console###duct.console
Content Browser###duct.content_browser
Profiler###duct.profiler
Graph###duct.graph
Sequencer###duct.sequencer
```

显示名可以变化，`###` 后的 stable ID 不变。

## 8.4 Menu Registry

```cpp
struct EditorMenuItemDesc {
    EditorCommandId command;
    std::string_view path;       // "File/Save"
    std::string_view label;      // "Save"
    std::string_view shortcut;   // "Ctrl+S"
    std::uint32_t order = 0;
};

class EditorMenuRegistry {
public:
    [[nodiscard]] auto RegisterMenuItem(EditorMenuItemDesc desc) -> Result<void>;
    [[nodiscard]] auto DrawMainMenu(EditorMenuContext& ctx) -> Result<void>;
};
```

## 8.5 Command Registry

> 同 §8.2：`EditorCommandId` 用进程内 interned handle + 稳定字符串名，不用 `core::StableId64`（不存在）。
> `defaultAction` 也改为稳定字符串名引用（见 §12 actions 注册化），不引用闭合 enum。

```cpp
struct EditorCommandId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorCommandId&) const = default;
};

struct EditorCommandDesc {
    std::string_view stableName;          // "duct.file.save"
    std::string_view displayName;         // "Save"
    std::string_view defaultActionName;   // "duct.action.save"（见 §12，actions 注册化）
};

class EditorCommandRegistry {
public:
    [[nodiscard]] auto Register(EditorCommandDesc desc,
                                std::unique_ptr<IEditorCommandHandler> handler)
        -> Result<EditorCommandId>;

    // 命名区分（见 §11.0）：EditorCommandInvokeContext 是"命令调用上下文"，
    // 给 command handler 用，持有 active document / services / selection 等；
    // 它不同于 IEditorCommandContext（文档 mutation 上下文，给 IEditorCommand::Apply/Revert 用）。
    [[nodiscard]] auto Execute(EditorCommandId id,
                               EditorCommandInvokeContext& ctx) -> Result<void>;
};
```

## 8.6 E6 内置 Panel

```text
duct.viewport
duct.hierarchy
duct.inspector
duct.project
duct.console
duct.status_bar
duct.content_browser_stub
duct.profiler_stub
duct.graph_stub
duct.sequencer_stub
```

## 8.7 E6 内置 Command

```text
duct.file.save
duct.file.open_project
duct.file.new_project
duct.edit.undo
duct.edit.redo
duct.view.reset_layout
duct.view.focus_viewport
duct.tool.select
duct.tool.translate
duct.tool.rotate
duct.tool.scale
duct.viewport.focus_selection
```

## 8.8 验收标准

```text
Viewport / Hierarchy / Inspector 通过 registry 绘制。
Project / Console / Stub panels 可注册。
File Save / Edit Undo / Edit Redo 通过 command registry 执行。
Layout reset 可用。
所有 panel 使用稳定 ID。
```

---

# 9. Editor Layout Manager

## 9.1 目的

提供稳定、可持久化、可恢复的 Editor layout 行为。

## 9.2 Layout 路径

```text
Built-in layout:
  compiled default layout

Project-recommended layout:
  <ProjectRoot>/.duct/editor/default_layout.ini

User project layout:
  <UserConfig>/Duct/Editor/projects/<ProjectId>/layout.ini

Global user layout:
  <UserConfig>/Duct/Editor/layout.ini
```

## 9.3 优先级

```text
User project layout
Project-recommended layout
Global user layout
Built-in default layout
```

失败时要显式 diagnostic。允许继续尝试低优先级 layout，但必须记录恢复动作。

## 9.4 API

```cpp
class EditorLayoutManager {
public:
    [[nodiscard]] auto Load(EditorLayoutLoadDesc desc) -> Result<EditorLayoutLoadReport>;
    [[nodiscard]] auto Save(EditorLayoutSaveDesc desc) -> Result<void>;
    [[nodiscard]] auto ResetToBuiltInDefault() -> Result<void>;
    [[nodiscard]] auto ApplyDockBuilderLayout(const EditorPanelRegistry& panels) -> Result<void>;
};
```

## 9.5 默认布局

```text
┌──────────────────────────────────────────────────────────────────────────┐
│ Main Menu                                                                │
├───────────────┬──────────────────────────────────────────┬───────────────┤
│ Hierarchy     │ Viewport                                 │ Inspector     │
│ Project       │                                          │               │
├───────────────┴──────────────────────────────────────────┴───────────────┤
│ Content Browser / Console / Profiler / Graph / Sequencer                 │
└──────────────────────────────────────────────────────────────────────────┘
```

## 9.6 E6 策略

```text
启用 Docking。
继续关闭 ImGui Multi-Viewport。
允许主窗口内 floating dock panel。
Detached OS window 进入后续 Platform Multi-Window 批次。
Layout reset 放入 View 菜单。
Layout 错误显示到 Console / Status Bar。
```

## 9.7 Dock 状态归属（必须明确，否则两套布局打架）

> 一致性注记（2026-06-23）：§9.2 用 ImGui 的 `.ini` blob 持久化布局，§9.4/§9.5 又用程序化
> DockBuilder 构建默认布局。ImGui 默认会自动读写 `imgui.ini` 并在加载时**覆盖** DockBuilder 的结果，
> 除非显式接管。不写清归属，"reset layout"和"持久化用户布局"会互相打架。E6 必须钉死单一所有者：

```text
关闭 ImGui 自动 .ini：io.IniFilename = nullptr。
  ImGui 不再自行读写磁盘；dock 状态的加载/保存时机由 EditorLayoutManager 全权控制。

加载顺序（EditorLayoutManager 拥有，对应 §9.3 优先级）：
  若存在用户布局 .ini -> 用 ImGui::LoadIniSettingsFromMemory 注入。
  否则 -> 跑 DockBuilder 程序化默认布局（§9.5）。
  DockBuilder 只在"无已存用户布局"或"显式 reset"时运行，绝不每帧重建。

保存：
  EditorLayoutManager 在退出 / 显式 Save 时用 ImGui::SaveIniSettingsToMemory 取出，
  写到 §9.2 对应路径（原子写）。

reset：
  duct.view.reset_layout -> 丢弃当前 dock 状态 -> 重跑 DockBuilder 默认布局。
```

这样 dock 状态的唯一所有者是 `EditorLayoutManager`，ImGui 只当渲染/序列化引擎用，不私自落盘。

---

# 10. E6.4 — ProjectSession + SceneDocument v0

## 10.1 目的

把项目会话和当前 defaultScene 保存流程升级为可扩展模型，为多场景、多资源文档做准备。

## 10.2 EditorProjectSession

> 复用注记（2026-06-23 核实）：`engine/core/config/project_config.h:12` 的 `duct::config::Project`
> 已经拥有 `id / name / projectPath / projectRoot / contentRoot / defaultScene / engineConfigPath`。
> Session **不得**把这 7 个字段拍平再声明一份——两份 project 路径数据必然漂移。
> Session 应当**持有** `config::Project`（项目权威数据，由 P1b 的 CreateProjectFromTemplate 或既有
> LoadProject 产出），在其上**只追加 editor-only 的用户态路径**（layout / keymap / recent，属于本机偏好，不是项目数据）。

```cpp
struct EditorProjectSession {
    // 项目权威数据快照：session 拥有完整 config::Project value，不拆字段复制。
    // 用 optional 让"是否有项目"由 presence 单一事实源决定，去掉冗余的 hasProject bool。
    // 注：EngineContext::project 仍是 app-owned borrowed pointer；session 初始化时拷贝一份完整
    // config::Project value，生命周期清晰，不与 app 共享可变状态。
    std::optional<config::Project> project;

    // editor-only 用户态路径（本机偏好，见 §21；不进项目仓库，不影响 scene/resource 身份）。
    std::filesystem::path userProjectConfigDir;
    std::filesystem::path userLayoutPath;
    std::filesystem::path userKeymapPath;
    std::filesystem::path recentProjectsPath;

    [[nodiscard]] auto HasProject() const noexcept -> bool { return project.has_value(); }

    // 便捷访问器转发到 project（调用方需先 HasProject）。
    [[nodiscard]] auto ProjectId() const noexcept -> core::ProjectId {
        return project ? project->id : core::ProjectId::Null();
    }
};
```

无项目启动时 `project == std::nullopt`、`HasProject() == false`，Save 不可用且显式失败——
与现有 `EditorRenderPath` 无项目行为一致。

## 10.3 Project Launcher

E6 支持：

```text
Open Existing Project
Create New Project
Recent Projects
Open Last Project seam
```

## 10.4 Create Project Template

创建项目时生成：

```text
<ProjectName>/
  <ProjectName>.ductproj
  Content/
    Scenes/
      Main.ductscene
  Config/
    engine.toml
  .duct/
    editor/
      default_layout.ini
```

## 10.5 Project Panel

显示：

```text
Project name
ProjectId
Project file
Project root
Content root
Default scene
Engine config
Scene save state
Layout path
Keymap path
```

## 10.6 Document Model

> 身份注记（2026-06-23）：`EditorDocumentId` **不能是每次会话随机铸造的 `core::Guid`**。
> §21 的 `session.json` 要"记住上次开了哪些文档"，随机 Guid 每次启动都变，无法持久映射回文档，
> 恢复会失效。文档身份必须从其**稳定来源**派生：对应资产的 `core::AssetId`（已存在，
> `engine/core/identity/asset_id.h`），或经 project content root 解析的规范化源路径。
> 进程内可再用一个 interned handle 做快速比较，但持久层只认 AssetId / 源路径。

```cpp
// 持久文档身份：派生自来源，不随机生成。
// Scene/Material/Prefab 等有资产的文档用 AssetId；尚未落盘的新文档用临时进程内 handle，
// 首次 Save 落盘后绑定到真实 AssetId。
struct EditorDocumentId {
    EditorDocumentType type = EditorDocumentType::Scene;

    // 已落盘且已进 asset database 的文档身份。
    core::AssetId asset = core::AssetId::Null();

    // 项目内容根下的规范化相对路径，如 "Scenes/Main.ductscene"。只允许 project-relative，
    // 不允许 absolute path。这是 E6 阶段的现实需要：default scene 当前以 project-relative
    // path 存在（config::Project::defaultScene，project_config.h:18；editor_scene_binding.cpp:104
    // 把它拼进 /project/），编辑器侧尚无 scene 的 AssetId 接线，session 恢复只能靠相对路径 key。
    std::string projectRelativeSourcePath;

    // 未落盘的新文档：进程内临时身份，首次 Save 后绑定到真实 asset/path。
    std::uint64_t transientHandle = 0;

    // 任一稳定来源存在即视为可持久映射（session restore 可据此找回）。
    [[nodiscard]] auto IsPersistent() const noexcept -> bool {
        return !asset.IsNull() || !projectRelativeSourcePath.empty();
    }
    bool operator==(const EditorDocumentId&) const = default;
};
// 作用域（M5）：projectRelativeSourcePath 只在单个 EditorProjectSession / ProjectId scope 内唯一
// （同一 "Scenes/Main.ductscene" 在两个项目里都合法）。per-project session 文件内无冲突；
// 未来若有跨项目的 global recent/open-document 列表，restore key 必须是 ProjectId + EditorDocumentId。
// 规范化：projectRelativeSourcePath 必须用规范化分隔符、无 traversal 形式（如 "Scenes/Main.ductscene"）；
// 不得保存 absolute path、root-relative path 或含 ".." 的 path——直接继承 .ductproj 的路径安全策略。

enum class EditorDocumentType {
    Scene,
    Material,
    Blueprint,
    Prefab,
    Animation,
    Graph,
    Timeline,
};

class IEditorDocument {
public:
    virtual ~IEditorDocument() = default;

    virtual auto Id() const noexcept -> EditorDocumentId = 0;
    virtual auto Type() const noexcept -> EditorDocumentType = 0;
    virtual auto DisplayName() const -> std::string_view = 0;
    virtual auto SourcePath() const -> std::optional<std::filesystem::path> = 0;

    virtual auto Save() -> Result<void> = 0;
    virtual auto IsDirty() const noexcept -> bool = 0;
    virtual auto CommandStack() noexcept -> EditorCommandStack& = 0;

    // 命令上下文由 document 提供（见 §11.0）；命令栈通过它作用于文档。
    virtual auto CommandContext() noexcept -> IEditorCommandContext& = 0;
};
```

## 10.7 SceneDocument v0

```text
SceneDocument
  wraps current project default scene
  owns source save path
  owns or references SceneSerializer
  owns command stack or exposes current EditContext command stack
  exposes dirty/save status
  handles Save
```

## 10.8 Future Document Types

```text
MaterialDocument
BlueprintDocument
PrefabDocument
AnimationDocument
GraphDocument
TimelineDocument
```

## 10.9 规则

```text
Save / Undo / Redo 针对 active document。
Scene entity identity 使用 SceneEntityId。
Command 不存 runtime EntityHandle。
每种 document 类型有自己的 command boundary。
E6 只有一个 SceneDocument，但必须走 DocumentRegistry。
```

---

# 11. Editor Command + Transaction Model

## 11.0 P0：命令模型从 SceneWorld 解耦（前置，必须先做）

> 代码现状（2026-06-23 核实）：`engine/ui/editor_framework/editor_command.h:13`
> ```cpp
> class IEditorCommand {
>     virtual auto Apply(scene::SceneWorld& sceneWorld) -> Result<void> = 0;
>     virtual auto Revert(scene::SceneWorld& sceneWorld) -> Result<void> = 0;
>     ...
> };
> ```
> 命令接口物理绑死 `scene::SceneWorld`。这对当前只有 SceneDocument 的世界没问题，
> 但 §10.6 要 Material / Blueprint / Graph / Timeline document 各有命令边界——
> 一个 MaterialDocument 命令无法实现 `Apply(SceneWorld&)`。所以多文档 document model 是
> **建立在 P0 之上的**，P0 不先做，§10 / §11 后续都是空中楼阁。

解耦方式：把命令作用对象从硬参数 `SceneWorld&` 抽象成 document 命令上下文。

```cpp
// 命令上下文基类：每种 document 提供自己的上下文。
class IEditorCommandContext {
public:
    virtual ~IEditorCommandContext() = default;
    virtual auto DocumentType() const noexcept -> EditorDocumentType = 0;
};

// 命令泛化：不再吃 SceneWorld&，改吃上下文。
class IEditorCommand {
public:
    virtual ~IEditorCommand() = default;
    virtual auto Apply(IEditorCommandContext& ctx) -> Result<void> = 0;
    virtual auto Revert(IEditorCommandContext& ctx) -> Result<void> = 0;
    virtual auto MergeWith(const IEditorCommand& other) -> bool { (void)other; return false; }
    [[nodiscard]] virtual auto Label() const -> std::string_view = 0;
};

// SceneDocument 的上下文持有 SceneWorld；scene 命令从这里取，行为与现状等价。
class SceneCommandContext final : public IEditorCommandContext {
public:
    explicit SceneCommandContext(scene::SceneWorld& world) noexcept : world_(&world) {}
    auto DocumentType() const noexcept -> EditorDocumentType override {
        return EditorDocumentType::Scene;
    }
    [[nodiscard]] auto World() noexcept -> scene::SceneWorld& { return *world_; }
private:
    scene::SceneWorld* world_ = nullptr;
};
```

迁移要求：
- `EditorCommandStack::Execute/Undo/Redo` 从接 `scene::SceneWorld&` 改为接 `IEditorCommandContext&`。
- **scene-specific 命令迁出 framework**：`SetTrivialReflectedPropertyCommand` 当前在
  `duct_editor_framework`（`engine/ui/editor_framework/set_trivial_reflected_property_command.{h,cpp}`，
  CMake 第 14-15 / 51-52 行列入 framework target），其 `Apply/Revert` 当前直接吃 `scene::SceneWorld&`。
  若让它改吃 documents 层的 `SceneCommandContext`，会形成 framework -> documents -> framework 环。
  因此把它（连同 §11.3 `SetTransformCommand` 等所有 scene-specific writeback 命令）迁到
  scene 文档/编辑层 `duct_editor_documents`，`Apply/Revert` 从该层的 `SceneCommandContext` 取 `SceneWorld`。
  framework 只保留通用机制（接口 + 命令栈 + 事务）。
- **panels 依赖随迁移变化**：`InspectorPanel` 当前直接 `#include set_trivial_reflected_property_command.h`
  并调用 `::Create`（`engine/ui/editor_panels/inspector_panel.cpp:8,129`）。命令迁到 documents 后，
  `duct_editor_panels` 需新增依赖 `duct_editor_documents`（当前 CMake 只依赖 framework/camera/scene/ecs/core，
  见 §20.3）。E6 采用此 migration-friendly 方案（panels 直接创建 scene command）；后续可引入
  command factory（经 EditorServices / EditContext 暴露）把 panels 与具体 document command 再解耦，
  那是 E6 之后的事，不在本批次扩大重构范围。
- 现有 `duct_test_editor_framework` / inspector 写回 + Ctrl+Z/Ctrl+Y 行为等价（测试可能需要随命令迁移
  到 `duct_test_editor_documents`）。
- 这是 §3.0 的 P0，必须先于 §10.6 多文档模型与 §15 gizmo command 落地。

接口/实现层归属（必须钉死，否则 target 成环）：

> `IEditorCommandContext` 引用 `EditorDocumentType`，而 `IEditorDocument` 又持有 `EditorCommandStack`；
> 同时 scene-specific 命令需要 `SceneCommandContext`。若把纯类型或 scene 命令错放到 documents，
> 就会 framework -> documents -> framework 成环。规则：**接口与纯类型放 framework，
> 所有具体文档/命令实现放 documents**：

```text
duct_editor_framework 拥有（接口 + 纯类型 + 通用机制，无 scene 依赖的具体命令）：
  EditorDocumentType        （纯枚举）
  EditorDocumentId          （纯类型，见 §10.6）
  IEditorDocument           （接口）
  IEditorCommandContext     （接口）
  IEditorCommand            （接口）
  EditorCommandStack        （通用机制，吃 IEditorCommandContext）
  EditorTransaction 接口

duct_editor_documents 拥有（具体实现，单向依赖 framework）：
  SceneDocument
  SceneCommandContext
  SetTrivialReflectedPropertyCommand   （从 framework 迁入）
  SetTransformCommand                   （§11.3）
  其它 scene-specific writeback 命令
  未来 MaterialDocument / BlueprintDocument 等具体实现

依赖方向：editor_documents -> editor_framework（单向，无反向）。
```

framework 内部头文件拆分（避免 include 互拉）：

> `IEditorCommandContext` 需要 `EditorDocumentType`，`IEditorDocument` 需要 `EditorCommandStack`，
> `EditorCommandStack` 又需要 `IEditorCommand`。塞进一个大头文件会循环 include。按依赖顺序拆：

```text
engine/ui/editor_framework/editor_document_types.h   ：EditorDocumentType, EditorDocumentId（纯类型，无依赖）
engine/ui/editor_framework/editor_command.h          ：IEditorCommand（依赖 editor_command_context.h fwd）
engine/ui/editor_framework/editor_command_context.h  ：IEditorCommandContext（含 editor_document_types.h）
engine/ui/editor_framework/editor_command_stack.h    ：EditorCommandStack（含 editor_command.h）
engine/ui/editor_framework/editor_document.h         ：IEditorDocument（含上述，引 EditorCommandStack）
```

## 11.1 目的

给 Gizmo、Inspector 拖动、未来曲线编辑器、Sequencer keyframe 编辑提供统一事务模型。
事务建立在 §11.0 解耦后的命令模型之上。

## 11.2 EditorTransaction

```cpp
class EditorTransaction {
public:
    [[nodiscard]] auto Begin(EditorTransactionDesc desc) -> Result<void>;
    [[nodiscard]] auto Preview(IEditorPreviewMutation& mutation) -> Result<void>;
    [[nodiscard]] auto Commit(std::unique_ptr<IEditorCommand> command) -> Result<void>;
    [[nodiscard]] auto Cancel() -> Result<void>;
    [[nodiscard]] bool IsActive() const noexcept;
};
```

## 11.3 SetTransformCommand

> 与 §11.0 一致：命令吃 `IEditorCommandContext&`，内部向下转型到 `SceneCommandContext` 取 `SceneWorld`。
> 命令以 `core::SceneEntityId` 寻址（不存 frame-local `EntityHandle`）——这是 inspector 已落地的范式
> （`engine/ui/editor_panels/inspector_panel.cpp:126-130`），直接复用。

```cpp
class SetTransformCommand final : public IEditorCommand {
public:
    SetTransformCommand(core::SceneEntityId entityId,
                        scene::Transform before,
                        scene::Transform after);

    [[nodiscard]] auto Apply(IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Revert(IEditorCommandContext& ctx) -> Result<void> override;
    [[nodiscard]] auto Label() const -> std::string_view override;

private:
    // ctx 向下转型到 SceneCommandContext；类型不符返回 Err，不静默 fallback。
    // 经 SceneWorld::FindBySceneId(entityId_) 解析回当前 EntityHandle 再写 Transform。
    core::SceneEntityId entityId_{};
    scene::Transform before_{};
    scene::Transform after_{};
};
```

## 11.4 Gizmo Transaction 流程

```text
Gizmo begin
  resolve primary selected SceneEntityId
  snapshot Transform before
  BeginTransaction("Transform Entity")

Gizmo drag
  preview Transform write
  mark Transform dirty
  viewport redraw

Gizmo end
  snapshot Transform after
  Commit(SetTransformCommand(before, after))

Gizmo cancel
  restore Transform before
  mark Transform dirty
  Cancel transaction
```

## 11.5 规则

```text
Preview mutation 必须可回滚。
Commit 产生真实 command。
Command 用 SceneEntityId 寻址。
Transform dirty 协议在 preview / apply / revert 都执行。
Dirty preflight 失败时不得修改 ECS 值。
Document close 时必须结束或取消 active transaction。
```

---

# 12. E6.5 — EditorInputSystem + Action Map

## 12.0 平台输入前置（必须先于 E6.5 / E6.6，code 现状缺口）

> 代码现状（2026-06-23 核实）：§12 / §13 默认了一些 `platform::Input` **尚不存在**的查询能力。
> 与 §3.0 P0–P4 同性质——缺前置必须先补正规 foundation，不得埋进功能 PR。这里三条都局限在
> 平台输入层，比 P0–P4 小，作为 E6.5/E6.6 的平台前置登记，独立成 PR 7a，PR 7a gate 验收（见 §25）。

```text
PI-1 滚轮 per-frame 查询缺失
     现状：engine/platform/event.h:61 MouseWheelData{dx,dy} 事件存在，但
           engine/platform/input.h 的 Input 类只暴露 key / mouse button / pos / delta，
           没有把滚轮累计成 per-frame 可查状态。
     冲突：§12.4 RMB+MouseWheel 调速、§13.3 滚轮行为、任何 Axis action 都拿不到滚轮量。
     动作：在 Input 增加每帧滚轮累计（BeginFrame 清零，ApplyEvent 累加 MouseWheelData.dy/dx）
           + GetMouseWheelDelta() 查询。这是滚轮类 action 的硬前置。
     门槛：platform input 单测覆盖 BeginFrame 清零 + 多事件累加 + 查询。

PI-2 修饰键查询缺失
     现状：event.h:44 KeyData.mods 带 SDL modifier bitmask，但 Input 没有修饰键查询接口。
     冲突：§12.6 要求"SDL modifier bit 包装成 editor modifier abstraction"；EditorModifierMask
           解析（Ctrl/Alt/Shift 是否按住）、boost（Shift held）都依赖它。
     动作：在 Input 暴露修饰键状态查询，editor 层据此构造 EditorModifierMask。
     门槛：单测覆盖各修饰键 down/up 查询。

PI-3 InputChord 装不下"轴触发 + 前置按住"
     现状：§12.3 原 chord 只有 key + mouseButton + modifiers + requiresMouseInsideViewport，
           无法表达"滚轮轴触发"，也无法表达"RMB 须按住"——而 §12.4 列的 RMB+W / RMB+Shift /
           RMB+MouseWheel 全部需要后者。原 chord 对 RMB+WASD 也是欠定义的（见 §12.3 修订）。
     动作：见 §12.3 修订（新增 axis 触发源 + heldMouseButton 前置按住）。
     门槛：§12.3b chord round-trip 测试 + adjust_speed（RMB+Wheel）解析测试。
```

## 12.1 目的

用 action map 和 context stack 替代零散快捷键逻辑。WASD、Shift、Gizmo W/E/R、Ctrl+S、Ctrl+Z、Ctrl+Y 统一归入 EditorInputSystem。飞行速度由 RMB+滚轮实时调（见 §13），FOV 由 viewport 滚动条手动调、不入 action map。

## 12.2 核心概念

> 设计一致性注记（2026-06-23）：actions **不用闭合 enum**。§8 的整个论点是"未来模块通过 registry
> 扩展 editor，不改主循环 / 不动 core"。如果 `EditorActionId` 是固定枚举，每加一个 Material / Graph /
> Sequencer 模块就要回头改 core 的输入枚举，正好破坏这个论点。因此 action 与 command 同构：
> **稳定字符串名 + 进程内 interned handle + 注册式**。
>
> 两点 GPT review 后的修订：
> (1) **context 是 binding 的属性，不是 action 的属性**。action 是语义（"保存""平移工具"），
>     同一 action 可来自菜单 / 工具栏 / 快捷键，并可在不同 context 触发或禁用。因此把 context 从
>     `EditorActionDesc` 移到 `EditorActionBindingDesc`（见 §12.3a）。
> (2) **`EditorInputContext` 暂保持闭合 enum**（YAGNI）：E6 没有任何模块需要自定义输入 context；
>     这 6 个是稳定的输入路由层。未来 Graph/Sequencer 需要 panel-local context 时，再升级为
>     注册式 `EditorInputContextId`（与 action 同构）——此处预留 seam，不现在建注册机器。

```cpp
enum class EditorInputContext {
    Global,
    Workspace,
    Panel,        // panel-local 快捷键容器；未来 Graph/Sequencer 可先挂到此，避免立刻改 enum
    Viewport,
    Gizmo,
    Modal,
    TextEditing,
    // seam：当 panel-local context 需要进一步细分（每个 graph/sequencer 实例独立）时，
    // 本 enum 升级为注册式 EditorInputContextId（与 action 同构）。
};

enum class EditorActionKind {
    Trigger,      // 触发一次
    Continuous,   // 维持状态
    Axis,         // 标量轴
};

// action 身份：进程内 interned handle，与 §8 panel/command 同构，不序列化。
struct EditorActionId {
    std::uint64_t value = 0;
    [[nodiscard]] auto IsValid() const noexcept -> bool { return value != 0; }
    bool operator==(const EditorActionId&) const = default;
};

// action 只描述语义，不绑 context（context 在 binding 上，见 §12.3a）。
struct EditorActionDesc {
    std::string_view stableName;   // "duct.action.viewport.move_forward"
    std::string_view displayName;  // "Move Forward"
    EditorActionKind kind;
};

class EditorActionRegistry {
public:
    // E6 内置 action 在启动时注册；未来模块在各自初始化时追加，不碰 core。
    // Register 成功后 registry 必须把 stableName / displayName 拷贝进 registry-owned storage；
    // 不得保存调用方传入的 string_view（会悬空）。重复 stableName 返回 Err。
    [[nodiscard]] auto Register(EditorActionDesc desc) -> Result<EditorActionId>;
    [[nodiscard]] auto Find(std::string_view stableName) const -> Result<EditorActionId>;
};
```

E6 启动时注册的内置 action（字符串名，非 enum 成员）：

```text
duct.action.save
duct.action.undo
duct.action.redo

duct.action.viewport.navigate
duct.action.viewport.move_forward
duct.action.viewport.move_backward
duct.action.viewport.move_left
duct.action.viewport.move_right
duct.action.viewport.move_up
duct.action.viewport.move_down
duct.action.viewport.speed_boost
duct.action.viewport.adjust_speed
duct.action.viewport.focus_selection

duct.action.tool.select
duct.action.tool.translate
duct.action.tool.rotate
duct.action.tool.scale
```

> 注（2026-06-23 修订）：原 `duct.action.viewport.adjust_fov` 已删除。FOV 改由 viewport 上的
> 滚动条手动调节（UI 控件直接 setter），**不入 action map**——action map 只承载"输入手势→语义"，
> 不承载数值控件的直接赋值。`duct.action.viewport.adjust_speed` 是 Axis kind，由 RMB+滚轮驱动，
> 实时调基础 moveSpeed 并持久化（见 §13.2 / §21.1）。speed_boost 仍是 Shift 按住的临时冲刺，
> 与 adjust_speed 是两个独立旋钮。

## 12.3 InputChord

> M6 修订（2026-06-23 核实）：`platform::MouseButton` 从 `Left = 1` 起，没有 0 哨兵
> （`engine/platform/input.h:93-99`）。默认 `{}` 会落到 0 这个隐式非法值。用 `std::optional`
> 显式表达"此 chord 不涉及鼠标键"。`platform::KeyCode::Unknown = 0` 存在（input.h:14），可继续用。
>
> PI-3 修订（2026-06-23）：原 chord 无法表达两种 §12.4 必需的形状：
> (1) **轴触发**（滚轮）——`adjust_speed` 是 `EditorActionKind::Axis`，由滚轮 dy 驱动，不是 key/button 的按下。
> (2) **前置按住键**——RMB+W / RMB+Shift / RMB+滚轮 里的 RMB 是"必须按住但不是被触发的那个键"。
>     原来想用 `mouseButton` 兼任"被按下的键"和"前置按住"，但 RMB+W 里被触发的是 W、RMB 是前置，
>     二者语义不同，混在一个字段会让 Resolve 无法区分"按下 RMB"和"按住 RMB 再按 W"。
> 因此拆出 `trigger`（被触发源：键 / 鼠标键 / 轴，三选一）与 `heldMouseButton`（前置按住，可选）。

```cpp
// 触发源：一个 chord 由恰好一种触发源激活（键按下 / 鼠标键按下 / 轴运动）。
enum class InputTriggerKind {
    Key,          // 键盘键按下
    MouseButton,  // 鼠标键按下
    Axis,         // 轴运动（如滚轮 dy）——配合 EditorActionKind::Axis
};

enum class InputAxisSource {
    None,
    MouseWheelY,  // 滚轮纵向（adjust_speed 用）
    MouseWheelX,
};

struct InputChord {
    InputTriggerKind trigger = InputTriggerKind::Key;

    // trigger==Key 时有效；Unknown=0 表示未设置。
    platform::KeyCode key = platform::KeyCode::Unknown;
    // trigger==MouseButton 时有效。
    std::optional<platform::MouseButton> mouseButton;
    // trigger==Axis 时有效；None 表示未设置。
    InputAxisSource axis = InputAxisSource::None;

    // 前置按住键（gate）：必须按住才使该 chord 生效，但它本身不是被触发源。
    // RMB+W：trigger=Key(W) + heldMouseButton=Right；RMB+滚轮：trigger=Axis(WheelY) + heldMouseButton=Right。
    // nullopt 表示无前置按住要求。
    std::optional<platform::MouseButton> heldMouseButton;

    EditorModifierMask modifiers = {};
    bool requiresMouseInsideViewport = false;
};
```

## 12.3b InputChord 文本序列化契约（E6 必做的 foundation seam）

> keymap 边界决定（2026-06-23）：E6 **不**实现 keymap.json 文件 IO、可编辑 UI、反查、override
> 分层、冲突报告——这些是纯加法 feature，登记为推迟 seam（见 §12.7）。但 chord ↔ 文本的双向
> format/parse **必须在 E6 做**：它是唯一一个"不先做就会逼着未来重写 chord + binding API"的项。
> 一旦 binding 层定型而 chord 无法 round-trip 到 `"Ctrl+Shift+W"` 这类文本，加 keymap.json 时整个
> 输入数据结构要返工。做掉它，keymap.json / 重绑 UI 后续只是加法。

```cpp
// chord <-> 稳定文本（keymap.json 的 value 形态）。E6 实现 + 测，但 E6 不读写 keymap 文件。
// 文本语法（稳定契约）：修饰键前缀 + 前置按住 + 触发源，"+" 分隔，大小写规范化。
//   "Ctrl+S"               trigger=Key(S), mods=Ctrl
//   "RMB+W"                trigger=Key(W), heldMouseButton=Right
//   "RMB+Shift+W"          trigger=Key(W), heldMouseButton=Right, mods=Shift
//   "RMB+Shift"            trigger=MouseButton? 否 —— Shift+RMB 见下注
//   "RMB+WheelY"           trigger=Axis(MouseWheelY), heldMouseButton=Right
// 解析失败（未知 token / 触发源缺失 / 多触发源）返回 Err，不静默降级（no-silent-fallback）。
[[nodiscard]] auto FormatChord(const InputChord& chord) -> Result<std::string>;
[[nodiscard]] auto ParseChord(std::string_view text) -> Result<InputChord>;
```

> 注：`RMB+Shift`（speed_boost）的 chord 形态——boost 是"按住 RMB 飞行期间，按住 Shift 即冲刺"，
> 是一个持续状态而非离散触发。它由 ViewportNavigationTool 直接查 modifier 状态实现（§13.3），
> 不必塞进离散 chord 触发模型；§12.4 列它只为表达默认手势，绑定层可将其建模为
> `EditorActionKind::Continuous` + heldMouseButton=Right + mods=Shift（trigger 取该 Continuous 的代表键）。
> 实现细节在 §13；此处只钉文本契约。

门槛：§19.1 新增 chord round-trip 单测——内置默认绑定全集 format→parse→format 等值，
且 `"RMB+WheelY"` / `"Ctrl+Shift+W"` 等代表样例双向正确；非法文本返回 Err。


## 12.3a Action Binding（context 在 binding 上，不在 action 上）

> M2 修订：action 是语义，binding 决定它在哪个 context、用什么 chord、什么策略触发。
> 这样同一 action 可被菜单 / 工具栏 / 多个 chord 复用，并可在特定 context 禁用。

```cpp
struct EditorActionBindingDesc {
    std::string_view actionName;       // "duct.action.viewport.move_forward"，解析成 EditorActionId
    EditorInputContext context;        // 该绑定生效的 context（见 §12.5 优先级）
    InputChord chord;
};

class EditorBindingRegistry {
public:
    // 同 §8/§12.2：注册时拷贝 actionName 进 registry-owned storage，不保存调用方 string_view。
    // Bind 时 actionName 必须能在 EditorActionRegistry 解析；未知 actionName 返回 Err
    // （keymap 文件写错 action 名时显式报错，不静默丢弃绑定）。
    [[nodiscard]] auto Bind(EditorActionBindingDesc desc) -> Result<void>;
    // 解析命中的 action。未命中是正常控制流，返回 Ok(nullopt)，不返回 Err（避免输入系统遍地处理非错误）。
    // 仅真正错误（binding 表损坏、context 非法、冲突绑定）才返回 Err——与 no-silent-fallback 不冲突，
    // 因为 no-match 是正常状态而非失败恢复。
    [[nodiscard]] auto Resolve(EditorInputContext context, const InputChord& chord) const
        -> Result<std::optional<EditorActionId>>;
};
```

## 12.4 默认绑定

绑定把 InputChord 映射到 action 的稳定字符串名（注册后解析成 handle），不引用 enum 成员：

```text
Global
  Ctrl+S      duct.action.save
  Ctrl+Z      duct.action.undo
  Ctrl+Y      duct.action.redo

Viewport
  RMB           duct.action.viewport.navigate
  RMB+W         duct.action.viewport.move_forward
  RMB+S         duct.action.viewport.move_backward
  RMB+A         duct.action.viewport.move_left
  RMB+D         duct.action.viewport.move_right
  RMB+Q         duct.action.viewport.move_down
  RMB+E         duct.action.viewport.move_up
  RMB+Shift     duct.action.viewport.speed_boost
  RMB+WheelY    duct.action.viewport.adjust_speed
  F             duct.action.viewport.focus_selection

Tools
  Q           duct.action.tool.select
  W           duct.action.tool.translate
  E           duct.action.tool.rotate
  R           duct.action.tool.scale
```

## 12.5 Context 优先级

```text
Modal
TextEditing
Gizmo
Viewport
Panel
Workspace
Global
```

（Panel 在 Viewport 后、Workspace 前：viewport 专属交互优先于普通 panel-local 快捷键，
panel 又优先于全局 workspace/global。）

## 12.6 规则

```text
Trigger action 触发一次。
Continuous action 维持状态。
Axis action 取标量增量（如滚轮 dy），不离散触发。
Repeat keydown 不连续触发 Undo/Redo。
文本输入捕获时不触发全局快捷键。
Viewport navigation 只在 viewport 内激活。
SDL modifier bit 包装成 editor modifier abstraction。
```

## 12.7 推迟 seam 登记（可编辑快捷键，明确不在 E6 做）

> keymap 边界决定（2026-06-23）：套用 §5.2"未来边界登记"同款做法——下列是可编辑快捷键的
> feature 面，**纯加法**（加它们不动 §12.3 chord / §12.3a binding 数据结构），因此显式推迟，
> 不在 E6 实现，避免把 feature 当 foundation 顶进里程碑（AGENTS.md 第 4 条）。E6 只交付
> "chord 数据契约 + 文本 round-trip（§12.3b） + 内置默认绑定"，这是零返工地基。

```text
keymap.json load/save        -> 后续批次；§12.3b 的 FormatChord/ParseChord 已为其备好 round-trip。
action -> bindings 反查       -> 重绑 UI 需要；E6 的 EditorBindingRegistry 只有正向 Bind + Resolve。
default / user-override 两层  -> reset 单条 = 删该 action 的 override；E6 只有单层内置默认。
重绑期冲突检测/报告           -> 同 chord+context 撞两个 action 时在重绑期报告；E6 不做编辑故无需。
可编辑快捷键 UI               -> 设置面板里改键；依赖以上全部。
```

E6 的 binding 层必须 serializable-ready（chord 能文本 round-trip），但不得提前建上述机器。

---

# 13. E6.6 — ViewportNavigationTool

## 13.1 目的

实现标准 editor fly camera。

## 13.2 Camera State 与 Tuning 分离（速率不硬编码）

> 修订（2026-06-23）：原 §13.2 把瞬时 transform 与用户手感参数混在一个 struct，且
> moveSpeed/boost/sensitivity/fovStep 全是硬编码字面量——这与 §6.5.1"theme 必须 data-driven token、
> 不能 hardcode"自相矛盾，而手感参数恰恰比配色更需要用户调。按 §21.1 已规划的 editor_settings.json，
> 拆成两个结构：**瞬时 transform 不序列化（现状代码 editor_viewport_camera.h:18 已是此形）**，
> **tuning 进 settings**。同时删除 fovStepRadians（不再滚轮调 FOV）。
>
> 代码现状：当前 `EditorViewportCameraState`（editor-app/app/editor_viewport_camera.h:18）只有
> position/yaw/pitch/fov/near/far，**尚无** tuning 字段——它们至今只活在本 plan，navigation tool 未落地。
> 因此这不是"从现有 struct 删字段"，而是新增 `EditorViewportCameraTuning` 并保持 state 现状形态。

```cpp
// 瞬时 transform：editor runtime state，每帧可变，不序列化（§13.5）。保持现状形态。
struct EditorViewportCameraState {
    math::float3 position{0.0F, 2.0F, -6.0F};
    float yawRadians = 0.0F;
    float pitchRadians = 0.0F;
    float verticalFovRadians = math::DegreesToRadians(60.0F);  // 由 viewport 滚动条调（非滚轮）
    float nearPlane = 0.1F;
    float farPlane = 1000.0F;
};

// 用户手感偏好：持久化到 editor_settings.json（§21.1），运行时读取，非硬编码。
// 字段默认值仅作"无 settings 文件时的内置初值"，不是写死的唯一来源。
struct EditorViewportCameraTuning {
    float moveSpeed = 5.0F;          // 基础飞行速度；RMB+滚轮实时调并写回 settings
    float boostMultiplier = 4.0F;    // Shift 按住的临时冲刺倍率（与 moveSpeed 独立）
    float mouseSensitivity = 0.0025F;// 转向灵敏度
    float minMoveSpeed = 0.05F;      // 滚轮调速下限
    float maxMoveSpeed = 500.0F;     // 滚轮调速上限
    float speedAdjustFactor = 1.15F; // 每滚轮格的几何乘法因子（见下注）
};
```

> 调速用**几何级数**而非线性步进：滚轮一格 `moveSpeed *= (dy>0 ? factor : 1/factor)`，再 clamp 到
> [min,max]。原 FOV 用线性 step（fovStepRadians）；速度跨度大（0.05→500），线性在两端都难用，
> 故用乘法因子。这是 fovStepRadians 被 speedAdjustFactor 取代、而非改名的原因。
> FOV 仍可保留独立的线性 step，但那是 viewport 滚动条 UI 的事，不在相机 tuning 里。

## 13.3 行为

```text
RMB down inside Viewport
  enter navigation mode

RMB drag
  mouse dx -> yaw
  mouse dy -> pitch

RMB + W/S/A/D
  move forward/back/left/right

RMB + Q/E
  move down/up

RMB + Shift
  speed boost（临时冲刺，松开复原）

RMB + Mouse wheel in Viewport
  实时调基础 moveSpeed（几何级数，clamp 后写回 editor_settings.json）

RMB up
  exit navigation mode
```

> FOV 不再由滚轮调（§2.1 / §12 修订）：FOV 改由 viewport 上的滚动条手动调，是 UI 控件直接 setter，
> 不进 navigation tool、不入 action map。滚轮在 RMB 飞行期间专用于调速；非 RMB 时滚轮不被相机消费。

## 13.4 Clamp

```text
pitch: [-89°, +89°]
FOV: [20°, 90°]            （由 viewport 滚动条调；clamp 仍生效）
nearPlane: > 0
farPlane: > nearPlane
moveSpeed: clamp 到 [tuning.minMoveSpeed, tuning.maxMoveSpeed]，且 finite positive
boostMultiplier: finite，>= 1
```

## 13.5 规则

```text
Camera transform（position/yaw/pitch/fov）是 editor runtime state。
Camera 不进入 SceneWorld。
Camera transform 不序列化。
Camera tuning（moveSpeed/boost/sensitivity 等）是用户偏好，持久化到 editor_settings.json，不硬编码。
滚轮调出的 moveSpeed clamp 后写回 settings；下次启动从 settings 读，无 settings 用内置默认初值。
Navigation 激活时消费对应事件。
ImGui text input 捕获时阻止 navigation。
ViewportPanel rect 是唯一激活区域。
```

---

# 14. E6.7 — ViewportOverlay Grid

## 14.1 目的

添加正式 editor overlay 路径，用于 grid floor 和未来 debug visualization。

## 14.2 Debug Draw 数据模型

```cpp
struct EditorDebugLineVertex {
    math::float3 position;
    math::float4 color;
};

class EditorDebugDrawList {
public:
    void AddLine(math::float3 a, math::float3 b, math::float4 color);
    void AddGridXZ(float spacing, std::int32_t halfLineCount);
    void Clear();
};
```

## 14.3 推荐渲染路径

E6 推荐做真实 3D overlay pass：

```text
Scene geometry pass
Editor overlay grid pass
Tonemap pass
ViewportColor -> ImGui::Image
```

## 14.4 Grid 内容

```text
XZ floor grid
Major / minor lines
World origin highlight
X axis line
Z axis line
Optional small axis marker
```

## 14.5 规则

```text
Grid 是 editor-only visualization。
Grid 不创建 SceneWorld entity。
Grid 不进 SceneSerializer。
Grid 颜色来自 theme role。
Overlay path 未来服务 physics collider / light icon / camera frustum / navmesh / selection outline。
```

---

# 15. E6.8 — ImGuizmo Adapter + Transform Tools

## 15.1 目的

通过 Duct adapter 接入 ImGuizmo，让 Transform Gizmo 成为 ToolManager 的一部分，而不是散落在 app/render path 层。

## 15.2 新 adapter

```text
engine/ui/editor_widgets/
  editor_gizmo.h
  editor_gizmo.cpp
  editor_view_gizmo.h
  editor_view_gizmo.cpp
```

## 15.3 EditorGizmo API

```cpp
enum class EditorGizmoOperation {
    Translate,
    Rotate,
    Scale,
};

enum class EditorGizmoMode {
    Local,
    World,
};

struct EditorGizmoDrawDesc {
    math::float4x4 view;
    math::float4x4 projection;
    math::float4x4 objectMatrix;
    EditorGizmoOperation operation;
    EditorGizmoMode mode;
    EditorViewportRect viewportRect;
    bool snapEnabled = false;
    math::float3 snapValue{};
};

struct EditorGizmoResult {
    bool hovered = false;
    bool active = false;
    bool started = false;
    bool changed = false;
    bool ended = false;
    math::float4x4 objectMatrix{};
};

class EditorGizmo {
public:
    [[nodiscard]] auto Draw(const EditorGizmoDrawDesc& desc)
        -> Result<EditorGizmoResult>;
};
```

## 15.4 Tool 对接

```text
TranslateTool
  uses EditorGizmo Translate

RotateTool
  uses EditorGizmo Rotate

ScaleTool
  uses EditorGizmo Scale
```

## 15.5 Transform Matrix Helper

> 父矩阵注记（2026-06-23 核实）：场景实体的世界矩阵数据源**已存在**——`scene::LocalToWorld`
> 组件由 `ComputeWorldTransforms` 计算（`engine/scene/systems/compute_world_transforms.cpp:100`
> `worldMatrix = parentWorld * local`）。注意两个 `Transform` 类型勿混淆：`scene::Transform` 是
> scene component 的**本地 TRS**（`engine/scene/components/transform.h`，带 `DUCT_REFLECT()`）；
> `math::Transform` 是 core math 层 helper（`engine/core/math/transform.h`，带 `ToMat4()`/`TryFromMat4()`）。
> Gizmo 在**世界空间**编辑，因此带父实体必须：取父的 `LocalToWorld`，把 gizmo 产出的世界矩阵
> world→local 反算，再分解成本地 `scene::Transform` 写回。
> 原 `ComposeTransformMatrix(Transform)` / `DecomposeTransformMatrix(matrix)` 只吃单个本地 Transform、
> 无父矩阵参数，按此实现带父实体会错。下面把 parentWorld 显式串进 API。

```cpp
// 本地 TRS -> 世界矩阵：parentWorld 来自父实体的 scene::LocalToWorld（根实体传 Identity）。
// 内部用 math::float4x4::TRS(position, rotation, scale) 合成本地，再左乘 parentWorld。
[[nodiscard]] auto ComposeWorldMatrix(const scene::Transform& localTransform,
                                      const math::float4x4& parentWorld)
    -> Result<math::float4x4>;

// gizmo 世界矩阵 -> 本地 TRS：先用 parentWorld 的逆把 world 转回 local，再 TryDecompose。
// math::float4x4::TryDecompose 已存在，拒绝 shear/reflection 时返回 Err（不静默吞掉）。
[[nodiscard]] auto DecomposeWorldMatrixToLocal(const math::float4x4& worldMatrix,
                                               const math::float4x4& parentWorld)
    -> Result<scene::Transform>;
```

调用方（TranslateTool / RotateTool / ScaleTool）流程：

```text
取 primary selected SceneEntityId -> FindBySceneId -> EntityHandle
取该实体本地 Transform 和父 LocalToWorld（无父则 Identity）
ComposeWorldMatrix(local, parentWorld) -> 喂给 EditorGizmo 的 objectMatrix
gizmo 编辑产出新的世界 objectMatrix
DecomposeWorldMatrixToLocal(newWorld, parentWorld) -> 新本地 Transform
进入 §11 transaction：SetTransformCommand(SceneEntityId, before, after)
```

parentWorld 新鲜度规则（必须遵守）：

```text
读取 parent LocalToWorld 前，必须确保当前帧的 world transform 已由 ComputeWorldTransforms 计算完成。
若 parent LocalToWorld 缺失或其 TransformDirty 未清，返回 Err 或显式触发 world-transform 更新路径，
不得读取 stale LocalToWorld 后继续写回 local Transform（否则父变换同帧改动会让 child 写回错位）。
```

## 15.6 ViewGizmo

E6 可先做 draw-only seam：

```text
Viewport 右上角 orientation gizmo
后续支持点击切换 Front / Back / Left / Right / Top / Bottom
```

## 15.7 规则

```text
ImGuizmo header 只出现在 editor_widgets implementation。
Tool code 只使用 EditorGizmo。
Scene mutation 走 transaction / command。
Selection 来自 editor framework。
Entity identity 使用 SceneEntityId。
Matrix decomposition failure 返回 Err。
Transform dirty 协议必须执行。
```

---

# 16. E6.9 — Future UI Panel Stubs

## 16.1 目的

提前占住长期模块边界，验证 panel registry、layout、menu visibility、theme 是否可扩展。

## 16.2 Stub panels

```text
Content Browser
Profiler
Graph Editor
Sequencer
```

## 16.3 Stub 内容

每个 stub panel 显示：

```text
Panel name
Module status
Future owner target
Required future dependencies
```

## 16.4 Future module targets

```text
duct_editor_content
duct_editor_profiler
duct_editor_graph
duct_editor_timeline
duct_editor_material
duct_editor_blueprint
```

## 16.5 规则

```text
Stub panel 明确标识 planned。
Stub panel 不宣称功能完成。
Stub panel 有稳定 panel id。
Stub panel 可通过 menu 显示/隐藏。
```

---

# 17. Asset Browser / Content Layer 预留

E6 不做完整 Asset Browser，但要留接口。

## 17.1 未来概念

```text
AssetBrowserPanel
AssetThumbnailCache
AssetFieldWidget
AssetDragPayload
ContentTree
SearchFilter
AssetImportAction
ProjectContentRootBoundary
```

## 17.2 规则

```text
Asset Browser 必须尊重 project content root。
Asset reference 使用稳定 asset identity。
File dialog 不绕过 project path policy。
Thumbnail cache 是 editor-side cache，不是 runtime resource identity。
Drag/drop payload 使用 Duct typed payload。
```

---

# 18. 错误处理和 Diagnostics

## 18.1 原则

所有 fallible editor platform 操作返回 `Result<T>` 或 `Result<void>`。

## 18.2 可见 Diagnostics

```text
Status bar message
Console panel log
Blocking modal error
Non-blocking warning list
```

## 18.3 错误类型

```text
Theme apply failed
Layout load failed
Layout save failed
Project open failed
Project path validation failed
Document save failed
Command apply failed
Transaction cancel failed
Gizmo matrix decomposition failed
Viewport overlay render failed
Vendor adapter unavailable
```

## 18.4 Recovery Report

```cpp
struct EditorRecoveryReport {
    bool recovered = false;
    std::string message;
    ErrorCode originalError;
    EditorRecoveryAction action;
};
```

示例：

```text
User layout corrupted
  report error
  load built-in default
  status bar shows recovery

Recent project missing
  mark entry invalid
  keep list editable

Optional stub panel unavailable
  show disabled panel diagnostic
```

---

# 19. 测试策略

## 19.1 Unit Tests

```text
EditorPanelRegistry
EditorMenuRegistry
EditorCommandRegistry
EditorLayoutManager
EditorInputSystem action resolution
EditorInputContextStack priority
InputChord 文本 round-trip（§12.3b：默认绑定全集 format→parse 等值；RMB+WheelY / Ctrl+Shift+W 双向；非法文本返 Err）
platform::Input 滚轮累计 + 修饰键查询（§12.0 PI-1/PI-2）
EditorViewportCameraTuning 滚轮调速几何级数 + clamp 到 [min,max]
EditorProjectSession path derivation
SceneDocument dirty/save state
SetTransformCommand apply/revert
EditorTransaction commit/cancel
Theme token lookup
Vendor adapter compile boundary
```

## 19.2 Integration Tests

```text
Editor startup with project
Editor startup without project
Project default scene document creation
Save active scene document
Undo/redo through document command stack
Viewport panel registration
Menu command execution
Dock layout reset
```

## 19.3 GPU / Editor Smoke Tests

```text
Editor render path creates viewport texture
ImGui swapchain pass renders
Viewport resize updates render size
Grid overlay produces visible draw path
```

## 19.4 Compile-boundary Tests

```text
ImGuizmo include limited to editor_widgets implementation
imnodes include limited to future graph adapter
ImPlot include limited to allowed adapter
editor_framework does not depend on editor_app
editor_ui does not depend on ECS/Scene
```

## 19.5 Manual Verification

```text
Launch editor without project
Launch editor with project
Open project launcher
Create new project
Save scene
Modify Transform in Inspector
Undo/redo Inspector edit
Move viewport camera with RMB + WASD
Adjust fly speed with RMB + mouse wheel while flying
Verify adjusted fly speed persists after editor restart
Adjust FOV with the viewport slider (not the wheel)
Show grid
Select entity in Hierarchy
Use Translate/Rotate/Scale gizmo
Undo/redo gizmo transform
Reset layout
Restart editor and layout persists
```

---

# 20. CMake Target 建议

## 20.1 当前目标

```text
duct_imgui_backend
duct_editor_ui
duct_editor_framework
duct_editor_panels
duct_editor_widgets
duct_editor_app
```

## 20.2 新增或扩展目标

```text
duct_imgui_theme
duct_editor_tools
duct_editor_project
duct_editor_documents
```

## 20.3 依赖建议

> 这是 **P2 re-layering 迁移完成后**的目标依赖，不是现状（见 §4 迁移注记与 §3.0 P2）。
> 关键反转：当前 `editor_ui` PUBLIC 依赖 `editor_widgets`；目标是 `editor_widgets` 依赖
> `editor_ui` + `editor_framework`。迁移每一步都要跑 `archmap check` / `archmap generate`
> / `archmap check --generated`，确认无反向依赖、无环后再连下一条边。

```text
duct_imgui_theme
  depends: duct_core, imgui

duct_editor_ui
  depends: duct_core, duct_imgui_theme      （注意：迁移后不再被 editor_widgets 反向依赖的旧边）

duct_editor_framework
  depends: duct_core, duct_editor_ui, duct_ecs, duct_scene
  private: imgui（仅 ViewportPanel.cpp 画 immediate UI，见 §3.0 P2）, duct_camera, duct_serialization, duct_resource
  forbidden: duct_imgui_backend（target 与 header 都禁）, duct_application

duct_editor_widgets
  depends: duct_core, duct_imgui_theme, duct_editor_ui, duct_editor_framework, imgui
  private optional: ImGuizmo, ImViewGizmo, ImPlot

duct_editor_documents
  owns: SceneDocument, SceneCommandContext, scene-specific document commands（从 framework 迁入，见 §11.0）
  depends: duct_core, duct_scene, duct_serialization, duct_editor_framework

duct_editor_panels
  depends: duct_editor_framework, duct_editor_documents, duct_camera, duct_scene, duct_ecs, duct_core
  note: 新增 duct_editor_documents 边 —— InspectorPanel 创建 scene-specific command（见 §11.0 B2）

duct_editor_tools
  depends: duct_core, duct_scene, duct_editor_framework, duct_editor_widgets, duct_editor_documents

duct_editor_project
  owns: ProjectSession, ProjectTemplateService（P1b）, RecentProjects model
  depends: duct_core, duct_scene, duct_serialization
  note: 创建 default scene 优先用 scene serializer / scene helper，避免依赖 active SceneDocument 生命周期；
        若实现确需复用 SceneDocument 才加 duct_editor_documents 边。

duct_editor_app
  depends: duct_application, duct_imgui_backend, duct_imgui_theme,
           duct_editor_framework, duct_editor_panels, duct_editor_widgets,
           duct_editor_tools, duct_editor_project, duct_editor_documents
```

## 20.4 边界规则

```text
duct_editor_app 可以依赖 application 层。
editor_framework / editor_widgets / editor_tools 尽量避免 application 依赖。
editor_ui 保持不依赖 ECS / Scene。
third-party UI headers 只在对应 private implementation。
```

---

# 21. 持久化状态规划

## 21.1 User State

```text
UserConfig/Duct/Editor/
  layout.ini              （E6 落地：EditorLayoutManager 读写，见 §9.7）
  keymap.json             （路径预留；E6 不读写，见 §12.7。chord 文本契约 §12.3b 已为其备好）
  recent_projects.json    （E6 落地：RecentProjects model）
  editor_settings.json    （E6 落地：含 camera tuning，见下）
```

> editor_settings.json 在 E6 至少承载 §13.2 的 `EditorViewportCameraTuning`：
> moveSpeed / boostMultiplier / mouseSensitivity / minMoveSpeed / maxMoveSpeed / speedAdjustFactor。
> 这是"速率不硬编码"的落点——RMB+滚轮调出的 moveSpeed 实时 clamp 后写回此文件，启动时读回。
> 无文件时用 struct 内置默认初值（不是静默 fallback：缺文件是正常首启状态，按 §18 不需 Err，
> 但首次写出应产生可见 diagnostic 记录"已生成默认 editor_settings.json"）。
> FOV 不入此文件的 camera tuning（FOV 是 per-camera transform 态，由滚动条调，不是全局偏好）。

## 21.2 Per-project User State

```text
UserConfig/Duct/Editor/projects/<ProjectId>/
  layout.ini
  keymap.json
  session.json
```

## 21.3 Project-recommended Editor State

```text
<ProjectRoot>/.duct/editor/
  default_layout.ini
  project_editor_settings.json
```

## 21.4 规则

```text
User state 是本地偏好。
Project-recommended settings 可以提交仓库。
Scene/resource identity 不依赖 user state。
Layout 损坏不影响项目数据。
Keymap 损坏不阻断项目加载。
Recovery 必须可见。
```

---

# 22. 风险清单

## 22.1 EditorRenderPath 继续膨胀

风险：继续往 render path 堆功能，后续难以维护。
措施：先引入 EditorHost 和 service container。

## 22.2 第三方 UI 泄漏

风险：ImGuizmo / ImPlot / imnodes 头文件散落到 app、framework、panels。
措施：Vendor matrix + adapter-only include boundary。

## 22.3 主题割裂

风险：每个 panel 自己写颜色和 spacing。
措施：duct_imgui_theme + design tokens。

## 22.4 Undo/Redo 分裂

风险：Inspector、Gizmo、Graph、Sequencer 各自实现 undo。
措施：Document-owned command stack + transaction model。

## 22.5 Project path 越界

风险：Editor file UI 写出 project boundary。
措施：ProjectSession + project path resolver。

## 22.6 Runtime handle 持久化

风险：Command 或 Document 存 EntityHandle。
措施：SceneEntityId / DocumentId 作为 identity。

## 22.7 输入冲突

风险：文本输入、Viewport navigation、快捷键、Gizmo 争抢事件。
措施：Action map + context stack + ImGui capture priority。

## 22.8 过早启用 Multi-Viewport

风险：平台层/RHI 层多窗口能力不足。
措施：E6 继续关闭 ViewportsEnable，多窗口进入后续平台批次。

## 22.9 Stub 被误认成功能

风险：Content Browser / Graph / Sequencer stub 被当成完成。
措施：Stub panel 明确显示 planned status 和 future owner target。

## 22.10 前置 foundation 被跳过（最高优先级风险）

风险：直接上功能 PR，把 §3.0 的 P0–P4 当成已存在的基础设施。具体后果（均已对代码核实）：
  - 跳过 P0：§10.6 多文档 document model 无法成立，IEditorCommand 仍绑死 SceneWorld。
  - 跳过 P1：§10.3 Create New Project 踩空（project_config.h 只有 LoadProject）。
  - 跳过 P2：照目标方向连边 -> editor_widgets <-> editor_ui 成环，违反层级纪律。
  - 跳过 P3：transaction/gizmo 锁死单选，多选要返工整个命令模型。
  - 跳过 P4：带父实体 gizmo 写回 local TRS 算错（忽略 LocalToWorld 父矩阵）。
措施：§25 把 P0–P4 排在依赖它们的功能 PR 之前；功能 PR 不得在前置 PR 合入前合入。

## 22.11 假设了不存在的类型

风险：实现时直接用 core::StableId64（不存在）、把 EditorProjectSession 字段从 config::Project 复制一份、
      用随机 core::Guid 当 DocumentId。
措施：身份用 §8/§10.6 修订后的"稳定名 + interned handle"与 AssetId 派生；Session 持有 config::Project
      不复制字段；编码前对照 §3.0 核实清单与既有 engine/core/identity 类型。

---

# 23. 不可违反规则

```text
禁止 silent fallback。
禁止第三方 UI 头文件越过 adapter 边界。
禁止 editor-only entity 进入 scene serialization。
禁止 runtime EntityHandle 进入 undo command。
禁止 path hash 作为 project / asset identity。
禁止绕过 project path validation 直接写文件。
禁止 panel 自己维护独立调色板。
禁止 scene 持久修改绕过 command / transaction。
禁止无效 camera state 触发隐藏默认 camera。
禁止在 E6 启用 ImGui Multi-Viewport。
禁止 editor_framework 依赖 editor_app。
禁止 editor_ui 依赖 ECS / Scene。
禁止用快捷键临时代替 continuous input system。
禁止文档宣称未实现功能已完成。
```

---

# 24. E6 完成标准

E6 完成时必须满足：

前置 foundation（§3.0，必须先于功能项达成）：

```text
P0 IEditorCommand 已从 SceneWorld 解耦，命令吃 IEditorCommandContext；scene-specific 命令迁出 framework 到 documents；现有 framework 测试不回归。
P1a config 层有 SaveProjectManifest / WriteProjectManifestAtomic，校验非空 ProjectId 并原子写出 .ductproj，writer 不生成 id / 不建模板。
P1b editor/tools 层有 CreateProjectFromTemplate，调 GenerateProjectIdV4 + 调 P1a writer；create→load round-trip 测试绿。
P2 editor_widgets/editor_ui re-layering 完成；archmap check / generate / check --generated 全绿，无环。
P3 EditorSelection 多选化且用 SceneEntityId 寻址；多选 + 往返测试绿。
P4 gizmo transform helper 接收 parentWorld，带父实体写回 local TRS 等值测试绿。
```

功能与门槛：

```text
Editor 启动后使用 Duct Industrial Graphite theme（token 表驱动，非 hardcode）。
EditorHost 成为 editor 内部服务 owner，EditorRenderPath 瘦身。
Panel 通过 registry 注册和绘制（稳定名 + interned handle）。
Main menu 通过 command registry 执行命令。
Dock layout 有 deterministic default 和 reset；dock 状态唯一所有者是 EditorLayoutManager（io.IniFilename=nullptr）。
Project session panel 能显示当前项目（持有 config::Project，不复制字段）。
SceneDocument 包住当前 defaultScene；DocumentId 派生自 AssetId/源路径，非随机 Guid。
Save / dirty / undo / redo 通过 document boundary 工作。
Input actions 支持 Global / Workspace / Panel / Viewport / Gizmo / Modal / TextEditing contexts；action 为稳定字符串注册，binding 决定 context/chord。
RMB + mouse 控制 editor camera。
WASD / QE / Shift 控制 editor camera movement。
RMB + 滚轮实时调整飞行速度，clamp 后持久化到 editor_settings.json（速率不硬编码）；重启后速度保留。
FOV 由 viewport 滚动条手动调节（不占滚轮）。
InputChord 文本 round-trip 已落地（§12.3b）；keymap.json 文件 IO / 可编辑快捷键登记为推迟 seam（§12.7），不在 E6 实现。
Grid floor 在 viewport 中显示，颜色来自 theme role。
ImGuizmo transform tool 能操作选中实体（含带父实体正确 world↔local）。
Gizmo 拖拽生成一次 undo command。
Undo/redo 能恢复 gizmo transform。
第三方 UI headers 保持 adapter-contained（§19.4 compile-boundary 测试验证）。
Content Browser / Profiler / Graph / Sequencer stubs 存在且标 planned。
测试覆盖 registry / input / document / transaction / transform command。
所有新增/扩展模块通过 watchdog 包裹的 ctest（debug-nmake-no-benchmark）全绿。
架构文档更新并通过 archmap check --generated。
实现完成后更新 CODEBASE_REALITY。
```

---

# 25. 推荐实现顺序

> 顺序原则（2026-06-23）：§3.0 的前置 P0–P4 必须先于**依赖它们的**功能 PR。下面把前置和功能
> 交错排进 PR 序列，并标注每个 PR 依赖哪个前置、用哪个具体 gate 验收。每个 PR 都要能独立
> build / test / review，且通过 watchdog 包裹的 ctest（见 AGENTS.md Build & Test）。

```text
PR 0:  E6.0 vendor audit（仅 §5.2 full-audit 列表）+ spec skeleton
       gate（治理门槛，非纯形式文档）：
             vendor matrix 完整；每个 full-audit 候选库的 license / owner module /
             integration mode / public include boundary 均已记录；ImGuizmo 是否入 E6 已确认；
             未来边界库（imnodes/ImPlot/ImSequencer 等）已登记 owner 但未做 full audit（见 §5.2）。

PR 1:  P0 IEditorCommand 从 SceneWorld 解耦（§11.0）
       gate: duct_test_editor_framework 全绿；新增/迁移 duct_test_editor_documents 覆盖
             SetTrivialReflectedPropertyCommand apply/revert；inspector 写回 + Ctrl+Z/Y 不回归；
             duct_editor_panels 新增 duct_editor_documents 依赖后无 target cycle（archmap check）。
       blocks: PR 5、PR 9。

PR 2:  P2 editor_widgets/editor_ui re-layering 迁移（§3.0 P2 / §4 / §20.3）
       建议拆两个 commit（动依赖方向 + 类型边界，风险高于表面）：
         commit 1: ViewportPanel backend 类型解耦 —— 新增 EditorTextureId，framework 去掉
                   imgui_backend include / target 依赖（保留 PRIVATE imgui 本体）。
         commit 2: editor_ui/editor_widgets 依赖方向翻转 + property widgets 迁移 + archmap 更新。
       gate: archmap check + generate + check --generated 全绿；git diff --check 干净；
             editor_ui 仍不依赖 ECS/Scene；editor_framework 不 include imgui_backend header / 不依赖其 target。
       blocks: PR 9（widgets 承载 ImGuizmo adapter）。

PR 3:  E6.1 duct_imgui_theme（含 §6.5.1 token 数据表）
       gate: 新增 duct_test_imgui_theme 覆盖 token 查表 + apply 失败返回 Err。

PR 4:  E6.2 EditorHost extraction（§7，纯 harden，拆 EditorRenderPath god-class）
       gate: editor 行为等价；EditorRenderPath 瘦身；无失效 EngineContext 缓存指针。

PR 5:  E6.3 Panel/Menu/Command registries（§8，依赖 PR 1 的命令上下文）
       gate: 新增 duct_test_editor_registry 覆盖 panel/menu/command 注册 + 稳定名解析
             + 重复注册返回 Err。

PR 5b: §9 Editor Layout Manager + §9.7 dock 状态归属（补开：原 §25 未给 §9 安排 owning PR）
       依赖: PR 5（ApplyDockBuilderLayout 吃 EditorPanelRegistry）。
       gate: 新增 duct_test_editor_layout 覆盖优先级加载 / 降级恢复 / reset / save→load round-trip；
             io.IniFilename == nullptr（ImGui 不自行落盘）；dock 状态唯一所有者是 EditorLayoutManager；
             duct.view.reset_layout 接入 reset；用户布局持久化 + 重启恢复。
       说明: §9.7 的 dock 状态单一所有者契约是防"reset layout 与持久化用户布局互相打架"的硬契约，
             不落地会让 dock 持久化落进 PR1–PR10 的裂缝。PR 4 EditorHost 在 Initialize/Shutdown 调它的 Load/Save。

PR 6a: P1a Core Project Manifest Writer（§3.0 P1a，duct_core config 层）
       gate: 新增 duct_test_project_config 覆盖 save→load round-trip + 非空 id 校验（传 Null id 返回 Err）
             + 原子替换。writer 不生成 ProjectId（铸造在 PR 6b）。只动 core config，不碰 document model。
       blocks: PR 6b、PR 6c。

PR 6b: P1b Editor Project Template Service（§3.0 P1b，duct_editor_project / tool 层）
       gate: 新增 duct_test_editor_project 覆盖 create-from-template→load round-trip + 目录结构断言；
             调 GenerateProjectIdV4 铸造 id，调用 PR 6a 的 manifest writer，不在 core 生成 scene/layout/模板树。

PR 6c: E6.4 ProjectSession + SceneDocument（§10）
       gate: ProjectSession 持有 optional<config::Project>（不拆字段）；SceneDocument dirty/save
             状态测试；DocumentId 用 AssetId/project-relative path（非随机 Guid）。

PR 7a: §12.0 平台输入前置（PI-1/PI-2/PI-3，platform + framework 输入数据层）
       范围: Input 滚轮 per-frame 累计 + 查询（PI-1）、修饰键查询（PI-2）、
             InputChord 扩 axis/heldMouseButton（PI-3）+ §12.3b chord 文本 format/parse。
             这是输入系统的地基，比 editor action map 低一层，单独成 PR 便于独立 review。
       gate: platform input 单测覆盖滚轮累计清零/多事件累加 + 修饰键 down/up（PI-1/PI-2）；
             InputChord 文本 round-trip（§12.3b：默认绑定全集 + RMB+WheelY/Ctrl+Shift+W + 非法返 Err）。
       blocks: PR 7b、PR 8。

PR 7b: P3 Selection 多选化 + SceneEntityId（§3.0 P3）+ E6.5 EditorInputSystem（§12）
       gate: duct_test_editor_framework 覆盖多选 add/remove/primary + SceneEntityId 往返；
             input action 解析 + context 优先级 + repeat-keydown 不重复 undo/redo。
       依赖: PR 7a（chord 数据契约 + 平台输入查询）。
       说明: §12.7 可编辑快捷键（keymap.json IO / 反查 / override / 冲突报告 / 编辑 UI）不在本 PR，
             本 PR 只在 PR 7a 的 chord 契约上交付 action 注册 + 内置默认绑定 + 解析。

PR 8:  E6.6 ViewportNavigationTool（§13）+ E6.7 ViewportOverlay grid（§14）
       依赖: PR 7a（滚轮查询 + chord axis）、PR 7b（action map）。
       gate: 相机 transform clamp 单测；RMB+滚轮调速几何级数 + clamp 到 [min,max] 单测；
             EditorViewportCameraTuning 经 editor_settings.json round-trip（调速→写回→重读）；
             grid overlay 产生可见 draw path 的 GPU smoke。
       说明: FOV 不走滚轮 / 不入 action map；FOV 滚动条是 viewport UI setter（§13.3 修订）。

PR 9:  P4 gizmo parent-matrix API（§3.0 P4 / §15.5）+ E6.8 ImGuizmo adapter + transform tools（§15）
       gate: 新增 duct_test_editor_tools 覆盖"带父实体世界编辑→写回 local TRS"等值断言；
             gizmo 拖拽生成一次 undo command；ImGuizmo header 仅出现在 editor_widgets 实现
             （§19.4 compile-boundary 测试）。
       依赖: PR 1（命令）、PR 2（widgets 层）、PR 7b（多选 + SceneEntityId）。

PR 10a: E6.9 stub panels（§16），仅依赖 PR 5（panel registry）
        gate: 4 个 stub panel 注册稳定名 + 占位 Draw 显示 planned（panel name / module status /
              future owner target / required future dependencies）；可通过 menu 显示/隐藏；
              不建未来模块 CMake target；不引入 ImPlot/imnodes/ImSequencer。
        说明: 拆出 PR 10b 后，本 PR 只做 stub 占位 + 验证 registry/layout/menu/theme 可扩展，
              不碰 CODEBASE_REALITY / archmap（那是 PR 10b 的职责）。

PR 10b: archmap + CODEBASE_REALITY + E6 完成标准核实（§24），硬依赖 PR0–PR9 全部落地（含 PR5b/PR6a/b/c/PR7a/b/PR8/PR9）
        gate: E6 新增模块 front-matter 与实际 CMake target 一致；archmap check + generate +
              check --generated 全绿；pytest tools/archmap/tests 绿；git diff --check 干净；
              CODEBASE_REALITY.md 反映 PR3/PR4/PR5/PR5b/PR6c/PR7b/PR8/PR9 全部能力；
              §24 E6 完成标准逐条核实，全绿项与差距项记录。
        说明: 原 PR 10 只声明依赖 PR 5，但实际要同步全 E6 的 CODEBASE_REALITY + 完成标准核实，
              过早执行会写成"未来完成状态"违反真实/计划边界权威。拆出 PR 10b 硬依赖全序列，确保所有 PR 合入后再做 reality sync。
```

每个 PR 都要能独立 build / test / review。功能 PR 不得在其依赖的前置 PR 合入前合入。

---

# 26. E6 后路线

```text
E7 Platform Multi-Window + ImGui Viewports
E8 Asset Browser + Thumbnail Cache
E9 Mouse Picking + Selection Outline
E10 Material Editor
E11 Graph Editor Foundation
E12 Blueprint Editor Foundation
E13 Timeline / Sequencer Foundation
E14 Profiler / Debugging UI
E15 Play Mode / Edit Mode World Split
E16 Prefab Editing
```

E6 负责搭 spine。后续系统通过 module / panel / tool / command / document / menu 注册进 editor platform。

---

# 27. 最终建议

E6 要按 Editor 永久主干来做。

可见功能是：theme、Docking、project session、viewport navigation、grid、gizmo。
真正价值是：document model、tool manager、action map、panel registry、command registry、vendor isolation、theme tokens、EditorHost lifecycle。

这能避免第一版 editor 变成 prototype trap，让 Duct Engine 从一开始就拥有长期扩展的工业级 Editor Platform。
