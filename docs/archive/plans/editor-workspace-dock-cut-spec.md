# Editor Workspace Dock 直接宿主实施规格

> 状态：Completed。普通 Dock 直接宿主实现已通过自动测试与人工验收；本文仅保留实施记录，不再作为
> 活跃架构或产品合同引用。

## 1. 所有权与数据流

实现保持以下唯一路径：

```text
Composition typed intent
  -> EditorWorkspaceSession
  -> direct host hit (same-category PaneLeaf | Viewport | none)
  -> clone Accepted
  -> Apply -> Normalize -> Validate -> Policy -> Geometry
  -> PreparedProposal
  -> Preview / atomic Commit
```

Session 是唯一交互和布局 owner。Geometry 只提供无状态矩形；Policy 只判定；Composition 只绘制和回传
typed intent。

## 2. 代码边界

- `editor_workspace_session.*`：直接宿主命中、Tab/Group 共用提案规则、无宿主清空反馈。
- `editor_workspace_intent.h`：普通 move intent 不携带范围计时；Bottom Strip Grip 保留真实帧时间。
- `editor_workspace_geometry.*`：保留 typed target 和内部命令需要的几何能力，不决定普通手势宿主。
- `editor_scene_workspace_policy.*`：保留内部 main work area / Workspace typed 能力；普通手势入口不发布它们。
- `editor_workspace_composition.cpp`：只转发 pointer、destination 和 revision；不保存宿主或计时状态。

普通 Dock 不保留 candidate scope、active scope、等待时间、滞回、跨类透明穿透或 main work area /
Workspace 外层 fallback。`SceneDockMainWorkAreaTarget`、`SceneDockWorkspaceTarget` 与
`mainWorkAreaRoot` 保留给 Show、Reset、Recovery 和默认布局。

## 3. 验收结果

- Tab 和 Group 在 Viewport 上只发布类别允许的目标。
- Viewport 左 / 右 Preview 与提交矩形一致；左侧始终位于 Tool Station 内侧。
- 跨类别 PaneLeaf 对 Tab 和 Group 都返回空目标、空 Preview，release 不增加 revision。
- 已有 Bottom Strip 时 Viewport 不发布 Bottom；底栏缺席时 Utility Viewport Bottom 重建默认 span。
- 同类 leaf 合并、局部 Split、Tab 顺序和 Bottom Strip Grip 四宽度回归通过。
- 100%、125%、150% UI Scale 下 target hit 与 Preview 坐标使用同一逻辑尺度合同。
