# workbench_lab — UI Authoring Workbench 占位

本目录是未来 UI Authoring Workbench 的隔离实验位置。当前只定义边界，不实现代码。

## 当前状态

- 不参与 CMake。
- 不提供 `main()` 或 executable。
- 不定义 UI asset schema、validation、preview adapter、export/handoff contract。
- 不复用 `dgui_lab` 的 DGUI QA window/router/app state 作为产品壳。

## 后续进入条件

WorkBench 第一批实现前，必须先明确：

- UI asset 的最小持久格式和版本策略。
- validation owner 与错误报告方式。
- DGUI preview adapter 的输入/输出边界。
- 产物交给 editor/runtime 的 handoff contract。
