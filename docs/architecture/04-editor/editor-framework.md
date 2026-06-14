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

跨领域编辑器基础设施：面板注册、撤销/重做栈、
编辑器事件总线、选中上下文。
对 ECS、Scene 和 Resource 拥有读访问权。
不依赖 `duct_application`（L12）。

## E0 状态

骨架占位。无实现。
