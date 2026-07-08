# labs/ui/ — UI 实验域

`labs/ui/` 只放 UI 相关的隔离实验入口。这里的代码仍然遵守 `labs/` 总规则：
只向下依赖 `engine/`，产品代码不得反向 include lab。

| Lab | 状态 | 目的 |
| --- | --- | --- |
| `dgui_lab` | opt-in executable | DGUI / theme / icon / widget / visual budget QA。它继承旧 `ui_lab` 的 QA 职责，但不承载产品 Workbench 或 authoring workflow。 |
| `authoring_tool_reference_shell` | opt-in executable | UI Authoring Tool Reference Shell。只冻结 DGUI/UI authoring 工具外壳的布局、颜色、面板组织和交互节奏，不是正式 Workbench。 |

`dgui_lab` 是显式 QA harness；`authoring_tool_reference_shell` 是工具外壳样板间。
两者都不是 editor-app 或 runtime-app 交付物，也不能把 lab 内实现直接接入产品面。
