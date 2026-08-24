# Editor Workspace Reference

## 最高架构裁决

[`duct-editor-dock-architecture.svg`](duct-editor-dock-architecture.svg) 是 Editor Dock 的最终架构总图。

- 裁决日期：2026-08-21
- SHA-256：`F590E0044A86E7071EA7D66A951FC37FA95C7B672450D420D9E88F5A7BB6EC34`
- 状态：Approved

当旧代码、旧计划、旧测试或历史提交与该图冲突时，以该图为准。不得为冲突的旧实现建立兼容层、迁移器、
双读写或 feature flag；应删除冲突实现并按图中的唯一 owner、二叉产品树、Scene Policy、Session 事务和
Immediate Dock View 重建。

产品交互细节继续以 `docs/plans/editor-workspace-product-logic-plan.md` 为准；该图裁决实现架构和所有权。
数据流（Registry / Session / Policy / Geometry / Dock View）以
`docs/architecture/04-editor/editor-workspace-runtime.md` §1.1 的总图为准。
