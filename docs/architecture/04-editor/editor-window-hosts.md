---
id: editor-window-hosts
layer: 12
title: Editor Window Hosts
status: planned
group: tools
cmake_targets: []
depends_on: [core, platform, application, imgui-backend, dgui, ui-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# L12: Editor Window Hosts

## 职责

Editor Window Host runtime 是正式 Editor 对 native 主窗口和辅助窗口的产品级 owner。它把稳定
`EditorWindowHostId` 映射到 typed platform viewport/window identity，选择 host kind，提交 Duct chrome
hit-test，执行 close/return/hide transaction，并协调 supplemental presentation target 的创建、resize、
present、fault 和 retirement。

它不拥有 pane 内容、业务文档、dock node native ID 或 DGUI native payload；DGUI 只借用 host scope 并
返回 typed topology/geometry facts。

## 当前源码基线

当前正式 Editor 仍只有 Primary Editor Host 产品路径，但辅助 host 基础已经闭合：Application 使用
`CrossWindowDrag` + `MultiViewportPolicy::Required`，`DguiAuxiliaryHostWindowScope` 强制独立、无系统装饰的
typed viewport，`EditorWindowHostRuntime` 管理 per-window chrome/close transaction，Product UI Host 只用
typed viewport identity 提交 custom chrome、hit-test 与 window action。`EditorRenderPath` 继续拥有 Application
supplemental presentation contract。Workspace/Tool reducer 尚未消费这套 runtime，因此 detach/redock、正式
辅助窗口可见路径和持久化仍是后续任务，不能把基础单测写成产品完成。

## Host kinds

```text
PrimaryEditor
  Primary Duct Chrome
  Global commands + Workspace Tab Strip
  Active Workspace bar/backdrop/dock tree
  Global status

Workspace
  Compact Duct Workspace Chrome
  Workspace Tab Strip
  Active Workspace bar/backdrop/dock tree
  Optional workspace-local status

Tool
  Compact Duct Tool Chrome
  Workspace Backdrop
  Pane Dock Tree
```

Primary host 永远存在。即使全部 Workspace 被移出，Primary 仍显示 workspace drop target 和
`Restore Scene` / `Restore All`。Workspace Host 可容纳一个或多个 workspace tabs；Tool Host 可容纳
一个 pane 或 pane tab/split group。单个 workspace/pane tab 也保持可见，确保始终存在 drag-back handle。

## 三种 drag handle

| 起点 | 唯一语义 |
|---|---|
| Workspace tab | 移动整个 Workspace instance，或创建/合并 Workspace Host |
| Pane tab | 在 dock tree/host 间移动一个 Pane instance，或创建 Tool Host |
| Window chrome caption | 只移动 native platform Window |

Viewport canvas、gizmo、Inspector body、Hierarchy row、scrollbar、splitter、toolbar 和普通空白不是 window
drag handle。Workspace payload 不能被 pane dock target 接受，pane payload 也不能修改 workspace tab order。

## 创建、显示与销毁

辅助 host 创建必须是显式可失败 transaction：先验证 product target 和 budget，再创建 host/platform
viewport/presentation resources，完成 Duct chrome 与 dock root 初始化后才允许 source 提交 removal。
任一步失败都销毁未发布资源并保留 source state。

Host close 语义：

- Workspace Host：将所有 Workspace 按稳定顺序返回 Primary，提交成功后销毁空 host；
- Tool Host：隐藏 hosted panes、保存 return anchors/UI state，提交成功后销毁空 host；
- Primary Host：走正式 application close workflow，不能由空 topology 自动销毁。

平台 Window 和 GPU target 的 retirement 由 Application/backend lifecycle 证明完成；产品 reducer 不把
“已从 tab 列表移除”当成 GPU/native 资源已经安全释放。

## Duct chrome

所有可见 host chrome 都由 Duct 绘制，稳定产品状态不允许出现默认 Dear ImGui title bar 或可见系统装饰。
辅助窗口使用 `CustomEditorChrome` native mode，同时保留平台 hit-test 能力：caption drag、resize edges/corners、
double-click maximize、Windows Snap Layout（可用时）、system menu、focus、Z-order、DPI 和 native shadow。

Primary chrome 保留品牌、主菜单、document/project 信息和 min/max/close。Workspace chrome 提供紧凑
workspace identity 与 min/max/close。Tool chrome 提供 context、Return All、max/close，不提供默认
minimize action。

Chrome 属于 Window Host，不属于 pane。一个包含 Hierarchy 与 Inspector 的 Tool Host 只有一套平台
chrome 和两个 pane regions。

## DPI、focus 与呈现

每个 host 必须通过 typed `DguiPlatformViewportId` / `platform::WindowId` facts 提供 logical extent、DPI、
active/focused 和 primary/auxiliary 分类；public editor header 不暴露 `ImGuiViewport`、`ImGuiID`、HWND 或
SDL native handle。

Pane surface 使用当前 host 的 resolved DPI/style snapshot。跨 100%/150% monitor 后，失效 generation
必须重建 font/icon/texture binding，禁止复用旧 binding 或静默按主窗口 DPI 绘制。

辅助 target 的 create/resize/acquire/present fault 是 host-local typed fact。可恢复 fault 不得令 Primary
不可用；budget exhaustion 和不可恢复 fault必须显式报告，不允许降级成无呈现但仍显示“成功 detached”。

## 与 DGUI 的边界

DGUI 管理每个 host 内的 pane dock tree、pane window scope、semantic node/topology event 和 scoped opaque
layout blob。Window Host runtime 管理 host identity、平台窗口策略、Duct chrome、close semantics 和产品
transaction。

DGUI 不能创建 Workspace instance、决定 Workspace tab order、执行 host close workflow或持久化产品
document。产品层不能读取 native dock node、伪造 viewport identity、合成 ini payload 或在 surface 中直接
调用 platform API。

## 持久化与恢复

versioned product layout 保存 host kind、stable identity、window placement/monitor intent、workspace/pane
membership 和 return policy；DGUI 为每个 Workspace/Tool dock root提供独立 opaque scoped blob。

恢复时先创建产品 host 和 instance，再尝试 scoped dock restore。无效 monitor/DPI/window placement按
明确 recovery policy 夹取到可用 work area；无效 native blob回到对应确定性 preset并产生 diagnostic。
不得把旧 raw native payload 解释为产品 topology，也不得保留半恢复辅助窗口。

## 验证

- reducer tests：workspace detach/redock/host close、tool close、empty-primary、失败回滚与顺序保持；
- DGUI/backend tests：typed viewport identity、supplemental target lifecycle、close/redock retirement、budget
  和 fault isolation；
- chrome tests/manual gate：active/inactive、caption exclusion、resize、maximize、Snap Layout、mixed DPI；
- visual matrix：`secondary-window-active`、`secondary-window-inactive`、`secondary-window-dpi150`、
  `workspace-host-closed`、`tool-host-closed` 等 scenario 从 `planned` 变为 implemented 前必须具有真实产品
  路径证据和用户批准 baseline。
