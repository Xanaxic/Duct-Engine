---
id: editor-framework
layer: 10
title: Editor Framework
status: v0
path: engine/ui/editor_framework/
group: editor-ui
cmake_targets: [duct_editor_framework]
depends_on: [core, editor-ui, ecs, scene, resource, camera, serialization]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L10: Editor Framework

## 职责

跨领域编辑器基础设施：Viewport 面板、反射上下文、选中上下文、撤销/重做命令栈，以及后续面板注册、
编辑器事件总线。
通过显式 registry 对 ECS/Scene 进行反射读写访问。
不依赖 `duct_application`（L12）。

## 当前 v0

- `ViewportPanel` 显示 editor app 注册的 ViewportColor `UiTextureId`，并把面板尺寸反馈给 render path。
- `EditorReflectionContext` owning `TypeRegistry`、`ComponentInspectorRegistry` 和
  `ComponentEditorRegistry`，启动时注册 Transform 与 CameraComponent 反射/访问器。
- `EditContext` 持有每帧借用的 `SceneWorld*`、`EditorCommandStack` 与 transient `EditorSelection`。
  选中态留在 framework/app，不进入 scene World，也不参与 SceneSerializer。
- `IEditorCommand` / `EditorCommandStack` 提供 apply/revert、显式 `EditorCommandMergeKey` 合并边界、
  redo 清空和 save-point dirty 语义；默认 Execute 不参与 merge，只有同一非零 gesture key 才允许合并。
- `SetTrivialReflectedPropertyCommand` 以 `SceneEntityId` 寻址，Apply/Revert 时重新解析实体，避免把 runtime
  handle 存成可撤销命令身份。它只覆盖 v0 Inspector 的 trivial value 子集
  (`Bool`/`Int32`/`Float32`/`Float3`/`Enum`)；非平凡或引用型属性必须返回显式错误，等待后续正式 value model。
- `WriteReflectedProperty` 是 framework 层共享写回策略：通过 `PropertyInfo::SetRawValue` 写组件字段，
  并在 Transform 写回前预检 dirty 协议、写回后统一进入 Transform dirty 协议，供 Inspector 命令与后续
  gizmo 命令复用。预检失败不得修改 ECS 值。
- 仍不依赖 `duct_application`；Application/RenderPath 接线只属于 `editor-app`。
