---
id: imgui-backend
layer: 7
title: ImGui Backend
status: v0
path: engine/ui/imgui_backend/
group: editor-ui
cmake_targets: [duct_imgui_backend]
depends_on: [core, rendering-rhi, platform]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L7: ImGui Backend

## 职责

通过平台抽象层消费事件和窗口信息、通过 RHI 抽象层渲染，将 Dear ImGui 集成进引擎。
绝不直接包含 SDL3 或 Vulkan 头文件。
提供 ImGui 上下文初始化、每帧 NewFrame/Render 调用以及
字体 Atlas 上传。

## 约束

- 禁止包含 `engine/rendering/vulkan/` 内部头文件
- 禁止包含 SDL3 平台实现头文件（`engine/platform/sdl3/`）
- 禁止调用 sdl3-binding 或 vulkan-binding ImGui 后端；
  E0 批次无任何 ImGui API 调用
- Dear ImGui 本体是 editor-ui 栈的 public UI substrate；SDL/Vulkan official backend 头
  (`imgui_impl_*` / `backends/imgui_impl_*`) 仍然禁止

## E0 状态

骨架已建立，无任何实现。下一步：E1 批次接入平台输入 + RHI 渲染。
