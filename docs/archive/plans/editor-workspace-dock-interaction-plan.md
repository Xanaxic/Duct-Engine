# Editor Workspace Dock 交互收口

> 状态：Completed。普通 Dock 直接宿主规则已通过人工验收；本文仅保留验收记录，不再作为活跃架构或
> 产品合同引用。

## 1. 用户可见规则

普通 Pane Tab 和 Pane Group 拖动遵循直接宿主：指针在哪个可接收宿主上，就只显示该宿主的目标；没有
合法宿主就没有目标。用户不需要理解 main work area、Workspace scope、边缘走廊、等待时间或滞回。

### 同类别 Pane Leaf

- Utility 只与 Utility 交互；Panel 只与 Panel 交互。
- 中心目标合并为 Tab；左、右、上、下目标局部切开该叶子。
- Tab Strip 上按指针位置重排或插入。
- 目标能否出现由两侧 usable minimum、Viewport minimum 和 Split 深度共同决定。

### Viewport

- Panel：左、右。
- Utility：左、右；仅当 Bottom Strip 不存在时额外显示下。
- 左停靠固定在 Tool Station 内侧，即 Tool Station 与 Viewport 之间。
- Viewport 不提供中心合并和顶部目标。

### 无宿主

指针位于跨类别 Pane、Tool Station、普通工作区空白或窗口边缘时，不显示普通 Dock Target，不透明穿透
到更外层，也不在 release 时猜测落点。离开当前宿主后，旧 Target、highlight 和 Preview 立即清除。

## 2. Bottom Strip

- 已存在 Bottom Strip 时，Utility 可以回到底栏同类叶子合并或局部 Split；Viewport 不再显示 Bottom。
- Bottom Strip 缺席时，Utility 可通过 Viewport Bottom 重建默认 `[L + V]` 底栏。
- 四种横向宽度 `[V]`、`[L + V]`、`[V + R]`、`[L + V + R]` 只由 Bottom Strip Grip 修改。
- Grip 是独立手势：按住 `250 ms` 或超过统一拖动阈值后显示四个目标；普通 Dock 不复用这段等待。

## 3. Preview 与提交

- 每个 Target 绑定已经通过 Apply、Normalize、Structure Validate、Scene Policy 和 Geometry 的
  Prepared Proposal。
- highlight、Preview 和 release 提交使用同一个 Prepared Proposal。
- Preview 精确显示提交后的全部受影响区域、splitter 和 Tab 插入槽；没有 Prepared Proposal 就取消。

## 4. 人工验收结果

- Panel Tab 拖到 Viewport 只出现左、右，左侧结果始终在 Tool Station 内侧。
- Utility Group 拖到 Viewport 时，已有底栏只出现左、右，两侧均可稳定命中并提交。
- Utility / Panel 跨类覆盖不出现目标，放手不改变布局。
- 同类 Pane Leaf 的中心合并、四向局部 Split 与 Tab 重排保持一致。
- 底栏缺席时，Utility 可通过 Viewport Bottom 重建默认底栏。
- Bottom Strip Grip 四宽度保持 Preview = Commit。
