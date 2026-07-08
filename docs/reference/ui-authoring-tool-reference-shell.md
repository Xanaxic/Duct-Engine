# UI Authoring Tool Reference Shell

`ui_authoring_tool_reference_shell` 是 DGUI/UI authoring 工具外壳的视觉参考 executable。
它记录当前样板间的布局、颜色、面板组织和交互节奏，供后续正式 UI Authoring Workbench
开发时参考。

## 定位

- 代码位置：`labs/ui/authoring_tool_reference_shell/`
- CMake target：`ui_authoring_tool_reference_shell`
- 构建方式：`DUCT_BUILD_LABS=ON` 下的 opt-in lab executable
- Windows 本地看壳：优先使用 `development` preset 构建输出；Debug 裸 exe 仍依赖本机
  MSVC Debug CRT，普通 Explorer 启动可能报缺少 `MSVCP140D.dll` / `ucrtbased.dll`
- 生命周期：lab-private、可替换、可删除，不进入 editor-app 或 runtime-app 产品路径

## 明确不是

- 不是 DGUI runtime UI reference。
- 不是 Duct Engine 产品 UI reference。
- 不是 editor-app UI reference。
- 不是正式 Workbench 的架构基础。
- 不是 `.ductwidget`、Button authoring、Canvas preview 或 handoff contract 的生产承诺。

## 可以参考

- 区域命名：Menu Bar、Tool Bar、Library、Canvas、Inspector、Hierarchy、State Matrix、
  Diagnostics、Status Bar。
- 布局节奏：中心 Canvas 优先，左右工具面板受限 resize，底部工具面板不无限挤压主区域。
- Canvas 规则：目标 UI 只在 Canvas artboard 中预览；工具壳 chrome 不代表目标 UI 风格。
- 视觉方向：Cursor-black 应用背景、灰黑工作面板、Half-Life orange accent。
- 交互节奏：工具按钮、筛选、状态切换、矩阵反馈和 diagnostics 均服务 authoring tool shell，
  不外推到 DGUI runtime。

## 后续使用规则

正式 UI Authoring Workbench 可以参考本壳的外观与面板组织，但必须重新建立真实产品入口、
状态模型、资产工作流、预览边界和持久化 contract。不得把本 lab 的 app state、render path
或占位 `.ductwidget` 行为直接当作正式工具架构。
