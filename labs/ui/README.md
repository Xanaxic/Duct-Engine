# labs/ui/ — UI 实验域

`labs/ui/` 只放 UI 相关的隔离实验入口。这里的代码仍然遵守 `labs/` 总规则：
只向下依赖 `engine/`，产品代码不得反向 include lab。

| Lab | 状态 | 目的 |
| --- | --- | --- |
| `dgui_lab` | opt-in executable | DGUI / theme / icon / widget / visual budget QA。它继承旧 `ui_lab` 的 QA 职责，但不承载产品 Workbench 或独立 UI 设计器。 |
| `tool_shell_reference` | opt-in executable | 未来 workbench 工具壳视觉 brief。不是 Duct Engine 产品 UI 参考，也不是正式产品入口。 |

`dgui_lab` 是显式 QA harness；`tool_shell_reference` 只服务未来 workbench 视觉 brief。
两者都不是 editor-app 或 runtime-app 交付物，也不能把 lab 内实现直接接入产品面。

当前产品主线是：DGUI foundation → certified widgets → `editor-app` 手搓产品面。
