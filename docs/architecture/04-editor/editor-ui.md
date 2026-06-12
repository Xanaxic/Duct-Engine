---
id: editor-ui
layer: 9
title: Editor UI
status: v0
path: engine/ui/editor_ui/
group: editor-ui
cmake_targets: [duct_editor_ui]
depends_on: [core, editor-widgets]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L9: Editor UI

## 职责

布局管理与 UI 组合助手：DockSpace、工具栏、菜单栏。
不直接访问引擎 Application 状态。

## 约束

- 禁止包含 `engine/application/` 头文件
- 禁止包含 `engine/ecs/`、`engine/scene/` 头文件
- 禁止包含 `engine/rendering/vulkan/` 头文件

## E0 状态

骨架占位。无实现。
