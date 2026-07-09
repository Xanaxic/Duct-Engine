# UI Tool Shell Reference

`ui_tool_shell_reference` 是 **未来 UI Workbench / 设计工具外壳** 的视觉参考 executable。
它记录工具壳的布局、颜色、面板组织和交互节奏，只作未来 workbench 的视觉 brief。

## 定位

- 代码位置：`labs/ui/tool_shell_reference/`
- CMake target：`ui_tool_shell_reference`
- 构建方式：`DUCT_BUILD_LABS=ON` 下的 opt-in lab executable
- 生命周期：lab-private、可替换、可删除，不进入 editor-app 或 runtime-app 产品路径

## 明确不是

- 不是 Duct Engine 产品 UI reference。
- 不是 editor-app UI reference。
- 不是 DGUI runtime UI reference。
- 不是正式 UI 设计器 / Workbench 的架构基础。
- 不是 `.ductwidget`、组件资产、Canvas preview 或 handoff contract 的生产承诺。
- 不是当前产品主线入口。

## 可以参考

- 区域命名：Menu Bar、Tool Bar、Library、Canvas、Inspector、Hierarchy、State Matrix、
  Diagnostics、Status Bar。
- 布局节奏：中心 Canvas 优先，左右工具面板受限 resize，底部工具面板不无限挤压主区域。
- Canvas 规则：目标 UI 只在 Canvas artboard 中预览；工具壳 chrome 不代表引擎产品 UI 风格。
- 视觉方向：Cursor-black 应用背景、灰黑工作面板、Half-Life orange accent。

## 后续使用规则

若未来重新评估独立 UI Workbench 产品，可以参考本壳的外观与面板组织，但必须重新建立真实产品入口、
状态模型、资产工作流、预览边界和持久化 contract。不得把本 lab 的 app state、render path
或占位内容直接当作正式工具架构。

当前引擎产品主线仍是：

1. 硬化 DGUI foundation
2. 扩展 certified widgets
3. 在 `editor-app` 手搓真实产品面
