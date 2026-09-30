---
id: editor-tools
layer: 11
title: Editor Tools
status: v0
path: engine/ui/editor_tools/
group: editor-ui
cmake_targets: [duct_editor_tools]
depends_on: [core, ecs, scene, editor-framework, editor-widgets]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L11: Editor Tools

## 职责

Viewport 工具层：管理可切换的 viewport 交互工具（选择、平移、旋转、缩放 gizmo），
并在 Viewport pane 的 bound canvas 上绘制 gizmo、报告本帧 observation。

`ToolManager` 持有激活工具，由 Viewport pane overlay 在 bound canvas 上调用当前工具的
`Tick`，并用本帧 pane image 尺寸、以及 `BeginFrame` 里导航更新之后的相机快照构建投影。
Gizmo 当帧绘制跟 `Manipulate` 输出矩阵一致。Q/W/E/R 与 Shift+C 工具快捷键由 editor-app
在 native event 阶段通过 `BindingRegistry` 解析，按 action 的 command 映射进入
`SceneEditCoordinator::RequestTool`，不由 Toolbox surface 或 `Tick` 轮询。工具通过 `ToolFrameDesc`
接收 framework 服务借用引用，不缓存跨帧指针。Scene 预览与 Undo 事务由
`SceneEditCoordinator` / `SceneInteractionSession` 拥有。

`SceneEditCoordinator` 持有会话内唯一的 `SceneToolSettings`；Context Bar intent 更新该 owner，
projector 从中投影当前值。工具设置不写场景、workspace 或 EditorSettingsSession。
产品 overlay 调用 `ToolManager::Tick` 前，将 owner 投影为 `ToolFrameDesc::gizmoSettings` 的
按值快照：World/Local、以米计的平移步长、以度计的角度步长；步长为零表示关闭对应吸附。
`GizmoToolBase` 按当前操作选取步长填入 `GizmoDrawDesc`，Scale 不使用平移或角度吸附。
步长值与 Select 候选项共用 `editor_context_toolbar_surface.h` 中的选项表。

## 依赖

- `duct_editor_framework`：`InputSystem`、`ActionRegistry`、`EditContext`、
  `Services`。
- `duct_editor_widgets`：`Gizmo`、`ViewGizmo`、`ViewportRect`；native gizmo 绘制由 DGUI
  私有服务承接，tool 层只消费 Duct-owned transform/result contract。
- `duct_scene`：`SceneWorld`（读取当前 selection 的 Transform 与 parent world 以绘制 gizmo）。
- `duct_ecs`：`EntityHandle`。
- `duct_core`：`SceneEntityId`、`Result`、`ErrorCode`、math。

不依赖 `duct_application`（L12）。不依赖 `duct_editor_documents`。

## 当前 v0

- `ITool`：工具接口，`Tick(ToolFrameDesc&) -> Result<void>`，`Name() -> std::string_view`。
- `ToolManager`：持有已注册工具列表和激活索引；`Activate` 未注册工具返回 `Err`。产品 Viewport
  pane overlay 在 pane canvas 仍活动时调用 `Tick` 当前工具，并读取 `LastGizmoObservation()`。禁止在
  pane 结束后补画。
- `SelectTool`：当前只负责非 gizmo 激活状态。Viewport 点选由 editor-app
  `ViewportPicker` 在产品 overlay 之后、pane chrome 事实齐备时写入 Selection。框选仍未实现。
- `CreateTool`：当前只负责 `"create"` 激活状态。Viewport LMB 由 editor-app
  `SceneEditCoordinator::PlaceBox` 经 `CreateMeshEntityCommand` 写入 Scene history。
- `GizmoToolBase`：带父矩阵（`parentWorld`）的 world↔local TRS 转换基类，供 translate/rotate/
  scale 共用。它只绘制 `Gizmo` 并填写 `GizmoObservation`（`entityId` / `operation` /
  source / candidate / using / changed / `started` / `ended`），不持有 `Transaction`，不写 Scene。
- `TranslateTool` / `RotateTool` / `ScaleTool`：各自以对应操作模式调用 `Gizmo`。产品
  `ObserveGizmo` 只在 `started` 边沿且指针已释放后的新 press 上 Begin，冻结 `SceneEntityId` 与
  `operation`，用 pane `imageFocused` / 导航 capture 决定 Cancel 而非 Commit，preview / 单条
  `SetTransformCommand` commit 由 `SceneInteractionSession` 拥有。

## 已知简化 / 差距

- **SelectTool** 仍不做 mouse-picking。点选由 editor-app 产品 Viewport picker 拥有；框选和
  multi-hit marquee 仍属后续工作。选中反馈由 editor-app 从 `EditContext.selection` 采样稳定
  Scene identity，并交给 render overlay 的 GPU silhouette 路径；它不改变 tool、picking 或
  Selection 的 owner。Gizmo 继续由 DGUI pane overlay 绘制，不参加 selection mask。
- **Gizmo 事务只覆盖 Scene 文档**。Material/Blueprint/Graph 等 document 类型接入时，需要各自
  提供 document command/context，而不能复用 SceneCommandContext。
