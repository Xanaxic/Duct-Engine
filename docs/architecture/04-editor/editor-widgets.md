---
id: editor-widgets
layer: 8
title: Editor Widgets
status: v0
path: engine/ui/editor_widgets/
group: editor-ui
cmake_targets: [duct_editor_widgets]
depends_on: [core, imgui-backend, imgui-theme]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L8: Editor Widgets

## 职责

无状态可复用 ImGui 控件助手：gizmo adapter（ImGuizmo 封装）、vec3 拖拽器、颜色色块、
资产拾取拖放目标等。纯呈现层——无引擎 ECS/Scene 状态。

第三方 UI header 隔离边界：ImGuizmo 头文件（`extern/imguizmo/`）只作为 PRIVATE include
出现在本模块实现文件（`editor_gizmo.cpp`、`editor_view_gizmo.cpp`）中，对外接口不暴露
ImGuizmo 类型。这是 §19.4 compile-boundary 要求。

`imgui-theme` 被 PUBLIC 链接，使 gizmo / view-gizmo widget 能读取 theme color role。

## 约束

- 禁止包含 `engine/application/` 头文件
- 禁止包含 `engine/ecs/`、`engine/scene/` 头文件
- 禁止包含 `engine/rendering/vulkan/` 头文件
- ImGuizmo 头文件只能在本模块实现文件中 include，不得泄露到公共头文件

## 当前 v0（E6 / PR 9）

- `EditorGizmo`：ImGuizmo translate/rotate/scale adapter。公共接口接收 world-space matrix
  + parentWorld matrix，内部处理 local↔world 转换；ImGuizmo API 仅在实现文件中调用。
- `EditorViewGizmo`：ImGuizmo 方向导航 cube 控件。
- `EditorViewportRect`：viewport 区域尺寸/位置数据类型，供 gizmo 定位使用。
- ImGuizmo 当前为 STUB（`extern/imguizmo/ImGuizmo.h` 仅头文件占位）。
  完整链接需要上游 ImGuizmo 源文件；在那之前 link 只有头文件，无实现。
