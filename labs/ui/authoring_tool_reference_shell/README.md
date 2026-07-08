# authoring_tool_reference_shell - UI Authoring Tool Reference Shell

本目录是 DGUI/UI Authoring 工具外壳的视觉参考 executable。它冻结当前样板间的布局、
颜色、面板组织和交互节奏，供后续正式 UI Authoring Workbench 开发时参考。

它不是正式 Workbench 架构基础，也不是 DGUI runtime UI、Duct Engine 产品 UI 或
editor-app UI 的风格规范。

## 当前状态

- 参与 `DUCT_BUILD_LABS=ON` CMake，target 为 `ui_authoring_tool_reference_shell`。
- 提供独立 `main()`、render path、runtime host 和 app state。
- 使用 lab-private shell state 绘制 Menu Bar、Tool Bar、Library、Canvas、Inspector、
  Hierarchy、State Matrix、Diagnostics 和 Status Bar。
- 启动时默认最大化 OS 窗口；不是 exclusive fullscreen。
- Windows 本地看壳优先使用 `development` preset；Debug 裸 exe 仍依赖本机 MSVC
  Debug CRT，普通 Explorer 启动可能报缺少 `MSVCP140D.dll` / `ucrtbased.dll`。
- 仍保留 `.ductwidget` / Button / DGUI preview 占位内容，只用于让参考壳有可观察内容，
  不构成 production authoring contract。

## 固定边界

- 只作为 visual reference shell / reference executable。
- 不继续承诺 Button Component authoring 闭环。
- 不承诺 DGUI Canvas preview 是未来正式工具的实现方案。
- 不实现 Surface Composer、Style Kit、Mock Data、Binding 或 Handoff Contract。
- 不让 editor-app 或 runtime-app 消费本 lab。
- 正式 UI Authoring Workbench 后续另起入口；本目录只保留为样板间。

## 可参考内容

- 工具型 UI 的布局骨架与面板命名。
- Cursor-black 背景、灰黑面板、Half-Life orange accent 的 authoring tool 视觉方向。
- Canvas / side panel / bottom panel 的比例、分隔条和受限 resize 行为。
- 只在 Canvas artboard 中预览目标 UI，工具壳本身不代表 DGUI runtime 风格。
