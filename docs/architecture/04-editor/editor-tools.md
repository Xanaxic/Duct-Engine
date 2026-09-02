---
id: editor-tools
layer: 11
title: Editor Tools
status: v0
path: engine/ui/editor_tools/
group: editor-ui
cmake_targets: [duct_editor_tools]
depends_on: [core, ecs, scene, editor-framework, editor-widgets, editor-documents]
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
协调 per-frame 工具逻辑与 document-scoped transaction / undo command 生成。

`EditorToolManager` 持有激活工具，由 Viewport pane overlay 在 bound canvas 上调用当前工具的
`Tick`，并用本帧 pane image 尺寸构建相机投影。Q/W/E/R 工具快捷键由 editor-app 在绘制前 resolve 并
经 Scene 编辑入口切换，不由 `Tick` 消费。工具通过 `EditorToolFrameDesc`
接收 framework 服务借用引用，不缓存跨帧指针。

## 依赖

- `duct_editor_framework`：`EditorInputSystem`、`EditorTransaction`、`EditorActionRegistry`、
  `EditorDocumentRegistry`、`EditContext`、`EditorServices`。
- `duct_editor_widgets`：`EditorGizmo`、`EditorViewGizmo`、`EditorViewportRect`；native gizmo 绘制由 DGUI
  私有服务承接，tool 层只消费 Duct-owned transform/result contract。
- `duct_editor_documents`：`SceneCommandContext`、`SetTransformCommand`。
- `duct_scene`：`SceneWorld`（工具在 apply/revert 时解析实体 Transform）。
- `duct_ecs`：`EntityHandle`、`ComponentEditorRegistry`。
- `duct_core`：`SceneEntityId`、`Result`、`ErrorCode`、math。

不依赖 `duct_application`（L12）。

## 当前 v0

- `IEditorTool`：工具接口，`Tick(EditorToolFrameDesc&) -> Result<void>`，`Name() -> std::string_view`。
- `EditorToolManager`：持有已注册工具列表、激活索引和共享 document transaction；`Activate`
  未注册工具返回 `Err`，工具切换会先取消活跃 transaction；产品 Viewport pane overlay 在 pane
  canvas 仍活动时调用 `Tick` 当前工具。禁止在 pane 结束后补画。
- `SelectTool`：当前只负责非 gizmo 激活状态。Viewport 点选由 editor-app
  `EditorViewportPicker` 在产品 overlay 之后、pane chrome 事实齐备时写入 Selection。框选仍未实现。
- `GizmoToolBase`：带父矩阵（`parentWorld`）的 world↔local TRS 转换基类，供 translate/rotate/
  scale 共用；`ComputeLocalFromWorld` 接收 parentWorld 正确写回 local TRS。所有拖拽都通过
  `EditorTransaction`：drag start `Begin`，drag frame `Preview`，drag end `Commit(SetTransformCommand)`，
  取消/切工具时 `Cancel`。
- `TranslateTool` / `RotateTool` / `ScaleTool`：各自调用 `EditorGizmo` 对应操作模式，
  检测 manipulation delta 并通过 `EditorDocumentRegistry` 获取文档、通过 `EditorTransaction`
  生成 `SetTransformCommand`，提交 `EditorCommandStack`。

## 已知简化 / 差距

- **SelectTool** 仍不做 mouse-picking。点选由 editor-app 产品 Viewport picker 拥有；框选、
  multi-hit marquee 和 selection overlay 仍属后续工作。
- **工具事务只覆盖 SceneDocument v0**。Material/Blueprint/Graph 等 document 类型接入时，需要各自
  提供 document command/context，而不能复用 SceneCommandContext。
