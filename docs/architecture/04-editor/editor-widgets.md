---
id: editor-widgets
layer: 8
title: Editor Widgets
status: v0
path: engine/ui/editor_widgets/
group: editor-ui
cmake_targets: [duct_editor_widgets]
depends_on: [core, imgui-backend]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: Editor Widgets

## 职责

无状态可复用 ImGui 控件助手：vec3 拖拽器、颜色色块、
资产拾取拖放目标等。纯呈现层——无引擎状态、无 ECS。

## 约束

- 禁止包含 `engine/application/` 头文件
- 禁止包含 `engine/ecs/`、`engine/scene/` 头文件
- 禁止包含 `engine/rendering/vulkan/` 头文件

## E0 状态

骨架占位。无实现。
