# Editor Workspace 剩余实施计划

> 状态：主窗口 Dock 已实现并通过人工验收。当前只剩 M4 Native Floating Windows，尚未开始。
>
> 架构裁决：
> [`duct-editor-dock-architecture.svg`](../reference/editor-workspace/duct-editor-dock-architecture.svg)，
> SHA-256：`3B191D2311ECA9342A8D40C5AC39F51D5B96655535B5B13DD1D804E1AE460328`。
>
> 架构正文：[`editor-workspace-runtime.md`](../architecture/04-editor/editor-workspace-runtime.md)。
> 产品行为：[`editor-workspace-product-logic-plan.md`](editor-workspace-product-logic-plan.md) 与
> [`control-catalog.md`](../reference/editor-ui/control-catalog.md)。

## 1. 当前已闭环的产品路径

```text
startup registration
  -> FrozenEditorPaneRegistry
  -> EditorWorkbench owns EditorWorkspaceSession
  -> EditorProductSurface
  -> ComposeEditorWorkspaceFrame
  -> typed intents
  -> clone Accepted -> Candidate
  -> Apply -> Normalize -> Validate -> Scene Policy -> Geometry
  -> Prepared Proposal
  -> Preview / atomic Commit
  -> editor_workspace.json
```

主窗口已具备并通过人工验收：

- Reset、Pane Tab 激活/拖动/重排；
- 同类别 Pane Leaf 的 Tab 合并、精确插入和局部四向 Split；
- Pane Group Drag；
- Viewport 直接宿主的 Panel/Utility 左右 Dock；
- Bottom Strip 缺席时通过 Utility Viewport Bottom 重建默认底栏；
- Bottom Strip 四种横向 span、整体收起/展开和记忆高度；
- 100%、125%、150% UI Scale 下统一的逻辑坐标命中与 Preview；
- `editor_workspace.json` 当前 schema 的原子读写和 Reset。

普通指针拖动只发布同类别 Pane Leaf 与 Viewport Target。Main Work Area / Workspace Target 仅供 Show、
Reset、Recovery 和默认布局等内部命令。Bottom Strip 四宽度只由专用 Span Grip 修改。

## 2. 当前不实施的范围

以下能力不属于主窗口 Dock，不得顺手接入：

- native floating window；
- `MultiViewportPolicy::Required`；
- 跨 OS window 的输入、拖放与 DPI 路由；
- Tool Station redock 或 floating；
- plugin hot reload / unload；
- 第二套布局 owner、native topology capture 或 DGUI DockNode 持久化。

## 3. M4 启动前置条件

M4 只有在用户明确授权后才能开始。开始前必须重新核对：

1. `editor-window-hosts.md` 的 Application/backend owner 与错误合同；
2. 每个 native host 的 Window、presentation target、DPI、事件路由和 GPU-safe retirement；
3. 产品 `floatingRoots` 与 native host 一一映射，但 Session 仍是唯一产品 topology owner；
4. 跨窗口 Preview 与 Commit 使用同一个 Prepared Proposal；
5. host 创建、present、resize 或 retire 失败时，Accepted 保持有效且错误可诊断；
6. 当前 schema 是否足以保存浮窗产品矩形与树；若合同需要变化，先独立裁定 schema。

任一前置合同无法从代码和架构文档证明时，停止实施并汇报，不猜测平台行为。

## 4. M4 分段路线

### M4-A：单浮窗 Host 闭环

- 只支持把一棵已存在的产品 floating root 映射到一个 native host；
- Application/backend 独占 Window、presentation、DPI、event 与 retirement；
- Workspace Session 不保存 native handle；
- 关闭 host 的产品语义必须在实现前由用户确认。

自动 Gate：host 生命周期、DPI resize、presentation failure、device loss/retirement 的定向测试。

人工 Gate：单 Pane 浮出、移动、缩放、关闭、重启恢复；主窗口交互不得回归。

### M4-B：跨窗口 Dock 事务

- Pane Tab 和 Pane Group 可以跨主窗口与 floating host 命中；
- target、highlight、Preview 与 release Commit 仍由 Session 的 Prepared Proposal 驱动；
- 无合法 host 或 target 时不猜测落点；
- 源窗口在 Commit 前不提前拆树，失败时 Accepted 不变。

自动 Gate：主窗口↔浮窗、浮窗↔浮窗、取消、stale revision、host 中途失效。

人工 Gate：单 Pane、Tab Group、局部 Split 和合并的双向跨窗口流程。

### M4-C：持久化与多显示器收口

- 保存产品 floating root、逻辑矩形和必要显示器定位语义；
- DPI、任务栏或显示器变化只做平台适配，不静默覆盖用户确认的产品布局；
- 加载失败保留原文件并进入确定性默认 Workspace；
- 不保存 native window ID、swapchain、DGUI/ImGui ID 或 DockNode。

自动 Gate：多 DPI、显示器缺席、非法矩形、schema validation、atomic write failure。

人工 Gate：重启、显示器断开/重连、跨 DPI 移动与布局恢复。

## 5. 每段执行协议

1. 开始前对齐 SVG、架构正文和产品合同；发现冲突先停下汇报。
2. 每段只实现本节范围，不把下一段基础设施夹带进来。
3. 自动测试通过后启动正式 Editor，明确提醒用户进行人工交互验收。
4. 用户明确通过后才提交该段；未通过时只修当前段。
5. 生产代码、注释、测试和诊断使用领域命名，不出现阶段号、`V1/V2`、`New/Old` 或兼容命名。

## 6. 完成条件

- Frozen Registry、Session、Policy、Geometry、Composition 与 platform host 的所有权没有重叠；
- main-window 与 floating 都只有一份 Accepted product topology；
- Preview = Commit，失败不产生半提交；
- DPI 与 native host rebuild 不重建或覆盖产品 Session；
- 当前 schema、错误合同、自动测试和人工 Gate 全部有可核对证据；
- 正式 Editor 主窗口已通过的 Dock 交互没有体验回归。
