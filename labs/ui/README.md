# labs/ui/ — UI 实验域

`labs/ui/` 只放 UI 相关的隔离实验入口。这里的代码仍然遵守 `labs/` 总规则：
只向下依赖 `engine/`，产品代码不得反向 include lab。

| Lab | 状态 | 目的 |
| --- | --- | --- |
| `dgui_lab` | opt-in executable | DGUI / theme / icon / widget / visual budget QA。它继承旧 `ui_lab` 的 QA 职责，但不承载产品 Workbench 或 authoring workflow。 |
| `workbench_lab` | opt-in executable | UI Authoring Workbench 第一批入口。当前支持 Button Component `.ductwidget` v1 的 New / Open / Save / Validate / DGUI Canvas preview。 |

`dgui_lab` 是显式 QA harness；`workbench_lab` 是 asset-centric authoring 工具路线的隔离入口。两者不能共享产品 workflow state，也不能把 lab 内实现直接当作 editor-app 交付物。
