# tool_shell_reference - Future Workbench Tool Shell Reference

本目录是 **未来 UI Workbench / 设计工具外壳** 的视觉参考 executable。
它冻结工具壳的布局、颜色、面板组织和交互节奏，只作未来 workbench 的视觉 brief。

它 **不是** Duct Engine 产品 UI 参考，也不是 editor-app / DGUI runtime 的风格规范。

## 当前状态

- 参与 `DUCT_BUILD_LABS=ON` CMake，target 为 `ui_tool_shell_reference`。
- 提供独立 `main()`、render path、runtime host 和 app state。
- 使用 lab-private shell state 绘制 Menu Bar、Tool Bar、Library、Canvas、Inspector、
  Hierarchy、State Matrix、Diagnostics 和 Status Bar。
- 启动时默认最大化 OS 窗口；不是 exclusive fullscreen。
- 不再依赖 `.ductwidget` / 组件文档模型；占位内容只服务视觉节奏。

## 固定边界

- 只作为 future workbench tool shell 的 visual reference。
- 不是 Duct Engine 产品 UI、editor-app UI 或 DGUI runtime UI 的参考。
- 不实现真实文档读写、组件资产、Surface Composer、Style Kit、Mock Data、Binding 或 Handoff。
- 不让 editor-app 或 runtime-app 消费本 lab。
- 当前引擎产品主线仍是：DGUI foundation → certified widgets → `editor-app` 手搓产品面。

## 可参考内容

- 工具型 UI 的布局骨架与面板命名。
- Cursor-black 背景、灰黑面板、Half-Life orange accent 的 tool shell 视觉方向。
- Canvas / side panel / bottom panel 的比例、分隔条和受限 resize 行为。
- 目标 UI 只在 Canvas artboard 中预览；工具壳 chrome 不代表引擎产品 UI 风格。
