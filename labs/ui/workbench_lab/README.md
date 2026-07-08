# workbench_lab — UI Authoring Workbench

本目录是 UI Authoring Workbench 的隔离入口。当前第一批只做 Button Component authoring
闭环：创建、编辑、DGUI Canvas preview、保存、重新打开和验证 `.ductwidget` v1。

## 当前状态

- 参与 `DUCT_BUILD_LABS=ON` CMake，target 为 `ui_workbench_lab`。
- 提供独立 `main()`、render path、runtime host 和 app state。
- 使用 `engine/tools/ui_authoring` 的 `.ductwidget` v1 authoring model。
- Preview UI 只在 Canvas 区域通过 DGUI 绘制当前 Button Component。
- 不复用 `dgui_lab` 的 DGUI QA window/router/app state 作为产品壳。

## 当前边界

- 只支持 Component / Button `.ductwidget`。
- 只提供文本路径 Open / Save；native file dialog 留给后续。
- 不实现 Surface Composer、Style Kit 完整编辑、Mock Data、Binding 或 Handoff Contract。
- 不让 editor-app 消费 `.ductwidget`；本批只验证 authoring route。
