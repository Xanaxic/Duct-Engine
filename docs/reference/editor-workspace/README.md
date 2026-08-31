# Editor Workspace Reference

[`duct-editor-dock-architecture.svg`](duct-editor-dock-architecture.svg) 是 Editor Dock 当前运行时合同总图。

它统一表达：

- `EditorWorkspaceSession` 的唯一状态所有权；
- Tool Station 永久最左的固定拓扑，以及 Main、Left Side、Right Side、Bottom Strip 的容器身份；
- Viewport 内 Local L/R/B 与 Outer L/R/B 六个固定目标；
- Local `24 x 24`、Outer `32 x 32`、统一 `40 x 40` hit rect 的尺寸合同；
- Pane target 的容器内 Split / Merge；
- Bottom Strip 四状态 Target `32 x 32`、coverage/collapsed/rememberedHeight 的独立性；
- Outer Side Dock 与 coverage 的原子联动；
- Prepared Proposal、Preview=Commit 与当前唯一 persistence schema；
- Primary 与 Floating Tool Window 共用同一 Pane topology；
- Pane Tab/Group detach、跨宿主 redock、compact Chrome、placement 与 native owner 生命周期。

关联文档：

- 架构与状态：
  [`editor-workspace-runtime.md`](../../architecture/04-editor/editor-workspace-runtime.md)
- 原生窗口宿主：
  [`editor-window-hosts.md`](../../architecture/04-editor/editor-window-hosts.md)
- 产品交互：
  [`editor-workspace-product-logic-plan.md`](../../plans/editor-workspace-product-logic-plan.md)
- 实施与验收：
  [`editor-workspace-implementation-plan.md`](../../plans/editor-workspace-implementation-plan.md)
- 控件视觉：
  [`control-catalog.md`](../editor-ui/control-catalog.md)
- 当前代码事实：
  [`CODEBASE_REALITY.md`](../../architecture/CODEBASE_REALITY.md)

图与文字只定义当前合同，不代替构建、自动测试和正式 Editor 人工验收证据。
