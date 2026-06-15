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

布局管理与 UI 组合助手，以及反射属性绘制基础。`PropertyRenderer` 可用只读重载显示反射字段，也可用
可写重载把 ImGui widget 的变更通过 callback 上报给上层。
不直接访问引擎 Application 状态。

## 约束

- 禁止包含 `engine/application/` 头文件
- 禁止包含 `engine/ecs/`、`engine/scene/` 头文件
- 禁止包含 `engine/rendering/vulkan/` 头文件

## 当前 v0

- `PropertyRenderer` 支持 bool / int32 / float32 / float3 / enum 的只读显示与可写控件路径。
- 可写重载只负责 UI buffer 和 `PropertyWriteCallback` 调用；实际写存储、dirty side effect 和错误策略由
  editor panels / scene 层承担。
- 可写重载必须尊重 `PropertyInfo::CanWrite()`；带 `ReadOnly` hint 的属性显示为 disabled，不调用写回 callback。
- `duct_editor_ui` 仍不得依赖 ECS、Scene、Application 或 Vulkan backend。
