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

跨领域编辑器基础设施：Viewport 面板、反射上下文、选中上下文，以及后续面板注册、撤销/重做栈、
编辑器事件总线。
通过显式 registry 对 ECS/Scene 进行反射读写访问。
不依赖 `duct_application`（L12）。

## 当前 v0

- `ViewportPanel` 显示 editor app 注册的 ViewportColor `UiTextureId`，并把面板尺寸反馈给 render path。
- `EditorReflectionContext` owning `TypeRegistry`、`ComponentInspectorRegistry` 和
  `ComponentEditorRegistry`，启动时注册 Transform 与 CameraComponent 反射/访问器。
- `WriteReflectedProperty` 是 framework 层共享写回策略：通过 `PropertyInfo::SetRawValue` 写组件字段，
  并在 Transform 写回后统一进入 scene dirty 协议，供 Inspector 与后续 command stack 复用。
- 仍不依赖 `duct_application`；Application/RenderPath 接线只属于 `editor-app`。
