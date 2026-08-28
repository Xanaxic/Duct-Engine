# Editor Workspace Dock 直接宿主实施规格

> 本规格只负责普通 Pane Tab / Pane Group Dock 的可预测性收口，不扩展浮动窗口、Tool Station 或新的
> 布局模板。

## 1. 所有权与数据流

实现必须保持 SVG 定义的唯一路径：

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

不得保留普通 Dock 的 candidate scope、active scope、`50 ms`、`6` logical px 滞回、跨类透明穿透或
main work area / Workspace 外层 fallback。`SceneDockMainWorkAreaTarget`、`SceneDockWorkspaceTarget` 与
`mainWorkAreaRoot` 不删除，因为 Show、Reset、Recovery 和默认布局仍有真实消费者。

## 3. 自动验收

- Tab 和 Group 在 Viewport 上只发布类别允许的目标。
- Viewport 左 / 右 Preview 与提交矩形一致；左侧始终位于 Tool Station 内侧。
- 跨类别 PaneLeaf 对 Tab 和 Group 都返回空目标、空 Preview，release 不增加 revision。
- 已有 Bottom Strip 时 Viewport 不发布 Bottom；底栏缺席时 Utility Viewport Bottom 重建默认 span。
- 同类 leaf 合并、局部 Split、Tab 顺序和 Bottom Strip Grip 四宽度回归通过。
- 100%、125%、150% UI Scale 下 target hit 与 Preview 坐标使用同一逻辑尺度合同。

## 4. 停止条件

- 为恢复外侧布局重新引入隐形走廊、停留时间或透明穿透。
- Composition 或 Geometry 保存第二份宿主状态。
- Preview 和 Commit 使用不同 Candidate。
- 自动测试通过后继续提交或扩展下一批，而未等待人工验收。
