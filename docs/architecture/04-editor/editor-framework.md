---
id: editor-framework
layer: 10
title: Editor Framework
status: v0
path: engine/ui/editor_framework/
group: editor-ui
cmake_targets: [duct_editor_framework]
depends_on: [core, editor-ui, ecs, scene, resource, camera, serialization, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L10: Editor Framework

## 职责

跨领域编辑器基础设施：Viewport 面板、反射上下文、选中上下文、撤销/重做命令栈、panel/menu/command
registry，以及后续编辑器事件总线。
通过显式 registry 对 ECS/Scene 进行反射读写访问。
不依赖 `duct_application`（L12）。

## 当前 v0

- `ViewportPanel` 接收 opaque `EditorTextureId`（由 editor_app 在 imgui_backend 边界从
  `UiTextureId` 转换而来）并绘制，把面板尺寸反馈给 render path。framework 不再依赖
  `duct_imgui_backend` target 或其头文件；仅 PRIVATE 依赖 `imgui::imgui` 本体做 immediate-mode 绘制。
- `EditorReflectionContext` owning `TypeRegistry`、`ComponentInspectorRegistry` 和
  `ComponentEditorRegistry`，启动时注册 Transform 与 CameraComponent 反射/访问器。
- `EditContext` 持有每帧借用的 `SceneWorld*`、`EditorCommandStack` 与 transient `EditorSelection`。
  选中态留在 framework/app，不进入 scene World，也不参与 SceneSerializer。
- `IEditorCommand` / `EditorCommandStack` 提供 apply/revert、显式 `EditorCommandMergeKey` 合并边界、
  redo 清空和 save-point dirty 语义；默认 Execute 不参与 merge，只有同一非零 gesture key 才允许合并。
  命令接收 `IEditorCommandContext&`（非 `SceneWorld&`），由具体 document 模块提供 context 子类。
- `IEditorCommandContext` / `EditorDocumentType` 是 document-agnostic 的命令上下文抽象，供
  `duct_editor_documents` 等 document 模块实现具体 context（如 `SceneCommandContext`）。
- `EditorPanelRegistry` / `EditorMenuRegistry` / `EditorCommandRegistry`：进程内注册项，
  身份为"稳定字符串名 + interned handle"（FNV-1a 派生），不持久化。重复 stableName 注册返回
  `Err`。registry 拷贝 string 进自身 storage，不保留调用方 string_view。`PlannedStubPanel`
  占位 stub panel（Draw 显示 "planned"）。
- `EditorServices` borrowed-services bag：每帧传入 panel/menu/command，避免全局单例。
  PR 5 填 theme/reflection/editContext/panels/menus/commands；其余 slot nullptr（后续 PR 填）。
- `EditorLayoutManager`：dock 状态唯一所有者（`io.IniFilename = nullptr`）。Load 按优先级
  （user project → project-recommended → global user → built-in default）加载 .ini blob，
  失败降级并记录 diagnostic。Save 用 `SaveIniSettingsToMemory` 原子写。ResetToBuiltInDefault
  丢弃当前 dock 状态。ApplyDockBuilderLayout 用稳定 ImGui Label（`###stable_id`）程序化构建默认布局，
  只在无用户布局/reset 时运行。`BuildDefaultLayoutIni` 是 project-recommended default_layout.ini
  的唯一内容源（PR 6b 调用）。
- `WriteReflectedProperty` 是 framework 层共享写回策略：通过 `PropertyInfo::SetRawValue` 写组件字段，
  并在 Transform 写回前预检 dirty 协议、写回后统一进入 Transform dirty 协议，供 Inspector 命令与后续
  gizmo 命令复用。预检失败不得修改 ECS 值。
- 仍不依赖 `duct_application`；Application/RenderPath 接线只属于 `editor-app`。
