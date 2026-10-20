---
id: editor-widgets
layer: 9
title: Editor Widgets
status: v1
path: engine/ui/editor_widgets/
group: editor-ui
cmake_targets: [duct_editor_widgets]
depends_on: [core, ui-theme, ui-runtime, dgui]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: n/a
  versioned-persistent-format: n/a
  components-pure-data: n/a
---

# L9: Editor Widgets

## 职责

`duct_editor_widgets` 是 editor-specific semantic widget layer。它把 DGUI primitives 组合成
panel header、button、row/card、toolbar/scrollbar、feedback/modal、window chrome、command menu
等有正式消费者的控件，并返回本帧 interaction result。它不拥有页面状态、command execution、Project
Manager IO、document dirty state 或 native context。

## Public boundary

- public headers 只消费活动 `Frame` / 借用 `Context`、`ui_theme` roles、Duct-owned
  desc/result 和 opaque `UiTextureHandle`；不得暴露 `UiDrawContext`、DGUI internals 或 native
  types。
- implementation 可以依赖 `duct_dgui`，但禁止 `<imgui.h>`、native flags/id、draw list、font
  pointer、gizmo source 或 raw texture conversion。
- 无 theme/icon/font/active window、非法 desc、disabled action 或无效 action id 均显式返回
  `Result`；disabled 控件不产生 click。
- widget 不保存 texture id、row index、path hash 或 workflow identity；稳定身份属于 product
  model/registry。

## 当前组合

| 语义 | 责任 |
| --- | --- |
| `Button` | canvas-rect action button；按目录区域 kind 分皮 |
| `ColorPicker` | 线性 RGB / HSV / HDR 调色弹层；返回 Begin / Change / Apply / Cancel，预览回滚与 Undo 仍归属性编辑会话 |
| `DuctCheckbox` | canvas-rect Checkbox 视觉核心；投影 checked / unchecked / indeterminate，不拥有产品值或行命中 |
| `NumberField` / `ColorPicker` | Inspector 与颜色弹层共用的 canvas-rect 数值 recipe；DGUI NumberEdit 拥有输入会话，recipe 拥有轴字母、单位、Body 字体与 Inset/hover 视觉；颜色弹层预览会话和 Apply/Cancel 保持独立 |
| `Row` / `Card` | canvas-rect selectable chrome；PM Project/Template 使用目录登记的区域 recipe，surface 保留领域内容与选择状态 |
| `FeedbackBanner` | §2.1 canvas-rect 的 Editor UI 帧恢复诊断 recipe；只拥有纯显示 Banner 内部视觉 |
| `PanelHeader` / `StructuredModal` | canvas PanelHeader 与 structured modal shell |
| `Toolbar` | editor toolbar composition |
| `WindowChromeButtonStrip` / `WindowChromeButton` | window chrome geometry 与本帧交互；按 ProjectManager / MainWindow / ToolWindow 分区复用 canvas recipe，并显式接收产品级 interaction enabled 状态 |
| `WindowChrome` / `ToolWindowChrome` | 以显式 canvas rect 组合标题条和窗口控制；Tool Window 使用 `28` 高紧凑 Chrome，只返回 Maximize/Restore/Close；不拥有 topology、产品标题来源或平台窗口行为 |
| `Select` / `Tab` / `SearchField` / `PanelHeader` / `Button` / `DuctCheckbox` / `CommandMenu` | 标准 Select / 普通 Tab / 普通 SearchField / 普通 PanelHeader / 动作按钮 / Checkbox / 命令菜单 的 canvas-rect recipe |
| `ToolRail` | 无状态工具轨；显式 item id/style/scale，返回 activated/hovered/auxiliary intent |
| `WorkspaceTabStrip` | Workspace tab 特化：layout、drag、overflow；tab chrome 走 `Tab`；context menu 走 `CommandMenu` |
| `Scrollbar` | canvas-rect 非 overlay scrollbar；只拥有已登记区域的 chrome、thumb hit 与本帧 drag offset |

NumberField 与颜色弹层数值行转发产品的 `inputGeneration`；外部取消使旧原生输入会话失效，
不重新发送已回滚的 Update/Commit。控件自身结束输入与同帧开始下一字段不递增该代际。
| `DuctCompactDivider` | 仅用于短小工具组的 recessed 色带分隔，不承担 panel 边界 |
| `DrawSplitterFeedback` | Workspace / Viewport 共用的纯 hover / drag 中心线；1px BorderStrong、2px Accent，乘 UI Scale；调用方拥有 hit、capture、cursor 与产品 intent |
| `Gizmo` / `ViewGizmo` | Duct-owned transform/result adapter；绘制必须传入 Viewport pane 的 `Canvas`；native gizmo 实现由 DGUI private seam 承担 |

旧 `editor_ui`、旧 gallery、旧 direct native control path 已移除，
不得通过兼容 wrapper 重新暴露。

## Widget 边界

Widget 只提供“怎么呈现”和“本帧发生了什么”，不提供“发生后业务怎么办”。Project Manager
surface/app 负责 state transition 与 IO；DGUI 负责 native boundary；theme 负责 palette/metric。
这三个边界使开发 fixture 可以直接复用 widget/DGUI contract，而不让 editor-app 绕过 semantic
layer；fixture 不拥有 palette，也不定义产品视觉。

`ToolRail` 的 selected state、快捷键优先级和 Context Deck 开关都由产品 surface 拥有；
widget 只校验稳定 item id、计算确定几何、绘制当前帧并返回 intent。Inspector 组件标题按控件目录使用 26 logical px 的折叠箭头与标题，不再使用深层四向 relief 或橙色竖条。`Scrollbar` 同样不拥有
overflow、gutter reservation、wheel、逻辑单位换算或 typed intent；这些继续属于调用 surface。

Profiler 的 SearchField 使用现有 Work Tray recipe，通过 `trailingWidth` 留出领域命中数与
导航区域，`focus` 仅将调用方的 Ctrl+F 请求传入既有 TextInput；结果与产品状态仍归 surface。
`Button::ConsoleToolbar` 承担 Pause / Resume：Utility 为中性 Pause，Primary + selected 为 Accent 实心
Resume，文字与图标使用 SurfaceChrome。普通按钮布局同时处理 Icon / IconAndText 的图标矩形和文字间距；
Project Manager、Asset 与 ModalClose 保留各自已登记的区域尺寸，不另增 ButtonKind。

UL-10 已将 `Scrollbar` 接入 Hierarchy 与 Asset Browser 的真实 surface 路径，并保留 Console
此前已成立的 Work Tray kind 消费。`Hierarchy` 与 `AssetBrowser` 是独立的 public region kind，
即使 Asset Browser 与 Work Tray 共享同一 gutter recipe，也不借 Work Tray 名义消费。Output Log
不属于 UL-10，仍保留在 Work Tray / UL-11 边界内。三个 surface 的 model、projection、scroll state、
wheel、逻辑单位换算和 owning typed intents 仍由各自 surface 持有；本批自动化验证完成，人工视觉
验收仍为 pending。
