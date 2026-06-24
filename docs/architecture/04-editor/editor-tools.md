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

`EditorToolManager` 持有激活工具，每帧调用当前工具的 `Tick`，路由 viewport 输入事件，
处理工具切换（Q/W/E/R 快捷键）。工具通过 `EditorToolFrameDesc` 接收 framework 服务借用引用，
不缓存跨帧指针。

## 依赖

- `duct_editor_framework`：`EditorInputSystem`、`EditorTransaction`、`EditorActionRegistry`、
  `EditorDocumentRegistry`、`EditContext`、`EditorServices`。
- `duct_editor_widgets`：`EditorGizmo`（ImGuizmo adapter）、`EditorViewGizmo`、`EditorViewportRect`。
- `duct_editor_documents`：`SceneCommandContext`、`SetTransformCommand`。
- `duct_scene`：`SceneWorld`（工具在 apply/revert 时解析实体 Transform）。
- `duct_ecs`：`EntityHandle`、`ComponentEditorRegistry`。
- `duct_core`：`SceneEntityId`、`Result`、`ErrorCode`、math。

不依赖 `duct_application`（L12），不依赖 `duct_editor_panels`（同层 L11 ——
tools 被 panels 消费，不反向）。

## 当前 v0（PR 9 / E6.8）

- `IEditorTool`：工具接口，`Tick(EditorToolFrameDesc&) -> Result<void>`，`Name() -> std::string_view`。
- `EditorToolManager`：持有已注册工具列表和激活索引；`SetActiveTool`；每帧 `TickActive`。
- `SelectTool`：框选/点选 stub（E6 v0 仅占位，多选通过 `EditContext::selection` 已可用）。
- `GizmoToolBase`：带父矩阵（`parentWorld`）的 world↔local TRS 转换基类，供 translate/rotate/
  scale 共用；`ComputeLocalFromWorld` 接收 parentWorld 正确写回 local TRS。
- `TranslateTool` / `RotateTool` / `ScaleTool`：各自调用 `EditorGizmo` 对应操作模式，
  检测 manipulation delta 并通过 `EditorDocumentRegistry` 获取文档、通过 `EditorTransaction`
  生成 `SetTransformCommand`，提交 `EditorCommandStack`。

## 已知简化 / 差距

- **`EditorTransaction::Begin` 未从工具侧闭合**：`EditorToolFrameDesc` 当前缺少 active-document
  handle，无法从工具内部正确发起 transaction；transaction API 已定义（`editor_transaction.h`），
  接线是 E6 之后的 closeout 项。
- **ImGuizmo 是 STUB**：`extern/imguizmo/ImGuizmo.h` 仅头文件占位，缺少上游 ImGuizmo 源文件；
  在实际 ImGuizmo 源代码接入前，link 仅有头文件声明，无实现。
- **SelectTool** 仅 stub，实际 mouse-picking 是 post-E6（E9）功能。
